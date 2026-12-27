// suitdraw.h — the suits and the sunglasses in a match (FRONTEND §3.18, data/suits/README.md, data/anchors/README.md): the room
// theme's [[props]] (kind = "suit" with set = "...", kind = "sunglasses") put on every fighter of a match. Per fighter and costume a
// worker re-reads the game model through the skin studio's backend (studio.h), takes the regions the studio worked out (the regions
// bake, suit.h SuitBake) and builds the shell with the set's colour and details (suit_shell_build); the main thread uploads it. Each
// game's fighter draw (models.c) hides the cloth on the shared model while it draws the body (mesh_set_draw_skip), then draws the
// shell with the body's own parts and palette, the skirt (one per entity, stepped once per sim tick from the joints' matrices, like
// the render's hair chains) and the glasses at the eyeline anchor. Presentation only: nothing here is read by the sim, kept in a
// snapshot or sent over netplay.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "mesh.h"
#include "rmodel.h"
#include "sm_hit.h"

#ifdef __cplusplus
extern "C" {
#endif

struct Importer;
struct StudioBackend;
struct ThemeProp;

// The room theme's props (theme.h ThemeProp): kind = "suit" (set = "<a set of data/suits/sets.toml>", default plain) and
// kind = "sunglasses". A change drops the built suits (they rebuild with the new set).
// The glasses' style = "shades" | "round" (eyeline.h EYE_GLASSES_*): kind = "sunglasses" defaults to "shades", kind = "glasses" to "round"
// (WEEB TRASH). suitdraw_set_glasses_style sets it directly (the prop studio's picker; suitdraw_set_props sets it from the theme); only
// the mesh drawn changes, at the same anchor. A themed portrait's variant hash holds a style other than "shades".
// kind = "shirt" (art = "<folder in the theme's>", default media; oversize = a multiple of the suit's push): the oversized t-shirt with each
// fighter's own picture (weebart.h; theme_dir is the theme's folder), only on a fighter that has one. A change drops the built suits.
// Its mode = "decal" ($SM_SHIRT_MODE overrides; default "tee"): no shell, the picture as a camera-facing picture inside a mask (suit.h
// suit_mask_build; data/suits/README.md "The decal tee"): mask = "body" (default: all but the head, hands and feet) or "chest" ($SM_SHIRT_MASK).
// finish = "print" (default) | "lit" | "graded" | ... (suit.h SUIT_FIN_*, $SM_SHIRT_FINISH over it): how the picture is laid on the clothes.
// The theme's wide rule for the menu poses and the portraits (theme.toml `wide`, hundredths; 0 off): the CSS live fighters and every bake draw the
// stretched skeletons, and the portraits' variant hash holds it.
void suitdraw_set_wide(u8 wide);
u8 suitdraw_wide(void);   // the factor last set (0 off): a portrait is a variant of its own with it on, props or not
// The decal tee's build is on the unstretched model (its frames, suitdraw_print_frame, too); its draw stretches the picture with the body.
bool suitdraw_decal_unstretched(void);
// The decal tee's picture left out of the draws while on (the suit's other parts and the glasses still drawn): WEEB TRASH's dance screen.
void suitdraw_hide_decal(bool on);
void suitdraw_set_props(const struct ThemeProp *props, int n, const char *theme_dir);
// The same set directly (tests, tools): suit on with the set (NULL plain), glasses on.
void suitdraw_set(bool suit, const char *set, bool glasses);
void suitdraw_set_glasses_style(int style);
bool suitdraw_on(void);
// The importer whose game locks the worker takes while it reads a model (NULL: none taken).
void suitdraw_set_importer(struct Importer *imp);
// The folders: data/suits and data/anchors (default: beside the skins folder, skinlabel.h sk_skins_dir).
void suitdraw_set_dirs(const char *suits_dir, const char *anchors_dir);

// The regions bake's path: <cache>/suits/<game>/<fighter>.s<slot>.bin (mkdirs: its folders made). False without a cache.
bool suitdraw_bake_path(char *out, size_t n, const char *game, const char *fighter, int slot, bool mkdirs);

typedef struct SuitDrawn SuitDrawn;
// A fighter costume's suit for this frame's draw (the studio's fighter name, the costume's file slot): NULL while it builds, when the
// props are off or when it has none (asked for once; the build runs in the background).
SuitDrawn *suitdraw_get(const struct StudioBackend *be, const char *fighter, int slot);
// The same built now, on this thread, and uploaded (the shirt contact sheets: skinsuit.inc); an older build of the costume replaced.
// NULL when the props are off. suitdraw_ready: something to draw; suitdraw_log: what was built or why not; the shirt's picture file
// ("" none); suitdraw_release: freed now; the tee picture's frame at the reference pose (false: none), with the waist and the hem.
SuitDrawn *suitdraw_build_now(const struct StudioBackend *be, const char *fighter, int slot);
// suitdraw_build_own: the same, kept out of the table (two builds of one costume side by side: the prop studio's saved and edited).
SuitDrawn *suitdraw_build_own(const struct StudioBackend *be, const char *fighter, int slot);
bool suitdraw_ready(const SuitDrawn *s);
const char *suitdraw_log(const SuitDrawn *s);
void suitdraw_release(SuitDrawn *s);
struct SuitDecalFrame;
bool suitdraw_print_frame(const SuitDrawn *s, struct SuitDecalFrame *f, f32 *waist_y, f32 *hem_y);
// Main thread, once a frame: the finished builds uploaded.
void suitdraw_pump(void);
// Whether an asked-for suit is still queued or building (a capture waits for it).
bool suitdraw_pending(void);
// The body's palette with the cloth slots collapsed (suit.h suit_collapse_slots): pal itself when none, else a copy that holds
// until the next call.
const Mat43 *suitdraw_body_palette(const SuitDrawn *s, const Mat43 *pal, u32 npal);
// Around the body's draws: its hidden cloth left out of the shared model's draws.
void suitdraw_body_begin(const SuitDrawn *s, const MeshGpu *body);
void suitdraw_body_end(void);
// After the body: the shell (the body's parts and palette), the skirt of entity `entity` (stepped when `tick` moved on; a jump
// back or far ahead starts it again from rest) and the glasses. world[nworld]: the joints' world matrices the palette came from
// (the studio's joint order); floor_y the floor under the fighter (-1e30: none).
void suitdraw_after(SuitDrawn *s, int entity, u32 tick, const u32 *parts, u32 nparts, const Mat43 *pal, u32 npal, const RmMtx34 *world, u32 nworld,
                    f32 floor_y, const MeshView *v);
// What a themed portrait's props are made of for `game` (ManifestGame): the props on, the set, the game's suit and anchor files (bakeport.h
// bakeport_variant_key). The props' own state (suitdraw_set / _set_props) must be the theme's.
u64 suitdraw_variant_hash(int game);
// How many fighters' props have been drawn since the start (a bake counts the ones it made: a fighter with no regions bake plays without).
unsigned int suitdraw_drawn_count(void);
// The MLG winner's scene (mlg_victor.c). probe: the next glasses drawn are only measured (not drawn), seen: their matrix in the posed model's units (position, face
// forward, up, width = the length of the x row, the glasses 1.86 of it wide); false when none were. carry: an anchor on the root slot (the wait pose's eye height, not
// following the head) is carried into the head's joint (found by name; the games with named joints) and drawn with it, at the wait pose's place and size.
void suitdraw_glasses_probe(bool on);
bool suitdraw_glasses_ready(void);   // whether the suit was there to draw them (it builds in the background the first time): false, ask again later
bool suitdraw_glasses_seen(f32 pos[3], f32 fwd[3], f32 up[3], f32 *width);
void suitdraw_glasses_carry(bool on);
// The prop studio (skinprop.inc; FRONTEND.md "The prop studio"): its edits drawn through a match's own build and draw.
// suitdraw_edit_box: the decal box (decalbox.h) of game.fighter used by the next builds in place of the file's block (NULL: the file's again).
// suitdraw_glasses_set: a built costume's glasses at this anchor (as the build sets them from the file: how = "none" or no slot, none drawn).
// suitdraw_decal_refit: the picture placed again in the built box with another face box (face: x, y, w, h of the picture; NULL its own),
// without a build; false when the build has no box (the rule's place: build again). suitdraw_decal_face: the face box the build used.
// suitdraw_decal_side: the decal's side ('f', 'b', '2'; 'r' the rule's place; 0 no decal). The projection's joints: name, class (suit.h
// SUIT_DJ_*), whether the picture goes on them, the box's override that decided it (0 none, 1 keep, 2 cut), their vertices.
struct DecalBox;
struct EyeAnchor;
void suitdraw_edit_box(const char *game, const char *fighter, const struct DecalBox *b);
void suitdraw_glasses_set(SuitDrawn *s, const struct EyeAnchor *a);
bool suitdraw_decal_refit(SuitDrawn *s, const f32 face[4]);
int suitdraw_decal_njoints(const SuitDrawn *s);
bool suitdraw_decal_joint(const SuitDrawn *s, int i, const char **name, int *cls, bool *in, int *ov, unsigned *verts);
// suitdraw_edit_suit: the suit of game.fighter's costume `slot` built by the next builds from these in place of the files' (the prop studio's
// edits before they are saved): the entry (suit.h SuitEntry, the costume's as resolved), the regions bake at the path `bake` (NULL: the
// cache's), the set (NULL: the file's) and the global knobs (NULL: sets.toml's [tuning]); colorize: the regions in colours (shirt blue,
// pants green). game NULL: the files' again. suitdraw_suit_frames: a built suit's detail frames (suit.h SuitDecalFrame, at the reference
// pose: the wait's frame 0, in the model's units) and that pose's floor and height; false: no suit built.
struct SuitEntry;
struct SuitSet;
struct SuitTuning;
void suitdraw_edit_suit(const char *game, const char *fighter, int slot, const struct SuitEntry *e, const char *bake, const struct SuitSet *set,
                        const struct SuitTuning *t, bool colorize);
bool suitdraw_suit_frames(const SuitDrawn *s, struct SuitDecalFrame *frames, f32 *floor_y, f32 *height);
// models.c's hooks set (models.h models_set_suit_hooks): the match's fighter draws ask here.
struct Models;
void suitdraw_models_hooks(struct Models *m);
// Everything freed (the GL context still current).
void suitdraw_shutdown(void);

#ifdef __cplusplus
}
#endif
