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
        int msaa = 2;                      // 0, 2, 4, 8
        std::string resolution = "auto";   // auto (match window), 1x, 2x
        std::string aspect = "original";   // original (4:3), expand (fill the window)
        std::string framerate = "original"; // original (30), display (interpolate to the monitor)
        std::string sticks = "twin";       // twin (left = move, right = aim), n64 (left = analog)
        bool invert_look = false;          // false: push up to look down (original). true: push up to look up
        std::string api = "auto";          // auto, d3d12, vulkan
        std::string gpu = "auto";          // auto, nvidia, amd, intel, or part of the card's name
        std::string start = "off";         // off, or episode-stage (1-1 .. 5-4): test aid, goes there by level select
        bool fps_counter = false;          // FPS counter in the top-left corner
        // Controls: one entry per name in binding_defaults(). Values are key or gamepad
        // control names, lower case, separated by commas. main.cpp turns them into codes.
        std::map<std::string, std::string> bindings;
    };

    Settings& settings();

    // Every control that can be rebound, with its default: key_* for the keyboard (SDL key
    // names), pad_* for gamepad buttons and triggers (SDL gamepad names).
    const std::vector<std::pair<std::string, std::string>>& binding_defaults();

    // Load the file (creating it if missing). Returns false if a key or value was not understood;
    // `error` then names it. Unknown keys do not stop the load.
    bool load_settings(const std::filesystem::path& config_dir, std::string& error);

    // Write the current values of `keys` back to the file. Other lines, comments and the
    // order stay as they are; a key the file lacks is added at the end. Used by the in-game menu.
    bool save_settings(const std::vector<std::string>& keys, std::string& error);

    // Apply one "key=value". Returns false and fills `error` on a bad key or value.
    bool apply_setting(const std::string& assignment, std::string& error);
}

#endif
