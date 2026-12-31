// sm4sh_fighters.h — fighter kinds of each build and the fighter_param.bin fields the importer and
// its checks name.
//
// Kind order (claim sm4sh.data.fighter-kinds): the executable's name table, read back from
// code/cross_f.rpx: v16 char *[58] at 0x102C83B0, 1.1.7 (v304) char *[65] at 0x102FF484
// (probes/cemu/ADDRESSES.md). Each matches its fighter_param.bin (58 / 65 entries, field 0 = the
// entry's own kind) and the probe's kinds (mario 3, fox 9 in both). 1.1.7 inserts the DLC
// fighters at 51-57 (mewtwo, ryu, lucas, roy, cloud, bayonetta, kamui = Corrin), moving Giga
// Bowser and the rest up by 7. The table is picked by fighter_param.bin's entry count.
#pragma once
#include "sm_types.h"

#define SM4SH_NKINDS_V16 58
#define SM4SH_NKINDS_V117 65
#define SM4SH_NKINDS_MAX 65

static const char *const kSm4shKindNamesV16[SM4SH_NKINDS_V16] = {
    "miifighter", "miiswordsman", "miigunner", "mario", "donkey", "link", "samus", "yoshi", "kirby", "fox",
    "pikachu", "luigi", "captain", "ness", "peach", "koopa", "zelda", "sheik", "marth", "gamewatch",
    "ganon", "falco", "wario", "metaknight", "pit", "szerosuit", "pikmin", "diddy", "dedede", "ike",
    "lucario", "robot", "toonlink", "lizardon", "sonic", "purin", "mariod", "lucina", "pitb", "rosetta",
    "wiifit", "littlemac", "murabito", "palutena", "reflet", "duckhunt", "koopajr", "shulk", "gekkouga", "pacman",
    "rockman", "koopag", "warioman", "littlemacg", "lucariom", "miienemyf", "miienemys", "miienemyg",
};

static const char *const kSm4shKindNamesV117[SM4SH_NKINDS_V117] = {
    "miifighter", "miiswordsman", "miigunner", "mario", "donkey", "link", "samus", "yoshi", "kirby", "fox",
    "pikachu", "luigi", "captain", "ness", "peach", "koopa", "zelda", "sheik", "marth", "gamewatch",
    "ganon", "falco", "wario", "metaknight", "pit", "szerosuit", "pikmin", "diddy", "dedede", "ike",
    "lucario", "robot", "toonlink", "lizardon", "sonic", "purin", "mariod", "lucina", "pitb", "rosetta",
    "wiifit", "littlemac", "murabito", "palutena", "reflet", "duckhunt", "koopajr", "shulk", "gekkouga", "pacman",
    "rockman", "mewtwo", "ryu", "lucas", "roy", "cloud", "bayonetta", "kamui", "koopag", "warioman",
    "littlemacg", "lucariom", "miienemyf", "miienemys", "miienemyg",
};

typedef struct Sm4shKinds {
    const char *const *names;
    int n;
    const char *version;   // "v16", "1.1.7"
} Sm4shKinds;

// The kind table for a fighter_param.bin with `entries` entries (NULL if unknown).
static inline const Sm4shKinds *sm4sh_kinds_for(int entries)
{
    static const Sm4shKinds v16 = { kSm4shKindNamesV16, SM4SH_NKINDS_V16, "v16" };
    static const Sm4shKinds v117 = { kSm4shKindNamesV117, SM4SH_NKINDS_V117, "1.1.7" };
    return entries == SM4SH_NKINDS_V16 ? &v16 : entries == SM4SH_NKINDS_V117 ? &v117 : NULL;
}

// Characters past the table: a companion body's (ARCHITECTURE §2.9), loaded from an article's own model,
// motions and scripts under its fighter's folder ("<fighter>/<part>", sm4sh_fighter_load).
#define SM4SH_KIND_TICO SM4SH_NKINDS_MAX   // Rosalina's Luma (sm4sh_tico.c)

// The loader's name for a 1.1.7 kind (or "<fighter>/<part>"), NULL past them.
static inline const char *sm4sh_kind_name(int kind)
{
    return kind >= 0 && kind < SM4SH_NKINDS_V117 ? kSm4shKindNamesV117[kind] : kind == SM4SH_KIND_TICO ? "rosetta/tico" : 0;
}

static inline int sm4sh_kind_by_name(const Sm4shKinds *k, const char *name)
{
    for (int i = 0; i < k->n; i++) {
        const char *a = k->names[i], *b = name;
        while (*a && *a == *b) a++, b++;
        if (!*a && !*b) return i;
    }
    return -1;
}

// fighter_param.bin field indices (0-based) the importer's checks and derived values use. Names
// are ours; the community labels (gen/sm4sh_param_labels.h) are listed beside them. Each one the
// probe observes is a confirmed claim in research/sm4sh/claims.toml (sm4sh.fp.*).
enum {
    SM4SH_FP_KIND = 0,
    SM4SH_FP_WALK_ACCEL_MUL = 1,   // "Walk Acceleration Stick Multiplier"
    SM4SH_FP_WALK_ACCEL_ADD = 2,
    SM4SH_FP_WALK_MAX = 3,
    SM4SH_FP_GROUND_FRICTION = 7,
    SM4SH_FP_DASH_INITIAL = 8,     // Dash energy (probe energy2) for the whole Dash status
    SM4SH_FP_RUN_ACCEL_MUL = 9,
    SM4SH_FP_RUN_ACCEL_ADD = 10,
    SM4SH_FP_RUN_MAX = 11,         // Run speed; the Run animation's rate is scaled to it
    SM4SH_FP_JUMPSQUAT = 12,       // JumpSquat ticks
    SM4SH_FP_JUMP_H_MAX = 13,
    SM4SH_FP_GROUND_TO_AIR_MUL = 14,
    SM4SH_FP_AIR_H_CAP = 15,
    SM4SH_FP_AIRJUMP_H_MAX = 16,
    SM4SH_FP_JUMP_HEIGHT = 17,     // full hop apex height (not a speed)
    SM4SH_FP_HOP_HEIGHT = 18,      // short hop apex height
    SM4SH_FP_AIRJUMP_HEIGHT = 19,  // double jump apex height
    SM4SH_FP_AIR_ACCEL_MUL = 20,
    SM4SH_FP_AIR_ACCEL_ADD = 21,
    SM4SH_FP_AIR_SPEED = 22,
    SM4SH_FP_AIR_FRICTION = 23,
    SM4SH_FP_GRAVITY = 24,
    SM4SH_FP_FALL_SPEED = 25,
    SM4SH_FP_AIR_BRAKE_Y = 26,     // (unlabelled) 0.015: the brake to the fall speed
    SM4SH_FP_FASTFALL_SPEED = 27,
    SM4SH_FP_LANDING_NAIR = 28,
    SM4SH_FP_LANDING_FAIR = 29,
    SM4SH_FP_LANDING_BAIR = 30,
    SM4SH_FP_LANDING_UAIR = 31,
    SM4SH_FP_LANDING_DAIR = 32,
    SM4SH_FP_WEIGHT = 33,
    SM4SH_FP_JUMPS = 34,
    SM4SH_FP_STOP_AIR_LIMIT = 36,  // (unlabelled) 2.5 for every fighter: the air stop energy's speed limit after a reset of type 6 (claim sm4sh.kinetic.stop-air-limit)
    SM4SH_FP_LANDING_LIGHT = 39,   // "Soft Landing Lag": LandingLight's stiff frames
    SM4SH_FP_LANDING_HEAVY = 40,   // "Hard Landing Lag (Adds onto Soft Landing Lag)"
    SM4SH_FP_LANDING_HEAVY_FRAME = 41, // frames at the fall speed after which a landing is heavy
    SM4SH_FP_TURN_ACCEL_MUL = 43,  // "Turn Acceleration Multiplier"
    SM4SH_FP_SIZE = 44,            // model scale; root motion is multiplied by it
    SM4SH_FP_SHIELD_SIZE = 45,
    SM4SH_FP_MULTIJUMP = 268,      // "Has Multijump": 2 air-jumps in Fly (claim sm4sh.fly.multijump), 1 in JumpAerial
    SM4SH_FP_FLIP_V16 = 296,       // (unlabelled) stance mirroring (claim sm4sh.anim.flip): v16's field,
    SM4SH_FP_FLIP = 289,           // 1.1.7's (354 fields: one inserted at 112, eight removed at v16 172-179)
};

// Jump launch speed from an apex height (claim sm4sh.jump.height-to-speed, confirmed on Mario's
// and Fox's full hop, short hop and double jump): v0 = sqrt(2*g*h) + g/2, which is the speed whose
// per-tick integration (y += v; v -= g) peaks at h. Jump's first traced tick shows v0 - g (gravity
// already applied); JumpAerial's shows v0. Importer-side only (sqrtf from libm is not used: the
// core's IEEE sm_sqrtf is).
static inline f32 sm4sh_jump_speed(f32 gravity, f32 height)
{
    return sm_sqrtf(2.0F * gravity * height) + gravity * 0.5F;
}

// The game's standard joint numbering: the bone numbers of hurtboxes, hitboxes and the
// fighter_param_vl node tables (claim sm4sh.data.joint-numbers). It isn't the VBN order: it matches
// the traced hurtbox capsules (probes/cemu) on 3 HipN, 4 LLegJ, 5 LKneeJ, 8 RLegJ, 9 RKneeJ,
// 12 WaistN, 13 BustN, 15 LShoulderJ, 16 LArmJ, 19 HeadN, 21 RShoulderJ, 22 RArmJ (Mario and
// Bayonetta); the rest are the skeleton's standard bones in between, depth first with a bone's
// children in name order (L..., NeckN, R...). 0..2 aren't identified.
static inline const char *sm4sh_joint_name(s32 n)
{
    static const char *const kJoint[] = {
        NULL, NULL, NULL, "HipN", "LLegJ", "LKneeJ", "LFootJ", "LToeN", "RLegJ", "RKneeJ", "RFootJ", "RToeN",
        "WaistN", "BustN", "LShoulderN", "LShoulderJ", "LArmJ", "LHandN", "NeckN", "HeadN", "RShoulderN",
        "RShoulderJ", "RArmJ", "RHandN",
    };
    return n >= 0 && n < (s32)(sizeof kJoint / sizeof *kJoint) ? kJoint[n] : NULL;
}

