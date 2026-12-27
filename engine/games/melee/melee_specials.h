// melee_specials.h — Melee's per-fighter code (DESIGN §1 "character code", ARCHITECTURE §1): the
// special moves, each fighter's own motion states, and the hooks the common states call where the
// game switches on the fighter kind.
//
// The game keeps these as per-kind tables (ref: melee src/melee/ft/ftdata.c: ftData_SpecialN,
// ftData_SpecialAirN, ... ftData_CharacterStateTables, ftData_OnLoad) and as `switch (fp->kind)`
// inside common code (ftCo_JumpAerial_CheckInput, ftCo_Landing_Enter, Fighter_ChangeMotionState's
// Peach float). Here each fighter's file (melee_ft_<name>.c) fills one MeleeSpecials, and
// melee_specials_for() is the only place that maps a kind to it.
//
// Per-fighter state lives in the entity like the rest of the fighter's:
//   - Fighter.u (the fighter's vars across states): Entity.sm.inst, cast by the fighter's file;
//   - Fighter.mv (a state's motion vars): Entity.sm.vars through MV_F / MV_I (melee_game.h);
//   - Fighter.dat_attrs (special attributes, ftData.x4): melee_special_attr().
// The layouts of all three come from the decomp (gen/melee_data.h: MarsAttributes_*,
// ftCaptain_DatAttrs_*, ftPurin_MotionVars_*, ...).
#pragma once

#include "melee_game.h"

// FighterKind (ref: melee src/melee/ft/forward.h)
enum {
    MELEE_FT_MARIO, MELEE_FT_FOX, MELEE_FT_CAPTAIN, MELEE_FT_DONKEY, MELEE_FT_KIRBY, MELEE_FT_KOOPA, MELEE_FT_LINK,
    MELEE_FT_SEAK, MELEE_FT_NESS, MELEE_FT_PEACH, MELEE_FT_POPO, MELEE_FT_NANA, MELEE_FT_PIKACHU, MELEE_FT_SAMUS,
    MELEE_FT_YOSHI, MELEE_FT_PURIN, MELEE_FT_MEWTWO, MELEE_FT_LUIGI, MELEE_FT_MARS, MELEE_FT_ZELDA, MELEE_FT_CLINK,
    MELEE_FT_DRMARIO, MELEE_FT_FALCO, MELEE_FT_PICHU, MELEE_FT_GAMEWATCH, MELEE_FT_GANON, MELEE_FT_EMBLEM,
};

typedef void (*MeleeHook)(World *w, Entity *e);

typedef struct MeleeSpecials {
    // Special-move entries (ref: ftData_SpecialN / SpecialS / SpecialHi / SpecialLw and the
    // SpecialAir* tables). NULL: the fighter has none (the input does nothing).
    MeleeHook special_n, special_s, special_hi, special_lw;
    MeleeHook special_air_n, special_air_s, special_air_hi, special_air_lw;
    // The fighter's own motion states (ref: ftData_CharacterStateTables[kind]): msid
    // MS_COUNT + i is states[i], for i < nstates. A zero entry (no name) is not implemented.
    const MeleeStateDef *states;
    s32 nstates;
    // The states past the table (Kirby's copied specials, melee_ft_kirby_copy.c): msid >= MS_COUNT + nstates
    const MeleeStateDef *(*state_more)(s32 msid);
    // A common state the fighter plays its own way, or NULL (e.g. Ness's, Peach's and Mewtwo's
    // JumpAerialF/B, whose physics their double jump sets: ftNs_JumpAerial_Enter).
    const MeleeStateDef *(*state_override)(s32 msid);
    // A fighter whose states are written in several files: a lookup for msid >= MS_COUNT tried before `states`
    // (Yoshi's: melee_ft_yoshi.c). NULL: not one of this lookup's.
    const MeleeStateDef *(*state_lookup)(s32 msid);
    // Fighter_Create's per-kind setup (ref: ftData_OnLoad): the fighter's vars in sm.inst.
    MeleeHook on_spawn;
    // After the fighter entered its first state (Fighter_Create is done): e.g. Sheik's and Zelda's
    // sleeping other half being created (its own first motion change takes a move instance).
    MeleeHook on_spawned;
    // Replaces the common double jump (ref: ftCo_JumpAerial.c:ftCo_800CB870, arg1 false, and
    // ftCo_800CB8E0, arg1 true): Kirby's and Jigglypuff's multi-jump (can_multijump), Ness's,
    // Peach's and Mewtwo's own. Returns true if it jumped.
    bool (*jump_aerial)(World *w, Entity *e, bool arg1);
    // Peach's float from the air states (ref: ftpeachfloat.c): which 0 = ftPe_8011BA54 (down and
    // jump held), 1 = ftPe_8011BAD8 (jump held while falling). Returns true if it floated.
    bool (*float_gate)(World *w, Entity *e, s32 which);
    // Fighter_ChangeMotionState on the ground (ref: fighter.c: Peach's has_float comes back).
    MeleeHook on_ground_motion;
    // ref: ftCo_Landing.c:ftCo_Landing_Enter, its per-kind resets (Marth's x222C, Peach's
    // specialairn_used, ...).
    void (*on_landing)(World *w, Entity *e, bool allow_interrupt);
    // The fighter's own callbacks (ids MCB_SPECIAL.., melee_hit.h) put in the MeleeHit cb_* slots
    // (hitlag_cb, post_hitlag_cb, pre_hitlag_cb, shield_hit_cb, take_dmg_cb, deal_dmg_cb, grab_cb,
    // grabbed_cb, accessory1_cb, accessory4_cb): run on the fighter whose slot holds it; `other`
    // is the grabbed fighter for grab_cb / grabbed_cb (ref: fighter.c:Fighter_procGrabColl), else NULL.
    void (*callback)(World *w, Entity *e, u32 id, Entity *other);
    // Fighter_ChangeMotionState, every call (mflags: the Ft_MF_* passed; Peach's parasol state
    // resets unless Ft_MF_SkipParasol)
    void (*on_motion)(World *w, Entity *e, u32 mflags);
    // ref: ftCo_AppealS.c:ftCo_800DEA28 — the taunt of a fighter with its own (Dr. Mario's ftDr_Init_80149910); NULL: the
    // common one
    MeleeHook appeal;
    // A script op the hit aspect doesn't take (Peach's parasol item animation, op 2A)
    void (*script_op)(World *w, Entity *e, u32 op, const u32 *args, u32 nargs);
    // ref: ftCo_ItemParasolOpen.c:ftCo_800CEE70 — open a parasol from the air states (Peach's own)
    bool (*parasol_gate)(World *w, Entity *e);
    // The fighter's articles (ref: ftXx_Init_OnLoad's it_8026B3F8 calls on ftData.x48_items[i]):
    // items[i] is the kind (and its code, melee_item.h) article i registers as; NULL: not loaded.
    const MeleeItemDef *const *items;
    s32 nitems;
    // Fighter.death2_cb, called as the fighter is KO'd (ft_0D31.c:ftCo_800D331C, before its velocities stop); the fighter checks
    // its own flag for whether the game's death2_cb was set
    MeleeHook on_ko;
    // ftData_OnDeath: the kind's vars Fighter_Spawn resets when the fighter revives (melee_rebirth.c)
    MeleeHook on_death;
    // ftData_OnAbsorb: the fighter's absorber took an item this frame (MeleeHit.absorb_dir / _damage / _hits)
    MeleeHook on_absorb;
    // The fighter's own forward smash (ref: ftCo_AttackS4.c:decideFighter: Ness, Peach, Game & Watch),
    // entered with the facing already set; NULL: the common one
    MeleeHook attack_s4;
    // The forward smash's second press (ref: ftattacks4combo.c:ftCo_800CED30: Link, Young Link's AttackS42)
    MeleeHook attack_s42;
    // ftData_UnkMotionStates3, run each frame in Fighter_procAnim (Bowser's fuel coming back)
    MeleeHook per_frame;
    // The end of ft_8008A348 (Wait) and of ftCo_SquatWait's entries: Link's and Young Link's back shield
    // (ftLk_AttackAir_800EB3BC / ftCl_Init_8014919C)
    MeleeHook on_wait;
    // The fighter took an item in hand or let it go (ftData_OnItemPickupExt / OnItemDropExt: Link's shield part)
    MeleeHook on_item_held;
    // Link's and Young Link's Hookshot grab (ref: ftCo_0D8E.c fn_800D8EC8 / fn_800D9228, ftCo_CatchPull.c): the Catch and
    // CatchDash animations' own work before their end test (true: the state was left); the grab connecting (returns
    // the joint the held fighter is drawn to, -1: the common pull); the pull being done (CatchPull_Anim)
    bool (*catch_anim)(World *w, Entity *e);
    s32 (*catch_pull)(World *w, Entity *e);
    bool (*catch_pull_done)(World *w, Entity *e);
    // Fighter.accessory2_cb / accessory3_cb (Fighter_procAccessory, before the hitboxes are placed; in hitlag: accessory3)
    void (*accessory2)(World *w, Entity *e, bool in_hitlag);
    // A joint number past the skeleton (the hitbox bones 139: fp->parts[139].joint the hookshot's tip): its world position
    bool (*virtual_joint)(const World *w, const Entity *e, s32 joint, Vec3 *pos);
    // ftCo_800C3B10: the fighter's own air input (Link's and Young Link's Z-air), after the item catch gate; true: it entered a state
    bool (*air_gate)(World *w, Entity *e);
    // A boss (Master Hand): no blast-zone KO (x222A_b1), not grabbable (x222A_b0), its hit points are the match's (research/melee/boss.md)
    bool boss;
} MeleeSpecials;

// Run a fighter-own callback id (melee_hit.c, melee_catch.c, melee_damage.c dispatch here).
void melee_specials_callback(World *w, Entity *e, u32 id, Entity *other);

// The fighter's row, NULL for a kind without per-fighter code yet.
const MeleeSpecials *melee_specials_for(s32 kind);
static inline const MeleeSpecials *melee_specials(const World *w, const Entity *e)
{
    return melee_specials_for(melee_char(w, e)->base.kind);
}

// The state for msid as this fighter plays it: its own states, its overrides, then the common table.
const MeleeStateDef *melee_state_def_for(const World *w, const Entity *e, s32 msid);
// Common states that belong to the special moves (helpless fall, sleep, Captain Falcon's catch),
// in the per-file tables below. NULL: not one of them.
const MeleeStateDef *melee_specials_common_state_def(s32 msid);

// The fighter's special attributes (Fighter.dat_attrs: ftData.x4 in its Pl<Xx>.dat).
static inline const u8 *melee_special_attr(const World *w, const Entity *e)
{
    return data_ptr(world_data(w, SM_GAME_MELEE), melee_char(w, e)->ext_attr);
}

// --- the special gates the common states run (ref: ftCo_Attack100.c, ftCo_SpecialS.c,
// ftCo_SpecialAir.c) -------------------------------------------------------------------------------
bool melee_gate_special_n(World *w, Entity *e);    // ftCo_800D6824
bool melee_gate_special_s(World *w, Entity *e);    // ftCo_SpecialS_CheckInput
bool melee_gate_special_hi(World *w, Entity *e);   // ftCo_Attack100_CheckInput
bool melee_gate_special_lw(World *w, Entity *e);   // ftCo_800D68C0
bool melee_gate_special_air(World *w, Entity *e);  // ftCo_SpecialAir_CheckInput
bool melee_gate_special_air_hi(World *w, Entity *e, bool lockout); // ftCo_800D69C4 (the meteor cancel's; lockout: Melee's x1C)
bool melee_gate_jumpaerial_held(World *w, Entity *e); // ftCo_800CB8E0 (the meteor cancel's double jump)
// ref: fighter.c:Fighter_UnkIncrementCounters_8006ABEC (procInput, outside hitlag): x685..x68B
void melee_input_special_counters(World *w, Entity *e);

// --- shared pieces for the fighters' files (melee_states.c, melee_fallspecial.c) ------------------
// ref: ftCo_JumpAerial.c:ft_did_jump
bool melee_did_jump(World *w, Entity *e, bool arg1);
// ref: ftCo_JumpAerial.c:ftCo_800CBAC4 (enter a double jump state with this velocity)
void melee_jumpaerial_start(World *w, Entity *e, s32 msid, Vec3 vel, bool reset_timer);
// ref: ftCo_FallAerial.c:ftCo_FallAerial_Enter
void melee_fallaerial_enter(World *w, Entity *e);
// ref: ftCo_Landing.c:ftCo_Landing_Enter
void melee_landing_enter_msid(World *w, Entity *e, s32 msid, bool allow_interrupt, u32 mflags, f32 anim_start,
                              f32 anim_speed);
// ref: ftCo_Landing.c:ftCo_LandingFallSpecial_Enter (landing lag as the animation's rate)
void melee_landingfallspecial_enter(World *w, Entity *e, bool allow_interrupt, f32 landing_lag);
// ref: ftCo_FallSpecial.c:ftCo_80096900 (helpless fall; all jumps used)
void melee_fallspecial_enter(World *w, Entity *e, s32 arg1, s32 arg2, bool allow_interrupt, f32 mobility,
                             f32 landing_lag);
// ref: ftCo_FallSpecial.c:ftCo_800969D8 (the same with a blend, and the jumps kept in the air)
void melee_fallspecial_enter_blend(World *w, Entity *e, s32 arg1, s32 arg2, bool allow_interrupt, f32 mobility,
                                   f32 landing_lag, f32 blend);
// ref: ft_081B.c:ft_80082B1C (an air state's landing: Wait if slow, else Landing)
void melee_land_cb(World *w, Entity *e);
// ref: ftCo_FallSpecial.c:ftCo_80096CC8 (a platform can be landed on unless down is held)
bool melee_land_platforms(const World *w, Entity *e);
// ref: ft_081B.c:ft_800835B0 / ft_800831CC with ft_80082B1C: the common air collision
void melee_coll_air(World *w, Entity *e);
// ref: ftcommon.c:ftCommon_UpdateFacing (face the stick's side)
void melee_update_facing(Entity *e);
// ref: ftCommon/inlines.h:ftCommon_GroundToAirStateChange / ftCommon_AirToGroundStateChange: the
// same move goes on in its air (ground) state from the frame it had, flags usually
// MF_GROUND_AIR_COLL (ftCommon_GroundAirColl_MF) plus the move's own.
#define MF_GROUND_AIR_COLL ((1u << 7) | (1u << 12) | (1u << 14) | (1u << 18) | (1u << 19) | (1u << 22) | (1u << 26) | (1u << 27))
void melee_ground_to_air(World *w, Entity *e, s32 msid, u32 mflags);
void melee_air_to_ground(World *w, Entity *e, s32 msid, u32 mflags);
// Per-state helpers the common states use (melee_states.c).
void melee_self_deaccel(Entity *e, f32 friction);                       // ftCommon_CalcSelfAccel_Deaccel
void melee_drift(World *w, Entity *e);                                  // ftCommon_CalcSelfAccel_Drift
void melee_fall_step(Entity *e, f32 gravity, f32 terminal);             // ftCommon_Fall
bool melee_check_fall_fast(World *w, Entity *e);                        // ftCommon_CheckFallFast
void melee_fall_basic(World *w, Entity *e);                             // ftCommon_FallBasic
void melee_self_accel_to_vel(World *w, Entity *e, f32 vel, f32 accel, f32 target, f32 friction);
                                                                        // ftCommon_CalcSelfAccel_AccelToVelClampedFrom
void melee_fall_anim(World *w, Entity *e, s32 neutral, s32 forward, s32 backward); // ftCo_Fall_Anim_Inner + 800CC988
void melee_drift_from(World *w, Entity *e, f32 vel);                    // ftCommon_CalcSelfAccel_DriftFrom
void melee_jumpaerial_anim(World *w, Entity *e);                        // ftCo_JumpAerial_Anim
void melee_jumpaerial_interrupt(World *w, Entity *e);                   // ftCo_JumpAerial_IASA
bool melee_air_gates_jumpaerial(World *w, Entity *e);                   // ftCo_BuryJump_IASA's gates
// Donkey Kong's cargo hold: the carried fighter (melee_catch.c) and the carrier's pieces (melee_ft_donkey.c)
void melee_cargo_enter(World *w, Entity *dk);                          // ftCo_8009B56C: the lift ended, the carry begins
void melee_shouldered_set(World *w, Entity *dk, s32 msid);             // ftCo_8009C5A4
void melee_shouldered_enter(World *w, Entity *dk, s32 msid);           // ftCo_8009C640
void melee_cargo_thrown(World *w, Entity *dk, s32 msid);               // ftCo_800DE3FC for a cargo throw
void melee_throw_flags(World *w, Entity *e);                           // ftCo_800DD724
void melee_throw_phys(World *w, Entity *e);                            // ftCo_ThrowF_Phys
// The walking, turning and jumping pieces the cargo hold shares with the common states (melee_states.c)
void melee_walk_start(World *w, Entity *e, s32 msid, u32 mflags, f32 anim_start, f32 slow_frame, f32 mid_frame,
                      f32 fast_frame, f32 slow_rate, f32 mid_rate, f32 fast_rate, f32 accel_mul);   // ftWalkCommon_800DFCA4
bool melee_walk_switch(World *w, Entity *e, f32 *start);                // ftWalkCommon_800DFEC8: speed class changed
bool melee_walk_stick(World *w, Entity *e);                             // ftWalkCommon_800DFC70
s32 melee_walk_type(World *w, Entity *e);                               // ftWalkCommon_GetWalkType
void melee_walk_anim(World *w, Entity *e);                              // ftWalkCommon_800DFDDC
void melee_walk_phys(World *w, Entity *e);                              // ftWalkCommon_800E0060
void melee_turn_start(World *w, Entity *e, s32 msid, u32 mflags, f32 x8, f32 frames_to_turn, f32 anim_start);   // ftCo_Turn_Enter
void melee_turn_anim_inner(Entity *e);                                  // ftCo_Turn_Anim_Inner
s32 melee_jump_input_kind(World *w, Entity *e);                         // ftCo_Jump_GetInput (0 none, 1 stick, 2 c-stick, 3 X/Y)
void melee_jump_takeoff(World *w, Entity *e, f32 jump_mul);             // ftCo_800CB110
void melee_jump_phys(World *w, Entity *e);                              // ftCo_Jump_Phys_Inner
bool melee_pass_input(World *w, Entity *e);                             // ftCo_80099F1C
void melee_pass_enter_as(World *w, Entity *e, s32 msid, u32 mflags, f32 anim_start);   // ftCo_8009A184
bool melee_stop_walk_input(World *w, Entity *e);                        // ft_8008A1FC

// --- the rows (each fighter's file) ------------------------------------------------------------------
extern const MeleeSpecials kMeleeSpecialsMars, kMeleeSpecialsEmblem;       // melee_ft_marth.c
extern const MeleeSpecials kMeleeSpecialsCaptain, kMeleeSpecialsGanon;     // melee_ft_captain.c
extern const MeleeSpecials kMeleeSpecialsPurin;                            // melee_ft_purin.c
extern const MeleeSpecials kMeleeSpecialsPeach;                            // melee_ft_peach.c
extern const MeleeSpecials kMeleeSpecialsKirby;                            // melee_ft_kirby.c
extern const MeleeSpecials kMeleeSpecialsNess;                             // melee_ft_ness.c
extern const MeleeSpecials kMeleeSpecialsGamewatch;                        // melee_ft_gamewatch.c (all four specials)
extern const MeleeSpecials kMeleeSpecialsMewtwo;                           // melee_ft_mewtwo.c
void melee_mewtwo_throw_shoot(World *w, Entity *e);                        // ftMt_SpecialN_Shoot (the forward throw's ball)
extern const MeleeSpecials kMeleeSpecialsFox, kMeleeSpecialsFalco;         // melee_ft_fox.c
extern const MeleeSpecials kMeleeSpecialsSeak;                             // melee_ft_sheik.c
extern const MeleeSpecials kMeleeSpecialsZelda;                            // melee_ft_zelda.c
bool melee_yoshiegg_view(const World *w, const Entity *v, DataAddr *joint, s32 *part, f32 *scale, bool *kirby);   // melee_ft_yoshi_lay.c: the egg a fighter is in
bool melee_yoshi_egg_shell(const Entity *e);   // melee_ft_yoshi.c: Yoshi's egg shell shows (ftParts_80074B0C(gobj, 0, 1): the roll's, the shield's)
bool melee_cape_view(const World *w, const Entity *e, s32 *article, s32 *state, f32 *frame, s32 *part);   // melee_ft_mario.c: the cape's draw
// melee_ft_gamewatch.c (presentation): the article of Mr. Game & Watch's normal attack he holds now (the sim does not spawn
// them): its index in ftData.x48_items, item state and frame, the joint (a skeleton index, not a part) it hangs from and its
// states' count; false: none
bool melee_gw_article_view(const World *w, const Entity *e, s32 *article, s32 *state, f32 *frame, s32 *part, s32 *nstates);
bool melee_link_parts(const World *w, const Entity *e, s8 *over);   // melee_ft_link.c (Link, Young Link): the model defaults an item in the hand changes (over[1], over[2])
bool melee_gw_bucket(const Entity *e, s8 *model);   // melee_ft_gamewatch.c: the Oil Panic bucket's model variants (model[5..8])
extern const MeleeSpecials kMeleeSpecialsMario, kMeleeSpecialsDrMario, kMeleeSpecialsLuigi;   // melee_ft_mario.c
extern const MeleeSpecials kMeleeSpecialsDonkey;                           // melee_ft_donkey.c (all four specials and the cargo hold)
extern const MeleeSpecials kMeleeSpecialsPikachu, kMeleeSpecialsPichu;     // melee_ft_pikachu.c
extern const MeleeSpecials kMeleeSpecialsPopo, kMeleeSpecialsNana;         // melee_ft_popo.c (the Ice Climbers)
extern const MeleeSpecials kMeleeSpecialsKoopa;                            // melee_ft_koopa.c (up and down B; N, S: templates)
extern const MeleeSpecials kMeleeSpecialsYoshi;                            // melee_ft_yoshi.c
extern const MeleeSpecials kMeleeSpecialsSamus;                            // melee_ft_samus.c (all four specials)
extern const MeleeSpecials kMeleeSpecialsLink, kMeleeSpecialsCLink;        // melee_ft_link.c (Link and Young Link)

// Zelda's and Sheik's transformation (down B, melee_ft_zelda.c): the entries, the state hooks their
// tables share, and the handover at the out-animation's end (Sheik's accessory4_cb id below).
enum { MELEE_SK_CB_TRANSFORM = MCB_SPECIAL + 2 };
// Sheik's callbacks (melee_ft_sheik.c, melee_ft_sheik_chain.c): the take_dmg_cb (the needles drop, the chain goes) and the chain's
// pre_hitlag_cb / post_hitlag_cb
enum { MELEE_SK_CB_DAMAGED = MCB_SPECIAL, MELEE_SK_CB_CHAIN_PRE = MCB_SPECIAL + 3, MELEE_SK_CB_CHAIN_POST };
s32 melee_seak_needles(const Entity *e);
bool melee_ss_full(const World *w, const Entity *e);   // Samus holds a full Charge Shot (melee_ft_samus.c)
f32 melee_gw_depth(const World *w, const Entity *e);   // Game & Watch's x34_scale.z (melee_ft_gamewatch.c)
bool melee_dk_full(const World *w, const Entity *e);   // DK holds the most arm swings (melee_ft_donkey.c)
// (seak line follows)   // the needles she holds (melee_ft_sheik.c)
// Sheik's Chain (side B, melee_ft_sheik_chain.c)
extern const MeleeItemDef kMeleeSeakChainItem;   // her items[3] (itseakchain.c)
// The chain's link models for display (melee_ft_sheik_chain.c): the matrices of the links in use, tip last; idle only the tip
s32 melee_chain_view(const World *w, const Entity *it, MeleeMtx *out, s32 max);
// Link's and Young Link's Hookshot chain (melee_ft_hookshot.c): the link models of an item of kind 62 / 63 for display, see the .c
extern const MeleeItemDef kMeleeLinkHookshot, kMeleeCLinkHookshot;
s32 melee_hook_view(const World *w, const Entity *it, MeleeMtx *out, u8 *kinds, s32 max);
// Link's and Young Link's arrow in flight: its two trail models (itLinkArrowAttributes x24 / x28) for display, see the .c
s32 melee_arrow_trail_view(const World *w, const Entity *it, MeleeMtx out[2]);
s32 melee_gbeam_view(const World *w, const Entity *it, MeleeMtx *out, s32 *type, f32 *frame, s32 max);   // Samus's Grapple Beam (melee_ft_samus_grapple.c)
void melee_chain_enter(World *w, Entity *e);
void melee_chain_air_enter(World *w, Entity *e);
void melee_chain_start_anim(World *w, Entity *e);
void melee_chain_air_start_anim(World *w, Entity *e);
void melee_chain_loop_anim(World *w, Entity *e);
void melee_chain_air_loop_anim(World *w, Entity *e);
void melee_chain_loop_iasa(World *w, Entity *e);
void melee_chain_end_anim(World *w, Entity *e);
void melee_chain_air_end_anim(World *w, Entity *e);
void melee_chain_air_start_phys(World *w, Entity *e);
void melee_chain_start_coll(World *w, Entity *e);
void melee_chain_air_start_coll(World *w, Entity *e);
void melee_chain_loop_coll(World *w, Entity *e);
void melee_chain_air_loop_coll(World *w, Entity *e);
void melee_chain_end_coll(World *w, Entity *e);
void melee_chain_air_end_coll(World *w, Entity *e);
void melee_chain_damaged(World *w, Entity *e);
void melee_chain_callback(World *w, Entity *e, u32 id);
// The six states of the side B at motion state `ms` (SpecialSStart, SpecialS, SpecialSEnd, then the air ones) with the submotions
// sm0..sm5 (FtMoveId 19)
#define MELEE_CHAIN_STATES(ms, sm0, sm1, sm2, sm3, sm4, sm5)                                                          \
    [(ms) - MS_COUNT] = { { "SpecialSStart", (ms), -1, melee_chain_start_anim, NULL, melee_phys_ground_friction,      \
                            melee_chain_start_coll }, (sm0), 19 },                                                    \
    [(ms) + 1 - MS_COUNT] = { { "SpecialS", (ms) + 1, -1, melee_chain_loop_anim, melee_chain_loop_iasa,               \
                                melee_phys_ground_friction, melee_chain_loop_coll }, (sm1), 19 },                     \
    [(ms) + 2 - MS_COUNT] = { { "SpecialSEnd", (ms) + 2, -1, melee_chain_end_anim, NULL, melee_phys_ground_friction,   \
                                melee_chain_end_coll }, (sm2), 19 },                                                  \
    [(ms) + 3 - MS_COUNT] = { { "SpecialAirSStart", (ms) + 3, -1, melee_chain_air_start_anim, NULL,                   \
                                melee_chain_air_start_phys, melee_chain_air_start_coll }, (sm3), 19 },                \
    [(ms) + 4 - MS_COUNT] = { { "SpecialAirS", (ms) + 4, -1, melee_chain_air_loop_anim, melee_chain_loop_iasa,        \
                                melee_phys_air_hitstun, melee_chain_air_loop_coll }, (sm4), 19 },                     \
    [(ms) + 5 - MS_COUNT] = { { "SpecialAirSEnd", (ms) + 5, -1, melee_chain_air_end_anim, NULL, melee_phys_air_hitstun, \
                                melee_chain_air_end_coll }, (sm5), 19 }
void melee_tf_lw_enter(World *w, Entity *e);
void melee_tf_air_lw_enter(World *w, Entity *e);
void melee_tf_lw_anim(World *w, Entity *e);
void melee_tf_lw2_anim(World *w, Entity *e);
void melee_tf_air_lw2_anim(World *w, Entity *e);
void melee_tf_air_phys(World *w, Entity *e);
void melee_tf_lw_coll(World *w, Entity *e);
void melee_tf_lw2_coll(World *w, Entity *e);
void melee_tf_air_lw_coll(World *w, Entity *e);
void melee_tf_air_lw2_coll(World *w, Entity *e);
void melee_transform_finish(World *w, Entity *e);
// The four states of a down B at motion state `ms` (SpecialLw, Lw2, AirLw, AirLw2) with submotions from `sm`
#define MELEE_TF_STATES(ms, sm)                                                                                        \
    [(ms) - MS_COUNT] = { { "SpecialLw", (ms), -1, melee_tf_lw_anim, NULL, melee_phys_ground_friction, melee_tf_lw_coll }, (sm), 21 }, \
    [(ms) + 1 - MS_COUNT] = { { "SpecialLw2", (ms) + 1, -1, melee_tf_lw2_anim, NULL, melee_phys_ground_friction, melee_tf_lw2_coll }, \
                              (sm) + 1, 21 },                                                                          \
    [(ms) + 2 - MS_COUNT] = { { "SpecialAirLw", (ms) + 2, -1, melee_tf_lw_anim, NULL, melee_tf_air_phys, melee_tf_air_lw_coll },     \
                              (sm) + 2, 21 },                                                                          \
    [(ms) + 3 - MS_COUNT] = { { "SpecialAirLw2", (ms) + 3, -1, melee_tf_air_lw2_anim, NULL, melee_tf_air_phys, melee_tf_air_lw2_coll }, \
                              (sm) + 3, 21 }

// Zelda's Farore's Wind and Sheik's Vanish (up B, melee_ft_tele.c): one set of state callbacks for both, the
// fighter's attributes read 0x10 apart. Their accessory4_cb ids (the effects) and the state table macro.
enum { MELEE_CB_TELE_START = MCB_SPECIAL + 8, MELEE_CB_TELE_VANISH, MELEE_CB_TELE_ARRIVE };
// The transformation's sparkles (accessory4_cb, melee_ft_zelda.c): the out-animation's and the in-animation's
enum { MELEE_CB_TF_START = MCB_SPECIAL + 11, MELEE_CB_TF_END };
void melee_tf_callback(World *w, Entity *e, u32 id);
void melee_tele_callback(World *w, Entity *e, u32 id);
extern const MeleeItemDef kMeleeSeakVanishItem;   // Sheik's items[2] (itseakvanish.c)
void melee_tele_on_motion(World *w, Entity *e, u32 mflags);
void melee_tele_enter(World *w, Entity *e);
void melee_tele_air_enter(World *w, Entity *e);
void melee_tele_start0_anim(World *w, Entity *e);
void melee_tele_air_start0_anim(World *w, Entity *e);
void melee_tele_air_start0_phys(World *w, Entity *e);
void melee_tele_start0_coll(World *w, Entity *e);
void melee_tele_air_start0_coll(World *w, Entity *e);
void melee_tele_start1_anim(World *w, Entity *e);
void melee_tele_air_start1_anim(World *w, Entity *e);
void melee_tele_start1_coll(World *w, Entity *e);
void melee_tele_air_start1_coll(World *w, Entity *e);
void melee_tele_hi_anim(World *w, Entity *e);
void melee_tele_air_hi_anim(World *w, Entity *e);
void melee_tele_air_hi_phys(World *w, Entity *e);
void melee_tele_hi_coll(World *w, Entity *e);
void melee_tele_air_hi_coll(World *w, Entity *e);
// The six states of an up B at motion state `ms` (Start_0, Start_1, Hi, AirStart_0, AirStart_1, AirHi) with the
// submotions sm0..sm5 (FtMoveId 20)
#define MELEE_TELE_STATES(ms, sm0, sm1, sm2, sm3, sm4, sm5)                                                            \
    [(ms) - MS_COUNT] = { { "SpecialHiStart_0", (ms), -1, melee_tele_start0_anim, NULL, melee_phys_ground_friction,    \
                            melee_tele_start0_coll }, (sm0), 20 },                                                     \
    [(ms) + 1 - MS_COUNT] = { { "SpecialHiStart_1", (ms) + 1, -1, melee_tele_start1_anim, NULL, melee_self_from_ground, \
                                melee_tele_start1_coll }, (sm1), 20 },                                                 \
    [(ms) + 2 - MS_COUNT] = { { "SpecialHi", (ms) + 2, -1, melee_tele_hi_anim, NULL, melee_phys_ground_friction,       \
                                melee_tele_hi_coll }, (sm2), 20 },                                                     \
    [(ms) + 3 - MS_COUNT] = { { "SpecialAirHiStart_0", (ms) + 3, -1, melee_tele_air_start0_anim, NULL,                 \
                                melee_tele_air_start0_phys, melee_tele_air_start0_coll }, (sm3), 20 },                 \
    [(ms) + 4 - MS_COUNT] = { { "SpecialAirHiStart_1", (ms) + 4, -1, melee_tele_air_start1_anim, NULL, NULL,            \
                                melee_tele_air_start1_coll }, (sm4), 20 },                                             \
    [(ms) + 5 - MS_COUNT] = { { "SpecialAirHi", (ms) + 5, -1, melee_tele_air_hi_anim, NULL, melee_tele_air_hi_phys,    \
                                melee_tele_air_hi_coll }, (sm5), 20 }

// ref: ftfoxspecialn.c:ftFx_Throw_Anim — Fox's and Falco's ThrowB/Hi/Lw blaster shots (melee_ft_fox.c)
void melee_fox_throw_anim(World *w, Entity *e);
// Presentation (the renderer's held props the sim does not make): the blaster gun's owner kind (Fox, Falco; Kirby's copy: the
// hat) while it shows, else -1 (melee_ft_fox.c); Kirby's copied sword, the hat (Marth, Roy) while he holds it, else 0
// (melee_ft_marth.c).
s32 melee_fox_gun_view(const World *w, const Entity *e, s32 *joint);
s32 melee_kb_mars_sword_view(const World *w, const Entity *e);

// The code of an item kind some fighter's row lists (NULL: none).
const MeleeItemDef *melee_specials_item(s32 item_kind);

// --- common states owned by the special-move files ---------------------------------------------------
const MeleeStateDef *melee_fallspecial_state_def(s32 msid);   // melee_fallspecial.c: FallSpecial(F/B)
const MeleeStateDef *melee_damage_song_state_def(s32 msid);   // melee_damage_song.c: DamageSong/Wait/Rv
// ref: ftCo_DamageSong.c:ftCo_800C318C — a fighter put to sleep by a nap (arg false) or sleep hit
void melee_damage_song_enter(World *w, Entity *e, bool sleep);
// ref: ftCo_DamageBind.c:ftCo_800C44CC — a Disable hit stuns (DamageBind on the ground, DamageFall in the air); true if it did
bool melee_damage_bind_try(World *w, Entity *e);
const MeleeStateDef *melee_capturecaptain_state_def(s32 msid); // melee_ft_captain.c: CaptureCaptain
const MeleeStateDef *melee_capturekoopa_state_def(s32 msid);   // melee_ft_koopa.c: the Klaw's held fighter
const MeleeStateDef *melee_capturemewtwo_state_def(s32 msid);  // melee_ft_mewtwo.c: Confusion's held fighter
const MeleeStateDef *melee_bury_state_def(s32 msid);           // melee_bury.c: Bury, BuryWait, BuryJump
// ref: ftCo_Bury.c:ftCo_800C0CB8 — a Ground-element hit on a grounded fighter buries it (true: it did)
bool melee_bury_try(World *w, Entity *e);
// melee_ice.c: DamageIce and DamageIceJump (ftCo_DamageIce.c). enter: the end of a damage launch by an Ice hit of knockback
// level 2 or 3; hit_while_frozen: a hit while in DamageIce; hit: its take_dmg_2_cb
const MeleeStateDef *melee_ice_state_def(s32 msid);
void melee_ice_enter(World *w, Entity *e);
void melee_ice_hit_while_frozen(World *w, Entity *e);
void melee_ice_hit(World *w, Entity *e);
void melee_ice_block_gfx(World *w, Entity *e);   // ftCo_80090AC0: the ice block's effect

struct Entity;
// Peach's up-B parasol for the renderer (melee_ft_peach.c): out, and its item motion (0 spawned, 1 opening, 2 open)
bool melee_peach_parasol(const struct Entity *e, u64 tick, s32 *motion, f32 *frame);
