// Controller Pak for port 1, backed by a file.
//
// The game's osPfs* code (libultra, in the paged segment) is recompiled as it is.
// Only the functions that talk to the SI bus are replaced here:
//   __osContRamRead / __osContRamWrite   32-byte block transfers
//   __osPfsGetStatus                     "is a pak inserted"
//   osPfsIsPlug                          bit pattern of ports with a pak
// So the file is a plain 32 KB pak image, the same layout emulators use (.mpk).
//
// File: <config dir>/controllerpak.mpk (controllerpak-br.mpk in the Brazilian program), created formatted on first use.
// Before the first write of each run the file is copied to .bak1, older copies moving to .bak2 and .bak3.
// SP_NOPAK=1 behaves as "no pak inserted". SP_PAK_FAIL=N[:S] (test only) fails block write N.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <process.h>
#else
#include <unistd.h>
#endif

#include "recomp.h"
#include "ultramodern/ultra64.h"
#include "librecomp/game.hpp"

#include "sp_game.h"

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
    // Set when load_pak made a new pak (no file was there) and it is not on disk yet: until it
    // is, the file is only ever created, never written in place or replaced.
    bool pak_needs_create = false;

    bool pak_present() {
        static const bool absent = std::getenv("SP_NOPAK") != nullptr;
        return !absent;
    }

    std::filesystem::path pak_path() {
        return recomp::get_config_path() / sp::pak_file_name;
    }

    long process_id() {
#ifdef _WIN32
        return (long)_getpid();
#else
        return (long)getpid();
#endif
    }

    // Moves `from` to `to` only if `to` is not there: std::filesystem::rename would replace it.
    // `from_is_temp`: `from` is a temp file whose content is now committed at `to`, so a
    // leftover temp name is harmless (save_pak removes it before reuse). Otherwise `from`
    // must really go, else both names would share one file.
    bool move_no_replace(const std::filesystem::path& from, const std::filesystem::path& to, bool from_is_temp) {
#ifdef _WIN32
        (void)from_is_temp;
        return MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH) != 0;
#else
        std::error_code ec;
        std::filesystem::create_hard_link(from, to, ec);
        if (ec) {
            return false;
        }
        std::filesystem::remove(from, ec);
        if (!ec || from_is_temp) {
            return true;
        }
        // The old name cannot go: take the new name back off, so no second link is left.
        std::filesystem::remove(to, ec);
        return false;
#endif
    }

    // Pushes a written file to the disk before it is renamed over the pak, so a power cut right
    // after the rename cannot leave a pak name pointing at data that never reached the disk.
    bool flush_to_disk(const std::filesystem::path& file_path) {
#ifdef _WIN32
        HANDLE file = CreateFileW(file_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            return false;
        }
        const bool flushed = FlushFileBuffers(file) != 0;
        return CloseHandle(file) != 0 && flushed;
#else
        FILE* file = std::fopen(file_path.c_str(), "rb+");
        if (file == nullptr) {
            return false;
        }
        const bool flushed = fsync(fileno(file)) == 0;
        return std::fclose(file) == 0 && flushed;
#endif
    }

    // Renames `from` over `to`, replacing it; on Windows the rename itself is written through.
    bool replace_file(const std::filesystem::path& from, const std::filesystem::path& to) {
#ifdef _WIN32
        return MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
        std::error_code ec;
        std::filesystem::rename(from, to, ec);
        return !ec;
#endif
    }

    // Three backups of the pak as it was before this run first changed it: controllerpak.mpk.bak1
    // (newest) to .bak3 (oldest). Made once per run, before the first write. The copy is written
    // and flushed under a temp name first, so a failed copy never costs an older backup. A failure
    // is logged and the save goes on: the backups are extra, the save is what the player asked for.
    bool pak_backed_up = false;
    void backup_pak_once() {
        if (pak_backed_up || pak_needs_create || pak_write_blocked) {
            return;
        }
        pak_backed_up = true;
        const std::filesystem::path path = pak_path();
        auto backup = [&](int n) {
            std::filesystem::path p = path;
            p += ".bak" + std::to_string(n);
            return p;
        };
        // A pak still equal to .bak1 needs no new backup: rotating would only push out an older,
        // different copy.
        {
            std::ifstream a{ path, std::ios::binary }, b{ backup(1), std::ios::binary };
            if (a && b && std::equal(std::istreambuf_iterator<char>(a), std::istreambuf_iterator<char>(),
                                     std::istreambuf_iterator<char>(b), std::istreambuf_iterator<char>())) {
                return;
            }
        }
        std::filesystem::path temp = backup(1);
        temp += ".new-" + std::to_string((long long)process_id());
        std::error_code ec;
        std::filesystem::remove(temp, ec);
        bool copied = false;
        {
            std::ifstream in{ path, std::ios::binary };
            std::ofstream out{ temp, std::ios::binary | std::ios::trunc };
            if (in && out) {
                out << in.rdbuf();
                copied = !in.bad() && out.good();
            }
            out.close();
            copied = copied && !out.fail();
        }
        copied = copied && std::filesystem::file_size(temp, ec) == std::filesystem::file_size(path, ec) && !ec &&
            flush_to_disk(temp);
        if (!copied) {
            std::filesystem::remove(temp, ec);
            fprintf(stderr, "[sp] could not back up the Controller Pak file; saving goes on without a new backup\n");
            return;
        }
        // Oldest first: bak2 -> bak3, bak1 -> bak2. A missing one is skipped. If a step fails, no
        // new backup is made; if bak2 -> bak3 worked and bak1 -> bak2 failed, the old .bak3 (the
        // copy this rotation drops anyway) is gone and .bak2 is empty until the next run; likewise
        // .bak1 if the rotation works and the last rename below fails.
        for (int n = 2; n >= 1; n--) {
            const bool there = std::filesystem::exists(backup(n), ec);
            if (ec || (there && !replace_file(backup(n), backup(n + 1)))) {
                std::filesystem::remove(temp, ec);
                fprintf(stderr, "[sp] could not rotate %s; saving goes on without a new backup\n",
                    backup(n).filename().string().c_str());
                return;
            }
        }
        if (!replace_file(temp, backup(1))) {
            std::filesystem::remove(temp, ec);
            fprintf(stderr, "[sp] could not back up the Controller Pak file; saving goes on without a new backup\n");
        }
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

    // The whole image: written to controllerpak.mpk.new-<pid>, then swapped in, so a full disk
    // or a crash never leaves a short pak file behind. The pid keeps a second running copy of
    // the game from writing into this temp file before the rename.
    // Bytes past the 32 KB image (some tools write larger .mpk files) are carried over, so a
    // rewrite never shortens the file; if they cannot be read, the file is not replaced.
    // If no pak file is there, or load_pak made a new pak and has not yet put it on disk, the
    // new one is moved in without replacing. A pak that shows up meanwhile (another copy of
    // the game) is kept, and this copy stops saving rather than write into it.
    bool save_pak(bool inject_failure = false) {
        std::filesystem::path path = pak_path();
        std::filesystem::path temp = path;
        temp += ".new-" + std::to_string((long long)process_id());
        std::error_code ec;
        bool written = false;
        const bool create_only = pak_needs_create || (!std::filesystem::exists(path, ec) && !ec);
        {
            std::ifstream in;
            std::streamoff tail = 0;
            if (!create_only) {
                in.open(path, std::ios::binary | std::ios::ate);
                std::streamoff size = in ? (std::streamoff)in.tellg() : -1;
                if (size < (std::streamoff)pak_size || !in.seekg((std::streamoff)pak_size)) {
                    return false;
                }
                tail = size - (std::streamoff)pak_size;
            }
            // A leftover temp name (an earlier run with this PID) may be a hard link to the
            // live pak: drop that name first, so opening with trunc cannot cut the pak.
            std::error_code temp_error;
            std::filesystem::remove(temp, temp_error);
            if (std::filesystem::exists(temp, temp_error) || temp_error) {
                return false;
            }
            std::ofstream out{ temp, std::ios::binary | std::ios::trunc };
            out.write(reinterpret_cast<const char*>(pak.data()), pak.size());
            // The tail, in 64 KB pieces, so a large file never needs one large buffer. Every
            // piece must come back whole: a short read is an error, not the end of the file.
            std::vector<char> chunk(tail > 0 ? 0x10000 : 0);
            while (tail > 0 && out) {
                std::streamsize want = (std::streamsize)std::min<std::streamoff>(tail, (std::streamoff)chunk.size());
                if (!in.read(chunk.data(), want) || in.gcount() != want) {
                    break;
                }
                out.write(chunk.data(), want);
                tail -= want;
            }
            written = tail == 0;
            out.close();
            written = written && !out.fail() && !inject_failure;
        }
        written = written && flush_to_disk(temp);
        if (!written) {
            std::filesystem::remove(temp, ec);
            return false;
        }
        bool moved;
        if (create_only) {
            moved = move_no_replace(temp, path, true);
        }
        else {
            moved = replace_file(temp, path);
        }
        if (!moved) {
            std::filesystem::remove(temp, ec);
            if (create_only && (std::filesystem::exists(path, ec) || ec) && !pak_write_blocked) {
                pak_write_blocked = true;
                fprintf(stderr, "[sp] a Controller Pak file this copy did not load appeared; it is left as it is and saving is off\n");
            }
            return false;
        }
        pak_needs_create = false;
        return true;
    }

    // Test only. SP_PAK_FAIL=N[:S] makes block write number N (from 1) fail after its new
    // bytes have reached the file, as a flush or close error would. S picks how far the
    // recovery is let go: 1 (default) the in-place restore works; 2 it fails before writing
    // and the whole image is rewritten; 3 that fails too, so the file keeps the new block
    // and the next block write has to repair it. Read once.
    struct FailTest {
        uint32_t nth = 0;
        int stage = 0;
    };
    const FailTest& fail_test() {
        static const FailTest test = [] {
            FailTest t;
            if (const char* v = std::getenv("SP_PAK_FAIL")) {
                t.nth = (uint32_t)std::strtoul(v, nullptr, 10);
                const char* colon = std::strchr(v, ':');
                t.stage = colon ? std::atoi(colon + 1) : 1;
                if (t.stage < 1 || t.stage > 3) {
                    t.stage = 1;
                }
            }
            return t;
        }();
        return test;
    }
    uint32_t block_writes = 0;

    // Set when a failed block write could not be undone on disk: the file may then hold a
    // block the game was told was not written. Until a whole-image write works, every block
    // write rewrites the whole image, so the file and the image come back into step.
    bool pak_disk_stale = false;

    enum class BlockWrite { ok, not_opened, failed };
    enum class Inject { none, after_write, before_write }; // test only

    // Writes block `address` of the image into the file in place. not_opened: the file is
    // not there or is locked, nothing was written. failed: the file may hold some new bytes.
    BlockWrite write_block_in_place(uint32_t address, Inject inject, const uint8_t* previous = nullptr) {
        if (inject == Inject::before_write) {
            return BlockWrite::failed;
        }
        std::fstream file{ pak_path(), std::ios::in | std::ios::out | std::ios::binary };
        if (!file) {
            return BlockWrite::not_opened;
        }
        file.seekp((std::streamoff)address * 32);
        const uint8_t* data = pak.data() + address * 32;
        uint8_t garbled[32];
        if (inject == Inject::after_write) {
            // A garbled partial write: bytes that surely differ from the old block, so the
            // test shows whether the recovery really puts the old block back.
            const uint8_t* base = previous ? previous : data;
            for (int i = 0; i < 32; i++) {
                garbled[i] = (uint8_t)~base[i];
            }
            data = garbled;
        }
        file.write(reinterpret_cast<const char*>(data), 32);
        file.flush();
        file.close();
        return (file.fail() || inject == Inject::after_write) ? BlockWrite::failed : BlockWrite::ok;
    }

    // Test only: says whether the file's first 32 KB now hold exactly the image.
    void report_disk_vs_image(const char* what, uint32_t address) {
        std::array<uint8_t, pak_size> disk{};
        std::ifstream in{ pak_path(), std::ios::binary };
        bool same = in && in.read(reinterpret_cast<char*>(disk.data()), disk.size()) && disk == pak;
        fprintf(stderr, "[sp] pak fail test: %s, block %u, write %u (stage %d); disk %s image%s\n",
            what, address, block_writes, fail_test().stage, same ? "matches" : "DIFFERS FROM", pak_disk_stale ? " (stale, next write rewrites all)" : "");
    }

    // One 32-byte block. The image already holds the new bytes; `previous` is the old block.
    // The game writes a note block by block and the file already holds the whole image, so a
    // block is written in place, not the whole 32 KB file.
    // On failure the old block goes back into the image and the file is put back to match
    // it: first the old 32 bytes in place, else the whole image through a temp file. The
    // game is then told the write failed, and the next start reads what the game last saw.
    bool save_block(uint32_t address, const uint8_t* previous) {
        const FailTest& test = fail_test();
        uint8_t* block = pak.data() + address * 32;
        backup_pak_once();

        if (!pak_disk_stale && !pak_needs_create) {
            // Only in-place writes count for SP_PAK_FAIL: the fault is injected into them.
            block_writes++;
            const bool inject = test.nth != 0 && block_writes == test.nth;
            BlockWrite result = write_block_in_place(address, inject ? Inject::after_write : Inject::none, previous);
            if (inject && result == BlockWrite::not_opened) {
                fprintf(stderr, "[sp] pak fail test: write %u could not open the file, nothing injected\n", block_writes);
            }
            if (result == BlockWrite::ok) {
                return true;
            }
            if (result == BlockWrite::failed) {
                std::memcpy(block, previous, 32);
                Inject restore_inject = (inject && test.stage >= 2) ? Inject::before_write : Inject::none;
                if (write_block_in_place(address, restore_inject) != BlockWrite::ok &&
                    !save_pak(inject && test.stage >= 3)) {
                    pak_disk_stale = true;
                    fprintf(stderr, "[sp] the Controller Pak file may hold a half-written block; the next save rewrites the whole pak\n");
                }
                if (inject) {
                    report_disk_vs_image("write failed", address);
                }
                return false;
            }
            // Not opened: nothing was written, so the whole image below is the only try.
        }
        // The whole image through a temp file and a rename: the file is either the old one
        // or the new one, never a mix.
        if (save_pak()) {
            if (pak_disk_stale) {
                pak_disk_stale = false;
                if (test.nth != 0) {
                    report_disk_vs_image("stale file repaired by a write", address);
                }
            }
            return true;
        }
        std::memcpy(block, previous, 32);
        return false;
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
            // Each copy gets its own name, and the move never replaces a file, so an earlier
            // copy is kept even if it shows up meanwhile; with no free name the pak stays.
            std::filesystem::path bad;
            bool moved = false;
            for (int n = 0; n < 1000 && !moved; n++) {
                bad = path;
                bad += ".bad-" + std::to_string((long long)std::time(nullptr)) + (n > 0 ? "-" + std::to_string(n) : std::string());
                std::error_code exists_error;
                if (!std::filesystem::exists(bad, exists_error) && !exists_error) {
                    moved = move_no_replace(path, bad, false);
                    // Only a name taken meanwhile is worth another try; any other failure repeats.
                    if (!moved && !std::filesystem::exists(bad, exists_error)) {
                        break;
                    }
                }
            }
            if (!moved) {
                pak_write_blocked = true;
                format_pak();
                fprintf(stderr, "[sp] the Controller Pak file could not be read or moved aside; it is left as it is and saving is off\n");
                return;
            }
            fprintf(stderr, "[sp] the Controller Pak file could not be read; kept as %s, a new pak was made\n", bad.filename().string().c_str());
        }
        format_pak();
        pak_needs_create = true;
        // No readable pak existed before this run (an unreadable one is kept as .bad-*), so there is
        // nothing to back up: a blank pak copied to
        // .bak1 would only push an older, real save out of .bak3.
        pak_backed_up = true;
        if (!save_pak()) {
            // No file is there now, so the next block write tries the whole image again.
            fprintf(stderr, "[sp] could not write the Controller Pak file; the next save tries again\n");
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
    // After error 4 the game may not write again soon; a read also tries to put the file
    // back in step. Only while the file is known to differ, so the normal read stays free;
    // and only every 64th such read, so a disk that keeps failing is not hit on every block.
    static uint32_t stale_reads = 0;
    // (A stale file means a block write already ran this session, so its backup is made.)
    if (pak_disk_stale && !pak_write_blocked && (stale_reads++ % 64) == 0 && save_pak()) {
        pak_disk_stale = false;
        if (fail_test().nth != 0) {
            report_disk_vs_image("stale file repaired on a read", address);
        }
    }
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
        if (pak_write_blocked || !save_block(address, previous)) {
            // save_block has put the old block back in the image (and on disk if it could).
            std::memcpy(pak.data() + address * 32, previous, 32);
            // Tell the game: it then reports the save as failed instead of successful.
            constexpr int PFS_ERR_CONTRFAIL = 4;
            static bool logged = false;
            if (!logged) {
                logged = true;
                fprintf(stderr, "[sp] could not write the Controller Pak file (disk full or file locked?)\n");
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
