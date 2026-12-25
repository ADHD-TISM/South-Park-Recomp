// The game's sound mixer. The game's sound library writes a list of 8-byte commands for each audio
// frame (load, decode, resample, volume, reverb mix, save); on the console the RSP's audio microcode
// ran it. This is the same work as plain C++. For the lists that library writes, the results are bit for
// bit those of the microcode (not for buffers that overlap in other ways than its own):
// tests/audio_mixer_test.cpp and SP_AUDIO_COMPARE (test builds) compare them with the recompiled one.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "sp_audio.h"

namespace {
    int16_t clamp16(int64_t value) {
        return (int16_t)std::clamp<int64_t>(value, INT16_MIN, INT16_MAX);
    }

    // a * b as 1.15 fractions, rounded.
    int16_t multiply(int16_t a, int16_t b) {
        return clamp16((2LL * a * b + 0x8000) >> 16);
    }

    // `sample` with `add` mixed in at `gain`.
    int16_t mix(int16_t sample, int16_t add, int16_t gain) {
        return clamp16((2LL * sample * 0x7FFF + 0x8000 + 2LL * add * gain) >> 16);
    }

    // A volume or a rate as 16.16 fixed point, in halves: the microcode limits each half by itself.
    struct Fixed {
        int16_t high;
        uint16_t low;
    };
    Fixed to_fixed(int64_t value) {
        return { clamp16(value >> 16), value < INT32_MIN ? (uint16_t)0 : value > INT32_MAX ? (uint16_t)0xFFFF : (uint16_t)value };
    }
    Fixed multiply(Fixed a, Fixed b) {
        return to_fixed((((uint32_t)a.low * b.low) >> 16) + (int64_t)a.high * b.low + (int64_t)a.low * b.high + (int64_t)a.high * b.high * 0x10000);
    }

    // One side of the volume envelope: eight volumes (one per sample) that move to `target`.
    struct Ramp {
        std::array<Fixed, 8> volume;
        int16_t target;
        Fixed rate;     // for eight samples

        // From `start`, in a straight line, to where one step of the rate leads.
        void begin(int16_t start) {
            static constexpr uint16_t eighths[8] = { 0x2000, 0x4000, 0x6000, 0x8000, 0xA000, 0xC000, 0xE000, 0xFFFF };
            const Fixed next = multiply({ start, 0 }, rate);
            const int16_t change = clamp16(next.high - start);
            for (int i = 0; i < 8; i++) {
                volume[i] = to_fixed((((uint32_t)eighths[i] * next.low) >> 16) + (int64_t)eighths[i] * change + (int64_t)start * 0x10000);
            }
            limit();
        }
        void step() {
            for (Fixed& v : volume) {
                v = multiply(v, rate);
            }
            limit();
        }
        void limit() {
            for (Fixed& v : volume) {
                // Rising: compared without sign, as the microcode does.
                v.high = rate.high > 0 ? (int16_t)std::min((uint16_t)v.high, (uint16_t)target) : std::max(v.high, target);
            }
        }
    };

    class Mixer {
    public:
        Mixer(uint8_t* rdram, const OSTask& task) : rdram(rdram) {
            // The resampler's filter (64 positions, 4 taps) is in the microcode's data.
            load(filter.data(), (uint32_t)task.t.ucode_data + 0xC0, (int)filter.size());
        }

        void run(uint32_t list, uint32_t bytes) {
            for (uint32_t i = 0; i < bytes / 8; i++) {
                command(word(list + 8 * i), word(list + 8 * i + 4));
            }
        }

    private:
        enum Command { CLEAR = 2, ENVELOPE = 3, LOAD = 4, RESAMPLE = 5, SAVE = 6, SEGMENT = 7, SET_BUFFERS = 8, SET_VOLUME = 9,
            MOVE = 10, LOAD_BOOK = 11, MIX = 12, INTERLEAVE = 13, FILTER = 14, SET_LOOP = 15, DECODE = 1 };
        enum Flag { INIT = 1, LOOP = 2, OFFSET = 2, LEFT = 2, VOLUME = 4, AUX = 8 };

        uint8_t* rdram;
        std::array<int16_t, 256> filter{};
        std::array<int16_t, 2048> work{};   // the buffers; commands name them by byte offset
        std::array<int16_t, 256> book{};    // the ADPCM decoder's or the filter's coefficients
        std::array<uint32_t, 16> segments{};
        uint32_t in = 0, out = 0, count = 0;            // byte offsets in `work`, bytes
        uint32_t dry_right = 0, wet_left = 0, wet_right = 0;
        uint32_t loop_state = 0;
        int16_t left_volume = 0, right_volume = 0, dry = 0, wet = 0;
        int16_t left_target = 0, right_target = 0;
        Fixed left_rate{}, right_rate{};

        // The masks keep any offset or address inside the buffer and the console's memory.
        int16_t& sample(uint32_t offset) { return work[(offset >> 1) & 2047]; }
        uint8_t byte(uint32_t offset) { return (uint8_t)((uint16_t)sample(offset) >> (offset & 1 ? 0 : 8)); }

        // Game memory holds 32-bit words in this machine's byte order.
        uint32_t word(uint32_t address) const {
            uint32_t value;
            std::memcpy(&value, rdram + (address & 0xFFFFFC), 4);
            return value;
        }
        void load(int16_t* to, uint32_t address, int samples) const {
            address &= 0xFFFFF8;
            for (int i = 0; i < samples; i++) {
                std::memcpy(&to[i], rdram + (((address + 2 * i) & 0xFFFFFF) ^ 2), 2);
            }
        }
        void save(const int16_t* from, uint32_t address, int samples) {
            address &= 0xFFFFF8;
            for (int i = 0; i < samples; i++) {
                std::memcpy(rdram + (((address + 2 * i) & 0xFFFFFF) ^ 2), &from[i], 2);
            }
        }
        uint32_t address(uint32_t value) const { return (value & 0xFFFFFF) + segments[(value >> 24) & 15]; }

        void command(uint32_t w0, uint32_t w1) {
            const int flags = (w0 >> 16) & 0xFF;
            switch ((w0 >> 24) & 0x7F) {
            case 0:
                break;
            case DECODE:
                decode(flags, address(w1));
                break;
            case CLEAR:
                for (uint32_t i = 0; i < ((w1 & 0xFFFF) + 15) / 16 * 16; i += 2) {
                    sample((w0 & 0xFFFF) + i) = 0;
                }
                break;
            case ENVELOPE:
                envelope(flags, address(w1));
                break;
            case LOAD: {
                const uint32_t from = address(w1) & 0xFFFFF8;
                for (uint32_t i = 0; i < count; i++) {
                    const uint32_t to = in + i;
                    const uint8_t value = rdram[((from + i) & 0xFFFFFF) ^ 3];
                    int16_t& pair = sample(to);
                    pair = (int16_t)(to & 1 ? (pair & 0xFF00) | value : (pair & 0x00FF) | value << 8);
                }
                break;
            }
            case SAVE: {
                const uint32_t to = address(w1) & 0xFFFFF8;
                for (uint32_t i = 0; i < count; i++) {
                    rdram[((to + i) & 0xFFFFFF) ^ 3] = byte(out + i);
                }
                break;
            }
            case RESAMPLE:
                resample(flags, (uint16_t)w0, address(w1));
                break;
            case SEGMENT:
                segments[(w1 >> 24) & 15] = w1 & 0xFFFFFF;
                break;
            case SET_BUFFERS:
                if (flags & AUX) {
                    dry_right = w0 & 0xFFFF;
                    wet_left = w1 >> 16;
                    wet_right = w1 & 0xFFFF;
                }
                else {
                    in = w0 & 0xFFFF;
                    out = w1 >> 16;
                    count = w1 & 0xFFFF;
                }
                break;
            case SET_VOLUME:
                if (flags & AUX) {
                    dry = (int16_t)w0;
                    wet = (int16_t)w1;
                }
                else if (flags & VOLUME) {
                    (flags & LEFT ? left_volume : right_volume) = (int16_t)w0;
                }
                else {
                    (flags & LEFT ? left_target : right_target) = (int16_t)w0;
                    (flags & LEFT ? left_rate : right_rate) = { (int16_t)(w1 >> 16), (uint16_t)w1 };
                }
                break;
            case MOVE:
                for (uint32_t i = 0; i < ((w1 & 0xFFFF) + 15) / 16 * 16; i += 2) {
                    sample((w1 >> 16) + i) = sample((w0 & 0xFFFF) + i);
                }
                break;
            case LOAD_BOOK:
                load(book.data(), address(w1), std::min<int>((w0 & 0xFFFF) / 2, (int)book.size()));
                break;
            case MIX:
                for (uint32_t i = 0; i < (count + 31) / 32 * 32; i += 2) {
                    int16_t& to = sample((w1 & 0xFFFF) + i);
                    to = mix(to, sample((w1 >> 16) + i), (int16_t)w0);
                }
                break;
            case INTERLEAVE:
                for (uint32_t i = 0; i < (count + 15) / 16 * 16; i += 2) {
                    sample(out + 2 * i) = sample((w1 >> 16) + i);
                    sample(out + 2 * i + 2) = sample((w1 & 0xFFFF) + i);
                }
                break;
            case FILTER:
                low_pass(flags, (uint16_t)w0, address(w1));
                break;
            case SET_LOOP:
                loop_state = address(w1);
                break;
            default: {
                static bool told = false;
                if (!told) {
                    told = true;
                    fprintf(stderr, "[sp] unknown sound command %08X %08X, skipped\n", w0, w1);
                }
            }
            }
        }

        // Eight samples of a second-order prediction. `input` is the residual (times 2048 here, or
        // the filter's gain); `row1` holds the coefficients that carry each input on to later samples.
        void predict(const int16_t* row0, const int16_t* row1, const int16_t* carry, int16_t before2, int16_t before1,
            const int16_t* input, int16_t gain, int shift, int16_t* result) {
            for (int i = 0; i < 8; i++) {
                int64_t sum = (int64_t)row0[i] * before2 + (int64_t)row1[i] * before1 + (int64_t)input[i] * gain;
                for (int k = 0; k < i; k++) {
                    sum += (int64_t)carry[i - 1 - k] * input[k];
                }
                result[i] = clamp16((int32_t)sum >> shift);
            }
        }

        // 4-bit ADPCM: frames of 9 bytes give 16 samples.
        void decode(int flags, uint32_t state) {
            int16_t last[16] = {};
            if (!(flags & INIT)) {
                load(last, flags & LOOP ? loop_state : state, 16);
            }
            uint32_t from = in, to = out;
            for (int i = 0; i < 16; i++, to += 2) {
                sample(to) = last[i];
            }
            uint8_t frame[9];
            auto read_frame = [&] {
                for (uint8_t& value : frame) {
                    value = byte(from++);
                }
            };
            read_frame();
            for (int left = (int)count; left > 0; left -= 32) {
                const int shift = std::max(12 - (frame[0] >> 4), 0);
                const int16_t* row0 = &book[(frame[0] & 15) * 16];
                const int16_t* row1 = row0 + 8;
                int16_t input[16];
                for (int i = 0; i < 16; i++) {
                    const int nibble = i & 1 ? frame[1 + i / 2] & 15 : frame[1 + i / 2] >> 4;
                    input[i] = (int16_t)((int16_t)(nibble << 12) >> shift);
                }
                read_frame();   // before the write: the two buffers may overlap
                predict(row0, row1, row1, last[14], last[15], input, 2048, 11, last);
                predict(row0, row1, row1, last[6], last[7], input + 8, 2048, 11, last + 8);
                for (int i = 0; i < 16; i++, to += 2) {
                    sample(to) = last[i];
                }
            }
            save(last, state, 16);
        }

        // Changes the pitch: 4-tap interpolation, `pitch` input samples per output sample (1.15).
        void resample(int flags, uint16_t pitch, uint32_t state_address) {
            // 4 samples before the input, the position's fraction, and the samples read ahead.
            int16_t state[16] = {};
            uint32_t from = in;
            if (!(flags & INIT)) {
                load(state, state_address, 16);
            }
            if (flags & OFFSET) {
                for (int i = 0; i < 8; i++) {
                    sample(from - 16 + 2 * i) = state[8 + i];
                }
                from -= state[5];
            }
            from -= 8;
            for (int i = 0; i < 4; i++) {
                sample(from + 2 * i) = state[i];
            }
            uint32_t position = (uint16_t)state[4];     // 16.16
            uint32_t to = out;
            int left = (int)(int16_t)count;
            do {
                int16_t block[8];
                for (int16_t& result : block) {
                    const uint32_t at = from + 2 * (position >> 16);
                    const int16_t* taps = &filter[((position >> 10) & 63) * 4];
                    int16_t part[4];
                    for (int i = 0; i < 4; i++) {
                        part[i] = multiply(sample(at + 2 * i), taps[i]);
                    }
                    result = clamp16(clamp16(part[0] + part[1]) + clamp16(part[2] + part[3]));
                    position += 2u * pitch;
                }
                for (int16_t value : block) {
                    sample(to) = value;
                    to += 2;
                }
                left -= 16;
            } while (left > 0);

            from += 2 * (position >> 16);
            state[4] = (int16_t)position;
            for (int i = 0; i < 4; i++) {
                state[i] = sample(from + 2 * i);
            }
            from += 8;
            const uint32_t odd = (from - in) & 15;
            from -= odd;
            state[5] = (int16_t)(odd != 0 ? 16 - odd : 0);
            for (int i = 0; i < 8; i++) {
                state[8 + i] = sample(from + 2 * i);
            }
            save(state, state_address, 16);
        }

        // Adds the input to the left and right outputs at a moving volume, and with AUX also to the
        // two reverb inputs.
        void envelope(int flags, uint32_t state) {
            Ramp left, right;
            int16_t dry_gain = dry, wet_gain = wet;
            uint32_t at = 0;
            int bytes = (int)(int16_t)count;
            auto block = [&] {
                for (int i = 0; i < 8; i++, at += 2) {
                    const int16_t value = sample(in + at);
                    const int16_t l = left.volume[i].high, r = right.volume[i].high;
                    sample(out + at) = mix(sample(out + at), value, multiply(l, dry_gain));
                    sample(dry_right + at) = mix(sample(dry_right + at), value, multiply(r, dry_gain));
                    if (flags & AUX) {
                        sample(wet_left + at) = mix(sample(wet_left + at), value, multiply(l, wet_gain));
                        sample(wet_right + at) = mix(sample(wet_right + at), value, multiply(r, wet_gain));
                    }
                }
                bytes -= 16;
            };
            if (flags & INIT) {
                left.target = left_target;
                left.rate = left_rate;
                right.target = right_target;
                right.rate = right_rate;
                left.begin(left_volume);
                right.begin(right_volume);
                block();
            }
            else {
                int16_t saved[40];
                load(saved, state, 40);
                for (int i = 0; i < 8; i++) {
                    left.volume[i] = { saved[i], (uint16_t)saved[8 + i] };
                    right.volume[i] = { saved[16 + i], (uint16_t)saved[24 + i] };
                }
                left.target = saved[32];
                left.rate = { saved[33], (uint16_t)saved[34] };
                right.target = saved[35];
                right.rate = { saved[36], (uint16_t)saved[37] };
                dry_gain = saved[38];
                wet_gain = saved[39];
            }
            do {    // at least once, also after the first block above
                left.step();
                right.step();
                block();
            } while (bytes > 0);

            int16_t saved[40];
            for (int i = 0; i < 8; i++) {
                saved[i] = left.volume[i].high;
                saved[8 + i] = (int16_t)left.volume[i].low;
                saved[16 + i] = right.volume[i].high;
                saved[24 + i] = (int16_t)right.volume[i].low;
            }
            const int16_t settings[8] = { left.target, left.rate.high, (int16_t)left.rate.low, right.target, right.rate.high,
                (int16_t)right.rate.low, dry_gain, wet_gain };
            std::copy(std::begin(settings), std::end(settings), saved + 32);
            save(saved, state, 40);
        }

        // The reverb's low-pass filter.
        void low_pass(int flags, uint16_t gain, uint32_t state) {
            if (count == 0) {
                return;
            }
            int16_t last[8] = {};   // with INIT the microcode takes two of these from old scratch data
            if (!(flags & INIT)) {
                load(last + 4, state, 4);
            }
            int16_t row1[8];
            std::copy_n(&book[8], 8, row1);
            for (int i = 0; i < 8; i++) {   // the book keeps the scaled row
                book[8 + i] = (int16_t)((row1[i] * (int32_t)(uint16_t)(gain << 2)) >> 16);
            }
            uint32_t from = in, to = out;
            for (int left = (int)count; left > 0; left -= 16) {
                int16_t input[8];
                for (int16_t& value : input) {
                    value = sample(from);
                    from += 2;
                }
                predict(&book[0], row1, &book[8], last[6], last[7], input, (int16_t)gain, 14, last);
                for (int16_t value : last) {
                    sample(to) = value;
                    to += 2;
                }
            }
            save(last + 4, state, 4);
        }
    };

    OSTask current{};   // SP task thread only

    RspExitReason mix_task(uint8_t* rdram, uint32_t) {
        Mixer(rdram, current).run((uint32_t)current.t.data_ptr, current.t.data_size);
        return RspExitReason::Broke;
    }
}

#ifdef SP_TEST_AIDS
#include <atomic>
#include <cstdlib>
#include <vector>

extern RspUcodeFunc aspMain;    // the recompiled microcode

// SP_AUDIO_COMPARE=1 (test aid): each task also runs in two copies of the game's memory, one per
// mixer, and the copies must end up equal. Counts the commands seen, by number and flags.
static RspExitReason compare_task(uint8_t* rdram, uint32_t ucode) {
    constexpr size_t size = 0x800000;
    static std::vector<uint8_t> old_ram(0x1000000), new_ram(0x1000000);
    static uint32_t tasks = 0, different = 0, seen[16][16] = {};
    std::memcpy(old_ram.data(), rdram, size);
    // Or the compiler makes the second copy from `rdram` too, and the game's threads change that meanwhile.
    std::atomic_signal_fence(std::memory_order_seq_cst);
    std::memcpy(new_ram.data(), old_ram.data(), size);
    // The microcode finds the last task's data in its buffers, ours start at zero.
    std::memset(dmem + 0x320, 0, 0xFC0 - 0x320);
    aspMain(old_ram.data(), ucode);
    mix_task(new_ram.data(), ucode);
    uint32_t segments[16] = {};
    for (uint32_t at = 0; at + 8 <= current.t.data_size; at += 8) {
        uint32_t w[2];
        std::memcpy(w, rdram + (((uint32_t)current.t.data_ptr + at) & 0x7FFFF8), 8);
        const uint32_t op = (w[0] >> 24) & 15, target = ((w[1] & 0xFFFFFF) + segments[(w[1] >> 24) & 15]) & 0x7FFFF8;
        seen[op][(w[0] >> 16) & 15]++;
        if (op == 7) {
            segments[(w[1] >> 24) & 15] = w[1] & 0xFFFFFF;
        }
        if (op == 5) {      // 4 bytes of the state that nothing reads: the microcode leaves old data there
            std::memcpy(&old_ram[target + 12], &new_ram[target + 12], 4);
        }
    }
    tasks++;
    if (std::memcmp(old_ram.data(), new_ram.data(), size) != 0 && different++ < 20) {
        size_t first = 0, bytes = 0;
        for (size_t i = 0; i < size; i++) {
            if (old_ram[i] != new_ram[i] && bytes++ == 0) {
                first = i;
            }
        }
        fprintf(stderr, "[audio] task %u differs: %zu bytes, first at %06zX\n", tasks, bytes, first);
    }
    if (tasks % 600 == 0) {
        fprintf(stderr, "[audio] %u tasks compared, %u different; commands", tasks, different);
        for (int op = 0; op < 16; op++) {
            for (int flags = 0; flags < 16; flags++) {
                if (seen[op][flags] != 0) {
                    fprintf(stderr, " %d/%d:%u", op, flags, seen[op][flags]);
                }
            }
        }
        fprintf(stderr, "\n");
    }
    return mix_task(rdram, ucode);
}
#endif

RspUcodeFunc* sp::audio_task(const OSTask* task) {
    current = *task;
#ifdef SP_TEST_AIDS
    static const bool compare = std::getenv("SP_AUDIO_COMPARE") != nullptr;
    if (compare) {
        return compare_task;
    }
#endif
    return mix_task;
}
