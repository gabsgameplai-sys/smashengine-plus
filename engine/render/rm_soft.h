// rm_soft.h — a small CPU rasterizer for the importer tools: a posed RmModel's parts into an RGBA
// image, orthographic, framed on what is drawn, so a tool can look at a model without a GPU or a
// window (contact sheets, checks in tests). Not the renderer: one texture per draw
// (the first stage's map, or tile 0 on the N64), the vertex colour, one directional light, alpha
// test at one half; no blending, fog, combiner or stage program. Presentation only.
#pragma once
#include "rmodel.h"

struct Mat43;
typedef struct RmSoftView {
    u32 w, h;          // output size
    u32 ss;            // supersampling factor per axis (1..4; 0 = 2)
    f32 yaw;           // the model turned about +y by this (radians) before projecting along -z
    u8 bg[4];          // background
    // the framing: the box drawn fits the image with this margin (fraction of the larger side); a
    // caller that wants several images on one scale passes fixed bounds instead (fixed = true)
    f32 margin;
    bool fixed;
    Vec3 lo, hi;       // fixed bounds (view space after the yaw), when fixed
} RmSoftView;

// Draw `parts` with palette `pal` (npal slots; a vertex's bone indexes it) into rgba (w*h*4).
// Returns the number of triangles drawn. *lo / *hi (may be NULL) get the view-space bounds used.
u32 rm_soft_draw(const RmModel *m, const u32 *parts, u32 nparts, const struct Mat43 *pal, u32 npal, const RmSoftView *v,
                 u8 *rgba, Vec3 *lo, Vec3 *hi);

// The material's own colour at a corner of draw `di` (x one of its vertices), unlit, by this rasterizer's rules: the texture at
// the corner's UVs times the vertex / material colour (GameCube/Wii), the combiner run with white shade (N64 lit draws). For an
// estimate of a surface's colour (the decal tee's finishes grade the picture toward the clothes under it).
void rm_soft_albedo(const RmModel *m, u32 di, const RmVertex *x, f32 out[4]);
