// The two control styles' settings, without the game. Each style keeps its own controls.
// build.bat control_style_test, then build/control_style_test.exe: prints "ok" or the failed line.
// With the path of a settings.cfg from v0.3.1: also checks that reading it keeps it byte for byte.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "sp_settings.h"

#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

static std::vector<std::string> changed;
static void note(const char* key) { changed.emplace_back(key); }
static std::string& bound(const char* name) { return sp::settings().bindings[sp::control_key(sp::settings(), name)]; }
static std::string contents(const std::filesystem::path& path) {
    std::ifstream in{ path, std::ios::binary };
    return { std::istreambuf_iterator<char>(in), {} };
}

int main(int argc, char** argv) {
    const auto folder = std::filesystem::temp_directory_path() / "sp_control_style_test";
    const auto file = folder / "settings.cfg";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    const sp::Settings defaults = sp::settings();
    std::string error;
    // Reads `text` as settings.cfg, as at a start of the game.
    auto start = [&](const std::string& text) {
        std::ofstream{ file, std::ios::binary } << text;
        sp::settings() = defaults;
        changed.clear();
        return sp::load_settings(folder, error);
    };

    // Both tables list the same controls.
    const auto& n64 = sp::binding_defaults();
    const auto& modern = sp::binding_defaults(true);
    CHECK(n64.size() == modern.size());
    for (size_t i = 0; i < n64.size(); i++) {
        CHECK(n64[i].first == modern[i].first);
    }

    // A new player: Modern, in this run and in the file written, which holds both sets.
    CHECK(sp::load_settings(folder, error));
    for (int run = 0; run < 2; run++) {
        CHECK(sp::settings().control_style == "modern" && sp::settings().bindings == defaults.bindings);
        CHECK(bound("key_c_up") == "w" && bound("pad_r") == "a");
        CHECK(start(contents(file)));
    }

    // RecompLauncher's file for a new player.
    CHECK(start("volume = 50\n") && sp::control_style_missing());
    CHECK(!start("version = 99\nvolume = 50\n") && !sp::control_style_missing());
    CHECK(start("volume = 50\n"));
    const auto write = std::filesystem::perms::owner_write | std::filesystem::perms::group_write | std::filesystem::perms::others_write;
    std::filesystem::permissions(file, write, std::filesystem::perm_options::remove);
    CHECK(sp::load_settings(folder, error) && !sp::control_style_missing());
    std::filesystem::permissions(file, write, std::filesystem::perm_options::add);
    CHECK(start("volume = 50\n") && sp::apply_setting(" Control_Style = modern", error) && !sp::control_style_missing());
    CHECK(start("control_style=modern\n") && bound("key_a") == "e" && !sp::control_style_missing());

    // An older player's file: N64, with their controls; Modern's own set beside them.
    CHECK(start("version = 1\nkey_c_up = w\nkey_b = v\n"));
    CHECK(sp::settings().control_style == "n64" && bound("key_c_up") == "w" && bound("key_b") == "v" && bound("key_a") == "x");
    sp::settings().control_style = "modern";
    CHECK(bound("key_c_up") == "w" && bound("key_b") == "q" && bound("key_a") == "e");

    // N64: next kid to V, then back to its default X. Modern keeps E, N64 keeps X.
    CHECK(start("version = 1\n"));
    bound("key_a") = "v";
    bound("key_a") = "x";
    sp::settings().control_style = "modern";
    CHECK(bound("key_a") == "e");
    bound("key_a") = "x";
    sp::settings().control_style = "n64";
    sp::settings().control_style = "modern";
    CHECK(bound("key_a") == "x");

    // N64: Fire = F. In Modern F is the other fire mode only.
    CHECK(start("version = 1\nkey_z = f\nkey_d_left = \n"));
    sp::settings().control_style = "modern";
    CHECK(bound("key_z") == "z, left ctrl" && bound("key_d_up") == "f");

    // A damaged style line: reported, N64 for this run, nothing written, both sets as they were.
    const std::string damaged = "version = 1\ncontrol_style = moder\nkey_a = v\nmodern_key_a = r\n";
    CHECK(!start(damaged) && !error.empty() && sp::settings().control_style == "n64" && bound("key_a") == "v");
    sp::settings().control_style = "modern";
    CHECK(bound("key_a") == "r" && contents(file) == damaged);

    // Reset in a run with --set control_style=modern: only Modern's keyboard and mouse change and are saved.
    CHECK(start("version = 1\nkey_z = v\nmodern_key_z = g\nmodern_pad_z = x\n"));
    CHECK(sp::apply_setting("Control_Style=modern", error));
    sp::reset_bindings(sp::settings(), false, note);
    CHECK(changed == std::vector<std::string>{ "modern_key_z" });
    CHECK(sp::save_settings(changed, error));
    CHECK(start(contents(file)) && sp::settings().control_style == "n64" && bound("key_z") == "v");
    sp::settings().control_style = "modern";
    CHECK(bound("key_z") == "z, left ctrl" && bound("pad_z") == "x");

    // A style switch saved into an older player's file adds its line and changes no other.
    const std::string older = "# my notes\r\nversion = 1\r\nvolume = 40   # quiet\r\nkey_a = v\r\npad_r = dpdown, a\r\n";
    CHECK(start(older));
    sp::settings().control_style = "modern";
    CHECK(sp::save_settings({ "control_style" }, error));
    std::string saved = contents(file);
    const size_t line = saved.find("control_style = modern\r\n");
    CHECK(line != std::string::npos);
    saved.erase(line, std::string("control_style = modern\r\n").size());
    CHECK(saved == older);

    // A mouse button takes one action only, in either set.
    CHECK(!sp::apply_setting("modern_mouse_left = nonsense", error) && sp::apply_setting("modern_mouse_left = r", error));

    if (argc > 1) {
        const std::string old = contents(argv[1]);
        CHECK(!old.empty() && start(old) && sp::settings().control_style == "n64" && contents(file) == old);
        sp::settings().control_style = "modern";
        CHECK(sp::save_settings({ "control_style" }, error));
        std::string switched = contents(file);
        const size_t at = switched.find("control_style = modern");
        CHECK(at != std::string::npos);
        switched.erase(at, switched.find('\n', at) + 1 - at);
        CHECK(switched == old);
    }
    std::filesystem::remove_all(folder);
    std::puts("ok");
}
