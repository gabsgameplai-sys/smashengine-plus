// ssb64_effect.h — SSB64's visual effects leave the sim as cosmetic events (ARCHITECTURE §2.1 rule 3),
// like its sounds (ssb64_sound.h). The sim says *which* effect starts *when* and *where*, at the places
// the game's code makes one (efManager*MakeEffect, ftParamMakeEffect, the motion scripts' effect ops);
// the presentation (ssb64_vfx.c) plays it: the particle banks, the model effects, their updates.
//
// Nothing here writes sim state or draws a random number: the game's own draws for its effects (a
// script effect's scatter, the sparks' speeds and angles, the 1-in-4 orbs) are the presentation's,
// from its own stream (the game draws them from its gameplay RNG; we don't reproduce those draws,
// research/ssb64/divergences.toml ssb64.vfx.rng). An event only reads what the sim already computed;
// with no event sink attached (the traces, the tests) the calls return at once.
//
// Events (SimEvent.kind; the emitting entity keys them and, for a fighter's effects, owns them):
//   SSB64_EV_EFX       an efManager effect at a world position: args[0] = SSB64_EFX_* | flags << 16,
//                      args[1..3] = the position (f32 bits, SSB64 units), args[4] = lr (s32),
//                      args[5] = a float argument (a rotation, a scale), args[6] = an int argument (a
//                      size/damage, a player, an index, a type), args[7] = a second float (0 unused).
//   SSB64_EV_FT_EFFECT ftParamMakeEffect (ref: ftparam.c): the motion script's effect ops 38/39 (and the
//                      colour animation's 13/14 the presentation runs itself) with their four words as
//                      the script has them (args[0..3]; ftMainParseMotionEvent), args[4] = lr, args[5] =
//                      1 for op 39 (is_scale_pos). The status code's direct calls use the same event with
//                      words built by ssb64_fx_param. The presentation places it from the World the step
//                      left (the joint's matrix, the attributes' effect joints and size, the floor).
//   SSB64_EV_ATTACH    an effect attached to the fighter (it follows a joint, efManager*MakeEffect(gobj)):
//                      args[0] = SSB64_EFX_*, args[1..3] = an offset (f32, joint-local where the game has
//                      one), args[4] = an int argument, args[5] = a float argument. It lives until a
//                      SSB64_EV_STATUS without SSB64_PRESERVE_EFFECT or a SSB64_EV_STOP (or its own end).
//   SSB64_EV_STOP      ftParamProcStopEffect: the fighter's attached effects end. args[0] = SSB64_EFX_*
//                      to stop only that kind, or SSB64_EFX_NONE for all.
//   SSB64_EV_STATUS    ftMainSetStatus: args[0] = the new status, args[1] = its preserve flags
//                      (SSB64_PRESERVE_* of ssb64_game.h; EFFECT keeps the attached effects, COLANIM the
//                      colour animation).
//   SSB64_EV_COLANIM   ftParamCheckSetFighterColAnimID: args[0] = the colour animation id
//                      (dGMColScriptsDescs index; SSB64_COLANIM_RESET: ftParamResetStatUpdateColAnim, back to
//                      the status's default), args[1] = its length (0 = the script's). The presentation
//                      keeps the current one and its priority, and runs its effect events (gmColEvent
//                      13/14; ftMainUpdateColAnim).
//   SSB64_EV_EFX_STATE an attached effect's state the fighter's code sets on it: args[0] = SSB64_EFX_*, args[1] =
//                      the value (Fox's reflector: ep->effect_vars.reflector.status = the script's flag 2,
//                      ftFoxSpecialLwUpdateEffect; efManagerFoxReflectorProcUpdate picks its animation from it).
//   SSB64_EV_FLAG      a motion script set one of the fighter's script flags (fp->motion_vars.flags.flagN) in a
//                      special status (or the common AttackS4): args[0] = the flag (0-3), args[1] = the value,
//                      args[2] = the status. The fighters' *UpdateEffect code polls these flags and clears them
//                      (writes the sim doesn't make: they're the effect's own bookkeeping), so the
//                      presentation runs that code from the values: ftCaptainSpecialNUpdateEffect (flag 0: 1
//                      attaches the punch, 1 again while it's on stops it), ftCaptainSpecialLwUpdateEffect (flag 2:
//                      1 kick on, 2 off), ftPurinSpecialHiProcUpdate (flag 1 == 1: sing), ftKirbySpecialHiUpdateEffect
//                      (flag 1 == 1: stop; flag 2: 1 stop, 2 draw, 3 up, 4 down, 5 trail), ftLinkSpecialHiMakeWeapon
//                      (flag 0 != 0: the spin attack's effect), ftCommonAttackS4ProcUpdate (Pikachu: flags 1/2).
//   SSB64_EV_AFTERIMAGE the motion script's SetAfterImage (op 51): args[0] = is_itemswing, args[1] = drawstatus
//                      (s32; -1 off). The sword trail (ftMainProcParams records the sword's joint each tick out of
//                      hitlag, ftDisplayMainDrawAfterImage draws it); every status change turns it off
//                      (ftMainSetStatus: no status keeps FTSTATUS_PRESERVE_AFTERIMAGE), which the presentation takes
//                      from SSB64_EV_STATUS.
#pragma once
#include "sm_sim.h"

enum { SSB64_EV_EFX = 0x110, SSB64_EV_FT_EFFECT = 0x111, SSB64_EV_ATTACH = 0x112, SSB64_EV_STOP = 0x113,
       SSB64_EV_STATUS = 0x114, SSB64_EV_COLANIM = 0x115, SSB64_EV_EFX_STATE = 0x116, SSB64_EV_FLAG = 0x117,
       SSB64_EV_AFTERIMAGE = 0x118 };

// The effect manager's effects (ref: src/ef/efmanager.c, the function each names).
enum {
    SSB64_EFX_NONE,
    SSB64_EFX_DAMAGE_NORMAL_LIGHT,   // (pos, player in args[6] low byte | size << 8; is_static = flag)
    SSB64_EFX_DAMAGE_NORMAL_HEAVY,   // (pos, player | size << 8)
    SSB64_EFX_IMPACT_SHOCK,          // (pos, size)
    SSB64_EFX_DAMAGE_FIRE,           // (pos, size)
    SSB64_EFX_DAMAGE_ELECTRIC,       // (pos, size)
    SSB64_EFX_DAMAGE_SLASH,          // (pos, size, rotate)
    SSB64_EFX_DAMAGE_COIN,           // (pos)
    SSB64_EFX_DAMAGE_SPAWN_ORBS_RANDOM,    // (pos): 1 in 4 (the presentation's draw)
    SSB64_EFX_DAMAGE_SPAWN_SPARKS_RANDOM,  // (pos, lr)
    SSB64_EFX_DAMAGE_SPAWN_MDUST_RANDOM,   // (pos, lr)
    SSB64_EFX_SET_OFF,               // (pos, size): clanks, shield hits, a hit that doesn't hurt
    SSB64_EFX_IMPACT_WAVE,           // (pos, index, rotate)
    SSB64_EFX_QUAKE,                 // (magnitude in args[6])
    SSB64_EFX_DEAD_EXPLODE,          // (pos, player, type)
    SSB64_EFX_SPARKLE_WHITE,         // (pos)
    SSB64_EFX_SPARKLE_WHITE_MULTI_EXPLODE,
    SSB64_EFX_SPARKLE_WHITE_DEAD,    // (pos, scale)
    SSB64_EFX_DUST_EXPAND_SMALL,     // (pos, f_index)
    SSB64_EFX_DUST_COLLIDE,          // (pos)
    SSB64_EFX_FLASH_MIDDLE,          // (pos)
    SSB64_EFX_CATCH_SWIRL,           // (pos)
    SSB64_EFX_SHIELD_BREAK,          // (pos)
    SSB64_EFX_REFLECT_BREAK,         // (pos, lr)
    SSB64_EFX_FIRE_GRIND,            // (pos)
    SSB64_EFX_FOX_BLASTER_GLOW,      // (pos)
    SSB64_EFX_YOSHI_EGG_EXPLODE,     // (pos)
    SSB64_EFX_EGG_BREAK,             // (pos)
    SSB64_EFX_KIRBY_STAR,            // (pos)
    SSB64_EFX_PIKACHU_THUNDER_JOLT,  // (pos, rotate)
    SSB64_EFX_PIKACHU_THUNDER_TRAIL, // (pos, lifetime, texture index in args[7] as int bits)
    SSB64_EFX_KIRBY_VULCAN_JAB,      // (pos, lr, rotate, vel in args[7]; add unused)
    // attached (SSB64_EV_ATTACH)
    SSB64_EFX_SHIELD,                // the shield bubble (its size and colour from the World)
    SSB64_EFX_YOSHI_SHIELD,
    SSB64_EFX_FOX_REFLECTOR,         // its animation follows the fighter's flag 2 (ftFoxSpecialLwUpdateEffect)
    SSB64_EFX_CAPTAIN_FALCON_PUNCH,
    SSB64_EFX_CAPTAIN_FALCON_KICK,
    SSB64_EFX_PURIN_SING,
    SSB64_EFX_NESS_PSYCHIC_MAGNET,
    SSB64_EFX_NESS_PK_THUNDER_WAVE,
    SSB64_EFX_KIRBY_CUTTER_UP,
    SSB64_EFX_KIRBY_CUTTER_DOWN,
    SSB64_EFX_KIRBY_CUTTER_DRAW,
    SSB64_EFX_KIRBY_CUTTER_TRAIL,
    SSB64_EFX_LINK_SPIN_ATTACK,
    SSB64_EFX_SAMUS_GRAPPLE_BEAM_GLOW,
    SSB64_EFX_REBIRTH_HALO,          // (scale: args[5])
    SSB64_EFX_PIKACHU_THUNDER_SHOCK, // (offset: args[1..3] TopN-local, gfx id: args[4])
    SSB64_EFX_YOSHI_EGG_LAY,         // the egg round a fighter (attached to TopN; f1 the size; EFX_STATE: 0 wait, 1 break)
    SSB64_EFX_KIRBY_INHALE_WIND,     // Inhale's wind (attached; efManagerKirbyInhaleWindMakeEffect)
    SSB64_EFX_KIRBY_LOSE_STAR,       // (pos) the star a lost copy ability leaves (efManagerLoseKirbyStarMakeEffect)
    SSB64_EFX_KIRBY_STAR_SPLASH,     // (pos, lr) the splash of a victim leaving the star (efManagerStarSplashMakeEffect)
    SSB64_EFX_KIRBY_CAPTURE_STAR,    // the star a swallowed fighter flies as (attached; efManagerCaptureKirbyStarMakeEffect)
    // the match start's entrances (ssb64_entry.c: ftCommonAppearSetStatus; each at the fighter's spawn point)
    SSB64_EFX_ENTRY_DOKAN,           // (pos, i1 = nFTKind: Mario's or Luigi's file) efManagerMarioEntryDokanMakeEffect
    SSB64_EFX_ENTRY_ARWING,          // (pos, lr) efManagerFoxEntryArwingMakeEffect
    SSB64_EFX_ENTRY_TARU,            // (pos) efManagerDonkeyEntryTaruMakeEffect
    SSB64_EFX_ENTRY_POINT,           // (pos) efManagerSamusEntryPointMakeEffect
    SSB64_EFX_ENTRY_LINK_WAVE,       // (pos) efManagerLinkEntryWaveMakeEffect
    SSB64_EFX_ENTRY_LINK_BEAM,       // (pos) efManagerLinkEntryBeamMakeEffect
    SSB64_EFX_ENTRY_EGG,             // (pos) efManagerYoshiEntryEggMakeEffect
    SSB64_EFX_ENTRY_STAR,            // (pos, lr) efManagerKirbyEntryStarMakeEffect
    SSB64_EFX_ENTRY_MBALL,           // (pos, lr) efManagerMBallThrownMakeEffect
    SSB64_EFX_ENTRY_MBALL_RAYS,      // (pos) efManagerMBallRaysMakeEffect (ftCommonAppearUpdateEffects, motion flag 1)
    SSB64_EFX_ENTRY_CAR,             // (pos, lr) efManagerCaptainEntryCarMakeEffect
    // the common items (ssb64_item.c)
    SSB64_EFX_ITEM_SPAWN_SWIRL,      // (pos) efManagerItemSpawnSwirlMakeEffect (itManagerMakeItemSetupCommon)
    SSB64_EFX_ITEM_GET_SWIRL,        // (pos) efManagerItemGetSwirlProcUpdate (itMainSetFighterHold, at the hand)
    SSB64_EFX_SPARKLE_WHITE_SCALE,   // (pos, scale) efManagerSparkleWhiteScaleMakeEffect (a throw, a vanishing item)
    SSB64_EFX_BOX_SMASH,             // (pos) itBoxContainerSmashMakeEffect (the crate's and the barrel's pieces)
    SSB64_EFX_STARROD_SPARK,         // (pos, lr) efManagerStarRodSparkMakeEffect (the Star Rod's star's trail)
    SSB64_EFX_FFLOWER_FLAME,         // (pos, f1 vel.x, f2 vel.y) itFFlowerWeaponFlameMakeWeapon's two particles (item bank 2, 0)
    SSB64_EFX_DUST_LIGHT,            // (pos, lr, scale) efManagerDustLightMakeEffect (a spinning shell's dust)
    SSB64_EFX_DUST_HEAVY_DOUBLE,     // (pos, lr, f_index) efManagerDustHeavyDoubleMakeEffect (a Bob-omb's explosion)
    // the screen flash of a hard hit (ftCommonDamageCheckMakeScreenFlash: knockback above 160; i1 = the hit's element). The KO
    // blast's own flash comes with SSB64_EFX_DEAD_EXPLODE.
    SSB64_EFX_SCREEN_FLASH,
    SSB64_EFX_COUNT
};
enum {
    SSB64_EFXF_STATIC = 1 << 0,    // DamageNormalLight's is_static
    SSB64_EFXF_ROT_VEC = 1 << 1,   // DamageSlash: the rotation is atan2(args[7], args[5]) (gmCollisionGetDamageSlashRotation's
                                   // vector: the sim has no atan2; the presentation takes it)
};
#define SSB64_COLANIM_RESET 0xFFFFu   // SSB64_EV_EFX flags (args[0] >> 16): DamageNormalLight's is_static

// Whether anything listens (an event sink is attached): callers skip the work of an event's arguments.
static inline bool ssb64_fx_live(const World *w) { return sim_ofc(w)->events.emit != NULL; }

// An efManager effect at a world position (SSB64_EV_EFX).
void ssb64_fx_at(World *w, const Entity *key, u32 efx, Vec3 pos, s32 lr, f32 f1, s32 i1);
void ssb64_fx_at2(World *w, const Entity *key, u32 efx, u32 flags, Vec3 pos, s32 lr, f32 f1, s32 i1, f32 f2);
// The motion script's effect op (its four words; op 39: is_scale_pos), SSB64_EV_FT_EFFECT.
void ssb64_fx_script(World *w, const Entity *e, const u32 words[4], bool scale_pos);
// A direct ftParamMakeEffect(gobj, effect_id, joint, &off, NULL, lr, FALSE, 0) of the status code.
void ssb64_fx_param(World *w, const Entity *e, u32 effect_id, s32 joint, Vec3 off);
// The same with a scatter (ftParamMakeEffect's scatter vector: the motion event's words 2 and 3)
void ssb64_fx_param_scatter(World *w, const Entity *e, u32 effect_id, s32 joint, Vec3 off, Vec3 scatter);
// An attached effect (SSB64_EV_ATTACH), and ftParamProcStopEffect (SSB64_EV_STOP).
void ssb64_fx_attach(World *w, const Entity *e, u32 efx, Vec3 off, s32 i1, f32 f1);
void ssb64_fx_stop(World *w, const Entity *e, u32 efx);
void ssb64_fx_state(World *w, const Entity *e, u32 efx, u32 value);   // SSB64_EV_EFX_STATE
void ssb64_fx_flag(World *w, const Entity *e, u32 flag, u32 value, s32 status);   // SSB64_EV_FLAG
// ftMainSetStatus (SSB64_EV_STATUS) and a colour animation set (SSB64_EV_COLANIM).
void ssb64_fx_status(World *w, const Entity *e, s32 status, u32 preserve);
void ssb64_fx_colanim(World *w, const Entity *e, u32 colanim, u32 length);
void ssb64_fx_afterimage(World *w, const Entity *e, u32 is_itemswing, s32 drawstatus);   // SSB64_EV_AFTERIMAGE
// ftCommonDamageCheckElementSetColAnim: the damage colour animation for a hit's element and damage level
// (fire 12 + level, electric the kind's skeleton set + level, freezing 32 + level, else DamageCommon 5).
void ssb64_fx_damage_colanim(World *w, const Entity *e, s32 element, s32 level);
// Colour animation ids (nGMColAnim*, the dGMColScriptsDescs index)
enum { SSB64_COLANIM_DAMAGE_COMMON = 5, SSB64_COLANIM_SPECIALN_CHARGE = 6, SSB64_COLANIM_FALLSPECIAL = 7, SSB64_COLANIM_REBIRTH = 11, SSB64_COLANIM_FIRE = 12, SSB64_COLANIM_ICE = 32, SSB64_COLANIM_SHIELDBREAKFLY = 36, SSB64_COLANIM_FURASLEEP = 38 };

// Read-only placement helpers the emitters share (ref: src/gm/gmcollision.c).
// gmCollisionGetFighterPartsWorldPosition: joint `joint`'s world matrix applied to a joint-local offset.
Vec3 ssb64_fx_joint(const Entity *e, s32 joint, Vec3 off);
// gmCollisionGetFighterAttackPosition: a hitbox's point (its first frame: where it is; then the middle of
// its sweep).
Vec3 ssb64_fx_hitbox_pos(const Hitbox *hb);
// gmCollisionGetCommonImpactPosition: the middle of two points.
Vec3 ssb64_fx_mid(Vec3 a, Vec3 b);
// gmCollisionGetShieldPosition: YRotN's translation at the fighter's z.
Vec3 ssb64_fx_shield_pos(const Entity *e);

// nEFKind ids ftParamMakeEffect takes (ref: src/ef/efdef.h)
enum {
    SSB64_EFK_DAMAGE_NORMAL = 0, SSB64_EFK_FLAME_LR = 6, SSB64_EFK_FLAME_RANDOM = 7, SSB64_EFK_FLAME_STATIC = 8,
    SSB64_EFK_SHOCK_SMALL = 10, SSB64_EFK_DUST_LIGHT = 11, SSB64_EFK_DUST_LIGHT_RAPID = 12,
    SSB64_EFK_DUST_HEAVY_DOUBLE = 13, SSB64_EFK_DUST_HEAVY_DOUBLE_RAPID = 14, SSB64_EFK_DUST_HEAVY = 15,
    SSB64_EFK_DUST_HEAVY_REVERSE = 16, SSB64_EFK_DUST_EXPAND_LARGE = 17, SSB64_EFK_DUST_EXPAND_SMALL = 18,
    SSB64_EFK_DUST_DASH_SMALL = 19, SSB64_EFK_DUST_DASH_LARGE = 20, SSB64_EFK_DAMAGE_FLY_ORBS = 21,
    SSB64_EFK_IMPACT_WAVE = 22, SSB64_EFK_STAR_ROD_SPARK = 23, SSB64_EFK_DAMAGE_FLY_SPARKS = 24,
    SSB64_EFK_DAMAGE_FLY_SPARKS_REVERSE = 25, SSB64_EFK_DAMAGE_FLY_MDUST = 26, SSB64_EFK_DAMAGE_FLY_MDUST_REVERSE = 27,
    SSB64_EFK_SPARKLE_WHITE = 28, SSB64_EFK_SPARKLE_WHITE_MULTI_EXPLODE = 29, SSB64_EFK_SPARKLE_WHITE_MULTI = 30,
    SSB64_EFK_SPARKLE_WHITE_SCALE = 31, SSB64_EFK_QUAKE_MAG0 = 32, SSB64_EFK_QUAKE_MAG1 = 33, SSB64_EFK_QUAKE_MAG2 = 34,
    SSB64_EFK_FIRE_SPARK = 37, SSB64_EFK_FURA_SPARKLE = 40, SSB64_EFK_PSIONIC = 41, SSB64_EFK_FLASH_SMALL = 42,
    SSB64_EFK_FLASH_MIDDLE = 43, SSB64_EFK_FLASH_LARGE = 44, SSB64_EFK_BOX_SMASH = 46, SSB64_EFK_CRASH_THE_GAME = 47,
    SSB64_EFK_KIRBY_STAR = 54, SSB64_EFK_THUNDER_AMP = 70, SSB64_EFK_RIPPLE = 71, SSB64_EFK_CHARGE_SPARKLE = 73,
    SSB64_EFK_HEAL_SPARKLES = 74, SSB64_EFK_UNK_4C = 0x4C, SSB64_EFK_UNK_4D = 0x4D, SSB64_EFK_YOSHI_EGG_ESCAPE = 87,
    SSB64_EFK_MUSIC_NOTE = 90, SSB64_EFK_EGG_BREAK = 91,
};
