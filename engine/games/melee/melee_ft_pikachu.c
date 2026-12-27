// melee_ft_pikachu.c — Pikachu's and Pichu's specials (ref: melee src/melee/ft/kinds/ftPikachu; Pichu runs
// the same code with its own attributes and articles, ftPichu/ftpichu.c), and their articles:
//   - Thunder Jolt (neutral B, ftpikachuspecialn.c): a ball (It_Kind_Pikachu_TJolt_Ground,
//     itpikachutjoltground.c) falls at its angle until it crosses a surface, then rides the hopping arc of
//     a second item (It_Kind_Pikachu_TJolt_Air, itpikachutjoltair.c): that item's model animates a pivot
//     (bone 4) whose arm (bone 6) swings round and dips through the surface it stands on; wherever bone 6
//     crosses a surface the arc is anchored again there, turned to that surface's normal. Bone 6 is read
//     from the article's own joints and animation (crawl_bone below), the only item here with an
//     animation that moves its hitboxes.
//   - Skull Bash (side B, ftpikachuspecials.c): a charge (a smash input starts it at x20), the launch.
//   - Quick Attack (up B, ftpikachuspecialhi.c): two stick-aimed zips, along the floor or through the air.
//   - Thunder (down B, ftpikachuspeciallw.c): a chain of bolt segments (It_Kind_Pikachu_Thunder,
//     itpikachuthunder.c) from above; the bottom one touching Pikachu turns him into the burst.
// Pichu's self-damage is its scripts' (the self-damage command, melee_hit.c), not code.
// Effects, sounds, rumble, the camera quake and the zips' afterimage jitter (HSD_Randf, presentation) are
// not simulated.
#include "melee_anim.h"
#include "melee_effect.h"
#include "melee_env.h"
#include "melee_item.h"
#include "melee_kirby.h"
#include "melee_math.h"
#include "melee_specials.h"

#include <string.h>

#define X(e) melee_ext(e)
#define H(e) (&melee_ext(e)->h)
#define IN(e) (&melee_ext(e)->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define FACING(e) ((f32)(e)->posture.facing)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)
#define PAD_B (1u << 9)
#define DA(w, e, f) ftPikachuAttributes_##f(melee_special_attr(w, e))

#define PI32 3.1415927F
#define TAU32 6.2831855F
#define HALF_PI32 1.5707964F
#define DEG2RAD 0.017453292F

// ftPk_MS_* (ref: ftPikachu/forward.h)
enum {
    MS_N = 341, MS_AIRN, MS_SSTART, MS_SHOLD, MS_S1, MS_SEND, MS_S0, MS_AIRSSTART, MS_AIRSHOLD, MS_AIRS1,
    MS_AIRSEND, MS_AIRS0, MS_HISTART0, MS_HISTART1, MS_HIEND, MS_AIRHISTART0, MS_AIRHISTART1, MS_AIRHIEND,
    MS_LWSTART, MS_LWLOOP0, MS_LWLOOP1, MS_LWEND, MS_AIRLWSTART, MS_AIRLWLOOP0, MS_AIRLWLOOP1, MS_AIRLWEND,
    MS_END_, MS_SELFCOUNT = MS_END_ - MS_COUNT,
};
// ftPk_SM_* (ref: ftPikachu/forward.h)
enum {
    SM_N = 295, SM_AIRN, SM_SSTART, SM_SHOLD, SM_S0, SM_S1, SM_SEND, SM_AIRSSTART, SM_AIRSHOLD, SM_AIRS,
    SM_AIRSEND, SM_HISTART0, SM_HISTART1, SM_HIEND, SM_AIRHISTART0, SM_AIRHISTART1, SM_AIRHIEND, SM_LWSTART,
    SM_LWLOOP0, SM_LWLOOP1, SM_LWEND, SM_AIRLWSTART, SM_AIRLWLOOP0, SM_AIRLWLOOP1, SM_AIRLWEND,
};
enum { MOVE_N = 18, MOVE_S = 19, MOVE_HI = 20, MOVE_LW = 21 };   // FtMoveId

// mv.pk (ref: ftPikachu/types.h ftPikachu_MotionVars): unk2/unk3.x0 the Skull Bash charge; specialhi;
// speciallw.x0 the bolt (an item handle + 1 here, 0 none) and x4 (specialhi.x4 in the decomp's writes)
enum {
    MV_CHARGE = 0x0,
    MV_HI_GRAV = 0x0, MV_HI_FRAMES = 0x4, MV_HI_SECOND = 0x8, MV_HI_STICK = 0x10, MV_HI_AIRTIME = 0x18,
    MV_HI_VEL = 0x1C, MV_HI_GRVEL = 0x24,
    MV_LW_BOLT = 0x0, MV_LW_STATE = 0x4,
};

// The fighter's own callbacks (melee_hit.h MCB_SPECIAL..)
enum {
    CB_S_INIT = MCB_SPECIAL + 0,      // x21EC: ftPk_SpecialN_80124DC8
    CB_S_HIT = MCB_SPECIAL + 1,       // deal_dmg_cb: ftPk_SpecialS_ZeroVelocity
    CB_LW_DAMAGED = MCB_SPECIAL + 2,  // take_dmg_cb: ftPk_SpecialLw_SetState_Unk1
    CB_LW_SPAWN = MCB_SPECIAL + 3,    // accessory4_cb: ftPk_SpecialLw_SpawnEffect
    CB_S_FX0 = MCB_SPECIAL + 4,       // accessory4_cb: ftPk_SpecialN_SpawnEffect0 (Skull Bash's charge glow)
    CB_S_FX1 = MCB_SPECIAL + 5,       // accessory4_cb: ftPk_SpecialN_SpawnEffect1 (its flight)
};

// Motion flags (ref: ftPikachu/forward.h, ftpikachuspecials.c transition_flags*)
#define MF_KEEP_SFX (1u << 9)
#define MF_SKIP_RUMBLE (1u << 11)
#define MF_N_COLL (MF_GROUND_AIR_COLL | MF_KEEP_GFX)
#define MF_HISTART_COLL (MF_GROUND_AIR_COLL | MF_KEEP_HIT_STATUS)
#define MF_HIMOVE_COLL (MF_GROUND_AIR_COLL | MF_KEEP_GFX | MF_SKIP_HIT)
#define MF_LW_COLL (MF_GROUND_AIR_COLL | MF_KEEP_GFX | MF_KEEP_HIT_STATUS)
#define MF_LWHIT_COLL (MF_LW_COLL | MF_SKIP_HIT)
#define MF_LWHITRUMBLE_COLL (MF_LWHIT_COLL | MF_SKIP_RUMBLE)
#define MF_S_FLAGS0 (MF_KEEP_HIT_STATUS | MF_SKIP_MAT_ANIM | MF_KEEP_SFX | (1u << 12) | MF_UPDATE_CMD | (1u << 18) | \
                     (1u << 19) | (1u << 22) | (1u << 26) | (1u << 27))
#define MF_S_FLAGS1 (MF_S_FLAGS0 | MF_KEEP_GFX)
#define MF_S_FLAGS2 ((MF_S_FLAGS0 & ~MF_KEEP_SFX) | MF_KEEP_GFX)
#define MF_S_FLAGS3 (MF_KEEP_GFX | MF_SKIP_HIT)

// ItemKind (ref: melee src/melee/it/forward.h)
enum { IT_PIKACHU_THUNDER = 81, IT_PICHU_THUNDER = 82, IT_PIKACHU_TJOLT_GROUND = 89, IT_PIKACHU_TJOLT_AIR = 90,
       IT_PICHU_TJOLT_GROUND = 91, IT_PICHU_TJOLT_AIR = 92 };

// --- small helpers ----------------------------------------------------------------------------------

static void change(World *w, Entity *e, s32 msid, u32 flags, f32 start, f32 rate)
{
    melee_change_motion(w, e, msid, flags, start, rate, 0.0F);
}

// ref: ft_081B.c:ft_80082708 (ground, may run off): false when the fighter left the floor
static bool ground_run_off(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5); }
// ref: ft_081B.c:ft_80081D0C (air, platforms landable, no ledge): true when it landed
static bool air_landed(World *w, Entity *e) { return melee_env_air(w, e, 0, true); }
// ref: ft_CheckGroundAndLedge(gobj, facing)
static bool air_landed_ledge(World *w, Entity *e)
{
    return melee_env_air(w, e, X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE, true);
}
static bool held_b(const Entity *e) { return (melee_cext(e)->in.held[0] & PAD_B) != 0; }
static bool walled(const Entity *e) { return (melee_cext(e)->env_flags & (MELEE_COLLIDE_LWALL_MASK | MELEE_COLLIDE_RWALL_MASK)) != 0; }

// ref: ftcommon.c:ftCommon_ClampSelfVelX
static void clamp_self_x(Entity *e, f32 max)
{
    if (SELF(e).x < -max) SELF(e).x = -max;
    else if (SELF(e).x > max) SELF(e).x = max;
}

// ref: lbvector.c:lbVector_AngleXY
static f32 angle_xy(Vec2 a, Vec2 b)
{
    f32 d = sm_sqrtf(a.x * a.x + a.y * a.y) * sm_sqrtf(b.x * b.x + b.y * b.y);
    if (d == 0.0F) return 0.0F;
    d = (a.x * b.x + a.y * b.y) / d;
    if (d > 1.0F) d = 1.0F;
    if (d < -1.0F) d = -1.0F;
    return melee_acosf(d);
}

// Pikachu's own ECB box for the zips (ftPikachuAttributes.height_attributes, an ftCollisionBox)
static Diamond height_box(const World *w, const Entity *e)
{
    const u8 *a = melee_special_attr(w, e);
    Diamond d = { ftPikachuAttributes_height_attributes_top(a), ftPikachuAttributes_height_attributes_bottom(a),
                  ftPikachuAttributes_height_attributes_left_y(a), ftPikachuAttributes_height_attributes_left_x(a),
                  ftPikachuAttributes_height_attributes_right_x(a) };
    return d;
}

static s32 xrotn(const World *w, const Entity *e) { return melee_part_joint(w, e, FTPART_XROTN); }

// ftPartSetRotX on XRotN, then HSD_JObjSetScale (the zips' streak pose)
static void set_xrotn(World *w, Entity *e, f32 rot, f32 sx, f32 sy, f32 sz)
{
    s32 j = xrotn(w, e);
    if (j < 0) return;
    e->pose.bone[j].r[0] = rot;
    e->pose.bone[j].flags &= ~(u32)SM_BONE_QUAT;
    e->pose.bone[j].s = v3(sx, sy, sz);
}

// =====================================================================================================
// Thunder Jolt (neutral B)
// =====================================================================================================

// The ball (itPikachutJoltGround_ItemVars) and the arc (itPikachutJoltAir_ItemVars) in MeleeItem.vars
typedef struct JoltBall {
    f32 angle;              // xDD4: its fall's direction
    EntityHandle arc;       // xDDC: the arc it rides (-1 none)
    s32 since;              // xDE4: frames since it was last anchored
    Vec3 prev;              // xDE8: its position before this frame's move
    Vec3 normal;            // xDF4: the surface it crossed last
    Vec3 normal_prev;       // xE00
} JoltBall;
typedef struct JoltArc {
    EntityHandle ball;      // xDD8 (-1 none)
    s32 frames;             // xDF4: frames since anchored
    Vec3 normal;            // xDE8: the surface it stands on
    Vec3 bone6;             // bone 6's world position as of its last animation step (what lb_8000B1CC reads)
    Vec3 hb_off[2];         // the script's hitbox offsets in bone 6's space
} JoltArc;
_Static_assert(sizeof(JoltBall) <= sizeof(((MeleeItem *)0)->vars), "JoltBall too big");
_Static_assert(sizeof(JoltArc) <= sizeof(((MeleeItem *)0)->vars), "JoltArc too big");
static JoltBall *BALL(Entity *it) { return (JoltBall *)melee_item(it)->vars; }
static JoltArc *ARC(Entity *it) { return (JoltArc *)melee_item(it)->vars; }

enum { ARC_BONE = 6, ARC_LIFE = 24 };   // it_802B3F20's bones[6]; itPikachutjoltair_UnkMotion0_Anim's 24

static Entity *item_of(World *w, EntityHandle h)
{
    Entity *it = h >= 0 ? world_entity(w, h) : NULL;
    return it && melee_is_item(it) ? it : NULL;
}

static f32 norm_angle(f32 a)
{
    while (a < 0.0F) a += TAU32;
    while (a > TAU32) a -= TAU32;
    return a;
}

// --- the arc's animated bone (ref: item.c:Item_80268E5C / Item_802694CC: HSD_JObjAnimAll on the article's
// model with the state's AnimJoint; lb_8000B1CC on bones[6]) -----------------------------------------------

typedef struct { f32 m[3][4]; } Mtx34;
typedef struct JointNode { DataAddr j, an; s32 parent; } JointNode;   // a JObjDesc, its AnimJointDesc

static void mtx_mul(Mtx34 *o, const MeleeMtx *a, const Mtx34 *b)
{
    Mtx34 r;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 4; j++) {
            f32 v = (a->m[i][0] * b->m[0][j]) + (a->m[i][1] * b->m[1][j]) + (a->m[i][2] * b->m[2][j]);
            if (j == 3) v += a->m[i][3];
            r.m[i][j] = v;
        }
    *o = r;
}

static Vec3 mtx_point(const Mtx34 *m, Vec3 p)
{
    return v3((m->m[0][0] * p.x) + (m->m[0][1] * p.y) + (m->m[0][2] * p.z) + m->m[0][3],
              (m->m[1][0] * p.x) + (m->m[1][1] * p.y) + (m->m[1][2] * p.z) + m->m[1][3],
              (m->m[2][0] * p.x) + (m->m[2][1] * p.y) + (m->m[2][2] * p.z) + m->m[2][3]);
}

// Bone `bone` of the item's model in its root joint's space, at animation frame `frame` of item state
// `msid`: the joints between the root and it, each at its rest SRT (HSD_JObjDesc) with the channels its
// AnimJoint animates (HSD_AObjDesc's FObjs) replaced, walked depth first like the item's bone table.
static bool crawl_bone(const World *w, const Entity *it, s32 msid, f32 frame, s32 bone, Mtx34 *out)
{
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    const MeleeArticle *ar = melee_item_article(w, it);
    if (!ar || !ar->article) return false;
    const u8 *art = data_ptr(a, ar->article);
    DataAddr md = Article_x10_modelDesc_v(art), states = Article_xC_itemStates_v(art);
    if (!md || !states) return false;
    DataAddr jroot = ItemModelDesc_x0_joint_v(data_ptr(a, md));
    DataAddr aroot = ItemStateDesc_x0_anim_joint_v(data_ptr(a, states + (u32)msid * ItemStateDesc_SIZE));
    JointNode node[16], stack[32];
    s32 n = 0, sp = 0;
    if (jroot) stack[sp++] = (JointNode){ jroot, aroot, -1 };
    while (sp > 0 && n <= bone && n < 16) {
        JointNode cur = stack[--sp];
        s32 idx = n++;
        node[idx] = cur;
        const u8 *J = data_ptr(a, cur.j), *A = cur.an ? data_ptr(a, cur.an) : NULL;
        // HSD_JObjDesc: child 0x8, next 0xC; HSD_AnimJointDesc: child 0x0, next 0x4
        DataAddr jn = be_u32(J + 0xC), an = A ? be_u32(A + 0x4) : 0;
        DataAddr jc = be_u32(J + 0x8), ac = A ? be_u32(A + 0x0) : 0;
        if (jn && sp < 32) stack[sp++] = (JointNode){ jn, an, cur.parent };
        if (jc && sp < 32) stack[sp++] = (JointNode){ jc, ac, idx };
    }
    if (bone >= n) return false;
    Mtx34 m = { { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } } };
    for (s32 k = bone; k > 0; k = node[k].parent) {
        const u8 *J = data_ptr(a, node[k].j);
        f32 r[3] = { be_f32(J + 0x14), be_f32(J + 0x18), be_f32(J + 0x1C) };
        f32 s[3] = { be_f32(J + 0x20), be_f32(J + 0x24), be_f32(J + 0x28) };
        f32 t[3] = { be_f32(J + 0x2C), be_f32(J + 0x30), be_f32(J + 0x34) };
        DataAddr aod = node[k].an ? be_u32(data_ptr(a, node[k].an) + 0x8) : 0;   // HSD_AnimJointDesc.aobjdesc
        for (DataAddr fo = aod ? be_u32(data_ptr(a, aod) + 0x8) : 0; fo; fo = be_u32(data_ptr(a, fo))) {
            u8 type = be_u8(data_ptr(a, fo) + 0xC);   // HSD_A_J_ROTX..ROTZ 1-3, TRAX..TRAZ 5-7, SCAX..SCAZ 8-10
            f32 v;
            if (!((type >= 1 && type <= 3) || (type >= 5 && type <= 10))) continue;
            if (!melee_fobj_eval(a, fo, frame, &v)) continue;
            if (type <= 3) r[type - 1] = v;
            else if (type <= 7) t[type - 5] = v;
            else s[type - 8] = v;
        }
        MeleeMtx l;
        mskel_srt_mtx(&l, v3(s[0], s[1], s[2]), v3(r[0], r[1], r[2]), v3(t[0], t[1], t[2]));
        mtx_mul(&m, &l, &m);
    }
    *out = m;
    return true;
}

// The arc's root rotation X from the surface it stands on (itPikachutjoltair_UnkMotion0_Anim, it_802B3F88)
static void arc_rot(Entity *it)
{
    MeleeItem *m = melee_item(it);
    f32 ang = melee_atan2f(ARC(it)->normal.x, ARC(it)->normal.y);
    m->rot.x = m->facing == 1.0F ? ang : -ang;
}

// Bone 6 and the hitboxes on it, for the arc's current frame: bone 6's world point (what the ball reads
// next frame) and the hitboxes as offsets in the root's space (melee_item.c places them through the root)
static void arc_pose(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    JoltArc *v = ARC(it);
    Mtx34 b;
    if (!crawl_bone(w, it, 0, m->anim_frame, ARC_BONE, &b)) return;
    v->bone6 = melee_item_point(it, mtx_point(&b, v3(0.0F, 0.0F, 0.0F)));
    for (int i = 0; i < 2; i++) {
        Hitbox *hb = &it->hit.hb[i];
        if (hb->state == SM_HB_OFF) continue;
        hb->bone = 0;
        hb->offset = mtx_point(&b, v->hb_off[i]);
    }
}

// After the arc's state (re)starts: the script made its hitboxes on bone 6 (the item code places items'
// hitboxes on the root); keep their offsets in bone 6's space
static void arc_take_hitboxes(Entity *it)
{
    for (int i = 0; i < 2; i++) {
        Hitbox *hb = &it->hit.hb[i];
        if (hb->state != SM_HB_OFF && hb->bone == ARC_BONE) ARC(it)->hb_off[i] = hb->offset;
    }
}

// Item_80268E5C(arc, 0, flags) then Item_802694CC: state 0 from its first frame, stepped once (frame 1).
// keep_hits: ITEM_HIT_PRESERVE (the hitboxes and their victims carry over).
static void arc_restart(World *w, Entity *it, bool keep_hits)
{
    Hitbox keep[SM_HITBOXES];
    memcpy(keep, it->hit.hb, sizeof keep);
    melee_item_set_state(w, it, 0);
    if (keep_hits) {
        for (int i = 0; i < SM_HITBOXES; i++) {
            Hitbox *hb = &it->hit.hb[i];
            if (keep[i].state == SM_HB_OFF || hb->state == SM_HB_OFF || keep[i].group != hb->group) continue;
            // the script's hitbox command on an active hitbox of the same group keeps its victims and position
            memcpy(hb->rec, keep[i].rec, sizeof hb->rec);
            hb->state = keep[i].state;
            hb->pos = keep[i].pos;
            hb->pos_prev = keep[i].pos_prev;
        }
    }
    arc_take_hitboxes(it);
    melee_item(it)->anim_frame = 1.0F;   // AnimAll at 0 (first play), then once more
    arc_pose(w, it);
}

// ref: itpikachutjoltair.c:it_802B3F88 — the arc anchored at pos on the surface whose normal is n
static void arc_anchor(World *w, Entity *it, Vec3 pos, Vec3 n)
{
    it->posture.pos = it->posture.pos_prev = pos;
    ARC(it)->normal = n;
    ARC(it)->frames = 0;
    arc_rot(it);
    arc_restart(w, it, true);   // Item_80268E5C(gobj, 0, 0x12) + Item_802694CC
}

// ref: itpikachutjoltair.c:it_802B4224 / it_802B43D0 — the arc spawned where the ball crossed a surface
static Entity *arc_spawn(World *w, Entity *ball, Vec3 pos, s32 kind, f32 facing)
{
    Entity *owner = melee_item_owner(w, ball);
    if (!owner) return NULL;
    MeleeItemSpawn s = { kind, owner, pos, facing, -1, false };
    Entity *it = melee_item_spawn(w, &s);
    if (!it) return NULL;
    JoltArc *v = ARC(it);
    memset(v, 0, sizeof *v);
    v->ball = entity_handle(w, ball);
    v->normal = v3(0.0F, 1.0F, 0.0F);
    melee_item(it)->rot.y = (f32)(MELEE_PI_2 * (f64)melee_item(it)->facing);
    arc_restart(w, it, false);   // Item_80268E5C(gobj, 0, 2) + Item_802694CC
    return it;
}

// ref: itpikachutjoltair.c:itPikachutjoltair_UnkMotion0_Anim (after the AnimAll step)
static bool arc_anim(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    JoltArc *v = ARC(it);
    m->anim_frame += m->anim_rate;   // HSD_JObjAnimAll (Item_802694CC)
    arc_rot(it);
    v->frames++;
    Entity *ball = item_of(w, v->ball);
    if (v->frames > ARC_LIFE || !ball || BALL(ball)->arc != entity_handle(w, it)) {
        hitbox_clear_all(&it->hit);   // it_802725D4
        if (ball) BALL(ball)->arc = -1;   // it_802B3544
        v->ball = -1;
        return true;
    }
    arc_pose(w, it);
    return false;
}

static void zero_vel(World *w, Entity *it) { (void)w; it->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F); }   // itResetVelocity

// ref: it_2725_Logic107_DmgDealt / Clanked / Absorbed / HitShield / ShieldBounced: the arc ends, the ball
// loses it
static bool arc_end(World *w, Entity *it)
{
    hitbox_clear_all(&it->hit);
    Entity *ball = item_of(w, ARC(it)->ball);
    if (ball) BALL(ball)->arc = -1;
    ARC(it)->ball = -1;
    return true;
}

// ref: it_2725_Logic107_Reflected: the arc turns round at bone 6, its new surface the one it was rising from
static bool arc_reflected(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    JoltArc *v = ARC(it);
    Mtx34 b4;
    f32 rot4 = 0.0F;
    if (crawl_bone(w, it, 0, m->anim_frame, 4, &b4)) {
        // bone 4's own X rotation is the animated pivot: its local rotation's angle in the root's space
        rot4 = melee_atan2f(b4.m[2][1], b4.m[1][1]);
    }
    it->posture.pos = v->bone6;
    m->facing = -m->facing;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    f32 rot = m->facing == 1.0F ? m->rot.x : -m->rot.x;
    f32 ang = norm_angle(rot + (PI32 - rot4));
    m->rot.x = ang;
    m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);
    f32 a = m->facing == 1.0F ? ang : -ang;
    v->normal = v3(melee_sinf(a), melee_cosf(a), 0.0F);
    v->frames = 0;
    arc_restart(w, it, false);   // Item_80268E5C(gobj, 0, ITEM_ANIM_UPDATE)
    m->anim_frame = 0.0F;
    arc_pose(w, it);
    return false;
}

// --- the ball ------------------------------------------------------------------------------------------

static bool map_cross(World *w, Vec2 a, Vec2 b, Vec2 *out, Vec2 *normal, s32 *line_out);

static const u8 *ball_attr(const World *w, const Entity *it) { return melee_item_special(w, it); }   // itPikachutJoltGroundAttributes
static f32 ball_attr_f(const World *w, const Entity *it, u32 off, f32 def)
{
    const u8 *a = ball_attr(w, it);
    return a ? be_f32(a + off) : def;
}

// ref: itpikachutjoltground.c:it_802B3554 — falling from the facing side's angle
static void ball_enter(World *w, Entity *it)
{
    melee_item_set_state(w, it, 0);   // Item_ClearFlagsAndEnterState(gobj, ip, 0)
    f32 a4 = ball_attr_f(w, it, 0x4, 0.0F);
    BALL(it)->angle = melee_item(it)->facing == 1.0F ? a4 : PI32 + sm_absf(a4);
    // efSync_Spawn(0x4BD, gobj, jobj): the jolt's lightning, on the item (it_802B3554)
    melee_gfx_joint(w, it, 0x4BD, MEK_ATTACH, 0, v3(0, 0, 0), 0.0F, 0.0F, 0);
}

// ref: itpikachutjoltground.c:itPikachuThunderJolt_Spawn — at pos, unless the ray from the fighter's ECB
// centre to it crosses a surface (then at the ECB centre)
static void ball_spawn(World *w, Entity *owner, Vec3 pos, s32 kind)
{
    Vec3 centre = owner->posture.pos;   // ftLib_GetECBCenter
    centre.y += 0.5F * (owner->coll.diamond.top + owner->coll.diamond.bottom);
    Vec2 q, n;
    bool blocked = map_cross(w, (Vec2){ centre.x, centre.y }, (Vec2){ pos.x, pos.y }, &q, &n, NULL);
    MeleeItemSpawn s = { kind, owner, blocked ? centre : pos, FACING(owner), -1, false };
    Entity *it = melee_item_spawn(w, &s);
    if (!it) return;
    JoltBall *v = BALL(it);
    memset(v, 0, sizeof *v);
    melee_item_set_lifetime(w, it, ball_attr_f(w, it, 0x0, 100.0F));   // it_80275158(attr->x0)
    v->arc = -1;
    v->prev = it->posture.pos;
    ball_enter(w, it);
}

// ref: itPikachutjoltground_UnkMotion0_Anim: the position kept for the crossing test, the life timer
static bool ball_anim0(World *w, Entity *it)
{
    (void)w;
    BALL(it)->prev = it->posture.pos;
    return article_tick_life(it);   // it_80273130
}

// ref: itPikachutjoltground_UnkMotion0_Phys
static void ball_phys0(World *w, Entity *it)
{
    f32 sp = ball_attr_f(w, it, 0x8, 1.5F), a = BALL(it)->angle;
    it->kin.ch[KIN_SELF] = v3(sp * melee_cosf(a), sp * melee_sinf(a), 0.0F);
}

// ref: mplib.c:mpLineIntersection — segment b0-b1 crossing line a0-a1 from the line's left (open) side,
// within the game's 0.1 slack (the game computes in double; f32 here)
static bool line_cross(Vec2 a0, Vec2 a1, Vec2 b0, Vec2 b1, Vec2 *out)
{
    if (a0.x <= a1.x) {
        if ((b0.x < a0.x && b1.x < a0.x) || (a1.x < b0.x && a1.x < b1.x)) return false;
    } else if ((b0.x < a1.x && b1.x < a1.x) || (a0.x < b0.x && a0.x < b1.x)) {
        return false;
    }
    if (a0.y <= a1.y) {
        if ((b0.y < a0.y && b1.y < a0.y) || (a1.y < b0.y && a1.y < b1.y)) return false;
    } else if ((b0.y < a1.y && b1.y < a1.y) || (a0.y < b0.y && a0.y < b1.y)) {
        return false;
    }
    f32 ah = a1.y - a0.y, aw = a1.x - a0.x, d0x = b0.x - a0.x, d0y = b0.y - a0.y;
    f32 hs0 = (aw * d0y) - (ah * d0x);
    bool below = false, above = false;
    if (hs0 < 0.0F) {
        if (hs0 < -0.1F) return false;
        below = true;
    }
    f32 d1x = b1.x - a1.x, d1y = b1.y - a1.y;
    f32 hs1 = (aw * d1y) - (ah * d1x);
    if (hs1 > 0.0F) {
        if (hs1 > 0.1F) return false;
        above = true;
    }
    if (hs0 == 0.0F && hs1 == 0.0F) return false;
    f32 det = (d0x * d1y) - (d0y * d1x);
    if (det < hs0) {
        if (det < hs1) return false;
    } else if (det > hs0) {
        if (det > hs1) return false;
    }
    f32 bw = b1.x - b0.x, bh = b1.y - b0.y;
    if ((bw == 0.0F && bh == 0.0F) || (below && above) || (hs0 >= 0.0F && above)) return false;
    f32 area = (bw * ah) - (bh * aw);
    if (!(sm_absf(area) > 0.0001F)) return false;
    f32 t = ((bw * d0y) - (bh * d0x)) / area;
    if (t > 0.0F) *out = t < 1.0F ? (Vec2){ (aw * t) + a0.x, (ah * t) + a0.y } : a1;
    else *out = a0;
    return true;
}

// ref: mplib.c:mpCheckAllRemap -> mpCheckMultiple(.., 0x1F) — the enabled line the segment a-b crosses
// nearest a (a crossing behind a counts as nearer), its point and its normal (the left of its stored
// direction, normalized). One test for every kind (the game's floor/ceiling/wall passes use the same
// side rule; their horizontal/vertical shortcuts are this test's special cases). melee_item_map_segment
// filters walls by the x direction only, which misses Final Destination's slanted underside.
static bool map_cross(World *w, Vec2 a, Vec2 b, Vec2 *out, Vec2 *normal, s32 *line_out)
{
    const Stage *st = world_stage(w);
    if (!st) return false;
    Stage view = world_stage_view(w);
    f32 best = 3.4e38F;
    bool hit = false;
    for (s32 l = 0; l < st->nlines; l++) {
        if (!stage_line_on(&view, l)) continue;
        Vec2 p0 = stage_line_p0(&view, l), p1 = stage_line_p1(&view, l), q, s = a;
        if (st->lines[l].kind == SM_LINE_CEIL) {
            // ref: mplib.c:mpCheckCeilingRemap — a ceiling is tested lengthened by a unit at each linked end
            // (mpLib_8004ED5C), and the start point is remapped (mpRemap2d) from the line as stored to the
            // lengthened one, which moves it along the ceiling by up to a unit (claim melee.mp.ceil-remap;
            // every collision joint is taken to be one the game re-places each frame, CollJoint_B8)
            Vec2 d = { p1.x - p0.x, p1.y - p0.y };
            f32 len = sm_sqrtf((d.x * d.x) + (d.y * d.y));
            bool low0 = p0.x <= p1.x;   // StageLine.prev / next are the low (left) / high end's
            bool link0 = (low0 ? st->lines[l].prev : st->lines[l].next) >= 0;
            bool link1 = (low0 ? st->lines[l].next : st->lines[l].prev) >= 0;
            Vec2 e0 = p0, e1 = p1;
            if (len > 0.001F) {
                if (link0) e0 = (Vec2){ p0.x - (d.x / len), p0.y - (d.y / len) };
                if (link1) e1 = (Vec2){ p1.x + (d.x / len), p1.y + (d.y / len) };
            }
            f32 dist2 = (d.y * d.y) + (d.x * d.x);
            if (sm_absf(dist2) > 0.0001F) {
                f32 t = ((d.y * (a.y - p0.y)) + (d.x * (a.x - p0.x))) / dist2;
                if (t > 1.0F) t = 1.0F;
                else if (t < 0.0F) t = 0.0F;
                s.x = a.x + ((1.0F - t) * (e0.x - p0.x)) + (t * (e1.x - p1.x));
                s.y = a.y + ((1.0F - t) * (e0.y - p0.y)) + (t * (e1.y - p1.y));
            }
            p0 = e0;
            p1 = e1;
        }
        if (!line_cross(p0, p1, s, b, &q)) continue;
        f32 d2 = ((q.x - a.x) * (q.x - a.x)) + ((q.y - a.y) * (q.y - a.y));
        if (((b.x - s.x) * (q.x - a.x)) + ((b.y - s.y) * (q.y - a.y)) < 0.0F) d2 = -d2;
        if (!(best > d2)) continue;
        best = d2;
        *out = q;
        Vec2 n = { -(p1.y - p0.y), p1.x - p0.x };
        f32 len = sm_sqrtf((n.x * n.x) + (n.y * n.y));
        *normal = len > 0.0F ? (Vec2){ n.x / len, n.y / len } : (Vec2){ 0.0F, 1.0F };
        if (line_out) *line_out = l;
        hit = true;
    }
    return hit;
}

// ref: itgroundcoll.c:it_8026E9A4 (mpCheckAllRemap between two points): the crossing and the surface's normal
static bool ball_cross(World *w, Vec3 a, Vec3 *b, Vec3 *normal)
{
    Vec2 q, n;
    if (!map_cross(w, (Vec2){ a.x, a.y }, (Vec2){ b->x, b->y }, &q, &n, NULL)) return false;
    *normal = v3(n.x, n.y, 0.0F);
    *b = v3(q.x, q.y, b->z);
    return true;
}

// ref: itPikachutjoltground_UnkMotion0_Coll: on a surface, the ball rides a new arc there
static bool ball_coll0(World *w, Entity *it)
{
    JoltBall *v = BALL(it);
    v->normal_prev = v->normal;
    Vec3 p = it->posture.pos;
    if (!ball_cross(w, v->prev, &p, &v->normal)) return false;
    it->posture.pos = p;
    melee_gfx_kill(w, it);   // efLib_DestroyAll(gobj): the travelling spark (0x4BD) ends where the jolt lands
    melee_item_set_state(w, it, 1);   // Item_80268E5C(gobj, 1, ITEM_ANIM_UPDATE)
    Vec3 vel = it->kin.ch[KIN_SELF];
    f32 ground = melee_atan2f(v->normal.y, v->normal.x);
    f32 diff = melee_atan2f(vel.y, vel.x) - ground;
    while (diff < 0.0F) diff += TAU32;
    while (diff > TAU32) diff -= TAU32;
    f32 facing = diff < PI32 ? -1.0F : 1.0F;
    Entity *arc = arc_spawn(w, it, it->posture.pos, it->art.kind + 1, facing);
    v->arc = arc ? entity_handle(w, arc) : -1;
    v->normal_prev = v->normal;
    if (!arc) return true;
    arc_anchor(w, arc, it->posture.pos, v->normal);
    v->since = 0;
    hitbox_clear_all(&it->hit);   // it_802725D4
    return false;
}

// ref: itPikachutjoltground_UnkMotion1_Anim: the ball sits on the arc's bone 6
static bool ball_anim1(World *w, Entity *it)
{
    JoltBall *v = BALL(it);
    Entity *arc = item_of(w, v->arc);
    if (!arc || item_of(w, ARC(arc)->ball) != it) return true;
    if (ball_anim0(w, it)) return true;
    it->posture.pos = ARC(arc)->bone6;   // it_802B3F20
    it->posture.pos.z = 0.0F;
    return false;
}

// ref: itPikachutjoltground_UnkMotion1_Coll: wherever bone 6 crosses a surface the arc is anchored there
static bool ball_coll1(World *w, Entity *it)
{
    JoltBall *v = BALL(it);
    if (v->since >= 0) {
        v->normal_prev = v->normal;
        Vec3 p = it->posture.pos;
        if (ball_cross(w, v->prev, &p, &v->normal)) {
            it->posture.pos = p;
            f32 lim = ball_attr_f(w, it, 0xC, 0.0F);
            if (lim != 0.0F) {
                // lbVector_Angle between the two normals
                Vec2 a = { v->normal.x, v->normal.y }, b = { v->normal_prev.x, v->normal_prev.y };
                if (angle_xy(a, b) > sm_absf(lim)) return true;
            }
            Entity *arc = item_of(w, v->arc);
            if (!arc) return true;
            arc_anchor(w, arc, it->posture.pos, v->normal);
            v->since = 0;
        }
    }
    v->since++;
    return false;
}

// ref: it_2725_Logic106_Destroyed / DmgDealt / Clanked / Absorbed / HitShield: the arc loses its ball
static void ball_destroyed(World *w, Entity *it)
{
    Entity *arc = item_of(w, BALL(it)->arc);
    if (arc) ARC(arc)->ball = -1;   // it_802B43B0
    BALL(it)->arc = -1;
}
static bool ball_end(World *w, Entity *it)
{
    ball_destroyed(w, it);
    return true;
}

// ref: it_2725_Logic106_Reflected
static bool ball_reflected(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    m->facing = -m->facing;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);
    BALL(it)->angle = norm_angle(BALL(it)->angle + PI32);
    return false;
}

// ref: it_2725_Logic106_ShieldBounced (lbVector_Mirror about the shield's normal)
static bool ball_shield_bounced(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    Vec3 n = m->shield_normal;
    f32 d = 2.0F * (vel->x * n.x + vel->y * n.y + vel->z * n.z);
    vel->x -= d * n.x;
    vel->y -= d * n.y;
    vel->z -= d * n.z;
    BALL(it)->angle = norm_angle(melee_atan2f(vel->y, vel->x));
    m->facing = vel->x >= 0.0F ? 1.0F : -1.0F;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);
    return false;
}

static const MeleeItemState kBallStates[] = {
    { ball_anim0, ball_phys0, ball_coll0 },
    { ball_anim1, zero_vel, ball_coll1 },
};
static const MeleeItemState kArcStates[] = { { arc_anim, zero_vel, NULL } };

#define BALL_DEF(k, nm)                                                                                         \
    { .kind = k, .name = nm, .states = kBallStates, .nstates = 2, .dmg_dealt = ball_end, .reflected = ball_reflected, \
      .clanked = ball_end, .absorbed = ball_end, .shield_bounced = ball_shield_bounced, .hit_shield = ball_end,      \
      .destroyed = ball_destroyed, .load_states = 2,                                                            \
      .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_SHIELD_BOUNCE }
#define ARC_DEF(k, nm)                                                                                          \
    { .kind = k, .name = nm, .states = kArcStates, .nstates = 1, .dmg_dealt = arc_end, .reflected = arc_reflected,  \
      .clanked = arc_end, .absorbed = arc_end, .shield_bounced = arc_end, .hit_shield = arc_end, .load_states = 1, .draw_anim = true, \
      .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE }
static const MeleeItemDef kPikachuBall = BALL_DEF(IT_PIKACHU_TJOLT_GROUND, "pikachu_tjolt_ground");
static const MeleeItemDef kPikachuArc = ARC_DEF(IT_PIKACHU_TJOLT_AIR, "pikachu_tjolt_air");
static const MeleeItemDef kPichuBall = BALL_DEF(IT_PICHU_TJOLT_GROUND, "pichu_tjolt_ground");
static const MeleeItemDef kPichuArc = ARC_DEF(IT_PICHU_TJOLT_AIR, "pichu_tjolt_air");

// --- the fighter's states (ref: ftpikachuspecialn.c) ----------------------------------------------------

// Kirby with Pikachu's or Pichu's hat runs the same neutral special (ref: ftKirby/ftkirbyspecialpikachu.c) under his own motion
// states (ftKb_MS_PkSpecialN 429/430, PcSpecialN 526/527) and attributes (ftKb_DatAttrs at 0x1C0 / 0x1DC: the same seven words
// as the start of ftPikachuAttributes)
static bool kirby_hat(const World *w, const Entity *e) { return melee_char(w, e)->base.kind == MELEE_FT_KIRBY; }
static const u8 *na(const World *w, const Entity *e)
{
    if (kirby_hat(w, e)) return melee_special_attr(w, e) + (melee_kb_cvars(e)->hat == MELEE_FT_PIKACHU ? 0x1C0 : 0x1DC);
    return melee_special_attr(w, e);
}
static s32 n_msid(const World *w, const Entity *e, bool air)
{
    if (!kirby_hat(w, e)) return air ? MS_AIRN : MS_N;
    bool pk = melee_kb_cvars(e)->hat == MELEE_FT_PIKACHU;
    return pk ? (air ? 430 : 429) : (air ? 527 : 526);
}

// ref: ftpikachuspecialn.c:doEnter
static void n_enter(World *w, Entity *e, s32 msid)
{
    change(w, e, msid, MF_NONE, 0.0F, 1.0F);
    for (int i = 0; i < 4; i++) CMD_VAR(e, i) = 0;
    melee_anim_step(w, e);   // ftAnim_8006EBA4
}
static void special_n(World *w, Entity *e) { n_enter(w, e, n_msid(w, e, false)); }
static void special_air_n(World *w, Entity *e) { n_enter(w, e, n_msid(w, e, true)); }

// ref: ftPk_SpecialN_Anim / ftPk_SpecialAirN_Anim: the script's cmd_vars[0] throws the jolt once
static void n_throw(World *w, Entity *e, bool air)
{
    if (CMD_VAR(e, 0) != 1) return;
    CMD_VAR(e, 0) = 0;
    if (CMD_VAR(e, 1)) return;
    CMD_VAR(e, 1) = 1;
    const u8 *a = na(w, e);
    f32 ox = air ? ftPikachuAttributes_specialairn_spawn_offset_x(a) : ftPikachuAttributes_specialn_spawn_offset_x(a);
    f32 oy = air ? ftPikachuAttributes_specialairn_spawn_offset_y(a) : ftPikachuAttributes_specialn_spawn_offset_y(a);
    Vec3 pos = v3((ox * FACING(e)) + e->posture.pos.x, oy + e->posture.pos.y, 0.0F);   // x34_scale.y is 1
    // both use specialn_itkind (the air one too: as the decomp has it)
    ball_spawn(w, e, pos, be_s32(a + ftPikachuAttributes_specialn_itkind_OFF));
}

static void n_anim(World *w, Entity *e)
{
    n_throw(w, e, false);
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
}

static void airn_anim(World *w, Entity *e)
{
    n_throw(w, e, true);
    if (!melee_anim_remaining(e)) {
        f32 lag = ftPikachuAttributes_specialairn_landing_lag(na(w, e));
        if (lag == 0.0F) melee_fall_enter(w, e);
        else melee_fallspecial_enter(w, e, 1, 0, true, 1.0F, lag);   // ftCo_80096900
    }
}

// ref: ftPk_SpecialN_Coll / ftPk_SpecialAirN_Coll
static void n_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) melee_ground_to_air(w, e, n_msid(w, e, true), MF_N_COLL);
}

static void airn_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_land_from_air(w, e);   // ftCommon_8007D7FC
    SELF(e).y = 0.0F;
    change(w, e, n_msid(w, e, false), MF_N_COLL, X(e)->anim_frame, 1.0F);
}

// =====================================================================================================
// Skull Bash (side B, ref: ftpikachuspecials.c)
// =====================================================================================================

// ref: ftPk_SpecialS_Enter / ftPk_SpecialAirS_Enter (x21EC = ftPk_SpecialN_80124DC8)
static void special_s(World *w, Entity *e)
{
    H(e)->cb_x21ec = CB_S_INIT;
    GRV(e) /= DA(w, e, x30);
    change(w, e, MS_SSTART, MF_NONE, 0.0F, 1.0F);
    melee_anim_step(w, e);
}

static void special_air_s(World *w, Entity *e)
{
    H(e)->cb_x21ec = CB_S_INIT;
    SELF(e).x /= DA(w, e, x30);
    SELF(e).y = 0.0F;
    change(w, e, MS_AIRSSTART, MF_NONE, 0.0F, 1.0F);
    melee_anim_step(w, e);
}

// ref: ftPk_SpecialN_80124DC8 (inside the motion change): a smash input starts the charge at x20
static void s_init(World *w, Entity *e)
{
    CMD_VAR(e, 0) = 0;
    MV_I(e, MV_CHARGE) = (f32)IN(e)->sticky_lx < DA(w, e, x1C) ? (s32)DA(w, e, x20) : 0;   // active_sticky.lstick.x
}

// ref: ftPk_SpecialN_SpawnEffect0 / 1 (accessory4_cb, once): efSync_Spawn(1214 / 1215, gobj, the hip joint), ended by
// the next motion change or efLib_DestroyAll (ftCommon_8007DB24)
static void s_spawn_fx(World *w, Entity *e, u32 gfx)
{
    melee_gfx_joint(w, e, gfx, MEK_ATTACH, melee_part_joint(w, e, FTPART_HIPN), v3(0.0F, 0.0F, 0.0F), 0.0F, 0.0F,
                    MEF_DESTROY_ON_CHANGE);
    H(e)->cb_accessory4 = MCB_NONE;
}

static void s_start_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    change(w, e, MS_SHOLD, MF_KEEP_SFX, 0.0F, 1.0F);   // _Unk04
    H(e)->cb_accessory4 = CB_S_FX0;
}
static void airs_start_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    change(w, e, MS_AIRSHOLD, MF_KEEP_SFX, 0.0F, 1.0F);   // _Unk05
    H(e)->cb_accessory4 = CB_S_FX0;
}

static void s_start_phys(World *w, Entity *e)
{
    melee_gr_deaccel(e, DA(w, e, specials_start_friction));
    melee_self_from_ground(w, e);
}
static void airs_start_phys(World *w, Entity *e)
{
    if (CMD_VAR(e, 0)) melee_fall_step(e, DA(w, e, specials_start_gravity), ATTR(w, e, terminal_velocity));
    melee_self_deaccel(e, DA(w, e, specials_start_friction));
}

static void s_start_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) melee_ground_to_air(w, e, MS_AIRSSTART, MF_S_FLAGS0);
}
static void airs_start_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) melee_air_to_ground(w, e, MS_SSTART, MF_S_FLAGS0);
}

// ref: ftPk_SpecialS_ChangeMotion_Unk08 / Unk09: the launch
static void s_launch(World *w, Entity *e, bool air)
{
    change(w, e, air ? MS_AIRS0 : MS_S0, MF_NONE, 0.0F, 1.0F);
    CMD_VAR(e, 0) = 0;
    melee_gfx_kill(w, e);   // ftCommon_8007DB24
    H(e)->cb_accessory4 = CB_S_FX1;
}

// ref: ftPk_SpecialSHold_Anim (the charge counts up to x24)
static void s_hold_tick(World *w, Entity *e, bool air)
{
    if (!melee_anim_remaining(e)) {   // the loop's end: the glow starts over
        melee_gfx_kill(w, e);
        H(e)->cb_accessory4 = CB_S_FX0;
    }
    MV_I(e, MV_CHARGE)++;
    if ((f32)MV_I(e, MV_CHARGE) > DA(w, e, x24)) s_launch(w, e, air);
}
static void s_hold_anim(World *w, Entity *e) { s_hold_tick(w, e, false); }
static void airs_hold_anim(World *w, Entity *e) { s_hold_tick(w, e, true); }
static void s_hold_iasa(World *w, Entity *e)
{
    if (!held_b(e)) s_launch(w, e, false);
}
static void airs_hold_iasa(World *w, Entity *e)
{
    if (!held_b(e)) s_launch(w, e, true);
}
static void s_hold_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) melee_ground_to_air(w, e, MS_AIRSHOLD, MF_S_FLAGS1);
}
static void airs_hold_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) melee_air_to_ground(w, e, MS_SHOLD, MF_S_FLAGS1);
}

// ref: ftPk_SpecialS_ChangeMotion_Unk10: the flight's speed and rise from the charge
static void s_fly(World *w, Entity *e)
{
    f32 c = (f32)MV_I(e, MV_CHARGE);
    CMD_VAR(e, 0) = 0;
    SELF(e).x = (DA(w, e, x40) * c) + DA(w, e, x3C);
    SELF(e).x *= FACING(e);
    f32 t = (0.5F * c) / DA(w, e, x24);
    SELF(e).y = (0.5F * DA(w, e, x44)) + (DA(w, e, x44) * t);
    change(w, e, MS_AIRS1, MF_S_FLAGS3, X(e)->anim_frame, 1.0F);
    // x21F8 = ftCommon_8007F76C (a reversing hit's turn): not simulated (melee_hit.c)
    H(e)->cb_deal_dmg = CB_S_HIT;
}

// ref: ftPk_SpecialS0_Anim / ftPk_SpecialAirS0_Anim: the hitbox takes the charge's damage
static void s0_tick(World *w, Entity *e, bool air)
{
    if (e->hit.hb[0].state != SM_HB_OFF) {
        f32 dmg = ((f32)MV_I(e, MV_CHARGE) * DA(w, e, x2C)) + DA(w, e, x28);
        melee_hitbox_set_damage(w, e, 0, (u32)dmg);   // ftColl_8007ABD0
    }
    if (CMD_VAR(e, 0)) {
        if (!air) melee_to_air(e);   // ftCommon_8007D5D4
        s_fly(w, e);
    }
}
static void s0_anim(World *w, Entity *e) { s0_tick(w, e, false); }
static void airs0_anim(World *w, Entity *e) { s0_tick(w, e, true); }
static void s0_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) melee_ground_to_air(w, e, MS_AIRS0, MF_S_FLAGS2);
}
static void airs0_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) melee_air_to_ground(w, e, MS_S0, MF_S_FLAGS2);
}

// ref: ftPk_SpecialS_ChangeMotion_Unk11 (landing) / Unk12 (the flight's end in the air)
static void s_land_end(World *w, Entity *e)
{
    CMD_VAR(e, 0) = 0;
    GRV(e) /= DA(w, e, x50);
    change(w, e, MS_SEND, MF_NONE, 0.0F, 1.0F);
}
static void s_air_end(World *w, Entity *e)
{
    CMD_VAR(e, 0) = 0;
    SELF(e).x /= DA(w, e, x50);
    change(w, e, MS_AIRSEND, MF_NONE, 0.0F, 1.0F);
}

// ref: ftPk_SpecialS_ZeroVelocity (deal_dmg_cb): the flight stops at the hit
static void s_hit(World *w, Entity *e)
{
    SELF(e).x = 0.0F;
    if (SELF(e).y >= 0.0F) SELF(e).y = 0.0F;
    s_air_end(w, e);
}

static void airs1_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) s_air_end(w, e);
}
static void airs1_phys(World *w, Entity *e)
{
    melee_fall_step(e, CMD_VAR(e, 0) ? DA(w, e, x58) : DA(w, e, x48), DA(w, e, x4C));
    if (CMD_VAR(e, 0)) melee_self_deaccel(e, DA(w, e, x54));
}
static void airs1_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) {
        melee_land_from_air(w, e);
        s_land_end(w, e);
    }
    if (walled(e)) s_air_end(w, e);
}

static void s_end_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}
static void airs_end_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}
static void s_end_phys(World *w, Entity *e)
{
    melee_gr_deaccel(e, DA(w, e, x54));
    melee_self_from_ground(w, e);
}
static void airs_end_phys(World *w, Entity *e)
{
    melee_fall_step(e, DA(w, e, x58), ATTR(w, e, terminal_velocity));
    melee_self_deaccel(e, DA(w, e, x54));
}
static void s_end_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) melee_fall_enter(w, e);   // ftCo_Fall_Enter
}
static void airs_end_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_land_from_air(w, e);
    s_land_end(w, e);
}

// =====================================================================================================
// Quick Attack (up B, ref: ftpikachuspecialhi.c)
// =====================================================================================================

#define MAX_STICK_MAG 0.999F

static f32 stick_mag(Entity *e)
{
    f32 m = sm_sqrtf((LSX(e) * LSX(e)) + (LSY(e) * LSY(e)));
    return m > MAX_STICK_MAG ? MAX_STICK_MAG : m;
}

static void hi_enter(World *w, Entity *e, s32 msid)
{
    CMD_VAR(e, 0) = 0;
    MV_I(e, MV_HI_GRAV) = DA(w, e, x5C);
    MV_I(e, MV_HI_SECOND) = 0;
    MV_I(e, MV_HI_AIRTIME) = 0;
    GRV(e) = 0.0F;
    SELF(e).y = 0.0F;
    SELF(e).x = 0.0F;
    change(w, e, msid, MF_NONE, 0.0F, 1.0F);
    melee_anim_step(w, e);
}
static void special_hi(World *w, Entity *e) { hi_enter(w, e, MS_HISTART0); }
static void special_air_hi(World *w, Entity *e) { hi_enter(w, e, MS_AIRHISTART0); }

static void air_zip(World *w, Entity *e);

// ref: ftPk_SpecialHi_8012642C: the streak turned along the flight; the other velocities stopped
static void air_streak(World *w, Entity *e)
{
    f32 ang = melee_atan2f(SELF(e).x, SELF(e).y);
    set_xrotn(w, e, (FACING(e) * ang) + (DA(w, e, x78) - HALF_PI32), DA(w, e, x7C_scale_x), DA(w, e, x7C_scale_y),
              DA(w, e, x7C_scale_z));
    Vec3 v = SELF(e);
    melee_stop_velocities(e);   // ftCommon_8007E2FC
    SELF(e) = v;
    X(e)->transn_off = v3(0.0F, 0.0F, 0.0F);
    X(e)->transn_pos = v3(0.0F, 0.0F, 0.0F);
}

// The streak along the floor (HiStart1_Coll, ChangeMotion_Unk03)
static void floor_streak(World *w, Entity *e)
{
    if (X(e)->env_flags & (MELEE_COLLIDE_FLOOR_PUSH | MELEE_COLLIDE_FLOOR_HUG)) {
        Vec2 n = e->coll.floor_normal;
        s32 j = xrotn(w, e);
        if (j >= 0) {
            e->pose.bone[j].r[0] = (FACING(e) * melee_atan2f(n.x, n.y)) + DA(w, e, x68);
            e->pose.bone[j].flags &= ~(u32)SM_BONE_QUAT;
        }
    }
    s32 j = xrotn(w, e);
    if (j >= 0) e->pose.bone[j].s = v3(DA(w, e, x6C_scale_x), DA(w, e, x6C_scale_y), DA(w, e, x6C_scale_z));
}

// ref: ftPk_SpecialHi_80126C0C — a zip along the floor if the stick points away from its normal, else
// into the air
static void ground_zip(World *w, Entity *e)
{
    f32 mag = stick_mag(e);
    if (!(mag < DA(w, e, x8C))) {
        Vec2 dir = { LSX(e), LSY(e) };
        if (!(angle_xy(e->coll.floor_normal, dir) < HALF_PI32) && !melee_platform_pass(w, e)) {
            melee_update_facing(e);
            MV_F(e, MV_HI_STICK) = dir.x;
            MV_F(e, MV_HI_STICK + 4) = dir.y;
            MV_I(e, MV_HI_FRAMES) = DA(w, e, x60);
            e->fighter.jumps_used = ATTR(w, e, max_jumps);
            GRV(e) = (DA(w, e, x90) * mag) + DA(w, e, x94);
            GRV(e) *= FACING(e);
            if (MV_I(e, MV_HI_SECOND)) {
                GRV(e) *= DA(w, e, x98);
                change(w, e, MS_HISTART1, MF_KEEP_GFX, 12.0F, 1.0F);
                melee_anim_step(w, e);
            }
            change(w, e, MS_HISTART1, MF_KEEP_GFX | MF_SKIP_HIT, 13.0F, 1.0F);
            melee_anim_step(w, e);
            melee_set_anim_rate(e, 0.0F);
            // x2223_b4 (no ground-hazard check during the zip) and x21F8 = ftPk_SpecialHi_UpdateVel (a
            // reversing hit's turn): not simulated
            return;
        }
    }
    melee_to_air_all_jumps(w, e);   // ftCommon_8007D60C
    air_zip(w, e);
}

// ref: ftPk_SpecialHi_80126E1C — a zip through the air along the stick (straight up when it is slack)
static void air_zip(World *w, Entity *e)
{
    f32 mag = stick_mag(e), ang;
    if (mag > DA(w, e, x8C)) {
        if (sm_absf(LSX(e)) > 0.001F) melee_update_facing(e);
        ang = melee_atan2f(LSY(e), LSX(e) * FACING(e));
        MV_F(e, MV_HI_STICK) = LSX(e);
        MV_F(e, MV_HI_STICK + 4) = LSY(e);
    } else {
        if (sm_absf(LSX(e)) > CD(w, horizontal_stick_deadzone)) melee_update_facing(e);   // ftCommon_8007DA24
        mag = MAX_STICK_MAG;
        ang = HALF_PI32;
        MV_F(e, MV_HI_STICK) = 0.0F;
        MV_F(e, MV_HI_STICK + 4) = MAX_STICK_MAG;
    }
    MV_I(e, MV_HI_FRAMES) = DA(w, e, x60);
    e->fighter.jumps_used = ATTR(w, e, max_jumps);
    f32 sp = (DA(w, e, x90) * mag) + DA(w, e, x94);
    SELF(e).x = FACING(e) * (sp * melee_cosf(ang));
    SELF(e).y = ((DA(w, e, x90) * mag) + DA(w, e, x94)) * melee_sinf(ang);
    if (MV_I(e, MV_HI_SECOND)) {
        SELF(e).x *= DA(w, e, x98);
        SELF(e).y *= DA(w, e, x98);
        change(w, e, MS_AIRHISTART1, MF_KEEP_GFX, 12.0F, 1.0F);
        melee_anim_step(w, e);
    }
    change(w, e, MS_AIRHISTART1, MF_KEEP_GFX | MF_SKIP_HIT, 13.0F, 1.0F);
    melee_anim_step(w, e);
    melee_set_anim_rate(e, 0.0F);
}

// ref: ftPk_SpecialHi_80127064 — a second zip if the stick turned more than xA8 degrees from the first
static bool second_zip(World *w, Entity *e)
{
    if (stick_mag(e) < DA(w, e, x8C)) return false;   // (unclamped in the game; the clamp can't cross x8C)
    if (MV_I(e, MV_HI_SECOND)) return false;
    Vec2 now = { LSX(e), LSY(e) }, first = { MV_F(e, MV_HI_STICK), MV_F(e, MV_HI_STICK + 4) };
    return angle_xy(first, now) > (f32)DA(w, e, xA8) * DEG2RAD;
}

// ref: ftPk_SpecialHi_MotionChangeUpdateVel_Unk0 / Unk1: the zip ends (its speed kept at xA4)
static void zip_end(World *w, Entity *e, bool air)
{
    MV_F(e, MV_HI_VEL) = SELF(e).x;
    MV_F(e, MV_HI_VEL + 4) = SELF(e).y;
    MV_F(e, MV_HI_GRVEL) = GRV(e);
    SELF(e).x = SELF(e).y = 0.0F;
    GRV(e) = 0.0F;
    if (air) {
        SELF(e).x = MV_F(e, MV_HI_VEL) * DA(w, e, xA4);
        SELF(e).y = MV_F(e, MV_HI_VEL + 4) * DA(w, e, xA4);
    } else {
        GRV(e) = MV_F(e, MV_HI_GRVEL) * DA(w, e, xA4);
    }
    change(w, e, air ? MS_AIRHIEND : MS_HIEND, MF_KEEP_GFX, 0.0F, 1.0F);
}

static void hi_start0_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) ground_zip(w, e);
}
static void airhi_start0_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) air_zip(w, e);
}
static void airhi_start0_phys(World *w, Entity *e)
{
    if (MV_I(e, MV_HI_GRAV) != 0) MV_I(e, MV_HI_GRAV)--;
    else melee_fall_step(e, DA(w, e, x64), ATTR(w, e, terminal_velocity));
    melee_self_deaccel_quick_air(w, e);
}
static void hi_start0_coll(World *w, Entity *e)
{
    if (ground_run_off(w, e)) return;
    melee_to_air_all_jumps(w, e);   // ftPk_SpecialHi_ChangeMotion_Unk00
    change(w, e, MS_AIRHISTART0, MF_HISTART_COLL, X(e)->anim_frame, 1.0F);
}
static void airhi_start0_coll(World *w, Entity *e)
{
    if (air_landed_ledge(w, e)) melee_air_to_ground(w, e, MS_HISTART0, MF_HISTART_COLL);   // _Unk01
    else melee_cliff_catch(w, e);
}

// ref: ftPk_SpecialHiStart1_Anim / ftPk_SpecialAirHiStart1_Anim: the zip's frames (the afterimage's
// HSD_Randf jitter is presentation)
static void hi_start1_anim(World *w, Entity *e)
{
    if (--MV_I(e, MV_HI_FRAMES) <= 0) zip_end(w, e, false);
}
static void airhi_start1_anim(World *w, Entity *e)
{
    if (--MV_I(e, MV_HI_FRAMES) <= 0) zip_end(w, e, true);
}
static void hi_start1_phys(World *w, Entity *e) { melee_self_from_ground(w, e); }
static void airhi_start1_phys(World *w, Entity *e) { air_streak(w, e); }

// ref: ftPk_SpecialHiStart1_Coll
static void hi_start1_coll(World *w, Entity *e)
{
    Diamond box = height_box(w, e);
    if (!melee_env_ground_box(w, e, MELEE_GROUND_RUN_OFF, &box)) {   // ft_80082888
        if (walled(e)) {
            melee_to_air_all_jumps(w, e);
            zip_end(w, e, true);
            return;
        }
        // ftPk_SpecialHi_ChangeMotion_Unk02: on through the air
        melee_to_air_all_jumps(w, e);
        change(w, e, MS_AIRHISTART1, MF_HIMOVE_COLL, X(e)->anim_frame, 0.0F);
        air_streak(w, e);
        return;
    }
    floor_streak(w, e);
    if (walled(e)) zip_end(w, e, false);
}

// ref: ftPk_SpecialAirHiStart1_Coll (ftPikachu_GetBool, ftCommon_HandleTeleportCollisions)
static void airhi_start1_coll(World *w, Entity *e)
{
    MV_I(e, MV_HI_AIRTIME)++;
    Vec2 v = { SELF(e).x, SELF(e).y };
    f32 lim = DEG2RAD * (90.0F + (f32)DA(w, e, xA0));
    if (air_landed_ledge(w, e)) {
        bool land = (f32)MV_I(e, MV_HI_AIRTIME) >= DA(w, e, x88) || !melee_platform_pass(w, e);
        if (land) {
            if (angle_xy(e->coll.floor_normal, v) > lim) {
                melee_land_from_air(w, e);
                zip_end(w, e, false);
                return;
            }
            // ftPk_SpecialHi_ChangeMotion_Unk03: on along the floor
            melee_land_from_air(w, e);
            change(w, e, MS_HISTART1, MF_HIMOVE_COLL, X(e)->anim_frame, 0.0F);
            floor_streak(w, e);
            return;
        }
    }
    if (melee_cliff_catch(w, e)) return;
    u32 env = X(e)->env_flags;
    if ((env & (MELEE_COLLIDE_CEIL_PUSH | MELEE_COLLIDE_CEIL_HUG)) && angle_xy(e->coll.ceil_normal, v) > lim) zip_end(w, e, true);
    if ((env & MELEE_COLLIDE_LWALL_MASK) && angle_xy(e->coll.lwall_normal, v) > lim) zip_end(w, e, true);
    if ((env & MELEE_COLLIDE_RWALL_MASK) && angle_xy(e->coll.rwall_normal, v) > lim) zip_end(w, e, true);
}

// ref: ftPk_SpecialHiEnd_Anim / ftPk_SpecialAirHiEnd_Anim: cmd_vars[0] is the second zip's window
static void hi_end_anim(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) == 1) {
        if (second_zip(w, e)) {
            CMD_VAR(e, 0) = 0;
            MV_I(e, MV_HI_SECOND) = 1;
            ground_zip(w, e);
            return;
        }
        CMD_VAR(e, 0) = 2;
        return;
    }
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}
static void airhi_end_anim(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) == 1) {
        if (second_zip(w, e)) {
            CMD_VAR(e, 0) = 0;
            MV_I(e, MV_HI_SECOND) = 1;
            air_zip(w, e);
        } else {
            CMD_VAR(e, 0) = 2;
        }
    } else if (!melee_anim_remaining(e)) {
        melee_fallspecial_enter(w, e, 1, 0, true, DA(w, e, xAC), DA(w, e, xB0));   // ftCo_80096900
    }
}
static void hi_end_phys(World *w, Entity *e)
{
    if (CMD_VAR(e, 0)) melee_phys_ground_friction(w, e);
}
static void airhi_end_phys(World *w, Entity *e)
{
    if (CMD_VAR(e, 0)) {
        melee_fall_basic(w, e);
        clamp_self_x(e, DA(w, e, x9C) * ATTR(w, e, air_drift_max));
    } else {
        SELF(e).y -= SELF(e).y / 9.0F;
        melee_self_deaccel(e, ATTR(w, e, aerial_friction));   // ftCommon_CalcSelfAccel_DeaccelAir
    }
}
static void hi_end_coll(World *w, Entity *e)
{
    Diamond box = height_box(w, e);
    if (melee_env_ground_box(w, e, MELEE_GROUND_RUN_OFF, &box)) return;
    melee_to_air_all_jumps(w, e);   // ftPk_SpecialHi_ChangeMotion_Unk04
    change(w, e, MS_AIRHIEND, MF_HIMOVE_COLL, X(e)->anim_frame, 1.0F);
}
static void airhi_end_coll(World *w, Entity *e)
{
    Diamond box = height_box(w, e);
    X(e)->coll_facing = (s8)e->posture.facing;   // ft_8008239C(gobj, facing_dir, box)
    if (melee_env_air_box(w, e, X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE_SET, true, &box))
        melee_landingfallspecial_enter(w, e, false, DA(w, e, xB0));
    else
        melee_cliff_catch(w, e);
}

// =====================================================================================================
// Thunder (down B, ref: ftpikachuspeciallw.c, itpikachuthunder.c)
// =====================================================================================================

// itPikachuthunder_ItemVars in MeleeItem.vars
typedef struct Bolt {
    s32 index;              // x0: its place in the chain (0 the bottom)
    s32 stopped;            // x4
    s32 delay;              // x8
    f32 len;                // xC (x10, the next length, is a local here)
    f32 shrink_frames;      // x14
    f32 scale;              // x18
    Vec3 vel;               // x1C
    f32 stop_y;             // x28.y: where the segment below stopped
    EntityHandle next;      // x34: the segment above
    EntityHandle owner;     // x38
    Vec3 prev;              // the item's collision last position (CollData.last_pos)
} Bolt;
_Static_assert(sizeof(Bolt) <= sizeof(((MeleeItem *)0)->vars), "Bolt too big");
static Bolt *BOLT(Entity *it) { return (Bolt *)melee_item(it)->vars; }
static f32 bolt_attr(const World *w, const Entity *it, u32 off, f32 def)   // itPikachuthunderAttributes
{
    const u8 *a = melee_item_special(w, it);
    return a ? be_f32(a + off) : def;
}

// ref: ftpikachuspeciallw.c:ftPk_SpecialLw_CheckProperty — the owner's move word's x2071 nibble. Pikachu's
// and Pichu's own states have none (false); for the common states we answer true (see the divergence
// melee.pikachu.thunder-property): the bolt then leaves the owner's motion vars alone.
static bool owner_busy(const Entity *o) { return o->sm.id < MS_COUNT; }

static Entity *bolt_owner(World *w, Entity *it)
{
    Entity *o = BOLT(it)->owner >= 0 ? world_entity(w, BOLT(it)->owner) : NULL;
    return o && o->kind == SM_KIND_FIGHTER ? o : NULL;
}

// ref: ftpikachuspeciallw.c:ftPk_SpecialLw_SetState_Unk0 (mv x4 = 3: Loop0 ends)
static void lw_bolt_gone(Entity *o) { MV_I(o, MV_LW_STATE) = 3; }

// The bolt's ItemStateTable (it_803F70C8) maps its states to the article's descriptions: state 0 has none
// (no script, no animation), states 1 and 2 both play description 0 (its hitbox). melee_item_set_state
// takes state i's description to be description i, so these go through here.
// ref: item.c:Item_80268E5C (it_802B2080: state 0; it_802B211C: state 1, ITEM_ANIM_UPDATE)
static void bolt_state(World *w, Entity *it, s32 msid)
{
    melee_item_set_state(w, it, 0);   // description 0: its script (the hitbox) starts
    if (msid == 0) {
        hitbox_clear_all(&it->hit);   // anim_id -1: HSD_JObjRemoveAnimAll, no script
        for (int i = 0; i < SM_SCRIPT_THREADS; i++) memset(&it->scripts[i], 0, sizeof it->scripts[i]);
    }
    melee_item(it)->msid = msid;
}

// ref: itpikachuthunder.c:it_802B22B8 — a segment stops (shrinks away) and lets the one above stop where it is
static void bolt_stop(World *w, Entity *it)
{
    (void)w;
    // Item_80268E5C(gobj, 2, ITEM_UNK_0x1 | ITEM_HIT_PRESERVE): the same description, its script not
    // restarted (no ITEM_ANIM_UPDATE), the hitboxes kept; the animation frame starts again
    melee_item(it)->msid = 2;
    melee_item(it)->anim_frame = 0.0F;
    Bolt *b = BOLT(it);
    it->art.life = b->shrink_frames;
    b->stopped = 1;
    Entity *up = item_of(w, b->next);
    if (up) {
        BOLT(up)->stop_y = it->posture.pos.y;
        BOLT(up)->stopped = 1;
    }
}

// ref: itpikachuthunder.c:it_802B1DF8 — `count` segments at pos, each `delay` frames after the one below
static Entity *bolt_spawn(World *w, Entity *owner, Vec3 pos, Vec3 vel, s32 count, s32 delay, s32 kind)
{
    Entity *first = NULL, *prev = NULL;
    s32 d = 0;
    for (s32 i = 0; i < count; i++) {
        MeleeItemSpawn s = { kind, owner, pos, -1.0F, -1, false };
        Entity *it = melee_item_spawn(w, &s);
        if (i == 0) first = it;
        if (it) {
            if (prev) BOLT(prev)->next = entity_handle(w, it);
            Bolt *b = BOLT(it);
            memset(b, 0, sizeof *b);
            f32 len = bolt_attr(w, it, 0x4, 40.0F);
            b->index = i;
            b->owner = entity_handle(w, owner);
            b->delay = d;
            b->shrink_frames = sm_absf(len / vel.y);
            b->vel = vel;
            b->next = -1;
            b->len = len;
            b->scale = 1.0F;
            b->prev = it->posture.pos;
            bolt_state(w, it, 0);   // it_802B2080
            melee_item_set_lifetime(w, it, bolt_attr(w, it, 0x0, 60.0F));
        }
        prev = it;
        d += delay;
    }
    return first;
}

// ref: itPikachuthunder_UnkMotion0_Anim: waiting its turn
static bool bolt_anim0(World *w, Entity *it)
{
    Bolt *b = BOLT(it);
    if (b->delay <= 0) {
        bolt_state(w, it, 1);   // it_802B211C
        melee_item_set_lifetime(w, it, bolt_attr(w, it, 0x0, 60.0F));
        it->kin.ch[KIN_SELF] = b->vel;
    } else {
        b->delay--;
    }
    return false;
}

static bool bolt_anim1(World *w, Entity *it)
{
    (void)w;
    it->art.life -= 1.0F;
    return it->art.life <= 0.0F;
}

// The segment's ECB bottom (ItemAttr x20) crossing a floor stands for it_8026DA70 (the item's
// mpColl_800471F8 against floors)
static bool bolt_ground(World *w, Entity *it)
{
    const MeleeArticle *ar = melee_item_article(w, it);
    const u8 *ia = ar && ar->common ? data_ptr(world_data(w, SM_GAME_MELEE), ar->common) : NULL;
    f32 bottom = ia ? ItemAttr_x20_bottom(ia) : 0.0F;
    Bolt *b = BOLT(it);
    Vec2 a = { b->prev.x, b->prev.y - bottom }, c = { it->posture.pos.x, it->posture.pos.y - bottom }, q, n;
    s32 line = -1;
    b->prev = it->posture.pos;
    if (!map_cross(w, a, c, &q, &n, &line)) return false;
    return world_stage(w)->lines[line].kind == SM_LINE_FLOOR;
}

// ref: itPikachuthunder_UnkMotion1_Coll
static bool bolt_coll1(World *w, Entity *it)
{
    Bolt *b = BOLT(it);
    if (b->index == 0) {
        if (bolt_ground(w, it)) {
            bolt_stop(w, it);   // (it_80272AC4: the spark, presentation)
            Entity *o = bolt_owner(w, it);
            if (o && !owner_busy(o)) {
                // ftPk_SpecialLw_80127608: the quake and the rumble (the rumble is not simulated)
                melee_gfx_quake(w, o, MELEE_QK_SMALL);
            }
        }
    } else {
        b->prev = it->posture.pos;
        if (b->stopped && it->posture.pos.y <= b->stop_y) bolt_stop(w, it);
    }
    return false;
}

// ref: itpikachuthunder.c:pika_scale
static f32 pika_scale(f32 a, f32 b)
{
    f32 f = (10000.0F * a) / b;
    return (f32)(s32)(f + 1.0F) / 10000.0F;
}

// ref: itPikachuthunder_UnkMotion2_Anim: the segment shrinks from the top
static bool bolt_anim2(World *w, Entity *it)
{
    Bolt *b = BOLT(it);
    it->art.life -= 1.0F;
    if (it->art.life <= 0.0F) return true;
    f32 next = b->len + b->vel.y;   // x10
    if (next > 0.0F) {
        b->scale = pika_scale(next, bolt_attr(w, it, 0x4, 40.0F));
        if (b->scale <= 0.0F) b->scale = 0.01F;
        // it_80275594(gobj, 0, scale): hitbox 0's size by the shrink
        Hitbox *hb = &it->hit.hb[0];
        if (hb->state != SM_HB_OFF) hb->radius *= pika_scale(next, b->len);
        b->len = next;
    }
    melee_item(it)->scale.y = b->scale;   // HSD_JObjSetScaleY
    return false;
}

// ref: it_2725_Logic39_Destroyed: the bottom segment gone ends the owner's wait
static void bolt_destroyed(World *w, Entity *it)
{
    Entity *o = bolt_owner(w, it);
    if (BOLT(it)->index == 0 && o && !owner_busy(o)) lw_bolt_gone(o);
}

// The chain's segments share their victims (Item.xAC4_ignoreItemID, itcoll.c:it_8026FAC4): a segment that
// hit someone has the others take the same record
static bool bolt_dmg_dealt(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    if (m->victim < 0) return false;
    EntityHandle owner = BOLT(it)->owner;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o == it || !melee_is_item(o) || o->art.kind != it->art.kind || BOLT(o)->owner != owner) continue;
        for (int k = 0; k < SM_HITBOXES; k++) {
            const HitRecord *r = hitbox_record(&it->hit.hb[k], (s8)m->victim);
            if (!r) continue;
            hitbox_record_group(&o->hit, it->hit.hb[k].group, (s8)m->victim, r->flags, 0, SM_HIT_RECORDS);
        }
    }
    return false;
}

static bool keep(World *w, Entity *it) { (void)w, (void)it; return false; }

static const MeleeItemState kBoltStates[] = {
    { bolt_anim0, NULL, NULL },
    { bolt_anim1, NULL, bolt_coll1 },
    { bolt_anim2, NULL, NULL },
};
#define BOLT_DEF(k, nm)                                                                                           \
    { .kind = k, .name = nm, .states = kBoltStates, .nstates = 3, .dmg_dealt = bolt_dmg_dealt, .clanked = keep,      \
      .absorbed = keep, .hit_shield = keep, .destroyed = bolt_destroyed, .load_states = 1,                       \
      .art_flags = SM_ARTF_PIERCE }
static const MeleeItemDef kPikachuBolt = BOLT_DEF(IT_PIKACHU_THUNDER, "pikachu_thunder");
static const MeleeItemDef kPichuBolt = BOLT_DEF(IT_PICHU_THUNDER, "pichu_thunder");

// --- the fighter's states -----------------------------------------------------------------------------

static Entity *lw_bolt(World *w, Entity *e)
{
    s32 h = MV_I(e, MV_LW_BOLT) - 1;
    return item_of(w, h);
}

// ref: ftPk_SpecialLw_Enter / ftPk_SpecialAirLw_Enter
static void lw_enter(World *w, Entity *e, s32 msid)
{
    CMD_VAR(e, 0) = 0;
    H(e)->throw_flags = 0;
    MV_I(e, MV_LW_STATE) = 1;
    MV_I(e, MV_LW_BOLT) = 0;
    change(w, e, msid, MF_NONE, 0.0F, 1.0F);
    melee_anim_step(w, e);
}
static void special_lw(World *w, Entity *e) { lw_enter(w, e, MS_LWSTART); }
static void special_air_lw(World *w, Entity *e) { lw_enter(w, e, MS_AIRLWSTART); }

// ref: ftPk_SpecialLw_SpawnEffect (accessory4_cb): the script's throw flag calls the bolt
static void lw_spawn(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (!(h->throw_flags & 1) || MV_I(e, MV_LW_BOLT)) return;   // ftCheckThrowB0
    h->throw_flags &= ~1;
    Vec3 pos = e->posture.pos;
    pos.y += DA(w, e, xD0);
    // efSync_Spawn(1219 = 0x4C3, gobj, &ef_pos) is not drawn: Dolphin shows nothing at pos + xCC (claim melee.gfx.pikachu-thunder-1219)
    Entity *b = bolt_spawn(w, e, pos, v3(0.0F, DA(w, e, xC0), 0.0F), DA(w, e, xD4), DA(w, e, xD8), (s32)DA(w, e, xDC));
    MV_I(e, MV_LW_BOLT) = b ? entity_handle(w, b) + 1 : 0;
}

// ref: ftPk_SpecialLw_8012765C — the bottom segment within xC4 across and xC8 up of Pikachu (and still falling)
static bool lw_touched(World *w, Entity *e)
{
    if (!MV_I(e, MV_LW_STATE)) return false;
    Entity *b = lw_bolt(w, e);
    if (!b) return false;
    Vec3 p = b->posture.pos;   // it_802B1FE8: its bottom
    p.y += -bolt_attr(w, b, 0x8, 20.0F) * BOLT(b)->scale;
    if (!(sm_absf(e->posture.pos.x - p.x) < sm_absf(DA(w, e, xC4)))) return false;
    f32 dy = sm_absf(e->posture.pos.y + sm_absf(DA(w, e, xBC)) - p.y);
    if (dy < DA(w, e, xC8) && !BOLT(b)->stopped) {
        bolt_stop(w, b);   // it_802B1FC8
        return true;
    }
    return false;
}

static void lw_loop_callbacks(Entity *e)
{
    H(e)->throw_flags = 0;
    H(e)->cb_take_dmg = CB_LW_DAMAGED;
    H(e)->cb_accessory4 = CB_LW_SPAWN;
}

static void lw_start_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    change(w, e, MS_LWLOOP0, MF_SKIP_RUMBLE, 0.0F, 1.0F);
    lw_loop_callbacks(e);
}
static void airlw_start_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    change(w, e, MS_AIRLWLOOP0, MF_SKIP_RUMBLE, 0.0F, 1.0F);
    lw_loop_callbacks(e);
}

static void lw_loop0_tick(World *w, Entity *e, bool air)
{
    if (MV_I(e, MV_LW_STATE) == 3 || CMD_VAR(e, 0)) {
        H(e)->cb_take_dmg = MCB_NONE;
        change(w, e, air ? MS_AIRLWEND : MS_LWEND, MF_NONE, 0.0F, 1.0F);
        return;
    }
    if (lw_touched(w, e)) {
        change(w, e, air ? MS_AIRLWLOOP1 : MS_LWLOOP1, MF_NONE, 0.0F, 1.0F);
        CMD_VAR(e, 0) = 0;
        H(e)->cb_take_dmg = MCB_NONE;
        melee_gfx_joint(w, e, 0x4C0, MEK_ATTACH, melee_part_joint(w, e, FTPART_TOPN), v3(0, 0, 0), 0.0F, 0.0F,
                        MEF_DESTROY_ON_CHANGE);   // efAsync_Spawn(1216, TopN): the bolt's burst on the fighter
        if (air) SELF(e).y = DA(w, e, xB4);
    }
}
static void lw_loop0_anim(World *w, Entity *e) { lw_loop0_tick(w, e, false); }
static void airlw_loop0_anim(World *w, Entity *e) { lw_loop0_tick(w, e, true); }

static void lw_loop1_anim(World *w, Entity *e)
{
    if (!CMD_VAR(e, 0)) return;
    H(e)->cb_take_dmg = MCB_NONE;
    change(w, e, MS_LWEND, MF_NONE, 0.0F, 1.0F);
}
static void airlw_loop1_anim(World *w, Entity *e)
{
    if (!CMD_VAR(e, 0)) return;
    H(e)->cb_take_dmg = MCB_NONE;
    change(w, e, MS_AIRLWEND, MF_NONE, 0.0F, 1.0F);
}

static void lw_end_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}
static void airlw_end_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}

static void airlw_loop1_phys(World *w, Entity *e)
{
    melee_fall_step(e, DA(w, e, xB8), ATTR(w, e, terminal_velocity));
    melee_self_deaccel_quick_air(w, e);
}

// The ground/air switches (ref: ftPk_SpecialLw_ChangeMotion_Unk00..07)
static void lw_to_air(World *w, Entity *e, s32 msid, u32 mf, bool loop0)
{
    melee_ground_to_air(w, e, msid, mf);
    if (loop0) {
        H(e)->cb_take_dmg = CB_LW_DAMAGED;
        H(e)->cb_accessory4 = CB_LW_SPAWN;
    }
    clamp_self_x(e, ATTR(w, e, air_drift_max));   // ftCommon_ClampAirDrift
}
static void lw_to_ground(World *w, Entity *e, s32 msid, u32 mf, bool loop0)
{
    melee_air_to_ground(w, e, msid, mf);
    if (loop0) {
        H(e)->cb_take_dmg = CB_LW_DAMAGED;
        H(e)->cb_accessory4 = CB_LW_SPAWN;
    }
}
static void lw_start_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) lw_to_air(w, e, MS_AIRLWSTART, MF_LW_COLL, false);
}
static void lw_loop0_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) lw_to_air(w, e, MS_AIRLWLOOP0, MF_LWHITRUMBLE_COLL, true);
}
static void lw_loop1_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) lw_to_air(w, e, MS_AIRLWLOOP1, MF_LWHIT_COLL, false);
}
static void lw_end_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) lw_to_air(w, e, MS_AIRLWEND, MF_LW_COLL, false);
}
static void airlw_start_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) lw_to_ground(w, e, MS_LWSTART, MF_LW_COLL, false);
}
static void airlw_loop0_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) lw_to_ground(w, e, MS_LWLOOP0, MF_LWHITRUMBLE_COLL, true);
}
static void airlw_loop1_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) lw_to_ground(w, e, MS_LWLOOP1, MF_LWHIT_COLL, false);
}
static void airlw_end_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) lw_to_ground(w, e, MS_LWEND, MF_LW_COLL, false);
}

// =====================================================================================================
// the row
// =====================================================================================================

static void callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    switch (id) {
    case CB_S_INIT: s_init(w, e); break;
    case CB_S_HIT: s_hit(w, e); break;
    case CB_LW_DAMAGED: MV_I(e, MV_LW_STATE) = 0; break;   // ftPk_SpecialLw_SetState_Unk1
    case CB_LW_SPAWN: lw_spawn(w, e); break;
    case CB_S_FX0: s_spawn_fx(w, e, 0x4BE); break;
    case CB_S_FX1: s_spawn_fx(w, e, 0x4BF); break;
    default: break;
    }
}

#define ST(id, sm, name, move, anim_, iasa_, phys_, coll_) \
    [(id) - MS_COUNT] = { { name, id, -1, anim_, iasa_, phys_, coll_ }, sm, move }
static void nop(World *w, Entity *e) { (void)w, (void)e; }
static const MeleeStateDef kStates[MS_SELFCOUNT] = {
    ST(MS_N, SM_N, "SpecialN", MOVE_N, n_anim, NULL, melee_phys_ground_friction, n_coll),
    ST(MS_AIRN, SM_AIRN, "SpecialAirN", MOVE_N, airn_anim, NULL, melee_phys_air, airn_coll),
    ST(MS_SSTART, SM_SSTART, "SpecialSStart", MOVE_S, s_start_anim, NULL, s_start_phys, s_start_coll),
    ST(MS_SHOLD, SM_SHOLD, "SpecialSHold", MOVE_S, s_hold_anim, s_hold_iasa, melee_phys_ground_friction, s_hold_coll),
    ST(MS_S1, SM_S1, "SpecialS1", MOVE_S, nop, NULL, nop, nop),
    ST(MS_SEND, SM_SEND, "SpecialSEnd", MOVE_S, s_end_anim, NULL, s_end_phys, s_end_coll),
    ST(MS_S0, SM_S0, "SpecialS0", MOVE_S, s0_anim, NULL, melee_phys_ground_friction, s0_coll),
    ST(MS_AIRSSTART, SM_AIRSSTART, "SpecialAirSStart", MOVE_S, airs_start_anim, NULL, airs_start_phys, airs_start_coll),
    ST(MS_AIRSHOLD, SM_AIRSHOLD, "SpecialAirSHold", MOVE_S, airs_hold_anim, airs_hold_iasa, melee_phys_air_hitstun,
       airs_hold_coll),
    ST(MS_AIRS1, SM_S1, "SpecialAirS1", MOVE_S, airs1_anim, NULL, airs1_phys, airs1_coll),
    ST(MS_AIRSEND, SM_AIRSEND, "SpecialAirSEnd", MOVE_S, airs_end_anim, NULL, airs_end_phys, airs_end_coll),
    ST(MS_AIRS0, SM_AIRS, "SpecialAirS0", MOVE_S, airs0_anim, NULL, melee_phys_air_hitstun, airs0_coll),
    ST(MS_HISTART0, SM_HISTART0, "SpecialHiStart0", MOVE_HI, hi_start0_anim, NULL, melee_phys_ground_friction,
       hi_start0_coll),
    ST(MS_HISTART1, SM_HISTART1, "SpecialHiStart1", MOVE_HI, hi_start1_anim, NULL, hi_start1_phys, hi_start1_coll),
    ST(MS_HIEND, SM_HIEND, "SpecialHiEnd", MOVE_HI, hi_end_anim, NULL, hi_end_phys, hi_end_coll),
    ST(MS_AIRHISTART0, SM_AIRHISTART0, "SpecialAirHiStart0", MOVE_HI, airhi_start0_anim, NULL, airhi_start0_phys,
       airhi_start0_coll),
    ST(MS_AIRHISTART1, SM_AIRHISTART1, "SpecialAirHiStart1", MOVE_HI, airhi_start1_anim, NULL, airhi_start1_phys,
       airhi_start1_coll),
    ST(MS_AIRHIEND, SM_AIRHIEND, "SpecialAirHiEnd", MOVE_HI, airhi_end_anim, NULL, airhi_end_phys, airhi_end_coll),
    ST(MS_LWSTART, SM_LWSTART, "SpecialLwStart", MOVE_LW, lw_start_anim, NULL, melee_phys_ground_friction, lw_start_coll),
    ST(MS_LWLOOP0, SM_LWLOOP0, "SpecialLwLoop0", MOVE_LW, lw_loop0_anim, NULL, melee_phys_ground_friction, lw_loop0_coll),
    ST(MS_LWLOOP1, SM_LWLOOP1, "SpecialLwLoop1", MOVE_LW, lw_loop1_anim, NULL, melee_phys_ground_friction, lw_loop1_coll),
    ST(MS_LWEND, SM_LWEND, "SpecialLwEnd", MOVE_LW, lw_end_anim, NULL, melee_phys_ground_friction, lw_end_coll),
    ST(MS_AIRLWSTART, SM_AIRLWSTART, "SpecialAirLwStart", MOVE_LW, airlw_start_anim, NULL, melee_phys_air_hitstun,
       airlw_start_coll),
    ST(MS_AIRLWLOOP0, SM_AIRLWLOOP0, "SpecialAirLwLoop0", MOVE_LW, airlw_loop0_anim, NULL, melee_phys_air_hitstun,
       airlw_loop0_coll),
    ST(MS_AIRLWLOOP1, SM_AIRLWLOOP1, "SpecialAirLwLoop1", MOVE_LW, airlw_loop1_anim, NULL, airlw_loop1_phys,
       airlw_loop1_coll),
    ST(MS_AIRLWEND, SM_AIRLWEND, "SpecialAirLwEnd", MOVE_LW, airlw_end_anim, NULL, melee_phys_air_hitstun, airlw_end_coll),
};

// ftPk_Init_OnLoad / ftPc_Init_OnLoad: items[0] the Thunder (xDC), [1] the jolt's ball (x14), [2] its arc (x18)
static const MeleeItemDef *const kPikachuItems[] = { &kPikachuBolt, &kPikachuBall, &kPikachuArc };
static const MeleeItemDef *const kPichuItems[] = { &kPichuBolt, &kPichuBall, &kPichuArc };

#define ROW(items_)                                                                                       \
    {                                                                                                     \
        .special_n = special_n, .special_s = special_s, .special_hi = special_hi, .special_lw = special_lw,   \
        .special_air_n = special_air_n, .special_air_s = special_air_s, .special_air_hi = special_air_hi,     \
        .special_air_lw = special_air_lw, .states = kStates, .nstates = MS_SELFCOUNT, .callback = callback,  \
        .items = items_, .nitems = 3,                                                                     \
    }
const MeleeSpecials kMeleeSpecialsPikachu = ROW(kPikachuItems);
const MeleeSpecials kMeleeSpecialsPichu = ROW(kPichuItems);

// =====================================================================================================
// Kirby's Pikachu and Pichu copies (ref: ftKirby/ftkirbyspecialpikachu.c): the Thunder Jolt above under his motion ids and
// animations (ftKb_SM_PkSpecialN ..), his item kinds (It_Kind_Kirby_PikachuTJolt_Ground ..) and the hat's attributes
// =====================================================================================================
#define KB_PK_ST(id, sm, name, move, anim_, phys_, coll_) { { name, id, -1, anim_, NULL, phys_, coll_ }, sm, move }
const MeleeStateDef kMeleeKbPikachuStates[4] = {
    KB_PK_ST(429, 364, "PkSpecialN", 32, n_anim, melee_phys_ground_friction, n_coll),
    KB_PK_ST(430, 365, "PkSpecialAirN", 32, airn_anim, melee_phys_air, airn_coll),
    KB_PK_ST(526, 461, "PcSpecialN", 43, n_anim, melee_phys_ground_friction, n_coll),
    KB_PK_ST(527, 462, "PcSpecialAirN", 43, airn_anim, melee_phys_air, airn_coll),
};
#undef KB_PK_ST
const MeleeItemDef kMeleeKbPikachuBall = BALL_DEF(IT_KIRBY_PIKACHUTJOLT_GROUND, "kirby_pikachu_tjolt_ground");
const MeleeItemDef kMeleeKbPikachuArc = ARC_DEF(IT_KIRBY_PIKACHUTJOLT_AIR, "kirby_pikachu_tjolt_air");
const MeleeItemDef kMeleeKbPichuBall = BALL_DEF(IT_KIRBY_PICHUTJOLT_GROUND, "kirby_pichu_tjolt_ground");
const MeleeItemDef kMeleeKbPichuArc = ARC_DEF(IT_KIRBY_PICHUTJOLT_AIR, "kirby_pichu_tjolt_air");
void melee_kb_pikachu_enter(World *w, Entity *e) { special_n(w, e); }
void melee_kb_pikachu_enter_air(World *w, Entity *e) { special_air_n(w, e); }
