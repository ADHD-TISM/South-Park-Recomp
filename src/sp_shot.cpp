// Screenshot key (F12): the game window's picture as a PNG in <data>\screenshots.
//
// The picture is taken with PrintWindow(PW_RENDERFULLCONTENT), which asks the desktop
// compositor for what the window shows, so the D3D12 and Vulkan swap chains are both covered
// and the renderer needs no read-back of its own. It runs on its own thread: the window
// thread keeps pumping messages while the picture is taken and written.
#include "sp_shot.h"

#include <atomic>
#include <cstdio>
#include <ctime>
#include <thread>
#include <vector>

#include <Windows.h>

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"

namespace {
    std::atomic_bool busy{ false };

    // The client area as 24-bit RGB rows, top row first. False if the window is minimised or
    // has no size, or PrintWindow fails.
    bool grab(HWND window, int& width, int& height, std::vector<uint8_t>& rgb) {
        RECT client{};
        // A minimised window has no picture to give.
        if (IsIconic(window) || !GetClientRect(window, &client)) {
            return false;
        }
        width = client.right - client.left;
        height = client.bottom - client.top;
        if (width <= 0 || height <= 0 || width > 16384 || height > 16384) {
            return false;
        }
        HDC screen = GetDC(nullptr);
        HDC memory = CreateCompatibleDC(screen);
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height; // top-down
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        bool ok = false;
        if (memory != nullptr && bitmap != nullptr) {
            HGDIOBJ old = SelectObject(memory, bitmap);
            // 1 = PW_CLIENTONLY, 2 = PW_RENDERFULLCONTENT (needed for flip-model swap chains).
            ok = PrintWindow(window, memory, 1 | 2) != FALSE;
            GdiFlush();
            SelectObject(memory, old);
        }
        if (ok) {
            const uint8_t* bgra = static_cast<const uint8_t*>(bits);
            rgb.resize((size_t)width * height * 3);
            for (size_t i = 0, n = (size_t)width * height; i < n; i++) {
                rgb[i * 3 + 0] = bgra[i * 4 + 2];
                rgb[i * 3 + 1] = bgra[i * 4 + 1];
                rgb[i * 3 + 2] = bgra[i * 4 + 0];
            }
        }
        if (bitmap != nullptr) DeleteObject(bitmap);
        if (memory != nullptr) DeleteDC(memory);
        ReleaseDC(nullptr, screen);
        return ok;
    }

    // stbi_write_png_to_func does not look at what the callback did: a failed write is kept here.
    struct Output {
        HANDLE file;
        bool failed;
    };

    void write_chunk(void* context, void* data, int size) {
        Output* out = static_cast<Output*>(context);
        DWORD written = 0;
        if (size > 0 && !out->failed &&
                (!WriteFile(out->file, data, (DWORD)size, &written, nullptr) || written != (DWORD)size)) {
            out->failed = true;
        }
    }

    void take(HWND window, std::filesystem::path folder, std::string prefix) {
        int width = 0, height = 0;
        std::vector<uint8_t> rgb;
        if (!grab(window, width, height, rgb)) {
            fprintf(stderr, "[shot] the window's picture could not be read; no screenshot\n");
            return;
        }
        std::error_code ec;
        std::filesystem::create_directories(folder, ec);
        // southpark-20261215-071530.png; a second one in the same second gets -2, -3, ...
        const std::time_t now = std::time(nullptr);
        std::tm local{};
        localtime_s(&local, &now);
        char stamp[32];
        std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &local);
        for (int n = 1; n <= 99; n++) {
            std::string name = prefix + "-" + stamp + (n > 1 ? "-" + std::to_string(n) : std::string()) + ".png";
            const std::filesystem::path path = folder / name;
            // CREATE_NEW reserves the name (never over another file); the picture is written under
            // name.tmp and renamed over it when whole, so a quit mid-write leaves no cut-off PNG.
            HANDLE reserved = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (reserved == INVALID_HANDLE_VALUE) {
                const DWORD error = GetLastError();
                if (error == ERROR_FILE_EXISTS) {
                    continue;
                }
                fprintf(stderr, "[shot] could not create screenshots\\%s (error %lu)\n", name.c_str(), error);
                return;
            }
            CloseHandle(reserved);
            std::filesystem::path temp = path;
            temp += L".tmp";
            Output out{ CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr), false };
            bool ok = out.file != INVALID_HANDLE_VALUE;
            if (ok) {
                ok = stbi_write_png_to_func(write_chunk, &out, width, height, 3, rgb.data(), width * 3) != 0 && !out.failed;
                ok = CloseHandle(out.file) != FALSE && ok;
                ok = ok && MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE;
            }
            if (!ok) {
                DeleteFileW(temp.c_str());
                DeleteFileW(path.c_str());
                fprintf(stderr, "[shot] could not write screenshots\\%s (disk full?)\n", name.c_str());
                return;
            }
            fprintf(stderr, "[shot] screenshots\\%s (%dx%d)\n", name.c_str(), width, height);
            return;
        }
        fprintf(stderr, "[shot] too many screenshots this second; none saved\n");
    }
}

bool sp::take_screenshot(void* window, const std::filesystem::path& folder, const char* prefix) {
    if (window == nullptr || busy.exchange(true)) {
        return false; // one at a time; a held key does not queue more
    }
    std::thread([window, folder, name = std::string(prefix)] {
        take(static_cast<HWND>(window), folder, name);
        busy.store(false);
    }).detach();
    return true;
}
