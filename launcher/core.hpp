// The launcher's work without a window: game description, settings file, programs, Steam entry, updates.
#pragma once

#include <algorithm>
#include <cerrno>
#include <climits>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "json.hpp"

namespace core {
namespace fs = std::filesystem;
using json = nlohmann::json;
using Values = std::map<std::string, std::string>;

inline std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return s;
}

inline std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

inline std::string read_file(const fs::path& path) {
    std::error_code bad;
    const uintmax_t size = fs::file_size(path, bad);
    std::ifstream in(path, std::ios::binary);
    std::string out(bad ? 0 : size, 0);
    // All of it or an error: a part of settings.cfg would be written back as the whole file.
    if (bad || !in || !in.read(out.data(), size)) throw std::runtime_error("Could not read " + path.string());
    return out;
}

// Through a temporary file, so a full disk or a stop in the middle keeps the old file.
inline void write_file(const fs::path& path, const std::string& text) {
    const fs::path temp = path.string() + ".new";
    const int fd = open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    size_t done = 0;
    while (fd >= 0 && done < text.size()) {
        const ssize_t n = write(fd, text.data() + done, text.size() - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        done += n;
    }
    const bool good = fd >= 0 && done == text.size() && fsync(fd) == 0;
    if (fd >= 0) close(fd);
    if (!good || rename(temp.c_str(), path.c_str()) != 0) {
        const std::string why = strerror(errno);
        unlink(temp.c_str());
        throw std::runtime_error("Could not write " + path.string() + ": " + why);
    }
}

// ---------------------------------------------------------------- settings.cfg ("key = value", '#' comments)

inline std::string line_key(const std::string& line) {
    const std::string text = line.substr(0, line.find('#'));
    const size_t equals = text.find('=');
    return equals == std::string::npos ? "" : lower(trim(text.substr(0, equals)));
}

inline Values parse_ini(const std::string& text) {
    Values out;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        const std::string key = line_key(line);
        if (!key.empty()) {
            const std::string body = line.substr(0, line.find('#'));
            out[key] = trim(body.substr(body.find('=') + 1));
        }
    }
    return out;
}

// Changes only the given keys; every other line stays as it is.
inline std::string edit_ini(const std::string& text, Values changes) {
    const char* end = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    std::string out;
    std::istringstream in(text);
    std::set<std::string> done;
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string key = line_key(line);
        if (auto change = changes.find(key); !key.empty() && change != changes.end()) {
            line = key + " = " + change->second;
            done.insert(key);
        }
        out += line + end;
    }
    for (const auto& [key, value] : changes) if (!done.count(key)) out += key + " = " + value + end;
    return out;
}

inline std::vector<std::string> split_list(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    for (std::string name; std::getline(in, name, ',');) if (!trim(name).empty()) out.push_back(trim(name));
    return out;
}

// The changes that give `pressed` to the action `key`. One control does one thing: the action that had it
// loses it, and if nothing is left there, it gets this one's old controls.
inline Values rebind(const json& actions, const Values& now, const std::string& key, const std::string& pressed,
                     const std::function<bool(const std::string&, const std::string&)>& same) {
    const auto join = [&](std::vector<std::string> names) {
        std::string out;
        for (const std::string& name : names) out += (out.empty() ? "" : ", ") + name;
        return out;
    };
    const auto without = [&](const std::string& of) {
        std::vector<std::string> names = split_list(now.count(of) ? now.at(of) : "");
        std::erase_if(names, [&](const std::string& name) { return same(name, pressed); });
        return names;
    };
    Values out{ { key, pressed } };
    std::vector<std::string> spare = without(key);
    for (const auto& action : actions) {
        const std::string other = lower(action.at("key"));
        std::vector<std::string> left = without(other);
        if (other == key || !now.count(other) || left.size() == split_list(now.at(other)).size()) continue;
        if (left.empty()) left.swap(spare);
        out[other] = join(left);
    }
    return out;
}

// ---------------------------------------------------------------- a game: its folder and recomplauncher.json

struct Game {
    fs::path folder, data;
    json about;
    std::string title, subtitle, version;
    Values values;          // of the settings file, defaults filled in
    bool settings_exist = false;
    std::string settings_error;
    bool rom_refused = false;   // it ended with code 3: its copy of the ROM is missing or damaged

    std::string fill(std::string text, const std::string& rom = "") const {
        for (const auto& [mark, value] : { std::pair<std::string, std::string>{ "{data}", data.string() }, { "{game}", rom } }) {
            for (size_t at = 0; (at = text.find(mark, at)) != std::string::npos; at += value.size()) text.replace(at, mark.size(), value);
        }
        return text;
    }

    // The Linux program of a step: the first name in the list that is here and is no .exe.
    fs::path program(const char* step) const {
        for (const auto& name : about.at(step).at("program")) {
            const fs::path path = folder / name.get<std::string>();
            if (path.extension() != ".exe" && fs::exists(path)) return path;
        }
        throw std::runtime_error("The game's program is missing in " + folder.string());
    }

    std::vector<std::string> command(const char* step, const std::string& rom = "") const {
        std::vector<std::string> out{ program(step).string() };
        for (const auto& arg : about.at(step).at("args")) {
            const std::string text = arg;
            // Without a ROM the setup step checks the copy it already has.
            if (rom.empty() && text.find("{game}") != std::string::npos) continue;
            out.push_back(fill(text, rom));
        }
        return out;
    }

    int setup_files() const {   // how many of the setup's files are here; -1 = all
        int have = 0, all = 0;
        for (const auto& file : about.at("prepare").at("done")) {
            all++;
            have += fs::exists(fill(file.get<std::string>()));
        }
        return have == all ? -1 : have;
    }

    std::vector<std::string> rom_types() const {
        std::vector<std::string> out;
        for (const auto& format : about.at("inputs").at(0).at("formats"))
            for (const auto& type : format.value("extensions", json::array())) out.push_back("." + lower(type.get<std::string>()));
        return out;
    }

    fs::path settings_file() const { return fill(about.at("config").at(0).at("file").at(0).at("path").get<std::string>()); }

    void load_settings() {
        values.clear();
        settings_error.clear();
        for (const auto& setting : about.value("settings", json::array())) {
            const json defaults = setting.value("defaults", json::object());   // named: items() keeps a reference
            for (const auto& [key, value] : defaults.items()) values[lower(key)] = value;
        }
        try {
            settings_exist = fs::exists(settings_file());
            if (settings_exist) {
                for (const auto& [key, value] : parse_ini(read_file(settings_file()))) values[key] = value;
            }
            else {   // what a new settings file starts with
                for (const auto& [key, value] : new_values()) values[key] = value;
            }
        }
        catch (const std::exception& e) {
            settings_error = e.what();
        }
    }

    Values new_values() const {
        Values out;
        const json start = about.at("config").at(0).value("new", json::object());
        for (const auto& [key, value] : start.items()) out[lower(key)] = value;
        return out;
    }

    void change(const Values& changes) {
        const fs::path file = settings_file();
        Values all = changes;
        std::string text;
        if (fs::exists(file)) {
            text = read_file(file);
        }
        else {
            fs::create_directories(file.parent_path());
            all.merge(new_values());   // merge keeps the player's choice
        }
        write_file(file, edit_ini(text, all));
        load_settings();
    }

    bool applies(const json& setting) const {
        const json when = setting.value("when", json::object());
        for (const auto& [key, value] : when.items()) {
            const auto now = values.find(lower(key));
            if (now == values.end() || lower(now->second) != lower(value.get<std::string>())) return false;
        }
        return true;
    }

    std::string exit_message(int code) const {   // empty: a normal end
        const std::string text = about.value("exit_codes", json::object()).value(std::to_string(code), std::string());
        if (code == 0 || text == "ok") return "";
        if (!text.empty()) return text;
        return "The game stopped with code " + std::to_string(code) + ". The log is in " + (data / "logs").string() + ".";
    }
};

// games.json: {"games": [{"folder": "..", "data": "userdata"}]}, folders relative to that file.
// "settings": more of recomplauncher.json's settings, for what RecompLauncher does not know (gamepad buttons).
inline std::vector<Game> load_games(const fs::path& list) {
    std::vector<Game> out;
    const json games = json::parse(read_file(list));
    for (const auto& entry : games.at("games")) {
        Game game;
        game.folder = fs::weakly_canonical(list.parent_path() / entry.at("folder").get<std::string>());
        game.data = game.folder / entry.value("data", std::string("userdata"));
        game.about = json::parse(read_file(game.folder / "recomplauncher.json"));
        for (const auto& setting : entry.value("settings", json::array())) game.about["settings"].push_back(setting);
        const std::string name = game.about.at("name");
        const size_t colon = name.find(": ");
        game.title = name.substr(0, colon);
        if (colon != std::string::npos) game.subtitle = name.substr(colon + 2);
        const fs::path version = game.folder / "launcher" / "version.txt";
        if (fs::exists(version)) game.version = trim(read_file(version));
        game.load_settings();
        out.push_back(std::move(game));
    }
    if (out.empty()) throw std::runtime_error("No game in " + list.string());
    return out;
}

// ---------------------------------------------------------------- programs

struct Result { int code = -1; std::string output; };

// Runs a program without a shell and waits. Only its normal output is kept: under Steam the loader writes
// overlay warnings to stderr. Exit code 127: it could not start. A signal: 128 + its number.
inline Result run(const std::vector<std::string>& command, bool capture = true, const Values& environment = {}) {
    int ends[2] = { -1, -1 };
    if (capture && pipe2(ends, O_CLOEXEC) != 0) return {};
    std::vector<char*> args;
    for (const std::string& arg : command) args.push_back(const_cast<char*>(arg.c_str()));
    args.push_back(nullptr);
    // Built before fork: with a second thread, only async-signal-safe calls are allowed after it.
    std::vector<std::string> env_text;
    for (char** e = environ; *e != nullptr; e++) {
        const std::string text = *e;
        if (!environment.count(text.substr(0, text.find('=')))) env_text.push_back(text);
    }
    for (const auto& [key, value] : environment) env_text.push_back(key + "=" + value);
    std::vector<char*> env;
    for (std::string& text : env_text) env.push_back(text.data());
    env.push_back(nullptr);

    const pid_t child = fork();
    if (child == 0) {
        if (capture) dup2(ends[1], 1);
        execvpe(args[0], args.data(), env.data());
        _exit(127);
    }
    Result out;
    if (capture) close(ends[1]);
    if (child < 0) {
        if (capture) close(ends[0]);
        return out;
    }
    if (capture) {
        char buffer[4096];
        for (;;) {
            const ssize_t n = read(ends[0], buffer, sizeof buffer);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            if (out.output.size() < (16u << 20)) out.output.append(buffer, n);
        }
        close(ends[0]);
    }
    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
    out.code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    return out;
}

// ---------------------------------------------------------------- menu entry and Steam

// A path as one argument of a desktop file's Exec line: quoted, then escaped once more as a string value.
inline std::string desktop_exec(const std::string& path) {
    std::string out = "\"";
    for (char c : path) {
        if (c == '"' || c == '`' || c == '$') out += std::string("\\\\") + c;
        else if (c == '\\') out += "\\\\\\\\";
        else if (c == '%') out += "%%";
        else out += c;
    }
    return out + "\"";
}

inline std::string desktop_text(const std::string& name, const fs::path& launcher, const fs::path& icon) {
    return "[Desktop Entry]\nType=Application\nName=" + name + "\nExec=" + desktop_exec(launcher.string()) +
           "\nIcon=" + icon.string() + "\nTerminal=false\nCategories=Game;\n";
}

inline std::string url_encode(const std::string& text) {
    std::string out;
    char code[4];
    for (unsigned char c : text) {
        if (isalnum(c) || strchr("-_.~", c) != nullptr) out += (char)c;
        else { snprintf(code, sizeof code, "%%%02X", c); out += code; }
    }
    return out;
}

inline fs::path desktop_folder() {
    const char* data = getenv("XDG_DATA_HOME");
    const char* home = getenv("HOME");
    if (data != nullptr && data[0] == '/') return fs::path(data) / "applications";
    if (home == nullptr) throw std::runtime_error("HOME is not set.");
    return fs::path(home) / ".local/share/applications";
}

inline fs::path desktop_file(const Game& game) {
    std::string name;
    for (char c : lower(game.title + "-" + game.subtitle)) name += isalnum((unsigned char)c) ? c : '-';
    return desktop_folder() / (name + ".desktop");
}

// The menu entry, then Steam's own "add a non-Steam game" link, as SteamOS does it. Returns what the player must know.
inline std::string add_to_steam(const Game& game, const fs::path& launcher) {
    if (launcher.string().find('%') != std::string::npos)
        throw std::runtime_error("The folder's name holds a % sign, and menu entries cannot start such a path. Rename the folder, then try again.");
    const fs::path file = desktop_file(game);
    fs::create_directories(file.parent_path());
    write_file(file, desktop_text(game.title + (game.subtitle.empty() ? "" : ": " + game.subtitle), launcher, launcher.parent_path() / "launcher/icon.svg"));
    chmod(file.c_str(), 0755);
    if (run({ "sh", "-c", "command -v steam" }).code != 0)
        return "The game is in your application menu now. Steam was not found on this system.";
    if (run({ "pgrep", "-x", "steam" }).code != 0)
        return "The game is in your application menu now. Steam is not running: start Steam, then press this button again.";
    std::ofstream("/tmp/addnonsteamgamefile").flush();   // Steam accepts the link only with this file
    if (run({ "steam", "steam://addnonsteamgame/" + url_encode(file.string()) }).code != 0)
        return "The game is in your application menu now, but Steam did not take it. In Steam, use Games > Add a Non-Steam Game.";
    return "Sent to Steam. Look in your Library under Non-Steam. The game is in your application menu too.";
}

// ---------------------------------------------------------------- updates

// 0.3.6-test4 is older than 0.3.6; a text without 3 numbers is older than everything.
inline std::vector<int> version_parts(std::string text) {
    if (!text.empty() && (text[0] == 'v' || text[0] == 'V')) text.erase(0, 1);
    int a = -1, b = -1, c = -1, used = 0;
    if (sscanf(text.c_str(), "%d.%d.%d%n", &a, &b, &c, &used) != 3) return { -1, -1, -1, 0 };
    return { a, b, c, text.size() == (size_t)used ? 1 : 0 };
}

struct Update { std::string version, name, url, sha256; uint64_t size = 0; };

// The answer of GitHub's releases/latest. An empty name: that release has no Linux package.
inline Update read_release(const std::string& text) {
    const json release = json::parse(text);
    Update out;
    out.version = release.at("tag_name");
    const std::string tail = "-Linux-x86_64.tar.xz", hash = "sha256:";
    for (const auto& asset : release.at("assets")) {
        const std::string name = asset.at("name");
        if (name.size() <= tail.size() || name.compare(name.size() - tail.size(), tail.size(), tail) != 0) continue;
        const std::string digest = asset.contains("digest") && asset["digest"].is_string() ? asset["digest"].get<std::string>() : "";
        if (digest.rfind(hash, 0) != 0) throw std::runtime_error("GitHub gives no checksum for the Linux package, so it is not used.");
        out.name = name;
        out.url = asset.at("browser_download_url");
        out.sha256 = digest.substr(hash.size());
        out.size = asset.at("size");
        break;
    }
    return out;
}

inline std::vector<std::string> curl(std::vector<std::string> more) {
    std::vector<std::string> out{ "curl", "-fsSL", "--connect-timeout", "15", "-A", "recomp-launcher" };
#ifndef LAUNCHER_TEST
    out.insert(out.end(), { "--proto", "=https" });
#endif
    out.insert(out.end(), more.begin(), more.end());
    return out;
}

inline Update check_update(const std::string& repo) {
    std::string api = "https://api.github.com";
#ifdef LAUNCHER_TEST
    if (const char* test = getenv("LAUNCHER_TEST_API")) api = test;   // test.sh: a local server in GitHub's place
#endif
    const Result got = run(curl({ "-m", "30", api + "/repos/" + repo + "/releases/latest" }));
    if (got.code == 127) throw std::runtime_error("The program \"curl\" is missing. Install it to check for updates.");
    if (got.code != 0) throw std::runtime_error("Could not reach GitHub. Check the network and try again.");
    try { return read_release(got.output); }
    catch (const json::exception&) { throw std::runtime_error("GitHub sent an answer that the launcher cannot read. Try again later."); }
}

inline fs::path update_folder(const Game& game) { return game.folder / ".update"; }

// One launcher at a time in .update: a lock on the game's folder, free again when this ends.
struct Lock {
    int fd;
    bool held;
    explicit Lock(const Game& game) : fd(open(game.folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC)), held(fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) == 0) {}
    ~Lock() { if (fd >= 0) close(fd); }
    Lock(const Lock&) = delete;
};

// There while files are exchanged. Found at start: an update stopped in the middle, so old and new files are mixed.
inline fs::path update_marker(const Game& game) { return update_folder(game) / "swapping"; }

// Downloads, checks and unpacks into .update, then trades each file or folder of the package with the one in use.
// A failed trade is undone. Saves, settings and the ROM are not in the package, so they are never touched.
inline void install_update(const Game& game, const Update& update) {
    const Lock lock(game);
    if (!lock.held) throw std::runtime_error("Another launcher window is updating this game.");
    const fs::path work = update_folder(game), pack = work / "package.tar.xz", fresh = work / "new", marker = update_marker(game);
    const bool mixed = fs::exists(marker);
    const std::string same = mixed ? " The update is still unfinished." : " Your version is unchanged.";
    fs::path top;
    std::vector<fs::path> names;
    try {
        fs::create_directories(work);
        if (run(curl({ "--speed-limit", "1000", "--speed-time", "60", "-o", pack.string(), update.url })).code != 0)
            throw std::runtime_error("The download failed." + same);
        const std::string sum = run({ "sha256sum", "--", pack.string() }).output;
        if (update.sha256.size() != 64 || sum.compare(0, 64, update.sha256) != 0)
            throw std::runtime_error("The download is damaged (wrong checksum)." + same);
        fs::remove_all(fresh);
        fs::create_directories(fresh);
        if (run({ "tar", "--no-same-owner", "-xJf", pack.string(), "-C", fresh.string() }).code != 0)
            throw std::runtime_error("Could not unpack the download." + same);
        int count = 0;
        for (const auto& entry : fs::directory_iterator(fresh)) {
            top = entry.path();
            count++;
        }
        if (count != 1 || !fs::exists(top / "recomplauncher.json") || !fs::exists(top / "launcher/games.json") || fs::exists(top / game.data.filename()))
            throw std::runtime_error("The download does not hold the files of this game." + same);
        for (const auto& entry : fs::directory_iterator(top)) names.push_back(entry.path().filename());
        // "launcher" last: it holds the version number.
        std::stable_partition(names.begin(), names.end(), [](const fs::path& name) { return name != "launcher"; });
        write_file(marker, "");
    }
    catch (...) {   // a full disk must not stay full: the game could not save
        std::error_code ignored;
        fs::remove(pack, ignored);
        fs::remove_all(fresh, ignored);
        throw;
    }
    sync();   // the new files are on the disk before their names change

    std::vector<std::pair<fs::path, bool>> done;   // name, was there before
    for (const fs::path& name : names) {
        const bool had = fs::exists(fs::symlink_status(game.folder / name));
        if (renameat2(AT_FDCWD, (top / name).c_str(), AT_FDCWD, (game.folder / name).c_str(), had ? RENAME_EXCHANGE : RENAME_NOREPLACE) == 0) {
            done.push_back({ name, had });
            continue;
        }
        const std::string why = strerror(errno);
        bool undone = true;
        for (const auto& [back, before] : done)
            undone &= renameat2(AT_FDCWD, (game.folder / back).c_str(), AT_FDCWD, (top / back).c_str(), before ? RENAME_EXCHANGE : RENAME_NOREPLACE) == 0;
        sync();
        if (undone && !mixed) fs::remove(marker);
        throw std::runtime_error("Could not replace " + name.string() + " (" + why + ")." +
            (undone ? same : " Please unpack the download from GitHub again and delete the folder .update."));
    }
    sync();   // all of it is on the disk before the old version may go
    fs::remove(marker);
}

// At start: true when an update stopped in the middle. Its folder stays then.
inline bool clean_update(const Game& game) {
    const Lock lock(game);
    if (!lock.held) return false;   // another launcher is at work
    if (fs::exists(update_marker(game))) return true;
    std::error_code ignored;
    fs::remove_all(update_folder(game), ignored);
    return false;
}

}   // namespace core
