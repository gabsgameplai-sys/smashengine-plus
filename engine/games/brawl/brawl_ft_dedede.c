// brawl_ft_dedede.c — King Dedede's specials (brawl_uniq.h): Inhale (0x112 start, 0x117 loop, 0x118 end, the swallow 0x119 / 0x11A, the
// eating and spitting 0x11B..0x128), Waddle Dee Toss (0x113, the pickup 0x129), Super Dedede Jump (0x114, the jump 0x12A, the landing 0x12B,
// the ceiling 0x12C, the turn 0x12E) and Jet Hammer (0x115, the hold 0x12F, the walk and jump 0x130..0x136, the release 0x137).
// The classes are ft_dedede.rel's (module 117 in our dumps, ftDededeStatusUniqProcess*) and sora_melee.rel's ftDededeTransactor / wnDededeStarmissile.
// Read with tools/brawl_lift.py (docs/porting/brawl.md step 4), checked against the Dolphin probe (tests/brawl/sp_dedede_*). The constants are
// IC-Basic 4000+ / 24000+ (kDededeParams, brawl_article.c; claim brawl.dedede.params).
#include "brawl_uniq.h"

#include <string.h>

#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_kirby_copy.h"
#include "brawl_env.h"
#include "brawl_fxevent.h"
#include "brawl_fighter.h"
#include "brawl_hit.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"
#include "brawl_damage.h"
#include "brawl_swallow.h"
#include "brawl_sound.h"

enum {
    DD_N = 0x112, DD_S = 0x113, DD_HI = 0x114, DD_LW = 0x115, DD_FINAL = 0x116, DD_N_LOOP = 0x117, DD_N_END = 0x118, DD_N_SWALLOW = 0x119,
    DD_N_SWALLOW2 = 0x11A, DD_S_PICKUP = 0x129, DD_HI_JUMP = 0x12A, DD_HI_LAND = 0x12B, DD_HI_CEIL = 0x12C, DD_HI_FAIL = 0x12D, DD_HI_TURN = 0x12E,
    DD_LW_HOLD = 0x12F, DD_LW_WALK = 0x130, DD_LW_TURN = 0x131, DD_LW_JSQUAT = 0x132, DD_LW_JUMP = 0x133, DD_LW_FALL = 0x134, DD_LW_LAND = 0x135,
    DD_LW_ATK_A = 0x136, DD_LW_ATK = 0x137,
};

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static s32 ici(World *w, Entity *e, s32 ic) { return brawl_ic_basic_i(w, e, ic); }
static bool air(const Entity *e) { return e->situation == SM_AIR; }
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_set(BrawlExt *x, int n, bool v)
{
    if (v) x->ra_bit[n / 32] |= 1u << (n % 32);
    else x->ra_bit[n / 32] &= ~(1u << (n % 32));
}

static void sum_speed(const BrawlExt *x, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    for (int i = BRAWL_KE_MOTION; i <= BRAWL_KE_STOP; i++)
        if ((x->en_on >> i) & 1) {
            out[0] += x->en[i].speed[0];
            out[1] += x->en[i].speed[1];
        }
}

// --- Jet Hammer -----------------------------------------------------------------------------------------------------

// ref: wnDededeJethammer's hold actions (lr 0x8108EC30 / 0x8108ECBC, 0x8108EE30 / 0x8108EEC0; probe sp_dedede_jet_*): the rocket-hammer model (ef_dedede 3, the
// charged one 4) on the owner's node 20 and its flame particles (12, charged 13) on node 11, requested by the article and following the fighter's model;
// they end when the hold does or the charge reaches its maximum (the article's action or motion changes). Claim brawl.dedede.jet-effects.
static void jet_fx(World *w, Entity *fl, u32 idx, s32 node)
{
    brawl_art_effect(w, fl, (0x21u << 16) | idx, node, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, true, true);
}

static void jet_fx_end(World *w, Entity *fl, u32 idx)
{
    f32 f[2] = { 0.0F, 0.0F };
    s32 iv[2] = { (s32)((0x21u << 16) | idx), 0 };
    brawl_gfx_event(w, fl, 0x11150000u, f, iv, 2);
}

// ref: ftDededeStatusUniqProcessSpecialJetHammer::initStatus (0x81081C04): the walk (0x130) starts its control energy (mode 11) at the speed the
// fighter had, at most IC 4032, multiplier 1; the turn (0x131) reverses the facing and stops everything; the release (0x137) adds the charge to its
// attacks' power (RA-Basic 1 frames of charge x IC 4033) unless the hold had reached its maximum (RA-Bit 18). The flame article's node events
// (Link.sendEventNodes 2104 / 2105 / 2116) and the sounds are presentation.
static void jet_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    // the flame article follows the move: its action is the status less 0x12E (hold 1 ... release 9; the probe's item state)
    if (status >= DD_LW_HOLD && status <= DD_LW_ATK) {
        Entity *fl = brawl_owner_article(w, e, 1);
        if (fl) {
            brawl_art_change_status(w, fl, status - 0x12E);
            // (its subaction: the action's own number plus one; the release after a full charge is 12)
            brawl_art_change_motion(w, fl, status == DD_LW_ATK ? (ra_bit(x, 18) ? 12 : 10) : status - 0x12E + 1);
            // (the effects start with the first of the hold's actions the article enters, in the air the landing's, and end with the release)
            BrawlArtExt *xa = brawl_art(fl);
            if (status != DD_LW_ATK && !xa->la_int[7]) {
                xa->la_int[7] = 1;
                jet_fx(w, fl, 3, 20);
                jet_fx(w, fl, 12, 11);
            } else if (status == DD_LW_ATK) {
                static const u32 kHold[4] = { 3, 12, 4, 13 };
                for (u32 i = 0; i < 4; i++) jet_fx_end(w, fl, kHold[i]);
            }
        }
    }
    // ref: initStatus 0x81081C04, statuses 0x12F / 0x135: the hold's own sound (982), once (RA-Bit 21; the handle in RA-Basic 5). The sounds are cosmetic
    // events; the probe: 982 on the hold's first tick, 983 at the maximum. Claim brawl.dedede.jet-sounds.
    if ((status == DD_LW_HOLD || status == DD_LW_LAND) && !ra_bit(x, 21)) {
        brawl_sound_play(w, e, 982);
        ra_set(x, 21, true);
    }
    switch (status) {
    case DD_LW_WALK: {
        f32 s[2];
        sum_speed(x, s);
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 11, s[0] > icf(w, e, 4032) ? icf(w, e, 4032) : s[0], 0.0F);
        x->ctrl_mul = 1.0F;
        x->ctrl_add = 0.0F;
        break;
    }
    case DD_LW_TURN:
        e->posture.facing = -e->posture.facing;
        for (int i = 0; i < BRAWL_KE_COUNT; i++) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
        break;
    case DD_LW_ATK:
        if (!ra_bit(x, 18)) x->atk_add_status = (f32)x->ra_int[1] * icf(w, e, 4033);
        break;
    default: break;
    }
}

// ref: ...SpecialJetHammer::execStatus (0x81081FA4): in the walk the control energy's speed is IC 4032 x the facing; once the hold has reached its
// maximum (RA-Bit 18) the fighter takes 1% (RA-Basic 4 counts them) every IC 24007 frames while its percent is under IC 24008.
static void jet_exec(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == DD_LW_ATK) return;
    // ref: m117:ff50 (0x810825BC), at the end of execStatus: at the maximum charge the hold's sound is stopped and the full-charge one (983) starts, once (RA-Bit 22)
    if (ra_bit(x, 18) && !ra_bit(x, 22)) {
        brawl_sound_stop(w, e, 982);
        brawl_sound_play(w, e, 983);
        ra_set(x, 22, true);
    }
    if (status == DD_LW_WALK) {
        x->en[BRAWL_KE_CONTROL].speed[0] = icf(w, e, 4032) * (f32)e->posture.facing;
        x->en[BRAWL_KE_CONTROL].speed[1] = 0.0F;
    }
    if (ra_bit(x, 18)) {
        if (!ra_bit(x, 19)) {
            ra_set(x, 20, true);
            ra_set(x, 19, true);
            Entity *fl = status == DD_LW_HOLD ? brawl_owner_article(w, e, 1) : NULL;
            if (fl) {   // (the hold's full-charge flame; the article's frame counts on before it is read, so it starts a frame early)
                brawl_art_change_motion(w, fl, 3);
                brawl_art(fl)->frame = -1.0F;
                jet_fx_end(w, fl, 3);
                jet_fx_end(w, fl, 12);
                jet_fx(w, fl, 4, 20);
                jet_fx(w, fl, 13, 11);
            }
        }
        if (e->fighter.percent < (f32)ici(w, e, 24008)) {
            x->ra_int[3]++;
            if (x->ra_int[3] >= ici(w, e, 24007)) {
                x->ra_int[4]++;
                e->fighter.percent += 1.0F;
                x->ra_int[3] = 0;
            }
        }
    }
}

// --- Super Dedede Jump ----------------------------------------------------------------------------------------------

// ref: ftDededeStatusUniqProcessSpecialSuperJump::initStatus (0x8108096C): the control energy (mode 11, multiplier 1) at the speed the fighter had, at
// most IC 4020, and the gravity energy at -IC 4021 (a rise of 0.5) accelerating -IC 4022, on in the air only.
static void hi_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 11, s[0] > icf(w, e, 4020) ? icf(w, e, 4020) : s[0], 0.0F);
    x->ctrl_mul = 1.0F;
    x->ctrl_add = 0.0F;
    brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, -icf(w, e, 4021));
    x->en[BRAWL_KE_GRAVITY].accel[1] = -icf(w, e, 4022);
    if (air(e)) x->en_on |= 1u << BRAWL_KE_GRAVITY;
    else x->en_on &= ~(1u << BRAWL_KE_GRAVITY);
}

// ref: ...SpecialSuperJump::execStatus (0x80080BB8): the control energy's speed is the stick x times IC 4020; gravity only in the air
static void hi_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->en[BRAWL_KE_CONTROL].speed[0] = x->pad.stick[0] * icf(w, e, 4020);
    x->en[BRAWL_KE_CONTROL].speed[1] = 0.0F;
    if (air(e)) x->en_on |= 1u << BRAWL_KE_GRAVITY;
    else x->en_on &= ~(1u << BRAWL_KE_GRAVITY);
}

// ref: ...SpecialSuperJumpJump::initStatus (0x81080DD4): the rise: gravity at IC 4024 (x IC 4026 in the air) less |stick x| x IC 4025, accelerating
// -IC 4027; the stop energy (mode 22) holds the drift at the stick x times IC 4023; the control energy goes off; RA-Bit 17 counts the rise's frames
static void hi_jump_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 sx = x->pad.stick[0];
    f32 f29 = icf(w, e, 4024);
    if (air(e)) f29 = icf(w, e, 4024) * icf(w, e, 4026);
    brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, f29 - sm_absf(sx) * icf(w, e, 4025));
    x->en[BRAWL_KE_GRAVITY].accel[1] = -icf(w, e, 4027);
    brawl_ke_reset(w, e, BRAWL_KE_STOP, 22, sx * icf(w, e, 4023), 0.0F);
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    st->accel[0] = st->accel[1] = 0.0F;
    st->stable[0] = sx * icf(w, e, 4023);
    st->stable[1] = 0.0F;
    st->brake[0] = st->brake[1] = 0.0F;
    st->limit[0] = sx * icf(w, e, 4023);
    st->limit[1] = 0.0F;
    x->en_on &= ~(1u << BRAWL_KE_CONTROL);
    ra_set(x, 17, true);
    ra_set(x, 21, false);
}

// ref: ...SpecialSuperJumpJump::execStatus (0x8108113C) and ...Turn::execStatus (0x81081A7C): after IC 24004 frames of the rise (RA-Basic 1) the
// gravity energy starts over at the speed the fighter has (the fall), RA-Bit 21 asks the action script to change the kinetic type
static void hi_jump_exec(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (!ra_bit(x, 17)) return;
    x->ra_int[1]++;
    if (x->ra_int[1] > ici(w, e, 24004)) {
        if (status == DD_HI_JUMP) {
            f32 s[2];
            sum_speed(x, s);
            brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, s[1]);
        }
        ra_set(x, 17, false);
        ra_set(x, 21, true);
    }
}

// ref: ...SpecialSuperJumpJump::exitStatus (0x8108141C): into the landing, the ceiling or the turn the facing is set from RA-Bit 16
static void hi_jump_exit(Entity *e, s32 next)
{
    BrawlExt *x = brawl_ext(e);
    if (next == DD_HI_LAND || next == DD_HI_CEIL || next == DD_HI_TURN) e->posture.facing = ra_bit(x, 16) ? -1 : 1;
}

// --- Waddle Dee Toss ------------------------------------------------------------------------------------------------

// ref: ftDededeStatusUniqProcessSpecialWaddledeeThrow::initStatus (0x810827B8): a flick of the stick at the start (a smash input: |x| >= 0.8 within 7 frames of
// crossing it, the common parameters at +0x18 / +0x1c / +0x20) throws harder (RA-Bit 20); the facing follows the stick; the minion is picked unless the last
// throw was not a Dee (LA-Basic 65 throws are Dee: IC 24003): a draw over Dee IC 4015, Doo IC 4016 and Gordo IC 4017 less IC 3506 x IC 4019 (the Gordo as
// an item, weight IC 4018, needs the item switch for it on: not modelled); the aim starts at IC 4012 degrees
static void waddle_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 sx = x->pad.stick[0];
    if (sm_absf(sx) >= 0.8F && (f32)x->pad.flick[0] < 7.0F) ra_set(x, 20, true);
    if (sx != 0.0F) e->posture.facing = sx < 0.0F ? -1 : 1;   // (Posture.setStickLR(0): to the side the stick is on)
    if (x->la_int[65] > 0) {
        x->ra_int[0] = 0;
        x->la_int[65]--;
    } else {
        f32 e1 = -0.0F * icf(w, e, 4019) + icf(w, e, 4017);
        f32 e3 = (e1 + (icf(w, e, 4015) + icf(w, e, 4016))) * brawl_randf(w, e, "dedede_type");
        s32 r = e3 < icf(w, e, 4015) ? 0 : e3 < icf(w, e, 4015) + icf(w, e, 4016) ? 1 : 2;
        if (r != 0) x->la_int[65] = ici(w, e, 24003);
        x->ra_int[0] = r;
    }
    x->ra_float[4] = icf(w, e, 4012);
    // ref: the same initStatus (0x810827B8): not for the Gordo; with LA-Basic 64 minions out at the cap (IC 24002) the oldest that can be taken is sent away and
    // RA-Bit 24 lets the script make the new one (without it the throw makes none)
    if (x->ra_int[0] != 3 && x->la_int[64] >= ici(w, e, 24002) && brawl_dedede_expel(w, e)) ra_set(x, 24, true);
}

// ref: ...SpecialWaddledeeThrow::exitStatus (0x81083184): see brawl_dedede_release
static void waddle_exit(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (x->ra_int[0] == 3 || !ra_bit(x, 23)) return;
    brawl_dedede_release(w, e, ra_bit(x, 18));
    if (ra_bit(x, 18)) ra_set(x, 22, true);
    ra_set(x, 23, false);
    ra_set(x, 19, false);
}

// ref: ...SpecialWaddledeeThrow::execStatus (0x81082C74): the aim by the stick's y: down, from IC 4012 less (IC 4012 - IC 4013, or IC 4012 + |...| if IC 4013
// < 0) times |y|; up, IC 4012 + (IC 4014 - IC 4012) x y; negative angles go round (+360)
static void waddle_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 sy = x->pad.stick[1], f30;
    if (sy < 0.0F) {
        f32 f31 = icf(w, e, 4013) < 0.0F ? icf(w, e, 4012) + sm_absf(icf(w, e, 4013)) : icf(w, e, 4012) - icf(w, e, 4013);
        f30 = icf(w, e, 4012) - f31 * sm_absf(sy);
    } else {
        f30 = icf(w, e, 4012);
        if (sy > 0.0F) f30 = icf(w, e, 4012) + (icf(w, e, 4014) - icf(w, e, 4012)) * sm_absf(sy);
    }
    if (f30 < 0.0F) f30 += 360.0F;
    x->ra_float[4] = f30;
}

// --- Picking a minion up (SpecialSGet, 0x129) -------------------------------------------------------------------------

// ref: ftDededeWaddledeePickTransactorImpl::check / pickup (m117:11f00, 11fc0): a Waddle Dee or Doo in reach (m117:11bc0) makes the item pick-up (an A press with an item
// in reach) start 0x129 instead of the Item_Pickup_Light; claim brawl.dedede.pickup
static bool dd_pick_ready(World *w, Entity *e)
{
    return brawl_dedede_pick_target(w, e) != NULL;
}

// ref: ...SpecialWaddledeeThrowPickup::initStatus (0x81083450): the minion found (LA-Basic 67 its kind 51, 68 its id) is linked to his hand and held (m117:209c8), RA-Bit 23
static void pick_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    Entity *m = brawl_dedede_pick_target(w, e);
    if (m && brawl_dedede_take(w, e, m)) ra_set(x, 23, true);
}

// ref: ...SpecialWaddledeeThrowPickup::execFixPos (0x810836D4): once the script's RA-Bit 19 is up (frame 15) the held minion is thrown along the aim (event 2106: IC 4010 at
// RA-Float 4); ::exitStatus (0x8108380C): leaving with it still held lets it go (event 2107: it falls)
static void pick_fixpos(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!ra_bit(x, 19)) return;
    if (ra_bit(x, 23)) brawl_dedede_shoot(w, e, 4, 2);
    ra_set(x, 19, false);
    ra_set(x, 23, false);
}

static void pick_exit(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!ra_bit(x, 23)) return;
    brawl_dedede_release(w, e, true);
    ra_set(x, 23, false);
}

// --- Inhale ---------------------------------------------------------------------------------------------------------

static Entity *victim_of(World *w, Entity *e)
{
    s8 v = brawl_ext(e)->catch_victim;
    return v >= 0 && v < w->nentities && w->entities[v].kind == SM_KIND_FIGHTER && w->entities[v].game == SM_GAME_BRAWL ? &w->entities[v] : NULL;
}

// ref: ftDededeTransactor / Fighter::notifyEventLink (m117:94dc) case 8, the catch: in SpecialN (0x112) or its loop (0x117) a caught fighter no larger than
// Dedede (its external scale <= his posture scale) takes him to SpecialNSwallow (0x119) with the mouth node (id 300) held; a larger one is not caught
// (dd_can_catch: none is, at normal size) and anything else gets the common Catch_Pull
static s32 dd_catch_status(World *w, Entity *g, s32 action)
{
    s32 st = brawl_kirby_copy_own_status(g);   // (Kirby's copy: in Dedede's numbers)
    if (action != 208 || (st != DD_N && st != DD_N_LOOP)) return -1;
    return DD_N_SWALLOW;
}

static bool dd_can_catch(World *w, const Entity *g, const Entity *v)
{
    // (the posture scale of the other fighter, soExternalValueAccesser::getScl, against his own; every fighter in the game is 1.0 at normal size, the probe
    // inhaled Fox, Bowser, Donkey Kong, Ganondorf and Pikachu alike. A Mega Mushroom's giant is not modelled.)
    (void)w;
    (void)g;
    (void)v;
    return true;
}

// ref: ftDededeStatusUniqProcessSpecialNSwallow::initStatus (0x80AA2838): the catch boxes off in 0x119; the whole body intangible in 0x11A
static void swallow_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == DD_N_SWALLOW) memset(x->catch_box, 0, sizeof x->catch_box);
    else brawl_hit_set_body(w, e, 2);
}

// ref: ...SpecialNSwallow::execStatus (0x80AA28E8): at RA-Bit 24 (frame 10) the swallowed fighter is told to vanish (link event 54)
static void swallow_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!ra_bit(x, 24)) return;
    Entity *v = victim_of(w, e);
    if (v) brawl_swallow_event(w, v, 54, 0.0F, 0.0F, 0);
    ra_set(x, 24, false);
}

// ref: ...SpecialNSwallow::exitStatus (0x80AA2990): into the eating (283, 289) the swallowed fighter is told it is down (event 19); into 0x11A nothing;
// anywhere else the hold is cut and the body back
static void swallow_exit(World *w, Entity *e, s32 next)
{
    Entity *v = victim_of(w, e);
    if (next == DD_N_SWALLOW2) return;
    if (next == 283 || next == 289) {
        if (v) brawl_swallow_event(w, v, 19, 0.0F, 0.0F, 0);
        return;
    }
    if (v) {
        brawl_change_status(w, v, v->situation == SM_GROUND ? BST_WAIT : BST_FALL);
        brawl_ext(e)->catch_victim = -1;
    }
    brawl_hit_set_body(w, e, 0);
}

// the Fighter::notifyEventLink events a swallowed fighter sends (m117:94dc): 20 it reached the mouth, 24 it struggles
static void dd_link_event(World *w, Entity *e, Entity *from, s32 event, f32 a, f32 b)
{
    BrawlExt *x = brawl_ext(e);
    (void)from;
    switch (event) {
    case 20:
        brawl_change_status(w, e, DD_N_SWALLOW2);
        break;
    case 9:
        // ref: m117:94dc case 9, the held fighter got out: while eating (0x11B..0x126) the hold is cut and Dedede goes to Wait or Fall; in the spit it is let go
        // only before the star is out (RA-Bit 22)
        s32 st = brawl_kirby_copy_own_status(e);
        if (st >= 283 && st <= 294) {
            x->catch_victim = -1;
            brawl_change_status(w, e, e->situation == SM_GROUND ? BST_WAIT : BST_FALL);
        } else if (st == 0x128 && !ra_bit(x, 22)) {
            x->catch_victim = -1;
            brawl_change_status(w, e, e->situation == SM_GROUND ? BST_WAIT : BST_FALL);
        }
        break;
    case 24:
        x->ra_float[6] = a;
        x->ra_float[7] = b;
        ra_set(x, 23, true);
        break;
    default: break;
    }
}

// ref: ftDededeStatusUniqProcessSpecialNSpit::initStatus (0x80AA1874): the victim's handle (RA-Basic 9) for the Throw Applier
static void spit_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->ra_int[9] = x->catch_victim;
    x->ra_int[10] = x->ra_int[11] = 0;
    (void)w;
}

// ref: ...SpecialNSpit::execFixPos (0x80AA1928): once the script has made the star (RA-Bit 21) RA-Bit 22 says it has gone, and the swallowed fighter is
// sent into it (link event 23 with the star's handle, RA-Basic 4)
static void spit_fixpos(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!ra_bit(x, 21)) return;
    ra_set(x, 22, true);
    ra_set(x, 21, false);
    Entity *v = victim_of(w, e);
    if (v) brawl_swallow_event(w, v, 23, 0.0F, 0.0F, x->ra_int[4]);
}

// ref: ...SpecialNSpit::exitStatus (0x80AA1A20): without the star out (RA-Bit 22) the hold is cut
static void spit_exit(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (ra_bit(x, 22)) return;
    Entity *v = victim_of(w, e);
    if (v) brawl_change_status(w, v, v->situation == SM_GROUND ? BST_WAIT : BST_FALL);
    x->catch_victim = -1;
}

// ref: ftDededeStatusUniqProcessSpecialNEat::initStatus (0x80AA1B1C), by the status less 283: 1 (284) the gravity energy up at IC 4003; 3 (286) the walk (the
// motions {485, 484, 483} at the posture scale x IC 4002 of the full walk); 5 (288) the jump (setJump); 7 and 8 (290, 291) the gravity down at IC 4003; 10 and
// 11 (293, 294) the turn: the facing reversed and every speed cleared. The cases 0 and 6 (283, 289) cancel the translucency. Damage.setReactionMul(IC 4007)
// (the knockback it takes while holding) is not modelled.
static const s32 kEatWalk[3] = { 485, 484, 483 };

// ref: ...SpecialNEat::setJump (0x80AA21CC): the control energy (multiplier IC 4004) at the speed it had times IC 3014 plus the stick times IC 3012, all times IC 4004
// and held to IC 3015; the gravity energy up at the speed it had times IC 3142 plus the jump constant (IC 3013, the short hop's IC 3016 with RA-Bit 6, the item
// jump's IC 3013 x IC 3454 with RA-Bit 10) times IC 4004
static void eat_set_jump(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    f32 vx = (s[0] * icf(w, e, 3014) + icf(w, e, 3012) * x->pad.stick[0]) * icf(w, e, 4004);
    f32 cap = icf(w, e, 3015);
    if (sm_absf(vx) > cap) vx = vx < 0.0F ? -cap : cap;
    f32 vy;
    if (ra_bit(x, 10)) vy = s[1] * icf(w, e, 3142) + icf(w, e, 3013) * icf(w, e, 3454);
    else if (ra_bit(x, 6)) vy = s[1] * icf(w, e, 3142) + icf(w, e, 3016);
    else vy = s[1] * icf(w, e, 3142) + icf(w, e, 3013);
    brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, vx, 0.0F);
    x->ctrl_mul = icf(w, e, 4004);
    brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, vy * icf(w, e, 4004));
}

static void eat_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    switch (status - 283) {
    case 0: case 6: brawl_hit_set_body(w, e, 0); break;
    case 1: brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, icf(w, e, 4003)); break;
    case 3: brawl_walk_init_tab(w, e, kEatWalk, icf(w, e, 4002)); break;
    case 5:
        eat_set_jump(w, e);
        x->en_on &= ~(1u << BRAWL_KE_STOP);
        x->en[BRAWL_KE_STOP].speed[0] = x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
        break;
    case 7: case 8: brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, -icf(w, e, 4003)); break;
    case 10: case 11:
        e->posture.facing = -e->posture.facing;
        for (int i = 0; i < BRAWL_KE_COUNT; i++) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
        break;
    default: break;
    }
}

// ref: ...SpecialNEat::execStatus (0x80AA1E74): in the walk (286) the walk's speed and motion go on
static void eat_exec(World *w, Entity *e, s32 status)
{
    if (status == 286) brawl_walk_exec_tab(w, e, kEatWalk, icf(w, e, 4002));
}

// ref: ...SpecialNEat::exitStatus (0x80AA20D8): into the spit (296, 0x128) the swallowed fighter is told (event 22); anywhere but the eating
// statuses the hold is cut
static void eat_exit(World *w, Entity *e, s32 next)
{
    Entity *v = victim_of(w, e);
    if (next >= 283 && next <= 294) return;
    if (next == 296) {
        if (v) brawl_swallow_event(w, v, 22, 0.0F, 0.0F, 0);
        return;
    }
    if (v) {
        brawl_change_status(w, v, v->situation == SM_GROUND ? BST_WAIT : BST_FALL);
        brawl_ext(e)->catch_victim = -1;
    }
}


// ref: ...SpecialSuperJumpJump::initStatus / execStatus / execStop (0x81080DD4 .. 0x81081370), ...Landing::execStatus (0x8108158C, m117:ef20), ...HitCeil
// (m117:f2d8): facing left, the model's node 7 (YRotN; 6 XRotN in the landing, 5 TransN under a ceiling) is turned to y 180 degrees every
// frame (Model.setNodeRotate keeps the animation's x and z), and cleared when the status ends (clearNodeSRT).
static void flip_node(Entity *e, s16 node)
{
    if (e->posture.facing >= 0) return;
    static const f32 rot[3] = { 0.0F, 180.0F, 0.0F }, sc[3] = { 1.0F, 1.0F, 1.0F };
    brawl_node_override_ex(e, 0, node, BRAWL_NOV_RY, rot, sc);
}

static s16 flip_of(s32 status)
{
    switch (status) {
    case DD_HI_JUMP: return 7;
    case DD_HI_LAND: return 6;
    case DD_HI_CEIL: return 5;
    default: return -1;
    }
}

// --- hooks ----------------------------------------------------------------------------------------------------------

static bool dd_init(World *w, Entity *e, s32 status)
{
    switch (status) {
    case DD_N_SWALLOW: case DD_N_SWALLOW2: swallow_init(w, e, status); break;
    case 0x128: spit_init(w, e); break;
    case DD_S: waddle_init(w, e); break;
    case DD_S_PICKUP: pick_init(w, e); break;
    case 283: case 284: case 285: case 286: case 287: case 288: case 289: case 290: case 291: case 292: case 293: case 294: eat_init(w, e, status); break;
    case DD_HI: hi_init(w, e); break;
    case DD_HI_JUMP: hi_jump_init(w, e); flip_node(e, 7); break;
    case DD_HI_LAND: case DD_HI_CEIL: flip_node(e, flip_of(status)); break;
    case DD_LW: case DD_LW_HOLD: case DD_LW_WALK: case DD_LW_TURN: case DD_LW_JSQUAT: case DD_LW_JUMP: case DD_LW_FALL: case DD_LW_LAND:
    case DD_LW_ATK_A: case DD_LW_ATK:
        jet_init(w, e, status);
        break;
    default: break;
    }
    return true;
}

static bool dd_exec(World *w, Entity *e, s32 status)
{
    switch (status) {
    case DD_N_SWALLOW: swallow_exec(w, e); break;
    case DD_S: case DD_S_PICKUP: waddle_exec(w, e); break;
    case 283: case 284: case 285: case 286: case 287: case 288: case 289: case 290: case 291: case 292: case 293: case 294: eat_exec(w, e, status); break;
    case DD_HI: hi_exec(w, e); break;
    case DD_HI_JUMP: case DD_HI_TURN: hi_jump_exec(w, e, status); if (status == DD_HI_JUMP) flip_node(e, 7); break;
    case DD_HI_LAND: case DD_HI_CEIL: flip_node(e, flip_of(status)); break;
    case DD_LW: case DD_LW_HOLD: case DD_LW_WALK: case DD_LW_TURN: case DD_LW_JSQUAT: case DD_LW_JUMP: case DD_LW_FALL: case DD_LW_LAND:
    case DD_LW_ATK_A: case DD_LW_ATK:
        jet_exec(w, e, status);
        break;
    default: break;
    }
    return true;
}

static bool dd_exit(World *w, Entity *e, s32 status, s32 next)
{
    // ref: ...SpecialJetHammer::exitStatus (0x810822FC): leaving the hold's statuses (0x12F..0x136) for any other status stops its sound (RA-Basic 5's handle) when RA-Bit 21
    if ((status == DD_LW || (status >= DD_LW_HOLD && status <= DD_LW_ATK)) && !(next >= DD_LW_HOLD && next <= DD_LW_ATK_A) && ra_bit(brawl_ext(e), 21)) {
        brawl_sound_stop(w, e, 982);
        brawl_sound_stop(w, e, 983);
    }
    if (status == DD_S) {
        waddle_exit(w, e);
        return true;
    }
    if (status == DD_S_PICKUP) {
        pick_exit(w, e);
        return true;
    }
    if (status == DD_HI_JUMP) {
        hi_jump_exit(e, next);
        return true;
    }
    if (status == DD_N_SWALLOW || status == DD_N_SWALLOW2) {
        swallow_exit(w, e, next);
        return true;
    }
    if (status >= 283 && status <= 294) {
        eat_exit(w, e, next);
        return true;
    }
    if (status == 0x128) {
        spit_exit(w, e);
        return true;
    }
    return false;
}

static bool dd_fixpos(World *w, Entity *e, s32 status)
{
    if (status == DD_S_PICKUP) {
        pick_fixpos(w, e);
        return true;
    }
    if (status == 0x128) {
        spit_fixpos(w, e);
        return true;
    }
    return false;
}

static bool dd_exec_stop(World *w, Entity *e, s32 status)
{
    (void)w;
    if (flip_of(status) < 0) return false;
    flip_node(e, flip_of(status));
    return true;
}

const BrawlUniq kBrawlUniqDedede = { .kind = 0x20, .init = dd_init, .exec = dd_exec, .exit = dd_exit, .exec_stop = dd_exec_stop,
                                        .fixpos = dd_fixpos, .catch_status = dd_catch_status, .inhale_event = dd_link_event, .can_catch = dd_can_catch,
                                        .pick_ready = dd_pick_ready, .pick_status = DD_S_PICKUP };
