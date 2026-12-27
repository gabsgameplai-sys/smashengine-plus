// melee_ground.h — Melee's stage logic as sim state: the collision joints that follow the stage's
// own joints (ref: melee src/melee/mp/mplib.c mpLib_80055E9C, gr/ground.c Ground_InitMapColl /
// Ground_UpdateMapColl) and the competitive stages' logic that moves them: Fountain of Dreams' side
// platforms (gr/grizumi.c), Randall on Yoshi's Story (gr/grstory.c) and Pokemon Stadium's
// transformations (gr/grpstadium.c), Kongo Jungle's swaying bridge, tilting tree platforms and floating
// logs (gr/grkongo.c) and Poke Floats' balloons (gr/grpura.c). Battlefield, Final Destination and
// Dream Land 64 have none.
//
// The importer (melee_stage.c) makes one core StageObject per collision joint (MapCollData.joints;
// object j = joint j), one per dynamic line (their kind follows their slope, mpJointUpdateDynamics)
// and one for lines a stage switches on and off one by one, then one per line whose vertices the stage
// places one by one (Poke Floats: MELEE_GD_OWN_*); every vertex is the dat's times the
// stage scale (grGroundParam.y), as mpLibLoad places it. A joint bound to a map GObj's joint
// (GrJoint: the stage's own table and map_head's per-GObj lists) is placed each frame by that
// joint's world matrix: StageObject.offset / lin, the joint's matrix divided by the stage scale.
// The running state (each stage's logic, the joints' transforms before this frame for the platform
// carry) is World.stage (StageState.game: MeleeGrState), so it rolls back.
//
// Descriptor: MatchAssets.game_words[SM_GAME_MELEE][MELEE_WORD_STAGE] is the address of a table of
// big-endian words in the match's Melee arena (MELEE_GD_*), built at match setup.
#pragma once
#include <stdio.h>

#include "melee_item.h"
#include "sm_assets.h"
#include "sm_stage.h"
#include "sm_world.h"

// MELEE_GR_STATIC and MELEE_GR_LAST (Final Destination: its one collision joint is bound to map GObj
// 3's root, which never moves) have no logic; the descriptor only serves the trace export.
typedef enum MeleeGrKind { MELEE_GR_STATIC, MELEE_GR_IZUMI, MELEE_GR_STORY, MELEE_GR_PSTADIUM, MELEE_GR_LAST,
                           MELEE_GR_KONGO, MELEE_GR_PURA, MELEE_GR_CORNERIA, MELEE_GR_GARDEN } MeleeGrKind;
static inline bool melee_gr_moves(s32 kind)
{
    return kind == MELEE_GR_IZUMI || kind == MELEE_GR_STORY || kind == MELEE_GR_PSTADIUM || kind == MELEE_GR_KONGO ||
           kind == MELEE_GR_PURA || kind == MELEE_GR_CORNERIA || kind == MELEE_GR_GARDEN;
}
// Poke Floats places some vertices one by one (grPura_80213030): each line using one gets its own object.
bool melee_gr_vertex_placed(s32 kind, s32 vtx);

#define MELEE_GR_JOINTS 32       // collision joints kept (Poke Floats has 26)
#define MELEE_GR_OBJS SM_MAX_STAGE_OBJECTS
#define MELEE_GR_EXTRA_DATS 4    // Pokemon Stadium's GrPs1..4.dat (fire, grass, water, rock)

// Descriptor words (u32, big-endian; addresses in the Melee arena)
enum {
    MELEE_GD_KIND,               // MeleeGrKind
    MELEE_GD_SCALE,              // grGroundParam.y (f32 bits): Ground_801C0498
    MELEE_GD_COLL,               // coll_data (MapCollData)
    MELEE_GD_MAPHEAD,            // map_head of Gr<Xx>.dat
    MELEE_GD_YAKU,               // yakumono_param (the stage's own parameters), 0 if none
    MELEE_GD_NJOINTS,            // MapCollData.joint_count
    MELEE_GD_DYN_START,          // first dynamic line (ranges[MapLineGroup_Dynamic])
    MELEE_GD_DYN_COUNT,
    MELEE_GD_DYN_OBJ,            // object of dynamic line DYN_START + i: DYN_OBJ + i
    MELEE_GD_LINE_OBJ,           // object of the lines switched one by one (-1 none)
    MELEE_GD_EXTRA,              // .. + MELEE_GR_EXTRA_DATS: map_head of each extra dat (0 none)
    MELEE_GD_CLIP = MELEE_GD_EXTRA + MELEE_GR_EXTRA_DATS,   // ClipId of the bound joints' baked animation, 0 none
    MELEE_GD_OWN_OBJ,            // object of the first line placed vertex by vertex (MELEE_GD_OWN_LINES)
    MELEE_GD_OWN_COUNT,
    MELEE_GD_OWN_LINES,          // address of their line ids (u16 each, big-endian), in object order
    MELEE_GD_YAKU_SCRIPT,        // ScriptId of the stage's Yaku item state 2 (ALDYakuAll[2]), 0 none
    MELEE_GD_ARTICLES,           // address of the stage's own item articles (MeleeArticle x MELEE_GR_ARTICLES, itemdata order), 0 none
    MELEE_GD_COUNT
};

// Where the importer found the stage's parts (melee_stage_load_src).
typedef struct MeleeStageSrc {
    s32 kind;                    // MeleeGrKind
    f32 scale;
    DataAddr coll, map_head, yaku;
    DataAddr quake;              // quake_model_set (melee_quake.h), 0 if the stage has none
    DataAddr extra[MELEE_GR_EXTRA_DATS];
    s32 njoints, dyn_start, dyn_count, dyn_obj, line_obj;
    s32 own_obj, own_count;      // lines with their own object (melee_gr_vertex_placed), from own_obj on
    DataAddr own_lines;          // their line ids (u16 each, big-endian) in the arena
    DataAddr yaku_all;           // ALDYakuAll: the stage's Yaku item state scripts (index 1 on), 0 none
    DataAddr itemdata;           // itemdata: the stage's own item articles ({ kind, Article } records, 0 ended), 0 none
} MeleeStageSrc;

// Match setup: the descriptor (and the bound joints' animation, baked to a clip) for a stage
// melee_stage_load_src loaded into `arena`. Returns the descriptor's address.
DataAddr melee_ground_import(MatchAssets *a, DataArena *arena, const MeleeStageSrc *src);

// --- the sim -----------------------------------------------------------------------------------

// Fountain of Dreams: one platform pillar (Ground.u.izumi3 of a map GObj 4; grIzumi_801CC358).
typedef struct MeleeIzPillar {
    s16 state, timer;            // xC4, xC6
    f32 height, target;          // xD0, xD4: the platform's translation Y
    f32 home;                    // xDC (yakumono x0C)
    f32 root_y;                  // the pillar's root translation Y (where the platform sinks to)
    f32 ty;                      // the platform joint's translation Y (xCC: GObj 3's joint 1 or 2)
} MeleeIzPillar;

// Pokemon Stadium's controller (gobj 2's Ground.u.stadium; grStadium_801D4548) and the forms it
// swaps. A form is its map GObj id: 5 neutral, 3 fire, 4 grass, 6 rock, 9 water.
typedef struct MeleePsState {
    s16 state, kind, prev, prev2;   // xDC, xDE, xE0, xE2
    s32 timer;                   // xD8
    s16 cur, next;               // xE4 / xE8 as map ids (next 0: none)
    f32 cur_sy, cur_ty;          // xE4's root scale Y and translation Y
    f32 next_sy, next_ty;        // xE8's
    f32 windmill;                // the water form's jobj 7 rotation Z (-0.5 degree a frame)
    s16 load;                    // frames waited for the form's file (state 1)
    u8 go;                       // the match started (xC4_b0 cleared by fn_801D13C8 at GO)
    u8 water_b0, water_b1;       // the water form's Ground xC4_b0 / b1 (its windmill's joint on / off)
    u8 _pad[3];
} MeleePsState;

// Kongo Jungle (gr/grkongo.c). The bridge's 15 planks (grKg_803E188C: angle unkC, its speed unk10, the
// height its line takes unk14), the two trees' platform tilt (Ground.u.kongo xC4/xC8 left, xD4/xD8
// right), the float spawner (xE4 timer, xE6 last kind; grKongo_801D7BBC) and the floats it made: logs
// with collision (map GObjs 1 and 2, collision joints 0 and 1; grKongo_801D6198) and the ones that only
// drift by (7, 8, 9; grKongo_801D64BC).
#define MELEE_KG_PLANKS 15
#define MELEE_KG_FLOATS 6
typedef struct MeleeKgFloat {
    s8 map;                      // map GObj (0: free slot)
    s8 state;                    // logs: 0 coming down the falls, 1 floating (collision on), 2 sinking
    s8 owner;                    // this log placed its collision joint last (Ground_InitMapColl)
    u8 _pad;
    s16 stood, stood_prev;       // xC6 / xC8: frames stood on in a row (fn_801D7E60)
    s16 age;                     // xCA: frames floating
    s16 _pad2;
    u32 t0;                      // the stage frame its animation started at
    f32 x;                       // xCC: the GObj's translation X
} MeleeKgFloat;
typedef struct MeleeKgState {
    f32 plank[MELEE_KG_PLANKS][3];   // unkC angle, unk10 speed, unk14 line height
    f32 tilt[2][2];              // xC4 angle, xC8 speed; xD4, xD8
    f32 rz[2];                   // the trees' joint 0xB / 0x21 rotation Z (HSD_JObjGetRotationZ's last value)
    f32 rx[2];                   // their rotation X
    s16 timer, last;             // xE4, xE6
    u8 live;                     // the bridge's landing callback is on (fn_801D542C at GO)
    u8 _pad[3];
    MeleeKgFloat f[MELEE_KG_FLOATS];
} MeleeKgState;

// Corneria (gr/grcorneria.c): the Great Fox (map GObj 3, collision joints 3 and 4 bound to its root, the others to the Arwings'
// GObjs 13..18, which this stage's file has no model for) drifts after GO: grCorneria_801E1970 walks the root's translation
// (base 0, 250 plus the offset) by a velocity its acceleration changes, the acceleration and its duration redrawn from HSD_Randf.
typedef struct MeleeCnState {
    f32 off[2];                  // offset_x, offset_y (Ground.u.corneria)
    f32 vel[2];                  // xE4.z, xF0
    f32 acc[2];                  // xF4, xF8
    s32 timer;                   // x104: frames until the accelerations are redrawn
    u8 live;                     // GO has run (grCorneria_801DD65C cleared xC4_b0)
    u8 nbg;                      // scrolling backgrounds alive (bg[0..nbg))
    u8 _pad[2];
    // The laser cannons on the ship's tail (grCorneria_801E1348): state 0 picks a volley, 1 charges (the barrels' damage hitboxes), 2 waits
    // (cooling), 3 fires, 4 is the shot-down frame, 5 down for good. Two Yaku items (kind 160) ride joints 2 and 3 of GObj 3.
    s32 cn_state;                // x108
    s32 cn_wait;                 // x10C: the state's timer
    s32 cn_gap;                  // x110: frames to the next laser (state 3) or the next volley (state 0)
    f32 cn_hp;                   // x114: the damage the cannons took (shot down at yakumono_param x38)
    s8 cn_shots;                 // x118: lasers left in the volley
    s8 cn_type;                  // x119: the volley's laser kind (0 heavy, 1 light)
    s8 cn_side;                  // x11A: which cannon fires next
    s8 _pad_cn;
    u32 cn_item[2];              // the left (joint 2) and right (joint 3) cannons' Yaku items: entity handle + 1 (0 none)
    // The Arwings (grCorneria_801DCE1C): one flyby at a time. aw_type / aw_group stay after it (the next draw avoids the same type).
    s32 aw_next;                 // grCn_804D69A8: frames to the next flyby
    s32 aw_wait, aw_tick;        // GObj 2's xF8 (frames to the next maneuver), xF0 (frames since it came)
    u32 aw_t0, aw_t0m;           // the stage frames the path's animation / the maneuver's started
    s8 aw_type, aw_group;
    u8 aw_alive, aw_ctl_new;     // the flyby is out; the path's animation has not started (xD4)
    s8 aw_snd, aw_st;            // the whoosh sounds' state (xD8), the maneuver (xF4: 0 none, 1..5)
    s8 aw_man, aw_side;          // the maneuver's animation set, the far Arwings' next gun (x100)
    u8 aw_plat, aw_have_path;    // a platform is out; the path has a joint 4 to read
    s8 _pad_aw[2];
    f32 aw_roll;                 // joint 1's Z rotation of the Arwing's model
    Vec3 aw_path, aw_pos;        // the path's joint 4 (world), the Arwing's field position (the platform's translation)
    // The scrolling background pieces (map GObjs 8 the city, 9 the forest, 4 the ocean: grCorneria_801DFC98 / 801DFF20 / 801E01A8):
    // each moves +x per frame; once past its width / 2 - 1400 it makes the next (8 -> 9 -> 4 -> 8) behind it, past width / 2 + 1400 it goes.
    struct { s16 id; u8 spawned, _pad; f32 x; } bg[4];
} MeleeCnState;
#define MELEE_CN_BASE_Y 250.0F   // Ground.u.corneria.base_y (grCorneria_801DD674); base_x is 0

// Jungle Japes (gr/grgarden.c): Cranky Kong's window (GObj 1: its animation set cycles with random waits, grGarden_80203098) and the
// Klaptrap (GObj 3: a swim across in front of the stage every x10 + Randi(x14) frames, its Yaku item's damage hitbox on joint 8 while
// it swims, grGarden_80203250); the river's current is MeleeGdState-free (grGarden_8020349C reads only the fighter and the stage's
// parameters). Both timers start at the stage's first frame, the current at GO.
typedef struct MeleeGdState {
    u8 live;                     // GO has run (grGarden_80202D9C's callback registered the current)
    u8 _pad[3];
    s16 cr_set, cr_wait;         // Cranky: xC4 (animation set 0..3), xC8
    u32 cr_t0;                   // the stage frame his set started at
    s16 kl_state, kl_timer;      // Klaptrap: xC8 (0 waiting, 1 swimming), xCC
    u32 kl_t0;                   // the stage frame its animation started at
    f32 kl_x;                    // joint 0's translation X (the lane)
    u32 kl_item;                 // its Yaku item's entity handle + 1 (0 none)
} MeleeGdState;
#define MELEE_GD_ANIM_KLAP_LEN 300   // the Klaptrap's animation set 0 (frames)

typedef struct MeleeGrXf { Vec2 off; f32 lin[4]; } MeleeGrXf;

typedef struct MeleeGrState {
    u8 init;                     // the stage's first frame has run
    u8 hold;                     // wait for GO (a harness with a countdown sets it; normal play starts at once)
    u8 _pad[2];
    u32 frame;                   // frames since the stage was set up (its map GObjs' animation clock)
    u32 relink;                  // joints linked by the last mpLib_800581DC / mpLib_80058560, a bit each
    u32 joints_on;               // CollJoint_Enabled, a bit per joint
    u32 hidden;                  // CollJoint_Hidden: its joint hidden (mpLib_80055E9C), a bit per joint (Poke Floats)
    MeleeGrXf prev[MELEE_GR_OBJS];     // each object's transform before this frame (mpGetSpeed's x10/x14)
    u32 was_off[MELEE_GR_OBJS / 32];   // each object was off before this frame (SM_OBJ_OFF), a bit each
    union {
        MeleeIzPillar iz[2];
        MeleePsState ps;
        MeleeKgState kg;
        MeleeCnState cn;
        MeleeGdState gd;
    } u;
} MeleeGrState;
_Static_assert(sizeof(MeleeGrState) <= SM_STAGE_GAME_BYTES, "MeleeGrState too big for StageState.game");

static inline const MeleeGrState *melee_ground_c(const World *w) { return (const MeleeGrState *)w->stage.game; }

// GameModule.stage_step: the stage's frame (its GObjs' procs at priority 4, ahead of the fighters'
// physics: gobjproc.c orders a priority's procs by GObj p_link, the stage's 5 before the fighters' 8).
void melee_ground_step(World *w);
// Hold the stage's GO-started logic (Pokemon Stadium's transformation timer) until released: a
// harness replaying a match with the game's countdown holds it until the fighters' input is
// enabled (ftLib_EnableAllInput, fn_8016B7F8, which also runs the stage's start callbacks).
void melee_ground_hold(World *w, bool hold);
// mpCollEnd's joint callback (mpColl_80043268): a body's collision this frame ended on `line` (or at its
// edge): kind 1 from an airborne move (a landing), 2 from a grounded one. Kongo Jungle's bridge sways
// where a fighter lands (fn_801D7700); its logs count the frames they're stood on (fn_801D7E60).
void melee_ground_contact(World *w, s32 line, s32 kind, Vec2 pos);
// EnvRules.line_link: mpLineGetNext / mpLineGetPrev (the second link set while its line is on and
// within 2 units, else the first).
s32 melee_line_link(const World *w, const Stage *st, s32 line, bool high);
// mpLineGetPrev (at_v1 false: the line at the MapLine's v0) / mpLineGetNext (true: at v1).
s32 melee_line_link_v(const World *w, const Stage *st, s32 line, bool at_v1);
// mpGetSpeed: how far the line's movement this frame carries point p (false: the line is off).
bool melee_ground_speed(const World *w, s32 line, Vec2 p, Vec2 *speed);
// EnvRules.remap: a point carried by the line's movement this frame (mpCheck*Remap: mpRemap2d from
// the line's vertices before the stage's frame to now); the point itself for a joint that doesn't
// move (the game remaps only joints it has placed, CollJoint B8..B10).
Vec2 melee_line_remap(const World *w, const Stage *st, s32 line, Vec2 p);
// The collision joint a line belongs to (-1 none).
s32 melee_line_joint(const World *w, s32 line);
// Poke Floats' camera subjects (grPura_80212CD4 / 80212EF4): the balloons' joints 1..25 of map GObj 4,
// active while shown, extents +-30. Returns how many (0 on other stages).
#define MELEE_GR_CAM_SUBJECTS 25
s32 melee_ground_cam_subjects(const World *w, Vec2 *pos, bool *active, s32 max);

// ref: grcorneria.c:fn_801E12D4 — a hit on a cannon's hurtbox: the damage adds up; at yakumono_param x38 the cannons are shot down.
// Called from the cannon item's damage-received logic (melee_gr_cn_items.c).
void melee_ground_cannon_damage(World *w, f32 damage);
// lb_8000B1CC(the Great Fox's root joint, offset): a point of the ship's frame in the world (the lasers' firing offsets).
Vec3 melee_ground_corneria_root_point(const World *w, Vec3 off);
// ref: itgreatfoxlaser.c:it_802EAF34 — a laser fired from the ship at `offset` (melee_gr_cn_items.c); NULL when it can't be made.
Entity *melee_gr_cn_laser_spawn(World *w, Vec3 offset, s32 type);
// ref: itarwinglaser.c:it_802E72E0 — a near Arwing's shot from its gun joint (the main laser and, for type 0, the side lasers).
Entity *melee_gr_cn_arwing_shot(World *w, s32 gun, s32 type, f32 scale_mult);
// Ground_801C0498: the stage's scale (grGroundParam).
f32 melee_ground_scale(const World *w);
// The Arwing's gun joint in the world (its model's joint `joint`); false with no Arwing out.
bool melee_ground_corneria_gun(const World *w, s32 joint, Vec3 *out);
// The article of a stage's own item kind (itemdata), NULL when the stage has none. Stage items carry article index MELEE_ART_STAGE + n.
#define MELEE_GR_ARTICLES 2
#define MELEE_ART_STAGE 1000
const MeleeArticle *melee_ground_article(const World *w, s32 n);
s32 melee_ground_article_index(const World *w, s32 kind);

// Trace export: x.melee.stage (probes/TRACE.md §2.6), nothing for a static stage.
void melee_ground_trace(const World *w, FILE *o);

// Render side (read only; nothing here is sim state). Whether a map GObj exists this frame: -1 not
// (Pokemon Stadium's forms other than the current one and the one growing in), 1 it does and the
// stage moves it, 0 static (drawn at rest).
s32 melee_ground_gobj_state(const World *w, s32 map_id);
// Corneria's scrolling background piece `map_id` (8, 9 or 4): its translation X; false when it isn't there.
bool melee_ground_corneria_bg(const World *w, s32 map_id, f32 *x);
// Jungle Japes, render side: Cranky's animation set and the stage frame it started at; the Klaptrap's (set 0 from t0, joint 0's X) while
// it swims (false while it waits: the model isn't shown).
void melee_ground_garden_cranky(const World *w, s32 *set, u32 *t0);
bool melee_ground_garden_klaptrap(const World *w, u32 *t0, f32 *x);
// The river's current at a fighter (ftColl_GetWindOffsetVec): the push this frame (added to its position) and whether it crossed
// the water's surface downward (a splash); false when the stage has none or it isn't running.
bool melee_ground_wind(const World *w, Vec3 pos, Vec3 pos_prev, Vec3 *push, bool *splash);
// The world matrix (HSD rows x, y, z; column 3 translation) of a map GObj's joint `jobj`
// (depth-first index from its root, Ground_801C3FA4) as the stage has it this frame: the joints a
// collision joint follows and everything below them. False for a joint the stage doesn't move.
bool melee_ground_gobj_mtx(const World *w, s32 map_id, s32 jobj, f32 out[3][4]);
// Local transforms the stage's logic sets on a map GObj's joints this frame (Kongo Jungle's bridge
// planks and trees: HSD_JObjSetRotationX / Z), replacing the joint's own: up to `max` of them.
typedef struct MeleeGrLocal { s16 jobj; u8 mask; u8 _pad; f32 rx, rz; } MeleeGrLocal;   // mask: 1 rx, 2 rz
enum { MELEE_GR_LOCAL_RX = 1, MELEE_GR_LOCAL_RZ = 2 };
s32 melee_ground_gobj_locals(const World *w, s32 map_id, MeleeGrLocal *out, s32 max);
// Kongo Jungle's floats as the render side draws them: map GObj, animation set (0 coming, 1 sinking,
// -1 at rest at the end of set 0), the stage frame it started at, translation X. Returns how many.
typedef struct MeleeGrFloat { s16 map, set; u32 t0; f32 x; } MeleeGrFloat;
s32 melee_ground_floats(const World *w, MeleeGrFloat *out, s32 max);
// A float's joint 2 (the one its path animation moves: HSD_A_J_PATH) this frame, world matrix; false if
// there's no such float.
bool melee_ground_float_mtx(const World *w, s32 map, u32 t0, f32 out[3][4]);
