// studio.h — the skin studio (FRONTEND §3.18 "Skin studio"): a developer tool inside the app for painting the
// fighters' texture labels (data/skins/<game>/<fighter>.toml) and editing the themes' [[costume]] rules, with a
// live preview. The studio itself (skinstudio.cpp, Dear ImGui) is game-neutral: it works on a StudioModel (a
// render model kept on the CPU, its draws' names, the fighter's labels read in full) through a StudioBackend.
// Ultimate's is studio_ult.c; Brawl's, Smash 4's, Melee's and SSB64's studio_games.c. Presentation tooling only: nothing here reaches
// the sim, the session or netplay.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "mesh.h"
#include "rmodel.h"
#include "skinedit.h"

struct Models;
struct FSession;
struct Importer;
struct Manifest;
struct PadFrame;

typedef struct StudioCostume {
    char label[64];                // "c03"
    s32 slot;                      // the costume folder's number
} StudioCostume;

// A loaded fighter costume. The backend fills it on a worker thread (load); the studio uploads it on the main one.
typedef struct StudioModel {
    char fighter[32];
    StudioCostume costume;
    const RmModel *rm;             // kept with its textures while loaded
    const char *const *texname;    // [rm->nt] each texture's name (the labels' key)
    const char **draw_mesh, **draw_mat;   // [rm->nd] the mesh and material each draw belongs to (NULL: none drawn)
    const u8 *draw_skip;           // [rm->nd] 1: not labelled (a shadow; NULL: the draws without a mesh name)
    const char *const *draw_flat;  // [rm->nd] a flat draw's key (skinbuild.h: its colour from a constant or its vertex
                                   // colours, the labels' one-texel map of that name), NULL: none (NULL array: none)
    const u8 *skin_draw_region;    // [rm->nd] the recolour's flat draws' regions (NULL: none)
    SkLabels *labels;              // the fighter's labels, islands and clusters included (NULL: none)
    // the costume's recolour (the theme editor's preview): region maps per model texture, its colour per region
    const SkLabels *skin_lab;      // the regions (NULL: no recolour)
    u32 nskin;
    const s32 *skin_tex;           // [nskin] model texture
    const SkTexMap *skin_map;      // [nskin] its map (ids only)
    const f32 (*skin_mean)[3];
    const u32 *skin_count;
    Vec3 bmin, bmax;               // rest bounds (framing)
    s32 nmotions, wait_motion;
    void *game;                    // the backend's
} StudioModel;

typedef struct StudioBackend {
    const char *game;              // the overrides' folder ("ultimate")
    const char *label;             // "Ultimate"
    s32 lock_domain;               // the importer's lock for its data (importer.h)
    bool (*available)(void);
    // The fighters (folder names) and a display name for one.
    s32 (*fighters)(char (*names)[32], s32 max);
    const char *(*display)(const struct Manifest *mf, const char *fighter, char *buf, size_t n);
    s32 (*costumes)(const char *fighter, StudioCostume *out, s32 max);
    // Load: any thread, the lock held. The fighter's labels are built when the cache has none for its overrides
    // as they are now (a save reloads: the labels rebuilt with the new file).
    bool (*load)(const char *fighter, const StudioCostume *c, StudioModel *out, char *err, size_t errlen);
    void (*unload)(StudioModel *m);
    // Motions: a name for each; whether one's data is loaded, loading it (main thread, the lock held).
    const char *(*motion_name)(StudioModel *m, s32 motion, char *buf, size_t n);
    bool (*motion_ready)(StudioModel *m, s32 motion);
    void (*motion_warm)(StudioModel *m, s32 motion);
    f32 (*motion_length)(StudioModel *m, s32 motion);
    // The palette (pal[maxpal], *npal) and the parts shown (parts[] holds a part per mesh) at a motion frame. STUDIO_MOTION_REST:
    // the model's rest (bind) pose, no motion (the shirt sheets' T-pose).
    bool (*pose)(StudioModel *m, s32 motion, f32 frame, struct Mat43 *pal, u32 maxpal, u32 *npal, u32 *parts, u32 *nparts);
    void (*light)(MeshView *v);
    // The theme preview grid: a fighter (an official costume) from the app's model cache, framed in a pixel rect
    // of the bound target, recoloured by the cache's costume rules. False while it loads.
    bool (*draw_cached)(struct Models *mc, const char *fighter, s32 costume, f32 t, f32 rot_y, s32 px, s32 py, s32 pw, s32 ph);
    void (*forget_cached)(struct Models *mc, const char *fighter);
    // The skeleton (the suits: suit.h; NULL: not given). The joints by name in the game model's order (the game's bone names;
    // Melee's and SSB64's nameless ones "joint<N>") with their parents (-1 a root);
    // a palette slot's joints with their weights, heaviest first (at most max); the last pose's joint world matrices.
    s32 (*bones)(StudioModel *m, char (*name)[32], s16 *parent, s32 max);
    s32 (*slot_joints)(StudioModel *m, u32 slot, u16 *joint, f32 *weight, s32 max);
    const struct RmMtx34 *(*pose_joints)(StudioModel *m, u32 *njoints);
    // The joints' names from the game's own tables where its bones have none (the decal boxes' projection, suit.h suit_decal_joints):
    // Melee's parts table (FtPart: "HipN", "LShoulderJA", "NeckN", ...), "joint<N>" for the joints it doesn't name. NULL: bones' names.
    s32 (*part_names)(StudioModel *m, char (*name)[32], s32 max);
} StudioBackend;

#define STUDIO_MOTION_REST 0x7FFF
const StudioBackend *studio_ult_backend(void);
// The games labelled through skinbuild.h (studio_games.c): Brawl, Smash 4, Melee, SSB64.
const StudioBackend *studio_brawl_backend(void);
const StudioBackend *studio_sm4sh_backend(void);
const StudioBackend *studio_melee_backend(void);
const StudioBackend *studio_ssb64_backend(void);
// Every backend, in the studio's game menu order (Ultimate first); returns the count.
s32 studio_backends(const StudioBackend **out, s32 max);

// --- the studio (skinstudio.cpp) --------------------------------------------------------------------------------
typedef struct StudioArgs {
    const char *game;              // --studio-game ultimate|brawl|sm4sh|melee|ssb64 (the backend's game folder)
    const char *fighter;           // --studio-fighter
    s32 costume;                   // --studio-costume (-1: 0)
    const char *tab;               // --studio-tab paint|theme|review
    const char *texture;           // --studio-texture N|name: the UV view's texture
    const char *select;            // --studio-select ISLAND[:CLUSTER] on that texture (the profile panel shows it)
    const char *motion;            // --studio-motion
    const char *theme;             // --studio-theme DIR: open this theme folder
    const char *grid;              // --studio-grid a,b,c: the preview grid's fighters
    const char *assign;            // --studio-assign LABEL: give the selection that label (scripted runs)
    bool save;                     // --studio-save: then save the overrides and relabel (scripted runs)
    f32 yaw;                       // --studio-yaw DEG
    bool yaw_given;                // ...was given (else the eyeline tab's view faces the fighter's face)
    bool hue_cycle;                // --studio-hue-cycle
    f32 frame;                     // --studio-frame F: the motion's frame
    const char *zoom;              // --studio-zoom head: the eyeline tab's camera on the head (follows it)
    const char *eyeline_auto;      // --eyeline-auto GAME|all: detect every fighter's eyeline anchor, write data/anchors/<game>.toml, then the contact sheet
    const char *eyeline_sheet;     // --eyeline-sheet GAME|all: only the contact sheet, from the anchors file (--studio-grid a,b,c: just those)
    const char *eyeline_xfer;      // --eye-xfer SRC:DST (sm4sh:ultimate): SRC's glasses carried onto DST's skeletons through world space, written to
                                   // <--eyeline-out>/<DST>_xfer.toml (data/anchors/README.md "Carried from another game")
    const char *eyeline_out;       // --eyeline-out DIR: the contact sheets' folder (default: the working directory)
    const char *eyeline_dir;       // --eyeline-dir DIR: the anchors folder (default: data/anchors beside data/skins)
    const char *suit_auto;         // --suit-auto GAME|all: every fighter's suit regions into data/suits/<game>.toml, then the contact sheet
    const char *suit_sheet;        // --suit-sheet GAME|all: only the contact sheet, from the regions file (--studio-grid a,b,c: just those)
    const char *suit_set;          // --suit-set NAME: the details set drawn (data/suits/sets.toml; default "plain")
    const char *suit_dir;          // --suit-dir DIR: the suits folder (default: data/suits beside data/skins); the sheets go to --eyeline-out
    const char *suit_shirt;        // --shirt [--shirt-theme DIR|NAME]: the suit sheets as the WEEB TRASH tee (the theme's shirt prop and wide rule; default
                                   // the sample theme weeb_trash): each unique model in the T-pose, the match's idle and the select screen's, and the print's close-up
    const char *decal_boxes;       // --decal-boxes DIR (with --suit-sheet GAME|all): each fighter's bind pose plain, front and back, orthographic, into
                                   // DIR/<game>/<fighter>_{front,back}.png with the projection in <fighter>.json (data/suits/README.md "Decal boxes")
    const char *prop_theme;        // --prop-studio [--prop-theme glasses|shirt|suit]: the prop studio (the skin studio's "props" tab, FRONTEND §3.18
                                   // "The prop studio"): the sunglasses (MLG, DOWNWARD SPIRAL) or the WEEB TRASH decal tee corrected per fighter
    const char *prop_art;          // --prop-art DIR: the shirt's pictures' folder (art.toml, faces.toml; default the WEEB TRASH theme's media)
} StudioArgs;

typedef struct StudioEnv {
    struct Models *models;
    struct Importer *imp;          // NULL: everything synchronous (screenshots)
    const struct Manifest *manifest;
    const char *themes_user_dir;   // the user's themes folder
    const char *themes_sample_dir;
    bool synchronous;
} StudioEnv;

// Open (args may be NULL) and close; whether it's open; its frame, inside the app's ImGui frame (after
// NewFrame, before Render). The studio sets the model cache's costume rules while open (the app then leaves
// them alone).
void skinstudio_open(const StudioEnv *env, const StudioArgs *args);
void skinstudio_close(void);
bool skinstudio_is_open(void);
void skinstudio_frame(void);
// Whether it has frames still to draw before a screenshot shows what it was asked for (loads, the grid).
bool skinstudio_busy(void);
// Before the frame begins (main.c render): the eyeline batch's loads, detections and contact-sheet tiles (they read the GPU back).
void skinstudio_pre_frame(void);
// At exit, GL still current: a running load waited for, the model and targets freed.
void skinstudio_shutdown(void);

// --- the portrait studio (portraitstudio.cpp; FRONTEND §3.13 "Portrait crops") ------------------------------------
// The character select's portrait crops (import/portraitparams.h): each fighter's full-body render with its found and
// adjusted crop, the cell as the grid draws it, the game's roster under the current globals; edits data/css/portraits.toml.
typedef struct PortraitStudioArgs {
    const char *game;              // --studio-game melee|brawl|sm4sh|ultimate
    const char *fighter;           // --studio-fighter: a canonical id ("kirby") or a display name
    s32 costume;                   // --studio-costume
} PortraitStudioArgs;

typedef struct PortraitStudioEnv {
    struct Models *models;         // its layers are reset on a save (the select screen picks the new crops up)
    struct Importer *imp;          // the games' locks (NULL: none)
    const struct SessionContent *content;   // the roster (fighters per game, their ids)
    const char *path;              // the parameters file: read at open, written by a save
} PortraitStudioEnv;

void portraitstudio_open(const PortraitStudioEnv *env, const PortraitStudioArgs *args);

// --- the pose studio (posestudio.cpp; FRONTEND §3.13 "The pose studio") ---------------------------------------------------
// The baked portraits' poses, cameras and the select screen's live-fighter sequence (import/bakeseq.h) hand-picked per
// fighter: the animations browsed and scrubbed, the camera orbited, the cell and the player's hexagon previewed as the
// select screen shows them (hover, press, the spin), a fighter re-baked; edits data/css/portrait_bake.toml.
typedef struct PoseStudioArgs {
    const char *game;              // --studio-game ssb64|melee|brawl|sm4sh|ultimate
    const char *fighter;           // --studio-fighter: a canonical id or a display name
    s32 costume;                   // --studio-costume
    const char *motion;            // --studio-motion: the animation browsed (the view shows it)
    f32 frame;                     // --studio-frame: its frame
    const char *view;              // --studio-view still|browse|sequence: what the 3D view shows
} PoseStudioArgs;

typedef struct PoseStudioEnv {
    struct Models *models;
    struct Importer *imp;
    const struct SessionContent *content;
    const char *path;              // the parameters file: read at open, written by a save
    // A content of `games` (ManifestGame bits) in a layout (SESSION_CONTENT_CSS_POSTER / _TRAIN / _PROFILE or 0: the hex lattice), for the
    // select screen tab's "loaded games" and layout (every layout with any set of games); false when none of them is open. NULL: not offered.
    bool (*content_for)(void *user, u32 games, u32 layout, struct SessionContent *out);
    // This machine's controllers this tick (n PadFrames, one per local player; the layout lab drives its select screen with them). NULL: none.
    void (*pads)(void *user, struct PadFrame *out, s32 n);
    void *user;
} PoseStudioEnv;

void posestudio_open(const PoseStudioEnv *env, const PoseStudioArgs *args);
void posestudio_close(void);
bool posestudio_is_open(void);
void posestudio_frame(void);
void posestudio_pre_frame(void);   // before the frame begins: the work that reads the GPU back (a mid-frame readback presents the window half drawn)
bool posestudio_busy(void);        // models, bakes and a re-bake still to arrive (screenshots wait for them)
void posestudio_shutdown(void);
// The session the models resolve costumes against while the studio is open (no session of the app's: --pose-studio):
// its own, on the app's content. NULL closed.
const struct FSession *posestudio_models_session(void);
// --- the look studio (lookstudio.cpp; FRONTEND §3.13 "The look studio") -----------------------------------------------
// The select screen's post-processing and the portraits' light in one place (css/look.h): stage 1 lines up the original
// twelve of every game over the background, stage 2 is the select screen itself with only those twelve, at the full
// roster's cell size; every look key live, a loupe, undo / redo, A/B against the file; edits data/css/look.toml.
typedef struct LookStudioArgs {
    const char *view;              // --studio-view lineup|select: the stage it opens on
    const char *game;              // --studio-game G and
    const char *fighter;           // --studio-fighter ID: P1's cursor on that cell (the select stage; screenshots)
} LookStudioArgs;

// Stage 3 (in-match): the app runs a local session of the studio's on a game's reference stage (main.c): start (up to
// four content cells of one game; any match before stops), stop, and its phase (SESSION_*, -1 none).
typedef struct LookStudioMatch {
    void *user;
    bool (*start)(void *user, s32 game, const s32 *cells, s32 n);
    void (*stop)(void *user);
    s32 (*phase)(void *user);
    void (*set_rect)(void *user, s32 x, s32 y, s32 w, s32 h);   // its area in the frame (GL px, y up; w 0: the window)
} LookStudioMatch;

typedef struct LookStudioEnv {
    struct Models *models;
    const struct SessionContent *content;   // the roster (copied and filtered to the twelve)
    const char *path;              // the look file: read at open, written by a save
    s32 *portrait_light;           // the settings' portrait light (bakeport.h BAKE_LIGHT_*), switched live (not saved)
    LookStudioMatch match;
} LookStudioEnv;

void lookstudio_open(const LookStudioEnv *env, const LookStudioArgs *args);
void lookstudio_close(void);
bool lookstudio_is_open(void);
void lookstudio_frame(void);
bool lookstudio_busy(void);        // portraits still to arrive (screenshots wait for them)
void lookstudio_shutdown(void);

// --- the bumper studio (bumperstudio.cpp; FRONTEND §3.10 "The victory screen") ----------------------------------------
// The victory studio: a quick match plays in the window's top left (the app's local session: pick the game, the stage, up to four
// fighters, each port a CPU or a pad), its ending is kept by itself (a snapshot a second before the deciding KO and every pad from there to
// the results), and PLAY ENDING plays that last second, the match -> victory transition and the victory screen full window, as a real
// match does (the transition's and the victory screen's day or night from the studio's toggle). The kill-frame samples are gone.
typedef struct BumperVsSetup {
    s32 game;               // ManifestGame
    s32 cells[4];           // content cells, n of them (port order)
    s32 n;
    u8 cpu;                 // bit per port: a CPU (else the pads in play, in order)
    s32 level;              // the CPUs' level (CSS_CPU_LEVEL_MIN..MAX)
    s32 stocks;             // 0: the session's default
    s32 stage;              // a content stage, -1 the game's reference stage
    bool night;
    bool fast;              // every port a CPU: the match simulated unpaced and unseen until it's decided (its ending kept as usual)
} BumperVsSetup;
typedef struct BumperVsStatus {
    bool on, recording, clip, ending, parked, night;
    bool pending;           // a saved ending's match loading: it plays when ready
    bool replaying;         // PLAY is replaying the match fast (the screenshots taken again), replay_left ticks to go
    u32 replay_left;
    bool choosing;          // ...its first pass, choosing the screenshots' frames (the second takes them)
    s32 phase;              // SessionPhase, -1 none
    s32 winner;             // port, -1 none yet
    u32 clip_ticks;
    u64 tick, decided;
    bool simulating;        // the fast match is being simulated (unpaced, unseen): tick is where it is
} BumperVsStatus;
// A saved ending (main.c vs_save / vs_play_file), <cache>/victory_matches/*.smvs: this header, the MatchDesc (desc_size bytes), the snapshot
// (state_size bytes), then n x SESSION_MAX_PLAYERS PadFrames. It plays again only on the build that wrote it (build, state_size) and with the
// match's game data open: playing it starts a hidden match on its descriptor, which loads the assets and models, then loads the snapshot.
#define BUMPER_VS_MAGIC 0x53564D53u   // "SMVS"
#define BUMPER_VS_VERSION 2u   // 2: the snapshot is the match's first tick, the pads all of it (1: from a second before the end; still read)
enum { BUMPER_FROM_LAST_SECOND, BUMPER_FROM_TRANSITION, BUMPER_FROM_VICTORY };   // where PLAY starts (after the fast replay from the match's start)
typedef struct BumperVsFileHead {
    u32 magic, version, state_size, desc_size;
    u64 build;          // NETPLAY_BUILD_ID
    u64 t0, decided;    // the snapshot's st.tick (the match's first), the decision's
    u32 n;              // the pads kept
    s32 winner, game;
    u8 night, _pad[3];
    char label[96];     // "Mario beats Fox · Melee · Final Destination"
    char when[24];      // "2026-11-19 14:03"
} BumperVsFileHead;
typedef struct BumperStudioMatch {
    void *user;
    bool (*start)(void *user, const BumperVsSetup *v);              // a new match (the last one, and its ending, dropped)
    void (*stop)(void *user);
    const struct FSession *(*session)(void *user);                  // NULL: none
    void (*set_rect)(void *user, s32 x, s32 y, s32 w, s32 h);      // the match's area (GL px, origin bottom left; w 0: the window)
    bool (*ending)(void *user, bool play);                          // play the kept ending full window / back to the studio
    void (*set_night)(void *user, bool night);
    void (*status)(void *user, BumperVsStatus *out);
    bool (*save)(void *user, char *path, size_t n);                 // the kept ending into a new file (its path out); false: none / unwritable
    bool (*play_file)(void *user, const char *path, char *err, size_t errlen);   // a saved ending: loads its match, then plays it
    void (*set_from)(void *user, s32 from);                         // BUMPER_FROM_*
} BumperStudioMatch;
typedef struct BumperStudioEnv {
    struct Models *models;
    const struct SessionContent *content;
    const char *data_dir;
    BumperStudioMatch match;
    struct AppAudio *audio;   // plays the beat editor's song (nightbeat_ui.cpp); NULL: no playback
} BumperStudioEnv;
void bumperstudio_open(const BumperStudioEnv *env, const char *game);
bool bumperstudio_is_open(void);
void bumperstudio_frame(void);
bool bumperstudio_busy(void);
void bumperstudio_drop(const char *path);   // a file dropped on the window: into the night pool (nightpool.h), an image or a jingle
void bumperstudio_pre_frame(void);   // (before the frame begins: nothing now)
void bumperstudio_shutdown(void);

// --- the silhouette lab (silab.cpp) -----------------------------------------------------------------------------------
// A floating window over whatever is up (--silhouette-lab, or the victory studio's button): random fighters of any game posed on random
// attack / launched motions, each pose's silhouette rated on an "action silhouette" score (the attacker's axis-aligned limbs, the
// victim's flung-out body). pre_frame does the sampling (it reads the GPU back). An experiment.
void silab_open(struct Models *models, const struct SessionContent *content);
bool silab_is_open(void);
void silab_frame(void);
void silab_pre_frame(void);
bool silab_busy(void);
void silab_shutdown(void);

void portraitstudio_close(void);
bool portraitstudio_is_open(void);
void portraitstudio_frame(void);
bool portraitstudio_busy(void);    // loads still to arrive (screenshots wait for them)
void portraitstudio_shutdown(void);

// --- the art studio (artstudio.cpp) -----------------------------------------------------------------------------------
// Where the face is in each Ultimate fighter's official render (import/artfaces.h; data/themes/launch_day/faces.toml), with an offset and a
// zoom, shown in cells of the poster select's shapes as the renderer draws them (the same window math); edits the faces file.
typedef struct ArtStudioArgs {
    const char *fighter;           // --studio-fighter: a canonical id ("kirby") or a display name
    s32 costume;                   // --studio-costume
} ArtStudioArgs;

typedef struct ArtStudioEnv {
    struct Models *models;         // the renders (UI_IMG_ULT_RENDER)
    const struct SessionContent *content;   // the roster (the Ultimate fighters, their ids)
    struct ArtFaces *faces;        // the app's table, edited in place (the poster select follows live)
    struct ArtMasks *masks;        // the painted masks, likewise (saved beside the faces file: masks/<id>.pgm)
    const char *path;              // the faces file: written by a save
} ArtStudioEnv;

void artstudio_open(const ArtStudioEnv *env, const ArtStudioArgs *args);
void artstudio_close(void);
bool artstudio_is_open(void);
void artstudio_frame(void);
bool artstudio_busy(void);         // renders still to arrive (screenshots wait for them)
void artstudio_shutdown(void);
