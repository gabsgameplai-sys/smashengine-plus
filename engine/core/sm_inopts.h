// sm_inopts.h — a player's sim-side input options and the room's rules over them (research/ui/controls_plan.md §2, §6).
//
// Two kinds of controls option exist (the plan's §2): LOCAL ones (button remaps, deadzone, rumble) apply before the wire and
// never reach the sim; SIM ones (the buffer, the hold buffer, the short-hop macro, tap jump, the C-stick's mode and smash
// hold, A+B smash, stick sensitivity, the layout, Melee's UCF) change how a fighter's game reads its pad, so every peer
// and every replay must apply the same values. SmInputOpts carries the sim ones: resolved from the player's controls
// profile for the game of their fighter, copied into their MatchSlot (fsession.h) when the match's descriptor is made,
// then bound to the Sim for the match (sim_set_input_opts, sm_sim.h). It is fixed for the match: not per-tick state, never
// in the World or its snapshots (like the param pack: the descriptor names it, every peer holds the same).
//
// Every field's zero means "the game's own default", so a zeroed struct is each game as it shipped (and as the traces
// check: trace tests never set an option). The buffer in a pack (pack_buffer) is read only under a param pack that takes
// the buffer over (sm_pack.h [controls]); no trace or suite runs under one. One layout for every game; each game reads only what applies to it (Melee
// ignores the buffer, SSB64 the hold buffer, ...).
//
// The room's rules (SmInputRule): per option, PLAYERS CHOOSE (the slot keeps the player's value), EVERYONE GAME DEFAULT
// (0) or FORCED (the rule's value), applied over every slot when the descriptor is made (sm_inopts_apply_rule).
#pragma once
#include "sm_types.h"

typedef struct SmInputOpts {
    u8 buffer;      // buffer frames: 0 the game's own, else 1..SM_INOPT_BUFFER_MAX (a press counts within the last N frames,
                    // the current one included: 1 = no buffer; Smash 4 / Ultimate ship 10, Brawl its 10-frame controller log)
    u8 set;         // SM_INF_* bits: the flag is set by the player (clear: the game's own default, whatever `on` holds)
    u8 on;          // SM_INF_* bits: a set flag's value (1 on, 0 off); bits not in `set` are 0
    u8 cstick;      // SM_CSTICK_*: what the C-stick does (0 the game's own)
    u8 sens;        // SM_SENS_*: stick sensitivity (Ultimate's high / medium / low; 0 the game's own)
    u8 layout;      // SM_LAYOUT_*: the button layout the game reads (SSB64: GameCube or classic N64; 0 the game's own:
                    // SSB64's is the GameCube one, controls_plan.md §4.1)
    u8 pack_buffer; // the buffer under a param pack that takes the buffer over (its [controls] section, sm_pack.h; Brawl's
                    // "BUFFER IN A PACK" row, controls_plan.md §4.3.1): 0 the row's default, OFF (1 frame: no buffer); 1..
                    // SM_INOPT_BUFFER_MAX frames; SM_INOPT_PACKBUF_GAME the game's own. Read only when the match starts
                    // (sm_inopts_take_pack), which replaces `buffer` with it; no game module reads it
    u8 delay;       // input delay in ticks, 0..SM_INOPT_DELAY_MAX (0: none, every game's default; was _pad until 2026-12-18):
                    // the player's pad reaches their fighter this many ticks after it was entered, as Smash 4 and Ultimate
                    // felt on their consoles (about 6-7 frames). Opt-in per player and per game, so one player's lag never
                    // touches another's. Applied by the sim for every game alike (sim_step_pads: a ring in World.indelay,
                    // snapshotted); no game module reads it, and a room has no rule over it (sm_inrule_own)
} SmInputOpts;
_Static_assert(sizeof(SmInputOpts) == 8, "SmInputOpts is 8 bytes, no implicit padding");

// The flags (SmInputOpts.set / .on).
enum {
    SM_INF_HOLD_BUFFER = 1u << 0,    // a held button keeps its command buffered past its life (Ultimate; off = Smash 4's behaviour)
    SM_INF_SHORTHOP_MACRO = 1u << 1, // jump + attack together forces a short hop (Ultimate)
    SM_INF_TAP_JUMP = 1u << 2,       // stick up jumps (every game ships it on)
    SM_INF_CSTICK_HOLD = 1u << 3,    // holding the C-stick charges its smash (Ultimate's default; Melee / Brawl no hold)
    SM_INF_AB_SMASH = 1u << 4,       // A and B together make a smash attack (an addition for Smash 4; Ultimate's own)
    SM_INF_UCF = 1u << 5,            // Melee: the Universal Controller Fix, Slippi's 0.84 (controls_plan.md §4.2.1)
    SM_INF_ALL = 0x3Fu,
};
#define SM_INOPT_BUFFER_MAX 30
// SmInputOpts.delay's largest value (the user's range, 2026-12-18): World.indelay's ring holds this many pads per port.
#define SM_INOPT_DELAY_MAX 10
// SmInputOpts.pack_buffer's "the game's own buffer" (its 0 is the row's default, no buffer).
#define SM_INOPT_PACKBUF_GAME (SM_INOPT_BUFFER_MAX + 1)
// SmInputOpts.cstick. 0 the game's own (SSB64: its layout's, directional smash on the GameCube one, the C-buttons on the
// classic N64 one; the others: smash).
enum { SM_CSTICK_DEFAULT, SM_CSTICK_SMASH, SM_CSTICK_TILT, SM_CSTICK_SPECIAL, SM_CSTICK_ATTACK, SM_CSTICK_JUMP, SM_CSTICK_SHIELD,
       SM_CSTICK_GRAB, SM_CSTICK_OFF, SM_CSTICK_CBUTTONS, SM_CSTICK_COUNT };
// SmInputOpts.sens.
enum { SM_SENS_DEFAULT, SM_SENS_HIGH, SM_SENS_MEDIUM, SM_SENS_LOW, SM_SENS_COUNT };
// SmInputOpts.layout.
enum { SM_LAYOUT_DEFAULT, SM_LAYOUT_GAMECUBE, SM_LAYOUT_N64, SM_LAYOUT_COUNT };

// The options one by one (a room rule's index, the profile's and the command line's names). Each option's value is an
// integer whose 0 is the game's default: a flag is 0 default, 1 off, 2 on (SM_INV_*); the buffer its frame count; the
// enums their SM_CSTICK_* / SM_SENS_* / SM_LAYOUT_* value; the input delay its ticks. The exception is the buffer in a pack
// (SM_INOPT_PACK_BUFFER), whose 0 is its row's default, no buffer (SmInputOpts.pack_buffer).
typedef enum SmInOpt {
    SM_INOPT_BUFFER, SM_INOPT_HOLD_BUFFER, SM_INOPT_SHORTHOP_MACRO, SM_INOPT_TAP_JUMP, SM_INOPT_CSTICK_HOLD, SM_INOPT_AB_SMASH,
    SM_INOPT_UCF, SM_INOPT_CSTICK, SM_INOPT_SENS, SM_INOPT_LAYOUT, SM_INOPT_PACK_BUFFER, SM_INOPT_DELAY, SM_INOPT_COUNT
} SmInOpt;
#define SM_INOPT_BIT(opt) (1u << (u32)(opt))
enum { SM_INV_DEFAULT = 0, SM_INV_OFF = 1, SM_INV_ON = 2 };

// An option's value (0: the game's default) and its setting; set clamps nothing: an out-of-range value is refused (false).
s32 sm_inopts_get(const SmInputOpts *o, SmInOpt opt);
bool sm_inopts_set(SmInputOpts *o, SmInOpt opt, s32 v);
// The largest value an option takes (its smallest is 0).
s32 sm_inopt_max(SmInOpt opt);
// A flag option's SM_INF_* bit, 0 for the others.
u8 sm_inopt_flag(SmInOpt opt);
// The option's name ("buffer", "hold", "shorthop", "tapjump", "cstick_hold", "ab_smash", "ucf", "cstick", "sensitivity",
// "layout", "pack_buffer", "delay") and the option a name gives (-1 none).
const char *sm_inopt_name(SmInOpt opt);
s32 sm_inopt_find(const char *name, size_t len);
// A value's text ("default", "on" / "off", a buffer's number, "smash" / "tilt" / ..., "high" / ..., "gamecube" / "n64") into
// out, and a text's value (-1 when it is not one of the option's; "0" and "default" are 0, and a flag takes 1/0, true/false).
const char *sm_inopt_value_name(SmInOpt opt, s32 v, char *out, size_t n);
s32 sm_inopt_parse_value(SmInOpt opt, const char *text, size_t len);
// Zero what is out of range or inconsistent (bits past SM_INF_ALL, `on` bits not in `set`, a buffer past the maximum, an
// unknown enum, the padding): a value from the wire or a file is sanitized before it is used.
void sm_inopts_sanitize(SmInputOpts *o);
// All defaults (every field 0).
static inline bool sm_inopts_is_default(const SmInputOpts *o)
{
    return !o->buffer && !o->set && !o->on && !o->cstick && !o->sens && !o->layout && !o->pack_buffer && !o->delay;
}
// A flag's effective value: the player's when set, else `game_default` (the game module's own).
static inline bool sm_inopts_flag(const SmInputOpts *o, u8 flag, bool game_default)
{
    return (o->set & flag) ? (o->on & flag) != 0 : game_default;
}
// The trace harnesses' pins (sm_harness.c): an option whose engine default differs from the game as it shipped and as the
// emulator traces record it is set to the shipped game's value, unless the run set it (--input-opts). Today Melee's UCF:
// on by default as Slippi plays (controls_plan.md §4.2.1), off in every trace; and SSB64's layout: the GameCube one by
// default (controls_plan.md §4.1), the classic N64 one in every trace (a harness feeding canonical pads, xgamesim and
// ssb64sim --bench, reads them as the N64 pad mapping they were written for; the trace scenarios feed N64 input as it is).
static inline void sm_inopts_pin_recorded(SmInputOpts *o)
{
    if (!(o->set & SM_INF_UCF)) o->set |= SM_INF_UCF, o->on &= (u8)~SM_INF_UCF;
    if (o->layout == SM_LAYOUT_DEFAULT) o->layout = SM_LAYOUT_N64;
}
// The buffer's frame count: the player's, else `game_default`.
static inline s32 sm_inopts_buffer(const SmInputOpts *o, s32 game_default) { return o->buffer ? (s32)o->buffer : game_default; }

// --- a param pack's controller rules (sm_pack.h [controls], research/ui/controls_plan.md §4.3.1) ---------------------------
// The option a pack can take over gives its "in a pack" option (the value a player plays under such a pack): the buffer's
// is SM_INOPT_PACK_BUFFER. -1 for an option no pack can take over (none has an "in a pack" value yet).
s32 sm_inopt_pack_option(SmInOpt opt);
// Under a pack whose [controls] take over the options in `controls` (SM_INOPT_BIT per option): each such option gets its
// "in a pack" value (the buffer: pack_buffer's 0 one frame, SM_INOPT_PACKBUF_GAME 0, else its frames). Done once the room's
// rules are applied (sm_inopts_apply_rule writes a rule over the buffer into pack_buffer too, so the room still wins).
// Idempotent: pack_buffer is kept.
void sm_inopts_take_pack(SmInputOpts *o, u32 controls);

// "buffer=3,hold=off,..." (names and values as above) into *o over what it holds. 0, or -1 with err.
int sm_inopts_parse(SmInputOpts *o, const char *text, char *err, size_t errlen);
// The options that are not the default as "buffer=3,hold=off" ("" when all are). Returns out.
const char *sm_inopts_format(const SmInputOpts *o, char *out, size_t n);

// --- the room's rules --------------------------------------------------------------------------------------------------------
enum { SM_INRULE_CHOOSE = 0, SM_INRULE_DEFAULT = 1, SM_INRULE_FORCE = 2, SM_INRULE_MODES };
// A new room's mode for every option: players choose (decided 2026-12-08, controls_plan.md §9).
#define SM_INRULE_NEW_ROOM SM_INRULE_CHOOSE
typedef struct SmInputRule {
    u8 mode[SM_INOPT_COUNT];    // SM_INRULE_* per SmInOpt
    u8 value[SM_INOPT_COUNT];   // the forced value (SM_INRULE_FORCE), an option value as sm_inopts_get's
                                // (the two bytes of padding went to the input delay's entries, 2026-12-18)
} SmInputRule;
_Static_assert(sizeof(SmInputRule) == 24, "SmInputRule has no implicit padding");

// Every option in `mode` (a new room: SM_INRULE_NEW_ROOM), no forced values.
void sm_inrule_init(SmInputRule *r, u8 mode);
// The option the room's rule over `opt` is: its own, except the buffer in a pack's, which is the buffer's (a room has no
// rule of its own for it: the buffer's DEFAULT or FORCE decides it too, sm_inopts_apply_rule).
static inline SmInOpt sm_inrule_option(SmInOpt opt) { return opt == SM_INOPT_PACK_BUFFER ? SM_INOPT_BUFFER : opt; }
// The room has a rule of its own for the option (the rules page lists it): every option but the buffer in a pack and the
// input delay (a player's own lag, opt-in, decided 2026-12-18: always the player's, so its mode stays CHOOSE).
static inline bool sm_inrule_own(SmInOpt opt) { return opt < SM_INOPT_COUNT && opt != SM_INOPT_PACK_BUFFER && opt != SM_INOPT_DELAY; }
// The room sets the option (DEFAULT or FORCE): the controls screen shows "set by room" next to it.
static inline bool sm_inrule_sets(const SmInputRule *r, SmInOpt opt)
{
    return opt < SM_INOPT_COUNT && r->mode[sm_inrule_option(opt)] != SM_INRULE_CHOOSE;
}
// One option's rule (a forced value out of range is refused: false; so is any rule but CHOOSE for the buffer in a pack).
bool sm_inrule_set(SmInputRule *r, SmInOpt opt, u8 mode, s32 value);
// The rule over a player's options: DEFAULT options become 0, FORCED ones the rule's value, the others are kept. A rule
// over the buffer also sets the buffer in a pack (DEFAULT: SM_INOPT_PACKBUF_GAME; FORCE v: v, or SM_INOPT_PACKBUF_GAME for
// 0), so a room's rule wins under a pack that takes the buffer over.
void sm_inopts_apply_rule(SmInputOpts *o, const SmInputRule *r);
// Zero what is out of range (an unknown mode becomes CHOOSE, a forced value out of range DEFAULT, the buffer in a pack CHOOSE).
void sm_inrule_sanitize(SmInputRule *r);
// "NAME=force:VALUE", "NAME=default" or "NAME=choose" (comma-separated, several) into *r over what it holds. 0, or -1 with err.
int sm_inrule_parse(SmInputRule *r, const char *text, char *err, size_t errlen);
// The options not on `base_mode` as "buffer=force:1,ucf=default" ("" when none). Returns out.
const char *sm_inrule_format(const SmInputRule *r, u8 base_mode, char *out, size_t n);
