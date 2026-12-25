// In-game settings menu. See sp_menu.h.
#include "sp_menu.h"

#include <algorithm>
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
#include <vector>

#ifdef _WIN32
#include <Windows.h>
#else
#include "sp_posix.h"
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb/stb_truetype.h"
// The menu's font, inside the program (SP_MENU_FONT: CMakeLists.txt).
__asm__(".pushsection .rodata\n.balign 16\nsp_menu_font:\n.incbin \"" SP_MENU_FONT "\"\n.byte 0\n.popsection\n");
extern "C" const unsigned char sp_menu_font[] __attribute__((visibility("hidden")));
#endif

#include "sp_game.h"
#include "sp_logpriv.h"
#include "sp_settings.h"

namespace {
    std::mutex lock;                 // guards everything below and sp::settings() while the menu edits it
    std::atomic_bool open_flag{ false };
    std::atomic_bool input_closed{ false };   // quitting (close_input)
    std::atomic<uint32_t> menu_draws{ 0 };    // menus put into a display list (draw_count())
    // The quit warning (open_quit_warning): kept on the footer while a drop is armed, also when
    // the cursor moves; gone once a setting changes (the next quit warns again) or the quit ends.
    std::string quit_note;
    std::atomic_bool scale_ready_flag{ true };   // see set_scale_ready
    uint32_t opens = 0;                         // see open_count, under lock
    uint32_t drawn_for = 0;                     // opens at the last draw, under lock
    std::atomic_bool menu_in_list{ false };     // the last display list drawn has the menu in it
    bool fps_restart = false;        // FPS counter: start a new window (menu opened, counter off)
    std::atomic<uint32_t> drawn_at{ 0 };
    std::atomic<uint32_t> drawn_into{ 0 };
    int cursor = 0;
    std::vector<std::string> changed_keys;

    enum Row { RowResume, RowControls, RowVolume, RowWindow, RowAspect, RowResolution, RowFilter, RowMsaa, RowFramerate, RowStyle, RowSticks, RowLook, RowTurnSpeed, RowLookSpeed, RowFps, RowMore, RowQuit, RowCount };
    const char* const labels[RowCount] = {
        "Resume", "Controls", "Volume", "Window mode", "Picture shape", "Render resolution", "Picture filter", "Anti-aliasing",
        "Frame rate", "Control style", "Gamepad sticks", "Look up and down", "Turn speed", "Look speed", "FPS counter", "More", "Quit game",
    };
    int page = 0;   // 0 the settings rows, 1 the CONTROLS page, 2 the More page, 3 About

    // What the mouse can point at: filled by each draw, for the page (and Controls view) it drew.
    struct Hit {
        float x0, y0, x1, y1;
        int index;             // the page's cursor value
        sp::menu::Key click;   // what a left click presses
    };
    std::vector<Hit> hits;
    int hits_page = -1, hits_view = -1;
    bool mouse_hints = false;   // the mouse was used last: the footer names clicks
    const char* const click_hint = "Click: next   Right click: previous";

    void hit(float x0, float y0, float x1, float y1, int index, sp::menu::Key click = sp::menu::Key::Ok) {
        hits.push_back({ x0, y0, x1, y1, index, click });
    }

    // The More page: rows that are used less often.
    enum MoreRow { MoreRumble, MoreDeadzone, MoreMonitor, MoreLogDetail, MoreCopyLog, MoreAbout, MoreBack, MoreCount };
    const char* const more_labels[MoreCount] = { "Test rumble", "Dead zone", "Monitor", "Log detail", "Copy log", "About", "Back" };
    std::string version_text = "?";   // main.cpp's version_string, for the About page (page 3)
    std::vector<std::string> monitors;   // by name, from main.cpp
    int mcursor = 0;
    std::string more_note;   // shown on the More page's footer until the cursor moves
    std::string main_note;   // shown on the settings rows' footer until the cursor moves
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

    std::string more_value(int row) {
        const sp::Settings& set = sp::settings();
        switch (row) {
        case MoreDeadzone: return std::to_string(set.deadzone) + " %";
        case MoreAbout: return ">";
        case MoreLogDetail: return set.log_verbose ? "Verbose" : "Normal";
        case MoreMonitor: {
            // settings.cfg values come back in lower case: show the monitor's own spelling.
            if (set.monitor == "primary") return "Primary";
            if (set.monitor == "auto") return "Auto (3440x1440)";
            for (const std::string& name : monitors) {
                if (lower_text(name) == lower_text(set.monitor)) return name;
            }
            return set.monitor;
        }
        default: return {};
        }
    }

    std::string value_text(int row) {
        const sp::Settings& set = sp::settings();
        switch (row) {
        case RowVolume: return std::to_string(set.volume);
        case RowWindow: return set.fullscreen ? "Fullscreen" : "Window";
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
            return set.sticks == "n64" ? "N64 layout" : "Twin stick";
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
            set.fullscreen = !set.fullscreen;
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
        default:
            return false;
        }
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

    // Gamepad picture items. source: the SDL control name, "@left" / "@right" for the sticks,
    // "" for a fixed control that is shown but cannot be changed. (sx, sy): the control's centre
    // on the picture and sr: the radius of its highlight ring, in art/controller.svg units
    // (src/sp_controller_art.inc is that picture, cropped; see art_layout below).
    // name: PlayStation names whatever pad is attached (the owner's DualShock plan): SDL's
    // a/b/x/y are the bottom/right/left/top face buttons, Cross/Circle/Square/Triangle.
    struct PadItem { const char* source; const char* name; bool right; float sx, sy, sr; };
    const PadItem pad_items[] = {
        { "lefttrigger", "L2", false, 675, 170, 42 },
        { "leftshoulder", "L1", false, 690, 258, 48 },
        { "", "Select", false, 875, 477, 38 },
        { "@left", "Left stick", false, 650, 515, 85 },
        { "leftstick", "L3 (press)", false, 650, 525, 70 },
        { "dpup", "D-pad up", false, 825, 600, 32 },
        { "dpleft", "D-pad left", false, 770, 650, 32 },
        { "dpright", "D-pad right", false, 880, 650, 32 },
        { "dpdown", "D-pad down", false, 825, 702, 32 },
        { "righttrigger", "R2", true, 1325, 170, 42 },
        { "rightshoulder", "R1", true, 1310, 258, 48 },
        { "y", "Triangle", true, 1359, 394, 48 },
        { "b", "Circle", true, 1448, 462, 48 },
        { "x", "Square", true, 1258, 472, 48 },
        { "start", "Start", true, 1131, 477, 38 },
        { "a", "Cross", true, 1353, 542, 48 },
        { "@right", "Right stick", true, 1163, 675, 85 },
        { "rightstick", "R3 (press)", true, 1163, 685, 70 },
    };
    // Where the picture goes on the page: the crop of controller.svg in the .inc (x 425..1575,
    // y 108..815) drawn 196 layout units wide with its left edge at x 142, centred on y 158.
    namespace art_layout {
        constexpr float crop_x = 425.0f, crop_y = 108.0f, crop_w = 1150.0f, crop_h = 707.0f;
        constexpr float x0 = 142.0f, width = 196.0f, k = width / crop_w;
        constexpr float y0 = 158.0f - crop_h * k / 2.0f;
        constexpr float x(float sx) { return x0 + (sx - crop_x) * k; }
        constexpr float y(float sy) { return y0 + (sy - crop_y) * k; }
    }
    constexpr int pad_item_count = (int)(sizeof(pad_items) / sizeof(pad_items[0]));
    // Selectable gamepad items (the fixed Back is skipped), in cursor order.
    std::vector<int> pad_selectable() {
        std::vector<int> out;
        for (int i = 0; i < pad_item_count; i++) {
            if (pad_items[i].source[0] != 0) {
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
        if (sp::resolved_pad_stick(set) == stick) return "aim";
        if (sp::resolved_pad_c_stick(set) == stick) return "c";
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
        for (int action : actions_of(item.source)) {
            // The D-pad's actions do not fit beside "D-pad right" in full: the keyboard view
            // has the long form (fire mode / zoom, with the direction).
            std::string label = action_label(action);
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
            const PadItem& pad = pad_items[item];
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
        // Short: the footer holds about 38 characters. The save is tried again on the next close.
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
            cursor = 0;
            capture = 0;
            notice.clear();
            fps_restart = true;
            page = 0;
            scale_ready_flag.store(sp::settings().resolution != "1x");   // only 1x changes scale for the menu
            opens++;
            open_flag.store(true);
        }
        // An open menu keeps its page (a control may be waiting to be set): the note shows on
        // the settings rows' footer.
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

    // The More page's keys. Back and the Back row return to the settings rows.
    sp::menu::Result more_press(sp::menu::Key key) {
        using sp::menu::Key;
        using sp::menu::Result;
        sp::Settings& set = sp::settings();
        switch (key) {
        case Key::Up:
        case Key::Down:
            mcursor = (mcursor + (key == Key::Up ? MoreCount - 1 : 1)) % MoreCount;
            more_note.clear();
            return Result::None;
        case Key::Back:
            page = 0;
            return Result::None;
        default:
            break;
        }
        const int dir = key == Key::Left ? -1 : 1;
        switch (mcursor) {
        case MoreRumble:
            return key == Key::Ok ? Result::RumbleTest : Result::None;
        case MoreCopyLog:
            return key == Key::Ok ? Result::CopyLog : Result::None;
        case MoreLogDetail:
            set.log_verbose = !set.log_verbose;
            note_change("log_level");
            return Result::Changed;
        case MoreAbout:
            if (key == Key::Ok) {
                page = 3;
            }
            return Result::None;
        case MoreDeadzone: {
            const int next = std::clamp(set.deadzone + dir * 5, 0, 50);
            if (next == set.deadzone) {
                return Result::None;
            }
            set.deadzone = next;
            note_change("deadzone");
            return Result::Changed;
        }
        case MoreMonitor: {
            // primary, auto, then each monitor by name. Saved with the other settings when the
            // menu closes; the window moves at the next start.
            std::vector<std::string> order = { "primary", "auto" };
            order.insert(order.end(), monitors.begin(), monitors.end());
            int at = 0;
            for (int i = 0; i < (int)order.size(); i++) {
                if (lower_text(order[i]) == lower_text(set.monitor)) at = i;
            }
            set.monitor = order[(at + dir + (int)order.size()) % (int)order.size()];
            note_change("monitor");
            more_note = "Used from the next start";
            return Result::None;
        }
        case MoreBack:
            if (key == Key::Ok) {
                page = 0;
            }
            return Result::None;
        default:
            return Result::None;
        }
    }

    // ------------------------------------------------------------------ drawing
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

    // Width of `text` in strip texels (2 texels per layout unit).
    float text_width(const std::string& text, int font) {
#ifndef _WIN32
        return std::ceil(draw_line(text, font, -1, nullptr));
#else
        init_text();
        SelectObject(text_dc, fonts[font]);
        SIZE size{};
        GetTextExtentPoint32A(text_dc, text.c_str(), (int)text.size(), &size);
        return (float)size.cx;
#endif
    }

    // `full` is a list joined by `sep`. If it is wider than `max_texels` (font 1), keep the first
    // names and say how many more there are: "Left Shift, Right Shift +2".
    std::string fit_text(const std::string& full, const std::string& sep, float max_texels) {
        max_texels = std::min(max_texels, (float)strip_w - 4.0f);
        if (text_width(full, 1) <= max_texels) {
            return full;
        }
        std::vector<std::string> parts;
        size_t begin = 0;
        while (true) {
            size_t end = full.find(sep, begin);
            parts.push_back(full.substr(begin, end == std::string::npos ? std::string::npos : end - begin));
            if (end == std::string::npos) break;
            begin = end + sep.size();
        }
        for (size_t n = parts.size() - 1; n >= 1; n--) {
            std::string out;
            for (size_t i = 0; i < n; i++) {
                out += (i ? sep : std::string()) + parts[i];
            }
            out += " +" + std::to_string(parts.size() - n);
            if (text_width(out, 1) <= max_texels) {
                return out;
            }
        }
        std::string out = parts[0];
        while (out.size() > 1 && text_width(out + "...", 1) > max_texels) {
            out.pop_back();
        }
        return out + "...";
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
        // A filled disc of horizontal slabs, about one layout unit tall each.
        void disc(float cx, float cy, float r) {
            int n = std::max(2, (int)(r * 2.0f / 1.2f + 0.5f));
            float h = r * 2.0f / n;
            for (int i = 0; i < n; i++) {
                float y = cy - r + h * (i + 0.5f);
                float half = std::sqrt(std::max(0.0f, r * r - (y - cy) * (y - cy)));
                rect(cx - half, cy - r + h * i, cx + half, cy - r + h * (i + 1) + 0.05f);
            }
        }
        // A line `t` units thick, as rects stepped along its longer axis. Each step moves half
        // the thickness across and overlaps its neighbours, so a slanted line has no gaps.
        void line(float x0, float y0, float x1, float y1, float t) {
            t = std::max(t, 1.1f / scale);   // at least one frame buffer pixel, or slabs round away
            float dx = x1 - x0, dy = y1 - y0;
            bool flat = std::fabs(dx) >= std::fabs(dy);
            float minor = flat ? std::fabs(dy) : std::fabs(dx);
            int n = std::max(1, (int)std::ceil(minor / (t * 0.5f)));
            const float pad = t * 0.5f;
            for (int i = 0; i < n; i++) {
                float a = (float)i / n, b = (float)(i + 1) / n;
                float xa = x0 + dx * a, ya = y0 + dy * a, xb = x0 + dx * b, yb = y0 + dy * b;
                if (flat) {
                    rect(std::min(xa, xb) - pad, (ya + yb) / 2 - t / 2, std::max(xa, xb) + pad, (ya + yb) / 2 + t / 2);
                }
                else {
                    rect((xa + xb) / 2 - t / 2, std::min(ya, yb) - pad, (xa + xb) / 2 + t / 2, std::max(ya, yb) + pad);
                }
            }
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

void sp::menu::set_fullscreen(bool fullscreen) {
    std::lock_guard guard{ lock };
    sp::settings().fullscreen = fullscreen;
}

bool sp::menu::is_open() {
    return open_flag.load(std::memory_order_relaxed);
}

void sp::menu::set_scale_ready() {
    scale_ready_flag.store(true);
}

bool sp::menu::scale_ready() {
    return scale_ready_flag.load();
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
    return menu_in_list.load() && !open_flag.load();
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
        capture = 0;
        notice.clear();
        fps_restart = true;
        scale_ready_flag.store(sp::settings().resolution != "1x");   // only 1x changes scale for the menu
        opens++;
        open_flag.store(true);
    }
    if (capture == 0) {
        page = 0;
    }
    cursor = RowQuit;   // quitting again from here confirms; Resume is a move away
    quit_note = note;
    main_note = note;
}

uint32_t sp::menu::draw_count() {
    return menu_draws.load(std::memory_order_relaxed);
}

// With `lock` held.
static uint32_t place_locked() {
    static uint32_t seen = 0, count = 0;
    const uint32_t now = open_flag.load() ? ((opens * 4 + page) * 2 + view) * 3 + capture + 1 : 0;
    if (now != seen) {
        seen = now;
        count++;   // back on the same page is another place
    }
    return now != 0 ? count : 0;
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
            cursor = 0;
            page = 0;
            capture = 0;
            notice.clear();
            main_note = !quit_note.empty() ? quit_note : save_pending ? save_note : std::string();
            fps_restart = true;
            scale_ready_flag.store(sp::settings().resolution != "1x");   // only 1x changes scale for the menu
            opens++;
            open_flag.store(true);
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
        return more_press(key);
    }
    if (page == 3) {
        if (key == Key::Ok || key == Key::Back) {
            page = 2;
        }
        return Result::None;
    }
    switch (key) {
    case Key::Toggle:
    case Key::Back:
        close_menu();
        return Result::None;
    case Key::Up:
        cursor = (cursor + RowCount - 1) % RowCount;
        main_note = kept_note();
        return Result::None;
    case Key::Down:
        cursor = (cursor + 1) % RowCount;
        main_note = kept_note();
        return Result::None;
    case Key::Left:
        return step(cursor, -1) ? Result::Changed : Result::None;
    case Key::Right:
        return step(cursor, 1) ? Result::Changed : Result::None;
    case Key::Ok:
        if (cursor == RowResume) {
            close_menu();
            return Result::None;
        }
        if (cursor == RowControls) {
            page = 1;
            ccursor = 0;
            view = 0;
            notice.clear();
            return Result::None;
        }
        if (cursor == RowMore) {
            page = 2;
            mcursor = 0;
            more_note.clear();
            return Result::None;
        }
        if (cursor == RowQuit) {
            // No save here: main.cpp's quit saves (or drops, when the player confirmed it).
            capture = 0;
            open_flag.store(false);
            return Result::Quit;
        }
        return step(cursor, 1) ? Result::Changed : Result::None;
    }
    return Result::None;
}

sp::menu::Result sp::menu::press(Key key) {
    std::lock_guard guard{ lock };
    mouse_hints = false;
    place_locked();   // two presses in one batch of events: the page between them counts
    return press_locked(key);
}

sp::menu::Result sp::menu::point(float x, float y, int click) {
    std::lock_guard guard{ lock };
    if (input_closed.load() || !open_flag.load() || capture != 0 || hits_page != page || (page == 1 && hits_view != view)) {
        return Result::None;
    }
    for (const Hit& h : hits) {
        if (x < h.x0 || x >= h.x1 || y < h.y0 || y >= h.y1) {
            continue;
        }
        mouse_hints = true;
        if (page == 0 && cursor != h.index) {
            cursor = h.index;
            main_note = kept_note();
        }
        else if (page == 1 && ccursor != h.index) {
            ccursor = h.index;
            notice.clear();
        }
        else if (page == 2 && mcursor != h.index) {
            mcursor = h.index;
            more_note.clear();
        }
        return click == 0 ? Result::None : press_locked(click > 0 ? h.click : Key::Left);
    }
    return Result::None;
}

bool sp::menu::on_number() {
    std::lock_guard guard{ lock };
    return page == 0 ? cursor == RowVolume || cursor == RowTurnSpeed || cursor == RowLookSpeed
         : page == 1 ? view == 1 && controls_item() == 18 + MouseSpeed
         : page == 2 && mcursor == MoreDeadzone;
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
static void open_locked(const std::string& note) {
    if (!open_flag.load()) {
        cursor = 0;
        capture = 0;
        notice.clear();
        fps_restart = true;
        page = 0;
        scale_ready_flag.store(sp::settings().resolution != "1x");   // only 1x changes scale for the menu
        opens++;
        open_flag.store(true);
    }
    else if (capture == 0) {
        page = 0;   // to the note; a control waiting to be set keeps its page
    }
    main_note = note;
}

void sp::menu::open_with_note(const std::string& note) {
    std::lock_guard guard{ lock };
    open_locked(note);
}

void sp::menu::ask_control_style() {
    std::lock_guard guard{ lock };
    open_locked(style_question);
    cursor = RowStyle;
    asking = true;
}

void sp::menu::set_version(const std::string& version) {
    std::lock_guard guard{ lock };
    version_text = version;
}

void sp::menu::set_more_note(const std::string& note) {
    std::lock_guard guard{ lock };
    more_note = note;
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
    const std::string pressed = sdl_name, mine = pad_items[item].source;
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
    for (const PadItem& other : pad_items) {
        if (other.source[0] != 0 && other.source[0] != '@' && pressed == other.source) pressed_name = other.name;
    }
    if (pressed_name == nullptr) {
        notice = "That button is not on the picture; nothing changed";
        return Result::None;
    }
    // Swap the two controls' actions, through a name no list holds.
    replace_source(mine, "\x01");
    replace_source(pressed, mine);
    replace_source("\x01", pressed);
    notice = std::string(pad_items[item].name) + " and " + pressed_name + " swapped";
    return Result::Changed;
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
    // The controller picture: src/sp_controller_art.inc (CC BY-SA, see art/README.md), unpacked
    // once into RDRAM above the text strips as RGBA 5551, art_w x art_h texels.
    namespace art {
#include "sp_controller_art.inc"
    }
    constexpr uint32_t art_phys = strips_phys + max_strips * strip_bytes;   // 0xC50000
    static_assert(art_phys + art::art_w * art::art_h * 2 <= 0x00F00000, "picture must stay below the game's texture list (sp_hooks.h)");
    bool art_unpacked = false;

    void unpack_art(uint8_t* rdram) {
        if (art_unpacked) {
            return;
        }
        uint32_t at = art_phys;
        const uint32_t end = art_phys + art::art_w * art::art_h * 2;
        for (size_t i = 0; i + 1 < sizeof(art::art_runs) / sizeof(art::art_runs[0]); i += 2) {
            for (uint32_t n = 0; n < art::art_runs[i] && at < end; n++, at += 2) {
                // RDRAM words are host-endian: the N64 halfword at a lives at a ^ 2.
                std::memcpy(rdram + (at ^ 2), &art::art_runs[i + 1], 2);
            }
        }
        art_unpacked = true;
    }

    // Draw the picture as texture rectangles of 64 x 32 texels (4 KB of TMEM each). Tiles
    // overlap by one texel, so bilinear filtering has its neighbour at every seam.
    void draw_art(Writer& w) {
        using namespace art_layout;
        const float texels_per_unit = art::art_w / width;
        const uint32_t address = 0x80000000u | art_phys;
        // Colour and alpha = texel 0: the outside has alpha 0, so the panel shows through.
        w.cmd(0xFCFFFFFF, 0xFFFCF279);
        for (int ty = 0; ty < art::art_h - 1; ty += 31) {
            for (int tx = 0; tx < art::art_w - 1; tx += 63) {
                const int lw = std::min(64, art::art_w - tx), lh = std::min(32, art::art_h - ty);
                const int dw = std::min(63, lw - 1), dh = std::min(31, lh - 1);   // drawn part
                w.cmd(0xFD100000 | (uint32_t)(art::art_w - 1), address);          // RGBA 16-bit image
                w.cmd(0xF5100000 | (16u << 9), 0x07000000);                        // load tile, 16 words a line
                w.cmd(0xE6000000, 0);
                w.cmd(0xF4000000 | ((uint32_t)(tx << 2) << 12) | (uint32_t)(ty << 2),
                      0x07000000 | ((uint32_t)((tx + lw - 1) << 2) << 12) | (uint32_t)((ty + lh - 1) << 2));
                w.cmd(0xE7000000, 0);
                w.cmd(0xF5100000 | (16u << 9), (2u << 18) | (2u << 8));            // tile 0: clamp
                w.cmd(0xF2000000 | ((uint32_t)(tx << 2) << 12) | (uint32_t)(ty << 2),
                      ((uint32_t)((tx + lw - 1) << 2) << 12) | (uint32_t)((ty + lh - 1) << 2));
                // Whole frame buffer pixels, and a step per tile that spans exactly the drawn
                // texels over them: the renderer rounds the rectangle to pixels, so one shared
                // step would make some tiles sample past their end and jump at the next seam.
                const int px0 = (int)std::lround((x0 + tx / texels_per_unit) * w.scale);
                const int py0 = (int)std::lround((y0 + ty / texels_per_unit) * w.scale);
                const int px1 = (int)std::lround((x0 + (tx + dw) / texels_per_unit) * w.scale);
                const int py1 = (int)std::lround((y0 + (ty + dh) / texels_per_unit) * w.scale);
                if (px1 <= px0 || py1 <= py0) {
                    continue;
                }
                const uint32_t dsdx = (uint32_t)std::clamp((int)std::lround(dw * 1024.0 / (px1 - px0)), 1, 0x7FFF);
                const uint32_t dtdy = (uint32_t)std::clamp((int)std::lround(dh * 1024.0 / (py1 - py0)), 1, 0x7FFF);
                auto q = [](int p) { return (uint32_t)std::clamp(p * 4, 0, 4095); };
                w.cmd(0xE4000000 | (q(px1) << 12) | q(py1), (q(px0) << 12) | q(py0));
                w.cmd(0xE1000000, ((uint32_t)(tx << 5) << 16) | (uint32_t)(ty << 5));
                w.cmd(0xF1000000, (dsdx << 16) | dtdy);
            }
        }
    }

    // Buttons a leader line passes behind (svg units: centre, radius): the face buttons, Back,
    // Guide, Start and the sticks. A line to one of them is not hidden by that one.
    struct Disc { float sx, sy, sr; };
    constexpr Disc occluders[] = {
        { 1359, 394, 48 }, { 1258, 472, 48 }, { 1448, 462, 48 }, { 1353, 542, 48 },
        { 875, 477, 38 }, { 1002, 475, 60 }, { 1131, 477, 38 }, { 650, 515, 85 }, { 1163, 675, 85 },
    };

    // A leader line from (x0, y0) to (x1, y1), left out where it crosses a button other than the
    // one at (own_x, own_y), so it reads as passing behind it.
    void leader(Writer& w, float x0, float y0, float x1, float y1, float t, float own_x, float own_y) {
        const float len = std::sqrt((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
        const int pieces = std::max(1, (int)std::ceil(len / 1.0f));
        auto hidden = [&](float x, float y) {
            for (const Disc& d : occluders) {
                const float cx = art_layout::x(d.sx), cy = art_layout::y(d.sy), r = d.sr * art_layout::k + 1.0f;
                if (std::fabs(cx - own_x) < 0.5f && std::fabs(cy - own_y) < 3.0f) continue;
                if ((x - cx) * (x - cx) + (y - cy) * (y - cy) < r * r) return true;
            }
            return false;
        };
        int run_start = -1;
        for (int i = 0; i <= pieces; i++) {
            const bool visible = i < pieces && !hidden(x0 + (x1 - x0) * (i + 0.5f) / pieces, y0 + (y1 - y0) * (i + 0.5f) / pieces);
            if (visible && run_start < 0) {
                run_start = i;
            }
            else if (!visible && run_start >= 0) {
                const float a = (float)run_start / pieces, b = (float)i / pieces;
                w.line(x0 + (x1 - x0) * a, y0 + (y1 - y0) * a, x0 + (x1 - x0) * b, y0 + (y1 - y0) * b, t);
                run_start = -1;
            }
        }
    }

    // ------------------------------------------------------------------ look
    // Flat dark panels with rounded corners, one blue accent, pill highlights.
    namespace look {
        struct Rgba { uint8_t r, g, b, a; };
        constexpr Rgba shadow{ 0, 0, 0, 120 };
        constexpr Rgba panel{ 24, 26, 36, 255 };   // opaque: the game's menus behind would show through
        constexpr Rgba divider{ 255, 255, 255, 22 };
        constexpr Rgba accent{ 64, 150, 255, 255 };
        constexpr Rgba accent_soft{ 64, 150, 255, 60 };
        constexpr Rgba chip{ 255, 255, 255, 20 };
        constexpr Rgba title{ 255, 255, 255, 255 };
        constexpr Rgba text{ 232, 235, 242, 255 };
        constexpr Rgba muted{ 150, 158, 176, 255 };
        constexpr Rgba faint{ 115, 122, 140, 255 };
        constexpr Rgba value{ 140, 192, 255, 255 };
        constexpr Rgba line{ 118, 126, 148, 255 };
    }
    void paint(Writer& w, look::Rgba c) {
        w.color(c.r, c.g, c.b, c.a);
    }

    // A filled rectangle with rounded corners of radius `r`, built from whole-pixel rows so
    // no two pieces overlap (overlaps would show through a see-through colour).
    void round_rect(Writer& w, float x0, float y0, float x1, float y1, float r) {
        const int px0 = (int)std::lround(x0 * w.scale), py0 = (int)std::lround(y0 * w.scale);
        const int px1 = (int)std::lround(x1 * w.scale), py1 = (int)std::lround(y1 * w.scale);
        const float rp = std::min({ r * w.scale, (px1 - px0) / 2.0f, (py1 - py0) / 2.0f });
        auto inset_at = [&](int row) {
            float dy = 0.0f;
            if (row + 0.5f < py0 + rp) dy = (py0 + rp) - (row + 0.5f);
            else if (row + 0.5f > py1 - rp) dy = (row + 0.5f) - (py1 - rp);
            if (dy <= 0.0f) return 0;
            return (int)std::lround(rp - std::sqrt(std::max(0.0f, rp * rp - dy * dy)));
        };
        auto px_rect = [&](int a, int b, int c, int d) {
            // Clip to the 10.2 coordinate range first, so a piece clipped away costs nothing.
            a = std::clamp(a, 0, 1023); c = std::clamp(c, 0, 1023);
            b = std::clamp(b, 0, 1023); d = std::clamp(d, 0, 1023);
            if (c > a && d > b) w.cmd(0xF6000000 | ((uint32_t)(c * 4) << 12) | (uint32_t)(d * 4), ((uint32_t)(a * 4) << 12) | (uint32_t)(b * 4));
        };
        int row = py0;
        while (row < py1) {
            const int inset = inset_at(row);
            int end = row + 1;
            while (end < py1 && inset_at(end) == inset) end++;
            px_rect(px0 + inset, row, px1 - inset, end);
            row = end;
        }
    }

    // The page's panel: a soft shadow, the panel, the title at the top left and a divider.
    void draw_panel(Writer& w, float x0, float y0, float x1, float y1) {
        w.fill_mode();
        paint(w, look::shadow);
        round_rect(w, x0 - 1, y0 + 2, x1 + 1, y1 + 4, 12);
        paint(w, look::panel);
        round_rect(w, x0, y0, x1, y1, 10);
        paint(w, look::divider);
        w.rect(x0 + 12, y0 + 28, x1 - 12, y0 + 28.8f);
    }

    // The highlight of the row under the cursor: a soft accent pill and a solid marker.
    void draw_focus(Writer& w, float x0, float y0, float x1, float y1) {
        w.fill_mode();
        paint(w, look::accent_soft);
        round_rect(w, x0, y0, x1, y1, 4);
        paint(w, look::accent);
        round_rect(w, x0 + 1.5f, y0 + 3, x0 + 4, y1 - 3, 1.2f);
    }

    // A ring `t` units thick of 32 straight pieces.
    void ring(Writer& w, float cx, float cy, float r, float t) {
        constexpr int pieces = 32;
        for (int i = 0; i < pieces; i++) {
            const float a = 6.2831853f * i / pieces, b = 6.2831853f * (i + 1) / pieces;
            w.line(cx + r * std::cos(a), cy + r * std::sin(a), cx + r * std::cos(b), cy + r * std::sin(b), t);
        }
    }

    // The About page: the program, its version and licences. Ok or Back returns to More (the
    // arrows do nothing: Back is the only item). Lines fit one strip each (font 1, 128 layout units). Called with `lock` held.
    void draw_about(uint8_t* rdram, Writer& w, int& slot) {
        const float left = 70.0f, right = 410.0f, top = 22.0f, bottom = 338.0f;
        draw_panel(w, left, top, right, bottom);
        auto text = [&](const std::string& s, int align, int font, float x, float y) {
            render_strip(rdram, slot, s, align, font);
            w.strip(slot++, x, y);
        };
        w.text_mode();
        paint(w, look::title);
        text("About", -1, 0, left + 14, top + 8);
        const std::string lines[] = {
            sp::program_title,
            "Static recompilation, v" + version_text,
            "",
            "No game data is included: it needs",
            "your own ROM of the game.",
            "This program: GNU GPL version 3,",
            "as it links N64ModernRuntime.",
            "Built on N64Recomp and RT64 (MIT),",
            "SDL 2 (zlib), the DirectX Shader",
            "Compiler, stb, xxHash and others.",
            "Full list and licence texts: the",
            "\"licenses\" folder next to the program.",
            "Gamepad picture: CC BY-SA, after",
            "Alphathon (Wikimedia Commons).",
            "South Park is a trademark of Comedy",
            "Central; this project is not affiliated.",
        };
        float y = 52.0f;
        for (size_t i = 0; i < sizeof lines / sizeof lines[0]; i++) {
            if (!lines[i].empty()) {
                // The program name in the title colour.
                paint(w, i == 0 ? look::title : look::text);
                text(lines[i], -1, 1, left + 18, y);
            }
            y += 14.0f;
        }
        draw_focus(w, left + 8, bottom - 50.2f, left + 120, bottom - 33.8f);
        hit(left + 8, bottom - 50.2f, left + 120, bottom - 33.8f, 0);
        w.text_mode();
        paint(w, look::title);
        text("Back", -1, 1, left + 18, bottom - 48);
        w.fill_mode();
        paint(w, look::divider);
        w.rect(left + 12, bottom - 30, right - 12, bottom - 29.2f);
        w.text_mode();
        paint(w, look::faint);
        text("Enter / Cross: back", -1, 1, left + 18, bottom - 23);
        text("Esc / Select: close", 1, 1, right - 18 - strip_w / 2.0f, bottom - 23);
    }

    // The More page: the same panel as the settings rows, with its own rows. Called with `lock` held.
    void draw_more(uint8_t* rdram, Writer& w, int& slot) {
        const float left = 70.0f, right = 410.0f, top = 22.0f, bottom = 338.0f;
        const float row_top = 56.0f, row_pitch = 15.6f;
        draw_panel(w, left, top, right, bottom);
        draw_focus(w, left + 8, row_top + mcursor * row_pitch - 2.2f, right - 8, row_top + mcursor * row_pitch + 14.2f);
        auto text = [&](const std::string& s, int align, int font, float x, float y) {
            render_strip(rdram, slot, s, align, font);
            w.strip(slot++, x, y);
        };
        w.text_mode();
        paint(w, look::title);
        text("More", -1, 0, left + 14, top + 8);
        for (int row = 0; row < MoreCount; row++) {
            const float y = row_top + row * row_pitch;
            const bool sel = row == mcursor;
            hit(left + 8, y - 1.4f, right - 8, y - 1.4f + row_pitch, row);
            paint(w, sel ? look::title : look::text);
            text(more_labels[row], -1, 1, left + 18, y);
            const std::string value = more_value(row);
            if (!value.empty()) {
                paint(w, sel ? look::title : look::value);
                text(value, 1, 1, right - 18 - strip_w / 2.0f, y);
            }
            else {
                slot++;
            }
        }
        w.fill_mode();
        paint(w, look::divider);
        w.rect(left + 12, bottom - 30, right - 12, bottom - 29.2f);
        w.text_mode();
        paint(w, look::faint);
        std::string hint = more_note;
        if (hint.empty()) {
            const bool changes = mcursor == MoreDeadzone || mcursor == MoreMonitor || mcursor == MoreLogDetail;
            hint = mouse_hints ? (changes ? click_hint : mcursor == MoreBack ? "Click: back" : "Click: do it")
                 : changes ? "Left / Right: change" : mcursor == MoreBack ? "Enter / Cross: back" : "Enter / Cross: do it";
        }
        text(hint, -1, 1, left + 18, bottom - 23);
        text("Esc / Select: close", 1, 1, right - 18 - strip_w / 2.0f, bottom - 23);
    }

    // The CONTROLS page. Called with `lock` held; `slot` is the next free text strip.
    void draw_controls(uint8_t* rdram, Writer& w, int& slot) {
        const float left = 20.0f, right = 460.0f, top = 22.0f, bottom = 338.0f;
        const int item = controls_item();
        draw_panel(w, left, top, right, bottom);

        auto text = [&](const std::string& s, int align, int font, float x, float y) {
            if (slot >= max_strips) return;
            render_strip(rdram, slot, s, align, font);
            w.strip(slot++, x, y);
        };
        const float half = strip_w / 2.0f;   // a strip's width in layout units
        auto bar = [&](float x0, float y0, float x1, float y1) {
            draw_focus(w, x0, y0, x1, y1);
            w.text_mode();
        };
        // Text centred on x (one strip).
        auto centre_text = [&](const std::string& s, float x, float y) {
            text(s, 0, 1, x - half / 2.0f, y);
        };

        // Title at the top left; the view switch at the top right as two segments.
        w.text_mode();
        paint(w, look::title);
        text("Controls", -1, 0, left + 14, top + 8);
        // The actions shown follow the game's own CONTROL TYPE (its Options screen).
        paint(w, look::faint);
        text(std::string("Game layout: ") + layout_name(), -1, 1, left + 76, top + 9);
        {
            const float sy0 = top + 6, sy1 = top + 22, sx0 = 262, smid = 322, sx1 = right - 12;
            hit(sx0, sy0, smid, sy1, 0, sp::menu::Key::Left);
            hit(smid, sy0, sx1, sy1, 0, sp::menu::Key::Right);
            w.fill_mode();
            if (item == -1) {
                // Focus: an accent outline round the switch.
                paint(w, look::accent);
                round_rect(w, sx0 - 1.5f, sy0 - 1.5f, sx1 + 1.5f, sy1 + 1.5f, 7.5f);
                paint(w, look::panel);
                round_rect(w, sx0 - 0.5f, sy0 - 0.5f, sx1 + 0.5f, sy1 + 0.5f, 6.5f);
            }
            paint(w, look::chip);
            round_rect(w, sx0, sy0, sx1, sy1, 6);
            paint(w, look::accent);
            if (view == 0) round_rect(w, sx0 + 1.5f, sy0 + 1.5f, smid, sy1 - 1.5f, 5);
            else round_rect(w, smid, sy0 + 1.5f, sx1 - 1.5f, sy1 - 1.5f, 5);
            w.text_mode();
            paint(w, view == 0 ? look::title : look::muted);
            centre_text("Gamepad", (sx0 + smid) / 2.0f, sy0 + 2);
            paint(w, view == 1 ? look::title : look::muted);
            centre_text("Keyboard and mouse", (smid + sx1) / 2.0f, sy0 + 2);
        }

        std::string help = item == -1 ? "Left / Right: Gamepad or Keyboard and mouse" : "";
        if (view == 0) {
            // The picture; then a line from each action to its control and a ring round
            // the selected one; then the actions, next to the picture.
            unpack_art(rdram);
            draw_art(w);
            const float label_top = 80.0f, pitch = 18.0f;
            int left_n = 0, right_n = 0;
            float label_y[pad_item_count];
            for (int i = 0; i < pad_item_count; i++) {
                label_y[i] = label_top + (pad_items[i].right ? right_n++ : left_n++) * pitch;
            }
            w.fill_mode();
            // Unselected lines first, so the selected one lies on top.
            for (int pass = 0; pass < 2; pass++) {
                for (int i = 0; i < pad_item_count; i++) {
                    const bool sel = i == item;
                    if (sel != (pass == 1)) continue;
                    const PadItem& p = pad_items[i];
                    paint(w, sel ? look::accent : look::line);
                    const float lx = p.right ? 339.0f : 141.0f, ly = label_y[i] + 6.0f;
                    const float cx = art_layout::x(p.sx), cy = art_layout::y(p.sy);
                    // Level from the label for 13 units, then straight to the control.
                    const float knee = p.right ? lx - 13.0f : lx + 13.0f;
                    // The line stops at the control's edge, so the control stays visible.
                    const float r = p.sr * art_layout::k;
                    const float ddx = knee - cx, ddy = ly - cy, len = std::sqrt(ddx * ddx + ddy * ddy);
                    const float ex = len > r ? cx + ddx * r / len : cx, ey = len > r ? cy + ddy * r / len : cy;
                    w.line(lx, ly, knee, ly, sel ? 1.2f : 0.8f);
                    leader(w, knee, ly, ex, ey, sel ? 1.2f : 0.8f, cx, cy);
                    if (sel) {
                        ring(w, cx, cy, r, 1.4f);
                    }
                }
            }
            const std::vector<int> selectable = pad_selectable();
            for (int i = 0; i < (int)selectable.size(); i++) {
                const bool on_right = pad_items[selectable[i]].right;
                const float y = label_y[selectable[i]] - 1.5f;
                hit(on_right ? 340.0f : 24.0f, y, on_right ? 456.0f : 140.0f, y + pitch, i + 1);
            }
            for (int i = 0; i < pad_item_count; i++) {
                const PadItem& p = pad_items[i];
                const bool sel = i == item;
                const float y = label_y[i];
                if (sel) {
                    bar(p.right ? 340.0f : 24.0f, y - 1.5f, p.right ? 456.0f : 140.0f, y + 13.5f);
                }
                w.text_mode();
                const bool fixed = p.source[0] == 0;
                paint(w, sel ? look::title : fixed ? look::faint : look::value);
                // The space between the frame and the picture, in texels (2 per unit).
                const std::string value = fit_text(pad_value_text(p), " + ", p.right ? (450.0f - 348.0f) * 2.0f : (136.0f - 32.0f) * 2.0f);
                if (p.right) text(value, -1, 1, 348, y);
                else text(value, 1, 1, 136 - half, y);
            }
            if (capture == 1 && item >= 0 && item < pad_item_count) {
                help = std::string("Press a gamepad button to swap with ") + pad_items[item].name + "   (Select: cancel)";
            }
            else if (item >= 0 && item < pad_item_count && pad_items[item].source[0] == '@') {
                help = "Left / Right: swap the sticks, or turn this one off";
            }
            else if (item >= 0 && item < pad_item_count && actions_of(pad_items[item].source).size() == 1 &&
                     actions_of(pad_items[item].source)[0] >= 10 && actions_of(pad_items[item].source)[0] <= 13) {
                // "Fire mode" is short for this: say the rest here.
                help = "Fire mode: primary or secondary fire; also zooms the sniper chicken";
            }
            else if (item >= 0 && item < pad_item_count) {
                help = "Left / Right: change    Cross: swap with a button you press";
            }
        }
        else {
            const float row_top = 67.0f, pitch = 14.0f;
            // Column headings: keys from the top, the mouse rows under their own heading.
            w.text_mode();
            paint(w, look::faint);
            text("Keyboard", -1, 1, 32, 52);
            text("Mouse", -1, 1, 250, row_top + (18 - kb_rows / 2) * pitch);
            for (int row = 0; row < kb_rows; row++) {
                const bool sel = row == item;
                const bool right_col = row >= kb_rows / 2;
                const float x = right_col ? 244.0f : 26.0f, width = 210.0f;
                // The mouse rows sit one row lower, under their own heading.
                const float y = row_top + (right_col ? row - kb_rows / 2 : row) * pitch + (row >= 18 ? pitch : 0.0f);
                hit(x - 2, y - 1.0f, x + width + 2, y - 1.0f + pitch, row + 1);
                if (sel) bar(x - 2, y - 1.5f, x + width + 2, y + 13.5f);
                w.text_mode();
                paint(w, sel ? look::title : look::text);
                const std::string label = row < 18 ? action_label(row) : std::string(mouse_labels[row - 18]);
                text(label, -1, 1, x + 6, y);
                paint(w, sel ? look::title : look::value);
                const float room = (width - 8.0f - text_width(label, 1) / 2.0f - 8.0f) * 2.0f;
                std::string value = (sel && capture == 2) ? "Press a key..." : fit_text(kb_value_text(row), ", ", room);
                text(value, 1, 1, x + width - 4 - half, y);
            }
            if (capture == 2 && item >= 0 && item < 18) {
                help = (item < 14 ? "Press the key or mouse button for " : "Press the key for ") + action_label(item) + "   (Esc: cancel)";
            }
            else if (item >= 0 && item < 18) {
                help = item < 14 ? "Enter / Cross: press a new key or mouse button for it" : "Enter / Cross: press a new key for it";
            }
            else if (item >= 18 && item < kb_rows) {
                help = "Left / Right: change";
            }
        }
        if (!notice.empty() && capture == 0) {
            help = notice;
        }

        // Help line, Reset and Back rows, the fixed-menu note.
        // A line longer than one strip is cut at spaces into strips laid side by side.
        auto centred = [&](const std::string& s, float y) {
            std::vector<std::string> chunks;
            std::vector<float> widths;
            std::string current;
            size_t at = 0;
            while (at <= s.size()) {
                size_t space = s.find(' ', at);
                std::string word = s.substr(at, space == std::string::npos ? std::string::npos : space - at + 1);
                if (!current.empty() && text_width(current + word, 1) > strip_w - 6) {
                    chunks.push_back(current);
                    current.clear();
                }
                current += word;
                if (space == std::string::npos) break;
                at = space + 1;
            }
            if (!current.empty()) chunks.push_back(current);
            float total = 0;
            for (const std::string& chunk : chunks) {
                widths.push_back(text_width(chunk, 1) / 2.0f);
                total += widths.back();
            }
            float x = 240.0f - total / 2.0f;
            for (size_t i = 0; i < chunks.size(); i++) {
                text(chunks[i], -1, 1, x, y);
                x += widths[i];
            }
        };
        // Help line: the accent colour while the page waits for a press.
        w.text_mode();
        paint(w, capture != 0 ? look::value : look::muted);
        if (!help.empty()) {
            centred(help, 254.0f);
        }
        // Reset and Back as two buttons; the one under the cursor is filled with the accent.
        auto button = [&](const char* label, float x0, float x1, bool focused) {
            const float y0 = 274.0f, y1 = 292.0f;
            w.fill_mode();
            paint(w, focused ? look::accent : look::chip);
            round_rect(w, x0, y0, x1, y1, 6);
            w.text_mode();
            paint(w, focused ? look::title : look::text);
            centre_text(label, (x0 + x1) / 2.0f, y0 + 3);
        };
        button(view == 0 ? "Reset gamepad" : "Reset keyboard and mouse", 115, 265, item == 1000);
        button("Back", 275, 365, item == 1001);
        hit(115, 274, 265, 292, controls_count() - 2);
        hit(275, 274, 365, 292, controls_count() - 1);
        // Footer: a divider and the fixed-menu note.
        w.fill_mode();
        paint(w, look::divider);
        w.rect(left + 12, bottom - 30, right - 12, bottom - 29.2f);
        w.text_mode();
        paint(w, look::faint);
        centred(view == 0 ? "The game's own menus always use Cross (A), Circle (B), Start, the D-pad and the sticks."
                          : "Click in the window to capture the mouse. Escape lets it go.", bottom - 23);
    }
}

void sp::menu::draw(uint8_t* rdram, uint32_t dl_address) {
    // open_flag is read under the lock press() changes it under, so an open cannot fall
    // between the check and the FPS counter's use of fps_restart.
    std::lock_guard guard{ lock };
    if (!open_flag.load(std::memory_order_relaxed)) {
        const bool erase = menu_in_list.exchange(false);
        if (sp::settings().fps_counter) {
            draw_fps_counter(rdram, dl_address);   // in the menu's place, if this list has it
        }
        else {
            fps_restart = true;
            Found found;
            int budget = 60000;
            if (erase && walk(rdram, dl_address, 0, found, budget) && found.patched) {
                Writer w{ reinterpret_cast<uint32_t*>(rdram + list_phys), 1.0f };
                hook_into_list(w, found, !found.patched_branch);   // an empty list in the menu's place
            }
        }
        return;
    }
    fps_restart = true;
    if (!scale_ready_flag.load()) {
        return;
    }
    Found found;
    int budget = 60000;
    walk(rdram, dl_address, 0, found, budget);
    static int debug_lines = 0;
    static const bool debug = std::getenv("SP_MENU_DEBUG") != nullptr;
    static const bool no_draw = std::getenv("SP_MENU_NO_DRAW") != nullptr;   // test aid: a menu that cannot be drawn
    if (no_draw) {
        return;
    }
    if (debug && debug_lines++ < 12) {
        fprintf(stderr, "[sp] menu draw: list %08X sync %d end %d patched %d branch %d width %u budget %d\n", dl_address,
            found.sync != nullptr, found.last_end != nullptr, (int)found.patched, (int)found.patched_branch, found.fb_width, budget);
    }
    if (found.sync == nullptr && found.last_end == nullptr && !found.patched) {
        return;
    }
    // A redraw of an already patched list: the command found tells which form was used.
    bool sync_form = found.patched ? !found.patched_branch : found.sync != nullptr;
    drawn_at.store(GetTickCount(), std::memory_order_relaxed);
    menu_draws.fetch_add(1, std::memory_order_relaxed);
    drawn_for = opens;
    menu_in_list.store(true);
    drawn_into.store(found.cimg, std::memory_order_relaxed);
    Writer w{ reinterpret_cast<uint32_t*>(rdram + list_phys), (found.fb_width >= 160 ? (float)found.fb_width : 480.0f) / 480.0f };

    // One-cycle mode, blended, no depth, bilinear text.
    w.cmd(0xE7000000, 0);
    w.cmd(0xEF000000 | 0x002CF0, 0x00504240);
    w.clip(16.0f, 16.0f, 464.0f, 346.0f);   // every page's panel and its shadow

    hits.clear();
    hits_page = page;
    hits_view = view;
    if (page == 1) {
        int slot = 0;
        draw_controls(rdram, w, slot);
        hook_into_list(w, found, sync_form);
        return;
    }
    if (page == 3) {
        int slot = 0;
        draw_about(rdram, w, slot);
        hook_into_list(w, found, sync_form);
        return;
    }
    if (page == 2) {
        int slot = 0;
        draw_more(rdram, w, slot);
        hook_into_list(w, found, sync_form);
        return;
    }

    const float left = 70.0f, right = 410.0f, top = 22.0f, bottom = 338.0f;
    const float row_top = 55.0f, row_pitch = 14.8f;   // 17 rows above the footer at 308
    draw_panel(w, left, top, right, bottom);
    draw_focus(w, left + 8, row_top + cursor * row_pitch - 1.4f, right - 8, row_top + cursor * row_pitch + 13.4f);

    int slot = 0;
    auto text = [&](const std::string& s, int align, int font, float x, float y) {
        render_strip(rdram, slot, s, align, font);
        w.strip(slot++, x, y);
    };
    w.text_mode();
    paint(w, look::title);
    text("Settings", -1, 0, left + 14, top + 8);
    for (int row = 0; row < RowCount; row++) {
        const float y = row_top + row * row_pitch;
        const bool sel = row == cursor;
        hit(left + 8, y - 1.4f, right - 8, y - 1.4f + row_pitch, row);
        // Quit in a soft red; the rest in the text colour; the row under the cursor in white.
        if (sel) paint(w, look::title);
        else if (row == RowQuit) w.color(255, 120, 120, 255);
        else paint(w, look::text);
        text(labels[row], -1, 1, left + 18, y);
        const bool opens_page = row == RowControls || row == RowMore;
        std::string value = opens_page ? std::string(">") : value_text(row);
        if (!value.empty()) {
            paint(w, sel ? look::title : opens_page ? look::muted : look::value);
            text(value, 1, 1, right - 18 - strip_w / 2.0f, y);
        }
        else {
            slot++;
        }
    }
    // Footer: a divider and the key hints.
    w.fill_mode();
    paint(w, look::divider);
    w.rect(left + 12, bottom - 30, right - 12, bottom - 29.2f);
    w.text_mode();
    paint(w, look::faint);
    if (!main_note.empty()) {
        w.color(255, 200, 120, 255);   // a warm colour: something happened
    }
    const bool does = cursor == RowResume || cursor == RowControls || cursor == RowMore || cursor == RowQuit;
    text(!main_note.empty() ? main_note : mouse_hints ? (does ? "Click: do it" : click_hint) : does ? "Enter / Cross: do it" : "Left / Right: change", -1, 1, left + 18, bottom - 23);
    paint(w, look::faint);
    text("Esc / Select: close", 1, 1, right - 18 - strip_w / 2.0f, bottom - 23);

    hook_into_list(w, found, sync_form);
}
