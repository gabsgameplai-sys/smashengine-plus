// sm4sh_meters.c — the fighters' meters Smash 4 keeps in its own code, not in the fighters' MSC (PB-W-S4-METERS): Lucario's aura, Little
// Mac's power meter, Cloud's Limit gauge. Their scripts only read them: Little Mac's neutral special takes the KO Uppercut (0x15D) when
// instance float 0x2F is 100 or more (littlemac.mscsb script_2252), Cloud's specials take their Limit forms while instance flag 0x78 is up
// (cloud.mscsb scripts 2293 .. 2302), and every fighter's init names the three (sys 0x21 selector 0x32: float 0x2F, int 0x10000083, flag
// 0x20000078). What fills them was measured in Cemu recordings (raw fighter dumps: instance floats from fighter +0x4F8, so 0x2F at +0x5B4;
// the probe's trace field sm4sh.meter), claims sm4sh.meter.*.
#include "sm4sh_game.h"
#include "sm4sh_fighters.h"
#include "sm4sh_msc_fx.h"

#include <string.h>

enum { MT_NONE, MT_LITTLEMAC, MT_CLOUD, MT_LUCARIO, MT_PIT };

static int meter_kind(const World *w, const Entity *e)
{
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return MT_NONE;
    const char *nm = sm4sh_char(w, e)->base.name;
    if (!strcmp(nm, "littlemac")) return MT_LITTLEMAC;
    if (!strcmp(nm, "cloud")) return MT_CLOUD;
    if (!strcmp(nm, "lucario")) return MT_LUCARIO;
    if (!strcmp(nm, "pit") || !strcmp(nm, "pitb")) return MT_PIT;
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

// The Limit's look, the game's meter code's effect requests at the fill (meter_cloud_limit_s's effect log, 408; callers 0x02C2BD08, 0x0277F2CC,
// 0x0277F350, no script): the aura 0x337000F following joints 3 (size 1.8), 23, 17, 9 and 5 (3 along, 1.35) and 19 (1.5) while the Limit is up,
// the burst 0x337000E on joint 0. Ended with the Limit (OFF_KIND). Before, the full gauge drew nothing (the 2026-12-28 playtest's 194401_cloud
// notes 1 and 3; claim sm4sh.meter.cloud-limit-fx). The full gauge's 60-tick sign (0x3370013, EffCloudLimitgaugeMax 20 over joint 0) is not
// asked: ours drew it small and folding edge-on where the game's stands whole (divergence sm4sh.meter.cloud-limit-max-sign)
#define CLOUD_FX_AURA 0x0337000Fu
#define CLOUD_FX_BURST 0x0337000Eu
static void cloud_fx(World *w, Entity *e, u32 op, u32 id, s32 joint, f32 ox, f32 oy, f32 size, u32 flags)
{
    u32 ev[12];
    memset(ev, 0, sizeof ev);
    const f32 z = 0.0F;
    ev[0] = op, ev[1] = id, ev[2] = (u32)joint;
    memcpy(&ev[3], &ox, 4), memcpy(&ev[4], &oy, 4), memcpy(&ev[5], &z, 4);
    memcpy(&ev[9], &size, 4);
    ev[10] = flags, ev[11] = op == S4CODE_OFF_KIND ? 0u : sm4sh_code_fx_handle((u32)w->tick, entity_index(w, e));
    sim_emit(w, e, S4_EV_CODE_FX, ev, 12);
}
static void cloud_limit_fx(World *w, Entity *e, bool on)
{
    if (!on) {
        cloud_fx(w, e, S4CODE_OFF_KIND, CLOUD_FX_AURA, 0, 0.0F, 0.0F, 0.0F, 0);
        return;
    }
    static const struct { s8 joint; f32 x, size; } kAura[] = { { 3, 0.0F, 1.8F }, { 23, 0.0F, 1.0F }, { 17, 0.0F, 1.0F }, { 9, 3.0F, 1.35F },
                                                               { 5, 3.0F, 1.35F }, { 19, 0.0F, 1.5F } };
    for (u32 i = 0; i < SM_ARRAY_COUNT(kAura); i++) cloud_fx(w, e, S4CODE_FOLLOW, CLOUD_FX_AURA, kAura[i].joint, kAura[i].x, 0.0F, kAura[i].size, 0);
    cloud_fx(w, e, S4CODE_FOLLOW, CLOUD_FX_BURST, 0, 0.0F, 0.0F, 1.0F, 0);
}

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
            cloud_limit_fx(w, e, true);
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
// The aura's end (claim sm4sh.cloud.limit-aura-end): its slots end 14 ticks after the fade's start. Each Limit special ends it: the Limit Blade Beam's
// and Climhazzard's game scripts by unk_67E8E687() (their frames 17 and 34; the game's slots end 16 ticks later: meter_cloud_limit_n 513,
// meter_cloud_limit_n_air 509, meter_cloud_limit_hi 629), so the fade starts at the command's motion frame + 2; the Limit Cross Slash's and Finishing
// Touch's effect scripts by Terminate_Graphic_Effect of the aura (frames 8 and 14) before theirs
#define CLOUD_AURA_FADE_AFTER 2.0F
#define CLOUD_GAUGE_INT 0x10000083u   // instance int: the Limit gauge effect's handle (his init names it with float 0x2F, sys 0x21 selector 0x32)
// Limit Charge's loop: 0.25 a frame, 400 frames from an empty gauge (claim sm4sh.meter.cloud-limit's research run: 590 .. 956), so the
// approximate watchdog's 300-frame cap is not its end
bool sm4sh_meters_charging(const World *w, const Entity *e)
{
    return meter_kind(w, e) == MT_CLOUD && sm4sh_cext(e)->status == CLOUD_CHARGE_STATUS;
}

// --- Pit's and Dark Pit's Guardian Orbitars -------------------------------------------------------------------------------------------------
// Their hit points are the meter (the probe's sm4sh.meter, 18 from the match start): vl group 15's first row, column 2 (the largest) and 3 (the
// regrowth a tick, 0.07, which runs whenever the hold is not: sp_pit_lw_smash 442 .. 460 +0.07 a tick from the hold's end). A melee hit on the orbitars
// during the hold (SpecialLwHold, status 0x15E) is a shield contact in the game's log: the attacker and the orbitars stop, the orbitars lose the damage
// dealt (the stale one: Fox's jabs 2.1, 1.05, 2.1; his forward smash 14.7 of the 18 left 3.3), Pit takes no damage, no knockback and no stun, only a push
// of 0.412 along the floor (braking as any), whatever the hit. A hit that empties them (not below 0) is taken whole (Ganondorf's forward smash,
// 25.2: Pit 0%, the meter 0) and the hold ends as the stop does (0x15F, sp_pit_lw_break 466 against the hit at 452). Claim sm4sh.pit.orbitar-hp.
#define PIT_HOLD_STATUS 0x15E
#define PIT_END_STATUS 0x15F
#define PIT_VL_GROUP 15u

static f32 orbitar_vl(World *w, const Entity *e, u32 col)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    return ch->nvl > PIT_VL_GROUP && ch->vl[PIT_VL_GROUP].per > col ? sm4sh_vl(w, e, ch, PIT_VL_GROUP, col) : 0.0F;
}

bool sm4sh_orbitars_up(const World *w, const Entity *e)
{
    if (meter_kind(w, e) != MT_PIT) return false;
    const Sm4shExt *x = sm4sh_cext(e);
    return x->status == PIT_HOLD_STATUS && x->meter > 0.0F;
}

// The orbitars stand 8 ahead and 8 behind him at the height of his chest (the hold's own boxes, ids 0 .. 3: x +-8, y 10.01, size 3), and a hit
// connects when its box touches within 2 of that point: the game's drains came with Fox's boxes' surfaces 1.1, 1.3, -2.0, 0.0 and 0.6 from it
// (sp_pit_lw_hit 381, 398, 414, 420, 428) and stopped at 2.3 (436), so the reach is between 1.3 and 2.3. Tier 4.
bool sm4sh_orbitars_spheres(const World *w, const Entity *e, Vec3 out[2], f32 *radius)
{
    if (meter_kind(w, e) != MT_PIT) return false;
    const f32 f = (f32)e->posture.facing, sc = sm4sh_fp(w, e, SM4SH_FP_SIZE);
    out[0] = v3_add(e->posture.pos, v3(8.0F * f * sc, 10.0F * sc, 0.0F));
    out[1] = v3_add(e->posture.pos, v3(-8.0F * f * sc, 10.0F * sc, 0.0F));
    *radius = 2.0F * sc;
    return true;
}

void sm4sh_orbitars_hit(World *w, Entity *e, f32 dealt)
{
    Sm4shExt *x = sm4sh_ext(e);
    x->meter -= dealt;
    if (x->meter < 0.0F) x->meter = 0.0F;
    // emptied: the hold's status flag 0x2100000E, which its main reads to end the hold and SpecialLwEnd's init to play the broken end
    // (motion 0x28B, 651, against the plain 0x283; sp_pit_lw_break 466; pit.mscsb script_2321, 2327)
    if (x->meter <= 0.0F) sm4sh_work_flag_set(w, e, 0x2100000Eu, true);
}

// A tick of Pit's stop: emptied, the orbitars are gone at once, the probe's shield off from the tick after the hit through its stop
// (sp_pit_lw_break 453 .. 466; the meters' own tick does not run in a stop)
void sm4sh_orbitars_stop_tick(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (!x->orbitar_up || sm4sh_orbitars_up(w, e)) return;
    e->hit.shield.active = 0;
    x->orbitar_up = 0;
}

static s32 orbitars_tick(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const f32 mx = orbitar_vl(w, e, 2);
    if (!x->orbitar_init) {
        x->orbitar_init = 1;
        x->meter = mx;
    }
    // (the hold's last tick and the tick after it grow nothing: sp_pit_lw_smash 442 3.30, 460 4.56 = 18 ticks of 0.07)
    if (x->status == PIT_HOLD_STATUS) x->orbitar_init = 2;
    else if (x->orbitar_init == 2) x->orbitar_init = 1;
    else x->meter = x->meter + orbitar_vl(w, e, 3) > mx ? mx : x->meter + orbitar_vl(w, e, 3);
    // the orbitars stand in the shield's place through the hold
    const bool up = sm4sh_orbitars_up(w, e);
    if (up) {
        e->hit.shield.active = 1;
        x->orbitar_up = 1;
    } else if (x->orbitar_up) {
        e->hit.shield.active = 0;
        x->orbitar_up = 0;
    }
    if (x->status == PIT_HOLD_STATUS && x->meter <= 0.0F && !x->stopped) {
        x->orbitar_init = 1;   // (a broken pair grows from the end's first tick: sp_pit_lw_break 466 .. 504 = 38 ticks of 0.07)
        return PIT_END_STATUS;
    }
    return -1;
}

s32 sm4sh_meters_tick(World *w, Entity *e)
{
    if (meter_kind(w, e) == MT_PIT) return orbitars_tick(w, e);
    if (meter_kind(w, e) != MT_CLOUD) return -1;
    Sm4shExt *x = sm4sh_ext(e);
    const bool limit = (x->mw.iflag[FLAG_LIMIT >> 5] >> (FLAG_LIMIT & 31)) & 1u;
    if (x->status == CLOUD_CHARGE_STATUS) {
        // the frame it fills, the charge ends (SpecialLwEnd on that frame: meter_cloud_limit_n 408; the status's own test of the flag,
        // cloud.mscsb script_2302, would see it a frame later)
        meter_add(w, e, CLOUD_CHARGE);
        if (x->meter >= METER_MAX) return CLOUD_CHARGE_END_STATUS;
    }
    else if (limit && x->status >= S4ST_SPECIAL_FIRST && x->status != CLOUD_CHARGE_END_STATUS) {
        if (!x->limit_used) x->limit_used = 1, x->limit_fade_frame = 0.0F;
        // the aura fades CLOUD_AURA_FADE_AFTER frames after the Limit special's unk_67E8E687, the Limit still up (claim sm4sh.cloud.limit-aura-end)
        if (x->limit_used == 1 && x->limit_fade_frame > 0.0F && x->frame >= x->limit_fade_frame) {
            x->limit_used = 2;
            cloud_limit_fx(w, e, false);
        }
    }
    else if (x->limit_used && x->status < S4ST_SPECIAL_FIRST) {
        // (the fall the special left him in falls to his plain fall speed: the FallSpecial after the Limit Climhazzard brakes from the
        // Limit's 1.848 by his air brake 0.009 a frame to 1.68, meter_cloud_limit_hi 644 ..; ours kept 1.848, its setup read while the flag
        // was up. Claim sm4sh.meter.cloud-limit-buffs)
        const f32 fall = sm4sh_fp(w, e, SM4SH_FP_FALL_SPEED);
        x->limit_used = 0;
        x->meter = 0.0F;
        iflag(x, FLAG_LIMIT, false);
        iflag(x, FLAG_LIMIT_2, false);
        cloud_limit_fx(w, e, false);
        Sm4shEnergy *g = &x->en[S4_KE_GRAVITY];
        if (g->stable[1] == fall) {
            g->stable[1] = sm4sh_fp(w, e, SM4SH_FP_FALL_SPEED);
            g->accel[1] = -sm4sh_fp(w, e, SM4SH_FP_GRAVITY);
        }
    }
    // The gauge's handle: Limit Charge's main asks for the gauge only while instance int 0x10000083 is 0 and keeps the handle there
    // (cloud.mscsb script_2301); the game's meter code, which owns the gauge from then on, lets it go with the charge. Kept, every charge
    // after the first showed no gauge (playtest 2026-12-28 194401_cloud notes 1 and 4). Claim sm4sh.meter.cloud-gauge-model.
    if (x->status != CLOUD_CHARGE_STATUS && sm4sh_work_int(w, e, CLOUD_GAUGE_INT)) sm4sh_work_int_set(w, e, CLOUD_GAUGE_INT, 0);
    return -1;
}

// Reborn: the meter is empty again (meter_littlemac_fill: 8.46 -> 0 on the Rebirth's first tick, with the percent).
void sm4sh_meters_rebirth(World *w, Entity *e)
{
    if (meter_kind(w, e) == MT_NONE) return;
    Sm4shExt *x = sm4sh_ext(e);
    if (meter_kind(w, e) == MT_PIT) {   // (the orbitars are whole again)
        x->orbitar_init = 0;
        return;
    }
    if (meter_kind(w, e) == MT_CLOUD && ((x->mw.iflag[FLAG_LIMIT >> 5] >> (FLAG_LIMIT & 31)) & 1u)) cloud_limit_fx(w, e, false);
    x->meter = 0.0F;
    x->limit_used = 0;
    iflag(x, FLAG_LIMIT, false);
    iflag(x, FLAG_LIMIT_2, false);
}

// Cloud's Limit buffs: while the Limit is up (flag 0x78) his movement fields are scaled by vl group 16, one row per field (column 0 the field's id
// 0x3000000 | k, column 2 the factor): walk 1.15 (fields 1, 2, 3, the ground friction 7), dash and run 1.1 (8 .. 11), air acceleration and speed 1.2
// (20 .. 22), air friction 1.15 (23), gravity and fall speed 1.1 (24, 25). meter_cloud_limit_s: his dash 1.98 and run 2.167 against 1.8 / 1.97, the
// run's animation 1.1 faster; meter_cloud_limit_n_air: the Limit jump's fall. Before, the full gauge changed nothing but the specials (the
// 2026-12-28 playtest's "no effect at full Limit", 194401_cloud note 3). The ids are read as floats (50331649 has no exact f32), so the rows'
// fields are listed here in the table's order (Tier 3, sm4shtool vl cloud). Claim sm4sh.meter.cloud-limit-buffs
#define CLOUD_BUFF_GROUP 16
static const u8 kCloudBuffField[] = { 1, 2, 3, 7, 8, 9, 10, 11, 20, 21, 22, 23, 24, 25 };
f32 sm4sh_meters_fp(const World *w, const Entity *e, u32 field)
{
    const Sm4shExt *x = sm4sh_cext(e);
    if (!((x->mw.iflag[FLAG_LIMIT >> 5] >> (FLAG_LIMIT & 31)) & 1u) || field > 25 || meter_kind(w, e) != MT_CLOUD) return 1.0F;
    const Sm4shChar *c = sm4sh_char(w, e);
    if (CLOUD_BUFF_GROUP >= c->nvl || c->vl[CLOUD_BUFF_GROUP].per < 3) return 1.0F;
    const u32 per = c->vl[CLOUD_BUFF_GROUP].per;
    for (u32 r = 0; r < sizeof kCloudBuffField && (s32)r < c->vl[CLOUD_BUFF_GROUP].count; r++)
        if (kCloudBuffField[r] == field) return sm4sh_vl(w, e, c, CLOUD_BUFF_GROUP, r * per + 2);
    return 1.0F;
}

// Cloud's Limit specials' unk_67E8E687() (only in their game scripts: the Limit Blade Beam's at frame 17, the Limit Climhazzard's at 34,
// Finishing Touch's at 26, the Limit Cross Slash's third strike's): the aura fades two frames on (claim sm4sh.cloud.limit-aura-end)
void sm4sh_meters_limit_end(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (meter_kind(w, e) != MT_CLOUD || x->limit_used != 1 || x->limit_fade_frame > 0.0F) return;
    x->limit_fade_frame = x->frame + CLOUD_AURA_FADE_AFTER;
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
