// South Park (N64) recompiled: program entry, window, audio, input.
// Window, audio and startup code follow Zelda64Recomp's main.cpp, without its UI.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cinttypes>
#include <climits>
#include <algorithm>
#include <array>
#include <utility>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <mutex>
#include <chrono>
#include <condition_variable>
#include <thread>
#include <stdexcept>
#include <string>
#include <vector>

#define SDL_MAIN_HANDLED
#include "SDL.h"
#include "miniz.h"
#include "miniz_zip.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <shellapi.h>
#include <io.h>
#include <timeapi.h>
#include "SDL_syswm.h"
#else
#include <sys/stat.h>
#include "sp_posix.h"
#endif

#include "ultramodern/ultra64.h"
#include "ultramodern/ultramodern.hpp"
#include "ultramodern/config.hpp"
#include "librecomp/game.hpp"
#include "librecomp/overlays.hpp"
#include "librecomp/rsp.hpp"

#include "sp_audio.h"
#include "sp_game.h"
#include "sp_render.h"
#include "sp_settings.h"
#include "sp_menu.h"
#include "sp_n64pad_sdl.h"
#include "sp_logpriv.h"
#include "sp_shot.h"

#include "recomp_overlays.inl"   // RecompiledFuncs/ or RecompiledFuncs.br/, see CMakeLists.txt

static const std::string version_string = "0.3.9";

extern "C" void recomp_entrypoint(uint8_t* rdram, recomp_context* ctx);
// Holds back the game's retrace message (events.cpp in ultramodern).
extern std::atomic_bool ultramodern_hold_retrace;
// The runtime's ROM hash check (librecomp recomp.cpp): XXH3-64 of the .z64 bytes.
bool check_hash(const std::vector<uint8_t>& rom_data, uint64_t expected_hash);

namespace {
    SDL_Window* window = nullptr;
    // Gamepads by N64 port. Port 1 also takes the keyboard.
    std::array<SDL_GameController*, 4> pads{};
    std::array<bool, 4> n64_pads{};   // that gamepad is an N64-style one (sp_n64pad.h); as pads[], guarded by pads_mutex

    // SP_PORTS=n reports n ports as connected even without gamepads (menu tests).
    int forced_ports() {
        static const int count = [] {
            const char* env = std::getenv("SP_PORTS");
            return env ? std::atoi(env) : 1;
        }();
        return count;
    }
    std::filesystem::path rom_path;
    // --prepare: RecompLauncher's setup step. Checks the ROM and stores the runtime's copy, with
    // no window, and prints progress lines to stdout (see run_prepare).
    bool prepare_mode = false;
    std::atomic<float> main_volume{ 1.0f }; // written by the window thread, read for each audio buffer
    // Guards pads[]: the window thread opens and closes gamepads, the game thread reads them
    // and sends rumble. Without it a pad that disconnects mid-read leaves a closed handle in use.
    std::mutex pads_mutex;
    // Settings-menu stick latches, one per gamepad (SDL instance id) and axis. Window thread.
    std::map<SDL_JoystickID, std::array<int, 4>> menu_latches;
    // Per gamepad (left, right trigger): may answer the CONTROLS page's wait for a button, because
    // the trigger was at rest when the wait began or has been since. Window thread.
    std::map<SDL_JoystickID, std::array<bool, 2>> trigger_armed;

    // Mouse play (window thread writes, game thread reads): captured = SDL relative mode is on.
    std::atomic_bool mouse_captured{ false };
    // Motion since the last read of port 1, x in the high and y in the low 32 bits, so one
    // event's x and y always reach the same read.
    std::atomic<uint64_t> mouse_motion{ 0 };
    std::atomic<uint32_t> mouse_epoch{ 0 };         // counts captures and releases
    std::atomic_uint mouse_buttons{ 0 };            // bit 0 left, 1 middle, 2 right
    std::atomic_bool mouse_on{ true };
    std::atomic_int mouse_speed{ 50 };
    std::atomic_bool mouse_invert{ false };
    std::atomic_bool invert_look_now{ false };      // sp::settings().invert_look, for the game thread
    // Bit n set: at its next read, controller port n holds back the buttons held at that moment
    // until each is let go (other buttons pass at once). Set while the settings menu is open,
    // whose closing key (Enter, A) may also be a game button. get_input clears the bit it uses.
    std::atomic<uint32_t> swallow_ports{ 0 };
    // The N64 buttons each port holds back (above). Guarded by pads_mutex; for ports 2 to 4,
    // cleared with the port's swallow bit when a gamepad comes or goes, so a new pad inherits
    // nothing (port 1 keeps it: the keyboard and mouse share that port).
    uint16_t held_back[4] = {};
    // Alt+Enter was pressed: the keyboard's Return is not a game key until it is let go, even
    // if Alt is let go first. Window thread only (on_windows_message, update_gfx); get_input
    // sees it through KeySnapshot::skip_return.
    bool return_held_back = false;
    // The keyboard as the window thread left it after its last event loop (update_gfx). SDL
    // changes its own key array and the window flags while the window thread pumps events, so
    // the game thread (get_input) reads this copy instead. Guarded by key_snapshot_mutex.
    struct KeySnapshot {
        std::array<Uint8, SDL_NUM_SCANCODES> keys{};
        bool focused = false;       // the window has keyboard focus
        bool skip_return = false;   // Return is not a game key (Alt held, or return_held_back)
        // The settings menu is open, or a key went to it since this copy was taken (menu_key
        // sets it at once). get_input treats the menu as open until the next copy, so a port's
        // swallow bit is used up only against keys that include the menu's closing key.
        bool menu_open = false;
    };
#ifdef _WIN32
    HWND window_hwnd = nullptr;
    // F12 saves the window's picture here (<data>\screenshots). Set once in main.
    std::filesystem::path screenshot_dir;
    // Window thread: SDL calls this for each Windows message its event pump takes from the
    // queue, in arrival order, before TranslateMessage and before update_gfx handles the SDL
    // events of that pump. It ends return_held_back (set by the Alt+Enter key event) on the main
    // Return key's real messages: a key-up, or a fresh press (previous state up, bit 30), which
    // means it was let go in between (also when it was let go while another window had focus,
    // which sends no key-up here). SDL's own events cannot do this: when focus leaves, SDL
    // sends a Return key-up while the key is still held, and after focus returns its first key
    // repeat comes as a new press. Keypad Enter (extended key, bit 24) is a different key.
    void SDLCALL on_windows_message(void*, void* hwnd, unsigned int message, Uint64 w_param, Sint64 l_param) {
        if (hwnd != window_hwnd || w_param != VK_RETURN || (l_param & (1LL << 24)) != 0) {
            return;
        }
        const bool key_up = message == WM_KEYUP || message == WM_SYSKEYUP;
        const bool fresh_press = (message == WM_KEYDOWN || message == WM_SYSKEYDOWN) && (l_param & (1LL << 30)) == 0;
        if (key_up || fresh_press) {
            return_held_back = false;
        }
    }
#endif
    std::mutex key_snapshot_mutex;
    KeySnapshot key_snapshot;
    // SDL calls this on the thread that queues each event (key and window events: the window
    // thread; the lock covers any other caller), also inside Windows' own loop while
    // the window is moved or resized, when update_gfx does not run and publish. A key let go, or
    // focus lost, leaves the published copy at once. Only removals: a copy may lose a key before
    // its event is handled, never gain one (Alt+Enter needs the key-down handled first).
    int SDLCALL on_sdl_event(void*, SDL_Event* event) {
        if (event->type == SDL_KEYUP) {
            const int code = (int)event->key.keysym.scancode;
            if (code >= 0 && code < SDL_NUM_SCANCODES) {
                std::lock_guard snapshot_lock{ key_snapshot_mutex };
                key_snapshot.keys[code] = 0;
            }
        }
        else if (event->type == SDL_WINDOWEVENT && event->window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
            std::lock_guard snapshot_lock{ key_snapshot_mutex };
            key_snapshot.focused = false;
        }
        return 1;
    }
    std::atomic_int turn_percent{ 100 }, look_percent{ 100 };   // turn_sensitivity, look_sensitivity
    std::atomic_int deadzone_percent{ 15 };                      // deadzone
    // control_style = modern: sp::read_modern_input turns the view, so get_input leaves the N64
    // stick at rest in play.
    std::atomic_bool modern_on{ false }, modern_invert{ false };
    std::atomic_bool modern_look_hold{ false };   // a key went to the settings menu: look keys held now do not count
    std::atomic_int wheel_steps{ 0 };   // mouse wheel steps not yet pressed as next / previous weapon
    // The last controller read of each port in play (game thread; the runtime reads controllers
    // on another game thread than the player update): N64 buttons, and the test scripts' stick.
    std::atomic<uint16_t> modern_buttons[4]{};
    std::atomic<float> modern_script_x{ 0.0f }, modern_script_y{ 0.0f };
    // The game's own stick dead zone: it zeroes each axis below 5 of 80 (funcs_13.c).
    constexpr float game_stick_dead = 5.0f / 80.0f;
    std::atomic_bool log_verbose{ false };                       // log_level = verbose
    std::atomic<uint32_t> log_verbose_epoch{ 0 };                // counts switches to verbose
    // Per port: SDL_GetTicks() of the last read in which its gamepad was used (a button, a
    // trigger or a stick past 30 %); 0 never. A pad used in the last minute that is unplugged
    // pauses the game in the settings menu; an idle one (a second pad left on) does not.
    std::array<std::atomic<uint32_t>, 4> pad_used_at{};
    // Per port, under pads_mutex: SDL_GetTicks() of the game's last rumble command, and whether
    // a stop is still owed for it (stop_rumble_after_pulses).
    uint32_t rumble_sent_at[4] = {};
    bool rumble_stop_owed[4] = {};

    // Window thread, every frame: 300 ms after the game's last rumble command, stop the motors
    // with two commands. SDL ends a timed rumble with one "off" command when its time runs
    // out, and skips an "off" it thinks was already sent; a lost one left an Xbox pad rumbling.
    void stop_rumble_after_pulses() {
        std::lock_guard pad_lock{ pads_mutex };
        const uint32_t now = SDL_GetTicks();
        for (int port = 0; port < 4; port++) {
            // Signed: the rumble test sets a time 200 ms ahead of now.
            if (rumble_stop_owed[port] && (int32_t)(now - rumble_sent_at[port]) >= 300) {
                rumble_stop_owed[port] = false;
                if (pads[port] != nullptr) {
                    SDL_GameControllerRumble(pads[port], 1, 1, 0);   // differs from 0, so SDL sends it
                    SDL_GameControllerRumble(pads[port], 0, 0, 0);
                }
            }
        }
    }

    // A player's gamepad went away (window thread, from SDL_CONTROLLERDEVICEREMOVED, after
    // pads_mutex is let go). `used` was taken from pad_used_at under that lock.
    void pad_lost(int port, uint32_t used) {
        const uint32_t now = SDL_GetTicks();
        if (used == 0 || now - used > 60000 || sp::menu::is_open()) {
            fprintf(stderr, "[pad] port %d's gamepad was disconnected (%s: no pause)\n", port + 1,
                sp::menu::is_open() ? "the menu is open" : "not used in the last minute");
            return;
        }
        fprintf(stderr, "[pad] player %d's gamepad was disconnected: the game pauses\n", port + 1);
        sp::menu::open_with_note("Player " + std::to_string(port + 1) + "'s gamepad was disconnected");
    }

    // SDL 2.26 can report one Xbox gamepad twice when it is switched on during the game: once from
    // its RAWINPUT driver and once from Windows.Gaming.Input (SDL issues 4914 and 7948). It was
    // then player 1 and player 2, and each press moved the menu two rows. RAWINPUT sees every Xbox
    // gamepad, so the other copy is the extra one. `driver` is the GUID's byte 14.
    struct PadId { char driver; uint16_t vendor, product; };
    constexpr bool extra_copy_of(PadId extra, PadId pad) {
        // 045E:02FF is Windows' stand-in id for a wired Xbox One pad; a wireless 360 pad has product 0
        // in Windows.Gaming.Input.
        return extra.driver == 'w' && pad.driver == 'r' &&
            ((extra.vendor == pad.vendor && (extra.product == pad.product || extra.product == 0)) ||
             (pad.vendor == 0x045E && pad.product == 0x02FF));
    }
    static_assert(extra_copy_of({ 'w', 0x045E, 0x0B12 }, { 'r', 0x045E, 0x0B12 }));
    static_assert(extra_copy_of({ 'w', 0x045E, 0x02EA }, { 'r', 0x045E, 0x02FF }));
    static_assert(!extra_copy_of({ 'r', 0x045E, 0x0B12 }, { 'r', 0x045E, 0x0B12 }));   // two pads of one model
    static_assert(!extra_copy_of({ 'w', 0x046D, 0xC262 }, { 'r', 0x045E, 0x0B12 }));

    // The window thread only (it alone changes pads).
    bool from_n64_pad(SDL_JoystickID id) {
        for (int port = 0; port < 4; port++) {
            if (pads[port] != nullptr && n64_pads[port] && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pads[port])) == id) {
                return true;
            }
        }
        return false;
    }

    // The control a gamepad pressed, as the pad_* lists name it.
    const char* pad_list_name(SDL_JoystickID id, const char* sdl_name) {
        return from_n64_pad(id) ? sp::n64_pad_name(sdl_name, modern_on.load(std::memory_order_relaxed)) : sdl_name;
    }

    // Gives the gamepad at SDL's device index a port, unless it has one. pads_mutex held.
    void open_pad(int index) {
        const SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(index);
        const PadId added{ (char)SDL_JoystickGetDeviceGUID(index).data[14], SDL_JoystickGetDeviceVendor(index), SDL_JoystickGetDeviceProduct(index) };
        int slot = -1;
        bool replaces = false;
        for (int port = 0; port < 4; port++) {
            if (pads[port] == nullptr) {
                if (slot < 0) {
                    slot = port;
                }
                continue;
            }
            SDL_Joystick* stick = SDL_GameControllerGetJoystick(pads[port]);
            if (SDL_JoystickInstanceID(stick) == id) {
                return;
            }
            const PadId open{ (char)SDL_JoystickGetGUID(stick).data[14], SDL_JoystickGetVendor(stick), SDL_JoystickGetProduct(stick) };
            if (extra_copy_of(added, open)) {
                static SDL_JoystickID logged = -1;
                if (std::exchange(logged, id) != id) {
                    fprintf(stderr, "[pad] port %d's gamepad was reported twice: the second copy is not used\n", port + 1);
                }
                return;
            }
            if (!replaces && extra_copy_of(open, added)) {
                slot = port;   // the copy on this port goes, once the better one is open
                replaces = true;
            }
        }
        if (slot < 0) {
            return;
        }
        const bool n64 = sp::map_n64_pad(index);
        SDL_GameController* pad = SDL_GameControllerOpen(index);
        fprintf(stderr, "[pad] port %d: %s (%04X:%04X, driver %c)%s\n", slot + 1, pad != nullptr ? "gamepad connected" : SDL_GetError(),
            added.vendor, added.product, added.driver > ' ' ? added.driver : '-', replaces ? ", reported twice" : "");
        if (pad == nullptr) {
            return;
        }
        if (replaces) {
            SDL_GameControllerClose(pads[slot]);
        }
        pads[slot] = pad;
        n64_pads[slot] = n64;
        if (slot == 0) {
            sp::menu::set_n64_pad(n64);
        }
        pad_used_at[slot].store(0);   // a pad that arrives is not in use yet
        // Port 1 also carries the keyboard and mouse: its hold stays.
        if (slot != 0) {
            held_back[slot] = 0;
            swallow_ports.fetch_and(~(1u << slot));
        }
    }

    // Window thread: a gamepad arrived (SDL_CONTROLLERDEVICEADDED). Every device is looked at, not
    // the event's index: another pad that arrived before the event was read can have moved it.
    void pads_added() {
        // SP_NOPAD: scripted runs leave the gamepad alone (no input, no rumble).
        if (std::getenv("SP_NOPAD") != nullptr) {
            return;
        }
        std::lock_guard pad_lock{ pads_mutex };
        SDL_LockJoysticks();
        for (int i = 0; i < SDL_NumJoysticks(); i++) {
            if (SDL_IsGameController(i)) {
                open_pad(i);
            }
        }
        SDL_UnlockJoysticks();
    }

    uint64_t pack_motion(int32_t x, int32_t y) {
        return ((uint64_t)(uint32_t)x << 32) | (uint32_t)y;
    }

    void add_mouse_motion(int x, int y) {
        uint64_t old = mouse_motion.load(std::memory_order_relaxed);
        uint64_t next;
        do {
            next = pack_motion((int32_t)(old >> 32) + x, (int32_t)(uint32_t)old + y);
        } while (!mouse_motion.compare_exchange_weak(old, next, std::memory_order_relaxed));
    }

    // Window thread: when the CONTROLS page starts waiting for a gamepad button, note which
    // triggers are at rest; a trigger held at that moment must be let go before it counts.
    void arm_triggers_on_new_wait() {
        static bool waiting_before = false;
        const bool waiting = sp::menu::capturing() == 1;
        if (waiting && !waiting_before) {
            std::lock_guard pad_lock{ pads_mutex };
            trigger_armed.clear();
            for (SDL_GameController* pad : pads) {
                if (pad != nullptr) {
                    const SDL_JoystickID id = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad));
                    trigger_armed[id] = { SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) < 8000,
                                          SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) < 8000 };
                }
            }
        }
        waiting_before = waiting;
    }

    // Window thread: end the mouse capture (SDL relative mode) and drop held buttons.
    void release_mouse() {
        if (mouse_captured.exchange(false)) {
            SDL_SetRelativeMouseMode(SDL_FALSE);
            mouse_epoch.fetch_add(1);
        }
        mouse_buttons.store(0);
        mouse_motion.store(0);
    }
    // Widescreen applies now: the setting is "expand" and the game is not on a 4:3 screen (below).
    std::atomic_bool wide_now{ false };
    std::atomic_bool play_now{ false };   // gameplay: the only time the frame rate setting applies (make_graphics_config)
    std::atomic_int rumble_calls{ 0 }, rumble_on_calls{ 0 }; // the game's motor requests so far
    std::atomic_bool game_start_requested = false;

    void message_box(const char* msg) {
        fprintf(stderr, "%s\n", sp::log_redact(msg).c_str()); // the box keeps the whole path
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, sp::program_title, msg, nullptr);
    }

    // Exit codes (listed in recomplauncher.json): 1 = start-up error, 3 = ROM missing or wrong,
    // 4 = a crash report hung (sp_crash.cpp), 5 = the kept ROM copy could not be read (in use),
    // 6 = the graphics device was lost (sp_crash.cpp).
    constexpr int exit_code_rom = 3;
    constexpr int exit_code_rom_busy = 5;

    [[noreturn]] void exit_error(const std::string& msg, int code = EXIT_FAILURE) {
        if (prepare_mode) {
            // The setup step has no window: the launcher shows the last lines printed (with the
            // data and profile folders hidden, as players copy them into bug reports).
            printf("%s\n", sp::log_redact(msg).c_str());
            fflush(stdout);
            fflush(stderr);
            _exit(code); // the reason stays the last line printed
        }
        else if (std::getenv("RECOMPLAUNCHER") != nullptr) {
            // RecompLauncher shows its own message for the exit code; a box would block it.
            fprintf(stderr, "%s\n", sp::log_redact(msg).c_str());
        }
        else {
            message_box(msg.c_str());
        }
        std::exit(code);
    }

    // Without a console or a redirect (the release build has no console window), and always
    // under RecompLauncher, the log goes to <data>/logs/southpark.log. One older log is kept.
    // The log file stderr was reopened to (empty: stderr is a console or a redirect), for Copy log.
    std::filesystem::path log_file;

    // A file another program (or this one's stderr) may have open for writing.
    FILE* open_shared(const std::filesystem::path& path) {
#ifdef _WIN32
        return _wfsopen(path.c_str(), L"rb", _SH_DENYNO);
#else
        return std::fopen(path.c_str(), "rbe");
#endif
    }

    void open_log_file(const std::filesystem::path& data_dir) {
#ifdef _WIN32
        HANDLE handle = GetStdHandle(STD_ERROR_HANDLE);
        bool have_stderr = handle != nullptr && handle != INVALID_HANDLE_VALUE && _fileno(stderr) >= 0;
        if (have_stderr && std::getenv("RECOMPLAUNCHER") == nullptr) {
            return;
        }
        std::error_code ec;
        std::filesystem::path dir = data_dir / "logs";
        std::filesystem::create_directories(dir, ec);
        std::filesystem::path log = dir / "southpark.log";
        std::filesystem::rename(log, dir / "southpark.prev.log", ec);
        if (_wfreopen(log.c_str(), L"w", stderr) == nullptr) {
            return;
        }
        setvbuf(stderr, nullptr, _IONBF, 0);
        log_file = log;
        if (_wfreopen(L"NUL", L"w", stdout) != nullptr) {
            _dup2(_fileno(stderr), _fileno(stdout));
            setvbuf(stdout, nullptr, _IONBF, 0);
        }
#else
        // A desktop start has no terminal, and its stderr goes to the system's journal or nowhere.
        // A redirect to a file and a pipe count as a place for the log.
        struct stat to{};
        const bool have_stderr = isatty(STDERR_FILENO) ||
            (fstat(STDERR_FILENO, &to) == 0 && (S_ISREG(to.st_mode) || S_ISFIFO(to.st_mode)));
        if (have_stderr && std::getenv("RECOMPLAUNCHER") == nullptr) {
            return;
        }
        std::error_code ec;
        const std::filesystem::path dir = data_dir / "logs";
        std::filesystem::create_directories(dir, ec);
        const std::filesystem::path log = dir / "southpark.log";
        std::filesystem::rename(log, dir / "southpark.prev.log", ec);
        const int fd = open(log.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
        if (fd < 0) {
            return;
        }
        dup2(fd, STDERR_FILENO);
        dup2(fd, STDOUT_FILENO);
        close(fd);
        log_file = log;
#endif
    }

    // A path as UTF-8 text. path::string() converts to the ANSI code page and throws on
    // names it cannot hold (a user folder in another script).
    std::string path_text(const std::filesystem::path& path) {
        std::u8string text = path.u8string();
        return std::string(text.begin(), text.end());
    }

    std::filesystem::path program_dir() {
#ifdef _WIN32
        wchar_t buf[MAX_PATH];
        GetModuleFileNameW(nullptr, buf, MAX_PATH);
        return std::filesystem::path(buf).parent_path();
#else
        std::error_code ec;
        const std::filesystem::path program = std::filesystem::read_symlink("/proc/self/exe", ec);
        return ec ? std::filesystem::current_path() : program.parent_path();
#endif
    }

    // ------------------------------------------------------------------ gfx
    ultramodern::gfx_callbacks_t::gfx_data_t create_gfx() {
#ifdef _WIN32
        SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
#endif
        SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) > 0) {
            exit_error(std::string("Failed to initialize SDL2: ") + SDL_GetError());
        }
        return {};
    }

    // The monitors by their own names, as SDL gives them (Windows: the monitor's friendly name,
    // e.g. "Dell AW3418DW", the same across starts, unlike \\.\DISPLAYn). A name that two
    // monitors share gets " (2)", " (3)" on the later ones. Printable ASCII only (other bytes
    // become '?'; the menu draws ANSI text, settings.cfg holds no '#'), 48 characters at most,
    // so a name with its number always fits the setting's 64.
    std::vector<std::string> monitor_names() {
        std::vector<std::string> names, bases;
        const int count = SDL_GetNumVideoDisplays();
        for (int i = 0; i < count; i++) {
            const char* raw = SDL_GetDisplayName(i);
            std::string name = raw != nullptr && raw[0] != 0 ? raw : "Monitor " + std::to_string(i + 1);
            for (char& c : name) {
                if (c == '#' || (unsigned char)c < 0x20 || (unsigned char)c >= 0x7F) c = '?';
            }
            if (name.size() > 48) name.resize(48);
            int same = 1;
            for (const std::string& earlier : bases) {
                if (SDL_strcasecmp(earlier.c_str(), name.c_str()) == 0) same++; // the picker matches without case
            }
            bases.push_back(name);
            names.push_back(same > 1 ? name + " (" + std::to_string(same) + ")" : name);
        }
        return names;
    }

    std::string lower(std::string text) {
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        return text;
    }

    // The display the window opens on: the monitor setting (for tests, SP_MONITOR=<value>
    // overrides it and SP_DISPLAY=<index> overrides both). primary (the default): the one at
    // (0, 0); auto: a 3440x1440 display if there is one, else the primary; otherwise the
    // monitor whose name equals the setting, else the first whose name holds it (case ignored).
    // A name not connected gives the primary monitor. Logs the list once.
    int pick_display() {
        const std::vector<std::string> names = monitor_names();
        sp::menu::set_monitor_names(names);
        if (const char* env = std::getenv("SP_DISPLAY")) {
            return std::atoi(env);
        }
        const int count = (int)names.size();
        int primary = 0;
        for (int i = 0; i < count; i++) {
            SDL_Rect bounds;
            if (SDL_GetDisplayBounds(i, &bounds) == 0 && bounds.x == 0 && bounds.y == 0) {
                primary = i;
            }
        }
        // Read once, when the window is made.
        const char* monitor_env = std::getenv("SP_MONITOR");
        const std::string want = lower(monitor_env != nullptr && monitor_env[0] != 0 ? std::string(monitor_env) : sp::settings().monitor);
        int chosen = -1;
        if (want == "auto") {
            chosen = primary;
            for (int i = 0; i < count; i++) {
                SDL_Rect bounds;
                if (SDL_GetDisplayBounds(i, &bounds) == 0 && bounds.w == 3440 && bounds.h == 1440) {
                    chosen = i;
                    break;
                }
            }
        }
        else if (want == "primary") {
            chosen = primary;
        }
        else {
            for (int i = 0; i < count && chosen < 0; i++) {
                if (lower(names[i]) == want) chosen = i;
            }
            for (int i = 0; i < count && chosen < 0; i++) {
                if (lower(names[i]).find(want) != std::string::npos) chosen = i;
            }
            if (chosen < 0) {
                fprintf(stderr, "[sp] monitor \"%s\" is not connected: the primary monitor is used\n", want.c_str());
                chosen = primary;
            }
        }
        std::string list;
        for (int i = 0; i < count; i++) {
            SDL_Rect bounds{};
            SDL_GetDisplayBounds(i, &bounds);
            list += (i ? ", " : "") + std::string("\"") + names[i] + "\" " + std::to_string(bounds.w) + "x" +
                std::to_string(bounds.h) + (i == primary ? " (primary)" : "");
        }
        fprintf(stderr, "[sp] monitors: %s; opening on \"%s\"\n", list.c_str(), count > 0 ? names[chosen].c_str() : "?");
        return chosen;
    }

    ultramodern::renderer::WindowHandle create_window(ultramodern::gfx_callbacks_t::gfx_data_t) {
        int display = pick_display();
        // SP_WINDOW="x,y,w,h": position (relative to the chosen display) and size, for test runs
        // that must not cover another window. Default: 1280x960, centred.
        int pos_x = SDL_WINDOWPOS_CENTERED_DISPLAY(display);
        int pos_y = SDL_WINDOWPOS_CENTERED_DISPLAY(display);
        int width = 1280, height = 960;
        if (const char* env = std::getenv("SP_WINDOW")) {
            int x = 0, y = 0, w = 0, h = 0;
            SDL_Rect bounds{};
            if (std::sscanf(env, "%d,%d,%d,%d", &x, &y, &w, &h) == 4 && SDL_GetDisplayBounds(display, &bounds) == 0) {
                pos_x = bounds.x + x;
                pos_y = bounds.y + y;
                width = w;
                height = h;
            }
        }
        // SP_NOACTIVATE: do not take keyboard focus from whatever the user is doing.
        uint32_t flags = SDL_WINDOW_RESIZABLE;
#ifndef _WIN32
        flags |= SDL_WINDOW_VULKAN;   // RT64 makes its surface through SDL
#endif
        if (std::getenv("SP_NOACTIVATE") != nullptr) {
            SDL_SetHint(SDL_HINT_WINDOW_NO_ACTIVATION_WHEN_SHOWN, "1");
        }
        // The version in the title, so a screenshot or a bug report shows which build ran.
        const std::string title = std::string(sp::program_title) + " v" + version_string;
        window = SDL_CreateWindow(title.c_str(), pos_x, pos_y, width, height, flags);
        if (window == nullptr) {
            exit_error(std::string("Failed to create window: ") + SDL_GetError());
        }
        SDL_AddEventWatch(on_sdl_event, nullptr);
#ifdef _WIN32
        SDL_SysWMinfo wm_info;
        SDL_VERSION(&wm_info.version);
        SDL_GetWindowWMInfo(window, &wm_info);
        window_hwnd = wm_info.info.win.window;
        SDL_SetWindowsMessageHook(on_windows_message, nullptr);
        return ultramodern::renderer::WindowHandle{ wm_info.info.win.window, GetCurrentThreadId() };
#else
        return window;
#endif
    }

    ultramodern::renderer::GraphicsConfig make_graphics_config(bool fullscreen);
    bool fullscreen_now = false;
    // Where the pointer was at the last mouse motion or fullscreen change, on the whole desktop.
    int pointer_x = INT_MIN, pointer_y = INT_MIN;

    // Fullscreen on or off moves the window under a still pointer, and SDL reports that as motion.
    // The place is read just before the change, for a pointer that rests outside the window.
    void change_fullscreen(bool on) {
        if (on != fullscreen_now) {
            SDL_GetGlobalMouseState(&pointer_x, &pointer_y);
        }
        fullscreen_now = on;
        sp::renderer::push_graphics_config(make_graphics_config(on));
    }

    void build_bindings();
    void apply_mouse_settings();
    int resolve_key_name(const char* text);

    // Apply sp::settings() to the running game. Window thread.
    void apply_live_settings() {
        main_volume = sp::settings().volume / 100.0f;
        {
            // The game thread reads the bindings in get_input, under the same lock.
            std::lock_guard pad_lock{ pads_mutex };
            build_bindings();
        }
        apply_mouse_settings();
        change_fullscreen(sp::settings().fullscreen);
    }

    // Reads `count` bytes of a file from `offset` into `out` (fewer at the end of the file);
    // false on a seek or read error.
    bool read_log_part(FILE* file, long long offset, size_t count, std::string& out) {
        out.resize(count);
        if (_fseeki64(file, offset, SEEK_SET) != 0) {
            return false;
        }
        out.resize(std::fread(out.data(), 1, out.size(), file));
        return std::ferror(file) == 0;
    }

    // Help > Copy log: this run's log on the clipboard for a bug report, the user's folder written
    // as %USERPROFILE%. About 56 KB at most, so it pastes into a GitHub issue (65536 characters
    // for the whole body) with room left for the rest of the issue form; the %USERPROFILE%
    // rewrite can add a few bytes per path. A longer log keeps its first 12 KB (version, GPU,
    // settings) and its last 44 KB less room for the marker, each cut at a line end, with a
    // marker line that says how much was left out. Only this run's own log: a game
    // started with a console or a redirect has none. A scripted run (SP_MENU_SCRIPT) leaves the
    // clipboard alone and logs what it would copy. Window thread.
    void copy_log() {
        if (log_file.empty()) {
#ifdef _WIN32
            sp::menu::set_note("No log file (started with a console)");
#else
            sp::menu::set_note("See userdata/logs/play.log");   // play.sh writes it
#endif
            return;
        }
        constexpr size_t limit = 56 * 1024;
        constexpr size_t head_limit = 12 * 1024;
        constexpr size_t tail_limit = 44 * 1024 - 128;    // 128: the marker line
        std::string text;
        {
            FILE* file = open_shared(log_file);
            if (file == nullptr) {
                sp::menu::set_note("Could not read the log file");
                return;
            }
            const long long size = _fseeki64(file, 0, SEEK_END) == 0 ? _ftelli64(file) : -1;
            bool ok = size >= 0;
            if (ok && size <= (long long)limit) {
                ok = read_log_part(file, 0, (size_t)size, text);
            }
            else if (ok) {
                std::string head;
                std::string tail;
                // One byte before the tail too: a tail that starts at a line start keeps that line.
                const long long tail_start = size - (long long)tail_limit - 1;
                ok = read_log_part(file, 0, head_limit, head) &&
                     read_log_part(file, tail_start, tail_limit + 1, tail);
                if (ok) {
                    const size_t head_end = head.rfind('\n');
                    head.resize(head_end == std::string::npos ? 0 : head_end + 1);
                    const size_t tail_line = tail.find('\n');
                    tail.erase(0, tail_line == std::string::npos ? tail.size() : tail_line + 1);
                    const long long cut = size - (long long)head.size() - (long long)tail.size();
                    text = head + "[... " + std::to_string((cut + 1023) / 1024) +
                           " KB of the log left out; attach southpark.log for all of it ...]\n" + tail;
                }
            }
            std::fclose(file);
            if (!ok) {
                sp::menu::set_note("Could not read the log file");
                return;
            }
        }
        // A second copy of the game in this data folder can leave NUL bytes in the file; the
        // clipboard text would end at the first one.
        text.erase(std::remove(text.begin(), text.end(), '\0'), text.end());
        text = sp::log_redact(text);
        const std::string kb = std::to_string((text.size() + 1023) / 1024) + " KB";
        static const bool scripted = std::getenv("SP_MENU_SCRIPT") != nullptr;
        if (scripted) {
            fprintf(stderr, "[sp] copy log (scripted run, clipboard left alone): %s\n", kb.c_str());
            sp::menu::set_note("Test run: " + kb + ", not copied");
            return;
        }
        if (SDL_SetClipboardText(text.c_str()) != 0) {
            sp::menu::set_note("Could not use the clipboard");
            return;
        }
        sp::menu::set_note("Copied " + kb + " of the log");
    }

    // Quit asked for (window closed, or the menu's Exit game): false if menu changes could not be
    // saved. The game then stays open with the menu and a note; quitting again drops the changes.
    // Window thread.
    bool quit_with_settings_saved() {
        // The drop needs a warning about these very changes (a setting changed since the last
        // warning gets a new one) and a quit asked for after the warning (input that came while
        // the save waited is thrown away below). A confirmed drop does no file I/O. Once the quit
        // goes ahead the menu takes no more input, so no edit comes after the save.
        static bool warned = false;
        static uint32_t warned_at = 0, warned_draws = 0, warned_ms = 0;
        const uint32_t changes = sp::menu::setting_change_count();
        // The warning was drawn (twice since: a cautious count), or the menu could not be drawn at
        // all after it (the 700 ms give-up in update_gfx; the window title says "settings not
        // saved"): otherwise a save that keeps failing would leave no way to quit.
        const bool warning_drawn = sp::menu::draw_count() - warned_draws >= 2;
        const bool menu_undrawable = GetTickCount() - warned_ms > 700 &&
            (sp::menu::last_draw_ms() == 0 || (int32_t)(sp::menu::last_draw_ms() - warned_ms) < 0);
        // 500 ms: the second click of a double click on Exit game does not confirm.
        if (warned && changes == warned_at && GetTickCount() - warned_ms > 500 && (warning_drawn || menu_undrawable)) {
            sp::menu::drop_settings();
            sp::menu::close_input();
            return true;
        }
        if (sp::menu::flush_settings()) {
            warned = false;   // a later failed quit warns again
            sp::menu::close_input();
            return true;
        }
        warned = true;
        warned_at = changes;
        sp::menu::capture_cancel();   // a waiting control would keep its page, where the note does not show
        sp::menu::open_quit_warning("Your settings could not be saved. Exit again to leave without them.");
        warned_draws = sp::menu::draw_count();
        warned_ms = GetTickCount();
        // A second Alt+F4, a key or a button given while the save waited came before the warning:
        // thrown away, so only a quit asked for once it is on screen drops the changes. (SDL time-
        // stamps a window close when it reads it, after the wait, so a time check cannot tell.)
        SDL_PumpEvents();
        SDL_FlushEvent(SDL_QUIT);
        SDL_FlushEvents(SDL_KEYDOWN, SDL_KEYUP);
        SDL_FlushEvents(SDL_MOUSEBUTTONDOWN, SDL_MOUSEBUTTONUP);
        SDL_FlushEvents(SDL_CONTROLLERBUTTONDOWN, SDL_CONTROLLERBUTTONUP);
        return false;
    }

    // In-game settings menu (sp_menu.cpp).
    template <class Press>
    void menu_input(Press press) {
        // The key that closes the menu (Enter or A on Resume) is still held when the game reads
        // the controls again, and Enter is also N64 Start: the game's pause menu opened at once.
        // Set before the press, so no read can see the menu closed and the swallow not yet set.
        // The key copy get_input reads predates this key: keep the menu counted as open until
        // update_gfx publishes a copy with this key in it. Under the snapshot lock, where
        // get_input claims its swallow bit, so no read claims it against the older copy.
        if (sp::menu::is_open()) {
            std::lock_guard snapshot_lock{ key_snapshot_mutex };
            swallow_ports.fetch_or(0xFu);
            modern_look_hold.store(true);
            key_snapshot.menu_open = true;
        }
        switch (press()) {
        case sp::menu::Result::Changed:
            apply_live_settings();
            break;
        case sp::menu::Result::Quit:
            if (!quit_with_settings_saved()) {
                break;
            }
            sp::stall_reset.store(true);   // the menu held the game: not a stall
            ultramodern_hold_retrace.store(false);
            sp::limit_exit();
            ultramodern::quit();
            break;
        case sp::menu::Result::CopyLog:
            copy_log();
            break;
        case sp::menu::Result::RumbleTest:
            // Half a second on every connected gamepad, with the outcome in the log.
            for (int i = 0; i < 4; i++) {
                std::lock_guard pad_lock{ pads_mutex };
                if (pads[i] != nullptr) {
                    int failed = SDL_GameControllerRumble(pads[i], 0xC000, 0xC000, 500);
                    fprintf(stderr, "[sp] rumble test, port %d (%s): %s\n", i + 1, SDL_GameControllerName(pads[i]),
                        failed ? SDL_GetError() : "sent");
                    // The backup stop comes 500 ms from now (300 ms after this time).
                    rumble_sent_at[i] = SDL_GetTicks() + 200;
                    rumble_stop_owed[i] = true;
                }
            }
            // The game's own rumble state, to see what holds it back: motor requests so far,
            // game mode, and for each controller block (0x800E3EB0 + n * 0x230, ports 1 to 4) the words the
            // rumble routine func_0022D1B0 tests.
            if (sp::rdram_base != nullptr) {
                auto word = [](uint32_t address) {
                    uint32_t v;
                    std::memcpy(&v, sp::rdram_base + (address & 0x00FFFFFF), 4);
                    return v;
                };
                fprintf(stderr, "[sp] rumble state: %d motor requests, %d on; mode %u, CD360 %08X, ADA50 %08X\n",
                    rumble_calls.load(), rumble_on_calls.load(), word(sp::ram::mode), word(sp::ram::paused), word(sp::ram::rumble_float));
                for (int n = 0; n < 4; n++) {
                    uint32_t base = sp::ram::rumble_blocks + n * 0x230;
                    fprintf(stderr, "[sp]   block %08X: +00 %08X +04 %08X +D4 %08X +D8 %08X +DC %08X +E0 %08X +E4 %08X %08X\n", base,
                        word(base), word(base + 4), word(base + 0xD4), word(base + 0xD8), word(base + 0xDC), word(base + 0xE0),
                        word(base + 0xE4), word(base + 0xE8));
                }
            }
            break;
        default:
            break;
        }
    }

    // In the Steam Deck's Desktop Mode the game reads the Deck's controls as a gamepad, and Steam's desktop
    // layout sends the same controls as keys and mouse clicks: the left stick is also the arrow keys, which
    // look around. Window thread: true while a Valve gamepad is in use and for 250 ms after, when keys are
    // taken as Steam's copies. A real keyboard works whenever the gamepad is at rest.
    // Not in Gaming Mode (gamescope, the same test as play.sh): keys there are the player's own choice.
    bool valve_pad_in_use() {
        static const bool gaming_mode = [] {
            const char* desktop = std::getenv("XDG_CURRENT_DESKTOP");
            const char* display = std::getenv("GAMESCOPE_WAYLAND_DISPLAY");
            return (desktop != nullptr && std::strcmp(desktop, "gamescope") == 0) || (display != nullptr && *display != 0);
        }();
        if (gaming_mode) {
            return false;
        }
        static uint32_t used_at = 0;
        for (SDL_GameController* pad : pads) {   // only this thread changes pads
            if (pad == nullptr || SDL_GameControllerGetVendor(pad) != 0x28DE) {
                continue;
            }
            bool used = false;
            for (int i = 0; i < SDL_CONTROLLER_BUTTON_MAX && !used; i++) {
                used = SDL_GameControllerGetButton(pad, (SDL_GameControllerButton)i) != 0;
            }
            for (int i = 0; i < SDL_CONTROLLER_AXIS_MAX && !used; i++) {
                used = std::abs((int)SDL_GameControllerGetAxis(pad, (SDL_GameControllerAxis)i)) > 4000;
            }
            if (used) {
                used_at = std::max<uint32_t>(SDL_GetTicks(), 1);
            }
        }
        return used_at != 0 && SDL_GetTicks() - used_at < 250;
    }

    // A trigger is a mouse click in that layout. (A click of the trackpad while a stick is held is the player's own.)
    bool valve_trigger_pulled() {
        for (SDL_GameController* pad : pads) {
            if (pad != nullptr && SDL_GameControllerGetVendor(pad) == 0x28DE &&
                (SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 3000 ||
                 SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 3000)) {
                return true;
            }
        }
        return false;
    }

    // One press can also arrive twice from two copies of the gamepad. Then each press moved the menu two rows. A press from
    // another device within 150 ms of the last one is the same press. Sources: 0 always counts (mouse wheel,
    // test scripts), 1 the keyboard, 2 and up a gamepad.
    constexpr int keyboard_source = 1;
    constexpr int pad_source(SDL_JoystickID which) { return which + 2; }
    constexpr int any_menu_key = -1;
    struct { int key = any_menu_key, source = 0; uint32_t at = 0; } last_menu_press;

    void note_menu_press(int key, int source) {
        last_menu_press = { key, source, SDL_GetTicks() };
    }

    bool same_menu_press(int key, int source) {
        const auto& last = last_menu_press;
        if (source == 0 || last.source == 0 || source == last.source || SDL_GetTicks() - last.at >= 150 ||
            (key != any_menu_key && last.key != any_menu_key && key != last.key)) {
            return false;
        }
        static bool logged = false;
        if (!std::exchange(logged, true)) {
            fprintf(stderr, "[pad] a press in the settings menu came from two devices (%d and %d; 1 is the keyboard): counted once\n", last.source, source);
        }
        return true;
    }

    void menu_key(sp::menu::Key key, int source = 0) {
        // Steam's desktop layout sends Escape for the button that is Back here.
        const int kind = (int)(key == sp::menu::Key::Toggle ? sp::menu::Key::Back : key);
        if (same_menu_press(kind, source)) {
            return;
        }
        menu_input([=] { return sp::menu::press(key, source); });
        note_menu_press(kind, source);   // after the press: it can take a while
    }

    // A direction held on a gamepad in the settings menu: again after 400 ms, then every 90 ms,
    // only in the place where it was pressed (sp::menu::place).
    struct MenuRepeat {
        sp::menu::Key key{};
        int control = 0;   // the D-pad button, or 100 + the stick axis
        uint32_t place = 0, next = 0;
    };
    std::map<SDL_JoystickID, MenuRepeat> menu_repeats;

    void menu_pad_direction(sp::menu::Key key, SDL_JoystickID which, int control) {
        menu_repeats[which] = { key, control, sp::menu::place(), SDL_GetTicks() + 400 };
        menu_key(key, pad_source(which));
    }

    void stop_menu_repeat(SDL_JoystickID which, int control) {
        auto it = menu_repeats.find(which);
        if (it != menu_repeats.end() && it->second.control == control) {
            menu_repeats.erase(it);
        }
    }

    std::map<SDL_Scancode, uint32_t> menu_key_places;   // where the menu was when each key went down, for held keys
    bool menu_click_spent = false;  // a click changed the place: the rest of its double click does nothing

    // The mouse in the settings menu, which fills the window. click: as sp::menu::point.
    void menu_mouse(int x, int y, int click) {
        int width = 0, height = 0;
        SDL_GetWindowSize(window, &width, &height);
        if (width <= 0 || height <= 0) {
            return;
        }
        const float px = (x + 0.5f) / width, py = (y + 0.5f) / height;
        if (click == 0) {
            sp::menu::point(px, py, 0);
        }
        else {
            menu_input([=] { return sp::menu::point(px, py, click); });
        }
    }

    bool ask_control_style = false;   // set at start: the settings file is from before Modern

    // F12 just after the menu closed: the game was held, and the picture on screen (presents
    // repeat it) still has the menu. Taken once the game has drawn 2 new frames and 2 more
    // pictures were shown after that.
    bool shot_owed = false;
    uint32_t shot_after_tasks = 0;
    uint64_t shot_after_pictures = 0;   // 0: frames not drawn yet
    uint32_t shot_asked_at = 0;

    // F12: a screenshot, only with the settings menu closed (the menu is on the picture shown).
    // Window thread.
    void screenshot_key() {
#ifdef _WIN32
        // The last picture with the menu in it stays on screen until the game draws again.
        // (Not a 150 ms timer: 2 game frames can take longer.)
        const uint32_t drawn = sp::menu::last_draw_ms();
        if (sp::menu::is_open()) {
            fprintf(stderr, "[shot] F12 with the settings menu on screen: no screenshot\n");
        }
        else if (shot_owed || (drawn != 0 && GetTickCount() - drawn < 1000) || ultramodern_hold_retrace.load()) {
            // A wide window: the frame wait below decides, not the clock. Still held: the closed
            // menu's release waits for its render scale (update_gfx), the old picture is on screen.
            fprintf(stderr, "[shot] F12 just after the settings menu: taken once the game draws again\n");
            shot_owed = true;
            shot_after_tasks = sp::gfx_tasks.load(std::memory_order_relaxed) + 2;
            shot_after_pictures = 0;
            shot_asked_at = GetTickCount();
        }
        else if (!screenshot_dir.empty()) {
            sp::take_screenshot(window_hwnd, screenshot_dir, "southpark");
        }
#endif
    }

    // The F12 owed since the menu closed. Window thread, every pass.
    void owed_screenshot() {
#ifdef _WIN32
        if (!shot_owed) {
            return;
        }
        if (shot_after_pictures == 0 && (int32_t)(sp::gfx_tasks.load(std::memory_order_relaxed) - shot_after_tasks) >= 0) {
            shot_after_pictures = sp::presented_pictures() + 2;
        }
        if (sp::menu::is_open() || GetTickCount() - shot_asked_at > 2000) {
            shot_owed = false;
            fprintf(stderr, sp::menu::is_open() ? "[shot] the settings menu opened again: no screenshot\n"
                : "[shot] the game drew no new picture in 2 s: no screenshot\n");
        }
        else if (shot_after_pictures != 0 && sp::presented_pictures() >= shot_after_pictures) {
            shot_owed = false;
            if (!screenshot_dir.empty()) {
                sp::take_screenshot(window_hwnd, screenshot_dir, "southpark");
            }
        }
#endif
    }

    // SP_MENU_SCRIPT="ms:key;ms:key;..." (test aid): menu keys at times from the first call.
    // Keys: toggle, up, down, left, right, ok, back, prev, next, default, shot (F12); also pad=NAME and key=NAME, a
    // gamepad button or keyboard key (SDL names) for the CONTROLS page while it waits for one;
    // mouse=N, mouse=N,x,y or mouse=N,x,y,2 (the second click of a double click) clicks mouse button N; point=x,y puts the pointer on that window pixel;
    // btn=N presses gamepad button N (SDL's number), btn=-N lets it go; move=x,y moves the mouse and wheel=1 or -1 turns its wheel.
    void run_menu_script() {
        struct Step { uint32_t ms; sp::menu::Key key; std::string capture; };
        static const std::vector<Step> steps = [] {
            std::vector<Step> out;
            const char* env = std::getenv("SP_MENU_SCRIPT");
            std::string text = env != nullptr ? env : "";
            size_t begin = 0;
            while (begin < text.size()) {
                size_t end = text.find(';', begin);
                std::string item = text.substr(begin, end == std::string::npos ? std::string::npos : end - begin);
                size_t colon = item.find(':');
                if (colon != std::string::npos) {
                    std::string name = item.substr(colon + 1);
                    static const std::pair<const char*, sp::menu::Key> names[] = {
                        { "toggle", sp::menu::Key::Toggle }, { "up", sp::menu::Key::Up }, { "down", sp::menu::Key::Down },
                        { "left", sp::menu::Key::Left }, { "right", sp::menu::Key::Right }, { "ok", sp::menu::Key::Ok },
                        { "back", sp::menu::Key::Back }, { "prev", sp::menu::Key::Prev }, { "next", sp::menu::Key::Next },
                        { "default", sp::menu::Key::Default },
                    };
                    for (const auto& entry : names) {
                        if (name == entry.first) {
                            out.push_back({ (uint32_t)std::strtoul(item.c_str(), nullptr, 10), entry.second, {} });
                        }
                    }
                    if (name.rfind("pad=", 0) == 0 || name.rfind("key=", 0) == 0 || name.rfind("mouse=", 0) == 0 || name.rfind("move=", 0) == 0 || name.rfind("wheel=", 0) == 0 || name.rfind("point=", 0) == 0 || name.rfind("btn=", 0) == 0 || name.rfind("down=", 0) == 0 || name == "shot") {
                        out.push_back({ (uint32_t)std::strtoul(item.c_str(), nullptr, 10), sp::menu::Key::Ok, name });
                    }
                }
                if (end == std::string::npos) {
                    break;
                }
                begin = end + 1;
            }
            return out;
        }();
        static size_t next = 0;
        static const uint32_t start = SDL_GetTicks();
        while (next < steps.size() && SDL_GetTicks() - start >= steps[next].ms) {
            const Step& step = steps[next];
            if (step.capture == "shot") {
                fprintf(stderr, "[sp] menu script at %u ms: F12\n", step.ms);
                screenshot_key();
            }
            else if (step.capture.rfind("move=", 0) == 0) {   // move=x,y: mouse motion, as if captured
                int x = 0, y = 0;
                std::sscanf(step.capture.c_str() + 5, "%d,%d", &x, &y);
                mouse_captured.store(true);
                add_mouse_motion(x, y);
                fprintf(stderr, "[sp] menu script at %u ms: %s\n", step.ms, step.capture.c_str());
            }
            else if (step.capture.rfind("point=", 0) == 0) {
                SDL_Event motion{};
                motion.type = SDL_MOUSEMOTION;
                std::sscanf(step.capture.c_str() + 6, "%d,%d", &motion.motion.x, &motion.motion.y);
                SDL_PushEvent(&motion);
            }
            else if (step.capture[0] == 'b') {   // btn=N or btn=N,gamepad
                const int button = std::atoi(step.capture.c_str() + 4);
                SDL_Event press{};
                press.type = button < 0 ? SDL_CONTROLLERBUTTONUP : SDL_CONTROLLERBUTTONDOWN;
                press.cbutton.button = (Uint8)std::abs(button);
                std::sscanf(step.capture.c_str() + 4, "%*d,%d", &press.cbutton.which);
                SDL_PushEvent(&press);
                fprintf(stderr, "[sp] menu script at %u ms: %s\n", step.ms, step.capture.c_str());
            }
            else if (step.capture[0] == 'd') {   // down=scancode: a key press
                SDL_Event press{};
                press.type = SDL_KEYDOWN;
                press.key.keysym.scancode = (SDL_Scancode)std::atoi(step.capture.c_str() + 5);
                SDL_PushEvent(&press);
                fprintf(stderr, "[sp] menu script at %u ms: %s\n", step.ms, step.capture.c_str());
            }
            else if (step.capture[0] == 'w') {   // wheel=1 or -1
                SDL_Event wheel{};
                wheel.type = SDL_MOUSEWHEEL;
                wheel.wheel.y = std::atoi(step.capture.c_str() + 6);
                SDL_PushEvent(&wheel);
                fprintf(stderr, "[sp] menu script at %u ms: %s\n", step.ms, step.capture.c_str());
            }
            else if (step.capture[0] == 'm') {   // mouse=1..5 or mouse=1,x,y: a click, through the event queue
                SDL_Event click{};
                click.type = SDL_MOUSEBUTTONDOWN;
                click.button.button = (Uint8)std::atoi(step.capture.c_str() + 6);
                int clicks = 1;
                std::sscanf(step.capture.c_str() + 6, "%*d,%d,%d,%d", &click.button.x, &click.button.y, &clicks);
                click.button.clicks = (Uint8)clicks;
                SDL_PushEvent(&click);
                fprintf(stderr, "[sp] menu script at %u ms: %s\n", step.ms, step.capture.c_str());
            }
            else if (!step.capture.empty()) {
                const std::string name = step.capture.substr(4);
                sp::menu::Result result = step.capture[0] == 'p' ? sp::menu::capture_pad(name.c_str()) : sp::menu::capture_key(name.c_str());
                fprintf(stderr, "[sp] menu script at %u ms: %s -> %d\n", step.ms, step.capture.c_str(), (int)result);
                if (result == sp::menu::Result::Changed) {
                    apply_live_settings();
                }
            }
            else {
                fprintf(stderr, "[sp] menu script at %u ms: key %d\n", step.ms, (int)step.key);
                menu_key(step.key);
            }
            next++;
        }
    }

    void update_gfx(void*) {
        if (!game_start_requested.exchange(true)) {
            recomp::start_game(sp::game_id, "");
        }
#ifndef _WIN32
        // RT64 changes the window itself on Windows only.
        static Uint32 applied = 0;
        const Uint32 wanted = !fullscreen_now ? 0 : sp::settings().borderless ? SDL_WINDOW_FULLSCREEN_DESKTOP : SDL_WINDOW_FULLSCREEN;
        if (applied != wanted) {
            // Without this SDL changes the monitor to the window's size.
            SDL_DisplayMode desktop;
            if (wanted == SDL_WINDOW_FULLSCREEN && SDL_GetDesktopDisplayMode(SDL_GetWindowDisplayIndex(window), &desktop) == 0) {
                SDL_SetWindowDisplayMode(window, &desktop);
            }
            // SDL's own choice differs between its versions: Fullscreen also stayed in view on the Steam Deck.
            SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, wanted == SDL_WINDOW_FULLSCREEN ? "1" : "0");
            if (SDL_SetWindowFullscreen(window, wanted) == 0) {
                applied = wanted;
            }
            else {
                fprintf(stderr, "[sp] could not change fullscreen: %s\n", SDL_GetError());
                fullscreen_now = applied != 0;
                sp::menu::set_fullscreen(fullscreen_now, applied == SDL_WINDOW_FULLSCREEN_DESKTOP, false);
            }
            last_menu_press.at = SDL_GetTicks();   // the change takes a while: the second copy of the press may still be on its way
        }
#endif
        run_menu_script();
        // About 2 s into the intro, once the game draws.
        if (ask_control_style && !sp::menu::is_open() && sp::gfx_tasks.load(std::memory_order_relaxed) >= 60) {
            ask_control_style = false;
            sp::menu::ask_control_style();
        }
        // log_level = verbose: game frames and pictures shown in the last second.
        {
            static uint32_t since = 0, tasks_then = 0;
            static uint64_t shown_then = 0;
            if (!log_verbose.load(std::memory_order_relaxed)) {
                since = 0;   // switched on again later: the first line covers one second, not the gap
            }
            else {
            const uint32_t now = SDL_GetTicks();
            if (since == 0 || now - since >= 1000) {
                const uint32_t tasks = sp::gfx_tasks.load(std::memory_order_relaxed);
                const uint64_t shown = sp::presented_pictures();
                if (since == 0) {
                    // Just switched on: the backlog figures cover only the time verbose is on.
                    sp::take_render_backlog();
                    sp::take_present_backlog();
                    sp::take_frame_wait_timeouts();
                }
                else {
                    fprintf(stderr, "[stats] %u ms: game %u frames, shown %llu pictures in %u ms; backlog render %u present %u; waits over 200 ms %u\n", now,
                        tasks - tasks_then, (unsigned long long)(shown - shown_then), now - since,
                        sp::take_render_backlog(), sp::take_present_backlog(), sp::take_frame_wait_timeouts());
                }
                since = now;
                tasks_then = tasks;
                shown_then = shown;
            }
            }
        }
        // SP_PAD_UNPLUG_AT=ms (test aid): at that time, act as if port 1's gamepad, in use, was
        // unplugged (no real pad is touched).
        {
            static const uint32_t unplug_at = [] {
                const char* env = std::getenv("SP_PAD_UNPLUG_AT");
                return env != nullptr ? (uint32_t)std::strtoul(env, nullptr, 10) : 0u;
            }();
            static const uint32_t start = SDL_GetTicks();
            static bool done = false;
            if (unplug_at != 0 && !done && SDL_GetTicks() - start >= unplug_at) {
                done = true;
                pad_lost(0, std::max<uint32_t>(SDL_GetTicks(), 1));
            }
        }
        // A settings save that found settings.cfg in use is tried again (sp_menu.cpp); while menu
        // changes stay unsaved the window title says so.
        sp::menu::retry_settings_save();
        {
            static bool title_unsaved = false;
            const bool unsaved = sp::menu::settings_unsaved();
            if (unsaved != title_unsaved && window != nullptr) {
                title_unsaved = unsaved;
                const std::string title = std::string(sp::program_title) + " v" + version_string +
                    (unsaved ? " - settings not saved (open the menu to try again)" : "");
                SDL_SetWindowTitle(window, title.c_str());
            }
        }
        // The game stands still while the settings menu is open (no retrace messages).
        {
            static bool held = false, gave_up = false;
            static uint32_t opened_at = 0;
            bool open = sp::menu::is_open();
            // A menu closed and opened again between two of these checks is a new opening too.
            static uint32_t seen_opens = 0;
            const bool reopened = sp::menu::open_count() != seen_opens;
            seen_opens = sp::menu::open_count();
            // Shown after all (a slow first picture): the game is held again.
            if (!open || reopened || sp::menu::drawn_this_opening()) {
                gave_up = false;
            }
            // A minimized window shows no pictures: the 700 ms below start when it is back.
            const bool minimized = window != nullptr && (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0;
            if (open && ((!held && !gave_up) || reopened || minimized)) {
                opened_at = GetTickCount();   // the same clock as sp::menu::last_draw_ms()
            }
            // If no picture with the menu on it was shown for 700 ms, it is not
            // on screen: let the game run, so the player is not left with a frozen picture.
            if (open && held && !gave_up && GetTickCount() - opened_at > 700 && !sp::menu::drawn_this_opening()) {
                gave_up = true;
                fprintf(stderr, "[sp] settings menu could not be drawn; the game is not held\n");
                sp::menu::close_unseen_question();
            }
            bool want = open && !gave_up;
            static uint32_t closed_at = 0;
            static bool closing = false;
            if (want) {
                held = true;
                closing = false;
                ultramodern_hold_retrace.store(true);
            }
            else if (held) {
                if (!std::exchange(closing, true)) {
                    closed_at = GetTickCount();
                }
                // Release once the graphics thread has put every config asked for so far in use and
                // the picture on screen is without the menu; after 1 s at most (a renderer that does
                // not answer delays the game, never stops it).
                const bool applied = sp::renderer::config_applied.load() >= sp::renderer::config_requested();
                if (gave_up || (applied && !sp::menu::erase_owed()) || GetTickCount() - closed_at > 1000) {
                    if (!applied && !gave_up) {
                        fprintf(stderr, "[sp] graphics settings not confirmed in 1 s; game released anyway\n");
                    }
                    held = false;
                    sp::stall_reset.store(true);
                    ultramodern_hold_retrace.store(false);
                }
            }
            // For the log, 40 lines each. "Closed" only once the game runs again: a slow disk must not hold it.
            static bool shown_logged = false;
            static int menu_lines = 0, size_lines = 0, logged_w = 0, logged_h = 0;
            if (const bool shown = open || held; shown != shown_logged) {
                shown_logged = shown;
                if (menu_lines++ < 40) {
                    fprintf(stderr, "[sp] settings menu %s at %u ms\n", shown ? "open" : "closed", SDL_GetTicks());
                    // How evenly the pictures came since the last line, and at which settings.
                    static uint64_t shown_before = 0, late_before = 0;
                    const uint64_t pictures = sp::presented_pictures(), late = sp::late_pictures();
                    if (shown) {
                        fprintf(stderr, "[pace] frame rate %s, display %u Hz, fullscreen %d: %llu pictures, %llu late (counted only with in-between pictures)\n", sp::settings().framerate.c_str(),
                            ultramodern::get_display_refresh_rate(), (int)fullscreen_now, (unsigned long long)(pictures - shown_before), (unsigned long long)(late - late_before));
                    }
                    shown_before = pictures;
                    late_before = late;
                }
            }
            int width = 0, height = 0;
            SDL_GetWindowSize(window, &width, &height);
            if (width != logged_w || height != logged_h) {
                logged_w = width;
                logged_h = height;
                if (size_lines++ < 40) {
                    fprintf(stderr, "[sp] window %dx%d at %u ms\n", width, height, SDL_GetTicks());
                }
            }
        }
        // Some screens are a 4:3 picture laid over a 3D scene that the picture is meant to hide:
        // LEVEL COMPLETE, TOWN SAVED, the unlock box, the save question, the pak screen (game
        // mode 14) and the credits (mode 15). Drawn wide, the scene behind shows at the sides
        // (player report, v0.1.0). So those modes are drawn 4:3 even with widescreen on; the
        // culling hook and the backdrop widening follow wide_now too, through window_aspect.
        // Cutscenes and the intro movies are 4:3 as well: their sets end at the 4:3 edges (the
        // Chef scene showed a green wedge at the left). The game keeps a word at 0x800B0D34 that
        // is 1 while a cutscene or movie plays and 0 in play and menus (found with SP_WATCH).
        {
            // The game thread writes these words: read them as relaxed atomics (aligned words).
            uint32_t mode = 0, cutscene = 0;
            if (sp::rdram_base != nullptr) {
                mode = std::atomic_ref<uint32_t>(*reinterpret_cast<uint32_t*>(sp::rdram_base + sp::ram::mode)).load(std::memory_order_relaxed);
                cutscene = std::atomic_ref<uint32_t>(*reinterpret_cast<uint32_t*>(sp::rdram_base + sp::ram::cutscene)).load(std::memory_order_relaxed);
            }
            bool wide = sp::settings().aspect == "expand" && mode != 14 && mode != 15 && cutscene == 0;
            // Test aid: SP_ASPECT_FLIP=ms flips the shape every ms milliseconds (stress for the
            // RT64 framebuffer reset under frame interpolation). Read once, not per frame.
            static const uint32_t flip_ms = [] {
                const char *v = std::getenv("SP_ASPECT_FLIP");
                return v != nullptr ? static_cast<uint32_t>(std::strtoul(v, nullptr, 10)) : 0u;
            }();
            if (flip_ms > 0) {
                wide = (SDL_GetTicks() / flip_ms) % 2 == 0;
            }
            // Only gameplay (game mode 13, no cutscene) gets the higher frame rates; the intro movie (20 fps), title,
            // menus, cutscenes and the level end screens keep their own rate, which looked smoother (owner, 2026-12-21).
            const bool play = mode == 13 && cutscene == 0;
            sp::native60.store(sp::settings().framerate == "native", std::memory_order_relaxed);   // read by the game thread
            if (wide != wide_now.load(std::memory_order_relaxed) || play != play_now.load(std::memory_order_relaxed)) {
                wide_now.store(wide, std::memory_order_relaxed);
                play_now.store(play, std::memory_order_relaxed);
                sp::renderer::push_graphics_config(make_graphics_config(fullscreen_now));
            }
        }
        // Window shape for the widescreen culling hook (sp_widen_cull). 0 = 4:3 picture.
        if (window != nullptr) {
            int window_w = 0, window_h = 0;
            SDL_GetWindowSize(window, &window_w, &window_h);
            if (window_w > 0 && window_h > 0) {
                sp::window_aspect.store(wide_now.load(std::memory_order_relaxed) ? (float)window_w / (float)window_h : 0.0f, std::memory_order_relaxed);
            }
        }
        stop_rumble_after_pulses();
        owed_screenshot();
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            arm_triggers_on_new_wait();
            if (mouse_captured.load(std::memory_order_relaxed) && sp::menu::is_open()) {
                release_mouse();   // opened by the event before this one
            }
            switch (event.type) {
            case SDL_QUIT:
                // Window closed: unsaved menu changes are saved first (or dropped, when the player
                // confirmed it), with the menu left as it is: closing it would start a save of its own.
                if (!quit_with_settings_saved()) {
                    break;
                }
                sp::stall_reset.store(true);   // the menu may have held the game: not a stall
                ultramodern_hold_retrace.store(false);
                sp::limit_exit();
                ultramodern::quit();
                break;
            case SDL_KEYDOWN:
                if (valve_pad_in_use()) {
                    static bool logged = false;
                    if (!std::exchange(logged, true)) {
                        fprintf(stderr, "[pad] keys that arrive while the Steam gamepad is in use are ignored\n");
                    }
                    break;
                }
                // The CONTROLS page waits for a control: the key goes there (Escape cancels).
                if (int waiting = sp::menu::capturing(); waiting != 0) {
                    if (event.key.repeat != 0 || same_menu_press(any_menu_key, keyboard_source)) {
                        break;
                    }
                    if (event.key.keysym.scancode == SDL_SCANCODE_ESCAPE) {
                        sp::menu::capture_cancel();
                    }
                    else if (waiting == 2) {
                        // Only a name that reads back as this same key can be saved (SDL names
                        // RETURN2 "Return", which reads back as the main Return key).
                        const SDL_Scancode pressed = event.key.keysym.scancode;
                        const char* name = SDL_GetScancodeName(pressed);
                        if (resolve_key_name(name) != (int)pressed) {
                            name = "";
                        }
                        if (sp::menu::capture_key(name) == sp::menu::Result::Changed) {
                            apply_live_settings();
                        }
                        note_menu_press(any_menu_key, keyboard_source);
                    }
                    break;
                }
                // F11 or Alt+Enter: toggle fullscreen.
                if (event.key.repeat == 0 && (event.key.keysym.scancode == SDL_SCANCODE_F11 ||
                        (event.key.keysym.scancode == SDL_SCANCODE_RETURN && (event.key.keysym.mod & KMOD_ALT)))) {
                    if (event.key.keysym.scancode == SDL_SCANCODE_RETURN) {
                        return_held_back = true;   // Enter is also N64 Start by default
                    }
                    change_fullscreen(!fullscreen_now);
                    sp::menu::set_fullscreen(fullscreen_now, sp::settings().borderless, true);
                }
                else if (event.key.repeat == 0 && event.key.keysym.scancode == SDL_SCANCODE_F12) {
                    screenshot_key();
                }
                else if (event.key.repeat == 0 && event.key.keysym.scancode == SDL_SCANCODE_ESCAPE) {
                    // Escape lets the mouse go and opens the settings menu, or goes back in it.
                    release_mouse();
                    menu_key(sp::menu::is_open() ? sp::menu::Key::Back : sp::menu::Key::Toggle, keyboard_source);
                }
                else if (sp::menu::is_open()) {
                    if (event.key.repeat == 0) {
                        menu_key_places[event.key.keysym.scancode] = sp::menu::place();
                    }
                    else if (menu_key_places[event.key.keysym.scancode] != sp::menu::place()) {
                        break;   // held since another page
                    }
                    switch (event.key.keysym.scancode) {
                    case SDL_SCANCODE_UP: case SDL_SCANCODE_W: menu_key(sp::menu::Key::Up, keyboard_source); break;
                    case SDL_SCANCODE_DOWN: case SDL_SCANCODE_S: menu_key(sp::menu::Key::Down, keyboard_source); break;
                    case SDL_SCANCODE_LEFT: case SDL_SCANCODE_A: case SDL_SCANCODE_RIGHT: case SDL_SCANCODE_D:
                        // Held: numbers only (Window mode went in and out of fullscreen 30 times a second).
                        if (event.key.repeat == 0 || sp::menu::on_number()) {
                            const bool left = event.key.keysym.scancode == SDL_SCANCODE_LEFT || event.key.keysym.scancode == SDL_SCANCODE_A;
                            menu_key(left ? sp::menu::Key::Left : sp::menu::Key::Right, keyboard_source);
                        }
                        break;
                    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_SPACE: case SDL_SCANCODE_X:
                        if (event.key.repeat == 0) {
                            menu_key(sp::menu::Key::Ok, keyboard_source);
                        }
                        break;
                    case SDL_SCANCODE_BACKSPACE: case SDL_SCANCODE_C:
                        if (event.key.repeat == 0) {
                            menu_key(sp::menu::Key::Back, keyboard_source);
                        }
                        break;
                    case SDL_SCANCODE_Q: case SDL_SCANCODE_E: case SDL_SCANCODE_DELETE:
                        if (event.key.repeat == 0) {
                            const SDL_Scancode pressed = event.key.keysym.scancode;
                            menu_key(pressed == SDL_SCANCODE_Q ? sp::menu::Key::Prev : pressed == SDL_SCANCODE_E ? sp::menu::Key::Next : sp::menu::Key::Default, keyboard_source);
                        }
                        break;
                    default: break;
                    }
                }
                break;
#ifndef _WIN32
            case SDL_KEYUP:
                // Return let go: a later press is a game key again (Windows: on_windows_message).
                // Known limit off Windows: SDL's key reset on focus loss also lands here while
                // Return is held, so a key repeat after focus returns can reach the game as Start.
                if (event.key.keysym.scancode == SDL_SCANCODE_RETURN) {
                    return_held_back = false;
                }
                break;
#endif
            case SDL_CONTROLLERBUTTONDOWN:
                // The CONTROLS page waits for a gamepad button (Back or Guide cancels).
                if (int waiting = sp::menu::capturing(); waiting != 0) {
                    if (same_menu_press(any_menu_key, pad_source(event.cbutton.which))) {
                        break;   // the press that started the wait, from its second device
                    }
                    if (event.cbutton.button == SDL_CONTROLLER_BUTTON_BACK || event.cbutton.button == SDL_CONTROLLER_BUTTON_GUIDE) {
                        sp::menu::capture_cancel();
                        note_menu_press(any_menu_key, pad_source(event.cbutton.which));
                    }
                    else if (waiting == 1) {
                        const char* name = SDL_GameControllerGetStringForButton((SDL_GameControllerButton)event.cbutton.button);
                        if (name != nullptr && sp::menu::capture_pad(pad_list_name(event.cbutton.which, name)) == sp::menu::Result::Changed) {
                            apply_live_settings();
                        }
                        note_menu_press(any_menu_key, pad_source(event.cbutton.which));
                    }
                    break;
                }
                // Back (Select) or Guide opens and closes the settings menu.
                if (event.cbutton.button == SDL_CONTROLLER_BUTTON_BACK || event.cbutton.button == SDL_CONTROLLER_BUTTON_GUIDE) {
                    menu_key(sp::menu::Key::Toggle, pad_source(event.cbutton.which));
                }
                else if (sp::menu::is_open()) {
                    switch (event.cbutton.button) {
                    case SDL_CONTROLLER_BUTTON_DPAD_UP: menu_pad_direction(sp::menu::Key::Up, event.cbutton.which, event.cbutton.button); break;
                    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: menu_pad_direction(sp::menu::Key::Down, event.cbutton.which, event.cbutton.button); break;
                    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: menu_pad_direction(sp::menu::Key::Left, event.cbutton.which, event.cbutton.button); break;
                    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: menu_pad_direction(sp::menu::Key::Right, event.cbutton.which, event.cbutton.button); break;
                    case SDL_CONTROLLER_BUTTON_A: menu_key(sp::menu::Key::Ok, pad_source(event.cbutton.which)); break;
                    case SDL_CONTROLLER_BUTTON_B: menu_key(sp::menu::Key::Back, pad_source(event.cbutton.which)); break;
                    case SDL_CONTROLLER_BUTTON_Y: menu_key(sp::menu::Key::Default, pad_source(event.cbutton.which)); break;
                    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: menu_key(sp::menu::Key::Prev, pad_source(event.cbutton.which)); break;
                    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: menu_key(sp::menu::Key::Next, pad_source(event.cbutton.which)); break;
                    default: break;
                    }
                }
                break;
            case SDL_CONTROLLERBUTTONUP:
                stop_menu_repeat(event.cbutton.which, event.cbutton.button);
                break;
            case SDL_CONTROLLERAXISMOTION:
                // A trigger pulled while the CONTROLS page waits for a gamepad button. Only a
                // fresh pull counts (pressed past 20000 from below 8000), so a trigger already
                // held when the wait began does not answer it.
                if (event.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT || event.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) {
                    // armed: the trigger has been at rest (below 8000) since the wait began.
                    bool& armed = trigger_armed[event.caxis.which][event.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT];
                    if (event.caxis.value < 8000) {
                        armed = true;
                    }
                    if (sp::menu::capturing() == 1 && armed && event.caxis.value > 20000) {
                        armed = false;
                        const char* name = event.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT ? "lefttrigger" : "righttrigger";
                        if (sp::menu::capture_pad(pad_list_name(event.caxis.which, name)) == sp::menu::Result::Changed) {
                            apply_live_settings();
                        }
                    }
                    break;
                }
                // Either stick moves the settings menu: one step per push.
                if (event.caxis.axis <= SDL_CONTROLLER_AXIS_RIGHTY) {
                    // One latch per gamepad and axis, so a second pad's push is not hidden by the first.
                    int& held = menu_latches[event.caxis.which][event.caxis.axis];
                    int dir = event.caxis.value > 20000 ? 1 : event.caxis.value < -20000 ? -1 : (event.caxis.value > -9000 && event.caxis.value < 9000) ? 0 : held;
                    if (dir != held) {
                        held = dir;
                        stop_menu_repeat(event.caxis.which, 100 + event.caxis.axis);
                        if (dir != 0 && sp::menu::capturing() == 1) {
                            // A C button answers; a stick does not.
                            if (event.caxis.axis >= SDL_CONTROLLER_AXIS_RIGHTX && from_n64_pad(event.caxis.which)) {
                                const char* name = event.caxis.axis == SDL_CONTROLLER_AXIS_RIGHTY ? (dir < 0 ? "c_up" : "c_down") : (dir < 0 ? "c_left" : "c_right");
                                if (sp::menu::capture_pad(name) == sp::menu::Result::Changed) {
                                    apply_live_settings();
                                }
                                note_menu_press(any_menu_key, pad_source(event.caxis.which));
                            }
                        }
                        else if (dir != 0 && sp::menu::is_open()) {
                            bool horizontal = event.caxis.axis == SDL_CONTROLLER_AXIS_LEFTX || event.caxis.axis == SDL_CONTROLLER_AXIS_RIGHTX;
                            menu_pad_direction(horizontal ? (dir > 0 ? sp::menu::Key::Right : sp::menu::Key::Left)
                                                          : (dir > 0 ? sp::menu::Key::Down : sp::menu::Key::Up),
                                event.caxis.which, 100 + event.caxis.axis);
                        }
                    }
                }
                break;
            case SDL_MOUSEBUTTONDOWN: {
                // In the menu a trigger does nothing else, so its click counts there.
                if (valve_trigger_pulled() && (!sp::menu::is_open() || sp::menu::capturing() != 0)) {
                    break;
                }
                if (menu_click_spent && event.button.clicks > 1) {
                    if (std::getenv("SP_MENU_DEBUG") != nullptr) {
                        fprintf(stderr, "[sp] rest of a double click ignored\n");
                    }
                    break;
                }
                const uint32_t place_before = sp::menu::place();
                menu_click_spent = false;
                // The CONTROLS page waits for a key: a mouse button can take the action too.
                if (sp::menu::capturing() == 2) {
                    if (sp::menu::capture_mouse(event.button.button - SDL_BUTTON_LEFT) == sp::menu::Result::Changed) {
                        apply_live_settings();
                    }
                    menu_click_spent = sp::menu::place() != place_before;
                    break;
                }
                if (sp::menu::is_open()) {
                    if (sp::menu::capturing() != 0) {
                        sp::menu::capture_cancel();   // it waits for a gamepad button
                    }
                    else if (event.button.button == SDL_BUTTON_LEFT || event.button.button == SDL_BUTTON_RIGHT) {
                        menu_mouse(event.button.x, event.button.y, event.button.button == SDL_BUTTON_LEFT ? 1 : -1);
                    }
                    menu_click_spent = sp::menu::place() != place_before;
                    break;
                }
                if (event.button.button >= SDL_BUTTON_LEFT && event.button.button <= SDL_BUTTON_RIGHT) {
                    const unsigned bit = 1u << (event.button.button - SDL_BUTTON_LEFT);
                    if (mouse_captured.load()) {
                        mouse_buttons.fetch_or(bit);
                    }
                    else if (mouse_on.load() && !sp::menu::is_open() && window != nullptr &&
                             (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS)) {
                        // This click captures the mouse; it does not reach the game.
                        if (SDL_SetRelativeMouseMode(SDL_TRUE) == 0) {
                            mouse_motion.store(0);
                            mouse_buttons.store(0);
                            mouse_epoch.fetch_add(1);
                            mouse_captured.store(true);
                        }
                        else {
                            fprintf(stderr, "[sp] mouse capture failed: %s\n", SDL_GetError());
                        }
                    }
                }
                break;
            }
            case SDL_MOUSEBUTTONUP:
                if (event.button.button >= SDL_BUTTON_LEFT && event.button.button <= SDL_BUTTON_RIGHT) {
                    mouse_buttons.fetch_and(~(1u << (event.button.button - SDL_BUTTON_LEFT)));
                }
                break;
            case SDL_MOUSEWHEEL:
                if (sp::menu::is_open()) {
                    for (int i = std::min(std::abs(event.wheel.y), 4); i > 0; i--) {
                        menu_input([&] { return sp::menu::wheel(event.wheel.y > 0); });
                    }
                    break;
                }
                if (mouse_captured.load(std::memory_order_relaxed) && event.wheel.y != 0) {
                    int steps = wheel_steps.load(std::memory_order_relaxed);   // get_input uses them up meanwhile
                    while (!wheel_steps.compare_exchange_weak(steps, std::clamp(steps + std::clamp(event.wheel.y, -4, 4), -4, 4), std::memory_order_relaxed)) {}
                }
                break;
            case SDL_MOUSEMOTION:
                if (mouse_captured.load(std::memory_order_relaxed)) {
                    add_mouse_motion(event.motion.xrel, event.motion.yrel);
                }
                else {
                    // A pointer that stands still must not choose another row (change_fullscreen).
                    // (windowID 0: a test script's own.)
                    int x = 0, y = 0;
                    SDL_GetGlobalMouseState(&x, &y);
                    const bool moved = x != pointer_x || y != pointer_y;
                    pointer_x = x;
                    pointer_y = y;
                    if (sp::menu::is_open() && (moved || event.motion.windowID == 0)) {
                        menu_mouse(event.motion.x, event.motion.y, 0);
                    }
                }
                break;
            case SDL_WINDOWEVENT:
                if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                    // Alt+Tab and the like: let the mouse go; a click captures it again.
                    release_mouse();
#ifdef _WIN32
                    // RT64's fullscreen is a window that stays in view, which is Borderless. SDL does this on Linux.
                    DWORD process = 0;
                    GetWindowThreadProcessId(GetForegroundWindow(), &process);
                    // The style: while the game starts, the window is not fullscreen yet, and would come back small.
                    const bool full = fullscreen_now && (GetWindowLongPtr(window_hwnd, GWL_STYLE) & WS_POPUP) != 0;
                    if (full && !sp::settings().borderless && process != GetCurrentProcessId()) {   // not for our own message box
                        SDL_MinimizeWindow(window);
                    }
#endif
                }
                break;
            case SDL_CONTROLLERDEVICEADDED:
                pads_added();
                break;
            case SDL_CONTROLLERDEVICEREMOVED: {
                menu_latches.erase(event.cdevice.which);
                menu_repeats.erase(event.cdevice.which);
                trigger_armed.erase(event.cdevice.which);
                int lost_port = -1;
                uint32_t lost_used = 0;
                std::unique_lock pad_lock{ pads_mutex };
                for (int port = 0; port < 4; port++) {
                    auto& pad = pads[port];
                    if (pad != nullptr &&
                        SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad)) == event.cdevice.which) {
                        SDL_GameControllerClose(pad);
                        pad = nullptr;
                        lost_port = port;
                        lost_used = pad_used_at[port].exchange(0);
                        // Port 1 also carries the keyboard and mouse: its hold stays.
                        if (port != 0) {
                            held_back[port] = 0;
                            swallow_ports.fetch_and(~(1u << port));
                        }
                    }
                }
                pad_lock.unlock();
                if (lost_port >= 0) {
                    pad_lost(lost_port, lost_used);
                }
                break;
            }
            default:
                break;
            }
        }
        const uint32_t place = sp::menu::place();   // every pass, so no visit to another page is missed
        for (auto& [which, held] : menu_repeats) {
            if (held.place != 0 && held.place == place && SDL_TICKS_PASSED(SDL_GetTicks(), held.next)) {
                held.next = SDL_GetTicks() + 90;
                if (held.key == sp::menu::Key::Up || held.key == sp::menu::Key::Down || sp::menu::on_number()) {
                    menu_key(held.key, pad_source(which));
                }
            }
        }
        // The settings menu (opened by a gamepad too) and mouse = off let the mouse go.
        if (mouse_captured.load(std::memory_order_relaxed) && (sp::menu::is_open() || !mouse_on.load(std::memory_order_relaxed))) {
            release_mouse();
        }
        // Publish the keyboard for get_input. Taken after the event loop, so every key change
        // in this copy has had its event handled above (Alt+Enter has set return_held_back).
        {
            int key_count = 0;
            const Uint8* sdl_keys = SDL_GetKeyboardState(&key_count);
            key_count = std::clamp(key_count, 0, (int)SDL_NUM_SCANCODES);
            const bool focused = window != nullptr && (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0;
            const bool steam_keys = valve_pad_in_use();
            const bool skip_return = sdl_keys[SDL_SCANCODE_LALT] || sdl_keys[SDL_SCANCODE_RALT] || return_held_back;
            std::lock_guard snapshot_lock{ key_snapshot_mutex };
            key_snapshot.keys.fill(0);
            if (!steam_keys) {
                std::memcpy(key_snapshot.keys.data(), sdl_keys, (size_t)key_count);
            }
            key_snapshot.focused = focused;
            key_snapshot.skip_return = skip_return;
            key_snapshot.menu_open = sp::menu::is_open();
        }
    }

    // ---------------------------------------------------------------- audio
    SDL_AudioCVT audio_convert;
    SDL_AudioDeviceID audio_device = 0;
    std::atomic<uint32_t> sample_rate{ 48000 };        // set by the game's audio set-up, read by the VI thread
    std::atomic<uint32_t> output_sample_rate{ 48000 };
    constexpr uint32_t input_channels = 2;
    uint32_t output_channels = 2;
    constexpr uint32_t duplicated_input_frames = 4;
    uint32_t discarded_output_frames;
    constexpr uint32_t bytes_per_frame = input_channels * sizeof(float);

    void queue_samples(int16_t* audio_data, size_t sample_count) {
        // SP_AUDIO_DUMP=file: append the game's raw output (s16 stereo, word-swapped pairs,
        // at the game's rate) for offline checks. See tools/audiocheck.py.
        static FILE* dump = [] {
            const char* env = std::getenv("SP_AUDIO_DUMP");
            return env ? std::fopen(env, "wb") : nullptr;
        }();
        if (dump != nullptr) {
            std::fwrite(audio_data, sizeof(int16_t), sample_count, dump);
            std::fflush(dump);
        }
        static std::vector<float> swap_buffer;
        static std::array<float, duplicated_input_frames * input_channels> duplicated_sample_buffer;

        size_t resampled_sample_count = sample_count + duplicated_input_frames * input_channels;
        size_t max_sample_count = std::max(resampled_sample_count, resampled_sample_count * audio_convert.len_mult);
        if (max_sample_count > swap_buffer.size()) {
            swap_buffer.resize(max_sample_count);
        }
        for (size_t i = 0; i < duplicated_input_frames * input_channels; i++) {
            swap_buffer[i] = duplicated_sample_buffer[i];
        }
        // Samples arrive word-swapped: left and right are exchanged by the endian handling.
        const float gain = (0.5f / 32768.0f) * main_volume.load(std::memory_order_relaxed); // one value per buffer
        for (size_t i = 0; i < sample_count; i += input_channels) {
            swap_buffer[i + 0 + duplicated_input_frames * input_channels] = audio_data[i + 1] * gain;
            swap_buffer[i + 1 + duplicated_input_frames * input_channels] = audio_data[i + 0] * gain;
        }
        if (sample_count <= duplicated_input_frames * input_channels) {
            return;
        }
        for (size_t i = 0; i < duplicated_input_frames * input_channels; i++) {
            duplicated_sample_buffer[i] = swap_buffer[i + sample_count];
        }

        audio_convert.buf = reinterpret_cast<Uint8*>(swap_buffer.data());
        audio_convert.len = (int)((sample_count + duplicated_input_frames * input_channels) * sizeof(swap_buffer[0]));
        if (SDL_ConvertAudio(&audio_convert) < 0) {
            throw std::runtime_error("Error using SDL audio converter");
        }

        uint64_t cur_queued_microseconds = uint64_t(SDL_GetQueuedAudioSize(audio_device)) / bytes_per_frame * 1000000 / sample_rate;
        uint32_t num_bytes_to_queue = audio_convert.len_cvt - output_channels * discarded_output_frames * sizeof(swap_buffer[0]);
        // Skip half the discarded frames at the start, in whole frames (an odd count started
        // the queue on a right sample).
        float* samples_to_queue = swap_buffer.data() + output_channels * (discarded_output_frames / 2);

        // Skip samples when too much audio is queued, so latency does not build up.
        uint32_t skip_factor = (uint32_t)(cur_queued_microseconds / 100000);
        if (skip_factor != 0) {
            // Whole stereo frames only: halving the byte count of an odd number of frames left
            // half a frame in the queue, and every later buffer had left and right swapped.
            const uint32_t frame_bytes = (uint32_t)(output_channels * sizeof(swap_buffer[0]));
            const uint32_t skip_ratio = 1u << std::min<uint32_t>(skip_factor, 16);
            const uint32_t frames_kept = num_bytes_to_queue / frame_bytes / skip_ratio;
            for (size_t i = 0; i < frames_kept; i++) {
                samples_to_queue[2 * i + 0] = samples_to_queue[2 * skip_ratio * i + 0];
                samples_to_queue[2 * i + 1] = samples_to_queue[2 * skip_ratio * i + 1];
            }
            num_bytes_to_queue = frames_kept * frame_bytes;
        }
        SDL_QueueAudio(audio_device, samples_to_queue, num_bytes_to_queue);
    }

    size_t get_frames_remaining() {
        constexpr float buffer_offset_frames = 1.0f;
        uint64_t buffered_byte_count = SDL_GetQueuedAudioSize(audio_device);
        buffered_byte_count = buffered_byte_count * 2 * sample_rate / output_sample_rate / output_channels;
        uint32_t frames_per_vi = (sample_rate / 60);
        if (buffered_byte_count > (buffer_offset_frames * bytes_per_frame * frames_per_vi)) {
            buffered_byte_count -= (uint64_t)(buffer_offset_frames * bytes_per_frame * frames_per_vi);
        }
        else {
            buffered_byte_count = 0;
        }
        return static_cast<uint32_t>(buffered_byte_count / bytes_per_frame);
    }

    void update_audio_converter() {
        if (SDL_BuildAudioCVT(&audio_convert, AUDIO_F32, input_channels, sample_rate, AUDIO_F32, output_channels, output_sample_rate) < 0) {
            throw std::runtime_error("Error creating SDL audio converter");
        }
        discarded_output_frames = duplicated_input_frames * output_sample_rate / sample_rate;
    }

    void set_frequency(uint32_t freq) {
        sample_rate = freq;
        update_audio_converter();
    }

    void reset_audio(uint32_t output_freq) {
        SDL_AudioSpec spec_desired{};
        spec_desired.freq = (int)output_freq;
        spec_desired.format = AUDIO_F32;
        spec_desired.channels = (Uint8)output_channels;
        spec_desired.samples = 0x100;
        audio_device = SDL_OpenAudioDevice(nullptr, false, &spec_desired, nullptr, 0);
        if (audio_device == 0) {
            exit_error(std::string("SDL error opening audio device: ") + SDL_GetError());
        }
        SDL_PauseAudioDevice(audio_device, 0);
        output_sample_rate = output_freq;
        try {
            update_audio_converter();
        }
        catch (const std::exception& e) {
            exit_error(e.what());
        }
    }

    // ---------------------------------------------------------------- input
    // N64 button bits.
    enum : uint16_t {
        BTN_A = 0x8000, BTN_B = 0x4000, BTN_Z = 0x2000, BTN_START = 0x1000,
        BTN_DU = 0x0800, BTN_DD = 0x0400, BTN_DL = 0x0200, BTN_DR = 0x0100,
        BTN_L = 0x0020, BTN_R = 0x0010,
        BTN_CU = 0x0008, BTN_CD = 0x0004, BTN_CL = 0x0002, BTN_CR = 0x0001,
    };

    void poll_input() {}

    // Scripted input for test runs. SP_PAD_SCRIPT is a list of "ms:state" steps separated
    // by ';'. A state is button names joined by '+', or '-' for nothing held. Names:
    // A B Z START L R CU CD CL CR DU DD DL DR UP DOWN LEFT RIGHT (the last four move the stick).
    // Example: SP_PAD_SCRIPT="12000:START;12200:-;15000:DOWN;15200:-;16000:A;16200:-"
    // Times count from the first controller read. Pair every press with a release.
    // A step written "!n:state" counts game frames (graphics tasks the game submitted, sp::gfx_tasks),
    // so replays follow the game's own pace; "#n:state" counts controller-1 reads (these drift: the
    // game reads the pad at the VI rate, not once per frame). "@x,y" in a state sets the stick
    // exactly, e.g. "!812:A+Z@0.42,-1". SP_PAD_SCRIPT_FILE=path reads the script from a file;
    // SP_PAD_RECORD=path writes the player's own controller-1 state as "!" steps (one line per
    // change), to replay a route later.
    struct PadStep {
        uint32_t ms;
        uint16_t buttons;
        float x, y;
        bool by_reads = false;
        bool by_frames = false;
        bool exact_stick = false;
    };

    std::vector<PadStep> parse_pad_script(const char* text) {
        static const struct { const char* name; uint16_t bit; float x, y; } names[] = {
            { "A", BTN_A, 0, 0 }, { "B", BTN_B, 0, 0 }, { "Z", BTN_Z, 0, 0 }, { "START", BTN_START, 0, 0 },
            { "L", BTN_L, 0, 0 }, { "R", BTN_R, 0, 0 },
            { "CU", BTN_CU, 0, 0 }, { "CD", BTN_CD, 0, 0 }, { "CL", BTN_CL, 0, 0 }, { "CR", BTN_CR, 0, 0 },
            { "DU", BTN_DU, 0, 0 }, { "DD", BTN_DD, 0, 0 }, { "DL", BTN_DL, 0, 0 }, { "DR", BTN_DR, 0, 0 },
            { "UP", 0, 0, 1 }, { "DOWN", 0, 0, -1 }, { "LEFT", 0, -1, 0 }, { "RIGHT", 0, 1, 0 },
        };
        std::vector<PadStep> steps;
        std::string all = text;
        size_t pos = 0;
        while (pos < all.size()) {
            size_t end = all.find(';', pos);
            if (end == std::string::npos) {
                end = all.size();
            }
            std::string step = all.substr(pos, end - pos);
            pos = end + 1;
            size_t first = step.find_first_not_of(" \t\r\n");
            if (first == std::string::npos) {
                continue;
            }
            step = step.substr(first);
            size_t colon = step.find(':');
            if (colon == std::string::npos) {
                continue;
            }
            const bool by_reads = (step[0] == '#');
            const bool by_frames = (step[0] == '!');
            PadStep out{ (uint32_t)std::strtoul(step.c_str() + ((by_reads || by_frames) ? 1 : 0), nullptr, 10), 0, 0.0f, 0.0f };
            out.by_reads = by_reads;
            out.by_frames = by_frames;
            std::string state = step.substr(colon + 1);
            size_t at = state.find('@');
            if (at != std::string::npos) {
                std::string stick = state.substr(at + 1);
                state = state.substr(0, at);
                out.exact_stick = true;
                out.x = std::strtof(stick.c_str(), nullptr);
                size_t comma = stick.find(',');
                out.y = (comma != std::string::npos) ? std::strtof(stick.c_str() + comma + 1, nullptr) : 0.0f;
            }
            size_t name_pos = 0;
            while (name_pos < state.size()) {
                size_t plus = state.find('+', name_pos);
                if (plus == std::string::npos) {
                    plus = state.size();
                }
                std::string name = state.substr(name_pos, plus - name_pos);
                name_pos = plus + 1;
                for (const auto& entry : names) {
                    if (name == entry.name) {
                        out.buttons |= entry.bit;
                        if (!out.exact_stick) {
                            out.x += entry.x;
                            out.y += entry.y;
                        }
                    }
                }
            }
            steps.push_back(out);
        }
        return steps;
    }

    // Controller-1 reads since start (the time base of "#n" steps and of SP_PAD_RECORD).
    uint32_t pad_reads = 0;

    void apply_pad_script(uint16_t& buttons, float& x, float& y) {
        static const std::vector<PadStep> steps = [] {
            std::string text;
            if (const char* path = std::getenv("SP_PAD_SCRIPT_FILE")) {
                std::ifstream in{ path };
                std::string line;
                while (std::getline(in, line)) {
                    size_t hash_comment = line.find("//");
                    text += line.substr(0, hash_comment) + ";";
                }
                fprintf(stderr, "[sp] pad script file %s: %zu bytes\n", sp::log_path(path).c_str(), text.size());
            }
            if (const char* env = std::getenv("SP_PAD_SCRIPT")) {
                text += env;
            }
            return text.empty() ? std::vector<PadStep>{} : parse_pad_script(text.c_str());
        }();
        if (steps.empty()) {
            return;
        }
        static const uint32_t start = SDL_GetTicks();
        uint32_t now = SDL_GetTicks() - start;
        const uint32_t frames = sp::gfx_tasks.load(std::memory_order_relaxed);
        const PadStep* current = nullptr;
        for (const auto& step : steps) {
            const uint32_t clock = step.by_frames ? frames : step.by_reads ? pad_reads : now;
            if (step.ms <= clock) {
                current = &step;
            }
        }
        static const PadStep* logged = nullptr;
        static int logged_lines = 0;
        if (current != logged) {
            logged = current;
            if (logged_lines++ < 400) {
                fprintf(stderr, "[sp] pad script at %u ms (read %u, frame %u): buttons %04X\n", now, pad_reads, frames, current ? current->buttons : 0);
            }
        }
        if (current != nullptr) {
            buttons |= current->buttons;
            if (current->exact_stick) {
                x = current->x;
                y = current->y;
            }
            else {
                x += current->x;
                y += current->y;
            }
        }
    }

    // Test aid, setting start=E-S (e.g. --set start=1-4): once Story Mode gameplay runs, go to that
    // level through the level select cheat (bit 80, switched on below in get_input). It opens the
    // pause menu, enters LEVEL SELECT, presses NEXT LEVEL until the episode and stage words
    // (0x800C4200, 0x800C4204; they follow the cursor at once) show the target, then GO BACK, which
    // loads it. The level card that follows is left to the player (START). Order of the list:
    // 1-1, 1-2, 1-3, 1-4, town defence, 2-1, town defence, 2-2, 2-3, town defence, 3-1, ...
    void apply_start(uint16_t& buttons, float& y) {
        static const std::pair<uint32_t, uint32_t> target = [] {
            const std::string& s = sp::settings().start;
            // "off" is also 3 characters: only "E-S" names a target.
            if (s.size() != 3 || s[1] != '-') return std::pair<uint32_t, uint32_t>{ 0, 0 };
            return std::pair<uint32_t, uint32_t>{ (uint32_t)(s[0] - '0'), (uint32_t)(s[2] - '0') };
        }();
        if (target.first == 0 || sp::rdram_base == nullptr) {
            return;
        }
        enum class Step { WaitPlay, Pause, Down, Open, Next, Check, Back1, Back2, Load, Done };
        static Step step = Step::WaitPlay;
        static uint32_t since = 0, play_since = 0;
        static int nexts = 0;
        if (step == Step::Done) {
            return;
        }
        const uint32_t now = SDL_GetTicks();
        uint32_t mode, menu_open, episode, stage, cutscene;
        std::memcpy(&mode, sp::rdram_base + sp::ram::mode, 4);
        std::memcpy(&menu_open, sp::rdram_base + sp::ram::menu_depth, 4);
        std::memcpy(&cutscene, sp::rdram_base + sp::ram::cutscene, 4);
        std::memcpy(&episode, sp::rdram_base + sp::ram::episode, 4);
        std::memcpy(&stage, sp::rdram_base + sp::ram::stage, 4);
        auto go = [&](Step next) { step = next; since = now; };
        auto hold = [&](uint16_t bit, uint32_t ms) { if (now - since < ms) buttons |= bit; };
        auto stick_down = [&](uint32_t ms) { if (now - since < ms) y = -1.0f; };
        switch (step) {
            case Step::WaitPlay:
                // Gameplay (mode 13, no menu, no cutscene) for 3 s in a row.
                if (mode != 13 || menu_open != 0 || cutscene != 0) {
                    play_since = 0;
                    break;
                }
                if (play_since == 0) play_since = now;
                if (now - play_since < 3000) break;
                if (episode == target.first && stage == target.second) {
                    fprintf(stderr, "[sp] start: already in %u-%u\n", episode, stage);
                    go(Step::Done);
                    break;
                }
                fprintf(stderr, "[sp] start: going from %u-%u to %u-%u by level select\n", episode, stage, target.first, target.second);
                go(Step::Pause);
                break;
            case Step::Pause:
                hold(BTN_START, 300);
                if (now - since >= 2000) {
                    // The pause menu must be open now; if not, wait for gameplay and try again.
                    static int tries = 0;
                    if (menu_open != 0) {
                        go(Step::Down);
                    }
                    else if (++tries < 3) {
                        play_since = 0;
                        go(Step::WaitPlay);
                    }
                    else {
                        fprintf(stderr, "[sp] start: the pause menu did not open, giving up\n");
                        go(Step::Done);
                    }
                }
                break;
            case Step::Down: stick_down(100); if (now - since >= 2000) go(Step::Open); break;
            case Step::Open: hold(BTN_A, 100); if (now - since >= 2000) go(Step::Next); break;
            case Step::Next: hold(BTN_A, 100); if (now - since >= 900) go(Step::Check); break;
            case Step::Check:
                nexts++;
                if (episode == target.first && stage == target.second) {
                    fprintf(stderr, "[sp] start: %u-%u after %d NEXT LEVEL presses\n", episode, stage, nexts);
                    go(Step::Back1);
                }
                else if (nexts >= 40) {
                    fprintf(stderr, "[sp] start: %u-%u not found in 40 presses, giving up\n", target.first, target.second);
                    go(Step::Done);
                }
                else {
                    go(Step::Next);
                }
                break;
            case Step::Back1: stick_down(100); if (now - since >= 1500) go(Step::Back2); break;
            case Step::Back2: stick_down(100); if (now - since >= 1500) go(Step::Load); break;
            case Step::Load: hold(BTN_A, 100); if (now - since >= 300) go(Step::Done); break;
            case Step::Done: break;
        }
    }

    // SP_PAD_RECORD=path: write controller 1's final state on each change, as "!frame:state@x,y"
    // lines (stick to 0.01), for SP_PAD_SCRIPT_FILE. Releases are written as "-@0,0".
    void record_pad(uint16_t buttons, float x, float y) {
        static FILE* out = [] {
            const char* path = std::getenv("SP_PAD_RECORD");
            FILE* f = path ? std::fopen(path, "w") : nullptr;
            if (f != nullptr) {
                fprintf(f, "// South Park: Recompiled pad recording. Replay: SP_PAD_SCRIPT_FILE=<this file>\n");
            }
            return f;
        }();
        if (out == nullptr) {
            return;
        }
        static const struct { const char* name; uint16_t bit; } names[] = {
            { "A", BTN_A }, { "B", BTN_B }, { "Z", BTN_Z }, { "START", BTN_START }, { "L", BTN_L }, { "R", BTN_R },
            { "CU", BTN_CU }, { "CD", BTN_CD }, { "CL", BTN_CL }, { "CR", BTN_CR },
            { "DU", BTN_DU }, { "DD", BTN_DD }, { "DL", BTN_DL }, { "DR", BTN_DR },
        };
        const int qx = (int)std::lround(std::clamp(x, -1.0f, 1.0f) * 100.0f);
        const int qy = (int)std::lround(std::clamp(y, -1.0f, 1.0f) * 100.0f);
        static uint16_t last_buttons = 0xFFFF;
        static int last_x = 1000, last_y = 1000;
        if (buttons == last_buttons && qx == last_x && qy == last_y) {
            return;
        }
        last_buttons = buttons;
        last_x = qx;
        last_y = qy;
        std::string state;
        for (const auto& entry : names) {
            if (buttons & entry.bit) {
                state += state.empty() ? "" : "+";
                state += entry.name;
            }
        }
        fprintf(out, "!%u:%s@%.2f,%.2f\n", sp::gfx_tasks.load(std::memory_order_relaxed), state.empty() ? "-" : state.c_str(), qx / 100.0f, qy / 100.0f);
        std::fflush(out);
    }

    // Controls from the settings (sp::Settings::bindings), turned into SDL codes at start and
    // again when the settings menu changes them (build_bindings, under pads_mutex: the game
    // thread reads them in get_input). Order: the 14 buttons, then the 4 stick directions
    // (keyboard only). All 14 buttons can be bound on the gamepad and to mouse buttons.
    enum { BindStickUp = 14, BindStickDown, BindStickLeft, BindStickRight, BindCount };
    constexpr int bind_button_count = 14;
    const uint16_t bind_buttons[bind_button_count] = {
        BTN_A, BTN_B, BTN_Z, BTN_START, BTN_L, BTN_R, BTN_CU, BTN_CD, BTN_CL, BTN_CR, BTN_DU, BTN_DD, BTN_DL, BTN_DR,
    };
    const char* const* const bind_names = sp::action_names;
    struct PadBind { bool is_axis; int code; };
    std::vector<SDL_Scancode> key_binds[BindCount];
    std::vector<PadBind> pad_binds[bind_button_count];
    // Stick roles (sp::resolved_pad_stick / _c_stick): 0 none, 1 left, 2 right.
    // [1]: of an N64-style gamepad.
    int pad_aim_stick[2] = { 2, 2 }, pad_c_stick[2] = { 1, 1 };
    // An N64-style gamepad's C buttons up, down, left, right (the right stick, sp_n64pad.h) in a pad_* list
    // are PadBind codes from here on; one that is in a list no longer moves the stick.
    constexpr int c_button_code = 100;
    bool c_button_bound[4] = {};

    // The right stick of the gamepad on a port, without the C buttons that have an action of their own.
    void right_stick(int port, float& x, float& y) {
        x = SDL_GameControllerGetAxis(pads[port], SDL_CONTROLLER_AXIS_RIGHTX) / 32767.0f;
        y = SDL_GameControllerGetAxis(pads[port], SDL_CONTROLLER_AXIS_RIGHTY) / 32767.0f;
        if (n64_pads[port]) {
            if (c_button_bound[y < 0.0f ? 0 : 1]) y = 0.0f;
            if (c_button_bound[x < 0.0f ? 2 : 3]) x = 0.0f;
        }
    }

    // Is the control of a pad_* list pressed on that port? in_menu: the game's menus use A, B, Start, the
    // D-pad and the sticks themselves.
    bool pad_bind_down(int port, PadBind bind, bool in_menu, bool modern) {
        SDL_GameController* const pad = pads[port];
        if (bind.code >= c_button_code) {
            const int way = bind.code - c_button_code;
            const int value = SDL_GameControllerGetAxis(pad, way < 2 ? SDL_CONTROLLER_AXIS_RIGHTY : SDL_CONTROLLER_AXIS_RIGHTX);
            return n64_pads[port] && !in_menu && (way % 2 == 0 ? value < -16384 : value > 16384);
        }
        if (n64_pads[port]) {   // as sp::n64_pad_name
            if (bind.is_axis) bind.code = bind.code == SDL_CONTROLLER_AXIS_TRIGGERLEFT ? SDL_CONTROLLER_AXIS_TRIGGERRIGHT : SDL_CONTROLLER_AXIS_TRIGGERLEFT;
            else if (!modern && bind.code == SDL_CONTROLLER_BUTTON_X) bind.code = SDL_CONTROLLER_BUTTON_B;
            else if (!modern && bind.code == SDL_CONTROLLER_BUTTON_B) bind.code = SDL_CONTROLLER_BUTTON_X;
        }
        if (bind.is_axis) {
            return SDL_GameControllerGetAxis(pad, (SDL_GameControllerAxis)bind.code) > 0.3f * 32767.0f;
        }
        if (in_menu) {
            switch (bind.code) {
            case SDL_CONTROLLER_BUTTON_A: case SDL_CONTROLLER_BUTTON_B: case SDL_CONTROLLER_BUTTON_START:
            case SDL_CONTROLLER_BUTTON_DPAD_UP: case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
            case SDL_CONTROLLER_BUTTON_DPAD_LEFT: case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
                return false;
            default:
                break;
            }
        }
        return SDL_GameControllerGetButton(pad, (SDL_GameControllerButton)bind.code) != 0;
    }
    // Mouse buttons (left, middle, right): index into bind_buttons, or -1.
    int mouse_actions[3] = { 2, 0, 5 };
    // Mouse buttons named in a key_* list (bits as in mouse_buttons): RecompLauncher's Keyboard row
    // takes a click too.
    unsigned key_mouse[14] = {};

    std::vector<std::string> split_names(const std::string& text) {
        std::vector<std::string> out;
        size_t begin = 0;
        while (begin <= text.size()) {
            size_t end = text.find(',', begin);
            std::string name = text.substr(begin, end == std::string::npos ? std::string::npos : end - begin);
            size_t first = name.find_first_not_of(" \t");
            size_t last = name.find_last_not_of(" \t");
            if (first != std::string::npos) {
                out.push_back(name.substr(first, last - first + 1));
            }
            if (end == std::string::npos) {
                break;
            }
            begin = end + 1;
        }
        return out;
    }

    // A key name from settings.cfg to its scancode (0 = unknown), with the names RecompLauncher
    // writes that SDL calls something else.
    int resolve_key_name(const char* text) {
        std::string name = text != nullptr ? text : "";
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        if (name == "shift") name = "left shift";
        else if (name == "ctrl") name = "left ctrl";
        else if (name == "alt") name = "left alt";
        else if (name == "enter") name = "return";
        return name.empty() ? 0 : (int)SDL_GetScancodeFromName(name.c_str());
    }

    // Mouse settings and invert_look for the game thread (atomics: the menu changes them on the
    // window thread).
    void apply_mouse_settings() {
        invert_look_now.store(sp::settings().invert_look, std::memory_order_relaxed);
        turn_percent.store(sp::settings().turn_sensitivity, std::memory_order_relaxed);
        look_percent.store(sp::settings().look_sensitivity, std::memory_order_relaxed);
        deadzone_percent.store(sp::settings().deadzone, std::memory_order_relaxed);
        modern_on.store(sp::settings().control_style == "modern", std::memory_order_relaxed);
        static std::string logged_style;
        if (logged_style != sp::settings().control_style) {
            if (!logged_style.empty()) {
                ask_control_style = false;   // chosen already, in the first 2 s
            }
            logged_style = sp::settings().control_style;
            fprintf(stderr, "[sp] control style %s\n", logged_style.c_str());
        }
        modern_invert.store(sp::settings().modern_invert_look, std::memory_order_relaxed);
        if (log_verbose.exchange(sp::settings().log_verbose) != sp::settings().log_verbose) {
            fprintf(stderr, "[log] level %s\n", sp::settings().log_verbose ? "verbose" : "normal");
            if (sp::settings().log_verbose) {
                log_verbose_epoch.fetch_add(1);   // the pad and frame-rate lines start afresh
            }
        }
        mouse_on.store(sp::settings().mouse, std::memory_order_relaxed);
        mouse_speed.store(sp::settings().mouse_sensitivity, std::memory_order_relaxed);
        mouse_invert.store(sp::settings().mouse_invert_y, std::memory_order_relaxed);
    }

    // Build key_binds, pad_binds, the stick roles and the mouse buttons. A name SDL does not
    // know is reported and left out. Call with pads_mutex held once the game runs.
    void build_bindings() {
        const auto& table = sp::settings().bindings;
        auto find = [&table](const std::string& name) { return table.find(sp::control_key(sp::settings(), name)); };
        for (int i = 0; i < BindCount; i++) {
            key_binds[i].clear();
            if (i < bind_button_count) {
                key_mouse[i] = 0;
            }
            auto it = find(std::string("key_") + bind_names[i]);
            for (const std::string& name : split_names(it != table.end() ? it->second : std::string())) {
                const int click = name == "mouse left" ? 0 : name == "mouse middle" ? 1 : name == "mouse right" ? 2 : -1;
                if (click >= 0 && i < bind_button_count) {
                    key_mouse[i] |= 1u << click;
                    continue;
                }
                SDL_Scancode code = (SDL_Scancode)resolve_key_name(name.c_str());
                if (code == SDL_SCANCODE_ESCAPE || code == SDL_SCANCODE_F11 || code == SDL_SCANCODE_F12) {
                    fprintf(stderr, "[sp] key_%s: \"%s\" is used by the port (settings menu, fullscreen, screenshot) and cannot be bound\n", bind_names[i], name.c_str());
                }
                else if (code == SDL_SCANCODE_UNKNOWN) {
                    fprintf(stderr, "[sp] key_%s: unknown key \"%s\"\n", bind_names[i], name.c_str());
                }
                else if (key_binds[i].size() < 4) {
                    key_binds[i].push_back(code);
                }
            }
            if (key_binds[i].empty() && (i >= bind_button_count || key_mouse[i] == 0)) {
                fprintf(stderr, "[sp] key_%s has no usable key, so it does nothing on the keyboard (',' and '#' cannot be bound)\n", bind_names[i]);
            }
        }
        std::fill(std::begin(c_button_bound), std::end(c_button_bound), false);
        for (int i = 0; i < bind_button_count; i++) {
            pad_binds[i].clear();
            auto it = find(std::string("pad_") + bind_names[i]);
            for (const std::string& name : split_names(it != table.end() ? it->second : std::string())) {
                const auto c_button = std::find(sp::action_names + 6, sp::action_names + 10, name);
                if (c_button != sp::action_names + 10) {
                    const int way = (int)(c_button - (sp::action_names + 6));
                    pad_binds[i].push_back({ false, c_button_code + way });
                    c_button_bound[way] = true;
                    continue;
                }
                SDL_GameControllerButton button = SDL_GameControllerGetButtonFromString(name.c_str());
                SDL_GameControllerAxis trigger = SDL_GameControllerGetAxisFromString(name.c_str());
                if (button == SDL_CONTROLLER_BUTTON_BACK || button == SDL_CONTROLLER_BUTTON_GUIDE) {
                    fprintf(stderr, "[sp] pad_%s: \"%s\" opens the settings menu and cannot be bound\n", bind_names[i], name.c_str());
                }
                else if (button != SDL_CONTROLLER_BUTTON_INVALID) {
                    pad_binds[i].push_back({ false, (int)button });
                }
                else if (trigger == SDL_CONTROLLER_AXIS_TRIGGERLEFT || trigger == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) {
                    pad_binds[i].push_back({ true, (int)trigger });
                }
                else {
                    fprintf(stderr, "[sp] pad_%s: unknown gamepad control \"%s\"\n", bind_names[i], name.c_str());
                }
            }
        }
        auto stick_code = [](const std::string& role) { return role == "left" ? 1 : role == "right" ? 2 : 0; };
        for (int n64 = 0; n64 < 2; n64++) {
            pad_aim_stick[n64] = stick_code(sp::resolved_pad_stick(sp::settings(), n64 != 0));
            pad_c_stick[n64] = stick_code(sp::resolved_pad_c_stick(sp::settings(), n64 != 0));
        }
        const char* const mouse_keys[3] = { "mouse_left", "mouse_middle", "mouse_right" };
        for (int m = 0; m < 3; m++) {
            mouse_actions[m] = -1;
            auto it = find(mouse_keys[m]);
            for (int i = 0; it != table.end() && i < bind_button_count; i++) {
                if (it->second == bind_names[i]) {
                    mouse_actions[m] = i;
                }
            }
            // Named in a key list, the button does that action and not its own row's.
            for (int i = 0; i < bind_button_count; i++) {
                if (key_mouse[i] & (1u << m)) {
                    mouse_actions[m] = -1;
                }
            }
        }
    }

    // SP_AUTOPLAY="start_ms,play_ms,levels" (test aid): from start_ms on, drive the game through
    // `levels` levels with no player. In gameplay (game mode 13, no menu open) it waits play_ms
    // and then asks for the game's own level end (sp::level_end_request). Everywhere else it
    // presses START and A in turn, which passes LEVEL COMPLETE, the unlock box, level cards and
    // cutscenes; on the "do you want to save?" box it moves down to NO first. Mode and menu
    // changes go to the log.
    void apply_autoplay(uint16_t& buttons, float& x, float& y) {
        struct Config { uint32_t start = 0, play = 0; int levels = 0; };
        static const Config config = [] {
            Config c;
            if (const char* env = std::getenv("SP_AUTOPLAY")) {
                std::sscanf(env, "%u,%u,%d", &c.start, &c.play, &c.levels);
            }
            return c;
        }();
        if (config.levels <= 0 || sp::rdram_base == nullptr) {
            return;
        }
        static const uint32_t begin = SDL_GetTicks();
        uint32_t now = SDL_GetTicks() - begin;
        if (now < config.start) {
            return;
        }
        uint32_t mode, menu_open, menu;
        std::memcpy(&mode, sp::rdram_base + sp::ram::mode, 4);
        std::memcpy(&menu_open, sp::rdram_base + sp::ram::menu_depth, 4);
        std::memcpy(&menu, sp::rdram_base + sp::ram::menu, 4);
        static uint32_t last_mode = ~0u, last_menu = ~0u, last_open = ~0u;
        static int logged = 0;
        if ((mode != last_mode || menu != last_menu || menu_open != last_open) && logged++ < 2000) {
            fprintf(stderr, "[sp] autoplay %u ms: mode %u menu %08X open %u\n", now, mode, menu, menu_open);
            // SP_AUTOPLAY_DUMP=1: the menu's first words, and text found one and two pointers away.
            static const bool dump = std::getenv("SP_AUTOPLAY_DUMP") != nullptr;
            auto phys = [](uint32_t a) -> uint32_t {
                if ((a >> 24) == 0x80 && (a & 0x00FFFFFF) < 0x00800000) return a & 0x00FFFFFF;
                if (a >= 0x00400000 && a < 0x00417000) return 0x00780000 + (a - 0x00400000); // paged segment
                return 0;
            };
            auto text_at = [&](uint32_t a) {
                std::string out;
                uint32_t p = phys(a);
                for (int i = 0; p != 0 && i < 24; i++) {
                    char c = (char)sp::rdram_base[(p + i) ^ 3];
                    if (c < 32 || c > 126) break;
                    out += c;
                }
                return out.size() >= 3 ? out : std::string();
            };
            if (dump && phys(menu) != 0) {
                for (int i = 0; i < 12; i++) {
                    uint32_t w;
                    std::memcpy(&w, sp::rdram_base + phys(menu) + i * 4, 4);
                    std::string line = text_at(w);
                    if (phys(w) != 0 && line.empty()) {
                        for (int k = 0; k < 40; k++) {
                            uint32_t w2;
                            std::memcpy(&w2, sp::rdram_base + phys(w) + k * 4, 4);
                            std::string t = text_at(w2);
                            if (!t.empty()) line += "[" + std::to_string(k) + ":" + t + "]";
                        }
                    }
                    fprintf(stderr, "[sp]   +%02X %08X %s\n", i * 4, w, line.c_str());
                }
            }
        }
        last_mode = mode;
        last_menu = menu;
        last_open = menu_open;

        static int levels_done = 0;
        static uint32_t gameplay_since = 0;
        static bool in_gameplay = false, ended = false;
        bool gameplay = mode == 13 && menu_open == 0;
        if (gameplay) {
            if (!in_gameplay) {
                in_gameplay = true;
                ended = false;
                gameplay_since = now;
            }
            if (!ended && now - gameplay_since >= config.play && levels_done < config.levels) {
                ended = true;
                levels_done++;
                fprintf(stderr, "[sp] autoplay %u ms: level end %d of %d\n", now, levels_done, config.levels);
                sp::level_end_request.store(true);
            }
            return;
        }
        in_gameplay = false;
        if (levels_done >= config.levels && mode != 14) {
            // All levels ended: leave the last LEVEL COMPLETE screen, then stop.
            static uint32_t stop_at = 0;
            if (stop_at == 0) {
                stop_at = now + 20000;
            }
            if (now > stop_at) {
                return;
            }
        }
        uint32_t phase = now % 3000;
        // An open menu is a block with its cursor row in the top half of word 0 and its table
        // address at +0x18: 0x00415DD0 LEVEL COMPLETE, 0x00416EE8 unlock box, 0x00416A60
        // "do you want to save?" (rows: question, yes, no), 0x00415EA0 the pak screen (SAVE,
        // DELETE, EXIT).
        uint32_t table = 0, cursor = 0;
        if ((menu >> 24) == 0x80 && (menu & 0x00FFFFFF) < 0x007FFF00) {
            std::memcpy(&table, sp::rdram_base + (menu & 0x00FFFFFF) + 0x18, 4);
            std::memcpy(&cursor, sp::rdram_base + (menu & 0x00FFFFFF), 4);
            cursor >>= 16;
        }
        if (table == sp::ram::menu_table_save || table == sp::ram::menu_table_pak) {
            // Answer NO, or leave the pak screen through EXIT: both are row 2.
            uint32_t step = now % 1000;
            if (cursor != 2) {
                if (step < 100) {
                    y -= 1.0f;
                }
            }
            else if (step >= 500 && step < 650) {
                buttons |= BTN_A;
            }
        }
        else if (phase < 150) {
            buttons |= BTN_START;
        }
        else if (phase >= 1500 && phase < 1650) {
            buttons |= BTN_A;
        }
    }

    // log_level = verbose pad lines: the game thread only copies a line into this queue; a thread
    // of its own writes them, so a slow disk never stalls input. 64 lines at most are waiting;
    // more are dropped and counted (the next written line says how many). Never freed: at exit
    // the writer may still be inside a write (stop_pad_log).
    struct PadLogQueue {
        std::mutex mutex;
        std::condition_variable wake;       // a line, or stop
        std::condition_variable finished;   // the writer ended
        std::array<std::array<char, 160>, 64> lines{};
        size_t first = 0, count = 0;
        uint32_t dropped = 0;
        bool writer_started = false, stop = false, writer_done = false;
        std::thread writer;
        // The lines go to a file of their own (<data>\logs\southpark.pad.log, set in main),
        // written with its own handle: a stalled pad write never holds stderr, which every
        // thread's log lines (and so the game's shutdown) need.
        std::filesystem::path file;
    };
    PadLogQueue& pad_log = *new PadLogQueue;

    void pad_log_writer() {
#ifdef _WIN32
        HANDLE file = INVALID_HANDLE_VALUE;
        auto last_error = [] { return GetLastError(); };
#else
        constexpr int INVALID_HANDLE_VALUE = -1;
        int file = INVALID_HANDLE_VALUE;
        auto last_error = [] { return (DWORD)errno; };
        auto CloseHandle = [](int fd) { close(fd); };
#endif
        {
            std::error_code ec;
            std::filesystem::create_directories(pad_log.file.parent_path(), ec);
#ifndef _WIN32
            file = open(pad_log.file.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
#else
            file = CreateFileW(pad_log.file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                FILE_ATTRIBUTE_NORMAL, nullptr);
#endif
        }
        if (file == INVALID_HANDLE_VALUE) {
            // Read-only, or held by another copy of the game: said once, and no more lines are taken.
            fprintf(stderr, "[pad] could not open logs\\southpark.pad.log (error %lu): no pad lines this run\n", last_error());
            std::lock_guard lock{ pad_log.mutex };
            pad_log.stop = true;   // pad_log_push takes no more lines
            pad_log.count = 0;
            pad_log.writer_done = true;
            pad_log.finished.notify_all();
            return;
        }
        auto write = [file](const char* text) {
#ifndef _WIN32
            if (::write(file, text, std::strlen(text)) < 0) {
                return;   // as on Windows: a line that cannot be written is left out
            }
#else
            DWORD written = 0;
            if (file != INVALID_HANDLE_VALUE) {
                WriteFile(file, text, (DWORD)std::strlen(text), &written, nullptr);
            }
#endif
        };
        std::unique_lock lock{ pad_log.mutex };
        for (;;) {
            pad_log.wake.wait(lock, [] { return pad_log.count != 0 || pad_log.stop; });
            if (pad_log.count == 0) {
                if (file != INVALID_HANDLE_VALUE) {
                    CloseHandle(file);
                }
                pad_log.writer_done = true;   // stop, with every queued line written
                pad_log.finished.notify_all();
                return;
            }
            std::array<char, 160> line = pad_log.lines[pad_log.first];
            pad_log.first = (pad_log.first + 1) % pad_log.lines.size();
            pad_log.count--;
            const uint32_t dropped = std::exchange(pad_log.dropped, 0);
            lock.unlock();
            if (dropped != 0) {
                char note[80];
                std::snprintf(note, sizeof note, "[pad] %u lines left out (the log could not keep up)\n", dropped);
                write(note);
            }
            write(line.data());
            lock.lock();
        }
    }

    void pad_log_push(const char* text) {
        bool started_now = false;
        {
            std::lock_guard lock{ pad_log.mutex };
            if (pad_log.stop) {
                return;
            }
            if (!pad_log.writer_started) {
                if (pad_log.file.empty()) {
                    return;   // no data folder yet
                }
                try {
                    pad_log.writer = std::thread(pad_log_writer);
                    pad_log.writer_started = true;
                }
                catch (const std::exception&) {
                    return;   // no writer thread: no pad lines
                }
                started_now = true;
            }
            if (pad_log.count == pad_log.lines.size()) {
                pad_log.dropped++;
                return;
            }
            std::snprintf(pad_log.lines[(pad_log.first + pad_log.count) % pad_log.lines.size()].data(), 160, "%s", text);
            pad_log.count++;
        }
        pad_log.wake.notify_one();
        if (started_now) {
            fprintf(stderr, "[pad] log_level verbose: pad lines go to logs\\southpark.pad.log\n");
        }
    }

    // True if a stick push (-1..1, y up) moves the game: the runtime's mapping to the N64 stick
    // (lib/N64ModernRuntime/ultramodern/src/input.cpp, convert_to_n64_range, not exported; copied
    // here), and the game zeroes an axis below 5.
    bool reaches_game(float x, float y) {
        constexpr float pi = 3.14159265358979323846f;
        const float magnitude = std::min(std::sqrt(x * x + y * y), 1.0f);
        const float angle = std::atan2(y, x);
        float angle_modulo = std::fmod(angle + 2.0f * pi, pi / 2.0f);
        if (angle_modulo > pi / 4.0f) {
            angle_modulo = pi / 2.0f - angle_modulo;
        }
        constexpr float r0 = 82.0f;
        constexpr float alpha = 1.39414574f;
        const float radius = r0 * std::sin(alpha) / std::sin(pi - angle_modulo - alpha);
        const int stick_x = (int)(std::cos(angle) * magnitude * radius);
        const int stick_y = (int)(std::sin(angle) * magnitude * radius);
        return std::abs(stick_x) >= 5 || std::abs(stick_y) >= 5;
    }

    // After the game's loop ended: the writer writes what is queued and ends. False if it is
    // still inside a write after 2 s (a stalled disk): the caller ends the process at once.
    bool stop_pad_log() {
        std::unique_lock lock{ pad_log.mutex };
        if (!pad_log.writer_started) {
            return true;
        }
        pad_log.stop = true;
        pad_log.wake.notify_one();
        const bool done = pad_log.finished.wait_for(lock, std::chrono::seconds(2), [] { return pad_log.writer_done; });
        lock.unlock();
        if (!done) {
            pad_log.writer.detach();
            return false;
        }
        pad_log.writer.join();
        return true;
    }

    // Modern controls apply: the style is on and the game is in play (mode 13).
    bool modern_play() {
        if (!modern_on.load(std::memory_order_relaxed) || sp::rdram_base == nullptr) {
            return false;
        }
        return std::atomic_ref<uint32_t>(*reinterpret_cast<uint32_t*>(sp::rdram_base + sp::ram::mode)).load(std::memory_order_relaxed) == 13;
    }

    bool get_input(int controller_num, uint16_t* buttons, float* x, float* y) {
        if (controller_num < 0 || controller_num > 3) {
            return false;
        }
        static const bool no_pads = std::getenv("SP_NOPAD") != nullptr;
        // log_level = verbose: the pad line is made under pads_mutex and queued after it is let
        // go (declared before the lock, so destroyed after it); pad_log_writer writes it.
        struct PadLine {
            char text[160];
            ~PadLine() {
                if (text[0] != 0) pad_log_push(text);
            }
        } pad_line{ { 0 } };
        std::lock_guard pad_lock{ pads_mutex };
        SDL_GameController* controller = no_pads ? nullptr : pads[controller_num];
        if (controller_num != 0 && controller == nullptr && controller_num >= forced_ports()) {
            modern_buttons[controller_num].store(0, std::memory_order_relaxed);
            return false;
        }
        uint16_t b = 0;
        uint16_t stick_c = 0;   // the C buttons pressed by a stick (Modern reads that stick itself)
        float fx = 0.0f, fy = 0.0f;

        // Port 1's keys come from the window thread's copy (key_snapshot), never from SDL's own
        // key array, which the window thread changes while it pumps events.
        // The settings menu takes all input while it is open, and until the window thread has
        // published the keys that closed it (KeySnapshot::menu_open). The port's swallow bit
        // (see held_back below) is claimed under the same lock as the copy it is used with:
        // menu_key arms it under that lock, so a claim never pairs it with keys from before.
        KeySnapshot snapshot;
        bool menu_open = false;
        bool swallow = false;
        {
            std::lock_guard snapshot_lock{ key_snapshot_mutex };
            const uint32_t bit = 1u << controller_num;
            menu_open = sp::menu::is_open() || key_snapshot.menu_open;
            if (menu_open) {
                swallow_ports.fetch_or(bit);
            }
            else {
                swallow = (swallow_ports.fetch_and(~bit) & bit) != 0;
                if (controller_num == 0) {
                    snapshot = key_snapshot;
                }
            }
        }
        if (menu_open) {
            modern_buttons[controller_num].store(0, std::memory_order_relaxed);
            *buttons = 0;
            *x = 0.0f;
            *y = 0.0f;
            return true;
        }

        if (controller_num == 0 && snapshot.focused) {
            const auto& keys = snapshot.keys;
            // Alt+Enter toggles fullscreen: Return does not count while Alt is held, nor after
            // Alt+Enter until Return is let go (Alt may come up first). The window thread takes
            // the copy after it handled the key events, so an Alt+Enter Return never shows down
            // here before return_held_back is set.
            const bool skip_return = snapshot.skip_return;
            auto key_down = [&](int which) {
                for (SDL_Scancode code : key_binds[which]) {
                    if (keys[code] && !(skip_return && code == SDL_SCANCODE_RETURN)) return true;
                }
                return false;
            };
            for (int i = 0; i < bind_button_count; i++) {
                if (key_down(i)) b |= bind_buttons[i];
            }
            if (key_down(BindStickLeft)) fx -= 1.0f;
            if (key_down(BindStickRight)) fx += 1.0f;
            if (key_down(BindStickUp)) fy += 1.0f;
            if (key_down(BindStickDown)) fy -= 1.0f;
        }

        // The game's menus (word 0x800CC4C0 is not 0, see invert_look below) keep fixed
        // gamepad buttons whatever the mapping: A, B, Start, the D-pad and either stick.
        uint32_t in_menu = 0;
        if (sp::rdram_base != nullptr) {
            in_menu = std::atomic_ref<uint32_t>(*reinterpret_cast<uint32_t*>(sp::rdram_base + sp::ram::menu_depth)).load(std::memory_order_relaxed);
        }

        if (controller != nullptr && controller_num == 0 && log_verbose.load(std::memory_order_relaxed)) {
            // log_level = verbose: player 1's gamepad, so a bug report shows what was pressed: a line
            // when a button changes, or a stick or trigger moves more than 5 % since the last line
            // (a resting stick that jitters writes nothing). Values in percent. Game thread only.
            // At most 10 lines a second (a change in between shows in the next line) and 20000 a
            // run (about 1.5 MB), so a long verbose session cannot fill the log.
            static uint32_t last_buttons = 0, seen_epoch = 0, last_line_at = 0, lines = 0;
            static int last_axes[SDL_CONTROLLER_AXIS_MAX] = {};
            const uint32_t epoch = log_verbose_epoch.load(std::memory_order_relaxed);
            bool changed = epoch != seen_epoch;   // just switched on: write the current state once
            uint32_t now_buttons = 0;
            for (int i = 0; i < SDL_CONTROLLER_BUTTON_MAX && i < 32; i++) {
                if (SDL_GameControllerGetButton(controller, (SDL_GameControllerButton)i)) now_buttons |= 1u << i;
            }
            int axes[SDL_CONTROLLER_AXIS_MAX];
            for (int i = 0; i < SDL_CONTROLLER_AXIS_MAX; i++) {
                axes[i] = SDL_GameControllerGetAxis(controller, (SDL_GameControllerAxis)i);
                changed = changed || std::abs(axes[i] - last_axes[i]) > 1638;
            }
            const uint32_t now = SDL_GetTicks();
            if ((changed || now_buttons != last_buttons) && now - last_line_at >= 100 && lines <= 20000) {
                auto pc = [](int v) { return v * 100 / 32767; };
                if (lines++ == 20000) {
                    std::snprintf(pad_line.text, sizeof pad_line.text, "[pad] 20000 lines this run: no more pad lines\n");
                }
                else {
                    std::snprintf(pad_line.text, sizeof pad_line.text, "[pad] %u ms: buttons %05X left %d,%d right %d,%d triggers %d,%d\n",
                        now, now_buttons, pc(axes[0]), pc(axes[1]), pc(axes[2]), pc(axes[3]), pc(axes[4]), pc(axes[5]));
                }
                last_line_at = now;
                seen_epoch = epoch;
                last_buttons = now_buttons;
                std::memcpy(last_axes, axes, sizeof axes);
            }
        }
        if (controller != nullptr) {
            // In use: any button or a trigger or stick past 30 % (a cheap look, once per read).
            {
                bool used = false;
                for (int i = 0; i < SDL_CONTROLLER_BUTTON_MAX && !used; i++) {
                    used = SDL_GameControllerGetButton(controller, (SDL_GameControllerButton)i) != 0;
                }
                for (int i = 0; i < SDL_CONTROLLER_AXIS_MAX && !used; i++) {
                    const int v = SDL_GameControllerGetAxis(controller, (SDL_GameControllerAxis)i);
                    used = v > 9830 || v < -9830;
                }
                if (used) {
                    pad_used_at[controller_num].store(std::max<uint32_t>(SDL_GetTicks(), 1), std::memory_order_relaxed);
                }
            }
            auto btn = [controller](SDL_GameControllerButton which) { return SDL_GameControllerGetButton(controller, which) != 0; };
            auto axis = [controller](SDL_GameControllerAxis which) { return SDL_GameControllerGetAxis(controller, which) / 32767.0f; };
            // All 14 N64 buttons follow the pad_* settings.
            const bool modern = modern_on.load(std::memory_order_relaxed);
            for (int i = 0; i < bind_button_count; i++) {
                for (const PadBind& bind : pad_binds[i]) {
                    if (pad_bind_down(controller_num, bind, in_menu != 0, modern)) {
                        // The game does nothing with L, and Modern gives it the B button. On an N64-style gamepad
                        // that action is B's, the previous kid/gadget, as on the N64 (also in sp_menu.cpp).
                        b |= modern && n64_pads[controller_num] && bind_buttons[i] == BTN_L ? BTN_B : bind_buttons[i];
                    }
                }
            }
            // The game moves with the C buttons and aims with the analog stick (Turok style).
            // Which pad stick does which: pad_stick and pad_c_stick (auto follows `sticks`:
            // twin = left stick C buttons, right stick analog; n64 = the other way round).
            float lx = axis(SDL_CONTROLLER_AXIS_LEFTX), ly = axis(SDL_CONTROLLER_AXIS_LEFTY);
            float rx = axis(SDL_CONTROLLER_AXIS_RIGHTX), ry = axis(SDL_CONTROLLER_AXIS_RIGHTY);
            if (in_menu == 0) {
                right_stick(controller_num, rx, ry);
            }
            const int c_stick = pad_c_stick[n64_pads[controller_num]], aim_stick = pad_aim_stick[n64_pads[controller_num]];
            float cx = c_stick == 1 ? lx : c_stick == 2 ? rx : 0.0f;
            float cy = c_stick == 1 ? ly : c_stick == 2 ? ry : 0.0f;
            float ax = aim_stick == 1 ? lx : aim_stick == 2 ? rx : 0.0f;
            float ay = aim_stick == 1 ? ly : aim_stick == 2 ? ry : 0.0f;
            if (in_menu != 0) {
                // Menus read the analog stick only: either stick and the D-pad move the cursor.
                ax = lx;
                ay = ly;
                if (rx * rx + ry * ry > ax * ax + ay * ay) {
                    ax = rx;
                    ay = ry;
                }
                if (btn(SDL_CONTROLLER_BUTTON_DPAD_UP)) { ay = -1.0f; b |= BTN_DU; }
                if (btn(SDL_CONTROLLER_BUTTON_DPAD_DOWN)) { ay = 1.0f; b |= BTN_DD; }
                if (btn(SDL_CONTROLLER_BUTTON_DPAD_LEFT)) { ax = -1.0f; b |= BTN_DL; }
                if (btn(SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) { ax = 1.0f; b |= BTN_DR; }
                if (btn(SDL_CONTROLLER_BUTTON_A)) b |= BTN_A;
                if (btn(SDL_CONTROLLER_BUTTON_B)) b |= BTN_B;
                if (btn(SDL_CONTROLLER_BUTTON_START)) b |= BTN_START;
            }
            else {
                if (cy < -0.5f) stick_c |= BTN_CU;
                if (cy > 0.5f) stick_c |= BTN_CD;
                if (cx < -0.5f) stick_c |= BTN_CL;
                if (cx > 0.5f) stick_c |= BTN_CR;
                b |= stick_c;
            }
            // The aim stick's dead zone (deadzone, default 15 %): a round one, so a diagonal
            // push is let through as soon as a straight one of the same length. Past it the push
            // is rescaled so it starts at the game's own dead zone and still reaches full: no jump
            // at the edge, and no second dead zone on top of ours. The game zeroes each axis below
            // 5 (of the runtime's 82 for a full straight push), so the push starts at 5 straight;
            // a diagonal comes alive about 1 % of travel later. A setting below the game's dead
            // zone (below 6.25 %: 0 and 5 in the menu) passes the push as it is, so the game's dead
            // zone still holds a resting stick still.
            const float dead = deadzone_percent.load(std::memory_order_relaxed) / 100.0f;
            const float magnitude = std::sqrt(ax * ax + ay * ay);
            float pad_x = 0.0f, pad_y = 0.0f;   // this stick's part of the N64 stick
            if (magnitude > dead && dead < game_stick_dead) {
                pad_x = ax;
                pad_y = -ay;
            }
            else if (magnitude > dead) {
                const float past = std::min((magnitude - dead) / (1.0f - dead), 1.0f);
                const float scale = (game_stick_dead + past * (1.0f - game_stick_dead)) / magnitude;
                pad_x = ax * scale;
                pad_y = -ay * scale;
            }
            fx += pad_x;
            fy += pad_y;
            // Aiming that reaches the game is use too (the unplug pause, pad_lost), also below the
            // 30 % above: an N64 axis the game does not zero. Drift that stays below it never counts.
            if (reaches_game(pad_x, pad_y)) {
                pad_used_at[controller_num].store(std::max<uint32_t>(SDL_GetTicks(), 1), std::memory_order_relaxed);
            }
        }

        // Modern controls in play: the sticks, mouse and arrow keys go to read_modern_input.
        const bool modern = in_menu == 0 && modern_play();
        if (modern) {
            fx = fy = 0.0f;
        }

        // turn_sensitivity / look_sensitivity: scale the gamepad and keyboard stick in gameplay
        // (game menus keep it as it is: it moves their cursors). Turning is the stick's left and
        // right in both layouts; looking is its up and down in TO-ROCK only (BROWN-EYE walks
        // with it), and for player 1 only, the one player whose layout is known. The runtime caps
        // the stick at full deflection and the game clamps each axis to +-80 (funcs_13.c), so above
        // 100 % the top speed comes with a smaller push and no faster; keys always push fully.
        // Only the part past the game's own dead zone (magnitude 5 of 80) is scaled, so a low
        // setting still moves. At 100 % nothing changes. Per-axis clamp: on a diagonal the
        // runtime's magnitude cap still trims the other axis a little when one is raised.
        // Before the test aids and the mouse, which has its own speed.
        auto scale_axis = [](float v, int percent) {
            if (percent == 100 || v == 0.0f) {
                return v;
            }
            constexpr float dead = game_stick_dead;
            const float magnitude = std::fabs(v);
            const float scaled = magnitude <= dead ? magnitude : dead + (magnitude - dead) * percent / 100.0f;
            return std::copysign(std::min(scaled, 1.0f), v);
        };
        if (in_menu == 0) {
            fx = scale_axis(fx, turn_percent.load(std::memory_order_relaxed));
            if (controller_num == 0 && sp::control_type(0) == 0) {
                fy = scale_axis(fy, look_percent.load(std::memory_order_relaxed));
            }
        }

        // After the settings menu: the keyboard and gamepad buttons held then stay away from the
        // game until each is let go; others pass. Before the test aids, which press their own.
        // pads_mutex (held above) guards held_back; the swallow bit was claimed above.
        {
            if (swallow) {
                held_back[controller_num] |= b;
            }
            held_back[controller_num] &= b;
            b &= (uint16_t)~held_back[controller_num];
        }

        if (controller_num == 0) {
            pad_reads++;
            apply_pad_script(b, fx, fy);
            if (modern) {
                modern_script_x.store(std::exchange(fx, 0.0f), std::memory_order_relaxed);
                modern_script_y.store(std::exchange(fy, 0.0f), std::memory_order_relaxed);
                // One wheel step is one press of next / previous weapon: 2 reads down, 2 up.
                static int wheel_reads = 0, wheel_way = 0;
                if (wheel_reads == 0) {
                    const int steps = wheel_steps.load(std::memory_order_relaxed);
                    wheel_way = steps > 0 ? 1 : steps < 0 ? -1 : 0;
                    wheel_steps.fetch_sub(wheel_way, std::memory_order_relaxed);
                    wheel_reads = wheel_way != 0 ? 4 : 0;
                }
                if (wheel_reads > 0 && wheel_reads-- > 2) {
                    b |= wheel_way > 0 ? BTN_B : BTN_A;   // up: previous, down: next
                }
            }
            else {
                wheel_steps.store(0, std::memory_order_relaxed);
            }
            apply_autoplay(b, fx, fy);
            apply_start(b, fy);
            record_pad(b, fx, fy);
            // SP_WATCH="addr,addr,...": log each change of these game words (hex addresses, 400
            // lines at most), with the game mode. Test aid for finding state variables.
            static const std::vector<uint32_t> watch = [] {
                std::vector<uint32_t> out;
                if (const char* env = std::getenv("SP_WATCH")) {
                    for (const std::string& item : split_names(env)) {
                        out.push_back((uint32_t)std::strtoul(item.c_str(), nullptr, 16));
                    }
                }
                return out;
            }();
            if (!watch.empty() && sp::rdram_base != nullptr) {
                static std::vector<uint32_t> last(watch.size(), 0xDEADBEEF);
                static int watch_lines = 0;
                for (size_t k = 0; k < watch.size(); k++) {
                    uint32_t value;
                    std::memcpy(&value, sp::rdram_base + (watch[k] & 0x00FFFFFC), 4);
                    if (value != last[k] && watch_lines++ < 400) {
                        uint32_t mode;
                        std::memcpy(&mode, sp::rdram_base + sp::ram::mode, 4);
                        fprintf(stderr, "[sp] watch %u ms: %08X = %08X (was %08X), mode %u\n", SDL_GetTicks(), watch[k], value, last[k], mode);
                    }
                    last[k] = value;
                }
            }
            // Every 10 s of gameplay, one log line with the game's rumble state (40 lines at
            // most): motor requests so far, and for controller 1 the enable words the rumble
            // routine tests, the buttons held now, and the player's health word.
            if (sp::rdram_base != nullptr) {
                static uint32_t last_line = 0;
                static int lines = 0;
                uint32_t now_ms = SDL_GetTicks();
                uint32_t mode;
                std::memcpy(&mode, sp::rdram_base + sp::ram::mode, 4);
                if (mode == 13 && now_ms - last_line >= 10000 && lines < 40) {
                    last_line = now_ms;
                    lines++;
                    uint32_t d4, d8, present;
                    std::memcpy(&present, sp::rdram_base + sp::ram::rumble_blocks, 4);
                    std::memcpy(&d4, sp::rdram_base + sp::ram::rumble_blocks + 0xD4, 4);
                    std::memcpy(&d8, sp::rdram_base + sp::ram::rumble_blocks + 0xD8, 4);
                    fprintf(stderr, "[sp] rumble state %u ms: %d motor requests, %d on; pad %s; block present %u enabled %u active %u; buttons %04X\n",
                        now_ms, rumble_calls.load(), rumble_on_calls.load(), controller != nullptr ? "open" : "none", present, d4, d8, b);
                }

                // The game has a second rumble switch, "active" (+0xD8 of each controller block,
                // set for all four by func_0022D3DC): on when a level starts or the game's
                // pause menu closes, off for menus, cutscenes and the pause. In the user's
                // sessions it stayed off through whole stretches of play (cause not found), so
                // nothing rumbled. Guard: when a block is enabled but inactive for 3 s of real
                // gameplay (mode 13, no menu open, not paused), switch it on. Each change of the
                // switch goes to the log (60 lines at most).
                uint32_t menu_depth, paused;
                std::memcpy(&menu_depth, sp::rdram_base + sp::ram::menu_depth, 4);
                std::memcpy(&paused, sp::rdram_base + sp::ram::paused, 4);
                bool playing = mode == 13 && menu_depth == 0 && paused == 0;
                static uint32_t last_active[4] = {}, inactive_since[4] = {};
                static int changes = 0;
                // Each port by itself: only a block that is present and enabled is touched.
                for (int n = 0; n < 4; n++) {
                    uint32_t block = sp::ram::rumble_blocks + n * 0x230, present, enabled, active;
                    std::memcpy(&present, sp::rdram_base + block, 4);
                    std::memcpy(&enabled, sp::rdram_base + block + 0xD4, 4);
                    std::memcpy(&active, sp::rdram_base + block + 0xD8, 4);
                    if (active != last_active[n] && changes++ < 60) {
                        fprintf(stderr, "[sp] rumble active %u on port %d at %u ms (mode %u, menu depth %u, paused %u)\n", active, n + 1, now_ms, mode, menu_depth, paused);
                    }
                    last_active[n] = active;
                    if (!playing || active != 0 || present == 0 || enabled == 0) {
                        inactive_since[n] = now_ms;
                    }
                    else if (now_ms - inactive_since[n] >= 3000) {
                        inactive_since[n] = now_ms;
                        uint32_t one = 1;
                        std::memcpy(sp::rdram_base + block + 0xD8, &one, 4);
                        last_active[n] = 1;
                        if (changes++ < 60) {
                            fprintf(stderr, "[sp] rumble switched active by the port, port %d at %u ms (it was off for 3 s of play)\n", n + 1, now_ms);
                        }
                    }
                }
            }
        }

        // invert_look: flip the aim stick's up and down, in gameplay only. The stick also
        // moves menu cursors, so menus must stay as they are. The game keeps a "menu is
        // open" word at 0x800CC4C0: 0 in gameplay, 1 in every menu and on the pause screen.
        // (invert_look_now: the setting, published by the window thread.) The game's CONTROL
        // TYPE decides what looks: TO-ROCK looks with the stick, so its up and down flip;
        // BROWN-EYE moves with the stick and looks with C up (down) and C down (up), so those
        // two swap instead (below the mouse, so mouse buttons bound to them swap as well).
        const int layout = modern ? 0 : sp::control_type(controller_num);
        const bool invert_now = invert_look_now.load(std::memory_order_relaxed) && sp::rdram_base != nullptr && in_menu == 0;
        if (invert_now && layout == 0) {
            fy = -fy;
        }
        uint16_t mouse_look_bits = 0;   // BROWN-EYE mouse look presses: they have their own invert switch

        // Mouse (port 1, while captured): motion is the N64 stick, buttons are N64 buttons
        // (mouse_left / _middle / _right). Gameplay only: in the game's menus the stick moves
        // the cursor, which a mouse would throw around. Added after invert_look, which has its
        // own mouse switch (mouse_invert_y; default: mouse up looks up).
        if (controller_num == 0) {
            // The epoch read before and after: a release or capture in between makes this read
            // straddle two sessions, so its motion is dropped and the filter starts again.
            static float last_mx = 0.0f, last_my = 0.0f;
            static float look_backlog = 0.0f;   // BROWN-EYE mouse look not yet pressed
            static uint32_t last_epoch = 0;
            const uint32_t epoch_before = mouse_epoch.load(std::memory_order_acquire);
            const bool captured = mouse_captured.load(std::memory_order_acquire);
            uint64_t motion = modern ? 0 : mouse_motion.exchange(0, std::memory_order_acq_rel);
            const uint32_t epoch_after = mouse_epoch.load(std::memory_order_acquire);
            if (epoch_before != last_epoch || epoch_after != epoch_before) {
                last_epoch = epoch_after;
                last_mx = last_my = 0.0f;
                look_backlog = 0.0f;
                if (epoch_after != epoch_before) {
                    motion = 0;
                }
            }
            const int dx = (int32_t)(motion >> 32), dy = (int32_t)(uint32_t)motion;
            if (captured && epoch_after == epoch_before && in_menu == 0) {
                // Stick deflection per read (about 59 reads per second): sensitivity 50 turns
                // 8 pixels per read (a brisk move) into 0.6. Averaged with the previous read, as
                // reads and window events are not in step; a small push gets past the game's
                // dead zone.
                const float k = mouse_speed.load(std::memory_order_relaxed) * 0.0015f;
                auto deflect = [k](int d) {
                    if (d == 0) return 0.0f;
                    float v = d * k;
                    return v > 0 ? std::min(1.0f, v + 0.08f) : std::max(-1.0f, v - 0.08f);
                };
                const float mx = deflect(dx);
                // Original stick: up looks down. Mouse up (dy < 0) looks up by default.
                const float my = deflect(dy) * (mouse_invert.load(std::memory_order_relaxed) ? -1.0f : 1.0f);
                fx = std::clamp(fx + (mx + last_mx) * 0.5f, -1.0f, 1.0f);
                const float look = (my + last_my) * 0.5f;   // > 0: look down
                if (layout == 0) {
                    fy = std::clamp(fy + look, -1.0f, 1.0f);
                    look_backlog = 0.0f;
                }
                else {
                    // BROWN-EYE: the stick walks, so mouse up and down press the look buttons
                    // (C up looks down, C down looks up). Motion adds up across reads, so a slow
                    // move still looks; each press uses up one step of it.
                    constexpr float step = 0.25f;
                    look_backlog = std::clamp(look_backlog + my, -4.0f * step, 4.0f * step);
                    if (look_backlog >= step) {
                        mouse_look_bits = BTN_CU;
                        look_backlog -= step;
                    }
                    else if (look_backlog <= -step) {
                        mouse_look_bits = BTN_CD;
                        look_backlog += step;
                    }
                }
                last_mx = mx;
                last_my = my;
                const unsigned held = mouse_buttons.load(std::memory_order_relaxed);
                for (int m = 0; m < 3; m++) {
                    if ((held & (1u << m)) && mouse_actions[m] >= 0) {
                        b |= bind_buttons[mouse_actions[m]];
                    }
                }
                for (int i = 0; i < bind_button_count; i++) {
                    if (held & key_mouse[i]) {
                        b |= bind_buttons[i];
                    }
                }
            }
            else {
                last_mx = last_my = 0.0f;
                look_backlog = 0.0f;
            }
        }
        if (invert_now && layout == 1) {
            const uint16_t up = b & BTN_CU, down = b & BTN_CD;
            b = (uint16_t)((b & ~(BTN_CU | BTN_CD)) | (up ? BTN_CD : 0) | (down ? BTN_CU : 0));
        }
        b |= mouse_look_bits;

        // SP_CHEATS=hex (test aid): unlock cheats without the Enter Cheat dial. The game keeps
        // the unlocked cheat bits in the word at 0x800CD224 (table at 0x800BD958; 1FF = master).
        // The start=E-S test aid needs the level select cheat (bit 80) unlocked and switched on.
        static const uint32_t start_bits = sp::settings().start != "off" ? 0x80u : 0u;
        static const uint32_t cheat_bits = [] {
            const char* env = std::getenv("SP_CHEATS");
            return (env != nullptr ? (uint32_t)std::strtoul(env, nullptr, 16) : 0u) | start_bits;
        }();
        if (cheat_bits != 0 && sp::rdram_base != nullptr) {
            uint32_t unlocked;
            std::memcpy(&unlocked, sp::rdram_base + sp::ram::cheats_unlocked, sizeof(unlocked));
            unlocked |= cheat_bits;
            std::memcpy(sp::rdram_base + sp::ram::cheats_unlocked, &unlocked, sizeof(unlocked));
        }
        // SP_CHEATS_ON=hex: also switch cheats on (word at 0x800CD220, same bits; 80 = level
        // select in the pause menu, 1 = invincibility). Do not set 100: it rolls the credits.
        static const uint32_t cheat_on_bits = [] {
            const char* env = std::getenv("SP_CHEATS_ON");
            return (env != nullptr ? (uint32_t)std::strtoul(env, nullptr, 16) : 0u) | start_bits;
        }();
        if (cheat_on_bits != 0 && sp::rdram_base != nullptr) {
            uint32_t active;
            std::memcpy(&active, sp::rdram_base + sp::ram::cheats_on, sizeof(active));
            active |= cheat_on_bits;
            std::memcpy(sp::rdram_base + sp::ram::cheats_on, &active, sizeof(active));
        }

        // Test aid. SP_POKE="ms:addr:size:value;..." writes game memory once at the given
        // time (ms from the first controller read; addr and value in hex, size 1, 2 or 4).
        // Example: SP_POKE="150000:800CD344:4:E;150000:800CD348:2:2" asks for game mode 14,
        // the level complete screen.
        struct Poke { uint32_t ms, addr, size, value; bool done; };
        static std::vector<Poke> pokes = [] {
            std::vector<Poke> out;
            const char* env = std::getenv("SP_POKE");
            std::string all = env != nullptr ? env : "";
            size_t pos = 0;
            while (pos < all.size()) {
                size_t end = all.find(';', pos);
                if (end == std::string::npos) {
                    end = all.size();
                }
                Poke poke{};
                if (sscanf(all.substr(pos, end - pos).c_str(), "%u:%x:%u:%x", &poke.ms, &poke.addr, &poke.size, &poke.value) == 4) {
                    out.push_back(poke);
                }
                pos = end + 1;
            }
            return out;
        }();
        if (controller_num == 0 && !pokes.empty() && sp::rdram_base != nullptr) {
            static const uint32_t poke_start = SDL_GetTicks();
            uint32_t now = SDL_GetTicks() - poke_start;
            for (Poke& poke : pokes) {
                uint32_t offset = poke.addr & 0x00FFFFFF;
                if (poke.done || poke.ms > now || offset >= 0x00800000) {
                    continue;
                }
                poke.done = true;
                if (poke.size == 4) {
                    std::memcpy(sp::rdram_base + offset, &poke.value, 4);
                }
                else if (poke.size == 2) {
                    uint16_t half = (uint16_t)poke.value;
                    std::memcpy(sp::rdram_base + (offset ^ 2), &half, 2);
                }
                else {
                    sp::rdram_base[offset ^ 3] = (uint8_t)poke.value;
                }
                fprintf(stderr, "[sp] poke at %u ms: %08X = %X (size %u)\n", now, poke.addr, poke.value, poke.size);
            }
        }

        modern_buttons[controller_num].store((uint16_t)(b & ~stick_c), std::memory_order_relaxed);
        // SP_BUTTON_DEBUG (test aid): what player 1's controls come to, when the buttons change.
        static const bool button_debug = std::getenv("SP_BUTTON_DEBUG") != nullptr;
        static uint16_t debug_last = 0;
        if (button_debug && controller_num == 0 && std::exchange(debug_last, b) != b) {
            fprintf(stderr, "[sp] N64 buttons %04X, stick %d,%d, at %u ms\n", b, (int)(fx * 100), (int)(fy * 100), SDL_GetTicks());
        }
        *buttons = b;
        *x = std::max(-1.0f, std::min(1.0f, fx));
        *y = std::max(-1.0f, std::min(1.0f, fy));
        return true;
    }

    // A stick past the round dead zone, 0 at its edge and 1 at full push.
    void past_dead_zone(float& x, float& y) {
        const float dead = std::max(deadzone_percent.load(std::memory_order_relaxed), 5) / 100.0f;
        const float magnitude = std::sqrt(x * x + y * y);
        const float scale = magnitude > dead ? std::min((magnitude - dead) / (1.0f - dead), 1.0f) / magnitude : 0.0f;
        x *= scale;
        y *= scale;
    }

    void set_rumble(int controller_num, bool rumble) {
        // The first few requests go to the log, so a run shows whether the game rumbles at all.
        static std::atomic_int logged{ 0 };
        rumble_calls.fetch_add(1);
        if (rumble) {
            rumble_on_calls.fetch_add(1);
        }
        if (rumble && logged.fetch_add(1) < 8) {
            fprintf(stderr, "[sp] rumble on, port %d\n", controller_num + 1);
        }
        // SP_TRACE_RUMBLE=1: every change between on and off with its time and the number of
        // requests since the last change, up to 2000 lines.
        static const bool trace = std::getenv("SP_TRACE_RUMBLE") != nullptr;
        if (trace && controller_num == 0) {
            static int traced = 0, run = 0;
            static bool last = false;
            run++;
            if (rumble != last && traced++ < 2000) {
                fprintf(stderr, "[sp] rumble trace %u ms %s after %d\n", SDL_GetTicks(), rumble ? "ON" : "off", run);
                last = rumble;
                run = 0;
            }
        }
        if (controller_num < 0 || controller_num >= 4) {
            return;
        }
        // The game sets rumble strength by pulse density: once per frame (func_0022D1B0) it
        // either starts or stops the motor, more "start" frames for a stronger effect. A
        // Rumble Pak motor keeps spinning between pulses; a gamepad motor given a 33 ms pulse
        // barely moves. So turn the pulses into a level: a running average of on / off that
        // rises with each pulse, falls over about 110 ms, and is at least 45 % on an "on" frame.
        // Measured (SP_TRACE_RUMBLE): requests come 60 times a second; walking gives one 17 ms
        // pulse every 400 ms, stronger effects 2 or 3 pulses close together.
        //
        // Few commands, long ones: a wireless gamepad (user report: wired rumbled, wireless did
        // not) cannot follow a new strength every 17 ms; the commands pile up and the last one,
        // "off", wins. So only "on" frames send, at most one command per 100 ms (sooner for a
        // clearly stronger effect), each lasting 220 ms. The command runs out by itself (SDL
        // ends it), which also covers level changes and pauses; stop_rumble_after_pulses sends
        // a backup stop.
        static float level[4] = {};
        static float last_strength[4] = {};
        uint32_t* const sent_at = rumble_sent_at;   // under pads_mutex (below)
        static bool failure_logged = false;
        level[controller_num] = rumble ? level[controller_num] * 0.6f + 0.4f : level[controller_num] * 0.8f;
        std::lock_guard pad_lock{ pads_mutex };
        if (!rumble || pads[controller_num] == nullptr) {
            return;
        }
        float strength = std::max(0.5f, std::min(1.0f, level[controller_num] * 1.3f));
        uint32_t now = SDL_GetTicks();
        uint32_t since = now - sent_at[controller_num];
        if (since >= 220) {
            last_strength[controller_num] = 0.0f; // the last command has run out
        }
        if (since < 100 && strength < last_strength[controller_num] + 0.2f) {
            return;
        }
        sent_at[controller_num] = now;
        rumble_stop_owed[controller_num] = true;
        last_strength[controller_num] = strength;
        Uint16 value = (Uint16)(strength * 65535.0f);
        // The Rumble Pak has one strong motor: drive both gamepad motors.
        if (SDL_GameControllerRumble(pads[controller_num], value, value, 220) != 0 && !failure_logged) {
            failure_logged = true;
            fprintf(stderr, "[sp] rumble not available on port %d: %s\n", controller_num + 1, SDL_GetError());
        }
    }

    ultramodern::input::connected_device_info_t get_connected_device_info(int controller_num) {
        std::lock_guard pad_lock{ pads_mutex };
        if (controller_num == 0 || (controller_num > 0 && controller_num < 4 && (pads[controller_num] != nullptr || controller_num < forced_ports()))) {
            return { ultramodern::input::Device::Controller, ultramodern::input::Pak::RumblePak };
        }
        return { ultramodern::input::Device::None, ultramodern::input::Pak::None };
    }

    // ------------------------------------------------------------------ rsp
    RspUcodeFunc* get_rsp_microcode(const OSTask* task) {
        switch (task->t.type) {
        case M_AUDTASK: {
            static int aud_log = std::getenv("SP_TRACE") ? 5 : 0;
            if (aud_log > 0) {
                aud_log--;
                fprintf(stderr, "[sp] audio task\n");
            }
            return sp::audio_task(task);
        }
        default:
            fprintf(stderr, "Unknown RSP task type: %" PRIu32 "\n", task->t.type);
            return nullptr;
        }
    }

    // Graphics configuration from the player settings.
    ultramodern::renderer::GraphicsConfig make_graphics_config(bool fullscreen) {
        using namespace ultramodern::renderer;
        const sp::Settings& set = sp::settings();
        GraphicsConfig config{};
        config.developer_mode = std::getenv("SP_RT64_DEV") != nullptr;
        // A fixed scale goes through Resolution::Original with its multiplier in ds_option.
        // This port never downsamples; set_application_user_config reads ds_option that way.
        config.res_option = set.resolution == "auto" ? Resolution::Auto : Resolution::Original;
        config.ds_option = set.resolution == "8x" ? 8 : set.resolution == "4x" ? 4 : set.resolution == "2x" ? 2 : 1;
        config.wm_option = fullscreen ? WindowMode::Fullscreen : WindowMode::Windowed;
        const bool wide = wide_now.load(std::memory_order_relaxed);
        config.hr_option = wide ? HUDRatioMode::Full : HUDRatioMode::Original;
#ifdef _WIN32
        config.api_option = set.api == "d3d12" ? GraphicsApi::D3D12 : set.api == "vulkan" ? GraphicsApi::Vulkan : GraphicsApi::Auto;
#else
        config.api_option = GraphicsApi::Vulkan;   // the only one; settings.cfg may come from Windows
#endif
        config.ar_option = wide ? AspectRatio::Expand : AspectRatio::Original;
        config.msaa_option = set.msaa == 8 ? Antialiasing::MSAA8X : set.msaa == 4 ? Antialiasing::MSAA4X : set.msaa == 2 ? Antialiasing::MSAA2X : Antialiasing::None;
        config.rr_option = !play_now.load(std::memory_order_relaxed) ? RefreshRate::Original : set.framerate == "display" ? RefreshRate::Display :
            (set.framerate == "60" || set.framerate == "120" || set.framerate == "240") ? RefreshRate::Manual : RefreshRate::Original;
        config.hpfb_option = HighPrecisionFramebuffer::Auto;
        config.rr_manual_value = set.framerate == "240" ? 240 : set.framerate == "120" ? 120 : 60;   // RT64 limits it to the monitor rate
        config.filter_option = set.filter == "nearest" ? 0 : set.filter == "bilinear" ? 1 : set.filter == "fsr" ? 3 : 2;
        config.fxaa_option = set.fxaa ? 1 : 0;
        return config;
    }

    void register_overlays() {
        recomp::overlays::overlay_section_table_data_t sections{
            .code_sections = section_table,
            .num_code_sections = ARRLEN(section_table),
            .total_num_sections = num_sections,
        };
        recomp::overlays::overlays_by_index_t overlays{
            .table = overlay_sections_by_index,
            .len = ARRLEN(overlay_sections_by_index),
        };
        recomp::overlays::register_overlays(sections, overlays);
    }

    // The four-letter game code in an N64 ROM's header, in any of the three byte orders.
    std::string rom_game_code(const char* rom, size_t size) {
        if (size < 0x40) {
            return {};
        }
        const size_t flip = (unsigned char)rom[0] == 0x37 ? 1 : (unsigned char)rom[0] == 0x40 ? 3 : 0; // .v64, .n64, .z64
        std::string code;
        for (size_t i = 0x3B; i < 0x3F; i++) {
            code += rom[i ^ flip];
        }
        return code;
    }

    // True for a path ending in ".zip" in any case. Compared as wide text: extension().string()
    // throws on names outside the ANSI code page.
    bool is_zip(const std::filesystem::path& path) {
        std::wstring extension = path.extension().wstring();
        for (wchar_t& c : extension) {
            if (c >= L'A' && c <= L'Z') {
                c = (wchar_t)(c - L'A' + L'a');
            }
        }
        return extension == L".zip";
    }

    // Hand the first N64 ROM inside a zip archive that `use` accepts (returns true) to `use`.
    // False, with `error` set, when the archive cannot be read or holds no such ROM.
    bool read_rom_from_zip(const std::filesystem::path& zip_path, std::string& error, const std::function<bool(const std::vector<char>&)>& use) {
        // An N64 ROM is 64 MB at most, so a far larger archive is not one: do not load it.
        std::error_code size_error;
        std::uintmax_t archive_size = std::filesystem::file_size(zip_path, size_error);
        if (size_error || archive_size > 0x8000000) {
            error = "Could not read the zip file (missing, or over 128 MB): " + path_text(zip_path.filename());
            return false;
        }
        std::ifstream in{ zip_path, std::ios::binary };
        std::vector<char> archive{ std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
        mz_zip_archive zip{};
        if (archive.empty() || !mz_zip_reader_init_mem(&zip, archive.data(), archive.size(), 0)) {
            error = "Could not read the zip file: " + path_text(zip_path.filename());
            return false;
        }
        bool found = false;
        mz_uint count = mz_zip_reader_get_num_files(&zip);
        for (mz_uint i = 0; i < count && !found; i++) {
            mz_zip_archive_file_stat stat{};
            if (!mz_zip_reader_file_stat(&zip, i, &stat) || stat.m_is_directory) {
                continue;
            }
            std::string name = stat.m_filename;
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)std::tolower(c); });
            bool rom_name = name.size() > 4 && (name.ends_with(".z64") || name.ends_with(".n64") || name.ends_with(".v64"));
            // N64 cartridges hold 4 to 64 MB; 1 MB is the lower limit, for trimmed test ROMs.
            if (!rom_name || stat.m_uncomp_size < 0x100000 || stat.m_uncomp_size > 0x4000000) {
                continue;
            }
            std::vector<char> rom((size_t)stat.m_uncomp_size);
            if (!mz_zip_reader_extract_to_mem(&zip, i, rom.data(), rom.size(), 0)) {
                continue;
            }
            found = use(rom);
        }
        mz_zip_reader_end(&zip);
        if (!found) {
            error = "The zip file holds no .z64, .n64 or .v64 ROM of this game: " + path_text(zip_path.filename());
        }
        return found;
    }

    // Write this game's ROM inside a zip archive to <data_dir>/spzip.<pid>.tmp and return that
    // path. Empty, with `error` set, when the archive cannot be read or holds no such ROM. If the
    // temporary file could not be written, `write_failed` (when given) is set: not the zip's fault.
    std::filesystem::path extract_rom_from_zip(const std::filesystem::path& zip_path, const std::filesystem::path& data_dir, std::string& error, bool* write_failed = nullptr) {
        std::filesystem::path out;
        bool write_error = false;
        read_rom_from_zip(zip_path, error, [&](const std::vector<char>& rom) {
            if (rom_game_code(rom.data(), rom.size()) != sp::rom_code) {
                return false; // another game: look at the next file in the zip
            }
            // One name per process, so two games started at once do not share the file. Shorter
            // than the kept copy's name.
            std::filesystem::path target = data_dir / ("spzip." + std::to_string(GetCurrentProcessId()) + ".tmp");
            std::ofstream file{ target, std::ios::binary | std::ios::trunc };
            file.write(rom.data(), (std::streamsize)rom.size());
            file.close();
            if (!file.fail()) {
                out = target;
                return true;
            }
            std::error_code remove_error;
            std::filesystem::remove(target, remove_error);
            write_error = true;
            return true; // this is the ROM: no use looking further
        });
        if (write_error) {
            error = "Could not write a temporary copy of the ROM in " + path_text(data_dir) + ". Is the disk full?";
            if (write_failed != nullptr) {
                *write_failed = true;
            }
        }
        return out;
    }

    // The game code of a ROM file. For a zip: this program's code if any file in it has it (the
    // ROM used then), else the other release's code if a file has that. Empty: not known.
    std::string rom_file_code(const std::filesystem::path& path) {
        std::string code;
        if (is_zip(path)) {
            std::string error; // reported later, when the ROM is loaded
            bool other_seen = false;
            read_rom_from_zip(path, error, [&](const std::vector<char>& rom) {
                const std::string found = rom_game_code(rom.data(), rom.size());
                other_seen = other_seen || found == sp::other_rom_code;
                return found == sp::rom_code; // keep looking past the other release
            });
            code = error.empty() ? std::string(sp::rom_code) : other_seen ? std::string(sp::other_rom_code) : std::string();
        }
        else {
            char header[0x40];
            std::ifstream in{ path, std::ios::binary };
            if (in.read(header, sizeof(header))) {
                code = rom_game_code(header, sizeof(header));
            }
        }
        return code;
    }

    std::filesystem::path find_rom(const std::filesystem::path& exe_dir) {
        const char* name = sp::rom_file_name;
        std::error_code ec;
        std::vector<std::filesystem::path> dirs{ std::filesystem::current_path(ec), exe_dir, exe_dir.parent_path(), exe_dir.parent_path().parent_path() };
        for (const auto& dir : dirs) {
            if (!dir.empty() && std::filesystem::exists(dir / name, ec)) {
                return dir / name;
            }
        }
        return {};
    }

    // The other release's ROM: that game has a download of its own (its own program and, in
    // RecompLauncher, its own entry). Said plainly instead of "wrong ROM".
    std::string other_release_message() {
        return std::string("That is the ROM of ") + sp::other_rom_title + ". It plays in "
            + sp::other_download + ", a separate download. This program plays " + sp::rom_title + ".";
    }

    // ---- RecompLauncher's setup step (prepare in recomplauncher.json)
    constexpr size_t rom_size = 0x1000000; // both releases are exactly 16 MB

    // The runtime's checked copy of the ROM in the data folder (GameEntry::stored_filename).
    std::filesystem::path kept_copy_path(const std::filesystem::path& data_dir) {
        return data_dir / (std::u8string(sp::game_id) + u8".z64");
    }

    // At most `limit` bytes of a file. False when it cannot be opened or a read fails. fread and
    // ferror tell a read error from the end of the file (an ifstream can report a dropped
    // network read as a short file).
    bool read_bounded(const std::filesystem::path& path, size_t limit, std::vector<uint8_t>& bytes) {
        bytes.clear();
        // Shared for reading and writing, like the runtime's own reads: another program holding
        // the file open (a hex editor) does not stop this read.
        FILE* file = open_shared(path);
        if (file == nullptr) {
            return false;
        }
        bytes.resize(limit);
        size_t got = 0;
        while (got < limit) {
            size_t n = fread(bytes.data() + got, 1, limit - got, file);
            got += n;
            if (n == 0) {
                break;
            }
        }
        bool failed = ferror(file) != 0;
        fclose(file);
        if (failed) {
            bytes.clear();
            return false;
        }
        bytes.resize(got);
        return true;
    }

    // What the kept copy is. Unreadable (open or read failed, maybe held by another program for
    // a moment) is never taken as damaged: nothing is deleted or invalidated for it.
    enum class KeptCopy { Missing, Good, Damaged, Unreadable };
    // An unreadable copy is tried again for about 2 s first: a backup or virus scan that holds
    // it usually lets go by then. Only called at start-up and in the setup step, never per frame.
    KeptCopy check_kept_copy(const std::filesystem::path& data_dir) {
        const std::filesystem::path path = kept_copy_path(data_dir);
        for (int attempt = 0; ; attempt++) {
            std::error_code ec;
            bool there = std::filesystem::exists(path, ec);
            if (!ec && !there) {
                return KeptCopy::Missing;
            }
            std::vector<uint8_t> bytes;
            if (!ec && read_bounded(path, rom_size + 1, bytes)) {
                return bytes.size() == rom_size && check_hash(bytes, sp::rom_hash) ? KeptCopy::Good : KeptCopy::Damaged;
            }
            if (attempt == 8) {
                return KeptCopy::Unreadable;
            }
            Sleep(250);
        }
    }

    // <data>/setup.done (prepare.done in recomplauncher.json) also says which game was set up:
    // Play gets no ROM from the launcher, and one data folder can hold both games' copies. v0.2.2
    // wrote no game: that is the USA one. Damaged: anything else. Unreadable: another program
    // held it for the whole 2 s it was tried.
    enum class Game { None, Usa, Brazil, Damaged, Unreadable };
#ifdef SP_REGION_BR
    constexpr Game this_game = Game::Brazil;
#else
    constexpr Game this_game = Game::Usa;
#endif
    Game marker_game(const std::filesystem::path& marker) {
        for (int attempt = 0; attempt < 9; attempt++) {
            std::error_code ec;
            if (!std::filesystem::exists(marker, ec) && !ec) {
                return Game::None;
            }
            std::vector<uint8_t> bytes;
            if (read_bounded(marker, 256, bytes)) {
                const std::string text(bytes.begin(), bytes.end());
                if (text.find("\ngame southpark.n64.br.") != std::string::npos) {
                    return Game::Brazil;
                }
                if (text.find("\ngame southpark.n64.us.") != std::string::npos || text == "South Park: Recompiled 0.2.2\n") {
                    return Game::Usa;
                }
                return Game::Damaged;
            }
            Sleep(250);
        }
        return Game::Unreadable;
    }

    // Takes a setup.done that is no longer true away, so the launcher asks for the setup again.
    // It stays as setup.last: which game it was is needed when the setup runs without a ROM.
    // False = it could not be moved.
    bool retire_setup_marker(const std::filesystem::path& data_dir) {
        std::error_code ec;
        std::filesystem::rename(data_dir / "setup.done", data_dir / "setup.last", ec);   // replaces an older one
        return !ec;
    }

    // Written to a temporary name and renamed once closed, so a run cut short never leaves an
    // empty one.
    bool write_setup_marker(const std::filesystem::path& data_dir) {
        const std::filesystem::path marker = data_dir / "setup.done";
        const std::filesystem::path temp = data_dir / ("setup.done." + std::to_string(GetCurrentProcessId()) + ".tmp");
        std::ofstream out{ temp, std::ios::binary | std::ios::trunc };
        out << "South Park: Recompiled " << version_string << "\ngame " << reinterpret_cast<const char*>(sp::game_id) << "\n";
        out.close();
        std::error_code ec;
        if (!out.fail()) {
            std::filesystem::rename(temp, marker, ec);
            if (!ec) {
                std::filesystem::remove(data_dir / "setup.last", ec); // an older choice, now wrong
                return true;
            }
        }
        std::filesystem::remove(temp, ec);
        return false;
    }

    // Checks the ROM the player picked and keeps a copy in the data folder, so Play starts from
    // that copy. The runtime's own check and write (check_all_stored_roms, select_rom) are not
    // used here: they delete a copy they could not read and write it in place. Here the picked
    // ROM is read once into memory (at most 16 MB + 1 byte), put in .z64 byte order and hashed;
    // the copy is written to a temporary file beside it, read back, and moved over the old one
    // in one step; setup.done comes last. So the kept copy is always whole, two runs at once
    // cannot mix, and a cancel at any point leaves either the old state or the finished one.
    // A wrong ROM prints "wrong-input game <reason>" and Easy Setup reopens that row. With no
    // --rom (the launcher leaves it out when the player's copy is gone: keeps_copy), the kept
    // copy must be good.
    int run_prepare(const std::filesystem::path& data_dir) {
        auto progress = [](double done, const char* text) {
            printf("progress %.2f %s\n", done, text);
            fflush(stdout);
        };
        // The launcher shows these lines to the player, who may copy them into a bug report.
        auto wrong_input = [](const std::string& reason) {
            printf("wrong-input game %s\n", sp::log_redact(reason).c_str());
            fflush(stdout);
            return exit_code_rom;
        };
        auto fail = [](const std::string& reason) {
            printf("%s\n", sp::log_redact(reason).c_str());
            fflush(stdout);
            return EXIT_FAILURE;
        };
        auto finish = [&](const char* text) {
            // This game's marker already there is kept as it is (it may be read-only or held
            // open; it is only ever there beside a good copy, see below). The other game's is replaced.
            if (marker_game(data_dir / "setup.done") == this_game) {
                progress(1.0, text);
                return EXIT_SUCCESS;
            }
            if (!write_setup_marker(data_dir)) {
                return fail("Could not write " + path_text(data_dir / "setup.done") + ". Is the disk full?");
            }
            progress(1.0, text);
            return EXIT_SUCCESS;
        };

        progress(0.0, "Starting");
        std::error_code ec;
        // Temporary files of a run that was cancelled (the launcher ends the whole process, so
        // nothing cleaned up). One older than 10 minutes is not a run still going.
        {
            std::filesystem::directory_iterator it{ data_dir, ec };
            for (; !ec && it != std::filesystem::directory_iterator{}; it.increment(ec)) {
                using std::filesystem::path;
                const path::string_type name = it->path().filename().native();
                bool ours = name.ends_with(path(".tmp").native()) &&
                    (name.starts_with(path("sprom.").native()) || name.starts_with(path("setup.done.").native()));
                std::error_code time_error;
                auto written = it->last_write_time(time_error);
                if (ours && !time_error && std::filesystem::file_time_type::clock::now() - written > std::chrono::minutes(10)) {
                    std::error_code remove_error;
                    std::filesystem::remove(it->path(), remove_error);
                }
            }
            ec.clear();
        }
        const KeptCopy kept = check_kept_copy(data_dir);
        if (kept == KeptCopy::Unreadable) {
            return fail("Could not read the ROM copy in " + path_text(data_dir) + ". Is another program using it? Try the setup again.");
        }
        // A good copy keeps its marker whatever this run does: the copy is never rewritten then
        // (a valid pick has the same bytes), so the setup stays complete even if this run fails.
        // Without a good copy the marker is wrong already, and goes before anything is written.
        // The other game's marker stays until this game's copy is ready (finish replaces it): a
        // wrong pick must not undo a finished setup of the other game.
        if (kept != KeptCopy::Good) {
            const Game marker = marker_game(data_dir / "setup.done");
            if ((marker == this_game && !retire_setup_marker(data_dir))
                || (marker == Game::Damaged && (!std::filesystem::remove(data_dir / "setup.done", ec) || ec))) {
                return fail("Could not remove " + path_text(data_dir / "setup.done") + ".");
            }
            ec.clear();
        }
        // A good copy is already kept: the game is set up, whatever file comes with this run.
        // The launcher runs the step again after every update with the ROM it was first given,
        // which may have changed or been damaged since; the kept copy is what Play uses.
        if (kept == KeptCopy::Good) {
            return finish("Already built");
        }
        if (rom_path.empty()) {
            // Not wrong-input: run without the player's copy, the launcher has no row to reopen.
            return fail("The ROM copy kept from the last setup is gone or damaged. Set up again with your South Park ROM.");
        }
        // Checked only now: with a good kept copy (above) the file given is not used at all.
        if (rom_file_code(rom_path) == sp::other_rom_code) {
            return wrong_input(other_release_message());
        }

        // A zipped ROM: unpacked into the step's own temp folder, which the launcher empties.
        std::filesystem::path unzipped;
        if (is_zip(rom_path)) {
            progress(0.2, "Unpacking the zip");
            std::filesystem::path temp = std::filesystem::temp_directory_path(ec);
            if (ec || temp.empty()) {
                temp = data_dir;
            }
            std::string zip_error;
            bool write_failed = false;
            unzipped = extract_rom_from_zip(rom_path, temp, zip_error, &write_failed);
            if (unzipped.empty()) {
                return write_failed ? fail(zip_error) : wrong_input(zip_error);
            }
        }

        // Read once; every check below is on these bytes.
        progress(0.4, "Checking your ROM");
        std::vector<uint8_t> rom;
        bool read_ok = read_bounded(unzipped.empty() ? rom_path : unzipped, rom_size + 1, rom);
        if (!unzipped.empty()) {
            std::filesystem::remove(unzipped, ec);
        }
        if (!read_ok) {
            if (!unzipped.empty()) {
                // Our own unpacked file: not the player's pick that is wrong.
                return fail("Could not read the ROM unpacked from the zip. Is another program using the temp folder? Try the setup again.");
            }
            return wrong_input("Could not open that file. Is it still there, and not in use?");
        }
        if (rom.size() != rom_size) {
            return wrong_input(rom.size() > rom_size
                ? std::string("That file is bigger than 16 MB. South Park is 16 MB (16777216 bytes): pick a full, unmodified ROM.")
                : "That file is " + std::to_string(rom.size()) + " bytes. South Park is 16 MB (16777216 bytes): pick a full, unmodified ROM.");
        }
        // Into the .z64 byte order, from .v64 (16-bit swapped) or .n64 (32-bit swapped).
        if (rom[0] == 0x37 && rom[1] == 0x80 && rom[2] == 0x40 && rom[3] == 0x12) {
            for (size_t i = 0; i < rom.size(); i += 2) {
                std::swap(rom[i], rom[i + 1]);
            }
        }
        else if (rom[0] == 0x40 && rom[1] == 0x12 && rom[2] == 0x37 && rom[3] == 0x80) {
            for (size_t i = 0; i < rom.size(); i += 4) {
                std::swap(rom[i], rom[i + 3]);
                std::swap(rom[i + 1], rom[i + 2]);
            }
        }
        else if (!(rom[0] == 0x80 && rom[1] == 0x37 && rom[2] == 0x12 && rom[3] == 0x40)) {
            return wrong_input("That file is not a Nintendo 64 ROM.");
        }
        if (!check_hash(rom, sp::rom_hash)) {
            // The header tells a damaged dump, another release and another game apart.
            if (rom_game_code(reinterpret_cast<const char*>(rom.data()), rom.size()) == sp::rom_code) {
                return wrong_input(std::string("That is ") + sp::rom_title + ", but the file is damaged or modified.");
            }
            if (std::memcmp(rom.data() + 0x20, "South Park", 10) == 0) {
                return wrong_input(std::string("That is South Park, but not the release this needs: ") + sp::rom_title + ", game code " + sp::rom_code + ".");
            }
            return wrong_input(std::string("That is not South Park. This needs ") + sp::rom_title + ", game code " + sp::rom_code + ".");
        }

        progress(0.6, "Keeping a copy");
        const std::filesystem::path copy = kept_copy_path(data_dir);
        // A name shorter than the copy's own, so a data folder near the path length limit
        // never fails here when the copy itself would fit.
        const std::filesystem::path temp_copy = data_dir / ("sprom." + std::to_string(GetCurrentProcessId()) + ".tmp");
        {
            std::ofstream out{ temp_copy, std::ios::binary | std::ios::trunc };
            const bool opened = out.is_open();
            out.write(reinterpret_cast<const char*>(rom.data()), (std::streamsize)rom.size());
            out.close();
            std::vector<uint8_t> back;
            if (out.fail() || !read_bounded(temp_copy, rom_size + 1, back) || back != rom) {
                std::filesystem::remove(temp_copy, ec);
                return fail(opened
                    ? "Could not save a copy of the ROM in " + path_text(data_dir) + ". Is the disk full?"
                    : "Could not create a file in " + path_text(data_dir) + ". Is the folder read-only, or in use?");
            }
        }
#ifdef _WIN32
        const DWORD error = MoveFileExW(temp_copy.c_str(), copy.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)
            ? 0 : GetLastError();
#else
        const int error = rename(temp_copy.c_str(), copy.c_str()) == 0 ? 0 : errno;
#endif
        if (error != 0) {
            std::filesystem::remove(temp_copy, ec);
            return fail("Could not replace " + path_text(copy) + " (system error " + std::to_string(error) + "). Is another program using it? Try the setup again.");
        }
        progress(0.8, "Checking the copy");
        if (check_kept_copy(data_dir) != KeptCopy::Good) {
            return fail("The ROM copy in " + path_text(data_dir) + " did not read back correctly. Try the setup again.");
        }
        return finish("ROM checked and copied");
    }
}

bool sp::read_modern_input(int port, ModernInput& in) {
    if (!modern_play() || std::atomic_ref<uint32_t>(*reinterpret_cast<uint32_t*>(rdram_base + ram::menu_depth)).load(std::memory_order_relaxed) != 0) {
        return false;
    }
    {
        // Our settings menu is open and the game runs on behind it (it could not be drawn in time), or
        // the menu just closed: the player stands still, as with get_input's neutral controls. The
        // style stays Modern, so the view stays too.
        std::lock_guard snapshot_lock{ key_snapshot_mutex };
        if (sp::menu::is_open() || key_snapshot.menu_open) {
            return true;
        }
    }
    constexpr float degree = 3.14159265f / 180.0f;
    const float look_up = modern_invert.load(std::memory_order_relaxed) ? -1.0f : 1.0f;
    float look_x = 0.0f, look_y = 0.0f;   // right and up
    {
        std::lock_guard pad_lock{ pads_mutex };   // also guards the bindings
        if (SDL_GameController* pad = pads[port]) {
            auto stick = [pad, port](int which, float& x, float& y) {
                if (which == 0) {
                    return;
                }
                if (which == 1) {
                    x = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX) / 32767.0f;
                    y = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY) / 32767.0f;
                }
                else {
                    right_stick(port, x, y);
                }
                y = -y;
                past_dead_zone(x, y);
            };
            stick(pad_c_stick[n64_pads[port]], in.move_x, in.move_y);
            stick(pad_aim_stick[n64_pads[port]], look_x, look_y);
        }
        if (port == 0) {
            std::lock_guard snapshot_lock{ key_snapshot_mutex };
            // As in get_input: Return does not count with Alt held or after Alt+Enter, and a key held
            // when the settings menu closed (Enter on Resume) counts only once it was let go.
            static std::array<bool, SDL_NUM_SCANCODES> held_back{};
            const bool hold = modern_look_hold.exchange(false);
            for (size_t code = 0; code < held_back.size(); code++) {
                held_back[code] = key_snapshot.keys[code] != 0 && (held_back[code] || hold);
            }
            auto look = [](int which) {
                const bool down = key_snapshot.focused && std::any_of(key_binds[which].begin(), key_binds[which].end(), [](SDL_Scancode code) {
                    return key_snapshot.keys[code] != 0 && !held_back[code] && !(key_snapshot.skip_return && code == SDL_SCANCODE_RETURN); });
                return down ? 1.0f : 0.0f;
            };
            look_x += look(BindStickRight) - look(BindStickLeft);
            look_y += look(BindStickUp) - look(BindStickDown);
        }
    }
    if (port == 0) {
        look_x += modern_script_x.load(std::memory_order_relaxed);
        look_y += modern_script_y.load(std::memory_order_relaxed);
    }
    if (in.move_x == 0.0f && in.move_y == 0.0f) {   // keys, or buttons set to walk
        const uint16_t held = modern_buttons[port].load(std::memory_order_relaxed);
        in.move_x = (float)((held & BTN_CR) != 0) - (float)((held & BTN_CL) != 0);
        in.move_y = (float)((held & BTN_CU) != 0) - (float)((held & BTN_CD) != 0);
    }
    // A small push turns slowly, a full one at 270 degrees a second (N64: 243 at most).
    auto curve = [](float v) { v = std::clamp(v, -1.0f, 1.0f); return std::copysign(std::pow(std::fabs(v), 1.7f), v); };
    in.yaw_rate = curve(look_x) * 270.0f * degree * turn_percent.load(std::memory_order_relaxed) / 100.0f;
    in.pitch_rate = curve(look_y) * look_up * 170.0f * degree * look_percent.load(std::memory_order_relaxed) / 100.0f;
    if (port == 0) {
        // Motion from before a menu, a cutscene or a new capture does not turn the view.
        static uint32_t last_read = 0, last_epoch = 0;
        const uint32_t now = SDL_GetTicks(), epoch = mouse_epoch.load(std::memory_order_acquire);
        const uint64_t motion = mouse_motion.exchange(0, std::memory_order_acq_rel);
        const bool fresh = now - std::exchange(last_read, now) < 250 && std::exchange(last_epoch, epoch) == epoch;
        if (fresh && mouse_captured.load(std::memory_order_acquire)) {
            // Speed 50: 0.06 degrees for each count of the mouse, whatever the frame rate.
            const float k = mouse_speed.load(std::memory_order_relaxed) * 0.0012f * degree;
            in.yaw_step = (float)(int32_t)(motion >> 32) * k;
            in.pitch_step = (float)(int32_t)(uint32_t)motion * k * (mouse_invert.load(std::memory_order_relaxed) ? 1.0f : -1.0f);
        }
    }
    return true;
}

int main(int argc, char** argv) {
    // "--crash-box <folder>": this run only tells the player about a crash (sp_crash.cpp).
    if (sp::crash_box_main(argc, argv)) {
        return 0;
    }
    sp::log_private_init(); // before anything logs a path
    sp::install_crash_handler();
    setvbuf(stderr, nullptr, _IONBF, 0);
    setvbuf(stdout, nullptr, _IONBF, 0);

    sp::menu::set_version(version_string);
    recomp::Version project_version{};
    recomp::Version::from_string(version_string, project_version);

    std::filesystem::path exe_dir = program_dir();

    std::vector<std::string> setting_overrides;
    std::filesystem::path data_arg;
#ifdef _WIN32
    // Paths come from the wide command line, so names outside the ANSI code page work.
    int wide_count = 0;
    wchar_t** wide_args = CommandLineToArgvW(GetCommandLineW(), &wide_count);
    auto path_arg = [&](int i) { return (wide_args != nullptr && wide_count == argc) ? std::filesystem::path(wide_args[i]) : std::filesystem::path(argv[i]); };
#else
    auto path_arg = [&](int i) { return std::filesystem::path(argv[i]); };
#endif
    // "--rom=<path>" and "--data=<path>" in one argument: the part after the first "=".
    auto path_after_equals = [&](int i) {
        using Text = std::filesystem::path::string_type;
        const Text text = path_arg(i).native();
        const size_t equals = text.find((Text::value_type)'=');
        return std::filesystem::path(equals == Text::npos ? Text() : text.substr(equals + 1));
    };
    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "--rom") == 0 && i + 1 < argc) {
            rom_path = path_arg(++i);
        }
        else if (std::strncmp(argv[i], "--rom=", 6) == 0) {
            rom_path = path_after_equals(i);
        }
        else if (std::strcmp(argv[i], "--data") == 0 && i + 1 < argc) {
            data_arg = path_arg(++i);
        }
        else if (std::strncmp(argv[i], "--data=", 7) == 0) {
            data_arg = path_after_equals(i);
        }
        else if (std::strcmp(argv[i], "--prepare") == 0) {
            prepare_mode = true;
        }
        else if (std::strcmp(argv[i], "--volume") == 0 && i + 1 < argc) {
            setting_overrides.push_back(std::string("volume=") + argv[++i]);
        }
        else if (std::strcmp(argv[i], "--set") == 0 && i + 1 < argc) {
            setting_overrides.push_back(argv[++i]);
        }
    }
    if (const char* env = std::getenv("SP_VOLUME")) {
        setting_overrides.push_back(std::string("volume=") + env);
    }
    if (const char* env = std::getenv("SP_STICKS")) {
        setting_overrides.push_back(std::string("sticks=") + env);
    }
    // Settings, saves, logs and the runtime's copy of the ROM live in one data folder:
    // --data <dir>, else RECOMPLAUNCHER_DATA (set by RecompLauncher), else userdata beside the program.
    std::filesystem::path data_dir = exe_dir / "userdata";
    const char* data_from = "userdata beside the program";
    if (!data_arg.empty()) {
        data_dir = data_arg;
        data_from = "--data";
    }
#ifdef _WIN32
    else if (const wchar_t* env = _wgetenv(L"RECOMPLAUNCHER_DATA"); env != nullptr && *env != 0) {
        data_dir = env;
        data_from = "RecompLauncher";
    }
#else
    else if (const char* env = std::getenv("RECOMPLAUNCHER_DATA"); env != nullptr && *env != 0) {
        data_dir = env;
        data_from = "RecompLauncher";
    }
#endif
    // Absolute, so every message names it with the spelling registered below: a relative --data
    // would print as given and not be hidden. From here on the log and the launcher's messages
    // write this folder as %DATA%.
    {
        std::error_code ec;
        std::filesystem::path full = std::filesystem::absolute(data_dir, ec);
        if (!ec) {
            data_dir = full;
        }
    }
    sp::log_private_data(data_dir);
    pad_log.file = data_dir / "logs" / "southpark.pad.log";   // log_level = verbose (pad_log_writer)
    {
        std::error_code ec;
        std::filesystem::create_directories(data_dir, ec);
        if (ec) {
            exit_error("Could not create the data folder: " + path_text(data_dir));
        }
    }
    // The setup step uses only the ROM it is given: none means "check the stored copy".
    if (rom_path.empty() && !prepare_mode) {
        rom_path = find_rom(exe_dir);
    }

#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    if (!prepare_mode) {
#ifdef _WIN32
        timeBeginPeriod(1);
        // Force wasapi, as Zelda64Recomp does: directsound has sample queueing trouble.
        SDL_setenv("SDL_AUDIODRIVER", "wasapi", true);
#endif
        SDL_InitSubSystem(SDL_INIT_AUDIO);
        reset_audio(48000);
    }

    // The setup step keeps the game's log as it is: its output goes to the launcher.
    // Nor this line: the launcher shows the step's last lines to the player on a failure.
    if (!prepare_mode) {
        open_log_file(data_dir);
#ifdef _WIN32
        screenshot_dir = data_dir / "screenshots";
#endif
        sp::set_crash_dump_folder(data_dir / "logs", !log_file.empty());
        fprintf(stderr, "[sp] %s %s, data folder %%DATA%% (%s)\n", sp::program_title, version_string.c_str(), data_from);
    }
    recomp::register_config_path(data_dir);

    bool gpu_stopped_before = false;   // gpu-lost.txt was there
    std::filesystem::file_time_type gpu_lost_time{};   // of that file: another copy of the game may write a new one
    // Settings: file first, then command line and environment overrides. The setup step
    // needs none (and must not write a settings file before the launcher writes its own).
    if (!prepare_mode) {
        std::string error;
        if (!sp::load_settings(data_dir, error)) {
            fprintf(stderr, "[sp] %s\n", sp::log_redact(error).c_str());
        }
        for (const std::string& assignment : setting_overrides) {
            if (!sp::apply_setting(assignment, error)) {
                exit_error(error);
            }
        }
        ask_control_style = sp::control_style_missing();
        // RecompLauncher's Big Picture mode: start fullscreen unless the command line says otherwise.
        bool fullscreen_given = std::any_of(setting_overrides.begin(), setting_overrides.end(),
            [](const std::string& s) { return s.rfind("fullscreen", 0) == 0; });
        const char* mode = std::getenv("RECOMPLAUNCHER_MODE");
        if (!fullscreen_given && mode != nullptr && std::strcmp(mode, "bigpicture") == 0) {
            sp::settings().fullscreen = sp::settings().borderless = true;
        }
        // The picture settings, for a report about the graphics card.
        {
            const sp::Settings& set = sp::settings();
            fprintf(stderr, "[gpu] api %s, resolution %s, msaa %d, fxaa %s, filter %s, aspect %s, framerate %s, fullscreen %s\n", set.api.c_str(),
                set.resolution.c_str(), set.msaa, set.fxaa ? "on" : "off", set.filter.c_str(), set.aspect.c_str(), set.framerate.c_str(), sp::setting_text(set, "fullscreen").c_str());
            // Verbose, or the card stopped in an earlier run: record its last steps (D3D12; costs some speed).
            std::error_code ec;
            gpu_stopped_before = std::filesystem::exists(data_dir / "logs" / sp::gpu_lost_file, ec);
            gpu_lost_time = std::filesystem::last_write_time(data_dir / "logs" / sp::gpu_lost_file, ec);
            if (gpu_stopped_before) {
                fprintf(stderr, "[gpu] the graphics card stopped in an earlier run\n");
            }
            sp::gpu_trace.store(gpu_stopped_before || set.log_verbose);
        }
        // GPU choice: passed to RT64's device pick (D3D12 and Vulkan, runtime patch) through the
        // process environment, read once when the device is created. "auto" leaves RT64's own pick.
        // An empty value removes a preference inherited from the parent process.
        const std::string gpu_choice = sp::settings().gpu == "auto" ? std::string() : sp::settings().gpu;
#ifdef _WIN32
        const bool passed = _putenv_s("RT64_PREFERRED_GPU", gpu_choice.c_str()) == 0;
#else
        const bool passed = setenv("RT64_PREFERRED_GPU", gpu_choice.c_str(), 1) == 0;
#endif
        if (!passed) {
            fprintf(stderr, "[sp] could not pass the gpu setting to the renderer\n");
        }
        fprintf(stderr, "[sp] gpu setting: %s\n", sp::settings().gpu.c_str());
        main_volume = sp::settings().volume / 100.0f;
        build_bindings();
        apply_mouse_settings();
        sp::menu::set_key_resolver(resolve_key_name);
    }

    recomp::GameEntry game{};
    game.rom_hash = sp::rom_hash;
    game.internal_name = "South Park";
    game.display_name = "South Park";
    game.game_id = sp::game_id;
    game.mod_game_id = "";
    game.save_type = recomp::SaveType::AllowAll;
    game.is_enabled = true;
    // Load address of the boot image. The code itself runs from the TLB view at 0x00200400.
    game.entrypoint_address = (gpr)(int32_t)0x80000400u;
    game.entrypoint = recomp_entrypoint;
    game.thread_create_callback = sp::enable_fr_mode;
    game.on_init_callback = sp::enable_fr_mode;
    recomp::register_game(game);

    register_overlays();

    if (prepare_mode) {
        // _exit: no exit-time lines after the reason (the launcher shows the last lines printed).
        // Nothing has started that needs shutting down.
        int code = run_prepare(data_dir);
        fflush(stdout);
        fflush(stderr);
        _exit(code);
    }

    // The runtime keeps a checked copy of the ROM in the config folder. Use it when it is
    // there, so a start does not re-read, re-hash and re-write 16 MB. The check deletes a bad
    // copy (only one it could read: runtime patch), which throws if Windows refuses the delete.
    try {
        recomp::check_all_stored_roms();
    }
    catch (const std::exception&) {
    }
    if (!recomp::is_rom_valid(sp::game_id)) {
        // No good copy. A copy that is there but cannot be read right now (another program holds
        // it) stops the start with code 5 and is left alone: under RecompLauncher it may be the
        // player's only copy (the launcher's Free Up Space), and asking for the ROM would be wrong.
        // Good on this second look: the hold ended in between, so the runtime checks again.
        const KeptCopy kept = check_kept_copy(data_dir);
        if (kept == KeptCopy::Good) {
            try {
                recomp::check_all_stored_roms();
            }
            catch (const std::exception&) {
            }
        }
        if (kept == KeptCopy::Unreadable || (kept == KeptCopy::Good && !recomp::is_rom_valid(sp::game_id))) {
            exit_error("Could not read the ROM copy in " + path_text(data_dir) + ". Is another program using it? Try again.", exit_code_rom_busy);
        }
    }
    if (!recomp::is_rom_valid(sp::game_id)) {
        // Gone or damaged: RecompLauncher's setup is no longer complete. Its marker goes, so the
        // launcher asks for the setup again instead of starting a game that cannot run. A repair
        // below with a good --rom puts it back.
        // A damaged copy the runtime left (it keeps an empty one, which it cannot tell from a
        // failed read) is removed here, so the launcher never sees it as a finished file.
        bool marker_removed = false;
        {
            std::error_code ec;
            if (check_kept_copy(data_dir) == KeptCopy::Damaged) {
                std::filesystem::remove(kept_copy_path(data_dir), ec);
            }
            const Game marker = marker_game(data_dir / "setup.done"); // the other game's setup is not touched
            if (marker == this_game || marker == Game::Damaged) {
                // Only this game's own marker comes back after a repair.
                marker_removed = marker == this_game && retire_setup_marker(data_dir);
                if (!marker_removed && !(marker == Game::Damaged && std::filesystem::remove(data_dir / "setup.done", ec))) {
                    fprintf(stderr, "[sp] could not remove %s: the launcher may still count the game as set up\n", sp::log_path(path_text(data_dir / "setup.done")).c_str());
                }
            }
        }
        if (rom_path.empty()) {
            exit_error(std::string("ROM not found. Put \"") + sp::rom_file_name + "\" beside the program or pass --rom <path>.", exit_code_rom);
        }
        // The other release's ROM. Checked only here, where the ROM is needed: with a good kept
        // copy the file given is not used (as in v0.2.2).
        if (rom_file_code(rom_path) == sp::other_rom_code) {
            exit_error(other_release_message(), exit_code_rom);
        }
        // A zipped ROM: take the one .z64 / .n64 / .v64 file out to a temporary file.
        std::filesystem::path unzipped;
        if (is_zip(rom_path)) {
            std::string zip_error;
            unzipped = extract_rom_from_zip(rom_path, data_dir, zip_error);
            if (unzipped.empty()) {
                exit_error(zip_error, exit_code_rom);
            }
        }
        recomp::RomValidationError rom_result = recomp::select_rom(unzipped.empty() ? rom_path : unzipped, sp::game_id);
        if (!unzipped.empty()) {
            std::error_code ec;
            std::filesystem::remove(unzipped, ec);
        }
        switch (rom_result) {
        case recomp::RomValidationError::Good:
            // select_rom reports Good without checking that its copy was written. A full disk
            // left a short copy, and the game then started with no ROM and crashed. Check the
            // copy the game will load (a bad one is deleted, so the next start tries again).
            // The check deletes a bad copy, which throws if Windows refuses the delete.
            try {
                recomp::check_all_stored_roms();
            }
            catch (const std::exception&) {
            }
            if (!recomp::is_rom_valid(sp::game_id)) {
                exit_error("Could not save a copy of the ROM in " + path_text(data_dir) + ". Is the disk full?", exit_code_rom);
            }
            // Repaired: the launcher's setup is complete again.
            if (marker_removed && check_kept_copy(data_dir) == KeptCopy::Good) {
                write_setup_marker(data_dir);
            }
            break;
        case recomp::RomValidationError::FailedToOpen:
            exit_error("Could not open the ROM file: " + path_text(rom_path.filename()), exit_code_rom);
        default:
            // A ROM found beside the program by name may be the other release.
            exit_error(rom_file_code(rom_path) == sp::other_rom_code ? other_release_message()
                : std::string("Wrong ROM. This program needs ") + sp::rom_description + ".", exit_code_rom);
        }
    }

    fullscreen_now = sp::settings().fullscreen;
    // The game has not run yet (mode 0), so the first config already follows the setting.
    wide_now.store(sp::settings().aspect == "expand", std::memory_order_relaxed);
    sp::renderer::push_graphics_config(make_graphics_config(fullscreen_now));

    recomp::Configuration cfg{};
    cfg.argc = 0;
    cfg.argv = nullptr;
    cfg.project_version = project_version;
    cfg.window_handle = {};
    cfg.rsp_callbacks = { .get_rsp_microcode = get_rsp_microcode };
    cfg.renderer_callbacks = { .create_render_context = sp::renderer::create_render_context };
    cfg.audio_callbacks = { .queue_samples = queue_samples, .get_frames_remaining = get_frames_remaining, .set_frequency = set_frequency };
    cfg.input_callbacks = { .poll_input = poll_input, .get_input = get_input, .set_rumble = set_rumble, .get_connected_device_info = get_connected_device_info };
    cfg.gfx_callbacks = { .create_gfx = create_gfx, .create_window = create_window, .update_gfx = update_gfx };
    cfg.events_callbacks = { .vi_callback = sp::audio_vi_tick, .gfx_init_callback = nullptr };
    cfg.error_handling_callbacks = { .message_box = message_box };
    cfg.threads_callbacks = { .get_game_thread_name = nullptr };

    // The settings menu's redraw waits for the game's main loop (sp_render.cpp).
    sp::renderer::watch_main_loop();
    recomp::start(cfg);

    // The game's loop has ended: the pad log writes what is queued, a settings save still running
    // finishes. One stuck on a stalled disk ends the process here, without the exit-time clean-up
    // that would wait on it.
    if (!stop_pad_log()) {
        // No log line: the disk the pad file is on (the data folder, as the log) is not answering.
        _exit(EXIT_SUCCESS);
    }
    if (!sp::menu::stop_saver()) {
        _exit(EXIT_SUCCESS);
    }
#ifdef _WIN32
    timeEndPeriod(1);
#endif
    if (gpu_stopped_before && sp::gpu_trace.load()) {
        // This run had the record on and ended normally: the next one needs no record of the graphics card's steps.
        std::error_code ec;
        if (std::filesystem::last_write_time(data_dir / "logs" / sp::gpu_lost_file, ec) == gpu_lost_time) {
            std::filesystem::remove(data_dir / "logs" / sp::gpu_lost_file, ec);
        }
    }
    return EXIT_SUCCESS;
}
