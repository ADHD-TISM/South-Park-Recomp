#ifndef SP_MENU_H
#define SP_MENU_H

#include <cstdint>
#include <string>
#include <vector>

// In-game settings menu, drawn over the game's picture.
// Open: Escape on the keyboard, Back (Select) or Guide on a gamepad.
// The menu is drawn with N64 display list commands appended to the game's own list, so it
// works with every graphics API and shows in screenshots. The game stands still while it is
// open: main.cpp holds back the retrace message, and the renderer draws the last frame again.
namespace sp {
    namespace menu {
        enum class Key { Toggle, Up, Down, Left, Right, Ok, Back };
        enum class Result { None, Changed, Quit, RumbleTest, CopyLog };

        // Window thread. Changed: a setting in sp::settings() changed and must be applied.
        Result press(Key key);
        // Opens the menu (if closed) on its settings rows with `note` on the footer until the
        // cursor moves: "Player 1's gamepad was disconnected." Window thread.
        void open_with_note(const std::string& note);
        bool is_open();

        // The CONTROLS page waits for a control to assign: 0 no, 1 a gamepad button,
        // 2 a keyboard key. While it waits, main.cpp passes the next press here (names as
        // SDL gives them) instead of moving the menu. Escape, Back or Guide cancels.
        int capturing();
        Result capture_pad(const char* sdl_name);
        Result capture_key(const char* sdl_name);
        void capture_cancel();
        // Turns a key name as settings.cfg holds it into a key code (0 = unknown), with the
        // aliases the game accepts, so the page compares keys, not spellings. Set by main.cpp.
        void set_key_resolver(int (*resolve)(const char* name));
        // The program's version (main.cpp's version_string), for the About page. Call at start.
        void set_version(const std::string& version);
        // A line for the More page's footer (the outcome of Copy log), until the cursor moves.
        void set_more_note(const std::string& note);
        // The monitors by name (main.cpp, at start), for the More page's Monitor row.
        void set_monitor_names(const std::vector<std::string>& names);
        // F11 and Alt+Enter: change the fullscreen setting under the menu's lock.
        void set_fullscreen(bool fullscreen);
        // GetTickCount() time of the last frame the menu was put into a display list; 0 = never.
        uint32_t last_draw_ms();
        // The colour image (frame buffer address) the last drawn menu went into; 0 = none.
        uint32_t last_target();

        // Render thread, before the display list at `dl_address` is processed.
        void draw(uint8_t* rdram, uint32_t dl_address);
    }
}

#endif
