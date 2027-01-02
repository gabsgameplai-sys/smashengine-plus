// ult_hit.h — Ultimate's hit aspect: the hit phases (ult_hit.c), the damage rules and the reaction
// statuses (ult_damage.c), attacks, guard, escape and catch/throw (ult_attack.c).
//
// Hit statuses (HitStatus): 0 normal, 1 invincible, 2 xlu (intangible), 3 off. The core's hurtbox
// and body states are SM_HURT_NORMAL + that.
#pragma once
#include "ult_game.h"

extern const HitRules kUltHitRules;

// A hitbox that meets only the fighter its owner holds (AttackModule::set_catch_only_all: the pummel; claim ult.grab.pummel)
#define ULT_HBF_CATCH_ONLY (1u << 20)
// ATTACK's set-weight flag (its 20th argument): the knockback takes the victim's weight as 100 (claim ult.hit.set-weight)
#define ULT_HBF_SET_WEIGHT (1u << 21)
#define ULT_HBF_HEIGHT_SHIFT 23   // AttackModule::set_attack_height_all: the height + 1 (0 = the hurtbox's), 2 bits
#define ULT_HBF_HEIGHT_MASK (3u << ULT_HBF_HEIGHT_SHIFT)
#define ULT_HBF_LR_POS (1u << 22)   // ATTACK_LR_CHECK_POS: the launch runs away from the attacker's place (claim ult.hit.lr-pos)
#define ULT_HBF_REPL (1u << 26)    // a box re-issued by a script over an active one of its group, this tick: the hit loop skips it until the next (claim ult.hit.reissue-wait)
// ATTACK's 27th argument (disable_hitlag) as written, kept when the hitlag rule drops SM_HBF_NO_HITLAG for a fitted stop: a hit of such a box asks no hit set
// (the presentation reads it; claim ult.vfx.no-hitlag-no-set: Sephiroth's pummel and throws, Ken's and Pac-Man's down throws, Peach's Bomber rebound log none)
#define ULT_HBF_NO_HITSET (1u << 27)
// AttackModule::set_no_damage_fly_smoke_all: the hit's damage log carries no_damage_fly_smoke, and the victim's damage status raises STATUS_DAMAGE_FLAG_NO_SMOKE
// (no SYS_FLYROLL_SMOKE / _AURA: Mario's coins, the multi-hit up specials; claim ult.hit.no-fly-smoke)
#define ULT_HBF_NO_FLY_SMOKE (1u << 28)
// AttackModule::set_lr_check_front_lr(self, id): the box meets only a fighter facing the attacker (facing against the box owner's lr): Mewtwo's Disable, the bindball's
// grounded box (sp_mewtwo_disable_away: Fox facing away at 340 is not hit, facing him at 540 is bound; claim ult.hit.front-lr)
#define ULT_HBF_FRONT_LR (1u << 29)
#define ULT_HBF_SAVING (1u << 25)   // AttackModule::set_attack_level with a level above 0 (Ryu's / Ken's Focus Attack SAVING_LV_2 / _3): the victim crumples into SAVING_DAMAGE (claim ult.ryu.focus-crumple)

void ult_hit_spawn(World *w, Entity *e);
void ult_hit_place(World *w, Entity *e);
// The fighter-wide status HitModule::get_total_status reports (0..3).
u32 ult_body_status(const Entity *e);
// A fighter lying on the floor (DOWN, DOWN_SPOT, DOWN_CONTINUE, DOWN_WAIT, DOWN_WAIT_CONTINUE, DOWN_EAT, DOWN_DAMAGE): no plain grab
// catches it (claim ult.grab.down-immune; hits_grab_down, hits_grab_down_bound).
bool ult_lying_uncatchable(const Entity *e);
// Trace fields (probes/switch plugin hits.rs): body, shield, hitboxes, grab boxes, hurtboxes; and
// the tick's events.
void ult_trace_hits(const World *w, const Entity *e, FILE *o);
void ult_trace_events(const World *w, FILE *o);

// ACMD ops of the hit aspect (ATTACK, CATCH, their clears, the throw's ATTACK_ABS / ATK_HIT_ABS);
// true when handled. Arguments as SOP_GAME carries them (ult_acmd.h), k = 0 is `self`.
f32 ult_hit_react_add(const Entity *e, u32 hitbox);   // a fighter hitbox's added reaction frames (ult.hit.add-reaction-fighter)
bool ult_hit_script(World *w, Entity *e, u32 op, const u32 *args, u32 nargs);
extern bool ult_hit_id_shift;   // (ult_hit.c: attack ids 8 / 9 put on 4 / 5 while set; Bayonetta's shot scripts)
void ult_hit_add_power(Entity *e, u32 id, f32 v);   // AttackModule::add_power: the damage the status's boxes of that id get on top (claim ult.attack.add-power)
// A hurtbox's second end point (b) in world space on the pose as it is now (not the last placed one): what a homing weapon steers at.
bool ult_hurt_end_point(World *w, Entity *vic, u32 idx, Vec3 *out);
f32 ult_arg_num(const u32 *args, u32 nargs, u32 k);
u32 ult_arg_word(const u32 *args, u32 nargs, u32 k);
void ult_hit_clear_attacks(Entity *e);
void ult_tick_hit_records(Hits *hs);   // a fighter's rehit lapse (ult_hit.c)
// macros::ATTACK's arguments into hitbox `id` of e (the fighters' op, and a weapon's: top_only, its
// only node the placement); attr gets the collision attr, move / instance the staleness identity.
void ult_attack_op(World *w, Entity *e, const u32 *args, u32 nargs, u64 *attr, s32 move, u32 instance, bool top_only);
// The staleness queue push (the attacker's move connected).
void ult_stale_push(Entity *atk, s32 move, bool shield);
void ult_stale_push_use(Entity *atk, s32 move, bool shield, u32 use);
f32 ult_stale_peek(const World *w, const Entity *f, s32 move);
// A fighter's reflector turned something (FIGHTER_FOX_STATUS_KIND_SPECIAL_LW_HIT; ult_ft_fox.c).
void ult_special_reflected(World *w, Entity *f, Entity *weapon);
void ult_hit_clear_grabs(Entity *e);
// A script's shield!(MA_MSC_CMD_SHIELD_ON, COLLISION_KIND_REFLECTOR ...): the fighter's reflector from param_reflector (Mario's cape), off with SHIELD_OFF.
void ult_reflector_script(World *w, Entity *e, bool on);
f32 ult_reflector_attack_mul(World *w, Entity *e, const char *tab);   // the reflector table's attack multiplier (Zelda's from param_special_n)

// --- ult_damage.c ----------------------------------------------------------------------------------
// Staleness (common pattern_power_mul, shield_pattern_power_mul): the multiplier for a hitbox's
// move, and its damage as dealt (to a fighter or a shield).
f32 ult_attack_power(const World *w, const Entity *atk);
f32 ult_stale_mul(const World *w, const Entity *atk, s32 move, u32 instance);
f32 ult_stale_damage(const World *w, const Entity *atk, const Hitbox *hb, bool shield);
// Clanks (on_clank: who rebounds, the records). A side of one (its record, a rebound for ON; *stop its
// hitstop, 0 when it goes on) and the pair's event (each side's stop), for the boundary too.
void ult_on_clank(World *w, Entity *other, u32 ho, Entity *self, u32 hs);
void ult_clank_side(World *w, Entity *e, const Hitbox *hb, f32 own, f32 theirs, Entity *other, s32 *stop);
void ult_clank_event(World *w, const Entity *a, s32 sa, const Entity *b, s32 sb);
// Pieces of the formulas the boundary shares (ult_damage.c): hitstop frames (H) for a damage and a
// multiplier, the electric attr's multiplier, the shield's, and the attacker's rage.
s32 ult_hitstop_frames(World *w, Entity *e, f32 dealt, f32 mul);
f32 ult_attr_stop_mul(World *w, Entity *e, u64 attr);
f32 ult_shield_hitstop_mul(World *w, Entity *e);
f32 ult_rage_mul(World *w, Entity *atk);
// A box that deals nothing and pushes nothing (damage, kbg, wkb, bkb all 0): its contact is the fighter's flag only (claim ult.attack.zero-power-silent).
static inline bool ult_hb_zero_power(const Hitbox *hb) { return hb->damage == 0.0F && hb->kbg == 0.0F && hb->wkb == 0.0F && hb->bkb == 0.0F; }
// The cross-game boundary (sm_xhit.h; ult_hit.c): Ultimate's side, and the knockback its victim code
// gives an XHit at a percent before the hit (the DAMAGE event's `knockback`: xgamesim --kb-check).
extern const XgRules kUltXgRules;
f32 ult_xg_knockback(World *w, Entity *vic, const XHit *x, f32 percent_before);
// The shield sphere's world place and size.
void ult_shield_place(World *w, Entity *e, const Mat43 *bones, u32 nbones);
// Grab: the catch boxes against the others' hurtboxes (the Grab phase).
void ult_grab_phase(World *w, Entity *e);
// A catch box whose status argument names the victim's own status (ult_catch_special.c): true when the pair took the special catch (the attacker's status and the victim's chosen), else the plain grab.
bool ult_special_catch(World *w, Entity *e, s32 victim, u32 victim_status);
bool ult_special_catch_foreign(World *w, Entity *e, s32 victim, u32 victim_status);   // another game's fighter (ult_catch_special.c)
bool ult_special_holding(const World *w, const Entity *g);
bool ult_special_cling_point(const World *w, const Entity *g, Vec3 *out);
bool ult_special_star_point(const World *w, const Entity *g, Vec3 *out);
bool ult_dolly_buster_hit(World *w, Entity *atk, Entity *v, s32 vi);   // ult_ft_dolly.c: Buster Wolf's punch catches
void ult_hit_record_contact(Entity *atk, u32 hb, s8 victim);   // a contact with no effect still lands in the box's records (Witch Time)
void ult_status_chain(World *w, Entity *e);   // ult_game.c: the status's main with the changes it asks for, in this tick
void ult_special_catch_command(World *w, Entity *e, u32 objid, s32 status);   // the holder lets the fighter it holds go into a status
void ult_special_catch_throw(World *w, Entity *e);   // the holder throws the fighter it holds
void ult_mewtwo_confusion_begin(World *w, Entity *e, Entity *v, s32 vi);   // Confusion's lift (ult_catch_special.c)
void ult_mewtwo_confusion_tick(World *w, Entity *e);
void ult_mewtwo_confusion_release(World *w, Entity *e, Entity *v);
void ult_ridley_stab_release(World *w, Entity *e);   // (Skewer's THROW_FINISH event: the impaled fighter to STABBED_DAMAGE)
void ult_special_catch_cling(World *w, Entity *e);   // CatchModule::update_pos_cling
bool ult_special_cling_turned(const World *w, const Entity *holder);   // Falcon in his Dive's cling, Diddy in Monkey Flip's stick: the pose is placed at the other facing
bool ult_special_dive_thrown(const World *w, const Entity *holder);   // the holder is Falcon in his Dive's throw
void ult_special_catch_after(World *w, Entity *e);   // Falcon Dive's throw place (after the status's main)
void ult_furafura_begin(World *w, Entity *e);   // the dizzy time starts (ControlModule::start_clatter_motion_rate in FURAFURA's init)
void ult_furafura_tick(World *w, Entity *e);    // ... and runs down, mashed by the stick
void ult_special_catch_tick(World *w, Entity *e);   // the held fighter's clatter counts down
// Samus's grapple beam as the grabber (ult_ft_grapple.c; claim ult.samus.grapple-pull)
void ult_grapple_tick(World *w, Entity *e);                                          // the pull's tick has passed: CATCH_WAIT
bool ult_grapple_step(World *w, Entity *v, const Entity *g, Vec3 vr, f32 speed[2]);   // the held fighter's first step (true: speed set)
void ult_grapple_catch(World *w, Entity *g, Entity *v, Vec3 box);
bool ult_hook_grabbox(World *w, Entity *e, UltGrabBox *g, Vec3 *p);                   // Young / Toon Link's grab box on the hook (ult_ft_hookshot.c)
bool ult_szerosuit_whip_box(const World *w, const Entity *e, Vec3 *p);              // Zero Suit Samus's grab box on the whip's tip (ult_hit.c)
bool ult_hook_zair_tip(World *w, Entity *e, const Hitbox *hb, Vec3 *p);               // Young / Toon Link's air hook on its line (ult_ft_hookshot.c)
s32 ult_hook_pull_ticks(World *w, const Entity *g, f32 reach);                         // the hookshot pull length for Young / Toon Link (0: not theirs)
bool ult_hook_pull_step(World *w, Entity *v, const Entity *g, f32 speed[2]);          // the held fighter's table step
bool ult_hook_spent(World *w, Entity *e, const Hitbox *hb);                           // the hook has hit: its box goes
bool ult_airlasso_tip(World *w, Entity *e, const Hitbox *hb, Vec3 *p);                // the air lasso's hook place on the joint gbeam27                    // at the catch: the box's reach kept in the held fighter
bool ult_swallow_xlu(World *w, const Entity *e);   // the Inhale's spit keeps its fighters intangible (body timed 2)
void ult_special_victim_arrived(World *w, Entity *v);   // the swallowed fighter's arrival event reaches Dedede
void ult_special_star_shot(World *w, Entity *kirby);
bool ult_reflet_drain_box(World *w, Entity *e, const Hitbox *hb, Vec3 *p);   // Nosferatu's drain boxes on the held fighter (ult_catch_special.c)
bool ult_reflet_drain_target(const World *w, const Entity *atk, const Entity *vic);   // Nosferatu's drain meets the fighter it holds (vic NULL: any)
u8 ult_reflet_drain_rehit(const World *w, const Entity *e);   // the drain's hit interval, param_special_lw special_lw_serial_hit_frame_<fighters>
bool ult_master_whip_box(World *w, Entity *e, const Hitbox *hb, Vec3 *p);   // the Sword of the Creator's script boxes on the whip's tip (ult_ft_master.c)
f32 ult_hit_ink_value(const Entity *e, u32 hitbox);
bool ult_ink_attacker(World *w, const Entity *atk);   // Inkling or her ink bullet: the ink on the victim raises the hit's damage (ult_meters.c)
f32 ult_ink_level(const UltExt *x);   // the ink the damage multiplier reads   // AttackModule::set_ink_value: the ink a fighter's box leaves (claim ult.inkling.ink-melee)
void ult_reflet_drain_note(World *w, Entity *victim, s32 attacker, f32 taken);   // Nosferatu: a drain hit gathers damage for the heal (ult_ft_reflet.c)
void ult_reflet_heal_apply(World *w, Entity *e, f32 heal);   // the heal event takes it off Robin's percent (ult_ft_reflet.c)
void ult_master_catch_tick(World *w, Entity *v);   // the Sword of the Creator's catch of the fighter it carried to its tip (ult_ft_master.c)
bool ult_master_hold_stopped(const World *w, const Entity *v);   // the fighter held on Byleth's whip while he is stopped (ult_ft_master.c)
void ult_master_hold_tick(World *w, Entity *a);   // Byleth wound in along the whip after the hold's stop (ult_ft_master.c)
bool ult_master_thrown_motion(World *w, Entity *v);   // the fighter let go by Byleth's whip plays status_end_CaptureMasterSword's thrown motion (ult_ft_master.c)
bool ult_master_meteor_ok(const World *w, const UltDamageLog *l);   // Byleth's overtake throw is a meteor from a larger reaction than the shared 48 (claim ult.master.sword-hi-damage)
bool ult_master_abs_hi(const World *w, const Entity *e);      // ... and THROW_MEWTWO's kind (260 degrees, kbg 110) when the victim is in the air and over the damage line (claim ult.master.sword-hi-damage)
bool ult_master_abs_catch(const World *w, const Entity *e);   // Byleth's overtake script picks the CATCH kind of its ATTACK_ABS (ult_ft_master.c)
bool ult_master_overtake_release(const World *w, const Entity *e, const Entity *v);   // Byleth's overtake lets the fighter go where it hangs (ult_ft_master.c)
void ult_master_stop_leave(World *w, Entity *e);   // the end of the hold's stop runs SPECIAL_HI_HIT's leave_stop (ult_ft_master.c)
void ult_reflet_heal_damage(World *w, Entity *e);   // FighterSpecializer_Reflet::special_lw_heal_damage (ult_ft_reflet.c)
bool ult_reflet_catch_diff(const World *w, const Entity *v, Vec3 *diff);   // Nosferatu's pull (ult_catch_special.c)
bool ult_yoshi_swallowed(const Entity *e);   // Egg Lay's victim after the swallow event (ult_ft_yoshi.c)
void ult_yoshi_swallow_event(World *w, Entity *yoshi);
void ult_yoshi_swallow_place(World *w, Entity *victim);
void ult_yoshi_egg_motion(World *w, Entity *victim);
void ult_yoshi_egg_mash(World *w, Entity *victim);
f32 ult_yoshi_egg_damage_mul(const World *w, const Entity *victim);   // param_special_n damage_mul of the egg's spitter (1 outside the egg)
bool ult_yoshi_egg_hit(World *w, Entity *victim, f32 dealt, f32 taken, f32 hitlag_mul_frames);   // a hit on Egg Lay's egg: damage, stop and the clatter, no reaction
bool ult_yoshi_egg_param(const Entity *e, u64 group, u64 name, f32 *out);   // another game's Yoshi's egg: its param_special_n reads (Ultimate Yoshi's numbers)
void ult_yoshi_spit_event(World *w, Entity *yoshi);   // the spit: the swallowed fighter goes to YOSHI_EGG with the egg
bool ult_kirby_star(const World *w, const Entity *v, s32 dn, Vec2 *pos, Vec2 *vel);   // the spat fighter's star: its place and speed   // Kirby's spit shoots the held fighter out as a star (ult.kirby.star-spit)
void ult_bury_offset(World *w, Entity *e);   // a buried fighter sinks by GroundModule::set_offset_y's offset
void ult_bury_exit(World *w, Entity *e);   // ... and stands on the floor again when it jumps out
bool ult_special_victim(s32 status);
bool ult_special_air_end_pending(const World *w, const Entity *e);   // the air Flame Choke's victim in the tick its END motion ends (not placed again; ult.ganon.choke-air-release)
bool ult_back_zap(World *w, const Entity *atk);   // Pyra / Mythra in their back throw: the catch-only box is a no-reaction hit logging its own damage (ult.w52a.thrown-zap)
bool ult_special_catch_air(World *w, Entity *holder, bool end, u64 motion);   // Flame Choke in the air: the held fighter goes on to CATCHED_AIR_FALL_GANON / _END_GANON (ult.ganon.choke-air-victim)
void ult_special_shoulder(World *w, Entity *holder);   // Donkey Kong's cargo hold: the 'shoulder' link event sends the held fighter to SHOULDERED_DONKEY_START (ult.dk.cargo)
bool ult_special_shouldered(s32 status);
bool ult_special_shoulder_thrown(World *w, Entity *victim, u64 motion);   // the throw from the shoulder: SHOULDERED_DONKEY_THROWN with the thrown motion   // SHOULDERED_DONKEY_START / SHOULDERED_DONKEY
bool ult_special_constrained(s32 status);   // ... and held by the model constraint
void ult_special_hold_offset(const World *w, const Entity *holder, s32 victim_status, f32 out[3]);   // where the victim's Rot joint hangs from the holder's node, in the node's frame   // a status the special catches put the victim in (the holder's package plays its motion)
// Grabs and projectiles across games (sm_xhit.h, ult_damage.c / ult_hit.c / ult_game.c).
void ult_xg_describe(World *w, const Entity *atk, const Hitbox *hb, u64 attr, XHit *x);
bool ult_xg_hold_point(const World *w, const Entity *g, Vec3 *out);
s32 ult_xg_holding(const World *w, const Entity *g);
void ult_xg_let_go(World *w, Entity *g, u8 how);
bool ult_xg_capturable(const World *w, const Entity *v, const Entity *g);
bool ult_xg_test_grab(World *w, Entity *v, const XHit *box, u32 hurt);
void ult_xg_capture(World *w, Entity *v, const Entity *g);
void ult_xg_thrown(World *w, Entity *v, const Entity *g, u8 dir);
void ult_xg_egg(World *w, Entity *v, const XEggLay *lay);
Vec3 ult_xg_hold_anchor(const World *w, const Entity *v);
void ult_xg_held_hit(World *w, Entity *v, const XHit *h);
void ult_xg_release(World *w, Entity *v, u8 how, const XHit *h);
void ult_xg_held(World *w, Entity *e);
void ult_hit_late(World *w, Entity *e);
void ult_peach_search(World *w, Entity *e);   // Peach's / Daisy's Bomber search sphere (claim ult.peach.bomber-search)
bool ult_toad_counter(const World *w, const Entity *e);   // Peach's / Daisy's Toad guard is the counter shield (wave 31a; claim ult.peach.toad-counter)
bool ult_lucario_split(const World *w, const Entity *e);   // Lucario in Double Team's stance: its counter shield (claim ult.lucario.double-team)
void ult_article_hit_stale(World *w, Entity *e);
// The throw ops (ATTACK_ABS sets the throw's hit, ATK_HIT_ABS deals it to the thrown fighter).
void ult_throw_attack_abs(World *w, Entity *e, const u32 *args, u32 nargs);
void ult_finish_camera(World *w, Entity *e, bool turn_ahead);   // macros::CHECK_FINISH_CAMERA: the throw's dry-run event (ult_damage.c)
s32 ult_ko_predict(const World *w, const Entity *e);   // GameModule.ko_predict: the finish camera's KO check at the hit (ult_damage.c)
void ult_throw_hit_abs(World *w, Entity *e, const u32 *args, u32 nargs);

#define ULT_RESOLVE_STAGES 3
extern const HitStage kUltResolve[ULT_RESOLVE_STAGES];

// Hitstop (StopModule) in the fighter's frame: true while the fighter is stopped this tick (its
// status, motion and energies hold; an attacker's motion creeps on).
bool ult_hitstop_tick(World *w, Entity *e);
// Out of a stop, at the start of the frame: the reaction count (DAMAGE_REACTION_FRAME, less the
// speed-up multiplier) and the first frame's DI.
void ult_reaction_tick(World *w, Entity *e);
void ult_damage_frame(World *w, Entity *e);
u64 ult_thrown_motion(const World *w, const Entity *v, u64 base);   // a thrower's thrown_<dir> with the victim's variant suffix (big, girl, dx)
void ult_damage_di_event(World *w, Entity *e);   // the probe's DI event of an interpreted damage status
bool ult_fly_keeps_facing(World *w, Entity *e, const UltExt *x);   // a grounded victim blown into the tumble outside the top launch range keeps its facing (ult.w54d.stop-end-lr)
void ult_damage_kinetic_init(World *w, Entity *e, s32 type);   // the damage energy's start (the interpreted damage statuses' init_settings)
// An electric hit's stop (claim ult.hit.elec): a frame of it (the status frame and the damage_elec
// motion go on) and its end (the damage motion, the launch, the reaction frames).
void ult_elec_stop_frame(World *w, Entity *e);
void ult_elec_stop_end(World *w, Entity *e);
// A frame of the damage stop (after the controller): the DI stick, SDI.
void ult_damage_stop_frame(World *w, Entity *e);

// Reaction statuses (damage, guard, catch, throw, rebound): their set-up, exec and main, called
// from ult_status.c for the statuses it doesn't own. Each returns false when the status isn't one
// of them.
bool ult_hs_enter(World *w, Entity *e, s32 status);
// A split's twin taking over another body's hitstun, and a body's reaction frames left (ult_split.c).
void ult_damage_split(World *w, Entity *e, bool tumble, s32 frames, Vec2 kb, Vec2 self);
s32 ult_damage_split_left(World *w, const Entity *e);
bool ult_hs_exec(World *w, Entity *e);
bool ult_hs_main(World *w, Entity *e);
bool ult_lay_down_main(World *w, Entity *e);   // Snake's down throw victim's wake-up (ult_damage.c)
void ult_hs_exit(World *w, Entity *e, s32 status, s32 next);

// Oracle feeding of detection (ultimatesim --feed hits): a victim's contacts this tick.
#define ULT_FEED_CONTACTS 8
typedef struct UltContactFeed {
    u32 n;
    struct { u8 kind; s8 attacker, hitbox, other; } c[ULT_FEED_CONTACTS];
} UltContactFeed;

// Game events in the hit log, and HitEvent.game slots.
enum { ULT_HEV_DI = 10 };
enum { ULT_EV_HITSTUN = 0, ULT_EV_DI_X = 1, ULT_EV_DI_Y = 2, ULT_EV_ITEM = 3, ULT_EV_NEWFMT = 4, ULT_EV_ARMOR = 1 };   // ITEM: a weapon attacker's id + 1; NEWFMT: the probe's later weapon events (a hit event and attacker_item on the damage too); ARMOR (a HIT event's slot 1, DI_X's on a DI event): a hit the victim's armour took (the probe's bare no-reaction hit: no fighter attacker, no boxes)
// A weapon's hit keeps what the effects need after the weapon is gone (ult_vfx_hit_ghost): GHOST_ATTR the hitbox's collision attr (low word), GHOST_XY the
// contact centre's x | y << 16 and GHOST_Z its z | sound level << 16 | radius * 8 << 18 (positions in 1/32 units).
// GHOST_PREV (a HIT event's slot 2, free there) the swept hitbox's previous centre's x | y << 16: the hit test swept the box from there (a bullet moves
// 15 units a frame: the contact lies along the sweep, not at its end; claim ult.vfx.hit-contact, PB-W-UFX-SWEAT). Equal to GHOST_XY when the box was not swept.
enum { ULT_EV_GHOST_PREV = 2, ULT_EV_GHOST_ATTR = 5, ULT_EV_GHOST_XY = 6, ULT_EV_GHOST_Z = 7 };
// Where a hit's sphere box is swept from for its effects' contact (claim ult.vfx.hit-contact; presentation only): its last centre once it is swept, and on a
// weapon's first record the safe-position point the game sweeps it from (claim ult.w52b.spawn-pos-prev: the pos_prev that record shows; the sim's own hit test
// keeps the point test there). A first record without that point shows pos_prev = pos. A fighter's first-record pos_prev is stale: not used.
// (ult_vfx.c: SM_ULTFX_FIRSTUNSWEPT=1 takes the first record unswept, the old contact)
static inline Vec3 ult_hb_contact_from(const Entity *atk, const Hitbox *h)
{
    if (h->state == SM_HB_SWEPT) return h->pos_prev;
    if (h->state == SM_HB_FIRST && h->shape != SM_SHAPE_CAPSULE && atk->kind == SM_KIND_ARTICLE) return h->pos_prev;
    return h->pos;
}
// The attr word a hit that asks no set at all gives the effects in place of its collision attr (GHOST_ATTR of a disable_hitlag weapon box)
#define ULT_ATTR_NO_HIT_SET 0xFFFFFFFFu
// A weapon whose hit asks no ef_common hit set: Cloud's Blade Beam hits with collision_attr_cutup yet the game requests only its own cloud_hakogeki_hit
// (sp_cloud_air 379, sp_cloud_ground 384; claim ult.vfx.weapon-no-hit-set). Its attribute stays in the event (the fighter's hit-effect callback still asks
// SYS_HIT_SWEAT by it, claim ult.vfx.hit-sweat) and this bit of the native word 1 says "no hit set" (GHOST_Z bit 26 for a ghost)
#define ULT_HIT_WEAPON_NO_SET 0x200u
#define ULT_GHOST_Z_WEAPON_NO_SET (1u << 26)
#define ULT_HIT_NO_SET 0x100u   // the HIT event's native word 1 (the sound level in its low byte): a disable_hitlag box, no set drawn (claim ult.vfx.no-hitlag-no-set)
static inline bool ult_weapon_no_hit_set(s32 art_kind) { return art_kind == 0x16C; }   // (ULT_WK_CLOUD_WAVE, ult_article.h)

// the absorber (PSI Magnet; ult_absorber.c, claims ult.absorber.*)
void ult_absorber_set(World *w, Entity *e, bool on);
void ult_absorber_detect(World *w, Entity *vic);
void ult_absorber_rule(World *w, Entity *a, u32 hb, Entity *by);
void ult_absorber_take(World *w, Entity *e);
bool ult_absorber_step(World *w, Entity *e);
// wave 33e (ult_ft_murabito_art_pocket.inc): Villager's / Isabelle's Pocket
void ult_pocket_detect(World *w, Entity *vic);
bool ult_pocket_step(World *w, Entity *e);
bool ult_pocket_msc(World *w, Entity *f, u64 h, u64 arg2, s64 arg3, s32 *ret);
f32 ult_counter_param(const World *w, const Entity *e, const char *base);   // a counter's SPECIAL_LW parameter under any fighter's prefix (ult_hit.c)
s32 ult_counter_hit_status(World *w, Entity *e);   // the hit status a counter shield's absorb enters (ult_hit.c; 0: no counter modelled)
bool ult_krool_waist_contact(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic);   // the box meets K. Rool's waist shield capsule (ult_hit.c; claim ult.krool.waist-shape)
