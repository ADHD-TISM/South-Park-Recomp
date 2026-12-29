#ifndef SP_MENU_H
#define SP_MENU_H

#include <cstdint>
#include <string>
#include <vector>

// In-game settings menu, drawn over the game's picture.
// Open: Escape on the keyboard, Back (Select) or Guide on a gamepad.
// The menu fills the window over the dimmed game: sp_menu_draw.cpp draws it on the processor and
// sp_overlay.cpp puts it on every picture shown. The game stands still while it is open:
// main.cpp holds back the retrace message, and the renderer draws the last frame again.
namespace sp {
    namespace menu {
        // Prev, Next: the section before or after. Default: the chosen setting's default.
        enum class Key { Toggle, Up, Down, Left, Right, Ok, Back, Prev, Next, Default };
        enum class Result { None, Changed, Quit, RumbleTest, CopyLog };

        // Window thread. Changed: a setting in sp::settings() changed and must be applied.
        // device: 1 the keyboard, 2 and up a gamepad (the menu names its buttons), 0 neither.
        Result press(Key key, int device = 0);
        Result wheel(bool up);
        // The mouse over the open menu, as parts (0 to 1) of the window. click: 0 moved (selects the row
        // under it), 1 left click (the next value, or does it), -1 right click (the value before). Window thread.
        Result point(float x, float y, int click);
        // True while the chosen row is a number: only there does a held Left / Right repeat.
        bool on_number();
        // Changes whenever the menu opens, closes, turns to another page, section or tab, goes to or from
        // the section signs, asks for a second press, or starts or ends a wait for a control; 0 = closed. Window thread.
        uint32_t place();
        // Once after an update, for a settings file from before Modern: opens the menu on Control
        // style. The answer is a chosen style, or the menu closed after it was on screen. Window thread.
        void ask_control_style();
        // The menu could not be drawn: a question still open goes away, unanswered.
        void close_unseen_question();
        // Opens the menu (if closed) on its settings rows with `note` under them until the
        // cursor moves: "Player 1's gamepad was disconnected." Window thread.
        void open_with_note(const std::string& note);
        // The note under the settings rows, only if the menu is open (checked under its lock).
        void note_if_open(const std::string& note);
        // A settings save the menu could not make because settings.cfg is in use: tried again every
        // 250 ms for 5 s while the menu is closed (other failures wait for the next close). Window
        // thread, every pass.
        void retry_settings_save();
        // True while menu changes are not saved and no background try is left (for the window title).
        bool settings_unsaved();
        // How many settings the menu has changed this run (each step counts). Window thread.
        uint32_t setting_change_count();
        // At quit: one last save of anything not saved yet, by the saver thread: up to 5 s for the
        // lock, 7 s in all. False if it failed or the disk did not answer: the caller keeps the game
        // open and says so.
        bool flush_settings();
        // At quit, when the player confirmed it: the unsaved changes are dropped, with no file I/O.
        void drop_settings();
        // The quit goes ahead: from now on the menu takes no input (press and the capture calls
        // do nothing), so no setting changes after the last save. Window thread.
        void close_input();
        // The quit warning: opens the menu on Exit game, pressed once already, and keeps
        // the note there while the cursor moves (until a setting changes). Window thread.
        void open_quit_warning(const std::string& note);
        // How many times the open menu has been put on a picture (for the quit warning:
        // a drop is confirmed only once the warning has been drawn).
        uint32_t draw_count();
        // After the game's loop ended: stops the saver thread (waiting up to 7 s for a save still
        // running). False if one is still running: the caller ends the process at once.
        bool stop_saver();
        bool is_open();

        // The CONTROLS page waits for a control to assign: 0 no, 1 a gamepad button,
        // 2 a keyboard key or mouse button. While it waits, main.cpp passes the next press here (names as
        // SDL gives them) instead of moving the menu. Escape, Back or Guide cancels.
        int capturing();
        Result capture_pad(const char* sdl_name);   // of an N64-style gamepad: its name in the pad_* lists (sp::n64_pad_name)
        Result capture_key(const char* sdl_name);
        // A mouse button pressed while the page waits for a key: 0 left, 1 middle, 2 right.
        Result capture_mouse(int button);
        void capture_cancel();
        // Player 1's gamepad is an N64-style one: Remap controls shows its buttons.
        void set_n64_pad(bool n64);
        // Turns a key name as settings.cfg holds it into a key code (0 = unknown), with the
        // aliases the game accepts, so the page compares keys, not spellings. Set by main.cpp.
        void set_key_resolver(int (*resolve)(const char* name));
        // The program's version (main.cpp's version_string), for the About page. Call at start.
        void set_version(const std::string& version);
        // A line under the settings rows (the outcome of Copy log), until the cursor moves.
        void set_note(const std::string& note);
        // The monitors by name (main.cpp, at start), for the Monitor row.
        void set_monitor_names(const std::vector<std::string>& names);
        // Change the fullscreen setting under the menu's lock. save: the player chose it (F11 and
        // Alt+Enter), so settings.cfg gets it too.
        void set_fullscreen(bool fullscreen, bool borderless, bool save);
        // GetTickCount() time of the last picture with the menu on it; 0 = never.
        uint32_t last_draw_ms();
        // How many times the menu has been opened. Window thread.
        uint32_t open_count();
        // True once the menu has been put on a picture since it was last opened.
        bool drawn_this_opening();
        // The menu has closed, but the last picture shown still has it: the renderer draws that
        // picture again without it before the game goes on (else the menu flashed up once more).
        bool erase_owed();
        // The colour image (frame buffer address) the held frame's list draws into; 0 = none.
        uint32_t last_target();

        // Present thread, for each picture: None: the menu is closed; New: `pixels` now holds the menu
        // for a window of that size (sp_menu_view.h, render); Same: as at the last New.
        enum class Picture { None, Same, New };
        Picture picture(std::vector<uint32_t>& pixels, int width, int height);

        // Render thread, before the display list at `dl_address` is processed: the FPS counter, off
        // while the menu is open.
        void draw(uint8_t* rdram, uint32_t dl_address);
    }
}

#endif
