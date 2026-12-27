// ssb64_motion_names.h - generated from the decomp's motion enums (~/decomps/ssb64 src/ft/ftdef.h FTCommonMotion,
// src/ft/ftchar/ft<name>/ft<name>.h ft<Name>Motion): each motion id's name, the enumerator without its
// "nFTCommonMotion" / "nFT<Name>Motion" prefix. Names only: the pose studio lists a fighter's motions by them
// (ssb64_motion_name). Written by tools/ssb64_motion_names.py.
#pragma once
#define SSB64_COMMON_MOTIONS 195   // nFTCommonMotionSpecialStart
static const char *const kSSB64CommonMotionNames[SSB64_COMMON_MOTIONS] = {
    "EntryNull", "RebirthDown", "RebirthStand", "RebirthWait", "Wait", "WalkSlow",
    "WalkMiddle", "WalkFast", "WalkEnd", "Dash", "Run", "RunBrake",
    "Turn", "TurnRun", "KneeBend", "GuardKneeBend", "JumpF", "JumpB",
    "JumpAerialF", "JumpAerialB", "Fall", "FallAerial", "Squat", "SquatWait",
    "SquatRv", "LandingLight", "LandingHeavy", "Pass", "GuardPass", "OttottoWait",
    "Ottotto", "DamageHi1", "DamageHi2", "DamageHi3", "DamageN1", "DamageN2",
    "DamageN3", "DamageLw1", "DamageLw2", "DamageLw3", "DamageAir1", "DamageAir2",
    "DamageAir3", "DamageE", "DamageFlyHi", "DamageFlyN", "DamageFlyLw", "DamageFlyTop",
    "DamageFlyRoll", "WallDamage", "DamageFall", "FallSpecial", "LandingFallSpecial", "Twister",
    "DokanStart", "DokanEnd", "DokanWalk", "StopCeil", "DownBounceD", "DownBounceU",
    "DownStandD", "DownStandU", "PassiveStandF", "PassiveStandB", "DownForwardD", "DownForwardU",
    "DownBackD", "DownBackU", "DownAttackD", "DownAttackU", "Passive", "Rebound",
    "CliffCatch", "CliffWait", "CliffQuick", "CliffClimbQuick1", "CliffClimbQuick2", "CliffSlow",
    "CliffClimbSlow1", "CliffClimbSlow2", "CliffAttackQuick1", "CliffAttackQuick2", "CliffAttackSlow1", "CliffAttackSlow2",
    "CliffEscapeQuick1", "CliffEscapeQuick2", "CliffEscapeSlow1", "CliffEscapeSlow2", "LightGet", "HeavyGet",
    "LightThrowDrop", "LightThrowDash", "LightThrowF", "LightThrowB", "LightThrowHi", "LightThrowLw",
    "LightThrowF4", "LightThrowB4", "LightThrowHi4", "LightThrowLw4", "LightThrowAirF", "LightThrowAirB",
    "LightThrowAirHi", "LightThrowAirLw", "LightThrowAirF4", "LightThrowAirB4", "LightThrowAirHi4", "LightThrowAirLw4",
    "HeavyThrowF", "HeavyThrowB", "HeavyThrowF4", "HeavyThrowB4", "SwordSwing1", "SwordSwing3",
    "SwordSwing4", "SwordSwingDash", "BatSwing1", "BatSwing3", "BatSwing4", "BatSwingDash",
    "HarisenSwing1", "HarisenSwing3", "HarisenSwing4", "HarisenSwingDash", "StarRodSwing1", "StarRodSwing3",
    "StarRodSwing4", "StarRodSwingDash", "LGunShoot", "LGunShootAir", "FireFlowerShoot", "FireFlowerShootAir",
    "HammerWait", "HammerWalk", "GuardOn", "GuardOff", "EscapeF", "EscapeB",
    "ShieldBreakFly", "ShieldBreakFall", "ShieldBreakDownD", "ShieldBreakDownU", "ShieldBreakStandD", "ShieldBreakStandU",
    "FuraFura", "FuraSleep", "Catch", "CatchPull", "ThrowF", "ThrowB",
    "CapturePulled", "ThrownKirbyStar", "ThrownCopyStar", "YoshiEgg", "CaptureCaptain", "ThrownDonkeyUnk",
    "ThrownDonkeyF", "ThrownMarioB1", "ThrownUnk1", "Shouldered", "ThrownMarioB2", "ThrownCommon",
    "ThrownUnk2", "ThrownUnk3", "Appeal", "Attack11", "Attack12", "AttackDash",
    "AttackS3Hi", "AttackS3HiS", "AttackS3", "AttackS3LwS", "AttackS3Lw", "AttackHi3F",
    "AttackHi3", "AttackHi3B", "AttackLw3", "AttackS4Hi", "AttackS4HiS", "AttackS4",
    "AttackS4LwS", "AttackS4Lw", "AttackHi4", "AttackLw4", "AttackAirN", "AttackAirF",
    "AttackAirB", "AttackAirHi", "AttackAirLw", "LandingAirN", "LandingAirF", "LandingAirB",
    "LandingAirHi", "LandingAirLw", "LandingAirNull",
};
static const char *const kSSB64MotionNamesMario[] = {
    "Attack13", "AppearR", "AppearL", "SpecialN", "SpecialAirN",
    "SpecialHi", "SpecialAirHi", "SpecialLw", "SpecialAirLw",
};
static const char *const kSSB64MotionNamesFox[] = {
    "Attack100Start", "Attack100Loop", "Attack100End", "AppearR", "AppearL",
    "SpecialN", "SpecialAirN", "SpecialHiStart", "SpecialAirHiStart", "SpecialHiHold",
    "SpecialAirHiHold", "SpecialHi", "SpecialAirHi", "SpecialHiEnd", "SpecialAirHiEnd",
    "SpecialAirHiBound", "SpecialLwStart", "SpecialLwLoop", "SpecialLwHit", "SpecialLwEnd",
    "SpecialAirLwStart", "SpecialAirLwLoop", "SpecialAirLwHit", "SpecialAirLwEnd",
};
static const char *const kSSB64MotionNamesDonkey[] = {
    "AppearR", "AppearL", "SpecialNStart", "SpecialAirNStart", "SpecialNLoop",
    "SpecialAirNLoop", "SpecialNEnd", "SpecialAirNEnd", "SpecialNFull", "SpecialAirNFull",
    "SpecialHi", "SpecialAirHi", "SpecialLwStart", "SpecialLwLoop", "SpecialLwEnd",
    "ThrowFWait", "ThrowFWalkSlow", "ThrowFWalkMiddle", "ThrowFWalkFast", "ThrowFTurn",
    "ThrowFKneeBend", "ThrowFFall", "ThrowFLanding", "ThrowFDamage", "ThrowFF",
    "ThrowAirFF", "HeavyThrowF", "HeavyThrowB", "HeavyThrowF4", "HeavyThrowB4",
};
static const char *const kSSB64MotionNamesSamus[] = {
    "AppearR", "AppearL", "SpecialNStart", "SpecialNLoop", "SpecialNEnd",
    "SpecialAirNStart", "SpecialAirNEnd", "SpecialHi", "SpecialAirHi", "SpecialLw",
    "SpecialAirLw",
};
static const char *const kSSB64MotionNamesLuigi[] = {
    "Attack13", "AppearR", "AppearL", "SpecialN", "SpecialAirN",
    "SpecialHi", "SpecialAirHi", "SpecialLw", "SpecialAirLw",
};
static const char *const kSSB64MotionNamesLink[] = {
    "Attack13", "Attack100Start", "Attack100Loop", "Attack100End", "AppearR",
    "AppearL", "SpecialHi", "SpecialHiEnd", "SpecialAirHi", "SpecialN",
    "SpecialNGet", "SpecialNEmpty", "SpecialAirN", "SpecialAirNReturn", "SpecialAirNEmpty",
    "SpecialLw", "SpecialAirLw",
};
static const char *const kSSB64MotionNamesYoshi[] = {
    "AppearR", "AppearL", "SpecialHi", "SpecialAirHi", "SpecialLwStart",
    "SpecialLwLanding", "SpecialAirLwStart", "SpecialN", "SpecialNCatch", "SpecialNRelease",
    "SpecialAirN", "SpecialAirNCatch", "SpecialAirNRelease",
};
static const char *const kSSB64MotionNamesCaptain[] = {
    "Attack13", "Attack100Start", "Attack100Loop", "Attack100End", "AppearRStart",
    "AppearLStart", "AppearREnd", "AppearLEnd", "SpecialN", "SpecialAirN",
    "SpecialLw", "SpecialLwAir", "SpecialLwLanding", "SpecialAirLw", "SpecialLwBound",
    "SpecialHi", "SpecialHiCatch", "SpecialHiThrow", "SpecialAirHi",
};
static const char *const kSSB64MotionNamesKirby[] = {
    "Attack100Start", "Attack100Loop", "Attack100End", "JumpAerialF1", "JumpAerialF2",
    "JumpAerialF3", "JumpAerialF4", "JumpAerialF5", "ThrowF", "ThrowFFall",
    "ThrowFLanding", "CopyMarioSpecialN", "CopyMarioSpecialAirN", "CopyLuigiSpecialN", "CopyLuigiSpecialAirN",
    "CopyFoxSpecialN", "CopyFoxSpecialAirN", "CopySamusSpecialNStart", "CopySamusSpecialNLoop", "CopySamusSpecialNEnd",
    "CopySamusSpecialAirNStart", "CopySamusSpecialAirNEnd", "CopyDonkeySpecialNStart", "CopyDonkeySpecialAirNStart", "CopyDonkeySpecialNLoop",
    "CopyDonkeySpecialAirNLoop", "CopyDonkeySpecialNEnd", "CopyDonkeySpecialAirNEnd", "CopyDonkeySpecialNFull", "CopyDonkeySpecialAirNFull",
    "AppearR", "AppearL", "CopyPikachuSpecialN", "CopyPikachuSpecialAirN", "CopyNessSpecialN",
    "CopyNessSpecialAirN", "SpecialHi", "SpecialHiLanding", "SpecialAirHi", "SpecialAirHiFall",
    "SpecialLwStart", "SpecialLwUnk", "SpecialLwHold", "SpecialLwEnd", "SpecialAirLwStart",
    "SpecialAirLwHold", "SpecialAirLwLanding", "SpecialAirLwFall", "SpecialAirLwEnd", "SpecialNStart",
    "SpecialNLoop", "SpecialNEnd", "SpecialNEat", "SpecialNThrow", "SpecialNWait",
    "SpecialNTurn", "SpecialNCopy", "SpecialAirNStart", "SpecialAirNLoop", "SpecialAirNEnd",
    "SpecialAirNEat", "SpecialAirNThrow", "SpecialAirNWait", "SpecialAirNTurn", "SpecialAirNCopy",
    "CopyLinkSpecialN", "CopyLinkSpecialNGet", "CopyLinkSpecialNEmpty", "CopyLinkSpecialAirN", "CopyLinkSpecialAirNReturn",
    "CopyLinkSpecialAirNEmpty", "CopyPurinSpecialN", "CopyPurinSpecialAirN", "CopyCaptainSpecialN", "CopyCaptainSpecialAirN",
    "CopyYoshiSpecialN", "CopyYoshiSpecialNCatch", "CopyYoshiSpecialNRelease", "CopyYoshiSpecialAirN", "CopyYoshiSpecialAirNCatch",
    "CopyYoshiSpecialAirNRelease",
};
static const char *const kSSB64MotionNamesPikachu[] = {
    "AppearR", "AppearL", "SpecialN", "SpecialAirN", "SpecialLwStart",
    "SpecialLwLoop", "SpecialLwHit", "SpecialLwEnd", "SpecialAirLwStart", "SpecialAirLwLoop",
    "SpecialAirLwHit", "SpecialAirLwEnd", "SpecialHi", "SpecialHiEnd", "SpecialAirHi",
    "SpecialAirHiEnd",
};
static const char *const kSSB64MotionNamesPurin[] = {
    "Attack100Start", "Attack100Loop", "Attack100End", "JumpAerialF1", "JumpAerialF2",
    "JumpAerialF3", "JumpAerialF4", "JumpAerialF5", "AppearR", "AppearL",
    "SpecialN", "SpecialAirN", "SpecialHi", "SpecialLw",
};
static const char *const kSSB64MotionNamesNess[] = {
    "Attack13", "AppearRStart", "AppearLStart", "AppearWait", "AppearREnd",
    "AppearLEnd", "SpecialN", "SpecialAirN", "SpecialHiStart", "SpecialHiHold",
    "SpecialHiEnd", "SpecialHiJibaku", "SpecialAirHiStart", "SpecialAirHiHold", "SpecialAirHiEnd",
    "SpecialAirHiBound", "SpecialAirHiJibaku", "SpecialLwStart", "SpecialLwHold", "SpecialLwHit",
    "SpecialLwEnd", "SpecialAirLwStart", "SpecialAirLwHold", "SpecialAirLwHit", "SpecialAirLwEnd",
};
// per nFTKind (Mario .. Ness): its own motions from SSB64_COMMON_MOTIONS on
static const struct { const char *const *names; int n; } kSSB64SpecialMotionNames[12] = {
    { kSSB64MotionNamesMario, (int)(sizeof kSSB64MotionNamesMario / sizeof *kSSB64MotionNamesMario) },
    { kSSB64MotionNamesFox, (int)(sizeof kSSB64MotionNamesFox / sizeof *kSSB64MotionNamesFox) },
    { kSSB64MotionNamesDonkey, (int)(sizeof kSSB64MotionNamesDonkey / sizeof *kSSB64MotionNamesDonkey) },
    { kSSB64MotionNamesSamus, (int)(sizeof kSSB64MotionNamesSamus / sizeof *kSSB64MotionNamesSamus) },
    { kSSB64MotionNamesLuigi, (int)(sizeof kSSB64MotionNamesLuigi / sizeof *kSSB64MotionNamesLuigi) },
    { kSSB64MotionNamesLink, (int)(sizeof kSSB64MotionNamesLink / sizeof *kSSB64MotionNamesLink) },
    { kSSB64MotionNamesYoshi, (int)(sizeof kSSB64MotionNamesYoshi / sizeof *kSSB64MotionNamesYoshi) },
    { kSSB64MotionNamesCaptain, (int)(sizeof kSSB64MotionNamesCaptain / sizeof *kSSB64MotionNamesCaptain) },
    { kSSB64MotionNamesKirby, (int)(sizeof kSSB64MotionNamesKirby / sizeof *kSSB64MotionNamesKirby) },
    { kSSB64MotionNamesPikachu, (int)(sizeof kSSB64MotionNamesPikachu / sizeof *kSSB64MotionNamesPikachu) },
    { kSSB64MotionNamesPurin, (int)(sizeof kSSB64MotionNamesPurin / sizeof *kSSB64MotionNamesPurin) },
    { kSSB64MotionNamesNess, (int)(sizeof kSSB64MotionNamesNess / sizeof *kSSB64MotionNamesNess) },
};
