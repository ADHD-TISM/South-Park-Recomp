/* Functions called from [[patches.hook]] text in southpark.us.toml.in.
 * Included by every recompiled file (recomp_include). */
#ifndef SP_HOOKS_H
#define SP_HOOKS_H

#ifdef __cplusplus
extern "C" {
#endif

/* After the VM thread answers a "register region" request in func_00290978.
 * r2 = virtual address given to the region, r18 = size, r19 = ROM offset. */
void sp_vm_region_mapped(uint8_t* rdram, recomp_context* ctx);

/* Widescreen: widen the camera's culling frustum to the window shape. Called in the camera
 * set-up (func_0025B68C) when f21 = vertical FOV in degrees * aspect, before it becomes
 * the half horizontal angle. */
void sp_widen_cull(recomp_context* ctx);
// Native 60: in the main loop, after the game set its step for this frame (sp_os.cpp).
void sp_native60_frame(uint8_t* rdram);
void sp_jump_hold(uint8_t* rdram, recomp_context* ctx);
void sp_jump_release(uint8_t* rdram, recomp_context* ctx);

/* The game's list of the textures of one picture: 32 bytes each, room for 100. A wide window shows more, and
 * houses lost their roofs and windows. This one is above the console's 8 MB and the menu's pictures
 * (sp_menu.cpp, art_phys), below the runtime's heap at 16 MB. */
#define SP_TEXTURE_LIMIT 300
#define SP_TEXTURE_LIST ((gpr)(int32_t)0x80F00000)

/* Modern controls (sp_modern.cpp). Player update: before (r16 = player) and after. */
void sp_modern_player(uint8_t* rdram, recomp_context* ctx);
void sp_modern_player_end(void);
/* Entry of the game's "move the angle at r4 toward r5" step. */
void sp_modern_turn(uint8_t* rdram, recomp_context* ctx);
/* Before the walk code's speed-up and slow-down calls: f14 = rate. */
void sp_modern_walk(recomp_context* ctx);

/* Debug print from a hook: label and three values. Prints the first 12 calls per label. */
void sp_debug3(const char* label, uint32_t a, uint32_t b, uint32_t c);

#ifdef __cplusplus
}
#endif

#endif
