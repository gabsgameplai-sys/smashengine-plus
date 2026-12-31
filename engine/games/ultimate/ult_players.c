// ult_players.c — Ultimate's players with several bodies (ARCHITECTURE §2.9): the Ice Climbers' Nana,
// the Pokemon Trainer's three Pokemon (Pokemon Change) and Pyra <-> Mythra (down special).
//
// Nana (fighter kind nana) is a PARTNER on the core's generic follow: Popo's input SM_FOLLOW_DELAY
// frames late while synced, a stand-in walking her back when not (sm_player.c); the game's own follow
// and CPU code (lua2cpp_nana) is unread (claim ult.nana.follow, divergence ult.nana.follow). Her KO costs
// no stock; she comes back with Popo's next one and goes down with him (the core's stock rules: both
// through Dead, Standby and Rebirth, hers beside his). Their specials are the templates' (both climbers
// play the move from their own input; no Belay pull, no synced Blizzard, no Nana-only rules).
//
// The forms swap at the end of the down special's first motion (special_lw_in: the Pokemon returning,
// Pyra or Mythra leaving): the next form takes the player where the first stood, with its damage,
// facing, jumps used and air speed, and plays its special_lw_out (ult_ft_tmpl.c ult_tmpl_swap_in).
// Pokemon Change's order is Squirtle, Ivysaur, Charizard. Not simulated: the Trainer (his body in the
// background, the ball), the swap's time in the ball, Pyra's and Mythra's shared stale queue and meter.
// Divergence ult.forms.swap.
#include <string.h>

#include "sm_player.h"
#include <stdlib.h>
#include "ult_article.h"
#include "ult_hash.h"
#include "ult_hit.h"
#include "ult_fighters.h"
#include "ult_lua_int.h"
#include "ult_status.h"
#include "ult_work.h"

static s32 kind_named(const char *n)
{
    for (s32 k = 0; k < ULT_NKINDS; k++)
        if (!strcmp(kUltKindNames[k], n)) return k;
    return -1;
}

static const char *name_of(s32 kind) { return kind >= 0 && kind < ULT_NKINDS ? kUltKindNames[kind] : ""; }

u32 ult_bodies(s32 kind, SmBodySpec *out, u32 max)
{
    static const char *const kRot[3] = { "pzenigame", "pfushigisou", "plizardon" };
    const char *n = name_of(kind);
    u32 c = 0;
    memset(out, 0, sizeof *out * max);
    if (!strcmp(n, "popo")) {
        if (max >= 1) out[c].kind = kind_named("nana"), out[c++].role = SM_BODY_PARTNER;
    } else if (!strcmp(n, "rosetta")) {
        if (max >= 1) out[c].kind = ULT_KIND_TICO, out[c++].role = SM_BODY_COMPANION;   // Luma (ult_tico.c)
    } else if (!strcmp(n, "eflame") || !strcmp(n, "elight")) {
        if (max >= 1) out[c].kind = kind_named(!strcmp(n, "eflame") ? "elight" : "eflame"), out[c++].role = SM_BODY_FORM;
    } else {
        for (s32 i = 0; i < 3; i++) {
            if (strcmp(n, kRot[i])) continue;
            for (s32 k = 1; k < 3 && c < max; k++) out[c].kind = kind_named(kRot[(i + k) % 3]), out[c++].role = SM_BODY_FORM;
        }
    }
    return c;
}

bool ult_can_swap(World *w, const Entity *e)
{
    return player_is_active(w, e) && player_next_form(w, e->fighter.port) >= 0;
}

bool ult_form_swap(World *w, Entity *e)
{
    if (!ult_can_swap(w, e)) return false;
    UltExt *x = ult_ext(e);
    Situation sit = e->situation;
    Entity *dst = player_form_wake(w, e, player_next_form(w, e->fighter.port));
    if (!dst) return false;
    ult_fighter_reinit(w, dst);
    UltExt *y = ult_ext(dst);
    y->input_enabled = 1;
    y->pad = x->pad;
    y->jump_count = x->jump_count;
    ult_set_situation(w, dst, sit);
    ult_change_status(w, dst, UST_SPECIAL_LW);
    // the air speed the out-motion had
    if (sit != SM_GROUND) {
        y->en[ULT_KE_GRAVITY].speed[1] = x->en[ULT_KE_GRAVITY].speed[1];
        y->en[ULT_KE_CONTROL].speed[0] = x->en[ULT_KE_CONTROL].speed[0];
    }
    ult_tmpl_swap_in(w, dst);
    return true;
}

// --- Pyra <-> Mythra on the interpreted statuses (claim ult.elight.swap) ----------------------------------------------------------------
//
// The game: the down special's status (479, lua2cpp_elight fn 0x17b10) sends FighterElementLinkEventChange to the weapons and items linked to
// the fighter, and its loop main (fn 0x1a4c4) changes the status to SPECIAL_LW_STANDBY (481) when the motion has ended (11 frames); 481's main
// hides the body (hit status, items, area, visibility, shadow) and the other form's fighter object takes the port's place in the probe's list.
// The trace shows that object for 6 records with no status (status -1, an uninitialised module accessor: position 0, hitlag and the body
// fields garbage), then it is in SPECIAL_LW_OUT (482) with the motion not yet started (rate 0), and from the next record the 40-tick motion runs.
// Here the departing body is the player's active body when it enters 481: the other form wakes in the player's slot with the damage, the
// facing, the jumps and the situation (player_form_wake), has no status for ULT_ELEM_LIMBO ticks and then enters 482 (its own lua2cpp pre and main).
#define ULT_ELEM_STANDBY 481
#define ULT_ELEM_OUT 482
#define ULT_ELEM_LIMBO 6
#define ULT_SLIDE_PENDING 0x5A   // (the stop energy's otherwise unused abs_first: the carried slide waits a tick)
// The Pokemon Trainer's Pokemon (claim ult.ptrainer.change): the same hand-over at SPECIAL_LW_STANDBY, 13 limbo records instead of 6
#define ULT_POKE_LIMBO 13
#define ULT_POKE_SEND_CHANGE 0x200000E2u   // FIGHTER_POKEMON_INSTANCE_WORK_ID_FLAG_SEND_POKEMON_CHANGE

bool ult_is_pokemon(const World *w, const Entity *e)
{
    const char *n = ult_char(w, e)->base.name;
    return !strcmp(n, "pzenigame") || !strcmp(n, "pfushigisou") || !strcmp(n, "plizardon");
}
#define is_pokemon ult_is_pokemon

static bool is_element(const World *w, const Entity *e)
{
    const char *n = ult_char(w, e)->base.name;
    return !strcmp(n, "elight") || !strcmp(n, "eflame") || is_pokemon(w, e);
}

bool ult_is_limbo(const Entity *e) { return e->kind == SM_KIND_FIGHTER && ult_cext(e)->status < 0; }

// A fighter whose body the game does not show (the renderer leaves it out; the fuzzer's pose oracle skips it): Egg Lay's victim inside the egg (YOSHI_EGG 0xF4,
// claim ult.yoshi.egg-model), the form that takes over at a form change during its limbo (above), and an Inhale's victim inside the mouth or the star
// (SWALLOWED 0xE6, SWALLOWED_CAPTURE 0xE9, SWALLOWED_DRINK 0xEA, SWALLOWED_THROWN_STAR 0xEC: the star's own lua asks for the motion "invalid"; claim ult.swallowed.unseen)
// (Another game's Yoshi's egg is shown: no egg article of ours is drawn around it, ult_xg_egg.)
bool ult_body_unseen(const Entity *e)
{
    s32 s = ult_cext(e)->status;
    // Yoshi's grab's victim in his mouth (CAPTURE_PULLED_YOSHI 0xF5 .. CAPTURE_DAMAGE_YOSHI 0xF7, ours the common CAPTURE_PULLED / WAIT / DAMAGE: divergence ult.yoshi.grab-tongue)
    // to the throw's release (THROWN), and Egg Lay's after the swallow (CAPTURE_YOSHI 0xF3 with FIGHTER_INSTANCE_WORK_ID_FLAG_CAPTURE_YOSHI): the game draws neither
    // (Eden, sp_yoshi_nrm_grab_f 480 .. 520, sp_yoshi_nrm_grab_u 535 .. 543 hidden, 547 shown; sp_yoshi_egg_lay 395 .. 407; claim ult.yoshi.grab-hidden). The playtest
    // 2026-12-30's "the victim is not correctly hidden when Yoshi grabs the victim and puts him in his mouth" (yoshi-fox note 6)
    const bool mouth = ult_cext(e)->mouth_held && (s == UST_CAPTURE_PULLED || s == UST_CAPTURE_WAIT || s == UST_CAPTURE_DAMAGE || s == UST_THROWN);
    return ult_is_limbo(e) || (s == 0xF4 && !ult_cext(e)->xg_egg) || s == 0xE6 || s == 0xE9 || s == 0xEA || s == 0xEC || mouth || (s == 0xF3 && ult_yoshi_swallowed(e));
}

// FIGHTER_ELEMENT_INSTANCE_WORK_ID_FLAG_ENABLE_CHANGE (0x200000E0): the fighter's C++ raises it while the other form can take over; the down special's check
// (lua2cpp_elight fn 0x2ab0) asks for it, else the squat wins. Here: while the player has the other form to wake (claim ult.elight.enable-change)
void ult_element_frame(World *w, Entity *e)
{
    // FIGHTER_INSTANCE_WORK_ID_FLAG_DISABLE_RUN: Giga Bowser's dash ends in a WALK, never a RUN (the common dash main turns the run into a walk; claim ult.koopag.no-run)
    if (!strcmp(ult_char(w, e)->base.name, "koopag")) {
        static u32 id;
        static bool got;
        if (!got) id = ult_lua_cval("FIGHTER_INSTANCE_WORK_ID_FLAG_DISABLE_RUN", &got);
        if (got) (void)ult_wk_set_flag(ult_ext(e), id, true);
        // no grab, no shield, no dodge and no down tilt (sp_koopag_grabf 390 and sp_koopag_tilts 520: Z and a tilt-down press do nothing in the game; claim ult.koopag.no-grab)
        static const char *const kForbid[] = {
            "FIGHTER_STATUS_TRANSITION_TERM_ID_CONT_CATCH", "FIGHTER_STATUS_TRANSITION_TERM_ID_CONT_CATCH_DASH", "FIGHTER_STATUS_TRANSITION_TERM_ID_CONT_CATCH_TURN",
            "FIGHTER_STATUS_TRANSITION_TERM_ID_CONT_ATTACK_LW3", "FIGHTER_STATUS_TRANSITION_TERM_ID_CONT_GUARD", "FIGHTER_STATUS_TRANSITION_TERM_ID_CONT_GUARD_ON",
            "FIGHTER_STATUS_TRANSITION_TERM_ID_CONT_ESCAPE" };
        for (int i = 0; i < 7; i++) {
            bool ok;
            u32 t = ult_lua_cval(kForbid[i], &ok);
            if (ok) ult_term_forbid(ult_ext(e), t, true);
        }
    }
    if (!is_element(w, e) || is_pokemon(w, e)) return;
    (void)ult_wk_set_flag(ult_ext(e), 0x200000E0u, ult_can_swap(w, e));
    if (ult_ext(e)->en[ULT_KE_STOP].abs_first == ULT_SLIDE_PENDING) {
        ult_ext(e)->en[ULT_KE_STOP].abs_first = 0;
        ult_energy_enable(e, ULT_KE_STOP, true);
    }
    ult_article_sword_frame(w, e);
}

void ult_element_entered(World *w, Entity *e, s32 status)
{
    if (status != ULT_ELEM_STANDBY || !is_element(w, e) || !ult_can_swap(w, e)) return;
    UltExt *x = ult_ext(e);
    Situation sit = e->situation;
    Entity *dst = player_form_wake(w, e, player_next_form(w, e->fighter.port));
    if (!dst) return;
    ult_article_remove(w, e, ULT_EFLAME_ARTICLE_ESWORD);   // (the body that swaps out takes its sword with it: gone from the record of the limbo, sp_eflame_art 636; claim ult.eflame.esword-swap)
    ult_fighter_reinit(w, dst);
    UltExt *y = ult_ext(dst);
    y->input_enabled = x->input_enabled;
    y->cpu = x->cpu;
    y->pad = x->pad;
    y->jump_count = x->jump_count;
    y->status_frame = 0;
    ult_set_situation(w, dst, sit);
    if (!is_pokemon(w, e) && sit == SM_GROUND) {   // (a swap out of a dash or a slide: the body keeps sliding at the speed the other left with and brakes on, sp_eflame_w42a_swapdash 335: -1.0777 then -0.121 a tick; claim ult.elight.swap-slide)
        y->en[ULT_KE_STOP] = x->en[ULT_KE_STOP];
        ult_energy_enable(dst, ULT_KE_STOP, x->en[ULT_KE_STOP].speed[0] != 0.0F);
    }
}

// A Pokemon's down special check (lua2cpp_pfushigisou fn 0x1420, the slot the common special check calls) raises SEND_POKEMON_CHANGE and answers false: the
// common code goes on (the squat starts) and the C++ side then puts the fighter into SPECIAL_LW the same tick (the trace: 479 from the tick of the squat's
// start, prev_state 17, motion frame 0). Here: after the status code ran (claim ult.ptrainer.change).
void ult_element_after_exec(World *w, Entity *e)
{
    if (!is_pokemon(w, e)) return;
    UltExt *x = ult_ext(e);
    bool on = false;
    if (!ult_wk_get_flag(x, ULT_POKE_SEND_CHANGE, &on) || !on) return;
    (void)ult_wk_set_flag(x, ULT_POKE_SEND_CHANGE, false);
    if (ult_can_swap(w, e) && x->status != UST_SPECIAL_LW) ult_change_status(w, e, UST_SPECIAL_LW);
}

// A KO'd Pokemon: the Trainer sends the next one out (claim ult.ptrainer.ko-change). The game (rebirth_pzenigame: Squirtle DEAD at 398, STANDBY 399) lists the port with no
// fighter in its place from 400 (status -1, kind -1) and the next Pokemon, Ivysaur, in REBIRTH at 485 already on the platform's place (0, 50), where a plain revival starts at
// 460 above it and comes down over rebirth_move_frame (60). The Pokemon's revival moves over rebirth_move_frame_trainer (35) instead, the 25 records less spent in the limbo:
// both fall at 761. Here the Standby lasts those 25 more, then the next body wakes in REBIRTH (ult_cliff.c), its damage 0 and its stocks the player's.
bool ult_poke_ko_due(World *w, Entity *e, f32 *extra)
{
    *extra = 0.0F;
    if (!is_pokemon(w, e) || !ult_can_swap(w, e)) return false;
    *extra = ult_cp_hash(w, e, ult_hash40("rebirth_move_frame")) - ult_cp_hash(w, e, ult_hash40("rebirth_move_frame_trainer"));
    return true;
}

Entity *ult_poke_ko_handover(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    Entity *dst = player_form_wake(w, e, player_next_form(w, e->fighter.port));
    if (!dst) return NULL;
    ult_fighter_reinit(w, dst);
    UltExt *y = ult_ext(dst);
    y->input_enabled = x->input_enabled;
    y->cpu = x->cpu;
    y->pad = x->pad;
    // the C++ sends the next Pokemon out of the Trainer's ball: FIGHTER_INSTANCE_WORK_ID_FLAG_REBIRTH_NO_MOVE (0x20000032) and FIGHTER_POKEMON_INSTANCE_WORK_ID_FLAG_RESTART_FROM_MBALL
    // (0x200000E1), which the Pokemon's own REBIRTH init and main read (lua2cpp_pfushigisou REBIRTH: sub_rebirth_uniq_process_init_core(rebirth_move_frame_trainer, .., 0.094) and the
    // motion "respawn")
    (void)ult_wk_set_flag(y, 0x20000032u, true);
    (void)ult_wk_set_flag(y, 0x200000E1u, true);
    ult_change_status(w, dst, UST_REBIRTH);
    y->prev_status = UST_WAIT;   // (the body the ball sends out: the trace's PREV_STATUS_KIND 0 through the revival, rebirth_pzenigame 485 .. 760)
    y->status_frame = 0;   // (and shows its first REBIRTH record with no frame, 1 the next: rebirth_pzenigame 485 .. 486)
    return dst;
}

bool ult_element_limbo(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status >= 0) return false;
    if (++x->status_frame >= (is_pokemon(w, e) ? ULT_POKE_LIMBO : ULT_ELEM_LIMBO)) {
        const f32 slide = x->en[ULT_KE_STOP].speed[0];   // (the speed the other form left with, claim ult.elight.swap-slide)
        ult_change_status(w, e, ULT_ELEM_OUT);
        if (slide != 0.0F && !is_pokemon(w, e)) {   // (a stop energy that brakes by the form's own ground_brake from the carried speed)
            ult_energy_reset_lua(w, e, ULT_KE_STOP, 0, slide, 0.0F);   // (a speed past the walk's maximum brakes at stop_over_speed_brake_mul times ground_brake: Pyra's 0.16, Mythra's 0.121)
            ult_energy_enable(e, ULT_KE_STOP, false);   // (shown at the first record, it brakes and moves from the next: ult_element_frame)
            ult_ext(e)->en[ULT_KE_STOP].abs_first = ULT_SLIDE_PENDING;
        }
        ult_article_sword_frame(w, e);   // (Mythra's sword is listed from the record the swap's 482 begins, sp_eflame_art 642)
        x->prev_status = 0;   // the fighter object stood in WAIT before (the trace's prev_state)
        x->trace_buttons = 0; // and its controls are shown from the next record (buttons 0 on this one)
        x->trace_stick[0] = x->trace_stick[1] = 0.0F;
    }
    return true;
}
