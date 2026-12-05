// In-game settings menu. See sp_menu.h.
#include "sp_menu.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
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

    enum Row { RowResume, RowVolume, RowWindow, RowAspect, RowResolution, RowMsaa, RowFramerate, RowSticks, RowLook, RowFps, RowRumbleTest, RowQuit, RowCount };
    const char* const labels[RowCount] = {
        "Resume", "Volume", "Window mode", "Picture shape", "Render resolution", "Anti-aliasing",
        "Frame rate", "Gamepad sticks", "Look up and down", "FPS counter", "Test rumble", "Quit game",
    };

    std::string value_text(int row) {
        const sp::Settings& set = sp::settings();
        switch (row) {
        case RowVolume: return std::to_string(set.volume);
        case RowWindow: return set.fullscreen ? "Fullscreen" : "Window";
        case RowAspect: return set.aspect == "expand" ? "Widescreen" : "Original 4:3";
        case RowResolution: return set.resolution == "1x" ? "1x" : set.resolution == "2x" ? "2x" : "Match window";
        case RowMsaa: return set.msaa == 0 ? "Off" : std::to_string(set.msaa) + "x";
        case RowFramerate: return set.framerate == "display" ? "Match display" : "Original 30";
        case RowSticks: return set.sticks == "n64" ? "N64 layout" : "Twin stick";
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

    void close_menu() {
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
    constexpr int max_strips = 32;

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

        void cmd(uint32_t w0, uint32_t w1) {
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
            open_flag.store(true);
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

namespace {
    // End the port's list and hook it into the game's list: in place of the FullSync (draw,
    // sync, return to the list) or of the top-level EndDL (branch).
    void hook_into_list(Writer& w, Found& found, bool sync_form) {
        if (sync_form) {
            w.cmd(0xE9000000, 0);
            w.cmd(0xDF000000, 0);
            if (!found.patched) {
                found.sync[0] = 0xDE000000;
                found.sync[1] = 0x80000000u | list_phys;
            }
        }
        else {
            w.cmd(0xDF000000, 0);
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

    const float left = 70.0f, right = 410.0f, top = 28.0f, bottom = 332.0f;
    const float row_top = 68.0f, row_pitch = 19.5f;
    w.fill_mode();
    w.color(200, 170, 60, 255);
    w.rect(left - 2, top - 2, right + 2, bottom + 2);
    w.color(22, 22, 48, 255);
    w.rect(left, top, right, bottom);
    w.color(200, 40, 40, 255);
    w.rect(left + 6, row_top + cursor * row_pitch - 4, right - 6, row_top + cursor * row_pitch + 16);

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
