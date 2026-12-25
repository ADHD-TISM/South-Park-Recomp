// Screenshot key (F12): the game window's picture as a PNG in <data>\screenshots.
//
// The picture is taken with PrintWindow(PW_RENDERFULLCONTENT), which asks the desktop
// compositor for what the window shows, so the D3D12 and Vulkan swap chains are both covered
// and the renderer needs no read-back of its own. It runs on its own thread: the window
// thread keeps pumping messages while the picture is taken and written.
#ifdef _WIN32   // no F12 screenshot on Linux: Steam and the desktop have their own
#include "sp_shot.h"

#include <algorithm>
#include <atomic>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <new>
#include <thread>
#include <vector>

#include <Windows.h>

#include "miniz.h"

namespace {
    // The PNG's compression, by miniz: it returns null when memory runs out, and stb then returns
    // 0 (stb_image_write.h checks the result). stb's own compressor asserts instead
    // (stbiw__sbgrowf) and could end the game. The buffer is malloc'd, as stb's free() expects.
    // The compressed bytes, grown with realloc; freed here on every failure (miniz's own
    // tdefl_compress_mem_to_heap leaks its buffer when a realloc fails).
    struct Deflated {
        unsigned char* data = nullptr;
        size_t size = 0, capacity = 0;
    };

    mz_bool put_deflated(const void* bytes, int length, void* user) {
        Deflated* out = static_cast<Deflated*>(user);
        if (out->size + (size_t)length > out->capacity) {
            const size_t capacity = std::max<size_t>(out->capacity * 2, out->size + (size_t)length + 65536);
            unsigned char* grown = static_cast<unsigned char*>(std::realloc(out->data, capacity));
            if (grown == nullptr) {
                return MZ_FALSE;
            }
            out->data = grown;
            out->capacity = capacity;
        }
        std::memcpy(out->data + out->size, bytes, (size_t)length);
        out->size += (size_t)length;
        return MZ_TRUE;
    }

    // The compressed data stb has not freed yet. stb frees it once the PNG is put together, but
    // returns without freeing it if that last allocation fails (stb_image_write.h, after
    // stbi_zlib_compress): take() frees it then. One screenshot at a time (busy), on its thread.
    thread_local void* png_zlib = nullptr;

    void png_free(void* data) {
        if (data == png_zlib) {
            png_zlib = nullptr;
        }
        std::free(data);
    }

    unsigned char* png_deflate(unsigned char* data, int length, int* out_length, int quality) {
        // Test aid: SP_SHOT_NOMEM=1 fails the compression, as if memory ran out (read at F12 only).
        static const bool no_memory = std::getenv("SP_SHOT_NOMEM") != nullptr;
        Deflated out;
        const bool ok = !no_memory && tdefl_compress_mem_to_output(data, (size_t)length, put_deflated, &out,
            tdefl_create_comp_flags_from_zip_params(quality < 0 || quality > 9 ? 6 : quality, 15, MZ_DEFAULT_STRATEGY));
        if (!ok || out.size > (size_t)INT_MAX) {
            std::free(out.data);
            return nullptr;
        }
        *out_length = (int)out.size;
        png_zlib = out.data;
        return out.data;
    }
}

#define STBIW_MALLOC(size) std::malloc(size)
#define STBIW_REALLOC(data, size) std::realloc(data, size)
#define STBIW_FREE(data) png_free(data)
#define STBIW_ZLIB_COMPRESS png_deflate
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
        // At most 8K (7680x4320, about 33 million pixels): the bitmap and the RGB copy then take
        // about 230 MB together, and a bigger window gets no screenshot instead of a memory error.
        if (width <= 0 || height <= 0 || (int64_t)width * height > 7680LL * 4320) {
            fprintf(stderr, "[shot] the window is %dx%d, over the 7680x4320 a screenshot allows\n", width, height);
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
            try {
                rgb.resize((size_t)width * height * 3);
            }
            catch (const std::bad_alloc&) {
                fprintf(stderr, "[shot] not enough memory for a %dx%d screenshot\n", width, height);
                ok = false;
            }
        }
        if (ok) {
            const uint8_t* bgra = static_cast<const uint8_t*>(bits);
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
        // Written whole under a temporary name first (one per game copy), then renamed to the
        // first free number: a quit mid-write leaves only a .tmp, never a cut-off or empty PNG,
        // and the rename never replaces another file.
        const std::filesystem::path temp = folder / (prefix + "-" + std::to_string(GetCurrentProcessId()) + ".png.tmp");
        Output out{ CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr), false };
        bool ok = out.file != INVALID_HANDLE_VALUE;
        DWORD error = ok ? 0 : GetLastError();
        if (ok) {
            ok = stbi_write_png_to_func(write_chunk, &out, width, height, 3, rgb.data(), width * 3) != 0 && !out.failed;
            std::free(png_zlib);   // null unless stb failed after the compression
            png_zlib = nullptr;
            error = ok ? 0 : GetLastError();
            ok = CloseHandle(out.file) != FALSE && ok;
        }
        if (!ok) {
            DeleteFileW(temp.c_str());
            fprintf(stderr, "[shot] could not write a screenshot in screenshots (error %lu; disk full, or not enough memory?)\n", error);
            return;
        }
        for (int n = 1; n <= 99; n++) {
            std::string name = prefix + "-" + stamp + (n > 1 ? "-" + std::to_string(n) : std::string()) + ".png";
            if (MoveFileExW(temp.c_str(), (folder / name).c_str(), 0)) {
                fprintf(stderr, "[shot] screenshots\\%s (%dx%d)\n", name.c_str(), width, height);
                return;
            }
            error = GetLastError();
            if (error != ERROR_ALREADY_EXISTS && error != ERROR_FILE_EXISTS) {
                DeleteFileW(temp.c_str());
                fprintf(stderr, "[shot] could not create screenshots\\%s (error %lu)\n", name.c_str(), error);
                return;
            }
        }
        DeleteFileW(temp.c_str());
        fprintf(stderr, "[shot] too many screenshots this second; none saved\n");
    }
}

bool sp::take_screenshot(void* window, const std::filesystem::path& folder, const char* prefix) {
    if (window == nullptr || busy.exchange(true)) {
        return false; // one at a time; a held key does not queue more
    }
    // Nothing may leave the worker (it would end the game): every failure is logged, and busy
    // is cleared on every way out, also when the thread cannot be started.
    try {
        std::thread([window, folder, name = std::string(prefix)] {
            try {
                take(static_cast<HWND>(window), folder, name);
            }
            catch (const std::exception& e) {
                fprintf(stderr, "[shot] screenshot failed: %s\n", e.what());
            }
            catch (...) {
                fprintf(stderr, "[shot] screenshot failed\n");
            }
            busy.store(false);
        }).detach();
    }
    catch (const std::exception& e) {
        fprintf(stderr, "[shot] could not start the screenshot: %s\n", e.what());
        busy.store(false);
        return false;
    }
    return true;
}
#endif
