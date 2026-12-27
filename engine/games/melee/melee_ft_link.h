// melee_ft_link.h — what Link's and Young Link's files share (melee_ft_link.c: the fighter and his specials, the bow, boomerang
// and bomb; melee_ft_hookshot.c: the hookshot, the grab and the Z-air).
#pragma once
#include "melee_env.h"
#include "melee_item.h"
#include "melee_math.h"
#include "melee_specials.h"

#define X(e) melee_ext(e)
#define H(e) (&melee_ext(e)->h)
#define IN(e) (&melee_ext(e)->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define FACING(e) ((f32)(e)->posture.facing)
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define DA(w, e, f) ftLk_DatAttrs_##f(melee_special_attr((w), (e)))
#define PAD_B (1u << 9)
#define PAD_LR (1u << 31)

// ftLk_MS_* (ref: ftLink/forward.h) from ftCo_MS_Count; ftLk_SM_* from ftCo_SM_Count (295)
enum {
    LK_MS_ATTACKS42 = MS_COUNT, LK_MS_APPEALSR, LK_MS_APPEALSL, LK_MS_NSTART, LK_MS_NLOOP, LK_MS_NEND, LK_MS_AIRNSTART,
    LK_MS_AIRNLOOP, LK_MS_AIRNEND, LK_MS_S1, LK_MS_S2, LK_MS_S1EMPTY, LK_MS_AIRS1, LK_MS_AIRS2, LK_MS_AIRS1EMPTY,
    LK_MS_HI, LK_MS_AIRHI, LK_MS_LW, LK_MS_AIRLW, LK_MS_AIRCATCH, LK_MS_AIRCATCHHIT,
    LK_MS_SELFCOUNT = LK_MS_AIRCATCHHIT + 1 - MS_COUNT,
};
enum {
    LK_SM_ATTACKS42 = 295, LK_SM_NSTART, LK_SM_NLOOP, LK_SM_NEND, LK_SM_AIRNSTART, LK_SM_AIRNLOOP, LK_SM_AIRNEND,
    LK_SM_S1, LK_SM_S2, LK_SM_S1EMPTY, LK_SM_AIRS1, LK_SM_AIRS2, LK_SM_AIRS1EMPTY, LK_SM_HI, LK_SM_AIRHI, LK_SM_LW,
    LK_SM_AIRLW, LK_SM_AIRCATCH, LK_SM_AIRCATCHHIT,
};
enum { MOVE_SPECIALN = 18, MOVE_SPECIALS = 19, MOVE_SPECIALHI = 20, MOVE_SPECIALLW = 21 };
// ItemKind (ref: it/forward.h): the pair is (Link, Young Link)
enum {
    IT_LINK_BOMB = 58, IT_CLINK_BOMB = 59, IT_LINK_BOOMERANG = 60, IT_CLINK_BOOMERANG = 61, IT_LINK_HSHOT = 62,
    IT_CLINK_HSHOT = 63, IT_LINK_ARROW = 64, IT_CLINK_ARROW = 65, IT_LINK_BOW = 76, IT_CLINK_BOW = 77, IT_CLINK_MILK = 123,
};
// Fighter_Part numbers (ref: ft/forward.h)
enum { PART_L2NDNA = 24, PART_L3RDNA = 26, PART_LTHUMBNB = 31, PART_RTHUMBNB = 49 };
enum {
    MCB_LK_DMG = MCB_SPECIAL + 0,        // take_dmg_cb / death2_cb: ftLk_800EAF58
    MCB_LK_BOOM_DEATH = MCB_SPECIAL + 1, // death3_cb: ftLk_800EAF38
    MCB_LK_BOOM = MCB_SPECIAL + 2,       // accessory4_cb: ftlinkspecials.c onAccessory4
    MCB_LK_BOMB = MCB_SPECIAL + 3,       // accessory4_cb: ftlinkspeciallw.c spawnBomb
    MCB_LK_HI = MCB_SPECIAL + 4,         // accessory4_cb: ftlinkspecialhi.c onAccessory4
    MCB_LK_SMASH = MCB_SPECIAL + 5,      // x21EC: ftlinkspecials.c on21EC
    MCB_LK_SHIELD = MCB_SPECIAL + 6,     // shield_hit_cb: ftLk_800EB334 / ftCl_Init_80149114
};

// Fighter.u.lk (ref: ftLink/types.h ftLk_FighterVars) in sm.inst after the death states' 16 bytes: the item
// references are entity handles + 1 (0 none)
typedef struct LinkVars {
    s32 used_boomerang;
    s32 smash;          // x4: the boomerang is thrown at a smash input
    s32 boomerang;      // boomerang_gobj
    s32 hookshot;       // xC
    s32 arrow;          // arrow_gobj
    s32 bow;            // x14
    s32 milk;           // x18: Young Link's taunt milk (the item's handle + 1)
    u8 shield_part;     // Fighter.x5F4_arr[2].prev: 0 the Hylian shield is on his arm (it blocks), 1 on his back (an item is held)
    u8 used_tether;     // Fighter.used_tether (x2228_b6): the Z-air once per airtime
    u8 tip_valid;       // a chain has been made: parts[139].joint points at its tip joint
    u8 _pad;
    Vec3 tip;           // fp->parts[139].joint's translation: the chain's tip joint, which the fighter keeps pointing to after the chain is gone
} LinkVars;
_Static_assert(16 + sizeof(LinkVars) <= sizeof(((Entity *)0)->sm.inst), "LinkVars");
static inline LinkVars *FV(Entity *e) { return (LinkVars *)(e->sm.inst + 16); }

// mv.lk.specialn (ref: ftLink/types.h ftLk_MotionVars): x0 (the draw started, the charge), unk_timer
enum { MV_DRAWN = 0x0, MV_CHARGE = 0x4, MV_PARTS = 0x18 };

static inline Entity *item_ref(World *w, s32 h)
{
    Entity *it = h ? world_entity(w, h - 1) : NULL;
    return it && it->kind == SM_KIND_ARTICLE ? it : NULL;
}
static inline Entity *fighter_ref(World *w, s32 h)
{
    Entity *f = h ? world_entity(w, h - 1) : NULL;
    return f && f->kind == SM_KIND_FIGHTER ? f : NULL;
}
static inline s32 ref_of(World *w, const Entity *e) { return e ? entity_handle(w, e) + 1 : 0; }

// lb_8000B1CC on the fighter's part
static inline Vec3 part_point(const World *w, const Entity *e, s32 part)
{
    return melee_joint_point(w, e, melee_part_joint(w, e, part), v3(0.0F, 0.0F, 0.0F));
}

static inline void change(World *w, Entity *e, s32 msid, u32 mflags)
{
    melee_change_motion(w, e, msid, mflags, 0.0F, 1.0F, 0.0F);
}

static inline void clear_cmd_vars(Entity *e)   // Fighter_ClearCmdVars
{
    for (int i = 0; i < 4; i++) CMD_VAR(e, i) = 0;
}


// melee_ft_hookshot.c
extern const MeleeItemDef kMeleeLinkHookshot, kMeleeCLinkHookshot;
bool melee_hook_catch_anim(World *w, Entity *o);
s32 melee_hook_catch_pull(World *w, Entity *o);
bool melee_hook_pull_done(World *w, Entity *o);
void melee_hook_accessory(World *w, Entity *o, bool in_hitlag);
bool melee_hook_virtual_joint(const World *w, const Entity *o, s32 joint, Vec3 *pos);
bool melee_hook_zair_gate(World *w, Entity *o);
void melee_hook_destroy(World *w, Entity *o);
void melee_hook_on_ground_motion(World *w, Entity *o);
// AirCatch, AirCatchHit (msid LK_MS_AIRCATCH, LK_MS_AIRCATCHHIT)
void melee_hook_aircatch_anim(World *w, Entity *o);
void melee_hook_aircatch_phys(World *w, Entity *o);
void melee_hook_aircatch_coll(World *w, Entity *o);
void melee_hook_aircatchhit_phys(World *w, Entity *o);
void melee_hook_aircatchhit_coll(World *w, Entity *o);
