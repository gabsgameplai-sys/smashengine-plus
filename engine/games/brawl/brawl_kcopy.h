// brawl_kcopy.h — Kirby's copy abilities (the neutral special of a swallowed fighter): which fighters give one, the block of Kirby statuses each
// owns (0x133..0x1BF), the donor's own status ids behind them, and how the donor's constants map into Kirby's (ftKirbyCopyAbilityIdConverter).
//
// In the game a copy runs the donor's own status classes (ftMarioStatusUniqProcess*, ...) registered under Kirby's ids, with the donor's action
// scripts from fighter/kirby/FitKirby<Name>.pac child 0, the subaction scripts and animations of Kirby's own moveset and of the same file's CHR0s,
// and the donor's weapon. Here the donor's BrawlUniq runs under the donor's status id (brawl_ft_kirby_copy.c), Kirby's asset carries the copy
// scripts, clips and article definitions (brawl_match.c). Claims brawl.kirby.copy-*; divergence brawl.kirby.copy-ability.
#pragma once
#include "sm_types.h"

typedef struct BrawlKcopy {
    s32 kind;               // the donor's ftKind
    const char *file;       // fighter/kirby/FitKirby<file>.pac (the copy resources); NULL: not a copy ability
    s16 first;              // Kirby's first status of the block (m96:1dd84)
    u8 n;                   // statuses in the block
    u8 ported;              // the sim runs it
    const s16 *orig;        // the donor's own status behind block status i (n entries); NULL: from `st`, else 274 + i
    const s16 *st;          // pairs (donor status, Kirby's), 0-terminated (the converter's table 0)
    const s16 *mo;          // pairs (donor subaction, Kirby's), 0-terminated (table 3: Snake's grenade)
    const s16 *ic;          // pairs (donor IC-Basic, Kirby's), 0-terminated (ftKirbyCopyAbilityIdConverter, table 1)
    s16 sub0;               // the first of the ability's subactions in Kirby's moveset (their animations are the copy file's CHR0s, by name); 0 none
    u8 nsub;                // ... and how many
    s8 art[3];              // the donor's article index behind Kirby's Generate Article 13, 14 and 11 (-1 none)
    s8 ovr[3];              // ... and the article struct of the copy file's data root (word 5 + k) whose scripts and constants replace the donor's (-1 none); 31 and over: Kirby's own data header word
} BrawlKcopy;

// The copy replaces Kirby's whole model (Donkey Kong, Mr. Game & Watch, Falco, Olimar, Jigglypuff, Snake: the copy file's group 0 model, drawn
// instead of Kirby's) rather than adding a hat (group 100): its ordinal 0..5 in that order, -1 for a hat (or none)
s32 brawl_kcopy_whole_model(const BrawlKcopy *k);
// The ability a swallowed fighter of ftKind `kind` gives (any table row), NULL for none
const BrawlKcopy *brawl_kcopy_for_kind(s32 kind);
// The ability whose block holds Kirby's status `status`, NULL if it is none's
const BrawlKcopy *brawl_kcopy_for_status(s32 status);
// The donor's own status behind Kirby's `status` of the block
s32 brawl_kcopy_orig(const BrawlKcopy *k, s32 status);
// Kirby's status for the donor's own status (the converter's convOrigToCorrectId), -1 if the block has none
s32 brawl_kcopy_status(const BrawlKcopy *k, s32 orig);
// Kirby's subaction for the donor's own `sub` (the `mo` pairs, hand-filled for the abilities whose code starts motions itself), `sub` itself when none
s32 brawl_kcopy_motion(const BrawlKcopy *k, s32 sub);
// A donor constant (IC-Basic 4000+k / 24000+k) as Kirby's file holds it (the converter's table 1); `ic` itself when the ability maps none
s32 brawl_kcopy_ic(const BrawlKcopy *k, s32 ic);
// The copy resource files of an ability as a "fighter" (dir kirby, pac Kirby<File>: fighter/kirby/FitKirby<File>00.pac, whose group 100 holds the hat),
// for the model loaders; `kind` is BRAWL_KIND_COPY | the donor's ftKind. NULL for none
struct BrawlFighterFiles;
const struct BrawlFighterFiles *brawl_kcopy_files(s32 kind);
#define BRAWL_KIND_COPY 0x1000
// Every ability (for the asset builder), and the number of ported ones
const BrawlKcopy *brawl_kcopy_table(u32 *count);
// The article slots of Kirby's art[] an ability owns: art[BRAWL_KC_ART_BASE + 3 * ordinal + {0: id 13, 1: id 14, 2: id 11}]; -1 for an ability without
s32 brawl_kcopy_art_slot(const BrawlKcopy *k, u32 article_id);
