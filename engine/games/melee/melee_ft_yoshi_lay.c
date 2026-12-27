// melee_ft_yoshi_lay.c — Yoshi's Egg Lay (neutral B, ref: melee src/melee/ft/kinds/ftYoshi/ftyoshispecialn.c) and the
// fighter it lays in an egg (ftCommon/ftCo_CaptureYoshi.c, ftCo_YoshiEgg.c): the tongue's catch hitboxes (the script's), the
// fighter pulled in on the tongue's tip (CaptureYoshi, pinned to Yoshi's TransN2), swallowed (hidden) and laid as an egg it
// has to mash out of (YoshiEgg: the egg's hurtbox, its grab timer). An item the tongue catches (ftYs_SpecialS_8012DF18,
// ityoshitongue.c, ityoshiegglay.c: eaten, an egg without a fighter) is not simulated: an item's hurtbox is never caught
// here (divergence melee.yoshi.eat-item). The egg's model and its growth, the tongue's effects and the sounds are
// presentation.
#include "melee_effect.h"
#include "melee_ft_yoshi.h"
#include "melee_sound.h"

#define X YS_X
#define H YS_H
#define IN YS_IN
#define FACING YS_FACING
#define SELF YS_SELF
#define DA YS_DA
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)

// ftCo_MS_* / ftCo_SM_* of the fighter in the egg (ref: ftCommon/forward.h; ftmotionstates.c)
enum { CO_MS_CAPTUREYOSHI = 276, CO_MS_YOSHIEGG = 277, CO_SM_CAPTUREPULLEDLW = 254, CO_SM_YOSHIEGG = 277 };
// mv.co.yoshiegg (fp+0x2340): x0 Yoshi (an entity handle + 1), x4 the mash this frame, x8 the frames the mash slows the
// animation for, xC / x10 / x14 the growth of the egg (presentation), x18 / x24 the scales
enum { MV_E_YOSHI = 0x0, MV_E_MASHED = 0x4, MV_E_SLOW = 0x8 };
// ftYoshiAttributes (the egg's, read from Yoshi's data by the fighter in the egg: gFtDataList[Ft_Kind_Yoshi]->ext_attr)
enum {
    A_E_BEHAVIOR = 0x18, A_E_GROW = 0x1C, A_E_GROW_FRAMES = 0x20, A_E_TIMER = 0x24, A_E_DECAY = 0x28, A_E_MASH = 0x2C,
    A_E_SLOW_FRAMES = 0x30, A_E_SLOW_RATE = 0x34, A_E_INTANGIBLE = 0x38, A_E_BREAK_VEL = 0x3C, A_E_HIT_RATIO = 0x44,
    A_E_VEL_X = 0x10, A_E_VEL_Y = 0x14,
};
// the Egg Lay's motion flags (ref: ftyoshispecialn.c, ftYoshi/forward.h)
#define MF_L_0 ((1u << 1) | (1u << 4) | (1u << 19))                    // motion_flags0: KeepGfx, SkipModel, Unk19
#define MF_L_1 (MF_L_0 | (1u << 7) | (1u << 12))                       // motion_flags1: + SkipMatAnim, SkipColAnim
#define MF_L_COLL (MF_GROUND_AIR_COLL | MF_KEEP_GFX | MF_SKIP_MODEL)   // ftYs_MF_SpecialN_Coll
#define MF_L_COLL_HIT (MF_L_COLL | MF_SKIP_HIT)

// Kirby with Yoshi's hat (ref: ftKirby/ftkirbyspecialyoshi.c) lays eggs with the same code under his own motion ids
// (ftKb_MS_YsSpecialN1 .. 413..422: N1, the fighter's catch NCapture1_0, its swallow NCapture2_0, the air start AirNCapture2,
// the air catch AirNCapture1_0 and swallow AirN2_0; the item states 415, 417, 420, 422 are the eaten item's, not simulated)
// and his own attributes (specialn_ys_*: Yoshi's x10..x44 at +0x39C); the fighter he catches goes through the common states
// of his own (CaptureKirbyYoshi 331, KirbyYoshiEgg 332: ftkirbycaptureyoshi.c, ftkirbyyoshiegg.c), which read his attributes
static bool kb_ys(const World *w, const Entity *e) { return melee_char(w, e)->base.kind == MELEE_FT_KIRBY; }
enum { CO_MS_CAPTUREKIRBYYOSHI = 331, CO_MS_KIRBYYOSHIEGG = 332, CO_SM_KIRBYYOSHIEGG = CO_SM_YOSHIEGG + 17 };
static s32 yms(const World *w, const Entity *e, s32 ms)
{
    if (!kb_ys(w, e)) return ms;
    switch (ms) {
    case YS_MS_N1: return 413;        // ftKb_MS_YsSpecialN1
    case YS_MS_N1_0: return 414;      // YsSpecialNCapture1_0
    case YS_MS_N2_0: return 416;      // YsSpecialNCapture2_0
    case YS_MS_AIRN1_0: return 418;   // YsSpecialAirNCapture2
    case YS_MS_AIRN1_1: return 419;   // YsSpecialAirNCapture1_0
    case YS_MS_AIRN2_0: return 421;   // YsSpecialAirN2_0
    default: return ms;
    }
}
// the egg's attributes of the one who laid it: Yoshi's, or Kirby's specialn_ys_* block
static f32 lay_attr(World *w, const Entity *y, s32 off) { return be_f32(melee_special_attr(w, y) + (kb_ys(w, y) ? 0x39C : 0) + off); }
static s32 lay_attri(World *w, const Entity *y, s32 off) { return be_s32(melee_special_attr(w, y) + (kb_ys(w, y) ? 0x39C : 0) + off); }
static bool egg_state(s32 ms) { return ms == CO_MS_YOSHIEGG || ms == CO_MS_KIRBYYOSHIEGG; }

static void change(World *w, Entity *e, s32 msid) { melee_change_motion(w, e, yms(w, e, msid), MF_NONE, 0.0F, 1.0F, 0.0F); }

static Entity *victim_of(World *w, Entity *e)
{
    s32 v = H(e)->victim;
    return (v >= 0 && v < w->nentities) ? &w->entities[v] : NULL;
}

// ref: ftCommon_8007E2D0(fp, 4, grab_cb, unk_cb, grabbed_cb): catch boxes search, for the fighters whose bit 4 is set
static void lay_catch_setup(Entity *e, bool air)
{
    MeleeHit *h = H(e);
    h->grab_enabled = 1;
    h->catch_mask = 4;
    h->cb_grab = air ? MCB_YS_LAY_GRAB_AIR : MCB_YS_LAY_GRAB;
    h->cb_grabbed = MCB_YS_LAY_GRABBED;
}

// ref: ftYs_SpecialN_Enter / ftYs_SpecialAirN_Enter
static void lay_enter_common(World *w, Entity *e, s32 msid, bool air)
{
    CMD_VAR(e, 0) = 0;
    change(w, e, msid);
    melee_anim_step(w, e);   // ftAnim_8006EBA4
    lay_catch_setup(e, air);
}
void ys_lay_enter(World *w, Entity *e) { lay_enter_common(w, e, YS_MS_N1, false); }
void ys_lay_air_enter(World *w, Entity *e) { lay_enter_common(w, e, YS_MS_AIRN1_0, true); }

// ref: fn_8012CF7C / fn_8012D0A0 (grab_cb): the tongue got a fighter; N1_0 / AirN1_1 from the frame it was on
static void lay_grabbed(World *w, Entity *e, bool air)
{
    MeleeHit *h = H(e);
    melee_change_motion(w, e, yms(w, e, air ? YS_MS_AIRN1_1 : YS_MS_N1_0), MF_L_1, X(e)->anim_frame, 1.0F, 0.0F);
    h->no_cape_turn = 1;       // x2222_b2
    h->capture_mask = 0x1FF;   // ftCommon_8007E2F4
    melee_stop_velocities(e);  // ftCommon_8007E2FC
}

// ref: ftCo_CaptureYoshi.c:ftCo_800BBB8C (grabbed_cb): the fighter is on the tongue's tip, pinned to Yoshi's TransN2
static void captured(World *w, Entity *y, Entity *v)
{
    MeleeHit *h = H(v);
    melee_take_dmg_cb(w, v);   // ftCo_ReleaseItemAndVictim: ftCommon_8007DB58 (its take_dmg_cb); no item or fighter held here
    h->hitlag_partner = h->victim = entity_index(w, y);
    h->holding = 0;
    h->x221B_b7 = 0;
    v->posture.facing = -y->posture.facing;
    melee_pin_xrotn(w, v);   // ftCo_800DB368
    melee_change_motion(w, v, kb_ys(w, y) ? CO_MS_CAPTUREKIRBYYOSHI : CO_MS_CAPTUREYOSHI, MF_NONE, 0.0F, 1.0F, 0.0F);   // (Kirby's: fn_8010A930)
    h->cb_accessory1 = MCB_THROWN_ACC;   // ftCo_800DB464: our position is XRotN's
    melee_to_air(v);                     // ftCommon_8007D5D4
    h->capture_mask = 0x1FF;
    melee_anim_step(w, v);
    melee_stop_velocities(v);
}

// --- Yoshi's states ----------------------------------------------------------------------------------------

static void wait_end(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
}
static void fall_end(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);   // ftCo_Fall_Enter
}

// ref: changeMotionState (ftyoshispecialn.c): the script's cmd var 0 with the fighter still held goes on to the swallow
static void to_swallow(World *w, Entity *e, s32 msid)
{
    if (CMD_VAR(e, 0) == 0 || !victim_of(w, e)) return;
    CMD_VAR(e, 0) = 0;
    CMD_VAR(e, 1) = 0;
    melee_change_motion(w, e, yms(w, e, msid), MF_L_0, 0.0F, 1.0F, 0.0F);
    H(e)->capture_mask = 0x1FF;   // ftCommon_8007E2F4
}
static void n1_0_anim(World *w, Entity *e) { to_swallow(w, e, YS_MS_N2_0); }
static void airn1_1_anim(World *w, Entity *e) { to_swallow(w, e, YS_MS_AIRN2_0); }

// the fighter in the egg (ref: ftCo_YoshiEgg.c:ftCo_800BBED4): Yoshi throws it out of the swallow and it is an egg
static void egg_enter(World *w, Entity *v, Entity *y);

// ref: ftyoshispecialn.c:inlineA1 (SpecialN2_0 / SpecialAirN2_0 Anim): the script's var 1 hides the swallowed fighter, var 0
// lays it as an egg
static void n2_0_anim_x(World *w, Entity *e, bool air)
{
    MeleeHit *h = H(e);
    Entity *v = victim_of(w, e);
    if (v && !entity_peer(v, e)) {
        // another game's fighter (sm_xhit.h): the boundary hides it in the mouth and its own game lays it in its own egg
        if (CMD_VAR(e, 1) != 0) {
            xg_hold_hide(w, v, true);
            CMD_VAR(e, 1) = 0;
        }
        if (CMD_VAR(e, 0) != 0) {
            h->capture_mask = 0;
            melee_xg_lay(w, e, v);
            CMD_VAR(e, 0) = 0;
        }
        v = NULL;
    }
    if (CMD_VAR(e, 1) != 0 && v) {
        X(v)->invisible = 1;   // ftCo_800BBC88: invisible,
        melee_body_set(v, 2);  // ftColl_8007B62C(gobj, 2)
        CMD_VAR(e, 1) = 0;
    }
    if (CMD_VAR(e, 0) != 0 && v) {
        h->capture_mask = 0;                    // ftCommon_8007E2F4(fp, 0)
        melee_throw_release(w, e, v, false);    // ftCo_800DE2CC: the throw's 5% (its knockback is not used: no launch)
        egg_enter(w, v, e);                     // ftCo_800BBED4
        CMD_VAR(e, 0) = 0;
    }
    if (!melee_anim_remaining(e)) {
        if (air) melee_fall_enter(w, e);
        else melee_wait_enter(w, e, 0.0F);
    }
}
static void n2_0_anim(World *w, Entity *e) { n2_0_anim_x(w, e, false); }
static void airn2_0_anim(World *w, Entity *e) { n2_0_anim_x(w, e, true); }

// collision: leaving the floor / landing, with the move's callbacks again
static void catch_air(Entity *e) { lay_catch_setup(e, true); }
static void catch_ground(Entity *e) { lay_catch_setup(e, false); }

static void n1_coll(World *w, Entity *e)   // fn_8012D128
{
    if (ys_ground_run_off(w, e)) return;
    melee_ground_to_air(w, e, yms(w, e, YS_MS_AIRN1_0), MF_L_COLL_HIT);
    catch_air(e);
}
static void airn1_0_coll(World *w, Entity *e)   // fn_8012D1AC
{
    if (!ys_air_landed(w, e)) return;
    melee_air_to_ground(w, e, yms(w, e, YS_MS_N1), MF_L_COLL_HIT);
    catch_ground(e);
}
static void n1_0_coll(World *w, Entity *e)   // fn_8012D298
{
    if (!ys_ground_run_off(w, e)) melee_ground_to_air(w, e, yms(w, e, YS_MS_AIRN1_1), MF_L_COLL);
}
static void airn1_1_coll(World *w, Entity *e)   // fn_8012D360
{
    if (ys_air_landed(w, e)) melee_air_to_ground(w, e, yms(w, e, YS_MS_N1_0), MF_L_COLL);
}
static void n2_0_coll(World *w, Entity *e)   // fn_8012D428
{
    if (!ys_ground_run_off(w, e)) melee_ground_to_air(w, e, yms(w, e, YS_MS_AIRN2_0), MF_L_COLL);
}
static void airn2_0_coll(World *w, Entity *e)   // fn_8012D4F0
{
    if (ys_air_landed(w, e)) melee_air_to_ground(w, e, yms(w, e, YS_MS_N2_0), MF_L_COLL);
}

static void lay_callback_x(World *w, Entity *e, u32 id, Entity *other)
{
    switch (id) {
    case MCB_YS_LAY_GRAB: lay_grabbed(w, e, false); break;
    case MCB_YS_LAY_GRAB_AIR: lay_grabbed(w, e, true); break;
    case MCB_YS_LAY_GRABBED: if (other) captured(w, e, other); break;
    default: break;
    }
}

// --- the fighter in the egg -----------------------------------------------------------------------------

// An egg another game's Yoshi laid (melee_xg_egg): MV_E_YOSHI holds this mark, and the egg's numbers are Melee Yoshi's own
// ftYoshiAttributes x10 .. x44 (the ones his eggs read, as gFtDataList[Ft_Kind_Yoshi] gives them; claim melee.yoshi.xg-egg-attrs), whose
// data a match without a Melee Yoshi has not loaded
#define XG_EGG_MARK (-1)
static f32 xg_egg_attr(s32 off)
{
    switch (off) {
    case A_E_VEL_X: return 0.68F;
    case A_E_VEL_Y: return 2.2F;
    case A_E_BEHAVIOR: return 0.5F;
    case A_E_GROW: return 0.45F;
    case A_E_GROW_FRAMES: return 20.0F;
    case A_E_TIMER: return 200.0F;
    case A_E_DECAY: return 1.0F;
    case A_E_MASH: return 14.0F;
    case A_E_SLOW_FRAMES: return 10.0F;
    case A_E_SLOW_RATE: return 2.0F;
    case A_E_INTANGIBLE: return 14.0F;   // (an int in the data)
    case A_E_BREAK_VEL: return 0.0F;
    case A_E_BREAK_VEL + 4: return 2.4F;
    case A_E_HIT_RATIO: return 2.0F;
    default: return 0.0F;
    }
}
static bool xg_laid(const Entity *v) { return MV_I((Entity *)v, MV_E_YOSHI) == XG_EGG_MARK; }

static const u8 *yoshi_attr(World *w, const Entity *v)
{
    if (xg_laid(v)) return NULL;
    Entity *y = ys_fighter_ref(w, MV_I((Entity *)v, MV_E_YOSHI));
    return y ? melee_special_attr(w, y) + (kb_ys(w, y) ? 0x39C : 0) : NULL;   // (Kirby's: ftKb_SpecialNYs_801092DC ..)
}
#define YA(w, v, off) (yoshi_attr((w), (v)) ? be_f32(yoshi_attr((w), (v)) + (off)) : xg_laid(v) ? xg_egg_attr(off) : 0.0F)
// the egg's numbers of the one who laid it (y), or Melee Yoshi's for another game's (y NULL)
static f32 egg_attr(World *w, const Entity *y, s32 off) { return y ? lay_attr(w, y, off) : xg_egg_attr(off); }

// ref: ftCo_YoshiEgg.c:ftCo_800BBED4 (with ftCo_800BBC88's hiding done by Yoshi's swallow). y NULL: another game's Yoshi, facing `facing`
static void egg_enter_x(World *w, Entity *v, Entity *y, s8 facing)
{
    MeleeHit *h = H(v);
    const s32 held_anim = X(v)->anim_id;
    const f32 held_frame = X(v)->anim_frame;
    if (v->situation == SM_GROUND) melee_to_air(v);   // ftCommon_8007D5D4
    melee_change_motion_src(w, v, y && kb_ys(w, y) ? CO_MS_KIRBYYOSHIEGG : CO_MS_YOSHIEGG, 1u << 6, 0.0F, 1.0F, 0.0F, y);   // (ftKb_SpecialNYs_8010AC78)
    X(v)->invisible = y != NULL;   // (another game's: no egg model of Melee Yoshi's to draw it in, the fighter is shown)
    if (!y) {
        // (YoshiEgg's animation is Yoshi's file's, played on the fighter he lays: with none, the pose it was held in stays, at rest)
        const MeleeChar *c = melee_char(w, v);
        s32 a = X(v)->anim_id;
        if (a < 0 || a >= (s32)c->nactions || (!c->actions[a].clip && !c->actions[a].clip_parts)) {
            X(v)->anim_id = held_anim;
            X(v)->anim_frame = held_frame;
            melee_set_anim_rate(v, 0.0F);
        }
    }
    h->capture_mask = 0x1FF;
    // the egg's hurtbox: every capsule intangible, the first the egg on TransN (co_attrs.xBC: a, b, scale)
    melee_hurt_set_all(v, 2);
    melee_hurt_init(v, 0, melee_part_joint(w, v, FTPART_TRANSN), 1, false,
                    v3(ATTR(w, v, xBC_x4_x), ATTR(w, v, xBC_x4_y), ATTR(w, v, xBC_x4_z)),
                    v3(ATTR(w, v, xBC_x10_x), ATTR(w, v, xBC_x10_y), ATTR(w, v, xBC_x10_z)), ATTR(w, v, xBC_x1C));
    // ftYs_SpecialN_SetupItemVel(yoshi): flung from Yoshi along his back
    SELF(v) = v3(-(f32)facing * egg_attr(w, y, A_E_VEL_X), egg_attr(w, y, A_E_VEL_Y), 0.0F);
    v->posture.facing = facing;
    h->dmg_scale = egg_attr(w, y, A_E_BEHAVIOR);   // dmg.x182c_behavior: the damage the egg takes
    MV_F(v, MV_E_SLOW) = 0.0F;                   // mv.ca.specialhi.vel.y
    MV_I(v, MV_E_YOSHI) = y ? ys_ref_of(w, y) : XG_EGG_MARK;
    h->cb_take_dmg2 = MCB_YOSHI_EGG_HIT;         // take_dmg_2_cb: ftCo_800BC3D0
    melee_grab_init(v, egg_attr(w, y, A_E_TIMER));  // ftCommon_InitGrab(fp, 0, x24)
    // x10 the growth's frames, x14 the frames left (its stale mv value is the frames: the first call counts 19), xC the share of
    // the scale it starts without; x18 the fighter's scale before
    MV_F(v, 0xC) = egg_attr(w, y, A_E_GROW);
    MV_F(v, 0x10) = egg_attr(w, y, A_E_GROW_FRAMES);
    MV_F(v, 0x14) = egg_attr(w, y, A_E_GROW_FRAMES);
    *(Vec3 *)&v->sm.vars[0x18] = v->pose.bone[0].s;
    h->cb_accessory4 = MCB_YOSHI_EGG_ACC;
}
static void egg_enter(World *w, Entity *v, Entity *y) { egg_enter_x(w, v, y, y->posture.facing); }
void melee_ys_egg_enter_xg(World *w, Entity *v, s8 facing) { egg_enter_x(w, v, NULL, facing); }

// ref: ftCo_YoshiEgg.c:ftCo_800BBCC0 (accessory4_cb): the egg grows from the smaller of its scale; the fighter's body, and the
// hurtbox on it, grow with it
void melee_yoshiegg_acc(World *w, Entity *v)
{
    (void)w;
    if (MV_F(v, 0x14) <= 0.0F) {
        v->pose.bone[0].s = *(Vec3 *)&v->sm.vars[0x18];   // Fighter_UpdateModelScale
        H(v)->cb_accessory4 = MCB_NONE;
        return;
    }
    MV_F(v, 0x14) -= 1.0F;
    f32 t0 = (MV_F(v, 0x10) - MV_F(v, 0x14)) / MV_F(v, 0x10);
    t0 *= MV_F(v, 0xC);
    f32 t1 = (1.0F - MV_F(v, 0xC)) + t0;
    Vec3 s0 = *(Vec3 *)&v->sm.vars[0x18];
    v->pose.bone[0].s = v3(t1 * s0.x, t1 * s0.y, t1 * s0.z);
}

// ref: ftCo_YoshiEgg_Anim: the egg's timer runs down, the mash cuts it, it breaks out at 0
static void egg_anim(World *w, Entity *v)
{
    MeleeHit *h = H(v);
    h->grab_timer -= YA(w, v, A_E_DECAY);
    MV_I(v, MV_E_MASHED) = melee_grab_mash(w, v, YA(w, v, A_E_MASH)) ? 1 : 0;
    if (h->grab_timer <= 0.0F) {
        // ftCo_YoshiEgg's break: flung up by x3C, off the floor, intangible x38 frames, falling; the sound 280088 and the
        // shell's shards on the fighter's TopN (efAsync_Spawn(.., 4, 1231, parts[TopN], &its co_attrs.xBC))
        melee_sfx_play(w, v, 280088, 127, 64);
        ys_egg_shell_break(w, v, 0, ATTR(w, v, xBC_size));
        Entity *y = xg_laid(v) ? NULL : ys_fighter_ref(w, MV_I(v, MV_E_YOSHI));
        s32 frames = y ? lay_attri(w, y, A_E_INTANGIBLE) : xg_laid(v) ? (s32)xg_egg_attr(A_E_INTANGIBLE) : 0;
        f32 bx = y ? lay_attr(w, y, A_E_BREAK_VEL) : xg_laid(v) ? xg_egg_attr(A_E_BREAK_VEL) : 0.0F;
        f32 by = y ? lay_attr(w, y, A_E_BREAK_VEL + 4) : xg_laid(v) ? xg_egg_attr(A_E_BREAK_VEL + 4) : 0.0F;
        SELF(v) = v3(bx, by, 0.0F);     // ftYs_SpecialN_8012CD88
        melee_to_air(v);                // ftCommon_8007D5D4
        melee_body_timed_intangible(v, frames);   // ftColl_8007B760
        // ftCo_Fall_Enter_YoshiEgg: Fall with Ft_MF_Unk06 and no blend
        melee_change_motion(w, v, MS_FALL, 1u << 6, 0.0F, 1.0F, -1.0F);
        MV_I(v, 0) = 20;   // mv.co.fall.smid = ftCo_SM_Fall
        MV_F(v, 4) = 0.0F;
        return;
    }
    if (MV_I(v, MV_E_SLOW) != 0) {
        MV_I(v, MV_E_SLOW) -= 1;
        if (MV_I(v, MV_E_SLOW) <= 0 && !MV_I(v, MV_E_MASHED)) {
            melee_set_anim_rate(v, 1.0F);
            MV_I(v, MV_E_SLOW) = 0;
        }
    }
    if (MV_I(v, MV_E_SLOW) <= 0 && MV_I(v, MV_E_MASHED)) {
        MV_I(v, MV_E_SLOW) = (s32)YA(w, v, A_E_SLOW_FRAMES);
        melee_set_anim_rate(v, YA(w, v, A_E_SLOW_RATE));
    }
}
static void egg_phys(World *w, Entity *v)
{
    if (v->situation == SM_GROUND) melee_phys_ground_friction(w, v);   // ft_80084F3C
    else melee_phys_air(w, v);                                         // ft_80084DB0
}
static void egg_coll(World *w, Entity *v)
{
    if (v->situation == SM_GROUND) {
        if (!ys_ground_run_off(w, v)) melee_to_air(v);   // ft_8008403C(gobj, ftCo_800BC3AC)
    } else if (ys_air_landed(w, v)) {
        melee_land_from_air(w, v);                       // ft_80082C74(gobj, ftCo_800BC388): ftCommon_8007D7FC
    }
}

// ref: ftCo_YoshiEgg.c:ftCo_800BC3D0 (take_dmg_2_cb): a hit takes timer (the damage the egg took, over Yoshi's ratio), and
// the egg stays (x1828 = 4: no reaction)
void melee_yoshiegg_hit(World *w, Entity *v)
{
    MeleeHit *h = H(v);
    f32 ratio = YA(w, v, A_E_HIT_RATIO) / YA(w, v, A_E_BEHAVIOR);   // ftYs_SpecialN_8012CDB4: x44 / x18
    h->grab_timer = -(h->percent_temp * ratio - h->grab_timer);
    h->x1828 = 4;
}

void ys_lay_callback(World *w, Entity *e, u32 id, Entity *other) { lay_callback_x(w, e, id, other); }

// --- across games (sm_xhit.h; crossgame.md §24.6) ---------------------------------------------------------------
// The tongue catches another game's fighter as its own (Fighter_procGrabColl's grab_cb, rules_grab): Yoshi goes on to N1_0 /
// AirN1_1, the fighter takes its own game's captured pose (xg_capture) and the boundary carries it on the tongue's tip (TransN2,
// melee_xg_hold_point) with no grab timer (the swallow and the lay end the hold), hides it at the swallow and hands it to its
// own game's egg at the lay (n2_0_anim_x, melee_xg_lay)
bool melee_ys_lay_grab(u8 cb_grab) { return cb_grab == MCB_YS_LAY_GRAB || cb_grab == MCB_YS_LAY_GRAB_AIR; }

bool melee_ys_lay_holding(const World *w, const Entity *e)
{
    s32 s = e->sm.id;
    return s == yms(w, e, YS_MS_N1_0) || s == yms(w, e, YS_MS_AIRN1_1) || s == yms(w, e, YS_MS_N2_0) || s == yms(w, e, YS_MS_AIRN2_0);
}

void melee_ys_lay_grab_xg(World *w, Entity *e, Entity *v)
{
    lay_grabbed(w, e, H(e)->cb_grab == MCB_YS_LAY_GRAB_AIR);
    if (v) xg_hold_carry(w, v, false);
}

// Kirby's Egg Lay states (the fighter's: 413, 414, 416, 418, 419, 421; ftKb_SM_* 352.., FtMoveId_KbSpecialNYs 34, the swallows 18)
#define KST(ms, name, sm, mv, a, p, c) { { name, ms, -1, a, NULL, p, c }, sm, mv }
const MeleeStateDef kMeleeKbYoshiStates[6] = {
    KST(413, "YsSpecialN1", 352, 34, wait_end, melee_phys_ground_friction, n1_coll),
    KST(414, "YsSpecialNCapture1_0", 353, 34, n1_0_anim, melee_phys_ground_friction, n1_0_coll),
    KST(416, "YsSpecialNCapture2_0", 354, 18, n2_0_anim, melee_phys_ground_friction, n2_0_coll),
    KST(418, "YsSpecialAirNCapture2", 355, 34, fall_end, melee_phys_air_hitstun, airn1_0_coll),
    KST(419, "YsSpecialAirNCapture1_0", 356, 34, airn1_1_anim, melee_phys_air_hitstun, airn1_1_coll),
    KST(421, "YsSpecialAirN2_0", 357, 34, airn2_0_anim, melee_phys_air_hitstun, airn2_0_coll),
};
#undef KST
// ref: ftKb_SpecialNYs_8010941C / 801094FC
void melee_kb_ys_enter(World *w, Entity *e) { ys_lay_enter(w, e); }
void melee_kb_ys_enter_air(World *w, Entity *e) { ys_lay_air_enter(w, e); }

#define STM(ms, name, sm, a, p, c) [(ms) - MS_COUNT] = { { name, ms, -1, a, NULL, p, c }, sm, YS_MOVE_N }
static const MeleeStateDef kLayStates[YS_MS_SELFCOUNT] = {
    STM(YS_MS_N1, "SpecialN1", YS_SM_N1, wait_end, melee_phys_ground_friction, n1_coll),
    STM(YS_MS_N1_0, "SpecialN1_0", YS_SM_N1_0, n1_0_anim, melee_phys_ground_friction, n1_0_coll),
    STM(YS_MS_N2_0, "SpecialN2_0", YS_SM_N2_1, n2_0_anim, melee_phys_ground_friction, n2_0_coll),
    STM(YS_MS_AIRN1_0, "SpecialAirN1_0", YS_SM_AIRN1_0, fall_end, melee_phys_air_hitstun, airn1_0_coll),
    STM(YS_MS_AIRN1_1, "SpecialAirN1_1", YS_SM_AIRN1_1, airn1_1_anim, melee_phys_air_hitstun, airn1_1_coll),
    STM(YS_MS_AIRN2_0, "SpecialAirN2_0", YS_SM_AIRN2, airn2_0_anim, melee_phys_air_hitstun, airn2_0_coll),
};
#undef STM

const MeleeStateDef *ys_lay_state_def(s32 msid)
{
    if (msid < YS_MS_N1 || msid > YS_MS_AIRN2_1) return NULL;
    const MeleeStateDef *d = &kLayStates[msid - MS_COUNT];
    return d->base.name ? d : NULL;
}

// the common states of the fighter in the egg
const MeleeStateDef *ys_yoshiegg_state_def(s32 msid)
{
    static const MeleeStateDef kCapture = { { "CaptureYoshi", CO_MS_CAPTUREYOSHI, -1, NULL, NULL, NULL, NULL },
                                            CO_SM_CAPTUREPULLEDLW, MOVE_DEFAULT };
    static const MeleeStateDef kEgg = { { "YoshiEgg", CO_MS_YOSHIEGG, -1, egg_anim, NULL, egg_phys, egg_coll },
                                        CO_SM_YOSHIEGG, MOVE_DEFAULT };
    // Kirby's (ftCo_CaptureKirbyYoshi_*, ftCo_KirbyYoshiEgg_*: the same code on his attributes)
    static const MeleeStateDef kKbCapture = { { "CaptureKirbyYoshi", CO_MS_CAPTUREKIRBYYOSHI, -1, NULL, NULL, NULL, NULL },
                                              CO_SM_CAPTUREPULLEDLW, MOVE_DEFAULT };
    static const MeleeStateDef kKbEgg = { { "KirbyYoshiEgg", CO_MS_KIRBYYOSHIEGG, -1, egg_anim, NULL, egg_phys, egg_coll },
                                          CO_SM_KIRBYYOSHIEGG, MOVE_DEFAULT };
    switch (msid) {
    case CO_MS_CAPTUREYOSHI: return &kCapture;
    case CO_MS_YOSHIEGG: return &kEgg;
    case CO_MS_CAPTUREKIRBYYOSHI: return &kKbCapture;
    case CO_MS_KIRBYYOSHIEGG: return &kKbEgg;
    default: return NULL;
    }
}

// The egg a fighter in YoshiEgg is drawn in (presentation; the accessory model ftYs_SpecialN_8012CDD4 = Yoshi's ftData.x48_items[3],
// a bare joint tree): its joint address, the fighter's TransN joint it hangs from, and its scale (xBC.size times the growth of
// ftCo_800BBCC0, read off the fighter's own TopN scale). False when `v` is in no egg. Kirby's egg (`kirby`; `joint` 0) is the
// model of his Yoshi hat file (ftKb_SpecialNYs_801093A0: hat_dynamics[0], hung the same way by ftKb_SpecialNYs_8010AC78), which
// the renderer loads itself (melee_kb_hat_model_load, MELEE_KB_HAT_EGG).
bool melee_yoshiegg_view(const World *w, const Entity *v, DataAddr *joint, s32 *part, f32 *scale, bool *kirby)
{
    if (v->kind != SM_KIND_FIGHTER || v->game != SM_GAME_MELEE || !egg_state(v->sm.id) || xg_laid(v)) return false;   // (another game's: no egg model)
    const Entity *y = ys_fighter_ref((World *)w, MV_I((Entity *)v, MV_E_YOSHI));
    if (!y) return false;
    *kirby = kb_ys(w, y);
    *joint = 0;
    if (!*kirby) {
        const MeleeChar *yc = melee_char(w, y);
        if (!yc->items_tab) return false;
        const DataArena *a = world_data(w, SM_GAME_MELEE);
        *joint = be_u32(data_ptr(a, yc->items_tab + 12));
        if (!*joint) return false;
    }
    *part = melee_part_joint(w, v, FTPART_TRANSN);
    f32 s0 = ((const Vec3 *)&v->sm.vars[0x18])->x;
    f32 g = s0 != 0.0F ? v->pose.bone[0].s.x / s0 : 1.0F;
    *scale = ATTR(w, v, xBC_size) * g;
    return *part >= 0;
}
