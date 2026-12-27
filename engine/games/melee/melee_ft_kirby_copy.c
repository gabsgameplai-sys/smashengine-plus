// melee_ft_kirby_copy.c — Kirby's copied neutral specials (ref: melee src/melee/ft/kinds/ftKirby/ftkirbyspecial*.c): which
// hats there are, each one's entry points and states, the articles they fire (from the hat files, PlKbCp<Xx>.dat), and the
// callbacks.
//
// A copy runs the code of the fighter it comes from wherever the donor's file can serve it (the Mario family:
// melee_ft_mario.c): the donor's states under Kirby's motion ids and animations, the donor's items under Kirby's item kinds
// (It_Kind_Kirby_*), the donor's callbacks. The abilities whose code Kirby's files write out on their own (his own
// attribute layout and motion flags) are in this file.
#include "melee_kirby.h"

#include "melee_item.h"

// --- the Mario family (melee_ft_mario.c) -----------------------------------------------------------------
extern const MeleeStateDef kMeleeKbMarioStates[6];
extern const MeleeItemDef kMeleeKbMarioFire, kMeleeKbLuigiFire, kMeleeKbDrVitamin;
void melee_kb_mario_enter(World *w, Entity *e);
void melee_kb_mario_enter_air(World *w, Entity *e);
void melee_kb_mario_callback(World *w, Entity *e, u32 id, Entity *other);

// --- Fox and Falco (melee_ft_fox.c) ----------------------------------------------------------------------
extern const MeleeStateDef kMeleeKbFoxStates[12];
extern const MeleeItemDef kMeleeKbFoxLaser, kMeleeKbFalcoLaser, kMeleeKbFoxBlaster, kMeleeKbFalcoBlaster;
void melee_kb_fox_enter(World *w, Entity *e);
void melee_kb_fox_enter_air(World *w, Entity *e);
void melee_kb_fox_callback(World *w, Entity *e, u32 id, Entity *other);

// --- Pikachu and Pichu (melee_ft_pikachu.c) -----------------------------------------------------------------
extern const MeleeStateDef kMeleeKbPikachuStates[4];
extern const MeleeItemDef kMeleeKbPikachuBall, kMeleeKbPikachuArc, kMeleeKbPichuBall, kMeleeKbPichuArc;
void melee_kb_pikachu_enter(World *w, Entity *e);
void melee_kb_pikachu_enter_air(World *w, Entity *e);

// --- Marth and Roy (melee_ft_marth.c) ----------------------------------------------------------------------
extern const MeleeStateDef kMeleeKbMarsStates[16];
void melee_kb_mars_enter(World *w, Entity *e);
void melee_kb_mars_enter_air(World *w, Entity *e);

// --- Samus (melee_ft_samus.c) ----------------------------------------------------------------------------
extern const MeleeStateDef kMeleeKbSamusStates[6];
extern const MeleeItemDef kMeleeKbSamusCharge;
void melee_kb_samus_enter(World *w, Entity *e);
void melee_kb_samus_enter_air(World *w, Entity *e);
void melee_kb_samus_gain(World *w, Entity *e);
void melee_kb_samus_lose(World *w, Entity *e);
void melee_kb_samus_callback(World *w, Entity *e, u32 id, Entity *other);

// --- Captain and Ganondorf (melee_ft_captain.c) -------------------------------------------------------------
extern const MeleeStateDef kMeleeKbCaptainStates[4];
void melee_kb_captain_enter(World *w, Entity *e);
void melee_kb_captain_enter_air(World *w, Entity *e);

// --- Zelda (melee_ft_zelda.c) ------------------------------------------------------------------------------
extern const MeleeStateDef kMeleeKbZeldaStates[2];
void melee_kb_zelda_enter(World *w, Entity *e);
void melee_kb_zelda_enter_air(World *w, Entity *e);
void melee_kb_zelda_callback(World *w, Entity *e, u32 id, Entity *other);

// --- Donkey Kong (melee_ft_donkey.c) ------------------------------------------------------------------------
extern const MeleeStateDef kMeleeKbDonkeyStates[10];
void melee_kb_dk_enter(World *w, Entity *e);
void melee_kb_dk_enter_air(World *w, Entity *e);
void melee_kb_dk_reset(World *w, Entity *e);
void melee_kb_dk_callback(World *w, Entity *e, u32 id, Entity *other);

// --- Link and Young Link (melee_ft_link.c) ------------------------------------------------------------------
extern const MeleeStateDef kMeleeKbLinkStates[12];
extern const MeleeItemDef kMeleeKbLinkArrow, kMeleeKbCLinkArrow, kMeleeKbLinkBow, kMeleeKbCLinkBow;
void melee_kb_lk_enter(World *w, Entity *e);
void melee_kb_lk_enter_air(World *w, Entity *e);
void melee_kb_lk_reset(World *w, Entity *e);
void melee_kb_lk_callback(World *w, Entity *e, u32 id, Entity *other);

// --- Peach (melee_ft_peach.c) -----------------------------------------------------------------------------------
extern const MeleeStateDef kMeleeKbPeachStates[4];
extern const MeleeItemDef kMeleeKbPeachToad, kMeleeKbPeachSpore;
void melee_kb_pe_enter(World *w, Entity *e);
void melee_kb_pe_enter_air(World *w, Entity *e);
void melee_kb_pe_reset(World *w, Entity *e);
void melee_kb_pe_callback(World *w, Entity *e, u32 id, Entity *other);

// --- Bowser (melee_ft_koopa.c) ---------------------------------------------------------------------------------
extern const MeleeStateDef kMeleeKbKoopaStates[6];
extern const MeleeItemDef kMeleeKbKoopaFlame;
void melee_kb_kp_enter(World *w, Entity *e);
void melee_kb_kp_enter_air(World *w, Entity *e);
void melee_kb_kp_gain(World *w, Entity *e);
void melee_kb_kp_per_frame(World *w, Entity *e);

// --- Jigglypuff (melee_ft_purin.c) -------------------------------------------------------------------------------
extern const MeleeStateDef kMeleeKbPurinStates[17];
void melee_kb_pr_enter(World *w, Entity *e);
void melee_kb_pr_enter_air(World *w, Entity *e);
void melee_kb_pr_callback(World *w, Entity *e, u32 id, Entity *other);

// --- Yoshi (melee_ft_yoshi_lay.c) ---------------------------------------------------------------------------------
extern const MeleeStateDef kMeleeKbYoshiStates[6];
void melee_kb_ys_enter(World *w, Entity *e);
void melee_kb_ys_enter_air(World *w, Entity *e);
void ys_lay_callback(World *w, Entity *e, u32 id, Entity *other);

// --- Mewtwo (melee_ft_mewtwo.c) ------------------------------------------------------------------------------------
extern const MeleeStateDef kMeleeKbMewtwoStates[10];
extern const MeleeItemDef kMeleeKbMewtwoBall;
void melee_kb_mt_enter(World *w, Entity *e);
void melee_kb_mt_enter_air(World *w, Entity *e);
void melee_kb_mt_reset(World *w, Entity *e);
void melee_kb_mt_reset_hit(World *w, Entity *e);
void melee_kb_mt_callback(World *w, Entity *e, u32 id, Entity *other);

// --- Mr. Game & Watch (melee_ft_gamewatch.c) -----------------------------------------------------------------------
extern const MeleeStateDef kMeleeKbGwStates[2];
extern const MeleeItemDef kMeleeKbGwChef, kMeleeKbGwPan;
void melee_kb_gw_enter(World *w, Entity *e);
void melee_kb_gw_enter_air(World *w, Entity *e);
void melee_kb_gw_gain(World *w, Entity *e);
void melee_kb_gw_callback(World *w, Entity *e, u32 id, Entity *other);

// --- the Ice Climbers (melee_ft_popo.c) ---------------------------------------------------------------------------
extern const MeleeStateDef kMeleeKbPopoStates[2];
extern const MeleeItemDef kMeleeKbIce;
void melee_kb_ic_enter(World *w, Entity *e);
void melee_kb_ic_enter_air(World *w, Entity *e);
void melee_kb_ic_reset(World *w, Entity *e);
void melee_kb_ic_callback(World *w, Entity *e, u32 id, Entity *other);

// --- Ness (melee_ft_ness.c) ---------------------------------------------------------------------------------------
extern const MeleeStateDef kMeleeKbNessStates[8];
extern const MeleeItemDef kMeleeKbNessFlash, kMeleeKbNessFlashExplode;
void melee_kb_ns_enter(World *w, Entity *e);
void melee_kb_ns_enter_air(World *w, Entity *e);
void melee_kb_ns_reset(World *w, Entity *e);
void melee_kb_ns_callback(World *w, Entity *e, u32 id, Entity *other);

// --- Sheik (melee_ft_sheik.c) ------------------------------------------------------------------------------------
extern const MeleeStateDef kMeleeKbSeakStates[8];
extern const MeleeItemDef kMeleeKbSeakNeedle, kMeleeKbSeakNeedleHeld;
void melee_kb_sk_enter(World *w, Entity *e);
void melee_kb_sk_enter_air(World *w, Entity *e);
void melee_kb_sk_reset(World *w, Entity *e);
void melee_kb_sk_callback(World *w, Entity *e, u32 id, Entity *other);

static const KbCopy kCopies[] = {
    { MELEE_FT_SEAK, melee_kb_sk_enter, melee_kb_sk_enter_air, NULL, NULL, melee_kb_sk_reset, melee_kb_sk_reset, NULL },
    { MELEE_FT_NESS, melee_kb_ns_enter, melee_kb_ns_enter_air, NULL, NULL, melee_kb_ns_reset, melee_kb_ns_reset, NULL },
    { MELEE_FT_POPO, melee_kb_ic_enter, melee_kb_ic_enter_air, NULL, NULL, melee_kb_ic_reset, melee_kb_ic_reset, NULL },
    { MELEE_FT_GAMEWATCH, melee_kb_gw_enter, melee_kb_gw_enter_air, melee_kb_gw_gain, NULL, NULL, NULL, NULL },
    { MELEE_FT_MEWTWO, melee_kb_mt_enter, melee_kb_mt_enter_air, NULL, NULL, melee_kb_mt_reset, melee_kb_mt_reset_hit, NULL },
    { MELEE_FT_YOSHI, melee_kb_ys_enter, melee_kb_ys_enter_air, NULL, NULL, NULL, NULL, NULL },
    { MELEE_FT_PURIN, melee_kb_pr_enter, melee_kb_pr_enter_air, NULL, NULL, NULL, NULL, NULL },
    { MELEE_FT_KOOPA, melee_kb_kp_enter, melee_kb_kp_enter_air, melee_kb_kp_gain, NULL, NULL, NULL, melee_kb_kp_per_frame },
    { MELEE_FT_PEACH, melee_kb_pe_enter, melee_kb_pe_enter_air, NULL, NULL, melee_kb_pe_reset, melee_kb_pe_reset, NULL },
    { MELEE_FT_LINK, melee_kb_lk_enter, melee_kb_lk_enter_air, NULL, NULL, melee_kb_lk_reset, melee_kb_lk_reset, NULL },
    { MELEE_FT_CLINK, melee_kb_lk_enter, melee_kb_lk_enter_air, NULL, NULL, melee_kb_lk_reset, melee_kb_lk_reset, NULL },
    { MELEE_FT_DONKEY, melee_kb_dk_enter, melee_kb_dk_enter_air, NULL, NULL, melee_kb_dk_reset, melee_kb_dk_reset, NULL },
    { MELEE_FT_ZELDA, melee_kb_zelda_enter, melee_kb_zelda_enter_air, NULL, NULL, NULL, NULL, NULL },
    { MELEE_FT_CAPTAIN, melee_kb_captain_enter, melee_kb_captain_enter_air, NULL, NULL, NULL, NULL, NULL },
    { MELEE_FT_GANON, melee_kb_captain_enter, melee_kb_captain_enter_air, NULL, NULL, NULL, NULL, NULL },
    { MELEE_FT_SAMUS, melee_kb_samus_enter, melee_kb_samus_enter_air, melee_kb_samus_gain, melee_kb_samus_lose,
      melee_kb_samus_lose, melee_kb_samus_lose, NULL },
    { MELEE_FT_PIKACHU, melee_kb_pikachu_enter, melee_kb_pikachu_enter_air, NULL, NULL, NULL, NULL, NULL },
    { MELEE_FT_PICHU, melee_kb_pikachu_enter, melee_kb_pikachu_enter_air, NULL, NULL, NULL, NULL, NULL },
    { MELEE_FT_MARS, melee_kb_mars_enter, melee_kb_mars_enter_air, NULL, NULL, NULL, NULL, NULL },
    { MELEE_FT_EMBLEM, melee_kb_mars_enter, melee_kb_mars_enter_air, NULL, NULL, NULL, NULL, NULL },
    { MELEE_FT_FOX, melee_kb_fox_enter, melee_kb_fox_enter_air, NULL, NULL, NULL, NULL, NULL },
    { MELEE_FT_FALCO, melee_kb_fox_enter, melee_kb_fox_enter_air, NULL, NULL, NULL, NULL, NULL },
    { MELEE_FT_MARIO, melee_kb_mario_enter, melee_kb_mario_enter_air, NULL, NULL, NULL, NULL, NULL },
    { MELEE_FT_DRMARIO, melee_kb_mario_enter, melee_kb_mario_enter_air, NULL, NULL, NULL, NULL, NULL },
    { MELEE_FT_LUIGI, melee_kb_mario_enter, melee_kb_mario_enter_air, NULL, NULL, NULL, NULL, NULL },
};

const KbCopy *melee_kb_copy(s32 kind)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kCopies); i++)
        if (kCopies[i].kind == kind) return &kCopies[i];
    return NULL;
}

const MeleeStateDef *melee_kb_copy_state(s32 msid)
{
    const MeleeStateDef *sp = melee_kb_sp_state(msid);   // Final Cutter, Hammer, Stone
    if (sp) return sp;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMeleeKbMarioStates); i++)
        if (kMeleeKbMarioStates[i].base.native_id == msid) return &kMeleeKbMarioStates[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMeleeKbPikachuStates); i++)
        if (kMeleeKbPikachuStates[i].base.native_id == msid) return &kMeleeKbPikachuStates[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMeleeKbMarsStates); i++)
        if (kMeleeKbMarsStates[i].base.native_id == msid) return &kMeleeKbMarsStates[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMeleeKbZeldaStates); i++)
        if (kMeleeKbZeldaStates[i].base.native_id == msid) return &kMeleeKbZeldaStates[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMeleeKbCaptainStates); i++)
        if (kMeleeKbCaptainStates[i].base.native_id == msid) return &kMeleeKbCaptainStates[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMeleeKbSamusStates); i++)
        if (kMeleeKbSamusStates[i].base.native_id == msid) return &kMeleeKbSamusStates[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMeleeKbFoxStates); i++)
        if (kMeleeKbFoxStates[i].base.native_id == msid) return &kMeleeKbFoxStates[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMeleeKbDonkeyStates); i++)
        if (kMeleeKbDonkeyStates[i].base.native_id == msid) return &kMeleeKbDonkeyStates[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMeleeKbLinkStates); i++)
        if (kMeleeKbLinkStates[i].base.native_id == msid) return &kMeleeKbLinkStates[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMeleeKbPeachStates); i++)
        if (kMeleeKbPeachStates[i].base.native_id == msid) return &kMeleeKbPeachStates[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMeleeKbKoopaStates); i++)
        if (kMeleeKbKoopaStates[i].base.native_id == msid) return &kMeleeKbKoopaStates[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMeleeKbPurinStates); i++)
        if (kMeleeKbPurinStates[i].base.native_id == msid) return &kMeleeKbPurinStates[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMeleeKbYoshiStates); i++)
        if (kMeleeKbYoshiStates[i].base.native_id == msid) return &kMeleeKbYoshiStates[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMeleeKbMewtwoStates); i++)
        if (kMeleeKbMewtwoStates[i].base.native_id == msid) return &kMeleeKbMewtwoStates[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMeleeKbGwStates); i++)
        if (kMeleeKbGwStates[i].base.native_id == msid) return &kMeleeKbGwStates[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMeleeKbPopoStates); i++)
        if (kMeleeKbPopoStates[i].base.native_id == msid) return &kMeleeKbPopoStates[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMeleeKbNessStates); i++)
        if (kMeleeKbNessStates[i].base.native_id == msid) return &kMeleeKbNessStates[i];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMeleeKbSeakStates); i++)
        if (kMeleeKbSeakStates[i].base.native_id == msid) return &kMeleeKbSeakStates[i];
    return NULL;
}

// The articles (ftKb_SpecialN_800F16D0): items[MELEE_KB_OWN_ITEMS + i] is the article at the hat file's root + offset.
// 0xC + 4 * i is the file's hat_dynamics[i].
const MeleeItemDef *const kKbItemDefs[] = {
    &kMeleeKbBeam, NULL, NULL, NULL,   // ftData.x48_items[0..3]: the Cutter beam, the hammer (not simulated), two more
    &kMeleeKbMarioFire, &kMeleeKbDrVitamin, &kMeleeKbLuigiFire,
    &kMeleeKbFoxLaser, &kMeleeKbFoxBlaster, &kMeleeKbFalcoLaser, &kMeleeKbFalcoBlaster,
    &kMeleeKbPikachuBall, &kMeleeKbPikachuArc, &kMeleeKbPichuBall, &kMeleeKbPichuArc,
    &kMeleeKbSamusCharge,
    &kMeleeKbLinkArrow, &kMeleeKbLinkBow, &kMeleeKbCLinkArrow, &kMeleeKbCLinkBow,
    &kMeleeKbPeachToad, &kMeleeKbPeachSpore,
    &kMeleeKbKoopaFlame,
    &kMeleeKbMewtwoBall,
    &kMeleeKbGwChef, &kMeleeKbGwPan,
    &kMeleeKbIce,
    &kMeleeKbNessFlash, &kMeleeKbNessFlashExplode,
    &kMeleeKbSeakNeedle, &kMeleeKbSeakNeedleHeld,
};
static const KbCopyItem kItems[] = {
    { "PlKbCpMr.dat", "ftDataKirbyCopyMario", 0xC },
    { "PlKbCpDr.dat", "ftDataKirbyCopyDrmario", 0xC },
    { "PlKbCpLg.dat", "ftDataKirbyCopyLuigi", 0xC },
    { "PlKbCpFx.dat", "ftDataKirbyCopyFox", 0xC },
    { "PlKbCpFx.dat", "ftDataKirbyCopyFox", 0x10 },
    { "PlKbCpFc.dat", "ftDataKirbyCopyFalco", 0x18 },
    { "PlKbCpFc.dat", "ftDataKirbyCopyFalco", 0x1C },
    { "PlKbCpPk.dat", "ftDataKirbyCopyPikachu", 0xC },
    { "PlKbCpPk.dat", "ftDataKirbyCopyPikachu", 0x10 },
    { "PlKbCpPc.dat", "ftDataKirbyCopyPichu", 0xC },
    { "PlKbCpPc.dat", "ftDataKirbyCopyPichu", 0x10 },
    { "PlKbCpSs.dat", "ftDataKirbyCopySamus", 0xC },
    { "PlKbCpLk.dat", "ftDataKirbyCopyLink", 0xC },
    { "PlKbCpLk.dat", "ftDataKirbyCopyLink", 0x10 },
    { "PlKbCpCl.dat", "ftDataKirbyCopyClink", 0xC },
    { "PlKbCpCl.dat", "ftDataKirbyCopyClink", 0x10 },
    { "PlKbCpPe.dat", "ftDataKirbyCopyPeach", 0xC },
    { "PlKbCpPe.dat", "ftDataKirbyCopyPeach", 0x10 },
    { "PlKbCpKp.dat", "ftDataKirbyCopyKoopa", 0xC },
    { "PlKbCpMt.dat", "ftDataKirbyCopyMewtwo", 0x18 },
    { "PlKbCpGw.dat", "ftDataKirbyCopyGamewatch", 0x20 },
    { "PlKbCpGw.dat", "ftDataKirbyCopyGamewatch", 0x24 },
    { "PlKbCpPp.dat", "ftDataKirbyCopyPopo", 0xC },
    { "PlKbCpNs.dat", "ftDataKirbyCopyNess", 0xC },
    { "PlKbCpNs.dat", "ftDataKirbyCopyNess", 0x10 },
    { "PlKbCpSk.dat", "ftDataKirbyCopySeak", 0xC },
    { "PlKbCpSk.dat", "ftDataKirbyCopySeak", 0x10 },
};
_Static_assert(SM_ARRAY_COUNT(kItems) + MELEE_KB_OWN_ITEMS == KB_NITEMS, "KB_NITEMS");
const KbCopyItem *melee_kb_copy_item(s32 i) { return i >= 0 && i < (s32)SM_ARRAY_COUNT(kItems) ? &kItems[i] : NULL; }

// A callback id below Kirby's own: the hat's donor (ref: the fn_ callbacks the copies set are the donors' under Kirby's hat)
void melee_kb_copy_callback(World *w, Entity *e, u32 id, Entity *other)
{
    switch (melee_kb_cvars(e)->hat) {
    case MELEE_FT_MARIO:
    case MELEE_FT_DRMARIO:
    case MELEE_FT_LUIGI: melee_kb_mario_callback(w, e, id, other); break;
    case MELEE_FT_FOX:
    case MELEE_FT_FALCO: melee_kb_fox_callback(w, e, id, other); break;
    case MELEE_FT_SAMUS: melee_kb_samus_callback(w, e, id, other); break;
    case MELEE_FT_ZELDA: melee_kb_zelda_callback(w, e, id, other); break;
    case MELEE_FT_DONKEY: melee_kb_dk_callback(w, e, id, other); break;
    case MELEE_FT_LINK:
    case MELEE_FT_CLINK: melee_kb_lk_callback(w, e, id, other); break;
    case MELEE_FT_PEACH: melee_kb_pe_callback(w, e, id, other); break;
    case MELEE_FT_PURIN: melee_kb_pr_callback(w, e, id, other); break;
    case MELEE_FT_YOSHI: ys_lay_callback(w, e, id, other); break;   // the tongue's catch (MCB_YS_LAY_*)
    case MELEE_FT_MEWTWO: melee_kb_mt_callback(w, e, id, other); break;
    case MELEE_FT_GAMEWATCH: melee_kb_gw_callback(w, e, id, other); break;
    case MELEE_FT_POPO: melee_kb_ic_callback(w, e, id, other); break;
    case MELEE_FT_NESS: melee_kb_ns_callback(w, e, id, other); break;
    case MELEE_FT_SEAK: melee_kb_sk_callback(w, e, id, other); break;
    default: break;
    }
}
