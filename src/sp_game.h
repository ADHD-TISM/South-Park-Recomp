#ifndef SP_GAME_H
#define SP_GAME_H

#include <atomic>
#include <cstdint>

#include "recomp.h"

// Layout constants. Keep in step with tools/mksyms.py (SECTIONS) and NOTES.md.
namespace sp {
    constexpr uint32_t main_rom = 0x1000;
    constexpr uint32_t main_vram = 0x00200400;   // TLB view of KSEG0 0x80000400
    constexpr uint32_t main_size = 0xC1C00;
    constexpr uint32_t paged_rom = 0xC4000;
    constexpr uint32_t paged_vram = 0x00400000;
    constexpr uint32_t paged_size = 0x16F10;

    constexpr uint64_t rom_hash = 0x79EF0861E009BE64ULL; // XXH3-64 of the big-endian ROM
    inline const char8_t* const game_id = u8"southpark.n64.us.1.0";

    // Print a symbolised stack on an unhandled exception (sp_crash.cpp).
    void install_crash_handler();
    // RDRAM base, for crash reports. Set at boot.
    extern uint8_t* rdram_base;

    // AI interrupt model, called once per VI (sp_os.cpp).
    void audio_vi_tick();

    // Print the recent sp_debug3 events (sp_os.cpp).
    void dump_debug_ring();

    // Window width / height, written by the window thread (main.cpp). 0 until the window exists.
    extern std::atomic<float> window_aspect;

    // Test aid: set to have the game's own level end routine called at the next RSP task
    // (sp_os.cpp). Set by SP_AUTOPLAY in main.cpp.
    extern std::atomic_bool level_end_request;

    // Set when the game resumes after the settings menu held it: the stall detector then
    // starts counting again (sp_os.cpp).
    extern std::atomic_bool stall_reset;

    // Graphics tasks the game has submitted: one per game frame (sp_os.cpp). Time base of the
    // "!n" steps of SP_PAD_SCRIPT and of SP_PAD_RECORD (main.cpp).
    extern std::atomic<uint32_t> gfx_tasks;

    // Pictures the renderer has shown (swap chain presents, Match display's in-between pictures
    // included) since start (sp_render.cpp). With gfx_tasks, feeds the FPS counter.
    uint64_t presented_pictures();

    // Put a thread context in FR=1 FPU mode (sp_os.cpp).
    void enable_fr_mode(uint8_t* rdram, recomp_context* ctx);
}

#endif
