// melee_kirby.h — what Kirby's files share (melee_ft_kirby.c: the inhale, the swallow and the copy bookkeeping;
// melee_ft_kirby_copy.c: the copied neutral specials; melee_ft_kirby_hit.c: the held fighter's states).
//
// Kirby's own variables (ref: ftKirby/types.h ftKb_FighterVars, Fighter.u.kb at fp+222C..) live in Entity.sm.inst
// (KbVars) and MeleeExt.kind_vars (KbCopyVars): the copy abilities' own variables come and go with the hat.
#pragma once
#include <stddef.h>
#include <string.h>

#include "melee_specials.h"

// ftKb_MS_* (ref: ftKirby/forward.h): his own motion states follow ftCo_MS_Count (341)
enum {
    KB_MS_JUMPAERIALF1 = MS_COUNT,   // .. +4, then the five "Met" jumps (Captain, Sheik, the Ice Climbers, Samus hats)
    KB_MS_JUMPAERIALF1MET = MS_COUNT + 5,
    KB_MS_ATTACKDASH = 351, KB_MS_ATTACKDASHAIR,
    KB_MS_N = 353, KB_MS_NLOOP, KB_MS_NEND, KB_MS_NCAPTURE0, KB_MS_NCAPTURE1, KB_MS_EAT, KB_MS_EATWAIT, KB_MS_EATWALKSLOW,
    KB_MS_EATWALKMIDDLE, KB_MS_EATWALKFAST, KB_MS_EATTURN, KB_MS_EATJUMP1, KB_MS_EATJUMP2, KB_MS_EATLANDING,
    KB_MS_NDRINK0, KB_MS_NDRINK1, KB_MS_NSPIT0, KB_MS_NSPIT1,
    KB_MS_AIRN, KB_MS_AIRNLOOP, KB_MS_AIRNEND, KB_MS_AIRNCAPTURE0, KB_MS_AIRNCAPTURE1, KB_MS_EATAIR, KB_MS_EATFALL,
    KB_MS_AIRNDRINK0, KB_MS_AIRNDRINK1, KB_MS_AIRNSPIT0, KB_MS_AIRNSPIT1, KB_MS_EATTURNAIR,
    KB_MS_S = 383, KB_MS_AIRS,
    KB_MS_HI1 = 385, KB_MS_HI2, KB_MS_HI3, KB_MS_HI4, KB_MS_AIRHI1, KB_MS_AIRHI2, KB_MS_AIRHI3, KB_MS_AIRHI4,
    KB_MS_LW1 = 393, KB_MS_LW, KB_MS_LWEND, KB_MS_AIRLWSTART, KB_MS_AIRLW, KB_MS_AIRLWEND,
    KB_MS_COPY_FIRST = 399,          // MrSpecialN: the copied neutral specials
    KB_MS_COUNT = 544, KB_MS_SELFCOUNT = KB_MS_COUNT - MS_COUNT,
};

// ftCo_MS_* of the held fighter (ref: ftCommon/forward.h)
enum { CO_MS_CAPTUREKIRBY = 288, CO_MS_CAPTUREWAITKIRBY, CO_MS_THROWNKIRBYSTAR, CO_MS_THROWNCOPYSTAR, CO_MS_THROWNKIRBY };

// ItemKind of the copy abilities' projectiles (ref: melee src/melee/it/forward.h: It_Kind_Kirby_*)
enum {
    IT_KIRBY_CBEAM = 50, IT_KIRBY_HAMMER,
    IT_KIRBY_MARIOFIRE = 130, IT_KIRBY_DRMARIOVITAMIN, IT_KIRBY_LUIGIFIRE, IT_KIRBY_ICECLIMBERICE, IT_KIRBY_PEACHTOAD,
    IT_KIRBY_PEACHTOADSPORE, IT_KIRBY_FOXLASER, IT_KIRBY_FALCOLASER, IT_KIRBY_FOXBLASTER, IT_KIRBY_FALCOBLASTER,
    IT_KIRBY_LINKARROW, IT_KIRBY_CLINKARROW, IT_KIRBY_LINKBOW, IT_KIRBY_CLINKBOW, IT_KIRBY_MEWTWOSHADOWBALL,
    IT_KIRBY_NESSPKFLUSH, IT_KIRBY_NESSPKFLUSH_EXPLODE, IT_KIRBY_PIKACHUTJOLT_GROUND, IT_KIRBY_PIKACHUTJOLT_AIR,
    IT_KIRBY_PICHUTJOLT_GROUND, IT_KIRBY_PICHUTJOLT_AIR, IT_KIRBY_SAMUSCHARGE, IT_KIRBY_SEAKNEEDLETHROW,
    IT_KIRBY_SEAKNEEDLEHELD, IT_KIRBY_KOOPAFLAME, IT_KIRBY_GAMEWATCHCHEF, IT_KIRBY_GAMEWATCHCHEFPAN, IT_KIRBY_YOSHIEGGLAY,
};

// Fighter.u.kb in sm.inst
typedef struct KbVars {
    s32 hat;             // hat.kind (FighterKind; MELEE_FT_KIRBY: none)
    s32 victim_kind;     // xE0: the kind he is about to take (ftCo_800BD9E0)
    s32 loop_timer;      // xE4: frames the inhale lasts at least (ftKb_DatAttrs.jumpaerial_unk)
    u32 flags;           // KBF_*
    f32 walk_frames[3];  // xE8 / xEC / xF0: the three cycles of the walk with a mouthful
    s32 pill_prev, pill_prev2;   // x68 / x6C: the Megavitamin's last two colours
    s32 star_tick;       // the star the lost ability comes out as (ftKb_SpecialN_800F5D04, it_802ADA1C): the tick it was made + 1 (0: none), drawn only
    s32 hat_x4;          // hat.x4: the stone's last shape (ftKb_SpecialHi_800F346C draws the next from it)
    s32 ss_item;         // xA4: the Charge Shot in his hand (an entity handle + 1; 0 none)
    s32 ss_charge;       // xA8: the charge stored (0 .. specialn_ss_charge_time)
    f32 star_x, star_y;  // its spawn position (cur_pos + (0, specialn_ability_loss_star_x))
} KbVars;
enum {
    KBF_ITEM = 1u << 0,       // xF4_b0: the mouthful is an item
    KBF_SIDEB_USED = 1u << 1, // x64: the air Hammer is spent
    KBF_HAT_X8 = 1u << 2,     // hat.x8_b0: the copy ability is switched off (never set here)
    KBF_STAR_LEFT = 1u << 4,  // the star flies to the left
    KBF_HAMMER = 1u << 3,     // hat.x0: the Hammer item is in his hand (melee_kb_hammer_view)
};
_Static_assert(sizeof(KbVars) <= 64, "KbVars");
// The copy abilities' own variables (Fighter.u.kb: the ones only one hat uses), in MeleeExt.kind_vars past Fox's blaster bytes
// (melee_ft_fox.c's KV_*, 0..2). One hat's at a time: zeroed when an ability is taken or lost (melee_kb_set_hat / _lose_hat).
typedef struct KbCopyVars {
    union {
        struct { s32 swings; } dk;   // xBC: the Giant Punch's stored arm swings
        struct { s32 arrow, bow; } lk;   // x74, x78: the arrow on the string and the bow (entity handles + 1)
        struct { u8 air_used; } pe;      // xCC: the air Toad's rise is spent until he lands
        struct { f32 fuel_speed, fuel_scale; u32 streams; } kp;   // x84, x88: Fire Breath's fuel; the flame streams begun (Item_8026AE60)
        struct { Vec3 scale; } pr;       // x8C: the model's scale before Rollout squashes it
        struct { s32 held, charge; } mt; // x98, x9C: the Shadow Ball in his hand (an entity handle + 1) and its charge
        struct { s32 chef1, chef2; } gw; // xD4, xD8: Chef's last two sausage arcs
        struct { s32 ice, airn_used; f32 air_off; } pp;   // xC0, xC4, xC8: the Ice Shot's block, its hop spent, the spawn lowered after it
        struct { s32 flash; } ns;        // ns_flash_gobj: PK Flash's orb while it is his (an entity handle + 1)
        struct { s32 count, held; } sk; // xB4, xB8: the needles stored or charged, the held needles (a flag: presentation)
    };
} KbCopyVars;
#define KB_COPY_VARS_OFF 4
_Static_assert(sizeof(KbCopyVars) + KB_COPY_VARS_OFF <= sizeof(((MeleeExt *)0)->kind_vars), "KbCopyVars");
_Static_assert((offsetof(MeleeExt, kind_vars) + KB_COPY_VARS_OFF) % 4 == 0, "KbCopyVars alignment");
static inline void melee_kb_copy_vars_clear(Entity *e) { memset(melee_ext(e)->kind_vars + KB_COPY_VARS_OFF, 0, sizeof(KbCopyVars)); }
static inline KbCopyVars *melee_kb_copy_vars(Entity *e) { return (KbCopyVars *)(void *)(melee_ext(e)->kind_vars + KB_COPY_VARS_OFF); }
static inline KbVars *melee_kb_vars(Entity *e) { return (KbVars *)e->sm.inst; }
static inline const KbVars *melee_kb_cvars(const Entity *e) { return (const KbVars *)e->sm.inst; }

// Kirby's special attributes (ftKb_DatAttrs, ftData.x4)
#define KBA(w, k, field) ftKb_DatAttrs_##field(melee_special_attr((w), (k)))

// Kirby's articles: ftData.x48_items[0..3] (his own: the Cutter beam, the hammer), then the copy abilities' projectiles
// from his hat files (ftKb_SpecialN_800F16D0: it_8026B3F8 on the hat file's root words, registered as Kirby's own item
// kinds): the row's items[MELEE_KB_OWN_ITEMS + i] is kKbCopyItems[i]
#define MELEE_KB_OWN_ITEMS 4
typedef struct KbCopyItem {
    const char *file, *root;   // "PlKbCpMr.dat", "ftDataKirbyCopyMario"
    u32 offset;                // the Article pointer's offset in the root (hat_dynamics[i]: 0xC + 4 * i)
} KbCopyItem;
const KbCopyItem *melee_kb_copy_item(s32 i);   // NULL past the end
extern const MeleeItemDef *const kKbItemDefs[];   // Kirby's row's items: the four of ftData, then the copies'
#define KB_NITEMS 31   // (melee_ft_kirby_copy.c asserts it)
#define MCB_KB_BASE (MCB_SPECIAL + 0x40)   // Kirby's own callback ids; below them the hat's donor's
enum { MCB_KB_HI_BEAM = MCB_KB_BASE + 0x10, MCB_KB_STONE_DMG, MCB_KB_HAMMER };   // _STONE_DMG: ftKb_Init_800EE7B8 (taking damage ends the stone)
// Joints (the game's fp->parts[] indices, which run in joint order): his right hand's fingers (FtPart_R3rdNa), TransN
enum { KB_JOINT_R3RDNA = 44, KB_JOINT_TRANSN = 1 };
// Presentation: what his specials show that the sim doesn't make (melee_ft_kirby_sp.c). The hammer's article index in ftData.x48_items
// and its joint; the stone's models (writes model[0], model[1] when the stone shows).
// The ability he wears (FighterKind; MELEE_FT_KIRBY: none) and the joint his hat's model hangs from (ftKb_UnkMtxFunc0: parts[6]).
s32 melee_kb_hat_kind(const Entity *e);
enum { KB_JOINT_HAT = 6 };
// The star of a lost ability (the item It_Kind_Unk1, ftData.x48_items[2]): its position at tick t from its spawn, or false (none / gone).
// vel = (ability_loss_star_y * facing, ability_loss_star_z), then the item's own gravity (ItemAttr.x10 / x14); `fall` and `fall_max`, `life` come from
// the article's data (the caller reads them).
bool melee_kb_star_view(const World *w, const Entity *e, f32 fall, f32 fall_max, f32 life, Vec3 *pos);
bool melee_kb_hammer_view(const Entity *e, s32 *article, s32 *joint);
bool melee_kb_stone_model(const Entity *e, s8 *model);
void melee_kb_s_enter(World *w, Entity *e);
void melee_kb_s_enter_air(World *w, Entity *e);
void melee_kb_lw_enter(World *w, Entity *e);
void melee_kb_lw_enter_air(World *w, Entity *e);   // accessory4_cb: fn_800F21E8 (the Cutter beam out of Final Cutter's landing)
// melee_ft_kirby_sp.c: Final Cutter (and, below, Hammer and Stone)
void melee_kb_hi_enter(World *w, Entity *e);
void melee_kb_hi_enter_air(World *w, Entity *e);
const MeleeStateDef *melee_kb_sp_state(s32 msid);
void melee_kb_sp_callback(World *w, Entity *e, u32 id, Entity *other);
extern const MeleeItemDef kMeleeKbBeam;

// the copy's own entry points (melee_ft_kirby_copy.c); NULL: the hat has no neutral special here (the inhale stands in)
typedef struct KbCopy {
    s32 kind;                       // the FighterKind of the hat
    MeleeHook enter, enter_air;     // ftKb_Init_803C9DD0[kind] / 803C9E54[kind]
    MeleeHook on_gain;              // ftKb_Init_803C9CC8[kind * 2]: the hat's per-fighter setup
    MeleeHook on_lose;              // ftKb_Init_803C9CC8[kind * 2 + 1]
    MeleeHook reset;                // ftKb_SpecialN_800F19AC: death3_cb (the hat's articles and effects end)
    MeleeHook reset_hit;            // ftKb_SpecialN_800F1A8C: death1_cb
    MeleeHook per_frame;            // ftKb_Init_UnkMotionStates3 (each frame)
} KbCopy;
const KbCopy *melee_kb_copy(s32 kind);   // NULL: not simulated
// the copied states' definitions, msid KB_MS_COPY_FIRST.. (melee_ft_kirby_copy.c)
const MeleeStateDef *melee_kb_copy_state(s32 msid);
// a callback of a copy ability (ids MCB_SPECIAL + 0x20 ..)
void melee_kb_copy_callback(World *w, Entity *e, u32 id, Entity *other);

// his own dash attack, msids KB_MS_ATTACKDASH / KB_MS_ATTACKDASHAIR (melee_attack.c; ref: ftkirbyattackdash.c)
void melee_kb_attackdash_anim(World *w, Entity *e);
void melee_kb_attackdash_interrupt(World *w, Entity *e);
void melee_kb_attackdash_phys(World *w, Entity *e);
void melee_kb_attackdash_coll(World *w, Entity *e);
void melee_kb_attackdashair_anim(World *w, Entity *e);
void melee_kb_attackdashair_phys(World *w, Entity *e);
void melee_kb_attackdashair_coll(World *w, Entity *e);

s32 melee_kb_jump_set(const Entity *e);   // 1: the hat's jumps are the "Met" set (ftCo_800D7268)

// ref: ftKb_SpecialN_800F1BAC — Kirby takes the ability of `kind` (arg2: the swallow's sound)
void melee_kb_set_hat(World *w, Entity *e, s32 kind, bool sound);
// ref: ftKb_SpecialN_800F5D04 — Kirby loses his ability (star: it comes out as a star, a hit's)
void melee_kb_lose_hat(World *w, Entity *e, bool star);
// ref: ftKb_SpecialN_800F5BA4 / 800F5C34 — the hit (or the taunt) that may knock the ability out
void melee_kb_hat_hit(World *w, Entity *e, bool in_action);

// the held fighter's callbacks (the generic ids in melee_hit.h) and states (common msids 288..292)
void melee_kb_inhaled_acc(World *w, Entity *e);    // MCB_KIRBY_INHALED_ACC (ftCo_800BD39C)
void melee_kb_star_acc(World *w, Entity *e);       // MCB_KIRBY_STAR_ACC (ftCo_800BE6AC)
void melee_kb_star_hit(World *w, Entity *e);       // MCB_KIRBY_STAR_HIT (ftCo_800BE7C0)
const MeleeStateDef *melee_capturekirby_state_def(s32 msid);
