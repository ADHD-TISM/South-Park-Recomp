#ifndef SP_SETTINGS_H
#define SP_SETTINGS_H

#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

// Player settings. Read from <config dir>/settings.cfg ("key = value" lines),
// then overridden by "--set key=value" on the command line (not written back).
// The file is created with defaults and comments when it is missing.
namespace sp {
    struct Settings {
        int volume = 100;                  // 0..100
        bool fullscreen = false;
        bool borderless = false;   // the kind of fullscreen: stays in view when another window gets the focus
        int msaa = 2;                      // 0, 2, 4, 8
        bool fxaa = false;                 // FXAA in the present pass (not with filter = fsr)
        std::string resolution = "auto";   // auto (match window), 1x, 2x, 4x, 8x
        std::string filter = "sharp";      // sharp (sharp bilinear), bilinear, nearest, fsr (FSR 1): scaling to the window
        std::string aspect = "original";   // original (4:3), expand (fill the window)
        std::string framerate = "original"; // original (30), native (game at 60 in story levels), 60, 120, 240 or display (interpolated)
        // n64 (the game's own aiming and walking) or modern (sp_modern.cpp). n64 here is for a settings.cfg
        // without the line (v0.3.1 and older); a new file says modern (load_settings).
        std::string control_style = "n64";
        bool modern_invert_look = false;   // modern: push up to look down
        std::string sticks = "twin";       // twin (left = move, right = aim), n64 (left = analog)
        bool invert_look = false;          // false: push up to look down (original). true: push up to look up
        std::string api = "auto";          // auto, d3d12, vulkan
        std::string gpu = "auto";          // auto, nvidia, amd, intel, or part of the card's name
        std::string monitor = "primary";   // primary, auto (3440x1440 first), or a monitor's name or part of it ("Name (2)": the second)
        std::string start = "off";         // off, or episode-stage (1-1 .. 5-4): test aid, goes there by level select
        bool fps_counter = false;          // FPS counter in the top-left corner
        // Gamepad stick roles: which pad stick is the N64 stick (pad_stick) and which one
        // presses the C buttons (pad_c_stick): auto (follow `sticks`), left, right or none.
        std::string pad_stick = "auto";
        std::string pad_c_stick = "auto";
        bool mouse = true;                 // mouse aims (N64 stick) once captured by a click in the window
        int mouse_sensitivity = 50;        // 1..100
        bool mouse_invert_y = false;       // false: move the mouse up to look up
        // Gamepad and keyboard stick, in gameplay: percent applied to turning (left / right) and
        // looking (up / down; TO-ROCK only, where the stick looks). 10..200. Above 100 the game's
        // top speed is reached with a smaller push; it cannot go faster than that.
        int turn_sensitivity = 100;
        int look_sensitivity = 100;
        // Gamepad aim stick: no input until it is pushed this far, in percent (0..50).
        int deadzone = 15;
        // Log detail: false normal; true verbose (player 1's gamepad changes and a frame-rate
        // line once a second, for a bug report).
        bool log_verbose = false;
        // Controls: one entry per name in binding_defaults() for each control style, N64's under the
        // name itself and Modern's under "modern_" + name (control_key). Values are key or gamepad
        // control names, lower case, separated by commas. main.cpp turns them into codes.
        std::map<std::string, std::string> bindings;
    };

    Settings& settings();

    // Every control that can be rebound, with its default: key_* for the keyboard (SDL key
    // names), pad_* for gamepad buttons and triggers (SDL gamepad names), mouse_* for mouse
    // buttons (the value is one N64 action: a, b, z, start, l, r, c_up, ..., d_right, or none).
    const std::vector<std::pair<std::string, std::string>>& binding_defaults(bool modern = false);

    // The 14 N64 buttons in binding order (a, b, z, start, l, r, c_up, c_down, c_left, c_right,
    // d_up, d_down, d_left, d_right); key_* adds stick_up/down/left/right after them.
    extern const char* const action_names[18];
    // The key in `bindings` and settings.cfg of control `name` (key_a, pad_r, ...) in the style in use.
    // Each style keeps its own controls: a switch changes none. Test: tests/control_style_test.cpp.
    std::string control_key(const Settings& values, const std::string& name);
    // The gamepad's (or the keyboard and mouse's) controls of the style in use back to its defaults.
    // `note` gets each changed key.
    void reset_bindings(Settings& values, bool gamepad, void (*note)(const char* key));
    // The stick roles in force: "left", "right" or "none", with "auto" resolved through `sticks`.
    // A stick named for both roles is the N64 stick only (the C role is then "none").
    std::string resolved_pad_stick(const Settings& s, bool n64_pad = false);   // n64_pad: for an N64-style gamepad
    std::string resolved_pad_c_stick(const Settings& s, bool n64_pad = false);

    // Load the file (creating it if missing). Returns false if a key or value was not understood;
    // `error` then names it. Unknown keys do not stop the load. A file that exists but cannot be
    // read is never replaced: the run uses the defaults, returns false and names the file in
    // `error`. Also false if the defaults file cannot be created, written or closed.
    bool load_settings(const std::filesystem::path& config_dir, std::string& error);
    // After load_settings: the file was there, and neither it nor an apply_setting since names a
    // control style (a file from before Modern).
    bool control_style_missing();

    // Write the current values of `keys` back to the file. Other lines, comments and the
    // order stay as they are; a key the file lacks is added at the end. Used by the in-game menu.
    // A setting's value as settings.cfg writes it (key as in the file; binding keys too).
    std::string setting_text(const Settings& values, const std::string& key);

    // wait_for_lock false: one try at settings.cfg.lock, no wait (the menu retries later);
    // lock_busy, if given, is set when another copy of the game holds the lock. from: the values
    // to write (a copy, for a save on another thread); null writes the settings in use.
    bool save_settings(const std::vector<std::string>& keys, std::string& error, bool wait_for_lock = true,
        bool* lock_busy = nullptr, const Settings* from = nullptr);

    // Apply one "key=value". Returns false and fills `error` on a bad key or value.
    bool apply_setting(const std::string& assignment, std::string& error);
}

#endif
