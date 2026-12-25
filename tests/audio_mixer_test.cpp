// Runs random sound command lists through src/sp_audio.cpp and the recompiled microcode; game memory
// must come out the same. Usage: audio_mixer_test <ROM> [lists] (the microcode's data is read from the ROM).
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <random>
#include <vector>

#include "sp_audio.h"

extern RspUcodeFunc aspMain;
uint8_t dmem[0x1000];
uint16_t rspReciprocals[512];
uint16_t rspInverseSquareRoots[512];

namespace {
    constexpr uint32_t memory = 0x100000, ucode_data = 0x1000, list = 0x4000, books = 0x10000, states = 0x20000, waves = 0x40000,
        saves = 0x80000;
    std::vector<uint8_t> old_ram(0x1000000), new_ram(0x1000000);
    std::mt19937 random_bits(1);

    uint32_t pick(uint32_t low, uint32_t high) { return low + random_bits() % (high - low + 1); }
    uint32_t volume() { return pick(0, 3) == 0 ? pick(0, 0xFFFF) : pick(0, 0x7FFF); }
}

int main(int argc, char** argv) {
    std::ifstream file(argc > 1 ? argv[1] : "", std::ios::binary);
    std::vector<uint8_t> rom((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (rom.size() != 0x1000000 || (rom[0x3E] != 'E' && rom[0x3E] != 'B')) {
        printf("give the USA or Brazil .z64 file\n");
        return 2;
    }
    const uint8_t* data = &rom[rom[0x3E] == 'B' ? 0xBC7B0 : 0xBC4A8];
    const int lists = argc > 2 ? std::atoi(argv[2]) : 20000;
    int failures = 0;
    double old_time = 0, new_time = 0;
    for (int n = 0; n < lists; n++) {
        for (uint32_t i = 0; i < memory; i += 4) {
            uint32_t value = random_bits();
            if ((i / 0x100 + n) % 3 == 0) {     // some of it quiet
                value = (value & 0x00FF00FF) - 0x00800080;
            }
            std::memcpy(&new_ram[i], &value, 4);
        }
        for (uint32_t i = 0; i < 0x2C0; i++) {
            new_ram[(ucode_data + i) ^ 3] = data[i];
        }
        for (uint32_t i = 0; i < 64; i++) {     // resampler states: the read-ahead count is 0 to 14 bytes
            const uint16_t ahead = (uint16_t)(2 * pick(0, 7));
            std::memcpy(&new_ram[(states + 0x2000 + 0x80 * i + 10) ^ 2], &ahead, 2);
        }
        std::vector<uint32_t> words;
        std::vector<uint32_t> resample_states;
        auto add = [&](uint32_t op, uint32_t flags, uint32_t low, uint32_t w1) {
            words.push_back(op << 24 | flags << 16 | (low & 0xFFFF));
            words.push_back(w1);
        };
        const uint32_t segment = pick(0, 1) * 0x8000;
        add(7, 0, 0, 3u << 24 | segment);
        auto at = [&](uint32_t address) { return pick(0, 1) != 0 ? 3u << 24 | (address - segment) : address; };
        // As the sound library lays the buffers out: work at 0 to 0x500, four buses after it
        // (they must end below 0x9D0: the microcode's own scratch memory follows).
        constexpr uint32_t bus = 0x500, bus_size = 0x130;
        for (int step = (int)pick(1, 40); step > 0; step--) {
            const uint32_t state = states + 0x80 * pick(0, 63), wave = waves + 8 * pick(0, 0x4000);
            switch (pick(0, 11)) {
            case 0: {   // decode
                add(11, 0, pick(1, 8) * 32, at(books + 0x100 * pick(0, 15)));
                const uint32_t buffer = pick(0, 15);
                for (uint32_t frame = 0; frame < 10; frame++) {     // a book has 8 predictors at most
                    new_ram[(wave + frame * 9) ^ 3] &= 0xF7;
                }
                add(8, 0, buffer, pick(0, 0x100) << 16 | pick(90, 0x120));
                add(4, 0, 0, at(wave));
                const uint32_t flags = pick(0, 2);
                if (flags == 2) {
                    add(15, 0, 0, at(states + 0x80 * pick(0, 63)));
                }
                add(8, 0, buffer, pick(0x14, 0x20) * 16 << 16 | pick(0, 10) * 32);
                add(1, flags, 0, at(state));
                break;
            }
            case 1:     // clear
                add(2, 0, pick(0, 0x50) * 16, pick(0, 0x20) * 16);
                break;
            case 2: case 3: {   // volume envelope
                const bool first = pick(0, 1) != 0;
                if (first) {
                    const uint32_t side = pick(0, 1) * 2;
                    add(9, 4 | side, volume(), 0);
                    add(9, 4 | (side ^ 2), volume(), 0);
                    add(9, side, volume(), pick(0, 4) == 0 ? 0x7FFFFFFF : pick(0, 2) << 16 | pick(0, 0xFFFF));
                    add(9, side ^ 2, volume(), pick(0, 2) << 16 | pick(0, 0xFFFF));
                    add(9, 8, volume(), volume());
                }
                add(8, 0, 0, bus << 16 | pick(1, 19) * 16);
                add(8, 8, bus + bus_size, (bus + 2 * bus_size) << 16 | (bus + 3 * bus_size));
                add(3, pick(0, 1) * 8 | (first ? 1 : 0), 0, at(state));
                break;
            }
            case 4:     // save
                add(8, 0, 0, pick(0, 0x60) * 16 << 16 | pick(0, 20) * 16);
                add(6, 0, 0, at(wave - waves + saves));
                break;
            case 5: {   // resample
                add(8, 0, pick(0x20, 0x28) * 16 + 2 * pick(0, 7), pick(0, 2) * 16 << 16 | pick(0, 12) * 16);
                const uint32_t flags = pick(0, 1) * (pick(0, 1) + 1);
                add(5, flags, pick(0, 5) == 0 ? pick(0, 0xFFFF) : pick(0x1000, 0x8000), at(state + 0x2000));
                resample_states.push_back(state + 0x2000);
                break;
            }
            case 6:     // move; the library also moves samples 2 to 14 bytes down
                if (pick(0, 1) != 0) {
                    const uint32_t to = pick(0, 0x20) * 16;
                    add(10, 0, to + 2 * pick(1, 7), to << 16 | pick(1, 20) * 16);
                    break;
                }
                add(10, 0, pick(0, 0x20) * 16, pick(0x28, 0x50) * 16 << 16 | pick(0, 8) * 16);
                break;
            case 7: case 8:     // mix
                add(8, 0, 0, pick(0, 9) * 32);
                add(12, 0, pick(0, 0xFFFF), pick(0, 0x18) * 16 << 16 | (bus + pick(0, 3) * bus_size));
                break;
            case 9:     // interleave
                add(8, 0, 0, pick(1, 18) * 16);
                add(13, 0, 0, bus << 16 | (bus + bus_size));
                break;
            case 10: {  // low-pass filter
                add(11, 0, 32, at(books + 0x100 * pick(0, 15)));
                const uint32_t buffer = pick(0, 0x20) * 16;
                add(8, 0, buffer, buffer << 16 | pick(0, 20) * 16);
                add(14, 0, pick(0, 0xFFFF), at(state));
                break;
            }
            default:
                add(0, 0, 0, 0);
            }
        }
        std::memcpy(&new_ram[list], words.data(), words.size() * 4);
        std::memcpy(old_ram.data(), new_ram.data(), memory);

        OSTask task{};
        task.t.type = M_AUDTASK;
        task.t.ucode_data = (int32_t)(0x80000000u + ucode_data);
        task.t.data_ptr = (int32_t)(0x80000000u + list);
        task.t.data_size = (uint32_t)words.size() * 4;
        // As recomp::rsp::run_task. The buffers start at zero here: ours do.
        std::memset(dmem, 0, sizeof(dmem));
        std::memcpy(&dmem[0xFC0], &task, sizeof(task));
        dma_rdram_to_dmem(old_ram.data(), 0, ucode_data, 0x2C0 - 1);
        const auto t0 = std::chrono::steady_clock::now();
        const RspExitReason exit = aspMain(old_ram.data(), 0);
        const auto t1 = std::chrono::steady_clock::now();
        sp::audio_task(&task)(new_ram.data(), 0);
        const auto t2 = std::chrono::steady_clock::now();
        old_time += std::chrono::duration<double>(t1 - t0).count();
        new_time += std::chrono::duration<double>(t2 - t1).count();
        for (uint32_t state : resample_states) {    // 4 bytes that nothing reads, see sp_audio.cpp
            std::memcpy(&old_ram[state + 12], &new_ram[state + 12], 4);
        }
        if (exit != RspExitReason::Broke || std::memcmp(old_ram.data(), new_ram.data(), memory) != 0) {
            uint32_t i = 0;
            while (i < memory && old_ram[i] == new_ram[i]) {
                i++;
            }
            if (failures++ < 3) {
                printf("list %d (%zu commands) differs at %06X\n", n, words.size() / 2, i);
                for (size_t w = 0; w < words.size(); w += 2) {
                    printf("  %08X %08X\n", words[w], words[w + 1]);
                }
            }
        }
    }
    printf("%d lists, %d differ; microcode %.3f s, mixer %.3f s\n", lists, failures, old_time, new_time);
    return failures != 0;
}
