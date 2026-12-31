// brawl_enemy.h — the Subspace Emissary's enemies (research/brawl/subspace.md), the plain Primid first: the importer (the enemy's subactions, hitboxes,
// parameters and, for a match, its scripts translated for the core script VM), the hit / hit-point rule, and the enemy's state. The behaviour (statuses,
// AI, motions, sounds, effects) runs from the enemy's own scripts in brawl_enemy_psa.c (subspace.md §10); the entity is brawl_art_enemy.c.
//
// Data (claims brawl.enemy.*): stage/adventure/adventure_common.arc holds the Primid as ARC children
//   index 46  "EnmPrim"       one moveset-format child (a Sakurai archive: the enemy's subactions, their scripts, the AI / status scripts)
//   index 47  "EnmPrimBrres"  111 children: group 1 effects ("ef_prim"), model (type 2), textures (3), 70+ CHR0 motions (type 4)
// (enemy kind N's pair is 2N / 2N + 1; the Primid is kind 23, emPrim's soKindInfoGeneric<1, 23>). The archive's data header starts as a
// fighter's does (word 0: subaction flags {u8 blend, u8 flags, u16, u32 name}), so the subaction names, flags and per-subaction main scripts
// are read as a fighter's are; the hitboxes come from the main scripts' Offensive Collision events (06 00, the layout brawl_hit.c set_hitbox
// reads).
//
// Everything here is from the user's own extracted files: the importer reads them at run time into the plain struct below; extracted assets
// may also be committed in the repo.
#pragma once
#include "brawl_arc.h"
#include "brawl_disc.h"
#include "sm_script.h"
#include "sm_types.h"

#define BEN_MAX_SUB 128
#define BEN_MAX_HB 10   // (Tabuu's GigantAttack puts up two sets of five: his beams and the hand, at frames 0 and 72)
#define BEN_TRACK 16   // frames of a hitbox's posed place kept (from its first frame)
#define BEN_TN 256     // frames of a moving motion's TransN travel kept (BrawlEnemySub.tn; a longer one moves by its mean travel)
#define BEN_MAX_HURT 12  // hurt parts kept (HitDataSet; Tabuu has 10, the Primid 5)

typedef struct BrawlEnemyHb {
    s16 frame;                  // the subaction frame the hitbox appears on (sum of the script's timers before it)
    s16 end;                    // the frame it goes off (06 03 / 06 04 later in the script), 0: the end of the subaction
    s16 bone, angle;
    s32 id;
    f32 damage, kbg, bkb, wkb, radius;
    f32 shield;                 // an 06 19's value argument 23: the damage added on a shield (claim brawl.enemy.hitbox-shield); 0 for 06 00
    f32 per_d[4];               // an 06 19's growth with the level's D: damage, kbg, bkb, wkb + per_d[k] * D, then truncated (brawl_enemy_hb_power); 0 for 06 00
    f32 off[3];                 // bone-local offset
    u32 flags;                  // 06 00 argument 12 (element bits 0-4, ground 16, air 17, clank 27); an 06 19's hit sound as 06 00's bits (level 6-7, type 9-13)
    // The hitbox's centre in the model's space (the enemy's feet at the origin, facing +z) on each frame it is up, from `frame`: the bone of the enemy's skeleton
    // posed by the subaction's motion with the offset on its axes, as the game places a hit part (brawl_hit.c hitbox_centre). ntrack 0: not posed (no model).
    u8 ntrack;
    u8 group;                   // an 06 19's second argument: the hit group (a victim takes one hit per group a frame: Tabuu's SparkBit body, group 1, lands with a bracelet)
    f32 hl_mul;                 // an 06 19's argument 19: the hitlag multiplier (Tabuu's MachineGun 0.5, SparkBit's bracelets 0.6; the game's trace logs both)
    u8 rehit;                   // an 06 19's argument 36: the rehit rate, motion frames between hits on one victim (0: once): Tabuu's MachineGun 5, SparkBit's spark 12, the
                                // teleport strike 15 (the game's recording: Sonic hit every 5 frames plus the hitlag; claim brawl.enemy.rehit)
    // A line (an 06 19 whose value argument 43 is set: Tabuu's GigantAttack beams, bones 97..100, size 0.05): the hit part runs from the bone to the offset's end,
    // the game's previous place held at the bone (the probe's pos_prev, 116..120 units from pos, the offset's length; claim brawl.tabuu.giant-beams). A line is
    // kept in the long-track block over its whole time (lines are up 70..100 frames a set): its `nltrk` places, then as many of the bone's (forward [2], up [1]).
    u8 line;                    // bit 0: a line (value argument 45); bit 1: one that hits once (argument 43, the Gigant beams); bit 2: no hitlag for its attacker (argument 42)
    f32 trk[BEN_TRACK][3];
    // A blow up longer than BEN_TRACK frames (or a line), for a kind with posed hurt parts (Tabuu: his boomerang flies out 290 units over 90 frames, his ArmBlade
    // sweeps 145): its whole track, a place every frame from `frame`, in the data arena's long-track block (BrawlEnemyData.ltrk_at) from entry `ltrk`, `nltrk` of
    // them; 0: none
    u16 nltrk;
    u32 ltrk;
    // A blow on a bone under a program node (Tabuu's SparkBit bits, BrawlEnemyData.prog_node): its long track holds the bit's place in the program nodes' parent's
    // frame (PRX's parent, at the model's scale) and then that parent's places; prog_m the parent's axes (rows: its x, y, z) at the blow's first frame. The step turns the
    // place by the attack's draw (BrawlEnemy.prog) through them (brawl_enemy_hitboxes). prog 0: an ordinary blow
    u8 prog;
    f32 prog_m[9];
} BrawlEnemyHb;

// A weapon descriptor (IC-Basic 44028 + k, k 0..3: data root word 8 plus 0x13b0 + 0x7c k; 31 words; the 65 0E event asks for one, m41:3091c / 47470 / 47a2c / 404f0 / 40610
// read it; claim brawl.enemy.weapon-descriptor). Words: 1 the model (the Brres's group 10 + it; 0xFFFF none: the flames), 3 the slot the 6E messages name, 4 the life in
// frames, 5 the model's scale, 6 the activation script (the weapon's hitbox), 7 the bone it appears on and 24 / 25 its offset in that bone's frame, 9 four flag bytes,
// 14..17 the speed as two ranges {lo, lo per D, hi, hi per D} and 18..21 the launch angle the same (degrees; 0 along the facing, 90 up), 22 the acceleration along that
// direction, 28 the anim-cmd pack (its entries' scripts).
#define BEN_WPNS 4
typedef struct BrawlEnemyWpn {
    u8 valid;                   // life > 0 (a descriptor the scripts can ask for)
    u8 flags[4];                // word 9's bytes (the weapon's 21ba / 21bb / 21b6 / 21b7: byte 1 ends it on touching the floor, byte 3 turns the model to its travel)
    s16 model;                  // word 1
    s16 bone;                   // word 7
    s32 slot, life;
    f32 scale, off[2], spd[4], ang[4], acc, grav;   // (acc along the throw's direction, word 22; grav on the vertical speed, word 23)
    ScriptId act;               // the activation script (its 06 19 is the weapon's hitbox: hb[])
    ScriptId pack[9];           // the anim-cmd pack's entries 0..8 (the procs run them: brawl_enemy_wpn_pack / brawl_enemy_wpn_proc_end), 0 none
    u8 nhb, _pad[3];
    BrawlEnemyHb hb[2];
    // Tabuu's bullets (the procs wnemTabooProc::BodySplitBulletFly 32 / Explosion 33 and CometBulletFly 34 / Explosion 35, m41:6721c..673e4; claim
    // brawl.tabuu.split-bullets): word 29 names an IC-Basic block (44067 for the split's clones and the comets) of {burst frames, burst script, comet life, comet
    // burst frames, comet burst script}; xlen / xsc / xhb are its bursts (0 the split's, 1 the comet's: the script, its 06 19, how long it lasts), clife the comet's life.
    // inert: the activation's 06 10 (an attack collision that touches without hitting: the split clone bursts on a fighter it meets), its radius; bottom: the ground
    // shape's (word 13) depth under the centre, where the floor stops it
    s16 xlen[2], clife, _xpad;
    ScriptId xsc[2];
    BrawlEnemyHb xhb[2];
    u8 nxhb[2], _xpad2[2];
    f32 inert, bottom;
} BrawlEnemyWpn;

typedef struct BrawlEnemySub {
    char name[28];             // the subaction's animation name without the "EnmPrim" prefix ("Wait1", "Punch")
    u8 blend, flags;            // subaction flags entry
    s16 nframes;                // the CHR0's frame count (0: no motion of that name)
    s16 clip;                   // index of the CHR0 among the brres's motions, -1 none
    f32 move_z;                 // a motion that moves the character (flag 0x04: Walk, Run, Push): TransN's forward travel per frame over the motion, from the CHR0
    // its TransN travel along the stride from frame 0 at each whole frame (forward positive; ntn frames, 0: none kept), so the step follows the motion's own shape: the
    // Ticken's Tackle stands 45 frames and then charges (PB-M-SSE-NEXT; claim brawl.enemy.transn-curve)
    u16 ntn, _pad3;
    // A kind with posed hurt parts (Tabuu): a moving motion's whole TransN path, forward and up, a place every frame in the data arena's long-track block
    // (BrawlEnemyData.ltrk_at; [k][0] forward, [k][1] up, from frame 0), `nltn` of them from entry `ltn`; 0: none (the forward curve `tn` or the mean travel moves it).
    // His ArmBlade swoops from (128, 50) down to y 8 and up again across the arena, the game's recording (claim brawl.tabuu.transn-path)
    u16 nltn;
    u32 ltn;
    f32 tn[BEN_TN];
    u8 nhb, _pad;
    BrawlEnemyHb hb[BEN_MAX_HB];
    // the subaction's scripts as core scripts (MatchAssets ids; 0 none, and always 0 outside a match: brawl_enemy_load_scripts): header tables 10 (main: hitboxes),
    // 12 (a second main thread: the frame rate, the Big Primid's body hitbox), 13 (graphic effects), 16 (sounds); claim brawl.enemy.script-tables. fx2: table 15, a second
    // effect thread (the Roturret's sights, the Autolance's Wait exhaust; PB-M-SSE-NEXT)
    ScriptId main, aux, gfx, sfx, fx2;
    // the 65 0E events of the main script (a weapon asked for, in order; claim brawl.enemy.weapon-spawn): the frame it runs on, the descriptor (0..3) and the place it appears at,
    // the descriptor's bone with its offset posed by the motion at that frame (the model's space, as the blows' tracks are); BEN_WSP max
    u8 nw, _pad2[3];
    u8 wdesc[4];
    s16 wfr[4];
    f32 wpos[4][3];
} BrawlEnemySub;

// An AI record (data root word 22; emAIModuleImpl's entries, m41:29008 / m41:2a500 / m41:2a630): the arbitration's priority (the status module's window picks the records
// in play: [-50, 250] normally), the target slots it answers (bit s: slot s, 0..3 the fighters, 4 the enemy itself; bit 8: the slot the AI is locked on), the check script
// (sets RA-Bit 4 to fire; RA-Basic 0 holds the slot), the exec script and the status it asks for (-1: the exec's own transition terms decide), whether it is enabled at
// creation, and whether firing locks the AI on that record and slot (its current target). claim brawl.enemy.ai-records
#define BEN_MAX_STATUS 96
#define BEN_MAX_AI 96
typedef struct BrawlEnemyAI {
    s32 prio;
    u32 slots;
    ScriptId check, exec;       // 0: none (a check that is none never fires: the code fires such records)
    s16 status;
    u8 on0, lock;
} BrawlEnemyAI;

// A weighted switch table (Switch 1000 IC-Basic 44000 + k, m41:2988c): entry i's weight is base + scale * D (LA-Float 12), or what its script leaves in RA-Float 0.
#define BEN_ANG_GRAVITY 35790.0F   // a kinetic record's direction word (claim brawl.enemy.kinetic / travel-gravity): 35790 down (a gravity), 35789 the travel, 35791 keep
#define BEN_SW_TABLES 72
#define BEN_SW_MAX 8
typedef struct BrawlEnemySwitch {
    s32 base[BEN_SW_MAX];
    f32 scale[BEN_SW_MAX];
    ScriptId script[BEN_SW_MAX];
} BrawlEnemySwitch;

#define BEN_PATH_MAX 512        // the most frames of a motion path kept (the level files' longest is 479)
#define BEN_NPARAM 45           // the word 7 block's words (0..44; word 45 on is the subaction-name strings)
#define BEN_NOWN 44           // the enemy's own value block: 0xB0 bytes of floats (ids 3047..3059, 3070)
#define BEN_NCOMMON 68          // EnmCommon's value block: 0x110 bytes of floats (emValueAccesser ids 3000..3072 index it by byte offset, see brawl_enemy_common)
// The parameter block's named words (claims brawl.enemy.hp, brawl.enemy.params; the Primid's value in brackets):
//   0  hp base [10]: the enemy's hit points at tier 0; -1 makes it unhurtable by damage (m41:3e50: VAL[3060])
//   1  hp per tier unit [1.4]: HP = word0 + word1 * D (m41:3e50: VAL[3061]); D is the difficulty table's entry, `hp_tier[difficulty][tier]` (m41:3678)
//   2..9  the AI's action-choice weights, one per switch slot (m41:29008: IC[43032] indexed by slot, chosen by randi over the sum) [25 10 20 8 15 0 0 0]
//   43 / 44  the flinch limit: a hit whose knockback is at most word43 + word44 * D only flinches (m41:11b48: IC[43037]) [13, 0.9]
enum { BEN_P_HP = 0, BEN_P_HP_SCALE = 1, BEN_P_AI_WEIGHT = 2, BEN_P_FLINCH = 43, BEN_P_FLINCH_SCALE = 44 };
#define BEN_TABUU_SPARKBIT 24   // Tabuu's SparkBit status (research/brawl/tabuu.md section 3)
#define BEN_PROG 3              // program-node sets of a model (Tabuu's three SparkBit bits)
#define BEN_PROG_TMUL 2.0F      // the bits' orbit: twice their motion's MTBit translation (the game's recording: 2.00 +- 0.05; claim brawl.tabuu.sparkbit-orbit)
typedef struct BrawlEnemyData {
    // the kinetic parameter records 14.. (66 xx's second argument; IC 44000, data root word 8, 64 bytes each up to IC 44001's table: 54 for the Primid; m41:15964 / 1b0c0):
    // words 0 type, 1 speed, 3 acceleration, 5 / 7 the speed's floor and ceiling, 9 the direction in degrees; 35791 (and 35788..35790) leave a value as it is
    u32 nkin;
    f32 kin[56][10];
    s32 ici[8];                 // IC-Basic 24000..24007: the class's integer constants (its accessor's getConstantInt: brawl_enemy_acc.c)
    f32 icf[16];                // IC-Basic 4000..4015 (a class has up to 9; the Primid's: IC-Basic 4000..4008: the Primid's float constants (emPrimParamAccesser m41:41628: data root word 8 + 0x1330..; 4002 the brake distance 25, 4003 90, 4006 the motion rate 1.1)
    s32 kind;                   // the enemy kind (IC-Basic 21007, [Enemy+0xac]: 23 the Primid, 28 Metal, 31 Big, ...)
    u32 nsub;
    f32 param[BEN_NPARAM];      // the header's word 7 block (the enemy's float parameters; the named words above, the rest mostly unnamed)
    f32 common[BEN_NCOMMON];    // EnmCommon's value block (shared by every enemy)
    // the enemy's own value block (header word 6, the data's first 0xB0 bytes: emValueAccesser ids 3047..3059 and 3070, m41:22480 [resource+0x24]); the Primid's:
    // 3050 the knockback scale [1; the Big Primid 0.35], 3051 the kill blow's reaction frames [120], 3052 its speed scale [0.7], 3049 LA-Float 6's first value [0]
    f32 own[BEN_NOWN];
    f32 hp_tier[5][15];         // EnmCommon's difficulty table (IC 43002): [SSE difficulty 0..4][the placement's tier 0..14]
    BrawlEnemySub sub[BEN_MAX_SUB];
    // the statuses' scripts (data root words 21 / 19 / 20: run at the change, the status's per-frame loop, run when it ends) and the AI (word 22), in a match only
    u32 nstatus, nai;
    ScriptId st_init[BEN_MAX_STATUS], st_proc[BEN_MAX_STATUS], st_exit[BEN_MAX_STATUS];
    // each status's situation (data root word 9: 16-byte descriptors, word 3's top nibble; soStatusModuleImpl::changeStatus reads [desc+0xc] >> 28): 0 a ground status,
    // refused while the enemy is in the air; else one the air allows (the Fall, the air reactions). Read at load (no match needed). claim brawl.enemy.status-situation
    u8 st_sit[BEN_MAX_STATUS];
    // the descriptor's word 3 whole: bit 1 the status takes part in the jostle (soJostleModuleImpl::notifyEventChangeStatus, claim brawl.jostle.status; brawl.enemy.jostle)
    u32 st_word3[BEN_MAX_STATUS];
    BrawlEnemyAI ai[BEN_MAX_AI];
    // the statuses the common AI checks send it to, read from its records (the check named CommonAICheckDamageGround / DamageAir / Death / AreaOut): each kind numbers its own
    // (the Primid 2 / 3 / 5 / 6, the Goomba 0 / 1 / 3 / 4); -1 none. Set when the scripts are loaded
    s16 st_dgnd, st_dair, st_death, st_area;
    s16 st_bullet, _pad_st;     // the bullet status (CommonAICheckDamageBullet's record: the kill blow's flight as the attacker's team), -1 none
    BrawlEnemySwitch sw[BEN_SW_TABLES];   // IC-Basic 44000 + k (emPrimParamAccesser m41:4175c: data root word 8 + its offsets)
    // the same tables' first four words as a range record: {base, per D} (65 08 / 65 09: m41:6660 / 6724) or {low, low per D, high, high per D} (65 06 / 65 07: m41:67c0 / 68ec)
    f32 rng[BEN_SW_TABLES][4];
    BrawlEnemyWpn wpn[BEN_WPNS];          // the weapons it throws (IC-Basic 44028..44031): the Boom, Fire and Scope Primids'
    // each weapon slot's table (descriptor k is IC-Basic 44000 + wpn_tab[k]; 0xFF none): the Primid's class 28..31, another class's the tables its scripts' 65 0E name (the
    // Spaak's 7..9; PB-B-SSE10, claim brawl.enemy.weapon-tables)
    u8 wpn_tab[BEN_WPNS];
    // the target-search units (TargetSearch.isFoundTarget(unit, slot): data IC-Basic 44002, 8 words each {id, -1, -1, -1, radius, offset, flag, -1.0}; claim brawl.enemy.search-units):
    // the int is the unit's search interval in frames (soTargetSearchUnit::initInterval, m41:289d4: int + float * D, su_intk the float); the shape is a collision area the
    // data names (not read). With an interval the unit finds its target only on the frames its counter is 0 (claim brawl.enemy.search-interval)
    u8 nsu;
    s16 su_int[16];
    f32 su_intk[16];
    s16 su_id[16];              // each unit's area id (44002's word 0); the area is the record (id - 6) of IC-Basic 44001 below
    // the enemy's own collision areas (IC-Basic 44001: 36-byte records for the areas 6.. of its area module; ids 0..5 are built in; emAreaModuleImpl m41:2343c / 23328,
    // soAreaInstance::update 0x807B1800; claim brawl.enemy.area-records): an axis-aligned box of size w x h centred (x * facing, y) from the enemy's position when the
    // shape is 0 (a circle of radius w when 1); w / h gain wk / hk times LA-Float[12]. group 11: the target-search areas, 13: the stomp area, 14: a body area
    u8 narea;
    struct { u8 group, shape; f32 x, y, w, h, wk, hk; } area[16];
    // the motion path a generator gives its flier (GEG1 +0x06: a path model of the level, `path_locator`'s translation at each frame of its CHR0; claim brawl.enemy.path-model).
    // The level file the kind's archive comes from is read for it; a kind it names none for gets a synthetic sway (path_level 0). path_loop: the animation loops
    u16 npath;
    u8 path_loop, path_level;
    f32 path[BEN_PATH_MAX][2];
    // The hurt parts (the archive's HitDataSet section, its first {list, count} pair: 32-byte records as a fighter's misc-section hurtboxes, offset, stretch, radius, the
    // bone in the flags' bits 7..; claim brawl.enemy.hurt-parts). Read for every kind; only a kind with posed parts (hurt_at) is hit through them (brawl_enemy_hurt_posed):
    // Tabuu's 10 capsules. The others keep their fitted box (brawl_art_enemy.c ENEMY_BOX_W).
    u8 nhurt, _pad_h[3];
    struct { s16 bone, _pad; f32 a[3], b[3], radius; } hurt[BEN_MAX_HURT];
    // the parts posed by every subaction's motion (the data arena: BrawlEnemyHurtPose[nhurt] per sample, a sample every BEN_HURT_STEP frames from frame 0, the same
    // rest root as the blows' tracks), hurt_sub[i] the subaction's first sample, hurt_nsmp[i] its count. 0: not posed
    u32 hurt_at;
    u32 ltrk_at;                // the long blow tracks (BrawlEnemyHb.nltrk): f32[3] places in the data arena, 0 none
    u32 hurt_sub[BEN_MAX_SUB];
    u16 hurt_nsmp[BEN_MAX_SUB];
    // The model's program nodes (Tabuu's SparkBit bits A..C, found by name: PRXBit?N, PRZBit?N, MTBit?N; -1 none): the code turns the first two by BrawlEnemy.prog
    // and the bits orbit at twice their motion's MTBit translation (claim brawl.tabuu.sparkbit-orbit). nprog 0: a kind without them
    u8 nprog, _pad_p;
    s16 prog_node[BEN_PROG][3];
} BrawlEnemyData;

// A posed hurt part (brawl_enemy_load_ex's out): its two ends in the model's space (forward = the model's +z, up = y) and its radius, at the model's scale,
// fixed point: ends in 1/16 units, the radius in 1/256
typedef struct BrawlEnemyHurtPose {
    s16 a[2], b[2];
    u16 r;
} BrawlEnemyHurtPose;
#define BEN_HURT_STEP 2
// The posed parts of a load (brawl_enemy_load_ex): `n` poses, heap (the caller frees `pose`); the match puts them in the data arena and sets hurt_at.
typedef struct BrawlEnemyHurtOut {
    BrawlEnemyHurtPose *pose;
    u32 n;
    f32 (*ltrk)[3];             // the long blow tracks (BrawlEnemyHb.ltrk), heap; the match puts them in the data arena and sets ltrk_at
    u32 nltrk;
} BrawlEnemyHurtOut;

// The enemies a match holds (the data arena's BRAWL_WORD_ENEMY): up to BEN_KINDS kinds, each its own BrawlEnemyData. A kind list (MatchKey.enemies, the debug spawn) is
// BEN_KINDS bytes in order, each a kind + 1 (kind 0, the Goomba, would read as the end; the placement variants, BEN_PLACED + k, fit a byte too); a 0 byte ends the list,
// so an all-zero list (a key built with a memset) holds none. BEN_KINDS covers every kind kBrawlEnemyNames names (25) with room for `kN` kinds beside them.
#define BEN_KINDS 32
typedef struct BrawlEnemySet {
    u32 n;
    s32 kind[BEN_KINDS];
    u32 at[BEN_KINDS];          // DataAddr of each kind's BrawlEnemyData
} BrawlEnemySet;
static inline s32 ben_list_kind(const u8 *list, u32 i) { return i < BEN_KINDS ? (s32)list[i] - 1 : -1; }   // -1: past the end
static inline u32 ben_list_len(const u8 *list)
{
    u32 n = 0;
    while (n < BEN_KINDS && list[n]) n++;
    return n;
}
static inline bool ben_list_add(u8 *list, s32 kind)   // false: the list is full or the kind doesn't fit a byte
{
    u32 n = ben_list_len(list);
    if (n >= BEN_KINDS || kind < 0 || kind > 254) return false;
    list[n] = (u8)(kind + 1);
    return true;
}
// brawl:random's draw (the debug spawn): which of a list's `n` kinds enemy number `i` is, from the match seed and the app's draw seed alone (no World stream, as the
// spawn's positions are), so every run and a rollback's resim make the same wave.
static inline u32 ben_draw(u32 match_seed, u32 draw_seed, u32 i, u32 n)
{
    u32 h = match_seed * 0x9E3779B1u ^ (draw_seed + 0x7F4A7C15u) * 0x85EBCA77u ^ (i + 1u) * 0xC2B2AE3Du;
    h ^= h >> 16, h *= 0x7FEB352Du, h ^= h >> 15, h *= 0x846CA68Bu, h ^= h >> 16;
    return n ? h % n : 0;
}

// The enemies the engine has, by the names `--pve-enemy brawl:NAME` takes (research/brawl/subspace.md §4 / §12): the kind (IC-Basic 21007, the archive pair 2k / 2k + 1
// of stage/adventure/adventure_common.arc) and the name the wiki gives it. NULL-terminated.
typedef struct BrawlEnemyName { const char *name; s32 kind; const char *title; } BrawlEnemyName;
extern const BrawlEnemyName kBrawlEnemyNames[];
s32 brawl_enemy_kind_by_name(const char *name);   // -1: not one the engine has
// A placement variant (PB-B-SSE10): a kind as one of the level's generators places it, its EPSP (the per-placement copy of the archive's word 8 block: the kinetic records
// and the class's constants; claim brawl.enemy.epsp) applied over its archive's. Its id is BEN_PLACED + the kind (the Killer that homes: 113, the five placements whose IC
// 24000 byte is 1). brawl_enemy_base_kind: the kind whose archives, scripts and model it uses (itself for a plain kind).
#define BEN_PLACED 100
s32 brawl_enemy_base_kind(s32 kind);

// What a class's ParamAccesser maps its IC ids to (sora_enemy.rel's em<Name>ParamAccesser, read by tools/brawl_enemy_acc.py into brawl_enemy_acc.c; claim
// brawl.enemy.accessors): {id - base, byte offset into the data root word 8 block} for floats (IC 4000 + k), ints (24000 + k) and tables (44000 + k).
typedef struct BrawlEnemyAcc {
    s32 kind;
    const char *cls;
    u8 nf;
    const u16 (*f)[2];
    u8 ni;
    const u16 (*i)[2];
    u8 np;
    const u16 (*p)[2];
} BrawlEnemyAcc;
const BrawlEnemyAcc *brawl_enemy_acc(s32 kind);   // NULL: the kind has no class table (the variants of the Primid are its class)

// Where a kind's archives are: adventure_common.arc holds some (the Primid and its variants), the level files the rest (kind k is the pair of children 2k / 2k + 1 of the
// level's child 1.0; claim brawl.enemy.level-archives). `common` is adventure_common.arc (EnmCommon, child 300); `home` is the archive whose children 2k / 2k + 1 are the kind.
typedef struct BrawlEnemyHome {
    BrawlArc common, inner;
    const BrawlArc *home;
    char where[48];             // "adventure_common.arc" or the level file's name
} BrawlEnemyHome;
bool brawl_enemy_home_open(const BrawlFs *fs, s32 kind, BrawlEnemyHome *h);
void brawl_enemy_home_close(BrawlEnemyHome *h);

// Load the enemy of kind `kind` (23: Primid) from adventure_common.arc. false when the files are missing or not as described.
bool brawl_enemy_load(const BrawlFs *fs, s32 kind, BrawlEnemyData *out);
// ...and, for a kind whose hurt parts are posed (brawl_enemy_hurt_posed), its parts posed by every subaction's motion into `hurt` (heap; NULL: not wanted).
bool brawl_enemy_load_ex(const BrawlFs *fs, s32 kind, BrawlEnemyData *out, BrawlEnemyHurtOut *hurt);
// Whether a kind is hit through its posed hurt parts (Tabuu) rather than the fitted box every other kind keeps.
bool brawl_enemy_hurt_posed(s32 kind);
// For a match: translate the enemy's scripts (its subactions', statuses', AI records' and switch tables', external calls resolved into EnmCommon) into `ma`'s scripts and
// put their ids in `d` (brawl_enemy_psa.c). false when the archive can't be read.
struct MatchAssets;
bool brawl_enemy_load_scripts(const BrawlFs *fs, s32 kind, struct MatchAssets *ma, BrawlEnemyData *d);
// EnmCommon's value `id` (emValueAccesser's 3000..3072; the ids the sim uses: 3000 knockback scale, 3001 / 3002 hitstun, 3004..3009 the kill blow's clamps, 3027 launch speed,
// 3066 the percent each point of damage adds). 0 for an id not in the block.
f32 brawl_enemy_common(const BrawlEnemyData *d, s32 id);
// The size the enemy's model is drawn and its blows placed at: its own value 3047 (1 when the block has none). Claim brawl.enemy.model-scale.
f32 brawl_enemy_model_scale(const BrawlEnemyData *d);
// A blow's damage, knockback growth, base and set knockback at the level's D (LA-Float 12): an 06 19's int value plus its per-D rate, truncated. Claim brawl.enemy.hitbox-event.
void brawl_enemy_hb_power(const BrawlEnemyHb *h, f32 D, f32 *damage, f32 *kbg, f32 *bkb, f32 *wkb);
// The hit points an enemy of this data has at (difficulty, tier) (HP = word0 + word1 * hp_tier[difficulty][tier]; -1: none); difficulty 1..5 (clamped), tier 0..14.
f32 brawl_enemy_hp_at(const BrawlEnemyData *d, s32 difficulty, s32 tier);
// The subaction named `name` (-1 none).
s32 brawl_enemy_sub(const BrawlEnemyData *d, const char *name);

// --- the simulation core ----------------------------------------------------------------------------------------
// One enemy. POD (a snapshot is a memcpy), f32 math, no libm, no statics: two runs and a save / restore agree byte for byte.
enum { BEN_WAIT, BEN_WALK, BEN_TURN, BEN_PUNCH, BEN_DAMAGE, BEN_FLY, BEN_DOWN, BEN_DEAD };
#define BEN_TERMS 8
typedef struct BrawlEnemy {
    u8 state, facing_right, alive;   // state: a coarse name of the status in force (BEN_*, for tests and tools; the status is the truth)
    u8 spent;                   // the hit points ran out (LA-Bit[0], m41:11cbc): the enemy is launched by the kill blow and defeated when the reaction ends
    s16 sub;                    // the subaction in force (BrawlEnemyData.sub)
    s16 timer;                  // frames in the status
    f32 x, y, vx, vy;
    f32 frame;                  // the motion's frame
    f32 damage;                 // percent, as a fighter's (each point of hit damage adds IC 3066 = 1.5 of it: emDamageModuleImpl::storeDamage)
    f32 hp;                     // hit points left (LA-Float[1]); -1: none (only the blast zone defeats it)
    u8 difficulty, tier;        // the SSE difficulty (1..5) and the placement's tier (0..14) its hit points were set at
    s16 hitstun, hitlag;
    u32 hit_seen;               // groups already landed by the target this attack (bit per hitbox id)
    u32 rng;                    // its own LCG stream (the AI's draws); part of the state
    f32 sx, sy;                 // where it was made (a KO'd enemy comes back there)
    s16 gone;                   // frames since the KO (the debug spawn brings it back after BEN_RESPAWN); 0 while alive
    u8 edge, react;             // the floor ends within a stride ahead (set each step); the last hit's reaction (0 flinch, 1 launch, 2 kill blow)
    f32 kb;                     // the last hit's knockback (its hit effect reads it)
    // --- the scripted machine (brawl_enemy_psa.c) ---
    s16 status, prev_status;    // the status in force (data root word 21's index; -1 none yet)
    f32 rate;                   // the motion's frame rate (04 07)
    u8 mot_end, mot_loop;       // the motion ended / wrapped this frame (requirements 1 / 2)
    u8 ground, hit_new;         // on a floor (requirement 3); a hit landed since the last update (its damage status is entered there)
    u32 ai_on[3];               // AI records enabled (6A 00 / 01 / 02; bit per record)
    s16 ai_cur, ai_ma;          // the record the AI is locked on (-2 none) and its target slot (-1 none): IC-Basic 21003 / 21004
    s16 ai_pref;                // the slot preferred last time (m41:29008's [+0x38], -1)
    u8 ai_lock, nterm;          // the AI is held ([+0x34]); transition terms in force
    struct { ScriptId script; u16 pc; s16 status; s16 group; } term[BEN_TERMS];   // 02 02 terms: the op's script and word, the status, the group
    s32 la_i[24];               // its work variables: LA-Basic, LA-Float, LA-Bit, RA-Basic, RA-Float, RA-Bit (Enemy's soWorkManageModule banks)
    f32 la_f[16];
    u32 la_b;
    s32 ra_i[8];
    f32 ra_f[4];
    u32 ra_b;
    s32 sw_val[8];              // a Switch's value and whether a case ran, per thread
    u8 sw_done[8];
    u32 hb_up;                  // the hitbox ids the main script has up (06 19 .. 06 03 / 06 04)
    f32 slot_pos[8][2];         // the target slots' positions this update (Brawl units; bit s of slot_ok: present)
    u8 slot_ok, mot_fresh, on_path, en_trv;   // en_trv: bit e: energy e is a travel energy (direction word 35789: brawl_enemy_psa.c 66 xx)   // on_path: made to fly its motion path (a flier's status 5: brawl_enemy_make_on_path)   // mot_fresh: the motion changed this update (its threads take their first step at frame 0)
    // its kinetic energies the scripts set (66 xx, emKineticModuleImpl m41:18414 -> 1627c): 4 its gravity (an acceleration down, per status), 5 a push along a direction
    // (the Sliding's 1.2 forward); bit e of en_on: energy e is on
    // energies 3..7 by their number (bit e of en_on): speed, acceleration, floor, ceiling, direction in degrees (BEN_ANG_GRAVITY: the acceleration alone, down, kept as a
    // negative en_acc added to vy; a travel energy, bit e of en_trv: a plain direction the enemy's travel gave it when its record was set)
    f32 en_sp[8], en_acc[8], en_lo[8], en_hi[8], en_ang[8];
    s16 en_rec[8][2];           // each energy's record in force and the one before (the raw record number a 66 xx names; -1 none): requirement 0x2725 / 0x2726 compares them
    u8 en_on, ctr_on, en_hold, en_path, bound;   // en_hold: bit e: energy e is held (66 04) and gives no speed; en_path: bit e: energy e rides the motion path (66 02 / 03:
                                                 // kinetic type 21 / 22); bound: it met the floor moving into it last step (requirement 0x2714)
    f32 pframe;                 // the motion path's frame it is at: the enemy moves by the path's displacement between frames (claim brawl.enemy.path-energy)
    u32 ctr_t0[4];              // the four frame counters (65 04 n starts counter n; IC-Basic 21000 / 21001 / 21002 / 21008 read their frames: m41:a468, claim brawl.enemy.counters)
    ScriptId loop_sc;           // a concurrent loop the status started (0D 00): its script and body, run once each update
    u32 loop_pc;
    // --- a weapon (the 65 0E event's wnemSimple: brawl_art_ewpn.c; an enemy entity with `wp` set uses x, y, vx, vy, alive, facing_right, timer (its age), frame, hb_up,
    // hit_seen and the work banks as the enemy does) ---
    s16 wn;                     // an enemy: the weapons its motion has asked for so far (the next one's place: BrawlEnemySub.wpos[wn])
    u8 wp, wp_desc;             // a weapon: set, and its descriptor (0..3)
    s16 wp_life;                // its life in frames (the descriptor's)
    s16 wp_owner;               // the enemy entity that threw it
    f32 wp_ax, wp_ay;           // its acceleration (a frame): the descriptor's along the launch direction
    f32 wp_scale;
    // --- PB-B-SSE10: the turning energies, the model's rotation, what it touched, the team switch, the messages (research/brawl/subspace.md §19) ---
    // The model's rotation R (row-major 3 x 3, applied to the model before its facing: the drawn orientation is Y(facing) R, Y the facing's quarter turn about y). The
    // rotation energies (kinetic types 2..7: m41:1d1f8 -> 1e768, Posture.setRot) turn it; the energies whose direction word names a node axis (35782..35787: m41:1ec18)
    // move along it; a path energy of type 22 turns it along the path (m41:1cfc8). rot_on: R is not the identity (the hitboxes and the drawing turn with it)
    f32 rot[9];
    u8 rot_on;
    u8 touch;                   // what its move met this update: bit 0 a floor, 1 a wall, 2 a ceiling (Ground.isTouch: requirement 0x2714 for a flier, IC-Basic 1027)
    u8 team;                    // LA-Bit 1, the kill blow's team switch (m41:108f8): 1 while it flies as the attacker's (it hurts other enemies: the bullet status)
    u8 msg_in;                  // the messages it was sent this update (bit 0: a link message from its parent / partner, bit 1 the level's trigger): requirement 0x2744's
    u8 en_type[8];              // each energy's record type (0 / 1 speeds, 2..7 rotations, 20 a turn of another energy's direction, 21 / 22 a path)
    s8 en_of[8];                // type 20: the energy whose direction it turns (the record's word 7; -1 none)
    f32 touch_n[2];             // the normal of what it met (Ground.getTouchNormal)
    f32 tv[2];                  // its travel this update (Kinetic.getSumSpeed: switches 1001 / 1002, IC-Basic 1027)
    s16 parent;                 // the enemy that made it (CopyBirth, 65 1D; -1 none: emCreate's link to its maker, m41:6d04's link message)
    s16 nchild;                 // the enemies it made that are alive (CopyBirth's own count)
    s16 team_owner;             // the entity whose hit gave the kill blow (the bullet's hits are credited to it; -1 none)
    u8 path_mode;               // the debug spawn's use of its generator's path (no level around it): bit 0 its horizontal course only, bit 1 mirrored (toward the fighters)
    u8 gen;                     // CopyBirth's generation (m41:b034: [Enemy+0xbc], a copy of a copy ...; copies stop past 5)
    // the bullet (the kill blow's flight as the attacker's: LA-Bit 1): the hit that gave the kill blow, which it deals to the enemies it meets (inferred: the module's bullet
    // attack, 1C 00 IC-Basic 23009, is not read), and the enemies it has hit (bit per entity index mod 32)
    f32 bul_dmg, bul_kbg, bul_bkb;
    s16 bul_ang;
    u8 attached, birth_st;      // attached: a copy still inside its maker (in birth_st, the status it was made in, until it is born: it follows the maker, not drawn or hit)
    u32 bul_seen;
    // the tick its target-search units' interval counters started (soTargetSearchModuleImpl::activate 0x807B46B4 resets them all at the enemy's activation; claim
    // brawl.enemy.search-interval)
    u32 search_t0;
    // PB-M-SSE-NEXT: a kinetic record of type 1 is the motion's speed (claim brawl.enemy.motion-speed): while energy mr_en carries one (mr_on), the motion's frame steps
    // by mr_sp (its speed plus the per-D term at LA-Float 12), which then takes its acceleration up to its ceiling. rate_now: the step this update took (the motion's
    // threads and its TransN travel go with it); the 04 07 rate (rate) is the step otherwise
    f32 rate_now, mr_sp, mr_acc, mr_hi;
    u8 mr_on, mr_en;
    // a weapon of Tabuu's: the proc its owner's 6E 00 03 (slot, 5103, proc) set (32 the split's clone, 34 a comet; 0 none) and the burst it is in (0 none, 1 the split's,
    // 2 the comet's: BrawlEnemyWpn.xsc), m41:330d8 / 6721c..673e4
    u8 wp_proc, wp_burst;
    f32 tn_step;                // the motion's TransN travel forward this update (its curve between the frames it stepped: BrawlEnemySub.tn; claim brawl.enemy.transn-curve)
} BrawlEnemy;

// Tabuu's SparkBit: the turns about x and z (radians) of the bits' program nodes PRXBit?N / PRZBit?N, the attack's own draws (its status script's 65 07 IC-Basic
// 44010 / 44011, 0..360 degrees, into LA-Float 5 / 7; claim brawl.tabuu.sparkbit-orbit). False outside the SparkBit or for a kind without the nodes
bool brawl_enemy_prog_turns(const BrawlEnemy *e, const BrawlEnemyData *d, f32 out[2]);
// A program blow's place in the model's space (BrawlEnemyHb.prog: PRX's axes, the place in its frame, PRX's place) turned by `turns` (brawl_enemy_prog_turns).
Vec3 brawl_enemy_prog_place(const f32 turns[2], const f32 ax[9], const f32 v[3], const f32 at[3]);
#define BEN_RESPAWN 180

// A hit the enemy takes, as the cross-game layer carries it (an XHit's fields: sm_xhit.h) in the enemy's units.
typedef struct BrawlEnemyHit {
    f32 damage, kbg, bkb, wkb;
    s16 angle;                  // degrees; 361 the Sakurai angle
    s16 by_enemy;               // another enemy's (a bullet's) hit: its kill blow switches no team (m41:108f8's branch is for a player's hit)
    f32 dir;                    // the side the attacker is on: -1 left, +1 right
    s32 hitlag;
} BrawlEnemyHit;

// The enemy's defaults for the debug spawn.
#define BEN_DEF_DIFFICULTY 2    // Normal (difficulty table row 2 of 5), tier 5 (HP 10 + 1.4 * 3.3 for the Primid)
#define BEN_DEF_TIER 5
// The Tabuu fight's difficulty when MatchRules.pve_level leaves it: Intense, the Subspace Emissary's highest.
#define BRAWL_TABUU_SSE 5
// How far above the floor the debug spawn places a kind (the fliers: a level's generator places them in the air; 0 the walkers).
f32 brawl_enemy_air_height(s32 kind);
void brawl_enemy_spawn(BrawlEnemy *e, const BrawlEnemyData *d, f32 x, f32 y, bool facing_right, u32 seed);
// Set its hit points from the data at a difficulty (1..5) and tier (0..14) (a spawn does it at the defaults); LA-Float 12 (D, the AI's weights read it) with them.
void brawl_enemy_set_level(BrawlEnemy *e, const BrawlEnemyData *d, s32 difficulty, s32 tier);
// The Subspace bosses run by the enemy runner (research/brawl/tabuu.md): Tabuu (kind 58). A boss takes the hits' damage off its hit points with no reaction (no flinch,
// no launch), is not defeated by the blast zone (it is held inside it), does not come back after its defeat, and its hit points are the Great Maze's (brawl_enemy_boss_level).
#define BEN_KIND_TABUU 58
#define BEN_TABUU_ARENA_HALF 128.0F   // his arena's floor ends (his point records 44022 / 44023 at x -+128, y 0.01); claim brawl.tabuu.points
bool brawl_enemy_is_boss(s32 kind);
// A boss's level at the SSE difficulty `sse` (1 Easy .. 5 Intense): the difficulty table's row 4 at tier 2 + 3 (sse - 1). For Tabuu (220 + 50 D) that gives 335 / 455 / 535 /
// 635 / 745 hit points, the SSBWiki Great Maze values (claim brawl.tabuu.hp; inferred: which row and tiers the level's placement names is not decoded)
void brawl_enemy_boss_level(BrawlEnemy *e, const BrawlEnemyData *d, s32 sse);
// The difficulty table's entry D for its level (m41:3678; 0 outside the table).
f32 brawl_enemy_level_d(const BrawlEnemy *e, const BrawlEnemyData *d);
// The hit lands: damage, hit points, knockback (the fighters' formula, claim brawl.hit.knockback, with the enemy's weight), the reaction (flinch, launch or the kill
// blow: react), its speed and reaction time (hitstun). The scripted machine enters the damage status at its next update (brawl_enemy_psa.c).
bool brawl_enemy_take_hit(BrawlEnemy *e, const BrawlEnemyData *d, const BrawlEnemyHit *h);
// The damage motion's level (LA-Basic 10: 0..3) for a reaction of `frames` (m41:fd44).
s32 brawl_enemy_damage_level(const BrawlEnemyData *d, f32 frames);
// The imported hitbox of subaction `sub` with id `id` in force at motion frame `frame` (the latest the main script's 06 19 put up by then), NULL none.
const BrawlEnemyHb *brawl_enemy_hb(const BrawlEnemyData *d, s32 sub, s32 id, f32 frame);
// Its hitboxes the script has up this frame in world space (the posed track at the motion's frame, turned by facing, from its position). Returns how many.
// (line: the hit part runs from (x0, y0), the bone, to (x, y): BrawlEnemyHb.line)
typedef struct BrawlEnemyHitbox { f32 x, y, radius, damage, kbg, bkb, wkb, shield; s16 angle; s16 id; u32 flags; u8 group, rehit, line; f32 x0, y0; } BrawlEnemyHitbox;
// `ltrk`: the data arena's long blow tracks of the kind (BrawlEnemyData.ltrk_at resolved), NULL none.
u32 brawl_enemy_hitboxes(const BrawlEnemy *e, const BrawlEnemyData *d, const f32 (*ltrk)[3], BrawlEnemyHitbox *out, u32 max);

// The model's orientation (PB-B-SSE10; claim brawl.enemy.rotation): W = Y(facing) R, row-major, its columns where the model's x, y and z axes point in the world (Y(facing)
// alone, model +z along the facing, when R is the identity). brawl_enemy_axis: a node axis word (35782..35787: -z, -y, -x, +z, +y, +x; m41:1ec18 / m41:181d8) in the world.
void brawl_enemy_orient(const BrawlEnemy *e, f32 w[9]);
void brawl_enemy_axis(const BrawlEnemy *e, s32 word, f32 out[3]);
// Turn the model by `deg` about its own axis (0 x, 1 y, 2 z: the rotation energies of types 5..7, R' = R Q) or the world's (types 2..4: W' = Q W); m41:1e768.
void brawl_enemy_rotate(BrawlEnemy *e, s32 axis, f32 deg, bool world);
// 05 04 after a Reverse Direction: the model keeps its orientation in the world across the facing's change (R' = Y(facing)^T Y(old facing) R: inferred, claim brawl.enemy.rotation).
void brawl_enemy_rot_keep(BrawlEnemy *e);
