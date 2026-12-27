// melee_effect.c — Melee's visual effects as cosmetic events (see melee_effect.h).
//
// Read-only: every function reads sim state it is handed and emits; none writes the World or draws a
// random number, so the traces and the snapshots are unchanged by it.
#include "melee_effect.h"

#include <string.h>

#include "gen/melee_data.h"
#include "melee_game.h"

static u32 fb(f32 f)
{
    u32 u;
    memcpy(&u, &f, 4);
    return u;
}

static bool live(const World *w) { return sim_ofc(w)->events.emit != NULL; }

void melee_gfx_joints(World *w, const Entity *owner, u32 gfx, u32 kind, s32 joint, s32 joint2, Vec3 off, f32 f1, f32 f2,
                      u32 flags)
{
    if (!live(w)) return;
    u32 a[8] = { (gfx & 0xFFFFu) | (kind & 0xFFu) << 16 | (flags & 0xFFu) << 24,
                 (joint < 0 ? 0xFFFFu : (u32)joint & 0xFFFFu) | (joint2 < 0 ? 0xFFFF0000u : ((u32)joint2 & 0xFFFFu) << 16),
                 fb(off.x), fb(off.y), fb(off.z), fb(f1), fb(f2), 0 };
    sim_emit(w, owner, MELEE_EV_GFX, a, 8);
}

void melee_gfx_joint(World *w, const Entity *owner, u32 gfx, u32 kind, s32 joint, Vec3 off, f32 f1, f32 f2, u32 flags)
{
    melee_gfx_joints(w, owner, gfx, kind, joint, -1, off, f1, f2, flags);
}

void melee_gfx_at(World *w, const Entity *key, u32 gfx, Vec3 pos, f32 f1, f32 f2)
{
    melee_gfx_joint(w, key, gfx, MEK_WORLD, -1, pos, f1, f2, MEF_FREE);
}

void melee_gfx_shield(World *w, const Entity *e, u32 gfx, s32 joint)
{
    if (!live(w) || joint < 0) return;
    u32 a[8] = { (gfx & 0xFFFFu) | (u32)MEK_ATTACH << 16 | (u32)MEF_DESTROY_ON_CHANGE << 24, (u32)joint | 0xFFFF0000u,
                 0, 0, 0, 0, 0, (u32)e->fighter.port };
    sim_emit(w, e, MELEE_EV_GFX, a, 8);
}

void melee_gfx_ko(World *w, const Entity *e, u32 gfx, Vec3 pos, f32 angle, f32 scale, u32 colour)
{
    if (!live(w)) return;
    u32 a[8] = { (gfx & 0xFFFFu) | (u32)MEK_WORLD << 16, 0xFFFFFFFFu, fb(pos.x), fb(pos.y), fb(pos.z), fb(angle),
                 fb(scale), colour };
    sim_emit(w, e, MELEE_EV_GFX, a, 8);
}

void melee_gfx_hit_spark(World *w, const Entity *victim, u32 element, u32 severity, Vec3 pos, f32 damage, bool strong)
{
    if (!live(w)) return;
    // ref: ftcoll.c:ftColl_80078538: the victim's spark variant (ftCo_DatAttrs +0xA0) and the extra
    // spark's odds (ftCommonData x3F4) decide the rest in the presentation
    u32 variant = (u32)ATTR(w, victim, hit_spark_variant) & 0xFFu;
    u32 a[8] = { element, (severity & 0xFFu) | variant << 8 | (strong ? 1u << 16 : 0), fb(pos.x), fb(pos.y), fb(pos.z),
                 fb((f32)(u32)damage), fb((f32)victim->posture.facing), (u32)CD(w, x3F4) };
    sim_emit(w, victim, MELEE_EV_HIT_SPARK, a, 8);
}

void melee_gfx_motion(World *w, const Entity *e, u32 mflags, s32 msid)
{
    if (!live(w)) return;
    u32 a[2] = { mflags, (u32)msid };
    sim_emit(w, e, MELEE_EV_MOTION, a, 2);
}

void melee_gfx_kill(World *w, const Entity *e)
{
    if (!live(w)) return;
    sim_emit(w, e, MELEE_EV_GFX_KILL, NULL, 0);
}

void melee_gfx_colanim(World *w, const Entity *e, s32 id, s32 frames)
{
    if (!live(w)) return;
    u32 a[3] = { (u32)id, (u32)frames, 0 };
    sim_emit(w, e, MELEE_EV_COLANIM, a, 3);
}

void melee_gfx_colanim_late(World *w, const Entity *e, s32 id, s32 frames)
{
    if (!live(w)) return;
    u32 a[4] = { (u32)id, (u32)frames, 0, 1 };
    sim_emit(w, e, MELEE_EV_COLANIM, a, 4);
}

void melee_gfx_colanim_reset(World *w, const Entity *e, s32 id)
{
    if (!live(w)) return;
    u32 a[3] = { (u32)id, 0, 1 };
    sim_emit(w, e, MELEE_EV_COLANIM, a, 3);
}

void melee_gfx_quake(World *w, const Entity *e, s32 kind)
{
    if (!live(w)) return;
    u32 a[1] = { (u32)kind };
    sim_emit(w, e, MELEE_EV_QUAKE, a, 1);
}
