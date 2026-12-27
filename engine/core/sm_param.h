// sm_param.h — the tunable-parameter accessor's recorder (lab mode: "recently used parameters", and the census of
// what the games actually read; research/ui/modes_and_transitions.md "Balance config").
//
// A game's parameter reads go through one accessor per game (Brawl: brawl_ic_basic_f/_i in brawl_psa.c). The accessor
// calls sm_param_note for a value that is data a player could tune (an attribute, a special's constant, a common
// parameter), never for state (a variable, a counter). The recorder remembers, per parameter id, how often it was read,
// the tick of its last read and the last value. It is OFF by default (sm_param_on is false: the call is one branch)
// and never feeds back into the sim: nothing reads the table during a step, so a resim that reads a value again
// only refreshes its last tick. Lab mode turns it on for the "recently used" list; SM_PARAM_CENSUS=PATH turns it on
// for a whole process and appends one line per parameter at exit (tools/param_census.py merges the files).
//
// An id names a parameter: a small game tag (SM_PARAM_GAME_*, never 0), the fighter it belongs to (SM_PARAM_COMMON:
// common to all), a table number (the game's: Brawl 0 = float IC-Basic, 1 = int IC-Basic; Melee: the commit key space,
// SM_PK_MELEE_ATTR / SM_PK_MELEE_MOVE, so the id's table and index are the lab commit's key) and the index in it.
//
// Rollback. A resim reads the same parameters again for ticks already played. The recorder keeps, per parameter, the
// newest tick it was read on (a read for an older tick never moves it back) and counts the distinct ticks a parameter
// was read on: a read counts only when its tick is newer than the newest one seen, so replaying ticks counts nothing
// twice. The per-window count is kept in whole seconds (SM_PARAM_SEC_TICKS ticks, the last SM_PARAM_SECS of them). A
// new match starts its ticks again from 0: the caller clears the recorder then (the lab panel does when the world's tick
// goes back).
#pragma once
#include <stdio.h>

#include "sm_types.h"

typedef u64 SmParamId;
#define SM_PARAM_COMMON 0xFFFFu
enum { SM_PARAM_GAME_BRAWL = 1, SM_PARAM_GAME_MELEE = 2, SM_PARAM_GAME_SSB64 = 3, SM_PARAM_GAME_ENGINE = 0x7F };
enum { SM_PARAM_GAME_SM4SH = 4 };   // (Smash 4's tag: its SM_GAME_* number)
enum { SM_PARAM_GAME_ULTIMATE = 5 };   // (a separate line: each game's lab work adds its own tag)

static inline SmParamId sm_param_id(u32 game, u32 owner, u32 table, u32 index)
{
    return ((u64)(game & 0xFF) << 56) | ((u64)(owner & 0xFFFF) << 40) | ((u64)(table & 0xFF) << 32) | (u64)index;
}
static inline u32 sm_param_game(SmParamId id) { return (u32)(id >> 56) & 0xFF; }
static inline u32 sm_param_owner(SmParamId id) { return (u32)(id >> 40) & 0xFFFF; }
static inline u32 sm_param_table(SmParamId id) { return (u32)(id >> 32) & 0xFF; }
static inline u32 sm_param_index(SmParamId id) { return (u32)id; }

enum { SM_PARAM_SECS = 16, SM_PARAM_SEC_TICKS = 60 };
typedef struct SmParamRec {
    SmParamId id;
    u32 count;       // reads since the recorder was cleared (every read, a resim's too: the census's number)
    u32 last_tick;   // the newest world tick it was read on
    f32 last;        // its value on that tick
    u32 label;       // 0 = none, else an interned string (sm_param_label_text): where it was first read
    u32 ticks;       // the distinct ticks it was read on (a resim adds nothing)
    u32 win;         // sm_param_recent_window's answer: of those, the ticks inside the window
    u32 sec_base;    // the second (tick / SM_PARAM_SEC_TICKS) of last_tick: sec[sec_base % SM_PARAM_SECS] is its bucket
    u32 ctx;         // the context of its newest read (sm_param_ctx: a player and the action its fighter was in), 0 none
    u16 sec[SM_PARAM_SECS];   // distinct ticks read per second, the last SM_PARAM_SECS seconds
} SmParamRec;

extern bool sm_param_on;   // read by the inline check below; set by sm_param_enable
// On or off (lab mode's panel); a census run (SM_PARAM_CENSUS) stays on whatever this is asked.
void sm_param_enable(bool on);
// Reads SM_PARAM_CENSUS once (idempotent); a game calls it when it loads its first fighter.
void sm_param_init(void);
void sm_param_clear(void);
void sm_param_note_slow(SmParamId id, u32 tick, f32 value);
static inline void sm_param_note(SmParamId id, u32 tick, f32 value)
{
    if (sm_param_on) sm_param_note_slow(id, tick, value);
}

// The records, newest read first (ties by id), up to `cap`. Returns how many were written.
u32 sm_param_recent(SmParamRec *out, u32 cap);
// The records read in the last `window` ticks up to `now` (now - window < last_tick <= now), newest first (ties by id), the
// newest `cap` of them, each with `win` set: the distinct ticks it was read on in that window, counted in whole seconds.
// Presentation only (the lab panel's "Recent" list): never called from a step.
u32 sm_param_recent_window(SmParamRec *out, u32 cap, u32 now, u32 window);
u32 sm_param_count(void);
// One "id count last_tick last" line per record (hex id), for the census.
void sm_param_write(FILE *f);

// --- lab mode's grouped chart: actions entered, and what was read in each ---------------------------------------------
// The "recently used" chart groups the parameters by the move that uses them (research/ui/modes_and_transitions.md
// "Action groups"). For that the recorder also keeps, while it is on:
//   * the actions each player's fighter entered (a game calls sm_param_action when a fighter changes state: the game's
//     state id and name), with the newest tick it was entered on and how often; and
//   * for each read, its context: the player whose fighter read it and the action that fighter was in
//     (sm_param_note_in). Per (parameter, context) pair the newest tick, the distinct ticks read on and the value.
// The same rollback rule as the reads: an entry for a tick older than the newest one seen for that player, or one already
// recorded for that tick, is a resim's replay and changes nothing. A read without a context (an engine constant, a game
// that does not say) is noted as before and has ctx 0.
enum { SM_PARAM_PLAYERS = 8 };
static inline u32 sm_param_ctx(u32 player, u32 action) { return ((player & 0xFFu) + 1u) << 16 | (action & 0xFFFFu); }
static inline u32 sm_param_ctx_player(u32 ctx) { return (ctx >> 16) - 1u; }   // (only for ctx != 0)
static inline u32 sm_param_ctx_action(u32 ctx) { return ctx & 0xFFFFu; }

void sm_param_note_in_slow(SmParamId id, u32 tick, f32 value, u32 ctx);
static inline void sm_param_note_in(SmParamId id, u32 tick, f32 value, u32 ctx)
{
    if (sm_param_on) sm_param_note_in_slow(id, tick, value, ctx);
}

typedef struct SmParamAction {
    u32 game;         // SM_PARAM_GAME_*
    u32 owner;        // the fighter's kind (the owner of its parameters' ids)
    u32 player;       // 0..SM_PARAM_PLAYERS-1
    u32 action;       // the game's state id
    u32 name;         // an interned string (sm_param_label_text): the state's name, "KneeBend"
    u32 last_tick;    // the newest tick it was entered on
    u32 count;        // how often it was entered (a resim's replay not counted)
} SmParamAction;
// A fighter of `player` entered `action` (`name` is copied once) on `tick`. Presentation only.
void sm_param_action_slow(u32 game, u32 player, u32 owner, u32 action, const char *name, u32 tick);
static inline void sm_param_action(u32 game, u32 player, u32 owner, u32 action, const char *name, u32 tick)
{
    if (sm_param_on && player < SM_PARAM_PLAYERS) sm_param_action_slow(game, player, owner, action, name, tick);
}
// The actions entered since the recorder was cleared, newest entry first (ties by player, then action). Returns how many.
u32 sm_param_actions(SmParamAction *out, u32 cap);

typedef struct SmParamSeen {
    SmParamId id;
    u32 ctx;          // never 0
    u32 last_tick;    // the newest tick it was read on in this context
    u32 ticks;        // distinct ticks
    f32 last;
} SmParamSeen;
// Every (parameter, context) pair read, newest first (ties by id, then ctx). Returns how many.
u32 sm_param_seen(SmParamSeen *out, u32 cap);

// --- engine and cross-game parameters ----------------------------------------------------------------------------
// Constants of the shared engine (hit formulas, hitlag, units, physics) are not in any game's data, so each is
// declared by name in sm_params.def (an X-macro list: symbol, name, group, label, default, min, max, when). Its id
// is SM_PARAM_GAME_ENGINE, an owner, table 0 and the 32-bit hash of its NAME (not its position: adding or reordering
// entries must not change saved patch sheets). The owner is SM_PARAM_COMMON, or for a cross-game parameter the pair
// (attacker's game, victim's game) from sm_param_pair. The code reads one with sm_param_f(SYMBOL, owner, tick).
typedef enum SmParamWhen {
    SM_PW_LIVE,    // read at the point of use: an edit takes effect on the tick it is applied
    SM_PW_MATCH,   // folded into per-match tables at match start: an edit applies from the next match
} SmParamWhen;

typedef struct SmParamDef {
    const char *name;    // "hit.hitlag.mul": dotted, lower case, unique, never renamed once shipped (it is the id)
    const char *group;   // the lab UI's heading
    const char *label;
    f32 def, min, max;
    u8 when;             // SmParamWhen
    u8 _pad[3];          // explicit, always zero (the layout check forbids implicit padding)
} SmParamDef;

enum {
#define SM_P(sym, name, group, label, def, min, max, when) sym,
#include "sm_params.def"
#undef SM_P
    SM_P_COUNT
};
extern const SmParamDef kSmParams[SM_P_COUNT];

static inline u32 sm_param_pair(u32 attacker_game, u32 victim_game) { return ((attacker_game & 0xFF) << 8) | (victim_game & 0xFF); }
u32 sm_param_name_hash(const char *name);   // FNV-1a, 32 bit, of the name
SmParamId sm_param_engine_id(u32 sym, u32 owner);
// The parameter's value (its default until an overlay applies) and, with the recorder on, a note of the read.
f32 sm_param_f(u32 sym, u32 owner, u32 tick);

// --- mechanic rules (research/rules/knobs.md) ---------------------------------------------------------------------------
// The "rule.*" entries of sm_params.def: a game's own mechanic rule (L-cancel, tripping, the air dodge, the buffer...) that a
// pack can move. The owner is the game it applies to (SM_PARAM_GAME_*; a pack names it "rule.x@brawl", "@melee", "@ssb64",
// "@sm4sh", "@ultimate"; no owner: every game). Every default is a sentinel meaning "the game's own": a count or a value
// below 0 (SM_RULE_NATIVE), a mode of 0, a multiplier of 1. A game asks at the point of use with the symbol (an index: no
// string lookup) and keeps its own behaviour when the answer is the sentinel, so with no pack and no edit the read costs
// sm_param_f's few compares and the game runs exactly as before. Deterministic (the edit table is in the World, the pack is
// the match's) and in rollback through the edit table.
#define SM_RULE_NATIVE (-1.0F)
static inline f32 sm_rule_f(u32 sym, u32 game, u32 tick) { return sm_param_f(sym, game, tick); }
// A count rule: its whole value, or `native` when it is the sentinel (below 0).
static inline s32 sm_rule_i(u32 sym, u32 game, u32 tick, s32 native)
{
    f32 v = sm_param_f(sym, game, tick);
    return v < 0.0F ? native : (s32)(v + 0.5F);
}
// The rule owners' names in a pack ("brawl"...), NULL for a number that is no game.
const char *sm_rule_owner_name(u32 game);
bool sm_rule_owner_index(const char *text, u32 *game);
bool sm_param_is_rule(u32 sym);   // a registry entry named "rule.*" (not hot: the pack reader and the panel ask it)

// --- developer override ---------------------------------------------------------------------------------------------
// For testing non-default values before an overlay exists. The environment variable SM_PARAM_OVERRIDE
// ("name=value,name@PAIR=value,...": a registry name, an optional owner as 4 hex digits, attacker's game << 8 | victim's
// game, e.g. @0302; a bare name applies to every owner) is read once per process, the first time sm_param_f runs.
// sm_param_f then returns a matching override (an exact owner's before a bare one's), clamped into [min, max]. Tests set
// the same table with sm_param_override_set (owner -1: every owner) and clear it with sm_param_override_clear (which also
// drops what the environment gave). Not synced: two netplay peers with different values desync. Unset, the cost is one
// compare per sm_param_f.
void sm_param_override_set(const char *name, s32 owner, f32 value);
void sm_param_override_clear(void);

// --- committed parameters: the lab mode's sim state ----------------------------------------------------------------
// Lab mode (research/ui/modes_and_transitions.md) edits parameters in play. A committed value is sim state, not a
// process setting: it lives in the World (World.params), so a snapshot saves it, a rollback to before the commit undoes
// it, and the desync checksum covers it. It holds only the edits made during this match, over the match's param pack
// (research/ui/modes_and_transitions.md "Param packs"), which is static for the match and is not in the World. The table is POD with a fixed capacity (the snapshot size never changes),
// sorted by (sym, owner) so a lookup is a binary search and the same commits in any order give the same bytes.
// A commit names an engine parameter (sm_params.def) and an owner, or SM_PARAM_OWNER_ALL for every owner.
//
// The reads in sm_param_f see this table through a binding that world_step sets for the length of a tick and clears
// at its end (a read outside a tick sees only the defaults and the developer override). Precedence: a committed
// exact owner, a committed all-owners value, the match's param pack (sm_pack.h; its exact owner, then all owners), the
// developer override, the default; each clamped into [min, max] (a pack's values were, when it was read).
extern bool sm_pack_active;   // a non-empty pack is bound (sm_pack_bind): the one compare sm_param_f pays without one
bool sm_pack_lookup_bound(u32 sym, u32 owner, f32 *out);
enum { SM_PARAM_COMMIT_CAP = 256, SM_PARAM_OWNER_ALL = 0xFFFFFFFFu };

// The key of a commit (ParamCommit.sym) is an index into the registry (below SM_P_COUNT) or a game's own tunable: a key
// space in the top byte (SM_PK_*) and an index in the low 24 bits. A game registers a checker for its space; a commit
// to a space with none (a build without that game) is refused. The checker is the only judge of what is tunable and how
// far: it rejects an index that is not a tunable and clamps the value, from the key alone (every peer must reach the
// same verdict without the game's data).
enum { SM_PK_SHIFT = 24, SM_PK_MELEE_ATTR = 1, SM_PK_MELEE_MOVE = 2, SM_PK_MELEE_EXT = 3 };   // (EXT: recorder ids only, no key space yet)   // Melee: ftCo_DatAttrs byte offset / a hitbox command's argument; owner = the fighter's kind
enum { SM_PK_SSB64_ATTR = 4, SM_PK_SSB64_MOVE = 5 };   // SSB64: FTAttributes byte offset / a hitbox, weapon or throw argument (ssb64_tune.h); owner = the fighter's nFTKind
// Brawl (engine/games/brawl/brawl_tune.c): the IC-Basic float / int tables (index = the IC number; owner = the fighter's kind for its own
// attributes and special constants, SM_PARAM_COMMON for the common parameters), and the arguments of a hitbox command (index = variant << 23
// | the event's slot (byte offset in its moveset data / 8) << 4 | the argument; owner = the fighter's kind, SM_PARAM_COMMON for Fighter.pac's)
enum { SM_PK_BRAWL_IC_F = 6, SM_PK_BRAWL_IC_I = 7, SM_PK_BRAWL_MOVE = 8 };
// Brawl's motion timing (brawl_tune.c "motion timing"): a subaction's animation clock (and the scripts that count on it) sped up or
// slowed down between knots on its frames. Index = variant << 23 | subaction << 4 | field (2k: knot k+1's frame, 2k+1: the multiplier up
// to it); owner = the fighter's kind.
enum { SM_PK_BRAWL_TIME = 15 };
// Smash 4 (engine/games/sm4sh/sm4sh_tune.c): owner = the fighter's kind in the 1.1.7 table (a weapon's boxes: the kind | (weapon def + 1) << 8)
//   SM4SH_FP    fighter_param.bin field k (index k), or a fighter_param_vl value (bit 23, group << 16 | flat index in the group)
//   SM4SH_CP    fighter_param_common.bin field k (owner SM_PARAM_COMMON)
//   SM4SH_MOVE  an ACMD hitbox / throw command's argument: (command byte offset / 4) << 5 | slot, bit 23 = the command is in the
//               common script file (owner SM_PARAM_COMMON)
enum { SM_PK_SM4SH_FP = 9 };
enum { SM_PK_SM4SH_CP = 10 };
enum { SM_PK_SM4SH_MOVE = 11 };
enum { SM_PK_SPACES = 32 };   // key spaces: the numbers below this (sm_param_keyspace)
// Ultimate (ult_tune.h): 12 = a fighter's fighter_param value (index: the allow-list's position), 13 = a fighter's vl.prc value (index: a 24-bit
// fold of the group and name hashes), 14 = an ATTACK event's argument (event ordinal << 4 | argument); owner = the fighter's kind.
enum { SM_PK_ULT_FP = 12, SM_PK_ULT_VL = 13, SM_PK_ULT_MOVE = 14 };   // (its own line: a merge here is keep-both)
#define SM_PK(space, index) ((u32)(space) << SM_PK_SHIFT | ((u32)(index) & 0xFFFFFFu))
typedef enum SmParamCommitResult {
    SM_PC_OK,
    SM_PC_BAD_SYM,    // not a registry symbol
    SM_PC_BAD_VALUE,  // NaN or infinite
    SM_PC_FULL,       // a new entry, and the table is at capacity
} SmParamCommitResult;

// A key space's callbacks. `check` judges a commit (above); the rest give its keys and owners names, for the param packs'
// files (sm_pack.h): "<name>" or "<name>@<owner>", the name unique across the spaces and engine registry, never renamed
// once shipped. An owner is optional on the wire (SM_PARAM_OWNER_ALL).
typedef struct SmParamKeySpace {
    bool (*check)(u32 index, f32 *value);                            // false: not a tunable; else *value is clamped in place
    bool (*name)(u32 index, char *out, size_t cap);                  // the index's name; false if it has none
    bool (*index)(const char *name, u32 *index);                     // the inverse; false if this space does not know it
    bool (*owner_name)(u32 owner, char *out, size_t cap);            // an owner as text ("fox"); false: print it as hex
    bool (*owner_index)(const char *text, u32 *owner);               // the inverse; false: not an owner of this space
} SmParamKeySpace;
void sm_param_keyspace_register(u32 space, const SmParamKeySpace *ks);
const SmParamKeySpace *sm_param_keyspace(u32 space);   // NULL when none is registered
// What sm_param_commit accepts, without storing it: the registry range or the space's checker (the value is clamped in
// place). SM_PC_OK, SM_PC_BAD_SYM or SM_PC_BAD_VALUE.
SmParamCommitResult sm_param_validate(u32 sym, f32 *value);

typedef struct ParamCommit {
    u32 sym;     // SM_P_* index into kSmParams (never 0)
    u32 owner;   // SM_PARAM_COMMON, a pair from sm_param_pair, or SM_PARAM_OWNER_ALL
    f32 value;   // already clamped into the parameter's range
} ParamCommit;

typedef struct ParamState {
    u32 n;
    u32 _pad;            // explicit, always zero: keeps the table a multiple of 8 bytes, so World has no implicit padding
    ParamCommit e[SM_PARAM_COMMIT_CAP];
} ParamState;



// Set (sym, owner) to value, clamped into the parameter's range. An existing entry is replaced; a new one is inserted in order.
SmParamCommitResult sm_param_commit(ParamState *p, u32 sym, u32 owner, f32 value);
// Drop the entry for (sym, owner), back to the default. True when there was one.
bool sm_param_commit_clear(ParamState *p, u32 sym, u32 owner);
// The committed value for (sym, owner) (an exact owner's first, then the all-owners one); false when none.
bool sm_param_committed(const ParamState *p, u32 sym, u32 owner, f32 *out);
// What sm_param_f reads during a tick; world_step binds its World's table and unbinds it (NULL) when the tick ends. Tests
// that call sm_param_f without stepping a World bind one themselves.
void sm_param_bind(const ParamState *p);

// --- move-level parameters (table 2) -----------------------------------------------------------------------------
// The literal arguments of the events of a move's script (a hitbox's damage, angle, knockback, size; a Set Momentum's
// speeds; a rate...). Games with scripted moves note them as SM_PARAM_T_MOVE ids.
//
//   owner  the fighter's kind (Brawl: ftKind) whose archive holds the event, or SM_PARAM_COMMON for an event in the
//          shared common archive (Fighter.pac: every fighter that runs that script reads the same parameter)
//   index  bits  4..0   arg    the argument's position in the event (0..31), counting from the first
//          bits  6..5   lane   0 the whole argument; 1 / 2 the high / low signed 16 bits of a packed one (an Offensive
//                              Collision's knockback growth / weight knockback are one word; shield damage / base are one);
//                              3 only in a census run (SM_PARAM_CENSUS_VARS): the argument was a variable, not a literal
//          bit   7      reserved, 0 (Brawl sets it on the events lab mode can edit: a hitbox command, key space SM_PK_BRAWL_MOVE)
//          bits 29..8   slot   the event's byte offset in its archive's data, divided by 8 (22 bits: 32 MB)
//          bits 31..30  reserved, 0
//
// What the slot means. A script is a list of 8-byte events in a file; the file never changes (it is the game's data),
// so an event's offset names it on every machine and in every build, with no dependence on how our translator lays
// out its own code or on which move reached it. That is also its tradeoff: an event that several moves run (a
// subroutine called from many scripts, a block two subactions share, a common script) is ONE parameter and tuning
// it changes all of them; the "recently used" list shows it once, labelled with the first script that read it. An
// event inside a loop is one parameter however often it runs. The same hitbox written twice in a script is two
// parameters (two events). Two fighters never share an id except through the common archive. The offset is not
// human-readable by itself: the label (sm_param_label_text) carries the script's name, the offset and the event's
// module and code ("luigi sub 0x0A5 AttackS3S ev@0x1C40 0600"), and a game's tool maps an offset back to scripts (Brawl: brawltool script prints each
// event's offset). A patch sheet is keyed by the id, with the label as a comment.
enum { SM_PARAM_T_MOVE = 2 };
enum { SM_PARAM_MOVE_SLOT_BITS = 22, SM_PARAM_MOVE_LANE_WHOLE = 0, SM_PARAM_MOVE_LANE_HI = 1, SM_PARAM_MOVE_LANE_LO = 2 };

static inline u32 sm_param_move_index(u32 slot, u32 lane, u32 arg)
{
    return (slot & ((1u << SM_PARAM_MOVE_SLOT_BITS) - 1)) << 8 | (lane & 3u) << 5 | (arg & 31u);
}
static inline SmParamId sm_param_move_id(u32 game, u32 owner, u32 slot, u32 lane, u32 arg)
{
    return sm_param_id(game, owner, SM_PARAM_T_MOVE, sm_param_move_index(slot, lane, arg));
}
static inline u32 sm_param_move_slot(u32 index) { return index >> 8 & ((1u << SM_PARAM_MOVE_SLOT_BITS) - 1); }
static inline u32 sm_param_move_lane(u32 index) { return index >> 5 & 3u; }
static inline u32 sm_param_move_arg(u32 index) { return index & 31u; }

// A record's label: set once (the first caller wins) while the recorder is on; NULL when none. The text is copied.
void sm_param_set_label(SmParamId id, const char *label);
bool sm_param_has_label(SmParamId id);
const char *sm_param_label_text(u32 label);
