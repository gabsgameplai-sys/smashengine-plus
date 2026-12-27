// brawl_ft_wario.c — Wario's specials (brawl_uniq.h): Chomp (0x112 open, 0x117 hold, 0x118 end, 0x119 / 0x11A bite, 0x11B bite end,
// 0x11C.. eat), Wario Bike (0x113 start, 0x121.. mount, ride, wheelie, dismount; the bike is a weapon, brawl_art_wario.c), Corkscrew (0x114,
// 0x12E jump) and Wario Waft (0x115, the charge in LA-Basic 65). The classes are ft_wario.rel's (module 110 in our dumps,
// ftWarioStatusUniqProcess*; wnWarioBike*) and sora_melee.rel's. Read with tools/brawl_lift.py, checked against the Dolphin probe
// (tests/brawl/sp_wario_*). Constants: brawl_article.c kWarioParams (claim brawl.wario.params).
#include "brawl_uniq.h"

#include "brawl_article_int.h"
#include "brawl_fighter.h"
#include "brawl_kirby_copy.h"
#include "brawl_fxevent.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"

enum {
    WA_N_OPEN = 0x112, WA_S_START = 0x113, WA_HI_START = 0x114, WA_LW = 0x115, WA_N_HOLD = 0x117, WA_N_END = 0x118, WA_N_BITE_START = 0x119,
    WA_N_BITE = 0x11A, WA_N_BITE_END = 0x11B, WA_HI_JUMP = 0x12E, WA_LW_AIR = 0x12F,
    WA_S_NOBIKE = 0x122, WA_S_ITEM = 0x123, WA_S_MOUNT = 0x121, WA_S_DRIVE = 0x124, WA_S_FIRST = 0x121, WA_S_LAST = 0x12D,
    LA_BIKE_WAIT = 67, LA_BIKE_TASK = 68,
    LA_CHARGE = 65, LA_CHARGE_LEVEL = 66,   // LA-Basic: the Waft's charge (frames) and its level
};
static bool air(const Entity *e) { return e->situation == SM_AIR; }

static void bike_count(World *w, Entity *e);
static void s_escape_launch(World *w, Entity *e);
static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static Entity *ent(World *w, s32 i) { return i >= 0 && i < w->nentities ? &w->entities[i] : NULL; }

// --- Chomp ---------------------------------------------------------------------------------------------------------------

static Entity *victim(World *w, Entity *e)
{
    Entity *v = ent(w, brawl_ext(e)->catch_victim);
    return v && v->game == SM_GAME_BRAWL ? v : NULL;   // (another game's fighter held: its own game answers for it)
}

// ref: ftWarioCommon::notifyEventLink (0x80A62B10) case 8: a catch into the victim's action 204 (Bitten_Wario_Start) while in SpecialNOpen or
// SpecialNHold goes to SpecialNBiteStart (the victim must not be bigger than Wario: not simulated)
static s32 wa_catch_status(World *w, Entity *g, s32 action)
{
    (void)w;
    s32 st = brawl_kirby_copy_own_status(g);   // (Kirby's copy: the status as Wario numbers it)
    return action == 0xCC && (st == WA_N_OPEN || st == WA_N_HOLD) ? WA_N_BITE_START : -1;
}

// ref: ftWarioCommon::notifyEventLink case 15 (the victim's clatter ran out: its script's 0F 03 15): SpecialNBiteEnd
static bool wa_link_event(World *w, Entity *g, Entity *v, s32 event)
{
    (void)v;
    s32 st = brawl_kirby_copy_own_status(g);
    if (event != 15) return false;
    if (st == WA_N_BITE_START || st == WA_N_BITE) brawl_change_status(w, g, WA_N_BITE_END);   // (the request is served within the tick: the probe)
    return true;
}

// ref: ftWarioStatusUniqProcessSpecialNBite::execStatus (0x80A61B14): in the bite loop (0x11A) A or B pressed plays the motion at IC 4002 for
// IC 4003 frames (RA-Basic 4 counts them down)
static void bite_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    bool press = (x->pad.trigger & (brawl_button_mask(0) | brawl_button_mask(1))) != 0;
    s32 n = x->ra_int[4] - 1;
    if (press) {
        x->rate = icf(w, e, 4002);
        n = (s32)icf(w, e, 4003);
    }
    if (n <= 0) x->rate = 1.0F;
    x->ra_int[4] = n;
}

// ref: ftWarioStatusUniqProcessSpecialNBiteEnd::initStatus (0x80A61D8C): Link.sendEventNodes(0, event 16): the victim goes to Bitten_Wario_End
static void bite_end_init(World *w, Entity *e)
{
    Entity *v = victim(w, e);
    if (v && brawl_cext(v)->captured_by == entity_index(w, e) && brawl_cext(v)->status != 0xCE) brawl_ext(v)->pending_status = 0xCE;
}

// ref: ...SpecialNBite::exitStatus (0x80A61C8C) / SpecialNBiteEnd::exitStatus (0x80A61E98): leaving for anything but the next bite status (or
// Catch_Cut) cuts the catch: the victim is let go
static void bite_exit(World *w, Entity *e, s32 status, s32 next)
{
    if (status == WA_N_BITE_START || status == WA_N_BITE) {
        if (next == WA_N_BITE || next == WA_N_BITE_END || next == 0x3B) return;
    }
    Entity *v = victim(w, e);
    if (v && brawl_cext(v)->captured_by == entity_index(w, e) && brawl_cext(v)->status >= 0xCC && brawl_cext(v)->status <= 0xCE)
        brawl_change_status(w, v, v->situation == SM_GROUND ? BST_WAIT : BST_FALL);
    brawl_ext(e)->catch_victim = -1;
}

// --- Chomp eats the bike -----------------------------------------------------------------------------------------------------

// ref: ftWarioStatusUniqProcessSpecialNOpen::execFixPos (0x80A61528): an eatable item in the Chomp's area (the area enabled by initStatus, item contacts
// of kind 3) goes into Wario's hands (ItemManage.haveItem) and the status changes to SpecialNEat, 0x11D..0x120 by the item's flags: the dropped bike is the
// 0x11F (RA-Basic 5 = 287, "one item held") of the probe's sp_wario_bike_eat. The area's shape was not read: the bike counts as touched in a box in front
// of him (0..22 across, 0..16 up; the probe's contact was 12.5 across and 4 up). The eat's own script runs 23 frames, then SpecialNEat's useItem
// (execFixPosCounter, RA-Bit 19): the item is gone and nothing is healed or hurt (the probe: 40% before and after; the item's flags have neither
// 0x8000, the damaging ones). Claim brawl.wario.bike-eat.
#define WA_N_EAT_ONE 0x11F
#define WA_EAT_FRAMES 23

static void chomp_eat_check(World *w, Entity *e)
{
    Entity *it = brawl_wbike_item(w, e);
    if (!it || e->sm.frame < 2) return;
    f32 lr = (f32)e->posture.facing;
    f32 dx = (it->posture.pos.x - e->posture.pos.x) * lr, dy = it->posture.pos.y - e->posture.pos.y;
    if (dx < 0.0F || dx > 22.0F || dy < 0.0F || dy > 16.0F) return;
    brawl_wbike_item_eaten(w, it, false, v3(e->posture.pos.x - 2.0F * lr, e->posture.pos.y + 13.0F, e->posture.pos.z));
    brawl_change_status(w, e, WA_N_EAT_ONE);
}

static void eat_exec(World *w, Entity *e)
{
    Entity *it = brawl_wbike_item(w, e);
    if (!it) return;
    f32 lr = (f32)e->posture.facing;
    if ((s32)e->sm.frame >= WA_EAT_FRAMES) brawl_wbike_item_eaten(w, it, true, v3(0.0F, 0.0F, 0.0F));
    else brawl_wbike_item_eaten(w, it, false, v3(e->posture.pos.x - 2.0F * lr, e->posture.pos.y + 13.0F, e->posture.pos.z));
}

// --- Corkscrew (ftWarioStatusUniqProcessSpecialHiStart / SpecialHiJump) ------------------------------------------------------

// The Corkscrew's constants: the data header's word 33, read raw (`[m110:8c60()+8]`): +0 the stop speed's x scale, +4 the gravity speed's drop, +8 its
// acceleration, +12 the stick's x past which the start turns, +16 the degrees the rise leans per unit of stick x, +20 / +24 the fall special's
// stop speed (x, y)
static f32 hi(World *w, Entity *e, int k) { return icf(w, e, 4060 + k); }

// ref: ftWarioStatusUniqProcessSpecialHiStart::initStatus (0x81086234): the ground (6) or air (10) special kinetic type; the stop energy's x
// speed times word 33 +0, the gravity energy's speed y plus +4 and its acceleration +8 (the air start drops by 0.9 and then rises by 0.01 a frame
// until the jump: the gravity energy is off in the ground start, its speed kept)
static void hi_start_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    brawl_change_kinetic(w, e, air(e) ? 10 : 6);
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP], *g = &x->en[BRAWL_KE_GRAVITY];
    st->speed[0] = st->speed[0] * hi(w, e, 0);
    g->speed[1] = g->speed[1] + hi(w, e, 1);
    g->accel[1] = hi(w, e, 2);
}

// ref: ...SpecialHiStart::exitStatus (0x8108644C): into the jump the facing turns to the stick when it is past word 33 +12
static void hi_start_exit(World *w, Entity *e, s32 next)
{
    if (next != WA_HI_JUMP) return;
    f32 sx = brawl_ext(e)->pad.stick[0];
    if (sm_absf(sx) >= hi(w, e, 3) && (sx < 0.0F ? -1 : 1) != e->posture.facing) e->posture.facing = -e->posture.facing;
}

// ref: ...SpecialHiJump::initStatus (0x81086684): the root motion in the air turned by an angle (kinetic type 18; the motion energy's +0x3c), minus
// word 33 +16 degrees a unit of the stick's x
static void hi_jump_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    brawl_change_kinetic(w, e, 18);
    f32 sx = x->pad.stick[0], deg = (sx < 0.0F ? -1 : 1) == e->posture.facing ? hi(w, e, 4) * sx : 0.0F;
    x->en[BRAWL_KE_MOTION].stable[0] = -(0.017453292F * deg);
}

// ref: ...SpecialHiJump::exitStatus (0x81086878): into Fall_Special the kinetic type 50 (the motion energy to rest) and the stop energy (mode 22)
// at (word 33 +20 x lr, +24), enabled; the Fall_Special's own kinetic sums them (gravity from the y, control from the x)
static void hi_jump_exit(World *w, Entity *e, s32 next)
{
    if (next != 0x10) return;
    BrawlExt *x = brawl_ext(e);
    x->en[BRAWL_KE_MOTION].speed[0] = x->en[BRAWL_KE_MOTION].speed[1] = 0.0F;
    brawl_energy_reset(e, BRAWL_KE_STOP, 22, hi(w, e, 5) * (f32)e->posture.facing, hi(w, e, 6), 0.0F);
}

// The Fall_Special after the Corkscrew: the wind and jostle energies are off (what the kinetic type 50 of the jump's exit switches off; the probe's
// flags, which the status change's own kinetic would turn on again, so this runs after the Fall_Special's init)
static bool wa_init_common(World *w, Entity *e, s32 status)
{
    (void)w;
    BrawlExt *x = brawl_ext(e);
    if (status == 0x10 && x->prev_status == WA_HI_JUMP) x->en_on &= ~((1u << BRAWL_KE_WIND) | (1u << BRAWL_KE_JOSTLE));
    return false;
}

// --- Wario Waft (ftWarioStatusUniqProcessSpecialLw) -------------------------------------------------------------------------

// The charge (ftWarioCommon::processUpdate, 0x80A6282C; ftWarioCommon::onActivate): LA-Basic 65 counts the frames since the match began (not in
// hitlag, not in the Waft itself, 0x115 or its air twin 0x12F), at most word 34 int +0 seconds; LA-Basic 66 is the level: 1 from int +4 seconds,
// 2 from int +8, 3 at the top (LA-Bit 63 up then; the effect is the fighter's own). The words are the raw ints of data header word 34 (`[m110:8c60()+12]`)
static s32 lw_i(World *w, Entity *e, int k) { return (s32)brawl_ic_basic_i(w, e, 24004 + k); }
static f32 lw_f(World *w, Entity *e, int k) { return icf(w, e, 4083 + k); }   // +0xc .. +0x1c: the power and the boost factors

static void wa_update(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    bike_count(w, e);
    if (x->la_bit[64 / 32] >> (64 % 32) & 1) return;   // (LA-Bit 64: the Final Smash form / modes without the charge)
    s32 st = x->status, top = lw_i(w, e, 0) * 60, c = x->la_int[LA_CHARGE];
    // (the probe's power says the game counts one frame more than we do from the first: onActivate's zero is followed by an update the same tick the
    // match's first one here comes after; claim brawl.wario.charge-start)
    if (st != WA_LW && st != WA_LW_AIR) c += c == 0 ? 2 : 1;
    s32 level;
    if (c >= top) {
        level = 3;
        c = top;
        if (!((x->la_bit[63 / 32] >> (63 % 32)) & 1)) brawl_gfx_common_flash(w, e, 39);   // ref: reqCommon(39), once as the bit goes up (claim brawl.wario.waft-flash)
        x->la_bit[63 / 32] |= 1u << (63 % 32);
    } else {
        level = c >= lw_i(w, e, 2) * 60 ? 2 : c >= lw_i(w, e, 1) * 60 ? 1 : 0;
    }
    x->la_int[LA_CHARGE] = c;
    x->la_int[LA_CHARGE_LEVEL] = level;
}

// ref: ...SpecialLw::initStatus (0x81086AA0): the attack's power times the charge: level 1 grows from 1 to word 34 +12 between int +4 and +8 seconds
// of charge, level 2 from 1 to +16 between int +8 and +0; the top level and no charge leave it 1 (the script's hitboxes differ with the level)
static void lw_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    s32 c = x->la_int[LA_CHARGE], level = x->la_int[LA_CHARGE_LEVEL];
    f32 mul = 1.0F;
    if (level == 1) {
        s32 r = c > lw_i(w, e, 2) * 60 ? lw_i(w, e, 2) * 60 : c;
        f32 span = (f32)(lw_i(w, e, 2) - lw_i(w, e, 1)), at = (f32)(r - lw_i(w, e, 1) * 60);
        mul = 1.0F + (lw_f(w, e, 0) - 1.0F) * (at / (60.0F * span));
    } else if (level == 2) {
        s32 r = c > lw_i(w, e, 0) * 60 ? lw_i(w, e, 0) * 60 : c;
        f32 span = (f32)(lw_i(w, e, 0) - lw_i(w, e, 2)), at = (f32)(r - lw_i(w, e, 2) * 60);
        mul = 1.0F + (lw_f(w, e, 1) - 1.0F) * (at / (60.0F * span));
    }
    x->atk_mul_status = mul;   // (Attack.setPowerMul: the Waft's attacks only here; the exit puts it back)
}

// ref: ...SpecialLw::execStatus (0x81086CDC): once the script raises RA-Bit 17 (the fart goes off) a level 2 or 3 charge lifts Wario: into the air
// with gravity energy y word 34 +20 .. +24 (level 2, by the charge between int +8 and +0) or +28 (level 3), the air kinetic type 10
static void lw_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!((x->ra_bit[0] >> 17) & 1)) return;
    // (the air twin of the subaction raises RA-Bit 17 again as it takes over mid-motion; the game's execStatus lifts once: RA-Bit 18 is the mark)
    if ((x->ra_bit[0] >> 18) & 1) {
        x->ra_bit[0] &= ~(1u << 17);
        return;
    }
    s32 level = x->la_int[LA_CHARGE_LEVEL], c = x->la_int[LA_CHARGE];
    f32 vy = 0.0F;
    bool boost = level >= 2;
    if (level == 2) {
        s32 r = c > lw_i(w, e, 0) * 60 ? lw_i(w, e, 0) * 60 : c;
        r -= lw_i(w, e, 2) * 60;
        if (r < 0) r = 0;
        vy = lw_f(w, e, 2) + (f32)r / (60.0F * (f32)(lw_i(w, e, 0) - lw_i(w, e, 2))) * (lw_f(w, e, 3) - lw_f(w, e, 2));
    } else if (level >= 3) {
        vy = lw_f(w, e, 4);
    }
    if (boost) {
        brawl_set_situation(w, e, SM_AIR);
        x->correct = 5;
        brawl_change_kinetic(w, e, 10);
        x->en[BRAWL_KE_GRAVITY].speed[1] = vy;
    }
    x->ra_bit[0] &= ~(1u << 17);
    x->ra_bit[0] |= 1u << 18;
}

// ref: ...SpecialLw::exitStatus (0x81086F64): the charge is spent, the power back to 1
static void lw_exit(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->la_int[LA_CHARGE] = 0;
    x->la_int[LA_CHARGE_LEVEL] = 0;
    x->atk_mul_status = 1.0F;
    x->la_bit[63 / 32] &= ~(1u << (63 % 32));
    brawl_gfx_common_remove(w, e, 39);
}

// --- Wario Bike (the rider's side: ftWarioStatusUniqProcessSpecialS*; the bike itself is brawl_art_wario.c) -------------------------------------------

static Entity *bike_of(World *w, Entity *e)
{
    Entity *a = brawl_owner_article(w, e, 0);
    return a && brawl_art(a)->code == BRAWL_ARTC_WBIKE ? a : NULL;
}

// ref: ftWarioStatusUniqProcessSpecialS::initStatus (0x81084BF4): a bike item in reach is picked up (0x123, not simulated); without a bike to
// ride (one still out, or the last one lost fewer than IC 24003 (180) frames ago) the special does nothing (0x122); else the bike is made
// (0x121). LA-Basic 67 counts the frames since the last bike (ftWarioCommon::processUpdate)
static void s_start_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (bike_of(w, e) || x->la_int[LA_BIKE_WAIT] < brawl_ic_basic_i(w, e, 24003)) {
        brawl_change_status(w, e, WA_S_NOBIKE);
    } else {
        x->la_int[LA_BIKE_WAIT] = 0;
        brawl_change_status(w, e, WA_S_MOUNT);
    }
    x->la_bit[65 / 32] &= ~(1u << (65 % 32));
}

// ref: ...SpecialSStart::exitStatus (0x81085680) into Drive: the bike gets the rider's speed (Link event 1109) and goes to Drive
static void s_mount_exit(World *w, Entity *e, s32 next)
{
    if (next != WA_S_DRIVE) return;
    Entity *a = bike_of(w, e);
    if (a) brawl_wbike_event(w, a, 1109, 0.0F, 0.0F);
    brawl_set_situation(w, e, SM_AIR);   // (Situation.setKind(2): the rider is no longer standing)
}

// ref: ...SpecialSDrive::execStatus (0x8108591C): the riding motion's frame leans with the bike's pitch (45 level, 0..90)
static void s_drive_exec(World *w, Entity *e)
{
    Entity *a = bike_of(w, e);
    if (!a) return;
    f32 f = 45.0F + brawl_cart(a)->ra_float[8];
    brawl_set_motion_frame(w, e, f < 0.0F ? 0.0F : f > 90.0F ? 90.0F : f);
}

// ref: ...SpecialSWheelie::execStatus (0x81085a78): the wheelie's motion (488) frame follows the bike's pitch (45 level, 0..135)
static void s_wheelie_exec(World *w, Entity *e)
{
    Entity *a = bike_of(w, e);
    if (!a) return;
    f32 f = 45.0F - brawl_cart(a)->ra_float[8];
    brawl_set_motion_frame(w, e, f < 0.0F ? 0.0F : f > 135.0F ? 135.0F : f);
}

// ref: ...SpecialSDrive::initStatus (0x81085858): the riding motion (487) at rate 0, then its execStatus
static void s_drive_init(World *w, Entity *e)
{
    brawl_change_motion(w, e, 487, 0.0F, 0.0F);
    s_drive_exec(w, e);
}

// ref: ...SpecialSCommon::execFixPos (0x810850A8): the rider takes the bike's place and facing
static void s_follow(World *w, Entity *e)
{
    Entity *a = bike_of(w, e);
    if (!a) return;
    e->posture.pos = a->posture.pos;
    e->posture.facing = a->posture.facing;
}

// ref: ftWarioCommon::notifyEventLink (0x80A62B10), the events the bike sends (Link.sendEventParents(3, ...)): its status changes become his
// (2104 Drive, 2105 Wheelie, 2106 TurnStart, 2107 TurnLoop, 2108 TurnEnd, 2110 Bump; 2109 / 2111 Down with the motions in RA-Basic 0 / 1), 2113 asks IC 23176
// (his rank: 0), 2114 reverses his controller (the bump), 2115 holds him for the hit's frames
void brawl_wario_bike_event(World *w, Entity *e, s32 event, s32 *reply)
{
    BrawlExt *x = brawl_ext(e);
    switch (event) {
    case 2104: brawl_change_status(w, e, WA_S_DRIVE); break;
    case 2105: brawl_change_status(w, e, 0x125); break;
    case 2106: brawl_change_status(w, e, 0x127); break;
    case 2107: brawl_change_status(w, e, 0x128); break;
    case 2108: brawl_change_status(w, e, 0x129); break;
    case 2109: x->ra_int[0] = x->ra_int[1] = 493; brawl_change_status(w, e, 0x12C); break;
    case 2110: if (x->status < WA_S_FIRST || x->status > WA_S_LAST || x->status == 0x12B || x->status == 0x12C) break;   // (Link.isLink(6): a rider who has left the bike hears nothing)
        x->ra_int[0] = 496, x->ra_int[1] = 503; brawl_change_status(w, e, 0x12C); break;   // (the lifted code says 0x126; the probe's rider is in 0x12C at once, sp_wario_bike_knockoff)
    case 2111: if (x->status == 0x12B) break;   // (the rider who is leaving the bike answers nothing: SpecialSEscape unlinked it)
        x->ra_int[0] = 496, x->ra_int[1] = 503; brawl_change_status(w, e, 0x12C); break;
    case 2113: if (reply) *reply = brawl_ic_basic_i(w, e, 23176); break;
    default: break;
    }
}

// Wario's script (0F 03 index event) to the parent of link 6, the bike: 1110 (he jumps off) and the like
bool brawl_wario_to_bike(World *w, Entity *e, s32 index, s32 event)
{
    if (brawl_char(w, e)->base.kind != 0x15 || index != 6) return false;
    Entity *a = bike_of(w, e);
    if (a) brawl_wbike_event(w, a, event, 0.0F, 0.0F);
    return true;
}

// ref: ftWarioStatusUniqProcessSpecialSStart::checkDamage (0x810854A4, shared by the riding statuses 0x121..0x12D): while the bike is linked the hit's knockback
// is compared with word 32's +0xC (IC 4010, 30) and +0x8 (IC 4009, 60): up to the first the hit is taken as damage and hitlag alone; below the second too,
// but the bike is sent event 1113 (it bumps: status 11, the rider falls off into SpecialSDown); from the second up the damage reaction is the normal one
// (the rider leaves: exitStatus sends 1114; not traced). Probe sp_wario_bike_knockoff (Fox's forward smash, knockback about 45; a jab, 15 less,
// is taken and he rides on). Claim brawl.wario.bike-damage.
bool brawl_wario_rider_hit(World *w, Entity *e, const BrawlDamage *d)
{
    if (brawl_char(w, e)->base.kind != 0x15) return false;
    s32 st = brawl_ext(e)->status;
    if (st < WA_S_FIRST || st > WA_S_LAST || st == 0x12C || st == WA_S_NOBIKE || st == WA_S_ITEM) return false;
    Entity *a = bike_of(w, e);
    if (!a) return false;
    if (d->knockback <= icf(w, e, 4010)) return true;
    if (d->knockback >= icf(w, e, 4009)) return false;
    brawl_wbike_event(w, a, 1113, (f32)d->hitlag, 0.0F);
    return true;
}

// ftWarioCommon::processUpdate: LA-Basic 67 counts while no bike is out
static void bike_count(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!bike_of(w, e)) x->la_int[LA_BIKE_WAIT]++;
}

// --- the statuses ----------------------------------------------------------------------------------------------------------

static bool wa_init(World *w, Entity *e, s32 status)
{
    switch (status) {
    case WA_N_BITE_END: bite_end_init(w, e); return true;
    case WA_HI_START: hi_start_init(w, e); return true;
    case WA_HI_JUMP: hi_jump_init(w, e); return true;
    case WA_LW: lw_init(w, e); return true;
    case WA_S_START: s_start_init(w, e); return true;
    case WA_S_DRIVE: s_drive_init(w, e); return true;
    default: return false;
    }
}

static bool wa_exec(World *w, Entity *e, s32 status)
{
    switch (status) {
    case WA_N_BITE: bite_exec(w, e); return true;
    case WA_N_OPEN: case WA_N_HOLD: chomp_eat_check(w, e); return false;
    case WA_N_EAT_ONE: eat_exec(w, e); return false;
    case WA_LW: lw_exec(w, e); return true;
    case WA_S_DRIVE: s_drive_exec(w, e); return true;
    case 0x125: s_wheelie_exec(w, e); return true;
    default: return false;
    }
}

// ref: ftWarioStatusUniqProcessSpecialSEscape::execFixPosCounter (m110:0x81085BDC): once the script (SpecialSEscape, frame 10) raises RA-Bit 17 Wario leaves
// the bike: his place moves by his hip node's offset from the top node (the pose he has taken on the bike), the bike is told 1111 (it goes to Down) and is
// unlinked, the situation turns to the air with kinetic type 10, the stop energy at IC 4011 along his facing and the gravity energy at IC 4012 (the pair is
// turned by half the bike's pitch: the rider thrown off a pitched bike goes along its slope), the correct (map) mode 5. Claim brawl.wario.bike-escape.
static void s_escape_launch(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    Entity *a = bike_of(w, e);
    f32 lr = (f32)e->posture.facing, pitch = a ? brawl_cart(a)->ra_float[8] : 0.0F;
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, e, m);
    const BrawlChar *c = brawl_char(w, e);
    if (c->hipn >= 0 && (u32)c->hipn < nb) {
        // (the bike's carry has put him on it as of this frame's move: the offset is added to its place)
        Vec3 base = a ? a->posture.pos : e->posture.pos;
        e->posture.pos.x = base.x + (m[c->hipn].m[3][0] - e->posture.pos.x);
        e->posture.pos.y = base.y + (m[c->hipn].m[3][1] - e->posture.pos.y);
    }
    f32 half = a ? 0.5F * pitch : 0.0F;
    if (a) brawl_wbike_event(w, a, 1111, 0.0F, 0.0F);
    f32 sn, cs;
    brawl_sincos_rad(0.017453292F * (-half * lr), &sn, &cs);
    f32 vx = icf(w, e, 4011) * lr, vy = icf(w, e, 4012);
    brawl_set_situation(w, e, SM_AIR);
    brawl_change_kinetic(w, e, 10);
    x->en[BRAWL_KE_STOP].speed[0] = vx * cs - vy * sn;
    x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
    x->en[BRAWL_KE_GRAVITY].speed[1] = vx * sn + vy * cs;
    x->correct = 5;
    x->ra_bit[0] = (x->ra_bit[0] & ~(1u << 17)) | (1u << 18);   // (18: the link is cut: the bike no longer carries him)
}

static bool wa_fixpos(World *w, Entity *e, s32 status)
{
    // (SpecialSEscape's counter: after the frame's script raised RA-Bit 17, before the next frame's energies move him)
    if (status == 0x12B) {
        if ((brawl_ext(e)->ra_bit[0] >> 17) & 1) s_escape_launch(w, e);
        return true;
    }
    if (status >= WA_S_DRIVE && status <= WA_S_LAST && status != 0x12B && status != 0x12C) {
        s_follow(w, e);
        return true;
    }
    return false;
}

// Kinetic type 100, the bike's air start (m110:cb44, ftWario's changeKinetic override): gravity from the summed speed's y with the acceleration
// -word32 +0 (0.06) and the fall limit word32 +4 (1.5); the stop energy (mode 6, braking by IC 3030) from the summed speed's x (claim brawl.wario.air-start)
static bool wa_kinetic(World *w, Entity *e, s32 type, const f32 sum[2], s32 prev)
{
    (void)prev;
    if (type != 100) return false;
    BrawlExt *x = brawl_ext(e);
    brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sum[1]);
    x->en[BRAWL_KE_GRAVITY].accel[1] = -icf(w, e, 4040);
    x->en[BRAWL_KE_GRAVITY].stable[1] = icf(w, e, 4041);
    brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, sum[0], 0.0F);
    x->en_on |= 1u << BRAWL_KE_DAMAGE;
    return true;
}

static bool wa_exit(World *w, Entity *e, s32 status, s32 next)
{
    switch (status) {
    case WA_N_BITE_START: case WA_N_BITE: case WA_N_BITE_END: bite_exit(w, e, status, next); return true;
    case WA_HI_START: hi_start_exit(w, e, next); return true;
    case WA_HI_JUMP: hi_jump_exit(w, e, next); return true;
    case WA_LW: lw_exit(w, e); return true;
    case WA_S_MOUNT: s_mount_exit(w, e, next); return true;
    default: return false;
    }
}

const BrawlUniq kBrawlUniqWario = { .kind = 0x15, .init = wa_init, .exec = wa_exec, .exit = wa_exit, .fixpos = wa_fixpos, .catch_status = wa_catch_status,
                                    .link_event = wa_link_event, .init_common = wa_init_common, .update = wa_update, .kinetic = wa_kinetic };
