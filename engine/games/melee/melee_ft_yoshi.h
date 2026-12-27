// melee_ft_yoshi.h — what Yoshi's files share (melee_ft_yoshi.c: the row, Egg Throw, Yoshi Bomb;
// melee_ft_yoshi_roll.c: Egg Roll; melee_ft_yoshi_lay.c: Egg Lay and the fighter in the egg;
// melee_ft_yoshi_guard.c: the egg shield). Ref: melee src/melee/ft/kinds/ftYoshi.
#pragma once
#include "melee_env.h"
#include "melee_hit.h"
#include "melee_item.h"
#include "melee_math.h"
#include "melee_specials.h"

#define YS_X(e) melee_ext(e)
#define YS_H(e) (&melee_ext(e)->h)
#define YS_IN(e) (&melee_ext(e)->in)
#define YS_LSX(e) (YS_IN(e)->lstick[0][0])
#define YS_FACING(e) ((f32)(e)->posture.facing)
#define YS_SELF(e) ((e)->kin.ch[KIN_SELF])
#define YS_PAD_B (1u << 9)
// ftYoshiAttributes / ftYs_DatAttrs (ref: ftYoshi/types.h) read by offset
#define YS_DA(w, e, off) be_f32(melee_special_attr((w), (e)) + (off))
#define YS_DAI(w, e, off) be_s32(melee_special_attr((w), (e)) + (off))

// ftYs_MS_* from ftCo_MS_Count (341); ftYs_SM_* from ftCo_SM_Count (295)
enum {
    YS_MS_GUARDON0 = MS_COUNT, YS_MS_GUARDHOLD, YS_MS_GUARDOFF, YS_MS_GUARDDAMAGE, YS_MS_GUARDON1,
    YS_MS_N1, YS_MS_N1_0, YS_MS_N1_1, YS_MS_N2_0, YS_MS_N2_1,
    YS_MS_AIRN1_0, YS_MS_AIRN1_1, YS_MS_AIRN1_2, YS_MS_AIRN2_0, YS_MS_AIRN2_1,
    YS_MS_SSTART_0, YS_MS_SLOOP_0, YS_MS_SLOOP_1, YS_MS_SEND,
    YS_MS_AIRSSTART_1, YS_MS_AIRSLOOP_2, YS_MS_AIRSLOOP_3, YS_MS_AIRSLANDING,
    YS_MS_HI, YS_MS_AIRHI, YS_MS_LW, YS_MS_LWLANDING, YS_MS_AIRLW,
    YS_MS_COUNT, YS_MS_SELFCOUNT = YS_MS_COUNT - MS_COUNT,
};
enum {
    YS_SM_N1 = 295, YS_SM_N1_0, YS_SM_N2_1, YS_SM_AIRN1_0, YS_SM_AIRN1_1, YS_SM_AIRN2, YS_SM_SSTART, YS_SM_SLOOP_0,
    YS_SM_SLOOP_1, YS_SM_SEND, YS_SM_AIRSSTART, YS_SM_AIRSLOOP_0, YS_SM_AIRSLOOP_1, YS_SM_AIRSEND, YS_SM_HI, YS_SM_AIRHI,
    YS_SM_LW, YS_SM_LWLANDING, YS_SM_AIRLW,
};
enum { YS_MOVE_N = 18, YS_MOVE_S = 19, YS_MOVE_HI = 20, YS_MOVE_LW = 21 };   // FtMoveId
// ItemKind (ref: it/forward.h)
enum { IT_YOSHI_EGGTHROW = 86, IT_YOSHI_EGGLAY = 87, IT_YOSHI_STAR = 88 };
// The fighter's own callback ids (MeleeHit.cb_*, MeleeSpecials.callback)
enum {
    MCB_YS_EGG = MCB_SPECIAL + 0,        // accessory4_cb: fn_8012E110 (the egg in the hand, its throw)
    MCB_YS_DROP_EGG = MCB_SPECIAL + 1,   // take_dmg_cb / death2_cb: ftYs_Init_8012BA8C
    MCB_YS_STARS = MCB_SPECIAL + 2,      // accessory4_cb: fn_8012E644 (the landing's stars)
    MCB_YS_ROLL_TAKE = MCB_SPECIAL + 3,  // take_dmg_cb: fn_8012EDE8 (the roll ends: restore)
    MCB_YS_ROLL_DEAL = MCB_SPECIAL + 4,  // deal_dmg_cb: fn_8012EFF4 (the roll hit something)
    MCB_YS_LAY_GRAB = MCB_SPECIAL + 5,   // grab_cb (ground): fn_8012CF7C (the tongue got a fighter)
    MCB_YS_LAY_GRAB_AIR = MCB_SPECIAL + 6,
    MCB_YS_LAY_GRABBED = MCB_SPECIAL + 7,    // grabbed_cb of the fighter the tongue got: ftCo_800BBB8C (CaptureYoshi)
    MCB_YS_EGG_ACC = MCB_SPECIAL + 8,        // accessory4_cb of the fighter in the egg: ftCo_800BBCC0 (the egg grows)
    MCB_YS_SHIELD_HITLAG = MCB_SPECIAL + 10, // the egg shield's hitlag callbacks
    MCB_YS_SHIELD_POST,
    MCB_YS_SHIELD_HIT,
};

// Fighter.u.ys (ref: ftYoshi/types.h) in sm.inst; the first 16 bytes are the death states' (melee_ft_koopa.c)
typedef struct YoshiVars {
    u32 _dead_state[4];
    Vec3 scale;        // x222C: TopN's scale before an Egg Roll squashes it
    s32 egg;           // x2238: the egg in his hand, an entity handle + 1 (0 none)
    u8 death_cb;       // death2_cb is ftYs_Init_8012BA8C (the egg in his hand dropped)
    u8 roll;           // death2_cb is the Egg Roll's restore
    u8 egg_shown;      // the Egg Roll's egg shell shows (ftParts_80074B0C(gobj, 0, 1)): presentation
    u8 shield_egg;     // the shield's egg shows (presentation)
    f32 shield_frame;  // the shield egg's material animation frame (presentation)
} YoshiVars;
_Static_assert(sizeof(YoshiVars) <= sizeof(((Entity *)0)->sm.inst), "YoshiVars");
static inline YoshiVars *ys_vars(Entity *e) { return (YoshiVars *)e->sm.inst; }
#define FV(e) ys_vars(e)

static inline Entity *ys_item_ref(World *w, s32 h)
{
    Entity *it = h ? world_entity(w, h - 1) : NULL;
    return it && it->kind == SM_KIND_ARTICLE ? it : NULL;
}
static inline Entity *ys_fighter_ref(World *w, s32 h)
{
    Entity *f = h ? world_entity(w, h - 1) : NULL;
    return f && f->kind == SM_KIND_FIGHTER ? f : NULL;
}
static inline s32 ys_ref_of(World *w, const Entity *e) { return e ? entity_handle(w, e) + 1 : 0; }

// ref: ftlib.c:ftLib_GetECBCenter
static inline Vec3 ys_ecb_centre(const Entity *e)
{
    Vec3 c = e->posture.pos;
    c.y += 0.5F * (e->coll.diamond.top + e->coll.diamond.bottom);
    return c;
}

// ref: ft_081B.c:ft_80082708 / ft_80081D0C
static inline bool ys_ground_run_off(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5); }
static inline bool ys_air_landed(World *w, Entity *e) { return melee_env_air(w, e, 0, true); }

// --- Egg Throw and Yoshi Bomb (melee_ft_yoshi.c) ----------------------------------------------------------
void ys_drop_egg(World *w, Entity *e);        // ftYs_Init_8012BA8C
void ys_egg_acc(World *w, Entity *e);         // fn_8012E110
void ys_make_stars(World *w, Entity *e);      // fn_8012E644
// The egg's shell breaking (efAsync_Spawn(gobj, .., EF_SPAWN_POS_PARAM, 1231 = 0x4CF, jobj, &scale)): the shards at the owner's
// `joint` (its world position when the presentation takes the request, as the game's deferred queue does), `scale` their size.
// Every egg break uses it: the roll's end and a hit in it, the egg shield's end and break, the egg a fighter is laid in, the
// thrown egg. Presentation only (an event).
void ys_egg_shell_break(World *w, const Entity *owner, s32 joint, f32 scale);
// ftYs_SpecialS_8012DF18: a fighter the tongue held an item with lets it go (items are not eaten here)

// --- Egg Roll (melee_ft_yoshi_roll.c) ---------------------------------------------------------------------
void ys_roll_enter(World *w, Entity *e);
void ys_roll_air_enter(World *w, Entity *e);
void ys_roll_callback(World *w, Entity *e, u32 id);
void ys_roll_restore(World *w, Entity *e);    // death2_cb (fn_8012EC7C)
const MeleeStateDef *ys_roll_state_def(s32 msid);   // the roll's states

// --- Egg Lay (melee_ft_yoshi_lay.c) -----------------------------------------------------------------------
void ys_lay_enter(World *w, Entity *e);
void ys_lay_air_enter(World *w, Entity *e);
void ys_lay_callback(World *w, Entity *e, u32 id, Entity *other);
const MeleeStateDef *ys_lay_state_def(s32 msid);
const MeleeStateDef *ys_yoshiegg_state_def(s32 msid);   // CaptureYoshi, YoshiEgg: the fighter in the egg

// --- the egg shield (melee_ft_yoshi_guard.c) --------------------------------------------------------------
const MeleeStateDef *ys_guard_state_def(s32 msid);
const MeleeStateDef *melee_yoshi_guard_state_def(s32 msid);    // melee_guard.c: GuardOn_0 .. GuardOn_1
const MeleeStateDef *melee_yoshi_escape_state_def(s32 msid);   // melee_guard.c: his rolls' end
