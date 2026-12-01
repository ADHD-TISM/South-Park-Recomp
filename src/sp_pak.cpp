// Controller Pak for port 1, backed by a file.
//
// The game's osPfs* code (libultra, in the paged segment) is recompiled as it is.
// Only the functions that talk to the SI bus are replaced here:
//   __osContRamRead / __osContRamWrite   32-byte block transfers
//   __osPfsGetStatus                     "is a pak inserted"
//   osPfsIsPlug                          bit pattern of ports with a pak
// So the file is a plain 32 KB pak image, the same layout emulators use (.mpk).
//
// File: <config dir>/controllerpak.mpk, created formatted on first use.
// SP_NOPAK=1 behaves as "no pak inserted".
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <array>
#include <filesystem>
#include <fstream>
#include <mutex>

#include "recomp.h"
#include "ultramodern/ultra64.h"
#include "librecomp/game.hpp"

extern "C" void sp_debug3(const char* label, uint32_t a, uint32_t b, uint32_t c);

namespace {
    constexpr size_t pak_size = 0x8000;
    constexpr uint32_t pak_blocks = pak_size / 32;
    constexpr int PFS_ERR_NOPACK = 1;

    std::mutex pak_mutex;
    std::array<uint8_t, pak_size> pak{};
    bool pak_loaded = false;
    // Set when an unreadable pak file could not be moved aside: the old file is then never
    // written, so whatever it still holds stays for recovery. Saves fail until restart.
    bool pak_write_blocked = false;

    bool pak_present() {
        static const bool absent = std::getenv("SP_NOPAK") != nullptr;
        return !absent;
    }

    std::filesystem::path pak_path() {
        return recomp::get_config_path() / "controllerpak.mpk";
    }

    // A freshly formatted pak, as libultra's own format routine leaves it:
    // label page, four copies of the ID block, and two copies of the inode table
    // with every user page marked free (3).
    void format_pak() {
        pak.fill(0);
        pak[0] = 0x81;
        for (int i = 1; i < 32; i++) {
            pak[i] = (uint8_t)i;
        }
        static const uint8_t id_block[32] = {
            0xFF, 0xFF, 0xFF, 0xFF, 0x05, 0x1A, 0x5F, 0x13, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x01, 0xFF, 0x66, 0x25, 0x99, 0xCD,
        };
        for (size_t offset : { 0x20, 0x60, 0x80, 0xC0 }) {
            std::memcpy(&pak[offset], id_block, sizeof(id_block));
        }
        for (size_t table : { 0x100, 0x200 }) {
            for (int entry = 5; entry < 128; entry++) {
                pak[table + entry * 2 + 1] = 0x03;
            }
            // Checksum of entries 5..127, low byte, stored in entry 0.
            pak[table + 1] = (uint8_t)((128 - 5) * 3);
        }
    }

    // The whole image: written to controllerpak.mpk.new, then swapped in, so a full disk or a
    // crash never leaves a short pak file behind.
    bool save_pak() {
        std::filesystem::path path = pak_path();
        std::filesystem::path temp = path;
        temp += ".new";
        std::error_code ec;
        {
            std::ofstream out{ temp, std::ios::binary | std::ios::trunc };
            out.write(reinterpret_cast<const char*>(pak.data()), pak.size());
            out.close();
            if (out.fail()) {
                std::filesystem::remove(temp, ec);
                return false;
            }
        }
        std::filesystem::rename(temp, path, ec);
        if (ec) {
            std::filesystem::remove(temp, ec);
            return false;
        }
        return true;
    }

    // One 32-byte block, written in place: the game writes a note block by block, and the
    // file already holds the whole image. Before, every block rewrote and truncated the whole
    // 32 KB file, so a failure in the middle of a save could shorten it and lose every note.
    bool save_block(uint32_t address) {
        std::fstream file{ pak_path(), std::ios::in | std::ios::out | std::ios::binary };
        if (!file) {
            return save_pak();
        }
        file.seekp((std::streamoff)address * 32);
        file.write(reinterpret_cast<const char*>(pak.data() + address * 32), 32);
        file.flush();
        file.close();
        return !file.fail();
    }

    void load_pak() {
        if (pak_loaded) {
            return;
        }
        pak_loaded = true;
        std::filesystem::path path = pak_path();
        std::error_code ec;
        // If even the check fails, act as if a file is there: never format over what may be a save.
        bool exists = std::filesystem::exists(path, ec) || ec;
        {
            std::ifstream in{ path, std::ios::binary };
            if (in && in.read(reinterpret_cast<char*>(pak.data()), pak.size())) {
                return;
            }
        }
        if (exists) {
            // A pak file that is there but short or unreadable is kept, not formatted over.
            // Each copy gets its own name, so an earlier one is not replaced.
            std::filesystem::path bad;
            for (int n = 0; n < 1000; n++) {
                bad = path;
                bad += ".bad-" + std::to_string((long long)std::time(nullptr)) + (n > 0 ? "-" + std::to_string(n) : std::string());
                std::error_code exists_error;
                if (!std::filesystem::exists(bad, exists_error) && !exists_error) {
                    break;
                }
            }
            std::filesystem::rename(path, bad, ec);
            if (ec) {
                pak_write_blocked = true;
                format_pak();
                fprintf(stderr, "[sp] controllerpak.mpk could not be read or moved aside; it is left as it is and saving is off\n");
                return;
            }
            fprintf(stderr, "[sp] controllerpak.mpk could not be read; kept as %s, a new pak was made\n", bad.filename().string().c_str());
        }
        format_pak();
        if (!save_pak()) {
            // No file is there now, so the next block write tries the whole image again.
            fprintf(stderr, "[sp] could not write controllerpak.mpk; the next save tries again\n");
        }
    }
}

// s32 __osContRamRead(OSMesgQueue* mq, int channel, u16 address, u8* buffer)
extern "C" void __osContRamRead_sp(uint8_t* rdram, recomp_context* ctx) {
    int channel = (int)ctx->r5;
    uint32_t address = (uint32_t)ctx->r6 & 0xFFFF;
    gpr buffer = ctx->r7;
    if (channel != 0 || !pak_present()) {
        ctx->r2 = PFS_ERR_NOPACK;
        return;
    }
    std::lock_guard lock{ pak_mutex };
    load_pak();
    for (int i = 0; i < 32; i++) {
        // Blocks past the 32 KB are the bank / device probe area: a plain pak reads zero there.
        MEM_B(i, buffer) = address < pak_blocks ? pak[address * 32 + i] : 0;
    }
    ctx->r2 = 0;
}

// s32 __osContRamWrite(OSMesgQueue* mq, int channel, u16 address, u8* buffer, int force)
extern "C" void __osContRamWrite_sp(uint8_t* rdram, recomp_context* ctx) {
    int channel = (int)ctx->r5;
    uint32_t address = (uint32_t)ctx->r6 & 0xFFFF;
    gpr buffer = ctx->r7;
    if (channel != 0 || !pak_present()) {
        ctx->r2 = PFS_ERR_NOPACK;
        return;
    }
    std::lock_guard lock{ pak_mutex };
    load_pak();
    sp_debug3("pak write block", address, 0, 0);
    if (address < pak_blocks) {
        // Stage the block: if the file write fails, the image the game reads stays as it was.
        uint8_t previous[32];
        std::memcpy(previous, pak.data() + address * 32, 32);
        for (int i = 0; i < 32; i++) {
            pak[address * 32 + i] = (uint8_t)MEM_B(i, buffer);
        }
        if (pak_write_blocked || !save_block(address)) {
            std::memcpy(pak.data() + address * 32, previous, 32);
            // Tell the game: it then reports the save as failed instead of successful.
            constexpr int PFS_ERR_CONTRFAIL = 4;
            static bool logged = false;
            if (!logged) {
                logged = true;
                fprintf(stderr, "[sp] could not write controllerpak.mpk (disk full or file locked?)\n");
            }
            ctx->r2 = PFS_ERR_CONTRFAIL;
            return;
        }
    }
    ctx->r2 = 0;
}

// s32 __osPfsGetStatus(OSMesgQueue* mq, int channel)
extern "C" void __osPfsGetStatus_sp(uint8_t*, recomp_context* ctx) {
    int channel = (int)ctx->r5;
    ctx->r2 = (channel == 0 && pak_present()) ? 0 : PFS_ERR_NOPACK;
}

// s32 osPfsIsPlug(OSMesgQueue* mq, u8* pattern)
extern "C" void osPfsIsPlug_sp(uint8_t* rdram, recomp_context* ctx) {
    MEM_B(0, ctx->r5) = pak_present() ? 1 : 0;
    ctx->r2 = 0;
}
