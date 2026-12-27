// sm_mii.h — the Mii fighters' special-move loadout (Smash 4 and Ultimate; research/sm4sh/claims.toml sm4sh.mii.loadout,
// research/ultimate/claims.toml ult.mii.loadout).
//
// Each Mii class (Brawler, Swordfighter, Gunner) has four special slots (neutral, side, up, down) with three variants
// each. Players write a loadout as four digits, one per slot in that order ("1312": the third neutral, the first side,
// the second up and the second down). The sim carries it as one byte, two bits a slot (the variant 0..2 for the digit
// 1..3, the neutral slot in the low bits), so the byte 0 is the default loadout 1111 and every other fighter's.
//
// The loadout is part of the match setup: the select screen keeps it per player (MenuState.mii), the match descriptor
// holds the picked Mii's (MatchSlot.loadout), the Sim binds it per port (sim_set_loadout) and a game module reads it
// through sm_entity_loadout. It is fixed for the match, never in the World or its snapshots.
#pragma once
#include "sm_assets.h"
#include "sm_types.h"

enum { SM_MII_BRAWLER, SM_MII_SWORDFIGHTER, SM_MII_GUNNER, SM_MII_CLASSES };
enum { SM_MII_N, SM_MII_S, SM_MII_HI, SM_MII_LW, SM_MII_SLOTS };
#define SM_MII_VARIANTS 3

// The packed byte's variant (0..2) for a slot, with a variant set into it.
static inline s32 sm_loadout_variant(u8 packed, s32 slot) { return (s32)(packed >> (slot * 2) & 3u); }
static inline u8 sm_loadout_with(u8 packed, s32 slot, s32 variant)
{
    return (u8)((packed & ~(3u << (slot * 2))) | ((u32)variant & 3u) << (slot * 2));
}
// A loadout from its four digits ("1312"; 1..3 each), 0 for a string that is not one.
u8 sm_loadout_parse(const char *digits);
// The four digits of a packed loadout, NUL-terminated (out holds 5).
void sm_loadout_digits(u8 packed, char out[5]);
// Whether every slot holds a variant 0..2 (a byte from a peer or a file is checked before use).
static inline bool sm_loadout_valid(u8 packed) { return (packed & packed >> 1 & 0x55u) == 0; }

// The Mii class a fighter name is ("miifighter" Brawler, "miiswordsman" Swordfighter, "miigunner" Gunner), -1 for another.
s32 sm_mii_class(const char *fighter_name);
// The same from the roster id ("mii_brawler", "mii_swordfighter", "mii_gunner").
s32 sm_mii_class_id(const char *roster_id);

// The move a variant is (the game's own names: "Shot Put" ...), for the select screen's hover.
const char *sm_mii_move_name(s32 cls, s32 slot, s32 variant);

// Whether a game's module runs a variant (game: SM_GAME_SM4SH or SM_GAME_ULTIMATE). The select screen greys out and refuses the
// ones that aren't; a variant this says no to also plays as the first if a descriptor carries it. A static table: it must
// answer the same on every machine (the select screen is synced state).
bool sm_mii_variant_ok(s32 game, s32 cls, s32 slot, s32 variant);
