// sm_entity.h — the one simulated-entity type and its components (ARCHITECTURE §2.1).
//
// Everything lives inside World (one arena), so a snapshot is a memcpy. Structs that live in
// World have no implicit padding: the gaps are explicit `_pad` members, zero from the World's
// memset and in every compound literal, so snapshot bytes and checksums can't pick up
// uninitialised stack bytes from a struct copy (checked: sm_layout_check in CMakeLists.txt). There are no pointers
// in any of it: other entities are EntityHandles, and read-only match data (game modules,
// characters, clips, scripts, stage geometry) is named by integer handles into the match's
// MatchAssets (sm_assets.h), resolved through the step context (sm_sim.h). A snapshot is
// then position-independent: its bytes, and so its checksum, are the same on every machine.
// Game data in its original format may be addressed by DataAddr (sm_data.h), which is an
// offset into the match's arena, not a host pointer.
#pragma once
#include "sm_anim.h"
#include "sm_article.h"
#include "sm_hit.h"
#include "sm_script.h"
#include "sm_slow.h"
#include "sm_stage.h"
#include "sm_types.h"

typedef struct World World;
typedef struct Entity Entity;
typedef struct GameModule GameModule;
typedef struct StateDef StateDef;
typedef struct CharData CharData;

// EntityHandle (sm_article.h): index into World.entities (with the slot generation above it for
// articles, entity_handle); -1 = none
typedef u16 GameId;       // SmGame (sm_assets.h): index into MatchAssets.games
typedef u16 CharId;       // index into MatchAssets.chars

// SM_KIND_DORMANT: a fighter body parked in its slot with its state kept, out of play and skipped by
// every phase (ARCHITECTURE §2.9): the inactive form of a transforming fighter (Melee's sleeping Zelda
// or Sheik), a partner waiting for its leader's next stock (Nana asleep).
typedef enum EntityKind { SM_KIND_NONE, SM_KIND_FIGHTER, SM_KIND_ARTICLE, SM_KIND_ITEM, SM_KIND_STAGE, SM_KIND_DORMANT } EntityKind;
typedef enum Situation { SM_GROUND, SM_AIR, SM_LEDGE } Situation;

// --- Posture ---
typedef struct Posture {
    Vec3 pos;
    Vec3 pos_prev;       // start of this frame's move (collision sweeps from here)
    s32 facing;          // +1 right, -1 left
    Vec3 rot;            // model rotation (radians); cosmetic unless a game says otherwise
    f32 scale;
} Posture;

// --- Kinetics: velocity as named channels (§2.3) ---
typedef enum KinChannel {
    KIN_SELF,            // self-driven air velocity (64 vel_air, Melee self_vel)
    KIN_SELF_GROUND,     // self-driven ground velocity: x along the floor, z depth (64 vel_ground)
    KIN_KNOCKBACK,       // knockback, air (64 vel_damage_air, Melee kb_vel)
    KIN_KNOCKBACK_GROUND,// knockback along the floor (scalar in .x)
    KIN_JOSTLE,          // body push from overlapping fighters
    KIN_PUSH,            // shield/attacker push
    KIN_PLATFORM,        // moving-platform carry
    KIN_WIND,
    KIN_GAME0, KIN_GAME1, KIN_GAME2, KIN_GAME3, // for a game's extra components
    KIN_COUNT
} KinChannel;

typedef struct Kinetics {
    Vec3 ch[KIN_COUNT];
    u32 enabled;         // bitmask of KinChannel; the rules' integrate() decides what it means
} Kinetics;

// --- Input: raw pad this frame plus the game's interpretation (§4.1) ---
typedef struct InputRaw {
    s16 stick_x, stick_y, cstick_x, cstick_y; // game-native units (64: ±80, GC: -128..127)
    u8 l_analog, r_analog;
    u8 _pad[2];                               // explicit, always zero (World has no implicit padding)
    u32 buttons;                              // SM_BTN_*
} InputRaw;

enum {
    SM_BTN_A = 1 << 0, SM_BTN_B = 1 << 1, SM_BTN_X = 1 << 2, SM_BTN_Y = 1 << 3,
    SM_BTN_Z = 1 << 4, SM_BTN_L = 1 << 5, SM_BTN_R = 1 << 6, SM_BTN_START = 1 << 7,
    SM_BTN_CU = 1 << 8, SM_BTN_CD = 1 << 9, SM_BTN_CL = 1 << 10, SM_BTN_CR = 1 << 11,
    SM_BTN_DU = 1 << 12, SM_BTN_DD = 1 << 13, SM_BTN_DL = 1 << 14, SM_BTN_DR = 1 << 15,   // the D-pad (taunts)
};

// The canonical pad (FRONTEND §3.2): what one input stream carries per tick, 8 bytes, integers
// only. It has the layout and button bits of engine/session's PadFrame, so a session hands its
// frames over as they are (copied, not cast). Each fighter's game module turns it into its own
// InputRaw (GameModule.input_from_pad), inside the sim.
typedef struct SmPad {
    s8 sx, sy, cx, cy;   // main stick and C-stick, -128..127, +y up
    u8 l, r;             // analog triggers, 0..255
    u16 buttons;         // SM_PAD_*
} SmPad;
_Static_assert(sizeof(SmPad) == 8, "SmPad is the 8-byte wire frame");

enum {
    SM_PAD_A = 1 << 0, SM_PAD_B = 1 << 1, SM_PAD_X = 1 << 2, SM_PAD_Y = 1 << 3,
    SM_PAD_Z = 1 << 4, SM_PAD_L = 1 << 5, SM_PAD_R = 1 << 6, SM_PAD_START = 1 << 7,
    SM_PAD_DU = 1 << 8, SM_PAD_DD = 1 << 9, SM_PAD_DL = 1 << 10, SM_PAD_DR = 1 << 11,
    SM_PAD_CU = 1 << 12, SM_PAD_CD = 1 << 13, SM_PAD_CL = 1 << 14, SM_PAD_CR = 1 << 15,
};

typedef struct InputState {
    InputRaw raw;
    // Interpreted (filled by the game's input policy). Stick values stay in game units.
    s32 stick_x, stick_y, stick_prev_x, stick_prev_y;
    u32 hold, tap, release;
    u8 game[32];         // the game's own counters (64: tap/hold stick timers, ...)
} InputState;

// --- Environment collision state (§2.7) ---
// Collision diamond, as offsets from the entity position: top and bottom points on the
// vertical axis, left and right points at height side_y (left is negative). SSB64's fixed
// diamond has left = -width, right = +width, side_y = center; Melee's bone-driven one fills
// all five independently.
typedef struct Diamond { f32 top, bottom, side_y, left, right; } Diamond;

typedef struct CollState {
    Diamond diamond;     // current shape
    Diamond diamond_prev;// shape at the start of the move (the sweep's start). A fixed-shape
                         // provider (64) keeps it equal to diamond; Melee's bone ECB differs.
    s32 floor_line, ceil_line, lwall_line, rwall_line, cliff_line;
    s32 ignore_line;     // platform being dropped through, -1 = none
    Vec2 floor_normal;   // unit normal of floor_line (64 floor_angle)
    u32 floor_flags;     // SM_SURF_* of the floor segment under the body
    u32 floor_material;  // its game material (friction etc.)
    f32 floor_dist;      // airborne: signed distance down to floor_line (the floor below), else 0
    Vec2 ceil_normal, lwall_normal, rwall_normal;
    Vec2 carry;          // moving-platform / external push added on the first sub-step only
                         // (64 vel_speed + vel_push); zero for static stages
    u32 mask_prev, mask_curr, mask_stat; // SM_COLL_* contact masks
    Vec3 pos_diff;       // this frame's displacement before collision
    Vec2 cliffcatch;     // ledge-grab probe, offset from the position for a body facing right
                         // (mirrored in x when facing left); 64 cliffcatch_coll
    u8 game[32];
} CollState;

// --- State machine (§2.4) ---
typedef struct StateMachine {
    s32 id;              // game-native state id (traces use it); its StateDef comes from the
                         // game module (entity_state, sm_sim.h)
    u32 frame;           // frames since entering, as the game counts them
    u32 script_flags[4]; // script -> code channel (64 motion_vars.flags, Melee cmd_vars)
    u8 vars[64];         // state-scoped variables; games cast to their own structs
    u8 inst[64];         // instance-scoped variables (survive state changes)
} StateMachine;

// --- Animation (§2.6) ---
typedef struct AnimState {
    ClipId clip;
    f32 time;            // frames since clip start (continuous)
    f32 rate;
    bool ended;
    bool looped;         // wrapped on this frame
    u8 _pad[2];
    Vec3 root_prev;      // root-motion bone translation last frame
} AnimState;

// --- Link: ownership and identity (ARCHITECTURE §2.1) ---
// Articles, projectiles and items name the entity that spawned them. Handles, not pointers:
// an EntityHandle for an article is its slot index with the slot's generation above it
// (entity_handle), so a handle to a despawned article no longer resolves (world_entity) even
// after its slot is reused. Fighters keep their slot for the whole match and are still named by
// plain index where the games already do that (grab partners, damage sources).
typedef struct Link {
    EntityHandle owner;  // the entity that spawned this one (SM_NO_ENTITY for fighters)
    u32 serial;          // match-wide spawn order (World.spawn_serial): the entity's id in traces
    u16 gen;             // this slot's generation: bumped by every world_spawn into it
    u8 freed;            // world_despawn freed the slot: world_spawn may reuse it
    u8 _pad;
} Link;
#define SM_NO_ENTITY (-1)

// --- Fighter-only bits ---
typedef struct Fighter {
    CharId chr;
    u8 role;             // SmBodyRole (sm_world.h): what this body is to its player; 0 = its leader
    u8 body;             // which of its player's bodies it is (PlayerBodies.slot index, a trace's "sub")
    s32 port;
    s32 jumps_used;
    f32 percent;
    s32 hitlag, hitstun;
    bool fastfall;
    u8 _pad1;
    u16 ledge_tick;      // (tick + 1) & 0xFFFF of its last ledge catch, under the tiebreak rule only
                         // (sm_ledge_catch_mark); 0 otherwise
    // Another game's slow on this fighter (Smash 4's Witch Time on a fighter of another game: sm4sh_slow.c). Its own game has no
    // fractional frame step, so the World runs its Act, Move, Collide and Grab only on the ticks that complete one of its
    // frames (world_step): at 1/8 it moves one frame in eight ticks. Zero (off) unless set; a game's own slow (Smash 4's
    // Sm4shExt.slow) is apart from it.
    SmSlow xslow;
} Fighter;

struct Entity {
    EntityKind kind;
    GameId game;
    u8 side;             // a split match's side (sm_split.h) the entity lives on: 0 A, 1 B; always 0 outside a split
    u8 _pad[1];
    Posture posture;
    Situation situation;
    Kinetics kin;
    InputState input;
    CollState coll;
    StateMachine sm;
    AnimState anim;
    Pose pose;           // skeletal pose, for games whose sim reads bones (§2.6)
    ScriptThread scripts[SM_SCRIPT_THREADS_MAX];   // the game uses the first GameModule.script_threads
    Fighter fighter;
    Link link;           // owner and identity (articles); zero-owner fighters
    Article art;         // SM_KIND_ARTICLE: the shared projectile/article state (sm_article.h)
    Hits hit;            // hitboxes, hurtboxes, body and shield state, staleness (sm_hit.h)
    u8 game_ext[8192];   // per-game, per-character extension block (§2.1); POD, no pointers (Brawl's Project REX work: the flat 0x880-byte Project+Ex LA block; 6720 -> 8192 when Brawl's BrawlExt took its LA block behind the nominal arrays; the Ultimate work-variable banks and the other games' blocks fit in the same storage)
};
