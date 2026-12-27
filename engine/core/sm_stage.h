// sm_stage.h — shared stage geometry (ARCHITECTURE §2.7, §3).
//
// Lines are polylines of one or more segments, each classified as floor / ceiling / left wall /
// right wall. Melee and later games store single segments (two vertices); SSB64 stores
// multi-vertex lines, and its line ids name the whole polyline, so a line id means the same
// thing in our traces and the game's. Lines belong to collision objects that can move each
// frame (moving platforms). Importers produce this from each game's format: SSB64 line groups,
// Melee map collision, Brawl collision def, LVD. Coordinates are in the game's own units.
//
// Orientation conventions (every importer normalizes to these):
// - A floor's open side is +y, a ceiling's -y. A RWALL faces right (+x): its solid side is to
//   its left, and a body's left point hits it. A LWALL faces left (-x).
// - "low" end: a floor's or ceiling's left end, a wall's bottom end. "high" end: right / top.
#pragma once
#include "sm_types.h"

typedef enum LineKind { SM_LINE_FLOOR, SM_LINE_CEIL, SM_LINE_RWALL, SM_LINE_LWALL, SM_LINE_KIND_COUNT } LineKind;

// Surface flags (a superset; each game sets the ones it has).
enum {
    SM_SURF_PASS = 1 << 0,        // drop-through platform
    SM_SURF_LEDGE_L = 1 << 1,     // grabbable when the line's left end is approached (a fighter facing right)
    SM_SURF_LEDGE_R = 1 << 2,     // grabbable at the right end (a fighter facing left)
    SM_SURF_NO_WALLJUMP = 1 << 3,
    SM_SURF_SUPERSOFT = 1 << 4,   // Brawl: fast launches pass through
};

// Materials shared between games (EnvRules.material_out / material_in): the few with gameplay effects.
// A stage's own vertices keep its game's ids; another game sees them through these (StageView).
enum { SM_MAT_NORMAL, SM_MAT_ICE, SM_MAT_SLIPPERY, SM_MAT_GRIPPY, SM_MAT_COUNT };

// A vertex, plus the surface of the segment that starts at it (the last vertex of a line
// carries its own attributes but no segment starts there). Single-segment games put the
// line's surface on its first vertex.
typedef struct StageVertex {
    Vec2 pos;            // base (object-local) position
    u32 flags;           // SM_SURF_*
    u32 material;        // game-defined material id (friction etc. is the game's business)
    u32 game_flags;      // the game's raw per-vertex/per-line flags, kept for its rules
} StageVertex;

typedef struct StageLine {
    s32 v0, nverts;      // polyline verts[v0 .. v0+nverts-1] in the game's stored order (nverts >= 2)
    u8 kind;             // LineKind
    s32 object;          // index into Stage.objects
    s32 prev, next;      // line connected at the low / high end (any kind), -1 = none
    f32 lo, hi;          // extent across the line's normal axis (y for floors/ceilings, x for walls),
                         // object-local; filled by stage_finalize, used for culling
} StageLine;

// A collision object. In a Stage (immutable geometry) offset/vel are the object's state at the
// start of a match; the running values live in World.stage (StageState), which is sim state
// and rolls back. Geometry queries see the World's values through a stage view (sm_world.h
// world_stage_view): a copy of the Stage header whose `objects` points at World.stage.obj.
// An object's vertices are placed by its transform: world = base + lin * base + offset, where lin
// is the transform's linear part minus the identity (row-major 2x2; all zero, as every static
// object has it, is a pure translation and adds exactly nothing). Games whose collision follows
// animated joints (Melee's collision joints: scale and rotation too) set lin; the rest leave it 0.
typedef struct StageObject {
    Vec2 offset;         // current translation applied to its lines' vertices
    Vec2 vel;            // this frame's displacement (platform carry)
    s32 binding;         // game-defined animated binding, -1 = static
    u32 flags;           // SM_OBJ_*
    f32 lin[4];          // linear part minus the identity (see above)
} StageObject;

enum {
    SM_OBJ_OFF = 1 << 0, // the object's lines are gone (disabled or hidden): nothing collides with them
};
// An object's flags may add surface flags to every line it carries: (SM_SURF_* << SM_OBJ_SURF_SHIFT). Only the
// runtime pieces use it (their surface is the piece's, set while the match runs: sm_piece.h); a stage's own
// objects never do, so stage_line_flags is its vertices' flags there.
#define SM_OBJ_SURF_SHIFT 8

// --- runtime pieces (sm_piece.h; research/crossgame.md §15) ---------------------------------------------------
// Collision that entities make while the match runs (Steve's blocks) is a fixed set of slots appended to every
// stage and every StageView when the match's assets are built (stage_add_pieces): SM_MAX_PIECES boxes of four
// lines each (a floor on top, its left and right walls, a ceiling under it), base geometry a unit box placed by
// its objects' transforms (offset and lin, as any stage object). A slot's three objects (the top; the walls; the
// ceiling) live in World.stage.obj at fixed indices past the stage's own objects, all SM_OBJ_OFF until a piece
// is spawned in the slot. So the line index space of every view is [0, piece_line0) the stage's own lines, then
// the pieces' lines: a game's code that keeps per-line data of its own stage asks stage_line_own first.
#define SM_MAX_PIECES 32
#define SM_PIECE_LINES 4     // per slot: SM_PL_TOP, SM_PL_LWALL, SM_PL_RWALL, SM_PL_CEIL
#define SM_PIECE_OBJS 3      // per slot: SM_PO_TOP, SM_PO_WALLS, SM_PO_CEIL
enum { SM_PL_TOP, SM_PL_LWALL, SM_PL_RWALL, SM_PL_CEIL };
enum { SM_PO_TOP, SM_PO_WALLS, SM_PO_CEIL };
#define SM_PIECE_OBJ0 SM_MAX_STAGE_OBJECTS                                  // the first slot's first object
#define SM_STAGE_OBJ_CAP (SM_MAX_STAGE_OBJECTS + SM_MAX_PIECES * SM_PIECE_OBJS)

// Mutable stage state: moving platforms and stage objects (ARCHITECTURE §2.1). POD, no pointers.
// Hazard timers and ledge occupancy, if a game keeps them per stage, go here too: `game` is the
// stage's game's own block (its layout is that game's; all bytes defined, zero at match start).
#define SM_MAX_STAGE_OBJECTS 128   // Poke Floats: 26 joints, 17 dynamic lines, 26 lines whose vertices it places one by one
#define SM_STAGE_GAME_BYTES 4096    // Melee keeps each object's last transform (MeleeGrState.prev)
typedef struct StageState {
    s32 nobjects;                          // the stage's own (the pieces' objects are past SM_PIECE_OBJ0)
    StageObject obj[SM_STAGE_OBJ_CAP];
    u8 game[SM_STAGE_GAME_BYTES];
} StageState;

typedef enum StagePointKind {
    SM_POINT_SPAWN,      // index = player slot
    SM_POINT_RESPAWN,
    SM_POINT_ITEM,
    SM_POINT_OTHER,      // anything else the game places (hazard anchors, ...); see game_kind
} StagePointKind;

typedef struct StagePoint { Vec3 pos; s32 kind; s32 index; s32 game_kind; } StagePoint;

typedef struct StageRect { f32 left, right, top, bottom; } StageRect;

typedef struct Stage {
    const char *game;    // "ssb64", "melee", ...
    s32 nverts, nlines, nobjects, npoints;
    StageVertex *verts;
    StageLine *lines;
    StageObject *objects;
    StagePoint *points;
    StageRect blast;     // leaving this rectangle is a KO
    StageRect camera;
    StageRect bounds;    // extent of the collision geometry
    // Runtime pieces (stage_add_pieces): npieces slots, their lines from piece_line0 on (SM_PIECE_LINES each) and
    // their objects at SM_PIECE_OBJ0 on (`objects` then holds SM_STAGE_OBJ_CAP entries; nobjects stays the
    // stage's own count). npieces 0: the lines are all the stage's own.
    s32 piece_line0, npieces;
} Stage;

// Fill derived data (StageLine.lo/hi) after an importer has built the stage.
void stage_finalize(Stage *st);
// Append the runtime pieces' slots (see SM_MAX_PIECES) to a stage whose arrays are heap-owned (realloc'd): the
// unit box's vertices times k (the view's scale: its units over the stage's), every slot's objects off. Does
// nothing to a stage that has them already.
void stage_add_pieces(Stage *st, f32 k);
// The stage's own counts (without the pieces' slots), for code that saves or describes the stage itself.
static inline s32 stage_nlines_own(const Stage *st) { return st->npieces ? st->piece_line0 : st->nlines; }
static inline s32 stage_nverts_own(const Stage *st)
{
    return st->npieces ? st->lines[st->piece_line0].v0 : st->nverts;
}
// A stage line of the stage's own (else a runtime piece's: no game's per-line stage data covers it).
static inline bool stage_line_own(const Stage *st, s32 line) { return !st->npieces || line < st->piece_line0; }
// A runtime piece's line that isn't there now (its slot empty, or that side of its box absent). Every walk over
// a stage's lines skips these: their template boxes sit at the origin, off.
static inline bool stage_line_absent(const Stage *st, s32 line)
{
    return !stage_line_own(st, line) && (st->objects[st->lines[line].object].flags & SM_OBJ_OFF);
}
// The piece slot whose line this is, or -1.
static inline s32 stage_line_piece(const Stage *st, s32 line)
{
    return st->npieces && line >= st->piece_line0 && line < st->nlines ? (line - st->piece_line0) / SM_PIECE_LINES : -1;
}
static inline s32 stage_piece_line(const Stage *st, s32 slot, s32 which) { return st->piece_line0 + slot * SM_PIECE_LINES + which; }

static inline s32 stage_line_nsegs(const Stage *st, s32 line) { return st->lines[line].nverts - 1; }
// World-space position of vertex i (0-based, stored order) of a line.
Vec2 stage_line_vert(const Stage *st, s32 line, s32 i);
// Surface attributes of segment i of a line (from its starting vertex).
static inline const StageVertex *stage_line_surf(const Stage *st, s32 line, s32 seg)
{
    return &st->verts[st->lines[line].v0 + seg];
}
// Surface flags (SM_SURF_*) of segment `seg` of a line: its vertex's, plus what its object adds (a runtime
// piece's: SM_OBJ_SURF_SHIFT). Use this, not stage_line_surf()->flags, wherever a piece's line may be met.
static inline u32 stage_line_flags(const Stage *st, s32 line, s32 seg)
{
    return st->verts[st->lines[line].v0 + seg].flags | ((st->objects[st->lines[line].object].flags >> SM_OBJ_SURF_SHIFT) & 0xFFu);
}
// World-space first and last vertex of a line (stored order).
Vec2 stage_line_p0(const Stage *st, s32 line);
Vec2 stage_line_p1(const Stage *st, s32 line);
// World-space end of a line: floors/ceilings: high = right end, low = left end; walls:
// high = top, low = bottom. Of the two polyline ends, the one further in that direction
// (ties go to the last vertex, as SSB64's mpCollisionGetLREdge / GetUDEdge do).
Vec2 stage_line_end(const Stage *st, s32 line, bool high);
// Object translation of a line (zero for static geometry).
static inline Vec2 stage_line_offset(const Stage *st, s32 line)
{
    return st->objects[st->lines[line].object].offset;
}
// A base (object-local) point placed by an object's transform.
static inline Vec2 stage_obj_point(const StageObject *o, Vec2 p)
{
    Vec2 q = { p.x + (o->lin[0] * p.x + o->lin[1] * p.y), p.y + (o->lin[2] * p.x + o->lin[3] * p.y) };
    q.x += o->offset.x;
    q.y += o->offset.y;
    return q;
}
static inline bool stage_obj_linear(const StageObject *o)
{
    return o->lin[0] != 0.0F || o->lin[1] != 0.0F || o->lin[2] != 0.0F || o->lin[3] != 0.0F;
}
// The line exists this frame (its object isn't SM_OBJ_OFF).
static inline bool stage_line_on(const Stage *st, s32 line)
{
    return !(st->objects[st->lines[line].object].flags & SM_OBJ_OFF);
}
