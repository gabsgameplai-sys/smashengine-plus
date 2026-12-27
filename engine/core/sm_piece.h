// sm_piece.h — runtime collision pieces: stage collision an entity makes while the match runs
// (research/crossgame.md §15). Steve's blocks are the first; the core knows nothing of them.
//
// A piece is a box of stage collision owned by an entity of some game: a floor on top, walls at its sides and
// a ceiling under it, each present or not by its flags, the top optionally drop-through or grabbable at its
// ends. Every game's fighters meet it through their own environment code exactly as they meet the stage's
// lines, because it *is* stage lines: every stage (and every StageView) carries SM_MAX_PIECES slots of four
// lines (sm_stage.h, stage_add_pieces) whose objects live in World.stage.obj past the stage's own. Spawning a
// piece turns its slot's objects on and places them (offset and lin: the unit box scaled to the piece's size);
// moving it sets their vel, which is how every game's riders are carried (each game's own floor-speed rule,
// KIN_PLATFORM). All of it is World state: POD, snapshotted, rolled back with the rest.
//
// Units: a piece's position and size are kept in the stage's units, like the stage's moving objects; the API
// takes and gives them in the calling game's units (its view's k).
//
// Hits: once a frame, after Detect, every live entity's active hitboxes (any game; fighters and articles) are
// tested against the pieces that take hits (SM_PIECEF_HITTABLE), in the attacker's units. A contact's damage is
// the attacker's game's (XgRules.piece_damage: its staling and multipliers as for any target; else the
// hitbox's damage) and goes to the piece's game (PieceRules.hit), which owns the piece's HP and its breaking.
// A hitbox group touches a piece once until the group's hitboxes are made again (a FIRST hitbox) or go away.
#pragma once
#include "sm_stage.h"

typedef struct World World;
typedef struct Entity Entity;

enum {
    SM_PIECEF_WALLS = 1 << 0,     // its sides are walls (left: LWALL, right: RWALL)
    SM_PIECEF_CEIL = 1 << 1,      // its underside is a ceiling
    SM_PIECEF_PASS = 1 << 2,      // its top is a drop-through platform (SM_SURF_PASS)
    SM_PIECEF_LEDGE = 1 << 3,     // the top's two ends are ledges (SM_SURF_LEDGE_L | _R)
    SM_PIECEF_HITTABLE = 1 << 4,  // hitboxes strike it (PieceRules.hit)
    SM_PIECEF_NOTOP = 1 << 5,     // no floor on top either: no stage lines at all, a target for hits only
                                  // (Steve's crafting table, a minecart's body)
};
#define SM_PIECE_SOLID (SM_PIECEF_WALLS | SM_PIECEF_CEIL)

#define SM_PIECE_WORDS 8          // the owner game's own per-piece state
#define SM_PIECE_RECS 6           // hitbox groups remembered per piece

typedef struct PieceRec {
    s8 attacker;                  // entity index, -1 = empty
    u8 group;                     // its hitbox group
    u8 _pad[2];
    u32 serial;                   // the attacker's Link.serial (a reused slot is another attacker)
} PieceRec;

typedef struct Piece {
    u8 used;
    u8 flags;                     // SM_PIECEF_*
    u8 game;                      // the GameId whose PieceRules run it
    u8 material;                  // SM_MAT_*: what every game's friction reads on its top
    s8 owner;                     // the entity that made it (-1: none left)
    u8 _pad;
    u16 kind;                     // the owner game's own kind
    u32 serial;                   // PieceState.serial when spawned
    u32 owner_serial;             // the owner's Link.serial then
    u32 tick;                     // World.tick when spawned
    Vec2 pos;                     // bottom centre, stage units
    Vec2 size;                    // width, height, stage units
    Vec2 vel;                     // this frame's move (stage units): its riders' carry
    Vec2 drift;                   // a set speed the core moves it by every frame, before its game's step (stage units)
    f32 hp;                       // the piece game's units (SM_PIECEF_HITTABLE)
    u32 words[SM_PIECE_WORDS];    // the piece game's own state
    PieceRec rec[SM_PIECE_RECS];
} Piece;

typedef struct PieceState {
    u32 serial;                   // pieces spawned so far
    u32 n;                        // slots in use (a quick "none")
    Piece p[SM_MAX_PIECES];
} PieceState;

// A new piece, in the spawning game's units.
typedef struct PieceDesc {
    Vec2 pos;                     // bottom centre
    Vec2 size;                    // width, height
    u8 flags, material;
    u16 kind;
    f32 hp;
    u32 words[SM_PIECE_WORDS];
} PieceDesc;

// One hitbox's contact with a piece (PieceRules.hit).
typedef struct PieceHit {
    s8 attacker;                  // the entity whose hitbox struck
    s8 credit;                    // the fighter it scores for (article_credit), -1 none
    s8 hitbox;                    // its slot
    u8 game;                      // the attacker's GameId
    f32 damage;                   // as the attacker's game deals it to any target
    Vec3 pos;                     // the hitbox's centre, the piece game's units
    // The hitbox's knockback description (the cross-game fields of an XHit), for a piece game whose pieces are targets that fly (Brawl's Subspace enemies, a hit
    // taken by the victim's own formula): angle in the attacker's game, growth / base / weight-set as its hitbox has them, the element id and hitlag multiplier.
    s16 angle;
    u8 element;
    u8 _pad;
    f32 kbg, bkb, wkb;
    f32 hitlag_mul;
} PieceHit;

// A game's side of its own pieces (GameModule.piece).
typedef struct PieceRules {
    // Once a frame after the stage's own step (World.stage moved), for each of its pieces: lifetime, falling
    // (piece_place), its owner's state. May destroy it.
    void (*step)(World *w, s32 slot);
    // A hitbox struck it (SM_PIECEF_HITTABLE): its HP, its breaking (piece_destroy).
    void (*hit)(World *w, s32 slot, const PieceHit *h);
    // Optional: the piece's own shape inside its box. A hitbox (swept from a to b, radius r; the piece game's units) that reaches the box touches the piece only if
    // this says so; a miss leaves no record (the group may touch it later in its sweep). NULL: the box is the shape. Pure (no state is written).
    bool (*reach)(const World *w, s32 slot, Vec2 a, Vec2 b, f32 r);
} PieceRules;

// Every slot empty (world_init).
void pieces_init(World *w);
// A new piece of game `game` for entity `owner` (-1 none): the lowest free slot, or -1 when all are taken.
// pos and size in `game`'s units.
s32 piece_spawn(World *w, s32 owner, u8 game, const PieceDesc *d);
// Remove it: its lines are gone this frame (a fighter standing on it falls).
void piece_destroy(World *w, s32 slot);
// Move it to pos (bottom centre, `game`'s units); its vel is the move (its riders' carry this frame).
void piece_place(World *w, s32 slot, u8 game, Vec2 pos);
// A set speed (`game`'s units a frame) it moves by every frame from the next on, like a moving platform.
void piece_set_drift(World *w, s32 slot, u8 game, Vec2 v);
// Change its flags (its lines follow).
void piece_set_flags(World *w, s32 slot, u8 flags);
// Change its size (`game`'s units; its bottom centre stays).
void piece_set_size(World *w, s32 slot, u8 game, Vec2 size);
// The piece in a slot, NULL when the slot is free (or out of range).
Piece *piece_at(World *w, s32 slot);
const Piece *piece_atc(const World *w, s32 slot);
// Its position and size in `game`'s units.
Vec2 piece_pos(const World *w, s32 slot, u8 game);
Vec2 piece_size(const World *w, s32 slot, u8 game);
// Stage units -> `game`'s units (its StageView's k; 1 on its own stage).
f32 piece_k(const World *w, u8 game);
// The piece whose line this is in the stage as the running game sees it, or -1.
s32 piece_of_line(const World *w, s32 line);

// A line as the match has it now, for code that walks a stage it got from world_stage (whose objects are the
// start state): a runtime piece's lines take their presence and surface from World.stage.obj (the same object
// index in every view), a stage's own lines are as `st` has them.
u32 world_line_flags(const World *w, const Stage *st, s32 line, s32 seg);
bool world_line_absent(const World *w, const Stage *st, s32 line);

// The frame (world_step): each piece's game steps it, after the stage's step; hitboxes against pieces after Detect.
void pieces_step(World *w);
void pieces_detect(World *w);
