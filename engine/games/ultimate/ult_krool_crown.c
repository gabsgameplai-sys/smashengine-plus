// ult_krool_crown.c — King K. Rool's crown off and on his head (PB-U-KROOL; claims ult.krool.crown-drop, ult.krool.crown-catch, ult.krool.crown-item*).
//
// The rule is K. Rool's own C++ in main: SPECIAL_S_THROW's end raises FIGHTER_KROOL_INSTANCE_WORK_ID_FLAG_DROP_CROWN while the Crownerang is still out (lua2cpp_krool).
// Every status change while it is up hides the crown on his head (VisibilityModule::set_int64 "crown" -> "crown_hide"; the status defaults would show it again), except
// SPECIAL_S_THROW / _CATCH / _GET, and arms the catch search around him (param_special_s special_s_catch_*). The crown comes back by the catch (the search meets his own
// Crownerang: SPECIAL_S_CATCH), by the item (the crown that fell, ITEM_KIND_KROOLCROWN, touching him: SPECIAL_S_GET; or the item's end after its delete_frame), and by a
// new stock. A catch or pickup plays its motion only from the standing, walking, running, jumping and falling statuses (main+0xC06750) and once the frames the item's
// respawn set (special_s_get_motion_skip_frame) have run out; otherwise the crown shows at once with its effect and sound (FLAG_SHOW_CROWN). While it is off his side
// special is SPECIAL_S_FAILURE (the lua's SPECIAL_S pre).
// ref: main+0xC067C0 (slot 43), +0xC069D0 (the catch search), +0xC06B80 (slot 46, the events: 0x193084a015 the crown landed -> the item, 0x1e21f6648d the item touched him,
//      0x1b609402fc the item's end, 0x1e1cb237c2 the item's respawn), +0xC06030 / +0xC06550 (slots 48 / 49, the search hit and the catch), +0xC06750, +0xC04290 (slot 7),
//      +0xC04080 / +0xC041C0 / +0xC08430 (the stock's end: the crown article and the item removed), +0xC04C20 (slot 13, FLAG_SHOW_CROWN)
#include <string.h>

#include "ult_acmd.h"
#include "ult_article.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_krool_crown.h"
#include "ult_krool_waist.h"
#include "ult_status.h"
#include "ult_work.h"

enum { KC_ARTICLE_CROWN = 4, KC_ARTICLE_PIRATEHAT = 0, KC_UST_DEAD = 181 };
#define KC_SCRIPT_GET_EXPRESSION 0x16d45e9be1ull   // (the expression script the crown's return calls: the face, not run here)
#define KC_SCRIPT_GET_SOUND 0x15fde8bcefull        // (its sound script)

static bool kflag(const Entity *e, u32 id) { bool b = false; return ult_wk_get_flag(ult_cext(e), id, &b) && b; }

bool ult_krool_crown_dropped(const Entity *e) { return kflag(e, ULT_KROOL_FLAG_DROP_CROWN); }

// ref: main+0xC06750: statuses 0 .. 26 in the mask 0x5e6f9fb (WAIT, WALK, DASH, RUN, RUN_BRAKE, TURN, TURN_DASH, TURN_RUN, JUMP_SQUAT .. FALL_AERIAL, the landings ...),
//      SPECIAL_S_THROW and SPECIAL_S_FAILURE
bool ult_krool_crown_motion_ok(const Entity *e)
{
    const s32 st = ult_cext(e)->status;
    return (st >= 0 && st <= 26 && ((0x5e6f9fbu >> st) & 1u)) || st == ULT_KROOL_ST_THROW || st == ULT_KROOL_ST_FAILURE;
}

static void crown_show(World *w, Entity *e)
{
    if (!ult_article_exists(w, e, KC_ARTICLE_PIRATEHAT)) ult_vis_set_int64(w, e, ult_hash40("crown"), ult_hash40("crown_normal"));
    ult_call_script_single_cat(w, e, ULT_CAT_SOUND, KC_SCRIPT_GET_SOUND);
}

void ult_krool_crown_back(World *w, Entity *e, bool motion, s32 status)
{
    if (!ult_krool_is(w, e)) return;
    UltExt *x = ult_ext(e);
    s32 skip = 0;
    (void)ult_wk_get_int(x, ULT_KROOL_INT_GET_SKIP, &skip);
    (void)ult_wk_set_flag(x, ULT_KROOL_FLAG_DROP_CROWN, false);
    if (motion && skip <= 0 && ult_krool_crown_motion_ok(e)) ult_request_status(e, status);   // (change_status_request: taken after his next main, as slot 49 asks it)
    else crown_show(w, e);
}

void ult_krool_crown_reset(World *w, Entity *e)
{
    if (!ult_krool_is(w, e)) return;
    (void)ult_wk_set_flag(ult_ext(e), ULT_KROOL_FLAG_DROP_CROWN, false);
    (void)ult_wk_set_int(ult_ext(e), ULT_KROOL_INT_GET_SKIP, 0);
}

void ult_krool_crown_frame(World *w, Entity *e)
{
    if (!ult_krool_is(w, e)) return;
    UltExt *x = ult_ext(e);
    s32 skip = 0;
    if (ult_wk_get_int(x, ULT_KROOL_INT_GET_SKIP, &skip) && skip > 0) (void)ult_wk_set_int(x, ULT_KROOL_INT_GET_SKIP, skip - 1);
}

void ult_krool_crown_status_change(World *w, Entity *e)
{
    if (!ult_krool_is(w, e) || !ult_krool_crown_dropped(e)) return;
    const s32 st = ult_cext(e)->status;
    if (st == KC_UST_DEAD) {   // (the stock's end: the Crownerang and the crown item go, the next stock wears the crown; sp_krool_crown_* : the item gone with DEAD)
        ult_krool_crown_articles_end(w, e);
        (void)ult_wk_set_flag(ult_ext(e), ULT_KROOL_FLAG_DROP_CROWN, false);
        return;
    }
    if (st != ULT_KROOL_ST_THROW && st != ULT_KROOL_ST_CATCH && st != ULT_KROOL_ST_GET) ult_vis_set_int64(w, e, ult_hash40("crown"), ult_hash40("crown_hide"));
}
