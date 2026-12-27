// suit.h — the "dumb suits" (FRONTEND §3.18 "Suits", data/suits/README.md): a costume gag in the spirit of the sunglasses. Per
// fighter, the shirt (torso and arms down to the wrists) and pants (hips and legs down to the ankles) regions of its model, from
// the joints its vertices follow; a shell over them (the region's surface pushed out along smoothed normals, skinned with the
// same palette slots, tapered and closed at the cuffs, collar, waist and ankles), matte black; the player's details (MS Paint
// PNGs, magenta #FF00FF see-through) projected onto it in anchored frames; the cloth that would poke through hidden; and a
// generated skirt (chains around the hips under gravity, against the legs) for the fighters that wear one.
// The files: data/suits/<game>.toml (the regions, written by --suit-auto, edited by hand), data/suits/sets.toml (the details
// per set), data/suits/details/*.png (the player's art). Presentation only: nothing here reaches the sim, the session or netplay.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "rmodel.h"
#include "sm_hit.h"

#ifdef __cplusplus
extern "C" {
#endif

// --- the decal slots ---------------------------------------------------------------------------------------------------
enum { SUIT_D_SHIRT_FRONT, SUIT_D_SHIRT_BACK, SUIT_D_PANTS_FRONT, SUIT_D_CUFF, SUIT_D_BELT, SUIT_D_SKIRT_HEM, SUIT_DECALS };
extern const char *const kSuitDecalName[SUIT_DECALS];   // "shirt_front", ... (the keys of sets.toml and of a fighter's tweaks)
// Each slot's picture size (the templates'; a detail of another size is scaled to it).
void suit_decal_size(s32 slot, s32 *w, s32 *h);

// --- regions and joint classes -----------------------------------------------------------------------------------------
enum { SUIT_R_NONE, SUIT_R_SHIRT, SUIT_R_PANTS, SUIT_REGIONS };
enum { SUIT_C_OTHER, SUIT_C_HEAD, SUIT_C_NECK, SUIT_C_TORSO, SUIT_C_ARM, SUIT_C_HAND, SUIT_C_HIP, SUIT_C_LEG, SUIT_C_FOOT, SUIT_C_CLOTH,
       SUIT_CLASSES };
extern const char *const kSuitClassName[SUIT_CLASSES];
// A class's region: torso and arms the shirt, hips and legs the pants, the rest none.
s32 suit_class_region(s32 cls);

// The joints' classes from their names (the games' bone names: "HeadN", "ArmL", "LShoulderJ", "S_Skirt1"...). A name the patterns
// don't know takes its parent's class; Melee's extra joints ("joint<N>" beside named ones) are SUIT_C_OTHER. Returns how many joints
// a pattern named (0: a nameless skeleton, SSB64's: use suit_classes_topology).
s32 suit_classes_from_names(const char (*name)[32], const s16 *parent, s32 nj, u8 *cls);
// The classes of a nameless skeleton (SSB64's, Melee's) from its shape at a standing pose: joint world positions jpos[nj][3], each
// joint's own vertex count, lowest vertex height and vertex sum (vsum: their centroid), the head joint (the eyeline anchor's, -1
// unknown), the floor, the height and the way the fighter faces. The spine is the path from the root to the head; of the branches
// off it, on each side the heaviest that reaches the floor is a leg (its joints near the floor the foot) and the heaviest leaving
// it high and to the side an arm (its last joint with vertices the hand); other branches hanging toward the floor are cloth (a
// dress's chains), the rest other (capes, tails). The spine's joints from the legs' branching up to the arms' are the torso (the
// branching itself the hips), above the arms the neck. Returns false without two legs and two arms (a creature: the caller makes
// it a band).
bool suit_classes_topology(const s16 *parent, s32 nj, const f32 (*jpos)[3], const u32 *vcount, const f32 *vmin_y, const f32 (*vsum)[3], s32 head,
                           f32 floor_y, f32 height, const f32 fwd[3], u8 *cls);

// --- the regions file (data/suits/<game>.toml) -------------------------------------------------------------------------
#define SUIT_LIST 64
#define SUIT_NAME 48
typedef struct SuitEntry {
    bool set;
    char how[8];                  // "auto" | "manual"
    char body[12];                // "humanoid" | "band" | "none"
    s32 nshirt, npants, nnone, nhide, nbare;
    char shirt[SUIT_LIST][32];    // joints whose subtrees are the shirt (down to the next joint listed in any region)
    char pants[SUIT_LIST][32];
    char none[SUIT_LIST][32];
    char hide[SUIT_LIST][SUIT_NAME];   // meshes hidden while the suit is on (mesh names, or "#<draw>" for a nameless draw)
    char bare[SUIT_LIST][SUIT_NAME];   // draws never shelled but still drawn (as hide's names: a shield held on the torso's joint)
    f32 cut_above, cut_below;     // nothing above / below this fraction of the height at the reference pose (0: no cut)
    bool skirt;                   // the generated skirt (the pants region off under it)
    bool keep_cloth;              // the cloth joints' vertices kept (default: a palette slot mostly on cloth joints collapses while suited)
    f32 offset;                   // the shell's push, a fraction of the fighter's height (0: the default)
    s32 smooth;                   // the shell's smoothing passes (-1: the default)
    f32 facing;                   // degrees the fighter's facing is turned about the vertical (0: the studio's guess, the root's axis nearest
                                  //   the front; 180: the guess was its back, Olimar's): where the front's details go
    f32 decal[SUIT_DECALS][3];    // each slot's tweak over its automatic frame: x, y (in the frame's size), scale (0: no tweak)
    // the WEEB TRASH tee (a theme's [[props]] kind = "shirt"), its own knobs, apart from the suit's (data/suits/README.md "The tee")
    f32 tee_front[3];             // tee_front = [x, y, scale(, turn)]: the print's tweak over its automatic frame, as shirt_front's (scale 0: none)
    s32 tee_rot;                  // ... its 4th number: the print turned 0, 90, 180 or 270 degrees (with tee_rot_set; else the shape's rule)
    bool tee_rot_set;
    f32 tee_hem;                  // tee_hem: the hem below the waist, a fraction of the waist's height over the floor (0: the default;
                                  //   < 0: at the waist, no hem over the hips)
    f32 tee_oversize;             // tee_oversize: x the theme's oversize (0: the theme's)
    f32 tee_band[2];              // tee_band = [below, above]: the tee's own cuts (fractions of the height, as cut_below / cut_above; 0: the
                                  //   suit's): a round body's tee can reach higher than its suit's band
    f32 decal_place[3];           // decal_place = [x, y, scale]: the decal tee's face moved x, y (in the shirt region's heights, y up) and
                                  //   scaled over the placement rule (data/suits/README.md "The decal tee"; scale 0: none)
    bool no_inherit;              // a costume block's `inherit = false`
} SuitEntry;

#define SUIT_OFFSET_DEFAULT 0.012F
#define SUIT_SMOOTH_DEFAULT 4
#define SUIT_TEE_HEM_DEFAULT 0.30F   // a humanoid's tee down to its upper thighs: 0.3 of the waist's height below the waist

void suit_entry_clear(SuitEntry *e);
// The facing (x, z of fwd; y untouched) turned by the entry's `facing`.
void suit_facing_turn(const SuitEntry *e, f32 fwd[3]);
// The torso's own front at a pose (world, flattened, unit) into out: the bind pose's front (+z: every model faces it there, the
// decal boxes' renders too) turned about the vertical as the torso's vertices (vclass SUIT_C_TORSO) turn from the bind pose
// (rest_pal) to the pose (pal). The face can look elsewhere than the chest (Brawl's waits turn the head toward the camera off a body
// facing the way it stands), so a suit's details (the tie, the buttons, the belt's buckle) go by this, not by the eyeline anchor.
// False: too few torso vertices, or a torso that changes its shape more than it turns.
bool suit_body_facing(const RmModel *rm, const Mat43 *pal, const Mat43 *rest_pal, u32 npal, const u8 *vclass, f32 out[3]);
// The games whose suits' details go by the torso's front (suit_body_facing) instead of the eyeline anchor's facing: Brawl.
bool suit_body_facing_game(const char *game);
// Whether the entry is hand-made (how = "manual", or tweaks): the batch never overwrites it.
bool suit_entry_tweaked(const SuitEntry *e);

typedef struct SuitFile SuitFile;
SuitFile *suitfile_load(const char *path);   // a missing file: empty
SuitFile *suitfile_parse(const char *text);  // the same from the file's text
bool suitfile_save(const SuitFile *f, const char *path);
void suitfile_free(SuitFile *f);
SuitEntry *suitfile_get(SuitFile *f, const char *fighter, const char *costume);   // NULL: none
SuitEntry *suitfile_put(SuitFile *f, const char *fighter, const char *costume);   // created if missing
// A costume's entry as used: its own block, else the fighter's; a costume block's empty lists and default numbers take the
// fighter's unless it says inherit = false. False: no entry.
bool suitfile_resolve(SuitFile *f, const char *fighter, const char *costume, SuitEntry *out, bool *own);
// The comment written on a fighter's block (the batch's notes: why no suit, no skirt); replaces the entry's own.
void suitfile_note(SuitFile *f, const char *fighter, const char *costume, const char *note);
// One key = value of a block read into an entry (as the file's reader takes it); false: not a key of the entry.
bool suit_entry_take_key(SuitEntry *e, const char *key, const char *val);
// The entry's keys in the order the files write them, and one key's line as suitfile_save writes it (no newline; "" when the block says
// nothing of it: a costume block leaves out its empty lists and a false skirt). The prop studio's writer (suitedit.h) rewrites only the
// lines whose text changes. suit_entry_key_inherits: a costume block without the key takes the fighter's (suitfile_resolve).
#define SUIT_ENTRY_KEYS 26
extern const char *const kSuitEntryKey[SUIT_ENTRY_KEYS];
void suit_entry_line(const SuitEntry *e, bool costume, const char *key, char *out, size_t n);
bool suit_entry_key_inherits(const char *key);

// Each joint's region from an entry's lists: the nearest listed joint at or above it (no listed ancestor: none).
void suit_joint_regions(const SuitEntry *e, const char (*name)[32], const s16 *parent, s32 nj, u8 *region);
// The lists from joint classes (each joint whose region differs from its parent's), body = "humanoid".
void suit_entry_from_classes(SuitEntry *e, const char (*name)[32], const s16 *parent, s32 nj, const u8 *cls);

// --- the sets (data/suits/sets.toml) ------------------------------------------------------------------------------------
#define SUIT_MAX_SETS 32
typedef struct SuitSet {
    char name[32];
    char file[SUIT_DECALS][64];   // a detail per slot (a file in details/), "" none
    u8 color[3];                  // the suit's colour (default near black)
} SuitSet;
#define SUIT_COLOR_DEFAULT "#1e1e22"   // a set's colour when it names none
// The global knobs (sets.toml's [tuning] table, data/suits/README.md "Tuning"; the prop studio's suit knobs write it): what a fighter's
// entry doesn't say, and the generated skirt's motion. Presentation only, as the rest.
typedef struct SuitTuning {
    f32 offset;                   // offset: the shell's push for an entry without its own (a fraction of the height; SUIT_OFFSET_DEFAULT)
    s32 smooth;                   // smooth: the shell's smoothing passes for an entry without its own (SUIT_SMOOTH_DEFAULT)
    f32 cover;                    // cover: the cover's lift off the body (the shell's triangles laid on it over trim), a fraction of the push
    f32 skirt_length;             // skirt_length: the generated skirt's length, a fraction of the waist's height over the floor
    f32 skirt_flare;              // skirt_flare: its rest cone's angle from straight down (degrees)
    f32 skirt_gravity;            // skirt_gravity: its pull down each step (a fraction of the fighter's height)
    f32 skirt_damping;            // skirt_damping: the share of its motion kept each step
    f32 skirt_stiffness;          // skirt_stiffness: its pull back toward the rest cone each step
} SuitTuning;
#define SUIT_TUNING_KEYS 8
extern const SuitTuning kSuitTuningDefault;
extern const char *const kSuitTuningKey[SUIT_TUNING_KEYS];
// The knob's value as a float (smooth as its count) and set from one; the line [tuning] writes for it ("" when it is the default).
f32 suit_tuning_get(const SuitTuning *t, int k);
void suit_tuning_put(SuitTuning *t, int k, f32 v);
void suit_tuning_line(const SuitTuning *t, int k, char *out, size_t n);

typedef struct SuitSets {
    s32 n;
    SuitSet set[SUIT_MAX_SETS];
    SuitTuning tuning;            // [tuning] (the defaults when the file has none)
} SuitSets;
// Read the sets; "plain" (no details) is always there.
void suit_sets_load(SuitSets *s, const char *path);
const SuitSet *suit_sets_find(const SuitSets *s, const char *name);   // NULL: none of that name

// A detail picture: RGBA8 at its slot's size, magenta (#FF00FF, within a small tolerance) see-through and its colour spread from
// the pixels around it (no pink fringe under filtering), the outer ring of texels see-through (clamped edges show nothing). NULL:
// not readable. Free with free().
u8 *suit_detail_load(const char *path, s32 slot, s32 *w, s32 *h);
// A photograph-like picture (the WEEB TRASH shirt): the whole picture on the slot's square, resampled smoothly, no colour key; *aspect its width / height
// (the shell's frame crops it to cover its plane).
u8 *suit_detail_load_photo(const char *path, s32 slot, s32 *w, s32 *h, f32 *aspect);
// A cut-out (weebart.h WeebArt.cut: the character's matte, tools/themes/weeb_cutout.py) as suit_detail_load_photo, its alpha kept
// (bilinear) and the clear texels coloured from their drawn neighbours; the edge ring clear as the photograph's. `image`: its picture.
u8 *suit_detail_load_cutout(const char *cut, const char *image, s32 slot, s32 *w, s32 *h, f32 *aspect);
// A cut-out decoded, RGBA8 at the picture's size (free with stbi_image_free); NULL: none readable. A mask (a grey PNG, by its format
// or its ".mask.png" name) is joined with its picture `image` (weebcut.h: the picture's colour, the matte as alpha, the colour under the
// clearer texels bled from the character's); the old form, an RGBA PNG, is read as it is.
u8 *suit_cut_load(const char *cut, const char *image, s32 *w, s32 *h);

// --- the shell ---------------------------------------------------------------------------------------------------------
typedef struct SuitDecalFrame {
    bool on;
    bool cyl;                     // a band around an axis (the belt, the cuffs) instead of a plane
    f32 o[3], x[3], y[3], z[3];   // plane: origin (the picture's top left), right, down, toward the viewer, each scaled by the extent
                                  // cylinder: centre on the axis at the band's top, the reference direction, the axis (down the band), radius
    f32 w, h;                     // the extent (plane) / the band's height (cylinder)
    f32 uv[4];                    // plane: the picture's part shown (u0, v0, du, dv; du 0: all): a photograph's cover-fit crop
    s32 rot;                      // plane: the picture turned (0, 90, 180, 270 degrees; 90: its top toward the frame's left)
} SuitDecalFrame;

typedef struct SuitShellIn {
    const RmModel *rm;
    const u32 *parts;             // the parts shelled (every part: a body the motions swap in)
    u32 nparts;
    const u8 *part_shown;         // [rm->np] 1: shown at the reference pose (the counts' shown share; NULL: all)
    const Mat43 *pal;             // the reference pose's palette
    u32 npal;
    const u8 *vregion;            // [rm->nv] SUIT_R_* per vertex
    const u8 *vclass;             // [rm->nv] SUIT_C_* per vertex
    const u8 *draw_hidden;        // [rm->nd] 1: not shelled (hidden, not the fighter's); NULL none
    f32 floor_y, height;          // the reference pose's floor and height (world)
    f32 fwd[3];                   // the way the fighter faces (world, flattened)
    bool fwd_body;                // fwd is the torso's own front (suit_body_facing): the details' frames take it as it is
    f32 offset;                   // the push (world units)
    s32 smooth;                   // Laplacian passes
    f32 cover;                    // the cover's lift off the body, a fraction of the push (0: SuitTuning's default)
    bool pants;                   // the pants region shelled (false under the skirt)
    f32 cut_above_y, cut_below_y; // the shell cut at these body heights (world; above <= below: no cut), a lip along the cut
    bool colorize;                // the regions in colours (the studio's view) instead of the suit's colour
    u8 color[3];
    // the details (NULL: none) and the tweaks (x, y, scale; scale 0: none)
    const u8 *decal_rgba[SUIT_DECALS];
    s32 decal_w[SUIT_DECALS], decal_h[SUIT_DECALS];
    f32 decal_tweak[SUIT_DECALS][3];
    f32 decal_aspect[SUIT_DECALS];   // a photograph's width / height (0: a template picture, shown whole): the frame shows its cover-fit part
    // the arms' wrists and elbows (world) for the cuffs: arm[i] = { wrist, elbow }
    s32 narms;
    f32 arm[2][2][3];
    // the tee (the WEEB TRASH shirt; pants off): a hem over the hips from the waist down to tee_hem (a fraction of the waist's height
    // over the floor below the waist; 0 none), one piece on the hips' slot like a tee's, not trouser legs; the front's picture from the
    // collar down to the hem; tee_rot: the picture's turn (-1: the shape's rule: on a band body a frame wider than tall turns a tall picture 90)
    bool tee;
    f32 tee_hem;
    s32 tee_rot;
    bool tee_round;               // a band body (round, the face on it: Kirby, Jigglypuff, Meta Knight): a wide frame turns a tall picture
    bool mask_upper;              // the decal tee's mask from the crotch up (suit_mask_build): no legs, the arms faded out past the elbows
    u8 finish;                    // the decal tee's finish (SUIT_FIN_*: how the picture is laid on the clothes)
    f32 cloth[3];                 // the clothes' mean colour under the mask (suit_cloth_colour; the finishes that grade toward it)
    bool mask_mirror;             // the decal tee's picture sampled mirrored past its edges (the old look, $SM_SHIRT_DECAL_MIRROR); else clamped to its clear ring
    // the decal boxes (data/suits/decal_boxes.toml): the mask cut to one side of the body as it stands in the bind pose (rest_pal, its
    // palette: the renders the boxes were drawn on face +z): 1 the front (bind z above mask_mid_z), -1 the back, 0 all of it (faded over
    // mask_side_ramp either side)
    const Mat43 *rest_pal;
    s32 mask_side;
    f32 mask_mid_z, mask_side_ramp;
    // the decal boxes' projection (suit_decal_joints): mask_keep[v] (0..255) is the share of vertex v's skin weights on the joints the
    // picture may go on (the torso's, not the head's or a limb's), used in place of the classes and mask_upper; NULL: the classes.
    // mask_all: every triangle of the body (Mr. Game & Watch, stencilled whole), nothing left out.
    const u8 *mask_keep;
    bool mask_all;
} SuitShellIn;

typedef struct SuitShellInfo {
    u32 tris_in, tris_shell, tris_lip, tris_cover;   // (the cover: the shell's triangles on the body's own surface, over trim)
    u32 tris_in_shown, tris_shell_shown;   // the same over the parts shown at the reference pose (part_shown)
    u32 points, points_shell;
    u32 tris_decal[SUIT_DECALS];
    f32 waist_y;                  // the shirt-pants boundary's height (world), or the torso's bottom
    f32 hip_c[3], hip_r;          // the hips at the waist: centre and radius (the skirt's ring)
    f32 hem_y;                    // the tee's hem (world; the waist when it has none)
    u32 tris_hem;                 // the tee's hem's triangles
    SuitDecalFrame frame[SUIT_DECALS];
} SuitShellInfo;

// Build the shell into out (rm_init'd here; one part per part of the input model, each with the shell's draw and its details'
// draws, so it is drawn with the same parts list and palette as the model). False when nothing is shelled.
bool suit_shell_build(const SuitShellIn *in, RmModel *out, SuitShellInfo *info);

// --- the decal tee (a theme's [[props]] shirt with mode = "decal"; data/suits/README.md "The decal tee") -----------------
// No shell: the body draws as it is, and the picture goes on the shirt region's chest as a flat, upright, camera-facing picture
// (a projected texture, suitdraw sets the projection each frame) clipped to the mask: the body's triangles inside the chest's box
// (`box`: the tee's front frame at the reference pose; not the head, hands or feet), drawn again over the body's own (a decal's
// depth offset, so the arms and anything in front
// still hide it). Lit through smooth normals of the reference pose: `shade` (0..1) is how much of the body's shading and
// sheen the picture takes (0: flat). False: no triangle in the mask. box NULL: the whole body instead (every triangle but the
// head's, the hands' and the feet's, faded where it meets them; readability over a print's look). The picture samples mirrored past
// its edges (the mask reaching past the picture shows its reflection, not nothing). Where it goes is suitdraw's: its face box at
// the chest, carried by the fighter's root joint, at a size fixed per fighter (data/suits/README.md "The decal tee").
typedef struct SuitMaskInfo {
    u32 ntris;
    bool whole;                   // the whole body (box NULL), else the chest's box
} SuitMaskInfo;
bool suit_mask_build(const SuitShellIn *in, const SuitDecalFrame *box, const u8 *rgba, s32 w, s32 h, f32 shade, RmModel *out, SuitMaskInfo *mi);

// --- the decal boxes' fit and projection (data/suits/README.md "Decal boxes") ----------------------------------------------
// Where the picture goes in a box (model units at the bind pose), from the picture's face box (x, y, w, h as fractions of the picture;
// w 0: none found, kSuitNoFaceBox in its place) and its aspect (width / height):
// - a TALL box (higher than wide): a square around the face box (centred on it, its side the face's larger side in the world) fitted to the
//   box's width (smaller when that would overflow its height), its top at the box's top;
// - a LONG box (wider than high, or square): the face box stretched to fill the box exactly (x and y scaled independently);
// - cover (SUIT_FIT_COVER, Mr. Game & Watch's whole body): the whole picture, its aspect kept, as high as the box, centred
// (the box's width is the bind pose's T: covering it would show a sliver of the picture; the arms' ends past it take the cloth).
// Out: the picture's world width and height, the picture point (uv) that goes at `dy` above the box's centre.
enum { SUIT_FIT_BOX, SUIT_FIT_COVER };
typedef struct SuitDecalFit {
    f32 pic_w, pic_h;             // the whole picture's size (world)
    f32 uv[2];                    // its point placed (the face box's centre; cover: the picture's)
    f32 dy;                       // that point's height over the box's centre (world)
    bool tall;                    // the tall rule was used
} SuitDecalFit;
extern const f32 kSuitNoFaceBox[4];
void suit_decal_fit(const f32 face[4], f32 aspect, f32 box_w, f32 box_h, s32 mode, SuitDecalFit *out);

// The joints the picture may be projected on (data/suits/README.md "Decal boxes", "The projection"): each joint of a skeleton classed
// SUIT_DJ_* from its name where it has one, else from the skeleton's shape at the bind pose (pos: the joints' world positions; the model
// faces +z, y up; floor_y and height its extent). The rules, per game:
// - names (Brawl's bones, Smash 4's, Ultimate's; Melee's FtPart names from its parts table, the studio's part_names): the neck, the head
//   and what hangs on them (hair, ears, a hat) HEAD; shoulders, arms, hands, fingers ARM; legs, knees LEG; feet, toes FOOT; tails,
//   wings TAIL; skirts, capes, dresses CLOTH; hips, waist, body, bust, spine and the root's chain TORSO. A joint without a known name
//   takes its parent's class, except a nameless branch ("joint<N>") off the torso, which takes the shape's rule below for a tail
//   (Melee's nameless tails; Brawl's Ivysaur's "FlowerJa" bulb stays the torso's). No
//   joint named the head's (Melee's Ganondorf): the shape's neck (below) and its subtree, unless the body is round.
// - the shape (SSB64's nameless joints; any skeleton without names): the neck is the shape's (sm_wide_find_neck_limbs, branches three
//   joints deep: the shoulders' fork), its subtree HEAD; the spine is the path from the root to the neck's parent (the chest); of each
//   branch off the spine (the head's aside), one that reaches down to the bottom fifth of the height is a LEG (its joints in the bottom
//   tenth FOOT), one off the lower half that reaches behind past 0.12 of the height, more than sideways or down, a TAIL (a cape hangs
//   from the shoulders), one that reaches
//   out past 0.08 of the height (sideways, or forward and at least 0.05 sideways: not a tie) an ARM, the rest TORSO (a belt, a holster).
// - round (k->round: a round body, the suits file's band; *round out: it was taken as one): when the head's root carries more than half of
//   the vertices (vcount: each joint's, its heaviest) and something on it hangs no higher than it (Kirby, Jigglypuff; not Pikachu's
//   head, which carries only its ears), the head's subtree is the body, TORSO, its named limbs kept as named, and its branches split by
//   the shape's rule against the joint they hang from (a branch with more than a quarter of the vertices is the body: its own branches
//   are looked at in turn): the feet, the hands, the wings go.
// Returns the head's root joint (-1 none).
enum { SUIT_DJ_TORSO, SUIT_DJ_HEAD, SUIT_DJ_ARM, SUIT_DJ_LEG, SUIT_DJ_FOOT, SUIT_DJ_TAIL, SUIT_DJ_CLOTH, SUIT_DJ_KINDS };
extern const char *const kSuitDjName[SUIT_DJ_KINDS];
typedef struct SuitDecalSkel {
    s32 nj;
    const char (*name)[32];       // NULL, or "joint<N>" for a nameless joint
    const s16 *parent;
    const f32 (*pos)[3];
    f32 floor_y, height;
    const u32 *vcount;            // NULL, or each joint's vertices (those it weighs most)
    bool round;
} SuitDecalSkel;
s32 suit_decal_joints(const SuitDecalSkel *k, u8 *cls, bool *round);

// The decal tee's finishes (data/suits/README.md "Finishes"): how the picture is laid on the clothes. Each is a grade of the picture
// made once when the fighter's tee is built (suit_finish_picture, toward the clothes' own colour under the mask) and a way the mask's
// draw lays it on the body (suit_mask_build: alpha over it lit by the mask's normals, or a blend with the body's own lit, textured
// colour already drawn: multiply, a soft light, a 2x modulate, the clothes' shading carried through). No per-frame CPU work.
enum {
    SUIT_FIN_PRINT,      // the picture over the clothes, a little of the body's light (the look before the finishes)
    SUIT_FIN_LIT,        // ... with all of the body's light and shadow
    SUIT_FIN_GRADED,     // graded toward the clothes: their tint, less saturation, the black and white points matched
    SUIT_FIN_SPLIT,      // a split tone: the shadows in the clothes' colour, the highlights a pale tint of it
    SUIT_FIN_FADED,      // a washed, worn print: low contrast and saturation, lifted blacks, ink worn off in specks
    SUIT_FIN_SCREEN,     // a screen print: posterised with a halftone dot in the mid tones
    SUIT_FIN_FABRIC,     // a weave through the print and a feathered matte
    SUIT_FIN_MULTIPLY,   // multiplied into the clothes (their colour, texture and shading through it)
    SUIT_FIN_SOFT,       // a soft light over the clothes (linearised about their mean colour)
    SUIT_FIN_OVERLAY,    // a 2x modulate over the clothes (an overlay's mid grey: the picture's lights and darks on the cloth)
    SUIT_FIN_CLOTH,      // the picture's colour with the clothes' shading and texture (the body's lit colour over its own mean)
    SUIT_FINISHES
};
extern const char *const kSuitFinishName[SUIT_FINISHES];   // "print", "lit", ... (the theme's finish key, $SM_SHIRT_FINISH)
s32 suit_finish_parse(const char *name);                    // -1: none such
// The picture graded for the finish (rgba straight, w x h), toward the clothes' colour cloth (0..1).
void suit_finish_picture(u8 *rgba, s32 w, s32 h, s32 finish, const f32 cloth[3]);
// The mean colour (0..1, unlit) of the body's own material under the mask (in->mask_upper's or box's, as suit_mask_build picks), by
// area and the mask's weight. False: nothing under it (out mid grey).
bool suit_cloth_colour(const SuitShellIn *in, const SuitDecalFrame *box, f32 out[3]);

// --- the skirt ---------------------------------------------------------------------------------------------------------
// A ring of chains hung from the hips (joint `hip`), simulated render-side each frame: gravity, damping, a pull toward the rest
// cone in the hips' frame, the segments' lengths, the legs as capsules, the floor. Drawn as one model whose every vertex has its
// own palette slot (suit_skirt_palette fills them).
#define SUIT_SKIRT_CHAINS 20
#define SUIT_SKIRT_SEGS 6
#define SUIT_SKIRT_CAPS 8
typedef struct SuitSkirtDesc {
    s32 hip;                      // the joint the ring follows
    f32 ring_c[3], ring_r;        // the ring at the reference pose (world)
    f32 length;                   // the chains' length (world)
    f32 flare;                    // the cone's angle from straight down (radians)
    s32 ncaps;
    s32 cap[SUIT_SKIRT_CAPS][2];  // capsules from joint a to joint b
    f32 cap_r[SUIT_SKIRT_CAPS];
    f32 height;                   // the fighter's (gravity, distances)
    f32 gravity, damping, stiffness;   // each step's pull down (x height), motion kept, pull toward the rest cone (suit_skirt_desc: the defaults)
} SuitSkirtDesc;
// The global knobs (SuitTuning: the length, the flare, the motion) put on a description from suit_skirt_desc, before suit_skirt_new.
void suit_skirt_tune(SuitSkirtDesc *d, const SuitTuning *t);
typedef struct SuitSkirt SuitSkirt;
// The rest frame from the reference pose's joint world matrices.
SuitSkirt *suit_skirt_new(const SuitSkirtDesc *d, const RmMtx34 *world, u32 nworld);
void suit_skirt_free(SuitSkirt *s);
// One frame's step over the pose's joints (reset: start from the rest cone where the pose holds the hips).
void suit_skirt_step(SuitSkirt *s, const RmMtx34 *world, u32 nworld, f32 floor_y, bool reset);
// The mesh (vertices at the origin of their own slots; built once): the cloth and, given a hem picture, the hem's draw.
void suit_skirt_build(const SuitSkirt *s, RmModel *out, const u8 color[3], const u8 *hem_rgba, s32 hem_w, s32 hem_h);
// The palette for the current state; returns its slot count.
u32 suit_skirt_palette(const SuitSkirt *s, Mat43 *pal, u32 max);

// The skirt's description from a built shell (its waist and hips) and the skeleton at the reference pose: the hips (the highest hip
// joint, else the torso's lowest), the ring, the chains' length and the legs' capsules. False without hips.
bool suit_skirt_desc(const u8 *jcls, const s16 *jparent, s32 nj, const RmMtx34 *world, u32 nworld, const SuitShellInfo *info, f32 floor_y,
                     f32 height, f32 offset, SuitSkirtDesc *d);

// --- the regions bake (the suits in a match: suitdraw.h) ---------------------------------------------------------------
// What the studio worked out for a fighter's costume that the match can't (the regions read through the skeleton, the eyeline and
// the texture labels): written by the studio whenever it sets a suit up (the tab, --suit-auto, --suit-sheet) into the cache
// (<cache>/suits/<game>/<fighter>.s<slot>.bin), read by the match, which builds the shell itself from the game model and the set.
// Derived from the user's game data: never in the repo.
typedef struct SuitBake {
    u32 nv, nd, np, npal;         // the model it was made on (the studio's copy of the game's model)
    s32 nj;
    u32 entry_hash;               // suit_entry_hash of the entry it was made from (another: the file changed since)
    u8 *vreg, *vcls;              // [nv] SUIT_R_* / SUIT_C_* per vertex
    u8 *dhide;                    // [nd] 1 hidden while suited, 2 never shelled (a shadow), 4 its shoes kept (a dress with the shoes in it)
    u8 *jcls;                     // [nj] the joints' classes
    u8 *shide;                    // [npal] 1: a slot mostly on cloth joints, collapsed while suited (suit_collapse_slots)
    f32 floor_y, height, fwd[3];  // the reference pose's floor, height and facing
    f32 cut_above_y, cut_below_y; // the cuts (world, the reference pose; above <= below: none)
    s32 narms;
    f32 arm[2][2][3];             // the wrists and elbows (the cuffs)
} SuitBake;
bool suit_bake_save(const char *path, const SuitBake *b);
bool suit_bake_load(const char *path, SuitBake *b);   // false: missing or not a bake of this version
void suit_bake_free(SuitBake *b);
// A hash of what an entry's regions and hidden draws come from (body, the lists, the hide list, the cuts, keep_cloth).
u32 suit_entry_hash(const SuitEntry *e);
// The cloth taken off by the palette: each slot with shide[slot] set collapses to a point (its vertices' triangles vanish), so
// a cape sharing a draw with the body goes without the body. The point is the lead slot's vertices' centre (lead[slot], suit_slot_leads;
// lead NULL: the slot's own; cen[slot] in the slot's space: suit_slot_centres), else the slot's origin (cen NULL), which for a skin's
// slots is the model's origin at the floor, so a triangle between a collapsed vertex and a kept one would stretch down to it. Into
// out[npal] (pal copied); returns out.
const Mat43 *suit_collapse_slots(const Mat43 *pal, u32 npal, const u8 *shide, const f32 (*cen)[3], const u32 *lead, Mat43 *out);
// Each collapsed slot's lead into lead[npal] (a slot not collapsed: itself): the collapsed slots sharing triangles make a piece (a
// cape, an apron, a parka's hem), and every slot of a piece goes to one point, its slot most in contact with the body (where it
// hangs from). Each slot to its own centre left a piece crumpled into shards the size of the piece (Brawl's Zelda's apron at the hip).
void suit_slot_leads(const RmModel *rm, u32 npal, const u8 *shide, u32 *lead);
// The centre of each palette slot's vertices (their bone-space positions) into cen[npal] (zero: a slot without vertices).
void suit_slot_centres(const RmModel *rm, u32 npal, f32 (*cen)[3]);

// The shoes of a hidden dress (Ultimate's Peach, Zelda: the shoes are in the dress's draw): the triangles of each draw with
// dhide bit 4 whose corners are mostly a foot's (vclass SUIT_C_FOOT), with their draws' materials and textures, one part per part
// of rm (drawn with the same parts and palette as the body). False: none.
bool suit_shoes_build(const RmModel *rm, const u8 *dhide, const u8 *vclass, RmModel *out);

#ifdef __cplusplus
}
#endif
