// ult_stage.h — Ultimate stage collision (.lvd) as a core Stage (ARCHITECTURE §2.7, §3).
//
// LVD (claim ult.fmt.lvd; tier 3: ultimate-research/lvd-rs lvd_lib/src): big-endian, the same
// container as Smash 4 but every object is versioned: a u8 version before each value, so each
// reader switches on it. u32 1, then Lvd (version 13 on the legal stages): signature (v1
// "LVD1"), then versioned arrays {u8 1, u32 count, count x (u8 version, object)} of collisions,
// start positions, restart positions, camera regions, death regions (blast zones), and further
// sections this importer doesn't read (enemy generators, Final Smash data, damage shapes, item
// popups, general shapes, area lights, ...).
//   Base (v1-4): MetaInfo {VersionInfo {u32, u32}, name[56]}, dynamic name[64] (the model bone a
//     moving object follows), v2+ dynamic offset (Vector3), v3+ u8 is_dynamic, instance id,
//     instance offset, v4+ s32 joint index, joint name[64]. Fixed strings are {u8 1, bytes[N]}.
//   Collision (v1-4): base (v1: MetaInfo), u32 flags (bit 0 throughable, bit 16 dynamic),
//     vertices (Vector2 {u8 1, f32 x, f32 y}), normals (one per segment), cliffs (v1 {pos, f32
//     lr}, v2 + base, v3 + u32 line index), v3+ attributes (one per segment: u32 material,
//     u64 flags), v4+ line groups.
//   Attribute flags (lvd-rs names; bit numbers): 8 right, 9 left, 10 upper, 11 under,
//     12 not_attach, 13 throughable, 14 hang_l, 15 hang_r, 17 cloud, 20 ignore, 21 breakable,
//     22 immediate_relanding_ban (the rest are kept raw in StageVertex.game_flags).
//   Point (v1 MetaInfo / v2 Base, Vector2). Region (v1/v2 + Rect {u8 1, f32 left, right, top,
//     bottom}).
// Line kinds: from the attribute's upper/under/left/right bit (claim ult.stage.kind-flags), cross-
// checked against the stored normal (the Smash 4 importer's rule); disagreements are counted.
// Ledges: hang_l -> SM_SURF_LEDGE_L, hang_r -> SM_SURF_LEDGE_R, checked against the cliffs.
// Drop-through: the collision's throughable flag or the segment's.
// Moving parts: a collision with a dynamic name is bound to that model bone (StageObject
// binding = its index); the bones' animation is not imported yet.
#pragma once
#include "ult_fs.h"
#include "sm_stage.h"

// A collision bound to a model bone (flags bit 16): its StageObject index, the bone it follows (the base's dynamic
// name, else its joint name), its own name, and the base's dynamic offset.
#define ULT_STAGE_MAX_DYN 32
typedef struct UltStageDyn { s32 object; char bone[65], name[57]; Vec3 off; } UltStageDyn;

typedef struct UltStageInfo {
    s32 ndyn;
    UltStageDyn dyn[ULT_STAGE_MAX_DYN];
    u32 dyn_animated, dyn_static, dyn_unresolved;   // ult_stage_dyn_build: bound to a moving bone / to one that stays / not found
    char path[256];
    u32 version;
    u32 ncollisions, nsegments, ncliffs, npass, nspawns, nrespawns, nledges;
    u32 dynamic_collisions;     // collisions bound to a model bone (moving parts)
    u32 kind_mismatch;          // segments whose attribute kind disagrees with their normal
    u32 kind_from_normal;       // segments with no single kind bit (kind taken from the normal)
    u32 zero_normals;           // segments whose stored normal is zero or missing (the geometric normal, outward, is used)
    u32 bit_vs_normal[4][4];    // attribute bits 8..11 x the kind the normal gives (LineKind)
    u32 cliff_mismatch;         // cliffs whose segment doesn't carry the matching hang bit
    u32 unknown_versions;       // objects with a version this reader doesn't know (parse stops)
    bool have_blast, have_camera;
} UltStageInfo;

bool ult_stage_parse(const u8 *d, u32 size, Stage *st, UltStageInfo *info);
void ult_stage_free(Stage *st);

// The legal stages (DESIGN §1.1's tournament set for Ultimate): display name, stage folder,
// the LVD of its normal form. Folder names are the game's; which folder is which stage is a
// claim (ult.stage.folders).
// `ui`: its ui_stage_db name when it isn't the folder's (Battlefield's "battle_field"), NULL = the folder.
typedef struct UltStageDef { const char *id, *name, *folder, *lvd, *ui; } UltStageDef;
extern const UltStageDef kUltLegalStages[];
extern const int kUltNumLegalStages;
// A stage id may carry a form: "<id>:battle" (Battlefield form) or "<id>:end" (Omega form), claims ult.stage.form-*
// (research/ultimate/stage_forms.md). ult_stage_def takes either spelling and returns the stage's def; ult_stage_form
// says which form an id names (ULT_FORM_NORMAL for a plain id) and, when `base` is not NULL, copies the id without its suffix.
typedef enum UltForm { ULT_FORM_NORMAL = 0, ULT_FORM_BATTLE, ULT_FORM_END } UltForm;
UltForm ult_stage_form(const char *name, char *base, size_t n);
// The id without its form suffix, in a small ring of static buffers (presentation code comparing a stage's name; not for the sim).
const char *ult_stage_base(const char *name);
const UltStageDef *ult_stage_def(const char *id_or_folder);
// The archive path of a form's collision file: Battlefield form -> the stage's own battle/param LVD (its normal one for the
// stages that have no battle folder: Battlefield, Small Battlefield), Final Destination's -> the shared battle_common.lvd.
// false for ULT_FORM_NORMAL / ULT_FORM_END (the Omega form is built from shared files: ult_match.c).
bool ult_stage_form_lvd(const UltStageDef *def, UltForm form, char *out, size_t n);
// Load a stage's LVD through fs: `lvd` names the file (NULL: the stage's normal form).
// Moving collision (ult_stage_dyn.c): the dynamic collisions' bones' animation as per-frame object transforms in `arena`
// (game_words[SM_GAME_ULTIMATE][ULT_WORD_STAGE_DYN] = *word); also sets st's objects to the match's first frame.
#define ULT_WORD_STAGE_DYN 0
// Dream Land (N64)'s wind (ult_stage_dyn.c ult_stage_wind): 1 when the match is on it, 0 otherwise
#define ULT_WORD_STAGE_WIND 1
// Lylat Cruise's tilt (ult_stage_dyn.c ult_stage_tilt; claim ult.stage.lylat-tilt): 1 when the match is on it
struct World;
#define ULT_WORD_STAGE_TILT 2
// Steve's block grid limits (groundconfig.prc, the stage's form's entry: cell_minilen_side / _top / _bottom, the insets from the camera range a block's cell must keep;
// claim ult.pickel.block-limit): bytes 0 .. 2 the three insets x 2 (0.5 steps), byte 3 1 when read. 0: none read (no limit)
#define ULT_WORD_GRID 3
// The Great Fox's roll at match tick `tick` in degrees (counter-clockwise about the stage's origin, + = the right wing up): a pure function of
// the tick and the match seed. ult_line_speed is Ultimate's EnvRules.line_speed (a rotating floor carries what stands on it).
f32 ult_stage_tilt_deg(const struct World *w, u32 tick);
bool ult_line_speed(const struct World *w, s32 line, Vec2 p, Vec2 *out);
// Whispy's blow at match tick `tick` (claim ult.stage.dl-wind): false when the stage has no wind or none blows; else its side (+1 the right
// area pushing +x, -1 the left pushing -x), the tick its breath started and whether the push is on (the 45-frame delay over). A pure function
// of the tick and the match seed. `at` (may be NULL) also gives the push for a point: the speed the area aims at there (0 outside it).
struct World;
bool ult_stage_wind(const struct World *w, u32 tick, s32 *side, u32 *breath, bool *push);
f32 ult_stage_wind_at(const struct World *w, u32 tick, f32 x, f32 y);
#include "sm_data.h"
bool ult_stage_dyn_build(UltFs *fs, const UltStageDef *def, UltStageInfo *info, Stage *st, DataArena *arena, u32 *word);
// The moving collision's clock for the renderer: the stage clock's frame at match tick 0 (the sim's frame is (tick + phase) % (frames - 1)), and
// the model sets the stage's dynamic collisions follow (their names, lower case, at most max). The sets drawn on that clock match the collision.
s32 ult_stage_dyn_phase(const char *folder);
u32 ult_stage_dyn_sets(UltFs *fs, const UltStageDef *def, char (*sets)[64], u32 max, s32 *phase);

bool ult_stage_load(UltFs *fs, const UltStageDef *def, const char *lvd, Stage *st, UltStageInfo *info);
