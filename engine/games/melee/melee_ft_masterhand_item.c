// melee_ft_masterhand_item.c — Master Hand's two articles: the finger beams (FingerBeam's four lasers) and the Finger Gun's bullets.
//
// ref: melee src/melee/it/kinds/itmasterhandlaser.c, itmasterhandbullet.c; the fighter's side is ftmasterhandfingerbeam.c
// (ftMh_MS_362_80152E28 spawns the four beams on four of the hand's joints, ftMh_MS_362_80152F80 ends them) and
// ftmasterhandfingergun.c (ftMh_MS_365_8015364C spawns a bullet at a knee joint).
//
// A beam is an item riding a finger joint (lb_8000C2F8 parents its root to the joint): its hitbox is the capsule from that joint to the
// end of the beam, a bone of the item 500 units out along the joint's -Y (HSD_JObjSetTranslate(bones[2], 0, -x0, 0)), cut where it
// meets the stage's floor (mpCheckMultiple; it_802F063C scales the translation by the cut's share). Not simulated: the dynamic bones'
// model (the beam's picture), the burning effect spawned at the end (efSync_Spawn 0x405: presentation).
#include "melee_ft_masterhand.h"

#include "melee_effect.h"
#include "melee_hit.h"
#include "melee_math.h"
#include "melee_sound.h"

#define LV(it, off) (*(s32 *)&melee_item(it)->vars[(off)])
#define LVF(it, off) (*(f32 *)&melee_item(it)->vars[(off)])
enum { L_DIE = 0, L_PART = 4, L_CNT = 8, L_CUT = 12, L_LIFE = 8 };   // itMasterHandLaser_ItemVars.x0 / x4 / x8 (+ our L_CUT: the beam's drawn length), the bullet's x0

static Entity *item_of(World *w, s32 h)
{
    Entity *it = h ? world_entity(w, h - 1) : NULL;
    return it && it->kind == SM_KIND_ARTICLE ? it : NULL;
}

// --- the beam ----------------------------------------------------------------------------------------------------------

static bool laser_anim(World *w, Entity *it)   // itMasterhandlaser_UnkMotion0_Anim: ended by the hand (it_802F046C sets x0)
{
    Entity *o = melee_item_owner(w, it);
    return LV(it, L_DIE) || !o;
}
static void laser_phys(World *w, Entity *it) { (void)w, (void)it; }
static bool laser_coll(World *w, Entity *it) { (void)w, (void)it; return false; }

// ref: it_802F05A8 (the accessory) with it_802F063C: the beam's root on the finger, its end a length out along the joint's -Y,
// cut at the floor; the hitbox is the capsule between them (it_80275820). Where the floor cuts it, every x4 frames the burn
// (efSync_Spawn 0x405) shows at the end.
static void laser_accessory(World *w, Entity *it)
{
    Entity *o = melee_item_owner(w, it);
    if (!o) return;
    s32 j = LV(it, L_PART);   // a joint index: the decomp indexes Fighter.parts (one per joint) with the FtPart enumerators, no part table
    Vec3 a = melee_joint_point(w, o, j, v3(0.0F, 0.0F, 0.0F));
    const u8 *attr = melee_item_special(w, it);
    f32 len = attr ? be_f32(attr) : 500.0F;
    Vec3 b = melee_joint_point(w, o, j, v3(0.0F, -len, 0.0F));
    Vec2 q;
    f32 cut = len;   // the bone's translation (0, -cut, 0): the whole beam, or sqrt(|a b|^2) * |a q| / |a b| where the floor stops it
    if (melee_item_map_segment(w, (Vec2){ a.x, a.y }, (Vec2){ b.x, b.y }, &q, NULL)) {
        f32 full = sm_sqrtf((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y));
        f32 part = sm_sqrtf((a.x - q.x) * (a.x - q.x) + (a.y - q.y) * (a.y - q.y));
        if (full > 0.0F) cut = len * (part / full);
        b = v3(q.x, q.y, b.z);
        if (--LV(it, L_CNT) < 0) {
            melee_gfx_at(w, it, 0x405, b, 0.0F, 0.0F);
            LV(it, L_CNT) = attr ? (s32)be_f32(attr + 4) : 0;
        }
    }
    LVF(it, L_CUT) = cut;
    it->posture.pos = a;
    MeleeItem *m = melee_item(it);
    m->cap_on = 1;
    m->cap_a = a;
    m->cap_b = b;
}

// presentation: the model's root takes the finger's place and orientation (lb_8000C2F8: constraints on its position and rotation)
// and its end bone the cut length down the finger's -Y (HSD_JObjSetTranslate(bones[2]))
static bool laser_draw_root(const World *w, const Entity *it, f32 m[3][4])
{
    Entity *o = melee_item_owner((World *)w, it);
    if (!o) return false;
    MeleeMtx jm;
    melee_joint_mtx(w, o, LV((Entity *)it, L_PART), &jm);
    memcpy(m, jm.m, sizeof jm.m);
    return true;
}
static bool laser_draw_grand_t(const World *w, const Entity *it, Vec3 *t, bool *neg_rest)
{
    (void)w;
    *neg_rest = false;
    *t = v3(0.0F, -LVF((Entity *)it, L_CUT), 0.0F);
    return true;
}

static bool destroy_now(World *w, Entity *it) { (void)w, (void)it; return false; }   // a beam hurts every frame and goes on
static bool clank_ignored(World *w, Entity *it) { (void)w, (void)it; return false; }

static const MeleeItemState kLaserStates[] = { { laser_anim, laser_phys, laser_coll } };
// ItemLogicTable of the beam: itMasterHandLaser_Logic84_EvtUnk only (it_8026B894); its hits don't end it
const MeleeItemDef kMeleeMhLaser = {
    .kind = IT_MH_LASER, .name = "masterhand_laser", .states = kLaserStates, .nstates = 1,
    .dmg_dealt = destroy_now, .clanked = clank_ignored, .accessory = laser_accessory,
    .art_flags = SM_ARTF_PROJECTILE, .load_states = 1, .anim_frames = 1, .draw_anim = true,
    .draw_root = laser_draw_root, .draw_grand_t = laser_draw_grand_t,
};

// ref: ftMh_MS_362_80152E28 — the finger joints the four beams sit on (fp->parts[FtPart_RLegJA].joint: the enumerator is the joint's index)
static const s32 kBeamParts[4] = { 11, 16, 21, 26 };   // FtPart_RLegJA, BustN, LHandN, L3rdNa

void melee_mh_beams_spawn(World *w, Entity *e)
{
    for (s32 k = 0; k < 4; k++) {
        s32 j = kBeamParts[k];
        MeleeItemSpawn s = { IT_MH_LASER, e, melee_joint_point(w, e, j, v3(0.0F, 0.0F, 0.0F)), (f32)e->posture.facing, -1, false };
        Entity *it = melee_item_spawn(w, &s);
        V(e, V_LASER_OFF + 4 * k) = 0;
        if (!it) continue;
        melee_item_set_state(w, it, 0);
        LV(it, L_DIE) = 0;
        LV(it, L_PART) = kBeamParts[k];
        LV(it, L_CNT) = (s32)be_f32(melee_item_special(w, it) + 4);   // it_802F0484: x8 = attrs->x4
        V(e, V_LASER_OFF + 4 * k) = entity_handle(w, it) + 1;
    }
    melee_sfx_play_track(w, e, 320004, 127, 64, MSFX_TR_42);
    melee_sfx_play_track(w, e, 320005, 127, 64, MSFX_TR_4E);
    melee_sfx_play_track(w, e, 320006, 127, 64, MSFX_TR_5A);
    CMD_VAR(e, 0) = 0;
}

void melee_mh_beams_end(World *w, Entity *e)
{
    for (s32 k = 0; k < 4; k++) {
        Entity *it = item_of(w, V(e, V_LASER_OFF + 4 * k));
        if (it) LV(it, L_DIE) = 1;   // it_802F046C
        V(e, V_LASER_OFF + 4 * k) = 0;
    }
    melee_sfx_stop(w, e, (1u << melee_sfx_track_bit(MSFX_TR_42)) | (1u << melee_sfx_track_bit(MSFX_TR_4E)) | (1u << melee_sfx_track_bit(MSFX_TR_5A)), 0);
}

// --- the bullet --------------------------------------------------------------------------------------------------------

static bool bullet_anim(World *w, Entity *it)   // itMasterhandbullet_UnkMotion1_Anim: the trail's effect every frame, a life of x0 frames
{
    melee_gfx_at(w, it, 0x405, it->posture.pos, 0.0F, 0.0F);
    LVF(it, L_LIFE) -= 1.0F;
    return LVF(it, L_LIFE) < 0.0F;
}
static void bullet_phys(World *w, Entity *it) { (void)w, (void)it; }
static bool bullet_coll(World *w, Entity *it) { (void)w, (void)it; return false; }   // it_8026E15C with an empty callback
static bool yes(World *w, Entity *it) { (void)w, (void)it; return true; }
static bool bullet_reflected(World *w, Entity *it)   // it_8027AE34: turned round
{
    (void)w;
    MeleeItem *m = melee_item(it);
    if (m->facing != m->reflect_dir) {
        m->facing = m->reflect_dir;
        it->posture.facing = m->facing < 0.0F ? -1 : 1;
        it->kin.ch[KIN_SELF].x = -it->kin.ch[KIN_SELF].x;
    }
    return false;
}

static const MeleeItemState kBulletStates[] = { { bullet_anim, bullet_phys, bullet_coll }, { bullet_anim, bullet_phys, bullet_coll } };
const MeleeItemDef kMeleeMhBullet = {
    .kind = IT_MH_BULLET, .name = "masterhand_bullet", .states = kBulletStates, .nstates = 2,
    .dmg_dealt = yes, .reflected = bullet_reflected, .clanked = yes, .absorbed = yes, .shield_bounced = yes, .hit_shield = yes,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_STAGE_END, .load_states = 2, .anim_frames = 1, .draw_anim = true,
};

void melee_mh_bullet(World *w, Entity *e, s32 part, Vec2 off, bool weak)
{
    s32 j = part;
    Vec3 p = melee_joint_point(w, e, j, v3(0.0F, 0.0F, 0.0F));
    (void)off;   // ref: ftMh_MS_365_8015364C passes the offset point as prev_pos and the joint's own as the item's pos: it starts at the joint
    p.z = 0.0F;
    MeleeItemSpawn s = { IT_MH_BULLET, e, p, (f32)e->posture.facing, -1, false };
    Entity *it = melee_item_spawn(w, &s);
    if (!it) return;
    melee_item_set_state(w, it, weak ? 1 : 0);
    // ref: itmasterhandbullet.c:it_802F0BE8 / it_802F0D2C: it_80274C60 (no hitlag from its hits), and the model turned a quarter round
    // about Y towards the facing (HSD_JObjSetRotation(jobj, {0, pi/2 * facing_dir, 0}))
    MeleeItem *mi = melee_item(it);
    mi->flags |= MIT_HITLAG_OFF;
    mi->rot = v3(0.0F, (f32)(MELEE_PI_2 * (f64)e->posture.facing), 0.0F);
    const u8 *attr = melee_item_special(w, it);
    LVF(it, L_LIFE) = attr ? be_f32(attr) : 80.0F;
    const u8 *ea = melee_special_attr(w, e);
    f32 vx = be_f32(ea + 0xD4), vy = be_f32(ea + 0xD8);   // x D4 / D8: the bullet's velocity (x along the facing)
    it->kin.ch[KIN_SELF] = v3(vx * (f32)e->posture.facing, vy, 0.0F);
}
