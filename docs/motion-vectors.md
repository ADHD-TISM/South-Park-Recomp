# Motion vectors for FSR 2/3, DLSS and XeSS

Finding only. Nothing here is built. Building it is the user's decision.

## Answer

RT64's raster path, the one this port uses, does not make per-pixel motion vectors. FSR 2/3, DLSS and XeSS all need them.
Adding them is a large change inside RT64, not a setting.

## What RT64 has

- **Per-vertex velocity.** Each draw keeps a model-space velocity per vertex (`velShorts`, `rt64_workload.h`).
  `GameFrame` fills it by matching a draw's vertices with the previous frame's (`rt64_game_frame.cpp`, near line 684).
  The vertex processor (`rt64_vertex_processor.cpp`) turns it into a world-space velocity with the current and previous world matrices.
  All of this feeds frame interpolation (`framerate = display`), not the picture.
- **Velocity and an upscaler hook in the ray-tracing path only.** `FbRendererRT.hlsli` writes `gHitVelocityDistance`,
  and that path already fills a per-pixel flow texture, jitters the projection and passes both to an `Upscaler`
  interface (`rt64_upscaler.h`; `rt64_framebuffer_renderer.cpp`, near lines 692 and 1130).
  That path is built only with `RT_ENABLED`, which this port does not set. The interface is the place to plug
  an upscaler into; the raster path still needs its own flow texture (step 1 below).
- **The raster pass writes colour only.** `RasterPS.hlsl` has `SV_TARGET0` (colour) and `SV_TARGET1` (dual-source alpha for N64 blending).
  It has no motion-vector target.
- **Depth.** Each framebuffer has a depth buffer, but the HUD and 2D layers draw into the same colour and depth targets as the 3D view.

## What an upscaler needs that is missing

1. A motion-vector render target, written by `RasterPS` from the interpolated per-vertex velocity.
2. A sub-pixel jitter on the projection each frame, undone for 2D draws.
3. A mask or a split so the HUD, text and 2D layers do not go through the upscaler (they would ghost).
4. Handling for N64 framebuffer copies and effects (RT64 reinterprets and copies framebuffers), so history is not reused across a copy.
5. The upscaler pass itself, between RT64's framebuffer and its present shader, at window size.

## Licence notes

- FSR 2/3 (AMD FidelityFX SDK): MIT. Compatible with this GPL-3.0 port.
- DLSS (NVIDIA SDK): proprietary licence. Linking it into a GPL-3.0 program needs a legal check first.
- XeSS (Intel SDK): proprietary licence. Same check as DLSS.

## Smallest useful first step, if the user wants one

FSR 2 (MIT) on D3D12 and Vulkan, with motion vectors from step 1 and jitter from step 2.
TAA (section 6) and frame generation (section 27) would reuse the same inputs.
