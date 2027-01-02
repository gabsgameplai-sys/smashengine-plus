// sm_sim.h — the simulation interface: a World plus its step context (FRONTEND §3.1, §3.3).
//
// A Sim is what the session layer steps, saves, loads and checksums. It holds:
//   - the step context: the match's MatchAssets (read-only), the oracle source (test harnesses
//     only; NULL in live play), the cosmetic event sink, and diagnostics. None of it is sim
//     state, none of it is snapshotted, and nothing in it may change what the sim computes.
//   - the World: all sim state, a pointer-free POD (sm_world.h).
//
// Hooks receive World*; sim_of(w) recovers the Sim around it, and the helpers below resolve
// handles through it. A World is therefore only ever stepped inside a Sim (sim_init).
//
// Snapshots. A match fixes how many entity slots it may use (the entity cap); a snapshot is
// the World up to the end of entities[cap), so its size is fixed for the match (the session's
// state_size) and small: the entity array is last in World. Slots past nentities are saved too
// (they are deterministic: zero, or a despawned entity's last state) and never read, because
// world_spawn clears a slot before use. Save and load are a memcpy. The bytes are
// position-independent, so a snapshot from one machine or process loads in another Sim built
// from the same MatchAssets, and sim_checksum over them agrees everywhere (little-endian hosts;
// padding is zero because every World starts memset and changes field by field).
//
// Fitting engine/session's SessionSimIface (session.h), with `void *sim` a Sim*:
//   state_size = sim_state_size(sim)                       (after sim_init; fixed)
//   save(sim, buf)      -> sim_save(sim, buf)
//   load(sim, buf)      -> sim_load(sim, buf)
//   step(sim, in, n)    -> memcpy the PadFrames into SmPad[n], then sim_step_pads(sim, pads, n)
//   checksum(sim)       -> sim_checksum(sim)
// and a ReplayRebuild builds tick 0 with sim_init + sim_start_match from the descriptor.
#pragma once
#include <assert.h>
#include <stddef.h>

#include "sm_assets.h"
#include "sm_inopts.h"
#include "sm_start.h"
#include "sm_world.h"

// --- cosmetic events (the rollback contract, ARCHITECTURE §2.1) --------------------------------
// Effects, sounds and rumble leave the sim as events keyed by (tick, entity, seq). A resim
// emits the same events with the same keys; the presentation layer confirms, dedupes or
// cancels them (slosh fx.c). The sim never reads them back.
#define SM_EVENT_ARGS 20
typedef struct SimEvent {
    u32 tick;
    s32 entity;
    u32 seq;             // per entity, per tick
    GameId game;
    u32 kind;            // the game's event kind (e.g. its script opcode)
    u32 nargs;
    u32 args[SM_EVENT_ARGS];
} SimEvent;

typedef struct SimEventSink {
    void (*emit)(void *user, const SimEvent *ev);
    void *user;
} SimEventSink;

#define SIM_WARN_SLOTS 64

typedef struct Sim {
    // --- step context: never snapshotted, never hashed ---
    const MatchAssets *assets;
    OracleSource *oracle;
    SimEventSink events;
    s32 entity_cap;                     // entity slots this match may use (snapshot extent)
    // The most entity slots the World has had in use (world_spawn raises it; nothing lowers it, sim_init included): slots
    // from here up have never been written since the Sim's memory was zeroed, apart from world_init clearing them again.
    // A snapshot ring may copy only the slots below it (fsession.c snap_bytes). Context: never snapshotted, never hashed.
    s32 entity_hw;
    u32 event_seq[SM_MAX_ENTITIES];     // cosmetic-event counters, reset every step
    u32 game_event_seq;                 // ... and the game's own (sim_emit_game: a stage's sounds), keyed apart from the entities'
    u32 warned[SIM_WARN_SLOTS];         // diagnostics already printed (sim_warn_once)
    u32 nwarned;
    u32 magic;
    // The game whose code runs now (world_step and the match flow set it per entity), for the stage view
    // it sees (world_stage: its StageView in a mixed match); 0 = the stage's game. Scratch for that
    // view's moving objects in its units.
    GameId view_game;
    StageObject view_obj[SM_STAGE_OBJ_CAP];
    // Each fighter's body-push extent as the tick began (xg_jostle_other reads these, so a game's jostle
    // meets other games' bodies as they stood whatever the entity order; world_step fills them).
    struct { u8 ok; f32 lo, hi; s32 floor; } xg_jbox[SM_MAX_ENTITIES];
    // Diagnostics of the grabs across games (xgamesim reads them; the sim never does, and a resim counts again):
    // grabs made, grabs xgame.grab_priority HIT WINS made whiff, hits kept for the grabber under BOTH.
    struct { u32 captures, whiffs, deferred; } xg_diag;
    // Hit sounds across games (sm_xhit.h xg_sound_hit; cosmetic, never read by the rules): the game the events emitted now go out
    // as (its GameId + 1; 0: the emitting entity's own), and per entity the tick + 1 up to which its own game's clank sound is
    // muted (a cross-game clank whose one sound another game plays). Cleared by sim_load.
    u8 emit_as;
    u32 xg_clank_mute[SM_MAX_ENTITIES];
    // A split match (sm_split.h): each side's assets (the match's, then its side_b; assets is the one in place) and
    // the side in place now (0 between ticks); each port's pad this tick (sim_step_pads), which a twin waking in
    // the tick's end reads at once.
    const MatchAssets *split_assets[2];
    // A stage cycle (sm_cycle.h): the match's assets, which hold every stage of the cycle; `assets` is the one in place.
    const MatchAssets *cycle_base;
    s32 split_side;
    u8 split_pads;                      // ports whose split_pad is this tick's
    SmPad split_pad[SM_MAX_PORTS];
    // A video-mask match's mask (sm_vmask.h; the frontend owns it, World.vmask.hash names it): read only. NULL otherwise.
    const VMask *vmask;
    // The match's param pack (sm_pack.h, research/ui/modes_and_transitions.md "Param packs"): static for the match, never in
    // the World or its snapshots; every peer holds the same one (its hash is in the match descriptor). NULL: none.
    const struct SmPack *pack;
    // Each port's sim-side input options (sm_inopts.h, research/ui/controls_plan.md §6): the match descriptor's
    // (MatchSlot.input, the room's rules applied), static for the match like the pack, never in the World or its
    // snapshots. sim_init zeroes them (every game's defaults); read them through sm_port_input_opts / sm_entity_input_opts.
    SmInputOpts input_opts[SM_MAX_PORTS];
    // Each port's Mii special-move loadout (sm_mii.h): the descriptor's (MatchSlot.loadout), static for the match like the
    // input options, never in the World or its snapshots. 0 is the default loadout 1111 (and every non-Mii fighter's).
    u8 loadout[SM_MAX_PORTS];
    // Phase probe (tools/phasefind.py): called at the tick's stage boundaries by sim_phase(); NULL = off (a test
    // tool's: the harness's --phases installs it, nothing else does).
    void (*phase)(void *user, const char *name, s32 entity);
    void *phase_user;
    // --- sim state ---
    World world;
} Sim;

#define SIM_MAGIC 0x53494D31u   // "SIM1"
// Upper bound of a snapshot's size (a full World).
#define SIM_STATE_MAX sizeof(World)

// Bind a Sim to its match: world_init on the assets' stage, RNG streams seeded from `seed`
// (0 keeps the engine's default streams), and the entity cap (0 = SM_MAX_ENTITIES; a match of
// four fighters and no articles needs 4). The oracle and event sink start empty.
void sim_init(Sim *s, const MatchAssets *a, u32 seed, s32 entity_cap);
// Bind the match's param pack (it must outlive the match; sim_init clears it, so call this after).
void sim_set_pack(Sim *s, const struct SmPack *p);
// Bind a port's input options for the match (sim_init zeroes them, so call this after; NULL: the defaults). Match setup only.
void sim_set_input_opts(Sim *s, s32 port, const SmInputOpts *o);
// A port's Mii loadout (sm_mii.h's packed byte; out-of-range ports ignored). sim_init zeroes it: every special's first variant.
void sim_set_loadout(Sim *s, s32 port, u8 packed);
// The step context a second Sim on the same match needs to step like `src` (the pack and the input options): a
// scratch Sim that plans ahead or checks a snapshot elsewhere calls this after its sim_init.
void sim_copy_context(Sim *dst, const Sim *src);
// Bytes of a snapshot: fixed once sim_init has run.
size_t sim_state_size(const Sim *s);
// Snapshot the state into buf (sim_state_size bytes); returns that size.
size_t sim_save(const Sim *s, void *buf);
// Restore a snapshot sim_save wrote (from this Sim or any other on the same match and cap).
void sim_load(Sim *s, const void *buf);
// One frame on raw inputs: inputs[port] becomes each fighter's InputRaw (NULL = keep the
// entities' current raw input). Ports are 0..SM_MAX_PORTS-1. No input delay (SmInputOpts.delay is
// sim_step_pads's): the trace harnesses step this way.
void sim_step(Sim *s, const InputRaw *inputs);
// One frame on canonical pads, one per lane (lane = port): each fighter's game module converts
// its lane's pad (GameModule.input_from_pad). Lanes past n, or without a converter, read as
// neutral. A port with an input delay (SmInputOpts.delay) gets its pad that many ticks late
// (World.indelay). This is what a session's step calls.
void sim_step_pads(Sim *s, const SmPad *pads, s32 n);
// Word-wise hash of the state (the bytes sim_save writes).
u64 sim_checksum(const Sim *s);

// --- match flow ------------------------------------------------------------------------------------
typedef struct SimSlot { CharId chr; s32 port; } SimSlot;
// Put each slot's fighter in play at its stage spawn point (GameModule.spawn), facing the stage
// centre, registered as its player's first body, then the other bodies its game gives that fighter
// (GameModule.bodies: Nana, Zelda's Sheik) whose characters the assets have (the frontend loads them,
// fsession_match_key). False if a fighter could not be spawned. With sim_init, this is a match's tick
// 0 (and a ReplayRebuild).
bool sim_start_match(Sim *s, const SimSlot *slots, s32 n);
// Another body for the player at `port` (ARCHITECTURE §2.9; sm_player.h), after sim_start_match: a
// fighter of character chr spawned where the player's active body stands (a PARTNER match.partner.behind (sm_params.def)
// canonical units behind it), registered in `role`; a FORM starts dormant. NULL if it can't be spawned.
Entity *sim_add_body(Sim *s, s32 port, CharId chr, SmBodyRole role);
// The double-fruit testbed (ARCHITECTURE §2.9): a partner copy of the player's character that follows its
// active body, unless the player has a partner already. NULL if it can't be spawned.
Entity *sim_add_partner(Sim *s, s32 port);
// The match's CharId of a game's fighter kind, -1 when not loaded.
s32 sim_char_for(const MatchAssets *a, GameId game, s32 kind);
// Stock rules (a stand-in until each game's KO, rebirth and results rules land): a fighter whose
// position leaves the stage's blast zone (or whose game's own KO check put it out: GameModule.ko)
// loses a stock and respawns (GameModule.respawn) at the
// stage's respawn point, or its spawn point (a game with its own revival flow takes it from
// there: GameModule.reviving); with none left it is out (its entity stops simulating). The state
// is World.rules, so it rolls back.
void sim_rules_enable(Sim *s, s32 stocks);
// A playtest's "place" (docs/PLAYTEST.md; a debug/test entry, called between steps, never by the sim): the player at
// `port`'s active fighter put at (x, y) in its game's units facing `facing` (+1 right, -1 left), speeds zero, hitlag and
// hitstun cleared: standing (Wait) on the floor under the point when there is one within reach, else falling. It is a
// twin's wake (GameModule.split: sm_split.h), so the fighter ends in a valid state of its game; percent, stocks, items
// and shield-ish resources stay. False for a fighter that isn't in play (out, dead or reviving, or its game has no wake).
bool sim_place_fighter(Sim *s, s32 port, f32 x, f32 y, s32 facing);
// The same for one fighter body `e` of the World (a player's partner too: the results handoff puts a winner's bodies on the flat floor), false unless it is a
// fighter in play with its game's wake.
bool sim_place_body(Sim *s, Entity *e, f32 x, f32 y, s32 facing);
// A body that isn't its player's active one was KO'd (a partner: no stock lost): counted in
// MatchRules.body_kos for the frontend's KO credit. The stock rules call it for the generic partner; a
// game with its own KO flow calls it from there (Melee's Nana).
void sim_rules_body_ko(World *w, const Entity *e);
// The match start (sm_start.h): after sim_start_match (and any sim_add_partner), every fighter body begins its
// game's entrance, every game holds what it starts at GO, and the stage's game's countdown runs from this tick
// (the match's first): the fighters' input reads neutral until World.go_tick, the narrator's calls leave as
// SM_EV_NARRATE events. A match without it plays at once.
void sim_countdown_enable(Sim *s);
// The tiebreak rule (sm_world.h SM_TIEBREAK_*) and the seed its draws are keyed by (sim_init sets
// the match's seed; a harness may pick another to try both outcomes of a tie). Match setup only.
void sim_set_tiebreak(Sim *s, u8 tiebreak, u32 seed);

// --- the step context from inside the sim ---------------------------------------------------------
static inline Sim *sim_of(World *w) { return (Sim *)((char *)w - offsetof(Sim, world)); }
static inline const Sim *sim_ofc(const World *w) { return (const Sim *)((const char *)w - offsetof(Sim, world)); }
// Mark a stage boundary of the tick (entity = the one that just ran the stage, or -1): free when off (one test of a
// null pointer). The names are the harness's trace of where in the tick a value changes (docs/PORTING.md "phasefind").
static inline void sim_phase(World *w, const char *name, s32 entity)
{
    Sim *s = sim_of(w);
    if (s->phase) s->phase(s->phase_user, name, entity);
}
// A World used here must live inside its Sim (a by-value World copy has no step context: keep a
// whole Sim instead). Debug builds check the enclosing Sim's magic.
static inline const MatchAssets *world_assets(const World *w)
{
    assert(sim_ofc(w)->magic == SIM_MAGIC);
    return sim_ofc(w)->assets;
}

// A port's Mii loadout for this match (sm_mii.h; 0, the default 1111, for a port out of range) and a fighter's: its player's.
u8 sm_port_loadout(const World *w, s32 port);
static inline u8 sm_entity_loadout(const World *w, const Entity *e) { return sm_port_loadout(w, e->fighter.port); }
// A port's input options for this match (sm_inopts.h; all zero, every game's defaults, for a port out of range).
const SmInputOpts *sm_port_input_opts(const World *w, s32 port);
// A fighter's: its player's (Fighter.port; every body of one player shares them, ARCHITECTURE §2.9). An article
// asks for its owner's port. Fixed for the match: a game module may read it in any phase.
static inline const SmInputOpts *sm_entity_input_opts(const World *w, const Entity *e) { return sm_port_input_opts(w, e->fighter.port); }
// The button a C-stick mode stands for (SmInputOpts.cstick; research/ui/controls_plan.md §3): the C-stick out of its neutral
// zone holds it as the pad's own button would be held, so the game's button mapping applies unchanged. Attack and tilt are
// A (the game module also points the stick the C-stick's way for the press, at a tilt's reach), special B (pointed at full
// reach), jump X, shield R, grab Z. 0 for the modes that are no button (the game's own, smash, off, the C-buttons).
static inline u32 sm_cstick_button(u8 mode)
{
    switch (mode) {
    case SM_CSTICK_TILT: case SM_CSTICK_ATTACK: return SM_BTN_A;
    case SM_CSTICK_SPECIAL: return SM_BTN_B;
    case SM_CSTICK_JUMP: return SM_BTN_X;
    case SM_CSTICK_SHIELD: return SM_BTN_R;
    case SM_CSTICK_GRAB: return SM_BTN_Z;
    default: return 0;
    }
}

static inline const Clip *world_clip(const World *w, ClipId id) { return world_assets(w)->clips[id]; }
static inline const Script *world_script(const World *w, ScriptId id) { return world_assets(w)->scripts[id]; }
static inline const CharData *world_char(const World *w, CharId id) { return world_assets(w)->chars[id]; }
static inline const GameModule *entity_game(const World *w, const Entity *e) { return world_assets(w)->games[e->game]; }
static inline const CharData *entity_char(const World *w, const Entity *e) { return world_char(w, e->fighter.chr); }
// The entity's current StateDef (NULL before any state, or for an unimplemented one).
static inline const StateDef *entity_state(const World *w, const Entity *e)
{
    const GameModule *g = entity_game(w, e);
    if (g && g->entity_state_def) return g->entity_state_def(w, e);
    return g && g->state_def ? g->state_def(e->sm.id) : NULL;
}
// A game's data arena in this match.
static inline const DataArena *world_data(const World *w, GameId game) { return &world_assets(w)->data[game]; }

// The stage as game `game` sees it (sm_assets.h StageView): its own view in a mixed match, else the
// stage. NULL: none (a view that wasn't built is the stage itself).
static inline const StageView *world_view_for(const World *w, GameId game)
{
    const MatchAssets *a = world_assets(w);
    if (!game || game == a->stage_game || game >= SM_GAME_COUNT) return NULL;
    const StageView *v = &a->view[game][w->rules.xg_size ? 1 : 0];
    return v->built ? v : NULL;
}
// Stage geometry as the game whose code runs now sees it (Sim.view_game), NULL if the match has none.
// Object offsets here are the start-of-match ones; queries that need the current ones use
// world_stage_view.
static inline const Stage *world_stage_for(const World *w, GameId game)
{
    const MatchAssets *a = world_assets(w);
    if (!a->stage_game) return NULL;
    const StageView *v = world_view_for(w, game);
    return v ? &v->stage : &a->stage;
}
static inline const Stage *world_stage(const World *w) { return world_stage_for(w, sim_ofc(w)->view_game); }
// The stage as it is this frame: the geometry with the World's object state (StageState), in the units
// of the game whose code runs now.
Stage world_stage_view_for(const World *w, GameId game);
static inline Stage world_stage_view(const World *w)
{
    GameId g = sim_ofc(w)->view_game;
    if (!g) {
        Stage v = world_assets(w)->stage;
        v.objects = (StageObject *)w->stage.obj;
        return v;
    }
    return world_stage_view_for(w, g);
}
// Run the next game code as `game`'s (the stage view it sees); returns the previous view to restore (pass it back
// as is: it carries the split side in place too). In a split match (sm_split.h) the side in place is kept: several
// bodies of one game may be on either side, so code that runs as a body uses sim_view_ent, which puts the body's side
// in place. A returned view (side + 1 in its bits 8..) restores both.
static inline GameId sim_view_as(World *w, GameId game)
{
    Sim *s = sim_of(w);
    GameId prev = (GameId)(s->view_game | (w->split.on ? (GameId)(s->split_side + 1) << 8 : 0));
    s->view_game = (GameId)(game & 0xFFu);
    if (w->split.on && (game >> 8)) split_side_as(w, (s32)(game >> 8) - 1);
    return prev;
}
// The same for a body: its game's view and, in a split, its side's stage.
static inline GameId sim_view_ent(World *w, const Entity *e)
{
    GameId prev = sim_view_as(w, e->game);
    if (w->split.on) split_side_as(w, e->side);
    return prev;
}

// Emit a cosmetic event (see SimEvent). Dropped when no sink is attached.
void sim_emit(World *w, const Entity *e, u32 kind, const u32 *args, u32 nargs);
// A match-wide event of game `game`, not an entity's (entity -1): the system events (sm_start.h SM_EV_*).
void sim_emit_game(World *w, GameId game, u32 kind, const u32 *args, u32 nargs);
// Diagnostics: true the first time `key` is seen by this Sim, so a module can report an
// unimplemented path once. The record is in the step context, not the World: it never
// changes what the sim computes. Keys: (module tag << 24) | the module's own id.
bool sim_warn_once(World *w, u32 key);
