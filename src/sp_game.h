#ifndef SP_GAME_H
#define SP_GAME_H

#include <atomic>
#include <cstdint>
#include <filesystem>

#include "recomp.h"

// Layout constants and game addresses of the two releases. SP_REGION_BR is set by CMake for
// the Brazilian program. Keep in step with tools/mksyms.py (LAYOUTS) and NOTES.md. Addresses
// in comments and in NOTES.md are the USA ones; tools/mapaddr.py gives the Brazilian ones.
namespace sp {
    constexpr uint32_t main_rom = 0x1000;
    constexpr uint32_t main_vram = 0x00200400;   // TLB view of KSEG0 0x80000400
    constexpr uint32_t paged_rom = 0xC4000;
    constexpr uint32_t paged_vram = 0x00400000;
#ifdef SP_REGION_BR
    #define SP_FUNC_GAME_MAIN func_00209C68
    #define SP_FUNC_LEVEL_END func_00407AD4
    #define SP_FUNC_MAP_CONTROLS func_0022BE18
    constexpr uint32_t main_size = 0xC3000;
    constexpr uint32_t paged_size = 0x16EA0;
    constexpr uint32_t bss_start = 0xC4000, bss_end = 0x120000; // physical

    constexpr uint64_t rom_hash = 0x9BEF8AC4D8B4B0DBULL; // XXH3-64 of the big-endian ROM
    inline const char8_t* const game_id = u8"southpark.n64.br.1.0";
    inline const char* const rom_file_name = "South Park (Brazil).z64";
    inline const char* const rom_title = "South Park (Brazil)";
    inline const char* const rom_code = "NDTB"; // game code in the ROM header
    inline const char* const other_rom_code = "NDTE"; // the other release, which has its own download
    inline const char* const other_rom_title = "South Park (USA)";
    inline const char* const other_download = "South Park: Recompiled";
    inline const char* const rom_description = "South Park (Brazil), SHA-1 26623418F8C6F271BA36B68EAECB18DB19563B2B";
    inline const char* const program_title = "South Park: Recompiled (Brazil)";
    inline const wchar_t* const program_title_wide = L"South Park: Recompiled (Brazil)";
    inline const char* const pak_file_name = "controllerpak-br.mpk"; // never the USA game's saves

    // Game variables. Physical addresses (offsets from rdram_base), unless noted.
    namespace ram {
        constexpr uint32_t mode = 0xCF834;
        constexpr uint32_t cutscene = 0xB0D54;
        constexpr uint32_t episode = 0xC6200;
        constexpr uint32_t stage = 0xC6204;
        constexpr uint32_t menu_depth = 0xCE9B0;
        constexpr uint32_t menu = 0xCE9A0;
        constexpr uint32_t paused = 0xCF850;
        constexpr uint32_t rumble_float = 0xADA70;
        constexpr uint32_t rumble_blocks = 0xE63A8;
        constexpr uint32_t cheats_unlocked = 0xCF714;
        constexpr uint32_t cheats_on = 0xCF710;
        constexpr uint32_t control_type = 0xCF730;
        constexpr uint32_t player_pointer = 0x800CE358;  // KSEG0
        constexpr uint32_t retraces = 0xCF870;           // retraces per game update (Native 60 sets 1)
        constexpr uint32_t step = 0xAB6B8;               // float game step, 0.25 a retrace
        constexpr uint32_t main_loop_queue = 0x800CF888; // KSEG0
        constexpr uint32_t menu_table_save = 0x00416A78; // paged segment
        constexpr uint32_t menu_table_pak = 0x00415EB8;  // paged segment
    }
#else
    #define SP_FUNC_GAME_MAIN func_00209C34
    #define SP_FUNC_LEVEL_END func_004078AC
    #define SP_FUNC_MAP_CONTROLS func_0022BDA0
    constexpr uint32_t main_size = 0xC1C00;
    constexpr uint32_t paged_size = 0x16F10;
    constexpr uint32_t bss_start = 0xC2000, bss_end = 0x11E000; // physical

    constexpr uint64_t rom_hash = 0x79EF0861E009BE64ULL; // XXH3-64 of the big-endian ROM
    inline const char8_t* const game_id = u8"southpark.n64.us.1.0";
    inline const char* const rom_file_name = "South Park (USA).z64";
    inline const char* const rom_title = "South Park (USA)";
    inline const char* const rom_code = "NDTE"; // game code in the ROM header
    inline const char* const other_rom_code = "NDTB"; // the other release, which has its own download
    inline const char* const other_rom_title = "South Park (Brazil)";
    inline const char* const other_download = "South Park: Recompiled (Brazil)";
    inline const char* const rom_description = "South Park (USA), SHA-1 42D7350D1F9040C5546F481C4D650B99A23AADBC";
    inline const char* const program_title = "South Park: Recompiled";
    inline const wchar_t* const program_title_wide = L"South Park: Recompiled";
    inline const char* const pak_file_name = "controllerpak.mpk";

    // Game variables. Physical addresses (offsets from rdram_base), unless noted.
    namespace ram {
        constexpr uint32_t mode = 0xCD344;
        constexpr uint32_t cutscene = 0xB0D34;
        constexpr uint32_t episode = 0xC4200;
        constexpr uint32_t stage = 0xC4204;
        constexpr uint32_t menu_depth = 0xCC4C0;
        constexpr uint32_t menu = 0xCC4B0;
        constexpr uint32_t paused = 0xCD360;
        constexpr uint32_t rumble_float = 0xADA50;
        constexpr uint32_t rumble_blocks = 0xE3EB0;      // 4 blocks, 0x230 apart
        constexpr uint32_t cheats_unlocked = 0xCD224;
        constexpr uint32_t cheats_on = 0xCD220;
        constexpr uint32_t control_type = 0xCD240;
        constexpr uint32_t player_pointer = 0x800CBE68;  // KSEG0
        constexpr uint32_t retraces = 0xCD380;           // retraces per game update (Native 60 sets 1)
        constexpr uint32_t step = 0xAB698;               // float game step, 0.25 a retrace
        constexpr uint32_t main_loop_queue = 0x800CD398; // KSEG0
        constexpr uint32_t menu_table_save = 0x00416A60; // paged segment
        constexpr uint32_t menu_table_pak = 0x00415EA0;  // paged segment
    }
#endif

    // Print a symbolised stack on an unhandled exception (sp_crash.cpp).
    void install_crash_handler();
    // A crash also writes <folder>\southpark.dmp (a small minidump). Call once at start, before
    // the game threads run. `log_here`: this run's log is <folder>\southpark.log (not a console
    // or a redirect); only then does a crash show the crash box.
    void set_crash_dump_folder(const std::filesystem::path& folder, bool log_here);
    // The crash box: after a crash report the game starts itself again as
    // "<exe> --crash-box <folder>", a small process that tells the player where the log and the
    // minidump are and offers to open the folder. main() calls this first; true: this run was
    // the crash box, and main returns.
    bool crash_box_main(int argc, char** argv);
    // The graphics device is lost (RT64's RenderDeviceLost): logs it, tells the player and ends
    // the process with gpu_lost_exit_code (in recomplauncher.json). Does not return. Any thread.
    constexpr int gpu_lost_exit_code = 6;
    [[noreturn]] void gpu_lost(const char* where, uint32_t code, uint32_t reason);
    // Call just before ultramodern::quit(): if the exit is not done in 15 s (a graphics driver that never
    // returns), the process ends anyway.
    void limit_exit();
    // gpu_lost leaves this file in the logs folder: the next run then records the card's last steps
    // (RT64's renderDeviceTrace), so a second report says where the card stopped.
    inline const wchar_t* const gpu_lost_file = L"gpu-lost.txt";
    // Set by main before the renderer starts: record the card's last steps in this run. The renderer
    // clears it if it has no record (Vulkan).
    inline std::atomic_bool gpu_trace{ false };
    // Writes that record to the log, if this run has one (sp_render.cpp).
    void gpu_log_last_steps();
    // RDRAM base, for crash reports. Set at boot.
    extern uint8_t* rdram_base;

    // AI interrupt model, called once per VI (sp_os.cpp).
    void audio_vi_tick();

    // Modern controls (control_style = modern): what player port + 1 asks for right now, read when
    // the game is about to move that player (sp_modern.cpp). False: not in this style, or not in
    // play. Rates are radians a second, steps (the mouse) radians; right and up are above 0.
    struct ModernInput {
        float move_x = 0.0f, move_y = 0.0f;   // -1..1: sidestep right, walk forward
        float yaw_rate = 0.0f, pitch_rate = 0.0f;
        float yaw_step = 0.0f, pitch_step = 0.0f;
    };
    bool read_modern_input(int port, ModernInput& in);   // main.cpp, game thread

    // Print the recent sp_debug3 events (sp_os.cpp).
    void dump_debug_ring();

    // Window width / height, written by the window thread (main.cpp). 0 until the window exists.
    extern std::atomic<float> window_aspect;
    extern std::atomic_bool native60;   // frame rate "native": the game updates every retrace in story play (sp_os.cpp)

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
    uint64_t late_pictures();   // more than half a picture time late, only counted while in-between pictures are made
    // The most frames handed to the renderer but not yet drawn (render) and not yet fully shown
    // (present) since the last read; reading resets them (sp_render.cpp). For log_level = verbose.
    uint32_t take_render_backlog();
    uint32_t take_present_backlog();
    // How often send_dl's wait for the previous frame gave up (200 ms) since the last read.
    uint32_t take_frame_wait_timeouts();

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
        const uint8_t value = std::atomic_ref<uint8_t>(rdram_base[ram::control_type ^ 3]).load(std::memory_order_relaxed);
        return value == 1 ? 1 : 0;
    }
}

#endif
