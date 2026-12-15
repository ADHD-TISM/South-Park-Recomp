#ifndef SP_SHOT_H
#define SP_SHOT_H

#include <filesystem>

namespace sp {
    // Saves what the game window (an HWND) shows as <folder>\<prefix>-<date>-<time>.png, on a
    // thread of its own. False when one is still being taken. Call with the settings menu closed,
    // so the picture has no menu in it.
    bool take_screenshot(void* window, const std::filesystem::path& folder, const char* prefix);
}

#endif
