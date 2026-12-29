// In-game settings menu. See sp_menu.h.
#include "sp_menu.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <Windows.h>
#else
#include "sp_posix.h"
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb/stb_truetype.h"
// The menu's font, inside the program (SP_MENU_FONT: CMakeLists.txt).
__asm__(".pushsection .rodata\n.balign 16\n.globl sp_menu_font\n.hidden sp_menu_font\nsp_menu_font:\n.incbin \"" SP_MENU_FONT "\"\n.byte 0\n.popsection\n");
extern "C" const unsigned char sp_menu_font[] __attribute__((visibility("hidden")));
#endif

#include "sp_game.h"
#include "sp_logpriv.h"
#include "sp_menu_view.h"
#include "sp_n64pad.h"
#include "sp_settings.h"

namespace {
    std::mutex lock;                 // guards everything below and sp::settings() while the menu edits it
    std::atomic_bool open_flag{ false };
    std::atomic_bool input_closed{ false };   // quitting (close_input)
    std::atomic<uint32_t> menu_draws{ 0 };    // pictures shown with the menu on them (draw_count())
    // The quit warning (open_quit_warning): kept on the note line while a drop is armed, also when
    // the cursor moves; gone once a setting changes (the next quit warns again) or the quit ends.
    std::string quit_note;
    uint32_t opens = 0;                         // see open_count, under lock
    uint32_t drawn_for = 0;                     // opens at the last draw, under lock
    std::atomic_bool on_screen{ false };        // the last picture shown has the menu on it
    bool fps_restart = false;        // FPS counter: start a new window (menu opened, counter off)
    std::atomic<uint32_t> drawn_at{ 0 };
    std::atomic<uint32_t> drawn_into{ 0 };
    std::vector<std::string> changed_keys;

    // The rows in the order the menu shows them, by section.
    enum Row {
        RowResume, RowReset, RowQuit,
        RowWindow, RowMonitor, RowAspect, RowResolution, RowFilter, RowMsaa, RowFramerate, RowFps,
        RowVolume,
        RowStyle, RowSticks, RowLook, RowTurnSpeed, RowLookSpeed, RowDeadzone, RowRumble, RowControls,
        RowCopyLog, RowLogDetail, RowAbout, RowCount
    };
    enum Kind { Does, Value, Switch, Number };   // Does: OK does something; the others: Left and Right change a setting
    struct RowInfo { const char* label; int section; Kind kind; const char* help; };
    const RowInfo rows[RowCount] = {
        { "Resume", sp::menu::SectionGame, Does, "Go back to the game." },
        { "Reset settings", sp::menu::SectionGame, Does, "Sets every setting of this menu to its default. The keys and buttons on Remap controls stay as they are. Press twice." },
        { "Exit game", sp::menu::SectionGame, Does, "Leaves the game. Your settings are saved; what you did not save in the game is lost. Press twice." },
#ifdef _WIN32
        { "Fullscreen", sp::menu::SectionDisplay, Switch, "The picture fills the monitor. F11 and Alt+Enter change it too." },
#else
        { "Window mode", sp::menu::SectionDisplay, Value, "Fullscreen has the monitor for itself. Borderless fills it too, and stays in view when you use another window. F11 and Alt+Enter go to a window and back." },
#endif
        { "Monitor", sp::menu::SectionDisplay, Value, "The monitor the game opens on. Used from the next start." },
        { "Picture shape", sp::menu::SectionDisplay, Value, "Original 4:3 is the N64's picture. Widescreen fills the window while you play; cutscenes and some other screens stay 4:3." },
        { "Render resolution", sp::menu::SectionDisplay, Value, "How fine the 3D picture is. Match window follows the window's size. 1x is the N64's own size. More needs a faster graphics card." },
        { "Picture filter", sp::menu::SectionDisplay, Value, "How the picture is scaled to the window. Sharp keeps clean edges, FSR 1 sharpens more, Bilinear is soft, Nearest shows square pixels." },
        { "Anti-aliasing", sp::menu::SectionDisplay, Value, "Smooths jagged edges. 2x, 4x and 8x (MSAA) need a faster graphics card. FXAA needs little, is a bit softer and does not work with the FSR 1 filter." },
        { "Frame rate", sp::menu::SectionDisplay, Value, "Native 60 plays the story levels at 60 frames a second. Original 30 is the N64's rate." },
        { "FPS counter", sp::menu::SectionDisplay, Switch, "Shows the game's frames and the pictures shown each second, at the top left." },
        { "Volume", sp::menu::SectionSound, Number, "How loud the game is. 0 is silent." },
        { "Control style", sp::menu::SectionControls, Value, "Modern: look and walk as in today's shooters. N64: the game's own aiming and walking. Each style keeps its own keys and buttons." },
        { "Gamepad sticks", sp::menu::SectionControls, Value, "Twin stick: the left stick moves, the right stick aims. N64 layout: the left stick is the N64's stick." },
        { "Look up and down", sp::menu::SectionControls, Value, "What the game does when you push the stick up." },
        { "Turn speed", sp::menu::SectionControls, Number, "How fast a stick turns the view left and right. The mouse has its own speed on Remap controls." },
        { "Look speed", sp::menu::SectionControls, Number, "How fast a stick looks up and down. The mouse has its own speed on Remap controls." },
        { "Dead zone", sp::menu::SectionControls, Number, "How far you must push the aim stick before the view moves. Raise it if the view drifts by itself." },
        { "Test rumble", sp::menu::SectionControls, Does, "Shakes every connected gamepad for half a second." },
        { "Remap controls", sp::menu::SectionControls, Does, "Choose what each gamepad button, key and mouse button does. Mouse aim and mouse speed are there too." },
        { "Copy log", sp::menu::SectionHelp, Does, "Copies this run's log, to paste into a problem report. The name of your user folder is left out." },
        { "Log detail", sp::menu::SectionHelp, Value, "Verbose also logs the gamepad and the frame rate each second. Choose it only for a problem report." },
        { "About", sp::menu::SectionHelp, Does, "The version, the licences and the credits." },
    };
    int section = 0;      // the section on screen
    int cursor = 0;       // the chosen row, always in that section
    bool rail = false;    // the choice is on the section signs, not on the rows
    int armed = -1;       // Reset settings or Exit game pressed once: the next press does it
    int hover = -1;       // the section sign under the mouse
    int page = 0;         // 0 the sections, 1 Remap controls, 2 About
    bool pad_last = false;   // a gamepad was used last: the menu names its buttons
    std::atomic_bool n64_pad{ false };   // player 1's gamepad is an N64-style one (set_n64_pad)
    float mouse_x = -1, mouse_y = -1;   // the last place of the mouse, and the opening it was seen in
    uint32_t mouse_opens = 0;

    // What the mouse can point at, and the picture it belongs to: from the last drawn menu.
    std::vector<sp::menu::Hit> hits;
    int hits_page = -1, hits_part = -1;   // part: the section, or the Remap controls view

    std::string version_text = "?";   // main.cpp's version_string, for the About page
    std::vector<std::string> monitors;   // by name, from main.cpp
    std::string main_note;   // the note line, until the cursor moves
    // A save the menu could not make yet (changed_keys kept): retried by retry_settings_save.
    bool save_pending = false;
    bool save_busy = false;          // the last try found the lock held: retried in the background
    std::string save_note;          // the failure, for the footer when the menu next opens
    uint32_t setting_changes = 0;   // every menu change (note_change), for the quit warning
    uint32_t save_failing_since = 0, save_tried_at = 0;
    std::string save_error_shown;   // the last failure put on screen: each one is shown once
    std::string save_error_logged;  // the last failure written to the log
    bool save_in_flight = false;    // a save handed to the saver thread, result not taken yet
    bool save_in_flight_background = false;
    std::vector<std::string> save_in_flight_keys;   // what the running save writes
    sp::Settings save_in_flight_values;
    bool save_again = false;        // the menu closed again while a save ran: one more after it
    bool asking = false;            // ask_control_style's question is open
    const char* const style_question = "New: choose Modern or N64 controls";
    bool saving_answer = false;     // its answer is not saved yet: a failure to save only that is logged, no more

    // Settings saves run on a thread of their own (saver_main): a stalled disk never stops the
    // window thread. The window thread hands over the keys and a copy of the settings (post_save)
    // and takes the result in take_save_result. Never freed: at exit the thread may still be
    // inside a save (sp::menu::stop_saver).
    struct Saver {
        std::mutex mutex;
        std::condition_variable wake;   // a job, or stop
        std::condition_variable done;   // a result
        std::thread thread;
        bool started = false, stop = false, has_job = false, running = false, has_result = false;
        std::vector<std::string> keys;
        sp::Settings values;
        bool wait_for_lock = false;
        bool ok = false, busy = false;
        std::string error;
    };
    Saver& saver = *new Saver;

    void saver_main() {
        std::unique_lock guard{ saver.mutex };
        for (;;) {
            saver.wake.wait(guard, [] { return saver.has_job || saver.stop; });
            if (!saver.has_job) {
                return;
            }
            std::vector<std::string> keys = std::move(saver.keys);
            sp::Settings values = std::move(saver.values);
            const bool wait_for_lock = saver.wait_for_lock;
            saver.has_job = false;
            saver.running = true;
            guard.unlock();
            std::string error;
            bool busy = false;
            bool ok = false;
            // Test aid: SP_SAVE_STALL_MS=n holds each save n ms first, as a stalled disk would.
            static const char* const stall = std::getenv("SP_SAVE_STALL_MS");
            if (stall != nullptr) {
                Sleep((DWORD)std::atoi(stall));
            }
            try {
                ok = sp::save_settings(keys, error, wait_for_lock, &busy, &values);
            }
            catch (const std::exception& e) {
                error = std::string("Settings not saved: ") + e.what();
            }
            guard.lock();
            saver.running = false;
            saver.has_result = true;
            saver.ok = ok;
            saver.busy = busy;
            saver.error = std::move(error);
            saver.done.notify_all();
        }
    }

    std::string lower_text(std::string text) {
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        return text;
    }

    int first_row(int of) {
        int row = 0;
        while (rows[row].section != of) row++;
        return row;
    }
    int row_count(int of) {
        return (int)std::count_if(std::begin(rows), std::end(rows), [of](const RowInfo& row) { return row.section == of; });
    }

    // Monitor's values: primary, auto, then each monitor by name.
    std::vector<std::string> monitor_values() {
        std::vector<std::string> out = { "primary", "auto" };
        out.insert(out.end(), monitors.begin(), monitors.end());
        return out;
    }
    int monitor_at() {   // -1: not one of them (a hand-written part of a name)
        const std::vector<std::string> values = monitor_values();
        for (int i = 0; i < (int)values.size(); i++) {
            if (lower_text(values[i]) == lower_text(sp::settings().monitor)) return i;
        }
        return -1;
    }

    std::string value_text(int row) {
        const sp::Settings& set = sp::settings();
        switch (row) {
        case RowReset:
        case RowQuit: return armed == row ? "Press again" : "";
        case RowDeadzone: return std::to_string(set.deadzone) + " %";
        case RowLogDetail: return set.log_verbose ? "Verbose" : "Normal";
        case RowMonitor: {
            // settings.cfg values come back in lower case: show the monitor's own spelling.
            const int at = monitor_at();
            return at == 0 ? "Primary" : at == 1 ? "Auto (3440x1440)" : at > 1 ? monitors[at - 2] : set.monitor;
        }
        case RowVolume: return std::to_string(set.volume);
#ifdef _WIN32
        case RowWindow: return set.fullscreen ? "On" : "Off";
#else
        case RowWindow: return !set.fullscreen ? "Windowed" : set.borderless ? "Borderless" : "Fullscreen";
#endif
        case RowAspect: return set.aspect == "expand" ? "Widescreen" : "Original 4:3";
        case RowResolution: return set.resolution == "auto" ? "Match window" : set.resolution;
        case RowFilter: return set.filter == "nearest" ? "Nearest" : set.filter == "bilinear" ? "Bilinear" : set.filter == "fsr" ? "FSR 1" : "Sharp";
        case RowMsaa: {
            const std::string msaa = set.msaa == 0 ? "Off" : std::to_string(set.msaa) + "x";
            if (!set.fxaa) return msaa;
            // The FSR 1 filter has no FXAA version (see rt64_vi_renderer.cpp): say so instead of "+ FXAA".
            if (set.filter == "fsr") return msaa + " (FSR: no FXAA)";
            return set.msaa == 0 ? std::string("FXAA") : msaa + " + FXAA";
        }
        case RowFramerate: return set.framerate == "native" ? "Native 60" : set.framerate == "display" ? "Match display" : set.framerate == "60" ? "60" : set.framerate == "120" ? "120" : set.framerate == "240" ? "240" : "Original 30";
        case RowSticks:
            if (set.pad_stick != "auto" || set.pad_c_stick != "auto") return "Custom";
            return sp::resolved_pad_stick(set, n64_pad.load()) == "left" ? "N64 layout" : "Twin stick";
        case RowStyle: return set.control_style == "modern" ? "Modern" : "N64";
        case RowLook:
            if (set.control_style == "modern") return set.modern_invert_look ? "Up looks down" : "Up looks up";
            return set.invert_look ? "Up looks up" : "Original";
        case RowTurnSpeed: return std::to_string(set.turn_sensitivity) + " %";
        case RowLookSpeed: return std::to_string(set.look_sensitivity) + " %";
        case RowFps: return set.fps_counter ? "On" : "Off";
        default: return {};
        }
    }

    // The value's place among a Value or Switch row's choices, and how many there are. Place -1: a
    // value only settings.cfg has.
    std::pair<int, int> choice(int row) {
        const sp::Settings& set = sp::settings();
        auto among = [](const std::string& value, std::initializer_list<const char*> order) {
            const auto at = std::find(order.begin(), order.end(), value);
            return std::pair<int, int>(at == order.end() ? -1 : (int)(at - order.begin()), (int)order.size());
        };
        switch (row) {
#ifdef _WIN32
        case RowWindow: return { set.fullscreen, 2 };
#else
        case RowWindow: return { !set.fullscreen ? 1 : set.borderless ? 2 : 0, 3 };
#endif
        case RowFps: return { set.fps_counter, 2 };
        case RowMonitor: return { monitor_at(), (int)monitors.size() + 2 };
        case RowAspect: return among(set.aspect, { "original", "expand" });
        case RowResolution: return among(set.resolution, { "auto", "1x", "2x", "4x", "8x" });
        case RowFilter: return among(set.filter, { "sharp", "fsr", "bilinear", "nearest" });
        case RowMsaa: {
            const int samples = set.msaa == 2 ? 1 : set.msaa == 4 ? 2 : set.msaa == 8 ? 3 : 0;
            return set.filter == "fsr" ? std::pair<int, int>(samples, 4) : std::pair<int, int>(samples * 2 + set.fxaa, 8);
        }
        case RowFramerate: return among(set.framerate, { "native", "original" });
        case RowStyle: return among(set.control_style, { "modern", "n64" });
        case RowSticks: return set.pad_stick != "auto" || set.pad_c_stick != "auto" ? std::pair<int, int>(-1, 2) : std::pair<int, int>(sp::resolved_pad_stick(set, n64_pad.load()) == "left", 2);
        case RowLook: return { set.control_style == "modern" ? set.modern_invert_look : set.invert_look, 2 };
        case RowLogDetail: return { set.log_verbose, 2 };
        default: return { -1, 0 };
        }
    }

    void note_change(const char* key) {
        setting_changes++;
        quit_note.clear();
        if (std::find(changed_keys.begin(), changed_keys.end(), key) == changed_keys.end()) {
            changed_keys.push_back(key);
        }
    }

    // Step a setting by one value. Returns true when it changed.
    bool step(int row, int dir) {
        sp::Settings& set = sp::settings();
        switch (row) {
        case RowVolume: {
            int next = std::clamp(set.volume + dir * 5, 0, 100);
            if (next == set.volume) {
                return false;
            }
            set.volume = next;
            note_change("volume");
            return true;
        }
        case RowWindow:
#ifdef _WIN32
            set.fullscreen = !set.fullscreen;
#else
        {
            const int next = (choice(row).first + dir + 3) % 3;
            set.fullscreen = next != 1;
            if (next != 1) set.borderless = next == 2;   // F11 comes back to the last one
        }
#endif
            note_change("fullscreen");
            return true;
        case RowAspect:
            set.aspect = set.aspect == "expand" ? "original" : "expand";
            note_change("aspect");
            return true;
        case RowResolution: {
            const char* const order[5] = { "auto", "1x", "2x", "4x", "8x" };
            int at = 0;
            for (int i = 0; i < 5; i++) {
                if (set.resolution == order[i]) {
                    at = i;
                }
            }
            set.resolution = order[(at + dir + 5) % 5];
            note_change("resolution");
            return true;
        }
        case RowFilter: {
            const char* const order[4] = { "sharp", "fsr", "bilinear", "nearest" };
            int at = set.filter == "fsr" ? 1 : set.filter == "bilinear" ? 2 : set.filter == "nearest" ? 3 : 0;
            set.filter = order[(at + dir + 4) % 4];
            note_change("filter");
            return true;
        }
        case RowMsaa: {
            // MSAA samples, each without and with FXAA. With filter fsr, FXAA does not run, so a
            // press steps the samples only and the FXAA choice is kept for the other filters.
            const int order[4] = { 0, 2, 4, 8 };
            const bool fxaa_steps = set.filter != "fsr";
            int at = (set.msaa == 2 ? 1 : set.msaa == 4 ? 2 : set.msaa == 8 ? 3 : 0) * 2 + (set.fxaa ? 1 : 0);
            at = (at + (fxaa_steps ? dir : dir * 2) + 8) % 8;
            if (set.msaa != order[at / 2]) {
                set.msaa = order[at / 2];
                note_change("msaa");
            }
            if (set.fxaa != (at % 2 == 1)) {
                set.fxaa = at % 2 == 1;
                note_change("fxaa");
            }
            return true;
        }
        case RowFramerate:
            // 60, 120, 240 and display work from settings.cfg only: the game still reacts 30 times a second there.
            set.framerate = set.framerate == "native" ? "original" : "native";
            note_change("framerate");
            return true;
        case RowStyle:
            set.control_style = set.control_style == "modern" ? "n64" : "modern";
            saving_answer = false;   // a change like any other, unless the question is still open (close_menu)
            note_change("control_style");
            return true;
        case RowSticks:
            if (n64_pad.load() && set.control_style != "modern" && set.pad_stick == "auto" && set.pad_c_stick == "auto") {
                return false;   // an N64-style gamepad has the one layout there
            }
            set.sticks = set.sticks == "n64" ? "twin" : "n64";
            note_change("sticks");
            // The stick roles of the CONTROLS page follow this row again.
            if (set.pad_stick != "auto" || set.pad_c_stick != "auto") {
                set.pad_stick = "auto";
                set.pad_c_stick = "auto";
                note_change("pad_stick");
                note_change("pad_c_stick");
            }
            return true;
        case RowLook:
            if (set.control_style == "modern") {
                set.modern_invert_look = !set.modern_invert_look;
                note_change("modern_invert_look");
                return true;
            }
            set.invert_look = !set.invert_look;
            note_change("invert_look");
            return true;
        case RowTurnSpeed:
        case RowLookSpeed: {
            int& value = row == RowTurnSpeed ? set.turn_sensitivity : set.look_sensitivity;
            // The next multiple of 10 that way (a hand-edited 105 goes to 100 or 110).
            const int next = std::clamp(dir > 0 ? (value / 10 + 1) * 10 : ((value + 9) / 10 - 1) * 10, 10, 200);
            if (next == value) {
                return false;
            }
            value = next;
            note_change(row == RowTurnSpeed ? "turn_sensitivity" : "look_sensitivity");
            return true;
        }
        case RowFps:
            set.fps_counter = !set.fps_counter;
            note_change("fps_counter");
            return true;
        case RowLogDetail:
            set.log_verbose = !set.log_verbose;
            note_change("log_level");
            return true;
        case RowDeadzone: {
            const int next = std::clamp(set.deadzone + dir * 5, 0, 50);
            if (next == set.deadzone) {
                return false;
            }
            set.deadzone = next;
            note_change("deadzone");
            return true;
        }
        case RowMonitor: {
            // Saved with the other settings when the menu closes; the window moves at the next start.
            const std::vector<std::string> order = monitor_values();
            set.monitor = order[(std::max(monitor_at(), 0) + dir + (int)order.size()) % (int)order.size()];
            note_change("monitor");
            return true;
        }
        default:
            return false;
        }
    }

    // A row's setting back to what a new settings.cfg has. Returns true when it changed.
    // `with_layout` false (Reset settings): the stick roles of the CONTROLS page stay.
    bool to_default(int row, bool with_layout = true) {
        sp::Settings& set = sp::settings();
        const sp::Settings fresh;
        bool changed = false;
        auto put = [&changed](auto& value, const auto& wanted, const char* key) {
            if (value != wanted) {
                value = wanted;
                note_change(key);
                changed = true;
            }
        };
        switch (row) {
        case RowWindow: put(set.fullscreen, fresh.fullscreen, "fullscreen"); set.borderless = fresh.borderless; break;
        case RowMonitor: put(set.monitor, fresh.monitor, "monitor"); break;
        case RowAspect: put(set.aspect, fresh.aspect, "aspect"); break;
        case RowResolution: put(set.resolution, fresh.resolution, "resolution"); break;
        case RowFilter: put(set.filter, fresh.filter, "filter"); break;
        case RowMsaa:
            put(set.msaa, fresh.msaa, "msaa");
            put(set.fxaa, fresh.fxaa, "fxaa");
            break;
        case RowFramerate: put(set.framerate, std::string("native"), "framerate"); break;   // as load_settings writes a new file
        case RowFps: put(set.fps_counter, fresh.fps_counter, "fps_counter"); break;
        case RowVolume: put(set.volume, fresh.volume, "volume"); break;
        case RowStyle:
            put(set.control_style, std::string("modern"), "control_style");   // the same
            if (changed) saving_answer = false;
            break;
        case RowSticks:
            put(set.sticks, fresh.sticks, "sticks");
            if (with_layout) {
                put(set.pad_stick, fresh.pad_stick, "pad_stick");
                put(set.pad_c_stick, fresh.pad_c_stick, "pad_c_stick");
            }
            break;
        case RowLook:
            put(set.modern_invert_look, fresh.modern_invert_look, "modern_invert_look");
            put(set.invert_look, fresh.invert_look, "invert_look");
            break;
        case RowTurnSpeed: put(set.turn_sensitivity, fresh.turn_sensitivity, "turn_sensitivity"); break;
        case RowLookSpeed: put(set.look_sensitivity, fresh.look_sensitivity, "look_sensitivity"); break;
        case RowDeadzone: put(set.deadzone, fresh.deadzone, "deadzone"); break;
        case RowControls:   // its page: Reset settings only, and not the keys and buttons
            if (!with_layout) {
                put(set.mouse, fresh.mouse, "mouse");
                put(set.mouse_sensitivity, fresh.mouse_sensitivity, "mouse_sensitivity");
                put(set.mouse_invert_y, fresh.mouse_invert_y, "mouse_invert_y");
            }
            break;
        case RowLogDetail: put(set.log_verbose, fresh.log_verbose, "log_level"); break;
        default: break;
        }
        return changed;
    }

    // ------------------------------------------------------------------ CONTROLS page
    // Two views. Gamepad: a picture of a gamepad with each control's N64 action beside it on a
    // leader line; Left / Right change the action, OK and then another button swaps the two.
    // Keyboard and mouse: the key_* actions and the mouse settings; OK and then a key sets it.
    // Items of either view: 0 = the view switch, then the controls, then Reset and Back.
    int view = 0;            // 0 gamepad, 1 keyboard and mouse
    int ccursor = 0;
    int capture = 0;         // 0 no, 1 waits for a gamepad button, 2 waits for a key
    std::string notice;      // shown on the help line until the cursor moves
    int (*key_resolver)(const char*) = nullptr;

    // What each N64 button (index into sp::action_names) does in the game, from the manual's
    // control diagrams (pages 9 and 10), for player 1's CONTROL TYPE (sp::control_type):
    // A next kid/gadget, B previous, Z fire, R jump, L unused, D-pad primary/secondary fire and
    // the sniper chicken's zoom. TO-ROCK: C up/down move, C left/right sidestep, stick looks and
    // turns. BROWN-EYE: C up/down look down/up, C left/right sidestep, stick moves and turns.
    // invert_look swaps the look directions the way get_input (main.cpp) does.
    std::string action_label(int action) {
        // Modern controls walk and look the same way in both of the game's layouts.
        const bool modern = sp::settings().control_style == "modern";
        const int layout = modern ? 0 : sp::control_type(0);
        const bool invert = modern ? !sp::settings().modern_invert_look : sp::settings().invert_look;   // up looks up
        switch (action) {
        case 0: return "Next kid/gadget";
        case 1: return "Previous kid/gadget";
        case 2: return "Fire";
        case 3: return "Pause";
        case 4: return "Not used (L)";
        case 5: return "Jump";
        case 6: return layout == 0 ? "Move forward" : invert ? "Look up" : "Look down";
        case 7: return layout == 0 ? "Move back" : invert ? "Look down" : "Look up";
        case 8: return "Sidestep left";
        case 9: return "Sidestep right";
        case 10: return "Fire mode / zoom (up)";
        case 11: return "Fire mode / zoom (down)";
        case 12: return "Fire mode / zoom (left)";
        case 13: return "Fire mode / zoom (right)";
        // The N64 stick: original TO-ROCK looks down when pushed up.
        case 14: return layout == 0 ? (invert ? "Look up" : "Look down") : "Move forward";
        case 15: return layout == 0 ? (invert ? "Look down" : "Look up") : "Move back";
        case 16: return "Turn left";
        case 17: return "Turn right";
        default: return "Nothing";
        }
    }

    // The game's CONTROL TYPE by its Options name.
    const char* layout_name() {
        if (sp::settings().control_style == "modern") return "Modern";
        return sp::control_type(0) == 0 ? "TO-ROCK" : "BROWN-EYE";
    }

    using sp::menu::PadItem;
    using sp::menu::pad_items;
    using sp::menu::pad_item_count;
    // Item i of the gamepad picture, its source as the pad_* lists name it.
    PadItem pad_item(int i) {
        if (!n64_pad.load()) return pad_items[i];
        PadItem item = sp::menu::n64_pad_items[i];
        item.source = sp::n64_pad_name(item.source, sp::settings().control_style == "modern");
        return item;
    }
    // Which way a C button of an N64-style gamepad pushes the right stick: 0 up, 1 down, 2 left, 3 right; else -1.
    int c_direction(const std::string& source) {
        for (int i = 0; i < 4; i++) {
            if (source == sp::action_names[6 + i]) return i;
        }
        return -1;
    }
    // Selectable gamepad items (the fixed Back is skipped), in cursor order.
    std::vector<int> pad_selectable() {
        std::vector<int> out;
        for (int i = 0; i < pad_item_count; i++) {
            if (pad_item(i).source[0] != 0) {
                out.push_back(i);
            }
        }
        return out;
    }
    // Keyboard and mouse rows: the 18 key_* actions, then these.
    enum MouseRow { MouseAim, MouseSpeed, MouseUp, MouseLeft, MouseMiddle, MouseRight, MouseRowCount };
    const char* const mouse_labels[MouseRowCount] = { "Mouse aim", "Mouse speed", "Mouse up", "Left click", "Middle click", "Right click" };
    // The settings key of mouse button 0 left, 1 middle, 2 right, in the control style in use.
    std::string mouse_key(int button) {
        const char* const names[3] = { "mouse_left", "mouse_middle", "mouse_right" };
        return sp::control_key(sp::settings(), names[button]);
    }
    constexpr int kb_rows = 18 + MouseRowCount;

    int controls_count() {
        return 1 + (view == 0 ? (int)pad_selectable().size() : kb_rows) + 2;
    }

    std::vector<std::string> split_list(const std::string& text) {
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

    std::string join_list(const std::vector<std::string>& names) {
        std::string out;
        for (const std::string& name : names) {
            out += (out.empty() ? "" : ", ") + name;
        }
        return out;
    }

    std::string pad_key(int action) {
        return sp::control_key(sp::settings(), std::string("pad_") + sp::action_names[action]);
    }

    // The N64 actions a gamepad control does now (indexes into action_names).
    std::vector<int> actions_of(const std::string& source) {
        std::vector<int> out;
        auto& table = sp::settings().bindings;
        for (int i = 0; i < 14; i++) {
            for (const std::string& name : split_list(table[pad_key(i)])) {
                if (name == source) {
                    out.push_back(i);
                    break;
                }
            }
        }
        return out;
    }

    // Replace `from` by `to` in every pad_* list (to empty: remove it).
    void replace_source(const std::string& from, const std::string& to) {
        auto& table = sp::settings().bindings;
        for (int i = 0; i < 14; i++) {
            std::vector<std::string> names = split_list(table[pad_key(i)]);
            bool hit = false;
            std::vector<std::string> kept;
            for (const std::string& name : names) {
                if (name == from) {
                    hit = true;
                    if (!to.empty()) kept.push_back(to);
                }
                else {
                    kept.push_back(name);
                }
            }
            if (hit) {
                table[pad_key(i)] = join_list(kept);
                note_change(pad_key(i).c_str());
            }
        }
    }

    std::string role_of(const char* stick) {
        const sp::Settings& set = sp::settings();
        if (sp::resolved_pad_stick(set, n64_pad.load()) == stick) return "aim";
        if (sp::resolved_pad_c_stick(set, n64_pad.load()) == stick) return "c";
        return "none";
    }

    std::string pad_value_text(const PadItem& item) {
        if (item.source[0] == 0) {
            return "Settings menu";
        }
        if (item.source[0] == '@') {
            // The N64 stick and the C buttons do different things in the two layouts.
            std::string role = role_of(item.source + 1);
            const bool to_rock = sp::settings().control_style == "modern" || sp::control_type(0) == 0;
            if (role == "aim") return to_rock ? "Look, turn" : "Move, turn";
            if (role == "c") return to_rock ? "Move, sidestep" : "Look, sidestep";
            return "Nothing";
        }
        std::string out;
        const std::vector<int> actions = actions_of(item.source);
        if (const int way = c_direction(item.source); way >= 0 && actions.empty()) {
            const std::string role = role_of("right");   // no action of its own: it is that part of the stick
            return role == "none" ? "Nothing" : action_label((role == "aim" ? 14 : 6) + way);
        }
        for (int action : actions) {
            // The D-pad's actions do not fit beside "D-pad right" in full: the keyboard view
            // has the long form (fire mode / zoom, with the direction).
            // L is B's action on an N64-style gamepad in the Modern style (get_input in main.cpp).
            std::string label = action_label(action == 4 && n64_pad.load() && sp::settings().control_style == "modern" ? 1 : action);
            if (action >= 10 && action <= 13) label = "Fire mode";
            out += (out.empty() ? "" : " + ") + label;
        }
        return out.empty() ? "Nothing" : out;
    }

    // Left / Right on a gamepad control: the next action (Nothing, A .. D-pad right).
    void cycle_pad(const PadItem& item, int dir) {
        sp::Settings& set = sp::settings();
        if (item.source[0] == '@') {
            const char* const roles[3] = { "aim", "c", "none" };
            const std::string self = item.source + 1, other = self == "left" ? "right" : "left";
            std::string mine = role_of(self.c_str()), theirs = role_of(other.c_str());
            int at = mine == "aim" ? 0 : mine == "c" ? 1 : 2;
            std::string next = roles[(at + dir + 3) % 3];
            if (next != "none" && theirs == next) {
                theirs = mine; // the other stick takes this one's old role
            }
            mine = next;
            auto stick_with = [&](const char* role) {
                return mine == role ? self : theirs == role ? other : std::string("none");
            };
            set.pad_stick = stick_with("aim");
            set.pad_c_stick = stick_with("c");
            note_change("pad_stick");
            note_change("pad_c_stick");
            return;
        }
        std::vector<int> now = actions_of(item.source);
        int at = now.empty() ? -1 : now[0];
        int next = ((at + 1) + dir + 15) % 15 - 1;   // -1 (nothing) .. 13
        replace_source(item.source, "");
        if (next >= 0) {
            std::vector<std::string> names = split_list(set.bindings[pad_key(next)]);
            names.push_back(item.source);
            set.bindings[pad_key(next)] = join_list(names);
            note_change(pad_key(next).c_str());
        }
    }

    // The action whose key list names mouse button `button` (RecompLauncher's Keyboard row takes a
    // click): it then does that, not what its own row says. -1: none. `remove`: take it out of every list.
    int action_of_click(int button, bool remove = false) {
        const char* const names[3] = { "mouse left", "mouse middle", "mouse right" };
        auto& table = sp::settings().bindings;
        int action = -1;
        for (int i = 0; i < 14; i++) {
            const std::string key = sp::control_key(sp::settings(), std::string("key_") + sp::action_names[i]);
            std::vector<std::string> kept = split_list(table[key]);
            const auto end = std::remove(kept.begin(), kept.end(), names[button]);
            if (end == kept.end()) {
                continue;
            }
            action = i;
            if (remove) {
                kept.erase(end, kept.end());
                table[key] = join_list(kept);
                note_change(key.c_str());
            }
        }
        return action;
    }

    std::string pretty_keys(const std::string& list) {
        std::vector<std::string> names = split_list(list);
        for (std::string& name : names) {
            bool start = true;
            for (char& c : name) {
                if (start && c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
                start = c == ' ';
            }
        }
        std::string out = join_list(names);
        return out.empty() ? "Nothing" : out;
    }

    std::string action_name_text(const std::string& action) {
        for (int i = 0; i < 14; i++) {
            if (action == sp::action_names[i]) return action_label(i);
        }
        return "Nothing";
    }

    std::string kb_value_text(int row) {
        const sp::Settings& set = sp::settings();
        if (row < 18) {
            auto it = set.bindings.find(sp::control_key(set, std::string("key_") + sp::action_names[row]));
            return pretty_keys(it != set.bindings.end() ? it->second : std::string());
        }
        switch (row - 18) {
        case MouseAim: return set.mouse ? "On (click to capture)" : "Off";
        case MouseSpeed: return std::to_string(set.mouse_sensitivity);
        case MouseUp: return set.mouse_invert_y ? "Looks down" : "Looks up";
        default: {
            if (const int action = action_of_click(row - 18 - MouseLeft); action >= 0) {
                return action_label(action);
            }
            auto it = set.bindings.find(mouse_key(row - 18 - MouseLeft));
            return action_name_text(it != set.bindings.end() ? it->second : std::string());
        }
        }
    }

    void step_mouse(int row, int dir) {
        sp::Settings& set = sp::settings();
        switch (row) {
        case MouseAim:
            set.mouse = !set.mouse;
            note_change("mouse");
            break;
        case MouseSpeed:
            set.mouse_sensitivity = std::clamp((set.mouse_sensitivity / 5) * 5 + dir * 5, 1, 100);
            note_change("mouse_sensitivity");
            break;
        case MouseUp:
            set.mouse_invert_y = !set.mouse_invert_y;
            note_change("mouse_invert_y");
            break;
        default: {
            std::string& value = set.bindings[mouse_key(row - MouseLeft)];
            int at = action_of_click(row - MouseLeft, true);
            for (int i = 0; i < 14 && at < 0; i++) {
                if (value == sp::action_names[i]) at = i;
            }
            int next = ((at + 1) + dir + 15) % 15 - 1;
            value = next < 0 ? "none" : sp::action_names[next];
            note_change(mouse_key(row - MouseLeft).c_str());
            break;
        }
        }
    }

    void reset_view() {
        sp::Settings& set = sp::settings();
        sp::reset_bindings(set, view == 0, note_change);
        if (view == 0) {
            set.pad_stick = "auto";
            set.pad_c_stick = "auto";
            note_change("pad_stick");
            note_change("pad_c_stick");
        }
        else {
            set.mouse = true;
            set.mouse_sensitivity = 50;
            set.mouse_invert_y = false;
            note_change("mouse");
            note_change("mouse_sensitivity");
            note_change("mouse_invert_y");
        }
        notice = view == 0 ? "Gamepad controls set to the defaults" : "Keyboard and mouse set to the defaults";
    }

    // The item under the cursor: -1 view switch, 0.. a control (pad: index into pad_items;
    // keyboard: row), 1000 Reset, 1001 Back.
    int controls_item() {
        if (ccursor == 0) return -1;
        int count = controls_count();
        if (ccursor == count - 2) return 1000;
        if (ccursor == count - 1) return 1001;
        return view == 0 ? pad_selectable()[ccursor - 1] : ccursor - 1;
    }

    sp::menu::Result controls_press(sp::menu::Key key) {
        using sp::menu::Key;
        using sp::menu::Result;
        const int count = controls_count();
        const int item = controls_item();
        const bool left_right = key == Key::Left || key == Key::Right;
        const int dir = key == Key::Left ? -1 : 1;
        switch (key) {
        case Key::Prev:
        case Key::Next:
            view = key == Key::Next ? 1 : 0;
            ccursor = 0;
            notice.clear();
            return Result::None;
        case Key::Default: {
            sp::Settings& set = sp::settings();
            const int row = view == 1 ? item - 18 : -1;
            if (row == MouseAim && !set.mouse) step_mouse(row, 1);
            else if (row == MouseUp && set.mouse_invert_y) step_mouse(row, 1);
            else if (row == MouseSpeed && set.mouse_sensitivity != 50) {
                set.mouse_sensitivity = 50;
                note_change("mouse_sensitivity");
            }
            else return Result::None;
            notice.clear();
            return Result::Changed;
        }
        case Key::Up:
        case Key::Down:
            ccursor = (ccursor + (key == Key::Up ? count - 1 : 1)) % count;
            notice.clear();
            return Result::None;
        case Key::Back:
            page = 0;
            notice.clear();
            return Result::None;
        default:
            break;
        }
        if (item == -1) {
            // The switch's two segments: Left picks Gamepad, Right picks Keyboard and mouse,
            // OK swaps them.
            view = key == Key::Left ? 0 : key == Key::Right ? 1 : 1 - view;
            notice.clear();
            return Result::None;
        }
        if (item == 1000) {
            if (key != Key::Ok) return Result::None;
            reset_view();
            return Result::Changed;
        }
        if (item == 1001) {
            if (key == Key::Ok) {
                page = 0;
                notice.clear();
            }
            return Result::None;
        }
        if (view == 0) {
            const PadItem pad = pad_item(item);
            if (left_right || (key == Key::Ok && pad.source[0] == '@')) {
                cycle_pad(pad, dir);
                notice.clear();
                return Result::Changed;
            }
            capture = 1;
            return Result::None;
        }
        if (item < 18) {
            if (key == Key::Ok) {
                capture = 2;
            }
            return Result::None;
        }
        step_mouse(item - 18, dir);
        notice.clear();
        return Result::Changed;
    }

    // Opens the closed menu on `row`. Called with `lock` held.
    void show_menu(int row = RowResume) {
        page = 0;
        cursor = row;
        section = rows[row].section;
        rail = false;
        armed = -1;
        hover = -1;
        capture = 0;
        notice.clear();
        fps_restart = true;
        opens++;
        open_flag.store(true);
    }

    // Hands changed_keys and a copy of the settings to the saver thread. wait_for_lock: wait up to
    // 5 s for settings.cfg.lock (at quit); otherwise one try. Called with `lock` held.
    void post_save(bool background, bool wait_for_lock) {
        if (changed_keys.empty()) {
            save_pending = false;
            return;
        }
        if (save_in_flight) {
            save_again = true;
            return;
        }
        {
            std::lock_guard saver_guard{ saver.mutex };
            if (!saver.started) {
                try {
                    saver.thread = std::thread(saver_main);
                    saver.started = true;
                }
                catch (const std::exception& e) {
                    fprintf(stderr, "[sp] settings not saved: the save could not start (%s)\n", e.what());
                    save_pending = true;
                    save_note = "Settings not saved: see the log";
                    return;
                }
            }
            saver.keys = changed_keys;
            saver.values = sp::settings();
            saver.wait_for_lock = wait_for_lock;
            saver.has_job = true;
        }
        saver.wake.notify_one();
        save_in_flight = true;
        save_in_flight_background = background;
        save_in_flight_keys = changed_keys;
        save_in_flight_values = sp::settings();
        save_tried_at = GetTickCount();
    }

    // The saver thread's result, if there is one. A lock another copy of the game holds is tried
    // again in the background (retry_settings_save) for 5 s; then, or at once for any other
    // failure, the tries stop until the menu closes again, the window title says so
    // (settings_unsaved) and the menu shows the note when it next opens. Only a failure of a save
    // the player's own close started opens the menu again with the note (once per note); a
    // background try never does. Called with `lock` held. False if no result was waiting.
    bool take_save_result() {
        bool ok = false, busy = false;
        std::string error;
        {
            std::lock_guard saver_guard{ saver.mutex };
            if (!saver.has_result) {
                return false;
            }
            saver.has_result = false;
            ok = saver.ok;
            busy = saver.busy;
            error = std::move(saver.error);
        }
        save_in_flight = false;
        const bool background = save_in_flight_background;
        if (changed_keys.empty()) {
            return true;   // dropped meanwhile (quit)
        }
        if (ok) {
            // Each key written is done if its value has not changed since: only the others are
            // written again (a key written again with its old value could undo another copy of
            // the game's newer save).
            for (const std::string& key : save_in_flight_keys) {
                if (sp::setting_text(sp::settings(), key) == sp::setting_text(save_in_flight_values, key)) {
                    changed_keys.erase(std::remove(changed_keys.begin(), changed_keys.end(), key), changed_keys.end());
                }
            }
            if (!changed_keys.empty()) {
                save_again = true;   // changed while it was written
            }
        }
        if (ok && changed_keys.empty()) {
            changed_keys.clear();
            saving_answer = false;
            save_again = false;
            save_pending = false;
            save_busy = false;
            save_error_shown.clear();
            save_error_logged.clear();
            save_note.clear();
            quit_note.clear();   // saved after all: no quit warning left to show
            return true;
        }
        if (save_again) {
            save_again = false;
            post_save(background, false);
            return true;
        }
        if (ok) {
            return true;
        }
        // Keep the keys: a later try saves them. Each new failure text goes to the log once.
        const uint32_t now = GetTickCount();
        if (!save_pending || (busy && !save_busy)) {
            save_failing_since = now;   // the 5 s grace counts from the first busy try
        }
        if (error != save_error_logged) {
            save_error_logged = error;
            fprintf(stderr, "[sp] %s\n", sp::log_redact(error).c_str());
        }
        save_pending = true;
        save_busy = busy;
        save_tried_at = now;
        if (busy && now - save_failing_since < 5000) {
            return true;
        }
        // The save is tried again on the next close.
        const std::string shown = busy ? "Not saved: settings.cfg in use" : "Settings not saved: see the log";
        save_busy = false;   // no more background tries
        if (saving_answer && changed_keys == std::vector<std::string>{ "control_style" }) {
            changed_keys.clear();   // the style holds for this run; asked again at the next start
            save_pending = false;
            return true;
        }
        save_note = shown;
        if (background || shown == save_error_shown) {
            return true;
        }
        save_error_shown = shown;
        if (!open_flag.load()) {
            show_menu();
        }
        // An open menu keeps its page (a control may be waiting to be set): the note shows with
        // the settings rows.
        main_note = shown;
        return true;
    }

    // The note when the cursor moves: the quit warning and the open question stay, any other goes.
    std::string kept_note() {
        return asking && quit_note.empty() ? std::string(style_question) : quit_note;
    }

    void close_menu() {
        capture = 0;
        open_flag.store(false);
        if (std::exchange(asking, false) && drawn_for == opens) {
            saving_answer = true;
            note_change("control_style");
        }
        post_save(false, false);
    }

    // ------------------------------------------------------------------ FPS counter, in the game's own display list
    // Memory above the game's 8 MB and the backdrop stubs (sp_render.cpp), below the recomp
    // heap at 16 MB: the display list at 12 MB, text strips after it.
    constexpr uint32_t list_phys = 0x00C00000;
    constexpr uint32_t strips_phys = 0x00C10000;
    // Texels, I4: 3072 bytes, fits TMEM. The width must give a whole number of 8-byte words per
    // line that divides 2048 (here 16), or LoadBlock's line counter drifts and the right end
    // of the lower lines comes out scrambled.
    constexpr int strip_w = 256, strip_h = 24;
    constexpr uint32_t strip_bytes = 0x1000;
    constexpr int max_strips = 64;   // 0xC10000 .. 0xC50000

    struct Strip {
        std::string text;
        int align = -2;
        int font = -1;
    };
    Strip strip_cache[max_strips];

#ifdef _WIN32
    HDC text_dc = nullptr;
    uint32_t* text_bits = nullptr;
    HFONT fonts[2] = {};

    void init_text() {
        if (text_dc != nullptr) {
            return;
        }
        text_dc = CreateCompatibleDC(nullptr);
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = strip_w;
        info.bmiHeader.biHeight = -strip_h; // top-down
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HBITMAP bitmap = CreateDIBSection(text_dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        SelectObject(text_dc, bitmap);
        text_bits = static_cast<uint32_t*>(bits);
        fonts[0] = CreateFontW(22, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        fonts[1] = CreateFontW(18, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        SetBkMode(text_dc, TRANSPARENT);
        SetTextColor(text_dc, RGB(255, 255, 255));
    }
#else
    // Draws one line of ASCII `text` into `out` (strip_w x strip_h coverage bytes), or only measures it
    // (out null). The heights are those of the Windows fonts above. Returns the width in texels.
    float draw_line(const std::string& text, int font, int align, uint8_t* out) {
        static const stbtt_fontinfo info = [] {
            stbtt_fontinfo made{};
            stbtt_InitFont(&made, sp_menu_font, 0);
            return made;
        }();
        float height = font == 0 ? 22.0f : 18.0f;
        float scale = stbtt_ScaleForPixelHeight(&info, height);
        float width = 0.0f;
        for (size_t i = 0; i < text.size(); i++) {
            int advance = 0, bearing = 0;
            stbtt_GetCodepointHMetrics(&info, (unsigned char)text[i], &advance, &bearing);
            width += scale * (advance + (i + 1 < text.size()
                ? stbtt_GetCodepointKernAdvance(&info, (unsigned char)text[i], (unsigned char)text[i + 1]) : 0));
        }
        if (out == nullptr) {
            return width;
        }
        if (width > strip_w) {   // this font is a little wider than Segoe UI: a full line shrinks to fit
            const float fit = strip_w / width;
            height *= fit;
            scale *= fit;
            width = (float)strip_w;
        }
        int ascent = 0, descent = 0, gap = 0;
        stbtt_GetFontVMetrics(&info, &ascent, &descent, &gap);
        const int baseline = (int)std::lround((strip_h - height) / 2.0f + ascent * scale);
        float x = align < 0 ? 0.0f : align > 0 ? strip_w - width : (strip_w - width) / 2.0f;
        for (size_t i = 0; i < text.size(); i++) {
            const int c = (unsigned char)text[i];
            const int left = (int)std::floor(x);
            int w = 0, h = 0, dx = 0, dy = 0;
            unsigned char* glyph = stbtt_GetCodepointBitmapSubpixel(&info, scale, scale, x - left, 0.0f, c, &w, &h, &dx, &dy);
            for (int gy = 0; gy < h; gy++) {
                for (int gx = 0; gx < w; gx++) {
                    const int px = left + dx + gx, py = baseline + dy + gy;
                    if (px >= 0 && px < strip_w && py >= 0 && py < strip_h) {
                        uint8_t& to = out[py * strip_w + px];
                        to = std::max(to, glyph[gy * w + gx]);
                    }
                }
            }
            stbtt_FreeBitmap(glyph, nullptr);
            int advance = 0, bearing = 0;
            stbtt_GetCodepointHMetrics(&info, c, &advance, &bearing);
            x += scale * (advance + (i + 1 < text.size() ? stbtt_GetCodepointKernAdvance(&info, c, (unsigned char)text[i + 1]) : 0));
        }
        return width;
    }
#endif

    // Render `text` into strip `slot` as an I4 texture (intensity doubles as alpha).
    // align: -1 left, 0 centre, 1 right.
    void render_strip(uint8_t* rdram, int slot, const std::string& text, int align, int font) {
        Strip& cached = strip_cache[slot];
        if (cached.text == text && cached.align == align && cached.font == font) {
            return;
        }
        cached.text = text;
        cached.align = align;
        cached.font = font;
#ifdef _WIN32
        init_text();
        std::memset(text_bits, 0, strip_w * strip_h * 4);
        SelectObject(text_dc, fonts[font]);
        RECT box{ 0, 0, strip_w, strip_h };
        UINT format = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | (align < 0 ? DT_LEFT : align > 0 ? DT_RIGHT : DT_CENTER);
        DrawTextA(text_dc, text.c_str(), (int)text.size(), &box, format);
        GdiFlush();
        auto texel = [](int i) { return (uint8_t)((text_bits[i] >> 8) & 0xFF); };      // green channel
#else
        std::vector<uint8_t> line((size_t)strip_w * strip_h, 0);
        draw_line(text, font, align, line.data());
        auto texel = [&line](int i) { return line[(size_t)i]; };
#endif
        uint32_t base = strips_phys + (uint32_t)slot * strip_bytes;
        for (int i = 0; i < strip_w * strip_h; i += 2) {
            uint8_t hi = texel(i) >> 4;
            uint8_t lo = texel(i + 1) >> 4;
            // RDRAM words are host-endian: N64 byte address a lives at a ^ 3.
            rdram[(base + i / 2) ^ 3] = (uint8_t)((hi << 4) | lo);
        }
    }

    struct Found {
        uint32_t* sync = nullptr;      // the list's FullSync command
        uint32_t* last_end = nullptr;  // the top-level list's EndDL
        bool patched = false;          // the list already calls the menu list (a redraw)
        bool patched_branch = false;   // ... as a branch (in place of EndDL), not a call
        uint32_t fb_width = 0;
        uint32_t cimg = 0;             // the colour image selected when the walk stopped
    };

    // Follow the display list as the renderer will, up to its FullSync.
    bool walk(uint8_t* rdram, uint32_t address, int depth, Found& found, int& budget) {
        if (depth > 12 || (address >> 24) != 0x80 || (address & 7) != 0) {
            return false;
        }
        uint32_t* words = reinterpret_cast<uint32_t*>(rdram + (address & 0x00FFFFFF));
        // Commands left before the end of the 16 MB the renderer addresses.
        int span = (int)((0x01000000u - (address & 0x00FFFFFF)) / 8);
        for (int i = 0; budget-- > 0 && i < span; i++) {
            uint32_t w0 = words[i * 2];
            uint32_t w1 = words[i * 2 + 1];
            uint32_t op = w0 >> 24;
            if (op == 0xFF) {
                found.fb_width = (w0 & 0xFFF) + 1;
                found.cimg = w1;
            }
            else if (op == 0xE9) {
                found.sync = &words[i * 2];
                return true;
            }
            else if (op == 0xDE && w1 == (0x80000000u | list_phys)) {
                found.patched = true;
                found.patched_branch = ((w0 >> 16) & 0xFF) != 0;
                return true;
            }
            else if (op == 0xDE) {
                if (walk(rdram, w1, depth + 1, found, budget)) {
                    return true;
                }
                if ((w0 >> 16) & 0xFF) {
                    return false; // branch: the list continues there, and it ended
                }
            }
            else if (op == 0xDF) {
                if (depth == 0) {
                    found.last_end = &words[i * 2];
                }
                return false;
            }
        }
        return false;
    }

    struct Writer {
        uint32_t* at;
        float scale; // frame buffer pixels per layout unit (layout is 480 x 360)
        // The list area ends at the text strips; 4 commands stay free for the list's end.
        uint32_t* limit = at + (strips_phys - list_phys) / 4 - 8;

        void cmd(uint32_t w0, uint32_t w1) {
            if (at >= limit) {
                return;
            }
            *at++ = w0;
            *at++ = w1;
        }
        void end_cmd(uint32_t w0, uint32_t w1) {
            *at++ = w0;
            *at++ = w1;
        }
        uint32_t fx(float v) const {
            return (uint32_t)std::clamp((int)(v * scale * 4.0f + 0.5f), 0, 4095);
        }
        void color(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
            cmd(0xFA000000, ((uint32_t)r << 24) | ((uint32_t)g << 16) | ((uint32_t)b << 8) | a);
        }
        // The scissor: only what is drawn, never the whole screen. RT64 widens a 3D scene for
        // widescreen only if the scene spans every scissor of the picture, and the game's own leaves
        // out the edges: a full one here stretched the scene while the menu was open.
        void clip(float x0, float y0, float x1, float y1) {
            cmd(0xED000000 | (fx(x0) << 12) | fx(y0), (fx(x1) << 12) | fx(y1));
        }
        void fill_mode() {
            cmd(0xFCFFFFFF, 0xFFFDF6FB); // combine: colour and alpha = primitive
        }
        void text_mode() {
            // colour = primitive, alpha = texel 0 * primitive alpha
            uint32_t w0 = 0xFC000000 | (15u << 20) | (31u << 15) | (1u << 12) | (3u << 9) | (15u << 5) | 31u;
            uint32_t w1 = (15u << 28) | (15u << 24) | (1u << 21) | (3u << 18) | (3u << 15) | (7u << 12) | (7u << 9) | (3u << 6) | (7u << 3) | 7u;
            cmd(w0, w1);
        }
        void rect(float x0, float y0, float x1, float y1) {
            cmd(0xF6000000 | (fx(x1) << 12) | fx(y1), (fx(x0) << 12) | fx(y0));
        }
        // Draw strip `slot` with its top-left corner at (x, y); it covers strip_w / 2 x strip_h / 2 layout units.
        void strip(int slot, float x, float y) {
            uint32_t address = 0x80000000u | (strips_phys + (uint32_t)slot * strip_bytes);
            cmd(0xFD900000, address);                                   // texture image: I, 16-bit load
            cmd(0xF5900000, 0x07000000);                                // load tile
            cmd(0xE6000000, 0);
            cmd(0xF3000000, 0x07000000 | ((uint32_t)(((strip_w * strip_h + 3) >> 2) - 1) << 12) | (2048u / (strip_w / 16)));
            cmd(0xE7000000, 0);
            cmd(0xF5800000 | ((uint32_t)(((strip_w >> 1) + 7) >> 3) << 9), (2u << 18) | (2u << 8)); // tile 0: I4, clamp
            cmd(0xF2000000, ((uint32_t)((strip_w - 1) << 2) << 12) | (uint32_t)((strip_h - 1) << 2));
            uint32_t step = (uint32_t)std::clamp((int)(2048.0f / scale + 0.5f), 1, 0x7FFF);
            cmd(0xE4000000 | (fx(x + strip_w / 2.0f) << 12) | fx(y + strip_h / 2.0f), (fx(x) << 12) | fx(y));
            cmd(0xE1000000, 0);
            cmd(0xF1000000, (step << 16) | step);
        }
    };
}

void sp::menu::set_fullscreen(bool fullscreen, bool borderless, bool save) {
    std::lock_guard guard{ lock };
    sp::settings().fullscreen = fullscreen;
    sp::settings().borderless = borderless;
    if (save) {
        note_change("fullscreen");
        if (!open_flag.load()) {
            post_save(true, false);   // an open menu saves it when it closes
        }
    }
}

bool sp::menu::is_open() {
    return open_flag.load(std::memory_order_relaxed);
}

uint32_t sp::menu::open_count() {
    std::lock_guard guard{ lock };
    return opens;
}

bool sp::menu::drawn_this_opening() {
    std::lock_guard guard{ lock };
    return drawn_for == opens;
}

uint32_t sp::menu::last_draw_ms() {
    return drawn_at.load(std::memory_order_relaxed);
}

bool sp::menu::erase_owed() {
    return on_screen.load() && !open_flag.load();
}

uint32_t sp::menu::last_target() {
    return drawn_into.load(std::memory_order_relaxed);
}

void sp::menu::close_input() {
    input_closed.store(true);
}

void sp::menu::open_quit_warning(const std::string& note) {
    std::lock_guard guard{ lock };
    if (!open_flag.load()) {
        show_menu();
    }
    if (capture == 0) {
        page = 0;
    }
    section = SectionGame;   // Exit game, pressed once: exiting again from here confirms
    cursor = RowQuit;
    rail = false;
    armed = RowQuit;
    quit_note = note;
    main_note = note;
}

uint32_t sp::menu::draw_count() {
    return menu_draws.load(std::memory_order_relaxed);
}

// With `lock` held.
static uint32_t place_locked() {
    static uint32_t count = 0;
    static std::array<int, 8> seen{};
    std::array<int, 8> now{};
    if (open_flag.load()) {
        now = { 1, (int)opens, page, view, capture, rail, rail ? 0 : section, armed };   // on the signs a held Up or Down goes on
    }
    if (now != seen) {
        seen = now;
        count++;   // back on the same page is another place
    }
    return now[0] != 0 ? count : 0;
}

// With `lock` held.
static void go_to(int row) {
    cursor = row;
    section = rows[row].section;
    armed = -1;
    main_note = kept_note();
}

// With `lock` held.
static sp::menu::Result press_locked(sp::menu::Key key) {
    using sp::menu::Key;
    using sp::menu::Result;
    if (input_closed.load()) {
        return Result::None;   // quitting: settings are saved, no edit may follow
    }
    if (!open_flag.load()) {
        if (key == Key::Toggle) {
            show_menu();
            main_note = !quit_note.empty() ? quit_note : save_pending ? save_note : std::string();
        }
        return Result::None;
    }
    if (key == Key::Toggle) {
        close_menu();
        return Result::None;
    }
    if (capture != 0) {
        return Result::None; // main.cpp sends the next press to capture_pad / capture_key
    }
    if (asking && drawn_for != opens) {
        return Result::None;   // not on screen yet: no answer
    }
    if (page == 1) {
        return controls_press(key);
    }
    if (page == 2) {
        if (key == Key::Ok || key == Key::Back) {
            page = 0;
        }
        return Result::None;
    }
    if (key == Key::Back) {   // one level back: the section signs first; from Resume, where the menu opens, out
        if (rail || cursor == RowResume) {
            close_menu();
        }
        else {
            go_to(cursor);
            rail = true;
        }
        return Result::None;
    }
    if (key == Key::Prev || key == Key::Next || (rail && (key == Key::Up || key == Key::Down))) {
        const int dir = key == Key::Prev || key == Key::Up ? -1 : 1;
        go_to(first_row((section + dir + sp::menu::SectionCount) % sp::menu::SectionCount));
        return Result::None;
    }
    if (rail) {
        if (key == Key::Right || key == Key::Ok) {
            rail = false;
        }
        return Result::None;
    }
    const bool setting = rows[cursor].kind != Does;
    const int first = first_row(section), count = row_count(section);
    if ((key == Key::Left && !setting) || (key == Key::Up && cursor == first)) {
        go_to(cursor);
        rail = true;
        return Result::None;
    }
    const bool confirmed = armed == cursor;
    switch (key) {
    case Key::Up:
        go_to(cursor - 1);
        return Result::None;
    case Key::Down:
        go_to(first + (cursor - first + 1) % count);
        return Result::None;
    case Key::Left:
        return step(cursor, -1) ? Result::Changed : Result::None;
    case Key::Right:
        return setting && step(cursor, 1) ? Result::Changed : Result::None;
    case Key::Default:
        return to_default(cursor) ? Result::Changed : Result::None;
    case Key::Ok:
        break;
    default:
        return Result::None;
    }
    armed = -1;
    switch (cursor) {
    case RowResume:
        close_menu();
        return Result::None;
    case RowReset: {
        if (!confirmed) {
            armed = RowReset;
            return Result::None;
        }
        bool changed = false;
        for (int row = 0; row < RowCount; row++) {
            changed |= to_default(row, false);
        }
        main_note = "All settings are set to their defaults";
        return changed ? Result::Changed : Result::None;
    }
    case RowQuit:
        if (!confirmed) {
            armed = RowQuit;
            return Result::None;
        }
        // No save here: main.cpp's quit saves (or drops, when the player confirmed it).
        capture = 0;
        open_flag.store(false);
        return Result::Quit;
    case RowControls:
        page = 1;
        ccursor = 0;
        view = 0;
        notice.clear();
        return Result::None;
    case RowAbout:
        page = 2;
        return Result::None;
    case RowRumble:
        return Result::RumbleTest;
    case RowCopyLog:
        return Result::CopyLog;
    default:
        return step(cursor, 1) ? Result::Changed : Result::None;
    }
}

sp::menu::Result sp::menu::press(Key key, int device) {
    std::lock_guard guard{ lock };
    if (device != 0) {
        pad_last = device > 1;
    }
    hover = -1;
    place_locked();   // two presses in one batch of events: the page between them counts
    return press_locked(key);
}

sp::menu::Result sp::menu::wheel(bool up) {
    std::lock_guard guard{ lock };
    if (up && page == 0 && !rail && cursor == first_row(section)) {
        return Result::None;   // Up goes to the section signs from here: not by a wheel turned too far
    }
    return press_locked(up ? Key::Up : Key::Down);
}

sp::menu::Result sp::menu::point(float x, float y, int click) {
    std::lock_guard guard{ lock };
    const bool moved = mouse_opens == opens && (x != mouse_x || y != mouse_y);   // the first report after opening is no move
    mouse_opens = opens;
    mouse_x = x;
    mouse_y = y;
    if (input_closed.load() || !open_flag.load() || capture != 0 || (click == 0 && !moved) || drawn_for != opens ||
        hits_page != page || hits_part != (page == 0 ? section : view)) {
        return Result::None;
    }
    pad_last = false;
    hover = -1;
    for (auto h = hits.rbegin(); h != hits.rend(); ++h) {
        if (x < h->x0 || x >= h->x1 || y < h->y0 || y >= h->y1) {
            continue;
        }
        if (page == 1) {
            // The hit names an item; the cursor counts the selectable ones.
            const int count = controls_count();
            int at = h->index == -1 ? 0 : h->index == 1000 ? count - 2 : h->index == 1001 ? count - 1 : h->index + 1;
            if (view == 0 && h->index >= 0 && h->index < 1000) {
                const std::vector<int> items = pad_selectable();
                at = 1 + (int)(std::find(items.begin(), items.end(), h->index) - items.begin());
            }
            if (ccursor != at) {
                ccursor = at;
                notice.clear();
            }
            if (click == 0) return Result::None;
            if (h->kind == Hit::TabLeft || h->kind == Hit::TabRight) return press_locked(h->kind == Hit::TabLeft ? Key::Left : Key::Right);
            return press_locked(click > 0 ? Key::Ok : Key::Left);
        }
        if (h->kind == Hit::Sign) {
            hover = h->index;
            if (click > 0) {
                if (h->index != section) go_to(first_row(h->index));
                rail = true;
                hover = -1;
            }
            return Result::None;
        }
        const int row = first_row(section) + h->index;
        const bool chosen = row == cursor && !rail;
        if (h->kind == Hit::Less && !chosen) {
            continue;   // the arrow of the row chosen before: this is a click on the row
        }
        if (!chosen) {
            rail = false;
            go_to(row);
        }
        if (click == 0) return Result::None;
        const bool setting = rows[row].kind != Does;
        if (click < 0) return setting ? press_locked(Key::Left) : Result::None;   // Left goes to the signs from other rows
        if (h->kind == Hit::Bar) {
            sp::Settings& set = sp::settings();
            const int volume = std::clamp((int)std::lround((x - h->x0) / (h->x1 - h->x0) * 20) * 5, 0, 100);
            if (volume == set.volume) return Result::None;
            set.volume = volume;
            note_change("volume");
            return Result::Changed;
        }
        return press_locked(h->kind == Hit::Less ? Key::Left : Key::Ok);
    }
    return Result::None;
}

bool sp::menu::on_number() {
    std::lock_guard guard{ lock };
    return page == 0 ? !rail && rows[cursor].kind == Number : page == 1 && view == 1 && controls_item() == 18 + MouseSpeed;
}

void sp::menu::close_unseen_question() {
    std::lock_guard guard{ lock };
    if (asking) {
        asking = false;
        open_flag.store(false);
    }
}

uint32_t sp::menu::place() {
    std::lock_guard guard{ lock };
    return place_locked();
}

void sp::menu::retry_settings_save() {
    std::lock_guard guard{ lock };
    take_save_result();
    if (save_pending && save_busy && !save_in_flight && !open_flag.load() && GetTickCount() - save_tried_at >= 250) {
        post_save(true, false);
    }
}

uint32_t sp::menu::setting_change_count() {
    std::lock_guard guard{ lock };
    return setting_changes;
}

bool sp::menu::settings_unsaved() {
    std::lock_guard guard{ lock };
    return save_pending && !save_busy;
}

bool sp::menu::flush_settings() {
    // At most 7 s: the lock wait (5 s) and the write. The wait is without the menu's lock, which
    // draw() (graphics thread) takes for every frame; the saver thread does the I/O.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(7);
    std::unique_lock guard{ lock };
    bool waited_for_lock = false;
    for (;;) {
        take_save_result();
        if (changed_keys.empty()) {
            return true;
        }
        if (!save_in_flight) {
            if (waited_for_lock) {
                break;   // the save that waited for the lock failed
            }
            save_again = false;
            post_save(true, true);
            waited_for_lock = true;
            if (!save_in_flight) {
                return false;   // the saver thread could not start (post_save logged it)
            }
        }
        guard.unlock();
        bool got = false;
        {
            std::unique_lock saver_guard{ saver.mutex };
            got = saver.done.wait_until(saver_guard, deadline, [] { return saver.has_result; });
        }
        guard.lock();
        if (!got) {
            fprintf(stderr, "[sp] settings not saved: the disk did not answer in 7 s\n");
            save_pending = true;
            save_busy = false;   // the window title says so (settings_unsaved)
            save_note = "Not saved: the disk does not answer";
            return false;
        }
    }
    save_pending = true;
    save_busy = false;   // a later close of the menu starts a fresh 5 s of tries
    if (save_note.empty()) {
        save_note = "Settings not saved: see the log";
    }
    return false;
}

void sp::menu::drop_settings() {
    std::lock_guard guard{ lock };
    if (!changed_keys.empty()) {
        fprintf(stderr, "[sp] settings not saved; the player quit again, so the changes are dropped\n");
    }
    changed_keys.clear();
    save_pending = false;
    save_busy = false;
    save_again = false;
}

bool sp::menu::stop_saver() {
    std::unique_lock saver_guard{ saver.mutex };
    if (!saver.started) {
        return true;
    }
    saver.stop = true;
    saver.wake.notify_one();
    // A save still running (a stalled disk) may take its time: 7 s at most, then the caller ends
    // the process without the exit-time clean-up.
    const bool idle = saver.done.wait_for(saver_guard, std::chrono::seconds(7), [] { return !saver.running && !saver.has_job; });
    saver_guard.unlock();
    if (!idle) {
        fprintf(stderr, "[sp] a settings save is still running at exit\n");
        saver.thread.detach();
        return false;
    }
    saver.thread.join();
    return true;
}

void sp::menu::note_if_open(const std::string& note) {
    std::lock_guard guard{ lock };
    if (open_flag.load()) {
        main_note = note;   // the page stays (a control may be waiting to be set)
    }
}

// With `lock` held.
static void open_locked(const std::string& note, int row) {
    if (!open_flag.load()) {
        show_menu(row);
    }
    else if (capture == 0) {
        page = 0;   // to the note; a control waiting to be set keeps its page
    }
    main_note = note;
}

void sp::menu::open_with_note(const std::string& note) {
    std::lock_guard guard{ lock };
    open_locked(note, RowResume);
}

void sp::menu::ask_control_style() {
    std::lock_guard guard{ lock };
    open_locked(style_question, RowStyle);
    asking = true;
}

void sp::menu::set_version(const std::string& version) {
    std::lock_guard guard{ lock };
    version_text = version;
}

void sp::menu::set_note(const std::string& note) {
    std::lock_guard guard{ lock };
    main_note = note;
}

void sp::menu::set_monitor_names(const std::vector<std::string>& names) {
    std::lock_guard guard{ lock };
    monitors = names;
}

void sp::menu::set_key_resolver(int (*resolve)(const char* name)) {
    std::lock_guard guard{ lock };
    key_resolver = resolve;
}

int sp::menu::capturing() {
    std::lock_guard guard{ lock };
    return open_flag.load() ? capture : 0;
}

void sp::menu::capture_cancel() {
    std::lock_guard guard{ lock };
    place_locked();   // the wait counts, also if it began in the same batch of events
    if (capture != 0) {
        capture = 0;
        notice = "Nothing changed";
    }
}

sp::menu::Result sp::menu::capture_pad(const char* sdl_name) {
    std::lock_guard guard{ lock };
    if (capture != 1 || page != 1 || view != 0 || input_closed.load()) {
        return Result::None;
    }
    place_locked();
    capture = 0;
    const int item = controls_item();
    if (item < 0 || item >= pad_item_count || sdl_name == nullptr) {
        return Result::None;
    }
    const std::string pressed = sdl_name, mine = pad_item(item).source;
    if (pressed == "back" || pressed == "guide") {
        notice = "Select and the PS button open this menu; they cannot be used";
        return Result::None;
    }
    if (pressed == mine) {
        notice = "Nothing changed";
        return Result::None;
    }
    // Only buttons on the picture: a paddle or touchpad would take the action out of sight.
    const char* pressed_name = nullptr;
    for (int i = 0; i < pad_item_count; i++) {
        const PadItem other = pad_item(i);
        if (other.source[0] != 0 && other.source[0] != '@' && pressed == other.source) pressed_name = other.name;
    }
    if (pressed_name == nullptr) {
        notice = "That button is not on the picture; nothing changed";
        return Result::None;
    }
    // A C button that is part of the stick gives the other control the N64 C button it presses now.
    for (const std::string& name : { mine, pressed }) {
        if (const int way = c_direction(name); way >= 0 && actions_of(name).empty() && role_of("right") == "c") {
            std::string& list = sp::settings().bindings[pad_key(6 + way)];
            list += (list.empty() ? "" : ", ") + name;
            note_change(pad_key(6 + way).c_str());
        }
    }
    // Swap the two controls' actions, through a name no list holds.
    replace_source(mine, "\x01");
    replace_source(pressed, mine);
    replace_source("\x01", pressed);
    notice = std::string(pad_item(item).name) + " and " + pressed_name + " swapped";
    return Result::Changed;
}

void sp::menu::set_n64_pad(bool n64) {
    n64_pad.store(n64);
}

sp::menu::Result sp::menu::capture_key(const char* sdl_name) {
    std::lock_guard guard{ lock };
    if (capture != 2 || page != 1 || view != 1 || input_closed.load()) {
        return Result::None;
    }
    place_locked();
    capture = 0;
    const int item = controls_item();
    if (item < 0 || item >= 18 || sdl_name == nullptr) {
        return Result::None;
    }
    std::string name = sdl_name;
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    if (name.empty() || name.find(',') != std::string::npos || name.find('#') != std::string::npos ||
        name == "escape" || name == "f11" || name == "f12") {
        notice = "That key cannot be used";
        return Result::None;
    }
    // The key leaves any other action, so one key does one thing. Keys are compared by code:
    // "enter" and "return" are the same key.
    const int code = key_resolver != nullptr ? key_resolver(name.c_str()) : 0;
    if (code == 0) {
        notice = "That key cannot be used";
        return Result::None;
    }
    auto& table = sp::settings().bindings;
    for (int i = 0; i < 18; i++) {
        const std::string key = sp::control_key(sp::settings(), std::string("key_") + sp::action_names[i]);
        std::vector<std::string> names = split_list(table[key]), kept;
        for (const std::string& other : names) {
            if (key_resolver(other.c_str()) != code) kept.push_back(other);
        }
        if (i == item) {
            kept = { name };
        }
        if (kept != names) {
            table[key] = join_list(kept);
            note_change(key.c_str());
        }
    }
    notice = action_label(item) + ": " + pretty_keys(name);
    return Result::Changed;
}

sp::menu::Result sp::menu::capture_mouse(int button) {
    std::lock_guard guard{ lock };
    if (capture != 2 || page != 1 || view != 1 || input_closed.load()) {
        return Result::None;
    }
    capture = 0;
    const int item = controls_item();
    if (item < 0 || item >= 18) {
        return Result::None;
    }
    if (button < 0 || button > 2) {
        notice = "Only the left, middle and right mouse buttons can be used";
        return Result::None;
    }
    if (item >= 14) {
        notice = "A mouse button cannot move the stick; nothing changed";
        return Result::None;
    }
    action_of_click(button, true);
    const std::string key = mouse_key(button);
    std::string& value = sp::settings().bindings[key];
    if (value != sp::action_names[item]) {
        value = sp::action_names[item];
        note_change(key.c_str());
    }
    notice = std::string(mouse_labels[MouseLeft + button]) + ": " + action_label(item) +
        (sp::settings().mouse ? "" : "   (Mouse aim is Off)");
    return Result::Changed;
}

namespace {
    // End the port's list and hook it into the game's list: in place of the FullSync (draw,
    // sync, return to the list) or of the top-level EndDL (branch).
    void hook_into_list(Writer& w, Found& found, bool sync_form) {
        if (sync_form) {
            w.end_cmd(0xE9000000, 0);
            w.end_cmd(0xDF000000, 0);
            if (!found.patched) {
                found.sync[0] = 0xDE000000;
                found.sync[1] = 0x80000000u | list_phys;
            }
        }
        else {
            w.end_cmd(0xDF000000, 0);
            if (!found.patched) {
                found.last_end[0] = 0xDE010000;
                found.last_end[1] = 0x80000000u | list_phys;
            }
        }
    }

    // FPS counter (setting fps_counter), top-left: game frames per second (graphics tasks the game
    // submitted, sp::gfx_tasks) and pictures shown per second (swap chain presents, Match display's
    // in-between pictures included). Measured over about one second. Called with `lock` held.
    void draw_fps_counter(uint8_t* rdram, uint32_t dl_address) {
        static uint32_t window_start = 0;
        static uint32_t window_tasks = 0;
        static uint64_t window_pictures = 0;
        static int game_fps = -1, shown_fps = -1;   // -1: no reading yet, shown as "--"
        const uint32_t now = GetTickCount();
        const uint32_t tasks = sp::gfx_tasks.load(std::memory_order_relaxed);
        const uint64_t pictures = sp::presented_pictures();
        // After the settings menu (or with the counter switched off): start a new window, so the
        // first reading does not count menu redraws or the time the game was held.
        if (fps_restart) {
            fps_restart = false;
            window_start = 0;
            game_fps = shown_fps = -1;
        }
        if (window_start == 0) {
            window_start = now;
            window_tasks = tasks;
            window_pictures = pictures;
        }
        else if (now - window_start >= 1000) {
            const uint32_t elapsed = now - window_start;
            game_fps = (int)(((uint64_t)(tasks - window_tasks) * 1000 + elapsed / 2) / elapsed);
            shown_fps = (int)(((pictures - window_pictures) * 1000 + elapsed / 2) / elapsed);
            window_start = now;
            window_tasks = tasks;
            window_pictures = pictures;
        }

        Found found;
        int budget = 60000;
        walk(rdram, dl_address, 0, found, budget);
        if (found.sync == nullptr && found.last_end == nullptr && !found.patched) {
            return;
        }
        drawn_into.store(found.cimg, std::memory_order_relaxed);
        const bool sync_form = found.patched ? !found.patched_branch : found.sync != nullptr;
        Writer w{ reinterpret_cast<uint32_t*>(rdram + list_phys), (found.fb_width >= 160 ? (float)found.fb_width : 480.0f) / 480.0f };
        w.cmd(0xE7000000, 0);
        w.cmd(0xEF000000 | 0x002CF0, 0x00504240);
        w.clip(4.0f, 3.0f, 126.0f, 16.0f);
        w.fill_mode();
        w.color(0, 0, 0, 150);
        w.rect(4.0f, 3.0f, 126.0f, 16.0f);
        w.text_mode();
        w.color(255, 255, 255, 255);
        char text[64];
        if (game_fps < 0) {
            std::snprintf(text, sizeof(text), "Game --  |  Shown --");
        }
        else {
            std::snprintf(text, sizeof(text), "Game %d  |  Shown %d", game_fps, shown_fps);
        }
        render_strip(rdram, 0, text, -1, 1);
        w.strip(0, 8.0f, 3.5f);
        hook_into_list(w, found, sync_form);
    }
}

namespace {
    // The help line of Remap controls.
    std::string controls_help(int item) {
        const std::string ok = pad_last ? n64_pad.load() ? "A" : "Cross" : "Enter", reset = pad_last ? "Triangle" : "Delete";
        if (view == 0 && item >= 0 && item < pad_item_count) {
            const PadItem pad = pad_item(item);
            if (capture == 1) return std::string("Press a gamepad button to swap with ") + pad.name;
            if (!notice.empty()) return notice;
            const std::string press = std::string(pad.name) + ".   Left / Right: change";
            if (pad.source[0] == '@') return std::string(pad.name) + ".   Left / Right: swap the sticks, or turn this one off";
            const std::vector<int> actions = actions_of(pad.source);
            // "Fire mode" is short for this: say the rest here.
            if (actions.size() == 1 && actions[0] >= 10 && actions[0] <= 13) return press + ".   Fire mode: primary or secondary fire, and the sniper chicken's zoom";
            return press + "   " + ok + ": swap with a button you press";
        }
        if (view == 1 && capture == 2) return (item < 14 ? "Press the key or mouse button for " : "Press the key for ") + action_label(item);
        if (!notice.empty()) return notice;
        if (item == -1) return "Left / Right: Gamepad or Keyboard and mouse";
        if (view == 1 && item < 18) return ok + (item < 14 ? ": press a new key or mouse button for it" : ": press a new key for it");
        if (view == 1 && item < kb_rows) return "Left / Right: change" + (item < 18 + MouseLeft && !(pad_last && n64_pad.load()) ? "   " + reset + ": default" : std::string());
        return {};
    }

    // What is on screen now. Called with `lock` held.
    sp::menu::View make_view() {
        sp::menu::View out;
        out.page = page;
        out.pad = pad_last;
        out.n64 = n64_pad.load();
        if (page == 1) {
            out.tab = view;
            out.item = controls_item();
            out.capture = capture;
            out.layout = layout_name();   // the actions shown follow the game's own CONTROL TYPE (its Options screen)
            out.help = controls_help(out.item);
            if (view == 0) {
                for (int i = 0; i < pad_item_count; i++) out.values.push_back(pad_value_text(pad_item(i)));
            }
            else {
                for (int row = 0; row < kb_rows; row++) {
                    out.labels.push_back(row < 18 ? action_label(row) : std::string(mouse_labels[row - 18]));
                    out.values.push_back(capture == 2 && row == out.item ? "Press a key..." : kb_value_text(row));
                }
            }
            return out;
        }
        if (page == 2) {
            out.about = {
                std::string(sp::program_title) + " v" + version_text,
                "A static recompilation. No game data is included: it needs your own ROM of the game.",
                "This program: GNU GPL version 3, as it links N64ModernRuntime.",
                "Built on N64Recomp and RT64 (MIT), SDL 2 (zlib), the DirectX Shader Compiler, stb, xxHash and others.",
                "Full list and licence texts: the \"licenses\" folder next to the program.",
                "Gamepad picture: CC BY-SA, after Alphathon (Wikimedia Commons).",
                "South Park is a trademark of Comedy Central; this project is not affiliated.",
            };
            return out;
        }
        const int first = first_row(section);
        out.section = section;
        out.row = cursor - first;
        out.rail = rail;
        out.hover = hover;
        out.note = main_note;
        for (int row = first; row < first + row_count(section); row++) {
            sp::menu::RowView& to = out.rows.emplace_back();
            to.label = rows[row].label;
            to.value = value_text(row);
            to.help = rows[row].help;
            std::tie(to.at, to.count) = choice(row);
            if (row == RowVolume) to.at = sp::settings().volume;
            to.settable = rows[row].kind != Does;
            to.is_switch = rows[row].kind == Switch;
            to.is_bar = row == RowVolume;
            to.opens = row == RowControls || row == RowAbout;
            to.danger = row == RowQuit;
        }
        return out;
    }
}

sp::menu::Picture sp::menu::picture(std::vector<uint32_t>& pixels, int width, int height) {
    // Present thread only: what `pixels` holds.
    static View drawn;
    static std::vector<Hit> drawn_hits;
    static int drawn_w = 0, drawn_h = 0;
    static const bool no_draw = std::getenv("SP_MENU_NO_DRAW") != nullptr;   // test aid: a menu that cannot be drawn
    View now;
    uint32_t opening = 0;
    {
        std::lock_guard guard{ lock };
        const bool show = open_flag.load() && !no_draw;
        on_screen.store(show);
        if (!show) {
            return Picture::None;
        }
        now = make_view();
        opening = opens;
    }
    // Drawn without the lock: the window thread takes the next press meanwhile.
    const bool changed = drawn_w != width || drawn_h != height || !(now == drawn);
    if (changed) {
        const auto start = std::chrono::steady_clock::now();
        pixels.resize((size_t)width * height);
        render(now, pixels.data(), width, height, drawn_hits);
        static const bool debug = std::getenv("SP_MENU_DEBUG") != nullptr;
        if (debug) {
            fprintf(stderr, "[sp] menu picture %dx%d drawn in %.1f ms\n", width, height,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        }
        drawn = now;
        drawn_w = width;
        drawn_h = height;
    }
    std::lock_guard guard{ lock };
    hits = drawn_hits;
    hits_page = now.page;
    hits_part = now.page == 0 ? now.section : now.tab;
    drawn_for = opening;
    drawn_at.store(GetTickCount(), std::memory_order_relaxed);
    menu_draws.fetch_add(1, std::memory_order_relaxed);
    return changed ? Picture::New : Picture::Same;
}

void sp::menu::draw(uint8_t* rdram, uint32_t dl_address) {
    // open_flag is read under the lock press() changes it under, so an open cannot fall
    // between the check and the FPS counter's use of fps_restart.
    std::lock_guard guard{ lock };
    const bool open = open_flag.load(std::memory_order_relaxed);
    if (!open && sp::settings().fps_counter) {
        draw_fps_counter(rdram, dl_address);
        return;
    }
    fps_restart = true;
    if (!open && !on_screen.load()) {
        return;
    }
    // The held frame is drawn again: without the FPS counter its list may have from before.
    Found found;
    int budget = 60000;
    walk(rdram, dl_address, 0, found, budget);
    if (found.patched) {
        Writer w{ reinterpret_cast<uint32_t*>(rdram + list_phys), 1.0f };
        hook_into_list(w, found, !found.patched_branch);
    }
    const bool drawable = found.sync != nullptr || found.last_end != nullptr || found.patched;
    drawn_into.store(drawable ? found.cimg : 0, std::memory_order_relaxed);
}
