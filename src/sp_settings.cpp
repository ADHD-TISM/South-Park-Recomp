#include "sp_settings.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace {
    sp::Settings current;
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
        "api = auto\n";
}

sp::Settings& sp::settings() {
    return current;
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
        return {};
    };
    if (settings_path.empty()) {
        error = "Settings were not loaded, so they cannot be saved.";
        return false;
    }
    std::vector<std::string> lines;
    {
        std::ifstream in{ settings_path };
        std::string line;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            lines.push_back(line);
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
                line = replacement;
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
    std::ofstream out{ settings_path, std::ios::trunc };
    out << text.str();
    if (!out) {
        error = "Could not write " + settings_path.string();
        return false;
    }
    return true;
}
