// sm4sh_meters.c — the fighters' meters Smash 4 keeps in its own code, not in the fighters' MSC (PB-W-S4-METERS): Lucario's aura, Little
// Mac's power meter, Cloud's Limit gauge. Their scripts only read them: Little Mac's neutral special takes the KO Uppercut (0x15D) when
// instance float 0x2F is 100 or more (littlemac.mscsb script_2252), Cloud's specials take their Limit forms while instance flag 0x78 is up
// (cloud.mscsb scripts 2293 .. 2302), and every fighter's init names the three (sys 0x21 selector 0x32: float 0x2F, int 0x10000083, flag
// 0x20000078). What fills them was measured in Cemu recordings (raw fighter dumps: instance floats from fighter +0x4F8, so 0x2F at +0x5B4;
// the probe's trace field sm4sh.meter), claims sm4sh.meter.*.
#include "sm4sh_game.h"
#include "sm4sh_fighters.h"

#include <string.h>

enum { MT_NONE, MT_LITTLEMAC, MT_CLOUD, MT_LUCARIO };

static int meter_kind(const World *w, const Entity *e)
{
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return MT_NONE;
    const char *nm = sm4sh_char(w, e)->base.name;
    if (!strcmp(nm, "littlemac")) return MT_LITTLEMAC;
    if (!strcmp(nm, "cloud")) return MT_CLOUD;
    if (!strcmp(nm, "lucario")) return MT_LUCARIO;
    return MT_NONE;
}

// Whose instance float 0x2F is the meter: Little Mac's and Cloud's. Other fighters keep their own float 0x2F in the MSC's instance floats
// (Wii Fit Trainer's Deep Breathing, Robin's Arcfire, Samus's bomb lift: sp_wiifit_lw_*, sp_reflet_s_*, sp_samus_lw_* read it)
bool sm4sh_meter_float(const World *w, const Entity *e)
{
    int k = meter_kind(w, e);
    return k == MT_LITTLEMAC || k == MT_CLOUD;
}

#define METER_MAX 100.0F
// Instance flags the game raises with a full Limit gauge (Cloud; meter_cloud_fill: both on the tick the gauge reaches 100): 0x78 is the one
// his specials read; 0x7A goes up with it (its reader is not in his MSC).
#define FLAG_LIMIT 0x78u
#define FLAG_LIMIT_2 0x7Au

static void iflag(Sm4shExt *x, u32 k, bool v)
{
    if (v) x->mw.iflag[k >> 5] |= 1u << (k & 31);
    else x->mw.iflag[k >> 5] &= ~(1u << (k & 31));
}

// --- Lucario's aura --------------------------------------------------------------------------------------------------------------------------
// A factor on the damage of his hits (and so on the knockback's damage term) by his own percent: vl group 20 columns 0 .. 5 are the factor at
// 0% (0.66), at the top (1.7), the three percents 0, 70, 190 and the factor at the middle one (1); linear between, flat outside; columns 6 / 7
// (1.8 / 0.6) bound it. aura_lucario_dash_*: his dash attack (8 x 1.05) deals 5.544, 6.972, 8.4, 11.34 at 0, 35, 70, 130%; the late hit
// (6 x 1.05) 10.71 at 190%; Force Palm 9.009 .. 21.21 (research recordings, PB-W-S4-METERS); Fox at 120% changes nothing. Claim
// sm4sh.meter.lucario-aura. Not modelled: the stock term (columns 8 / 9, 0.9 / 1.4: the probe's matches are timed, divergence
// sm4sh.meter.aura-stock) and the aura's growth of Aura Sphere and Force Palm (divergence sm4sh.meter.aura-size).
#define AURA_GROUP 20u
f32 sm4sh_meter_power(World *w, const Entity *atk)
{
    if (meter_kind(w, atk) != MT_LUCARIO) return 1.0F;
    const Sm4shChar *ch = sm4sh_char(w, atk);
    if (ch->nvl <= AURA_GROUP || ch->vl[AURA_GROUP].per < 8) return 1.0F;
    f32 lo = sm4sh_vl(w, atk, ch, AURA_GROUP, 0), hi = sm4sh_vl(w, atk, ch, AURA_GROUP, 1);
    f32 p0 = sm4sh_vl(w, atk, ch, AURA_GROUP, 2), p1 = sm4sh_vl(w, atk, ch, AURA_GROUP, 3), p2 = sm4sh_vl(w, atk, ch, AURA_GROUP, 4);
    f32 mid = sm4sh_vl(w, atk, ch, AURA_GROUP, 5), top = sm4sh_vl(w, atk, ch, AURA_GROUP, 6), bot = sm4sh_vl(w, atk, ch, AURA_GROUP, 7);
    f32 p = atk->fighter.percent, a;
    if (p <= p0) a = lo;
    else if (p < p1) a = lo + (mid - lo) * ((p - p0) / (p1 - p0));
    else if (p < p2) a = mid + (hi - mid) * ((p - p1) / (p2 - p1));
    else a = hi;
    return a > top ? top : a < bot ? bot : a;
}

// --- Little Mac's power meter, Cloud's Limit gauge -------------------------------------------------------------------------------------------
// Both fill by the percent a hit adds to their owner (x 1) and by the damage their owner's hits deal (Little Mac x 0.3, Cloud x 0.4), up to
// 100 (meter_littlemac_fill: Fox's jabs 2.1, 1.05, 1.848 -> 4.998; Mac's 2.1, 2.1, 7.35 -> +0.63, +0.63, +2.205; meter_cloud_fill: Cloud's
// 2.625, 2.1, 3.675 -> +1.05, +0.84, +1.47). Claims sm4sh.meter.littlemac-fill, sm4sh.meter.cloud-fill.
#define MAC_TAKEN 1.0F
#define MAC_DEALT 0.3F
#define CLOUD_TAKEN 1.0F
#define CLOUD_DEALT 0.4F
#define CLOUD_CHARGE 0.25F   // Limit Charge (SpecialLw's loop, 0x15C) a frame: 0.25 from its first frame (vl group 15 column 4)
#define CLOUD_CHARGE_STATUS 0x15C

static void meter_add(World *w, Entity *e, f32 v)
{
    Sm4shExt *x = sm4sh_ext(e);
    int k = meter_kind(w, e);
    if (v <= 0.0F || x->meter >= METER_MAX) return;
    x->meter += v;
    if (x->meter >= METER_MAX) {
        x->meter = METER_MAX;
        if (k == MT_CLOUD) {
            iflag(x, FLAG_LIMIT, true);
            iflag(x, FLAG_LIMIT_2, true);
        }
    }
}

// The percent a hit (or a throw) added to `vic`, credited to `atk` (a weapon's hits to its owner).
void sm4sh_meters_damage(World *w, Entity *vic, Entity *atk, f32 taken)
{
    if (taken <= 0.0F) return;
    switch (meter_kind(w, vic)) {
    case MT_LITTLEMAC: meter_add(w, vic, taken * MAC_TAKEN); break;
    case MT_CLOUD: meter_add(w, vic, taken * CLOUD_TAKEN); break;
    default: break;
    }
    if (!atk || atk == vic) return;
    switch (meter_kind(w, atk)) {
    case MT_LITTLEMAC: meter_add(w, atk, taken * MAC_DEALT); break;
    case MT_CLOUD: meter_add(w, atk, taken * CLOUD_DEALT); break;
    default: break;
    }
}

// A fighter's frame (after its status's main, as the game's frame function): Limit Charge, and the Limit spent. A special begun with the Limit up (all but
// the charge's own loop and end, which the flag's rise ends: 0x15C, 0x15D) is a Limit special; when Cloud is out of the specials again the
// gauge and the flags are down (meter_cloud_limit_n: the Limit Blade Beam (0x152, motion 0x212) from 480, gauge 100 and flag up through it,
// both 0 on 562, the Wait's first tick). Claim sm4sh.meter.cloud-limit.
#define S4ST_SPECIAL_FIRST 0x152
#define CLOUD_CHARGE_END_STATUS 0x15D
// Limit Charge's loop: 0.25 a frame, 400 frames from an empty gauge (claim sm4sh.meter.cloud-limit's research run: 590 .. 956), so the
// approximate watchdog's 300-frame cap is not its end
bool sm4sh_meters_charging(const World *w, const Entity *e)
{
    return meter_kind(w, e) == MT_CLOUD && sm4sh_cext(e)->status == CLOUD_CHARGE_STATUS;
}

s32 sm4sh_meters_tick(World *w, Entity *e)
{
    if (meter_kind(w, e) != MT_CLOUD) return -1;
    Sm4shExt *x = sm4sh_ext(e);
    const bool limit = (x->mw.iflag[FLAG_LIMIT >> 5] >> (FLAG_LIMIT & 31)) & 1u;
    if (x->status == CLOUD_CHARGE_STATUS) {
        // the frame it fills, the charge ends (SpecialLwEnd on that frame: meter_cloud_limit_n 408; the status's own test of the flag,
        // cloud.mscsb script_2302, would see it a frame later)
        meter_add(w, e, CLOUD_CHARGE);
        if (x->meter >= METER_MAX) return CLOUD_CHARGE_END_STATUS;
    }
    else if (limit && x->status >= S4ST_SPECIAL_FIRST && x->status != CLOUD_CHARGE_END_STATUS) x->limit_used = 1;
    else if (x->limit_used && x->status < S4ST_SPECIAL_FIRST) {
        x->limit_used = 0;
        x->meter = 0.0F;
        iflag(x, FLAG_LIMIT, false);
        iflag(x, FLAG_LIMIT_2, false);
    }
    return -1;
}

// Reborn: the meter is empty again (meter_littlemac_fill: 8.46 -> 0 on the Rebirth's first tick, with the percent).
void sm4sh_meters_rebirth(World *w, Entity *e)
{
    if (meter_kind(w, e) == MT_NONE) return;
    Sm4shExt *x = sm4sh_ext(e);
    x->meter = 0.0F;
    x->limit_used = 0;
    iflag(x, FLAG_LIMIT, false);
    iflag(x, FLAG_LIMIT_2, false);
}

// Cloud's Limit forms: while the Limit is up, a special's motion is the one after it in his motion table (SpecialN 0x211 -> 0x212, the
// Limit Blade Beam; SpecialS1 0x215 -> 0x216 ... SpecialHi2Landing 0x22B -> 0x22C: each named special motion is followed by an unnamed one with
// its own game script). His MSC asks for the plain motion either way (cloud.mscsb script_2251: 0x211 / 0x213), so the choice is the game's
// code; meter_cloud_limit_n: SpecialN with the Limit up plays 0x212 (end frame 82, SpecialN's animation). Claim sm4sh.meter.cloud-limit.
// (Finishing Touch, the down special with the Limit up, is the MSC's own choice: script_2295, motions 0x234 / 0x235.)
#define CLOUD_LIMIT_MOTION_FIRST 0x211
#define CLOUD_LIMIT_MOTION_LAST 0x22B
s32 sm4sh_meter_motion(const World *w, const Entity *e, s32 kind)
{
    if (kind < CLOUD_LIMIT_MOTION_FIRST || kind > CLOUD_LIMIT_MOTION_LAST || ((kind - CLOUD_LIMIT_MOTION_FIRST) & 1) || meter_kind(w, e) != MT_CLOUD) return kind;
    const Sm4shExt *x = sm4sh_cext(e);
    return (x->mw.iflag[FLAG_LIMIT >> 5] >> (FLAG_LIMIT & 31)) & 1u ? kind + 1 : kind;
}
