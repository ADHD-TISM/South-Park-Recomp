#ifndef SP_N64PAD_SDL_H
#define SP_N64PAD_SDL_H

#include <cstdio>
#include <string>

#include <SDL.h>

#include "sp_n64pad.h"

namespace sp {
    // N64-style gamepads: the C buttons become the right stick (sp_n64pad.h). Before the pad is opened.
    // True: it is one.
    inline bool map_n64_pad(int index) {
        const uint16_t vendor = SDL_JoystickGetDeviceVendor(index), product = SDL_JoystickGetDeviceProduct(index);
        const char driver = (char)SDL_JoystickGetDeviceGUID(index).data[14];
        char* now = SDL_GameControllerMappingForDeviceIndex(index);
        if (now == nullptr) {
            return false;
        }
        const bool n64 = is_n64_pad(now, vendor, product);
#ifdef _WIN32
        constexpr bool windows = true;
#else
        constexpr bool windows = false;
#endif
        const std::string fields = n64_pad_fields(now, vendor, product, driver, SDL_JoystickGetDeviceProductVersion(index), windows);
        if (!fields.empty()) {
            char guid[33] = {};
            SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(index), guid, sizeof guid);
            fprintf(stderr, "[pad] N64 gamepad, was %s\n", now);
            if (SDL_GameControllerAddMapping((std::string(guid) + ",N64 gamepad," + fields).c_str()) < 0) {
                fprintf(stderr, "[pad] %s\n", SDL_GetError());
            }
        }
        SDL_free(now);
        // SDL keeps a mapping from SDL_GAMECONTROLLERCONFIG: without the right stick it is a gamepad like any other.
        char* used = SDL_GameControllerMappingForDeviceIndex(index);
        const std::string mapping = used != nullptr ? used : "";
        SDL_free(used);
        const bool ready = n64 && mapping.find("rightx") != std::string::npos && mapping.find("righty") != std::string::npos;
        if (n64) {
            fprintf(stderr, "[pad] N64 gamepad: the C buttons are %s\n", ready ? "the right stick" : "not known");
        }
        return ready;
    }
}

#endif
