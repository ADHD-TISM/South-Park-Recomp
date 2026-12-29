#ifndef SP_MENU_VIEW_H
#define SP_MENU_VIEW_H

#include <cstdint>
#include <string>
#include <vector>

// What the settings menu shows (filled by sp_menu.cpp) and the function that draws it (sp_menu_draw.cpp).
namespace sp {
    namespace menu {
        enum Section { SectionGame, SectionDisplay, SectionSound, SectionControls, SectionHelp, SectionCount };

        // Gamepad picture items. source: the SDL control name, "@left" / "@right" for the sticks,
        // "" for a fixed control that is shown but cannot be changed. (sx, sy): the control's centre
        // on the picture and sr: the radius of its highlight ring, in art/controller.svg units
        // (src/sp_controller_art.inc is that picture, cropped; see `art` in sp_menu_draw.cpp).
        // name: PlayStation names whatever pad is attached (the owner's DualShock plan): SDL's
        // a/b/x/y are the bottom/right/left/top face buttons, Cross/Circle/Square/Triangle.
        struct PadItem { const char* source; const char* name; bool right; float sx, sy, sr; };
        inline constexpr PadItem pad_items[] = {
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
        inline constexpr int pad_item_count = (int)(sizeof(pad_items) / sizeof(pad_items[0]));
        // The same for an N64-style gamepad: B where it is on an N64 pad, the C buttons round the right stick.
        // source: as SDL names it (sp::n64_pad_name gives the name in the pad_* lists); "c_...": a C button.
        inline constexpr PadItem n64_pad_items[] = {
            { "lefttrigger", "Z", false, 675, 170, 42 },
            { "leftshoulder", "L", false, 690, 258, 48 },
            { "", "Select", false, 875, 477, 38 },
            { "@left", "Stick", false, 650, 515, 85 },
            { "leftstick", "Stick (press)", false, 650, 525, 70 },
            { "dpup", "D-pad up", false, 825, 600, 32 },
            { "dpleft", "D-pad left", false, 770, 650, 32 },
            { "dpright", "D-pad right", false, 880, 650, 32 },
            { "dpdown", "D-pad down", false, 825, 702, 32 },
            { "righttrigger", "ZR", true, 1325, 170, 42 },
            { "rightshoulder", "R", true, 1310, 258, 48 },
            { "b", "B", true, 1258, 472, 48 },
            { "start", "Start", true, 1131, 477, 38 },
            { "a", "A", true, 1353, 542, 48 },
            { "c_up", "C up", true, 1163, 630, 26 },
            { "c_right", "C right", true, 1208, 675, 26 },
            { "c_left", "C left", true, 1118, 675, 26 },
            { "c_down", "C down", true, 1163, 720, 26 },
        };
        static_assert(sizeof(n64_pad_items) == sizeof(pad_items));

        struct RowView {
            std::string label, value, help;
            int at = -1, count = 0;     // the value's place among its choices, for the marks in the panel
            bool settable = false;      // Left / Right change it, Triangle / Delete sets its default
            bool is_switch = false, is_bar = false, opens = false, danger = false;
            bool operator==(const RowView&) const = default;
        };

        struct View {
            int page = 0;               // 0 the sections, 1 remap controls, 2 about
            bool pad = false;           // a gamepad was used last: the bottom line names its buttons
            // Page 0.
            int section = 0, row = 0;   // row: within the section
            bool rail = false;          // the choice is on the section signs
            int hover = -1;             // the sign under the mouse
            std::vector<RowView> rows;
            std::string note;
            // Page 1. item: -1 the view switch, 0.. a control, 1000 Reset, 1001 Back.
            bool n64 = false;           // the gamepad is an N64-style one: n64_pad_items
            int tab = 0, item = 0;      // tab: 0 gamepad, 1 keyboard and mouse
            int capture = 0;
            std::string layout, help;
            std::vector<std::string> labels, values;   // by item; the gamepad has no labels
            // Page 2.
            std::vector<std::string> about;
            bool operator==(const View&) const = default;
        };

        // What the mouse can point at, as parts (0 to 1) of the window.
        struct Hit {
            enum Kind { Row, Less, Bar, Sign, TabLeft, TabRight, Item } kind;
            float x0, y0, x1, y1;
            int index;                  // Row, Less, Bar: row within the section; Sign: section; Item: as View::item
        };

        // Draws `view` into w x h pixels, top row first, bytes R G B A, alpha not multiplied in.
        // `hits` gets the parts the mouse can point at; the last that matches counts. One thread only.
        void render(const View& view, uint32_t* pixels, int w, int h, std::vector<Hit>& hits);
    }
}

#endif
