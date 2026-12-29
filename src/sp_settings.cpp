#include "sp_settings.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <sstream>

#ifdef _WIN32
#include <Windows.h>
#else
#include <sys/file.h>
#include "sp_posix.h"
#endif

namespace {
    // A file's name for a message, as UTF-8: path::string() throws for a name the ANSI code page
    // cannot hold, and the folder is not needed (the log names the data folder).
    std::string name_of(const std::filesystem::path& path) {
        const std::u8string name = path.filename().u8string();
        return std::string(name.begin(), name.end());
    }

    sp::Settings make_defaults() {
        sp::Settings s;
        for (const auto& entry : sp::binding_defaults()) {
            s.bindings[entry.first] = entry.second;
        }
        for (const auto& entry : sp::binding_defaults(true)) {
            s.bindings["modern_" + entry.first] = entry.second;
        }
        return s;
    }
    sp::Settings current = make_defaults();
    std::filesystem::path settings_path;

    // Format version of settings.cfg. A file without a "version" line is version 0 (v0.3.0 and
    // older; no key has changed meaning since). Raise this when a key changes meaning, and add the
    // step to the migration in save_settings.
    constexpr int settings_version = 1;
    // A version line that cannot be read counts as newer than any game: the file is never rewritten.
    constexpr int unreadable_version = 0x7fffffff;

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
        "# Format of this file. The game sets it; do not change it.\n"
        "version = 1\n"
        "\n"
        "# Sound volume, 0 to 100.\n"
        "volume = 100\n"
        "\n"
        "# Start in fullscreen: yes or no. Linux also has borderless: fullscreen that stays in view\n"
        "# when you use another window.\n"
        "fullscreen = no\n"
        "\n"
        "# Anti-aliasing samples: 0, 2, 4 or 8.\n"
        "msaa = 2\n"
        "\n"
        "# FXAA edge smoothing on the finished picture: off or on. Works with msaa; not with filter = fsr.\n"
        "fxaa = off\n"
        "\n"
        "# Monitor the game opens on: primary (the Windows main monitor), auto (a 3440x1440 monitor\n"
        "# if there is one, else the primary), or the monitor's name or any part of it, as the log\n"
        "# lists them at start (case ignored; \"Name (2)\" for the second of two with one name).\n"
        "# Used from the next start.\n"
        "monitor = primary\n"
        "\n"
        "# Render resolution: auto (match the window), or 1x, 2x, 4x or 8x the original.\n"
        "resolution = auto\n"
        "\n"
        "# Filter that scales the picture to the window: sharp (sharp bilinear), bilinear, nearest or fsr (AMD FSR 1).\n"
        "filter = sharp\n"
        "\n"
        "# Picture shape: original (4:3) or expand (fill a wide window; the HUD stays in the centre).\n"
        "aspect = original\n"
        "\n"
        "# Frame rate in play: native (the game itself updates 60 times a second in story levels) or original (30).\n"
        "# Only here, not in the menu: 60, 120, 240 or display (in-between pictures, up to the monitor rate; the game\n"
        "# itself stays at 30). Menus, cutscenes and the intro always run at the game's own rate.\n"
        "framerate = native\n"
        "\n"
        "# Control style: n64 (the game's own aiming and walking) or modern (the right stick and the mouse turn the\n"
        "# view directly, walking starts and stops at once). Each style has its own keys and buttons (below).\n"
        "control_style = modern\n"
        "# Modern only: no (push up to look up) or yes (push up to look down).\n"
        "modern_invert_look = no\n"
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
        "# How fast the gamepad and keyboard stick turns and looks up and down, in percent (10 to 200).\n"
        "# Modern style: 200 is twice as fast. N64 style: below 100 slower, above 100 a stick reaches the game's top\n"
        "# speed with a smaller push, never faster, and look_sensitivity is for player 1 with TO-ROCK.\n"
        "turn_sensitivity = 100\n"
        "look_sensitivity = 100\n"
        "\n"
        "# Gamepad aim stick dead zone, in percent of a full push (0 to 50). The stick does nothing\n"
        "# until pushed this far, so a worn stick that drifts stays still; past it the push starts\n"
        "# slow and still reaches full speed (0 and 5 leave only the game's own small dead zone).\n"
        "# Raise it if the view creeps on its own; lower it for a lighter touch.\n"
        "deadzone = 15\n"
        "\n"
        "# Log detail: normal, or verbose (adds a frame-rate line once a second to logs\\southpark.log,\n"
        "# and player 1's gamepad changes to logs\\southpark.pad.log, for a bug report; up to about\n"
        "# 15 MB an hour of play: set it back afterwards).\n"
        "# Verbose also records the graphics card's last steps (Direct3D 12, from the next start), which can cost some speed.\n"
        "log_level = normal\n"
        "\n"
        "# Mouse: on (a click in the window captures the mouse; it then aims: directly in the Modern style, like the N64 stick in N64;\n"
        "# Escape lets it go) or off. Sensitivity 1 to 100. mouse_invert_y = yes: mouse up looks down.\n"
        "mouse = on\n"
        "mouse_sensitivity = 50\n"
        "mouse_invert_y = no\n";
}

sp::Settings& sp::settings() {
    return current;
}

const std::vector<std::pair<std::string, std::string>>& sp::binding_defaults(bool modern) {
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
    // Modern: WASD walks, Space or Cross jumps, left click or R2 fires, right click or L2 is the
    // other fire mode (and the zoom), Q / E, the wheel or L1 / R1 change the weapon.
    static const std::vector<std::pair<std::string, std::string>> modern_table = {
        { "key_a", "e" }, { "key_b", "q" }, { "key_z", "z, left ctrl" }, { "key_start", "return" },
        { "key_l", "x" }, { "key_r", "space" },
        { "key_c_up", "w" }, { "key_c_down", "s" }, { "key_c_left", "a" }, { "key_c_right", "d" },
        { "key_d_up", "f" }, { "key_d_down", "g" }, { "key_d_left", "r" }, { "key_d_right", "t" },
        { "key_stick_up", "up" }, { "key_stick_down", "down" },
        { "key_stick_left", "left" }, { "key_stick_right", "right" },
        { "pad_a", "rightshoulder, y" }, { "pad_b", "leftshoulder" }, { "pad_z", "righttrigger" },
        { "pad_start", "start" }, { "pad_l", "b" }, { "pad_r", "a" },
        { "pad_c_up", "" }, { "pad_c_down", "" }, { "pad_c_left", "" }, { "pad_c_right", "" },
        { "pad_d_up", "dpup, lefttrigger" }, { "pad_d_down", "dpdown" }, { "pad_d_left", "dpleft" }, { "pad_d_right", "dpright" },
        { "mouse_left", "z" }, { "mouse_right", "d_up" }, { "mouse_middle", "a" },
    };
    return modern ? modern_table : table;
}

std::string sp::control_key(const Settings& values, const std::string& name) {
    return (values.control_style == "modern" ? "modern_" : "") + name;
}

void sp::reset_bindings(Settings& values, bool gamepad, void (*note)(const char* key)) {
    for (const auto& entry : binding_defaults(values.control_style == "modern")) {
        const std::string key = control_key(values, entry.first);
        if ((entry.first.rfind("pad_", 0) == 0) == gamepad && values.bindings[key] != entry.second) {
            values.bindings[key] = entry.second;
            note(key.c_str());
        }
    }
}

const char* const sp::action_names[18] = {
    "a", "b", "z", "start", "l", "r", "c_up", "c_down", "c_left", "c_right",
    "d_up", "d_down", "d_left", "d_right", "stick_up", "stick_down", "stick_left", "stick_right",
};

// In the N64 style an N64-style gamepad is laid out like the N64's own, whatever `sticks` says.
static bool n64_layout(const sp::Settings& s, bool n64_pad) {
    return s.sticks == "n64" || (n64_pad && s.control_style != "modern");
}

std::string sp::resolved_pad_stick(const Settings& s, bool n64_pad) {
    if (s.pad_stick != "auto") {
        return s.pad_stick;
    }
    return n64_layout(s, n64_pad) ? "left" : "right";
}

std::string sp::resolved_pad_c_stick(const Settings& s, bool n64_pad) {
    std::string c = s.pad_c_stick;
    if (c == "auto") {
        c = n64_layout(s, n64_pad) ? "right" : "left";
    }
    // One stick does one thing: a stick named for both is the N64 stick only.
    return c != "none" && c == resolved_pad_stick(s, n64_pad) ? std::string("none") : c;
}

static bool style_missing = false;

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
        if (!one_of(value, { "yes", "no", "true", "false", "1", "0", "borderless" })) {
            return bad_value();
        }
        current.borderless = value == "borderless";
        current.fullscreen = current.borderless || one_of(value, { "yes", "true", "1" });
    }
    else if (key == "msaa") {
        if (!one_of(value, { "0", "2", "4", "8" })) {
            return bad_value();
        }
        current.msaa = std::atoi(value.c_str());
    }
    else if (key == "resolution") {
        if (!one_of(value, { "auto", "1x", "2x", "4x", "8x" })) {
            return bad_value();
        }
        current.resolution = value;
    }
    else if (key == "filter") {
        if (!one_of(value, { "sharp", "bilinear", "nearest", "fsr" })) {
            return bad_value();
        }
        current.filter = value;
    }
    else if (key == "aspect") {
        if (!one_of(value, { "original", "expand" })) {
            return bad_value();
        }
        current.aspect = value;
    }
    else if (key == "framerate") {
        if (!one_of(value, { "original", "native", "60", "120", "240", "display" })) {
            return bad_value();
        }
        current.framerate = value;
    }
    else if (key == "control_style") {
        style_missing = false;   // set here, by the file or by --set
        if (!one_of(value, { "n64", "modern" })) {
            return bad_value();
        }
        current.control_style = value;
    }
    else if (key == "modern_invert_look") {
        if (!one_of(value, { "yes", "no", "true", "false", "1", "0" })) {
            return bad_value();
        }
        current.modern_invert_look = value == "yes" || value == "true" || value == "1";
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
    else if (key == "fxaa") {
        if (!one_of(value, { "off", "on", "no", "yes", "0", "1" })) {
            return bad_value();
        }
        current.fxaa = one_of(value, { "on", "yes", "1" });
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
    else if (key == "monitor") {
        // Same rules as gpu: the value is saved and logged.
        if (value.empty() || value.size() > 64 ||
            std::any_of(value.begin(), value.end(), [](unsigned char c) { return c == '#' || c < 0x20 || c == 0x7F; })) {
            return bad_value();
        }
        current.monitor = value;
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
    else if (key == "log_level") {
        if (!one_of(value, { "normal", "verbose" })) {
            return bad_value();
        }
        current.log_verbose = value == "verbose";
    }
    else if (key == "deadzone") {
        char* end = nullptr;
        long number = std::strtol(value.c_str(), &end, 10);
        if (end == value.c_str() || *end != 0 || number < 0 || number > 50) {
            return bad_value();
        }
        current.deadzone = (int)number;
    }
    else if (key == "mouse_invert_y") {
        if (!one_of(value, { "yes", "no", "true", "false", "1", "0" })) {
            return bad_value();
        }
        current.mouse_invert_y = one_of(value, { "yes", "true", "1" });
    }
    else if ((key.rfind("mouse_", 0) == 0 || key.rfind("modern_mouse_", 0) == 0) && current.bindings.count(key) != 0) {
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

namespace {
    enum class ReadResult { Ok, Missing, Failed };
    constexpr size_t max_file_size = 1024 * 1024; // no settings file is this big; reads and saves both stop here

    // Read the whole file. Unlike an ifstream, this tells a missing file from one that exists
    // but cannot be read, and a read error from the end of the file.
    ReadResult read_whole(const std::filesystem::path& path, std::string& text, DWORD& code) {
        text.clear();
        code = 0;
#ifndef _WIN32
        const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            code = (DWORD)errno;
            return code == ENOENT || code == ENOTDIR ? ReadResult::Missing : ReadResult::Failed;
        }
        char part[4096];
        ssize_t count;
        while ((count = read(fd, part, sizeof(part))) != 0) {
            if (count < 0 && errno == EINTR) {
                continue;
            }
            if (count > 0) {
                text.append(part, (size_t)count);
            }
            if (count < 0 || text.size() > max_file_size) {
                code = (DWORD)(count < 0 ? errno : EFBIG);
                close(fd);
                return ReadResult::Failed;
            }
        }
        close(fd);
        return ReadResult::Ok;
#else
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            code = GetLastError();
            if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND) {
                return ReadResult::Failed;
            }
            // Confirm the absence. If the check itself fails, the file counts as present.
            std::error_code exists_error;
            const bool exists = std::filesystem::exists(path, exists_error);
            return exists || exists_error ? ReadResult::Failed : ReadResult::Missing;
        }
        char buf[4096];
        for (;;) {
            DWORD got = 0;
            if (!ReadFile(file, buf, sizeof(buf), &got, nullptr)) {
                code = GetLastError();
                CloseHandle(file);
                return ReadResult::Failed;
            }
            if (got == 0) {
                break;
            }
            text.append(buf, got);
            if (text.size() > max_file_size) {
                code = ERROR_FILE_TOO_LARGE;
                CloseHandle(file);
                return ReadResult::Failed;
            }
        }
        CloseHandle(file);
        return ReadResult::Ok;
#endif
    }

    std::vector<std::string> split_lines(const std::string& text) {
        std::vector<std::string> lines;
        std::istringstream in{ text };
        std::string line;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            lines.push_back(line);
        }
        return lines;
    }

    // Write `text` to a new file beside `path`, then rename it into place through the same
    // handle: a full disk or a crash cannot leave half a settings file, and no other file can
    // be swapped in under the temporary name. `replace` false never replaces a file that
    // appeared meanwhile. On failure only the temporary file is deleted, through its handle.
    // expected (with replace): the bytes the caller read; if the file no longer holds them just
    // before the rename (another copy of the game saved), it is not replaced.
    bool publish(const std::filesystem::path& path, const std::string& text, bool replace, std::string& error,
                 const std::string* expected = nullptr) {
        std::filesystem::path temp;
#ifndef _WIN32
        int fd = -1;
        for (int attempt = 0; attempt < 16; attempt++) {
            temp = path;
            temp += "." + std::to_string(GetCurrentProcessId()) + "." + std::to_string(GetTickCount64()) +
                "." + std::to_string(attempt) + ".new";
            fd = open(temp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
            if (fd >= 0 || errno != EEXIST) {
                break;
            }
        }
        if (fd < 0) {
            error = "Could not create " + name_of(temp) + " (error " + std::to_string(errno) + ")";
            return false;
        }
        std::string failure;
        int code = 0;
        for (size_t done = 0; done < text.size() && code == 0;) {
            const ssize_t count = write(fd, text.data() + done, text.size() - done);
            if (count > 0) {
                done += (size_t)count;
            }
            else if (count == 0 || errno != EINTR) {
                code = count == 0 ? EIO : errno;
            }
        }
        if (code == 0 && fsync(fd) != 0) {
            code = errno;
        }
        if (close(fd) != 0 && code == 0) {
            code = errno;
        }
        std::string now;
        DWORD read_code = 0;
        if (code != 0) {
            failure = "Could not write " + name_of(temp) + " (error " + std::to_string(code) + ")";
        }
        else if (replace && expected != nullptr && (read_whole(path, now, read_code) != ReadResult::Ok || now != *expected)) {
            failure = name_of(path) + " changed while it was being saved; it was not replaced";
        }
        else if (replace && access(path.c_str(), W_OK) != 0 && errno != ENOENT) {
            failure = "Could not replace " + name_of(path) + " (it is read-only)";   // a rename would not stop at that
        }
        else {
            code = !replace ? sp::rename_new(temp, path) : rename(temp.c_str(), path.c_str()) == 0 ? 0 : errno;
            if (code != 0) {
                failure = code == EEXIST ? name_of(path) + " appeared while it was being written; it was not replaced"
                    : "Could not replace " + name_of(path) + " (error " + std::to_string(code) + ")";
            }
        }
        if (!failure.empty()) {
            unlink(temp.c_str());
            error = failure;
            return false;
        }
        sp::sync_folder(path.parent_path());
        return true;
#else
        HANDLE file = INVALID_HANDLE_VALUE;
        DWORD code = 0;
        for (int attempt = 0; attempt < 16; attempt++) {
            temp = path;
            temp += "." + std::to_string(GetCurrentProcessId()) + "." + std::to_string(GetTickCount64()) +
                "." + std::to_string(attempt) + ".new";
            // CREATE_NEW never opens (or truncates) a file or link that already has the name.
            file = CreateFileW(temp.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            code = file == INVALID_HANDLE_VALUE ? GetLastError() : 0;
            if (file != INVALID_HANDLE_VALUE || (code != ERROR_FILE_EXISTS && code != ERROR_ALREADY_EXISTS)) {
                break;
            }
        }
        if (file == INVALID_HANDLE_VALUE) {
            error = "Could not create " + name_of(temp) + " (error " + std::to_string(code) + ")";
            return false;
        }
        std::string failure;
        DWORD written = 0;
        if (!WriteFile(file, text.data(), (DWORD)text.size(), &written, nullptr)) {
            failure = "Could not write " + name_of(temp) + " (error " + std::to_string(GetLastError()) + ")";
        }
        else if (written != text.size()) {
            failure = "Could not write " + name_of(temp) + " (" + std::to_string(written) + " of " +
                std::to_string(text.size()) + " bytes written)";
        }
        else if (!FlushFileBuffers(file)) {
            failure = "Could not write " + name_of(temp) + " (error " + std::to_string(GetLastError()) + ")";
        }
        else if (replace && expected != nullptr && [&] {
                     std::string now;
                     DWORD read_code = 0;
                     return read_whole(path, now, read_code) != ReadResult::Ok || now != *expected;
                 }()) {
            failure = name_of(path) + " changed while it was being saved; it was not replaced";
        }
        else {
            const std::wstring target = path.wstring();
            std::vector<unsigned char> buf(sizeof(FILE_RENAME_INFO) + target.size() * sizeof(wchar_t), 0);
            FILE_RENAME_INFO* info = (FILE_RENAME_INFO*)buf.data();
            info->ReplaceIfExists = replace ? TRUE : FALSE;
            info->RootDirectory = nullptr;
            info->FileNameLength = (DWORD)(target.size() * sizeof(wchar_t));
            std::memcpy(info->FileName, target.data(), info->FileNameLength);
            if (!SetFileInformationByHandle(file, FileRenameInfo, info, (DWORD)buf.size())) {
                code = GetLastError();
                failure = code == ERROR_ALREADY_EXISTS || code == ERROR_FILE_EXISTS
                    ? name_of(path) + " appeared while it was being written; it was not replaced"
                    : "Could not replace " + name_of(path) + " (error " + std::to_string(code) + ")";
            }
        }
        if (!failure.empty()) {
            FILE_DISPOSITION_INFO dispose{ TRUE };
            SetFileInformationByHandle(file, FileDispositionInfo, &dispose, sizeof(dispose));
            CloseHandle(file);
            error = failure;
            return false;
        }
        if (!CloseHandle(file)) {
            error = "Could not close " + name_of(path) + " (error " + std::to_string(GetLastError()) + ")";
            return false;
        }
        return true;
#endif
    }

    // Line ends as in the file read: CRLF (what the game always wrote before) unless the file
    // uses LF only.
    std::string join_lines(const std::vector<std::string>& lines, bool crlf) {
        std::string text;
        for (const std::string& line : lines) {
            text += line;
            text += crlf ? "\r\n" : "\n";
        }
        return text;
    }

    // A UTF-8 byte order mark (Notepad can add one) is not part of the first line.
    constexpr char utf8_bom[] = "\xEF\xBB\xBF";
    bool has_bom(const std::string& text) {
        return text.compare(0, 3, utf8_bom) == 0;
    }

    // The format version a settings file declares: 0 if it has no version line, the highest value
    // if it has several, unreadable_version if any value is not a plain number from 0 to 1000000.
    // bad_value gets the first value that could not be read.
    int file_version_of(const std::string& text, std::string& bad_value) {
        int version = 0;
        for (std::string line : split_lines(text)) {
            const size_t hash = line.find('#');
            if (hash != std::string::npos) {
                line.erase(hash);
            }
            const size_t equals = line.find('=');
            if (equals == std::string::npos || lower(trim(line.substr(0, equals))) != "version") {
                continue;
            }
            const std::string value = trim(line.substr(equals + 1));
            const bool digits = !value.empty() && value.size() <= 7 &&
                value.find_first_not_of("0123456789") == std::string::npos;
            const long number = digits ? std::strtol(value.c_str(), nullptr, 10) : -1;
            if (!digits || number > 1000000) {
                if (version != unreadable_version) {
                    bad_value = value;
                }
                version = unreadable_version;
            }
            else if (version != unreadable_version) {
                version = std::max(version, (int)number);
            }
        }
        return version;
    }

    // Line index for a new version line: before the first setting and the comment lines right
    // above it, so a comment stays with the setting it describes.
    size_t version_insert_at(const std::vector<std::string>& lines) {
        size_t first = lines.size();
        for (size_t i = 0; i < lines.size(); i++) {
            const size_t hash = lines[i].find('#');
            if (!trim(hash == std::string::npos ? lines[i] : lines[i].substr(0, hash)).empty()) {
                first = i;
                break;
            }
        }
        while (first > 0 && first <= lines.size()) {
            const std::string above = trim(lines[first - 1]);
            if (above.empty() || above[0] != '#') {
                break;
            }
            first--;
        }
        return first;
    }
}

bool sp::control_style_missing() {
    return style_missing;
}

bool sp::load_settings(const std::filesystem::path& config_dir, std::string& error) {
    style_missing = false;
    std::filesystem::path path = config_dir / "settings.cfg";
    settings_path = path;
    std::string text;
    DWORD code = 0;
    const ReadResult read = read_whole(path, text, code);
    if (read == ReadResult::Failed) {
        // A file that exists but cannot be read (locked, read denied) is the player's: keep it.
        // The run goes on with the defaults in memory. Nothing rewrites the file unless the
        // player changes a setting in the menu; save_settings then writes only the changed keys,
        // and refuses while the file still cannot be read.
        error = "Could not read " + name_of(path) + " (error " + std::to_string(code) +
            "); using the default settings, the file is kept";
        return false;
    }
    if (read == ReadResult::Missing) {
        // A new player starts with Modern. A file without the style is an older player's: N64, as before.
        current.control_style = "modern";
        current.framerate = "native";   // likewise: an older file without it stays at 30
        std::ostringstream body;
        body << default_file;
        body << "\n# Controls. Up to 4 names per line, separated by commas.\n"
                "# key_*: keyboard keys by name (a, 1, space, return, up, left shift, f5, ...).\n"
                "# pad_*: gamepad controls (a, b, x, y, start, leftshoulder, rightshoulder,\n"
                "#        leftstick, rightstick, lefttrigger, righttrigger, dpup, dpdown, dpleft, dpright).\n"
                "#        c_up, c_down, c_left, c_right: the C buttons of an N64-style gamepad. One that is in\n"
                "#        no list does what pad_stick and pad_c_stick give the right stick.\n"
                "#        PlayStation names: a = Cross, b = Circle, x = Square, y = Triangle,\n"
                "#        leftshoulder = L1, lefttrigger = L2, leftstick = L3 (R likewise).\n"
                "#        Back (Select) and Guide (PS) open the settings menu. The game's own menus\n"
                "#        always use a (Cross), b (Circle), start, the D-pad and the sticks.\n"
                "# mouse_*: one N64 button per mouse button (a, b, z, start, l, r, c_up, c_down,\n"
                "#        c_left, c_right, d_up, d_down, d_left, d_right, or none).\n";
        body << "#\n# The N64 style's controls.\n";
        for (const auto& entry : binding_defaults()) {
            body << entry.first << " = " << entry.second << "\n";
        }
        body << "\n# The Modern style's controls: modern_ before the same names.\n";
        for (const auto& entry : binding_defaults(true)) {
            body << "modern_" << entry.first << " = " << entry.second << "\n";
        }
        std::string publish_error;
        if (!publish(path, join_lines(split_lines(body.str()), true), false, publish_error)) {
            error = publish_error + "; using the default settings";
            return false;
        }
        return true;
    }
    bool ok = true;
    style_missing = true;
    if (has_bom(text)) {
        text.erase(0, 3);
    }
    for (std::string line : split_lines(text)) {
        size_t hash = line.find('#');
        if (hash != std::string::npos) {
            line.erase(hash);
        }
        if (trim(line).empty()) {
            continue;
        }
        // The format version is not a setting; file_version_of reads it.
        const size_t equals = line.find('=');
        if (equals != std::string::npos && lower(trim(line.substr(0, equals))) == "version") {
            continue;
        }
        std::string line_error;
        if (!apply_setting(line, line_error) && ok) {
            ok = false;
            error = line_error + " (in settings.cfg)";
        }
    }
    std::string bad_version;
    const int file_version = file_version_of(text, bad_version);
    if (file_version == unreadable_version) {
        ok = false;
        error = "Bad value for version: " + bad_version + " (in settings.cfg); menu changes will not be "
            "saved until it is fixed, so the file is kept";
    }
    else if (file_version > settings_version) {
        // Written by a newer game: keep the file as it is. Menu changes are not saved (save_settings).
        ok = false;
        error = "settings.cfg is from a newer version of the game (format " + std::to_string(file_version) +
            ", this one reads " + std::to_string(settings_version) + "); settings it does not know are "
            "ignored and menu changes will not be saved, so the file is kept";
    }
    // A file that takes no save: the question would come back at every start.
#ifdef _WIN32
    const bool read_only = (GetFileAttributesW(path.c_str()) & FILE_ATTRIBUTE_READONLY) != 0;
#else
    const bool read_only = access(path.c_str(), W_OK) != 0 && errno != ENOENT;
#endif
    if (file_version > settings_version || read_only) {
        style_missing = false;
    }
    return ok;
}

std::string sp::setting_text(const Settings& values, const std::string& key) {
    if (key == "volume") return std::to_string(values.volume);
    if (key == "fullscreen") return !values.fullscreen ? "no" : values.borderless ? "borderless" : "yes";
    if (key == "msaa") return std::to_string(values.msaa);
    if (key == "resolution") return values.resolution;
    if (key == "filter") return values.filter;
    if (key == "aspect") return values.aspect;
    if (key == "framerate") return values.framerate;
    if (key == "control_style") return values.control_style;
    if (key == "modern_invert_look") return values.modern_invert_look ? "yes" : "no";
    if (key == "sticks") return values.sticks;
    if (key == "invert_look") return values.invert_look ? "yes" : "no";
    if (key == "api") return values.api;
    if (key == "gpu") return values.gpu;
    if (key == "monitor") return values.monitor;
    if (key == "start") return values.start;
    if (key == "fps_counter") return values.fps_counter ? "on" : "off";
    if (key == "fxaa") return values.fxaa ? "on" : "off";
    if (key == "pad_stick") return values.pad_stick;
    if (key == "pad_c_stick") return values.pad_c_stick;
    if (key == "mouse") return values.mouse ? "on" : "off";
    if (key == "mouse_sensitivity") return std::to_string(values.mouse_sensitivity);
    if (key == "mouse_invert_y") return values.mouse_invert_y ? "yes" : "no";
    if (key == "turn_sensitivity") return std::to_string(values.turn_sensitivity);
    if (key == "look_sensitivity") return std::to_string(values.look_sensitivity);
    if (key == "deadzone") return std::to_string(values.deadzone);
    if (key == "log_level") return values.log_verbose ? "verbose" : "normal";
    if (auto it = values.bindings.find(key); it != values.bindings.end()) return it->second;
    return {};
}

bool sp::save_settings(const std::vector<std::string>& keys, std::string& error, bool wait_for_lock, bool* lock_busy,
    const Settings* from) {
    // The values: a copy made by the caller (the menu's saver thread), or the settings in use.
    const Settings& values = from != nullptr ? *from : current;
    auto value_of = [&values](const std::string& key) { return setting_text(values, key); };
    if (settings_path.empty()) {
        error = "Settings were not loaded, so they cannot be saved.";
        return false;
    }
    // One save at a time across every copy of the game, in any Windows session: settings.cfg.lock is
    // held open with no sharing from the read to the rename (this one and later versions keep the
    // name), so a save never replaces a file another copy wrote meanwhile. The file goes away on close,
    // and Windows closes it if the game dies.
    std::filesystem::path lock_path = settings_path;
    lock_path += ".lock";
#ifndef _WIN32
    // Linux: a lock on the open file. The file stays: taking it away could split two waiting copies
    // over two files. The system lets the lock go if the game dies.
    if (lock_busy != nullptr) {
        *lock_busy = false;
    }
    struct CloseLock { int fd; ~CloseLock() { if (fd >= 0) close(fd); } }
        close_lock{ open(lock_path.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0666) };
    int lock_code = close_lock.fd < 0 ? errno : 0;
    for (int attempt = 0; close_lock.fd >= 0; attempt++) {
        lock_code = flock(close_lock.fd, LOCK_EX | LOCK_NB) == 0 ? 0 : errno;
        if ((lock_code != EWOULDBLOCK && lock_code != EINTR) || attempt == (wait_for_lock ? 49 : 0)) {
            break;
        }
        Sleep(100);
    }
    if (lock_code != 0) {
        if (lock_busy != nullptr) {
            *lock_busy = lock_code == EWOULDBLOCK || lock_code == EINTR;
        }
        error = "Could not lock " + name_of(lock_path) + " (error " + std::to_string(lock_code) + "); settings not saved";
        return false;
    }
#else
    HANDLE lock = INVALID_HANDLE_VALUE;
    if (lock_busy != nullptr) {
        *lock_busy = false;
    }
    for (int attempt = 0; attempt < (wait_for_lock ? 50 : 1); attempt++) {
        lock = CreateFileW(lock_path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
            // OPEN_REPARSE_POINT: a link with this name is opened (and removed) itself, never its target.
            FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (lock != INVALID_HANDLE_VALUE || GetLastError() != ERROR_SHARING_VIOLATION || !wait_for_lock) {
            break;
        }
        Sleep(100);
    }
    if (lock == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError();
        if (lock_busy != nullptr) {
            *lock_busy = code == ERROR_SHARING_VIOLATION;
        }
        error = "Could not lock " + name_of(lock_path) + " (error " + std::to_string(code) + "); settings not saved";
        return false;
    }
    struct CloseLock { HANDLE handle; ~CloseLock() { CloseHandle(handle); } } close_lock{ lock };
#endif
    // A file that exists but cannot be read must not be replaced by a shorter one.
    std::string old_text;
    DWORD code = 0;
    const ReadResult read = read_whole(settings_path, old_text, code);
    if (read == ReadResult::Failed) {
        error = "Could not read " + name_of(settings_path) + " (error " + std::to_string(code) + "); settings not saved";
        return false;
    }
    // The version comes from the file as read now, not as loaded: another copy of the game may
    // have written it since.
    // A byte order mark is put back in front of the saved file; the lines are read without it.
    const bool bom = has_bom(old_text);
    const std::string body_text = bom ? old_text.substr(3) : old_text;
    std::string bad_version;
    const int file_version = read == ReadResult::Ok ? file_version_of(body_text, bad_version) : settings_version;
    if (file_version == unreadable_version) {
        error = "Bad value for version: " + bad_version + " in " + name_of(settings_path) +
            "; settings not saved, the file is kept";
        return false;
    }
    if (file_version > settings_version) {
        error = name_of(settings_path) + " is from a newer version of the game; settings not saved, the file is kept";
        return false;
    }
    std::vector<std::string> lines = split_lines(body_text);
    const bool crlf = body_text.find('\n') == std::string::npos || body_text.find("\r\n") != std::string::npos;
    if (read == ReadResult::Ok && file_version < settings_version) {
        // Migration: keep the file as it was first, once per old format (an existing backup is kept).
        std::filesystem::path backup = settings_path;
        backup += ".v" + std::to_string(file_version) + ".bak";
        std::error_code exists_error;
        // symlink_status: a link (which could point back at settings.cfg) is not a backup.
        const std::filesystem::file_status backup_status = std::filesystem::symlink_status(backup, exists_error);
        const bool backup_exists = std::filesystem::exists(backup_status);
        // A missing backup is the normal case (MSVC also sets the error code for it).
        if (exists_error && backup_status.type() != std::filesystem::file_type::not_found) {
            error = "Could not check " + name_of(backup) + "; settings not saved";
            return false;
        }
        if (backup_exists && !std::filesystem::is_regular_file(backup_status)) {
            error = name_of(backup) + " is not a file; settings not saved";
            return false;
        }
        if (!backup_exists) {
            std::string backup_error;
            if (!publish(backup, old_text, false, backup_error)) {
                error = backup_error + "; settings not saved";
                return false;
            }
        }
        // Steps from one format to the next go here. 0 to 1 only adds the version line below.
    }
    // The version line: replace it (keeping a comment after it), or add it above the first setting.
    {
        const std::string version_line = "version = " + std::to_string(settings_version);
        bool found = false;
        for (std::string& line : lines) {
            const size_t hash = line.find('#');
            const std::string body = hash == std::string::npos ? line : line.substr(0, hash);
            const size_t equals = body.find('=');
            if (equals != std::string::npos && lower(trim(body.substr(0, equals))) == "version") {
                line = hash == std::string::npos ? version_line : version_line + "  " + line.substr(hash);
                found = true;
            }
        }
        if (!found) {
            lines.insert(lines.begin() + (std::ptrdiff_t)version_insert_at(lines),
                { "# Format of this file. The game sets it; do not change it.", version_line, "" });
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
    const std::string new_text = (bom ? std::string(utf8_bom) : std::string()) + join_lines(lines, crlf);
    if (new_text.size() > max_file_size) {
        error = name_of(settings_path) + " would grow past 1 MB; settings not saved";
        return false;
    }
    // A file that was missing is created, never replacing one that appeared since the read; a file
    // that was read is replaced only if it still holds what was read.
    return publish(settings_path, new_text, read == ReadResult::Ok, error, &old_text);
}
