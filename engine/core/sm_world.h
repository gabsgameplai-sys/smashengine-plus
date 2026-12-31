// sm_world.h — the match: entities, the frame pipeline, game modules, states, RNG, oracles.
// ARCHITECTURE §2.2 (frame), §2.4 (states), §4 (rules interface), §4.6/§5.1 (RNG, oracles).
//
// World is the sim state and nothing else: a fixed-size POD with no pointers, so a snapshot is
// a memcpy that is valid on any machine (§2.1, the rollback contract). What the sim reads but
// never changes (game modules, characters, clips, scripts, stage geometry) is in the match's
// MatchAssets, named by handles; the oracle and cosmetic output are in the step context. Both
// live in the Sim that owns the World (sm_sim.h), and a World is only ever stepped inside one.
#pragma once
#include <stdio.h>

#include "sm_entity.h"
#include "sm_inopts.h"
#include "sm_env.h"
#include "sm_param.h"
#include "sm_beat.h"
#include "sm_vmask.h"
#include "sm_hybrid.h"
#include "sm_piece.h"
#include "sm_split.h"
#include "sm_cycle.h"
#include "sm_xhit.h"

#define SM_MAX_ENTITIES 64
#define SM_MAX_PORTS 8

typedef struct MatchAssets MatchAssets;
typedef struct SmWriter SmWriter;
typedef struct SmReader SmReader;

// --- oracle points (§5.1) -------------------------------------------------------------------
// A test harness can serve recorded values for named points instead of letting the engine
// compute them. In normal play there is no source and every oracle() call returns false.
typedef struct OracleSource OracleSource;
typedef struct OracleSource {
    // Returns true and fills *out (size bytes) if the trace has a value for this point.
    bool (*get)(OracleSource *src, s32 entity, const char *point, u32 tick, void *out, size_t size);
    void *user;
} OracleSource;

// --- RNG (§4.6): one service, draws named by purpose ---------------------------------------
typedef struct Rng { u32 gameplay, cosmetic; } Rng;
u32 rng_gameplay(World *w, s32 entity, const char *purpose, u32 range); // [0, range)
u32 rng_cosmetic(World *w, u32 range);

// --- characters ---------------------------------------------------------------------------
// A character's read-only data for one match (the game module's struct starts with this).
// Owned by MatchAssets; entities name it by CharId.
struct CharData {
    const char *name;    // static string from the game's fighter table
    s32 kind;            // the game's own fighter id (SSB64 nFTKind, Melee FighterKind)
    GameId game;
    u8 _pad[2];
};

// --- states (§2.4) ---------------------------------------------------------------------------
typedef void (*StateHook)(World *w, Entity *e);

struct StateDef {
    const char *name;    // core vocabulary name ("Wait", "Dash", ...) or the game's own
    s32 native_id;       // the game's id, for traces
    s32 move;            // index into the character's move table (animation + scripts), -1 = none
    StateHook update, interrupt, physics, map; // any may be NULL
};

// --- players and their bodies (ARCHITECTURE §2.9, sm_player.h) -----------------------------------
// A player (a port: one input stream, one stock count, one HUD slot, one line of KO credit) owns one
// or more fighter bodies. Exactly one is the player's *active* body: it takes the pad, the HUD shows
// it and its KO costs a stock. The others are:
//   PARTNER    a second body in play, driven by the active body's delayed input (Melee's Nana, the
//              double-fruit testbed); hit, damaged and KO'd on its own; its KO costs no stock
//   FORM       another character of the player, parked (SM_KIND_DORMANT) until a swap makes it the
//              active body (Zelda <-> Sheik, Pokemon Trainer's Pokemon, Pyra <-> Mythra)
//   COMPANION  a body the player's character drives through its own code (Rosalina's Luma): in play
//              with the pad, hit, damaged and KO'd on its own; its KO costs no stock and the game
//              brings it back (the stock rules leave it alone)
//   TWIN       a split match's body on the other side (sm_split.h): dormant until the player crosses the line;
//              then it is the active body and the one it replaced the twin. A to-the-beat match's other fighters
//              (sm_beat.h) are TWINs too, woken in turn on the beat. No game's own swap takes it.
//   DONOR      a hybrid's other fighter (sm_hybrid.h): dormant until a state it owns starts; then it is the active
//              body. No game's own swap takes it.
typedef enum SmBodyRole { SM_BODY_LEADER, SM_BODY_PARTNER, SM_BODY_FORM, SM_BODY_COMPANION, SM_BODY_TWIN, SM_BODY_DONOR } SmBodyRole;
#define SM_PLAYER_BODIES 4
#define SM_FOLLOW_FRAMES 16  // the follow ring: a partner may lag its leader by up to 15 frames
#define SM_FOLLOW_DELAY 6    // the generic follow's lag, the one Melee's Nana ends up with (sm_player.c)

// One frame of the active body as a partner follows it: its input (in the game's own units: the raw
// pad for the generic follow, Melee's processed pad for its CPU queue) and where it stood.
typedef struct FollowFrame {
    InputRaw in;
    Vec3 pos;
    f32 facing;
} FollowFrame;

typedef struct PlayerBodies {
    s8 slot[SM_PLAYER_BODIES];   // entity index of each body (fighter bodies keep their slots), -1
                                 // none; body 0 is the character the player picked
    u8 n;                        // bodies
    u8 active;                   // the active body (index into slot)
    u8 follow_head;              // the newest FollowFrame
    u8 synced;                   // the generic follow: bit i, the partner of body i plays the ring (else
                                 // its stand-in walks it back to the active body; sm_player.c)
    FollowFrame follow[SM_FOLLOW_FRAMES];
} PlayerBodies;

// Another body a player of a given fighter brings (GameModule.bodies).
typedef struct SmBodySpec {
    s32 kind;                    // the game's fighter kind
    u8 role;                     // SmBodyRole
    u8 _pad[3];
} SmBodySpec;

// --- game modules (§1, §4) ------------------------------------------------------------------
struct GameModule {
    const char *name;    // "ssb64", ...
    GameId id;           // SmGame (sm_assets.h); an entity's `game` handle
    f32 unit_scale;      // to canonical (modern) units: 1/30 for SSB64, 1 for the rest
    EnvRules env;
    // The StateDef for a native state id (StateMachine.id), NULL if not implemented.
    const StateDef *(*state_def)(s32 id);
    // The same for an entity, for games whose state ids depend on the character (SSB64's
    // statuses from 220 on are each fighter's own). NULL: state_def(e->sm.id).
    const StateDef *(*entity_state_def)(const World *w, const Entity *e);
    // Act phase: everything per-entity before movement, in the game's own order
    // (input latch, animation + scripts, state update and interrupts).
    void (*act)(World *w, Entity *e);
    // An Act made of phase-major sub-passes (ARCHITECTURE §2.2), for a game whose own frame runs
    // each of them over every entity before the next (Melee: procHitlag, procAnim, procInput).
    // When act_passes > 0, world_step calls act_pass(w, e, pass) for pass 0..act_passes-1, each
    // over every entity of the game, instead of act.
    u32 act_passes;
    void (*act_pass)(World *w, Entity *e, u32 pass);
    // The stage's own frame (its moving collision, hazards and logic in World.stage), once per
    // step after Act and before Move, for the game whose stage the match is on
    // (MatchAssets.stage_game). NULL: a static stage.
    void (*stage_step)(World *w);
    // Move phase: state physics, kinetics sum and integration.
    void (*move)(World *w, Entity *e);
    // Collide phase: environment collision via the state's map hook.
    void (*collide)(World *w, Entity *e);
    // Extension script ops (SOP_GAME).
    void (*script_op)(World *w, Entity *e, u32 op, const u32 *args, u32 nargs);
    // Extension script ops that may change the thread's flow: when set, SOP_GAME calls this
    // instead of script_op, with the executing thread. Returns SM_SOP_NEXT, SM_SOP_STOP (the op
    // replaced or stopped `th`), or the word index to jump to (sm_script.h).
    u32 (*script_flow)(World *w, Entity *e, ScriptThread *th, u32 op, const u32 *args, u32 nargs);
    // Script threads per entity this game uses (Entity.scripts[0..n)); 0 = SM_SCRIPT_THREADS.
    u32 script_threads;
    // The hit phases (Place, Grab, Detect, Resolve, Late; sm_hit.h). NULL: the game has no hit
    // aspect yet, and its entities skip those phases.
    const HitRules *hit;
    // The projectile interface (sm_article.h): the entry points for interactions with this game's
    // articles detected elsewhere (reflect, absorb, clank) and its destroy path. NULL: none.
    const ArticleRules *article;
    // The cross-game hit boundary (sm_xhit.h): this game's side of a hit with another game's fighter.
    // NULL: the game's fighters don't interact with other games' (a pair across is skipped).
    const XgRules *xg;
    // Its runtime collision pieces (sm_piece.h: Steve's blocks): their step and hits. NULL: it makes none.
    const PieceRules *piece;
    // Its part in split matches (sm_split.h: the state classes, the swap's wake). NULL: not offered in a split.
    const SplitRules *split;
    // Its part in hybrid fighters (sm_hybrid.h: a mapped damage swap, the jump count). NULL: no hybrids of it.
    const HybridRules *hybrid;
    // Trace export in probes/TRACE.md form (the game's own field names and units).
    void (*trace_fighter)(const World *w, const Entity *e, FILE *out);
    // The canonical pad -> this game's raw input (FRONTEND §3.2), integer math. NULL: the
    // session's pads aren't read (a harness sets Entity.input.raw itself). opts: the port's sim-side
    // input options for the match (sm_inopts.h; the caller passes Sim.input_opts[port], i.e.
    // sm_port_input_opts / sm_entity_input_opts); NULL or all zero = the game's own defaults, so a
    // module reads a field through sm_inopts_flag / sm_inopts_buffer or as `opts ? opts->cstick : 0`.
    // Pure: the same pad and options give the same InputRaw (no per-entity state here).
    void (*input_from_pad)(const SmPad *pad, const SmInputOpts *opts, InputRaw *out);
    // Match flow. spawn: a new fighter of character `chr` for `port`, put in play at pos (on
    // the floor below it when there is one). respawn: the same, reusing the entity's slot,
    // character and port. The stock rules' stand-in uses them (sim_rules_enable), and so does
    // sim_start_match. A game without its own rebirth states respawns as a fresh spawn at pos; a
    // game with them (SSB64, Melee) takes the fighter into its own KO-to-revival flow instead and
    // ignores pos and facing (see reviving).
    Entity *(*spawn)(World *w, CharId chr, s32 port, Vec3 pos, s32 facing);
    void (*respawn)(World *w, Entity *e, Vec3 pos, s32 facing);
    // Where the match's players start, for the STAGE's game (sim_start_match). start_point: the stage start point
    // (SM_POINT_SPAWN index) of the player who is `order`-th of the match's `count` players in port order (Brawl draws
    // them, Ultimate swaps a 1v1's two). NULL: player `port` starts at point `port`. start_lr: the facing of a player
    // starting at `at` with the other players starting at rivals[0..n-1] (SSB64 and Brawl face the nearest one).
    // NULL: toward the stage's centre (x > 0 faces left).
    s32 (*start_point)(const World *w, s32 order, s32 count, s32 port);
    s32 (*start_lr)(const World *w, Vec3 at, const Vec3 *rivals, s32 n);
    // The fighter is in the game's own KO-to-revival flow (dead, then the revival platform) for a
    // KO the stock rules already counted and handed over through respawn: they leave it alone, so
    // a fighter still past the blast zone while it's dead isn't counted again. NULL: every respawn
    // is immediate.
    bool (*reviving)(const World *w, const Entity *e);
    // The game's own KO check has taken the fighter out of play (Smash 4's and Ultimate's Dead and
    // Standby: their check reads the hip, not the position, and Dead holds the position where the KO
    // found it). The stock rules count it as a blast-zone exit. NULL: the position alone decides.
    bool (*ko)(const World *w, const Entity *e);
    // The last stock's KO in the game's own flow (Smash 4, Ultimate: Dead, then Standby, which brings no revival
    // with no stocks left, until the match's end). Non-NULL: the stock rules mark the port out at the KO and keep
    // this body simulating in that flow (its other bodies are put away, as every game's are); the match is decided
    // once it returns false for every eliminated body (the frontend's GAME! waits for it, so it is the game's own
    // GAME! moment; it may read MatchRules.out). NULL: the body leaves the match at the KO (SSB64, Melee, Brawl:
    // divergences).
    bool (*last_stock_ending)(const World *w, const Entity *e);
    // The KO check at a hit (Ultimate's finish camera, Smash 4's KO zoom; SSB64, Melee and Brawl fly the victim on a scratch copy of
    // the sim, sm_kopredict.h): the fighter, launched by the hit this step, will pass the blast zone. Ultimate and Smash 4: within
    // its reaction (hitstun) frames, by the launch alone (its speed, the air brake, its gravity and fall, the stage's blast zone;
    // no stick, no stage collision). The other three: with every pad neutral and the stage's collision (a flight that touches the
    // stage is no sure KO), a KO after the hitstun only if a recovery the scratch tries does not save it. Returns the frames after
    // the hit's stop to that exit (1: the first frame of the flight), -1 for none. Read-only (presentation: the frontend's close-up of
    // the final blow). NULL: no prediction.
    s32 (*ko_predict)(const World *w, const Entity *e);
    // Bone world positions for drawing (not sim state): writes up to max joints and each one's
    // parent (-1 = root); returns the count. 0 when the game keeps no pose (SSB64 until the model
    // milestone).
    u32 (*bones)(const World *w, const Entity *e, Vec3 *pos, s16 *parent, u32 max);
    // Whether the fighter's armour is up now (super or heavy armour: a hit it holds against does no reaction), for the hitbox
    // display (debug_world.h: its hurtboxes in the armour colour). Read-only presentation, never the sim. NULL: the game has none.
    bool (*armoured)(const World *w, const Entity *e);
    // Each joint's world matrix as the sim has it now (Mat43: the rows are the joint's x, y and z axes, then its
    // position), for tools/phasefind.py's bone-space offsets (sim_phase snapshots; nothing else calls it). NULL: none.
    u32 (*bone_mats)(const World *w, const Entity *e, Mat43 *m, u32 max);
    // MatchAssets serialization of this game's characters (sm_assets.h; the content hash's input). char_save
    // writes everything but handles the core already carries. NULL = the game's characters can't be hashed.
    void (*char_save)(const MatchAssets *a, const CharData *c, SmWriter *wr);
    void (*char_free)(CharData *c);
    // Players with several bodies (ARCHITECTURE §2.9, sm_player.h). bodies: the other bodies a player
    // of fighter `kind` brings in this game, written to out (at most max); returns the count (Melee:
    // the Ice Climbers bring Nana, a partner; Zelda and Sheik each other, a form). NULL: none.
    u32 (*bodies)(s32 kind, SmBodySpec *out, u32 max);
    // The game drives its partners' input itself (Melee: its CPU input queue, in its Act passes).
    // false: the core's generic follow (sim_step: the active body's raw input SM_FOLLOW_DELAY frames
    // late) sets a partner's Entity.input.raw.
    bool own_follow;
    // The generic follow's lag in frames for this game's partners (the ring age the partner's input is read at); 0: SM_FOLLOW_DELAY
    // (Brawl's Nana: 5, the probe's pad rows)
    u8 follow_delay;
    // A partner spawns at its leader's place (Brawl's Nana: the probe's first rows give both climbers the same position; her Entry clip
    // carries her to the side and its exitStatus puts her 7.6 behind), not match.partner.behind units behind it (Melee's)
    bool partner_on_lead;
    // The game's own CPU for a partner that is out of sync, where it knows better than the generic stand-in (Brawl: Nana in and after Belay): true when it filled `out` (the
    // partner's raw input; `lead` is the active body, NULL when none is in play).
    bool (*follow_input)(const World *w, const Entity *partner, const Entity *lead, InputRaw *out);
    // The game's own CPU for a partner, run every frame before the generic follow decides (Brawl: Nana's aiInput::child_update, brawl_ai_nana.c): true when it filled
    // `out` (the partner's raw input; `lead` is the active body, NULL when none is in play), false: the generic follow goes on.
    bool (*follow_cpu)(World *w, Entity *partner, Entity *lead, InputRaw *out);
    // The game runs its partners' KO and revival itself (Melee: Nana sleeps until Popo's next stock).
    // false: the stock rules put a KO'd partner away (SM_KIND_DORMANT, no stock) and bring it back with
    // its leader's next stock, and a leader's KO takes a partner still in play along (GameModule.respawn).
    bool own_bodies;
    // The game's own KO check owns the top blast zone (Brawl: GameModule.ko raises it):
    // the stock rules don't count a fighter past the stage's top as out.
    bool ko_top_own;
    // The game's own KO check owns every side (Smash 4 and Ultimate: the hip past the blast zone, sm4sh_damage.c / ult_damage.c
    // ko_check, some frames after the position): the stock rules count a fighter as out only once GameModule.ko says so.
    bool ko_own;
    // The match start (sm_start.h). entry: a fighter body sim_start_match just put in play begins the match with
    // its game's entrance (its entry state and motion, the platform or vehicle it arrives on), which runs during
    // the countdown and leaves it standing (Wait) by GO. NULL: it stands at its spawn point.
    void (*entry)(World *w, Entity *e);
    // When the leader fighter `e` begins its entrance, in ticks after the countdown starts: the games that bring the players in one
    // after another (Brawl, Smash 4, Ultimate). `order` is its place among the match's leader fighters (port order, every game's),
    // `count` how many there are. Until then the port's fighters wait unseen at their spawn points (sm_entry_pending) and `entry`
    // is not called. NULL (or 0): entry runs at once, and a game that staggers by itself (SSB64, Melee) keeps its own schedule.
    u32 (*entry_delay)(const World *w, const Entity *e, s32 order, s32 count);
    // The fighter body is still in its game's entrance (its entry statuses, before the Wait it ends in): not yet under its
    // player's control whatever the countdown says. sm_entering (sm_start.h) adds the core's own wait (sm_entry_pending). The
    // match start reads it to put GO after every entrance of a mixed match (sim_countdown_enable). NULL: never.
    bool (*entering)(const World *w, const Entity *e);
    // Hold (true, the countdown begins) or release (false, GO) what the game starts at GO: the stage's logic
    // (Melee's stage callbacks, ftLib_EnableAllInput). Called for every game in the match. NULL: nothing waits for GO.
    void (*match_hold)(World *w, bool hold);
    // The Subspace Army waves (MatchRules.pve): called once a tick of play after the world's step, with this game's view; NULL: the game has none.
    void (*pve_step)(World *w);
    // The results screen's winner sandbox ONLY (FRONTEND §3.10, frontend/resactor.c; nothing else calls it, so a match, a replay and the synced session
    // never see it): the fighter is in one of the game's taunt statuses (SplitRules.klass == SM_SC_TAUNT) and the player cancels it: leave it for the
    // game's Wait through the game's own status change, and cut off what the taunt started (its sounds and effects; where the game's own change
    // leaves some playing, as a real taunt can't be interrupted, stop them here). NULL: not cancellable.
    void (*results_cancel)(World *w, Entity *e);
    // The results handoff (fsession.c results_handoff): `e` (a fighter body of a loser, or any entity the handoff removes) is put away: cut every sound it holds
    // (and its effects) so nothing plays on from it. Emits the game's stop events; NULL: nothing to stop.
    void (*results_silence)(World *w, Entity *e);
};

// --- match rules (a stand-in: see sim_rules_enable in sm_sim.h) --------------------------------
// Tiebreaks (research/port_priority.md). When two entities do the same thing on the same frame
// (both grab, both catch one ledge, two equal hits on one victim, two KOs), each game settles it
// by the order it processes them in, which is port order: "port priority". The rule says who wins:
//   FAITHFUL  the game's own order, quirks included (every trace harness: the zero value);
//   RANDOM    a fair draw per tie (sm_tiebreak below), and port-dependent bugs that aren't ties
//             become the same for every port. Designed mechanics (spawn points, Brawl's and
//             Smash 4's own random grab ties, Smash 4's damage-dealt Sudden Death) stay as they are.
enum { SM_TIEBREAK_FAITHFUL = 0, SM_TIEBREAK_RANDOM = 1 };

typedef struct MatchRules {
    u8 enabled;
    s8 stocks[SM_MAX_PORTS];   // left, per port
    u8 out[SM_MAX_PORTS];      // no stocks left
    u8 tiebreak;               // SM_TIEBREAK_* (kept by sim_rules_enable)
    u16 kos[SM_MAX_PORTS];     // times KO'd (the active body: a stock each)
    u16 body_kos[SM_MAX_PORTS];// times one of its other bodies was KO'd (a partner: no stock; Melee
                               // credits the attacker a KO all the same, ft_0D31.c:ftCo_800D34E0)
    u8 res_dpad;               // the results screen's live winner (FRONTEND §3.10): the D-pad buttons (SM_PAD_DU/DD/DL/DR >> 8) of the winner's pad last tick (a taunt's edge)
    // Project M's Turbo Mode (Melee's module; FRONTEND.md "Turbo"): bit 0, a move that has CONNECTED with a hit may be left for any action the fighter
    // could start from Wait (ground) or Fall (air) at the first frame out of hitlag; bit 1, a hit on a shield counts too; bit 2 (value 4), the timing-test
    // mode's TURBO-ALWAYS: a move in progress is left at any frame, hit or not, for the action a NEW input asks. Set only by the timing-test mode, the
    // rhythm fight, --turbo / --turbo-always and the tests: 0 (the game's rule) in every match, trace and replay. SSB64's module reads bit 2 only (its common
    // normals, ssb64_states.c: the rhythm fight's end-lag rule).
    u8 turbo;
    u32 seed;                  // the match seed (sim_init): keys the tiebreak draws
    // Cross-game rules (research/crossgame.md §9; sm_xhit.h SM_XG_*): matter only between two games'
    // fighters. xg_loopback sends same-game pairs through the boundary too (a test mode: the trace
    // suites must stay byte-identical with it on).
    u8 xg_hitlag;              // SM_XG_HITLAG_*: who sets both hitlags of a cross-game contact
    u8 xg_ledge_trump;         // SM_XG_TRUMP_*
    u8 xg_size;                // SM_XG_SIZE_* (M7b)
    u8 xg_grab_priority;       // SM_XG_GRAB_* (M7c)
    u8 xg_loopback;
    // Designed mechanics players turn off (DESIGN §1.1: toggles, not deletions): no_trips turns Brawl's random trips
    // off (ftUtil::isSlip / isSlipDamage never trip; 0 = the game's rule)
    u8 no_trips;
    // The victory lap (FRONTEND §3.10 "The victory screen"): the match is decided and its result latched, the sim runs on for a
    // moment; nobody is KO'd: the stock rules count no KO and every game's own blast-zone check passes (0 = the game's rule)
    u8 lap;
    // The results screen's live winner (fsession.c results_handoff): the match's own World runs on into the results with the winner's pad, on a very long
    // flat floor, the losers put away, the stage's logic gone; GameModule.results_cancel (a taunt left on the player's next input) is allowed. Only the
    // session sets it, after the game is decided: 0 in every match, trace and replay.
    u8 results;
    // The match's item switch (Smash 4's item module, PB-W-S4-ITEMS): 0 off (the default: every trace and replay has none), 1 .. 5
    // the frequency, very low .. very high. A game without an item spawner ignores it.
    u8 items;
    // The wide rule (sm_wide.h, research/ui/weeb_wide.md): every fighter's skeleton stretched along the stage's x axis by wide / 100 with the
    // neck and above carried along unstretched; 0 (or outside SM_WIDE_MIN .. SM_WIDE_MAX) off, the games' own bodies. Set at the match's start
    // (MatchDesc.wide), part of the synced match description.
    u8 wide;
    // The Subspace Army mode (research/brawl/subspace.md §30): 0 off (every trace and replay), 1 waves of Brawl's Subspace enemies come at the players
    // (GameModule.pve_step of Brawl, once a tick of play), 2 (SM_PVE_TABUU) the Tabuu boss fight (research/brawl/tabuu.md: the special event's match). Set at the
    // match's start from MatchDesc.pve, part of the synced match description.
    u8 pve;
    // The Tabuu fight's Subspace Emissary difficulty (1 Easy .. 5 Intense, brawl_enemy_boss_level); 0 the fight's default, Intense (the player's call,
    // 2026-12-21). The tests set 2 (Normal), the level the game's recordings were made at.
    u8 pve_level;
    u8 _pad_items[4];
} MatchRules;

enum { SM_PVE_OFF, SM_PVE_WAVES, SM_PVE_TABUU };   // MatchRules.pve

// What kind of tie a draw settles: its salt, so two ties on one frame between the same pair draw
// independently. A game with a tie not listed here adds a kind.
typedef enum SmTie {
    SM_TIE_GRAB = 1,           // two fighters grab each other on the same frame
    SM_TIE_LEDGE,              // two fighters catch one ledge on the same frame
    SM_TIE_ITEM,               // two fighters pick up one item on the same frame
    SM_TIE_PUSH,               // two bodies overlap exactly: which way each is pushed
    SM_TIE_TRAJECTORY,         // two hits of equal strength on one victim: whose direction it takes
    SM_TIE_KO,                 // simultaneous KOs: placings, Sudden Death
    SM_TIE_TRANSFORM,          // simultaneous transformations: who finishes first
    SM_TIE_HIT_ONLY,           // two equal moves where the game lets only one side's hit land
} SmTie;

// The tiebreak rule is RANDOM.
static inline bool sm_tiebreak_random(const World *w);
// A draw keyed by (match seed, tick, tie kind, a, b), consuming no RNG stream: every peer and
// every resimulation gets the same value, and the games' own streams (which traces feed) are
// untouched. Symmetric: (a, b) and (b, a) draw the same.
u32 sm_tiebreak_draw(const World *w, SmTie kind, s32 a, s32 b);
// The winner of a tie between entities (or ports) `faithful` and `other`, where `faithful` is who
// the game's own order picks: FAITHFUL returns it, RANDOM either one with equal odds.
s32 sm_tiebreak(const World *w, s32 faithful, s32 other, SmTie kind);
// For a tie a game settles by which of two entities comes first in its order: true when the
// draw reverses that order (RANDOM only; the same answer for (a, b) and (b, a)). A symmetric rule
// such as "the earlier one is pushed left" becomes "... left, unless swapped".
bool sm_tiebreak_swap(const World *w, s32 a, s32 b, SmTie kind);
// A sort key for ties among several (KO placings): RANDOM, a draw per id; FAITHFUL, the id itself
// (the game's order). Sort ascending; equal keys fall back to the id.
u32 sm_tiebreak_key(const World *w, SmTie kind, s32 id);
// Same-frame ledge catches (SM_TIE_LEDGE). A game marks each catch as it commits it; a later
// catcher that finds the ledge held asks sm_ledge_tie whether the holder caught it on this same
// frame and the draw gives the ledge to the later one. If so the game lets the holder go, into its
// own fall as if trumped (its regrab lockout included), and catches. FAITHFUL marks nothing and
// never says yes: the fighter processed first (the lower port) keeps the ledge, as each game does.
void sm_ledge_catch_mark(World *w, Entity *e);
bool sm_ledge_caught_now(const World *w, const Entity *e);   // marked on this frame
bool sm_ledge_tie(const World *w, const Entity *holder, const Entity *e);
// Among tied candidates scanned in the game's order, where the game keeps the first: should
// `cand` replace the kept `best`? Only under RANDOM, between different entities, when cand's key is
// lower, so each tied entity wins equally often however many tie.
static inline bool sm_tiebreak_prefer(const World *w, s32 best, s32 cand, SmTie kind)
{
    return sm_tiebreak_random(w) && best != cand && sm_tiebreak_key(w, kind, cand) < sm_tiebreak_key(w, kind, best);
}
// The entities' indices 0..nentities-1 in the order a phase visits them for a tie `kind`: index
// order (FAITHFUL), or sorted by sm_tiebreak_key (RANDOM). `order` holds SM_MAX_ENTITIES.
void sm_tiebreak_order(const World *w, SmTie kind, s32 *order);

// Each port's input delay line (SmInputOpts.delay, sm_inopts.h; 2026-12-18): sim_step_pads writes the pad a delayed port's
// fighter would take this tick (neutral while the countdown holds the fighters) into the port's ring and hands the fighter
// the one written SmInputOpts.delay ticks ago, so an input entered at tick t acts at t + delay, and the first `delay` ticks
// read neutral (a zero SmPad: the ring starts zeroed). Sim state, so snapshots, rollback, savestates and replays carry the
// pads still in flight. A port without delay never writes its ring (it stays zero). `n` counts the ticks sim_step_pads
// has run; the slot of tick n is n % SM_INOPT_DELAY_MAX (read before it is written, so the full SM_INOPT_DELAY_MAX works).
typedef struct InputDelayState {
    SmPad ring[SM_MAX_PORTS][SM_INOPT_DELAY_MAX];
    u32 n;
    u32 _pad;   // explicit, 0 (World's 8-byte alignment)
} InputDelayState;

// --- the world: all sim state, POD -------------------------------------------------------------
struct World {
    u32 tick;
    s32 nentities;
    s32 game_status;     // SM_GS_* (sm_start.h): the match-start countdown running, or play (the trace harnesses: 0)
    Rng rng;
    MatchRules rules;
    StageState stage;    // moving parts of the stage (the geometry is MatchAssets.stage)
    PieceState pieces;   // runtime collision pieces (sm_piece.h): their lines' objects are in stage.obj
    HitLog hitlog;       // this frame's hit contacts and outcomes (sm_hit.h), cleared each step
    XHitLog xhits;       // this frame's contacts across the game boundary (sm_xhit.h), cleared each step
    XHoldLog xholds;     // grabs across the game boundary in progress (sm_xhit.h)
    u32 spawn_serial;    // the next Link.serial (entities spawned so far)
    u32 go_tick;         // the countdown's GO: the first tick the fighters take input (sm_start.h); 0 = no countdown
    u32 entry_tick[SM_MAX_PORTS];   // the tick each port's entrance begins (GameModule.entry_delay); 0 = at the countdown's start
    u32 countdown_at;    // the tick the stage game's countdown table counts from (sm_countdown_time): the match's first shown tick,
                         // after a mixed match's entrance pre-roll (sim_countdown_enable)
    u8 countdown_own;    // the game's own match start where ours differs (set before sim_countdown_enable by the trace harnesses
                         // that replay a recorded match start: ssb64sim --entry): SSB64's full countdown and entrance schedule
                         // (divergence ssb64.start.short-countdown); 0 in every live match
    u8 entry_together;   // a mixed match: every fighter begins its entrance at once (no game's own one-after-another schedule:
                         // GameModule.entry_delay unused, SSB64's focus steps and Melee's per-slot wait dropped; sim_countdown_enable)
    u8 _pad_countdown[2];   // explicit, 0
    PlayerBodies players[SM_MAX_PORTS];   // each port's fighter bodies (sm_player.h)
    u8 game_ext[8][32];  // each game's match-wide state, indexed by GameId (POD, no pointers)
    SplitState split;    // a split match's line, swaps and other stage (sm_split.h); on 0 otherwise
    HybridState hybrid;  // the hybrid players' definitions and counts (sm_hybrid.h); on 0 otherwise
    BeatState beat;      // a to-the-beat match's schedule and rotations (sm_beat.h); on 0 otherwise
    VmaskState vmask;    // a video-mask match's frame, its rectangle and each player's colour (sm_vmask.h); on 0 otherwise
    ParamState params;   // lab-mode parameter commits (sm_param.h); empty outside lab mode
    InputDelayState indelay;   // each port's input delay line (SmInputOpts.delay; zero without one)
    CycleState cycle;    // a stage cycle's schedule and the stage in place (sm_cycle.h); on 0 otherwise
    // Last, so a live-only snapshot is the prefix up to entities[nentities] (sm_sim.h).
    Entity entities[SM_MAX_ENTITIES];
};

static inline bool sm_tiebreak_random(const World *w) { return w->rules.tiebreak == SM_TIEBREAK_RANDOM; }

// Reset the state for a match on `stage` (its objects' starting offsets). Callers go through
// sim_init (sm_sim.h), which also binds the World to its assets.
void world_init(World *w, const Stage *stage);
// The stage's moving state as world_init leaves it for `stage` (its objects' starting offsets, no runtime pieces), the rest of the World untouched: the
// results handoff's swap to a flat stage (every game's per-stage state zeroed, as at a match's start).
void world_reset_stage(World *w, const Stage *stage);
// A new entity in the first slot world_despawn freed, else a new slot at the end (NULL when the
// match's entity cap is reached). The slot is cleared, gets the next spawn serial and a new
// generation; its owner is SM_NO_ENTITY. Deterministic: slots are reused lowest first.
Entity *world_spawn(World *w, EntityKind kind, const GameModule *game);
// Clear entity slot `index` (< nentities) and set it up as world_spawn does, for a respawn.
Entity *world_reset_entity(World *w, s32 index, EntityKind kind, const GameModule *game);
// Remove an entity (an article that ended): its slot is cleared to zero bytes (so a snapshot of
// it is deterministic), keeps its generation, and becomes reusable. Trailing free slots shrink
// nentities. Phases skip SM_KIND_NONE entities through each game's kind checks.
void world_despawn(World *w, Entity *e);
// Handles for entities that may despawn (Link): index | generation << 8. SM_NO_ENTITY for NULL.
EntityHandle entity_handle(const World *w, const Entity *e);
// The entity a handle names, or NULL when it was despawned (or the slot reused since).
Entity *world_entity(World *w, EntityHandle h);
void world_step(World *w);   // one frame: Act, Move, Collide, Place, Grab, Detect, Resolve, Late

// Oracle lookup for this entity/point on the current tick.
bool oracle(World *w, const Entity *e, const char *point, void *out, size_t size);

// --- state machine helpers ------------------------------------------------------------------
// Enter a state: resets frame, state vars and script flags as the game's own set-state does
// is the game's responsibility; this sets the id and clears the frame counter.
void sm_enter(Entity *e, const StateDef *def);
static inline s32 entity_index(const World *w, const Entity *e) { return (s32)(e - w->entities); }
// An entity the phases run: not an empty slot, not a dormant body (ARCHITECTURE §2.9).
// Two bodies of the same world: one game's code on one stage. Different games are cross-game pairs (sm_xhit.h); so are
// bodies of one game on the two sides of a split match (sm_split.h, research/crossgame.md §18.12): `side` is 0 outside one.
static inline bool entity_peer(const Entity *a, const Entity *b) { return a->game == b->game && a->side == b->side; }
static inline bool entity_live(const Entity *e) { return e->kind != SM_KIND_NONE && e->kind != SM_KIND_DORMANT; }
