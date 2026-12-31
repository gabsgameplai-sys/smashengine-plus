// sm_split.h — split matches (research/crossgame.md §18): two fighters and two stages, one moving line.
//
// Side A is (fighter A, stage A), side B (fighter B, stage B): any two fighters of any games (the same game, the same
// fighter), on any two stages (research/crossgame.md §18.12). Both stages are in the World at once, each in its own units around the shared origin; a vertical divide at canonical x = line
// splits the picture. Every player has two bodies, one per side: the active one is in play, its twin dormant
// (SM_KIND_DORMANT). A body collides with its own side's stage only, wherever it is; the player's active body is
// the one on the side its anchor is on (with a margin), swapped only when its game says the body is swappable.
//
// The two stages. MatchAssets.side_b is side B's view of the match (sm_assets.h): the same games, characters and
// data, its own stage and stage views. The World's stage state (StageState: the stage's own objects and its game's
// block) is side A's; side B's is SplitState.stage_b. Whenever code runs as a game (sim_view_as, world_step's per
// entity switch), that game's side is put in place: the Sim's assets pointer and the two stage states exchanged
// (split_side_as). Between ticks side A is in place, so a snapshot's bytes don't depend on which side ran last.
// The runtime pieces' objects (sm_piece.h, past SM_PIECE_OBJ0) are not exchanged: every body of both sides meets
// them.
#pragma once
#include "sm_stage.h"
#include "sm_types.h"

typedef struct World World;
typedef struct Entity Entity;
typedef struct Sim Sim;
typedef struct MatchAssets MatchAssets;
typedef u16 GameId;   // (as sm_entity.h)
typedef u16 CharId;

#define SM_SPLIT_PORTS 8   // == SM_MAX_PORTS (sm_world.h)

// A body's broad state, as its game classifies it (SplitRules.klass): the lock rule (split_class_swappable) and
// the twin's puppet pose in the picture (presentation).
typedef enum SmSplitClass {
    SM_SC_OTHER,          // not classified (a fighter's own status): locked
    SM_SC_WAIT, SM_SC_WALK, SM_SC_DASH, SM_SC_RUN, SM_SC_TURN, SM_SC_SQUAT,
    SM_SC_JUMPSQUAT,      // the jump's squat (still grounded)
    SM_SC_JUMP,           // a grounded jump's rise
    SM_SC_JUMP_AIR,       // an air jump's rise
    SM_SC_FALL,
    SM_SC_FALL_SPECIAL,   // helpless
    SM_SC_LAND,           // landing lag
    SM_SC_SHIELD,
    SM_SC_SHIELD_STUN,
    SM_SC_DODGE,          // rolls, spot and air dodges
    SM_SC_ATTACK,         // grounded attacks
    SM_SC_ATTACK_AIR,
    SM_SC_SPECIAL,
    SM_SC_DAMAGE,         // hitstun, flinch
    SM_SC_DAMAGE_FLY,     // tumble
    SM_SC_DOWN,           // downed, getups, techs
    SM_SC_LEDGE,          // hanging and the ledge's getups
    SM_SC_CATCH,          // holding someone: grabs, pummels, throws
    SM_SC_CAPTURE,        // held
    SM_SC_THROWN,
    SM_SC_ENTRY,
    SM_SC_DEAD,
    SM_SC_REVIVE,
    SM_SC_TAUNT,
    SM_SC_COUNT
} SmSplitClass;

// The classes a swap may happen in by themselves (research/crossgame.md §18.3 rule 2); hitstun, landing lag and jump
// squat swap through SplitRules.carry (§18.11, split_state_swappable).
static inline bool split_class_swappable(u8 c)
{
    return c == SM_SC_WAIT || c == SM_SC_WALK || c == SM_SC_DASH || c == SM_SC_RUN || c == SM_SC_TURN || c == SM_SC_SQUAT ||
           c == SM_SC_JUMP || c == SM_SC_JUMP_AIR || c == SM_SC_FALL || c == SM_SC_FALL_SPECIAL || c == SM_SC_SHIELD;
}
const char *split_class_name(u8 c);

// A lag or damage state the twin can take over (SplitRules.carry, research/crossgame.md §18.3): what it is, the
// frames left and, for hitstun, the velocity's parts. NONE: nothing to carry (the class decides).
typedef enum SmSplitCarryKind {
    SM_SCARRY_NONE,
    SM_SCARRY_LAND,        // landing lag: frames left until it can act
    SM_SCARRY_JUMPSQUAT,   // the jump's squat: frames left until it leaves the ground
    SM_SCARRY_DAMAGE,      // hitstun (flinch or tumble): frames left of hitstun
    SM_SCARRY_IDLE,        // a short grounded state with nothing to carry (teeter, run brake, crouch rise, shield
                           // drop): the twin wakes in its wait as from the swappable classes
} SmSplitCarryKind;
typedef enum SmSplitLandKind {
    SM_SLAND_NORMAL,       // a landing from a fall or a jump
    SM_SLAND_AIR,          // an aerial's landing lag
    SM_SLAND_SPECIAL,      // a helpless or air dodge landing (Melee's wavedash among them)
} SmSplitLandKind;
typedef struct SplitCarry {
    u8 kind;               // SM_SCARRY_*
    u8 land;               // LAND: SM_SLAND_*
    u8 tumble;             // DAMAGE: tumble (damage fly / fall) rather than a flinch
    u8 _pad;
    s32 frames;            // frames left (>= 1 for a state to carry)
    Vec2 kb;               // DAMAGE: the knockback part of the velocity (the game's units a frame)
    Vec2 self;             // DAMAGE: the fighter's own part (gravity, drift)
    s32 intangible, invincible;   // timed intangibility / invincibility left, any state (a respawn's once off its
                                  // platform): the core fills them from HitBody, a game keeping its own overrides
} SplitCarry;

// What the twin wakes into (SplitRules.wake), in its own units. The core has found its floor (or not) through its
// own view of its own stage.
typedef struct SplitWake {
    Vec3 pos;             // where it stands (grounded: on its floor at floor_line)
    Vec2 vel;             // per frame: airborne its velocity, grounded vel.x the ground speed (world x, signed)
    s32 facing;
    s32 floor_line;       // grounded: its floor (env_floor_below on its view); -1 airborne
    u8 grounded;
    u8 helpless;          // into its special fall (all its jumps used)
    u8 placed;            // a playtest's place (sim_place_fighter): the body is taken out of the live status it is in, not woken
                          // from sleep (a game ends that status's own things first: SSB64's proc_damage)
    u8 _pad[1];
    s32 jumps_used;       // already mapped onto its own count
    f32 percent;          // the player's percent (the game rounds it its way)
    s32 source;           // the attacker entity the player's damage is credited to (KO credit: SplitRules.source of
                          // the old body; -1 none or not kept), for a game that keeps it on the body
    // What it takes over (research/crossgame.md §18.3): carry.kind NONE or IDLE wakes it as above; LAND and
    // JUMPSQUAT (grounded only: the core keeps a lag state locked without its floor) into its own landing or squat
    // with carry.frames left; DAMAGE into its own flinch or tumble (carry.tumble) with carry.frames of hitstun left
    // and carry.kb / carry.self (converted to its units) as its knockback and own velocity, grounded or not.
    // carry.intangible / invincible: the timers it takes over, in any of them (its game's representation).
    SplitCarry carry;
} SplitWake;

// A game's part in split matches (GameModule.split). NULL: the game's fighters aren't offered in a split.
typedef struct SplitRules {
    // The body's broad state (SmSplitClass) from its game's own status.
    u8 (*klass)(const World *w, const Entity *e);
    // Its jumps: used and its most (the swap maps the fraction used).
    void (*jumps)(const World *w, const Entity *e, s32 *used, s32 *max);
    // A lag or damage state the twin can take over (frames left, velocity parts): fills c (kind NONE when the
    // body's state is none of them; its timers when the game keeps them elsewhere than HitBody). NULL: none carry.
    void (*carry)(const World *w, const Entity *e, SplitCarry *c);
    // The dormant body becomes the active one (the core has made it SM_KIND_FIGHTER): placed at wk->pos, facing,
    // grounded on wk->floor_line in its wait (carrying the ground speed) or airborne in its fall (special fall when
    // helpless) with the velocity, wk->jumps_used, the percent. Its own state otherwise (its resources, shield,
    // staleness, charges) is left as it was. Runs as its game (its side's stage in place).
    void (*wake)(World *w, Entity *e, const SplitWake *wk);
    // The attacker entity the body's damage is credited to, kept on the body (SSB64's damage_player, Melee's dmg
    // source): carried to the next body's wake (SplitWake.source; research/crossgame.md §20.4.1). NULL: the game
    // credits from its hits' events and keeps nothing to carry.
    s32 (*source)(const World *w, const Entity *e);
    // The body holds an item or article in its hand (research/crossgame.md §18.16): a picked-up or pulled item, a bomb in
    // the hand. A query (changes nothing). Runs as its game. NULL: its fighters hold nothing.
    bool (*holds)(World *w, const Entity *e);
    // The body is about to sleep (a swap, any of split_swap_to's): it lets go of what `holds` sees as its game drops an item
    // (falling from where it is, no speed of its own; the item keeps its game, side, timers and hits). Runs as its game.
    void (*release)(World *w, Entity *e);
} SplitRules;

// The other side's stage state (StageState's own part: the pieces' objects stay in World.stage).
typedef struct SplitStage {
    s32 nobjects;
    StageObject obj[SM_MAX_STAGE_OBJECTS];
    u8 game[SM_STAGE_GAME_BYTES];
} SplitStage;

// The match's settings (MatchDesc's raw bytes, research/crossgame.md §18.2): 0 is each one's default.
typedef struct SplitRule {
    u8 gain;              // line travel per percent point, 0.05 canonical units a step (0: 10 = 0.5)
    u8 clamp;             // the line's range, percent of the combined span from each end (0: 20)
    u8 ease;              // the fraction of the way to the target a tick, /256 (0: 8)
    u8 band;              // the composite band's half-width, canonical units (0: 8)
    u8 margin;            // the swap's hysteresis margin past the line, canonical units (0: 3)
} SplitRule;
#define SM_SPLIT_DEF_GAIN 10
#define SM_SPLIT_DEF_CLAMP 20
#define SM_SPLIT_DEF_EASE 8
#define SM_SPLIT_DEF_BAND 8
#define SM_SPLIT_DEF_MARGIN 3

// World.split: POD, snapshotted. on 0: not a split match (everything else zero).
typedef struct SplitState {
    u8 on;
    u8 member;                    // bit per port: the players in the split (each has a body of each side)
    u8 homeb;                     // bit per port: its starting side is B (its camp for the line: the mean percent of the
                                  // A-side starters against the B-side's)
    u8 gmask[2];                  // each side's fighter games (bit per GameId; SM_GAME_COUNT <= 8): any number of games, and
                                  // either side may hold the same game
    u8 _pad[3];
    f32 gain, ease, band, margin; // canonical units (gain: per percent point)
    f32 lo, hi, mid;              // the line's range and the combined span's middle (canonical x)
    f32 line, target;             // the divide now, and where it eases to
    u8 pending[SM_SPLIT_PORTS];   // the player wants the other side and its body is locked
    u16 swaps[SM_SPLIT_PORTS];    // swaps made (diagnostics, tests)
    u32 last_swap[SM_SPLIT_PORTS];// the tick of each player's last swap (presentation: the twin's puppet clock)
    SplitStage stage_b;           // the side not in place's stage state (side B's between ticks)
} SplitState;

// --- setup ---------------------------------------------------------------------------------------------------
// Can a fighter of this game play in a split? (It is in the match and has SplitRules; any two games, the same one too.)
// err says why not.
bool split_game_ok(const MatchAssets *a, GameId g, char *err, size_t errlen);
// A split match from tick 0, after sim_init on assets with a side_b (sm_assets.h): for each of the two players
// (port_a picked fighter A, port_b fighter B), its starting body at its side's stage's spawn point and its twin
// (dormant) at its own stage's; the line in the middle of the two stages' combined span. Instead of
// sim_start_match. False if a fighter could not be spawned or the assets have no side B.
bool split_start(Sim *s, s32 port_a, CharId chr_a, s32 port_b, CharId chr_b, SplitRule rule);
// A split match of 1 to 8 players each with a pair of their own (Half n Half: every player picks two fighters, one of
// each of the match's two games). chr[side] is the player's fighter of side A's game (0) and side B's (1); home the side
// it starts on (and the camp it belongs to for the line: the percent of the A-side starters against the B-side's, the
// line staying put while one camp is empty). Any fighters of any games, a pair of one game or one fighter twice, and
// players of different games. False on a fighter that doesn't play in a split, one that could not be spawned or assets
// without a side B.
typedef struct SplitPlayer {
    s32 port;
    CharId chr[2];
    u8 home;
} SplitPlayer;
bool split_start_players(Sim *s, const SplitPlayer *pl, s32 n, SplitRule rule);

// --- the frame -----------------------------------------------------------------------------------------------
// The side (0 A, 1 B) of a body: the side it was made on (Entity.side).
s32 split_side_of(const World *w, const Entity *e);
// Put side `side`'s stage in place (the assets the code sees, the stage state): a no-op when it is, or outside a
// split. Code that switches a side switches it back to 0 before the tick ends (world_step, sim_step do).
void split_side_as(World *w, s32 side);
s32 split_side_now(const World *w);
// After the tick's phases and the stock rules (sim_step): the line eases to its target and each player's body
// swaps if it wants the other side and may.
void split_step(World *w);
// The body can't swap now (research/crossgame.md §18.3 rule 2, §18.11): hitlag, holds, the ledge, a revival, or a
// state that is neither a swappable class nor one to carry (SplitRules.carry); a lag state (landing lag, jump
// squat) without the twin's own floor under it (the floor rule). Timed intangibility / invincibility carries.
bool split_locked(World *w, const Entity *e);
// The player's anchor (its active body's position x, canonical units) and the side it wants: the other once past
// the line by the margin. -1 without an active body.
f32 split_anchor(const World *w, const Entity *e);
s32 split_wanted_side(const World *w, const Entity *e);
// Body e holds an item or article in its hand (its game's SplitRules.holds, as its game).
bool split_holds(World *w, const Entity *e);
// The player's other body (its twin on the other side), NULL if none.
Entity *split_twin(World *w, const Entity *e);
const Entity *split_twin_c(const World *w, const Entity *e);
// The body's state class (its game's SplitRules.klass; SM_SC_OTHER without one).
u8 split_class(const World *w, const Entity *e);
// The lag or damage state the body would carry to its twin (its game's SplitRules.carry; kind NONE without one).
// Runs as the body's game.
void split_carry(World *w, const Entity *e, SplitCarry *c);
// The body's state allows a swap by itself: a swappable class or a state to carry (neither hitlag, holds nor the
// floor rule considered: split_locked does).
bool split_state_swappable(World *w, const Entity *e);
// The twin's own floor under the body's feet (its stage, within the swap's reach: 3 canonical units up or down),
// in its units: the line (and *y its height), -1 without one (the floor rule: a lag state stays locked then).
s32 split_twin_floor(World *w, const Entity *e, f32 *y);
// The swap itself (tests call it to check the transfer; split_step calls it when allowed): the twin wakes and
// becomes the player's active body. False if there is no twin.
bool split_swap(World *w, Entity *e);
// The same two for any other body of the player (a to-the-beat match's next fighter, sm_beat.h; one stage, the
// split's sides off): split_locked's rules with t's floor (the floor rule) and t's wake; and the swap to t, with
// what split_swap carries (no split counters). The swap is false if t isn't another body of e's player or its game
// has no wake.
bool split_locked_to(World *w, const Entity *e, const Entity *t);
bool split_swap_to(World *w, Entity *e, Entity *t);
// Each live hitbox's record of entity `from` copied for `to` (any entity's hitboxes, fighters' and articles'): a hit
// that touched one body of a player has touched its other (a split's twin, a hybrid's next body: sm_hybrid.h).
void split_carry_records(World *w, s8 from, s8 to);
// A revival's point for body e in a split (research/crossgame.md §18.14): p (its game's units) when it is inside the body's
// half (past the line now by its margin and a pad) over a floor of its own stage; else the half's safe ground point
// nearest p (mirrored into the half), at p's height or SPLIT_REVIVE_RISE over that floor, whichever is higher. Each game's
// revival asks it where its platform goes. p as is outside a split.
Vec2 split_revival_point(World *w, const Entity *e, Vec2 p);
// A game's scale to canonical units in this match (sm_game_scale with the match's size rule).
f32 split_scale(const World *w, GameId g);
// The line's target for two percents (pure: the settings in s).
f32 split_target(const SplitState *s, f32 pa, f32 pb);
