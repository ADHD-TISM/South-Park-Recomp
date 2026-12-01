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

        // Render thread, before the display list at `dl_address` is processed.
        void draw(uint8_t* rdram, uint32_t dl_address);
    }
}

#endif
