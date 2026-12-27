// ult_meters.c — the fighters' meters whose input the game feeds from its own C++ (PB-U-METERS): the hooks the damage path and the fighter's frame call, and the meters that
// have no file of their own (Robin's tome recharge, Banjo's Golden Feathers, the ink on a fighter). Joker's gauge is ult_ft_jack.c, Kazuya's Rage ult_ft_demon.c, Hero's magic points ult_brave.c.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ult_article.h"
#include "ult_fxreq.h"
#include "ult_hash.h"
#include "ult_hit.h"
#include "ult_status.h"
#include "ult_work.h"
#include "sm_player.h"
#include "sm_devenv.h"

static bool is_named(World *w, const Entity *e, const char *name)
{
    return e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_ULTIMATE && !strcmp(ult_char(w, e)->base.name, name);
}

// the damage a hit, a throw or a weapon adds to a fighter's percent (ult_damage.c, before the reaction's branches): the game's damage event, whose handlers fill Joker's gauge and wear
// Kazuya's rage pool down (before the start check of ult_demon_damage_taken, which comes later in the same hit)
static void mac_add(Entity *e, f32 v);
static void cloud_damage(World *w, Entity *e, f32 taken);

void ult_meters_damage(World *w, Entity *e, const Entity *atk, f32 taken)
{
    if (e->kind != SM_KIND_FIGHTER || taken <= 0.0F) return;
    ult_jack_damage_taken(w, e, atk, taken);
    ult_demon_rage_damage(w, e, taken);
    if (is_named(w, e, "littlemac")) mac_add(e, taken * ult_vl(w, e, "param_special_n", "special_n_hit_damage_mul_"));   // (the KO Meter, below)
    if (is_named(w, e, "cloud")) cloud_damage(w, e, taken);   // (the Limit Gauge, below)
}

// the trace harness's starting percent (ultimatesim.c `percent`): the probe sets it through the game's damage, before the battle runs, so Kazuya's handler arms Rage
// (sp_demon_rage_end: 650 at 220). Joker's handler takes it too in the game (sp_jack_rebel_ko's first take: 170 percent summoned Arsene in the entrance); that is not followed here.
void ult_meters_percent_set(World *w, Entity *e)
{
    ult_demon_prematch_damage(w, e);
}

// --- Robin: the tomes' and the Levin Sword's recharge ----------------------------------------------------------------------------------------------------------------------
// A weapon with no use left counts its revival int down one a frame; the frame it reads 0 the uses come back (usage_count_max) and the count is set to revival_time again
// (main+0x100b900, called from FighterReflet's frame main+0x100a9f0 while the battle runs, outside DEAD and STANDBY: main+0x100b63c). sp_reflet_tome_recharge: Arcfire's sixth use at 721, its count 719 that
// record, the six uses back at 1441 (720 records later). The match starts the counts at revival_time (main+0x1005b20). Claim ult.reflet.tome-recharge
// The refill asks for the weapon's revival status in WAIT / WALK through bit `kind` of INT 0x100000CC (reflet_revive, below). Not modelled: the book's revival effect and
// model change (change_grimoire) and the counts' shortening (main+0x100bc10: the unnamed param_private 0x25c27089c0 .. 0x2764bc06e8, 180 / 90 / 60 / 120 / 60 frames off a running count on an event not identified).
// ko: the unnamed param_private int a KO takes off the running count (180 / 90 / 60 / 120 / 60, listed in the revival times' order; claim ult.reflet.ko-recharge)
static const struct { u32 uses, timer; const char *max, *revival; bool fl; u8 kind; u64 ko; } kTomes[] = {
    { 0x100000C6u, 0x100000C7u, "thunder_sword_usage_count_max", "thunder_sword_revival_time", false, 7, 0x25c27089c0ull },
    { 0x100000BDu, 0x100000BEu, "grimoire_thunder_usage_count_max", "grimoire_thunder_revival_time", false, 0, 0x288b144c1aull },
    { 0x4Cu, 0x100000C8u, "grimoire_giga_fire_usage_count_max", "grimoire_giga_fire_revival_time", true, 4, 0x2a6c1d9d75ull },
    { 0x100000C4u, 0x100000C5u, "grimoire_el_window_usage_count_max", "grimoire_el_window_revival_time", false, 5, 0x2a8b628ebdull },
    { 0x100000C0u, 0x100000C1u, "grimoire_rizaia_usage_count_max", "grimoire_rizaia_revival_time", false, 6, 0x2764bc06e8ull },
};

static f32 pp(World *w, Entity *e, const char *name) { return ult_param_hash(w, e, ult_hash40("param_private"), ult_hash40(name)); }

static void reflet_spawn(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    for (u32 i = 0; i < sizeof kTomes / sizeof kTomes[0]; i++) (void)ult_wk_set_int(x, kTomes[i].timer, (s32)pp(w, e, kTomes[i].revival));
}

// The sword's revival status (RESURRECTION_THUNDERSWORD 504): FighterReflet's frame asks for it once the sword is back and he stands or walks on the floor, at once when he
// already does (818 of jab_whiff_reflet and sp_reflet_nrm_dtilt_jab, the frame of the return) or the frame he gets there (715 of sp_reflet_pt_swordout: the forward smash ends
// into WAIT and leaves it for 504 in the same record; 827 of sp_reflet_tome_recharge after ITEM_THROW). The request is kept in INT 0x100000CC's bits, as the game's (the bit's
// value is the sim's own). A tome's return asks for RESURRECTION_GRIMOIRE (505) the same way, with the tome's bit (Arcfire 4): 505's main reads it back with get_magickind,
// plays resurrection_book and clears the bit itself (sp_reflet_tome_recharge 1441, left for the special at 1445). Claims ult.reflet.sword-start, ult.reflet.tome-revival
#define RF_REVIVE 0x100000CCu
#define RF_REVIVE_SWORD (1 << 7)   // (the sword's weapon kind, 7: the revival status clears it, FighterSpecializer_Reflet::set_flag_to_table)
#define RF_REVIVE_TOMES 0x7Fu      // (the tomes' kinds 0 .. 6: RESURRECTION_GRIMOIRE 505; claim ult.reflet.tome-revival)
#define RF_REVIVE_ANY (RF_REVIVE_SWORD | RF_REVIVE_TOMES)
// The request lasts param_private 0x1a233f054b (40, unnamed) frames: back at 818 in the Elwind (sp_reflet_ground / _ground2), he is in WAIT at 918 and the game shows no 504;
// 7, 9 and 17 frames later it is entered (sp_reflet_air 825, sp_reflet_pt_bookthrow 827, sp_reflet_pt_swordout 715). The frames left are the sim's, in bits 16 .. 23 of the
// same int (the lua passes 0x100000CC to set_flag_to_table and reads it no other way). Claim ult.reflet.sword-revival
#define RF_REVIVE_LEFT_SHIFT 16
static void reflet_revive(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    s32 cc = 0;
    if (!ult_wk_get_int(x, RF_REVIVE, &cc) || !(cc & RF_REVIVE_ANY)) return;
    const u32 left = ((u32)cc >> RF_REVIVE_LEFT_SHIFT) & 0xFFu, low = (u32)cc & 0xFFFFu;
    if ((x->status == UST_WAIT || x->status == UST_WALK) && e->situation == SM_GROUND) {
        // (the sword's comes first, its bit cleared here; a tome's bit is left for 505's main, which reads and clears it)
        const bool sword = (cc & RF_REVIVE_SWORD) != 0;
        (void)ult_wk_set_int(x, RF_REVIVE, (s32)(sword ? (low & ~(u32)RF_REVIVE_SWORD) : low));
        ult_change_status(w, e, sword ? 504 : 505);
        return;
    }
    if (left <= 1) (void)ult_wk_set_int(x, RF_REVIVE, (s32)(low & ~(u32)RF_REVIVE_ANY));
    else (void)ult_wk_set_int(x, RF_REVIVE, (s32)(low | ((left - 1) << RF_REVIVE_LEFT_SHIFT)));
}

static void reflet_recharge(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status == UST_DEAD || x->status == UST_STANDBY) return;
    // (the battle runs from the frame the fighters take control: the sword the match starts without comes back at 818 in the recordings with no smash attack, 600 frames
    //  of its count from 218, the first frame the probe's input reaches the fighter; claim ult.reflet.sword-start)
    if (!x->input_enabled) return;
    for (u32 i = 0; i < sizeof kTomes / sizeof kTomes[0]; i++) {
        f32 left = 0.0F;
        if (kTomes[i].fl) (void)ult_wk_get_float(x, kTomes[i].uses, &left);
        else {
            s32 n = 0;
            (void)ult_wk_get_int(x, kTomes[i].uses, &n);
            left = (f32)n;
        }
        if (left > 0.0F) continue;
        s32 t = 0;
        (void)ult_wk_get_int(x, kTomes[i].timer, &t);
        if (t > 0) {
            (void)ult_wk_set_int(x, kTomes[i].timer, t - 1);
            continue;
        }
        {   // (the weapon's revival status is asked for: bit `kind`, RF_REVIVE_SWORD or a tome's)
            s32 cc = 0;
            (void)ult_wk_get_int(x, RF_REVIVE, &cc);
            const u32 win = (u32)ult_param_hash(w, e, ult_hash40("param_private"), 0x1a233f054bull) & 0xFFu;
            (void)ult_wk_set_int(x, RF_REVIVE, (s32)(((u32)cc & 0xFFFFu) | (1u << kTomes[i].kind) | (win << RF_REVIVE_LEFT_SHIFT)));
        }
        f32 mx = pp(w, e, kTomes[i].max);
        if (kTomes[i].fl) (void)ult_wk_set_float(x, kTomes[i].uses, mx);
        else (void)ult_wk_set_int(x, kTomes[i].uses, (s32)mx);
        (void)ult_wk_set_int(x, kTomes[i].timer, (s32)pp(w, e, kTomes[i].revival));
    }
}

// Another fighter's KO shortens each running count by the weapon's ko param, down to 1 (main+0x100bc10): the sword's 180 brings it back 3 frames after Fox's KO at 635 with
// 183 left (sp_reflet_thunder 638), 2 frames after the KO at 663 with 155 left (sp_reflet_pt_thoron 665; 504 at once in WAIT) and at 787 with 31 left (sp_reflet_thunder_use8:
// 504 at 801, when the Thunder ends). Every KO in the recordings is Robin's own; whether a KO he did not score counts is not checked. Claim ult.reflet.ko-recharge
static void reflet_ko(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    for (u32 i = 0; i < sizeof kTomes / sizeof kTomes[0]; i++) {
        s32 t = 0;
        if (!ult_wk_get_int(x, kTomes[i].timer, &t)) continue;
        f32 left = 0.0F;
        if (kTomes[i].fl) (void)ult_wk_get_float(x, kTomes[i].uses, &left);
        else {
            s32 n = 0;
            (void)ult_wk_get_int(x, kTomes[i].uses, &n);
            left = (f32)n;
        }
        if (left > 0.0F) continue;
        t -= (s32)ult_param_hash(w, e, ult_hash40("param_private"), kTomes[i].ko);
        (void)ult_wk_set_int(x, kTomes[i].timer, t > 1 ? t : 1);   // (not below 1: back 2 frames after the KO when the cut passes 0, sp_reflet_pt_thoron 663 / 665, Robin's frame before Fox's; fitted)
    }
}

// --- Banjo & Kazooie: the Golden Feathers ------------------------------------------------------------------------------------------------------------------------------------
// FIGHTER_BUDDY_INSTANCE_WORK_ID_INT_SPECIAL_S_REMAIN (0xBE) is 5 at the start of a stock in the standard rules (main+0x891270: a constant 5; the stamina rule takes it by HP from
// param_special_s, some modes 1); Wonderwing's status takes one a use and fails at 0. sp_buddy_feathers: 5 at the start, 4 .. 0 after the five dashes. Claim ult.buddy.feather-count
static void buddy_refill(Entity *e) { ult_ext(e)->wi[0xBE] = 5; }
// The feathers over his head (was divergence ult.vfx.buddy-feathers; claim ult.buddy.feather-fx): the C++ asks BUDDY_SPECIAL_S_COUNT on "top" at (0, 20, 0) at GO and as
// Wonderwing's status (SPECIAL_S, 477) begins (sp_buddy_feathers' request log: 217, then 320, 430 ... 870, one a dash). The set's six emitters each make one endless particle
// (P_BuddySpecialSCount: count3_black, count1_1, count1_2, each twice, one mesh of five feathers). Which feathers show is the custom-uv mask of count1_* (word 0x924 = 4), an
// offset the C++ sets and the log does not show: ours shows all five (divergence ult.vfx.buddy-feather-count). A cosmetic event only.
static void buddy_feathers_fx(World *w, Entity *e)
{
    // (fitted to the game's frames, sp_buddy_feathers 322: at 0.5 the mesh's feathers stand the game's width apart, and a half turn about z stands them tip up as
    //  the game's; the game asks rotation 0, size 1. The set's handle flag 0x20 draws it in the world's axes, ult_vfx.c: claim ult.vfx.screen-axes-handle)
    ult_fxreq_emit(w, e, UFX_REQ, UFX_F_FOLLOW, ult_hash40("buddy_special_s_count"), ult_hash40("top"), (const f32[3]){ 0.0F, 20.0F, 0.0F }, (const f32[3]){ 0.0F, 0.0F, 180.0F }, 0.5F);
}
void ult_meters_at_go(World *w, Entity *e)
{
    if (e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_ULTIMATE && is_named(w, e, "buddy")) buddy_feathers_fx(w, e);
}

// --- the ink on a fighter -----------------------------------------------------------------------------------------------------------------------------------------------------
// Ink holds 120 frames after the last that landed, then fades 0.25 a frame to 0 (the probe's InkPaintModule::ink of Fox, sp_inkling_ink_fade: 96 at 423, 95.75 at 543, 0 at 926;
// sp_inkling_ink_melee: 100 at 336, 99.75 at 456). The fade comes before the tick's hits (a hit in a fading record shows ink - 0.25 + its ink). Claim ult.inkling.ink-fade
#define INK_HOLD 120
#define INK_FADE 0.25F
static void ink_fade(Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->ink_on_me <= 0.0F) return;
    if (x->ink_hold > 0 && --x->ink_hold > 0) return;
    x->ink_on_me -= INK_FADE;
    if (x->ink_on_me < 0.0F) x->ink_on_me = 0.0F;
}

// a hit left ink on the fighter (the bullets' param_inkbullet ink, a smash attack's AttackModule::set_ink_value): up to param_private paint_life (300; the down smash's 120 on 180.75
// gave 300 in sp_inkling_ink_melee), and the hold starts again
void ult_meters_ink(UltExt *x, f32 add, f32 cap)
{
    if (add <= 0.0F) return;
    if (x->ink_on_me < cap) x->ink_on_me = x->ink_on_me + add > cap ? cap : x->ink_on_me + add;
    x->ink_hold = INK_HOLD;
}

// whose hits the ink raises: Inkling's bullets (claim ult.inkling.ink-damage) and Inkling's own boxes (claim ult.inkling.ink-melee)
bool ult_ink_attacker(World *w, const Entity *atk)
{
    if (atk->kind == SM_KIND_ARTICLE) return atk->art.kind == ULT_WK_INKLING_INKBULLET || atk->art.kind == ULT_WK_INKLING_SPLASH;   // (the Super Jump's splash: 10.871 for its 8.4 on the roller's 28.25 left, sp_inkling_ground 772; claim ult.r6.inkling-splash)
    return atk->kind == SM_KIND_FIGHTER && atk->game == SM_GAME_ULTIMATE && !strcmp(ult_char(w, atk)->base.name, "inkling");
}

// the ink the multiplier reads (1 + ink / 360): at most 180, 1.5 x (the coat of sp_inkling_ink_wait at the 300 cap keeps 1.5 through fades of 20 .. 45; sp_inkling_ink_melee)
f32 ult_ink_level(const UltExt *x) { return x->ink_on_me < 180.0F ? x->ink_on_me : 180.0F; }

// --- the fighter information's standing ---------------------------------------------------------------------------------------------------------------------------------
// FighterInformation +0x370 (FighterUtil::get_handi, main+0x6937E0: read only when the match flag [g+0xcd] is set, else 0): a fighter's standing, negative when behind.
// Lucario's aura (ult_article.c ball_aura) and Joker's handicap (ult_ft_jack.c rebel_handi) read it. ref: main 13.0.2 +0x15818C8 .. +0x1582140, a step of the match's
// once a frame (claim ult.info.standing): each human player's score (the stock rule: the stocks left; the stamina rule: 0; the time rule: the score) against the
// best and the worst: with half = (best - worst) / 2 and n the players counted, target = min(n / 4, 1) x (a gap under 2 stocks: x 0.5) x ((score - worst) / half - 1),
// so the last one goes to -s, the first to +s; with no gap the target is 0. The value moves 1.0 (settings +0x10) x 0.04 / 60 a frame toward it (the stores +0x370 and
// the target +0x374 at +0x1581FE8). Measured (stock_lucario_aura, two humans with three stocks): one stock behind -0.25, two behind -0.5, 1/1500 a frame. The game
// counts human players only (a CPU's standing stays 0 and it is left out: the probe's timed and CPU recordings read 0 everywhere); the engine has no CPUs, so every
// player counts. The sim models the stock rule only: without the rules (the trace harness's timed recordings) it stays 0.
static void standing_frame(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const MatchRules *r = &w->rules;
    s32 port = e->fighter.port;
    if (!r->enabled || port < 0 || port >= SM_MAX_PORTS || e->fighter.role != SM_BODY_LEADER) return;
    s32 n = 0, hi = 0, lo = 0;
    for (s32 p = 0; p < SM_MAX_PORTS; p++) {
        if (w->players[p].n <= 0) continue;
        s32 s = r->stocks[p];
        if (!n || s > hi) hi = s;
        if (!n || s < lo) lo = s;
        n++;
    }
    const f32 rate = 1.0F * 0.04F / 60.0F;   // (settings +0x10 x [main+0x4471FEC] / [main+0x4471E0C])
    f32 half = (f32)(hi - lo) * 0.5F, target = 0.0F;
    if (half != 0.0F) {
        f32 s2 = (f32)n * 0.25F;
        if (s2 > 1.0F) s2 = 1.0F;
        if (hi - lo < 2) s2 *= 0.5F;
        target = s2 * ((f32)(r->stocks[port] - lo) / half + -1.0F);
    }
    f32 v = x->standing;
    if (v < target) v = v + rate > target ? target : v + rate;
    else if (v > target) v = v - rate < target ? target : v - rate;
    x->standing = v;
}

f32 ult_info_standing(const World *w, const Entity *e)
{
    if (!e || (e->kind != SM_KIND_FIGHTER && e->kind != SM_KIND_DORMANT) || !w->rules.enabled) return 0.0F;
    const Entity *lead = player_body_c(w, e->fighter.port, 0);   // (one entry per player: a partner or a form reads its leader's)
    return lead && lead->game == SM_GAME_ULTIMATE && (lead->kind == SM_KIND_FIGHTER || lead->kind == SM_KIND_DORMANT) ? ult_cext(lead)->standing : 0.0F;
}

static f32 wkf(const UltExt *x, u32 id)
{
    f32 v = 0.0F;
    (void)ult_wk_get_float(x, id, &v);
    return v;
}
static s32 wki(const UltExt *x, u32 id)
{
    s32 v = 0;
    (void)ult_wk_get_int(x, id, &v);
    return v;
}
static bool wkb(const UltExt *x, u32 id)
{
    bool v = false;
    (void)ult_wk_get_flag(x, id, &v);
    return v;
}

// --- Little Mac: the KO Meter ------------------------------------------------------------------------------------------------------------------------------------------------
// FIGHTER_LITTLEMAC_INSTANCE_WORK_ID_FLOAT_KO_GAGE (0x4C) up to _KO_GAGE_MAX_VALUE (0x4F, 100); the neutral special's main goes to the KO Punch (SPECIAL_N2) when it is not below the
// maximum, and SPECIAL_N2's end empties it (lua2cpp_littlemac). The rest is C++ (main 13.0.2, FighterSpecializer_Littlemac's handlers; claims ult.littlemac.ko-gage-*):
//   the damage handler (+0xC45D70): + the percent the hit added x param_special_n special_n_hit_damage_mul_ (1), capped at the maximum;
//   the attack's hit handler (+0xC456A0): + the damage dealt x the 1v1 multiplier ([g+0xf0]) x special_n_atk_damage_mul_ (0.3), capped;
//   the frame (+0xC44AA0): while full, INT_KO_GAGE_MAX_KEEP_FRAME (0x100000BD) counts up (FLAG_REQUEST_KO_GAUGE_MAX_EFFECT 0x200000EA on at its first frame);
//   the status change (+0xC45F80): entering DAMAGE_FLY / _ROLL / _METEOR with the meter full and the count above special_n_gage_max_frame_ (240) empties it (and the count);
//   the battle start and a revival (+0xC448C0) empty it.
// sp_littlemac_ko_fill (the blaster's 2.52 -> 2.52, the jab's 1.89 on Fox -> 0.567), _keep (99.566 + 6.552 -> 100 at 1505, the KO Punch at 1700), _short (99.566: the Straight Lunge),
// _lose (keep 299 at the launch of 1805: 0, then the hit's 5.937).
#define MAC_GAGE 0x4Cu
#define MAC_GAGE_MAX 0x4Fu
#define MAC_KEEP 0x100000BDu
#define MAC_MAX_EFFECT 0x200000EAu

static void mac_add(Entity *e, f32 v)
{
    UltExt *x = ult_ext(e);
    f32 g = wkf(x, MAC_GAGE) + v, mx = wkf(x, MAC_GAGE_MAX);
    if (g >= mx) g = mx;
    (void)ult_wk_set_float(x, MAC_GAGE, g);
}

static void mac_reset(Entity *e);

static void mac_frame(Entity *e)
{
    UltExt *x = ult_ext(e);
    if (wkf(x, MAC_GAGE) >= wkf(x, MAC_GAGE_MAX)) {
        s32 k = wki(x, MAC_KEEP);
        if (!k) (void)ult_wk_set_flag(x, MAC_MAX_EFFECT, true);
        (void)ult_wk_set_int(x, MAC_KEEP, k + 1);
    }
    // +0xC44B80: in the KO Punch (SPECIAL_N2, 487) its status flag 0x21000012 (raised by its script) empties the meter (sp_littlemac_ko_keep: 0 at 1730, the status goes on to 1797);
    // elsewhere the max effect's request is taken (the charge_max effect and its sound: presentation, not modelled) and dropped, so the flag never shows in a record
    if (x->status != 487) (void)ult_wk_set_flag(x, MAC_MAX_EFFECT, false);
}

// (the KO Punch's part of +0xC44B80 runs after the status's main: the flag its script raised in this record empties the meter in it)
static void mac_after_main(Entity *e)
{
    UltExt *x = ult_ext(e);
    bool fl = false;
    if (x->status == 487 && ult_wk_get_flag(x, 0x21000012u, &fl) && fl) {
        (void)ult_wk_set_flag(x, 0x21000012u, false);
        mac_reset(e);
    }
}

static void mac_reset(Entity *e)
{
    UltExt *x = ult_ext(e);
    (void)ult_wk_set_float(x, MAC_GAGE, 0.0F);
    (void)ult_wk_set_int(x, MAC_KEEP, 0);
    (void)ult_wk_set_flag(x, MAC_MAX_EFFECT, false);
}

// The launch that loses a full meter: the game's status change runs before the hit's damage handler, so the meter shows that hit's add alone (sp_littlemac_ko_lose 1805: 5.93676,
// the percent the forward tilt added); here the damage came first, so the meter is set to that hit's add.
static void mac_status(World *w, Entity *e, s32 status)
{
    UltExt *x = ult_ext(e);
    if (status == UST_REBIRTH) {
        mac_reset(e);
        return;
    }
    if (status != UST_DAMAGE_FLY && status != UST_DAMAGE_FLY_ROLL && status != UST_DAMAGE_FLY_METEOR) return;
    if (wkf(x, MAC_GAGE) < wkf(x, MAC_GAGE_MAX) || (f32)wki(x, MAC_KEEP) <= ult_vl(w, e, "param_special_n", "special_n_gage_max_frame_")) return;
    mac_reset(e);
    mac_add(e, x->dlog.damage * ult_vl(w, e, "param_special_n", "special_n_hit_damage_mul_"));   // (the damage log's damage is the percent the hit added)
}

// --- Cloud: the Limit Gauge and Limit Break -----------------------------------------------------------------------------------------------------------------------------------
// FIGHTER_CLOUD_INSTANCE_WORK_ID_FLOAT_LIMIT_GAUGE (0x4C, 0 .. 100) and the flags LIMIT_BREAK (0x200000E0), LIMIT_BREAK_SET_CUSTOM (0xE1), LIMIT_BREAK_SPECIAL (0xE2, what his specials'
// lua reads for the Limit versions); all C++ (main 13.0.2, FighterSpecializer_Cloud's handlers; claims ult.cloud.limit-*):
//   add_limit_gauge (+0x8DC160): outside Limit, the gauge + v; at 100 or more Limit Break: the gauge 100, LIMIT_BREAK and SET_CUSTOM on, INT_LIMIT_BREAK_CLEAR_FRAME (0x100000C5) =
//     param_special_lw limit_break_clear_frame (900); else max(gauge + v, 0);
//   the damage handler (+0x8DD510): unless the damage is 0, KNOCKOUT (0x2000002C) or Limit: add(percent added x param_private limit_gauge_damage_add (1)), or minus that x
//     param_special_lw limit_gauge_damage_dec (1) with FLAG_SPECIAL_LW_DAMAGE (0x200000E8) on;
//   the attack's hit handler (+0x8DC4F0): outside Limit and the final smash's statuses: add(damage dealt x the 1v1 multiplier x limit_gauge_attack_add (0.667)); a weapon's hit
//     takes the damage it deals cut to a whole number (6.3 -> 6: 6 x 1.2 x 0.667 = 4.8024 where Fox took 7.56; stale 5.46 -> 5: 4.002; claim ult.cloud.limit-weapon-add);
//   the charge (+0x8DE2F4, the event 0x22fdcf904a of SPECIAL_LW_CHARGE's sub status): add(param_special_lw limit_gauge_add 0.3) each frame;
//   the status change (+0x8DD7F0): SET_CUSTOM (outside SPECIAL_S2 .. SPECIAL_HI2_LANDING) turns into LIMIT_BREAK_SPECIAL and the light weight table (FLAG_LIGHT_WEIGHT 0x20000058,
//     param_private power_up_limit_break); with LIMIT_BREAK_SPECIAL, leaving a special (the previous status 476 .. 485 but 480) for anything but its own follow-up (SPECIAL_S
//     -> S2, S2 -> S3) ends Limit: the flags, the table, the gauge and the clear frame back to 0;
//   the clear frame counts down each frame in Limit and ends it at 0 (sp_cloud_limit_expire: 899 at 650, cleared at 1549).
// The light weight table: power_up_limit_break's rows multiply their fighter_param by up_mul (dash and run x1.1: sp_cloud_limit_special's dash 2.3595 against 2.145).
#define CLOUD_GAUGE 0x4Cu
#define CLOUD_NOTICE 0x4Eu
#define CLOUD_LIMIT 0x200000E0u
#define CLOUD_SET_CUSTOM 0x200000E1u
#define CLOUD_LIMIT_SPECIAL 0x200000E2u
#define CLOUD_LW_DAMAGE 0x200000E8u
#define CLOUD_LW_CAPTURE 0x200000E9u
#define CLOUD_CLEAR_FRAME 0x100000C5u
#define IWF_KNOCKOUT 0x2000002Cu
#define IWF_LIGHT_WEIGHT 0x20000058u
#define CLOUD_GAUGE_FX 0x100000BDu      // INT_LIMIT_GAUGE_EFFECT: the effect handle of the gauge over his head (0 none)
#define CLOUD_GAUGE_REMOVE 0x100000BEu  // INT_LIMIT_GAUGE_REMOVE_FRAME: the frames before it goes

// The Limit gauge over his head (claim ult.cloud.limit-gauge-fx; PT-U-UI). SPECIAL_LW_CHARGE's main (the lifted lua) asks cloud_limitgauge and its cursor on "top" at
// (0, limit_gauge_offset_y, 0), keeps the gauge's handle in INT_LIMIT_GAUGE_EFFECT, sets its model's frame to the gauge (MA_MSC_EFFECT_SET_FRAME; 101 frames: the bar's
// fill) and its rate to 1e-5 (held); the status's end sets INT_LIMIT_GAUGE_REMOVE_FRAME to param_special_lw limit_gauge_frame (60); a charge while it is up only zeroes
// that count. The rest is the fighter's C++, recorded on the game (scenario sp_cloud_limit_gaugefx: --wlog @watch=i100000bd,i100000be with --fxlog):
//   - while the gauge's handle is held, its frame follows the gauge (the bar fills with the charge's 0.3 a frame);
//   - the gauge reaching 100 detaches the gauge, asks cloud_limitgauge_max at the same place and keeps that handle instead (1049: the max, its handle in the int);
//   - the count runs down a frame at a time; at 0 the handle is killed, cloud_limitgauge_cursor killed by kind and the int zeroed (the end at 400 / 700 / 1049, the kills
//     at 460 / 760 / 1109), so the next charge asks a new gauge.
// The requests are cosmetic events (ult_fxreq.h); the two ints are the game's own works. Neither changes the match.
static u32 cloud_fx_handle(const char *name) { return ult_fxreq_handle(ult_hash40(name)); }

static void cloud_gauge_full(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if ((u32)wki(x, CLOUD_GAUGE_FX) != cloud_fx_handle("cloud_limitgauge")) return;
    const f32 off[3] = { 0.0F, ult_vl(w, e, "param_special_lw", "limit_gauge_offset_y"), 0.0F };
    ult_fxreq_emit(w, e, UFX_DETACH_HANDLE, 0, cloud_fx_handle("cloud_limitgauge"), 0, NULL, NULL, 0.0F);
    ult_fxreq_emit(w, e, UFX_REQ, UFX_F_FOLLOW, ult_hash40("cloud_limitgauge_max"), ult_hash40("top"), off, NULL, 1.0F);
    (void)ult_wk_set_int(x, CLOUD_GAUGE_FX, (s32)cloud_fx_handle("cloud_limitgauge_max"));
}

// after the status's main each frame: the gauge's frame
static void cloud_gauge_fx(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const u32 h = (u32)wki(x, CLOUD_GAUGE_FX);
    if (h != cloud_fx_handle("cloud_limitgauge")) return;
    const f32 fr[3] = { wkf(x, CLOUD_GAUGE), 0.0F, 0.0F };
    ult_fxreq_emit(w, e, UFX_SET_FRAME, 0, h, 0, fr, NULL, 0.0F);
}

// the fighter's frame, before the status: the count to the gauge's removal (60 set by the end at E, the kills at E + 60)
static void cloud_gauge_remove(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const u32 h = (u32)wki(x, CLOUD_GAUGE_FX);
    if (!h) return;
    s32 n = wki(x, CLOUD_GAUGE_REMOVE);
    if (n <= 0 || x->stopped) return;
    (void)ult_wk_set_int(x, CLOUD_GAUGE_REMOVE, --n);
    if (n > 0) return;
    ult_fxreq_emit(w, e, UFX_KILL_HANDLE, 0, h, 0, NULL, NULL, 0.0F);
    ult_fxreq_emit(w, e, UFX_KILL_KIND, 0, ult_hash40("cloud_limitgauge_cursor"), 0, NULL, NULL, 0.0F);
    (void)ult_wk_set_int(x, CLOUD_GAUGE_FX, 0);
}

static void cloud_add(World *w, Entity *e, f32 v)
{
    UltExt *x = ult_ext(e);
    if (wkb(x, CLOUD_LIMIT)) return;
    f32 g = wkf(x, CLOUD_GAUGE) + v;
    if (g >= 100.0F) {
        (void)ult_wk_set_flag(x, CLOUD_LIMIT, true);
        (void)ult_wk_set_flag(x, CLOUD_SET_CUSTOM, true);
        (void)ult_wk_set_int(x, CLOUD_CLEAR_FRAME, (s32)ult_vl(w, e, "param_special_lw", "limit_break_clear_frame"));
        g = 100.0F;
        cloud_gauge_full(w, e);
        // The Limit Break burst (was divergence ult.cloud.limit-charge-burst): the same handler asks CLOUD_LIMITBREAK_AURA on "hip" at size 2 and
        // CLOUD_LIMITBREAK_START on "top" (sp_cloud_limit_gaugefx 1049, the game's request log). Cosmetic events only.
        ult_fxreq_emit(w, e, UFX_REQ, UFX_F_FOLLOW, ult_hash40("cloud_limitbreak_aura"), ult_hash40("hip"), NULL, NULL, 2.0F);
        ult_fxreq_emit(w, e, UFX_REQ, UFX_F_FOLLOW, ult_hash40("cloud_limitbreak_start"), ult_hash40("top"), NULL, NULL, 1.0F);
    } else if (g < 0.0F) g = 0.0F;
    (void)ult_wk_set_float(x, CLOUD_GAUGE, g);
}

static void cloud_clear(Entity *e)
{
    UltExt *x = ult_ext(e);
    (void)ult_wk_set_flag(x, IWF_LIGHT_WEIGHT, false);
    (void)ult_wk_set_flag(x, CLOUD_LIMIT, false);
    (void)ult_wk_set_flag(x, CLOUD_SET_CUSTOM, false);
    (void)ult_wk_set_flag(x, CLOUD_LIMIT_SPECIAL, false);
    (void)ult_wk_set_float(x, CLOUD_GAUGE, 0.0F);
    (void)ult_wk_set_float(x, CLOUD_NOTICE, 0.0F);
    (void)ult_wk_set_int(x, CLOUD_CLEAR_FRAME, 0);
}

void ult_cloud_limit_charge(World *w, Entity *e)
{
    if (!is_named(w, e, "cloud")) return;
    cloud_add(w, e, ult_vl(w, e, "param_special_lw", "limit_gauge_add"));
}

static void cloud_damage(World *w, Entity *e, f32 taken)
{
    UltExt *x = ult_ext(e);
    const s32 st = x->status;
    if (((st >= 0x41 && st <= 0x43) || st == 0x46 || (st >= 0xC5 && st <= 0xC7) || st == 486 || st == 487) && wkb(x, CLOUD_LW_CAPTURE)) (void)ult_wk_set_flag(x, CLOUD_LW_DAMAGE, false);
    if (taken <= 0.0F || wkb(x, IWF_KNOCKOUT) || wkb(x, CLOUD_LIMIT)) return;
    cloud_add(w, e, wkb(x, CLOUD_LW_DAMAGE) ? -ult_vl(w, e, "param_special_lw", "limit_gauge_damage_dec") * taken : ult_vl(w, e, "param_private", "limit_gauge_damage_add") * taken);
}

static void cloud_status(World *w, Entity *e, s32 old, s32 st)
{
    UltExt *x = ult_ext(e);
    if (wkb(x, CLOUD_SET_CUSTOM)) {
        if (st >= 481 && st <= 485) return;
        (void)ult_wk_set_flag(x, IWF_LIGHT_WEIGHT, true);
        (void)ult_wk_set_flag(x, CLOUD_SET_CUSTOM, false);
        (void)ult_wk_set_flag(x, CLOUD_LIMIT_SPECIAL, true);
        return;
    }
    if (!wkb(x, CLOUD_LIMIT_SPECIAL)) return;
    const s32 p = old == 480 ? 0 : old;
    if (p < 476 || p > 485) return;
    if (st == 480 || st == 495 || st < 476 || !((p == 481 && st == 482) || (p == 477 && st == 481))) cloud_clear(e);
    (void)w;
}

static void cloud_after_main(Entity *e)
{
    UltExt *x = ult_ext(e);
    if (!wkb(x, CLOUD_LIMIT)) return;
    s32 n = wki(x, CLOUD_CLEAR_FRAME);
    if (n > 0) (void)ult_wk_set_int(x, CLOUD_CLEAR_FRAME, --n);
    if (n <= 0) cloud_clear(e);
}

f32 ult_cloud_limit_fp_mul(const World *w, const Entity *e, u64 h)
{
    // the table's rows by their param_kind, in the prc's order (the loaded table keeps the rows' numbers only; up_add and param_kind2 are 0 in every row)
    static const char *const kRows[14] = { "walk_accel_mul", "walk_accel_add", "walk_speed_max", "ground_brake", "dash_speed", "run_accel_mul", "run_accel_add",
                                           "run_speed_max", "air_accel_x_mul", "air_accel_x_add", "air_speed_x_stable", "air_brake_x", "air_accel_y", "air_speed_y_stable" };
    static u64 hk[14];
    bool on = false;
    if (!ult_wk_get_flag(ult_cext(e), IWF_LIGHT_WEIGHT, &on) || !on) return 1.0F;
    if (!hk[0])
        for (u32 i = 0; i < 14; i++) hk[i] = ult_hash40(kRows[i]);
    for (u32 i = 0; i < 14; i++)
        if (hk[i] == h) return ult_vl_at(w, e, "power_up_limit_break", i, "base_mul") * ult_vl_at(w, e, "power_up_limit_break", i, "up_mul");
    return 1.0F;
}

bool ult_cloud_limit_special(const Entity *e) { return e && e->kind == SM_KIND_FIGHTER && wkb(ult_cext(e), CLOUD_LIMIT_SPECIAL); }

// FighterCloud's motion hook (main+0x8DAD50): with LIMIT_BREAK_SPECIAL on, the ten special motions (special_n / _air_n, _s1 .. _s3 and their air ones, _hi / _air_hi) are asked
// as the same name + "_lb" (the hash40's CRC continued over "_lb", the length + 3): the Limit versions' scripts (sp_cloud_limit_special 821: special_n_lb, its intangibility and its beam)
u64 ult_cloud_limit_motion(const Entity *e, u64 kind)
{
    static const char *const kLb[10][2] = { { "special_n", "special_n_lb" }, { "special_air_n", "special_air_n_lb" }, { "special_s1", "special_s1_lb" },
                                            { "special_air_s1", "special_air_s1_lb" }, { "special_s2", "special_s2_lb" }, { "special_air_s2", "special_air_s2_lb" },
                                            { "special_s3", "special_s3_lb" }, { "special_air_s3", "special_air_s3_lb" }, { "special_hi", "special_hi_lb" },
                                            { "special_air_hi", "special_air_hi_lb" } };
    static u64 h[10][2];
    if (!wkb(ult_cext(e), CLOUD_LIMIT_SPECIAL)) return kind;
    if (!h[0][0])
        for (u32 i = 0; i < 10; i++) h[i][0] = ult_hash40(kLb[i][0]), h[i][1] = ult_hash40(kLb[i][1]);
    for (u32 i = 0; i < 10; i++)
        if ((kind & 0xFFFFFFFFFFull) == h[i][0]) return h[i][1];
    return kind;
}

// the attacker's own hit handler (ult_damage.c, the attacker's first contact of the tick; a weapon's hit is credited to its owner): `dealt` the damage the hit deals before the 1v1
// multiplier (a weapon's: that damage cut to a whole number, ult_damage.c). Little Mac's handler takes a shield's contact too (unverified: no recording hits a shield)
void ult_meters_hit(World *w, Entity *atk, const Entity *vic, f32 dealt, bool shield)
{
    if (!atk || atk->kind != SM_KIND_FIGHTER || atk->game != SM_GAME_ULTIMATE || dealt <= 0.0F) return;
    const bool on_fighter = vic && vic->kind == SM_KIND_FIGHTER;
    if (is_named(w, atk, "littlemac")) mac_add(atk, dealt * ult_damage_taken_mul(w) * ult_vl(w, atk, "param_special_n", "special_n_atk_damage_mul_"));
    if (is_named(w, atk, "cloud")) {
        const s32 st = ult_cext(atk)->status;
        if (shield || (st >= 0x1EA && st <= 0x1F6 && ((1u << (st - 0x1EA)) & 0x1D1Du))) return;   // (the final smash's statuses; the handler skips a contact whose hit byte is not 1: a shield's, unverified)
        cloud_add(w, atk, dealt * (on_fighter ? ult_damage_taken_mul(w) : 1.0F) * ult_vl(w, atk, "param_private", "limit_gauge_attack_add"));
    }
}

// Test only: ULT_WATCH="f4c,i100000bd,b200000e0" prints those work values of each fighter to stderr, when they change, at the start of its next tick's frame (labelled with the
// record that left them), as the probe's `--wlog @watch=` logs them (`w <tick> <port> v...`): a meter the trace does not carry can be compared with the recording's wl.w lines.
static void watch_log(World *w, Entity *e)
{
    static const char *spec;
    static bool init;
    if (!init) init = true, spec = sm_dev_env(SM_DEV_ULT_WATCH);
    if (!spec || e->kind != SM_KIND_FIGHTER) return;
    const UltExt *x = ult_cext(e);
    char line[512];
    int n = 0;
    for (const char *p = spec; *p && n < (int)sizeof line - 40;) {
        char k = *p++;
        u32 id = (u32)strtoul(p, (char **)&p, 16);
        if (k == 'f') n += snprintf(line + n, sizeof line - (size_t)n, " %.7g", (double)wkf(x, id));
        else if (k == 'i') n += snprintf(line + n, sizeof line - (size_t)n, " %d", wki(x, id));
        else if (k == 'b') n += snprintf(line + n, sizeof line - (size_t)n, " %d", wkb(x, id) ? 1 : 0);
        if (*p == ',') p++;
    }
    static char last[8][512];
    const int port = e->fighter.port & 7;
    if (strcmp(last[port], line)) {
        fprintf(stderr, "w %u %d%s\n", w->tick - 1u, port, line);   /* (the trace's record label) */
        memcpy(last[port], line, sizeof line);
    }
}

// --- the hooks ----------------------------------------------------------------------------------------------------------------------------------------------------------------

// a fighter is made (ult_game.c, with the other set-ups)
void ult_meters_spawn(World *w, Entity *e)
{
    if (is_named(w, e, "reflet")) reflet_spawn(w, e);
    if (is_named(w, e, "buddy")) buddy_refill(e);
}

// the fighter's frame, before its status and the tick's hits (ult_game.c act)
void ult_meters_frame(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) return;
    ult_demon_frame(w, e);
    standing_frame(w, e);
    ink_fade(e);
    watch_log(w, e);   // (test only: the values the last tick left, as the probe reads them at the record's end)
    if (is_named(w, e, "littlemac")) mac_frame(e);
    if (is_named(w, e, "cloud")) cloud_gauge_remove(w, e);
}

// after the status's main and the changes it asked for (ult_game.c, after ult_status_chain): Robin's recharge, Joker's passive gain
void ult_meters_after_main(World *w, Entity *e)
{
    if (is_named(w, e, "reflet")) reflet_recharge(w, e), reflet_revive(w, e);
    ult_jack_after_main(w, e);
    if (is_named(w, e, "cloud")) cloud_after_main(e), cloud_gauge_fx(w, e);
    if (is_named(w, e, "littlemac")) mac_after_main(e);
}

// a status change (ult_game.c): a KO (DEAD) restarts Joker's gauge and ends Kazuya's Rage; a revival refills Banjo's feathers
void ult_meters_status(World *w, Entity *e, s32 old, s32 status)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE || old == status) return;
    if (status == UST_DEAD) {
        for (u32 i = 0; i < w->nentities; i++) {   // (Robin's spent weapons come back sooner: reflet_ko)
            Entity *r = &w->entities[i];
            if (r != e && r->kind == SM_KIND_FIGHTER && r->game == SM_GAME_ULTIMATE && is_named(w, r, "reflet")) reflet_ko(w, r);
        }
        ult_jack_ko(w, e);
        ult_demon_ko(w, e);
        ult_ext(e)->ink_on_me = 0.0F, ult_ext(e)->ink_hold = 0;
        // a KO empties the fighter's staleness queue: Lucario's jab after his KO is fresh again (stock_lucario_aura 805: 2.4948 = the first jab's 2.079 x the aura's 1.2, where the
        // queue would have taken 0.91 / 1.05 of it; claim ult.hit.stale-ko-reset)
        memset(&e->hit.stale, 0, sizeof e->hit.stale);
    }
    if (status == UST_REBIRTH && is_named(w, e, "buddy")) buddy_refill(e);
    if (status == 477 && is_named(w, e, "buddy")) buddy_feathers_fx(w, e);   // (FIGHTER_STATUS_KIND_SPECIAL_S: Wonderwing)
    if (is_named(w, e, "littlemac")) mac_status(w, e, status);
    if (is_named(w, e, "cloud")) cloud_status(w, e, old, status);
}
