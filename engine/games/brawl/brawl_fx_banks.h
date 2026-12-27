// brawl_fx_banks.h — the Subspace enemies' own effect files by graphic file number.
//
// A graphic id's file number (the scripts' 11 xx ids, bits 16..) names the effect file it plays from. The enemies' run from 0x7D (the Goomba's,
// ef_kuribo) to 0xC4 (the Falcon Flyer's), in the game's own resource order, each file being effect/enemy/ef_<name>.pac (claim
// brawl.enemy.effect-banks). 0xB2 is the Primid's (claim brawl.enemy.effect-files), 0xC1 Tabuu's (research/brawl/tabuu.md).
#pragma once
#include "sm_types.h"

#define BV_ENEMY_FIRST 0x7D
#define BV_ENEMY_LAST 0xC4

// The bank's name (effect/enemy/ef_<name>.pac) of graphic file `file`, NULL when it is no enemy's.
static inline const char *brawl_fx_enemy_bank(s32 file)
{
    static const char *const kBank[BV_ENEMY_LAST - BV_ENEMY_FIRST + 1] = {
        "kuribo", "patapata", "hammerbros", "killer", "met", "karon", "dekakuribo", "blowm", "ploum", "gal", "galthunder", "galfire", "galice",
        "melorin", "popperam", "whauel", "bitan", "mechcannon", "mizuo", "roada", "bombhead", "blossa", "gyraan", "bucyulus", "tautau", "bubot",
        "flows", "aroaros", "botron", "jyakeel", "dyeburn", "torista", "wiiems", "ghamgha", "kyan", "pacci", "faulong", "deathpod", "byushi",
        "spar", "kokkon", "jdus", "arrians", "mite", "shelly", "ngagog", "gunnatter", "cymal", "teckin", "cataguard", "siralamos", "boobas",
        "arman", "prim", "waddledee", "waddledoo", "bladeknight", "brontoburt", "robo", "bonkers", "bosspackun", "rayquaza", "porkystatue",
        "porky", "galleom", "ridley", "duon", "metaridley", "taboo", "masterhand", "crazyhand", "falconflyer",
    };
    return file >= BV_ENEMY_FIRST && file <= BV_ENEMY_LAST ? kBank[file - BV_ENEMY_FIRST] : NULL;
}
