#ifndef SP_MENU_H
#define SP_MENU_H

#include <cstdint>

// In-game settings menu, drawn over the game's picture.
// Open: Escape on the keyboard, Back (Select) or Guide on a gamepad.
// The menu is drawn with N64 display list commands appended to the game's own list, so it
// works with every graphics API and shows in screenshots. The game stands still while it is
// open: main.cpp holds back the retrace message, and the renderer draws the last frame again.
namespace sp {
    namespace menu {
        enum class Key { Toggle, Up, Down, Left, Right, Ok, Back };
        enum class Result { None, Changed, Quit, RumbleTest };

        // Window thread. Changed: a setting in sp::settings() changed and must be applied.
        Result press(Key key);
        bool is_open();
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
