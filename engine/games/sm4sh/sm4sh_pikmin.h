// sm4sh_pikmin.h — Olimar's Pikmin: the party as articles (sm4sh_pikmin.c, claims sm4sh.pikmin.*) and the measured places of the body's
// stand-in boxes for the smashes, aerials and grab.
#ifndef SM4SH_PIKMIN_H
#define SM4SH_PIKMIN_H

#include "sm4sh_game.h"

// The first Pikmin's attack box for the body's motion: a smash's (relative to where the article's script started, by the script's
// clock) or an aerial's (relative to the fighter, which the Pikmin stays on), with an extended box's segment vector in *sweep.
// False for a motion with no table.
bool sm4sh_pikmin_art_box(const Sm4shExt *x, s32 motion, u32 hb_id, f32 facing, Vec3 body, Vec3 offset, Vec3 *out, Vec3 *sweep);

// The x of the Pikmin of a dash grab at the script's clock (advanced one clock a call; claim sm4sh.pikmin.dash-path).
f32 sm4sh_pikmin_dash_x(Sm4shExt *x, f32 fighter_x, f32 facing);

// --- the party (claim sm4sh.pikmin.party) ---------------------------------------------------------------------------------------------
#define S4PIK_COLOURS 5   // red, yellow, blue, white, purple (the game's order of plucking)
#define S4PIK_MAX 6       // the arrays' size
#define S4PIK_LIVE_MAX 3  // the Pikmin article's own limit: article 0 may have 3 live at once (the Pluck's is_generatable; claim sm4sh.pikmin.pluck-rule)
// The Pikmin article's motions (its game scripts and animations are keyed by the hash of the name).
enum {
    S4PIK_M_WAIT, S4PIK_M_RUN, S4PIK_M_JUMP, S4PIK_M_FALL, S4PIK_M_LANDING, S4PIK_M_TAKEN_START, S4PIK_M_TAKEN, S4PIK_M_THROWN_START,
    S4PIK_M_THROWN, S4PIK_M_GRAB_ATTACK, S4PIK_M_THROWN_LANDING, S4PIK_M_REMOVED, S4PIK_M_DEATH, S4PIK_M_DAMAGE, S4PIK_M_HI_SET,
    S4PIK_M_HI_HANG, S4PIK_M_WALK, S4PIK_M_PLUCK_LAND,
    // shown only (S4P-G4): the smashes' and the Whistle's motions. Their game scripts are not loaded: the smash's boxes are the body's article
    // thread (Sm4shMotionDef.art), which runs the same scripts (AttackS4SJump, AttackHi4, AttackLw4)
    S4PIK_M_S4_WAIT, S4PIK_M_S4_CHARGE, S4PIK_M_S4_JUMP, S4PIK_M_S4_LANDING, S4PIK_M_HI4_WAIT, S4PIK_M_HI4_CHARGE, S4PIK_M_HI4,
    S4PIK_M_HI4_LANDING, S4PIK_M_LW4_WAIT, S4PIK_M_LW4_CHARGE, S4PIK_M_LW4, S4PIK_M_LW_RESPOND,
    // shown only (R7-S4-OLIDIDDY): the other waits a standing Pikmin plays in turn with Wait1 (claim sm4sh.pikmin.waits)
    S4PIK_M_WAIT2, S4PIK_M_WAIT3, S4PIK_M_WAIT4, S4PIK_M_WAIT5, S4PIK_M_WAIT6,
    S4PIK_M_WALKING, S4PIK_M_TURN,   // (the follow's walk and turn: claim sm4sh.pikmin.follow-motions)
    S4PIK_M_AIR_DEATH,   // (its death in the air: knocked off a victim or lost with Olimar; claim sm4sh.pikmin.death-motion)
    S4PIK_MOTIONS
};
#define S4PIK_M_SHOWN_ONLY S4PIK_M_S4_WAIT   // the first motion without a game script
extern const char *const kPikminMotionName[S4PIK_MOTIONS];
// The article's statuses (the numbers of the probe's items list: `state`).
enum {
    S4PIK_ST_WAIT = 0, S4PIK_ST_WALK = 1, S4PIK_ST_TURN = 2, S4PIK_ST_PLUCK_START = 3, S4PIK_ST_PLUCK_HOP = 4, S4PIK_ST_PLUCK_LAND = 5, S4PIK_ST_RUN = 6, S4PIK_ST_FALL = 8, S4PIK_ST_LANDING = 9, S4PIK_ST_LAND = 10, S4PIK_ST_AIR_JUMP = 13, S4PIK_ST_THROWN_START = 20, S4PIK_ST_FLIGHT = 21,
    S4PIK_ST_THROWN_LAND = 22, S4PIK_ST_LATCH = 23, S4PIK_ST_LET_GO = 24, S4PIK_ST_HI_SET = 54, S4PIK_ST_HI_HOLD = 55, S4PIK_ST_HI_HANG = 56, S4PIK_ST_DEAD = 60,
    // the smashes (S4P-G4, pikmin_smash_f / _hi / _lw) and the Whistle's call (pk_lw_recall)
    S4PIK_ST_S4_WAIT = 15, S4PIK_ST_S4_JUMP = 16, S4PIK_ST_S4_LAND = 17, S4PIK_ST_LW4_WAIT = 18, S4PIK_ST_LW4 = 19, S4PIK_ST_LW_RESPOND = 25,
    S4PIK_ST_LW_JUMP = 26, S4PIK_ST_HI4_WAIT = 27, S4PIK_ST_HI4 = 28, S4PIK_ST_HI4_LAND = 29,
    S4PIK_ST_KNOCKED = 30,   // its death: a latched one a hit knocked off (pk_latch_attack; claim sm4sh.pikmin.latch-knock), or one lost with Olimar
    S4PIK_ST_LOST = 31       // Olimar KO'd: it falls a while before its death (claim sm4sh.pikmin.ko-line)
};

// The fighter's tick (every Olimar): makes the party when the entrance is over, runs the side special's throw, the up special's hold and
// the down special's call, and keeps the lead's colour (Sm4shExt.pik_col[0]) the body's Pikmin scripts read.
void sm4sh_pikmin_tick(World *w, Entity *owner);
// GENERATE_ARTICLE(0) in the Pluck's script: a Pikmin of the next colour comes out of the ground (the party is not full).
void sm4sh_pikmin_pluck(World *w, Entity *owner);
// ArticleModule is_generatable(article 0): fewer than S4PIK_LIVE_MAX Pikmin live (thrown and returning ones count; a lost one does not).
bool sm4sh_pikmin_room(World *w, Entity *owner);
// The colour of the lead Pikmin (0 red .. 4 purple) the smashes, aerials, grab and throws use; red with no party.
u8 sm4sh_pikmin_lead(const Sm4shExt *x);
// The article script of a motion for the lead's colour (red's is Sm4shMotionDef.art; a colour with none uses it too).
ScriptId sm4sh_pikmin_script(const Sm4shMotionDef *m, const Sm4shExt *x);
// A Pikmin article's phases (sm4sh_weapon.c dispatches here for Sm4shWeaponDef.art == S4ART_PIKMIN).
void sm4sh_pikmin_act(World *w, Entity *e);
void sm4sh_pikmin_resolve(World *w, Entity *e);
// Whether the article is a Pikmin latched on a fighter (its hit stops the victim: claim sm4sh.pikmin.latch-hitlag).
bool sm4sh_pikmin_latched(const World *w, const Entity *e);
bool sm4sh_pikmin_stale(const World *w, const Entity *e, f32 *s);   // (a latched one's bites: its latch's staleness)
// The owner went down: the party is made again at its rebirth.
void sm4sh_pikmin_reset(World *w, Entity *owner);
// A fighter was KO'd: the Pikmin latched on it go with it (claim sm4sh.pikmin.latch-ko).
void sm4sh_pikmin_victim_ko(World *w, const Entity *victim);

#endif
