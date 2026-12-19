// Modern controls (control_style = modern). The N64 code adds delay to the player's aim and walk
// in several places: each pad read moves the stick only half way to its new place (func_0022C1F8),
// the controls are turned into actions at the end of a frame for the next one (func_00235680), the
// up and down look closes 9 % of its gap per frame and springs back when the stick is let go, and
// walking takes 12 frames to reach full speed. In this style the hooks below (southpark.*.toml.in)
// read the pad, keys and mouse right before the player's update, turn the view by exactly that
// much, and speed up the start and stop of a walk. With control_style = n64 they do nothing.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "SDL.h"

#include "recomp.h"
#include "sp_game.h"
#include "sp_hooks.h"

extern "C" void SP_FUNC_MAP_CONTROLS(uint8_t* rdram, recomp_context* ctx);

namespace {
    // Player struct offsets (the actor's own fields come first). The same in both releases.
    constexpr int yaw_at = 0x70;          // radians
    constexpr int pad_index_at = 0xA4C;   // s16
    constexpr int layout_at = 0xA50;      // pointer: the player's options, CONTROL TYPE at +1
    constexpr int controls_at = 0xAF4;    // pad pointer, look x and y, sidestep, walk, button words
    constexpr int look_x_at = 0xAF8, look_y_at = 0xAFC, sidestep_at = 0xB00, walk_at = 0xB04;
    constexpr int pitch_at = 0xB60;       // radians, above 0 looks up
    constexpr int zoom_at = 0xC10;        // 0 none .. 1 full; the game turns slower by 0.99 of it
#ifdef SP_REGION_BR
    constexpr uint32_t frame_time = 0x800AB6B8;
#else
    constexpr uint32_t frame_time = 0x800AB698;   // float, in 1/15 s: 0.5 at 30 frames a second
#endif
    constexpr int state_at = 0xAAC;       // s16: 2 standing, 3 walking, 4 and 5 in the air, ...
    constexpr int state_climb = 14;
    constexpr float pitch_limit = 1.5f;   // the game's own is pi / 2

    // The player whose update runs now, and the turn it has still to make. Game thread only.
    uint32_t active = 0;
    float yaw_left = 0.0f, pitch_left = 0.0f;

    float read_float(uint8_t* rdram, int offset, uint32_t base) {
        float v;
        const uint32_t bits = (uint32_t)MEM_W(offset, (gpr)(int32_t)base);
        std::memcpy(&v, &bits, 4);
        return v;
    }

    int32_t float_bits(float v) {
        int32_t bits;
        std::memcpy(&bits, &v, 4);
        return bits;
    }

    void write_float(uint8_t* rdram, int offset, uint32_t base, float v) {
        MEM_W(offset, (gpr)(int32_t)base) = float_bits(v);
    }
}

#if defined(SP_TEST_AIDS) && !defined(SP_REGION_BR)
extern "C" void func_00200C94(uint8_t* rdram, recomp_context* ctx);   // the map triangle at a point

// SP_WARP="episode-stage:x,y,z,yaw" (test aid): 3 s into play there, put the player at that place
// (yaw in degrees; 180 faces +z).
static void warp(uint8_t* rdram, recomp_context* ctx, uint32_t player) {
    static unsigned episode = 0, stage = 0;
    static float x = 0, y = 0, z = 0, yaw = 0;
    static bool waiting = std::getenv("SP_WARP") != nullptr &&
        std::sscanf(std::getenv("SP_WARP"), "%u-%u:%f,%f,%f,%f", &episode, &stage, &x, &y, &z, &yaw) == 6;
    static uint32_t since = 0;
    if (!waiting || (uint32_t)MEM_W(0, (gpr)(int32_t)(0x80000000u + sp::ram::episode)) != episode ||
        (uint32_t)MEM_W(0, (gpr)(int32_t)(0x80000000u + sp::ram::stage)) != stage) {
        since = 0;
        return;
    }
    if (since == 0) {
        since = SDL_GetTicks();
    }
    if (SDL_GetTicks() - since < 3000) {
        return;
    }
    waiting = false;
    write_float(rdram, 4, player, x);
    write_float(rdram, 8, player, y);
    write_float(rdram, 12, player, z);
    write_float(rdram, yaw_at, player, yaw / 57.29578f);
    const recomp_context saved = *ctx;
    ctx->r4 = (gpr)(int32_t)0x800C2A80;
    ctx->r5 = (gpr)(int32_t)(player + 4);
    func_00200C94(rdram, ctx);
    const uint32_t triangle = (uint32_t)ctx->r2;
    *ctx = saved;
    if (triangle != 0) {
        MEM_W(0x10, (gpr)(int32_t)player) = (int32_t)triangle;
    }
    fprintf(stderr, "[sp] warp at %u ms: map triangle %08X\n", SDL_GetTicks(), triangle);
}
#endif

extern "C" void sp_modern_player(uint8_t* rdram, recomp_context* ctx) {
    active = 0;
    const uint32_t player = (uint32_t)ctx->r16;
#if defined(SP_TEST_AIDS) && !defined(SP_REGION_BR)
    warp(rdram, ctx, player);
#endif
#ifdef SP_TEST_AIDS
    // SP_TRACE_AIM=ms (test aid): from then on, a line per player update with the view and the
    // walking speed the last one left (600 lines).
    static const int trace_from = std::getenv("SP_TRACE_AIM") != nullptr ? std::atoi(std::getenv("SP_TRACE_AIM")) : -1;
    static int trace_lines = 0;
    if (trace_from >= 0 && (int)SDL_GetTicks() >= trace_from && trace_lines < 600) {
        trace_lines++;
        fprintf(stderr, "[aim] %u ms: yaw %.2f pitch %.2f walk %.2f side %.2f at %.1f %.1f %.1f state %d buttons %04X\n", SDL_GetTicks(),
            read_float(rdram, yaw_at, player) * 57.29578f, read_float(rdram, pitch_at, player) * 57.29578f,
            read_float(rdram, 0xB20, player), read_float(rdram, 0xB24, player), read_float(rdram, 4, player), read_float(rdram, 8, player), read_float(rdram, 12, player),
            MEM_H(state_at, (gpr)(int32_t)player), (uint32_t)MEM_W(0xB0C, (gpr)(int32_t)player));
    }
#endif
    const int port = MEM_H(pad_index_at, (gpr)(int32_t)player);
    if (port < 0 || port >= 4) {
        return;
    }
    // Climbing tilts the view up the wall. The N64 code eases it back to the middle after a jump off
    // it; here it eases back to where the player looked before the climb, unless they look themselves.
    static float pitch_before[4] = {};
    static bool after_climb[4] = {};
    static uint32_t last_update[4] = {};
    const uint32_t now = SDL_GetTicks();
    // Another level starts with the view exactly level; a long pause keeps it where it was.
    const bool gap = now - std::exchange(last_update[port], now) > 1000 && read_float(rdram, pitch_at, player) == 0.0f;
    sp::ModernInput in;
    const bool modern = sp::read_modern_input(port, in);
    const bool climbing = MEM_H(state_at, (gpr)(int32_t)player) == state_climb;
    if ((gap || !modern) && !climbing) {   // a pause on the wall keeps it
        after_climb[port] = false;
        pitch_before[port] = 0.0f;
    }
    if (!modern) {
        return;
    }
    // The game's own step from pad to actions, now instead of at the end of the last frame: a
    // button acts one frame sooner. The game's later call sets them up again for the next frame.
    const recomp_context saved = *ctx;
    ctx->r4 = (gpr)(int32_t)(player + controls_at);
    ctx->r5 = MEM_W(layout_at, (gpr)(int32_t)player);
    const gpr options = ctx->r5;
    const int8_t layout = MEM_B(1, options);
    MEM_B(1, options) = 0;   // TO-ROCK's buttons, whatever the game's CONTROL TYPE says
    SP_FUNC_MAP_CONTROLS(rdram, ctx);
    MEM_B(1, options) = layout;
    *ctx = saved;
    write_float(rdram, look_x_at, player, 0.0f);
    write_float(rdram, look_y_at, player, 0.0f);
    write_float(rdram, sidestep_at, player, in.move_x);
    write_float(rdram, walk_at, player, in.move_y);

    const float pitch = read_float(rdram, pitch_at, player);
    if (climbing) {
        after_climb[port] = true;
        // On a climbable wall the game turns the player to face it, and the look only moves the
        // head: that code (func_00234424) stays in charge, with this look as an N64 stick.
        write_float(rdram, look_x_at, player, std::clamp(in.yaw_rate * 0.21f + in.yaw_step * 36.0f, -1.0f, 1.0f));
        write_float(rdram, look_y_at, player, -std::clamp(in.pitch_rate * 0.34f + in.pitch_step * 36.0f, -1.0f, 1.0f));
        return;
    }
    const float seconds = std::clamp(read_float(rdram, 0, frame_time) / 15.0f, 0.0f, 0.1f);
    const float zoom = 1.0f - 0.99f * std::clamp(read_float(rdram, zoom_at, player), 0.0f, 1.0f);
    yaw_left = (in.yaw_rate * seconds + in.yaw_step) * zoom;
    pitch_left = (in.pitch_rate * seconds + in.pitch_step) * zoom;
    if (after_climb[port]) {
        const float back = pitch_before[port] - pitch;
        if (pitch_left != 0.0f || std::fabs(back) < 0.02f) {
            after_climb[port] = false;
        }
        else {
            pitch_left = back * 0.35f;
        }
    }
    else {
        pitch_before[port] = pitch;
    }
    active = player;
}

extern "C" void sp_modern_player_end(void) {
    active = 0;
}

// The look code of every player state but climbing moves the yaw and the pitch with this step, and
// only when the player may look around. So the turn is made here, at once, and the step finds its
// target met. Climbing (it may start during this update) turns toward the wall with it.
extern "C" void sp_modern_turn(uint8_t* rdram, recomp_context* ctx) {
    if (active == 0 || MEM_H(state_at, (gpr)(int32_t)active) == state_climb) {
        return;
    }
    const uint32_t angle = (uint32_t)ctx->r4;
    float value;
    if (angle == active + yaw_at) {
        value = read_float(rdram, 0, angle) + std::exchange(yaw_left, 0.0f);
    }
    else if (angle == active + pitch_at) {
        value = std::clamp(read_float(rdram, 0, angle) + std::exchange(pitch_left, 0.0f), -pitch_limit, pitch_limit);
    }
    else {
        return;
    }
    write_float(rdram, 0, angle, value);
    ctx->r5 = float_bits(value);
}

extern "C" void sp_modern_walk(recomp_context* ctx) {
    if (active != 0) {
        ctx->f14.fl *= 4.0f;   // full speed after 3 frames, not 12
    }
}
