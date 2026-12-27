// sm_env.h — environment collision: moving a body through stage geometry (ARCHITECTURE §2.7).
//
// One resolver in the core, parameterized per game (EnvRules). A game may override pieces
// through the hooks in EnvRules when parameters can't express its behaviour; that is the
// escape hatch, and each use should say which trace forced it.
//
// Calling convention (every game): the entity's Posture.pos has already been integrated for
// this frame and Posture.pos_prev holds the start-of-frame position. CollState.diamond (and
// diamond_prev, the shape at the start of the move) describe the body. The resolver sweeps
// pos_prev -> pos in sub-steps, fixes pos against the geometry, and updates CollState.
//
// The model (SSB64's, and the shape every game shares):
// - A body is a diamond: bottom, top and two side points. Its points and edges are swept
//   against lines of the matching kind; a line only blocks motion into its solid side.
// - Grounded, a body stays on its floor line: the bottom point is projected onto the line each
//   sub-step. At the line's end the edge policy decides (run off, teeter, stop); a bottom
//   point that crosses a different floor moves onto it.
// - Airborne, walls then the ceiling then the floor are resolved, then a ledge probe runs.
//   Landing, ledge catch and a heavy ceiling hit end the sweep early.
#pragma once
#include "sm_entity.h"

// Contact masks (CollState.mask_curr: contacts this frame; mask_stat: resolved state this frame).
enum {
    SM_COLL_FLOOR = 1 << 0,
    SM_COLL_CEIL = 1 << 1,
    SM_COLL_LWALL = 1 << 2,
    SM_COLL_RWALL = 1 << 3,
    SM_COLL_CLIFF_L = 1 << 4,     // caught a ledge at a floor's left end (body facing right)
    SM_COLL_CLIFF_R = 1 << 5,     // ... right end (body facing left)
    SM_COLL_FLOOREDGE = 1 << 6,   // teeter snap happened (64 MAP_FLAG_FLOOREDGE)
    SM_COLL_CEIL_HEAVY = 1 << 7,  // hit a ceiling hard enough to bonk
    SM_COLL_EDGESTOP_L = 1 << 8,  // stopped at a floor's left end (SM_EDGE_STOP)
    SM_COLL_EDGESTOP_R = 1 << 9,  // ... right end
    // mask_stat, airborne: the side point's own sweep crossed a wall of that kind and the sub-step that ended pushed the
    // body out of it; the top point's sweep crossed a ceiling (Melee's Collide_*WallHug / Collide_CeilingHug)
    SM_COLL_LWALL_HUG = 1 << 10,
    SM_COLL_RWALL_HUG = 1 << 11,
    SM_COLL_CEIL_HUG = 1 << 12,
};

// What a grounded mover does at the end of its floor line (per state; §2.4 edge policy).
typedef enum EdgePolicy {
    SM_EDGE_RUN_OFF,    // leave the ground (caller then sets a fall state)
    SM_EDGE_TEETER,     // snap back to the edge and flag SM_COLL_FLOOREDGE (64 CLIFFEDGE, Melee teeter);
                        // if the teeter conditions fail, run off
    SM_EDGE_STOP,       // stop at the edge, stay grounded (64 STOPEDGE)
} EdgePolicy;

// Air sweep options.
enum {
    SM_AIR_ALLOW_CLIFF = 1 << 0,  // may catch ledges (the caller leaves it out during a regrab lockout)
    SM_AIR_DROP_PASS = 1 << 1,    // pass through drop-through platforms this frame (the state's
                                  // stick test said so: 64 proc_pass, Melee FallSpecial)
    SM_AIR_PROJECT = 1 << 2,      // touch floors without landing (64 MAP_PROC_TYPE_PROJECT)
    SM_AIR_PASS_PER_LINE = 1 << 4, // with DROP_PASS: the platforms are skipped line by line (Melee's callback in mpCheckFloor), not after the nearest floor is picked
    SM_AIR_CEIL_HEAVY = 1 << 3,   // a fast upward ceiling hit is a bonk (64 MAP_PROC_TYPE_CEILHEAVY)
};

// Air sweep results.
enum {
    SM_ENV_LANDED = 1 << 0,
    SM_ENV_HIT_CEIL = 1 << 1,
    SM_ENV_HIT_WALL = 1 << 2,
    SM_ENV_CLIFF = 1 << 3,        // CollState.cliff_line is the ledge's floor line; mask_stat says which end
    SM_ENV_CEIL_HEAVY = 1 << 4,
};

typedef struct EnvRules {
    // Sub-stepping: a move whose largest axis delta exceeds substep_max is split into
    // floor(delta / substep_max) + 1 equal steps (64: 250, Melee: 6).
    f32 substep_max;
    // Teeter: snap point is this far in from the edge (64: 40); teeter only when facing the
    // edge and the stick doesn't push this far past it (64: 60, stick units).
    f32 edge_teeter_inset;
    s32 edge_teeter_stick_away;
    // Stop-at-edge: the wall probe starts this far in from and above the edge (64: 1).
    f32 edge_stop_wall_probe;
    // Ledge probe: a caught ledge must be within this distance of the line's end (64: 800).
    f32 ledge_reach;
    // Heavy ceiling hit: self (KIN_SELF) vertical velocity at or above this (64: 30).
    f32 ceil_heavy_vel_y;
    // Grounded: at a line's end, continue onto the line linked there if it is a floor
    // (Melee's floor chains). SSB64 does not; its bottom-point sweep catches connected floors
    // that rise, and a body leaving onto a falling one leaves the ground.
    bool floor_follow_links;
    // A ledge held by another body facing the same way can't be caught (64: yes).
    bool ledge_occupancy;
    // The diamond changes shape during the move (Melee's bone-driven ECB): the caller sets
    // CollState.diamond_prev to the current shape and CollState.diamond to the desired one.
    // The sub-step count also covers the largest change of a side point's x or the top/side
    // points' y, and each sub-step first moves the shape a 1/(steps left) part of the way; the
    // shape reached is left in CollState.diamond (short of the desired one if the move ended
    // early). ref: melee mpcoll.c:mpColl_80043754 / mpCollInterpolateECB. Off for SSB64.
    bool diamond_substeps;
    // Floors are projected onto this far above the line (Melee: 0.0001, mpLib_8004DD90_Floor).
    f32 floor_offset;
    // An airborne body lands when its bottom point comes down to the standing height (floor_offset above the line),
    // not only through the line (Melee: a full hop's symmetric fall ends at 0.0001 and lands that frame).
    bool land_at_offset;
    // A point may lie this far past a line's end and still project onto it, clamped to the end
    // (Melee: 0.1). 0 = the core's 0.001.
    f32 line_slop;
    // The slop of a body leaving the ground at a floor's end (SM_EDGE_RUN_OFF), when it differs from line_slop for this body (0 = line_slop).
    f32 (*line_slop_run)(const World *w, const Entity *e);
    // Landing puts the body's origin on the floor, not its bottom point, while the diamond's
    // bottom is above the origin (Melee: the ECB bottom stays up after takeoff; ref:
    // mpcoll.c:mpColl_80044838_Floor with ignore_bottom = ECB bottom > 0).
    bool land_origin;
    // Landing also follows the floor chain from the line the bottom point crossed to the line
    // under the landing point (Melee: a landing that crosses one line of a chain but ends over the
    // next, as a wavedash onto a ledge's short floor does; ref: mpcoll.c:mpColl_80044838_Floor via
    // mplib.c:mpLib_8004DD90_Floor). Uses floor_follow_links' chains.
    bool land_follow_links;
    // A grounded body that moves past its floor's end keeps its height (Melee: the ground
    // procedure then runs an air move, ref: mpcoll.c:mpColl_8004ACE4); SSB64 puts it at the
    // end's height.
    bool leave_keeps_y;
    // A grounded body whose sub-steps run it off its floor's end in the middle of a long move keeps the rest of the move (Brawl: the
    // probe's Fox Illusion, 17.4 in a frame, leaves FD's edge and ends 5.8 farther out than the third sub-step's start). Claim brawl.env.leave-move.
    bool leave_keeps_move;
    // Walls are tested left then right this many times per sub-step (0 = once). Melee: twice
    // (ref: mpcoll.c:mpColl_80046904 air, mpColl_8004ACE4 ground).
    u8 wall_passes;
    // A grounded body is also pushed down out of ceilings (Melee: mpColl_8004ACE4 checks the
    // ceiling after the walls; SSB64 doesn't).
    bool ground_ceiling;
    // An airborne body's top point leaves a ceiling segment steeper than this slope (|dy/dx|) alone, and its side points meet
    // every sloped ceiling segment as a wall that faces the way the segment's normal leans (pushed out sideways) (Smash 4:
    // Peach's float stops where her right side point meets Final Destination's 35.9-degree underside, her top 3 past it, and a
    // launch up into it slides along it with no ceiling bounce; claim sm4sh.env.steep-ceiling-side). 0 = off.
    f32 ceil_side_slope;
    // A grounded body also takes a floor its previous shape's middle-to-feet sweep crosses, and never
    // one of its own floor's chain (Melee: mpColl_8004A908_Floor; SSB64 only sweeps the feet).
    bool ground_cross_mid;
    // With ground_cross_mid: the middle-to-feet sweep takes only a floor whose object rose this frame (vel.y > 0): a moving
    // floor rising up through a standing body picks it up, one sinking down through it doesn't (Brawl: Delfino Plaza's
    // platforms rising through the fighters on a stop, the town's floors passing down through the platforms; claim
    // brawl.env.rising-floor).
    bool ground_cross_rising;
    // Escape hatches; NULL = core behaviour.
    bool (*ground)(World *w, Entity *e, EdgePolicy edge);
    u32 (*air)(World *w, Entity *e, u32 flags);
    // Replaces the core's ledge probe: with SM_AIR_ALLOW_CLIFF, called after each airborne
    // sub-step that didn't land, with the sub-step's start and end and the body's shape then. The
    // game records what it finds in its own state and the sweep goes on (Melee's probe is a box
    // swept over each sub-step, and every sub-step can add a ledge: mpcoll.c:mpColl_80046904).
    void (*ledge)(World *w, Entity *e, Vec2 prev, Vec2 pos, const Diamond *d);
    // The line connected at a line's low (high = false) or high end, when a game's links change
    // during a match (Melee's second link set, preferred while its line is enabled and within 2
    // units: mplib.c:mpLineGetNext / mpLineGetPrev). NULL: StageLine.prev / next.
    s32 (*line_link)(const World *w, const Stage *st, s32 line, bool high);
    // Where a point on a move from last frame's position is once the line has moved this frame
    // (Melee's mpCheck*Remap: the move's start carried by the line, mpRemap2d from its previous
    // vertices to its current ones), so a moving line meets a body its motion ran into. Applied to
    // the first sub-step's moves from last frame. NULL: lines are tested where they are now.
    Vec2 (*remap)(const World *w, const Stage *st, s32 line, Vec2 p);
    // How a point on one of its stage's own lines moves this frame: the carry of a body standing there (Melee's
    // mpGetSpeed: the point's place along the line last frame, then on the line now, so a line that turns or scales
    // carries each point as it moves). NULL: the line's object's move (StageObject.vel), right for a translation.
    // Every game's fighters ride another game's stage through it (env_floor_carry).
    bool (*line_speed)(const World *w, s32 line, Vec2 p, Vec2 *out);
    // A fighter's move ended on one of its stage's own floor lines at p: kind 1 a landing, 2 standing (Melee's
    // mpCollEnd telling the line's joint: Kongo Jungle's planks kicked by a landing, its logs sinking under a
    // fighter). The stage's game calls it for its own fighters itself; the resolver calls it for every other
    // game's (through their view's units and line ids), so a stage's script answers every game's fighters.
    void (*line_contact)(World *w, s32 line, s32 kind, Vec2 p);
    // --- another game's stage (research/crossgame.md §1.3; sm_assets.h StageView) ---
    // This game's bodies walk multi-vertex lines (SSB64). Off: another game's polylines are split into
    // single segments for it.
    bool polylines;
    // Its stages' material ids to the shared SM_MAT_* (out), and the shared ones to its own (in), for
    // its friction and footstep rules on another game's stage. NULL: every material is SM_MAT_NORMAL
    // out, and 0 in.
    u32 (*material_out)(u32 native);
    u32 (*material_in)(u32 shared);
    // The raw per-line flags (StageVertex.game_flags) its rules read, made from a foreign line's shared
    // surface flags (SM_SURF_*) and kind. NULL: 0.
    u32 (*surface_in)(u32 surf, u8 kind);
} EnvRules;

// Grounded move: keep the body on its floor line (following slopes and connected lines),
// resolve walls, apply the edge policy. Returns true if still grounded: on a floor, stopped
// at an edge, or teetering (mask_stat has SM_COLL_FLOOREDGE; the caller enters its teeter
// state). False means the body left the ground; floor_line is then the floor below, or -1.
bool env_ground(World *w, Entity *e, EdgePolicy edge);

// Airborne move: resolve walls, ceilings, floors (landing) and ledges per SM_AIR_* flags.
// Returns SM_ENV_* bits. On landing, floor_line/normal/flags describe the new floor; while
// airborne, floor_line is the floor below (-1 if none) and floor_dist the distance to it.
u32 env_air(World *w, Entity *e, u32 flags);

// Queries.
bool env_floor_edge_l(const World *w, s32 line, Vec2 *out);
bool env_floor_edge_r(const World *w, s32 line, Vec2 *out);
// Vertical distance from p to floor line `line` (positive = the floor is above p), with the
// segment's normal and surface flags. False if p is outside the line's x range.
bool env_floor_project(const World *w, s32 line, Vec2 p, f32 *dist, Vec2 *normal, u32 *flags);
// The move this frame of the object carrying line `line` (a moving stage part's, a runtime piece's: sm_piece.h)
// in the running game's units; false when the line isn't there. Static lines give 0.
bool env_line_speed(const World *w, s32 line, Vec2 *out);
// The carry of a body standing at p on floor line `line` of the running game's view (its units): how that point of
// the floor moves this frame, by the stage's game's rule (EnvRules.line_speed, through the view's units and line
// ids), else the line's object's move (env_line_speed). False when the line isn't there.
// (research/crossgame.md §17: what every game's fighters take from another game's moving floors.)
bool env_floor_carry(const World *w, s32 line, Vec2 p, Vec2 *out);
// The nearest floor at or below p (any floor, drop-through included); -1 if none.
s32 env_floor_below(const World *w, Vec2 p, f32 *dist);
// Line queries for game code that walks the lines itself (SSB64's Thunder Jolt), in the running game's view:
// a line's kind (SM_LINE_*; -1 when it isn't there or its object is off: mpCollisionCheckExistLineID); the line
// linked at its low end (left for floors and ceilings, bottom for walls) or high end (StageLine.prev / next,
// -1 none); its low or high end point; the distance across to it from p (positive when the line is above or
// right of p) and its normal there, false when p is outside its extent (mpCollisionGetFCCommon / LRCommon);
// the line of `kind` a move from a to b crosses first, and where (mpCollisionCheck*LineCollisionSame: a moving
// line's start isn't carried with it).
s32 env_line_kind(const World *w, s32 line);
s32 env_line_link(const World *w, s32 line, bool high);
bool env_line_end(const World *w, s32 line, bool high, Vec2 *out);
bool env_line_project(const World *w, s32 line, Vec2 p, f32 *dist, Vec2 *normal);
bool env_line_sweep(const World *w, u8 kind, Vec2 a, Vec2 b, Vec2 *at, s32 *line);
