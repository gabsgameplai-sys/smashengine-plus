// brawl_kcopy.c — Kirby's copy abilities: the table (brawl_kcopy.h). The ids are the game's (m96:1dd84's first-status table, the converter's pair lists in
// brawl_kcopy_tab.h); `ported` marks the abilities the sim runs (brawl_ft_kirby_copy.c), and with `orig` the donor statuses behind them.
#include "brawl_kcopy.h"

#include <stdio.h>

#include "brawl_fighters.h"
#include "brawl_game.h"
#include "brawl_kcopy_tab.h"

static const s16 kOrigMario[] = { 274 };

static const s16 kOrigLuigi[] = { 274 };

static const s16 kOrigFox[] = { 274 };

static const s16 kOrigFalco[] = { 274 };

static const s16 kOrigWolf[] = { 274 };

static const s16 kOrigPikachu[] = { 274 };

static const s16 kOrigCaptain[] = { 274, 279 };

static const s16 kOrigGanon[] = { 274, 279 };

static const s16 kOrigMarth[] = { 274, 279, 280, 281 };

static const s16 kOrigIke[] = { 274, 279, 280, 281 };

static const s16 kOrigDonkey[] = { 274, 302, 303, 304 };

static const s16 kOrigLink[] = { 274 };

static const s16 kOrigToonLink[] = { 274 };

static const s16 kOrigSamus[] = { 274, 279, 280, 281, 282, 283, 284 };

// Samus: SpecialN (the fire), NCancel, NHold, NStart, AirN, AirNStart in her own moveset (0x1CE..0x1D3) and in the copy (760..765)
static const s16 kMoSamus[] = { 0x1CE, 760, 0x1CF, 761, 0x1D0, 762, 0x1D1, 763, 0x1D2, 764, 0x1D3, 765, 0 };

static const s16 kOrigNess[] = { 274, 279, 280, 281 };

static const s16 kOrigLucas[] = { 274, 279, 280, 281 };

static const s16 kOrigYoshi[] = { 274, 279, 280 };

static const s16 kOrigZelda[] = { 274 };

static const s16 kOrigKoopa[] = { 274 };

static const s16 kOrigRobot[] = { 274 };

static const s16 kOrigPopo[] = { 274 };

static const s16 kOrigGameWatch[] = { 274 };

static const s16 kOrigSheik[] = { 274, 279, 280, 281 };

static const s16 kOrigLucario[] = { 274, 279, 280, 281 };

static const s16 kOrigDiddy[] = { 274, 279, 280, 281, 282 };

// Meta Knight: Mach Tornado's start, spin and end (0x112, 0x117, 0x118)
static const s16 kOrigMetaknight[] = { 274, 279, 280 };

// Sonic: the Homing Attack's charge and search, flights, rebound, landing, cancel and hit (0x112, 0x117..0x11C)
static const s16 kOrigSonic[] = { 274, 279, 280, 281, 282, 283, 284 };

// Zero Suit Samus: the Paralyzer's start, shot, charged shot and landing (0x112, 0x117..0x119; Kirby's own actions run them)
static const s16 kOrigSZerosuit[] = { 274, 279, 280, 281 };

// Pit: Palutena's Bow's start, then the charge and aim statuses (0x112, 0x117..0x11A)
static const s16 kOrigPit[] = { 274, 279, 280, 281, 282 };

static const BrawlKcopy kTable[] = {
    { 9, "Captain", 0x133, 2, 1, kOrigCaptain, NULL, NULL, kKcIcCaptain, 518, 4, { -1, -1, -1 }, { -1, -1, -1 } },
    { 7, "Pikachu", 0x135, 1, 1, kOrigPikachu, NULL, NULL, kKcIcPikachu, 522, 2, { 0, 3, -1 }, { 0, 1, -1 } },
    { 22, "Metaknight", 0x136, 3, 1, kOrigMetaknight, NULL, NULL, kKcIcMetaknight, 524, 5, { -1, -1, -1 }, { -1, -1, -1 } },
    { 47, "Sonic", 0x139, 7, 1, kOrigSonic, kKcStSonic, NULL, kKcIcSonic, 529, 8, { -1, -1, -1 }, { -1, -1, -1 } },
    { 0, "Mario", 0x140, 1, 1, kOrigMario, NULL, NULL, NULL, 571, 2, { 1, -1, -1 }, { 0, -1, -1 } },
    { 6, "Fox", 0x141, 1, 1, kOrigFox, kKcStFox, NULL, kKcIcFox, 537, 6, { 0, 1, -1 }, { 0, 1, -1 } },
    { 19, "Falco", 0x142, 1, 1, kOrigFalco, kKcStFalco, NULL, kKcIcFalco, 543, 6, { 0, 1, -1 }, { 0, 1, -1 } },
    { 44, "Wolf", 0x143, 1, 1, kOrigWolf, kKcStWolf, NULL, kKcIcWolf, 549, 2, { 0, 1, -1 }, { 0, 1, -1 } },
    { 29, "PokeLizardon", 0x144, 1, 1, NULL, kKcStPokeLizardon, NULL, kKcIcPokeLizardon, 551, 6, { 0, -1, -1 }, { 84, -1, -1 } },   // (Kirby's own action: the file holds effects only)
    { 31, "PokeFushigisou", 0x145, 3, 1, NULL, kKcStPokeFushigisou, NULL, kKcIcPokeFushigisou, 557, 6, { 1, -1, -1 }, { 85, -1, -1 } },   // (Kirby's own actions)
    { 30, "PokeZenigame", 0x148, 3, 1, NULL, kKcStPokeZenigame, NULL, kKcIcPokeZenigame, 563, 8, { 0, -1, -1 }, { 86, -1, -1 } },   // (Kirby's own actions)
    { 21, "Wario", 0x14B, 11, 1, NULL, kKcStWario, NULL, kKcIcWario, 573, 22, { -1, -1, -1 }, { -1, -1, -1 } },
    { 12, "Peach", 0x156, 2, 1, NULL, kKcStPeach, NULL, kKcIcPeach, 595, 4, { 1, 2, -1 }, { 0, 1, -1 } },
    { 15, "Popo", 0x158, 1, 1, kOrigPopo, NULL, NULL, kKcIcPopo, 599, 2, { 1, -1, -1 }, { 0, -1, -1 } },
    { 4, "Yoshi", 0x159, 3, 1, kOrigYoshi, kKcStYoshi, NULL, NULL, 601, 6, { -1, -1, -1 }, { -1, -1, -1 } },
    { 46, "Snake", 0x15C, 14, 1, NULL, kKcStSnake, kKcMoSnake, kKcIcSnake, 607, 13, { 12, -1, 13 }, { -1, -1, -1 } },
    { 13, "Zelda", 0x16A, 1, 1, kOrigZelda, NULL, NULL, kKcIcZelda, 620, 2, { -1, -1, -1 }, { -1, -1, -1 } },
    { 14, "Sheik", 0x16B, 4, 1, kOrigSheik, kKcStSheik, NULL, kKcIcSheik, 622, 8, { 0, 1, -1 }, { 0, 1, -1 } },
    { 26, "Lucas", 0x16F, 4, 1, kOrigLucas, kKcStLucas, NULL, kKcIcLucas, 630, 8, { 0, -1, -1 }, { 0, -1, -1 } },
    { 10, "Ness", 0x173, 4, 1, kOrigNess, kKcStNess, NULL, kKcIcNess, 638, 8, { 0, -1, -1 }, { 0, -1, -1 } },
    { 1, "Donkey", 0x177, 4, 1, kOrigDonkey, NULL, NULL, kKcIcDonkey, 646, 10, { -1, -1, -1 }, { -1, -1, -1 } },
    { 8, "Luigi", 0x17B, 1, 1, kOrigLuigi, NULL, NULL, NULL, 656, 2, { 0, -1, -1 }, { 0, -1, -1 } },
    { 34, "Ike", 0x17C, 4, 1, kOrigIke, kKcStIke, NULL, kKcIcIke, 658, 8, { -1, -1, -1 }, { -1, -1, -1 } },
    { 17, "Marth", 0x180, 4, 1, kOrigMarth, kKcStMarth, NULL, kKcIcMarth, 666, 8, { -1, -1, -1 }, { -1, -1, -1 } },
    { 37, "Purin", 0x184, 8, 1, NULL, kKcStPurin, NULL, kKcIcPurin, 674, 19, { -1, -1, -1 }, { -1, -1, -1 } },
    { 27, "Diddy", 0x18C, 5, 1, kOrigDiddy, kKcStDiddy, NULL, kKcIcDiddy, 693, 10, { 0, 4, -1 }, { 0, -1, -1 } },
    { 35, "Robot", 0x191, 1, 1, kOrigRobot, kKcStRobot, NULL, kKcIcRobot, 703, 2, { 1, -1, -1 }, { 0, -1, -1 } },
    { 32, "Dedede", 0x192, 19, 1, NULL, kKcStDedede, NULL, kKcIcDedede, 705, 29, { 2, -1, -1 }, { 0, -1, -1 } },
    { 25, "Pikmin", 0x1A5, 1, 1, NULL, NULL, NULL, NULL, 734, 2, { 0, -1, -1 }, { -1, -1, -1 } },   // (Kirby's own action and Pikmin: no donor status, brawl_art_kirby.c)
    { 20, "Ganon", 0x1A6, 2, 1, kOrigGanon, NULL, NULL, kKcIcGanon, 736, 4, { -1, -1, -1 }, { -1, -1, -1 } },
    { 2, "Link", 0x1A8, 1, 1, kOrigLink, NULL, NULL, kKcIcLink, 740, 6, { 0, 1, -1 }, { 0, 1, -1 } },
    { 41, "ToonLink", 0x1A9, 1, 1, kOrigToonLink, NULL, NULL, kKcIcToonLink, 746, 6, { 0, 1, -1 }, { 0, 1, -1 } },
    { 33, "Lucario", 0x1AA, 4, 1, kOrigLucario, kKcStLucario, NULL, kKcIcLucario, 752, 8, { 0, -1, -1 }, { 0, -1, -1 } },
    { 3, "Samus", 0x1AE, 7, 1, kOrigSamus, kKcStSamus, kMoSamus, kKcIcSamus, 760, 6, { 0, -1, -1 }, { 0, -1, -1 } },
    { 11, "Koopa", 0x1B5, 1, 1, kOrigKoopa, kKcStKoopa, NULL, kKcIcKoopa, 766, 6, { 0, -1, -1 }, { 0, -1, -1 } },
    { 23, "Pit", 0x1B6, 5, 1, kOrigPit, NULL, NULL, kKcIcPit, 772, 16, { 0, 1, -1 }, { 0, 1, -1 } },
    { 18, "GameWatch", 0x1BB, 1, 1, kOrigGameWatch, NULL, NULL, kKcIcGameWatch, 788, 2, { 0, -1, -1 }, { 0, -1, -1 } },
    { 24, "SZerosuit", 0x1BC, 4, 1, kOrigSZerosuit, NULL, NULL, kKcIcSZerosuit, 790, 7, { 0, 1, -1 }, { -1, 90, -1 } },   // (Kirby's own actions: the file holds effects only)
};

const BrawlFighterFiles *brawl_kcopy_files(s32 kind)
{
    static BrawlFighterFiles ff[64];
    static char pac[64][40];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kTable) && i < 64; i++) {
        if (kTable[i].kind != (kind & 0xFFF)) continue;
        if (!ff[i].name) {
            snprintf(pac[i], sizeof pac[i], "Kirby%s", kTable[i].file);
            ff[i] = (BrawlFighterFiles){ kTable[i].file, BRAWL_KIND_COPY | kTable[i].kind, "kirby", pac[i], NULL, NULL };
        }
        return &ff[i];
    }
    return NULL;
}

const BrawlKcopy *brawl_kcopy_table(u32 *count)
{
    *count = (u32)SM_ARRAY_COUNT(kTable);
    return kTable;
}

s32 brawl_kcopy_whole_model(const BrawlKcopy *k)
{
    // ref: m96:1c8a0 (the copy's look: table byte +0xc = 1 replaces the model, else the hat article 10; the ordinal indexes Kirby's data header
    // +0x140 / +0x144 / +0x148 arrays: node convert data, model visibility, the model's creation data); claim brawl.kirby.copy-model
    switch (k ? k->kind : -1) {
    case 1: return 0;    // Donkey Kong
    case 18: return 1;   // Mr. Game & Watch
    case 19: return 2;   // Falco
    case 25: return 3;   // Olimar
    case 37: return 4;   // Jigglypuff
    case 46: return 5;   // Snake
    default: return -1;
    }
}

const BrawlKcopy *brawl_kcopy_for_kind(s32 kind)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kTable); i++)
        if (kTable[i].kind == kind) return &kTable[i];
    return NULL;
}

const BrawlKcopy *brawl_kcopy_for_status(s32 status)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kTable); i++)
        if (status >= kTable[i].first && status < kTable[i].first + kTable[i].n) return &kTable[i];
    return NULL;
}

static s32 pair_to(const s16 *p, s32 v, bool back)
{
    for (; p && p[0]; p += 2)
        if (p[back ? 1 : 0] == v) return p[back ? 0 : 1];
    return -1;
}

s32 brawl_kcopy_orig(const BrawlKcopy *k, s32 status)
{
    s32 i = status - k->first;
    if (i < 0 || i >= k->n) return -1;
    if (k->orig) return k->orig[i];
    if (k->st) {
        s32 o = pair_to(k->st, status, true);
        if (o >= 0) return o;
    }
    return 274 + i;
}

s32 brawl_kcopy_status(const BrawlKcopy *k, s32 orig)
{
    for (s32 i = 0; i < k->n; i++)
        if (brawl_kcopy_orig(k, k->first + i) == orig) return k->first + i;
    return -1;
}

s32 brawl_kcopy_motion(const BrawlKcopy *k, s32 sub)
{
    s32 v = pair_to(k->mo, sub, false);
    return v < 0 ? sub : v;
}

s32 brawl_kcopy_ic(const BrawlKcopy *k, s32 ic)
{
    s32 v = pair_to(k->ic, ic, false);
    return v < 0 ? ic : v;
}

s32 brawl_kcopy_art_slot(const BrawlKcopy *k, u32 article_id)
{
    u32 n = 0;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kTable); i++) {
        if (!kTable[i].ported) continue;
        if (&kTable[i] == k) {
            u32 s = article_id == 13 ? 0 : article_id == 14 ? 1 : article_id == 11 ? 2 : 3;
            // (past the slots Kirby's art[] has: none; the 17th to 20th ported abilities once wrote past art[64], PB-X-INTERACT)
            return s < 3 && n < BRAWL_KC_MAX_ABILITIES ? (s32)(BRAWL_KC_ART_BASE + 3 * n + s) : -1;
        }
        n++;
    }
    return -1;
}
