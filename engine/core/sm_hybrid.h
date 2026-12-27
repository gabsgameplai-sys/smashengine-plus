// sm_hybrid.h — hybrid fighters (research/crossgame.md §19): one player whose moves come from several fighters.
//
// A hybrid is a definition (HybridDef): a base fighter and a map from groups (a move or a family of states, named the
// same in every game: SmHyGroup) to donor fighters. The player has one body per fighter it uses (the base first, then
// each donor once); exactly one is active, the others dormant (SM_KIND_DORMANT, SM_BODY_DONOR), as a split match's
// twin (sm_split.h). The active body's own logic picks every next state; when the state it enters starts a group
// another body owns, the player swaps at that transition and that body enters the state itself. A move owns its
// follow-ups until it ends. What a state is (a group's start, a follow-up, or one that never swaps) is the game's;
// the game also does the swap (its state machine is what is interrupted): the core keeps the definition, each
// player's shared counts (jumps) and the bookkeeping every game shares (the active body, hit records, diagnostics).
//
// Determinism: everything is in World.hybrid (POD, explicit padding). Fields named scratch are set and cleared inside
// one entity callback: zero between ticks, so a snapshot never sees them set.
#pragma once
#include "sm_types.h"

typedef struct World World;
typedef struct Entity Entity;
typedef struct Sim Sim;
typedef struct GameModule GameModule;
typedef u16 GameId;   // (as sm_entity.h)

#define SM_HYBRID_PORTS 8    // == SM_MAX_PORTS (sm_world.h)
#define SM_HYBRID_BODIES 4   // == SM_PLAYER_BODIES (sm_world.h): the base and up to three donors
#define SM_HYBRID_RAW 8      // raw per-game states a definition may name
#define SM_HYBRID_NAME 24

// The groups (research/crossgame.md §19.1). The free (actionable) ones first, then the moves, then damage.
typedef enum SmHyGroup {
    SM_HYG_NONE,
    SM_HYG_WAIT, SM_HYG_WALK, SM_HYG_TURN, SM_HYG_DASH, SM_HYG_RUN, SM_HYG_CROUCH, SM_HYG_JUMP, SM_HYG_AIR,
    SM_HYG_LANDING, SM_HYG_SHIELD, SM_HYG_LEDGE,
    SM_HYG_JAB, SM_HYG_FTILT, SM_HYG_UTILT, SM_HYG_DTILT, SM_HYG_DASH_ATTACK, SM_HYG_FSMASH, SM_HYG_USMASH,
    SM_HYG_DSMASH, SM_HYG_NAIR, SM_HYG_FAIR, SM_HYG_BAIR, SM_HYG_UAIR, SM_HYG_DAIR, SM_HYG_NEUTRAL_B, SM_HYG_SIDE_B,
    SM_HYG_UP_B, SM_HYG_DOWN_B, SM_HYG_GRAB, SM_HYG_ROLL, SM_HYG_SPOTDODGE, SM_HYG_AIRDODGE, SM_HYG_TAUNT,
    SM_HYG_DAMAGE,
    SM_HYG_COUNT
} SmHyGroup;
static inline bool hybrid_group_free(u8 g) { return g >= SM_HYG_WAIT && g <= SM_HYG_LEDGE; }

// What entering a state means for the swap (a game's classification of its state ids).
typedef enum SmHyRole {
    SM_HYR_FOLLOW,   // a follow-up (or a state no group starts): stays with the body doing it
    SM_HYR_START,    // starts its group: its owner's
    SM_HYR_STAY,     // never swaps (the entrance, KO and revival, held, thrown)
} SmHyRole;

#define SM_HYG_SLOTS 36      // HybridDef.owner's size: a multiple of 4 >= SM_HYG_COUNT (explicit padding)
_Static_assert(SM_HYG_COUNT <= SM_HYG_SLOTS && SM_HYG_SLOTS % 4 == 0, "HybridDef.owner");
#define SM_HY_BASE 0xFFu     // HybridDef.owner: not mapped (the base's; damage: the active body's)

typedef struct HybridRaw {
    s16 state;               // the game's state id (its common table)
    u8 body;                 // its owner
    u8 _pad;
} HybridRaw;

// A definition as the sim keeps it (and MatchDesc carries, each slot's): POD, explicit padding.
typedef struct HybridDef {
    u8 on;
    u8 nbodies;              // the base and its distinct donors (<= SM_HYBRID_BODIES)
    u8 nraw;
    u8 game;                 // the definition's game (GameId); every body's in this version
    s16 kind[SM_HYBRID_BODIES];  // each body's fighter kind in its game: [0] the base
    u8 body_game[SM_HYBRID_BODIES];  // each body's GameId (== game: same-game only for now, §19.1)
    u8 owner[SM_HYG_SLOTS];  // per group: the body that owns its start, SM_HY_BASE unmapped (past SM_HYG_COUNT: 0)
    HybridRaw raw[SM_HYBRID_RAW];
    u32 hash;                // FNV-1a of the definition file's bytes (the session checksum, a recording)
    char name[SM_HYBRID_NAME];
} HybridDef;

// One port's hybrid state besides its definition.
typedef struct HybridPlayer {
    u8 jumps;                // the player's jumps used, absolute (a body is given min(jumps, its max))
    u8 given;                // what the active body was given when it woke
    u8 defer;                // 1 + a body: a damage swap waiting for the active body to leave hitlag
    u8 cur;                  // the group of the move or free state the active body is in (SmHyGroup; NONE: a
                             // state that never swaps, or none yet)
    u8 phase;                // scratch: the callback the active body is in (the game's own phase codes), 0 none
    u8 swapping;             // scratch: 1 + the body a transition in this callback hands over to
    u8 quiet;                // scratch: the new body runs its own entry or interrupt: no swap from it
    u8 hint;                 // scratch: the group a gate is starting (a fighter's own state: its special, its jump)
    u8 woke;                 // scratch: the phase a body woke in this tick (it skips the rest of that phase); hybrid_step
                             // clears it
    u8 _pad[3];
    s32 msid;                // scratch: the state the redirected transition was entering
    u16 swaps;               // swaps made (diagnostics, tests)
    u16 deferred;            // ... of them, damage swaps
    u32 last_swap;           // the tick of the last swap
} HybridPlayer;

// World.hybrid: on 0 when no port is a hybrid.
typedef struct HybridState {
    u8 on;
    u8 ports;                // bit per hybrid port
    u8 _pad[2];
    HybridDef def[SM_HYBRID_PORTS];
    HybridPlayer p[SM_HYBRID_PORTS];
} HybridState;

// A game's part in hybrids (GameModule.hybrid). NULL: its fighters can't be hybrids.
typedef struct HybridRules {
    // A mapped damage group: hand the player over from the active body e (in a damage state, out of hitlag) to body
    // `to`, carrying the hitstun. False if it can't now (still in hitlag, held): it is tried again next tick.
    bool (*defer)(World *w, Entity *e, Entity *to);
    // The body's jumps used and its most.
    void (*jumps)(const World *w, const Entity *e, s32 *used, s32 *max);
} HybridRules;

// --- the definition -------------------------------------------------------------------------------------------
// A group by its name or an alias (§19.1); -1 with *why for a name refused with a reason (pummel, throws), else NULL.
s32 hybrid_group_parse(const char *name, const char **why);
// A state of game module g by its name in the game's common table (StateDef.name, case-insensitive), -1.
s32 hybrid_state_by_name(const GameModule *g, const char *name);
// The body owning a definition's raw state, -1 if it names none.
s32 hybrid_raw_owner(const HybridDef *d, s32 state);

// --- setup ----------------------------------------------------------------------------------------------------
// After sim_start_match (the base is the port's first body): the definition's donors as dormant bodies
// (SM_BODY_DONOR) in body order, the definition kept. False with err (a missing character, a fighter that brings
// bodies of its own, a port that has bodies already).
bool hybrid_start(Sim *s, s32 port, const HybridDef *def, char *err, size_t errlen);

// --- the frame ------------------------------------------------------------------------------------------------
// The port's hybrid state, NULL if it isn't a hybrid.
HybridPlayer *hybrid_player(World *w, s32 port);
const HybridDef *hybrid_def(const World *w, s32 port);
// e is a hybrid player's active body: its state, else NULL.
HybridPlayer *hybrid_active(World *w, const Entity *e);
// The body (index into the player's bodies) that owns group g's start; -1: the active body keeps it (damage
// unmapped).
s32 hybrid_owner(const World *w, s32 port, u8 g);
// The swap's shared part: `from` (the active body) hands the player to body `to`. The jump count takes what `from`
// did, the hit records of every live hitbox that touched `from` are copied for `to`, `to` becomes the active body
// (`from` dormant), the diagnostics count it. Returns the jumps used `to` is given (min(count, its max)); the game
// copies its own fields before or after, and sets them.
s32 hybrid_handover(World *w, Entity *from, Entity *to);
// After the tick's phases (sim_step): each player with a damage swap waiting hands over once its game allows it.
void hybrid_step(World *w);
