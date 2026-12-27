// backdrop_mask.h — the grid mask for the 3D backdrops (the SSB64 roster wall's fighters, the trophy galleries' trophies): a screen-space mask
// map built from the character select's hexagonal cells, each grown by a padding and given a soft edge. Where the mask is on (behind the
// cells), a backdrop's 3D objects are pulled toward the background: their contrast compressed (toward the background's luminance) and
// their colour tinted strongly toward the background's own, so they stay faintly visible behind the fighters' portraits without the
// noise.
//
// How it works: the select screen (cssview.c) hands over its cells each frame (bgmask_begin / bgmask_cell / bgmask_end, the cells as drawn:
// follows the flow, lenses and waves); a backdrop that wants the mask draws its objects over its background as always and then calls
// bgmask_apply, which lays two soft-edged overlays over what is drawn (a grey of the background's luminance, then the background's colour),
// both with the mask as their alpha, only where a model was drawn (mesh_set_image_over_depth: the overlays pass the depth test only where the
// objects wrote depth, so the background itself shows through unchanged). The backdrop must therefore leave the depth buffer holding just its
// objects' depth (clear it after drawing the background; images write none). The mask is a small texture (about 240 wide), rasterised on the CPU only while a backdrop asks for it.
//
// Off the select screen (the home screen, the stage select, a match's start) no grid is handed over: the mask holds its last layout while its
// strength fades to 0 over 0.3 s (and fades in the same way when the grid arrives), so it neither pops nor sits on the menu. Presentation
// only: render thread, nothing here is synced state. Tunables per backdrop: BgMaskStyle (the backdrop's table), $SM_BGMASK_* overrides for
// captures.
#pragma once
#include <stdbool.h>
#include "sm_types.h"
#include "tri2d.h"

typedef struct BgMaskStyle {
    f32 pad;          // the cells grown by this fraction of their radius (0.6)
    f32 soft;         // the edge's blur radius in cell radii (0.55)
    f32 contrast;     // 0..1: how much of the objects' contrast the mask removes (they go toward the background's luminance)
    f32 tint;         // 0..1: how far the mask pulls the objects' colour to the background's
    f32 top[3];       // the background's colour at the top and the bottom of the screen (0..1; between them linear)
    f32 bottom[3];
} BgMaskStyle;

// --- the select screen's side ---
// True when a backdrop used the mask lately (so building the layout is worth it). Then begin, the cells (polygons in the screen's pixels,
// y down: x0 y0 x1 y1 ...), end.
bool bgmask_wanted(void);
void bgmask_begin(f32 screen_w, f32 screen_h);
void bgmask_cell(const f32 *poly, s32 n);
void bgmask_end(void);

// --- the backdrop's side ---
// Lay the mask over what the current viewport has drawn (call after the objects, before nothing else of the backdrop's). Steps the fade
// by one frame. $SM_BGMASK_DEBUG=1 draws the mask alone (white on black).
void bgmask_apply(const BgMaskStyle *style);

// The 2D flavour, for a backdrop whose objects are flat pictures with no depth (the DMCA vortex's screenshots): begin (steps the fade and
// builds the overlays; false when there is nothing to draw), then after each picture its triangles again (clip-space Tri2dVert, as drawn) in
// bgmask_quads_cover, which lays the same two overlays over just those triangles (the mask sampled at the screen position, scaled by alpha:
// the picture's own fade), then end. $SM_BGMASK_DEBUG draws the mask alone at end (begin then returns false).
bool bgmask_quads_begin(const BgMaskStyle *style);
void bgmask_quads_cover(const Tri2dVert *v, u32 n, f32 alpha);
void bgmask_quads_end(void);

// Free the textures (shutdown).
void bgmask_shutdown(void);

