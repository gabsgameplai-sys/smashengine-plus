// melee_quake.c — Melee's camera quake, presentation side (see melee_quake.h).
#include "melee_quake.h"

#include <math.h>
#include <string.h>

#include "melee_anim.h"

#define HSD_A_J_TRAX 5
#define HSD_A_J_TRAY 6

static bool in_arena(const DataArena *a, DataAddr v, u32 n)
{
    return a && a->mem && v >= a->base && v - a->base <= a->used && a->used - (v - a->base) >= n;
}
static u32 R32(const DataArena *a, DataAddr v) { return in_arena(a, v, 4) ? be_u32(data_ptr(a, v)) : 0; }

bool melee_quake_track(const DataArena *a, DataAddr set, s32 kind, MeleeQuakeTrack *out)
{
    memset(out, 0, sizeof *out);
    if (kind < MELEE_QUAKE_LOOP || kind > MELEE_QUAKE_LARGE || !set) return false;
    // ref: grLib_801C9CEC: quake_model_set->anims[kind - 1] (DynamicModelDesc: joint, anims, matanims, shapeanims)
    DataAddr anims = R32(a, set + 4);
    DataAddr aj = anims ? R32(a, anims + 4u * (u32)(kind - 1)) : 0;
    // HSD_AnimJoint: child, next, aobj; HSD_AObjDesc: flags, end_frame (f32), fobj, jobj. The root joint's own tracks.
    DataAddr aobj = aj ? R32(a, aj + 8) : 0;
    if (!aobj || !in_arena(a, aobj, 0x10)) return false;
    f32 end = be_f32(data_ptr(a, aobj + 4));
    if (!(end > 0.0F)) return false;
    u32 n = (u32)end + 1;
    if (n > MELEE_QUAKE_MAX_FRAMES) n = MELEE_QUAKE_MAX_FRAMES;
    bool any = false;
    int guard = 0;
    for (DataAddr fo = R32(a, aobj + 8); fo && guard < 16; fo = R32(a, fo), guard++) {
        if (!in_arena(a, fo, 0x14)) break;
        u8 type = data_ptr(a, fo)[0xC];
        f32 *dst = type == HSD_A_J_TRAX ? out->x : type == HSD_A_J_TRAY ? out->y : NULL;
        if (!dst) continue;
        for (u32 f = 0; f < n; f++) {
            f32 v = 0.0F;
            if (melee_fobj_eval(a, fo, (f32)f, &v)) dst[f] = v;
        }
        any = true;
    }
    if (any) out->n = (u16)n;
    return any;
}

// ref: cm/camera.c:Camera_ApplyQuake. The offset is in tenths of a 640x480 viewport pixel's worth (input * 10), turned
// into world units at the camera's depth by the viewport and fov, and eased down with distance (cm_803BCCA0.x54..x60:
// 1.0 at the nearest zoom to 0.6 at the farthest).
void melee_quake_translation(f32 off_x, f32 off_y, f32 scale, f32 z_pos, f32 fov_deg, f32 zoom_min, f32 zoom_max, f32 out[2])
{
    const f32 kAspect = 1.2173333F, kNear = 1.0F, kFar = 0.6F, kRad = 0.017453292F;
    f32 ix = off_x * scale * 10.0F, iy = off_y * scale * 10.0F;
    f32 half_h = z_pos * tanf(0.5F * (kRad * fov_deg));
    f32 sx = kAspect * (half_h / (0.5F * 640.0F));
    f32 sy = half_h / (0.5F * 480.0F);
    f32 span = zoom_max - zoom_min;
    f32 ratio = span < 0.001F ? 0.5F : (z_pos - zoom_min) / span;
    f32 f = ratio * (kFar - kNear) + kNear;
    out[0] = f * (ix * sx);
    out[1] = f * (iy * sy);
}
