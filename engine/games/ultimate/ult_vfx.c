// ult_vfx.c — see ult_vfx.h. Render-side (library ultimaterender).
//
// What the package says about an emitter (ult_eff.h; tier 4, our reading of the records; research/ultimate/claims.toml
// ult.eff.emitter): the record's fields used here, offsets from the record start:
//   0x60..0x70  key counts: color0, alpha0, color1, alpha1, scale
//   0x3C0 / 0x440 / 0x4C0 / 0x540  8 keys of (r, g, b, time) / (a, a, a, time): color0, alpha0, color1, alpha1
//   0x600       8 scale keys (x, y, z, time); time 0..1 over the particle's life
//   0x9A0 / 0x9B0  the constant colors (rgba) for a count of 0
//   0x9F0       samplers (0x20 bytes: u64 texture id, ...)
//   0x7FC       particles per burst; 0x808 the frame the emitter starts; 0x8B8 particle life in frames, 0x8BC its random %
//   0x89E       blend: 1 additive, otherwise alpha
// Colour: the texture's red picks between color1 (0) and color0 (1), its alpha times alpha0 is the particle's
// alpha: VfxVert's mix(env, prim, tex) with env = color1 and prim = color0.
// What is not read yet (guessed or left out): emission shape and velocity, rotation, sprite-sheet animation order,
// the emitter's own animations (EA* blocks), fields (F* blocks), primitives and meshes, ribbons.
#include "sm_envonce.h"
#include "ult_bodyfx.h"
#include "ult_vfx.h"
#include "ult_vfx_models.h"
#include "ult_vfx_atk_smoke.h"
#include "ult_vfx_cond.h"
#include "ult_vfx_burn.h"
#include "ult_vfx_emitter_size.h"

#include "ult_vfx_stun.h"
#include "ult_vfx_rules.h"
#include "ult_stage.h"
#include "ult_draw_rules.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ult_acmd.h"
#include "ult_edge_owa.h"
#include "ult_eff.h"
#include "ult_exefs.h"
#include "ult_effmodel.h"
#include "ult_fighter.h"
#include "ult_fs.h"
#include "ult_game.h"
#include "ult_fighters.h"
#include "ult_hit.h"
#include "ult_hash.h"
#include "ult_krool_waist.h"
#include "ult_lua.h"
#include "ult_status.h"
#include "ult_work.h"
#include "ult_model.h"
#include "ult_xmb.h"
#include "ult_prc.h"
#include "ult_tex.h"
#include "ult_article.h"
#include "ult_pickel.h"
#include "ult_article_tier1.h"   // (ULT_WK_MASTER_ARROW2: derive_arrow2_birth)
#include "ult_ft_rockman_art.h"   // (ULT_WK_SHEIK_BURSTGRENADE: ult_vfx_pbe_rows.inc)
#include "ult_ft_simon_art.h"   // (ULT_WK_SIMON_HOLYWATER: ult_vfx_pbe_rows.inc)
#include "ult_article_tier3.h"    // (ULT_WK_SIMON_AXE: ult_vfx_pbe_rows.inc)
#include "ult_ft_pikmin_art.h"   // (ULT_WK_PIKMIN: derive_art_scripts)
#include "ult_ft_tantan_art.h"   // (ULT_WK_TANTAN_PUNCH1 .. 3: derive_art_scripts)
#include "ult_article_tier2.h"     // (ULT_WK_PACMAN_TRAMPOLINE: art_motion)
#include "ult_article_tier4.h"    // (ULT_WK_PICHU_DENGEKI: kWeapons)
#include "ult_ft_rosetta_art.h"   // (ULT_WK_ROSETTA_RING: art_motion)
#include "ult_ft_reflet_art.h"   // (ULT_WK_REFLET_ELWIND: kWeapons)
#include "ult_ft_rockman_art_buster.h"   // (ULT_WK_ROCKMAN_CHARGESHOT: emit_script_cmds)
#include "ult_audit.h"
#include "ult_fxreq.h"
#include "vfx_house.h"

// Every draw state this adapter makes carries the linear-light flag of the instance being drawn (uv_draw; claim ult.vfx.blend-linear: the game blends
// its effects in its linear scene target, before the tone map).
static u8 s_uv_lin = 1;
static VfxState uv_state_default(void)
{
    VfxState s = vfx_state_default();
    s.lin = s_uv_lin;
    return s;
}
#define vfx_state_default uv_state_default

#define UV_PKGS 9
#define UV_INST 128
#define UV_SCR 48       // the screen fills' log (UltVfx.scr)
#define UV_SCR_USER 0x40000000u   // FxInst.user of a screen log entry: UV_SCR_USER + its index + 1 (uv_cancel)
#define UV_LOCS 32            // a stage's effect locators kept at most
#define UV_MAXP 48            // particles per emitter and burst drawn at most

typedef struct UvPkg {
    char name[32];            // "" none; "common" or the fighter's folder
    UltEff *eff;
    u32 *tex;                 // GPU texture per UltEff.tex (0 none yet), tex_state: 0 untried, 1 ok, 2 failed
    u8 *tex_state;
    u8 *cells;                // a texture w = n * h wide (a strip of n square cells): n, else 1
    u32 (*dis)[5];            // a noise ramp baked as a dissolving disc at five thresholds (dis_tex; claim ult.vfx.noise-dissolve)
    u8 *quad;                 // ult_vfx_quarter_corner of the texture (0 none): a quarter of a symmetric sprite, drawn mirrored into four (claim ult.vfx.quarter-sheet)
    u8 *grad;                 // 1: a texture with no alpha of its own (a gradient): its emitters aren't drawn (what they do isn't read)
    u32 *raw;                 // GPU texture per UltEff.tex as the package has it (tex_raw: the game's own combine, VFX_PROG_EFT), 0 none yet
    u8 *raw_state;            // 0 untried, 1 ok, 2 failed
    u32 (*rec)[21];           // PB-U-FXFIX (tex_rec): the texture with its own alpha [0] / its red as alpha [1], as the record's 0x903 asks (claim ult.vfx.alpha-input),
                              // [2] as the package has it, an opaque picture (PB-U-STEVE3, tex_rec_d: claim ult.vfx.opaque-picture); [3] / [4] a refraction's
                              // warp vector (a, a) / (2 r - 1, 2 g - 1) x a in VFX_FB's fb_m form (PB-W-UFX-RENDER, claim ult.vfx.refraction-draw);
                              // [5 + 4 c + a]: the record's colour source c and alpha source a of a sampler (rec_src_kind; MU-FXA, claim ult.vfx.eft-sampler-inputs)
    u8 (*rec_state)[21];
    u8 *pic;                  // ult_vfx_tex_picture of the texture: 0 untried, 1 yes, 2 no
} UvPkg;

typedef struct UvHist {
    u64 tick;
    bool set;
    s32 motion[SM_MAX_ENTITIES];
    f32 frame[SM_MAX_ENTITIES];
    s32 pmotion[SM_MAX_ENTITIES];    // the partial motion (UltExt.part_motion, -1 none) and its frame: Steve's overlay swings (derive_partial)
    f32 pframe[SM_MAX_ENTITIES];
    s32 status[SM_MAX_ENTITIES];     // the status edges the game's status code starts effects at (status_fx)
    f32 vy[SM_MAX_ENTITIES];
    u8 rheal[SM_MAX_ENTITIES];       // PT1219: Nosferatu's SYS_RECOVERY asked in this capture (once per capture)
    u8 khold[SM_MAX_ENTITIES];       // PT1230b: Kirby's hammer hold, bit 0 the quarter's flag, bit 1 the full charge's (status_fx's KIRBY_ONIGOROSHI_*)
    f32 rgath[SM_MAX_ENTITIES];      // PT1219: Robin's drain gathered for Nosferatu's heal (work float 0x1000008: status_fx's SYS_RECOVERY)
    bool dive[SM_MAX_ENTITIES];
    bool guard[SM_MAX_ENTITIES];     // the guard button's command bit this tick (a tech's window)
    s32 lag[SM_MAX_ENTITIES], pstatus[SM_MAX_ENTITIES];   // hitlag left, the status before this one
    u8 kocut[SM_MAX_ENTITIES];       // PT1230b: the critical hit's cut-in holds this victim (UltExt.ko_cut counting down; claim ult.vfx.screen-fill)
    u16 bcnt[SM_MAX_ENTITIES][2];    // PB-W-UFX-ENDS: BURY_WAIT's smoke counters after this tick (STATUS_BURY_WORK_INT_SMOKE_EFFECT_FRAME / SMOKE2_EFFECT_FRAME; ult_vfx_pbnotes.inc)
    f32 stun[SM_MAX_ENTITIES], pct[SM_MAX_ENTITIES];      // the hitstun the hit gave, the percent
    s32 hspeed[SM_MAX_ENTITIES], hatk[SM_MAX_ENTITIES], hpoison[SM_MAX_ENTITIES];   // Hero: Speed Up / Attack Up clocks (-1 armed, 0 off), Hocus Pocus poison ticks left (ult_brave.c work ints)
    // the weapons (articles): its kind (-1 none / ended), the tick it was made on, place, vertical speed, facing, whether this tick hit / was shielded / clanked
    s32 akind[SM_MAX_ENTITIES];
    u32 aborn[SM_MAX_ENTITIES];
    f32 apos[SM_MAX_ENTITIES][2], avy[SM_MAX_ENTITIES], avx[SM_MAX_ENTITIES];
    s8 afac[SM_MAX_ENTITIES];
    u8 ahit[SM_MAX_ENTITIES], aend[SM_MAX_ENTITIES];   // (aend: it is flagged ended this tick: its last record)
    s32 astatus[SM_MAX_ENTITIES];
    f32 afr[SM_MAX_ENTITIES], alerp[SM_MAX_ENTITIES];
    u64 amotion[SM_MAX_ENTITIES];    // the weapon's motion kind (its effect script's: derive_art_scripts)
    u32 atype[SM_MAX_ENTITIES];      // the weapon's work value its UvWeapon row picks its end by (end_work: ult_article_hand_work), 0 none
    u32 astf[SM_MAX_ENTITIES];       // the weapon's frame in its status (UvWeapon.step)
    u8 face[SM_MAX_ENTITIES];        // a face motion is shown (ult_wmodel_face: Donkey Kong's stored full punch)
    u8 ascan[SM_MAX_ENTITIES];       // the weapon's effect script was walked this tick (derive_art_scripts: a record it skipped, its first while pending, does not count as one that ran)
    f32 sclk[SM_MAX_ENTITIES];       // the motion's effect-script clock: its frame, not wrapped by the motion's loops (claim ult.vfx.loop-script-clock)
    u8 atouch[SM_MAX_ENTITIES];      // Link's bomb's floor touch pending (its UltArticle.pkw[0]: the sim's bounce / landing hand-on, set on the record of the touch)
    u8 twk[SM_MAX_ENTITIES];         // Luma's eye twinkle state (tico_twinkle_state)
    u8 fxcall[SM_MAX_ENTITIES];      // UltExt.fx_call_serial: an effect script called by name (call_script_single(ANIMCMD_EFFECT)) when it changes
    u8 owaflare[SM_MAX_ENTITIES];    // Sephiroth's ONE_WINGED_FLARE_EFFECT_ON (ult_edge_owa.c): its edges run the wing's flare scripts
    u8 aair[SM_MAX_ENTITIES];        // the weapon is in the air (UltArticle.air: UvWeapon.made_air)
    s8 aura[SM_MAX_ENTITIES];        // PB-E2-LU: Lucario's hand aura kind (0 .. 2), -1 none / off (aura_state, derive_aura)
    u32 awv[SM_MAX_ENTITIES][4];     // PB-U-WLUA: the weapon's work values its agent's kWfxRows conditions read (ult_wpn_work; the ids: ult_vfx_wfx.inc wfx_kind_ids)
} UvHist;
static u32 wp_end_work(s32 kind);   // (the UvWeapon row's end_work id: kWeapons, below)

#define UVFX_SEQ0 0x6000u

// (160: the longest particle life that keeps its place, SYS_FLYROLL_SMOKE's smoke2 at 140, has the frame it was made on; PB-U-LAUNCHFX2)
#define UV_HN 160
#define UV_DEM 16   // UvInst.dbase: the emitters of a set an emission by distance is kept for
typedef struct UvInst {
    bool used, fresh;         // fresh: started this display frame (its first draw is age 0: the game's first frame shows the effect's frame 0)
    s32 pkg, handle;
    s32 set;                  // the emitter set it draws: its handle's, or one of the handle's group sets (UltEffHandle.extra, start_extras), -1 none
    Vec3 pos;
    Vec2 dir;                 // the hit's launch direction (unit), {0,0} none
    f32 scale;
    f32 wsc;                  // a charged ball's scale already in `scale` (a script request following the ball: derive_art_birth), 0 none
    f32 tint[3];
    u8 tenc;                  // tint holds a linear colour encoded (1 / 2.2) for the sprite paths, which draw encoded colours; the EFT mesh path decodes it (UF_LIN, PB-E6-INK)
    u32 seed;
    u32 age, end;             // display frames since the start; the frame it is over
    u32 cause;
    // a script command's effect (UVFX_EV_EFFECT)
    s32 ent;                  // the fighter it belongs to, -1 none
    s16 bone;                 // its bone (a skeleton index), ULT_BONE_TOP the model's placement, UV_BONE_ARTJ a joint of the owner's follow article (artj)
    u64 artj;                 // UV_BONE_ARTJ: the article joint's hash40 (inst_bone)
    u8 follow, posonly;       // follows the bone every frame (rotation too, unless posonly)
    u8 wax;                   // the status code's request with no joint: placed at "top", its axes the world's (claim ult.vfx.flyroll-aura-turn); 2: a flag-0x20 handle's (x by the facing)
    f32 shr;                  // SYS_SHIELD: the shield's radius when last up (shield_bubble_prep)
    u8 tpart;                 // the tint came from set_rgb_partial_last: only the emitters with record byte 0x99e = 2 take it (claim ult.vfx.partial-colour)
    Vec3 off;                 // the command's offset in the bone's space
    f32 rot[3];               // its rotation, degrees
    f32 koz;                  // SYS_DEAD: the blast's turn about z (radians, ult_vfx_ko_streaks.inc)
    f32 rate, facc;           // LAST_EFFECT_SET_RATE: frames of effect time per display frame
    f32 crawl;                // the clock crept through its fighter's hit stop so far (claim ult.vfx.hitstop-creep): drawn on top of age, given back when the stop ends
    s32 pstop;                // its fighter's hit stop left at the last step (a tick that starts in the stop creeps)
    u8 nocull;                // PB-U-STEVE3: its model's faces all drawn (Steve's rails: culled by the record, either their ties' tops or their sides were lost; the game's frames show both)
    u8 loopk;                 // PB-U-STEVE3: a looping handle's one-shot emitters start over though no fighter keeps it (Steve's rails, ult_vfx_pkrail.inc)
    f32 cuv[2];               // set_custom_uv_offset (UFX_SET_UV): added to sampler 0's coordinates of its custom-uv emitters (ult_vfx_rec_custom_uv; claim ult.vfx.custom-uv)
    u8 lag;                   // a hit's hitlag in frames when it began (the particles of the slow emitters crawl through it)
    u32 key;                  // the effect's hash40 low word (EFFECT_OFF_KIND)
    f32 alpha;
    bool hasq;                // a 3-D request rotation (the shock wave's)
    f32 q[3];                 // its Euler angles (radians)
    u8 hzk;                   // a hit set's request carries the hit's roll (claim ult.vfx.hit-rotz-roll): hitz is its z (radians, 0 .. 2 pi)
    f32 hitz;
    s8 ffx;                   // the requesting fighter's facing (+1 / -1), 1 for the rest
    s8 fx;                   // the fighter's facing (+1 / -1 along x) when a script effect started
    f32 orgx;                 // a weapon's followers: where it was made (a bolt's streak runs back to it)
    f32 orgy;                 // a weapon's effect: the weapon's height when it was asked (Thunder's end joint)
    f32 trail[24][3];         // a weapon follower's place 0 .. 23 ticks ago (the flames it leaves behind stay where they were made: claim ult.vfx.weapon-trail)
    u8 trn;                   // places recorded (0 none)
    s32 hold;                 // a held weapon's effect (Samus's charge ball): the owner fighter whose joint it follows, -1 none
    u8 amb;                   // a stage's ambient effect (stage_ambient): looping, placed in the world, depth-tested against the scene
    f32 mrot[3];              // its Euler angles in degrees (amb)
    f32 amb_k;                // amb: its locator's frame for the particle evaluator (scale; 0: none), which applies the emitter's own
    f32 amb_pos[3];           //   translation / rotation / scale itself (pos and mrot above already hold them, for the mesh path)
    f32 amb_ax[3][3];         //   the locator's axes (row c: axis c in the world)
    u8 dying;                 // a soft kill: display frames left (0 none)
    u8 art;                   // ent is a weapon (article) entity: placed at its position, gone with it (derive_art)
    u64 ajoint;               // a weapon's effect on a joint of its own model (not "top"): placed on that joint where the weapon's clips are sampled (art_joint)
    f32 sax[3][3];            // the axes a placed-once effect had when it was placed (round 33a: a muzzle that does not follow its fighter)
    u8 saxk;
    u8 neg;                   // PT1219 (claim ult.vfx.negative-size): asked at a negative size: the effect's frame turned inside out (every axis negated)
    u8 mir;                   // PB-NOTES-D: a *_FLIP request made facing left mirrors its effect frame: 0 none, 1 x (EF_FLIP_YZ), 2 y (EF_FLIP_ZX), 3 z (EF_FLIP_XY)
    u8 foot;                  // PB-NOTES-D: a FOOT_EFFECT / LANDING_EFFECT request (its "top" frame is the ground's: x along the facing)
    u8 vnode;                 // R5-ULT-FX: asked on a virtual node (vnode_compose): its frame is the node's, the parent joint turned by the node's turn
    u8 scr;                   // PB-NOTES-D: started by a fighter's effect script command (not the status-code / hit effects)
    u8 own;                   // PB-EFFECTS-RESEARCH: the set is from a fighter's / weapon's own package, not ef_common (top_swap)
    u8 cec;                   // PB-U-FXFIX: tint holds the fighter's common effect colour (linear, may pass 1)
    u8 tfr;                   // PB-U-FXFIX: a placed-once script request's frame flag: 1 the facing frame (x forward), 2 the joint's own, 0 not given
    u8 dodge;                 // PB-NOTES-D: requested in a roll / spot dodge / air dodge (SYS_SMASH_FLASH's dodge look, draw_smash_flash)
    // the missing-request audit (ult_audit.h; only while g_ult_audit): draws it was placed for, whether any drew, the emitters that drew (bit k), who asked
    u8 aud_draws, aud_drew;
    u32 aud_em;
    const char *aud_f;
    u64 aud_ctx;
    s16 req_ent;              // the entity that asked for it (kept when a placed-once effect lets go of ent): the status code's requests' duplicate test
    u8 fxreq;                 // started by the status code's request (ult_fxreq.h ULT_EV_FX)
    u8 hand, script;          // a house copy (status_fx's hand-made effects: the adapter's own event, neither SCRIPT nor FXREQ) / an effect script's start: script_hand_dup
    s32 rst;                  // the requester's status when a status-code request started (-1 none): its loop handle loops while the status stands
    u8 keep;                  // PB-E2-LU: stands until killed (UF_KEEP), its looping emitters (handle flag 0x100) start over
    u8 endless;               // PB-U-PTCLALL: a script effect with an emitter that is not one-shot: it emits until its fighter's status changes (ult.vfx.endless-emitter)
    u8 sstop;                 // PT1231b: a script effect of one-shot emitters: its fighter's status change stops their emission too (ult.vfx.status-stop-oneshot)
    u8 immortal;              // PT1230: a status-code request of a set with particles that never die: stands until killed, or its fighter is KO'd (ult.vfx.bury-soil-stands)
    s16 sent;                 // the fighter that asked for it (endless), -1 none
    s32 sst;                  // that fighter's status then
    u8 astop;                 // ULT-INKLING: a squid's standing follower, its emission ends when the squid's status changes (claim ult.vfx.squid-follow-status-end)
    s32 ast;                  // the squid's status then
    u32 stopa;                // the age its emission stopped at + 1, 0 while it emits
    u16 tail;                 // the set's longest particle life: frames it still shows after the stop
    u8 hold1;                 // R5-ULT-FX: asked before GO, first drawn a tick after the request (claim ult.vfx.entry-request-late)
    u8 hide;                  // PB-E2-GR: hidden by the status code's set_visible_kind / set_visible (not drawn; it keeps running)
    u8 setrot;                // PB-E2-GR: a world-placed request turned by set_rot: sax holds its axes
    u8 sync, noroff;          // PB-U-FXNAT: enable_sync_init_pos_last / set_disable_render_offset_last were asked (sync: the sprites stay on the emitter, claim ult.vfx.sync-init-pos)
    f32 zoff;                 // PB-U-FXNAT: a followed effect's offset toward the camera (LAST_EFFECT_SET_OFFSET_TO_CAMERA_FLAT), world z
    u8 gbg;                   // PT1231: a global background effect (EFFECT_GLOBAL_BACK_GROUND_CUT_IN_CENTER_POS): placed from the camera each frame (gbg_place)
    f32 gbg_size;             //   its request size
    f32 lrate;                // PB-U-FXNAT: the particle lifetime rate preset for it (preset_lifetime_rate_partial), 0 none
    // PB-U-DRAWDIFF (claim ult.vfx.particle-follow): where the instance was drawn on its last UV_HN ages: a particle that does not follow its emitter (record
    // 0x753 = 1) keeps the frame of the tick it was made on. Filled as the instance is drawn; an age that was never drawn (a resimulation) reads as the current frame.
    f32 hp[UV_HN][3], hx[UV_HN][3][3];
    u32 hage[UV_HN];
    u8 hok[UV_HN];            // 0 not recorded, 1 the place alone (no axes then), 2 place and axes
    // PB-U-LAUNCHFX2 (claim ult.vfx.emit-distance): the place's travel since the previous drawn age (world units, 0 unknown), and per emitter of the set the
    // clamped travel of the ages that have left the history (an emission by distance counts from the emitter's first frame, whatever the history holds)
    f32 hd[UV_HN];
    f32 dbase[UV_DEM];
    u16 mdl;                  // PB-W-UFX-MODELS: its handle's effect model (index + 1 into UltVfx.mdl; ult_vfx_emodel.inc), 0 none
    f32 mframe;               // PT-U-UI: the frame its model shows at age 0 (effect(MA_MSC_EFFECT_SET_FRAME): Cloud's Limit gauge; claim ult.cloud.limit-gauge-fx)
    // PB-W-UFX-MODELS2 (claim ult.eff.group-joint): a group element riding a joint of its handle's model: the model (index + 1 into UltVfx.mdl, meshes or
    // not), the joint's slot in it (-1 none) and the model frame the element began on (its model frame is age + gfrm); gpend: the main instance's
    // elements still to start (bit k: the handle's element k, started when the main's age reaches its frame)
    u16 rig;
    s8 gj;
    u16 gfrm;
    u32 gpend;
} UvInst;
static bool uv_frame_back(const UvInst *in, u32 back, f32 pos[3], f32 ax[3][3], bool *axok);
static bool uv_frame_made(const UvInst *in, u32 back, f32 ef, f32 pos[3], f32 ax[3][3], bool *axok);
static bool uv_vel_back(const UvInst *in, u32 back, f32 v[3]);

// PB-NOTES-D: a sword trail (AFTER_IMAGE4_ON_arg29): the two edge points, sampled every world tick, newest first
#define UV_TRAILS 8
#define UV_TRAILN 12
#define UV_TTEX 16
#define UV_PORTS 8   // UltVfxSetup.port_costume
typedef struct UvTrail {
    u8 on, fade, fade_n, len, n;   // fade: frames since AFTER_IMAGE_OFF + 1 (0 drawing), fade_n its length; len the samples kept, n those held
    u8 a3;                    // R4-U-ARTICLES: a raw MA_MSC_CMD_EFFECT_AFTER_IMAGE3_ON (TRAIL_BLEND_BLEND_SRC_ONE, one texture twice): drawn blended, unmasked
    u8 stend;                 // PB-U-FLASH: the command's bool (true in 738 of 754 calls): the trail ends with the status it started in (pbnd_trail_step)
    s32 ent, status;
    s16 b1, b2;
    f32 o1[3], o2[3];
    u32 tex[2];
    f32 s[UV_TRAILN][2][3];
} UvTrail;

// A posed fighter with no World (ult_vfx_puppet: the select screen's live model, a baked portrait): the owner ULT_VFX_PUPPET while the World given is
// NULL. Its joints by the model's bone order (bone_matrix, pup_bone), "top" the placement facing right at the origin; `status` stands for the fighter's
// status (ult_vfx_puppet_change bumps it: what an endless effect is bound to).
#define UV_PUP_BONES 1024
struct UvPup {
    u8 on;
    s32 kind, pk, status;     // the fighter kind (kUltKindNames), its package, the status count
    u32 nbones;
    u64 hash[UV_PUP_BONES];
    Mat43 bone[UV_PUP_BONES];
    f32 origin[3];            // "top"'s translation (ult_vfx_puppet)
};

struct UltVfx {
    VfxGpu gpu;
    UvPkg pkg[UV_PKGS];
    UvInst inst[UV_INST];
    u8 feathers[SM_MAX_ENTITIES];    // Banjo's Golden Feathers left + 1 per fighter (0: not Banjo), for BUDDY_SPECIAL_S_COUNT's mask (feathers_update, feather_masked)
    u32 serial;
    UvHist hist[24];
    s32 last[32];             // per entity: the instance its script started last (LAST_EFFECT_SET_*), -1 none
    struct UvKept { s32 inst; u32 seed; } kept[32][2];   // per entity: handles a frame code keeps in its work (LO_KEEP_LAST; Corrin's transform effects), inst -1 none
    struct UvBurn { bool used; s32 ent; u64 start; u32 elec; u32 cnt; f32 stun; } burn[8];   // fire / electric hits' repeating damage effects (derive_burns)
    VstunBind vstun_bind;       // round 33d: Disable's star waiting for its tick (ult_vfx_bind_star.inc)
    UltVfxStats st;
    FILE *life;               // ultimatesim --fx-out: every effect started or stopped, one JSON line (life_line)
    f32 unit;                 // effect unit -> world units
    u64 quake_tick;           // the script quake playing (claim ult.vfx.quake-curves; uv_camera_shake): its request's tick, kind (CAMERA_QUAKE_KIND_*), asker and
    bool quake_on;            // the asker's motion then (a loop kind ends with it); quake_on false none
    u32 quake_kind;
    s32 quake_ent, quake_motion;
    bool mcam_on;             // PT1230b: a motion camera playing (ult_vfx_mcam.inc): its file's hash, request tick, asker and costume slot
    u64 mcam_file, mcam_tick;
    s32 mcam_ent, mcam_costume;
    bool mcam_back;           // (the match camera coming back from the motion camera's last view, from mcam_back_tick)
    u64 mcam_back_tick;
    f32 mcam_last[2][3], mcam_last_fov;
    s32 stg_pkg;              // the stage's own package (effect/stage/<n>/ef_<n>.eff, loaded as "stage/<n>"), -1 none
    u32 white;                // a 1 x 1 white texture (a refraction's mask: up_refract), 0 none yet
    // the stage's effect locators (stage/<folder>/normal/effect/effect_locator.xmb; claim ult.vfx.effect-locator): where each of its sets plays
    struct UvLoc { char id[32]; s32 handle; u8 type; f32 pos[3], rot[3], scale; } loc[UV_LOCS];
    u32 nloc;
    UltWorldSched wsched;     // the stage's world cycle (ult_model.h), period 0 none
    char stage_id[24];
    UvTrail trail[UV_TRAILS];   // PB-NOTES-D: the scripts' sword trails (ult_vfx_pbnd_trail.inc)
    struct { u64 h; u32 tex; } ttex[UV_TTEX];   // their textures by name hash
    // PB-MISS-AUDIT: the effect scripts' colour blend per fighter (macros::FLASH* / COL_NORMAL: [0], BURN_COLOR* / BURN_COLOR_NORMAL: [1]): the colour reached
    // `frames` frames after `tick` from `from` (FLASH_FRM's fade; 0 at once), until the fighter's status changes (uv_overlay; claim ult.vfx.flash)
    struct UvCol { u8 on; u32 tick, frames; f32 from[4], to[4]; s32 status; } col[32][2];
    struct UvColDepth { u8 off; s32 status; } coldepth[32];   // ColorBlendModule::set_disable_camera_depth_influence, until the status changes (uv_overlay)
    s8 costume[UV_PORTS];     // each port's costume slot (UltVfxSetup.port_costume): the *_WORK effects (work_effect)
    f32 ink[8][3];            // fighter/common/param/effect.prc ink_effect_color by costume (work_colour), ink_n entries (0: not read)
    u32 ink_n;
    // PB-E2-LU: the common effect kinds running (EffectModule::req_common, claim ult.vfx.req-common): the kind's script walked from the tick it was asked on
    // until remove_common, the fighter's death or (a row with status 1) its status change
    // prio: an element hit's kind (claim ult.vfx.elem-hit-common: effect.prc's priority, 85 .. 100), 0 for the others
    // scr: a screen kind (EffectModule::req_screen, effect.prc common_effect_screen_data; claim ult.vfx.screen-fill), its script ends with its last command; fin: walk
    // the rest of its script on the next tick and end (the critical hit's cut-in has ended: derive_events)
    struct UvCom { u8 on, status_bound, prio; s32 ent, status; u64 id, t0; ScriptId sc; f32 clk, end; u8 scr, fin; u64 asked; } com[8];   // end: an element kind's last command's frame (it ends there); asked: the tick of its last request (t0 moves by loop turns)
    // PT1230b ULT-SEPH (claim ult.vfx.screen-fill): the screen fills the screen kinds' scripts asked (FILL_SCREEN_MODEL_COLOR, CANCEL_FILL_SCREEN, remove_screen)
    // and the stage background's hiding (BACK_GROUND_EFFECT_STAGE_SET_HIDING_FOR_DIRECTION), each with its tick and order: ult_vfx_screen reads them at a tick
    struct UvScr { u8 used, op, slot, layer; u32 tick, seq; u16 fade; u64 id; f32 v[8]; } scr[UV_SCR];
    u32 scr_seq;
    // PB-U-FXNAT (claim ult.lua.fx-last-ops): per entity, the screen's post-effect line the fighter asked (request_post_effect_line_circle; not drawn, ult.fx.post-effect-line)
    // and the particle lifetime rate preset for its next request (preset_lifetime_rate_partial)
    struct UvPline { u8 on; u64 name; u32 tick; } pline[32];
    f32 lrate[32];
    struct UvNoLand { u8 on; s32 status; } noland[32];   // PB-W-UFX-ENDS: SET_DISABLE_LANDING_EFFECT (UFX_NO_LANDING) and the status it was asked in
    struct UvPup *pup;        // the puppet (ult_vfx_puppet), NULL none
    struct PkCart *pkr;       // PB-U-STEVE3: Steve's minecarts' rails (ult_vfx_pkrail.inc), NULL until a cart is seen
    struct UvModel *mdl;      // PB-W-UFX-MODELS: the effect models loaded (ult_vfx_emodel.inc), nmdl of them
    u32 nmdl;
    bool count_models;        // ult_vfx_set_count_models: a headless tool's draw list counts the model ops
    bool models_defer;        // ult_vfx_models_defer: a model asked for is handed over by the app (ult_vfx_model_put), never imported in the step
};

// The puppet being driven (set by the ult_vfx_puppet_* calls and by a step / draw with no World): bone_matrix reads it for owner ULT_VFX_PUPPET when
// the World is NULL. A match's adapter (a World given) never reads it.
static const struct UvPup *s_pup;
static bool pup_ent(const World *w, s32 ent) { return !w && s_pup && s_pup->on && ent == ULT_VFX_PUPPET; }
static s16 pup_bone(u64 h)
{
    for (u32 b = 0; s_pup && b < s_pup->nbones; b++)
        if (s_pup->hash[b] == h) return (s16)b;
    return -1;
}
// An owner's bone by its hash40: the World's fighter's (c), or the puppet's.
static s16 owner_bone(const World *w, s32 ent, const UltChar *c, u64 h) { return pup_ent(w, ent) ? pup_bone(h) : c ? ult_bone_find(c, h) : -1; }

// An effect asked on a virtual node (the fighter's param file #0x112a8760d5 virtual_node_data: a node, its parent joint, an offset and a turn in the parent's frame), which
// is not a joint of the skeleton: the request's offset and turn are taken into the parent's frame, offset + R(node) offset_request, turn R(node) R(request) (the node's
// Rx Ry Rz, the request's Rz Ry Rx as ult_vfx_axes_turn). Before PT1228 such requests fell back to the model's placement: King Dedede's Inhale wind (DEDEDE_VACUUM on virtualmouth = head + (0, 2.6, 0)
// turned (-90, -90, 0)) blew along the floor at his feet (PT1228 Dedede note 2; claim ult.vfx.virtual-node). SM_ULTFX_NOVNODE=1: as before.
static void vnode_compose(const UltChar *c, s32 k, Vec3 *off, f32 rot[3])
{
    const f32 d = 0.01745329252F;
    f32 A[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }, B[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
    {   // (the node's turn is Rz Ry Rx, x innermost, as the request's own turn: R5-ULT-FX read King Dedede's DEDEDE_VACUUM set matrix off the game's draws
        //  (sp_dedede_inhale_miss 364, virtualmouth (-90, -90, 0) on the head): its x points to the camera, y up, z along his facing, which is this order on
        //  the head's axes (x up, y facing, z to the camera). Rx Ry Rz, fitted before on frames, laid z down and y into the screen. SM_ULTFX_VNODE_XYZ=1: as before.)
        static int xyz = -1;
        if (xyz < 0) xyz = SM_ENV_ONCE("SM_ULTFX_VNODE_XYZ") != NULL;
        const f32 cx = cosf(c->vnode_rot[k][0] * d), sx = sinf(c->vnode_rot[k][0] * d), cy = cosf(c->vnode_rot[k][1] * d), sy = sinf(c->vnode_rot[k][1] * d);
        const f32 cz = cosf(c->vnode_rot[k][2] * d), sz = sinf(c->vnode_rot[k][2] * d);
        const f32 Rxyz[3][3] = { { cy * cz, -cy * sz, sy },
                                 { sx * sy * cz + cx * sz, -sx * sy * sz + cx * cz, -sx * cy },
                                 { -cx * sy * cz + sx * sz, cx * sy * sz + sx * cz, cx * cy } };
        const f32 Rzyx[3][3] = { { cz * cy, cz * sy * sx - sz * cx, cz * sy * cx + sz * sx },
                                 { sz * cy, sz * sy * sx + cz * cx, sz * sy * cx - cz * sx },
                                 { -sy, cy * sx, cy * cx } };
        const f32 (*R)[3] = xyz ? Rxyz : Rzyx;
        for (int cc = 0; cc < 3; cc++)
            for (int a = 0; a < 3; a++) A[cc][a] = R[a][cc];
    }
    ult_vfx_axes_turn(rot, B);
    const f32 o[3] = { off->x, off->y, off->z };
    f32 r[3];
    for (int a = 0; a < 3; a++) r[a] = c->vnode_off[k][a] + o[0] * A[0][a] + o[1] * A[1][a] + o[2] * A[2][a];
    *off = (Vec3){ r[0], r[1], r[2] };
    f32 M[3][3];   // (the request's axes in the parent's frame: row c = B's row c through A)
    for (int i = 0; i < 3; i++)
        for (int a = 0; a < 3; a++) M[i][a] = B[i][0] * A[0][a] + B[i][1] * A[1][a] + B[i][2] * A[2][a];
    // back to the Euler angles of Rz Ry Rx: the rotation matrix R (columns = M's rows) has R[2][0] = -sin y, R[2][1] = cos y sin x, R[2][2] = cos y cos x, R[1][0] = sin z cos y, R[0][0] = cos z cos y
    const f32 r20 = M[0][2], r21 = M[1][2], r22 = M[2][2], r10 = M[0][1], r00 = M[0][0];
    const f32 sy = -r20 > 1.0F ? 1.0F : -r20 < -1.0F ? -1.0F : -r20;
    rot[1] = asinf(sy) / d;
    if (fabsf(sy) < 0.9999F) rot[0] = atan2f(r21, r22) / d, rot[2] = atan2f(r10, r00) / d;
    else rot[0] = atan2f(-M[2][1], M[1][1]) / d, rot[2] = 0.0F;
}

static u32 bitsf(f32 f)
{
    u32 u;
    memcpy(&u, &f, 4);
    return u;
}
static f32 fbits(u32 u)
{
    f32 f;
    memcpy(&f, &u, 4);
    return f;
}
static u32 rd32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static f32 rdf(const u8 *p) { return fbits(rd32(p)); }

static u32 rng(u32 *s)
{
    u32 x = *s ? *s : 0x9E3779B9u;
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    return *s = x;
}
static f32 rnd01(u32 *s) { return (f32)(rng(s) & 0xFFFFFF) / 16777216.0F; }

// ---- packages -----------------------------------------------------------------------------------------------

static bool load_pkg(UltVfx *u, UvPkg *p, const char *name)
{
    const UltGame *g = ult_loader();
    if (!g || !g->fs) return false;
    char path[160], err[160];
    if (!strcmp(name, "common")) snprintf(path, sizeof path, "effect/system/common/ef_common.eff");
    else if (!strncmp(name, "stage/", 6)) snprintf(path, sizeof path, "effect/stage/%s/ef_%s.eff", name + 6, name + 6);
    else if (strchr(name, '/')) snprintf(path, sizeof path, "effect/%s/ef_%s.eff", name, strchr(name, '/') + 1);   // ("<kind>/<owner>": an assist's, a boss's, the items' package ...; the asset browser's replay)
    else snprintf(path, sizeof path, "effect/fighter/%s/ef_%s.eff", name, name);
    u32 sz = 0;
    u8 *b = ult_fs_read(g->fs, path, &sz);
    if (!b) return false;
    UltEff *e = ult_eff_parse(b, sz, err, sizeof err);
    if (!e) {
        free(b);
        return false;
    }
    snprintf(p->name, sizeof p->name, "%s", name);
    p->eff = e;
    p->tex = calloc(e->ntex ? e->ntex : 1, sizeof *p->tex);
    p->tex_state = calloc(e->ntex ? e->ntex : 1, 1);
    p->grad = calloc(e->ntex ? e->ntex : 1, 1);
    p->quad = calloc(e->ntex ? e->ntex : 1, 1);
    p->dis = calloc(e->ntex ? e->ntex : 1, sizeof *p->dis);
    p->cells = calloc(e->ntex ? e->ntex : 1, 1);
    p->raw = calloc(e->ntex ? e->ntex : 1, sizeof *p->raw);
    p->raw_state = calloc(e->ntex ? e->ntex : 1, 1);
    p->rec = calloc(e->ntex ? e->ntex : 1, sizeof *p->rec), p->rec_state = calloc(e->ntex ? e->ntex : 1, sizeof *p->rec_state);
    p->pic = calloc(e->ntex ? e->ntex : 1, 1);
    if (SM_ENV_ONCE("SM_ULT_TEXHASH")) {   // debugging: the package's handles with their emitters (tools/gfxref/fxdrawdiff.py names the game's effect draws by them)
        for (u32 h = 0; h < e->nh; h++) {
            const UltEffHandle *hd = &e->h[h];
            for (u32 x = 0; x <= hd->nextra; x++) {
                const s32 si = x ? hd->extra[x - 1] : hd->set;
                if (si < 0) continue;
                fprintf(stderr, "EFFSET %s %s %010llx %s", name, hd->name, (unsigned long long)hd->hash, e->set[si].name);
                for (u32 k = 0; k < e->set[si].count; k++) {   // emitter:texture|texture|texture
                    const UltEffEmitter *m = &e->em[e->set[si].first + k];
                    fprintf(stderr, " %s:", m->name);
                    for (u32 j = 0; j < 3; j++) {
                        const s32 lt = ult_eff_emitter_tex(e, m, j);
                        if (lt >= 0) fprintf(stderr, "%s%s", j ? "|" : "", e->tex[lt].name);
                    }
                }
                fprintf(stderr, "\n");
            }
        }
    }
    if (SM_ENV_ONCE("SM_ULT_TEXHASH")) {   // debugging: every texture of the package hashed (ult_tex.c TEXHASH), drawn or not
        fprintf(stderr, "TEXPKG %s %u\n", path, e->ntex);
        for (u32 t = 0; t < e->ntex; t++) {
            RmImage im;
            if (ult_eff_tex_decode(e, t, &im, err, sizeof err)) free(im.rgba);
        }
    }
    (void)u;
    return true;
}

// The GPU texture of package texture t: decoded on first use. The effect textures carry the colour mix in
// red and the shape in alpha; one with no alpha of its own (a gradient) takes its red as the alpha too.
static f32 envf(const char *name, f32 dflt);
static void quake_request(UltVfx *u, u32 kind, bool stop, u64 tick, s32 ent, const World *w);   // (ult_vfx_blastko.inc)
static void mcam_request(UltVfx *u, u64 file, u64 tick, s32 ent, const World *w);   // (ult_vfx_mcam.inc)
static bool mcam_script_has(const Script *sc);
static u8 u8c(f32 v);
static u32 tex_of(UltVfx *u, UvPkg *p, s32 t)
{
    if (t < 0 || !u->gpu.tex_create) return 0;
    if (p->tex_state[t]) return p->tex[t];
    p->tex_state[t] = 2;
    RmImage im;
    char err[128];
    if (!ult_eff_tex_decode(p->eff, (u32)t, &im, err, sizeof err)) return 0;
    size_t n = (size_t)im.w * im.h;
    p->cells[t] = im.h && im.w >= 2 * im.h && im.w % im.h == 0 && im.w / im.h <= 8 ? (u8)(im.w / im.h) : 1;
    if (ult_vfx_tex_alpha_from_red(im.rgba, n)) {   // (a gradient: its red is its alpha)
        p->grad[t] = 1;
        for (size_t i = 0; i < n; i++) im.rgba[i * 4 + 3] = im.rgba[i * 4];
        if (strstr(p->eff->tex[t].name, "grade") && im.w == im.h) {   // experiment: the gradient is the glow's radial falloff (white centre, black edge)
            p->grad[t] = 2;   // (a radial glow: the weapons' sets draw these, claim ult.vfx.weapon-glow)
            u8 *src = malloc(n * 4);
            memcpy(src, im.rgba, n * 4);
            for (u32 y = 0; y < im.h; y++)
                for (u32 x = 0; x < im.w; x++) {
                    f32 dx = ((f32)x + 0.5F) / (f32)im.w * 2.0F - 1.0F, dy = ((f32)y + 0.5F) / (f32)im.h * 2.0F - 1.0F, r = sqrtf(dx * dx + dy * dy);
                    const f32 disc_a = 0.5F;
                    u8 v;
                    if (disc_a > 0.0F) {   // experiment: a flat disc with a soft rim (plateau to disc_a, smooth to 0 at the edge)
                        f32 q = r <= disc_a ? 0.0F : (r - disc_a) / (1.0F - disc_a);
                        q = q > 1.0F ? 1.0F : q;
                        v = (u8)(255.0F * (1.0F - q * q * (3.0F - 2.0F * q)));
                    } else {
                        u32 row = r >= 1.0F ? im.h - 1 : (u32)(r * (f32)im.h);
                        v = src[((size_t)row * im.w + im.w / 2) * 4];
                    }
                    im.rgba[((size_t)y * im.w + x) * 4 + 0] = im.rgba[((size_t)y * im.w + x) * 4 + 1] = im.rgba[((size_t)y * im.w + x) * 4 + 2] = r >= 1.0F ? 0 : v;
                    im.rgba[((size_t)y * im.w + x) * 4 + 3] = r >= 1.0F ? 0 : v;
                }
            free(src);
        }
    }
    if (!strcmp(p->name, "stage/end") && strstr(p->eff->tex[t].name, "cloud00")) {
        // Final Destination's portal swirl (the torus emitters' first map): the game's shader turns this dim cloud (rgb mean 0.11, alpha 0.35) into a
        // saturated white-cyan band; a contrast / gain stands for it (claim ult.vfx.swirl-look, fitted)
        const f32 gk = envf("SM_ULTFX_SWTK", 8.0F), ga = envf("SM_ULTFX_SWTA", 6.0F);
        for (size_t i = 0; i < n; i++) {
            for (int c = 0; c < 3; c++) im.rgba[i * 4 + c] = u8c((f32)im.rgba[i * 4 + c] / 255.0F * gk);
            im.rgba[i * 4 + 3] = u8c((f32)im.rgba[i * 4 + 3] / 255.0F * ga);
        }
    }
    if (!SM_ENV_ONCE("SM_ULTFX_NOQUARTER") && ult_vfx_quarter_name(p->eff->tex[t].name)) p->quad[t] = (u8)ult_vfx_quarter_corner(im.rgba, im.w, im.h);
    p->tex[t] = u->gpu.tex_create(u->gpu.user, im.rgba, im.w, im.h, true);
    p->tex_state[t] = 1;
    free(im.rgba);
    return p->tex[t];
}


// The noise-dissolve shader of the sphere / ciecle (circle) emitters, as a baked disc: the noise ramp (ef_*_fire0n, ef_cmn_wind0n; opaque, dark = solid)
// is the dissolve threshold map; a pixel shows while the noise is under the threshold, hot white-yellow in the middle, orange / red at the rim, and a
// radial falloff stands for the sphere's silhouette. Five thresholds, picked by the emitter's age. // ref: claim ult.vfx.noise-dissolve
static u32 dis_tex(UltVfx *u, UvPkg *p, s32 t, u32 k)
{
    if (t < 0 || k > 4 || !u->gpu.tex_create) return 0;
    if (p->dis[t][k]) return p->dis[t][k];
    RmImage im;
    char err[128];
    if (!ult_eff_tex_decode(p->eff, (u32)t, &im, err, sizeof err)) return 0;
    const f32 thr = 0.30F + 0.17F * (f32)k;
    bool has_a = false;   // the noise is in the alpha (dark = solid), or in the red of an opaque ramp
    for (size_t i = 0; i < (size_t)im.w * im.h && !has_a; i++) has_a = im.rgba[i * 4 + 3] < 200;
    for (u32 y = 0; y < im.h; y++)
        for (u32 x = 0; x < im.w; x++) {
            u8 *px = im.rgba + ((size_t)y * im.w + x) * 4;
            f32 n = (f32)px[has_a ? 3 : 0] / 255.0F, dx = ((f32)x + 0.5F) / (f32)im.w * 2.0F - 1.0F, dy = ((f32)y + 0.5F) / (f32)im.h * 2.0F - 1.0F, r = sqrtf(dx * dx + dy * dy);
            f32 body = (thr - n) * 5.0F, rim = r >= 1.0F ? 0.0F : 1.0F - r * r;
            f32 a = body < 0.0F ? 0.0F : body > 1.0F ? 1.0F : body;
            a *= rim * 1.6F > 1.0F ? 1.0F : rim * 1.6F;
            f32 q = (thr - n) * 3.0F * rim;
            q = q < 0.0F ? 0.0F : q > 1.0F ? 1.0F : q;
            px[0] = 255, px[1] = (u8)(150.0F + 105.0F * q), px[2] = (u8)(50.0F + 190.0F * q * q), px[3] = (u8)(255.0F * a);
        }
    p->dis[t][k] = u->gpu.tex_create(u->gpu.user, im.rgba, im.w, im.h, true);
    free(im.rgba);
    return p->dis[t][k];
}

// ---- key curves ------------------------------------------------------------------------------------------------

typedef struct Rgba { f32 c[4]; } Rgba;

// Evaluate `n` keys of 4 floats (value x3 or r, g, b, then time) at t in 0..1: linear between the keys, held outside.
// A key list whose times are all 0 is a random pick between its keys in the format (not drawn: its first key is used).
static void eval_keys(const u8 *base, u32 n, f32 t, f32 out[3])
{
    if (n > 8) n = 8;
    if (!n) return;
    const u8 *k = base;
    f32 t0 = rdf(k + 12);
    if (n == 1 || t <= t0) {
        for (int c = 0; c < 3; c++) out[c] = rdf(k + 4 * c);
        return;
    }
    for (u32 i = 1; i < n; i++) {
        const u8 *a = base + 16 * (i - 1), *b = base + 16 * i;
        f32 ta = rdf(a + 12), tb = rdf(b + 12);
        if (t <= tb || i == n - 1) {
            f32 f = tb > ta ? (t - ta) / (tb - ta) : 1.0F;
            f = f < 0.0F ? 0.0F : f > 1.0F ? 1.0F : f;
            for (int c = 0; c < 3; c++) out[c] = rdf(a + 4 * c) + (rdf(b + 4 * c) - rdf(a + 4 * c)) * f;
            return;
        }
    }
}

// A colour / alpha track (0x3C0 colour0, 0x440 alpha, 0x4C0 colour1): with one key the emitter's constant (0x9A0 / 0x9AC / 0x9B0, the caller's default)
// stands and the key is not read; two or more keys animate it (claim ult.vfx.one-key-constant: DK's smash slap ArcLight has one alpha key 1 and the
// constant 0.4206, which the game's vertex program outputs; Mario's cape wind's four keys come out as the keys alone). SM_ULTFX_KEY1=1: the old reading.
static void eval_ckeys(const u8 *base, u32 n, f32 t, f32 out[3])
{
    static int old = -1;
    if (old < 0) old = SM_ENV_ONCE("SM_ULTFX_KEY1") != NULL;
    if (n >= 2 || old) eval_keys(base, n, t, out);
}

// ---- spawning ----------------------------------------------------------------------------------------------------

static s32 pkg_find(UltVfx *u, const char *name)
{
    for (s32 i = 0; i < UV_PKGS; i++)
        if (u->pkg[i].eff && !strcmp(u->pkg[i].name, name)) return i;
    return -1;
}

static u32 emitter_end(const UltEffEmitter *m, bool own)
{
    u32 start = rd32(m->d + 0x808), life = rd32(m->d + 0x8B8);
    if (start == 10) start = 0;   // (claim ult.eff.start-10)
    if (life > 600) life = 600;
    f32 r = (f32)rd32(m->d + 0x8BC) / 100.0F;
    const u32 dur = rd32(m->d + 0x7FC);   // (claim ult.vfx.emit-duration: a fighter's own emitter keeps emitting for 0x7FC frames)
    if (own && dur > life && dur <= 300 && life > 0 && !SM_ENV_ONCE("SM_ULTFX_NOEMITDUR")) life = dur;
    return start + (u32)ceilf((f32)life * (r > 0.0F ? 1.0F : 1.0F)) + 1;
}

// A set with an emitter whose particles never die (record byte 0x8A8; claim ult.vfx.bury-soil-stands)
static bool set_immortal(const UltEff *e, s32 si)
{
    if (si < 0 || si >= (s32)e->nset) return false;
    for (u32 k = 0; k < e->set[si].count; k++)
        if (e->em[e->set[si].first + k].d[0x8A8]) return true;
    return false;
}

// The frame an emitter set is over (its longest emitter), 1 for none.
static u32 set_end(const UltEff *e, s32 si, bool own)
{
    u32 end = 1;
    if (si >= 0 && si < (s32)e->nset)
        for (u32 k = 0; k < e->set[si].count; k++) {
            u32 x = emitter_end(&e->em[e->set[si].first + k], own);
            if (x > end) end = x;
        }
    return end;
}

static void emodel_start(UltVfx *u, UvInst *in);   // (ult_vfx_emodel.inc)
static bool emodel_rig_start(UltVfx *u, UvInst *in);
static void emodel_rig_due(UltVfx *u, UvInst *in);
static UvInst *inst_start(UltVfx *u, s32 pkg, s32 handle)
{
    UvInst *in = NULL;
    for (u32 i = 0; i < UV_INST && !in; i++)
        if (!u->inst[i].used) in = &u->inst[i];
    if (!in) return NULL;
    memset(in, 0, sizeof *in);
    in->used = true;
    in->fresh = true;
    in->rst = -1;
    in->pkg = pkg;
    in->handle = handle;
    in->own = pkg >= 0 && pkg < UV_PKGS && strcmp(u->pkg[pkg].name, "common") != 0;
    in->scale = 1.0F;
    in->ent = -1;
    in->hold = -1;   // (PB-U-PTCL2: a weapon's placed-once request was placed before its `hold` was set: on entity 0's top joint, Thunder Jolt's first burst at the other fighter's feet)
    in->req_ent = -1;
    in->rate = 1.0F;
    in->alpha = 1.0F;
    in->tint[0] = in->tint[1] = in->tint[2] = 1.0F, in->tenc = 0;
    in->seed = ++u->serial * 2654435761u;
    const UltEff *e = u->pkg[pkg].eff;
    in->set = e->h[handle].set;
    in->end = set_end(e, in->set, strcmp(u->pkg[pkg].name, "common") != 0 && strncmp(u->pkg[pkg].name, "stage", 5) != 0);
    emodel_start(u, in);
    u->st.started++;
    return in;
}

// The handle's group sets past its own (claim ult.eff.handle-group): each starts beside `in`, placed and timed as it is. They are the main instance's
// companions: killed / detached with it by its key (EFFECT_OFF_KIND), not by a rollback's cancel of the main one.
static void start_extras(UltVfx *u, const UvInst *in)
{
    const UltEff *e = in->pkg >= 0 && in->pkg < UV_PKGS ? u->pkg[in->pkg].eff : NULL;
    if (!e || in->handle < 0 || SM_ENV_ONCE("SM_ULTFX_NOGROUP")) return;
    const UltEffHandle *hd = &e->h[in->handle];
    if (emodel_rig_start(u, (UvInst *)in)) return;   // (PB-W-UFX-MODELS2: the elements ride the model's joints, ult_vfx_emodel.inc)
    for (u32 k = 0; k < hd->nextra; k++) {
        UvInst *s = inst_start(u, in->pkg, in->handle);
        if (!s) return;
        const u32 seed = s->seed;
        *s = *in;
        s->seed = seed;
        s->mdl = 0;   // (the model is the main instance's)
        s->set = hd->extra[k];
        s->end = set_end(e, s->set, strcmp(u->pkg[in->pkg].name, "common") != 0 && strncmp(u->pkg[in->pkg].name, "stage", 5) != 0);
        s->cause = 0;
    }
}

// A hit's native description for the house's HIT event (VfxHouseSetup.native): the hitbox's collision attr (low word of its hash40) and
// its ATTACK_SOUND_LEVEL (S 0, M 1, L 2, LL 3).
void ult_vfx_hit_native(const Entity *atk, s32 hitbox, u32 out[2])
{
    out[0] = out[1] = 0;
    if (hitbox < 0 || hitbox >= SM_HITBOXES) return;
    u64 a = atk->kind == SM_KIND_ARTICLE ? ult_cart(atk)->hb_attr[hitbox] : ult_cext(atk)->hb_attr[hitbox];
    out[0] = (u32)a;
    out[1] = (atk->hit.hb[hitbox].sound >> 8) & 3u;
    if (atk->kind == SM_KIND_ARTICLE && ult_weapon_no_hit_set(atk->art.kind)) out[1] |= ULT_HIT_WEAPON_NO_SET;   // (claim ult.vfx.weapon-no-hit-set)
    if (atk->hit.hb[hitbox].flags & ULT_HBF_NO_HITSET) out[1] |= ULT_HIT_NO_SET;   // (claim ult.vfx.no-hitlag-no-set: no set drawn, the attribute kept for its repeats)
}

bool ult_vfx_hit_ghost(const HitEvent *he, Vec3 *centre, f32 *radius, u32 native[2])
{
    if (!he || he->game[ULT_EV_ITEM] <= 0) return false;   // (a weapon's hit)
    u32 xy = (u32)he->game[ULT_EV_GHOST_XY], z = (u32)he->game[ULT_EV_GHOST_Z];
    *centre = (Vec3){ (f32)(s16)(u16)xy / 32.0F, (f32)(s16)(u16)(xy >> 16) / 32.0F, (f32)(s16)(u16)z / 32.0F };
    *radius = (f32)((z >> 18) & 0xFF) / 8.0F;
    native[0] = (u32)he->game[ULT_EV_GHOST_ATTR];
    native[1] = ((z >> 16) & 3u) | (z & ULT_GHOST_Z_WEAPON_NO_SET ? ULT_HIT_WEAPON_NO_SET : 0u);
    return true;
}

// The ghost's sweep start (ULT_EV_GHOST_PREV, its z the centre's): Bayonetta's bullets, Mega Man's lemons, the fireballs move several units a frame, and the
// game's contact lies along the sweep (fx sweep bayonetta/nb 2279: the game's spark at x -3.1, the bullet's end centre -16.0; claim ult.vfx.hit-contact)
bool ult_vfx_hit_ghost_prev(const HitEvent *he, Vec3 *prev)
{
    if (!he || he->game[ULT_EV_ITEM] <= 0 || SM_ENV_ONCE("SM_ULTFX_GHOSTUNSWEPT")) return false;
    u32 xy = (u32)he->game[ULT_EV_GHOST_PREV], c = (u32)he->game[ULT_EV_GHOST_XY], z = (u32)he->game[ULT_EV_GHOST_Z];
    if (xy == c) return false;
    *prev = (Vec3){ (f32)(s16)(u16)xy / 32.0F, (f32)(s16)(u16)(xy >> 16) / 32.0F, (f32)(s16)(u16)z / 32.0F };
    return true;
}

// Yoshi's guard is his egg: no bubble (Eden shots of a held shield, pb_u_models_b/yoshi_shield 341 .. 354; claim ult.yoshi.guard-egg). SM_ULT_NOGUARDEGG=1: the bubble.
static bool ult_vfx_no_bubble(const World *w, const Entity *e)
{
    const UltChar *c = ult_char(w, e);
    return c && c->base.name && !strcmp(c->base.name, "yoshi") && !SM_ENV_ONCE("SM_ULT_NOGUARDEGG");
}

// The hit's contact point, the game's pair rule (claim ult.vfx.hit-contact, ult_vfx_rules.h ult_vfx_hit_contact): the hitbox as the hit test sweeps it (a sphere from its
// last centre, a capsule's two ends) against the hurtbox capsule at their stored sizes. SM_ULTFX_OLDCONTACT=1: the house's point (the sphere's surface toward the hurtbox).
static bool ult_vfx_hit_contact_pt(const World *w, const Entity *atk, const Hitbox *hb, const Entity *vic, const Hurtbox *hu, Vec3 *out)
{
    (void)w, (void)vic;
    if (SM_ENV_ONCE("SM_ULTFX_OLDCONTACT")) return false;
    const bool cap = hb->shape == SM_SHAPE_CAPSULE;
    // (ult_hit.h ult_hb_contact_from: the last centre, or a weapon's first-record safe-position point; OFF: a spent weapon's centre from the log, unswept)
    const bool first_unswept = hb->state == SM_HB_FIRST && atk->kind == SM_KIND_ARTICLE && SM_ENV_ONCE("SM_ULTFX_FIRSTUNSWEPT");
    const Vec3 s0 = cap ? hb->pos_prev : hb->state == SM_HB_OFF || first_unswept ? hb->pos : ult_hb_contact_from(atk, hb);
    const float a0[3] = { s0.x, s0.y, s0.z }, a1[3] = { hb->pos.x, hb->pos.y, hb->pos.z };
    const float wa[3] = { hu->wa.x, hu->wa.y, hu->wa.z }, wb[3] = { hu->wb.x, hu->wb.y, hu->wb.z };
    float p[3];
    if (!ult_vfx_hit_contact(cap, a0, a1, hb->radius, wa, wb, hu->radius, p)) return false;
    *out = (Vec3){ p[0], p[1], p[2] };
    return true;
}

static bool ult_vfx_old_bubble(void);

void ult_vfx_house_setup(VfxHouseSetup *hs)
{
    hs->contact[SM_GAME_ULTIMATE] = ult_vfx_hit_contact_pt;
    hs->no_bubble[SM_GAME_ULTIMATE] = ult_vfx_no_bubble;
    hs->native[SM_GAME_ULTIMATE] = ult_vfx_hit_native;
    hs->ghost[SM_GAME_ULTIMATE] = ult_vfx_hit_ghost;
    hs->ghost_prev[SM_GAME_ULTIMATE] = ult_vfx_hit_ghost_prev;
    hs->hit_rot[SM_GAME_ULTIMATE] = ult_vfx_hit_rot;
    // (the landing smoke is the motion scripts' LANDING_EFFECT; the house's derived landing doubled it: tools/ult_fxcmp.py, round 2)
    hs->redirect[SM_GAME_ULTIMATE] = VFXH_OWN(VFXH_EV_HIT) | VFXH_OWN(VFXH_EV_SHIELD) | VFXH_OWN(VFXH_EV_CLANK) | VFXH_OWN(VFXH_EV_DASH) | VFXH_OWN(VFXH_EV_KO);
    hs->own[SM_GAME_ULTIMATE] = VFXH_OWN(VFXH_EV_LAND);
    // (PT1221-LOOKS: the bubble is the game's SYS_SHIELD, sized and coloured in shield_bubble_prep; SM_ULTFX_OLDBUBBLE=1: the house's stand-in as before)
    if (!ult_vfx_old_bubble()) hs->own[SM_GAME_ULTIMATE] |= VFXH_OWN_BUBBLE;
}

// A collision attr's effect (claim ult.vfx.hit-effects, tier 4: the names are ef_common's, the pairing is by name; which of S / M / L the
// game picks for a level is read off the names only): the handle for attr word `attr` at sound level `lv`, NULL when no set is known.
static const char *attr_effect(u32 attr, u32 lv)
{
    static const struct { const char *attr, *s, *m, *l; } k[] = {
        { "normal", "sys_hit_normal_s", "sys_hit_normal", "sys_hit_normal_l" },
        { "cutup", "sys_hit_cut", "sys_hit_cut", "sys_hit_cut" },
        { "fire", "sys_hit_fire_s", "sys_hit_fire", "sys_hit_fire" },
        { "elec", "sys_hit_elec_s", "sys_hit_elec", "sys_hit_elec" },
        { "ice", "sys_hit_ice_s", "sys_hit_ice", "sys_hit_ice" },
        { "sting", "sys_hit_sting", "sys_hit_sting", "sys_hit_sting" },
        // PB-E3-SW (claim ult.vfx.attr-variant-sets): a variant attr takes its base's set: sting_flash (Sephiroth's Scintilla burst, edge_flash: SYS_HIT_STING in
        // sp_edge_octa_hit 366 .. 391, sp_edge_ctr_d). Other variants met in the logs (the Hero's SYS_HIT_POISON) have sets of their own; curse_poison is below
        { "sting_flash", "sys_hit_sting", "sys_hit_sting", "sys_hit_sting" },
        { "magic", "sys_hit_magic_s", "sys_hit_magic", "sys_hit_magic" },
        { "purple", "sys_hit_purple_s", "sys_hit_purple", "sys_hit_purple" },
        // Joker's fire (collision_attr_curse_poison) hits with the purple set (fxsweep jack 2578 / 2579: SYS_HIT_PURPLE_S, size 0.559 / 0.598 for 1.0 damage: the normal attrs' size
        // table, not the elements'); SYS_HIT_CURSE is the curse's own puff at each later damage (ult_curse.c, status_fx). PT1221
        { "curse_poison", "sys_hit_purple_s", "sys_hit_purple", "sys_hit_purple" },
        { "aura", "sys_hit_aura_s", "sys_hit_aura", "sys_hit_aura" },
        { "rush", "sys_hit_rush", "sys_hit_rush", "sys_hit_rush" },
        // claim ult.vfx.paralyze-hit (round 30b, sp_szerosuit_para_hit 377): the Paralyzer's hit asks for SYS_DAMAGE_PARALYSIS alone (world place, size 1), no hit set, no repeats
        { "paralyze", "sys_damage_paralysis", "sys_damage_paralysis", "sys_damage_paralysis" },
        { "water", "sys_hit_normal_s", "sys_hit_normal", "sys_hit_normal_l" },
        { "coin", "sys_s_jump", "sys_s_jump", "sys_s_jump" },   // Mario's up special's hits (the log: SYS_S_JUMP, none for the last)
    };
    static u32 key[sizeof k / sizeof k[0]];
    static bool init;
    if (!init) {
        for (u32 i = 0; i < sizeof k / sizeof k[0]; i++) {
            char n[64];
            snprintf(n, sizeof n, "collision_attr_%s", k[i].attr);
            key[i] = (u32)ult_hash40(n);
        }
        init = true;
    }
    for (u32 i = 0; i < sizeof k / sizeof k[0]; i++)
        if (key[i] == attr) return lv == 0 ? k[i].s : lv == 1 ? k[i].m : k[i].l;
    if (attr == 0x9c885634u) return "sys_s_jump";   // Mario's up special's multi-hit attr (hash40 low word; its name is not known), whatever the damage (claim ult.vfx.hit-effects)
    return NULL;
}

// A hit set's request size and size class (S 0, M 1, L 2), the game's rule (claim ult.vfx.hit-size-table, PB-X-HITFX): size = clamp(b + a d, min, max) with d the hit's
// damage before the 1v1 multiplier, S below the first threshold, L from the second; two tables in battle_object.prc (unlabelled keys), one for the normal attrs
// and one for fire, elec, ice, aura, purple, magic and taiyo_hit: (a, b, min, max, M from, L from) = (0.037, 0.52, 0.5, 1.1, 0.7, 1.0) and (0.04, 0.45, 0.5, 1.3, 0.8, 1.2).
// ref: main 13.0.2 sub_3fb290 (the attr switch picks the table; Effect.req's size), its caller sub_3fd0b0 (the tables at the param object's +0x1a0 / +0x1b8).
// It replaces the fits of claims ult.vfx.hit-size (0.52 + 0.0308 d with the 1v1 damage: 0.037 / 1.2), ult.vfx.hit-size-cap, ult.vfx.fire-elec-level and the guessed
// 6.6 / 13 / 10 % class boundaries. SM_ULT_OLDHITSIZE=1: the old fits.
static f32 hit_req_size(const World *w, const SimEvent *ev, u32 *lv)
{
    static const char *const kElem[] = { "fire", "elec", "ice", "aura", "purple", "magic", "taiyo_hit" };
    static u32 elem_key[sizeof kElem / sizeof kElem[0]];
    static bool init;
    if (!init) {
        for (u32 i = 0; i < sizeof kElem / sizeof kElem[0]; i++) {
            char n[64];
            snprintf(n, sizeof n, "collision_attr_%s", kElem[i]);
            elem_key[i] = (u32)ult_hash40(n);
        }
        init = true;
    }
    bool elem = false;
    for (u32 i = 0; ev->nargs >= 9 && i < sizeof kElem / sizeof kElem[0]; i++) elem |= ev->args[7] == elem_key[i];
    static const u64 kKeys[2][6] = { { 0x117e9b3582ull, 0x112a8367c4ull, 0x1176e209f3ull, 0x114aef36aaull, 0x135d2f04a3ull, 0x139ca1db63ull },
                                     { 0x16a568e4a4ull, 0x16f170b6e2ull, 0x16ad11d8d5ull, 0x16911ce78cull, 0x186f25be36ull, 0x18aeab61f6ull } };
    static const f32 kDef[2][6] = { { 0.037F, 0.52F, 0.5F, 1.1F, 0.7F, 1.0F }, { 0.04F, 0.45F, 0.5F, 1.3F, 0.8F, 1.2F } };
    f32 p[6];
    const Entity *v = w && ev->entity >= 0 && ev->entity < w->nentities ? &w->entities[ev->entity] : NULL;
    bool ult = v && v->kind == SM_KIND_FIGHTER && v->game == SM_GAME_ULTIMATE;
    for (u32 k = 0; k < 6; k++) {
        p[k] = ult ? ult_bo_hash(w, v, kKeys[elem][k]) : 0.0F;
        if (p[k] == 0.0F) p[k] = kDef[elem][k];
    }
    f32 d = ev->nargs >= 10 ? fbits(ev->args[9]) : 0.0F, r = w ? ult_damage_taken_mul(w) : 1.0F;
    if (r > 0.0F) d /= r;
    f32 s = p[0] * d + p[1];
    if (s > p[3]) s = p[3];
    if (s < p[2]) s = p[2];
    *lv = s >= p[5] ? 2U : s >= p[4] ? 1U : 0U;
    return s;
}

// A hit set's random place offset (claim ult.vfx.hit-rand-ofs, ult_vfx_rules.h ult_vfx_hit_rand_kind): battle_object.prc's (rush_)hit_effect_rand_ofs_x/y/z times
// a draw in [-1, 1) per axis. The game's draw is its effect RNG; ours a hash of the hit, so the sets spread as far as the game's but not to the same places.
// SM_ULTFX_NOHITRAND=1: none (the old contact place).
static void hit_rand_ofs(const World *w, const SimEvent *ev, f32 out[3])
{
    static const u64 kKey[2][3] = { { 0x1517031174ull, 0x15600421e2ull, 0x15f90d7058ull }, { 0x1a47147064ull, 0x1a301340f2ull, 0x1aa91a1148ull } };
    static const f32 kDef[2][3] = { { 2.0F, 2.0F, 0.0F }, { 7.0F, 7.0F, 0.0F } };
    out[0] = out[1] = out[2] = 0.0F;
    const int kind = ult_vfx_hit_rand_kind(ev->args[7]);
    if (!kind || SM_ENV_ONCE("SM_ULTFX_NOHITRAND")) return;
    const Entity *v = w && ev->entity >= 0 && ev->entity < w->nentities ? &w->entities[ev->entity] : NULL;
    const bool ult = v && v->kind == SM_KIND_FIGHTER && v->game == SM_GAME_ULTIMATE;
    for (u32 k = 0; k < 3; k++) {
        f32 m = ult ? ult_bo_hash(w, v, kKey[kind - 1][k]) : 0.0F;
        if (m == 0.0F && k < 2) m = kDef[kind - 1][k];
        out[k] = m * ult_vfx_hit_rand(ev->tick, (u32)ev->entity, ev->seq, k);
    }
}

// The handle a house event asks for, by name.
static const char *house_name(const SimEvent *ev, const World *w)
{
    switch (ev->kind) {
    case VFXH_EV_HIT: {
        // the set's size class follows the request size (hit_req_size), not the hitbox's sound level
        u32 lv = ev->args[8] & 0xFFu;   // (bit 8: ULT_HIT_NO_SET)
        if (ev->nargs >= 10 && !SM_ENV_ONCE("SM_ULT_OLDHITSIZE")) (void)hit_req_size(w, ev, &lv);
        else if (ev->nargs >= 10) {
            f32 d = fbits(ev->args[9]);
            lv = d < 6.6F ? 0 : d < 13.0F ? 1 : 2;
        }
        const char *by_attr = ev->nargs >= 9 ? attr_effect(ev->args[7], lv) : NULL;
        // (the old fit, claim ult.vfx.fire-elec-level: fire and electric small up to 7.6 %, medium from 12.6 %, the boundary 10 % a guess)
        if (by_attr && ev->nargs >= 10 && SM_ENV_ONCE("SM_ULT_OLDHITSIZE") && (!strncmp(by_attr, "sys_hit_fire", 12) || !strncmp(by_attr, "sys_hit_elec", 12))) by_attr = attr_effect(ev->args[7], fbits(ev->args[9]) < 10.0F ? 0U : 1U);
        if (by_attr) return by_attr;
        u32 el = ev->args[0] & 0xFF, st = (ev->args[0] >> 8) & 3;
        bool big = st >= 1;
        switch (el) {
        case VFXH_EL_FIRE: return big ? "sys_hit_fire" : "sys_hit_fire_s";
        case VFXH_EL_ELEC: return big ? "sys_hit_elec" : "sys_hit_elec_s";
        case VFXH_EL_ICE: return big ? "sys_hit_ice" : "sys_hit_ice_s";
        case VFXH_EL_SLASH: return "sys_hit_cut";
        case VFXH_EL_DARK: return big ? "sys_hit_purple" : "sys_hit_purple_s";
        case VFXH_EL_AURA: return big ? "sys_hit_aura" : "sys_hit_aura_s";
        default: return st >= 2 ? "sys_hit_normal_l" : st == 1 ? "sys_hit_normal" : "sys_hit_normal_s";
        }
    }
    case VFXH_EV_SHIELD: return "sys_shield_damage";
    case VFXH_EV_CLANK: return "sys_hit_normal_s";
    case VFXH_EV_LAND: return "sys_landing_smoke";
    case VFXH_EV_DASH: return "sys_dash_smoke";
    default: return NULL;
    }
}

// ---- the fighters' effect scripts ----------------------------------------------------------------------------------
//
// A motion's effect_* script (ACMD, extracted by ultx acmd; ult_match.c keeps it as UltMotionDef.effect) is read here, never run by the sim:
// each display tick `ult_vfx_derive` takes every fighter's motion and frame, finds the script's commands whose time lies in the frames
// this tick advanced over, and turns the effect-starting ones into UVFX_EV_EFFECT events (rollback bookkeeping as for the house's).
// The script is read by a small stateless walk (its waits give each command's frame; conditions are taken as true; loops run their count),
// so a resimulation derives the same events. Divergence ult.vfx.partial.

#define UV_BONE_ARTJ (-3)   // UvInst.bone: a joint of the owner's motion-follow article (UvInst.artj, inst_bone)
enum { UC_EFFECT, UC_OFF_KIND, UC_DETACH, UC_SET_COLOR, UC_SET_ALPHA, UC_SET_RATE, UC_TRAIL_ON, UC_TRAIL_OFF, UC_FLASH, UC_COL_NORMAL, UC_LASTOP, UC_QUAKE, UC_COLDEPTH, UC_QUAKE_STOP, UC_MCAM, UC_FILL, UC_FILL_OFF, UC_BG_HIDE, UC_SCREEN };   // (FLASH: PB-MISS-AUDIT; LASTOP: PB-U-FXNAT)
// UC_LASTOP's sub-operation (the def's flags): the effect natives' commands that adjust the last request or the screen's lines (claim ult.lua.fx-last-ops)
enum { LO_SYNC = 1, LO_ZOFF, LO_NOROFF, LO_POSTLINE, LO_POSTLINE_OFF, LO_KEEP_LAST, LO_KILL_KEPT };   // (KEEP_LAST / KILL_KEPT: a frame code's kept handle, a[5] its slot: ult_vfx_kamui.inc)
// (PLACED, PT1219: an OFF_KIND that also ends the requester's placed-once requests of that kind, found by req_ent: a weapon's kill list)
enum { UF_LAND = 1u << 16, UF_PLACED = 1u << 17 };
enum { SCR_FILL = 1, SCR_CANCEL, SCR_HIDE, SCR_REMOVE };   // UltVfx.scr ops (REMOVE: remove_screen, every slot its kind filled)   // (a LANDING_EFFECT start: dropped while the requester's status code has disabled them, UFX_NO_LANDING; carried past the u16 command flags)
enum { UF_FOLLOW = 1, UF_POSONLY = 2, UF_FLIP = 4, UF_FOOT = 8, UF_WORLD = 16, UF_ART = 32, UF_SOFT = 64, UF_SCRIPT = 128, UF_FXREQ = 256, UF_BRANCH = 512, UF_KEEP = 1024, UF_WORK = 2048, UF_ARTJ = 4096, UF_LIN = 8192, UF_JFR = 16384, UF_XFR = 32768 };   // JFR / XFR: a placed-once request's last argument (claim ult.vfx.effect-frame-flag)
//   // LIN (a colour command): its colour is linear, the game's (stored encoded, UvInst.tenc)   // ARTJ: the joint is one of the owner's motion-follow article's (derive_follow_art)   // WORK (a command's def only, never in an event): its effect is a work's value (UvCmd.wk)   // KEEP: stands until killed, its looping emitters start over (Lucario's aura, derive_aura)   // BRANCH: (ground effect, air effect, joint, ...) picked by the situation   // FXREQ: the status code's request (ult_fxreq.h)   // SCRIPT: a fighter's effect_* script command (PB-NOTES-D)   // SOFT (a kill): the effect lives on a few frames (the shield bubble through a dodge's first ticks)
//    // WORLD: the offset is a world position (status_fx's KO)

typedef struct UvCmdDef { const char *name; u8 kind; u16 flags; } UvCmdDef;
static const UvCmdDef kCmds[] = {
    { "macros::EFFECT", UC_EFFECT, 0 },
    { "macros::EFFECT_ALPHA", UC_EFFECT, 0 },
    { "macros::EFFECT_FLIP", UC_EFFECT, UF_FLIP },
    { "macros::EFFECT_FLIP_ALPHA", UC_EFFECT, UF_FLIP },
    { "macros::EFFECT_FOLLOW", UC_EFFECT, UF_FOLLOW },
    { "macros::EFFECT_FOLLOW_ALPHA", UC_EFFECT, UF_FOLLOW },
    { "macros::EFFECT_FOLLOW_NO_STOP", UC_EFFECT, UF_FOLLOW },
    // claim ult.vfx.follow-rnd-arg11: EFFECT_FOLLOW_RND (Fox's down smash impact, 184 calls) and EFFECT_FOLLOW_arg11 (83) take EFFECT_FOLLOW's nine numbers, then the random
    // ranges (not read: the rotation stays the request's); the game logged both as ordinary follow requests (round 27, ult27_fox 884)
    { "macros::EFFECT_FOLLOW_RND", UC_EFFECT, UF_FOLLOW },
    { "macros::EFFECT_FOLLOW_arg11", UC_EFFECT, UF_FOLLOW },
    { "macros::EFFECT_FOLLOW_NO_SCALE", UC_EFFECT, UF_FOLLOW },
    { "macros::EFFECT_FOLLOW_FLIP", UC_EFFECT, UF_FOLLOW | UF_FLIP },
    { "macros::EFFECT_FOLLOW_FLIP_ALPHA", UC_EFFECT, UF_FOLLOW | UF_FLIP },
    // PT1230b (claim ult.vfx.follow-flip-rnd): EFFECT_FOLLOW_FLIP_RND is EFFECT_FOLLOW_FLIP's effect pair, joint and seven numbers, then EFFECT_FOLLOW_RND's six random
    // ranges, the terminate flag and the EF_FLIP_* axis. Its only five calls are Kirby's down air (the SYS_SPIN_WIND twirls round his body, frames 17 .. 21); the game
    // logs them as follow requests with the drawn offsets and angles (pt_kirby_dair 368 .. 372). Unread, the twirls were never asked for.
    { "macros::EFFECT_FOLLOW_FLIP_RND", UC_EFFECT, UF_FOLLOW | UF_FLIP },   // (SM_ULTFX_NOFLIPRND=1: not read, as before)
    { "macros::EFFECT_FOLLOW_NO_STOP_FLIP", UC_EFFECT, UF_FOLLOW | UF_FLIP },
    { "macros::EFFECT_FLW_POS", UC_EFFECT, UF_FOLLOW | UF_POSONLY },
    { "macros::EFFECT_FLW_POS_NO_STOP", UC_EFFECT, UF_FOLLOW | UF_POSONLY },
    { "macros::EFFECT_FLW_UNSYNC_VIS", UC_EFFECT, UF_FOLLOW },
    { "macros::EFFECT_FLW_POS_UNSYNC_VIS", UC_EFFECT, UF_FOLLOW | UF_POSONLY },
    { "macros::FOOT_EFFECT", UC_EFFECT, UF_FOOT },
    { "macros::FOOT_EFFECT_FLIP", UC_EFFECT, UF_FOOT | UF_FLIP },
    { "macros::LANDING_EFFECT", UC_EFFECT, UF_FOOT },
    { "macros::LANDING_EFFECT_FLIP", UC_EFFECT, UF_FOOT | UF_FLIP },
    // PB-MISS-AUDIT (claim ult.vfx.more-commands): the commands the audit found no reader for, whose leading arguments are EFFECT's / LANDING_EFFECT's
    // (DOWN_EFFECT: LANDING_EFFECT's sixteen; EFFECT_COLOR / EFFECT_ATTR: EFFECT's, then a colour / an attribute, not read; EFFECT_FOLLOW_COLOR: EFFECT_FOLLOW's, then a
    // colour, not read; EFFECT_BRANCH_SITUATION: an air and a ground effect, then EFFECT's joint and numbers)
    { "macros::DOWN_EFFECT", UC_EFFECT, UF_FOOT },
    { "macros::EFFECT_COLOR", UC_EFFECT, 0 },
    { "macros::EFFECT_ATTR", UC_EFFECT, 0 },
    { "macros::EFFECT_FOLLOW_COLOR", UC_EFFECT, UF_FOLLOW },
    // PT1230b ULT-YOSHI (claim ult.vfx.effect-variation): EFFECT_VARIATION / EFFECT_FOLLOW_VARIATION are EFFECT's / EFFECT_FOLLOW's arguments, then a variation (the
    // costume colour work); the effect named is a base the variation completes (variation_effect). Yoshi's alone (3 calls): his egg's shell pieces, tamago_kakera
    { "macros::EFFECT_VARIATION", UC_EFFECT, 0 },
    { "macros::EFFECT_FOLLOW_VARIATION", UC_EFFECT, UF_FOLLOW },
    // PB-E12-SAMUS (claim ult.vfx.follow-light): EFFECT_FOLLOW_LIGHT is EFFECT_FOLLOW's nine numbers, then the dynamic light (flag, rgb, frames, ...); the effect is the
    // request (Samus's charge-shot hold and Screw Attack's ball, 162 calls in the audit). The light itself (EFFECT_LIGHT_END's fade) is not drawn.
    { "macros::EFFECT_FOLLOW_LIGHT", UC_EFFECT, UF_FOLLOW },
    { "macros::EFFECT_BRANCH_SITUATION", UC_EFFECT, UF_BRANCH },
    // PB-E2-LU (claim ult.lucario.aura-effect): the specializer's aura request in Lucario's aura scripts, EFFECT_FOLLOW's arguments; the effect stands until the aura changes
    { "FighterSpecializer_Lucario::req_aura_effect", UC_EFFECT, UF_FOLLOW | UF_KEEP },
    { "macros::EFFECT_OFF_KIND", UC_OFF_KIND, 0 },
    { "macros::EFFECT_DETACH_KIND", UC_DETACH, 0 },
    // PB-E2-CL (claim ult.vfx.work-effect-kind): the *_WORK forms name their effect by a work, the script's `WorkModule::get_int64(self, id)` passed as the
    // first argument (scan_script keeps the id, emit_script_cmds reads the effect: ult_vfx_rules.h ult_vfx_work_effect); the rest are the plain command's.
    // Cloud's, the Hero's, Banjo's, Bayonetta's and Mii Swordfighter's sword flares and arcs (389 calls in 5 modules). EFFECT_WORK_R / EFFECT_COLOR_WORK name their effect plainly and take the
    // rotation / colour from works (not read: zero rotation, no colour).
    { "macros::EFFECT_WORK", UC_EFFECT, UF_WORK },
    { "macros::EFFECT_FOLLOW_WORK", UC_EFFECT, UF_FOLLOW | UF_WORK },
    { "macros::EFFECT_FOLLOW_RND_WORK", UC_EFFECT, UF_FOLLOW | UF_WORK },
    { "macros::EFFECT_OFF_KIND_WORK", UC_OFF_KIND, UF_WORK },
    { "macros::EFFECT_DETACH_KIND_WORK", UC_DETACH, UF_WORK },
    { "macros::EFFECT_WORK_R", UC_EFFECT, 0 },
    { "macros::EFFECT_COLOR_WORK", UC_EFFECT, 0 },
    { "macros::LAST_EFFECT_SET_COLOR", UC_SET_COLOR, 0 },
    // PB-E6-INK (claim ult.vfx.work-colour): the last request's particles tinted (EffectModule::set_rgb_partial_last); 280 calls in 41 modules, Inkling's from work
    // floats (scan_script keeps the let-bound get_float's id, emit_script_cmds reads the colour: ult_vfx_rules.h ult_vfx_work_colour)
    { "macros::LAST_PARTICLE_SET_COLOR", UC_SET_COLOR, UF_LIN },
    { "macros::LAST_EFFECT_SET_ALPHA", UC_SET_ALPHA, 0 },
    { "macros::LAST_EFFECT_SET_RATE", UC_SET_RATE, 0 },
    { "macros::AFTER_IMAGE4_ON", UC_TRAIL_ON, 0 },   // (PB-NOTES-D: the sword trails, ult_vfx_pbnd_trail.inc; the compiler drops the dump's _arg29)
    { "macros::AFTER_IMAGE_OFF", UC_TRAIL_OFF, 0 },
    // PB-MISS-AUDIT (claim ult.vfx.flash): the fighter's colour blend. (self, [frames,] r, g, b, a); flags 1: with a fade (the frames first), 2: the burn colour
    { "macros::FLASH", UC_FLASH, 0 },
    { "macros::FLASH_NO_STOP", UC_FLASH, 0 },
    { "macros::FLASH_FRM", UC_FLASH, 1 },
    { "macros::COL_NORMAL", UC_COL_NORMAL, 0 },
    { "macros::BURN_COLOR", UC_FLASH, 2 },
    { "macros::BURN_COLOR_FRAME", UC_FLASH, 3 },
    { "macros::BURN_COLOR_NORMAL", UC_COL_NORMAL, 2 },
    // ENTRY-FX (claim ult.vfx.flash-depth-influence): the colour blend at its full alpha while the script has turned the camera's depth influence off
    { "ColorBlendModule::set_disable_camera_depth_influence", UC_COLDEPTH, 0 },
    // PB-U-FXNAT (claim ult.lua.fx-last-ops): the EffectModule calls and macros the effect scripts make on the request just made, and the screen's post-effect lines
    { "EffectModule::enable_sync_init_pos_last", UC_LASTOP, LO_SYNC },
    // PT1221 (claim ult.vfx.script-quake): the camera's quake a script asks (macros::QUAKE, its CAMERA_QUAKE_KIND_* constant); an expression script's too (derive_events)
    { "macros::QUAKE", UC_QUAKE, 0 },
    { "macros::QUAKE_STOP", UC_QUAKE_STOP, 0 },
    // PT1230b (claim ult.camera.motion-camera): a game script's motion camera (Kazuya's Heaven's Door and throws: the camera plays camera/fighter/<name>/c<NN>/<file>)
    { "macros::REQ_MOTION_CAMERA", UC_MCAM, 0 },
    // PT1230b ULT-SEPH (claim ult.vfx.screen-fill): the screen kinds' commands. FILL_SCREEN_MODEL_COLOR(slot, fade frames, r, g, b, r2, g2, b2, a, b, layer, prio) fills
    // the models of a layer (EffectScreenLayer GROUND 0: the stage and its background, CHAR 1: the fighters) with a colour, CANCEL_FILL_SCREEN(slot, frames) fades the
    // slot out; BACK_GROUND_EFFECT_STAGE_SET_HIDING_FOR_DIRECTION(hide, ...) hides the stage's background behind a background effect
    { "macros::FILL_SCREEN_MODEL_COLOR", UC_FILL, 0 },
    { "macros::CANCEL_FILL_SCREEN", UC_FILL_OFF, 0 },
    { "macros::BACK_GROUND_EFFECT_STAGE_SET_HIDING_FOR_DIRECTION", UC_BG_HIDE, 0 },
    // the effect scripts' own screen requests (Sephiroth's effect_specialnstart frame 100: edge_fire3_screen1, the Gigaflare's charge; Kazuya's demon_ragedrive_bg;
    // the Final Smashes' bg_*_final): flags 0 req_screen(kind, ...), 1 remove_screen(kind, frames)
    { "EffectModule::req_screen", UC_SCREEN, 0 },
    { "EffectModule::remove_screen", UC_SCREEN, 1 },
    // PT1231 ULT-FXMISC (claim ult.vfx.global-back-ground): a background effect locked to the camera behind the stage (EFFECT_GLOBAL_BACK_GROUND_CUT_IN_CENTER_POS(effect,
    // x, y, z, rx, ry, rz, size, ...): the critical hit's SYS_BG_CRITICALHIT in common effect_BGCriticalHit / 2). No joint: the event's joint is UB_GBG and the instance
    // is placed each frame from the camera (gbg_place). The plain EFFECT_GLOBAL_BACK_GROUND (the Final Smashes, 191 calls) and _CENTER_TOP_NODE are not compared: unread.
    { "macros::EFFECT_GLOBAL_BACK_GROUND_CUT_IN_CENTER_POS", UC_EFFECT, 0 },
    { "macros::LAST_EFFECT_SET_OFFSET_TO_CAMERA_FLAT", UC_LASTOP, LO_ZOFF },
    { "EffectModule::set_disable_render_offset_last", UC_LASTOP, LO_NOROFF },
    { "EffectModule::request_post_effect_line_circle", UC_LASTOP, LO_POSTLINE },
    { "EffectModule::remove_post_effect_line", UC_LASTOP, LO_POSTLINE_OFF },
};
#define UV_NCMDS (sizeof kCmds / sizeof kCmds[0])

static const UvCmdDef *cmd_of(u32 crc)
{
    static int nofr = -1;
    if (nofr < 0) nofr = SM_ENV_ONCE("SM_ULTFX_NOFLIPRND") != NULL;
    if (nofr && crc == ult_crc32("macros::EFFECT_FOLLOW_FLIP_RND", 30)) return NULL;
    static u32 key[UV_NCMDS];
    static bool init;
    if (!init) {
        for (u32 i = 0; i < UV_NCMDS; i++) key[i] = ult_crc32(kCmds[i].name, strlen(kCmds[i].name));
        init = true;
    }
    for (u32 i = 0; i < UV_NCMDS; i++)
        if (key[i] == crc) return &kCmds[i];
    return NULL;
}

static f32 s_keep_size = 1.0F;   // the size a UF_KEEP request is scaled by (derive_aura sets it around its scripts)
static u32 s_cmd_flags;          // flags added to every command emit_script_cmds makes (derive_common: UF_KEEP, its colour outlives the status)
static bool s_cmd_keep_col;      // derive_common of an element hit's kind: UF_KEEP for the colour commands alone (its effects are one-shots: claim ult.vfx.elem-hit-common)
static u64 s_cmd_com;            // derive_common: the common effect kind whose script is being walked (its FLASH commands carry it, UC_FLASH a[6] a[7])
static const char *s_held_agent;  // derive_held_art: the held article whose script emit_script_cmds runs on its owner ("inkling_brush"; work_colour), NULL none
static u32 a_tag(const u32 *a, u32 n, u32 k);
// PB-E2-GR (claim ult.vfx.raw-effect-cmd): a raw `effect!(self, MA_MSC_CMD_..., args...)` call, the form the script dumps keep for a command with no
// macros:: wrapper; the constant names the command and the macro's own arguments follow it (UvCmd.k0 = 1). Read: MA_MSC_CMD_EFFECT_AFTER_IMAGE3_ON
// (lua_const 0x2720; 23 calls: Greninja 13 -- his smashes', forward air's and side special's sword trails --, Kirby 4, Marth 2, Villager 2, Shulk 2),
// whose arguments are AFTER_IMAGE4_ON_arg29's first 26 (tex1, tex2, length, joint1, x1, y1, z1, joint2, x2, y2, z2, ...). The others
// (MA_MSC_EFFECT_SET_SYNC_SCALE, MA_MSC_EFFECT_REMOVE_COMMON) stay unbound.
static const UvCmdDef *raw_cmd_of(const u32 *a, u32 n)
{
    static const UvCmdDef kTrail3 = { "effect!/MA_MSC_CMD_EFFECT_AFTER_IMAGE3_ON", UC_TRAIL_ON, 0 };
    static u32 crc;
    if (!crc) crc = ult_crc32("effect!", 7);
    if (n < 7 || a[0] != crc || a_tag(a, n, 1) != ULT_ARG_CONST) return NULL;
    return a[3 + 2 + 1] == 0x2720u && !SM_ENV_ONCE("SM_ULTFX_NORAWCMD") ? &kTrail3 : NULL;
}

// The k-th argument of a command (the op's args: name, target, flags, then (tag << 24 | high byte, low word) pairs; k = 0 is `self`).
static u32 a_tag(const u32 *a, u32 n, u32 k) { return 3 + 2 * k < n ? a[3 + 2 * k] >> 24 : ULT_ARG_NONE; }
static u64 a_hash(const u32 *a, u32 n, u32 k) { return 3 + 2 * k + 1 < n ? ((u64)(a[3 + 2 * k] & 0xFF) << 32) | a[3 + 2 * k + 1] : 0; }
static f32 a_num(const u32 *a, u32 n, u32 k, f32 dflt)
{
    if (3 + 2 * k + 1 >= n) return dflt;
    u32 t = a_tag(a, n, k), v = a[3 + 2 * k + 1];
    if (t == ULT_ARG_FLOAT) return fbits(v);
    if (t == ULT_ARG_INT) return (f32)(s32)v;
    return dflt;
}

typedef struct UvCmd {
    f32 time;                 // the script time (motion frame) the command runs at
    const UvCmdDef *def;
    const u32 *args;
    u32 nargs;
    u32 k0;                   // the arguments' offset: 1 for a raw effect!(self, MA_MSC_CMD_..., ...) call, whose macro arguments follow the command constant
    u32 wk;                   // a *_WORK command: the work id its effect is read from (0 unknown)
    u32 wf[3];                // a colour command's arguments read from work floats: each one's work id + 1 (0: a number in the script)
} UvCmd;

#include "ult_vfx_wait_back.inc"

static bool bone_matrix(const World *w, s32 ent, s16 bone, Mat43 *out);
static void life_line(UltVfx *u, const SimEvent *ev, const char *op, const char *src, const char *name, u64 hash, u64 joint, const f32 pos[3], const f32 rot[3], f32 size);
#include "ult_vfx_pbnd_trail.inc"

// PB-NOTES-D (claim ult.vfx.flip-mirror): a *_FLIP command's last argument is its EF_FLIP_* constant (EF_FLIP_YZ 1, EF_FLIP_ZX 2, EF_FLIP_XY 3; lua_const), the plane
// its effect is mirrored in when the fighter faces left. The first constant from argument k on; 0 none.
static u32 pbnd_flip_axis(const u32 *a, u32 n, u32 k)
{
    for (; 3 + 2 * k + 1 < n; k++)
        if (a_tag(a, n, k) == ULT_ARG_CONST) return a[3 + 2 * k + 1] & 3u;
    return 0;
}

// The missing-request audit's context for scan_script (ult_audit.h): the fighter and the motion whose effect script is walked.
static const char *s_aud_f;
static u64 s_aud_ctx;

// An effect-script command no reader here takes (cmd_of has none): counted by its name (the translator's CRC -> name table).
static void aud_unbound(u32 crc)
{
    const char *nm = ult_acmd_names() ? ult_label(ult_acmd_names(), crc) : NULL;
    char b[24];
    if (!nm) snprintf(b, sizeof b, "crc:%08x", crc), nm = b;
    ult_audit_note(UA_EFFECT, UA_UNBOUND, s_aud_f, s_aud_ctx, nm, 0, "acmd:effect");
}

// Walk script `sc` and collect the effect commands with time in (lo, hi]. Returns the count (at most max).
// PB-W-UFX-MISSING (claim ult.master.sword-aura): Byleth's effect scripts raise FIGHTER_MASTER_INSTANCE_WORK_ID_FLAG_SWORD_REQ_EFFECT_AURA / _OFF_EFFECT_AURA
// (0x200000E4 / E5) as well as his expression scripts; his frame code (main+0xcea160) answers with master_swordaura on "sword1" (an old one killed first) or its kill.
// The sim answers the expression scripts' (ult_ft_fxnat.c); the effect scripts run here, so their flags become the request / kill directly (emit_script_cmds:
// Byleth only, the same flag numbers are other fighters' own work).
static const UvCmdDef kMasterAura[2] = { { "master_swordaura/req", UC_EFFECT, UF_FOLLOW }, { "master_swordaura/off", UC_OFF_KIND, 0 } };
// PB-W-UFX-WEAPONS (claim ult.kamui.transform-scripts): Corrin's scripts raise FIGHTER_KAMUI_INSTANCE_WORK_ID_FLAG_REQ_EFEECT_TRANSFORM_WIND / _OFF_EFEECT_TRANSFORM_WIND
// (0x200000E7 / E8); his frame code answers REQ with the effect script of the motion's own (a table by motion kind: ult_vfx_kamui.inc) and OFF with a kill of
// the handles it kept. Corrin only (emit_script_cmds), as above.
static const UvCmdDef kKamuiTf[2] = { { "kamui_transform/req", UC_EFFECT, 0 }, { "kamui_transform/off", UC_LASTOP, 0 } };
// R3-ULT-FX (claim ult.vfx.palutena-sight-range): Palutena's SPECIAL_N effect scripts raise FIGHTER_PALUTENA_STATUS_SPECIAL_N_FLAG_SIGHT_EFFECT_ON (0x21000011) at frame 7,
// with or without a target; her status code answers on the next frame with PALUTENA_SIGHT_RANGE placed (the game's fx log: fxsweep palutena 2269 ground,
// 3477 air, the same tick as the script's frame 8 requests) 4.78 behind her and 16.7 over her place (17.2 in the air: one height here), turned 90 degrees
// about y toward her facing: the big cyan cone from her toward the target. Palutena only (emit_script_cmds). SM_ULTFX_NOPALSIGHT=1: not asked.
static const UvCmdDef kPalSight = { "palutena_sight_range/req", UC_EFFECT, UF_WORLD };

static u32 scan_script(const Script *sc, f32 lo, f32 hi, UvCmd *out, u32 max)
{
    u32 pc = 0, n = 0, steps = 0;
    f32 t = 0.0F;
    u32 ret[SM_SCRIPT_STACK], sp = 0, lpc[SM_SCRIPT_STACK], lsp = 0;
    s32 lcount[SM_SCRIPT_STACK];
    u8 lsync[SM_SCRIPT_STACK];   // the loop waits for the motion's wrap (wait_loop_sync_mot inside it)
    static int sync_old = -1;
    if (sync_old < 0) sync_old = SM_ENV_ONCE("SM_ULTFX_SYNCLOOP_OLD") != NULL;
    static u32 get_int64_crc, get_float_crc;
    if (!get_int64_crc) get_int64_crc = ult_crc32("WorkModule::get_int64", strlen("WorkModule::get_int64"));
    if (!get_float_crc) get_float_crc = ult_crc32("WorkModule::get_float", strlen("WorkModule::get_float"));
    static u32 on_flag_crc;
    if (!on_flag_crc) on_flag_crc = ult_crc32("WorkModule::on_flag", strlen("WorkModule::on_flag"));
    u32 lwk[SM_SCRIPT_LOCALS];   // the work id a local holds the value of (`let v = WorkModule::get_int64(self, id)`), 0 none
    u32 lwf[SM_SCRIPT_LOCALS];   // the same for `WorkModule::get_float(self, id)`, id + 1 (PB-E6-INK: the ink colour's works), 0 none
    s32 pend = -1;               // a let's slot, waiting for its call
    memset(lwk, 0, sizeof lwk);
    memset(lwf, 0, sizeof lwf);
    while (pc < sc->nwords && steps++ < 6000 && n < max) {
        u32 w0 = sc->words[pc], op = SM_SCRIPT_OP(w0), na = SM_SCRIPT_NARGS(w0);
        const u32 *a = &sc->words[pc + 1];
        u32 next = pc + 1 + na;
        if (next > sc->nwords) break;
        switch (op) {
        case SOP_END: return n;
        case SOP_WAIT_ABS: {
            const f32 t_rel = t;   // (the time the relative waits reached)
            t = na ? fbits(a[0]) : t;
            // claim ult.vfx.sync-loop-frame (PB-X-HITFX): a frame(N) inside a loop synced to the motion fires one frame later than one outside it (at the motion's frame N,
            // not N - 1): Sheik's run FOOT_EFFECT (frame 3 / 12) at the records of frames 3.78 / 12.6 / 3.43 after the wrap, Zelda's (frame 6) at 6.05, never at 2.52 / 11.34 / 5.29
            // (sp_sheik_nrm_nair, sp_sheik_nrm_fair, sp_zelda_nrm_dair_bair); the dash's frame(4) outside a loop fires at frame 3 as before
            for (u32 k = 0; k < lsp && !sync_old; k++)
                if (lsync[k]) { t += 1.0F; break; }
            // claim ult.vfx.wait-abs-past (PB-E5-RYU): a frame(N) more than one frame behind the time the relative waits reached is already past: it does
            // not wait and the time stays (Ryu's Hadoken: `frame 4`, callscript (wait 4, wait 2: SHOT at 9), `frame 8` = WAIT_ABS 7, FOOT_EFFECT SYS_RUN_SMOKE:
            // the game requests the smoke in SHOT's tick, sp_ryu_hadohit 331). One frame behind is round-off of the relative waits and sets the time back
            // (claim ult.vfx.wait-abs-back, Mewtwo's Disable). SM_ULTFX_ABSBACK_OLD=1: every backward frame(N) sets the time back, as before.
            {
                static int old = -1;
                if (old < 0) old = SM_ENV_ONCE("SM_ULTFX_ABSBACK_OLD") != NULL;
                if (!old && t < t_rel - 1.0F) t = t_rel;
            }
            if (t > hi) return n;
            break;
        }
        case SOP_WAIT_REL: t += na ? fbits(a[0]) : 0.0F; if (t > hi && !vstun_abs_follows(sc, next, hi)) return n; break;   // (round 33d, claim ult.vfx.wait-abs-back)
        case SOP_WAIT_LOOP: return n;   // (until the motion wraps: the next scan starts again from the top)
        case SOP_LOOP_BEGIN:
            if (lsp < SM_SCRIPT_STACK) {
                u8 sy = 0;
                for (u32 q = next, depth = 0; q < sc->nwords;) {   // (to the loop's own end)
                    const u32 qw = sc->words[q], qop = SM_SCRIPT_OP(qw);
                    if (qop == SOP_LOOP_BEGIN) depth++;
                    else if (qop == SOP_LOOP_END) { if (!depth) break; depth--; }
                    else if (qop == SOP_WAIT_LOOP) { sy = 1; break; }
                    q += 1 + SM_SCRIPT_NARGS(qw);
                }
                lpc[lsp] = next, lcount[lsp] = na ? (s32)a[0] : 1, lsync[lsp] = sy, lsp++;
            }
            break;
        case SOP_LOOP_END:
            if (lsp && --lcount[lsp - 1] != 0) next = lpc[lsp - 1];
            else if (lsp) lsp--;
            break;
        case SOP_CALL:
            if (sp < SM_SCRIPT_STACK && na) ret[sp++] = next, next = a[0];
            break;
        case SOP_RETURN:
            if (sp) next = ret[--sp];
            else return n;
            break;
        case SOP_GOTO: if (na) next = a[0]; break;
        case SOP_LOOP_BREAK:
            if (lsp) lsp--;
            if (na) next = a[0];
            break;
        case SOP_IF_EXEC:
            if (na > 1 && (a[1] & 1) && na) next = a[0];   // the negated guard (not executing) is skipped
            break;
        case SOP_GAME:
            if (na >= 4 && a[0] == ULT_SOP_IF && !ult_vcond_if_at(sc, pc, t, lo, a + 1, na - 1) && a[2] != ULT_NO_TARGET) next = a[2];   // (round 31b: the conditions we can evaluate; claim ult.vfx.script-conditions)
            if (na >= 4 && a[0] == ULT_SOP_LOCAL) {
                pend = a[3] < SM_SCRIPT_LOCALS ? (s32)a[3] : -1;
                break;
            }
            if (pend >= 0) {   // the let's call: a work's value (PB-E2-CL, the *_WORK commands)
                lwk[pend] = na >= 3 && a[1] == get_int64_crc && a_tag(a + 1, na - 1, 1) == ULT_ARG_CONST ? (u32)a_hash(a + 1, na - 1, 1) : 0u;
                lwf[pend] = na >= 3 && a[1] == get_float_crc && a_tag(a + 1, na - 1, 1) == ULT_ARG_CONST ? (u32)a_hash(a + 1, na - 1, 1) + 1u : 0u;
                pend = -1;
            }
            if (na >= 3 && a[1] == on_flag_crc && a_tag(a + 1, na - 1, 1) == ULT_ARG_CONST && (u32)a_hash(a + 1, na - 1, 1) == 0x21000011u && t + 1.0F > lo && t + 1.0F <= hi && n < max &&
                !SM_ENV_ONCE("SM_ULTFX_NOPALSIGHT"))
                out[n++] = (UvCmd){ t + 1.0F, &kPalSight, a + 1, na - 1, 0, 0, { 0, 0, 0 } };   // (asked a frame after the flag: kPalSight)
            if (na >= 3 && a[1] == on_flag_crc && a_tag(a + 1, na - 1, 1) == ULT_ARG_CONST && t > lo && t <= hi && n < max) {
                const u32 v = (u32)a_hash(a + 1, na - 1, 1);
                if (v == 0x200000E4u || v == 0x200000E5u) out[n++] = (UvCmd){ t, &kMasterAura[v - 0x200000E4u], a + 1, na - 1, 0, 0, { 0, 0, 0 } };
                else if ((v == 0x200000E7u || v == 0x200000E8u) && !SM_ENV_ONCE("SM_ULTFX_NOKAMUITF")) out[n++] = (UvCmd){ t, &kKamuiTf[v - 0x200000E7u], a + 1, na - 1, 0, 0, { 0, 0, 0 } };
            }
            if (na >= 3 && (a[0] == ULT_SOP_COSMETIC || a[0] == ULT_SOP_OTHER || (a[0] == ULT_SOP_FIGHTER && cmd_of(a[1])))) {   // (FIGHTER: a specializer's effect request, PB-E2-LU)
                u32 k0 = 0;
                const UvCmdDef *d = cmd_of(a[1]);
                if (!d) d = raw_cmd_of(a + 1, na - 1), k0 = 1;
                if (d && t > lo && t <= hi) {
                    u32 wk = 0;
                    if (d->flags & UF_WORK) {
                        const u32 tg = a_tag(a + 1, na - 1, 1 + k0), v = (u32)a_hash(a + 1, na - 1, 1 + k0);
                        wk = tg == ULT_ARG_LOCAL && v < SM_SCRIPT_LOCALS ? lwk[v] : tg == ULT_ARG_CONST ? v : 0u;
                    }
                    UvCmd c = { t, d, a + 1, na - 1, k0, wk, { 0, 0, 0 } };
                    for (u32 q = 0; q < 3 && d->kind == UC_SET_COLOR; q++) {   // (a colour from let-bound work floats: PB-E6-INK)
                        const u32 tg = a_tag(a + 1, na - 1, 1 + k0 + q), v = (u32)a_hash(a + 1, na - 1, 1 + k0 + q);
                        c.wf[q] = tg == ULT_ARG_LOCAL && v < SM_SCRIPT_LOCALS ? lwf[v] : 0u;
                    }
                    out[n++] = c;
                }
                else if (!d && g_ult_audit && s_aud_f && t > lo && t <= hi) aud_unbound(a[1]);
            }
            break;
        default: break;
        }
        pc = next;
    }
    return n;
}

// A script that loops for ever on its own (LOOP_BEGIN with a count of 0: Sheik's effect_specialairnloop, one SHEIK_SHIKOMIBARI every 13 frames).
// A loop that waits for the motion's wrap (wait_loop_sync_mot: the run's and walk's FOOT_EFFECT scripts) is not one: the wrap restarts it (PB-X-HITFX: Sheik's run
// smoke came once per run, the game's every lap: sp_sheik_nrm_nair 390 / 397 / 404; claim ult.vfx.sync-loop-frame). SM_ULTFX_SYNCLOOP_OLD=1: the old rule.
// PB-U-PTCLALL (claim ult.vfx.wrap-no-restart): a motion's wrap restarts its effect script only when the script waits for it (wait_loop_sync_mot). Any other
// script is one thread that runs on by its own clock through the motion's loops: Pikachu's effect_specialshold (EFFECT_FOLLOW PIKACHU_ROCKET_HOLD2 at 0, then
// LANDING_EFFECTs after waits of 12, 10 x 3, 10 x 3) asks the hold effect once in the 60 ticks of a 6-frame loop (sp_pikachu_skull_long 340 .. 399).
static bool script_waits_for_wrap(const Script *sc)
{
    for (u32 pc = 0; pc < sc->nwords;) {
        const u32 w0 = sc->words[pc], op = SM_SCRIPT_OP(w0), na = SM_SCRIPT_NARGS(w0);
        if (op == SOP_WAIT_LOOP) return true;
        pc += 1 + na;
    }
    return false;
}

static bool script_loops_forever(const Script *sc)
{
    static int old = -1;
    if (old < 0) old = SM_ENV_ONCE("SM_ULTFX_SYNCLOOP_OLD") != NULL;
    bool forever = false;
    for (u32 pc = 0; pc < sc->nwords;) {
        const u32 w0 = sc->words[pc], op = SM_SCRIPT_OP(w0), na = SM_SCRIPT_NARGS(w0);
        if (op == SOP_LOOP_BEGIN && na && sc->words[pc + 1] == 0) forever = true;
        if (op == SOP_WAIT_LOOP && !old) return false;
        pc += 1 + na;
    }
    return forever;
}

// ---- derive: per tick, per fighter ----

#define UV_HIST 24

// The hitlag the trace shows (ult_game.c trace_fighter).
static s32 ult_hitlag(const UltExt *x)
{
    s32 sd = x->elec_stop || x->stop_quiet ? 0 : x->stop_damage;
    return sd > x->stop_hit ? sd : x->stop_hit;
}

// Lucario's hand aura (claim ult.lucario.aura-effect): its kind on this record (ult_vfx_aura_kind), -1 for anyone else or while he is dead / hidden; `size` its size
f32 ult_lucario_aurapower(const World *w, const Entity *owner);
static s32 aura_state(const World *w, const Entity *e, f32 *size)
{
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_ULTFX_NOAURA") != NULL;
    const UltChar *c = e && e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_ULTIMATE ? ult_char(w, e) : NULL;
    if (off || !c || c->own_agent != 0x07e9dae87full) return -1;   // (hash40 "lucario")
    const UltExt *x = ult_cext(e);
    if (x->status == UST_DEAD || x->vis_off) return -1;
    UltAuraScale ap = { ult_vl(w, e, "param_aurascale", "min_scale"), ult_vl(w, e, "param_aurascale", "min_aura_power"), ult_vl(w, e, "param_aurascale", "max_scale"),
                        ult_vl(w, e, "param_aurascale", "max_aura_power"), ult_vl(w, e, "param_aurascale", "effect_kind_m"), ult_vl(w, e, "param_aurascale", "effect_kind_l") };
    return ult_vfx_aura_kind(&ap, ult_lucario_aurapower(w, e), size);
}

static void wfx_record(UvHist *r, const World *w, s32 i, const Entity *e);   // (ult_vfx_wfx.inc)

// Luma's eye twinkle state (derive_events; claim ult.rosetta.tico-twinkle): 0 none (out: ult_tico.c co_mode 5 / 6), 1 while one of its hitboxes is out, 3 apart from her after
// Luma Shot (co_mode 7, or its pk_material[4] mark: TWINKLE_FREE from SPECIAL_N_END on, the fx sweep's game log 2291; claim ult.tico.free), 2 else. The
// game's twinkle_attack comes with the Luma's hit frames, not its attack status (the fx sweep's game log: Rosalina's down tilt 781 .. 786, up tilt 630 .. 642).
static u8 tico_twinkle_state(const Entity *e)
{
    const UltExt *x = ult_cext(e);
    if (x->co_mode == 5 || x->co_mode == 6) return 0;
    for (u32 k = 0; k < SM_HITBOXES; k++)
        if (e->hit.hb[k].state != SM_HB_OFF) return 1;
    return x->co_mode == 7 || x->pk_material[4] ? 3 : 2;
}


// PT1219 (claim ult.rosetta.pointer-motion): the weapon's motion kind as its effect scripts and joints see it. Gravitational Pull's pointer is made by the sim with no
// motion (its status code is ported without one: the pointer has no box or game script); the game's plays its first clip (motion_list kind 0x093198d9d4, the
// three kinds share one clip, d03speciallwpointer1, and one effect script: ROSETTA_STRACAPTURE_LINE on PointerC_BILLBOARD__O_OBJ_O_HIR, the capture line that
// sweeps round her). Presentation only. SM_ULTFX_NOPOINTER=1: none, as before.
static u64 art_motion(const Entity *e)
{
    const UltArticle *a = ult_cart(e);
    if (!a->motion && e->art.kind == ULT_WK_ROSETTA_RING && !SM_ENV_ONCE("SM_ULTFX_NOPOINTER")) return 0x093198d9d4ull;
    // MU-FXB (claim ult.pacman.trampoline-effects): Pac-Man's trampoline. The sim names its bounce "start" (ult_article_tier2.inc), the game's status SHAKE plays the
    // motion "shake", whose effect_shake asks PACMAN_PACNJUMP_IMPACT on the board's top joint at its frame 2 (sp_pacman_art 762 / 842 / 920, sp_pacman_uphit_r 338 /
    // 396 / 474: two records after each bounce's start); "break" is already the game's (effect_break: PACMAN_PACNJUMP_END, sp_pacman_uphit_r 580). SM_ULTFX_NOTRAMPFX=1: off.
    static int notr = -1;
    if (notr < 0) notr = SM_ENV_ONCE("SM_ULTFX_NOTRAMPFX") != NULL;
    if (e->art.kind == ULT_WK_PACMAN_TRAMPOLINE && a->motion == 0x059f79558full && !notr) return 0x0574063442ull;   // ("start" -> "shake")
    return a->motion;
}

static void uv_record(UvHist *r, const World *w, u64 tick)
{
    r->tick = tick;
    r->set = true;
    for (s32 i = 0; i < SM_MAX_ENTITIES; i++) {
        const Entity *e = i < w->nentities ? &w->entities[i] : NULL;
        bool ok = e && e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_ULTIMATE;
        r->motion[i] = ok ? ult_cext(e)->motion : -2;
        r->frame[i] = ok ? ult_cext(e)->frame : 0.0F;
        r->pmotion[i] = ok && !ult_cext(e)->part_ended ? ult_cext(e)->part_motion : -1;
        r->pframe[i] = ok ? ult_cext(e)->part_frame : 0.0F;
        r->sclk[i] = r->frame[i];
        r->status[i] = ok ? ult_cext(e)->status : -2;
        r->face[i] = ok && ult_wmodel_face(w, e) != 0;
        r->fxcall[i] = ok ? ult_cext(e)->fx_call_serial : 0;
        r->twk[i] = ok && ult_is_tico(w, e) ? tico_twinkle_state(e) : 0;
        {
            bool fl = false;
            r->owaflare[i] = (u8)(ok && ult_wk_get_flag(ult_cext(e), 0x200000EAu, &fl) && fl && ult_edge_owa_is(w, e));
        }
        r->aura[i] = (s8)(ok ? aura_state(w, e, NULL) : -1);
        f32 sp[2] = { 0.0F, 0.0F };
        if (ok) ult_sum_speed(e, sp);
        r->vy[i] = sp[1];
        r->rgath[i] = 0.0F;
        r->rheal[i] = 0;
        r->khold[i] = 0;
        if (ok && e->kind == SM_KIND_FIGHTER && ult_char(w, e) && ult_char(w, e)->base.name && !strcmp(ult_char(w, e)->base.name, "kirby") && ult_cext(e)->status >= 0x1F3 && ult_cext(e)->status <= 0x1FA) {
            bool hq = false, hm = false;   // (FIGHTER_KIRBY_STATUS_SPECIAL_S_FLAG_HOLD_QUARTER / _HOLD_MAX: status work, other fighters' flags under the same ids)
            (void)ult_wk_get_flag(ult_cext(e), 0x21000011u, &hq), (void)ult_wk_get_flag(ult_cext(e), 0x2100000Fu, &hm);
            r->khold[i] = (u8)((hq ? 1u : 0u) | (hm ? 2u : 0u));
        }
        if (ok && e->kind == SM_KIND_FIGHTER && ult_char(w, e) && !strcmp(ult_char(w, e)->base.name, "reflet")) (void)ult_wk_get_float(ult_cext(e), 0x01000008u, &r->rgath[i]);   // (Robin's alone: the id is another work for others)
        r->dive[i] = ok && ult_sflag(ult_cext(e), ULT_SF_DIVE);
        r->guard[i] = ok && (ult_cext(e)->trace_buttons & 0x8u) != 0;
        r->lag[i] = ok ? ult_hitlag(ult_cext(e)) : 0;
        r->kocut[i] = (u8)(ok && ult_cext(e)->ko_cut > 0 && ult_cext(e)->ko_cut < 0x80);
        r->pstatus[i] = ok ? ult_cext(e)->prev_status : -2;
        r->stun[i] = ok ? ult_cext(e)->reaction_frame : 0.0F;
        r->pct[i] = ok ? e->fighter.percent : 0.0F;
        r->hspeed[i] = r->hatk[i] = r->hpoison[i] = 0;
        if (ok) {   // (the work ints are the sim's own; absent for other fighters: left 0)
            (void)ult_wk_get_int(ult_cext(e), 0x100000FCu, &r->hspeed[i]);
            (void)ult_wk_get_int(ult_cext(e), 0x100000F9u, &r->hatk[i]);
            (void)ult_wk_get_int(ult_cext(e), 0x100000FBu, &r->hpoison[i]);
        }
        bool art = e && e->kind == SM_KIND_ARTICLE && e->game == SM_GAME_ULTIMATE;
        r->aend[i] = art && ult_cart(e)->ended;
        r->atouch[i] = art && e->art.kind == ULT_WK_LINK_BOMB && ult_cart(e)->pkw[0] != 0;
        r->aair[i] = art && ult_cart(e)->air;
        // R7-U-MIIARTS2: the air Gale Strike's whirlwind is in the air while it is off a floor (FLY main.loop: its smoke asked when it lands, killed when it leaves; MIU_ONFLOOR pkw[4],
        // ult_ft_mii_art.inc)
        if (art && e->art.kind == ULT_WK_MIISWORDSMAN_TORNADOSHOT && ult_cart(e)->status == 1 && ult_cart(e)->air)
            r->aair[i] = ult_cart(e)->pkw[4] == 0;   // (one made on the ground stays a ground one: ours settles from its spawn height onto the floor over ~24 ticks)
        r->astatus[i] = art ? ult_cart(e)->status : -1;
        r->afr[i] = art ? ult_cart(e)->frame : 0.0F;
        r->amotion[i] = art ? art_motion(e) : 0;
        r->atype[i] = 0;
        if (art && wp_end_work(e->art.kind)) (void)ult_article_hand_work(e, wp_end_work(e->art.kind), &r->atype[i]);
        r->astf[i] = art ? ult_cart(e)->status_frame : 0;
        r->alerp[i] = art ? ult_cart(e)->lerp : 0.0F;
        r->akind[i] = art ? e->art.kind : -1;
        r->aborn[i] = art ? ult_cart(e)->born : 0;
        r->apos[i][0] = art ? e->posture.pos.x : 0.0F, r->apos[i][1] = art ? e->posture.pos.y : 0.0F;
        r->avy[i] = art ? ult_cart(e)->speed[1] : 0.0F, r->avx[i] = art ? ult_cart(e)->speed[0] : 0.0F;
        r->afac[i] = art ? (s8)(e->posture.facing < 0 ? -1 : 1) : 1;
        r->ahit[i] = art && (ult_cart(e)->hit_victim >= 0 || ult_cart(e)->shield_victim >= 0 || ult_cart(e)->clank_other >= 0);
        wfx_record(r, w, i, art ? e : NULL);
    }
}

typedef void (*UvEmit)(void *ctx, const SimEvent *ev);

static void uv_emit_vfx(void *ctx, const SimEvent *ev) { vfx_event((Vfx *)ctx, ev); }

// ---- effects the status code starts (no effect script), derived from the sim's state ---------------------------------------
//
// Claim ult.vfx.status-effects (tier 4: read off the game's per-tick effect log, tools/ult_fxcmp.py; the code that starts them is main's).
// The game logs a status's start effect on the tick after the status begins, its kills on the tick the next status begins; the sim's
// status, speed and flags give the same edges one tick apart from the history ring.

typedef struct UvEmitter {
    UvEmit emit;
    void *ctx;
    u64 tick;
    s32 ent;
    u32 *seq;
    s32 pk;
} UvEmitter;

static f32 s_force_rot[3];   // SM_ULTFX_FORCE's rotation (degrees), 0 otherwise
static f32 s_force_rr[6];    // a hand request's random ranges (offset x y z, angle x y z: the instance draws within half of each, as a script's EFFECT), 0 otherwise
static void emit_fx(const UvEmitter *c, u32 kind, u32 flags, u64 eff, u64 bone, f32 ox, f32 oy, f32 oz, f32 size)
{
    SimEvent ev;
    memset(&ev, 0, sizeof ev);
    ev.tick = (u32)c->tick;
    ev.entity = c->ent;
    ev.seq = UVFX_SEQ0 + c->seq[c->ent]++;
    ev.game = SM_GAME_ULTIMATE;
    ev.kind = UVFX_EV_EFFECT;
    ev.nargs = 13;
    u32 *a = ev.args;
    a[0] = kind | flags << 8;
    a[1] = (u32)eff, a[2] = (u32)(eff >> 32);
    a[3] = (u32)bone, a[4] = (u32)(bone >> 32);
    a[5] = bitsf(ox), a[6] = bitsf(oy), a[7] = bitsf(oz);
    a[8] = bitsf(s_force_rot[0]), a[9] = bitsf(s_force_rot[1]), a[10] = bitsf(s_force_rot[2]);
    a[11] = bitsf(size);
    a[12] = (u32)c->pk;
    if (s_force_rr[0] != 0.0F || s_force_rr[1] != 0.0F || s_force_rr[2] != 0.0F || s_force_rr[3] != 0.0F || s_force_rr[4] != 0.0F || s_force_rr[5] != 0.0F) {
        for (u32 q = 0; q < 6; q++) a[13 + q] = bitsf(s_force_rr[q]);
        ev.nargs = 19;
    }
    c->emit(c->ctx, &ev);
}

enum { UB_TOP = 0x031ed91fcaull, UB_HIP = 0x0de223373bull, UB_SHIELD = 0x054f934137ull, UB_HEAD_FX = 0x035dbfe258ull, UB_DAMAGE = 0x048ee4e595ull,
       UB_HAND = 0x05e008fd84ull, UB_STEEL_HAND = 0x031d39a761ull,
       UB_GBG = 0x120c361ec0ull };   // (GBG: hash40("global_back_ground"), no joint of any model: an EFFECT_GLOBAL_BACK_GROUND* request's marker, gbg_place)

static bool guard_family(s32 st) { return st == UST_GUARD_ON || st == UST_GUARD || st == UST_GUARD_OFF || st == UST_GUARD_DAMAGE; }

static u64 tick_of(const UvEmitter *c) { return c->tick; }

// Whether the tumbling launch's trigger happened `back` ticks before `tick` for entity i: the fly status ended its hitlag that tick, entered from
// another status, with hitstun of 40 or more (the game: dash attack 42, tumble 60, smashes 82 and 110 roll; Mario's up special's first hit, 49,
// does not and its last hit, entered from the fly status, does: not explained, claim ult.vfx.status-effects).
static bool flyroll_at(UltVfx *u, u64 tick, u64 back, s32 i)
{
    if (tick < back + 1) return false;
    const UvHist *h = &u->hist[(tick - back) % UV_HIST], *hp = &u->hist[(tick - back - 1) % UV_HIST];
    if (!h->set || !hp->set || h->tick != tick - back || hp->tick != tick - back - 1) return false;
    return ULT_DFLY(h->status[i]) && h->lag[i] == 0 && hp->lag[i] > 0 && !ULT_DFLY(h->pstatus[i]) && h->stun[i] >= 40.0F;
}

#include "ult_vfx_status.inc"
#include "ult_vfx_common.inc"

#include "ult_vfx_weapon_dir.inc"
#include "ult_vfx_muzzle.inc"
#include "ult_vfx_pbnotes.inc"

static void status_fx(UltVfx *u, const UvEmitter *c, const World *w, const Entity *e, const UvHist *pv, const UvHist *ppv)
{
    const UltExt *x = ult_cext(e);
    s32 i = c->ent, st = x->status;
    if (!pv || pv->status[i] == -2) return;
    s32 p1 = pv->status[i], p2 = ppv && ppv->status[i] != -2 ? ppv->status[i] : p1;
    bool entered = p1 != st, started = !entered && p2 != st;   // (the status' first tick; its second)
    f32 sp[2];
    ult_sum_speed(e, sp);
    // PT1219 (claim ult.vfx.heal-recovery): Nosferatu's heal asks SYS_RECOVERY on Robin, req_follow on top at size 1.05, on the record the drain's gather turns into
    // the heal (FighterSpecializer_Reflet::special_lw_heal_damage empties work float 0x1000008: ult_ft_reflet.c), whatever his percent (fx sweep reflet db 3187 at 0 %,
    // db_air 4395; the playtest's robin-fox 3: no heal effect). Presentation only. SM_ULTFX_NOHEALFX=1: off.
    UvHist *rh = &u->hist[c->tick % UV_HIST];
    if (rh->tick == c->tick) rh->rheal[i] = st == 490 ? pv->rheal[i] : 0;
    if (pv->rgath[i] > 0.0F && st == 490 && !SM_ENV_ONCE("SM_ULTFX_NOHEALFX")) {
        f32 g = 0.0F;
        (void)ult_wk_get_float(x, 0x01000008u, &g);
        if (g <= 0.0F && !pv->rheal[i] && rh->tick == c->tick) emit_fx(c, UC_EFFECT, UF_FOLLOW, ult_hash40("sys_recovery"), 0, 0, 0, 0, 1.05F), rh->rheal[i] = 1;   // (once a capture: the game's log has one request though the heal lands every drain hit)
    }
    // the second jump's fall: smoke at the hip once the descent passes about -0.3 (Mario at -0.313 and Fox at -0.359, not -0.226 / -0.129)
    if (st == UST_JUMP_AERIAL && !entered && pv->vy[i] >= -0.3F && sp[1] < -0.3F) emit_fx(c, UC_EFFECT, UF_FOLLOW, ult_hash40("sys_falling_smoke"), UB_HIP, 0, 0, 0, ult_fp(w, e, "entry_stand_scale"));   // (claim ult.vfx.falling-smoke-size: the request size 0.95 Mario, 1.9 Bowser = fighter_param entry_stand_scale)
    // PB-NOTES2-B (claim ult.vfx.kirby-vacuum-end): Kirby's Inhale wind (KIRBY_VACUUM, the loop's follower, made at 382 in the game's log of sp_kirby_copy_link) loops for as
    // long as it stands; the game ends it with the effects' kill_all at his next status past the inhale (the swallow's DRINK, 425: no request between). Here: killed as he
    // enters any status but SPECIAL_N / _LOOP / _SWALLOW_WAIT (0x1DC, 0x1E1, 0x1E3; a whiff's END too). It had stood round him for the rest of the match.
    if (entered && (p1 == 0x1DC || p1 == 0x1E1 || p1 == 0x1E3) && st != 0x1DC && st != 0x1E1 && st != 0x1E3) {
        const UltChar *kc = ult_char(w, e);
        if (kc && kc->base.name && !strcmp(kc->base.name, "kirby")) emit_fx(c, UC_OFF_KIND, 0, ult_hash40("kirby_vacuum"), 0, 0, 0, 0, 0.0F);
    }
    // PB-W-UFX-MISSING (claim ult.vfx.esword-beam-kill): Pyra's / Mythra's sword beams end when the motion changes. Their C++ motion-change callback (main+0xa29d50 /
    // the Pyra twin calling main+0xa0be00, ref: FighterSpecializer_ELight / _EFlame) kills eflame_sword_beam_s / _m / _m2 / _l (elight: _s / _m / _l) and closes the
    // sword article; ours ran each beam out by its own clock past the move (fx sweep group 10: 150 rows of end_missing). Not modelled: the work int64 0x100000c0
    // (a motion that keeps the beam) and the 0x200000e6 path.
    if (pv->motion[i] != -2 && pv->motion[i] != x->motion) {
        const char *fn = ult_char(w, e)->base.name;
        static const char *const kEl[] = { "elight_sword_beam_s", "elight_sword_beam_m", "elight_sword_beam_l" };
        static const char *const kEf[] = { "eflame_sword_beam_s", "eflame_sword_beam_m", "eflame_sword_beam_m2", "eflame_sword_beam_l" };
        if (fn && !strcmp(fn, "elight") && !SM_ENV_ONCE("SM_ULTFX_NOBEAMKILL"))
            for (u32 k = 0; k < 3; k++) emit_fx(c, UC_OFF_KIND, 0, ult_hash40(kEl[k]), 0, 0, 0, 0, 0);
        if (fn && !strcmp(fn, "eflame") && !SM_ENV_ONCE("SM_ULTFX_NOBEAMKILL"))
            for (u32 k = 0; k < 4; k++) emit_fx(c, UC_OFF_KIND, 0, ult_hash40(kEf[k]), 0, 0, 0, 0, 0);
    }
    // the fast fall's start (the dive flag rises): a flash at the head
    if (ult_sflag(x, ULT_SF_DIVE) && !pv->dive[i]) emit_fx(c, UC_EFFECT, 0, ult_hash40("sys_smash_flash_s"), UB_HEAD_FX, 0, 4, 8, 1.1F);
    // Hero's status effects (claim ult.vfx.hero-status; probe log sp_brave_speed / various / steel): the buffs' badge on the START status' frame 5 (SYS_SPECIAL_SPEED_UP
    // 345, SYS_SPECIAL_ATTACK_UP 790, both follow the hip, size .95), Steel's aura on the sword hand while the status runs (BRAVE_STEEL, follow, offset 2 -4 -2, ended
    // with the status), Hocus Pocus' poison puff on each self-damage (SYS_HIT_POISON follow the hip every 40 ticks)
    s32 hs_now = 0, ha_now = 0, hp_now = 0;
    (void)ult_wk_get_int(x, 0x100000FBu, &hp_now);
    (void)ult_wk_get_int(x, 0x100000FCu, &hs_now);
    (void)ult_wk_get_int(x, 0x100000F9u, &ha_now);
    // (PB-MISS-AUDIT: 497 / 499 are fighter-unique status numbers every fighter reuses: the audit found brave_steel asked, unresolved, by seven other fighters)
    const bool brave = ult_char(w, e)->base.name && !strcmp(ult_char(w, e)->base.name, "brave");
    if (brave && st == 497 && x->status_frame == 5 && hs_now != 0 && (hs_now < 0 || hs_now > (s32)ult_param_hash(w, e, ult_hash40("param_special_lw"), ult_hash40("speed_up_frame")) - 60)) emit_fx(c, UC_EFFECT, UF_FOLLOW, ult_hash40("sys_special_speed_up"), UB_HIP, 0, 0, 0, 0.95F);
    if (brave && st == 497 && x->status_frame == 5 && ha_now != 0 && (ha_now < 0 || ha_now > (s32)ult_param_hash(w, e, ult_hash40("param_special_lw"), ult_hash40("attack_up_frame")) - 60)) emit_fx(c, UC_EFFECT, UF_FOLLOW, ult_hash40("sys_special_attack_up"), UB_HIP, 0, 0, 0, 0.95F);
    if (brave && st == 499 && entered) emit_fx(c, UC_EFFECT, UF_FOLLOW, ult_hash40("brave_steel"), UB_STEEL_HAND, 2.0F, -4.0F, -2.0F, 1.0F);
    if (brave && entered && p1 == 499) emit_fx(c, UC_OFF_KIND, 0, ult_hash40("brave_steel"), 0, 0, 0, 0, 0);
    if ((pv->hpoison[i] > 0 || hp_now > 0) && e->fighter.percent > pv->pct[i] + 0.001F && !ULT_DFLY(st)) emit_fx(c, UC_EFFECT, UF_FOLLOW, ult_hash40("sys_hit_poison"), UB_HIP, 0, 0, 0, 1.0F);
    // Joker's curse on this fighter: SYS_HIT_CURSE follows the hip at each of its damages (fxsweep jack: req_follow on 0x0de223373b, size 1, every 45 ticks from 2624 to 2939;
    // the hip stands in for that joint, claim ult.vfx.hip-joint; ult_curse.c raises curse_fx on the damage's tick)
    if (x->curse_fx) emit_fx(c, UC_EFFECT, UF_FOLLOW, ult_hash40("sys_hit_curse"), UB_HIP, 0, 0, 0, 1.0F);
    // the shield: smoke and the bubble's glow from the guard's second tick, gone with the guard
    if (st == UST_GUARD_ON && started) {
        // (Yoshi's guard is his egg, no bubble: Eden shots of a held shield, pb_u_models_b/yoshi_shield 341 .. 354; claim ult.yoshi.guard-egg)
        const bool yegg = ult_char(w, e)->base.name && !strcmp(ult_char(w, e)->base.name, "yoshi") && !SM_ENV_ONCE("SM_ULT_NOGUARDEGG");
        if (!yegg) emit_fx(c, UC_EFFECT, UF_FOLLOW, ult_hash40("sys_shield"), UB_SHIELD, 0, 0, 0, 0.1F);
        emit_fx(c, UC_EFFECT, UF_FOLLOW, ult_hash40("sys_shield_smoke"), UB_TOP, 0, 0, 0, 1.0F);
    }
    if (entered && guard_family(p1) && (st == UST_GUARD_OFF || !guard_family(st))) {
        // (a dodge's start: the game kills the shield at the escape's first tick and its bubble is still there for ~4 ticks: ult23/dodge 382-386)
        const u32 sf = st == UST_ESCAPE ? UF_SOFT : 0;
        emit_fx(c, UC_OFF_KIND, sf, ult_hash40("sys_shield"), 0, 0, 0, 0, 0);
        emit_fx(c, UC_OFF_KIND, 0, ult_hash40("sys_shield_smoke"), 0, 0, 0, 0, 0);
    }
    // claim ult.vfx.reflection: a weapon turned back by a reflector (Fox's Reflector against a laser, proj_shine_reflect 319): the game requests SYS_REFLECTION at the
    // reflector's sphere (size 1.0), world space, on the contact's tick (log: pos 32.2 9.2 with Fox at 36)
    for (u32 k = 0; k < w->hitlog.n; k++) {
        const HitEvent *he = &w->hitlog.ev[k];
        if (he->kind != SM_HEV_REFLECT || he->victim != i || !(e->hit.reflect.mode & SM_RFL_REFLECT) || SM_ENV_ONCE("SM_ULTFX_NOREFL")) continue;
        emit_fx(c, UC_EFFECT, UF_WORLD, ult_hash40("sys_reflection"), 0, e->hit.reflect.pos.x, e->hit.reflect.pos.y, e->hit.reflect.pos.z, 1.0F);
    }
    // the KO: the blast on the blast zone's line where the fighter went out, and the aura on the one who scores it (the other fighter in play). Where the interpreter
    // runs the Dead status (every fighter by default) its init asks the blast itself, at the game's place, turn and size (ult_lua_fx.c get_dead_effect_*; claim
    // ult.dead.area-out): the hand-made blast is only for a fighter on its hand port (Steve's common statuses, ULT_LUA=off)
    if (st == UST_DEAD && entered) {
        const Stage *sg = world_stage_for(w, SM_GAME_ULTIMATE);
        f32 px = e->posture.pos.x, py = e->posture.pos.y;
        if (sg) {
            px = px < sg->blast.left ? sg->blast.left : px > sg->blast.right ? sg->blast.right : px;
            py = py < sg->blast.bottom ? sg->blast.bottom : py > sg->blast.top ? sg->blast.top : py;
        }
        if (!ult_lua_runs_dead(w, e)) {
            s_force_rot[2] = vcommon_dead_rot(px, py) * 57.29578F;   // (round 31c, claim ult.vfx.dead-blast: the request's z rotation, size 1.19 as the game logged)
            emit_fx(c, UC_EFFECT, UF_WORLD, ult_hash40("sys_dead"), 0, px, py, 0, 1.19F);
            s_force_rot[2] = 0.0F;
        }
    }
    // the scorer's aura: on the KO's first record after the blast, on Standby's first after the star KO (ko_up_star 536: the game counts the KO there; the
    // dead mode is IW_INT_DEAD_MODE, claim ult.dead.up-modes)
    s32 dmode = 0;
    (void)ult_wk_get_int(x, 0x10000034u, &dmode);
    if (entered && ((st == UST_DEAD && dmode == 0) || (st == UST_STANDBY && dmode != 0))) {
        for (s32 j = 0; j < w->nentities; j++) {
            const Entity *o = &w->entities[j];
            if (j == i || o->kind != SM_KIND_FIGHTER || o->game != SM_GAME_ULTIMATE || !ult_cext(o)->in_play) continue;
            UvEmitter sc = *c;
            sc.ent = j;
            emit_fx(&sc, UC_EFFECT, UF_FOLLOW, ult_hash40("sys_score_aura"), UB_TOP, 0, 0, 0, 0.95F);
            break;
        }
    }
    // a directional air dodge starts with the same flash as the fast fall (a neutral one does not: airdodge_mario)
    if (st == UST_ESCAPE_AIR && entered && x->trace_stick[0] * x->trace_stick[0] + x->trace_stick[1] * x->trace_stick[1] > 0.25F) emit_fx(c, UC_EFFECT, 0, ult_hash40("sys_smash_flash_s"), UB_HEAD_FX, 0, 4, 8, 1.1F);
    // (the down bounce's SYS_DOWN_SMOKE is not made here: the DOWN motion's effect script asks it beside SYS_CROWN, crown first, as the game's log orders them
    // (fx sweep 2026-12-08: metaknight 406, 984). The hand-made copy this rule made on DOWN's first frame doubled it on every knockdown; PB-W-UFX-SMOKE, claim ult.vfx.down-smoke-script)
    // claim ult.vfx.tumble-down (round 27, hits_tumble_land 512): the sim has no DOWN status, a tumble that lands goes DAMAGE_FALL -> LANDING; the game's knockdown (DOWN, 512 / 513) asks
    // for SYS_DOWN_SMOKE and SYS_CROWN (size 1, top joint) on that tick, which the landing's own script then lacks
    if (st == UST_LANDING && entered && p1 == UST_DAMAGE_FALL) {
        bool tech = false;   // the guard button pressed in the 20 ticks before: a tech (the game: SYS_PASSIVE at the place on the landing tick, hits_tumble_tech 512, no down smoke)
        for (u32 k = 0; k <= 20 && !tech; k++) tech = u->hist[(tick_of(c) - k) % UV_HIST].guard[i];
        if (tech) emit_fx(c, UC_EFFECT, UF_WORLD, ult_hash40("sys_passive"), 0, e->posture.pos.x, e->posture.pos.y, 0.0F, 1.0F);
        else {
            emit_fx(c, UC_EFFECT, 0, ult_hash40("sys_down_smoke"), UB_TOP, 0, 0, 0, 1.0F);
            emit_fx(c, UC_EFFECT, 0, ult_hash40("sys_crown"), UB_TOP, 0, 0, 0, 1.0F);
        }
    }
    // a pummel (damage with no hitbox: the victim holds in the grab and takes it): the normal spark and its shock at the victim's chest, behind it
    // (log: 1.5 to 1.9 units behind the victim's facing, 7.9 up)
    // PB-E3-SW (claim ult.vfx.pummel-one-set): a pummel's hit now comes as a hit event with its own set (the attribute's: Zelda's magic, Lucario's aura, Sephiroth's
    // none), so this stand-in doubled every pummel's spark (sp_zelda_nrm_grab_f 492, sp_cloud_m_grab_f 457, sp_lucario_nrm_grab_f 478); kept behind SM_ULTFX_PUMMELSPARK
    if ((st == UST_CAPTURE_WAIT || st == UST_CAPTURE_DAMAGE) && e->fighter.percent > pv->pct[i] + 0.001F && SM_ENV_ONCE("SM_ULTFX_PUMMELSPARK")) {
        f32 d = e->fighter.percent - pv->pct[i], sz = 0.52F + 0.0308F * d;
        f32 px = e->posture.pos.x - 1.7F * (f32)e->posture.facing, py = e->posture.pos.y + 7.9F;
        emit_fx(c, UC_EFFECT, UF_WORLD, ult_hash40(d < 6.6F ? "sys_hit_normal_s" : "sys_hit_normal"), 0, px, py, 0, sz);
        emit_fx(c, UC_EFFECT, UF_WORLD, ult_hash40("sys_hit_normal_shock"), 0, px, py, 0, sz);
    }
    // a grab that connects (the pull starts); the dash grab's pull too (PB-E11-DK: sp_donkey_cargo_*: the game asks sys_catch at CATCH_DASH_PULL's first tick as at CATCH_PULL's;
    // found again by PB-E12-SAMUS: sp_samus_grapple CATCH_DASH 376, sp_samus_grapple_dnear / _dfar)
    if ((st == UST_CATCH_PULL || (st == UST_CATCH_DASH_PULL && !SM_ENV_ONCE("SM_ULTFX_NODASHCATCH"))) && entered) emit_fx(c, UC_EFFECT, 0, ult_hash40("sys_catch"), UB_SHIELD, 0, 0, 0, 1.0F);
    // a launch that tumbles: smoke at the hip when the hit's hitlag ends, the aura three ticks later and gone five ticks after that
    // (a multi-hit's re-entries of the fly status are not new launches)
    // PB-U-LAUNCHFX (claim ult.vfx.flyroll-aura-turn): where the interpreter runs the tumble, its status code asks both itself (sub_update_damage_fly_effect:
    // req_follow with no joint, the colour of the attacker's player, the aura turned along the flight every frame); this hand-made copy, at the hip and in its
    // frame, replaced that request (fxreq_dup) and stood the aura upright. Kept for the hand ports (ULT_LUA=off, an electric launch).
    const bool fly_lua = ult_lua_common_has(w, e, UST_DAMAGE_FLY);
    // PB-W-UFX-ENDS (claim ult.vfx.flyroll-elec-first): an electric launch's tumble is the hand port's (UltExt.dmg_hand), so neither the interpreted status code nor
    // the rule below (the end of a hit stop, which an electric stop never shows) asked its smoke: the game asks it on the electric stop's last frame
    // (exec_damage_elec_hit_stop: get_damage_stop_frame() == 1 -> FighterStatusDamage__req_fly_roll_smoke_first: the damage energy's speed at least
    // fly_effect_smoke_speed and no NO_SMOKE flag; Pikachu's Thunder, Robin's Thoron / Arcthunder, Lucas's PK smashes). SM_ULTFX_NOELECSMOKE=1: none, as before.
    if (!fly_lua && ULT_DFLY(st) && x->elec_stop && x->stopped && x->stop_damage == 0 && !SM_ENV_ONCE("SM_ULTFX_NOELECSMOKE")) {
        const f32 *ds = x->en[ULT_KE_DAMAGE].speed;
        bool nosm = ult_dlog_attr(w, e) == ult_hash40("collision_attr_rush");
        if (x->dlog.attacker >= 0 && x->dlog.attacker < w->nentities && x->dlog.hitbox >= 0 && x->dlog.hitbox < SM_HITBOXES) {
            const Hitbox *hb = &w->entities[x->dlog.attacker].hit.hb[x->dlog.hitbox];
            nosm = nosm || (hb->state != SM_HB_OFF && (hb->flags & ULT_HBF_NO_FLY_SMOKE));
        }
        if (!nosm && ds[0] * ds[0] + ds[1] * ds[1] >= ult_cp(w, e, "fly_effect_smoke_speed") * ult_cp(w, e, "fly_effect_smoke_speed"))
            emit_fx(c, UC_EFFECT, UF_FOLLOW, ult_hash40("sys_flyroll_smoke"), UB_HIP, 0, 0, 0, 1.0F);
    }
    if (!fly_lua && flyroll_at(u, tick_of(c), 0, i)) emit_fx(c, UC_EFFECT, UF_FOLLOW, ult_hash40("sys_flyroll_smoke"), UB_HIP, 0, 0, 0, 1.0F);
    if (!fly_lua && flyroll_at(u, tick_of(c), 3, i) && u->hist[(tick_of(c) - 3) % UV_HIST].stun[i] >= 55.0F) emit_fx(c, UC_EFFECT, UF_FOLLOW, ult_hash40("sys_flyroll_aura"), UB_HIP, 0, 0, 0, 1.0F);
    if (!fly_lua && flyroll_at(u, tick_of(c), 8, i) && u->hist[(tick_of(c) - 8) % UV_HIST].stun[i] >= 55.0F) emit_fx(c, UC_OFF_KIND, 0, ult_hash40("sys_flyroll_aura"), 0, 0, 0, 0, 0);   // (the status code's aura plays out: the game's frames show it at 436, 15 frames on, hits_smash_100)
    // PT1221 (claim ult.master.axe-impact): Aymr's landing (Byleth's SPECIAL_LW_HIT, 497) asks MASTER_AXE_GROUND and MASTER_AXE_IMPACT, placed once in the world at the
    // axe's head on the floor, 11.217 ahead of him and 0.04 up, turned (0, -90 degrees, 0) facing left, on the status' second record (the game's fx log: sp_master_dhit 415,
    // sp_master_ground 685, port 0; no script holds them). Ours drew no dust where the axe lands (the 2026-12-21 playtest's byleth-fox 3). SM_ULTFX_NOAXEIMPACT=1: off.
    if (st == 497 && started && !SM_ENV_ONCE("SM_ULTFX_NOAXEIMPACT")) {
        const UltChar *mc = ult_char(w, e);
        if (mc && mc->base.name && !strcmp(mc->base.name, "master")) {
            const f32 lr = e->posture.facing < 0 ? -1.0F : 1.0F;
            s_force_rot[1] = 90.0F * lr;
            emit_fx(c, UC_EFFECT, UF_WORLD, ult_hash40("master_axe_ground"), 0, e->posture.pos.x + lr * 11.217F, e->posture.pos.y + 0.0405F, 0.0F, 1.0F);
            emit_fx(c, UC_EFFECT, UF_WORLD, ult_hash40("master_axe_impact"), 0, e->posture.pos.x + lr * 11.217F, e->posture.pos.y + 0.0405F, 0.0F, 1.0F);
            s_force_rot[1] = 0.0F;
        }
    }
    // PT1230b (claim ult.kirby.hammer-hold-fx): the hammer's charge effects come from the hammer article's status code, not a script (the game's fx log, port -1 on the
    // article's "have" joint 0x04d27eea40: sp_kirby_hammer_charge / sp_kirby_w39b_hammer_max). KIRBY_ONIGOROSHI_LIGHT, at the joint, on the tick the hold's quarter flag
    // (0x21000011, 30 frames held) rises; KIRBY_ONIGOROSHI_HOLD, 10 up the joint, the tick after; KIRBY_ONIGOROSHI_HOLD_MAX, 10 up, when the full charge's flag
    // (0x2100000F, 120 frames) rises: the flame round the head the playtest missed (2026-12-30 kirby-fox 4). Both held ones end as the hold leaves for its swing
    // (kill_kind on the ATTACK status' first tick, 436 / 520). Here from the hold-family statuses (0x1F3 .. 0x1FA) on Kirby himself, on the held hammer's joint (UF_ARTJ,
    // as its BODY / SMOKE script requests: Kirby's own skeleton has no "have", and on "top" the flame burned at his hand). SM_ULTFX_NOHAMMERHOLD=1: none.
    if (!SM_ENV_ONCE("SM_ULTFX_NOHAMMERHOLD")) {
        u8 kn = 0;
        const UltChar *hc = ult_char(w, e);
        if (hc && hc->base.name && !strcmp(hc->base.name, "kirby") && st >= 0x1F3 && st <= 0x1FA) {
            bool hq = false, hm = false;
            (void)ult_wk_get_flag(x, 0x21000011u, &hq), (void)ult_wk_get_flag(x, 0x2100000Fu, &hm);
            kn = (u8)((hq ? 1u : 0u) | (hm ? 2u : 0u));
        }
        const u8 kp = pv->khold[i], kpp = ppv ? ppv->khold[i] : kp;
        if ((kn & 1u) && !(kp & 1u)) emit_fx(c, UC_EFFECT, UF_FOLLOW | UF_ARTJ, ult_hash40("kirby_onigoroshi_light"), 0x04d27eea40ull, 0, 0, 0, 1.0F);
        if ((kn & 1u) && (kp & 1u) && !(kpp & 1u)) emit_fx(c, UC_EFFECT, UF_FOLLOW | UF_ARTJ, ult_hash40("kirby_onigoroshi_hold"), 0x04d27eea40ull, 0, 10.0F, 0, 1.0F);
        if ((kn & 2u) && !(kp & 2u)) emit_fx(c, UC_EFFECT, UF_FOLLOW | UF_ARTJ, ult_hash40("kirby_onigoroshi_hold_max"), 0x04d27eea40ull, 0, 10.0F, 0, 1.0F);
        if (!kn && kp) {
            emit_fx(c, UC_OFF_KIND, 0, ult_hash40("kirby_onigoroshi_hold"), 0, 0, 0, 0, 0);
            emit_fx(c, UC_OFF_KIND, 0, ult_hash40("kirby_onigoroshi_hold_max"), 0, 0, 0, 0, 0);
        }
    }
    vstatus_fx(c, x, st, entered);
    vcommon_status_fx(c, w, e, x, st, entered);   // (round 31c: the freeze)
    pbn_bury_fx(u, c, w, e, x, st, entered, p1, pv);   // (PB-NOTES: the buried fighter's soil and smoke)
    (void)w;
}

// (SM_ULTFX_BURNFIT=1 only: the default is the common kinds' scripts, hit_elem_common, claim ult.vfx.elem-hit-common.)
// A fire or electric hit repeats its damage effect on the victim (log: SYS_DAMAGE_FIRE every 4 ticks, three times; SYS_DAMAGE_ELEC every 8,
// five times for Pikachu's jolt and eleven for Fox's reflector: the length is not explained, claim ult.vfx.status-effects). Stateless in the tick:
// a burn is (victim, the hit's tick), so a resimulated tick derives the same events.
static f32 envf(const char *name, f32 dflt);
static f32 ko_rot_z(const World *w, s32 ent);   // (ult_vfx_ko_streaks.inc)
static void derive_burns(UltVfx *u, UvEmit emit, void *ectx, const World *w, u64 tick, u32 *seq)
{
    for (u32 k = 0; k < 8; k++) {
        struct UvBurn *b = &u->burn[k];
        if (!b->used) continue;
        if (!b->elec && b->stun >= VBURN_LAUNCH_STUN && !SM_ENV_ONCE("SM_ULTFX_NOBURNL") && tick >= b->start + 1) {   // claim ult.vfx.burn-launched (round 32c): a launched fire victim's slowing schedule
            f32 bsz;
            bool blast;
            const int due = vburn_burn_due((u32)(tick - b->start - 1), &bsz, &blast);
            if (blast && !due) b->used = false;
            if (!due || b->ent < 0 || b->ent >= w->nentities) continue;
            UvEmitter bem = { emit, ectx, tick, b->ent, seq, pkg_find(u, "common") };
            emit_fx(&bem, UC_EFFECT, UF_FOLLOW, ult_hash40(due == 2 ? "sys_damage_fire_fly" : "sys_damage_fire"), due == 2 ? UB_HEAD_FX : UB_DAMAGE, 0, 0, 0, bsz);
            continue;
        }
        // (purple: 12 repeats, one hit measured. PB-E3-SW: the game's counts over the cache drive's logs are 2 / 3 for flinches (hitstun 6, 15), 12 for launches and for
        //  some flinches, none for Arsene's multi-hits and the Hero's, and the repeats run on through later hits and pummels of another attribute: not a function of
        //  the hit alone, left at 12; claim ult.vfx.purple-repeat)
        u32 period = b->elec == 2 ? 7 : b->elec ? 8 : 4, count = b->elec == 2 ? 12 : b->cnt ? b->cnt : b->elec ? 5 : 3;
        if (tick >= b->start + 1 + (u64)period * count) {
            b->used = false;
            continue;
        }
        if (tick < b->start + 1 || (tick - b->start - 1) % period) continue;
        if (b->ent < 0 || b->ent >= w->nentities) continue;
        UvEmitter em = { emit, ectx, tick, b->ent, seq, pkg_find(u, "common") };
        if (b->elec == 2) emit_fx(&em, UC_EFFECT, UF_FOLLOW, ult_hash40("sys_damage_purple"), UB_DAMAGE, 0, 0, 0, 1.0F);   // (req_follow on the damage joint, ganon 418)
        else if (b->elec) emit_fx(&em, UC_EFFECT, 0, ult_hash40("sys_damage_elec"), UB_DAMAGE, 0, 0, 0, 1.0F);
        else emit_fx(&em, UC_EFFECT, UF_FOLLOW, ult_hash40("sys_damage_fire"), UB_DAMAGE, 0, 0, 0, 1.0F);
    }
}

// ---- the weapons' effects (articles) --------------------------------------------------------------------------------------
//
// Claim ult.vfx.weapon-effects (tier 4: the game's effect log of tests/ultimate/sp_* scenarios, run_probe --fxlog, tools/ult_fxcmp.py). A weapon's
// own status code starts its effects: followers when it is made, a puff when it bounces, a burst where it ends, the followers killed with it. The
// weapons' hand ports carry no effect scripts, so the presentation derives them from the weapon's history (made / bounced / ended).
typedef struct UvWFx {
    const char *name;
    u64 bone;
    f32 ox, oy, oz, size;
    u8 follow;
    f32 rot[3];             // PB-E12-SAMUS: the request's rotation (degrees), 0 when the row has none (Samus's charge ball: -91.2728, -1.7974, 176.373)
} UvWFx;
static f32 envf(const char *name, f32 dflt);
enum { UB_MARIO_FB = 0x031d39a761ull, UB_PIKA_LOOP = 0x0655f96687ull, UB_LINK_ARROW = 0x05d837ee3eull, UB_SAMUS_GUN = 0x031ed91fcaull };
#define WFX_N 4
typedef struct UvWeapon {
    s32 kind;
    UvWFx made[WFX_N];      // when it is made (followers first)
    UvWFx go[WFX_N];        // when its status becomes start_status (Link's arrow: FLY; Samus's charge shot: the flight), and then the made followers in kill_go die
    UvWFx bounce[WFX_N];    // when its vertical speed turns upward (bounce_frame: its motion frame starts over)
    UvWFx every[2];         // every `period` ticks from the tick it was made (Cloud's wave's smoke)
    UvWFx late[2];          // `late_by` ticks after the one it was made on (PB-E10-LINK: Link's bomb asks the aura two ticks after the summon, the game's sp_link_bomb 337 / 339)
    u32 late_by;
    UvWFx end[WFX_N];       // where it ends (world place), only after it hit (end_hit_only) or always
    const char *kill[WFX_N];       // followers killed when it ends
    const char *kill_go[2];        // followers killed when `go` starts
    bool end_hit_only;
    bool bounce_kill;       // a bounce first removes the followers (Pikachu's: remove_all)
    // PT1219 (claim ult.pikachu.jolt-bound-kill): the kill list (at the end and at a bounce) reaches the weapon's placed-once requests too (the jolt's BOUND arc:
    // the game's remove_all at each bounce and at the hit; Eden frames of sp_pikachu_ground: one arc, gone on the next bounce, 376, and at the hit, 400)
    bool kill_placed;
    bool bounce_frame;
    bool go_lerp;           // the go followers' size is the weapon's charge ratio
    f32 go_lerp_min;        // ... from this size at no charge to 1 at the full charge (0: the ratio itself)
    UvWFx land[2];          // asked when the weapon comes down from the air onto a floor while it stands (Gale Strike's smoke: R7-U-MIIARTS2)
    s32 start_status;       // -1: none
    u32 period;
    bool start_after;       // the statuses after start_status count as it too (Link's boomerang: FLY and TURN; its catch, HAVED again, ends it)
    bool made_held;         // `made` only when it is made in the hand (Link's bomb: the throw makes it again in the sim, the game asks the summon once)
    bool bounce_touch;      // `bounce` on the record the floor stops its fall (the sim's touch hand-on is set: Link's bomb), whatever its status
    // PB-E-SHZ: at frame `frame` of status `status` (the weapon's UltArticle.status_frame): kill the follower `kill`, then start `fx` (Sheik's Burst Grenade: the pin, its
    // spark and the wind as the fuse burns; a row with neither ends the list)
    struct { s32 status; u32 frame; const char *kill; UvWFx fx; } step[8];
    // PB-E2-CL: the weapon's air form (UltArticle.air): made in the air, `made_air` instead of `made` and no `every`; turned air while it stands (off a
    // ledge), the `kill` followers die and `made_air` starts (Cloud's Blade Beam: its status code follows cloud_hakogeki_wave2 in the air, wave1 on the
    // ground, killing the other; the smoke is its ground motion's FOOT_EFFECT; claim ult.cloud.wave-air-fx)
    UvWFx made_air[2];
    bool end_detach;        // its end lets the `kill` followers play out (detach_kind) rather than removing them (the Blade Beam: sp_cloud_ground 384, _air 379, _limit 805)
    // PB-E3-SI: the row only adds what the weapon's status code asks (its end's burst) and its own effect scripts still run (derive_art_scripts; Simon's axe)
    bool keep_scripts;
    // PB-E5-RYU: the end the status code picks by a work value of the weapon (ult_article_hand_work id end_work, recorded each tick in UvHist.atype): nonzero ends with
    // end_alt (Ryu's Shakunetsu Hadoken, INT_TYPE 1: RYU_SYAKUNETSU_HIT where the Hadoken asks RYU_HADOKEN_HIT, sp_ryu_w47a_b41236 432)
    u32 end_work;
    UvWFx end_alt[2];
    // PB-E12-SAMUS (claim ult.samus.cshot-full-fx): a flight at full charge (the charge ratio 1) starts `go_full` instead of `go` (SAMUS_CSHOT_BULLET_SUB_B for _SUB_A), and its ground
    // flame `ground` stands on the floor below it at its first record and again from the 7th, every 8 records (sp_samus_cshot_store 555 / 562 / 570, sp_samusd_charge 715 .. 746)
    UvWFx go_full[WFX_N];
    UvWFx ground;
    // PB-U-BUG-LOOK (claim ult.vfx.para-bullet): a weapon made at full charge (its charge ratio, UltArticle.lerp, 1) starts `made_full` instead of `made`
    // (Zero Suit Samus's Paralyzer: SZERO_BULLET_L for the charged shot, SZERO_BULLET_S for the tap)
    UvWFx made_full[2];
    // ULT-LINKBOMB (claim ult.link.bomb-fx-scale): the weapon's model scale param (group, name): its followers (made, late) are asked at their size x it, as the game's
    // follower takes the scale of the joint it follows (Link's bomb, linkbomb_scale_mul 1.35: LINK_BOMB_AURA's request size 1.35 in the game's set block, ticks
    // 356 .. 368 of pt_link_bomb_look, where ours asked 1.0 and its glow sat inside the bomb). The placed-once rows (go, bounce, end) keep their own size.
    // scale_k: a measured factor where the param is not known (Toon Link's and Young Link's sparks: 0.6 in the game's set blocks).
    const char *scale_group, *scale_name;
    f32 scale_k;
} UvWeapon;
// The weapon is in its start status (or one after it, start_after)
static bool wp_going(const UvWeapon *wp, s32 st) { return wp->start_status >= 0 && (st == wp->start_status || (wp->start_after && st > wp->start_status)); }
// {name, bone, ox, oy, oz, size, follow}
static const UvWeapon kWeapons[] = {
    // Fox's blaster bullet (sp_fox_ground: 350 follow, 358 the hit where it ends)
    { .kind = ULT_WK_FOX_BLASTER_BULLET, .made = { { "fox_blaster_bullet", 0, 0, 0, 0, 1.0F, 1 } }, .end = { { "fox_blaster_hit", 0, 0, 0, 0, 1.0F, 0 } }, .kill = { "fox_blaster_bullet" }, .end_hit_only = true, .start_status = -1 },
    // Mario's fireball (sp_mario_neutral: 336 follow, 345 / 372 the bounces)
    { .kind = ULT_WK_MARIO_FIREBALL, .made = { { "mario_fb_bullet_l", UB_MARIO_FB, 0, 1.8F, 0, 1.0F, 1 } }, .bounce = { { "mario_fb_bound", 0, 0, -1.0F, 0, 1.0F, 0 } }, .kill = { "mario_fb_bullet_l" }, .start_status = -1 },
    // Pikachu's jolt (sp_pikachu_jolt: 338 made and every 16 ticks after, each landing removes the loop)
    { .kind = ULT_WK_PIKACHU_DENGEKI, .made = { { "sys_down_smoke", 0, 0, -2.0F, 0, 0.6F, 0 }, { "pikachu_dengeki_loop", UB_PIKA_LOOP, 0, 0, 0, 1.0F, 1 }, { "pikachu_dengeki_bound", 0, 0, 0, 0, 1.0F, 0 } },
      .bounce = { { "sys_down_smoke", 0, 0, -2.0F, 0, 0.6F, 0 }, { "pikachu_dengeki_loop", UB_PIKA_LOOP, 0, 0, 0, 1.0F, 1 }, { "pikachu_dengeki_bound", 0, 0, 0, 0, 1.0F, 0 } },
      .kill = { "pikachu_dengeki_loop", "pikachu_dengeki_bound" }, .bounce_kill = true, .kill_placed = true, .bounce_frame = true, .start_status = -1 },
    // Pichu's jolt (PT1219, the playtest's pichu-fox 2: no electricity at all; the game's fx sweep, pichu nb 2279: SYS_DOWN_SMOKE, PICHU_DENGEKI_LOOP on the Sphere
    // joint and PICHU_DENGEKI_BOUND, as Pikachu's): the row was missing, so the weapon asked nothing
    // PT1219 (claim ult.reflet.elwind-bullet): each Elwind whirlwind asks REFLET_ELWIND_BULLET (the green blades and their trails) on its top the record it is
    // made (fx sweep reflet ub 2869 / 2889, ub_air 4077 / 4097: req_follow, the weapon's own status code); its effect scripts still run (the floor's smoke).
    { .kind = ULT_WK_REFLET_ELWIND, .made = { { "reflet_elwind_bullet", 0, 0, 0, 0, 1.0F, 1 } }, .kill = { "reflet_elwind_bullet" }, .start_status = -1, .keep_scripts = true },
    { .kind = ULT_WK_PICHU_DENGEKI, .made = { { "sys_down_smoke", 0, 0, -2.0F, 0, 0.6F, 0 }, { "pichu_dengeki_loop", UB_PIKA_LOOP, 0, 0, 0, 1.0F, 1 }, { "pichu_dengeki_bound", 0, 0, 0, 0, 1.0F, 0 } },
      .bounce = { { "sys_down_smoke", 0, 0, -2.0F, 0, 0.6F, 0 }, { "pichu_dengeki_loop", UB_PIKA_LOOP, 0, 0, 0, 1.0F, 1 }, { "pichu_dengeki_bound", 0, 0, 0, 0, 1.0F, 0 } },
      .kill = { "pichu_dengeki_loop", "pichu_dengeki_bound" }, .bounce_kill = true, .kill_placed = true, .bounce_frame = true, .start_status = -1 },
    // Link's arrow (sp_link_arrow: 335 when it flies, 356 the puff where it sticks)
    { .kind = ULT_WK_LINK_BOWARROW, .go = { { "link_arrow_trace", UB_LINK_ARROW, 0, 0, 1.0F, 1.0F, 1 }, { "link_arrow", UB_LINK_ARROW, 0, 0, 0, 1.0F, 1 } }, .end = { { "sys_run_smoke", 0, -2.5F, 0, 0, 0.6F, 0 } },
      .kill = { "link_arrow_trace", "link_arrow" }, .start_status = ULT_WS_ARROW_FLY },
    // Samus's charge shot (sp_samus_cshot: 333 the charge ball, 382 the flight, killed 407 where it ends); the offset is the charge ball's in the hand
    // PB-E12-SAMUS: the charge ball's request carries the script's rotation (-91.2728, -1.7974, 176.373: the game's log, sp_samus_cshot_store 353); the full charge (sub_b for sub_a, the ground flame)
    // and Dark Samus's own set (SAMUSD_CSHOT_*, sp_samusd_charge: the row was missing for her)
    { .kind = ULT_WK_SAMUS_CSHOT, .made = { { "samus_cshot_bullet", UB_SAMUS_GUN, 7.98004F, -0.50584F, -0.25092F, 1.0F, 1, { -91.2728F, -1.7974F, 176.373F } } },
      .go = { { "samus_cshot_bullet_sub_a", 0, 0, 0, 0, 1.0F, 1 }, { "samus_cshot_bullet_sub", 0, 0, 0, 0, 1.0F, 1 } },
      .go_full = { { "samus_cshot_bullet_sub_b", 0, 0, 0, 0, 1.0F, 1 }, { "samus_cshot_bullet_sub", 0, 0, 0, 0, 1.0F, 1 } }, .ground = { "samus_cshot_ground", 0, 0, 0, 0, 1.0F, 0, { 0, -90.0F, 0 } },
      .kill = { "samus_cshot_bullet", "samus_cshot_bullet_sub", "samus_cshot_bullet_sub_a", "samus_cshot_bullet_sub_b" }, .kill_go = { "samus_cshot_bullet" }, .go_lerp = true, .start_status = 1 },
    { .kind = ULT_WK_SAMUSD_CSHOT, .made = { { "samusd_cshot_bullet", UB_SAMUS_GUN, 7.98004F, -0.50584F, -0.25092F, 1.0F, 1, { -91.2728F, -1.7974F, 176.373F } } },
      .go = { { "samusd_cshot_bullet_sub_a", 0, 0, 0, 0, 1.0F, 1 }, { "samusd_cshot_bullet_sub", 0, 0, 0, 0, 1.0F, 1 } },
      .go_full = { { "samusd_cshot_bullet_sub_b", 0, 0, 0, 0, 1.0F, 1 }, { "samusd_cshot_bullet_sub", 0, 0, 0, 0, 1.0F, 1 } }, .ground = { "samusd_cshot_ground", 0, 0, 0, 0, 1.0F, 0, { 0, -90.0F, 0 } },
      .kill = { "samusd_cshot_bullet", "samusd_cshot_bullet_sub", "samusd_cshot_bullet_sub_a", "samusd_cshot_bullet_sub_b" }, .kill_go = { "samusd_cshot_bullet" }, .go_lerp = true, .start_status = 1 },
    // R6-U-MIIARTS (claim ult.mii.weapon-fx): the Miis' weapons whose effects their status code asks (no Mii is recorded in the game: the sets are the packages' own,
    // the requests the lifted status code's, ult_ft_mii_art.inc). The Charge Blast as Samus's charge shot (miigunner_gunnercharge CHARGE / SHOOT init: MIIGUNNER_CSHOT_BULLET
    // on top while it charges, _SUB_B, the shot's only set, once it flies; the size lerped by the charge); Gale Strike's whirlwind on top and its smoke 4 under it on the
    // ground (FLY main, killed when it leaves the floor); the bullets no script asks, the Laser Blaze's, Lunar Launch's and the Shuriken of Light's, follow it as Fox's
    // blaster bullet does (MIIGUNNER_BLASTER_BULLET, _BOTTOM_BULLET with _BOTTOM_HIT where it ends, MIISWORDSMAN_HIKARI_SYURIKEN). The rest run their own effect scripts.
    { .kind = ULT_WK_MIIGUNNER_GUNNERCHARGE, .made = { { "miigunner_cshot_bullet", UB_SAMUS_GUN, 7.98004F, -0.50584F, -0.25092F, 1.0F, 1, { -91.2728F, -1.7974F, 176.373F } } },
      .go = { { "miigunner_cshot_bullet_sub_b", 0, 0, 0, 0, 1.0F, 1 } },
      .kill = { "miigunner_cshot_bullet", "miigunner_cshot_bullet_sub_b" }, .kill_go = { "miigunner_cshot_bullet" }, .go_lerp = true, .start_status = 1,
      .go_lerp_min = 0.3F },   // (R7-U-MIIARTS2: SHOOT init reads param_gunnercharge min_scale 0.3 / max_scale 1 with FLOAT_CHARGE for the _SUB_B request; claim ult.mii.weapon-fx)
    { .kind = ULT_WK_MIIGUNNER_RAPIDSHOT_BULLET, .made = { { "miigunner_blaster_bullet", 0, 0, 0, 0, 1.0F, 1 } }, .kill = { "miigunner_blaster_bullet" }, .start_status = -1 },
    { .kind = ULT_WK_MIIGUNNER_BOTTOMSHOOT, .made = { { "miigunner_bottom_bullet", 0, 0, 0, 0, 1.0F, 1 } }, .end = { { "miigunner_bottom_hit", 0, 0, 0, 0, 1.0F, 0 } },
      .kill = { "miigunner_bottom_bullet" }, .start_status = -1 },
    { .kind = ULT_WK_MIISWORDSMAN_LIGHTSHURIKEN, .made = { { "miiswordsman_hikari_syuriken", 0, 0, 0, 0, 1.0F, 1 } }, .kill = { "miiswordsman_hikari_syuriken" }, .start_status = -1 },
    { .kind = ULT_WK_MIISWORDSMAN_TORNADOSHOT, .made = { { "miiswordsman_tornado", 0, 0, 0, 0, 1.0F, 1 }, { "miiswordsman_tornado_smoke", 0, 0, -4.0F, 0, 1.0F, 1 } },
      .made_air = { { "miiswordsman_tornado", 0, 0, 0, 0, 1.0F, 1 } }, .kill = { "miiswordsman_tornado", "miiswordsman_tornado_smoke" }, .start_status = -1, .keep_scripts = true,
      .land = { { "miiswordsman_tornado_smoke", 0, 0, -4.0F, 0, 1.0F, 1 } } },   // (FLY main.loop: the smoke when it lands, killed when it leaves the floor)
    // Ryu's hadoken (sp_ryu_art: 351 follow, 411 the hit where it ends)
    // PB-E5-RYU (claim ult.vfx.weapon-hand-work): its effect scripts follow (effect_move_<s/m/w>: RYU_HADOKEN_BULLET, BULLET2 when FLAG_COMMAND; the Shakunetsu's
    // effect_move_sp*: RYU_SYAKUNETSU_BULLET), the row adds the status code's hit burst (RYU_SYAKUNETSU_HIT for INT_TYPE 1); the followers are detached at its removal (kWfxRows), not killed: the game's
    // log has detach_all 5 after the burst (sp_ryu_hadohit 350)
    { .kind = ULT_WK_RYU_HADOKEN, .end = { { "ryu_hadoken_hit", 0, 0, 0, 0, 1.0F, 0 } }, .end_hit_only = true, .start_status = -1, .keep_scripts = true,
      .end_work = 0x1000000Au, .end_alt = { { "ryu_syakunetsu_hit", 0, 0, 0, 0, 1.0F, 0 } } },
    // Ken's (sp_ken_art 411): the same with his own names (his agent reads Ryu's work ids; no Shakunetsu)
    { .kind = ULT_WK_KEN_HADOKEN, .end = { { "ken_hadoken_hit", 0, 0, 0, 0, 1.0F, 0 } }, .end_hit_only = true, .start_status = -1, .keep_scripts = true },
    // Cloud's Blade Beam (sp_cloud_art: 357 the wave and its smoke every 4 ticks, 384 the hit where it ends on Fox; none for a beam that runs out)
    { .kind = ULT_WK_CLOUD_WAVE, .made = { { "cloud_hakogeki_wave1", 0, 0, 0, 0, 1.0F, 1 }, { "cloud_hakogeki_smoke", 0, 4.0F, 0, 0, 0.9F, 0 } }, .every = { { "cloud_hakogeki_smoke", 0, 4.0F, 0, 0, 0.9F, 0 } },
      .end = { { "cloud_hakogeki_hit", 0, 0, 0, 0, 1.0F, 0 } }, .kill = { "cloud_hakogeki_wave1", "cloud_hakogeki_wave2" }, .end_hit_only = true, .start_status = -1, .period = 4,   // (PB-X-HITFX: the hit only: sp_cloud_limit_hit 650, a beam running out in the air, asks none; claim ult.vfx.weapon-no-hit-set)
      .made_air = { { "cloud_hakogeki_wave2", 0, 0, 0, 0, 1.0F, 1 } }, .end_detach = true },
    // Link's sword beam (the forward smash at 0 percent; PB-NOTES-D, pbnd link.txt: 316 the follower when it is made, 341 the hit where it ends on Fox, size 0.7)
    { .kind = ULT_WK_LINK_SWORDBEAM, .made = { { "link_swordbeam", 0, 0, 0, 0, 1.0F, 1 } }, .kill = { "link_swordbeam" }, .start_status = -1 },   // (its hit burst is the HIT status row of ult_vfx_wfx.inc)
#include "ult_vfx_weapon_rows.inc"
#include "ult_vfx_pbe_rows.inc"
};

static void emit_wfx(const UvEmitter *c, const UvWFx *f, f32 sx, f32 sy, f32 sizemul)
{
    if (!f->name) return;
    const bool rot = f->rot[0] != 0.0F || f->rot[1] != 0.0F || f->rot[2] != 0.0F;
    if (rot) memcpy(s_force_rot, f->rot, sizeof s_force_rot);
    if (f->follow) emit_fx(c, UC_EFFECT, UF_FOLLOW | UF_ART, ult_hash40(f->name), f->bone, f->ox, f->oy, f->oz, f->size * sizemul);
    else if (sx > -1e8F) emit_fx(c, UC_EFFECT, UF_WORLD, ult_hash40(f->name), 0, sx + f->ox, sy + f->oy, f->oz, f->size * sizemul);
    else emit_fx(c, UC_EFFECT, UF_ART, ult_hash40(f->name), f->bone, f->ox, f->oy, f->oz, f->size * sizemul);
    if (rot) s_force_rot[0] = s_force_rot[1] = s_force_rot[2] = 0.0F;
}

// A placed-once request (req_on_joint, no follow) of a weapon that is there this record: put in the world where the weapon is, so that it plays out after the weapon
// is gone (Link's bomb's explosion, LINK_BOMB, 30 frames long, was drawn only while the bomb stood: its last record and one more; the owner's playtest note "lacks
// explosion effect", PB-NOTES, claim ult.link.bomb-blast-fx); a follower stays on the weapon
static void emit_wfx_here(const UvEmitter *c, const UvWFx *f, const UvHist *r, s32 i, f32 sizemul)
{
    if (!f->name) return;
    if (f->follow || SM_ENV_ONCE("SM_ULTFX_ARTPLACED")) {
        emit_wfx(c, f, -1e9F, 0, sizemul);
        return;
    }
    const f32 fx = r->afac[i] < 0 ? -1.0F : 1.0F;
    // (claim ult.vfx.weapon-frame: placed in the world with the weapon's frame, the facing's turn about y)
    const bool turn = envf("SM_ULTFX_ARTAX", 1.0F) != 0.0F && s_force_rot[0] == 0.0F && s_force_rot[1] == 0.0F && s_force_rot[2] == 0.0F;
    if (turn) s_force_rot[1] = 90.0F * fx;
    emit_fx(c, UC_EFFECT, UF_WORLD, ult_hash40(f->name), 0, r->apos[i][0] + f->ox * fx, r->apos[i][1] + f->oy, f->oz, f->size * sizemul);
    if (turn) s_force_rot[1] = 0.0F;
}

#include "ult_vfx_bind_star.inc"
#include "ult_vfx_demon_blaster.inc"

static void derive_art(UltVfx *u, UvEmit emit, void *ectx, const World *w, u64 tick, u32 *seq, const UvHist *r, const UvHist *pv)
{
    if (!pv) return;
    for (s32 i = 0; i < SM_MAX_ENTITIES; i++) {
        bool now = r->akind[i] >= 0 && !r->aend[i], was = pv->akind[i] >= 0 && !pv->aend[i];
        bool same = now && was && r->aborn[i] == pv->aborn[i] && r->akind[i] == pv->akind[i];
        UvEmitter em = { emit, ectx, tick, i, seq, -1 };
        // PB-U-PTCL2 (claim ult.vfx.thunder-detach): when the first bolt reaches the caster (SPECIAL_LW_HIT, status 487) every bolt of the cast detaches its
        // effects (the game's request log: detach_all 10 on each bolt, sp_pikachu_ground 653): they stop following and are told to end, so lightning1
        // (0x755, fade 3) is drawn two more ticks where it hung on the lingering bolts for 17. SM_ULTFX_NOTHUNDERDETACH=1: off.
        if (same && (r->akind[i] == ULT_WK_PIKACHU_KAMINARI || r->akind[i] == ULT_WK_PICHU_KAMINARI) && i < w->nentities && !SM_ENV_ONCE("SM_ULTFX_NOTHUNDERDETACH")) {
            const Entity *oe = world_entity((World *)w, w->entities[i].art.spawner);
            const s32 oi = oe ? (s32)(oe - w->entities) : -1;
            if (oi >= 0 && oi < SM_MAX_ENTITIES && r->status[oi] == 487 && pv->status[oi] != 487) emit_fx(&em, UC_DETACH, 0, 0, 0, 10.0F, 0, 0, 0);
        }
        if (SM_ENV_ONCE("SM_ULTFX_ARTDBG") && (now || was)) fprintf(stderr, "art tick %llu ent %d kind %d now %d was %d same %d st %d stf %u fr %.1f vy %.3f hit %d end %d\n", (unsigned long long)tick, i, r->akind[i], now, was, same, r->astatus[i], r->astf[i], r->afr[i], r->avy[i], r->ahit[i], r->aend[i]);
        if (derive_demon_blaster(&em, r, pv, i, now, was, same, tick)) continue;
        if (was) {
            const UvWeapon *wp = NULL;
            for (u32 k = 0; k < sizeof kWeapons / sizeof *kWeapons; k++)
                if (kWeapons[k].kind == pv->akind[i]) wp = &kWeapons[k];
            // ended: gone, or (a weapon with a start status) out of it: its followers die, the burst where it was
            bool over = !same || (wp && wp_going(wp, pv->astatus[i]) && !wp_going(wp, r->astatus[i]));
            if (wp && over && (wp->start_status < 0 || wp_going(wp, pv->astatus[i]))) {   // (a weapon that never got going, Link's held arrow, has nothing to end)
                bool hit = pv->ahit[i] || (r->akind[i] >= 0 && r->aborn[i] == pv->aborn[i] && r->ahit[i]);
                for (s32 j = 0; j < w->nentities && j < SM_MAX_ENTITIES && !hit; j++) {   // (it is gone at once when it hits: a fighter near where it was took a hit this tick)
                    if (r->status[j] == -2 || pv->status[j] == -2) continue;
                    f32 dx = w->entities[j].posture.pos.x - pv->apos[i][0];
                    if ((r->pct[j] > pv->pct[j] + 0.001F || r->lag[j] > pv->lag[j]) && dx < 20.0F && dx > -20.0F) hit = true;
                }
                if (SM_ENV_ONCE("SM_ULTFX_ARTDBG")) fprintf(stderr, "art end tick %llu ent %d hit %d\n", (unsigned long long)tick, i, hit);
                for (u32 q = 0; q < WFX_N; q++)
                    if (wp->kill[q]) emit_fx(&em, wp->end_detach ? UC_DETACH : UC_OFF_KIND, wp->kill_placed ? UF_PLACED : 0, ult_hash40(wp->kill[q]), 0, 0, 0, 0, 0);
                if ((!wp->end_hit_only || hit) && wp->end_work && pv->atype[i])
                    for (u32 q = 0; q < 2; q++) emit_wfx(&em, &wp->end_alt[q], pv->apos[i][0], pv->apos[i][1], 1.0F);
                else if (!wp->end_hit_only || hit)
                    for (u32 q = 0; q < WFX_N; q++) emit_wfx(&em, &wp->end[q], pv->apos[i][0], pv->apos[i][1], 1.0F);
            }
        }
        if (now) {
            for (u32 k = 0; k < sizeof kWeapons / sizeof *kWeapons; k++) {
                const UvWeapon *wp = &kWeapons[k];
                if (wp->kind != r->akind[i]) continue;
                bool made = !same && !wp_going(wp, r->astatus[i]) && (!wp->made_held || r->astatus[i] == ULT_WS_BOMB_HOLD);   // (a flight that is a new weapon is not made twice)
                bool go = wp_going(wp, r->astatus[i]) && (!same || !wp_going(wp, pv->astatus[i]));
                bool bounce = same && (wp->start_status < 0 || wp_going(wp, r->astatus[i])) &&
                              (wp->bounce_frame ? r->afr[i] < pv->afr[i] - 1.0F : (pv->avy[i] < -0.01F && r->avy[i] > 0.01F));
                if (wp->bounce_touch) bounce = same && r->atouch[i] && !pv->atouch[i];
                // (PB-E10-LINK: only a touch that bounces asks the burst; the one that comes to rest, from a fall under 0.6, leaves with the sound alone: sp_link_bomb 487
                // against the game's 408 / 447 / 471, sp_link_bomb_hit 487 .. 518; SM_ULTFX_BOUNDREST=1 asks it too, as before)
                if (bounce && wp->bounce_touch && fminf(pv->avy[i], r->avy[i]) > -0.6F && !SM_ENV_ONCE("SM_ULTFX_BOUNDREST")) bounce = false;
                const bool air = wp->made_air[0].name && r->aair[i];
                const bool wsc = !SM_ENV_ONCE("SM_ULTFX_NOWEAPONSCALE");
                const f32 fsc = wsc && wp->scale_group && i < w->nentities ? ult_vl(w, &w->entities[i], wp->scale_group, wp->scale_name) : wsc && wp->scale_k > 0.0F ? wp->scale_k : 1.0F;
                const f32 fs = fsc > 0.0F ? fsc : 1.0F;
                if (made && air)
                    for (u32 q = 0; q < 2; q++) emit_wfx(&em, &wp->made_air[q], -1e9F, 0, 1.0F);
                else if (made && wp->made_full[0].name && r->alerp[i] >= 0.999F)
                    for (u32 q = 0; q < 2; q++) emit_wfx(&em, &wp->made_full[q], -1e9F, 0, 1.0F);
                else if (made)
                    for (u32 q = 0; q < WFX_N; q++) emit_wfx(&em, &wp->made[q], -1e9F, 0, fs);
                if (wp->land[0].name && same && !r->aair[i] && pv->aair[i])   // (came down onto a floor: the floor's followers start)
                    for (u32 q = 0; q < 2; q++) emit_wfx(&em, &wp->land[q], -1e9F, 0, 1.0F);
                if (air && same && !pv->aair[i]) {   // (turned air while it stands: the ground followers die, the air ones start)
                    for (u32 q = 0; q < WFX_N; q++)
                        if (wp->kill[q]) emit_fx(&em, UC_OFF_KIND, 0, ult_hash40(wp->kill[q]), 0, 0, 0, 0, 0);
                    for (u32 q = 0; q < 2; q++) emit_wfx(&em, &wp->made_air[q], -1e9F, 0, 1.0F);
                }
                if (go) {
                    for (u32 q = 0; q < 2; q++)
                        if (wp->kill_go[q] && SM_ENV_ONCE("SM_ULTFX_KILLBALL")) emit_fx(&em, UC_OFF_KIND, 0, ult_hash40(wp->kill_go[q]), 0, 0, 0, 0, 0);
                    const bool full = wp->go_full[0].name && r->alerp[i] >= 0.999F && !SM_ENV_ONCE("SM_ULTFX_NOCSHOTFULL");
                    for (u32 q = 0; q < WFX_N; q++) emit_wfx_here(&em, full ? &wp->go_full[q] : &wp->go[q], r, i, wp->go_lerp && wp->go_lerp_min > 0.0F ? wp->go_lerp_min + (1.0F - wp->go_lerp_min) * r->alerp[i] : wp->go_lerp && r->alerp[i] > 0.0F ? r->alerp[i] : 1.0F);
                }
                // the full charge's ground flame, on the floor under the shot (claim ult.samus.cshot-full-fx)
                if (wp->ground.name && wp_going(wp, r->astatus[i]) && r->alerp[i] >= 0.999F && !SM_ENV_ONCE("SM_ULTFX_NOCSHOTFULL") &&
                    (!same || !wp_going(wp, pv->astatus[i]) || (r->astf[i] >= 7 && (r->astf[i] - 7) % 8 == 0 && r->astf[i] != pv->astf[i]))) {
                    f32 fd = 0.0F;
                    const s32 fl = env_floor_below(w, (Vec2){ r->apos[i][0], r->apos[i][1] + 1.0F }, &fd);
                    if (fl >= 0) emit_wfx(&em, &wp->ground, r->apos[i][0], r->apos[i][1] + 1.0F + fd, 1.0F);   // (floor_dist: the floor's y less the probe's, negative below)
                }
                if (wp->late[0].name && same && !air && (!wp->made_held || r->astatus[i] == ULT_WS_BOMB_HOLD) && wp->late_by && tick == (u64)r->aborn[i] + 2 + wp->late_by && !SM_ENV_ONCE("SM_ULTFX_NOLATE"))   // (born is two ticks before the first one it is seen on)
                    for (u32 q = 0; q < 2; q++) emit_wfx(&em, &wp->late[q], -1e9F, 0, fs);
                if (!made && !air && wp->period && same && tick > r->aborn[i] + 2 && (tick - r->aborn[i] - 2) % wp->period == 0)   // (born is two ticks before the first one it is seen on)
                    emit_wfx(&em, &wp->every[0], -1e9F, 0, 1.0F);
                if (bounce) {
                    if (wp->bounce_kill)
                        for (u32 q = 0; q < WFX_N; q++)
                            if (wp->kill[q]) emit_fx(&em, UC_OFF_KIND, wp->kill_placed ? UF_PLACED : 0, ult_hash40(wp->kill[q]), 0, 0, 0, 0, 0);
                    for (u32 q = 0; q < WFX_N; q++) emit_wfx_here(&em, &wp->bounce[q], r, i, 1.0F);
                }
                for (u32 q = 0; q < 8 && (wp->step[q].kill || wp->step[q].fx.name); q++) {   // (a status's frame: on the record it is reached, once)
                    if (r->astatus[i] != wp->step[q].status || r->astf[i] != wp->step[q].frame || (same && pv->astatus[i] == r->astatus[i] && pv->astf[i] == r->astf[i])) continue;
                    if (wp->step[q].kill) emit_fx(&em, UC_OFF_KIND, 0, ult_hash40(wp->step[q].kill), 0, 0, 0, 0, 0);
                    emit_wfx_here(&em, &wp->step[q].fx, r, i, 1.0F);
                }
            }
        }
    }
    (void)u;
}

// The effect a *_WORK command names (claim ult.vfx.work-effect-kind): the fighter's work when the sim holds a hash40 there, else the value the
// fighter's set-up writes for its costume (ult_vfx_rules.h). 0 when unknown (the command then starts nothing: the effect is not guessed).
static u64 work_effect(const UltVfx *u, const World *w, const Entity *e, u32 id)
{
    if (!id || e->kind != SM_KIND_FIGHTER) return 0;
    if (!w) return u->pup && u->pup->kind >= 0 && u->pup->kind < ULT_NKINDS ? ult_vfx_work_effect(kUltKindNames[u->pup->kind], u->costume[0], id) : 0;   // (the puppet: its costume's)
    u64 v = 0;
    if (ult_wk_get_int64(ult_cext(e), id, &v) && (v >> 32) & 0xFF) return v & 0xFFFFFFFFFFull;   // (a hash40 carries its length in bits 32..39)
    const UltChar *c = ult_char(w, e);
    const char *fname = c && c->base.kind >= 0 && c->base.kind < ULT_NKINDS ? kUltKindNames[c->base.kind] : NULL;
    const s32 port = e->fighter.port;
    return ult_vfx_work_effect(fname, port >= 0 && port < UV_PORTS ? u->costume[port] : 0, id);
}

// A colour an effect script reads from a work float (claim ult.vfx.work-colour, PB-E6-INK): effect.prc's ink_effect_color of the costume of the fighter (or of a
// weapon's owner) for the works ult_vfx_rules.h ult_vfx_work_colour names. False when the work is not one of those or the table was not read.
static bool work_colour(const UltVfx *u, const World *w, const Entity *e, u32 id, f32 *out)
{
    const char *module = NULL, *agent = NULL;
    const Entity *f = e;
    if (!w) return false;   // (the puppet: not read)
    if (e->kind == SM_KIND_ARTICLE) {
        if (!ult_article_agent((World *)w, e, &module, &agent)) return false;
        const s32 o = e->link.owner >= 0 ? (s32)(e->link.owner & 0xFF) : -1;
        f = o >= 0 && o < w->nentities ? &w->entities[o] : NULL;
        if (!f || f->kind != SM_KIND_FIGHTER) return false;
    } else if (e->kind == SM_KIND_FIGHTER) {
        const UltChar *c = ult_char(w, e);
        module = c && c->base.kind >= 0 && c->base.kind < ULT_NKINDS ? kUltKindNames[c->base.kind] : NULL;
        agent = s_held_agent;   // (a held article's script on its owner: the article's works)
    } else return false;
    const int comp = ult_vfx_work_colour(module, agent, id);
    if (comp < 0 || !u->ink_n) return false;
    const s32 port = f->fighter.port;
    const s32 cs = port >= 0 && port < UV_PORTS ? u->costume[port] : 0;
    *out = u->ink[(u32)cs % u->ink_n][comp];
    return true;
}

// The effect an EFFECT_VARIATION / EFFECT_FOLLOW_VARIATION names (claim ult.vfx.effect-variation): the base "tamago_kakera" with the variation (the costume colour,
// FIGHTER_INSTANCE_WORK_ID_INT_COLOR / WEAPON_YOSHI_TAMAGO_INSTANCE_WORK_ID_INT_COLOR) is YOSHI_TAMAGO_KAKERA_<colour + 1> (ef_yoshi.eff entries 14 .. 21; the game's
// request for costume 0 is _01: fxsweep yoshi's game log, 4 placed and 2 following). An unknown base is asked as written (it names no effect: nothing starts).
// A weapon's (the thrown egg's burst) colour is its spawner's.
static u64 variation_effect(const UltVfx *u, const World *w, const Entity *e, u64 base)
{
    static u64 k_kakera;
    if (!k_kakera) k_kakera = ult_hash40("tamago_kakera");
    if (base != k_kakera || SM_ENV_ONCE("SM_ULTFX_NOVARIATION")) return base;
    const Entity *f = e;
    if (w && e->kind == SM_KIND_ARTICLE) f = world_entity((World *)w, e->art.spawner);
    const s32 port = f && f->kind == SM_KIND_FIGHTER ? f->fighter.port : 0;
    const s32 cs = port >= 0 && port < UV_PORTS ? u->costume[port] : 0;
    char name[40];
    snprintf(name, sizeof name, "yoshi_tamago_kakera_%02d", (int)((u32)cs % 8u) + 1);
    return ult_hash40(name);
}

// A fighter's effect script commands scanned for this tick (scan_script) as UVFX_EV_EFFECT events: the motion's script, or one call_script_single named (ult_call_script_single_cat).
#include "ult_vfx_kamui.inc"

static void emit_script_cmds(const UltVfx *u, const World *w, UvEmit emit, void *ectx, const Entity *e, s32 i, u32 *seq, u64 tick, const UvCmd *cmds, u32 n, s32 pk)
{
    for (u32 k = 0; k < n; k++) {
        const UvCmd *cm = &cmds[k];
        u32 a[20];
        memset(a, 0, sizeof a);
        const u32 xf = s_cmd_keep_col && cm->def->kind != UC_FLASH && cm->def->kind != UC_COL_NORMAL ? s_cmd_flags & ~(u32)UF_KEEP : s_cmd_flags;
        a[0] = cm->def->kind | (u32)((cm->def->flags & ~UF_WORK) | UF_SCRIPT | xf | (e->kind == SM_KIND_ARTICLE ? UF_ART : 0)) << 8;   // (a weapon's own effect script: derive_art_scripts)
        a[12] = (u32)pk;
        u32 ai = 1 + cm->k0;   // the first argument after self (and a raw effect!'s command constant)
        const u64 weff = cm->def->flags & UF_WORK ? work_effect(u, w, e, cm->wk) : 0;
        if ((cm->def->flags & UF_WORK) && !weff) continue;
        if (cm->def == &kKamuiTf[0] || cm->def == &kKamuiTf[1]) {   // (Corrin's transform flags: ult_vfx_kamui.inc)
            kamui_transform(u, w, emit, ectx, e, i, seq, tick, pk, cm->def == &kKamuiTf[1]);
            continue;
        }
        if (cm->def == &kPalSight) {   // (Palutena's sight cone, placed: kPalSight)
            const UltChar *pc = ult_char(w, e);
            if (e->kind != SM_KIND_FIGHTER || !pc || !pc->base.name || strcmp(pc->base.name, "palutena")) continue;
            const u64 h = ult_hash40("palutena_sight_range");
            const f32 lr = e->posture.facing < 0 ? -1.0F : 1.0F;
            a[1] = (u32)h, a[2] = (u32)(h >> 32);
            a[5] = bitsf(e->posture.pos.x - lr * 4.78F), a[6] = bitsf(e->posture.pos.y + 16.66F), a[7] = bitsf(0.31F);
            a[9] = bitsf(90.0F * lr), a[11] = bitsf(1.0F);
            SimEvent kv;
            memset(&kv, 0, sizeof kv);
            kv.tick = (u32)tick, kv.entity = i, kv.seq = UVFX_SEQ0 + seq[i]++, kv.game = SM_GAME_ULTIMATE, kv.kind = UVFX_EV_EFFECT, kv.nargs = 13;
            memcpy(kv.args, a, sizeof(u32) * kv.nargs);
            emit(ectx, &kv);
            continue;
        }
        if (cm->def == &kMasterAura[0] || cm->def == &kMasterAura[1]) {   // (Byleth's aura flags: kill any old aura, then for REQ the aura on sword1)
            const UltChar *mc = ult_char(w, e);
            if (e->kind != SM_KIND_FIGHTER || !mc || !mc->base.name || strcmp(mc->base.name, "master")) continue;
            const u64 aura = ult_hash40("master_swordaura"), sw = ult_hash40("sword1");
            u32 o[20];
            memcpy(o, a, sizeof o);
            o[0] = (a[0] & ~0xFFu) | UC_OFF_KIND;
            o[0] &= ~((u32)UF_FOLLOW << 8);
            o[1] = (u32)aura, o[2] = (u32)(aura >> 32);
            SimEvent kv;
            memset(&kv, 0, sizeof kv);
            kv.tick = (u32)tick, kv.entity = i, kv.seq = UVFX_SEQ0 + seq[i]++, kv.game = SM_GAME_ULTIMATE, kv.kind = UVFX_EV_EFFECT, kv.nargs = 13;
            memcpy(kv.args, o, sizeof(u32) * kv.nargs);
            emit(ectx, &kv);
            if (cm->def == &kMasterAura[1]) continue;
            a[1] = (u32)aura, a[2] = (u32)(aura >> 32), a[3] = (u32)sw, a[4] = (u32)(sw >> 32), a[11] = bitsf(1.0F);
        } else
        switch (cm->def->kind) {
        case UC_EFFECT: {
            bool flip = cm->def->flags & UF_FLIP, br = (cm->def->flags & UF_BRANCH) != 0;
            if ((cm->def->flags & UF_FOOT) && !strncmp(cm->def->name, "macros::LANDING_EFFECT", 22)) a[0] |= UF_LAND << 8;
            u64 eff = weff ? weff : a_hash(cm->args, cm->nargs, ai);
            if (flip && e->posture.facing < 0) eff = a_hash(cm->args, cm->nargs, ai + 1);
            // EFFECT_BRANCH_SITUATION(air effect, ground effect, ...): the first is the air one, the second the ground one (PB-E-SHZ: Zelda's grounded Phantom asks
            // (null, SYS_ATK_SMOKE) and the game logs SYS_ATK_SMOKE, sp_zelda_art 740 / 777; the calls' first is null / none where only the ground has dust;
            // claim ult.vfx.branch-situation-order)
            if (br && e->situation == SM_GROUND) eff = a_hash(cm->args, cm->nargs, ai + 1);
            if (strstr(cm->def->name, "_VARIATION")) eff = variation_effect(u, w, e, eff);
            const bool gbg = !strncmp(cm->def->name, "macros::EFFECT_GLOBAL_BACK_GROUND", 33);   // (no joint argument: the camera places it)
            u64 bone = gbg ? UB_GBG : a_hash(cm->args, cm->nargs, ai + (flip || br ? 2 : 1));
            u32 b = ai + (gbg ? 1 : flip || br ? 3 : 2);
            a[1] = (u32)eff, a[2] = (u32)(eff >> 32);
            a[3] = (u32)bone, a[4] = (u32)(bone >> 32);
            for (u32 q = 0; q < 6; q++) a[5 + q] = bitsf(a_num(cm->args, cm->nargs, b + q, 0.0F));
            a[11] = bitsf(a_num(cm->args, cm->nargs, b + 6, 1.0F) * ((cm->def->flags & UF_KEEP) ? s_keep_size : 1.0F));
            // claim ult.vfx.follow-rnd-range: EFFECT_FOLLOW_RND (_WORK) ends in six random ranges after the size (offset x y z, angle x y z) and the game's request carries the
            // drawn values (Bowser Jr.'s air down special's SYS_SPIN_WIND_S, ranges 3 2 2 / 10 360 10: x 4.5 +- 1.5, the angles 90 +- 5 ...); they ride with the placed
            // EFFECT's in 13 .. 18. SM_ULTFX_NORANGE=1: not read, as before.
            if ((!strncmp(cm->def->name, "macros::EFFECT_FOLLOW_RND", 25) || !strcmp(cm->def->name, "macros::EFFECT_FOLLOW_FLIP_RND")) && !SM_ENV_ONCE("SM_ULTFX_NORANGE"))
                for (u32 q = 0; q < 6; q++) a[13 + q] = bitsf(a_num(cm->args, cm->nargs, b + 7 + q, 0.0F));
            // PT1219 (claim ult.rockman.chargeshot-look): an effect following a scaled weapon's joint takes the weapon's model scale: the Charge Shot's ROCKMAN_CHARGESHOT_BULLET
            // (effect_regular's EFFECT_FOLLOW on top, size 0.52) on a shot of scale 1.0 .. 2.7 by the charge. At 0.52 alone the ball was a speck under the forward smash's rings.
            // (The breaths grow over their flight: art_model_scale.)
            if ((cm->def->flags & UF_FOLLOW) && e->kind == SM_KIND_ARTICLE && e->game == SM_GAME_ULTIMATE && e->art.kind == ULT_WK_ROCKMAN_CHARGESHOT && e->posture.scale > 0.0F)
                a[11] = bitsf(fbits(a[11]) * e->posture.scale);
            // PB-U-FXFIX (claim ult.vfx.effect-frame-flag): a placed-once EFFECT / EFFECT_FLIP ends in six random ranges (offset, rotation) and a flag: set, the offset is in the
            // joint's own frame; clear, it is (x along the facing, y, z toward the camera). Traced on the game's set matrices (research/ultimate/fighter_effects.md 6).
            if (!(cm->def->flags & (UF_FOLLOW | UF_FOOT | UF_WORLD | UF_BRANCH | UF_WORK)) && !weff && !SM_ENV_ONCE("SM_ULTFX_NOFRAMEFLAG")) {
                const f32 fl = a_tag(cm->args, cm->nargs, b + 13) == ULT_ARG_BOOL ? (f32)(a_hash(cm->args, cm->nargs, b + 13) & 1u) : -1.0F;
                if (fl >= 0.0F) {
                    a[0] |= (u32)(fl > 0.5F ? UF_JFR : UF_XFR) << 8;
                    for (u32 q = 0; q < 6; q++) a[13 + q] = bitsf(a_num(cm->args, cm->nargs, b + 7 + q, 0.0F));
                }
            }
            if (flip && e->posture.facing < 0) a[0] |= pbnd_flip_axis(cm->args, cm->nargs, b + 7) << 24;   // (PB-NOTES-D: the EF_FLIP_* mirror of a request made facing left)
            if (strstr(cm->def->name, "_NO_STOP")) a[19] |= 1u;   // (a request the status change spares: claim ult.vfx.status-stop-oneshot)
            break;
        }
        case UC_OFF_KIND:
        case UC_DETACH: {
            u64 eff = weff ? weff : a_hash(cm->args, cm->nargs, ai);
            a[1] = (u32)eff, a[2] = (u32)(eff >> 32);
            break;
        }
        case UC_SET_COLOR: {
            bool known = true;
            for (u32 q = 0; q < 3; q++) {
                f32 c = a_num(cm->args, cm->nargs, ai + q, 1.0F);
                if (cm->wf[q]) known &= work_colour(u, w, e, cm->wf[q] - 1u, &c);
                a[1 + q] = bitsf(c);
            }
            if (!known) continue;   // (a work this file does not read: the colour is not guessed)
            break;
        }
        case UC_SET_ALPHA: a[1] = bitsf(a_num(cm->args, cm->nargs, ai, 1.0F)); break;
        case UC_SET_RATE: a[1] = bitsf(a_num(cm->args, cm->nargs, ai, 1.0F)); break;
        case UC_TRAIL_ON: pbnd_trail_event(cm, a); break;
        case UC_TRAIL_OFF: a[1] = (u32)(s32)a_num(cm->args, cm->nargs, ai, 4.0F); break;
        case UC_FLASH: {   // a[1] the fade's frames (0 none), a[2..5] r, g, b, a
            const u32 fr = cm->def->flags & 1u;
            a[1] = fr ? (u32)(s32)a_num(cm->args, cm->nargs, ai, 0.0F) : 0u;
            for (u32 q = 0; q < 4; q++) a[2 + q] = bitsf(a_num(cm->args, cm->nargs, ai + fr + q, 0.0F));
            a[6] = (u32)s_cmd_com, a[7] = (u32)(s_cmd_com >> 32);
            break;
        }
        case UC_COL_NORMAL: break;
        case UC_COLDEPTH: a[1] = a_tag(cm->args, cm->nargs, ai) == ULT_ARG_BOOL ? (u32)(a_hash(cm->args, cm->nargs, ai) & 1u) : 0u; break;
        case UC_QUAKE:
        case UC_QUAKE_STOP: a[1] = a_tag(cm->args, cm->nargs, ai) == ULT_ARG_CONST ? cm->args[3 + 2 * ai + 1] : 0; break;   // (the kind)
        case UC_MCAM: {   // (a[1] a[2] the camera file's name hash)
            const u64 h = a_hash(cm->args, cm->nargs, ai);
            a[1] = (u32)h, a[2] = (u32)(h >> 32);
            break;
        }
        case UC_FILL:   // a[1] the slot, a[2] the fade's frames, a[3..5] the colour, a[6..8] the second colour, a[9] [10] the two numbers after them, a[11] the layer
            a[1] = (u32)(s32)a_num(cm->args, cm->nargs, ai, 0.0F), a[2] = (u32)(s32)a_num(cm->args, cm->nargs, ai + 1, 0.0F);
            for (u32 q = 0; q < 8; q++) a[3 + q] = bitsf(a_num(cm->args, cm->nargs, ai + 2 + q, 0.0F));
            {   // (the layer: EffectScreenLayer::CHAR 1, else GROUND; the constant by value, or by name where the table lacks it)
                static u32 kChar;
                if (!kChar) kChar = ult_crc32("EffectScreenLayer::CHAR", 23);
                const u32 lt = a_tag(cm->args, cm->nargs, ai + 10), lv = 3 + 2 * (ai + 10) + 1 < cm->nargs ? cm->args[3 + 2 * (ai + 10) + 1] : 0u;
                a[11] = (lt == ULT_ARG_CONST && lv == 1u) || (lt == ULT_ARG_CONSTNAME && lv == kChar) ? 1u : 0u;
            }
            a[13] = (u32)s_cmd_com, a[14] = (u32)(s_cmd_com >> 32);
            break;
        case UC_FILL_OFF:
            a[1] = (u32)(s32)a_num(cm->args, cm->nargs, ai, 0.0F), a[2] = (u32)(s32)a_num(cm->args, cm->nargs, ai + 1, 0.0F);
            a[13] = (u32)s_cmd_com, a[14] = (u32)(s_cmd_com >> 32);
            break;
        case UC_SCREEN: {   // a[1] [2] the kind, a[3] 1 a remove, a[4] its frames
            const u64 kd = a_hash(cm->args, cm->nargs, ai);
            a[1] = (u32)kd, a[2] = (u32)(kd >> 32) & 0xFF, a[3] = cm->def->flags & 1u;
            a[4] = a[3] ? (u32)(s32)a_num(cm->args, cm->nargs, ai + 1, 0.0F) : 0u;
            break;
        }
        case UC_BG_HIDE: a[1] = a_tag(cm->args, cm->nargs, ai) == ULT_ARG_BOOL ? (u32)(a_hash(cm->args, cm->nargs, ai) & 1u) : 0u; break;
        case UC_LASTOP:   // a[4] the sub-operation; a[5] the offset toward the camera / the fade's frames; a[1] [2] the post line's name
            a[4] = cm->def->flags;
            if (cm->def->flags == LO_ZOFF || cm->def->flags == LO_POSTLINE_OFF) a[5] = bitsf(a_num(cm->args, cm->nargs, ai, 0.0F));
            else if (cm->def->flags == LO_POSTLINE) {
                const u64 nm = a_hash(cm->args, cm->nargs, ai);   // (the size and the vector are (vec ...) literals the script reader keeps as a hash only)
                a[1] = (u32)nm, a[2] = (u32)(nm >> 32) & 0xFF;
            }
            break;
        }
        SimEvent ev;
        memset(&ev, 0, sizeof ev);
        ev.tick = (u32)tick;
        ev.entity = i;
        ev.seq = UVFX_SEQ0 + seq[i]++;
        ev.game = SM_GAME_ULTIMATE;
        ev.kind = UVFX_EV_EFFECT;
        // (a placed-once EFFECT's six random ranges ride in 13 .. 18 (claim ult.vfx.effect-frame-flag): the event carried 13 words, so inst_place never saw them and every
        // such request stood at its base offset and angle. SM_ULTFX_NORANGE=1: 13, as before)
        ev.nargs = cm->def->kind == UC_FILL || cm->def->kind == UC_FILL_OFF ? 15 : cm->def->kind == UC_TRAIL_ON ? 18 : cm->def->kind == UC_EFFECT && (a[13] | a[14] | a[15] | a[16] | a[17] | a[18]) && !SM_ENV_ONCE("SM_ULTFX_NORANGE") ? 19 : 13;   // (a trail: pbnd_trail_event's 18 words)
        memcpy(ev.args, a, sizeof(u32) * ev.nargs);
        emit(ectx, &ev);
    }
}

// Motion-follow articles' effect scripts (claim ult.vfx.follow-article-scripts; PB-E3-SI). Simon's and Richter's whip is an article the sim does not make
// (ult_vfx_models.h ult_wmodel_follow); its agent (simon_whip) has an effect script per motion of its list, and its motion is the owner's motion kind. The game
// logs those scripts' requests (SIMON_WHIP_LIGHT / _LIGHT_S / _FLASH_TOP / _STRAIGHT / _TOP_TRACE / _ROLLING on the whip's Hookshot joints) at the owner's
// motion frames. Here the script the article's list names for the owner's motion kind is walked over the owner's frames, as the owner's own; its joints are
// the article's (UF_ARTJ, placed by inst_bone). Only a kind the list names counts (a hidden whip runs no script). The trails it asks (AFTER_IMAGE4_ON on the
// whip, two scripts) are dropped: the trail code takes the owner's bones. SM_ULTFX_NOFOLLOWART=1 turns it off.
static u64 follow_art_agent(const UltChar *c, u32 k)
{
    const char *arts[2];
    if (!c || !c->base.name || SM_ENV_ONCE("SM_ULTFX_NOFOLLOWART")) return 0;
    const u32 n = ult_wmodel_follow(c->base.name, arts);
    if (k >= n) return 0;
    char ag[96];
    snprintf(ag, sizeof ag, "%s_%s", c->base.name, arts[k]);
    return ult_hash40(ag);
}

static ScriptId follow_art_script(const UltChar *c, u64 kind)
{
    for (u32 k = 0; k < 2; k++) {
        const u64 ag = follow_art_agent(c, k);
        if (!ag) break;
        for (u32 i = 0; i < c->nafx; i++)
            if (c->afx[i].agent == ag && c->afx[i].kind == kind) return c->afx[i].script;
    }
    return 0;
}

static bool follow_art_listed(const UltChar *c, u64 kind) { return follow_art_script(c, kind) != 0; }

// PT1230b (claim ult.samus.gbeam-lasso-fx): in the air tether (AIR_LASSO and what follows) the grapple beam's effects are its own weapon's: the game's fx log of
// sp_samus_tether asks SAMUS_GBEAM on the beam's tip and SAMUS_GBEAM_LIGHTNING x2 on its rope from the weapon (port -1) at 452 / 453, a tick into the lasso, while
// her motion has already gone on to air_catch_pose; walked by her motion (air_catch, one record) they were never asked. SM_ULTFX_LASSO_OWNERFX=1: as before.
static bool gbeam_lasso(const World *w, const Entity *owner)
{
    if (!owner || owner->kind != SM_KIND_FIGHTER || owner->game != SM_GAME_ULTIMATE || SM_ENV_ONCE("SM_ULTFX_LASSO_OWNERFX")) return false;
    const s32 st = ult_cext(owner)->status;
    (void)w;
    return st >= UST_AIR_LASSO && st <= UST_AIR_LASSO_LANDING;
}

// ULT-SAMUS2 (claim ult.samus.gbeam-reach-clock; fitted): the frame the grapple beam's effect_wait is walked at while it reaches out in the air lasso. The beam
// sits in its wait motion (the weapon's REACH / WAIT mains: Motion.change("wait")), whose script asks SAMUS_GBEAM on the tip at frame 0 and SAMUS_GBEAM_LIGHTNING
// on gbeam25, 23, .. 1 at frames 2, 4, .. 26 (the scripts' frame(3), frame(5) ..); the motion's frame is driven by the beam's native code (its MOTION_WHOLE_RATE
// work), which is not read. The game's fx log of sp_samus_zair_apex holds it at 0 from the tip's request (425) to the shot, then three frames a tick to frame
// 17: gbeam25 at the shot (433), 23 434, 21 / 19 435, 17 436, 15 / 13 437, 11 438, nothing after. Here 0 in the weapon's first status, 3 x its status frame - 1
// in its second (its first record has status frame 1), at most 17. False outside those two statuses (the walk is the weapon's frame then). SM_ULTFX_GBEAMCLOCK0=1: off.
static bool gbeam_reach_clock(const UvHist *r, s32 i, f32 *clock)
{
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_ULTFX_GBEAMCLOCK0") != NULL;
    if (off || (r->astatus[i] != 0 && r->astatus[i] != 1)) return false;
    const f32 c = r->astatus[i] == 0 ? 0.0F : 3.0F * (f32)r->astf[i] - 1.0F;
    *clock = c > 17.0F ? 17.0F : c < 0.0F ? 0.0F : c;
    return true;
}

static void derive_follow_art(UltVfx *u, UvEmit emit, void *ectx, const World *w, const Entity *e, s32 i, u32 *seq, u64 tick, u64 kind, f32 pf, f32 cf)
{
    const UltChar *c = ult_char(w, e);
    const ScriptId sid = follow_art_script(c, kind);
    const Script *sc = sid ? world_script(w, sid) : NULL;
    if (!sc) return;
    {   // (an effect-only article that exists in windows of the owner's motion: the grapple beam, ult_wmodel_gbeam_window; its scripts run over the part of the frames inside)
        const char *arts[2];
        if (c && c->base.name && ult_wmodel_follow(c->base.name, arts) && ult_wmodel_follow_fx_only(c->base.name, arts[0]) && !strcmp(arts[0], "gbeam") && (!ult_wmodel_gbeam_window_span(kind, pf, cf) || gbeam_lasso(w, e))) return;
    }
    UvCmd cmds[24], keep[24];
    const u32 n = scan_script(sc, pf + 0.0001F, cf + 0.0001F, cmds, 24);
    u32 nk = 0;
    for (u32 k = 0; k < n; k++)
        if (cmds[k].def->kind != UC_TRAIL_ON && cmds[k].def->kind != UC_TRAIL_OFF) keep[nk++] = cmds[k];
    if (!nk) return;
    s_cmd_flags = UF_ARTJ;
    emit_script_cmds(u, w, emit, ectx, e, i, seq, tick, keep, nk, c->base.kind >= 0 && c->base.kind < ULT_NKINDS ? pkg_find(u, kUltKindNames[c->base.kind]) : -1);
    s_cmd_flags = 0;
}

// Held articles' effect scripts (claim ult.vfx.held-article-scripts; PB-E6-INK). A script article the sim does not make and the frontend draws in the owner's
// hand (ult_vfx_models.h ult_wmodel_held: Inkling's brush, blaster and slosher; the bows, blasters, Mario's cape, Kirby's blade and hammer ...) runs the effect script
// its motion list names for its motion, which is the owner's motion kind (else the ground one: Kirby's air specials); the game logs those requests at the owner's
// frames (INKLING_PABLO_SPLASH2 / _SPLASH_S on the brush's joints in the forward smash, INKLING_BLASTER_MUZZLE in the up smash, sp_inkling_moves_fx). Walked like
// the follow articles' (UF_ARTJ: the joints are the article's, through the frontend's hook; its trails dropped).
static void derive_held_art(UltVfx *u, UvEmit emit, void *ectx, const World *w, const Entity *e, s32 i, u32 *seq, u64 tick, u64 kind, f32 pf, f32 cf)
{
    const UltChar *c = ult_char(w, e);
    if (!c || !c->base.name) return;
    UltWmodelHeld h[2];
    const u32 nh = ult_wmodel_held(c->base.name, ult_cext(e)->status, h);
    for (u32 q = 0; q < nh; q++) {
        char ag[96];
        snprintf(ag, sizeof ag, "%s_%s", c->base.name, h[q].article);
        const u64 agh = ult_hash40(ag), gk = ult_wmodel_ground_kind(kind);
        ScriptId sid = 0;
        for (u32 k = 0; k < c->nafx && !sid; k++)
            if (c->afx[k].agent == agh && c->afx[k].kind == kind) sid = c->afx[k].script;
        for (u32 k = 0; k < c->nafx && !sid && gk != kind; k++)
            if (c->afx[k].agent == agh && c->afx[k].kind == gk) sid = c->afx[k].script;
        const Script *sc = sid ? world_script(w, sid) : NULL;
        if (!sc) continue;
        UvCmd cmds[24], keep[24];
        const u32 n = scan_script(sc, pf + 0.0001F, cf + 0.0001F, cmds, 24);
        u32 nk = 0;
        for (u32 k = 0; k < n; k++)
            if (cmds[k].def->kind != UC_TRAIL_ON && cmds[k].def->kind != UC_TRAIL_OFF) keep[nk++] = cmds[k];
        if (!nk) continue;
        s_cmd_flags = UF_ARTJ;
        s_held_agent = ag;   // (work_colour: the article's own works, WEAPON_<OWNER>_<ARTICLE>_INSTANCE_WORK_ID_FLOAT_R ..)
        emit_script_cmds(u, w, emit, ectx, e, i, seq, tick, keep, nk, c->base.kind >= 0 && c->base.kind < ULT_NKINDS ? pkg_find(u, kUltKindNames[c->base.kind]) : -1);
        s_held_agent = NULL;
        s_cmd_flags = 0;
    }
    // PT1231b (claim ult.shizue.script-article-effects): Isabelle's script articles with their own placement (ult_wmodel_script_place: the side smash's party popper, the down
    // smash's bucket) are given a motion by the owner's script (ArticleModule::change_motion "fire" / "attack") and run that motion's effect script on their own joints: the
    // popper's effect_fire puts SHIZUE_CRACKER on its Have at its frame 13, the bucket's effect_attack the water on its Bucket joint. Not run, the side smash had no streamers
    // and the down smash no water (the playtest of 2026-12-31, isabelle-fox 2 and 6). The article's frame is the owner's less the change_motion's frame (the draw's).
    // SM_ULTFX_NOSCRIPTARTFX=1: none.
    static int nosa = -1;
    if (nosa < 0) nosa = SM_ENV_ONCE("SM_ULTFX_NOSCRIPTARTFX") != NULL;
    if (nosa) return;
    UltWmodelScript sa[4];
    const u32 ns = ult_wmodel_script_articles(w, e, c->base.name, sa);
    for (u32 q = 0; q < ns; q++) {
        UltWmodelScriptPlace sp;
        if (!sa[q].motion || !ult_wmodel_script_place(c->base.name, sa[q].article, &sp)) continue;
        char ag[96];
        snprintf(ag, sizeof ag, "%s_%s", c->base.name, sa[q].article);
        const ScriptId sid = ult_article_effect_script(c, ult_hash40(ag), sa[q].motion);
        const Script *sc = sid ? world_script(w, sid) : NULL;
        if (!sc) continue;
        const f32 acf = cf - sa[q].motion_at, apf = pf < sa[q].motion_at ? -1.0F : pf - sa[q].motion_at;
        if (acf < 0.0F) continue;
        UvCmd cmds[24], keep[24];
        const u32 n = scan_script(sc, apf + 0.0001F, acf + 0.0001F, cmds, 24);
        u32 nk = 0;
        for (u32 k = 0; k < n; k++)
            if (cmds[k].def->kind != UC_TRAIL_ON && cmds[k].def->kind != UC_TRAIL_OFF) keep[nk++] = cmds[k];
        if (!nk) continue;
        s_cmd_flags = UF_ARTJ;
        s_held_agent = ag;
        emit_script_cmds(u, w, emit, ectx, e, i, seq, tick, keep, nk, c->base.kind >= 0 && c->base.kind < ULT_NKINDS ? pkg_find(u, kUltKindNames[c->base.kind]) : -1);
        s_held_agent = NULL;
        s_cmd_flags = 0;
    }
}

// A weapon's own effect script (claim ult.vfx.weapon-scripts): the effect_* script its motion list names for its motion (ult_match.c load_art_effects), walked over the
// frames its motion advanced this tick as a fighter's is (Zelda's Din's Fire: effect_move puts ZELDA_DIN_BULLET on the fire as it is made). The weapons with a
// hand-made row in kWeapons keep it (the rows were fitted to the game's log and stand in for these scripts). SM_ULTFX_NOARTSCRIPT=1 turns it off.
static u32 wp_end_work(s32 kind)
{
    for (u32 k = 0; k < sizeof kWeapons / sizeof *kWeapons; k++)
        if (kWeapons[k].kind == kind) return kWeapons[k].end_work;
    return 0;
}

// A weapon's lua agent for its effect scripts: the sim's (ult_article_agent), else Steve's down tilt flame and down smash lava, which ult_pickel_obj.c makes as plain
// weapons with no row in the weapon tables (their game scripts by hash). Their effect scripts (pickel_fire effect_attacklw3: PICKEL_FIRE / _FIRE_SOOT on the flame's top;
// pickel_melt effect_attacklw4) never ran: the down tilt drew nothing where the game's frames show a burning fire block (sp_pickel_steve_moves_fx 592 .. 612; the
// playtest of 2026-12-08, steve-fox 5: the lava stand-in was removed then, the effect never came). Presentation only, the sim's agent lookup unchanged.
// Claim ult.pickel.fire-effect-script; SM_ULTFX_PKFIRE_OLD=1: as before.
static bool art_agent_fx(const World *w, const Entity *e, const char **module, const char **agent)
{
    if (ult_article_agent((World *)w, e, module, agent)) return true;
    static int old = -1;
    if (old < 0) old = SM_ENV_ONCE("SM_ULTFX_PKFIRE_OLD") != NULL;
    if (old || e->kind != SM_KIND_ARTICLE) return false;
    if (e->art.kind == ULT_WK_PICKEL_FIRE) { *module = "pickel", *agent = "pickel_fire"; return true; }
    if (e->art.kind == ULT_WK_PICKEL_MELT) { *module = "pickel", *agent = "pickel_melt"; return true; }
    return false;
}

static void derive_art_scripts(UltVfx *u, UvEmit emit, void *ectx, const World *w, u64 tick, u32 *seq, UvHist *r, const UvHist *pv)
{
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_ULTFX_NOARTSCRIPT") != NULL;
    if (off) return;
    for (s32 i = 0; i < w->nentities && i < SM_MAX_ENTITIES; i++) {
        const Entity *e = &w->entities[i];
        r->ascan[i] = 0;
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || r->akind[i] < 0 || ult_cart(e)->pending) continue;
        // (PB-W-UFX-SPARK: the grapple beam's scripts are walked by its owner's motion window, derive_follow_art (claim ult.vfx.follow-fx-only); since the sim makes
        // the beam (claim ult.props.grab-articles) its own walk asked every throw's GBEAM / _FLASH / _LIGHTNING a second time on the same tick. SM_ULTFX_GBEAMART=1: both.)
        if ((e->art.kind == ULT_WK_SAMUS_GBEAM || e->art.kind == ULT_WK_SAMUSD_GBEAM) && !SM_ENV_ONCE("SM_ULTFX_GBEAMART") && !gbeam_lasso(w, world_entity((World *)w, e->art.spawner))) continue;
        bool row = false;
        for (u32 k = 0; k < sizeof kWeapons / sizeof *kWeapons && !row; k++) row = kWeapons[k].kind == r->akind[i] && !kWeapons[k].keep_scripts;
        if (row) continue;
        const char *module, *agent;
        if (!art_agent_fx(w, e, &module, &agent)) continue;
        const UltChar *c = ult_char(w, e);
        ScriptId sid = c ? ult_article_effect_script(c, ult_hash40(agent), r->amotion[i]) : 0;
        // claim ult.vfx.weapon-regular-fallback: a hand-ported weapon that never changes motion (Thunder's cloud: the sim has no motion for it) is in the game's REGULAR status, whose
        // main changes to the motion "regular": its effect_regular is the one to run (the cloud's PIKACHU_KAMINARI_CLOUD puff). SM_ULTFX_NOREGFALL=1: off.
        static int noreg = -1;
        if (noreg < 0) noreg = SM_ENV_ONCE("SM_ULTFX_NOREGFALL") != NULL;
        if (!sid && c && !r->amotion[i] && !noreg) sid = ult_article_effect_script(c, ult_hash40(agent), ult_hash40("regular"));
        // PT1221 (claim ult.tantan.punch-effect-scripts): Min Min's fists play motions their list does not name (ult_ft_tantan_art.inc tm_play: the shoot, short and long, and the
        // way back) and whose names are not known, so no script was found and her ARMS ran none of their trails (TANTAN_WEPON2_WIND_S and _RINGWIND at sp_tantan_w48c_charge1 553,
        // the 2026-12-21 playtest's minmin-fox 5). Each motion's effect script is the one of its game script's name (game_X -> effect_X: the hash lengths pair 16 / 18, 15 / 17,
        // 14 / 16, and each of the three exists in every fist's agent). SM_ULTFX_NOTANTANPUNCH=1: off.
        static int notp = -1;
        if (notp < 0) notp = SM_ENV_ONCE("SM_ULTFX_NOTANTANPUNCH") != NULL;
        if (!sid && c && !notp && (e->art.kind == ULT_WK_TANTAN_PUNCH1 || e->art.kind == ULT_WK_TANTAN_PUNCH2 || e->art.kind == ULT_WK_TANTAN_PUNCH3)) {
            static const u64 kTp[3][2] = { { 0xc516415a6ULL, 0x12211d70d2ULL }, { 0xbcc8c6885ULL, 0x11df1d9380ULL }, { 0xa2a1c3327ULL, 0x10de27c5cdULL } };
            const u64 ag = ult_hash40(agent);
            for (u32 k = 0; k < 3 && !sid; k++)
                if (kTp[k][0] == r->amotion[i])
                    for (u32 q = 0; q < c->nascripts && !sid; q++)
                        if (c->ascripts[q].agent == ag && c->ascripts[q].category == ULT_CAT_EFFECT && c->ascripts[q].name == kTp[k][1]) sid = c->ascripts[q].script;
        }
        if (SM_ENV_ONCE("SM_ULTFX_ARTDBG")) fprintf(stderr, "artscript tick %llu ent %d agent %s motion 0x%llx script %u\n", (unsigned long long)tick, i, agent, (unsigned long long)r->amotion[i], (unsigned)sid);
        const Script *sc = sid ? world_script(w, sid) : NULL;
        if (!sc) continue;
        // PB-W-UFX-WEAPONS (claim ult.pikmin.colour-effect-scripts): a Pikmin's effect scripts exist per colour as its game scripts do (ult_ft_pikmin_art.inc olm_csc): the motion
        // list names the red one's (effect_spsgrabattack, PIKMIN_HIT_RED), the yellow, blue, white and purple ones are the name + _y, _b, _w, _v (PIKMIN_HIT_BLUE); a colour
        // without its own plays the base one. SM_ULTFX_NOPIKMINCOLOUR=1: the base one always.
        if (e->art.kind == ULT_WK_PIKMIN && ult_cart(e)->pkw[0] % 5 != 0 && sc->name && !SM_ENV_ONCE("SM_ULTFX_NOPIKMINCOLOUR")) {
            static const char *const kSfx[5] = { "", "_y", "_b", "_w", "_v" };
            const u64 base = !strncmp(sc->name, "0x", 2) ? strtoull(sc->name, NULL, 16) : ult_hash40(sc->name);
            const ScriptId cs = ult_article_script_h(c, agent, ult_hash40_append(base, kSfx[ult_cart(e)->pkw[0] % 5]));
            const Script *csc = cs ? world_script(w, cs) : NULL;
            if (csc) sc = csc;
        }
        // PT1219 (claim ult.vfx.weapon-first-record): the record before counts only if the script was walked on it. A weapon is made pending (its first record not walked) and
        // its second shows the same frame 0, which the hit stop rule below took for no time passed: a frame-0 request (Bullet Seed's `frame(1)` = wait to 0, then
        // PFUSHIGISOU_TANEMG_TAMA on each seed, sp_pfushigisou_seed) never ran. SM_ULTFX_ARTFIRSTSKIP=1: the old way.
        static int firstskip = -1;
        if (firstskip < 0) firstskip = SM_ENV_ONCE("SM_ULTFX_ARTFIRSTSKIP") != NULL;
        bool same = pv && (pv->ascan[i] || firstskip) && pv->akind[i] == r->akind[i] && pv->aborn[i] == r->aborn[i] && pv->amotion[i] == r->amotion[i];
        r->ascan[i] = 1;
        f32 cf = r->afr[i], pf = same ? pv->afr[i] : -1.0F;
        // PB-W-UFX-WEAPONS (claim ult.vfx.wrap-no-restart, now for the weapons): a script that loops for ever on its own (a Pikmin's cling: PIKMIN_ATTACH once, then
        // PIKMIN_HIT_* every 30 frames) is one thread the motion's wraps do not restart: its clock (sclk) runs on through them, a wrap counting one frame.
        // SM_ULTFX_ARTWRAPRESTART=1: restarted at every wrap, as before.
        static int wrap_old = -1;
        if (wrap_old < 0) wrap_old = SM_ENV_ONCE("SM_ULTFX_ARTWRAPRESTART") != NULL;
        // MU-FXB (claim ult.vfx.missile-no-wrap-restart): the missiles' flight effect is asked once for the flight: the game's log of sp_samus_missile has
        // SAMUS_MISSILE_STRAIGHT at 366 and 466 and nothing more before the hits at 392 / 495, where ours asked it again when the flight's motion wrapped (495,
        // 28 frames on), and the Mii Gunner's MIIGUNNER_MISSILE_HOMING likewise. Samus's, Dark Samus's and the Gunner's missiles (WEAPON_KIND 0x27, 0x2B, 0x30,
        // 0x34, 0xA, 0xB) run their script's clock on through the wraps, as a script that loops for ever does. SM_ULTFX_MISSILEWRAP=1: restarted as before.
        static int mwrap = -1;
        if (mwrap < 0) mwrap = SM_ENV_ONCE("SM_ULTFX_MISSILEWRAP") != NULL;
        const s32 ak = e->art.kind;
        const bool missile = !mwrap && (ak == 0x27 || ak == 0x2B || ak == 0x30 || ak == 0x34 || ak == 0xA || ak == 0xB);
        const bool forever = !wrap_old && (missile || script_loops_forever(sc));
        r->sclk[i] = forever && same ? pv->sclk[i] + (pf > cf ? 1.0F : cf - pf) : cf;
        if (forever && same) pf = pv->sclk[i], cf = r->sclk[i];
        const Entity *lo = (e->art.kind == ULT_WK_SAMUS_GBEAM || e->art.kind == ULT_WK_SAMUSD_GBEAM) ? world_entity((World *)w, e->art.spawner) : NULL;
        // (ULT-SAMUS2, claim ult.samus.gbeam-reach-clock: the air lasso's rewind (the weapon's third status) ends the reach's lightning and the tip's glow. The game's
        //  effect_rewind kills them joint by joint as the rope reels in (sp_samus_zair_apex 450 .. 453); our rope is not drawn once she lands from the lasso, and its
        //  effects, left on joints folded back into the gun, stood there as a blue knot (448). SM_ULTFX_GBEAMCLOCK0=1: off)
        if (lo && gbeam_lasso(w, lo) && r->astatus[i] == 2 && pv && pv->aborn[i] == r->aborn[i] && pv->astatus[i] != 2 && !SM_ENV_ONCE("SM_ULTFX_GBEAMCLOCK0")) {
            const bool dark = e->art.kind == ULT_WK_SAMUSD_GBEAM;
            const UvEmitter em = { emit, ectx, tick, (s32)(lo - w->entities), seq, pkg_find(u, module) };
            emit_fx(&em, UC_OFF_KIND, 0, ult_hash40(dark ? "samusd_gbeam_lightning" : "samus_gbeam_lightning"), 0, 0, 0, 0, 0);
            emit_fx(&em, UC_OFF_KIND, 0, ult_hash40(dark ? "samusd_gbeam" : "samus_gbeam"), 0, 0, 0, 0, 0);
        }
        if (lo && gbeam_lasso(w, lo) && gbeam_reach_clock(r, i, &cf)) {   // (the air lasso's reach: the per-joint lightning, gbeam_reach_clock)
            if (!pv || !pv->ascan[i] || pv->aborn[i] != r->aborn[i] || !gbeam_reach_clock(pv, i, &pf)) pf = -1.0F;
            if (pf >= cf) continue;
        }
        if (pf > cf) pf = -1.0F;   // (a loop wrapped)
        if (same && pf == cf) continue;   // (its hit stop: no time passed)
        UvCmd cmds[24];
        ult_vcond_begin(w, e);   // (the script's conditions read the weapon's work: claim ult.vfx.weapon-hand-work)
        u32 n = scan_script(sc, pf + 0.0001F, cf + 0.0001F, cmds, 24);
        if (lo && gbeam_lasso(w, lo)) {   // (the lasso's: on the beam's joints as drawn, through its owner's follow-article hook: inst_bone UV_BONE_ARTJ)
            s_cmd_flags = UF_ARTJ;
            emit_script_cmds(u, w, emit, ectx, lo, (s32)(lo - w->entities), seq, tick, cmds, n, pkg_find(u, module));
            s_cmd_flags = 0;
            continue;
        }
        emit_script_cmds(u, w, emit, ectx, e, i, seq, tick, cmds, n, pkg_find(u, module));
    }
}

// Lucario's hand aura (claim ult.lucario.aura-effect). FighterSpecializer_Lucario keeps an aura effect on each hand from his entrance on (the game's log: req_follow
// LUCARIO_HADOU on HaveL and HaveR at the first record of every match) and swaps it when the aura's kind changes (at 40 % HADOU_M on HandL / HandR, at 100 % the
// LUCARIO_HADOU_L_L / _L_R pair, the old two removed by handle on the same record). Its requests are six effect scripts of his own agent, two per kind, each one
// FighterSpecializer_Lucario::req_aura_effect (EFFECT_FOLLOW's arguments); their names are not labelled, the kind and hand are read off their arguments. The
// effects loop (handle flag 0x100) and stand until the kind changes (UF_KEEP). The size is ult_vfx_aura_kind's lerp (FIGHTER_LUCARIO_INSTANCE_WORK_ID_FLOAT_AURA_EFFECT_SCALE
// is the game's; not logged: the requests say 1.0). Presentation only; SM_ULTFX_NOAURA=1 turns it off.
static const u64 kAuraScript[3][2] = { { 0x0ed5bd8ca4ull, 0x0e2fb2b1c7ull }, { 0x0f94ec4c4dull, 0x0f6ee3712eull }, { 0x0f952e267aull, 0x0f6f211b19ull } };
static const u64 kAuraEffect[3][2] = { { 0x0de61ca794ull, 0x0de61ca794ull }, { 0x0f1266d1c8ull, 0x0f1266d1c8ull }, { 0x11cbcbb942ull, 0x1131c48421ull } };   // (HADOU, HADOU_M, HADOU_L_L / _L_R)
static void derive_aura(UltVfx *u, UvEmit emit, void *ectx, const World *w, const Entity *e, s32 i, u32 *seq, u64 tick, s32 pk, const UvHist *r, const UvHist *pv)
{
    const s32 now = r->aura[i], was = pv ? pv->aura[i] : -1;
    if (now < 0 && was < 0) return;
    const UltChar *c = ult_char(w, e);
    f32 size = 1.0F;
    if (now >= 0) (void)aura_state(w, e, &size);
    for (u32 k = 0; k < UV_INST && now >= 0; k++)   // (the size follows the aura from tick to tick)
        if (u->inst[k].used && u->inst[k].keep && u->inst[k].ent == i) u->inst[k].scale = u->unit * size;
    if (now == was) return;
    if (was >= 0)   // the old kind's two effects off (the game removes their handles on the record of the change)
        for (int h = 0; h < 2; h++) {
            UvEmitter em = { emit, ectx, tick, i, seq, pk };
            emit_fx(&em, UC_OFF_KIND, 0, kAuraEffect[was][h], 0, 0, 0, 0, 0);
        }
    for (int h = 0; h < 2 && now >= 0; h++) {
        const Script *sc = NULL;
        for (u32 k = 0; k < c->nascripts && !sc; k++)
            if (c->ascripts[k].agent == c->own_agent && c->ascripts[k].name == kAuraScript[now][h]) sc = world_script(w, c->ascripts[k].script);
        if (!sc) continue;
        UvCmd cmds[8];
        ult_vcond_begin(w, e);
        const u32 n = scan_script(sc, -1.0F, 1.0F, cmds, 8);
        s_keep_size = size;
        emit_script_cmds(u, w, emit, ectx, e, i, seq, tick, cmds, n, pk);
        s_keep_size = 1.0F;
    }
}

// The common effect kinds (claim ult.vfx.req-common): each running kind's script walked over the frames since the last tick (a script that loops for ever is walked
// within one turn of its loop: the clock drops a whole turn once past it). Its colour (FLASH) stands across statuses, as the kind does (UF_KEEP).
static f32 loop_turn(const Script *sc)
{
    f32 t = 0.0F;
    bool in = false;
    for (u32 pc = 0; pc < sc->nwords;) {
        const u32 w0 = sc->words[pc], op = SM_SCRIPT_OP(w0), na = SM_SCRIPT_NARGS(w0);
        if (op == SOP_LOOP_BEGIN && na && sc->words[pc + 1] == 0) in = true;
        else if (op == SOP_WAIT_ABS) return 0.0F;   // (absolute waits: no fixed turn)
        else if (op == SOP_WAIT_REL && in && na) t += fbits(sc->words[pc + 1]);
        else if (op == SOP_LOOP_END && in) return t;
        pc += 1 + na;
    }
    return 0.0F;
}

// Starts the common effect kind `id` (EffectModule::req_common) on fighter `e` (entity `ent`), its script walked from tick t0 on: the fighter's script of the
// kind's name (UltChar.cfx). False when the fighter has no script for it or every slot runs.
static bool com_start(UltVfx *u, const World *w, const Entity *e, s32 ent, u64 id, u64 t0, u8 prio)
{
    const UltChar *c = ult_char(w, e);
    for (u32 i = 0; c && i < c->ncfx; i++) {
        if (c->cfx[i].id != id) continue;
        for (u32 k = 0; k < sizeof u->com / sizeof u->com[0]; k++) {
            if (u->com[k].on) continue;
            u->com[k] = (struct UvCom){ 1, c->cfx[i].status == 1, prio, ent, ult_cext(e)->status, id, t0, c->cfx[i].script, -1.0F, -1.0F, 0, 0, t0 };
            const Script *sc = prio ? world_script(w, c->cfx[i].script) : NULL;
            if (sc) {   // (a run of one-shots: it ends with its last command, so a later hit's lower kind is not refused for ever)
                UvCmd *all = malloc(sizeof *all * 512);
                const u32 n = all ? scan_script(sc, -1.0F, 1.0e6F, all, 512) : 0;
                for (u32 q = 0; q < n; q++) u->com[k].end = all[q].time > u->com[k].end ? all[q].time : u->com[k].end;
                free(all);
                if (u->com[k].end < 0.0F) u->com[k].end = 0.0F;
            }
            return true;
        }
        return false;
    }
    return false;
}

// PT1230b ULT-SEPH (claim ult.vfx.screen-fill): starts the screen kind `id` (EffectModule::req_screen; effect.prc common_effect_screen_data) on entity `ent`, its
// script walked from tick t0 by derive_common until its last command. A kind asked again while it runs starts over. False when no script has the kind's name.
static bool scr_start(UltVfx *u, const World *w, const Entity *e, s32 ent, u64 id, u64 t0)
{
    const UltChar *c = ult_char(w, e);
    if (SM_ENV_ONCE("SM_ULTFX_SCRDBG")) fprintf(stderr, "scr_start %010llx ent %d tick %llu (%u kinds)\n", (unsigned long long)id, (int)ent, (unsigned long long)t0, c ? c->nsfx : 0u);
    for (u32 i = 0; c && i < c->nsfx; i++) {
        if (c->sfx[i].id != id) continue;
        const Script *sc = world_script(w, c->sfx[i].script);
        if (!sc) return false;
        for (u32 k = 0; k < sizeof u->com / sizeof u->com[0]; k++)
            if (u->com[k].on && u->com[k].scr && u->com[k].id == id) u->com[k].on = 0;
        for (u32 k = 0; k < sizeof u->com / sizeof u->com[0]; k++) {
            if (u->com[k].on) continue;
            u->com[k] = (struct UvCom){ 1, 0, 0, ent, ult_cext(e)->status, id, t0, c->sfx[i].script, -1.0F, 0.0F, 1, 0, t0 };
            UvCmd *all = malloc(sizeof *all * 128);
            const u32 n = all ? scan_script(sc, -1.0F, 1.0e6F, all, 128) : 0;
            for (u32 q = 0; q < n; q++) u->com[k].end = all[q].time > u->com[k].end ? all[q].time : u->com[k].end;
            free(all);
            return true;
        }
        return false;
    }
    return false;
}

// claim ult.vfx.elem-hit-common (PB-W-UFX-TIMING): a fire, electric, purple or aura hit's repeating SYS_DAMAGE_* on the victim is a common effect kind's script.
// ref: main 13.0.2 0x6c1e90 (the fighter's damage-effect callback, the vtable slot after the hit-effect callback 0x6c1590): by the hit's attribute it picks a
// table of four kinds (fire 0x446ffa0, or 0x4470420 when the victim's fighter_param fire_hit_size is l; elec 0x44704a0; purple 0x446fa60; aura 0x446fcc0),
// indexes it by the damage's level (the damage log's level: 0 .. 2 the flinches, 3 the launch) and asks EffectModule is_exist_common / remove_common /
// req_common(kind) (0x6c22bc .. 0x6c2310). The kinds' scripts (common.acmd effect_FireHitS .. F, ElecHitS .. F, PurpleFireHitS .. F, AuraHitS .. F) are
// the repeats: fire 3 / 4 / 8 / 13 (the launch's fifth on the head as SYS_DAMAGE_FIRE_FLY), electric 5 / 8 / 11 / 16, purple and aura 2 / 4 / 8 / 12, with
// their FLASH / BURN_COLOR. effect.prc's priorities (85, 90, 95, 100 by level): over the fx sweep's game logs a request of a lower priority than the kind
// running leaves it running (eflame 2602 .. 2645: flinches inside a launch's run); the same or a higher one replaces it. The game's first repeat is a record
// after the hit's set (the script's frame 0 runs the next frame): t0 = the hit's tick + 1. SM_ULTFX_BURNFIT=1: the old fitted schedule (derive_burns).
static void hit_elem_common(UltVfx *u, const SimEvent *ev, const World *w)
{
    if (!w || ev->kind != VFXH_EV_HIT || ev->nargs < 9 || ev->entity < 0 || ev->entity >= (s32)w->nentities || ev->entity >= 32) return;
    static const char *const kElem[4] = { "fire", "elec", "purple", "aura" };
    static u32 key[4];
    if (!key[0])
        for (u32 i = 0; i < 4; i++) {
            char n[48];
            snprintf(n, sizeof n, "collision_attr_%s", kElem[i]);
            key[i] = (u32)ult_hash40(n);
        }
    u32 el = 4;
    for (u32 i = 0; i < 4; i++)
        if (ev->args[7] == key[i]) el = i;
    // the other attributes (0x6c1ef0 .. 0x6c2074): the fist_down / sleep ones ask nothing; rush, 0x13b3061dd0 and mario_local_coin ask damage_rush; every
    // other one asks damage (the white blink, effect_Damage), priority 100, on a victim whose skin_kind is not FIGHTER_SKIN_KIND_KIKAI (that one's
    // kikai_damage_* by the damage and a kikai_disp_prob roll: not modelled, it asks damage here). SM_ULTFX_NODAMAGEKIND=1: only the four elements.
    static const u32 kNone[6] = { 0x85267897u, 0xf2214801u, 0x10166637u, 0x4c223f47u, 0x9cdc52bbu, 0xfa8a1d82u };   // fist_down3 / 2, sleep_ex, fist_down, sleep, deep_sleep
    static const u32 kRush[3] = { 0x135c5462u, 0xb3061dd0u, 0x9c885634u };   // rush, (unlabelled), mario_local_coin
    static int nodmg = -1;
    if (nodmg < 0) nodmg = SM_ENV_ONCE("SM_ULTFX_NODAMAGEKIND") != NULL;
    const char *other = NULL;
    if (el == 4) {
        if (nodmg || ev->args[7] == ULT_ATTR_NO_HIT_SET) return;
        for (u32 i = 0; i < 6; i++)
            if (ev->args[7] == kNone[i]) return;
        other = "damage";
        for (u32 i = 0; i < 3; i++)
            if (ev->args[7] == kRush[i]) other = "damage_rush";
    }
    const Entity *v = &w->entities[ev->entity];
    if (v->kind != SM_KIND_FIGHTER || v->game != SM_GAME_ULTIMATE) return;
    const UltChar *c = ult_char(w, v);
    // a pummel writes no damage log in ours: the game's pummels of the sweep ask the M kind (eflame / lucario / pikachu pummel: 4, 4 and 8 repeats; fitted, tier 4)
    const s32 st = ult_cext(v)->status;
    const bool held = st == UST_CAPTURE_DAMAGE || st == UST_CAPTURE_WAIT || st == UST_CAPTURE_PULLED;
    // the victim of a special catch asks none: Robin's Nosferatu's drain hits on its captured fighter (status 254; reflet db / db_air: no request in the
    // game's log, 26 purple repeats each in ours). Tier 4, one move pair; SM_ULTFX_SPVICTIMDMG=1: asked as any hit
    if (ult_special_victim(st) && !SM_ENV_ONCE("SM_ULTFX_SPVICTIMDMG")) return;
    // and a hit on the thrown fighter (the throw's own boxes before its launch: no damage log in ours) the S kind: edge / eflame fthrow (purple 2, fire 3),
    // Pikachu's forward throw's zaps (1 each, restarted every 4) (fitted, tier 4)
    const UltDamageLog *dl = &ult_cext(v)->dlog;
    const bool thrown = st == UST_THROWN && dl->source != SM_HSRC_THROW;
    const s32 lv = held ? 1 : thrown ? 0 : dl->level < 0 ? 0 : dl->level > 3 ? 3 : dl->level;
    static const char kLv[4] = { 's', 'm', 'l', 'f' };
    char nm[32];
    if (other) snprintf(nm, sizeof nm, "%s", other);
    else snprintf(nm, sizeof nm, "%s_hit_%c%s", el == 2 ? "purple_fire" : kElem[el], kLv[lv], el == 0 && c && c->fire_hit_l ? "_l" : "");
    const u64 id = ult_hash40(nm);
    // damage / damage_rush (effect.prc priority 100) end an element's run (gamewatch nb 2279: the fire's L run stops at the normal hit two records on) but
    // do not hold off the next element's request (snake sb 2602 / 2603: the fire's L run starts the record after a normal hit): kept at prio 1 here, which no
    // element kind waits on (fitted on those two, tier 4)
    const u8 prio = other ? 1 : (u8)(85 + 5 * lv);
    if (SM_ENV_ONCE("SM_ULTFX_LOG")) fprintf(stderr, "ultfx: tick %u ent %d elem hit %s (status %d, log level %d source %d)\n", ev->tick, ev->entity, nm, (int)st, (int)dl->level, (int)dl->source);
    for (u32 k = 0; k < sizeof u->com / sizeof u->com[0]; k++)
        if (!other && u->com[k].on && u->com[k].ent == ev->entity && u->com[k].prio > prio) return;   // (a higher kind runs on)
    bool had = false;
    for (u32 k = 0; k < sizeof u->com / sizeof u->com[0]; k++)
        if (u->com[k].on && u->com[k].ent == ev->entity && u->com[k].prio) u->com[k].on = 0, had = true;
    if (had) u->col[ev->entity][0].on = 0, u->col[ev->entity][1].on = 0;   // (remove_common: its colours end with it)
    const f32 z[3] = { 0, 0, 0 };
    life_line(u, ev, "req_common", "hit", nm, id, 0, z, z, 0.0F);
    const bool started = com_start(u, w, v, ev->entity, id, (u64)ev->tick + 1, prio);
    // The body's colour is the kind's script's own FLASH / BURN_COLOR (uv_overlay; claim ult.vfx.elem-body-colour). They never showed in the app before
    // PB-W-UFX-TINT (uv_spawn: the hit's tick was the host's, 30 ticks ahead, and the kind ended before its first frame), so a fitted multiply on the fire and
    // electric hits stood in (claim ult.vfx.body-burn, ult_bodyfx.c); with the scripts drawn it doubled them (Fox dark purple on the hit's own frame, where
    // the game's has no colour yet). SM_ULTFX_BODYFIT=1: the fitted tint as well.
    static int bodyfit = -1;
    if (bodyfit < 0) bodyfit = SM_ENV_ONCE("SM_ULTFX_BODYFIT") != NULL;
    if (started && bodyfit && (el == 0 || el == 1))
        for (u32 k = 0; k < sizeof u->com / sizeof u->com[0]; k++)
            if (u->com[k].on && u->com[k].ent == ev->entity && u->com[k].id == id) ult_bodyfx_hit_len(ev->entity, ev->tick, el == 1, (u32)u->com[k].end + 1u);
}

static void derive_common(UltVfx *u, UvEmit emit, void *ectx, const World *w, u32 *seq, u64 tick)
{
    for (u32 k = 0; k < sizeof u->com / sizeof u->com[0]; k++) {
        struct UvCom *cm = &u->com[k];
        if (!cm->on) continue;
        if (cm->prio && tick + 1 == cm->t0) continue;   // (an element hit's kind starts the record after the hit: hit_elem_common)
        const Entity *e = cm->ent < w->nentities ? &w->entities[cm->ent] : NULL;
        // Jigglypuff's full Rollout charge (the common kind "rolling", asked by SPECIAL_N_HOLD_MAX; no status of hers removes it, the game's C++ does: its follow effects stop with the
        // roll's hit, pt_purin_rollout_flash 482) ends when she is back in a common status; kept, its FLASH loop stood on her for the rest of the match (the playtest 2026-12-19's
        // "Jigglypuff's body is stuck flashing after Rollout"; claim ult.vfx.purin-rolling-end, Tier 4: the end's status is not read)
        const bool roll_out = !cm->scr && e && cm->id == 0x075da53379ull && e->kind == SM_KIND_FIGHTER && ult_cext(e)->status < UST_SPECIAL_N && !SM_ENV_ONCE("SM_ULTFX_OLDROLLING");
        // PT1231b ULT-FLAME (claim ult.vfx.invalid-capture-end): the grab immunity's red flash (the common kind invalid_capture, effect_InvalidCapture's FLASH loop every 6
        // frames) asked by FighterStatusCapture_set_invalid_capture (lua2cpp_common: a thrown or released fighter, Alolan Whip's victim among them) with the instance
        // work int INVALID_CAPTURE_FRAME set to common.prc's invalid_capture_frame (60). The game's C++ counts the int down and removes the kind at 0; no script of ours
        // does, so the flash stood on the fighter for the rest of the match (the playtest of 2026-12-31, incineroar-fox 2). Ends that many records after its last
        // request. SM_ULTFX_OLDCAPTURE=1: as before
        const bool cap_out = !cm->scr && e && cm->id == 0x0fe1186be0ull && e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_ULTIMATE && !SM_ENV_ONCE("SM_ULTFX_OLDCAPTURE") &&
                             ult_cp(w, e, "invalid_capture_frame") > 0.0F && tick >= cm->asked + (u64)ult_cp(w, e, "invalid_capture_frame");
        if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE || ult_cext(e)->status == UST_DEAD || (cm->status_bound && ult_cext(e)->status != cm->status) || tick < cm->t0 || roll_out || cap_out) {
            // (both colours end with the kind: the electric hit's BURN_COLOR, set across statuses, stood as a glow on a fighter KO'd inside its run; the playtest 2026-12-19,
            // pichu-fox 1 / 2, mewtwo-fox 4. SM_ULTFX_OLDCOMEND=1: the flash alone, as before)
            if (e && e->kind == SM_KIND_FIGHTER && cm->ent < 32) { u->col[cm->ent][0].on = 0; if (!SM_ENV_ONCE("SM_ULTFX_OLDCOMEND")) u->col[cm->ent][1].on = 0; }
            cm->on = 0;
            continue;
        }
        const Script *sc = world_script(w, cm->sc);
        if (!sc) { cm->on = 0; continue; }
        f32 lo = cm->clk, hi = (f32)(tick - cm->t0);   // (clk -1 on the first walk: frame 0's commands)
        if (cm->fin) hi = 1.0e6F;   // (a screen ended early: the rest of its script now)
        const f32 turn = cm->scr ? 0.0F : loop_turn(sc);
        if (turn > 0.0F) while (lo >= turn) lo -= turn, hi -= turn, cm->t0 += (u64)turn;   // (a whole turn of a loop for ever: the same commands)
        UvCmd cmds[24];
        ult_vcond_begin(w, e);
        const u32 n = scan_script(sc, lo + 0.0001F, hi + 0.0001F, cmds, 24);
        cm->clk = hi;
        const UltChar *c = ult_char(w, e);
        s_cmd_flags = UF_KEEP, s_cmd_com = cm->id, s_cmd_keep_col = cm->prio != 0;
        emit_script_cmds(u, w, emit, ectx, e, cm->ent, seq, tick, cmds, n, c && c->base.kind >= 0 && c->base.kind < ULT_NKINDS ? pkg_find(u, kUltKindNames[c->base.kind]) : -1);
        s_cmd_flags = 0, s_cmd_com = 0, s_cmd_keep_col = false;
        if ((cm->prio || cm->scr) && hi >= cm->end) cm->on = 0;   // (its script has run out)
    }
}

// A weapon's body effect from no script (claim ult.vfx.weapon-birth-fx): the game requests it on the weapon's top the record the weapon is made and it stands, looping,
// as long as the weapon does (the weapon's C++, not its scripts or status code). Lucario's Aura Sphere has no model: LUCARIO_HADOUDAN (flags 0x110, the sphere, its ring
// and glow) is the ball itself (sp_lucario_aurasphere 320, sp_lucario_ground 340: req_follow on top, size 1). The size follows the ball's charge scale
// (ult_article_ball_scale). Kept apart from kWeapons so the weapon's own effect scripts still run (derive_art_scripts). SM_ULTFX_NOBIRTH=1 turns it off.
static const struct { s32 kind; u64 eff; } kWeaponBirth[] = {
    { ULT_WK_LUCARIO_AURABALL, 0x10692ecafcull },   // LUCARIO_HADOUDAN
    // Mewtwo's Shadow Ball (claim ult.vfx.shadowball-birth): MEWTWO_SHADOWBALL is asked on the ball's top the record it is made, port -1, size 1 (the game's fx log of the mewtwo sweep,
    // 2262 and 3470: req_follow 0x118d6edf7c on 0x031ed91fca, its effect_charge's MEWTWO_SHADOWBALL_HOLD 12 records on); nothing drew the ball before (the 2026-12-19 playtest's mewtwo note 1)
    { ULT_WK_MEWTWO_SHADOWBALL, 0x118d6edf7cull },   // MEWTWO_SHADOWBALL
    // Bowser's Fire Breath (claim ult.koopa.breath-fx): the flame is the effect KOOPA_BREATH on each breath's top, asked by the weapon's C++ (main 0x3421360, slot 5 of its
    // vtable: EffectModule::req_follow(koopa_breath, top, 0, 0, 1.0)); its effect agent has no script, so nothing else ever drew the fire. PB-U-FIREBREATH.
    { ULT_WK_KOOPA_BREATH, 0x0c73532784ull },   // KOOPA_BREATH
    // Piranha Plant's Poison Breath (claim ult.packun.poison-breath): the cloud is the effect packun_poison_gas on its top, sized as the cloud (0.3 growing to 1 .. 1.6, shrinking at the
    // end); the weapon's C++ asks it (its model has only a skeleton, its effect agent no script) and the SHOOT loop ends it at life 5. PT1231b: nothing came out before.
    { ULT_WK_PACKUN_POISONBREATH, 0x11f42197bcull },   // packun_poison_gas
};
// A weapon agent's effect script that no motion names, run by the weapon's C++ at its birth (claim ult.vfx.weapon-birth-script): Arsene's effect_aura (jack_doyle,
// five JACK_DOYLE_AURA flames on his joints, EFFECT_FOLLOW with the status-kill flag off) is asked on the record he is made (sp_jack_arsene_appear 217, port -1) and
// stands for as long as he does (no request again in 2400 ticks; the kill_all 0x4000 of his ENTRY's end spares it). Its commands start kept (UF_KEEP), drawn as
// the weapon's body (meshes).
static const struct { u64 agent, script; } kWeaponBirthScript[] = {
    { 0x0ae41db836ull, 0x0b473d9882ull },   // jack_doyle, effect_aura
};
static void derive_art_birth_script(UltVfx *u, UvEmit emit, void *ectx, const World *w, u64 tick, u32 *seq, const UvHist *r, const UvHist *pv, s32 i)
{
    const Entity *e = &w->entities[i];
    if (e->kind != SM_KIND_ARTICLE || (pv && pv->akind[i] == r->akind[i] && pv->aborn[i] == r->aborn[i])) return;
    const char *module, *agent;
    if (!ult_article_agent((World *)w, e, &module, &agent)) return;
    const u64 ah = ult_hash40(agent);
    const UltChar *c = ult_char(w, e);
    for (u32 k = 0; c && k < sizeof kWeaponBirthScript / sizeof *kWeaponBirthScript; k++) {
        if (kWeaponBirthScript[k].agent != ah) continue;
        const Script *sc = NULL;
        for (u32 j = 0; j < c->nascripts && !sc; j++)
            if (c->ascripts[j].agent == ah && c->ascripts[j].name == kWeaponBirthScript[k].script) sc = world_script(w, c->ascripts[j].script);
        if (!sc) continue;
        UvCmd cmds[24];
        const u32 n = scan_script(sc, -1.0F, 0.0001F, cmds, 24);
        s_cmd_flags = UF_KEEP;
        emit_script_cmds(u, w, emit, ectx, e, i, seq, tick, cmds, n, pkg_find(u, module));
        s_cmd_flags = 0;
    }
}

// Thunder's cloud drops each bolt with two bursts of its own (claim ult.pikachu.thunder-cloud-fx; the game's fxlog of sp_pikachu_ground 632 / 640, port -1, before the bolt's
// own kill_all and thunder follow): KAMINARI_END on the cloud's joint 0x0300fc33b1 with every bolt, and KAMINARI_START on top with the first one of the cast. They come from the
// cloud's C++ (no effect script holds them; the cloud article is hand-ported), so they are asked on the record the bolt is made. Pichu's are PICHU_KAMINARI_START / _END.
// SM_ULTFX_NOTHUNDERFX=1: off.
static void derive_thunder_bolt_birth(UltVfx *u, UvEmit emit, void *ectx, const World *w, u64 tick, u32 *seq, const UvHist *r, const UvHist *pv, s32 i)
{
    (void)u;
    const s32 kind = r->akind[i];
    if (kind != ULT_WK_PIKACHU_KAMINARI && kind != ULT_WK_PICHU_KAMINARI) return;
    if (pv && pv->akind[i] == r->akind[i] && pv->aborn[i] == r->aborn[i]) return;
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_ULTFX_NOTHUNDERFX") != NULL;
    if (off) return;
    const Entity *e = &w->entities[i];
    const Entity *oe = world_entity((World *)w, e->art.spawner);
    const UltChar *oc = oe && oe->kind == SM_KIND_FIGHTER && oe->game == SM_GAME_ULTIMATE ? ult_char(w, oe) : NULL;
    if (!oc || oc->base.kind < 0 || oc->base.kind >= ULT_NKINDS) return;
    bool first = true;
    for (s32 j = 0; j < w->nentities && j < SM_MAX_ENTITIES; j++)
        if (j != i && r->akind[j] == kind && !r->aend[j] && w->entities[j].art.spawner == e->art.spawner && r->aborn[j] < r->aborn[i]) first = false;
    const bool pichu = kind == ULT_WK_PICHU_KAMINARI;
    UvEmitter em = { emit, ectx, tick, i, seq, pkg_find(u, kUltKindNames[oc->base.kind]) };
    if (first) emit_fx(&em, UC_EFFECT, UF_FOLLOW | UF_ART, ult_hash40(pichu ? "pichu_kaminari_start" : "pikachu_kaminari_start"), UB_TOP, 0, 0, 0, 1.0F);
    emit_fx(&em, UC_EFFECT, UF_FOLLOW | UF_ART, ult_hash40(pichu ? "pichu_kaminari_end" : "pikachu_kaminari_end"), 0x0300fc33b1ull, 0, 0, 0, 1.0F);
}

// Failnaught's full charge (PT1221, claim ult.master.arrow2-fx): the ray (master_arrow2 in SEARCH) asks from its C++, in the record it is made (no script holds them;
// the game's fx log of sp_master_ncharge 435, port -1, placed once in the world with the rotation (0, -90 degrees, 0) facing left): MASTER_BOW_ARROW2_HIT where the ray
// meets the fighter it found (63.89 ahead: the search's reach less 3.4), MASTER_BOW_ARROW2 (killed at once: not asked here) and MASTER_BOW_ARROW2_END2 at the
// arrow's place, the beam that fades along the ray. Ours drew only the fighter's MASTER_BOW_ARROW2_SHOT (the 2026-12-21 playtest's byleth-fox 2). SM_ULTFX_NOARROW2FX=1: off.
static void derive_arrow2_birth(UltVfx *u, UvEmit emit, void *ectx, const World *w, u64 tick, u32 *seq, const UvHist *r, const UvHist *pv, s32 i)
{
    if (r->akind[i] != ULT_WK_MASTER_ARROW2 || (pv && pv->akind[i] == r->akind[i] && pv->aborn[i] == r->aborn[i])) return;
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_ULTFX_NOARROW2FX") != NULL;
    const Entity *e = &w->entities[i];
    if (off || ult_cart(e)->status != 3) return;
    const Entity *oe = world_entity((World *)w, e->art.spawner);
    const UltChar *oc = oe && oe->kind == SM_KIND_FIGHTER && oe->game == SM_GAME_ULTIMATE ? ult_char(w, oe) : NULL;
    if (!oc || oc->base.kind < 0 || oc->base.kind >= ULT_NKINDS) return;
    const f32 lr = e->posture.facing < 0 ? -1.0F : 1.0F, reach = ult_cart(e)->lerp;
    UvEmitter em = { emit, ectx, tick, i, seq, pkg_find(u, kUltKindNames[oc->base.kind]) };
    s_force_rot[1] = 90.0F * lr;
    emit_fx(&em, UC_EFFECT, UF_WORLD | UF_ART, ult_hash40("master_bow_arrow2_hit"), 0, e->posture.pos.x + lr * (reach > 3.4F ? reach - 3.4F : reach), e->posture.pos.y, 0.0F, 1.0F);
    emit_fx(&em, UC_EFFECT, UF_WORLD | UF_ART, ult_hash40("master_bow_arrow2_end2"), 0, e->posture.pos.x, e->posture.pos.y, 0.0F, 1.0F);
    s_force_rot[1] = 0.0F;
}

f32 ult_article_ball_scale(World *w, const Entity *e);
// PT1231b ULT-FLAME (claim ult.gaogaen.belt-fire): a fighter's body effect from no script or status code: the fighter's own C++ asks it as the fighter is set up
// (the game's fx log, record -1: kill_kind then req_follow) and it stands, looping, through every status. Incineroar's GAOGAEN_BELT_FIRE (flags 0x80100) on joint
// 0x06d5090f5e at (0, 3, 0), size 1 (sp_gaogaen_ground and sp_gaogaen_side_hit, both at -1): the flames licking out of both sides of his belt in every Eden frame
// (sp_gaogaen_ground 330 / 500), which ours never drew (the playtest of 2026-12-31, incineroar-fox 1: "missing some flame effects on his belt"). Asked again while
// the fighter is not KO'd (the rebirth's set-up is taken as the start's: not logged). SM_ULTFX_NOFIGHTERBIRTH=1: none.
static const struct { const char *fighter; u64 eff, joint; f32 off[3], size; } kFighterBirth[] = {
    { "gaogaen", 0x112edcfd33ull, 0x06d5090f5eull, { 0.0F, 3.0F, 0.0F }, 1.0F },   // GAOGAEN_BELT_FIRE
};
static void derive_fighter_birth(UltVfx *u, UvEmit emit, void *ectx, const World *w, u64 tick, u32 *seq)
{
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_ULTFX_NOFIGHTERBIRTH") != NULL;
    if (off) return;
    for (s32 i = 0; i < w->nentities && i < 32; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) continue;
        const UltChar *c = ult_char(w, e);
        if (!c || !c->base.name || c->base.kind < 0 || c->base.kind >= ULT_NKINDS) continue;
        for (u32 k = 0; k < sizeof kFighterBirth / sizeof *kFighterBirth; k++) {
            if (strcmp(c->base.name, kFighterBirth[k].fighter)) continue;
            const s32 st = ult_cext(e)->status;
            const bool out = st == UST_DEAD || st == UST_STANDBY;
            bool have = false;
            for (u32 q = 0; q < UV_INST && !have; q++) have = u->inst[q].used && u->inst[q].keep && !u->inst[q].art && u->inst[q].ent == i && u->inst[q].key == (u32)kFighterBirth[k].eff;
            UvEmitter em = { emit, ectx, tick, i, seq, pkg_find(u, kUltKindNames[c->base.kind]) };
            if (out && have) emit_fx(&em, UC_OFF_KIND, 0, kFighterBirth[k].eff, 0, 0, 0, 0, 0.0F);
            else if (!out && !have)
                emit_fx(&em, UC_EFFECT, UF_FOLLOW | UF_KEEP, kFighterBirth[k].eff, kFighterBirth[k].joint, kFighterBirth[k].off[0], kFighterBirth[k].off[1], kFighterBirth[k].off[2],
                        kFighterBirth[k].size);
        }
    }
}

static void derive_art_birth(UltVfx *u, UvEmit emit, void *ectx, const World *w, u64 tick, u32 *seq, const UvHist *r, const UvHist *pv)
{
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_ULTFX_NOBIRTH") != NULL;
    if (off) return;
    for (s32 i = 0; i < w->nentities && i < SM_MAX_ENTITIES; i++) {
        if (r->akind[i] < 0 || r->aend[i]) continue;
        derive_art_birth_script(u, emit, ectx, w, tick, seq, r, pv, i);
        derive_thunder_bolt_birth(u, emit, ectx, w, tick, seq, r, pv, i);
        derive_arrow2_birth(u, emit, ectx, w, tick, seq, r, pv, i);
        u32 k = 0;
        while (k < sizeof kWeaponBirth / sizeof *kWeaponBirth && kWeaponBirth[k].kind != r->akind[i]) k++;
        if (k == sizeof kWeaponBirth / sizeof *kWeaponBirth) continue;
        const Entity *e = &w->entities[i];
        const f32 size = ult_article_ball_scale((World *)w, e);
        for (u32 q = 0; q < UV_INST; q++)   // (the size follows the weapon's)
            if (u->inst[q].used && u->inst[q].keep && u->inst[q].art && u->inst[q].ent == i) u->inst[q].scale = u->unit * size;
        // MU-FXA (claim ult.vfx.ball-follower-scale): and the ball's own script requests on its joint grow with it, their size times the ball's. The game's set matrix of
        // MEWTWO_SHADOWBALL_HOLD (asked at size 1) has the scale of the ball's (2.29 at sp_mewtwo_shadowball_far 440, the ball's sphere1 the same); at 1 its flame aura
        // and lightning were 0.41 .. 0.48 of the game's extent. SM_ULTFX_NOBALLFSCALE=1: the request's size alone, as before.
        for (u32 q = 0; q < UV_INST && size > 0.0F && !SM_ENV_ONCE("SM_ULTFX_NOBALLFSCALE"); q++) {
            UvInst *fq = &u->inst[q];
            if (!fq->used || fq->keep || !fq->art || !fq->follow || fq->ent != i) continue;
            fq->scale *= size / (fq->wsc > 0.0F ? fq->wsc : 1.0F), fq->wsc = size;
        }
        bool same = pv && pv->akind[i] == r->akind[i] && pv->aborn[i] == r->aborn[i] && !pv->aend[i];
        for (u32 q = 0; q < UV_INST && !same && pv && pv->akind[i] == r->akind[i]; q++)   // (the shot re-dates the ball, ult_article.c ball_shoot: still the same weapon, its body stands)
            same = u->inst[q].used && u->inst[q].keep && u->inst[q].art && u->inst[q].ent == i && u->inst[q].key == (u32)kWeaponBirth[k].eff;
        // R5-U-LOOKS2 (claim ult.mewtwo.shadowball-shot-fx): the shot ends the ball's charge effects and keeps the ball. The game's fx log of
        // sp_mewtwo_shadowball_far: kill_all port -1 0x4000 at the shot (473) takes MEWTWO_SHADOWBALL_MAX_SIGN off the ball, MEWTWO_SHADOWBALL (its C++ body) stands.
        // Ours kept the full-charge sign on the ball through its flight, a dark crescent over it (480 .. 520). SM_ULTFX_NOSHOTKILL=1: as before.
        if (same && pv && pv->aborn[i] != r->aborn[i] && r->akind[i] == ULT_WK_MEWTWO_SHADOWBALL && !SM_ENV_ONCE("SM_ULTFX_NOSHOTKILL")) {
            UvEmitter km = { emit, ectx, tick, i, seq, -1 };
            emit_fx(&km, UC_OFF_KIND, 0, 0x1a7ec895a9ull, 0, 0, 0, 0, 0.0F);   // (MEWTWO_SHADOWBALL_MAX_SIGN)
            // R7-U-LOOKS4 (claim ult.mewtwo.shadowball-tail): and the flying ball asks its tail, the same record: req_follow port -1 MEWTWO_SHADOWBALL_TAIL
            // (0x16af63606b) on its top, size 1 (the game's dark purple flame behind the ball with its lightning, frames 480 .. 520). Ours never asked it.
            // SM_ULTFX_NOSBTAIL=1: none.
            if (!SM_ENV_ONCE("SM_ULTFX_NOSBTAIL")) {
                const Entity *oe0 = world_entity((World *)w, e->art.spawner);
                const UltChar *oc0 = oe0 && oe0->kind == SM_KIND_FIGHTER && oe0->game == SM_GAME_ULTIMATE ? ult_char(w, oe0) : NULL;
                if (oc0 && oc0->base.kind >= 0 && oc0->base.kind < ULT_NKINDS) km.pk = pkg_find(u, kUltKindNames[oc0->base.kind]);
                emit_fx(&km, UC_EFFECT, UF_FOLLOW | UF_KEEP | UF_ART, 0x16af63606bull, UB_TOP, 0, 0, 0, 1.0F);
            }
        }
        if (same && r->akind[i] == ULT_WK_PACKUN_POISONBREATH && ult_cart(e)->status == 1 && e->art.life <= ult_vl((World *)w, e, "param_poisonbreath", "0x20b120d4df")) {
            UvEmitter km = { emit, ectx, tick, i, seq, -1 };   // (SHOOT's loop: EFFECT_OFF_KIND packun_poison_gas at life 5; the gas fades out as the cloud goes)
            emit_fx(&km, UC_OFF_KIND, 0, 0x11f42197bcull, 0, 0, 0, 0, 0.0F);
        }
        if (same) continue;
        UvEmitter em = { emit, ectx, tick, i, seq, -1 };
        const Entity *oe = world_entity((World *)w, e->art.spawner);
        const UltChar *oc = oe && oe->kind == SM_KIND_FIGHTER && oe->game == SM_GAME_ULTIMATE ? ult_char(w, oe) : NULL;
        if (oc && oc->base.kind >= 0 && oc->base.kind < ULT_NKINDS) em.pk = pkg_find(u, kUltKindNames[oc->base.kind]);
        emit_fx(&em, UC_EFFECT, UF_FOLLOW | UF_KEEP | UF_ART, kWeaponBirth[k].eff, UB_TOP, 0, 0, 0, size);
    }
}

#include "ult_vfx_wfx.inc"

static void pkrail_step(UltVfx *u, const World *w, u64 tick);
static void derive_events(UltVfx *u, UvEmit emit, void *ectx, const World *w, u64 tick)
{
    if (!u || !emit || !w || sim_ofc(w)->magic != SIM_MAGIC) return;
    pkrail_step(u, w, tick);
    UvHist *r = &u->hist[tick % UV_HIST];
    UvHist *pv = tick ? &u->hist[(tick - 1) % UV_HIST] : NULL;
    if (SM_ENV_ONCE("SM_ULTFX_FORCE")) {   // calibration: SM_ULTFX_FORCE=name:tick[:ent[:size]];name2:... starts those effects (followed on the hip) on a fighter at a world tick, whatever the sim does
        char all[512];
        snprintf(all, sizeof all, "%s", SM_ENV_ONCE("SM_ULTFX_FORCE"));
        for (char *sv = NULL, *it = strtok_r(all, ";", &sv); it; it = strtok_r(NULL, ";", &sv)) {
            char fn[64] = "";
            u32 ft = 0;
            s32 fe = 0;
            f32 fs = 1.0F;
            u32 fseq[SM_MAX_ENTITIES];
            memset(fseq, 0, sizeof fseq);
            f32 fo = 0.0F, fry = 0.0F;
            char fj[8] = "hip";
            if (sscanf(it, "%63[^:]:%u:%d:%f:%f:%7[^:]:%f", fn, &ft, &fe, &fs, &fo, fj, &fry) >= 2 && tick == ft + (SM_ENV_ONCE("SM_ULTFX_FORCE_REL") ? w->go_tick : 0u) && fe < w->nentities) {   // (name:tick:ent:size:offset y:joint hip|top:rotation y; SM_ULTFX_FORCE_REL: the tick counts from GO)
                UvEmitter fem = { emit, ectx, tick, fe, fseq, pkg_find(u, "common") };
                s_force_rot[1] = fry;
                emit_fx(&fem, UC_EFFECT, UF_FOLLOW, ult_hash40(fn), !strcmp(fj, "top") ? UB_TOP : UB_HIP, 0, fo, 0, fs);
                s_force_rot[1] = 0.0F;
            }
        }
    }
    if (pv && (!pv->set || pv->tick != tick - 1)) pv = NULL;
    UvHist *ppv = tick > 1 ? &u->hist[(tick - 2) % UV_HIST] : NULL;
    uv_record(r, w, tick);
    if (ppv && (!ppv->set || ppv->tick != tick - 2)) ppv = NULL;
    u32 seq[SM_MAX_ENTITIES];
    memset(seq, 0, sizeof seq);
    for (s32 i = 0; i < w->nentities && i < SM_MAX_ENTITIES; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) continue;
        const UltExt *x = ult_cext(e);
        const UltChar *c = ult_char(w, e);
        if (x->in_play) {
            UvEmitter em = { emit, ectx, tick, i, seq, pkg_find(u, "common") };
            status_fx(u, &em, w, e, pv, ppv);
        }
        if (pv && pv->status[i] != -2 && ult_is_tico(w, e) && !SM_ENV_ONCE("SM_ULTFX_NOTWINKLE")) {
            // PB-W-UFX-MISSING (claim ult.rosetta.tico-twinkle): Luma's eye twinkle. ref: main+0x34e6f20 (WeaponSpecializer_RosettaTico's frame code): a state kept in
            // the Luma's work (0 none, 1 attack, 2 normal; 3 under a flag, not modelled) picks rosetta_tico_twinkle_attack / rosetta_tico_twinkle from a table
            // (main+0x446fae0); when it changes the old one is killed and the new one follows "hip" at (2, 0, 0). The state comes from a per-status value the
            // status table holds (tico_twinkle_state reads the engine's Luma mode). The fx sweep: ROSETTA_TICO_TWINKLE / _ATTACK 38 rows missing on every move.
            const u8 kn = r->twk[i], kp = pv->twk[i];
            if (kn != kp) {
                static const char *const kTw[4] = { NULL, "rosetta_tico_twinkle_attack", "rosetta_tico_twinkle", "rosetta_tico_twinkle_free" };
                UvEmitter tem = { emit, ectx, tick, i, seq, pkg_find(u, "rosetta") };
                if (kTw[kp]) emit_fx(&tem, UC_OFF_KIND, 0, ult_hash40(kTw[kp]), 0, 0, 0, 0, 0.0F);
                if (kTw[kn]) emit_fx(&tem, UC_EFFECT, UF_FOLLOW, ult_hash40(kTw[kn]), ult_hash40("hip"), 2.0F, 0.0F, 0.0F, 1.0F);
            }
            // its Luma Shot effects end with their status (the game's kill_all of the status-bound effects at every Luma status change, the fx sweep's game log 2271 / 2291):
            // ROSETTA_TICOSHOT_TICO of the flight and the charge's 0x1ae673247d stayed on the Luma after it (playtest 2026-12-19, rosalinaluma-fox 1; claim ult.tico.free)
            if (r->motion[i] != pv->motion[i]) {
                const UltMotionDef *pm = ult_motion_def((World *)w, e, pv->motion[i]);
                if (pm && (pm->kind == ult_hash40("special_n_fly") || pm->kind == ult_hash40("special_n_charge"))) {
                    UvEmitter tem = { emit, ectx, tick, i, seq, pkg_find(u, "rosetta") };
                    emit_fx(&tem, UC_OFF_KIND, 0, pm->kind == ult_hash40("special_n_fly") ? 0x151b4a443cull : 0x1ae673247dull, 0, 0, 0, 0, 0.0F);
                }
            }
        }
        if (c && c->base.kind >= 0 && c->base.kind < ULT_NKINDS) derive_aura(u, emit, ectx, w, e, i, seq, tick, pkg_find(u, kUltKindNames[c->base.kind]), r, pv);   // (PB-E2-LU)
        // PT1230b ULT-SEPH (claim ult.vfx.screen-fill): the critical hit's cut-in (ult_damage_critical.inc: Falcon Punch, Warlock Punch, Kirby's full hammer, Luigi's sweet
        // spot ...) plays the screen kind bg_criticalhit (common effect_BGCriticalHit: the stage and the fighters filled, the background hidden behind SYS_BG_CRITICALHIT)
        // from the victim's first cut-in record; its script's end (the background back, the fills' 14-frame fade) runs when the cut-in ends, as the game's log of
        // sp_kirby_w39b_hammer_max kills SYS_BG_CRITICALHIT at the cut-in's end (545), not at the script's frame 40. SM_ULTFX_NOCRITSCREEN=1: none
        if (pv && r->kocut[i] != pv->kocut[i] && !SM_ENV_ONCE("SM_ULTFX_NOCRITSCREEN")) {
            static u64 kCrit;
            if (!kCrit) kCrit = ult_hash40("bg_criticalhit");
            if (r->kocut[i]) (void)scr_start(u, w, e, i, kCrit, tick);
            else
                for (u32 k = 0; k < sizeof u->com / sizeof u->com[0]; k++)
                    if (u->com[k].on && u->com[k].scr && u->com[k].id == kCrit && u->com[k].ent == i) u->com[k].fin = 1;
        }
        // Lucario's full charge (claim ult.lucario.max-hand-flash): a flash on each hand (LUCARIO_HADOUDAN_MAX_L on HandL, _R on HandR, req_follow, size 1, one 6-frame emitter) on
        // the record SPECIAL_N_MAX (0x1E2) starts, from no script or lifted status code (sp_lucario_aurasphere 419, _ground 439, _w43e_air 425, _w43e_palmhit)
        // Mewtwo's full charge (claim ult.mewtwo.shadowball-max-hand): MEWTWO_SHADOWBALL_MAX_HAND on each hand (HandL 0x05eb263e0d, HandR 0x051129036e, req_follow,
        // offset (1, 0.5, 0), size 1) a record after the full-charge status (482) starts, from no script or lifted status code (the game's fx log of
        // sp_mewtwo_shadowball_far 453; ours never asked it, the hands stayed bare). Asked on the status's first record here. SM_ULTFX_NOMAXFLASH=1: none.
        if (pv && r->status[i] == 482 && pv->status[i] != 482 && c && c->own_agent == 0x064c198e4bull && !SM_ENV_ONCE("SM_ULTFX_NOMAXFLASH")) {
            UvEmitter em = { emit, ectx, tick, i, seq, c->base.kind >= 0 && c->base.kind < ULT_NKINDS ? pkg_find(u, kUltKindNames[c->base.kind]) : -1 };
            emit_fx(&em, UC_EFFECT, UF_FOLLOW, 0x1ac6d446d8ull, 0x05eb263e0dull, 1.0F, 0.5F, 0, 1.0F);   // (MEWTWO_SHADOWBALL_MAX_HAND, HandL)
            emit_fx(&em, UC_EFFECT, UF_FOLLOW, 0x1ac6d446d8ull, 0x051129036eull, 1.0F, 0.5F, 0, 1.0F);   // (HandR)
        }
        if (pv && r->status[i] == 0x1E2 && pv->status[i] != 0x1E2 && c && c->own_agent == 0x07e9dae87full && !SM_ENV_ONCE("SM_ULTFX_NOMAXFLASH")) {
            UvEmitter em = { emit, ectx, tick, i, seq, c->base.kind >= 0 && c->base.kind < ULT_NKINDS ? pkg_find(u, kUltKindNames[c->base.kind]) : -1 };
            emit_fx(&em, UC_EFFECT, UF_FOLLOW, 0x164bf96ca1ull, 0x05eb263e0dull, 0, 0, 0, 1.0F);   // (LUCARIO_HADOUDAN_MAX_L, HandL)
            emit_fx(&em, UC_EFFECT, UF_FOLLOW, 0x16b1f651c2ull, 0x051129036eull, 0, 0, 0, 1.0F);   // (LUCARIO_HADOUDAN_MAX_R, HandR)
        }
        // Donkey Kong's stored full punch (claim ult.dk.max-face; pbne 447 .. 501): DONKEY_GIANTPUNCH_SMOKE follows his head from the stored punch (2 ticks after
        // SPECIAL_N_END starts in the game's log: here with the face) until the punch removes it; neither the scripts nor the lifted status code ask it (a native)
        if (pv && r->face[i] != pv->face[i] && c && c->base.name && !strcmp(c->base.name, "donkey")) {
            UvEmitter em = { emit, ectx, tick, i, seq, pkg_find(u, "donkey") };
            // (PT1230: kept, UF_KEEP: its one emitter is endless (0x7F0 clear, a puff every 5 frames) and the game's steam rises from his head for as long as the punch is
            // stored; as a plain request it ended with its particles' life, one puff 30 frames long. SM_ULTFX_DKSTEAMONCE=1: as before)
            if (r->face[i]) emit_fx(&em, UC_EFFECT, UF_FOLLOW | (SM_ENV_ONCE("SM_ULTFX_DKSTEAMONCE") ? 0u : (u32)UF_KEEP), ult_hash40("donkey_giantpunch_smoke"), 0x04a7f3f69cull, 0, 0, 0, 1.0F);   // (the "head" joint)
            else emit_fx(&em, UC_OFF_KIND, 0, ult_hash40("donkey_giantpunch_smoke"), 0, 0, 0, 0, 0);
        }
        // an effect script the status code called by name (MotionAnimcmd::call_script_single(ANIMCMD_EFFECT): Mario's F.L.U.D.D. at full charge, effect_speciallwchargemax): its first
        // frame's commands, once (claim ult.acmd.call-script-single-categories)
        if (pv && r->fxcall[i] != pv->fxcall[i] && c) {
            const Script *cs = ult_own_script_at(w, e, x->fx_call);
            if (cs) {
                UvCmd cc[24];
                ult_vcond_begin(w, e);
                u32 cn = scan_script(cs, -1.0F, 0.0001F, cc, 24);
                const char *fname = c->base.kind >= 0 && c->base.kind < ULT_NKINDS ? kUltKindNames[c->base.kind] : NULL;
                emit_script_cmds(u, w, emit, ectx, e, i, seq, tick, cc, cn, fname ? pkg_find(u, fname) : -1);
            }
        }
        // Sephiroth's wing flare (FighterSpecializer_Edge's step, main+0x9DE2B0: call_script_single(ANIMCMD_EFFECT) of 0x106ad49d7f when the wing is lit, EDGE_ONEWINGED_FLARE x7 and
        // the feather on its joints; 0x1507232964 when it goes, their end): run on the flag's edges, its first frame once (claim ult.edge.owa-flare)
        if (pv && r->owaflare[i] != pv->owaflare[i] && c) {
            const Script *cs = ult_own_effect_script(w, e, r->owaflare[i] ? 0x106ad49d7full : 0x1507232964ull);
            if (cs) {
                UvCmd cc[24];
                ult_vcond_begin(w, e);
                u32 cn = scan_script(cs, -1.0F, 0.0001F, cc, 24);
                emit_script_cmds(u, w, emit, ectx, e, i, seq, tick, cc, cn, pkg_find(u, "edge"));
            }
        }
        // Steve's overlay statuses (claim ult.vfx.partial-script): his jab, tilts, smashes' swings and his mining are partial motions over the movement status
        // (the game's own ATTACK_* / N1_* statuses play them as their motion); the partial's effect script runs over the frames it advanced, as a motion's
        if (c && x->in_play && c->base.name && !strcmp(c->base.name, "pickel") && r->pmotion[i] >= 0 && r->pmotion[i] != x->motion && (u32)r->pmotion[i] < c->nmotions &&
            !SM_ENV_ONCE("SM_ULTFX_NOPARTIAL")) {
            const UltMotionDef *pmd = &c->motions[r->pmotion[i]];
            const Script *ps = pmd->effect ? world_script(w, pmd->effect) : NULL;
            const f32 pcf = x->part_frame, ppf = pv && pv->pmotion[i] == r->pmotion[i] && pv->pframe[i] <= pcf ? pv->pframe[i] : -1.0F;
            if (ps && ppf < pcf) {
                UvCmd pc[24];
                ult_vcond_begin(w, e);
                const u32 pn = scan_script(ps, ppf + 0.0001F, pcf + 0.0001F, pc, 24);
                emit_script_cmds(u, w, emit, ectx, e, i, seq, tick, pc, pn, pkg_find(u, "pickel"));
            }
        }
        if (!c || x->motion < 0 || (u32)x->motion >= c->nmotions || (!x->in_play && x->status != UST_ENTRY)) continue;   // (the entrance has effects of its own: its landing smoke)
        const UltMotionDef *md = &c->motions[x->motion];
        if (!md->effect && !follow_art_listed(c, md->kind)) continue;
        if (x->status == UST_LANDING && pv && pv->status[i] == UST_DAMAGE_FALL && !SM_ENV_ONCE("SM_ULTFX_NOTUMBLEDOWN")) continue;   // (claim ult.vfx.tumble-down: a tumble that lands is the game's knockdown, whose dust status_fx makes: not the landing's smoke)
        // (Link's special_n / special_air_n scripts, LINK_ARROW_MAX every 11 frames, used to be skipped: the motion is the full charge's, which the status code
        // changes to (the sim does too: tick 631 of pbnd link.txt, game and sim alike), so its script runs like any other; a shorter charge never enters it.
        // PB-NOTES-D, claim ult.vfx.link-arrow-max)
        // the frames this tick advanced over: from the previous tick's frame in the same motion, else from the motion's start
        f32 cf = x->frame, pf = pv && pv->motion[i] == x->motion ? pv->frame[i] : -1.0F;
        // claim ult.vfx.loop-script-clock: the script's clock runs on through the motion's loops (a wrap advances it by the tick before's step: the motion's rate)
        // (the same motion started again by a new status, two Thunder Jolts in a row, is not a wrap: its script starts over; sp_pikachu_jolt)
        const bool restarted = pf > cf && x->status_frame <= 1;
        if (restarted) pf = -1.0F;
        const bool wrapped = pf > cf;
        f32 sk0 = -1.0F;
        if (pv && pv->motion[i] == x->motion && !restarted) {
            sk0 = pv->sclk[i];
            const f32 step = ppv && ppv->motion[i] == x->motion && pv->sclk[i] > ppv->sclk[i] ? pv->sclk[i] - ppv->sclk[i] : 1.0F;
            r->sclk[i] = sk0 + (wrapped ? step : cf - pf);
        }
        if (pf > cf) pf = -1.0F;   // a loop wrapped
        // claim ult.vfx.inherit-frame: a motion that takes over from another one at the frame the other had reached (an air cast landing: special_air_lw -> special_lw with the frame
        // inherited) runs its script from there, not from its start: the game does not request the cast's effects a second time
        // (also before frame 3 when the status is the same one: Lucas's air PK Freeze landing at SPECIAL_N_FIRE's frame 2, special_air_n_fire -> special_n_fire, asks LUCAS_PKFR_HOLD
        //  and SYS_FLASH once, the sweep's lucas nb_air 3505; PB-W-U-LUCAS)
        if (pf < 0.0F && pv && pv->motion[i] != x->motion && pv->motion[i] >= 0 && (cf >= 3.0F || pv->status[i] == x->status) && pv->frame[i] >= 1.0F && pv->frame[i] <= cf + 0.001F && cf - pv->frame[i] <= 2.5F && !SM_ENV_ONCE("SM_ULTFX_NOINHERIT")) pf = pv->frame[i];
        // (the entrance's scripts run a frame later than the other motions' against the game's log: tools/ult_fxcmp.py, round 3)
        if (x->status == UST_ENTRY) cf -= 1.0F, pf = pf >= 0.0F ? pf - 1.0F : pf;
        if (pf == cf && pv && pv->motion[i] == x->motion) continue;   // (hitlag: no time passed)
        derive_follow_art(u, emit, ectx, w, e, i, seq, tick, md->kind, pf, cf);   // (the whip's own effect script: PB-E3-SI)
        derive_held_art(u, emit, ectx, w, e, i, seq, tick, md->kind, pf, cf);   // (the held articles' own effect scripts: PB-E6-INK)
        // PT1221 (claim ult.vfx.script-quake): the motion's expression script asks the camera's quakes (Aymr's landing: expression_speciallwhit's QUAKE L at frame 0); the sim
        // runs that script for its IK switches and leaves the cosmetic commands, so its QUAKE commands are read here over the same frames. SM_ULTFX_NOSCRIPTQUAKE=1: none.
        static int noqk = -1;
        if (noqk < 0) noqk = SM_ENV_ONCE("SM_ULTFX_NOSCRIPTQUAKE") != NULL;
        const Script *xs = md->expr && !noqk ? world_script(w, md->expr) : NULL;
        if (xs) {
            UvCmd qc[24];
            ult_vcond_begin(w, e);
            const u32 qn = scan_script(xs, pf + 0.0001F, cf + 0.0001F, qc, 24);
            u32 nq = 0;
            for (u32 q = 0; q < qn; q++)
                if (qc[q].def->kind == UC_QUAKE || qc[q].def->kind == UC_QUAKE_STOP) qc[nq++] = qc[q];
            if (nq) emit_script_cmds(u, w, emit, ectx, e, i, seq, tick, qc, nq, -1);
        }
        // PT1230b (claim ult.camera.motion-camera): the game script's REQ_MOTION_CAMERA (cosmetic in the sim: the camera is presentation), read here over the same frames;
        // its conditions are tested where it is asked (mcam_request). Only scripts that hold the call are walked (mcam_script_has).
        const Script *gs = md->game ? world_script(w, md->game) : NULL;
        if (gs && mcam_script_has(gs)) {
            UvCmd mc[24];
            ult_vcond_begin(w, e);
            const u32 mn = scan_script(gs, pf + 0.0001F, cf + 0.0001F, mc, 24);
            u32 nm = 0;
            for (u32 q = 0; q < mn; q++)
                if (mc[q].def->kind == UC_MCAM) mc[nm++] = mc[q];
            if (nm) emit_script_cmds(u, w, emit, ectx, e, i, seq, tick, mc, nm, -1);
        }
        const Script *sc = md->effect ? world_script(w, md->effect) : NULL;
        if (!sc) continue;
        UvCmd cmds[24];
        ult_vcond_begin(w, e);
        s_aud_f = g_ult_audit ? c->base.name : NULL, s_aud_ctx = md->kind;
        const bool own_loop = sk0 >= 0.0F && x->status != UST_ENTRY && (script_loops_forever(sc) || (!script_waits_for_wrap(sc) && !SM_ENV_ONCE("SM_ULTFX_WRAPRESTART"))) && !SM_ENV_ONCE("SM_ULTFX_LOOPRESTART");   // (the game's thread is not restarted by the motion's wrap)
        u32 n = own_loop ? scan_script(sc, sk0 + 0.0001F, r->sclk[i] + 0.0001F, cmds, 24) : scan_script(sc, pf + 0.0001F, cf + 0.0001F, cmds, 24);
        s_aud_f = NULL;
        s32 pk = -1;
        const char *fname = c->base.kind >= 0 && c->base.kind < ULT_NKINDS ? kUltKindNames[c->base.kind] : NULL;
        if (fname) pk = pkg_find(u, fname);
        emit_script_cmds(u, w, emit, ectx, e, i, seq, tick, cmds, n, pk);
    }
    derive_burns(u, emit, ectx, w, tick, seq);
    if (!SM_ENV_ONCE("SM_ULTFX_NOCOMMON")) derive_common(u, emit, ectx, w, seq, tick);   // (PB-E2-LU)
    derive_art_status(u, emit, ectx, w, tick, seq, r, pv);   // (PB-U-WFX: before derive_art, so a status end's detach_all comes before a kWeapons row's kill of the same followers)
    derive_art(u, emit, ectx, w, tick, seq, r, pv);
    derive_art_scripts(u, emit, ectx, w, tick, seq, r, pv);
    derive_art_birth(u, emit, ectx, w, tick, seq, r, pv);   // (PB-E2-LU)
    derive_fighter_birth(u, emit, ectx, w, tick, seq);   // (PT1231b ULT-FLAME)
    vstun_derive(u, emit, ectx, tick, seq);   // (round 33d)
}

// The adapter runs on the World's clock: the tick of the step just made (World.tick - 1 after it), the clock of the sim's own events (SimEvent.tick:
// the common kinds' start, a FLASH_FRM's fade, a burn's start) and of ultimatesim's calls. A host's own step counter can run ahead of it (the app's
// session starts the match some 30 ticks in), and a derived event stamped with it met the sim's events off by that much: a held smash's charge flash
// (req_common smash_hold) walked 30 frames of its loop at once, so its FLASH commands landed after the hold's remove_common and the tint stayed
// (PB-U-BUG-LOOK, Pikachu's down smash). `tick` is the host's and is not used.
static u64 uv_world_step(const World *w, u64 tick) { return w && w->tick ? w->tick - 1 : tick; }

static void feathers_update(UltVfx *u, const World *w);
void ult_vfx_derive(UltVfx *u, Vfx *v, const World *w, u64 tick)
{
    if (v) derive_events(u, uv_emit_vfx, v, w, uv_world_step(w, tick));
    if (u && w) feathers_update(u, w);
}

// PT1230b ULT-BANJO (the playtest of 2026-12-30, banjo 3; claim ult.buddy.feather-mask; was divergence ult.buddy.feather-count): Banjo's Golden Feathers
// (BUDDY_SPECIAL_S_COUNT, one mesh p_buddyspecialscount_count1 of five feathers side by side along its x, -13.8 .. 13.8) show one feather per Wonderwing
// left (FIGHTER_BUDDY_INSTANCE_WORK_ID_INT_SPECIAL_S_REMAIN, 0xBE). The game hides the spent ones with a mask its C++ slides by a custom uv value (unread);
// ours drops the spent feathers' triangles (by their vertex group), the -x end first (the game's frames of sp_buddy_feathers 342: four left, the row's
// screen-right one gone, under the request's half turn about z). SM_ULTFX_ALLFEATHERS=1: all five, as before.
static void feathers_update(UltVfx *u, const World *w)
{
    static int s_all = -1;
    if (s_all < 0) s_all = SM_ENV_ONCE("SM_ULTFX_ALLFEATHERS") != NULL;
    for (s32 i = 0; i < SM_MAX_ENTITIES; i++) {
        const Entity *e = i < w->nentities ? &w->entities[i] : NULL;
        u->feathers[i] = 0;
        if (s_all || !e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) continue;
        const UltChar *c = ult_char(w, e);
        if (!c || !c->base.name || strcmp(c->base.name, "buddy")) continue;
        const s32 n = ult_cext(e)->wi[0xBE];
        u->feathers[i] = (u8)(1 + (n < 0 ? 0 : n > 5 ? 5 : n));
    }
}

static bool feather_masked(const UltVfx *u, const UvPkg *p, const UvInst *in, const UltEffEmitter *m, const UltEffMesh *me, u32 q)
{
    if (in->ent < 0 || in->ent >= SM_MAX_ENTITIES || in->handle < 0) return false;
    const u8 f = u->feathers[in->ent];
    if (f == 0 || f >= 6 || strcmp(p->eff->h[in->handle].name, "BUDDY_SPECIAL_S_COUNT")) return false;
    // (the mesh's 135 vertices are the five feathers' 27 each in turn, centred at x 10, 5, 0, -5, -10; the feathers overlap in x, so the triangle's feather is
    //  its vertices' group, not its place)
    if (me->nv != 135) return false;
    // (the set's *_offset50 copies of each emitter differ from *_offset0 in two record words (0x8AC 0 against 2, 0x914 bit 0), read here as the mask slid
    //  further so that they show nothing at rest (not confirmed in the game's draws); drawn, they stood as a second, smaller row between the first's feathers. The game's frames of sp_buddy_feathers 330,
    //  342 and 460 show one row only)
    const size_t ln = strlen(m->name);
    if (ln > 9 && !strcmp(m->name + ln - 9, "_offset50")) return true;
    return (s32)(me->idx[q] / 27u) >= (s32)f - 1;
}

void ult_vfx_loaded(UltVfx *u, const World *w, u64 next_tick)
{
    if (u && w && next_tick) {
        const u64 t = uv_world_step(w, next_tick - 1);
        uv_record(&u->hist[t % UV_HIST], w, t);
        feathers_update(u, w);   // (a loaded state: its count at once)
    }
}

static bool uv_want(void *self, const SimEvent *ev)
{
    (void)self;
    return ev->game == SM_GAME_ULTIMATE && ((ev->kind >= VFXH_EV_HIT && ev->kind <= VFXH_EV_KO) || ev->kind == UVFX_EV_EFFECT || ev->kind == ULT_EV_FX);
}

static bool uv_same(void *self, const SimEvent *a, const SimEvent *b)
{
    (void)self;
    if (a->kind == UVFX_EV_EFFECT || a->kind == ULT_EV_FX) return a->kind == b->kind && a->game == b->game && !memcmp(a->args, b->args, 5 * sizeof(u32));
    return a->kind == b->kind && a->game == b->game && (a->kind != VFXH_EV_HIT || (a->args[0] & 0xFF) == (b->args[0] & 0xFF));
}

// Bone `bone` of fighter `ent` in world space (its pose on the World given): the matrix, false when the entity has no such pose.
// A weapon's effect on a joint of its own model (claim ult.vfx.weapon-joint): the joint's place in the weapon's current clip and frame, from the clips the match
// samples for that weapon (ult_wpath_get: the part's bones listed in ult_match.c load_wpaths), turned to the weapon's facing (the model's z forward, as the jolt's
// Sphere node) and added to *p. Before this every weapon effect stood at the weapon's origin: Arsene's aura flames (Neck, ArmL / R, KneeL / R) at his feet.
// False (p unchanged) when the joint is not sampled. SM_ULTFX_NOARTJOINT=1: the old rule.
static bool art_joint(const World *w, const Entity *e, u64 joint, Vec3 *p)
{
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_ULTFX_NOARTJOINT") != NULL;
    const char *module, *agent;
    if (off || !ult_article_agent((World *)w, e, &module, &agent)) return false;
    const size_t ml = strlen(module);
    if (strncmp(agent, module, ml) || agent[ml] != '_') return false;
    const UltChar *c = ult_char(w, e);
    const UltArticle *a = ult_cart(e);
    f32 t[12];
    if (!c || !ult_wpath_get(c, ult_hash40(agent + ml + 1), joint, art_motion(e), a->frame, t)) return false;
    f32 fx = e->posture.facing < 0 ? -1.0F : 1.0F;
    if (e->art.kind == ULT_WK_ROSETTA_RING && e->posture.facing == 0) {   // (PT1219: the pointer is made facing 0; its clip is turned by her facing: sp_rosetta_grav_hit 334 .. 346, the star in front of her first)
        const Entity *oe = world_entity((World *)w, e->art.spawner);
        if (oe && oe->posture.facing < 0) fx = -1.0F;
    }
    p->x += fx * t[2], p->y += t[1], p->z -= fx * t[0];
    return true;
}

// The frame of that joint in the world (claim ult.vfx.squid-joint-axes): its clip's axes (t[3 + 3i + c], column c the joint's axis c in the model) laid out as
// art_joint lays out its place, the model's z along the facing, y up, x toward -facing z. False (ax unchanged) when the joint is not sampled.
static bool art_joint_axes(const World *w, const Entity *e, u64 joint, f32 fx, f32 ax[3][3])
{
    const char *module, *agent;
    if (!ult_article_agent((World *)w, e, &module, &agent)) return false;
    const size_t ml = strlen(module);
    if (strncmp(agent, module, ml) || agent[ml] != '_') return false;
    const UltChar *c = ult_char(w, e);
    f32 t[12];
    if (!c || !ult_wpath_get(c, ult_hash40(agent + ml + 1), joint, art_motion(e), ult_cart(e)->frame, t)) return false;
    f32 v[3][3];
    for (int k = 0; k < 3; k++) {
        v[k][0] = fx * t[9 + k], v[k][1] = t[6 + k], v[k][2] = -fx * t[3 + k];
        const f32 l = sqrtf(v[k][0] * v[k][0] + v[k][1] * v[k][1] + v[k][2] * v[k][2]);
        if (l < 1e-6F) return false;
        for (int a = 0; a < 3; a++) v[k][a] /= l;
    }
    memcpy(ax, v, sizeof v);
    return true;
}

// art_joint with the request's offset `o` in the joint's frame: the joint's place as art_joint puts it (the model turned to the weapon's facing, as
// it is drawn), the offset turned by the joint's rotation in the clip (the rows t[3 + 3 r + c]) and then by a quarter turn more about the up axis
// (model x to world -facing x, model z to world -facing z). Claim ult.krool.pack-smoke: the game's set matrices of KROOL_BUCKPACK in
// sp_krool_hi_hit (facing left, 396 .. 430) have the joint's axes a quarter turn about y from the clip's under the facing turn (its z (0.72, 0, 0.69)
// where ours was (-0.72, 0, 0.69)); with that turn the exhaust's centres are 6 .. 9 off the game's there and 7 .. 14 in sp_krool_hi_ledge_away
// (facing right), against 15 / 5 .. 13 with the facing turn alone and 20 .. 27 with the offset in the world's axes (the old placement).
static bool art_joint_off(const World *w, const Entity *e, u64 joint, const f32 o[3], Vec3 *p)
{
    const char *module, *agent;
    if (!ult_article_agent((World *)w, e, &module, &agent)) return false;
    const size_t ml = strlen(module);
    if (strncmp(agent, module, ml) || agent[ml] != '_') return false;
    const UltChar *c = ult_char(w, e);
    f32 t[12];
    if (!c || !ult_wpath_get(c, ult_hash40(agent + ml + 1), joint, art_motion(e), ult_cart(e)->frame, t)) return false;
    f32 r[3];
    for (int k = 0; k < 3; k++) r[k] = t[3 + 3 * k] * o[0] + t[3 + 3 * k + 1] * o[1] + t[3 + 3 * k + 2] * o[2];
    const f32 fx = e->posture.facing < 0 ? -1.0F : 1.0F;
    p->x += fx * t[2] - fx * r[0], p->y += t[1] + r[1], p->z += -fx * t[0] - fx * r[2];
    return true;
}

static bool bone_matrix(const World *w, s32 ent, s16 bone, Mat43 *out)
{
    if (pup_ent(w, ent)) {   // the puppet: "top" is the placement facing right (ult_skel.c pose_root at scale 1: the model's z along +x, its x to -z)
        if (bone == ULT_BONE_TOP) {
            memset(out, 0, sizeof *out);
            out->m[0][2] = -1.0F, out->m[1][1] = 1.0F, out->m[2][0] = 1.0F;
            out->m[3][0] = s_pup->origin[0], out->m[3][1] = s_pup->origin[1], out->m[3][2] = s_pup->origin[2];
            return true;
        }
        if (bone < 0 || (u32)bone >= s_pup->nbones) return false;
        *out = s_pup->bone[bone];
        return true;
    }
    if (!w || ent < 0 || ent >= w->nentities) return false;
    const Entity *e = &w->entities[ent];
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) return false;
    if (bone == ULT_BONE_TOP) {
        ult_pose_root(w, e, out);
        return true;
    }
    Mat43 m[SM_MAX_BONES];
    u32 nb = ult_pose_world(w, e, m);
    if (bone < 0 || (u32)bone >= nb) return false;
    *out = m[bone];
    // PB-U-FX11 (claim ult.vfx.rot-effect-frame): an effect on the `rot` joint of a fighter whose status turns it (ModelModule::set_joint_rotate) has the facing frame in
    // the game's set matrices, not the turned joint's: Pikachu's Quick Attack turns `rot` -90 about x and the clip's own turn comes with it, while DENKO_LINE / DENKO_ELEC
    // asked on `rot` keep (0, 0, 1) (0, 1, 0) (-1, 0, 0) facing left and stand at the joint's place (sp_pikachu_ground 776 .. 782). The joint's place is the turned one's
    // (its own rotation does not move it). SM_ULTFX_ROTTURNED=1: the turned joint's frame, as before.
    static int old = -1;
    if (old < 0) old = SM_ENV_ONCE("SM_ULTFX_ROTTURNED") != NULL;
    if (!old && (e->pose.target[bone].flags & SM_BONE_GAME0) && bone == ult_bone_find(ult_char(w, e), ult_h40("rot"))) {
        Mat43 r;
        ult_pose_root_posture(w, e, &r);
        for (int a = 0; a < 3; a++)
            for (int c = 0; c < 3; c++) out->m[a][c] = r.m[a][c];
        // PB-U-FX12 (claim ult.vfx.rot-effect-frame): the status' set_joint_rotate turn about x is in the frame the request's offset is made in, and the request's own
        // rotation comes on top of it (DENKO_LINE asked at (0, 0, 10) with rotation (90, 0, 0) stands 10 over the joint, its set matrix the facing frame again)
        const f32 ang = e->pose.target[bone].r[0] * (3.14159265F / 180.0F), cs = cosf(ang), sn = sinf(ang);
        for (int a = 0; a < 3; a++) {
            const f32 y = out->m[1][a], z = out->m[2][a];
            out->m[1][a] = y * cs + z * sn, out->m[2][a] = -y * sn + z * cs;
        }
    }
    return true;
}

// PB-MARIO-B (claim ult.vfx.cape-offset): the cape's flash and wind (game_specials' EFFECT / EFFECT_FOLLOW_FLIP on "top" at (0, 5.5, 9) and (2.5, 5, 9.5)) stand
// 9 units ahead of Mario in the game's frames (pbmb_fx 393 .. 399): their z is forward, the model's own axes, not the x-forward mapping claim ult.eff.top-offset
// fitted on the hit sets. Which rule the game follows for which request is not known; these two keep the scripts' axes.
static bool cape_top(const UvInst *in)
{
    static u32 kf, kl, kr;
    if (!kf) kf = (u32)ult_hash40("mario_supermant_flash"), kl = (u32)ult_hash40("mario_supermant_wind_l"), kr = (u32)ult_hash40("mario_supermant_wind_r");
    return !in->art && (in->key == kf || in->key == kl || in->key == kr) && !SM_ENV_ONCE("SM_ULTFX_OLDCAPE");
}

// PB-NOTES-D (claim ult.vfx.top-frame): which frame a "top" request's offset and axes are in. A script's EFFECT_FOLLOW* (req_follow) is in the joint's own axes like
// every other joint (z along the facing, x across it): DK's down smash puts its two DONKEY_SMASH_LINE columns at z +18 / -15, and the game's frames show them standing at
// his two hands (pbnd dk_ds 533-536). A placed-once EFFECT (req_on_joint), FOOT_EFFECT / LANDING_EFFECT and the status-code requests keep the x-forward frame of claim
// ult.eff.top-offset: Mario's jab burst at x 12.8 shows a fist ahead of him (pbnd m_jab 303-305), DK's forward smash burst at x 22 at his clapped hands (dk_fs 467), his
// down smash dust at x +20 / -13.5 at his hands. (Mario's cape flash keeps its own exception, claim ult.vfx.cape-offset.) SM_PBND_OLDTOP=1: x-forward for every request.
// PB-EFFECTS-RESEARCH (claim ult.vfx.top-own-package): the game's draws settle the conflict with the cape. The set matrices put Mario's cape flash (a placed-once
// EFFECT of his own package at (0, 5.5, 9)) at x - 9 along his facing, and DK's forward smash SYS_ATTACK_IMPACT (ef_common, placed once at (22, 8, 0)) at x - 22:
// a fighter package's placed-once request is in the joint frame like its FOLLOW requests, ef_common's keeps the x-forward rule. SM_PBND_PLACEDSWAP=1: the old split.
// (SM_ULTFX_SWAPAXES=1: the effect axes of a swapped "top" request swapped too, the convention before claim ult.vfx.joint-axes)
static bool ult_vfx_swap_axes(void)
{
    static int v = -1;
    if (v < 0) v = SM_ENV_ONCE("SM_ULTFX_SWAPAXES") != NULL;
    return v != 0;
}
static bool top_swap(const UvInst *in)
{
    if (SM_ENV_ONCE("SM_ULTFX_NOTOPSWAP")) return false;
    if (in->tfr) return in->tfr == 1;
    if (cape_top(in)) return false;
    if (SM_ENV_ONCE("SM_PBND_OLDTOP")) return true;
    if (in->scr && in->own && !in->foot && !SM_ENV_ONCE("SM_PBND_PLACEDSWAP")) return false;
    return !in->scr || !in->follow || in->foot;
}

// An instance's bone matrix: its fighter's bone, or (UV_BONE_ARTJ) a joint of the fighter's motion-follow article through the frontend's hook (claim
// ult.vfx.follow-article-scripts), the fighter's HaveR when the hook can't (ultimatesim, no model yet).
// PB-U-DRAWDIFF (claim ult.vfx.proper-joint-frame): an effect's frame is a rotation even on a mirrored model. A fighter whose model is mirrored when it
// faces left (Mario) has left-handed joint matrices; the game's set matrices on it are right-handed: "top" is the facing's turn alone, (0, 0, 1) (0, 1, 0)
// (-1, 0, 0) facing left (the mirror undone on x), any other joint keeps its x and y and takes z = x cross y (SYS_SMASH_FLASH on three joints of Mario's
// smashes: the game's x and y axes equal ours, its z is ours negated, and its place is the offset through that frame).
// SM_ULTFX_MIRRORFRAME=1: the joint's matrix as it is.
static void uv_proper_frame(Mat43 *m, bool top)
{
    const f32 *a = m->m[0], *b = m->m[1], *c = m->m[2];
    const f32 det = a[0] * (b[1] * c[2] - b[2] * c[1]) - a[1] * (b[0] * c[2] - b[2] * c[0]) + a[2] * (b[0] * c[1] - b[1] * c[0]);
    static int keep = -1;
    if (keep < 0) keep = SM_ENV_ONCE("SM_ULTFX_MIRRORFRAME") != NULL;
    if (!(det < 0.0F) || keep) return;
    f32 *n = m->m[top ? 0 : 2];
    n[0] = -n[0], n[1] = -n[1], n[2] = -n[2];
}

static bool inst_bone0(const UvInst *in, const World *w, Mat43 *out);
static bool inst_bone(const UvInst *in, const World *w, Mat43 *out)
{
    if (!inst_bone0(in, w, out)) return false;
    // (PB-U-FX11, claim ult.vfx.rot-effect-frame: the `rot` joint is the model's placement under another name, its frame is "top"'s: a mirrored model's undone on x. Pikachu's
    // DENKO_ELEC / DENKO_LINE on `rot` facing left, (0, 0, 1) (0, 1, 0) (-1, 0, 0) in the game's set matrices, were z-negated like a hand's and stood on the other side.)
    bool top = in->bone == ULT_BONE_TOP;
    if (!top && w && in->bone >= 0 && in->ent >= 0 && in->ent < w->nentities && w->entities[in->ent].kind == SM_KIND_FIGHTER && w->entities[in->ent].game == SM_GAME_ULTIMATE &&
        !SM_ENV_ONCE("SM_ULTFX_ROTTURNED"))
        top = in->bone == ult_bone_find(ult_char(w, &w->entities[in->ent]), ult_h40("rot")) ||
              // (PB-W-U-LUCAS, claim ult.vfx.trans-effect-frame: `trans`, the joint above `rot`, too: Lucas's PSI Magnet, req_follow on trans at (0, 6.5, 12), stands 12 in front of him
              //  facing left in the game, behind him with the z row undone; sidebyside sp_lucas_magnet 320)
              (in->bone == ult_bone_find(ult_char(w, &w->entities[in->ent]), ult_h40("trans")) && !SM_ENV_ONCE("SM_ULTFX_TRANSTURNED"));
    uv_proper_frame(out, top);
    return true;
}

static bool inst_bone0(const UvInst *in, const World *w, Mat43 *out)
{
    if (in->bone != UV_BONE_ARTJ) return bone_matrix(w, in->ent, in->bone, out);
    const UltVfxArtJointFn s_artj_fn = ult_wmodel_art_joint_fn();
    if (!w || in->ent < 0 || in->ent >= w->nentities) return false;
    const Entity *e = &w->entities[in->ent];
    const UltChar *c = e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_ULTIMATE ? ult_char(w, e) : NULL;
    const char *arts[2];
    if (s_artj_fn && c && c->base.name && ult_wmodel_follow(c->base.name, arts) && s_artj_fn(w, e, arts[0], in->artj, out)) return true;
    if (s_artj_fn && c && c->base.name) {   // (a held article's joint: derive_held_art, PB-E6-INK)
        UltWmodelHeld h[2];
        const u32 nh = ult_wmodel_held(c->base.name, ult_cext(e)->status, h);
        for (u32 q = 0; q < nh; q++)
            if (s_artj_fn(w, e, h[q].article, in->artj, out)) return true;
        UltWmodelScript sa[4];   // (a placed script article's joint: Isabelle's popper and bucket, derive_held_art)
        UltWmodelScriptPlace sp;
        const u32 ns = ult_wmodel_script_articles(w, e, c->base.name, sa);
        for (u32 q = 0; q < ns; q++)
            if (ult_wmodel_script_place(c->base.name, sa[q].article, &sp) && s_artj_fn(w, e, sa[q].article, in->artj, out)) return true;
    }
    const s16 hv = c ? ult_bone_find(c, 0x051a07c0e7ull) : -1;   // (haver)
    return bone_matrix(w, in->ent, hv >= 0 ? hv : (s16)ULT_BONE_TOP, out);
}

// A follower on a joint of its owner's effect-only follow article (Zero Suit Samus's whip, the grapple beams: kFollow fx_only) whose article is not out any more (its
// agent lists no effect script for the owner's motion kind, as derive_follow_art reads it). The game removes the article (remove_exist in the motion's script,
// or the status's end) and its effects with it; ours fell back to the owner's haver / placement and stood there until it ran out: Zero Suit Samus's
// SZERO_PWHIP_FINISH (FLW_POS on the whip's tip at the side special's frame 33) clung to her foot for some 60 ticks into WAIT (playtest 2026-12-19,
// 151953_ultimate_zerosuitsamus-fox note 2). SM_ULTFX_ARTJKEEP=1: kept.
static bool artj_gone(const UvInst *in, const World *w)
{
    if (!w || in->ent < 0 || in->ent >= w->nentities || SM_ENV_ONCE("SM_ULTFX_ARTJKEEP")) return false;
    const Entity *e = &w->entities[in->ent];
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) return false;
    const UltChar *c = ult_char(w, e);
    const UltExt *x = ult_cext(e);
    const char *arts[2];
    if (!c || !c->base.name || !ult_wmodel_follow(c->base.name, arts) || !ult_wmodel_follow_fx_only(c->base.name, arts[0])) return false;
    if (x->motion < 0 || (u32)x->motion >= c->nmotions || gbeam_lasso(w, e)) return false;   // (the air tether's beam is out through its statuses: gbeam_lasso)
    return !follow_art_listed(c, c->motions[x->motion].kind);   // (the article plays no script for the owner's motion: it is not out, derive_follow_art)
}

// Where an instance is on World `w` (its bone's matrix times its offset): false when it can't be placed (the entity is gone).
static bool inst_place0(const UvInst *in, const World *w, Vec3 *p);
// PB-U-PTCL2 (claim ult.vfx.weapon-stretch): two weapons stretch their effect behind them as they leave, by the set matrix of the game's draws (the scale words
// 13 .. 15 and the translation against the weapon's traced place):
// - Fox's blaster bolt: scale z 0.62, 1.25, 1.87, 2.49, 3.00 on its first five ticks and 3 after (0.6225 a tick), the set 2 x that behind the bolt (1.25 .. 6);
// - Thunder's bolt: scale y 0.2 + 0.1 a tick up to 1 on its 8th, the set on the "end" joint 40 x that over the bolt (inst_place0).
// Returns the scale along the effect's z (Fox) or y (Thunder), 1 for any other request. SM_ULTFX_NOSTRETCH=1: 1.
static f32 art_stretch(const UvInst *in, const World *w, int *axis)
{
    *axis = -1;
    if (!in->art || in->ent < 0 || in->ent >= w->nentities || SM_ENV_ONCE("SM_ULTFX_NOSTRETCH")) return 1.0F;
    const Entity *e = &w->entities[in->ent];
    if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE) return 1.0F;
    if (e->art.kind == ULT_WK_FOX_BLASTER_BULLET && in->follow) {
        *axis = 2;
        return ult_vfx_bolt_stretch(in->age);   // (the instance is one tick old on the bolt's first tick in play)
    }
    if (e->art.kind == ULT_WK_FALCO_BLASTER_BULLET && in->follow && !SM_ENV_ONCE("SM_ULTFX_NOFALCOSTRETCH")) {   // (PB-U-PTCL3: Falco's, traced the same way)
        f32 back;
        *axis = 2;
        return ult_vfx_bolt_stretch_falco(in->age, &back);
    }
    if (e->art.kind == ULT_WK_MIIGUNNER_RAPIDSHOT_BULLET && in->follow && !SM_ENV_ONCE("SM_ULTFX_NOMIISTRETCH")) {
        // R7-U-MIIARTS2 (claim ult.vfx.mii-laser-stretch): Laser Blaze's bolt by the blasters' rule (the rate is the bolt's speed / param scale_mul, 11.25 for Fox, Falco and the
        // Gunner alike: Fox 7 -> 0.6225, Falco 4.6 -> 0.4089), up to scale_max: n2_rapidshot_shoot_speed 6 -> 0.533 a tick, 3 from its 6th. No Mii recording: the rate is the rule's
        const f32 sm = ult_vl(w, e, "param_rapidshot_bullet", "scale_mul"), mx = ult_vl(w, e, "param_rapidshot_bullet", "scale_max");
        const f32 vx = ult_cart(e)->speed[0], vy = ult_cart(e)->speed[1];
        f32 k = sm > 0.0F ? sqrtf(vx * vx + vy * vy) / sm * (f32)in->age : 1.0F;
        *axis = 2;
        return k < mx ? k : mx;
    }
    if ((e->art.kind == ULT_WK_PIKACHU_KAMINARI || e->art.kind == ULT_WK_PICHU_KAMINARI) && in->ajoint == 0x0300fc33b1ull && in->follow) {
        *axis = 1;
        return ult_vfx_thunder_stretch(in->orgy, e->posture.pos.y);
    }
    return 1.0F;
}

// ULT-LINKBOMB (claim ult.link.bomb-hold-fx): the game draws the held bomb linked to Link's HaveL, so the effects that follow its top joint (LINK_BOMB_SUMMON,
// LINK_BOMB_AURA) ride the hand, not the item's own place (the trace's item place runs its pull-out animation away from the hand: (0.96, 0, 1.18) in HaveL's frame
// at its first records, (2.2, 0.35, 0.56) by record 35). The game's set matrices of pt_link_bomb_look 356 .. 368 (fxdrawdiff --detail): the origin, the
// request's 0.5 up included, is HaveL x (2.41, 0.404, 0) to 0.008 units on all 13 ticks, and the axes are HaveL's turned half about y, (-x, y, -z). Ours stood
// on the sim's place, 1.6 .. 1.8 units nearer the camera and up to 0.9 off in x / y, its axes the weapon frame. Link's alone (Toon Link's and Young Link's
// sparks follow their fuse joint; no draw log of theirs). SM_ULTFX_BOMBPLACE=1: the sim's place, as before.
static bool held_bomb_frame(const World *w, const Entity *e, f32 ax[3][3], f32 org[3])
{
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_ULTFX_BOMBPLACE") != NULL;
    if (off || e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || e->art.kind != ULT_WK_LINK_BOMB || ult_cart(e)->status != ULT_WS_BOMB_HOLD) return false;
    const Entity *oe = world_entity((World *)w, e->art.spawner);
    if (!oe || oe->kind != SM_KIND_FIGHTER || oe->game != SM_GAME_ULTIMATE) return false;
    const UltChar *oc = ult_char(w, oe);
    const s16 b = oc ? (s16)ult_bone_find(oc, ult_h40("havel")) : (s16)-1;
    Mat43 hm;
    if (b < 0 || !bone_matrix(w, (s32)(oe - w->entities), b, &hm)) return false;
    static const f32 top[3] = { 2.41F, -0.096F, 0.0F };   // (the top joint's place in HaveL's frame: the fit's origin less the request's 0.5 along y)
    for (int c = 0; c < 3; c++) {
        org[c] = hm.m[3][c] + top[0] * hm.m[0][c] + top[1] * hm.m[1][c] + top[2] * hm.m[2][c];
        ax[0][c] = -hm.m[0][c], ax[1][c] = hm.m[1][c], ax[2][c] = -hm.m[2][c];
    }
    return true;
}

static bool inst_place(const UvInst *in, const World *w, Vec3 *p)
{
    if (!inst_place0(in, w, p)) return false;
    if (in->ent >= 0) p->z += in->zoff;   // (PB-U-FXNAT: LAST_EFFECT_SET_OFFSET_TO_CAMERA_FLAT on a followed effect; a placed-once one has it in pos)
    return true;
}
static bool inst_place0(const UvInst *in, const World *w, Vec3 *p)
{
    if (in->ent < 0) {
        *p = in->pos;
        return true;
    }
    // (once the shot is let go (status 1) the ball is the article's own place: the flight; it flies out of the hand)
    const bool flying = in->art && in->hold >= 0 && in->ent >= 0 && in->ent < w->nentities && w->entities[in->ent].kind == SM_KIND_ARTICLE &&
                        w->entities[in->ent].game == SM_GAME_ULTIMATE && ult_cart(&w->entities[in->ent])->status != 0 && w->entities[in->ent].art.kind != ULT_WK_MARIO_PUMP && !SM_ENV_ONCE("SM_ULTFX_NOFLY");
    if (flying) {
        const Entity *e = &w->entities[in->ent];
        if (ult_cart(e)->ended) return false;
        const f32 fx = e->posture.facing < 0 ? -1.0F : (e->posture.facing > 0 ? 1.0F : (f32)in->fx);
        *p = (Vec3){ e->posture.pos.x + envf("SM_ULTFX_FLYX", 0.0F) * fx, e->posture.pos.y + envf("SM_ULTFX_FLYY", 0.0F), e->posture.pos.z };
        return true;
    }
    if (in->art && in->hold >= 0 && in->hold < w->nentities) {   // claim ult.vfx.held-joint: the charge ball follows the owner's gun joint (the held article does not move with it)
        // (PT1230b, claim ult.samus.cshot-store-end: the held ball goes with its weapon. A charge stored by the hold's end removes the weapon; the ball stayed on the arm,
        //  looping at full size until the next shot: the playtest's "charge projectile stuck charging on her arm", pt_samus_cshot_full 470 .. 615)
        const Entity *ae = in->ent < w->nentities ? &w->entities[in->ent] : NULL;
        if (!ae || ae->kind != SM_KIND_ARTICLE || ae->game != SM_GAME_ULTIMATE || ult_cart(ae)->ended) return false;
        Mat43 hm;
        if (bone_matrix(w, in->hold, in->bone, &hm)) {
            *p = mat43_apply(&hm, in->off);
            return true;
        }
    }
    if (in->art) {   // a weapon: its place, the offset along its facing
        if (in->ent >= w->nentities) return false;
        const Entity *e = &w->entities[in->ent];
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || ult_cart(e)->ended) return false;
        f32 hb[3][3], ho[3];
        if (held_bomb_frame(w, e, hb, ho)) {   // (Link's bomb in the hand: the hand's top place and the set frame, the request's offset in it)
            f32 q[3];
            for (int c = 0; c < 3; c++) q[c] = ho[c] + in->off.x * hb[0][c] + in->off.y * hb[1][c] + in->off.z * hb[2][c];
            *p = (Vec3){ q[0], q[1], q[2] };
            return true;
        }
        *p = (Vec3){ e->posture.pos.x + in->off.x * (f32)in->fx, e->posture.pos.y + in->off.y, e->posture.pos.z + in->off.z };
        // R10-U-INKLING2 (claim ult.r10.roller-fx-place): the Roller's own place is its stale spawn place in START and wanders in the walk (ult.inkling.roller-pose), and
        // its model is drawn on her (models.c ult_roller_on_rider); its effects (INKLING_ROLLER_SPLASH_*, on its Neck joint) take the joint where the sim poses it on
        // her, as its hitboxes. Before this the run's ink splash stood in the air where the move began. SM_ULTFX_ROLLERPOS=1: the weapon's place.
        if (e->art.kind == ULT_WK_INKLING_ROLLER && !SM_ENV_ONCE("SM_ULTFX_ROLLERPOS")) {
            const Entity *oe = world_entity((World *)w, e->art.spawner);
            const f32 o[3] = { in->off.x, in->off.y, in->off.z };   // (the request's offset, in the joint's frame as the boxes' offsets: the splash's 5 along the Neck's y)
            f32 jp[3];
            if (oe && oe->kind == SM_KIND_FIGHTER && ult_article_joint_pos_off(w, oe, ULT_INKLING_ARTICLE_ROLLER, in->ajoint ? in->ajoint : 0x042011d653ull /* neck */, o, jp)) {
                p->x = jp[0], p->y = jp[1], p->z = jp[2];
                return true;
            }
        }
        if (in->ajoint && e->art.kind == ULT_WK_KROOL_BACKPACK && !SM_ENV_ONCE("SM_ULTFX_PACKOFS")) {
            // PT1231b ULT-PAUSEFX (the playtest of 2026-12-31, kingkrool 2: "some smoke in up special that's misplaced"; claim ult.krool.pack-smoke): the
            // Propellerpack's effects (KROOL_BUCKPACK's exhaust on its "backpack" joint at (-12, -1.5, -6), KROOL_PROPELLER's blur on "propeller") take their
            // offset in the joint's frame (art_joint_off), as the game's requests do. Before, the offset was in the world's axes (the -12 along his facing)
            // and the propeller had no sampled joint (its blur stood at his feet, 26 under the game's): the exhaust puffed out a pack's width behind him at
            // arm height. SM_ULTFX_PACKOFS=1: as before.
            const f32 o[3] = { in->off.x, in->off.y, in->off.z };
            Vec3 q = e->posture.pos;
            if (art_joint_off(w, e, in->ajoint, o, &q)) {
                *p = q;
                return true;
            }
        }
        if (in->ajoint) art_joint(w, e, in->ajoint, p);
        if ((e->art.kind == ULT_WK_PIKACHU_KAMINARI || e->art.kind == ULT_WK_PICHU_KAMINARI) && in->ajoint == 0x0300fc33b1ull && !SM_ENV_ONCE("SM_ULTFX_NOTHUNDEREND")) {
            // PB-U-PTCL2 (claim ult.vfx.thunder-end-joint): Thunder's bolt asks its effect on its model's "end" joint (the game's request log), which stays at
            // the cloud while the bolt leaves it: the game's set matrix is 8 over the place the bolt was made at for the bolt's first 8 ticks (109.01, the bolt
            // made at 101.01 and falling 4 a tick), then 40 over the bolt. The joint's clip is not read (the bolt's motion has no animation file here): the
            // two lengths are the set matrices'. The effect hung from the bolt's own place, 8 to 40 units low.
            int sa;
            p->y += 40.0F * art_stretch(in, w, &sa);
        }
        if (e->art.kind == ULT_WK_FOX_BLASTER_BULLET && in->follow) {   // (claim ult.vfx.weapon-stretch: the set trails the bolt by twice its z scale)
            int sa;
            p->x -= (e->posture.facing < 0 ? -1.0F : 1.0F) * 2.0F * art_stretch(in, w, &sa);
        }
        if (e->art.kind == ULT_WK_MIIGUNNER_RAPIDSHOT_BULLET && in->follow && !SM_ENV_ONCE("SM_ULTFX_NOMIISTRETCH")) {   // (the Gunner's: as Fox's, twice its z scale back along its flight)
            int sa;
            const f32 k = art_stretch(in, w, &sa), vx = ult_cart(e)->speed[0], vy = ult_cart(e)->speed[1], l = sqrtf(vx * vx + vy * vy);
            if (l > 1e-4F) p->x -= 2.0F * k * vx / l, p->y -= 2.0F * k * vy / l;
        }
        if (e->art.kind == ULT_WK_FALCO_BLASTER_BULLET && in->follow && !SM_ENV_ONCE("SM_ULTFX_NOFALCOSTRETCH")) {   // (Falco's: 3.5 x its z scale)
            f32 back;
            const f32 sk = ult_vfx_bolt_stretch_falco(in->age, &back);
            p->x -= (e->posture.facing < 0 ? -1.0F : 1.0F) * back * sk;
        }
        if (e->art.kind == ULT_WK_PIKACHU_DENGEKI || e->art.kind == ULT_WK_PICHU_DENGEKI) {   // the jolt's ball runs along its model's Sphere node within the motion (ult_article.c; the effect is on that joint)
            f32 node[3];
            const f32 k = e->art.kind == ULT_WK_PICHU_DENGEKI ? 0.69231F : 1.0F;   // (Pichu's jolt is Pikachu's model scaled, as in ult_article.c; claim ult.pichu.jolt)
            if (ult_wpath_at(ult_char(w, e), "dengeki", ult_cart(e)->frame, node)) p->x += (f32)e->posture.facing * node[2] * k, p->y += node[1] * k;
        }
        return true;
    }
    Mat43 m;
    if (!inst_bone(in, w, &m)) return false;
    Vec3 o = in->off;
    const bool swp = in->bone == ULT_BONE_TOP && top_swap(in);
    if (!swp && in->mir == 1) o.x = -o.x;   // (the EF_FLIP_* mirror: in a joint's own frame only; the x-forward frame keeps its sides, as before)
    else if (!swp && in->mir == 2) o.y = -o.y;
    else if (!swp && in->mir == 3) o.z = -o.z;
    // claim ult.eff.top-offset: an effect on the "top" joint takes its offset with x forward (and z toward the camera), not in the model's axes (z forward)
    // (PB-U-FXFIX: z stays the world's, toward the camera, for either facing: Mario's second jab burst asked at z -2.5 is drawn at z -2.26 facing left)
    // (PB-U-DRAWDIFF: for a request without the flag too, now that "top" is the facing's turn alone on a mirrored model as well, claim ult.vfx.proper-joint-frame:
    // SYS_RUN_SMOKE asked at (3, 0, -3) in Mario's down tilt, facing left, is at z -3)
    // (the fighter's facing now: the instance's own copy is set after a placed-once request has been placed)
    const bool fleft = w && in->ent >= 0 && in->ent < w->nentities && w->entities[in->ent].posture.facing < 0;   // (the puppet faces right)
    if (swp) o = (Vec3){ (!SM_ENV_ONCE("SM_ULTFX_MIRRORFRAME") && fleft ? 1.0F : -1.0F) * o.z, o.y, o.x };
    *p = mat43_apply(&m, o);
    return true;
}

// The boomerang's frame (PB-NOTES-E): x the depth axis (models.c article_root), y up, z back along the flight, turned by the spin `sp` about x.
static void boom_axes(f32 fx, f32 sp, f32 ax[3][3])
{
    const f32 cs = cosf(sp), sn = sinf(sp);
    const f32 x[3] = { 0.0F, 0.0F, fx }, y[3] = { 0.0F, 1.0F, 0.0F }, z[3] = { -fx, 0.0F, 0.0F };
    for (int a = 0; a < 3; a++) ax[0][a] = x[a], ax[1][a] = cs * y[a] + sn * z[a], ax[2][a] = -sn * y[a] + cs * z[a];
}

// The instance's effect-space axes in the world (claim ult.vfx.plane-emitters): an effect on a fighter's "top" joint has its x along the facing, y up and z toward the
// camera (the offsets' mapping above); on another joint the joint's own axes; a weapon's: x along its facing. ex / ey / ez are unit vectors, false when unplaced.
static bool inst_axes0(const UvInst *in, const World *w, f32 ax[3][3])
{
    memset(ax, 0, sizeof(f32) * 9);
    ax[0][0] = ax[1][1] = ax[2][2] = 1.0F;
    if (in->ent < 0) return false;
    if (in->art) {
        const f32 fx = in->fx < 0 ? -1.0F : 1.0F;
        ax[0][0] = fx, ax[2][2] = fx;
        {   // (Link's bomb in the hand: the hand's turned frame, claim ult.link.bomb-hold-fx)
            f32 hx[3][3], ho[3];
            const Entity *he = in->ent < w->nentities ? &w->entities[in->ent] : NULL;
            if (he && held_bomb_frame(w, he, hx, ho)) {
                memcpy(ax, hx, sizeof hx);
                ult_vfx_axes_turn(in->rot, ax);
                return true;
            }
        }
        // PB-U-PTCL2 (claim ult.vfx.weapon-frame): a weapon's request has the frame a fighter's "top" request has, the facing's turn: z along the facing, x
        // across. The game's set matrices: SYS_DOWN_SMOKE asked by Thunder Jolt flying left (0, 0, 1) (0, 1, 0) (-1, 0, 0), its smoke leaving along the
        // flight's line; FOX_BLASTER_BULLET's z along the flight. SM_ULTFX_ARTAX=0: x along the facing, as before.
        const Entity *ae = in->ent < w->nentities ? &w->entities[in->ent] : NULL;
        // (Palutena's Autoreticle keeps the world's axes: its PALUTENA_TARGET ring faces the camera on the target in the game's frames, sp_palutena_ground 348 .. 352;
        //  in the weapon's frame it stood edge on, a thin upright line, and its arrows ran up and down the screen: PT1228 Palutena note; claim ult.vfx.reticle-axes)
        const bool world_ax = ae && ae->kind == SM_KIND_ARTICLE && ae->game == SM_GAME_ULTIMATE && ae->art.kind == ULT_WK_PAL_RETICLE && !SM_ENV_ONCE("SM_ULTFX_RETICLE_TURNED");
        if (envf("SM_ULTFX_ARTAX", 1.0F) != 0.0F && !world_ax) ult_vfx_weapon_frame(fx, ax);
        // ULT-INKLING (claim ult.vfx.squid-joint-axes): an effect the squid asks on a joint of its own model takes that joint's frame, as a fighter's joint request does.
        // The Super Jump's INKLING_SUPERJUMP_JET / LINE (EFFECT_FOLLOW on "head", rot z -90) stand along the squid's body in the game's frames, a column of white
        // streaks up from her as she launches (sp_inkling_superjump_fx 336 .. 344); in the weapon's facing frame they lay across the screen, white lines to one side
        // of her all the way up and down (the playtest of 2026-12-31, inkling-fox 2). SM_ULTFX_SQUIDAX_FACING=1: the facing's frame, as before.
        if (ae && ae->kind == SM_KIND_ARTICLE && ae->game == SM_GAME_ULTIMATE && ae->art.kind == ULT_WK_INKLING_SQUID && in->ajoint && !SM_ENV_ONCE("SM_ULTFX_SQUIDAX_FACING"))
            (void)art_joint_axes(w, ae, in->ajoint, fx, ax);
        // ULT-BAYO (claim ult.bayonetta.wickedweave-rot-turn): the Wicked Weave limbs' followers turn with the joint they follow (Rot, Arm2), its rotation rows in the limb's
        // clip, mapped to the world as its place is (art_joint: model z along the facing, y up, x to -z). Bayonetta's forward smash ring (BAYONETTA_WICKEDWEAVE_CIRCLE on
        // Rot, turned (0, 0, -90)) faces the camera as the fist starts and turns edge on, its normal along the punch, as the fist goes through it, and the streaks
        // (_LINE) run along the punch: the game's frames of sp_bayonetta_smash 339 .. 371. In the weapon's frame alone the ring stayed face on and the streaks stood
        // upright (playtest 2026-12-31 bayonetta-fox notes at 8492 and 11932). SM_ULTFX_NOWWROT=1: as before.
        if (ae && ae->kind == SM_KIND_ARTICLE && ae->game == SM_GAME_ULTIMATE && (ae->art.kind == ULT_WK_BAYO_WWARM || ae->art.kind == ULT_WK_BAYO_WWLEG) && in->follow &&
            in->ajoint && !SM_ENV_ONCE("SM_ULTFX_NOWWROT")) {
            const char *module, *agent;
            f32 t[12];
            const UltChar *ac = ult_char(w, ae);
            if (ult_article_agent((World *)w, ae, &module, &agent) && ac) {
                const size_t ml = strlen(module);
                if (!strncmp(agent, module, ml) && agent[ml] == '_' && ult_wpath_get(ac, ult_hash40(agent + ml + 1), in->ajoint, art_motion(ae), ult_cart(ae)->frame, t))
                    for (int r = 0; r < 3; r++) {
                        const f32 v[3] = { t[3 + r], t[6 + r], t[9 + r] };   // (the joint's axis r: column r of the rows)
                        ax[r][0] = fx * v[2], ax[r][1] = v[1], ax[r][2] = -fx * v[0];
                    }
            }
        }
        if (ae && ae->kind == SM_KIND_ARTICLE && ae->game == SM_GAME_ULTIMATE && !SM_ENV_ONCE("SM_ULTFX_NOMIIPITCH") &&
            (ae->art.kind == ULT_WK_MIIGUNNER_RAPIDSHOT_BULLET || (ae->art.kind == ULT_WK_MIIGUNNER_FLAMEPILLAR && ult_cart(ae)->status == 1) ||
             ae->art.kind == ULT_WK_ROCKMAN_HARDKNUCKLE)) {
            // (PT1231b, claim ult.rockman.hardknuckle-turn: the Hard Knuckle's ROCKMAN_HARDKNUCKLE streaks run up along its fall, as the game's sp_rockman_r6_dair 410;
            //  they lay across it, the playtest of 2026-12-31 megaman-fox note 2)
            // R7-U-MIIARTS2 (claim ult.vfx.mii-weapon-pitch): the Gunner's bolt (Laser Blaze and the back / up throws' shots) and Flame Pillar's shot turn their effects with
            // their flight: the weapon's frame turned about the camera axis from the facing to the speed (the throws' bolt along its 34 / 90 degrees, the fireball 15 / 43
            // down). Unturned they lay along the facing. No Mii recording: the turn is the flight's, as the bolts of Fox and Falco lie along theirs
            const f32 vx = ult_cart(ae)->speed[0], vy = ult_cart(ae)->speed[1];
            if (vx * vx + vy * vy > 1e-6F) {
                const f32 th = atan2f(vy, fx * vx) * fx, c = cosf(th), sn = sinf(th);
                for (int r = 0; r < 3; r++) {
                    const f32 x0 = ax[r][0], y0 = ax[r][1];
                    ax[r][0] = c * x0 - sn * y0, ax[r][1] = sn * x0 + c * y0;
                }
            }
        }
        if (ae && ae->kind == SM_KIND_ARTICLE && ae->game == SM_GAME_ULTIMATE) {
            const s32 k = ae->art.kind;
            if (k == ULT_WK_LINK_BOOMERANG || k == ULT_WK_TOONLINK_BOOMERANG || k == ULT_WK_YOUNGLINK_BOOMERANG) {
                // PB-NOTES-E (claim ult.link.bomb-boomerang-fx): the boomerang's sets follow its "all" joint, so they turn with the model: the model's x is the
                // depth axis (models.c article_root), its y up, its z back along the flight, turned by its spin (ult_wmodel_spin). Their rings and afterimage lie
                // in the model's y-z plane: circles facing the camera, as the game's frames (pbne 488 .. 494), not edge on.
                boom_axes(fx, ult_wmodel_spin(w, ae, (f32)w->tick), ax);
            }
        }
        ult_vfx_axes_turn(in->rot, ax);   // (round 31b: the request's own rotation)
        {   // (claim ult.vfx.weapon-stretch: the set's own scale along one of its axes)
            int sa;
            const f32 sk = art_stretch(in, w, &sa);
            if (sa >= 0)
                for (int a = 0; a < 3; a++) ax[sa][a] *= sk;
            // (the bolt's set matrix, flying left: (0, 0, 1) (0, -1, 0) (1, 0, 0): its z runs back along the flight, a half turn about x of the weapon's frame)
            if (sa == 2 && ae && (ae->art.kind == ULT_WK_FOX_BLASTER_BULLET || ae->art.kind == ULT_WK_FALCO_BLASTER_BULLET || ae->art.kind == ULT_WK_MIIGUNNER_RAPIDSHOT_BULLET))
                for (int a = 0; a < 3; a++) ax[1][a] = -ax[1][a], ax[2][a] = -ax[2][a];
            // PB-U-PTCL3 (claim ult.vfx.wolf-bolt): Wolf's bolt has the same half turn and no stretch (its set matrix flying left: (0, 0, 1) (0, -1, 0) (1, 0, 0),
            // scale 1): its lightning model trails back along the flight and its emitters' own offsets (0x770) lead the bolt by 4 units (the set matrix of impact1_1 at
            // 10.0 / 7.4 / 4.8 where the bolt's traced place is 14.0 / 11.4 / 8.8); unturned the model ran ahead and the offsets behind. SM_ULTFX_NOWOLFBOLT=1: as before.
            if (ae && ae->kind == SM_KIND_ARTICLE && ae->game == SM_GAME_ULTIMATE && ae->art.kind == ULT_WK_WOLF_BLASTER_BULLET && in->follow && !SM_ENV_ONCE("SM_ULTFX_NOWOLFBOLT"))
                for (int a = 0; a < 3; a++) ax[1][a] = -ax[1][a], ax[2][a] = -ax[2][a];
        }
        return true;
    }
    if (in->wax) {   // (the world's axes, the request's own turn: claim ult.vfx.flyroll-aura-turn)
        ult_vfx_axes_turn(in->rot, ax);
        return true;
    }
    Mat43 m;
    if (!inst_bone(in, w, &m)) return false;
    const f32 *r[3] = { m.m[0], m.m[1], m.m[2] };
    f32 v[3][3];
    // (PB-U-FXFIX, claim ult.vfx.effect-frame-flag: the flag moves the offset only. The effect's axes are the joint's for either value: the jab's attack line,
    // asked with the flag clear, has the same set matrix axes as the forward smash's flame, asked with it set.)
    // PB-U-DRAWDIFF (claim ult.vfx.joint-axes): and for a request that carries no flag at all (FOOT_EFFECT / LANDING_EFFECT, the status code's req_on_joint): the
    // set matrix of every "top" request in the game's draws is the joint's frame, (0, 0, 1) (0, 1, 0) (-1, 0, 0) facing left, whatever frame its offset is in
    // (SYS_RUN_SMOKE asked at (-6, 0, 0) is placed 6 units behind Fox and its smoke leaves along the joint's -z; with the frame swapped it left toward the camera).
    // The swap is the offset's alone (inst_place0). SM_ULTFX_SWAPAXES=1: the axes swapped with it, as before.
    const bool swp0 = in->bone == ULT_BONE_TOP && top_swap(in) && !in->tfr;
    const bool swp = swp0 && ult_vfx_swap_axes();
    if (swp) {
        for (int a = 0; a < 3; a++) v[0][a] = r[2][a], v[1][a] = r[1][a], v[2][a] = -r[0][a];
    } else {
        for (int c = 0; c < 3; c++)
            for (int a = 0; a < 3; a++) v[c][a] = r[c][a];
    }
    // (with the flag clear the axes are not flipped at all: the jab's attack line)
    const bool mirr = !swp0 && in->tfr != 1 && in->mir >= 1 && in->mir <= 3;
    if (mirr)
        for (int a = 0; a < 3; a++) v[in->mir - 1][a] = -v[in->mir - 1][a];   // (PB-NOTES-D: the EF_FLIP_* mirror; a left-handed frame)
    for (int c = 0; c < 3; c++) {
        f32 l = sqrtf(v[c][0] * v[c][0] + v[c][1] * v[c][1] + v[c][2] * v[c][2]);
        if (l < 1e-6F) return false;
        for (int a = 0; a < 3; a++) ax[c][a] = v[c][a] / l;
    }
    ult_vfx_axes_turn(in->rot, ax);   // (round 31b: the request's own rotation, claim ult.vfx.request-rotation)
    // PB-U-FXFIX (claim ult.vfx.flip-proper): the game's EF_FLIP_YZ frame is a rotation, not a mirror: the x-mirrored frame with its y turned over as well
    // (Mario's up smash arc, asked facing left at (-30, -100, -80), and his forward smash's attack line: the set matrices of the game's draws).
    if (mirr && in->mir == 1 && !SM_ENV_ONCE("SM_ULTFX_OLDFLIP"))
        for (int a = 0; a < 3; a++) ax[1][a] = -ax[1][a];
    // PT-U-MISC1 (claim ult.vfx.flip-zx): EF_FLIP_ZX by the same rule, the y-mirrored frame with its y turned over: the joint's own frame. Peach's up smash
    // ribbon (PEACH_SMASH_RIBBON_L, EFFECT_FOLLOW_FLIP ... EF_FLIP_ZX) spirals up round her facing left in the game's frames; mirrored, it was drawn under the
    // floor (fxs_peach_usmash_flip 356 .. 364). SM_ULTFX_OLDFLIP=1: the mirror.
    if (mirr && in->mir == 2 && !SM_ENV_ONCE("SM_ULTFX_OLDFLIP"))
        for (int a = 0; a < 3; a++) ax[1][a] = -ax[1][a];
    return true;
}
// PT1219 (claim ult.vfx.negative-size): a request made at a negative size scales the effect's whole frame by it. Sonic's run trace asks facing left
// EFFECT_FOLLOW_arg11 (rot 180, 0, 0, size -1): the half turn about x and the -1 together are a mirror in x, its swoosh models upright behind him; with the
// size taken as 1 they were upside down, under the floor (the playtest's sonic-fox 3: no trail at his feet running left). SM_ULTFX_NONEGSIZE=1: as before.
static bool inst_axes(const UvInst *in, const World *w, f32 ax[3][3])
{
    if (!inst_axes0(in, w, ax)) return false;
    if (in->neg)
        for (int c = 0; c < 3; c++)
            for (int a = 0; a < 3; a++) ax[c][a] = -ax[c][a];
    return true;
}
static f32 s_ax[3][3];   // the axes of the instance being drawn (uv_draw sets them), s_ax_ok: placed
static bool s_ax_ok;

// ultimatesim --fx-out (tools/ult_fxcmp.py compares it with the probe's fx log): one JSON line per effect this adapter starts or stops, at
// the tick of its event, whatever started it (a script command, a hit, a landing ...). `name` "" when the set is not found.
// (ofs: a hit set's random place offset, logged as "ofs" so a comparison can take the contact itself, pos - ofs; NULL: none)
// (roll: the rotation's z is the hit's roll, a random draw (claim ult.vfx.hit-rotz-roll): the fx sweep compares it by its range, as the place's offset)
// (rr: a placed EFFECT's six random ranges, offset x y z and angle x y z (claim ult.vfx.effect-frame-flag): the instance draws within them from its seed, the game from its
// effect RNG; the row keeps the request's own numbers and "rr" so the sweep compares the game's place and turn by the range)
static const f32 *s_line_rr;
static void life_line_roll(UltVfx *u, const SimEvent *ev, const char *op, const char *src, const char *name, u64 hash, u64 joint, const f32 pos[3], const f32 rot[3], f32 size, const f32 *ofs,
                           bool roll)
{
    if (!u->life) return;
    fprintf(u->life, "{\"t\":%u,\"ent\":%d,\"op\":\"%s\",\"src\":\"%s\",\"hash\":\"0x%010llx\",\"name\":\"%s\",\"joint\":\"0x%010llx\",\"pos\":[%.4f,%.4f,%.4f],\"rot\":[%.2f,%.2f,%.2f],\"size\":%.4f",
            ev->tick, ev->entity, op, src, (unsigned long long)hash, name, (unsigned long long)joint, (double)pos[0], (double)pos[1], (double)pos[2],
            (double)rot[0], (double)rot[1], (double)rot[2], (double)size);
    if (ofs) fprintf(u->life, ",\"ofs\":[%.4f,%.4f,%.4f]", (double)ofs[0], (double)ofs[1], (double)ofs[2]);
    if (roll) fprintf(u->life, ",\"roll\":1");
    if (s_line_rr) fprintf(u->life, ",\"rr\":[%.4f,%.4f,%.4f,%.4f,%.4f,%.4f]", (double)s_line_rr[0], (double)s_line_rr[1], (double)s_line_rr[2], (double)s_line_rr[3],
                           (double)s_line_rr[4], (double)s_line_rr[5]);
    fprintf(u->life, "}\n");
}

static void life_line_ofs(UltVfx *u, const SimEvent *ev, const char *op, const char *src, const char *name, u64 hash, u64 joint, const f32 pos[3], const f32 rot[3], f32 size, const f32 *ofs)
{
    life_line_roll(u, ev, op, src, name, hash, joint, pos, rot, size, ofs, false);
}

static void life_line(UltVfx *u, const SimEvent *ev, const char *op, const char *src, const char *name, u64 hash, u64 joint, const f32 pos[3], const f32 rot[3], f32 size)
{
    life_line_ofs(u, ev, op, src, name, hash, joint, pos, rot, size, NULL);
}

// claim ult.vfx.krool-guard-mark: the fighter's hit-effect callback (main 0x6c1590) asks, before anything else, whether the victim is K. Rool (fighter kind 0x45)
// with FIGHTER_KROOL_INSTANCE_WORK_ID_FLAG_WAIST_HIT_FRONT (0x200000E5) set: a hit his belly took asks SYS_GUARD_MARK alone (no hit set, no sweat) at the
// contact's x / y and z 1.5, unrotated, at INSTANCE_WORK_ID_FLOAT 0x4E (param_waist guard_mark_effect_scale, set at the start: ult_krool_waist.c).
// Ours reads WAIST_HIT (0x200000E4): it is raised with WAIST_HIT_FRONT by the pair filter and stays up to the next frame, where the damage handler has
// already dropped WAIST_HIT_FRONT by the time the effects run.
static bool ult_vfx_krool_guard_mark(UltVfx *u, const World *w, const SimEvent *ev, u32 age)
{
    if (!w || ev->entity < 0 || ev->entity >= (s32)w->nentities) return false;
    const Entity *v = &w->entities[ev->entity];
    if (!ult_krool_is(w, v)) return false;
    bool hit = false;
    if (!ult_wk_get_flag(ult_cext(v), 0x200000E4u, &hit) || !hit) return false;
    f32 scale = 1.0F;
    (void)ult_wk_get_float(ult_cext(v), 0x4Eu, &scale);
    const f32 at[3] = { fbits(ev->args[1]), fbits(ev->args[2]), 1.5F }, z[3] = { 0.0F, 0.0F, 0.0F };
    const s32 pk = pkg_find(u, "common");
    const s32 h = pk >= 0 ? ult_eff_find(u->pkg[pk].eff, ult_hash40("sys_guard_mark")) : -1;
    life_line(u, ev, "start", "hit", "sys_guard_mark", ult_hash40("sys_guard_mark"), 0, at, z, scale);
    UvInst *mk = h >= 0 ? inst_start(u, pk, h) : NULL;
    if (mk) {
        mk->pos = (Vec3){ at[0], at[1], at[2] };
        mk->scale = u->unit * scale;
        mk->age = age > VFX_MAX_CATCHUP ? VFX_MAX_CATCHUP : age;
    }
    return true;
}

// claim ult.vfx.invincible-hit-mark: a contact on an invincible body (the whole body or its timed invincibility: ult_body_status 1, the contact the sim
// ignores, claim ult.hit.invincible-connect) asks no hit set and no sweat: the object's virtual at the slot after the hit-effect callback (main 0x3fd2b0,
// BattleObject's, not overridden by the fighter: vtable 0x4f86a10 beside 0x6c1590 at 0x4f86a00) requests SYS_GUARD_MARK at the contact itself (no random
// offset), unrotated, size 1.0. Fx sweep ridley/db 3191 and gaogaen/nb_air 3484: Mario in his getup's invincibility, the game's mark at our contact to 1e-4.
// Its sound, se_common_hit_nodamage, is the sim's (ult_sound_hit_nodamage).
static bool ult_vfx_invincible_mark(UltVfx *u, const World *w, const SimEvent *ev, u32 age)
{
    if (!w || ev->entity < 0 || ev->entity >= (s32)w->nentities) return false;
    const Entity *v = &w->entities[ev->entity];
    if (v->kind != SM_KIND_FIGHTER || v->game != SM_GAME_ULTIMATE || ult_body_status(v) != 1) return false;
    const f32 at[3] = { fbits(ev->args[1]), fbits(ev->args[2]), fbits(ev->args[3]) }, z[3] = { 0.0F, 0.0F, 0.0F };
    const s32 pk = pkg_find(u, "common");
    const s32 h = pk >= 0 ? ult_eff_find(u->pkg[pk].eff, ult_hash40("sys_guard_mark")) : -1;
    life_line(u, ev, "start", "hit", "sys_guard_mark", ult_hash40("sys_guard_mark"), 0, at, z, 1.0F);
    UvInst *mk = h >= 0 ? inst_start(u, pk, h) : NULL;
    if (mk) {
        mk->pos = (Vec3){ at[0], at[1], at[2] };
        mk->scale = u->unit;
        mk->age = age > VFX_MAX_CATCHUP ? VFX_MAX_CATCHUP : age;
    }
    return true;
}

// A SYS_HIT_SWEAT row (claim ult.vfx.hit-sweat): its random offset is the spark's, so the row carries it and the offset's kind ("rk", ult_vfx_hit_rand_kind:
// 0 none, 1 the 2-unit box, 2 rush's 7) for the fx sweep's place test
static void sweat_line(UltVfx *u, const SimEvent *ev, const char *op, const f32 pos[3], const f32 rot[3], const f32 ofs[3])
{
    if (!u->life) return;
    fprintf(u->life, "{\"t\":%u,\"ent\":%d,\"op\":\"%s\",\"src\":\"hit\",\"hash\":\"0x%010llx\",\"name\":\"sys_hit_sweat\",\"joint\":\"0x0000000000\",\"pos\":[%.4f,%.4f,%.4f],"
            "\"rot\":[%.2f,%.2f,%.2f],\"size\":1.0000,\"ofs\":[%.4f,%.4f,%.4f],\"rk\":%d}\n", ev->tick, ev->entity, op, (unsigned long long)ult_hash40("sys_hit_sweat"),
            (double)pos[0], (double)pos[1], (double)pos[2], (double)rot[0], (double)rot[1], (double)rot[2], (double)ofs[0], (double)ofs[1], (double)ofs[2],
            ev->nargs >= 9 ? ult_vfx_hit_rand_kind(ev->args[7]) : 1);
}

void ult_vfx_set_life_log(UltVfx *u, FILE *f)
{
    if (u) u->life = f;
}

// The status code's requests (UF_FXREQ) and the adapter's own copies of the same effect (status_fx's hand-made effects of the common status code, the weapon
// table's) are one effect: a request whose effect already started on its entity within the last 3 frames is dropped (keep < 0); a hand-made start ends a
// request's instance of the same effect started within 3 frames (keep: the new instance). True when a duplicate was found.
// An instance's key (the low word of its effect's hash) against a kill's / set's operand: a hash40 (its high byte, the name's length, is never 0) or a
// handle the status code kept (high byte 0), the low 31 bits of the hash (ult_lua_fx.c fx_handle_of, claim ult.lua.fx-handle-positive).
static bool fxreq_key_is(u32 key, u64 op)
{
    if (op >> 32) return key == (u32)op;
    const u32 k = key & 0x7FFFFFFFu;
    return (k ? k : 1u) == (u32)op;
}

static bool fxreq_dup(UltVfx *u, s32 ent, u32 key, u32 keep)
{
    bool hit = false;
    for (u32 i = 0; i < UV_INST; i++) {
        UvInst *in = &u->inst[i];
        if (!in->used || i == keep || in->req_ent != ent || in->key != key || in->age > 3) continue;
        if (keep == ~0u && !in->fxreq) hit = true;
        if (keep != ~0u && in->fxreq) in->used = false, hit = true;
    }
    return hit;
}

// A house copy (status_fx's hand-made stand-in for the common status code) and an effect script's start of the same set on the same entity in the same
// tick are one effect, and the script's is the one the game runs (PB-W-UFX-SMOKE: the knockdown's SYS_DOWN_SMOKE, asked by the DOWN motion's script and by a
// hand-made copy, doubled on 415 fighter-moves of the fx sweep). A script start ends such a copy; a copy finding the script's start is dropped (true).
static bool script_hand_dup(UltVfx *u, s32 ent, u32 key, bool hand, bool script)
{
    bool hit = false;
    if (!hand && !script) return false;
    for (u32 i = 0; i < UV_INST; i++) {
        UvInst *in = &u->inst[i];
        if (!in->used || !in->fresh || in->req_ent != ent || in->key != key) continue;
        if (hand && in->script) hit = true;
        if (script && in->hand) in->used = false;
    }
    return hit;
}

// A fighter's colour blend at world tick t (zero when off): the fade from `from` to `to` over `frames` frames from its tick.
static void col_now(const struct UvCol *cl, u32 t, f32 out[4])
{
    if (!cl->on) {
        out[0] = out[1] = out[2] = out[3] = 0.0F;
        return;
    }
    f32 k = cl->frames && t < cl->tick + cl->frames ? (f32)(t - cl->tick) / (f32)cl->frames : 1.0F;
    if (t < cl->tick) k = 0.0F;
    for (int c = 0; c < 4; c++) out[c] = cl->from[c] + (cl->to[c] - cl->from[c]) * k;
}

// The colour overlay (VfxGame.overlay) of fighter `ent` on the display World: the flash mixes the model's colour toward its rgb by its alpha; the burn colour is
// added, lit from above, scaled by its alpha (claim ult.vfx.flash: our reading of ColorBlendModule's two colours; the game's shader terms are not read). Both end
// with the status they were set in.
static bool uv_overlay(void *self, const World *w, s32 ent, VfxOverlay *out)
{
    UltVfx *u = self;
    if (!w || ent < 0 || ent >= 32 || ent >= w->nentities || SM_ENV_ONCE("SM_ULTFX_NOFLASH")) return false;
    const Entity *e = &w->entities[ent];
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) return false;
    bool any = false;
    memset(out, 0, sizeof *out);
    // PB-W-UFX-TINT (claim ult.vfx.elem-body-colour): the blend is in linear light (the colours are linear values, above 1 allowed: the electric hit's
    // FLASH 0.8, 0.8, 2 and BURN_COLOR 4, 1.6, 8) and the burn colour is a flat add (the fighter program's per-vertex multiply / add, in_attr0 / in_attr1
    // of 0139f32c, take no light). The mix in the encoded colour made the hits' dark FLASH (0, 0, 0.1, 0.8) a black body; the game's is a darker one.
    // SM_ULTFX_FLASHENC=1: the old encoded mix and lit add (x 0.5). SM_ULTFX_BURNK: the burn add's scale (fitted on sp_pikachu_ground 401 .. 419).
    static int linear = -1;
    static f32 burn_k = -1.0F;
    if (linear < 0) linear = SM_ENV_ONCE("SM_ULTFX_FLASHENC") == NULL;
    static f32 burn_p = -1.0F;
    static f32 flash_s = -1.0F;
    if (burn_k < 0.0F) burn_k = linear ? envf("SM_ULTFX_BURNK", 0.75F) : 0.5F, burn_p = envf("SM_ULTFX_BURNP", 3.0F), flash_s = envf("SM_ULTFX_FLASHS", 0.6F);
    for (int k = 0; k < 2; k++) {
        struct UvCol *cl = &u->col[ent][k];
        if (cl->on && cl->status >= 0 && ult_cext(e)->status != cl->status) cl->on = 0;
        f32 c[4];
        col_now(cl, w->tick, c);
        if (!cl->on || c[3] <= 0.0F) continue;
        any = true;
        if (k == 0) {
            for (int q = 0; q < 3; q++) out->col[q] = linear ? (c[q] < 0.0F ? 0.0F : c[q]) : c[q] > 1.0F ? 1.0F : c[q] < 0.0F ? 0.0F : c[q];
            // ENTRY-FX (claim ult.vfx.flash-depth-influence): flash_s stands for the camera's depth influence on the blend at a match's distance; a script that
            // turns the influence off (ColorBlendModule::set_disable_camera_depth_influence(true): 138 calls in 25 fighters' scripts, 40 of them their entrances) gets the blend's own alpha.
            // Palutena's and Ken's entrances (FLASH 0, 0, 0.039, 0.9 / 0.176 grey, 1) are silhouettes in the game's first frames; at 0.6 they stood lit
            // (2026-12-28 playtest, palutena 1, ken 1). SM_ULTFX_NOCOLDEPTH=1: flash_s always, as before.
            struct UvColDepth *cd = &u->coldepth[ent];
            if (cd->off && ult_cext(e)->status != cd->status) cd->off = 0;
            const bool full = cd->off && !SM_ENV_ONCE("SM_ULTFX_NOCOLDEPTH");
            out->col[3] = (c[3] > 1.0F ? 1.0F : c[3]) * (linear && !full ? flash_s : 1.0F);
        } else {
            for (int q = 0; q < 3; q++) out->add[q] = (c[q] > 0.0F ? c[q] : 0.0F) * (c[3] > 1.0F ? 1.0F : c[3]) * burn_k;
        }
    }
    out->linear = linear ? burn_p : 0.0F;   // (the rim exponent of the burn add)
    if (!linear) out->dir.y = 1.0F;
    return any;
}

// The audit's owner of an effect request (ult_audit.h): the fighter's folder name (a weapon's owner's) and its motion kind (a weapon: its kind as a status context).
static void aud_who(const World *w, s32 ent, const char **f, u64 *ctx)
{
    *f = "", *ctx = 0;
    if (!w || ent < 0 || ent >= w->nentities) return;
    const Entity *e = &w->entities[ent];
    if (e->game != SM_GAME_ULTIMATE) return;
    if (e->kind == SM_KIND_ARTICLE) {
        const Entity *o = world_entity((World *)w, e->art.spawner);
        if (o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_ULTIMATE) *f = ult_char(w, o)->base.name;
        *ctx = UA_CTX_STATUS | (u64)(u32)e->art.kind << 16;
        return;
    }
    if (e->kind != SM_KIND_FIGHTER) return;
    const UltChar *c = ult_char(w, e);
    const UltExt *x = ult_cext(e);
    *f = c->base.name;
    *ctx = x->motion >= 0 && (u32)x->motion < c->nmotions ? c->motions[x->motion].kind : UA_CTX_STATUS | (u64)(u32)x->status;
}

static const char *aud_site(u32 flags) { return flags & UF_ART ? "vfx:article" : flags & UF_SCRIPT ? "vfx:script" : "vfx:status"; }

// PT1230b ULT-SEPH (claim ult.vfx.screen-fill): one entry of the screen fills' log (UltVfx.scr), the oldest dropped when it is full. The FxInst keeps its index so a
// rolled-back request leaves the log (uv_cancel).
static struct UvScr *scr_add(UltVfx *u, FxInst *fi, u8 op, u32 tick)
{
    s32 at = -1;
    for (u32 k = 0; k < UV_SCR && at < 0; k++)
        if (!u->scr[k].used) at = (s32)k;
    if (at < 0) {
        at = 0;
        for (u32 k = 1; k < UV_SCR; k++)
            if (u->scr[k].seq < u->scr[at].seq) at = (s32)k;
    }
    struct UvScr *sr = &u->scr[at];
    memset(sr, 0, sizeof *sr);
    sr->used = 1, sr->op = op, sr->tick = tick, sr->seq = ++u->scr_seq;
    if (fi) fi->user = UV_SCR_USER + (u32)at + 1u;
    return sr;
}

// remove_screen(kind, frames): the kind's script stops and every slot it filled fades out over the frames
static void scr_remove(UltVfx *u, FxInst *fi, u64 id, u32 tick, f32 frames)
{
    for (u32 k = 0; k < sizeof u->com / sizeof u->com[0]; k++)
        if (u->com[k].on && u->com[k].scr && u->com[k].id == id) u->com[k].on = 0;
    struct UvScr *sr = scr_add(u, fi, SCR_REMOVE, tick);
    sr->id = id, sr->fade = (u16)(frames > 0.0F ? (frames < 600.0F ? frames : 600.0F) : 0.0F);
}

static bool up_scope(const UvPkg *p, const UvInst *in);   // (ult_vfx_ptcl.inc)
static bool up_set_endless(const UltEff *e, s32 si);
static u32 up_set_tail(const UltEff *e, s32 si);
static void spawn_script(UltVfx *u, FxInst *fi, const SimEvent *ev, const World *w, u32 age)
{
    u32 kind = ev->args[0] & 0xFF, flags = ev->args[0] >> 8;
    s32 ent = ev->entity;
    const bool art = (flags & UF_ART) != 0;   // a weapon's effect (derive_art): the entity is an article
    if (ent < 0 || ent >= (art ? SM_MAX_ENTITIES : 32)) return;
    const bool pup = pup_ent(w, ent);   // the puppet (ult_vfx_puppet: no World; its fighter's own script commands only)
    if (!w && (!pup || art)) return;
    if (kind == UC_TRAIL_ON || kind == UC_TRAIL_OFF) {
        if (!art) pbnd_trail_spawn(u, ev, w, kind);
        return;
    }
    if (kind == UC_QUAKE) {   // (claims ult.vfx.script-quake, ult.vfx.quake-curves: every kind plays its curve; uv_camera_shake)
        if (ev->tick > 0) quake_request(u, ev->args[1], false, ev->tick, art ? -1 : ent, w);
        return;
    }
    if (kind == UC_QUAKE_STOP) {
        quake_request(u, ev->args[1], true, ev->tick, art ? -1 : ent, w);
        return;
    }
    if (kind == UC_MCAM) {   // (ult_vfx_mcam.inc)
        if (!art) mcam_request(u, (u64)ev->args[2] << 32 | ev->args[1], ev->tick, ent, w);
        return;
    }
    if (kind == UC_SCREEN) {   // (PT1230b ULT-SEPH: a screen kind asked or removed by an effect script, as the status code's UFX_REQ_SCREEN / UFX_REMOVE_SCREEN)
        if (pup || !w) return;
        s32 fe = ent;   // (an article's script: its owner fighter's, as Sephiroth's fire's effect_burstl asks edge_fire3_screen2 on frame 6)
        if (art) fe = w->entities[ent].link.owner >= 0 ? (s32)(w->entities[ent].link.owner & 0xFF) : -1;
        if (fe < 0 || fe >= 32 || fe >= w->nentities || w->entities[fe].kind != SM_KIND_FIGHTER) return;
        ent = fe;
        const u64 id = (u64)(ev->args[2] & 0xFF) << 32 | ev->args[1];
        const f32 z[3] = { 0, 0, 0 };
        life_line(u, ev, ev->args[3] ? "remove_screen" : "req_screen", "script", "", id, 0, z, z, (f32)ev->args[4]);
        if (!ev->args[3]) { (void)scr_start(u, w, &w->entities[ent], ent, id, ev->tick); return; }
        scr_remove(u, fi, id, ev->tick, (f32)ev->args[4]);
        return;
    }
    if (kind == UC_FILL || kind == UC_FILL_OFF || kind == UC_BG_HIDE) {   // (PT1230b: a screen kind's fills and the background's hiding, the log ult_vfx_screen reads)
        struct UvScr *sr = scr_add(u, fi, kind == UC_FILL ? SCR_FILL : kind == UC_FILL_OFF ? SCR_CANCEL : SCR_HIDE, ev->tick);
        sr->slot = (u8)(ev->args[1] & 3u), sr->fade = (u16)(ev->args[2] > 600u ? 600u : ev->args[2]);
        sr->id = (u64)ev->args[14] << 32 | ev->args[13];
        if (kind == UC_FILL) {
            sr->layer = ev->args[11] == 1u ? 1 : 0;
            for (u32 q = 0; q < 8; q++) sr->v[q] = fbits(ev->args[3 + q]);
        } else if (kind == UC_BG_HIDE) sr->v[0] = (f32)(ev->args[1] & 1u);
        const f32 lc[3] = { sr->v[0], sr->v[1], sr->v[2] }, lp[3] = { (f32)sr->slot, (f32)sr->fade, (f32)sr->layer };
        life_line(u, ev, kind == UC_FILL ? "fill_screen" : kind == UC_FILL_OFF ? "cancel_fill_screen" : "bg_hide", "screen", "", sr->id, 0, lp, lc, sr->v[6]);
        return;
    }
    // (PB-W-UFX-ENDS, claim ult.vfx.no-landing-effect: a LANDING_EFFECT of a status whose code disabled them, LANDING_DAMAGE_LIGHT's. SM_ULTFX_LANDALWAYS=1: kept)
    if ((flags & UF_LAND) && !art && w && ent < w->nentities && u->noland[ent].on && ult_cext(&w->entities[ent])->status == u->noland[ent].status && !SM_ENV_ONCE("SM_ULTFX_LANDALWAYS")) return;
    if (kind == UC_LASTOP) {   // PB-U-FXNAT (claim ult.lua.fx-last-ops): the natives and macros that adjust the request just made, and the post-effect lines
        const u32 sub = ev->args[4];
        const s32 li = ent < 32 ? u->last[ent] : -1;
        UvInst *in = li >= 0 && u->inst[li].used ? &u->inst[li] : NULL;
        const f32 v = fbits(ev->args[5]);
        const char *nm = in ? u->pkg[in->pkg].eff->h[in->handle].name : "";
        const u64 hh = (u64)(ev->args[2] & 0xFF) << 32 | ev->args[1];
        const f32 z[3] = { 0, 0, 0 }, pz[3] = { 0, 0, sub == LO_ZOFF ? v : 0.0F };
        if (sub == LO_SYNC || sub == LO_NOROFF || sub == LO_ZOFF) {
            if (!in) return;
            if (sub == LO_SYNC) in->sync = 1;
            else if (sub == LO_NOROFF) in->noroff = 1;
            else if (in->ent < 0) in->pos.z += v;
            else in->zoff = v;
            life_line(u, ev, sub == LO_SYNC ? "sync_init" : sub == LO_NOROFF ? "no_render_offset" : "zoff", (flags & UF_SCRIPT) ? "script" : "status", nm, ult_hash40(nm), 0, pz, z, 0.0F);
        } else if (sub == LO_POSTLINE && !art) {
            u->pline[ent] = (struct UvPline){ 1, hh, (u32)ev->tick };
            life_line(u, ev, "post_line", (flags & UF_SCRIPT) ? "script" : "status", "", hh, 0, z, z, v);
        } else if (sub == LO_KEEP_LAST && !art && ent < 32 && ev->args[5] < 2) {
            u->kept[ent][ev->args[5]] = (struct UvKept){ in ? li : -1, in ? in->seed : 0 };
        } else if (sub == LO_KILL_KEPT && !art && ent < 32 && ev->args[5] < 2) {   // (EffectModule::kill of a kept handle)
            struct UvKept *kp = &u->kept[ent][ev->args[5]];
            UvInst *ki = kp->inst >= 0 && u->inst[kp->inst].used && u->inst[kp->inst].seed == kp->seed ? &u->inst[kp->inst] : NULL;
            if (ki) {
                life_line(u, ev, "kill", "script", u->pkg[ki->pkg].eff->h[ki->handle].name, ult_hash40(u->pkg[ki->pkg].eff->h[ki->handle].name), 0, z, z, 0.0F);
                ki->used = false;
            }
            kp->inst = -1;
        } else if (sub == LO_POSTLINE_OFF && !art) {
            u->pline[ent].on = 0;
            life_line(u, ev, "remove_post_line", (flags & UF_SCRIPT) ? "script" : "status", "", u->pline[ent].name, 0, z, z, v);
        }
        return;
    }
    if (kind == UC_COLDEPTH) {   // (the camera's depth influence on the colour blend off / on: uv_overlay)
        if (art || ent >= 32 || pup || w->entities[ent].kind != SM_KIND_FIGHTER) return;
        u->coldepth[ent].off = (u8)(ev->args[1] & 1u);
        u->coldepth[ent].status = ult_cext(&w->entities[ent])->status;
        return;
    }
    if (kind == UC_FLASH || kind == UC_COL_NORMAL) {   // (PB-MISS-AUDIT: the colour blend, uv_overlay)
        if (art || ent >= 32 || pup || w->entities[ent].kind != SM_KIND_FIGHTER) return;   // (the puppet's: not drawn, docs/ui/victory_fx.md)
        struct UvCol *cl = &u->col[ent][(flags & 2u) ? 1 : 0];
        f32 now[4];
        col_now(cl, ev->tick, now);
        if (kind == UC_COL_NORMAL) {
            cl->on = 0;
            return;
        }
        // PB-U-FLASH (claim ult.vfx.req-common): a common kind's FLASH that reaches here after the kind's remove_common is dropped. derive_common walks the
        // kind's script on the display tick and the host hands the sim's events of that tick (the remove) over before the derived ones, so the last FLASH
        // of a held smash released on that tick came after the remove and, kept across statuses, the tint stood until the fighter died (Luigi's, Donkey
        // Kong's, Diddy Kong's, Marth's smashes, playtest 2026-12-05). SM_ULTFX_OLDCOMFLASH=1: the old rule.
        const u64 com = (u64)ev->args[7] << 32 | ev->args[6];
        if (com && !SM_ENV_ONCE("SM_ULTFX_OLDCOMFLASH")) {
            bool run = false;
            for (u32 k = 0; k < sizeof u->com / sizeof u->com[0] && !run; k++) run = u->com[k].on && u->com[k].ent == ent && u->com[k].id == com;
            if (!run) return;
        }
        { const f32 z[3] = { 0, 0, 0 }; life_line(u, ev, "flash", (flags & UF_KEEP) ? "common" : "script", (flags & 2u) ? "BURN_COLOR" : "FLASH", com, 0, z, z, fbits(ev->args[5])); }   // (--fx-out: the colour blend set, its alpha in "size"; PB-U-FLASH)
        cl->on = 1;
        cl->tick = ev->tick;
        cl->frames = ev->args[1];
        cl->status = (flags & UF_KEEP) ? -1 : ult_cext(&w->entities[ent])->status;   // (a common effect kind's colour stands across statuses: derive_common)
        for (int c = 0; c < 4; c++) cl->to[c] = fbits(ev->args[2 + c]), cl->from[c] = cl->frames ? now[c] : cl->to[c];
        return;
    }
    u64 eff = (u64)(ev->args[2] & 0xFF) << 32 | ev->args[1];
    if (eff == 0x0425cbfc4full) return;   // hash40("null"): the scripts' no-effect placeholder (not an effect; the game requests nothing)
    if (kind == UC_OFF_KIND || kind == UC_DETACH) {
        // (PB-U-WFX: a detach with no effect is EffectModule::detach_all, every follower of the requester; a[5] its frames, after which a looping or kept one ends: ult_vfx_wfx.inc)
        const bool all = kind == UC_DETACH && !eff;
        // ENTRY-FX (claim ult.vfx.script-kill-placed): a fighter's own script's EFFECT_OFF_KIND ends its placed-once requests of that kind too (EffectModule::kill_kind
        // goes through every effect the module holds, placed or following). Meta Knight's entrance tornado (METAKNIGHT_ENTRY1, an EFFECT at frame 0 killed at frame
        // 33) stood about 45 frames past the kill, over him as he posed; the game's frames have it gone by frame 37 (2026-12-28 playtest, metaknight 1).
        // SM_ULTFX_KILLFOLLOWONLY=1: only the following ones, as before.
        const bool script_kill = kind == UC_OFF_KIND && (flags & UF_SCRIPT) && !art && !SM_ENV_ONCE("SM_ULTFX_KILLFOLLOWONLY");
        { const f32 z[3] = { 0, 0, 0 }; life_line(u, ev, kind == UC_OFF_KIND ? "kill_kind" : all ? "detach_all" : "detach", "script", "", eff, 0, z, z, 0.0F); }
        for (u32 i = 0; i < UV_INST; i++) {
            UvInst *in = &u->inst[i];
            if (!in->used || (in->ent != ent && !((in->fxreq || (kind == UC_OFF_KIND && ((flags & UF_PLACED) || script_kill))) && in->req_ent == ent)) || (!all && !fxreq_key_is(in->key, eff))) continue;   // (a status-code request placed once is still its requester's, ult_fxreq.h)
            if (kind == UC_OFF_KIND && (flags & UF_SOFT) && fbits(ev->args[5]) >= 1.0F && !SM_ENV_ONCE("SM_ULTFX_NOSOFT")) {   // (a remove with frames: the emitters stop, the particles run out)
                const f32 fr = fbits(ev->args[5]);
                if (!in->stopa) in->stopa = in->age + 1;
                if (!in->dying) in->dying = (u8)(fr > 200.0F ? 200.0F : fr);
            } else if (kind == UC_OFF_KIND && (flags & UF_SOFT) && !SM_ENV_ONCE("SM_ULTFX_NOSOFT")) in->dying = in->dying ? in->dying : (u8)envf("SM_ULTFX_SOFTN", 4.0F);
            // (PT1231, claim ult.vfx.global-back-ground: the critical hit's background is still drawn at its full colour 6 ticks after its kill at the cut-in's end in the
            //  game's draws of sp_kirby_w39b_hammer_max (545 .. 551) and gone in its frame of 552: it stands 6 more)
            else if (kind == UC_OFF_KIND && in->gbg) in->dying = in->dying ? in->dying : 7;
            else if (kind == UC_OFF_KIND) in->used = false;
            else if (in->follow) {
                Vec3 p;
                if (inst_place(in, w, &p)) in->pos = p;
                else if (in->art && in->trn) in->pos = (Vec3){ in->trail[0][0], in->trail[0][1], in->trail[0][2] };   // (PB-U-PTCL2: its weapon is gone already: where it last was)
                else {   // (nowhere to leave it: it stood at the world's origin, FOX_BLASTER_BULLET for four ticks after every shot)
                    in->used = false;
                    continue;
                }
                in->follow = 0, in->ent = -1;
                if (all && in->art && !in->stopa) in->stopa = in->age + 1;   // (a weapon's detach_all: its emitters are told to end, claim ult.vfx.fade-out)
                // (a weapon's detach_kind with frames, EffectModule::detach_kind(kind, 5) in its status end, is the same: Zero Suit Samus's Paralyzer shot stood on
                //  Fox through his whole paralysis after its hit, Dark Pit's arrow where it stuck; playtest 2026-12-19, 151953_ultimate_zerosuitsamus-fox note 1)
                const bool kind_frames = !all && in->art && fbits(ev->args[5]) >= 1.0F && !SM_ENV_ONCE("SM_ULTFX_NOKINDEND");
                if (kind_frames && !in->stopa) in->stopa = in->age + 1;
                // (PT-U-UI, claim ult.cloud.limit-gauge-fx: a status code's EffectModule::detach of its looping request ends it as well. Cloud's Limit gauge, detached when the
                //  gauge fills, is gone in the game's frames after its MAX bar's kill (sp_cloud_limit_gaugefx 1115, 1200); kept, it stood over his head for the rest of the match.)
                const bool req_loop = !all && in->fxreq && !in->art && (u->pkg[in->pkg].eff->h[in->handle].flags & 0x100);
                if (req_loop && !in->stopa) in->stopa = in->age + 1;
                if ((all || kind_frames || req_loop) && (in->keep || (u->pkg[in->pkg].eff->h[in->handle].flags & 0x100))) {   // (a looping one would stand for ever once nothing kills it)
                    const f32 frf = fbits(ev->args[5]);
                    const u32 fr = frf >= 1.0F ? (u32)frf : 5u;
                    in->keep = 0;
                    if (!in->dying) in->dying = (u8)(fr > 60 ? 60 : fr);
                }
            }
        }
        return;
    }
    if (kind != UC_EFFECT) {
        if (SM_ENV_ONCE("SM_ULTFX_LOG")) fprintf(stderr, "ultfx: tick %u ent %d script cmd kind %u args %.3f %.3f %.3f\n", ev->tick, ent, kind, (double)fbits(ev->args[1]), (double)fbits(ev->args[2]), (double)fbits(ev->args[3]));
        s32 li = u->last[ent];   // (a weapon's own script's too, PB-E6-INK: its spawns set last[] like a fighter's)
        if (li < 0 || !u->inst[li].used) return;
        UvInst *in = &u->inst[li];
        if (kind == UC_SET_COLOR) {
            const bool lin = flags & UF_LIN;   // (a linear colour: encoded for the sprite paths, UvInst.tenc)
            for (int c = 0; c < 3; c++) in->tint[c] = lin ? powf(fmaxf(fbits(ev->args[1 + c]), 0.0F), 1.0F / 2.2F) : fbits(ev->args[1 + c]);
            in->tenc = lin;
        } else if (kind == UC_SET_ALPHA) {
            in->alpha = fbits(ev->args[1]);
        } else if (kind == UC_SET_RATE) {
            f32 r = fbits(ev->args[1]);
            in->rate = r > 0.0F ? r : 1.0F;
        }
        return;
    }
    // the effect's set: the fighter's package first, then ef_common
    s32 pk = -1, h = -1;
    s32 own = (s32)ev->args[12];
    for (s32 t = 0; t < 2 + UV_PKGS && h < 0; t++) {
        s32 q = t == 0 ? own : t == 1 ? pkg_find(u, "common") : t - 2;   // (then every loaded package: Kirby's copies)
        if (q < 0 || q >= UV_PKGS || !u->pkg[q].eff) continue;
        h = ult_eff_find(u->pkg[q].eff, eff);
        pk = q;
    }
    if (h < 0) {
        u->st.unknown++;
        if (g_ult_audit && w) {
            const char *af;
            u64 actx;
            aud_who(w, ent, &af, &actx);
            ult_audit_note(UA_EFFECT, UA_UNRESOLVED, af, actx, "", eff, aud_site(flags));
        }
        { const f32 z[3] = { 0, 0, 0 }; life_line(u, ev, "start", "script", "", eff, (u64)(ev->args[4] & 0xFF) << 32 | ev->args[3], z, z, 0.0F); }
        if (SM_ENV_ONCE("SM_ULTFX_LOG")) fprintf(stderr, "ultfx: tick %u ent %d effect 0x%llx not found (package %d)\n", ev->tick, ent, (unsigned long long)eff, own);
        return;
    }
    if (SM_ENV_ONCE("SM_ULTFX_LOG")) fprintf(stderr, "ultfx: tick %u ent %d script effect %s 0x%llx (pkg %d) flags %u off %.2f %.2f %.2f rot %.3f %.3f %.3f size %.2f\n", ev->tick, ent, u->pkg[pk].eff->h[h].name, (unsigned long long)eff, pk, flags, (double)fbits(ev->args[5]), (double)fbits(ev->args[6]), (double)fbits(ev->args[7]), (double)fbits(ev->args[8]), (double)fbits(ev->args[9]), (double)fbits(ev->args[10]), (double)fbits(ev->args[11]));
    u64 bh = (u64)(ev->args[4] & 0xFF) << 32 | ev->args[3];
    {
        const f32 po[3] = { fbits(ev->args[5]), fbits(ev->args[6]), fbits(ev->args[7]) }, ro[3] = { fbits(ev->args[8]), fbits(ev->args[9]), fbits(ev->args[10]) };
        const f32 rr[6] = { fbits(ev->args[13]), fbits(ev->args[14]), fbits(ev->args[15]), fbits(ev->args[16]), fbits(ev->args[17]), fbits(ev->args[18]) };
        s_line_rr = ev->nargs >= 19 ? rr : NULL;
        life_line(u, ev, "start", "script", u->pkg[pk].eff->h[h].name, eff, bh, po, ro, fbits(ev->args[11]));
        s_line_rr = NULL;
    }
    if ((flags & UF_FXREQ) && fxreq_dup(u, ent, (u32)eff, ~0u)) return;   // (the adapter already plays it for this entity: status_fx's hand-made copy of the same status code)
    const bool hand = ev->seq >= UVFX_SEQ0 && !(flags & (UF_SCRIPT | UF_FXREQ)), script = (flags & UF_SCRIPT) != 0;
    if (!SM_ENV_ONCE("SM_ULTFX_HANDDUP") && script_hand_dup(u, ent, (u32)eff, hand, script)) return;
    // Banjo's Golden Feathers (claim ult.buddy.feather-mask): the request at each Wonderwing replaces the one of GO or of the last Wonderwing; both kept, the
    // old row stood between the new one's feathers at another size (sp_buddy_feathers 342: six feathers where the game shows four). SM_ULTFX_FEATHERS_KEEP=1: both
    if (!strcmp(u->pkg[pk].eff->h[h].name, "BUDDY_SPECIAL_S_COUNT") && !SM_ENV_ONCE("SM_ULTFX_FEATHERS_KEEP"))
        for (u32 i = 0; i < UV_INST; i++)
            if (u->inst[i].used && u->inst[i].ent == ent && u->inst[i].pkg == pk && u->inst[i].handle == h) u->inst[i].used = false;
    UvInst *in = inst_start(u, pk, h);
    if (!in) return;
    in->req_ent = (s16)ent;
    in->fxreq = (flags & UF_FXREQ) != 0;
    in->hand = hand, in->script = script;
    if (!in->fxreq) fxreq_dup(u, ent, (u32)eff, (u32)(in - u->inst));   // (and a status-code copy started just before this one ends)
    if (g_ult_audit && w) aud_who(w, ent, &in->aud_f, &in->aud_ctx);
    const UltChar *c = art || pup ? NULL : ult_char(w, &w->entities[ent]);
    in->ent = ent;
    in->key = (u32)eff;
    in->art = art;
    in->bone = art || bh == ult_hash40("top") || bh == 0 ? (s16)ULT_BONE_TOP : owner_bone(w, ent, c, bh);
    in->ajoint = art && bh != ult_hash40("top") ? bh : 0;
    if (in->bone < 0 && bh == UB_HIP) in->bone = owner_bone(w, ent, c, 0x035dbfe258ull);   // claim ult.vfx.hip-joint: the badge's joint (13 characters, 0x0de223373b) is not in our skeletons: the "hip" bone stands in (the badge was at the feet)
    if (in->bone < 0 && bh == 0x048ee4e595ull) in->bone = owner_bone(w, ent, c, (u64)envf("SM_ULTFX_EMITJ", 0) ? 0x0de223373bull : 0x035dbfe258ull);   // the fighters carry no "emit" joint: the body centre stands in (claim ult.vfx.emit-joint)
    s32 vnode = -1;
    for (u32 k = 0; in->bone < 0 && bh != 0 && c && k < c->nvnode && !SM_ENV_ONCE("SM_ULTFX_NOVNODE"); k++)
        if (c->vnode_h[k] == bh && (in->bone = owner_bone(w, ent, c, c->vnode_par[k])) >= 0) vnode = (s32)k;
    if (in->bone < 0 && bh != 0) in->bone = ULT_BONE_TOP;
    in->artj = 0;
    if ((flags & UF_ARTJ) && !art && bh) in->bone = UV_BONE_ARTJ, in->artj = bh;   // (the whip's Hookshot joints: inst_bone)
    in->off = (Vec3){ fbits(ev->args[5]), fbits(ev->args[6]), fbits(ev->args[7]) };
    for (int k = 0; k < 3; k++) in->rot[k] = fbits(ev->args[8 + k]);
    in->vnode = vnode >= 0;
    if (vnode >= 0) vnode_compose(c, vnode, &in->off, in->rot);   // (a virtual node: the request in its parent joint's frame)
    f32 sz = fbits(ev->args[11]);
    in->neg = sz < 0.0F && !SM_ENV_ONCE("SM_ULTFX_NONEGSIZE");
    if (in->neg) sz = -sz;
    in->scale = u->unit * (sz > 0.0F ? sz : 1.0F);
    // PB-U-PTCLALL (claim ult.vfx.fighter-scale): a fighter's request is scaled by its fighter_param `scale`: the size words of the game's set matrix are 0.96 for Pikachu's
    // PIKACHU_ROCKET_HOLD2 and 1.08 for FOX_ILLUSION_START, both asked at size 1 (Mario's scale is 1: PB-U-FXFIX's traces show the script's size alone)
    // (the puppet: its body is drawn at the model's own size, so its effects are too)
    if (!art && !pup && w->entities[ent].kind == SM_KIND_FIGHTER && w->entities[ent].game == SM_GAME_ULTIMATE && !SM_ENV_ONCE("SM_ULTFX_NOFSCALE")) {
        const f32 fsc = ult_fp(w, &w->entities[ent], "scale");
        if (fsc > 0.0F) in->scale *= fsc;
    }
    in->koz = !art && !pup && !strcmp(u->pkg[pk].eff->h[h].name, "SYS_DEAD") && !SM_ENV_ONCE("SM_ULTFX_NOKO") ? ko_rot_z(w, ent) : 0.0F;   // (claim ult.vfx.ko-streaks, round 32c)
    if (bh == UB_GBG && !SM_ENV_ONCE("SM_ULTFX_NOGBG")) in->gbg = 1, in->gbg_size = sz > 0.0F ? sz : 1.0F, in->bone = ULT_BONE_TOP;   // (PT1231: placed by the camera, gbg_place)
    in->follow = (flags & UF_FOLLOW) != 0;
    in->posonly = (flags & UF_POSONLY) != 0;
    // PB-U-LAUNCHFX (claim ult.vfx.flyroll-aura-turn): a status-code request with joint 0 (the tumble's SYS_FLYROLL_SMOKE / _AURA) has the world's axes: the code turns the
    // aura by (0, 90, atan2(speed y, speed x)) every frame, which lays its z along the flight in the screen's plane only in the world's frame (in "top"'s, x being the
    // depth, it turned the streaks toward the camera and the rings face on). SM_ULTFX_NOWAX=1: "top"'s axes, as before.
    in->wax = (flags & UF_FXREQ) && (flags & UF_FOLLOW) && !(flags & UF_WORLD) && bh == 0 && !art && !pup && !SM_ENV_ONCE("SM_ULTFX_NOWAX");
    // R4-U-FXB (claim ult.vfx.screen-axes-handle): a handle with flag 0x20 is drawn in the world's axes wherever it is placed: the 21 such handles of the fighters read
    // are over-the-head signs and screen-plane rings (Banjo's BUDDY_SPECIAL_S_COUNT, five feathers in its mesh's x-y plane, face the camera in sp_buddy_feathers 322;
    // Pac-Man's PACMAN_FRUIT_CHANGE ring of eight dots round the fruit in sp_pacman_fruit_a 345; Shulk's MONADARTS_CENTER), where "top"'s frame (x the depth) stood
    // them edge-on. SM_ULTFX_NOSCREENAX=1: the joint's axes as before.
    {
        static int s_nosax = -1;
        if (s_nosax < 0) s_nosax = SM_ENV_ONCE("SM_ULTFX_NOSCREENAX") != NULL;
        if (!s_nosax && !art && !pup && !(flags & UF_WORLD) && (u->pkg[pk].eff->h[h].flags & 0x20u)) in->wax = 2;
    }
    in->foot = (flags & UF_FOOT) != 0;
    in->scr = (flags & UF_SCRIPT) != 0;
    // R5-ULT-FX (claim ult.vfx.entry-request-late): a script request made before GO (the entrances) is first drawn on the tick after it. The game's draw log of
    // gfx_entry_pikachu_gekkouga has the Poke Ball's SYS_MBALL (req_follow at 22 in its fx log) first drawn at clock 23 (flare1 / 2, start 0), its rings
    // (start 3) at 26 and light1 (start 4) at 27, each a tick after ours; Greninja's own SYS_MBALL (req_on_joint) bursts a tick after ours in the frames of
    // gfx_entry_gekkouga_pacman the same way. Only before GO for now: some in-play script requests lag the same way (Falco's muzzle, held by hand in
    // ult_vfx_blaster.inc), but widening it moves every fighter's script effects a tick (see the claim's notes). SM_ULTFX_ENTRYNOW=1: drawn on the request's tick.
    in->hold1 = w && w->go_tick && w->tick < w->go_tick && age == 0 && !SM_ENV_ONCE("SM_ULTFX_ENTRYNOW");
    in->tfr = (flags & UF_JFR) ? 2 : (flags & UF_XFR) ? 1 : 0;
    // the request's random ranges (a placed EFFECT's, an EFFECT_FOLLOW_RND's): each offset and angle within +- half its range, drawn from the instance's seed (claims
    // ult.vfx.effect-frame-flag, ult.vfx.follow-rnd-range: the half width read off the game's FOLLOW_RND requests, which carry the drawn values)
    if (ev->kind == UVFX_EV_EFFECT && ev->nargs >= 19) {
        u32 rs = in->seed ^ 0x7ED55D16u;
        (void)rng(&rs);
        const f32 rr[6] = { fbits(ev->args[13]), fbits(ev->args[14]), fbits(ev->args[15]), fbits(ev->args[16]), fbits(ev->args[17]), fbits(ev->args[18]) };
        in->off.x += (rnd01(&rs) - 0.5F) * rr[0], in->off.y += (rnd01(&rs) - 0.5F) * rr[1], in->off.z += (rnd01(&rs) - 0.5F) * rr[2];
        for (int k = 0; k < 3; k++) in->rot[k] += (rnd01(&rs) - 0.5F) * rr[3 + k];
    }
    in->keep = (flags & UF_KEEP) != 0;
    // PB-U-FXFIX (claim ult.vfx.common-effect-colour): the common attack streaks take the fighter's own colour, fighter_param common_effect_0_r / _g / _b
    // (Mario 3, 0.7, 0.2: the game's set colour of SYS_ATTACK_LINE and SYS_ATTACK_ARC in every traced draw of his jab, forward tilt and forward smash). Linear.
    in->cec = 0;
    if (!art && !pup && w->entities[ent].kind == SM_KIND_FIGHTER && w->entities[ent].game == SM_GAME_ULTIMATE && !SM_ENV_ONCE("SM_ULTFX_NOCEC")) {
        const char *hn = u->pkg[pk].eff->h[h].name;
        if (!strncmp(hn, "SYS_ATTACK_LINE", 15) || !strncmp(hn, "SYS_ATTACK_ARC", 14)) {
            const f32 cr = ult_fp(w, &w->entities[ent], "common_effect_0_r"), cg = ult_fp(w, &w->entities[ent], "common_effect_0_g"), cb = ult_fp(w, &w->entities[ent], "common_effect_0_b");
            if (cr > 0.0F || cg > 0.0F || cb > 0.0F) in->tint[0] = cr, in->tint[1] = cg, in->tint[2] = cb, in->tenc = 0, in->cec = 1;
        }
    }
    if (!art && !pup && w->entities[ent].kind == SM_KIND_FIGHTER && w->entities[ent].game == SM_GAME_ULTIMATE) {
        const s32 fst = ult_cext(&w->entities[ent])->status;
        in->dodge = (fst >= UST_ESCAPE && fst <= UST_ESCAPE + 2) || fst == UST_ESCAPE_AIR;
    }
    in->rst = !art && !pup && in->fxreq && w->entities[ent].kind == SM_KIND_FIGHTER && w->entities[ent].game == SM_GAME_ULTIMATE ? ult_cext(&w->entities[ent])->status : -1;
    in->sent = -1, in->sst = -1;
    if (!art && in->scr && !in->keep && (pup || (w->entities[ent].kind == SM_KIND_FIGHTER && w->entities[ent].game == SM_GAME_ULTIMATE)) && in->set >= 0 && up_scope(&u->pkg[in->pkg], in) && up_set_endless(u->pkg[in->pkg].eff, in->set)) {
        in->endless = 1, in->sent = (s16)ent, in->sst = pup ? s_pup->status : ult_cext(&w->entities[ent])->status;
        in->tail = (u16)up_set_tail(u->pkg[in->pkg].eff, in->set), in->end = 1u << 30;
    } else if (!art && in->scr && !in->keep && !(ev->args[19] & 1u) && (pup || (w->entities[ent].kind == SM_KIND_FIGHTER && w->entities[ent].game == SM_GAME_ULTIMATE)) && in->set >= 0 && up_scope(&u->pkg[in->pkg], in) &&
               !SM_ENV_ONCE("SM_ULTFX_ONESHOTRUN")) {
        // PT1231b ULT-RIDLEY (claim ult.vfx.status-stop-oneshot): the kill_all 0x4000 at each status change stops a one-shot emitter that is still emitting as it
        // stops an endless one; its live particles run out. The *_NO_STOP macros' requests are spared (Ridley's RIDLEY_CHARGE, EFFECT_FOLLOW_NO_STOP in
        // SPECIAL_HI_CHARGE_START, a tick before CHARGE_HI: its lines are drawn on through sp_ridley_uptoward 404 .. 408 in the game's frames). Ridley's down air (RIDLEY_AIR_LW line2_f / _Copy1: 60 frames of emission, life 7; line1_b_Copy1: 20,
        // life 13) is last drawn 2 ticks after the landing in the game's draws (sp_ridley_m_air_d 469, the landing at 467; ours now 470); ours emitted on for its 60 frames,
        // a curtain of purple lines standing over the landing for half a second (the 2026-12-31 playtest, ridley-fox 4). SM_ULTFX_ONESHOTRUN=1: as before.
        in->sstop = 1, in->sent = (s16)ent, in->sst = pup ? s_pup->status : ult_cext(&w->entities[ent])->status;
        in->tail = (u16)up_set_tail(u->pkg[in->pkg].eff, in->set);
    }
    // PT1230 (claim ult.vfx.bury-soil-stands): a status-code request (not a script's) whose set has an emitter of particles that never die (0x8A8) stands until it is
    // killed: the bury's SYS_MERIKOMI is soil1 (the mound's model, 12 frames) and soil1_long (the same mound, from frame 12, never dying), and the game keeps that mound
    // round the buried fighter until the jump out kills it; the set's longest life (rock1's 30) ended it here half a second in. Bound to its fighter: gone with a KO.
    // Only while the fighter is buried (BURY 200 / BURY_WAIT 201): other never-dying sets asked by status code (Byleth's MASTER_SWORDAURA) have their
    // own kill the engine doesn't run yet, and stood for good (fuzz master_clank_air).
    // SM_ULTFX_NOIMMORTALREQ=1: ended by the lives, as before.
    if (!art && !pup && in->fxreq && !in->scr && !in->endless && in->set >= 0 && set_immortal(u->pkg[in->pkg].eff, in->set) && w->entities[ent].kind == SM_KIND_FIGHTER &&
        w->entities[ent].game == SM_GAME_ULTIMATE && (ult_cext(&w->entities[ent])->status == 200 || ult_cext(&w->entities[ent])->status == 201) && !SM_ENV_ONCE("SM_ULTFX_NOIMMORTALREQ"))
        in->end = 1u << 30, in->immortal = 1;
    // PT1231b ULT-CORRIN (claim ult.kamui.sword-aura): Corrin's sword aura, asked by his frame code (ult_ft_fxnat.c), stands until that code kills it by kind (its emitters
    // are endless): the game's effect log has one request at the spawn and no other until the up smash's OFF 448 ticks later, the aura on the blade's tip on every
    // frame between. Ended by the lives here it went within 15 frames. Bound to its fighter: gone with a KO. SM_ULTFX_KAMUI_AURALIFE=1: as before
    if (!art && !pup && in->fxreq && in->set >= 0 && w->entities[ent].kind == SM_KIND_FIGHTER && w->entities[ent].game == SM_GAME_ULTIMATE &&
        !strcmp(u->pkg[pk].eff->h[h].name, "KAMUI_SWORD_AURA") && !SM_ENV_ONCE("SM_ULTFX_KAMUI_AURALIFE"))
        in->end = 1u << 30, in->immortal = 1, in->endless = 0, in->sent = -1;
    in->mir = art ? 0 : (u8)((ev->args[0] >> 24) & 3u);
    in->age = age > VFX_MAX_CATCHUP ? VFX_MAX_CATCHUP : age;
    if (flags & UF_WORLD) {
        in->follow = 0, in->ent = -1, in->pos = in->off;
        if (in->rot[0] != 0.0F || in->rot[1] != 0.0F || in->rot[2] != 0.0F) {   // (a world-placed request with a rotation: the world's axes turned by it, as fxreq_set_rot)
            memset(in->sax, 0, sizeof in->sax);
            in->sax[0][0] = in->sax[1][1] = in->sax[2][2] = 1.0F;
            ult_vfx_axes_turn(in->rot, in->sax);
            in->saxk = 1, in->setrot = 1;
        }
    } else if (!in->follow) {
        Vec3 p;
        if (inst_place(in, w, &p)) in->pos = p;
        in->saxk = inst_axes(in, w, in->sax);   // (round 33a)
        in->ent = -1;   // placed once
    }
    in->key = (u32)eff;
    in->fx = 1;
    in->ffx = !art && w && ent >= 0 && ent < w->nentities && w->entities[ent].posture.facing < 0 ? -1 : 1;
    if (art) {
        const Entity *ae = &w->entities[ent];
        if (ae->kind == SM_KIND_ARTICLE) in->fx = ae->posture.facing < 0 ? -1 : 1, in->orgx = ae->posture.pos.x, in->orgy = ae->posture.pos.y;
        in->hold = -1;
        if (ae->kind == SM_KIND_ARTICLE && (ae->art.kind == ULT_WK_SAMUS_CSHOT || ae->art.kind == ULT_WK_SAMUSD_CSHOT || ae->art.kind == ULT_WK_MIIGUNNER_GUNNERCHARGE) && bh == UB_SAMUS_GUN && in->follow && !SM_ENV_ONCE("SM_ULTFX_NOHOLD")) {
            const Entity *oe = world_entity((World *)w, ae->art.spawner);
            if (oe && oe->kind == SM_KIND_FIGHTER) {
                // claim ult.vfx.held-joint: the game puts the ball on the held weapon's own "top" joint, which the gun's animation carries to the cannon's mouth; the weapon here
                // does not animate, so the ball rides the owner's right hand (haver) with a fitted offset in that joint's axes
                const s16 jb = ult_bone_find(ult_char(w, oe), ult_hash40("haver"));
                if (jb >= 0) in->off = (Vec3){ envf("SM_ULTFX_HOLDX", 0.0F), envf("SM_ULTFX_HOLDY", 0.0F), envf("SM_ULTFX_HOLDZ", 4.5F) };
                if (jb >= 0) in->hold = (s32)(oe - w->entities), in->bone = jb;
            }
        }
        if (ae->kind == SM_KIND_ARTICLE && ae->art.kind == ULT_WK_MARIO_PUMP && in->follow) {
            // PB-MARIO-B (claim ult.mario.fludd-model): F.L.U.D.D.'s pump rides Mario's hip (the frontend draws it there); the sim's pump keeps the place it
            // was made at, so its followers (the spray at the nozzle) ride his placement instead, the offset (forward, up) in its axes (z along the facing)
            const Entity *oe = world_entity((World *)w, ae->art.spawner);
            if (oe && oe->kind == SM_KIND_FIGHTER) in->hold = (s32)(oe - w->entities), in->bone = (s16)ULT_BONE_TOP, in->off = (Vec3){ 0.0F, in->off.y, in->off.x };
        }
        // PT1219 (claim ult.vfx.weapon-loop-handle): a looping handle (flag 0x100) that follows a weapon stands, its one-shot emitters starting over, until the
        // weapon or a kill ends it. Ryu's Hadoken: RYU_HADOKEN_BULLET (emitters of 5 .. 10 frames, the set's end at 22) went out at 374 while the ball flew to
        // 433 (sp_ryu_away; the playtest's ryu-fox 1, "the effect just goes away"). Before, only the charge shots looped. SM_ULTFX_NOARTLOOP=1: as before.
        // R5-ULT-FX (claim ult.vfx.weapon-loop-handle-common): not a common set (ef_common's). The Poke Ball's SYS_MBALL (flags 0x100, asked by the ball's script
        // on its open frame) bursts once in the game's frames of gfx_entry_pikachu_gekkouga (23 .. 46, nothing from 47 to 60 though the ball stands to 124); kept
        // looping, its one-shot emitters started over and ours burst again over 47 .. 60. 40 of ef_common's handles carry the flag (SYS_DEAD_FLASH, SYS_EXPLOSION_FLASH among
        // them). SM_ULTFX_COMMONARTLOOP=1: as before.
        const bool cmn_pkg = !strcmp(u->pkg[pk].name, "common") && !SM_ENV_ONCE("SM_ULTFX_COMMONARTLOOP");
        if (in->follow && (u->pkg[pk].eff->h[h].flags & 0x100) && !cmn_pkg && !SM_ENV_ONCE("SM_ULTFX_NOARTLOOP")) in->end = 0x7FFFFFFFu, in->loopk = 2, in->tail = (u16)up_set_tail(u->pkg[pk].eff, in->set);
        // MU-FXA (claim ult.vfx.weapon-endless-set): a weapon's own script request of an endless set (every emitter's 0x7F0 clear) stands the same way, emitting until
        // its kill or the weapon's end. Mewtwo's charging Shadow Ball: MEWTWO_SHADOWBALL_HOLD (handle flags 0) is asked at 332 and killed at 455 in the game's fx log
        // of sp_mewtwo_shadowball_far, its five emitters (the purple flame aura ring1, flere1, line1 / line2, lightning1) drawn throughout; ours ended it at its
        // set's end, 26 frames in, and the charge showed no aura. SM_ULTFX_NOARTENDLESS=1: as before.
        if (in->follow && in->scr && in->loopk != 2 && in->set >= 0 && up_scope(&u->pkg[pk], in) && up_set_endless(u->pkg[pk].eff, in->set) && !SM_ENV_ONCE("SM_ULTFX_NOARTENDLESS"))
            in->end = 0x7FFFFFFFu, in->loopk = 2, in->tail = (u16)up_set_tail(u->pkg[pk].eff, in->set);
        // ULT-INKLING (claim ult.vfx.squid-follow-status-end): the squid's standing followers stop emitting when the squid's status changes, their live particles
        // running out. INKLING_SUPERJUMP_LINE (one emitter, 0x7F0 clear: the endless rule above) is asked in the squid's JUMP; the game's white streaks are gone two
        // ticks after the squid's ROT (sp_inkling_superjump_fx 346 .. 350, the emitter's particles living 5), while ours stood on her all the way up and down
        // ("this white streak effect might not be there", the playtest of 2026-12-31, inkling-fox 2). SM_ULTFX_SQUIDLINE_STANDS=1: as before.
        if (in->loopk == 2 && ae->kind == SM_KIND_ARTICLE && ae->game == SM_GAME_ULTIMATE && ae->art.kind == ULT_WK_INKLING_SQUID && !SM_ENV_ONCE("SM_ULTFX_SQUIDLINE_STANDS"))
            in->astop = 1, in->ast = ult_cart(ae)->status;
        if (SM_ENV_ONCE("SM_ULTFX_ARTDBG")) fprintf(stderr, "uvspawn art kind %d bh %llx follow %d hold %d bone %d\n", (int)ae->art.kind, (unsigned long long)bh, (int)in->follow, (int)in->hold, (int)in->bone);
        if (ae->kind == SM_KIND_ARTICLE && ae->posture.facing == 0) {
            // claim ult.vfx.held-facing: a held weapon (Samus's charge ball) has facing 0; its effect's offset runs the way its owner (the nearest fighter) faces
            f32 best = 1e9F;
            for (s32 j = 0; j < w->nentities; j++) {
                const Entity *o = &w->entities[j];
                if (o->kind != SM_KIND_FIGHTER || o->game != SM_GAME_ULTIMATE) continue;
                const f32 dd = fabsf(o->posture.pos.x - ae->posture.pos.x) + fabsf(o->posture.pos.y + 10.8F - ae->posture.pos.y);
                if (dd < best) best = dd, in->fx = o->posture.facing < 0 ? -1 : 1;
            }
        }
        if (in->ent < 0 && !(flags & UF_WORLD)) {   // (placed once: the weapon's frame of this tick, now that its facing is known; claim ult.vfx.weapon-frame)
            in->ent = ent;
            in->saxk = inst_axes(in, w, in->sax);
            in->ent = -1;
        }
        if (eff == ult_hash40("fox_blaster_bullet")) in->tint[0] = 1.0F, in->tint[1] = 0.4F, in->tint[2] = 0.85F;   // (the bolt's own colour is a magenta the grade texture's emitters take from the record's keys: not read)
        u->last[ent] = (s32)(in - u->inst);   // (PB-E6-INK: a weapon script's LAST_EFFECT_SET_* / LAST_PARTICLE_SET_COLOR act on it)
        fi->user = (u32)(in - u->inst) + 1;
        start_extras(u, in);
        return;
    }
    {   // the facing (the model's z axis in the world): the attack sets' streaks and bursts lie along it
        Mat43 fm;
        if (bone_matrix(w, ent, (s16)ULT_BONE_TOP, &fm)) {
            Vec3 a0 = mat43_apply(&fm, (Vec3){ 0.0F, 0.0F, 0.0F }), a1 = mat43_apply(&fm, (Vec3){ 0.0F, 0.0F, 1.0F });
            in->fx = a1.x >= a0.x ? 1 : -1;
        }
    }
    u->last[ent] = (s32)(in - u->inst);
    fi->user = (u32)(in - u->inst) + 1;
    start_extras(u, in);
}

// A named ef_common set started on a fighter's bone (a shield hit's glow sets): `follow` keeps it on the bone.
static UvInst *start_on_bone(UltVfx *u, const World *w, const SimEvent *ev, const char *name, s32 ent, u64 bone, f32 size, bool follow, u32 age)
{
    s32 pk = pkg_find(u, "common");
    if (pk < 0 || !w || ent < 0 || ent >= w->nentities) return NULL;
    u64 eff = ult_hash40(name);
    const f32 z[3] = { 0, 0, 0 };
    life_line(u, ev, "start", "house", name, eff, bone, z, z, size);
    s32 h = ult_eff_find(u->pkg[pk].eff, eff);
    if (h < 0) {
        u->st.unknown++;
        return NULL;
    }
    UvInst *in = inst_start(u, pk, h);
    if (!in) return NULL;
    const UltChar *c = ult_char(w, &w->entities[ent]);
    in->ent = ent;
    in->key = (u32)eff;
    in->req_ent = (s16)ent;
    fxreq_dup(u, ent, (u32)eff, (u32)(in - u->inst));   // (the status code's request of the same set just before: this hand-made one stands for it, ult_fxreq.h)
    in->bone = bone == 0 ? (s16)ULT_BONE_TOP : ult_bone_find(c, bone);
    if (in->bone < 0) in->bone = ULT_BONE_TOP;
    in->scale = u->unit * size;
    in->follow = follow;
    in->age = age > VFX_MAX_CATCHUP ? VFX_MAX_CATCHUP : age;
    if (!follow) {
        Vec3 p;
        if (inst_place(in, w, &p)) in->pos = p;
        in->saxk = inst_axes(in, w, in->sax);   // (round 33a)
        in->ent = -1;
    }
    return in;
}

// PB-E2-GR (claim ult.lua.fx-handle-ops): EffectModule::set_pos / set_rot on a status-code request. A world-placed effect (EffectModule::req: ent < 0, no bone) takes the
// place and turns its axes (the world's, x right, y up, z to the camera) by the rotation (Rz Ry Rx, as a request's); a followed one takes them as its offset / rotation
// in its joint's frame. SM_ULTFX_NOSETPOS=1: ignored, as before.
static void fxreq_set_pos(UvInst *in, Vec3 v)
{
    if (SM_ENV_ONCE("SM_ULTFX_NOSETPOS")) return;
    if (in->ent < 0) in->pos = v;
    else in->off = v;
}
static void fxreq_set_rot(UvInst *in, const f32 r[3])
{
    if (SM_ENV_ONCE("SM_ULTFX_NOSETPOS")) return;
    for (int k = 0; k < 3; k++) in->rot[k] = r[k];
    if (in->ent >= 0) return;
    memset(in->sax, 0, sizeof in->sax);
    in->sax[0][0] = in->sax[1][1] = in->sax[2][2] = 1.0F;
    ult_vfx_axes_turn(in->rot, in->sax);
    in->saxk = 1, in->setrot = 1;
}

// The status code's request (ult_fxreq.h ULT_EV_FX) as the effect scripts' command (spawn_script's layout); the handle ops find the requester's instances by
// the handle's name (claim ult.lua.fx-requests).
static void fxreq_spawn(UltVfx *u, FxInst *fi, const World *w, u32 age)
{
    const SimEvent *ev = &fi->ev;
    const s32 ent = ev->entity;
    if (ent < 0 || ent >= w->nentities || ent >= SM_MAX_ENTITIES) return;
    const Entity *e = &w->entities[ent];
    if (e->game != SM_GAME_ULTIMATE || (e->kind != SM_KIND_FIGHTER && e->kind != SM_KIND_ARTICLE)) return;
    const bool art = e->kind == SM_KIND_ARTICLE;
    const u32 op = ev->args[0] & 0xFF, fl = (ev->args[0] >> 8) & 0xFF;
    if (op == UFX_SET_RGB || op == UFX_SET_ALPHA || op == UFX_SET_RATE || op == UFX_SET_SCALE || op == UFX_SET_POS || op == UFX_SET_ROT || op == UFX_SET_VIS_KIND || op == UFX_SET_UV || op == UFX_SET_FRAME) {
        for (u32 i = 0; i < UV_INST; i++) {
            UvInst *in = &u->inst[i];
            if (!in->used || in->req_ent != ent) continue;
            if ((fl & UFX_F_LAST) ? (art || ent >= 32 || u->last[ent] != (s32)i) : !fxreq_key_is(in->key, (u64)(ev->args[2] & 0xFF) << 32 | ev->args[1])) continue;
            f32 v0 = fbits(ev->args[5]), v1 = fbits(ev->args[6]), v2 = fbits(ev->args[7]);
            // R10-U-INKLING2 (claim ult.r10.ink-gauge-colour): Inkling's CHARGE_INK status colours its gauge (INKLING_GAUGE_UV / _PUMP / _MAX, fn_14910 -> fn_3500) with
            // set_rgb_partial_last of her instance floats IW_FLOAT_INK_R / G / B, which the game's C++ fills with her costume's ink and the sim never writes (they read
            // 0): a black partial colour from an Inkling's status code takes the costume's ink_effect_color, as her scripts' work colours do (work_colour). It tints
            // every emitter of the gauge (the frame, the fill and the pump), not only those with 0x99e = 2: the game's frames of sp_inkling_ink_empty 905 / 1000 show
            // the frame dark in the ink's colour and the fill in it, where the partial rule left both white.
            bool inkall = false;
            if (op == UFX_SET_RGB && (fl & UFX_F_LAST) && !art && v0 == 0.0F && v1 == 0.0F && v2 == 0.0F && u->ink_n && !SM_ENV_ONCE("SM_ULTFX_NOGAUGEINK")) {
                const UltChar *c = ult_char(w, e);
                const char *fname = c && c->base.kind >= 0 && c->base.kind < ULT_NKINDS ? kUltKindNames[c->base.kind] : NULL;
                const s32 port = e->fighter.port, cs = port >= 0 && port < UV_PORTS ? u->costume[port] : 0;
                if (fname && !strcmp(fname, "inkling")) v0 = u->ink[(u32)cs % u->ink_n][0], v1 = u->ink[(u32)cs % u->ink_n][1], v2 = u->ink[(u32)cs % u->ink_n][2], inkall = true;
            }
            if (op == UFX_SET_RGB) in->tint[0] = v0, in->tint[1] = v1, in->tint[2] = v2, in->tpart = (fl & UFX_F_LAST) != 0 && !inkall;
            else if (op == UFX_SET_ALPHA) in->alpha = v0;
            else if (op == UFX_SET_RATE) in->rate = v0 > 0.0F || (v0 == 0.0F && !SM_ENV_ONCE("SM_ULTFX_RATE0OLD")) ? v0 : 1.0F;   // (PB-U-STEVE3: 0 pauses the set, as set_rate(handle, 0) does in the game: Steve's PICKEL_CRAFT_GAUGE_MAX held until the craft's success)
            else if (op == UFX_SET_UV) in->cuv[0] = v0, in->cuv[1] = v1;
            else if (op == UFX_SET_FRAME) in->mframe = v0 - (f32)in->age;   // (the model shows frame v0 now and runs on from it at the instance's rate)
            else if (op == UFX_SET_POS) fxreq_set_pos(in, (Vec3){ v0, v1, v2 });
            else if (op == UFX_SET_ROT) fxreq_set_rot(in, (const f32[3]){ v0, v1, v2 });
            else if (op == UFX_SET_VIS_KIND) in->hide = v0 == 0.0F && !SM_ENV_ONCE("SM_ULTFX_NOSETPOS");
            if (op == UFX_SET_RGB) {   // (--fx-out: the colour the status code gives a handle, in "pos")
                const char *nm = u->pkg[in->pkg].eff->h[in->handle].name;
                const f32 v[3] = { v0, v1, v2 }, z[3] = { 0, 0, 0 };
                life_line(u, ev, "set_rgb", "status", nm, ult_hash40(nm), 0, v, z, 0.0F);
            }
            if (op == UFX_SET_POS || op == UFX_SET_ROT || op == UFX_SET_VIS_KIND) {   // (--fx-out: the handle ops, for tools/test_ult_notes.py)
                const char *nm = u->pkg[in->pkg].eff->h[in->handle].name;
                const f32 v[3] = { v0, v1, v2 }, z[3] = { 0, 0, 0 };
                life_line(u, ev, op == UFX_SET_POS ? "set_pos" : op == UFX_SET_ROT ? "set_rot" : in->hide ? "hide_kind" : "show_kind", "status", nm, ult_hash40(nm), 0, op == UFX_SET_ROT ? z : v, op == UFX_SET_ROT ? v : z, 0.0F);
            }
            else if (op == UFX_SET_SCALE && v0 > 0.0F) in->scale = u->unit * v0;   // (PB-U-PTCL2: set_rgb / set_alpha / set_rate fell through to here: a kept handle took its red, alpha or rate as its size)
        }
        return;
    }
    // ULT-SAMUS2 (claim ult.vfx.instance-work-handle): a request whose handle the fighter's status code kept in instance work stands through the status changes
    // until the code removes it by that handle: a looping handle (flag 0x100) loops on (loopk 2) instead of looping only while the status it was asked in stands
    // (in->rst, draw's fxloop). Samus's SAMUS_CSHOT_MAX: its sparkle came back every 24 / 39 frames in the game's frames of pt_samus_cshot_full to the shot (466 ..
    // 592), where ours stopped after the stored charge's WAIT began (490; the last at 514). SM_ULTFX_NOIWKEEP=1: as before.
    if (op == UFX_KEEP_HANDLE) {
        static int off = -1;
        if (off < 0) off = SM_ENV_ONCE("SM_ULTFX_NOIWKEEP") != NULL;
        if (art || off) return;
        for (u32 i = 0; i < UV_INST; i++) {
            UvInst *in = &u->inst[i];
            if (!in->used || !in->fxreq || in->req_ent != ent || !fxreq_key_is(in->key, ev->args[1])) continue;
            if (!(u->pkg[in->pkg].eff->h[in->handle].flags & 0x100) || in->loopk == 2) continue;
            in->end = 0x7FFFFFFFu, in->loopk = 2, in->tail = (u16)up_set_tail(u->pkg[in->pkg].eff, in->set);
        }
        return;
    }
    if (op == UFX_QUAKE) {   // (PT1230b, claim ult.vfx.status-quake: the status code's camera shake, drawn as the scripts' QUAKE)
        if (!art && !SM_ENV_ONCE("SM_ULTFX_NOSTATUSQUAKE")) {
            // (through the script quakes' request since ULT-LCK's curves, claim ult.vfx.quake-curves: every kind plays its own curve)
            if (ev->tick > 0) quake_request(u, ev->args[1], false, ev->tick, ent, w);
            const f32 z[3] = { 0, 0, 0 };
            life_line(u, ev, "quake", "status", "", 0, 0, z, z, (f32)ev->args[1]);   // (the kind as the line's size)
        }
        return;
    }
    if (op == UFX_NO_LANDING) {   // (PB-W-UFX-ENDS, claim ult.vfx.no-landing-effect: kept for the status it was asked in)
        if (!art && ent < 32) u->noland[ent] = (struct UvNoLand){ fbits(ev->args[11]) != 0.0F, ult_cext(e)->status };
        return;
    }
    if (op == UFX_LIFE_RATE) {   // (PB-U-FXNAT: the factor the requester's next request's particle lifetimes take; 0 clears)
        if (!art && ent < 32) u->lrate[ent] = fbits(ev->args[5]);
        return;
    }
    if (op == UFX_REQ_SCREEN || op == UFX_REMOVE_SCREEN) {   // (PT1230b ULT-SEPH, claim ult.vfx.screen-fill: a screen kind, derive_common walks its script)
        const u64 id = (u64)(ev->args[2] & 0xFF) << 32 | ev->args[1];
        { const f32 z[3] = { 0, 0, 0 }; life_line(u, ev, op == UFX_REQ_SCREEN ? "req_screen" : "remove_screen", "status", "", id, 0, z, z, fbits(ev->args[5])); }
        if (op == UFX_REQ_SCREEN) {
            const bool found = !art && scr_start(u, w, e, ent, id, ev->tick);
            if (g_ult_audit) ult_audit_note(UA_EFFECT, found ? UA_REALISED : UA_UNRESOLVED, "", 0, "req_screen", id, "lua");
            return;
        }
        scr_remove(u, fi, id, ev->tick, fbits(ev->args[5]));
        return;
    }
    if (op == UFX_REQ_COMMON || op == UFX_REMOVE_COMMON) {   // (PB-E2-LU: a common effect kind, derive_common walks its script)
        const u64 id = (u64)(ev->args[2] & 0xFF) << 32 | ev->args[1];
        if (art || ent >= 32) return;
        { const f32 z[3] = { 0, 0, 0 }; life_line(u, ev, op == UFX_REQ_COMMON ? "req_common" : "remove_common", "status", "", id, 0, z, z, 0.0F); }
        bool had = false;
        for (u32 k = 0; k < sizeof u->com / sizeof u->com[0]; k++)
            if (u->com[k].on && u->com[k].ent == ent && u->com[k].id == id) {
                had = true;
                if (op == UFX_REMOVE_COMMON) u->com[k].on = 0;
            }
        if (op == UFX_REMOVE_COMMON) {
            if (had) { u->col[ent][0].on = 0; if (!SM_ENV_ONCE("SM_ULTFX_OLDCOMEND")) u->col[ent][1].on = 0; }   // (its flash and its burn colour end with it)
            return;
        }
        if (had) {   // (asked again while it runs: it runs on; the grab immunity's count starts over: ult.vfx.invalid-capture-end)
            for (u32 k = 0; k < sizeof u->com / sizeof u->com[0]; k++)
                if (u->com[k].on && u->com[k].ent == ent && u->com[k].id == id) u->com[k].asked = ev->tick;
            return;
        }
        const UltChar *c = ult_char(w, e);
        const bool found = com_start(u, w, e, ent, id, ev->tick, 0);
        if (g_ult_audit) ult_audit_note(UA_EFFECT, found ? UA_REALISED : UA_UNRESOLVED, c ? c->base.name : "", 0, "req_common", id, "lua");
        return;
    }
    // the requester's package: the fighter's own (a weapon's: its owner's), then ef_common (spawn_script)
    const Entity *oe = art ? world_entity((World *)w, e->art.spawner) : e;
    s32 pk = -1;
    if (oe && oe->kind == SM_KIND_FIGHTER && oe->game == SM_GAME_ULTIMATE) {
        const UltChar *oc = ult_char(w, oe);
        if (oc->base.kind >= 0 && oc->base.kind < ULT_NKINDS) pk = pkg_find(u, kUltKindNames[oc->base.kind]);
    }
    if (op == UFX_REQ && (fl & UFX_F_PKG) && ev->nargs > UFX_NARGS + 1 && (s32)ev->args[UFX_NARGS + 1] >= 0 && ev->args[UFX_NARGS + 1] < ULT_NKINDS)
        pk = pkg_find(u, kUltKindNames[ev->args[UFX_NARGS + 1]]);   // (another fighter's package: Witch Time's effects on the attacker, ult_fxreq.h UFX_F_PKG)
    SimEvent t = *ev;
    memset(t.args, 0, sizeof t.args);
    t.kind = UVFX_EV_EFFECT;
    u32 kind = UC_EFFECT, flags = UF_FXREQ | (art ? UF_ART : 0);
    if (op == UFX_REQ) {
        flags |= (fl & UFX_F_FOLLOW ? UF_FOLLOW : 0) | (fl & UFX_F_WORLD ? UF_WORLD : 0);
        for (u32 k = 1; k <= 11; k++) t.args[k] = ev->args[k];
        if (!fbits(t.args[11])) t.args[11] = 0x3F800000u;   // (size 0: 1)
        {   // (a variation's base, Egg Lay's shell pieces: the costume's effect, as the scripts' EFFECT_VARIATION; claim ult.vfx.effect-variation)
            const u64 h0 = (u64)ev->args[1] | (u64)(ev->args[2] & 0xFFu) << 32, h1 = variation_effect(u, w, e, h0);
            if (h1 != h0) t.args[1] = (u32)h1, t.args[2] = (u32)(h1 >> 32);
        }
    } else if (op == UFX_SYNC_INIT || op == UFX_SET_ZOFF || op == UFX_NO_ROFF || op == UFX_POST_LINE || op == UFX_POST_LINE_OFF) {   // (PB-U-FXNAT: UC_LASTOP's layout)
        kind = UC_LASTOP;
        t.args[4] = op == UFX_SYNC_INIT ? LO_SYNC : op == UFX_SET_ZOFF ? LO_ZOFF : op == UFX_NO_ROFF ? LO_NOROFF : op == UFX_POST_LINE ? LO_POSTLINE : LO_POSTLINE_OFF;
        t.args[1] = ev->args[1], t.args[2] = ev->args[2];
        t.args[5] = op == UFX_POST_LINE_OFF ? bitsf((f32)(s32)ev->args[1]) : ev->args[5];   // (remove_post_effect_line's first argument is its fade in frames)
    } else if (op == UFX_KILL_KIND || op == UFX_KILL_HANDLE || op == UFX_REMOVE_TIME) {   // (remove_time: the effect ends once its emitters ran out, a soft kill)
        kind = UC_OFF_KIND, flags |= (fl & UFX_F_SOFT) || op == UFX_REMOVE_TIME ? UF_SOFT : 0;
        t.args[1] = ev->args[1], t.args[2] = op == UFX_KILL_KIND || op == UFX_REMOVE_TIME ? ev->args[2] : 0;
        if (op == UFX_KILL_HANDLE && (fl & UFX_F_SOFT)) t.args[5] = ev->args[5];   // (REMOVE(handle, frames): the frames, claim ult.vfx.flyroll-remove)
    } else if (op == UFX_DETACH_KIND || op == UFX_DETACH_HANDLE) {
        kind = UC_DETACH;
        t.args[1] = ev->args[1], t.args[2] = op == UFX_DETACH_KIND ? ev->args[2] : 0;
    } else {
        return;
    }
    t.args[0] = kind | flags << 8;
    t.args[12] = (u32)pk;
    t.nargs = 13;
    const u32 user0 = fi->user;
    spawn_script(u, fi, &t, w, age);
    if (op == UFX_REQ && (fl & UFX_F_TAG) && ev->nargs > UFX_NARGS && fi->user && fi->user != user0 && fi->user <= UV_INST)
        u->inst[fi->user - 1].key = ev->args[UFX_NARGS];   // (the requester's own handle for it: its set / kill ops name that, ult_fxreq.h UFX_F_TAG)
    // A tagged request of a looping handle (flag 0x100) stands, its emitters starting over, until the requester kills it by its handle: Witch Time's
    // bayonetta_witchtime_slow on the attacker stands from 364 to its kill at 455 in the Eden frames of sp_bayonetta_wt40_smash (ours went out after its
    // set's first run, about 25 frames; claim ult.bayonetta.witch-time-fx)
    if (op == UFX_REQ && (fl & UFX_F_TAG) && fi->user && fi->user != user0 && fi->user <= UV_INST) {
        UvInst *ti = &u->inst[fi->user - 1];
        if (ti->used && (u->pkg[ti->pkg].eff->h[ti->handle].flags & 0x100) && ti->loopk != 2)
            ti->end = 0x7FFFFFFFu, ti->loopk = 2, ti->tail = (u16)up_set_tail(u->pkg[ti->pkg].eff, ti->set);
    }
    // a looping set with a model, requested by the status code, stands until the code kills it (as the rails' sets, ult_vfx_pkrail.inc; claim ult.vfx.loop-handle): Cloud's Limit
    // gauge cursor and MAX bar stand to their kill 60 frames after the charge, sp_cloud_limit_gaugefx 1105 (PT-U-UI, claim ult.cloud.limit-gauge-fx); they ended with their clip
    if (op == UFX_REQ && !art && ent < 32 && u->last[ent] >= 0 && u->inst[u->last[ent]].used && u->inst[u->last[ent]].fxreq && u->inst[u->last[ent]].mdl && (u->pkg[u->inst[u->last[ent]].pkg].eff->h[u->inst[u->last[ent]].handle].flags & 0x100))
        u->inst[u->last[ent]].end = 0x7FFFFFFFu;
    if (op == UFX_REQ && !art && ent < 32 && u->lrate[ent] > 0.0F && u->last[ent] >= 0 && u->inst[u->last[ent]].used && u->inst[u->last[ent]].fxreq)
        u->inst[u->last[ent]].lrate = u->lrate[ent], u->lrate[ent] = 0.0F;   // (PB-U-FXNAT: preset_lifetime_rate_partial, for the next request alone; PB-U-LAUNCHFX2: drawn, claim ult.vfx.life-rate)
}

#include "ult_vfx_pkrail.inc"

// A fire, electric or purple hit's repeating damage effect on the victim (derive_burns), scheduled at the hit; also for a hit that asks no set
// (claim ult.vfx.no-hitlag-no-set: Sephiroth's pummel draws no spark yet its SYS_DAMAGE_PURPLE repeats)
// A hit's optional effect (claim ult.vfx.optional-hit-effect, PB-E4-PM): the attacker's AttackModule::set_optional_hit_effect for the box that hit (its game
// script, ult_wmodel_optional_hit_effect) asks that effect besides the set, at the set's place, unturned, size 1: Pyra's forward smash explosion. The
// attacker and its box are this tick's hit-log contact on the victim.
static void hit_optional(UltVfx *u, const SimEvent *ev, const World *w, Vec3 pos, u32 age, const f32 hofs[3])
{
    if (!w || ev->kind != VFXH_EV_HIT) return;
    for (u32 k = 0; k < w->hitlog.n; k++) {
        const HitEvent *he = &w->hitlog.ev[k];
        if (he->kind != SM_HEV_HIT || he->victim != ev->entity || he->attacker < 0 || he->attacker >= w->nentities) continue;
        const Entity *atk = &w->entities[he->attacker];
        u64 eff = ult_wmodel_optional_hit_effect(w, atk, he->hitbox);
        // PB-W-UFX-WEAPONS (claim ult.inkling.ink-hit-effect): a hit with collision_attr_ink_hit asks INKLING_SPLASHOOTER_HIT on the victim at the contact, turned a quarter
        // about y (ref: main+0x6c18b8, the victim's hit callback's switch on the attr: y = pi / 2 x an lr argument; -pi / 2 with the attacker facing left, taken as the
        // attacker's facing), beside the hit set. SM_ULTFX_NOINKHIT=1: none.
        f32 rot[3] = { 0, 0, 0 };
        if (!eff && ev->nargs >= 9 && ev->args[7] == 0x9c2f9aa4u && !SM_ENV_ONCE("SM_ULTFX_NOINKHIT")) {
            eff = 0x17f8dcd76cull;   // inkling_splashooter_hit
            rot[1] = atk->posture.facing < 0 ? -90.0F : 90.0F;
        }
        if (!eff) return;
        const UltChar *c = ult_char(w, atk);
        const s32 own = c && c->base.kind >= 0 && c->base.kind < ULT_NKINDS ? pkg_find(u, kUltKindNames[c->base.kind]) : -1;
        s32 pk = -1, h = -1;
        for (s32 t = 0; t < 2 && h < 0; t++) {
            pk = t == 0 ? own : pkg_find(u, "common");
            h = pk >= 0 && u->pkg[pk].eff ? ult_eff_find(u->pkg[pk].eff, eff) : -1;
        }
        const f32 po[3] = { pos.x, pos.y, pos.z };
        life_line_ofs(u, ev, "start", "hit", h >= 0 ? u->pkg[pk].eff->h[h].name : "", eff, 0, po, rot, 1.0F, hofs);   // (at the hit set's place: its random offset too)
        UvInst *in = h >= 0 ? inst_start(u, pk, h) : NULL;
        if (!in) return;
        in->pos = pos;
        in->scale = u->unit;
        in->age = age > VFX_MAX_CATCHUP ? VFX_MAX_CATCHUP : age;
        if (rot[1] != 0.0F) fxreq_set_rot(in, rot);
        return;
    }
}

// PB-W-UFX-MISSING (claim ult.vfx.own-hit-sets): Kazuya's and Sora's hits ask their own sets in place of the common ones. ref: main+0x934460 (Kazuya's hit-effect callback,
// next to FighterSpecializer_Demon): for the normal attrs (normal, turn, water, ink_hit, the fist_down ones, saving ...) demon_hit_normal_s / _m / _l and
// demon_hit_normal_shock_s / _m / _l by the request size's class; Sora's (main+0x126a4f0, beside FighterSpecializer_Trail) trail_hit_cut_s / _m and their shocks for a
// cut (his package has no L: M). The attacker is this tick's hit-log contact on the victim. Not modelled: Kazuya's electric hits (demon_hit_elec_s / _m with a normal
// set and shock beside them). True with the attacker's package and both names when the hit is one of these.
static bool own_hit_set(UltVfx *u, const SimEvent *ev, const World *w, const char *name, s32 *pk, char main_nm[32], char shock_nm[32])
{
    if (!w || ev->kind != VFXH_EV_HIT || !name || SM_ENV_ONCE("SM_ULTFX_NOOWNHITSET")) return false;
    const bool normal = !strncmp(name, "sys_hit_normal", 14) && !strstr(name, "shock"), cut = !strcmp(name, "sys_hit_cut");
    if (!normal && !cut) return false;
    for (u32 k = 0; k < w->hitlog.n; k++) {
        const HitEvent *he = &w->hitlog.ev[k];
        if (he->kind != SM_HEV_HIT || he->victim != ev->entity || he->attacker < 0 || he->attacker >= w->nentities) continue;
        const Entity *atk = &w->entities[he->attacker];
        const UltChar *c = atk->kind == SM_KIND_FIGHTER && atk->game == SM_GAME_ULTIMATE ? ult_char(w, atk) : NULL;
        if (!c || !c->base.name) return false;
        const bool demon = normal && !strcmp(c->base.name, "demon"), trail = cut && !strcmp(c->base.name, "trail");
        if (!demon && !trail) return false;
        u32 lv = 1;
        if (demon) lv = !strcmp(name, "sys_hit_normal_s") ? 0 : !strcmp(name, "sys_hit_normal_l") ? 2 : 1;
        else if (ev->nargs >= 10) (void)hit_req_size(w, ev, &lv);
        static const char kLv[3] = { 's', 'm', 'l' };
        const char l = trail && lv > 1 ? 'm' : kLv[lv > 2 ? 2 : lv];
        snprintf(main_nm, 32, "%s_%c", demon ? "demon_hit_normal" : "trail_hit_cut", l);
        snprintf(shock_nm, 32, "%s_%c", demon ? "demon_hit_normal_shock" : "trail_hit_cut_shock", l);
        *pk = c->base.kind >= 0 && c->base.kind < ULT_NKINDS ? pkg_find(u, kUltKindNames[c->base.kind]) : -1;
        return *pk >= 0 && ult_eff_find(u->pkg[*pk].eff, ult_hash40(main_nm)) >= 0;
    }
    return false;
}

static bool burn_fit(void)
{
    static int fit = -1;
    if (fit < 0) fit = SM_ENV_ONCE("SM_ULTFX_BURNFIT") != NULL;
    return fit != 0;
}

static void hit_burn(UltVfx *u, const SimEvent *ev, const char *name, const World *w)
{
    if (!burn_fit()) return;   // (claim ult.vfx.elem-hit-common: hit_elem_common asks the common kinds, uv_spawn)
    if (!name) return;
    if (ev->kind == VFXH_EV_HIT && (!strncmp(name, "sys_hit_fire", 12) || !strncmp(name, "sys_hit_elec", 12) || !strncmp(name, "sys_hit_purple", 14))) {
        const u32 bkind = name[8] == 'p' ? 2U : name[8] == 'e' ? 1U : 0U;
        if (bkind != 2) ult_bodyfx_hit_len(ev->entity, ev->tick, name[8] == 'e', (name[8] == 'e' ? 8U : 4U) * (ev->nargs < 10 ? 3U : vcommon_burn_count(name[8] == 'e', fbits(ev->args[9]))));   // (round 31c)
        bool dup = false;
        for (u32 k = 0; k < 8; k++) dup |= u->burn[k].used && u->burn[k].ent == ev->entity && u->burn[k].start == ev->tick;
        for (u32 k = 0; k < 8 && !dup; k++)   // (claim ult.vfx.burn-launched: a new hit restarts the victim's burn: the older schedule ends)
            if (u->burn[k].used && u->burn[k].ent == ev->entity && u->burn[k].elec == bkind && u->burn[k].start != ev->tick && !SM_ENV_ONCE("SM_ULTFX_NOBURNL")) u->burn[k].used = false;
        for (u32 k = 0; k < 8 && !dup; k++)
            if (!u->burn[k].used) {
                // (the repeat count is NOT the victim's hitstun: tried 2 + stun / 4, which fits ike and not Sora's fire at stun 19; round 30b, claim ult.vfx.burn-length)
                u->burn[k] = (struct UvBurn){ true, ev->entity, ev->tick, bkind, bkind == 2 || ev->nargs < 10 ? 0 : vcommon_burn_count(bkind == 1, fbits(ev->args[9])), vburn_victim_stun(w, ev->entity) };   // (round 31c, claim ult.vfx.burn-count)
                break;
            }
    }
}

static void uv_spawn(void *self, FxInst *fi, const World *w, u32 age)
{
    UltVfx *u = self;
    const SimEvent *ev = &fi->ev;
    u->st.spawned++;
    // PB-W-UFX-TINT: the house's events (hits, shields, clanks, dust, KOs: vfx_house_derive) are stamped with the host's step counter, the sim's own with the
    // World's (uv_world_step). The app's session runs about 30 ticks ahead of its World, so every hit-derived start (the element kinds' req_common and their
    // FLASH / BURN_COLOR, the body tint, the hit sets' bone places from the history) sat 30 ticks in the future: derive_common ended the element kinds before
    // their first frame, so no fighter ever took the fire / electric / darkness / aura colour in the app (ultimatesim, whose two clocks agree, showed them).
    // `w` is the World right after the step that emitted the event: its step is the event's tick on the World's clock. SM_ULTFX_HOSTTICK=1: the old stamp.
    SimEvent wev;
    if (w && w->tick && ev->kind >= VFXH_EV_HIT && ev->kind <= VFXH_EV_KO && !SM_ENV_ONCE("SM_ULTFX_HOSTTICK")) {
        wev = *ev;
        wev.tick = w->tick - 1;
        ev = &wev;
    }
    if (ev->kind == UVFX_EV_EFFECT) {
        if (w && !SM_ENV_ONCE("SM_ULTFX_ONLY_HIT")) spawn_script(u, fi, &fi->ev, w, age);
        return;
    }
    if (ev->kind == ULT_EV_FX) {
        if (w && !SM_ENV_ONCE("SM_ULTFX_ONLY_HIT")) fxreq_spawn(u, fi, w, age);
        return;
    }
    if (ev->kind == VFXH_EV_KO) return;   // (status_fx plays the KO: the blast line and the scorer's aura)
    if (ev->kind == VFXH_EV_SHIELD) {
        // a hit on a shield (log: the mark at the contact, three glow sets on the shield's joint)
        const f32 z[3] = { 0, 0, 0 };
        s32 pk = pkg_find(u, "common");
        // a parry (claim ult.guard.parry; the game's log of shield_parry_act 391): the hit code asks SYS_JUST_SHIELD_HIT at the contact in place of the guard mark and SYS_GROUND_SHOCKWAVE
        // at the fighter's feet, and no shield damage sets (GuardDamage's init asks them only off a just shield); SYS_JUST_SHIELD and the flash are the interpreted status code's
        bool fl = false;
        const Entity *pv = w && ev->entity >= 0 && ev->entity < (s32)w->nentities ? &w->entities[ev->entity] : NULL;
        if (pv && pv->kind == SM_KIND_FIGHTER && pv->game == SM_GAME_ULTIMATE && ult_cext(pv)->status == UST_GUARD_DAMAGE && ult_wk_get_flag(ult_cext(pv), 0x2100000Eu, &fl) && fl) {
            static const char *const kParry[2] = { "sys_just_shield_hit", "sys_ground_shockwave" };
            for (u32 q = 0; q < 2; q++) {
                const f32 at[3] = { q ? pv->posture.pos.x : fbits(ev->args[1]), q ? pv->posture.pos.y : fbits(ev->args[2]), q ? pv->posture.pos.z : fbits(ev->args[3]) };
                const u64 hq = ult_hash40(kParry[q]);
                s32 hh = pk >= 0 ? ult_eff_find(u->pkg[pk].eff, hq) : -1;
                life_line(u, ev, "start", "shield", kParry[q], hq, 0, at, z, 1.0F);
                UvInst *pi = hh >= 0 ? inst_start(u, pk, hh) : NULL;
                if (!pi) continue;
                pi->pos = (Vec3){ at[0], at[1], at[2] };
                pi->scale = u->unit;
                pi->age = age > VFX_MAX_CATCHUP ? VFX_MAX_CATCHUP : age;
                if (!q) { fi->user = (u32)(pi - u->inst) + 1; pi->cause = fi->user; }
            }
            return;
        }
        s32 h = pk >= 0 ? ult_eff_find(u->pkg[pk].eff, ult_hash40("sys_guard_mark")) : -1;
        life_line(u, ev, "start", "shield", "sys_guard_mark", ult_hash40("sys_guard_mark"), 0, (const f32[3]){ fbits(ev->args[1]), fbits(ev->args[2]), fbits(ev->args[3]) }, z, 1.0F);
        UvInst *mk = h >= 0 ? inst_start(u, pk, h) : NULL;
        if (mk) {
            mk->pos = (Vec3){ fbits(ev->args[1]), fbits(ev->args[2]), fbits(ev->args[3]) };
            mk->scale = u->unit;
            mk->age = age > VFX_MAX_CATCHUP ? VFX_MAX_CATCHUP : age;
            fi->user = (u32)(mk - u->inst) + 1;
            mk->cause = fi->user;
        }
        if (vstun_shield_broke(w, ev->entity)) return;   // (round 33d, claim ult.vfx.shield-break-hit: the hit that breaks the shield asks no SYS_SHIELD_DAMAGE sets)
        if (w && ev->entity >= 0 && ev->entity < (s32)w->nentities && w->entities[ev->entity].kind == SM_KIND_FIGHTER && w->entities[ev->entity].game == SM_GAME_ULTIMATE && !ult_vfx_guard_glow((u32)ult_cext(&w->entities[ev->entity])->status)) return;   // (claim ult.vfx.special-shield-sets)
        start_on_bone(u, w, ev, "sys_shield_damage", ev->entity, 0x054f934137ull, 1.0F, true, age);
        start_on_bone(u, w, ev, "sys_shield_damage2", ev->entity, 0x054f934137ull, 0.1F, true, age);
        start_on_bone(u, w, ev, "sys_shield_damage3", ev->entity, 0x054f934137ull, 0.1F, true, age);
        return;
    }
    const char *name = house_name(ev, w);
    if (ev->kind == VFXH_EV_HIT && ev->nargs >= 9 && vstun_attr_none(ev->args[7]) && !SM_ENV_ONCE("SM_W33D_NOHITNONE")) {   // (round 33d, claims ult.vfx.hit-none, ult.vfx.bind-star: Disable's hit has no spark set, the ball's star plays at the contact)
        u->vstun_bind = (VstunBind){ true, ev->tick, { fbits(ev->args[1]), fbits(ev->args[2]), fbits(ev->args[3]) }, ev->entity };
        return;
    }
    if (ev->kind == VFXH_EV_HIT && ev->nargs >= 9 && ev->args[7] == ULT_ATTR_NO_HIT_SET) return;   // (no attribute: a disable_hitlag weapon box's ghost)
    // claim ult.vfx.weapon-no-hit-set: Cloud's Blade Beam asks no ef_common hit set (its own hit effect is its kWeapons row's), but the fighter's hit-effect
    // callback still asks the sweat by its attribute (cutup; claim ult.vfx.hit-sweat): only the sweat below runs for it
    const bool wave_noset = ev->kind == VFXH_EV_HIT && ev->nargs >= 9 && (ev->args[8] & ULT_HIT_WEAPON_NO_SET);
    if (ev->kind == VFXH_EV_HIT && ult_vfx_krool_guard_mark(u, w, ev, age)) return;   // (claim ult.vfx.krool-guard-mark)
    if (ev->kind == VFXH_EV_HIT && ev->nargs >= 9 && (ev->args[8] & ULT_HIT_NO_SET) && !wave_noset) {   // (claim ult.vfx.no-hitlag-no-set)
        // MU-FXB (claim ult.vfx.no-set-zero-damage): a no-set box that deals nothing (Pac-Man's hydrant water, damage 0) asks no damage blink either: in the game's
        // frames Pac-Man riding the jet keeps his colours (sp_pacman_art 756 / 760) where ours washed him white every record. SM_ULTFX_ZERODMGBLINK=1: asked as before.
        static int zblink = -1;
        if (zblink < 0) zblink = SM_ENV_ONCE("SM_ULTFX_ZERODMGBLINK") != NULL;
        if (!zblink && ev->nargs >= 10 && fbits(ev->args[9]) == 0.0F) return;
        if (!burn_fit()) hit_elem_common(u, ev, w);
        hit_burn(u, ev, name, w);
        return;
    }
    if (ev->kind == VFXH_EV_HIT && ult_vfx_invincible_mark(u, w, ev, age)) return;
    if (!burn_fit()) hit_elem_common(u, ev, w);   // (the victim's damage-effect callback, whatever the set: claim ult.vfx.elem-hit-common)   // (claim ult.vfx.invincible-hit-mark; a box that asks no set asks no mark either: Dark Pit's Orbitars' push on a getup-invincible Mario, fx sweep pitb/db 3168)
    if (ev->kind == VFXH_EV_HIT && SM_ENV_ONCE("SM_ULTFX_HITNAME")) name = SM_ENV_ONCE("SM_ULTFX_HITNAME");   // (calibration)
    if (ev->kind == VFXH_EV_HIT && name && !strcmp(name, "sys_damage_paralysis")) {
        // claim ult.vfx.paralyze-hit: the game's request sits at the victim's body centre (-33.9, 9.5 for Fox standing at x -34), not at the hit's contact point
        // (size 1.0 as the game asks; the old 2.5 was a by-eye draw fit like the shield break's SYS_HIT_ELEC, dropped by PB-X-HITFX: SM_W30B_PARA=2.5 for the old)
        UvInst *pi = start_on_bone(u, w, ev, name, ev->entity, 0x035dbfe258ull, envf("SM_W30B_PARA", 1.0F), false, age);
        if (pi) fi->user = (u32)(pi - u->inst) + 1, pi->cause = fi->user;
        return;
    }
    if (SM_ENV_ONCE("SM_ULTFX_LOG")) fprintf(stderr, "ultfx: tick %u kind 0x%x %s age %u size %.2f pos %.2f %.2f %.2f\n", ev->tick, ev->kind, name ? name : "-", age, (double)fbits(ev->args[4]), (double)fbits(ev->args[1]), (double)fbits(ev->args[2]), (double)fbits(ev->args[3]));
    // PB-X-HITFX (claim ult.vfx.hit-dir): the game's frame for the cut / sting sets and the cut and normal shocks, worked out at the hit (ult_hitdir.c): args 10 .. 12
    const bool hrot = ev->kind == VFXH_EV_HIT && ev->nargs >= 13;
    const f32 hq[3] = { hrot ? fbits(ev->args[10]) : 0.0F, hrot ? fbits(ev->args[11]) : 0.0F, hrot ? fbits(ev->args[12]) : 0.0F };
    const f32 hdeg[3] = { hq[0] * 57.29578F, hq[1] * 57.29578F, hq[2] * 57.29578F };
    const bool hrot_main = hrot && name && (!strcmp(name, "sys_hit_cut") || !strncmp(name, "sys_hit_sting", 13));
    u32 hlv;
    const f32 hsz = ev->kind == VFXH_EV_HIT && ev->nargs >= 10 && !SM_ENV_ONCE("SM_ULT_OLDHITSIZE") ? hit_req_size(w, ev, &hlv) : fbits(ev->args[4]);   // (--fx-out: the request's size for a hit)
    f32 hofs[3] = { 0.0F, 0.0F, 0.0F };
    if (ev->kind == VFXH_EV_HIT && ev->nargs >= 9) hit_rand_ofs(w, ev, hofs);   // (PB-U-WFX, claim ult.vfx.hit-rand-ofs)
    const bool was_cut = ev->kind == VFXH_EV_HIT && name && !strcmp(name, "sys_hit_cut"), was_normal = ev->kind == VFXH_EV_HIT && name && !strncmp(name, "sys_hit_normal", 14);
    const char *shock_cut = "sys_hit_cut_shock", *shock_normal = "sys_hit_normal_shock";
    s32 own_pk = -1;
    char own_m[32], own_s[32];
    const bool own = !wave_noset && own_hit_set(u, ev, w, name, &own_pk, own_m, own_s);   // (Kazuya's / Sora's own sets: the attacker's package)
    if (own) {
        if (was_cut) shock_cut = own_s;
        else shock_normal = own_s;
        name = own_m;
    }
    // claim ult.vfx.hit-rotz-roll: the set's request rotation (0, 0, 2 pi r), r a draw of the hit (ours: a hash of it; the game's: its effect RNG) for the sets not framed
    // by the hit's direction; the hand-made hit drawer turns the set's star / wedge / flash lines by it (ult.vfx.hit-rotz). SM_ULTFX_NOHITROLL=1: the instance's own pick.
    const bool hroll = ev->kind == VFXH_EV_HIT && !hrot_main && !wave_noset && ult_vfx_hit_set_rolls(name) && !SM_ENV_ONCE("SM_ULTFX_NOHITROLL");
    const f32 hrz = hroll ? ult_vfx_hit_rotz(ev->tick, (u32)ev->entity, ev->seq) : 0.0F;
    if (!wave_noset) {
        const f32 po[3] = { fbits(ev->args[1]) + hofs[0], fbits(ev->args[2]) + hofs[1], fbits(ev->args[3]) + hofs[2] }, z0[3] = { 0, 0, 0 }, zr[3] = { 0, 0, hrz * 57.29578F };
        const f32 *z = hrot_main ? hdeg : hroll ? zr : z0;
        const char *src = ev->kind == VFXH_EV_HIT ? "hit" : ev->kind == VFXH_EV_SHIELD ? "shield" : ev->kind == VFXH_EV_LAND ? "land" : ev->kind == VFXH_EV_DASH ? "dash" : "house";
        char lo2[64];
        snprintf(lo2, sizeof lo2, "%s", name ? name : "");
        life_line_roll(u, ev, "start", src, name ? name : "", name ? ult_hash40(lo2) : 0, 0, po, z, hsz, ev->kind == VFXH_EV_HIT ? hofs : NULL, hroll);
    }
    // claim ult.vfx.hit-sweat (PB-W-UFX-SWEAT, the hit-effect callback main 0x6c1590 lifted): a hit of one of thirteen attributes (ult_vfx_sweat_attr) on a
    // FIGHTER_SKIN_KIND_BIO victim asks SYS_HIT_SWEAT on the victim at the spark's place (the contact plus the same random offset), rotation (0, f2 (-pi/2), 0) with
    // f2 the hit's side, size 1, when a draw of the game's effect RNG is 0 modulo bio_disp_prob (4). Our draw is a hash of the hit (the game's RNG is not kept);
    // every chance is logged ("chance" in --fx-out) so the fx sweep compares the game's sweats against the hits that could ask one. SM_ULTFX_NOSWEAT=1: none.
    if (ev->kind == VFXH_EV_HIT && ev->nargs >= 9 && ult_vfx_sweat_attr(ev->args[7]) && !SM_ENV_ONCE("SM_ULTFX_NOSWEAT") && pkg_find(u, "common") >= 0) {
        const s32 pks = pkg_find(u, "common");
        const Entity *sv = w && ev->entity >= 0 && ev->entity < (s32)w->nentities ? &w->entities[ev->entity] : NULL;
        const bool ultv = sv && sv->kind == SM_KIND_FIGHTER && sv->game == SM_GAME_ULTIMATE;
        const int skin = ultv ? (int)ult_param_hash(w, sv, ult_hash40("skin_kind"), 0) : 0;
        const int prob = ultv ? (int)ult_cp(w, sv, "bio_disp_prob") : 4;
        // the side f2 (ult_hitdir.c ult_vfx_hit_side) from the hit log's event of this victim this tick; else the plain hit frame's y, else the launch's
        f32 f2 = fbits(ev->args[5]) > 0.0F ? -1.0F : 1.0F;
        if (hrot && hq[0] == 0.0F && fabsf(fabsf(hq[1]) - 1.5707964F) < 1.0e-4F) f2 = hq[1] > 0.0F ? -1.0F : 1.0F;
        for (u32 k = 0; w && age == 0 && k < w->hitlog.n; k++) {
            const HitEvent *he = &w->hitlog.ev[k];
            if (he->kind != SM_HEV_HIT || he->victim != ev->entity) continue;
            const Entity *at = he->attacker >= 0 && he->attacker < (s32)w->nentities && w->entities[he->attacker].kind != SM_KIND_NONE ? &w->entities[he->attacker] : NULL;
            f2 = ult_vfx_hit_side(w, he, at, sv, (Vec2){ fbits(ev->args[5]), fbits(ev->args[6]) });
            break;
        }
        const f32 sr[3] = { 0.0F, f2 * -90.0F, 0.0F }, sp[3] = { fbits(ev->args[1]) + hofs[0], fbits(ev->args[2]) + hofs[1], fbits(ev->args[3]) + hofs[2] };
        const u32 draw = SM_ENV_ONCE("SM_ULTFX_SWEATALL") ? 0u : ult_vfx_hit_hash(ev->tick, (u32)ev->entity, ev->seq, 3u);   // (SWEATALL: every chance, for a look)
        const u64 hsw = ult_hash40("sys_hit_sweat");
        if (skin == 0) sweat_line(u, ev, "chance", sp, sr, hofs);
        s32 hs = ult_vfx_sweat_roll(skin, prob, draw) ? ult_eff_find(u->pkg[pks].eff, hsw) : -1;
        UvInst *sh = hs >= 0 ? inst_start(u, pks, hs) : NULL;
        if (hs >= 0) sweat_line(u, ev, "start", sp, sr, hofs);
        if (sh) {
            sh->pos = (Vec3){ sp[0], sp[1], sp[2] };
            sh->scale = u->unit;
            sh->age = age > VFX_MAX_CATCHUP ? VFX_MAX_CATCHUP : age;
            sh->hasq = true, sh->q[0] = 0.0F, sh->q[1] = f2 * -1.5707964F, sh->q[2] = 0.0F;
        }
    }
    if (!name || !name[0] || wave_noset) return;
    const s32 pkc = pkg_find(u, "common");
    s32 pk = own ? own_pk : pkc;
    if (pk < 0) return;
    char lo[64];
    snprintf(lo, sizeof lo, "%s", name);
    s32 h = ult_eff_find(u->pkg[pk].eff, ult_hash40(lo));
    if (h < 0) {
        u->st.unknown++;
        return;
    }
    UvInst *in = inst_start(u, pk, h);
    if (!in) return;
    in->pos = (Vec3){ fbits(ev->args[1]) + hofs[0], fbits(ev->args[2]) + hofs[1], fbits(ev->args[3]) + hofs[2] };
    if (ev->kind == VFXH_EV_HIT) {
        Vec2 d = { fbits(ev->args[5]), fbits(ev->args[6]) };
        f32 l = sqrtf(d.x * d.x + d.y * d.y);
        if (l > 1e-4F) in->dir = (Vec2){ d.x / l, d.y / l };
        if (SM_ENV_ONCE("SM_ULTFX_HITDIR")) {   // calibration: the launch direction of the game's hit (x, y)
            f32 hx = 1.0F, hy = 0.0F;
            sscanf(SM_ENV_ONCE("SM_ULTFX_HITDIR"), "%f,%f", &hx, &hy);
            f32 hl = sqrtf(hx * hx + hy * hy);
            in->dir = (Vec2){ hx / hl, hy / hl };
        }
    }
    in->scale = u->unit;
    if (hrot_main) in->hasq = true, in->q[0] = hq[0], in->q[1] = hq[1], in->q[2] = hq[2];
    if (hroll) in->hzk = 1, in->hitz = hrz;
    if (ev->kind == VFXH_EV_HIT && w && ev->entity >= 0 && ev->entity < w->nentities && w->entities[ev->entity].kind == SM_KIND_FIGHTER && w->entities[ev->entity].game == SM_GAME_ULTIMATE) {
        s32 lg = ult_hitlag(ult_cext(&w->entities[ev->entity]));
        in->lag = (u8)(lg < 0 ? 0 : lg > 60 ? 60 : lg);
        in->end += in->lag;   // (the crawling particles outlast their life by the hitlag)
    }
    if (ev->kind == VFXH_EV_HIT && ev->nargs >= 10) {
        // the game's request size grows with the damage the victim took (claim ult.vfx.hit-size: 0.52 + 0.0308 d for normal sets, 0.45 + 0.0333 d for fire and electric)
        f32 d = fbits(ev->args[9]);
        // (round 30b: the ice sets take the fire / electric formula too, sp_popo_ice_hit 357: 0.597 at 4.41 %; the paralysis set is a plain 1.0)
        bool fe = !strncmp(name, "sys_hit_fire", 12) || !strncmp(name, "sys_hit_elec", 12) || !strncmp(name, "sys_hit_ice", 11);
        u32 lv_unused;
        in->scale = u->unit * (SM_ENV_ONCE("SM_ULT_OLDHITSIZE") ? (fe ? 0.45F + 0.0333F * d : 0.52F + 0.0308F * d) : hit_req_size(w, ev, &lv_unused));   // (PB-X-HITFX: the game's tables)
        if (!strcmp(name, "sys_damage_paralysis")) in->scale = u->unit * 1.0F;
        if (!strcmp(name, "sys_s_jump")) in->scale = u->unit * 1.0F;   // (PB-NOTES: Mario's up special's coin is asked at 1.0 on every hit, the last included: the game's log of sp_mario_up 382 .. 429; claim ult.vfx.coin)
        // claim ult.vfx.ice-hit-size (PB-W-UFX-SOFT2): the ice sets at the request size as the others. Round 30b's by-eye x 2.2 (from one frame, when the
        // shards were drawn by an older path) made SYS_HIT_ICE_S twice the game's in the draws (set matrix 0.597 in sp_popo_ice_hit 360 .. 368) and
        // whited out the screen. $SM_W30B_ICE=2.2: as before.
        if (!strncmp(name, "sys_hit_ice", 11)) in->scale *= envf("SM_W30B_ICE", 1.0F);
        // claim ult.vfx.hit-size-cap (round 30b): the request size stops growing: a 45 % critical cut asked 1.1 (the formula gives 1.9), a 37.8 % purple hit 1.3 (1.7); one hit each
        if (!strcmp(name, "sys_hit_cut") && in->scale > u->unit * 1.1F) in->scale = u->unit * 1.1F;   // (both caps are the tables' max now; kept for SM_ULT_OLDHITSIZE)
        if (!strcmp(name, "sys_hit_purple") && in->scale > u->unit * 1.3F) in->scale = u->unit * 1.3F;
        if (SM_ENV_ONCE("SM_ULTFX_HITSIZE")) in->scale = u->unit * (f32)atof(SM_ENV_ONCE("SM_ULTFX_HITSIZE"));   // (calibration: the request's size)
    }
    in->age = age > VFX_MAX_CATCHUP ? VFX_MAX_CATCHUP : age;
    fi->user = (u32)(in - u->inst) + 1;
    in->cause = fi->user;
    // (round 30b: the purple set repeats SYS_DAMAGE_PURPLE too, kind 2: sp_ganon_hit 418-495, every 7 ticks)
    hit_burn(u, ev, name, w);
    hit_optional(u, ev, w, in->pos, in->age, hofs);
    // the game asks for the normal hit's shock wave beside it (probe log: SYS_HIT_NORMAL_SHOCK with every SYS_HIT_NORMAL_*, claim ult.vfx.hit-shock)
    // claim ult.vfx.ice-shock (round 30b, sp_popo_ice_hit 357-364): every ice hit also asks for SYS_HIT_ICE_SHOCK at the same place and size, rotation (0, -+pi/2, 0)
    // (the sign alternated -, +, -, - over four hits of one launch direction: taken from the launch direction here, a guess)
    // claim ult.vfx.cut-shock (round 30b): every cut hit asks for SYS_HIT_CUT_SHOCK at the same place, rotation and size (sp_chrom_hit, sp_cloud_hit, sp_shulk_air_slash_hit, the critical)
    if (was_cut) {
        s32 hs = ult_eff_find(u->pkg[pk].eff, ult_hash40(shock_cut));
        UvInst *sh = hs >= 0 ? inst_start(u, pk, hs) : NULL;
        if (sh) {
            const f32 z[3] = { 0, 0, 0 };
            life_line_ofs(u, ev, "start", "hit", shock_cut, ult_hash40(shock_cut), 0, (const f32[3]){ in->pos.x, in->pos.y, in->pos.z }, hrot ? hdeg : z, hsz, hofs);
            sh->pos = in->pos;
            sh->dir = in->dir;
            sh->scale = in->scale;
            sh->age = in->age;
            if (hrot) sh->hasq = true, sh->q[0] = hq[0], sh->q[1] = hq[1], sh->q[2] = hq[2];
        }
    }
    if (ev->kind == VFXH_EV_HIT && !strncmp(name, "sys_hit_ice", 11)) {
        s32 hs = ult_eff_find(u->pkg[pk].eff, ult_hash40("sys_hit_ice_shock"));
        UvInst *sh = hs >= 0 ? inst_start(u, pk, hs) : NULL;
        if (sh) {
            const f32 z[3] = { 0, in->dir.x > 0.0F ? 90.0F : -90.0F, 0 };   // (the rotation it is drawn with, below: the game's 36 in the fx sweep are all (0, -pi / 2, 0), hits launching left)
            life_line_ofs(u, ev, "start", "hit", "sys_hit_ice_shock", ult_hash40("sys_hit_ice_shock"), 0, (const f32[3]){ in->pos.x, in->pos.y, in->pos.z }, z, hsz, hofs);
            sh->pos = in->pos;
            sh->dir = in->dir;
            sh->scale = in->scale;
            sh->age = in->age;
            sh->hasq = true;
            sh->q[0] = 0.0F, sh->q[1] = in->dir.x > 0.0F ? 1.5707964F : -1.5707964F, sh->q[2] = 0.0F;
        }
    }
    if (was_normal) {
        s32 hs = ult_eff_find(u->pkg[pk].eff, ult_hash40(shock_normal));
        UvInst *sh = hs >= 0 ? inst_start(u, pk, hs) : NULL;
        if (sh) {
            const f32 z[3] = { 0, 0, 0 };
            life_line_ofs(u, ev, "start", "hit", shock_normal, ult_hash40(shock_normal), 0, (const f32[3]){ in->pos.x, in->pos.y, in->pos.z }, hrot ? hdeg : z, hsz, hofs);
            sh->pos = in->pos;
            sh->dir = in->dir;
            sh->scale = in->scale;
            sh->age = in->age;
            sh->hasq = true;   // the game's log: rot (2.85..2.97, -1.55, pi) on every jab hit (claim ult.vfx.shock-offset)
            sh->q[0] = 2.9F, sh->q[1] = -1.5707964F, sh->q[2] = 3.1415927F;
            if (in->dir.x > 0.0F) sh->q[0] = -sh->q[0] + 6.2831853F, sh->q[2] = 0.0F;   // (mirrored: a hit launching to the right)
            if (in->scale > u->unit) {   // claim ult.vfx.shock-axis-large: a large hit's request rotation is (0, -+pi/2, a), its axis the launch direction
                const f32 phi = atan2f(in->dir.y, in->dir.x);
                sh->q[0] = 0.0F;
                sh->q[1] = in->dir.x > 0.0F ? 1.5707964F : -1.5707964F;
                sh->q[2] = in->dir.x > 0.0F ? phi : phi - 3.1415927F;
            }
            if (hrot) sh->q[0] = hq[0], sh->q[1] = hq[1], sh->q[2] = hq[2];   // (the game's rule replaces both fits above, claim ult.vfx.hit-dir)
        }
    }
}

static void uv_cancel(void *self, FxInst *fi)
{
    UltVfx *u = self;
    if (fi->user > UV_SCR_USER && fi->user <= UV_SCR_USER + UV_SCR) {   // (a screen fill's entry: claim ult.vfx.screen-fill)
        u->scr[fi->user - UV_SCR_USER - 1].used = 0;
        fi->user = 0;
        return;
    }
    if (fi->user && fi->user <= UV_INST) {
        u->inst[fi->user - 1].used = false;
        u->st.cancelled++;
    }
    fi->user = 0;
}

static void aud_end(UltVfx *u, UvInst *in);

static UltVfx *s_scr_vfx;   // the presenter whose screen fills ult_vfx_screen reads: the last one stepped with a World

static void uv_step(void *self, const World *w)
{
    UltVfx *u = self;
    if (w) s_scr_vfx = u;
    if (!w) s_pup = u->pup;   // (no World: the puppet's, if any)
    pbnd_trail_step(u, w);   // (PB-NOTES-D)
    for (u32 i = 0; i < UV_INST; i++) {
        UvInst *in = &u->inst[i];
        if (!in->used) continue;
        if (in->art && in->follow) {   // a weapon's followers go with it
            Vec3 pp;
            if (!inst_place(in, w, &pp)) {
                in->used = false;
                continue;
            }
            // (PB-MARIO-B: not on the request's own step: a weapon made this tick still stands on its owner's place there (Mario's fireball at his feet,
            // 9 units behind the hand it leaves from: the game's first record already has it at the hand), and every slot of the trail took that place)
            if (!in->fresh || (!in->trn && SM_ENV_ONCE("SM_ULTFX_TRSEED0"))) {
                if (!in->trn) for (u32 j = 0; j < 24; j++) memcpy(in->trail[j], &pp, sizeof(f32) * 3);
                else memmove(in->trail[1], in->trail[0], sizeof in->trail - sizeof in->trail[0]);
                in->trail[0][0] = pp.x, in->trail[0][1] = pp.y, in->trail[0][2] = pp.z, in->trn = 1;
            }
        }
        if (in->bone == UV_BONE_ARTJ && in->follow && !in->fresh && artj_gone(in, w)) {   // (the effect-only article is gone: its effects go with it)
            in->used = false;
            continue;
        }
        if (in->fresh && !SM_ENV_ONCE("SM_ULTFX_STALE")) { in->fresh = false; continue; }
        if (in->hold1) { in->hold1 = 0; continue; }   // (claim ult.vfx.entry-request-late: its age 0 drawn a tick later)
        // PB-U-PTCL2 (claim ult.vfx.hitstop-rate): a fighter's own requests crawl through its hit stop. FOX_REF_START's emitters step their clock by 0.02273
        // (1 / 44) a frame on the ten frames Fox's reflector start holds him against the fighter it hit (set block words 10 / 11, clock 1 .. 1.205), then by 1
        // again; the hit's own set (asked in the world by the other port) runs at 1 throughout. SM_ULTFX_NOSTOPRATE=1: the full rate as before.
        // PT1231 ULT-WRAP (claim ult.vfx.hitstop-creep): through a stop the fighter's motion creeps through (stop_hit_total above 0) the clock creeps as his motion
        // does, by rate / (4 (total + 1)) a frame, and the frame after the stop steps it to one step past where the stop began: Banjo's neutral-air arcs 15 -> 15.083,
        // 15.167 -> 16 over a stop of 2 and 21 -> 21.017 .. over one of 14 (sp_buddy_nrm_nair 466 .. 490), Yoshi's jab arc (rate 1.5) 1.5 -> 1.531 .. 1.844 -> 3.0 over
        // 11 (sp_yoshi_nrm_jab 456 .. 468), Fox's reflector start's 1 / 44 over 10. The creep is drawn on top of the whole frames (the arc's streak crawls on through
        // the hit's freeze where ours stood still); the clock's whole frames do not move. SM_ULTFX_STOPCREEP=0: the constant 1 / 44 into the clock, as before.
        f32 stopk = 1.0F;
        bool creeps = false;
        if ((in->scr || in->fxreq) && !in->art && !in->amb && w) {
            static int nostop = -1, oldk = -1;
            if (nostop < 0) nostop = SM_ENV_ONCE("SM_ULTFX_NOSTOPRATE") != NULL;
            if (oldk < 0) oldk = envf("SM_ULTFX_STOPCREEP", 1.0F) == 0.0F;
            const s32 oe = in->sent >= 0 ? in->sent : in->ent;
            const Entity *fe = oe >= 0 && oe < w->nentities ? &w->entities[oe] : NULL;
            const UltExt *fx = !nostop && fe && fe->kind == SM_KIND_FIGHTER && fe->game == SM_GAME_ULTIMATE ? ult_cext(fe) : NULL;
            // (the ticks that start in the stop creep, as the motion does: the hit's own record steps whole, and so does the record whose stop ran out on it; the
            // stop's first record steps the arc's clock 0 -> 1.5 in the game, sp_yoshi_nrm_jab 456)
            const s32 prev = in->pstop;
            in->pstop = fx ? fx->stop_hit : 0;
            if (fx && !oldk && fx->stop_hit_total > 0) {
                if (prev > 0) creeps = true, in->crawl += in->rate / (4.0F * ((f32)fx->stop_hit_total + 1.0F));
            } else if (fx && fx->stop_hit > 0) stopk = ult_vfx_hitstop_rate();
        }
        if (!creeps) in->crawl = 0.0F, in->facc += in->rate * stopk;
        while (in->facc >= 1.0F) in->age++, in->facc -= 1.0F;
        if (in->gpend) emodel_rig_due(u, in);   // (PB-W-UFX-MODELS2: a group element whose frame has come)
        // (PT1219: the weapon's looping handle loses its weapon (detached, or the weapon gone): its emission stops and it ends after its tail, as an endless one's;
        //  kept looping it stood where the weapon left it, Byleth's Shadow Flare beam for 1833 frames, fuzz xg_ult_flare_foreign_victim)
        if (in->loopk == 2 && !in->follow) in->loopk = 0, in->stopa = in->stopa ? in->stopa : in->age + 1, in->end = in->age + in->tail;
        if (in->astop && !in->stopa && w) {   // (the squid's status changed: claim ult.vfx.squid-follow-status-end)
            const Entity *ae = in->ent >= 0 && in->ent < w->nentities ? &w->entities[in->ent] : NULL;
            if (!ae || ae->kind != SM_KIND_ARTICLE || ae->art.kind != ULT_WK_INKLING_SQUID || ult_cart(ae)->status != in->ast) in->loopk = 0, in->stopa = in->age + 1, in->end = in->age + in->tail;
        }
        if ((in->endless || in->sstop) && !in->stopa) {   // (the game's kill_all at each status change: the emission stops, the live particles run out)
            const Entity *fe = w && in->sent >= 0 && in->sent < w->nentities ? &w->entities[in->sent] : NULL;
            bool chg;
            if (pup_ent(w, in->sent)) chg = s_pup->status != in->sst;   // (the puppet's: its status count)
            else chg = !fe || fe->kind != SM_KIND_FIGHTER || fe->game != SM_GAME_ULTIMATE || ult_cext(fe)->status != in->sst;
            if (chg) {
                in->stopa = in->age + 1;
                const u32 e2 = in->age + in->tail;
                if (in->endless || e2 < in->end) in->end = e2;   // (a one-shot set's own end stands when it comes sooner)
            }
        }
        if (in->immortal && w) {   // (PT1230: its fighter KO'd or gone: nothing kills it any more)
            const Entity *re = in->req_ent >= 0 && in->req_ent < w->nentities ? &w->entities[in->req_ent] : NULL;
            if (!re || re->kind != SM_KIND_FIGHTER || re->game != SM_GAME_ULTIMATE || ult_cext(re)->status == UST_DEAD) in->used = false;
        }
        if (in->age > in->end + 2 && !in->keep) in->used = false;
        if (in->keep && !in->art && !in->gbg && w && (in->ent < 0 || in->ent >= w->nentities || w->entities[in->ent].kind != SM_KIND_FIGHTER)) in->used = false;   // (its fighter is gone; a global background is nobody's: its kill or the cut-in's end ends it)
        if (in->dying && !--in->dying) in->used = false;
        if (!in->used && g_ult_audit) aud_end(u, in);
    }
}

// ---- drawing -------------------------------------------------------------------------------------------------------

static u8 u8c(f32 v) { return (u8)(v <= 0.0F ? 0 : v >= 1.0F ? 255 : (u32)(v * 255.0F + 0.5F)); }

// is NAME in the comma-separated list LIST (calibration environment variables)
static bool env_has(const char *list, const char *name)
{
    if (!strcmp(list, "*")) return true;   // (calibration: every emitter)
    for (const char *q = list; *q;) {
        size_t n = strcspn(q, ",");
        if (strlen(name) == n && !strncmp(q, name, n)) return true;
        q += n + (q[n] ? 1 : 0);
    }
    return false;
}

// A vector in the effect's frame turned by the request's Euler angles (Rz Ry Rx; the mirrored hit flips x), as the emitters' offsets are.
static void req_rot(const UvInst *in, const f32 v[3], f32 out[3])
{
    if (!in->hasq) {
        out[0] = v[0], out[1] = v[1], out[2] = v[2];
        return;
    }
    f32 cx = cosf(in->q[0]), sx = sinf(in->q[0]), cy = cosf(in->q[1]), sy = sinf(in->q[1]), cz = cosf(in->q[2]), sz = sinf(in->q[2]);
    f32 a[3] = { v[0], v[1] * cx - v[2] * sx, v[1] * sx + v[2] * cx };
    f32 b[3] = { a[0] * cy + a[2] * sy, a[1], -a[0] * sy + a[2] * cy };
    out[0] = b[0] * cz - b[1] * sz, out[1] = b[0] * sz + b[1] * cz, out[2] = b[2];
}

// R7-U-HITFX (claim ult.vfx.hit-set-frame): a hit set placed in the world stands in its request's frame, R = Rz Ry Rx of the request's rotation: the hit's
// frame for the cut / sting / shock sets (hasq), the hit's roll (0, 0, r) for the others (hzk). False for anything else (its frame is left as it is).
// SM_ULTFX_NOHITFRAME=1: the world's axes for every hit set, as before; SM_ULTFX_NOHITROLLFRAME=1: the roll not taken.
static bool hit_frame(const UvPkg *p, const UvInst *in, f32 ax[3][3])
{
    static int off = -1, noroll = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_ULTFX_NOHITFRAME") != NULL, noroll = SM_ENV_ONCE("SM_ULTFX_NOHITROLLFRAME") != NULL;
    if (off || in->ent >= 0 || in->art || !ult_vfx_hit_set_frame(p->eff->h[in->handle].name)) return false;
    f32 qd[3];
    if (in->hasq) qd[0] = in->q[0] * 57.29578F, qd[1] = in->q[1] * 57.29578F, qd[2] = in->q[2] * 57.29578F;
    else if (in->hzk && !noroll) qd[0] = qd[1] = 0.0F, qd[2] = (SM_ENV_ONCE("SM_ULTFX_HITZ") ? (f32)atof(SM_ENV_ONCE("SM_ULTFX_HITZ")) : in->hitz) * 57.29578F;
    else return false;
    memset(ax, 0, sizeof(f32) * 9);
    ax[0][0] = ax[1][1] = ax[2][2] = 1.0F;
    ult_vfx_axes_turn(qd, ax);
    return true;
}

static int s_fan2;   // 1 while the shock wave's second burst is drawn (claim ult.eff.shock-fan: its impact emitter shows twice, at the start and from the 8th frame)

static f32 envf(const char *name, f32 dflt)
{
    const char *e = getenv(name);
    return e && *e ? (f32)atof(e) : dflt;
}

// claim ult.vfx.world-scale: the hit sets were fitted in pixels against the game's frames at a camera that drew the fighters 1 / 0.77 too small, so their
// geometry is scaled about the instance's position by this factor (a quad whose `pos` is NULL is drawn as it is)
static f32 uv_worldk(void)
{
    static f32 k = -1.0F;
    if (k < 0.0F) k = envf("SM_ULTFX_WORLDK", 1.0F);
    return k;
}

static void uv_quadk(VfxDrawList *dl, const VfxState *st, const f32 *pos, f32 P[4][3], f32 UV[4][2], u8 pr[4][4], u8 en[4][4])
{
    if (pos) {
        const f32 k = uv_worldk();
        for (int q = 0; q < 4; q++)
            for (int a = 0; a < 3; a++) P[q][a] = pos[a] + k * (P[q][a] - pos[a]);
    }
    if (st->flags & VFX_FB) vfx_dl_quad3(dl, st, P, UV, UV, UV, pr, en);   // (a refraction, up_refract: the warp and the mask on the quad's own coordinates)
    else vfx_dl_quad(dl, st, P, UV, pr, en);
}


// ---- mesh emitters (claim ult.vfx.mesh-emitter) --------------------------------------------------------------------
// An emitter whose record names a G3PR model (0x8C8: ult_eff_mesh) draws that model's triangles: scaled by the record's base scale (0x9C0, x the scale keys and the
// request size), textured with the first sampler (the block at 0x2C0: scroll per frame at +0 / +4, scale at +0x20), coloured prim / env by the colour keys, alpha by the
// alpha keys. A "_back" / "_front" emitter draws only the faces turned from / to the camera (the swirl's torus is two of them).
// ---- the game's effect shader: texture combine, uv animation, rim fade (research/ultimate/stage_effects.md; claims ult.vfx.eft-combine, ult.vfx.eft-uv) ---
// R7-U-LOOKS4 (claim ult.vfx.grey-alpha-map): a grey map with an alpha channel of its own (ef_cmn_grade00: R R R G, its alpha 1 nearly throughout) is
// sampled with that alpha, not its red: Thunder Jolt's arc (PIKACHU_DENGEKI_BOUND ringlightning1, fragment program 773b5872: alpha = s0.a x s1.a x s2.a,
// colour mix(colour 1, colour 0, s0.rgb x s1.rgb x s2.rgb)) took the ramp's red as its alpha, so the ramp faded the arc out where the game's only turns
// its colour to colour 1. SM_ULTFX_GREYRED=1: the red, as before.
static bool grey_alpha(const UvPkg *p, s32 t)
{
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_ULTFX_GREYRED") != NULL;
    return !off && t >= 0 && ult_eff_tex_grey_alpha(p->eff, (u32)t);
}

// A texture as the package has it (no gradient / radial / gain rewrite of tex_of): the shader combines the raw channels.
static u32 tex_raw(UltVfx *u, UvPkg *p, s32 t)
{
    if (t < 0 || !u->gpu.tex_create) return 0;
    if (p->raw_state[t]) return p->raw[t];
    p->raw_state[t] = 2;
    RmImage im;
    char err[128];
    if (!ult_eff_tex_decode(p->eff, (u32)t, &im, err, sizeof err)) return 0;
    // PB-U-GLOW (claim ult.vfx.raw-opaque-red-alpha): a map with no alpha of its own (every texel's alpha >= 200 after the swizzle) is shaped by its
    // red, as tex_of reads it: Mega Man's jab (ROCKMAN_ROCKBUSTER_FIRE imacpt1, ef_rockman_shot00 white sparks on opaque black) drew the env colour over
    // the black as an opaque cyan square where the game shows the spark alone (sp_rockman_nrm_jab 457). SM_ULTFX_RAWOPAQUE=1: alpha kept.
    // R7-U-LOOKS4 (claim ult.vfx.grey-alpha-map): not a grey map whose alpha is a channel of its own (R R R G), opaque or not: the program reads that alpha.
    if (ult_vfx_tex_alpha_from_red(im.rgba, (size_t)im.w * im.h) && !SM_ENV_ONCE("SM_ULTFX_RAWOPAQUE") && !grey_alpha(p, t))
        for (size_t i = 0; i < (size_t)im.w * im.h; i++) im.rgba[i * 4 + 3] = im.rgba[i * 4];
    p->raw[t] = u->gpu.tex_create(u->gpu.user, im.rgba, im.w, im.h, true);
    p->raw_state[t] = p->raw[t] ? 1 : 2;
    free(im.rgba);
    return p->raw[t];
}

// PB-U-FXFIX (claim ult.vfx.alpha-input): sampler k's alpha source is the record's byte 0x903 + k: 1 the texture's red (Mega Man's buster sparks, imacpt1, white on
// opaque black; SYS_FLAME's additive glow flareAdd2), 0 its alpha.
static u32 tex_rec_k(UltVfx *u, UvPkg *p, s32 t, int k)
{
    if (t < 0 || !u->gpu.tex_create || !p->rec || !p->rec_state) return 0;
    const bool red = k == 1;
    if (p->rec_state[t][k]) return p->rec[t][k];
    p->rec_state[t][k] = 2;
    RmImage im;
    char err[128];
    if (!ult_eff_tex_decode(p->eff, (u32)t, &im, err, sizeof err)) return 0;
    // (a map with no alpha of its own is shaped by its red whatever the byte says, as tex_raw reads it: Fox's attack line, 0x903 = 0 on an opaque streak sheet,
    // drew a filled purple quad otherwise; claim ult.vfx.raw-opaque-red-alpha)
    // (PB-U-PTCL2: not a gradient, ef_*_grade*: it has no shape of its own and the program takes its alpha as it is. FOX_REF_LOOP ref3's dark blue fill is
    // the ramp's dark end at the model's vertex alpha, program 2c1f70f2: alpha = texture alpha x vertex alpha x alpha 0; red-shaped, the fill was not drawn)
    const bool ramp = !red && strstr(p->eff->tex[t].name, "grade") != NULL;
    if (k == 3 || k == 4) {   // (a refraction's warp vector, claim ult.vfx.refraction-draw: x in blue, y in alpha, 128 + 127 v; VfxState.fb_m scales them)
        const bool ar = ult_vfx_tex_alpha_from_red(im.rgba, (size_t)im.w * im.h);   // (a map with no alpha of its own: its red, as everywhere)
        for (size_t i = 0; i < (size_t)im.w * im.h; i++) {
            u8 *o = im.rgba + i * 4;
            const f32 a = (ar ? o[0] : o[3]) / 255.0F;
            const f32 vx = k == 3 ? a : (o[0] / 127.5F - 1.0F) * a, vy = k == 3 ? a : (o[1] / 127.5F - 1.0F) * a;
            o[0] = o[1] = 128, o[2] = (u8)(128.5F + 127.0F * fminf(fmaxf(vx, -1.0F), 1.0F)), o[3] = (u8)(128.5F + 127.0F * fminf(fmaxf(vy, -1.0F), 1.0F));
        }
    } else if (k != 2 && (red || (!ramp && !grey_alpha(p, t) && ult_vfx_tex_alpha_from_red(im.rgba, (size_t)im.w * im.h))))
        for (size_t i = 0; i < (size_t)im.w * im.h; i++) im.rgba[i * 4 + 3] = im.rgba[i * 4];
    if (k >= 5) {   // (colour source c: 0 rgb, 1 one, 3 the alpha; alpha source a: 0 alpha, 1 red, 2 one, 3 one minus the alpha)
        const int c = (k - 5) / 4, a = (k - 5) % 4;
        for (size_t i = 0; i < (size_t)im.w * im.h; i++) {
            u8 *o = im.rgba + i * 4;
            const u8 a0 = o[3], r0 = o[0];
            if (c == 1) o[0] = o[1] = o[2] = 255;
            else if (c == 3) o[0] = o[1] = o[2] = a0;
            o[3] = a == 1 ? r0 : a == 2 ? 255 : a == 3 ? (u8)(255 - a0) : a0;
        }
    }
    p->rec[t][k] = u->gpu.tex_create(u->gpu.user, im.rgba, im.w, im.h, true);
    p->rec_state[t][k] = p->rec[t][k] ? 1 : 2;
    free(im.rgba);
    return p->rec[t][k];
}

// PB-W-UFX-RENDER (claim ult.vfx.refraction-draw): a refraction emitter's draw state (0x910 = 1, ult_vfx_rec_refract): the renderer's VFX_FB op, the scene
// behind it looked up at an offset given by sampler 0's warp vector (tex_rec_k 3 / 4) x the record's scales, at a particle age t (0 .. 1) and the view depth
// of the emitter's place; the mask's alpha (the last other sampler's red) x the vertex alpha is the alpha. The vertices carry sampler 0's coordinates in uv3
// and uv2 (the mask on the same: its own uv animation is not read). False: not drawn
// (no texture). $SM_ULTFX_NOREFRACT=1: not drawn at all, as before (claim ult.vfx.refraction-emitter).
static bool up_refract(UltVfx *u, UvPkg *p, const UltEffEmitter *m, f32 t, f32 depth, VfxState *st)
{
    UltVfxRefract r;
    if (!ult_vfx_rec_refract(m->d, &r)) return false;
    const s32 t0 = ult_eff_emitter_tex(p->eff, m, 0);
    if (t0 < 0) return false;
    if (!u->white && u->gpu.tex_create) {
        static const u8 kWhite[4] = { 255, 255, 255, 255 };
        u->white = u->gpu.tex_create(u->gpu.user, kWhite, 1, 1, false);
    }
    const u32 warp = tex_rec_k(u, p, t0, r.alpha ? 3 : 4);
    // (the mask: the programs multiply the alpha and the warp by the other samplers' red, Meta Knight's cape lines by ef_cmn_line05 x ef_cmn_reflection01:
    // the shape is the last sampler's red here, on the warp's coordinates; white without one)
    const s32 t1 = ult_eff_emitter_tex(p->eff, m, 1), t2 = ult_eff_emitter_tex(p->eff, m, 2), tm = t2 >= 0 ? t2 : t1;
    const u32 mask = tm >= 0 ? tex_rec_k(u, p, tm, 1) : u->white;
    if (u->gpu.tex_create && (!warp || !mask)) return false;
    f32 curve[3] = { 1.0F, 1.0F, 1.0F };
    const u32 nk = rd32(m->d + 0x74);
    if (nk >= 1 && nk <= 8) eval_keys(m->d + 0x680, nk, t, curve);
    f32 s[2];
    ult_vfx_refract_uv(&r, curve[0], depth, s);
    {
        static f32 kk = -1.0F;   // (calibration: $SM_ULTFX_REFRACTK scales the warp)
        if (kk < 0.0F) kk = envf("SM_ULTFX_REFRACTK", 1.0F);
        s[0] *= kk, s[1] *= kk;
        if (SM_ENV_ONCE("SM_ULTFX_DBG")) fprintf(stderr, "refract %s k %.3f %.3f depth %.1f curve %.2f form %d%d uv %.4f %.4f warp %u white %u\n", m->name, (double)r.k[0], (double)r.k[1], (double)depth, (double)curve[0], r.alpha, r.depth, (double)s[0], (double)s[1], warp, u->white);
    }
    st->prog = VFX_PROG_PLAIN, st->eft = 0, st->eft2 = 0;
    st->tex = 0, st->tex2 = mask, st->tex3 = warp;
    st->flags |= VFX_FB;
    st->fb_k = 0.0F;
    st->fb_m[0] = s[0] / 127.0F, st->fb_m[1] = 0.0F, st->fb_m[2] = 0.0F, st->fb_m[3] = s[1] / 127.0F;
    if (st->fb_m[0] == 0.0F && st->fb_m[3] == 0.0F) st->fb_m[0] = 1e-9F;   // (an all-zero fb_m selects the other warp form)
    return true;
}

// PB-U-STEVE3 (claim ult.vfx.opaque-picture): whether emitter record d draws texture t as an opaque picture, its colours and its own alpha as they are:
// the colour combine 0x8F8 = 1 (texture x colour 0, no colour 1: claim ult.vfx.eft-colour-kind), alpha blending (0x89E = 0), the alpha from the
// texture's alpha (0x903 = 0), and a map that is opaque and coloured (ult_vfx_tex_picture). Steve's block icons (PICKEL_ICON_<material> Icon: 16 x 16
// pixel art on the cube models p_pickelicon_block*), the broken tools' pieces, the torch, the fence: red-shaped they drew as pale, half-transparent
// cubes (white where the art's red is high: the gold, the sand). Outside Steve's package only Duck Hunt's final-smash can (of 15 packages surveyed:
// `ulteffecttool PKG chroma`).
static bool rec_picture(UltVfx *u, UvPkg *p, s32 t, const u8 *d)
{
    if (t < 0 || !p->pic || d[0x8F8] != 1 || d[0x89E] != 0 || d[0x903] != 0) return false;
    if (!p->pic[t]) {
        RmImage im;
        char err[128];
        p->pic[t] = 2;
        if (ult_eff_tex_decode(p->eff, (u32)t, &im, err, sizeof err)) {
            p->pic[t] = ult_vfx_tex_picture(im.rgba, (size_t)im.w * im.h) ? 1 : 2;
            free(im.rgba);
        }
    }
    (void)u;
    return p->pic[t] == 1;
}

// MU-FXA (claim ult.vfx.eft-sampler-inputs): sampler k's colour source is the byte 0x900 + k (0 its rgb, 1 one, 3 its alpha) beside the alpha source 0x903 + k
// (0 its alpha, 1 its red, 2 one, 3 one minus its alpha). Read on two fragment programs: Bayonetta's attack arc (BAYONETTA_ATTACK_ARC1_BLUE line1: 0x901 = 1,
// program 9e8f6c5e takes the colour of sampler 0 alone, the noise mask's alpha only) and the frozen fighter's block (SYS_ICE ice_alpha: 0x900 = 3, 0x903 = 3,
// program 5a506adc: colour mix(c1, c0, sphere.a + fire.rgb), alpha (1 - sphere.a) x the vertex alpha). The rec texture kind of such a pair, -1 where the
// plain kinds (0 / 1) or the program's own flags (alpha 2: EFT2_T1_A1) already draw it. SM_ULTFX_EFTSRCOLD=1: none, as before.
static int rec_src_kind(const u8 *d, u32 k)
{
    static int old = -1;
    if (old < 0) old = SM_ENV_ONCE("SM_ULTFX_EFTSRCOLD") != NULL;
    const u8 c = d[0x900 + k], a = d[0x903 + k];
    if (old || c > 3 || a > 3 || c == 2 || (c == 0 && a != 3)) return -1;
    return 5 + 4 * c + (k > 0 && a == 2 ? 0 : a);
}

// The texture of record d's sampler-0 map t as the record reads it: an opaque picture as it is, else its alpha source 0x903 (tex_rec), or its colour source
// with it (rec_src_kind).
static u32 tex_rec_d(UltVfx *u, UvPkg *p, s32 t, const u8 *d)
{
    const bool pic = rec_picture(u, p, t, d);
    const int sk = pic ? -1 : rec_src_kind(d, 0);
    if (sk >= 0) {
        const u32 w = tex_rec_k(u, p, t, sk);
        if (w) return w;
    }
    return tex_rec_k(u, p, t, pic ? 2 : d[0x903] == 1 ? 1 : 0);
}

// The combine of an emitter's shader from its record (decoded from the dumped fragment shaders of Final Destination's emitters, claim ult.vfx.eft-combine):
// 0x910 == 2: sampler 0 only warps sampler 1's coordinates by 0x100 / 0x104 (x the curve at 0x680, whose first key is used); 0x900's low byte 3: by the
// source's alpha on both axes and sampler 1's alpha is its colour too (with 0x900's top byte 2, v moves by 0x104 alone), else u by its red and v by its alpha.
// Without the warp the samplers multiply. Sampler 2 is a colour ramp whose red is its alpha. False when the emitter has no texture at all.
static bool eft_state(UltVfx *u, UvPkg *p, const UltEffEmitter *m, VfxState *st)
{
    const u8 *d = m->d;
    const s32 t0 = ult_eff_emitter_tex(p->eff, m, 0), t1 = ult_eff_emitter_tex(p->eff, m, 1), t2 = ult_eff_emitter_tex(p->eff, m, 2);
    if (t0 < 0) return false;
    st->prog = VFX_PROG_EFT;
    st->tex = tex_raw(u, p, t0);
    st->eft = 0;
    // R3-ULT-FX (claim ult.vfx.dissolve-normal-map): under the dissolve alpha (0x8F9 = 4) a second sampler that is a normal map (ef_*_nor) lights the model, it
    // does not colour it nor carry its alpha; and an added third sampler (0x8FB = 1) leaves the alpha alone (below). Inkling's entrance dome
    // (INKLING_ENTRY_DOME sphere1: splash00 x splash00_nor + sphere03, threshold 0 -> 0.71 over the first third of its life) is a solid orange shell of ink
    // that tears apart in the game's frames; with the map's and the ramp's alpha in the product it was gone by its ninth frame, under the flash. SM_ULTFX_DISSOLVENOR=1: as before.
    const bool dnor = d[0x8F9] == 4 && !SM_ENV_ONCE("SM_ULTFX_DISSOLVENOR");
    if (t1 >= 0 && !(dnor && strstr(p->eff->tex[t1].name, "_nor"))) st->tex2 = tex_raw(u, p, t1), st->eft |= EFT_T1;
    // (PB-U-FD8, claim ult.vfx.eft-ramp-second: a colour ramp as the second sampler gives its red as its alpha too: ELEC's rings, lightning05 x
    // grade02, fragment program d00c6955: alpha = ramp.r x texture.a; with the ramp's own alpha, 1, the bolts were as thick as the texture)
    if (t1 >= 0 && rd32(m->d + 0x910) != 2 && strstr(p->eff->tex[t1].name, "grade") && !SM_ENV_ONCE("SM_ULTFX_EFTNOT1RED") && !grey_alpha(p, t1)) st->eft |= EFT_T1_RED;
    if (t2 >= 0 && !SM_ENV_ONCE("SM_ULTFX_EFTNOT2")) st->tex3 = tex_raw(u, p, t2), st->eft |= EFT_T2 | (grey_alpha(p, t2) ? 0 : EFT_T2_RED);   // (calibration: SM_ULTFX_EFTNOT2 leaves the ramp out)
    // PT1219 (claim ult.vfx.sampler-wrap): the second and third samplers wrap by their own bytes (0x9F8 / 0x9F9 + 0x20 k: 0 mirror, 1 repeat, 2 clamp, 3 mirror once),
    // not by the draw's one repeat flag (any repeating sampler made all three repeat). Pikachu's Thunder Jolt arc (PIKACHU_DENGEKI_BOUND ringlightning1) is a
    // half ring whose mask (ef_pikachu_uv00, v clamped, offset -1.11 scrolling 0.047 a frame) reveals it behind the ball; repeated, the whole ring showed from
    // its first frame, so every bounce's arc stood at once beside the ball's own bolt: the playtest's "two arcs". SM_ULTFX_NOSAMPLERWRAP=1: as before.
    st->wrap23[0] = st->wrap23[1] = 0;
    if (!SM_ENV_ONCE("SM_ULTFX_NOSAMPLERWRAP"))
        for (u32 k = 1; k < 3; k++) {
            const s32 tk = k == 1 ? t1 : t2;
            if (tk < 0) continue;
            const u8 ws = d[0x9F8 + 0x20 * k], wt = d[0x9F9 + 0x20 * k];
            if (ws > 3 || wt > 3) continue;
            static const u8 kMap[4] = { 2, 1, 0, 2 };   // (record: mirror, repeat, clamp, mirror once -> VfxState: clamp 0, repeat 1, mirror 2; mirror once as mirror)
            st->wrap23[k - 1] = (u8)(16 | kMap[ws] | kMap[wt] << 2);
        }
    // R4-U-FXA (claim ult.vfx.eft-texture-blend): the second and third samplers' colours are added to the product so far where the record's 0x8FA / 0x8FB
    // is 1 (subtracted where 2), not multiplied (NintendoWare's texture colour blend). SYS_ICE's ice_add (1 / 1: sphere + flare + cloud) is the frozen
    // fighter's bright crystal in the game; multiplied, the three thin maps all but vanished (the playtest's PK Freeze block "faint"). 97 emitters of the
    // 20 packages read. SM_ULTFX_EFTMULONLY=1: as before.
    st->eft2 &= (u8)~(EFT2_T1_ADD | EFT2_T2_ADD | EFT2_T1_SUB | EFT2_T2_SUB | EFT2_T1_A1 | EFT2_T2_A1);
    if (rd32(d + 0x910) != 2 && !SM_ENV_ONCE("SM_ULTFX_EFTMULONLY")) {   // (not under the warp: there sampler 0 only moves sampler 1)
        if ((st->eft & EFT_T1) && d[0x8FA] == 1) st->eft2 |= EFT2_T1_ADD;
        else if ((st->eft & EFT_T1) && d[0x8FA] == 2) st->eft2 |= EFT2_T1_SUB;
        if ((st->eft & EFT_T2) && d[0x8FB] == 1) st->eft2 |= EFT2_T2_ADD;
        else if ((st->eft & EFT_T2) && d[0x8FB] == 2) st->eft2 |= EFT2_T2_SUB;
        // (the alpha source bytes 0x904 / 0x905 = 2: that sampler leaves the alpha alone, fitted on the same crystal: with the flare's and the cloud's
        // alpha multiplied in, the additive block stayed invisible whatever its colour; claim ult.vfx.eft-texture-blend. SM_ULTFX_EFTALPHA2=1: multiplied)
        static int a2 = -1;
        if (a2 < 0) a2 = SM_ENV_ONCE("SM_ULTFX_EFTALPHA2") != NULL;
        if (!a2 && (st->eft & EFT_T1) && d[0x904] == 2) st->eft2 |= EFT2_T1_A1;
        if (!a2 && (st->eft & EFT_T2) && (d[0x905] == 2 || (dnor && d[0x8FB] == 1))) st->eft2 |= EFT2_T2_A1;
    }
    // MU-FXA (claim ult.vfx.eft-sampler-inputs): each sampler's colour and alpha sources (rec_src_kind). Bayonetta's attack arcs (0x901 = 1: the noise mask
    // gives its alpha only) drew dark navy, the additive streak multiplied by the grey noise all but gone (sp_bayonetta_mufxa_arcs nair, divergence
    // ult.bayonetta.arc-reveal); PK Freeze's block (SYS_ICE ice_alpha, sampler 0 colour and alpha from its alpha, the alpha inverted) drew see-through where
    // the game's is an opaque pale crystal over the fighter (sp_trail_thunder_hit 611 .. 630). Not on a ramp read by its red, nor under the warp.
    if (rd32(d + 0x910) != 2) {
        const int k0 = rec_src_kind(d, 0), k1 = t1 >= 0 && !(st->eft & EFT_T1_RED) ? rec_src_kind(d, 1) : -1, k2 = t2 >= 0 && (st->eft & EFT_T2) && !(st->eft & EFT_T2_RED) ? rec_src_kind(d, 2) : -1;
        u32 w;
        if (k0 >= 0 && (w = tex_rec_k(u, p, t0, k0)) != 0) st->tex = w;
        if (k1 >= 0 && (w = tex_rec_k(u, p, t1, k1)) != 0) st->tex2 = w;
        if (k2 >= 0 && (w = tex_rec_k(u, p, t2, k2)) != 0) st->tex3 = w;
    }
    const u32 w900 = rd32(d + 0x900);
    if (rd32(d + 0x910) == 2 && t1 >= 0) {
        const bool alpha = (w900 & 0xFF) == 3;
        st->eft |= alpha ? ((w900 >> 24) == 2 ? 3 : 1) : 2;
        if (alpha) st->eft |= EFT_T1_ALPHA;
        const f32 k = rdf(d + 0x680);
        st->eft_k[0] = rdf(d + 0x100) * k, st->eft_k[1] = rdf(d + 0x104) * k;
    }
    return true;
}

// Texture k's coordinates at time t (frames since the set was made) for the model's (u, v), as the effect vertex shader computes them (the block at 0x2C0 + 0x50 k:
// scroll per frame +0 / +4, offset +8 / +0xC, random offset +0x10 / +0x14 (x (1 - 2r)), scale per frame +0x18 / +0x1C, scale +0x20 / +0x24, random scale +0x28 / +0x2C
// (x (1 + r)), turn per frame +0x30, turn +0x34, random turn +0x38, the cell fraction +0x40 / +0x44 over +0x48 / +0x4C, a numerator of 0 is 1, or 2 on an
// axis the sampler's repetition word 0xA54 + 0x10 k repeats; claim ult.vfx.eft-uv).
static void eft_uv(const u8 *d, u32 k, f32 u0, f32 v0, f32 t, const f32 r[3], f32 out[2])
{
    const u8 *b = d + 0x2C0 + 0x50 * k;
    const u32 rep = rd32(d + 0xA54 + 0x10 * k);   // (the game's v numerator of the ramp sampler is 2 where this word is 2: Final Destination's ring1, runtime constant buffer)
    // R4-U-FXA (claim ult.vfx.eft-uv-repeat): the word is the sampler's repetition, as the sprite path reads it (0 1 x 1, 1 2 x 1, 2 1 x 2, 3 2 x 2):
    // the runtime's numerator is 2 on each repeated axis. Read as v's numerator, Wolf's Reflector rings (2 x 1, mirrored u) put ef_cmn_ring08's bright
    // arc once at the top of the bubble where the game shows it on both sides; 3 (358 emitters) tripled v. SM_ULTFX_EFTREPV=1: as before.
    static int repv = -1;
    if (repv < 0) repv = SM_ENV_ONCE("SM_ULTFX_EFTREPV") != NULL;
    // MU-FXA (claim ult.vfx.eft-uv-repeat-byte): u's repetition is the byte 0xA54 + 0x10 k alone, as the sprite path reads it; the bytes above it are other
    // sampler flags. Thunder Jolt's arc (PIKACHU_DENGEKI_BOUND ringlightning1: word 0x01000101), read as a word, was not repeated: its u ran over 0.25 x the
    // mesh's u where the game's vertex program gives 0.5 x (one strand of ef_pikachu_lightning00's two, the 96 logged vertices of sp_pikachu_ground 365),
    // the bolt drawn twice as wide and blurred. v keeps the word (the arc's v is single in the game). SM_ULTFX_EFTREPWORD=1: as before.
    static int repw = -1;
    if (repw < 0) repw = SM_ENV_ONCE("SM_ULTFX_EFTREPWORD") != NULL;
    const u32 repu = repw ? rep : d[0xA54 + 0x10 * k];
    const f32 nu = rdf(b + 0x40) != 0.0F ? rdf(b + 0x40) : !repv && (repu == 1 || repu == 3) ? 2.0F : 1.0F;
    // R5-U-LOOKS2 (claim ult.vfx.eft-mesh-rep1): on a model, repetition 1 doubles v as well. Wolf's Reflector rings (ring1_b / _f / _f_2: rep 1, v scale
    // 0.5, offset 0.27, ef_cmn_ring08's sharp line at v 0.27) put the line at the game's rim only so (sidebyside sp_wolf_reflector 340: the rim 189 px
    // from the centre in the game, 191 in ours, with the camera offset as a depth offset; 142 with v single). SM_ULTFX_EFTREP1U=1: u alone, as before.
    static int rep1u = -1;
    if (rep1u < 0) rep1u = SM_ENV_ONCE("SM_ULTFX_EFTREP1U") != NULL;
    const f32 nv = rdf(b + 0x44) != 0.0F ? rdf(b + 0x44) : repv ? (rep >= 1 && rep <= 8 ? (f32)rep : 1.0F) : (rep == 2 || rep == 3 || (rep == 1 && !rep1u)) ? 2.0F : 1.0F;
    const f32 du = rdf(b + 0x48) != 0.0F ? rdf(b + 0x48) : 1.0F, dv = rdf(b + 0x4C) != 0.0F ? rdf(b + 0x4C) : 1.0F;
    const f32 uu = u0 * nu / du - 0.5F, vv = v0 * nv / dv - 0.5F;
    // PB-U-FD8 (claim ult.vfx.eft-uv-turn-flag): the turn is compiled into the emitter's vertex program only where the sampler's byte 0xA52 + 0x10 k
    // is set: the swirl's ring1 turns both samplers (1 / 1), particleUV2 and the tori's ring1 only the second (0 / 1), particleUV1 neither (0 / 0),
    // all with 90 degrees in 0x34. Turned regardless, their first sampler scrolled across the band instead of along it. $SM_ULTFX_EFTTURNALL: as before.
    static int turn_all = -1;
    if (turn_all < 0) turn_all = SM_ENV_ONCE("SM_ULTFX_EFTTURNALL") != NULL;
    const f32 a = !d[0xA52 + 0x10 * k] && !turn_all ? 0.0F : -(t * rdf(b + 0x30) + rdf(b + 0x34) + rdf(b + 0x38) * (1.0F + r[2]));
    const f32 c = cosf(a), s = sinf(a);
    f32 su = t * rdf(b + 0x18) + rdf(b + 0x28) * (1.0F + r[0]) + rdf(b + 0x20), sv = t * rdf(b + 0x1C) + rdf(b + 0x2C) * (1.0F + r[1]) + rdf(b + 0x24);
    // PB-U-LAUNCHFX2 (claim ult.vfx.eft-uv-zero-scale): a sampler whose scale words are all 0 is unscaled, as the one-texture draw reads 0x2E0 / 0x2E4. Read as 0, every vertex
    // sampled the sheet's middle: SYS_FLYROLL_AURA's ring (ef_cmn_ring03, 1 x 5 cells, scale words 0) drew as a filled disc where the game shows its thin outline.
    static int zs = -1;
    if (zs < 0) zs = SM_ENV_ONCE("SM_ULTFX_EFTZEROSCALE") != NULL;
    if (!zs && rdf(b + 0x18) == 0.0F && rdf(b + 0x28) == 0.0F && rdf(b + 0x20) == 0.0F) su = 1.0F;
    if (!zs && rdf(b + 0x1C) == 0.0F && rdf(b + 0x2C) == 0.0F && rdf(b + 0x24) == 0.0F) sv = 1.0F;
    // PT1231 ULT-WRAP (claim ult.vfx.uv-translate-flag): the slide (scroll, offset, random offset) only where the sampler's byte 0xA51 + 0x10 k compiles it in, as the turn
    // above. Banjo's neutral-air arcs (BUDDY_AIR_N arc1 / arc2: byte 0, v scrolling 0.75 a frame from -1.75 on a sampler clamped both ways) slid arc00's band off the arc
    // in three frames, where the game's draws keep the texture still on the mesh's 0 .. 1 through the spin (Eden draw log of sp_buddy_nrm_nair 451 .. 490, the vertex
    // program's first texture coordinate; its second, byte 1, scrolls 0.05 / 0.08 a frame). 337 samplers of the packages read have a slide with the byte clear.
    // SM_ULTFX_SLIDEALL=1: every sampler slides, as before.
    static int slide_all = -1;
    if (slide_all < 0) slide_all = SM_ENV_ONCE("SM_ULTFX_SLIDEALL") != NULL;
    const f32 sl = slide_all || ult_vfx_rec_uv_slides(d, k) ? 1.0F : 0.0F;
    out[0] = (c * uu - s * vv) * su - sl * (t * rdf(b + 0x00) + rdf(b + 0x08) + rdf(b + 0x10) * (1.0F - 2.0F * r[0])) + 0.5F;
    out[1] = (s * uu + c * vv) * sv - sl * (t * rdf(b + 0x04) + rdf(b + 0x0C) + rdf(b + 0x14) * (1.0F - 2.0F * r[1])) + 0.5F;
}

// A stage's mesh emitter drawn with the game's shader: placed by the set's matrix (the instance's place, turn and scale), one particle that lives for the whole match
// (the game's per-instance life is 2^28 frames, so the colour / alpha keys stay at their first key, which is the record's constant: 0x9A0 / 0x9AC / 0x9B0), its three
// textures combined as eft_state reads them, animated by eft_uv on the set's clock (the match tick), the colours x the vertex colour, the alpha x the rim fade
// smoothstep(0x5C8, 0x5CC, |n . v|), the set's alpha (in->alpha) and the scale 0x3B0 x 0.5 (the shader's), the faces culled as "_back" / "_front" say.
// Not done: the soft fade against the scene's depth (0x5F4 units), the half-resolution pass of the torus (claim ult.vfx.fd-stage-sets).
// `uq`: one particle of the emitter from the record's evaluator (its size, turn, colours and alpha; its place is in `pos` already), or NULL: the
// one standing mesh of an emitter whose particle lives for ever.
typedef struct EftPart {
    f32 sc[3], rot[3], c0[3], c1[3], a0;
    u32 seed, cell[3];   // (cell: the cell of each sampler's sheet it shows)
} EftPart;
static void pbnd_rot(const f32 r[3], const f32 v[3], f32 o[3]);
static bool draw_mesh_eft_one(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], const UltEffEmitter *m, u32 start, u32 life, const VfxView *view,
                              VfxDrawList *dl, const EftPart *uq)
{
    const u8 *d = m->d;
    // A one-shot stage emitter (a finite life: Final Destination's ELEC, 5-12 frames) runs its key curves over that life, as the generic path's
    // meshes do (claim ult.vfx.eft-life-keys): colour0 / colour1 / alpha0 / scale at age / life, and nothing after it. The looping sets (the
    // swirl, the rings) stay at their constants.
    const bool once = !uq && life > 0 && life <= 600 && !(p->eff->h[in->handle].flags & 0x100) && !SM_ENV_ONCE("SM_ULTFX_EFTNOKEYS");   // (0x100: a looping set, claim ult.vfx.loop-handle)
    if (once && (in->age < start || in->age >= start + life)) return true;
    const f32 kt = once ? (f32)(in->age - start) / (f32)life : 0.0F;
    const u32 mid = rd32(d + 0x8C8);
    if (mid == 0xFFFFFFFFu) return false;
    const UltEffMesh *me = ult_eff_mesh(p->eff, mid);
    if (!me || !me->ni) return false;
    VfxState st = vfx_state_default();
    if (!eft_state(u, p, m, &st)) return false;
    if (u->gpu.tex_create && (!st.tex || ((st.eft & EFT_T1) && !st.tex2) || ((st.eft & EFT_T2) && !st.tex3))) return true;
    st.blend = d[0x89E] == 0 ? VFX_BLEND_ALPHA : VFX_BLEND_ADD;
    st.flags = VFX_REPEAT | VFX_ZTEST;
    st.eft_k[2] = in->alpha * envf("SM_ULTFX_EFTA", 1.0F);
    st.eft_k[3] = rdf(d + 0x3B0) * 0.5F * envf("SM_ULTFX_EFTC", 1.0F);
    const f32 t = (f32)in->age;   // (the effect clock: the match tick within 2 frames, by the constant buffers of two boots)
    f32 r[3][3];   // the instance's random numbers per texture (the game's are per particle; ours a hash of the emitter)
    {
        u32 sd = 0x5EEDu ^ (u32)in->handle * 0x9E3779B1u ^ rd32(d + 0x10) * 0x85EBCA6Bu ^ (uq ? uq->seed * 0xC2B2AE35u : 0u);   // (the game's are four numbers per particle)
        for (int a = 0; a < 3; a++)
            for (int b = 0; b < 3; b++) r[a][b] = rnd01(&sd);
    }
    const f32 k = in->scale * 0.91F;
    f32 ksc[3] = { 1.0F, 1.0F, 1.0F };
    if (once && rd32(d + 0x70)) eval_keys(d + 0x600, rd32(d + 0x70), kt, ksc);
    const f32 S[3] = { (uq ? uq->sc[0] : rdf(d + 0x9C0) * ksc[0]) * k, (uq ? uq->sc[1] : rdf(d + 0x9C4) * ksc[1]) * k, (uq ? uq->sc[2] : rdf(d + 0x9C8) * ksc[2]) * k };
    const f32 ra[3] = { in->mrot[0] * 0.01745329F, in->mrot[1] * 0.01745329F, in->mrot[2] * 0.01745329F };
    const f32 cx = cosf(ra[0]), sx = sinf(ra[0]), cy = cosf(ra[1]), sy = sinf(ra[1]), cz = cosf(ra[2]), sz = sinf(ra[2]);
    f32 (*W)[3] = malloc(sizeof *W * me->nv), (*N)[3] = calloc(me->nv, sizeof *N);
    if (!W || !N) {
        free(W);
        free(N);
        return true;
    }
    for (u32 i = 0; i < me->nv; i++) {
        f32 a[3] = { me->pos[i][0] * S[0], me->pos[i][1] * S[1], me->pos[i][2] * S[2] };
        if (uq) {   // (the particle's own turn, inside the emitter's)
            const f32 a0v[3] = { a[0], a[1], a[2] };
            pbnd_rot(uq->rot, a0v, a);
        }
        const f32 b[3] = { a[0], a[1] * cx - a[2] * sx, a[1] * sx + a[2] * cx };
        const f32 c[3] = { b[0] * cy + b[2] * sy, b[1], -b[0] * sy + b[2] * cy };
        W[i][0] = pos[0] + c[0] * cz - c[1] * sz, W[i][1] = pos[1] + c[0] * sz + c[1] * cz, W[i][2] = pos[2] + c[2];
    }
    for (u32 q = 0; q + 2 < me->ni; q += 3) {   // smooth normals: the face normals summed at their corners (the model's own are not read)
        const f32 *A = W[me->idx[q]], *B = W[me->idx[q + 1]], *C = W[me->idx[q + 2]];
        const f32 e1[3] = { B[0] - A[0], B[1] - A[1], B[2] - A[2] }, e2[3] = { C[0] - A[0], C[1] - A[1], C[2] - A[2] };
        const f32 n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
        for (int c = 0; c < 3; c++)
            for (int a = 0; a < 3; a++) N[me->idx[q + c]][a] += n[a];
    }
    const f32 eye[3] = { view->inv_view[0][3], view->inv_view[1][3], view->inv_view[2][3] };
    const bool back = strstr(m->name, "_back") != NULL, front = strstr(m->name, "_front") != NULL;
    const f32 f0 = rdf(d + 0x5C8), f1 = rdf(d + 0x5CC);
    f32 c0[3] = { rdf(d + 0x9A0), rdf(d + 0x9A4), rdf(d + 0x9A8) }, c1[3] = { rdf(d + 0x9B0), rdf(d + 0x9B4), rdf(d + 0x9B8) }, a0 = rdf(d + 0x9AC);
    if (uq) memcpy(c0, uq->c0, sizeof c0), memcpy(c1, uq->c1, sizeof c1), a0 = uq->a0;
    f32 cellu[3] = { 0.0F, 0.0F, 0.0F }, cellv[3] = { 0.0F, 0.0F, 0.0F };
    for (u32 sk = 0; uq && sk < 3; sk++) {   // (a particle's model shows one cell of each sampler's sheet, as a sprite does: ELEC's rings step through the four columns of their ramp)
        const f32 fc = rdf(d + 0x308 + 0x50 * sk), fr = rdf(d + 0x30C + 0x50 * sk);
        const u32 cols = fc >= 1.0F && fc <= 32.0F ? (u32)(fc + 0.5F) : 1, rows = fr >= 1.0F && fr <= 32.0F ? (u32)(fr + 0.5F) : 1, cell = uq->cell[sk] % (cols * rows);
        cellu[sk] = (f32)(cell % cols) / (f32)cols, cellv[sk] = (f32)(cell / cols) / (f32)rows;
    }
    if (once) {
        f32 av[3] = { a0, a0, a0 };
        if (rd32(d + 0x60)) eval_ckeys(d + 0x3C0, rd32(d + 0x60), kt, c0);
        if (rd32(d + 0x68)) eval_ckeys(d + 0x4C0, rd32(d + 0x68), kt, c1);
        if (rd32(d + 0x64)) eval_ckeys(d + 0x440, rd32(d + 0x64), kt, av);
        a0 = av[0];
    }
    // PB-U-FD8 (claim ult.vfx.eft-colour-kind): the colour combine 0x8F8 = 1 is texture x colour 0, no colour 1 (ELEC's flare1, fragment program
    // 944a46c8: its dark texels showed colour 1, white x the set colour, a pink wash over the sky), 2 the mix of the two. And a colour above 1
    // (ELEC's rings: colour 0 = 2.2 / 1.6 / 1.6) rides in the draw's gain, the vertex colours being 8-bit. $SM_ULTFX_EFTOLDCOL: as before.
    f32 hk = 1.0F;
    if (!SM_ENV_ONCE("SM_ULTFX_EFTOLDCOL")) {
        if (d[0x8F8] == 1) c1[0] = c1[1] = c1[2] = 0.0F;
        for (int a = 0; a < 3; a++) hk = fmaxf(hk, fmaxf(c0[a], c1[a]) * in->tint[a]);
        hk = fminf(hk, 16.0F);
        st.eft_k[3] *= hk;
    }
    u32 keep = 0;
    for (u32 q = 0; q + 2 < me->ni; q += 3) {
        const f32 *A = W[me->idx[q]], *B = W[me->idx[q + 1]], *C = W[me->idx[q + 2]];
        const f32 e1[3] = { B[0] - A[0], B[1] - A[1], B[2] - A[2] }, e2[3] = { C[0] - A[0], C[1] - A[1], C[2] - A[2] };
        const f32 n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
        const f32 dt = n[0] * (eye[0] - A[0]) + n[1] * (eye[1] - A[1]) + n[2] * (eye[2] - A[2]);
        keep += !((back && dt > 0.0F) || (front && dt < 0.0F)) && !feather_masked(u, p, in, m, me, q);
    }
    if (keep) {
        VfxVert *v = vfx_dl_tris(dl, &st, keep * 3);
        u32 o = 0;
        for (u32 q = 0; q + 2 < me->ni; q += 3) {
            const f32 *A = W[me->idx[q]], *B = W[me->idx[q + 1]], *C = W[me->idx[q + 2]];
            const f32 e1[3] = { B[0] - A[0], B[1] - A[1], B[2] - A[2] }, e2[3] = { C[0] - A[0], C[1] - A[1], C[2] - A[2] };
            const f32 n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
            const f32 dt = n[0] * (eye[0] - A[0]) + n[1] * (eye[1] - A[1]) + n[2] * (eye[2] - A[2]);
            if ((back && dt > 0.0F) || (front && dt < 0.0F) || feather_masked(u, p, in, m, me, q)) continue;
            for (u32 c = 0; c < 3; c++, o++) {
                const u32 ix = me->idx[q + c];
                memset(&v[o], 0, sizeof v[o]);
                memcpy(v[o].pos, W[ix], sizeof v[o].pos);
                eft_uv(d, 0, me->uv[ix][0], me->uv[ix][1], t, r[0], v[o].uv);
                v[o].uv[0] += cellu[0], v[o].uv[1] += cellv[0];
                eft_uv(d, 1, me->uv[ix][0], me->uv[ix][1], t, r[1], v[o].uv2);
                eft_uv(d, 2, me->uv[ix][0], me->uv[ix][1], t, r[2], v[o].uv3);
                v[o].uv2[0] += cellu[1], v[o].uv2[1] += cellv[1], v[o].uv3[0] += cellu[2], v[o].uv3[1] += cellv[2];
                const f32 vd[3] = { eye[0] - W[ix][0], eye[1] - W[ix][1], eye[2] - W[ix][2] };
                const f32 nl = sqrtf(N[ix][0] * N[ix][0] + N[ix][1] * N[ix][1] + N[ix][2] * N[ix][2]) * sqrtf(vd[0] * vd[0] + vd[1] * vd[1] + vd[2] * vd[2]);
                f32 rim = 1.0F;
                if (f1 > f0 && nl > 0.0F) {
                    const f32 x = fminf(1.0F, fmaxf(0.0F, (fabsf(N[ix][0] * vd[0] + N[ix][1] * vd[1] + N[ix][2] * vd[2]) / nl - f0) / (f1 - f0)));
                    rim = x * x * (3.0F - 2.0F * x);
                }
                const f32 vc[4] = { me->col[ix][0] / 255.0F, me->col[ix][1] / 255.0F, me->col[ix][2] / 255.0F, me->col[ix][3] / 255.0F };
                for (int a = 0; a < 3; a++) v[o].prim[a] = u8c(c0[a] * in->tint[a] * vc[a] / hk), v[o].env[a] = u8c(c1[a] * in->tint[a] * vc[a] / hk);
                v[o].prim[3] = u8c(a0 * vc[3] * rim), v[o].env[3] = 0;
            }
        }
    }
    if (SM_ENV_ONCE("SM_ULTFX_DBG") && me->nv) {   // (the first vertex's coordinates: to read against the game's vertex program outputs)
        f32 q0[2], q1[2];
        eft_uv(d, 0, me->uv[0][0], me->uv[0][1], t, r[0], q0);
        eft_uv(d, 1, me->uv[0][0], me->uv[0][1], t, r[1], q1);
        fprintf(stderr, "uvmesheft0 %s/%s age %u start %u life %u kt %.3f uv0 %.4f %.4f uv1 %.4f %.4f c0 %.3f %.3f %.3f c1 %.3f %.3f %.3f a0 %.3f scale %.3f\n", p->eff->h[in->handle].name, m->name, in->age, start, life,
                (double)kt, (double)q0[0], (double)q0[1], (double)q1[0], (double)q1[1], (double)c0[0], (double)c0[1], (double)c0[2], (double)c1[0], (double)c1[1], (double)c1[2], (double)a0, (double)ksc[0]);
    }
    if (SM_ENV_ONCE("SM_ULTFX_EFTVERT")) {   // (tools/gfxref/fd_eftcmp.py: the first N vertices as our program gets them, against the game's vertex program outputs)
        u32 nvp = 0, a_from = 0, a_to = 0xFFFFFFFFu;   // N[,first age,last age]
        sscanf(SM_ENV_ONCE("SM_ULTFX_EFTVERT"), "%u,%u,%u", &nvp, &a_from, &a_to);
        for (u32 i = 0; i < me->nv && i < nvp && in->age >= a_from && in->age <= a_to; i++) {
            f32 q[3][2];
            for (u32 a = 0; a < 3; a++) eft_uv(d, a, me->uv[i][0], me->uv[i][1], t, r[a], q[a]);
            fprintf(stderr, "uvmeshv %s/%s age %u i %u at %.3f %.3f %.3f mp %.5f %.5f %.5f uv %.5f %.5f %.5f %.5f %.5f %.5f w %.4f %.4f %.4f c0 %.5f %.5f %.5f c1 %.5f %.5f %.5f a %.5f vc %.4f %.4f %.4f %.4f ek %.5f %.5f %.5f %.5f\n",
                    p->eff->h[in->handle].name, m->name, in->age, i, (double)pos[0], (double)pos[1], (double)pos[2], (double)me->pos[i][0], (double)me->pos[i][1], (double)me->pos[i][2],
                    (double)q[0][0], (double)q[0][1], (double)q[1][0], (double)q[1][1], (double)q[2][0], (double)q[2][1], (double)W[i][0], (double)W[i][1], (double)W[i][2],
                    (double)(c0[0] * in->tint[0]), (double)(c0[1] * in->tint[1]), (double)(c0[2] * in->tint[2]), (double)(c1[0] * in->tint[0]), (double)(c1[1] * in->tint[1]), (double)(c1[2] * in->tint[2]), (double)a0,
                    me->col[i][0] / 255.0, me->col[i][1] / 255.0, me->col[i][2] / 255.0, me->col[i][3] / 255.0, (double)st.eft_k[0], (double)st.eft_k[1], (double)st.eft_k[2], (double)st.eft_k[3]);
        }
    }
    if (SM_ENV_ONCE("SM_ULTFX_DBG")) fprintf(stderr, "uvmesheft %s/%s tris %u/%u eft %x k %.2f %.2f %.2f %.2f t %.0f\n", p->eff->h[in->handle].name, m->name, keep, me->ni / 3, st.eft, (double)st.eft_k[0], (double)st.eft_k[1], (double)st.eft_k[2], (double)st.eft_k[3], (double)t);
    free(N);
    free(W);
    return true;
}

static bool draw_mesh_eft(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], const UltEffEmitter *m, u32 start, u32 life, const VfxView *view,
                          VfxDrawList *dl);   // (below the evaluator)
static bool draw_mesh(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], const UltEffEmitter *m, u32 start, u32 life, const VfxView *view, VfxDrawList *dl, bool plane, bool bb)
{
    if (in->amb && !plane && !SM_ENV_ONCE("SM_ULTFX_NOEFT") && draw_mesh_eft(u, p, in, pos, m, start, life, view, dl)) return true;
    const u8 *d = m->d;
    const u32 mid = rd32(d + 0x8C8);
    if (mid == 0xFFFFFFFFu) return false;
    const UltEffMesh *me = ult_eff_mesh(p->eff, mid);
    if (!me || !me->ni) return false;
    s32 t0 = ult_eff_emitter_tex(p->eff, m, 0);
    VfxState st = vfx_state_default();
    st.tex = t0 >= 0 ? tex_of(u, p, t0) : 0;
    // ENTRY-FX (claim ult.vfx.mesh-alpha-red): the record's alpha source 1 (the texture's red) here too, as the particle and pbnd draws read it. The Hero's
    // entrance glow (BRAVE_FLYING flare1 / flare2: a dome, ef_cmn_grade00, whose red fades along v and whose alpha is 1) stood as a solid blue dome over
    // him where the game's frames show a soft light rising from the floor (2026-12-28 playtest, hero 1). SM_ULTFX_MESHRAWALPHA=1: the texture's alpha, as before.
    if (t0 >= 0 && d[0x903] == 1 && !SM_ENV_ONCE("SM_ULTFX_MESHRAWALPHA")) {
        const u32 tr = tex_rec_k(u, p, t0, 1);
        if (tr) st.tex = tr;
    }
    if (t0 >= 0 && !st.tex && u->gpu.tex_create) return true;
    st.blend = d[0x89E] == 0 ? VFX_BLEND_ALPHA : VFX_BLEND_ADD;
    st.flags = VFX_REPEAT | (in->amb ? VFX_ZTEST : 0);
    f32 age = (f32)(in->age - start);
    if (in->amb) age = fmodf(age, (f32)life);
    if (plane && age >= (f32)life) return true;   // (a plane mesh plays once)
    const f32 t = age / (f32)life;
    const u32 n0 = rd32(d + 0x60), n1 = rd32(d + 0x64), n2 = rd32(d + 0x68), n4 = rd32(d + 0x70);
    f32 c0[3] = { rdf(d + 0x9A0), rdf(d + 0x9A4), rdf(d + 0x9A8) }, c1[3] = { rdf(d + 0x9B0), rdf(d + 0x9B4), rdf(d + 0x9B8) };
    f32 a0 = rdf(d + 0x9AC), sc[3] = { 1.0F, 1.0F, 1.0F }, av[3] = { a0, a0, a0 };
    if (n0) eval_ckeys(d + 0x3C0, n0, t, c0);
    if (n2) eval_ckeys(d + 0x4C0, n2, t, c1);
    if (n1) eval_ckeys(d + 0x440, n1, t, av);
    if (n4) eval_keys(d + 0x600, n4, t, sc);
    const f32 gain = envf("SM_ULTFX_MGAIN", 1.0F);
    u8 prim[4], env[4];
    for (int c = 0; c < 3; c++) prim[c] = u8c(c0[c] * in->tint[c] * gain), env[c] = u8c(c1[c] * in->tint[c] * gain);
    prim[3] = u8c(av[0] * envf("SM_ULTFX_MALPHA", 1.0F)), env[3] = 0;
    // claim ult.vfx.plane-emitters: a plane mesh (a ring / disc model on a status or buff effect) is sized in the model's own units: the record's scale x the model's radius x PLK x the request size
    const f32 mzk = !in->art && !strcmp(m->name, "ring1") && wdir_muzzle(p->eff->h[in->handle].name) ? envf("SM_ULTFX_W31DMK", 0.1F) : 1.0F;   // (round 31d: a muzzle ring's mesh (shot1 / impact1 are not) is in tenths: radius 27 x 0.26 x 0.1 = 7 units at age 3)
    // (a weapon's kept body, Lucario's Aura Sphere: in the model's own units like a plane, x the request size; with the effect unit on top the ball stood 4 x the game's, PB-E2-LU)
    const f32 k = mzk * (plane ? envf("SM_ULTFX_PLK", 0.75F) * in->scale / u->unit : in->art && in->keep ? envf("SM_ULTFX_ARTBODYK", 1.0F) * in->scale / u->unit : in->scale * envf("SM_ULTFX_MESHK", 1.0F) * (in->amb ? 0.91F : 1.0F));
    f32 S[3] = { rdf(d + 0x9C0) * sc[0] * k, rdf(d + 0x9C4) * sc[1] * k, rdf(d + 0x9C8) * sc[2] * k };
    if (!in->art && !strcmp(m->name, "shot1") && muzzle_muzzle_ring(p->eff->h[in->handle].name)) muzzle_shot_scale(S);   // (round 32d)
    f32 us = rdf(d + 0x2E0), vs = rdf(d + 0x2E4);
    if (us == 0.0F) us = 1.0F;
    if (vs == 0.0F) vs = 1.0F;
    const f32 slk = ult_vfx_rec_uv_slides(d, 0) || SM_ENV_ONCE("SM_ULTFX_SLIDEALL") ? envf("SM_ULTFX_MSCROLL", 1.0F) : 0.0F;   // (claim ult.vfx.uv-translate-flag)
    const f32 su = rdf(d + 0x2C0) * age * slk, sv = rdf(d + 0x2C4) * age * slk;
    us *= envf("SM_ULTFX_MUS", in->amb ? 0.12F : 1.0F), vs *= envf("SM_ULTFX_MVS", in->amb ? 0.3F : 1.0F);   // (the swirl: the texture is stretched along the ring, fitted)
    const bool band03 = plane && t0 >= 0 && strstr(p->eff->tex[t0].name, "ring03"), band07 = plane && t0 >= 0 && strstr(p->eff->tex[t0].name, "ring07");
    const f32 facek = envf("SM_ULTFX_MFACE", in->amb ? 0.7F : 0.0F);
    // the record's rotation: start angles (0x700 .. 0x708), a per-frame turn (0x720 .. 0x728) that decays by 0x72C each frame (claim ult.vfx.plane-emitters)
    f32 spin = 0.0F;
    if (plane) {
        const f32 dk = rdf(d + 0x72C), n = (f32)(in->age > start ? in->age - start : 0);
        spin = dk > 0.0F && dk < 0.9999F ? dk * (1.0F - powf(dk, n)) / (1.0F - dk) : n;
    }
    const f32 ra[3] = { plane ? rdf(d + 0x700) + rdf(d + 0x720) * spin : in->mrot[0] * 0.01745329F, plane ? rdf(d + 0x704) + rdf(d + 0x724) * spin : in->mrot[1] * 0.01745329F,
                        plane ? rdf(d + 0x708) + rdf(d + 0x728) * spin : in->mrot[2] * 0.01745329F };
    const f32 cx = cosf(ra[0]), sx = sinf(ra[0]), cy = cosf(ra[1]), sy = sinf(ra[1]), cz = cosf(ra[2]), sz = sinf(ra[2]);
    f32 bax[3][3] = { { view->inv_view[0][0], view->inv_view[1][0], view->inv_view[2][0] }, { view->inv_view[0][1], view->inv_view[1][1], view->inv_view[2][1] },
                      { view->inv_view[0][2], view->inv_view[1][2], view->inv_view[2][2] } };   // (a billboard model: the camera's axes, z toward the camera)
    const f32 (*AX)[3] = bb ? (const f32 (*)[3])bax : (const f32 (*)[3])s_ax;
    f32 zlo = 1e9F, zhi = -1e9F, xyext = 0.0F;
    for (u32 i = 0; i < me->nv; i++) {
        zlo = fminf(zlo, me->pos[i][2]), zhi = fmaxf(zhi, me->pos[i][2]);
        xyext = fmaxf(xyext, fmaxf(fabsf(me->pos[i][0]), fabsf(me->pos[i][1])));
    }
    const bool ground = plane && !bb && (d[0x8AA] == 4 || d[0x8AA] == 6) && zhi - zlo < 0.02F * xyext;   // (only a model flat in its x-y plane is laid down; a standing model keeps its own axes)
       // (kinds 4 and 6: the model lies in the effect's ground plane at rest, 6 turned by the record's Euler angles: the status rings' +-30 degrees about z tilt it)
    const f32 spa = envf("SM_ULTFX_SPA", 0.75F), sp0 = envf("SM_ULTFX_SP0", -0.8F), spk = envf("SM_ULTFX_SPK", 0.0F);
    f32 (*W)[3] = malloc(sizeof *W * me->nv);
    bool *ok = malloc(me->ni / 3 + 1);
    f32 *fac = malloc(sizeof *fac * (me->ni / 3 + 1));
    if (!W || !ok || !fac) {
        free(W);
        free(ok);
        free(fac);
        return true;
    }
    for (u32 i = 0; i < me->nv; i++) {
        f32 a[3] = { me->pos[i][0] * S[0], me->pos[i][1] * S[1], me->pos[i][2] * S[2] };
        if (ground) { const f32 ay = a[1]; a[1] = a[2], a[2] = -ay; }
        const f32 b[3] = { a[0], a[1] * cx - a[2] * sx, a[1] * sx + a[2] * cx };
        const f32 c[3] = { b[0] * cy + b[2] * sy, b[1], -b[0] * sy + b[2] * cy };
        const f32 e[3] = { c[0] * cz - c[1] * sz, c[0] * sz + c[1] * cz, c[2] };
        if (plane) {
            for (int q = 0; q < 3; q++) W[i][q] = pos[q] + AX[0][q] * e[0] + AX[1][q] * e[1] + AX[2][q] * e[2];
        } else {
            W[i][0] = pos[0] + e[0], W[i][1] = pos[1] + e[1], W[i][2] = pos[2] + e[2];
        }
    }
    const f32 eye[3] = { view->inv_view[0][3], view->inv_view[1][3], view->inv_view[2][3] };
    const bool back = strstr(m->name, "_back") != NULL, front = strstr(m->name, "_front") != NULL;
    u32 keep = 0;
    for (u32 q = 0; q < me->ni / 3; q++) {
        const f32 *A = W[me->idx[3 * q]], *B = W[me->idx[3 * q + 1]], *C = W[me->idx[3 * q + 2]];
        const f32 e1[3] = { B[0] - A[0], B[1] - A[1], B[2] - A[2] }, e2[3] = { C[0] - A[0], C[1] - A[1], C[2] - A[2] };
        const f32 nrm[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
        f32 dt = nrm[0] * (eye[0] - A[0]) + nrm[1] * (eye[1] - A[1]) + nrm[2] * (eye[2] - A[2]);
        ok[q] = !((back && dt > 0.0F) || (front && dt < 0.0F)) && !feather_masked(u, p, in, m, me, 3 * q);
        keep += ok[q];
        const f32 nl = sqrtf(nrm[0] * nrm[0] + nrm[1] * nrm[1] + nrm[2] * nrm[2]) * sqrtf((eye[0] - A[0]) * (eye[0] - A[0]) + (eye[1] - A[1]) * (eye[1] - A[1]) + (eye[2] - A[2]) * (eye[2] - A[2]));
        fac[q] = nl > 0.0F ? fabsf(dt) / nl : 0.0F;   // (how squarely the face looks at the camera: the tube's body is lit, its rim fades)
    }
    if (SM_ENV_ONCE("SM_ULTFX_DBG")) {
        f32 lo[3] = { 1e9F, 1e9F, 1e9F }, hi[3] = { -1e9F, -1e9F, -1e9F };
        for (u32 i = 0; i < me->nv; i++)
            for (int a = 0; a < 3; a++) lo[a] = fminf(lo[a], me->pos[i][a]), hi[a] = fmaxf(hi[a], me->pos[i][a]);
        fprintf(stderr, "uvmeshbb %s %.2f %.2f %.2f .. %.2f %.2f %.2f\n", m->name, (double)lo[0], (double)lo[1], (double)lo[2], (double)hi[0], (double)hi[1], (double)hi[2]);
    }
    if (SM_ENV_ONCE("SM_ULTFX_DBG")) {
        f32 ul[2] = { 1e9F, 1e9F }, uh[2] = { -1e9F, -1e9F };
        for (u32 i = 0; i < me->nv; i++)
            for (int a = 0; a < 2; a++) ul[a] = fminf(ul[a], me->uv[i][a]), uh[a] = fmaxf(uh[a], me->uv[i][a]);
        for (u32 i = 0; i < me->nv && i < 40; i += 3) fprintf(stderr, "uvmeshv %s r %.2f th %.0f uv %.3f %.3f\n", m->name, (double)hypotf(me->pos[i][0], me->pos[i][1]), (double)(atan2f(me->pos[i][1], me->pos[i][0]) * 57.29578F), (double)me->uv[i][0], (double)me->uv[i][1]);
        fprintf(stderr, "uvmeshuv %s uv %.3f %.3f .. %.3f %.3f us %.2f vs %.2f scroll %.3f %.3f\n", m->name, (double)ul[0], (double)ul[1], (double)uh[0], (double)uh[1], (double)us, (double)vs, (double)su, (double)sv);
    }
    if (SM_ENV_ONCE("SM_ULTFX_DBG")) fprintf(stderr, "uvmesh %s/%s model %s tris %u/%u tex %u age %.1f alpha %.2f col %.2f %.2f %.2f S %.1f %.1f %.1f\n", p->eff->h[in->handle].name, m->name, me->name, keep, me->ni / 3, st.tex, (double)age, (double)av[0], (double)c0[0], (double)c0[1], (double)c0[2], (double)S[0], (double)S[1], (double)S[2]);
    if (keep) {
        VfxVert *v = vfx_dl_tris(dl, &st, keep * 3);
        u32 o = 0;
        for (u32 q = 0; q < me->ni / 3; q++) {
            if (!ok[q]) continue;
            for (u32 c = 0; c < 3; c++, o++) {
                const u32 ix = me->idx[3 * q + c];
                memset(&v[o], 0, sizeof v[o]);
                memcpy(v[o].pos, W[ix], sizeof v[o].pos);
                v[o].uv[0] = me->uv[ix][0] * us + su, v[o].uv[1] = me->uv[ix][1] * vs + sv;
                if (!in->art && !strcmp(m->name, "ring1") && muzzle_muzzle_ring(p->eff->h[in->handle].name)) muzzle_ring_uv(me->pos[ix], v[o].uv);   // (round 32d)
                if (plane && band03) v[o].uv[1] = 0.072F + 0.056F * (1.0F - me->uv[ix][1]);   // claim ult.vfx.ring-strips: ring03 is a strip (the band at rows 0.072 .. 0.128 is the whole ring), not a radial ramp
                memcpy(v[o].prim, prim, 4);
                memcpy(v[o].env, env, 4);
                f32 am = facek > 0.0F ? powf(fac[q], facek) : 1.0F;
                if (in->amb) {   // the portal is a spiral: bright on one side of the ring, thinning to a tail on the other (fitted; the game's indirect warp is unread)
                    const f32 ph = atan2f(me->pos[ix][2], me->pos[ix][0]);
                    am *= fmaxf(0.0F, 1.0F - spa * 0.5F * (1.0F + cosf(ph - sp0)));
                    v[o].uv[0] += spk * ph;
                    {   // the band sits on the torus's outer side (inner radius 13, outer 21.6: the portal's inside shows the fire behind it); fitted
                        const f32 rr = hypotf(me->pos[ix][0], me->pos[ix][2]), q = fminf(1.0F, fmaxf(0.0F, (rr - envf("SM_ULTFX_SWR0", 13.0F)) / envf("SM_ULTFX_SWR1", 8.6F)));
                        if (back || front) am *= powf(q * q * (3.0F - 2.0F * q), back ? envf("SM_ULTFX_SWRB", 4.0F) : envf("SM_ULTFX_SWRK", 1.2F));
                        else am *= envf("SM_ULTFX_R1A", 1.0F);
                    }
                }
                if (plane && band03) am *= fminf(1.0F, fmaxf(0.0F, (0.3F - me->uv[ix][1]) / 0.18F));   // (the strip's ring is a bright rim: the outer fifth of the annulus)
                if (plane && band07) am *= fmaxf(0.0F, 1.0F - fabsf(me->uv[ix][1] - 0.5F) / 0.06F);   // (ring07: a thin bright line at the middle row of the sheet, the rest is the faint striping the game's second sampler masks)
                if (am != 1.0F) v[o].prim[3] = u8c((f32)prim[3] / 255.0F * am);
            }
        }
    }
    free(fac);
    free(ok);
    free(W);
    return true;
}

// claim ult.vfx.jump-aerial: the double jump's SYS_JUMP_AERIAL is three emitters the generic path draws wrongly (ring1's texture is a strip, impact1's cels are fans of spikes).
// The game: ring1 = rings of a thin white line (ef_cmn_ring06: a bright row across dark stripes that break it up) lying nearly flat at the feet, a new one every 2 frames (3),
// each opening ~1.15 units a frame and staying where it was made; flash1 = the 3-cel star (impactflash01) at the feet, 13 units across, one cel a frame; impact1 = copies of the
// spike cels (impact00, one row per age) standing on the feet in a fan, 5 -> 10 units long over its 5 frames.
static bool draw_jump_aerial(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], const UltEffEmitter *m, u32 start, u32 life, const VfxView *view, VfxDrawList *dl)
{
    if (in->art || in->amb || strcmp(p->eff->h[in->handle].name, "SYS_JUMP_AERIAL")) return false;
    const bool ring = !strcmp(m->name, "ring1"), imp = !strcmp(m->name, "impact1"), fl = !strcmp(m->name, "flash1");
    if (!ring && !imp && !fl) return false;
    const s32 t0 = ult_eff_emitter_tex(p->eff, m, 0);
    if (t0 < 0) return true;
    VfxState st = vfx_state_default();
    st.tex = tex_of(u, p, t0);
    if (!st.tex && u->gpu.tex_create) return true;
    st.blend = VFX_BLEND_ALPHA;
    const f32 R[3] = { view->inv_view[0][0], view->inv_view[1][0], view->inv_view[2][0] };
    const f32 U[3] = { view->inv_view[0][1], view->inv_view[1][1], view->inv_view[2][1] };
    const f32 a = (f32)(in->age - start), k = in->scale / u->unit;
    u8 pr[4][4], en[4][4] = { { 0 } };
    f32 P[4][3], UV[4][2];
    if (ring) {
        st.flags = VFX_REPEAT;
        st.blend = VFX_BLEND_ADD;
        const u32 M = 48;
        for (u32 r = 0; r < 3; r++) {
            const f32 ra = a - 2.0F * (f32)r;
            if (ra < 0.0F || ra > envf("SM_ULTFX_JARL", 14.0F)) continue;
            const f32 Ro = (0.6F + envf("SM_ULTFX_JARV", 1.15F) * ra) * k, hw = envf("SM_ULTFX_JARW", 0.6F) * k, sq = envf("SM_ULTFX_JARS", 0.25F);
            const f32 fade = ra < 9.0F ? 1.0F : 1.0F - (ra - 9.0F) / 5.0F;
            for (u32 j = 0; j < M; j++) {
                const f32 th[2] = { 6.2831853F * (f32)j / (f32)M, 6.2831853F * (f32)(j + 1) / (f32)M };
                const int ti[4] = { 0, 1, 1, 0 };
                const f32 rr[4] = { Ro + hw, Ro + hw, Ro - hw, Ro - hw };
                for (int q = 0; q < 4; q++) {
                    const f32 ex = rr[q] * cosf(th[ti[q]]), ey = rr[q] * sinf(th[ti[q]]) * sq;
                    for (int c = 0; c < 3; c++) P[q][c] = pos[c] + R[c] * ex + U[c] * ey;
                    UV[q][0] = (f32)j / (f32)M * 2.0F + (ti[q] ? 2.0F / (f32)M : 0.0F);
                    UV[q][1] = rr[q] > Ro ? 0.4F : 0.6F;
                    pr[q][0] = pr[q][1] = pr[q][2] = 255, pr[q][3] = u8c(fade);
                }
                uv_quadk(dl, &st, NULL, P, UV, pr, en);
                uv_quadk(dl, &st, NULL, P, UV, pr, en);   // (twice: the texture's line is a 0.7 grey, the game's rings are white)
            }
        }
        return true;
    }
    if (a >= (f32)(fl ? 3 : life)) return true;
    const f32 cy = envf("SM_ULTFX_JAUP", 1.5F) * k;
    if (fl) {   // the star: cel a of three
        const f32 hs = envf("SM_ULTFX_JAFS", 5.5F) * k * (1.0F + 0.15F * a);
        const f32 cx[4] = { -1, 1, 1, -1 }, cyy[4] = { 1, 1, -1, -1 };
        for (int q = 0; q < 4; q++) {
            for (int c = 0; c < 3; c++) P[q][c] = pos[c] + U[c] * cy + R[c] * cx[q] * hs + U[c] * cyy[q] * hs;
            UV[q][0] = (floorf(a * 0.7F) + (cx[q] > 0 ? 1.0F : 0.0F)) / 3.0F, UV[q][1] = cyy[q] > 0 ? 0.0F : 1.0F;
            pr[q][0] = pr[q][1] = pr[q][2] = 255, pr[q][3] = 255;
        }
        uv_quadk(dl, &st, NULL, P, UV, pr, en);
        return true;
    }
    {   // the spike fan: copies of cel row (age) of impact00 turned about the base
        const u32 N = (u32)envf("SM_ULTFX_JAN", 6.0F);
        const f32 L = (envf("SM_ULTFX_JAL0", 4.2F) + envf("SM_ULTFX_JAL1", 1.1F) * a) * k;
        const f32 fade = a < 3.0F ? 1.0F : 1.0F - (a - 3.0F) / 2.0F;
        u32 sd = in->seed ^ 0x9E3779B9u;
        const f32 row = a < 3.0F ? 0.0F : 1.0F;   // (the wide mass with spikes, then the broken one)
        for (u32 j = 0; j < N; j++) {
            const f32 ph = (-1.9F + 3.8F * ((f32)j + rnd01(&sd) * 0.6F) / (f32)N);   // radians from straight up, mostly the upper half
            const f32 dx = sinf(ph), dy = cosf(ph), hq = L / 0.8F, wq = hq * envf("SM_ULTFX_JAW", 0.5F);
            const f32 bx[4] = { -wq, wq, wq, -wq }, by[4] = { hq, hq, 0, 0 };
            for (int q = 0; q < 4; q++) {
                const f32 ex = bx[q] * dy + by[q] * dx, ey = -bx[q] * dx + by[q] * dy;
                for (int c = 0; c < 3; c++) P[q][c] = pos[c] + U[c] * cy + R[c] * ex + U[c] * ey;
                UV[q][0] = bx[q] > 0 ? 1.0F : 0.0F, UV[q][1] = (row + (by[q] > 0 ? 0.0F : 1.0F)) / 4.0F;
                pr[q][0] = pr[q][1] = pr[q][2] = 255, pr[q][3] = u8c(fade);
            }
            uv_quadk(dl, &st, NULL, P, UV, pr, en);
        }
    }
    return true;
}
// PB-MARIO-B (claim ult.vfx.cape-flash): MARIO_SUPERMANT_FLASH, the cape's reflect flash, as the game's frames show it (pbmb_fx 393 .. 399, Dream Land): a four-ray
// sparkle (flash1 / flash1_add: a mesh of rays on ef_mario_flash01, one ray per quad here) in an X, and a yellow ring about 10 units across (ring1: a mesh ring on
// ef_mario_ring00's 1 x 4 strips, which the quad path drew as a white box of the whole sheet), both gone by the 8th frame. Sizes and colours fitted by eye; line1 and
// flare1_add stay on the generic path. Divergence ult.vfx.partial.
static bool draw_supermant_flash(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], const UltEffEmitter *m, const VfxView *view, VfxDrawList *dl)
{
    if (in->art || in->amb || strcmp(p->eff->h[in->handle].name, "MARIO_SUPERMANT_FLASH") || SM_ENV_ONCE("SM_ULTFX_OLDCAPE")) return false;
    const char *n = m->name;
    const bool ray = !strcmp(n, "flash1"), ring = !strcmp(n, "ring1");
    if (!ray && !ring) return !strcmp(n, "flash1_add");   // (flash1_add: the additive copy of the rays, drawn with them)
    const f32 a = (f32)in->age, k = in->scale / u->unit;
    if (a > 7.0F) return true;
    const f32 fade = 1.0F - a / 8.0F;
    const f32 R[3] = { view->inv_view[0][0], view->inv_view[1][0], view->inv_view[2][0] };
    const f32 U[3] = { view->inv_view[0][1], view->inv_view[1][1], view->inv_view[2][1] };
    VfxState st = vfx_state_default();
    st.blend = VFX_BLEND_ADD;
    u8 pr[4][4], en[4][4] = { { 0 } };
    f32 P[4][3], UV[4][2];
    if (ray) {
        const s32 t0 = ult_eff_emitter_tex(p->eff, m, 0);
        st.tex = t0 >= 0 ? tex_of(u, p, t0) : 0;
        if (!st.tex && u->gpu.tex_create) return true;
        const f32 len = envf("SM_ULTFX_CFRL", 7.0F) * k * (0.8F + 0.06F * a), wid = len * 0.35F;
        for (u32 j = 0; j < 4; j++) {   // the rays from the centre: the texture's wide end (v 1) at the centre, its tip (v 0) out
            const f32 th = 0.785398F + 1.570796F * (f32)j, cx = cosf(th), cy = sinf(th);
            const f32 ox[4] = { -wid * 0.5F, wid * 0.5F, wid * 0.5F, -wid * 0.5F }, oy[4] = { len, len, 0, 0 };
            static const f32 kuv[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
            for (int q = 0; q < 4; q++) {
                const f32 lx = ox[q] * cy + oy[q] * cx, ly = -ox[q] * cx + oy[q] * cy;
                for (int c = 0; c < 3; c++) P[q][c] = pos[c] + R[c] * lx + U[c] * ly;
                UV[q][0] = kuv[q][0], UV[q][1] = kuv[q][1];
                pr[q][0] = 255, pr[q][1] = 250, pr[q][2] = 225, pr[q][3] = u8c(fade);
            }
            uv_quadk(dl, &st, pos, P, UV, pr, en);
        }
        return true;
    }
    // the ring: a soft annulus in the camera's plane, opening from 4.5 units
    const f32 r = envf("SM_ULTFX_CFRR", 4.5F) * k * (1.0F + 0.07F * a), th = 0.9F * k;
    const u32 M = 32;
    for (u32 s = 0; s < 2; s++) {   // the band is brightest at its middle radius, fading to both edges
        const f32 r0 = s ? r : r - th, r1 = s ? r + th : r;
        for (u32 j = 0; j < M; j++) {
            const f32 a0 = 6.283185F * (f32)j / (f32)M, a1 = 6.283185F * (f32)(j + 1) / (f32)M;
            const f32 rr[4] = { r0, r0, r1, r1 }, aa[4] = { a0, a1, a1, a0 };
            for (int q = 0; q < 4; q++) {
                for (int c = 0; c < 3; c++) P[q][c] = pos[c] + R[c] * rr[q] * cosf(aa[q]) + U[c] * rr[q] * sinf(aa[q]);
                UV[q][0] = UV[q][1] = 0.0F;
                const bool mid = (s == 0) == (q >= 2);
                pr[q][0] = 255, pr[q][1] = 225, pr[q][2] = 90, pr[q][3] = u8c(mid ? fade * 0.9F : 0.0F);
            }
            uv_quadk(dl, &st, pos, P, UV, pr, en);
        }
    }
    return true;
}

// claim ult.vfx.smash-flash: SYS_SMASH_FLASH (a roll / spot dodge / air dodge start) is twelve emitters the generic path drew as a boxed flashline cel at the feet. The game (ult23/roll,
// ticks 479-488) shows, on the spot where the roll starts (it stays there, the fighter rolls through it): a dark blue translucent disc ~2.2 fighter heights wide fading in 6 frames, a
// blue-white glow with a white core, a thin white ring opening from ~4 units that thickens, then breaks into curved arcs on the side the fighter rolls to, and an X of two thin
// white streaks (one long streak through the ring at ages 1-4, turning each frame). Drawn camera-facing from the camera's right / up axes, one emitter each.
static bool draw_smash_flash(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], const UltEffEmitter *m, const VfxView *view, VfxDrawList *dl)
{
    if (in->art || in->amb || strcmp(p->eff->h[in->handle].name, "SYS_SMASH_FLASH")) return false;
    // (PB-NOTES-D: only a dodge's: a smash attack's charge glint is the same set at its weapon / hand, a small sparkle in the game (pbnd l_fs 312), which this
    // disc 2.2 fighters wide was drawn for too: Link's "way overscaled glint")
    if (!in->dodge && !SM_ENV_ONCE("SM_PBND_SFALL")) return false;
    const char *n = m->name;
    const bool disc = !strcmp(n, "rainbow1_b"), glow = !strcmp(n, "flare1_add"), core = !strcmp(n, "flare2_add"), ring = !strcmp(n, "ring1"), arcs = !strcmp(n, "rainbow1"),
               s1a = !strcmp(n, "flashline1a"), s1b = !strcmp(n, "flashline1b"), s2 = !strcmp(n, "flashline2");
    if (!disc && !glow && !core && !ring && !arcs && !s1a && !s1b && !s2) return true;   // (the other six are the add / back copies of these)
    const f32 a = (f32)in->age, k = in->scale / u->unit;
    if (a > 9.0F) return true;
    const f32 R[3] = { view->inv_view[0][0], view->inv_view[1][0], view->inv_view[2][0] };
    const f32 U[3] = { view->inv_view[0][1], view->inv_view[1][1], view->inv_view[2][1] };
    const f32 sg = (in->fx < 0 ? -1.0F : 1.0F) * envf("SM_ULTFX_SFDIR", 1.0F);
    f32 C[3];
    const f32 lift = envf("SM_ULTFX_SFLIFT", 3.0F) * k;
    for (int c = 0; c < 3; c++) C[c] = pos[c] + U[c] * lift;
    VfxState st = vfx_state_default();
    st.blend = VFX_BLEND_ALPHA;
    u8 pr[4][4], en[4][4] = { { 0 } };
    f32 P[4][3], UV[4][2];
    if (disc || glow || core) {   // radial gradients (the sheet's white top row: ef_cmn_grade00, v 0)
        {
            const UltEffSet *es = &p->eff->set[in->set];
            for (u32 k2 = 0; k2 < es->count; k2++) {
                const UltEffEmitter *gm = &p->eff->em[es->first + k2];
                if (!strcmp(gm->name, "flare1_add")) st.tex = tex_of(u, p, ult_eff_emitter_tex(p->eff, gm, 0));
            }
        }
        if (!st.tex && u->gpu.tex_create) return true;
        const f32 Rr = (disc ? envf("SM_ULTFX_SFDR", 14.0F) * (1.0F + 0.04F * a) : glow ? envf("SM_ULTFX_SFGR", 8.5F) : envf("SM_ULTFX_SFCR", 2.6F)) * k;
        const f32 fa[10] = { 1, 1, 0.55F, 0.35F, 0.22F, 0.12F, 0.06F, 0.03F, 0.01F, 0 };
        const f32 amp = fa[(u32)a] * (disc ? envf("SM_ULTFX_SFDA", 2.5F) : glow ? (a < 1.0F ? 0.8F : 2.0F) * (1.0F - a * 0.1F) : (a < 1.0F ? 0.0F : 1.0F));
        if (SM_ENV_ONCE("SM_ULTFX_DBG")) fprintf(stderr, "sfdisc %s a %.0f amp %.2f tex %u R %.2f k %.2f\n", n, (double)a, (double)amp, st.tex, (double)Rr, (double)k);
        if (amp <= 0.0F) return true;
        if (!disc) st.blend = VFX_BLEND_ADD;
        const f32 col[3] = { disc ? 0.10F : glow ? 0.45F : 1.0F, disc ? 0.16F : glow ? 0.6F : 1.0F, disc ? 0.62F : 1.0F };
        const u32 M = 24, S = 4;
        const f32 ox = disc ? envf("SM_ULTFX_SFDOX", 2.5F) * k * sg : 0.0F;
        for (u32 s = 0; s < S; s++) {
            const f32 r0 = Rr * (f32)s / (f32)S, r1 = Rr * (f32)(s + 1) / (f32)S;
            const f32 f0 = 1.0F - (f32)s / (f32)S, f1 = 1.0F - (f32)(s + 1) / (f32)S;
            const f32 al0 = amp * f0 * f0, al1 = amp * f1 * f1;
            for (u32 j = 0; j < M; j++) {
                const f32 th[2] = { 6.2831853F * (f32)j / (f32)M, 6.2831853F * (f32)(j + 1) / (f32)M };
                const int ti[4] = { 0, 1, 1, 0 };
                const f32 rr[4] = { r1, r1, r0, r0 };
                for (int q = 0; q < 4; q++) {
                    const f32 ex = rr[q] * cosf(th[ti[q]]) + ox, ey = rr[q] * sinf(th[ti[q]]);
                    for (int c = 0; c < 3; c++) P[q][c] = C[c] + R[c] * ex + U[c] * ey;
                    UV[q][0] = 0.5F, UV[q][1] = 0.5F;
                    pr[q][0] = u8c(col[0]), pr[q][1] = u8c(col[1]), pr[q][2] = u8c(col[2]), pr[q][3] = u8c(q < 2 ? al1 : al0);
                }
                uv_quadk(dl, &st, NULL, P, UV, pr, en);
            }
        }
        return true;
    }
    const s32 t0 = ult_eff_emitter_tex(p->eff, m, 0);
    if (t0 < 0) return true;
    st.tex = tex_of(u, p, t0);
    if (!st.tex && u->gpu.tex_create) return true;
    if (ring || arcs) {   // the ring: a thin circle opening and thickening (ages 0-2), then arcs on the rolling side (ages 2-9)
        st.flags = VFX_REPEAT;
        st.blend = VFX_BLEND_ADD;
        f32 r, hw, mid, span, al;
        if (ring) {
            if (a > 2.0F) return true;
            r = (3.6F + 1.0F * a) * k, hw = (0.12F + 0.1F * a) * k, mid = 0.0F, span = 3.1415927F, al = 1.0F;
        } else {
            if (a < 2.0F) return true;
            const bool back = a < 4.0F;
            r = (back ? 7.0F + 0.4F * (a - 2.0F) : 8.0F + 0.35F * (a - 4.0F)) * k, hw = (back ? 0.7F : 1.0F) * k;
            mid = back ? 3.1415927F : 0.0F, span = (back ? 1.2F : 1.1F), al = a < 7.0F ? 1.0F : 1.0F - (a - 7.0F) / 3.0F;
        }
        const f32 oxc = arcs && a >= 4.0F ? envf("SM_ULTFX_SFAX", 1.0F) * k * sg : 0.0F;
        const u32 M = 36;
        for (u32 j = 0; j < M; j++) {
            const f32 t0a = mid - span + 2.0F * span * (f32)j / (f32)M, t1a = mid - span + 2.0F * span * (f32)(j + 1) / (f32)M;
            const f32 th[2] = { t0a, t1a };
            const int ti[4] = { 0, 1, 1, 0 };
            for (int q = 0; q < 4; q++) {
                const f32 tt = th[ti[q]], taper = ring ? 1.0F : fmaxf(0.15F, cosf((tt - mid) / span * 1.5707963F));
                const f32 rr = r + (q < 2 ? 1.0F : -1.0F) * hw * taper;
                const f32 ex = sg * rr * cosf(tt) + oxc, ey = rr * sinf(tt);
                for (int c = 0; c < 3; c++) P[q][c] = C[c] + R[c] * ex + U[c] * ey;
                UV[q][0] = (f32)(j + (ti[q])) / (f32)M * 2.0F;
                UV[q][1] = q < 2 ? 0.072F : 0.128F;
                const f32 ca = al * (ring ? 1.0F : 0.9F);
                pr[q][0] = 255, pr[q][1] = 255, pr[q][2] = 255, pr[q][3] = u8c(ca);
            }
            uv_quadk(dl, &st, NULL, P, UV, pr, en);
            uv_quadk(dl, &st, NULL, P, UV, pr, en);
        }
        return true;
    }
    // the streaks: a wedge cel (flashline00's first, the spike at v 0 .. 0.25) from the centre out, both ways
    st.blend = VFX_BLEND_ADD;
    f32 ang, L, wd;
    if (s2) {   // the long streak through the ring, turning each frame
        if (a < 1.0F || a > 5.0F) return true;
        static const f32 degs[6] = { 0, 98, 125, 48, 44, 40 };
        static const f32 lens[6] = { 0, 20, 17, 14, 11, 9 };
        ang = degs[(u32)a] * 0.0174533F, L = lens[(u32)a] * k, wd = 0.55F * k;
    } else {
        if (a > 7.0F) return true;
        ang = (s1a ? 32.0F : 148.0F) * 0.0174533F;
        L = (a < 1.0F ? 4.0F + 3.0F * a : 8.5F - 0.4F * (a - 1.0F)) * k, wd = 1.1F * k;
        if (a >= 6.0F) L *= 1.0F - (a - 6.0F) * 0.5F;
    }
    for (int h = 0; h < 2; h++) {
        const f32 dir = (h ? 3.1415927F : 0.0F) + ang;
        const f32 dx = sg * cosf(dir), dy = sinf(dir), nx = -dy, ny = dx;
        const f32 bx[4] = { -1, 1, 1, -1 }, by[4] = { 1, 1, 0, 0 };
        for (int q = 0; q < 4; q++) {
            const f32 ex = by[q] * L * dx + bx[q] * wd * (by[q] > 0.5F ? 0.0F : 1.0F) * nx, ey = by[q] * L * dy + bx[q] * wd * (by[q] > 0.5F ? 0.0F : 1.0F) * ny;
            for (int c = 0; c < 3; c++) P[q][c] = C[c] + R[c] * ex + U[c] * ey;
            UV[q][0] = bx[q] > 0 ? 0.25F : 0.0F, UV[q][1] = by[q] > 0.5F ? 0.2F : 1.0F;
            pr[q][0] = 235, pr[q][1] = 245, pr[q][2] = 255, pr[q][3] = 255;
        }
        uv_quadk(dl, &st, NULL, P, UV, pr, en);
    }
    return true;
}

// claim ult.vfx.cliff-catch: SYS_CLIFF_CATCH (a ledge grab) beside the game (ult25/ledge ticks 397-406, Mario 14 px per unit): the yellow star at the grabbing hand, then a fan of
// five or six thin green streaks about 6 units long flying out from the hand on the open side (ages 1-3, line1), then two cyan swirl rings (spiral1 / 2) about 5 units across,
// centred a little off the hand toward the stage, thickening and turning for ~6 frames. The generic path drew the spiral as a standing blue column and line1 as one sliver.
static bool draw_cliff_catch(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], const UltEffEmitter *m, const VfxView *view, VfxDrawList *dl)
{
    if (in->art || in->amb || strcmp(p->eff->h[in->handle].name, "SYS_CLIFF_CATCH") || SM_ENV_ONCE("SM_ULTFX_NOCC")) return false;
    const bool sp1 = !strcmp(m->name, "spiral1"), sp2 = !strcmp(m->name, "spiral2"), ln = !strcmp(m->name, "line1");
    if (!sp1 && !sp2 && !ln) return false;
    const f32 a = (f32)in->age, k = in->scale / u->unit;
    const f32 R[3] = { view->inv_view[0][0], view->inv_view[1][0], view->inv_view[2][0] };
    const f32 U[3] = { view->inv_view[0][1], view->inv_view[1][1], view->inv_view[2][1] };
    const f32 sg = (in->fx < 0 ? -1.0F : 1.0F) * envf("SM_ULTFX_CCDIR", -1.0F);
    const s32 t0 = ult_eff_emitter_tex(p->eff, m, 0);
    VfxState st = vfx_state_default();
    st.tex = t0 >= 0 ? tex_of(u, p, t0) : 0;
    if (!st.tex && u->gpu.tex_create) return true;
    st.blend = VFX_BLEND_ADD;
    st.flags = VFX_REPEAT;
    u8 pr[4][4], en[4][4] = { { 0 } };
    f32 P[4][3], UV[4][2];
    if (ln) {
        if (a < 1.0F || a > 4.0F) return true;
        const f32 ta = a - 1.0F;
        static const f32 degs[6] = { -55, -22, 8, 38, 68, 98 }, lens[6] = { 5.5F, 6.5F, 6.0F, 5.0F, 7.0F, 6.0F };
        for (int j = 0; j < 6; j++) {
            const f32 an = degs[j] * 0.0174533F, dx = sg * cosf(an), dy = sinf(an), nx = -dy, ny = dx;
            const f32 r0 = (1.8F + 1.1F * ta) * k, r1 = r0 + lens[j] * k * (1.0F - 0.2F * ta), hw = 2.4F * k;
            const f32 al = 1.0F - 0.3F * ta;
            for (int q = 0; q < 4; q++) {
                const f32 rr = (q == 0 || q == 3) ? r0 : r1, sd = (q == 0 || q == 1) ? -1.0F : 1.0F, w = hw * ((q == 0 || q == 3) ? 0.6F : 1.0F);
                const f32 ex = dx * rr + nx * sd * w, ey = dy * rr + ny * sd * w;
                for (int c = 0; c < 3; c++) P[q][c] = pos[c] + R[c] * ex + U[c] * ey;
                UV[q][0] = sd < 0 ? 0.0F : 1.0F, UV[q][1] = (q == 0 || q == 3) ? 1.0F : 0.0F;
                pr[q][0] = u8c(0.35F), pr[q][1] = u8c(1.0F), pr[q][2] = u8c(0.55F), pr[q][3] = u8c(al);
            }
            uv_quadk(dl, &st, NULL, P, UV, pr, en);
        }
        return true;
    }
    // the swirl rings
    if (a < 2.0F || a > 9.0F) return true;
    const f32 ta = a - 2.0F;
    const f32 r = ((sp1 ? 3.2F : 2.4F) + 0.45F * ta) * k, hw = (1.0F + 0.15F * ta) * k, al = 1.0F - ta / 7.5F;
    const f32 cx = sg * 2.6F * k, cy = 1.0F * k, rot = (sp1 ? 1.0F : -1.0F) * 0.7F * ta + (sp1 ? 0.0F : 2.2F), span = sp1 ? 4.4F : 3.6F;
    const u32 M = 28;
    for (u32 j = 0; j < M; j++) {
        const f32 th[2] = { rot + span * (f32)j / (f32)M, rot + span * (f32)(j + 1) / (f32)M };
        const int ti[4] = { 0, 1, 1, 0 };
        for (int q = 0; q < 4; q++) {
            const f32 tt = th[ti[q]], taper = 1.0F;
            const f32 rr = r + (q < 2 ? 1.0F : -1.0F) * hw * (0.25F + 0.75F * taper);
            const f32 ex = cx + sg * rr * cosf(tt), ey = cy + rr * sinf(tt);
            for (int c = 0; c < 3; c++) P[q][c] = pos[c] + R[c] * ex + U[c] * ey;
            UV[q][0] = q < 2 ? 0.0F : 1.0F, UV[q][1] = (f32)(j + ti[q]) / (f32)M;
            pr[q][0] = u8c(0.25F), pr[q][1] = u8c(0.75F), pr[q][2] = u8c(1.0F), pr[q][3] = u8c(al * taper);
        }
        uv_quadk(dl, &st, NULL, P, UV, pr, en);
    }
    return true;
}

// a hexagon in the camera's plane: a fill (centre colour, edge alpha) and/or a rim of width rw outside radius r
static void hex_draw(VfxDrawList *dl, const f32 pos[3], const f32 R[3], const f32 U[3], f32 r, f32 rw, const f32 fillc[3], f32 fill_a, const f32 rimc[3], f32 rim_a)
{
    VfxState st = vfx_state_default();
    st.blend = VFX_BLEND_ADD;
    u8 pr[4][4], en[4][4] = { { 0 } };
    f32 P[4][3], UV[4][2] = { { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 } };
    for (int j = 0; j < 6; j++) {
        const f32 t0a = 1.5707963F + 1.0471976F * (f32)j, t1a = t0a + 1.0471976F;
        if (fill_a > 0.0F) {
            const f32 ex[4] = { r * cosf(t0a), r * cosf(t1a), 0.0F, 0.0F }, ey[4] = { r * sinf(t0a), r * sinf(t1a), 0.0F, 0.0F };
            for (int q = 0; q < 4; q++) {
                for (int c = 0; c < 3; c++) P[q][c] = pos[c] + R[c] * ex[q] + U[c] * ey[q];
                pr[q][0] = u8c(fillc[0]), pr[q][1] = u8c(fillc[1]), pr[q][2] = u8c(fillc[2]), pr[q][3] = u8c(q < 2 ? 0.4F * fill_a : fill_a);
            }
            uv_quadk(dl, &st, NULL, P, UV, pr, en);
        }
        if (rim_a > 0.0F) {
            const f32 rr[4] = { r + rw, r + rw, r, r }, th[4] = { t0a, t1a, t1a, t0a };
            for (int q = 0; q < 4; q++) {
                const f32 ex = rr[q] * cosf(th[q]), ey = rr[q] * sinf(th[q]);
                for (int c = 0; c < 3; c++) P[q][c] = pos[c] + R[c] * ex + U[c] * ey;
                pr[q][0] = u8c(rimc[0]), pr[q][1] = u8c(rimc[1]), pr[q][2] = u8c(rimc[2]), pr[q][3] = u8c(rim_a);
            }
            uv_quadk(dl, &st, NULL, P, UV, pr, en);
        }
    }
}

// claim ult.vfx.reflector: a reflector's hexagons beside the game (ult25/reflect, Fox's Reflector against a laser, ticks 318-322): the reflector is a blue hexagon about 8 units
// across with a bright blue rim (FOX_REF_LOOP's ref1_1, the start flash FOX_REF_FLASH one size up, the generic path drew the flash's single sheet quarter as a blue block), and
// the reflection (SYS_REFLECTION) a white hexagon of the same size, pale blue fill, opening over ~10 frames (the hex00 sheet is one hexagon sector, drawn as a white box).
// claim ult.vfx.shield-hit-disc: the shield hit's noise disc (SYS_SHIELD_DAMAGE noise1; the game, ult25/shield 393-398) is one white dithered disc as big as the bubble with a thin solid
// rim and a blue emblem in the middle, hiding the fighters for ~8 ticks. Baked from ef_cmn_noise00 (white specks of the noise, opaque inside the rim); the other emitters of the three
// sets (shield1 / white1 boxes, the second noise) are not drawn. The bubble's size and centre come from the fighter's shield (s_dw / s_dwk set by uv_draw).
static const World *s_dw;
// R10-U-INKLING2 (claim ult.r10.ink-gauge-side): a flag-0x20 handle (world axes, UvInst.wax 2) takes its owner's facing in its emitters' x translation only.
// Inkling's tank gauge (emitters at x -8.7 in the set) stands to the screen's right of her facing left in the game's sp_inkling_ink_empty 905 .. 1090, its
// marker still on the gauge's left pointing right: the place is mirrored, the drawing is not. SM_ULTFX_NOWAXFACE=1: as before.
static f32 wax_face(const UvInst *in)
{
    if (in->wax != 2 || !s_dw || in->ent < 0 || in->ent >= s_dw->nentities || SM_ENV_ONCE("SM_ULTFX_NOWAXFACE")) return 1.0F;
    return s_dw->entities[in->ent].posture.facing < 0 ? -1.0F : 1.0F;
}
static f32 s_dwk;

static u32 shield_disc_tex(UltVfx *u, UvPkg *p, s32 t)
{
    if (t < 0 || !u->gpu.tex_create) return 0;
    if (p->dis[t][4]) return p->dis[t][4];
    RmImage im;
    char err[128];
    if (!ult_eff_tex_decode(p->eff, (u32)t, &im, err, sizeof err)) return 0;
    // the game's grain is fine: the noise sheet tiled 3 x 3 over the disc
    const u32 S = 256;
    u8 *out = malloc((size_t)S * S * 4);
    if (!out) {
        free(im.rgba);
        return 0;
    }
    for (u32 y = 0; y < S; y++)
        for (u32 x = 0; x < S; x++) {
            const u8 *sp = im.rgba + ((size_t)((y * 3) % im.h) * im.w + (x * 3) % im.w) * 4;
            u8 *px = out + ((size_t)y * S + x) * 4;
            const f32 n = (f32)sp[3] / 255.0F, lum = (f32)sp[0] / 255.0F;
            const f32 dx = ((f32)x + 0.5F) / (f32)S * 2.0F - 1.0F, dy = ((f32)y + 0.5F) / (f32)S * 2.0F - 1.0F, r = sqrtf(dx * dx + dy * dy);
            f32 a = (n < 0.99F ? n : lum) > 0.5F ? 1.0F : 0.5F, c0 = 1.0F, c1 = 1.0F, c2 = 1.0F;
            if (r > 0.95F) a = 1.0F;   // the solid rim
            if (r > 1.0F) a = 0.0F;
            if (r > 0.20F && r < 0.23F) c0 = 0.7F, c1 = 1.0F, c2 = 0.8F;   // the pale green ring round the emblem
            if (r < 0.17F) {   // the emblem: a blue swirl, white at the middle
                const f32 q = r / 0.17F;
                a = 0.55F + 0.3F * (1.0F - q);
                c0 = 0.25F + 0.6F * (1.0F - q), c1 = 0.6F + 0.35F * (1.0F - q), c2 = 1.0F;
            }
            px[0] = (u8)(255.0F * c0), px[1] = (u8)(255.0F * c1), px[2] = (u8)(255.0F * c2), px[3] = (u8)(255.0F * a);
        }
    p->dis[t][4] = u->gpu.tex_create(u->gpu.user, out, S, S, true);
    free(out);
    free(im.rgba);
    return p->dis[t][4];
}

// The shield bubble's two layers (PT1221-LOOKS, claim ult.vfx.shield-bubble-game): SYS_SHIELD's shield1 (additive) and shield_alhpa1 (alpha) are one camera-facing
// disc each from ef_cmn_shield00, a half sphere whose sampler mirrors u (0x9F8 = 0): the left half of the disc is the texture, the right half the same mirrored.
// The generic sprite path neither mirrors nor holds the set together (four rotated half discs, the "petals"), so these two are drawn here, in the shield's sphere
// (the sim's, as the hit test has it), in the instance's colour (the team colour, shield_bubble_prep). shield_sub (kind 2, a subtractive noise of the same map)
// is left out: subtracted in the team colour it drew cyan blotches the game's frames do not show. The other emitters (the rim flares, the start flash) are the
// generic path's, at the set's size. SM_ULTFX_OLDBUBBLE=1: not drawn here.
static bool draw_shield_bubble(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], const UltEffEmitter *m, const VfxView *view, VfxDrawList *dl)
{
    if (in->art || in->amb || ult_vfx_old_bubble() || in->key != (u32)ult_hash40("sys_shield")) return false;
    const bool add = !strcmp(m->name, "shield1"), fill = !strcmp(m->name, "shield_alhpa1");
    if (!strcmp(m->name, "shield_sub")) return true;
    if (!add && !fill) return false;
    if (in->ent < 0 || !s_dw || in->ent >= s_dw->nentities || !(in->shr > 0.0F)) return true;
    const Entity *e = &s_dw->entities[in->ent];
    const f32 r = in->shr * s_dwk;
    const s32 t0 = ult_eff_emitter_tex(p->eff, m, 0);
    VfxState st = vfx_state_default();
    st.blend = add ? VFX_BLEND_ADD : VFX_BLEND_ALPHA;
    st.flags = 0;
    st.tex = t0 >= 0 ? tex_of(u, p, t0) : 0;
    if (!st.tex) return true;
    const f32 R[3] = { view->inv_view[0][0], view->inv_view[1][0], view->inv_view[2][0] };
    const f32 U[3] = { view->inv_view[0][1], view->inv_view[1][1], view->inv_view[2][1] };
    // (the sphere's centre: the sim's while the shield is up, else where the set follows: the dodge's lingering frames)
    f32 C[3] = { pos[0], pos[1], pos[2] };
    if (e->hit.shield.active) C[0] = e->hit.shield.pos.x * s_dwk, C[1] = e->hit.shield.pos.y * s_dwk, C[2] = e->hit.shield.pos.z * s_dwk;
    // the colour: the record's (shield1 white, shield_alhpa1 0.127 grey) x the team colour; the fill's alpha fitted to the game's frames (Eden p1_shield 420:
    // the scene through the bubble is tinted, not hidden)
    const u8 *d = m->d;
    f32 rc[3];
    for (int c = 0; c < 3; c++) memcpy(&rc[c], d + 0x9A0 + 4 * c, 4);
    const f32 ka = add ? envf("SM_ULTFX_BUBADD", 1.0F) : envf("SM_ULTFX_BUBFILL", 0.35F), kf = add ? 1.0F : envf("SM_ULTFX_BUBFILLC", 2.0F);
    u8 pr[4][4], en[4][4] = { { 0 } };
    for (int q = 0; q < 4; q++) {
        for (int c = 0; c < 3; c++) pr[q][c] = u8c(rc[c] * kf * in->tint[c]);
        pr[q][3] = u8c(ka * in->alpha);
    }
    for (int half = 0; half < 2; half++) {   // (left: u 0 at the rim to 1 at the middle; right: mirrored)
        const f32 x0 = half ? 0.0F : -1.0F, x1 = half ? 1.0F : 0.0F, u0 = half ? 1.0F : 0.0F, u1 = half ? 0.0F : 1.0F;
        const f32 sx[4] = { x0, x1, x1, x0 }, sy[4] = { 1, 1, -1, -1 }, su[4] = { u0, u1, u1, u0 };
        f32 P[4][3], UV[4][2];
        for (int q = 0; q < 4; q++) {
            for (int c = 0; c < 3; c++) P[q][c] = C[c] + R[c] * sx[q] * r + U[c] * sy[q] * r;
            UV[q][0] = su[q], UV[q][1] = sy[q] > 0 ? 0.0F : 1.0F;
        }
        uv_quadk(dl, &st, NULL, P, UV, pr, en);
    }
    return true;
}

static bool draw_shield_damage(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], const UltEffEmitter *m, const VfxView *view, VfxDrawList *dl)
{
    if (in->art || in->amb || SM_ENV_ONCE("SM_ULTFX_NOSHD")) return false;
    const char *hn = p->eff->h[in->handle].name;
    if (strncmp(hn, "SYS_SHIELD_DAMAGE", 17)) return false;
    if (!strcmp(m->name, "ringflare1") || !strncmp(m->name, "ring1", 5)) return true;   // (a boxed ring strip in the generic path; the ring is baked into the disc)
    if (strcmp(hn, "SYS_SHIELD_DAMAGE") || strcmp(m->name, "noise1") || !s_dw || in->ent < 0 || in->ent >= s_dw->nentities) return true;
    const Entity *e = &s_dw->entities[in->ent];
    const f32 r = e->hit.shield.radius * s_dwk;
    if (!(r > 0.0F)) return true;
    const f32 a = (f32)in->age;
    if (a > 8.0F) return true;
    s32 t0 = ult_eff_emitter_tex(p->eff, m, 0);
    VfxState st = vfx_state_default();
    st.blend = VFX_BLEND_ALPHA;
    st.flags = 0;
    st.tex = shield_disc_tex(u, p, t0);
    if (!st.tex) return true;
    const f32 R[3] = { view->inv_view[0][0], view->inv_view[1][0], view->inv_view[2][0] };
    const f32 U[3] = { view->inv_view[0][1], view->inv_view[1][1], view->inv_view[2][1] };
    const f32 C[3] = { e->hit.shield.pos.x * s_dwk, e->hit.shield.pos.y * s_dwk, e->hit.shield.pos.z * s_dwk };
    const f32 sx[4] = { -1, 1, 1, -1 }, sy[4] = { 1, 1, -1, -1 };
    f32 P[4][3], UV[4][2];
    u8 pr[4][4], en[4][4] = { { 0 } };
    const f32 al = a < 6.0F ? 1.0F : 1.0F - (a - 6.0F) / 3.0F;
    for (int q = 0; q < 4; q++) {
        for (int c = 0; c < 3; c++) P[q][c] = C[c] + R[c] * sx[q] * r + U[c] * sy[q] * r;
        UV[q][0] = sx[q] > 0 ? 1.0F : 0.0F, UV[q][1] = sy[q] > 0 ? 0.0F : 1.0F;
        pr[q][0] = pr[q][1] = pr[q][2] = 255, pr[q][3] = u8c(al);
    }
    uv_quadk(dl, &st, NULL, P, UV, pr, en);
    (void)pos;
    return true;
}

static bool draw_reflector_fx(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], const UltEffEmitter *m, const VfxView *view, VfxDrawList *dl)
{
    if (in->art || in->amb || SM_ENV_ONCE("SM_ULTFX_NOREFLFX")) return false;
    const char *hn = p->eff->h[in->handle].name;
    // PB-U-PTCL2: Fox's own sets (FOX_REF_FLASH / _START / _LOOP) are the record's now: the game draws their hexagon models (ref3 alpha, ref3_add and ref1_1
    // additive, ref1_2 subtractive, ref_flare1; 14 x 16 units, pulsing by the record's size wave: claims ult.vfx.scale-wave, ult.vfx.blend-kinds) and the
    // evaluator does the same. SM_ULTFX_REFHEX=1: the hand-made hexagons as before. SYS_REFLECTION keeps its own below.
    static int refhex = -1;
    if (refhex < 0) refhex = SM_ENV_ONCE("SM_ULTFX_REFHEX") != NULL;
    if (refhex && !strcmp(hn, "FOX_REF_START") && !strcmp(m->name, "ref1_2_sub")) return true;   // (a gradient rectangle: the game has none)
    const bool flash = refhex && ((!strcmp(hn, "FOX_REF_FLASH") && !strcmp(m->name, "Flash")) || (!strcmp(hn, "FOX_REF_START") && !strcmp(m->name, "ref1_1"))), loop = refhex && !strcmp(hn, "FOX_REF_LOOP") && !strcmp(m->name, "ref1_1");
    const bool hexr = !strcmp(hn, "SYS_REFLECTION") && !strncmp(m->name, "hex", 3);
    if (!flash && !loop && !hexr) return false;
    const f32 a = (f32)in->age, k = in->scale / u->unit;
    const f32 R[3] = { view->inv_view[0][0], view->inv_view[1][0], view->inv_view[2][0] };
    const f32 U[3] = { view->inv_view[0][1], view->inv_view[1][1], view->inv_view[2][1] };
    static const f32 blue[3] = { 0.2F, 0.5F, 1.0F }, bright[3] = { 0.45F, 0.75F, 1.0F }, pale[3] = { 0.55F, 0.7F, 1.0F }, white[3] = { 1, 1, 1 };
    const f32 r0 = envf("SM_ULTFX_HXR", 9.5F) * k;
    if (flash) {
        if (a <= 6.0F) hex_draw(dl, pos, R, U, r0 * (0.9F + 0.04F * a), 0.5F * k, blue, 1.0F - a / 7.0F, bright, 1.0F - a / 7.0F);
        return true;
    }
    if (loop) {
        hex_draw(dl, pos, R, U, r0, 0.4F * k, blue, 0.35F, bright, 0.9F);
        return true;
    }
    if (a > 10.0F || strstr(m->name, "hex2")) return true;   // (hex2_* repeat hex1_*)
    const bool rim = strstr(m->name, "_f") != NULL;
    const f32 al = 1.0F - a / 11.0F, r = r0 * (0.75F + 0.04F * a);
    if (rim) hex_draw(dl, pos, R, U, r, 0.7F * k, pale, 0.0F, white, al);
    else hex_draw(dl, pos, R, U, r, 0.0F, pale, 0.5F * al, white, 0.0F);
    return true;
}

// claim ult.eff.shock-fan-large: 0 for a jab-sized hit (request size <= 0.8), 1 for a large one (>= 1.1): the large hit's fan is brighter, 1.3 x as big and drawn from its first frame
static f32 fan_big(const UvInst *in, const UltVfx *u)
{
    const f32 z = (in->scale / u->unit - 0.8F) / 0.3F;
    return z <= 0.0F ? 0.0F : z >= 1.0F ? 1.0F : z;
}

#include "ult_vfx_ko_streaks.inc"
#include "ult_vfx_ko_star.inc"
#include "ult_vfx_blastko.inc"   // (ULT-BLASTKO: the KO's screen lines and camera shake)
#include "ult_vfx_mcam.inc"      // (PT1230b: the fighters' motion cameras)

#include "ult_vfx_blaster.inc"

// PB-U-FIREBREATH (claim ult.vfx.breath-scale): the breaths' effects follow the weapon's top joint, and the weapon's model is scaled 0.2 growing with its status frame
// (the lua's MOVE update; the sim's fit ult_breath_hit_scale, the size its hit loop also takes), so the flame leaves the mouth thin and widens as it travels: the
// game's Flamethrower is a cone about a third of Charizard's height, Bowser's breath small puffs at the mouth growing to large ones. At a constant 1 the flame was a
// blob taller than Charizard from the mouth on. The particles take the weapon's scale of the frame drawn. Capped at the rhombus's 1.4 (Bowser's fit is uncapped past
// its ninth frame, unmeasured). SM_ULTFX_NOBREATHSCALE=1: 1, as before.
f32 ult_breath_hit_scale(const Entity *e);   // (ult_article_breath.inc)
static f32 art_model_scale(const UvInst *in)
{
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_ULTFX_NOBREATHSCALE") != NULL;
    if (off || !in->art || !in->follow || !s_dw || in->ent < 0 || in->ent >= s_dw->nentities) return 1.0F;
    const Entity *e = &s_dw->entities[in->ent];
    if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE) return 1.0F;
    if (e->art.kind != ULT_WK_KOOPA_BREATH && e->art.kind != ULT_WK_KOOPAG_BREATH && e->art.kind != ULT_WK_PLIZARDON_BREATH) return 1.0F;
    const f32 sc = ult_breath_hit_scale(e);
    return sc < 0.2F ? 0.2F : sc > 1.4F ? 1.4F : sc;
}
// R5-U-LOOKS2 (claim ult.rockman.chargeshot-look): the Charge Shot's ball (ROCKMAN_CHARGESHOT_BULLET, its size x the shot's scale at the request) grows from the
// shot's scale 1 to its own over its first four frames: the game's ball is a faint speck at the request (sp_rockman_fsmash_full 442), about 0.7 of its size at
// 444 and whole at 446, where ours stood whole from 442 (bright area 63 k pixels against the game's 15 k at 442, 118 k / 61 k at 444). Fitted on these frames:
// the status sets the scale once (rockman_chargeshot REGULAR init), so the growth is the effect's or the motion's, not read. SM_ULTFX_NOCSHOTGROW=1: whole at once.
static f32 art_grow_scale(const UvInst *in)
{
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_ULTFX_NOCSHOTGROW") != NULL;
    if (off || !in->art || !in->follow || !s_dw || in->ent < 0 || in->ent >= s_dw->nentities) return 1.0F;
    const Entity *e = &s_dw->entities[in->ent];
    // R7-U-MIIARTS2 (claim ult.mii.weapon-fx): the Charge Blast's ball, MIIGUNNER_CSHOT_BULLET (kept while it flies), is set each frame to param_gunnercharge min_scale ..
    // max_scale (0.3 .. 1) by FLOAT_CHARGE (miigunner_gunnercharge's per-frame effect update, lua2cpp_miigunner +0x3eca0: EFFECT_SET_SCALE on EFH_BULLET and
    // EFH_BULLET_FOLLOW); the flying shot's _SUB_B takes it at its request (kWeapons go_lerp_min)
    if (e->kind == SM_KIND_ARTICLE && e->game == SM_GAME_ULTIMATE && e->art.kind == ULT_WK_MIIGUNNER_GUNNERCHARGE) {
        static u32 ball;
        if (!ball) ball = (u32)ult_hash40("miigunner_cshot_bullet");
        if (in->key != ball) return 1.0F;   // (_SUB_B: sized at its request)
        const f32 l = ult_cart(e)->lerp < 0.0F ? 0.0F : ult_cart(e)->lerp > 1.0F ? 1.0F : ult_cart(e)->lerp;
        return 0.3F + 0.7F * l;
    }
    // R10-U-CHARS (claim ult.samus.cshot-ball-scale): Samus's and Dark Samus's charge ball (SAMUS_CSHOT_BULLET, kept while it flies) is sized by the charge ratio t,
    // param_cshot min_scale + (max_scale - min_scale) t (0.3 .. 1): t is the hold's WORK_INT_COUNT / param_special_n cshot_charge_frame (112) while it is held, the
    // ratio the shot left with (the article's lerp) once it flies. At a constant 1 the ball of a short charge stood 1.7 times the game's (sidebyside sp_samus_cshot
    // 340 .. 398, t 0.05 .. 0.42). The flying shot's _SUB / _SUB_A take t at their request (kWeapons go_lerp). SM_ULTFX_NOCSHOTSCALE=1: whole at once.
    if (e->kind == SM_KIND_ARTICLE && e->game == SM_GAME_ULTIMATE && (e->art.kind == ULT_WK_SAMUS_CSHOT || e->art.kind == ULT_WK_SAMUSD_CSHOT) && !SM_ENV_ONCE("SM_ULTFX_NOCSHOTSCALE")) {
        static u32 ball, balld;
        if (!ball) ball = (u32)ult_hash40("samus_cshot_bullet"), balld = (u32)ult_hash40("samusd_cshot_bullet");
        if (in->key != ball && in->key != balld) return 1.0F;
        const Entity *owner = world_entity((World *)s_dw, e->art.spawner);
        if (!owner || owner->kind != SM_KIND_FIGHTER) return 1.0F;
        f32 t = ult_cart(e)->lerp;
        if (ult_cart(e)->status == 0) {   // (held: the hold's count so far)
            s32 cnt = 0;
            const f32 cf = ult_vl(s_dw, owner, "param_special_n", "cshot_charge_frame");
            // (PT1230b: the hold counts in the instance int 0x100000BE, the fighter's SPECIAL_N_COUNT, which the stored charge keeps; the status int COUNT the
            //  shot reads is 0 through the hold, and the ball stood at min_scale for the whole charge: pt_samus_cshot_full 360 .. 440, the playtest's "doesn't grow")
            t = (ult_wk_get_int(ult_cext(owner), 0x100000BEu, &cnt) && cnt > 0) || ult_wk_get_int(ult_cext(owner), 0x11000005u, &cnt) ? (cf > 0.0F ? (f32)cnt / cf : 1.0F) : 1.0F;
        }
        t = t < 0.0F ? 0.0F : t > 1.0F ? 1.0F : t;
        const f32 mn = ult_vl(s_dw, owner, "param_cshot", "min_scale"), mx = ult_vl(s_dw, owner, "param_cshot", "max_scale");
        return mx > 0.0F ? mn + (mx - mn) * t : 1.0F;
    }
    if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || e->art.kind != ULT_WK_ROCKMAN_CHARGESHOT || !(e->posture.scale > 1.0F)) return 1.0F;
    const f32 g = in->age >= 4 ? 1.0F : (f32)in->age / 4.0F, S = e->posture.scale;
    return (1.0F + (S - 1.0F) * g) / S;
}

static void draw_emitter(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], u32 ei, const UltEffEmitter *m, const VfxView *view, VfxDrawList *dl);
#include "ult_vfx_ptcl.inc"
// PB-W-UFX-SOFT2 (claim ult.vfx.stage-box-fade): the stage's effect box (render/render_param.prc effect_plane_param, world units; set by ult_vfx_create,
// on = its flag_), which the box-fade emitters (ult_vfx_rec_box_fade) are hidden in. $SM_ULTFX_NOBOX=1: off, as before.
static struct { bool on; f32 c[3], h[3]; } s_up_box;
static void up_box(VfxState *st, const UltEffEmitter *m)
{
    const f32 w = s_up_box.on ? ult_vfx_rec_box_fade(m->d, m->csdp) : 0.0F;
    if (w <= 0.0F) return;
    st->box_w = w;
    for (int i = 0; i < 3; i++) st->box_c[i] = s_up_box.c[i], st->box_h[i] = s_up_box.h[i];
}
#include "ult_vfx_pbnd.inc"

// A stage's mesh emitter is a particle emitter whose particle is a model (PB-U-FD8, claim ult.vfx.stage-mesh-particles): the game draws one instance
// per live particle (its instance attributes: place and life, birth frame, size, four random numbers). Final Destination's swirl ring, the tori
// and particleUV2 hold one particle that lives for ever (life 2^28, born at 0: record 0x8A8); particleUV1 makes one every 50 frames that lives
// 100 (two overlap, each fading in and out by its alpha keys); ELEC's rings are three particles each at random places of the emitter's volume.
// Those with a finite life take the record's evaluator (up_eval), one mesh per particle. $SM_ULTFX_EFTNOPTCL: one mesh at the emitter, as before.
static bool draw_mesh_eft(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], const UltEffEmitter *m, u32 start, u32 life, const VfxView *view,
                          VfxDrawList *dl)
{
    const u8 *d = m->d;
    if (d[0x8A8] || !in->amb || in->amb_k <= 0.0F || !up_want(p, in, m) || SM_ENV_ONCE("SM_ULTFX_EFTNOPTCL")) return draw_mesh_eft_one(u, p, in, pos, m, start, life, view, dl, NULL);
    static UpP pt[UP_MAX];
    const u32 ei = (u32)(m - p->eff->em);
    const u32 n = up_eval(d, m->ea, in->seed ^ (ei * 0x9E3779B1u), (f32)in->age, in->stopa ? (f32)(in->stopa - 1) : -1.0F, pt, UP_MAX);
    UpEm em;
    up_emitter(m, (f32)in->age, &em);
    bool ok = true;
    for (u32 i = 0; i < n && ok; i++) {
        const f32 pl[3] = { pt[i].pos[0] * em.s[0], pt[i].pos[1] * em.s[1], pt[i].pos[2] * em.s[2] };
        f32 pw[3], at[3];
        pbnd_rot(em.r, pl, pw);
        for (int a = 0; a < 3; a++) at[a] = pos[a] + (in->amb_ax[0][a] * pw[0] + in->amb_ax[1][a] * pw[1] + in->amb_ax[2][a] * pw[2]) * in->amb_k;
        EftPart q;
        for (int a = 0; a < 3; a++) q.sc[a] = pt[i].sc[a], q.rot[a] = pt[i].rot[a], q.c0[a] = pt[i].c0[a] * em.c0[a], q.c1[a] = pt[i].c1[a] * em.c1[a];
        q.a0 = pt[i].a0 * em.c0[3], q.seed = pt[i].seed;
        for (u32 sk = 0; sk < 3; sk++) q.cell[sk] = up_cell(d, sk, &pt[i]);
        ok = draw_mesh_eft_one(u, p, in, at, m, start, life, view, dl, &q);
    }
    return ok;
}

#include "ult_vfx_ptcl_draw.inc"
#include "ult_vfx_ptcl_stripe.inc"

// PB-U-PRESENT (claim ult.link.boomerang-rings): the boomerang's sets as meshes. Their rings (ring1_back / _front, LINK_BOOMERANG_T's ring1) do not take
// the model's spin: their record turns them by its own angles (y -50 degrees, a slow turn about their own normal), and with the spin added they precessed
// as ellipses whose long axis went round with the model, where the game's frames (sp_link_boomerang 349 .. 359) show near circles that stay upright. The
// trace set's emitters (record flag 0x10000 at 0x7F0, an emission every 0x808 = 4 frames) leave their ring and afterimage where they were made, the
// afterimage turned as the boomerang was then; the main set's follow the boomerang.
static bool boom_mesh(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], const UltEffEmitter *m, u32 start, u32 life, const VfxView *view, VfxDrawList *dl, bool bb)
{
    if (!s_dw || in->ent < 0 || in->ent >= s_dw->nentities || SM_ENV_ONCE("SM_ULTFX_OLDBOOM")) return false;
    const Entity *ae = &s_dw->entities[in->ent];
    if (ae->kind != SM_KIND_ARTICLE || ae->game != SM_GAME_ULTIMATE) return false;
    const u8 *d = m->d;
    const f32 fx = in->fx < 0 ? -1.0F : 1.0F;
    const bool ring = !strncmp(m->name, "ring", 4);
    const bool left = (rd32(d + 0x7F0) & 0x10000u) && in->trn;
    const u32 iv = rd32(d + 0x808) >= 1U && rd32(d + 0x808) <= 24U ? rd32(d + 0x808) : 1U;
    f32 keep[3][3];
    memcpy(keep, s_ax, sizeof keep);
    const u32 nj = left ? (life < 24 ? life : 24) : 1;
    for (u32 j = 0; j < nj; j++) {
        if (left && ((in->age - j) % iv) != 0) continue;
        if (in->age < start + j) break;
        boom_axes(fx, ring ? 0.0F : ult_wmodel_spin(s_dw, ae, (f32)s_dw->tick - (f32)j), s_ax);
        ult_vfx_axes_turn(in->rot, s_ax);
        UvInst lp = *in;
        if (left) lp.age = start + j;
        draw_mesh(u, p, &lp, left ? in->trail[j] : pos, m, start, life, view, dl, true, bb);
    }
    memcpy(s_ax, keep, sizeof keep);
    return true;
}

static void up_children(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], u32 ei, const UltEffEmitter *m, const VfxView *view, VfxDrawList *dl);
static void draw_emitter(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], u32 ei, const UltEffEmitter *m, const VfxView *view, VfxDrawList *dl)
{
    if (m->parent >= 0 && !s_up_kid) {   // (a child emitter: drawn once for each of its parent's particles. SM_ULTFX_NOKIDS=1: not drawn, as before PB-U-PTCL3)
        if (up_want(p, in, m) && !SM_ENV_ONCE("SM_ULTFX_NOKIDS")) up_children(u, p, in, pos, ei, m, view, dl);
        return;
    }
    if (blaster_muzzle(u, p, in, pos, ei, view, dl) || blaster_hadoken_ball(u, p, in, pos, m, view, dl)) return;   // (round 33a)
    const u8 *d = m->d;
    if (vcommon_draw_crown(u, p, in, pos, m, view, dl)) return;   // (round 31c: the knockdown's crown and ring)
    if (!s_fan2 && in->hasq && !strcmp(m->name, "impact1") && !strncmp(p->eff->h[in->handle].name, "SYS_HIT_NORMAL_SHOCK", 20)) {
        s_fan2 = 1;
        draw_emitter(u, p, in, pos, ei, m, view, dl);
        s_fan2 = 0;
    }
    const bool fan2 = s_fan2 == 1;
    u32 start = rd32(d + 0x808), life = rd32(d + 0x8B8), count = rd32(d + 0x7FC);
    // A stage's one-shot set (Final Destination's ELEC; claim ult.vfx.stage-oneshot-start): every emitter draws from the tick of the request, its
    // clock at 0 (the game's draws, every tick: flare1, lightning1 and the three rings first appear on one frame; 0x808 is 7 / 4 / 8 / 8 / 8)
    if (in->amb && !(p->eff->h[in->handle].flags & 0x100) && life > 0 && life <= 600 && !SM_ENV_ONCE("SM_ULTFX_AMBSTART")) start = 0;
    if (!in->art && !in->amb && !strcmp(p->eff->h[in->handle].name, "SYS_JUMP_AERIAL")) start = 0;   // (claim ult.vfx.jump-aerial: all three emitters show from the first frame)
    if (!in->art && !in->amb && !strcmp(p->eff->h[in->handle].name, "SYS_SMASH_FLASH")) start = 0;
    if (!in->art && !in->amb && wdir_muzzle(p->eff->h[in->handle].name)) start = 0;   // (round 31d: a muzzle's emitters (0x808 = 9 / 10 / 1) all show from the first frame: the game's burst is there at 1-3 ticks)
    if (!in->art && !in->amb && !strcmp(p->eff->h[in->handle].name, "SYS_ATK_SMOKE") && !SM_ENV_ONCE("SM_ULTFX_NOATKS")) start = 0;   // (claim ult.vfx.attack-smoke-streak: the smash's streak shows from the first frames, the game 316-318 against the request at 315)   // (claim ult.vfx.smash-flash: the parts are timed by draw_smash_flash)
    if (!in->art && !in->amb) vcommon_start(p->eff->h[in->handle].name, m->name, &start);   // (round 31c)
    static int ex_start0 = -1, ex_base = -1, ex_dbg = -1;   // experiments (hypotheses not frame-verified for every emitter, off by default; research/ultimate/graphics.md round 4)
    if (ex_start0 < 0) ex_start0 = SM_ENV_ONCE("SM_ULTFX_START0") != NULL, ex_base = SM_ENV_ONCE("SM_ULTFX_BASE") ? atoi(SM_ENV_ONCE("SM_ULTFX_BASE")) : 0, ex_dbg = SM_ENV_ONCE("SM_ULTFX_DBG") != NULL;
    if (SM_ENV_ONCE("SM_ULTFX_START")) {   // calibration: SM_ULTFX_START=name:frame,... overrides one emitter's start frame
        for (const char *q = SM_ENV_ONCE("SM_ULTFX_START"); q && *q;) {
            size_t n = strcspn(q, ":");
            if (strlen(m->name) == n && !strncmp(q, m->name, n)) start = (u32)atoi(q + n + 1);
            q = strchr(q, ',');
            if (q) q++;
        }
    }
    if (in->age == 0 && SM_ENV_ONCE("SM_ULTFX_DUMP") && env_has(SM_ENV_ONCE("SM_ULTFX_DUMP"), m->name)) {   // calibration: the record's words 0x700..0xA00 (float / hex), for the emission fields
        fprintf(stderr, "uvdump %s/%s", p->eff->h[in->handle].name, m->name);
        for (u32 o = 0x700; o < 0xA00; o += 4) {
            u32 w = rd32(d + o);
            if (w) fprintf(stderr, " %x:%g/%x", o, (double)fbits(w), w);
        }
        fprintf(stderr, "\n");
    }
    if (in->age == 0 && SM_ENV_ONCE("SM_ULTFX_LIST")) {
        s32 lt = ult_eff_emitter_tex(p->eff, m, 0);
        fprintf(stderr, "uvlist %s/%s start %u life %u count %u blend %u tex %s cells %ux%u off %.2f %.2f %.2f 7F0 %u %u %u\n", p->eff->h[in->handle].name, m->name, start, life, count, d[0x89E], lt >= 0 ? p->eff->tex[lt].name : "-",
                rd32(d + 0x308), rd32(d + 0x30C), (double)rdf(d + 0xD0), (double)rdf(d + 0xD4), (double)rdf(d + 0xD8), rd32(d + 0x7F0), rd32(d + 0x7F4), rd32(d + 0x7F8));
    }
    // The hit sets' flash lines (the spiky star / wedge): frame-fitted against the game's five jab hits (claim ult.vfx.flashline, effects-lessons round 5)
    const bool hitfl = !strncmp(m->name, "flashline", 9) && !strncmp(p->eff->h[in->handle].name, "SYS_HIT_", 8) && !SM_ENV_ONCE("SM_ULTFX_NOFL");
    const bool fl0 = !strcmp(m->name, "flashline0");
    // The normal hit sets (SYS_HIT_NORMAL_S / _SHOCK ...) against the game's frames, set by set with the other set suppressed (claims ult.vfx.hit-glow,
    // ult.vfx.hit-crown, ult.vfx.shock-offset, ult.eff.sprite-sheet): SM_ULTFX_OLD=1 draws them as before
    const bool hitn = !strncmp(p->eff->h[in->handle].name, "SYS_HIT_NORMAL", 14) && !SM_ENV_ONCE("SM_ULTFX_OLD");
    const bool shock = hitn && strstr(p->eff->h[in->handle].name, "SHOCK");
    const bool crownm0 = hitn && !shock && !strcmp(m->name, "impact4") && strcmp(p->eff->h[in->handle].name, "SYS_HIT_NORMAL_S");
    const bool crownl = crownm0 && !strcmp(p->eff->h[in->handle].name, "SYS_HIT_NORMAL_L");   // (claim ult.vfx.crown-l: the large hit's crowns are 1.2 x the medium's and fan over +-100 degrees)
    if (crownm0) {   // (claim ult.vfx.crown-m: the fan is there from the 4th frame of the hit, gone at the 8th)
        start = (u32)envf("SM_ULTFX_CMS", 3.0F);
        if (in->age >= (u32)envf("SM_ULTFX_CME", 7.0F) + (crownl ? in->lag : 0)) return;
    }
    if (hitn && strlen(m->name) > 3 && !strcmp(m->name + strlen(m->name) - 3, "_bk")) return;   // (flare1_bk: black then yellow behind everything; the game shows neither)
    if (hitn && (!strncmp(m->name, "flare1", 6) || !strcmp(m->name, "impact1"))) start = 0;   // (impact1: the S set's yellow flash and the shock's white burst are both there from age 0)   // (the glow is at full strength at age 2: 0x808 = 3 is not a delay)
    // round 30b (sp_popo_ice_hit 361, SM_ULTFX_EMIT per emitter): in the ice hit sets fragment1 (a blue box: its two-texture sheet is not read) and impactflash1_S / _L / _Sfront
    // (flashline06's whole sheet as a white triangle) draw boxes the game does not show; skipped until their sheets are decoded (divergence ult.vfx.partial)
    if (!strncmp(p->eff->h[in->handle].name, "SYS_HIT_ICE", 11) && (!strncmp(m->name, "fragment", 8) || !strncmp(m->name, "impactflash1_", 13))) return;
    if (hitfl && start == 10) start = fl0 ? 0 : 1;
    if (!hitn && !in->art && !strncmp(p->eff->h[in->handle].name, "SYS_HIT_ELEC", 12) && ((!strncmp(m->name, "impactflash", 11) && strcmp(m->name, "impactflash2")) || !strncmp(m->name, "flare1", 6))) start = 0;   // claim ult.vfx.elec-hit-start: the game's first frame of an electric hit (tick 381 of sp_pikachu_jolt) already has the star and its glow
    if (in->art && !SM_ENV_ONCE("SM_ULTFX_ARTSTART")) start = 0;   // (a weapon's followers show from their first frame: the blaster's bolt, 0x808 = 9 in all four emitters, is there at the 4th: claim ult.vfx.weapon-glow)
    const bool fl12 = hitn && !shock && (!strcmp(m->name, "flashline1") || !strcmp(m->name, "flashline2") || !strcmp(m->name, "flashline2_add"));
    if (start == 10 && !fl12 && !SM_ENV_ONCE("SM_ULTFX_START10")) start = 0;   // (claim ult.vfx.ring-wedge: flashline1 / 2 keep their 10: the game draws no spike beside the ring wedge at ticks 384-385)
    // PB-U-ARTDRAW (claim ult.vfx.start9): 9 is no delay either. Pyra's EFLAME_SWORD_OPEN (requested at 407 of sp_eflame_moves_fx) shows its cross
    // (ef_item_flash04, 0x808 = 9, life 5) at 408 .. 411 and not at 412, and its beam glow with it: as a delay none of its eleven start-9 emitters
    // (beam, flare, fire lines, cross) showed before the blade had shut. The muzzles' 9 and the blaster bolt's 9 were found the same (rounds 31d, 30a).
    if (start == 9 && !in->amb && !SM_ENV_ONCE("SM_ULTFX_START9")) start = 0;
    if (fan2 && !SM_ENV_ONCE("SM_ULTFX_START10")) start = 7;   // claim ult.eff.shock-fan: the shock wave's big translucent burst is there from the 8th frame of the hit (jab: ticks 390-393 of a request at 381, 470-473 of 461)
    if (hitn && shock && (!strcmp(m->name, "particle1") || !strcmp(m->name, "particle2"))) start = 4;   // (the thin streaks leave from the 5th frame: ticks 387-388 of the jab)
    const bool wind = hitn && !shock && !strcmp(m->name, "wind1") && !SM_ENV_ONCE("SM_ULTFX_NOWIND");
    if (wind) start = (u32)envf("SM_ULTFX_WINDSTART", 7.0F);   // claim ult.vfx.hit-wind: the S set's tilted ring of wind streaks shows from the 8th frame (ticks 390-392 of the jab)
    // claim ult.vfx.loop-handle: a handle with the flag 0x100 (SAMUS_CSHOT_BULLET 0x110, the stage's rings) loops: each emitter starts over after its life for as long as the
    // instance stands (the charge ball's emitters live 3-30 ticks and the ball is there for the whole charge)
    // PB-E5-RYU (claim ult.vfx.fxreq-loop): a status-code request of a loop handle loops too while its requester's status stands (the status ends it by handle:
    // Ryu's Tatsumaki wind, RYU_TATSUMAKI_WIND_L flags 0x100, stands round his legs for the whole SPECIAL_S_LOOP, killed at its end, sp_ryu_hit 335 .. 369)
    // claim ult.vfx.emit-duration (PB-E8-FOX): record word 0x7FC is how many frames an emitter keeps emitting (1: once; Fox's Fire Fox charge flames 34 .. 40, the flight's 25 .. 35,
    // the up taunt's 35 .. 40, the blaster spin 23): the cycle starts over after the particle's life until then (the effect's kill still ends it earlier). Fighters' own
    // packages only (ef_common's dust, smoke and hit sets keep their one cycle), not weapons', hit sets or the stage's; the Reflector's hand-drawn hexagons keep theirs.
    const bool upw = up_want(p, in, m);   // PB-U-FXFIX (claim ult.vfx.ptcl): the record's own emission and particle motion
    {
        const u32 edur = rd32(d + 0x7FC);
        if (!upw && ult_vfx_emit_duration(edur, life, in->age, start, in->art, in->amb, hitn, strcmp(p->name, "common") != 0 && strncmp(p->eff->h[in->handle].name, "FOX_REF_", 8) != 0) && !SM_ENV_ONCE("SM_ULTFX_NOEMITDUR")) {
            UvInst lp = *in;
            lp.age = start + (in->age - start) % life;
            draw_emitter(u, p, &lp, pos, ei, m, view, dl);
            // (more copies, a share of the life apart: the emission is continuous, the cycles overlap; with one the particles all start over together and the flame pulses)
            const u32 nc = SM_ENV_ONCE("SM_ULTFX_EMITONE") ? 1u : life >= 8 ? 4u : life >= 2 ? 2u : 1u;
            for (u32 c = 1; c < nc; c++) {
                lp.age = start + (in->age - start + c * life / nc) % life;
                draw_emitter(u, p, &lp, pos, ei ^ (0x40 * c), m, view, dl);
            }
            return;
        }
    }
    const bool fxloop = in->rst >= 0 && in->ent >= 0 && in->ent < s_dw->nentities && ult_cext(&s_dw->entities[in->ent])->status == in->rst && !SM_ENV_ONCE("SM_ULTFX_NOFXLOOP");
    // (PB-U-PTCL2: not a particle that never dies, 0x8A8: the game makes it once and it stands, life 2^28 in its instance record: FOX_REF_LOOP's hexagons)
    if (upw && (p->eff->h[in->handle].flags & 0x100) && d[0x7F0] && !d[0x8A8] && (in->keep || fxloop || in->loopk) && !SM_ENV_ONCE("SM_ULTFX_NOLOOP")) {   // (a looping handle: the one-shot emitters start over)
        const u32 per = rd32(d + 0x7F4) + rd32(d + 0x7FC) + life;
        if (per && in->age >= per) {
            UvInst lp = *in;
            lp.age = in->age % per;
            draw_emitter(u, p, &lp, pos, ei, m, view, dl);
            return;
        }
    }
    if (!upw && !in->amb && life > 0 && life <= 600 && in->age >= start + life && (p->eff->h[in->handle].flags & 0x100) && (in->keep || fxloop || in->loopk || (in->art && (!strncmp(p->eff->h[in->handle].name, "SAMUS_CSHOT", 11) || !strncmp(p->eff->h[in->handle].name, "SAMUSD_CSHOT", 12) || SM_ENV_ONCE("SM_ULTFX_LOOPALL")))) && !SM_ENV_ONCE("SM_ULTFX_NOLOOP")) {
        UvInst lp = *in;
        lp.age = start + (in->age - start) % life;
        draw_emitter(u, p, &lp, pos, ei, m, view, dl);
        return;
    }
    if (draw_ko33(u, p, in, pos, ei, m, start, view, dl)) return;   // claim ult.vfx.ko-star (round 33c)
    if (!upw && (life == 0 || life > 600 || in->age < start)) return;
    if (draw_ko_streaks(u, p, in, pos, ei, m, start, view, dl)) return;   // claim ult.vfx.ko-streaks (round 32c)
    if (SM_ENV_ONCE("SM_ULTFX_SETONLY") && !(strstr(p->eff->h[in->handle].name, SM_ENV_ONCE("SM_ULTFX_SETONLY")) && (!strstr(SM_ENV_ONCE("SM_ULTFX_SETONLY"), "NORMAL_S") || !strcmp(SM_ENV_ONCE("SM_ULTFX_SETONLY"), "NORMAL_SHOCK") || !strstr(p->eff->h[in->handle].name, "SHOCK")))) return;
    {   // calibration: SM_ULTFX_EMIT=name,name draws only emitters of those names; SM_ULTFX_ROT=name:rad,... overrides a record's z angle
        static const char *only = (const char *)1;
        if (only == (const char *)1) only = SM_ENV_ONCE("SM_ULTFX_EMIT");
        if (only && !env_has(only, m->name)) return;
    }
    // (claim ult.vfx.refraction-emitter; $SM_ULTFX_REFRACT=1: drawn as a textured layer as before. PB-W-UFX-RENDER, claim ult.vfx.refraction-draw: the evaluator's
    // sprite, ribbon and model paths draw it as a ripple of the scene (up_refract); the others do not draw it; $SM_ULTFX_NOREFRACT=1: none does, as before)
    const bool refr = ult_vfx_rec_refraction(d) && !SM_ENV_ONCE("SM_ULTFX_REFRACT");
    if (refr && (!upw || up_norefract())) return;
    if (draw_jump_aerial(u, p, in, pos, m, start, life, view, dl)) return;
    if (draw_smash_flash(u, p, in, pos, m, view, dl)) return;
    if (draw_supermant_flash(u, p, in, pos, m, view, dl)) return;
    if (draw_cliff_catch(u, p, in, pos, m, view, dl)) return;
    if (draw_reflector_fx(u, p, in, pos, m, view, dl)) return;
    if (draw_shield_damage(u, p, in, pos, m, view, dl)) return;
    if (draw_shield_bubble(u, p, in, pos, m, view, dl)) return;
    // claim ult.vfx.plane-emitters: a ring / disc / flash model on a buff, status or badge effect (not the hit sets, weapons or the stage) is drawn as a mesh in the effect's frame
    // (kind 6: its x-y plane, kind 4: the ground), or facing the camera (kind 0)
    // PB-U-PTCL3 (claim ult.vfx.stripe-kinds): a ribbon emitter, with a model in its record or not. SM_ULTFX_STRIPEQUAD=1: as before (no ribbon; quads without a model).
    if (upw && m->stripe && !SM_ENV_ONCE("SM_ULTFX_STRIPEQUAD") && up_stripe(u, p, in, pos, ei, m, view, dl)) return;
    s_up_ei = ei;
    if (pbnd_mesh_want(u, p, in, m) && pbnd_mesh(u, p, in, pos, m, start, life, view, dl)) return;   // (PB-NOTES-D: a script effect's model, oriented in its frame)
    if (refr && rd32(d + 0x8C8) != 0xFFFFFFFFu) return;   // (a refraction model no evaluator path took)
    const char *hn = p->eff->h[in->handle].name;
    const bool bufffx = !strncmp(hn, "BRAVE_", 6) || !strncmp(hn, "SYS_SPECIAL_", 12) || !strncmp(hn, "SYS_STATUS_", 11) || (!strncmp(hn, "MARIO_SUPERMANT_WIND", 20) && !SM_ENV_ONCE("SM_ULTFX_OLDCAPE"));   // (PB-MARIO-B: the cape's wind is a mesh swirl, claim ult.vfx.cape-flash)
    const u8 ptk = d[0x8AA];
    // PB-NOTES-E (claim ult.link.bomb-boomerang-fx): the boomerang's sets on their weapon: their rings and afterimage are meshes too
    const bool linkart = in->art && !strncmp(hn, "LINK_BOOMERANG", 14);   // (the bomb's summon ring drew as filled blue discs this way: left out)
    const bool meshplane = !in->amb && s_ax_ok && (!in->art || linkart) && strncmp(hn, "SYS_HIT_", 8) != 0 && (ptk == 4 || ptk == 6 || ((ptk == 0 || ptk == 3 || ptk == 7) && (bufffx || linkart))) && !SM_ENV_ONCE("SM_ULTFX_NOPLANE");
    if (linkart && meshplane && boom_mesh(u, p, in, pos, m, start, life, view, dl, ptk == 0)) return;
    // PB-E2-LU (claim ult.vfx.weapon-birth-fx): a weapon's kept body effect draws its mesh emitters as meshes (Lucario's Aura Sphere: sphere1 / sphere1_add on the model
    // p_lucariohadoudan_sphere1, ring1 on cmn_ring1; as sprites the grade glow filled the screen and the ring was a white box)
    const bool artbody = in->art && in->keep && !SM_ENV_ONCE("SM_ULTFX_NOARTMESH");
    if ((in->amb || meshplane || artbody || SM_ENV_ONCE("SM_ULTFX_MESH")) && draw_mesh(u, p, in, pos, m, start, life, view, dl, meshplane, meshplane && ptk == 0)) return;
    if (artbody && ult_eff_mesh(p->eff, rd32(m->d + 0x8C8))) return;   // (a mesh emitter it could not draw: not as a sprite either)
    if (upw) {   // (a model emitter no mesh path took is not drawn as a sprite of its texture)
        if (rd32(d + 0x8C8) == 0xFFFFFFFFu) up_draw(u, p, in, pos, ei, m, view, dl);
        return;
    }
    if (count < 1) count = 1;
    if (count > UV_MAXP) count = UV_MAXP;
    f32 lrand = (f32)rd32(d + 0x8BC);
    lrand = lrand > 100.0F ? 0.0F : lrand / 100.0F;
    u32 n0 = rd32(d + 0x60), n1 = rd32(d + 0x64), n2 = rd32(d + 0x68), n4 = rd32(d + 0x70);
    bool add = d[0x89E] == 1;
    bool sheet_s1 = false;   // the sprite sheet is sampler 1's: its division is the record's second sampler block (0x358 / 0x35C)
    s32 t0 = ult_eff_emitter_tex(p->eff, m, 0);
    if (t0 < 0) t0 = ult_eff_emitter_tex(p->eff, m, 1);   // (an emitter whose first sampler is empty)
    if (t0 < 0) t0 = ult_eff_emitter_tex(p->eff, m, 2);
    if (t0 >= 0 && strstr(p->eff->tex[t0].name, "indirect")) {   // an indirect (refraction) map in the first sampler: the sprite is the second (SYS_DAMAGE_FIRE's fire1 / fire2; claim ult.vfx.indirect-sprite)
        s32 t1 = ult_eff_emitter_tex(p->eff, m, 1);
        if (t1 >= 0 && !SM_ENV_ONCE("SM_ULTFX_NOINDIRECT")) t0 = t1, sheet_s1 = true;
    }
    if (t0 < 0 && !SM_ENV_ONCE("SM_ULTFX_NOTEX")) return;   // (no texture of its own: a primitive or a mesh, not drawn)
    VfxState st = vfx_state_default();
    st.tex = tex_of(u, p, t0);
    if (t0 >= 0) (void)tex_of(u, p, t0);   // (decoded now: grad[] is set by the first decode)
    if (t0 >= 0 && !st.tex && u->gpu.tex_create) return;   // (a texture format that does not decode, ef_cmn_parts01: drawn it is a black box)
    const u32 ptype = d[0x8AA];   // (the particle's facing kind, claim ult.vfx.plane-emitters)
    // PB-X-DRAW (claim ult.vfx.flat-flare): a gradient sprite laid flat and not additive is drawn (a decal: Greninja's shadow), the camera-facing glows are not;
    // with no axes of its own (a request placed in the world) it lies in the world's frame. SM_ULTFX_NOFLATFLARE=1: skipped as before.
    const bool flatflare = t0 >= 0 && p->grad[t0] && !hitn && !in->art && !in->amb && ult_vfx_flat_flare(d) && !SM_ENV_ONCE("SM_ULTFX_NOFLATFLARE");
    if (flatflare && !s_ax_ok) {
        static const f32 kWorldAx[3][3] = { { 1.0F, 0.0F, 0.0F }, { 0.0F, 1.0F, 0.0F }, { 0.0F, 0.0F, 1.0F } };
        memcpy(s_ax, kWorldAx, sizeof s_ax), s_ax_ok = true;   // (s_ax / s_ax_ok are per instance: draw_frame sets them again for the next one)
    }
    const bool planar = (ptype == 4 || ptype == 6) && s_ax_ok && !hitn && !in->art && !in->amb && !SM_ENV_ONCE("SM_ULTFX_NOPLANE");
    const bool glowall = t0 >= 0 && p->grad[t0] == 2 && !SM_ENV_ONCE("SM_ULTFX_NOGLOWALL");
    const bool dissolve = t0 >= 0 && !blaster_sphere_is_flare(p->eff->tex[t0].name) && (!strncmp(m->name, "sphere", 6) || !strncmp(m->name, "ciecle", 6)) && !SM_ENV_ONCE("SM_ULTFX_NODISSOLVE");   // claim ult.vfx.noise-dissolve
    if (dissolve) {
        f32 tq = (f32)(in->age - start) / (f32)life;
        u32 kq = (u32)((tq > 1.0F ? 1.0F : tq) * 4.99F);
        st.tex = dis_tex(u, p, t0, 4U - kq);
        if (!st.tex) return;
    }
    const bool quadflare = !hitn && t0 >= 0 && p->grad[t0] && ult_vfx_quad_flare_tex(p->eff->tex[t0].name);   // claim ult.vfx.quadrant-flare-all: every effect's quarter-disc flare is drawn as the four mirrored quarters
    if (t0 >= 0 && p->grad[t0] && !SM_ENV_ONCE("SM_ULTFX_GRAD") && !hitn && !glowall && !dissolve && !flatflare && !quadflare) return;   // (gradient-textured emitters: flare glows; not drawn)
    st.blend = add || (!in->art && in->key == (u32)ult_hash40("sys_damage_elec") && !SM_ENV_ONCE("SM_ULTFX_NOELECADD")) ? VFX_BLEND_ADD : VFX_BLEND_ALPHA;   // (the electric damage effect is all light: its flash is additive, not an opaque pale star)
    st.flags = in->amb ? VFX_ZTEST : 0;
    // the camera's axes
    f32 R[3] = { view->inv_view[0][0], view->inv_view[1][0], view->inv_view[2][0] };
    f32 U[3] = { view->inv_view[0][1], view->inv_view[1][1], view->inv_view[2][1] };
    if (!hitn && t0 >= 0 && in->fx && (!strcmp(m->name, "windzanzo1") || !strcmp(m->name, "wind_rif")) && strstr(p->eff->tex[t0].name, "wind0") && !SM_ENV_ONCE("SM_ULTFX_NOCRESC")) return;   // (the crescent's afterimage and refraction layers: unread, a box when drawn flat)
    // claim ult.vfx.fighter-wind: a fighter's wind emitter outside the hit sets (Cloud's Blade Beam wave: wind1 / windline1 / windflare1 on ef_cloud_wind0n) is a standing crescent,
    // the leading arc of a ring in the camera's plane running along the facing, drawn on the wind texture (the game: a green blade 10 units tall leaving along the ground)
    if (!hitn && t0 >= 0 && in->fx && (!strcmp(m->name, "wind1") || !strcmp(m->name, "windline1") || !strcmp(m->name, "windflare1")) && strstr(p->eff->tex[t0].name, "_wind0") && !SM_ENV_ONCE("SM_ULTFX_NOCRESC")) {
        const f32 t = (f32)(in->age - start) / (f32)life;
        f32 c0[3] = { rdf(d + 0x9A0), rdf(d + 0x9A4), rdf(d + 0x9A8) }, av[3] = { rdf(d + 0x9AC), 0, 0 }, sc[3] = { 1, 1, 1 };
        if (n0) eval_ckeys(d + 0x3C0, n0, t, c0);
        if (n1) eval_ckeys(d + 0x440, n1, t, av);
        if (n4) eval_keys(d + 0x600, n4, t, sc);
        const f32 fw = (f32)in->fx, Rr = envf("SM_ULTFX_CRR", 12.0F) * (sc[0] > 0.2F ? sc[0] : 1.0F), th = Rr * envf("SM_ULTFX_CRT", 0.5F), adv = (f32)(in->age - start) * envf("SM_ULTFX_CRV", 1.2F);
        VfxState sw = vfx_state_default();
        sw.tex = st.tex, sw.blend = VFX_BLEND_ADD, sw.flags = VFX_REPEAT;
        const u32 M = 14;
        for (u32 j = 0; j < M; j++) {
            f32 an[2] = { (-0.2F + 1.5F * (f32)j / (f32)M), (-0.2F + 1.5F * (f32)(j + 1) / (f32)M) };
            f32 P[4][3], UV[4][2];
            u8 pr[4][4], en[4][4];
            for (int q = 0; q < 4; q++) {
                const f32 a = an[(q == 1 || q == 2) ? 1 : 0], r = (q < 2) ? Rr : Rr - th;
                const f32 lx = fw * (r * cosf(a) - Rr * 0.7F + adv), ly = r * sinf(a) * envf("SM_ULTFX_CRH", 1.3F) + 1.0F;
                for (int k2 = 0; k2 < 3; k2++) P[q][k2] = pos[k2] + R[k2] * lx + U[k2] * ly;
                UV[q][0] = (q < 2) ? 0.0F : 1.0F, UV[q][1] = ((q == 1 || q == 2) ? (f32)(j + 1) : (f32)j) / (f32)M;
                const f32 e = (q < 2) ? 0.3F : 1.0F;
                for (int ch = 0; ch < 3; ch++) pr[q][ch] = u8c(c0[ch] * in->tint[ch] * (0.6F + 0.4F * e));
                pr[q][3] = u8c(av[0] * (1.0F - t) * e * envf("SM_ULTFX_CRA", 8.0F)), en[q][0] = en[q][1] = en[q][2] = en[q][3] = 0;
            }
            uv_quadk(dl, &sw, NULL, P, UV, pr, en);
        }
        return;
    }
    // PB-MARIO-B (claim ult.vfx.fludd-water): F.L.U.D.D.'s water. The game's stream is MARIO_PUMP_BULLET's bullert1 / bullert2 on each drop (a refraction strip,
    // ef_mario_indirect01 over ef_mario_water02: unread), seen as one blue band with a white core from the nozzle to the farthest drop (pbmb_fx2 584 .. 610): drawn
    // as a ribbon through the drop's last places (a drop leaves every 5 ticks at 8.6 a tick, so 8 places reach the drop behind it), widest at its tail. The shot's
    // crowns (MARIO_PUMP_SHOOT crown1 / crown2: a mesh crown the quad path draws as a box of the whole texture) are left out. Fitted by eye; divergence ult.vfx.partial.
    if (!strncmp(hn, "MARIO_PUMP_", 11)) {
        if (!strncmp(m->name, "crown", 5) || !strcmp(m->name, "bullert2")) return;
        if (!strcmp(m->name, "bullert1") && in->art && in->trn) {
            const u32 L = (u32)envf("SM_ULTFX_PWL", 8.0F), ns = in->age + 1 < L ? in->age + 1 : L;
            const f32 hw = in->scale * envf("SM_ULTFX_PWW", 0.55F);
            VfxState ws = vfx_state_default();
            ws.blend = VFX_BLEND_ALPHA;
            for (u32 pass = 0; pass < 2; pass++) {   // the blue band, then the white core
                for (u32 j = 0; j + 1 < ns && j + 1 < 24; j++) {
                    const f32 *a = in->trail[j], *b = in->trail[j + 1];
                    const f32 dv[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
                    const f32 sx = dv[0] * R[0] + dv[1] * R[1] + dv[2] * R[2], sy = dv[0] * U[0] + dv[1] * U[1] + dv[2] * U[2], len = sqrtf(sx * sx + sy * sy);
                    if (len < 1e-4F) continue;
                    const f32 px = -sy / len, py = sx / len, f0 = (f32)j / (f32)L, f1 = (f32)(j + 1) / (f32)L;
                    f32 P[4][3], UV[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
                    u8 pr[4][4], en[4][4] = { { 0 } };
                    for (int q = 0; q < 4; q++) {
                        const f32 *c = q < 2 ? a : b, f = q < 2 ? f0 : f1;
                        const f32 side = ((q == 1 || q == 2) ? 1.0F : -1.0F) * hw * (0.6F + 0.8F * f) * (pass ? 0.35F : 1.0F);
                        for (int k2 = 0; k2 < 3; k2++) P[q][k2] = c[k2] + R[k2] * px * side + U[k2] * py * side;
                        pr[q][0] = pass ? 235 : 90, pr[q][1] = pass ? 245 : 170, pr[q][2] = 255;
                        pr[q][3] = u8c((pass ? 0.75F : 0.55F) * (1.0F - 0.5F * f));
                    }
                    uv_quadk(dl, &ws, NULL, P, UV, pr, en);
                }
            }
            return;
        }
    }
    // claim ult.vfx.weapon-strip: a "strip" emitter of a weapon follower (the jolt's lightning1_straip) is a ribbon through the weapon's last places, the bolt texture
    // running along it (the game, Pikachu's jolt ticks 347-355: a jagged arc from the ground to the ball)
    if (in->art && in->trn && !hitn && t0 >= 0 && (strstr(m->name, "straip") || strstr(m->name, "strip")) && !SM_ENV_ONCE("SM_ULTFX_NOSTRIP")) {
        const f32 t = (f32)(in->age - start) / (f32)life;
        f32 c0[3] = { rdf(d + 0x9A0), rdf(d + 0x9A4), rdf(d + 0x9A8) }, av[3] = { rdf(d + 0x9AC), 0, 0 };
        if (n0) eval_ckeys(d + 0x3C0, n0, t, c0);
        if (n1) eval_ckeys(d + 0x440, n1, t, av);
        const f32 hw = in->scale * envf("SM_ULTFX_STW", 0.5F);
        const u32 L = (u32)envf("SM_ULTFX_STL", 14.0F);
        VfxState ss = vfx_state_default();
        ss.tex = st.tex, ss.blend = VFX_BLEND_ADD, ss.flags = VFX_REPEAT;
        const s32 tg = ult_eff_emitter_tex(p->eff, m, 1);   // (the head: a blue-white glow on the strip's radial gradient)
        if (tg >= 0 && !strcmp(m->name, "lightning1_straip1")) {
            VfxState sg = vfx_state_default();
            sg.tex = tex_of(u, p, tg), sg.blend = VFX_BLEND_ADD;
            const f32 a0[3] = { in->trail[0][0], in->trail[0][1], in->trail[0][2] }, gs = in->scale * 1.8F;
            f32 P[4][3], UV[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
            u8 pr[4][4], en[4][4] = { { 0 } };
            static const f32 kx[4] = { -1, 1, 1, -1 }, ky[4] = { 1, 1, -1, -1 };
            for (int q = 0; q < 4; q++) {
                for (int k2 = 0; k2 < 3; k2++) P[q][k2] = a0[k2] + R[k2] * kx[q] * gs + U[k2] * ky[q] * gs;
                pr[q][0] = 120, pr[q][1] = 170, pr[q][2] = 255, pr[q][3] = u8c(av[0] * 0.8F);
            }
            uv_quadk(dl, &sg, NULL, P, UV, pr, en);
        }
        for (u32 pass = 0; pass < 2; pass++) {   // a wide blue halo, then the thin white core
        f32 acc = 0.0F;
        for (u32 j = 0; j + 1 < L && j + 1 < 24; j++) {
            const f32 *a = in->trail[j], *b = in->trail[j + 1];
            f32 dv[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, sx = dv[0] * R[0] + dv[1] * R[1] + dv[2] * R[2], sy = dv[0] * U[0] + dv[1] * U[1] + dv[2] * U[2], len = sqrtf(sx * sx + sy * sy);
            if (len < 1e-4F) continue;
            f32 px = -sy / len, py = sx / len, v0 = acc / envf("SM_ULTFX_STV", 12.0F), v1 = (acc + len) / envf("SM_ULTFX_STV", 12.0F), f0 = 1.0F - (f32)j / (f32)L, f1 = 1.0F - (f32)(j + 1) / (f32)L;
            acc += len;
            f32 P[4][3], UV[4][2] = { { 0, v0 }, { 1, v0 }, { 1, v1 }, { 0, v1 } };
            u8 pr[4][4], en[4][4];
            const f32 pt[4][2] = { { 0, 0 }, { 0, 0 }, { 1, 0 }, { 1, 0 } };
            (void)pt;
            for (int q = 0; q < 4; q++) {
                const f32 *c = q < 2 ? a : b;
                f32 side = ((q == 1 || q == 2) ? hw : -hw) * (pass ? 0.35F : envf("SM_ULTFX_STHALO", 2.2F));
                for (int k2 = 0; k2 < 3; k2++) P[q][k2] = c[k2] + R[k2] * px * side + U[k2] * py * side;
                f32 f = q < 2 ? f0 : f1;
                for (int ch = 0; ch < 3; ch++) pr[q][ch] = pass ? u8c(c0[ch] * in->tint[ch]) : u8c(c0[ch] * in->tint[ch] * (ch == 2 ? 1.0F : ch == 1 ? 0.55F : 0.3F));
                pr[q][3] = u8c(av[0] * f * (pass ? 1.0F : 0.7F)), en[q][0] = en[q][1] = en[q][2] = en[q][3] = 0;
            }
            uv_quadk(dl, &ss, NULL, P, UV, pr, en);
        }
        }
        return;
    }
    // sprite sheet divisions (columns, rows) of sampler 0
    f32 fc = rdf(d + (sheet_s1 ? 0x358 : 0x308)), fr = rdf(d + (sheet_s1 ? 0x35C : 0x30C));   // (floats in the record: impact1 / 4 are 5 x 1, ring02 1 x 3: claim ult.eff.sprite-sheet)
    u32 cols = fc >= 1.0F && fc <= 32.0F && !SM_ENV_ONCE("SM_ULTFX_NOSHEET") ? (u32)(fc + 0.5F) : rd32(d + 0x308), rows = fr >= 1.0F && fr <= 32.0F && !SM_ENV_ONCE("SM_ULTFX_NOSHEET") ? (u32)(fr + 0.5F) : rd32(d + 0x30C);
    if (cols < 1 || cols > 32) cols = 1;
    if (rows < 1 || rows > 32) rows = 1;
    f32 cwid = 0.0F, coff = 0.0F;
    // claim ult.eff.ring02-sheet: ef_cmn_ring02 (512 x 380) is three rows of three cells, each 128 wide from 64 in (a star, a star with tails, a streak), not the record's 1 x 3
    const bool ringstar = hitn && !shock && t0 >= 0 && !strcmp(p->eff->tex[t0].name, "ef_cmn_ring02");
    if (ringstar) cols = 3, rows = 3, cwid = 0.25F, coff = 0.125F;
    // a strip of cells the record has no division for: the whole strip
    s32 cellmode = 0;
    if (hitfl && !fl0 && t0 >= 0 && p->cells[t0] > 1) cols = p->cells[t0], cellmode = SM_ENV_ONCE("SM_ULTFX_CELL1") ? 1 : 0;   // (the strip's cells play over the particle's life: fat spike, split, droplets; held on the first cell the wedge never left)
    u32 npat = cols * rows;
    const bool texline = t0 >= 0 && (!strncmp(p->eff->tex[t0].name, "ef_cmn_line", 11) || !strncmp(p->eff->tex[t0].name, "ef_cmn_spark", 12));
    const bool moving = hitn && (rd32(d + 0x8A8) & 0x40000) && texline && !SM_ENV_ONCE("SM_ULTFX_NOMOVE");   // (the record's bit 0x40000 at 0x8A8: the particles have a velocity)
    f32 age = (f32)(in->age - start);
    // claim ult.eff.hitlag-crawl: the particles of an emitter with the record's flag 0x100 at 0x838 (the S set's crown) age at 1/8 from the frame after they start
    // for as long as the hit's hitlag lasts, at the full rate after it (the game, ticks 389-392 of the jab: the crown's colour moves 0.021 of its life a tick)
    if (fan2 && !SM_ENV_ONCE("SM_ULTFX_START10")) age += 1.0F - fan_big(in, u);   // (the burst is at 0.6 of a frame old when it first shows)
    // the medium and large sets' crown (impact4): from its start frame a fan of six crowns standing on the contact and opening along the launch
    // (the game, forward tilt ticks 390-392: one yellow mass 435 px long, its centre 8 units from the contact along the launch; no hitlag crawl: it is there at its start frame)
    if (crownm0) age += envf("SM_ULTFX_CMA0", 0.5F);
    const bool crawl = hitn && in->lag && (rd32(d + 0x838) & 0x100) && !SM_ENV_ONCE("SM_ULTFX_NOCRAWL") && (!crownm0 || crownl);   // (claim ult.vfx.crown-l: the large hit's crowns crawl through its hitlag like the S set's particles)
    if (crawl) {
        f32 rho = 0.125F, a = (f32)in->age, sp = (f32)start + 1.0F, lg = (f32)in->lag;
        if (a < sp + 1.0F) return;   // (the frame after the spawn is the first it shows, at 1/8 of a frame old)
        age = a <= lg ? (a - sp) * rho : (lg > sp ? (lg - sp) * rho : 0.0F) + (a - (lg > sp ? lg : sp));
    }
    // claim ult.vfx.elec-hit-ring: the electric hit sets' ring1 (ef_cmn_ring03, a strip: a full-width white band in the sheet's second row) is a thin ring round the contact that
    // opens about 3.5 units a frame, fading over its life (game: sp_pikachu_jolt ticks 384-386, a white-cyan rim 100 px across at the 4th frame, 220 at the 6th)
    if (!hitn && !in->art && !strncmp(p->eff->h[in->handle].name, "SYS_HIT_ELEC", 12) && !strcmp(m->name, "ring1") && t0 >= 0 && strstr(p->eff->tex[t0].name, "ring03")) {
        const f32 a = (f32)in->age, st0 = envf("SM_ULTFX_ELR0", 3.0F), fade = 1.0F - (a - st0) / (f32)(life > 0 ? life : 8);
        if (a < st0 || fade <= 0.0F) return;   // (the ring first shows on the 4th frame, 100 px across, and opens 3.5 units a frame)
        const f32 Ro = envf("SM_ULTFX_ELRR", 5.9F) + (a - st0) * envf("SM_ULTFX_ELRV", 3.5F), Ri = Ro * 0.9F;
        VfxState sw = vfx_state_default();
        sw.tex = st.tex;
        sw.blend = VFX_BLEND_ADD;
        sw.flags = VFX_REPEAT;
        const u32 M = 32;
        u8 prim[4] = { 200, 230, 255, u8c(fade) }, env[4] = { 200, 230, 255, 0 };
        for (u32 j = 0; j < M; j++) {
            f32 th[2] = { 6.2831853F * (f32)j / (f32)M, 6.2831853F * (f32)(j + 1) / (f32)M };
            f32 P[4][3], UV[4][2];
            const int ti[4] = { 0, 1, 1, 0 };
            const f32 rr[4] = { Ro, Ro, Ri, Ri };
            for (int q = 0; q < 4; q++) {
                f32 ex = rr[q] * cosf(th[ti[q]]), ey = rr[q] * sinf(th[ti[q]]);
                for (int k2 = 0; k2 < 3; k2++) P[q][k2] = pos[k2] + R[k2] * ex + U[k2] * ey;
                UV[q][0] = (f32)j / (f32)M + (ti[q] ? 1.0F / (f32)M : 0.0F);
                UV[q][1] = rr[q] == Ro ? 0.074F : 0.129F;
            }
            u8 pr[4][4], en[4][4];
            for (int q = 0; q < 4; q++) memcpy(pr[q], prim, 4), memcpy(en[q], env, 4);
            uv_quadk(dl, &sw, pos, P, UV, pr, en);
        }
        return;
    }
    if (wind) {
        // claim ult.vfx.hit-wind: wind1 is a flat ring of the wind00 noise (its streaks run round it), tilted away from the camera and rolled, so the frame
        // shows three thin concentric arcs round the fighters (the game's ticks 390-392 of the jab: major radius 5.9 / 7.7 / 9.4 units, minor / major 0.35)
        const f32 a = (f32)(in->age - start), t = a / (f32)life;
        f32 c0[3] = { rdf(d + 0x9A0), rdf(d + 0x9A4), rdf(d + 0x9A8) }, sc[3] = { 1.0F, 1.0F, 1.0F }, av[3] = { rdf(d + 0x9AC), 0, 0 };
        if (n0) eval_ckeys(d + 0x3C0, n0, t, c0);
        if (n1) eval_ckeys(d + 0x440, n1, t, av);
        if (n4) eval_keys(d + 0x600, n4, t, sc);
        const f32 Ro = sc[0] * envf("SM_ULTFX_WINDK", 8.5F), Ri = Ro * envf("SM_ULTFX_WINDIN", 0.8F), flat = envf("SM_ULTFX_WINDFLAT", 0.35F);
        const f32 psi = (envf("SM_ULTFX_WINDROLL", 15.0F) + envf("SM_ULTFX_WINDDROLL", 8.0F) * a) * 0.0174533F * (in->dir.x > 0.0F ? -1.0F : 1.0F);
        const f32 cp = cosf(psi), sp = sinf(psi), spin = envf("SM_ULTFX_WINDSPIN", -40.0F) / 360.0F * (f32)in->age;
        u8 prim[4], env[4];
        for (int c = 0; c < 3; c++) prim[c] = u8c(c0[c] * in->tint[c]), env[c] = prim[c];
        prim[3] = u8c(av[0] * envf("SM_ULTFX_WINDA", 2.0F));
        env[3] = 0;
        VfxState sw = vfx_state_default();
        sw.tex = st.tex;
        sw.blend = VFX_BLEND_ADD;
        sw.flags = VFX_REPEAT | VFX_ZTEST;
        const u32 M = 32;
        const f32 Nv[3] = { R[1] * U[2] - R[2] * U[1], R[2] * U[0] - R[0] * U[2], R[0] * U[1] - R[1] * U[0] };
        const f32 cx = pos[0] + envf("SM_ULTFX_WINDDX", 0.0F), cy = pos[1] + envf("SM_ULTFX_WINDDY", -2.3F);
        for (u32 j = 0; j < M; j++) {
            f32 th[2] = { 6.2831853F * (f32)j / (f32)M, 6.2831853F * (f32)(j + 1) / (f32)M };
            f32 P[4][3], UV[4][2];
            const int ti[4] = { 0, 1, 1, 0 };
            const f32 rr[4] = { Ro, Ro, Ri, Ri };
            f32 v0 = spin + (f32)j / (f32)M;
            v0 -= floorf(v0);
            for (int q = 0; q < 4; q++) {
                f32 ex = rr[q] * cosf(th[ti[q]]), ey0 = rr[q] * sinf(th[ti[q]]), ey = ey0 * flat, sx = ex * cp - ey * sp, sy = ex * sp + ey * cp;
                f32 zq = -ey0 * sqrtf(1.0F - flat * flat) * envf("SM_ULTFX_WINDZ", 1.0F);   // (the ring's far half goes behind the fighters)
                for (int k2 = 0; k2 < 3; k2++) P[q][k2] = (k2 == 0 ? cx : k2 == 1 ? cy : pos[2]) + R[k2] * sx + U[k2] * sy + Nv[k2] * zq;
                UV[q][0] = rr[q] == Ro ? 0.0F : 1.0F;
                UV[q][1] = v0 + (ti[q] ? 1.0F / (f32)M : 0.0F);
            }
            u8 pr[4][4], en[4][4];
            for (int q = 0; q < 4; q++) memcpy(pr[q], prim, 4), memcpy(en[q], env, 4);
            uv_quadk(dl, &sw, pos, P, UV, pr, en);
        }
        return;
    }
    // claim ult.vfx.weapon-trail: an emitter with the record's flag 0x100 at 0x7F0 on a weapon's follower leaves its particles where it was, a stream of flames
    // behind a Mario fireball: one particle per tick of its life, made at the weapon's place of that tick (the game: a 200 px trail of fire sprites)
    const bool trailm = in->art && in->trn && (rd32(d + 0x7F0) & 0x100) && count >= 1 && !hitn && !SM_ENV_ONCE("SM_ULTFX_NOTRAIL") && rd32(d + 0x7F0) != 0x100;
    const u32 trper = (u32)envf("SM_ULTFX_TRPER", 1.0F);
    if (trailm) count = life < 24 ? life * trper : 23 * trper;
    if (trailm && count > UV_MAXP) count = UV_MAXP;
    const f32 age0 = age;
    const bool spike0 = !hitn && in->art && t0 >= 0 && strstr(p->eff->tex[t0].name, "_impactring0") && !SM_ENV_ONCE("SM_ULTFX_NOSPIKE");
    if (spike0 && count < 16) count = 16;
    // claim ult.vfx.stage-particles: a stage's ambient sprite emitter makes a particle every 0x800 ticks for as long as the stage stands (life / interval alive at once, each at
    // its own phase), scattered about the handle's place (on the ring a mesh emitter of the same set draws, when there is one)
    const bool ambp = in->amb && !trailm;
    const u32 amb_iv = rdf(d + 0x800) < 1.0F ? 1U : (u32)rdf(d + 0x800);
    if (ambp) count = life / amb_iv < 1 ? 1U : life / amb_iv > UV_MAXP ? UV_MAXP : life / amb_iv;
    if (ambp && ex_dbg) fprintf(stderr, "uvamb %s count %u iv %u life %u tex %s grad %d\n", m->name, count, amb_iv, life, p->eff->tex[t0].name, t0 >= 0 ? p->grad[t0] : -1);
    f32 amb_ring = 0.0F;   // the set's torus: its outer radius in world units (the particles are scattered on the ring)
    if (ambp) {
        const UltEffSet *as = &p->eff->set[in->set];
        for (u32 q = 0; q < as->count; q++) {
            const UltEffEmitter *em = &p->eff->em[as->first + q];
            const u32 mid = rd32(em->d + 0x8C8);
            const UltEffMesh *me = mid == 0xFFFFFFFFu ? NULL : ult_eff_mesh(p->eff, mid);
            if (!me || !strstr(em->name, "torus")) continue;
            f32 mx = 0.0F;
            for (u32 i = 0; i < me->nv; i++) mx = fmaxf(mx, sqrtf(me->pos[i][0] * me->pos[i][0] + me->pos[i][2] * me->pos[i][2]));
            amb_ring = mx * rdf(em->d + 0x9C0) * in->scale * 0.91F;
            break;
        }
    }
    for (u32 k = 0; k < count; k++) {
        u32 s = in->seed ^ (ei * 0x9E3779B1u) ^ (k * 0x85EBCA6Bu);
        const u32 tj = trailm ? k / (trper ? trper : 1U) : 0;
        f32 age = trailm ? (f32)tj : age0;
        if (ambp) {
            const f32 ta = age0 + (f32)(k * amb_iv);
            const u32 cyc = (u32)(ta / (f32)life);
            age = ta - (f32)cyc * (f32)life;
            s ^= cyc * 0x27D4EB2Fu;
        }
        if (trailm && (f32)tj > age0) continue;
        f32 pl =(f32)life * (1.0F - rnd01(&s) * lrand);
        if (pl < 1.0F) pl = 1.0F;
        if (moving && texline && !in->hasq) pl *= envf("SM_ULTFX_MVLIFE", 1.4F);   // (the S set's streaks are still flying at the 10th frame: the game keeps them through the hitlag)
        if (age >= pl) continue;
        f32 t = age / pl;
        // colour
        f32 c0[3] = { rdf(d + 0x9A0), rdf(d + 0x9A4), rdf(d + 0x9A8) }, c1[3] = { rdf(d + 0x9B0), rdf(d + 0x9B4), rdf(d + 0x9B8) };
        f32 a0 = rdf(d + 0x9AC), sc[3] = { 1.0F, 1.0F, 1.0F }, av[3] = { a0, a0, a0 };
        const f32 tcol = crownm0 ? fminf(t, envf("SM_ULTFX_CMTC", 0.15F)) : t;   // (the crown's colour stays yellow: it moves at 1/8 of the size's rate)
        if (n0) eval_ckeys(d + 0x3C0, n0, tcol, c0);
        if (n2) eval_ckeys(d + 0x4C0, n2, tcol, c1);
        if (n1) eval_ckeys(d + 0x440, n1, tcol, av);
        if (n4) eval_keys(d + 0x600, n4, t, sc);
        f32 w = sc[0] * in->scale, h = sc[1] * in->scale;
        const bool w31 = !hitn && !in->art && !in->amb && !SM_ENV_ONCE("SM_ULTFX_OLDSIZE") && (!strncmp(p->eff->h[in->handle].name, "SYS_HIT_", 8) || !strncmp(p->eff->h[in->handle].name, "SYS_DAMAGE_", 11)) && ult_vfx_emitter_wh(d, sc[0], sc[1], in->scale / u->unit, &w, &h);   // (round 31b: the record's size words, claim ult.eff.emitter-size)
        // claim ult.vfx.elec-arcs: the electric damage effect's lightning rings (ring1 / ring1b on ef_cmn_lightning03) are about 3 x the record's size: the game's bolts run a body's height and more
        if (!hitn && !in->art && in->key == (u32)ult_hash40("sys_damage_elec") && !strncmp(m->name, "ring1", 5)) w *= envf("SM_ULTFX_ELECSZ", w31 ? 1.0F : 3.0F), h *= envf("SM_ULTFX_ELECSZ", w31 ? 1.0F : 3.0F);
        // claim ult.vfx.elec-hit-star: the electric hit's star (impactflash1 / 2 and their flare) is about 1.5 x the record's size beside the game's (star 0.55 of Fox's height, ours 0.25)
        if (!hitn && !in->art && !strncmp(p->eff->h[in->handle].name, "SYS_HIT_ELEC", 12) && (!strncmp(m->name, "impactflash", 11) || !strncmp(m->name, "flare1", 6))) w *= envf("SM_ULTFX_ELHK", w31 ? 1.0F : 1.5F), h *= envf("SM_ULTFX_ELHK", w31 ? 1.0F : 1.5F);
        // claim ult.vfx.down-smoke: the dodge / down bounce's puffs (SYS_DOWN_SMOKE) are white clouds about as wide as the fighter is tall, 3 x the record's size beside ours
        if (!hitn && !in->art && !in->amb && !strcmp(p->eff->h[in->handle].name, "SYS_DOWN_SMOKE")) w *= envf("SM_ULTFX_DSK", w31 ? 1.0F : 3.0F), h *= envf("SM_ULTFX_DSK", w31 ? 1.0F : 3.0F), av[0] *= envf("SM_ULTFX_DSA", 2.5F);
        const bool crown4 = hitn && !shock && !strcmp(m->name, "impact4");
        // claim ult.vfx.weapon-crown: a weapon's muzzle burst (the shot sets' impact1 on a crown strip, ef_<fighter>_impact0n) is a fan of crowns along the facing, 5 x the record's size
        const bool wcrown = !hitn && !shock && t0 >= 0 && !in->art && !strcmp(m->name, "impact1") && strstr(p->eff->tex[t0].name, "_impact0") && p->cells[t0] >= 1;
        const bool b5 = crown4 || ringstar || (shock && !strcmp(m->name, "impact1"));
        if (wcrown) w *= envf("SM_ULTFX_WCK", 2.0F), h *= envf("SM_ULTFX_WCK", 2.0F);
        // claim ult.vfx.fire-size: the fire sprites (ef_*_fire0n sheets) outside the hit sets are the key x the record's base size 0x9C0 x the request size (SYS_DAMAGE_FIRE: 7 x .6-1.0 = Fox-sized flames), not the generic 5 x key
        const bool qsprite = !hitn && t0 >= 0 && p->quad[t0] && !in->amb && rd32(d + 0x8C4) == 0 && !SM_ENV_ONCE("SM_ULTFX_NOQUARTER");   // PB-E8-FOX: a quarter-sheet star is a plain sprite: key x 0x9C0 x the request size (claim ult.eff.emitter-size-rule), Fox Illusion's flash 45 units at its start
        const bool basew = qsprite || (!hitn && t0 >= 0 && (in->amb || strstr(p->eff->tex[t0].name, "_fire0")) && !SM_ENV_ONCE("SM_ULTFX_NOBASEFIRE"));
        if (ex_base || hitfl || b5 || basew || flatflare) {   // (a flat flare too: Greninja's shadow, 0x9C0 = 14)   // experiment: size = key x record 0x9C0 x request size (no 5-unit factor)
            f32 bw = rdf(d + 0x9C0), bh = rdf(d + 0x9C4), k = in->scale / u->unit;
            if (bw <= 0.0F) bw = 1.0F;
            if (bh <= 0.0F) bh = 1.0F;
            if (ex_base == 2 && rdf(d + 0x9CC) > 0.0F) bw *= rdf(d + 0x9CC), bh *= rdf(d + 0x9CC);
            if (b5) k *= u->unit * (crown4 ? (SM_ENV_ONCE("SM_ULTFX_OLDCROWN") ? 5.0F : crownm0 ? rdf(d + 0x9CC) * envf("SM_ULTFX_CMK", crownl ? 0.36F : 0.3F) : 8.5F) : ringstar ? 5.0F : fan2 ? 4.0F * envf("SM_ULTFX_FANK", 1.0F + 0.3F * fan_big(in, u)) : 1.7F);   // (fitted: shock impact1 1.7, the S set crown 8.5 as six fanned sprites)
            w = sc[0] * bw * k, h = sc[1] * bh * k;
            if (ambp) w *= envf("SM_ULTFX_AMBSZ", 3.0F), h *= envf("SM_ULTFX_AMBSZ", 3.0F);   // (a stage's sparkles read at 3 x the record's size)
        }
        if (moving) {   // a moving particle's quad: key x the record's size, in world units (game: the S set's streaks 9 units long)
            f32 bw = rdf(d + 0x9C0), bh = rdf(d + 0x9C4), mq = 1.0F;
            if (in->hasq) mq = 0.4F;
            if (bw > 0.0F && bh > 0.0F) w = sc[0] * bw * mq, h = sc[1] * bh * mq;
        }
        const bool glow = t0 >= 0 && p->grad[t0];
        if (glow && (hitn || glowall)) {   // a gradient glow's quad = key x 50 x request size (claim ult.vfx.hit-glow)
            f32 F = (hitn ? 38.0F : envf("SM_ULTFX_AGF", 2.5F)), k = in->scale / u->unit;   // (a weapon's glow: 5, claim ult.vfx.weapon-glow)
            w = sc[0] * F * k, h = sc[1] * F * k;
        }
        if (dissolve) {   // the mesh's size: the record's base scale (0x9C0) x the mesh radius (0x740, 50 units) x the request size (claim ult.vfx.noise-dissolve)
            f32 bw = rdf(d + 0x9C0), mr = rdf(d + 0x740);
            w = h = sc[0] * (bw > 0.0F ? bw : 1.0F) * (mr > 0.0F ? mr : 50.0F) * in->scale * envf("SM_ULTFX_DISK", 0.1F);
        }
        f32 bolt_dx = 0.0F;
        if (in->art && glow && !strcmp(m->name, "bullet1")) {   // a bolt's streak: a glow stretched along the flight, trailing from the head (claim ult.vfx.weapon-glow)
            f32 len = fminf(fabsf(pos[0] - in->orgx) + 2.0F, envf("SM_ULTFX_BOLTL", 60.0F));   // (the streak runs from where it was made to the head: ticks 355-358 of the blaster)
            w = len, h = envf("SM_ULTFX_BOLTW", 1.4F);
            bolt_dx = -(f32)in->fx * 0.5F * w;
        }
        const s32 w31dk = in->art && !hitn && t0 >= 0 ? wdir_flight_sprite(p->eff->tex[t0].name) : 0;   // (round 31d, claim ult.vfx.w31d-flight-sprite)
        if (w31dk) wdir_flight_size(w31dk, &w, &h);
        if (SM_ENV_ONCE("SM_ULTFX_SZ")) {   // calibration: SM_ULTFX_SZ=name:wf:hf,... scales one emitter's quad ("shock." before the name for the shock set's emitters)
            char key[48];
            snprintf(key, sizeof key, "%s%s", shock ? "shock." : "", m->name);
            for (const char *q = SM_ENV_ONCE("SM_ULTFX_SZ"); q && *q;) {
                size_t n = strcspn(q, ":");
                if (strlen(key) == n && !strncmp(q, key, n)) {
                    char *e1 = NULL;
                    f32 wf = (f32)strtod(q + n + 1, &e1);
                    f32 hf = e1 && *e1 == ':' ? (f32)strtod(e1 + 1, NULL) : wf;
                    w *= wf, h *= hf;
                }
                q = strchr(q, ',');
                if (q) q++;
            }
        }
        // claim ult.vfx.movement-spikes: the movement smokes' ef_cmn_impact05_ani emitters (dash, run, turn, landing, attack smoke) are a long low streak of spikes
        // (the sheet's top row), 8 x as wide and 2.7 x as tall as the generic key x base size: the dash's one lies behind the runner (the game, ticks 362-372)
        const bool mspike = !hitn && !in->art && !shock && t0 >= 0 && !strcmp(p->eff->tex[t0].name, "ef_cmn_impact05_ani") && !SM_ENV_ONCE("SM_ULTFX_NOMSPIKE");
        f32 mshift = 0.0F;
        if (mspike) {
            // claim ult.vfx.movement-spikes-base (round 27): the streak's size takes the record's base size 0x9C0 (dash .8, run .45, turn .4, attack 1.0) as well as the key:
            // the blanket 8 x / 2.7 x of round 22a drew the run's puff and the dash's streak 2 x the game's (ult27/dust 445-458, the dash a 1.2 fighter-lengths streak, the run a speck)
            {
                f32 bw = rdf(d + 0x9C0), bh = rdf(d + 0x9C4);
                if (bw <= 0.0F) bw = 1.0F;
                if (bh <= 0.0F) bh = 1.0F;
                w = sc[0] * (in->scale / u->unit) * bw * envf("SM_ULTFX_MSW", 32.0F), h = sc[1] * (in->scale / u->unit) * bh * envf("SM_ULTFX_MSH", 12.0F);
            }
            const char *hn = p->eff->h[in->handle].name;
            if (!strncmp(hn, "SYS_LANDING_SMOKE", 17)) w *= envf("SM_ULTFX_MSLW", 0.62F), h *= envf("SM_ULTFX_MSLH", 0.6F);   // (a landing's burst is 2 x Mario long, the dash's 2.7 x)
            if (!strcmp(hn, "SYS_DASH_SMOKE") || !strcmp(hn, "SYS_DASH_SMOKE2") || !strcmp(hn, "SYS_RUN_SMOKE")) mshift = -(f32)in->ffx * envf("SM_ULTFX_MSX", 0.45F) * w;
            if (!strcmp(hn, "SYS_TURN_SMOKE") && !SM_ENV_ONCE("SM_ULTFX_NOTURNBACK")) mshift = -(f32)in->ffx * envf("SM_ULTFX_TSX", 0.45F) * w;   // claim ult.vfx.turn-smoke-back (round 30c): the brake's spikes trail behind (ult25/turn 484-490, ult25/run 401-406)
            if (!strcmp(hn, "SYS_ATK_SMOKE")) {   // claim ult.vfx.attack-smoke-streak (round 27, ult27/smash 316-327): a smash's streak lies behind the back foot, half the dash's size
                w *= envf("SM_ULTFX_MSAW", 0.8F), h *= envf("SM_ULTFX_MSAH", 0.6F);
                mshift = -(f32)in->ffx * envf("SM_ULTFX_MSAX", 0.5F) * w;
            }
        }
        if (ringstar && !SM_ENV_ONCE("SM_ULTFX_NORS")) w *= 0.7F, h *= 0.7F;   // claim ult.vfx.hit-star-size: the age-0 star / the ring wedge were 1.4 x the game's (jab 1.43, large hit 1.78 at the first frame)
        if (hitfl && !fl0 && !SM_ENV_ONCE("SM_ULTFX_NORS")) w *= 0.4F;   // (claim ult.vfx.hit-star-size: the wedge that follows the star is a third as wide as drawn; large hit at 407-408 1.42 -> 1.03)
        if (hitfl) h *= fl0 ? 0.5F : 0.6F;   // the spike is drawn from its base: half the quad's height shows (flashline0: 14.7 against 13.8 units measured)
        // claim ult.vfx.spike-fan: a weapon's impactring strips (ef_samus_impactring04 / 05: a white body with a spiky upper edge) are a star: copies of the strip turned about the middle
        const bool spike = !hitn && in->art && t0 >= 0 && strstr(p->eff->tex[t0].name, "_impactring0") && !SM_ENV_ONCE("SM_ULTFX_NOSPIKE");
        const bool pivot_base = mspike || spike || wcrown || hitfl || fan2 || (moving && in->hasq && texline) || (crown4 && !SM_ENV_ONCE("SM_ULTFX_OLDCROWN"));
        u8 prim[4], env[4];
        for (int c = 0; c < 3; c++) prim[c] = u8c(c0[c] * in->tint[c]), env[c] = u8c(c1[c] * in->tint[c]);
        prim[3] = u8c(av[0] * (glow && (hitn || glowall) && !(in->art && !strcmp(m->name, "bullet1")) ? 0.38F : 1.0F));
        env[3] = 0;
        if (fan2) prim[3] = u8c((f32)prim[3] / 255.0F * envf("SM_ULTFX_FANA", 1.0F + 0.4F * fan_big(in, u)));
        if (spike) prim[3] = u8c((f32)prim[3] / 255.0F * fminf(1.0F, envf("SM_ULTFX_SPIKEA", 5.0F) / (f32)count));   // (the copies pile up at the middle: the star's body is white, its tips thin)
        // the particle's frame of the sprite sheet: over its life
        u32 pat = npat > 1 ? (u32)(t * (f32)npat) : 0;
        if (crown4 && npat > 1 && !SM_ENV_ONCE("SM_ULTFX_OLDCROWN")) {   // the crowns hold the first cell (the game's mass grows from the first frame it shows)
            s32 cc = 0;
            u32 cs2 = s ^ 0x7F4A7C15u;
            pat = cc >= 0 ? (u32)cc : (u32)(rnd01(&cs2) * 2.0F);
        }
        if (cellmode > 0) pat = (u32)cellmode - 1;
        if (mspike) pat = 0;   // (the streak row only: the sheet's lower row is three diamonds the game's dust never shows)
        if (pat >= npat) pat = npat - 1;
        f32 u0 = (f32)(pat % cols) / (f32)cols, v0 = (f32)(pat / cols) / (f32)rows;
        f32 u1 = u0 + 1.0F / (f32)cols, v1 = v0 + 1.0F / (f32)rows;
        if (cwid > 0.0F) u0 = coff + (f32)(pat % cols) * cwid, u1 = u0 + cwid;   // (a sheet whose cells are cwid wide from coff)
        f32 xshift = mshift;
        if (ringstar && (s32)in->age - (s32)start >= 1) {   // claim ult.vfx.ring-wedge: from the second frame ring1 draws the sheet's long streak (row 3, x 175..484 of 512), not a cell
            f32 rw[7] = { 175.0F / 512.0F, 484.0F / 512.0F, 254.0F / 380.0F, 1.0F, 0.59F, 0.7F, 0.073F };
            if (SM_ENV_ONCE("SM_ULTFX_RW")) sscanf(SM_ENV_ONCE("SM_ULTFX_RW"), "%f,%f,%f,%f,%f,%f,%f", &rw[0], &rw[1], &rw[2], &rw[3], &rw[4], &rw[5], &rw[6]);
            u0 = rw[0], u1 = rw[1], v0 = rw[2], v1 = rw[3];
            w *= (rw[1] - rw[0]) / 0.25F * rw[4], h *= rw[5];
            xshift = rw[6] * w;
        }
        f32 ct[3] = { pos[0] + bolt_dx, pos[1], pos[2] };
        if (trailm) ct[0] = in->trail[tj][0], ct[1] = in->trail[tj][1], ct[2] = in->trail[tj][2];
        if (hitn) {   // experiment: the emitter's local offset (0xD0) in effect units x the request size x unit, rotated by the request's Euler angles (Rz Ry Rx)
            f32 k = in->scale, L[3] = { rdf(d + 0xD0) * k, rdf(d + 0xD4) * k, rdf(d + 0xD8) * k }, O[3] = { L[0], L[1], L[2] };
            if (in->hasq) {
                f32 cx = cosf(in->q[0]), sx = sinf(in->q[0]), cy = cosf(in->q[1]), sy = sinf(in->q[1]), cz2 = cosf(in->q[2]), sz2 = sinf(in->q[2]);
                f32 a[3] = { L[0], L[1] * cx - L[2] * sx, L[1] * sx + L[2] * cx };
                f32 b[3] = { a[0] * cy + a[2] * sy, a[1], -a[0] * sy + a[2] * cy };
                O[0] = b[0] * cz2 - b[1] * sz2, O[1] = b[0] * sz2 + b[1] * cz2, O[2] = b[2];
            }
            ct[0] += O[0], ct[1] += O[1], ct[2] += O[2];
            if (glow && L[2] < 0.0F) st.flags |= VFX_ZTEST;
            if (crown4 && SM_ENV_ONCE("SM_ULTFX_OLDCROWN")) {   // the crown rises 4 units a frame from the 4th frame on, tilted away from the launch (game: +0.26 across, ticks 390-391; behind the fighters)
                f32 mv = 4.0F * (f32)(in->age - start) * in->scale / (u->unit * 0.605F), tx = in->dir.x > 0.0F ? -0.25F : 0.25F;
                ct[0] += tx * mv, ct[1] += mv, st.flags |= VFX_ZTEST;
            } else if (crownm0) {   // the medium / large crowns leave the contact along the launch
                f32 dl = sqrtf(in->dir.x * in->dir.x + in->dir.y * in->dir.y), ux = dl > 1e-4F ? in->dir.x / dl : 1.0F, uy = dl > 1e-4F ? in->dir.y / dl : 0.0F;
                f32 ad = (age * envf("SM_ULTFX_CMV", 0.0F) + envf("SM_ULTFX_CMD0", 0.0F)) * in->scale / u->unit;
                for (int a = 0; a < 3; a++) ct[a] += (R[a] * ux + U[a] * uy) * ad;
                st.flags |= VFX_ZTEST;
            } else if (crown4) {   // the crowns stand on a base above the contact that drifts up slowly (game, ticks 389-392: centroid 10.4 units over the contact, +0.9 a tick, 0.35 across)
                f32 sk = in->scale / (u->unit * 0.605F), a6 = (f32)in->age - 6.0F;
                f32 y0 = 7.4F, vy = 1.1F;
                f32 tx = in->dir.x > 0.0F ? -1.0F : 1.0F;
                f32 dx0 = 1.5F;
                ct[0] += (-tx * dx0 + tx * 0.35F * a6) * sk, ct[1] += (y0 + vy * a6) * sk, st.flags |= VFX_ZTEST;
            }
        }
        if (ambp) {   // where this particle was made: on the ring (in the ring's plane, turned by the handle's angles) or in a cube about the place
            u32 as2 = s ^ 0xB5297A4Du;
            const f32 th = rnd01(&as2) * 6.2831853F, rr = amb_ring > 0.0F ? amb_ring * (envf("SM_ULTFX_AMBR0", 0.5F) + (1.0F - envf("SM_ULTFX_AMBR0", 0.5F)) * rnd01(&as2)) : envf("SM_ULTFX_AMBBOX", 20.0F) * rnd01(&as2);
            const f32 L[3] = { rr * cosf(th), (rnd01(&as2) - 0.5F) * envf("SM_ULTFX_AMBH", 10.0F), rr * sinf(th) };
            const f32 ra[3] = { in->mrot[0] * 0.01745329F, in->mrot[1] * 0.01745329F, in->mrot[2] * 0.01745329F };
            const f32 cx = cosf(ra[0]), sx = sinf(ra[0]), cy = cosf(ra[1]), sy = sinf(ra[1]), cz = cosf(ra[2]), sz = sinf(ra[2]);
            const f32 b[3] = { L[0], L[1] * cx - L[2] * sx, L[1] * sx + L[2] * cx };
            const f32 c[3] = { b[0] * cy + b[2] * sy, b[1], -b[0] * sy + b[2] * cy };
            ct[0] += c[0] * cz - c[1] * sz, ct[1] += c[0] * sz + c[1] * cz, ct[2] += c[2];
        }
        // a moving particle (the record's flag 0x100 at 0x7F0): it leaves the contact along its own direction at the record's speed (0x964, effect units a frame
        // x the request size) after a delay (claim ult.eff.particle-motion); the quad is stretched along the direction for the line textures
        f32 mvdir[3] = { 0.0F, 0.0F, 0.0F };
        if (moving) {
            u32 ms = s ^ 0x68E31DA4u;
            f32 spd = rdf(d + 0x964), delay = 3.8F, mk = 1.0F;
            if (in->hasq) delay = 0.0F;
            f32 tm = age - delay;
            if (tm < 0.0F) continue;   // (the game shows the streaks from the frame they leave the contact, not before)
            f32 a0 = rnd01(&ms) * 6.2831853F;
            f32 az = a0 + (f32)k * 6.2831853F / (f32)(count > 1 ? count : 1), dx, dy, dz;
            if (in->hasq) {   // the shock wave's spikes: a cone about the request's axis (the effect's z turned by the request rotation), half angle 0x840
                f32 ax[3][3];
                for (int c = 0; c < 3; c++) {
                    f32 v[3] = { c == 0 ? 1.0F : 0.0F, c == 1 ? 1.0F : 0.0F, c == 2 ? 1.0F : 0.0F };
                    req_rot(in, v, ax[c]);
                }
                f32 cone = rdf(d + 0x840), th = cone * (0.15F + 0.85F * rnd01(&ms)), ph = rnd01(&ms) * 6.2831853F;
                f32 ct2 = cosf(th), st2 = sinf(th), c1 = cosf(ph) * st2, c2 = sinf(ph) * st2;
                dx = ax[2][0] * ct2 + ax[0][0] * c1 + ax[1][0] * c2;
                dy = ax[2][1] * ct2 + ax[0][1] * c1 + ax[1][1] * c2;
                dz = ax[2][2] * ct2 + ax[0][2] * c1 + ax[1][2] * c2;
            } else if (count > 4) {   // a sphere of pellets
                f32 y = rnd01(&ms) * 2.0F - 1.0F, r = sqrtf(1.0F - y * y);
                az = rnd01(&ms) * 6.2831853F;
                dx = r * cosf(az), dy = y, dz = r * sinf(az);
            } else {   // a ring in the ground's plane
                dx = cosf(az), dy = 0.0F, dz = sinf(az);
            }
            f32 fr = rdf(d + 0x814), dist = spd * (in->scale / u->unit) * mk * (fr > 0.0F ? (1.0F - powf(1.0F - fr, tm)) / fr : tm);
            if (in->hasq) dist += rdf(d + 0x968);   // (the spike's base starts 0x968 units out)
            ct[0] += dx * dist, ct[1] += dy * dist, ct[2] += dz * dist;
            mvdir[0] = dx, mvdir[1] = dy, mvdir[2] = dz;
        }
        f32 P[4][3];
        static const f32 kx[4] = { -1, 1, 1, -1 }, ky[4] = { 1, 1, -1, -1 };
        // the particle's rotation about the view axis: the emitter's initial z angle (record 0x708, radians)
        f32 rz = rdf(d + 0x708);
        if (SM_ENV_ONCE("SM_ULTFX_ROT")) {   // calibration, see above
            for (const char *q = SM_ENV_ONCE("SM_ULTFX_ROT"); q && *q;) {
                size_t n = strcspn(q, ":");
                if (strlen(m->name) == n && !strncmp(q, m->name, n)) rz = (f32)atof(q + n + 1);
                q = strchr(q, ',');
                if (q) q++;
            }
        }
        if (crown4) {   // six crowns, each turned by its own random angle within the record's cone (0x840: 120 degrees) about up
            u32 cs = s ^ 0x2545F491u;
            f32 ku = count > 1 ? ((f32)k + (rnd01(&cs) - 0.5F) * 0.6F) / (f32)(count - 1) : 0.5F;
            f32 f0 = 0.3F, fv = 0.22F;
            f32 fk = f0 + fv * ((f32)in->age - 6.0F);   // the fan opens as the crown stands (width 130 -> 206 px over ticks 389-392 with the same height)
            rz = (ku - 0.5F) * rdf(d + 0x840) * (fk < 0.1F ? 0.1F : fk > 1.0F ? 1.0F : fk);
            if (crownm0) {   // (the fan's axis is the launch: the sprite's spikes point along it, turned by the crown's own share of the cone)
                f32 dl = sqrtf(in->dir.x * in->dir.x + in->dir.y * in->dir.y), ux = dl > 1e-4F ? in->dir.x / dl : 1.0F, uy = dl > 1e-4F ? in->dir.y / dl : 0.0F;
                rz = atan2f(-ux, uy) + (ku - 0.5F) * rdf(d + 0x840) * envf("SM_ULTFX_CMF", crownl ? 1.8F : 0.5F);
            }
        }
        const bool shockfan = fan2;
        if (shockfan) {   // the shock wave's burst stands on its point and opens along the request's axis (the effect's z turned by the request rotation)
            const f32 zz[3] = { 0.0F, 0.0F, 1.0F };
            f32 ax[3];
            req_rot(in, zz, ax);
            f32 sx = R[0] * ax[0] + R[1] * ax[1] + R[2] * ax[2], sy = U[0] * ax[0] + U[1] * ax[1] + U[2] * ax[2];
            rz = atan2f(-sx, sy);
        }
        if (moving && !strncmp(p->eff->tex[t0].name, "ef_cmn_line", 11)) {   // the streak lies along its way
            f32 sx = R[0] * mvdir[0] + R[1] * mvdir[1] + R[2] * mvdir[2], sy = U[0] * mvdir[0] + U[1] * mvdir[1] + U[2] * mvdir[2];
            rz = atan2f(-sx, sy);
        }
        if (w31dk) {   // an arrow's head / shaft sprite lies along the weapon's way, its top forward; nothing while it stands still (before it flies)
            f32 fr;
            if (!wdir_flight_turn(in, R, U, &fr)) continue;
            rz = fr;
        }
        if (spike) rz += 6.2831853F * (f32)k / (f32)(count > 0 ? count : 1) + (f32)in->age * envf("SM_ULTFX_SPINK", 0.0F);
        if (wcrown) rz = -(f32)(in->fx ? in->fx : 1) * 1.5707963F + (count > 1 ? ((f32)k + 0.5F) / (f32)count - 0.5F : 0.0F) * envf("SM_ULTFX_WCSPREAD", 0.8F);
        if (hitn && !shock && !crown4 && !moving && !hitfl && rdf(d + 0x718) > 6.0F) {   // the hit request's rotation z (random per hit in the game; claim ult.vfx.hit-rotz): the S set's emitters with a 2 pi range turn by it
            u32 hz = in->seed * 2246822519u ^ 0x1B873593u;   // (the request's roll when it carries one, claim ult.vfx.hit-rotz-roll; else the instance's pick)
            rz += SM_ENV_ONCE("SM_ULTFX_HITZ") ? (f32)atof(SM_ENV_ONCE("SM_ULTFX_HITZ")) : in->hzk ? in->hitz : rnd01(&hz) * 6.2831853F;
        } else if (SM_ENV_ONCE("SM_ULTFX_HITZ") && rdf(d + 0x718) > 6.0F && !hitfl && !crownm0) rz += (f32)atof(SM_ENV_ONCE("SM_ULTFX_HITZ"));   // calibration: the request's rotation z
        if (hitfl) {   // the request's rotation z (random in 0..2 pi per hit in the game's log; ours is a presentation pick from the instance) and the quarter turn of the strip
            u32 hs = in->seed * 2246822519u ^ 0x1B873593u;
            rz += (SM_ENV_ONCE("SM_ULTFX_HITZ") ? (f32)atof(SM_ENV_ONCE("SM_ULTFX_HITZ")) : in->hzk ? in->hitz : rnd01(&hs) * 6.2831853F) - 1.5707963F;
        }
        f32 cr = cosf(rz), sr = sinf(rz);
        // claim ult.vfx.plane-emitters: the record's byte 0x8AA is the particle's facing kind: 0 / 5 camera-facing, 4 lies in the effect's ground plane, 6 stands in its
        // x-y plane (facing +z, the camera for a side-on fighter), both turned by the record's Euler start angles (0x700 x, 0x704 y; z = rz above) and their random ranges
        const f32 *QR = R, *QU = U;
        f32 pa[3], pb[3];
        if (planar) {
            u32 ts = s ^ 0x7A3C9D11u;
            f32 ang[2] = { rdf(d + 0x700) + rdf(d + 0x710) * rnd01(&ts), rdf(d + 0x704) + rdf(d + 0x714) * rnd01(&ts) };
            f32 a0[3] = { 1.0F, 0.0F, 0.0F }, b0[3] = { 0.0F, 1.0F, 0.0F };
            b0[1] = 0.0F, b0[2] = -1.0F;
            const f32 cx2 = cosf(ang[0]), sx2 = sinf(ang[0]), cy2 = cosf(ang[1]), sy2 = sinf(ang[1]);
            f32 *vv[2] = { a0, b0 };
            for (int q2 = 0; q2 < 2; q2++) {
                f32 *v = vv[q2];
                f32 t1[3] = { v[0], v[1] * cx2 - v[2] * sx2, v[1] * sx2 + v[2] * cx2 };
                v[0] = t1[0] * cy2 + t1[2] * sy2, v[1] = t1[1], v[2] = -t1[0] * sy2 + t1[2] * cy2;
            }
            for (int a = 0; a < 3; a++) {
                pa[a] = a0[0] * s_ax[0][a] + a0[1] * s_ax[1][a] + a0[2] * s_ax[2][a];
                pb[a] = b0[0] * s_ax[0][a] + b0[1] * s_ax[1][a] + b0[2] * s_ax[2][a];
            }
            QR = pa, QU = pb;
        }
        f32 UV[4][2] = { { u0, v0 }, { u1, v0 }, { u1, v1 }, { u0, v1 } };
        u8 pr[4][4], en[4][4];
        for (int q = 0; q < 4; q++) {
            f32 lx = kx[q] * w * 0.5F + xshift, ly = ky[q] * h * 0.5F + (pivot_base ? h * 0.5F : 0.0F) - (w31dk == 2 ? h * 0.5F : 0.0F), rx = lx * cr - ly * sr, ry = lx * sr + ly * cr;
            for (int a = 0; a < 3; a++) P[q][a] = ct[a] + QR[a] * rx + QU[a] * ry;
            memcpy(pr[q], prim, 4), memcpy(en[q], env, 4);
        }
        if (ex_dbg && k == 0) {
            fprintf(stderr, "uvsize %s 9C0: %.3f %.3f %.3f %.3f | 0x858: %.3f %.3f %.3f %.3f | 0x308: %u %u keys n4 %u\n", m->name, (double)rdf(d + 0x9C0), (double)rdf(d + 0x9C4), (double)rdf(d + 0x9C8), (double)rdf(d + 0x9CC),
                    (double)rdf(d + 0x858), (double)rdf(d + 0x85C), (double)rdf(d + 0x860), (double)rdf(d + 0x864), cols, rows, n4);
            fprintf(stderr, "uvkeys %s scale:", m->name);
            for (u32 i = 0; i < n4 && i < 8; i++) fprintf(stderr, " [%.2f %.2f %.2f @%.2f]", (double)rdf(d + 0x600 + 16 * i), (double)rdf(d + 0x604 + 16 * i), (double)rdf(d + 0x608 + 16 * i), (double)rdf(d + 0x60C + 16 * i));
            fprintf(stderr, "\n");
            fprintf(stderr, "uvkeys %s counts c0 %u a0 %u c1 %u a1 %u sc %u; alpha0:", m->name, n0, n1, n2, rd32(d + 0x6C), n4);
            for (u32 i = 0; i < n1 && i < 8; i++) fprintf(stderr, " [%.2f @%.2f]", (double)rdf(d + 0x440 + 16 * i), (double)rdf(d + 0x44C + 16 * i));
            fprintf(stderr, " alpha1:");
            for (u32 i = 0; i < rd32(d + 0x6C) && i < 8; i++) fprintf(stderr, " [%.2f @%.2f]", (double)rdf(d + 0x540 + 16 * i), (double)rdf(d + 0x54C + 16 * i));
            fprintf(stderr, " c0:");
            for (u32 i = 0; i < n0 && i < 8; i++) fprintf(stderr, " [%.2f %.2f %.2f @%.2f]", (double)rdf(d + 0x3C0 + 16 * i), (double)rdf(d + 0x3C4 + 16 * i), (double)rdf(d + 0x3C8 + 16 * i), (double)rdf(d + 0x3CC + 16 * i));
            fprintf(stderr, "\n");
            fprintf(stderr, "uvrec %s 700:", m->name);
            for (u32 o = 0x6F0; o < 0x740; o += 4) fprintf(stderr, " %.3f", (double)rdf(d + o));
            fprintf(stderr, "\n");
        }
        // claim ult.vfx.quadrant-flare: ef_cmn_flare03 is one quarter of a disc (the bright corner at the lower left): four mirrored copies make the glow
        if (!hitn && t0 >= 0 && ult_vfx_quad_flare_tex(p->eff->tex[t0].name) && (in->art || !SM_ENV_ONCE("SM_ULTFX_NOQUADALL")) && !SM_ENV_ONCE("SM_ULTFX_NOQUAD")) {
            for (int qs = 0; qs < 4; qs++) {
                const f32 sx = (qs & 1) ? -1.0F : 1.0F, sy = (qs & 2) ? -1.0F : 1.0F;
                static const f32 ab[4][2] = { { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 } };
                f32 PQ[4][3], UVQ[4][2];
                for (int q = 0; q < 4; q++) {
                    const f32 lx = sx * ab[q][0] * w * 0.5F, ly = sy * ab[q][1] * h * 0.5F, rx = lx * cr - ly * sr, ry = lx * sr + ly * cr;
                    for (int a = 0; a < 3; a++) PQ[q][a] = ct[a] + R[a] * rx + U[a] * ry;
                    UVQ[q][0] = u1 - ab[q][0] * (u1 - u0), UVQ[q][1] = v0 + (1.0F - ab[q][1]) * (v1 - v0);
                }
                uv_quadk(dl, &st, NULL, PQ, UVQ, pr, en);
            }
            continue;
        }
        // claim ult.vfx.quarter-sheet (PB-E8-FOX): a texture that is one quarter of a symmetric sprite (ult_vfx_quarter_corner: ef_cmn_flash03 / 04 / 06, ef_fox_flash00, ...)
        // is drawn as four mirrored copies, the star or disc the game shows; its bright corner is the sprite's centre
        if (!hitn && t0 >= 0 && p->quad[t0] && !SM_ENV_ONCE("SM_ULTFX_NOQUARTER")) {
            const bool rgt = p->quad[t0] == 1 || p->quad[t0] == 3, bot = p->quad[t0] <= 2;
            const f32 cu = rgt ? u1 : u0, du = rgt ? -1.0F : 1.0F, cv = bot ? v1 : v0, dv = bot ? -1.0F : 1.0F;
            for (int qs = 0; qs < 4; qs++) {
                const f32 sx = (qs & 1) ? -1.0F : 1.0F, sy = (qs & 2) ? -1.0F : 1.0F;
                static const f32 ab[4][2] = { { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 } };
                f32 PQ[4][3], UVQ[4][2];
                for (int q = 0; q < 4; q++) {
                    const f32 lx = sx * ab[q][0] * w * 0.5F, ly = sy * ab[q][1] * h * 0.5F, rx = lx * cr - ly * sr, ry = lx * sr + ly * cr;
                    for (int a = 0; a < 3; a++) PQ[q][a] = ct[a] + R[a] * rx + U[a] * ry;
                    UVQ[q][0] = cu + du * ab[q][0] * (u1 - u0), UVQ[q][1] = cv + dv * ab[q][1] * (v1 - v0);
                }
                uv_quadk(dl, &st, NULL, PQ, UVQ, pr, en);
            }
            continue;
        }
        // claim ult.vfx.w32d-star-sheet (round 32d): ef_krool_flash00 is a 2 x 2 sheet whose first cells hold one QUARTER of a four-pointed star (centre at the cell's lower left,
        // arms up and to the right); four mirrored copies make the star the game draws (the sparkles of the Pit arrow's flash, shared by every effect that uses the sheet)
        if (!hitn && t0 >= 0 && !strncmp(p->eff->tex[t0].name, "ef_krool_flash00", 16)) {
            for (int qs = 0; qs < 4; qs++) {
                const f32 sx = (qs & 1) ? -1.0F : 1.0F, sy = (qs & 2) ? -1.0F : 1.0F;
                static const f32 ab[4][2] = { { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 } };
                f32 PQ[4][3], UVQ[4][2];
                for (int q = 0; q < 4; q++) {
                    const f32 lx = sx * ab[q][0] * w * 0.5F, ly = sy * ab[q][1] * h * 0.5F, rx = lx * cr - ly * sr, ry = lx * sr + ly * cr;
                    for (int a = 0; a < 3; a++) PQ[q][a] = ct[a] + R[a] * rx + U[a] * ry;
                    UVQ[q][0] = u0 + ab[q][0] * (u1 - u0), UVQ[q][1] = v1 - ab[q][1] * (v1 - v0);
                }
                uv_quadk(dl, &st, NULL, PQ, UVQ, pr, en);
            }
            continue;
        }
        if (ex_dbg) fprintf(stderr, "uvdraw %s/%s k%u age %u/%u pl %.1f w %.2f h %.2f prim %d %d %d %d env %d %d %d pat %u rz %.2f at %.2f %.2f %.2f inst %d\n", p->eff->h[in->handle].name, m->name, k, in->age, life, (double)pl, (double)w, (double)h, prim[0], prim[1], prim[2], prim[3], env[0], env[1], env[2], pat, (double)rz, (double)pos[0], (double)pos[1], (double)pos[2], (int)(in - u->inst));
        if (mspike && !strcmp(p->eff->h[in->handle].name, "SYS_ATK_SMOKE") && !SM_ENV_ONCE("SM_ULTFX_NOATKFAN")) {   // claim ult.vfx.attack-smoke-fan (round 30c): a fan rising from the foot
            for (int j = 0; j < atk_smoke_fan_count(); j++) {
                float fa, fl, fh;
                if (!atk_smoke_fan_copy(j, (float)in->age, &fa, &fl, &fh)) break;
                const f32 th = -(f32)in->ffx * fa, c2 = cosf(th), s2 = sinf(th);
                f32 PF[4][3];
                for (int q = 0; q < 4; q++) {
                    const f32 lx0 = kx[q] * w * fl * 0.5F + xshift * fl, ly0 = ky[q] * h * fh * 0.5F + h * fh * 0.5F;
                    const f32 lx = lx0 * c2 - ly0 * s2, ly = lx0 * s2 + ly0 * c2, rx = lx * cr - ly * sr, ry = lx * sr + ly * cr;
                    for (int a = 0; a < 3; a++) PF[q][a] = ct[a] + QR[a] * rx + QU[a] * ry;
                }
                uv_quadk(dl, &st, NULL, PF, UV, pr, en);
            }
            continue;
        }
        if (w31dk == 1) {   // the arrowhead's texture is one half (the arrow's axis at its left edge): the two halves hang from the weapon's place, mirrored
            for (int hs = 0; hs < 2; hs++) {
                f32 PH[4][3];
                for (int q = 0; q < 4; q++) {
                    const f32 lx = (kx[q] + 1.0F) * 0.5F * w * (hs ? -1.0F : 1.0F), ly = (ky[q] - 1.0F) * 0.5F * h, rx = lx * cr - ly * sr, ry = lx * sr + ly * cr;
                    for (int a = 0; a < 3; a++) PH[q][a] = ct[a] + QR[a] * rx + QU[a] * ry;
                }
                uv_quadk(dl, &st, NULL, PH, UV, pr, en);
            }
            continue;
        }
        uv_quadk(dl, &st, hitn ? pos : NULL, P, UV, pr, en);
        if (bolt_dx != 0.0F) {   // the bolt's white core: the same streak again, a third as thick, white (the game's is a white line in a magenta glow)
            u8 pw[4][4], ew[4][4];
            for (int q = 0; q < 4; q++) memcpy(pw[q], (const u8[4]){ 255, 235, 250, 255 }, 4), memcpy(ew[q], en[q], 4);
            f32 P2[4][3];   // thin: the quad's extent across the streak shrunk to 0.3
            for (int q = 0; q < 4; q++) {
                f32 dv[3] = { P[q][0] - ct[0], P[q][1] - ct[1], P[q][2] - ct[2] };
                f32 along = dv[0] * R[0] + dv[1] * R[1] + dv[2] * R[2], across = dv[0] * U[0] + dv[1] * U[1] + dv[2] * U[2];
                for (int a = 0; a < 3; a++) P2[q][a] = ct[a] + R[a] * along + U[a] * across * envf("SM_ULTFX_BOLTCORE", 0.3F);
            }
            uv_quadk(dl, &st, NULL, P2, UV, pw, ew);
        }
    }
}

// R = Rz Ry Rx of Euler angles in radians (the effect records' and the locators' order: claim ult.vfx.effect-locator)
static void euler_m3(const f32 r[3], f32 M[3][3])
{
    const f32 cx = cosf(r[0]), sx = sinf(r[0]), cy = cosf(r[1]), sy = sinf(r[1]), cz = cosf(r[2]), sz = sinf(r[2]);
    M[0][0] = cz * cy, M[0][1] = cz * sy * sx - sz * cx, M[0][2] = cz * sy * cx + sz * sx;
    M[1][0] = sz * cy, M[1][1] = sz * sy * sx + cz * cx, M[1][2] = sz * sy * cx - cz * sx;
    M[2][0] = -sy, M[2][1] = cy * sx, M[2][2] = cy * cx;
}

static bool parse_v3(const char *s, f32 v[3])
{
    return s && sscanf(s, "%f,%f,%f", &v[0], &v[1], &v[2]) == 3;
}

// The stage's effect locators: stage/<folder>/normal/effect/effect_locator.xmb lists, per entry, the effect set (effect_name, a handle of the stage's
// package), its place (pos, rot as Euler radians, scale; joint / model empty on Final Destination), an id (the name the stage's code plays it by) and a
// type: the shared stage code plays every type-1 entry when the stage starts, the stage's own code the others (claim ult.vfx.effect-locator;
// research/ultimate/stage_exe.md).
static void load_locators(UltVfx *u, const char *folder)
{
    const UltGame *g = ult_loader();
    if (!g || !g->fs || u->stg_pkg < 0) return;
    char path[160];
    snprintf(path, sizeof path, "stage/%s/normal/effect/effect_locator.xmb", folder);
    u32 n = 0;
    u8 *d = ult_fs_read(g->fs, path, &n);
    UltXmb x;
    if (!d || !ult_xmb_parse(d, n, &x)) {
        if (SM_ENV_ONCE("SM_ULTFX_LOCLOG")) fprintf(stderr, "LOC none: %s\n", path);
        free(d);
        return;
    }
    const UltEff *e = u->pkg[u->stg_pkg].eff;
    if (SM_ENV_ONCE("SM_ULTFX_LOCLOG"))
        for (u32 k = 0; k < e->nh; k++) fprintf(stderr, "LOCH %u %s\n", k, e->h[k].name);
    if (SM_ENV_ONCE("SM_ULTFX_LOCLOG"))
        for (u32 i = 0; i < x.nentry; i++) fprintf(stderr, "LOCRAW %s %s type %s pos %s\n", ult_xmb_get(&x, i, "id") ? ult_xmb_get(&x, i, "id") : "-", ult_xmb_get(&x, i, "effect_name") ? ult_xmb_get(&x, i, "effect_name") : "-", ult_xmb_get(&x, i, "type") ? ult_xmb_get(&x, i, "type") : "-", ult_xmb_get(&x, i, "pos") ? ult_xmb_get(&x, i, "pos") : "-");
    for (u32 i = 0; i < x.nentry && u->nloc < UV_LOCS; i++) {
        const char *en = ult_xmb_get(&x, i, "effect_name"), *id = ult_xmb_get(&x, i, "id"), *ty = ult_xmb_get(&x, i, "type");
        if (!en || !id) continue;
        struct UvLoc *l = &u->loc[u->nloc];
        memset(l, 0, sizeof *l);
        l->handle = -1;
        for (u32 k = 0; k < e->nh; k++)
            if (!strcmp(e->h[k].name, en)) l->handle = (s32)k;
        f32 sc[3] = { 1.0F, 1.0F, 1.0F };
        if (l->handle < 0 || !parse_v3(ult_xmb_get(&x, i, "pos"), l->pos) || !parse_v3(ult_xmb_get(&x, i, "rot"), l->rot)) continue;
        (void)parse_v3(ult_xmb_get(&x, i, "scale"), sc);
        l->scale = sc[0];   // (uniform on every locator seen)
        l->type = ty ? (u8)atoi(ty) : 0;
        snprintf(l->id, sizeof l->id, "%s", id);
        if (SM_ENV_ONCE("SM_ULTFX_LOCLOG"))   // debugging: the stage's locators
            fprintf(stderr, "LOC %s %s type %u pos %.1f %.1f %.1f rot %.2f %.2f %.2f scale %.2f\n", l->id, en, l->type, l->pos[0], l->pos[1], l->pos[2], l->rot[0], l->rot[1], l->rot[2], l->scale);
        u->nloc++;
    }
    ult_xmb_free(&x);
}

// Where a stage's own code plays a locator whose data place is the origin (the place is the code's): one row per place, the first moves the
// locator, the others add copies. Fountain of Dreams' jets (eff_fountainA: the column, eff_FountainB: the spray where it meets the floor) stand under
// its two floating floors at x -48.5 / 48.5 (claim ult.stage.fountain-rest), from the pool's surface (claim ult.stage.fountain-jets)
static const struct { const char *stage, *id; f32 pos[3]; } kLocPlace[] = {
    { "fountain", "eff_fountainA", { -48.5F, 44.0F, 0.0F } }, { "fountain", "eff_fountainA", { 48.5F, 44.0F, 0.0F } },
    { "fountain", "eff_FountainB", { -48.5F, 44.0F, 0.0F } }, { "fountain", "eff_FountainB", { 48.5F, 44.0F, 0.0F } },
};

static void place_locators(UltVfx *u, const char *stage)
{
    const u32 n0 = u->nloc;
    for (u32 q = 0; q < n0; q++) {
        bool first = true;
        const struct UvLoc base = u->loc[q];
        for (u32 r = 0; r < sizeof kLocPlace / sizeof kLocPlace[0]; r++) {
            if (strcmp(kLocPlace[r].stage, stage) || strcmp(kLocPlace[r].id, base.id)) continue;
            struct UvLoc *l = first ? &u->loc[q] : u->nloc < UV_LOCS ? &u->loc[u->nloc++] : NULL;
            if (!l) break;
            *l = base;
            for (int c = 0; c < 3; c++) l->pos[c] = kLocPlace[r].pos[c];
            first = false;
        }
    }
}

// The locators a stage's own code plays for the whole match (not in its data): Final Destination's class plays the swirl at eff_ringaura1 when it
// shows the ring decorations, which a normal match always does (claim ult.stage.exe-ringaura1)
static const char *const kLocAlways[][2] = { { "fd", "eff_ringaura1" }, { "fountain", "eff_fountainA" }, { "fountain", "eff_FountainB" }, { "fountain", "eff_FountainRing" } };

// The age of a locator's effect at match tick t (frames since the stage played it), -1 when it does not stand. `life`: the set's longest emitter life,
// how long a one-shot stays. Type 1 and kLocAlways: from the start. The world cycle's effects (claim ult.stage.exe-world-fx): a world's locator from
// the world's arrival to its stop frame, then its particles live out (*since_stop: frames since the stop, -1 before it); a change's
// (landscape_<w>_to_<v>_effects) once, `timing` frames into the change.
static s32 loc_age(const UltVfx *u, const struct UvLoc *l, s32 t, u32 life, s32 *since_stop)
{
    *since_stop = -1;
    if (l->type == 1) return t;
    for (u32 q = 0; q < sizeof kLocAlways / sizeof kLocAlways[0]; q++)
        if (!strcmp(u->stage_id, kLocAlways[q][0]) && !strcmp(l->id, kLocAlways[q][1])) return t;
    const UltWorldSched *ws = &u->wsched;
    if (!ws->period) return -1;
    const s32 f = ult_world_sched_fold(ws, t);
    for (u32 w = 0; w < ws->nw; w++) {
        if (ws->world_fx[w] && !strcmp(ws->world_fx[w], l->id) && f >= ws->arrive[w] && f < ws->stop[w] + (s32)life) {
            if (f >= ws->stop[w]) *since_stop = f - ws->stop[w];
            return f - ws->arrive[w];
        }
        for (u32 i = 0; i < ws->nchfx[w]; i++) {
            const s32 a = f - ws->change[w] - (s32)ws->chfx[w][i].timing;
            if (!strcmp(ws->chfx[w][i].loc, l->id) && a >= 0 && a < (s32)life) return a;
        }
    }
    return -1;
}

// The stage's own effects (effect/stage/<n>/ef_<n>.eff) at their locators. An emitter sits at the locator's matrix times its own (the record's
// translation 0x770, Euler rotation 0x788, scale 0x7A0; claim ult.vfx.effect-locator): the set matrix the game draws with (vertex constant buffer
// 10 words 16-27; claim ult.vfx.fd-stage-sets) is that product, e.g. Final Destination's swirl at the record's (-29, -1, -46) under an identity
// locator, the four ring sets at their locators under identity emitters.
static void uv_tag(VfxDrawList *dl, UvPkg *p, const UvInst *in, const f32 pos[3], u32 k, const UltEffEmitter *m);
// ULT-BLASTKO (claim ult.vfx.stage-back-first): the stage's sets far behind the play plane (a locator at z under -50 world units: Final Destination's ash swarm at
// z -763, its particles at -800, the far lightning) are drawn before the requests' sets, the rest after, as before. Translucent draws are not depth-sorted: drawn
// last, the ash showed as black specks over the KO blast's opaque white column, which hides it in the game (sp_captain_ko_fs70 406). $SM_ULTFX_STAGELAST=1: all after.
#define UV_STAGE_BACK_Z (-50.0F)
static void stage_ambient(UltVfx *u, const World *w, const VfxView *view, VfxDrawList *dl, int pass)
{
    if (SM_ENV_ONCE("SM_ULTFX_DBG")) fprintf(stderr, "uvstage pkg %d locators %u\n", (int)u->stg_pkg, u->nloc);
    if (u->stg_pkg < 0 || SM_ENV_ONCE("SM_ULTFX_NOSTAGE")) return;
    UvPkg *p = &u->pkg[u->stg_pkg];
    // The sets' colour (claim ult.vfx.fd-set-colour): the stage's colour correction, the same numbers as the stage shaders' scene constant
    // c11[20..22] on every frame of a whole match (vertex constant buffer 10 words 0-2 of the swirl's draws against a backdrop draw's buffer
    // 11: 689 frames, largest difference 0.0000). The stage's draw hands it over (ult_vfx_set_stage_tint). $SM_ULTFX_NOFDTINT: white.
    f32 tint[3] = { 1.0F, 1.0F, 1.0F };
    if (!SM_ENV_ONCE("SM_ULTFX_NOFDTINT")) (void)ult_vfx_stage_tint(tint);
    for (u32 q = 0; q < u->nloc; q++) {
        const struct UvLoc *l = &u->loc[q];
        const UltEffHandle *eh = &p->eff->h[l->handle];
        if (eh->set < 0) continue;
        if (pass >= 0 && (l->pos[2] < UV_STAGE_BACK_Z) != (pass == 0)) continue;
        const UltEffSet *es = &p->eff->set[eh->set];
        u32 life = 0;
        for (u32 k = 0; k < es->count; k++) {
            const u8 *d = p->eff->em[es->first + k].d;
            const u32 lk = rd32(d + 0x808) + rd32(d + 0x8B8);
            if (rd32(d + 0x8B8) <= 600 && lk > life) life = lk;
        }
        s32 since_stop;
        const s32 age = loc_age(u, l, (s32)w->tick, life, &since_stop);
        if (SM_ENV_ONCE("SM_ULTFX_DBG")) fprintf(stderr, "uvloc %s %s type %u age %d life %u pos %.1f %.1f %.1f\n", l->id, eh->name, l->type, age, life, (double)l->pos[0], (double)l->pos[1], (double)l->pos[2]);
        if (age < 0) continue;
        f32 RL[3][3];
        euler_m3(l->rot, RL);
        for (u32 k = 0; k < es->count; k++) {
            const UltEffEmitter *m = &p->eff->em[es->first + k];
            const u8 *d = m->d;
            if (since_stop >= 0 && since_stop >= (s32)(rd32(d + 0x808) + rd32(d + 0x8B8))) continue;   // (an emitter's particles outlive the stop by its life)
            const f32 et[3] = { rdf(d + 0x770), rdf(d + 0x774), rdf(d + 0x778) }, er[3] = { rdf(d + 0x788), rdf(d + 0x78C), rdf(d + 0x790) };
            const f32 esc = rdf(d + 0x7A0) > 0.0F ? rdf(d + 0x7A0) : 1.0F;
            f32 RE[3][3], R[3][3];
            euler_m3(er, RE);
            for (int a = 0; a < 3; a++)
                for (int b = 0; b < 3; b++) R[a][b] = RL[a][0] * RE[0][b] + RL[a][1] * RE[1][b] + RL[a][2] * RE[2][b];
            UvInst in;
            memset(&in, 0, sizeof in);
            in.used = true, in.amb = 1, in.pkg = u->stg_pkg, in.handle = l->handle, in.ent = -1, in.rate = 1.0F, in.alpha = 2.0F;   // (alpha 2: claim ult.vfx.fd-stage-sets)
            in.tint[0] = tint[0], in.tint[1] = tint[1], in.tint[2] = tint[2];
            in.scale = l->scale * esc / 0.91F;   // (draw_mesh sizes a stage mesh by 0.91 x the scale: the record's size x the matrix's scale, in world units)
            in.age = (u32)age;
            in.seed = 0x51A6Eu ^ q * 0x9E3779B1u;
            f32 wp[3];
            for (int a = 0; a < 3; a++) wp[a] = l->pos[a] + l->scale * (RL[a][0] * et[0] + RL[a][1] * et[1] + RL[a][2] * et[2]);
            in.pos = (Vec3){ wp[0], wp[1], wp[2] };
            in.mrot[0] = atan2f(R[2][1], R[2][2]) * 57.29578F, in.mrot[1] = asinf(fmaxf(-1.0F, fminf(1.0F, -R[2][0]))) * 57.29578F, in.mrot[2] = atan2f(R[1][0], R[0][0]) * 57.29578F;
            in.amb_k = l->scale;
            for (int c = 0; c < 3; c++) {
                in.amb_pos[c] = l->pos[c];
                for (int b = 0; b < 3; b++) in.amb_ax[c][b] = RL[b][c];
            }
            const f32 pos[3] = { in.pos.x, in.pos.y, in.pos.z };
            if (dl->tagging) uv_tag(dl, p, &in, pos, k, m);   // (the draw log names a stage emitter as it names a fighter's)
            draw_emitter(u, p, &in, pos, k, m, view, dl);
        }
    }
}

// The asset browser's replay (ult_vfx.h ult_vfx_replay_stage): one handle of the stage's package drawn as stage_ambient draws a standing set, `frame`
// frames after it started, at every locator that names it, or once at the origin when none does. `model` (column-major, may be NULL) moves and scales
// the whole (its translation and its x axis' length).
bool ult_vfx_replay_stage(UltVfx *u, const char *handle, f32 frame, const f32 *model, const VfxView *view, VfxDrawList *dl)
{
    if (!u || u->stg_pkg < 0 || !handle) return false;
    UvPkg *p = &u->pkg[u->stg_pkg];
    s32 h = -1;
    for (u32 k = 0; k < p->eff->nh; k++)
        if (!strcmp(p->eff->h[k].name, handle)) h = (s32)k;
    if (h < 0 || p->eff->h[h].set < 0) return false;
    const UltEffSet *es = &p->eff->set[p->eff->h[h].set];
    const f32 mt[3] = { model ? model[12] : 0.0F, model ? model[13] : 0.0F, model ? model[14] : 0.0F };
    const f32 ms = model ? sqrtf(model[0] * model[0] + model[1] * model[1] + model[2] * model[2]) : 1.0F;
    struct UvLoc origin;
    memset(&origin, 0, sizeof origin);
    origin.handle = h, origin.scale = 1.0F;
    u32 drawn = 0;
    for (u32 q = 0; q <= u->nloc; q++) {
        const struct UvLoc *l = q < u->nloc ? &u->loc[q] : &origin;
        if (l->handle != h || (q == u->nloc && drawn)) continue;
        drawn++;
        f32 RL[3][3];
        euler_m3(l->rot, RL);
        for (u32 k = 0; k < es->count; k++) {
            const UltEffEmitter *m = &p->eff->em[es->first + k];
            const u8 *d = m->d;
            const f32 et[3] = { rdf(d + 0x770), rdf(d + 0x774), rdf(d + 0x778) }, er[3] = { rdf(d + 0x788), rdf(d + 0x78C), rdf(d + 0x790) };
            const f32 esc = rdf(d + 0x7A0) > 0.0F ? rdf(d + 0x7A0) : 1.0F;
            f32 RE[3][3], R[3][3];
            euler_m3(er, RE);
            for (int a = 0; a < 3; a++)
                for (int b = 0; b < 3; b++) R[a][b] = RL[a][0] * RE[0][b] + RL[a][1] * RE[1][b] + RL[a][2] * RE[2][b];
            UvInst in;
            memset(&in, 0, sizeof in);
            in.used = true, in.amb = 1, in.pkg = u->stg_pkg, in.handle = h, in.ent = -1, in.rate = 1.0F, in.alpha = 2.0F;   // (alpha 2: claim ult.vfx.fd-stage-sets)
            in.tint[0] = in.tint[1] = in.tint[2] = 1.0F;
            in.scale = ms * l->scale * esc / 0.91F;
            in.age = frame > 0.0F ? (u32)frame : 0;
            in.seed = 0x51A6Eu ^ q * 0x9E3779B1u;
            f32 wp[3];
            for (int a = 0; a < 3; a++) wp[a] = mt[a] + ms * (l->pos[a] + l->scale * (RL[a][0] * et[0] + RL[a][1] * et[1] + RL[a][2] * et[2]));
            in.pos = (Vec3){ wp[0], wp[1], wp[2] };
            in.mrot[0] = atan2f(R[2][1], R[2][2]) * 57.29578F, in.mrot[1] = asinf(fmaxf(-1.0F, fminf(1.0F, -R[2][0]))) * 57.29578F, in.mrot[2] = atan2f(R[1][0], R[0][0]) * 57.29578F;
            in.amb_k = ms * l->scale;
            for (int c = 0; c < 3; c++) {
                in.amb_pos[c] = mt[c] + ms * l->pos[c];
                for (int b = 0; b < 3; b++) in.amb_ax[c][b] = RL[b][c];
            }
            draw_emitter(u, p, &in, wp, k, m, view, dl);
        }
    }
    return drawn > 0;
}

// The audit's verdict on a resolved effect (ult_audit.h): realised at its first draw with triangles; unrealised when it was placed for draws
// over its life (or 30 of them, a loop) and none drew; each emitter of a drawn set that never drew, by its own name, at the end.
static void aud_end(UltVfx *u, UvInst *in)
{
    if (!g_ult_audit || !in->aud_f) return;
    const UltEff *e = u->pkg[in->pkg].eff;
    const char *hn = e->h[in->handle].name;
    if (!in->aud_drew) {
        if (in->aud_draws >= 2) ult_audit_note(UA_EFFECT, UA_UNREALISED, in->aud_f, in->aud_ctx, hn, ult_hash40(hn), "vfx:draw");
    } else {
        s32 si = in->set;
        for (u32 k = 0; si >= 0 && k < e->set[si].count && k < 32; k++)
            if (!(in->aud_em & (1u << k))) {
                char b[96];
                snprintf(b, sizeof b, "%s/%s", hn, e->em[e->set[si].first + k].name);
                ult_audit_note(UA_EFFECT, UA_UNREALISED, in->aud_f, in->aud_ctx, b, ult_hash40(hn), "vfx:emitter");
            }
    }
    in->aud_f = NULL;
}

static void aud_drawn(UltVfx *u, UvInst *in, bool drew)
{
    if (in->aud_draws < 255) in->aud_draws++;
    if (drew && !in->aud_drew) {
        in->aud_drew = 1;
        const char *hn = u->pkg[in->pkg].eff->h[in->handle].name;
        ult_audit_note(UA_EFFECT, UA_REALISED, in->aud_f, in->aud_ctx, hn, ult_hash40(hn), "vfx:draw");
    }
    if (!in->aud_drew && in->aud_draws >= 30) aud_end(u, in);
}

// The instance's place and axes `back` ages ago (UvInst.hp): false when that age was not drawn or is too far back.
static bool uv_frame_back(const UvInst *in, u32 back, f32 pos[3], f32 ax[3][3], bool *axok)
{
    if (back == 0 || back > in->age || back >= UV_HN) return false;
    const u32 a = in->age - back, hs = a % UV_HN;
    if (!in->hok[hs] || in->hage[hs] != a) return false;
    memcpy(pos, in->hp[hs], sizeof(f32) * 3);
    *axok = in->hok[hs] == 2;
    if (*axok) memcpy(ax, in->hx[hs], sizeof(f32) * 9);
    return true;
}

// PB-U-LAUNCHFX2 (claim ult.vfx.emit-distance): the frame a particle was made in: `back` ages ago, or for an emission by distance (ef < 1) that far along the path
// from the place a further age back (the axes stay the age's own). False when the age was not drawn.
static bool uv_frame_made(const UvInst *in, u32 back, f32 ef, f32 pos[3], f32 ax[3][3], bool *axok)
{
    if (back > in->age || back >= UV_HN) return false;
    const u32 a = in->age - back, hs = a % UV_HN;
    if (!in->hok[hs] || in->hage[hs] != a) return false;
    memcpy(pos, in->hp[hs], sizeof(f32) * 3);
    *axok = in->hok[hs] == 2;
    if (*axok) memcpy(ax, in->hx[hs], sizeof(f32) * 9);
    if (ef < 1.0F && a > 0) {
        const u32 ps = (a - 1) % UV_HN;
        if (in->hok[ps] && in->hage[ps] == a - 1)
            for (int c = 0; c < 3; c++) pos[c] = in->hp[ps][c] + (pos[c] - in->hp[ps][c]) * ef;
    }
    return true;
}

// PB-U-LAUNCHFX2 (claim ult.vfx.emitter-velocity): the instance's velocity (world units a frame) on the age `back` ages ago: its place then less its place a frame
// before. False when either was not drawn.
static bool uv_vel_back(const UvInst *in, u32 back, f32 v[3])
{
    if (back + 1 > in->age || back + 1 >= UV_HN) return false;
    const u32 a = in->age - back, hs = a % UV_HN, ps = (a - 1) % UV_HN;
    if (!in->hok[hs] || in->hage[hs] != a || !in->hok[ps] || in->hage[ps] != a - 1) return false;
    for (int c = 0; c < 3; c++) v[c] = in->hp[hs][c] - in->hp[ps][c];
    return true;
}

// A draw log's name for what the next emitter draws (vfx_draw.h VfxTag; tools/gfxref/fxdrawdiff.py reads the words): the set and emitter, the request's
// age, owner, size and place, the frame's axes when it has them, the record's texture names, and whether the record's particle evaluator draws it.
static void uv_tag(VfxDrawList *dl, UvPkg *p, const UvInst *in, const f32 pos[3], u32 k, const UltEffEmitter *m)
{
    char t[312];
    // (rq: how it was asked: the frame flag (0 none, 1 facing, 2 joint), the flip axis, foot / script / follow / status-code request, each one digit)
    int n = snprintf(t, sizeof t, "set=%s em=%s k=%u pkg=%s age=%u ent=%d art=%d up=%d rq=%u%u%u%u%u%u size=%.4g org=%.4f,%.4f,%.4f", p->eff->h[in->handle].name, m->name, (unsigned)k, p->name,
                     (unsigned)in->age, (int)in->ent, (int)in->art, up_want(p, in, m) ? 1 : 0, (unsigned)in->tfr, (unsigned)in->mir, (unsigned)in->foot, (unsigned)in->scr,
                     (unsigned)in->follow, (unsigned)in->fxreq, (double)in->scale, (double)pos[0], (double)pos[1], (double)pos[2]);
    if (s_ax_ok && n > 0 && n < (int)sizeof t)
        n += snprintf(t + n, sizeof t - (size_t)n, " ax=%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f", (double)s_ax[0][0], (double)s_ax[0][1], (double)s_ax[0][2], (double)s_ax[1][0],
                      (double)s_ax[1][1], (double)s_ax[1][2], (double)s_ax[2][0], (double)s_ax[2][1], (double)s_ax[2][2]);
    if (n > 0 && n < (int)sizeof t && up_want(p, in, m) && rd32(m->d + 0x8C8) == 0xFFFFFFFFu) {   // (rp: the quads one particle is drawn as: a mirrored 2 x repeat is sub-quads)
        const u8 rpt = m->d[0xA54];
        n += snprintf(t + n, sizeof t - (size_t)n, " rp=%u", (unsigned)(((rpt == 1 || rpt == 3) ? 2 : 1) * ((rpt == 2 || rpt == 3) ? 2 : 1)));
    }
    for (u32 j = 0; j < 3 && n > 0 && n < (int)sizeof t; j++) {
        const s32 lt = ult_eff_emitter_tex(p->eff, m, j);
        n += snprintf(t + n, sizeof t - (size_t)n, "%s%s", j ? "," : " tex=", lt >= 0 ? p->eff->tex[lt].name : "-");
    }
    vfx_dl_tag(dl, t);
}

#include "ult_vfx_emodel.inc"

// The shield bubble (PT1221-LOOKS, claim ult.vfx.shield-bubble-game): SYS_SHIELD drawn as the game's own set, sized and coloured as the game's.
// Size: the guard statuses ask SYS_SHIELD at size 0.1 and the bubble grows with the shield: the set is drawn at 0.1 x the shield's radius (game units), which puts its
// rim on the sim's shield sphere (the house's stand-in was drawn there); the radius is kept from the last frame the shield was up, for the dodge's lingering bubble.
// Colour: the guard code (lua2cpp_common 0x194148 .. 0x194204) takes FighterUtil::get_team_color, looks it up in effect.prc's shield_effect_color and hands it to the
// effect (P1 red 1.5 / 0.13 / 0.13, P2 blue, ...; entry 8 is the CPU grey the old milky stand-in was fitted to: the probe's Fox is a CPU). The game's frames
// (Eden, p1_shield 346 / 420: Mario P1) show the whole bubble red, rim and fill, so the colour reaches every emitter of the set, not only the 0x99e = 2 ones.
// SM_ULTFX_OLDBUBBLE=1: the request's own size and no colour (the house's stand-in then draws: vfx_house.c).
static bool ult_vfx_old_bubble(void)
{
    static int on = -1;
    if (on < 0) on = SM_ENV_ONCE("SM_ULTFX_OLDBUBBLE") != NULL;
    return on;
}

static void shield_bubble_prep(UvInst *in, const UvPkg *p, const World *w, f32 unit)
{
    if (!w || in->art || in->ent < 0 || in->ent >= w->nentities || strcmp(p->eff->h[in->handle].name, "SYS_SHIELD")) return;
    const Entity *e = &w->entities[in->ent];
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) return;
    if (e->hit.shield.active && e->hit.shield.radius > 0.0F) in->shr = e->hit.shield.radius;
    if (in->shr > 0.0F) in->scale = unit * 0.1F * in->shr;
    const UltChar *c = ult_char(w, e);
    const s32 port = e->fighter.port, k = port >= 0 && port < 8 ? port : 8;
    const u64 name = 0x13c573a496ull;   // hash40("shield_effect_color")
    for (u32 i = 0; c && i < c->nteamcol; i++)
        if (c->teamcol[i].name == name && c->teamcol[i].n) {
            const u32 kk = (u32)k < c->teamcol[i].n ? (u32)k : c->teamcol[i].n - 1;
            in->tint[0] = c->teamcol[i].rgb[kk][0], in->tint[1] = c->teamcol[i].rgb[kk][1], in->tint[2] = c->teamcol[i].rgb[kk][2];
            in->tenc = 0, in->tpart = 0;
            break;
        }
}

// PT1231 ULT-FXMISC (claim ult.vfx.global-back-ground): a global background effect (EFFECT_GLOBAL_BACK_GROUND_CUT_IN_CENTER_POS: the critical hit's SYS_BG_CRITICALHIT)
// is drawn from the camera, not from its requester. The game's draws of sp_kirby_w39b_hammer_max 531 .. 551 (tools/gfxref/fxdrawdiff.py world rows): its models lie
// on the world plane z = -500 straight ahead of the camera (the set matrix's rotation is the camera's: identity under the cut-in's level camera, its 5 degree tilt
// after), at a constant size on screen: the disc's world radius over the plane's distance is 2.42 at distances 544, 583 and 639 (the disc's world width is 4.8 x the
// plane's distance). Depth tested like the other effects, so the stage and the fighters stand in front of it. Its place, axes (rows: x, y, z in the world) and scale.
static void gbg_place(UvInst *in, f32 unit, const VfxView *view, f32 pos[3], f32 ax[3][3])
{
    const f32 eye[3] = { view->inv_view[0][3], view->inv_view[1][3], view->inv_view[2][3] };
    for (int c = 0; c < 3; c++)
        for (int a = 0; a < 3; a++) ax[c][a] = view->inv_view[a][c];   // (the camera's axes: x right, y up, z toward the camera)
    const f32 fz = -ax[2][2];   // (the view direction's z)
    static f32 zp = 1.0F, kref = 0.0F, off = 0.0F;
    if (kref == 0.0F) zp = envf("SM_ULTFX_GBGZ", -500.0F), kref = envf("SM_ULTFX_GBGK", 101.0F), off = envf("SM_ULTFX_GBGOFF", 100.0F);
    f32 d = fz < -0.05F ? (zp - eye[2]) / fz : 0.0F;
    if (d < 50.0F) d = 50.0F + (eye[2] > zp ? eye[2] - zp : 0.0F);   // (a camera that does not look toward the plane: as far as the plane is behind it)
    in->scale = unit * in->gbg_size * d / kref;
    // (the set's models stand `off` effect units behind its origin (SYS_BG_CRITICALHIT's meshes: 100, x the set's scale; the game's -500 at scale 1 x 5): the origin
    //  is put that far in front of the plane, so the models land on it)
    const f32 d0 = d - off * in->scale;
    for (int a = 0; a < 3; a++) pos[a] = eye[a] - ax[2][a] * d0;
    if (getenv("SM_ULTFX_GBGDBG")) fprintf(stderr, "gbg eye %.1f %.1f %.1f fz %.3f d %.1f scale %.2f\n", (double)eye[0], (double)eye[1], (double)eye[2], (double)fz, (double)d, (double)in->scale);
}

// ULT-INKLING (claim ult.inkling.roller-floor-ink): the Splat Roller's ink on the floor. The game paints the floor it rolls over (the rollerink weapons of
// ult_article_rollerink, one each 7.5 of travel, life 300, and the paint system's stage layer, which is not read): in its frames of sp_inkling_roller_turn
// (350 .. 470) a glossy band of her ink colour lies along the Roller's path, about as deep as the Roller is long, and stays after she has gone. Drawn here
// as one flat splat per ink on the floor line under it (ef_inkling_splash06's shape in alpha, the costume's ink_effect_color), over the stage and under the
// fighters, fading out over its last 30 frames. Before, no floor ink at all ("the roller makes ink on the ground in the game", the playtest of 2026-12-31,
// inkling-fox 1). Sizes, the fade and the texture are by eye; the paint's own shading, gloss and its spread onto the floor's edges are not.
// SM_ULTFX_NOFLOORINK=1: off.
static void floor_ink_draw(UltVfx *u, const World *w, VfxDrawList *dl)
{
    if (!w || SM_ENV_ONCE("SM_ULTFX_NOFLOORINK")) return;
    UvPkg *p = NULL;
    s32 t = -1;
    for (s32 i = 0; i < UV_PKGS && !p; i++)
        if (u->pkg[i].eff && !strcmp(u->pkg[i].name, "inkling")) p = &u->pkg[i];
    if (!p) return;
    for (u32 k = 0; k < p->eff->ntex && t < 0; k++)
        if (!strcmp(p->eff->tex[k].name, "ef_inkling_splash06")) t = (s32)k;
    const u32 tex = tex_of(u, p, t);
    if (!tex) return;
    VfxState st = vfx_state_default();
    st.tex = tex;
    st.blend = VFX_BLEND_ALPHA;
    st.flags = VFX_ZTEST;
    const f32 hx = envf("SM_ULTFX_FLOORINK_X", 8.0F), hz = envf("SM_ULTFX_FLOORINK_Z", 14.0F), lift = envf("SM_ULTFX_FLOORINK_LIFT", 0.08F);
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || e->art.kind != ULT_WK_INKLING_ROLLERINK) continue;
        const UltArticle *a = ult_cart(e);
        if (a->ended || a->life <= 0) continue;
        const s32 o = e->link.owner >= 0 ? (s32)(e->link.owner & 0xFF) : -1;
        const Entity *f = o >= 0 && o < w->nentities ? &w->entities[o] : NULL;
        const s32 port = f && f->kind == SM_KIND_FIGHTER ? f->fighter.port : -1;
        const s32 cs = port >= 0 && port < UV_PORTS ? u->costume[port] : 0;
        f32 c[3] = { 0.758F, 0.116F, 0.04F };   // (costume 0's, when the table was not read)
        if (u->ink_n)
            for (int k = 0; k < 3; k++) c[k] = u->ink[(u32)cs % u->ink_n][k];
        const f32 al = a->life >= 30 ? 1.0F : (f32)a->life / 30.0F;
        u8 pr[4][4], en[4][4];
        for (int q = 0; q < 4; q++) {
            for (int k = 0; k < 3; k++) pr[q][k] = en[q][k] = u8c(powf(c[k] > 0.0F ? c[k] : 0.0F, 1.0F / 2.2F));   // (the table is linear, the draw list's colours encoded)
            pr[q][3] = en[q][3] = u8c(al * envf("SM_ULTFX_FLOORINK_A", 0.95F));
        }
        // (each splat turned by its own serial, so the band's splats don't repeat one picture)
        const f32 th = (f32)((e->link.serial * 2654435761u) >> 24) * (6.2831853F / 256.0F), cth = cosf(th), sth = sinf(th);
        const f32 y = e->posture.pos.y - 1.01F + lift, cx = e->posture.pos.x, cz = e->posture.pos.z;
        const f32 cr[4][2] = { { -1.0F, -1.0F }, { 1.0F, -1.0F }, { 1.0F, 1.0F }, { -1.0F, 1.0F } };
        f32 P[4][3], UV[4][2];
        for (int q = 0; q < 4; q++) {
            const f32 lx = cr[q][0] * cth - cr[q][1] * sth, lz = cr[q][0] * sth + cr[q][1] * cth;
            P[q][0] = cx + lx * hx, P[q][1] = y, P[q][2] = cz + lz * hz;
            UV[q][0] = cr[q][0] * 0.5F + 0.5F, UV[q][1] = cr[q][1] * 0.5F + 0.5F;
        }
        vfx_dl_quad(dl, &st, P, UV, pr, en);
    }
}

static void uv_draw(void *self, const World *w, const VfxView *view, VfxDrawList *dl)
{
    UltVfx *u = self;
    s_dw = w;
    if (!w) s_pup = u->pup;   // (no World: the puppet's, if any)
    static int nolin = -1;
    if (nolin < 0) nolin = SM_ENV_ONCE("SM_ULTFX_NOLIN") != NULL;
    s_dwk = w ? sm_units_to_stage(world_assets(w), SM_GAME_ULTIMATE, w->rules.xg_size) : 1.0F;
    if (SM_ENV_ONCE("SM_ULTFX_DBG") && w) fprintf(stderr, "uvframe tick %llu\n", (unsigned long long)w->tick);
    emodel_frame_begin(u);
    static int stage_last = -1;
    if (stage_last < 0) stage_last = SM_ENV_ONCE("SM_ULTFX_STAGELAST") != NULL;
    if (!stage_last) {
        vfx_dl_tag(dl, "set=_stage em=_stage");
        stage_ambient(u, w, view, dl, 0);   // (the stage's sets far behind the play plane first: claim ult.vfx.stage-back-first)
    }
    vfx_dl_tag(dl, "set=_floorink em=_floorink");
    floor_ink_draw(u, w, dl);   // (the Roller's ink on the floor, claim ult.inkling.roller-floor-ink)
    // PT1221-INKKROOL (claim ult.inkling.gauge-marker-top): Inkling's Splat Bomb marker on her CHARGE_INK gauge is drawn over the gauge's other sets. The game's status
    // code (fn_14910) kills and asks the marker again when it asks INKLING_GAUGE_MAX at a full tank, so the marker is the newest; here is_exist of a kept handle answers
    // false, every set of the gauge is asked again each frame, and the slots' order put the opaque MAX over the marker (the playtest of 2026-12-21, inkling-fox 1-2:
    // no arrow while refilling). The slots are drawn in order with those markers last. SM_ULTFX_MARKERSLOT=1: in slot order
    static u16 ord[UV_INST];
    u32 nord = 0, nmk = 0;
    static int mslot = -1;
    if (mslot < 0) mslot = SM_ENV_ONCE("SM_ULTFX_MARKERSLOT") != NULL;
    for (u32 i = 0; i < UV_INST; i++) {
        const UvInst *in = &u->inst[i];
        if (!mslot && in->used && in->handle >= 0 && !strcmp(u->pkg[in->pkg].eff->h[in->handle].name, "INKLING_GAUGE_MARKER")) continue;
        ord[nord++] = (u16)i;
    }
    for (u32 i = 0; i < UV_INST && nord + nmk < UV_INST; i++) {
        const UvInst *in = &u->inst[i];
        if (!mslot && in->used && in->handle >= 0 && !strcmp(u->pkg[in->pkg].eff->h[in->handle].name, "INKLING_GAUGE_MARKER")) ord[nord + nmk++] = (u16)i;
    }
    for (u32 oi = 0; oi < nord + nmk; oi++) {
        const u32 i = ord[oi];
        UvInst *in = &u->inst[i];
        if (!in->used) continue;
        UvPkg *p = &u->pkg[in->pkg];
        s32 si = in->set;
        if (si < 0 && !in->mdl) continue;
        // (claim ult.vfx.blend-linear: a request's draws blend in linear light as the game's do; the stage's own sets keep the encoded blend they were measured with)
        s_uv_lin = !in->amb && !nolin;
        Vec3 pp;
        if (in->gbg) {   // (PT1231: a global background effect, placed from the camera: gbg_place)
            f32 gp[3];
            gbg_place(in, u->unit, view, gp, s_ax);
            pp = (Vec3){ gp[0], gp[1], gp[2] };
        } else
        if (!inst_place(in, w, &pp)) continue;
        // (PB-U-PTCL2: a weapon made this tick is not in play yet and stands on its owner's place: the game's first draw of FOX_BLASTER_BULLET is a tick later, at the bolt)
        if (in->art && in->follow && in->ent >= 0 && in->ent < w->nentities && w->entities[in->ent].kind == SM_KIND_ARTICLE && w->entities[in->ent].game == SM_GAME_ULTIMATE && ult_cart(&w->entities[in->ent])->pending) continue;
        f32 pos[3] = { pp.x, pp.y, pp.z };
        if (in->gbg) {
            f32 gp[3];
            s_ax_ok = true, gbg_place(in, u->unit, view, gp, s_ax);
        } else
        s_ax_ok = inst_axes(in, w, s_ax);
        if (in->hide || in->hold1) continue;   // (PB-E2-GR: set_visible_kind; hold1: claim ult.vfx.entry-request-late)
        // (PB-U-DRAWDIFF, claim ult.vfx.joint-axes: the status code's too. SYS_DAMAGE_ELEC asked on a hit fighter's hip joint keeps that joint's turned frame in the game's set matrix)
        if (!s_ax_ok && in->saxk && (!in->art || envf("SM_ULTFX_ARTAX", 1.0F) != 0.0F) && (wdir_muzzle(p->eff->h[in->handle].name) || in->setrot || (in->scr || !ult_vfx_swap_axes()))) memcpy(s_ax, in->sax, sizeof s_ax), s_ax_ok = true;   // (round 33a: Wolf's muzzle is placed once, not following; PB-NOTES-D: every script effect placed once keeps the axes it had)
        if (!s_ax_ok && hit_frame(p, in, s_ax)) s_ax_ok = true;   // (R7-U-HITFX, claim ult.vfx.hit-set-frame)
        if (s_ax_ok && !in->art && wdir_muzzle(p->eff->h[in->handle].name)) wdir_muzzle_axes(s_ax), muzzle_muzzle_shift(p->eff->h[in->handle].name, s_ax, pos);   // (round 32d: the barrel tip)
        if (in->mdl) emodel_draw(u, in, pos, view, dl);   // (PB-W-UFX-MODELS: the handle's effect model)
        if (in->rig && !emodel_rig_place(u, in, pos)) continue;   // (PB-W-UFX-MODELS2: a group element on its model joint)
        if (si < 0) continue;
        if (SM_ENV_ONCE("SM_ULTFX_AXDBG")) fprintf(stderr, "uvaxes %s ent %d bone %d ok %d ex %.2f %.2f %.2f ey %.2f %.2f %.2f ez %.2f %.2f %.2f\n", p->eff->h[in->handle].name, in->ent, in->bone, s_ax_ok, (double)s_ax[0][0], (double)s_ax[0][1], (double)s_ax[0][2], (double)s_ax[1][0], (double)s_ax[1][1], (double)s_ax[1][2], (double)s_ax[2][0], (double)s_ax[2][1], (double)s_ax[2][2]);
        // PT1230 (claim ult.vfx.emit-distance-units): an emission by distance counts the instance's travel in world units over its request's size, not
        // in the effect's draw units (x 5): Mario's fireball trail (MARIO_FB_BULLET_L fire1: unit 2, 1.5 world units a frame, life 17) holds 13 particles
        // in the game's draws (sp_mario_neutral 339 .. 366, the draw log's instance counts), 53 counted x 5 (the playtest of 2026-12-30, mario 3).
        // The launch trail's emitters are mostly at their per-frame clamp (0x82C) either way. SM_PTCL_DISTX5=1: as before.
        static int distx5 = -1;
        if (distx5 < 0) distx5 = SM_ENV_ONCE("SM_PTCL_DISTX5") != NULL;
        s_up_wu = distx5 ? u->unit : in->scale > 0.0F ? u->unit / in->scale : 1.0F;
        {   // (claim ult.vfx.particle-follow: this age's frame, for the particles made now)
            const u32 hs = in->age % UV_HN;
            if (in->hok[hs] && in->hage[hs] != in->age) {   // (PB-U-LAUNCHFX2: an age leaving the history keeps its travel in each emitter by distance's base)
                for (u32 k = 0; k < p->eff->set[si].count && k < UV_DEM; k++) {
                    UltVfxEmitDist ed;
                    const u8 *ed_d = p->eff->em[p->eff->set[si].first + k].d;
                    if (ult_vfx_rec_emit_distance(ed_d, &ed)) in->dbase[k] += up_dist_age(&ed, (f32)(s32)rd32(ed_d + 0x7F4), in->hd[hs], in->hage[hs]);
                }
            }
            in->hd[hs] = 0.0F;   // (the travel since the latest earlier age drawn, a few back at most)
            for (u32 b = 1; b <= 4 && b <= in->age; b++) {
                const u32 pb = (in->age - b) % UV_HN;
                if (!in->hok[pb] || in->hage[pb] != in->age - b) continue;
                const f32 dx = pos[0] - in->hp[pb][0], dy = pos[1] - in->hp[pb][1], dz = pos[2] - in->hp[pb][2];
                in->hd[hs] = sqrtf(dx * dx + dy * dy + dz * dz);
                break;
            }
            in->hage[hs] = in->age, in->hok[hs] = s_ax_ok ? 2 : 1;
            memcpy(in->hp[hs], pos, sizeof in->hp[hs]);
            if (s_ax_ok) memcpy(in->hx[hs], s_ax, sizeof in->hx[hs]);
        }
        if (!ult_vfx_old_bubble()) shield_bubble_prep(in, p, w, u->unit);
        const u32 vcommon_nv0 = dl->nv;
        s_up_path = in;
        for (u32 k = 0; k < p->eff->set[si].count; k++) {
            s_up_k = k;
            // (claim ult.vfx.life-rate: preset_lifetime_rate_partial scales the particle lives of the emitters a partial colour reaches, 0x99e = 2)
            s_up_lrate = in->lrate > 0.0F && p->eff->em[p->eff->set[si].first + k].d[0x99e] == 2 && !SM_ENV_ONCE("SM_ULTFX_NOLRATE") ? in->lrate : 1.0F;
            const u32 nv0 = dl->nv;
            const bool axok0 = s_ax_ok;   // (an emitter may lend itself the world's axes: ult.vfx.flat-flare; not the next one)
            if (dl->tagging) uv_tag(dl, p, in, pos, k, &p->eff->em[p->eff->set[si].first + k]);
            {   // PB-U-LAUNCHFX (claim ult.vfx.partial-colour): a partial colour (set_rgb_partial_last) leaves the emitters without 0x99e = 2 their own colours: the
                // flight aura's ring stays white and its sparks blue in the game's frames while its trails and the smoke take the player's colour. SM_ULTFX_TPARTALL=1: all
                const UltEffEmitter *em = &p->eff->em[p->eff->set[si].first + k];
                const f32 t0[3] = { in->tint[0], in->tint[1], in->tint[2] };
                const bool own = in->tpart && em->d[0x99e] != 2 && !SM_ENV_ONCE("SM_ULTFX_TPARTALL");
                if (own) in->tint[0] = in->tint[1] = in->tint[2] = 1.0F;
                draw_emitter(u, p, in, pos, k, em, view, dl);
                if (own) memcpy(in->tint, t0, sizeof t0);
            }
            s_ax_ok = axok0;
            if (g_ult_audit && dl->nv > nv0 && k < 32) in->aud_em |= 1u << k;
        }
        s_up_path = NULL, s_up_lrate = 1.0F;
        vcommon_post(u, p, in, pos, dl, vcommon_nv0);   // (round 31c: the KO blast turns by the request's rotation)
        if (!in->amb && !in->art && !ult_ko_old() && !strcmp(p->eff->h[in->handle].name, "SYS_DEAD")) ko_lines(u, p, in, view, dl);   // (claim ult.vfx.ko-lines)
        if (g_ult_audit && in->aud_f) aud_drawn(u, in, dl->nv > vcommon_nv0);
    }
    s_ax_ok = false;
    vfx_dl_tag(dl, "set=_trail em=_trail");
    pbnd_trail_draw(u, w, dl);   // (PB-NOTES-D: the sword trails)
    vfx_dl_tag(dl, "set=_stage em=_stage");
    stage_ambient(u, w, view, dl, stage_last ? -1 : 1);
}

// A loaded package's textures and data freed, its slot empty (uv_destroy; the asset browser's replay drops one to load another).
static void pkg_free(UltVfx *u, UvPkg *p)
{
    if (!p->eff) return;
    for (u32 t = 0; t < p->eff->ntex; t++)
        if (p->tex[t] && u->gpu.tex_destroy) u->gpu.tex_destroy(u->gpu.user, p->tex[t]);
    for (u32 t = 0; t < p->eff->ntex; t++)
        if (p->raw && p->raw[t] && u->gpu.tex_destroy) u->gpu.tex_destroy(u->gpu.user, p->raw[t]);
    free(p->tex), free(p->tex_state), free(p->grad), free(p->cells), free(p->dis), free(p->quad), free(p->raw), free(p->raw_state), free(p->rec), free(p->rec_state), free(p->pic);
    ult_eff_free(p->eff);
    memset(p, 0, sizeof *p);
}

static void uv_destroy(void *self)
{
    UltVfx *u = self;
    if (s_scr_vfx == u) s_scr_vfx = NULL;
    if (u->white && u->gpu.tex_destroy) u->gpu.tex_destroy(u->gpu.user, u->white);
    free(u->pkr);
    u->pkr = NULL;
    emodel_free_all(u);
    for (s32 i = 0; i < UV_PKGS; i++) pkg_free(u, &u->pkg[i]);
    if (s_pup == u->pup) s_pup = NULL;
    free(u->pup);
    free(u);
}

static u32 uv_live(void *self)
{
    UltVfx *u = self;
    u32 n = 0;
    for (u32 i = 0; i < UV_INST; i++) n += u->inst[i].used;
    return n;
}

u32 ult_vfx_each_live(const UltVfx *u, void (*fn)(void *user, const char *name, s32 ent, u32 age, u32 end, bool follow), void *user)
{
    u32 n = 0;
    for (u32 i = 0; u && i < UV_INST; i++) {
        const UvInst *in = &u->inst[i];
        if (!in->used) continue;
        const UvPkg *p = &u->pkg[in->pkg];
        const char *name = p->eff && in->handle >= 0 ? p->eff->h[in->handle].name : "";
        fn(user, name ? name : "", in->ent, in->age, in->end, in->follow != 0);
        n++;
    }
    return n;
}

// fighter/common/param/effect.prc's ink_effect_color (a list of eight { r, g, b }, one per costume slot): the ink of Inkling's effects (work_colour, claim
// ult.vfx.work-colour). The extracted cache keeps the file under its hash (0x0a6bab3522 = hash40("effect.prc"), as ult_match.c load_common_fx).
static void load_ink_colours(UltVfx *u)
{
    const UltGame *g = ult_loader();
    if (!g || !g->fs) return;
    u32 n = 0;
    u8 *d = ult_fs_read(g->fs, "fighter/common/param/effect.prc", &n);
    if (!d) d = ult_fs_read(g->fs, "fighter/common/param/0x0a6bab3522", &n);
    UltPrc p;
    char err[96];
    if (!d || !ult_prc_parse(d, n, &p, err, sizeof err)) {
        free(d);
        return;
    }
    const UltParam *l = ult_prc_getn(&p.root, "ink_effect_color");
    for (u32 i = 0; l && l->type == ULT_P_LIST && i < l->n && i < 8; i++) {
        const UltParam *c = ult_prc_at(l, i);
        u->ink[i][0] = ult_prc_num(ult_prc_getn(c, "r")), u->ink[i][1] = ult_prc_num(ult_prc_getn(c, "g")), u->ink[i][2] = ult_prc_num(ult_prc_getn(c, "b"));
        u->ink_n = i + 1;
    }
    ult_wmodel_set_ink_colours(u->ink, u->ink_n);   // (a copy for the fighters' ink overlay: models.c)
    ult_prc_free(&p);
    free(d);
}

// PB-W-UFX-SOFT2 (claim ult.vfx.stage-box-fade): the stage's effect box, render/render_param.prc effect_plane_param (flag_, min_x_ .. max_z_; the form's
// folder first, then normal): the game's effect programs read it as the scene constant buffer 14's words 8 .. 14 (minus the centre, minus the half
// extents; Final Destination's (0, 1.95, 3.5) and (-79, -2.05, -21.5) in the captures, its prc -79 .. 79, -4 .. 0.1, -25 .. 18). Off when the flag is
// false (Kalos, Lylat, Unova: what the game binds then is not captured) or the file is missing.
static void load_effect_box(const char *stage)
{
    memset(&s_up_box, 0, sizeof s_up_box);
    const UltGame *g = ult_loader();
    char sbase[40];
    const UltForm form = ult_stage_form(stage, sbase, sizeof sbase);
    const UltStageDef *def = ult_stage_def(sbase);
    if (!g || !g->fs || !def || SM_ENV_ONCE("SM_ULTFX_NOBOX")) return;
    const char *sub[2] = { form == ULT_FORM_BATTLE ? "battle" : form == ULT_FORM_END ? "end" : NULL, "normal" };
    for (int k = 0; k < 2; k++) {
        if (!sub[k]) continue;
        char path[160];
        snprintf(path, sizeof path, "stage/%s/%s/render/render_param.prc", def->folder, sub[k]);
        u32 n = 0;
        u8 *d = ult_fs_read(g->fs, path, &n);
        if (!d) continue;
        UltPrc prc;
        char err[64];
        if (ult_prc_parse(d, n, &prc, err, sizeof err)) {
            const UltParam *b = ult_prc_getn(&prc.root, "effect_plane_param");
            const UltParam *fl = b ? ult_prc_getn(b, "flag_") : NULL;
            static const char *const kKey[6] = { "min_x_", "min_y_", "min_z_", "max_x_", "max_y_", "max_z_" };
            f32 v[6];
            bool ok = b && fl;
            for (int i = 0; ok && i < 6; i++) {
                const UltParam *q = ult_prc_getn(b, kKey[i]);
                if (!q) ok = false;
                else v[i] = ult_prc_num(q);
            }
            if (ok && ult_prc_num(fl) != 0.0F) {
                s_up_box.on = true;
                for (int i = 0; i < 3; i++) s_up_box.c[i] = (v[i] + v[i + 3]) * 0.5F, s_up_box.h[i] = (v[i + 3] - v[i]) * 0.5F;
            }
            ult_prc_free(&prc);
        }
        free(d);
        return;
    }
}

UltVfx *ult_vfx_create(const UltVfxSetup *st, const VfxGpu *gpu)
{
    UltVfx *u = calloc(1, sizeof *u);
    u->gpu = *gpu;
    for (u32 i = 0; i < 32; i++) u->last[i] = -1, u->kept[i][0].inst = u->kept[i][1].inst = -1;
    const char *e = SM_ENV_ONCE("SM_ULTFX_UNIT");
    u->unit = e && atof(e) > 0.0 ? (f32)atof(e) : 5.0F;   // effect units -> world units (claim ult.vfx.unit, measured against the game's frames)
    // (PB-W-UFX-NOISE: the curl field's table; SM_ULTFX_NONOISE=1 leaves both noise fields out, for a before / after)
    s_up_nonoise = SM_ENV_ONCE("SM_ULTFX_NONOISE") != NULL;
    if (!s_up_nonoise) s_up_curl = ult_exefs_curl_table(&s_up_curl_n);
    if (!load_pkg(u, &u->pkg[0], "common")) {
        free(u);
        return NULL;
    }
    u->stg_pkg = -1;
    for (u32 p = 0; p < UV_PORTS; p++) u->costume[p] = st->port_costume[p] >= 0 ? st->port_costume[p] : 0;
    load_ink_colours(u);
    if (st->stage && st->stage[0] && !SM_ENV_ONCE("SM_ULTFX_NOSTAGE")) {
        char sn[40];
        char sbase[40];
        ult_stage_form(st->stage, sbase, sizeof sbase);   // (a form shows its stage's ambient effects: claim ult.stage.form-audio-fx)
        // The effect folder is the stage's own folder (effect/stage/kirby_fountain, poke_stadium2, ...; the earlier table named "yoshi" and
        // "pokemon_stadium2", which do not exist, so only Battlefield and Final Destination loaded theirs). Only the stages whose effects were looked at
        // against the game's frames play theirs; $SM_ULTFX_ALLSTAGES=1 every stage's (research)
        // (a folder name, the asset browser's, loads as it is)
        static const char *const kStageFxOn[] = { "battlefield", "fd", "fountain" };
        const UltStageDef *sdef = ult_stage_def(sbase);
        bool on = SM_ENV_ONCE("SM_ULTFX_ALLSTAGES") != NULL || !sdef || strcmp(sdef->id, sbase);
        for (u32 q = 0; q < sizeof kStageFxOn / sizeof kStageFxOn[0]; q++) on |= sdef && !strcmp(sdef->id, kStageFxOn[q]);
        const char *fo = sdef ? sdef->folder : sbase;
        snprintf(sn, sizeof sn, "stage/%s", fo);
        if (on && load_pkg(u, &u->pkg[UV_PKGS - 1], sn)) u->stg_pkg = UV_PKGS - 1;
        snprintf(u->stage_id, sizeof u->stage_id, "%s", sbase);
        load_locators(u, fo);
        place_locators(u, sbase);
        load_effect_box(st->stage);
        (void)ult_stage_world_sched(sbase, &u->wsched);
    }
    for (u32 i = 0; i < st->nfighters && i + 1 < UV_PKGS - 1; i++) {
        if (pkg_find(u, st->fighters[i]) >= 0) continue;
        for (s32 s = 1; s < UV_PKGS; s++)
            if (!u->pkg[s].eff) {
                load_pkg(u, &u->pkg[s], st->fighters[i]);
                break;
            }
    }
    // A fighter that becomes another in the match brings the other's package (claim ult.vfx.swap-packages): Pyra's and Mythra's moves after a swap ask
    // the partner's sets (ELIGHT_PHOTON_SWORD on Pyra's sword, the fx sweep's eflame sb_air), the Pokemon Trainer's three each other's and the trainer's
    // (PTRAINER_CHANGE_OUT on the swap). Found by the request's fallback over every loaded package; they fill the free slots after the fighters'.
    // SM_ULTFX_NOSWAPPKG=1: the fighters' own only, as before.
    static const char *const kSwap[][4] = { { "eflame", "elight" }, { "elight", "eflame" }, { "pzenigame", "pfushigisou", "plizardon", "ptrainer" },
                                            { "pfushigisou", "pzenigame", "plizardon", "ptrainer" }, { "plizardon", "pzenigame", "pfushigisou", "ptrainer" } };
    for (u32 i = 0; i < st->nfighters && !SM_ENV_ONCE("SM_ULTFX_NOSWAPPKG"); i++)
        for (u32 k = 0; k < sizeof kSwap / sizeof *kSwap; k++) {
            if (!st->fighters[i] || strcmp(st->fighters[i], kSwap[k][0])) continue;
            for (u32 j = 1; j < 4 && kSwap[k][j]; j++) {
                if (pkg_find(u, kSwap[k][j]) >= 0) continue;
                for (s32 s = 1; s < UV_PKGS - 1; s++)   // (the last slot stays the stage's)
                    if (!u->pkg[s].eff) {
                        load_pkg(u, &u->pkg[s], kSwap[k][j]);
                        break;
                    }
            }
        }
    return u;
}

// PT1230b ULT-SEPH (claim ult.vfx.screen-fill): a fill's colour as the factor the layer's models take in the frame (encoded light: models.c multiplies the
// meshes' output by it). FILL_SCREEN_MODEL_COLOR(slot, fade, r, g, b, r2, g2, b2, a, k, layer, ...): the colour (linear, encoded here), plus the second
// colour (every call in the game's scripts leaves it 0), mixed with 1 by `a`: 1 - a + a x (colour)^(1/2.2). Fitted on Gigaflare's charge (EdgeFire3Screen1
// (0.25, 0.2, 0.35), a 0.5: the game's stage top falls to 0.51 / 0.51 / 0.62 of its light, 0.74 / 0.74 / 0.80 encoded, between sp_edge_flare_charge 663 and
// 690 against ours without the fill; the model gives 0.77 / 0.74 / 0.81). `k` raises the colour to its power (tier 4: 1 for Sephiroth and Witch Time; the
// critical hit's 0.6 grey at 2.5 on the stage and 0.8 at 1.8 on the fighters darken the stage to about two thirds and the fighters to 0.87, where the game's
// frames of sp_kirby_w39b_hammer_max 540 .. 548 show a dark stage and Kirby and Fox near their own colours; as a gain the stage would brighten).
static void scr_factor(const struct UvScr *sr, f32 out[3])
{
    const f32 a = sr->v[6] > 0.0F ? (sr->v[6] < 1.0F ? sr->v[6] : 1.0F) : 0.0F, k = sr->v[7] > 0.0F ? sr->v[7] : 1.0F;
    for (int c = 0; c < 3; c++) {
        const f32 t = sr->v[c] + sr->v[3 + c];
        out[c] = 1.0F - a + a * (t > 0.0F ? powf(t, k / 2.2F) : 0.0F);
    }
}

bool ult_vfx_screen(const World *w, UltVfxScreen *out)
{
    memset(out, 0, sizeof *out);
    for (int l = 0; l < 2; l++) out->mul[l][0] = out->mul[l][1] = out->mul[l][2] = 1.0F;
    const UltVfx *u = s_scr_vfx;
    if (!u || !w || SM_ENV_ONCE("SM_ULTFX_NOSCREEN")) return false;
    const u64 now = w->tick ? w->tick - 1 : 0;
    // the entries up to now in the order asked (by tick, then by arrival)
    u32 ord[UV_SCR], n = 0;
    for (u32 k = 0; k < UV_SCR; k++)
        if (u->scr[k].used && u->scr[k].tick <= now) ord[n++] = k;
    for (u32 i = 1; i < n; i++)
        for (u32 j = i; j > 0; j--) {
            const struct UvScr *x = &u->scr[ord[j - 1]], *y = &u->scr[ord[j]];
            if (x->tick < y->tick || (x->tick == y->tick && x->seq < y->seq)) break;
            const u32 t = ord[j - 1];
            ord[j - 1] = ord[j], ord[j] = t;
        }
    // each slot: a fade from the factor it had when the entry came to the entry's target, over the entry's frames (1 a tick per frame; 0 at once)
    struct { f32 from[3], to[3]; u64 t0; u16 fade; u8 layer, on; u64 id; } sl[4];
    memset(sl, 0, sizeof sl);
    bool any = false;
    for (u32 i = 0; i < n; i++) {
        const struct UvScr *sr = &u->scr[ord[i]];
        if (sr->op == SCR_HIDE) {
            out->bg_hide = sr->v[0] > 0.5F;
            continue;
        }
        for (u32 q = 0; q < 4; q++) {
            if (sr->op == SCR_FILL ? q != sr->slot : sr->op == SCR_CANCEL ? q != sr->slot : (!sl[q].on || sl[q].id != sr->id)) continue;
            f32 cur[3] = { 1.0F, 1.0F, 1.0F };
            if (sl[q].on) {
                const f32 k = sl[q].fade ? (f32)(s64)(sr->tick - sl[q].t0 + 1u) / (f32)sl[q].fade : 1.0F;
                for (int c = 0; c < 3; c++) cur[c] = sl[q].from[c] + (sl[q].to[c] - sl[q].from[c]) * (k < 1.0F ? k : 1.0F);
            }
            memcpy(sl[q].from, cur, sizeof cur);
            if (sr->op == SCR_FILL) {
                scr_factor(sr, sl[q].to);
                sl[q].layer = sr->layer, sl[q].id = sr->id;
            } else sl[q].to[0] = sl[q].to[1] = sl[q].to[2] = 1.0F;
            sl[q].t0 = sr->tick, sl[q].fade = sr->fade, sl[q].on = 1;
        }
    }
    for (u32 q = 0; q < 4; q++) {
        if (!sl[q].on) continue;
        const f32 k = sl[q].fade ? (f32)(s64)(now - sl[q].t0 + 1u) / (f32)sl[q].fade : 1.0F;
        for (int c = 0; c < 3; c++) {
            const f32 v = sl[q].from[c] + (sl[q].to[c] - sl[q].from[c]) * (k < 1.0F ? k : 1.0F);
            out->mul[sl[q].layer][c] *= v;
            any |= v != 1.0F;
        }
    }
    out->on = any || out->bg_hide;
    if (SM_ENV_ONCE("SM_ULTFX_SCRDBG")) fprintf(stderr, "screen tick %llu: %u entries, ground %.3f %.3f %.3f char %.3f %.3f %.3f hide %d\n", (unsigned long long)now, n, out->mul[0][0], out->mul[0][1], out->mul[0][2],
                                           out->mul[1][0], out->mul[1][1], out->mul[1][2], (int)out->bg_hide);
    return out->on;
}

VfxGame ult_vfx_game(UltVfx *u)
{
    VfxGame g;
    memset(&g, 0, sizeof g);
    g.self = u;
    g.want = uv_want;
    g.same = uv_same;
    g.spawn = uv_spawn;
    g.cancel = uv_cancel;
    g.step = uv_step;
    g.draw = uv_draw;
    g.overlay = uv_overlay;   // (PB-MISS-AUDIT: the scripts' FLASH / BURN_COLOR)
    g.camera_shake = uv_camera_shake;
    g.camera_motion = uv_camera_motion;   // (PT1230b: Kazuya's motion cameras, ult_vfx_mcam.inc)   // (ULT-BLASTKO: the KO's quake, claim ult.vfx.ko-shake)
    g.destroy = uv_destroy;
    g.live = uv_live;
    return g;
}

UltVfxStats ult_vfx_stats(const UltVfx *u) { return u->st; }

// The asset browser's replay of any package's handle (ult_vfx.h ult_vfx_replay): the package found or loaded into a free slot (else the oldest one this
// entry loaded is dropped; slot 0 is ef_common, the last the stage's), then the handle drawn as a placed-once request of size 1 with no owner, facing
// right, `frame` frames after it: its emitter set and its group's sets (start_extras), each emitter through draw_emitter as uv_draw draws an instance.
bool ult_vfx_replay(UltVfx *u, const char *pkg, const char *handle, f32 frame, const f32 *model, const VfxView *view, VfxDrawList *dl, u32 *end)
{
    if (!u || !pkg || !handle) return false;
    s32 pi = pkg_find(u, pkg);
    if (pi < 0) {
        for (s32 s = 1; s < UV_PKGS - 1 && pi < 0; s++)
            if (!u->pkg[s].eff) pi = s;
        if (pi < 0) {   // (the slots are full: drop the next in turn)
            static u32 turn;
            pi = 1 + (s32)(turn++ % (UV_PKGS - 2));
            pkg_free(u, &u->pkg[pi]);
        }
        if (!load_pkg(u, &u->pkg[pi], pkg)) return false;
    }
    UvPkg *p = &u->pkg[pi];
    s32 h = -1;
    for (u32 k = 0; k < p->eff->nh && h < 0; k++)
        if (!strcmp(p->eff->h[k].name, handle)) h = (s32)k;
    if (h < 0) return false;
    const UltEffHandle *hd = &p->eff->h[h];
    const bool own = strcmp(p->name, "common") != 0 && strncmp(p->name, "stage", 5) != 0;
    const f32 ms = model ? sqrtf(model[0] * model[0] + model[1] * model[1] + model[2] * model[2]) : 1.0F;
    const f32 wp[3] = { model ? model[12] : 0.0F, model ? model[13] : 0.0F, model ? model[14] : 0.0F };
    u32 last = 1;
    bool any = false;
    s_dw = NULL, s_ax_ok = false;
    s_uv_lin = 1;   // (a request's draws blend in linear light: uv_draw's rule for everything but the stage's standing sets)
    for (u32 x = 0; x <= hd->nextra; x++) {
        const s32 si = x ? hd->extra[x - 1] : hd->set;
        if (si < 0 || si >= (s32)p->eff->nset) continue;
        any = true;
        UvInst in;
        memset(&in, 0, sizeof in);
        in.used = true, in.pkg = pi, in.handle = h, in.set = si, in.own = own;
        in.ent = in.hold = in.req_ent = in.rst = -1;
        in.rate = 1.0F, in.alpha = 1.0F, in.scale = u->unit * ms;
        in.tint[0] = in.tint[1] = in.tint[2] = 1.0F;
        in.seed = 0x51A6Eu ^ (u32)x * 0x9E3779B1u;
        in.pos = (Vec3){ wp[0], wp[1], wp[2] };
        in.age = frame > 0.0F ? (u32)frame : 0;
        in.end = set_end(p->eff, si, own);
        if (in.end > last) last = in.end;
        for (u32 k = 0; k < p->eff->set[si].count; k++) draw_emitter(u, p, &in, wp, k, &p->eff->em[p->eff->set[si].first + k], view, dl);
    }
    if (end) *end = last;
    return any;
}

// ---- the puppet (ult_vfx.h ult_vfx_puppet): a posed fighter with no World ---------------------------------------------------------------------------

bool ult_vfx_puppet(UltVfx *u, const UltVfxPuppet *p)
{
    if (!u) return false;
    if (!p) {
        if (u->pup) u->pup->on = 0;
        return true;
    }
    if (!u->pup && !(u->pup = calloc(1, sizeof *u->pup))) return false;
    struct UvPup *q = u->pup;
    if (!q->on || q->kind != p->kind) {   // its package: loaded, or into a free slot (else the next fighter's slot in turn: hovering across the roster)
        q->kind = p->kind, q->pk = -1;
        const char *name = p->kind >= 0 && p->kind < ULT_NKINDS ? kUltKindNames[p->kind] : NULL;
        if (name) q->pk = pkg_find(u, name);
        if (name && q->pk < 0) {
            s32 pi = -1;
            for (s32 s = 1; s < UV_PKGS - 1 && pi < 0; s++)
                if (!u->pkg[s].eff) pi = s;
            if (pi < 0) {
                static u32 turn;
                pi = 1 + (s32)(turn++ % (UV_PKGS - 2));
                for (u32 i = 0; i < UV_INST; i++)
                    if (u->inst[i].used && u->inst[i].pkg == pi) u->inst[i].used = false;
                pkg_free(u, &u->pkg[pi]);
            }
            if (load_pkg(u, &u->pkg[pi], name)) q->pk = pi;
        }
    }
    q->on = 1;
    u->costume[0] = (s8)(p->costume >= 0 && p->costume < 8 ? p->costume : 0);
    q->nbones = p->nbones < UV_PUP_BONES ? p->nbones : UV_PUP_BONES;
    for (u32 b = 0; b < q->nbones; b++) q->hash[b] = p->hash[b], q->bone[b] = p->bone[b];
    for (int k = 0; k < 3; k++) q->origin[k] = p->origin[k];
    return q->pk >= 0;
}

static void pup_emit(void *ctx, const SimEvent *ev)
{
    UltVfx *u = ctx;
    FxInst fi;
    memset(&fi, 0, sizeof fi);
    fi.ev = *ev;
    u->st.spawned++;
    spawn_script(u, &fi, &fi.ev, NULL, 0);   // (as uv_spawn's: the World NULL, the owner the puppet)
}

u32 ult_vfx_puppet_script(UltVfx *u, const Script *sc, f32 lo, f32 hi, u32 crc, u32 nth)
{
    if (!u || !u->pup || !u->pup->on || !sc) return 0;
    s_pup = u->pup;
    // No match fighter behind a puppet: the conditions' fighter is unbound (each one unknown, so its commands run), as before any
    // match. Left bound it pointed into the last match's World, freed by now: the select screen's taunt previews crashed after a match.
    ult_vcond_begin(NULL, NULL);
    enum { MAXC = 1024 };
    UvCmd *cmds = malloc(sizeof *cmds * MAXC);
    if (!cmds) return 0;
    u32 n = crc ? scan_script(sc, -1e9F, 1e9F, cmds, MAXC) : scan_script(sc, lo, hi, cmds, MAXC);
    if (crc) {   // the nth command of that call
        u32 k = 0, at = n;
        for (u32 i = 0; i < n && at == n; i++)
            if (cmds[i].nargs && cmds[i].args[0] == crc && k++ == nth) at = i;
        if (at < n) cmds[0] = cmds[at], n = 1;
        else n = 0;
    }
    Entity e;   // (what emit_script_cmds reads of its fighter: a fighter of this game standing, facing right)
    memset(&e, 0, sizeof e);
    e.kind = SM_KIND_FIGHTER, e.game = SM_GAME_ULTIMATE, e.situation = SM_GROUND, e.posture.facing = 1;
    u32 seq[32];
    memset(seq, 0, sizeof seq);
    emit_script_cmds(u, NULL, pup_emit, u, &e, ULT_VFX_PUPPET, seq, 0, cmds, n, u->pup->pk);
    free(cmds);
    return n;
}

void ult_vfx_puppet_change(UltVfx *u)
{
    if (u && u->pup) u->pup->status++;
}

void ult_vfx_puppet_reset(UltVfx *u)
{
    if (!u) return;
    for (u32 i = 0; i < UV_INST; i++) u->inst[i].used = false;
    memset(u->trail, 0, sizeof u->trail);
    memset(u->col, 0, sizeof u->col);
    for (u32 i = 0; i < 32; i++) u->last[i] = -1, u->kept[i][0].inst = u->kept[i][1].inst = -1;
    u->serial = 0;
    if (u->pup) u->pup->status = 0;
}
