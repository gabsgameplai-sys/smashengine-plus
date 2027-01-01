// sm4sh_game.h — the Super Smash Bros. for Wii U (1.1.7) game module: match preload, the movement
// statuses, kinetic energies, input, ground collision and trace export (ARCHITECTURE §1, §4).
//
// There is no decomp. The behaviour comes from three places:
//   - data (tier 3, through the importer: sm4sh_fs, sm4sh_param, sm4sh_motion, sm4sh_anim,
//     sm4sh_script, sm4sh_stage): fighter_param.bin / fighter_param_common.bin (positional:
//     fields are named by index, SM4SH_FP_* / SM4SH_CP_*), motion.mtable and the vl motion table,
//     the .omo animations (root motion from TransN), the ACMD game scripts, End_f_00.lvd;
//   - the status logic, which Smash 4 keeps as MSC bytecode in every fighter's
//     script/msc/<name>.mscsb (the common statuses compiled into each file). tools/sm4sh_msc.py
//     disassembles it; the statuses here were read from it and are cited `// ref: msc
//     script_N` (Mario's 1.1.7 file; claim sm4sh.msc.format). The MSC is Ultimate's
//     lua2cpp_common in an older form: the same functions (calc_walk_speed, the ground groups,
//     the command-flag checks), so engine/games/ultimate is the pattern for what the MSC's
//     native calls (sys N) do;
//   - native code in cross_f.rpx (the kinetic energies, ControlModule, GroundModule), which has
//     no symbols: its behaviour is fitted to the Cemu probe's traces (probes/cemu,
//     tests/sm4sh), each fit a claim in research/sm4sh/claims.toml.
//
// A tick, as the game orders a fighter's work (the probe's records; sm4sh_game.c):
//   act:     controller update; the status's exec (walk/run speed and rate, jump squat -> jump);
//            the motion advances and its game script runs
//   move:    the kinetic energies update; the position moves by their sum
//   collide: ground correction; then the status's main runs its transition checks; a status
//            change sets the new status up (motion, kinetic type, energies) at once
// Record t of a probe trace is the state after tick t's step on tick t's input (the probe logs
// at the start of the next tick; claim sm4sh.probe.tick-timing).
#pragma once
#include <stdio.h>
#include "sm4sh_script.h"
#include "sm_sim.h"
#include "sm_slow.h"

extern const GameModule kSm4shGame;

// --- trigonometry without libm (sm4sh_math.c) ---
#define SM4SH_THROWN_N 9   // a thrower's Thrown{F,B,Hi,Lw}, ThrownF{F,B,Hi,Lw}, ThrownZitabata (Sm4shChar.thrown)
#define SM4SH_CAPT_N 12    // the specials' capture motions a grabber poses the fighter it holds with (sm4sh_inhale.c kCaptMotion)
#define SM4SH_THROWN_ALL (SM4SH_THROWN_N + SM4SH_CAPT_N)
#define SM4SH_PI 3.14159265358979323846F
#define S4PIK_HIST 32      // Olimar's place and class kept for his Pikmin line, ticks (sm4sh_pikmin.c)
#define S4PIK_TRAIL 8      // a Pikmin's own places kept for the one behind it, ticks
void sm4sh_sincos(f32 rad, f32 *s, f32 *c);
f32 sm4sh_atan2(f32 y, f32 x);

// --- match setup (sm4sh_match.c) ---------------------------------------------------------------------
// Open the game image (a .wua with the 1.1.7 update, or a folder of titles) for the loaders.
int sm4sh_open(const char *img, char *err, size_t errlen);
// The open image's resource archive (sm4sh_fs.h), NULL before sm4sh_open: the render-side importer
// (sm4sh_model.h) reads models and art through it. Loader state, never sim state.
struct Sm4shFs *sm4sh_loader_fs(void);
// The open image itself (sm4sh_disc.h: files outside the archive, the songs of content/sound/bgm), NULL
// before sm4sh_open. Loader state, never sim state.
struct Sm4shDisc *sm4sh_loader_disc(void);
// The open image's identity for the import cache (sm_cache.h: its fingerprint), 0 before sm4sh_open.
u64 sm4sh_source(void);
int sm4sh_match_begin(MatchAssets *a, char *err, size_t errlen);
s32 sm4sh_match_add_char(MatchAssets *a, const char *name);   // CharId, or -1
// A stage by its folder under stage/melee ("End_f": Final Destination) or the probe's name ("end").
int sm4sh_match_set_stage(MatchAssets *a, const char *name, char *err, size_t errlen);
void sm4sh_match_end(MatchAssets *a);
// The models of a fighter's entrance weapons ("dokan" for Mario: fighter/<f>/model/<weapon>), up to `max` of them into `out`; the count. The loading
// screen waits for them with the fighters (a prop requested at its first drawn frame is missing for a whole entrance on a slow load).
u32 sm4sh_entry_weapon_models(const char *fighter, const char **out, u32 max);

// --- characters -------------------------------------------------------------------------------------
typedef struct Sm4shMotionDef {
    ClipId clip;              // 0 = no animation
    f32 end;                  // the motion's end frame (the .omo's frame count - 1)
    f32 end_fixed;            // > 0: the end frame the game reports for it whatever its animation (Mega Man's Attack11 motions, claim sm4sh.rockman.motion-ends)
    u8 loops;                 // vl flag byte 0 == 0
    u8 blend;                 // vl byte 1 (blend frames; not simulated)
    u8 cancel_frame;          // vl byte 2
    u8 xlu_start, xlu_end;    // vl bytes 3, 4: the intangibility window (claim sm4sh.fmt.vl-motion)
    u8 art_start;             // the article script's start: 0 on the motion's clock, else the motion frame it starts at (own clock)
    u8 _pad[2];
    f32 trans_end[3];         // TransN's translation at the end frame (less at frame 0)
    u8 root_moves;            // TransN translates somewhere in the motion (root motion)
    u8 no_move;               // the executable's motion table clears the move bit: the motion energy doesn't apply TransN (sm4sh_exe.h)
    u8 _pad2[2];
    ScriptId game;            // the motion's ACMD game script, 0 = none
    ScriptId expr;            // its expression script (the legs' IK switches), 0 = none
    u32 hash;                 // motion.mtable's hash of its name (CRC-32 of the lowercase name)
    ScriptId sound;           // its sound script (sm4sh_sound.h: emits only), 0 = none
    ScriptId art;             // the article's game script it stands in for (Olimar's Pikmin: sm4sh.pikmin.stub), 0 = none
    ScriptId art_c[4];        // the same script of the yellow, blue, white and purple Pikmin (the red one's is `art`): the lead's colour picks (claim sm4sh.pikmin.colours)
    ScriptId art_sound;       // a prop article's sound script for this motion, run on the article thread (Bowser Jr.'s kart: claim sm4sh.koopajr.kart-sound), 0 = none
} Sm4shMotionDef;
#define SM4SH_ART_THREAD 3    // Entity.scripts[3]: that script (hitboxes and grab / throw commands only)

// A hurtbox (fighter_param_vl group 4 row: offset a xyz, offset b xyz, radius, joint number, zone,
// part, 0, 2; claim sm4sh.hit.hurtbox-data).
typedef struct Sm4shHurtDef {
    s16 bone;                 // skeleton index (-1 = missing)
    s16 joint;                // the game's joint number (the probe's `bone`)
    Vec3 a, b;                // the capsule's ends in the bone's space
    f32 radius;
    u8 kind, height;          // row values 8 and 9 (the probe's hurtbox +0x24 is `height`: 0 legs, 1 body,
                              // 2 head; the damage motion's Lw / N / Hi)
    u8 _pad[2];
} Sm4shHurtDef;

// A leg's two-bone IK chain (model.ik "CRIK"; claim sm4sh.anim.leg-ik).
#define SM4SH_IK_SUB 24
typedef struct Sm4shLegIk {
    s16 joint[3];             // thigh, knee, ankle skeleton indices; [0] -1: none
    u8 nsub[2];               // joints the thigh's / the knee's turn moves (the joint and its descendants)
    f32 weight[2];            // the thigh's and the knee's weight
    s16 sub[2][SM4SH_IK_SUB];
} Sm4shLegIk;

// A fighter_param_vl group (claim sm4sh.fmt.param): count rows of `per` values, each as an f32 (ints
// converted exactly) with whether it was an int.
#define SM4SH_COPY_KINDS 72   // (the fighter kinds of the newest build's table, 65, and room)

typedef struct Sm4shVlGroup {
    s32 count;
    u32 per;
    f32 *v;
    u8 *isint;
} Sm4shVlGroup;

struct Sm4shMscFile;
struct Sm4shWeaponDef;

#define SM4SH_JOINT_STD 32    // standard joint numbers 1..31 (model.jtb; claim sm4sh.data.joint-numbers)
#define SM4SH_JOINT_EXTRA 128// the fighter's own joints 1000.. (model.jtb)
#define SM4SH_TETH_FRAMES 40  // the article-joint tether head's frames per grab motion (the boxes are out to frame 24)

typedef struct Sm4shChar {
    CharData base;            // base.kind = fighter kind (fighter_param.bin entry)
    u32 nfp, ncp;
    u32 tune_owner;           // the lab's owner of this fighter's parameters: its kind in the 1.1.7 table by name (sm4sh_tune.c)
    f32 *fp;                  // this fighter's fighter_param.bin entry, by field
    f32 *cp;                  // fighter_param_common.bin, by field
    u32 nmotions;
    Sm4shMotionDef *motions;  // by motion kind (motion.mtable index)
    s16 trans;                // skeleton index of TransN (root motion), -1 if none
    s16 neck;                 // the wide rule's neck joint (sm_wide.h; NeckN, else the rest pose's shape), -1 none: derived from the image, not serialized
    s16 spin_joint;           // R.O.B.'s Waist6N, which Arm Rotor's spin turns (sm4sh_skel.c robot_rotor_pose), -1 none: derived from the image, not serialized
    u8 njostle;               // the jostle box's nodes (fighter_param_vl group 3)
    u8 flip;                  // stance mirroring: the model is mirrored facing left (claim sm4sh.anim.flip)
    s16 jostle_node[8];       // skeleton index (-1 = missing)
    f32 jostle_off[8][3];     // offset in the node's space
    // The ledge catch box (fighter_param_vl group 6 row 0: x, y, width, height from the feet, x forward;
    // claim sm4sh.cliff.catch-box); [4..7] row 1, whose width is the reach behind (claim sm4sh.cliff.catch-back)
    f32 cliff_box[8];
    // The idle motions Wait's loop picks from (fighter_param_vl group 1: rows {motion kind, weight} to -1; Mario 0 70 / 1 15 /
    // 2 15, Fox 0 50 / 1 25 / 2 25; claim sm4sh.rng.wait-motion)
    u8 nwait;
    s8 wait_kind[6];
    u8 wait_weight[6];
    Skeleton skel;
    // hits
    u8 nhurt, njoint_extra;
    s16 throw_node;           // skeleton index of ThrowN (the grab's hold point), -1 if none
    Sm4shHurtDef hurt[SM_HURTBOXES];
    s16 joint_std[SM4SH_JOINT_STD];      // standard joint number -> skeleton index (-1 = none)
    s16 joint_extra[SM4SH_JOINT_EXTRA];  // joint 1000 + k -> skeleton index
    Sm4shLegIk leg_ik[2];     // left (slope bit 2), right (bit 4)
    // Thrown motions come from the thrower (claim sm4sh.hit.thrown-anim): this fighter's skeleton and its
    // own Thrown{F,B,Hi,Lw} animations are kept until the match's characters are all in, then each
    // thrower's four are built onto each fighter (thrown[thrower CharId][k]). Past the four, the cargo carry's (the held
    // fighter's ShoulderedDonkey throws 0x99 .. 0x9C and ShoulderedDonkey 0x96, from the thrower's ThrownFF .. ThrownFLw and
    // ThrownZitabata: Donkey Kong's, claim sm4sh.donkey.cargo-anims); sm4sh_thrown_slot maps a motion kind to its slot. Past those, the
    // specials' capture motions (CatchedGanon ...: the grabber's own capture animations, sm4sh_inhale.c kCaptMotion, claim sm4sh.grab.capture-anim).
    struct Sm4shSkeleton *skel4;
    u8 *thrown_omo[SM4SH_THROWN_ALL];
    u32 thrown_size[SM4SH_THROWN_ALL];
    u32 nthrown;
    Sm4shMotionDef (*thrown)[SM4SH_THROWN_ALL];
    // The MSC (sm4sh_msc.h): the fighter's own status file, run for its specials (statuses from msc_first,
    // SpecialN, on; the specials enabled in msc_specials, bit k = special k: 0 N, 1 S, 2 Hi, 3 Lw), and what
    // its natives read: the vl groups (the specials' parameters from group msc_param_group + k, a row per
    // custom variant), the status a reflect puts the reflector in. Its weapons (sm4sh_weapon.h).
    struct Sm4shMscFile *msc;
    u8 *msc_bytes;                // the .mscsb as read (streamed with the assets; the file is rebuilt from it)
    u32 msc_size;
    s32 msc_first;
    u32 msc_specials;             // bits 4..7: the special runs approximately (SM4SH_MSC_APPROX; sm4sh_msc_approx)
    s32 msc_own_lo, msc_own_hi;   // statuses the MSC runs besides the specials' (Mega Man's normals 0x159 .. 0x160), 0 0 none
    s32 msc_own_air;              // and one more, a common status whose lines the fighter's file replaces (his air attack 0x34), 0 none
    s32 msc_param_group;
    s32 msc_reflect_hit;          // -1 none
    u32 nvl;
    Sm4shVlGroup *vl;             // [nvl], group 0 (the motions') left empty
    u8 copy_vl[SM4SH_COPY_KINDS]; // Kirby: by copied kind, the vl group (past his own) holding that fighter's neutral special parameters, 0 none
    u32 nweapons;
    struct Sm4shWeaponDef *weapons;
    // A tether whose head is a joint of its article's own animation (Zero Suit Samus's whip, Samus's beam, Lucas's snake: sm4sh_tether.c kTethers' art), its place by
    // the grab motion's frame (Catch, CatchDash, CatchTurn), forward of the fighter and above the feet; derived from the image at load (claim
    // sm4sh.tether.article-head)
    u8 teth_nhead[3];
    f32 teth_head[3][SM4SH_TETH_FRAMES][2];
    u8 duck;                      // Duck Hunt: the resident duck article (sm4sh_weapon.c, claims sm4sh.duckhunt.*)
    u8 pikmin;                    // Olimar: his Pikmin are articles (sm4sh_pikmin.c, claims sm4sh.pikmin.party)
} Sm4shChar;

static inline const Sm4shChar *sm4sh_char(const World *w, const Entity *e) { return (const Sm4shChar *)entity_char(w, e); }

// fighter_param.bin fields (sm4sh_fighters.h SM4SH_FP_*) and fighter_param_common.bin fields the
// rules read. The common fields are named after Ultimate's common.prc keys where the MSC reads them
// in the same place (claims sm4sh.cp.*).
enum {
    SM4SH_CP_PRECEDE = 0,          // 11: the command life (buffer)
    SM4SH_CP_WALK_STICK_X = 1,     // 0.18
    SM4SH_CP_WALK_ACCEL_K = 2,     // 0.5: calc_walk_speed's approach factor
    SM4SH_CP_TURN_STICK_X = 6,     // -0.25
    SM4SH_CP_DASH_STICK_X = 7,     // 0.83
    SM4SH_CP_DASH_FLICK_X = 8,     // 2
    SM4SH_CP_RE_DASH_FRAME = 12,   // 15
    SM4SH_CP_RUN_STICK_X = 14,     // 0.625
    SM4SH_CP_RUN_BRAKE_MUL = 16,   // 1
    SM4SH_CP_SQUAT_STICK_Y = 26,   // -0.66
    SM4SH_CP_JUMP_STICK_Y = 31,    // 0.6625
    SM4SH_CP_JUMP_FLICK_Y = 32,    // 4
    SM4SH_CP_JUMP_NEUTRAL_X = 33,  // 0.125
    SM4SH_CP_JUMP_NEUTRAL_Y = 34,  // 0.3
    SM4SH_CP_DIVE_STICK_Y = 70,    // -0.66
    SM4SH_CP_DIVE_FLICK = 71,      // 4
    SM4SH_CP_LANDING_AIR_ADD = 190,   // 0.35: the aerials' landing lag is the fighter's frames x (1 + this) (claim sm4sh.air.landing-lag-mul)
};

f32 sm4sh_fp(const World *w, const Entity *e, u32 field);
f32 sm4sh_cp(const World *w, const Entity *e, u32 field);

// --- lab mode (sm4sh_tune.c): committed / packed values over the loaded ones ---
enum { SM4SH_MOVE_SLOTS = 16 };   // a hitbox's tunable arguments: damage, angle, kb growth / weight / base, size, x y z, trip, hitlag, sdi, shield damage, x2 y2 z2
void sm4sh_tune_register(void);   // the key spaces for sm_param_commit; idempotent
u32 sm4sh_tune_owner_for(const char *name, s32 kind);   // the owner a fighter's parameters are keyed by
// The accessors' slow paths (a commit or pack exists, or the recorder is on): the value as the sim reads it.
f32 sm4sh_tune_fp(const World *w, const Entity *e, const Sm4shChar *c, u32 field, f32 v);
f32 sm4sh_tune_cp(const World *w, const Entity *e, u32 field, f32 v);
// A value of the fighter's fighter_param_vl group g at flat index (row * per + column), 0 outside the group. `e` is whose read it is (the
// lab's context; may be NULL), `ch` the character whose groups they are (a weapon reads its owner's).
f32 sm4sh_vl(const World *w, const Entity *e, const Sm4shChar *ch, u32 g, u32 flat);
// The distance between two rows of the fighter's vl group g (its per, but where the game's rows are shorter than the file's even split:
// sm4sh_tune.c kVlStride).
u32 sm4sh_vl_stride(const Sm4shChar *ch, u32 g);
// A hitbox / throw command's argument: `marker` is the command's source position the translator left in its branch-target word
// (SM4SH_NO_TARGET: none, the value is `base`), `slot` which argument.
f32 sm4sh_move_arg(const World *w, const Entity *e, u32 marker, u32 slot, f32 base);
void sm4sh_lab_status(const World *w, const Entity *e, s32 status);   // a fighter entered a status (the recorder's action list)
const Sm4shMotionDef *sm4sh_motion_def(const World *w, const Entity *e, s32 kind);
bool sm4sh_motion_opens_on_duration(const World *w, const Entity *e, s32 kind);   // its game script's first command is Set_Frame_Duration
s32 sm4sh_thrown_slot(s32 kind);   // a held fighter's motion kind -> its Sm4shChar.thrown slot, -1 none
s32 sm4sh_thrown_kind(s32 slot);
// The specials' capture motions (sm4sh_inhale.c kCaptMotion): slot k's grabber and the animation of its body pac that poses the held
// fighter; the held fighter's motion kind of slot k (-1: none); the slot (SM4SH_THROWN_N + k) of a motion by its mtable hash, -1 if none.
bool sm4sh_capt_anim(u32 k, const char **grabber, const char **anim);
s32 sm4sh_capt_kind(const Sm4shChar *c, u32 k);
s32 sm4sh_capt_slot(u32 hash);
bool sm4sh_capt_loops(u32 k);
// The motion kind has an animation (a motion without one holds the pose it started from: sm4sh_pose_local).
bool sm4sh_motion_animated(const World *w, const Entity *e, s32 kind);

// Motion kinds (motion.mtable indices; the same for every fighter, claim sm4sh.fmt.mtable).
enum {
    S4M_WAIT1 = 0x00, S4M_WAIT2 = 0x01, S4M_WAIT3 = 0x02, S4M_WAIT_ITEM = 0x05, S4M_WALK_SLOW = 0x0A, S4M_WALK_MIDDLE = 0x0B,
    S4M_WALK_FAST = 0x0C, S4M_TURN = 0x10, S4M_DASH = 0x11, S4M_RUN = 0x12, S4M_RUN_BRAKE = 0x13, S4M_RUN_BRAKE_R = 0x14,
    S4M_RUN_BRAKE_L = 0x15, S4M_TURN_RUN = 0x16, S4M_JUMP_SQUAT = 0x18, S4M_JUMP_F = 0x19,
    S4M_JUMP_F_MINI = 0x1A, S4M_JUMP_B = 0x1B, S4M_JUMP_B_MINI = 0x1C, S4M_JUMP_AERIAL_F = 0x1D,
    S4M_JUMP_AERIAL_B = 0x1E, S4M_FALL = 0x24, S4M_FALL_AERIAL = 0x27, S4M_FALL_SPECIAL = 0x2A, S4M_LANDING_FALL_SPECIAL = 0x2D, S4M_WALK_FALL_R = 0x2F,
    S4M_WALK_FALL_L = 0x30, S4M_RUN_FALL_R = 0x31, S4M_RUN_FALL_L = 0x32, S4M_SQUAT = 0x33,
    S4M_SQUAT_WAIT = 0x34, S4M_SQUAT_F = 0x37, S4M_SQUAT_B = 0x38, S4M_SQUAT_RV = 0x39, S4M_LANDING_LIGHT = 0x3A, S4M_LANDING_HEAVY = 0x3B,
    S4M_PASS = 0xFB, S4M_OTTOTTO = 0xFC, S4M_OTTOTTO_WAIT = 0xFD, S4M_ENTRY_R = 0x1A5, S4M_ENTRY_L = 0x1A6,
    // the hit aspect's (1.1.7 kinds; the same for every fighter below 525)
    S4M_GUARD_ON = 0x47, S4M_GUARD = 0x48, S4M_GUARD_OFF = 0x49, S4M_GUARD_DAMAGE = 0x4A, S4M_ESCAPE_N = 0x4B,
    S4M_REBOUND = 0x4F, S4M_ATTACK11 = 0x50, S4M_ATTACK12 = 0x51, S4M_ATTACK13 = 0x52, S4M_ATTACK100_START = 0x53, S4M_ATTACK100 = 0x54, S4M_ATTACK_END = 0x55, S4M_ATTACK_S4 = 0x5F, S4M_ATTACK_S4_S2 = 0x60, S4M_ATTACK_S4_HOLD = 0x62, S4M_ATTACK_HI4_HOLD = 0x64, S4M_ATTACK_LW4_HOLD = 0x67, S4M_CATCH = 0x72, S4M_CATCH_WAIT = 0x75,
    S4M_THROW_F = 0x78, S4M_THROW_B = 0x79, S4M_THROW_HI = 0x7A, S4M_THROW_LW = 0x7B, S4M_THROWN_F = 0x7C,
    S4M_THROWN_B = 0x7D, S4M_THROWN_HI = 0x7E, S4M_THROWN_LW = 0x7F, S4M_CAPTURE_PULLED_HI = 0x88, S4M_CAPTURE_PULLED_LW = 0x8B, S4M_CATCH_ATTACK = 0x76, S4M_CATCH_CUT = 0x77, S4M_CAPTURE_CUT = 0x8E, S4M_CATCHED_REFLET = 0xD4, S4M_CAPTURE_JUMP = 0x8F, S4M_CAPTURE_WAIT = 0x89, S4M_CAPTURE_DAMAGE = 0x8A,
    S4M_SHOULDERED = 0x96, S4M_SHOULDERED_THROWN_F = 0x99,   // (the held fighter in the cargo carry: ShoulderedDonkey, its four throws 0x99 .. 0x9C)
    // the rest of the common moveset (frontend play; no trace reaches them: sm4sh_attack.c)
    S4M_ESCAPE_F = 0x4C, S4M_ESCAPE_B = 0x4D, S4M_ESCAPE_AIR = 0x4E, S4M_ATTACK_DASH = 0x56, S4M_ATTACK_S3_HI = 0x57,
    S4M_ATTACK_S3 = 0x58, S4M_ATTACK_S3_LW = 0x5B, S4M_ATTACK_HI3 = 0x5C, S4M_ATTACK_LW3 = 0x5D, S4M_ATTACK_HI4 = 0x63,
    S4M_ATTACK_LW4 = 0x65, S4M_ATTACK_AIR_N = 0x68, S4M_ATTACK_AIR_F = 0x69, S4M_ATTACK_AIR_B = 0x6A, S4M_ATTACK_AIR_HI = 0x6B,
    S4M_ATTACK_AIR_LW = 0x6C, S4M_LANDING_AIR_N = 0x6D,   // .. 0x71: LandingAirF, B, Hi, Lw
    S4M_WIN1 = 0x1AD, S4M_WIN1_WAIT = 0x1AE, S4M_LOSE = 0x1B3,
    S4M_APPEAL_HI_R = 0x1A7, S4M_APPEAL_HI_L = 0x1A8, S4M_APPEAL_S_R = 0x1A9, S4M_APPEAL_S_L = 0x1AA, S4M_APPEAL_LW_R = 0x1AB,
    S4M_APPEAL_LW_L = 0x1AC,
    // the ledge and the rebirth (sm4sh_cliff.c, sm4sh_rebirth.c)
    S4M_DAMAGE_FALL = 0x2E, S4M_MISS_FOOT = 0x102, S4M_BIND = 0xF2, S4M_FURAFURA_END = 0xF5, S4M_SHIELD_BREAK_FLY = 0xF0, S4M_FURAFURA = 0xF1, S4M_FURAFURA_START_D = 0xF4, S4M_FURA_SLEEP_START = 0xF6, S4M_FURA_SLEEP_LOOP = 0xF7, S4M_FURA_SLEEP_END = 0xF8, S4M_DOWN_BOUND_U = 0xD5, S4M_DOWN_WAIT_U = 0xD6, S4M_DOWN_STAND_U = 0xDA, S4M_DOWN_BOUND_D = 0xDF, S4M_DOWN_WAIT_D = 0xE0, S4M_DOWN_DAMAGE_U3 = 0xD8, S4M_DOWN_DAMAGE_D3 = 0xE2, S4M_DOWN_STAND_D = 0xE4,
    S4M_DOWN_ATTACK_U = 0xDB, S4M_DOWN_FWD_U = 0xDC, S4M_DOWN_BACK_U = 0xDD, S4M_DOWN_ATTACK_D = 0xE5, S4M_DOWN_FWD_D = 0xE6, S4M_DOWN_BACK_D = 0xE7, S4M_PASSIVE = 0xE9, S4M_PASSIVE_STAND_F = 0xEA, S4M_PASSIVE_STAND_B = 0xEB, S4M_DAMAGE_AIR2 = 0xCD, S4M_CLIFF_CATCH = 0x103, S4M_CLIFF_WAIT = 0x104,
    S4M_CLIFF_CLIMB = 0x105, S4M_CLIFF_ATTACK = 0x106, S4M_CLIFF_ESCAPE = 0x107, S4M_CLIFF_JUMP1 = 0x108,
    S4M_CLIFF_JUMP2 = 0x109,
    // the trip (sm4sh_damage.c; msc scripts 1930 .. 1958)
    S4M_SLIP_DOWN = 0x10A, S4M_SLIP = 0x10B, S4M_SLIP_WAIT = 0x10C, S4M_SLIP_STAND = 0x10D, S4M_SLIP_ATTACK = 0x10E, S4M_SLIP_ESCAPE_F = 0x10F,
    S4M_SLIP_ESCAPE_B = 0x110,
    S4M_DAMAGE_FLY_N = 0xD0, S4M_DAMAGE_FLY_ROLL = 0xD3, S4M_DAMAGE_HI1 = 0xC3, S4M_SAVING_DAMAGE = 0xE8, S4M_SAVING_DAMAGE_ALT = 0xDE,
};

// --- per-fighter runtime state (Entity.game_ext) -----------------------------------------------------
// Kinetic energies, in the kinetic module's order (probe energy0..7; claim sm4sh.kinetic.energy-ids:
// the same order as Ultimate's FIGHTER_KINETIC_ENERGY_ID_*, and their vtables sort the same way).
enum {
    S4_KE_MOTION, S4_KE_GRAVITY, S4_KE_CONTROL, S4_KE_STOP, S4_KE_DAMAGE, S4_KE_ENV_WIND,
    S4_KE_GROUND_MOVEMENT, S4_KE_JOSTLE, S4_KE_COUNT
};

typedef struct Sm4shEnergy {  // a KineticEnergy: speed, acceleration, the stable speed it brakes to
    f32 speed[2];
    f32 accel[2];
    f32 stable[2];            // beyond it the acceleration becomes a brake (< 0 = none)
    f32 brake[2];
    f32 limit[2];             // |speed| cap (< 0 = none)
    s32 reset;                // reset type
    f32 lr;                   // facing when reset
    f32 mul_x, add_x;         // control: accel = add * sign(stick) + mul * stick; motion: the root motion's scale
    f32 mul_y;                // motion: its vertical scale when it differs from mul_x (0: mul_x's; Ryu's Shoryuken)
    f32 prev[2];              // motion: last frame's speed
    f32 rel[2];               // motion: taken off the next frame's step once (a reset of the same kinetic type keeps the step it had: sm4sh_kinetic.c)
    u32 mflags;               // motion: S4_MOTF_* (the step after a code reset, a speed the code set: sm4sh_kinetic.c motion_update)
} Sm4shEnergy;
enum {
    S4_MOTF_FROM_ZERO = 1u << 0,   // the next step is from TransN 0 (the MSC's reset mid-motion: claim sm4sh.kinetic.motion-code-reset)
    S4_MOTF_SET = 1u << 1,         // the speed was set by the code since the last step: the next step adds onto it
};

// Command flags (the MSC's global 0x18, Ultimate's FIGHTER_PAD_CMD_CAT1_FLAG_* bits) the movement
// statuses read.
enum {
    S4_CMD_TURN_DASH = 1 << 0,    // 0x80000
    S4_CMD_DASH = 1 << 1,         // 0x20000
    S4_CMD_TURN = 1 << 2,         // 0x40000
    S4_CMD_JUMP_BUTTON = 1 << 3,  // 0x200000
    S4_CMD_JUMP = 1 << 4,         // 0x100000 (stick flick)
    S4_CMD_ATTACK_N = 1 << 5,     // 0x1
    S4_CMD_ATTACK_S4 = 1 << 6,    // 0x10
    S4_CMD_CATCH = 1 << 7,        // 0x20000000
    S4_CMD_ESCAPE = 1 << 8,       // 0x1000000
    // the rest of the attack commands (sm4sh_attack.c; community thresholds, claim sm4sh.input.more-attacks)
    S4_CMD_ATTACK_S3 = 1 << 9,
    S4_CMD_ATTACK_HI3 = 1 << 10,
    S4_CMD_ATTACK_LW3 = 1 << 11,
    S4_CMD_ATTACK_HI4 = 1 << 12,
    S4_CMD_ATTACK_LW4 = 1 << 13,
    S4_CMD_ATTACK_AIR = 1 << 14,  // any attack press: in the air, the aerial the stick picks
    S4_CMD_ESCAPE_F = 1 << 15,    // the stick flicked forward / back past common 45 within common 46 (the rolls)
    S4_CMD_ESCAPE_B = 1 << 16,
    // the specials: B, the stick up past common 99 Hi, down past -common 99 Lw, sideways past common 98 S,
    // else N (claim sm4sh.input.special-commands)
    S4_CMD_SPECIAL_N = 1 << 17,
    S4_CMD_SPECIAL_S = 1 << 18,
    S4_CMD_SPECIAL_HI = 1 << 19,
    S4_CMD_SPECIAL_LW = 1 << 20,
    S4_NCMD = 21
};

typedef struct Sm4shPad {     // ControlModule, as the statuses read it
    f32 stick[2], prev[2];
    u32 button, button_prev;  // the input source's button word (probe `buttons`)
    u32 trigger, release;
    u8 flick[2];              // frames since the stick crossed the flick threshold (x, y), 254 = not past it
    s8 flick_dir[2];
    u32 cmd;                  // S4_CMD_* set
    u8 life[S4_NCMD];         // frames each command stays visible (a held input does not extend it: claim sm4sh.input.no-held-buffer)
    u8 ab_chord;              // A + B made a smash this tick (pad_ab_chord, claim sm4sh.input.ab-smash)
    u8 ab_latch;              // bit 0: the chord's B is still held (its special bit stays out); bit 1: A was pressed on the tick before
    u8 trig_prev;             // the low byte of the tick before's trigger (a press the game's own code reads a tick late: Mach Tornado's mash)
    u32 xw[4];                // the command words the bytecode reads beyond the S4_CMD_* set (sm4sh_cmdwords.c)
    u8 xl[4][32];             // their lives
    f32 jump_flick;           // the stick jump's flick window
    u8 c_smash;               // this tick's stick and attack came from the C-stick (no stick jump on it)
    u8 cmd_changed;           // a flick edge this tick (sys 0xE selector 0x13)
    s8 prev_facing;           // the facing of the tick before (the facing-relative flick edges of sm4sh_cmdwords.c)
    s8 s4_lr;                 // the side the last forward smash command's stick pointed (1 right, -1 left, 0 none): AttackS4Start turns to it
} Sm4shPad;

// The player's C-stick options (SmInputOpts; research/ui/controls_plan.md §4.4, sm4sh_game.c controller_update). The smash hold's
// default is the game's (claim sm4sh.input.cstick-smash-hold): one constant to change.
#define SM4SH_CSTICK_HOLD_DEFAULT true
#define SM4SH_CSTICK_TILT_REACH 0.5F   // the stick a tilt-mode C-stick shows on its press: past the tilts' thresholds, short of the
                                       // dash's (no fresh flick either way)

// A grab box (Grab_Collision): a sphere on a joint, swept from its last centre, or a capsule.
#define S4_GRABBOXES 4
typedef struct Sm4shGrabBox {
    u8 active, capsule, situation, fresh;
    s16 bone;
    u8 art;                   // an article's box (Olimar's Pikmin, sm4sh.pikmin.stub): it flies out from the fighter
    u8 _pad_a;
    u16 action;               // the status it puts the one caught in (Grab_Collision's Action: 0xF6 Nosferatu's, 0x137 Confusion's)
    Vec3 offset, offset2, pos, pos_prev;
    f32 size;
} Sm4shGrabBox;
#define S4_BONE_ART (-3)      // a hitbox on a bone of an article (joint >= 2000: Olimar's Pikmin): placed by sm4sh_pikmin.c
#define S4_BONE_ART (-3)      // a hitbox on a bone of an article (joint >= 2000: Olimar's Pikmin): placed by sm4sh_pikmin.c
#define S4_BONE_TOP (-2)      // a hitbox or grab box on joint 0: the model's placement, not a bone

// The damage module's record of the last hit taken (the probe's damage +0x6C..: knockback, the launch,
// hitstun as a float, the damage dealt).
typedef struct Sm4shDamageLog {
    f32 kb, speed[2], angle, hitstun_f, damage;
    s32 level, height, hitlag;
    s8 attacker, hitbox, hurtbox, air;
    u8 source, fly, roll, saving;   // (roll: a tumble launched into the floor from it, DamageFlyRoll; saving: the crumple's attack level - 1)
    u8 wset;                        // the box was weight-set (S4_HB_WSET)
    u8 autolink, pull_arm;          // an angle 366 pull in the air (claim sm4sh.hit.autolink-366): the run toward pull_tgt, armed by the first update
    s8 pull_n;                      // (the run's steps left)
    f32 pull_tgt[2];                // the attacker's speed (clamped) at the hit
} Sm4shDamageLog;

// Sm4shExt.blend_motion when the blend runs from a captured pose (a change during an earlier blend)
enum { S4_BLEND_CAPTURED = -2 };

// The MSC interpreter's per-entity state (sm4sh_msc.h): the file's globals and its callback slots.
#define SM4SH_MSC_GLOBALS 64      // every file uses at most 62 (tools/sm4sh_msc_survey.py)
#define SM4SH_MSC_SLOTS 8         // callback slots: 0 the system line, 1..7 sys 0's
typedef struct Sm4shMscState {
    u32 glob[SM4SH_MSC_GLOBALS];
    u32 slot[SM4SH_MSC_SLOTS];
} Sm4shMscState;

// Work variables of the MSC-run statuses beyond the ones the C statuses keep (sm4sh_msc_sys.c).
#define S4_MSC_SINT 32            // status ints 0x11000000 | n (Jigglypuff's Rollout uses 0x17)
#define S4_MSC_IINT 24            // other instance ints, by id (Robin keeps 16: his tomes, PB-S4-SPECIALS)
#define S4_MSC_TRIG 8             // the trigger buffer (ControlModule's; syse selector 9)
typedef struct Sm4shMscWork {
    s32 sint[S4_MSC_SINT];
    u32 iint_id[S4_MSC_IINT];
    s32 iint[S4_MSC_IINT];
    u32 iflag[8];                 // instance flags 0x20000000 | n, n < 256 (Kirby's Stone reads 0xA1 .. 0xA3: sp_kirby_lw_ground 381)
    u32 terms[8];                 // transition terms 0x1E000000 | n, n < 256 (enabled)
    u8 trig[S4_MSC_TRIG];         // frames each trigger stays visible
    u32 articles;                 // articles generated and not removed that aren't simulated (Fox's gun), by index
    s32 next;                     // the status being changed to (sys 18 selector 9), -1 none
    u8 changing;                  // inside a status change: its first main (the control globals refresh)
    u8 special;                   // the special the running statuses belong to (0 N .. 3 Lw), 0xFF none
    u8 variant;                   // its custom variant (the parameter row)
    u8 ground_correct;            // GroundModule::set_correct's kind
    u8 script_lag;                // the motion's game script runs a frame behind (a motion the main changed)
    u8 reflected;                 // this tick: the reflector turned a weapon (its status follows in Resolve)
    u8 cmd_clear;                 // the command buffer was cleared (a status change's clear flag, a special's consume) since ControlModule's globals refresh (sys 0xE selector 0xC)
    u8 kstop;                     // the status script reset the stop energy (sys 0x10 selector 0xE) since the status began: the type change keeps its speed (claim sm4sh.s414.air-start-carry)
    u8 kclear;                    // energies KineticUtility made unable in this status (bit = energy id): a type change leaves them off until the next special starts
    u8 start_turn;                // the status-start turn (set_fighter_status_data's 0x10000 attribute): bit 0 armed, bit 1 a turn due at frame 3 (sm4sh_msc_sys.c)
    f32 counter_in;               // the damage a counter was about to take (set when a weapon touches it)
    f32 counter_dmg;              // the damage its counter-hit status's hitboxes deal
    u8 script_change;             // the change in flight was the status's own request (by_script, latched)
    u8 by_script;                 // the status change in flight was requested by the status's own script (sys 0x18 selector 3)
    f32 stop_accel;               // an acceleration a native set on the stop energy, kept until the status changes (Little Mac's Straight Lunge)
    f32 lunge_x;                  // Corrin: her Dragon Lunge leap's forward speed, taken from the stick on its second tick (sm4sh_msc_s4x_kinetics)
    u8 rl_charge;                 // Jigglypuff: the frames its Rollout charge loop ran (read by the roll's start)
    u8 pound_phase;               // Jigglypuff: her air Pound's phase (status int 0x11000002) as last tick's script left it (sm4sh_msc_s4m_pound_air)
    f32 rl_spin, rl_rate;         // Jigglypuff: her Rollout's spin about the model's x (degrees, forward positive) and the start's turn still to come (sm4sh_msc_s4m_roll_spin)
    u8 sit0;                     // the situation (0 ground, 1 ledge, 2 air) a special was entered from (Little Mac, Jigglypuff, Peach)
    u8 takeoff_skip;              // Little Mac's Rising Uppercut left the ground this tick: its root motion's vertical part starts a tick later
    u8 air_start;                // the status began in the air (its status data call saw it)
    u8 rise_end;                  // a type 0x12 status: the motion frame its root-motion rise ends (0: none)
    u8 stop_q;                    // the attack stop as sys 0x49 selector 2 saw it last tick (selector 3 answers with it)
    u8 gen_wait;                  // Mario / Dr. Mario: the article their script generated this tick (index + 1), made on the next tick's motion advance (claim sm4sh.mario.fireball-spawn); Robin: bit k, article k made in this status
    u8 cliff_kind;                // the status's init_settings cliff check (1 and 3 the front alone, 2 and 4 both sides; in the padding before keep_flag)
    u8 cliff_fresh;               // the cliff check was set (init_settings, GroundModule 0x2711) in this tick's main: no catch before the next (also padding)
    u8 cliff_off;                 // GroundModule 0x2711 turned the status's cliff check off (0); init_settings' 0 does not (also padding)
    u32 keep_flag, keep_int, keep_float;   // the status's init_settings keep masks
    u32 tgroup;                   // transition term groups made unable (bit = group; sys 0x16 selector 0x19; only group 9 is modelled)
    // the approximate specials' extra work (sm4sh_msc_sys.c approx natives; research/sm4sh/divergences.toml)
    u32 ifloat_id[8];             // instance floats 0x00000000 | n, by id
    f32 ifloat[8];
    f32 sf_hi[25];                // status floats 0x01000008..20 (Pac-Man's Power Pellet's path: 0x100000D .. 0x1000020)
    u16 stuck;                    // frames the running approximate special's motion has been over
    f32 norm_y;                   // the math native's normalized vector's y (sys 0xA selector 8)
    u8 ryu_air;                   // Ryu: the Shoryuken's rise began in the air (its vertical scale)
    u8 hold;                      // Ryu: the ticks the special button has been held in his Shoryuken's status (its strength)
    u8 wd_count, wd_long;         // times the watchdog ended one (wd_long: after 300 frames); the smoke test reads them
    // Mario's F.L.U.D.D. shooting (his SpecialLwShoot asks the pump into its status 1: sm4sh_art_more.c pw_*, claim sm4sh.mario.pumpwater-shots): on, the
    // shots made, the ticks to the next, the nozzle's angle in degrees, the charge's ratio (sys 0x21 0x3E8 of the shot's init)
    u8 pump_on, pump_n;
    u8 pump_motion, pump_mseq;   // (the motion Mario's ArticleModule 0x2715 (2, m) last gave the pump, and a count of those calls: its effect script, sm4sh_vfx.c)
    s8 pump_t;
    f32 pump_angle, pump_ratio;
    f32 dash_turn_v0;   // (Sonic's Spin Dash turn: the speed it began at, for the slide back out of it; sm4sh_msc_sys_s4s.c)
    f32 charge_hold;    // (Sonic's Spin Charge: its counter as its last tick's main read it, for the dash it lets go into; sm4sh_msc_sys_s4s.c)
} Sm4shMscWork;

#define S4_MCHG 8   // the Model_Changer changers kept (Mr. Game & Watch uses 0 .. 7)

typedef struct Sm4shExt {
    // status
    s32 status, prev_status;
    u32 status_frame;
    u32 status_age;           // ticks since the status began, hitlag included (the game's own counter; the trace's state_frame). status_frame holds in a stop
    s32 next_status;          // requested during the frame, -1 none
    // motion (MotionModule)
    s32 motion;               // motion kind, -1 none
    f32 frame, rate, prev_frame;
    f32 frame_speed;          // the game script's multiplier on the rate (Set_Frame_Duration / _Speed; the probe's rate excludes it)
    f32 frame_speed_next;     // one the script set this tick: it takes effect after the next advance
    f32 end_override;         // > 0: the motion's end frame when it has no animation (the entry)
    f32 end_kept;             // > 0: the end frame a veteran's clipless motion reports, the motion's before it (sm4sh_change_motion_ex)
    u8 motion_changed;        // set this tick: the first advance is skipped
    u8 motion_ended, motion_looped;
    u8 snd_pending;           // 1: the tick's motion update left the sound script's step for after the status main (2: defer it), sm4sh_game.c
    f32 snd_clock, snd_frame; // that step's clock and frame
    // the motion blend (the pose eases from the old motion's frozen pose over the new motion's vl
    // blend frames; only the jostle box reads the pose)
    s32 blend_motion;         // the blend's source motion, or S4_BLEND_CAPTURED (Entity.pose.bone)
    f32 blend_frame;
    u8 blend_n, blend_b;
    u8 chg_busy;              // this tick's first motion change: was a blend under way, what was shown
    s8 chg_lr;                // ... and the facing it was placed at
    s8 blend_lr;              // the facing the blend's source pose was placed at
    u8 guard_just;            // a perfect shield's frames left for GuardOff's attacks (int var 0x11000005, common 214; sm4sh_attack.c)
    u8 guard_hold;            // the guard's minimum hold frames left, GuardOn into Guard (int var 0x11000002, common 196; sm4sh_attack.c)
    u8 down_hit;              // a hit on a lying fighter: DownDamage*3 through the stop, then the damage motion (sm4sh_damage.c)
    s8 down_lr;               // a launched lying fighter's facing toward the attacker, taken when its stop ends (0 none)
    s16 down_timer;           // the frames before a lying fighter stands up by itself (float 0x100000F: DownWait sets it, its exec and DownDamage's count it down)
    s32 chg_motion;
    f32 chg_frame;
    Vec3 trans;               // TransN at `frame`
    Vec3 trans_delta;         // this tick's TransN movement (root motion)
    // work variables: status-scoped floats and flags, instance values
    f32 sf[8];
    u8 smash_charge;          // the ticks the last smash was charged (its damage x (1 + 0.4 x ticks / 60), claim sm4sh.smash.charge-damage)
    u8 air_ctrl_off;          // Disallow_Certain_Movements(2) is on: the air control energy neither accelerates nor brakes (S4-28, sm4sh.acmd.momentum)
    u8 mom_defer;             // a game script's momentum command runs in the motion's advance, before the kinetic step: it applies after it (sm4sh.acmd.momentum)
    u8 mom_pending;           // bit 0: mom[0] is the control energy's x, bit 1: mom[1] the gravity energy's y, waiting for the end of the kinetic step (bit 2: Add_Momentum's, sm4sh_energy_add_momentum; bit 3: a kinetic type 0x6A, bit 4: the control energy off, sm4sh_msc_s4p_acmd_kinetic; bit 5: a kinetic type 0, Sheik's kick; bit 6: a down air's stall flag went off this tick, sm4sh_acmd_cond.c)
    f32 mom[2];
    u32 sflag;                // status flags 0x21000000 | n -> bit n
    u32 terms;                // transition terms a script enabled (S4_TERM_*)
    u32 iflag;                // instance flags we keep (S4_IF_*)
    s32 jump_count, jump_count_max;
    s32 speed_y_stable_frame; // frames ended in the air at the fall speed
    s32 stick_jump_life;
    s32 pass_count;           // the drop through a platform: frames left (int var 0x11000002), -1 none
    s16 tread_vic;            // the footstool: the fighter stepped on (entity index), -1 none (sm4sh_tread.c)
    u8 tread_count;           // the footstools since the last landing (work int 0x10000006)
    u8 tread_cool;            // frames before the next footstool (work int 0x10000007, common 0xB7)
    u8 tread_button;          // the footstool was taken by the jump button (TreadJump's flag 0xE), not by the stick
    // the wall jump and cling (sm4sh_wall.c)
    u8 wall_touch;            // the walls touched by this frame's move: 2 one facing right, 4 one facing left (GroundModule 0x2722 2 / 4)
    s8 wall_side;             // the last wall jumped from: 1 facing right, -1 facing left, 0 none (instance float 2)
    u8 wall_lock;             // frames before a wall jump off that same side again (instance int 5, common 0xAE)
    u8 wall_nojump;           // frames of a double jump without a wall jump (flag 0x2000006C, int 0x11000003: common 0xAD)
    u8 cling_cool;            // frames before the next cling (instance int 0xB, common 0xBD)
    u8 cling_count;           // the clings since the ground (instance int 0xC)
    s16 cling_line;           // the wall line the cling holds (sys 0x1A 0x2719), -1 none
    // the tumble's bounces and techs (sm4sh_wall.c)
    u8 guard_age;             // frames since the guard button's press, 254 none (ControlModule 0x2722 3; held through the damage stop)
    u8 guard_gap;             // frames between that press and the one before it, 254 none (ControlModule 0x2723 3)
    u8 refl_side;             // the last bounce's surface: 1 a wall facing left, 2 one facing right, 3 a ceiling, 0 none (instance int 0x11000001)
    u8 refl_count;            // the bounces of this launch (instance int 0x10000043)
    u8 refl_stop;             // the bounce's stop: frames left (status int 0x1100000C)
    u8 refl_wait;             // frames before another bounce (status float 0x100000E)
    u8 refl_touch;            // the touch the bounce holds through its stop (GroundModule 0x2719 0xFF)
    u8 jump_age;              // frames since the jump button's press, 254 none (ControlModule 0x2722 2)
    // the tether (sm4sh_tether.c): the pull's reel (ticks done, ticks in all) and the head's place at the catch
    u8 teth_k, teth_n;
    f32 teth_d0, teth_y0, teth_d1, teth_y1;   // (the reel's start and end, forward of the fighter and up)
    f32 teth_v[2];            // the air tether's hang: the rope's swing speed (its place is the fighter's)
    u16 teth_t;               // the air tether: frames left in the hang, then the rewind
    // controller
    Sm4shPad pad;
    u8 input_enabled;         // match flow: control from GO (the harness feeds it)
    u8 kinetic_type;
    u8 cstick_out;            // the C-stick was out of its neutral zone last tick (a smash starts on the way out)
    u8 appeal;                // the taunt the D-pad asked for (1 up, 2 side, 3 down; sm4sh_attack.c), 0 none
    u32 flick_jump_bit;       // 0x8000 (tap jump on) once the input source has it (fed)
    // kinetics
    Sm4shEnergy en[S4_KE_COUNT];
    u32 en_on;                // bit i: energy i enabled
    // jostle (sm4sh_jostle.c): the box after the motion's last advance (offsets from pos.x), this
    // tick's contact from the solve (the push's direction, the overlap), the depth target
    f32 jbox[2];
    f32 jtop;                 // the same nodes' highest point above the position (the body's height: sm4sh.jostle.height)
    f32 j_dir, j_ovl, j_zt, j_last, j_lim;   // j_lim: the pair table's speed limit of a ground / air or air / air push (0: none)
    u8 j_contact, j_was, j_stop_push;   // j_stop_push: an attacker pushed through its stop this tick (sm4sh_game.c act, move)
    u8 j_ign, j_skip, j_hit, j_hitv;         // after a hit (either fighter) the solve leaves the pair out for the stop and 8 more ticks (claim sm4sh.jostle.hit-ignore)
    s8 yaw_lr;                // the model's yaw (posture +0x64) as a facing: it takes the facing a tick late
    u8 combo;                 // ComboModule's count: the jabs of the series so far (sm4sh_attack.c jab_next; 0 outside the jab statuses)
    // stick and buttons shown in the trace (the input source as the probe reads it)
    f32 trace_stick[2];
    u32 trace_buttons;
    u32 trace_cmd[4];             // the command words as the tick began (the controller update; trace field sm4sh.cmd)
    // --- hits (sm4sh_hit.c, sm4sh_damage.c, sm4sh_attack.c) ---
    s8 model_lr;              // the facing the model is placed at
    u8 pose_frozen;           // the pose stays e->pose.bone (a KO)
    u8 sit_none;              // out of the stage (Dead, Standby): no hits, no collision
    u8 captured;              // held by a grab (no hurtbox contacts)
    s8 catch_target, captured_by;
    s8 pin_by;                // the fighter whose stuck lance's hit pins this one, + 1 (0 none): S4ST_KAMUI_PIN after the stop (sm4sh_damage.c)
    s16 hold_t, hold_limit;   // the hold's tick count and its time-out (claim sm4sh.catch.hold-time)
    s8 thrown_chr;            // the CharId whose Thrown motions this fighter plays (-1: its own)
    u8 linked;                // held by an oriented capture link: the model's axes are link_rot (sm4sh_inhale.c, sm4sh_pose_root)
    f32 link_rot[3][3];       // the link's unit axes (model x, y, z in the world), while linked and captured
    Vec3 link_off;            // the model's place from the position while linked (Chomp's: the position stands 13.262 off the model)
    s8 hip_place;             // thrown out of an oriented link: 1 + the thrower, whose ThrowN takes its HipN in the move phase (sm4sh_inhale.c)
    u32 hip_tick;             // the tick of that throw (a throw resolved after the move phase places at once and leaves the next move alone)
    u8 stopped;               // stopped this tick (hitlag)
    u8 launch_pending;        // the first tick after the damage stop: DI, then the launch event
    u32 hb_tick[SM_HITBOXES];    // the tick a script last made each hitbox (Ryu's change keeps the boxes of its tick)
    s16 hb_joint[SM_HITBOXES];   // each hitbox's joint number as the script gave it (the trace's `bone`)
    u8 hb_delay[SM_HITBOXES];    // 0x80 + the ticks of life left of a Duck Hunt smash box (unplaced, then placed for 2; claim sm4sh.duckhunt.smash-delay)
    Sm4shGrabBox grab[S4_GRABBOXES];
    u32 attack_instance;      // counts attacks started (staleness identity of a use)
    // StopModule (the probe's stop +0x04 and +0x1C): the victim's (and a shield hit's) hitlag frames
    // left, the attacker's, the frames the attacker's stop began with (its motion creeps on by
    // rate / (4 n) a tick meanwhile) and the frame it began at
    s32 stop_victim, stop_attack, stop_attack_n;
    u8 reverse_turn;              // a cape's (reverse element) hit: ticks to the turn it gives (sm4sh_damage.c reverse_hit)
    f32 stop_frame0;
    f32 creep_moved;          // how far the creep moved the fighter (taken back from the resuming step)
    f32 creep_moved_y;        // the same, up (an aerial attacker's: claim sm4sh.hit.air-creep)
    u8 air_plain;             // the aerial's script loops (a multi-hit move): its hits stop the attacker plainly (claim sm4sh.hit.air-creep)
    u8 gravity_early;         // an aerial attacker's gravity stepped on the stop's first tick (the resuming tick doesn't)
    u8 stop_early;            // the same for the stop energy (Corrin's kick off her lance: claim sm4sh.kamui.lance-kick-stop)
    u8 stop_one;              // a creeping stop of one frame: held a tick after its count runs out, its creep kept (claim sm4sh.hit.stop-one)
    u8 wset_fall;             // a weight-set hit's DamageAir: the frames left of its lighter fall (sm4sh_damage.c damage_energies)
    u8 creep;                 // the attacker's stop creeps (a hit's, not a shield's)
    u8 stop_plain;            // the attacker's stop is a plain one (its events' hitlag_attacker 0): the game runs it on the victim's counter
    u8 resume;                // the tick after the attacker's stop: the motion steps from where it began
    u8 resumed;               // this tick's step resumed: the creep's movement comes off the position
    u8 inflicted;             // this status's attacks made a contact
    u8 a100_hits;             // the rapid jab's contacts in this Attack100 (past fighter_param 88 each pushes the attacker back: claim sm4sh.attack.rapid-rebound)
    u8 throw_set, throw_pending, launch_event;
    u8 throw_lr;              // Throw_Specifier 0's FacingRestrict (its 14th word): 4 launches against the thrower's facing (claim sm4sh.hit.throw-lr)
    u8 throw_nolag;           // Throw_Specifier 0's DisableHitlag (word 14): the launch stops no one (claim sm4sh.throw.hitlag)
    f32 art_frame;            // the article script thread's own clock (-1: not started; Sm4shMotionDef.art_start)
    Vec3 art_origin;          // the fighter's place when the article's script started (the Pikmin's attack boxes are placed from it, sm4sh_pikmin.c)
    u8 age_reset;             // the status counter restarts on the next tick (the Pikmin's catch: claim sm4sh.pikmin.catch-timeline)
    u8 in_art_thread;         // set while the article thread's hit commands run: their boxes are the Pikmin's (S4_BONE_ART)
    u8 xg_special;            // holding another game's fighter in a special capture (its own status: Koopa Klaw, Flame Choke ..; sm4sh_special_capture_foreign)
    u8 vis_set1;              // VIS_SET_DEFAULT(1, n) of the expression scripts: the model's default look n, kept until another motion sets it (Meta Knight's 0 cape,
                              // 1 wings, 2 wrapped in the cape; models.c; claim sm4sh.model.vis-set-default). Presentation only
    s32 art_path_clock;       // the dash grab's Pikmin path: the clock it is advanced to (-1: not started) and its x (sm4sh_pikmin.c)
    f32 art_path_x;
    // Olimar's party (sm4sh_pikmin.c, claim sm4sh.pikmin.party): the colours lead first (0 red, 1 yellow, 2 blue, 3 white, 4 purple), the next
    // colour of the order, whether the party was made, and the ticks the lead's thrown (Pikmin Throw) is away
    u8 pik_n, pik_next, pik_init, pik_away;
    u8 pik_col[6];
    u8 pik_dead;              // the Pikmin lost since the party was made (the count a Pluck refills)
    u8 pik_hn;                // pik_h* hold the ticks up to this many back (the ring fills from the party's start)
    // and Olimar as his line sees him: his place and his class (claim sm4sh.pikmin.owner-class) at the end of each of the last S4PIK_HIST
    // ticks, a ring by tick (the lead trails him 3 ticks late, the follow state reaches the k-th of the line 4 + 4k ticks late)
    f32 pik_hx[S4PIK_HIST], pik_hy[S4PIK_HIST];
    u8 pik_hc[S4PIK_HIST];
    f32 art_x0;               // the stub Pikmin's x when its motion started (a follower's place behind the fighter, sm4sh.pikmin.path)
    u8 air_kind;              // the aerial last started (0 n, 1 f, 2 b, 3 hi, 4 lw): its landing lag
    u8 elec;                  // an electric hit's stop: DamageElec plays through it (claim sm4sh.damage.elec)
    u8 item_hide;             // S4_HIDE_ITEM: Item_Visibility(0) of the expression script, the item in the hand is not drawn this status; S4_HIDE_BODY:
                              // Visibility(0), the whole fighter is not drawn (Fox inside his Arwing, the first 37 frames of his entrance; claim
                              // sm4sh.model.visibility-cmd)
    s16 elec_motion;          // the damage motion it gives way to when the stop ends
    s32 hitstun;              // the damage reaction frames left (the probe's fighter +0x780)
    Sm4shDamageLog dlog;
    f32 di_stick[2];          // the stick through the damage stop (DI, ASDI)
    f32 sdi_total[2];         // what SDI moved the fighter through the stop (the launch event's sdi)
    s32 sdi_cool;
    s32 shield_stun;          // GuardDamage's frames left
    s32 shield_off_frames;    // frames since the shield went down (recovery)
    f32 shield_prev;          // the health the shield's size shows (it follows the health a tick late)
    f32 push_speed;           // the attacker's shield push (attack module +0x5C)
    f32 rebound_speed;        // a clank's rebound slide
    s32 rebound_frames;       // Rebound's length
    Vec3 throw_joint;         // the ThrowN joint at the last place (a held fighter follows it)
    f32 throw_damage, throw_kbg, throw_wkb, throw_bkb;
    f32 throw_hitlag;         // Throw_Specifier 0's Hitlag multiplier (word 9: 1 or 0; claim sm4sh.throw.hitlag)
    s32 throw_angle;
    f32 catch_damage;         // Throw_Specifier 1's damage, the released grab's (Donkey Kong's ThrowF: 6, dealt when the carried fighter gets away)
    u8 catch_damage_set, throw2_set, _pad_cd[2];
    f32 throw2_damage, throw2_kbg, throw2_wkb, throw2_bkb;   // Throw_Specifier 2's (Confusion's hits on the fighter it holds, its Throw_Applier 2: sm4sh_inhale.c)
    s32 throw2_angle;
    // the legs' IK (sm4sh_ik.c): the slope status bits, the last command's (taken once a tick), each
    // leg's blend frames left and in all
    u8 slope, slope_next, slope_next_frames, slope_cmd;
    s8 slope_left[2], slope_total[2];
    Vec3 ankle_shown[2], ankle_hold[2];   // the ankles as last placed; where a fading leg holds them
    // --- the ledge (sm4sh_cliff.c) and the rebirth (sm4sh_rebirth.c) ---
    s32 air_frames;           // frames in the air since the ground (instance int 0x10000055)
    s32 cliff_no_catch;       // the regrab lockout's frames left (instance int 0x10000003)
    u8 cliff_xlu_ok;          // the next catch is intangible (instance flag 0x20000059): set on the ground
    u8 cliff_held;            // a ledge status set instance flag 0x20000002: leaving it starts the lockout
    s8 cliff_lr;              // the held ledge's side: the facing that holds it
    u8 air_hi_n;              // Yoshi's Egg Throws in the air since the ground or a ledge (each rises by vl 14 col 4 of the last: sm4sh_msc_sys.c)
    f32 roll_turn_v0;         // Yoshi's Egg Roll turn: the speed it began at (sm4sh_msc_sys_s4y.c)
    u8 slip_nodmg;            // frames after a trip in which no hit trips again (instance int 0x1000000A, common 142; sm4sh_damage.c)
    s32 cliff_line;           // the held ledge's floor line, -1 none
    Vec2 cliff_pos;           // the held ledge's corner
    s32 cliff_count;          // status int 0x11000002: CliffCatchMove's frames, CliffWait's hang frames
    Vec2 cliff_step;          // CliffCatchMove's step per frame
    Vec3 cliff_catch_pos;     // where the catch puts the fighter (the hip kept in place)
    s32 standby_frames;       // Standby's frames so far (the rebirth follows)
    s32 rebirth_point;        // the respawn point in use (-1 none)
    s32 rebirth_count;        // Rebirth: the descent's frames so far (status int 2)
    s32 rebirth_wait;         // Rebirth: the frames on the platform (status int 4)
    Vec2 rebirth_from, rebirth_to;
    // the falls' lean (sm4sh_status.c fall_lean): the stick's x followed at common 41 a frame (status float
    // 0x1000006), the second motion it plays (status int 4, -1 none) and that motion's weight
    f32 lean, lean_w;
    s32 lean_motion;
    // the body's turn about the model's x (degrees, nose down positive): sys 0xC selector 6 sets it, Fire Fox's / Fire Bird's hold
    // eases it in a tick late (body_rot_next), a motion change ends it after its tick (body_rot_end, the last tick shown + 1; 0 while it
    // holds); claim sm4sh.fox.hi-lean (sm4sh_skel.c body_turn)
    f32 body_rot, body_rot_next;
    u32 body_rot_end;
    u32 body_rot_tick;        // the tick sys 0xC 6 last set it, + 1 (0 never), and the status it was in
    s32 body_rot_status;
    // --- the MSC-run statuses (sm4sh_msc.h: the specials) ---
    Sm4shMscState msc;
    Sm4shMscWork mw;
    // --- the cross-game boundary (sm_xhit.h; sm4sh_hit.c): what other games' victims handed back this tick
    // (resolve_attacker takes it with the native contacts), and a foreign hit's SDI multiplier ---
    u8 xg_any;                // a hitbox of ours met another game's fighter (a hit or a shield)
    u8 xg_shield;             // the first such contact was a shield
    u8 xg_sdi;                // the damage log's hit was another game's: its SDI multiplier is xg_sdi_mul
    u8 _pad_xg;
    s32 xg_hitlag;            // the largest hitlag they gave (H, sm_xhit.h; 0 none)
    s32 xg_move;              // the first such contact's move and use (the staleness queue)
    u32 xg_instance;
    f32 xg_push_x;            // the push off that shield, a signed x speed
    f32 xg_sdi_mul;
    // --- a companion body (sm4sh_tico.c: Rosalina's Luma) ---
    s32 co_mode;              // its mode (sm4sh_tico.c)
    s32 co_timer;             // frames in the mode; out of play: frames until it comes back
    s32 co_src;               // the leader's motion it mirrors (-1 none)
    s32 co_deaths;            // its KOs (the revival wait's index)
    f32 co_vel[2];            // its own velocity
    f32 co_shot[3];           // Luma Shot: speed, deceleration, frames
    f32 co_speed;             // the follow law's last speed (sm_companion_follow_law)
    f32 co_drop;              // the follow target's drop below its height (her dash, her crouch)
    s16 co_ease;              // ticks into the drop's ease
    s8 co_turn;               // its own turn: the turn clip's frame + 1 (0 none)
    u8 co_crouched;           // the drop is the crouch's (its way back is slower)
    s32 co_lead_status;       // her status of the tick before
    s32 co_entry;             // ticks into her entrance (its path: sm4sh_tico.c kEntryPath)
    f32 bind_time;            // Bind (0x63, Mewtwo's Disable): the frames left (claim sm4sh.mewtwo.bind-time)
    // the bury (Bury 0xC2 / BuryWait 0xC3, sm4sh_damage.c; claim sm4sh.damage.bury): the depth sunk below the floor, its step a frame, the floor's
    // height the fighter stands sunk from, and the sinking frames left (status int 0x11000002); its frames left to the jump out are bind_time's
    f32 bury_sink, bury_step, bury_floor_y;
    s8 bury_timer;
    // the flower (effect 14: Jigglypuff's Rest; sm4sh_damage.c, claim sm4sh.damage.flower): its frames left on the head, and the frames since its
    // last 1 % of damage
    f32 flower_time;
    s16 flower_count;
    // Set_Armor(state, threshold) of the motion script (claims sm4sh.armor.*): state 1 takes a hit with no reaction (its damage and
    // the stop only); a threshold above 0 limits it to hits of that knockback or less. A status change ends it.
    u8 armor;                 // S4_ARMOR_*
    f32 armor_thr;
    // the fighters' meters the game's own code keeps (sm4sh_meters.c, claims sm4sh.meter.*)
    f32 meter;                // instance float 0x2F: Little Mac's power meter, Cloud's Limit gauge (0 .. 100)
    u8 limit_used;            // Cloud: a special began with the Limit up (it is spent when he leaves the specials); 2: its aura faded
    f32 limit_fade_frame;     // Cloud: the Limit special's motion frame his aura fades from (its game script's unk_67E8E687 + 2; 0: not asked yet)
    u8 orbitar_init;          // Pit, Dark Pit: the Guardian Orbitars' hit points are set (meter; sm4sh_meters.c)
    u8 orbitar_up;            // (and the orbitars stand in the shield's place now: the hold's shield.active is theirs)
    // the fighter's own time scale (core sm_slow.h; sm4sh_slow.c): Witch Time's slow on its attacker and on Bayonetta
    SmSlow slow;
    // Bayonetta's Witch Time (sm4sh_slow.c, claims sm4sh.bayonetta.*): the stance's search sphere (Search_Collision), the success of
    // this stance, the intangibility a success gives (her frames left) and the penalty that shortens the next slow
    u8 search_on, wt_hit;
    u8 search_joint;          // the sphere's ACMD joint (0 the model's placement; Peach's Bomber 3); in the padding before search_r
    f32 search_r;
    Vec3 search_off, search_pos;
    f32 wt_xlu, wt_penalty;
    // Shulk's Monado Arts (sm4sh_monado.c, claims sm4sh.shulk.art-*): the art shown (0 Jump .. 4 Smash), the one acting (0 none, 1 + art),
    // a choice running and its frames since the last press, the art's frames and the cooldown's left (of the art in art_cooled, 0 Jump .. 4)
    s8 art_shown, art_on;
    u8 art_pressing, art_cooled;
    s32 art_press, art_time, art_cool;
    // a partial motion on the upper body (MotionModule part 1: a gun's fire, ItemShoot 0x98; sm4sh_item.c): its kind + 1 (0 none) and frame
    s16 part_kind;
    u8 _pad_part[2];
    f32 part_frame;
    // the second motion (MotionModule 8, add_motion_2nd): the air jump an aerial goes on rising by (kinetic 0x50, Mewtwo's, Ness's and Lucas's;
    // sm4sh_attack.c, claim sm4sh.jump.aerial-inherit): its kind + 1 (0 none) and frame
    s16 motion2_kind;
    u8 _pad_motion2[2];
    f32 motion2_frame;
    // AttackModule 0x271F: the hitboxes' offsets from their joints times this (0: 1; Pac-Jump's loop after a trampoline bounce, 1.2 ^ bounces;
    // claim sm4sh.pacman.trampoline-box); back to 1 by its status's end line
    f32 atk_scale;
    // The ACMD Model_Changer(changer, state) of the game and expression scripts, changers 0 .. S4_MCHG - 1: state + 1, 0 the changer's rest (its
    // state before any call). Which meshes a state shows is the renderer's table (models.c kSm4shChangers: Bowser Jr.'s Clown Car weapons, Mr.
    // Game & Watch's props and head, Diddy's barrels, Peach's forward smash weapons, Meta Knight's wings ..). Presentation only, back to rest at a
    // status change, except within one smash attack's start / hold / swing (claim sm4sh.model.changer)
    u8 mchg[S4_MCHG];
    // Article_Visibility(article, 0 / 1) of the scripts: the prop articles not drawn (bit per article; Meta Knight's cape through his rolls),
    // back to shown when a new motion starts (claim sm4sh.model.article-visibility)
    u32 art_hide;
    // The tumble's launch sound (sm4sh_damage_fly_se; claim sm4sh.audio.fly-se): its size (1 S, 2 M, 3 L by the knockback, status int 0x11000005 of
    // DamageFly's and DamageFlyRoll's init, msc script_799; 0 none or played), whether it played since the fighter entered the damage statuses,
    // and the distance flown since the status began
    u8 fly_se_kind, fly_se_played;
    u8 _pad_fly_se[2];
    f32 fly_se_dist;
    // Bayonetta's Witch Time effects and sounds (sm4sh_slow.c wt_fx_*, claim sm4sh.bayonetta.witch-time-fx): the success's tick + 1 (0 none),
    // the attacker it slowed (entity index), which ends have been asked (WTFX_*), and the attacker's slow (ticks)
    u32 wt_fx_t;
    s8 wt_fx_vic;
    u8 wt_fx_done;
    u8 _pad_wt_fx[2];
    s32 wt_fx_len;
    // Bayonetta's Bullet Arts on her jabs (sm4sh_guns.c, claim sm4sh.bayonetta.jab-guns): the guns the motion's commands armed (bit per gun,
    // in arming order: bat_order), the shots each has left, the rounds fired (the last-armed gun's shots), the rate the motion takes after
    // its hold frame (unk_B2E91D0C), the hold's first tick + 1 (0: no hold), the tick of the last shot, the tick the step last ran
    u8 bat_guns, bat_order[4], bat_left[4], bat_rounds, bat_boxes, bat_after, _pad_bat[2];   // (bat_after: the ticks the hold goes on past the last shot)
    f32 bat_rate, bat_clk;   // (bat_clk: the hold frame's put-back, lent to the game thread's clock for the rest of its step)
    u32 bat_t0, bat_last, bat_stepped;
    // Bayonetta's suit (the hair it is made of) going and coming back through her smash attacks: the expression command unk_F6218798(frames, _,
    // to) moves the suit's share from what it is to `to` (0 bare, 1 the suit) over `frames` ticks, from tick weave_t0 (0: the suit, at rest).
    // Presentation only, read by models.c (sm4sh_weave_share; claim sm4sh.bayonetta.weave-suit); back to the suit when the changers go to rest
    u32 weave_t0;
    f32 weave_from;
    u8 weave_len, weave_to, _pad_weave[2];
} Sm4shExt;

// Sm4shExt.item_hide's bits
enum { S4_HIDE_ITEM = 1, S4_HIDE_BODY = 2 };

// Sm4shExt.armor: Set_Armor's (claim sm4sh.armor.super), Ryu's Focus Attack's one hit (claim sm4sh.ryu.focus-armor)
enum { S4_ARMOR_NONE = 0, S4_ARMOR_SUPER = 1, S4_ARMOR_FOCUS = 2, S4_ARMOR_BAT = 3 };   // (BAT: Bayonetta's Bat Within, sm4sh_slow.c)

_Static_assert(sizeof(Sm4shExt) <= sizeof(((Entity *)0)->game_ext), "Sm4shExt too big for Entity.game_ext");
static inline Sm4shExt *sm4sh_ext(Entity *e) { return (Sm4shExt *)e->game_ext; }
static inline const Sm4shExt *sm4sh_cext(const Entity *e) { return (const Sm4shExt *)e->game_ext; }
// A fighter's stop holds its effects: not a one-frame stop's held tick, whose count has run out (the Limit aura's slots end at 564 in
// meter_cloud_limit_s as with no hold there; claim sm4sh.hit.stop-one)
static inline bool sm4sh_stop_holds_fx(const Sm4shExt *x) { return x->stopped && (x->stop_attack > 0 || !x->stop_one); }

// sim_warn_once keys
#define S4_WARN_STATUS (12u << 24)     // | status
#define S4_WARN_KINETIC (13u << 24)    // | kinetic type
#define S4_WARN_SCRIPT (14u << 24)     // | script op
#define S4_WARN_WEAPON (17u << 24)     // | article id; | 0x100 no entity slot for a weapon

// Statuses (the probe's state ids; 0x00-0x45 are Ultimate's FIGHTER_STATUS_KIND_* numbers, the
// others the MSC's own: claim sm4sh.status.ids).
enum {
    S4ST_WAIT = 0x0, S4ST_WALK = 0x1, S4ST_WALK_BRAKE = 0x2, S4ST_DASH = 0x3, S4ST_RUN = 0x4, S4ST_RUN_BRAKE = 0x5,
    S4ST_TURN = 0x6, S4ST_TURN_DASH = 0x7, S4ST_TURN_RUN = 0x8, S4ST_TURN_RUN_BRAKE = 0x9, S4ST_JUMP_SQUAT = 0xA,
    S4ST_JUMP = 0xB, S4ST_JUMP_AERIAL = 0xC, S4ST_FLY = 0xD, S4ST_FALL = 0xE, S4ST_FALL_AERIAL = 0xF,
    S4ST_FALL_SPECIAL = 0x10, S4ST_SQUAT = 0x11, S4ST_SQUAT_WAIT = 0x12, S4ST_SQUAT_F = 0x13, S4ST_SQUAT_B = 0x14,
    S4ST_SQUAT_RV = 0x15, S4ST_LANDING = 0x16, S4ST_LANDING_LIGHT = 0x17, S4ST_LANDING_FALL_SPECIAL = 0x19, S4ST_PASS = 0x71, S4ST_OTTOTTO = 0x7B,
    S4ST_OTTOTTO_WAIT = 0x7C, S4ST_CREATED = 0xFF, S4ST_ENTRY = 0x14F,
    // the hit aspect's (the MSC's status tables; claim sm4sh.status.hit-ids)
    S4ST_GUARD_ON = 0x1B, S4ST_GUARD = 0x1C, S4ST_GUARD_OFF = 0x1D, S4ST_GUARD_DAMAGE = 0x1E, S4ST_ESCAPE = 0x1F,
    S4ST_REBOUND_STOP = 0x23, S4ST_REBOUND = 0x24, S4ST_ATTACK = 0x25, S4ST_ATTACK_100 = 0x26, S4ST_ATTACK_S4_START = 0x2B,
    S4ST_ATTACK_S4_HOLD = 0x2C, S4ST_ATTACK_S4 = 0x2D, S4ST_CATCH = 0x35, S4ST_CATCH_PULL = 0x36, S4ST_CATCH_DASH = 0x37, S4ST_CATCH_DASH_PULL = 0x38, S4ST_CATCH_TURN = 0x39, S4ST_CATCH_WAIT = 0x3A, S4ST_CATCH_ATTACK = 0x3B, S4ST_CATCH_CUT = 0x3C, S4ST_CAPTURE_CUT = 0x42, S4ST_CAPTURE_DAMAGE = 0x41,
    // the common ThrowKirby (msc scripts 1135 .. 1142): the throw that carries the held fighter through the air, which Kirby's (f, b, hi), Meta Knight's
    // and Charizard's (hi) own CatchWait picks in place of Throw (claim sm4sh.throw.kirby-status)
    S4ST_THROW_KIRBY = 0xDC,
    S4ST_THROW = 0x3E, S4ST_CAPTURE_PULLED = 0x3F, S4ST_CAPTURE_WAIT = 0x40, S4ST_THROWN = 0x44, S4ST_DAMAGE = 0x45,
    S4ST_DAMAGE_AIR = 0x46, S4ST_DAMAGE_FLY = 0x47, S4ST_DEAD = 0xB1, S4ST_STANDBY = 0x14C,
    // a special's capture (the grab box's own status: Robin's Nosferatu, msc scripts 1963 .. 1967) and the jump out of it (scripts 1124 .. 1127)
    S4ST_CATCHED_REFLET = 0xF6, S4ST_CAPTURE_JUMP = 0x43,
    // pinned under Corrin's stuck lance (Dragon Lunge's hang, her 0x15D, and its kick 0x15F; sm4sh_damage.c, claim sm4sh.kamui.lance-pin)
    S4ST_KAMUI_PIN = 0x147,
    // the inhale's caught fighter (sm4sh_inhale.c; msc scripts 1867 .. 1878): pulled to the mouth, in it, swallowed
    S4ST_INHALED_PULL = 0xDF, S4ST_INHALED_EAT = 0xE3, S4ST_INHALED = 0xE2,
    // the air tether (sm4sh_tether.c; msc scripts 123 .. 146, the tether fighters' 2391 .. 2396; claim sm4sh.tether.air-statuses): the throw, the reach that
    // found a ledge, the hang and swing, the reel up to the ledge, and the hold let go of
    S4ST_AIR_LASSO = 0xF1, S4ST_AIR_LASSO_REACH = 0xF2, S4ST_AIR_LASSO_HANG = 0xF3, S4ST_AIR_LASSO_REWIND = 0xF4, S4ST_AIR_LASSO_FAILURE = 0xF5,
    // the common light item throw (msc 0x8C: Link's bomb, Robin's spent tome; run from the fighter's file, Sm4shChar.msc_own_*)
    S4ST_ITEM_THROW = 0x8C,
    // the item module's common statuses, run from every fighter's file (sm4sh_item.c; mario.mscsb's status table, scripts 1172 .. 1215, 1726 .. 1762):
    // ItemLightPickup, ItemHeavyPickup, ItemThrowDash, ItemThrowHeavy, the swings (A, the tilt, the smash's start, the smash, its hold, the dash)
    S4ST_ITEM_LIGHT_PICKUP = 0x8A, S4ST_ITEM_HEAVY_PICKUP = 0x8B, S4ST_ITEM_THROW_DASH = 0x8D, S4ST_ITEM_THROW_HEAVY = 0x8E,
    S4ST_ITEM_SWING = 0x92, S4ST_ITEM_SWING_S3 = 0x93, S4ST_ITEM_SWING_S4_START = 0x94, S4ST_ITEM_SWING_S4 = 0x95, S4ST_ITEM_SWING_S4_HOLD = 0x96,
    S4ST_ITEM_SWING_DASH = 0x97, S4ST_ITEM_SHOOT = 0x98,   // (ItemShoot: a gun's fire on the ground, PB-W-S4-ITEMS3)
    S4ST_ITEM_SHOOT_LAST = 0xA2,   // (the shoot statuses 0x98 .. 0xA2, the fire's on the move: the list ItemShoot's init writes, item_raygun_fox 1190;
                                   // the dash's 0x9D from 0x98 with the stick forward, item_raygun_miss 1320)
    // the rest of the common moveset, for play in the frontend (sm4sh_attack.c; not traced). Numbered as
    // Ultimate's FIGHTER_STATUS_KIND_* two below it from ESCAPE_F to CATCH, where the traced ids agree
    // (Attack 0x25 / 0x27, AttackS4Start 0x2B / 0x2D, Catch 0x35 / 0x37); claim sm4sh.status.more-ids.
    S4ST_LANDING_ATTACK_AIR = 0x18, S4ST_ESCAPE_F = 0x20, S4ST_ESCAPE_B = 0x21, S4ST_ESCAPE_AIR = 0x22,
    S4ST_ATTACK_DASH = 0x27, S4ST_ATTACK_S3 = 0x28, S4ST_ATTACK_HI3 = 0x29, S4ST_ATTACK_LW3 = 0x2A,
    S4ST_ATTACK_LW4_START = 0x2E, S4ST_ATTACK_LW4 = 0x30, S4ST_ATTACK_HI4_START = 0x31, S4ST_ATTACK_HI4 = 0x33,
    S4ST_ATTACK_AIR = 0x34, S4ST_ATTACK_LW4_HOLD = 0x2F, S4ST_ATTACK_HI4_HOLD = 0x32,
    // the ledge and the rebirth (the MSC's status tables; claim sm4sh.status.cliff-ids)
    // the tumble's bounce off a wall / a ceiling and the techs against them (sm4sh_wall.c; msc scripts 900 .. 912, 1705 .. 1718)
    S4ST_DAMAGE_FLY_REFLECT_LR = 0x49, S4ST_DAMAGE_FLY_REFLECT_U = 0x4A, S4ST_PASSIVE_WALL = 0x66, S4ST_PASSIVE_WALL_JUMP = 0x67, S4ST_PASSIVE_CEIL = 0x68,
    S4ST_STOP_WALL = 0x69,   // (a ground move stopped by a wall: Ike's Quick Draw; sm4sh_wall.c, msc scripts 633 / 635 / 1721)
    S4ST_DAMAGE_FALL = 0x4C, S4ST_DOWN_BOUND = 0x4D, S4ST_DOWN_WAIT = 0x50, S4ST_DOWN_WAIT_CONTINUE = 0x51, S4ST_DOWN_DAMAGE = 0x57, S4ST_DOWN_STAND = 0x54, S4ST_DOWN_ROLL = 0x55, S4ST_DOWN_ATTACK = 0x56, S4ST_SHIELD_BREAK_FLY = 0x59, S4ST_SHIELD_BREAK_FALL = 0x5A, S4ST_SHIELD_BREAK_DOWN = 0x5B, S4ST_FURAFURA_STAND = 0x5C, S4ST_FURAFURA = 0x5D, S4ST_FURAFURA_END = 0x5E, S4ST_BIND = 0x63,
    // the sleep (a sleep box, effect 9: Jigglypuff's Sing; msc scripts 843 .. 859): FuraSleepStart on the ground, FuraSleepLoop, its fall in the air, FuraSleepEnd
    S4ST_FURA_SLEEP_START = 0x5F, S4ST_FURA_SLEEP_LOOP = 0x60, S4ST_FURA_SLEEP_FALL = 0x61, S4ST_FURA_SLEEP_END = 0x62,
    // the bury (a bury box, effect 11: Villager's down smash, Wii Fit Trainer's third jab; msc scripts 1765 .. 1799): sunk, stuck, the jump out
    S4ST_BURY = 0xC2, S4ST_BURY_WAIT = 0xC3, S4ST_BURY_JUMP = 0xC4,
    S4ST_PASSIVE = 0x64, S4ST_PASSIVE_FB = 0x65, S4ST_CLIFF_CATCH_MOVE = 0x72, S4ST_CLIFF_CATCH = 0x73, S4ST_CLIFF_WAIT = 0x74,
    S4ST_CLIFF_ATTACK = 0x75, S4ST_CLIFF_CLIMB = 0x76, S4ST_CLIFF_ESCAPE = 0x77, S4ST_CLIFF_JUMP1 = 0x78,
    S4ST_CLIFF_JUMP2 = 0x79, S4ST_CLIFF_JUMP3 = 0x7A, S4ST_REBIRTH = 0xB2, S4ST_CLIFF_ROBBED = 0x108,
    // the tumble's bounce off the floor (sm4sh_wall.c; msc scripts 913 .. 917)
    S4ST_DAMAGE_FLY_REFLECT_D = 0x4B,
    S4ST_DAMAGE_FLY_ROLL = 0x48,
    S4ST_SAVING_DAMAGE = 0x139,   // the crumple of an attack of level 1 or more (Ryu's charged Focus Attack; msc scripts 2230 .. 2234)   // the tumble of a fighter on the floor launched into it (sm4sh_damage.c)
    // the trip (sm4sh_damage.c; msc scripts 1930 .. 1958): Slip (a trip of the fighter's own), SlipDamage (a hit's), SlipWait and its options
    S4ST_MISS_FOOT = 0x7D, S4ST_SLIP = 0x83, S4ST_SLIP_DAMAGE = 0x84, S4ST_SLIP_WAIT = 0x85, S4ST_SLIP_STAND = 0x86, S4ST_SLIP_ATTACK = 0x87, S4ST_SLIP_ESCAPE_F = 0x88,
    S4ST_SLIP_ESCAPE_B = 0x89,
    // the taunt, for play in the frontend (sm4sh_attack.c; not traced): Ultimate's APPEAL (0x1D7) sits between
    // STANDBY and ENTRY as 0x14D does here (claim sm4sh.status.appeal-id)
    S4ST_APPEAL = 0x14D,
    // the footstool (sm4sh_tread.c; msc scripts 1143 .. 1171): the stepper's TreadJump, the other's StepPose / StepBack on the ground,
    // StepAirPose / StepFall in the air
    S4ST_WALL_JUMP = 0x6B, S4ST_WALL_CLING = 0x6C, S4ST_WALL_CLING_WAIT = 0x6D, S4ST_WALL_CLING_OFF = 0x6E, S4ST_WALL_CLING_FALL = 0x6F, S4ST_WALL_CLING_JUMP = 0x70, S4ST_TREAD_JUMP = 0xB3, S4ST_TREAD_DAMAGE = 0xB4, S4ST_TREAD_DAMAGE_RV = 0xB5, S4ST_TREAD_DAMAGE_AIR = 0xB6, S4ST_TREAD_FALL = 0xB7,
    // Donkey Kong's cargo carry (sm4sh_cargo.c): the held fighter's common statuses (msc scripts 1670 .. 1696), and his own,
    // past his specials (donkey.mscsb, statuses 0x160 .. 0x16E: scripts 2362 .. 2424; claim sm4sh.donkey.cargo-statuses)
    S4ST_SHOULDERED_START = 0xBF, S4ST_SHOULDERED = 0xC0, S4ST_SHOULDERED_THROWN = 0xC1,
    S4ST_DK_SHOULDER_START = 0x160, S4ST_DK_SHOULDER_WAIT = 0x161, S4ST_DK_SHOULDER_WALK = 0x162, S4ST_DK_SHOULDER_TURN = 0x163,
    S4ST_DK_SHOULDER_JUMP_SQUAT = 0x164, S4ST_DK_SHOULDER_JUMP_SQUAT_B = 0x165, S4ST_DK_SHOULDER_JUMP = 0x166,
    S4ST_DK_SHOULDER_FALL = 0x167, S4ST_DK_SHOULDER_LANDING = 0x168, S4ST_DK_SHOULDER_PASS = 0x169, S4ST_DK_SHOULDER_THROW_F = 0x16B, S4ST_DK_SHOULDER_THROW_LW = 0x16E,
};

// Status flags (0x21000000 | bit) the game scripts set, instance flags, transition terms.
// (0xD..0xF are the MSC's status flags 0x2100000D..F, whose meaning depends on the status: the turn's
// "turn dash" and "turned" marks, RunBrake's script flags; JumpSquat's 0xD is the button jump.)
enum { S4_SF_DIVE = 1, S4_SF_JUMP_MINI = 3, S4_SF_RUN_FALL = 6, S4_SF_0D = 0xD, S4_SF_0E = 0xE, S4_SF_0F = 0xF,
       S4_SF_JUMP_BUTTON = S4_SF_0D, S4_SF_TURN_DASH_DUE = 0x11, S4_SF_STOP_START = 0x1E };
enum { S4_IF_RUN_FALL = 1 << 0 };
enum { S4_TERM_DASH_TO_RUN = 1 << 0 };
// (the status flags past 31 aren't kept: sm4sh_msc_sys.c sets only k < 32; reading one shifted a u32 past its width, UB that read bit n & 31
// instead: Ryu's jab window 0x25 read flag 5, smfuzz sanitizer pass)
// A throw's status: the common Throw, or ThrowKirby (the carrying throw), both holding the fighter until the throw's hit lets it go
static inline bool sm4sh_throwing(s32 s) { return s == S4ST_THROW || s == S4ST_THROW_KIRBY; }
static inline bool sm4sh_sflag(const Sm4shExt *x, int b) { return b >= 0 && b < 32 && ((x->sflag >> b) & 1); }
static inline void sm4sh_sflag_set(Sm4shExt *x, int b, bool v) { if (b < 0 || b >= 32) return; if (v) x->sflag |= 1u << b; else x->sflag &= ~(1u << b); }

// --- the runtime ---------------------------------------------------------------------------------------
// InputRaw.stick_x/y carry the input source's stick (the GamePad's, already processed by the game's
// pad code) in units of 1/10000; buttons are SM_BTN_*.
#define SM4SH_STICK_UNIT 10000
f32 sm4sh_pad_stick_value(s16 raw);
u32 sm4sh_pad_buttons(const InputRaw *raw, u32 flick_jump_bit);
void sm4sh_pad_clear_commands(Entity *e);
// The command life (claims sm4sh.input.commands, sm4sh.input.buffer-option): fighter_param_common 0 (11: a command shows on its
// press's tick and the nine after, the game's 10-frame buffer), or the player's buffer frames N (SmInputOpts.buffer,
// research/ui/controls_plan.md §4.4) as N + 1. Every command, word and trigger the pad makes lives this long.
u8 sm4sh_cmd_life(const World *w, const Entity *e);
Entity *sm4sh_spawn_fighter(World *w, CharId chr, s32 port, Vec3 pos, s32 facing);
// A fighter entering as the match does: created (status 0xFF, airborne) until the harness
// requests the entry.
Entity *sm4sh_spawn_created(World *w, CharId chr, s32 port, Vec3 pos, s32 facing);
void sm4sh_change_status(World *w, Entity *e, s32 status);
// A smash's charge's motion (AttackS4Hold / AttackHi4Hold / AttackLw4Hold) for its hold status, -1 for another: the sim keeps the start motion
// at rate 0 and plays the hold motion's sound and effect scripts on the charge's own frame, Sm4shExt.status_age (claim sm4sh.smash.hold-motion)
// The charge's own frame: the status's ticks less those a hit's stop held (sf[1]; R7-S4-OLIDIDDY, pk_latch_attack: a latched Pikmin's
// bite on Fox at the charge's frame 11, a 3-tick stop, holds its frame two ticks, 11 11 11 12, and the smash's damage is the 16-tick
// charge's 18.59, not 18.82; claim sm4sh.smash.hold-stop)
static inline u32 sm4sh_smash_hold_frame(const Sm4shExt *x) { return x->status_age - (u32)x->sf[1]; }
s32 sm4sh_smash_hold_motion(s32 status);
void sm4sh_change_motion(World *w, Entity *e, s32 kind, f32 frame, f32 rate);
void sm4sh_motion_blend_frames(World *w, Entity *e, u8 frames);   // (a change_motion's own blend frames when its motion's vl has none)
// A smash's init (AttackS4 / Hi4 / Lw4): status flag 0x1C, the script run again from its frame when it tests the flag (sm4sh_game.c).
void sm4sh_smash_flag(World *w, Entity *e);
// The same; blend = false changes without the motion blend (a walk speed class change keeps the phase).
void sm4sh_change_motion_ex(World *w, Entity *e, s32 kind, f32 frame, f32 rate, bool blend);
// MotionModule::change_motion_inherit_frame from the MSC: the scripts start at the frame without running what lies before it
void sm4sh_change_motion_inherit(World *w, Entity *e, s32 kind, f32 frame, f32 rate);
void sm4sh_motion_advance_now(World *w, Entity *e);
// The motion's frame advance (scripts, root motion), for a frame run outside act.
void sm4sh_motion_advance(World *w, Entity *e);
// The spawn's init on an entity in place (its chr, port, position and facing set).
void sm4sh_fighter_reinit(World *w, Entity *e);
// Rosalina's Luma, a companion body (sm4sh_tico.c): GameModule.bodies; its own frame in place of the
// common one; Rosalina's part of it at the start of her act.
u32 sm4sh_bodies(s32 kind, SmBodySpec *out, u32 max);
bool sm4sh_is_tico(const World *w, const Entity *e);
// The act-out rules (rule.act.*, the rhythm fight's mode; sm4sh_status.c): a lag status left on a new input from its rule's frame, through Wait's
// groups on the ground or Fall's in the air; with World.rules.turbo & 4 (Turbo-always) a common normal at any frame too. sm4sh_act_window: would a
// new input leave e's status now; sm4sh_act_cancel (collide, before the status's main): one did; sm4sh_act_cancels: how many since the process
// began (statistics only).
bool sm4sh_act_window(const World *w, const Entity *e);
bool sm4sh_act_cancel(World *w, Entity *e);
u32 sm4sh_act_cancels(void);
void sm4sh_tico_act(World *w, Entity *e);
void sm4sh_tico_move(World *w, Entity *e);
void sm4sh_tico_collide(World *w, Entity *e);
void sm4sh_tico_owner(World *w, Entity *lead);
// The trace (sm4shsim `bodies`): whether a Luma is in play, and its row in the items (the game's kind 154, id 0)
bool sm4sh_tico_listed(const World *w);
void sm4sh_tico_trace_row(const World *w, FILE *o);
const char *sm4sh_status_name(s32 status);

// A fighter's MSC work variables by id (claim sm4sh.msc.work-ids), the stores the ACMD conditions read
// (sm4sh_msc_sys.c).
bool sm4sh_work_flag(World *w, Entity *e, u32 id);
void sm4sh_work_flag_set(World *w, Entity *e, u32 id, bool v);
s32 sm4sh_work_int(World *w, Entity *e, u32 id);
void sm4sh_work_int_set(World *w, Entity *e, u32 id, s32 v);
f32 sm4sh_work_float(World *w, Entity *e, u32 id);
void sm4sh_work_float_set(World *w, Entity *e, u32 id, f32 v);
void sm4sh_work_ifloat_set(World *w, Entity *e, u32 id, f32 v);   // an instance float 0x000000nn, whatever the status (sm4sh_msc_sys.c)
// The fighters' meters the game's own code keeps (sm4sh_meters.c, claims sm4sh.meter.*): Lucario's aura (a power factor on his hits), Little
// Mac's power meter and Cloud's Limit gauge (instance float 0x2F, filled by the damage taken and dealt; Cloud's by Limit Charge too).
#define S4_METER_FLOAT 0x2Fu   // the meter's work id (an instance float)
f32 sm4sh_meter_power(World *w, const Entity *atk);
void sm4sh_meters_damage(World *w, Entity *vic, Entity *atk, f32 taken);
f32 sm4sh_monado_fp(const World *w, const Entity *e, u32 field);   // Shulk's art's factor on a fighter_param field (sm4sh_monado.c)
f32 sm4sh_monado_dealt(const World *w, const Entity *atk);
f32 sm4sh_monado_taken(const World *w, const Entity *vic);
f32 sm4sh_monado_kb(const World *w, const Entity *atk, const Entity *vic);
bool sm4sh_monado_press(World *w, Entity *e);
s32 sm4sh_monado_tick(World *w, Entity *e);
f32 sm4sh_fp_plain(const World *w, const Entity *e, u32 field);   // sm4sh_fp without the art's factor
f32 sm4sh_slow_now(const Entity *e);   // the fighter's rate this tick (1, or 1/8 in Witch Time's slow: sm4sh_slow.c)
// Bayonetta's Bullet Arts on her jabs and her After Burner Kick's uses in the air (sm4sh_guns.c)
bool sm4sh_guns_cmd(World *w, Entity *e, ScriptThread *th, u32 opcode, const u32 *args, u32 nargs);   // her gun commands and the hold frame's ON_FLAG; true: taken
void sm4sh_guns_after_script(Entity *e);   // after the game thread's step
void sm4sh_guns_step(World *w, Entity *e);   // each tick, before the motion's advance: the hold, the shots
bool sm4sh_guns_used(const Entity *e);       // this jab held its guns (a held button no longer goes on with the series)
void sm4sh_guns_status_change(World *w, Entity *e, s32 old, s32 status);
void sm4sh_guns_tick(World *w, Entity *e);   // each tick before the mains (the air kick's takeoff count)
f32 sm4sh_weave_share(const World *w, const Entity *e);   // Bayonetta's suit's share at this tick (1 the suit, 0 bare; Sm4shExt.weave_t0)
bool sm4sh_meter_float(const World *w, const Entity *e);   // instance float 0x2F is this fighter's meter
s32 sm4sh_meters_tick(World *w, Entity *e);   // a status to begin now, or -1
void sm4sh_meters_limit_end(World *w, Entity *e);   // Cloud's Limit specials' game-script command unk_67E8E687 (claim sm4sh.cloud.limit-aura-end)
s32 sm4sh_lance_tick(World *w, Entity *e);    // Corrin's lance meeting the stage: SpecialSWall to begin now, or -1 (sm4sh_lance.c)
bool sm4sh_orbitars_up(const World *w, const Entity *e);   // Pit's / Dark Pit's Guardian Orbitars hold: they take melee hits while they have hit points
bool sm4sh_orbitars_spheres(const World *w, const Entity *e, Vec3 out[2], f32 *radius);   // the two orbitars (a front one and a back one)
void sm4sh_orbitars_hit(World *w, Entity *e, f32 dealt);   // a hit's damage taken off their hit points
void sm4sh_orbitars_stop_tick(World *w, Entity *e);   // a tick of the fighter's stop: emptied orbitars are put away (the shield off)
bool sm4sh_meters_charging(const World *w, const Entity *e);
f32 sm4sh_meters_fp(const World *w, const Entity *e, u32 field);   // Cloud's Limit's factor on a fighter_param field (1 otherwise)   // in Limit Charge's loop (it ends at the full gauge)
void sm4sh_meters_rebirth(World *w, Entity *e);
s32 sm4sh_meter_motion(const World *w, const Entity *e, s32 kind);   // the motion a change asks for, as the meter makes it
// ACMD conditions (sm4sh_acmd_cond.c): a test op (SM4SH_SOP_TEST) stores its result in the thread; an IF op
// returns SM_SOP_NEXT to run its block or its false target; a variable op (SM4SH_SOP_VARIABLE) is applied
// (true when handled). `args` are script_flow's: [0] opcode, [1] target, then the parameters.
void sm4sh_acmd_test(World *w, Entity *e, ScriptThread *th, const u32 *args, u32 nargs);
u32 sm4sh_acmd_if(const ScriptThread *th, const u32 *args, u32 nargs);
bool sm4sh_acmd_variable(World *w, Entity *e, const u32 *args, u32 nargs);
// The same tests read-only, for the effect and sound scripts: `args` as above. Float_Compare's type 0 is the facing (claims
// sm4sh.fx.cond-facing, sm4sh.acmd.cond-facing). False with *known false for a test whose meaning isn't known.
bool sm4sh_acmd_peek(const World *w, const Entity *e, const u32 *args, u32 nargs, bool *known);
bool sm4sh_acmd_peek_if(bool cond, const u32 *args, u32 nargs);
void sm4sh_acmd_momentum_apply(World *w, Entity *e);
bool sm4sh_acmd_kinetic(World *w, Entity *e, u32 opcode, const u32 *args, u32 nargs);   // sm4sh_acmd_s428.c: the game script's momentum commands
#define S4_PIKMIN_FOLLOW 3.6F   // where the stub Pikmin waits behind the fighter (sm4sh.pikmin.path)
#define S4_PIKMIN_HOLD 8.0F   // where the stub Pikmin holds a grabbed fighter in front of Olimar (sm4sh.pikmin.catch-timeline)
