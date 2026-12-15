#include "sp_settings.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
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
        "# Gamepad aim stick dead zone, in percent of a full push (0 to 50). The stick does nothing\n"
        "# until pushed this far, so a worn stick that drifts stays still; past it the push starts\n"
        "# slow and still reaches full speed (0 and 5 leave only the game's own small dead zone).\n"
        "# Raise it if the view creeps on its own; lower it for a lighter touch.\n"
        "deadzone = 15\n"
        "\n"
        "# Log detail: normal, or verbose (adds player 1's gamepad changes and a frame-rate line\n"
        "# once a second to logs\\southpark.log, for a bug report; up to about 15 MB an hour of\n"
        "# play, with no cap: set it back afterwards).\n"
        "log_level = normal\n"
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

namespace {
    enum class ReadResult { Ok, Missing, Failed };
    constexpr size_t max_file_size = 1024 * 1024; // no settings file is this big; reads and saves both stop here

    // Read the whole file. Unlike an ifstream, this tells a missing file from one that exists
    // but cannot be read, and a read error from the end of the file.
    ReadResult read_whole(const std::filesystem::path& path, std::string& text, DWORD& code) {
        text.clear();
        code = 0;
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
    bool publish(const std::filesystem::path& path, const std::string& text, bool replace, std::string& error) {
        std::filesystem::path temp;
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
            error = "Could not create " + temp.string() + " (error " + std::to_string(code) + ")";
            return false;
        }
        std::string failure;
        DWORD written = 0;
        if (!WriteFile(file, text.data(), (DWORD)text.size(), &written, nullptr)) {
            failure = "Could not write " + temp.string() + " (error " + std::to_string(GetLastError()) + ")";
        }
        else if (written != text.size()) {
            failure = "Could not write " + temp.string() + " (" + std::to_string(written) + " of " +
                std::to_string(text.size()) + " bytes written)";
        }
        else if (!FlushFileBuffers(file)) {
            failure = "Could not write " + temp.string() + " (error " + std::to_string(GetLastError()) + ")";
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
                    ? path.string() + " appeared while it was being written; it was not replaced"
                    : "Could not replace " + path.string() + " (error " + std::to_string(code) + ")";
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
            error = "Could not close " + path.string() + " (error " + std::to_string(GetLastError()) + ")";
            return false;
        }
        return true;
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
}

bool sp::load_settings(const std::filesystem::path& config_dir, std::string& error) {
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
        error = "Could not read " + path.string() + " (error " + std::to_string(code) +
            "); using the default settings, the file is kept";
        return false;
    }
    if (read == ReadResult::Missing) {
        std::ostringstream body;
        body << default_file;
        body << "\n# Controls. Up to 4 names per line, separated by commas.\n"
                "# key_*: keyboard keys by name (a, 1, space, return, up, left shift, f5, ...).\n"
                "# pad_*: gamepad controls (a, b, x, y, start, leftshoulder, rightshoulder,\n"
                "#        leftstick, rightstick, lefttrigger, righttrigger, dpup, dpdown, dpleft, dpright).\n"
                "#        PlayStation names: a = Cross, b = Circle, x = Square, y = Triangle,\n"
                "#        leftshoulder = L1, lefttrigger = L2, leftstick = L3 (R likewise).\n"
                "#        Back (Select) and Guide (PS) open the settings menu. The game's own menus\n"
                "#        always use a (Cross), b (Circle), start, the D-pad and the sticks.\n"
                "# mouse_*: one N64 button per mouse button (a, b, z, start, l, r, c_up, c_down,\n"
                "#        c_left, c_right, d_up, d_down, d_left, d_right, or none).\n";
        for (const auto& entry : binding_defaults()) {
            body << entry.first << " = " << entry.second << "\n";
        }
        std::string publish_error;
        if (!publish(path, join_lines(split_lines(body.str()), true), false, publish_error)) {
            error = publish_error + "; using the default settings";
            return false;
        }
        return true;
    }
    bool ok = true;
    for (std::string line : split_lines(text)) {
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
        if (key == "filter") return current.filter;
        if (key == "aspect") return current.aspect;
        if (key == "framerate") return current.framerate;
        if (key == "sticks") return current.sticks;
        if (key == "invert_look") return current.invert_look ? "yes" : "no";
        if (key == "api") return current.api;
        if (key == "gpu") return current.gpu;
        if (key == "monitor") return current.monitor;
        if (key == "start") return current.start;
        if (key == "fps_counter") return current.fps_counter ? "on" : "off";
        if (key == "fxaa") return current.fxaa ? "on" : "off";
        if (key == "pad_stick") return current.pad_stick;
        if (key == "pad_c_stick") return current.pad_c_stick;
        if (key == "mouse") return current.mouse ? "on" : "off";
        if (key == "mouse_sensitivity") return std::to_string(current.mouse_sensitivity);
        if (key == "mouse_invert_y") return current.mouse_invert_y ? "yes" : "no";
        if (key == "turn_sensitivity") return std::to_string(current.turn_sensitivity);
        if (key == "look_sensitivity") return std::to_string(current.look_sensitivity);
        if (key == "deadzone") return std::to_string(current.deadzone);
        if (key == "log_level") return current.log_verbose ? "verbose" : "normal";
        if (auto it = current.bindings.find(key); it != current.bindings.end()) return it->second;
        return {};
    };
    if (settings_path.empty()) {
        error = "Settings were not loaded, so they cannot be saved.";
        return false;
    }
    // A file that exists but cannot be read must not be replaced by a shorter one.
    std::string old_text;
    DWORD code = 0;
    const ReadResult read = read_whole(settings_path, old_text, code);
    if (read == ReadResult::Failed) {
        error = "Could not read " + settings_path.string() + " (error " + std::to_string(code) + "); settings not saved";
        return false;
    }
    std::vector<std::string> lines = split_lines(old_text);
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
    const bool crlf = old_text.find('\n') == std::string::npos || old_text.find("\r\n") != std::string::npos;
    const std::string new_text = join_lines(lines, crlf);
    if (new_text.size() > max_file_size) {
        error = settings_path.string() + " would grow past 1 MB; settings not saved";
        return false;
    }
    // A file that was missing is created, never replacing one that appeared since the read.
    return publish(settings_path, new_text, read == ReadResult::Ok, error);
}
