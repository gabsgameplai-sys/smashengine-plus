// ult_catch_special.c — the special catches (research/ultimate/status_interpreter.md section 39a).
//
// A catch box's tenth argument is the victim's own status (FIGHTER_STATUS_KIND_CAPTURE_PULLED for a plain grab; CATCHED_GANON for Flame Choke, KOOPA_DIVED for Koopa
// Klaw, SWALLOWED for the Inhale, ...). On the contact the game puts the victim in that status and the attacker in the catch status of the move he is in; the victim runs
// the status code of lua2cpp_common (or his own module) with the attacker's accessor as its parent (LINK_NO_CAPTURE). The attacker's side is native code in the game (the
// lua loop of the move never reads the catch: the statuses of every catch move are in the traces), so the pairs are the table below, read off the recordings.
// claim ult.catch.special-pair
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_mii.h"
#include "ult_article.h"
#include "ult_fighters.h"
#include "ult_hit.h"
#include "ult_lua.h"
#include "ult_math.h"
#include "ult_lua_int.h"
#include "ult_sound.h"
#include "ult_status.h"
#include "ult_work.h"
#include "sm_xhit.h"

typedef struct SpecialCatch {
    const char *fighter;
    const char *victim_status;     // lua_const names
    const char *attacker_status;
    const char *flag;              // the attacker's status flag the catch raises (the game's C++ sets it; no script does), or NULL
} SpecialCatch;

static const SpecialCatch kSpecialCatch[] = {
    { "ganon", "FIGHTER_STATUS_KIND_CATCHED_GANON", "FIGHTER_GANON_STATUS_KIND_SPECIAL_S_CATCH", NULL },
    { "ganon", "FIGHTER_STATUS_KIND_CATCHED_AIR_GANON", "FIGHTER_GANON_STATUS_KIND_SPECIAL_AIR_S_CATCH", NULL },
    { "ganon", "FIGHTER_STATUS_KIND_CLUNG_GANON", "FIGHTER_GANON_STATUS_KIND_SPECIAL_HI_CLING", NULL },
    { "captain", "FIGHTER_STATUS_KIND_CLUNG_CAPTAIN", "FIGHTER_CAPTAIN_STATUS_KIND_SPECIAL_HI_CLING", NULL },
    { "demon", "FIGHTER_STATUS_KIND_DEMON_DIVED", "FIGHTER_DEMON_STATUS_KIND_SPECIAL_LW_CATCH", NULL },
    { "koopa", "FIGHTER_STATUS_KIND_KOOPA_DIVED", "FIGHTER_KOOPA_STATUS_KIND_SPECIAL_S_SQUAT", "FIGHTER_KOOPA_STATUS_SPECIAL_S_FLAG_CAPTURE" },
    { "ridley", "FIGHTER_STATUS_KIND_CATCHED_RIDLEY", "FIGHTER_RIDLEY_STATUS_KIND_SPECIAL_S_CATCH", NULL },
    { "ridley", "FIGHTER_STATUS_KIND_STABBED_RIDLEY", NULL, "FIGHTER_RIDLEY_STATUS_SPECIAL_LW_FLAG_TO_FINISH" },   // (Skewer: the tip hit impales; the status stays, its loop turns to SPECIAL_LW_FINISH on the raised flag a tick later; ult.ridley.skewer-catch)
    { "dedede", "FIGHTER_STATUS_KIND_SWALLOWED", "FIGHTER_DEDEDE_STATUS_KIND_SPECIAL_N_SWALLOW_WAIT", NULL },
    { "kirby", "FIGHTER_STATUS_KIND_SWALLOWED", "FIGHTER_KIRBY_STATUS_KIND_SPECIAL_N_SWALLOW_WAIT", NULL },
    // (K. Rool's Blunderbuss suction: game_specialnsuction's CATCH boxes name SWALLOWED; his C++ takes him to SPECIAL_N_SWALLOW 0x1E4, whose lua sends the swallow's
    // event and goes to SPECIAL_N_SPIT. Without the row the catch fell back to the plain grab, CATCH_PULL / CAPTURE_PULLED: the playtest of 2026-12-21,
    // kingkrool-fox 4. Read off the scripts, no recording: claim ult.krool.suction-catch)
    { "krool", "FIGHTER_STATUS_KIND_SWALLOWED", "FIGHTER_KROOL_STATUS_KIND_SPECIAL_N_SWALLOW", NULL },   // (sp_kirby_inhale_hit: the same family as Dedede's, claim ult.kirby.inhale-catch)
    { "diddy", "FIGHTER_STATUS_KIND_CLUNG_DIDDY", "FIGHTER_DIDDY_STATUS_KIND_SPECIAL_S_STICK", NULL },
    { "mewtwo", "FIGHTER_STATUS_KIND_MEWTWO_THROWN", "FIGHTER_MEWTWO_STATUS_KIND_SPECIAL_S_THROW", NULL },   // (wave 31f: Confusion's hit turns the victim round; sp_mewtwo_confusion_hit, claim ult.mewtwo.confusion-catch)
    { "gaogaen", "FIGHTER_STATUS_KIND_SWING_GAOGAEN_CATCHED", "FIGHTER_GAOGAEN_STATUS_KIND_SPECIAL_S_THROW", NULL },   // (51f: Alolan Whip, sp_gaogaen_side_hit 366: the victim's SWING_GAOGAEN family, claim ult.gaogaen.whip-flow)
    { "shizue", "FIGHTER_STATUS_KIND_CAPTURE_PULLED_FISHINGROD", "FIGHTER_SHIZUE_STATUS_KIND_SPECIAL_S_HIT", NULL },   // (wave 37a: the Fishing Rod's hook, ult_ft_shizue_art_rod_hook.inc, claim ult.shizue.rod-hook)
    { "master", "FIGHTER_STATUS_KIND_CAPTURE_MASTER_SWORD", "FIGHTER_MASTER_STATUS_KIND_SPECIAL_HI_HIT", NULL },   // (wave 39d: the Sword of the Creator's lasso, ult_ft_master.c, claim ult.master.sword-catch)
    { "reflet", "FIGHTER_STATUS_KIND_CATCHED_REFLET", NULL, NULL },   // (wave 38d: Nosferatu; the holder stays in SPECIAL_LW, claim ult.reflet.nosferatu-catch)
    { "dolly", "FIGHTER_STATUS_KIND_DOLLY_SUPER_SPECIAL2_CAPTURE", "FIGHTER_DOLLY_STATUS_KIND_SUPER_SPECIAL2_BLOW", NULL },   // (wave 48a: Buster Wolf, sp_dolly_w47f_buster, claim ult.dolly.buster-catch)
    { "wario", "FIGHTER_STATUS_KIND_BITTEN_WARIO_START", "FIGHTER_WARIO_STATUS_KIND_SPECIAL_N_BITE_START", NULL },   // (wave 55c: Chomp's bite, sp_wario_w55c_chomp_air, claim ult.w55c.wario-bite)
    // the Mii Brawler's Suplex (side 3; its CATCH boxes name these victim statuses, miifighter game_specials3 / game_specialairs3): on the floor the throw itself, in the air the catch
    // that carries the victim down (claim ult.mii.suplex-catch: the pairs are by name, no Mii recording exists)
    { "miifighter", "FIGHTER_STATUS_KIND_MIIFIGHTER_SUPLEX_THROWN", "FIGHTER_MIIFIGHTER_STATUS_KIND_SPECIAL_S3_THROW", NULL },
    { "miifighter", "FIGHTER_STATUS_KIND_MIIFIGHTER_SUPLEX_AIR_CAPTURED", "FIGHTER_MIIFIGHTER_STATUS_KIND_SPECIAL_S3_CATCH", NULL },
    { "miifighter", "FIGHTER_STATUS_KIND_MIIFIGHTER_COUNTER_THROWN", "FIGHTER_MIIFIGHTER_STATUS_KIND_SPECIAL_LW3_THROW", NULL },   // (Counter Throw's search, mii_counter_search)
    { "yoshi", "FIGHTER_STATUS_KIND_CAPTURE_YOSHI", "FIGHTER_YOSHI_STATUS_KIND_SPECIAL_N_1", NULL },   // (wave 28a: Egg Lay, sp_yoshi_egg_lay: the tongue's catch pulls the victim in, claim ult.yoshi.egg-lay)
};

static s32 cval(const char *name);
static void script_late(Entity *e);
static bool swallower(const World *w, const Entity *h, s32 *wait, s32 *go, s32 *eat);

// The victim statuses of the special catches (FIGHTER_STATUS_KIND_ ids of lua_const): CLUNG_GANON .. KOOPA_DIVED 189 .. 196, SWALLOWED .. the Diddy clings and Yoshi's captures 230 .. 247,
// CATCHED / DRAGGED / STABBED_RIDLEY 369 .. 371, DEMON_DIVED 458, the Mii Brawler's COUNTER_THROWN .. SUPLEX_AIR_LANDING 387 .. 392
bool ult_special_victim(s32 s)
{
    return (s >= 0xBD && s <= 0xC7) || (s >= 0xE6 && s <= 0xF7) || (s >= 0x171 && s <= 0x173) || s == 0x1CA || s == 0x18A || s == 0x146 || s == 0xFE || s == 0x1B4 || s == 0x1AE || (s >= 0x176 && s <= 0x17C) || (s >= 0x183 && s <= 0x188);   // (0xF3 .. 0xF7: Yoshi's capture statuses, wave 28a)
}

// Donkey Kong's cargo hold: SHOULDERED_DONKEY_START / SHOULDERED_DONKEY / SHOULDERED_DONKEY_THROWN (197 .. 199)
bool ult_special_shouldered(s32 s) { return s >= 0xC5 && s <= 0xC7; }

// ref: DK THROW_F_x init: LinkModule::send_event_nodes_throw("shoulder_throw", thrown_f_donkey_x): the fighter on the shoulder goes to SHOULDERED_DONKEY_THROWN, whose lua plays the motion kept in
// STATUS_THROWN_WORK_INT_MOTION_KIND (a 64-bit hash: ult_wk_set_int64). Claim ult.dk.cargo
bool ult_special_shoulder_thrown(World *w, Entity *v, u64 motion)
{
    UltExt *xv = ult_ext(v);
    if (!ult_special_shouldered(xv->status)) return false;
    s32 st = cval("FIGHTER_STATUS_KIND_SHOULDERED_DONKEY_THROWN"), id = cval("FIGHTER_STATUS_THROWN_WORK_INT_MOTION_KIND");
    if (st < 0 || id < 0) return false;
    (void)ult_wk_set_int64(xv, (u32)id, motion);
    ult_change_status(w, v, st);
    return true;
}

// ref: DK SHOULDER_START init: LinkModule::send_event_nodes(LINK_NO_CAPTURE, "shoulder", 0). The fighter held in the grab (CAPTURE_WAIT) goes on to SHOULDERED_DONKEY_START, whose lua (common)
// plays the thrown_f motion, then SHOULDERED_DONKEY with the clatter; the model constraint then carries it (ult_thrown_place). Claim ult.dk.cargo
void ult_special_shoulder(World *w, Entity *holder)
{
    UltExt *x = ult_ext(holder);
    if (x->catch_target < 0 || x->catch_target >= w->nentities) return;
    Entity *v = &w->entities[x->catch_target];
    if (v->game != SM_GAME_ULTIMATE) return;
    s32 st = cval("FIGHTER_STATUS_KIND_SHOULDERED_DONKEY_START");
    if (st < 0) return;
    ult_change_status(w, v, st);
    ult_status_chain(w, v);
    ult_thrown_place(w, v);
}


// A cling (CatchModule::update_pos_cling): the holder's place is the held fighter's, plus (dx behind the holder's facing, dy): Falcon Dive 0.70 and -0.84 (the held Fox of
// sp_captain_dive_hit stays where it was caught, Falcon is at 12 forward and 0.84 down of where the dive met it, at every tick of the cling; fitted, claim ult.catch.cling-place)
static bool cling_offset(const World *w, const Entity *holder, f32 *dx, f32 *dy)
{
    const char *nm = ult_char(w, holder)->base.name;
    if (!strcmp(nm, "captain")) { *dx = 0.70F; *dy = -0.84F; return true; }
    if (!strcmp(nm, "diddy")) { *dx = 4.52F; *dy = 6.91F; return true; }   // (Monkey Flip: Diddy hangs on Fox 4.52 behind and 6.91 up; sp_diddy_s_hit 392 .. 461)
    return false;
}

// ref: CatchModule::update_pos_cling(boma): the holder is put on the fighter it clings to
void ult_special_catch_cling(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 dx, dy;
    if (x->catch_target < 0 || x->catch_target >= w->nentities || !cling_offset(w, e, &dx, &dy)) return;
    const Entity *v = &w->entities[x->catch_target];
    const f32 k = v->game != SM_GAME_ULTIMATE ? xg_unit_ratio(w, v, e) : 1.0F;   // (another game's fighter: its place in our units)
    e->posture.pos.x = v->posture.pos.x * k - (f32)e->posture.facing * dx;
    e->posture.pos.y = v->posture.pos.y * k + dy;
}

// Another game's fighter held by a cling (Falcon Dive, Monkey Flip): the boundary's hold point is where it stands (its own anchor, in our units), so it
// stays where it was caught and the holder hangs on it (ult_special_catch_cling) rather than the two following each other
bool ult_special_cling_point(const World *w, const Entity *g, Vec3 *out)
{
    const UltExt *x = ult_cext(g);
    f32 dx, dy;
    if (!x->xg_catch_vst || x->catch_target < 0 || x->catch_target >= w->nentities || !cling_offset(w, g, &dx, &dy)) return false;
    const Entity *v = &w->entities[x->catch_target];
    if (v->game == SM_GAME_ULTIMATE) return false;
    const GameModule *gm = entity_game(w, v);
    const XgRules *xr = gm ? gm->xg : NULL;
    Vec3 an = xr && xr->hold_anchor ? xr->hold_anchor(w, v) : v3(0.0F, (v->coll.diamond.top + v->coll.diamond.bottom) * 0.5F, 0.0F);
    const f32 k = xg_unit_ratio(w, v, g);
    *out = v3((v->posture.pos.x + an.x) * k, (v->posture.pos.y + an.y) * k, 0.0F);
    return true;
}

// The star an Inhale spat another game's fighter in (ult_special_star_shot): its place at the tick flown, as our own swallowed fighter's (ult_kirby_star,
// Dedede's spit star), the fighter's rot joint on it
bool ult_special_star_point(const World *w, const Entity *g, Vec3 *out)
{
    const UltExt *x = ult_cext(g);
    if (x->xg_catch_vst != 0xEC) return false;
    const f32 *st = x->xg_star, n = (f32)x->xg_star_n, run = n * st[2] - st[3] * n * (n + 1.0F) * 0.5F;
    f32 sn = 0.0F, cs = 1.0F;
    if (st[4] != 0.0F) ult_sincos(st[4] * (ULT_PI / 180.0F), &sn, &cs);
    (void)w;
    *out = v3(st[0] + st[5] * cs * run, st[1] + sn * run, 0.0F);
    return true;
}

// The star's flight: a tick a record, and at its end the fighter falls out of it (the hold lets it go in the air)
static void xg_star_tick(World *w, Entity *h)
{
    UltExt *x = ult_ext(h);
    if (x->xg_catch_vst != 0xEC || x->catch_target < 0 || x->catch_target >= w->nentities) return;
    if (++x->xg_star_n < x->xg_star_life) return;
    Entity *v = &w->entities[x->catch_target];
    x->catch_target = -1;
    x->xg_catch_vst = 0;
    xg_let_go(w, h, v, XREL_DROP);
}

// A special catch holding another game's fighter (ult_xg_holding: the move's own statuses hold it until its throw, a command or its end)
bool ult_special_holding(const World *w, const Entity *g)
{
    const UltExt *x = ult_cext(g);
    return x->catch_target >= 0 && x->catch_target < w->nentities && !entity_peer(&w->entities[x->catch_target], g) && (x->xg_catch_vst || ult_special_dive_thrown(w, g));
}

// Falcon Dive's throw (SPECIAL_HI_THROW 484): the game puts Falcon 1.3096 forward of the fighter he threw, in the throw's first record, and holds that place through the second (the motion's first step
// is not taken; every later step is the clip's): sp_captain_dive_hit 364 .. 365, x -37.3097 from Fox's -36.0 with Falcon facing left; the cling's -0.84 stays. Claim ult.captain.dive-throw-place
bool ult_special_dive_thrown(const World *w, const Entity *holder)
{
    if (!strcmp(ult_char(w, holder)->base.name, "diddy") && ult_cext(holder)->status == cval("FIGHTER_DIDDY_STATUS_KIND_SPECIAL_S_STICK_ATTACK2"))
        return true;   // (Monkey Flip's kick: the fighter he clung to leaves from where it stood, sp_diddy_s_kick 612 at -43.52; claim ult.diddy.cling-attack)
    return !strcmp(ult_char(w, holder)->base.name, "captain") && ult_cext(holder)->status == cval("FIGHTER_CAPTAIN_STATUS_KIND_SPECIAL_HI_THROW");
}

// Falcon's cling (SPECIAL_HI_CLING 483, special_hi_catch): the whole pose stands turned round about his place from the clip's frame 1 (hurtbox 0 at +3.4 from his
// place with him facing left, hitbox 0 1.54 forward; the posture's facing and the motion list's flags say nothing of it). Claim ult.captain.dive-cling-pose
bool ult_special_cling_turned(const World *w, const Entity *holder)
{
    const char *nm = ult_char(w, holder)->base.name;
    const s32 st = ult_cext(holder)->status;
    if (!strcmp(nm, "captain")) return st == cval("FIGHTER_CAPTAIN_STATUS_KIND_SPECIAL_HI_CLING");
    // Diddy's Monkey Flip on the fighter it caught (claim ult.diddy.cling-pose): the stick and its scratches are posed turned round as Falcon's cling (the scratch's box
    // 4.4 in front of his place toward the held fighter in the game, sp_diddy_s_hit 402: -46.10 at a place of -41.70 facing left; behind him, -37.30, placed at the facing)
    if (!strcmp(nm, "diddy"))
        return st == cval("FIGHTER_DIDDY_STATUS_KIND_SPECIAL_S_STICK") || st == cval("FIGHTER_DIDDY_STATUS_KIND_SPECIAL_S_STICK_ATTACK") ||
               st == cval("FIGHTER_DIDDY_STATUS_KIND_SPECIAL_S_STICK_ATTACK2");
    return false;
}

// Another game's fighter in an Inhale (ult_special_catch_foreign): it has no SWALLOWED status of ours to send the arrival event from the mouth
// (ult_special_victim_arrived), so the holder's SWALLOW_WAIT goes on to SWALLOW after the time our own fighter takes to be drawn in from the reach of the
// catch (10 ticks: Mario caught at 14 in front of Kirby, sp_kirby_inhale_hit's pull). Claim ult.xg.inhale-arrival
#define XG_SWALLOW_ARRIVAL 10
static void xg_swallow_arrival(World *w, Entity *h)
{
    UltExt *x = ult_ext(h);
    s32 wait, go, eat;
    if (!x->xg_catch_vst || x->catch_target < 0 || !swallower(w, h, &wait, &go, &eat) || x->status != wait || x->status_frame < XG_SWALLOW_ARRIVAL) return;
    if (go < 0) return;
    ult_change_status(w, h, go);
    h->hit.body.timed = (u8)(SM_HURT_NORMAL + 2);
}

void ult_special_catch_after(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    xg_swallow_arrival(w, e);
    xg_star_tick(w, e);
    ult_master_hold_tick(w, e);   // (Byleth wound in along the whip: ult_ft_master.c)
    ult_gaogaen_whip_after(w, e);   // (Alolan Whip's victim: ATTACH_ROPE -> RETURN once its step is taken, ult_ft_gaogaen_art.inc)
    // Kirby's taunts let the copy ability go (IW_FLAG_COPY goes down with the taunt's first tick, the hat leaves and a star flies up and ahead: sp_kirby_copy_mario_lose 501; the status
    // starts after the collide phase's own hook, so this one looks once the chain has run). Claims ult.kirby.copy-lose, ult.kirby.copy-lose-star
    if (x->status == 471 && x->status_frame < 3 && x->motion >= 0 && !strcmp(ult_char(w, e)->base.name, "kirby")) {
        const UltMotionDef *md = ult_motion_def(w, e, x->motion);
        bool on = false;
        // (every taunt does, not the down one alone: the side and the up taunt let the copy go on their first tick too, the star at 501 in pt_kirby_taunt_s / _hi; the playtest
        // 2026-12-19's "only the down taunt drops the copy")
        if (md && ult_wk_get_flag(x, 0x20000102u, &on) && on) {
            ult_wk_set_flag(x, 0x20000102u, false);
            (void)ult_article_generate(w, e, ULT_KIRBY_ARTICLE_STAR);
        }
    }
    // Flame Choke in the air: the fall (SPECIAL_AIR_S_FALL, entered from the catch status's main) runs its script's wait a frame longer as well (the setting that ends the catch's slow fall is set at
    // motion frame 3, not 2: gravity -1.0, -1.0, -2.0 .. in sp_ganon_choke_air 378 .. 381). Claim ult.ganon.choke-air-fall
    if (x->status_frame == 0 && x->status == cval("FIGHTER_GANON_STATUS_KIND_SPECIAL_AIR_S_FALL") && !strcmp(ult_char(w, e)->base.name, "ganon")) script_late(e);
    // the air Flame Choke's victim let go by its END motion's end: on the floor in that record (sp_ganon_choke_air 389: Fox held 4.5 under it)
    if (x->status_frame == 0 && x->status == UST_DAMAGE_FALL && x->prev_status == cval("FIGHTER_STATUS_KIND_CATCHED_AIR_END_GANON")) ult_env_push_to_floor(w, e, e->posture.pos.y + 8.0F);
    if (x->status_frame > 1 || x->catch_target < 0 || x->catch_target >= w->nentities) return;
    if (strcmp(ult_char(w, e)->base.name, "captain") || x->status != cval("FIGHTER_CAPTAIN_STATUS_KIND_SPECIAL_HI_THROW")) return;
    Entity *v = &w->entities[x->catch_target];
    ult_ext(v)->jostle_ignore = 2;   // (the thrown fighter is not pushed by the body it now overlaps: Fox stays at -36.0 through 365, sp_captain_dive_hit)
    ult_ext(e)->jostle_ignore = 2;
    if (x->status_frame == 0) e->posture.pos.x = v->posture.pos.x + (f32)e->posture.facing * 1.3096F;
    else e->posture.pos.x = e->posture.pos_prev.x, e->posture.pos.y = e->posture.pos_prev.y;   // (the second record holds the first's place)
}

// The holder lets the fighter go: the flag the catch raised comes down (the game's C++ clears it with the link)
static void lower_flag(World *w, Entity *e)
{
    const char *nm = ult_char(w, e)->base.name;
    for (u32 i = 0; i < sizeof kSpecialCatch / sizeof kSpecialCatch[0]; i++) {
        const SpecialCatch *t = &kSpecialCatch[i];
        if (!t->flag || strcmp(nm, t->fighter)) continue;
        s32 fid = cval(t->flag);
        if (fid >= 0) ult_wk_set_flag(ult_ext(e), (u32)fid, false);
    }
}

// ref: sv_battle_object::notify_event_msc_cmd(0x2edc251ef8, object id, status): the holder sends the fighter it holds to a status and lets it go (Flame Choke's SET_FALL flag at frame 39 of the
// slam: DAMAGE_FALL). Claim ult.catch.holder-command
void ult_special_catch_command(World *w, Entity *e, u32 objid, s32 status)
{
    UltExt *x = ult_ext(e);
    u32 idx = objid - 0x50000001u;
    if (idx >= (u32)w->nentities || x->catch_target != (s8)idx) return;
    Entity *v = &w->entities[idx];
    if (v->game != SM_GAME_ULTIMATE) {
        // another game's fighter (ult_special_catch_foreign): let go into its own fall, as the command's DAMAGE_FALL
        x->catch_target = -1;
        x->xg_catch_vst = 0;
        lower_flag(w, e);
        xg_let_go(w, e, v, XREL_DROP);
        return;
    }
    UltExt *xv = ult_ext(v);
    xv->captured = 0;
    xv->captured_by = -1;
    x->catch_target = -1;
    lower_flag(w, e);
    ult_change_status(w, v, status);
    // (a fighter let go inside the floor is put up on it, as a thrown one is: the air Flame Choke's slam holds Fox 4.5 under Final Destination's floor and he stands on it in the record of the
    // release, sp_ganon_choke_air 389; claim ult.ganon.choke-air-release)
    ult_env_push_to_floor(w, v, e->posture.pos.y + 8.0F);
}

// The air Flame Choke's victim in the tick its CATCHED_AIR_END_GANON motion ends: the status's own main lets it go (DAMAGE_FALL) before the model constraint places it, so it stays where the last
// record held it (and the release puts it on the floor, below). Claim ult.ganon.choke-air-release
bool ult_special_air_end_pending(const World *w, const Entity *e)
{
    (void)w;
    const UltExt *x = ult_cext(e);
    return x->motion_ended && x->status == cval("FIGHTER_STATUS_KIND_CATCHED_AIR_END_GANON") && x->prev_status != cval("FIGHTER_STATUS_KIND_CATCHED_GANON");
}

// ref: sv_battle_object::notify_event_msc_cmd(0x31697c2b98 / 0x32e468d950, "catched_ganon", motion) from SPECIAL_AIR_S_FALL / _END init (lua2cpp_ganon fn_7980 / fn_6ef0): Flame Choke in the
// air sends the fighter it holds on from CATCHED_AIR_GANON to CATCHED_AIR_FALL_GANON when the fall begins and to CATCHED_AIR_END_GANON (its motion `catched_air_end_ganon`, kept in
// STATUS_THROWN_WORK_INT_MOTION_KIND) when the holder lands, in the tick of the holder's status change (sp_ganon_choke_air 377, 386). Claim ult.ganon.choke-air-victim
bool ult_special_catch_air(World *w, Entity *holder, bool end, u64 motion)
{
    UltExt *x = ult_ext(holder);
    if (x->catch_target < 0 || x->catch_target >= w->nentities) return false;
    Entity *v = &w->entities[x->catch_target];
    UltExt *xv = ult_ext(v);
    s32 air = cval("FIGHTER_STATUS_KIND_CATCHED_AIR_GANON"), fall = cval("FIGHTER_STATUS_KIND_CATCHED_AIR_FALL_GANON"), fin = cval("FIGHTER_STATUS_KIND_CATCHED_AIR_END_GANON");
    if (v->game != SM_GAME_ULTIMATE && x->xg_catch_vst) {
        // another game's fighter: Dark Dive's throw throws it (the ATK_HIT_ABS of the record launches it); the air Flame Choke's fall and landing keep holding it
        if (end && x->xg_catch_vst == (u16)cval("FIGHTER_STATUS_KIND_CLUNG_GANON")) ult_special_catch_throw(w, holder);
        return true;
    }
    if (air < 0 || fall < 0 || fin < 0 || v->game != SM_GAME_ULTIMATE) return false;
    if (end && xv->status == cval("FIGHTER_STATUS_KIND_CLUNG_GANON")) {
        // the same command from Dark Dive's SPECIAL_HI_THROW init (fn_6ef0("throw", "invalid")) throws the fighter clinging to the throw node: THROWN, and the script's ATK_HIT_ABS of the
        // same record launches it (game_specialhithrow frame 0). Without it the fighter stayed in CLUNG_GANON for good (fuzzer stuck_status 189, PB-FZ-C; claim ult.ganon.dive-throw)
        ult_special_catch_throw(w, holder);
        return true;
    }
    if (end ?(xv->status != air && xv->status != fall) : xv->status != air) return false;   // (the ground catch is already in the END status when its exec sends the same command)
    if (end) {
        s32 id = cval("FIGHTER_STATUS_THROWN_WORK_INT_MOTION_KIND");
        if (id >= 0) {
            (void)ult_wk_set_int64(xv, (u32)id, motion);
        }
    }
    ult_change_status(w, v, end ? fin : fall);
    return true;
}

// Where the held fighter's Rot joint hangs from the holder's `throw` node, in the node's frame (the model constraint's translate offset, which the holder's move sets; the game's
// table for it is not read, the numbers are fitted to the recordings). Flame Choke: the node's z axis, -1.0 (the held Fox's hurtboxes sit 0.96 = 1.0 x Ganondorf's scale from the node's
// z axis at every tick of sp_ganon_choke 349 .. 386). Claim ult.catch.hold-offset
void ult_special_hold_offset(const World *w, const Entity *holder, s32 victim_status, f32 out[3])
{
    const char *nm = ult_char(w, holder)->base.name;
    out[0] = out[1] = out[2] = 0.0F;
    if (!strcmp(nm, "ganon") && victim_status >= 0xBE && victim_status <= 0xC2) {
        out[2] = -1.0F;
        // the air catch (CATCHED_AIR_GANON sets the offset, FALL / END keep it): the victim's param_motion ganon_special_air_s_offset_x / _y as (0, y, x) in the node's frame (lua2cpp_common
        // sub_uniq_process_CatchedAirGanon_init); claim ult.ganon.choke-air-victim
        s32 hs = ult_cext(holder)->status;
        if ((hs == 483 || hs == 484 || hs == 485) && holder->game == SM_GAME_ULTIMATE && ult_cext(holder)->catch_target >= 0 && ult_cext(holder)->catch_target < w->nentities) {
            const Entity *v = &w->entities[ult_cext(holder)->catch_target];
            if (v->game == SM_GAME_ULTIMATE) {   // (another game's victim has no param_motion of Ultimate's: the offset stays)
                out[1] = ult_pm(w, v, "ganon_special_air_s_offset_y");
                out[2] = ult_pm(w, v, "ganon_special_air_s_offset_x");
            }
        }
    }
    // Incineroar's Alolan Whip (CATCHED 374 .. ATTACH_ROPE 376 hang from the `throw` node, whose axes are the world's z, y, x): Fox's Rot joint 4.011 below the node, 1.045 along its z (the world's x)
    // and 0.1 on its x (the world's depth); fitted on sp_gaogaen_side_hit 366 .. 386, the relative place is the same on every tick. Claim ult.gaogaen.whip-flow
    // FAILURE 380 hangs from the same node with its own offset (solved from sp_gaogaen_whip_rope 416: the held pose of its first record, claim ult.gaogaen.rope-failure)
    if (!strcmp(nm, "gaogaen") && victim_status == 0x17C) { out[0] = 0.0F; out[1] = 0.0F; out[2] = 0.0F; }   // (the Rot joint sits ON the node: wave 38h, ult.gaogaen.failure-place)
    if (!strcmp(nm, "gaogaen") && victim_status >= 0x176 && victim_status <= 0x17B) { out[0] = -0.1F; out[1] = -4.0108F; out[2] = -1.0448F; }
    // the Shoulder (379) and the Lariat (378) hold the fighter on the node nearly at the node itself: solved from the pose of sp_gaogaen_whip_la 422 .. 425 (0.0994 deep) and sp_gaogaen_whip_ld 419 .. 445
    // (claim ult.gaogaen.follow-hang)
    if (!strcmp(nm, "gaogaen") && victim_status == 0x17B) { out[0] = 0.0F; out[1] = 0.0F; out[2] = 0.0994F; }
    if (!strcmp(nm, "gaogaen") && victim_status == 0x17A) { out[0] = out[1] = out[2] = 0.0F; }   // (the Lariat clip (gaogaen_special_s_damage) animates the Rot joint: the animated form on the node itself fits to 1e-5 over 419 .. 448 of sp_gaogaen_whip_ld; the offset (3.33, 1.56, -3.17) of 37b only stood in for the missing clip, claim ult.gaogaen.follow-hang)
    // Dedede's spit (SWALLOWED_THROWN_STAR / SWALLOWED_THROWN follow his `throw` node): the offset is a vector of length 0.96 in the node's frame, the mean of the per-tick projections of the
    // error over 404 .. 418 of sp_dedede_inhale_hit (x -0.35 .. 0.08, y -0.52 .. -0.62, z -0.63 .. -0.74; fitted). Claim ult.dedede.swallow-offset
    if (!strcmp(nm, "dedede") && (victim_status == 0xE9 || victim_status == 0xEA)) { out[0] = -0.116F; out[1] = -0.607F; out[2] = -0.722F; }
}

// ref: sv_battle_object::notify_event_msc_cmd(0x31dbed6513, joint, motion): the held fighter is thrown (its Thrown status, the motion the holder names, "invalid" for none); the hit
// (hit_absolute_joint) follows in the same tick. Claim ult.catch.holder-throw
void ult_special_catch_throw(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->catch_target < 0 || x->catch_target >= w->nentities) return;
    Entity *v = &w->entities[x->catch_target];
    if (v->game != SM_GAME_ULTIMATE && x->xg_catch_vst) {
        // another game's fighter: thrown, so the move's ATK_HIT_ABS (this tick's or a later one) launches it (throw_hit_body)
        x->xg_catch_vst = 0;
        lower_flag(w, e);
        return;
    }
    if (v->game != SM_GAME_ULTIMATE || !ult_special_victim(ult_ext(v)->status)) return;
    ult_change_status(w, v, UST_THROWN);
    (void)ult_rod_thrown_place(w, v);   // (Isabelle's rod: the swing's first place at once, her throw reads the speed from it, ult_ft_shizue_art_rod_hook.inc)
    lower_flag(w, e);
}

// ref: Diddy's SPECIAL_S_STICK_ATTACK main: LinkModule::send_event_nodes_struct with a LinkEventThrow on LINK_NO_CAPTURE. Its kind "cling_attack_diddy" (0x122e8725f7, the first record)
// puts the fighter he clings to in CLUNG_DAMAGE_DIDDY with the event's motion (clung_damage_diddy), and "cling_throw_diddy" (0x11fbde37d3, motion "invalid", the record the attack's motion
// ends) throws it: the kick of SPECIAL_S_STICK_ATTACK2 hits it the same tick (sp_diddy_s_kick 581 and 612: Fox CLUNG_DAMAGE_DIDDY 581 .. 611, DAMAGE_AIR at 612). Claim ult.diddy.cling-attack
void ult_diddy_cling_event(World *w, Entity *e, u64 kind, u64 motion)
{
    if (kind != 0x122e8725f7ull && kind != 0x11fbde37d3ull) return;
    UltExt *x = ult_ext(e);
    if (x->catch_target < 0 || x->catch_target >= w->nentities) return;
    Entity *v = &w->entities[x->catch_target];
    s32 clung = cval("FIGHTER_STATUS_KIND_CLUNG_DIDDY"), dmg = cval("FIGHTER_STATUS_KIND_CLUNG_DAMAGE_DIDDY");
    if (v->game != SM_GAME_ULTIMATE) {
        // another game's fighter: the kick's "cling_throw_diddy" throws it, so the kick's ATK_HIT_ABS of this tick launches it (throw_hit_body); the scratches
        // before are the holder's hits on a held fighter (damage only, as pummels)
        if (kind == 0x11fbde37d3ull) x->xg_catch_vst = 0;
        return;
    }
    if (ult_ext(v)->status != clung && ult_ext(v)->status != dmg) return;
    if (kind == 0x11fbde37d3ull) {
        // (CLUNG_THROWN_BLANK_DIDDY: the kick's hit follows in this tick and finds the fighter where it stood, on the floor: the Sakurai angle is the ground's, 22.7 degrees in
        // sp_diddy_s_kick 612 where the air's 38 would be)
        const u8 sit = v->situation;
        s32 th = cval("FIGHTER_STATUS_KIND_CLUNG_THROWN_BLANK_DIDDY");   // (the record after shows it as the previous status: 410, sp_diddy_s_kick 612)
        if (th >= 0 && ult_lua_has(w, v, th)) ult_change_status(w, v, th);
        else ult_special_catch_throw(w, e);
        v->situation = sit;
        return;
    }
    if (dmg < 0 || !ult_lua_has(w, v, dmg)) return;
    ult_change_status(w, v, dmg);
    if (motion && motion != 0x7fb997a80ull && ult_ext(v)->motion != motion) ult_change_motion(w, v, motion, 0.0F, 1.0F);
}

// ref: LinkEventStarShot (Kirby's spit and swallow, kirby SPECIAL_N_DRINK main): the fighter he holds is shot out as a star (the common lua of SWALLOWED_THROWN_STAR runs its flight); the
// throw's hit has already been dealt or follows in this tick (hit_absolute_joint). Claim ult.kirby.star-spit
static void star_place(World *w, Entity *e, Vec2 sp, bool ground);
// Dedede's spit star (one recording, sp_dedede_inhale_hit 618 .. 653, Fox at 0 percent before the hit): it leaves 10.0 ahead of him at 3.15 a tick, braking thrown_star_brake_x (0.05) a tick, and
// the swallowed fighter drops out of it 30 ticks on (FALL, 8.0 up). The speed's dependence on the percents (Kirby's spit has one) and the star article are not known. Claim ult.dedede.spit-star
#define DEDEDE_STAR_OFF_X 10.0F
#define DEDEDE_STAR_DY 0.0122F
#define DEDEDE_STAR_SPD 3.15F
#define DEDEDE_STAR_LIFE 30
void ult_special_star_shot(World *w, Entity *kirby)
{
    UltExt *x = ult_ext(kirby);
    if (x->catch_target < 0 || x->catch_target >= w->nentities) return;
    Entity *v = &w->entities[x->catch_target];
    if (v->game != SM_GAME_ULTIMATE && x->xg_catch_vst) {
        // another game's fighter: it rides the star as our own fighter does (the hold carries it along the star's path, out of sight, and lets it fall at
        // the star's end: ult_special_star_point, xg_star_tick); the throw's ATK_HIT_ABS only deals its damage (throw_hit_body). Claim ult.xg.inhale-star
        const bool ded = !strcmp(ult_char(w, kirby)->base.name, "dedede"), copy = !ded && x->status == 497;
        const f32 lr = (f32)kirby->posture.facing;
        f32 *st = x->xg_star;
        if (ded) {
            st[0] = kirby->posture.pos.x + lr * DEDEDE_STAR_OFF_X, st[1] = kirby->posture.pos.y + DEDEDE_STAR_DY, st[2] = DEDEDE_STAR_SPD;
            st[3] = ult_vl(w, kirby, "param_starmissile", "thrown_star_brake_x"), st[4] = 0.0F, st[5] = lr;
            x->xg_star_life = DEDEDE_STAR_LIFE;
        } else if (copy) {
            st[0] = kirby->posture.pos.x + lr * ult_vl(w, kirby, "param_special_n", "special_n_drink_offset_x");
            st[1] = kirby->posture.pos.y + ult_vl(w, kirby, "param_special_n", "special_n_spit_offset_y");
            st[2] = ult_vl(w, kirby, "param_starmissile", "thrown_copy_star_spd");
            st[3] = ult_vl(w, kirby, "param_starmissile", "thrown_copy_star_brake_x");
            st[4] = ult_vl(w, kirby, "param_starmissile", "thrown_copy_angle");
            st[5] = -lr;   // (backwards, up at the copy angle: claim ult.kirby.star-flight)
            x->xg_star_life = 10;
        } else {
            const f32 pct = v->fighter.percent;
            st[0] = kirby->posture.pos.x + lr * ult_vl(w, kirby, "param_special_n", "special_n_spit_offset_x");
            st[1] = kirby->posture.pos.y + ult_vl(w, kirby, "param_special_n", "special_n_spit_offset_y");
            st[2] = ult_vl(w, kirby, "param_starmissile", "thrown_star_spd_x") + ult_vl(w, kirby, "param_starmissile", "thrown_star_spd_x_target_damage") * pct -
                    ult_vl(w, kirby, "param_starmissile", "thrown_star_spd_x_my_damage") * kirby->fighter.percent;
            st[3] = ult_vl(w, kirby, "param_starmissile", "thrown_star_brake_x"), st[4] = 0.0F, st[5] = lr;
            f32 life = ult_vl(w, kirby, "param_starmissile", "thrown_star_life") + ult_vl(w, kirby, "param_starmissile", "thrown_star_life_target_damage") * pct;
            x->xg_star_life = (s16)(life < 60.0F ? life : 60.0F);
        }
        x->xg_star_n = 0;
        x->xg_catch_vst = 0xEC;   // (SWALLOWED_THROWN_STAR: the star carries it)
        return;
    }
    if (v->game != SM_GAME_ULTIMATE || !ult_special_victim(ult_ext(v)->status)) return;
    s32 st = cval("FIGHTER_STATUS_KIND_SWALLOWED_THROWN_STAR");
    // (the swallow's star, SPECIAL_N_DRINK 497, is the copy star: STATUS_SWALLOWED_FLAG_THROWN_COPY 0x2100000C, which the thrown star's init reads for its life; the spit's, 498, is the plain one)
    if (x->status == 497) ult_wk_set_flag(ult_ext(v), 0x2100000Cu, true);
    // (STATUS_SWALLOWED_WORK_INT_PARENT 0x11000007: the swallower's object id, which the star's init asks sv_battle_object::module_accessor for to read his param_starmissile)
    ult_wk_set_int(ult_ext(v), 0x11000007u, (s32)LUA_OBJID(entity_index(w, kirby)));
    // The star's start place and speed, kept in the swallowed fighter's throw_joint (a holder's field, unused by a fighter that is held): x, y and the speed (claim ult.kirby.star-plain: the
    // plain spit flies at thrown_star_spd_x + thrown_star_spd_x_target_damage x the victim's percent - thrown_star_spd_x_my_damage x Kirby's, read before the throw's damage,
    // sp_kirby_spit_pct / _pct2 / _pct3: 3.28, 2.56, 2.96; the copy star at thrown_copy_star_spd)
    {
        bool copy = x->status == 497;
        f32 lr = (f32)kirby->posture.facing;
        Vec3 *o = &ult_ext(v)->throw_joint;
        o->x = kirby->posture.pos.x + (copy ? lr * ult_vl(w, kirby, "param_special_n", "special_n_drink_offset_x") : lr * ult_vl(w, kirby, "param_special_n", "special_n_spit_offset_x"));
        o->y = kirby->posture.pos.y + ult_vl(w, kirby, "param_special_n", "special_n_spit_offset_y");
        o->z = copy ? ult_vl(w, kirby, "param_starmissile", "thrown_copy_star_spd")
                    : ult_vl(w, kirby, "param_starmissile", "thrown_star_spd_x") + ult_vl(w, kirby, "param_starmissile", "thrown_star_spd_x_target_damage") * v->fighter.percent -
                          ult_vl(w, kirby, "param_starmissile", "thrown_star_spd_x_my_damage") * kirby->fighter.percent;
    }
    if (st >= 0 && !strcmp(ult_char(w, kirby)->base.name, "dedede")) {
        // Dedede's spit (SPECIAL_N_SPIT 498): the same star, flat along the floor ahead of him. Claim ult.dedede.spit-star
        ult_change_status(w, v, st);
        Vec3 *o = &ult_ext(v)->throw_joint;
        const f32 lr = (f32)kirby->posture.facing;
        o->x = kirby->posture.pos.x + lr * DEDEDE_STAR_OFF_X;
        o->y = kirby->posture.pos.y;
        o->z = DEDEDE_STAR_SPD;
        v->posture.pos.x = o->x;
        v->posture.pos.y = o->y + DEDEDE_STAR_DY;
        return;
    }
    if (st >= 0) {
        ult_change_status(w, v, st);
        Vec2 sp, sv;
        f32 z0 = v->posture.pos.z;
        if (ult_kirby_star(w, v, 0, &sp, &sv)) {   // (the star's first record already shows it on the star, its depth from the next)
            star_place(w, v, sp, false);
            v->posture.pos.z = z0;
            (void)ult_article_generate(w, kirby, ULT_KIRBY_ARTICLE_STAR);   // (and the star article under it, wave 27d)
        }
    }
}

// The statuses whose victim is held by the model constraint (Rot joint on the holder's node): not the clings (CLUNG_GANON 189, CLUNG_CAPTAIN 195), where the holder rides the victim
bool ult_special_constrained(s32 s)
{
    return ult_special_victim(s) && s != 0xBD && s != 0xC3 && !(s >= 0xF0 && s <= 0xF7) && !(s >= 0xE6 && s <= 0xE8) && s != 0xEB && s != 0x18A && s != 0x146 && s != 0xFE && s != 0x1B4 && s != 0x1AE && s != 0x177 && s != 0x179;   // (Alolan Whip's victim flies by its own energies in THROWN / RETURN, 375 / 377: claim ult.gaogaen.rope-flow)   // (0xF3 .. 0xF7: Yoshi's captures follow the tongue by their own stop energy, wave 28a)   // (the SWALLOWED family places itself: its lua sets the position from the mouth joint, ult.dedede.swallow)
}

// A holder status the catch put the fighter in (in the grab phase, after the tick's motion update) starts its script on the next tick's update: the script's clock is a frame behind the
// motion's (Falcon Dive's cling: the ATTACK of frame(2) is in the record of motion frame 2, not 1, sp_captain_dive_hit 342; Monkey Flip's scratch likewise, sp_diddy_s_hit 402). Claim ult.catch.script-late
static void script_late(Entity *e)
{
    if (e->scripts[0].script && e->scripts[0].timer > 0.0F && e->scripts[0].timer < 1.0e8F) e->scripts[0].timer += 1.0F;   // (a wait the script is in: one update later)
}


// The two Inhales (Dedede's and Kirby's) share the SWALLOWED family; their holder statuses differ only in the prefix of the lua_const names. Claim ult.kirby.inhale-catch
static bool swallower(const World *w, const Entity *h, s32 *wait, s32 *go, s32 *eat)
{
    const char *nm = ult_char(w, h)->base.name;
    bool ded = !strcmp(nm, "dedede");
    if (!ded && strcmp(nm, "kirby")) return false;
    *wait = cval(ded ? "FIGHTER_DEDEDE_STATUS_KIND_SPECIAL_N_SWALLOW_WAIT" : "FIGHTER_KIRBY_STATUS_KIND_SPECIAL_N_SWALLOW_WAIT");
    *go = cval(ded ? "FIGHTER_DEDEDE_STATUS_KIND_SPECIAL_N_SWALLOW" : "FIGHTER_KIRBY_STATUS_KIND_SPECIAL_N_SWALLOW");
    *eat = cval(ded ? "FIGHTER_DEDEDE_STATUS_KIND_SPECIAL_N_EAT_WAIT" : "FIGHTER_KIRBY_STATUS_KIND_SPECIAL_N_EAT_WAIT");
    return true;
}

// The Inhale's spit keeps its two fighters intangible (body timed 2) through the swallowed fighter's SWALLOWED_THROWN_STAR / SWALLOWED_THROWN and Dedede's SPECIAL_N_SWALLOW
// (sp_dedede_inhale_hit 404 .. 418 / 440: HitModule::set_xlu_global in the thrown status's init). Claim ult.dedede.swallow-xlu
bool ult_swallow_xlu(World *w, const Entity *e)
{
    const UltExt *x = ult_cext(e);
    if (x->status == 0xE9 || x->status == 0xEA) return true;
    if (x->status == 0xEC && x->captured_by >= 0 && x->captured_by < w->nentities && !strcmp(ult_char(w, &w->entities[x->captured_by])->base.name, "kirby")) return true;   // (the thrown star's init: HitModule::set_xlu_global; sp_kirby_copy_mario 434 .. 442)
    s32 wait, go, eat;
    return x->catch_target >= 0 && swallower(w, e, &wait, &go, &eat) && x->status == go;
}

// ref: LinkModule::send_event_parents_struct (the swallowed fighter's arrival event, FighterStatusUniqProcessSwallowed_exec_fix_pos): Dedede's SPECIAL_N_SWALLOW_WAIT (C++ status code that waits
// for it) goes on to SPECIAL_N_SWALLOW (sp_dedede_inhale_hit 403 -> 404). Claim ult.dedede.swallow-arrival
void ult_special_victim_arrived(World *w, Entity *v)
{
    UltExt *xv = ult_ext(v);
    if (xv->captured_by < 0 || xv->captured_by >= w->nentities) return;
    Entity *h = &w->entities[xv->captured_by];
    s32 wait, go, eat;
    if (!strcmp(ult_char(w, h)->base.name, "reflet")) {   // ref: status_end_CatchedReflet's event to its parents (LINK_NO_CAPTURE, 0xa9f8b8592): Robin's drain ends in SPECIAL_LW_END in the record the hop begins (sp_reflet_nosf_hit 437)
        s32 cap = cval("FIGHTER_REFLET_STATUS_KIND_SPECIAL_LW_CAPTURE"), end = cval("FIGHTER_REFLET_STATUS_KIND_SPECIAL_LW_END");
        if (cap >= 0 && end >= 0 && ult_ext(h)->status == cap) {
            ult_ext(h)->catch_target = -1;
            xv->captured = 0;   // (the drained fighter's status has ended: it is free, not held for good; claim ult.catch.hold-release-net)
            xv->captured_by = -1;
            ult_change_status(w, h, end);
        }
        return;
    }
    if (!strcmp(ult_char(w, h)->base.name, "wario")) {   // ref: status_BittenWario's exec, the clatter run out: its event to its parents (LINK_NO_CAPTURE, 0xae48d4204) ends Chomp's hold, SPECIAL_N_BITE -> BITE_END
        // (sp_wario_w55c_chomp_air: Fox 238 -> 239 and Wario 484 -> 485 at 471). Without it the bite held for good (fuzzer softlock 484, PB-FZ-C; claim ult.wario.bite-release)
        s32 bite = cval("FIGHTER_WARIO_STATUS_KIND_SPECIAL_N_BITE"), end = cval("FIGHTER_WARIO_STATUS_KIND_SPECIAL_N_BITE_END");
        s32 vend = cval("FIGHTER_STATUS_KIND_BITTEN_WARIO_END");
        if (bite >= 0 && end >= 0 && ult_ext(h)->status == bite) {
            ult_change_status(w, h, end);
            if (vend >= 0) ult_change_status(w, v, vend);   // (the victim's BITTEN_WARIO_END in the same record)
        }
        return;
    }
    if (!swallower(w, h, &wait, &go, &eat)) return;
    if (wait >= 0 && go >= 0 && ult_ext(h)->status == wait) {
        ult_change_status(w, h, go);
        h->hit.body.timed = (u8)(SM_HURT_NORMAL + 2);   // (the swallow's holder is intangible through the spit, body state intangible and timed 2)
    }
}

// A buried fighter (BURY 200, BURY_WAIT 201) stands sunk by GroundModule::set_offset_y's offset (the status's work float FIGHTER_STATUS_BURY_WORK_FLOAT_OFFSET_Y): the ground correction put it on
// the floor, the offset takes it down (claim ult.dk.headbutt-bury)
void ult_bury_offset(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 off;
    (void)w;
    if ((x->status == 200 || x->status == 201) && ult_wk_get_float(x, 0x1000008u, &off)) {
        e->posture.pos.y -= off;
        x->elec_reaction = off;   // (kept in the electric stop's float, unused while buried, for the jump out)
    }
}

// The jump out of the ground (BURY_WAIT -> BURY_JUMP, in the tick the status's main asks for it): the fighter is back on the floor, GroundModule::set_offset_y(0)
void ult_bury_exit(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    (void)w;
    if (x->status == 202 && x->elec_reaction != 0.0F) {
        e->posture.pos.y += x->elec_reaction;
        x->elec_reaction = 0.0F;
    }
}

// Kirby's star: the fighter he spat flies in the star article (SWALLOWED_THROWN_STAR 236, constrained to its top node). The star leaves 7 over his place (special_n_spit_offset_y) at
// thrown_copy_star_spd along thrown_copy_angle, away from his facing, braking thrown_copy_star_brake_x a tick (sp_kirby_copy_mario 433 .. 443: speeds 3.4, 3.23 .. along 62 degrees, the star at
// 7.0103, 9.862 .. over the floor). Its place and speed at the status's tick n (+ dn): true for a victim in the thrown star of Kirby's. The article itself is not modelled.
// Claim ult.kirby.star-flight
bool ult_kirby_star(const World *w, const Entity *v, s32 dn, Vec2 *pos, Vec2 *vel)
{
    const UltExt *x = ult_cext(v);
    // (the status's exit asks for the star's place and speed once the status variable has moved on: the last tick's n is kept in the electric float, which a swallowed fighter does not use)
    // (1000 + n for the swallow's copy star, 2000 + n for the plain spit's)
    bool in_star = x->status == 0xEC, after = !in_star && x->elec_reaction >= 1000.0F;
    if ((!in_star && !after) || x->captured_by < 0 || x->captured_by >= w->nentities) return false;
    const Entity *kb = &w->entities[x->captured_by];
    if (strcmp(ult_char(w, kb)->base.name, "kirby")) return false;
    bool copy = false;
    if (in_star) (void)ult_wk_get_flag(x, 0x2100000Cu, &copy);   // (STATUS_SWALLOWED_FLAG_THROWN_COPY: the swallow's star, set by the shot)
    else copy = x->elec_reaction < 2000.0F;
    f32 spd = x->throw_joint.z, br, sn = 0.0F, cs = 1.0F, lr, x0 = x->throw_joint.x;   // (the start place and speed the shot kept)
    if (copy) {
        br = ult_vl(w, kb, "param_starmissile", "thrown_copy_star_brake_x");
        ult_sincos(ult_vl(w, kb, "param_starmissile", "thrown_copy_angle") * (ULT_PI / 180.0F), &sn, &cs);
        lr = (f32)-kb->posture.facing;   // (backwards, up at 62 degrees)
    } else {
        // the plain spit (claim ult.kirby.star-plain; sp_kirby_inhale_spit 458 .. 482): flat, ahead of him, from special_n_spit_offset_x
        br = ult_vl(w, kb, "param_starmissile", "thrown_star_brake_x");
        lr = (f32)kb->posture.facing;
    }
    f32 n = in_star ? (f32)(x->status_frame + dn) : x->elec_reaction - (copy ? 1000.0F : 2000.0F) + 1.0F + (f32)dn, run = n * spd - br * n * (n + 1.0F) * 0.5F, sp = spd - br * n;
    pos->x = x0 + lr * cs * run;
    pos->y = x->throw_joint.y + sn * run;
    vel->x = lr * cs * sp;
    vel->y = sn * sp;
    return true;
}

// The swallowed fighter in the star: its rot node rides the star's top node, so its origin hangs the rot joint's height under the star (6.234 for Mario, 7.988 for Fox, 13.40 for Samus:
// sp_kirby_copy_* 435; the node's side offset is the model's depth, Fox -0.3047)
static void star_place(World *w, Entity *e, Vec2 sp, bool ground)
{
    Vec3 rj;
    e->posture.pos.x = sp.x;
    f32 dy = ult_joint_world(w, e, ult_h40("rot"), &rj) ? rj.y - e->posture.pos.y : 6.23395F;
    e->posture.pos.y = sp.y - dy;
    if (ult_joint_world(w, e, ult_h40("rot"), &rj)) e->posture.pos.z = -(rj.x - sp.x) * (f32)e->posture.facing;
    // a star flying along the floor has its fighter's place under the floor line: the game shows it grounded (ground flag, situation 0, the jumps back); claim ult.kirby.star-plain
    // until its place is 2 past the stage's end (sp_kirby_spit_pct 477 .. 478: the flag drops between x -80.53 and -82.81, sp_kirby_spit_pct3 480 .. 481: between -80.18 and -81.99)
    if (ground) {
        bool on = false;
        for (s32 k = -1; k <= 1 && !on; k++) {
            f32 fd = 0.0F;
            s32 ln = env_floor_below(w, (Vec2){ e->posture.pos.x + 2.0F * (f32)k, e->posture.pos.y + 1.0F }, &fd);
            on = ln >= 0 && e->posture.pos.y + 1.0F + fd + 0.0103F >= e->posture.pos.y;
        }
        ult_set_situation(w, e, on ? SM_GROUND : SM_AIR);
    }
}

// The statuses no hold has (claim ult.catch.hold-release-net): a fighter's own actions (the common statuses below CATCH_CUT), a fall or a lying down (DAMAGE_FALL .. 0x5F), a KO;
// for a held fighter its own specials too (a holder's specials are its holds)
static bool hold_free_status(s32 s, bool victim)
{
    return s < UST_CATCH_CUT || (s >= UST_DAMAGE_FALL && s <= 0x5F) || s == UST_DEAD || s == UST_REBIRTH || s == UST_STANDBY || (victim && s >= UST_SPECIAL_N);
}

// The Mii Brawler's Counter Throw: after the counter's hit (SPECIAL_LW3_CATCH, 0x201) game_speciallw3catch's SEARCH (frames 4 .. 6: a sphere of 8.5, 5 up and 7.5 .. 9 ahead on the
// top node) finds the attacker, which the game's C++ then catches as COUNTER_THROWN, the Brawler going on to SPECIAL_LW3_THROW (0x202). The search is a sphere test of the other
// fighters' centres (8 up) against the box's radius and a body's 5 (claim ult.mii.counters)
static void mii_counter_search(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status != 0x201 || x->frame < 4.0F || x->frame > 6.0F || x->catch_target >= 0 || sm_mii_class(ult_char(w, e)->base.name) != SM_MII_BRAWLER) return;
    const f32 sc = ult_fp(w, e, "scale");
    const f32 cx = e->posture.pos.x + (f32)e->posture.facing * 8.25F * sc, cy = e->posture.pos.y + 5.0F * sc, r = (8.5F + 5.0F) * sc;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *v = &w->entities[i];
        if (v == e || v->kind != SM_KIND_FIGHTER || v->game != SM_GAME_ULTIMATE || v->link.freed) continue;
        const f32 dx = v->posture.pos.x - cx, dy = v->posture.pos.y + 8.0F - cy;
        if (dx * dx + dy * dy <= r * r && ult_special_catch(w, e, i, 0x183u)) return;
    }
}

// The held fighter's clatter (ControlModule::start_clatter's time) counts down a tick at a time; at 0 a cling lets go: the victim's CAPTURE_CUT, the holder's CATCH_CUT (Monkey Flip's
// 70 = common diddy_clung_frame ticks, sp_diddy_s_hit 392 .. 462). Claim ult.catch.clatter-cut
void ult_special_catch_tick(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    mii_counter_search(w, e);
    // Kirby's down taunt drops the copy ability (the star leaves him, an item the sim does not make; sp_kirby_copy_mario_lose 501): IW_FLAG_COPY goes down with the taunt's first tick. Claim ult.kirby.copy-lose
    if (x->status == 0xEC && x->captured_by >= 0 && x->captured_by < w->nentities && !strcmp(ult_char(w, &w->entities[x->captured_by])->base.name, "dedede")) {
        Entity *g = &w->entities[x->captured_by];
        const f32 n = (f32)x->status_frame, br = ult_vl(w, g, "param_starmissile", "thrown_star_brake_x");
        e->posture.pos.x = x->throw_joint.x + (f32)g->posture.facing * (n * x->throw_joint.z - br * n * (n + 1.0F) * 0.5F);
        if (x->status_frame >= DEDEDE_STAR_LIFE) {   // (the star's life over: the swallowed fighter falls out of it, 8.01 up where the star flew along the floor)
            x->captured = 0;
            x->captured_by = -1;
            ult_ext(g)->catch_target = -1;
            e->posture.pos.y += 8.0F;
            ult_change_status(w, e, UST_FALL);
        }
    }
    {
        Vec2 sp, sv;
        if (x->status == 0xEC && ult_kirby_star(w, e, 0, &sp, &sv)) {
            star_place(w, e, sp, true);
            bool copy = false;
            (void)ult_wk_get_flag(x, 0x2100000Cu, &copy);
            x->elec_reaction = (copy ? 1000.0F : 2000.0F) + (f32)x->status_frame;
        } else if (x->elec_reaction >= 1000.0F) {
            x->elec_reaction = 0.0F;
            // the star's end lets the fighter go: the hold (captured, Kirby's catch target) was kept through the status's exit for the star's place, and nothing else cut it,
            // so the fighter stayed out of everyone's reach but Kirby's and out of his next Inhale for the rest of the match (playtest 2026-12-05). Claim ult.kirby.star-release
            if (!ult_special_victim(x->status) && x->captured_by >= 0 && x->captured_by < w->nentities && !strcmp(ult_char(w, &w->entities[x->captured_by])->base.name, "kirby")) {
                UltExt *xk = ult_ext(&w->entities[x->captured_by]);
                if (xk->catch_target == (s8)entity_index(w, e)) xk->catch_target = -1;
                x->captured = 0;
                x->captured_by = -1;
            }
        }
    }
    // The Mii Brawler's Suplex victims (COUNTER_THROWN .. SUPLEX_AIR_LANDING, 0x183 .. 0x188) wait for a throw the game's C++ makes, which the sim lacks: once the Brawler is out of the
    // move (a status no hold has) the victim falls out of it instead of staying in it for good (claim ult.mii.suplex-catch)
    if (x->status >= 0x183 && x->status <= 0x188 && x->status_frame >= 1) {
        UltExt *xg = x->captured_by >= 0 && x->captured_by < w->nentities ? ult_ext(&w->entities[x->captured_by]) : NULL;
        if (!xg || hold_free_status(xg->status, false)) {
            if (xg && xg->catch_target == (s8)entity_index(w, e)) xg->catch_target = -1;
            x->captured = 0;
            x->captured_by = -1;
            ult_set_situation(w, e, SM_AIR);
            ult_change_status(w, e, UST_FALL);
        }
    }
    if ((x->captured || x->captured_by >= 0) && x->status_frame >= 1 && hold_free_status(x->status, true)) {
        // A held fighter in a status no hold has (its own actions, a fall or a lying down, a KO, its own specials) a tick after it entered it, its holder no longer holding it (its catch
        // target moved on, or itself in such a status): the hold is over. Every release path lets go where the game does (the star's end above, the mouthful's cut below, the launching
        // throws, ult_damage.c); this catches the ones not modelled, which otherwise kept the fighter out of everyone's reach but its holder's, and out of every catch, for the rest of
        // the match, through its KO and respawn too (playtest 2026-12-05; Robin's Nosferatu and the air Flame Choke left it so: PB-U-KIRBY's capture survey). While the holder still
        // holds (the air Flame Choke's landing, Ganondorf in 485 to 426 with Fox lying under him) the link stands: the game keeps the two out of each other's jostle until then
        // (sp_ganon_choke_air 427). Claim ult.catch.hold-release-net
        const s8 me = (s8)entity_index(w, e);
        UltExt *xg = x->captured_by >= 0 && x->captured_by < w->nentities ? ult_ext(&w->entities[x->captured_by]) : NULL;
        if (!xg || xg->catch_target != me || hold_free_status(xg->status, false)) {
            if (xg && xg->catch_target == me) xg->catch_target = -1;
            x->captured = 0;
            x->captured_by = -1;
        }
    }
    if (x->status == UST_CAPTURE_CUT && x->captured_by >= 0 && x->captured_by < w->nentities) {
        // The mouthful runs out (SWALLOWED_CAPTURE's own main goes to CAPTURE_CUT, 206 ticks after the catch at 0 %): the holder's EAT_WAIT lets go in the record the cut shows, CATCH_CUT at
        // its 1.9 of slide, the fighter dropped at its feet out of the mouth in the air, sliding 0.5842 x capture_cut_ground_speed away until it lands (sp_kirby_inhale_hit 588 .. 589:
        // Kirby 62 at (-20.71, 0.01), Fox 68 at (-20.78, 0.01) with -1.11, on the floor from the record after). Without it the hold was never cut: the fighter fell through the
        // stage from the mouth's place and stayed held, out of everyone's reach, for the rest of the match. Claim ult.kirby.eat-timeout
        Entity *h = &w->entities[x->captured_by];
        s32 wait, go, eat;
        if (swallower(w, h, &wait, &go, &eat) && (ult_cext(h)->status == wait || ult_cext(h)->status == go || ult_cext(h)->status == eat)) {
            UltExt *xh = ult_ext(h);
            const f32 dir = (f32)h->posture.facing;   // (out of the mouth, ahead of the holder: the sim's mouth place stands on the other side, ult.kirby.mouth-place)
            Vec3 tj;
            if (ult_joint_world(w, h, ult_h40("throw"), &tj)) e->posture.pos.x = tj.x;   // (the game's place follows the holder's throw node from the swallow: -20.78 for Kirby's at -20.71)
            x->captured = 0;
            x->captured_by = -1;
            xh->catch_target = -1;
            ult_change_status(w, h, UST_CATCH_CUT);
            ult_change_kinetic(w, h, 50);   // (the holder slides back on the capture cut's stop energy, 1.9 braking 0.232: Kirby's at 588 .. 600; a grab's CATCH_CUT has none)
            xh->en[ULT_KE_STOP].speed[0] = -dir * ult_cp(w, h, "capture_cut_ground_speed");
            xh->en[ULT_KE_STOP].speed[1] = 0.0F;
            e->posture.pos.y = h->posture.pos.y;
            ult_set_situation(w, e, SM_AIR);
            ult_change_kinetic(w, e, 0);
            x->en[ULT_KE_CONTROL].speed[0] = dir * 0.5842F * ult_cp(w, e, "capture_cut_ground_speed");
            e->posture.facing = dir > 0.0F ? -1 : 1;
        }
    }
    ult_kamui_pierce_tick(w, e);
    if ((x->status == 200 || x->status == 201 || x->status == 203 || x->status == 342) && x->catch_clatter > 0.0F) x->catch_clatter -= 1.0F;   // (342 KAMUI_PIERCE's clatter: claim ult.kamui.pierce)
    if (x->status == 201) {   // the buried fighter's struggle: se_common_pitin_move with each SYS_MERIKOMI_SMOKE (ult_vfx.c; claim ult.vfx.bury)
        f32 sz, sz2;
        if (ult_bury_smoke_due(x->catch_clatter, &sz, &sz2) && sz > 0.0F) {
            u64 h = ult_h40("se_common_pitin_move");
            u32 ev[USE_NARGS] = { (u32)h, (u32)(h >> 32), 0, 0, 0 };
            sim_emit(w, e, ULT_EV_SE, ev, USE_NARGS);
        }
    }   // (ICE: damage_ice_frame_recovery 1 a tick, the stops included; claim ult.trail.ice-freeze)   // (BURY / BURY_WAIT: the mash-out timer, ControlModule::start_clatter; no mash is read; claim ult.dk.headbutt-bury)
    if (x->captured_by >= 0 && x->captured_by < w->nentities && x->status == cval("FIGHTER_STATUS_KIND_SWALLOWED_DRINK")) {
        // Dedede's SPECIAL_N_SWALLOW (C++ status code) ends into SPECIAL_N_EAT_WAIT: in that tick the swallowed fighter goes on to SWALLOWED_CAPTURE (sp_dedede_inhale_hit 419).
        // Claim ult.dedede.swallow-end
        const Entity *h = &w->entities[x->captured_by];
        s32 wait, go, eat;
        if (swallower(w, h, &wait, &go, &eat) && ult_cext(h)->status == eat)
            ult_change_status(w, e, cval("FIGHTER_STATUS_KIND_SWALLOWED_CAPTURE"));
    }
    if (x->status == 200 && !x->stopped) {   // BURY_WORK_INT_FRAME (bury_down_frame) counts down a frame at a time out of a stop; at 0 the status's main goes to BURY_WAIT
        s32 n;
        if (ult_wk_get_int(x, 0x11000005u, &n) && n > 0) ult_wk_set_int(x, 0x11000005u, n - 1);
    }
    if (x->captured_by >= 0 && x->captured_by < w->nentities && x->status >= 0x176 && x->status <= 0x17C && (!x->stopped || x->status == 0x17A || x->status == 0x17B || x->status == 0x17C)) {   // (the Shoulder / Lariat victim stops in the hit's stop and still hangs in the air from the record after)
        // Alolan Whip's victim: the swing after the catch (THROWN / ATTACH_ROPE / RETURN / FAILURE, 375 .. 380) is driven by the rope article and flags the game's native code raises, none of it
        // modelled (claim ult.gaogaen.whip-flow, open): when the holder leaves the Whip's throw statuses (481 .. 485) the victim is let go and falls, so it is never held for good
        Entity *g = &w->entities[x->captured_by];
        s32 gs = ult_cext(g)->status;
        if (x->status == 0x17A) ult_gaogaen_lariat_log(w, e, x->captured_by, 1);   // (the Lariat's second logged event, ult.gaogaen.lariat-log)
        ult_gaogaen_whip_areas(w, e, g);   // (the holder's lariat / failure areas against the returning fighter: raised before the holder's main, ult_ft_gaogaen_art.inc)
        if (gs < 481 || gs > 485) {
            UltExt *xg = ult_ext(g);
            x->captured = 0;
            x->captured_by = -1;
            xg->catch_target = -1;
            ult_change_status(w, e, UST_DAMAGE_FALL);
            return;
        }
    }
    // (Egg Lay's egg is no longer held once YOSHI_EGG's init cut the capture, claim ult.yoshi.egg-capture-cut: its drain below runs without a holder)
    if (x->status == 0xF4 && x->captured_by < 0) {
        if (!x->stopped && x->catch_clatter > 0.0F && x->status_frame >= 1) x->catch_clatter -= 1.21F;
        // a hit that took the clatter to 0 (ult_yoshi_egg_hit) breaks the egg in the next record, inside the hit's stop: the main's exec_fix_pos asks for FALL while the stop runs
        // (sp_yoshi_pbn2_egg_smash 466 / _jab 487: FALL at frame 0 with the stop's frames left). Claim ult.yoshi.egg-hit
        if (x->stopped && x->catch_clatter <= 0.0F) ult_change_status(w, e, UST_FALL);
        return;
    }
    if (x->captured_by < 0 || x->captured_by >= w->nentities || !ult_special_victim(x->status) || x->stopped || x->status == 0x1B4) return;
    if (ult_special_shouldered(x->status)) {
        // ref: uniq_process_ShoulderedDonkey_exec_fix_pos_counter: ControlModule::set_dec_time(10 on the ground, 13 when Donkey Kong is in the air): the clatter drains one in dec_time ticks (the 50 + 1.5 x
        // percent of start_clatter lasts past the 128 ticks of sp_donkey_cargo_walk; the rate is the reading of the name, not a measurement: claim ult.dk.cargo-clatter)
        // The clatter drains by 0.35 a tick (sp_donkey_cargo_mashslow: the 50 of tick 392 is gone at 535 and Fox falls off at 536), and the held fighter's mashing takes more off: a B / X / Y press
        // 5 (sp_donkey_cargo_mashbtn: five presses at 444 .. 464 let go at 464), a stick flick 4 (mashstick: seven flicks at 440 .. 464 let go two ticks on, 466); a tick with a flick counts
        // only the flick (sp_donkey_cargo_mash: seven flick ticks, the buttons pressed with them add nothing; the A button never counts). Either speeds the motion to twice its rate for five
        // ticks from the press. Claim ult.dk.cargo-mash
        if (x->catch_clatter > 0.0F) {
            x->catch_clatter -= 0.35F;
            const bool flick = x->pad.flick[0] == 0 || x->pad.flick[1] == 0, button = (x->pad.trigger & 0x6u) != 0;
            if (flick || button) {
                x->catch_clatter -= flick ? 4.0F : 5.0F;
                x->mash_age = 5;
            } else if (x->mash_age) {
                x->mash_age--;
            }
            {   // (the rate acts in the tick it is set: this tick's step ran before this code, so the difference is added now, 22 -> 24 at 440, and taken back when the window ends)
                f32 nr = x->mash_age ? 2.0F : 1.0F;
                x->frame += nr - x->rate;
                x->rate = nr;
            }
            const s32 hs = (s32)ult_cext(&w->entities[x->captured_by])->status;
            if (x->catch_clatter <= 0.0F && !(flick || button) && hs >= 0x1F5 && hs <= 0x1F8) x->catch_clatter = 0.01F;   // (the drain does not let go in the holder's throw: sp_donkey_cargo_walk, whose throw at 520 ends at 536)
            // (THROW_F_F .. THROW_F_LW, 0x1F5 .. 0x1F8: the range read 490 .. 493 before, SHOULDER_START .. SHOULDER_TURN, which kept a fighter that never mashed on a
            // standing Donkey Kong's shoulder for good: fuzz, release_stuck donkey 198)
            if (x->catch_clatter <= 0.0F) x->catch_clatter = (flick || button) ? (button && !flick ? -1.0F : -3.0F) : -2.0F;   // (let go at once after a press, two ticks after a flick, one after the drain)
        }
        if (x->catch_clatter < 0.0F) {
            x->catch_clatter += 1.0F;
            if (x->catch_clatter == 0.0F || x->catch_clatter == -0.0F) {
                Entity *g = &w->entities[x->captured_by];
                UltExt *xg = ult_ext(g);
                x->captured = 0;
                x->captured_by = -1;
                xg->catch_target = -1;
                x->rate = 1.0F;
                x->mash_age = 0;
                const f32 dir = e->posture.pos.x >= g->posture.pos.x ? 1.0F : -1.0F;
                ult_change_status(w, e, UST_CAPTURE_CUT);
                ult_change_status(w, g, UST_CATCH_CUT);
                // the cut off the shoulder (sp_donkey_cargo_mash 466): the fighter faces Donkey Kong, takes 4 percent as a bare hit with no reaction and falls (kinetic FALL, -1.11 on the control energy:
                // 0.5842 x capture_cut_ground_speed, the factor read off Fox's) until it lands, where the cut's stop type 50 takes over (claim ult.dk.cargo-cut)
                ult_change_kinetic(w, e, 0);
                x->en[ULT_KE_CONTROL].speed[0] = dir * 0.5842F * ult_cp(w, e, "capture_cut_ground_speed");
                e->posture.facing = dir > 0.0F ? -1 : 1;
                e->fighter.percent += 4.0F;
                HitEvent *nev = hitlog_add(w, SM_HEV_HIT, -1, (s8)entity_index(w, e));
                if (nev) {
                    nev->hitbox = -1;
                    nev->other = -1;
                    nev->damage = 4.0F;
                    nev->source = SM_HSRC_THROW;
                }
            }
        }
        return;
    }
    // (Egg Lay's egg drains 1.21 a tick from its second record: the no-mash recording lasts 83 ticks for 100 and the seven-press one ends at 440; the bracket is 1.2048 .. 1.2195, claim ult.yoshi.egg-clatter)
    if (x->catch_clatter > 0.0F && !(x->status == 0xF4 && x->status_frame < 1)) x->catch_clatter -= x->status == 0xF4 ? 1.21F : 1.0F;
    if (x->catch_clatter > 0.0F || !(x->status >= 0xF0 && x->status <= 0xF2)) return;
    Entity *g = &w->entities[x->captured_by];
    UltExt *xg = ult_ext(g);
    x->captured = 0;
    x->captured_by = -1;
    xg->catch_target = -1;
    ult_change_status(w, e, UST_CAPTURE_CUT);
    ult_change_status(w, g, UST_CATCH_CUT);
}

static s32 cval(const char *name)
{
    bool ok = false;
    u32 v = ult_lua_cval(name, &ok);
    return ok ? (s32)v : -1;
}

// Lucario's Force Palm (SPECIAL_S): the catch box's victim status is the plain CAPTURE_PULLED, but the holder goes to SPECIAL_S_THROW (485) and the game logs no grab event; the
// holder's loop sends the throw event (REQUEST_THROW, LinkEventThrow) at motion frame 28 and the victim goes to THROWN with thrown_f (sp_lucario_w42e_palmgrab 373 .. 401; claim ult.lucario.palm-catch)
s32 ult_lucario_palm_status(World *w, const Entity *e)
{
    if (strcmp(ult_char(w, e)->base.name, "lucario") || ult_cext(e)->status != cval("FIGHTER_STATUS_KIND_SPECIAL_S")) return -1;
    s32 st = cval("FIGHTER_LUCARIO_STATUS_KIND_SPECIAL_S_THROW");
    return st >= 0 && ult_lua_has(w, e, st) ? st : -1;
}

void ult_lucario_palm_throw(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (strcmp(ult_char(w, e)->base.name, "lucario") || x->status != cval("FIGHTER_LUCARIO_STATUS_KIND_SPECIAL_S_THROW") || x->catch_target < 0 || x->catch_target >= w->nentities) return;
    Entity *v = &w->entities[x->catch_target];
    if (v->game != SM_GAME_ULTIMATE) return;
    Vec3 keep = v->posture.pos;
    ult_change_status(w, v, UST_THROWN);
    v->posture.pos.x = keep.x;   // (the THROWN record keeps the held place in x: sp_lucario_w42e_palmgrab 400, -51.0637 as at 399)
    // (the held fighter's motion goes on through THROWN, as in Falcon Dive's throw: sp_lucario_w42e_palmgrab 400 keeps the capture clip)
}

// Another game's fighter touched by a special catch's box (ult_grab_phase, the boundary holding it already: xg_capture): the holder's side of
// ult_special_catch (its catch status, the move's flag, a cling's place, the catch's stop); the fighter stays in its own captured pose, carried by the
// boundary at the holder's throw node (xg_hold_carry), and a cling's at its own place (ult_special_cling_point). The move's throw command and ATK_HIT_ABS
// launch it (throw_hit_body, xg_throw); an ATK_HIT_ABS before the throw only deals its damage, as on this game's victim of the catch (Flame Choke's slam,
// xg_held_damage); a command that would send our victim on lets it go (ult_special_catch_command). False when the move has no catch status on the
// interpreter (the plain grab stands in, as for our own fighters). Claim ult.xg.special-catch
bool ult_special_catch_foreign(World *w, Entity *e, s32 vi, u32 vstatus)
{
    if (vi < 0 || vi >= w->nentities) return false;
    const char *nm = ult_char(w, e)->base.name;
    for (u32 i = 0; i < sizeof kSpecialCatch / sizeof kSpecialCatch[0]; i++) {
        const SpecialCatch *t = &kSpecialCatch[i];
        if (strcmp(nm, t->fighter) || (u32)cval(t->victim_status) != vstatus) continue;
        s32 as = t->attacker_status ? cval(t->attacker_status) : (s32)ult_cext(e)->status;
        if (as < 0 || !ult_lua_has(w, e, as)) return false;
        Entity *v = &w->entities[vi];
        UltExt *x = ult_ext(e);
        x->catch_target = (s8)vi;
        x->xg_catch_vst = (u16)vstatus;
        if (t->attacker_status) ult_change_status(w, e, as);
        if (!strcmp(nm, "captain") || !strcmp(nm, "diddy")) script_late(e);
        if (t->flag) {
            s32 fid = cval(t->flag);
            if (fid >= 0) ult_wk_set_flag(x, (u32)fid, true);
        }
        if (!strcmp(nm, "ridley")) {   // (the catch's stop, as on our own fighters: Skewer 4, Space Pirate Rush 5)
            x->stop_hit = x->stop_hit_total = t->attacker_status ? 5 : 4;
            if (!t->attacker_status) x->next_status = cval("FIGHTER_RIDLEY_STATUS_KIND_SPECIAL_LW_FINISH");
            x->stop_frame0 = x->frame;
            x->stop_age = 0;
        }
        if (vstatus == 0x146u || vstatus == 0xFEu) ult_hit_clear_grabs(e);   // (Confusion's and Nosferatu's boxes are spent at the contact)
        f32 cdx, cdy;
        const bool swallowed = vstatus == (u32)cval("FIGHTER_STATUS_KIND_SWALLOWED");
        xg_hold_carry(w, v, swallowed || cling_offset(w, e, &cdx, &cdy));   // (a cling is shaken off and a mouthful spat by mashing; the other moves hold until their throw)
        if (swallowed) xg_hold_hide(w, v, true);   // (in the mouth, out of sight as our own swallowed fighter: ult_body_unseen)
        ult_special_catch_cling(w, e);
        ult_joint_world(w, e, ult_h40("throw"), &x->throw_joint);
        return true;
    }
    return false;
}

bool ult_special_catch(World *w, Entity *e, s32 vi, u32 vstatus)
{
    if (vi < 0 || vi >= w->nentities) return false;
    const char *nm = ult_char(w, e)->base.name;
    for (u32 i = 0; i < sizeof kSpecialCatch / sizeof kSpecialCatch[0]; i++) {
        const SpecialCatch *t = &kSpecialCatch[i];
        if (strcmp(nm, t->fighter) || (u32)cval(t->victim_status) != vstatus) continue;
        s32 as = t->attacker_status ? cval(t->attacker_status) : (s32)ult_cext(e)->status;   // (no attacker status: the holder stays in the move that caught)
        if (!strcmp(nm, "demon") && (s32)ult_cext(e)->status == cval("FIGHTER_DEMON_STATUS_KIND_ATTACK_RAGE")) as = cval("FIGHTER_DEMON_STATUS_KIND_ATTACK_RAGE_CATCH");   // (the Rage Drive's catch holds in ATTACK_RAGE_CATCH, the victim in DEMON_DIVED too: sp_demon_w38_rage_lw 454, claim ult.demon.rage-drive)
        if (as < 0 || !ult_lua_has(w, e, as)) return false;   // (not on the interpreter: the plain grab stands in)
        Entity *v = &w->entities[vi];
        UltExt *x = ult_ext(e), *xv = ult_ext(v);
        x->catch_target = (s8)vi;
        xv->captured_by = (s8)entity_index(w, e);
        xv->captured = 1;
        xv->capture_timer = 0;
        if (t->attacker_status) ult_change_status(w, e, as);
        if (!strcmp(nm, "captain") || !strcmp(nm, "diddy")) script_late(e);
        if (t->flag) {
            s32 fid = cval(t->flag);
            if (fid >= 0) ult_wk_set_flag(x, (u32)fid, true);
        }
        if (strcmp(nm, "reflet")) v->posture.facing = (s8)-e->posture.facing;   // (the held fighter faces the holder: Fox +1 to Ganondorf's -1; Nosferatu's does not turn him: sp_reflet_nosf_back 425, claim ult.reflet.nosferatu-heal)
        Vec3 prev_pos = v->posture.pos;
        if (!ult_joint_world(w, v, ult_h40("rot"), &prev_pos)) prev_pos = v->posture.pos;   // (where his Rot joint stood: the constraint of Kazuya's hold begins there)
        ult_change_status(w, v, (s32)vstatus);
        if (!strcmp(nm, "dedede") || !strcmp(nm, "kirby") || vstatus == 0xFEu) ult_set_situation(w, v, SM_AIR);   // (the swallowed fighter is in the air through the whole Inhale: sp_dedede_inhale_hit 401 .. 622)
        if (vstatus == 0x146u) ult_mewtwo_confusion_begin(w, e, v, vi);
        if (!strcmp(nm, "ridley") && !t->attacker_status) {   // Skewer: the stab stops Ridley for 4 ticks (sp_ridley_dwnhit 394: hitlag 4, 3 ..)
            x->stop_hit = x->stop_hit_total = 4;
            x->next_status = cval("FIGHTER_RIDLEY_STATUS_KIND_SPECIAL_LW_FINISH");
            x->stop_frame0 = x->frame;
            x->stop_age = 0;
        } else if (!strcmp(nm, "ridley")) {   // Space Pirate Rush: the catch stops Ridley for 5 ticks, his motion creeping (sp_ridley_hit 386: hitlag 5 .. 1, anim_frame +1/24 a tick); claim ult.ridley.rush
            // the motion energy's first speed (the clip's, -0.5) is part of the stop energy the status's lua scales by catch_speed_x_mul (0.8): -3.384 = (-3.73 - 0.5) x 0.8, the motion energy off
            // (sp_ridley_hit 386; the stop is 0.8 x the unscaled sum, the motion's share added after the lua)
            if (x->en[ULT_KE_MOTION].speed[0] != 0.0F) {
                x->en[ULT_KE_STOP].speed[0] += x->en[ULT_KE_MOTION].speed[0] * ult_vl(w, e, "param_special_s", "catch_speed_x_mul");
                x->en[ULT_KE_MOTION].speed[0] = 0.0F;
                ult_energy_enable(e, ULT_KE_MOTION, false);
            }
            x->stop_hit = x->stop_hit_total = 5;
            x->stop_frame0 = x->frame;
            x->stop_age = 0;
        }
        if (!strcmp(nm, "shizue") && vstatus == 0x18Au) {   // the Fishing Rod's hook: she stops for hit_reel_stop_frame_fighter - 1 = 11 ticks (sp_shizue_rod_r312 346: hitlag 11 .. 1; claim ult.shizue.rod-catch)
            x->stop_hit = x->stop_hit_total = 11;
            x->stop_frame0 = x->frame;
            x->stop_age = 0;
        }
        if (vstatus == 0xFEu) {
            // ref: lua2cpp_reflet SPECIAL_LW main loop: at the motion's end the move goes on to SPECIAL_LW_CAPTURE when the catch left STATUS_SPECIAL_LW_CAPTURE_WORK_INT_CATCH_STATUS at CATCH_START
            s32 wid = cval("FIGHTER_REFLET_STATUS_SPECIAL_LW_CAPTURE_WORK_INT_CATCH_STATUS"), cs = cval("FIGHTER_REFLET_STATUS_SPECIAL_LW_CATCH_STATUS_CATCH_START");
            if (wid >= 0 && cs >= 0) (void)ult_wk_set_int(x, (u32)wid, cs);
        }
        if (vstatus == 0xFEu) ult_hit_clear_grabs(e);   // (Nosferatu: the catch boxes are spent from the record of the contact, sp_reflet_nosf_hit 357)
        ult_special_catch_cling(w, e);   // (a cling moves the holder onto the held fighter in the record of the contact)
        ult_demon_hold_begin(w, e, v, prev_pos);   // (Kazuya's Demon Slayer: the constraint's first offset, 55g)
        ult_status_chain(w, v);   // (the victim's chain starts in the record of the contact: CATCHED_GANON -> CATCHED_AIR_END_GANON)
        if (vstatus != 0x146u && vstatus != 0x18Au && vstatus != 0xFEu && vstatus != 0x1B4u) ult_thrown_place(w, v);   // (and its place: the held pose of the first frame; Mewtwo's Confusion lifts the victim where it stands)
        ult_joint_world(w, e, ult_h40("throw"), &x->throw_joint);
        return true;
    }
    return false;
}

// --- Ridley's Space Pirate Rush (claim ult.ridley.rush, wave 33g) ---------------------------------------------------------------------------------------------------------
// ref: lua2cpp_ridley SPECIAL_S_CATCH main loop: FighterRidleyLinkEventMotion (kind 0xee69b4287) sent on LINK_NO_CAPTURE before the change to SPECIAL_S_FALL / SPECIAL_S_DRAG: the victim goes
// from CATCHED_RIDLEY to DRAGGED_RIDLEY in the same tick (sp_ridley_hit 397 both).
void ult_ridley_rush_event(World *w, Entity *r)
{
    UltExt *x = ult_ext(r);
    if (x->status == cval("FIGHTER_RIDLEY_STATUS_KIND_SPECIAL_S_DRAG_CLIFF") && x->status_frame > 0 && x->catch_target >= 0) {   // (its loop's THROW flag: the throw event to the victim)
        ult_special_catch_throw(w, r);
        return;
    }
    // the jump off the drag (SPECIAL_S_DRAG_JUMP main: LinkEventThrow "throw", motion invalid, on LINK_NO_CAPTURE): the victim is thrown as from the cliff drag (it stayed DRAGGED_RIDLEY, carried
    // by nobody, fuzz ridley seed 1, PB-W-I2; the jump's own release is not recorded: claim ult.ridley.drag-jump-throw)
    if (x->status == cval("FIGHTER_RIDLEY_STATUS_KIND_SPECIAL_S_DRAG_JUMP") && x->status_frame == 0 && x->catch_target >= 0) {
        ult_special_catch_throw(w, r);
        return;
    }
    if (x->catch_target >= 0 && x->catch_target < w->nentities && x->status_frame == 0 && (x->status == cval("FIGHTER_RIDLEY_STATUS_KIND_SPECIAL_S_DRAG") || x->status == cval("FIGHTER_RIDLEY_STATUS_KIND_SPECIAL_S_DRAG_CLIFF"))) {
        // the drag statuses' init send "ridley_dragged" / "ridley_dragged_cliff" (the event's second key 0xc3e3c1ede): the victim plays the motion of that name (sp_ridley_hit 399: 0xee1f364bc)
        Entity *dv = &w->entities[x->catch_target];
        // a catch made on the floor runs the catch loop in its first tick, where the event came before the contact had made the victim CATCHED_RIDLEY here (the game's victim has changed by
        // then): it stayed CATCHED for good while Ridley dragged, jumped off and walked away (fuzz ridley seed 1, PB-W-I2). The drag's own event moves it on.
        if (dv->game == SM_GAME_ULTIMATE && ult_ext(dv)->status == cval("FIGHTER_STATUS_KIND_CATCHED_RIDLEY") && ult_cext(dv)->captured_by == entity_index(w, r))
            ult_change_status(w, dv, cval("FIGHTER_STATUS_KIND_DRAGGED_RIDLEY"));
        if (dv->game == SM_GAME_ULTIMATE && ult_ext(dv)->status == cval("FIGHTER_STATUS_KIND_DRAGGED_RIDLEY"))
            ult_change_motion(w, dv, ult_h40(x->status == cval("FIGHTER_RIDLEY_STATUS_KIND_SPECIAL_S_DRAG") ? "ridley_dragged" : "ridley_dragged_cliff"), 0.0F, 1.0F);
        return;
    }
    if (x->status != cval("FIGHTER_RIDLEY_STATUS_KIND_SPECIAL_S_CATCH") || x->catch_target < 0 || x->catch_target >= w->nentities) return;
    Entity *v = &w->entities[x->catch_target];
    s32 from = cval("FIGHTER_STATUS_KIND_CATCHED_RIDLEY"), to = cval("FIGHTER_STATUS_KIND_DRAGGED_RIDLEY");
    if (from < 0 || to < 0 || v->game != SM_GAME_ULTIMATE || ult_ext(v)->status != from) return;
    ult_change_status(w, v, to);
}

// --- Mewtwo's Confusion (claim ult.mewtwo.confusion-catch, wave 31f) --------------------------------------------------------------------------------------------------------
// ref: lua2cpp_mewtwo SPECIAL_S_THROW / lua2cpp_common status_MewtwoThrown: the CATCH box (victim status MEWTWO_THROWN) lifts the victim 1.0 from its Rot joint; Mewtwo's work float
// THROWN_POS_ADD_SPEED_Y (the C++ of the status adds 0.025 a tick) raises it by that speed every tick from the second; the script's loop deals seven ATK_HIT_ABS of THROW_MEWTWO
// (1.15 damage) and the final hit of THROW (hit_absolute_joint at the HIT flag); the victim then drops (DAMAGE_FALL) with the float as its gravity speed (no launch).
static bool is_mewtwo_holder(const World *w, const Entity *e)
{
    return e->kind == SM_KIND_FIGHTER && !strcmp(ult_char(w, e)->base.name, "mewtwo");
}

void ult_mewtwo_confusion_begin(World *w, Entity *e, Entity *v, s32 vi)
{
    UltExt *x = ult_ext(e);
    s32 fid = cval("FIGHTER_MEWTWO_STATUS_SPECIAL_S_WORK_FLOAT_THROWN_POS_ADD_SPEED_Y"), iid = cval("FIGHTER_MEWTWO_STATUS_SPECIAL_S_WORK_INT_TARGET_OBJECT_ID");
    (void)w;
    if (fid >= 0) (void)ult_wk_set_float(x, (u32)fid, 0.0F);
    if (iid >= 0) (void)ult_wk_set_int(x, (u32)iid, (s32)(0x50000001u + (u32)vi));
    v->posture.pos.y += 1.0F;   // (the Rot joint's place + (0, 1, 0), status_MewtwoThrown's event)
    v->posture.pos_prev = v->posture.pos;
    ult_hit_clear_grabs(e);   // (the catch boxes are spent: grabboxes 0 from the record of the contact, sp_mewtwo_confusion_hit 336)
}

void ult_mewtwo_confusion_tick(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status != 485 || x->catch_target < 0 || x->catch_target >= w->nentities || !is_mewtwo_holder(w, e)) return;
    Entity *v = &w->entities[x->catch_target];
    if (ult_ext(v)->status != 0x146 || x->status_frame < 1) return;
    s32 fid = cval("FIGHTER_MEWTWO_STATUS_SPECIAL_S_WORK_FLOAT_THROWN_POS_ADD_SPEED_Y");
    f32 f = 0.0F;
    if (fid < 0 || !ult_wk_get_float(x, (u32)fid, &f)) return;
    v->posture.pos.y += f;
    (void)ult_wk_set_float(x, (u32)fid, f + 0.025F);
}

// The final hit: the victim lets go and falls with the float as its speed.
void ult_mewtwo_confusion_release(World *w, Entity *e, Entity *v)
{
    UltExt *x = ult_ext(e), *xv = ult_ext(v);
    s32 fid = cval("FIGHTER_MEWTWO_STATUS_SPECIAL_S_WORK_FLOAT_THROWN_POS_ADD_SPEED_Y");
    f32 f = 0.0F;
    if (fid >= 0) (void)ult_wk_get_float(x, (u32)fid, &f);
    xv->captured = 0;
    xv->captured_by = -1;
    x->catch_target = -1;
    ult_change_status(w, v, UST_DAMAGE_FALL);
    xv->en[ULT_KE_GRAVITY].speed[1] = f - 0.025F;   // (the victim read the float before this tick's step: 0.675 after the 27th)
}

// --- Ridley's Skewer: the impaled fighter let go (claim ult.ridley.skewer-release) ----------------------------------------------------------------------------------------------
// ref: lua2cpp_ridley SPECIAL_LW_FINISH main loop: the script's THROW flag (game_speciallwfinish frame 18) makes the ATTACK_ABS throw's hit on the held fighter (hit_absolute_joint), and the
// tick after, THROW_FINISH sends LinkModule::send_event_nodes(LINK_NO_CAPTURE, 0x15f8f946a4) to it. The fighter on the skewer goes to STABBED_DAMAGE (372, the common crumple:
// status_StabbedDamage, sub_status_SavingDamage_common) in the record of the throw's hit (its check_damage takes the throw: sp_ridley_dwnhit 415, 56.7 -> 69.3 and 372 together; the event
// finds it gone) and lies down (DOWN_WAIT at 473). The event was not answered: the victim stayed in
// STABBED_RIDLEY for good once Ridley was back in WAIT (fuzz ridley seeds 1 and 3).
void ult_ridley_stab_release(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->catch_target < 0 || x->catch_target >= w->nentities) return;
    Entity *v = &w->entities[x->catch_target];
    UltExt *xv = ult_ext(v);
    s32 stabbed = cval("FIGHTER_STATUS_KIND_STABBED_RIDLEY"), dmg = cval("FIGHTER_STATUS_KIND_STABBED_DAMAGE");
    if (v->kind != SM_KIND_FIGHTER || stabbed < 0 || dmg < 0 || xv->status != stabbed) return;
    xv->captured = 0;
    xv->captured_by = -1;
    x->catch_target = -1;
    ult_change_status(w, v, dmg);
}

// --- Robin's Nosferatu (claim ult.reflet.nosferatu-catch, wave 38d) ---------------------------------------------------------------------------------------------------------
// ref: lua2cpp_common status_CatchedReflet_Main: while the clatter time lasts the victim's stop speed is 0.2 x CaptureModule::capture_to_catch_node_pos_diff(). The holder's catch node is the
// spot of the CATCH box that connected: (0, 10, 14) on the top node; the victim's capture node is its Rot joint moved 1.0 ahead of it (the way it faces) and 0.12 up (the converged Fox of sp_reflet_nosf_hit
// sits 15.0 ahead of Robin with its Rot joint at y 9.898 against the box's 10.010, at every tick from 385; a fixed offset, fitted on Fox only)
bool ult_reflet_catch_diff(const World *w, const Entity *v, Vec3 *d)
{
    const UltExt *xv = ult_cext(v);
    if (xv->status != 0xFE || xv->captured_by < 0 || xv->captured_by >= w->nentities) return false;
    const Entity *h = &w->entities[xv->captured_by];
    Vec3 r = v->posture.pos;
    if (!ult_joint_world((World *)w, (Entity *)v, ult_h40("rot"), &r)) return false;
    // (the diff reads the node places the last Capture.update_node_pos() cached: the first record of the status has them live, every later one the places of the record before; the game's stop
    // speed repeats its first value at 358 of sp_reflet_nosf_hit and follows one record late)
    Vec3 hp = h->posture.pos;
    if (xv->status_frame > 0) {
        r.x += v->posture.pos_prev.x - v->posture.pos.x;
        r.y += v->posture.pos_prev.y - v->posture.pos.y;
        hp = h->posture.pos_prev;
    }
    d->x = hp.x + (f32)h->posture.facing * 14.0F - (r.x - (f32)h->posture.facing * 1.0F);   // (toward the holder: from behind the victim faces away and the offset stays on the holder's side, sp_reflet_nosf_back 425)
    d->y = hp.y + 10.0F - (r.y + 0.12F);
    d->z = 0.0F;
    return true;
}

// ref: lua2cpp_reflet SPECIAL_LW_CAPTURE: the drain's two ATTACK boxes (size 8, 2.0 damage) sit on Robin's `throw` joint, which the catch draws to the held fighter: the game's boxes are at the victim's
// Rot joint less their (0, -1, 0) offset in every record of sp_reflet_nosf_hit 367 .. 436. Claim ult.reflet.nosferatu-drain
bool ult_reflet_drain_box(World *w, Entity *e, const Hitbox *hb, Vec3 *p)
{
    const UltExt *x = ult_cext(e);
    if (x->status != cval("FIGHTER_REFLET_STATUS_KIND_SPECIAL_LW_CAPTURE") || x->catch_target < 0 || x->catch_target >= w->nentities || hb->bone < 0) return false;
    if (ult_char(w, e)->bone_hash[hb->bone] != ult_h40("throw") || strcmp(ult_char(w, e)->base.name, "reflet")) return false;
    Entity *v = &w->entities[x->catch_target];
    Vec3 r = v->posture.pos;
    if (v->game != SM_GAME_ULTIMATE || !ult_joint_world(w, v, ult_h40("rot"), &r)) return false;
    // (the box's height is Robin's: 9.8878 above his place, whatever the body he holds (Fox, Pikachu, Donkey Kong and Fox in the air alike: 8.8878 less the box's -1 offset, sp_reflet_nosf_pika 367,
    // _donkey, _air2 363); its x follows the held fighter's Rot joint; claim ult.reflet.nosferatu-drain)
    *p = v3(r.x + hb->offset.x, e->posture.pos.y + 9.8878F + hb->offset.y, r.z + hb->offset.z);
    return true;
}

// ref: lua2cpp_reflet SPECIAL_LW_CAPTURE main: INT_SERIAL_HIT_FRAME = param_special_lw special_lw_serial_hit_frame_<opponents + 1>, which the loop hands to Attack.set_serial_hit_frame
// (the script's own rehit is 8, the game's drain hits every 9 in a two fighter match: sp_reflet_nosf_hit 367, 376, 385 ..). Claim ult.reflet.nosferatu-drain
u8 ult_reflet_drain_rehit(const World *w, const Entity *e)
{
    int n = 1;   // (the fighters of the match, this one included)
    for (s32 i = 0; i < w->nentities; i++)
        if (&w->entities[i] != e && w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].game == SM_GAME_ULTIMATE) n++;
    char nm[48];
    snprintf(nm, sizeof nm, "special_lw_serial_hit_frame_%d", n < 2 ? 2 : n > 8 ? 8 : n);
    return (u8)ult_vl(w, e, "param_special_lw", nm);
}

// The drain's boxes (ATTACK_IGNORE_THROW in the script) are ordinary boxes for the held fighter, which is not in a thrown status: it meets them from the first record and is listed hit after
// its first hit (sp_reflet_nosf_hit 367 / 368). Claim ult.reflet.nosferatu-drain
bool ult_reflet_drain_target(const World *w, const Entity *atk, const Entity *vic)
{
    const UltExt *x = ult_cext(atk);
    if (atk->kind != SM_KIND_FIGHTER || x->catch_target < 0 || x->catch_target >= w->nentities || x->status != cval("FIGHTER_REFLET_STATUS_KIND_SPECIAL_LW_CAPTURE")) return false;
    if (vic && (vic != &w->entities[x->catch_target] || vic->game != SM_GAME_ULTIMATE || ult_cext(vic)->status != 0xFE)) return false;
    return !strcmp(ult_char(w, atk)->base.name, "reflet");
}

// ref: the game's effect / sound log of a buried fighter (sp_donkey_side, PB-NOTES 2026-11-21; native code, not read): in BURY_WAIT, with r the mash-out time left rounded up
// (ControlModule::get_clatter_time; one a tick, no mash), SYS_MERIKOMI_SMOKE and se_common_pitin_move come at r = 96, 84, 72, 60 (size 0.72) and every 6 below 60 (size 1.26),
// SYS_MERIKOMI_SMOKE2 with the first (0.36) and at r = 56, 36, 16 (1.08). *size: the smoke's size this tick, *size2 the second smoke's (0: none); returns whether either is
// due. One recording: claim ult.vfx.bury (tier 4).
bool ult_bury_smoke_due(f32 clatter, f32 *size, f32 *size2)
{
    s32 r = (s32)clatter;
    if ((f32)r < clatter) r++;
    *size = *size2 = 0.0F;
    if (r <= 0 || r > 96) return false;
    const bool slow = r >= 60;
    if (slow ? r % 12 == 0 : r % 6 == 0) *size = slow ? 0.72F : 1.26F;
    if (r == 96) *size2 = 0.36F;
    else if (r <= 56 && (r - 16) % 20 == 0) *size2 = 1.08F;
    return *size > 0.0F || *size2 > 0.0F;
}
