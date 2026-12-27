// ssb64_effect.c — SSB64's visual effects as cosmetic events (see ssb64_effect.h).
//
// Every function only emits (sim_emit): no gameplay state is written, no random number is drawn, and
// with no event sink attached each returns before building its arguments.
#include "ssb64_effect.h"

#include <string.h>

#include "ssb64_game.h"
#include "ssb64_states.h"

static u32 fb(f32 f)
{
    u32 u;
    memcpy(&u, &f, 4);
    return u;
}

void ssb64_fx_at2(World *w, const Entity *key, u32 efx, u32 flags, Vec3 pos, s32 lr, f32 f1, s32 i1, f32 f2)
{
    if (!ssb64_fx_live(w) || !key) return;
    u32 a[8] = { efx | flags << 16, fb(pos.x), fb(pos.y), fb(pos.z), (u32)lr, fb(f1), (u32)i1, fb(f2) };
    sim_emit(w, key, SSB64_EV_EFX, a, 8);
}

void ssb64_fx_at(World *w, const Entity *key, u32 efx, Vec3 pos, s32 lr, f32 f1, s32 i1)
{
    ssb64_fx_at2(w, key, efx, 0, pos, lr, f1, i1, 0.0F);
}

void ssb64_fx_script(World *w, const Entity *e, const u32 words[4], bool scale_pos)
{
    if (!ssb64_fx_live(w) || !e) return;
    u32 a[6] = { words[0], words[1], words[2], words[3], (u32)e->posture.facing, scale_pos ? 1u : 0u };
    sim_emit(w, e, SSB64_EV_FT_EFFECT, a, 6);
}

// The four words of FTMotionEventMakeEffect1..4 (ref: src/ft/fttypes.h): op 38, the joint (s7), the
// effect id (u9), flag 0; the offsets (s16 x, y, z) and no scatter.
void ssb64_fx_param(World *w, const Entity *e, u32 effect_id, s32 joint, Vec3 off)
{
    if (!ssb64_fx_live(w) || !e) return;
    u32 words[4];
    words[0] = (38u << 26) | (((u32)joint & 0x7Fu) << 19) | ((effect_id & 0x1FFu) << 10);
    words[1] = ((u32)(u16)(s16)off.x << 16) | (u16)(s16)off.y;
    words[2] = (u32)(u16)(s16)off.z << 16;
    words[3] = 0;
    ssb64_fx_script(w, e, words, false);
}

void ssb64_fx_param_scatter(World *w, const Entity *e, u32 effect_id, s32 joint, Vec3 off, Vec3 scatter)
{
    if (!ssb64_fx_live(w) || !e) return;
    u32 words[4];
    words[0] = (38u << 26) | (((u32)joint & 0x7Fu) << 19) | ((effect_id & 0x1FFu) << 10);
    words[1] = ((u32)(u16)(s16)off.x << 16) | (u16)(s16)off.y;
    words[2] = ((u32)(u16)(s16)off.z << 16) | (u16)(s16)scatter.x;
    words[3] = ((u32)(u16)(s16)scatter.y << 16) | (u16)(s16)scatter.z;
    ssb64_fx_script(w, e, words, false);
}

void ssb64_fx_attach(World *w, const Entity *e, u32 efx, Vec3 off, s32 i1, f32 f1)
{
    if (!ssb64_fx_live(w) || !e) return;
    u32 a[6] = { efx, fb(off.x), fb(off.y), fb(off.z), (u32)i1, fb(f1) };
    sim_emit(w, e, SSB64_EV_ATTACH, a, 6);
}

void ssb64_fx_stop(World *w, const Entity *e, u32 efx)
{
    if (!ssb64_fx_live(w) || !e) return;
    u32 a[1] = { efx };
    sim_emit(w, e, SSB64_EV_STOP, a, 1);
}

void ssb64_fx_state(World *w, const Entity *e, u32 efx, u32 value)
{
    if (!ssb64_fx_live(w) || !e) return;
    u32 a[2] = { efx, value };
    sim_emit(w, e, SSB64_EV_EFX_STATE, a, 2);
}

void ssb64_fx_flag(World *w, const Entity *e, u32 flag, u32 value, s32 status)
{
    if (!ssb64_fx_live(w) || !e) return;
    u32 a[3] = { flag, value, (u32)status };
    sim_emit(w, e, SSB64_EV_FLAG, a, 3);
}

void ssb64_fx_status(World *w, const Entity *e, s32 status, u32 preserve)
{
    if (!ssb64_fx_live(w) || !e) return;
    u32 a[2] = { (u32)status, preserve };
    sim_emit(w, e, SSB64_EV_STATUS, a, 2);
}

void ssb64_fx_afterimage(World *w, const Entity *e, u32 is_itemswing, s32 drawstatus)
{
    if (!ssb64_fx_live(w) || !e) return;
    u32 a[2] = { is_itemswing, (u32)drawstatus };
    sim_emit(w, e, SSB64_EV_AFTERIMAGE, a, 2);
}

void ssb64_fx_colanim(World *w, const Entity *e, u32 colanim, u32 length)
{
    if (!ssb64_fx_live(w) || !e) return;
    u32 a[2] = { colanim, length };
    sim_emit(w, e, SSB64_EV_COLANIM, a, 2);
}

Vec3 ssb64_fx_joint(const Entity *e, s32 joint, Vec3 off)
{
    const SSB64Ext *x = (const SSB64Ext *)e->game_ext;
    if (joint < 0 || joint >= SSB64_JOINTS) joint = 0;
    return mat43_apply(&x->world[joint], off);
}

Vec3 ssb64_fx_hitbox_pos(const Hitbox *hb)
{
    if (hb->state != SM_HB_SWEPT) return hb->pos;   // nGMAttackStateTransfer: the point itself
    return v3((hb->pos.x + hb->pos_prev.x) * 0.5F, (hb->pos.y + hb->pos_prev.y) * 0.5F, (hb->pos.z + hb->pos_prev.z) * 0.5F);
}

Vec3 ssb64_fx_mid(Vec3 a, Vec3 b) { return v3((a.x + b.x) * 0.5F, (a.y + b.y) * 0.5F, (a.z + b.z) * 0.5F); }

Vec3 ssb64_fx_shield_pos(const Entity *e)
{
    Vec3 p = ssb64_fx_joint(e, SSB64_JOINT_YROTN, v3(0.0F, 0.0F, 0.0F));
    p.z = e->posture.pos.z;
    return p;
}

// ref: src/ft/ftparam.c dFTParamSkeletonColAnimIDs (the 12 fighters; ftParamCheckSetSkeletonColAnimID adds the level)
static const u8 kSkeletonColAnim[12] = { 0x14, 0x14, 0x14, 0x1C, 0x14, 0x14, 0x14, 0x14, 0x18, 0x14, 0x18, 0x14 };

void ssb64_fx_damage_colanim(World *w, const Entity *e, s32 element, s32 level)
{
    if (!ssb64_fx_live(w)) return;
    if (level < 0) level = 0;
    if (level > 3) level = 3;
    u32 id;
    switch (element) {
    case SSB64_ELEMENT_FIRE: id = SSB64_COLANIM_FIRE + (u32)level; break;
    case SSB64_ELEMENT_ELECTRIC: {
        s32 row = ssb64_char(w, e)->row;
        id = (row >= 0 && row < 12 ? kSkeletonColAnim[row] : 0x10u) + (u32)level;
        break;
    }
    case SSB64_ELEMENT_FREEZING: id = SSB64_COLANIM_ICE + (u32)level; break;
    default: id = SSB64_COLANIM_DAMAGE_COMMON; break;
    }
    ssb64_fx_colanim(w, e, id, 0);
}
