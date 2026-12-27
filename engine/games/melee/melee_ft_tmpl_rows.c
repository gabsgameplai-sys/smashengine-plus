// melee_ft_tmpl_rows.c — the template fighters' special moves (melee_ft_tmpl.h): each state's
// msid, submotion and move id from its fighter's state table (ref: melee src/melee/ft/kinds/
// ftXx/ftxx.c: ftXx_Init_MotionStateTable; ftXx/forward.h: ftXx_MS_*, ftXx_SM_*), its articles'
// ItemKinds from ftXx_Init_OnLoad (it_8026B3F8 on ftData.x48_items). Velocities, landing lags,
// charge lengths and the shots' speeds are rough stand-ins for the special attributes.
#include "melee_ft_tmpl.h"

enum { N = 18, S = 19, HI = 20, LW = 21 };   // FtMoveId
#define ST(ms_, sm_, nm, mv_, ...) { .ms = (ms_), .sm = (sm_), .name = (nm), .move = (mv_), __VA_ARGS__ }
#define FIGHTER(var, k, st_, pr_, ...) \
    static const MtFighter var = { .kind = (k), .st = st_, .nst = SM_ARRAY_COUNT(st_), .proj = pr_, .nproj = SM_ARRAY_COUNT(pr_), __VA_ARGS__ }
#define E(n, s, hi, lw, an, as, ahi, alw) .entry = { n, s, hi, lw, an, as, ahi, alw }

// ItemKind (ref: melee src/melee/it/forward.h)
enum {
    IT_KIRBY_CBEAM = 50, IT_LINK_BOMB = 58, IT_CLINK_BOMB = 59,
    IT_LINK_BOOMERANG = 60, IT_CLINK_BOOMERANG = 61, IT_LINK_ARROW = 64, IT_CLINK_ARROW = 65, IT_NESS_PKFIRE = 66,
    IT_SAMUS_BOMB = 93, IT_SAMUS_CHARGE = 94, IT_SAMUS_MISSILE = 95, IT_KOOPA_FLAME = 100,
    IT_ICECLIMBER_ICE = 106, IT_ZELDA_DINFIRE = 108,
};

// --- Mario, Dr. Mario and Luigi: hand-ported (melee_ft_mario.c) ---------------------------------------

// --- Pikachu and Pichu: hand-ported (melee_ft_pikachu.c) ---------------------------------------------

#define FIGHTER0(var, k, st_, ...) static const MtFighter var = { .kind = (k), .st = st_, .nst = SM_ARRAY_COUNT(st_), __VA_ARGS__ }

// --- Samus: hand-ported (melee_ft_samus.c) ----------------------------------------------------------------

// --- Sheik and Zelda: hand-ported (melee_ft_sheik.c, melee_ft_zelda.c, melee_ft_tele.c) ---------------------

// --- the Ice Climbers (Popo and Nana): hand-ported (melee_ft_popo.c) ---

// --- Link and Young Link: hand-ported (melee_ft_link.c) -----------------------------------------------------

// --- Donkey Kong: hand-ported (melee_ft_donkey.c) ------------------------------------------------------

// --- Bowser: hand-ported (melee_ft_koopa.c) ---------------------------------------------------------------

// --- Ness: hand-ported (melee_ft_ness.c) ---------------------------------------------------------------

// --- Mewtwo: hand-ported (melee_ft_mewtwo.c) ---------------------------------------------------------------

// --- Mr. Game & Watch: hand-ported (melee_ft_gamewatch.c) -------------------------------------------------------

const MtFighter *const kMtFighters[] = {
    NULL,
};

