// ult_damage_slip.inc — the trip (SLIP) hits. Included by ult_damage.c before set_damage_status.
//
// A hit on a standing fighter can put it in SLIP_DAMAGE (135: the common status plays slip_down, no hitstun, intangible) or, from a box of the slip
// attribute (collision_attr_slip: Wario's Waft), in SLIP (134) with no damage, event or stop at all. The game decides in main's C++ (not read); the rule below is a fit of the traces
// (claims ult.hit.slip-attr, ult.hit.slip-draw, ult.hit.slip-disable):
//   - the victim stands on the floor (not in a damage or lying status), the hit is not a tumble and does not lift it (launch speed y 0 or below: ult.hit.slip-lift);
//   - a box with a trip rate of 1 or more always trips (Wario's Waft, trip 1; Pichu's grab-release electric box, trip 1);
//   - any other box trips by a draw against common.prc slip_damage_rate_min + (max - min) / 2 (+ the box's trip rate); the traced run feeds the draw (oracle dmg_slip);
//   - SLIP_DAMAGE's init sets the instance int NO_DAMAGE_SLIP_FRAME to slip_damage_disable_frame (60), which counts down once a tick, and no SLIP_DAMAGE is drawn while it is above 0.
// ref: lua2cpp_common status_SlipDamage (the init), status_pre_SlipDamage

#include "ult_lua_int.h"

static u32 slip_nd_id(bool *ok)
{
    return ult_lua_cval("FIGHTER_INSTANCE_WORK_ID_INT_NO_DAMAGE_SLIP_FRAME", ok);
}

// Once a tick: the no-slip count goes down (it is set by SLIP_DAMAGE's init).
void ult_slip_tick(World *w, Entity *e)
{
    (void)w;
    bool ok = false;
    u32 id = slip_nd_id(&ok);
    s32 n = 0;
    if (ok && ult_wk_get_int(ult_ext(e), id, &n) && n > 0) (void)ult_wk_set_int(ult_ext(e), id, n - 1);
}

// A slip-attribute box (Wario's Waft) on a standing victim: SLIP (134), taken before the damage code (no damage, no event, no stop). True when it tripped it.
static bool slip_attr_hit(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (e->situation != SM_GROUND || damage_status(x->status) || lying_status(x->status) || w->rules.no_trips) return false;
    if (!ult_lua_has(w, e, 134) && !ult_lua_common_has(w, e, 134)) return false;
    ult_change_status(w, e, 134);
    return true;
}

// The status the hit puts the standing victim in (SLIP_DAMAGE 135), or 0.
static s32 slip_hit_status(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const UltDamageLog *l = &x->dlog;
    if (l->source != SM_HSRC_HIT || e->situation != SM_GROUND || l->level >= 3 || damage_status(x->status) || lying_status(x->status)) return 0;
    if (l->attacker < 0 || l->attacker >= w->nentities || l->hitbox < 0 || l->hitbox >= SM_HITBOXES) return 0;
    const Entity *atk = &w->entities[l->attacker];
    f32 trip = atk->hit.hb[l->hitbox].trip;
    const s32 st = 135;
    if (!ult_lua_has(w, e, st) && !ult_lua_common_has(w, e, st)) return 0;
    if (w->rules.no_trips) return 0;
    {
        bool ok = false;
        u32 id = slip_nd_id(&ok);
        s32 n = 0;
        if (ok && ult_wk_get_int(x, id, &n) && n > 0) return 0;
    }
    if (trip >= 1.0F) return st;
    // (a hit that lifts the victim does not draw: every trip of the traces launches flat (damage speed y 0: Pichu's forward tilt at 361, Toon Link's spin at 180), and Ken's heavy down
    // tilt (angle 55, trip rate 0.3) put a standing Fox in DAMAGE three times out of three (sp_ken_w1231_dtilt_trip 442 / 572 / 702, 7 percent + 0.3 each); the 2026-12-31 playtest's
    // Ken note tripped him in ours. Claim ult.hit.slip-lift)
    if (l->speed[1] > 0.0F) return 0;
    f32 p = trip + cp(w, e, "slip_damage_rate_min") + 0.5F * (cp(w, e, "slip_damage_rate_max") - cp(w, e, "slip_damage_rate_min"));
    u32 fed = 0;
    // (a play run: only a box with a trip rate draws. The game asks isSlipDamage for 2 of the 925 hits on a standing fighter in the suite's traces that the sim would ask for, so the base
    // rate alone would trip far too often; which hits ask is not known: claim ult.hit.slip-draw)
    bool hit = oracle(w, e, "dmg_slip", &fed, sizeof fed) ? fed != 0 : (trip > 0.0F && (f32)rng_gameplay(w, entity_index(w, e), "ult.hit.slip", 1000) < p * 1000.0F);
    return hit ? st : 0;
}
