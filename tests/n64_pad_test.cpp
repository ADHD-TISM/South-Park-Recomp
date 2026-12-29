// The N64-style gamepads' SDL mappings, without a gamepad. The strings are SDL's own.
// build.bat n64_pad_test, then build/n64_pad_test.exe: prints "ok" or the failed line.
#include <cstdio>
#include <cstdlib>

#include "sp_n64pad.h"

static std::string sorted_has(const std::string& fields, std::initializer_list<const char*> wanted) {
    for (const char* w : wanted) {
        if (("," + fields).find("," + std::string(w) + ",") == std::string::npos) return w;
    }
    return {};
}
#define HAS(fields, ...) do { const std::string miss = sorted_has(fields, { __VA_ARGS__ }); \
    if (!miss.empty()) { std::printf("FAILED line %d: no %s in %s\n", __LINE__, miss.c_str(), (fields).c_str()); std::exit(1); } } while (0)
#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

int main() {
    using sp::n64_pad_fields;
    // SDL 2.32 on Linux, hid-nintendo (the 8BitDo 64 in X-input): made up by SDL from the button codes.
    const std::string plain = "050000007e0500001920000001800000,*,a:b0,b:b1,x:b3,y:b4,back:b10,guide:b12,start:b11,leftshoulder:b6,rightshoulder:b7,lefttrigger:b8,righttrigger:b9,dpup:h0.1,leftx:a0,lefty:a1,";
    std::string out = n64_pad_fields(plain, 0x057E, 0x2019, 0, 0x8001, false);
    HAS(out, "-righty:b10", "+righty:b3", "-rightx:b4", "+rightx:b2", "a:b0", "b:b1", "back:b5", "guide:b12", "righttrigger:b9");
    CHECK(out.find(",x:") == std::string::npos && out.find(",y:") == std::string::npos);
    CHECK(n64_pad_fields("g,n," + out, 0x057E, 0x2019, 0, 0x8001, false).empty());   // done once
    HAS(n64_pad_fields(plain, 0x057E, 0x2019, 0, 0x0001, false), "-righty:b2", "+righty:b7", "-rightx:b3", "+rightx:b8", "a:b1");
    CHECK(n64_pad_fields(plain, 0x057E, 0x2019, 0, 0x8001, true).empty());
    // SDL's Switch driver: SDL2, then SDL3.
    out = n64_pad_fields("g,n,a:b0,b:b1,back:b4,dpdown:b12,dpleft:b13,dpright:b14,dpup:b11,guide:b5,leftshoulder:b9,leftstick:b7,lefttrigger:a4,leftx:a0,lefty:a1,rightshoulder:b10,righttrigger:a5,start:b6,x:b2,y:b3,misc1:b15,", 0x057E, 0x2019, 'h', 0, true);
    HAS(out, "-righty:b3", "+righty:a5", "-rightx:b2", "+rightx:b4", "righttrigger:b7", "back:b15", "dpup:b11", "a:b0");
    CHECK(out.find("back:b4") == std::string::npos && out.find("righttrigger:a5") == std::string::npos && out.find("leftstick") == std::string::npos);
    out = n64_pad_fields("g,n,a:b0,b:b1,back:b3,dpdown:h0.4,dpleft:h0.8,dpright:h0.2,dpup:h0.1,guide:b5,leftshoulder:b9,lefttrigger:a4,leftx:a0,lefty:a1,misc1:b11,misc2:b4,rightshoulder:b10,righttrigger:b7,start:b6,x:a5,y:b2,type:n64,", 0x057E, 0x2019, 'h', 0, false);
    HAS(out, "-righty:b3", "+righty:a5", "-rightx:b2", "+rightx:b4", "righttrigger:b7", "back:b11", "dpup:h0.1");
    // SDL3's 8BitDo 64 in D-input (3.4.12 has no type field; the Windows line has two backs).
    out = n64_pad_fields("g,8BitDo 64 Bluetooth Controller,a:b0,b:b1,back:-a3,dpup:h0.1,guide:b12,leftshoulder:b6,leftstick:b13,lefttrigger:a5,leftx:a0,lefty:a1,misc1:b17,misc2:+a2,misc3:b10,rightshoulder:b7,righttrigger:a4,start:b11,x:+a3,y:-a2,", 0x2DC8, 0x3019, 0, 1, false);
    HAS(out, "-righty:-a3", "+righty:+a3", "-rightx:-a2", "+rightx:+a2", "back:b10", "lefttrigger:a5", "a:b0");
    out = n64_pad_fields("g,n,type:n64,a:b0,b:b1,back:-a5,back:b10,lefty:a2,misc2:+a3,x:+a5,y:-a3,", 0x2DC8, 0x3019, 0, 0, true);
    HAS(out, "-righty:-a5", "back:b10", "+righty:+a5", "-rightx:-a3", "+rightx:+a3");
    // Plain SDL2 (2.0.20) makes up a mapping for it, with the C stick's axes as triggers.
    out = n64_pad_fields("g,n,a:b0,b:b1,x:b3,y:b4,back:b10,rightstick:b14,leftx:a0,lefty:a1,lefttrigger:a2,righttrigger:a3,", 0x2DC8, 0x3019, 0, 1, false);
    HAS(out, "rightx:a2", "righty:a3", "lefttrigger:a5", "righttrigger:a4", "a:b0", "back:b10");
    CHECK(sp::is_n64_pad("g,n,a:b0,", 0x2DC8, 0x3019) && sp::is_n64_pad("g,n,a:b0,type:n64,", 1, 2) && !sp::is_n64_pad("g,n,a:b0,", 0x045E, 0x0B12));
    CHECK(std::string(sp::n64_pad_name("b", false)) == "x" && std::string(sp::n64_pad_name("b", true)) == "b" && std::string(sp::n64_pad_name("lefttrigger", true)) == "righttrigger");
    // Left alone: the same pad with a right stick, and every other gamepad.
    CHECK(n64_pad_fields("g,n,a:b0,b:b1,back:b10,rightx:a2,righty:a3,", 0x2DC8, 0x3019, 0, 1, false).empty());
    CHECK(n64_pad_fields("g,n,a:b0,b:b1,x:b2,y:b3,back:b4,misc2:b9,", 0x045E, 0x0B12, 0, 1, false).empty());
    CHECK(n64_pad_fields("", 0, 0, 0, 0, false).empty());
    std::puts("ok");
}
