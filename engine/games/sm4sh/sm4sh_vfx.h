// sm4sh_vfx.h — Smash 4's effects drawn from the game's own effect banks (sm4sh_ptcl.h) over the shared effects layer
// (engine/fx/vfx.h). Presentation only: nothing here reads or writes sim state beyond the World on display, and the
// sim's bytes are the same with or without it.
//
// What starts an effect (SimEvent.game = SM_GAME_SM4SH):
//   - S4VFX_EV_EFFECT: a command of a fighter's ACMD effect script (Graphic_Effect, External_Graphic, EFFECT_FOLLOW_FLIP,
//     ...), derived by sm4sh_vfx_derive from the fighter's motion and frame on the World after each step: the scripts are
//     the fighter's script/animcmd/body/effect.bin, read here, never part of the match's assets;
//   - the same event for what the game's code asks without a script: the jump's smoke and the midair jump's ring;
//   - the house's derived events (vfx_house.h VFXH_EV_*, redirected here): a hit's spark by element, a shield hit, the
//     KO blast.
// The stage's own effects (claim sm4sh.stage.ambient-sets): the stage's effect bank (stage/<kind>/<Name>/effect) and its effect_locator.xmb
// say where the stage module places each emitter set (a fixed place in the stage's world, or a bone of a model folder, followed on the
// stage's clock). The sets that run by themselves are started with the stage and kept going (an endless set once; a finite one again
// when it ends): the locators of an `always_` set and the type 1 locators, section 00 of a multi-section stage only. What the stage
// code starts by an event (the other `unique_` sets: hazards, impacts, weather) is not played: research/sm4sh/omega_backgrounds.md.
// An effect id names an entry of a bank's effect table (sm4sh_efc.h): the common bank's or the fighter's own. The entry's
// emitter set is played at the joint the command names; an entry that is a model (the dust rings, the shock waves) is
// not drawn yet (research/sm4sh/effects.md).
#pragma once
#include "sm4sh_ptcl.h"
#include "vfx.h"
#include "vfx_house.h"

typedef struct Sm4shVfx Sm4shVfx;
struct Sm4shFs;

typedef struct Sm4shVfxSetup {
    const char *fighters[8];   // the match's Smash 4 fighters' folder names ("mario"): their banks and scripts are loaded ahead
    u32 nfighters;
    const char *stage;         // the match's Smash 4 stage folder ("end/XEmblem", "Midgar_f"): its effect bank's ambient sets play (below); NULL: none
    u32 cpu_ports;             // bit p: port p is a CPU player (its effects in the player's colour are a CPU's grey: Duck Hunt's reticle)
    s32 port_costume[8];       // each port's select-screen costume slot: the effects drawn in the fighter's colour (R.O.B.'s Arm Rotor blur)
} Sm4shVfxSetup;

typedef struct Sm4shVfxStats {
    u32 requests, started, no_set, model_only, unknown_bank, cancelled, live, peak_particles;
    u32 models, model_fail;    // entries' models started; model folders that did not import
    u32 stage_sets;            // the stage's ambient locators this match plays
    u32 stage_drawing;         // the stage's own emitters with a live particle at the last step, and the most so far (the game's instanced draws)
    u32 stage_drawing_peak;
} Sm4shVfxStats;

enum { S4VFX_EV_EFFECT = 0x7E60, S4VFX_EV_STAGE = 0x7E61, S4VFX_EV_COMMON = 0x7E62, S4VFX_EV_CODE = 0x7E63 };   // CODE: the status code's
// requests (the sim's S4_EV_CODE_FX, emitted by the MSC's sys 0x1C natives: sm4sh_msc_fx.h has its args)   // COMMON (the game's code: the star KO's twinkle): args the common entry, pos xyz, size   // STAGE args: the ambient locator's index   // args: verb, effect id, joint, pos xyz, rot xyz (degrees), size, flags, random pos xyz, random rot xyz

// NULL when the game's data isn't open (sm4sh_open) or has no common bank.
Sm4shVfx *sm4sh_vfx_create(const Sm4shVfxSetup *st, const VfxGpu *gpu);
VfxGame sm4sh_vfx_game(Sm4shVfx *v);
Sm4shVfxStats sm4sh_vfx_stats(const Sm4shVfx *v);
// Sets Smash 4's part of a house setup: which derived events this adapter plays itself.
void sm4sh_vfx_house_setup(VfxHouseSetup *hs);
// VfxHouseSetup.hit_rot for Smash 4 attackers: the hit set's frame from the hitbox angle and the attacker's facing (claim sm4sh.fx.hit-dir).
bool sm4sh_vfx_hit_rot(const World *w, const HitEvent *he, const Entity *atk, const Entity *vic, Vec3 contact, Vec2 launch, f32 out[3]);
// After each step of session tick `tick` (the World right after it), before vfx_step_end; and after a snapshot load.
void sm4sh_vfx_derive(Sm4shVfx *v, Vfx *vfx, const World *w, u64 tick);
void sm4sh_vfx_loaded(Sm4shVfx *v, const World *w, u64 next_tick);
// Which ports are CPU players (bit p): a shield bubble is tinted by its player's port colour, a CPU's is not (claim sm4sh.fx.shield-tint).
void sm4sh_vfx_set_players(Sm4shVfx *v, u32 cpu_ports);
// Logging (tests, research): every request as one line on `f` (NULL: off).
void sm4sh_vfx_set_log(Sm4shVfx *v, void *file);
// A census sink (tools): sm4sh_vfx_derive hands each derived request to `fn` (with the entry's emitter set and model names, empty when
// the entry has none) instead of the effects layer, which may then be NULL.
typedef void (*Sm4shVfxSink)(void *user, const SimEvent *ev, const char *set, const char *model);
void sm4sh_vfx_set_sink(Sm4shVfx *v, Sm4shVfxSink fn, void *user);
// The FX sweep (tools/sm4/s4fxsweep.py, sm4shsim_fx --fx-sweep): an observer sees each derived request as a sink would while the
// effects layer still plays it, and sm4sh_vfx_live lists the live instances (diagnostics; nothing here changes what plays).
void sm4sh_vfx_set_observer(Sm4shVfx *v, Sm4shVfxSink fn, void *user);
// A sim event (the match's SimEventSink) into the effects layer as the app's session hands it over (vfx_event), seen by the observer
// first when it is a request (S4VFX_EV_CODE): the tools' path (sm4shsim_fx).
void sm4sh_vfx_sim_event(Sm4shVfx *v, Vfx *vfx, const World *w, const SimEvent *ev);
typedef struct Sm4shVfxLive {
    s32 ent, joint;
    u32 id, flags;                 // the effect id (a house event's: the common entry it played); S4VFX_FL_*
    u32 ev_tick, ev_seq, ev_kind;  // the event that started it (S4VFX_EV_EFFECT, a house VFXH_EV_*, S4VFX_EV_STAGE)
    bool follow, fading, stage;
    bool joint_ok;                 // its joint is a bone of the owner's model (false: it stands on the owner's root)
    u32 particles, drawing;        // live particles, emitters with one (s4ptcl_stats)
    u32 verts, verts_in;           // what a draw of it alone adds to a list with `view`, and how many of those are inside the view (its model's
                                   // shown vertices included)
    bool model;                    // its entry's model is playing
    f32 origin[3], lo[3], hi[3];   // the set's place now, its particles' bounds (lo > hi: none)
} Sm4shVfxLive;
u32 sm4sh_vfx_live(Sm4shVfx *v, const World *w, const VfxView *view, Sm4shVfxLive *out, u32 max);

// --- a puppet: a posed body with no World (the select screen's live model, the baked portraits: app/vicfx_sm4sh.c) ----------
// The effect scripts' commands as the match parses them (sm4sh_vfx_cmd_parse), played on a posed skeleton by the same code
// the match's requests take (the random offsets, the banks, the joint frames, the follow and the end with the motion, the sword
// trails). The puppet stands where the match puts a fighter facing right (+1): its model turned and scaled by the root
// sm4sh_pose_root gives it (the model's z along +x, its fighter_param size), so the facing frame and the offsets are the game's;
// sm4sh_vfx_puppet_frame is that root, for the camera to undo. Colour overlays are left to the body's draw.
enum { S4VFX_VERB_PLACE, S4VFX_VERB_FOLLOW, S4VFX_VERB_OFF_KIND, S4VFX_VERB_TRAIL, S4VFX_VERB_TRAIL_OFF, S4VFX_VERB_OVERLAY,
       S4VFX_VERB_OVERLAY_OFF };
// A request event's args[0]: the verb, and in its top byte the EF_FLIP axis of a *_FLIP request made facing left (Sm4shVfxCmd.mirror);
// bit 23 the request's S4VFX_FL_COLOR0, bit 22 its S4VFX_FL_TINT, bits 21 / 20 two of sm4sh_vfx.c's own row flags (FL_ART_SCALE, FL_TILL_LAND)
// (args[10]'s flags hold 16 bits, all taken)
#define S4VFX_VERB(a0) ((a0) & 0xFFFFFu)
#define S4VFX_A0_ART_SCALE 0x200000u
#define S4VFX_A0_TILL_LAND 0x100000u
#define S4VFX_A0_COLOR0 0x800000u
#define S4VFX_A0_TINT 0x400000u
#define S4VFX_MIRROR(a0) ((a0) >> 24)
enum { S4VFX_FL_TERMINATE = 1, S4VFX_FL_JOINT_FRAME = 2, S4VFX_FL_COLOR = 4, S4VFX_FL_NO_STOP = 8,   // NO_STOP: runs through its fighter's hitlag
       S4VFX_FL_OFF_KILL = 0x10,     // (VERB_OFF_KIND: end the kind's instances at once, not by a fade)
       S4VFX_FL_DETACH = 0x20,       // (VERB_OFF_KIND: EFFECT_DETACH_KIND, let go of the owner instead)
       S4VFX_FL_BY_FLAG = 0x40,      // (VERB_OFF_KIND: EFFECT_OFF(0x4000, kill), every Terminate instance of the owner, any id)
       S4VFX_FL_ALPHA = 0x80,        // (a *_ALPHA request: its alpha, 0 .. 255, in the colour's first slot; claim sm4sh.fx.alpha)
       S4VFX_FL_COLOR0 = 0x10000,
       S4VFX_FL_TINT = 0x20000 };    // (Sm4shVfxCmd only, the event's args[0] bit 22: the colour tints the entry's model too, Cloud's Cross Slash strokes)  // (Sm4shVfxCmd only, the event's args[0] bit 23: the colour multiplies the emitters' colour 0 alone, Bayonetta's
                                     // weave circle, claim sm4sh.bayonetta.weave-fx-color)
typedef struct Sm4shVfxCmd {
    u32 verb, id, id_left, flags;   // S4VFX_VERB_*; the effect id (facing left: id_left); S4VFX_FL_*
    s32 joint;                      // the joint number (model.jtb: 1..31 standard, 1000.. the fighter's own)
    f32 pos[3], rot[3], size, rnd_pos[3], rnd_rot[3], color[3];   // rot in degrees; an overlay's alpha in size, its light's source in pos[0..1]
    s32 joint2;                     // a trail's second point (its first: joint, pos; the second's offset in rot)
    u32 id2, len;                   // a trail's second texture and its length in frames; an overlay change's frames
    f32 rate;                       // its playback speed (LAST_EFFECT_SET_RATE after it; 0: 1)
    u32 mirror;                     // a *_FLIP command's EF_FLIP axis (1 YZ, 2 ZX, 3 XY; 0 none): the effect's turn facing left (claim sm4sh.fx.flip-axis)
    u32 glint;                      // a trail's glint: the effect it plays on glint_joint while it lasts (0: none; claim sm4sh.fx.trail-glint)
    s32 glint_joint;
    f32 glint_pos[3], glint_rot[3], glint_size;
} Sm4shVfxCmd;
// One SOP_GAME op (args: class, opcode, target, params) as a request; false: not an effect command this adapter plays.
bool sm4sh_vfx_cmd_parse(const u32 *args, u32 nargs, Sm4shVfxCmd *out);
typedef struct Sm4shVfxPuppet {
    const char *fighter;            // its folder ("mario"): its bank and its joint numbers (model.jtb)
    const Mat43 *bone;              // the posed bones in the model's own space (no yaw: the model facing +z)
    const char (*bone_name)[64];    // their names (the joint numbers name costume 0's VBN joints: matched by name)
    u32 nbones;
} Sm4shVfxPuppet;
// The body now (before every command and step). A puppet's adapter is made with no fighters in its setup.
void sm4sh_vfx_puppet(Sm4shVfx *v, const Sm4shVfxPuppet *p);
void sm4sh_vfx_puppet_cmd(Sm4shVfx *v, const Sm4shVfxCmd *c);
void sm4sh_vfx_puppet_change(Sm4shVfx *v);   // the motion changed: what ends with it ends (Terminate follow effects, trails)
void sm4sh_vfx_puppet_reset(Sm4shVfx *v);    // everything off, the seeds at their start
void sm4sh_vfx_puppet_step(Sm4shVfx *v);     // one 60 Hz frame
void sm4sh_vfx_puppet_draw(Sm4shVfx *v, const VfxView *view, VfxDrawList *dl);
// Where joint number `joint` of the puppet is (false: not a joint of it; out the origin then). Tests, diagnostics.
bool sm4sh_vfx_puppet_joint(Sm4shVfx *v, s32 joint, f32 out[3]);
// The puppet's root (column-major 4x4): its frame from the model's space.
void sm4sh_vfx_puppet_frame(const Sm4shVfx *v, f32 out[16]);

// --- one bank replayed (the asset browser, tests) ---------------------------------------------------------------------------
// A bank's emitter sets played alone at the origin, by frame: the same frame is the same picture however it was reached
// (the replay restarts from the set's own seed and steps to the frame).
typedef struct Sm4shFxReplay Sm4shFxReplay;
// `ptcl_path` under data/ ("effect/common/common.010d0000.ptcl"). NULL when it isn't a bank.
Sm4shFxReplay *sm4sh_fx_replay_open(struct Sm4shFs *fs, const char *ptcl_path, const VfxGpu *gpu);
void sm4sh_fx_replay_close(Sm4shFxReplay *r);
const S4Eft *sm4sh_fx_replay_bank(const Sm4shFxReplay *r);
// The set's length in frames (until nothing is left, at most `cap`) and the most particles alive at once (optional).
u32 sm4sh_fx_replay_length(Sm4shFxReplay *r, u32 set, u32 cap, u32 *peak, u32 *peak_frame);
// Draw `set` as it is `frame` frames after it started; `model` (column-major 4x4, may be NULL) places it. Returns the
// particles alive.
u32 sm4sh_fx_replay_draw(Sm4shFxReplay *r, u32 set, u32 frame, const f32 *model, const VfxView *view, VfxDrawList *dl);
