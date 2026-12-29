// Draws the settings menu (sp_menu_view.h) into a picture the size of the window, on the processor:
// the same design as the Tenchu and WRC recomps' menus. sp_overlay.cpp puts it over the game.
#include "sp_menu_view.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#ifdef _WIN32
#include <Windows.h>
#else
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb/stb_truetype.h"
extern "C" const unsigned char sp_menu_font[] __attribute__((visibility("hidden")));   // sp_menu.cpp
#endif

#include "sp_game.h"

namespace {
    using namespace sp::menu;

    // ------------------------------------------------------------------ canvas
    // Positions are in units of 1/720 of the window's height (less in a narrow window), from the
    // corner of the centred content area.
    constexpr uint32_t rgb(uint32_t r, uint32_t g, uint32_t b) { return r | g << 8 | b << 16; }
    constexpr uint32_t c_text = rgb(214, 218, 226), c_dim = rgb(180, 186, 198), c_white = rgb(244, 245, 247),
        c_dark = rgb(16, 18, 24), c_off = rgb(89, 96, 110), c_panel = rgb(29, 34, 48), c_note = rgb(255, 200, 120),
        c_accent = rgb(64, 214, 190),       // this game's colour
        c_danger = rgb(255, 140, 130), c_danger_dark = rgb(176, 32, 40);
    constexpr float top = 140, row_pitch = 56, row_h = 52, rail_w = 56, sign_pitch = 66, gap = 24, bar_x = 226, bar_w = 110;

    uint32_t* px;
    int pw, ph;
    float unit, org_x, org_y, cw;           // pixels per unit; the content area's corner and width in units
    std::vector<Hit>* out_hits;

    void hit(Hit::Kind kind, float x, float y, float w, float h, int index) {
        const float sx = unit / pw, sy = unit / ph;
        out_hits->push_back({ kind, (org_x + x) * sx, (org_y + y) * sy, (org_x + x + w) * sx, (org_y + y + h) * sy, index });
    }

    void blend(uint32_t* d, uint32_t c, float cover) {
        const int a = (int)(cover * 255 + 0.5f);
        if (a <= 0) return;
        if (a >= 255) { *d = c | 0xff000000u; return; }
        const int keep = (int)(*d >> 24) * (255 - a) / 255, all = a + keep;
        uint32_t o = (uint32_t)all << 24;
        for (int s = 0; s < 24; s += 8) o |= (uint32_t)(((int)(c >> s & 255) * a + (int)(*d >> s & 255) * keep) / all) << s;
        *d = o;
    }

    // The pixels a shape can touch: x0..y1 in pixels, one more on each side.
    struct Box { int x0, y0, x1, y1; };
    Box box(float x0, float y0, float x1, float y1) {
        return { std::max((int)std::floor(x0) - 1, 0), std::max((int)std::floor(y0) - 1, 0),
                 std::min((int)std::ceil(x1) + 1, pw), std::min((int)std::ceil(y1) + 1, ph) };
    }

    // A rectangle with corners of radius r, filled, or only its edge (ring units thick).
    void rrect(float x, float y, float w, float h, float r, float ring, uint32_t c) {
        const float x0 = (org_x + x) * unit, y0 = (org_y + y) * unit, hw = w * unit / 2, hh = h * unit / 2, cx = x0 + hw, cy = y0 + hh;
        r *= unit;
        ring *= unit;
        const Box b = box(x0, y0, x0 + 2 * hw, y0 + 2 * hh);
        for (int j = b.y0; j < b.y1; j++) for (int i = b.x0; i < b.x1; i++) {
            const float qx = std::fabs(i + 0.5f - cx) - (hw - r), qy = std::fabs(j + 0.5f - cy) - (hh - r);
            const float ax = std::max(qx, 0.0f), ay = std::max(qy, 0.0f);
            float d = (ax > 0 && ay > 0 ? std::sqrt(ax * ax + ay * ay) : ax + ay) + std::min(std::max(qx, qy), 0.0f) - r;   // distance to the edge, negative inside
            if (ring > 0) d = std::fabs(d + ring / 2) - ring / 2;
            if (d < 0.5f) blend(&px[(size_t)j * pw + i], c, d < -0.5f ? 1 : 0.5f - d);
        }
    }
    void circle(float cx, float cy, float r, float ring, uint32_t c) { rrect(cx - r, cy - r, 2 * r, 2 * r, r, ring, c); }

    // A line with round ends.
    void line(float xa, float ya, float xb, float yb, float thick, uint32_t c) {
        const float ax = (org_x + xa) * unit, ay = (org_y + ya) * unit, bx = (org_x + xb) * unit, by = (org_y + yb) * unit, r = thick * unit / 2;
        const float vx = bx - ax, vy = by - ay, len = vx * vx + vy * vy;
        const Box b = box(std::min(ax, bx) - r, std::min(ay, by) - r, std::max(ax, bx) + r, std::max(ay, by) + r);
        for (int j = b.y0; j < b.y1; j++) for (int i = b.x0; i < b.x1; i++) {
            float qx = i + 0.5f - ax, qy = j + 0.5f - ay;
            const float t = len > 0 ? std::clamp((qx * vx + qy * vy) / len, 0.0f, 1.0f) : 0;
            qx -= vx * t;
            qy -= vy * t;
            const float d = std::sqrt(qx * qx + qy * qy) - r;
            if (d < 0.5f) blend(&px[(size_t)j * pw + i], c, d < -0.5f ? 1 : 0.5f - d);
        }
    }

    // ------------------------------------------------------------------ text
    enum Font { f_title, f_body, f_bold, f_small, f_count };
    constexpr struct { float size; bool semibold; } font_of[f_count] = { { 40, true }, { 23, false }, { 23, true }, { 18, false } };
    constexpr float line_h(Font f) { return font_of[f].size * 1.38f; }

    // One line of text as ink (0 to 255) in w x h pixels.
    struct Ink { int w = 0, h = 0; std::vector<uint8_t> at; };

#ifdef _WIN32
    HDC dc;
    HFONT fonts[f_count];
    float fonts_unit;

    bool pick(Font f) {
        if (dc == nullptr) {
            dc = CreateCompatibleDC(nullptr);
            if (dc == nullptr) return false;
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(255, 255, 255));
        }
        if (fonts_unit != unit) {
            SelectObject(dc, GetStockObject(SYSTEM_FONT));   // a font in use cannot be deleted
            for (int i = 0; i < f_count; i++) {
                if (fonts[i] != nullptr) DeleteObject(fonts[i]);
                fonts[i] = CreateFontW(-(int)(font_of[i].size * unit + 0.5f), 0, 0, 0, font_of[i].semibold ? FW_SEMIBOLD : FW_NORMAL, 0, 0, 0,
                    DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
            }
            fonts_unit = unit;
        }
        SelectObject(dc, fonts[f]);
        return true;
    }

    int width_px(Font f, const std::string& s) {
        SIZE size{};
        if (pick(f)) GetTextExtentPoint32A(dc, s.c_str(), (int)s.size(), &size);
        return size.cx;
    }

    Ink ink(Font f, const std::string& s) {
        Ink out;
        SIZE size{};
        if (!pick(f) || !GetTextExtentPoint32A(dc, s.c_str(), (int)s.size(), &size) || size.cx <= 0 || size.cy <= 0) return out;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = size.cx;
        info.bmiHeader.biHeight = -size.cy;   // top-down
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (bitmap == nullptr) return out;
        HGDIOBJ before = SelectObject(dc, bitmap);
        TextOutA(dc, 0, 0, s.c_str(), (int)s.size());
        GdiFlush();
        out.w = size.cx;
        out.h = size.cy;
        out.at.resize((size_t)out.w * out.h);
        for (size_t i = 0; i < out.at.size(); i++) out.at[i] = (uint8_t)(static_cast<uint32_t*>(bits)[i] >> 8);   // white on black: its green
        SelectObject(dc, before);
        DeleteObject(bitmap);
        return out;
    }
#else
    const stbtt_fontinfo& face() {
        static const stbtt_fontinfo info = [] {
            stbtt_fontinfo made{};
            stbtt_InitFont(&made, sp_menu_font, 0);
            return made;
        }();
        return info;
    }

    // Calls each(character, x) along the line; returns its width in pixels.
    template <class Each>
    float walk_text(Font f, const std::string& s, Each each) {
        const float scale = stbtt_ScaleForMappingEmToPixels(&face(), font_of[f].size * unit);
        float x = 0;
        for (size_t i = 0; i < s.size(); i++) {
            const int c = (unsigned char)s[i];
            each(c, x, scale);
            int advance = 0, bearing = 0;
            stbtt_GetCodepointHMetrics(&face(), c, &advance, &bearing);
            x += scale * (advance + (i + 1 < s.size() ? stbtt_GetCodepointKernAdvance(&face(), c, (unsigned char)s[i + 1]) : 0));
        }
        return x;
    }

    int width_px(Font f, const std::string& s) {
        return (int)std::ceil(walk_text(f, s, [](int, float, float) {}));
    }

    Ink ink(Font f, const std::string& s) {
        Ink out;
        int ascent = 0, descent = 0, line_gap = 0;
        stbtt_GetFontVMetrics(&face(), &ascent, &descent, &line_gap);
        const float scale = stbtt_ScaleForMappingEmToPixels(&face(), font_of[f].size * unit);
        out.w = width_px(f, s) + 1;
        out.h = (int)std::ceil((ascent - descent) * scale);
        out.at.resize((size_t)out.w * out.h);
        const int base = (int)std::lround(ascent * scale);
        walk_text(f, s, [&](int c, float x, float k) {
            const int left = (int)std::floor(x);
            int w = 0, h = 0, dx = 0, dy = 0;
            unsigned char* glyph = stbtt_GetCodepointBitmapSubpixel(&face(), k, k, x - left, 0.0f, c, &w, &h, &dx, &dy);
            for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
                const int tx = left + dx + i, ty = base + dy + j;
                if (tx >= 0 && tx < out.w && ty >= 0 && ty < out.h) {
                    uint8_t& to = out.at[(size_t)ty * out.w + tx];
                    to = std::max(to, glyph[j * w + i]);
                }
            }
            stbtt_FreeBitmap(glyph, nullptr);
        });
        return out;
    }
#endif

    float text_w(Font f, const std::string& s) { return width_px(f, s) / unit; }

    // One line in the box (x, y, w, h), in its middle; align: -1 left, 0 centre, 1 right. Cut with "..." if it is too wide.
    void text(Font f, std::string s, float x, float y, float w, float h, int align, uint32_t c) {
        if (text_w(f, s) > w + 1) {
            while (!s.empty() && text_w(f, s + "...") > w) s.pop_back();
            s += "...";
        }
        const Ink line = ink(f, s);
        const float room = w * unit - line.w;
        const int x0 = (int)std::lround((org_x + x) * unit + (align < 0 ? 0 : align > 0 ? room : room / 2)),
                  y0 = (int)std::lround((org_y + y) * unit + (h * unit - line.h) / 2);
        for (int j = 0; j < line.h; j++) for (int i = 0; i < line.w; i++) {
            const int dx = x0 + i, dy = y0 + j;
            const uint8_t cover = line.at[(size_t)j * line.w + i];
            if (cover != 0 && dx >= 0 && dy >= 0 && dx < pw && dy < ph) blend(&px[(size_t)dy * pw + dx], c, cover / 255.0f);
        }
    }

    std::vector<std::string> wrap(Font f, const std::string& s, float w) {
        std::vector<std::string> lines;
        std::string now;
        for (size_t at = 0; at < s.size();) {
            const size_t end = std::min(s.find(' ', at), s.size());
            const std::string word = s.substr(at, end - at);
            const std::string longer = now.empty() ? word : now + " " + word;
            if (!now.empty() && text_w(f, longer) > w) {
                lines.push_back(now);
                now = word;
            }
            else {
                now = longer;
            }
            at = end + 1;
        }
        if (!now.empty()) lines.push_back(now);
        return lines;
    }

    float paragraph(Font f, const std::vector<std::string>& lines, float x, float y, float w, uint32_t c) {
        for (const std::string& s : lines) {
            text(f, s, x, y, w, line_h(f), -1, c);
            y += line_h(f);
        }
        return y;
    }

    // `full` is a list joined by `sep`. If it is wider than w, keep the first names and say how many
    // more there are: "Left Shift, Right Shift +2".
    std::string fit_list(Font f, const std::string& full, const std::string& sep, float w) {
        std::string s = full;
        for (int left_out = 1; text_w(f, s) > w; left_out++) {
            size_t cut = std::string::npos, from = std::string::npos;
            for (int i = 0; i < left_out; i++) {
                cut = full.rfind(sep, from);
                if (cut == std::string::npos || cut == 0) return s;   // one name: text() cuts it
                from = cut - 1;
            }
            s = full.substr(0, cut) + " +" + std::to_string(left_out);
        }
        return s;
    }

    // ------------------------------------------------------------------ parts
    // The section's sign, about 28 units wide, around cx, cy.
    void sign(int section, float cx, float cy, uint32_t c) {
        switch (section) {
        case SectionGame:
            rrect(cx - 15, cy - 9, 30, 19, 8, 2.4f, c);
            line(cx - 8, cy, cx - 2, cy, 2.2f, c);
            line(cx - 5, cy - 3, cx - 5, cy + 3, 2.2f, c);
            circle(cx + 5, cy + 2, 1.8f, 0, c);
            circle(cx + 9, cy - 2, 1.8f, 0, c);
            break;
        case SectionDisplay:
            rrect(cx - 14, cy - 12, 28, 19, 3, 2.4f, c);
            line(cx, cy + 7, cx, cy + 12, 2.4f, c);
            line(cx - 6, cy + 12, cx + 6, cy + 12, 2.4f, c);
            break;
        case SectionSound: {
            const float len[5] = { 4, 9, 12, 7, 3 };
            for (int k = 0; k < 5; k++) line(cx - 12 + 6 * k, cy - len[k], cx - 12 + 6 * k, cy + len[k], 2.8f, c);
            break;
        }
        case SectionControls: {
            const float knob[3] = { 5, -5, 3 };
            for (int k = 0; k < 3; k++) {
                const float y = cy - 8 + 8 * k, kx = cx + knob[k];
                line(cx - 12, y, kx - 4, y, 2.2f, c);
                line(kx + 4, y, cx + 12, y, 2.2f, c);
                circle(kx, y, 3.6f, 2, c);
            }
            break;
        }
        default:
            circle(cx, cy, 13, 2.4f, c);
            text(f_bold, "?", cx - 13, cy - 14, 26, 27, 0, c);
            break;
        }
    }

    // A button's name for the bottom line: on a gamepad, an N64-style gamepad, the keyboard.
    const char* cap(const View& v, const char* pad, const char* n64, const char* key) { return !v.pad ? key : v.n64 ? n64 : pad; }

    // One hint of the bottom line: a key cap or a pad button's sign ("X" cross, "O" circle, "^" triangle; a letter key
    // never has these names here), then what it does. Returns where the next one starts.
    float hint(float x, const char* cap, const char* cap2, const char* what) {
        const float y = 655;
        for (const char* now : { cap, cap2 }) {
            if (now == nullptr) break;
            const float cx = x + 13, cy = y + 13;
            const std::string name = now;
            if (name == "X" || name == "O" || name == "^") {
                circle(cx, cy, 13, 1.6f, c_dim);
                if (name == "X") {
                    line(cx - 4.5f, cy - 4.5f, cx + 4.5f, cy + 4.5f, 2, c_white);
                    line(cx - 4.5f, cy + 4.5f, cx + 4.5f, cy - 4.5f, 2, c_white);
                }
                else if (name == "O") {
                    circle(cx, cy, 6, 2, c_white);
                }
                else {
                    line(cx, cy - 6.5f, cx - 6, cy + 4, 2, c_white);
                    line(cx, cy - 6.5f, cx + 6, cy + 4, 2, c_white);
                    line(cx - 6, cy + 4, cx + 6, cy + 4, 2, c_white);
                }
                x += 32;
            }
            else {
                const float w = std::max(text_w(f_small, name) + 16, 26.0f);
                rrect(x, y, w, 26, 6, 1.6f, c_dim);
                text(f_small, name, x, y, w, 25, 0, c_white);
                x += w + 6;
            }
        }
        const float w = text_w(f_small, what);
        text(f_small, what, x + 2, y, w, 25, -1, c_dim);
        return x + w + 28;
    }

    void arrow(float x, float cy, int dir, uint32_t c) {   // 6 units wide from x
        const float tip = dir > 0 ? x + 6 : x, back = dir > 0 ? x : x + 6;
        line(back, cy - 6, tip, cy, 2.2f, c);
        line(tip, cy, back, cy + 6, 2.2f, c);
    }

    // The right side of a row: a switch, or its value, between two arrows on the chosen row.
    void row_value(const RowView& row, int index, bool chosen, float right, float y, float room) {
        const uint32_t c = chosen ? c_dark : c_white;
        const float cy = y + row_h / 2;
        if (row.is_switch) {
            rrect(right - 46, cy - 13, 46, 26, 13, 0, row.at == 1 ? c_accent : c_off);
            circle(row.at == 1 ? right - 13 : right - 33, cy, 9, 0, rgb(255, 255, 255));
            return;
        }
        if (!row.settable) {
            if (row.opens) arrow(right - 9, cy, 1, c);
            else if (!row.value.empty()) text(f_body, row.value, right - room, y, room, row_h - 2, 1, c);
            return;
        }
        const float w = std::min(text_w(f_body, row.value), room - 44), x = right - (chosen ? 22 : 0) - w;
        text(f_body, row.value, x, y, w, row_h - 2, 1, c);
        if (chosen) {
            arrow(right - 9, cy, 1, c);
            arrow(x - 19, cy, -1, c);
            hit(Hit::Less, x - 32, y, 32, row_h, index);
        }
        if (row.is_bar) {
            const float bx = right - bar_x;   // a fixed place: the bar must not move with the number
            rrect(bx, cy - 3, bar_w, 6, 3, 0, c_off);
            if (row.at > 0) rrect(bx, cy - 3, bar_w * row.at / 100.0f, 6, 3, 0, c_accent);
            hit(Hit::Bar, bx, y, bar_w, row_h, index);
        }
    }

    const char* const section_name[SectionCount] = { "Game", "Display", "Sound", "Controls", "Help" };
    const char* const section_help[SectionCount] = {
        "Resume, resetting the settings and leaving the game.", "The window, and the sharpness, shape and speed of the picture.",
        "How loud the game is.", "How the sticks, the mouse and the buttons work.", "The log for problem reports, and the version.",
    };

    void draw_sections(const View& v) {
        const float side = cw >= 1000 ? 360.0f : 280.0f, rx = rail_w + gap, rw = cw - rx - side - gap, sx = cw - side, in = side - 48;
        for (int k = 0; k < SectionCount; k++) {
            const float y = top + sign_pitch * k;
            if (k == v.section) rrect(0, y, rail_w, rail_w, 16, 0, v.rail ? c_white : c_accent);
            else if (k == v.hover) rrect(0, y, rail_w, rail_w, 16, 0, c_off);
            sign(k, rail_w / 2, y + rail_w / 2, k == v.section ? c_dark : k == v.hover ? c_white : c_dim);
            hit(Hit::Sign, 0, y, rail_w, rail_w, k);
        }
        for (int i = 0; i < (int)v.rows.size(); i++) {
            const RowView& row = v.rows[i];
            const bool on = i == v.row && !v.rail;
            const float y = top + row_pitch * i;
            if (on) rrect(rx, y, rw, row_h, 14, 0, c_white);
            hit(Hit::Row, rx, y, rw, row_h, i);
            const Font f = on ? f_bold : f_body;
            const float lw = text_w(f, row.label) + 1;
            text(f, row.label, rx + 18, y, lw, row_h - 2, -1, row.danger ? on ? c_danger_dark : c_danger : on ? c_dark : c_text);
            row_value(row, i, on, rx + rw - 18, y, rw - 36 - lw - 10);
        }
        if (!v.note.empty()) text(f_small, v.note, rx, 612, cw - rx, 26, -1, c_note);

        const char* const back = cap(v, "O", "B", "Esc");
        if (v.rail) {   // what the section holds
            const auto help = wrap(f_small, section_help[v.section], in);
            rrect(sx, top, side, 126 + help.size() * line_h(f_small), 18, 0, c_panel);
            sign(v.section, sx + 39, top + 39, c_accent);
            text(f_bold, section_name[v.section], sx + 24, top + 68, in, 32, -1, c_white);
            paragraph(f_small, help, sx + 24, top + 102, in, c_text);
            const float x = hint(0, "Up", "Down", "Section");
            hint(hint(x, "Right", nullptr, "Open"), back, nullptr, "Resume");
            return;
        }
        // What the chosen row does.
        const RowView& row = v.rows[v.row];
        const auto name = wrap(f_bold, row.label, in), value = wrap(f_body, row.value, in), help = wrap(f_small, row.help, in);
        const int marks = row.settable && !row.is_bar ? row.count : 0;
        rrect(sx, top, side, 24 + 44 + name.size() * line_h(f_bold) + 6 + (value.empty() ? 0 : value.size() * line_h(f_body) + 6) +
            help.size() * line_h(f_small) + (marks ? 24 : 0) + 22, 18, 0, c_panel);
        sign(v.section, sx + 39, top + 39, c_accent);
        float y = paragraph(f_bold, name, sx + 24, top + 68, in, c_white) + 6;
        if (!value.empty()) y = paragraph(f_body, value, sx + 24, y, in, c_accent) + 6;
        y = paragraph(f_small, help, sx + 24, y, in, c_text) + 14;
        const float mark = marks ? std::min((in - 6 * (marks - 1)) / marks, 26.0f) : 0;
        for (int k = 0; k < marks; k++) rrect(sx + 24 + (mark + 6) * k, y, mark, 5, 2.5f, 0, k == row.at ? c_accent : c_off);

        float x = hint(0, cap(v, "L1", "L", "Q"), cap(v, "R1", "R", "E"), "Section");
        x = hint(x, cap(v, "X", "A", "Enter"), nullptr, "Select");
        x = hint(x, back, nullptr, v.section == SectionGame && v.row == 0 ? "Resume" : "Back");
        if (row.settable && !(v.pad && v.n64)) x = hint(x, v.pad ? "^" : "Del", nullptr, "Default");
        if (!row.settable || v.row == 0) hint(x, row.settable ? "Up" : "Left", nullptr, "Sections");
    }

    // ------------------------------------------------------------------ remap controls
    // The controller picture: src/sp_controller_art.inc (CC BY-SA, see art/README.md).
    namespace art {
#include "sp_controller_art.inc"

        // Premultiplied RGBA, unpacked once from the run-length coded RGBA 5551.
        const std::vector<float>& texels() {
            static const std::vector<float> out = [] {
                std::vector<float> made((size_t)art_w * art_h * 4);
                size_t at = 0;
                for (size_t i = 0; i + 1 < sizeof(art_runs) / sizeof(art_runs[0]); i += 2) {
                    const uint16_t t = art_runs[i + 1];
                    for (uint32_t n = 0; n < art_runs[i] && at + 4 <= made.size(); n++, at += 4) {
                        if ((t & 1) == 0) continue;
                        made[at] = (t >> 11 & 31) / 31.0f;
                        made[at + 1] = (t >> 6 & 31) / 31.0f;
                        made[at + 2] = (t >> 1 & 31) / 31.0f;
                        made[at + 3] = 1.0f;
                    }
                }
                return made;
            }();
            return out;
        }

        // The picture's crop of controller.svg (x 425..1575, y 108..815); placed by draw_pad.
        constexpr float crop_x = 425, crop_y = 108, crop_w = 1150, crop_h = 707;
        float x0, y0, k;   // units
        float x(float sx) { return x0 + (sx - crop_x) * k; }
        float y(float sy) { return y0 + (sy - crop_y) * k; }

        void draw() {
            const std::vector<float>& from = texels();
            const float left = (org_x + x0) * unit, up = (org_y + y0) * unit, w = crop_w * k * unit, h = crop_h * k * unit;
            const float step_x = art_w / w, step_y = art_h / h;
            const int n = step_x > 1.0f ? 2 : 1;   // drawn smaller: 2 x 2 samples a pixel
            const Box b = box(left, up, left + w, up + h);
            for (int j = b.y0; j < b.y1; j++) for (int i = b.x0; i < b.x1; i++) {
                float sum[4] = {};
                for (int s = 0; s < n * n; s++) {
                    const float u = (i + (s % n + 0.5f) / n - left) * step_x - 0.5f, v = (j + (s / n + 0.5f) / n - up) * step_y - 0.5f;
                    const int tx = (int)std::floor(u), ty = (int)std::floor(v);
                    for (int c = 0; c < 4; c++) {
                        const int cx = tx + (c & 1), cy = ty + (c >> 1);
                        if (cx < 0 || cy < 0 || cx >= art_w || cy >= art_h) continue;
                        const float part = ((c & 1) ? u - tx : 1 - (u - tx)) * ((c >> 1) ? v - ty : 1 - (v - ty));
                        for (int m = 0; m < 4; m++) sum[m] += part * from[((size_t)cy * art_w + cx) * 4 + m];
                    }
                }
                const float a = sum[3];
                if (a <= 0) continue;
                auto byte = [&](int m) { return (uint32_t)std::clamp((int)(sum[m] / a * 255 + 0.5f), 0, 255); };
                blend(&px[(size_t)j * pw + i], rgb(byte(0), byte(1), byte(2)), a / (n * n));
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
    void leader(float x0, float y0, float x1, float y1, float t, float own_x, float own_y, uint32_t c) {
        const int pieces = std::max(1, (int)std::ceil(std::hypot(x1 - x0, y1 - y0) / 2.0f));
        auto hidden = [&](float x, float y) {
            for (const Disc& d : occluders) {
                const float cx = art::x(d.sx), cy = art::y(d.sy), r = d.sr * art::k + 2.0f;
                if (std::fabs(cx - own_x) < 1.0f && std::fabs(cy - own_y) < 6.0f) continue;
                if ((x - cx) * (x - cx) + (y - cy) * (y - cy) < r * r) return true;
            }
            return false;
        };
        int start = -1;
        for (int i = 0; i <= pieces; i++) {
            const bool visible = i < pieces && !hidden(x0 + (x1 - x0) * (i + 0.5f) / pieces, y0 + (y1 - y0) * (i + 0.5f) / pieces);
            if (visible && start < 0) {
                start = i;
            }
            else if (!visible && start >= 0) {
                const float a = (float)start / pieces, b = (float)i / pieces;
                line(x0 + (x1 - x0) * a, y0 + (y1 - y0) * a, x0 + (x1 - x0) * b, y0 + (y1 - y0) * b, t, c);
                start = -1;
            }
        }
    }

    // The gamepad: its picture, a line from each action to its control, and a ring round the chosen one.
    void draw_pad(const View& v) {
        const float side = std::min(cw * 0.27f, 290.0f);                       // the width of a column of actions
        const float mid = std::min(cw - 2 * side - 40, 480.0f);                // of the picture
        const float x0 = (cw - mid) / 2 - 20 - side, pitch = 42, y0 = 142, h = 36;
        art::k = mid / art::crop_w;
        art::x0 = (cw - mid) / 2;
        art::y0 = y0 + pitch * 4.5f - art::crop_h * art::k / 2;
        art::draw();
        const PadItem* const items = v.n64 ? n64_pad_items : pad_items;
        float label_y[pad_item_count];
        int left_n = 0, right_n = 0;
        for (int i = 0; i < pad_item_count; i++) label_y[i] = y0 + pitch * (items[i].right ? right_n++ : left_n++);
        for (int pass = 0; pass < 2; pass++) {   // the chosen line last, on top
            for (int i = 0; i < pad_item_count; i++) {
                const bool on = i == v.item;
                if (on != (pass == 1)) continue;
                const PadItem& p = items[i];
                const uint32_t c = on ? c_accent : c_off;
                const float t = on ? 2.6f : 1.6f, lx = p.right ? cw - x0 - side - 2 : x0 + side + 2, ly = label_y[i] + h / 2;
                const float cx = art::x(p.sx), cy = art::y(p.sy), r = p.sr * art::k, knee = lx + (p.right ? -16 : 16);
                // Level from the label, then straight to the control's edge.
                const float dx = knee - cx, dy = ly - cy, len = std::hypot(dx, dy);
                line(lx, ly, knee, ly, t, c);
                leader(knee, ly, len > r ? cx + dx * r / len : cx, len > r ? cy + dy * r / len : cy, t, cx, cy, c);
                if (on) circle(cx, cy, r + 1.5f, 3, c);
            }
        }
        for (int i = 0; i < pad_item_count; i++) {
            const PadItem& p = items[i];
            const bool on = i == v.item, fixed = p.source[0] == 0;
            const float x = p.right ? cw - x0 - side : x0;
            if (on) rrect(x, label_y[i], side, h, 10, 0, c_white);
            text(f_small, fit_list(f_small, v.values[i], " + ", side - 24), x + 12, label_y[i], side - 24, h - 1, p.right ? -1 : 1,
                on ? v.capture ? c_danger_dark : c_dark : fixed ? c_off : c_white);
            if (!fixed) hit(Hit::Item, x, label_y[i], side, pitch, i);
        }
    }

    // The keyboard and the mouse: two columns, the mouse under its own heading.
    void draw_keys(const View& v) {
        const float col = (cw - 24) / 2, pitch = 35, h = 33, y0 = 128;
        const int count = (int)v.labels.size(), half = count / 2, mouse_first = 18;
        for (int i = 0; i < count; i++) {
            const bool right = i >= half, on = i == v.item;
            const float x = right ? col + 24 : 0, y = y0 + pitch * (right ? i - half + (i >= mouse_first) : i);
            if (i == mouse_first) text(f_small, "Mouse", x + 14, y - pitch, col - 28, h - 1, -1, c_accent);
            if (on) rrect(x, y, col, h, 10, 0, c_white);
            hit(Hit::Item, x, y, col, pitch, i);
            const float lw = text_w(f_small, v.labels[i]) + 1, room = col - 28 - lw - 8;
            text(f_small, v.labels[i], x + 14, y, lw, h - 1, -1, on ? c_dark : c_text);
            text(f_small, fit_list(f_small, v.values[i], ", ", room), x + 14 + lw + 8, y, room, h - 1, 1, on ? v.capture ? c_danger_dark : c_dark : c_white);
        }
    }

    void draw_remap(const View& v) {
        // The view switch, two segments at the top right.
        const float seg = std::min((cw - 400) / 2, 230.0f), sx = cw - 2 * seg, sy = 72, sh = 38;
        if (v.item == -1) rrect(sx - 4, sy - 4, 2 * seg + 8, sh + 8, 14, 2.4f, c_white);
        rrect(sx, sy, 2 * seg, sh, 10, 0, c_panel);
        rrect(sx + seg * v.tab, sy, seg, sh, 10, 0, c_accent);
        text(f_small, "Gamepad", sx, sy, seg, sh - 1, 0, v.tab == 0 ? c_dark : c_text);
        text(f_small, "Keyboard and mouse", sx + seg, sy, seg, sh - 1, 0, v.tab == 1 ? c_dark : c_text);
        hit(Hit::TabLeft, sx, sy, seg, sh, -1);
        hit(Hit::TabRight, sx + seg, sy, seg, sh, -1);

        if (v.tab == 0) draw_pad(v);
        else draw_keys(v);

        // Reset and Back.
        const float by = 588, bh = 34, back_w = 110, reset_w = 270, bx = cw - back_w - reset_w - 12;
        for (int item : { 1000, 1001 }) {
            const bool on = v.item == item;
            const float x = item == 1000 ? bx : cw - back_w, w = item == 1000 ? reset_w : back_w;
            rrect(x, by, w, bh, 10, 0, on ? c_white : c_panel);
            text(f_small, item == 1001 ? "Back" : v.tab == 0 ? "Reset gamepad" : "Reset keyboard and mouse", x, by, w, bh - 1, 0, on ? c_dark : c_accent);
            hit(Hit::Item, x, by, w, bh, item);
        }
        text(f_small, "Game layout: " + v.layout, 0, by, bx - 12, bh - 1, -1, c_dim);
        text(f_small, v.help, 0, 626, cw, 26, -1, v.capture ? c_accent : c_text);
        if (v.capture) {
            hint(0, v.pad ? "Select" : "Esc", nullptr, "Cancel");
            return;
        }
        float x = hint(0, cap(v, "X", "A", "Enter"), nullptr, "Select");
        x = hint(x, cap(v, "O", "B", "Esc"), nullptr, "Back");
        text(f_small, v.tab == 0 ? v.n64 ? "The game's own menus always use A, B, Start, the D-pad and the stick."
                               : "The game's own menus always use Cross, Circle, Start, the D-pad and the sticks."
                                 : "Click in the window to capture the mouse. Escape lets it go.", x, 655, cw - x, 25, -1, c_dim);
    }
}

void sp::menu::render(const View& v, uint32_t* pixels, int w, int h, std::vector<Hit>& hits) {
    px = pixels;
    pw = w;
    ph = h;
    out_hits = &hits;
    hits.clear();
    unit = std::min(h / 720.0f, w / 900.0f);
    cw = std::min(w / unit - 80, 1120.0f);
    org_x = (w / unit - cw) / 2;
    org_y = (h / unit - 720) / 2;
    std::fill_n(px, (size_t)w * h, rgb(11, 13, 18) | 200u << 24);   // the game shows through, dimmed

    text(f_small, sp::program_title, 0, 36, 500, 26, -1, c_dim);
    text(f_title, v.page == 1 ? "Remap controls" : v.page == 2 ? "About" : section_name[v.section], 0, 60, cw - 120, 56, -1, c_white);
    const float paused = cw - text_w(f_small, "Paused");
    text(f_small, "Paused", paused, 36, cw - paused, 26, -1, c_dim);
    line(paused - 18, 44, paused - 18, 55, 3, c_dim);
    line(paused - 11, 44, paused - 11, 55, 3, c_dim);
    if (v.page == 1) {
        draw_remap(v);
    }
    else if (v.page == 2) {
        for (size_t i = 0; i < v.about.size(); i++) {
            text(f_small, v.about[i], 0, 140 + 34 * (float)i, cw, 32, -1, i == 0 ? c_accent : c_text);
        }
        hint(0, cap(v, "O", "B", "Esc"), nullptr, "Back");
    }
    else {
        draw_sections(v);
    }
}
