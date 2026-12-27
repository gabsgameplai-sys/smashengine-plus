// sm_mii.c — see sm_mii.h.
#include "sm_mii.h"

#include <string.h>

u8 sm_loadout_parse(const char *d)
{
    if (!d || strlen(d) != SM_MII_SLOTS) return 0;
    u8 p = 0;
    for (s32 i = 0; i < SM_MII_SLOTS; i++) {
        if (d[i] < '1' || d[i] > '3') return 0;
        p = sm_loadout_with(p, i, d[i] - '1');
    }
    return p;
}

void sm_loadout_digits(u8 packed, char out[5])
{
    for (s32 i = 0; i < SM_MII_SLOTS; i++) {
        s32 v = sm_loadout_variant(packed, i);
        out[i] = (char)('1' + (v > 2 ? 0 : v));
    }
    out[SM_MII_SLOTS] = 0;
}

s32 sm_mii_class(const char *n)
{
    if (!n) return -1;
    if (!strcmp(n, "miifighter")) return SM_MII_BRAWLER;
    if (!strcmp(n, "miiswordsman")) return SM_MII_SWORDFIGHTER;
    if (!strcmp(n, "miigunner")) return SM_MII_GUNNER;
    return -1;
}

s32 sm_mii_class_id(const char *id)
{
    if (!id) return -1;
    if (!strcmp(id, "mii_brawler")) return SM_MII_BRAWLER;
    if (!strcmp(id, "mii_swordfighter")) return SM_MII_SWORDFIGHTER;
    if (!strcmp(id, "mii_gunner")) return SM_MII_GUNNER;
    return -1;
}

// The moves in the order of the game's own variants: the first is the one the move set's motions call 1 (special_n1, special_s2 ...).
static const char *const kNames[SM_MII_CLASSES][SM_MII_SLOTS][SM_MII_VARIANTS] = {
    { { "Shot Put", "Flashing Mach Punch", "Exploding Side Kick" }, { "Onslaught", "Burning Dropkick", "Suplex" },
      { "Soaring Axe Kick", "Helicopter Kick", "Thrust Uppercut" }, { "Head-On Assault", "Feint Jump", "Counter Throw" } },
    { { "Gale Strike", "Shuriken of Light", "Blurring Blade" }, { "Airborne Assault", "Gale Stab", "Chakram" },
      { "Stone Scabbard", "Skyward Slash Dash", "Hero's Spin" }, { "Blade Counter", "Reversal Slash", "Power Thrust" } },
    { { "Charge Blast", "Laser Blaze", "Grenade Launch" }, { "Flame Pillar", "Stealth Burst", "Gunner Missile" },
      { "Lunar Launch", "Cannon Jump Kick", "Arm Rocket" }, { "Echo Reflector", "Bomb Drop", "Absorbing Vortex" } },
};

const char *sm_mii_move_name(s32 cls, s32 slot, s32 variant)
{
    if (cls < 0 || cls >= SM_MII_CLASSES || slot < 0 || slot >= SM_MII_SLOTS || variant < 0 || variant >= SM_MII_VARIANTS) return "";
    return kNames[cls][slot][variant];
}

// ref: the variants each game's module runs: Ultimate's through the game's own status scripts (ult_lua.c, claim ult.mii.loadout),
// Smash 4's through the entry statuses of sm4sh_status.c (claim sm4sh.mii.loadout). Filled in by those two tests' tables.
// (bit slot * 3 + variant)
static const u16 kOkUlt[SM_MII_CLASSES] = { 0xFFF, 0xFFF, 0xFFF };
// (Smash 4: every variant, entered through the game's own variant tables (claim sm4sh.mii.variant-tables), each checked against a Cemu
// recording of it (tests/sm4sh/mii_{b,sw,g}_*{2,3}*: the probe's `loadout` line, claim sm4sh.mii.custom-set); what they still do otherwise
// is divergence sm4sh.mii.variants.)
static const u16 kOkS4[SM_MII_CLASSES] = { 0xFFF, 0xFFF, 0xFFF };

bool sm_mii_variant_ok(s32 game, s32 cls, s32 slot, s32 variant)
{
    if (cls < 0 || cls >= SM_MII_CLASSES || slot < 0 || slot >= SM_MII_SLOTS || variant < 0 || variant >= SM_MII_VARIANTS) return false;
    if (variant == 0) return game == SM_GAME_SM4SH || game == SM_GAME_ULTIMATE;
    const u16 *t = game == SM_GAME_ULTIMATE ? kOkUlt : game == SM_GAME_SM4SH ? kOkS4 : NULL;
    return t && (t[cls] >> (slot * 3 + variant) & 1u);
}
