// The Linux launcher: pick the ROM, play, settings, Steam, updates. SDL2 and Dear ImGui, one window.
// What it shows comes from recomplauncher.json of each game in launcher/games.json.
#include <atomic>
#include <cmath>
#include <mutex>
#include <optional>
#include <thread>

#include <SDL.h>

#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_sdlrenderer2.h"

#include "core.hpp"
#include "../src/sp_n64pad_sdl.h"

namespace {
using core::Game;
namespace fs = std::filesystem;

constexpr ImU32 rgba(uint32_t rgb, int a = 255) { return IM_COL32(rgb >> 16, (rgb >> 8) & 255, rgb & 255, a); }
constexpr uint32_t Yellow = 0xFFC93C, Ink = 0x0C1430, White = 0xFFFFFF, Soft = 0xC3D0EC, Green = 0x58D68D;

SDL_Window* window = nullptr;
SDL_Renderer* renderer = nullptr;
float S = 1;   // screen pixels per design unit (the design is 1280x800, the Steam Deck's screen)
ImFont *f_small, *f_body, *f_big, *f_title;
fs::path self;
std::vector<Game> games;
size_t chosen = 0;
Game& game() { return games[chosen]; }

enum class Screen { Home, Rom, Settings };
Screen screen = Screen::Home, wanted = Screen::Home;
bool quit = false, play = false, back = false, advanced = false;
std::string group;             // the settings page
Uint32 pad_used = 0;           // SDL_GetTicks() of a Valve gamepad's last use

// The message box: a title, a text and up to 2 buttons.
struct Box { std::string title, text, yes, no; std::function<void()> on_yes; };
std::optional<Box> box;
bool message_open = false;
void tell(const std::string& title, const std::string& text) { box = Box{ title, text, "OK", "", {} }; }

// ---------------------------------------------------------------- slow work, on its own thread

struct Job {
    std::string label;
    std::thread thread;
    std::atomic<bool> finished{ false };
    std::function<void()> then;   // on the window thread
    std::string error;
    fs::path watched;             // a growing file, for the progress bar
    uint64_t size = 0;
};
std::unique_ptr<Job> job;

void start(const std::string& label, std::function<void()> work, std::function<void()> then) {
    if (job) return;
    job = std::make_unique<Job>();
    job->label = label;
    job->then = std::move(then);
    job->thread = std::thread([work = std::move(work), j = job.get()] {
        try { work(); }
        catch (const std::exception& e) { j->error = e.what(); }
        j->finished = true;
    });
}

void finish_job() {
    if (!job || !job->finished) return;
    job->thread.join();
    const std::unique_ptr<Job> done = std::move(job);   // "then" may start the next one
    if (!done->error.empty()) tell("That did not work", done->error);
    else done->then();
}

// ---------------------------------------------------------------- a new key or button for an action

struct Capture { core::json actions; std::string key; bool pad; Uint32 since; };
std::optional<Capture> capture;   // waits for a press; nothing else gets the input
std::string capture_note;
Uint32 capture_cancel = 0;        // on the Steam Deck's desktop a trigger is a click too: the pad's event wins
Uint32 captured = 0;              // SDL_GetTicks() of the last answer
std::set<SDL_JoystickID> n64_pads;   // their C buttons are the right stick (src/sp_n64pad.h)
bool modern_key(const std::string& key) { return key.rfind("modern_", 0) == 0; }

void change(const core::Values& values) {
    try { game().change(values); }
    catch (const std::exception& e) { tell("The setting was not saved", e.what()); }
}

// The names as the game reads them (resolve_key_name in src/main.cpp).
SDL_Scancode key_code(std::string name) {
    name = core::lower(name);
    if (name == "shift" || name == "ctrl" || name == "alt") name = "left " + name;
    if (name == "enter") name = "return";
    return SDL_GetScancodeFromName(name.c_str());
}

void end_capture(const std::string& pressed) {
    if (!pressed.empty()) {
        const core::Values next = core::rebind(capture->actions, game().values, capture->key, pressed, [](const std::string& a, const std::string& b) {
            return core::lower(a) == core::lower(b) || (key_code(a) != SDL_SCANCODE_UNKNOWN && key_code(a) == key_code(b)); });
        change(next);
        for (const auto& action : capture->actions) {
            const auto now = next.find(core::lower(action.at("key")));
            if (now == next.end() || !now->second.empty() || box) continue;
            const std::string name = action.at("label"), what = capture->pad ? "button" : "key";
            tell("\"" + name + "\" has no " + what + " now", "It had the one you just pressed. Choose another " + what + " for it.");
        }
    }
    capture.reset();
    capture_cancel = 0;
    captured = SDL_GetTicks();
}

// True: the event is used up.
bool capture_event(const SDL_Event& e) {
    static std::set<std::pair<SDL_JoystickID, int>> pulled;   // a trigger counts once, from its rest on
    std::string trigger;
    if (e.type == SDL_CONTROLLERAXISMOTION && (e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT || e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT)) {
        const std::pair<SDL_JoystickID, int> id{ e.caxis.which, e.caxis.axis };
        if (e.caxis.value < 8000) pulled.erase(id);
        else if (e.caxis.value > 20000 && pulled.insert(id).second) trigger = SDL_GameControllerGetStringForAxis((SDL_GameControllerAxis)e.caxis.axis);
    }
    // A C button of an N64-style gamepad.
    if (e.type == SDL_CONTROLLERAXISMOTION && (e.caxis.axis == SDL_CONTROLLER_AXIS_RIGHTX || e.caxis.axis == SDL_CONTROLLER_AXIS_RIGHTY) && n64_pads.count(e.caxis.which)) {
        const std::pair<SDL_JoystickID, int> id{ e.caxis.which, e.caxis.axis };
        const bool less = e.caxis.value < 0, upright = e.caxis.axis == SDL_CONTROLLER_AXIS_RIGHTY;
        if (std::abs((int)e.caxis.value) < 8000) pulled.erase(id);
        else if (std::abs((int)e.caxis.value) > 20000 && pulled.insert(id).second) trigger = upright ? (less ? "c_up" : "c_down") : (less ? "c_left" : "c_right");
    }
    // The control that was pressed, as the game's lists name it.
    const auto list_name = [](SDL_JoystickID id, const std::string& name) {
        return n64_pads.count(id) ? std::string(sp::n64_pad_name(name.c_str(), modern_key(capture->key))) : name;
    };
    // The second copy of the answering press must not close the message or open the row again.
    if (!capture) return (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_KEYDOWN || e.type == SDL_CONTROLLERBUTTONDOWN) && captured != 0 && SDL_GetTicks() - captured < 250;
    // The Steam Deck's desktop sends one press as a key and as a button, in any order: the second does not answer.
    if (SDL_GetTicks() - capture->since < 150) return e.type == SDL_KEYDOWN || e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_CONTROLLERBUTTONDOWN;
    if (e.type == SDL_MOUSEBUTTONDOWN || (e.type == SDL_KEYDOWN && e.key.keysym.scancode == SDL_SCANCODE_ESCAPE)) {
        if (capture_cancel == 0) capture_cancel = SDL_GetTicks() + 150;
        return true;
    }
    if (e.type == SDL_CONTROLLERBUTTONDOWN) {
        const int button = e.cbutton.button;
        if (!capture->pad || button == SDL_CONTROLLER_BUTTON_BACK || button == SDL_CONTROLLER_BUTTON_GUIDE) end_capture("");
        else if (button <= SDL_CONTROLLER_BUTTON_DPAD_RIGHT) end_capture(list_name(e.cbutton.which, SDL_GameControllerGetStringForButton((SDL_GameControllerButton)button)));
        else capture_note = "That button cannot be used. Press another one.";   // the game's own menu has no place for paddles
        return true;
    }
    if (!trigger.empty() && capture->pad) end_capture(list_name(e.caxis.which, trigger));
    if (e.type == SDL_KEYDOWN) {
        const SDL_Scancode code = e.key.keysym.scancode;
        const std::string name = core::lower(SDL_GetScancodeName(code));
        if (capture->pad) return true;
        // Keys of the settings menu, fullscreen and screenshot, and names that settings.cfg cannot hold.
        if (key_code(name) != code || code == SDL_SCANCODE_UNKNOWN || code == SDL_SCANCODE_F11 || code == SDL_SCANCODE_F12 || name.find_first_of(",#") != std::string::npos) {
            capture_note = "That key cannot be used. Press another one.";
            return true;
        }
        end_capture(name);
        return true;
    }
    return false;
}

// ImGui reads the gamepad itself: it gets none while an answer is awaited, or while that button is still down.
bool pad_for_imgui() {
    static bool wait = false;
    if (capture) wait = true;
    if (!wait || capture) return !wait;
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        SDL_GameController* pad = SDL_GameControllerFromInstanceID(SDL_JoystickGetDeviceInstanceID(i));
        if (pad == nullptr) continue;
        for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; b++) if (SDL_GameControllerGetButton(pad, (SDL_GameControllerButton)b)) return false;
        for (const auto axis : { SDL_CONTROLLER_AXIS_TRIGGERLEFT, SDL_CONTROLLER_AXIS_TRIGGERRIGHT }) if (SDL_GameControllerGetAxis(pad, axis) >= 8000) return false;
    }
    if (captured != 0 && SDL_GetTicks() - captured < 250) return false;
    wait = false;
    return true;
}

bool ready() { return !game().rom_refused && game().setup_files() == -1; }

void check_rom(const std::string& rom) {
    auto result = std::make_shared<core::Result>();
    const Game g = game();
    start(rom.empty() ? "Checking your copy of the ROM" : "Checking your ROM and keeping a copy",
        [=] { *result = core::run(g.command("prepare", rom), true, { { "RECOMPLAUNCHER", "1" }, { "RECOMPLAUNCHER_DATA", g.data.string() } }); },
        [=] {
            if (result->code == 0 && game().setup_files() == -1) {
                game().rom_refused = false;
                wanted = Screen::Home;
                if (!rom.empty()) tell("Your ROM is ready", "The game keeps its own copy, so the file you picked is not needed any more.");
            }
            else if (!rom.empty()) {
                const std::string why = game().exit_message(result->code);
                tell("This ROM does not work", why.empty() ? "The game did not keep a copy. The log is in " + (g.data / "logs").string() + "." : why);
            }
        });
}

void restart(const std::vector<std::string>& more) {
    std::vector<std::string> words{ self.string() };
    words.insert(words.end(), more.begin(), more.end());
    std::vector<char*> args;
    for (std::string& w : words) args.push_back(w.data());
    args.push_back(nullptr);
    execv(self.c_str(), args.data());
}

bool restart_after_update = false;

void ask_update() {
    auto found = std::make_shared<core::Update>();
    const std::string repo = game().about.at("repo");
    start("Looking for a new version", [=] { *found = core::check_update(repo); }, [=] {
        const bool repair = fs::exists(core::update_marker(game()));   // old and new files are mixed: take it again
        if (!repair && core::version_parts(found->version) <= core::version_parts(game().version)) {
            tell("You have the newest version", "Version " + game().version + " is installed.");
            return;
        }
        if (found->name.empty()) {
            tell("No Linux package yet", "Version " + found->version + " is out, but it has no package for Linux." +
                (repair ? " Your last update is still unfinished: unpack the Linux package of your version again, then delete the folder .update." : " Your version still works."));
            return;
        }
        char size[32];
        snprintf(size, sizeof size, "%.1f MB", found->size / 1e6);
        box = Box{ "Version " + found->version + " is ready", std::string("The download is ") + size + ". Your saves, settings and ROM stay as they are.",
            "Update now", "Later", [=] {
                const Game g = game();
                start("Installing version " + found->version, [=] { core::install_update(g, *found); }, [] { restart_after_update = true; });
                job->watched = core::update_folder(g) / "package.tar.xz";
                job->size = found->size;
            } };
    });
}

void ask_steam() {
    const auto add = [] {
        auto said = std::make_shared<std::string>();
        const Game g = game();
        start("Adding the game to Steam", [=] { *said = core::add_to_steam(g, self); }, [=] { tell("Add to Steam", *said); });
    };
    if (fs::exists(core::desktop_file(game())))
        box = Box{ "Add it again?", "You already added this game. If it is still in your Steam Library, a second time gives you 2 entries.", "Add again", "Cancel", add };
    else add();
}

// ---------------------------------------------------------------- the picture behind everything: a snowy night

void draw_background(ImDrawList* d, ImVec2 size) {
    const float w = size.x, h = size.y, t = SDL_GetTicks() / 1000.0f;
    d->AddRectFilledMultiColor({ 0, 0 }, size, rgba(0x0B1334), rgba(0x101B47), rgba(0x4A78BE), rgba(0x35609F));
    const auto noise = [](int i) { const float v = std::sin(i * 127.1f) * 43758.547f; return v - std::floor(v); };
    for (int i = 0; i < 70; i++)
        d->AddCircleFilled({ noise(i) * w, noise(i + 500) * h * 0.5f }, (0.7f + noise(i + 900)) * S, rgba(White, 60 + int(60 * (1 + std::sin(t * 1.3f + i)))));
    const ImVec2 moon{ w * 0.80f, h * 0.20f };
    for (int i = 24; i > 0; i--) d->AddCircleFilled(moon, (44 + i * 5) * S, rgba(0xFFE9A8, 4), 64);
    d->AddCircleFilled(moon, 44 * S, rgba(0xFFEFC2), 64);

    // Mountains, far to near: slices between a height line and the bottom, so any shape fills well.
    const auto range = [&](float base, float tall, float wide, int seed, ImU32 rock, ImU32 snow) {
        const int peaks = int(w / (wide * S)) + 3;
        for (int i = 0; i < peaks; i++) {
            const float x = (i - 0.5f + noise(seed + i) * 0.5f) * wide * S, top = h * base - tall * S * (0.55f + 0.45f * noise(seed + i + 50));
            const float half = wide * S * 0.85f, foot = h * base + 60 * S, k = 0.30f, drop = (foot - top) * k;
            d->AddTriangleFilled({ x, top }, { x + half, foot }, { x - half, foot }, rock);
            const ImVec2 cap[] = { { x, top }, { x + half * k, top + drop }, { x + half * k * 0.45f, top + drop * 0.78f }, { x + half * k * 0.10f, top + drop * 1.18f },
                                   { x - half * k * 0.35f, top + drop * 0.80f }, { x - half * k, top + drop } };
            d->Flags &= ~ImDrawListFlags_AntiAliasedFill;   // no seams between the pieces
            for (int j = 1; j + 1 < IM_ARRAYSIZE(cap); j++) d->AddTriangleFilled(cap[0], cap[j], cap[j + 1], snow);
            d->Flags |= ImDrawListFlags_AntiAliasedFill;
        }
    };
    range(0.74f, 330, 330, 11, rgba(0x3B62A6), rgba(0xC9DBF7));
    range(0.82f, 210, 260, 71, rgba(0x2C4F8E), rgba(0xE3EDFC));
    const auto hill = [&](float base, float swing, float phase, ImU32 color) {
        const int steps = 48;
        const auto y = [&](int i) { return h * base + std::sin(i * 6.5f / steps + phase) * swing * S; };
        for (int i = 0; i < steps; i++) {
            const float a = w * i / steps, b = w * (i + 1) / steps;
            d->AddQuadFilled({ a, y(i) }, { b + 1, y(i + 1) }, { b + 1, h }, { a, h }, color);
        }
    };
    const auto pine = [&](float x, float y, float tall, uint32_t green) {
        d->AddRectFilled({ x - tall * 0.04f, y - tall * 0.12f }, { x + tall * 0.04f, y }, rgba(0x3A2A20));
        for (int i = 0; i < 3; i++) {
            const float base = y - tall * (0.10f + 0.26f * i), top = base - tall * (0.44f - 0.03f * i), half = tall * (0.27f - 0.06f * i);
            d->AddTriangleFilled({ x, top }, { x + half, base }, { x - half, base }, rgba(green));
            d->AddTriangleFilled({ x, top }, { x + half * 0.42f, top + (base - top) * 0.42f }, { x - half * 0.42f, top + (base - top) * 0.42f }, rgba(0xF4F8FF, 235));
        }
    };
    d->Flags &= ~ImDrawListFlags_AntiAliasedFill;   // no seams between the slices
    hill(0.83f, 16, 0.6f, rgba(0xBCD0F0));
    d->Flags |= ImDrawListFlags_AntiAliasedFill;
    for (int i = 0; i < 16; i++) pine(w * (0.42f + 0.60f * noise(i + 30)), h * (0.845f + 0.03f * noise(i + 60)), (70 + 60 * noise(i + 90)) * S, 0x22514F);
    d->Flags &= ~ImDrawListFlags_AntiAliasedFill;
    hill(0.905f, 14, 3.4f, rgba(0xEAF1FD));
    d->Flags |= ImDrawListFlags_AntiAliasedFill;
    pine(w * 0.90f, h * 0.965f, 250 * S, 0x1C4644);
    pine(w * 0.74f, h * 0.945f, 165 * S, 0x215350);
    for (int i = 0; i < 110; i++) {
        const float speed = 22 + 46 * noise(i + 300), x = noise(i + 100) * w + std::sin(t * 0.6f + i) * 16 * S;
        const float y = std::fmod(noise(i + 200) * h + t * speed * S, h);
        d->AddCircleFilled({ x, y }, (1.2f + 2.4f * noise(i + 400)) * S, rgba(White, 120 + int(110 * noise(i + 700))));
    }
    // Darker on the left, where the text is.
    d->AddRectFilledMultiColor({ 0, 0 }, { w * 0.72f, h }, rgba(0x081030, 240), rgba(0x081030, 0), rgba(0x081030, 0), rgba(0x081030, 240));
}

// ---------------------------------------------------------------- parts

ImVec2 text_size(ImFont* font, const std::string& text, float wrap = 0) { return font->CalcTextSizeA(font->FontSize, FLT_MAX, wrap, text.c_str()); }

// A shape that reacts to mouse, keys and gamepad. "strong": the yellow one.
bool button(const char* id, const std::string& text, ImVec2 size, ImFont* font, bool strong = false, bool on = false, bool enabled = true) {
    ImGui::BeginDisabled(!enabled);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const bool pressed = ImGui::InvisibleButton(id, size);
    const bool hot = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    ImGui::EndDisabled();
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 end{ at.x + size.x, at.y + size.y };
    const float round = std::min(size.y * 0.32f, 18 * S);
    const bool filled = strong || on;
    const int alpha = enabled ? 255 : 90;
    d->AddRectFilled(at, end, filled ? rgba(held ? 0xE5AE1F : hot ? 0xFFD766 : Yellow, alpha) : rgba(White, held ? 70 : hot ? 52 : 30), round);
    if (!filled) d->AddRect(at, end, rgba(White, 46), round, 0, S);
    if (ImGui::IsItemFocused() && !ImGui::GetCurrentContext()->NavDisableHighlight)   // where the gamepad or the keys are
        d->AddRect({ at.x - 4 * S, at.y - 4 * S }, { end.x + 4 * S, end.y + 4 * S }, rgba(0x8FD3FF), round + 4 * S, 0, 3 * S);
    const ImVec2 t = text_size(font, text);
    d->PushClipRect(at, end, true);
    d->AddText(font, font->FontSize, { std::max(at.x + 10 * S, at.x + (size.x - t.x) / 2), at.y + (size.y - t.y) / 2 }, filled ? rgba(Ink, enabled ? 255 : 160) : rgba(White, alpha), text.c_str());
    d->PopClipRect();
    return pressed && enabled;   // ImGui still takes Enter and A on a disabled item that has the focus
}

void label(ImFont* font, const std::string& text, ImU32 color, float wrap = 0) {
    ImGui::PushFont(font);
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    if (wrap > 0) ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrap);
    ImGui::TextUnformatted(text.c_str());
    if (wrap > 0) ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

void begin(const char* name) {
    ImGui::SetNextWindowPos({ 0, 0 });
    ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
    ImGui::Begin(name, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
                                    ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse);
}

void heading(const char* text) {
    ImGui::SetCursorPos({ 64 * S, 44 * S });
    if (button("back", "Back", { 110 * S, 52 * S }, f_body)) back = true;
    ImGui::SetCursorPos({ 200 * S, 47 * S });
    label(f_big, text, rgba(White));
}

// ---------------------------------------------------------------- screens

void home() {
    begin("home");
    const float h = ImGui::GetIO().DisplaySize.y, left = 72 * S, wide = 520 * S;
    if (games.size() > 1) {   // more games: one tab each
        ImGui::SetCursorPos({ left, 36 * S });
        for (size_t i = 0; i < games.size(); i++) {
            ImGui::PushID((int)i);
            if (button("game", games[i].title, { text_size(f_body, games[i].title).x + 44 * S, 48 * S }, f_body, false, i == chosen) && !job) chosen = i;
            ImGui::PopID();
            ImGui::SameLine(0, 10 * S);
        }
    }
    float y = h * 0.5f - 250 * S;
    ImGui::SetCursorPos({ left, y });
    label(f_title, game().title, rgba(White));
    ImGui::SetCursorPos({ left + 4 * S, y + 94 * S });
    label(f_big, game().subtitle, rgba(Yellow));

    const bool have = ready();
    y += 166 * S;
    const ImVec2 dot = { left + 12 * S, y + 13 * S };
    ImGui::GetWindowDrawList()->AddCircleFilled(dot, 7 * S, rgba(job ? Soft : have ? Green : Yellow));
    ImGui::SetCursorPos({ left + 32 * S, y });
    label(f_body, job ? job->label + "..." : have ? "Ready to play" : "First step: pick your own ROM file", rgba(White));
    y += 52 * S;
    ImGui::SetCursorPos({ left, y });
    if (button("play", have ? "Play" : "Choose ROM", { wide, 92 * S }, f_big, true, false, !job)) {
        if (have) play = true;
        else wanted = Screen::Rom;
    }
    ImGui::SetItemDefaultFocus();
    // After a message at start nothing has the focus.
    if (ImGuiContext& g = *ImGui::GetCurrentContext(); g.NavId == 0 && g.OpenPopupStack.empty()) ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
    const float half = (wide - 16 * S) / 2, tall = 60 * S;
    y += 110 * S;
    ImGui::SetCursorPos({ left, y });
    if (button("settings", "Settings", { wide, tall }, f_body, false, false, !job)) wanted = Screen::Settings;
    y += tall + 16 * S;
    ImGui::SetCursorPos({ left, y });
    if (button("steam", "Add to Steam", { half, tall }, f_body, false, false, !job)) ask_steam();
    ImGui::SameLine(0, 16 * S);
    if (button("update", "Check for updates", { half, tall }, f_body, false, false, !job)) ask_update();
    y += tall + 24 * S;
    if (job) {   // a bar: the download's part, or a moving piece
        const ImVec2 a{ left, y }, b{ left + wide, y + 8 * S };
        ImDrawList* d = ImGui::GetWindowDrawList();
        d->AddRectFilled(a, b, rgba(White, 40), 4 * S);
        float from = 0, to = 0;
        std::error_code none;
        const uint64_t got = job->size ? fs::file_size(job->watched, none) : 0;
        if (job->size && !none) to = std::min(1.0f, float(got) / job->size);
        else { from = 0.5f + 0.5f * std::sin(SDL_GetTicks() / 500.0f); from *= 0.75f; to = from + 0.25f; }
        d->AddRectFilled({ a.x + wide * from, a.y }, { a.x + wide * to, b.y }, rgba(Yellow), 4 * S);
    }
    ImGui::SetCursorPos({ left, h - 52 * S });
    label(f_small, (game().version.empty() ? "" : "Version " + game().version + "   |   ") + "Fan project. No game data included.", rgba(White, 235));
    ImGui::SameLine(0, 24 * S);
    ImGui::SetCursorPos({ ImGui::GetIO().DisplaySize.x - 174 * S, 36 * S });
    if (button("quit", "Quit", { 110 * S, 52 * S }, f_body, false, false, !job)) quit = true;
    ImGui::End();
}

struct Folder {
    fs::path path;
    std::vector<std::pair<std::string, bool>> names;   // name, is a folder
    std::string error;
} folder;
int folder_number = 0;   // a new list for each folder, so the scroll and the choice start at the top

void open_folder(const fs::path& path) {
    Folder next;
    next.path = path;
    try {
        const auto types = game().rom_types();
        for (const auto& entry : fs::directory_iterator(path)) {
            const std::string name = entry.path().filename().string();
            std::error_code bad;
            const bool dir = entry.is_directory(bad);
            if (name[0] == '.' || (!dir && std::find(types.begin(), types.end(), core::lower(entry.path().extension().string())) == types.end())) continue;
            next.names.push_back({ name, dir });
        }
        std::sort(next.names.begin(), next.names.end(), [](const auto& a, const auto& b) { return a.second != b.second ? a.second : core::lower(a.first) < core::lower(b.first); });
    }
    catch (const fs::filesystem_error&) {
        next.error = "This folder cannot be opened.";
    }
    folder = std::move(next);
    folder_number++;
}

void rom_screen() {
    begin("rom");
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    heading("Choose your ROM");
    ImGui::SetCursorPos({ 64 * S, 116 * S });
    label(f_body, game().about["inputs"][0].value("label", std::string()) + " You can also drop the file on this window.", rgba(Soft), size.x - 128 * S);
    const char* home_dir = getenv("HOME");
    const fs::path home = home_dir != nullptr ? home_dir : "/";
    std::vector<std::pair<std::string, fs::path>> places{ { "Home", home }, { "Downloads", home / "Downloads" }, { "This game", game().folder } };
    const char* user = getenv("USER");
    std::error_code bad;
    if (user != nullptr)   // cards and USB disks
        for (const auto& entry : fs::directory_iterator(fs::path("/run/media") / user, bad)) places.push_back({ entry.path().filename().string(), entry.path() });
    float y = 196 * S;
    for (const auto& [name, path] : places) {
        if (!fs::is_directory(path, bad)) continue;
        ImGui::PushID(name.c_str());
        ImGui::SetCursorPos({ 64 * S, y });
        if (button("place", name, { 200 * S, 52 * S }, f_body, false, folder.path == path)) open_folder(path);
        ImGui::PopID();
        y += 62 * S;
    }
    ImGui::SetCursorPos({ 288 * S, 196 * S });
    label(f_small, folder.path.string(), rgba(Soft));
    ImGui::SetCursorPos({ 288 * S, 226 * S });
    ImGui::PushStyleColor(ImGuiCol_ChildBg, rgba(0x081030, 150));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 16 * S);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 12 * S, 12 * S });
    ImGui::BeginChild(("list" + std::to_string(folder_number)).c_str(), { size.x - 352 * S, size.y - 226 * S - 48 * S }, ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NavFlattened);
    const float wide = ImGui::GetContentRegionAvail().x;
    std::string pick;
    fs::path go;
    if (folder.path.has_parent_path() && folder.path != folder.path.root_path() && button("up", "Up one folder", { wide, 46 * S }, f_body)) go = folder.path.parent_path();
    for (const auto& [name, dir] : folder.names) {
        ImGui::PushID(name.c_str());
        const ImVec2 at = ImGui::GetCursorScreenPos();
        if (ImGui::Selectable("##row", false, 0, { wide, 46 * S })) {
            if (dir) go = folder.path / name;
            else pick = (folder.path / name).string();
        }
        ImDrawList* d = ImGui::GetWindowDrawList();
        const float my = at.y + 23 * S;
        if (dir) {
            d->AddRectFilled({ at.x + 14 * S, my - 11 * S }, { at.x + 26 * S, my }, rgba(Soft), 3 * S);
            d->AddRectFilled({ at.x + 14 * S, my - 7 * S }, { at.x + 40 * S, my + 11 * S }, rgba(Soft), 3 * S);
        }
        else {
            d->AddRectFilled({ at.x + 16 * S, my - 12 * S }, { at.x + 38 * S, my + 12 * S }, rgba(Yellow), 4 * S);
            d->AddRectFilled({ at.x + 20 * S, my - 8 * S }, { at.x + 34 * S, my + 2 * S }, rgba(Ink), 2 * S);
        }
        d->AddText(f_body, f_body->FontSize, { at.x + 56 * S, my - f_body->FontSize / 2 }, rgba(White), name.c_str());
        ImGui::PopID();
    }
    if (!folder.error.empty() || folder.names.empty()) label(f_body, folder.error.empty() ? "No folders or ROM files here." : folder.error, rgba(Soft));
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    ImGui::End();
    if (!go.empty()) open_folder(go);
    if (!pick.empty()) {
        wanted = Screen::Home;
        check_rom(pick);
    }
}

core::Values set_of(const core::json& choice) {
    core::Values out;
    for (const auto& [key, value] : choice.at("set").items()) out[core::lower(key)] = value;
    return out;
}

void setting_row(const core::json& setting, float wide) {
    const std::string id = setting.at("id");
    const bool choices = setting.contains("choices");
    ImGui::PushID(id.c_str());
    const float top = ImGui::GetCursorPosY(), left = ImGui::GetCursorPosX(), text_wide = wide * 0.40f, x = left + wide * 0.44f, room = wide * 0.56f;
    ImGui::BeginGroup();
    label(f_body, setting.at("label"), rgba(White), text_wide);
    if (setting.contains("help")) label(f_small, setting["help"], rgba(Soft), text_wide);
    ImGui::EndGroup();
    const float end = std::max(ImGui::GetCursorPosY(), top + 56 * S);
    ImGui::SetCursorPos({ x, top });
    core::Values& now = game().values;
    if (choices) {
        float need = 0;
        int current = -1, number = 0;
        for (const auto& choice : setting["choices"]) {
            need += text_size(f_body, choice.at("label")).x + 44 * S;
            bool all = true;
            for (const auto& [key, value] : set_of(choice)) all &= core::lower(now[key]) == core::lower(value);
            if (all) current = number;
            number++;
        }
        number = 0;
        if (need <= room) {   // side by side, else a list
            for (const auto& choice : setting["choices"]) {
                const std::string text = choice.at("label");
                ImGui::PushID(number);
                if (number > 0) ImGui::SameLine(0, 8 * S);
                if (button("choice", text, { text_size(f_body, text).x + 36 * S, 48 * S }, f_body, false, number == current)) change(set_of(choice));
                ImGui::PopID();
                number++;
            }
        }
        else {
            // A value that only the settings file offers is shown as it is.
            const std::string shown = current >= 0 ? setting["choices"][current].at("label").get<std::string>() : now[core::lower(setting["defaults"].begin().key())];
            ImGui::SetNextItemWidth(std::min(room, 460 * S));
            if (ImGui::BeginCombo("##list", shown.c_str(), ImGuiComboFlags_HeightLargest)) {
                for (const auto& choice : setting["choices"]) {
                    if (ImGui::Selectable(choice.at("label").get<std::string>().c_str(), number == current, 0, { 0, 40 * S })) change(set_of(choice));
                    if (number++ == current) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
        }
    }
    else {
        const core::json& s = setting["slider"];
        const std::string key = core::lower(s.at("key"));
        const int step = std::max(1, s.value("step", 1)), low = s.at("min"), high = s.at("max");
        static std::string moving;   // written when the player lets go, not for each step
        static int place;            // in steps, so 1 press of a gamepad is 1 step
        const int saved = std::clamp(atoi(now[key].c_str()), low, high);
        if (moving != id) place = (saved - low + step / 2) / step;
        const std::string shown = std::to_string(moving == id ? low + place * step : saved);
        ImGui::SetNextItemWidth(std::min(room, 460 * S));
        if (ImGui::SliderInt("##slider", &place, 0, (high - low) / step, shown.c_str(), ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoInput)) moving = id;
        if (moving == id && !ImGui::IsItemActive()) {
            moving.clear();
            change({ { key, std::to_string(low + place * step) } });
        }
    }
    ImGui::SetCursorPos({ left, std::max(end, ImGui::GetCursorPosY()) + 10 * S });
    ImGui::Dummy({ 1, 1 });
    ImGui::PopID();
}

// PlayStation names, as in the game's own menu, with the Steam Deck's and Xbox names beside the 4 that differ.
// "": this gamepad does not have the control.
std::string control_name(const std::string& name, bool pad, bool modern) {
    static const std::map<std::string, std::string> n64_names{ { "a", "A" }, { "b", "B" }, { "x", "" }, { "y", "" }, { "leftshoulder", "L" }, { "rightshoulder", "R" },
        { "lefttrigger", "Z" }, { "righttrigger", "ZR" }, { "leftstick", "Stick (press)" }, { "rightstick", "" } };
    static const std::map<std::string, std::string> names{ { "a", "Cross (A)" }, { "b", "Circle (B)" }, { "x", "Square (X)" }, { "y", "Triangle (Y)" },
        { "leftshoulder", "L1" }, { "rightshoulder", "R1" }, { "lefttrigger", "L2" }, { "righttrigger", "R2" }, { "leftstick", "L3" }, { "rightstick", "R3" },
        { "dpup", "D-pad up" }, { "dpdown", "D-pad down" }, { "dpleft", "D-pad left" }, { "dpright", "D-pad right" }, { "start", "Start" },
        { "c_up", "C up" }, { "c_down", "C down" }, { "c_left", "C left" }, { "c_right", "C right" } };
    if (pad && !n64_pads.empty()) {
        if (const auto known = n64_names.find(sp::n64_pad_name(core::lower(name).c_str(), modern)); known != n64_names.end()) return known->second;
    }
    if (const auto known = names.find(core::lower(name)); pad && known != names.end()) return known->second;
    std::string out = core::lower(name);
    for (size_t i = 0; i < out.size(); i++) if ((i == 0 || out[i - 1] == ' ') && out[i] >= 'a' && out[i] <= 'z') out[i] -= 'a' - 'A';
    return out;
}

void bindings_page(const core::json& setting, float wide) {
    const core::json& actions = setting["bindings"]["actions"];
    const bool pad = setting["bindings"].value("gamepad", false);
    const bool waits = capture.has_value();
    const std::string press = pad ? "Press a gamepad button. Select or Escape: cancel." : "Press a key. Escape: cancel.";
    const float top = ImGui::GetCursorPosY(), left = ImGui::GetCursorPosX(), reset_wide = 210 * S;
    label(f_small, waits ? (capture_note.empty() ? press : capture_note) : pad ? setting.value("help", std::string()) : "Choose an action, then press its new key.", rgba(waits ? Yellow : Soft), wide);
    const int rows = ((int)actions.size() + 1) / 2;
    const float column = (wide - 32 * S) / 2, tall = 41 * S, name_wide = column * 0.52f, start = top + 34 * S;
    for (int i = 0; i < (int)actions.size(); i++) {
        const std::string key = core::lower(actions[i].at("key"));
        const float x = left + (i / rows) * (column + 32 * S), y = start + (i % rows) * (tall + 6 * S);
        std::string text;
        for (const std::string& name : core::split_list(game().values[key])) {
            if (const std::string shown = control_name(name, pad, modern_key(key)); !shown.empty()) text += (text.empty() ? "" : ", ") + shown;
        }
        const bool here = waits && capture->key == key;
        ImGui::SetCursorPos({ x, y + (tall - f_small->FontSize) / 2 });
        // An action can do something else on an N64-style gamepad.
        const std::string name = actions[i].at("label");
        label(f_small, pad && !n64_pads.empty() ? actions[i].value("n64_pad_label", name) : name, rgba(White));
        ImGui::SetCursorPos({ x + name_wide, y });
        if (button(key.c_str(), here ? "Press..." : text.empty() ? "Nothing" : text, { column - name_wide, tall }, f_small, false, here) && !waits) {
            capture = Capture{ actions, key, pad, SDL_GetTicks() };
            capture_note.clear();
        }
    }
    // Last, so the focus does not start on it.
    ImGui::SetCursorPos({ left + wide - reset_wide, start + rows * (tall + 6 * S) + 6 * S });
    if (button("reset", "Reset this page", { reset_wide, tall }, f_small, false, false, !waits)) {
        core::Values all;
        for (const auto& [key, value] : setting["defaults"].items()) all[core::lower(key)] = core::lower(value);
        change(all);
    }
}

// The page of a setting: each list of keys or buttons has its own.
std::string page_of(const core::json& setting) {
    return setting.contains("bindings") ? setting.at("label") : setting.contains("choices") || setting.contains("slider") ? setting.at("group") : core::json("");
}

void settings_screen() {
    begin("settings");
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    heading("Settings");
    std::vector<std::string> groups;
    for (const auto& s : game().about["settings"]) {
        const std::string g = page_of(s);
        if (g.empty()) continue;
        if ((advanced || !s.value("advanced", false)) && std::find(groups.begin(), groups.end(), g) == groups.end()) groups.push_back(g);
    }
    if (groups.empty()) { ImGui::End(); return; }
    if (std::find(groups.begin(), groups.end(), group) == groups.end()) group = groups[0];
    ImGui::SetCursorPos({ 64 * S, 124 * S });
    for (const std::string& g : groups) {
        ImGui::PushID(g.c_str());
        if (button("page", g, { text_size(f_body, g).x + 56 * S, 52 * S }, f_body, false, g == group)) group = g;
        if (g == groups[0]) ImGui::SetItemDefaultFocus();
        ImGui::PopID();
        ImGui::SameLine(0, 10 * S);
    }
    const std::string more = advanced ? "Fewer options" : "More options";
    const float more_wide = text_size(f_body, more).x + 44 * S;
    ImGui::SetCursorPos({ size.x - 64 * S - more_wide, 124 * S });
    if (button("more", more, { more_wide, 52 * S }, f_body)) advanced = !advanced;

    ImGui::SetCursorPos({ 64 * S, 194 * S });
    ImGui::PushStyleColor(ImGuiCol_ChildBg, rgba(0x081030, 170));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 16 * S);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 28 * S, 24 * S });
    ImGui::BeginChild(("page" + group).c_str(), { size.x - 128 * S, size.y - 194 * S - 40 * S }, ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NavFlattened);
    const float wide = ImGui::GetContentRegionAvail().x;
    if (!game().settings_error.empty()) label(f_body, game().settings_error, rgba(Yellow), wide);
    const core::json settings = game().about["settings"];
    for (const auto& s : settings) {
        if (page_of(s) != group || (s.value("advanced", false) && !advanced) || !game().applies(s)) continue;
        if (s.contains("bindings")) bindings_page(s, wide);
        else setting_row(s, wide);
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    ImGui::End();
}

void message_box() {
    static std::optional<Box> shown;
    if (box) {
        shown = std::move(box);
#ifdef LAUNCHER_TEST
        printf("[box] %s | %s\n", shown->title.c_str(), shown->text.c_str());
        fflush(stdout);
#endif
        box.reset();
        ImGui::OpenPopup("message");
    }
    message_open = shown.has_value();
    if (!shown) return;
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    const float wide = 640 * S;
    ImGui::SetNextWindowPos({ size.x / 2, size.y / 2 }, ImGuiCond_Always, { 0.5f, 0.5f });
    ImGui::SetNextWindowSize({ wide, 0 });
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 36 * S, 32 * S });
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { 12 * S, 18 * S });
    std::function<void()> act;
    if (ImGui::BeginPopupModal("message", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
        label(f_big, shown->title, rgba(White), wide - 72 * S);
        label(f_body, shown->text, rgba(Soft), wide - 72 * S);
        bool shut = back;
        back = false;
        if (button("yes", shown->yes, { 220 * S, 58 * S }, f_body, true)) {
            act = shown->on_yes;
            shut = true;
        }
        ImGui::SetItemDefaultFocus();
        if (!shown->no.empty()) {
            ImGui::SameLine(0, 14 * S);
            if (button("no", shown->no, { 160 * S, 58 * S }, f_body)) shut = true;
        }
        if (shut) {
            ImGui::CloseCurrentPopup();
            shown.reset();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    if (act) act();
}

// ---------------------------------------------------------------- window

void set_scale() {
    int w = 0, h = 0;
    SDL_GetRendererOutputSize(renderer, &w, &h);
    const float next = std::clamp(std::min(w / 1280.0f, h / 800.0f), 0.5f, 4.0f);
    if (f_body != nullptr && std::fabs(next - S) < 0.01f) return;
    S = next;
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();
    const std::string file = (self.parent_path() / "launcher/Roboto-Medium.ttf").string();
    static const ImWchar letters[] = { 0x20, 0x17F, 0x2010, 0x2027, 0 };
    const auto font = [&](float size) { return io.Fonts->AddFontFromFileTTF(file.c_str(), std::floor(size * S), nullptr, letters); };
    f_body = font(22); f_small = font(18); f_big = font(36); f_title = font(92);
    ImGui_ImplSDLRenderer2_DestroyFontsTexture();
    ImGuiStyle& style = ImGui::GetStyle() = ImGuiStyle();
    style.FrameRounding = style.PopupRounding = style.GrabRounding = 12 * S;
    style.WindowRounding = 22 * S;
    style.FramePadding = { 14 * S, 12 * S };
    style.ItemSpacing = { 8 * S, 8 * S };
    style.WindowBorderSize = style.ChildBorderSize = 0;
    style.PopupBorderSize = S;
    style.GrabMinSize = 28 * S;
    style.ScrollbarSize = 12 * S;
    style.SelectableTextAlign = { 0, 0.5f };
    ImVec4* c = style.Colors;
    const auto color = [&](int i, ImU32 v) { c[i] = ImGui::ColorConvertU32ToFloat4(v); };
    color(ImGuiCol_Text, rgba(White));
    color(ImGuiCol_PopupBg, rgba(0x14204A, 250));
    color(ImGuiCol_Border, rgba(White, 50));
    color(ImGuiCol_ModalWindowDimBg, rgba(0x050A1E, 170));
    color(ImGuiCol_FrameBg, rgba(White, 28)); color(ImGuiCol_FrameBgHovered, rgba(White, 48)); color(ImGuiCol_FrameBgActive, rgba(White, 60));
    color(ImGuiCol_Button, rgba(White, 28)); color(ImGuiCol_ButtonHovered, rgba(White, 60)); color(ImGuiCol_ButtonActive, rgba(White, 80));
    color(ImGuiCol_Header, rgba(White, 40)); color(ImGuiCol_HeaderHovered, rgba(White, 40)); color(ImGuiCol_HeaderActive, rgba(White, 70));
    color(ImGuiCol_SliderGrab, rgba(Yellow)); color(ImGuiCol_SliderGrabActive, rgba(0xFFD766));
    color(ImGuiCol_NavHighlight, rgba(0x8FD3FF));
    color(ImGuiCol_ScrollbarBg, 0); color(ImGuiCol_ScrollbarGrab, rgba(White, 70));
}

void on_event(const SDL_Event& e) {
    // Before ImGui opens it. Without this a C button is Select there.
    if (e.type == SDL_CONTROLLERDEVICEADDED && sp::map_n64_pad(e.cdevice.which)) n64_pads.insert(SDL_JoystickGetDeviceInstanceID(e.cdevice.which));
    if (e.type == SDL_CONTROLLERDEVICEREMOVED) n64_pads.erase(e.cdevice.which);
    // The Steam Deck's desktop layout sends each control as a key too: one press would move 2 steps.
    if (e.type == SDL_CONTROLLERBUTTONDOWN || e.type == SDL_CONTROLLERBUTTONUP || (e.type == SDL_CONTROLLERAXISMOTION && std::abs(e.caxis.value) > 8000)) {
        const SDL_JoystickID id = e.type == SDL_CONTROLLERAXISMOTION ? e.caxis.which : e.cbutton.which;
        if (SDL_GameController* pad = SDL_GameControllerFromInstanceID(id); pad != nullptr && SDL_GameControllerGetVendor(pad) == 0x28DE) pad_used = SDL_GetTicks();
    }
    if (e.type == SDL_KEYDOWN && pad_used != 0 && SDL_GetTicks() - pad_used < 250) return;
    if (e.type == SDL_KEYDOWN && e.key.repeat) return;   // ImGui makes its own
    if (capture_event(e)) return;
    // ImGui's first arrow press only shows where the focus is; here it moves at once.
    if (e.type == SDL_KEYDOWN || e.type == SDL_CONTROLLERBUTTONDOWN) ImGui::GetCurrentContext()->NavDisableHighlight = false;
    ImGui_ImplSDL2_ProcessEvent(&e);
    if (e.type == SDL_QUIT) quit = true;
    if ((e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) || (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == SDL_CONTROLLER_BUTTON_B)) back = true;
    if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_F11)
        SDL_SetWindowFullscreen(window, SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN_DESKTOP ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
    if (e.type == SDL_DROPFILE) {
        const std::string file = e.drop.file;
        SDL_free(e.drop.file);
        if (job || message_open || capture) return;   // an answer is awaited
        // With a good copy the game does not look at another file.
        if (ready()) tell("You already have a ROM", "The game keeps its own copy, and that copy is good.");
        else {
            wanted = Screen::Home;
            check_rom(file);
        }
    }
}

#ifdef LAUNCHER_TEST
// A virtual gamepad, so SDL and ImGui see what a real one does. It holds one button; "" lets go.
void press_pad(const std::string& name) {
    static SDL_Joystick* pad = nullptr;
    if (pad == nullptr) {
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        pad = SDL_JoystickOpen(SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER, SDL_CONTROLLER_AXIS_MAX, SDL_CONTROLLER_BUTTON_MAX, 0));
        if (pad == nullptr) { printf("[no virtual gamepad] %s\n", SDL_GetError()); return; }
    }
    for (int i = 0; i < SDL_CONTROLLER_BUTTON_MAX; i++) SDL_JoystickSetVirtualButton(pad, i, !name.empty() && i == SDL_GameControllerGetButtonFromString(name.c_str()));
    for (const int axis : { SDL_CONTROLLER_AXIS_TRIGGERLEFT, SDL_CONTROLLER_AXIS_TRIGGERRIGHT })
        SDL_JoystickSetVirtualAxis(pad, axis, !name.empty() && axis == SDL_GameControllerGetAxisFromString(name.c_str()) ? 32767 : -32768);
}

// LAUNCHER_TEST_SCRIPT, words with spaces between: key:Down with:Down (the next word 1 frame later) wait:N (frames) ms:N idle (no job) shot:FILE drop:FILE pad:a (for 1 frame; pad: alone connects it) size:WxH close (the window) quit
void test_step() {
    static std::istringstream script(getenv("LAUNCHER_TEST_SCRIPT") != nullptr ? getenv("LAUNCHER_TEST_SCRIPT") : "");
    static int wait = 5;
    static bool idle = false, pressed = false;
    if (pressed) press_pad("");
    pressed = false;
    if (idle && job) return;
    idle = false;
    if (wait-- > 0) return;
    wait = 3;
    std::string word;
    if (!(script >> word)) return;
    const std::string what = word.substr(0, word.find(':')), more = word.find(':') == std::string::npos ? "" : word.substr(word.find(':') + 1);
    SDL_Event e{};
    if (what == "key" || what == "with") {
        if (what == "with") wait = 0;
        e.key.keysym.sym = SDL_GetKeyFromName(more.c_str());
        e.key.keysym.scancode = SDL_GetScancodeFromKey(e.key.keysym.sym);
        e.key.windowID = SDL_GetWindowID(window);
        for (Uint32 type : { SDL_KEYDOWN, SDL_KEYUP }) { e.type = e.key.type = type; SDL_PushEvent(&e); }
    }
    else if (what == "pad") { press_pad(more); pressed = true; }
    else if (what == "wait") wait = atoi(more.c_str());
    else if (what == "ms") SDL_Delay(atoi(more.c_str()));
    else if (what == "idle") idle = true;
    else if (what == "drop") { e.type = SDL_DROPFILE; e.drop.file = SDL_strdup(more.c_str()); SDL_PushEvent(&e); }
    else if (what == "size") { int w = 0, h = 0; sscanf(more.c_str(), "%dx%d", &w, &h); SDL_SetWindowSize(window, w, h); }
    else if (what == "shot") {
        int w, h;
        SDL_GetRendererOutputSize(renderer, &w, &h);
        SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 24, SDL_PIXELFORMAT_RGB24);
        SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_RGB24, s->pixels, s->pitch);
        SDL_SaveBMP(s, more.c_str());
        SDL_FreeSurface(s);
    }
    else if (what == "values") for (const auto& [key, value] : game().values) printf("[value] %s=%s\n", key.c_str(), value.c_str());
    else if (what == "close") { e.type = SDL_QUIT; SDL_PushEvent(&e); }
    else if (what == "quit") quit = true;
}
#endif

int fail(const std::string& text) {
    fprintf(stderr, "%s\n", text.c_str());
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Launcher", text.c_str(), window);
    return 1;
}

int run_window(const std::string& after) {
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) return fail(std::string("Could not open the display: ") + SDL_GetError());
    const std::string title = game().title + (game().subtitle.empty() ? "" : ": " + game().subtitle);
    const char* desktop = getenv("XDG_CURRENT_DESKTOP");
    const bool gaming = getenv("GAMESCOPE_WAYLAND_DISPLAY") != nullptr || (desktop != nullptr && strcmp(desktop, "gamescope") == 0);
    window = SDL_CreateWindow(title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1280, 800,
        SDL_WINDOW_RESIZABLE | (gaming ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0));
    if (window != nullptr) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_PRESENTVSYNC);
    if (window != nullptr && renderer == nullptr) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    if (renderer == nullptr) return fail(std::string("Could not open the window: ") + SDL_GetError());
    SDL_SetWindowMinimumSize(window, 640, 400);
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    ImGui_ImplSDL2_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDL2_SetGamepadMode(ImGui_ImplSDL2_GamepadMode_AutoAll);   // the first one alone is the Steam Deck itself, not the pad beside it
    ImGui_ImplSDLRenderer2_Init(renderer);
    if (!after.empty()) {
        const std::string text = game().exit_message(atoi(after.c_str()));
        game().rom_refused = atoi(after.c_str()) == 3;
        if (!text.empty()) tell("The game stopped", text);
    }
    if (core::clean_update(game())) tell("An update did not finish", "Press \"Check for updates\", or unpack the download from GitHub again and delete the folder .update. Your saves are safe.");
    // Files of an earlier version, or a setup that stopped: ask the game to check its copy.
    else if (game().setup_files() > 0) check_rom("");

    // A half-done step is worse than a wait: a job ends first.
    while ((!quit || job) && !play && !restart_after_update) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) on_event(e);
#ifdef LAUNCHER_TEST
        test_step();
#endif
        finish_job();
        if (wanted != screen) {
            screen = wanted;
            if (screen == Screen::Rom && folder.path.empty()) {
                const char* home_dir = getenv("HOME");
                const fs::path down = fs::path(home_dir != nullptr ? home_dir : "/") / "Downloads";
                open_folder(fs::is_directory(down) ? down : down.parent_path());
            }
        }
        if (capture_cancel != 0 && SDL_TICKS_PASSED(SDL_GetTicks(), capture_cancel)) end_capture("");
        if (pad_for_imgui()) io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
        else io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
        set_scale();
        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        const bool list_open = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);   // NewFrame closes it
        ImGui::NewFrame();
        draw_background(ImGui::GetBackgroundDrawList(), io.DisplaySize);
        // An open list takes the first "back" itself.
        if (list_open && !message_open) back = false;
        if (screen != Screen::Home) ImGui::GetBackgroundDrawList()->AddRectFilled({ 0, 0 }, io.DisplaySize, rgba(0x0A1236, 165));
        if (screen == Screen::Home) home();
        else if (screen == Screen::Rom) rom_screen();
        else settings_screen();
        message_box();
        if (back) wanted = Screen::Home;
        back = false;
        ImGui::Render();
        SDL_RenderSetScale(renderer, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
        SDL_SetRenderDrawColor(renderer, 11, 19, 52, 255);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData());
        SDL_RenderPresent(renderer);
#ifndef LAUNCHER_TEST
        SDL_Delay(SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS ? 4 : 40);
#endif
    }
    ImGui_ImplSDLRenderer2_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    window = nullptr;
    SDL_Quit();   // the game gets the screen and the gamepads for itself
    return 0;
}
}   // namespace

int main(int argc, char** argv) {
    std::string after;
    for (int i = 1; i + 1 < argc; i++) {
        if (strcmp(argv[i], "--after") == 0) after = argv[i + 1];
        if (strcmp(argv[i], "--game") == 0) chosen = std::max(0, atoi(argv[i + 1]));
    }
    try {
        self = fs::read_symlink("/proc/self/exe");
        // ImGui stops the program without a word when it is missing.
        core::read_file(self.parent_path() / "launcher/Roboto-Medium.ttf");
        games = core::load_games(self.parent_path() / "launcher/games.json");
        if (chosen >= games.size()) chosen = 0;
        const int code = run_window(after);
        if (code != 0) return code;
        const std::string number = std::to_string(chosen);
        if (restart_after_update && !quit) restart({ "--game", number });
        if (play) {
            const core::Result result = core::run(game().command("start"), false);
#ifdef LAUNCHER_TEST
            setenv("LAUNCHER_TEST_SCRIPT", "wait:5 quit", 1);
#endif
            restart({ "--game", number, "--after", std::to_string(result.code) });
        }
    }
    catch (const std::exception& e) {
        return fail(e.what());
    }
    return 0;
}
