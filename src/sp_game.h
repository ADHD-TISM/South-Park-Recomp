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
    // The graphics device is lost (RT64's RenderDeviceLost): logs it, tells the player and ends
    // the process with gpu_lost_exit_code (in recomplauncher.json). Does not return. Any thread.
    constexpr int gpu_lost_exit_code = 6;
    [[noreturn]] void gpu_lost(const char* where, uint32_t code, uint32_t reason);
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

    // The game's CONTROL TYPE (Options): 0 TO-ROCK (stick looks and turns, C buttons move and
    // sidestep; the default), 1 BROWN-EYE (stick moves and turns, C up / C down look down / up).
    // Byte 0x800CD240 for player 1, found by RAM dumps while toggling it. Where players 2 to 4
    // keep theirs is not known (0x800CD241 is the index of the controller that pressed A or
    // Start, not a layout), so they count as TO-ROCK. The game thread writes the byte with a
    // plain store; a one-byte read cannot tear, so it is read relaxed without a lock.
    inline int control_type(int port) {
        if (rdram_base == nullptr || port != 0) {
            return 0;
        }
        const uint8_t value = std::atomic_ref<uint8_t>(rdram_base[0x000CD240u ^ 3]).load(std::memory_order_relaxed);
        return value == 1 ? 1 : 0;
    }
}

#endif
