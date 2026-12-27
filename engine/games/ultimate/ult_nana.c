// ult_nana.c — the Ice Climbers' Nana on the interpreted statuses (research/ultimate/status_interpreter.md section 20c).
//
// Nana is the PARTNER body of a Popo player (ult_players.c): a fighter object of her own (fighter kind nana: her vl.prc, motion list and lua2cpp_nana), driven by
// the core's generic follow (Popo's input nana_delay = 6 frames late; param_private of the leader's vl.prc) and the rules here. What the Switch shows of her
// (the probe lists the second fighter object after the players': tests/ultimate/sp_popo_art.txt, sp_popo_move.txt):
//   - the entrance: DEMO, then ENTRY with entry_l_nana / entry_r_nana; on the second ENTRY record she stands nana_pos_x_offset (-3) x Popo's facing from him
//     and jostle_data_nana max_pos_z (3.8) behind (z -3.8), where she stays (claim ult.nana.place);
//   - the controller: her pad is Popo's delayed, shown as a CPU's (the record's buttons / stick are the ones her step used);
//   - the two never push each other (the jostle solve skips a leader and its partner).
// Not simulated (divergence ult.nana.follow): the game's own follow AI (the desync and warp rules param_private names: nana_opt_dst, nana_warp_sync_dst, ...).
#include <string.h>

#include "sm_player.h"
#include "ult_fighters.h"
#include "ult_lua_int.h"
#include "ult_status.h"
#include "ult_work.h"

#define ULT_NANA_HI_PARTNER 484   // FIGHTER_POPO_STATUS_KIND_SPECIAL_HI_PARTNER
#define ULT_NANA_HI_JUMP_PARTNER 485   // FIGHTER_POPO_STATUS_KIND_SPECIAL_HI_JUMP_PARTNER
#define ULT_NANA_COUPLE 481   // FIGHTER_POPO_STATUS_KIND_SPECIAL_S_PARTNER
#define ULT_NANA_CLIFF_COMP_PARTNER 487   // FIGHTER_POPO_STATUS_KIND_SPECIAL_HI_CLIFF_COMP_PARTNER (488 CLIFF_PULL_PARTNER, 489 CLIFF_COMP)
#define OBJID(k) (0x50000001u + (u32)(k))   // the interpreter's battle object id of an entity (ult_lua_int.h LUA_OBJID)

static bool nana_follows_in(s32 st);
#define ULT_NANA_AI_JUMP_ABOVE 10.0F   // (a guess: claim ult.nana.far-ai)

bool ult_is_nana(const World *w, const Entity *e)
{
    return e->kind == SM_KIND_FIGHTER && e->fighter.role == SM_BODY_PARTNER && !strcmp(ult_char(w, e)->base.name, "nana");
}

// The leader's param_private value (the Ice Climbers' own: nana_* are in popo's vl.prc).
static f32 lead_param(World *w, const Entity *lead, const char *name) { return ult_vl(w, lead, "param_private", name); }

// Whether Nana's jostle area overlaps Popo's in the Belay's flight, as the jostle module judged it from the state the last tick left (claim ult.nana.belay-depth). Along y: Popo on the
// ground, her above his box (the box top and her rhombus top: 16 + 8.5, the first record that missed it is 28.9 up, the last that hit 23.8); both in the air, the two within
// BELAY_AIR_REACH (the traced misses start at 23.2 apart, the hits end at 21.6: the standard rhombus tops add up to 16.8 only, so the reach is a fit, not found).
#define BELAY_AIR_REACH 22.4F
static bool nana_overlaps(const Entity *lead, const Entity *nana)
{
    const UltExt *xl = ult_cext(lead), *xn = ult_cext(nana);
    f32 yl = lead->posture.pos_prev.y, yn = nana->posture.pos.y, dy = sm_absf(yn - yl);
    if (lead->situation == SM_GROUND) {
        if (yn > yl ? yn - yl > xl->jtop + nana->coll.diamond.top : yl - yn > xn->jtop) return false;
    } else {
        return dy <= BELAY_AIR_REACH;   // (the x boxes are not asked: she is 8.7 .. 10.2 left of him there, wider than the two boxes)
    }
    f32 pa = lead->posture.pos_prev.x, pb = nana->posture.pos.x;
    f32 ovl = pa <= pb ? (pa + xl->jbox[1]) - (pb + xn->jbox[0]) : (pb + xn->jbox[1]) - (pa + xl->jbox[0]);
    return ovl > 0.0F;
}

// The start of Nana's act: where the game puts her.
void ult_nana_act(World *w, Entity *e)
{
    Entity *lead = player_active(w, e->fighter.port);
    if (!lead || lead == e) return;
    UltExt *x = ult_ext(e);
    // what the climbers' lua asks of each other: FIGHTER_INSTANCE_WORK_ID_FLAG_SUB_FIGHTER on Nana (the entrance picks her motions by it), and the partner's
    // battle object id in FIGHTER_POPO_INSTANCE_WORK_ID_INT_PARTNER_OBJECT_ID (0x100000BE) on both (the interpreter's object ids are the entity's index)
    (void)ult_wk_set_flag(x, 0x20000044u, true);
    (void)ult_wk_set_int(x, 0x100000BEu, (s32)OBJID(entity_index(w, lead)));
    (void)ult_wk_set_int(ult_ext(lead), 0x100000BEu, (s32)OBJID(entity_index(w, e)));
    f32 depth = -ult_vl(w, lead, "jostle_data_nana", "max_pos_z");
    if (x->status == UST_ENTRY && x->status_frame == 0) {   // (the second ENTRY record: the first act of the status)
        e->posture.pos.x = lead->posture.pos.x + lead_param(w, lead, "nana_pos_x_offset") * (f32)lead->posture.facing;
        e->posture.pos.y = lead->posture.pos.y;
        e->posture.pos_prev = e->posture.pos;
    }
    // standing in WAIT she settles toward her place beside him, nana_partner_comp_rate_x (0.1) of the way a tick (sp_popo_art 566 ..: 30.04 -> 30.34 -> 30.61 ... 33.03 for the 33.04
    // of Popo's 30.04 and the -3 offset; claim ult.nana.settle)
    // (FIGHTER_POPO_INSTANCE_WORK_ID_FLAG_PARTNER_MODIFY_POS_X_OFFSET, 0x200000EC: raised when the couple form ends, kept while she stands in WAIT; a dash that starts with
    // her in her place does not pull her -- sp_popo_move 342 ..)
    bool settle = false;
    (void)ult_wk_get_flag(x, 0x200000ECu, &settle);
    if (x->status == UST_WAIT && x->prev_status == ULT_NANA_COUPLE) settle = true;
    if (x->status != UST_WAIT && e->situation != SM_AIR) settle = false;   // (the flag raised as she leaves the floor lasts the air, nana_follow)
    (void)ult_wk_set_flag(x, 0x200000ECu, settle);
    if (settle && !x->stopped && x->status == UST_WAIT) {
        f32 target = lead->posture.pos.x + lead_param(w, lead, "nana_pos_x_offset") * (f32)lead->posture.facing;
        e->posture.pos.x += lead_param(w, lead, "nana_partner_comp_rate_x") * (target - e->posture.pos.x);
    }
    // her depth: behind the leader's plane, except in the couple form of the Squall Hammer (SPECIAL_S_PARTNER, 481), where both climbers turn on the same line;
    // set on the tick after the status begins and after it ends (sp_popo_art 482, 566)
    if (x->status >= 0 && x->status != UST_DEMO) {
        f32 z = x->status == ULT_NANA_COUPLE || x->status == UST_REBIRTH ? 0.0F : depth;   // (the revival platform: z 0 to the first record after it, sp_popo_move 553 .. 647)
        // after the Belay's throw her depth is the jostle module's chase: toward the depth while her area overlaps Popo's, toward 0 while it does not, speed_z a tick
        // (claim ult.nana.belay-depth); the throw's exit and the first record of the flight set the depth and 0, the chase begins on the third. It goes on past the flight (FALL_SPECIAL
        // at 832 keeps her at 0) until she has been back at the depth.
        // (thrown from the air the chase begins a tick earlier: sp_popo_hi_air 376, the third record of the flight against the fourth in sp_popo_art)
        if (x->status == ULT_NANA_HI_JUMP_PARTNER && x->status_frame == 0) x->nana_air_throw = lead->situation != SM_GROUND;
        if (x->status == ULT_NANA_HI_JUMP_PARTNER && x->status_frame >= (x->nana_air_throw ? 2u : 3u)) x->nana_chase = 1;
        else if (x->status == ULT_NANA_HI_JUMP_PARTNER || x->status == ULT_NANA_HI_PARTNER || x->status == UST_REBIRTH) x->nana_chase = 0;
        if (x->nana_chase) {
            bool over = nana_overlaps(lead, e);
            f32 tz = over ? depth : 0.0F, sp = ult_vl(w, lead, "jostle_data_nana", "speed_z"), d = tz - e->posture.pos.z;
            z = e->posture.pos.z + (d > sp ? sp : d < -sp ? -sp : d);
            if (over && z == depth && e->situation == SM_GROUND) x->nana_chase = 0;   // (in the air the module keeps judging: sp_popo_hi_air 527, back toward 0 once Popo is out of reach)
        }
        e->posture.pos.z = z;
    }
}

// The other climber of e's player: Nana for Popo, Popo for Nana; NULL when there is none in play.
Entity *ult_nana_partner(World *w, Entity *e)
{
    if (e->fighter.role != SM_BODY_PARTNER && e->fighter.role != SM_BODY_LEADER) return NULL;
    Entity *o = e->fighter.role == SM_BODY_PARTNER ? player_active(w, e->fighter.port) : player_partner(w, e->fighter.port);
    return o && o != e && o->kind == SM_KIND_FIGHTER ? o : NULL;
}

// sv_battle_object::notify_event_msc_cmd, the commands the climbers' lua sends the engine about each other (FighterPopo's C++ answers them; the readings are
// from the Switch's Squall Hammer, claim ult.nana.msc):
//   0x253ce36631  the partner is in play (Nana's object exists and is not out)
//   0x2ac2788592  the pair may do the couple form: both stand on the ground, or both are in the air
//   0x290fb81a9f  the partner is within the distance given (param_private, the same floor)
bool ult_nana_msc(World *w, Entity *e, u64 cmd, const f32 *arg, bool *answer)
{
    Entity *o = ult_nana_partner(w, e);
    switch (cmd) {
    case 0x253ce36631ull:
        *answer = o != NULL;
        return true;
    case 0x2ac2788592ull:
        *answer = o && e->situation == o->situation && (e->situation == SM_GROUND || e->situation == SM_AIR);   // (both on the floor, or both in the air: sp_popo_s_air 373, the air hammer plays special_air_s2)
        return true;
    case 0x290fb81a9full:
        *answer = o && sm_absf(o->posture.pos.x - e->posture.pos.x) <= *arg;
        return true;
    default:
        return false;
    }
}

// A command the climbers' lua sends the partner through FIGHTER_POPO_LINK_NO_PARTNER (msc 0x254341e6cf, message, argument; FighterPopo's C++ delivers it):
//   0x227080a11b  change status: the partner enters the status asked (SPECIAL_S_PARTNER, 481) in this tick
//   0x22fe7e65ef  the motion kind the partner plays in it (special_s2_nana, special_air_s2_nana)
void ult_nana_command(World *w, Entity *e, u64 msg, u64 arg)
{
    Entity *o = ult_nana_partner(w, e);
    if (!o) return;
    UltExt *y = ult_ext(o);
    if (msg == 0x227080a11bull) {
        // (Nana's pull sends Popo, who has stepped already this tick, to SPECIAL_HI_CLIFF_COMP at once: his record of the tick is already past it, sp_popo_belay_cliff_hi 374)
        if (y->status != (s32)arg && entity_index(w, o) < entity_index(w, e) && (s32)arg == 489) {
            y->partner_motion = 0;
            bool ok;
            u32 fid = ult_lua_cval("FIGHTER_POPO_INSTANCE_WORK_ID_FLAG_SPECIAL_HI_CLIFF_CATCH", &ok);   // (his CLIFF_WAIT sends her to hers by it, ult_lua_nat.c 0x22580944b4)
            if (ok) (void)ult_wk_set_flag(y, fid, true);
            ult_change_status(w, o, (s32)arg);
            if (ult_cliff_check_force(w, o)) { y->next_status = -1; ult_change_status(w, o, UST_CLIFF_CATCH_MOVE); }   // (and its loop's catch of the tick, when the ledge is in his box)
        }
        else if (y->status != (s32)arg) y->next_status = (s32)arg, y->partner_motion = 0;   // (the partner already in it is not entered again: sp_popo_hi_air 365)
    }
    else if (msg == 0x22fe7e65efull) {   // (the motion starts at once -- the record of the tick shows it -- and her main changes it again a tick later)
        if (y->partner_motion != arg) {   // (asked again for the motion she plays, the game leaves it be: sp_popo_hi_air 365)
            y->partner_motion = arg;
            ult_change_motion(w, o, arg, 0.0F, 1.0F);
        }
    }
}

// Nana in the Belay's throw (SPECIAL_HI_PARTNER, 484): her model is constrained to Popo's `throw` joint (LinkModule::set_model_constraint_pos_ort(NO_PARTNER, "rot", "throw")), her `rot`
// joint on his: she stands where his hand is, less her own joint's offset from her top (sp_popo_art 761 .. 772, x and y to the f32; z is left alone). The exit puts her on the joint's
// place with z 0 (the status's exit hook), which is where the flight starts (claim ult.nana.belay-place).
static void nana_belay_place(World *w, Entity *e, Entity *lead)
{
    Vec3 j = lead->posture.pos, r = e->posture.pos;
    if (!ult_joint_world(w, lead, ult_h40("throw"), &j) || !ult_joint_world(w, e, ult_h40("rot"), &r)) return;
    e->posture.pos.x += j.x - r.x;
    e->posture.pos.y += j.y - r.y;
}

// After a status change's set-up (ult_change_status): Nana entering SPECIAL_S_PARTNER (481) has the status flag MOTION_GROUND / MOTION_AIR for the motion the leader asked
// for (the message above); her main changes the motion on the flag and clears it
void ult_nana_entered(World *w, Entity *e, s32 status)
{
    if (!ult_is_nana(w, e)) return;
    if (status == UST_ATTACK_LW4_START) {   // her down smash faces away from Popo (both Switch records of sp_popo_dsmash: 347 and 507, the first record of the status); her
        // expression script's NANA_START_TURN at frame 44 turns her back (FighterSpecializer_Popo::start_partner_turn, ult_lua_nat.c). The native that reverses
        // her here is not read (claim ult.nana.dsmash-turn)
        Entity *l = player_active(w, e->fighter.port);
        if (l && l != e) e->posture.facing = -l->posture.facing;
        (void)ult_wk_set_flag(ult_ext(e), 0x21000022u, false);   // (start_partner_turn's flag: the turn of this down smash has not begun; ult_skel.c pose_root reads it)
        return;
    }
    if (status == UST_CLIFF_CATCH_MOVE && (ult_ext(e)->prev_status == ULT_NANA_HI_JUMP_PARTNER || ult_ext(e)->prev_status == ULT_NANA_CLIFF_COMP_PARTNER)) {
        // she caught the ledge in her flight: Popo, still in SPECIAL_HI_JUMP_PRE, does not jump after her (its FLAG_PARTNER_CLIFF_CATCH; the C++ that raises it is not read) and waits
        // for her pull (sp_popo_belay_cliff_hi 358 .. 374; claim ult.popo.belay-cliff)
        Entity *l = player_active(w, e->fighter.port);
        bool ok;
        u32 id = ult_lua_cval("FIGHTER_POPO_STATUS_SPECIAL_HI_JUMP_PRE_FLAG_PARTNER_CLIFF_CATCH", &ok);
        if (l && l != e && ok && ult_ext(l)->status == 483) (void)ult_wk_set_flag(ult_ext(l), id, true);
        return;
    }
    if (status == ULT_NANA_HI_JUMP_PARTNER || status == ULT_NANA_CLIFF_COMP_PARTNER) {   // (the throw's exit puts her on the joint with Ground.z() = 0 for this one record; her depth returns on the next, claim ult.nana.belay-place)
        e->posture.pos.z = 0.0F;
        Entity *l = player_active(w, e->fighter.port);   // (to the ledge Popo found she flies facing it, his lr: sp_popo_belay_cliff_hi 355, _far 359)
        if (l && l != e) e->posture.facing = l->posture.facing;   // (the throw after a turn-around Belay too: sp_popo_belay_ledge 408)
        return;
    }
    if (status == ULT_NANA_HI_PARTNER) {   // (the throw: on his joint from the first tick, claim ult.nana.belay-place)
        Entity *l = player_active(w, e->fighter.port);
        if (l && l != e) nana_belay_place(w, e, l);
        return;
    }
    if (status != ULT_NANA_COUPLE) return;
    UltExt *x = ult_ext(e);
    Entity *lead = player_active(w, e->fighter.port);
    if (lead && lead != e) {   // (the constraint to his model holds from the first tick; ult_nana_collide keeps it)
        e->posture.pos.x = lead->posture.pos.x;
        e->posture.pos.y = lead->posture.pos.y;
    }
    bool ok;
    u32 id = ult_lua_cval(x->partner_motion == ult_h40("special_s2_nana") ? "FIGHTER_POPO_STATUS_SPECIAL_S_PARTNER_FLAG_MOTION_GROUND"
                                                                           : "FIGHTER_POPO_STATUS_SPECIAL_S_PARTNER_FLAG_MOTION_AIR", &ok);
    if (ok) (void)ult_wk_set_flag(x, id, true);
}

// The climbers' partner follow, once a frame after both bodies have moved (ref: main+0xFB7CF0, the per-frame function that reads param_private nana_delay /
// nana_pos_x_offset / nana_opt_dst / nana_opt_dst_max / nana_partner_comp_rate_x; claim ult.nana.follow-lerp). It records Popo's x plus nana_pos_x_offset times his
// facing in a ring of nana_delay entries and, while Nana is within nana_opt_dst (3D, times her scale) of him, moves her x the rate nana_partner_comp_rate_x toward the
// entry nana_delay - 1 ticks old, the target kept within nana_opt_dst_max of her: this is what holds her to his pace in a dash (a run speed 10 percent over his) and
// what pulls her back 0.5, 0.5, 0.33 when he turns and runs through her (sp_popo_move 347 ..). Her y and facing follow the same ring in the game: not done here.
// The statuses of the partner follow's per-status switch (main+0xFB92F0): the reach check, the lerp and the y ease run in these only (a table of 0x1e0 entries with two targets)
static bool nana_follows_in(s32 st)
{
    static const s16 kRanges[][2] = { { 0, 18 }, { 22, 29 }, { 39, 44 }, { 48, 54 }, { 116, 116 }, { 141, 141 }, { 149, 159 }, { 161, 162 }, { 165, 165 }, { 167, 169 }, { 171, 180 },
                                      { 217, 222 }, { 397, 398 }, { 471, 471 }, { 473, 473 }, { 476, 477 }, { 479, 479 } };
    for (u32 k = 0; k < sizeof kRanges / sizeof kRanges[0]; k++)
        if (st >= kRanges[k][0] && st <= kRanges[k][1]) return true;
    return false;
}

static void nana_follow(World *w, Entity *e, Entity *lead)
{
    UltExt *x = ult_ext(e);
    if (x->status < 0 || x->status == UST_DEMO || x->status == UST_ENTRY) return;   // (the limbo; the entrance places her)
    s32 n = (s32)lead_param(w, lead, "nana_delay");
    if (n < 1) n = 1;
    if (n > 6) n = 6;
    // (his facing is the one he ended the tick before with: sp_popo_move 341, the turn dash flips it that tick and her pull begins five records later, at 347 not 346)
    s32 lr = x->nana_hist_on ? x->nana_lead_lr : lead->posture.facing;
    x->nana_lead_lr = (s8)lead->posture.facing;
    f32 off = lead_param(w, lead, "nana_pos_x_offset");
    // PB-X-ULTSIM, ref: main+0xFB9A60 (the partner object's situation handler; claim ult.nana.air-offset): as she goes airborne within nana_opt_dst of Popo with her x
    // between his x and his place (his x + nana_pos_x_offset x facing, both ends counted), the flag 0x200000EC goes on with the float 0x4C = -|his x - her x|; while it is
    // on the ring takes that float as the offset (main+0xFB7CF0) and the lerp and the y ease read the entry just written instead of the one nana_delay - 1 ticks old.
    // Off it (she jumped from beyond her place, or he moved away from her) the y eases toward his y of 5 ticks ago (sp_popo_hammer_air_hit 330: 1.7034, his y of 325).
    bool airoff = false;
    if (e->situation == SM_AIR) {
        (void)ult_wk_get_flag(x, 0x200000ECu, &airoff);
        if (x->prev_sit != SM_AIR && x->status >= 0) {
            f32 px = lead->posture.pos.x, nx = e->posture.pos.x, ex = px + off * (f32)lead->posture.facing;
            f32 ddx = nx - px, ddy = e->posture.pos.y - lead->posture.pos.y, ddz = e->posture.pos.z - lead->posture.pos.z;
            f32 rr = lead_param(w, lead, "nana_opt_dst") * ult_fp(w, e, "scale");
            bool between = px == nx || (px < nx ? ex >= nx : ex <= nx);
            airoff = between && ddx * ddx + ddy * ddy + ddz * ddz <= rr * rr;
            (void)ult_wk_set_flag(x, 0x200000ECu, airoff);
            (void)ult_wk_set_float(x, 0x4Cu, airoff ? -sm_absf(px - nx) : 0.0F);
        }
        if (airoff) {
            f32 term = 0.0F;
            (void)ult_wk_get_float(x, 0x4Cu, &term);
            off = term;
        }
    }
    f32 entry = lead->posture.pos.x + off * (f32)lr;
    if (!x->nana_hist_on) {
        for (int k = 0; k < 6; k++) x->nana_hist[k] = entry, x->nana_hist_y[k] = lead->posture.pos.y;
        x->nana_hist_on = 1;
    }
    s32 i = (s32)x->nana_hist_i + 1 >= n ? 0 : (s32)x->nana_hist_i + 1;
    x->nana_hist_i = (u8)i;
    x->nana_hist[i] = entry;
    x->nana_hist_y[i] = lead->posture.pos.y;
    // (the ring runs through her death and return too: the entries a returned Nana follows are the ones written while she was away)
    if (x->status == UST_DEAD || x->status == UST_STANDBY || x->status == UST_REBIRTH || (x->prev_status == UST_REBIRTH && x->status_frame == 0)) return;
    if (!nana_follows_in(x->status)) return;   // (the statuses the follow function's switch turns the reach check on for; claim ult.nana.follow-statuses)
    bool settle = false;
    (void)ult_wk_get_flag(x, 0x200000ECu, &settle);
    if ((settle && !airoff) || x->stopped) return;   // (the WAIT settle of ult_nana_act reads the entry just written)
    if (x->nana_ai && x->status == UST_JUMP_SQUAT && e->situation == SM_AIR) return;   // (the AI's jump leaves the floor inside the reach on this tick and the game does not ease or lerp it, sp_popo_art 892; her copied jump does, sp_popo_s_air 350; a guess: claim ult.nana.far-ai)
    f32 dx = e->posture.pos.x - lead->posture.pos.x, dy = e->posture.pos.y - lead->posture.pos.y, dz = e->posture.pos.z - lead->posture.pos.z;
    f32 reach = lead_param(w, lead, "nana_opt_dst") * ult_fp(w, e, "scale");
    if (dx * dx + dy * dy + dz * dz > reach * reach) return;   // (far: the game's own follow AI, see nana_far_ai)
    // her y eases 0.05 of the way to Popo's y of the tick (not in the falls, 14 / 15 / 16 and 116; claim ult.nana.follow-y)
    s32 st = x->status;
    if (st != 14 && st != 15 && st != 16 && st != 116) {
        // the target: the ring's y, nana_delay - 1 ticks old (sp_popo_hammer_air_hit 330, sp_popo_art 893 .. 907 in his helpless fall), or the entry just written while the flag
        // 0x200000EC is on (sp_popo_s_air 350 .. 372: his y of the tick on all records; claim ult.nana.air-offset)
        s32 ri = airoff ? i : i + 1 >= n ? 0 : i + 1;
        f32 ty = x->nana_hist_y[ri];
        e->posture.pos.y = ty * 0.05F + 0.95F * e->posture.pos.y;
    }
    f32 t = x->nana_hist[airoff ? i : i + 1 >= n ? 0 : i + 1], cur = e->posture.pos.x;
    f32 mx = lead_param(w, lead, "nana_opt_dst_max"), c = lead_param(w, lead, "nana_partner_comp_rate_x");
    // 47g, ref: main+0xFB7CF0's modify-jostle branch (claim ult.nana.modify-jostle): while Popo's jostle energy moves (a body pushed him), for nana_partner_modify_jostle_comp_rate_continual_frame
    // ticks (4) the lerp runs at nana_partner_modify_jostle_comp_rate_x (0.5) toward the entry just written (sp_popo_ice_hit 358 .. 361: Popo pushed by Fox's flinch)
    {
        const UltExt *xl = ult_ext(lead);
        if (((xl->en_on >> ULT_KE_JOSTLE) & 1) && xl->en[ULT_KE_JOSTLE].speed[0] != 0.0F) x->nana_jostle_n = (u8)lead_param(w, lead, "nana_partner_modify_jostle_comp_rate_continual_frame");
        if (x->nana_jostle_n) {
            x->nana_jostle_n--;
            t = x->nana_hist[i];
            c = lead_param(w, lead, "nana_partner_modify_jostle_comp_rate_x");
        }
    }
    if (sm_absf(t - cur) < 0.01F) return;
    if (sm_absf(cur - t) > mx) t = cur <= t ? cur + mx : cur - mx;
    e->posture.pos.x = c * t + (1.0F - c) * cur;
}

// The start of Nana's collide (after every body has moved): in the couple form of the Squall Hammer her model is constrained to Popo's (LinkModule::set_model_constraint_pos_ort
// on FIGHTER_POPO_LINK_NO_PARTNER: position and orientation), so she stands where he does after his move; she faces away from him and turns with the hammer's spin, which
// passes the half at his motion frame 60 (sp_popo_art 541; one sample, claim ult.nana.couple-turn)
// Nana's throw beside Popo's (THROW_NANA, 491): the per-frame function of main+0xFB5A10 changes her to it, with the motion `<his throw motion>_nana`, on the tick he enters his throw status
// (64) while she stands free (WAIT .. the statuses of the 0x20E6033F mask) within nana_opt_dst of him (sp_popo_throw_f 431, sp_popo_throw_u 426; claim ult.nana.throw-assist). The motion's
// own translation then moves her (kinetic type 16); the status ends with the motion.
static bool nana_throw_assist(World *w, Entity *e, Entity *lead)
{
    UltExt *x = ult_ext(e), *xl = ult_ext(lead);
    if (xl->status != 64 || xl->status_frame > 20 || x->status == 491) return false;
    if (x->status < 0 || x->status > 29 || !((0x20E6033Fu >> x->status) & 1u)) return false;
    f32 dx = e->posture.pos.x - lead->posture.pos.x, dy = e->posture.pos.y - lead->posture.pos.y, dz = e->posture.pos.z - lead->posture.pos.z;
    f32 reach = lead_param(w, lead, "nana_opt_dst") * ult_fp(w, e, "scale");
    if (dx * dx + dy * dy + dz * dz > reach * reach) return false;
    const UltMotionDef *m = ult_motion_def(w, lead, xl->motion);
    u64 k = m ? m->kind : 0;
    u64 nm = k == ult_h40("throw_f") ? ult_h40("throw_f_nana") : k == ult_h40("throw_b") ? ult_h40("throw_b_nana") : k == ult_h40("throw_hi") ? ult_h40("throw_hi_nana")
           : k == ult_h40("throw_lw") ? ult_h40("throw_lw_nana") : 0;
    if (!nm) return false;
    ult_change_status(w, e, 491);
    ult_change_motion(w, e, nm, 0.0F, 1.0F);
    return true;
}

// The leader's own hit stop (his attack landing, hitlag H on the record) slows her motion on the ticks after it: n = floor(0.4 H) ticks at 1 / (2 H) of a frame, then one that makes
// the stretch add up to a frame (sp_popo_throw_f 396: H 10 -> 0.05 x 4, 0.8; 454: H 8 -> 0.0625 x 3, 0.8125; claim ult.nana.hitlag-slow). Called when the stop is set (ult_damage.c).
void ult_nana_hit_stop(World *w, Entity *leader, s32 hitlag)
{
    Entity *o = ult_nana_partner(w, leader);
    if (!o || hitlag <= 0 || hitlag > 60) return;
    UltExt *x = ult_ext(o);
    // in the couple form of the Squall Hammer (her model constrained to his) she stops with him, the whole stop (sp_popo_hammer_air_hit 380 .. 382: her motion frame and her
    // control speed held while his hammer's hit stops him; PB-X-ULTSIM, claim ult.nana.couple-stop)
    if (x->status == ULT_NANA_COUPLE) { x->stop_hit = hitlag - 1; return; }
    s32 n = (hitlag * 2) / 5;
    f32 r = 1.0F / (2.0F * (f32)hitlag);
    if (n <= 0) return;
    x->nana_slow_n = (u8)n;
    x->nana_slow_r = r;
    x->nana_slow_last = 1.0F - (f32)n * r;
}

void ult_ic_ride(World *w, const Entity *owner);   // (ult_ft_popo_art.inc)
void ult_nana_collide(World *w, Entity *e)
{
    Entity *lead = player_active(w, e->fighter.port);
    UltExt *x = ult_ext(e);
    if (lead && lead != e && x->status == ULT_NANA_HI_PARTNER) { nana_belay_place(w, e, lead); return; }
    // the pair is out together: when Popo's DEAD ends in STANDBY she goes to STANDBY the same tick, wherever she is (sp_popo_move 492: Popo's DEAD at 491 over the blast line,
    // Nana still falling 1.3 above it; claim ult.nana.standby-with-leader)
    bool out = lead && lead != e && ult_ext(lead)->status == UST_STANDBY && x->status != UST_STANDBY && x->status != UST_REBIRTH && x->status != UST_DEAD;
    if (lead && lead != e && nana_throw_assist(w, e, lead)) return;
    f32 px = e->posture.pos.x;
    if (lead && lead != e && x->status != ULT_NANA_COUPLE) nana_follow(w, e, lead);   // (her step of the tick still follows)
    if (lead && lead != e) ult_ic_ride(w, e);   // (her rising Ice Shot rides her final x of the tick)
    if (out) {
        e->posture.pos.x = px;   // (the ring takes its entry, the lerp does not step)
        // the tick she goes out with him: no lerp step; her control speed was braked by air_brake_x before the move (sp_popo_move 492: 80.0577 - 0.8715 + 0.015 = 79.2012, to the f32;
        // the sim's 0.0415 of lerp stood 0.025 right of it; claim ult.nana.standby-brake)
        const UltEnergy *en = &x->en[ULT_KE_CONTROL];
        f32 sx = en->speed[0];
        if (x->status != UST_DEAD && e->situation == SM_AIR && sx != 0.0F) e->posture.pos.x += sx > 0.0F ? -en->brake[0] : en->brake[0];
        ult_change_status(w, e, UST_STANDBY);
        x->trace_stick[0] = x->trace_stick[1] = 0.0F;   // (the pad shown on the record she goes out on is already off: sp_popo_move 492; claim ult.nana.pad-standby)
        x->trace_buttons = 0;
        return;
    }
    if (!lead || lead == e || x->status != ULT_NANA_COUPLE) return;
    // the other climber's landing (or a step off the floor) in the move: the status's loop plays the ground / air motion of its kind from the same frame (FLAG_MOTION_GROUND / _AIR,
    // raised by the engine; sp_popo_s_air 405: special_air_s2_nana -> special_s2_nana at frame 31; claim ult.nana.couple-motion)
    {
        u64 want = ult_h40(lead->situation == SM_GROUND ? "special_s2_nana" : "special_air_s2_nana");
        if (x->partner_motion && x->partner_motion != want) {
            x->partner_motion = want;
            ult_change_motion(w, e, want, x->frame, 1.0F);
        }
    }
    e->posture.pos.x = lead->posture.pos.x;
    e->posture.pos.y = lead->posture.pos.y;
    e->posture.facing = x->frame >= 59.0F ? lead->posture.facing : -lead->posture.facing;
}

// Nana far from Popo: her stick is the game's generic CPU AI's, not his delayed pad (claim ult.nana.far-ai). Beyond nana_opt_dst (3D, her scale) of him, in the statuses the
// follow switch lists, each tick's stick comes from the state the last tick left: the side she keeps is behind him (nana_pos_x_offset's sign); farther than the offset
// plus 1 from him she steps toward him (-0.6 held), nearer than that away (0.75 in the air, 0.6 on the floor, a dash tap 1 / 0 each tick while she cannot act, the landing),
// and with him above her she jumps the first tick she can act (stick y 1.0, then 0.8 while away). The thresholds are fits of sp_popo_art 833 .. 934 and sp_popo_hi_air 433 .. 547
// (the first crossing 4.008 toward / 3.679 away); the rule for "he is above" is a guess (both recordings jump with him 29 and 43 above).
static bool nana_far_ai(World *w, Entity *e, Entity *lead, InputRaw *out)
{
    UltExt *x = ult_ext(e);
    if (!nana_follows_in(x->status) || x->status == UST_DEMO || x->status == UST_ENTRY) return false;
    f32 dx = e->posture.pos.x - lead->posture.pos.x, dy = e->posture.pos.y - lead->posture.pos.y, dz = e->posture.pos.z - lead->posture.pos.z;
    f32 reach = lead_param(w, lead, "nana_opt_dst") * ult_fp(w, e, "scale");
    reach += 0.4F;   // (the switch between the AI and the follow copy lies between 25.09 (follow) and 25.70 (AI) of the 3D distance the tick before: sp_popo_art 909, sp_popo_hi_air 527)
    bool keep = x->nana_ai && x->status == UST_JUMP && x->status_frame == 0;   // (the AI keeps the pad through the jump's first air ticks: sp_popo_art 893, 22 from him and still the AI's)
    if (!keep && dx * dx + dy * dy + dz * dz <= reach * reach) return false;
    f32 off = lead_param(w, lead, "nana_pos_x_offset");
    f32 side = off < 0.0F ? -(f32)lead->posture.facing : (f32)lead->posture.facing;   // (behind him: he faces -1 and she stands to the right)
    bool toward = dx * side > sm_absf(off) + 1.0F;
    memset(out, 0, sizeof *out);
    s16 sx = toward ? -72 : 90;   // (0.6 / 0.75)
    s16 sy = 0;
    if (e->situation == SM_GROUND) {
        bool can_act = x->status != 25 && x->status != 22 && x->status != 10;
        if (x->status == 10 || (can_act && -dy > ULT_NANA_AI_JUMP_ABOVE)) {   // (jump squat holds the jump; the first tick she can act starts it)
            sy = toward ? 120 : 96;
            sx = toward ? -72 : 72;
            if (x->status != 10 && !toward) sy = 120;
        } else if (!toward) {
            sx = (x->status_frame & 1u) ? 120 : 0;   // (the dash tap)
        }
    }
    out->stick_x = (s16)(sx * (s16)(side < 0.0F ? -1 : 1));
    out->stick_y = sy;
    return true;
}

// The partner's pad in the Belay's flight (GameModule.follow_cpu, 485) is neutral whatever the leader's stick does; the throw before it (484) copies his, delayed
// (sp_popo_art 785: Popo's stick of 779 reached her through the delay in the sim; the record shows 0; claim ult.nana.belay-place)
bool ult_nana_cpu(World *w, Entity *partner, Entity *lead, InputRaw *out)
{
    (void)lead;
    if (!ult_is_nana(w, partner)) return false;
    UltExt *x = ult_ext(partner);
    s32 st = x->status;
    // the pad history's gate (claim ult.nana.pad-gate): the leader's input of a tick reaches her, six ticks on, unless his status of that tick is the grab's
    // struggle (62: neither pad part passes; sp_popo_grab 470) or the hold / pummel (60, 61: no buttons; sp_popo_grab 425); the stick of 430 in the throw (61 / 64) passes (sp_popo_throw_f 437)
    s32 ls = lead && lead != partner ? ult_ext(lead)->status : -1;
    x->nana_ok = (u8)((x->nana_ok << 1) | (ls >= 0 && ls != 62 ? 1u : 0u));
    x->nana_ok_btn = (u8)((x->nana_ok_btn << 1) | (ls >= 0 && ls != 60 && ls != 61 && ls != 62 ? 1u : 0u));
    if (st == ULT_NANA_HI_JUMP_PARTNER) {
        memset(out, 0, sizeof *out);
        return true;
    }
    x->nana_ai = lead && lead != partner && nana_far_ai(w, partner, lead, out);
    if (x->nana_ai) return true;
    s32 port = partner->fighter.port, bi = -1;
    for (s32 i = 0; i < w->players[port].n; i++)
        if (player_body(w, port, i) == partner) bi = i;
    // (within the reach she copies his delayed pad whether or not the core's follow thinks she is synced: after the AI's jump she is not, and the record shows his neutral pad,
    // sp_popo_art 894 .. 934; claim ult.nana.far-ai)
    bool near_ai = false;
    if (lead && lead != partner && nana_follows_in(st)) {
        f32 ddx = partner->posture.pos.x - lead->posture.pos.x, ddy = partner->posture.pos.y - lead->posture.pos.y, ddz = partner->posture.pos.z - lead->posture.pos.z;
        f32 rr = lead_param(w, lead, "nana_opt_dst") * ult_fp(w, partner, "scale") + 0.4F;
        near_ai = ddx * ddx + ddy * ddy + ddz * ddz <= rr * rr;
    }
    if (bi < 0 || (!near_ai && !(w->players[port].synced & (1u << bi)))) return false;
    u32 delay = entity_game(w, partner)->follow_delay ? entity_game(w, partner)->follow_delay : SM_FOLLOW_DELAY;
    bool ok_stick = (x->nana_ok >> (delay + 1)) & 1u, ok_btn = (x->nana_ok_btn >> (delay + 1)) & 1u;
    if (ok_stick || ok_btn) {   // (the core's delayed copy, but her grab button does nothing and shows as the guard bit: sp_popo_grab 367, the record shows 0x8008 and she neither grabs nor shields)
        *out = player_follow_get(w, port, delay)->in;
        x->nana_z_shown = ok_btn && (out->buttons & SM_BTN_Z) ? 1 : 0;   // (shown as the guard bit only; no action)
        if (!ok_btn) out->buttons = 0;
        if (!ok_stick) out->stick_x = out->stick_y = 0, out->cstick_x = out->cstick_y = 0;
        out->buttons &= ~(u32)SM_BTN_Z;
        return true;
    }
    x->nana_z_shown = 0;
    memset(out, 0, sizeof *out);
    return true;
}
