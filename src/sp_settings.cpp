#include "sp_settings.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include <Windows.h>

namespace {
    sp::Settings make_defaults() {
        sp::Settings s;
        for (const auto& entry : sp::binding_defaults()) {
            s.bindings[entry.first] = entry.second;
        }
        return s;
    }
    sp::Settings current = make_defaults();
    std::filesystem::path settings_path;

    std::string trim(const std::string& text) {
        size_t begin = text.find_first_not_of(" \t\r\n");
        if (begin == std::string::npos) {
            return {};
        }
        size_t end = text.find_last_not_of(" \t\r\n");
        return text.substr(begin, end - begin + 1);
    }

    std::string lower(std::string text) {
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        return text;
    }

    bool one_of(const std::string& value, std::initializer_list<const char*> options) {
        for (const char* option : options) {
            if (value == option) {
                return true;
            }
        }
        return false;
    }

    const char* default_file =
        "# South Park: Recompiled settings. Lines are \"key = value\". '#' starts a comment.\n"
        "# Any of these can also be given on the command line: --set key=value\n"
        "\n"
        "# Sound volume, 0 to 100.\n"
        "volume = 100\n"
        "\n"
        "# Start in fullscreen: yes or no.\n"
        "fullscreen = no\n"
        "\n"
        "# Anti-aliasing samples: 0, 2, 4 or 8.\n"
        "msaa = 2\n"
        "\n"
        "# Render resolution: auto (match the window), 1x or 2x the original.\n"
        "resolution = auto\n"
        "\n"
        "# Picture shape: original (4:3) or expand (fill a wide window; the HUD stays in the centre).\n"
        "aspect = original\n"
        "\n"
        "# Frame rate: original (30) or display (interpolate up to the monitor rate; experimental).\n"
        "framerate = original\n"
        "\n"
        "# Gamepad sticks: twin (left stick moves, right stick aims) or n64 (left stick is the analog stick).\n"
        "sticks = twin\n"
        "\n"
        "# Invert looking up and down: no (N64 original: push up to look down) or yes (push up to look up). Menus are not affected.\n"
        "invert_look = no\n"
        "\n"
        "# Graphics API: auto, d3d12 or vulkan.\n"
        "api = auto\n"
        "\n"
        "# FPS counter in the top-left corner: off or on (game frames and shown pictures per second).\n"
        "fps_counter = off\n"
        "\n"
        "# Graphics card: auto (the graphics API chooses), nvidia, amd, intel, or part of\n"
        "# the card's name (for example: gtx 1080). The log names the card in use.\n"
        "gpu = auto\n"
        "\n"
        "# Gamepad stick roles: which stick is the N64 stick (aim) and which presses the C buttons\n"
        "# (move): auto (follow \"sticks\"), left, right or none.\n"
        "pad_stick = auto\n"
        "pad_c_stick = auto\n"
        "\n"
        "# Turn and look speed of the gamepad and keyboard stick, in percent (10 to 200). Below 100\n"
        "# turns and looks slower; above 100 a gamepad stick reaches the game's top speed with a\n"
        "# smaller push (never faster). Looking applies to player 1 with the TO-ROCK layout (the\n"
        "# game's default), where the stick looks.\n"
        "turn_sensitivity = 100\n"
        "look_sensitivity = 100\n"
        "\n"
        "# Mouse: on (a click in the window captures the mouse; it then aims like the N64 stick;\n"
        "# Escape lets it go) or off. Sensitivity 1 to 100. mouse_invert_y = yes: mouse up looks down.\n"
        "mouse = on\n"
        "mouse_sensitivity = 50\n"
        "mouse_invert_y = no\n";
}

sp::Settings& sp::settings() {
    return current;
}

const std::vector<std::pair<std::string, std::string>>& sp::binding_defaults() {
    static const std::vector<std::pair<std::string, std::string>> table = {
        { "key_a", "x" }, { "key_b", "c" }, { "key_z", "z, space" }, { "key_start", "return" },
        { "key_l", "q" }, { "key_r", "e" },
        { "key_c_up", "i" }, { "key_c_down", "k" }, { "key_c_left", "j" }, { "key_c_right", "l" },
        { "key_d_up", "t" }, { "key_d_down", "g" }, { "key_d_left", "f" }, { "key_d_right", "h" },
        { "key_stick_up", "up, w" }, { "key_stick_down", "down, s" },
        { "key_stick_left", "left, a" }, { "key_stick_right", "right, d" },
        { "pad_a", "a" }, { "pad_b", "x" }, { "pad_z", "lefttrigger, righttrigger" },
        { "pad_start", "start" }, { "pad_l", "leftshoulder" }, { "pad_r", "rightshoulder" },
        { "pad_c_up", "" }, { "pad_c_down", "" }, { "pad_c_left", "" }, { "pad_c_right", "" },
        { "pad_d_up", "dpup" }, { "pad_d_down", "dpdown" }, { "pad_d_left", "dpleft" }, { "pad_d_right", "dpright" },
        { "mouse_left", "z" }, { "mouse_right", "r" }, { "mouse_middle", "a" },
    };
    return table;
}

const char* const sp::action_names[18] = {
    "a", "b", "z", "start", "l", "r", "c_up", "c_down", "c_left", "c_right",
    "d_up", "d_down", "d_left", "d_right", "stick_up", "stick_down", "stick_left", "stick_right",
};

std::string sp::resolved_pad_stick(const Settings& s) {
    if (s.pad_stick != "auto") {
        return s.pad_stick;
    }
    return s.sticks == "n64" ? "left" : "right";
}

std::string sp::resolved_pad_c_stick(const Settings& s) {
    std::string c = s.pad_c_stick;
    if (c == "auto") {
        c = s.sticks == "n64" ? "right" : "left";
    }
    // One stick does one thing: a stick named for both is the N64 stick only.
    return c != "none" && c == resolved_pad_stick(s) ? std::string("none") : c;
}

bool sp::apply_setting(const std::string& assignment, std::string& error) {
    size_t equals = assignment.find('=');
    if (equals == std::string::npos) {
        error = "Setting needs the form key=value: " + assignment;
        return false;
    }
    std::string key = lower(trim(assignment.substr(0, equals)));
    std::string value = lower(trim(assignment.substr(equals + 1)));
    auto bad_value = [&] {
        error = "Bad value for setting \"" + key + "\": " + value;
        return false;
    };

    if (key == "volume") {
        char* end = nullptr;
        long number = std::strtol(value.c_str(), &end, 10);
        if (end == value.c_str() || *end != 0 || number < 0 || number > 100) {
            return bad_value();
        }
        current.volume = (int)number;
    }
    else if (key == "fullscreen") {
        if (!one_of(value, { "yes", "no", "true", "false", "1", "0" })) {
            return bad_value();
        }
        current.fullscreen = one_of(value, { "yes", "true", "1" });
    }
    else if (key == "msaa") {
        if (!one_of(value, { "0", "2", "4", "8" })) {
            return bad_value();
        }
        current.msaa = std::atoi(value.c_str());
    }
    else if (key == "resolution") {
        if (!one_of(value, { "auto", "1x", "2x" })) {
            return bad_value();
        }
        current.resolution = value;
    }
    else if (key == "aspect") {
        if (!one_of(value, { "original", "expand" })) {
            return bad_value();
        }
        current.aspect = value;
    }
    else if (key == "framerate") {
        if (!one_of(value, { "original", "display" })) {
            return bad_value();
        }
        current.framerate = value;
    }
    else if (key == "sticks") {
        if (!one_of(value, { "twin", "n64" })) {
            return bad_value();
        }
        current.sticks = value;
    }
    else if (key == "invert_look") {
        if (!one_of(value, { "yes", "no", "true", "false", "1", "0" })) {
            return bad_value();
        }
        current.invert_look = one_of(value, { "yes", "true", "1" });
    }
    else if (key == "api") {
        if (!one_of(value, { "auto", "d3d12", "vulkan" })) {
            return bad_value();
        }
        current.api = value;
    }
    else if (key == "fps_counter") {
        if (!one_of(value, { "off", "on", "no", "yes", "0", "1" })) {
            return bad_value();
        }
        current.fps_counter = one_of(value, { "on", "yes", "1" });
    }
    else if (key == "start") {
        // off, or episode-stage (1-1 .. 5-4): go to that level through the level select cheat.
        const bool ok = (value == "off") || (value.size() == 3 && value[1] == '-' &&
            value[0] >= '1' && value[0] <= '5' && value[2] >= '1' && value[2] <= '4');
        if (!ok) {
            return bad_value();
        }
        current.start = value;
    }
    else if (key == "gpu") {
        // auto, a vendor name, or part of the card's name (matched without regard to case).
        // No '#' (the file's comment mark) and no control characters: the value is saved and logged.
        if (value.empty() || value.size() > 64 ||
            std::any_of(value.begin(), value.end(), [](unsigned char c) { return c == '#' || c < 0x20 || c == 0x7F; })) {
            return bad_value();
        }
        current.gpu = value;
    }
    else if (key == "pad_stick" || key == "pad_c_stick") {
        if (!one_of(value, { "auto", "left", "right", "none" })) {
            return bad_value();
        }
        (key == "pad_stick" ? current.pad_stick : current.pad_c_stick) = value;
    }
    else if (key == "mouse") {
        if (!one_of(value, { "off", "on", "no", "yes", "0", "1" })) {
            return bad_value();
        }
        current.mouse = one_of(value, { "on", "yes", "1" });
    }
    else if (key == "mouse_sensitivity") {
        char* end = nullptr;
        long number = std::strtol(value.c_str(), &end, 10);
        if (end == value.c_str() || *end != 0 || number < 1 || number > 100) {
            return bad_value();
        }
        current.mouse_sensitivity = (int)number;
    }
    else if (key == "turn_sensitivity" || key == "look_sensitivity") {
        char* end = nullptr;
        long number = std::strtol(value.c_str(), &end, 10);
        if (end == value.c_str() || *end != 0 || number < 10 || number > 200) {
            return bad_value();
        }
        (key == "turn_sensitivity" ? current.turn_sensitivity : current.look_sensitivity) = (int)number;
    }
    else if (key == "mouse_invert_y") {
        if (!one_of(value, { "yes", "no", "true", "false", "1", "0" })) {
            return bad_value();
        }
        current.mouse_invert_y = one_of(value, { "yes", "true", "1" });
    }
    else if (key.rfind("mouse_", 0) == 0 && current.bindings.count(key) != 0) {
        // One N64 action per mouse button.
        bool known = value == "none";
        for (int i = 0; i < 14 && !known; i++) {
            known = value == action_names[i];
        }
        if (!known) {
            return bad_value();
        }
        current.bindings[key] = value;
    }
    else if (current.bindings.count(key) != 0) {
        current.bindings[key] = value; // names are checked by main.cpp, which knows SDL
    }
    else {
        error = "Unknown setting: " + key;
        return false;
    }
    return true;
}

bool sp::load_settings(const std::filesystem::path& config_dir, std::string& error) {
    std::filesystem::path path = config_dir / "settings.cfg";
    settings_path = path;
    std::ifstream in{ path };
    if (!in) {
        std::ofstream out{ path };
        out << default_file;
        out << "\n# Controls. Up to 4 names per line, separated by commas.\n"
               "# key_*: keyboard keys by name (a, 1, space, return, up, left shift, f5, ...).\n"
               "# pad_*: gamepad controls (a, b, x, y, start, leftshoulder, rightshoulder,\n"
               "#        leftstick, rightstick, lefttrigger, righttrigger, dpup, dpdown, dpleft, dpright).\n"
               "#        Back and Guide open the settings menu. The game's own menus always use\n"
               "#        A, B, Start, the D-pad and the sticks, whatever is set here.\n"
               "# mouse_*: one N64 button per mouse button (a, b, z, start, l, r, c_up, c_down,\n"
               "#        c_left, c_right, d_up, d_down, d_left, d_right, or none).\n";
        for (const auto& entry : binding_defaults()) {
            out << entry.first << " = " << entry.second << "\n";
        }
        return true;
    }
    bool ok = true;
    std::string line;
    while (std::getline(in, line)) {
        size_t hash = line.find('#');
        if (hash != std::string::npos) {
            line.erase(hash);
        }
        if (trim(line).empty()) {
            continue;
        }
        std::string line_error;
        if (!apply_setting(line, line_error) && ok) {
            ok = false;
            error = line_error + " (in settings.cfg)";
        }
    }
    return ok;
}

bool sp::save_settings(const std::vector<std::string>& keys, std::string& error) {
    auto value_of = [](const std::string& key) -> std::string {
        if (key == "volume") return std::to_string(current.volume);
        if (key == "fullscreen") return current.fullscreen ? "yes" : "no";
        if (key == "msaa") return std::to_string(current.msaa);
        if (key == "resolution") return current.resolution;
        if (key == "aspect") return current.aspect;
        if (key == "framerate") return current.framerate;
        if (key == "sticks") return current.sticks;
        if (key == "invert_look") return current.invert_look ? "yes" : "no";
        if (key == "api") return current.api;
        if (key == "gpu") return current.gpu;
        if (key == "start") return current.start;
        if (key == "fps_counter") return current.fps_counter ? "on" : "off";
        if (key == "pad_stick") return current.pad_stick;
        if (key == "pad_c_stick") return current.pad_c_stick;
        if (key == "mouse") return current.mouse ? "on" : "off";
        if (key == "mouse_sensitivity") return std::to_string(current.mouse_sensitivity);
        if (key == "mouse_invert_y") return current.mouse_invert_y ? "yes" : "no";
        if (key == "turn_sensitivity") return std::to_string(current.turn_sensitivity);
        if (key == "look_sensitivity") return std::to_string(current.look_sensitivity);
        if (auto it = current.bindings.find(key); it != current.bindings.end()) return it->second;
        return {};
    };
    if (settings_path.empty()) {
        error = "Settings were not loaded, so they cannot be saved.";
        return false;
    }
    std::vector<std::string> lines;
    {
        // A file that exists but cannot be read must not be replaced by a shorter one.
        std::error_code exists_error;
        bool exists = std::filesystem::exists(settings_path, exists_error);
        std::ifstream in{ settings_path };
        if (exists && !in) {
            error = "Could not read " + settings_path.string() + "; settings not saved";
            return false;
        }
        std::string line;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            lines.push_back(line);
        }
        if (in.bad()) {
            error = "Could not read " + settings_path.string() + "; settings not saved";
            return false;
        }
    }
    for (const std::string& key : keys) {
        std::string replacement = key + " = " + value_of(key);
        bool found = false;
        for (std::string& line : lines) {
            size_t hash = line.find('#');
            std::string body = hash == std::string::npos ? line : line.substr(0, hash);
            size_t equals = body.find('=');
            if (equals != std::string::npos && lower(trim(body.substr(0, equals))) == key) {
                // Keep a comment that follows the value on the same line.
                line = hash == std::string::npos ? replacement : replacement + "  " + line.substr(hash);
                found = true;
            }
        }
        if (!found) {
            lines.push_back(replacement);
        }
    }
    std::ostringstream text;
    for (const std::string& line : lines) {
        text << line << "\n";
    }
    // Write a new file beside the old one and swap it in only when it is complete, so a full
    // disk or a crash cannot leave half a settings file.
    std::filesystem::path temp = settings_path;
    temp += "." + std::to_string(GetCurrentProcessId()) + ".new"; // one per process
    {
        std::ofstream out{ temp, std::ios::trunc };
        out << text.str();
        out.close();
        if (out.fail()) {
            std::error_code ignored;
            std::filesystem::remove(temp, ignored);
            error = "Could not write " + temp.string();
            return false;
        }
    }
    std::error_code ec;
    std::filesystem::rename(temp, settings_path, ec);
    if (ec) {
        std::error_code ignored;
        std::filesystem::remove(temp, ignored);
        error = "Could not replace " + settings_path.string();
        return false;
    }
    return true;
}
