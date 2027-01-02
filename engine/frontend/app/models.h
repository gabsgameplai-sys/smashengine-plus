// models.h — the frontend's 3D presentation (FRONTEND §3.5, §3.6, M5): the render-side asset cache
// (fighter and stage models, UI sprites, imported from the ROM on first use and uploaded to the GPU),
// the match scene, and the model and image commands of the synced surfaces (character select
// portraits and fighters, the victory screen's kill frame: killframe.h, UI_MODEL_KILL_FRAME).
//
// Read-only with respect to the session: it reads the World (the sim's joint matrices and tree,
// posture) and the FSession's descriptor, never writes them. The only state it keeps is its cache
// and presentation state (the character select's turntables), which never enters a snapshot.
//
// Without the ROM nothing can be imported: every draw returns false and
// the caller keeps the debug shapes; the surfaces' placeholder boxes show instead of the art.
#pragma once
#include "fsession.h"
#include "roster_spin.h"
#include "sm_types.h"

typedef struct Models Models;

// GL must be current. `have_rom`: the ROM is open for imports.
Models *models_create(bool have_rom);
// The SSB64 ROM opened later (a library import finished).
void models_destroy(Models *m);
// Point the UI renderer's image/model hooks at this cache (ui_render.h).
void models_install_ui_hooks(Models *m);
// Once per rendered frame, before any draw: the session drives the menus' model animations.
void models_frame(Models *m, const FSession *s);

// The match: stage wallpaper and layers, fighters posed by the sim. cam_center/cam_half are the
// debug camera's framing in canonical units (the 3D camera frames the same rectangle at z = 0).
// Returns false if there is nothing to draw (no ROM, or the stage failed to import).
//
// Melee (M6): an entity of the Melee module draws its Melee model (the costume from the
// descriptor's slot for its port), posed by the sim's joint matrices (melee_world_all), with the
// DObj visibility and eye textures of its current action and frame. A descriptor whose stage_game
// is MGAME_MELEE draws that Melee stage: its SessionStage.gkind is the index into melee_stage.h's
// table (melee_stage_count / melee_stage_name), see models_melee_stage_index. The Melee disc must
// be open (melee_open); without it Melee draws nothing and the debug shapes stay the picture.
bool models_draw_match(Models *m, const FSession *s, const World *prev, f32 alpha, Vec2 cam_center, Vec2 cam_half,
                       f32 unit_scale, u32 fb_w, u32 fb_h);
// The camera (GL view and projection, column-major) the last match scene drew its fighters with,
// false if none was drawn this frame: the effects draw with it, so their depth test agrees with the
// models' (a stage's far plane differs from the plain camera's).
bool models_scene_camera(const Models *m, f32 view[16], f32 proj[16]);
// The lights each game's fighters drew with this frame, by GameId (out[n]; NULL where none drew): the effects pass
// lights the models a game draws in its fighter's pass with them (VFX_MODEL_FIGHTER_LIGHT).
struct MeshView;
void models_fighter_lights(const Models *m, const struct MeshView **out, u32 n);
// Is the match's scene an Ultimate stage's (the one the bloom, postfx.h, is for)?
// The scene goes to a floating-point target this frame (postfx_hdr_active): Ultimate's graded draws keep colour above 1 (MeshView.hdr).
void models_set_hdr(bool on);
bool models_match_bloom(const Models *m, const FSession *s);
// The match's stage, its background and the blob shadows left out (the fighters and articles drawn alone, as
// $SM_FIGHTERS_ONLY does): the video-mask stage draws its own picture (vmaskview.h).
void models_set_stage_hidden(Models *m, bool hidden);
// The stages uploaded from now on don't queue their materials' programs (mesh_set_lazy_programs): the SIMPLE graphics (simplegfx.h),
// which draw no stage model, keep a cold first load short. A stage drawn later builds them as it draws.
void models_set_lazy_stage(bool on);
// A fighter drawn darkened (0 its colours .. 1 a silhouette) by port: a trailer shot's `shade` (trailer.h); NULL none.
void models_set_fighter_shade(f32 (*fn)(const World *w, s32 port, f32 alpha));
// A trailer shot's `hide table` (trailer.h): Ultimate Steve's crafting table not drawn. Presentation only.
void models_set_hide_table(bool on);
// The opacity (0..1, default 1) the next scene draws its bodies at (the views' tint alpha, so every game's draw honours it); put back to 1 after.
void models_set_view_alpha(f32 a);
// The reverse: the stage alone, no fighters, articles or their shadows (the stage renders' bake: main.c $SM_STAGE_ONLY).
void models_set_fighters_hidden(Models *m, bool hidden);
// A game's own match camera (camera.h CameraPersp: Melee's, matchcam.h) for every match scene until
// cleared (NULL): the scenes then ignore cam_center/cam_half. `aspect` is the framebuffer's.
// Presentation state of this cache only.
typedef struct CameraPersp CameraPersp;
void models_set_match_camera(Models *m, const CameraPersp *c, f32 aspect);
// The Melee stage index a content stage names (-1: not a Melee stage index).
s32 models_melee_stage_index(const SessionContent *c, s32 stage);
// The match scene without an FSession (tests, tools): a Melee stage (-1 none) and every Melee
// fighter of the World, costumes from `d` (may be NULL: costume 0). `w` must be a Sim's World.
bool models_draw_world(Models *m, const World *w, const World *prev, f32 alpha, s32 melee_stage_index,
                       const MatchDesc *d, Vec2 cam_center, Vec2 cam_half, f32 unit_scale, u32 fb_w, u32 fb_h);
// The same for SSB64 (what models_draw_match draws on an SSB64 stage): the stage of ground kind `gkind`
// animated on the World's tick, and every fighter of the World (costumes from `d`, may be NULL).
bool models_draw_world_ssb64(Models *m, const World *w, const World *prev, f32 alpha, s32 gkind, const MatchDesc *d,
                             Vec2 cam_center, Vec2 cam_half, f32 unit_scale, u32 fb_w, u32 fb_h);
// The Melee stage's presentation logic brought to the World's tick without drawing (tools that draw
// only some ticks of a match; the app draws every tick).
void models_observe_melee_stage(Models *m, const World *w, s32 melee_stage_index);
// A Melee fighter (FighterKind, costume) in the framebuffer rect (pixels, origin bottom-left),
// posing in demo motion `demo` (MELEE_DEMO_*; a victory motion continues into its wait loop) `t`
// frames in, framed to fit, colours scaled by `fade`. Leaves the viewport on the rect.
bool models_draw_melee_fighter_rect(Models *m, s32 kind, s32 costume, s32 demo, f32 t, f32 rot_y, f32 fade, s32 px, s32 py, s32 pw,
                                    s32 ph);
// Brawl (FRONTEND §3.5, §3.6): an entity of the Brawl module draws its Brawl model (ftKind, the
// costume from the descriptor's slot for its port) posed by the sim's bone matrices
// (brawl_skel_pose, leg IK included) with the visibility of its current motion (VIS0). The match
// scene with a Brawl stage (its disc name, "FINAL"; NULL none) and every Brawl and Melee fighter of
// the World. The Brawl disc must be open (brawl_open); without it nothing Brawl draws.
bool models_draw_world_brawl(Models *m, const World *w, const World *prev, f32 alpha, const char *brawl_stage_name,
                             const MatchDesc *d, Vec2 cam_center, Vec2 cam_half, f32 unit_scale, u32 fb_w, u32 fb_h);
// A game's Final Destination background alone (Melee, Brawl), animated on `frames` (60 Hz), filling the current viewport (aspect w / h); the
// trophy galleries' background (backdrop_stagebg.h). Clears the target to the stage's colour. false while it imports or without the game.
bool models_draw_stage_bg(Models *m, s32 game, f32 frames, f32 aspect);
// The Smash 4 stage folder ("End_f") of a content stage whose game is MGAME_SM4SH, else NULL.
const char *models_sm4sh_stage_folder(const SessionContent *c, s32 stage);
// A Smash 4 fighter framed in a pixel rect, posed in a demo motion (SM4SH_DEMO_*: a victory motion
// goes on into its wait loop) `t` frames in; the bind pose where the fighter has no such motion.
bool models_draw_sm4sh_demo_rect(Models *m, const char *fighter, s32 costume, s32 demo, f32 t, f32 rot_y, f32 fade, s32 px, s32 py,
                                  s32 pw, s32 ph);
// The Brawl disc stage name ("FINAL") of a content stage whose game is MGAME_BRAWL, else NULL.
const char *models_brawl_stage_name(const SessionContent *c, s32 stage);
// The game look's reference stage of a game (ManifestGame): Battlefield, Dream Land for SSB64; its content index, -1 none.
s32 models_ref_stage(const SessionContent *c, s32 game);
// The light the match gives game g's fighters on that stage (meshlook.h GameLight: the portraits' game-lit composite):
// the game's stand-in light at first (ok = 0), the stage's once it loaded (ok = 1; then kept in the import cache, so a
// later run loads no stage). Static storage, updated in place. Main thread.
struct GameLight;
const struct GameLight *models_game_light(Models *m, const SessionContent *c, s32 game);
// The light the live 3D panel uses (the stand-in view + preview_lift), for the players' stills: no stage, theme or background in it.
const struct GameLight *models_game_light_still(s32 game);
// A Brawl fighter (ftKind, costume file number) in the framebuffer rect, posing in demo motion
// `demo` (BRAWL_DEMO_*; a victory motion continues into its wait loop) `t` frames in, framed to fit.
bool models_draw_brawl_fighter_rect(Models *m, s32 kind, s32 costume, s32 demo, f32 t, f32 rot_y, f32 fade, s32 px, s32 py, s32 pw,
                                    s32 ph);
// Ultimate (FRONTEND §3.5, §3.6; ult_model.h): an entity of the Ultimate module draws its model
// (fighter folder from its UltChar, the costume from the descriptor's slot for its port) posed by the
// sim's bone matrices (ult_pose_world: leg IK and the facing's placement, turned or mirrored, included)
// with the visibility of its current motion. Every scene above draws Ultimate entities too; this one
// draws an Ultimate stage (the importer's id, "fd"; NULL none) under them. The game's data must be
// open (ult_open); without it nothing Ultimate draws. The frontend doesn't start Ultimate matches yet
// (no content entries); ultshot drives this from a sim.
bool models_draw_world_ult(Models *m, const World *w, const World *prev, f32 alpha, const char *ult_stage_name,
                           const MatchDesc *d, Vec2 cam_center, Vec2 cam_half, f32 unit_scale, u32 fb_w, u32 fb_h);
// An Ultimate fighter (folder name, costume 0..7) in the framebuffer rect, in motion `motion` (a
// motion kind, "wait", "win_1"; NULL: wait) `t` frames in (looping), framed to fit.
// The room theme's costume rules (theme.h ThemeCostume, FRONTEND §3.18): every Ultimate fighter this cache draws
// (matches, the select screen's panel, the results) is recoloured by them through its texture labels
// (ult_skin.h; built into the import cache on first use when missing). Presentation only. n 0: none. Cheap to
// call every frame (a change is noticed by content); turning rules on re-imports the fighters already loaded
// without labels.
struct ThemeCostume;
void models_set_costume_theme(Models *m, const struct ThemeCostume *rules, s32 n);
bool models_draw_ult_fighter_rect(Models *m, const char *name, s32 costume, const char *motion, f32 t, f32 rot_y, f32 fade, s32 px,
                                  s32 py, s32 pw, s32 ph);
// The skin studio (FRONTEND §3.18): Ultimate's match lighting for a view of its own; and a fighter's costumes
// dropped from the cache (they import again, with the labels a save just rebuilt).
struct MeshView;
void models_ult_light_view(struct MeshView *v);
void models_ult_forget(Models *m, const char *name);
// The same for the games labelled through skinbuild.h (MGAME_BRAWL, MGAME_SM4SH, MGAME_MELEE, MGAME_SSB64): the
// fighters' light in that game's menus, and a fighter's costumes (by kind) dropped from the cache. The costume rules
// recolour them as they do Ultimate's.
void models_game_light_view(s32 game, struct MeshView *v);
void models_skin_forget(Models *m, s32 game, s32 kind);
// Smash 4 (FRONTEND §3.5, §3.6; built with SM_HAVE_SM4SH, else these draw nothing): an entity of the
// Smash 4 module draws its model (its fighter folder, the costume from the descriptor's slot for its
// port) posed by the sim's bone matrices (sm4sh_pose_world: the hurtboxes' arithmetic, leg IK
// included), mirrored with the sim's stance flip. The match scene with a Smash 4 stage (its folder
// under stage/melee, "End_f"; NULL none) and every Smash 4, Brawl and Melee fighter of the World.
// The image must be open (sm4sh_open); without it nothing Smash 4 draws. The session can't start a
// Smash 4 match yet (no content entry): tools call this directly.
bool models_draw_world_sm4sh(Models *m, const World *w, const World *prev, f32 alpha, const char *sm4sh_stage_folder,
                             const MatchDesc *d, Vec2 cam_center, Vec2 cam_half, f32 unit_scale, u32 fb_w, u32 fb_h);
// A Smash 4 fighter (folder name, costume) at rest (its bind pose), turned by rot_y, in the framebuffer
// rect (pixels, origin bottom-left), framed to fit. Leaves the viewport on the rect.
bool models_draw_sm4sh_fighter_rect(Models *m, const char *fighter, s32 costume, f32 rot_y, f32 fade, s32 px, s32 py, s32 pw,
                                    s32 ph);
// The size of a UI image (uidl.h UI_IMG_*), loading it on first use. False if it isn't available.
bool models_image_size(Models *m, u32 id, u32 *w, u32 *h);
// The native texture of a UI image (loading it on first use; 0 while it isn't here), for a studio that shows it.
uintptr_t models_image_tex(Models *m, u32 id, u32 *w, u32 *h);
// Where the face is in the Ultimate renders (import/artfaces.h): the poster select's cells and boxes (UI_IMGF_FACE) centre on it. Not copied.
struct ArtFaces;
void models_set_art_faces(Models *m, const struct ArtFaces *a);
// The source of the app's own pictures (UI_IMG_APP_PIC(n), uidl.h): asked from the UI's image hook, inside a draw (it returns what it has,
// NULL for nothing yet: the surface's placeholder shows). NULL fn: none.
typedef struct MeshImage *(*ModelsPicFn)(void *user, u32 n);
void models_set_pic_source(Models *m, ModelsPicFn fn, void *user);
// The painted masks (artfaces.h ArtMask): the overflow images (UI_IMG_OVERFLOW | an Ultimate render's id) show only what they cover. Not copied.
struct ArtMasks;
void models_set_art_masks(Models *m, const struct ArtMasks *k);
void models_art_masks_changed(Models *m);   // an edit: the overflow images are made again

// Baked portraits (research/ui/baked_portraits.md; tools/portraitbake.c): a fighter of any game posed once and drawn
// with the caller's camera, as often as the bake needs (its layers through mesh_set_capture). Presentation tooling.
typedef struct ModelsBakePose {
    char motion[48];             // a pose: "wait", "win1".."win4", "win1_wait".."win3_wait", "lose", "selected", "appeal_hi",
                                 // "appeal_s", "appeal_lw" on each game's demo motions (Melee's "wait" is its select-screen
                                 // wait); any other name of models_bake_motions' list ("wait1", Smash 4's "win2_wait",
                                 // Ultimate's motion kinds "win_2", "entry_l"); "": wait
    f32 frame;                   // frames in; < 0 from its end (-1: its last frame)
    f32 yaw;                     // degrees about the vertical axis (positive turns the fighter's front to the viewer's right)
    char expr[48];               // the face of another motion (Ultimate's and Smash 4's visibility, Brawl's eye textures); "" the pose's
    f32 expr_frame;
} ModelsBakePose;
typedef struct ModelsBake ModelsBake;
// The fighter's texture labels are wanted from now on (the bake's region layer), without any recolour.
void models_want_skins(Models *m);
// NULL (err) while the model imports (try again next frame: an asynchronous game with an importer) or when the
// pose doesn't exist. The fighter faces the camera at +z at yaw 0.
ModelsBake *models_bake_begin(Models *m, s32 game, s32 kind, s32 costume, const ModelsBakePose *p, char *err, size_t errlen);
// Draw it (its costume unrecoloured) with v's camera into the current viewport.
// The portrait bake's draws wear the room theme's props (suitdraw.h: suit, sunglasses) while on; prefetch asks the fighter costume's props to be built
// (the caller pumps suitdraw until none is pending).
void models_bake_wear(bool on);
void models_bake_wear_prefetch(s32 game, s32 kind, s32 costume);
// A fighter costume's model asked for ahead of its bake (portraitbake: the next job's, imported on the importer while this one
// is drawn). Brawl, Smash 4 and Ultimate with an importer (models_set_importer); false otherwise (nothing asked).
bool models_bake_prefetch(Models *m, s32 game, s32 kind, s32 costume);
void models_bake_draw(Models *m, ModelsBake *b, const struct MeshView *v);
// Its recolour regions (skinlabel.h) and this costume's colour per region; NULL without labels.
struct SkLabels;
const struct SkLabels *models_bake_labels(const ModelsBake *b, const f32 (**mean)[3], const u32 **count);
void models_bake_end(ModelsBake *b);
// Free a fighter's loaded models, every costume (a batch bake moving on: the model tables don't evict by themselves).
void models_bake_forget(Models *m, s32 game, s32 kind);
// A fighter's black silhouette (the wait pose, turned yaw degrees) into the current target or viewport of pw x ph (cleared to white): the night terminal
// screens' (nightterm.c). false: still importing (try again).
bool models_draw_silhouette(Models *m, s32 game, s32 kind, s32 costume, f32 yaw, f32 pw, f32 ph);
// The same pose lit and textured as the select screen shows it (the night hex TV's source, app/nighttv.c: the wireframe look is drawn from its edges).
bool models_draw_wait_lit(Models *m, s32 game, s32 kind, s32 costume, f32 yaw, f32 pw, f32 ph);
// One SSB64 fighter of a roster wall (backdrop_roster_spin.c): its select-screen wait at t frames, posed once and drawn at n places (each a yaw about
// its vertical axis and the body's centre, in fractions of the current viewport's height, aspect w / h; `height` tall), lit as the select screen's.
// false while it imports.
bool models_ssb64_roster_height(Models *m, s32 kind, s32 costume, f32 *h);   // its wait pose's height at the select screen's scale (game units); false while it imports
bool models_draw_ssb64_roster(Models *m, s32 kind, s32 costume, f32 t, f32 aspect, f32 height, const RosterSpinPlace *at, s32 n);
// The select screen's 3D panel taking over from a baked still (prototype): port's next Brawl, Smash 4 or Ultimate panel
// of (game, kind, costume) drawn with UI_MODELF_HANDOFF starts at the still's camera (view, and proj for a square:
// refitted to the panel's aspect) and pose (the bake's ModelsBakePose), holds them a few frames, then blends into its own
// framing, wait loop and turntable. fixed in [0, 1]: the blend held there (screenshots), < 0 by time. view NULL: off.
// The select screen's live fighter slots: one per port, then one per port for Half n Half's second fighter (port + SESSION_MAX_PLAYERS).
#define MODELS_CSS_SLOTS (2 * SESSION_MAX_PLAYERS)

// The pose's motion's last frame.
f32 models_bake_length(const ModelsBake *b);
// The factor from the bake's posed units to the fighter's size in its game's matches (in its game's units), where the
// model alone knows it: SSB64 FTAttributes.size over the select screen's TopN scale the bake poses at, Melee 1 (the bake
// has the model_scaling). 0: not known here (Brawl, Smash 4, Ultimate pose at 1; their match scale is a fighter param).
f32 models_bake_match_scale(const ModelsBake *b);
// The motions a pose (and the pose studio) can name for a fighter: Ultimate's every motion kind; the other games' demo
// motions it has under their shared short names ("wait", "selected", "win1", "win1_wait", ..., "lose", "appeal_hi",
// ...), then every motion of its own by the game's name made readable (bakeseq.h bake_motion_name): SSB64's main
// motion table by the decomp's names, Melee's actions (Pl<Xx>AJ.dat), Brawl's motion file, Smash 4's motion/body,
// bodyresult and bodyentry packs. Only names: a motion is decoded when first posed (models_bake_begin takes any of
// them). names[i] up to 48 bytes. -1 while the model imports.
s32 models_bake_motions(Models *m, s32 game, s32 kind, s32 costume, char (*names)[48], s32 max);
// The posed fighter's extent in its model space (a few orthographic captures; portraitbake's framing).
bool models_bake_fit(Models *m, ModelsBake *b, f32 mn[3], f32 mx[3]);
// The bake of a fighter that is several bodies in one cell (bakeport.h BakeGroup: the Ice Climbers, the Pokemon Trainer's
// Pokemon, Pyra and Mythra): the other bodies begun beside b (same costume, the pose or their wait), each at body[i] (the
// spec's: x, y in the primary's heights, scale); drawn, fitted and ended with b. Called again it only moves them.
struct BakeGroup;
bool models_bake_group(Models *m, ModelsBake *b, const struct BakeGroup *g, const f32 (*body)[5], const ModelsBakePose *p);   // (body: BakeSpec.body, BAKE_BODY_F = 5 numbers a body)

// The live fighter after a baked still (FRONTEND §3.13 "The pose studio"; import/bakeseq.h): the spec's motions'
// lengths (false while the model imports), and the fighter posed by a sequence's state with an explicit camera
// (column-major view and projection) into the current viewport, themed or as it is, the eyes on the blink clock.
struct BakeSpec;
struct BakeSeq;
struct BakeSeqLens;
bool models_seq_lengths(Models *m, s32 game, s32 kind, s32 costume, const struct BakeSpec *s, struct BakeSeqLens *out);
// A spec's motions the fighter lacks each replaced, everywhere the spec names it, by the first of bakeseq.h
// bake_motion_fallbacks it has (a missing face: its own). portraitbake bakes the still it leaves, the select screen
// plays it, so the two agree. note (optional): "win2_wait -> win1_wait, ...". 1 done, 0 the model is still importing
// (or failed), -1 not even a wait to pose.
s32 models_seq_resolve(Models *m, s32 game, s32 kind, s32 costume, struct BakeSpec *s, char *note, size_t notelen);
// fx_slot: whose effects these are (models_set_fx; -1 none drawn): the select screen's port, MODELS_FX_SLOT_STUDIO.
bool models_seq_draw(Models *m, s32 game, s32 kind, s32 costume, bool themed, const struct BakeSpec *s, const struct BakeSeq *q, const f32 view[16],
                     const f32 proj[16], f32 blink, s32 fx_slot);

// The MLG winner's scene (app/mlg_victor.c): the select screen's own sequence in a scene of the caller's. models_victor_prepare: `spec` (the fighter's
// portrait_bake.toml table) resolved for the fighter, the motions' lengths and the wait pose's extent in the model's units (its top above the floor the
// model stands on at y 0, the reach from its vertical axis); false while the model imports (ask again next frame). models_victor_draw: models_seq_draw with
// the theme's props (the sunglasses) on the body as fighter `ent`'s at results tick `tick`.
bool models_victor_prepare(Models *m, s32 game, s32 kind, s32 costume, struct BakeSpec *spec, struct BakeSeqLens *lens, f32 *top, f32 *radius, f32 *head);
bool models_victor_extent(Models *m, s32 game, s32 kind, s32 costume, const struct BakeSpec *s, const struct BakeSeq *q, f32 mn[3], f32 mx[3], f32 *xtop, f32 *ztop);
bool models_victor_draw(Models *m, s32 game, s32 kind, s32 costume, bool themed, const struct BakeSpec *spec, const struct BakeSeq *q, const f32 view[16],
                        const f32 proj[16], f32 blink, s32 fx_slot, s32 ent, u32 tick);

// --- the posed fighter's own effects and objects (app/vicfx.h: what its victory / select motion's script spawns) ---------
// models.c draws the bodies; whoever installs the hook (the app, portraitbake) draws what the body's motion has spawned
// beside it, in the same pass, viewport and camera, right after the body. A slot is the caller's: the select screen's
// ports 0 .. SESSION_MAX_PLAYERS - 1, the pose studio's (a bake draws its own: portraitbake calls vicfx itself).
// Presentation only.
#define MODELS_FX_SLOT_STUDIO 8        // the pose studio's 3D view
#define MODELS_FX_SLOT_STUDIO_CELL 9   // its select-screen hexagon
#define MODELS_FX_SLOTS 10
typedef struct ModelsFxFrame {
    s32 slot, game, kind, costume;
    const char *motion;          // the pose name the body shows (the sequence's current track's motion: bake_seq_motion)
    s32 track;                   // that track (bakeseq.h BSEQ_*): another track is another motion even under the same name
    f32 frame;                   // the motion's frame
    f32 clock;                   // the sequence's own clock in frames (BakeSeq.live): what the effects live on
    const ModelsBake *pose;      // the posed body (models_bake_skel)
    const f32 *view, *proj;      // the camera it was drawn with (column-major)
    Models *models;              // the body at another frame of the motion (a fast-forward: models_bake_begin with `motion` ...
    f32 yaw;                     // ... and this yaw, degrees)
} ModelsFxFrame;
// An object the body's motion shows at a frame (an article its scripts made and haven't put away: vicfx.h's props), drawn with
// the body by its game's model code (Ultimate: models.c, as a match's script articles; a bake waits for its model).
typedef struct ModelsFxProp {
    char name[48];               // the game's object name (Ultimate: the article's, "windummy")
    u64 motion;                  // the motion the script set on it (Ultimate: its hash40), 0 none: the game's rule
    f32 at;                      // the frame it was made on (the motion's)
    u8 linked;                   // made linked to the body (Ultimate: generate_article's flag: held in the hand)
    u8 hand;                     // held: 0 the article's own grip's hand, 1 the left (HaveL), 2 the right (HaveR)
} ModelsFxProp;
typedef struct ModelsFxHooks {
    void *user;
    void (*draw)(void *user, const ModelsFxFrame *f);
    // optional (NULL none): the objects (game, kind)'s `motion` shows at `frame`, at most max into out; their count
    u32 (*props)(void *user, s32 game, s32 kind, const char *motion, f32 frame, ModelsFxProp *out, u32 max);
    // optional: the Model_Changer states (game, kind)'s `motion` has set by `frame` (Smash 4): state[changer] = its state + 1, 0 its rest, for
    // changers 0 .. max - 1; false when the motion sets none
    bool (*parts)(void *user, s32 game, s32 kind, const char *motion, f32 frame, u8 *state, u32 max);
} ModelsFxHooks;
void models_set_fx(Models *m, const ModelsFxHooks *h);   // NULL: none
// Whether a bake's objects (ModelsFxHooks.props) have their models and motions loaded (a bake waits for them: models_pump);
// true when there are none, or one failed to load.
bool models_bake_props_ready(Models *m, const ModelsBake *b);
// The spec's props (bakeport.h BakeProp, `props`: Wario's bike, Olimar's Pikmin) beside the body, drawn with it and in its framing. Set after
// models_bake_begin (and models_bake_group), once the body has loaded; models_bake_props_ready waits for the props' own models.
struct BakeProp;
void models_bake_props_set(Models *m, ModelsBake *b, const struct BakeProp *p, s32 n);
// How many objects (ModelsFxHooks.props) a bake's motion shows at its frame (0: none, or no hook).
u32 models_bake_props_count(Models *m, const ModelsBake *b);
// A posed body's skeleton: its joints' world matrices (the game model's joint order and units, the bake's yaw in them), the
// yaw (radians), the game's model (Melee: its MeleeFighterModel; Smash 4: its Sm4shFighterModel), its demo motion (SSB64, Melee; -1 another motion) and frame.
typedef struct ModelsBakeSkel {
    const struct RmMtx34 *world;
    u32 nworld;
    f32 yaw;
    const void *model;
    s32 demo;
    f32 t;
    const struct Mat43 *w43;  // SSB64: its joints' world matrices (the sim's joint order, Mat43 rows; world NULL), [nworld]
    f32 root[3];              // Ultimate: the Trans offset the pose took out (model space; the demo pose keeps the body at the origin): the game's origin sits at -root from the body
} ModelsBakeSkel;
bool models_bake_skel(const ModelsBake *b, ModelsBakeSkel *out);
// The pop-out's bones (bakeport.h BakePortrait's bone layer, BakeSpec.popout): a bake's body (0 the primary, 1.. a group's others)
// and its joints in the game model's order, by name (the game's bone names; SSB64's and Melee's nameless joints "joint<N>"), with
// their parents (-1 a root). Returns the joints (at most max; names / parent may be NULL to count), -1 without that body.
s32 models_bake_bones(const ModelsBake *b, s32 body, char (*name)[32], s16 *parent, s32 max);
// A pixel of a MESH_CAPTURE_SLOT capture of a bake (models_bake_draw: r the palette slot, g the tag): the body that drew it (-1:
// not a body, an object or an effect: returns 0) and that slot's joints on it with their weights (at most max, the heaviest
// first). Returns how many.
s32 models_bake_slot(const ModelsBake *b, u32 tag, u32 slot, s32 *body, u16 *joint, f32 *weight, s32 max);
// The select screen's: port's next UI_MODEL_SEQ_FIGHTER panel of (game, kind, costume, themed) plays spec's sequence from
// the bake's camera (view, and proj for a square). Ask every frame the panel shows: a gap of a frame, another fighter
// or another spec starts over (the still, then the model). spec NULL: off. The spec's missing motions are resolved
// (models_seq_resolve); still (optional): what the bake shows, when it fell back from the spec's pose (an older bake:
// bakeseq.h bake_spec_rebase_still).
struct BakeStill;
void models_css_sequence(Models *m, s32 port, s32 game, s32 kind, s32 costume, bool themed, const f32 view[16], const f32 proj[16],
                         const struct BakeSpec *spec, const struct BakeStill *still);
// A fighter without a baked still (a mod fighter, or a bake that doesn't exist): its panel's fallback camera, framed on the
// wait pose's measured extent (Framing, bake_camera_auto) for the square projection models_css_sequence later adapts to the
// panel's rect. False while the model imports (the call asks for it: try again next frame).
bool models_css_auto_camera(Models *m, s32 game, s32 kind, s32 costume, f32 fov, f32 view[16], f32 proj[16]);
// The team preview (FRONTEND §3.13 "Zones"): a port whose fighter is one of a group sharing a cell (Pyra and Mythra; the Pokemon
// Trainer's Squirtle, Ivysaur and Charizard in Brawl and Ultimate) plays its sequence in front as any fighter does (without the
// bake's group bodies), and the group's others stand idle (their wait, looped) at the game's team places: the two Pokemon not
// picked at POKE_A and POKE_B (in Squirtle, Ivysaur, Charizard order), the Trainer at TRAINER, cut to the player's box
// (models_css_sequence_team). Pyra and Mythra show alone (the player's 2026-12-22 note: MODELS_TEAM_PARTNER is kept in the tables
// but not drawn). A place is {x, y, z, yaw}: x, y, z in the group's unit (a grown-up's height in the game's model units;
// models_css_team_unit), in the front fighter's model space (+z towards the camera at yaw 0; Ultimate: about where the front one's
// body stands at its still), yaw in degrees. The app sets the places from data/css/layout.toml's [team.<game>] tables
// (csslayout_team); the defaults are models_css_team_default's.
enum { MODELS_TEAM_PARTNER, MODELS_TEAM_POKE_A, MODELS_TEAM_POKE_B, MODELS_TEAM_TRAINER, MODELS_TEAM_PLACES };
void models_css_team_default(s32 game, f32 place[MODELS_TEAM_PLACES][4]);
void models_css_team_set(s32 game, const f32 place[MODELS_TEAM_PLACES][4]);
f32 models_css_team_unit(s32 game, bool pokemon);
// Ask for the models a team preview of the cell's group needs (its bodies, the Trainer) at hover priority, so that they are in
// before the cursor settles on a zone: the select screen's prefetch (models_prefetch) calls it for a hovered group's cell.
void models_css_team_prefetch(Models *m, s32 game, s32 kind, s32 costume);
// Whether a select-screen sequence asked for lately is still resolving or importing (a --wait-portraits screenshot
// waits for it; one that can't play, or has tried for 3000 frames, isn't).
bool models_css_sequence_pending(const Models *m);
// The live panel's props (the spec's `props`) are placed by their still's measure, a GPU fit that can't run inside a frame's pass: the
// sequence asks for it as it draws and this makes it, between frames (models_pump calls it; a capture's frame loop too).
void models_seq_props_pump(Models *m);
// A fixed clock for port's sequence (screenshots): t seconds after the hover, pressed from press_t on (< 0 never);
// t < 0: the render clock again.
void models_css_sequence_clock(Models *m, s32 port, f32 t, f32 press_t);
// Port's live panel's draw area (FRONTEND §3.13 "The wings' standing fighters"): its viewport grown by `margin` of the panel's side
// on each side, the projection narrowed to match (the fighter keeps its exact size and place: only what was cut at the square's
// edges now shows, its effects too), then cut to clip (framebuffer pixels x0, y0, x1, y1, y down; NULL: none) and the framebuffer.
// margin 0 and no clip: the square as before. Ask before each draw (it stays until changed).
void models_css_sequence_area(Models *m, s32 port, f32 margin, const f32 *clip);
// The team preview's box (models.h "The team preview"; framebuffer pixels, y down; NULL: none), asked before each draw like the area:
// clip (x0, y0, x1, y1) the rect the group's others are cut to (the player's box: the front fighter keeps its own area), and frame
// (x0, y0, side) the player's frame square the front fighter stands in (cssview: the standing frame, bake_player_frame's square). With a
// frame, an Ultimate group primary baked with its group (Squirtle, Pyra: its bake's camera holds the whole row, the front one small and off
// to a side) is framed again on its own body as bake_player_frame frames a fighter: its feet on BAKE_PLAYER_FEET, its middle on the frame's,
// BAKE_PLAYER_HEIGHT tall.
void models_css_sequence_team(Models *m, s32 port, const f32 *clip, const f32 *frame);
// The polygon (n <= 6 points, framebuffer pixels, y up; NULL: none) the port's motion objects and effects are cut to and drawn behind the fighter
// (Ultimate: the articles a motion lays out, Steve's house, and the effects): the player's box interior. The fighter's own body, hair and held
// weapon are never cut by it. Ask before each draw.
void models_css_sequence_props_clip(Models *m, s32 port, const f32 *poly, s32 n);
// A port's lock-in: its select motion starts `secs` after the lock (the victory sounds' shift: uiplayer_select_delay, 0 by
// default: at the lock-in). `grace` (victory_start = "after_call"): 50 ms at least, so that this frame's lock-in sound
// has set the shift. Presentation only.
void models_css_select_delay(Models *m, s32 port, f32 secs, bool grace);
// The select motion a port's live sequence plays for a fighter of `game` (its spec's, its missing motions resolved),
// NULL while it isn't resolved (or another game's).
const char *models_css_sequence_select(const Models *m, s32 port, s32 game);
// Frames the live model has shown (0: still loading, or off): the select screen fades the still out by it.
f32 models_css_sequence_live(const Models *m, s32 port);
// A costume change while the select motion played (locked in): the select screen shows no still for it; the last costume's model
// plays on until this one's is drawable, then this one cuts in where the select motion is by now (the player's 2026-12-23 note).
bool models_css_sequence_carried(const Models *m, s32 port);

// The select screen's portraits (UI_CMD_PORTRAIT; engine/frontend/import/portrait.h): a texture array
// per fighter, a layer per costume, filled a few layers a frame by models_frame (cached layers read
// back within a small budget; a missing one built on a worker thread, then cached), the game's own
// cell art standing in until costume 0 is on the GPU. Local presentation: the effect and the art are
// the user's settings (settings.h), animated by the render clock, never fed back into menu state.
enum {
    MODELS_PORTRAIT_OFF,          // the crop as it is (a not-runnable fighter desaturated)
    MODELS_PORTRAIT_HUE,          // hue rotating over time, the phase rippling across the grid
    MODELS_PORTRAIT_SKINS,        // cycling through the costumes, crossfading (the hovered one holds)
    MODELS_PORTRAIT_GLOW,         // a rim glow in the player's colour on a hovered or locked cell
    MODELS_PORTRAIT_ALL,          // all three
    MODELS_PORTRAIT_EFFECTS
};
extern const char *const kPortraitEffectNames[MODELS_PORTRAIT_EFFECTS];
// game_art: the games' own cell art instead of the derived crops.
void models_set_portraits(Models *m, s32 effect, bool game_art);
// The effects' clock in seconds (tools: a fixed time); < 0 returns to the render clock.
void models_set_portrait_clock(Models *m, f64 seconds);
// The select screen's art as a texture for the app's own compositing (app/css/cssview.c): a fighter's
// cell art (the derived portrait layer of `costume`, asked for and kept as UI_CMD_PORTRAIT keeps it,
// `want` putting it first in line; until it is on the GPU, or for SSB64 and Melee, the game's own cell
// art), and any UI image (UI_IMG_*). False while there is nothing to draw yet.
typedef struct ModelsTex {
    u32 tex;          // GL texture name
    bool array;       // a 2D array texture (layer) rather than a 2D one
    bool premul;      // premultiplied colour (the portrait layers); else straight alpha
    f32 layer;
    u32 w, h;
} ModelsTex;
bool models_cell_art(Models *m, s32 game, s32 kind, s32 costume, bool want, ModelsTex *out);
// The cell art kinds models_theme_art takes: a fighter's select-grid cell and its render.
enum { MODELS_ART_CELL, MODELS_ART_RENDER };
bool models_ui_image(Models *m, u32 id, ModelsTex *out);
// A UI image's size once it is in (either backend; asking starts its load): false until then, and for an image that has none.
bool models_ui_image_size(Models *m, u32 id, u32 *w, u32 *h);
// The theme costume's 2D art (FRONTEND §3.18 "The theme costume in 2D"; import/recolor2d.h): a fighter's cell art
// (MODELS_ART_CELL) or render (MODELS_ART_RENDER) recoloured toward the room theme's main colour (models_theme_color),
// built on the importer from the fighter's costumes' art (the mask of what its costumes recolour) and kept in the
// import cache by colour. Straight alpha. False without costume rules, while it is being made (show costume 0's art
// meanwhile) and when there is nothing to recolour (costume 0's art is the theme's then).
bool models_theme_art(Models *m, const SessionContent *c, s32 game, s32 kind, s32 art, ModelsTex *out);
// The room theme's main colour (sRGB) for the 2D art and the swatches: its first rule that targets clothing, else its
// first rule. False without costume rules.
bool models_theme_color(const Models *m, u8 rgb[3]);
// The room theme's costume rules as label rules (skinlabel.h SkRule) and their generation (bumped when they change).
struct SkRule;
s32 models_costume_rules(const Models *m, const struct SkRule **rules, u64 *gen);
// Layers the last frames asked for that aren't on the GPU yet (and can be made).
s32 models_portraits_pending(const Models *m);
// The portrait crop parameters' fighter ids (portrait.h portrait_params_bind) from a content's roster: each game
// kind's manifest id. models_frame does it for the session's content; the portrait studio for its own.
void models_bind_portrait_ids(const SessionContent *c);
// Drop the derived portrait layers on the GPU (the crop parameters changed): they are asked for again under
// their new keys.
void models_portraits_reset(Models *m);

// Background imports (FRONTEND §3.5 "Async import"; importer.h). With an importer, Brawl's, Smash 4's
// and Ultimate's models and art import on its threads: a draw of one that isn't ready returns false
// (and asks for it), so the caller's placeholder shows, and models_pump uploads what arrived a strip at
// a time within a frame budget. Without one (the default; the tools), every import runs on the spot.
// SSB64's and Melee's stay on the main thread, under their game's lock when it is free.
typedef struct Importer Importer;
void models_set_importer(Models *m, Importer *imp);
// The suits and the sunglasses (app/suitdraw.h) on every fighter of a match, through hooks (the tools that link models.c alone
// draw none): the app sets them once. NULL: none.
struct SuitDrawn;
struct MeshGpu;   // (declared here: a tag first named in a parameter list would be a different type)
typedef struct ModelsSuitHooks {
    bool (*on)(void);
    struct SuitDrawn *(*get)(s32 game, s32 kind, const char *name, s32 slot);   // a ManifestGame, its kind (or the model's name)
    const Mat43 *(*body_palette)(const struct SuitDrawn *s, const Mat43 *pal, u32 npal);
    void (*body_begin)(const struct SuitDrawn *s, const struct MeshGpu *body);
    void (*body_end)(void);
    void (*after)(struct SuitDrawn *s, int entity, u32 tick, const u32 *parts, u32 nparts, const Mat43 *pal, u32 npal, const struct RmMtx34 *world,
                  u32 nworld, f32 floor_y, const struct MeshView *v);
    void (*carry)(bool on);   // the glasses follow the head's joint (a pose whose head moves: the select screen's and the portraits'); NULL: no
} ModelsSuitHooks;
void models_set_suit_hooks(const ModelsSuitHooks *h);
// The byte budget of the imported models (GPU bytes; past it the least recently drawn go) and
// whether the character select prefetches (models_prefetch).
void models_set_budget(Models *m, size_t bytes, bool prefetch);
// The quality's shadows (perfgov.h PERF_SHADOWS_*): 0 the shadow maps off (SSB64's own shadows stay), 1 the map at 512, 2 at 1024.
void models_set_shadow_quality(s32 q);
// Fix the render clock (ms) the menus' animations run on (tools); by default SDL's, read in models_frame.
void models_set_clock(Models *m, f64 ms);
// Where a match's fighters take their colour overlays from (a flash, a glow: effects.h app_effects_overlay, the
// presentation's Melee ColAnim): called per fighter drawn with the World drawn; false: none. NULL fn: none.
struct MeshOverlay;
typedef bool (*ModelsOverlayFn)(void *user, const World *w, s32 entity, struct MeshOverlay *out);
void models_set_overlay_source(Models *m, ModelsOverlayFn fn, void *user);
// Where SSB64's fighters take the skeleton model their colour animation shows (the electric shock's: GMColAnim.skeleton_id).
typedef u32 (*ModelsSkeletonFn)(void *user, const World *w, s32 entity);
void models_set_skeleton_source(Models *m, ModelsSkeletonFn fn, void *user);
// Where the results' live winner's box takes its effects from (the match's visual effects, effects.h app_effects_draw_box): called after the box's models are
// drawn with the box camera (view / proj, GL matrices) and its pixel size; the models' viewport and scissor are in place. NULL fn: none.
typedef void (*ModelsEffectsFn)(void *user, const FSession *s, const f32 view[16], const f32 proj[16], u32 w, u32 h);
void models_set_effects_source(Models *m, ModelsEffectsFn fn, void *user);
// A fighter's model offset on the display clock (a Brawl victim's hit shake): added to the fighter's bones in world space.
typedef bool (*ModelsShakeFn)(void *user, const World *w, s32 entity, f32 out[3]);
void models_set_shake_source(Models *m, ModelsShakeFn fn, void *user);
// Once per frame, after importer_pump: upload deliveries until `budget_ms` has gone, then evict least
// recently used models past the byte budget.
// A fighter's (game, kind, costume) or a content stage's models asked for at the current priority, as a match asks: 1 ready (uploaded),
// 0 loading (pump), -1 failed or not there. The shader job's scan (portraitbake --progset) walks a game's content with them.
s32 models_request_fighter(Models *m, s32 game, s32 kind, s32 costume);
void models_bake_forget_stages(Models *m);   // (the scan's: SSB64's and Melee's stages let go between stages)
s32 models_request_stage(Models *m, const SessionContent *c, s32 si);
void models_pump(Models *m, f64 budget_ms);
// The character select's prefetch, once per frame: each joined player's hovered fighter's costume
// (its panel asks for the fighter's other costumes once the cursor rests on it), and once every joined
// player has locked in, the match's fighters and stage (sticky: they finish even if nobody asks again).
void models_prefetch(Models *m, const FSession *s);
// The match's models (its fighters' costumes and its stage), requested now at the top priority: true
// when every one is drawable or failed. *done / *total count them (may be NULL).
bool models_match_ready(Models *m, const FSession *s, u32 *done, u32 *total);
// The requests the match still waits for, as text (empty when none): for the loading watchdog (main.c match_ready).
void models_loading_report(Models *m, const FSession *s, char *rep, size_t repn);

// Stats for the overlay/inspector.
typedef struct ModelsStats {
    u32 fighters, stages, images;
    size_t gpu_bytes;               // every model and image the cache holds
    f32 last_load_ms, total_load_ms;
    u32 draws;
    size_t cache_bytes;             // the asynchronous models (the LRU's), and its budget
    size_t cache_budget;
    u32 pending, uploading, evicted;
    f32 last_ready_ms;              // request -> drawable, the last asynchronous model
    f32 last_upload_ms;             // upload time spent in the last models_pump
    u32 portrait_arrays, portrait_layers;
    size_t portrait_bytes;
} ModelsStats;
ModelsStats models_stats(const Models *m);
// The stage probe for the bumper studio's stage-lit material: the last kill-frame scene's camera, and one face of the match
// stage seen from a point (see models.c).
// The kill-frame camera turned by (yaw, pitch) degrees from its own, for the scenes drawn until it is set back to 0, 0 (the night picture's per-image camera).
void models_kf_cam_offset(f32 yaw, f32 pitch);
bool models_kf_camera(f32 view[16], f32 *fovy, f32 *aspect, f32 ctr[3]);
void models_kf_camera_override(const f32 view[16], f32 fovy, f32 znear, f32 zfar);   // the next samples from this view (NULL: the pair's framing)
bool models_kf_stage_screen(Models *m, const struct FSession *s, const f32 view[16], f32 fovy, f32 aspect, u32 w, u32 h, f32 *k_out);   // as models_stage_screen, in the results, from the last kill-frame scene's World
// The night scenes (app/nightscene.h): World `wd` (a Sim's, bound to the session's match assets) on the session's stage from camera `cam`
// (the stage's units) into the bound target; which 0 everything, 1 the stage alone, 2 the fighters alone.
// The same at the frame's unit scale (the live match's `sc`): the MLG rim lights lay their captures over the drawn frame.
// A stage cycle's wipe (app/stagecycle.h): content stage `si` drawn alone (no fighters) from World `wd` (a Sim bound to that stage's assets),
// from `cam` (that stage's units). False: nothing drew (the stage still loads).
// ... and the session's fighters alone over what is drawn (the stage's meshes, its backgrounds and shadows left out), from `cam`.
bool models_draw_fighters_over(Models *m, const struct FSession *s, const World *prev, f32 alpha, const CameraPersp *cam, f32 aspect, u32 w, u32 h,
                               f32 unit_scale, Vec2 cam_center, Vec2 cam_half);
bool models_draw_stage_world(Models *m, const struct FSession *s, s32 si, const World *wd, const CameraPersp *cam, f32 aspect, u32 w, u32 h, f32 unit_scale);
bool models_draw_scene_world_sc(Models *m, const struct FSession *s, const World *wd, const World *prev, f32 alpha, const CameraPersp *cam, f32 aspect,
                                u32 w, u32 h, s32 which, f32 unit_scale, Vec2 cam_center, Vec2 cam_half);
bool models_draw_scene_world(Models *m, const struct FSession *s, const World *wd, const World *prev, f32 alpha, const CameraPersp *cam, f32 aspect,
                             u32 w, u32 h, s32 which);
// The scene draws' fighters filter (the night wire close-up, app/nightwcu.c): only the fighters of these ports (bit p: port p) and no
// articles; 0 (the default) every one. Presentation only.
void models_set_port_filter(u32 mask);
// The Subspace enemies a fighters-alone draw (models_draw_scene_world which 3) adds: -1 none (the default), -2 every one, else entity `which` alone (the wire
// close-up, app/nightwcu.c, draws an enemy in a hit as it draws a fighter).
void models_set_enemy_filter(s32 which);
// The joints of the next fighter body drawn (the wire close-up's shed): on, then draw, then read the first body's joints' places (the
// draw's world units, the game model's joint order) and parents (-1 a root); 0 when none was drawn. Off by models_joint_capture(false).
#define MODELS_JOINTS_MAX 1024
void models_joint_capture(bool on);
s32 models_joints_captured(f32 (*pos)[3], s16 *parent, s32 max);
// The stage split (the night void, app/nightvoid.c): a draw filter over the stage's own meshes, OFF by default (models_set_stage_split(NULL)).
// MODELS_SPLIT_STAGE hides the background parts (and the wallpaper, and the clear colour goes black), BG draws only them, SOLO only part `solo`.
// A part is background when its game draws it in its background pass (Melee pass 2, Brawl/Smash 4 bg lists, Ultimate far sets, SSB64 layer 0),
// unless the override lists (part ids: set << 20 | part index) say otherwise. While on, the draws list the parts they saw (the picker).
enum { MODELS_SPLIT_OFF, MODELS_SPLIT_STAGE, MODELS_SPLIT_BG, MODELS_SPLIT_SOLO };
#define MODELS_SPLIT_CAT 2048
typedef struct ModelsSplit {
    s32 mode;
    u32 solo;
    const u32 *force_stage, *force_bg;   // the caller's lists (kept by the caller while the split is on)
    u32 nstage, nbg;
    f32 hw;                              // the stage's half width (its collision bounds'), > 0: the geometry class is on (huge or far back = background)
} ModelsSplit;
typedef struct ModelsSplitPart {
    u32 id;
    u8 pass, bg_auto, bg, bg_geom;   // bg_auto: the game's own pass; bg_geom: the geometry class (huge or far behind); bg: with the overrides
    f32 bmin[3], bmax[3];            // the part's bounds in the stage's units (zero: not kept)
} ModelsSplitPart;
void models_set_stage_split(const ModelsSplit *sp);
// The game camera (models_draw_scene_world's) orthographic: no perspective, half_h canonical units of half height (the width by the aspect); 0
// back to the perspective. OFF by default; the night's flat view (app/nightflat.c) sets it around its draw.
void models_set_ortho(f32 half_h);
u32 models_stage_split_parts(ModelsSplitPart *out, u32 cap);
void models_stage_split_reset(void);   // forget the catalog (the next draws refill it)
bool models_stage_key(const SessionContent *c, s32 stage, char *out, size_t n);   // "melee:<name>", "ssb64:<kind>", ...
bool models_kf_sample(Models *m, s32 src, u32 tick, s32 attacker, s32 victim, u32 t, u32 w, u32 h);
// The victory screen's picture (UI_MODEL_MATCH_SHOT) is drawn by this function (the app's matchshot_draw); without one, nothing is.
void models_set_shot_draw(void (*fn)(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h));
// The night victory screen's picture (UI_MODEL_NIGHT_PICTURE) is drawn by this function (the app's nightpic_draw); without one, nothing is.
void models_set_night_draw(void (*fn)(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h));
// The off-screen magnifier's bubbles (UI_MODEL_MAGNIFY, the app's magnify.h).
void models_set_magnify_draw(void (*fn)(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h));
