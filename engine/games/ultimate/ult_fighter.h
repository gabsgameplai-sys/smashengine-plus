// ult_fighter.h — everything the importer reads for one Ultimate fighter, loaded together.
//
//   fighter/common/param/fighter_param.prc     fighter_param_table: one struct per fighter
//                                              kind, found by its fighter_kind hash
//                                              (hash40("fighter_kind_<name>"))
//   fighter/common/param/common.prc            global tunables (UltGame)
//   fighter/<name>/param/vl.prc                per-fighter tables (specials, cliff_hang_data,
//                                              hit_data hurtboxes, shield, ...)
//   fighter/<name>/motion/body/c00/motion_list.bin
//   fighter/<name>/motion/body/c00/<anim>.nuanmb
//   fighter/<name>/model/body/c00/model.nusktb
// Costume slot c00 only: gameplay data doesn't differ by slot (claim ult.fighter.c00; slots
// share motion files through the archive's sharing tables).
#pragma once
#include "ult_anim.h"
#include "ult_fs.h"
#include "ult_hash.h"
#include "ult_motion.h"
#include "ult_prc.h"

typedef struct UltGame {
    UltFs *fs;
    UltLabels *labels;
    UltPrc fighter_param;         // fighter/common/param/fighter_param.prc
    UltPrc common;                // fighter/common/param/common.prc
    const UltParam *table;        // fighter_param_table (a list of structs)
    UltPrc thrown;                // fighter/common/param/fighter_param_thrown.prc (claim ult.grab.thrown-table; optional: a build without it uses Mario's numbers)
    const UltParam *thrown_table; // its fighter_param_thrown_table: per thrower kind, offset_f / _b / _hi / _lw: three floats per victim kind
    char err[256];
} UltGame;

// Open the game's shared data (labels from labels_dir, may be NULL). False with g->err.
bool ult_game_open(UltGame *g, UltFs *fs, const char *labels_dir);
// The game data ult_open opened (the match loader's; the render-side importer reads through it too),
// NULL before ult_open. Importer state, never sim state. The label directory it was opened with.
const UltGame *ult_loader(void);
const char *ult_loader_labels_dir(void);
// The data.arc path ult_open was given ("" when it opened a cache only).
const char *ult_loader_arc_path(void);
void ult_game_close(UltGame *g);
// Number of fighter_param_table entries, and the folder name of entry i ("fox"; NULL if its
// fighter_kind hash has no "fighter_kind_" label). Kind index = table index (claim
// ult.fighter.kind-order).
u32 ult_game_nkinds(const UltGame *g);
// FighterParamAccessor2::thrown_offset(thrower kind, own kind): the model constraint's offset in the thrower's throw joint's frame, for the throw directions f, b, hi, lw
// (out[dir][xyz]); false if the table has no such thrower (claim ult.grab.thrown-table).
bool ult_game_thrown_offset(const UltGame *g, s32 thrower_kind, s32 victim_kind, f32 out[4][3]);
bool ult_game_demon_lw_offset(const UltGame *g, s32 victim_kind, f32 out[3]);   // Kazuya's Demon Slayer hold (claim ult.demon.dive-hold)
const char *ult_game_kind_name(const UltGame *g, u32 i);

typedef struct UltFighter {
    const UltGame *game;
    char name[48];
    s32 kind;                     // fighter_param_table index
    const UltParam *fp;           // this fighter's fighter_param_table entry
    UltPrc vl;
    bool have_vl;
    UltMotionList motions;
    bool have_motions;
    UltSkeleton skel;
    bool have_skel;
    char motion_dir[96];          // fighter/<name>/motion/body/c00
    char err[256];
} UltFighter;

bool ult_fighter_load(const UltGame *g, const char *name, UltFighter *f);
// Ultimate's Mii fighters (miifighter, miiswordsman, miigunner) have no model/body folder: each outfit is a folder of
// its own, fighter/<name>/model/b_<outfit>_<m|f>/c<colour> (c00..c11, one per Mii favourite colour; claim
// ult.mii.outfits), and the head is built at run time from the player's Mii (claim ult.mii.head). Costume k is the
// class's default outfit (ui_mii_body_db's normal_suit: b_normalfighter / b_normalswordman / b_normalgunner; claim
// ult.mii.default-outfit), the man's for even k and the woman's for odd k, in colour k / 2. False for any other
// fighter (part and colour untouched).
bool ult_mii_outfit(const char *fighter, s32 costume, char *part, size_t n, s32 *colour);
// The Mii DLC costumes (claim ult.mii.dlc-costumes): costumes 0..7 are the plain outfits above, 8 + i the class's i-th DLC outfit
// (its man's version in colour 0, with its headgear when it has one). The count of a Mii's costumes (0 for another fighter), a DLC
// costume's short name (NULL for the plain ones), and its headgear (miihat/<hat>/model/body/c00) into `hat`.
s32 ult_mii_costume_count(const char *fighter);
const char *ult_mii_costume_label(const char *fighter, s32 costume);
bool ult_mii_hat(const char *fighter, s32 costume, char *hat, size_t n);
// A motion's animation k (malloc'd), from motion_dir. NULL if it has none.
u8 *ult_fighter_read_anim(const UltFighter *f, u32 motion, u32 k, u32 *size);
// Name the motion list's unlabeled hashes from its animation names (done by ult_fighter_load):
// script names "game_/effect_/sound_/expression_" + the animation's core name ("a02run.nuanmb"
// -> "game_run"), and motion kinds as that core with underscores ("jump_f_mini"). A guess is
// kept only when its hash40 equals the file's (claim ult.motion.names). Returns labels added.
u32 ult_fighter_guess_labels(UltFighter *f);
void ult_fighter_free(UltFighter *f);
// fighter_param value by name (NULL if absent).
const UltParam *ult_fighter_param(const UltFighter *f, const char *name);
f32 ult_fighter_paramf(const UltFighter *f, const char *name);
// Motion index by name ("wait_1" hashed, or a label) or number; -1 if none.
s32 ult_fighter_motion(const UltFighter *f, const char *name_or_index);
// Archive request for a motion's animation k ("fighter/fox/motion/body/c00/a00wait1.nuanmb", or
// "<dir>/#0x<hash>" when the name has no label). False if the motion has no animation k.
bool ult_fighter_anim_path(const UltFighter *f, u32 motion, u32 k, char *out, size_t n);
// Extract every animation of the motion list in one ultx run; returns how many are available.
u32 ult_fighter_fetch_anims(UltFighter *f);
// Decode a motion's first animation (NULL if none). anim_out (optional) receives the decoded
// file (free with ult_anim_free). Free the clip with ult_clip_free.
const Clip *ult_fighter_clip(UltFighter *f, u32 motion, UltClipInfo *info, UltAnim *anim_out);
