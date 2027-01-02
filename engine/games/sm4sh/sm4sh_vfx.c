// sm4sh_vfx.c — Smash 4's effects over the shared layer (see sm4sh_vfx.h).
#include "sm4sh_vfx.h"
#include "sm_envonce.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_assets.h"
#include "sm4sh_anim.h"
#include "sm4sh_artmodel.h"
#include "sm4sh_efc.h"
#include "sm4sh_fighter.h"
#include "sm4sh_fighters.h"
#include "sm4sh_fs.h"
#include "sm4sh_game.h"
#include "sm4sh_hit.h"
#include "sm4sh_item.h"
#include "sm4sh_model.h"
#include "sm4sh_motion.h"
#include "sm4sh_msc_fx.h"
#include "sm4sh_nud.h"
#include "sm4sh_param.h"
#include "sm4sh_script.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"
#include "sm_sim.h"
#include "vfx_trail.h"

enum { MAX_BANKS = 12, MAX_SCRIPT_FILES = 40, MAX_INST = 256, HIST = 64, MAX_TEX = 1024, MAX_TRAILS = 8, TRAIL_N = 40, MAX_TTEX = 24 };
enum { VERB_PLACE = S4VFX_VERB_PLACE, VERB_FOLLOW = S4VFX_VERB_FOLLOW, VERB_OFF_KIND = S4VFX_VERB_OFF_KIND, VERB_TRAIL = S4VFX_VERB_TRAIL,
       VERB_TRAIL_OFF = S4VFX_VERB_TRAIL_OFF, VERB_OVERLAY = S4VFX_VERB_OVERLAY, VERB_OVERLAY_OFF = S4VFX_VERB_OVERLAY_OFF };
// VERB_OVERLAY's kinds (args[1]): Color_Overlay, Flash_Light_Effect, Change_Overlay, Change_Flash_Light_Color
enum { OV_COLOR, OV_LIGHT, OV_COLOR_TO, OV_LIGHT_TO };
enum { FL_TERMINATE = S4VFX_FL_TERMINATE, FL_JOINT_FRAME = S4VFX_FL_JOINT_FRAME, FL_COLOR = S4VFX_FL_COLOR, FL_NO_STOP = S4VFX_FL_NO_STOP,
       FL_OFF_KILL = S4VFX_FL_OFF_KILL, FL_FLY = 0x100, FL_FLY_AURA = 0x200,
       FL_ENT_LIFE = 0x400, FL_ART_LIFE = 0x800, FL_TIMED = 0x1000, FL_DETACH_END = 0x2000,
       FL_ART_ON = 0x4000, FL_GAUGE = 0x8000, FL_TILL_LAND = 0x40000, FL_ART_SCALE = 0x80000, FL_REQ_SCALE = 0x100000 };   // (FL_REQ_SCALE: a weapon code request's size times its weapon's scale as it is asked: Corrin's ball)   // (both past S4VFX_FL_COLOR0 / _TINT, 0x10000 / 0x20000, and carried in the event's args[0]: S4VFX_A0_TILL_LAND / _ART_SCALE)   // (FL_ART_SCALE: sized by its weapon's scale each tick, Greninja's Water Shuriken)   // (FL_TILL_LAND: ends as its fighter lands, once it was in the air: R.O.B.'s jets)   // (FL_GAUGE: Cloud's Limit gauge, its frame the gauge's value: code_request)   // (FL_ART_ON: ends at once with Shulk's Monado Art, sm4sh_monado.c)   // (FL_DETACH_END: its weapon's end lets it
                                                 // go to play out, as the weapon's MSC detaches it, instead of the removal's kill)   // (FL_ART_LIFE: ends at once when its fighter's last article is
                                                 // gone, once it had one; FL_TIMED: ends at once kFighterCode's life on)   // (FL_FLY: the code's tumble smoke, which stops emitting as its fighter's launch slows; FL_FLY_AURA the
                                                 // flyroll aura, ended at a faster speed; FL_ENT_LIFE: its model runs again
                                                 // while its weapon lives, Fox's blaster bullet)
#define PUPPET_ENT 0   // the puppet's requests' entity (no World: sm4sh_vfx_puppet)
#define COMMON_BANK 0x0100u
#define S4_SHIELD_K 0.1F   // PtcCommonShield's size per unit of shield radius (shield_step)
#define S4VFX_STAGE_SEQ0 0x3000u   // the stage's ambient locators (one seq each)
#define S4VFX_SEQ0 0x2000u   // this adapter's per-entity seqs (the sim's are small, the house's start at 0x4000)

// The common effects the game's code asks for by itself (their entries of effect/common's table: sm4sh_efc.h).
enum {
    FX_HIT_NORMAL = 0x00, FX_HIT_NORMAL_SHOCK = 0x01, FX_HIT_FIRE = 0x02, FX_HIT_ELEC = 0x03, FX_HIT_CUT = 0x04, FX_HIT_CUT_SHOCK = 0x05,
    FX_SHIELD = 0x13, FX_SHIELD_DAMAGE = 0x15, FX_GUARD_MARK = 0x1F, FX_DEAD = 0x16, FX_FLYROLL_SMOKE = 0x0B, FX_JUMP_SMOKE = 0x1A, FX_JUMP_AERIAL = 0x1D, FX_HIT_ICE = 0x3E, FX_HIT_ICE_SHOCK = 0x3F, FX_HIT_COIN = 0x56,
    FX_DEAD_FLASH = 0x69, FX_HIT_NORMAL_S = 0x88, FX_HIT_FIRE_S = 0x89, FX_HIT_ELEC_S = 0x8A, FX_HIT_ICE_S = 0x8B, FX_HIT_STING = 0xA0,
    FX_HIT_MAGIC = 0xAC, FX_HIT_MAGIC_S = 0xAD, FX_SCORE_AURA = 0xC0, FX_REBIRTH_PLATE = 0x61, FX_FLYROLL_AURA = 0x94, FX_FLYROLL_AURA01 = 0x95, FX_HIT_SWEAT = 0x93,
    FX_MERIKOMI = 0x44,
};
// The hit's sweat (claim sm4sh.fx.hit-sweat): one eligible hit in S4_SWEAT_ONE_IN; the observer's verb for an eligible hit (a chance)
enum { S4_SWEAT_ONE_IN = 5, S4VFX_VERB_CHANCE = 99 };
// A Smash 4 hitbox's element (its ATTACK argument 12, Hitbox.element) as the house's HIT event carries it (args[7]; args[8] = S4_HIT_NATIVE)
#define S4_HIT_NATIVE 0x53344E00u
enum { S4EL_NORMAL = 0, S4EL_CUT = 2, S4EL_ELEC = 3, S4EL_ICE = 4, S4EL_FIRE = 5, S4EL_COIN = 6, S4EL_DARK = 19, S4EL_AURA = 21, S4EL_STING = 25,
       S4EL_MAGIC = 26 };

typedef struct Bank {
    char name[24];           // "" the common bank, else the fighter's folder
    char dir[96];            // its folder ("effect/common"): the entries' models are under <dir>/model/
    S4Eft *eft;
    u8 *efc_bytes;
    Sm4shEfc efc;
} Bank;

typedef struct ScriptFile {
    char path[112];
    u8 *bytes;
    Sm4shAcmdFile f;
    u32 nscripts;
    u32 *hash;
    const Script **script;   // translated on first use (NULL: not yet; a file's missing script stays NULL)
    u8 *tried;
} ScriptFile;

typedef struct TexSlot { const S4Eft *bank; u32 key, handle; } TexSlot;

typedef struct FxLive {
    u32 handle;              // the particle system's instance, 0 free
    s32 ent;
    s32 joint;
    u32 id, flags;
    s32 motion;              // the entity's motion when it started (a follow effect that ends with it)
    s32 status;              // a fighter's status when it started (a Terminate follow effect ends with it)
    u32 serial;              // an article's spawn serial: a different one on the slot is another article (this one is gone)
    Mat43 local;             // offset x rotation x size, in the joint's frame
    bool follow, fading;
    bool left;               // its fighter faced left when it started (a billboard carrier's side, carrier_matrix)
    s32 stage;               // a stage locator's index + 1 (ent -1): placed by the stage's joint, not an entity's
    u32 ev_tick, ev_seq, ev_kind;   // the event that started it (sm4sh_vfx_live)
    // the entry's model (FxModel), played beside its emitter set or alone: model index + 1 (0: none), its uploaded copy in the model's
    // pool (-1: none, headless), its frame, and where it stands (the set's matrix)
    u16 model;
    s16 pool;
    u32 mframe;
    Mat43 mtx;
    u16 next;                // another instance the same event started (index + 1; 0: none): a hit's second set, cancelled with it
    bool world;              // a house event's, placed at a world point (start_at): its model runs through the owner's hitlag
    u8 kill_in;              // a fading set ended at once this many steps on (0: none): the flyroll aura's particles
    f32 rate, racc;          // its model's speed (0: 1) and the frames owed
    bool smooth;             // (S4CODE_FL_SPAN) its model shows the frames owed too: Witch Time's clock hand turning at a third of a frame a tick
    bool front;              // ... and is drawn pulled toward the camera (VfxView.model_zbias): the clock shows over its fighter's body
    u32 code_h;              // a status code request's: the handle its native answered (sm4sh_msc_fx.h), 0 none
    f32 cpos[3], crot[3], csize;   // and its offset, rotation (degrees) and size, which the handle's setters change
    bool art_seen;           // (FL_ART_LIFE) its fighter has had an article since it began
    bool air_seen;           // (FL_TILL_LAND) its fighter has been in the air since it began
    bool world_axes;         // (S4CODE_FL_WORLD_AXES) on its joint's place with the world's axes: Witch Time's clock stands upright
    bool face_on;            // (face_on_set) its offset on the joint's axes, its own axes the world's: Pac-Man's fruit ring
    bool tinted;             // (S4VFX_FL_TINT) its model's colour times `tint` (a last stage on each of its draws: model_pose)
    f32 tint[3];
} FxLive;

// An effect table entry's model folder (claim sm4sh.fx.model): loaded on first use, its CPU side kept (the poses and material tracks), one
// GPU upload per instance alive at once (each instance's materials move on its own frame: VfxGpu.model_part_material), reused.
enum { MAX_MODELS = 128, MODEL_POOL = 12 };
typedef struct FxModel {
    char dir[128];           // "<bank folder>/model/<name>"
    bool ok;
    Sm4shStageModel sm;
    u32 frames;              // its life in frames (sm4sh_effect_model_import's eff_frames; at least 1)
    bool loops;
    s16 *draw_part;          // [sm.rm.nd] each draw's part
    bool oriented;           // kModelOrient: the model is laid out turned from the effect's frame
    Mat43 orient;
    u32 skip;                // (and its parts left out)
    s32 carrier;             // the "dummy" part whose bone carries the entry's emitter set (claim sm4sh.fx.model-carrier); -1 none
    bool carrier_bb;         // the carrier hangs under a y-axis billboard bone ("..._BILLBOARDYAXIS..."): the set turns about y to face the eye
    Mat43 carrier_turn[2];   // (and the rest turn of the bones below that billboard down to the dummy's, for an owner facing right [0] and
                             // left [1]: the dummy under the "R_" billboard and the one under the "L_": claim sm4sh.fx.carrier-billboard)
    bool world_axes;         // (or drawn on the world's axes at the frame's place and size)
    void *gpu[MODEL_POOL];
    bool busy[MODEL_POOL];
    bool tinted[MODEL_POOL];   // the copy's materials were last set by a tinted instance (model_pose sets them all back for the next)
} FxModel;

// One of the stage's ambient emitter sets (sm4sh_vfx.h): where it stands and how often it starts.
typedef struct StageFx {
    s32 set;                 // the stage bank's emitter set
    f32 pos[3], rot_deg[3], size;
    Sm4shStageJoint *joint;  // NULL: a fixed place in the stage's world
    u32 period;              // ticks between starts; 0: endless, started once
    char name[64];
} StageFx;

// A sword trail (Sword_Glow ... Terminate_Sword_Glow; claims sm4sh.fx.trail, sm4sh.fx.trail-arc): the blade's two points sampled each tick its
// fighter's motion advances, newest first, each stamped with its motion time; drawn as a ribbon bent on the arcs between them.
typedef struct Trail {
    bool on;
    u8 n, len;                   // the samples held; len: the command's `frames` (the ribbon spans len - 1 motion frames)
    u8 fade_n, fade_k;           // a terminate's frames (0: drawing) and the ticks since it
    bool frozen;                 // ended by a motion change: no more samples
    s32 ent, motion;
    f32 frame;                   // the motion frame of the newest sample (no new sample while it stands)
    f32 clock;                   // the trail's motion time (the newest sample's stamp)
    s32 b1, b2;
    f32 o1[3], o2[3];
    u32 tex[2];
    u32 glint;                   // its glint's effect id (0: none), ended with it
    VfxTrailPt s[TRAIL_N];
    f32 at[TRAIL_N];             // each sample's stamp
} Trail;
typedef struct TrailTex { u32 id; u32 handle; char fighter[24]; } TrailTex;

// A fighter's colour overlay (Color_Overlay / Change_Overlay) or flash light (Flash_Light_Effect / Change_Flash_Light_Color): claim sm4sh.fx.overlay.
typedef struct Overlay {
    bool on;
    s32 motion;              // ends with the motion it was set in
    u32 age, frames;         // display frames since the (last) change, the change's length (0: at once)
    f32 from[4], to[4];      // rgba 0..1
    f32 src[2];              // the light's source direction (x along the facing, y up)
} Overlay;

// A held prop article's rig (sm4sh_match.c kPropArticles: the sim makes no entity for it): its skeleton and animations, posed as the
// app draws it (models.c sm4sh_draw_props: its animation for the owner's motion at the owner's frame, its joint `attach` on the owner's
// `hand`), so an effect on its joints (2000 + k) follows it. The table repeats models.c's kSm4shPropHold rows the effects need.
// (attach NULL: the prop's animations are laid out in the owner's model space and go on his `hand` joint as a whole, as the app draws a prop
// with no hold row (models.c kSm4shPropHold); `scripts`: the prop's own effect scripts run by the generic derive, the article's motion
// for the owner's (prop_scripts); the Jet Hammer's are prop_derive's)
static const struct { const char *fighter, *article, *hand, *attach; bool scripts; } kPropRig[] = {
    { "dedede", "jethammer", "RHaveN", "HaveN", false },
    // Zero Suit Samus's Plasma Whip (neutral air, side special, the taunt ...): its effect.bin asks the whip's trails on its joints 2001 ..
    // 2005 (claim sm4sh.fx.prop-scripts)
    { "szerosuit", "whip", "TransN", NULL, true },
    // Bowser Jr.'s Clown Kart (side special): its effect.bin keys on his motions (the kart's motion.mtable copies his rows) and asks the
    // wheels' dust and the sparks on its joints (2022 ...: fx_sp_koopajr_s_dash 398 .. 531, 032E000B every 7 ticks on 2022); claim sm4sh.koopajr.kart-sound
    { "koopajr", "kart", "TransN", NULL, true },
    // Mario's F.L.U.D.D. (models.c's hold row): its effect.bin asks the nozzle's spray on its joint 2004 as his SpecialLwShoot begins (0x03030006,
    // 3.2 along it, turned 90, size 1.25: sp_mario_lw_shoot 530; R2-S4-ARTICLES)
    { "mario", "pump", "HipN", "HaveN", true },
    // Rosalina's Gravitational Pull pointer (article 1): its effect.bin asks PtcRosettaStarcaptureLine on its joint 2000, its one bone PointerN,
    // which its motion (SpecialLwPointer1 ..) swings around her in her model's space (0x0327001C, follow, sp_rosetta_lw 380 .. 428; the
    // 2026-12-28 playtest, Rosalina's note 3: no trail of the wand; claim sm4sh.fx.pointer)
    { "rosetta", "pointer", "TransN", NULL, true },
};
enum { MAX_PROPS = 6, PROP_JOINTS = 32 };
typedef struct PropRig {
    char fighter[24], article[24];
    bool ok;
    Sm4shArticleMotions am;
    s32 attach, hand;            // the prop's bone on the hand; the owner's hand bone (its VBN index)
    s16 joint[PROP_JOINTS];      // joint 2000 + k -> the prop's bone (its model.jtb: k 1.. is entry k - 1), -1 none
    s32 article_bit;             // the owner's article number (Sm4shExt.mw.articles)
    bool scripts;                // kPropRig.scripts
} PropRig;

// An entrance weapon's rig (Sm4shWeaponDef.prop 2: Fox's Arwing, the barrels, the Blue Falcon ...): its skeleton and EntryL / EntryR animation
// posed at its entrance frame on its root as the app draws it (models.c article_root, the clip held at its last frame), so an effect its own
// script asks on its joints 2000 + k rides it (the Arwing's burner PtcFoxEntry on 2002; claim sm4sh.entry.weapon-joints). Loaded on first use.
enum { MAX_ENTRY_RIGS = 8 };
typedef struct EntryRig {
    char fighter[24], weapon[24];
    bool ok;
    Sm4shArticleMotions am;
    s16 joint[32];               // joint 2000 + k -> the weapon's bone (its model.jtb), -1 none
} EntryRig;

typedef struct Hist {
    u64 tick;
    bool valid;
    s32 motion[SM_MAX_ENTITIES];
    f32 frame[SM_MAX_ENTITIES];
    s32 status[SM_MAX_ENTITIES];   // a fighter's status (-1: not a fighter)
    u8 stopped[SM_MAX_ENTITIES];   // a fighter stopped in hitlag
    u32 dmg_hash[SM_MAX_ENTITIES]; // the common element damage script the game's code runs on it (0: none) and the tick it began
    u64 dmg_t0[SM_MAX_ENTITIES];
    u8 kind[SM_MAX_ENTITIES];
    f32 sclock[SM_MAX_ENTITIES];   // a fighter's effect script clock: the motion's frames since it began, on through its loops (script_loops);
                                   // an item's: 1 when its motion's frame-0 commands were held back a tick (item_clock_lag)
    s8 hit_by[SM_MAX_ENTITIES];    // the fighter last credited with damage on it (-1 none): the score aura's (claim sm4sh.fx.score-aura)
    u64 fly_t0[SM_MAX_ENTITIES];   // a fighter's last launch into DamageFly (the tick its flyroll smoke was asked; 0: none)
    u64 fly_in[SM_MAX_ENTITIES];   // the tick its DamageFly status began
    u64 ice_out[SM_MAX_ENTITIES];  // the tick it broke out of Ice (0: none since)
    u64 born[SM_MAX_ENTITIES];     // a weapon's first tick (its code's requests by age, kWeaponCode); a fighter's held prop's (prop_scripts)
    f32 prop_f0[SM_MAX_ENTITIES];  // a fighter's motion frame as its held prop came out (the prop's clock: the frame since)
    u8 prop_seq[SM_MAX_ENTITIES];  // Mario's pump: its motion's count (Sm4shMscWork.pump_mseq) as its script began (pump_scripts)
    f32 prop_clock[SM_MAX_ENTITIES]; // a held prop's effect script clock: its frames since the motion began, on through the motion's loops
    f32 pos[SM_MAX_ENTITIES][3];   // where each entity stood (a weapon's tail points: joint_at's 10000 + k)
} Hist;

// Smash 4's camera quake (claim sm4sh.camera.quake): the QUAKE(kind) of the game, effect and expression scripts plays the curve of
// motion/camera/quake_camera/<s_loop | s | m | l | xl | pow_block>/camera_motion.omo (its camera_<name> bone's x and y) on the camera.
#define S4_QUAKE_KINDS 8
#define S4_QUAKE_FRAMES 64
typedef struct S4Quake {
    bool tried;
    u32 nfr[S4_QUAKE_KINDS];
    f32 xy[S4_QUAKE_KINDS][S4_QUAKE_FRAMES][2];
    u32 kind;                // the one playing (0 none)
    s64 tick;                // the derive tick of its request
} S4Quake;

struct Sm4shVfx {
    struct Sm4shFs *fs;
    f32 eye[3];      // the camera's eye of the last frame drawn (s4_draw), for the sets carried by a billboard bone (carrier_matrix)
    bool has_eye;
    S4Quake quake;
    s64 tick_off;    // the derive's tick less the World's (sm4sh_vfx_derive): a slot's event tick is the former, the step reads the latter. The app's
                     // effect clock (its steps since the match's load) runs ahead of a fed or resumed World's tick: Duck Hunt's reticles, aged by
                     // the World's tick, lived 31 ticks over their 6 in the app (the 2026-12-28 playtest's "crosshair lingers")
    u32 cpu_ports;   // bit p: port p is a CPU player (Sm4shVfxSetup.cpu_ports, sm4sh_vfx_set_players): its effects in the player's colour are grey, its shield bubble untinted
    s8 costume[8];   // each port's costume slot (Sm4shVfxSetup.port_costume)
    s32 bank_kind;   // >= 0 while a code request flagged S4CODE_FL_BANK_ID starts: the fighter kind whose bank its id names (bank_of)
    bool req_world_axes;   // while a code request flagged S4CODE_FL_WORLD_AXES starts
    u64 last_tick;   // the last tick sm4sh_vfx_derive recorded (hist[last_tick % HIST])
    VfxGpu gpu;
    Bank bank[MAX_BANKS];
    u32 nbanks;
    ScriptFile sf[MAX_SCRIPT_FILES];
    u32 nsf;
    u8 *common_script_bytes;
    Sm4shAcmdFile common_script;
    bool have_common_script;
    S4Ptcl *ptcl;
    FxLive live[MAX_INST];
    u32 shield_h[SM_MAX_ENTITIES];   // each fighter's shield bubble set (shield_step), 0: none
    TexSlot tex[MAX_TEX];
    u32 ntex;
    Hist *hist;
    Sm4shVfxStats stats;
    FILE *log;
    u32 h_jump[4], h_jump_aerial[2];
    u32 h_catch;                 // the common file's effect_catch (claim sm4sh.fx.catch)
    u32 h_dmg[4][4];             // the common file's element damage scripts: [fire, elec, aura, darkness][2, 4, 8, 12 rounds] (claim sm4sh.fx.damage-element)
    bool dmg_found;
    Sm4shVfxSink sink, observe;
    void *sink_user, *observe_user;
    VfxDrawList scratch;     // sm4sh_vfx_live's draws
    // the match's stage (ambient sets)
    char stage[48];
    Bank sbank;
    u8 *sloc_bytes;
    StageFx *sfx;
    u32 nsfx;
    bool st_started;
    u64 st_t0;               // the session tick the first request was made at: every start is counted from it
    Trail trail[MAX_TRAILS];
    Overlay ov[SM_MAX_ENTITIES][2];
    TrailTex ttex[MAX_TTEX];
    u32 nttex;
    FxModel *mdl;            // [MAX_MODELS], allocated on the first model
    u32 nmdl;
    PropRig prop[MAX_PROPS];   // the held props' rigs (loaded on their first effect)
    u32 nprop;
    EntryRig erig[MAX_ENTRY_RIGS];   // the entrance weapons' rigs (entry_joint)
    u32 nerig;
    // the puppet (sm4sh_vfx_puppet): a posed body with no World
    struct {
        bool on;
        char fighter[24];
        Mat43 *bone;
        u32 nbones, cap;
        s16 jstd[SM4SH_JOINT_STD], jextra[SM4SH_JOINT_EXTRA];   // joint number -> the puppet's bone, -1 none
        u32 njextra;
        const void *names;   // the bone names the joint map was made for
        Mat43 root;          // the match's frame of the model facing right (sm4sh_pose_root), its fighter_param size in it
        s32 motion;          // counts the changes: a Terminate effect / a trail ends when it moves on
        u32 tick, seq;       // frames since the reset, requests this frame (the requests' seeds)
    } pup;
};

static f32 fbits(u32 v) { f32 f; memcpy(&f, &v, 4); return f; }
static u32 ubits(f32 f) { u32 v; memcpy(&v, &f, 4); return v; }

// --- data -----------------------------------------------------------------------------------------------------------------
typedef struct FindCtx { const char *ext; char out[160]; } FindCtx;
static void find_cb(const char *path, u32 size, u32 flags, void *user)
{
    FindCtx *c = user;
    (void)size, (void)flags;
    size_t n = strlen(path), e = strlen(c->ext);
    if (!c->out[0] && n > e && !strcmp(path + n - e, c->ext)) snprintf(c->out, sizeof c->out, "%s", path);
}
// The one file with extension `ext` right under `dir` (the banks' names carry a version: common.010d0000.ptcl).
static bool find_file(struct Sm4shFs *fs, const char *dir, const char *stem, const char *ext, char *out, size_t n)
{
    char prefix[160];
    snprintf(prefix, sizeof prefix, "%s/%s.", dir, stem);
    FindCtx c = { ext, "" };
    sm4sh_fs_walk_prefix(fs, prefix, find_cb, &c);
    if (!c.out[0]) return false;
    snprintf(out, n, "%s", c.out);
    return true;
}

// The bank `stem`.*.ptcl / .efc under `dir` into *b.
static bool bank_open(Sm4shVfx *v, Bank *b, const char *dir, const char *stem)
{
    char path[160];
    u32 n = 0;
    if (find_file(v->fs, dir, stem, ".ptcl", path, sizeof path)) {
        u8 *d = sm4sh_fs_read(v->fs, path, &n);
        b->eft = d ? s4eft_open(d, n) : NULL;
    }
    if (b->eft && find_file(v->fs, dir, stem, ".efc", path, sizeof path)) {
        b->efc_bytes = sm4sh_fs_read(v->fs, path, &n);
        if (!b->efc_bytes || !sm4sh_efc_parse(b->efc_bytes, n, &b->efc)) {
            s4eft_close(b->eft);
            b->eft = NULL;
        }
    }
    return b->eft != NULL;
}

static Bank *bank_load(Sm4shVfx *v, const char *name)
{
    for (u32 i = 0; i < v->nbanks; i++)
        if (!strcmp(v->bank[i].name, name)) return v->bank[i].eft ? &v->bank[i] : NULL;
    if (v->nbanks == MAX_BANKS) return NULL;
    Bank *b = &v->bank[v->nbanks++];
    memset(b, 0, sizeof *b);
    snprintf(b->name, sizeof b->name, "%s", name);
    char dir[96];
    if (name[0]) snprintf(dir, sizeof dir, "fighter/%s/effect/%s", name, name);
    else snprintf(dir, sizeof dir, "effect/common");
    snprintf(b->dir, sizeof b->dir, "%s", dir);
    return bank_open(v, b, dir, name[0] ? name : "common") ? b : NULL;
}

static ScriptFile *script_file(Sm4shVfx *v, const char *path)
{
    for (u32 i = 0; i < v->nsf; i++)
        if (!strcmp(v->sf[i].path, path)) return v->sf[i].bytes ? &v->sf[i] : NULL;
    if (v->nsf == MAX_SCRIPT_FILES) return NULL;
    ScriptFile *s = &v->sf[v->nsf++];
    memset(s, 0, sizeof *s);
    snprintf(s->path, sizeof s->path, "%s", path);
    u32 n = 0;
    s->bytes = sm4sh_fs_read(v->fs, path, &n);
    if (s->bytes && !sm4sh_acmd_open(s->bytes, n, &s->f)) {
        free(s->bytes);
        s->bytes = NULL;
    }
    if (!s->bytes) return NULL;
    s->nscripts = s->f.nscripts;
    s->hash = calloc(s->nscripts ? s->nscripts : 1, sizeof *s->hash);
    s->script = calloc(s->nscripts ? s->nscripts : 1, sizeof *s->script);
    s->tried = calloc(s->nscripts ? s->nscripts : 1, 1);
    for (u32 i = 0; i < s->nscripts; i++) s->hash[i] = sm4sh_acmd_hash_at(&s->f, i);
    return s;
}

static const Script *script_get(Sm4shVfx *v, ScriptFile *s, u32 hash)
{
    for (u32 i = 0; s && i < s->nscripts; i++) {
        if (s->hash[i] != hash) continue;
        if (!s->tried[i]) {
            Sm4shScriptDiag diag;
            memset(&diag, 0, sizeof diag);
            s->script[i] = sm4sh_script_translate(&s->f, v->have_common_script ? &v->common_script : NULL, hash, "effect", &diag);
            s->tried[i] = 1;
        }
        return s->script[i];
    }
    return NULL;
}

// --- the scripts' commands ---------------------------------------------------------------------------------------------------
typedef Sm4shVfxCmd Cmd;   // (sm4sh_vfx.h)

// One command as a request (false: not an effect request this adapter plays). `a` = the SOP_GAME args: class, opcode, target, params.
// A trail command's glint (Sword_Glow's 13th argument on, Sword_Trace's 12th: effect, joint, x, y, z, rx, ry, rz, size): an effect the
// trail plays on that joint while it lasts, the blade's flare (Marth's EffMarthSwordFlare, entry 0 of his bank, on joint 1002; Shield
// Breaker's EffMarthShieldBreak, entry 1). The game's FX sweep starts it on the trail's tick, owned by the trail (owner 0x0101C002, no
// request of its own), and ends it with the trail: marth/usmash 388 .. 398, marth/sp_n 388 .. 411, link/fair 414 .. 425, pit/usmash
// 387 .. 397 (claim sm4sh.fx.trail-glint). 0: none (Shulk's and Cloud's, Link's up special).
static void trail_glint(Cmd *c, const u32 *p, u32 np, u32 at)
{
    if (np < at + 9 || !p[at] || (p[at] >> 24) != 0x03) return;
    c->glint = p[at], c->glint_joint = (s32)p[at + 1];
    for (u32 i = 0; i < 3; i++) c->glint_pos[i] = fbits(p[at + 2 + i]), c->glint_rot[i] = fbits(p[at + 5 + i]);
    c->glint_size = fbits(p[at + 8]) > 0.0F ? fbits(p[at + 8]) : 1.0F;
}

static bool cmd_parse(const u32 *a, u32 na, Cmd *c)
{
    memset(c, 0, sizeof *c);
    if (na < 3) return false;
    const char *nm = sm4sh_acmd_name(a[1]);
    const u32 *p = a + 3;
    u32 np = na - 3;
    memset(c, 0, sizeof *c);
    c->size = 1.0F;
    u32 at = 0;   // the joint's parameter index
    bool flip = false, rnd = false, color = false, no_stop = false, work_rot = false;
    if (!nm) return false;
    // (which commands follow: the game's request entry per command, the FX sweep's effect log joined to ours by id: Graphic_Effect4, 5 and
    // 6 take the follow entry, 4 and EFFECT_FOLLOW_NO_STOP_FLIP without the follow flag 0x8000 the others pass (no hold in hitlag); claim
    // sm4sh.fx.follow-commands)
    if (!strcmp(nm, "Graphic_Effect") || !strcmp(nm, "Graphic_Effect2") || !strcmp(nm, "Graphic_Effect3") || !strcmp(nm, "Graphic_Effect7"))
        c->verb = VERB_PLACE, at = 1, rnd = true;
    else if (!strcmp(nm, "Graphic_Effect5")) c->verb = VERB_FOLLOW, at = 1, rnd = true;
    // (unk_31051FF6: Graphic_Effect's form with two words more, a place request in the game's log: Yoshi's egg's burst (its motion 0x7D3EA0B0) asks the
    // shell's pieces EffYoshiTamagoKakeraB (0x307002F) a frame after the burst's Tamagonage, turned at random about y (rrot 0, 360, 0): sp_yoshi_egg_fwd
    // 416; ours did not know the command and left the pieces out; claim sm4sh.yoshi.egg-burst-pieces)
    else if (!strcmp(nm, "unk_31051FF6")) c->verb = VERB_PLACE, at = 1, rnd = true;
    // (DOWN_EFFECT: a lying fighter's dust, DownBound's PtcCommonDownSmoke on the floor; EFFECT_COLOR: Graphic_Effect's form and a colour
    // (Bayonetta's Heel Slide 0x2A); EFFECT_FOLLOW_NO_STOP_WITH_HANDLE / _SYNC_PARENT: EFFECT_FOLLOW's form, a handle variable after it (Cloud);
    // the _WORK forms name a work int holding the effect id instead of the id (Cloud's sword flare 0x10000092, read when asked: work_id).
    // The FX sweep's effect log takes each through the request entry these name: claim sm4sh.fx.more-commands)
    else if (!strcmp(nm, "DOWN_EFFECT") || !strcmp(nm, "EFFECT_WORK")) c->verb = VERB_PLACE, at = 1, rnd = true;
    else if (!strcmp(nm, "EFFECT_COLOR")) c->verb = VERB_PLACE, at = 1, rnd = true, color = true;
    // (EFFECT_WORK_R: Graphic_Effect's form with the turn named by three work floats (12, 13, 14) instead of given; a place request in the game's log,
    // the turn read 0 there: Villager's felled tree's bound and lying, 0x32A000F / 0x32A0005 on joint 2001 at y 13 (sp_murabito_lw_hit 799, 823) and
    // its vanish 0x32A0010 at frame 21 (845); claim sm4sh.murabito.tree-fx)
    else if (!strcmp(nm, "EFFECT_WORK_R")) c->verb = VERB_PLACE, at = 1, rnd = true, work_rot = true;
    else if (!strcmp(nm, "EFFECT_FOLLOW_NO_STOP_WITH_HANDLE")) c->verb = VERB_FOLLOW, at = 1, no_stop = true;
    else if (!strcmp(nm, "EFFECT_FOLLOW_SYNC_PARENT") || !strcmp(nm, "EFFECT_FOLLOW_WORK") || !strcmp(nm, "EFFECT_FOLLOW_LIGHT")) c->verb = VERB_FOLLOW, at = 1;
    else if (!strcmp(nm, "EFFECT_FOLLOW_RND_WORK")) c->verb = VERB_FOLLOW, at = 1, rnd = true;
    else if (!strcmp(nm, "Graphic_Effect4")) c->verb = VERB_FOLLOW, at = 1, no_stop = true;
    else if (!strcmp(nm, "Graphic_Effect6")) c->verb = VERB_FOLLOW, at = 1;
    else if (!strcmp(nm, "External_Graphic") || !strcmp(nm, "External_Graphic_Effect2")) c->verb = VERB_FOLLOW, at = 1;
    // (unk_D4FC6AC3: Corrin's alone, 89 uses (her entrance's scales, the counter's and throws' water): External_Graphic's ten words, a follow
    // request in the game's log, PtcKamuiWaterSmall on joints 12, 22, 16, 9, 5 at her EntryR's frames 51 / 52; claim sm4sh.fx.kamui-follow-cmd)
    else if (!strcmp(nm, "unk_D4FC6AC3")) c->verb = VERB_FOLLOW, at = 1;
    // (unk_524EF3F5: External_Graphic's ten words, a follow request with the game's flag word 0x408000 (no 0x4000: not ended by a status change);
    // Mewtwo's entrance glow 0x3330006 at y 15, his Teleport, Zelda's and Sheik's up specials, Mega Man's down taunt, Final Smashes: the FX sweep's
    // fxlog of fly_mewtwo's entrance; claim sm4sh.fx.follow-524ef3f5)
    else if (!strcmp(nm, "unk_524EF3F5")) c->verb = VERB_FOLLOW, at = 1;
    // (unk_0A539357: the same form with one word more, 11: Yoshi's alone: his EntryR / EntryL at frame 24 and his egg throw's end, SpecialAirSEnd_C2 (effect
    // 0x3070027): the egg's shell bursting; claim sm4sh.fx.follow-0a539357)
    else if (!strcmp(nm, "unk_0A539357")) c->verb = VERB_FOLLOW, at = 1;
    else if (!strcmp(nm, "EFFECT_FOLLOW_COLOR")) c->verb = VERB_FOLLOW, at = 1, color = true;
    else if (!strcmp(nm, "EFFECT_FOLLOW_NO_STOP_FLIP")) c->verb = VERB_FOLLOW, at = 2, flip = true, no_stop = true;
    else if (!strcmp(nm, "EFFECT_FOLLOW_FLIP") || !strcmp(nm, "EFFECT_FOLLOW_FLIP_ALPHA")) c->verb = VERB_FOLLOW, at = 2, flip = true;
    // (unk_9E3105F2: EFFECT_FOLLOW_FLIP's words (right, left, joint, x, y, z, turn, size, ...) and a work id last (0x1000003C, a handle as
    // the _WITH_HANDLE forms keep): Mewtwo's tail sweeps (0x3330019 in his up air, back air, tilts, getups, down throw) and R.O.B.'s Arm Rotor
    // (0x31F0013 on joint 1046); ours did not know it and drew no tail trail (the 2026-12-28 playtest). The game's log shows a follow request
    // with the flag word 0xC000: R.O.B.'s 0x31F0013 on joint 1046, turned (-90, 0, 0), from 397 to the spin's end at 432 (sp_robot_s), Mewtwo's
    // 0x3330019 on joint 0 at his tilts' frames (gfx_s4fx_mewtwo_tail 390, 439, 486, and 580 facing left). Claim sm4sh.fx.follow-9e3105f2)
    else if (!strcmp(nm, "unk_9E3105F2")) c->verb = VERB_FOLLOW, at = 2, flip = true;
    else if (!strcmp(nm, "EFFECT_FOLLOW_FLIP_COLOR")) c->verb = VERB_FOLLOW, at = 2, flip = true, color = true;
    else if (!strcmp(nm, "EFFECT_FOLLOW_FLIP_RND")) c->verb = VERB_FOLLOW, at = 2, flip = true, rnd = true;
    else if (!strcmp(nm, "EFFECT_FLIP") || !strcmp(nm, "LANDING_EFFECT_FLIP") || !strcmp(nm, "EFFECT_FLIP_ALPHA") || !strcmp(nm, "FOOT_EFFECT_FLIP")) c->verb = VERB_PLACE, at = 2, flip = true, rnd = true;
    else if (!strcmp(nm, "EFFECT_OFF_KIND") || !strcmp(nm, "EFFECT_DETACH_KIND") || !strcmp(nm, "Terminate_Graphic_Effect") || !strcmp(nm, "EFFECT_OFF_KIND_WORK")
             || !strcmp(nm, "EFFECT_DETACH_KIND_WORK")) {
        // (Terminate_Graphic_Effect ends the kind's instances in a body script as in a weapon's: Mario's Super Jump Punch ends its spark at frame 17,
        // the game's slot running out 30 ticks later; the playtest's "effects stuck after Super Jump Punch", FX sweep stuck 20 -> 6 moves)
        // (the event carries id_left for a fighter facing left (emit): the same kind. Unset, every off-by-kind of a left-facing fighter asked
        // for kind 0 and ended nothing: Little Mac's Straight Lunge glow stayed at his fist 30 ticks past its Terminate at frame 12, the
        // 2026-12-28 playtest's "the punch effect lingers", and Sonic's entrance sphere (0x3220004, ended at frame 39 in the game) to the end of
        // EntryL, "blue ball lingers"; claim sm4sh.fx.off-kind-left)
        c->verb = VERB_OFF_KIND, c->id = c->id_left = np ? p[0] : 0;
        // Its first flag kills them at once (the slot ends on the command's tick: 70 of 77 in the FX sweep, the rest a tick on); clear, they
        // stop emitting and their particles play out (the slot ends 0 .. 32 ticks on). Claim sm4sh.fx.off-kind-kill.
        c->flags = (!strstr(nm, "DETACH") && np >= 2 && p[1]) ? FL_OFF_KILL : 0;
        if (strstr(nm, "DETACH")) c->flags = S4VFX_FL_DETACH;
        return np >= 1;
    } else if (!strcmp(nm, "EFFECT_OFF")) {
        // EFFECT_OFF(flag, kill): the owner's instances asked with that flag word, any id: the module's kill by flag, as a status change
        // asks it (0x4000, fade). Pit's Attack100End opens with EFFECT_OFF(0x4000, 0): the game's off on that tick, his rapid jab's
        // EffPitC00Attack100 ending 0 ticks on (the FX sweep); the only two uses, Pit's and Dark Pit's (claim sm4sh.fx.effect-off-detach)
        if (np < 1 || !(p[0] & 0x4000u)) return false;
        c->verb = VERB_OFF_KIND, c->id = 0;
        c->flags = S4VFX_FL_BY_FLAG | ((np >= 2 && p[1]) ? FL_OFF_KILL : 0);
        return true;
    } else if (!strcmp(nm, "Sword_Glow") || !strcmp(nm, "unk_2953BFDE")) {
        // Sword_Glow(tex1, tex2, frames, joint1, x1, y1, z1, joint2, x2, y2, z2, anchored, effect, joint3, ...): the trail's textures (global ids), its
        // length and the blade's two points (Marth's forward smash: (9, 144, 6, 1002, 0, 0, 0.5, 1002, 0, 0, 12.2, ...)). The table's unnamed
        // 0x2953BFDE is the same command with one more argument (Ultimate's AFTER_IMAGE4_ON): every trail of Cloud and Shulk, King Dedede's
        // hammer and Corrin's neutral air, ended by Terminate_Sword_Glow like the others (Cloud's forward air (242, 243, 5, 25, 0, 1.5, -1, 25, 0,
        // 20.5, -1.5, 1, 0, ...): the Buster Sword from 1.5 to 20.5 along joint 25). Claim sm4sh.fx.trail-cmd.
        if (np < 11) return false;
        c->verb = VERB_TRAIL, c->id = c->id_left = p[0], c->id2 = p[1], c->len = p[2], c->joint = (s32)p[3], c->joint2 = (s32)p[7];
        for (u32 i = 0; i < 3; i++) c->pos[i] = fbits(p[4 + i]), c->rot[i] = fbits(p[8 + i]);
        trail_glint(c, p, np, 12);
        return true;
    } else if (!strcmp(nm, "Sword_Trace")) {
        // Sword_Trace(tex, frames, joint1, x1, y1, z1, joint2, x2, y2, z2, anchored, effect, joint3, ...): Sword_Glow with one texture, no
        // additive one (Marth's Shield Breaker (28, 4, 1002, 0, 0, 0.5, 1002, 0, 0, 12.2, ...), Toon Link's held Spin Attack, Pit's glide
        // attack). Claim sm4sh.fx.trail-cmd.
        if (np < 10) return false;
        c->verb = VERB_TRAIL, c->id = c->id_left = p[0], c->id2 = 0, c->len = p[1], c->joint = (s32)p[2], c->joint2 = (s32)p[6];
        for (u32 i = 0; i < 3; i++) c->pos[i] = fbits(p[3 + i]), c->rot[i] = fbits(p[7 + i]);
        trail_glint(c, p, np, 11);
        return true;
    } else if (!strcmp(nm, "Color_Overlay") || !strcmp(nm, "Flash_Light_Effect") || !strcmp(nm, "Change_Overlay") || !strcmp(nm, "Change_Flash_Light_Color")) {
        // the colours are 0..255, red, green, blue: the command table names Flash_Light_Effect's and Change_Flash_Light_Color's middle two blue, green,
        // but Captain Falcon's Falcon Punch light (255, 100, 0) is orange in the game's frames and was magenta read as red, blue, green
        // (sp_captain_n_ground 395 .. 410; the 2026-12-28 playtest's "transparency and blending for the Falcon"; claim sm4sh.fx.overlay)
        const bool change = nm[0] == 'C' && nm[1] == 'h', light = strstr(nm, "Flash") != NULL;
        const u32 o = change ? 1 : 0;
        if (np < o + 4) return false;
        c->verb = VERB_OVERLAY, c->id = c->id_left = light ? (change ? OV_LIGHT_TO : OV_LIGHT) : (change ? OV_COLOR_TO : OV_COLOR);
        c->len = change ? (u32)fbits(p[0]) : 0;
        f32 rgba[4] = { fbits(p[o]), fbits(p[o + 1]), fbits(p[o + 2]), fbits(p[o + 3]) };
        for (u32 i = 0; i < 3; i++) c->color[i] = rgba[i] / 255.0F;
        c->size = rgba[3] / 255.0F;
        if (light && !change && np >= 6) c->pos[0] = fbits(p[4]), c->pos[1] = fbits(p[5]);
        return true;
    } else if (!strcmp(nm, "Terminate_Overlays")) {
        c->verb = VERB_OVERLAY_OFF;
        return true;
    } else if (!strcmp(nm, "Terminate_Sword_Glow")) {
        c->verb = VERB_TRAIL_OFF, c->len = np ? p[0] : 4;
        return true;
    } else return false;
    if (np < at + 8) return false;
    c->id = p[0], c->id_left = flip ? p[1] : p[0], c->joint = (s32)p[at];
    for (u32 i = 0; i < 3; i++) c->pos[i] = fbits(p[at + 1 + i]), c->rot[i] = work_rot ? 0.0F : fbits(p[at + 4 + i]);
    c->size = fbits(p[at + 7]);
    u32 k = at + 8;
    if (rnd && np >= k + 6) {
        for (u32 i = 0; i < 3; i++) c->rnd_pos[i] = fbits(p[k + i]), c->rnd_rot[i] = fbits(p[k + 3 + i]);
        k += 6;
    }
    u32 last = np > k ? p[k] : 0;
    // A follow request's flag ends it with the motion ("Terminate"). A placed one's chooses its offset's frame (claim
    // sm4sh.fx.place-frame): set, the joint's own axes (Mario's forward smash flame at z 12 on the top joint, the model's
    // forward); clear, the fighter's facing frame (the jab's impact at x 13.8, the brake's dust at x 7.5: x along the
    // facing). The set itself always takes the joint's axes (the top joint's: claim sm4sh.fx.top-frame).
    if (c->verb == VERB_FOLLOW) c->flags = FL_JOINT_FRAME | (last ? FL_TERMINATE : 0) | (no_stop ? FL_NO_STOP : 0);
    else c->flags = last ? FL_JOINT_FRAME : 0;
    // A *_FLIP command's word after the flag is its EF_FLIP axis (EFFECT_FLIP (..., flag, 1), EFFECT_FLIP_ALPHA (..., flag, 1, alpha),
    // EFFECT_FOLLOW_FLIP_COLOR (..., flag, 1, r, g, b)): 1 in 845 of the scripts' 1065 commands, 3 in 39, 4 in 9 (cliff attacks: not mirrored), 0 in
    // the rest (claim sm4sh.fx.flip-axis). The colour comes after it.
    if (flip && np > k + 1) c->mirror = p[k + 1] <= 3 ? p[k + 1] : 0;
    const u32 kc = flip ? k + 1 : k;
    if (color && np >= kc + 4) {
        for (u32 i = 0; i < 3; i++) c->color[i] = fbits(p[kc + 1 + i]);
        c->flags |= FL_COLOR;
    }
    // A *_FLIP_ALPHA command's last word is the effect's alpha on 0 .. 255 (10 .. 250 in the scripts; Bowser's Flying Slam swipe 50:
    // the game's frames show it barely, gfx_left_koopa_s_catch 388 .. 396; claim sm4sh.fx.alpha)
    if (flip && strstr(nm, "_ALPHA") && np > kc + 1) {
        const f32 a = fbits(p[kc + 1]) / 255.0F;
        c->color[0] = a < 0.0F ? 0.0F : a > 1.0F ? 1.0F : a;
        c->flags |= S4VFX_FL_ALPHA;
    }
    return true;
}

// The requests of `sc` whose time lies in (lo, hi] of the motion's frame clock (lo < 0: from the start). Its IFs read the tests on
// `e` as the world is now (sm4sh_acmd_peek: the flags, the work values, the facing; claim sm4sh.fx.cond-facing); a test ours cannot
// read, or no entity, runs the block after the IF (the first branch).
// The QUAKE(kind) commands of script `sc` in (lo, hi] of its clock (waits and calls followed, tests ignored: no script tests one); the last
// one's kind, 0 none.
static u32 scan_quake(const Script *sc, f32 lo, f32 hi)
{
    u32 pc = 0, steps = 0, sp = 0, kind = 0, ret[SM_SCRIPT_STACK];
    f32 t = 0.0F;
    while (sc && pc < sc->nwords && steps++ < 4000 && t <= hi) {
        const u32 w0 = sc->words[pc], op = SM_SCRIPT_OP(w0), na = SM_SCRIPT_NARGS(w0);
        const u32 *a = &sc->words[pc + 1];
        u32 next = pc + 1 + na;
        if (next > sc->nwords) break;
        if (op == SOP_END || op == SOP_WAIT_LOOP) break;
        if (op == SOP_WAIT_ABS && na && fbits(a[0]) > t) t = fbits(a[0]);
        else if (op == SOP_WAIT_REL && na) t += fbits(a[0]);
        else if (op == SOP_CALL && na && sp < SM_SCRIPT_STACK) ret[sp++] = next, next = a[0];
        else if (op == SOP_RETURN) { if (!sp) break; next = ret[--sp]; }
        else if (op == SOP_GOTO && na) next = a[0];
        else if (op == SOP_GAME && na > 3 && t > lo && t <= hi && a[0] == SM4SH_SOP_COSMETIC && sm4sh_acmd_name(a[1]) && !strcmp(sm4sh_acmd_name(a[1]), "QUAKE")) {
            const u32 k = a[3] >= 0x3F000000u ? (u32)fbits(a[3]) : a[3];   // (an int; a float's bits read as its value)
            if (k > 0 && k < S4_QUAKE_KINDS) kind = k;
        }
        pc = next;
    }
    return kind;
}

static void quake_request(Sm4shVfx *v, u32 kind, s64 tick)
{
    // the larger of two at once plays (Brawl's cmQuake shows the highest kind playing; tier 4 for Smash 4)
    S4Quake *q = &v->quake;
    if (q->kind && q->kind > kind && tick - q->tick < (s64)(q->nfr[q->kind] ? q->nfr[q->kind] : 1)) return;
    q->kind = kind, q->tick = tick;
}

static u32 scan_script(const Script *sc, const World *w, const Entity *e, f32 lo, f32 hi, Cmd *out, u32 max)
{
    u32 pc = 0, n = 0, steps = 0, lsp = 0, sp = 0;
    bool cond = false, known = false;
    u32 lpc[SM_SCRIPT_STACK], ret[SM_SCRIPT_STACK];
    s32 lcount[SM_SCRIPT_STACK];
    f32 t = 0.0F;
    while (pc < sc->nwords && steps++ < 4000 && n < max) {
        u32 w0 = sc->words[pc], op = SM_SCRIPT_OP(w0), na = SM_SCRIPT_NARGS(w0);
        const u32 *a = &sc->words[pc + 1];
        u32 next = pc + 1 + na;
        if (next > sc->nwords) break;
        switch (op) {
        case SOP_END: return n;
        case SOP_WAIT_ABS: if (na && fbits(a[0]) > t) t = fbits(a[0]); break;
        case SOP_WAIT_REL: t += na ? fbits(a[0]) : 0.0F; break;
        case SOP_WAIT_LOOP: return n;   // (until the motion wraps: the next scan starts from the top)
        case SOP_LOOP_BEGIN:
            if (lsp < SM_SCRIPT_STACK) lpc[lsp] = next, lcount[lsp] = na ? (s32)a[0] : 1, lsp++;
            break;
        case SOP_LOOP_END:
            if (lsp) {
                if (lcount[lsp - 1] == 0 || --lcount[lsp - 1] > 0) next = lpc[lsp - 1];   // (0: forever; the time bound ends it)
                else lsp--;
            }
            break;
        case SOP_CALL:
            if (na && sp < SM_SCRIPT_STACK) ret[sp++] = next, next = a[0];
            break;
        case SOP_RETURN:
            if (!sp) return n;
            next = ret[--sp];
            break;
        case SOP_GOTO: if (na) next = a[0]; break;
        case SOP_GAME:
            // WAIT_LOOP_CLR (a looping motion's script: the rest waits for the motion to wrap; the GOTO after it would replay
            // every command at the same time and ask them all again on this tick)
            if (a[0] == SM4SH_SOP_LOOP_REST) return n;
            if (a[0] == SM4SH_SOP_TEST) {
                known = false;
                cond = w && e && sm4sh_acmd_peek(w, e, a + 1, na - 1, &known);
                static int log_on = -1;   // research aid: S4FX_COND_LOG=1 prints the effect scripts' tests near the scan's window
                if (log_on < 0) log_on = getenv("S4FX_COND_LOG") != NULL;
                if (log_on && w && e && t <= hi && t > lo - 1.0F)
                    fprintf(stderr, "fxcond tick %u ent %d t %.0f %s(%08x %08x %08x) -> %d%s\n", (unsigned)w->tick, entity_index(w, e), t,
                            sm4sh_acmd_name(a[1]), na > 3 ? a[3] : 0, na > 4 ? a[4] : 0, na > 5 ? a[5] : 0, cond, known ? "" : " ?");
                break;
            }
            if (a[0] == SM4SH_SOP_IF) {
                if (known && !sm4sh_acmd_peek_if(cond, a + 1, na - 1) && na > 2 && a[2] != SM4SH_NO_TARGET) next = a[2];
                break;
            }
            // LAST_EFFECT_SET_RATE(r): the request just made plays at r (871 uses; Sheik's up air's spin winds at 1.5 live 6 ticks, not 9)
            if (t > lo && t <= hi && n && na > 3 && (out[n - 1].verb == VERB_PLACE || out[n - 1].verb == VERB_FOLLOW)
                && !strcmp(sm4sh_acmd_name(a[1]), "LAST_EFFECT_SET_RATE")) {
                out[n - 1].rate = fbits(a[3]);
                break;
            }
            // unk_8F27D612(r, g, b) after a request in an article's script: that request's colour 0 (Bayonetta's Wicked Weave limbs, the only
            // articles that use it: (0.12, 0.135, 0.132) after the summoning circle, (0.14, 0.16, 0.155) after the sparks). Taken as the
            // emitters' colour 0 alone: the game's circle shows its hair swirl near black (texture x colour 0, the texture light grey) and
            // its ring bright; as the whole set's colour the ring went dark too. Tier 4, fitted on sidebyside gfx_s4fx_bayonetta_fsmash
            // 398 .. 428 (ours' ring stays dimmer than the game's; divergence sm4sh.bayonetta.weave-ring); Cloud's body scripts use the
            // command too (below). Claim sm4sh.bayonetta.weave-fx-color.
            if (t > lo && t <= hi && n && na > 5 && e && e->kind == SM_KIND_ARTICLE && (out[n - 1].verb == VERB_PLACE || out[n - 1].verb == VERB_FOLLOW)
                && !strcmp(sm4sh_acmd_name(a[1]), "unk_8F27D612")) {
                for (u32 i = 0; i < 3; i++) out[n - 1].color[i] = fbits(a[3 + i]);
                out[n - 1].flags |= S4VFX_FL_COLOR0;
                break;
            }
            // and after a request in Cloud's own scripts: the whole request's colour, its set's and its model's. Cross Slash's strokes
            // (SpecialS1 .. S3, air and Limit forms: PtcCloudKyogiriStroke1 .. 4 with the model EffCloudKyogiriStroke) are (0.58, 0.39, 0.02)
            // plain and (0.07, 0.52, 1.5) with the Limit: the game's strokes are thin yellow slashes, the Limit's blue; ours drew the
            // model's own pale cream fan for both (sidebyside sp_cloud_s_hold 565 .. 597, meter_cloud_limit_s; the 2026-12-30 playtest's
            // 151457_cloud notes 1 and 5). Tier 4, the command's meaning fitted to frames: claim sm4sh.cloud.stroke-color
            if (t > lo && t <= hi && n && na > 5 && e && e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_SM4SH && !strcmp(sm4sh_char(w, e)->base.name, "cloud")
                && (out[n - 1].verb == VERB_PLACE || out[n - 1].verb == VERB_FOLLOW) && !strcmp(sm4sh_acmd_name(a[1]), "unk_8F27D612")) {
                for (u32 i = 0; i < 3; i++) out[n - 1].color[i] = fbits(a[3 + i]);
                out[n - 1].flags |= S4VFX_FL_COLOR0 | S4VFX_FL_TINT;
                break;
            }
            if (t > lo && t <= hi && (a[0] == SM4SH_SOP_COSMETIC || a[0] == SM4SH_SOP_OTHER) && cmd_parse(a, na, &out[n])) n++;
            break;
        default: break;
        }
        if (t > hi) return n;
        pc = next;
    }
    return n;
}

// A script that restarts with its motion's loops: it waits for the wrap (WAIT_LOOP, WAIT_LOOP_CLR) and goes back to the top (Run's
// steps). One without either runs once on the motion's clock from its start, through the loops (claim sm4sh.fx.script-clock).
static bool script_loops(const Script *sc)
{
    for (u32 pc = 0; pc < sc->nwords;) {
        u32 w0 = sc->words[pc], op = SM_SCRIPT_OP(w0), na = SM_SCRIPT_NARGS(w0);
        if (op == SOP_WAIT_LOOP || (op == SOP_GAME && na && sc->words[pc + 1] == SM4SH_SOP_LOOP_REST)) return true;
        pc += 1 + na;
    }
    return false;
}

// --- placing -------------------------------------------------------------------------------------------------------------
static void mat_identity(Mat43 *m)
{
    memset(m, 0, sizeof *m);
    m->m[0][0] = m->m[1][1] = m->m[2][2] = 1.0F;
}

// offset x Rz Ry Rx (degrees) x size
static void mat_local(Mat43 *m, const f32 pos[3], const f32 rot_deg[3], f32 size)
{
    const f32 k = 3.14159265F / 180.0F;
    f32 sx = sinf(rot_deg[0] * k), cx = cosf(rot_deg[0] * k), sy = sinf(rot_deg[1] * k), cy = cosf(rot_deg[1] * k), sz = sinf(rot_deg[2] * k),
        cz = cosf(rot_deg[2] * k);
    f32 R[3][3] = { { cy * cz, sx * sy * cz - cx * sz, cx * sy * cz + sx * sz },
                    { cy * sz, sx * sy * sz + cx * cz, cx * sy * sz - sx * cz },
                    { -sy, sx * cy, cx * cy } };
    for (u32 col = 0; col < 3; col++)
        for (u32 row = 0; row < 3; row++) m->m[col][row] = R[row][col] * size;
    m->m[3][0] = pos[0], m->m[3][1] = pos[1], m->m[3][2] = pos[2];
}

// A *_FLIP request made facing left (claim sm4sh.fx.flip-axis, Ultimate's measured rule: claims ult.vfx.flip-proper, ult.vfx.flip-zx): the
// offset's component on the EF_FLIP axis is negated in the joint's frame, and the effect's frame is the request's turn mirrored on that
// axis: EF_FLIP_YZ (1) Sx R Sy, the x-mirrored frame with its y turned over as well (a rotation); EF_FLIP_ZX (2) Sy R Sy; EF_FLIP_XY (3)
// Sz R, the plain mirror. Only for an offset in the joint's frame (the flag set): the facing frame keeps its sides. SM_S4FX_NOFLIP=1: as before.
static void flip_local(Mat43 *m, u32 mir)
{
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_S4FX_NOFLIP") != NULL;
    if (off || mir < 1 || mir > 3) return;
    const u32 a = mir - 1;
    if (mir != 3)   // (S_fix = Sy on the right: the y axis' image negated)
        for (u32 i = 0; i < 3; i++) m->m[1][i] = -m->m[1][i];
    for (u32 col = 0; col < 4; col++) m->m[col][a] = -m->m[col][a];   // (S_a on the left: every axis' and the offset's component a)
}

// Where joint `joint` of entity `ent` is on world `w`: its position, with the joint's own axes (unit length) or the
// fighter's facing frame (x along the facing, y up, z toward the camera). False: no such entity.
// Joint -2 (the common element damage scripts' Graphic_Effect2): taken as the body's middle, joint 2, where the game's code puts the tumble's
// smoke (tier 4, a guess: what the effect module does with -2 is not read; claim sm4sh.fx.damage-element).
static s32 joint_alias(s32 joint) { return joint == -2 ? 2 : joint; }

static bool joint_frame(const World *w, s32 ent, s32 joint, bool own_axes, Mat43 *out)
{
    joint = joint_alias(joint);
    if (!w || ent < 0 || ent >= w->nentities) return false;
    const Entity *e = &w->entities[ent];
    if (e->game != SM_GAME_SM4SH || (e->kind != SM_KIND_FIGHTER && e->kind != SM_KIND_ARTICLE)) return false;
    f32 f = e->posture.facing < 0 ? -1.0F : 1.0F;
    mat_identity(out);
    out->m[0][0] = f;
    out->m[3][0] = e->posture.pos.x, out->m[3][1] = e->posture.pos.y, out->m[3][2] = e->posture.pos.z;
    if (e->kind == SM_KIND_ARTICLE) {
        if (own_axes) out->m[0][0] = 0.0F, out->m[0][2] = -f, out->m[2][0] = f, out->m[2][2] = 0.0F;   // its z along its flight
        // (Mega Man's Crash Bomb: its y back along its flight, as its model's (models.c): its trail, PtcRockmanCrashBomb's Line (quads along
        // their y), runs behind it in the game, sp_rockman_s_far 402 .. 422, and stood straight up from it. This frame was fitted on
        // 2026-12-20 (claim sm4sh.rockman.crash-axes) and lost in a later merge: the 2026-12-28 playtest's "the Crash Bomber is rotated wrong")
        const Sm4shWeaponDef *wd = e->game == SM_GAME_SM4SH ? sm4sh_weapon_def(w, e) : NULL;
        if (own_axes && wd && wd->art == S4ART_CRASH)
            out->m[0][0] = 0.0F, out->m[0][1] = 0.0F, out->m[0][2] = -f, out->m[1][0] = -f, out->m[1][1] = 0.0F, out->m[1][2] = 0.0F,
            out->m[2][0] = 0.0F, out->m[2][1] = 1.0F, out->m[2][2] = 0.0F;
        // (His Hard Knuckle takes the same frame, whichever way it flies: its trail, PtcRockmanHardKnuckle's line1 (directional quads off a
        // cylinder about its y), runs in streaks up behind the falling fist in the game, sp_rockman_dair_far 414 .. 422, and lay flat across it
        // in ours, stripes stacked under him with its y up: the 2026-12-28 playtest's "the down air's shot is rotated wrong". Tier 3, fitted to
        // that capture (claim sm4sh.rockman.hknuckle-fx-frame))
        if (own_axes && wd && wd->art == S4ART_HKNUCKLE)
            out->m[0][0] = 0.0F, out->m[0][1] = 0.0F, out->m[0][2] = -f, out->m[1][0] = -f, out->m[1][1] = 0.0F, out->m[1][2] = 0.0F,
            out->m[2][0] = 0.0F, out->m[2][1] = 1.0F, out->m[2][2] = 0.0F;
        // (Greninja's Water Shuriken, held and flying: its y toward the camera, z along its facing. Its star, PtcGekkougaMizusyuriken's
        // syuriken1_alpha / _add (plate meshes turning about their y), faces the camera in the game's frames as it grows in his hand
        // (sp_gekkouga_n_hold 405 .. 445) and as it flies (sp_gekkouga_n_tap 402 .. 410), and lay edge-on in ours, a white line: the
        // 2026-12-30 playtests' "rotated slightly wrong while charging" and "faces the wrong way in flight". Tier 4, fitted to those captures
        // (claim sm4sh.gekkouga.shuriken-fx-frame); the weapon has no model of its own to read a root joint from. The flying star once
        // looked three times too big in this frame: its weapon's scale never reached it (claim sm4sh.gekkouga.shuriken-fx-scale).
        // SM_S4FX_GSHURIKEN_OLD=1: the flight frame throughout, for an A/B)
        static int gs_old = -1;
        if (gs_old < 0) gs_old = SM_ENV_ONCE("SM_S4FX_GSHURIKEN_OLD") != NULL;
        if (own_axes && wd && wd->art == S4ART_GSHURIKEN && !gs_old)
            out->m[0][0] = 0.0F, out->m[0][1] = f, out->m[0][2] = 0.0F, out->m[1][0] = 0.0F, out->m[1][1] = 0.0F, out->m[1][2] = 1.0F,
            out->m[2][0] = f, out->m[2][1] = 0.0F, out->m[2][2] = 0.0F;
        return true;
    }
    const Sm4shChar *c = sm4sh_char(w, e);
    Mat43 m[SM_MAX_BONES];
    u32 nb = sm4sh_pose_world(w, e, m);
    s16 b = c ? sm4sh_joint_bone(c, joint) : -1;
    const Vec3 lift = sm4sh_entry_lift(w, e);   // (the entrance's root motion, as the model shows it: Kirby's Warp Star ride)
    out->m[3][0] += lift.x, out->m[3][1] += lift.y, out->m[3][2] += lift.z;
    for (u32 k = 0; k < nb && (lift.x != 0.0F || lift.y != 0.0F || lift.z != 0.0F); k++)
        m[k].m[3][0] += lift.x, m[k].m[3][1] += lift.y, m[k].m[3][2] += lift.z;
    if (b < 0 || (u32)b >= nb) {
        // the top joint's axes (joint 0, no bone): the model's, z along the facing, x away from the camera facing right (claim
        // sm4sh.fx.top-frame: Dr. Mario's forward-smash spark at z 15 stands in front of him, Little Mac's jab and forward-smash lines and
        // Corrin's Dragon Lunge dust run as the game's; gfx_s4fx_mariod_fsmash, gfx_s4fx_littlemac_jab, gfx_s4fx_kamui_lunge). The arcs that
        // once seemed to want the axes turned half round were the directional polygons' own sides (sm4sh_ptcl.c, claim sm4sh.fx.dir-polygon).
        // SM_S4FX_TOP_BACK=1: the turned frame (z back against the facing) for an A/B.
        static int back = -1;
        if (back < 0) back = SM_ENV_ONCE("SM_S4FX_TOP_BACK") != NULL;
        const f32 g = back ? -f : f;
        if (own_axes) out->m[0][0] = 0.0F, out->m[0][2] = -g, out->m[2][0] = g, out->m[2][2] = 0.0F;
        return true;
    }
    out->m[3][0] = m[b].m[3][0], out->m[3][1] = m[b].m[3][1], out->m[3][2] = m[b].m[3][2];
    if (own_axes)
        for (u32 k = 0; k < 3; k++) {
            f32 *ax = m[b].m[k], l = sqrtf(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
            if (l > 1e-6F) out->m[k][0] = ax[0] / l, out->m[k][1] = ax[1] / l, out->m[k][2] = ax[2] / l;
        }
    return true;
}

// The puppet's joint `joint` (sm4sh_vfx_puppet), as joint_frame gives an entity's: the puppet stands at the origin facing right.
static bool puppet_frame(const Sm4shVfx *v, s32 joint, bool own_axes, Mat43 *out)
{
    mat_identity(out);
    s32 b = joint >= 0 && joint < SM4SH_JOINT_STD ? v->pup.jstd[joint] : joint >= 1000 && joint - 1000 < (s32)v->pup.njextra ? v->pup.jextra[joint - 1000] : -1;
    if (b < 0 || (u32)b >= v->pup.nbones) {
        if (own_axes) out->m[0][0] = 0.0F, out->m[0][2] = -1.0F, out->m[2][0] = 1.0F, out->m[2][2] = 0.0F;
        return false;
    }
    const Mat43 *m = &v->pup.bone[b];
    out->m[3][0] = m->m[3][0], out->m[3][1] = m->m[3][1], out->m[3][2] = m->m[3][2];
    if (own_axes)
        for (u32 k = 0; k < 3; k++) {
            const f32 *ax = m->m[k], l = sqrtf(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
            if (l > 1e-6F) out->m[k][0] = ax[0] / l, out->m[k][1] = ax[1] / l, out->m[k][2] = ax[2] / l;
        }
    return true;
}

// An entity's joint on the World, or the puppet's with no World.
// The fighter's held-prop rig (kPropRig), loaded on first use; NULL: it has none (or its files are missing).
static PropRig *prop_rig(Sm4shVfx *v, const Sm4shChar *c)
{
    if (!c || !c->base.name || !v->fs) return NULL;
    for (u32 i = 0; i < v->nprop; i++)
        if (!strcmp(v->prop[i].fighter, c->base.name)) return v->prop[i].ok ? &v->prop[i] : NULL;
    u32 r = 0;
    while (r < SM_ARRAY_COUNT(kPropRig) && strcmp(kPropRig[r].fighter, c->base.name)) r++;
    if (r == SM_ARRAY_COUNT(kPropRig) || v->nprop >= MAX_PROPS) return NULL;
    PropRig *p = &v->prop[v->nprop++];
    memset(p, 0, sizeof *p);
    snprintf(p->fighter, sizeof p->fighter, "%s", c->base.name);
    snprintf(p->article, sizeof p->article, "%s", kPropRig[r].article);
    p->article_bit = -1;
    for (u32 k = 0; c->weapons && k < c->nweapons; k++)
        if (c->weapons[k].prop == 1 && !strcmp(c->weapons[k].name, p->article)) p->article_bit = c->weapons[k].article;
    if (p->article_bit < 0 || p->article_bit >= 32 || !sm4sh_article_motions_load(v->fs, p->fighter, p->article, 0, &p->am) || !p->am.sk)
        return NULL;
    p->attach = kPropRig[r].attach ? sm4sh_skeleton_find(p->am.sk, kPropRig[r].attach) : -1;
    p->scripts = kPropRig[r].scripts;
    char path[128];
    u32 n = 0;
    snprintf(path, sizeof path, "fighter/%s/model/body/c00/model.vbn", p->fighter);
    u8 *vbn = sm4sh_fs_read(v->fs, path, &n);
    Sm4shSkeleton osk;
    p->hand = -1;
    if (vbn && sm4sh_skeleton_load(vbn, n, &osk)) {
        p->hand = sm4sh_skeleton_find(&osk, kPropRig[r].hand);
        sm4sh_skeleton_free(&osk);
    }
    free(vbn);
    for (u32 k = 0; k < PROP_JOINTS; k++) p->joint[k] = -1;
    snprintf(path, sizeof path, "fighter/%s/model/%s/c00/model.jtb", p->fighter, p->article);
    u8 *jtb = sm4sh_fs_read(v->fs, path, &n);
    if (jtb && n >= 4) {   // (the fighters' joint table: u16 standard count, u16 own count, then the bone of joint 1, 2 ..)
        u32 ns = (u32)jtb[0] << 8 | jtb[1];
        for (u32 k = 1; k <= ns && k < PROP_JOINTS && 4 + 2 * k <= n; k++) p->joint[k] = (s16)((u32)jtb[4 + 2 * (k - 1)] << 8 | jtb[5 + 2 * (k - 1)]);
    }
    if (!strcmp(p->article, "pointer")) p->joint[0] = 0;   // (its joint 2000: its one bone PointerN; its model.jtb lists none)
    free(jtb);
    p->ok = (p->attach >= 0 || !kPropRig[r].attach) && p->hand >= 0;
    return p->ok ? p : NULL;
}

// The clip a held prop plays through its owner's motion: the one of the owner's motion's name, or for Rosalina's pointer, whose motions are its
// own (capture1 .. 3, its motion.mtable) and not hers, its first animation SpecialLwPointer1 (claim sm4sh.fx.pointer: which of the three the
// game picks is not traced; the line's place is approximate)
static s32 prop_clip(const PropRig *p, const Sm4shChar *c, const Sm4shExt *x)
{
    const s32 clip = sm4sh_article_owner_motion(&p->am, c->motions[x->motion].hash);
    if (clip >= 0 || strcmp(p->article, "pointer")) return clip;
    const u32 h = sm4sh_crc32_lower("SpecialLwPointer1");
    for (u32 i = 0; i < p->am.n; i++)
        if (p->am.hash[i] == h) return (s32)i;
    return p->am.n ? 0 : -1;
}

// Joint 2000 + k of a fighter's held prop (its own effect module's joints: the Jet Hammer's 2001 HammerN, 2010 JetTopN), where the app
// draws it; false when the prop is not out or not posed (the caller then takes the fighter's own frame).
static bool prop_joint(Sm4shVfx *v, const World *w, s32 ent, s32 k, bool own_axes, Mat43 *out)
{
    const Entity *e = &w->entities[ent];
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return false;
    const Sm4shChar *c = sm4sh_char(w, e);
    PropRig *p = prop_rig(v, c);
    const Sm4shExt *x = sm4sh_cext(e);
    if (!p || k < 0 || k >= PROP_JOINTS || p->joint[k] < 0 || !((x->mw.articles >> p->article_bit) & 1)) return false;
    if (x->motion < 0 || (u32)x->motion >= c->nmotions) return false;
    const s32 clip = prop_clip(p, c, x);
    static RmMtx34 aw[256];
    Sm4shFighterModel fm;
    memset(&fm, 0, sizeof fm);
    fm.nbones = p->am.sk->nbones;
    if (clip < 0 || fm.nbones > 256 || (u32)p->joint[k] >= fm.nbones || !sm4sh_article_pose(&fm, &p->am, clip, x->frame, aw)) return false;
    Mat43 pw[SM_MAX_BONES];
    const u32 nb = sm4sh_pose_world(w, e, pw);
    if ((u32)p->hand >= nb) return false;
    // (models.c: root = hand x inverse(the attach joint with its axes' lengths taken out); the joint = root x its pose)
    Mat43 at, bj, inv, root, j;
    if (p->attach < 0) {   // (laid out in the owner's model space: the joint = his `hand` joint x its pose)
        for (u32 a = 0; a < 3; a++)
            for (u32 i = 0; i < 3; i++) bj.m[a][i] = aw[p->joint[k]].m[i][a];
        for (u32 i = 0; i < 3; i++) bj.m[3][i] = aw[p->joint[k]].m[i][3];
        mat43_mul(&j, &pw[p->hand], &bj);
        goto placed;
    }
    for (u32 a = 0; a < 3; a++) {
        const RmMtx34 *s = &aw[p->attach];
        const f32 l = sqrtf(s->m[0][a] * s->m[0][a] + s->m[1][a] * s->m[1][a] + s->m[2][a] * s->m[2][a]);
        for (u32 i = 0; i < 3; i++) at.m[a][i] = l > 1e-6F ? s->m[i][a] / l : s->m[i][a], bj.m[a][i] = aw[p->joint[k]].m[i][a];
    }
    for (u32 i = 0; i < 3; i++) at.m[3][i] = aw[p->attach].m[i][3], bj.m[3][i] = aw[p->joint[k]].m[i][3];
    if (!mat43_invert(&inv, &at)) return false;
    mat43_mul(&root, &pw[p->hand], &inv);
    mat43_mul(&j, &root, &bj);
placed:
    mat_identity(out);
    for (u32 i = 0; i < 3; i++) out->m[3][i] = j.m[3][i];
    if (own_axes)
        for (u32 a = 0; a < 3; a++) {
            const f32 *ax = j.m[a], l = sqrtf(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
            if (l > 1e-6F) out->m[a][0] = ax[0] / l, out->m[a][1] = ax[1] / l, out->m[a][2] = ax[2] / l;
        }
    else out->m[0][0] = e->posture.facing < 0 ? -1.0F : 1.0F;
    return true;
}

// The joint table of fighter/<f>/model/<article>/c00/model.jtb into jt[0 .. n) (joint 2000 + k -> bone; -1 none).
static void article_jtb(Sm4shVfx *v, const char *fighter, const char *article, s16 *jt, u32 n)
{
    for (u32 k = 0; k < n; k++) jt[k] = -1;
    char path[128];
    u32 sz = 0;
    snprintf(path, sizeof path, "fighter/%s/model/%s/c00/model.jtb", fighter, article);
    u8 *jtb = sm4sh_fs_read(v->fs, path, &sz);
    if (jtb && sz >= 4) {   // (the fighters' joint table: u16 standard count, u16 own count, then the bone of joint 1, 2 ..)
        const u32 ns = (u32)jtb[0] << 8 | jtb[1];
        for (u32 k = 1; k <= ns && k < n && 4 + 2 * k <= sz; k++) jt[k] = (s16)((u32)jtb[4 + 2 * (k - 1)] << 8 | jtb[5 + 2 * (k - 1)]);
    }
    free(jtb);
}

// Joint 2000 + k of an entrance weapon or a still limb (EntryRig); false when it is not one or the joint is not posed (the caller takes its root).
static bool entry_joint(Sm4shVfx *v, const World *w, s32 ent, s32 k, bool own_axes, Mat43 *out)
{
    const Entity *e = &w->entities[ent];
    if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_SM4SH || !v->fs || k < 0 || k >= 32) return false;
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    const Sm4shWeaponExt *x = (const void *)e->game_ext;
    // (joint 2000 is the model's first bone, TransN, which carries the entrance's travel: only the Gunship's burners ride it; Wario's bike blast and
    // Samus's capsule keep the article's place, which is where the game's frames have them)
    if (k == 0 && (!d || strcmp(d->name, "gunship"))) return false;
    // (Bayonetta's Wicked Weave arm and leg, the still limbs (Sm4shWeaponDef.limb 2), the same: drawn on the same root (models.c), their
    // animation for their motion; their effect script asks the summoning circle and its sparks on 2001, RotN, the limb's base, which the game
    // shows where the arm comes out (above and behind her in the forward smash, on the floor before her in the up smash). On the article's
    // place the circle stood half sunk in the floor at her feet: sidebyside gfx_s4fx_bayonetta_fsmash 398 .. 428; claim sm4sh.bayonetta.weave-draw)
    const bool limb = d && d->limb == 2;
    const CharData *cd = d && (d->prop == 2 || limb) ? world_char(w, x->chr) : NULL;
    if (!cd || !cd->name) return false;
    EntryRig *r = NULL;
    for (u32 i = 0; i < v->nerig && !r; i++)
        if (!strcmp(v->erig[i].fighter, cd->name) && !strcmp(v->erig[i].weapon, d->name)) r = &v->erig[i];
    if (!r) {
        if (v->nerig >= MAX_ENTRY_RIGS) return false;
        r = &v->erig[v->nerig++];
        memset(r, 0, sizeof *r);
        snprintf(r->fighter, sizeof r->fighter, "%s", cd->name);
        snprintf(r->weapon, sizeof r->weapon, "%s", d->name);
        r->ok = sm4sh_article_motions_load(v->fs, r->fighter, r->weapon, 0, &r->am) && r->am.sk;
        article_jtb(v, r->fighter, r->weapon, r->joint, 32);
    }
    const u32 mh = limb && x->motion >= 0 && (u32)x->motion < d->nmotions ? d->motion_hash[x->motion] : 0;
    const s32 clip = !r->ok ? -1 : limb ? (mh ? sm4sh_article_motion(&r->am, mh) : -1) : sm4sh_article_entry_motion(&r->am, x->lr < 0);
    const s32 jb = k == 0 ? 0 : r->joint[k];   // (joint 2000: the model's first bone, TransN, which carries the entrance's travel)
    if (clip < 0 || jb < 0 || (u32)jb >= r->am.sk->nbones || r->am.sk->nbones > 256) return false;
    static RmMtx34 aw[256];
    Sm4shFighterModel fm;
    memset(&fm, 0, sizeof fm);
    fm.nbones = r->am.sk->nbones;
    const f32 len = r->am.clip[clip]->length, f = x->frame < len ? x->frame : len;   // (the clip held at its end: the app's draw)
    if (!(limb ? sm4sh_article_pose : sm4sh_article_pose_root)(&fm, &r->am, clip, f, aw)) return false;
    // (models.c's entrance weapon root, the owner's own turn: x' = s z, y' = y, z' = -s x about the weapon's place, s its side)
    const f32 sd = x->lr < 0 ? -1.0F : 1.0F;
    const RmMtx34 *b = &aw[jb];
    mat_identity(out);
    out->m[3][0] = sd * b->m[2][3] + e->posture.pos.x, out->m[3][1] = b->m[1][3] + e->posture.pos.y, out->m[3][2] = -sd * b->m[0][3] + e->posture.pos.z;
    if (own_axes)
        for (u32 a = 0; a < 3; a++) {
            const f32 ax[3] = { sd * b->m[2][a], b->m[1][a], -sd * b->m[0][a] };
            const f32 l = sqrtf(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
            if (l > 1e-6F) out->m[a][0] = ax[0] / l, out->m[a][1] = ax[1] / l, out->m[a][2] = ax[2] / l;
        }
    else out->m[0][0] = sd;
    return true;
}

static bool joint_at(Sm4shVfx *v, const World *w, s32 ent, s32 joint, bool own_axes, Mat43 *out)
{
    if (!w && v->pup.on) {
        puppet_frame(v, joint, own_axes, out);
        return true;
    }
    // the Gale Boomerang's joints (2000 + k): its spinning frame at its place, as its model is drawn (sm4sh_boomerang_frame). Its Flare and its Trace
    // ghosts ride joint 2002; the game's draw log gives their matrices the boomerang's turn, 20 degrees a tick (sp_toonlink_r2 326 .. 452); on the
    // weapon's flight frame ours stood still, a crescent edge-on to the camera. Claim sm4sh.toonlink.boomerang-spin-draw
    if (w && ent >= 0 && ent < w->nentities && joint >= 2000 && joint < 2004 && w->entities[ent].kind == SM_KIND_ARTICLE && w->entities[ent].game == SM_GAME_SM4SH) {
        const Entity *be = &w->entities[ent];
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, be);
        const Sm4shWeaponExt *bx = (const void *)be->game_ext;
        f32 bf[3][3];
        if (d && d->art == S4ART_BOOMERANG && sm4sh_boomerang_frame(bx->status, bx->status_frame, bx->lr, bf) && joint_frame(w, ent, 0, own_axes, out)) {
            if (own_axes)
                for (u32 a = 0; a < 3; a++) out->m[a][0] = bf[a][0], out->m[a][1] = bf[a][1], out->m[a][2] = bf[a][2];
            return true;
        }
    }
    // the running Thunder Jolt's ball (joint 2002): where its boxes are, its model's turn over its surface (sm4sh_art_pika.c; the game's ball and
    // its trail go over the top of each run, sp_pikachu_n_ground 426 .. 450, where ours stood at its root)
    if (w && ent >= 0 && ent < w->nentities && joint > 2000 && w->entities[ent].kind == SM_KIND_ARTICLE && w->entities[ent].game == SM_GAME_SM4SH) {
        Entity *je = (Entity *)(uintptr_t)&w->entities[ent];
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, je);
        Vec2 jp;
        if (d && d->art == S4ART_JOLTG && joint_frame(w, ent, 0, own_axes, out) &&
            sm4sh_weapon_own_joint((World *)(uintptr_t)w, je, joint, sm4sh_cwext(je)->frame, &jp)) {
            out->m[3][0] = jp.x, out->m[3][1] = jp.y;
            return true;
        }
    }
    if (w && ent >= 0 && ent < w->nentities && joint >= 2000 && joint < 2000 + PROP_JOINTS && prop_joint(v, w, ent, joint - 2000, own_axes, out))
        return true;
    if (w && ent >= 0 && ent < w->nentities && joint >= 2000 && joint < 2032 && entry_joint(v, w, ent, joint - 2000, own_axes, out)) return true;
    // a weapon's tail points, 10000 + k: where it stood 2k ticks ago (PK Thunder's tail, which its code asks on 10000 .. 10005 at the
    // ages 0, 2, .. 10: the FX sweep's sp_hi 421 .. 431; the game's points are its own, Tier 4: the lag is the request's age)
    if (w && ent >= 0 && ent < w->nentities && joint >= 10000 && joint < 10000 + HIST / 2 && w->entities[ent].kind == SM_KIND_ARTICLE) {
        if (!joint_frame(w, ent, 0, own_axes, out)) return false;
        const u64 lag = 2u * (u64)(joint - 10000);
        for (u64 d = lag; d > 0; d--) {   // (the oldest recorded point at most that far back: a weapon younger than the lag starts at its first)
            if (v->last_tick < d) continue;
            const Hist *h = &v->hist[(v->last_tick - d) % HIST];
            if (!h->valid || h->tick != v->last_tick - d || h->kind[ent] != SM_KIND_ARTICLE) continue;
            out->m[3][0] = h->pos[ent][0], out->m[3][1] = h->pos[ent][1], out->m[3][2] = h->pos[ent][2];
            break;
        }
        return true;
    }
    // Link's and Toon Link's bomb: its joint 4 is the fuse's tip (FireAM), where its lit fuse's spark and smoke ride (the item's effect script; the
    // FX sweep of sp_toonlink_r2 506 .. 555), turned and sized as the bomb is drawn (sm4sh_artl_bomb_draw). The bomb's place is its model's origin
    if (w && ent >= 0 && ent < w->nentities && joint == 4 && w->entities[ent].kind == SM_KIND_ARTICLE && w->entities[ent].game == SM_GAME_SM4SH) {
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, &w->entities[ent]);
        if (d && d->art == S4ART_LBOMB && joint_frame(w, ent, 0, own_axes, out)) {
            f32 sc, ang;
            sm4sh_artl_bomb_draw(w, &w->entities[ent], 0.0F, &sc, &ang);
            out->m[3][0] -= sinf(ang) * SM4SH_BOMB_FUSE_Y * sc, out->m[3][1] += cosf(ang) * SM4SH_BOMB_FUSE_Y * sc;
            return true;
        }
    }
    return joint_frame(w, ent, joint, own_axes, out);
}

// An effect's frame on joint `joint` (start_effect, the follow update): the joint's own axes made a rotation. A fighter whose model is
// mirrored when it faces left (claim sm4sh.anim.flip: Mario, Bowser, Dr. Mario, R.O.B., ...) has left-handed joint matrices; its effects
// take the joint's x and y with z = x cross y (the z axis' image negated), Ultimate's measured rule (claim ult.vfx.proper-joint-frame;
// Smash 4's: claim sm4sh.fx.proper-frame). Joint 0 is the facing's turn already (joint_frame). The sword trails keep the joint's matrix
// (the blade's points). SM_S4FX_MIRRORFRAME=1: the joint's matrix as it is.
static bool fx_frame(Sm4shVfx *v, const World *w, s32 ent, s32 joint, Mat43 *out)
{
    if (!joint_at(v, w, ent, joint, true, out)) return false;
    static int keep = -1;
    if (keep < 0) keep = SM_ENV_ONCE("SM_S4FX_MIRRORFRAME") != NULL;
    const f32 *a = out->m[0], *b = out->m[1], *c = out->m[2];
    const f32 det = a[0] * (b[1] * c[2] - b[2] * c[1]) - a[1] * (b[0] * c[2] - b[2] * c[0]) + a[2] * (b[0] * c[1] - b[1] * c[0]);
    if (det < 0.0F && !keep)
        for (u32 i = 0; i < 3; i++) out->m[2][i] = -out->m[2][i];
    return true;
}

static const Sm4shItemDef *item_fx(const World *w, const Entity *e);
static bool shield_bubble(const World *w, const Entity *e);

// Sets the game draws face on whichever way their fighter faces, though placed on joint 0: the offset is taken on the joint's axes (z
// along the facing), the set keeps the world's axes (as Cloud's Limit gauge, FL_GAUGE). Pac-Man's Bonus Fruit ring (effect 0x03310000,
// External_Graphic_Effect2 on joint 0 at (1, 21, 8.25)): its tama1 emitter lays an even circle turned 90 degrees about x, which on the
// facing's axes is a circle edge-on to the camera (a vertical line of dots, the 2026-12-28 playtest's "rotated wrong"); the game's frames
// of sp_pacman_fruit_charge (395 .. 480) show a full ring round the fruit, the ring's centre at the fruit's place (8.25 ahead, 1 behind).
// Tier 4, claim sm4sh.pacman.fruit-ring: the effect module's rule for it is not read (its table entry's flags 0x120 are shared with sets
// not checked), so it is listed by name.
static bool face_on_set(const S4Eft *eft, s32 set)
{
    static const char *const kSets[] = { "PtcPacmanFrutiChange" };
    const char *n = set >= 0 ? s4eft_set_name(eft, (u32)set) : NULL;
    for (size_t i = 0; n && i < sizeof kSets / sizeof *kSets; i++)
        if (!strcmp(n, kSets[i])) return true;
    return false;
}

// The set's matrix with the request's own axes (rotation and size) in place of the joint's: the place stays the joint's.
static void face_on_matrix(Mat43 *m, const Mat43 *local)
{
    for (u32 r = 0; r < 3; r++)
        for (u32 k = 0; k < 3; k++) m->m[r][k] = local->m[r][k];
}

static Bank *bank_of(Sm4shVfx *v, const World *w, s32 ent, u32 id)
{
    if ((id >> 16) == COMMON_BANK) return bank_load(v, "");
    if (v->bank_kind >= 0) {   // (the id's own fighter's bank: Witch Time's effects on the fighter Bayonetta slowed, S4CODE_FL_BANK_ID)
        const Sm4shKinds *kt = v->fs ? sm4sh_fs_kinds(v->fs) : NULL;
        return kt && v->bank_kind < kt->n && kt->names[v->bank_kind] ? bank_load(v, kt->names[v->bank_kind]) : NULL;
    }
    if (!w && v->pup.on) return v->pup.fighter[0] ? bank_load(v, v->pup.fighter) : NULL;
    // (a weapon gone by the time its request is played (one that asks its effect as it removes itself: Greninja's Water Shuriken's burst,
    // PtcGekkougaMizusyurikenBurst 0x03300013, asked by its status 5 just before its sys 0x21 9, sp_gekkouga_n_hold 471): a fighter bank's id
    // is 0x03KK00NN, KK the fighter kind (Fox's 0x0309, Pikachu's 0x030A, Ness's 0x030D), its bank the kind's; claim sm4sh.gekkouga.shuriken)
    const Entity *e = w && ent >= 0 && ent < w->nentities ? &w->entities[ent] : NULL;
    if (w && ent >= 0 && (!e || (e->kind != SM_KIND_FIGHTER && !sm4sh_is_weapon(e) && !item_fx(w, e))) && (id >> 24) == 0x03u) {
        const Sm4shKinds *kt = v->fs ? sm4sh_fs_kinds(v->fs) : NULL;
        const u32 k = (id >> 16) & 0xFFu;
        return kt && k < (u32)kt->n && kt->names[k] ? bank_load(v, kt->names[k]) : NULL;
    }
    if (!e) return NULL;
    const CharData *cd = NULL;
    if (e->kind == SM_KIND_FIGHTER) cd = entity_char(w, e);
    else if (e->kind == SM_KIND_ARTICLE && sm4sh_weapon_def(w, e)) cd = world_char(w, ((const Sm4shWeaponExt *)(const void *)e->game_ext)->chr);
    else if (item_fx(w, e)) {   // (a fighter's item, Mechakoopa: its maker's bank)
        const Entity *o = world_entity((World *)(uintptr_t)w, e->art.spawner);
        cd = o && o->kind == SM_KIND_FIGHTER ? entity_char(w, o) : NULL;
    }
    if (cd && cd->name && strchr(cd->name, '/')) {   // (an article's own body, "rosetta/tico": its fighter's bank, as its scripts' ids say)
        char fn[32];
        snprintf(fn, sizeof fn, "%.*s", (int)(strchr(cd->name, '/') - cd->name), cd->name);
        return bank_load(v, fn);
    }
    return cd && cd->name ? bank_load(v, cd->name) : NULL;
}

static bool live_used(const FxLive *l) { return l->handle || l->model; }

static FxLive *live_alloc(Sm4shVfx *v)
{
    for (u32 i = 0; i < MAX_INST; i++)
        if (!live_used(&v->live[i])) return &v->live[i];
    return NULL;
}

// --- the entries' models (claim sm4sh.fx.model) -------------------------------------------------------------------------------
// The game's effect table entry names a model folder beside (or instead of) its emitter set: the dust rings of the landing, dash, run
// and turn smoke, the knockdown crown, the spin winds, the hit shock waves. Ours plays it on the set's matrix (offset, rotation, size
// and follow as the request says) through its OMO and MTA from frame 0, and ends it when its animation has run out (a looping one
// with the request); a fade (the motion changed under a Terminate request, a kill by kind) ends it at once. Tier 4: the effect module's
// model code is not read; the life rule is the animation's length (the game's slots of model-only entries: EffCommonCrown 19 ticks
// against 21 frames, research/sm4sh/fx_sweep.md).

// Effect models laid out turned from the frame their request places them in: the request's rotation turns the model as authored, then
// this turn (degrees about x, y and z, applied to the model first). `skip` leaves parts out (bit k: the model's k-th mesh).
// (Pit's Guardian Orbitars' shield had one, -90 about x then 60 about y with its two glow quads left out, fitted while its meshes went
// through the inverse bind; in their bones' space (sm4sh_model.c) it stands with none, as Dark Pit's always did: claim sm4sh.pit.orbitar-shield.
// Pit's and Dark Pit's aerial discs (C05AttackAirN, C05AttackAirHi) had (90, 90, 0), fitted the same way; in bone space they stand as the
// game's with none: the neutral air's face-on round him, the forward air's flat round his arm with no cross crescent, nrm_pit_air /
// nrm_pitb_air 394 .. 412, nrm_pit_x_fair 402; claim sm4sh.pit.aerial-disc-turn)
// `world` keeps the frame's place and size but takes the world's axes: PSI Magnet's field (EffNessPsiMagnet / EffLucasPsiMagnet, asked on
// joint 1 with the joint's frame, so Lucas's 11.5 offset lies ahead of him) is authored round its z: its bubble shells (pSphere1 .. 3) bulge
// along +z and its bone 1 (group1_BILLBOARDV_, a camera-facing joint) spins them about z. The game's frames show it as a full blue sphere
// face-on round the fighter, from either side (sp_lucas_lw_laser / sp_ness_lw_laser 318 .. 350); on the joint's axes its z pointed along
// the facing and ours drew the shells edge-on, a thin arc in front of him (the R7-S4-COUNTER divergence sm4sh.pk.magnet-field-look). The
// world's axes face the side camera as the billboard would. Its shells are modelled in their bones' space too (sm4sh_model.c, as every
// effect model's). Tier 4 (the effect module's model placement is not read): claim sm4sh.pk.magnet-field-axes.
static const struct { const char *model; f32 rot[3]; u32 skip; bool world; } kModelOrient[] = {
    { "EffNessPsiMagnet", { 0.0F, 0.0F, 0.0F }, 0, true },
    { "EffLucasPsiMagnet", { 0.0F, 0.0F, 0.0F }, 0, true },
};

// A carrier under a y-axis billboard bone (claim sm4sh.fx.carrier-billboard): Cloud's EffCloudKyogiriStroke hangs dummy1 under kyoR_O_OBJ
// (rest turn 120 degrees about y) under kyoR_BILLBOARDYAXIS, and dummy2 under kyoL_O_OBJ (-120) under kyoL_BILLBOARDYAXIS. The game's
// Cross Slash stroke is drawn on the frame that turn makes with the eye's bearing about y, whatever the request's turn (-100 / 100 about
// y) or the facing: the draw log's emitter matrix is a pure y turn of the eye-to-stroke bearing + 120.2 degrees facing right on every
// frame as the camera drifts (sidebyside sp_cloud_s_hold, ticks 559 .. 582), - 120.1 facing left (sp_cloud_s_chain_l 554 .. 560). On the
// request's frame ours was the facing's 90 - 100, the stroke's quad seen nearly face-on: twice the game's width.
static bool billboard_turn(const Sm4shSkeleton *sk, s32 bone, Mat43 *turn, char *side)
{
    static const f32 zero[3] = { 0.0F, 0.0F, 0.0F };
    mat_local(turn, zero, zero, 1.0F);
    for (s32 j = bone; j >= 0 && (u32)j < sk->nbones; j = sk->bone[j].parent) {
        const char *bb = strstr(sk->bone[j].name, "BILLBOARDYAXIS");
        if (bb) {
            *side = bb - sk->bone[j].name >= 2 && bb[-1] == '_' ? bb[-2] : 0;
            return true;
        }
        const f32 k = 180.0F / 3.14159265F;
        f32 rot[3] = { sk->bone[j].r.x * k, sk->bone[j].r.y * k, sk->bone[j].r.z * k };
        Mat43 local, out;
        mat_local(&local, zero, rot, 1.0F);
        mat43_mul(&out, &local, turn);
        *turn = out;
    }
    return false;
}

// Sets m->carrier_bb and m->carrier_turn from the folder's skeleton (a carrier model's dummies).
static void carrier_billboard(Sm4shVfx *v, FxModel *m)
{
    if (!m->sm.part_bone || getenv("SM_S4FX_NOCARRIERBB")) return;
    char path[160];
    u32 n = 0;
    snprintf(path, sizeof path, "%s/model.vbn", m->dir);
    u8 *vbn = sm4sh_fs_read(v->fs, path, &n);
    Sm4shSkeleton sk;
    if (vbn && sm4sh_skeleton_load(vbn, n, &sk)) {
        bool have[2] = { false, false };
        for (u32 i = 0; i < m->sm.nparts; i++) {
            const u32 part = m->sm.parts[i];
            Mat43 turn;
            char side = 0;
            if (part >= m->sm.npart_bone || !billboard_turn(&sk, m->sm.part_bone[part], &turn, &side)) continue;
            const u32 k = side == 'L' ? 1u : 0u;
            if (!have[k]) m->carrier_turn[k] = turn, have[k] = true;
        }
        if (have[0] || have[1]) {
            m->carrier_bb = true;
            if (!have[0]) m->carrier_turn[0] = m->carrier_turn[1];
            if (!have[1]) m->carrier_turn[1] = m->carrier_turn[0];
        }
        sm4sh_skeleton_free(&sk);
    }
    free(vbn);
}

// The model folder `name` of bank `b`, imported on first use; NULL when it does not import. *idx: its index + 1.
static FxModel *model_get(Sm4shVfx *v, const Bank *b, const char *name, u16 *idx)
{
    char dir[128];
    snprintf(dir, sizeof dir, "%s/model/%s", b->dir, name);
    for (u32 i = 0; i < v->nmdl; i++)
        if (!strcmp(v->mdl[i].dir, dir)) {
            *idx = (u16)(i + 1);
            return v->mdl[i].ok ? &v->mdl[i] : NULL;
        }
    if (!v->mdl) v->mdl = calloc(MAX_MODELS, sizeof *v->mdl);
    if (!v->mdl || v->nmdl == MAX_MODELS) return NULL;
    FxModel *m = &v->mdl[v->nmdl++];
    snprintf(m->dir, sizeof m->dir, "%s", dir);
    char err[192];
    m->ok = sm4sh_effect_model_import(v->fs, dir, &m->sm, err, sizeof err);
    if (!m->ok) {
        if (v->log) fprintf(v->log, "{\"fx_model\":\"%s\",\"error\":\"%s\"}\n", dir, err);
        sm4sh_stage_model_free(&m->sm);
        return NULL;
    }
    for (u32 k = 0; k < sizeof kModelOrient / sizeof *kModelOrient; k++)
        if (!strcmp(name, kModelOrient[k].model)) {
            static const f32 zero[3] = { 0.0F, 0.0F, 0.0F };
            mat_local(&m->orient, zero, kModelOrient[k].rot, 1.0F);
            m->oriented = true;
            m->skip = kModelOrient[k].skip;
            m->world_axes = kModelOrient[k].world;
        }
    m->frames = m->sm.eff_frames ? m->sm.eff_frames : 1;
    m->loops = m->sm.eff_loops;
    // a model of "dummy" meshes alone (a quad of a fraction of a unit: Rosalina's EffRosettaGalaxyArc2 and EffRosettaTwinkleArc, Cloud's
    // EffCloudHakogekiScrape, the Final Smashes' EffFinXMain) is a carrier: its animated bone moves the entry's emitter set, and the quad
    // itself is not drawn (claim sm4sh.fx.model-carrier)
    m->carrier = -1;
    bool all_dummy = m->sm.nparts > 0 && m->sm.part_dummy;
    for (u32 i = 0; all_dummy && i < m->sm.nparts; i++) all_dummy = m->sm.parts[i] < m->sm.npart_bone && m->sm.part_dummy[m->sm.parts[i]];
    if (all_dummy && !SM_ENV_ONCE("SM_S4FX_NOCARRIER")) {
        m->carrier = (s32)m->sm.parts[0];
        for (u32 i = 0; i < m->sm.nparts && m->sm.parts[i] < 32; i++) m->skip |= 1u << m->sm.parts[i];
        carrier_billboard(v, m);
    }
    m->draw_part = malloc(sizeof *m->draw_part * (m->sm.rm.nd ? m->sm.rm.nd : 1));
    for (u32 d = 0; d < m->sm.rm.nd; d++) m->draw_part[d] = -1;
    for (u32 p = 0; p < m->sm.rm.np; p++)
        for (u32 d = m->sm.rm.p[p].first_draw; d < m->sm.rm.p[p].first_draw + m->sm.rm.p[p].ndraws && d < m->sm.rm.nd; d++) m->draw_part[d] = (s16)p;
    if (v->gpu.model_warm) v->gpu.model_warm(v->gpu.user, &m->sm.rm);
    *idx = (u16)(m - v->mdl + 1);
    return m;
}

// Start the entry's model `name` on live slot l at matrix mtx (l's other fields set).
static void model_start(Sm4shVfx *v, FxLive *l, const Bank *b, const char *name, const Mat43 *mtx)
{
    l->model = 0, l->pool = -1, l->mframe = 0, l->mtx = *mtx;
    static int off = -1;   // (dev A/B: $SM_S4FX_NOMODEL plays the sets alone, as before the models)
    if (off < 0) off = SM_ENV_ONCE("SM_S4FX_NOMODEL") ? 1 : 0;
    if (!name || !b || off) return;
    u16 idx = 0;
    FxModel *m = model_get(v, b, name, &idx);
    if (!m) {
        v->stats.model_fail++;
        if (v->log) fprintf(v->log, "{\"fx\":\"model-fail\",\"model\":\"%s\"}\n", name);
        return;
    }
    l->model = idx;
    v->stats.models++;
    if (!v->gpu.model_create) return;
    for (s16 k = 0; k < MODEL_POOL; k++) {
        if (m->busy[k]) continue;
        if (!m->gpu[k]) m->gpu[k] = v->gpu.model_create(v->gpu.user, &m->sm.rm);
        if (m->gpu[k]) m->busy[k] = true, l->pool = k;
        break;
    }
}

static void model_end(Sm4shVfx *v, FxLive *l)
{
    if (l->model && l->pool >= 0) v->mdl[l->model - 1].busy[l->pool] = false;
    l->model = 0, l->pool = -1;
}

// A live effect fades: its emitters stop and fade out, its model ends.
static void live_fade(Sm4shVfx *v, FxLive *l)
{
    if (l->handle) s4ptcl_fade(v->ptcl, l->handle);
    model_end(v, l);
    l->fading = true;
}

static f32 model_frame(const FxLive *l);

// The set's matrix on a carrier model (FxModel.carrier): the request's matrix moved to where the carrier's bone is at the model's frame.
static void carrier_matrix(Sm4shVfx *v, const FxLive *l, Mat43 *out)
{
    *out = l->mtx;
    if (!l->model) return;
    FxModel *fm = &v->mdl[l->model - 1];
    if (fm->carrier < 0 || (u32)fm->carrier >= fm->sm.npart_bone) return;
    u32 n = 0;
    const Mat43 *p = sm4sh_stage_eval(&fm->sm, model_frame(l), &n);
    if (!p || (u32)fm->carrier >= n) return;
    Mat43 base = l->mtx, pm;
    if (fm->oriented) mat43_mul(&base, &l->mtx, &fm->orient);
    mat43_mul(&pm, &base, &p[fm->carrier]);
    const f32 *o = fm->sm.part_org[fm->carrier];
    for (int c = 0; c < 3; c++) out->m[3][c] = pm.m[0][c] * o[0] + pm.m[1][c] * o[1] + pm.m[2][c] * o[2] + pm.m[3][c];
    if (!fm->carrier_bb || !v->has_eye) return;
    // (a billboard carrier, carrier_billboard: y the frame's own, z the eye's bearing square to it, then the bones' rest turn below the
    // billboard; the frame's size kept. The eye is the last frame's: no draw yet, the request's frame stays)
    f32 Y[3] = { base.m[1][0], base.m[1][1], base.m[1][2] }, Z[3], X[3];
    f32 size = sqrtf(base.m[0][0] * base.m[0][0] + base.m[0][1] * base.m[0][1] + base.m[0][2] * base.m[0][2]);
    f32 ly = sqrtf(Y[0] * Y[0] + Y[1] * Y[1] + Y[2] * Y[2]);
    if (ly <= 0.0F) return;
    for (int c = 0; c < 3; c++) Y[c] /= ly, Z[c] = v->eye[c] - out->m[3][c];
    const f32 d = Z[0] * Y[0] + Z[1] * Y[1] + Z[2] * Y[2];
    for (int c = 0; c < 3; c++) Z[c] -= Y[c] * d;
    const f32 lz = sqrtf(Z[0] * Z[0] + Z[1] * Z[1] + Z[2] * Z[2]);
    if (lz <= 1e-6F) return;
    for (int c = 0; c < 3; c++) Z[c] /= lz;
    X[0] = Y[1] * Z[2] - Y[2] * Z[1], X[1] = Y[2] * Z[0] - Y[0] * Z[2], X[2] = Y[0] * Z[1] - Y[1] * Z[0];
    const f32 *B[3] = { X, Y, Z };
    const Mat43 *T = &fm->carrier_turn[l->left ? 1 : 0];
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) out->m[r][c] = (T->m[r][0] * B[0][c] + T->m[r][1] * B[1][c] + T->m[r][2] * B[2][c]) * size;
}

static void live_matrix(Sm4shVfx *v, FxLive *l, const Mat43 *m)
{
    l->mtx = *m;
    if (!l->handle) return;
    Mat43 c;
    carrier_matrix(v, l, &c);
    s4ptcl_set_matrix(v->ptcl, l->handle, &c);
}

// The model's frame now (its first step shows frame 0).
static f32 model_frame(const FxLive *l) { return (l->mframe ? (f32)(l->mframe - 1) : 0.0F) + (l->smooth ? l->racc : 0.0F); }

// Live slot l's model posed in the world: the palette (pal[*npal]) and its parts shown now (parts[], returned). The materials' states
// go to its upload when `g` is given.
static u32 model_pose(Sm4shVfx *v, const FxLive *l, void *g, Mat43 *pal, u32 cap, u32 *npal, u32 *parts)
{
    FxModel *fm = &v->mdl[l->model - 1];
    f32 fr = model_frame(l);
    u32 n = 0, nd = 0, non = 0;
    const Mat43 *p = sm4sh_stage_eval(&fm->sm, fr, &n);
    if (n > cap) n = cap;
    Mat43 base = l->mtx;
    if (fm->world_axes)
        for (u32 r = 0; r < 3; r++) {
            const f32 *a = l->mtx.m[r];
            const f32 len = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
            for (u32 k = 0; k < 3; k++) base.m[r][k] = r == k ? len : 0.0F;
        }
    else if (fm->oriented) mat43_mul(&base, &l->mtx, &fm->orient);
    for (u32 i = 0; i < n; i++) mat43_mul(&pal[i], &base, &p[i]);
    *npal = n;
    const u8 *on = NULL;
    const Sm4shStageDraw *sd = sm4sh_stage_mta_eval(&fm->sm, fr, &nd, &on, &non);
    // (a tinted instance sets every draw's material, its colour times the tint by a last stage: x 2 by the stage's scale, so a channel
    // past 1, the Limit stroke's blue 1.5, is kept)
    const bool all = l->tinted || (l->pool >= 0 && fm->tinted[l->pool]);
    if (g && l->pool >= 0) fm->tinted[l->pool] = l->tinted;
    const u32 ndraw = all ? fm->sm.rm.nd : nd;
    for (u32 i = 0; g && (sd || all) && v->gpu.model_part_material && i < ndraw; i++) {
        s32 di = -1;
        if (all) {
            for (u32 k = 0; sd && k < nd; k++)
                if (sd[k].draw == i) di = (s32)k;
        } else di = (s32)i;
        const u32 dr = di >= 0 ? sd[di].draw : i;
        if (dr >= fm->sm.rm.nd || fm->draw_part[dr] < 0) continue;
        RmDraw t = fm->sm.rm.d[dr];
        static const u8 kMap[3] = { 0, 1, 3 };
        if (di >= 0) {
            for (int j = 0; j < 3; j++)
                if (sd[di].mask & (1 << j)) memcpy(t.texmtx[kMap[j]], sd[di].mtx[j], sizeof t.texmtx[0]);
            if (sd[di].gain_stage && sd[di].gain_stage < RM_STAGES) memcpy(t.stage[sd[di].gain_stage].k, sd[di].k, 4);
            if (sd[di].tex_slot >= 0 && sd[di].tex_slot < RM_MAPS) t.tex[sd[di].tex_slot] = sd[di].tex;
        }
        if (l->tinted && t.nstages > 0 && t.nstages < RM_STAGES) {
            RmStage *st = &t.stage[t.nstages];
            memset(st, 0, sizeof *st);
            st->cin[0] = st->ain[0] = RM_IN_ZERO;
            st->cin[1] = (u8)(RM_IN_STAGEC + t.nstages - 1), st->ain[1] = (u8)(RM_IN_STAGEA + t.nstages - 1);
            st->cin[2] = RM_IN_KC, st->ain[2] = RM_IN_ONE;
            st->cin[3] = st->ain[3] = RM_IN_ZERO;
            st->cop = st->aop = RM_OP_ADD;
            st->cscale = RM_SCALE_2, st->ascale = RM_SCALE_1;
            st->map = -1;
            for (u32 c = 0; c < 3; c++) {
                const f32 k = l->tint[c] * 127.5F;
                st->k[c] = (u8)(k < 0.0F ? 0.0F : k > 255.0F ? 255.0F : k + 0.5F);
            }
            st->k[3] = 255;
            t.nstages++;
        }
        v->gpu.model_part_material(v->gpu.user, g, (u32)fm->draw_part[dr], &t);
    }
    u32 np = 0;
    for (u32 i = 0; i < fm->sm.nparts; i++) {
        u32 q = fm->sm.parts[i];
        if (q < 32 && ((fm->skip >> q) & 1u)) continue;
        if (!on || q >= non || on[q]) parts[np++] = q;
    }
    return np;
}

static void models_draw(Sm4shVfx *v, const World *w, VfxDrawList *dl)
{
    if (!v->gpu.model_create) return;
    static Mat43 pal[256];
    static u32 parts[256];
    for (u32 i = 0; i < MAX_INST; i++) {
        const FxLive *l = &v->live[i];
        if (!l->model || l->pool < 0) continue;
        void *g = v->mdl[l->model - 1].gpu[l->pool];
        u32 npal = 0, np = model_pose(v, l, g, pal, 256, &npal, parts);
        if (!np) continue;
        vfx_dl_model(dl, g, parts, np, pal, npal, NULL);
        // ($SM_S4FX_LOG) a status code request's model as it is drawn: Witch Time's clocks (tools/test_app_witch_clock.py)
        if (v->log && l->code_h)
            fprintf(v->log, "{\"fx_draw\":\"%08X\",\"tick\":%u,\"ent\":%d,\"h\":\"%08X\",\"frame\":%.3f,\"at\":[%.3f,%.3f,%.3f],\"parts\":%u}\n", l->id,
                    w ? (unsigned)w->tick : 0u, (int)l->ent, l->code_h, (double)model_frame(l), (double)l->mtx.m[3][0], (double)l->mtx.m[3][1],
                    (double)l->mtx.m[3][2], np);
        // drawn where it is (no pull toward the camera): the game draws effect models in the effect layer with their z test. Witch Time's
        // clock is the exception: its hands and pivot show over the slowed fighter's chest in the game's frames (sp_bayonetta_wt_fsmash
        // 420 .. 580, _mii), where on the bust joint ours stood half inside the body
        if (!l->front && dl->nop && dl->op[dl->nop - 1].kind == VFX_OP_MODEL) dl->op[dl->nop - 1].mflags |= VFX_MODEL_NO_ZBIAS;
    }
}

static u32 mix_seed(const SimEvent *ev) { return (ev->tick * 2654435761u) ^ ((u32)ev->entity * 40503u) ^ (ev->seq * 2246822519u) ^ ev->args[1]; }

// The common attack streaks take the requesting fighter's colour (claim sm4sh.fx.streak-colour): fighter_param 316 .. 327 are four rgb set
// colours, read here in the order of the common bank's sets PtcCommonAttackArc, AttackArcB, AttackLine, AttackLineB (Fox (0.7, 0.5, 3) and
// (0.65, 0.4, 3): his purple-blue arcs, Cemu gfx_s4fx_fox_air 418 / 500 / 580; Mario (2, 0.8, 0.35) and (3, 0.7, 0.2), the latter Ultimate's
// common_effect_0 of him, claim ult.vfx.common-effect-colour). A request with its own colour (the _COLOR commands) keeps it.
// SM_S4FX_NOSTREAKCOL=1: white, as before.
#define S4_FP_STREAK_COLOUR 316u
static void common_streak_colour(Sm4shVfx *v, const World *w, s32 ent, const Bank *b, u32 set, u32 h)
{
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_S4FX_NOSTREAKCOL") ? 1 : 0;
    if (off || !w || ent < 0 || ent >= w->nentities || strcmp(b->name, "")) return;
    const Entity *e = &w->entities[ent];
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return;
    static const char *const kSets[4] = { "PtcCommonAttackArc", "PtcCommonAttackArcB", "PtcCommonAttackLine", "PtcCommonAttackLineB" };
    const char *nm = s4eft_set_name(b->eft, set);
    for (u32 k = 0; nm && k < 4; k++) {
        if (strcmp(nm, kSets[k])) continue;
        const u32 f = S4_FP_STREAK_COLOUR + 3u * k;
        const f32 c[4] = { sm4sh_fp_plain(w, e, f), sm4sh_fp_plain(w, e, f + 1), sm4sh_fp_plain(w, e, f + 2), 1.0F };
        if (c[0] > 0.0F || c[1] > 0.0F || c[2] > 0.0F) s4ptcl_set_color(v->ptcl, h, c);
        return;
    }
}

// Start effect `id` for entity `ent`. Returns the live slot + 1, 0 when nothing was started.
static u32 start_effect(Sm4shVfx *v, const World *w, s32 ent, u32 verb, u32 id, s32 joint, const Mat43 *local, u32 flags, u32 seed, const f32 *rgba)
{
    v->stats.requests++;
    // id 0 (bank 0: Peach's item throw, Fox's Fox Illusion, Pit's and Mega Man's throws ask Graphic_Effect(0, ..)) names no bank: the
    // game's effect module takes the request and starts nothing (claim sm4sh.fx.id-zero: 6 of 6 such requests in the FX sweep)
    if (!(id >> 16)) {
        v->stats.unknown_bank++;
        return 0;
    }
    Bank *b = bank_of(v, w, ent, id);
    if (!b) {
        v->stats.unknown_bank++;
        return 0;
    }
    Sm4shEfcEntry en = sm4sh_efc_entry(&b->efc, id & 0xFFFF);
    // R.O.B.'s Arm Rotor blur: the script asks entry 19 (EffRobotArmspin01, the red one) and the game draws the one of his colour, entries
    // 19 .. 26 one per colour (02 grey, 03 gold ..): the grey in slot 0 (sp_robot_s 412; claim sm4sh.robot.costume-order)
    if (id == 0x031F0013u && w && ent >= 0 && ent < w->nentities && w->entities[ent].kind == SM_KIND_FIGHTER) {
        const s32 port = w->entities[ent].fighter.port;
        const s32 colour = sm4sh_costume_colour("robot", port >= 0 && port < 8 ? v->costume[port] : 0);
        if (colour > 0 && colour < 8) {
            const Sm4shEfcEntry ec = sm4sh_efc_entry(&b->efc, (id & 0xFFFF) + (u32)colour);
            if (ec.model) en = ec;
        }
    }
    if (v->log)
        fprintf(v->log, "{\"fx\":\"%s\",\"ent\":%d,\"id\":\"%08X\",\"set\":\"%s\",\"model\":\"%s\",\"joint\":%d,\"flags\":%u,\"efc\":%u}\n",
                verb == VERB_FOLLOW ? "follow" : "place", ent, id, en.set >= 0 ? s4eft_set_name(b->eft, (u32)en.set) : "", en.model ? en.model : "", joint, flags, en.flags);
    if (en.set < 0) {
        if (!en.model) {
            v->stats.no_set++;
            return 0;
        }
        v->stats.model_only++;
    }
    FxLive *l = live_alloc(v);
    Mat43 base, m, loc = *local;
    if (!l) return 0;
    // The Gunship's burners (joint 2000 at (5, -60, +-12)): the game's stand a tenth of that under the ship's engines (the offset is in
    // the weapon model's units; claim sm4sh.entry.gunship-burner-joint)
    if (joint == 2000 && w && ent >= 0 && ent < w->nentities && w->entities[ent].kind == SM_KIND_ARTICLE) {
        const Sm4shWeaponDef *wd = sm4sh_weapon_def(w, &w->entities[ent]);
        if (wd && !strcmp(wd->name, "gunship")) {
            for (int q = 0; q < 3; q++) loc.m[3][q] *= 0.1F, loc.m[q][q] *= 0.5F;
            local = &loc;
        }
    }
    if (joint == S4CODE_JOINT_WORLD) {   // (the status code's request at a world point: the offset is the place, sm4sh_msc_fx.h)
        memset(&base, 0, sizeof base);
        base.m[0][0] = base.m[1][1] = base.m[2][2] = 1.0F;
    } else if (!fx_frame(v, w, ent, joint, &base)) return 0;
    if (v->req_world_axes)
        for (u32 r = 0; r < 3; r++)
            for (u32 k = 0; k < 3; k++) base.m[r][k] = r == k ? 1.0F : 0.0F;
    if (!(flags & FL_JOINT_FRAME)) {
        // (claim sm4sh.fx.place-frame) the offset along the facing, up and toward the camera; the set keeps the joint's axes. A world point's
        // offset is the place itself, whichever way the requester faces (Witch Time's effects on a fighter of another game, Pac-Man's
        // pellet dots: they were mirrored to the far side of the stage's centre when their requester faced left)
        f32 f = w && joint != S4CODE_JOINT_WORLD && w->entities[ent].posture.facing < 0 ? -1.0F : 1.0F;
        base.m[3][0] += f * loc.m[3][0], base.m[3][1] += loc.m[3][1], base.m[3][2] += loc.m[3][2];
        loc.m[3][0] = loc.m[3][1] = loc.m[3][2] = 0.0F;
    }
    mat43_mul(&m, &base, &loc);
    const bool face_on = joint != S4CODE_JOINT_WORLD && en.set >= 0 && face_on_set(b->eft, en.set);
    if (face_on) face_on_matrix(&m, &loc);
    u32 h = 0;
    if (en.set >= 0) {
        h = s4ptcl_spawn(v->ptcl, b->eft, (u32)en.set, &m, seed);
        if (!h) return 0;
        if (rgba) s4ptcl_set_color(v->ptcl, h, rgba);
        else common_streak_colour(v, w, ent, b, (u32)en.set, h);
    }
    memset(l, 0, sizeof *l);
    l->handle = h, l->ent = ent, l->joint = joint, l->id = id, l->flags = flags & 0xFFFFu, l->local = *local, l->follow = verb == VERB_FOLLOW;
    l->world_axes = v->req_world_axes, l->face_on = face_on;
    if (flags >> 16) {   // (LAST_EFFECT_SET_RATE: steps whole frames at that rate on average, divergence sm4sh.fx.rate-steps)
        l->rate = (f32)(flags >> 16) / 1000.0F;
        if (h) s4ptcl_set_rate(v->ptcl, h, l->rate);
    }
    model_start(v, l, b, en.model, &m);
    if (!live_used(l)) return 0;
    // (an entry with flag 0x10 runs its model again until it is ended: Ike's EffIkeHunkaSwordFlare, 21 frames, stays the 67 ticks of
    // his Eruption's end to the status change, the game's slots; Pit's rapid jab's EffPitC00Attack100 to its EFFECT_OFF; claim
    // sm4sh.fx.efc-loop)
    if (en.model && (en.flags & 0x10)) l->flags |= FL_ENT_LIFE;
    if (!w) {   // the puppet's
        l->motion = v->pup.motion;
        v->stats.started++;
        return (u32)(l - v->live) + 1;
    }
    const Entity *e = &w->entities[ent];
    l->motion = e->kind == SM_KIND_FIGHTER ? sm4sh_cext(e)->motion : sm4sh_is_weapon(e) ? sm4sh_cwext(e)->motion : -1;
    l->status = e->kind == SM_KIND_FIGHTER ? (s32)sm4sh_cext(e)->status : -1;
    l->left = e->posture.facing < 0;
    l->serial = e->kind == SM_KIND_ARTICLE ? e->link.serial + 1 : 0;
    v->stats.started++;
    return (u32)(l - v->live) + 1;
}

// --- the stage's ambient sets -------------------------------------------------------------------------------------------------
// (claim sm4sh.stage.ambient-sets, tier 4: which of the stage module's effects run by themselves is its code; the rule is read
// from the data's names and checked against the game's draw log, research/sm4sh/omega_backgrounds.md)

// "PtcXEmblem_02_always_Kemuri01": the section number between underscores (2); -1 when the name has none.
static s32 set_section(const char *n)
{
    for (const char *p = n; *p; p++)
        if (p[0] == '_' && p[1] >= '0' && p[1] <= '9' && p[2] >= '0' && p[2] <= '9' && p[3] == '_') return (p[1] - '0') * 10 + (p[2] - '0');
    return -1;
}

// Ambient sets whose locator names no place: the stage code starts them at the stage's origin (the set's emitters carry the
// places). Each is a set a game frame's draw count showed running (Boxing Ring: 4 fires + dustA = 5 instanced draws).
static bool origin_set(const char *name)
{
    static const char *const kSets[] = { "PtcPunchOut_00_always_dustA" };
    for (size_t i = 0; i < sizeof kSets / sizeof *kSets; i++)
        if (!strcmp(name, kSets[i])) return true;
    return false;
}

// Sets that run by themselves though their names do not say so: a bank holding nothing but the scenery's one set (Midgar's factory smoke).
static bool ambient_named(const char *name) { return !strcmp(name, "PtcMidgarMakoroSmoke"); }

// Ticks between starts of a set: 0 when an emitter never ends (the set runs for the match), else the longest emission plus life.
static u32 set_period(const S4Eft *eft, u32 set)
{
    u32 n = s4eft_set_nemitters(eft, set), per = 0;
    for (u32 i = 0; i < n; i++) {
        S4EftEmitterInfo in;
        if (!s4eft_emitter_info(eft, set, i, &in)) continue;
        if (in.end >= 0x7FFFFF00 || in.life >= 0x7FFFFF00) return 0;   // (never ends, or its particles never die)
        s32 e = in.end + in.life + 1;
        if (e > 0 && (u32)e > per) per = (u32)e;
    }
    return per ? per : 1;
}

static bool stage_add(Sm4shVfx *v, s32 set, const Sm4shLocator *l, u32 *cap)
{
    if (v->nsfx == *cap) {
        *cap = *cap ? *cap * 2 : 16;
        v->sfx = realloc(v->sfx, sizeof *v->sfx * *cap);
    }
    StageFx *f = &v->sfx[v->nsfx++];
    memset(f, 0, sizeof *f);
    f->set = set;
    f->size = 1.0F;
    snprintf(f->name, sizeof f->name, "%s", s4eft_set_name(v->sbank.eft, (u32)set));
    f->period = set_period(v->sbank.eft, (u32)set);
    if (l) {
        for (u32 k = 0; k < 3; k++) f->pos[k] = l->pos[k], f->rot_deg[k] = l->rot[k] * (180.0F / 3.14159265F);
        f->size = l->scale[0];
        if (l->model[0]) {
            f->joint = sm4sh_stage_joint_open(v->fs, v->stage, l->model, l->joint);
            if (!f->joint) {   // (the carrier is not there: the set would stand at the wrong place)
                v->nsfx--;
                return false;
            }
        }
    }
    return true;
}

static void stage_load(Sm4shVfx *v, const char *folder)
{
    snprintf(v->stage, sizeof v->stage, "%s", folder);
    char dir[160], path[192];
    sm4sh_stage_dir(folder, dir, sizeof dir);
    snprintf(path, sizeof path, "%s/effect", dir);
    if (!bank_open(v, &v->sbank, path, "effect")) return;
    Sm4shLocator *locs = NULL;
    u32 nl = 0, nb = s4eft_nsets(v->sbank.eft), cap = 0;
    bool *placed = calloc(nb ? nb : 1, 1);
    snprintf(path, sizeof path, "%s/effect/effect_locator.xmb", dir);
    u32 n = 0;
    v->sloc_bytes = sm4sh_fs_read(v->fs, path, &n);
    if (v->sloc_bytes) nl = sm4sh_locators_parse(v->sloc_bytes, n, &locs);
    for (u32 i = 0; i < nl; i++) {
        s32 set = s4eft_find(v->sbank.eft, locs[i].effect);
        if (set < 0) continue;
        placed[set] = true;
        const char *nm = locs[i].effect;
        if (!(strstr(nm, "_always_") || locs[i].type == 1 || ambient_named(nm)) || set_section(nm) > 0) continue;
        size_t ln = strlen(nm);
        if (ln > 3 && !strcmp(nm + ln - 3, "_Hi")) continue;   // (the same effect in its other quality: the base set plays)
        stage_add(v, set, &locs[i], &cap);
    }
    for (u32 set = 0; set < nb; set++)
        if (!placed[set] && origin_set(s4eft_set_name(v->sbank.eft, set))) stage_add(v, (s32)set, NULL, &cap);
    free(locs);
    free(placed);
}

// Where stage locator `f` stands on the stage's clock `tick`, as a particle set's matrix.
static void stage_matrix(StageFx *f, f32 tick, Mat43 *out)
{
    Mat43 b, loc;
    mat_identity(&b);
    if (f->joint) sm4sh_stage_joint_eval(f->joint, tick, &b);
    // the offset in the joint's own frame (its scale included); the set takes the joint's axes at unit length, as a fighter's joint does
    f32 p[3];
    for (u32 r = 0; r < 3; r++) p[r] = b.m[0][r] * f->pos[0] + b.m[1][r] * f->pos[1] + b.m[2][r] * f->pos[2] + b.m[3][r];
    for (u32 k = 0; k < 3; k++) {
        f32 l = sqrtf(b.m[k][0] * b.m[k][0] + b.m[k][1] * b.m[k][1] + b.m[k][2] * b.m[k][2]);
        if (l > 1e-6F) b.m[k][0] /= l, b.m[k][1] /= l, b.m[k][2] /= l;
    }
    b.m[3][0] = p[0], b.m[3][1] = p[1], b.m[3][2] = p[2];
    static const f32 kZero[3] = { 0.0F, 0.0F, 0.0F };
    mat_local(&loc, kZero, f->rot_deg, f->size);
    mat43_mul(out, &b, &loc);
}

// The ambient sets start with the stage (the first tick this is asked) and again every period for the finite ones.
static void stage_derive(Sm4shVfx *v, Vfx *vfx, u64 tick)
{
    if (!v->nsfx || !vfx) return;
    if (!v->st_started) v->st_started = true, v->st_t0 = tick;
    if (tick < v->st_t0) return;
    for (u32 i = 0; i < v->nsfx; i++) {
        const StageFx *f = &v->sfx[i];
        if (tick != v->st_t0 && (!f->period || (tick - v->st_t0) % f->period)) continue;
        SimEvent ev;
        memset(&ev, 0, sizeof ev);
        ev.tick = (u32)tick, ev.entity = -1, ev.seq = S4VFX_STAGE_SEQ0 + i, ev.game = SM_GAME_SM4SH, ev.kind = S4VFX_EV_STAGE;
        ev.args[0] = i, ev.nargs = 1;
        vfx_event(vfx, &ev);
    }
}

static u32 start_stage(Sm4shVfx *v, const World *w, u32 idx, u32 seed)
{
    v->stats.requests++;
    if (idx >= v->nsfx) return 0;
    StageFx *f = &v->sfx[idx];
    if (v->log)
        fprintf(v->log, "{\"fx\":\"stage\",\"id\":%u,\"set\":\"%s\",\"model\":\"%s\"}\n", idx, f->name, f->joint ? "joint" : "");
    FxLive *l = live_alloc(v);
    if (!l) return 0;
    Mat43 m;
    stage_matrix(f, w ? (f32)w->tick : 0.0F, &m);
    u32 h = s4ptcl_spawn(v->ptcl, v->sbank.eft, (u32)f->set, &m, seed);
    if (!h) return 0;
    memset(l, 0, sizeof *l);
    l->handle = h, l->ent = -1, l->id = idx, l->motion = -1, l->stage = (s32)idx + 1, l->follow = f->joint != NULL;
    v->stats.started++;
    return (u32)(l - v->live) + 1;
}

// --- deriving the requests ------------------------------------------------------------------------------------------------
// A command as the adapter's request event (the match's and the puppet's).
static void cmd_event(u64 tick, s32 ent, u32 seq, const Cmd *c, s32 facing, SimEvent *out)
{
    SimEvent ev;
    memset(&ev, 0, sizeof ev);
    ev.tick = (u32)tick, ev.entity = ent, ev.seq = S4VFX_SEQ0 + seq, ev.game = SM_GAME_SM4SH, ev.kind = S4VFX_EV_EFFECT;
    ev.args[0] = c->verb, ev.args[1] = facing < 0 ? c->id_left : c->id, ev.args[2] = (u32)c->joint;
    // (a *_FLIP request made facing left carries its EF_FLIP axis in the verb's top byte: S4VFX_VERB / S4VFX_MIRROR)
    if (facing < 0 && c->mirror && (c->verb == VERB_PLACE || c->verb == VERB_FOLLOW)) ev.args[0] |= c->mirror << 24;
    for (u32 i = 0; i < 3; i++) {
        ev.args[3 + i] = ubits(c->pos[i]), ev.args[6 + i] = ubits(c->rot[i]);
        ev.args[11 + i] = ubits(c->rnd_pos[i]), ev.args[14 + i] = ubits(c->rnd_rot[i]);
        ev.args[17 + i] = ubits(c->color[i]);
    }
    ev.args[9] = ubits(c->size), ev.args[10] = c->flags & 0xFFFFu;
    if (c->flags & S4VFX_FL_COLOR0) ev.args[0] |= S4VFX_A0_COLOR0;
    if (c->flags & S4VFX_FL_TINT) ev.args[0] |= S4VFX_A0_TINT;
    // (the code rows' own flags past the 16 bits args[10] holds: before, they were cut off there and read back as S4VFX_FL_COLOR0 / _TINT,
    // so R.O.B.'s jets never ended as he landed and Greninja's Water Shuriken star was never sized by its weapon (drawn at 1 for 0.4 .. 1.2:
    // the 2026-12-30 playtest's "the star is the wrong size"; claim sm4sh.gekkouga.shuriken-fx-scale))
    if (c->flags & FL_TILL_LAND) ev.args[0] |= S4VFX_A0_TILL_LAND;
    if (c->flags & FL_ART_SCALE) ev.args[0] |= S4VFX_A0_ART_SCALE;
    if ((c->verb == VERB_PLACE || c->verb == VERB_FOLLOW) && c->rate > 0.0F && c->rate != 1.0F)   // (the rate in thousandths, flags' top half)
        ev.args[10] |= (u32)(c->rate * 1000.0F + 0.5F) << 16;
    if (c->verb == VERB_TRAIL || c->verb == VERB_TRAIL_OFF) ev.args[2] = (u32)c->joint, ev.args[9] = c->len, ev.args[10] = (u32)c->joint2, ev.args[11] = c->id2;
    if (c->verb == VERB_TRAIL) ev.args[12] = c->glint;   // (its glint's effect: the trail ends it)
    if (c->verb == VERB_OVERLAY) ev.args[12] = c->len;
    ev.nargs = 20;
    *out = ev;
}

// A _WORK command's effect id: the fighter's work int it names (0x10.. instance ints; 0: unset, nothing asked). The game's own code sets
// these (the MSC never names them): ours takes the values the FX sweep's requests show for costume 0 (claim sm4sh.fx.work-ids: the
// command's joint, offset, rotation and size joined to the game's request; Bayonetta's Blue sets, Cloud's sword flare out of Limit).
static const struct { const char *fighter; u32 var, id; } kWorkIds[] = {
    { "cloud", 0x10000088u, 0x03370000u },     { "cloud", 0x10000089u, 0x0337001Fu },
    // (the Limit Climhazzard's sword, SpecialHi_LB / SpecialAirHi_LB's EFFECT_FOLLOW_WORK 0x1000008A at frame 6: EffCloudClimhazzardSwordLB,
    // 0x3370020 on joint 25, meter_cloud_limit_hi 545. Unset, ours asked nothing and the Limit climb had no blue sword)
    { "cloud", 0x1000008Au, 0x03370020u },
    { "bayonetta", 0x10000090u, 0x0338000Cu }, { "bayonetta", 0x10000091u, 0x0338000Du }, { "bayonetta", 0x10000092u, 0x0338000Eu },
    { "bayonetta", 0x10000093u, 0x0338000Fu }, { "bayonetta", 0x10000097u, 0x0338001Bu }, { "bayonetta", 0x10000098u, 0x0338002Bu },
    { "bayonetta", 0x10000099u, 0x0338002Fu }, { "bayonetta", 0x1000009Au, 0x03380030u },
    // (her rapid jab's fists, Bullet Arts: Attack100's EFFECT_WORK 0x10000094 at its frame 1 and 0x10000095 at 14, Attack100Start's 0x10000096 at 15;
    // the game asks 0x3380010, 0x3380011, 0x3380012 on joint 1 (sp_bayonetta_jab100's effect log, 446 .. 522). Unset, ours asked nothing: the
    // 2026-12-28 playtest's "the multi-hit jab is missing its fist effects", 194704_bayonetta note 2)
    { "bayonetta", 0x10000094u, 0x03380010u }, { "bayonetta", 0x10000095u, 0x03380011u }, { "bayonetta", 0x10000096u, 0x03380012u },
};
static u32 work_id(const World *w, s32 ent, u32 var)
{
    if (!w || ent < 0 || ent >= w->nentities || w->entities[ent].kind != SM_KIND_FIGHTER || w->entities[ent].game != SM_GAME_SM4SH) return 0;
    const Entity *e = &w->entities[ent];
    const Sm4shExt *x = sm4sh_cext(e);
    for (u32 i = 0; i < S4_MSC_IINT; i++)
        if (x->mw.iint_id[i] == var && x->mw.iint[i]) return (u32)x->mw.iint[i];
    const Sm4shChar *c = sm4sh_char(w, e);
    for (u32 i = 0; c && c->base.name && i < sizeof kWorkIds / sizeof kWorkIds[0]; i++)
        if (kWorkIds[i].var == var && !strcmp(kWorkIds[i].fighter, c->base.name)) return kWorkIds[i].id;
    return 0;
}

static void emit(Sm4shVfx *v, Vfx *vfx, const World *w, u64 tick, s32 ent, u32 *seq, const Cmd *c, s32 facing)
{
    Cmd wc;
    if ((c->id >> 24) == 0x10) {
        wc = *c;
        wc.id = wc.id_left = work_id(w, ent, c->id);
        if (!wc.id) return;
        c = &wc;
    }
    SimEvent ev;
    cmd_event(tick, ent, (*seq)++, c, facing, &ev);
    if (v->sink || v->observe) {   // a census (what the request names, not played) or the sweep's observer (played too)
        const char *set = "", *model = "";
        Bank *b = bank_of(v, w, ent, ev.args[1]);
        if (b) {
            Sm4shEfcEntry en = sm4sh_efc_entry(&b->efc, ev.args[1] & 0xFFFF);
            if (en.set >= 0) set = s4eft_set_name(b->eft, (u32)en.set);
            if (en.model) model = en.model;
        }
        if (v->sink) {
            v->sink(v->sink_user, &ev, set, model);
            return;
        }
        v->observe(v->observe_user, &ev, set, model);
    }
    vfx_event(vfx, &ev);
    if (c->verb == VERB_TRAIL && c->glint && !(v->sink || v->observe)) {
        // the trail's glint: a follow request of its effect on its joint, in the joint's frame, ended by the trail (trail_step)
        Cmd g;
        memset(&g, 0, sizeof g);
        g.verb = VERB_FOLLOW, g.id = g.id_left = c->glint, g.joint = c->glint_joint, g.size = c->glint_size;
        g.flags = FL_JOINT_FRAME | FL_TERMINATE;
        for (u32 i = 0; i < 3; i++) g.pos[i] = c->glint_pos[i], g.rot[i] = c->glint_rot[i];
        emit(v, vfx, w, tick, ent, seq, &g, facing);
    }
}

// The items whose own effect scripts run (animcmd/item/<name>/effect.bin, keyed by the item's motion hashes like its game script): Mechakoopa's
// blast (its motion 13: PtcCommonBomb 0x17 and Bowser Jr.'s 0x10 on itself, sp_koopajr_lw 538); claim sm4sh.fx.item-scripts. R.O.B.'s Gyro
// and the Banana Peel too, on item_clock_lag's clock (claim sm4sh.fx.item-clock). The other items' scripts are not checked against the game.
// An item's effect script clock (R.O.B.'s Gyro, the Banana Peel): a frame behind its motion; its frame-0 commands asked the tick after the
// motion's first when it was made or thrown that tick, on that tick when it changed its own motion (sp_robot_lw_pick's effect log: the shot's
// sparks 423 for the Gyro made at 422, the thrown spin's 708 for the throw at 707; the lying smoke 600 then 619, as it lies at 600; the lost
// hop's 0x01000021 at 821, the Banana Peel's at sp_diddy_lw_slip 465, the tick before they go). False: nothing to run this tick.
static bool item_clock_lag(f32 *pf, f32 *cf, bool now, bool was_held, f32 *held)
{
    *held = 0.0F;
    if (*pf < 0.0F) {   // (the motion's first tick: its frame-0 commands now only for a change of its own)
        if (!now) *held = 1.0F;
        return now;
    }
    if (was_held && *pf == 0.0F && *cf <= 1.0F) {   // (the tick after one held back: the frame-0 commands now)
        *pf = -1.0F, *cf = 0.0F;
        return true;
    }
    *cf = *cf > 1.0F ? *cf - 1.0F : 0.0F;
    *pf = *pf > 1.0F ? *pf - 1.0F : 0.0F;
    return true;
}

static const Sm4shItemDef *item_fx(const World *w, const Entity *e)
{
    const Sm4shItemDef *d = e->kind == SM_KIND_ARTICLE && !sm4sh_weapon_def(w, e) ? sm4sh_item_def(w, e) : NULL;
    return d && (!strcmp(d->name, "mechakoopa") || !strcmp(d->name, "robotgyro") || !strcmp(d->name, "banana")) ? d : NULL;
}

static void record(Hist *h, const World *w, u64 tick)
{
    h->tick = tick, h->valid = true;
    for (s32 i = 0; i < w->nentities && i < SM_MAX_ENTITIES; i++) {
        const Entity *e = &w->entities[i];
        h->kind[i] = (u8)e->kind, h->motion[i] = -1, h->frame[i] = 0.0F, h->status[i] = -1, h->stopped[i] = 0, h->dmg_hash[i] = 0, h->dmg_t0[i] = 0, h->sclock[i] = 0.0F, h->hit_by[i] = -1, h->fly_t0[i] = 0, h->fly_in[i] = 0, h->ice_out[i] = 0;
        if (e->game != SM_GAME_SM4SH) {
            h->kind[i] = SM_KIND_NONE;
            continue;
        }
        h->pos[i][0] = e->posture.pos.x, h->pos[i][1] = e->posture.pos.y, h->pos[i][2] = e->posture.pos.z;
        if (e->kind == SM_KIND_FIGHTER) {
            h->motion[i] = sm4sh_cext(e)->motion, h->frame[i] = sm4sh_cext(e)->frame, h->status[i] = sm4sh_cext(e)->status;
            h->stopped[i] = sm4sh_stop_holds_fx(sm4sh_cext(e)) || sm4sh_cext(e)->stop_victim > 0;
            // a smash's charge: the game plays the hold motion, whose effect script makes the charge's sparkle (Bowser Jr.'s AttackS4Hold: WAIT_ABS 4,
            // then PtcCommonSmashFlashS 0x19 and two 0x10 on his hands every 5 frames, sp_koopajr_smash_hold 389 .. 444); the motion is reported on
            // the charge's own frame, as the sound thread plays it (sm4sh_hold_sound; claim sm4sh.fx.smash-hold)
            const s32 hm = sm4sh_smash_hold_motion(sm4sh_cext(e)->status);
            if (hm >= 0) h->motion[i] = hm, h->frame[i] = (f32)sm4sh_smash_hold_frame(sm4sh_cext(e));
        } else if (e->kind == SM_KIND_ARTICLE && sm4sh_weapon_def(w, e)) {
            const Sm4shWeaponExt *x = (const void *)e->game_ext;
            h->motion[i] = x->motion, h->frame[i] = x->frame;
        } else if (item_fx(w, e)) {
            const Sm4shWeaponExt *x = (const void *)e->game_ext;
            h->motion[i] = x->motion, h->frame[i] = x->frame;
        } else h->kind[i] = SM_KIND_NONE;
    }
    for (s32 i = w->nentities; i < SM_MAX_ENTITIES; i++) h->kind[i] = SM_KIND_NONE, h->motion[i] = -1, h->hit_by[i] = -1, h->fly_t0[i] = 0, h->fly_in[i] = 0, h->ice_out[i] = 0;
}

// The common file's element damage scripts (claim sm4sh.fx.damage-element): each loops one element's damage set (fire PtcCommonDamageFire
// 0x11, elec 0x12, aura PtcCommonDamageHadou 0x2F, darkness PtcCommonDamageShien 0x51) with colour flashes, 2, 4, 8 or 12 rounds; found
// by what they play (their names are not known), told apart by their first loop's count.
static void dmg_scripts_find(Sm4shVfx *v)
{
    v->dmg_found = true;
    ScriptFile *sf = script_file(v, "fighter/common/script/animcmd/effect.bin");
    static const u32 kIds[4] = { 0x01000011u, 0x01000012u, 0x0100002Fu, 0x01000051u };
    // (the electric scripts run 2, 8, 12 or 16 rounds: the common file has no 4-round one; Pikachu's forward smash 16, Ganondorf's jab 12)
    static const s32 kRounds[4][4] = { { 2, 4, 8, 12 }, { 2, 8, 12, 16 }, { 2, 4, 8, 12 }, { 2, 4, 8, 12 } };
    for (u32 i = 0; sf && i < sf->nscripts; i++) {
        const Script *sc = script_get(v, sf, sf->hash[i]);
        if (!sc) continue;
        s32 rounds = -1;
        u32 id = 0;
        for (u32 pc = 0; pc < sc->nwords;) {
            u32 w0 = sc->words[pc], op = SM_SCRIPT_OP(w0), na = SM_SCRIPT_NARGS(w0);
            const u32 *a = &sc->words[pc + 1];
            if (pc + 1 + na > sc->nwords) break;
            if (op == SOP_LOOP_BEGIN && rounds < 0) rounds = na ? (s32)a[0] : 1;
            Cmd c;
            if (op == SOP_GAME && !id && cmd_parse(a, na, &c) && c.verb == VERB_PLACE) id = c.id;
            pc += 1 + na;
        }
        for (u32 el = 0; el < 4; el++)
            for (u32 k = 0; k < 4; k++)
                if (id == kIds[el] && rounds == kRounds[el][k] && !v->h_dmg[el][k]) v->h_dmg[el][k] = sf->hash[i];
    }
}

// The element damage script a hit starts on its victim: the hitbox's element (Smash 4's own numbers: 5 fire, 3 elec, 21 aura, 19 darkness)
// and the launch's class by its knockback (2 rounds below 25, 4 below 55, 8 below 80, 12 from 80, the DamageFly launches; fitted on the FX
// sweep's hitstun, 0.4 x the knockback). 0: none.
// A throw's element: its DAMAGE event names no hitbox (sm4sh_damage.c throw_hit builds one from Throw_Specifier's numbers and no element),
// so read the thrower's motion's game script: the element ("Effect", the 8th parameter) of its Throw_Specifier of id 0, the throw the
// Throw_Applier lands (Lucario's forward throw: 21, aura; claim sm4sh.fx.throw-element). -1: none.
static s32 throw_element(const World *w, s32 attacker)
{
    if (attacker < 0 || attacker >= w->nentities) return -1;
    const Entity *a = &w->entities[attacker];
    if (a->kind != SM_KIND_FIGHTER || a->game != SM_GAME_SM4SH) return -1;
    const Sm4shChar *c = sm4sh_char(w, a);
    const s32 m = sm4sh_cext(a)->motion;
    if (!c || m < 0 || (u32)m >= c->nmotions || !c->motions[m].game) return -1;
    const Script *sc = world_script(w, c->motions[m].game);
    for (u32 pc = 0; sc && pc < sc->nwords;) {
        const u32 w0 = sc->words[pc], op = SM_SCRIPT_OP(w0), na = SM_SCRIPT_NARGS(w0);
        const u32 *g = &sc->words[pc + 1];
        if (pc + 1 + na > sc->nwords) break;
        // (a GRAB-class SOP_GAME: class, opcode, its source, then the parameters; Throw_Specifier and Throw_Specifier2 share the words)
        if (op == SOP_GAME && na >= 3 + 8 && g[0] == SM4SH_SOP_GRAB && (g[1] == 0xDF057B20u || g[1] == 0xFAA85333u) && g[3] == 0)
            return (s32)g[3 + 7];
        pc += 1 + na;
    }
    return -1;
}

static u32 dmg_script(Sm4shVfx *v, const World *w, const HitEvent *d)
{
    // (a weapon's hit: the element its HIT event kept, sm4sh_hit.c on_hurt; a hit that despawned it (Mario's Fireball, Ness's PK Fire,
    // Pikachu's Thunder Jolt) has left no entity to read)
    s32 elem = -1;
    for (u32 k = 0; k < w->hitlog.n && k < SM_HIT_EVENTS; k++) {
        const HitEvent *h = &w->hitlog.ev[k];
        if (h->kind == SM_HEV_HIT && h->attacker == d->attacker && h->victim == d->victim && h->game[S4_EV_ITEM] > 0) elem = h->game[S4_EV_GHOST_EL];
    }
    if (elem < 0 && d->source == SM_HSRC_THROW) elem = throw_element(w, d->attacker);
    else if (elem < 0) {
        if (d->attacker < 0 || d->attacker >= w->nentities || d->hitbox < 0 || d->hitbox >= SM_HITBOXES) return 0;
        const Entity *a = &w->entities[d->attacker];
        if (a->game != SM_GAME_SM4SH) return 0;
        elem = a->hit.hb[d->hitbox].element;
    }
    u32 el;
    switch ((u32)elem) {
    case 5: el = 0; break;
    case 3: el = 1; break;
    case 21: el = 2; break;
    case 19: el = 3; break;
    default: return 0;
    }
    if (!v->dmg_found) dmg_scripts_find(v);
    const u32 k = d->knockback < 25.0F ? 0 : d->knockback < 55.0F ? 1 : d->knockback < 80.0F ? 2 : 3;
    return v->h_dmg[el][k];
}

// A held prop's effects (kPropRig: the sim makes no entity for the prop, so its own effect module's requests are made on its owner, on
// the prop's joints 2000 + k). Dedede's Jet Hammer (sp_dedede_lw_walk's game effect log, PB-W-S4FX-LIFE; claim sm4sh.dedede.jet-fire):
//  - its code asks the charge's fire as the hold begins (SpecialLwHold out of the start): EffDededeJetHammerHold (entry 2) on its joint
//    2010 (JetTopN) and PtcDededeJetHammerHold (11) on 2001 (HammerN), follow, kept through the walk and the turn; at full charge (a
//    tick into SpecialLwHoldMax) the max pair (3, 12) instead, the first pair ending; out of the hold (the swing, a hit) they end;
//  - its own ACMD effect scripts play the swing: its motion is SpecialLw(Air)Attack(Max) for the owner's SpecialLw / SpecialAirLw /
//    SpecialLwMax / SpecialAirLwMax, the script run on the owner's motion frame.
static void kill_kind(Sm4shVfx *v, s32 ent, u32 id, bool now);
static bool kind_alive(const Sm4shVfx *v, s32 ent, u32 id);
#define KAMUI_SWORD_FX 0x03390000u   // (Corrin's sword flame, her bank's entry 0: the derive step below)
#define FLYROLL_AURA_DELAY 3u
#define ICE_BLOCK_AFTER 25u   // (the ice block's end after the break out of Ice: sp_lucas_n_freeze / 50 / 100, 783 -> 808)
#define FLYROLL_AURA_SPEED 3.95F   // (at the request: a launch of about 4.15, four ticks of Fox's 0.051 decay before; fitted between 4.12 and 4.18)
#define FLYROLL_AURA_END 3.1F
#define FLYROLL_AURA_KILL 3
enum { JET_START, JET_AIRSTART, JET_HOLD, JET_HOLDMAX, JET_WALK, JET_TURN, JET_JUMPSQUAT, JET_JUMP, JET_FALL, JET_LANDING, JET_N };
static void prop_derive(Sm4shVfx *v, Vfx *vfx, const World *w, u64 tick, s32 i, u32 *seq, const Sm4shChar *c, u32 hash, s32 prev_motion,
                        f32 prev_frame, f32 pf, f32 cf)
{
    if (strcmp(c->base.name, "dedede")) return;
    static u32 h[JET_N], own[4], art[4];
    if (!h[0]) {
        static const char *const kMot[JET_N] = { "speciallwstart", "specialairlwstart", "speciallwhold", "speciallwholdmax", "speciallwwalk",
                                                 "speciallwturn", "speciallwjumpsquat", "speciallwjump", "speciallwfall", "speciallwlanding" };
        static const char *const kOwn[4] = { "speciallw", "specialairlw", "speciallwmax", "specialairlwmax" };
        static const char *const kArt[4] = { "speciallwattack", "speciallwairattack", "speciallwattackmax", "speciallwairattackmax" };
        for (u32 k = 0; k < JET_N; k++) h[k] = sm4sh_crc32_lower(kMot[k]);
        for (u32 k = 0; k < 4; k++) own[k] = sm4sh_crc32_lower(kOwn[k]), art[k] = sm4sh_crc32_lower(kArt[k]);
    }
    const u32 ph = prev_motion >= 0 && (u32)prev_motion < c->nmotions ? c->motions[prev_motion].hash : 0;
    bool in_hold = false, was_hold = false, was_start = ph == h[JET_START] || ph == h[JET_AIRSTART];
    for (u32 k = JET_HOLD; k < JET_N; k++) in_hold |= hash == h[k], was_hold |= ph && ph == h[k];
    const u32 bank = 0x031C0000u;   // (Dedede's bank: the effect ids his scripts ask)
    Cmd q;
    memset(&q, 0, sizeof q);
    q.verb = VERB_FOLLOW, q.flags = FL_JOINT_FRAME, q.size = 1.0F;
    if (in_hold && was_start) {
        q.id = q.id_left = bank | 0x02, q.joint = 2010;
        emit(v, vfx, w, tick, i, seq, &q, 1);
        q.id = q.id_left = bank | 0x0B, q.joint = 2001;
        emit(v, vfx, w, tick, i, seq, &q, 1);
    }
    if (hash == h[JET_HOLDMAX] && pf < 1.0F && cf >= 1.0F) {
        kill_kind(v, i, bank | 0x02, false), kill_kind(v, i, bank | 0x0B, false);
        q.id = q.id_left = bank | 0x03, q.joint = 2010;
        emit(v, vfx, w, tick, i, seq, &q, 1);
        q.id = q.id_left = bank | 0x0C, q.joint = 2001;
        emit(v, vfx, w, tick, i, seq, &q, 1);
    }
    if (was_hold && !in_hold)
        for (u32 k = 0x02; k <= 0x0C; k += k == 0x03 ? 8 : 1)   // (0x02, 0x03, 0x0B, 0x0C)
            kill_kind(v, i, bank | k, false);
    for (u32 k = 0; k < 4; k++) {
        if (hash != own[k]) continue;
        // (a landing or a run off the edge swaps SpecialLw and SpecialAirLw on the same frame: the article's script goes on, not again)
        const f32 from = ph == own[k ^ 1u] && prev_frame <= cf ? prev_frame : pf;
        if (from == cf) continue;
        char path[112];
        snprintf(path, sizeof path, "fighter/%s/script/animcmd/weapon/jethammer/effect.bin", c->base.name);
        const Script *sc = script_get(v, script_file(v, path), art[k]);
        Cmd cmds[8];
        const u32 n = sc ? scan_script(sc, w, &w->entities[i], from, cf, cmds, 8) : 0;
        for (u32 m = 0; m < n; m++) emit(v, vfx, w, tick, i, seq, &cmds[m], w->entities[i].posture.facing);
    }
}

// A held prop's own effect scripts (kPropRig.scripts; claim sm4sh.fx.prop-scripts): while the article is out, the script of the prop's
// motion for the owner's (its effect.bin, keyed by the article motion's name) runs on the article's own clock, from the tick it came out
// (or the owner's motion changed); its joints 2001 .. are the prop's (prop_joint). As the article goes, its effects end at once (a
// removed weapon's, claim sm4sh.fx.weapon-removed-kill). Hist.born holds a fighter's prop's first tick (0: none out).
static void prop_kill_all(Sm4shVfx *v, s32 ent);
// Mario's F.L.U.D.D. (a prop: kPropRig): its effect script is its own motion's, the one his ArticleModule 0x2715 (2, m) last gave it
// (Sm4shMscWork.pump_motion: 12 the full charge's shot on the ground, 8 a short one's ...; its motion.mtable row m names the effect.bin script),
// its clock from the call (the charge's 0x03030008 at sp_mario_lw_shoot 408, the call's tick; the nozzle's spray 0x03030006 at 530 for the
// shoot's init at 529: its script opens with WAIT_ABS 0)
static u32 pump_hash(u32 m)
{
    static u32 tab[32], n;   // (the game data's, read once: the same for every match)
    if (!n) {
        u32 sz = 0;
        u8 *b = sm4sh_fs_read(sm4sh_loader_fs(), "fighter/mario/script/animcmd/weapon/pump/motion.mtable", &sz);
        for (n = 0; b && n < sz / 4 && n < 32; n++) tab[n] = (u32)b[n * 4] << 24 | (u32)b[n * 4 + 1] << 16 | (u32)b[n * 4 + 2] << 8 | b[n * 4 + 3];
        free(b);
    }
    return m < n ? tab[m] : 0;
}

static void pump_scripts(Sm4shVfx *v, Vfx *vfx, const World *w, u64 tick, s32 i, u32 *seq, const Sm4shChar *c, Hist *r, const Hist *pv,
                         const Entity *e, const Sm4shExt *x)
{
    const bool restart = !pv || !pv->born[i] || pv->prop_seq[i] != x->mw.pump_mseq;
    r->born[i] = restart ? tick : pv->born[i];
    r->prop_seq[i] = x->mw.pump_mseq;
    char path[112];
    snprintf(path, sizeof path, "fighter/%s/script/animcmd/weapon/pump/effect.bin", c->base.name);
    const Script *sc = script_get(v, script_file(v, path), pump_hash(x->mw.pump_motion));
    // (a script that opens with a wait (WAIT_ABS 0: the shoot's) asks on the tick after the call; one that does not (the charge's) on the call's own)
    const bool waits = sc && sc->nwords && SM_SCRIPT_OP(sc->words[0]) == SOP_WAIT_ABS;
    const f32 cf = (f32)(tick - r->born[i]) - (waits ? 1.0F : 0.0F), pf = cf - 1.0F;
    Cmd cmds[8];
    const u32 n = sc ? scan_script(sc, w, e, pf, cf, cmds, 8) : 0;
    for (u32 m = 0; m < n; m++) emit(v, vfx, w, tick, i, seq, &cmds[m], e->posture.facing);
}

static void prop_scripts(Sm4shVfx *v, Vfx *vfx, const World *w, u64 tick, s32 i, u32 *seq, const Sm4shChar *c, Hist *r, const Hist *pv)
{
    PropRig *p = prop_rig(v, c);
    if (!p || !p->scripts) return;
    const Entity *e = &w->entities[i];
    const Sm4shExt *x = sm4sh_cext(e);
    const bool on = ((x->mw.articles >> p->article_bit) & 1) && x->motion >= 0 && (u32)x->motion < c->nmotions;
    const bool was = pv && pv->born[i] != 0;
    if (!on) {
        if (was) prop_kill_all(v, i);
        r->born[i] = 0;
        return;
    }
    if (!strcmp(p->article, "pump")) {   // (F.L.U.D.D.: its own motion, not the owner's; pump_scripts)
        pump_scripts(v, vfx, w, tick, i, seq, c, r, pv, e, x);
        return;
    }
    if (!strcmp(p->article, "pointer")) {   // (Rosalina's pointer: its own motion capture1, from its first tick: the line at once, 0x0327001C at 380)
        r->born[i] = was ? pv->born[i] : tick;
        if (was) return;
        char path[112];
        snprintf(path, sizeof path, "fighter/%s/script/animcmd/weapon/pointer/effect.bin", c->base.name);
        const Script *sc = script_get(v, script_file(v, path), sm4sh_crc32_lower("capture1"));
        Cmd cmds[4];
        const u32 n = sc ? scan_script(sc, w, e, -1.0F, 0.0F, cmds, 4) : 0;
        for (u32 m = 0; m < n; m++) emit(v, vfx, w, tick, i, seq, &cmds[m], e->posture.facing);
        return;
    }
    // (the prop's frame is the owner's from where it came out: it stops in his hitlag; the Plasma Whip of the side special, made a frame
    // into SpecialS, asks its trails a frame after the owner's frame passes the script's, sp_s 395 / 399)
    const bool restart = !was || pv->motion[i] != r->motion[i];
    r->born[i] = restart ? tick : pv->born[i];
    r->prop_f0[i] = restart ? (was ? 0.0F : r->frame[i]) : pv->prop_f0[i];
    const f32 cf = r->frame[i] - r->prop_f0[i] - 1.0F, pf = restart ? -1.0F : pv->frame[i] - r->prop_f0[i] - 1.0F;
    const s32 clip = sm4sh_article_owner_motion(&p->am, c->motions[x->motion].hash);
    if (clip < 0 || !p->am.hash[clip]) return;
    char path[112];
    snprintf(path, sizeof path, "fighter/%s/script/animcmd/weapon/%s/effect.bin", c->base.name, p->article);
    const Script *sc = script_get(v, script_file(v, path), p->am.hash[clip]);
    // (the script's clock goes on through the owner's motion's loops, as a fighter's own (r->sclock): the kart's wheel dust, WAIT 4 then every 7
    // frames, goes on across Bowser Jr.'s SpecialS loop at 429, 432 / 439 .. (fx_sp_koopajr_s_dash), where restarting it at the wrap asked it
    // at 434; a script that waits for the loop (WAIT_LOOP) runs again from its start each round)
    bool rounds = false;
    for (u32 pc = 0; sc && pc < sc->nwords; pc += 1 + SM_SCRIPT_NARGS(sc->words[pc]))
        rounds |= SM_SCRIPT_OP(sc->words[pc]) == SOP_WAIT_LOOP || (SM_SCRIPT_OP(sc->words[pc]) == SOP_GAME && SM_SCRIPT_NARGS(sc->words[pc]) &&
                                                                    sc->words[pc + 1] == SM4SH_SOP_LOOP_REST);
    f32 lo = pf, hi = cf;
    if (!restart && !rounds) {
        f32 d = r->frame[i] - pv->frame[i];
        if (d < 0.0F) d += c->motions[x->motion].end;   // (the motion wrapped)
        lo = pv->prop_clock[i], hi = lo + d;
    }
    r->prop_clock[i] = hi;
    Cmd cmds[16];
    const u32 n = sc && hi != lo ? scan_script(sc, w, e, lo, hi, cmds, 16) : 0;
    for (u32 m = 0; m < n; m++) emit(v, vfx, w, tick, i, seq, &cmds[m], e->posture.facing);
}

// A weapon's own code's requests (claim sm4sh.fx.weapon-code): at an age (ticks since it was made: 0 its first tick) or as it enters a
// motion, on a joint of itself, following it or placed; the FX sweep's effect-module log against the game trace's weapons (their first
// tick, their motion).
typedef struct WeaponCode {
    const char *fighter, *weapon;
    s32 age, motion;   // one of them (the other -1)
    u32 id;
    s32 joint;
    bool follow;
    u32 flags;
    s8 where;          // 1: only when its owner stands on the ground (the air's Thunder Jolt is another weapon in the game, kind 20:
                       // none), -1: only in the air, 0: either, 2: only while the weapon itself rides a floor (its situation 0),
                       // 3: only an entrance weapon (Sm4shWeaponDef.prop 2: Wario's entrance bike, not his Wario Bike special's)
    f32 size, z;       // its size (0: 1) and offset along the joint's z
    f32 y;             // its offset along the joint's y
    u16 every;         // > 0: asked again every `every` ticks of its age from `age` on (while `where` holds)
    u16 emit;          // > 0: an endless set that stops emitting this many ticks after the request (emit_life; its id is its bank's own)
    f32 roty;          // its turn about the joint's y, degrees
} WeaponCode;
static const WeaponCode kWeaponCode[] = {
    { "fox", "blaster_bullet", 0, -1, 0x03090009u, 0, true, FL_ENT_LIFE, 0, 0.0F, 0.0F },   // EffFoxBlasterBullet
    // Falco's bullet: his bank's same slot (EffFalcoBlasterBullet, 0x09, as his blaster's shot 0x0A is Fox's); his bullet is a simple weapon (no
    // MSC) and showed no beam without it, only its muzzle flash: the 2026-12-28 playtest's "lasers missing from neutral special" (unchecked
    // against his game's effect-module log: Fox's row's rule, claim sm4sh.falco.blaster-draw)
    { "falco", "blaster_bullet", 0, -1, 0x03150009u, 0, true, FL_ENT_LIFE, 0, 0.0F, 0.0F },
    // Greninja's Water Shuriken: its water star (EffGekkougaShuriken) follows the weapon from its first tick to its end, the game's code's request
    // (sp_gekkouga_n_tap's effect log: 390 .. 415, a slot that follows kind 249); without it the weapon drew nothing: the 2026-12-28 playtest's
    // "Water Shuriken missing"; claim sm4sh.gekkouga.shuriken-fx
    // (its size, 0.4, read off the Cemu frames of the tapped star (400 .. 412, about a third of the set's own): the weapon's scale, its vl's
    // 0.4 .. 1.2 by the charge, which the star follows as it grows in his hand and flies (FL_ART_SCALE; since R8-S4-GRENINJA the weapon is
    // ported, claim sm4sh.gekkouga.shuriken; the charged star's size is the scale's, not measured on its frames)
    // (its end lets it play out where it was: the game's slot goes on 13 .. 15 ticks after the weapon, sp_gekkouga_n_tap 415 .. 430, _hold 471 .. 484)
    { "gekkouga", "shuriken", 0, -1, 0x03300002u, 0, true, FL_ENT_LIFE | FL_ART_SCALE | FL_DETACH_END, 0, 1.0F, 0.0F },
    // Mewtwo's Shadow Ball: its ball (0x03330000) follows the weapon from its making to its end, the game's code's request at size 1 (sp_mewtwo_n_fire_hit's
    // effect log: 372, ended by the hit's kill at 417); its motions' effect scripts add the hold's (0x03330002, 0.65) and the flight's (0x03330001, 0.4).
    // The weapon drew nothing before (a simple weapon at motion -1 until its release): the 2026-12-28 playtest's "Shadow Ball missing"; claim
    // sm4sh.mewtwo.shadowball-fx
    { "mewtwo", "shadowball", 0, -1, 0x03330000u, 0, true, FL_ENT_LIFE, 0, 0.0F, 0.0F },
    // Corrin's Dragon Fang Shot: its ball (ryusensya, kind 383; ours a simple weapon) asks 0x03390002 on its joint 0, follow, size 0.5, flag 0,
    // on its first tick, tapped or charged; its end (the hit's or the flight's kill) lets the slot play out 24 ticks where it was (the game's
    // slot restarts under the module's owner: gfx_kamui_n_far 407 .. 452 .. 476, gfx_kamui_n_far_hold 437 .. 473 .. 499, sp_kamui_n_tap 407 ..
    // 414). The request's 0.5 times the ball's scale (FL_REQ_SCALE, the particles' own size: her vl group 16's 0.45 tapped .. 1.35 full, by her charge; S4-CORRIN had fitted
    // 0.2 to the tapped ball's frames, sidebyside 422 / 434): the full ball three times the tapped one (S4-CORRIN2, gfx_kamui_n_far_hold).
    // Before, none: the ball drew nothing, the 2026-12-30 playtest's "the neutral special's ball is invisible"; claims sm4sh.kamui.shot-fx, sm4sh.kamui.shot-charge
    { "kamui", "ryusensya", 0, -1, 0x03390002u, 0, true, FL_DETACH_END | FL_REQ_SCALE, 0, 0.5F, 0.0F },
    // Thunder Jolt: the running ball (dengeki, kind 21; the air ball, dengekidama, kind 20, has its effect script's 0x030A0002 alone): its ball (sp_n 395)
    // and its start (the ground's generate; since R6-S4-FOXPIKA the sim's own weapon too, made on the ground or where the air ball meets the stage)
    { "pikachu", "dengeki", 0, -1, 0x030A0004u, 2002, true, 0, 0, 0.0F, 0.0F },
    { "pikachu", "dengeki", 0, -1, 0x030A0003u, 0, false, 0, 0, 0.0F, 0.0F },
    { "ness", "pkflash", 0, -1, 0x030D0008u, 0, true, FL_TERMINATE, 0, 0.0F, 0.0F },         // PK Flash: its flight, to its fall (sp_n 418 .. 432)
    // Lucas's PK Freeze (the pkflash port, weapon "pkfreeze"): its flight's glow on joint 0, follow, to its motion 4 (the hold the stick lets go
    // of), then the gathered ball's to its hit or end; its burst at the hit is the sim's code request (sm4sh_weapon.c): sp_lucas_n_freeze 616,
    // 640, 644. Before, none: the 2026-12-28 playtest's "PK Freeze: no effect"
    { "lucas", "pkfreeze", 0, -1, 0x0335000Au, 0, true, FL_TERMINATE, 0, 0.0F, 0.0F },
    { "lucas", "pkfreeze", -1, 4, 0x0335000Bu, 0, true, 0, 0, 0.0F, 0.0F },
    { "ness", "pkflash", -1, 4, 0x030D0009u, 0, true, 0, 0, 0.0F, 0.0F },                   // its slow fall (motion 4, 432)
    { "ness", "pkflash", -1, 8, 0x030D000Au, S4CODE_JOINT_WORLD, false, 0, 0, 0.0F, 0.0F }, // its burst: a world point, where it stands (motion 8, 445)
    { "ness", "pkthunder", 0, -1, 0x030D0002u, 10000, true, 0, 0, 2.0F, 4.0F },             // PK Thunder: the head and its tail's balls, a point
    { "ness", "pkthunder", 2, -1, 0x030D0002u, 10001, true, 0, 0, 2.0F, 4.0F },             // every 2 ticks (sp_hi 421 .. 429), the tail's end at 10
    { "ness", "pkthunder", 4, -1, 0x030D0002u, 10002, true, 0, 0, 2.0F, 4.0F },             // (431); all end with the weapon (539)
    { "ness", "pkthunder", 6, -1, 0x030D0002u, 10003, true, 0, 0, 2.0F, 4.0F },
    { "ness", "pkthunder", 8, -1, 0x030D0002u, 10004, true, 0, 0, 2.0F, 4.0F },
    { "ness", "pkthunder", 10, -1, 0x030D0003u, 10005, true, 0, 0, 2.0F, 4.0F },
    { "lucario", "auraball", 0, -1, 0x031E0006u, 0, true, 0, 0, 0.0F, 0.0F },               // Aura Sphere: the ball (sp_n 385)
    // Robin's Arcfire (gigafire, kind 184): its flight's fire on joint 0, follow, flag 0, from its first tick to the pillar's motion (8), where its
    // effect script asks the pillar's own (the FX sweep's reflet sp_s: 433 .. 440, the game's code, lr 0x031DB79C). His Elwind blade (elwind,
    // kind 183): its wind on joint 0, follow, flag 0, from its first tick; the blade's end lets it go and it plays out 6 ticks (sp_hi 444 .. 455
    // .. 461, sp_hi_air 436 .. 442 .. 448; lr 0x031DB28C). The ground's first gust is made and gone on one tick (424): kFighterCode's row below.
    // Before, none: the 2026-12-28 evening playtest's "Elwind's green effects under Robin missing" (claim sm4sh.reflet.weapon-code-fx)
    // Wii Fit Trainer's Sun Salutation (sunbullet, the game's kind 116; ours a simple weapon, 4107, motion -1): the sun's glow and its core,
    // asked by its code as it is made in her hands (0x03280000 and 0x0A, follow, joint 0, flag 0), and its waiting motion's effect script's
    // 0x01 a tick later; all three to its end (the FX sweep's wiifit sp_n: 421 / 422 .. 535). Before, none: the 2026-12-28 evening playtest's
    // "Sun Salutation lacks the energy ball". The game's sun grows with the charge (its box 1.55 .. 5.95 over 85 ticks): ours keeps size 1
    // (divergence sm4sh.wiifit.sun-simple; claim sm4sh.wiifit.sun-fx)
    { "wiifit", "sunbullet", 0, -1, 0x03280000u, 0, true, 0, 0, 0.0F, 0.0F },
    { "wiifit", "sunbullet", 0, -1, 0x0328000Au, 0, true, 0, 0, 0.0F, 0.0F },
    { "wiifit", "sunbullet", 1, -1, 0x03280001u, 0, true, 0, 0, 0.0F, 0.0F },
    { "reflet", "gigafire", 0, -1, 0x032C0008u, 0, true, FL_TERMINATE, 0, 0.0F, 0.0F },
    { "reflet", "elwind", 0, -1, 0x032C000Au, 0, true, FL_DETACH_END, 0, 0.0F, 0.0F },
    // Blade Beam (its MSC's): the ground's (the game's motion 4, 401) and the air's (motion 2, 413); its end detaches them (detach_kind:
    // they play out 8 ticks). The Limit's wave (its motion 1 on the ground, 3 in the air: cwave_made) asks the blue PtcCloudHakogekiWaveLB
    // (0x10) where the plain one asks PtcCloudHakogekiWave (0x01): meter_cloud_limit_n 495 (the Limit's) and 617 (the plain one after it),
    // follow, joint 0, flag 0x8000 both. Before, every wave asked 0x01, so the Limit Blade Beam was green (the 2026-12-30 playtest's
    // 151457_cloud note 4). Its hit (the wave held where it stands, motion 5 / 7) lets it go to play out: the game's detach_kind at 532, the
    // slot's end 548. The air one asks 0x11 (WaveLB2, beside Wave2's 0x02: meter_cloud_limit_n_air 490). Claim sm4sh.cloud.wave-limit-fx
    { "cloud", "wave", -1, 0, 0x03370001u, 0, true, FL_DETACH_END, 0, 0.0F, 0.0F },
    { "cloud", "wave", -1, 2, 0x03370002u, 0, true, FL_DETACH_END, 0, 0.0F, 0.0F },
    { "cloud", "wave", -1, 1, 0x03370010u, 0, true, FL_DETACH_END | FL_TERMINATE, 0, 0.0F, 0.0F },
    { "cloud", "wave", -1, 3, 0x03370011u, 0, true, FL_DETACH_END | FL_TERMINATE, 0, 0.0F, 0.0F },
    { "dedede", "gordo", -1, 32, 0x031C0011u, S4CODE_JOINT_WORLD, false, 0, 0, 0.0F, 0.0F }, // Gordo's end: a world point where it stands (482)
    // Fire Breath: each breath weapon's flame (PtcKoopaBreath, 0x00) on its first tick, follow, joint 0, flag 0; the weapon's end (10 ticks on)
    // lets it go and it plays out (the game's slot restarts under the module's owner and ends 23 ticks later: sp_n 399 .. 409 .. 432)
    { "koopa", "breath", 0, -1, 0x030F0000u, 0, true, FL_DETACH_END, 0, 0.0F, 0.0F },
    // The Mii Swordfighter's Gale Strike (tornadoshot, kind 284): its tornado (PtcMiiSwordsmanTornado and its model EffMiiSwordsmanTornado,
    // 0x12) on itself as it is made, follow, joint 0, flag 0, to its removal (the weapon's off(0x10000, kill): mii_sw_n 422 .. 510, mii_sw_an
    // 417 .. 505), and while it rides the floor its ground wind (0x19, 4 under it) every 12 ticks from its age 12 (mii_sw_n 434, 446, 458,
    // 470: none at 482, off the floor's end; none in mii_sw_an, which never lands). His Shuriken of Light (lightshuriken, kind 282): its light
    // (0x13) on itself as it is made in his hand, to its removal (mii_sw_n2 400 .. 431). The Cemu effect logs of 2026-12-22 (SM4-MIISWORD;
    // claim sm4sh.mii.sword-weapon-fx)
    { "miiswordsman", "tornadoshot", 0, -1, 0x03010012u, 0, true, 0, 0, 0.0F, 0.0F, 0.0F, 0 },
    // (the wind's set, PtcMiiSwordsmanTornadoSmoke, is one endless emitter of 20-frame particles; the game's slots end 25 .. 27 ticks after
    // the request, no off in the log: ours stops it emitting 9 ticks on and lets the particles play out)
    { "miiswordsman", "tornadoshot", 12, -1, 0x03010019u, 0, true, 0, 2, 0.0F, 0.0F, -4.0F, 12, 9 },
    { "miiswordsman", "lightshuriken", 0, -1, 0x03010013u, 0, true, 0, 0, 0.0F, 0.0F, 0.0F, 0 },
    // Wario's entrance bike (kind 204, made at the entrance's frame 0): its code (not its ACMD, not its MSC: neither holds the id) asks
    // 0x0316001D twice on its joint 0 as it is made, follow, flag 0, 10 behind it and 10 in front turned 180, both live to the entrance's
    // end (the Cemu effect log of gfx_entry_samus_wario, port 1: requests at 43, slots end at 163; R4-S4-ENTRY, claim sm4sh.wario.entry-bike-fx)
    { "wario", "wariobike", 0, -1, 0x0316001Du, 0, true, 0, 3, 0.0F, -10.0F, 0.0F, 0, 0, 0.0F },
    { "wario", "wariobike", 0, -1, 0x0316001Du, 0, true, 0, 3, 0.0F, 10.0F, 0.0F, 0, 0, 180.0F },
    { "warioman", "wariobike", 0, -1, 0x0316001Du, 0, true, 0, 3, 0.0F, -10.0F, 0.0F, 0, 0, 0.0F },
    { "warioman", "wariobike", 0, -1, 0x0316001Du, 0, true, 0, 3, 0.0F, 10.0F, 0.0F, 0, 0, 180.0F },
};

// A fighter's own code's requests (not its ACMD, not its MSC: the game's fighter code, the FX sweep's effect-module log by caller), each
// a follow request as the motion's frame passes `frame` (claim sm4sh.fx.fighter-code; the motions are the game's numbers, as the traces').
// Terminate rows end at the status change (the game's slot ends with it); the rest live their set out (Tier 4: the game's ends are not
// all explained, see research/sm4sh/fx_sweep.md).
typedef struct FighterCode {
    const char *fighter;
    s32 motion;
    f32 frame;
    u32 id;
    s32 joint;
    f32 pos[3], rot[3], size;
    u32 flags;
    u32 life;   // (FL_TIMED) its slot's ticks
} FighterCode;
static const FighterCode kFighterCode[] = {
    // Robin's ground Elwind: its first gust, a blade the game makes and ends on SpecialHi's frame 7 (424 in the FX sweep's reflet sp_hi; the probe never
    // lists it, nor does our sim make it), leaves its wind (0x032C000A, its code's, kWeaponCode) to play out 6 ticks where it was (claim
    // sm4sh.reflet.weapon-code-fx)
    { "reflet", 607, 7.0F, 0x032C000Au, 0, { 0 }, { 0 }, 1.0F, FL_TIMED, 6 },
    // Bayonetta's hair twinkle (PtcBayonettaHiarTwinkle) as a smash's hold begins (fsmash 95, usmash 99, dsmash 101: 387)
    // (an endless set; the game's slots end 124 .. 131 ticks on, past the smash, by no call the log shows: ours 128)
    { "bayonetta", 95, 0.0F, 0x0338002Eu, 1004, { 1.0F, 0.0F, 0.0F }, { 0.0F, 0.0F, -90.0F }, 1.0F, FL_TIMED, 128 },
    { "bayonetta", 99, 0.0F, 0x0338002Eu, 1004, { 1.0F, 0.0F, 0.0F }, { 0.0F, 0.0F, -90.0F }, 1.0F, FL_TIMED, 128 },
    { "bayonetta", 101, 0.0F, 0x0338002Eu, 1004, { 1.0F, 0.0F, 0.0F }, { 0.0F, 0.0F, -90.0F }, 1.0F, FL_TIMED, 128 },
    // R.O.B.'s Robo Burner: his jets (0x031F0001, and its start's burst 0x031F0009 to the motion's end) on Waist (1001) turned -90 about z, as
    // SpecialHi / SpecialAirHi start; the jets burn on through the fall after it to the landing (the Cemu effect log of sp_robot_hi, 2026-12-29:
    // both asked at 380 by the fighter's code, not its ACMD or MSC; 0x09's slot ends at 404, the fall; 0x01 is asked again at 404 and its slot
    // ends at the landing, 465). Ours lets the first 0x01 burn to the landing. The 2026-12-28 playtest's "the blaster effects under him are
    // missing" (claim sm4sh.robot.burner-jets)
    { "robot", 561, 0.0F, 0x031F0009u, 1001, { 0 }, { 0.0F, 0.0F, -90.0F }, 1.0F, FL_TERMINATE, 0 },
    { "robot", 561, 0.0F, 0x031F0001u, 1001, { 0 }, { 0.0F, 0.0F, -90.0F }, 1.0F, FL_TILL_LAND, 0 },
    { "robot", 565, 0.0F, 0x031F0009u, 1001, { 0 }, { 0.0F, 0.0F, -90.0F }, 1.0F, FL_TERMINATE, 0 },
    { "robot", 565, 0.0F, 0x031F0001u, 1001, { 0 }, { 0.0F, 0.0F, -90.0F }, 1.0F, FL_TILL_LAND, 0 },
    // Lucario's Aura Sphere charged full (the hold's max motion 545, its second frame: 489 / 501): the hands' aura
    { "lucario", 545, 1.0F, 0x031E0007u, 17, { 0 }, { 0 }, 1.0F, 0, 0 },
    { "lucario", 545, 1.0F, 0x031E0008u, 23, { 0 }, { 0 }, 1.0F, 0, 0 },
    // Zelda's Phantom (its build motions 593 on the ground, 597 in the air: 433 / 445), to the Phantom's end (its removal's off(0x10000, kill):
    // 529 / 535)
    { "zelda", 593, 0.0F, 0x03100021u, 17, { 0 }, { 0 }, 1.0F, FL_ART_LIFE, 0 },
    { "zelda", 597, 0.0F, 0x03100021u, 17, { 0 }, { 0 }, 1.0F, FL_ART_LIFE, 0 },
    // (Ness's PSI Magnet field: magnet_field below)
    // Mega Man's smash held full (60 ticks into the hold: the up smash's motion 99 at 55, the down smash's 101 at 45; 445): PtcRockmanRadiation
    // on both hands
    { "rockman", 99, 55.0F, 0x0332001Bu, 16, { 0 }, { 0 }, 1.0F, 0, 0 },
    { "rockman", 99, 55.0F, 0x0332001Bu, 22, { 0 }, { 180.0F, 0.0F, 0.0F }, 1.0F, 0, 0 },
    { "rockman", 101, 45.0F, 0x0332001Bu, 16, { 0 }, { 0 }, 1.0F, 0, 0 },
    { "rockman", 101, 45.0F, 0x0332001Bu, 22, { 0 }, { 180.0F, 0.0F, 0.0F }, 1.0F, 0, 0 },
    // Kirby's Stone, its start (741 / 757, the motion's third tick: 399 / 411), an endless set; the game's ends 2 .. 5 ticks into the
    // stone's next motion (416 / 446): ours at the status change
    { "kirby", 741, 2.0F, 0x03080007u, 2, { 0 }, { 0 }, 1.0F, FL_TERMINATE, 0 },
    { "kirby", 757, 2.0F, 0x03080007u, 2, { 0 }, { 0 }, 1.0F, FL_TERMINATE, 0 },
};

// Shulk's Monado Arts (his own code, sm4sh_monado.c; claim sm4sh.fx.monado): each press shows the art's wheel (0x06 + art: Jump, Speed, Shield,
// Buster, Smash) on joint 0 at (0, 18, -4), which lives 75 ticks (the sweep's sp_n: 399 .. 474, past the art's start at 444); the art's start
// asks its glow (0x10 + art) on joints 10 and 6 and, a tick on, its sword model (0x01 + art) on joint 1004, which moves to joint 1000 as the
// art's pose ends (513); the glow and the model last the art (FL_ART_ON).
enum { SHULK_ART_STATUS = 0x152, SHULK_WHEEL = 0x032F0006u, SHULK_GLOW = 0x032F0010u, SHULK_MODEL = 0x032F0001u, SHULK_WHEEL_LIFE = 75 };

// The ticks effect `id` emits (kWeaponCode's emit; 0: no limit). (No flag: the upper half of the request's flags is its rate.)
static u32 emit_life(u32 id)
{
    for (u32 k = 0; k < sizeof kWeaponCode / sizeof kWeaponCode[0]; k++)
        if (kWeaponCode[k].id == id && kWeaponCode[k].emit) return kWeaponCode[k].emit;
    return 0;
}

// PSI Magnet's field (Ness's PtcNessPsiMagnet 0x030D000B, Lucas's 0x0335000D): the fighter's own code asks it once, as the hold (0x15F) follows
// the start (0x155), follow on joint 1, flag 0 (Ness (0, 6.5, 0) size 0.9; Lucas (0, 6.5, 11.5) size 0.85), and it lives through the absorb
// (0x160) and the hold it goes back to, to the end status 0x161 (sp_ness_lw_laser 309 .. 380, sp_lucas_lw_laser 309 .. 380; claim
// sm4sh.pk.magnet-fx). Ours asked Ness's at every pass of his looping hold and ended it at each status change, and Lucas had none: the
// 2026-12-28 playtest's "no graphic" (Lucas) and "wrong effects" (Ness)
#define PK_MAGNET_START 3
#define PK_MAGNET_HOLD 0xD
#define PK_MAGNET_HIT 0xE
static void magnet_field(Sm4shVfx *v, Vfx *vfx, const World *w, u64 tick, s32 i, u32 *seq, const Sm4shChar *c, const Hist *r, const Hist *pv)
{
    const bool ness = !strcmp(c->base.name, "ness"), lucas = !strcmp(c->base.name, "lucas");
    if ((!ness && !lucas) || c->msc_first <= 0) return;
    const s32 now = r->status[i] - c->msc_first, was = pv->status[i] - c->msc_first;
    const u32 id = ness ? 0x030D000Bu : 0x0335000Du;
    Cmd fc;
    memset(&fc, 0, sizeof fc);
    if ((was == PK_MAGNET_HOLD || was == PK_MAGNET_HIT) && now != PK_MAGNET_HOLD && now != PK_MAGNET_HIT) {   // (the slot ends on the change's tick)
        fc.verb = VERB_OFF_KIND, fc.id = fc.id_left = id, fc.flags = FL_OFF_KILL;
        emit(v, vfx, w, tick, i, seq, &fc, w->entities[i].posture.facing);
        return;
    }
    if (now != PK_MAGNET_HOLD || was != PK_MAGNET_START) return;
    fc.verb = VERB_FOLLOW, fc.id = fc.id_left = id, fc.joint = 1;
    fc.pos[1] = 6.5F, fc.pos[2] = ness ? 0.0F : 11.5F, fc.size = ness ? 0.9F : 0.85F;
    fc.flags = FL_JOINT_FRAME;
    emit(v, vfx, w, tick, i, seq, &fc, w->entities[i].posture.facing);
}

// FL_TIMED: the slot's life of effect `id` (0: none)
static u32 timed_life(u32 id)
{
    for (u32 k = 0; k < sizeof kFighterCode / sizeof kFighterCode[0]; k++)
        if (kFighterCode[k].id == id && kFighterCode[k].life) return kFighterCode[k].life;
    if (id >= SHULK_WHEEL && id < SHULK_WHEEL + 5) return SHULK_WHEEL_LIFE;
    if (id == 0x032D000Cu) return 6;   // (Duck Hunt's reticle's first shot effect, an endless set the game's code ends on the 6th tick: fx_nrm_duckhunt_smash 390 .. 396)
    return 0;
}

// Donkey Kong's Giant Punch held at full charge: his own code asks his steam (0x03040004) on joint 19, follow, flag 0, the tick after the
// charge's count (instance float 0x2F) reaches its top (10, its specials vl's first float), and keeps it while he holds the charge (Wait,
// walks, jumps); the thrown full punch (status 0x171, SpecialNMax) zeroes the count at its start, where the steam stops puffing (the
// game's frames: its last puffs fade by 648) and its slot ends as they die (sp_donkey_n_full: 471 .. 658; claim sm4sh.donkey.punch-max-fx).
// Ours asked none (the 2026-12-28 playtest).
enum { DK_STEAM = 0x03040004u, DK_STEAM_JOINT = 19 };
#define DK_CHARGE_FULL 10.0F

static bool donkey_charged(const Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    for (u32 k = 0; k < 8; k++)
        if (x->mw.ifloat_id[k] == 0x2Fu + 1u) return x->mw.ifloat[k] >= DK_CHARGE_FULL;
    return false;
}

static void donkey_derive(Sm4shVfx *v, Vfx *vfx, const World *w, u64 tick, s32 i, u32 *seq)
{
    const Entity *e = &w->entities[i];
    if (!donkey_charged(e) || kind_alive(v, i, DK_STEAM)) return;
    Cmd c;
    memset(&c, 0, sizeof c);
    c.verb = VERB_FOLLOW, c.id = c.id_left = DK_STEAM, c.joint = DK_STEAM_JOINT, c.size = 1.0F, c.flags = FL_JOINT_FRAME;
    emit(v, vfx, w, tick, i, seq, &c, e->posture.facing);
}

// Robin's Thunder charge: his own code (not his ACMD, not his MSC: lr 0x02F66648) asks the level's spark on joint 17 (his hand), 1 out and 2 up,
// follow, flag 0, as the hold (0x157, SpecialNHold) starts and as each level is reached (instance int 0x85: 0 Thunder 0x032C0000, 1 Elthunder
// 0x0D, 2 Arcthunder 0x0E), each ending the one before; at the last level (Thoron, 3) the hold ends and the code asks the full flash 0x19 there and
// the kept charge's glow 0x13 on the hand itself, which stays while the level is kept (the FX sweep's reflet sp_n: 424, 454, 524, 584). Ours
// asked none: the 2026-12-28 evening playtest's "Thunder's charge has no electric effects" (claim sm4sh.reflet.thunder-charge-fx)
#define ROBIN_NHOLD 5
#define ROBIN_THUNDER_LEVEL 0x10000085u
static const u32 kRobinSpark[3] = { 0x032C0000u, 0x032C000Du, 0x032C000Eu };
enum { ROBIN_FULL_FLASH = 0x032C0019u, ROBIN_FULL_GLOW = 0x032C0013u, ROBIN_HAND = 17 };

static s32 robin_level(const Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    for (u32 k = 0; k < S4_MSC_IINT; k++)
        if (x->mw.iint_id[k] == ROBIN_THUNDER_LEVEL) return x->mw.iint[k];
    return 0;
}

static void robin_derive(Sm4shVfx *v, Vfx *vfx, const World *w, u64 tick, s32 i, u32 *seq, const Sm4shChar *c, const Hist *r, const Hist *pv)
{
    const Entity *e = &w->entities[i];
    if (c->msc_first <= 0) return;
    const bool hold = r->status[i] - c->msc_first == ROBIN_NHOLD, held = pv && pv->status[i] - c->msc_first == ROBIN_NHOLD;
    const s32 lv = robin_level(e);
    Cmd fc, off;
    memset(&fc, 0, sizeof fc);
    memset(&off, 0, sizeof off);
    off.verb = VERB_OFF_KIND, off.flags = FL_OFF_KILL;
    fc.verb = VERB_FOLLOW, fc.joint = ROBIN_HAND, fc.size = 1.0F, fc.flags = FL_JOINT_FRAME;
    for (s32 k = 0; k < 3; k++) {   // the hold's spark: its level's, the others' ended (and all of them once the hold is over)
        const u32 id = kRobinSpark[k];
        if (hold && k == lv) {
            if (kind_alive(v, i, id)) continue;
            fc.id = fc.id_left = id, fc.pos[0] = 1.0F, fc.pos[1] = 2.0F;
            emit(v, vfx, w, tick, i, seq, &fc, e->posture.facing);
        } else if (kind_alive(v, i, id)) {
            off.id = off.id_left = id;
            emit(v, vfx, w, tick, i, seq, &off, e->posture.facing);
        }
    }
    if (held && !hold && lv >= 3) {   // the charge full: the flash and the kept glow
        fc.id = fc.id_left = ROBIN_FULL_FLASH, fc.pos[0] = 1.0F, fc.pos[1] = 2.0F;
        emit(v, vfx, w, tick, i, seq, &fc, e->posture.facing);
        fc.id = fc.id_left = ROBIN_FULL_GLOW, fc.pos[0] = fc.pos[1] = 0.0F;
        emit(v, vfx, w, tick, i, seq, &fc, e->posture.facing);
    } else if (lv < 3 && kind_alive(v, i, ROBIN_FULL_GLOW)) {   // (Thoron thrown: the level back to 0)
        off.id = off.id_left = ROBIN_FULL_GLOW;
        emit(v, vfx, w, tick, i, seq, &off, e->posture.facing);
    }
}

static void shulk_derive(Sm4shVfx *v, Vfx *vfx, const World *w, u64 tick, s32 i, u32 *seq, const Hist *r, const Hist *pv)
{
    const Entity *e = &w->entities[i];
    const Sm4shExt *x = sm4sh_cext(e);
    const Hist *pp = tick >= 2 ? &v->hist[(tick - 2) % HIST] : NULL;
    if (pp && (!pp->valid || pp->tick != tick - 2)) pp = NULL;
    Cmd c;
    memset(&c, 0, sizeof c);
    c.verb = VERB_FOLLOW, c.size = 1.0F, c.flags = FL_JOINT_FRAME;
    if (x->art_pressing && x->art_press == 1 && x->art_shown >= 0 && x->art_shown < 5) {   // (a press: its tick, as the game's count)
        Cmd off;
        memset(&off, 0, sizeof off);
        off.verb = VERB_OFF_KIND, off.flags = FL_OFF_KILL;
        for (u32 k = 0; k < 5; k++) {
            off.id = off.id_left = SHULK_WHEEL + k;
            emit(v, vfx, w, tick, i, seq, &off, e->posture.facing);
        }
        c.id = c.id_left = SHULK_WHEEL + (u32)x->art_shown, c.joint = 0, c.pos[1] = 18.0F, c.pos[2] = -4.0F, c.flags |= FL_TIMED;
        emit(v, vfx, w, tick, i, seq, &c, e->posture.facing);
    }
    if (x->art_on <= 0 || x->art_on > 5) return;
    const u32 art = (u32)x->art_on - 1;
    c.pos[1] = c.pos[2] = 0.0F, c.flags = FL_JOINT_FRAME | FL_ART_ON;
    if (r->status[i] == SHULK_ART_STATUS && (!pv || pv->status[i] != SHULK_ART_STATUS)) {
        c.id = c.id_left = SHULK_GLOW + art;
        c.joint = 10, emit(v, vfx, w, tick, i, seq, &c, e->posture.facing);
        c.joint = 6, emit(v, vfx, w, tick, i, seq, &c, e->posture.facing);
    }
    if (r->status[i] == SHULK_ART_STATUS && pv && pv->status[i] == SHULK_ART_STATUS && (!pp || pp->status[i] != SHULK_ART_STATUS)) {
        c.id = c.id_left = SHULK_MODEL + art, c.joint = 1004;
        emit(v, vfx, w, tick, i, seq, &c, e->posture.facing);
    }
    if (pv && pv->status[i] == SHULK_ART_STATUS && r->status[i] != SHULK_ART_STATUS) {
        Cmd off;
        memset(&off, 0, sizeof off);
        off.verb = VERB_OFF_KIND, off.id = off.id_left = SHULK_MODEL + art, off.flags = FL_OFF_KILL;
        emit(v, vfx, w, tick, i, seq, &off, e->posture.facing);
        c.id = c.id_left = SHULK_MODEL + art, c.joint = 1000;
        emit(v, vfx, w, tick, i, seq, &c, e->posture.facing);
    }
}

void sm4sh_vfx_derive(Sm4shVfx *v, Vfx *vfx, const World *w, u64 tick)
{
    if (!v || (!vfx && !v->sink) || !w) return;
    v->tick_off = (s64)tick - (s64)w->tick;
    stage_derive(v, vfx, tick);
    Hist *r = &v->hist[tick % HIST];
    const Hist *pv = tick ? &v->hist[(tick - 1) % HIST] : NULL;
    if (pv && (!pv->valid || pv->tick != tick - 1)) pv = NULL;
    record(r, w, tick);
    v->last_tick = tick;
    u32 seq[SM_MAX_ENTITIES];
    memset(seq, 0, sizeof seq);
    // the element damage scripts: carried on from the last tick, (re)started by this tick's hits (the newest wins)
    for (s32 i = 0; i < w->nentities && i < SM_MAX_ENTITIES; i++)
        if (pv && pv->kind[i] == r->kind[i] && r->kind[i] == SM_KIND_FIGHTER)
            r->dmg_hash[i] = pv->dmg_hash[i], r->dmg_t0[i] = pv->dmg_t0[i], r->hit_by[i] = pv->hit_by[i], r->fly_t0[i] = pv->fly_t0[i], r->fly_in[i] = pv->fly_in[i], r->ice_out[i] = pv->ice_out[i];
    for (u32 k = 0; k < w->hitlog.n && k < SM_HIT_EVENTS; k++) {
        const HitEvent *d = &w->hitlog.ev[k];
        if (d->kind != SM_HEV_DAMAGE || (d->source != SM_HSRC_HIT && d->source != SM_HSRC_THROW) || d->victim < 0 || d->victim >= SM_MAX_ENTITIES || r->kind[d->victim] != SM_KIND_FIGHTER)
            continue;
        if (d->owner >= 0 && d->owner != d->victim) r->hit_by[d->victim] = d->owner;
        u32 h = dmg_script(v, w, d);
        if (h) r->dmg_hash[d->victim] = h, r->dmg_t0[d->victim] = tick;
    }
    for (s32 i = 0; i < w->nentities && i < SM_MAX_ENTITIES; i++) {
        if (!r->dmg_hash[i]) continue;
        const Script *ds = script_get(v, script_file(v, "fighter/common/script/animcmd/effect.bin"), r->dmg_hash[i]);
        // (its clock runs through the hit's stop: the game's first request one tick after the hit, then one a round, 8 ticks for fire)
        const f32 cf = (f32)(tick - r->dmg_t0[i]), pf = tick == r->dmg_t0[i] ? -1.0F : cf - 1.0F;
        Cmd dc[8];
        u32 nd = ds ? scan_script(ds, w, &w->entities[i], pf, cf, dc, 8) : 0;
        if (!ds || cf > 240.0F) r->dmg_hash[i] = 0;
        for (u32 k = 0; k < nd; k++) emit(v, vfx, w, tick, i, &seq[i], &dc[k], w->entities[i].posture.facing);
    }
    for (s32 i = 0; i < w->nentities && i < SM_MAX_ENTITIES; i++) {
        const Entity *e = &w->entities[i];
        if (r->kind[i] == SM_KIND_NONE || (r->motion[i] < 0 && r->kind[i] == SM_KIND_FIGHTER)) continue;   // (a weapon with no motion: its code's requests only)
        const bool had = pv && pv->kind[i] == r->kind[i];
        f32 cf = r->frame[i], pf = had && pv->motion[i] == r->motion[i] && pv->frame[i] <= cf ? pv->frame[i] : -1.0F;
        const bool started = !had || pv->motion[i] != r->motion[i];
        u32 hash = 0;
        char path[112];
        if (e->kind == SM_KIND_FIGHTER) {
            const Sm4shChar *c = sm4sh_char(w, e);
            if (!c || (u32)r->motion[i] >= c->nmotions || !c->base.name) continue;
            if (sm4sh_cext(e)->motion_changed) pf = -1.0F;
            // the same motion set again by a new status: still at frame 0 a tick later, its script's frame 0 runs again (claim
            // sm4sh.fx.motion-reset: Bayonetta's CatchPull -> CatchWait, both motion 117, asks PtcCommonSmashFlashS on each tick)
            // The same status entered again sets its motion from frame 0 as well: Donkey Kong's Hand Slap loop (status 0x172) enters itself
            // at each round's end, and its script, the slap's EffDonkeyHandSlap at frame 4, runs every round as the game script's hitboxes
            // do (the 2026-12-28 playtest: one slap effect for three rounds; claim sm4sh.fx.status-reenter)
            const bool reset = had && !started && cf == 0.0F && ((r->status[i] != pv->status[i] && pv->frame[i] == 0.0F) ||
                                                                 (sm4sh_cext(e)->status_age == 0 && pv->frame[i] > 0.0F));
            if (reset) pf = -1.0F;
            // a new motion that takes the old one's frame (MotionModule::change_motion_inherit_frame: a landing or a run off an edge in a
            // special swaps its ground and air motions) starts its scripts at that frame: what lies before it is not asked again (claim
            // sm4sh.acmd.inherit-skip, the game scripts' rule; sm4sh.fx.inherit-skip: Mario's Fireball landed, 533 -> 529 at frame 28.7,
            // asks neither SpecialN's shoot flare nor its smoke)
            const bool inherit = had && started && pv->frame[i] >= 1.0F && cf >= pv->frame[i] && cf - pv->frame[i] <= 2.0F;
            // (the smash after its charge goes on from the frame the start held at: what lies before it is not asked again; the forward smash's
            // start flash at frame 2 once, sp_koopajr_smash_hold 382 and not at the release 445; claim sm4sh.fx.smash-hold)
            const bool unheld = had && started && sm4sh_smash_hold_motion(pv->status[i]) >= 0 && cf >= 1.0F;
            // a motion set past its end at its start (Yoshi Bomb's drop: SpecialAirLw set to frame 20 of 19 by its init's set_frame) asks nothing of
            // its effect script there, and the frame then clamped back to the end asks nothing again (sp_yoshi_lw_hit 417, 418: the game's effect log
            // has the hip drop once, at 416 from the ground SpecialLw's frame 26; ours asked it three times; claim sm4sh.yoshi.bomb-set-frame)
            const Sm4shMotionDef *md0 = &c->motions[r->motion[i]];
            const bool past_end = started && had && !inherit && !unheld && md0->end > 0.0F && cf > md0->end;
            const bool back = had && !started && !reset && !sm4sh_cext(e)->motion_changed && !md0->loops && cf > 0.0F && pv->frame[i] > cf;
            const f32 inh_from = inherit ? pv->frame[i] : unheld ? cf - 1.0F : past_end || back ? cf : -1.0F;
            if (inherit || unheld || past_end || back) pf = inh_from;
            hash = c->motions[r->motion[i]].hash;
            snprintf(path, sizeof path, "fighter/%s/script/animcmd/body/effect.bin", c->base.name);
            // an article that plays as a body of its own ("<fighter>/<article>": Rosalina's Luma) has its scripts in the fighter's weapon folder,
            // as its game script (sm4sh_fighter.c): Luma's Star Bits (its SpecialS: PtcRosettaStarpieceLine and Start at 380 .. 390, sp_rosetta_s_tap;
            // the 2026-12-28 playtest, Rosalina's note 1: none of the stars; claim sm4sh.fx.tico-scripts)
            const char *sl = strchr(c->base.name, '/');
            if (sl) snprintf(path, sizeof path, "fighter/%.*s/script/animcmd/weapon/%s/effect.bin", (int)(sl - c->base.name), c->base.name, sl + 1);
            // Pit's and Dark Pit's Guardian Orbitars: SpecialLwStart's motion runs 1.67 frames a tick and the hold takes over on the tick it would pass its end, 13;
            // the game still runs that last advance of the start's effect script (frame 12's two shields and flash, asked on the hold's first tick: sp_pit_lw_laser
            // 328), ours scanned the new motion from its start and never asked them (claim sm4sh.pit.orbitar-fx)
            if (started && had && pv->status[i] == 0x155 && r->status[i] == 0x15E && pv->motion[i] >= 0 && (u32)pv->motion[i] < c->nmotions &&
                (!strcmp(c->base.name, "pit") || !strcmp(c->base.name, "pitb"))) {
                const Script *os = script_get(v, script_file(v, path), c->motions[pv->motion[i]].hash);
                Cmd oc[8];
                const u32 on = os ? scan_script(os, w, e, pv->frame[i], 14.0F, oc, 8) : 0;
                for (u32 k = 0; k < on; k++) emit(v, vfx, w, tick, i, &seq[i], &oc[k], e->posture.facing);
            }
            // what the game's code asks at a jump (no script: claim sm4sh.fx.jump): the smoke under a ground jump, the ring of a midair one
            if (started) {
                Cmd j;
                memset(&j, 0, sizeof j);
                j.size = 1.0F;
                for (u32 k = 0; k < 4; k++)
                    if (hash == v->h_jump[k]) j.id = j.id_left = COMMON_BANK << 16 | FX_JUMP_SMOKE;
                for (u32 k = 0; k < 2; k++)
                    if (hash == v->h_jump_aerial[k]) j.id = j.id_left = COMMON_BANK << 16 | FX_JUMP_AERIAL;
                if (j.id) emit(v, vfx, w, tick, i, &seq[i], &j, 1);
            }
            // a freezing hit's ice block (status Ice, 0xC5: PK Freeze): the game's code asks PtcCommonIce (0x3D) on joint 2 at (0, 0, 1.2),
            // follow, size 0.905882, as the frozen fighter's Ice begins, and as it breaks out into IceJump (0xC6) the shards, PtcCommonFreezer
            // (0x3B), there at size 1.358824 (sp_lucas_n_freeze / 50 / 100: 644 and 783, the same at every percent; claim sm4sh.damage.ice).
            // The block is not ended by the status change (its request's flag 0: the generic off at 783 leaves it) nor by its own life
            // (an endless set): it ends 25 ticks after the break, at 808 in all three
            if (r->status[i] == 0xC5 && (!had || pv->status[i] != 0xC5)) {
                Cmd ic;
                memset(&ic, 0, sizeof ic);
                ic.verb = VERB_FOLLOW, ic.id = ic.id_left = COMMON_BANK << 16 | 0x3Du, ic.joint = 2, ic.pos[2] = 1.2F, ic.size = 0.905882359F;
                ic.flags = FL_JOINT_FRAME;
                emit(v, vfx, w, tick, i, &seq[i], &ic, e->posture.facing);
            }
            if (r->ice_out[i] && tick >= r->ice_out[i] + ICE_BLOCK_AFTER) {
                kill_kind(v, i, COMMON_BANK << 16 | 0x3Du, true);
                r->ice_out[i] = 0;
            }
            if (r->status[i] == 0xC6 && had && pv->status[i] == 0xC5) {
                r->ice_out[i] = tick;
                Cmd ib;
                memset(&ib, 0, sizeof ib);
                ib.verb = VERB_FOLLOW, ib.id = ib.id_left = COMMON_BANK << 16 | 0x3Bu, ib.joint = 2, ib.pos[2] = 1.2F, ib.size = 1.35882354F;
                ib.flags = FL_JOINT_FRAME;
                emit(v, vfx, w, tick, i, &seq[i], &ib, e->posture.facing);
            }
            // the launch into DamageFly (the tumble): the game's code asks PtcCommonFlyrollSmoke on joint 2 at (0, -3, 0), follow, flag 0 (no
            // hold, no end with the status), on the first tick out of the hit's stop; a launch into the lighter damage statuses asks none
            // (claim sm4sh.fx.flyroll-smoke: 152 of 152 DamageFly launches in the FX sweep, none of 371 others). Never on the status's first
            // tick: a throw's launch (no stop) asks it on its second (Ness's forward throw: DamageFly from 444, the smoke at 445)
            if (r->status[i] == S4ST_DAMAGE_FLY && (!had || pv->status[i] != S4ST_DAMAGE_FLY)) r->fly_in[i] = tick;
            if (r->status[i] == S4ST_DAMAGE_FLY && !r->stopped[i] && had && pv->status[i] == S4ST_DAMAGE_FLY
                && (pv->stopped[i] || tick == r->fly_in[i] + 1)) {
                Cmd fr;
                memset(&fr, 0, sizeof fr);
                fr.verb = VERB_FOLLOW, fr.id = fr.id_left = COMMON_BANK << 16 | FX_FLYROLL_SMOKE, fr.joint = 2, fr.pos[1] = -3.0F, fr.size = 1.0F;
                fr.flags = FL_JOINT_FRAME | FL_NO_STOP | FL_TERMINATE | FL_FLY;
                emit(v, vfx, w, tick, i, &seq[i], &fr, e->posture.facing);
                r->fly_t0[i] = tick;
            }
            // the flyroll aura: 3 ticks after a launch's flyroll smoke, still in that DamageFly and its knockback still 3.95 a frame or faster, the
            // game's code asks EffCommonFlyrollAura (0x94) and PtcCommonFlyrollAura01 (0x95) where the smoke is (joint 2, (0, -3, 0), follow,
            // flag 0), and none while its aura is still alive (claim sm4sh.fx.flyroll-aura: 9 of 9 such launches in the FX sweep, none of the
            // others; Marth's and Pit's up smashes launch at 4.66 / 4.37 and are hit again 2 ticks later)
            const f32 *kb = sm4sh_cext(e)->en[S4_KE_DAMAGE].speed;
            if (r->fly_t0[i] && tick == r->fly_t0[i] + FLYROLL_AURA_DELAY && r->status[i] == S4ST_DAMAGE_FLY && !r->stopped[i]
                && kb[0] * kb[0] + kb[1] * kb[1] >= FLYROLL_AURA_SPEED * FLYROLL_AURA_SPEED && !kind_alive(v, i, COMMON_BANK << 16 | FX_FLYROLL_AURA)) {
                Cmd fa;
                memset(&fa, 0, sizeof fa);
                fa.verb = VERB_FOLLOW, fa.joint = 2, fa.pos[1] = -3.0F, fa.size = 1.0F, fa.flags = FL_JOINT_FRAME | FL_NO_STOP | FL_FLY_AURA;
                fa.id = fa.id_left = COMMON_BANK << 16 | FX_FLYROLL_AURA;
                emit(v, vfx, w, tick, i, &seq[i], &fa, e->posture.facing);
                fa.id = fa.id_left = COMMON_BANK << 16 | FX_FLYROLL_AURA01;
                emit(v, vfx, w, tick, i, &seq[i], &fa, e->posture.facing);
            }
            // the shield break and the bury, the game's code's (claims sm4sh.fx.shield-break-stars, sm4sh.damage.bury): PtcCommonHitElec (0x03) placed
            // on joint 26 as ShieldBreakFly begins (mech_shield_break 753, 25 ticks); EffCommonMerikomi (0x44, a model) placed where the fighter
            // stands, size 0.9, as Bury begins, to the jump out (vic_murabito_lw4_bury 416 .. 501, vic_wiifit_jab_bury 438 .. 524)
            if ((r->status[i] == S4ST_SHIELD_BREAK_FLY || r->status[i] == S4ST_BURY) && (!had || pv->status[i] != r->status[i])) {
                Cmd sb;
                memset(&sb, 0, sizeof sb);
                sb.verb = VERB_PLACE;
                if (r->status[i] == S4ST_SHIELD_BREAK_FLY) sb.id = sb.id_left = COMMON_BANK << 16 | FX_HIT_ELEC, sb.joint = 26, sb.size = 1.0F;
                else sb.id = sb.id_left = COMMON_BANK << 16 | FX_MERIKOMI, sb.joint = 0, sb.size = 0.9F;
                emit(v, vfx, w, tick, i, &seq[i], &sb, e->posture.facing);
            }
            // the grab's catch: the game's code runs the common file's effect_catch (Graphic_Effect2 PtcCommonCatch on joint 26) on the
            // grabber as its grab takes hold (claim sm4sh.fx.catch: the tick after the victim's capture status began, every sweep throw)
            if (r->status[i] == S4ST_CATCH_PULL && (!had || pv->status[i] != S4ST_CATCH_PULL)) {
                const Script *cs = script_get(v, script_file(v, "fighter/common/script/animcmd/effect.bin"), v->h_catch);
                Cmd cc[4];
                u32 nc = cs ? scan_script(cs, w, e, -1.0F, 0.0F, cc, 4) : 0;
                for (u32 k = 0; k < nc; k++) emit(v, vfx, w, tick, i, &seq[i], &cc[k], e->posture.facing);
            }
            // the score aura: as a KO'd fighter's Dead ends (into Standby, the score counted) the game's code asks PtcCommonScoreAura on joint 0,
            // follow, flag 0, on the fighter credited with the KO (claim sm4sh.fx.score-aura: 89 of 89 KOs in the FX sweep, none without one;
            // its two-fighter runs show only the other fighter: on a self-destruct, the one never credited, as here when no hit is on record)
            if (had && pv->status[i] == S4ST_DEAD && r->status[i] == S4ST_STANDBY) {
                Cmd sa;
                memset(&sa, 0, sizeof sa);
                sa.verb = VERB_FOLLOW, sa.id = sa.id_left = COMMON_BANK << 16 | FX_SCORE_AURA, sa.size = 1.0F, sa.flags = FL_JOINT_FRAME;
                for (s32 k = 0; k < w->nentities && k < SM_MAX_ENTITIES; k++) {
                    const bool credited = r->hit_by[i] >= 0 ? k == r->hit_by[i] : k != i;
                    if (!credited || r->kind[k] != SM_KIND_FIGHTER || r->status[k] == S4ST_DEAD || r->status[k] == S4ST_STANDBY) continue;
                    emit(v, vfx, w, tick, k, &seq[k], &sa, w->entities[k].posture.facing);
                }
            }
            // the revival platform: as Rebirth begins the game's code asks effect/common's entry 0x61 (the model EffCommonFlyingPlate, no
            // particle set) at the fighter's place, size 0.95, and ends it as Rebirth does (claim sm4sh.rebirth.platform-fx: the Cemu
            // recording rebirth, Mario's request at (0, 150) on 452, its end on 752 as he falls). Here it follows his root down the descent.
            if (r->status[i] == S4ST_REBIRTH && (!had || pv->status[i] != S4ST_REBIRTH)) {
                Cmd rp;
                memset(&rp, 0, sizeof rp);
                rp.verb = VERB_FOLLOW, rp.id = rp.id_left = COMMON_BANK << 16 | FX_REBIRTH_PLATE, rp.size = 0.95F;
                rp.flags = FL_JOINT_FRAME | FL_TERMINATE | FL_NO_STOP;
                emit(v, vfx, w, tick, i, &seq[i], &rp, e->posture.facing);
            }
            // the fighter's own code's requests (kFighterCode): as the motion's frame passes the row's
            for (u32 k = 0; k < sizeof kFighterCode / sizeof kFighterCode[0]; k++) {
                const FighterCode *q = &kFighterCode[k];
                if (r->motion[i] != q->motion || !(pf < q->frame && cf >= q->frame) || strcmp(c->base.name, q->fighter)) continue;
                bool swap = false;   // (a landing or a run off an edge swaps the ground and air motions mid-way: the request is not asked again)
                for (u32 o = 0; o < sizeof kFighterCode / sizeof kFighterCode[0] && had; o++)
                    swap |= kFighterCode[o].id == q->id && kFighterCode[o].motion == pv->motion[i] && pv->motion[i] != r->motion[i];
                if (swap) continue;
                Cmd fc;
                memset(&fc, 0, sizeof fc);
                fc.verb = VERB_FOLLOW, fc.id = fc.id_left = q->id, fc.joint = q->joint, fc.size = q->size;
                memcpy(fc.pos, q->pos, sizeof fc.pos), memcpy(fc.rot, q->rot, sizeof fc.rot);
                fc.flags = FL_JOINT_FRAME | q->flags;
                emit(v, vfx, w, tick, i, &seq[i], &fc, e->posture.facing);
            }
            if (had) magnet_field(v, vfx, w, tick, i, &seq[i], c, r, pv);
            // Corrin's Omega Yato flame: her game code asks 0x03390000 (her bank's entry 0) on joint 25, the sword, follow, size 1, as she is made and as
            // she comes back (rebirth), and it lives on (FX sweep kamui: every run's request at tick 3, sp_kamui_s_pin_kick 606). The sword hidden
            // (Model_Changer(1, 1): her up smash's frame 8) ends it and it is asked again as the sword shows (fx sweep kamui usmash: its end at 396,
            // its start again at 433 as the smash ends). Kept from the World on display, as the shield bubble: a seek or a rollback needs nothing
            // re-derived. Before, none: the 2026-12-30 playtest's "no flame on his sword"; claim sm4sh.kamui.sword-flame
            if (!strcmp(c->base.name, "kamui")) {
                const bool shown = sm4sh_cext(e)->mchg[1] != 2 && r->status[i] != S4ST_DEAD && r->status[i] != S4ST_STANDBY;
                const bool on = kind_alive(v, i, KAMUI_SWORD_FX);
                if (!shown && on) kill_kind(v, i, KAMUI_SWORD_FX, true);
                if (shown && !on) {
                    Cmd ks;
                    memset(&ks, 0, sizeof ks);
                    ks.verb = VERB_FOLLOW, ks.id = ks.id_left = KAMUI_SWORD_FX, ks.joint = 25, ks.size = 1.0F, ks.flags = FL_JOINT_FRAME;
                    emit(v, vfx, w, tick, i, &seq[i], &ks, e->posture.facing);
                }
            }
            if (!strcmp(c->base.name, "shulk")) shulk_derive(v, vfx, w, tick, i, &seq[i], r, had ? pv : NULL);
            if (!strcmp(c->base.name, "donkey")) donkey_derive(v, vfx, w, tick, i, &seq[i]);
            if (!strcmp(c->base.name, "reflet")) robin_derive(v, vfx, w, tick, i, &seq[i], c, r, had ? pv : NULL);
            prop_derive(v, vfx, w, tick, i, &seq[i], c, hash, had ? pv->motion[i] : -1, had ? pv->frame[i] : -1.0F, pf, cf);
            prop_scripts(v, vfx, w, tick, i, &seq[i], c, r, had ? pv : NULL);
            // the effect script's clock (script_loops): a script with no WAIT_LOOP runs once from the motion's start, on through the
            // motion's loops (Samus's charge: the light once, the dash smoke every 12 frames of a 9-frame hold)
            // (a motion that does not loop and goes back to its start was set again by the status: Mega Man's and Pikachu's jab
            // loops ask their script again each round)
            const Sm4shMotionDef *md = &c->motions[r->motion[i]];
            const bool cont = had && !started && !reset && !sm4sh_cext(e)->motion_changed && (md->loops || pv->frame[i] <= cf || back);
            f32 d = cont ? cf - pv->frame[i] : 0.0F;
            if (cont && d < 0.0F) d = back ? 0.0F : d + md->end;   // (the motion wrapped; or its frame was clamped back to its end)
            r->sclock[i] = cont ? pv->sclock[i] + d : cf;
            {   // the camera quakes of the body's game, effect and expression scripts on the same clock (claim sm4sh.camera.quake)
                const f32 qlo = cont ? pv->sclock[i] : inh_from;
                static const char *const kQuakeCat[3] = { "game", "effect", "expression" };
                for (u32 qc = 0; qc < 3 && qlo != r->sclock[i]; qc++) {
                    char qp[160];
                    snprintf(qp, sizeof qp, "fighter/%s/script/animcmd/body/%s.bin", c->base.name, kQuakeCat[qc]);
                    const u32 qk = scan_quake(script_get(v, script_file(v, qp), hash), qlo, r->sclock[i]);
                    if (qk) quake_request(v, qk, (s64)tick);
                }
            }
            const Script *fs = script_get(v, script_file(v, path), hash);
            if (fs && !script_loops(fs)) {
                const f32 lo = cont ? pv->sclock[i] : inh_from;
                if (lo == r->sclock[i]) continue;
                Cmd cmds[24];
                u32 n = scan_script(fs, w, e, lo, r->sclock[i], cmds, 24);
                for (u32 k = 0; k < n; k++) emit(v, vfx, w, tick, i, &seq[i], &cmds[k], e->posture.facing);
                continue;
            }
        } else if (item_fx(w, e)) {
            const Sm4shItemDef *d = item_fx(w, e);
            const Sm4shWeaponExt *x = (const void *)e->game_ext;
            if ((u32)r->motion[i] >= d->nmotions) continue;
            if (x->motion_changed || x->created) pf = -1.0F;
            hash = d->motion_hash[r->motion[i]];
            snprintf(path, sizeof path, "animcmd/item/%s/effect.bin", d->name);
            // (R.O.B.'s lying and thrown Gyro: its script's clock a frame behind after the motion's first tick, as the bomb's below: the lying
            // smoke 0x0100000E at 600 then 619, 636, the thrown spin's sparks 0x01000023 from 708, sp_robot_lw_pick's effect log)
            // (and its frame-0 commands the tick after the motion's first: the thrown spin's first sparks at 708, thrown at 707)
            if (strcmp(d->name, "mechakoopa") && !item_clock_lag(&pf, &cf, had && pv->kind[i] != SM_KIND_NONE && x->status != S4IT_ST_THROW, had && pv->sclock[i] != 0.0F, &r->sclock[i])) continue;
        } else {
            const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
            const Sm4shWeaponExt *x = (const void *)e->game_ext;
            const CharData *cd = world_char(w, x->chr);
            if (!d || !cd || !cd->name) continue;
            r->born[i] = x->created || !had ? tick : pv->born[i];
            // a weapon's own code's requests (not its ACMD, not its MSC) at its creation and as it enters a motion: the FX sweep's effect-module
            // log, the requests the weapon module (lr2 0x02B61BB4) or the weapon's own code asks, on the tick our weapon is made or changes
            // motion (claim sm4sh.fx.weapon-code). Fox's blaster bullet: EffFoxBlasterBullet (0x09) on itself, follow, joint 0, flag 0,
            // ended with it (the bullet's MSC kills it only by the handle in its work int 7); its 12-frame model runs again while the bullet
            // flies, the slot as long as the bullet (20 ticks in the neutral special in the air, 3 in the throws that hit at once)
            for (u32 k = 0; k < sizeof kWeaponCode / sizeof kWeaponCode[0]; k++) {
                const WeaponCode *q = &kWeaponCode[k];
                const bool now = x->created || !had;
                const u64 age = tick - r->born[i];
                const bool at = q->age >= 0 ? (q->every ? age >= (u64)q->age && (age - (u64)q->age) % q->every == 0 : age == (u64)q->age)
                                            : (r->motion[i] == q->motion && (now || pv->motion[i] != q->motion));
                if (!at || strcmp(cd->name, q->fighter) || strcmp(d->name, q->weapon)) continue;
                if (q->where == 3) {
                    if (d->prop != 2) continue;
                } else if (q->where == 2) {
                    if (x->situation != 0) continue;
                } else if (q->where) {
                    const Entity *own = world_entity((World *)(uintptr_t)w, e->link.owner);
                    if (!own || (own->situation == SM_GROUND) != (q->where > 0)) continue;
                }
                Cmd wb;
                memset(&wb, 0, sizeof wb);
                wb.verb = q->follow ? VERB_FOLLOW : VERB_PLACE, wb.id = wb.id_left = q->id, wb.joint = q->joint, wb.size = q->size > 0.0F ? q->size : 1.0F;
                wb.pos[1] = q->y, wb.pos[2] = q->z, wb.rot[1] = q->roty;
                if (q->joint == S4CODE_JOINT_WORLD) wb.pos[0] = e->posture.pos.x, wb.pos[1] = e->posture.pos.y, wb.pos[2] = e->posture.pos.z;
                if ((q->flags & FL_REQ_SCALE) && x->size_mul > 0.0F) wb.size *= x->size_mul;
                wb.flags = FL_JOINT_FRAME | (q->flags & ~(u32)FL_REQ_SCALE);
                emit(v, vfx, w, tick, i, &seq[i], &wb, e->posture.facing);
            }
            // Duck Hunt's reticle (our weapon "duck", the game's kind 268) in his smashes: the game's code asks each shot's two effects at its point,
            // 0x032D000C 3 toward the camera as the smash's box is made and 0x032D000D as the reticle is placed there 5 ticks later (fx_nrm_duckhunt_smash
            // 390 / 395, 402 / 407 ..; _x_fsmash 395 / 400; no script or MSC call asks them; claim sm4sh.duckhunt.reticle-shots)
            if (!strcmp(cd->name, "duckhunt") && !strcmp(d->name, "duck") && had) {
                const f32 hx = r->pos[i][0] - pv->pos[i][0], hy = r->pos[i][1] - pv->pos[i][1];
                Cmd sc0;
                memset(&sc0, 0, sizeof sc0);
                sc0.verb = VERB_PLACE, sc0.joint = S4CODE_JOINT_WORLD, sc0.size = 1.0F, sc0.flags = FL_JOINT_FRAME;
                sc0.pos[0] = r->pos[i][0], sc0.pos[1] = r->pos[i][1];
                const Entity *own = world_entity((World *)(uintptr_t)w, e->art.spawner);
                Vec3 at;
                if (own && sm4sh_duck_box_new(w, own, &at)) {   // (the box made: its place to come)
                    sc0.id = sc0.id_left = 0x032D000Cu, sc0.pos[0] = at.x, sc0.pos[1] = at.y, sc0.pos[2] = 3.0F, sc0.flags |= FL_TIMED;
                    // 0x032D000C is the reticle (PtcDuckhuntTarget, one emitter), drawn in its player's colour (claim sm4sh.duckhunt.reticle-color): P1's
                    // pure red (nrm_duckhunt_smash's frames: 248 .. 255, 0, 0), a CPU's grey (sp_duckhunt_smash_p2: 128, 128, 128); P2 .. P4 (blue,
                    // yellow, green) unrecorded. 0x032D000D, the bang (PtcDuckhuntTargetImpact), keeps its own colours
                    if (own->kind == SM_KIND_FIGHTER) {
                        static const f32 kPort[4][3] = { { 1.0F, 0.0F, 0.0F }, { 0.0F, 0.0F, 1.0F }, { 1.0F, 1.0F, 0.0F }, { 0.0F, 1.0F, 0.0F } };
                        const s32 port = own->fighter.port;
                        const bool grey = port < 0 || (port < 32 && ((v->cpu_ports >> port) & 1u));
                        for (u32 k = 0; k < 3; k++) sc0.color[k] = grey ? 0.5F : kPort[port & 3][k];
                        sc0.flags |= FL_COLOR;
                    }
                    emit(v, vfx, w, tick, i, &seq[i], &sc0, e->posture.facing);
                }
                if (hx * hx + hy * hy > 4.0F) {   // (the reticle placed there)
                    sc0.flags &= ~(u32)(FL_TIMED | FL_COLOR);
                    sc0.id = sc0.id_left = 0x032D000Du, sc0.pos[0] = r->pos[i][0], sc0.pos[1] = r->pos[i][1], sc0.pos[2] = r->pos[i][2];
                    emit(v, vfx, w, tick, i, &seq[i], &sc0, e->posture.facing);
                }
            }
            if ((u32)r->motion[i] >= d->nmotions && d->art != S4ART_GYRO) continue;   // (the Gyro's motions are the item's: below)
            if (x->motion_changed || x->created) pf = -1.0F;
            hash = d->art == S4ART_GYRO ? 0 : d->motion_hash[r->motion[i] == 0 && d->fly < d->nmotions ? d->fly : (u32)r->motion[i]];   // (a simple weapon plays its flight motion's scripts from motion 0)
            snprintf(path, sizeof path, "fighter/%s/script/animcmd/weapon/%s/effect.bin", cd->name, d->name);
            // Link's and Toon Link's bomb is an item: its effect script is the item's (animcmd/item/<name>/effect.bin), keyed by its own motions. The lit
            // fuse's motion asks the spark and smoke (External_Graphic 0x03200007 on joint 4, the fuse's tip, frame 9) and the blast's motion the
            // explosion (0x03200006, size 0.9); the FX sweep of sp_toonlink_r2 logs both (506, 553). Claim sm4sh.toonlink.bomb-fx
            // (a joint rider's, Ness's yo-yo head: a frame behind its motion as its game script (sm4sh_weapon.c limb_act): the swing's
            // PtcNessSmashYoyo at frame 6 of the up smash's on 618 and 11 of the down smash's on 616, ours a tick early before;
            // claim sm4sh.ness.yoyo)
            if (d->limb == 3) {
                cf = cf > 1.0F ? cf - 1.0F : 0.0F;
                if (pf >= 0.0F) pf = pf > 1.0F ? pf - 1.0F : 0.0F;
            }
            // (Sheik's Burst Grenade the same: animcmd/item/explosionbomb/effect.bin, the hop's trail and the burst's 0x0100004C with its quake;
            // its sound script runs that frame behind too, sm4sh_weapon.c wsound_lags)
            if (d->art == S4ART_LBOMB || d->art == S4ART_SGRENADE || d->art == S4ART_GYRO) {
                // (R.O.B.'s Gyro before it lies: its def has no motion table, the item robotgyro's has; its spin's sparks 0x01000023 every 15
                // frames from 423, sp_robot_lw_pick's effect log)
                const Sm4shItemDef *gi = d->art == S4ART_GYRO ? sm4sh_item_def_kind(w, d->kind) : NULL;
                if (d->art == S4ART_GYRO && (!gi || (u32)r->motion[i] >= gi->nmotions)) continue;
                hash = gi ? gi->motion_hash[r->motion[i]] : d->motion_hash[r->motion[i]];
                snprintf(path, sizeof path, "animcmd/item/%s/effect.bin", d->name);
                if (gi) {   // (the Gyro's clock as the items' above: its shot's first sparks at 423, made at 422)
                    if (!item_clock_lag(&pf, &cf, had && pv->kind[i] != SM_KIND_NONE, had && pv->sclock[i] != 0.0F, &r->sclock[i])) continue;
                    goto scripted;
                }
                // (its script's clock runs a frame behind the motion after the motion's first tick: the frame-0 commands on that tick (the
                // blast, 553 and 915 at frame 0), the fuse's WAIT_ABS 9 spark at the motion's frame 10 (506, 626; ours asked it at frame 9);
                // claim sm4sh.toonlink.bomb-fx)
                cf = cf > 1.0F ? cf - 1.0F : 0.0F;
                if (pf >= 0.0F) pf = pf > 1.0F ? pf - 1.0F : 0.0F;
            }
        }
    scripted:
        if (pf == cf) continue;   // (a stop: no time passed)
        const Script *sc = script_get(v, script_file(v, path), hash);
        if (!sc) continue;
        Cmd cmds[24];
        u32 n = scan_script(sc, w, e, pf, cf, cmds, 24);
        for (u32 k = 0; k < n; k++) {
            emit(v, vfx, w, tick, i, &seq[i], &cmds[k], e->posture.facing);
        }
    }
}

void sm4sh_vfx_loaded(Sm4shVfx *v, const World *w, u64 next_tick)
{
    if (v && w && next_tick) record(&v->hist[(next_tick - 1) % HIST], w, next_tick - 1);
}


// --- sword trails (claim sm4sh.fx.trail) ---------------------------------------------------------------------------------------
// Sword_Glow names its two textures by global ids whose table is the game's code; the pairs the sword fighters' scripts use are read here against
// the trail folders' names (claim sm4sh.fx.trail-tex, inferred). The later fighters' ids run through their trail folder in name order (Lucina
// 184 .. 192: CombiHi, CombiHiAdd, CombiLow, CombiLowAdd, CombiMid, CombiMidAdd, ShieldBreaker, SwoadTrace, SwoadTraceAdd; Roy 232 .. 239 the
// same without the shield breaker), and the scripts agree: the Dancing Blade's upward hits take Hi, its downward Low, its first and sideways
// hits Mid. Marth's older ids pair the same way (25 / 145 Hi, 26 / 147 Mid, 27 / 146 Low: each script's two ids name one pair): his Mid pair
// is the red one the side hits show in the game, Hi blue-white (the upward hits), Low green (Cemu frames of sp_marth_s_chain_n / _u / _d;
// the 2026-12-28 playtest's "side special red"). R7-S4-TRAILS had mapped them by colour under the old NTP3 texel order (sm4sh_nud.c
// ntp3_format), which turned every trail texture's colours. A name starting '@' is in effect/common/trail (King Dedede's hammer).
static const struct { u32 id; const char *file; } kTrailTex[] = {
    { 1, "TexLinkSwordTrace" }, { 137, "TexLinkSwordTraceAdd" }, { 141, "TexLinkSwordTurnTrace" }, { 142, "TexLinkSwordTurnTraceAdd" },
    { 3, "TexPitSwordTrace" }, { 140, "TexPitSwordTraceAdd" }, { 4, "TexIkeSwordTrace" }, { 143, "TexIkeSwordTraceAdd" },
    { 5, "@TexDededeHammerTrace" }, { 11, "TexLucarioShinsokuTrace" },
    { 9, "TexMarthSwoadTrace" }, { 144, "TexMarthSwoadTraceAdd" }, { 25, "TexMarthCombiHi" }, { 145, "TexMarthCombiHiAdd" },
    { 26, "TexMarthCombiMid" }, { 147, "TexMarthCombiMidAdd" }, { 27, "TexMarthCombiLow" }, { 146, "TexMarthCombiLowAdd" }, { 28, "TexMarthShieldBreaker" },
    { 124, "TexToonlinkSwordTrace" }, { 148, "TexToonlinkSwordTraceAdd" }, { 149, "TexToonlinkSwordTurnTrace" }, { 150, "TexToonlinkSwordTurnTraceAdd" },
    { 153, "TexRefletSwoadTrace" }, { 154, "TexRefletSwoadTraceAdd" }, { 173, "TexRefletThunderSwordTrace" }, { 174, "TexRefletThunderSwordTraceAdd" },
    { 168, "TexShulkSwordTrace" }, { 169, "TexShulkSwordTraceAdd" }, { 201, "TexShulkSwordTraceRed" }, { 202, "TexShulkSwordTraceRedAdd" },
    { 205, "TexShulkSwordTracePink" }, { 206, "TexShulkSwordTracePinkAdd" }, { 183, "TexKirbyCutterTrace" },
    { 184, "TexlucinaCombiHi" }, { 185, "TexlucinaCombiHiAdd" }, { 186, "TexlucinaCombiLow" }, { 187, "TexlucinaCombiLowAdd" },
    { 188, "TexlucinaCombiMid" }, { 189, "TexlucinaCombiMidAdd" }, { 190, "TexlucinaShieldBreaker" }, { 191, "TexlucinaSwoadTrace" }, { 192, "TexlucinaSwoadTraceAdd" },
    { 232, "TexRoyCombiHi" }, { 233, "TexRoyCombiHiAdd" }, { 234, "TexRoyCombiLow" }, { 235, "TexRoyCombiLowAdd" },
    { 236, "TexRoyCombiMid" }, { 237, "TexRoyCombiMidAdd" }, { 238, "TexRoySwoadTrace" }, { 239, "TexRoySwoadTraceAdd" },
    { 240, "TexKamuiSwordTrace" }, { 241, "TexKamuiSwordTraceAdd" }, { 242, "TexCloudSwordTrace" }, { 243, "TexCloudSwordTraceAdd" },
    { 246, "TexCloudSwordClimTrace" }, { 247, "TexCloudSwordClimTraceAdd" }, { 248, "TexCloudSwordClimLBTrace" }, { 249, "TexCloudSwordClimLBTraceAdd" },
};

// The GPU texture of trail texture `id` for fighter `fighter` (its folder's trail/<file>.nut); 0 when it is not known or not read.
static u32 trail_tex(Sm4shVfx *v, const char *fighter, u32 id, bool add)
{
    if (!v->gpu.tex_create || !fighter) return 0;
    for (u32 i = 0; i < v->nttex; i++)
        if (v->ttex[i].id == id && !strcmp(v->ttex[i].fighter, fighter)) return v->ttex[i].handle;
    if (v->nttex == MAX_TTEX) return 0;
    TrailTex *t = &v->ttex[v->nttex++];
    memset(t, 0, sizeof *t);
    t->id = id;
    snprintf(t->fighter, sizeof t->fighter, "%s", fighter);
    char path[160], cap[24];
    const char *file = NULL;
    bool common = false;
    for (u32 i = 0; i < sizeof kTrailTex / sizeof kTrailTex[0]; i++)
        if (kTrailTex[i].id == id) common = kTrailTex[i].file[0] == '@', file = kTrailTex[i].file + common;
    snprintf(cap, sizeof cap, "%s", fighter);
    cap[0] = (char)(cap[0] >= 'a' && cap[0] <= 'z' ? cap[0] - 32 : cap[0]);
    u32 n = 0;
    u8 *b = NULL;
    // (an id not in the table: the fighter's own sword trace, as most sword fighters name it)
    const char *forms[3] = { file, add ? "Tex%sSwordTraceAdd" : "Tex%sSwordTrace", add ? "Tex%sSwoadTraceAdd" : "Tex%sSwoadTrace" };
    for (u32 k = 0; k < 3 && !b; k++) {
        char stem[64];
        if (!forms[k]) continue;
        if (k) snprintf(stem, sizeof stem, forms[k], cap);
        else snprintf(stem, sizeof stem, "%s", forms[k]);
        if (!k && common) snprintf(path, sizeof path, "effect/common/trail/%s.nut", stem);
        else snprintf(path, sizeof path, "fighter/%s/effect/%s/trail/%s.nut", fighter, fighter, stem);
        b = sm4sh_fs_read(v->fs, path, &n);
    }
    if (!b) return 0;
    Sm4shNut nut;
    char err[96];
    if (sm4sh_nut_parse(b, n, &nut, err, sizeof err) && nut.ntex) {
        u8 *px = sm4sh_nut_decode(&nut, 0);
        if (px) t->handle = v->gpu.tex_create(v->gpu.user, px, nut.tex[0].surf.width, nut.tex[0].surf.height, true);
        free(px);
        sm4sh_nut_free(&nut);
    }
    free(b);
    return t->handle;
}

static void trail_event(Sm4shVfx *v, const World *w, const SimEvent *ev)
{
    const s32 ent = ev->entity;
    const bool pup = !w && v->pup.on;   // (the puppet's: sm4sh_vfx_puppet)
    if (!pup && (!w || ent < 0 || ent >= w->nentities)) return;
    const Entity *e = pup ? NULL : &w->entities[ent];
    if (e && (e->game != SM_GAME_SM4SH || e->kind != SM_KIND_FIGHTER)) return;
    if (ev->args[0] == VERB_TRAIL_OFF) {
        // Terminate_Sword_Glow(frames): the ribbon fades out over that many frames (still sampled: the game's newest edge follows the blade
        // while it fades, Robin's up air and Marth's forward smash in the draw log); 0 ends it at once
        for (u32 i = 0; i < MAX_TRAILS; i++) {
            Trail *t = &v->trail[i];
            if (!t->on || t->ent != ent || t->fade_n) continue;
            if (!ev->args[9]) t->on = false;
            else t->fade_n = (u8)(ev->args[9] > 60 ? 60 : ev->args[9]), t->fade_k = 0;
        }
        return;
    }
    Trail *t = NULL;
    for (u32 i = 0; i < MAX_TRAILS && !t; i++)
        if (v->trail[i].on && v->trail[i].ent == ent && !v->trail[i].fade_n) t = &v->trail[i];
    for (u32 i = 0; i < MAX_TRAILS && !t; i++)
        if (!v->trail[i].on) t = &v->trail[i];
    if (!t) return;
    if (t->on && t->glint) kill_kind(v, t->ent, t->glint, true);
    memset(t, 0, sizeof *t);
    t->on = true, t->ent = ent, t->motion = e ? sm4sh_cext(e)->motion : v->pup.motion, t->frame = -1.0F;
    t->b1 = (s32)ev->args[2], t->b2 = (s32)ev->args[10];
    for (u32 q = 0; q < 3; q++) t->o1[q] = fbits(ev->args[3 + q]), t->o2[q] = fbits(ev->args[6 + q]);
    // (`frames`: the game's ribbon holds the samples of the last frames - 1 motion frames, u running 1 -> 0 over them: Robin's Levin up air,
    // Sword_Glow(173, 174, 6, ...), draws 6 samples, its u falling 0.2 a frame; claim sm4sh.fx.trail)
    const u32 len = ev->args[9];
    t->len = (u8)(len < 2 ? 2 : len > 60 ? 60 : len);
    const CharData *cd = e ? entity_char(w, e) : NULL;
    const char *fighter = e ? (cd ? cd->name : NULL) : v->pup.fighter;
    t->tex[0] = trail_tex(v, fighter, ev->args[1], false);
    t->tex[1] = ev->args[11] ? trail_tex(v, fighter, ev->args[11], true) : 0;   // (Sword_Trace: none)
    t->glint = ev->args[12];
}

// One tick: a new sample when the fighter's motion moved on (also in hitlag, whose motion creeps: the game's ribbon grows by a one-segment
// sample a tick there, Marth's forward smash 402 .. 408); samples older than len - 1 motion frames drop off; a terminated ribbon fades.
static void trail_step(Sm4shVfx *v, const World *w)
{
    for (u32 i = 0; i < MAX_TRAILS; i++) {
        Trail *t = &v->trail[i];
        if (!t->on) continue;
        const Entity *e = w && t->ent >= 0 && t->ent < w->nentities ? &w->entities[t->ent] : NULL;
        const bool pup = !w && v->pup.on;   // (the puppet's: its motion counts its changes, its frame the steps)
        if (!pup && (!e || e->game != SM_GAME_SM4SH || e->kind != SM_KIND_FIGHTER)) {
            t->on = false;
            continue;
        }
        const s32 motion = pup ? v->pup.motion : sm4sh_cext(e)->motion;
        const f32 frame = pup ? (f32)v->pup.tick : sm4sh_cext(e)->frame;
        // (a new motion ends it as a terminate of 4 would, but takes no more samples: sampled on, the next motion's first pose drew a long
        // spike from the ribbon's end to the blade's new place, Marth's and Lucina's Dancing Blade at each new hit (sp_marth_s_chain_n 402, 418),
        // where the game's ribbon fades in place)
        if (!t->fade_n && motion != t->motion) t->fade_n = 4, t->fade_k = 0, t->frozen = true;
        if (t->fade_n && ++t->fade_k >= t->fade_n) {
            t->on = false;
            continue;
        }
        if (t->frozen) continue;
        if (t->frame >= 0.0F && frame == t->frame && motion == t->motion) continue;
        // (the motion's time: a frame later in the same motion adds its difference, a new motion or a looped one a frame)
        const f32 step = t->frame < 0.0F ? 0.0F : motion == t->motion && frame > t->frame ? frame - t->frame : 1.0F;
        t->frame = frame, t->motion = motion, t->clock += step;
        Mat43 m1, m2;
        if (!joint_at(v, w, t->ent, t->b1, true, &m1) || !joint_at(v, w, t->ent, t->b2, true, &m2)) {
            t->on = false;
            continue;
        }
        if (t->n == TRAIL_N) t->n--;
        memmove(&t->s[1], &t->s[0], sizeof t->s[0] * t->n);
        memmove(&t->at[1], &t->at[0], sizeof t->at[0] * t->n);
        const Vec3 p1 = mat43_apply(&m1, (Vec3){ t->o1[0], t->o1[1], t->o1[2] }), p2 = mat43_apply(&m2, (Vec3){ t->o2[0], t->o2[1], t->o2[2] });
        t->s[0].p[0][0] = p1.x, t->s[0].p[0][1] = p1.y, t->s[0].p[0][2] = p1.z;
        t->s[0].p[1][0] = p2.x, t->s[0].p[1][1] = p2.y, t->s[0].p[1][2] = p2.z;
        t->at[0] = t->clock;
        t->n++;
        const f32 span = (f32)(t->len - 1) + 0.001F;
        while (t->n > 2 && t->clock - t->at[t->n - 1] > span) t->n--;
        if (v->log)
            fprintf(v->log, "{\"trail\":%u,\"ent\":%d,\"frame\":%.2f,\"n\":%u,\"tip\":[%.2f,%.2f,%.2f]}\n", i, t->ent, (double)t->frame, t->n, (double)p2.x,
                    (double)p2.y, (double)p2.z);
    }
    // a trail's glint ends with it (claim sm4sh.fx.trail-glint)
    for (u32 i = 0; i < MAX_TRAILS; i++)
        if (!v->trail[i].on && v->trail[i].glint) kill_kind(v, v->trail[i].ent, v->trail[i].glint, true), v->trail[i].glint = 0;
}

// The game's ribbon (Cemu draw logs of Marth's forward smash and Robin's up air; claims sm4sh.fx.trail, sm4sh.fx.trail-arc): between two samples
// the points of the shared arc bend (vfx_trail_bend: 1, 2, 4, 8 or 16 segments by the blade's turn), v 1 at the first point and 0 at the second,
// u = F - age / (frames - 1) and the vertex alpha F x (1 - age / the oldest's age) (age: motion frames behind the newest sample; F: 1, falling
// 1 / n a tick over a terminate's n); the fragment adds tex1 x its alpha and tex2 x its alpha, times the vertex alpha, over the scene by
// 1 - vertex alpha x tex1's alpha: drawn here as tex1 alpha-blended, then tex2 added.
static void trail_draw(Sm4shVfx *v, VfxDrawList *dl)
{
    enum { MAX_ST = (TRAIL_N - 1) * 16 + 1 };
    static VfxTrailPt P[MAX_ST];   // (presentation runs on one thread)
    static f32 A[MAX_ST];
    for (u32 i = 0; i < MAX_TRAILS; i++) {
        const Trail *t = &v->trail[i];
        if (!t->on || t->n < 2 || (!t->tex[0] && v->gpu.tex_create)) continue;
        u32 ns = 0;
        for (u32 k = 0; k + 1 < t->n; k++) {
            VfxTrailPt mid[15];
            f32 mt[15];
            const f32 a0 = t->clock - t->at[k], a1 = t->clock - t->at[k + 1];
            P[ns] = t->s[k], A[ns++] = a0;
            const u32 m = vfx_trail_bend(&t->s[k], &t->s[k + 1], mid, mt, 15);
            for (u32 q = 0; q < m; q++) P[ns] = mid[q], A[ns++] = a0 + (a1 - a0) * mt[q];
        }
        P[ns] = t->s[t->n - 1], A[ns] = t->clock - t->at[t->n - 1], ns++;
        const f32 F = t->fade_n ? 1.0F - (f32)t->fade_k / (f32)t->fade_n : 1.0F;
        const f32 span = (f32)(t->len - 1), oldest = A[ns - 1] > 0.0F ? A[ns - 1] : 1.0F;
        for (u32 pass = 0; pass < 2; pass++) {
            if (pass && !t->tex[1]) break;
            VfxState st = vfx_state_default();
            st.tex = t->tex[pass];
            st.blend = pass ? VFX_BLEND_ADD : VFX_BLEND_ALPHA;
            st.flags = VFX_ZTEST;
            VfxVert *vv = vfx_dl_tris(dl, &st, (ns - 1u) * 6);
            u32 o = 0;
            for (u32 j = 0; j + 1 < ns; j++) {
                const f32 ua = F - A[j] / span, ub = F - A[j + 1] / span;
                const f32 aa = F * (1.0F - A[j] / oldest), ab = F * (1.0F - A[j + 1] / oldest);
                const f32 *q[6] = { P[j].p[0], P[j].p[1], P[j + 1].p[1], P[j].p[0], P[j + 1].p[1], P[j + 1].p[0] };
                const f32 uu[6] = { ua, ua, ub, ua, ub, ub }, vc[6] = { 1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 1.0F }, al[6] = { aa, aa, ab, aa, ab, ab };
                for (u32 c = 0; c < 6; c++, o++) {
                    memset(&vv[o], 0, sizeof vv[o]);
                    memcpy(vv[o].pos, q[c], sizeof vv[o].pos);
                    vv[o].uv[0] = uu[c], vv[o].uv[1] = vc[c];
                    vv[o].prim[0] = vv[o].prim[1] = vv[o].prim[2] = 255;
                    const f32 al_c = al[c] < 0.0F ? 0.0F : al[c] > 1.0F ? 1.0F : al[c];
                    vv[o].prim[3] = (u8)(al_c * 255.0F + 0.5F);
                }
            }
        }
    }
}

// --- colour overlays and flash lights (claim sm4sh.fx.overlay) -------------------------------------------------------------------
static void overlay_event(Sm4shVfx *v, const World *w, const SimEvent *ev)
{
    const s32 ent = ev->entity;
    if (!w || ent < 0 || ent >= w->nentities || ent >= SM_MAX_ENTITIES) return;
    const Entity *e = &w->entities[ent];
    if (e->game != SM_GAME_SM4SH || e->kind != SM_KIND_FIGHTER) return;
    if (ev->args[0] == VERB_OVERLAY_OFF) {
        v->ov[ent][0].on = v->ov[ent][1].on = false;
        return;
    }
    const u32 kind = ev->args[1];
    if (v->log) fprintf(v->log, "{\"overlay\":%u,\"ent\":%d,\"rgba\":[%.2f,%.2f,%.2f,%.2f],\"frames\":%u}\n", kind, ent, (double)fbits(ev->args[17]), (double)fbits(ev->args[18]), (double)fbits(ev->args[19]), (double)fbits(ev->args[9]), ev->args[12]);
    Overlay *o = &v->ov[ent][kind == OV_LIGHT || kind == OV_LIGHT_TO];
    f32 now[4] = { 0.0F, 0.0F, 0.0F, 0.0F };
    if (o->on) {
        const f32 k = o->frames && o->age < o->frames ? (f32)o->age / (f32)o->frames : 1.0F;
        for (u32 c = 0; c < 4; c++) now[c] = o->from[c] + (o->to[c] - o->from[c]) * k;
    }
    const f32 to[4] = { fbits(ev->args[17]), fbits(ev->args[18]), fbits(ev->args[19]), fbits(ev->args[9]) };
    const bool change = kind == OV_COLOR_TO || kind == OV_LIGHT_TO;
    if (change && !o->on) return;   // (a change with nothing to change)
    for (u32 c = 0; c < 4; c++) o->from[c] = change ? now[c] : to[c], o->to[c] = to[c];
    if (!change) {
        o->src[0] = fbits(ev->args[3]), o->src[1] = fbits(ev->args[4]);
        o->motion = sm4sh_cext(e)->motion;
    }
    o->on = true, o->age = 0, o->frames = change ? ev->args[12] : 0;
}

static void overlay_step(Sm4shVfx *v, const World *w)
{
    for (s32 i = 0; i < SM_MAX_ENTITIES; i++)
        for (u32 k = 0; k < 2; k++) {
            Overlay *o = &v->ov[i][k];
            if (!o->on) continue;
            const Entity *e = w && i < w->nentities ? &w->entities[i] : NULL;
            if (!e || e->game != SM_GAME_SM4SH || e->kind != SM_KIND_FIGHTER || sm4sh_cext(e)->motion != o->motion) {
                o->on = false;
                continue;
            }
            if (o->age < 0xFFFF) o->age++;
        }
}

// VfxGame.overlay: the colour overlay mixes the model's colour toward its rgb by its alpha; the flash light adds its rgb x alpha lit from its source
// direction (the renderer's add term, N.L with that direction: our reading, the game's shader terms are not read).
static bool s4_overlay(void *self, const World *w, s32 ent, VfxOverlay *out)
{
    Sm4shVfx *v = self;
    if (!w || ent < 0 || ent >= w->nentities || ent >= SM_MAX_ENTITIES) return false;
    const Entity *e = &w->entities[ent];
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return false;
    bool any = false;
    memset(out, 0, sizeof *out);
    out->dir.y = 1.0F;
    for (u32 k = 0; k < 2; k++) {
        const Overlay *o = &v->ov[ent][k];
        if (!o->on || o->motion != sm4sh_cext(e)->motion) continue;
        const f32 t = o->frames && o->age < o->frames ? (f32)o->age / (f32)o->frames : 1.0F;
        f32 c[4];
        for (u32 q = 0; q < 4; q++) {
            c[q] = o->from[q] + (o->to[q] - o->from[q]) * t;
            c[q] = c[q] < 0.0F ? 0.0F : c[q] > 1.0F ? 1.0F : c[q];
        }
        if (c[3] <= 0.0F) continue;
        any = true;
        if (k == 0) {
            memcpy(out->col, c, sizeof out->col);
        } else {
            for (u32 q = 0; q < 3; q++) out->add[q] = c[q] * c[3];
            const f32 f = e->posture.facing < 0 ? -1.0F : 1.0F, dx = o->src[0] * f, dy = o->src[1], l = sqrtf(dx * dx + dy * dy + 1.0F);
            out->dir = (Vec3){ dx / l, dy / l, 1.0F / l };
        }
    }
    // A held smash's charge flash (the hold motions' expression START_CHARGE with its defaults: the game's code): the body pulses toward a
    // pale yellow every 9 ticks of the hold status, its peaks 4.5 + 9 k ticks in, the mix 0.6 there and falling as a raised cosine (fitted to
    // the Cemu frames of sp_koopajr_smash_hold 384 .. 410, placed by time: the fighter's mean colour 72 / 73 / 58 at rest, 145 / 140 / 108 at
    // the peaks 389, 399, 407; ours 59 / 65 / 50 and 130 / 128 / 99; claim sm4sh.fx.charge-flash). The hold's motion frame stands still
    // in the sim, so the status's age clocks it. The charge owns the colour through the hold: a script's own colour overlay there does not
    // show (Mega Man's AttackS4Hold effect script flips Color_Overlay blue / yellow every 2 ticks; the game's frames of
    // gfx_s4fx_rockman_fsmash 396 .. 440 show his body blue between the charge's pale peaks, never yellow; claim sm4sh.fx.charge-flash).
    const u32 st = sm4sh_cext(e)->status;
    if (st == S4ST_ATTACK_S4_HOLD || st == S4ST_ATTACK_HI4_HOLD || st == S4ST_ATTACK_LW4_HOLD) {
        memset(out->col, 0, sizeof out->col);
        any = out->add[0] > 0.0F || out->add[1] > 0.0F || out->add[2] > 0.0F;
        f32 ph = ((f32)sm4sh_cext(e)->status_age - 4.5F) / 9.0F;
        ph -= (f32)(s32)ph;
        if (ph < 0.0F) ph += 1.0F;
        // (the raised cosine 0.5 + 0.5 cos(2 pi d) of the distance d to the nearest peak, as a smoothstep: no libm)
        const f32 d = ph > 0.5F ? 1.0F - ph : ph, u = d * 2.0F, k = 1.0F - u * u * (3.0F - 2.0F * u);
        if (k > 0.0F) {
            out->col[0] = 1.0F, out->col[1] = 0.95F, out->col[2] = 0.72F, out->col[3] = 0.6F * k;
            any = true;
        }
    }
    return any;
}

// --- the adapter -------------------------------------------------------------------------------------------------------------
static bool s4_want(void *self, const SimEvent *ev)
{
    (void)self;
    return ev->game == SM_GAME_SM4SH && (ev->kind == S4VFX_EV_EFFECT || ev->kind == S4VFX_EV_STAGE || ev->kind == S4VFX_EV_COMMON || ev->kind == S4VFX_EV_CODE ||
                                         (ev->kind >= VFXH_EV_HIT && ev->kind <= VFXH_EV_KO));
}

static bool s4_same(void *self, const SimEvent *a, const SimEvent *b)
{
    (void)self;
    if (a->kind != b->kind || a->game != b->game) return false;
    if (a->kind == S4VFX_EV_EFFECT || a->kind == S4VFX_EV_CODE) return !memcmp(a->args, b->args, 3 * sizeof(u32));
    if (a->kind == S4VFX_EV_STAGE) return a->args[0] == b->args[0];
    return a->kind != VFXH_EV_HIT || (a->args[0] & 0xFF) == (b->args[0] & 0xFF);
}

static bool kind_alive(const Sm4shVfx *v, s32 ent, u32 id)
{
    for (u32 i = 0; i < MAX_INST; i++)
        if (live_used(&v->live[i]) && v->live[i].ent == ent && v->live[i].id == id) return true;
    return false;
}

// The kind's instances of `ent` fade (their particles play out) or, `now`, end at once.
static void kill_kind(Sm4shVfx *v, s32 ent, u32 id, bool now)
{
    for (u32 i = 0; i < MAX_INST; i++) {
        FxLive *l = &v->live[i];
        if (!live_used(l) || l->ent != ent || l->id != id) continue;
        if (l->code_h & S4CODE_H_OTHER) continue;   // (one asked for another body: its own handle ends it, sm4sh_msc_fx.h)
        if (now) {
            if (l->handle) s4ptcl_kill(v->ptcl, l->handle), l->handle = 0;
            model_end(v, l);
        } else live_fade(v, l);
    }
}

// Every effect on a held prop's joints (2001 ..) of the entity ends at once: the prop went (prop_scripts).
static void prop_kill_all(Sm4shVfx *v, s32 ent)
{
    for (u32 i = 0; i < MAX_INST; i++) {
        FxLive *l = &v->live[i];
        if (!live_used(l) || l->ent != ent || l->joint <= 2000 || l->joint >= 2000 + PROP_JOINTS) continue;
        if (l->handle) s4ptcl_kill(v->ptcl, l->handle), l->handle = 0;
        model_end(v, l);
    }
}

// EFFECT_DETACH_KIND(id, -1): the kind's instances let go of their owner: they stay where they are and no status change ends them;
// a set that would never end by itself (an endless emitter) stops emitting, the rest play out as they would have (Ultimate's detach;
// in the sweep the detached sets live as the faded ones did: claim sm4sh.fx.effect-off-detach).
static void detach_kind(Sm4shVfx *v, s32 ent, u32 id)
{
    for (u32 i = 0; i < MAX_INST; i++) {
        FxLive *l = &v->live[i];
        if (!live_used(l) || l->ent != ent || l->id != id) continue;
        l->follow = false;
        l->flags &= ~(u32)FL_TERMINATE;
        if (l->handle && s4ptcl_endless(v->ptcl, l->handle) && !l->fading) live_fade(v, l);
    }
}

// A hit set of entry `entry` is about to start on `ent`: with two of that kind alive there already, the older ends at once (the game's
// effect module keeps two hit sets of a kind per owner: the third started kills the oldest's slot on its tick, 89 of 89 such starts of
// the FX sweep's PtcCommonHit* sets and shock waves, none while one is alive; Fox's jab, Kirby's, Sheik's. Claim sm4sh.fx.hit-cap)
static void hit_cap(Sm4shVfx *v, s32 ent, u32 entry)
{
    const u32 id = COMMON_BANK << 16 | entry;
    FxLive *old = NULL;
    u32 n = 0;
    for (u32 i = 0; i < MAX_INST; i++) {
        FxLive *l = &v->live[i];
        if (!live_used(l) || l->ent != ent || l->id != id || !l->world) continue;
        n++;
        if (!old || l->ev_tick < old->ev_tick || (l->ev_tick == old->ev_tick && l->ev_seq < old->ev_seq)) old = l;
    }
    if (n < 2 || !old) return;
    if (old->handle) s4ptcl_kill(v->ptcl, old->handle), old->handle = 0;
    model_end(v, old);
}

// A house event's place as a request at a world point (no entity frame): pos in this game's units.
// `size` scales the set's matrix; `pscale` its particles alone (the hit sets' size, claim sm4sh.fx.hit-size); `color` (or NULL) tints it.
static u32 start_at(Sm4shVfx *v, const World *w, s32 ent, u32 entry, Vec3 pos, const f32 rot_deg[3], f32 size, f32 pscale, u32 seed, const f32 *color)
{
    v->stats.requests++;
    Bank *b = bank_load(v, "");
    Sm4shEfcEntry en = b ? sm4sh_efc_entry(&b->efc, entry) : (Sm4shEfcEntry){ 0, -1, NULL, 0 };
    if (v->log && b)
        fprintf(v->log, "{\"fx\":\"world\",\"ent\":%d,\"id\":\"%08X\",\"set\":\"%s\",\"model\":\"%s\"}\n", ent, COMMON_BANK << 16 | entry,
                en.set >= 0 ? s4eft_set_name(b->eft, (u32)en.set) : "", en.model ? en.model : "");
    FxLive *l = live_alloc(v);
    if ((en.set < 0 && !en.model) || !l) return 0;
    Mat43 m;
    f32 p[3] = { pos.x, pos.y, pos.z };
    mat_local(&m, p, rot_deg, size);
    u32 h = 0;
    if (en.set >= 0) {
        h = s4ptcl_spawn(v->ptcl, b->eft, (u32)en.set, &m, seed);
        if (!h) return 0;
        if (pscale != 1.0F) s4ptcl_set_particle_scale(v->ptcl, h, pscale);
        if (color) {
            f32 c[4] = { color[0], color[1], color[2], 1.0F };
            s4ptcl_set_color(v->ptcl, h, c);
        }
    }
    memset(l, 0, sizeof *l);
    l->handle = h, l->ent = ent, l->id = COMMON_BANK << 16 | entry, l->motion = -1;
    l->world = true;
    if (en.model && pscale != 1.0F) mat_local(&m, p, rot_deg, size * pscale);   // (a model has no particles: the hit's size scales its matrix)
    model_start(v, l, b, en.model, &m);
    if (!live_used(l)) return 0;
    // (an entry with flag 0x10 runs its model again until it is ended: Ike's EffIkeHunkaSwordFlare, 21 frames, stays the 67 ticks of
    // his Eruption's end to the status change, the game's slots; Pit's rapid jab's EffPitC00Attack100 to its EFFECT_OFF; claim
    // sm4sh.fx.efc-loop)
    if (en.model && (en.flags & 0x10)) l->flags |= FL_ENT_LIFE;
    (void)w;
    v->stats.started++;
    return (u32)(l - v->live) + 1;
}

// The status code's requests (sm4sh_msc_fx.h: the MSC's sys 0x1C), and its calls on a request's handle.
static u32 code_request(Sm4shVfx *v, const World *w, const SimEvent *ev, u32 seed)
{
    const u32 *a = ev->args;
    switch (a[0]) {
    case S4CODE_PLACE: case S4CODE_FOLLOW: {
        f32 pos[3], rot[3], size = fbits(a[9]);
        for (u32 i = 0; i < 3; i++) pos[i] = fbits(a[3 + i]), rot[i] = fbits(a[6 + i]);
        Mat43 local;
        mat_local(&local, pos, rot, size);
        const u32 fl = ((a[10] & S4CODE_FL_JOINT_FRAME) ? FL_JOINT_FRAME : 0) | ((a[10] & S4CODE_FL_TERMINATE) ? FL_TERMINATE : 0);
        if (a[10] & S4CODE_FL_BANK_ID) v->bank_kind = (s32)((a[1] >> 16) & 0xFFu);
        v->req_world_axes = (a[10] & S4CODE_FL_WORLD_AXES) != 0;
        u32 slot = start_effect(v, w, ev->entity, a[0] == S4CODE_FOLLOW ? VERB_FOLLOW : VERB_PLACE, a[1], (s32)a[2], &local, fl, seed, NULL);
        v->bank_kind = -1, v->req_world_axes = false;
        if (slot && slot <= MAX_INST) {
            FxLive *l = &v->live[slot - 1];
            l->code_h = a[11], l->csize = size, l->world = (s32)a[2] == S4CODE_JOINT_WORLD;
            // Cloud's Limit gauge (S4P-G4; playtest 2026-12-20, miibrawler-cloud note 1: no gauge while charging): Limit Charge's main asks for
            // EffCloudLimitgauge on his joint 0 (cloud.mscsb script_2301: sys 0x1C selector 0x31, id 0x3370012, y the vl offset) and hands the
            // handle to the meter (instance int 0x10000083, the one his init names with float 0x2F, sys 0x21 selector 0x32); the game's own meter
            // code keeps it. Its model's 101 frames (model.omo / model.mta: 0x65) are the gauge's 0 .. 100, so it shows the gauge's value as its
            // frame and stays while the charge's status lasts (claim sm4sh.meter.cloud-gauge-model; the meter code itself is not read)
            if (a[1] == 0x03370012u) l->flags |= FL_GAUGE;
            if ((a[10] & S4CODE_FL_LOOP) && l->model) l->flags |= FL_ENT_LIFE;   // (its model runs again until it is ended: Witch Time's clock)
            if ((a[10] & S4CODE_FL_SPAN) && l->model) {   // (its animation once over that many ticks: the clock's hand turns once over the slow)
                const u32 span = a[10] >> S4CODE_SPAN_SHIFT;
                l->rate = (f32)v->mdl[l->model - 1].frames / (f32)(span ? span : 1u), l->racc = 0.0F, l->smooth = l->front = true;
            }
            memcpy(l->cpos, pos, sizeof pos), memcpy(l->crot, rot, sizeof rot);
        }
        return slot;
    }
    case S4CODE_OFF_KIND:
        kill_kind(v, ev->entity, a[1], (a[10] & S4CODE_FL_KILL) != 0);
        return 0;
    case S4CODE_HANDLE_OFF: case S4CODE_HANDLE_SET:
        for (u32 i = 0; i < MAX_INST; i++) {
            FxLive *l = &v->live[i];
            if (!live_used(l) || !l->code_h || l->code_h != a[1]) continue;
            if (a[0] == S4CODE_HANDLE_OFF) {
                if (a[10] & S4CODE_FL_KILL) {   // (selector 8's kill flag: at once)
                    if (l->handle) s4ptcl_kill(v->ptcl, l->handle), l->handle = 0;
                    model_end(v, l);
                } else if (!l->fading) live_fade(v, l);
                continue;
            }
            for (u32 k = 0; k < 3; k++) {
                if (a[10] & S4CODE_SET_POS) l->cpos[k] = fbits(a[3 + k]);
                if (a[10] & S4CODE_SET_ROT) l->crot[k] = fbits(a[6 + k]);
            }
            if (a[10] & S4CODE_SET_SIZE) l->csize = fbits(a[9]);
            mat_local(&l->local, l->cpos, l->crot, l->csize);
            if (l->world) live_matrix(v, l, &l->local);   // (a world point's: the offset is the place, its model's too; a follower's next step takes it)
        }
        return 0;
    default: return 0;
    }
}

static void s4_spawn(void *self, FxInst *fi, const World *w, u32 age)
{
    Sm4shVfx *v = self;
    const SimEvent *ev = &fi->ev;
    u32 seed = mix_seed(ev), slot = 0;
    if (ev->kind == S4VFX_EV_STAGE) {
        slot = start_stage(v, w, ev->args[0], seed);
    } else if (ev->kind == S4VFX_EV_COMMON) {
        // the game's code's common effect at a place (the star KO's DeadFlash, sm4sh_damage.c dead_up_exec)
        const f32 r0[3] = { 0.0F, 0.0F, 0.0F };
        slot = start_at(v, w, ev->entity, ev->args[0], v3(fbits(ev->args[1]), fbits(ev->args[2]), fbits(ev->args[3])), r0, fbits(ev->args[4]), 1.0F, seed, NULL);
    } else if (ev->kind == S4VFX_EV_CODE) {
        slot = code_request(v, w, ev, seed);
    } else if (ev->kind == S4VFX_EV_EFFECT) {
        const u32 verb = S4VFX_VERB(ev->args[0]), mir = S4VFX_MIRROR(ev->args[0]);
        if (verb == VERB_OFF_KIND) {
            if (ev->args[10] & S4VFX_FL_DETACH) detach_kind(v, ev->entity, ev->args[1]);
            else if (ev->args[10] & S4VFX_FL_BY_FLAG) {
                for (u32 k = 0; k < MAX_INST; k++) {
                    FxLive *l = &v->live[k];
                    if (live_used(l) && l->ent == ev->entity && (l->flags & FL_TERMINATE)) {
                        if (!(ev->args[10] & FL_OFF_KILL)) {
                            if (!l->fading) live_fade(v, l);
                        } else {
                            if (l->handle) s4ptcl_kill(v->ptcl, l->handle), l->handle = 0;
                            model_end(v, l);
                        }
                    }
                }
            }
            else kill_kind(v, ev->entity, ev->args[1], (ev->args[10] & FL_OFF_KILL) != 0);
            return;
        }
        if (verb == VERB_TRAIL || verb == VERB_TRAIL_OFF) {
            trail_event(v, w, ev);
            return;
        }
        if (verb == VERB_OVERLAY || verb == VERB_OVERLAY_OFF) {
            overlay_event(v, w, ev);
            return;
        }
        // the request's random offsets (uniform in +- the range), from the event's own seed
        f32 pos[3], rot[3];
        u32 s = seed;
        for (u32 i = 0; i < 3; i++) {
            s = s * 1664525u + 1013904223u;
            pos[i] = fbits(ev->args[3 + i]) + fbits(ev->args[11 + i]) * ((f32)(s >> 8) * (2.0F / 16777216.0F) - 1.0F);
            s = s * 1664525u + 1013904223u;
            rot[i] = fbits(ev->args[6 + i]) + fbits(ev->args[14 + i]) * ((f32)(s >> 8) * (2.0F / 16777216.0F) - 1.0F);
        }
        Mat43 local;
        mat_local(&local, pos, rot, fbits(ev->args[9]));
        // (not for a weapon's own request: its frame facing left is its turn already, joint_frame; mirrored as well, Mega Man's Air Shooter
        // (EFFECT_FOLLOW_FLIP on axis 1) lay on its side facing left and stands upright as the game's unmirrored, gfx_left_rockman_uair
        // 398 .. 406: the 2026-12-28 playtest's "the up air's tornado is rotated wrong"; claim sm4sh.fx.flip-weapon)
        const bool weapon_req = w && ev->entity >= 0 && ev->entity < w->nentities && w->entities[ev->entity].kind == SM_KIND_ARTICLE;
        if (mir && (ev->args[10] & FL_JOINT_FRAME) && !weapon_req) flip_local(&local, mir);
        f32 col[4] = { fbits(ev->args[17]), fbits(ev->args[18]), fbits(ev->args[19]), 1.0F };
        if (col[0] > 1.5F || col[1] > 1.5F || col[2] > 1.5F)   // (0..255 in some scripts, 0..1 in others)
            for (u32 i = 0; i < 3; i++) col[i] /= 255.0F;
        if (ev->args[10] & S4VFX_FL_ALPHA) col[3] = col[0], col[0] = col[1] = col[2] = 1.0F;
        slot = start_effect(v, w, ev->entity, verb, ev->args[1], (s32)ev->args[2], &local, ev->args[10], seed,
                            ev->args[10] & (FL_COLOR | S4VFX_FL_ALPHA) ? col : NULL);
        if (slot && slot <= MAX_INST)
            v->live[slot - 1].flags |= ((ev->args[0] & S4VFX_A0_TILL_LAND) ? FL_TILL_LAND : 0u) | ((ev->args[0] & S4VFX_A0_ART_SCALE) ? FL_ART_SCALE : 0u);
        if (slot && (ev->args[0] & S4VFX_A0_COLOR0) && v->live[slot - 1].handle) {
            s4ptcl_set_color0(v->ptcl, v->live[slot - 1].handle, col);
            // (with the model tint, Cloud's stroke colour: the flat-colour emitters (mode 0) too, not the two-colour ones (mode 2):
            // claim sm4sh.cloud.stroke-color)
            if (ev->args[0] & S4VFX_A0_TINT) s4ptcl_set_color0_modes(v->ptcl, v->live[slot - 1].handle, 3u);
        }
        if (slot && slot <= MAX_INST && (ev->args[0] & S4VFX_A0_TINT)) {
            v->live[slot - 1].tinted = true;
            for (u32 i = 0; i < 3; i++) v->live[slot - 1].tint[i] = col[i];
        }
    } else if (w) {
        // the house's events arrive in the stage's units: into this game's
        f32 k = sm_units_to_stage(world_assets(w), SM_GAME_SM4SH, w->rules.xg_size);
        if (k <= 0.0F) k = 1.0F;
        Vec3 pos = { fbits(ev->args[1]) / k, fbits(ev->args[2]) / k, fbits(ev->args[3]) / k };
        u32 el = ev->args[0] & 0xFF;
        switch (ev->kind) {
        case VFXH_EV_HIT: {
            // The game's hit sets (claim sm4sh.fx.hit-sets, traced: the FX sweep's requests on the victim's effect module, its +0x44 entry):
            // by the hitbox's element a spark set, small below 12.5 damage and large from it, and for normal, cut and sting hits a shock
            // set (the normal one a set and a model, the cut one a model) beside it, both at the hit's size 0.3 + 0.04 d (claim sm4sh.fx.hit-size).
            // Darkness and aura hits and hits of no damage ask none (the victim's own damage effect stands for the first two).
            // The spark sets turn by a random angle about their z axis; the shock sets lie along the hit's angle (sm4sh_vfx_hit_rot, args 10 .. 12).
            f32 dmg = ev->nargs >= 10 ? fbits(ev->args[9]) : 0.0F;
            bool big = dmg >= 12.5F;
            u32 sel = ev->args[8] == S4_HIT_NATIVE ? ev->args[7] : el == VFXH_EL_SLASH ? S4EL_CUT : el == VFXH_EL_ELEC ? S4EL_ELEC
                    : el == VFXH_EL_ICE ? S4EL_ICE : el == VFXH_EL_FIRE ? S4EL_FIRE : el == VFXH_EL_COIN ? S4EL_COIN : S4EL_NORMAL;
            if (sel == S4EL_DARK || sel == S4EL_AURA || (ev->nargs >= 10 && dmg <= 0.0F)) break;
            u32 spark = big ? FX_HIT_NORMAL : FX_HIT_NORMAL_S, shock = FX_HIT_NORMAL_SHOCK;
            switch (sel) {
            case S4EL_CUT: spark = FX_HIT_CUT, shock = FX_HIT_CUT_SHOCK; break;
            case S4EL_STING: spark = FX_HIT_STING, shock = FX_HIT_CUT_SHOCK; break;
            case S4EL_ELEC: spark = big ? FX_HIT_ELEC : FX_HIT_ELEC_S, shock = 0; break;
            case S4EL_FIRE: spark = big ? FX_HIT_FIRE : FX_HIT_FIRE_S, shock = 0; break;
            // (a freezing hit: the small spark 0x8B at 11.55 damage and beside it 0x3F, both at the hit's size, 0x3F turned a quarter about y
            // whatever the hit's angle: PK Freeze's hit, sp_lucas_n_freeze / 50 / 100 644, 0.762 = 0.3 + 0.04 x 11.55; the large spark 0x3E by
            // the table's names; claim sm4sh.damage.ice)
            case S4EL_ICE: spark = big ? FX_HIT_ICE : FX_HIT_ICE_S, shock = FX_HIT_ICE_SHOCK; break;
            case S4EL_MAGIC: spark = big ? FX_HIT_MAGIC : FX_HIT_MAGIC_S, shock = 0; break;
            case S4EL_COIN: spark = FX_HIT_COIN, shock = 0; break;
            default: break;
            }
            f32 size = ev->nargs >= 10 ? 0.3F + 0.04F * dmg : 1.0F;
            // (a coin hit's set is asked at size 1, unturned)
            f32 rz = sel == S4EL_COIN ? 0.0F : (f32)((seed * 2246822519u) >> 8) * (360.0F / 16777216.0F);
            const f32 r0[3] = { 0.0F, 0.0F, rz };
            if (sel != S4EL_COIN) hit_cap(v, ev->entity, spark);   // (Mario's coins keep 4 alive in his Super Jump Punch)
            slot = start_at(v, w, ev->entity, spark, pos, r0, 1.0F, sel == S4EL_COIN ? 1.0F : size, seed, NULL);
            if (slot && slot <= MAX_INST) v->live[slot - 1].ev_tick = ev->tick, v->live[slot - 1].ev_seq = ev->seq;
            if (shock) {
                // the shock set's frame: the game's for the hit, else unrotated (a sword's cut and a sting lie along the attack's own
                // direction in the game, a form not read here: divergence sm4sh.fx.hit-dir-joint)
                f32 r[3] = { 0.0F, 0.0F, 0.0F };
                if (ev->nargs >= 13)
                    for (u32 i = 0; i < 3; i++) r[i] = fbits(ev->args[10 + i]) * (180.0F / 3.14159265F);
                if (shock == FX_HIT_ICE_SHOCK) r[0] = 0.0F, r[1] = 90.0F, r[2] = 0.0F;
                hit_cap(v, ev->entity, shock);
                u32 s2 = start_at(v, w, ev->entity, shock, pos, r, 1.0F, size, seed + 1, NULL);
                if (s2 && s2 <= MAX_INST) {
                    v->live[s2 - 1].ev_tick = ev->tick, v->live[s2 - 1].ev_seq = ev->seq, v->live[s2 - 1].ev_kind = ev->kind;
                    if (slot && slot <= MAX_INST) v->live[slot - 1].next = (u16)s2;
                    else slot = s2;
                }
            }
            // The sweat (PtcCommonHitSweat, claim sm4sh.fx.hit-sweat): beside a normal, cut or sting hit's sets on a fighter of flesh, one hit
            // in five, where the spark stands, turned a quarter about y against the victim's facing, size 1 (the FX sweep: 77 of 396 such
            // hits, none on any other; Ultimate's lifted rule is the same shape, a draw of the effect RNG against a parameter, claim
            // ult.vfx.hit-sweat). Ours draws from the hit's seed, not the game's RNG: the sweep compares the game's against our chances.
            const Entity *ve = ev->entity >= 0 && ev->entity < w->nentities ? &w->entities[ev->entity] : NULL;
            const CharData *vc = ve && ve->kind == SM_KIND_FIGHTER ? entity_char(w, ve) : NULL;
            const bool bio = vc && vc->name && strcmp(vc->name, "samus") && strcmp(vc->name, "robot") && strcmp(vc->name, "rockman");
            if ((sel == S4EL_NORMAL || sel == S4EL_CUT || sel == S4EL_STING) && bio) {
                if (v->observe) {
                    SimEvent ce = *ev;
                    ce.args[0] = S4VFX_VERB_CHANCE, ce.args[1] = COMMON_BANK << 16 | FX_HIT_SWEAT;
                    v->observe(v->observe_user, &ce, "", "");
                }
                if (((seed * 2654435761u) >> 16) % S4_SWEAT_ONE_IN == 0 && !SM_ENV_ONCE("SM_S4FX_NOSWEAT")) {
                    const f32 rs[3] = { 0.0F, ve->posture.facing < 0 ? 90.0F : -90.0F, 0.0F };
                    u32 s3 = start_at(v, w, ev->entity, FX_HIT_SWEAT, pos, rs, 1.0F, 1.0F, seed + 2, NULL);
                    if (s3 && s3 <= MAX_INST) {
                        v->live[s3 - 1].ev_tick = ev->tick, v->live[s3 - 1].ev_seq = ev->seq, v->live[s3 - 1].ev_kind = ev->kind;
                        u32 last = slot;
                        for (u32 n = 0; n < 2 && last && last <= MAX_INST && v->live[last - 1].next; n++) last = v->live[last - 1].next;
                        if (last && last <= MAX_INST) v->live[last - 1].next = (u16)s3;
                        else slot = s3;
                    }
                }
            }
            break;
        }
        case VFXH_EV_SHIELD: {
            // The game's sets on a hit on a shield (claim sm4sh.fx.shield-hit-sets; Cemu effect logs: Fox's shield, hits_shield 391; Yoshi's egg,
            // mech_shield_yoshi 401): PtcCommonGuardMark (0x1F) placed at the contact with the world's axes, and PtcCommonShieldDamage (0x15) on the
            // bubble, at its centre and its size as the bubble's (shield_step). Yoshi's egg has no bubble and asks the mark alone.
            const f32 r0[3] = { 0.0F, 0.0F, 0.0F };
            const Entity *se = ev->entity >= 0 && ev->entity < w->nentities ? &w->entities[ev->entity] : NULL;
            const bool egg = se && se->kind == SM_KIND_FIGHTER && se->game == SM_GAME_SM4SH && sm4sh_msc_s4y_fighter(w, se);
            slot = start_at(v, w, ev->entity, FX_GUARD_MARK, pos, r0, 1.0F, 1.0F, seed, NULL);
            // (a counter's contact asks the mark alone: Shulk's Vision in sp_shulk_lw_jab 400, 0x0100001F at the contact and no 0x15; its window
            // is no bubble, shield_bubble)
            if (!egg && se && se->hit.shield.radius > 0.0F && (sm4sh_counter_status(w, se) < 0 || shield_bubble(w, se))) {
                const Vec3 c = { se->hit.shield.pos.x, se->hit.shield.pos.y, se->hit.shield.pos.z };
                u32 s2 = start_at(v, w, ev->entity, FX_SHIELD_DAMAGE, c, r0, se->hit.shield.radius * S4_SHIELD_K, 1.0F, seed + 1, NULL);
                if (s2 && s2 <= MAX_INST) {
                    v->live[s2 - 1].ev_tick = ev->tick, v->live[s2 - 1].ev_seq = ev->seq, v->live[s2 - 1].ev_kind = ev->kind;
                    if (slot && slot <= MAX_INST) v->live[slot - 1].next = (u16)s2;
                    else slot = s2;
                }
            }
            break;
        }
        case VFXH_EV_KO: {
            // a star or screen KO has no blast (msc script_220 asks the blast only in mode 0; claim sm4sh.dead.up-modes)
            if (ev->entity >= 0 && ev->entity < w->nentities && sm4sh_dead_mode(w, &w->entities[ev->entity]) != S4_DEAD_NORMAL) break;
            // the blast stands on the line the fighter went out of, its axis the line's inward normal (PB-KOFX, claim sm4sh.fx.ko-blast), in the port's colour
            f32 dx = ev->nargs >= 10 ? fbits(ev->args[8]) : fbits(ev->args[5]), dy = ev->nargs >= 10 ? fbits(ev->args[9]) : fbits(ev->args[6]);
            f32 rz = (dx != 0.0F || dy != 0.0F) ? atan2f(-dx, dy) * (180.0F / 3.14159265F) : 0.0F;
            const f32 r[3] = { 0.0F, 0.0F, rz };
            static const f32 kPort[4][3] = { { 1.0F, 0.6F, 0.6F }, { 0.6F, 0.7F, 1.0F }, { 1.0F, 0.95F, 0.6F }, { 0.65F, 1.0F, 0.7F } };
            slot = start_at(v, w, ev->entity, FX_DEAD, pos, r, 1.0F, 1.0F, seed, kPort[ev->args[0] & 3]);
            start_at(v, w, ev->entity, FX_DEAD_FLASH, pos, r, 1.0F, 1.0F, seed + 1, NULL);
            break;
        }
        default: break;
        }
    }
    fi->user = slot;
    if (slot && slot <= MAX_INST) v->live[slot - 1].ev_tick = ev->tick, v->live[slot - 1].ev_seq = ev->seq, v->live[slot - 1].ev_kind = ev->kind;
    (void)age;   // (the system steps every instance together: an effect found late by a rollback starts now, at most VFX_MAX_CATCHUP frames late)
}

static void s4_cancel(void *self, FxInst *fi)
{
    Sm4shVfx *v = self;
    if (!fi->user || fi->user > MAX_INST) return;
    FxLive *l = &v->live[fi->user - 1];
    u32 tick = l->ev_tick, seq = l->ev_seq, kind = l->ev_kind;
    for (u32 n = 0; n < 4; n++) {   // (the instance and those its event started beside it: a hit's second set)
        if (live_used(l)) v->stats.cancelled++;
        if (l->handle) s4ptcl_kill(v->ptcl, l->handle), l->handle = 0;
        model_end(v, l);
        u16 nx = l->next;
        l->next = 0;
        if (!nx || nx > MAX_INST) break;
        l = &v->live[nx - 1];
        if (!live_used(l) || l->ev_tick != tick || l->ev_seq != seq || l->ev_kind != kind) break;   // (that slot has been reused)
    }
}

// The player's colour on shield bubble `h` of fighter `e` (claim sm4sh.fx.shield-tint): the game colours one emitter of PtcCommonShield alone,
// its 16 x 32 one, with the port's colour (P1 1, 0.2, 0.2; P2 0.26, 0.44, 1; P3 0.72, 0.45, 0.07; P4 0.18, 0.78, 0.22: that emitter's particle
// colour 0 in the draw log of gfx_shield_ports, the same in each frame read), and leaves its other emitters (the 64 x 64 and 64 x 128 ones)
// and the bubble's second set white. Before S4-CORRIN2, ours tinted every glowing emitter with colours fitted by eye, which coloured the
// bubble's whites and bright highlights the game keeps. A CPU's stays the set's own white (unrecorded here: gfx_shield_ports' four are humans).
// $SM_S4_SHIELDCOL="r,g,b,a[,mode]" (research) replaces the tint of every port on every emitter; mode 0 the set's colour, 1 colour 0 alone.
#define SHIELD_TINT_TEX_W 16
#define SHIELD_TINT_TEX_H 32
static void shield_tint(Sm4shVfx *v, const Entity *e, u32 h, const S4Eft *bank, u32 set)
{
    static const f32 kPort[4][3] = { { 1.0F, 0.2F, 0.2F }, { 0.26F, 0.44F, 1.0F }, { 0.72F, 0.45F, 0.07F }, { 0.18F, 0.78F, 0.22F } };
    const char *ov = SM_ENV_ONCE("SM_S4_SHIELDCOL");
    const u32 port = (u32)e->fighter.port & 3u;
    if (ov) {
        f32 c[4] = { 1.0F, 1.0F, 1.0F, 1.0F };
        int mode = 0;
        if (sscanf(ov, "%f,%f,%f,%f,%d", &c[0], &c[1], &c[2], &c[3], &mode) < 4) return;
        if (mode) s4ptcl_set_color0(v->ptcl, h, c);
        else s4ptcl_set_color(v->ptcl, h, c);
        return;
    }
    if (v->cpu_ports & (1u << port)) return;
    const u32 n = s4eft_set_nemitters(bank, set);
    for (u32 k = 0; k < n; k++) {
        S4EftEmitterInfo in;
        if (s4eft_emitter_info(bank, set, k, &in) && in.tex_w[0] == SHIELD_TINT_TEX_W && in.tex_h[0] == SHIELD_TINT_TEX_H) {
            s4ptcl_set_emitter_color(v->ptcl, h, k, kPort[port]);
            return;
        }
    }
}

// Whether a Smash 4 fighter's shield is the guard's bubble: the sim also raises hit.shield.active for a counter's window (the probe shows
// the counter as the shield up, size 0: sm4sh_msc_sys_s4l.c) and for Pit's Guardian Orbitars (sm4sh_meters.c), neither of which the game
// draws a bubble for (the 2026-12-28 playtest: Marth's and Roy's Counter showed it). The guard's own statuses only (GuardOff has none:
// sm4sh_game.c drops the shield on the change); Yoshi's guard is his egg (the Guard motions' Model_Changer(0, 1): the game asks no bubble
// for him, mech_shield_yoshi's effect log; claim sm4sh.yoshi.guard-egg).
static bool shield_bubble(const World *w, const Entity *e)
{
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH || !e->hit.shield.active || !(e->hit.shield.radius > 0.0F)) return false;
    const s32 st = (s32)sm4sh_cext(e)->status;
    return (st == S4ST_GUARD_ON || st == S4ST_GUARD || st == S4ST_GUARD_DAMAGE) && !sm4sh_msc_s4y_fighter(w, e);
}
static bool no_bubble(const World *w, const Entity *e) { return e->game == SM_GAME_SM4SH && !shield_bubble(w, e); }

// The shield bubble (claim sm4sh.fx.shield-bubble): the common bank's PtcCommonShield (effect/common's entry 0x13) on each Smash 4 fighter
// whose shield is up, at the shield's centre and scaled with its radius, ended with the shield. It replaces the house's stand-in bubble
// (sm4sh_vfx_house_setup). Driven from the World on display, not from events: a rollback or a load needs nothing re-derived.
static void shield_step(Sm4shVfx *v, const World *w)
{
    static f32 kr = -1.0F;   // the set's size per unit of shield radius (fitted to the game's frame; $SM_S4_SHIELDK)
    if (kr < 0.0F) kr = SM_ENV_ONCE("SM_S4_SHIELDK") ? (f32)atof(SM_ENV_ONCE("SM_S4_SHIELDK")) : S4_SHIELD_K;
    for (s32 i = 0; i < SM_MAX_ENTITIES; i++) {
        u32 *h = &v->shield_h[i];
        if (*h && !s4ptcl_alive(v->ptcl, *h)) *h = 0;
        const Entity *e = w && i < w->nentities ? &w->entities[i] : NULL;
        const bool on = shield_bubble(w, e);
        if (!on) {
            if (*h) s4ptcl_kill(v->ptcl, *h), *h = 0;
            continue;
        }
        Mat43 m;
        const f32 p[3] = { e->hit.shield.pos.x, e->hit.shield.pos.y, e->hit.shield.pos.z }, r0[3] = { 0.0F, 0.0F, 0.0F };
        mat_local(&m, p, r0, e->hit.shield.radius * kr);
        if (*h) {
            s4ptcl_set_matrix(v->ptcl, *h, &m);
            continue;
        }
        Bank *b = bank_load(v, "");
        const Sm4shEfcEntry en = b ? sm4sh_efc_entry(&b->efc, FX_SHIELD) : (Sm4shEfcEntry){ 0, -1, NULL, 0 };
        if (en.set < 0) continue;
        *h = s4ptcl_spawn(v->ptcl, b->eft, (u32)en.set, &m, 0x5100u + (u32)i);
        shield_tint(v, e, *h, b->eft, (u32)en.set);
    }
}

// Sheik's Burst Grenade wire (PtcSheikSakuretuLineT, 0x0311000B): her side special's MSC asks it at the world's origin once the grenade is made
// (sys 0x1C selector 3, sheik.mscsb 0x57826; the game's slot 401 .. 442 in sp_sheik_s's effect log) and her own code places it every tick
// after (sys 0x21 0x3E8 0x18, not in the MSC). Ours places it from her hand (joint 24) to the grenade: its two emitters draw one
// primitive each (a line from 0 to 10 along its y, its texture's dashes scrolling) on a dir-y particle, which creeps along the set's z (1e-4
// a frame), so the set's z is the span's direction, its origin her hand, and the particles' y scale (EmitterSet::SetParticleScale's y alone,
// so the creep's direction is not bent by it) the span over the line's 10. Checked by headless frames against the game's (sidebyside
// sp_sheik_s 415 .. 435: the dashes run from her hand to the grenade); claim sm4sh.sheik.grenade-wire
#define SHEIK_WIRE 0x0311000Bu
#define WIRE_MESH_LEN 10.0F   // (its two primitives run from 0 to 10 along their y)
#define WIRE_HAND_JOINT 24   // (her hand: the pull's line end, PtcSheikSakuretuLineEnd, is asked on it, the effect log's 444)
static bool wire_place(Sm4shVfx *v, const World *w, FxLive *l)
{
    if (l->id != SHEIK_WIRE || !l->world || l->ent < 0 || l->ent >= w->nentities) return false;
    const Entity *sheik = &w->entities[l->ent];
    const Entity *g = NULL;
    for (s32 i = 0; i < w->nentities && !g; i++) {
        const Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_cwext(e)->removed || world_entity((World *)(uintptr_t)w, e->art.spawner) != sheik) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->art == S4ART_SGRENADE) g = e;
    }
    Mat43 hm, gm;
    if (!g || !fx_frame(v, w, l->ent, WIRE_HAND_JOINT, &hm) || !fx_frame(v, w, (s32)(g - w->entities), 0, &gm)) return true;
    f32 d[3];
    for (u32 k = 0; k < 3; k++) d[k] = gm.m[3][k] - hm.m[3][k];
    f32 len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    f32 zs[3] = { 1.0F, 0.0F, 0.0F };   // (the span's direction: the set's z, along which its particles creep, sets their dir-y axis)
    if (len > 1e-3F) zs[0] = d[0] / len, zs[1] = d[1] / len, zs[2] = d[2] / len;
    else len = 1e-3F;
    f32 ys[3] = { zs[1], -zs[0], 0.0F };   // (square to it in the stage's plane: the axis whose length scales the particles' length)
    const f32 yl = sqrtf(ys[0] * ys[0] + ys[1] * ys[1]);
    if (yl < 1e-6F) ys[0] = 0.0F, ys[1] = 1.0F;
    else ys[0] /= yl, ys[1] /= yl;
    const f32 xs[3] = { ys[1] * zs[2] - ys[2] * zs[1], ys[2] * zs[0] - ys[0] * zs[2], ys[0] * zs[1] - ys[1] * zs[0] };
    Mat43 m;
    for (u32 k = 0; k < 3; k++)
        m.m[0][k] = xs[k], m.m[1][k] = ys[k], m.m[2][k] = zs[k], m.m[3][k] = hm.m[3][k];
    live_matrix(v, l, &m);
    if (l->handle) s4ptcl_set_particle_scale_y(v->ptcl, l->handle, len / WIRE_MESH_LEN);
    return true;
}

static void s4_step(void *self, const World *w)
{
    Sm4shVfx *v = self;
    static int nohold = -1;   // (dev A/B: $SM_S4FX_NOHOLD steps the emitter sets through their fighter's hitlag, as before)
    if (nohold < 0) nohold = SM_ENV_ONCE("SM_S4FX_NOHOLD") ? 1 : 0;
    for (u32 i = 0; i < MAX_INST; i++) {
        FxLive *l = &v->live[i];
        if (!live_used(l)) continue;
        if (l->handle && !s4ptcl_alive(v->ptcl, l->handle)) l->handle = 0;
        if (l->kill_in && !--l->kill_in && l->handle) s4ptcl_kill(v->ptcl, l->handle), l->handle = 0;
        if (!live_used(l)) continue;
        // (a following model holds its frame while its fighter is in hitlag; tier 4, from the FX sweep's slots. Bayonetta's down tilt
        // EffCommonWhirlwindL's 29 ticks across a 7-tick hitlag, once read as a hold, is the entry's extra set: claim sm4sh.fx.efc-extra)
        const Entity *oe = w && l->ent >= 0 && l->ent < w->nentities ? &w->entities[l->ent] : NULL;
        // (the hit sets' shock models do not: EffCommonHitCutShockWave's slot lives 11 ticks through any hitlag, the FX sweep's hits)
        bool stopped = !l->world && !l->stage && oe && oe->kind == SM_KIND_FIGHTER && oe->game == SM_GAME_SM4SH && sm4sh_stop_holds_fx(sm4sh_cext(oe));
        // (a placed model runs on: EffCommonCrown's slot is 19 ticks and the smash impacts' 9 whatever the hitlag, 51 + 6 sweep requests)
        bool held = l->model && stopped && (l->follow || nohold);
        // (a following emitter set holds too: a slash's slot outlives its particles by the hitlag, PtcCommonAttackLine 7 + 6 ticks over a
        // 6-tick stop; the jump smoke's 43 grows by the aerial's hitlag; a placed one runs on: Fox's down smash's SmashFlash and
        // AttackLine keep 11 and 8 through its 10-tick stop; claim sm4sh.fx.hitlag-hold, the FX sweep's slots against the trace's hitlag)
        if (l->handle && !nohold) s4ptcl_set_stop(v->ptcl, l->handle, stopped && l->follow && !(l->flags & FL_NO_STOP));
        u32 adv = 1;
        if (l->rate > 0.0F) {
            l->racc += l->rate;
            adv = (u32)l->racc;
            l->racc -= (f32)adv;
        }
        if (l->flags & FL_GAUGE) {
            const Entity *ge = w && l->ent >= 0 && l->ent < w->nentities ? &w->entities[l->ent] : NULL;
            if (!ge || ge->kind != SM_KIND_FIGHTER || ge->game != SM_GAME_SM4SH || (s32)sm4sh_cext(ge)->status != l->status) {
                if (l->handle) s4ptcl_kill(v->ptcl, l->handle), l->handle = 0;
                model_end(v, l);
                l->fading = true;
                continue;
            }
            f32 g = sm4sh_cext(ge)->meter;
            l->mframe = 1u + (u32)(g < 0.0F ? 0.0F : g > 100.0F ? 100.0F : g);   // (model_frame: mframe - 1)
            adv = 0;
        }
        if (l->model && !held && adv && (l->mframe += adv) >= v->mdl[l->model - 1].frames && !v->mdl[l->model - 1].loops) {
            if ((l->flags & FL_ENT_LIFE) && !l->fading) l->mframe = 1;
            else model_end(v, l);
        }
        if (l->model && l->handle && v->mdl[l->model - 1].carrier >= 0) {   // (a carrier's set moves with its bone, placed or following)
            Mat43 c;
            carrier_matrix(v, l, &c);
            s4ptcl_set_matrix(v->ptcl, l->handle, &c);
        }
        // (a placed set with a slot's life: Duck Hunt's reticle's first shot effect)
        if (live_used(l) && !l->follow && w && (l->flags & FL_TIMED) && timed_life(l->id) && (s64)w->tick + v->tick_off >= (s64)l->ev_tick + timed_life(l->id)) {
            if (l->handle) s4ptcl_kill(v->ptcl, l->handle), l->handle = 0;
            model_end(v, l);
            l->fading = true;
            continue;
        }
        // (the bury's EffCommonMerikomi, placed: ended as its fighter leaves the bury, Bury or BuryWait; claim sm4sh.damage.bury)
        if (live_used(l) && !l->follow && w && l->id == (COMMON_BANK << 16 | FX_MERIKOMI) && l->ent >= 0 && l->ent < w->nentities && !l->fading) {
            const Entity *pe = &w->entities[l->ent];
            const s32 ps = pe->kind == SM_KIND_FIGHTER && pe->game == SM_GAME_SM4SH ? (s32)sm4sh_cext(pe)->status : -1;
            if (ps != S4ST_BURY && ps != S4ST_BURY_WAIT) {
                if (l->handle) s4ptcl_kill(v->ptcl, l->handle), l->handle = 0;
                model_end(v, l);
                l->fading = true;
                continue;
            }
        }
        if (live_used(l) && w && wire_place(v, w, l)) continue;
        if (!live_used(l) || !l->follow) continue;
        Mat43 base, m;
        if (l->stage) {   // a stage locator on a model's bone: where the stage's clock has it
            if (w && (u32)l->stage <= v->nsfx) {
                stage_matrix(&v->sfx[l->stage - 1], (f32)w->tick, &m);
                live_matrix(v, l, &m);
            }
            continue;
        }
        if (!w && v->pup.on) {   // the puppet's: a Terminate effect ends with its motion (fading on its joint), the rest follow theirs
            if ((l->flags & FL_TERMINATE) && l->motion != v->pup.motion && !l->fading) live_fade(v, l);
            puppet_frame(v, l->joint, true, &base);
            mat43_mul(&m, &base, &l->local);
            live_matrix(v, l, &m);
            continue;
        }
        const Entity *e = w && l->ent >= 0 && l->ent < w->nentities ? &w->entities[l->ent] : NULL;
        bool gone = !e || e->game != SM_GAME_SM4SH || (e->kind != SM_KIND_FIGHTER && e->kind != SM_KIND_ARTICLE);
        if (!gone && l->serial && e->link.serial + 1 != l->serial) gone = true;   // (the slot holds another article now)
        // (a Terminate follow ends at the fighter's status change: the module's +0xCC kill of flag 0x4000, claim sm4sh.fx.follow-commands;
        // every change asks it, claim sm4sh.fx.status-change-off)
        // (but not a smash attack's start into its hold: Mega Man's forward smash charge (MSC, 385 in AttackS4Start) runs on into AttackS4Hold
        // at 389 with no off asked there, the one at 449, the hold's end; ours ended it at the change, a dot for the charge's orb: the
        // 2026-12-28 playtest's "no charge on his arm"; gfx_s4fx_rockman_fsmash, claim sm4sh.fx.smash-hold-keep)
        if ((l->flags & FL_TERMINATE) && e && e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_SM4SH) {
            const s32 st = (s32)sm4sh_cext(e)->status;
            if ((l->status == S4ST_ATTACK_S4_HOLD - 1 || l->status == S4ST_ATTACK_LW4_HOLD - 1 || l->status == S4ST_ATTACK_HI4_HOLD - 1) && st == l->status + 1)
                l->status = st;
        }
        // (but not inside the shield break: ShieldBreakFly's stars (PtcCommonPiyopiyo, its effect script's External_Graphic_Effect2 on joint 19)
        // live through the fall, the landing and the dizzy wait, killed as FuraFuraEnd begins; the game's flag 0x4000 kills come at 753, 1275
        // and 1324 only, mech_shield_break: claim sm4sh.fx.shield-break-stars)
        // (and the bury's EffCommonMerikomi lives through Bury and BuryWait, to the jump out: vic_murabito_lw4_bury 416 .. 501)
        const s32 cst = e && e->kind == SM_KIND_FIGHTER ? (s32)sm4sh_cext(e)->status : -1;
        const bool chain = (l->status >= S4ST_SHIELD_BREAK_FLY && l->status <= S4ST_FURAFURA && cst >= S4ST_SHIELD_BREAK_FLY && cst <= S4ST_FURAFURA) ||
                           ((l->status == S4ST_BURY || l->status == S4ST_BURY_WAIT) && (cst == S4ST_BURY || cst == S4ST_BURY_WAIT));
        if (!gone && (l->flags & FL_TERMINATE) && e->kind == SM_KIND_FIGHTER && cst != l->status && !chain) {
            // (and a set the status change faded runs on through the hitlag: Kirby's jump smoke, faded at Jump -> AttackAir, keeps its
            // 43 across his forward air's two stops (ours held it, 52), where a script's fade holds (Ike's Eruption flare, 31 over the
            // hit's 9-tick stop); claim sm4sh.fx.fade-hold)
            gone = true;
            l->flags |= FL_NO_STOP;
        }
        if (!gone && (l->flags & FL_TERMINATE) && sm4sh_is_weapon(e) && sm4sh_cwext(e)->motion != l->motion) gone = true;
        // (a fighter's code request that ends with its article (Zelda's Phantom) or after its slot's life: at once)
        bool now = false;
        if (!gone && (l->flags & FL_ART_LIFE)) {
            bool any = false;
            for (s32 k = 0; k < w->nentities && !any; k++)
                any = w->entities[k].kind == SM_KIND_ARTICLE && world_entity((World *)(uintptr_t)w, w->entities[k].link.owner) == e;
            if (any) l->art_seen = true;
            else if (l->art_seen) gone = now = true;
        }
        if (!gone && (l->flags & FL_TIMED) && timed_life(l->id) && (s64)w->tick + v->tick_off >= (s64)l->ev_tick + timed_life(l->id)) gone = now = true;
        if (!gone && (l->flags & FL_TILL_LAND) && e->kind == SM_KIND_FIGHTER) {
            if (e->situation == SM_AIR) l->air_seen = true;
            else if (l->air_seen) gone = true;
        }
        if (!gone && l->ev_tick && emit_life(l->id) && (s64)w->tick + v->tick_off >= (s64)l->ev_tick + emit_life(l->id)) gone = true;
        if (!gone && (l->flags & FL_ART_ON) && e->kind == SM_KIND_FIGHTER && sm4sh_cext(e)->art_on <= 0) gone = now = true;
        if (!gone && l->id == DK_STEAM && e->kind == SM_KIND_FIGHTER && !donkey_charged(e)) gone = true;   // (donkey_derive: the charge spent or lost)
        if (now) {
            if (l->handle) s4ptcl_kill(v->ptcl, l->handle), l->handle = 0;
            model_end(v, l);
            l->fading = true;
            continue;
        }
        // (a status's MSC that ends an effect by its kind: Bayonetta's Bullet Climax end, 0x15C, its circle (its main's own sys 0x21 0x3F0; the
        // game's slot ends 4 ticks on, the fade: the FX sweep's bayonetta sp_n 431 / 435, sp_n_air; claim sm4sh.fx.msc-status-kill)
        if (!gone && e->kind == SM_KIND_FIGHTER && l->id == 0x03380021u) {
            const Sm4shChar *ec = sm4sh_char(w, e);
            if (ec->msc_first > 0 && (s32)sm4sh_cext(e)->status == ec->msc_first + 0xA && !strcmp(ec->base.name, "bayonetta")) gone = true;
        }
        // (the tumble smoke stops emitting once the launch (the damage energy) is slower than 2 a frame; its particles, 24 frames, play out:
        // the game's slots end 19.7 +- 4.4 ticks after that speed, 142 sweep launches; the threshold is fitted, claim sm4sh.fx.flyroll-smoke)
        if (!gone && (l->flags & FL_FLY) && e->kind == SM_KIND_FIGHTER) {
            const f32 *sp = sm4sh_cext(e)->en[S4_KE_DAMAGE].speed;
            if (sp[0] * sp[0] + sp[1] * sp[1] < 4.0F) gone = true;
            // (a new hit stops it the same way: the game detaches the slot on the hit's tick (its owner word loses 0x10000) and the slot
            // ends as the particles run out, Mario's Super Jump Punch 402 .. 431 over the hit at 406; ours emitted on to the slow-down)
            if (sm4sh_cext(e)->stopped) gone = true;
        }
        // (the flyroll aura ends as the launch falls under 3.1 a frame: its model's slot the tick the speed passes 3.04 .. 3.08 in the sweep's
        // Ganondorf and Shulk launches, its particles' a few ticks on; claim sm4sh.fx.flyroll-aura, the threshold fitted)
        if (!gone && (l->flags & FL_FLY_AURA) && e->kind == SM_KIND_FIGHTER) {
            const f32 *sp = sm4sh_cext(e)->en[S4_KE_DAMAGE].speed;
            if (sp[0] * sp[0] + sp[1] * sp[1] < FLYROLL_AURA_END * FLYROLL_AURA_END) gone = true;
        }
        // (a weapon removed kills its attached effects at once: the game's weapon module asks off(0x10000, kill) as it goes, and 715 of
        // the 751 slots of that weapon alive then end on that tick in the FX sweep (Zelda's Din, Ness's PK Thunder, Link's arrow ring);
        // ours faded them; claim sm4sh.fx.weapon-removed-kill)
        if (gone && l->serial && !(l->flags & FL_DETACH_END) && (!e || (e->kind != SM_KIND_FIGHTER && e->kind != SM_KIND_ARTICLE) || e->link.serial + 1 != l->serial)) {
            if (l->handle) s4ptcl_kill(v->ptcl, l->handle), l->handle = 0;
            model_end(v, l);
            l->fading = true;
            continue;
        }
        if (gone) {
            // (the aura's particle set ends 3 ticks after its model: the game's 0x95 slots 3 ticks after their 0x94 in 4 of the sweep's 6
            // single launches, Ganondorf's 7 and 10; ours let the particles play out, 18 .. 24 ticks; claim sm4sh.fx.flyroll-aura)
            if (!l->fading && (l->flags & FL_FLY_AURA)) l->kill_in = FLYROLL_AURA_KILL;
            if (!l->fading) live_fade(v, l);
            l->follow = e && e->kind == SM_KIND_FIGHTER;   // (a fighter's fading effect stays on its joint; a gone article's stays where it was)
            if (!l->follow || !live_used(l)) continue;
        }
        if (fx_frame(v, w, l->ent, l->joint, &base)) {
            // (the Limit gauge keeps the world's axes: its rotation is set to 0 after the request, sys 0x1C selector 0x18, and the game's frame
            // shows it face on whichever way Cloud faces; on joint 0's axes it was edge-on)
            if ((l->flags & FL_GAUGE) || l->world_axes)
                for (u32 r = 0; r < 3; r++)
                    for (u32 k = 0; k < 3; k++) base.m[r][k] = r == k ? 1.0F : 0.0F;
            if ((l->flags & FL_ART_SCALE) && e && sm4sh_is_weapon(e)) {
                const f32 k = sm4sh_cwext(e)->size_mul > 0.0F ? sm4sh_cwext(e)->size_mul : 1.0F;
                for (u32 r = 0; r < 3; r++)
                    for (u32 c = 0; c < 3; c++) base.m[r][c] *= k;
            }
            mat43_mul(&m, &base, &l->local);
            if (l->face_on) face_on_matrix(&m, &l->local);
            live_matrix(v, l, &m);
        }
    }
    shield_step(v, w);
    s4ptcl_step(v->ptcl);
    trail_step(v, w);
    overlay_step(v, w);
    if (v->nsfx) {
        u32 n = 0;
        for (u32 i = 0; i < MAX_INST; i++)
            if (v->live[i].handle && v->live[i].stage) n += s4ptcl_stats(v->ptcl, v->live[i].handle).drawing;
        v->stats.stage_drawing = n;
        if (n > v->stats.stage_drawing_peak) v->stats.stage_drawing_peak = n;
    }
    S4PtclStats s = s4ptcl_stats(v->ptcl, 0);
    if (s.particles > v->stats.peak_particles) v->stats.peak_particles = s.particles;
}

static u32 tex_get(void *user, const S4Eft *bank, u32 set, u32 emitter, u32 slot, u32 slice)
{
    Sm4shVfx *v = user;
    u32 key = s4eft_tex_key(bank, set, emitter, slot, slice);
    if (!key || !v->gpu.tex_create) return 0;
    for (u32 i = 0; i < v->ntex; i++)
        if (v->tex[i].bank == bank && v->tex[i].key == key) return v->tex[i].handle;
    if (v->ntex == MAX_TEX) return 0;
    u16 w, h;
    u8 *px = s4eft_tex_rgba(bank, set, emitter, slot, slice, &w, &h, NULL);
    u32 handle = px ? v->gpu.tex_create(v->gpu.user, px, w, h, true) : 0;
    free(px);
    v->tex[v->ntex++] = (TexSlot){ bank, key, handle };
    return handle;
}

static void s4_draw(void *self, const World *w, const VfxView *view, VfxDrawList *dl)
{
    Sm4shVfx *v = self;
    v->eye[0] = view->eye.x, v->eye[1] = view->eye.y, v->eye[2] = view->eye.z, v->has_eye = true;
    trail_draw(v, dl);
    models_draw(v, w, dl);
    s4ptcl_draw(v->ptcl, 0, view, dl, tex_get, v);
}

static void free_data(Sm4shVfx *v)
{
    for (u32 i = 0; i < v->nttex; i++)
        if (v->ttex[i].handle && v->gpu.tex_destroy) v->gpu.tex_destroy(v->gpu.user, v->ttex[i].handle);
    for (u32 i = 0; i < v->ntex; i++)
        if (v->tex[i].handle && v->gpu.tex_destroy) v->gpu.tex_destroy(v->gpu.user, v->tex[i].handle);
    s4ptcl_destroy(v->ptcl);
    for (u32 i = 0; i < v->nmdl; i++) {
        FxModel *m = &v->mdl[i];
        for (u32 k = 0; k < MODEL_POOL; k++)
            if (m->gpu[k] && v->gpu.model_destroy) v->gpu.model_destroy(v->gpu.user, m->gpu[k]);
        if (m->ok) sm4sh_stage_model_free(&m->sm);
        free(m->draw_part);
    }
    free(v->mdl);
    for (u32 i = 0; i < v->nprop; i++) sm4sh_article_motions_free(&v->prop[i].am);
    for (u32 i = 0; i < v->nerig; i++) sm4sh_article_motions_free(&v->erig[i].am);
    for (u32 i = 0; i < v->nsfx; i++) sm4sh_stage_joint_free(v->sfx[i].joint);
    free(v->sfx);
    free(v->sloc_bytes);
    s4eft_close(v->sbank.eft), free(v->sbank.efc_bytes);
    for (u32 i = 0; i < v->nbanks; i++) s4eft_close(v->bank[i].eft), free(v->bank[i].efc_bytes);
    for (u32 i = 0; i < v->nsf; i++) {
        ScriptFile *s = &v->sf[i];
        for (u32 k = 0; k < s->nscripts && s->script; k++)
            if (s->script[k]) sm4sh_script_free(s->script[k]);
        free(s->hash), free(s->script), free(s->tried), free(s->bytes);
    }
    free(v->common_script_bytes);
    free(v->hist);
    free(v->pup.bone);
    vfx_dl_free(&v->scratch);
    free(v);
}

static void s4_destroy(void *self) { free_data(self); }

static u32 s4_live(void *self)
{
    Sm4shVfx *v = self;
    u32 n = s4ptcl_stats(v->ptcl, 0).sets;
    for (u32 i = 0; i < MAX_INST; i++) n += v->live[i].model && !v->live[i].handle;   // (a model alone)
    return n;
}

Sm4shVfx *sm4sh_vfx_create(const Sm4shVfxSetup *st, const VfxGpu *gpu)
{
    struct Sm4shFs *fs = sm4sh_loader_fs();
    if (!fs) return NULL;
    Sm4shVfx *v = calloc(1, sizeof *v);
    v->fs = fs;
    v->bank_kind = -1;
    if (st) v->cpu_ports = st->cpu_ports;
    for (u32 p = 0; st && p < 8; p++) v->costume[p] = (s8)(st->port_costume[p] >= 0 && st->port_costume[p] < 16 ? st->port_costume[p] : 0);
    if (gpu) v->gpu = *gpu;
    v->ptcl = s4ptcl_create();
    v->hist = calloc(HIST, sizeof *v->hist);
    if (!bank_load(v, "")) {
        free_data(v);
        return NULL;
    }
    u32 n = 0;
    v->common_script_bytes = sm4sh_fs_read(fs, "fighter/common/script/animcmd/effect.bin", &n);
    v->have_common_script = v->common_script_bytes && sm4sh_acmd_open(v->common_script_bytes, n, &v->common_script);
    if (st && st->stage && st->stage[0]) stage_load(v, st->stage);
    for (u32 i = 0; st && i < st->nfighters; i++) {
        char path[112];
        if (!st->fighters[i]) continue;
        bank_load(v, st->fighters[i]);
        snprintf(path, sizeof path, "fighter/%s/script/animcmd/body/effect.bin", st->fighters[i]);
        script_file(v, path);
    }
    static const char *const kJump[4] = { "jumpf", "jumpb", "jumpfmini", "jumpbmini" }, *const kAerial[2] = { "jumpaerialf", "jumpaerialb" };
    for (u32 i = 0; i < 4; i++) v->h_jump[i] = sm4sh_crc32_lower(kJump[i]);
    for (u32 i = 0; i < 2; i++) v->h_jump_aerial[i] = sm4sh_crc32_lower(kAerial[i]);
    v->h_catch = sm4sh_crc32_lower("effect_catch");
    return v;
}

// The curves, read on first use: kind k's x and y per frame (kinds 1 .. 7: s_loop, s at half, s, m, l, xl, pow_block, as Ultimate's
// CAMERA_QUAKE_KIND_* order S_HALF 2, S 3; Smash 4's scripts ask 3 .. 6: the Jet Hammer's small 3, the forward smashes' 4, the Super Dedede
// Jump's landing 5, Cloud's Final Smash 6). Tier 4: the camera module's code is not read.
static void quake_load(Sm4shVfx *v)
{
    S4Quake *q = &v->quake;
    q->tried = true;
    static const char *const kName[S4_QUAKE_KINDS] = { NULL, "s_loop", "s", "s", "m", "l", "xl", "pow_block" };
    for (u32 k = 1; k < S4_QUAKE_KINDS; k++) {
        char p[128], bone[48];
        u32 vn = 0, on = 0;
        snprintf(p, sizeof p, "motion/camera/quake_camera/%s/camera_motion.vbn", kName[k]);
        u8 *vb = sm4sh_fs_read(v->fs, p, &vn);
        snprintf(p, sizeof p, "motion/camera/quake_camera/%s/camera_motion.omo", kName[k]);
        u8 *ob = sm4sh_fs_read(v->fs, p, &on);
        Sm4shSkeleton sk;
        memset(&sk, 0, sizeof sk);
        if (vb && ob && sm4sh_skeleton_load(vb, vn, &sk)) {
            snprintf(bone, sizeof bone, "camera_%s", kName[k]);
            const s32 j = sm4sh_skeleton_find(&sk, bone);
            Sm4shClipInfo ci;
            memset(&ci, 0, sizeof ci);
            const Clip *cl = j >= 0 ? sm4sh_clip_load(ob, on, &sk, bone, false, &ci) : NULL;
            if (cl) {
                const AnimTrack *tx = anim_find_track(cl, (u16)j, SM_CH_TRA_X), *ty = anim_find_track(cl, (u16)j, SM_CH_TRA_Y);
                q->nfr[k] = ci.frames < S4_QUAKE_FRAMES ? ci.frames : S4_QUAKE_FRAMES;
                const f32 half = k == 2 ? 0.5F : 1.0F;
                for (u32 f = 0; f < q->nfr[k]; f++)
                    q->xy[k][f][0] = (tx ? anim_track_eval(tx, (f32)f) : 0.0F) * half, q->xy[k][f][1] = (ty ? anim_track_eval(ty, (f32)f) : 0.0F) * half;
                sm4sh_clip_free(cl);
            }
            sm4sh_skeleton_free(&sk);
        }
        free(vb), free(ob);
    }
}

// The camera's offset now (VfxGame.camera_shake), world units: the curve x the distance x S4_QUAKE_K, fitted to the game's camera in Cemu's
// draw log of gfx_s4_quake_dedede (the forward smash's m at distance 171, the Jet Hammer's s at 164, the landing's l at 299: 0.035 .. 0.07
// a curve unit, growing with the distance). The eye and the interest move together (main.c). SM_S4_NOQUAKE=1: none.
#define S4_QUAKE_K 0.00022F
static bool s4_camera_shake(void *self, const World *w, f32 dist_ref, f32 out[2])
{
    Sm4shVfx *v = self;
    S4Quake *q = &v->quake;
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_S4_NOQUAKE") ? 1 : 0;
    if (off || !q->kind || !w) return false;
    if (!q->tried) quake_load(v);
    const s64 age = (s64)w->tick + v->tick_off - q->tick;
    const u32 n = q->nfr[q->kind];
    if (age < 0 || !n) return false;
    u32 f = (u32)age;
    if (q->kind == 1) f %= n;   // (s_loop: until another replaces it; no script asks it)
    else if (f >= n) {
        q->kind = 0;
        return false;
    }
    const f32 k = (dist_ref > 1.0F ? dist_ref : 170.0F) * S4_QUAKE_K;
    out[0] = q->xy[q->kind][f][0] * k, out[1] = q->xy[q->kind][f][1] * k;
    static int log_on = -1;   // research aid: S4_QUAKE_LOG=1 prints the offsets
    if (log_on < 0) log_on = getenv("S4_QUAKE_LOG") != NULL;
    if (log_on) fprintf(stderr, "s4quake tick %u kind %u frame %u dist %.1f -> %.3f %.3f\n", (unsigned)w->tick, q->kind, f, dist_ref, out[0], out[1]);
    return true;
}

VfxGame sm4sh_vfx_game(Sm4shVfx *v)
{
    VfxGame g;
    memset(&g, 0, sizeof g);
    g.self = v, g.want = s4_want, g.same = s4_same, g.spawn = s4_spawn, g.cancel = s4_cancel, g.step = s4_step, g.draw = s4_draw;
    g.overlay = s4_overlay;
    g.destroy = s4_destroy, g.live = s4_live;
    g.camera_shake = s4_camera_shake;
    return g;
}

Sm4shVfxStats sm4sh_vfx_stats(const Sm4shVfx *v)
{
    Sm4shVfxStats s = v->stats;
    s.live = s4ptcl_stats(v->ptcl, 0).sets;
    s.stage_sets = v->nsfx;
    return s;
}

// The hit set's frame (claim sm4sh.fx.hit-dir, traced): the game lays a hit's set with its z axis along the hitbox's angle, on the side the
// attacker faces: rotation (0, pi/2 lr, a lr) for facing lr and angle a (361, Sakurai's, as 0). The draw log of Mario's forward smash
// (hits_smash_100, angle 361, facing right) shows PtcCommonHitNormal's emitters with z along +x and y up: (0, pi/2, 0). Ultimate's sub_3fc9b0
// (ult_hitdir.h) is the same rule; its attack-reference-joint form (swords) is not read for Smash 4 (Marth's forward smash logs a tilted
// frame, divergence sm4sh.fx.hit-dir-joint).
bool sm4sh_vfx_hit_rot(const World *w, const HitEvent *he, const Entity *atk, const Entity *vic, Vec3 contact, Vec2 launch, f32 out[3])
{
    (void)w, (void)vic, (void)contact, (void)launch;
    if (!he || he->hitbox < 0 || he->hitbox >= SM_HITBOXES) return false;
    // (a ghost hit, its weapon gone: the event's angle, the side the launch takes)
    f32 lr = atk ? (atk->posture.facing < 0 ? -1.0F : 1.0F) : launch.x < 0.0F ? -1.0F : 1.0F, a = atk ? (f32)atk->hit.hb[he->hitbox].angle : (f32)he->angle;
    if (a == 361.0F) a = 0.0F;   // (the FX sweep: 366, the autolink angle, is laid as 366 degrees, as is any other angle)
    out[0] = 0.0F, out[1] = lr * 1.5707964F, out[2] = lr * a * 0.017453292F;
    return true;
}

// A hit's native description for the house's HIT event (VfxHouseSetup.native): the hitbox's element, which picks the game's hit sets.
static void hit_native(const Entity *atk, s32 hitbox, u32 out[2])
{
    out[0] = out[1] = 0;
    if (hitbox < 0 || hitbox >= SM_HITBOXES) return;
    out[0] = atk->hit.hb[hitbox].element, out[1] = S4_HIT_NATIVE;
}

// A weapon's hit that despawned it (Mario's Fireball, Samus's shots, Link's arrow): the hitbox it hit with, kept in its HIT event
// (sm4sh_hit.c on_hurt, S4_EV_GHOST_*), so its hit sets play as for a live attacker (the FX sweep's hit-set-ids: the game asks
// them on the victim at the hit's tick, e.g. mario sp_n 411's fire set 0x89)
static bool sm4sh_vfx_hit_ghost(const HitEvent *he, Vec3 *centre, f32 *radius, u32 native[2])
{
    if (!he || he->game[S4_EV_ITEM] <= 0) return false;
    memcpy(&centre->x, &he->game[S4_EV_GHOST_X], 4), memcpy(&centre->y, &he->game[S4_EV_GHOST_Y], 4), memcpy(&centre->z, &he->game[S4_EV_GHOST_Z], 4);
    memcpy(radius, &he->game[S4_EV_GHOST_R], 4);
    if (!(*radius > 0.0F)) return false;
    native[0] = (u32)he->game[S4_EV_GHOST_EL], native[1] = S4_HIT_NATIVE;
    return true;
}

void sm4sh_vfx_house_setup(VfxHouseSetup *hs)
{
    hs->ghost[SM_GAME_SM4SH] = sm4sh_vfx_hit_ghost;
    hs->hit_rot[SM_GAME_SM4SH] = sm4sh_vfx_hit_rot;
    hs->native[SM_GAME_SM4SH] = hit_native;
    // the hit sparks, shield hits and KO blasts are the game's sets, played here; the landing and dash dust come from the
    // fighters' own effect scripts, so the house's are left out
    hs->redirect[SM_GAME_SM4SH] |= VFXH_OWN(VFXH_EV_HIT) | VFXH_OWN(VFXH_EV_SHIELD) | VFXH_OWN(VFXH_EV_KO);
    hs->own[SM_GAME_SM4SH] |= VFXH_OWN(VFXH_EV_LAND) | VFXH_OWN(VFXH_EV_DASH);
    if (!SM_ENV_ONCE("SM_S4_HOUSEBUBBLE")) hs->own[SM_GAME_SM4SH] |= VFXH_OWN_BUBBLE;   // the game's bubble (shield_step); $SM_S4_HOUSEBUBBLE: the stand-in
    hs->no_bubble[SM_GAME_SM4SH] = no_bubble;   // (the stand-in too: a guard's bubble only, shield_bubble)
    hs->dead_state[SM_GAME_SM4SH] = S4ST_DEAD;
}

// --- the puppet (sm4sh_vfx.h) ------------------------------------------------------------------------------------------------
bool sm4sh_vfx_cmd_parse(const u32 *args, u32 nargs, Sm4shVfxCmd *out) { return cmd_parse(args, nargs, out); }

static s16 bone_named(const char (*names)[64], u32 nb, const char *name)
{
    for (u32 b = 0; name && b < nb; b++)
        if (!strcmp(names[b], name)) return (s16)b;
    return -1;
}

// The fighter's model scale (fighter_param.bin's entry for its kind, field SM4SH_FP_SIZE); 1 when it can't be read.
static f32 puppet_size(Sm4shVfx *v)
{
    u32 n = 0;
    u8 *b = sm4sh_fs_read(v->fs, "param/fighter/fighter_param.bin", &n);
    Sm4shParams p;
    f32 sz = 1.0F;
    if (b && sm4sh_params_parse(b, n, &p)) {
        const Sm4shKinds *k = p.ngroups ? sm4sh_kinds_for(p.g[0].count) : NULL;
        for (s32 i = 0; k && i < k->n; i++)
            if (!strcmp(k->names[i], v->pup.fighter)) {
                const Sm4shParamValue *pv = sm4sh_param_at(&p, 0, (u32)i, SM4SH_FP_SIZE);
                if (pv && sm4sh_param_num(pv) > 0.0) sz = (f32)sm4sh_param_num(pv);
            }
        sm4sh_params_free(&p);
    }
    free(b);
    return sz;
}

// The joint numbers onto the puppet's bones: model.jtb's VBN indices (sm4sh_match.c's rule, claim sm4sh.data.joint-numbers), by
// name from costume 0's VBN onto the posed model's bones (a costume's model may order them otherwise).
static void puppet_joints(Sm4shVfx *v, const char (*names)[64], u32 nb)
{
    for (u32 k = 0; k < SM4SH_JOINT_STD; k++) v->pup.jstd[k] = -1;
    v->pup.njextra = 0;
    v->pup.names = names;
    if (!names || !v->pup.fighter[0]) return;
    char path[128];
    u32 jn = 0, vn = 0;
    snprintf(path, sizeof path, "fighter/%s/model/body/c00/model.jtb", v->pup.fighter);
    u8 *jtb = sm4sh_fs_read(v->fs, path, &jn);
    snprintf(path, sizeof path, "fighter/%s/model/body/c00/model.vbn", v->pup.fighter);
    u8 *vbn = sm4sh_fs_read(v->fs, path, &vn);
    Sm4shSkeleton sk;
    memset(&sk, 0, sizeof sk);
    const bool have_sk = vbn && sm4sh_skeleton_load(vbn, vn, &sk);
    if (jtb && jn >= 4 && have_sk) {
        u32 ns = (u32)jtb[0] << 8 | jtb[1], ne = (u32)jtb[2] << 8 | jtb[3];
        for (u32 k = 0; k < ns && 4 + 2 * k + 2 <= jn; k++) {
            u32 vi = (u32)jtb[4 + 2 * k] << 8 | jtb[5 + 2 * k];
            if (k + 1 < SM4SH_JOINT_STD && vi < sk.nbones) v->pup.jstd[k + 1] = bone_named(names, nb, sk.bone[vi].name);
        }
        for (u32 k = 0; k < ne && k < SM4SH_JOINT_EXTRA && 4 + 2 * (ns + k) + 2 <= jn; k++) {
            u32 vi = (u32)jtb[4 + 2 * (ns + k)] << 8 | jtb[5 + 2 * (ns + k)];
            v->pup.jextra[v->pup.njextra++] = vi < sk.nbones ? bone_named(names, nb, sk.bone[vi].name) : -1;
        }
    } else
        for (s32 k = 0; k < SM4SH_JOINT_STD; k++) v->pup.jstd[k] = bone_named(names, nb, sm4sh_joint_name(k));
    if (SM_ENV_ONCE("SM_VICFX_DUMP"))   // (the map, for checks: joint number -> the puppet's bone)
        for (u32 k = 0; k < SM4SH_JOINT_STD + v->pup.njextra; k++) {
            s16 b = k < SM4SH_JOINT_STD ? v->pup.jstd[k] : v->pup.jextra[k - SM4SH_JOINT_STD];
            if (b >= 0) fprintf(stderr, "sm4sh puppet %s: joint %u -> bone %d %s\n", v->pup.fighter, k < SM4SH_JOINT_STD ? k : 1000 + k - SM4SH_JOINT_STD, b, names[b]);
        }
    if (have_sk) sm4sh_skeleton_free(&sk);
    free(vbn), free(jtb);
}

void sm4sh_vfx_puppet(Sm4shVfx *v, const Sm4shVfxPuppet *p)
{
    if (!v || !p) return;
    const bool other = !v->pup.on || strcmp(v->pup.fighter, p->fighter ? p->fighter : "");
    v->pup.on = true;
    if (other) {
        snprintf(v->pup.fighter, sizeof v->pup.fighter, "%s", p->fighter ? p->fighter : "");
        if (v->pup.fighter[0]) bank_load(v, v->pup.fighter);   // (read here, with the joints: a command reads nothing but a trail's textures)
        // ref: sm4sh_skel.c:sm4sh_pose_root, facing right: the model's z along +x, its x along -z, scaled by fighter_param's size
        const f32 sz = puppet_size(v);
        memset(&v->pup.root, 0, sizeof v->pup.root);
        v->pup.root.m[0][2] = -sz, v->pup.root.m[1][1] = sz, v->pup.root.m[2][0] = sz;
    }
    if (p->nbones > v->pup.cap) {
        Mat43 *nb = realloc(v->pup.bone, sizeof *nb * p->nbones);
        if (!nb) return;
        v->pup.bone = nb, v->pup.cap = p->nbones;
    }
    v->pup.nbones = p->bone ? p->nbones : 0;
    for (u32 b = 0; b < v->pup.nbones; b++) mat43_mul(&v->pup.bone[b], &v->pup.root, &p->bone[b]);
    if (other || v->pup.names != (const void *)p->bone_name) puppet_joints(v, p->bone_name, v->pup.nbones);
}

void sm4sh_vfx_puppet_cmd(Sm4shVfx *v, const Sm4shVfxCmd *c)
{
    if (!v || !c || !v->pup.on) return;
    FxInst fi;
    memset(&fi, 0, sizeof fi);
    cmd_event(v->pup.tick, PUPPET_ENT, v->pup.seq++, c, 1, &fi.ev);
    s4_spawn(v, &fi, NULL, 0);
}

void sm4sh_vfx_puppet_change(Sm4shVfx *v)
{
    if (!v) return;
    v->pup.motion++;
    memset(v->ov, 0, sizeof v->ov);
}

void sm4sh_vfx_puppet_reset(Sm4shVfx *v)
{
    if (!v) return;
    s4ptcl_clear(v->ptcl);
    for (u32 i = 0; i < MAX_INST; i++) model_end(v, &v->live[i]);
    memset(v->live, 0, sizeof v->live);
    memset(v->trail, 0, sizeof v->trail);
    memset(v->ov, 0, sizeof v->ov);
    v->pup.motion = 0, v->pup.tick = 0, v->pup.seq = 0;
}

void sm4sh_vfx_puppet_step(Sm4shVfx *v)
{
    if (!v || !v->pup.on) return;
    s4_step(v, NULL);
    v->pup.tick++, v->pup.seq = 0;
}

void sm4sh_vfx_puppet_draw(Sm4shVfx *v, const VfxView *view, VfxDrawList *dl)
{
    if (v && view && dl) s4_draw(v, NULL, view, dl);
}

void sm4sh_vfx_puppet_frame(const Sm4shVfx *v, f32 out[16])
{
    memset(out, 0, sizeof(f32) * 16);
    out[15] = 1.0F;
    for (u32 c = 0; c < 4; c++)
        for (u32 r = 0; r < 3; r++) out[c * 4 + r] = v ? v->pup.root.m[c][r] : (c == r ? 1.0F : 0.0F);
}

bool sm4sh_vfx_puppet_joint(Sm4shVfx *v, s32 joint, f32 out[3])
{
    Mat43 m;
    bool ok = v && puppet_frame(v, joint, false, &m);
    for (u32 k = 0; k < 3; k++) out[k] = ok ? m.m[3][k] : 0.0F;
    return ok;
}

void sm4sh_vfx_set_log(Sm4shVfx *v, void *file) { v->log = file; }
void sm4sh_vfx_set_players(Sm4shVfx *v, u32 cpu_ports) { v->cpu_ports = cpu_ports; }
void sm4sh_vfx_set_sink(Sm4shVfx *v, Sm4shVfxSink fn, void *user) { v->sink = fn, v->sink_user = user; }
void sm4sh_vfx_set_observer(Sm4shVfx *v, Sm4shVfxSink fn, void *user) { v->observe = fn, v->observe_user = user; }

void sm4sh_vfx_sim_event(Sm4shVfx *v, Vfx *vfx, const World *w, const SimEvent *ev)
{
    if (!v || !ev || ev->game != SM_GAME_SM4SH) return;
    if (ev->kind == S4VFX_EV_CODE && (ev->args[0] == S4CODE_PLACE || ev->args[0] == S4CODE_FOLLOW) && (v->sink || v->observe)) {
        const char *set = "", *model = "";
        Bank *b = bank_of(v, w, ev->entity, ev->args[1]);
        if (b) {
            Sm4shEfcEntry en = sm4sh_efc_entry(&b->efc, ev->args[1] & 0xFFFF);
            if (en.set >= 0) set = s4eft_set_name(b->eft, (u32)en.set);
            if (en.model) model = en.model;
        }
        if (v->sink) {
            v->sink(v->sink_user, ev, set, model);
            return;
        }
        v->observe(v->observe_user, ev, set, model);
    }
    if (vfx) vfx_event(vfx, ev);
}

u32 sm4sh_vfx_live(Sm4shVfx *v, const World *w, const VfxView *view, Sm4shVfxLive *out, u32 max)
{
    u32 n = 0;
    for (u32 i = 0; i < MAX_INST && n < max; i++) {
        const FxLive *l = &v->live[i];
        bool ptcl = l->handle && s4ptcl_alive(v->ptcl, l->handle);
        if (!ptcl && !l->model) continue;
        Sm4shVfxLive *o = &out[n++];
        memset(o, 0, sizeof *o);
        o->ent = l->ent, o->joint = l->joint, o->id = l->id, o->flags = l->flags;
        o->ev_tick = l->ev_tick, o->ev_seq = l->ev_seq, o->ev_kind = l->ev_kind;
        o->follow = l->follow, o->fading = l->fading, o->stage = l->stage != 0;
        o->joint_ok = true;
        if (w && l->ent >= 0 && l->ent < w->nentities && w->entities[l->ent].kind == SM_KIND_FIGHTER && l->ev_kind == S4VFX_EV_EFFECT) {
            const Sm4shChar *c = sm4sh_char(w, &w->entities[l->ent]);
            Mat43 pj;
            o->joint_ok = l->joint == 0 || (c && sm4sh_joint_bone(c, joint_alias(l->joint)) >= 0) ||
                          (l->joint >= 2000 && l->joint < 2000 + PROP_JOINTS && prop_joint(v, w, l->ent, l->joint - 2000, false, &pj));
        }
        if (ptcl) {
            S4PtclStats st = s4ptcl_stats(v->ptcl, l->handle);
            o->particles = st.particles, o->drawing = st.drawing;
            memcpy(o->origin, st.origin, sizeof o->origin), memcpy(o->lo, st.lo, sizeof o->lo), memcpy(o->hi, st.hi, sizeof o->hi);
        } else {
            for (u32 k = 0; k < 3; k++) o->origin[k] = l->mtx.m[3][k], o->lo[k] = 1.0F, o->hi[k] = -1.0F;
        }
        o->model = l->model != 0;
        if (view) {
            VfxDrawList *dl = &v->scratch;
            dl->nv = dl->nop = dl->nparts = dl->npal = dl->quads = dl->models = 0;
            if (ptcl) s4ptcl_draw(v->ptcl, l->handle, view, dl, NULL, NULL);
            if (l->model) {   // the model's shown parts' vertices where its pose puts them (as triangles in the list: only counted)
                static Mat43 pal[256];
                static u32 parts[256];
                const RmModel *rm = &v->mdl[l->model - 1].sm.rm;
                u32 npal = 0, np = model_pose(v, l, NULL, pal, 256, &npal, parts);
                for (u32 q = 0; q < np; q++) {
                    if (parts[q] >= rm->np) continue;
                    const RmPart *rp = &rm->p[parts[q]];
                    for (u32 d = rp->first_draw; d < rp->first_draw + rp->ndraws && d < rm->nd; d++) {
                        const u32 n3 = rm->d[d].count - rm->d[d].count % 3;
                        if (!n3) continue;
                        VfxVert *out = vfx_dl_tris(dl, &(VfxState){ 0 }, n3);
                        for (u32 k = 0; k < n3; k++) {
                            const RmVertex *rv = &rm->v[rm->d[d].first + k];
                            Vec3 p = mat43_apply(rv->bone < npal ? &pal[rv->bone] : &l->mtx, v3(rv->pos[0], rv->pos[1], rv->pos[2]));
                            memset(&out[k], 0, sizeof out[k]);
                            out[k].pos[0] = p.x, out[k].pos[1] = p.y, out[k].pos[2] = p.z;
                        }
                    }
                }
            }
            o->verts = dl->nv;
            for (u32 k = 0; k < dl->nv; k++) {   // inside the view: the clip position within w on x, y and in front
                const f32 *p = dl->v[k].pos, *M = view->view_proj;
                f32 cx = M[0] * p[0] + M[4] * p[1] + M[8] * p[2] + M[12], cy = M[1] * p[0] + M[5] * p[1] + M[9] * p[2] + M[13];
                f32 cw = M[3] * p[0] + M[7] * p[1] + M[11] * p[2] + M[15];
                if (cw > 0.0F && cx >= -cw && cx <= cw && cy >= -cw && cy <= cw) o->verts_in++;
            }
        }
    }
    return n;
}

// --- one bank replayed -------------------------------------------------------------------------------------------------------
struct Sm4shFxReplay {
    S4Eft *eft;
    S4Ptcl *ptcl;
    VfxGpu gpu;
    TexSlot tex[256];
    u32 ntex;
    u32 set, frame, handle;   // what the system holds now (handle 0: nothing)
    bool have;
};

Sm4shFxReplay *sm4sh_fx_replay_open(struct Sm4shFs *fs, const char *ptcl_path, const VfxGpu *gpu)
{
    u32 n = 0;
    u8 *d = fs ? sm4sh_fs_read(fs, ptcl_path, &n) : NULL;
    S4Eft *eft = d ? s4eft_open(d, n) : NULL;
    if (!eft) return NULL;
    Sm4shFxReplay *r = calloc(1, sizeof *r);
    r->eft = eft, r->ptcl = s4ptcl_create();
    if (gpu) r->gpu = *gpu;
    return r;
}

void sm4sh_fx_replay_close(Sm4shFxReplay *r)
{
    if (!r) return;
    for (u32 i = 0; i < r->ntex; i++)
        if (r->tex[i].handle && r->gpu.tex_destroy) r->gpu.tex_destroy(r->gpu.user, r->tex[i].handle);
    s4ptcl_destroy(r->ptcl);
    s4eft_close(r->eft);
    free(r);
}

const S4Eft *sm4sh_fx_replay_bank(const Sm4shFxReplay *r) { return r->eft; }

// Bring the system to `frame` frames of `set` (restarting when the set changed or the frame lies behind).
static void replay_seek(Sm4shFxReplay *r, u32 set, u32 frame)
{
    if (!r->have || r->set != set || frame < r->frame) {
        s4ptcl_clear(r->ptcl);
        Mat43 m;
        mat_identity(&m);
        r->handle = s4ptcl_spawn(r->ptcl, r->eft, set, &m, 0x5EED0000u + set);
        r->set = set, r->frame = 0, r->have = true;
    }
    while (r->frame < frame && s4ptcl_alive(r->ptcl, r->handle)) s4ptcl_step(r->ptcl), r->frame++;
    r->frame = frame;
}

u32 sm4sh_fx_replay_length(Sm4shFxReplay *r, u32 set, u32 cap, u32 *peak, u32 *peak_frame)
{
    r->have = false;
    replay_seek(r, set, 0);
    u32 f = 0, pk = 0, pf = 0;
    while (f < cap && s4ptcl_alive(r->ptcl, r->handle)) {
        s4ptcl_step(r->ptcl);
        f++;
        u32 n = s4ptcl_stats(r->ptcl, 0).particles;
        if (n > pk) pk = n, pf = f;
    }
    r->have = false;
    if (peak) *peak = pk;
    if (peak_frame) *peak_frame = pf;
    return f;
}

static u32 replay_tex(void *user, const S4Eft *bank, u32 set, u32 emitter, u32 slot, u32 slice)
{
    Sm4shFxReplay *r = user;
    u32 key = s4eft_tex_key(bank, set, emitter, slot, slice);
    if (!key || !r->gpu.tex_create) return 0;
    for (u32 i = 0; i < r->ntex; i++)
        if (r->tex[i].key == key) return r->tex[i].handle;
    if (r->ntex == 256) return 0;
    u16 w, h;
    u8 *px = s4eft_tex_rgba(bank, set, emitter, slot, slice, &w, &h, NULL);
    u32 handle = px ? r->gpu.tex_create(r->gpu.user, px, w, h, true) : 0;
    free(px);
    r->tex[r->ntex++] = (TexSlot){ bank, key, handle };
    return handle;
}

u32 sm4sh_fx_replay_draw(Sm4shFxReplay *r, u32 set, u32 frame, const f32 *model, const VfxView *view, VfxDrawList *dl)
{
    if (set >= s4eft_nsets(r->eft)) return 0;
    replay_seek(r, set, frame);
    u32 nv0 = dl->nv;
    s4ptcl_draw(r->ptcl, 0, view, dl, replay_tex, r);
    if (model)
        for (u32 i = nv0; i < dl->nv; i++) {
            f32 *p = dl->v[i].pos, x = p[0], y = p[1], z = p[2];
            for (u32 k = 0; k < 3; k++) p[k] = model[k] * x + model[4 + k] * y + model[8 + k] * z + model[12 + k];
        }
    return s4ptcl_stats(r->ptcl, 0).particles;
}

