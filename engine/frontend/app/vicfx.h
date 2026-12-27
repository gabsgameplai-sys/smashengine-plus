// vicfx.h — the victory / select motions' own effects and objects on the select screen's live fighter and in the baked
// portraits (docs/ui/victory_fx.md; FRONTEND §3.19). Presentation only: its own clock and random streams, nothing reaches
// the session, the sim or netplay.
//
// What it plays: the cache's index of each game's motions' events (uisound/vicfxindex.h: effects, props, parts, faces, trails,
// read from the same scripts as the motions' sounds), through the game's own backend (kVicFxBackends): the match's effect
// code driven on a posed skeleton that has no World. Each frame the body is drawn (models.c models_seq_draw calls the hook
// vicfx_install sets; portraitbake calls vicfx_bake_draw), the slot's player:
//   - starts on another fighter, costume or motion: the backend's `change` (what the game ends at a state change; the
//     rest lives on), then a fast-forward from frame 0 to the frame shown, the body posed at each frame
//     (models_bake_begin), firing the events and stepping the effects one 60 Hz frame at a time: a frame shows what the
//     script has spawned by then, deterministic (a bake and the live model's first frame agree);
//   - starts over when the same motion jumps (a loop's wrap, the select track starting it again, a release back to the
//     idle, a scrub: the frame moved further than the clock lets it): everything off (`reset`), the same fast-forward;
//   - goes on otherwise (a track going on with the same motion, a pingpong loop's return): fires the events past the
//     furthest frame reached, steps the effects by the sequence's own clock (BakeSeq.live);
//   - draws them into the viewport and camera the body was drawn with.
// The body's own parts and faces (a part switched, the eyes) are models.c's (the game model's script replay); a backend draws
// the effects, trails and props.
//
// THE BACKEND INTERFACE (one per game; docs/ui/victory_fx.md "The backend interface"):
//   create(kind, costume)   the effect layer (render thread, its GL / GPU context current); NULL: none. A slot keeps it
//                           for its next fighter of the game: reset, then pose names the new kind (load per kind on demand)
//   destroy(self)
//   reset(self)             everything off, its random streams at their start (a replay from frame 0 draws the same)
//   pose(self, pose)        the body's bones now (models_bake_skel's: the model's joint order, the game's units, the yaw
//                           in them); before every fire and step
//   fire(self, ev)          an index row reached (its frame passed): spawn / stop / show / hide what it says
//   change(self)            the motion ended or restarted: what the game ends at a state change
//   step(self, cam)         one 60 Hz frame of the effects' own clock (cam: the camera, for screen-facing emitters)
//   draw(self, cam)         into the current viewport and depth (the effects pass, vfx_gl / vfx_gpu, or meshes for props)
//   live(self)              optional: what is alive (the tests', the log's)
#pragma once
#include "manifest.h"
#include "models.h"
#include "sm_types.h"
#include "vfx_draw.h"
#include "vicfxindex.h"

typedef struct VicFxPose {
    s32 kind, costume;
    ModelsBakeSkel skel;      // the posed body's joints (models.h models_bake_skel)
} VicFxPose;

// The camera the body was drawn with: its GL matrices (column-major), the viewport's size, and the effects' view of them.
typedef struct VicFxCam {
    f32 view[16], proj[16];
    u32 w, h;
    VfxView v;
} VicFxCam;

typedef struct VicFxBackend {
    const char *name;
    void *(*create)(s32 kind, s32 costume);
    void (*destroy)(void *self);
    void (*reset)(void *self);
    void (*pose)(void *self, const VicFxPose *p);
    void (*fire)(void *self, const VicFxEv *ev);
    void (*change)(void *self);
    void (*step)(void *self, const VicFxCam *cam);
    void (*draw)(void *self, const VicFxCam *cam);
    u32 (*live)(void *self);
    // The lock domain (sm_lock.h) its files are read under (a fighter's bank at its first pose, a trail's textures), 0 none. The select
    // screen's frames take it only if it is free (vicfx.c hook_draw): while an importer job holds it the effects skip that frame and
    // catch up on the next, rather than the render thread waiting out the job.
    s32 domain;
} VicFxBackend;

// Per ManifestGame: Melee's filled (vicfx_melee.c), the others NULL until their agents write theirs.
extern const VicFxBackend *const kVicFxBackends[MGAME_COUNT];
extern const VicFxBackend kVicFxMelee;
extern const VicFxBackend kVicFxUlt;   // vicfx_ult.c
extern const VicFxBackend kVicFxBrawl;   // vicfx_brawl.c
// Whether Brawl's fighter `kind` has effects its code keeps on every motion (Lucario's hand aura: brawl_vfx.c lucario_aura_step), so a motion
// with no listed event is still stepped (vicfx_brawl.c)
bool vicfx_brawl_code_fx(s32 kind);

extern const VicFxBackend kVicFxSsb64;   // vicfx_ssb64.c

extern const VicFxBackend kVicFxSm4sh;   // (vicfx_sm4sh.c)

typedef struct VicFx VicFx;
VicFx *vicfx_create(void);
void vicfx_destroy(VicFx *v);   // render thread (the backends free GPU objects)
// The live model's and the pose studio's hook (models_set_fx).
void vicfx_install(VicFx *v, Models *m);
// A bake's still: (game, kind, costume)'s `motion` at `frame` posed by b, its effects simulated from frame 0 (models
// posing each frame at `yaw` degrees) and drawn with view / proj into the current viewport. False: nothing to show.
bool vicfx_bake_draw(VicFx *v, Models *m, s32 game, s32 kind, s32 costume, const char *motion, f32 frame, f32 yaw, const ModelsBake *b,
                     const f32 view[16], const f32 proj[16]);
// The index of `game` read now (extracting it first when the cache lacks it or it is stale: the game must be open).
// 1 read, 0 none (no collector, the game isn't open), -1 failed.
int vicfx_load_index(VicFx *v, s32 game, bool extract);
// Stats of a slot (MODELS_FX_SLOT_STUDIO, a port; -1 the bake's): events fired, effect steps, what is alive.
typedef struct VicFxStats { u32 fired, steps, restarts, live; } VicFxStats;
