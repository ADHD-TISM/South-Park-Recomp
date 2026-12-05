// In-game settings menu. See sp_menu.h.
#include "sp_menu.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include <Windows.h>

#include "sp_game.h"
#include "sp_settings.h"

namespace {
    std::mutex lock;                 // guards everything below and sp::settings() while the menu edits it
    std::atomic_bool open_flag{ false };
    std::atomic<uint32_t> drawn_at{ 0 };
    std::atomic<uint32_t> drawn_into{ 0 };
    int cursor = 0;
    std::vector<std::string> changed_keys;

    enum Row { RowResume, RowControls, RowVolume, RowWindow, RowAspect, RowResolution, RowMsaa, RowFramerate, RowSticks, RowLook, RowFps, RowRumbleTest, RowQuit, RowCount };
    const char* const labels[RowCount] = {
        "Resume", "Controls...", "Volume", "Window mode", "Picture shape", "Render resolution", "Anti-aliasing",
        "Frame rate", "Gamepad sticks", "Look up and down", "FPS counter", "Test rumble", "Quit game",
    };
    int page = 0;   // 0 the settings rows, 1 the CONTROLS page

    std::string value_text(int row) {
        const sp::Settings& set = sp::settings();
        switch (row) {
        case RowVolume: return std::to_string(set.volume);
        case RowWindow: return set.fullscreen ? "Fullscreen" : "Window";
        case RowAspect: return set.aspect == "expand" ? "Widescreen" : "Original 4:3";
        case RowResolution: return set.resolution == "1x" ? "1x" : set.resolution == "2x" ? "2x" : "Match window";
        case RowMsaa: return set.msaa == 0 ? "Off" : std::to_string(set.msaa) + "x";
        case RowFramerate: return set.framerate == "display" ? "Match display" : "Original 30";
        case RowSticks:
            if (set.pad_stick != "auto" || set.pad_c_stick != "auto") return "Custom";
            return set.sticks == "n64" ? "N64 layout" : "Twin stick";
        case RowLook: return set.invert_look ? "Up looks up" : "Original";
        case RowFps: return set.fps_counter ? "On" : "Off";
        default: return {};
        }
    }

    void note_change(const char* key) {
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
            const char* const order[3] = { "auto", "1x", "2x" };
            int at = set.resolution == "1x" ? 1 : set.resolution == "2x" ? 2 : 0;
            set.resolution = order[(at + dir + 3) % 3];
            note_change("resolution");
            return true;
        }
        case RowMsaa: {
            const int order[4] = { 0, 2, 4, 8 };
            int at = set.msaa == 2 ? 1 : set.msaa == 4 ? 2 : set.msaa == 8 ? 3 : 0;
            set.msaa = order[(at + dir + 4) % 4];
            note_change("msaa");
            return true;
        }
        case RowFramerate:
            set.framerate = set.framerate == "display" ? "original" : "display";
            note_change("framerate");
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
            set.invert_look = !set.invert_look;
            note_change("invert_look");
            return true;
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

    const char* const action_labels[18] = {
        "N64 A", "N64 B", "Z", "Start", "L", "R", "C up", "C down", "C left", "C right",
        "D-pad up", "D-pad down", "D-pad left", "D-pad right", "Stick up", "Stick down", "Stick left", "Stick right",
    };

    // Gamepad picture items. source: the SDL control name, "@left" / "@right" for the sticks,
    // "" for a fixed control that is shown but cannot be changed. (ax, ay): the leader line's end
    // on the picture, in layout units (480 x 360).
    struct PadItem { const char* source; const char* name; bool right; float ax, ay; };
    const PadItem pad_items[] = {
        { "lefttrigger", "LT", false, 201, 103 },
        { "leftshoulder", "LB", false, 200, 113 },
        { "", "Back", false, 230, 136 },
        { "@left", "Left stick", false, 204, 140 },
        { "leftstick", "L3 (press)", false, 204, 149 },
        { "dpup", "D-pad up", false, 222, 158 },
        { "dpleft", "D-pad left", false, 215, 165 },
        { "dpright", "D-pad right", false, 229, 165 },
        { "dpdown", "D-pad down", false, 222, 172 },
        { "righttrigger", "RT", true, 279, 103 },
        { "rightshoulder", "RB", true, 280, 113 },
        { "start", "Start", true, 250, 136 },
        { "y", "Y", true, 278, 129 },
        { "x", "X", true, 267, 140 },
        { "b", "B", true, 289, 140 },
        { "a", "A", true, 278, 151 },
        { "@right", "Right stick", true, 258, 165 },
        { "rightstick", "R3 (press)", true, 258, 174 },
    };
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
    const char* const mouse_keys[3] = { "mouse_left", "mouse_middle", "mouse_right" };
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
        return std::string("pad_") + sp::action_names[action];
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
            std::string role = role_of(item.source + 1);
            return role == "aim" ? "Aim (N64 stick)" : role == "c" ? "Move (C buttons)" : "Nothing";
        }
        std::string out;
        for (int action : actions_of(item.source)) {
            out += (out.empty() ? "" : " + ") + std::string(action_labels[action]);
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
            if (action == sp::action_names[i]) return action_labels[i];
        }
        return "Nothing";
    }

    std::string kb_value_text(int row) {
        const sp::Settings& set = sp::settings();
        if (row < 18) {
            auto it = set.bindings.find(std::string("key_") + sp::action_names[row]);
            return pretty_keys(it != set.bindings.end() ? it->second : std::string());
        }
        switch (row - 18) {
        case MouseAim: return set.mouse ? "On (click to capture)" : "Off";
        case MouseSpeed: return std::to_string(set.mouse_sensitivity);
        case MouseUp: return set.mouse_invert_y ? "Looks down" : "Looks up";
        default: {
            auto it = set.bindings.find(mouse_keys[row - 18 - MouseLeft]);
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
            std::string& value = set.bindings[mouse_keys[row - MouseLeft]];
            int at = -1;
            for (int i = 0; i < 14; i++) {
                if (value == sp::action_names[i]) at = i;
            }
            int next = ((at + 1) + dir + 15) % 15 - 1;
            value = next < 0 ? "none" : sp::action_names[next];
            note_change(mouse_keys[row - MouseLeft]);
            break;
        }
        }
    }

    void reset_view() {
        sp::Settings& set = sp::settings();
        for (const auto& entry : sp::binding_defaults()) {
            const std::string& key = entry.first;
            bool mine = view == 0 ? key.rfind("pad_", 0) == 0 : (key.rfind("key_", 0) == 0 || key.rfind("mouse_", 0) == 0);
            if (mine && set.bindings[key] != entry.second) {
                set.bindings[key] = entry.second;
                note_change(key.c_str());
            }
        }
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
            view = 1 - view;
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

    void close_menu() {
        capture = 0;
        open_flag.store(false);
        if (!changed_keys.empty()) {
            std::string error;
            if (!sp::save_settings(changed_keys, error)) {
                // Keep the keys: the next close of the menu tries again.
                fprintf(stderr, "[sp] %s\n", error.c_str());
            }
            else {
                changed_keys.clear();
            }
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
        init_text();
        std::memset(text_bits, 0, strip_w * strip_h * 4);
        SelectObject(text_dc, fonts[font]);
        RECT box{ 0, 0, strip_w, strip_h };
        UINT format = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | (align < 0 ? DT_LEFT : align > 0 ? DT_RIGHT : DT_CENTER);
        DrawTextA(text_dc, text.c_str(), (int)text.size(), &box, format);
        GdiFlush();
        uint32_t base = strips_phys + (uint32_t)slot * strip_bytes;
        for (int i = 0; i < strip_w * strip_h; i += 2) {
            uint8_t hi = (uint8_t)((text_bits[i] >> 8) & 0xFF) >> 4;      // green channel
            uint8_t lo = (uint8_t)((text_bits[i + 1] >> 8) & 0xFF) >> 4;
            // RDRAM words are host-endian: N64 byte address a lives at a ^ 3.
            rdram[(base + i / 2) ^ 3] = (uint8_t)((hi << 4) | lo);
        }
    }

    // Width of `text` in strip texels (2 texels per layout unit).
    float text_width(const std::string& text, int font) {
        init_text();
        SelectObject(text_dc, fonts[font]);
        SIZE size{};
        GetTextExtentPoint32A(text_dc, text.c_str(), (int)text.size(), &size);
        return (float)size.cx;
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
        // Placement for rect, disc and line: layout x' = ox + x * k, y' = oy + y * k.
        float ox = 0.0f, oy = 0.0f, k = 1.0f;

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
            x0 = ox + x0 * k; x1 = ox + x1 * k;
            y0 = oy + y0 * k; y1 = oy + y1 * k;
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
        // A line `t` units thick, as rects stepped along its longer axis.
        void line(float x0, float y0, float x1, float y1, float t) {
            float dx = x1 - x0, dy = y1 - y0;
            bool flat = std::fabs(dx) >= std::fabs(dy);
            float minor = flat ? std::fabs(dy) : std::fabs(dx);
            int n = std::max(1, (int)std::ceil(minor / 0.8f));
            for (int i = 0; i < n; i++) {
                float a = (float)i / n, b = (float)(i + 1) / n;
                float xa = x0 + dx * a, ya = y0 + dy * a, xb = x0 + dx * b, yb = y0 + dy * b;
                if (flat) {
                    rect(std::min(xa, xb), (ya + yb) / 2 - t / 2, std::max(xa, xb) + 0.05f, (ya + yb) / 2 + t / 2);
                }
                else {
                    rect((xa + xb) / 2 - t / 2, std::min(ya, yb), (xa + xb) / 2 + t / 2, std::max(ya, yb) + 0.05f);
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

uint32_t sp::menu::last_draw_ms() {
    return drawn_at.load(std::memory_order_relaxed);
}

uint32_t sp::menu::last_target() {
    return drawn_into.load(std::memory_order_relaxed);
}

sp::menu::Result sp::menu::press(Key key) {
    std::lock_guard guard{ lock };
    if (!open_flag.load()) {
        if (key == Key::Toggle) {
            cursor = 0;
            page = 0;
            capture = 0;
            notice.clear();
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
    if (page == 1) {
        return controls_press(key);
    }
    switch (key) {
    case Key::Toggle:
    case Key::Back:
        close_menu();
        return Result::None;
    case Key::Up:
        cursor = (cursor + RowCount - 1) % RowCount;
        return Result::None;
    case Key::Down:
        cursor = (cursor + 1) % RowCount;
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
        if (cursor == RowRumbleTest) {
            return Result::RumbleTest;
        }
        if (cursor == RowQuit) {
            close_menu();
            return Result::Quit;
        }
        return step(cursor, 1) ? Result::Changed : Result::None;
    }
    return Result::None;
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
    if (capture != 0) {
        capture = 0;
        notice = "Nothing changed";
    }
}

sp::menu::Result sp::menu::capture_pad(const char* sdl_name) {
    std::lock_guard guard{ lock };
    if (capture != 1 || page != 1 || view != 0) {
        return Result::None;
    }
    capture = 0;
    const int item = controls_item();
    if (item < 0 || item >= pad_item_count || sdl_name == nullptr) {
        return Result::None;
    }
    const std::string pressed = sdl_name, mine = pad_items[item].source;
    if (pressed == "back" || pressed == "guide") {
        notice = "Back and Guide open this menu; they cannot be used";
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
    if (capture != 2 || page != 1 || view != 1) {
        return Result::None;
    }
    capture = 0;
    const int item = controls_item();
    if (item < 0 || item >= 18 || sdl_name == nullptr) {
        return Result::None;
    }
    std::string name = sdl_name;
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    if (name.empty() || name.find(',') != std::string::npos || name.find('#') != std::string::npos ||
        name == "escape" || name == "f11") {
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
        const std::string key = std::string("key_") + sp::action_names[i];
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
    notice = std::string(action_labels[item]) + ": " + pretty_keys(name);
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
        static int game_fps = 0, shown_fps = 0;
        const uint32_t now = GetTickCount();
        const uint32_t tasks = sp::gfx_tasks.load(std::memory_order_relaxed);
        const uint64_t pictures = sp::presented_pictures();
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
        w.cmd(0xED000000, (w.fx(480.0f) << 12) | w.fx(360.0f));
        w.fill_mode();
        w.color(0, 0, 0, 150);
        w.rect(4.0f, 3.0f, 126.0f, 16.0f);
        w.text_mode();
        w.color(255, 255, 255, 255);
        char text[64];
        std::snprintf(text, sizeof(text), "Game %d  |  Shown %d", game_fps, shown_fps);
        render_strip(rdram, 0, text, -1, 1);
        w.strip(0, 8.0f, 3.5f);
        hook_into_list(w, found, sync_form);
    }
}

namespace {
    // The gamepad picture (Xbox-style layout), from filled rects and discs. `selected` is the
    // pad_items index under the cursor, or -1. Called with `lock` held.
    void draw_gamepad(Writer& w, int selected) {
        auto body = [&](float g) {
            w.disc(198, 128, 12 + g);
            w.disc(282, 128, 12 + g);
            w.rect(198 - g, 116 - g, 282 + g, 150);
            w.rect(180 - g, 126, 300 + g, 172);
            w.disc(198, 176, 20 + g);
            w.disc(282, 176, 20 + g);
            w.rect(200, 150, 280, 184 + g);
        };
        auto is = [&](const char* source) {
            return selected >= 0 && std::strcmp(pad_items[selected].source, source) == 0;
        };
        auto pick = [&](const char* source, uint8_t r, uint8_t g, uint8_t b) {
            if (is(source)) w.color(255, 215, 40, 255);
            else w.color(r, g, b, 255);
        };
        w.fill_mode();
        // Triggers and bumpers sit behind the body's top edge.
        pick("lefttrigger", 120, 120, 132);
        w.rect(192, 97, 210, 112);
        pick("righttrigger", 120, 120, 132);
        w.rect(270, 97, 288, 112);
        pick("leftshoulder", 150, 150, 162);
        w.rect(186, 109, 216, 118);
        pick("rightshoulder", 150, 150, 162);
        w.rect(264, 109, 294, 118);
        w.color(190, 190, 205, 255);
        body(1.3f);
        w.color(58, 58, 70, 255);
        body(0.0f);

        // Sticks: a ring, highlighted when the stick or its press is selected.
        auto stick = [&](float x, float y, const char* role, const char* press) {
            if (is(role) || is(press)) w.color(255, 215, 40, 255);
            else w.color(25, 25, 30, 255);
            w.disc(x, y, 10);
            w.color(is(press) ? 255 : 95, is(press) ? 215 : 95, is(press) ? 40 : 108, 255);
            w.disc(x, y, 6.5f);
        };
        stick(204, 140, "@left", "leftstick");
        stick(258, 165, "@right", "rightstick");

        // D-pad: one arm per direction.
        w.color(25, 25, 30, 255);
        w.rect(217, 154, 227, 176);
        w.rect(211, 160, 233, 170);
        auto arm = [&](const char* source, float x0, float y0, float x1, float y1) {
            if (is(source)) {
                w.color(255, 215, 40, 255);
                w.rect(x0, y0, x1, y1);
            }
        };
        arm("dpup", 218.5f, 155.5f, 225.5f, 161.5f);
        arm("dpdown", 218.5f, 168.5f, 225.5f, 174.5f);
        arm("dpleft", 212.5f, 161.5f, 218.5f, 168.5f);
        arm("dpright", 225.5f, 161.5f, 231.5f, 168.5f);

        // Face buttons in their usual colours.
        auto face = [&](const char* source, float x, float y, uint8_t r, uint8_t g, uint8_t b) {
            if (is(source)) {
                w.color(255, 215, 40, 255);
                w.disc(x, y, 7.0f);
            }
            w.color(r, g, b, 255);
            w.disc(x, y, 5.2f);
        };
        face("y", 278, 129, 225, 190, 40);
        face("x", 267, 140, 50, 110, 220);
        face("b", 289, 140, 210, 55, 55);
        face("a", 278, 151, 70, 180, 70);

        // Back, Guide, Start.
        w.color(30, 30, 36, 255);
        w.rect(227, 134, 234, 138.5f);
        pick("start", 30, 30, 36);
        w.rect(246, 134, 253, 138.5f);
        w.color(150, 150, 165, 255);
        w.disc(240, 124, 4.5f);
    }

    // The CONTROLS page. Called with `lock` held; `slot` is the next free text strip.
    void draw_controls(uint8_t* rdram, Writer& w, int& slot) {
        const float left = 20.0f, right = 460.0f, top = 26.0f, bottom = 334.0f;
        const int item = controls_item();
        w.fill_mode();
        w.color(200, 170, 60, 255);
        w.rect(left - 2, top - 2, right + 2, bottom + 2);
        w.color(22, 22, 48, 255);
        w.rect(left, top, right, bottom);

        auto text = [&](const std::string& s, int align, int font, float x, float y) {
            if (slot >= max_strips) return;
            render_strip(rdram, slot, s, align, font);
            w.strip(slot++, x, y);
        };
        const float half = strip_w / 2.0f;   // a strip's width in layout units
        auto bar = [&](float x0, float y0, float x1, float y1) {
            w.fill_mode();
            w.color(200, 40, 40, 255);
            w.rect(x0, y0, x1, y1);
            w.text_mode();
        };

        // Title and the view switch.
        w.text_mode();
        w.color(255, 225, 70, 255);
        text("CONTROLS", 0, 0, 240.0f - strip_w / 4.0f, 30.0f);
        if (item == -1) bar(130, 48, 350, 63);
        w.text_mode();
        w.color(item == -1 ? 255 : 235, item == -1 ? 240 : 235, item == -1 ? 90 : 235, 255);
        text("Showing", -1, 1, 140, 50);
        w.color(item == -1 ? 255 : 90, item == -1 ? 240 : 230, item == -1 ? 90 : 240, 255);
        text(view == 0 ? "<  Gamepad  >" : "<  Keyboard and mouse  >", 1, 1, 340 - half, 50);

        std::string help;
        if (view == 0) {
            // The picture, drawn 1.45 times its design size around (240, 150); then the
            // leader lines from the labels to the controls; then the labels. Left column:
            // action at the frame edge, control name next to the picture; right column the
            // other way round.
            const float k = 1.45f, ox = 240.0f - 240.0f * k, oy = 150.0f - 140.0f * k;
            w.ox = ox; w.oy = oy; w.k = k;
            draw_gamepad(w, item >= 0 && item < pad_item_count ? item : -1);
            w.ox = 0.0f; w.oy = 0.0f; w.k = 1.0f;
            const float label_top = 80.0f, pitch = 18.0f;
            int left_n = 0, right_n = 0;
            float label_y[pad_item_count];
            for (int i = 0; i < pad_item_count; i++) {
                label_y[i] = label_top + (pad_items[i].right ? right_n++ : left_n++) * pitch;
            }
            w.fill_mode();
            for (int i = 0; i < pad_item_count; i++) {
                const PadItem& p = pad_items[i];
                if (i == item) w.color(255, 215, 40, 255);
                else w.color(130, 130, 160, 255);
                const float x0 = p.right ? 334.0f : 146.0f, y0 = label_y[i] + 6.0f;
                const float ax = ox + p.ax * k, ay = oy + p.ay * k;
                const float knee = p.right ? 326.0f : 154.0f;
                w.line(x0, y0, knee, y0, 0.8f);
                w.line(knee, y0, ax, ay, 0.8f);
                w.disc(ax, ay, 1.4f);
            }
            for (int i = 0; i < pad_item_count; i++) {
                const PadItem& p = pad_items[i];
                const bool sel = i == item;
                const float y = label_y[i];
                if (sel) {
                    bar(p.right ? 332.0f : 24.0f, y - 1.0f, p.right ? 456.0f : 148.0f, y + 13.0f);
                }
                w.text_mode();
                w.color(sel ? 255 : 165, sel ? 240 : 165, sel ? 90 : 185, 255);
                if (p.right) text(p.name, -1, 1, 338, y);
                else text(p.name, 1, 1, 142 - half, y);
                const bool fixed = p.source[0] == 0;
                if (sel) w.color(255, 240, 90, 255);
                else if (fixed) w.color(150, 150, 160, 255);
                else w.color(90, 230, 240, 255);
                // The space between the frame and the control's name, in texels (2 per unit).
                const float name_units = text_width(p.name, 1) / 2.0f;
                const float room = p.right ? (452.0f - (338.0f + name_units + 6.0f)) * 2.0f
                                           : ((142.0f - name_units - 6.0f) - 28.0f) * 2.0f;
                const std::string value = fit_text(pad_value_text(p), " + ", room);
                if (p.right) text(value, 1, 1, 452 - half, y);
                else text(value, -1, 1, 28, y);
            }
            if (capture == 1 && item >= 0 && item < pad_item_count) {
                help = std::string("Press a gamepad button to swap with ") + pad_items[item].name + "   (Back: cancel)";
            }
            else if (item >= 0 && item < pad_item_count && pad_items[item].source[0] == '@') {
                help = "Left / Right: aim, move or nothing";
            }
            else if (item >= 0 && item < pad_item_count) {
                help = "Left / Right: change    A: swap with a button you press";
            }
        }
        else {
            const float row_top = 70.0f, pitch = 14.6f;
            for (int row = 0; row < kb_rows; row++) {
                const bool sel = row == item;
                const bool right_col = row >= kb_rows / 2;
                const float x = right_col ? 244.0f : 26.0f, width = 210.0f;
                const float y = row_top + (right_col ? row - kb_rows / 2 : row) * pitch;
                if (sel) bar(x - 2, y - 0.5f, x + width + 2, y + 12.5f);
                w.text_mode();
                w.color(sel ? 255 : 235, sel ? 240 : 235, sel ? 90 : 235, 255);
                const char* label = row < 18 ? action_labels[row] : mouse_labels[row - 18];
                text(label, -1, 1, x + 4, y);
                if (!sel) w.color(90, 230, 240, 255);
                const float room = (width - 8.0f - text_width(label, 1) / 2.0f - 8.0f) * 2.0f;
                std::string value = (sel && capture == 2) ? "Press a key..." : fit_text(kb_value_text(row), ", ", room);
                text(value, 1, 1, x + width - 4 - half, y);
            }
            if (capture == 2 && item >= 0 && item < 18) {
                help = std::string("Press the key for ") + action_labels[item] + "   (Esc: cancel)";
            }
            else if (item >= 0 && item < 18) {
                help = "Enter / A: press a new key for it";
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
        w.text_mode();
        w.color(255, 225, 70, 255);
        if (!help.empty()) {
            centred(help, 254.0f);
        }
        const float reset_y = 274.0f, back_y = 292.0f;
        if (item == 1000) bar(150, reset_y - 1, 330, reset_y + 13);
        if (item == 1001) bar(150, back_y - 1, 330, back_y + 13);
        w.text_mode();
        w.color(item == 1000 ? 255 : 235, item == 1000 ? 240 : 235, item == 1000 ? 90 : 235, 255);
        text(view == 0 ? "Reset gamepad to defaults" : "Reset keyboard and mouse", 0, 1, 240.0f - half / 2.0f, reset_y);
        w.color(item == 1001 ? 255 : 235, item == 1001 ? 240 : 235, item == 1001 ? 90 : 235, 255);
        text("Back", 0, 1, 240.0f - half / 2.0f, back_y);
        w.color(170, 170, 190, 255);
        centred(view == 0 ? "The game's own menus always use A, B, Start, the D-pad and the sticks."
                          : "Click in the window to capture the mouse. Escape lets it go.", 314.0f);
    }
}

void sp::menu::draw(uint8_t* rdram, uint32_t dl_address) {
    if (!open_flag.load(std::memory_order_relaxed)) {
        std::lock_guard guard{ lock };
        if (sp::settings().fps_counter) {
            draw_fps_counter(rdram, dl_address);
        }
        return;
    }
    std::lock_guard guard{ lock };
    Found found;
    int budget = 60000;
    walk(rdram, dl_address, 0, found, budget);
    static int debug_lines = 0;
    static const bool debug = std::getenv("SP_MENU_DEBUG") != nullptr;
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
    drawn_into.store(found.cimg, std::memory_order_relaxed);
    Writer w{ reinterpret_cast<uint32_t*>(rdram + list_phys), (found.fb_width >= 160 ? (float)found.fb_width : 480.0f) / 480.0f };

    // One-cycle mode, blended, no depth, bilinear text; whole-screen scissor.
    w.cmd(0xE7000000, 0);
    w.cmd(0xEF000000 | 0x002CF0, 0x00504240);
    w.cmd(0xED000000, (w.fx(480.0f) << 12) | w.fx(360.0f));

    if (page == 1) {
        int slot = 0;
        draw_controls(rdram, w, slot);
        hook_into_list(w, found, sync_form);
        return;
    }

    const float left = 70.0f, right = 410.0f, top = 28.0f, bottom = 332.0f;
    const float row_top = 66.0f, row_pitch = 18.0f;
    w.fill_mode();
    w.color(200, 170, 60, 255);
    w.rect(left - 2, top - 2, right + 2, bottom + 2);
    w.color(22, 22, 48, 255);
    w.rect(left, top, right, bottom);
    w.color(200, 40, 40, 255);
    w.rect(left + 6, row_top + cursor * row_pitch - 3, right - 6, row_top + cursor * row_pitch + 15);

    int slot = 0;
    w.text_mode();
    render_strip(rdram, slot, "SETTINGS", 0, 0);
    w.color(255, 225, 70, 255);
    w.strip(slot++, 240.0f - strip_w / 4.0f, 40.0f);
    for (int row = 0; row < RowCount; row++) {
        float y = row_top + row * row_pitch;
        if (row == cursor) {
            w.color(255, 240, 90, 255);
        }
        else {
            w.color(235, 235, 235, 255);
        }
        render_strip(rdram, slot, labels[row], -1, 0);
        w.strip(slot++, left + 16, y);
        std::string value = value_text(row);
        if (!value.empty()) {
            if (row != cursor) {
                w.color(90, 230, 240, 255);
            }
            render_strip(rdram, slot, value, 1, 0);
            w.strip(slot, right - 16 - strip_w / 2.0f, y);
        }
        slot++;
    }
    w.color(170, 170, 190, 255);
    render_strip(rdram, slot, "Left / Right: change", -1, 1);
    w.strip(slot++, left + 16, 306.0f);
    render_strip(rdram, slot, "Esc / Back: close", 1, 1);
    w.strip(slot++, right - 16 - strip_w / 2.0f, 306.0f);

    hook_into_list(w, found, sync_form);
}
