#ifndef SP_N64PAD_H
#define SP_N64PAD_H

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace sp {
    // now: SDL's mapping string (GUID,name,fields).
    inline bool is_n64_pad(const std::string& now, uint16_t vendor, uint16_t product) {
        return (vendor == 0x057E && product == 0x2019) || (vendor == 0x2DC8 && product == 0x3019) || now.find(",type:n64,") != std::string::npos;
    }

    // An N64-style gamepad answers to these names in the pad_* lists, so the default lists fit it: Z fires
    // in both styles, and in the N64 style B (which has no button of a twin-stick pad's X beside it) is B.
    // Works both ways: SDL's name to the list's, the list's to SDL's.
    inline const char* n64_pad_name(const char* name, bool modern) {
        const std::string n = name;
        if (n == "lefttrigger") return "righttrigger";
        if (n == "righttrigger") return "lefttrigger";
        if (!modern && n == "b") return "x";
        if (!modern && n == "x") return "b";
        return name;
    }

    // Gamepads made like an N64 controller (Nintendo's own for the Switch, 8BitDo 64): SDL gives their
    // four C buttons to other controls (View opens our menu) or, with no SDL2 name, to none. Returns the
    // fields of an SDL mapping that has the C buttons as the right stick; empty: leave the pad as it is.
    // now: SDL's mapping string (GUID,name,fields). driver, version: from the device's SDL GUID.
    inline std::string n64_pad_fields(const std::string& now, uint16_t vendor, uint16_t product, char driver, uint16_t version, bool windows) {
        std::vector<std::pair<std::string, std::string>> fields;
        bool n64 = vendor == 0x2DC8 && product == 0x3019;   // 8BitDo 64, D-input
        size_t at = now.find(',');
        at = at == std::string::npos ? at : now.find(',', at + 1);
        while (at != std::string::npos) {
            const size_t begin = at + 1;
            at = now.find(',', begin);
            const std::string field = now.substr(begin, at == std::string::npos ? at : at - begin);
            const size_t colon = field.find(':');
            if (colon == std::string::npos) continue;
            const std::string name = field.substr(0, colon);
            if (name.find("rightx") != std::string::npos || name.find("righty") != std::string::npos) {
                return {};   // it has a right stick already, also when the player's own mapping says so
            }
            n64 = n64 || field == "type:n64";
            fields.emplace_back(name, field.substr(colon + 1));
        }
        const bool nintendo = vendor == 0x057E && product == 0x2019;   // also the 8BitDo 64 in X-input on Linux
        std::string out;
        if (nintendo && driver == 'h') {
            // SDL's own Switch driver. SDL2 and SDL3 number the D-pad and Capture differently: keep theirs.
            for (const auto& [name, value] : fields) {
                if (name == "misc1") out += "back:" + value + ",";
                else if (name != "x" && name != "y" && name != "back" && name != "misc2" && name != "leftstick" && name != "righttrigger") {
                    out += name + ":" + value + ",";
                }
            }
            return out + "-righty:b3,+righty:a5,-rightx:b2,+rightx:b4,righttrigger:b7,";
        }
        if (nintendo && !windows) {
            const std::string same = "dpup:h0.1,dpright:h0.2,dpdown:h0.4,dpleft:h0.8,leftx:a0,lefty:a1,guide:b12,";
            // Linux' hid-nintendo driver sets the version's top bit; without it the pad's own numbers arrive.
            return same + ((version & 0x8000) != 0
                ? "a:b0,b:b1,leftshoulder:b6,rightshoulder:b7,lefttrigger:b8,righttrigger:b9,start:b11,back:b5,"
                  "-righty:b10,+righty:b3,-rightx:b4,+rightx:b2,"
                : "a:b1,b:b0,leftshoulder:b4,rightshoulder:b5,lefttrigger:b6,righttrigger:b10,start:b9,back:b13,"
                  "-righty:b2,+righty:b7,-rightx:b3,+rightx:b8,");
        }
        if (vendor == 0x2DC8 && product == 0x3019 && !windows && now.find(",misc2:") == std::string::npos) {
            return "a:b0,b:b1,leftshoulder:b6,rightshoulder:b7,lefttrigger:a5,righttrigger:a4,start:b11,back:b10,guide:b12,leftstick:b13,"
                   "dpup:h0.1,dpright:h0.2,dpdown:h0.4,dpleft:h0.8,leftx:a0,lefty:a1,rightx:a2,righty:a3,";   // plain SDL2 does not know this pad
        }
        // SDL3 (also under SDL2 programs, through sdl2-compat): C up, down, left, right = back, x, y, misc2.
        bool up = false, right = false;
        for (const auto& [name, value] : fields) {
            if (name == "back" && !up) { out += "-righty:" + value + ","; up = true; }
            else if (name == "x") out += "+righty:" + value + ",";
            else if (name == "y") out += "-rightx:" + value + ",";
            else if (name == "misc2") { out += "+rightx:" + value + ","; right = true; }
            else out += (name == "misc3" ? "back" : name) + ":" + value + ",";
        }
        return n64 && up && right ? out : std::string();
    }
}

#endif
