// sm4sh_motion.c — see sm4sh_motion.h.
#include "sm4sh_motion.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>

#include "gen/sm4sh_param_labels.h"
#include "sm_be.h"

bool sm4sh_pack_parse(const u8 *d, u32 size, Sm4shPack *out)
{
    memset(out, 0, sizeof *out);
    if (size < 0x10 || memcmp(d, "KCAP", 4)) return false;
    u32 n = be_u32(d + 8);
    if (0x10 + 12ull * n > size) return false;
    out->e = calloc(n ? n : 1, sizeof *out->e);
    for (u32 i = 0; i < n; i++) {
        u32 so = be_u32(d + 0x10 + 4 * i), dof = be_u32(d + 0x10 + 4 * (n + i)), sz = be_u32(d + 0x10 + 4 * (2 * n + i));
        if (so >= size || dof > size || sz > size - dof || !memchr(d + so, 0, size - so)) continue;
        out->e[out->n++] = (Sm4shPackEntry){ (const char *)d + so, d + dof, sz };
    }
    return true;
}

void sm4sh_pack_free(Sm4shPack *p)
{
    free(p->e);
    memset(p, 0, sizeof *p);
}

bool sm4sh_anim_name(const char *entry, char *out, size_t outlen)
{
    // Fit<Fighter>Body<Part><G><nn><Name>.omo: the name follows the first capital+2-digit code after
    // "Body" (a part's name may end in a digit: FitFoxBodyFoxpt1A00Wait1.omo); without "Body", the
    // last code not preceded by a digit.
    size_t len = strlen(entry);
    if (len < 8 || strcasecmp(entry + len - 4, ".omo")) return false;
    const char *best = NULL, *body = strstr(entry, "Body");
    for (const char *p = body ? body + 4 : entry; p + 3 < entry + len - 4; p++)
        if (isupper((unsigned char)p[0]) && isdigit((unsigned char)p[1]) && isdigit((unsigned char)p[2]) && p > entry &&
            (body || !isdigit((unsigned char)p[-1]))) {
            best = p;
            if (body) break;
        }
    if (!best) return false;
    size_t n = (size_t)(entry + len - 4 - (best + 3));
    if (n == 0 || n + 1 > outlen) return false;
    memcpy(out, best + 3, n);
    out[n] = 0;
    return true;
}

u32 sm4sh_crc32_lower(const char *s)
{
    char buf[256];
    size_t n = 0;
    for (; s[n] && n < sizeof buf - 1; n++) buf[n] = (char)tolower((unsigned char)s[n]);
    return (u32)crc32(0, (const Bytef *)buf, (uInt)n);
}

typedef struct Cand { u32 hash; char name[48]; } Cand;
typedef struct Cands { Cand *c; u32 n, cap; const char *prefix; } Cands;

static void cand(Cands *cs, const char *name)
{
    if (!name[0] || strlen(name) >= 48) return;
    if (cs->n == cs->cap) cs->c = realloc(cs->c, sizeof *cs->c * (cs->cap = cs->cap ? cs->cap * 2 : 1024));
    Cand *c = &cs->c[cs->n++];
    char full[112];   // (the hash is of the prefix and the name, the name kept plain: Kirby's copies, sm4sh_motions_fill_copy)
    snprintf(full, sizeof full, "%s%s", cs->prefix, name);
    c->hash = sm4sh_crc32_lower(full);
    snprintf(c->name, sizeof c->name, "%s", name);
}

static int cand_cmp(const void *a, const void *b)
{
    u32 x = ((const Cand *)a)->hash, y = ((const Cand *)b)->hash;
    return x < y ? -1 : x > y;
}

// Motion names that are not an animation name plus a common suffix (found by hashing guesses
// against mtable; claim sm4sh.motion.names).
static const char *const kExtraNames[] = {
    "JumpFront", "JumpFrontMini", "JumpBack", "JumpBackMini", "JumpAerialFront", "JumpAerialBack", "SquatWait1",
    "AttackS3", "AttackS4", "AttackS3w", "AttackS3s",   // (Ryu's light and strong forward tilt: sm4sh.ryu.motions)
    "SpecialSLanding",   // (Fox's air Illusion's landing: no animation of its own, claim sm4sh.s47.landing-motion)
    "SpecialNEndMax", "SpecialAirNEndMax",   // (the fully charged Shield Breaker plays SpecialNEnd's animation: sm4sh.sword.endmax-motion)
    "SpecialHi", "SpecialAirHi",   // (Lucario's Extreme Speed start: the animation file is SpecialHiStart, claim sm4sh.s4p.motion-alias)
    "SpecialNEatWait", "SpecialNEatWalkSlow", "SpecialNEatWalkMiddle", "SpecialNEatWalkFast", "SpecialNEatTurn", "SpecialNEatJump1",   // (the inhale's hold:
    "SpecialNEatJump2", "SpecialNEatLanding", "SpecialNEatFall",                                                                       // sm4sh.inhale.hold-motions)
    // (specials whose animation has another name: claim sm4sh.motion.anim-alias-specials)
    "SpecialN", "SpecialAirN", "SpecialNFire", "SpecialAirNFire", "SpecialNHoldMax", "SpecialAirNHoldMax", "SpecialLwHold",
    "SpecialAirLwHold", "SpecialSMiss", "SpecialAirSMiss", "SpecialHi2Fall", "SpecialHi2Landing", "FollowGuard",
    "SpecialNFireMax", "SpecialAirNFireMax", "SpecialNFireF", "SpecialNFireH", "SpecialAirNFireF", "SpecialAirNFireH",
    "SpecialLwWallEnd",
    "FollowWaitTurn", "FreeWaitTurn",   // (Rosalina's Luma after a turn: claim sm4sh.tico.wait-turn)
    "SpecialAirS",   // (Ryu: the air Tatsumaki loop, kind 545: its hash is this name; claim sm4sh.ryu.motions-air-s)
    "SpecialNHoming", "SpecialNHomingStart", "SpecialSHoldJump", "SpecialSDashHop",   // (Sonic's Homing Attack hover and flight, the Spin Dash's hop: claim sm4sh.sonic.motions)
    "ShoulderWait", "ShoulderWalkSlow", "ShoulderWalkMiddle", "ShoulderWalkFast", "ShoulderTurn", "ShoulderJumpSquat", "ShoulderJump",
    "ShoulderFall", "ShoulderLanding",   // (Donkey Kong's cargo carry: claim sm4sh.donkey.cargo-anims)
    "SuperLiftWait", "SuperLiftWalkSlow", "SuperLiftWalkMiddle", "SuperLiftWalkFast", "SuperLiftTurn", "SuperLiftJumpSquat", "SuperLiftJump",
    "SuperLiftFall", "SuperLiftLanding",   // (Donkey Kong's heavy item carry, kinds 0x211 .. 0x219: their hashes; claim sm4sh.donkey.super-lift)
    "SpecialNShootMax", "SpecialAirNShootMax",   // (Wii Fit Trainer's full-charge Sun Salutation: kinds 627 / 631, PB-S-MSC)
    "SpecialNEndMdl", "SpecialAirNEndMdl",       // (Ike's mid-charge Eruption: kinds 541 / 561, PB-S-MSC)
    "SpecialNMax", "SpecialAirNMax",             // (Donkey Kong's full Giant Punch: kinds 567 / 587, PB-X-SM4BRAWL)
    "Bind",                                      // (Disable's stun, kind 0xF2: FuraFura's animation held at frame 0, PB-S-ART2)
    "SpecialNShoot", "SpecialAirNShoot",         // (Pac-Man's Bonus Fruit throw, kinds 0x219 / 0x229: plays SpecialN's file, PB-S4-PACMAN)
    "SpecialSStart", "SpecialSDrive", "SpecialSRide",   // (Wario Bike's start, ride and getting on, kinds 0x261 / 0x26D / 0x269: the SpecialSB* files, PB-S4-VETERANS)
    "ItemLightGet", "ItemLightEat", "ItemLightThrowF", "ItemLightThrowB", "ItemLightThrowHi", "ItemLightThrowLw",   // (the common light item throws, kinds
    "ItemLightThrowF4", "ItemLightThrowB4", "ItemLightThrowHi4", "ItemLightThrowLw4",   // 0x111 .. 0x11B: Link's bomb throw, PB-W-S4-LINK; claim sm4sh.link.bomb-motions)
    "ItemLightThrowDash", "ItemLightThrowAirF", "ItemLightThrowAirB", "ItemLightThrowAirHi", "ItemLightThrowAirLw",   // (0x11D .. 0x126, CRC-32: Peach's
    "ItemLightThrowAirF4", "ItemLightThrowAirB4", "ItemLightThrowAirHi4", "ItemLightThrowAirLw4",                      // turnip, claim sm4sh.peach.turnip-motions)
    "CeilDamage",   // (the ceiling's bounce, kind 0x100: PB-W-S4-MECH10)
    "AttackS4Hold", "AttackHi4Hold", "AttackLw4Hold",   // (the smashes' charges, kinds 0x62 / 0x64 / 0x67: the *Charge files; claim sm4sh.smash.hold-motion)
    "ItemLightWalkGet", "ItemLightWalkEat", "ItemLightThrowDrop", "ItemHeavyGet",   // (0x112, 0x114, 0x11E, 0x127: the item module, PB-W-S4-ITEMS)
    "SwordSwing1", "SwordSwing3", "SwordSwing4", "SwordSwing4Hold", "SwordSwingDash", "BatSwing1", "BatSwing3", "BatSwing4", "BatSwingDash",   // (0x133 .. 0x13C)
    "ItemHeavyWalk", "ItemHeavyWalk1", "ItemHeavyWalk2", "ItemHeavyThrowF", "ItemHeavyThrowB", "ItemHeavyThrowHi", "ItemHeavyThrowLw",   // (0x128 .. 0x130: the heavy
    "ItemHeavyThrowF4", "ItemHeavyThrowB4",                                                                                             // items, PB-W-S4-ITEMS2)
    "ShootLegsWait", "ShootLegsSlowF", "ShootLegsMiddleF", "ShootLegsFastF", "ShootLegsBrakeF", "ShootLegsDashF", "ShootLegsSlowB",   // (0x163 .. 0x16F: a
    "ShootLegsMiddleB", "ShootLegsFastB", "ShootLegsBrakeB", "ShootLegsDashB", "ShootLegsJumpSquat", "ShootLegsLanding",               // gun's legs, PB-W-S4-ITEMS3)
    "SpecialSHitEnd",   // (Peach Bomber's bounce off a body, kind 0x235: its hash D3CDF880; claim sm4sh.peach.bomber-search)
    "SpecialS3_1", "SpecialAirS3_1",   // (the Mii Swordfighter's Chakram, kinds 0x231 / 0x232: their hashes 008039AA / D75AC823; claim sm4sh.mii.chakram-motion)
    "SpecialS4", "SpecialS5", "SpecialS6", "SpecialS7", "SpecialS8", "SpecialS9",   // (Mr. Game & Watch's Judge 4 .. 9, kinds 0x227 .. 0x23B and
    "SpecialAirS4", "SpecialAirS5", "SpecialAirS6", "SpecialAirS7", "SpecialAirS8", "SpecialAirS9",   // 0x24B .. 0x25F: all play SpecialS.omo, claim sm4sh.gamewatch.judge-motions)
    "SpecialLwBatWithin", "SpecialAirLwBatWithin",   // (Bayonetta's Bat Within, kinds 0x23F / 0x240: hashes EAAD1BA2 / 512B98E7, no file of their own; claim sm4sh.bayonetta.bat-motion)
    "SpecialLwBreakR", "SpecialLwBreakL", "SpecialAirLwBreakR", "SpecialAirLwBreakL",   // (Pit's broken orbitars' end, kinds 0x28B / 0x287 / 0x2BB / 0x2B7:
                                                                                        // hashes DC2C2074 / 26231D17 / 9B1BAAC0 / 611497A3; claim sm4sh.pit.orbitar-break)
};
static const char *const kSuffix[] = { "", "1", "2", "3", "L", "R", "_C2", "_C3", "Hi", "Lw", "S", "F", "B", "N", "Air",
                                       "Start", "End", "Loop", "Front", "Back", "Mini" };

// Motion -> animation aliases (claim sm4sh.motion.anim-alias).
static const struct { const char *motion, *anim; } kAlias[] = {
    { "JumpFront", "JumpF" }, { "JumpFrontMini", "JumpF" }, { "JumpBack", "JumpB" }, { "JumpBackMini", "JumpB" },
    { "JumpAerialFront", "JumpAerialF" }, { "JumpAerialBack", "JumpAerialB" }, { "SquatWait1", "SquatWait" },
    { "AttackS3", "AttackS3S" }, { "AttackS4", "AttackS4S" }, { "AttackS3w", "AttackS3Sw" }, { "AttackS3s", "AttackS3Ss" },
    { "SpecialSLanding", "SpecialSEnd" },
    { "SpecialLwBatWithin", "SpecialLw" }, { "SpecialAirLwBatWithin", "SpecialAirLw" },   // (Bat Within runs on the stance's file: its end 66, the stance's slide to 29.98, sp_bayonetta_wt_mii)
    { "SpecialNEndMax", "SpecialNEnd" }, { "SpecialAirNEndMax", "SpecialAirNEnd" },
    { "Bind", "FuraFura" },   // (claim sm4sh.mewtwo.bind-motion: the end frame is FuraFura's, 110 on Fox)
    // Tried only when the motion's own name has no file (claim sm4sh.motion.anim-alias-specials), in order:
    // Link's / Toon Link's held bow (SpecialN, a looping kind between SpecialNStart and SpecialNEnd) plays
    // SpecialNLoop, Wii Fit Trainer's SpecialN (then SpecialNHold) SpecialNStart; Samus's charge shot
    // (charged or not) SpecialN; Pit's Guardian Orbitars held SpecialLw; Cloud's Climhazzard's second part
    // (SpecialHi2Fall, SpecialHi2End, SpecialHi2Landing) SpecialHiFall, SpecialHiFallEnd, SpecialHiLanding; Yoshi's egg
    // shield its Guard, his one air jump JumpAerialF both ways; Rosalina's Luma guarding its Shield.
    { "SpecialN", "SpecialNLoop" }, { "SpecialN", "SpecialNStart" }, { "SpecialAirN", "SpecialAirNLoop" },
    { "SpecialAirN", "SpecialAirNStart" }, { "SpecialNFire", "SpecialN" }, { "SpecialAirNFire", "SpecialAirN" },
    { "SpecialNFireMax", "SpecialN" }, { "SpecialAirNFireMax", "SpecialAirN" },
    { "SpecialNHoldMax", "SpecialNHold" }, { "SpecialAirNHoldMax", "SpecialAirNHold" },
    { "SpecialLwHold", "SpecialLw" }, { "SpecialAirLwHold", "SpecialAirLw" }, { "SpecialHi2Fall", "SpecialHiFall" },
    // the smashes' charges play their Charge files (FitFoxBodyMainC03AttackS4Charge: 61 frames, the hold's end frame 60), as the battering
    // items' SwordSwing4Hold plays Swing4Charge (claim sm4sh.smash.hold-motion)
    { "AttackS4Hold", "AttackS4Charge" }, { "AttackHi4Hold", "AttackHi4Charge" }, { "AttackLw4Hold", "AttackLw4Charge" },
    { "SpecialLwS", "SpecialLw" }, { "SpecialAirLwS", "SpecialAirLw" },   // (Wii Fit Trainer's Deep Breathing hold: end 48, sp_wiifit_lw_p40 390; claim sm4sh.wiifit.deep-breathing)
    { "SpecialHi2End", "SpecialHiFallEnd" }, { "SpecialHi2Landing", "SpecialHiLanding" },
    { "GuardDamage", "Guard" }, { "JumpAerialBack", "JumpAerialF" }, { "FollowGuard", "Shield" },
    // Donkey Kong's cargo carry: the Shoulder* motions (their hashes are those names) play the ThrowF* files (claim
    // sm4sh.donkey.cargo-anims)
    { "ShoulderWait", "ThrowFWait" }, { "ShoulderWalkSlow", "ThrowFWalkSlow" }, { "ShoulderWalkMiddle", "ThrowFWalkMiddle" },
    { "ShoulderWalkFast", "ThrowFWalkFast" }, { "ShoulderTurn", "ThrowFTurn" }, { "ShoulderJumpSquat", "ThrowFJumpSquat" },
    { "ShoulderJump", "ThrowFJump" }, { "ShoulderFall", "ThrowFFall" }, { "ShoulderLanding", "ThrowFLanding" },
    // his heavy item carry (SuperLift*, 0x211 .. 0x219, statuses 0x157 .. 0x15F) has no files of its own: the same shoulder poses (claim
    // sm4sh.donkey.super-lift)
    { "SuperLiftWait", "ThrowFWait" }, { "SuperLiftWalkSlow", "ThrowFWalkSlow" }, { "SuperLiftWalkMiddle", "ThrowFWalkMiddle" },
    { "SuperLiftWalkFast", "ThrowFWalkFast" }, { "SuperLiftTurn", "ThrowFTurn" }, { "SuperLiftJumpSquat", "ThrowFJumpSquat" },
    { "SuperLiftJump", "ThrowFJump" }, { "SuperLiftFall", "ThrowFFall" }, { "SuperLiftLanding", "ThrowFLanding" },
    { "SpecialNShootMax", "SpecialNShoot" }, { "SpecialAirNShootMax", "SpecialAirNShoot" },   // (no file of their own: the shot's)
    { "SpecialNEndMdl", "SpecialNEnd" }, { "SpecialAirNEndMdl", "SpecialAirNEnd" },             // (as SpecialNEndMax's)
    { "SpecialNMax", "SpecialN" }, { "SpecialAirNMax", "SpecialAirN" },                         // (the full punch: the punch's file)
    // Wario Bike: Wario's start, ride and getting on play the SpecialSB* files (the ends 19 and 38 the traces show, sp_wario_s_ground 380 / 399;
    // claim sm4sh.wario.bike-ride)
    { "SpecialSStart", "SpecialSBStart" }, { "SpecialSDrive", "SpecialSBDrive" }, { "SpecialSRide", "SpecialSBRide" },
    // Dedede's empty-handed side special (the Gordo still out) plays the throw's file: the same end frame (79) and root motion
    // (sp_dedede_gordo_twice 471 .. 479 steps as 381 .. 389; claim sm4sh.dedede.side-empty-motion)
    { "SpecialSMiss", "SpecialSStart" }, { "SpecialAirSMiss", "SpecialAirSStart" },
    // Sonic's (claim sm4sh.sonic.motions): the Homing Attack's hover and flight play the spin's file (end 360), the Spin Dash's hop the dash loop's
    { "SpecialNHomingStart", "SpecialNSpin" }, { "SpecialNHoming", "SpecialNSpin" }, { "SpecialSDashHop", "SpecialSDashLw" },

    // Kirby's and Dedede's hold after the inhale play the Eat* files (SpecialNEatWait: EatWait, 81 frames, the swallowed fighter on ThrowN moving with it;
    // claim sm4sh.inhale.hold-motions)
    { "SpecialNEatWait", "EatWait" }, { "SpecialNEatWalkSlow", "EatWalkSlow" }, { "SpecialNEatWalkMiddle", "EatWalkMiddle" },
    { "SpecialNEatWalkFast", "EatWalkFast" }, { "SpecialNEatTurn", "EatTurn" }, { "SpecialNEatJump1", "EatJump1" }, { "SpecialNEatJump2", "EatJump2" },
    { "SpecialNEatLanding", "EatLanding" },
    { "SpecialAirS", "SpecialS" },   // (Ryu: no file of its own, the ground loop: end frame 16)
    // Captain Falcon's Raptor Boost ends play the dash's files (SpecialS, SpecialAirS: the strike's pose; the boxes on joint 16 sit where the game's
    // do, sp_captain_s_air_hit 370; claim sm4sh.captain.raptor-search)
    { "SpecialSEnd", "SpecialS" }, { "SpecialAirSEnd", "SpecialAirS" },
    { "SpecialSHitEnd", "SpecialAirSEnd" },   // (Peach Bomber's bounce: no file of its own, the air end's (end frame 51, sp_peach_s_hit 425 ..))
    { "SpecialNShoot", "SpecialN" }, { "SpecialAirNShoot", "SpecialAirN" },   // (Pac-Man's throw: his SpecialN file; claim sm4sh.pacman.fruit-motions)
    // the light item throws play the LightThrow* files, the smash throws the same direction's (claim sm4sh.link.bomb-motions)
    { "ItemLightThrowF", "LightThrowF" }, { "ItemLightThrowB", "LightThrowB" }, { "ItemLightThrowHi", "LightThrowHi" }, { "ItemLightThrowLw", "LightThrowLw" },
    { "ItemLightThrowF4", "LightThrowF" }, { "ItemLightThrowB4", "LightThrowB" }, { "ItemLightThrowHi4", "LightThrowHi" }, { "ItemLightThrowLw4", "LightThrowLw" },
    // the air ones have no file of their own in Peach's pack (the game reports ends 30 and 25 for AirF4 / AirLw4: sm4sh_match.c end_fixed): the ground
    // throw's pose of that direction stands in for the picture (claim sm4sh.peach.turnip-motions)
    { "ItemLightThrowDash", "LightThrowDash" },
    { "ItemLightThrowAirF", "LightThrowF" }, { "ItemLightThrowAirB", "LightThrowB" }, { "ItemLightThrowAirHi", "LightThrowHi" }, { "ItemLightThrowAirLw", "LightThrowLw" },
    { "ItemLightThrowAirF4", "LightThrowF" }, { "ItemLightThrowAirB4", "LightThrowB" }, { "ItemLightThrowAirHi4", "LightThrowHi" }, { "ItemLightThrowAirLw4", "LightThrowLw" },

    { "Attack100End", "AttackEnd" },   // (the rapid jab's finisher, kind 0x55: its hash is this name, its file AttackEnd; claim sm4sh.attack.rapid-jab)
    // the ceiling's bounce (kind 0x100, CeilDamage: its hash) has no file of its own and plays StopCeil's (the game's end frame 8, mech_ceil4_d464j500a1
    // 521; claim sm4sh.wall.ceiling-bounce-place)
    { "CeilDamage", "StopCeil" },
    // Pit's and Dark Pit's broken orbitars' end has no file of its own: the plain end's (the game's end frame 40, Wait at its frame 40:
    // sp_pit_lw_break 466 .. 506; claim sm4sh.pit.orbitar-break)
    { "SpecialLwBreakR", "SpecialLwEndR" }, { "SpecialLwBreakL", "SpecialLwEndL" },
    { "SpecialAirLwBreakR", "SpecialAirLwEndR" }, { "SpecialAirLwBreakL", "SpecialAirLwEndL" },
    // the item module's (PB-W-S4-ITEMS; claims sm4sh.item.pickup, sm4sh.item.swing): the pickups play LightGet / LightEat (the walking pickup's
    // own LightWalkEat where the pack has it), the battering items' swings the Swing* files (the bat's smash its Swing4Bat)
    { "ItemLightGet", "LightGet" }, { "ItemLightWalkGet", "LightGet" }, { "ItemLightEat", "LightEat" }, { "ItemLightWalkEat", "LightWalkEat" },
    { "ItemLightWalkEat", "LightEat" },
    { "SwordSwing1", "Swing1" }, { "SwordSwing3", "Swing3" }, { "SwordSwing4", "Swing4" }, { "SwordSwing4Hold", "Swing4Charge" }, { "SwordSwingDash", "SwingDash" },
    { "BatSwing1", "Swing1" }, { "BatSwing3", "Swing3" }, { "BatSwing4", "Swing4Bat" }, { "BatSwing4", "Swing4" }, { "BatSwingDash", "SwingDash" },
    // the heavy items' (PB-W-S4-ITEMS2): the pack's Heavy* files (FitFoxBodyMainH03HeavyGet ..); the walks play HeavyWalk, the smash throws the plain ones
    { "ItemHeavyGet", "HeavyGet" }, { "ItemHeavyWalk", "HeavyWalk" }, { "ItemHeavyWalk1", "HeavyWalk" }, { "ItemHeavyWalk2", "HeavyWalk" },
    { "ItemHeavyThrowF", "HeavyThrowF" }, { "ItemHeavyThrowB", "HeavyThrowB" }, { "ItemHeavyThrowHi", "HeavyThrowHi" }, { "ItemHeavyThrowLw", "HeavyThrowLw" },
    { "ItemHeavyThrowF4", "HeavyThrowF" }, { "ItemHeavyThrowB4", "HeavyThrowB" },
    // a gun's (PB-W-S4-ITEMS3): the legs' motions under the fire play the ItemLegs* files (ShootLegsWait: FitFoxBodyMainH10ItemLegsWait)
    { "ShootLegsWait", "ItemLegsWait" }, { "ShootLegsSlowF", "ItemLegsSlowF" }, { "ShootLegsMiddleF", "ItemLegsMiddleF" }, { "ShootLegsFastF", "ItemLegsFastF" },
    { "ShootLegsBrakeF", "ItemLegsBrakeF" }, { "ShootLegsDashF", "ItemLegsDashF" }, { "ShootLegsSlowB", "ItemLegsSlowB" }, { "ShootLegsMiddleB", "ItemLegsMiddleB" },
    { "ShootLegsFastB", "ItemLegsFastB" }, { "ShootLegsBrakeB", "ItemLegsBrakeB" }, { "ShootLegsDashB", "ItemLegsDashB" },
    { "ShootLegsJumpSquat", "ItemLegsJumpSquat" }, { "ShootLegsLanding", "ItemLegsLanding" },
    // the Mii Swordfighter's Chakram throw plays the SpecialS31 / SpecialAirS31 files (FitMiiSwordsmanBodyMainD01SpecialS31; claim sm4sh.mii.chakram-motion)
    { "SpecialS3_1", "SpecialS31" }, { "SpecialAirS3_1", "SpecialAirS31" },
    // Kirby's Hammer swing (his 0x171, kinds 0x2B5 / 0x2B9, hashes 4FF2D935 / 6147D6D4: no file of their own) plays SpecialS.omo / SpecialAirS.omo:
    // the game's end frame 62 (sp_kirby_s_dash 405 ..), where the motion without a file kept the start's 15 and the swing was never posed
    // (the playtest's "Kirby's hammer does not show", 2026-12-28_145743 note 1; claim sm4sh.kirby.hammer-motion)
    { "SpecialSS", "SpecialS" }, { "SpecialAirSS", "SpecialAirS" },
};
#define ALIAS_PREFERRED 14   // kAlias's first entries replace the name; the rest are fallbacks

static const Sm4shPackEntry *find_anim(const Sm4shPack *pk, const char *anim);
const Sm4shPackEntry *sm4sh_pack_find_anim(const Sm4shPack *pk, const char *anim) { return find_anim(pk, anim); }

static const Sm4shPackEntry *find_anim(const Sm4shPack *pk, const char *anim)
{
    char nm[64];
    for (u32 i = 0; pk && i < pk->n; i++)
        if (sm4sh_anim_name(pk->e[i].name, nm, sizeof nm) && !strcasecmp(nm, anim)) return &pk->e[i];
    return NULL;
}

// The file a motion's animation name `anim` plays: its own, else by the file-name rules (in order).
static const Sm4shPackEntry *resolve_anim(const Sm4shPack *pk, const char *anim)
{
    char buf[96];
    const Sm4shPackEntry *e = find_anim(pk, anim);
    size_t al = strlen(anim);
    // Fox's, Falco's and Pit's stage taunts (their Lylat Cruise / Palutena's Temple conversations: the J03 group's AppealSStart, AppealSR / L and
    // AppealSEnd files) share their names with the side taunt's kinds AppealSR / L, which play the J01 side-less AppealS (appeal_fox_s: motion
    // 425 runs to its end frame 85, J01AppealS's, not J03AppealSR's 306; claim sm4sh.anim.appeal-stage-group)
    if (e && strstr(e->name, "J03Appeal") && al > 7 && (anim[al - 1] == 'R' || anim[al - 1] == 'L')) {
        snprintf(buf, sizeof buf, "%.*s", (int)(al - 1), anim);
        const Sm4shPackEntry *plain = find_anim(pk, buf);
        if (plain) e = plain;
    }
    if (!e) {   // its first part's (Cloud's SpecialHi plays SpecialHi1.omo; claim sm4sh.motion.anim-first-part)
        snprintf(buf, sizeof buf, "%s1", anim);
        e = find_anim(pk, buf);
    }
    if (!e && (!strncmp(anim, "Follow", 6) || !strncmp(anim, "Free", 4)))   // (an article's forms: FollowWait1 plays Wait1)
        e = find_anim(pk, anim + (anim[1] == 'o' ? 6 : 4));
    // (Rosalina's Luma's stand after a turn: FollowWaitTurn and FreeWaitTurn, motions 37 and 62 by their hashes, play TurnWait and
    // FreeTurnWait; claim sm4sh.tico.wait-turn)
    if (!e && !strcmp(anim, "FollowWaitTurn")) e = find_anim(pk, "TurnWait");
    if (!e && !strcmp(anim, "FreeWaitTurn")) e = find_anim(pk, "FreeTurnWait");
    if (!e && (!strcmp(anim, "SpecialHi") || !strcmp(anim, "SpecialAirHi"))) {   // (the start's file: claim sm4sh.s4p.motion-alias)
        snprintf(buf, sizeof buf, "%sStart", anim);
        e = find_anim(pk, buf);
    }
    // and the other way: SpecialS1 animated by SpecialS; a second part too (Pikachu's second Quick Attack zip
    // SpecialAirHi2 plays SpecialAirHi: claim sm4sh.motion.anim-alias-specials)
    // (Mr. Game & Watch's nine Judge motions SpecialS1 .. SpecialS9 share SpecialS.omo: claim sm4sh.gamewatch.judge-motions)
    const char top = !strncmp(anim, "SpecialS", 8) || !strncmp(anim, "SpecialAirS", 11) ? '9' : '3';
    if (!e && al > 2 && anim[al - 1] >= '1' && anim[al - 1] <= top && !(anim[al - 2] >= '0' && anim[al - 2] <= '9')) {
        snprintf(buf, sizeof buf, "%.*s", (int)(al - 1), anim);
        e = find_anim(pk, buf);
    }
    // a taunt the same both ways has one animation without the side (Mario's AppealHi.omo plays
    // AppealHiR and AppealHiL; the select screen's kDemoAlt, sm4sh_model.c)
    if (!e && al > 7 && !strncmp(anim, "Appeal", 6) && (anim[al - 1] == 'R' || anim[al - 1] == 'L')) {
        snprintf(buf, sizeof buf, "%.*s", (int)(al - 1), anim);
        e = find_anim(pk, buf);
    }
    // a motion named without a side, its files with one: the right-facing file (its facing-left copy, a later
    // kind of the same hash, the L one: below; Palutena's SpecialLw1 plays SpecialLw1R.omo)
    if (!e) {
        snprintf(buf, sizeof buf, "%sR", anim);
        e = find_anim(pk, buf);
    }
    return e;
}

// Names the motions (all, or with a prefix only those still unnamed) by hashing candidate names made from main_pac's
// animations; the animation is looked up in main_pac by the plain name. Returns how many it named.
static u32 name_motions(Sm4shMotionSet *ms, const Sm4shPack *main_pac, const char *prefix, u8 pack)
{
    u32 named = 0;
    Cands cs = { .prefix = prefix ? prefix : "" };
    char nm[64], buf[96];
    for (u32 i = 0; main_pac && i < main_pac->n; i++) {
        if (!sm4sh_anim_name(main_pac->e[i].name, nm, sizeof nm)) continue;
        for (int s = 0; s < SM_ARRAY_COUNT(kSuffix); s++) {
            snprintf(buf, sizeof buf, "%s%s", nm, kSuffix[s]);
            cand(&cs, buf);
        }
        // an article's follow and free forms of its animations (Rosalina's Luma: FollowWait1 plays Wait1)
        for (int p = 0; p < 2; p++) {
            snprintf(buf, sizeof buf, "%s%s", p ? "Free" : "Follow", nm);
            cand(&cs, buf);
        }
        // a motion animated by its first part's file (Cloud's SpecialHi plays SpecialHi1.omo; claim
        // sm4sh.motion.anim-first-part): the name without the 1
        size_t l = strlen(nm);
        if (l > 1 && nm[l - 1] == '1' && !(nm[l - 2] >= '0' && nm[l - 2] <= '9')) {
            snprintf(buf, sizeof buf, "%.*s", (int)(l - 1), nm);
            cand(&cs, buf);
        }
        // a motion named without the side its files have (Palutena's SpecialLw1: SpecialLw1R.omo, SpecialLw1L.omo)
        if (l > 1 && (nm[l - 1] == 'R' || nm[l - 1] == 'L')) {
            snprintf(buf, sizeof buf, "%.*s", (int)(l - 1), nm);
            cand(&cs, buf);
        }
    }
    for (int i = 0; i < SM_ARRAY_COUNT(kExtraNames); i++) cand(&cs, kExtraNames[i]);
    // First word of the community motion labels ("AttackS4Charge (Charging Forward Smash)").
    for (int i = 0; i < SM_ARRAY_COUNT(kSm4shLabels_fp_vl); i++) {
        const Sm4shParamLabel *l = &kSm4shLabels_fp_vl[i];
        if (!l->entry || l->group != 0) continue;
        size_t k = 0;
        while (l->name[k] && l->name[k] != ' ' && l->name[k] != '(' && k < sizeof nm - 1) nm[k] = l->name[k], k++;
        nm[k] = 0;
        cand(&cs, nm);
    }
    // Cloud's Limit forms: each special motion has a twin named <name>_LB (SpecialN_LB, SpecialAirN_LB, SpecialS1_LB, ...; the hashes match the
    // motion table's unnamed kinds 0x212, 0x214, 0x216: claim sm4sh.meter.cloud-limit), animated by the plain motion's file
    for (u32 i = 0, n0 = cs.n; i < n0; i++) {
        snprintf(buf, sizeof buf, "%s_LB", cs.c[i].name);
        cand(&cs, buf);
    }
    qsort(cs.c, cs.n, sizeof *cs.c, cand_cmp);
    // a special's air kinds that have no file of their own (Ike's SpecialAirSStart .. SpecialAirSEnd, 0x24D .. 0x25D: their hashes are those names,
    // 63D208D1 ..) are named after the ground files' names, so that they play the ground one's file (the fallback below): the game reports the
    // ground file's end frame for them (sp_ike_s_air 390: kind 589, end 17, SpecialSStart's). Before, they were nameless, without an animation
    // (the model stood in its bind pose) and with no end, so the air Quick Draw's start never ended (playtest 2026-12-23; claim
    // sm4sh.motion.air-kind-names). Tried only for a kind no other name matched, so the names found before stay as they were.
    Cands air = { .prefix = cs.prefix };
    for (u32 i = 0; i < cs.n; i++) {
        const char *s = cs.c[i].name;
        if (strncmp(s, "Special", 7) || !strncmp(s, "SpecialAir", 10)) continue;
        snprintf(buf, sizeof buf, "SpecialAir%s", s + 7);
        cand(&air, buf);
    }
    if (air.n) qsort(air.c, air.n, sizeof *air.c, cand_cmp);
    for (u32 k = 0; k < ms->n; k++) {
        Sm4shMotion *m = &ms->m[k];
        if (!m->hash || m->name[0]) continue;
        Cand key = { m->hash, "" };
        const Cand *c = bsearch(&key, cs.c, cs.n, sizeof *cs.c, cand_cmp);
        if (!c && air.n) c = bsearch(&key, air.c, air.n, sizeof *air.c, cand_cmp);
        if (!c) continue;
        snprintf(m->name, sizeof m->name, "%s%s", cs.prefix, c->name);
        m->pack = pack;
        ms->named++;
        named++;
        // the animation: a preferred alias's, else the name's own, else the fallback aliases' (kAlias), each
        // with the file-name rules of resolve_anim; a SpecialAir motion with none of its own plays the ground
        // one's (Samus's SpecialAirNFire: claim sm4sh.motion.anim-alias-specials)
        // (a Limit twin is animated as the motion it doubles: the name without "_LB")
        char mbase[48];
        size_t ml = strlen(c->name);
        snprintf(mbase, sizeof mbase, "%.*s", (int)(ml > 3 && !strcmp(c->name + ml - 3, "_LB") ? ml - 3 : ml), c->name);
        const char *mn = mbase;
        const char *anim = mn;
        for (int a = 0; a < ALIAS_PREFERRED; a++)
            if (!strcasecmp(mn, kAlias[a].motion)) anim = kAlias[a].anim;
        // Pac-Man's Bonus Fruit: kind SpecialN is the 8-frame start (the game's end frame 7), and his file SpecialN the throw's (48 frames,
        // played by the SpecialNShoot kind). A fighter with a Start, a Hold and a Cancel file for the move plays the start for its SpecialN
        // kind (claim sm4sh.pacman.fruit-motions).
        char pm[48];
        if (!strcmp(mn, "SpecialN") || !strcmp(mn, "SpecialAirN")) {
            const char *sfx[3] = { "Start", "Hold", "Cancel" };
            bool all = true;
            for (int q = 0; q < 3 && all; q++) {
                snprintf(buf, sizeof buf, "%s%s", mn, sfx[q]);
                all = find_anim(main_pac, buf) != NULL;
            }
            if (all) snprintf(pm, sizeof pm, "%sStart", mn), anim = pm;
        }
        m->omo = resolve_anim(main_pac, anim);
        if (!m->omo) m->omo = resolve_anim(main_pac, anim = mn);
        char ground[48];
        snprintf(ground, sizeof ground, "Special%s", strlen(mn) > 10 ? mn + 10 : "");
        // (a fallback alias found only by its right-facing file is the last resort, after the ground motion's: Jigglypuff's air Rollout
        // SpecialAirN plays SpecialN, as its hurtboxes show (sp_purin_n_air_miss 410 .., the hold's pose), not SpecialAirNStartR; claim
        // sm4sh.motion.anim-alias-specials)
        const Sm4shPackEntry *sided = NULL;
        const char *sided_anim = NULL;
        for (int pass = 0; pass < 2 && !m->omo; pass++) {
            const char *nm2 = pass ? ground : mn;
            if (pass && strncmp(mn, "SpecialAir", 10)) break;
            if (pass && (m->omo = resolve_anim(main_pac, nm2))) { anim = nm2; break; }
            for (int a = ALIAS_PREFERRED; a < SM_ARRAY_COUNT(kAlias) && !m->omo; a++) {
                if (strcasecmp(nm2, kAlias[a].motion)) continue;
                const Sm4shPackEntry *f = resolve_anim(main_pac, kAlias[a].anim);
                char fn[64];
                snprintf(buf, sizeof buf, "%sR", kAlias[a].anim);
                if (f && !pass && sm4sh_anim_name(f->name, fn, sizeof fn) && !strcasecmp(fn, buf) && !strncmp(mn, "SpecialAir", 10)) {
                    if (!sided) sided = f, sided_anim = kAlias[a].anim;
                    continue;
                }
                if ((m->omo = f)) anim = kAlias[a].anim;
            }
        }
        if (!m->omo && sided) m->omo = sided, anim = sided_anim;
        // A later kind with an earlier one's hash is its facing-left copy, animated by the "L" file when there
        // is one (Fox's SpecialLw* kinds 0x263.. play SpecialLwStartL.omo ..; claim sm4sh.anim.left-copy)
        for (u32 j = 0; j < k; j++) {
            if (ms->m[j].hash != m->hash) continue;
            snprintf(buf, sizeof buf, "%sL", anim);
            const Sm4shPackEntry *l = find_anim(main_pac, buf);
            if (l) m->omo = l;
            break;
        }
        if (m->omo) {
            sm4sh_anim_name(m->omo->name, m->anim, sizeof m->anim);
            ms->with_anim++;
        }
    }
    free(cs.c);
    free(air.c);
    return named;
}

void sm4sh_motions_build(Sm4shMotionSet *ms, const u8 *mtable, u32 mtable_size, const Sm4shPack *main_pac,
                         const u8 *vl_rows, u32 vl_nrows)
{
    memset(ms, 0, sizeof *ms);
    ms->n = mtable_size / 4;
    ms->m = calloc(ms->n ? ms->n : 1, sizeof *ms->m);
    for (u32 k = 0; k < ms->n; k++) {
        Sm4shMotion *m = &ms->m[k];
        m->hash = be_u32(mtable + 4 * k);
        if (vl_rows && k < vl_nrows) { memcpy(m->vl, vl_rows + 6 * k, 6); m->have_vl = true; }
    }
    name_motions(ms, main_pac, NULL, 0);
    // The falls' lean motions: the MSC plays kinds 37/38, 40/41 and 43/44 as Fall's, FallAerial's and
    // FallSpecial's second motion (msc script_581/582), and main.pac has their animations, but motion.mtable
    // gives them no hash (claim sm4sh.anim.fall-lean): named here.
    static const struct { u32 kind; const char *anim; } kLean[] = {
        { 37, "FallF" }, { 38, "FallB" }, { 40, "FallAerialF" }, { 41, "FallAerialB" }, { 43, "FallSpecialF" }, { 44, "FallSpecialB" },
    };
    for (int i = 0; i < SM_ARRAY_COUNT(kLean); i++) {
        Sm4shMotion *m = kLean[i].kind < ms->n ? &ms->m[kLean[i].kind] : NULL;
        if (!m || m->hash || m->omo) continue;
        m->omo = find_anim(main_pac, kLean[i].anim);
        if (!m->omo) continue;
        snprintf(m->name, sizeof m->name, "%s", kLean[i].anim);
        sm4sh_anim_name(m->omo->name, m->anim, sizeof m->anim);
        ms->with_anim++;
    }
    // A gun's fire (PB-W-S4-ITEMS3): the partial motions ItemShoot 0x98 plays on the upper body (its MSC's MotionModule 0x17 part 1: kind 0x170 on
    // the ground, item_raygun_fox 1190) have hashes no guessed name matched; they play ItemShoot / ItemShootAir (claim sm4sh.item.shoot-motions)
    static const struct { u32 hash; const char *name, *anim; } kShoot[] = {
        { 0x0C660475u, "ItemShoot_170", "ItemShoot" }, { 0x7499EF77u, "ItemShootAir_171", "ItemShootAir" },
        // Sonic's roll out of Spin Charge (kind 0x245, sp_sonic_lw_release 398: end frame 60, its box on the dash loop's joints): no name
        // found for its hash; it plays the Spin Dash loop's file (claim sm4sh.sonic.charge-release)
        { 0xEE21966Du, "SpecialSDashCharge_245", "SpecialLwHold" },
    };
    for (u32 k = 0; k < ms->n; k++)
        for (int i = 0; i < SM_ARRAY_COUNT(kShoot); i++) {
            Sm4shMotion *m = &ms->m[k];
            if (m->hash != kShoot[i].hash || m->name[0]) continue;
            snprintf(m->name, sizeof m->name, "%s", kShoot[i].name);
            ms->named++;
            m->omo = find_anim(main_pac, kShoot[i].anim);
            if (!m->omo) continue;
            sm4sh_anim_name(m->omo->name, m->anim, sizeof m->anim);
            ms->with_anim++;
        }
}

u32 sm4sh_motions_fill_copy(Sm4shMotionSet *ms, const Sm4shPack *pac, const char *prefix, u8 pack)
{
    return name_motions(ms, pac, prefix, pack);
}

u32 sm4sh_motions_fill(Sm4shMotionSet *ms, const Sm4shPack *pac)
{
    u32 n = 0;
    for (u32 k = 0; pac && k < ms->n; k++) {
        Sm4shMotion *m = &ms->m[k];
        if (m->omo || !m->name[0]) continue;
        m->omo = find_anim(pac, m->name);
        size_t l = strlen(m->name);
        if (!m->omo && l > 1 && (m->name[l - 1] == 'R' || m->name[l - 1] == 'L')) {   // one animation both ways (Entry.omo)
            char buf[48];
            snprintf(buf, sizeof buf, "%.*s", (int)(l - 1), m->name);
            m->omo = find_anim(pac, buf);
        }
        if (!m->omo) continue;
        sm4sh_anim_name(m->omo->name, m->anim, sizeof m->anim);
        // its vl row is all zeros (the "loops" flag 0), but the entrance plays once and ENTRY ends with it
        // (Wait at the motion's end: the traces' ENTRY lasts the animation's 120 frames, claim sm4sh.entry.flow)
        m->have_vl = false;
        ms->with_anim++;
        n++;
    }
    return n;
}

void sm4sh_motions_free(Sm4shMotionSet *ms)
{
    free(ms->m);
    memset(ms, 0, sizeof *ms);
}

s32 sm4sh_motion_find(const Sm4shMotionSet *ms, const char *name)
{
    u32 h = sm4sh_crc32_lower(name);
    for (u32 k = 0; k < ms->n; k++)
        if (ms->m[k].hash == h) return (s32)k;
    return -1;
}
