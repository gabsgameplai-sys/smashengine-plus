// xgamesim --hits: the cross-game hit check (docs/PORTING.md "The hit check", research/crossgame.md §24).
//
// One attacker does each move of a list on its own game's flat stage against a victim standing at a fixed spot, first
// the attacker's own game's victim (the baseline), then the same fighter of every other game in its place, at the same
// spot. Every run starts from a fresh match: both fighters put on the main floor, `dist` canonical units apart, facing
// each other, the victim's pad idle (no DI, no tech, no mash). Per run it records what the hit did to the victim: the
// contact, the damage, the hits, both sides' hitlag, the launch (speed and angle, canonical units, from the victim's
// positions in the ticks after its last hitlag), the ticks until the victim can act again (its game's state class,
// sm_split.h, back to a free one), how far it went, how long and where it was held (its hold anchor from the attacker), whether it was thrown or KO'd, and the pose the
// renderer would draw (the fuzzer's adapter, tools/fuzz/fuzz_adapt.h: a bind pose is the T-pose). A foreign run is
// compared with the baseline under crossgame.md's split (the attacker's game owns the damage, the victim's the
// knockback, hitstun and hitlag): what must match matches, what the victim's game converts stays in a band.
//
//   xgamesim --hits [--atk GAME:FIGHTER] [--vic NAME] [--moves m1,m2,...] [--hits-known FILE] [--hits-all]
//
// --atk: the attacker (ultimate:mario by default); --hits-all: every attacker of the built-in list (the ctest's set).
// --vic NAME: the victim fighter by its name in each game (mario by default; a game without it uses the first of
// kVicFallback's row). --moves: a subset of the move names. XG_VERBOSE=1 prints each run's state classes.
// A failure prints `hits: FAIL <attacker> <move> <victim>: <reasons>`; tests/xgame/hits_known.txt lists the accepted
// ones (KNOWN). The exit status is nonzero when a failure isn't known; 77 without every game's data.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "brawl_game.h"
#include "fuzz_adapt.h"
#include "gamedata.h"
#include "sm_split.h"
#include "sm_xhit.h"
#include "xgamesim_hits.h"

#define HITS_TICKS 420       // ticks watched after the move's input begins
#define HITS_SETTLE 20       // idle ticks after the two are placed

static const char *const kGameName[SM_GAME_COUNT] = { "?", "ssb64", "melee", "brawl", "sm4sh", "ultimate" };
// each game's flat stage (the fuzzer's: its own main floor wide enough for every move)
static const char *const kFlatStage[SM_GAME_COUNT] = { NULL, "ssb64:pupupu", "melee:last", "brawl:FINAL", "sm4sh:End_f", "ultimate:fd" };

// --- the moves ------------------------------------------------------------------------------------------------------
// A move is a pad script from the attacker's side (sx > 0: toward the victim; the attacker faces it unless `away`),
// a category for the report, and the distances (canonical units between the two origins) tried in order with the
// baseline victim: the first that connects is used for every victim.
typedef struct HitStep { s16 from, to; s8 sx, sy, cx, cy; u16 buttons; } HitStep;
typedef struct HitMove {
    const char *name, *cat;
    s8 away;                 // the attacker faces away from the victim (back air)
    s16 dist[6];             // candidates, 0 ends
    HitStep step[5];         // 0-length steps end
} HitMove;

#define B_ SM_PAD_B
#define A_ SM_PAD_A
static const HitMove kMoves[] = {
    // specials first (the player's focus): command grabs and grab-specials, then the rest
    { "side_b", "special", 0, { 12, 18, 26, 36, 50, 8 }, { { 0, 3, 127, 0, 0, 0, B_ } } },
    // a command grab with its follow-up: Diddy's kick off the victim (A)
    { "side_b_kick", "special", 0, { 12, 18, 26, 36, 50, 8 }, { { 0, 3, 127, 0, 0, 0, B_ }, { 34, 36, 0, 0, 0, 0, A_ } } },
    // Inhale and its spit (B again once the victim is in)
    { "inhale_spit", "special", 0, { 14, 22, 10, 30, 40, 0 }, { { 0, 2, 0, 0, 0, 0, B_ }, { 60, 62, 0, 0, 0, 0, B_ } } },
    // ... and spat with A (Brawl's Kirby: B or down swallows, A spits the fighter out ahead in a star)
    { "inhale_a", "special", 0, { 14, 22, 10, 30, 40, 0 }, { { 0, 2, 0, 0, 0, 0, B_ }, { 60, 62, 0, 0, 0, 0, A_ } } },
    { "neutral_b", "special", 0, { 40, 28, 60, 18, 12, 80 }, { { 0, 2, 0, 0, 0, 0, B_ } } },
    { "up_b", "special", 0, { 10, 16, 6, 24, 0 }, { { 0, 3, 0, 127, 0, 0, B_ } } },
    { "down_b", "special", 0, { 12, 20, 30, 45, 8, 0 }, { { 0, 3, 0, -127, 0, 0, B_ } } },
    { "grab_fthrow", "grab", 0, { 12, 16, 9, 20, 0 }, { { 0, 2, 0, 0, 0, 0, SM_PAD_Z }, { 40, 46, 127, 0, 0, 0, 0 } } },
    { "grab_bthrow", "grab", 0, { 12, 16, 9, 20, 0 }, { { 0, 2, 0, 0, 0, 0, SM_PAD_Z }, { 40, 46, -127, 0, 0, 0, 0 } } },
    { "grab_uthrow", "grab", 0, { 12, 16, 9, 20, 0 }, { { 0, 2, 0, 0, 0, 0, SM_PAD_Z }, { 40, 46, 0, 127, 0, 0, 0 } } },
    // items a special makes, thrown at the victim (Peach's turnip, Link's bomb: pulled with the down special, thrown with A forward;
    // Diddy's banana: the down special tosses it behind him, so he faces away; Snake's grenade: the neutral special held, let go with the stick forward)
    { "turnip", "item", 0, { 40, 30, 55, 20, 70, 0 }, { { 0, 3, 0, -127, 0, 0, B_ }, { 40, 42, 127, 0, 0, 0, A_ } } },
    { "bomb", "item", 0, { 40, 30, 55, 20, 70, 0 }, { { 0, 3, 0, -127, 0, 0, B_ }, { 40, 42, 127, 0, 0, 0, A_ } } },
    { "banana", "item", 1, { 30, 20, 40, 14, 55, 0 }, { { 0, 3, 0, -127, 0, 0, B_ } } },
    { "grenade", "item", 0, { 40, 30, 55, 20, 70, 0 }, { { 0, 20, 0, 0, 0, 0, B_ }, { 18, 24, 100, 0, 0, 0, 0 } } },
    // normals
    { "jab", "normal", 0, { 10, 14, 7, 18, 0 }, { { 0, 2, 0, 0, 0, 0, A_ } } },
    { "ftilt", "normal", 0, { 14, 10, 18, 22, 0 }, { { 0, 3, 70, 0, 0, 0, 0 }, { 1, 3, 70, 0, 0, 0, A_ } } },
    { "utilt", "normal", 0, { 8, 12, 5, 16, 0 }, { { 0, 3, 0, 70, 0, 0, 0 }, { 1, 3, 0, 70, 0, 0, A_ } } },
    { "dtilt", "normal", 0, { 14, 10, 18, 22, 0 }, { { 0, 3, 0, -70, 0, 0, 0 }, { 1, 3, 0, -70, 0, 0, A_ } } },
    { "fsmash", "normal", 0, { 16, 12, 20, 26, 0 }, { { 0, 3, 0, 0, 127, 0, 0 } } },
    { "usmash", "normal", 0, { 8, 12, 5, 16, 0 }, { { 0, 3, 0, 0, 0, 127, 0 } } },
    { "dsmash", "normal", 0, { 14, 10, 18, 22, 0 }, { { 0, 3, 0, 0, 0, -127, 0 } } },
    // aerials from a short hop (the jump tapped one tick, the attack after the longest jump squat)
    { "nair", "aerial", 0, { 10, 14, 6, 18, 0 }, { { 0, 1, 0, 0, 0, 0, SM_PAD_X }, { 9, 11, 0, 0, 0, 0, A_ } } },
    { "fair", "aerial", 0, { 12, 16, 8, 20, 0 }, { { 0, 1, 0, 0, 0, 0, SM_PAD_X }, { 9, 11, 100, 0, 0, 0, A_ } } },
    { "bair", "aerial", 1, { 12, 16, 8, 20, 0 }, { { 0, 1, 0, 0, 0, 0, SM_PAD_X }, { 9, 11, -100, 0, 0, 0, A_ } } },
};
#undef A_
#undef B_

// --- the attackers of --hits-all (the ctest's set: the player's command grabs, counters and projectiles, a sword) ----
typedef struct HitsAtk { const char *fighter; const char *moves; } HitsAtk;
static const HitsAtk kAllAtk[] = {
    { "ultimate:mario", NULL }, { "melee:mario", NULL }, { "brawl:mario", NULL }, { "sm4sh:mario", NULL }, { "ssb64:mario", NULL },
    { "ultimate:diddy", "side_b,side_b_kick" }, { "brawl:diddy", "side_b,side_b_kick" }, { "sm4sh:diddy", "side_b,side_b_kick" },
    { "ultimate:koopa", "side_b" }, { "brawl:koopa", "side_b" }, { "sm4sh:koopa", "side_b" }, { "melee:koopa", "side_b" },
    { "ultimate:ganon", "side_b" }, { "brawl:ganon", "side_b,up_b" }, { "sm4sh:ganon", "side_b" }, { "melee:ganon", "side_b" },
    { "ultimate:kirby", "inhale_spit" }, { "brawl:kirby", "inhale_spit,inhale_a" }, { "sm4sh:kirby", "inhale_spit" }, { "melee:kirby", "inhale_spit" },
    { "ssb64:kirby", "inhale_spit" },
    { "ultimate:dedede", "inhale_spit" }, { "brawl:dedede", "inhale_spit" }, { "sm4sh:dedede", "inhale_spit" },
    { "ultimate:yoshi", "neutral_b" }, { "brawl:yoshi", "neutral_b" }, { "sm4sh:yoshi", "neutral_b" }, { "melee:yoshi", "neutral_b" },
    { "ssb64:yoshi", "neutral_b" },
    { "ultimate:wario", "side_b" }, { "brawl:wario", "side_b" }, { "sm4sh:wario", "side_b" },
    { "ultimate:ridley", "side_b" }, { "ultimate:gaogaen", "side_b" },
    { "ultimate:captain", "up_b" }, { "melee:captain", "up_b" }, { "brawl:captain", "up_b" }, { "sm4sh:captain", "up_b" },
    { "ssb64:captain", "up_b" },
    { "ultimate:marth", "jab,ftilt,fsmash,side_b,fair" }, { "melee:marth", "jab,ftilt,fsmash,side_b,fair" },
    // items and articles (XGAME-HITS2): thrown at every game's Mario
    { "melee:peach", "turnip" }, { "brawl:peach", "turnip" }, { "sm4sh:peach", "turnip" }, { "ultimate:peach", "turnip" },
    { "melee:link", "bomb" }, { "brawl:link", "bomb" }, { "sm4sh:link", "bomb" }, { "ultimate:link", "bomb" },
    { "brawl:snake", "grenade" }, { "ultimate:snake", "grenade" },
    { "brawl:diddy", "banana" }, { "sm4sh:diddy", "banana" }, { "ultimate:diddy", "banana" },
};

// A victim name a game lacks -> the stand-ins tried in order (a heavy for a heavy, a light for a light).
static const char *const kVicFallback[][4] = {
    { "koopa", "donkey", NULL }, { "donkey", "koopa", NULL }, { "pikachu", "kirby", NULL }, { "kirby", "pikachu", NULL },
    { "mario", NULL },
};

// --- one run ----------------------------------------------------------------------------------------------------------

typedef struct HitRun {
    bool ran, connected, nan, ko, thrown, launched, freed, ended_held, xhit, sakurai;
    s32 nhits, first_hit, last_hit, hitlag_v, hitlag_a, held_ticks, hidden_ticks, free_at, bind_ticks, bind_motion;
    s32 nocap_ticks, nocap_motion;   // held ticks drawn in the pose the victim had before the grab (no captured motion of its own)
    s32 xangle;              // the first foreign hit's angle as its XHit carries it (361: the victim game's Sakurai angle)
    f32 damage, speed, angle, travel;
    s32 hold_n;              // held (and drawn) ticks the hold's place was measured on
    Vec2 hold_off;           // the victim's middle (its collision diamond's) less the attacker's position while held, canonical units, the mean
    char classes[160];      // the victim's state classes as they changed (first ones)
    char aclasses[200];     // the attacker's statuses as they changed (verbose)
    char bind_what[64];
} HitRun;

static Entity *fighter_of_port(World *w, s32 port)
{
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].fighter.port == port && w->entities[i].fighter.role == 0) return &w->entities[i];
    return NULL;
}

static u8 class_of(const World *w, const Entity *e)
{
    const GameModule *g = entity_game(w, e);
    return g && g->split && g->split->klass ? g->split->klass(w, e) : SM_SC_OTHER;
}

static bool class_free(u8 c)
{
    return c == SM_SC_WAIT || c == SM_SC_WALK || c == SM_SC_DASH || c == SM_SC_RUN || c == SM_SC_TURN || c == SM_SC_SQUAT || c == SM_SC_FALL ||
           c == SM_SC_JUMP || c == SM_SC_JUMP_AIR || c == SM_SC_SHIELD;
}

static s32 hl_left(const World *w, const Entity *e)
{
    const GameModule *g = entity_game(w, e);
    s32 h = g && g->xg && g->xg->hitlag_left ? g->xg->hitlag_left(w, e) : e->fighter.hitlag;
    return h > 1 ? h : 0;
}

static f32 canon(const World *w, const Entity *e) { return sm_game_scale(world_assets(w), e->game, w->rules.xg_size); }

static bool held_by_boundary(const World *w, const Entity *e)
{
    s32 idx = (s32)(e - w->entities);
    for (u32 i = 0; i < w->xholds.n && i < SM_XHOLDS; i++)   // (the slots past n are free: zeroed, held 0)
        if (w->xholds.h[i].held == idx) return true;
    return false;
}

// The pose the renderer draws is the bind pose (smfuzz's bind_pose rule)
static bool bind_pose(const World *w, const Entity *e, char *what, size_t n, s32 *motion)
{
    const FuzzAdapter *ad = fuzz_adapter(e->game);
    if (!ad || !ad->pose) return false;
    FuzzPose ps;
    memset(&ps, 0, sizeof ps);
    ad->pose(w, e, &ps);
    bool bind = !ps.hidden && (ps.have_pose ? ps.njoints >= 10 && ps.posed <= (ps.njoints / 50 > 1 ? ps.njoints / 50 : 1)
                                            : ps.clip_missing && e->game != SM_GAME_SSB64);
    if (bind) {
        snprintf(what, n, "%s motion %d", ps.clip_missing ? "clip missing" : "rest pose", (int)ps.motion);
        *motion = ps.motion;
    }
    return bind;
}

static bool pose_hidden(const World *w, const Entity *e)
{
    const FuzzAdapter *ad = fuzz_adapter(e->game);
    if (!ad || !ad->pose) return false;
    FuzzPose ps;
    memset(&ps, 0, sizeof ps);
    ad->pose(w, e, &ps);
    return ps.hidden;
}

static const char *status_name(const World *w, const Entity *e, char *buf, size_t n)
{
    const FuzzAdapter *ad = fuzz_adapter(e->game);
    const char *s = ad && ad->status_name ? ad->status_name(w, e) : NULL;
    if (s) return s;
    snprintf(buf, n, "%d", (int)e->sm.id);
    return buf;
}

static SmPad move_pad(const HitMove *m, long t)
{
    SmPad p = { 0 };
    for (s32 k = 0; k < 5 && m->step[k].to > m->step[k].from; k++) {
        const HitStep *s = &m->step[k];
        if (t < s->from || t >= s->to) continue;
        p.sx = s->sx, p.sy = s->sy, p.cx = s->cx, p.cy = s->cy;
        p.buttons |= s->buttons;
    }
    // (the script is written facing the victim: a back air turns the stick round)
    return p;
}

static Sim s_sim;

// One run: attacker (port 0) at -dist/2, victim (port 1) at +dist/2 on the attacker's flat stage.
static bool hits_run(MatchAssets *a, s32 atk_chr, s32 vic_chr, const HitMove *m, f32 dist, HitRun *r, bool verbose, const char *label)
{
    memset(r, 0, sizeof *r);
    r->first_hit = r->last_hit = r->free_at = -1;
    bool was_held = false;
    sim_init(&s_sim, a, 1, SM_MAX_ENTITIES);
    SimSlot slots[2] = { { (CharId)atk_chr, 0 }, { (CharId)vic_chr, 1 } };
    if (!sim_start_match(&s_sim, slots, 2)) return false;
    World *w = &s_sim.world;
    SmPad pads[2] = { { 0 }, { 0 } };
    for (s32 t = 0; t < 30; t++) sim_step_pads(&s_sim, pads, 2);
    Entity *at = fighter_of_port(w, 0), *vi = fighter_of_port(w, 1);
    if (!at || !vi) return false;
    // the floor's height: the attacker's own spawn, standing
    f32 sa = canon(w, at), sv = canon(w, vi);
    f32 floor_y = at->posture.pos.y * sa;
    f32 ax = -dist * 0.5F, vx = dist * 0.5F;
    if (!sim_place_body(&s_sim, at, ax / sa, (floor_y + 2.0F) / sa, m->away ? -1 : 1)) return false;
    if (!sim_place_body(&s_sim, vi, vx / sv, (floor_y + 2.0F) / sv, -1)) return false;
    for (s32 t = 0; t < HITS_SETTLE; t++) sim_step_pads(&s_sim, pads, 2);
    at = fighter_of_port(w, 0), vi = fighter_of_port(w, 1);
    r->ran = true;
    f32 pct0 = vi->fighter.percent, pct = pct0;
    Vec2 p0 = { vi->posture.pos.x * sv, vi->posture.pos.y * sv }, hitpos = p0;
    f32 adir = at->posture.pos.x < vi->posture.pos.x ? 1.0F : -1.0F;   // away from the attacker
    u8 last_cls = 0xFF;
    s32 last_ast = -1, nacls = 0;
    s32 ncls = 0, bind_run = 0, launch_k = -1;
    s32 eff_mo = -1, pre_mo = -1;   // the motion last played (a status of motion -2 holds the last one's pose), and the one before the hold
    r->nocap_motion = -1;
    Vec2 prev = p0;
    for (long t = 0; t < HITS_TICKS; t++) {
        pads[0] = move_pad(m, t);
        if (m->away) pads[0].sx = (s8)-pads[0].sx;   // (facing away: "toward" is still toward the victim, so its stick flips)
        pads[1] = (SmPad){ 0 };
        sim_step_pads(&s_sim, pads, 2);
        at = fighter_of_port(w, 0), vi = fighter_of_port(w, 1);
        if (!at || !vi) break;
        sv = canon(w, vi);
        Vec2 p = { vi->posture.pos.x * sv, vi->posture.pos.y * sv };
        if (!isfinite(p.x) || !isfinite(p.y) || !isfinite(vi->fighter.percent))
            r->nan = true;
        u8 c = class_of(w, vi);
        bool dead = c == SM_SC_DEAD || c == SM_SC_REVIVE;
        if (dead) r->ko = true;
        if (vi->fighter.percent > pct + 0.01F) {
            r->nhits++;
            if (r->first_hit < 0) r->first_hit = (s32)t;
            r->last_hit = (s32)t;
            hitpos = p;
            launch_k = -1;
            r->free_at = -1;
        }
        pct = vi->fighter.percent;
        // hitlag: the largest seen on each side in the two ticks after the first contact
        if (r->first_hit >= 0 && t <= r->first_hit + 2) {
            s32 hv = hl_left(w, vi), ha = hl_left(w, at);
            if (hv > r->hitlag_v) r->hitlag_v = hv;
            if (ha > r->hitlag_a) r->hitlag_a = ha;
        }
        const bool held_now = c == SM_SC_CAPTURE || held_by_boundary(w, vi), hid_now = !dead && (pose_hidden(w, vi) || xg_hold_hidden(w, vi));
        if (held_now) r->held_ticks++;
        // the captured pose: while held (and drawn) the victim plays a motion of its own game's capture, not the one it had before
        {
            const FuzzAdapter *ad = fuzz_adapter(vi->game);
            FuzzPose ps;
            memset(&ps, 0, sizeof ps);
            if (ad && ad->pose) ad->pose(w, vi, &ps);
            if (!was_held) pre_mo = eff_mo;
            if (ps.motion >= 0) eff_mo = ps.motion;
            if (held_now && !hid_now && !dead && (eff_mo == pre_mo || ps.clip_missing)) {
                if (!r->nocap_ticks) r->nocap_motion = eff_mo;
                r->nocap_ticks++;
            }
        }
        if (hid_now) r->hidden_ticks++;
        // where it is held: the victim's hold anchor (its XRotN or rot joint, XgRules.hold_anchor) against the attacker's position (the facing's side as +x),
        // the hold's first 3 ticks left out (a pull's travel), and only while the attacker is still at it (not free: an egg laid and left behind isn't a hold).
        // A Brawl victim held by its own game's cling (Clung_Captain: a status classed "other") counts too
        const bool held_brawl = vi->game == SM_GAME_BRAWL && at->game == SM_GAME_BRAWL && brawl_cext(vi)->captured_by == (s8)(at - w->entities);
        Vec3 an;
        if ((held_now || held_brawl) && !hid_now && !dead && !class_free(class_of(w, at)) && ++r->hold_n > 3 && xg_hold_anchor_at(w, vi, at, &an)) {
            const f32 sa = canon(w, at), fa = (f32)at->posture.facing;
            r->hold_off.x += (an.x - at->posture.pos.x) * sa * fa;
            r->hold_off.y += (an.y - at->posture.pos.y) * sa;
        }
        // a hold that dealt nothing: its end is the contact the victim's recovery is timed from
        if (r->last_hit < 0 && was_held && !held_now && !hid_now) r->last_hit = (s32)t, hitpos = p, launch_k = -1;
        was_held = held_now || hid_now;
        if (verbose && r->last_hit >= 0 && t <= r->last_hit + 5) printf("      t%ld pos (%.2f %.2f) hl %d %s\n", t, (double)p.x, (double)p.y, hl_left(w, vi), split_class_name(c));
        if (verbose) {
            s8 vidx = (s8)(vi - w->entities);
            for (u32 k = 0; k < w->hitlog.n; k++) {
                const HitEvent *ev = &w->hitlog.ev[k];
                if (ev->victim != vidx || ev->kind != SM_HEV_DAMAGE) continue;
                printf("      t%ld DAMAGE dmg %.2f kb %.1f angle %.0f hitlag %d stun %d launch (%.2f %.2f)\n", t, (double)ev->damage, (double)ev->knockback,
                       (double)ev->launch_angle, ev->hitlag, ev->hitstun, (double)ev->launch.x, (double)ev->launch.y);
            }
            for (u32 k = 0; k < w->xhits.n; k++) {
                const XHit *x = &w->xhits.h[k];
                if (x->target != vidx || !x->contact) continue;
                printf("      t%ld XHIT c%d dmg %.2f d %.2f kbg %.1f bkb %.1f wkb %.1f mul %.2f angle %d flags %x\n", t, x->contact, (double)x->damage, (double)x->kb_damage,
                       (double)x->kbg, (double)x->bkb, (double)x->wkb, (double)x->kb_mul, x->angle, x->flags);
            }
        }
        for (u32 k = 0; k < w->xhits.n && !r->xhit; k++) {
            const XHit *x = &w->xhits.h[k];
            if (x->contact != SM_XC_HIT || x->target != (s8)(vi - w->entities)) continue;
            r->xhit = true;
            r->xangle = x->angle;
            r->sakurai = x->angle == 361;
        }
        if (c == SM_SC_THROWN) r->thrown = true;
        // the launch: the first two ticks the victim moves after its last hitlag
        // (the second tick: the first can still carry a thrown fighter's jump from the hold to its release point)
        if (r->last_hit >= 0 && launch_k < 2 && hl_left(w, vi) == 0 && c != SM_SC_CAPTURE && !dead) {
            f32 dx = (p.x - prev.x) * adir, dy = p.y - prev.y;
            if (launch_k >= 0 || dx * dx + dy * dy > 1e-6F) {
                launch_k++;
                if (launch_k == 1) {
                    r->speed = sqrtf(dx * dx + dy * dy);
                    r->angle = r->speed > 1e-4F ? atan2f(dy, dx) * (180.0F / 3.14159265F) : 0.0F;
                }
            }
        }
        if (r->last_hit >= 0 && !dead) {
            f32 dx = p.x - hitpos.x, dy = p.y - hitpos.y, d = sqrtf(dx * dx + dy * dy);
            if (d > r->travel) r->travel = d;
        }
        // (out of the hit: free again, or down on the floor, or landed; each game's own time lying down isn't compared)
        if (r->last_hit >= 0 && r->free_at < 0 && t > r->last_hit && (class_free(c) || c == SM_SC_DOWN || c == SM_SC_LAND) && hl_left(w, vi) == 0)
            r->free_at = (s32)t;
        if (c != last_cls && ncls < 12) {
            char nb[16];
            const char *sn = status_name(w, vi, nb, sizeof nb);
            size_t l = strlen(r->classes);
            snprintf(r->classes + l, sizeof r->classes - l, "%s%s(%s)@%ld", l ? " " : "", split_class_name(c), sn, t);
            last_cls = c;
            ncls++;
        }
        if (verbose && at->sm.id != last_ast && nacls < 14) {
            char nb[16];
            size_t l = strlen(r->aclasses);
            snprintf(r->aclasses + l, sizeof r->aclasses - l, "%s%s@%ld", l ? " " : "", status_name(w, at, nb, sizeof nb), t);
            last_ast = at->sm.id;
            nacls++;
        }
        char what[64];
        s32 mo = -1;
        if (!dead && c != SM_SC_ENTRY && bind_pose(w, vi, what, sizeof what, &mo)) {
            if (++bind_run >= 3) {
                if (!r->bind_ticks) snprintf(r->bind_what, sizeof r->bind_what, "%s @%ld (%s)", what, t, split_class_name(c));
                r->bind_ticks++;
            }
        } else {
            bind_run = 0;
        }
        prev = p;
        // done: the victim free again for 30 ticks after its last hit, and the attacker free too
        if (r->last_hit >= 0 && r->free_at >= 0 && t > r->free_at + 60 && class_free(class_of(w, at))) break;
        if (r->ko && t > r->last_hit + 60) break;
    }
    if (r->hold_n > 3) r->hold_off.x /= (f32)(r->hold_n - 3), r->hold_off.y /= (f32)(r->hold_n - 3);
    r->hold_n = r->hold_n > 3 ? r->hold_n - 3 : 0;
    r->damage = pct - pct0;
    r->connected = r->nhits > 0 || r->held_ticks > 0 || r->hidden_ticks > 0;
    r->launched = r->speed > 0.8F || r->travel > 15.0F;
    r->freed = r->free_at >= 0 || r->ko;
    r->ended_held = vi && (class_of(w, vi) == SM_SC_CAPTURE || held_by_boundary(w, vi));
    if (verbose)
        printf("    %-28s d%-3.0f hit %d x%d dmg %.1f lag v%d a%d held %d hid %d ang %d speed %.2f angle %.0f travel %.0f free %d held at (%.1f %.1f)%s%s%s\n      %s\n      atk: %s\n", label, (double)dist,
               r->connected, r->nhits, (double)r->damage, r->hitlag_v, r->hitlag_a, r->held_ticks, r->hidden_ticks, r->xangle, (double)r->speed, (double)r->angle,
               (double)r->travel, r->free_at, (double)r->hold_off.x, (double)r->hold_off.y, r->ko ? " KO" : "", r->thrown ? " thrown" : "", r->bind_ticks ? " BIND" : "", r->classes, r->aclasses);
    return true;
}

// --- the comparison ---------------------------------------------------------------------------------------------------

static void addf(char *why, size_t n, const char *fmt, double a, double b)
{
    size_t l = strlen(why);
    snprintf(why + l, n - l, l ? "; " : "");
    l = strlen(why);
    snprintf(why + l, n - l, fmt, a, b);
}

// What a foreign victim's run says against the baseline's; empty when it passes.
static void hits_compare(const HitRun *b, const HitRun *f, s32 vgame, char *why, size_t n)
{
    why[0] = 0;
    if (f->nan) addf(why, n, "non-finite position or percent%.0s%.0s", 0, 0);
    if (f->bind_ticks) {
        size_t l = strlen(why);
        snprintf(why + l, n - l, "%sT-pose %d ticks (%s)", l ? "; " : "", f->bind_ticks, f->bind_what);
    }
    if (f->nocap_ticks > 2) addf(why, n, "no captured pose: held %.0f ticks in its motion from before the grab (%.0f)", f->nocap_ticks, f->nocap_motion);
    if (b->connected && !f->connected) {
        addf(why, n, "missed (the baseline hit %.0f times for %.1f)", b->nhits, b->damage);
        return;
    }
    if (!b->connected && f->connected) addf(why, n, "an extra hit (%.0f times, %.1f)", f->nhits, f->damage);
    if (!f->connected) return;
    // damage: the attacker's game's (SSB64's victims keep whole percent; a multi-hit may drop a hit on another body)
    f32 tol = vgame == SM_GAME_SSB64 ? 1.0F + 0.5F * (f32)f->nhits : 0.6F;
    if (fabsf(f->damage - b->damage) > tol + 0.12F * b->damage) addf(why, n, "damage %.1f (baseline %.1f)", f->damage, b->damage);
    if (b->held_ticks > 0 && f->held_ticks == 0) addf(why, n, "not held (the baseline was held %.0f ticks)%.0s", b->held_ticks, 0);
    if (b->held_ticks > 0 && f->held_ticks > 0 && (f->held_ticks * 3 < b->held_ticks || f->held_ticks > b->held_ticks * 3 + 30))
        addf(why, n, "held %.0f ticks (baseline %.0f)", f->held_ticks, b->held_ticks);
    // where it is held (its hold anchor from the attacker): the same place as the baseline's, in a band (a plain grab keeps another game's victim on its floor where
    // the attacker's own may be lifted to the hand: a few units in y). Brawl's Dives held another game's fighter 10 units low, Falcon in the air over it. Not
    // for the holds that take the fighter out of sight (Inhale, Egg Lay: a mouthful, then an egg each game draws its own way, the baseline's hidden)
    if (b->hold_n > 0 && f->hold_n > 0 && !b->hidden_ticks && !f->hidden_ticks && (fabsf(f->hold_off.x - b->hold_off.x) > 3.5F || fabsf(f->hold_off.y - b->hold_off.y) > 6.5F)) {
        size_t l = strlen(why);
        snprintf(why + l, n - l, "%sheld at (%.1f %.1f) from the attacker (baseline (%.1f %.1f))", l ? "; " : "", (double)f->hold_off.x, (double)f->hold_off.y,
                 (double)b->hold_off.x, (double)b->hold_off.y);
    }
    if (b->hidden_ticks > 0 && f->hidden_ticks == 0 && f->held_ticks == 0) addf(why, n, "not taken in (the baseline was hidden %.0f ticks)%.0s", b->hidden_ticks, 0);
    if (f->ended_held) addf(why, n, "still held at the end (%.0f ticks)%.0s", f->held_ticks, 0);
    if (b->launched && (b->speed > 1.0F || b->travel > 20.0F) && !f->launched && !f->ko) addf(why, n, "not launched (speed %.2f; baseline %.2f)", f->speed, b->speed);
    if (b->launched && f->launched && b->speed > 0.8F && f->speed > 0.8F) {
        // (a speed off with the distance travelled in line is the measure's: a thrown fighter's first ticks still carry its hold)
        f32 ratio = f->speed / b->speed, tr = b->travel > 1.0F ? f->travel / b->travel : 1.0F;
        if ((ratio < 0.55F || ratio > 1.8F) && (tr < 0.5F || tr > 2.0F)) addf(why, n, "launch speed %.2f (baseline %.2f)", f->speed, b->speed);
        // (a Sakurai angle is the victim's game's own rule: a weak one stays on the floor in one game, lifts in another)
        f32 da = fabsf(f->angle - b->angle);
        if (da > 180.0F) da = 360.0F - da;
        if (da > 30.0F && !(f->sakurai && fabsf(f->angle) < 50.0F && fabsf(b->angle) < 50.0F))
            addf(why, n, "launch angle %.0f (baseline %.0f)", f->angle, b->angle);
    }
    if (b->freed && !b->ko && !f->freed) addf(why, n, "never actionable again (baseline after %.0f ticks)%.0s", b->free_at - b->last_hit, 0);
    if (b->freed && f->freed && !b->ko && !f->ko && b->free_at > b->last_hit && f->free_at > f->last_hit) {
        f32 sb = (f32)(b->free_at - b->last_hit), sf = (f32)(f->free_at - f->last_hit);
        if (sf > sb * 2.2F + 20.0F || sf < sb * 0.4F - 10.0F) addf(why, n, "actionable after %.0f ticks (baseline %.0f)", sf, sb);
    }
    if (b->ko != f->ko) addf(why, n, f->ko ? "KO'd (the baseline wasn't)%.0s%.0s" : "not KO'd (the baseline was)%.0s%.0s", 0, 0);
}

// --- known failures ---------------------------------------------------------------------------------------------------
#define HITS_KNOWN_MAX 1024
static struct { char atk[48], move[24], vic[48]; } s_known[HITS_KNOWN_MAX];
static s32 s_nknown;

static bool hits_load_known(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return false;
    char ln[512];
    while (fgets(ln, sizeof ln, f) && s_nknown < HITS_KNOWN_MAX) {
        if (ln[0] == '#' || ln[0] == '\n') continue;
        if (sscanf(ln, "%47s %23s %47s", s_known[s_nknown].atk, s_known[s_nknown].move, s_known[s_nknown].vic) == 3) s_nknown++;
    }
    fclose(f);
    return true;
}

// "<attacker> <move> <victim>"; '*' matches any victim (or any move)
static bool hits_known(const char *atk, const char *move, const char *vic)
{
    for (s32 i = 0; i < s_nknown; i++)
        if (!strcmp(s_known[i].atk, atk) && (!strcmp(s_known[i].move, "*") || !strcmp(s_known[i].move, move)) &&
            (!strcmp(s_known[i].vic, "*") || !strcmp(s_known[i].vic, vic)))
            return true;
    return false;
}

// --- one attacker -----------------------------------------------------------------------------------------------------

static bool name_in(const char *list, const char *name)
{
    if (!list) return true;
    size_t n = strlen(name);
    for (const char *p = list; *p;) {
        const char *e = strchr(p, ',');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l == n && !strncmp(p, name, n)) return true;
        if (!e) break;
        p = e + 1;
    }
    return false;
}

typedef struct HitsTally { int runs, pass, fail, known, nobase; } HitsTally;

static int hits_attacker(const char *atk_name, const char *vic_name, const char *moves, bool verbose, HitsTally *tally)
{
    s32 ag = 0, ak = -1;
    if (!xgamesim_fighter(atk_name, &ag, &ak)) {
        printf("hits: %s: no such fighter\n", atk_name);
        return 0;
    }
    // victims: the attacker's game's first, then the others in game order
    s32 vg[SM_GAME_COUNT], vk[SM_GAME_COUNT], nv = 0;
    char vn[SM_GAME_COUNT][48];
    for (s32 pass = 0; pass < 2; pass++)
        for (s32 g = 1; g < SM_GAME_COUNT; g++) {
            if ((pass == 0) != (g == ag)) continue;
            const char *const *fb = NULL;
            for (u32 i = 0; i < SM_ARRAY_COUNT(kVicFallback); i++)
                if (!strcmp(kVicFallback[i][0], vic_name)) fb = kVicFallback[i];
            const char *try_[5] = { vic_name, fb ? fb[1] : NULL, fb && fb[1] ? fb[2] : NULL, NULL, NULL };
            for (s32 k = 0; k < 3 && try_[k]; k++) {
                char full[64];
                snprintf(full, sizeof full, "%s:%s", kGameName[g], try_[k]);
                s32 gg = 0, kk = -1;
                if (xgamesim_fighter(full, &gg, &kk)) {
                    vg[nv] = gg, vk[nv] = kk;
                    snprintf(vn[nv], sizeof vn[nv], "%s", full);
                    nv++;
                    break;
                }
            }
        }
    if (!nv || vg[0] != ag) {
        printf("hits: %s: no %s victim of its own game\n", atk_name, vic_name);
        return 0;
    }
    // the assets: the attacker, the victims, the attacker's game's flat stage
    MatchKey key;
    memset(&key, 0, sizeof key);
    if (!xgamesim_stage(kFlatStage[ag], &key.stage_game, &key.stage)) return 0;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) key.kinds[i] = -1;
    key.games[0] = ag, key.kinds[0] = ak, key.nchars = 1;
    for (s32 i = 0; i < nv && key.nchars < MATCH_KEY_CHARS; i++) {
        bool have = false;
        for (s32 j = 0; j < key.nchars; j++) have |= key.games[j] == vg[i] && key.kinds[j] == vk[i];
        if (!have) key.games[key.nchars] = vg[i], key.kinds[key.nchars++] = vk[i];
    }
    char err[256];
    u64 hash = 0;
    double ms = 0;
    MatchAssets *a = asset_cache_build_detached(&key, &hash, &ms, err, sizeof err);
    if (!a) {
        printf("hits: %s: no assets (%s)\n", atk_name, err);
        return 0;
    }
    s32 achr = asset_char_for(a, ag, ak);
    int bad = 0;
    for (u32 mi = 0; mi < SM_ARRAY_COUNT(kMoves); mi++) {
        const HitMove *m = &kMoves[mi];
        // (items only when named: their fighters'; so is the A spit, Brawl Kirby's)
        if (!name_in(moves, m->name) || (!moves && (!strcmp(m->cat, "item") || !strcmp(m->name, "inhale_a")))) continue;
        // the baseline: the first distance the attacker's own game's victim is hit at
        HitRun base;
        f32 dist = 0.0F;
        s32 vchr0 = asset_char_for(a, vg[0], vk[0]);
        for (s32 d = 0; d < 6 && m->dist[d]; d++) {
            if (!hits_run(a, achr, vchr0, m, (f32)m->dist[d], &base, false, vn[0])) break;
            if (base.connected) {
                dist = (f32)m->dist[d];
                break;
            }
        }
        if (dist == 0.0F) {
            printf("hits: %s %s: no contact with its own game's %s at any distance (left out)\n", atk_name, m->name, vn[0]);
            tally->nobase++;
            continue;
        }
        if (verbose) {
            printf("  %s %s (%s) at %.0f:\n", atk_name, m->name, m->cat, (double)dist);
            hits_run(a, achr, vchr0, m, dist, &base, true, vn[0]);
        }
        if (base.bind_ticks) printf("hits: NATIVE %s %s %s: T-pose %d ticks (%s)\n", atk_name, m->name, vn[0], base.bind_ticks, base.bind_what);
        if (base.nocap_ticks > 2) printf("hits: NATIVE %s %s %s: no captured pose %d ticks (motion %d)\n", atk_name, m->name, vn[0], base.nocap_ticks, base.nocap_motion);
        for (s32 v = 1; v < nv; v++) {
            HitRun f;
            s32 vchr = asset_char_for(a, vg[v], vk[v]);
            if (vchr < 0 || !hits_run(a, achr, vchr, m, dist, &f, verbose, vn[v])) {
                printf("hits: %s %s %s: couldn't run\n", atk_name, m->name, vn[v]);
                continue;
            }
            tally->runs++;
            char why[512];
            hits_compare(&base, &f, vg[v], why, sizeof why);
            // a miss at the baseline's distance: try the others (a smaller body out of reach is a size difference)
            if (!f.connected && base.connected) {
                for (s32 d = 0; d < 6 && m->dist[d]; d++) {
                    HitRun g;
                    if ((f32)m->dist[d] == dist || !hits_run(a, achr, vchr, m, (f32)m->dist[d], &g, false, vn[v]) || !g.connected) continue;
                    size_t l = strlen(why);
                    snprintf(why + l, sizeof why - l, " (hits at %d)", (int)m->dist[d]);
                    break;
                }
            }
            if (!why[0]) {
                tally->pass++;
                if (getenv("XG_PASS")) printf("hits: PASS %s %s %s\n", atk_name, m->name, vn[v]);   // (for the tables: XG_PASS=1)
                continue;
            }
            bool known = hits_known(atk_name, m->name, vn[v]);
            if (known) tally->known++;
            else tally->fail++, bad++;
            printf("hits: %s %s %s %s: %s\n", known ? "KNOWN" : "FAIL", atk_name, m->name, vn[v], why);
            fflush(stdout);
        }
    }
    match_assets_free(a);
    free(a);
    return bad;
}

// --- the defence check (--defend): counters, reflectors and absorbers against every game's attacks --------------------
// A defender (a counter, reflector or absorber) stands at a fixed spot and uses its special against an attacker's
// projectile or physical move: first the defender's own game's attacker (the baseline), then the same fighter of every
// other game. The defence's timing comes from a run without it (the tick the attack first lands): it is pressed a lead
// before that, the leads tried in order until one defends (the baseline's first, for the foreign runs). Per run: the
// defender's damage, whether a projectile was reflected (the article's credit turned to the defender, a reflect event or
// its flight turned round by the defender), its speed before and after, absorbed (an absorb event or a heal), the
// attacker's damage (a counter's hit, the reflected projectile's), and a T-pose of either fighter. A foreign run fails
// when it isn't defended where the baseline was, when its outcome (reflect / absorb / counter) differs, when a reflected
// projectile keeps its thrower's credit or doesn't come back to hit it, when a counter's hit misses, or when the counter's
// or the reflect's damage (to the attack's own) or the reflect's speed change is off the baseline's by a band.

// The attacks: the player's projectiles (each game's fighter of that name), and two physical moves for the counters.
typedef struct DefSrc {
    const char *fighter, *name;
    u8 phys;                 // 1: a physical move (counters only); 2: an item thrown (catches only)
    u8 skip;                 // games (1 << SmGame) this entry isn't for: a later entry of the same name is, or the game hasn't the move
    s16 dist[5];             // attacker - defender distances (canonical units), the first the attack lands at in the plain run
    HitStep step[4];
} DefSrc;
#define B_ SM_PAD_B
static const DefSrc kDefSrc[] = {
    // (SSB64: Samus has no side special and Link no bow; Link's boomerang and Ness's PK Fire are their neutral specials)
    { "fox", "fox.neutral_b", 0, 0, { 50, 36, 70, 24, 0 }, { { 0, 2, 0, 0, 0, 0, B_ } } },
    { "samus", "samus.neutral_b", 0, 0, { 50, 36, 70, 24, 0 }, { { 0, 2, 0, 0, 0, 0, B_ }, { 22, 24, 0, 0, 0, 0, B_ } } },
    { "samus", "samus.side_b", 0, 1 << SM_GAME_SSB64, { 50, 36, 70, 24, 0 }, { { 0, 3, 127, 0, 0, 0, B_ } } },
    { "link", "link.neutral_b", 0, 1 << SM_GAME_SSB64, { 50, 36, 70, 24, 0 }, { { 0, 2, 0, 0, 0, 0, B_ } } },
    { "link", "link.side_b", 0, 1 << SM_GAME_SSB64, { 40, 30, 55, 20, 0 }, { { 0, 3, 127, 0, 0, 0, B_ } } },
    { "mario", "mario.neutral_b", 0, 0, { 40, 30, 55, 20, 0 }, { { 0, 2, 0, 0, 0, 0, B_ } } },
    { "pikachu", "pikachu.neutral_b", 0, 0, { 40, 30, 55, 20, 0 }, { { 0, 2, 0, 0, 0, 0, B_ } } },
    { "ness", "ness.side_b", 0, 1 << SM_GAME_SSB64, { 40, 30, 55, 20, 0 }, { { 0, 3, 127, 0, 0, 0, B_ } } },
    { "link", "link.side_b", 0, (u8)~(1 << SM_GAME_SSB64), { 40, 30, 55, 20, 0 }, { { 0, 2, 0, 0, 0, 0, SM_PAD_B } } },
    { "ness", "ness.side_b", 0, (u8)~(1 << SM_GAME_SSB64), { 40, 30, 55, 20, 0 }, { { 0, 2, 0, 0, 0, 0, SM_PAD_B } } },
    // items: pulled with the down special, smash-thrown forward (the catches)
    { "peach", "peach.turnip", 2, 1 << SM_GAME_SSB64, { 40, 30, 55, 20, 0 }, { { 0, 3, 0, -127, 0, 0, SM_PAD_B }, { 40, 42, 127, 0, 0, 0, SM_PAD_A } } },
    { "link", "link.bomb", 2, 1 << SM_GAME_SSB64, { 40, 30, 55, 20, 0 }, { { 0, 3, 0, -127, 0, 0, SM_PAD_B }, { 40, 42, 127, 0, 0, 0, SM_PAD_A } } },
    { "mario", "mario.fsmash", 1, 0, { 16, 12, 20, 26, 0 }, { { 0, 3, 0, 0, 127, 0, 0 } } },
    { "mario", "mario.jab", 1, 0, { 10, 14, 7, 18, 0 }, { { 0, 2, 0, 0, 0, 0, SM_PAD_A } } },
};
#undef B_

// The defenders: a fighter, its special (n: neutral, s: side toward the attacker, d: down), what it is.
enum { DEF_COUNTER, DEF_REFLECT, DEF_ABSORB, DEF_CATCH };
typedef struct DefSpec { const char *fighter; char dir; u8 kind; } DefSpec;
static const DefSpec kDefSpec[] = {
    { "marth", 'd', DEF_COUNTER }, { "roy", 'd', DEF_COUNTER }, { "ike", 'd', DEF_COUNTER }, { "lucina", 'd', DEF_COUNTER },
    { "peach", 'n', DEF_COUNTER }, { "shulk", 'd', DEF_COUNTER }, { "gekkouga", 'd', DEF_COUNTER }, { "littlemac", 'd', DEF_COUNTER },
    { "palutena", 'd', DEF_COUNTER }, { "kamui", 'd', DEF_COUNTER }, { "jack", 'd', DEF_COUNTER }, { "lucario", 'd', DEF_COUNTER },
    { "fox", 'd', DEF_REFLECT }, { "falco", 'd', DEF_REFLECT }, { "wolf", 'd', DEF_REFLECT }, { "mario", 's', DEF_REFLECT },
    { "pit", 'd', DEF_REFLECT }, { "zelda", 'n', DEF_REFLECT }, { "ness", 'd', DEF_ABSORB }, { "lucas", 'd', DEF_ABSORB },
    { "mario", 'a', DEF_CATCH },   // (an item thrown at him caught with A)
};
static const char *const kDefKind[] = { "counter", "reflector", "absorber", "catcher" };
static const s8 kLeads[] = { 8, 5, 12, 3, 16, 1, 22 };

typedef struct DefRun {
    bool ran, nan, ko_def, ko_atk, defended, reflected, absorbed, credit_moved, bind, caught;
    s32 contact;             // the plain run: the tick the attack first lands (-1: never)
    s32 refl_tick;
    f32 def_dmg, atk_dmg, spd_before, spd_after;
    f32 rmul;                // the reflector's speed multiplier while it was up (the shared Reflector's)
    char bind_what[80];
} DefRun;

static SmPad def_pad(const DefSpec *d, long t, long press)
{
    SmPad p = { 0 };
    if (press < 0 || t < press || t >= press + 20) return p;
    if (d->dir == 'a') {   // a catch: A tapped
        if (t < press + 2) p.buttons = SM_PAD_A;
        return p;
    }
    p.buttons = SM_PAD_B;
    if (t < press + 3) {
        if (d->dir == 'd') p.sy = -127;
        else if (d->dir == 's') p.sx = -127;   // (the defender faces left, toward the attacker)
    }
    return p;
}

static SmPad src_pad(const DefSrc *s, long t)
{
    SmPad p = { 0 };
    for (s32 k = 0; k < 4 && s->step[k].to > s->step[k].from; k++) {
        const HitStep *st = &s->step[k];
        if (t < st->from || t >= st->to) continue;
        p.sx = st->sx, p.sy = st->sy, p.cx = st->cx, p.cy = st->cy;
        p.buttons |= st->buttons;
    }
    return p;
}

#define DEF_TICKS 360
// One run: the attacker (port 0) at -dist/2 facing right, the defender (port 1) at +dist/2 facing left, on the defender's
// game's flat stage. press < 0: the plain run (no defence).
static bool def_run(MatchAssets *a, s32 atk_chr, s32 def_chr, const DefSrc *s, const DefSpec *d, f32 dist, long press, DefRun *r, bool verbose)
{
    memset(r, 0, sizeof *r);
    r->contact = r->refl_tick = -1;
    sim_init(&s_sim, a, 1, SM_MAX_ENTITIES);
    SimSlot slots[2] = { { (CharId)atk_chr, 0 }, { (CharId)def_chr, 1 } };
    if (!sim_start_match(&s_sim, slots, 2)) return false;
    World *w = &s_sim.world;
    SmPad pads[2] = { { 0 }, { 0 } };
    for (s32 t = 0; t < 30; t++) sim_step_pads(&s_sim, pads, 2);
    Entity *at = fighter_of_port(w, 0), *de = fighter_of_port(w, 1);
    if (!at || !de) return false;
    f32 sa = canon(w, at), sd = canon(w, de);
    f32 floor_y = de->posture.pos.y * sd;
    if (!sim_place_body(&s_sim, at, -dist * 0.5F / sa, (floor_y + 2.0F) / sa, 1)) return false;
    if (!sim_place_body(&s_sim, de, dist * 0.5F / sd, (floor_y + 2.0F) / sd, -1)) return false;
    for (s32 t = 0; t < HITS_SETTLE; t++) sim_step_pads(&s_sim, pads, 2);
    at = fighter_of_port(w, 0), de = fighter_of_port(w, 1);
    r->ran = true;
    const s32 ai = (s32)(at - w->entities), di = (s32)(de - w->entities);
    f32 apct = at->fighter.percent, dpct = de->fighter.percent;
    // the attacker's articles: each slot's first credit, its last position and its flight's speed (canonical units)
    static s8 first_credit[SM_MAX_ENTITIES];
    static Vec2 last[SM_MAX_ENTITIES];
    static f32 vx_last[SM_MAX_ENTITIES], spd_last[SM_MAX_ENTITIES];
    static u8 seen[SM_MAX_ENTITIES];
    memset(seen, 0, sizeof seen);
    s32 bind_run[2] = { 0, 0 };
    long quiet = -1;
    s32 last_ds = -1, last_as = -1, nds = 0;
    char dst[320] = "";
    for (long t = 0; t < DEF_TICKS; t++) {
        pads[0] = src_pad(s, t);
        pads[1] = def_pad(d, t, press);
        sim_step_pads(&s_sim, pads, 2);
        at = fighter_of_port(w, 0), de = fighter_of_port(w, 1);
        if (!at || !de) break;
        if (!isfinite(at->fighter.percent) || !isfinite(de->fighter.percent) || !isfinite(de->posture.pos.x) || !isfinite(at->posture.pos.x)) r->nan = true;
        u8 cd = class_of(w, de), ca = class_of(w, at);
        if (de->hit.reflect.mode & SM_RFL_REFLECT) r->rmul = de->hit.reflect.speed_mul;
        if (cd == SM_SC_DEAD || cd == SM_SC_REVIVE) r->ko_def = true;
        if (ca == SM_SC_DEAD || ca == SM_SC_REVIVE) r->ko_atk = true;
        if (verbose && (de->sm.id != last_ds || at->sm.id != last_as) && nds < 16) {
            char nb[16], nb2[16];
            size_t l = strlen(dst);
            snprintf(dst + l, sizeof dst - l, " %s/%s@%ld", status_name(w, de, nb, sizeof nb), status_name(w, at, nb2, sizeof nb2), t);
            last_ds = de->sm.id, last_as = at->sm.id, nds++;
        }
        if (de->fighter.percent > dpct + 0.01F) {
            if (r->contact < 0) r->contact = (s32)t;
            r->def_dmg += de->fighter.percent - dpct;
        } else if (de->fighter.percent < dpct - 0.01F) {
            r->absorbed = true;   // a heal
        }
        dpct = de->fighter.percent;
        if (at->fighter.percent > apct + 0.01F) r->atk_dmg += at->fighter.percent - apct;
        apct = at->fighter.percent;
        for (u32 k = 0; k < w->hitlog.n; k++) {
            const HitEvent *ev = &w->hitlog.ev[k];
            if (verbose && ev->victim == ai && ev->kind == SM_HEV_DAMAGE) printf("        t%ld atk DAMAGE %.2f (by %d)\n", t, (double)ev->damage, ev->attacker);
            if (verbose && ev->victim == di && ev->kind == SM_HEV_SHIELD) printf("        t%ld def SHIELD contact %.2f (by %d)\n", t, (double)ev->damage, ev->attacker);
            if (ev->victim != di) continue;
            if (ev->kind == SM_HEV_REFLECT && r->refl_tick < 0) r->reflected = true, r->refl_tick = (s32)t;
            if (ev->kind == SM_HEV_ABSORB) r->absorbed = true;
            if (r->contact < 0 && (ev->kind == SM_HEV_REFLECT || ev->kind == SM_HEV_ABSORB || ev->kind == SM_HEV_HIT || ev->kind == SM_HEV_SHIELD)) r->contact = (s32)t;
        }
        Vec2 dp = { de->posture.pos.x * canon(w, de), de->posture.pos.y * canon(w, de) };
        for (s32 i = 0; i < w->nentities; i++) {
            Entity *e = &w->entities[i];
            if (e->kind != SM_KIND_ARTICLE) {
                seen[i] = 0;
                continue;
            }
            f32 sc = canon(w, e);
            Vec2 p = { e->posture.pos.x * sc, e->posture.pos.y * sc };
            if (!seen[i]) {
                seen[i] = 1, first_credit[i] = e->art.credit, last[i] = p, vx_last[i] = 0.0F, spd_last[i] = 0.0F;
                continue;
            }
            if (first_credit[i] != ai) continue;
            if (verbose && getenv("XG_ARTS") && t < 120)
                printf("        t%ld art %d game %d kind %d (%.1f %.1f) credit %d hb0 %d dmg %.1f\n", t, (int)i, (int)e->game, (int)e->art.kind, (double)p.x, (double)p.y, (int)e->art.credit,
                       (int)e->hit.hb[0].state, (double)e->hit.hb[0].damage);
            f32 vx = p.x - last[i].x, vy = p.y - last[i].y, sp = sqrtf(vx * vx + vy * vy);
            if (e->art.credit == di && !r->credit_moved) r->credit_moved = true, r->reflected = true;
            // turned round by the defender: it flew toward it (+x), now away, close to it (its speeds; a reflect is the event or the credit:
            // a boomerang turns round on its own, a shot bounces off a counter's part)
            if (vx_last[i] > 0.05F && vx < -0.05F && fabsf(p.x - dp.x) < 30.0F && r->spd_after == 0.0F) {
                r->spd_before = spd_last[i];
                r->spd_after = -1.0F;   // (the next tick's)
            } else if (r->spd_after < 0.0F && vx < 0.0F) {
                r->spd_after = sp;
            }
            if (sp > 0.0F && vx > 0.0F) spd_last[i] = sp;
            vx_last[i] = vx, last[i] = p;
        }
        // a T-pose on either side
        for (s32 side = 0; side < 2; side++) {
            Entity *e = side ? de : at;
            u8 c = side ? cd : ca;
            char what[64];
            s32 mo = -1;
            if (c != SM_SC_DEAD && c != SM_SC_REVIVE && c != SM_SC_ENTRY && bind_pose(w, e, what, sizeof what, &mo)) {
                if (++bind_run[side] >= 3 && !r->bind) {
                    r->bind = true;
                    snprintf(r->bind_what, sizeof r->bind_what, "%s %s @%ld", side ? "defender" : "attacker", what, t);
                }
            } else {
                bind_run[side] = 0;
            }
        }
        // done: both free for 40 ticks after the defence (or the hit)
        long since = press >= 0 ? press + 40 : (r->contact >= 0 ? r->contact + 10 : DEF_TICKS);
        if (t > since && class_free(cd) && class_free(ca) && hl_left(w, de) == 0) {
            if (quiet < 0) quiet = t;
            if (t > quiet + 40) break;
        } else {
            quiet = -1;
        }
    }
    if (r->spd_after < 0.0F) r->spd_after = 0.0F;
    r->defended = press >= 0 && r->def_dmg < 0.05F;
    r->caught = d->kind == DEF_CATCH && r->defended && r->credit_moved;   // (the item his now)
    if (verbose)
        printf("      press %ld: contact %d def_dmg %.1f atk_dmg %.1f%s%s%s refl@%d speed %.2f -> %.2f%s%s%s %s\n", press, r->contact, (double)r->def_dmg,
               (double)r->atk_dmg, r->defended ? " DEFENDED" : "", r->reflected ? " REFLECTED" : "", r->absorbed ? " ABSORBED" : "", r->refl_tick,
               (double)r->spd_before, (double)r->spd_after, r->credit_moved ? " credit" : "", r->ko_def ? " KO(def)" : "", r->ko_atk ? " KO(atk)" : "",
               r->bind ? r->bind_what : "");
    if (verbose) printf("        def/atk:%s\n", dst);
    return true;
}

// The outcome as one word: what the defence did.
static const char *def_outcome(const DefRun *r)
{
    if (!r->defended) return "hit";
    if (r->caught) return "caught";
    if (r->absorbed) return "absorb";   // (an absorber may hand the shot over too: Ultimate's PSI Magnet)
    if (r->reflected) return "reflect";
    if (r->atk_dmg > 0.05F) return "counter";
    return "defended";
}

// The plain run's contact, then a press at each lead until one defends (`first`: the lead tried first). Returns the lead,
// or -1 (r: the last try).
static s32 def_try(MatchAssets *a, s32 achr, s32 dchr, const DefSrc *s, const DefSpec *d, f32 dist, const DefRun *plain, s32 first, DefRun *r, bool verbose)
{
    s32 order[SM_ARRAY_COUNT(kLeads) + 1], n = 0;
    if (first > 0) order[n++] = first;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kLeads); i++)
        if (kLeads[i] != first) order[n++] = kLeads[i];
    for (s32 i = 0; i < n; i++) {
        long press = plain->contact - order[i];
        if (press < 0) continue;
        if (!def_run(a, achr, dchr, s, d, dist, press, r, verbose)) return -1;
        if (r->defended) return order[i];
    }
    return -1;
}

static void def_compare(const DefSpec *d, const DefSrc *s, const DefRun *bp, const DefRun *b, const DefRun *fp, const DefRun *f, s32 flead, char *why, size_t n)
{
    why[0] = 0;
    if (f->nan) addf(why, n, "non-finite position or percent%.0s%.0s", 0, 0);
    if (f->bind) {
        size_t l = strlen(why);
        snprintf(why + l, n - l, "%sT-pose (%s)", l ? "; " : "", f->bind_what);
    }
    if (fp->contact < 0) {
        addf(why, n, "the attack never lands on it, even undefended%.0s%.0s", 0, 0);
        return;
    }
    if (flead < 0) {
        size_t l = strlen(why);
        snprintf(why + l, n - l, "%snot %s (%s at every lead; the baseline did: %s)", l ? "; " : "", d->kind == DEF_COUNTER ? "countered" : d->kind == DEF_REFLECT ? "reflected" : d->kind == DEF_CATCH ? "caught" : "absorbed",
                 def_outcome(f), def_outcome(b));
        return;
    }
    const char *ob = def_outcome(b), *of = def_outcome(f);
    // (a counter against a shot: it triggered, whatever came of its strike (the thrower is far off; Double Team appears by the shot) or of
    // Toad's spores; the shot's own game decides whether it bounces off or ends)
    if (d->kind == DEF_COUNTER && s->phys != 1) ob = of = "countered";
    if (strcmp(ob, of)) {
        size_t l = strlen(why);
        snprintf(why + l, n - l, "%s%s (the baseline: %s)", l ? "; " : "", of, ob);
    }
    if (f->reflected) {
        if (!f->credit_moved && b->credit_moved) addf(why, n, "the reflected projectile keeps its thrower's credit%.0s%.0s", 0, 0);
        if (f->atk_dmg < 0.05F && b->atk_dmg > 0.05F) addf(why, n, "the reflected projectile doesn't hit its thrower (the baseline's did %.1f)%.0s", b->atk_dmg, 0);
        // its damage to the attack's own (the reflector's multiplier) and its speed change, against the baseline's
        if (f->atk_dmg > 0.05F && b->atk_dmg > 0.05F && fp->def_dmg > 0.05F && bp->def_dmg > 0.05F) {
            f32 rb = b->atk_dmg / bp->def_dmg, rf = f->atk_dmg / fp->def_dmg;
            if (rf < rb * 0.6F - 1.0F / fp->def_dmg || rf > rb * 1.8F + 1.0F / fp->def_dmg) addf(why, n, "reflected damage x%.2f of the shot's (baseline x%.2f)", rf, rb);
        }
        if (f->spd_before > 0.05F && b->spd_before > 0.05F && f->spd_after > 0.0F && b->spd_after > 0.0F) {
            // (the shot's own game moves it after the reflect: a missile that slows and speeds up again, a ball that falls; so the speed's
            // change is right when it is near the baseline's or the reflector's own multiplier)
            f32 rb = b->spd_after / b->spd_before, rf = f->spd_after / f->spd_before, rm = f->rmul > 0.0F ? f->rmul : rb;
            bool near_b = rf >= rb * 0.7F && rf <= rb * 1.4F, near_m = rf >= rm * 0.7F && rf <= rm * 1.4F;
            if (!near_b && !near_m) addf(why, n, "reflected speed x%.2f (baseline x%.2f)", rf, rb);
        }
    }
    if (!strcmp(ob, "counter") && !strcmp(of, "counter") && s->phys == 1) {
        // a counter's hit: the attack's damage times its multiplier (Smash 4, Ultimate, Brawl), or its own fixed damage (Melee)
        f32 rb = bp->def_dmg > 0.05F ? b->atk_dmg / bp->def_dmg : 0.0F, rf = fp->def_dmg > 0.05F ? f->atk_dmg / fp->def_dmg : 0.0F;
        // (a wide band: each game's damage multipliers (Ultimate's 1v1 1.2) sit on the attack's damage the ratio is taken against)
        bool fixed = fabsf(f->atk_dmg - b->atk_dmg) <= 0.6F + 0.12F * b->atk_dmg, mul = rf >= rb * 0.6F && rf <= rb * 1.8F;
        if (!fixed && !mul) addf(why, n, "counter damage %.1f (baseline %.1f)", f->atk_dmg, b->atk_dmg);
    }
    if (f->ko_def && !b->ko_def) addf(why, n, "the defender KO'd%.0s%.0s", 0, 0);
}

// Does the counter counter its own game's Mario's physical moves at all? (A counter its game doesn't simulate (Smash 4's Ike, Palutena,
// Shulk, Greninja) may still dodge a shot by its pose: its shots' rows would mean nothing.)
static bool def_counter_works(s32 dg, s32 dk, const DefSpec *d)
{
    char mn[48];
    snprintf(mn, sizeof mn, "%s:mario", kGameName[dg]);
    s32 mg = 0, mk = -1;
    if (!xgamesim_fighter(mn, &mg, &mk)) return true;
    MatchKey key;
    memset(&key, 0, sizeof key);
    if (!xgamesim_stage(kFlatStage[dg], &key.stage_game, &key.stage)) return true;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) key.kinds[i] = -1;
    key.games[0] = dg, key.kinds[0] = dk, key.games[1] = mg, key.kinds[1] = mk, key.nchars = 2;
    char err[256];
    u64 hash = 0;
    double ms = 0;
    MatchAssets *a = asset_cache_build_detached(&key, &hash, &ms, err, sizeof err);
    if (!a) return true;
    s32 dchr = asset_char_for(a, dg, dk), mchr = asset_char_for(a, mg, mk);
    bool works = false;
    for (u32 si = 0; si < SM_ARRAY_COUNT(kDefSrc) && !works; si++) {
        const DefSrc *s = &kDefSrc[si];
        if (s->phys != 1 || (s->skip & (1u << dg))) continue;
        for (s32 i = 0; i < 5 && s->dist[i] && !works; i++) {
            DefRun p, r;
            if (!def_run(a, mchr, dchr, s, d, (f32)s->dist[i], -1, &p, false) || p.contact < 0) continue;
            works = def_try(a, mchr, dchr, s, d, (f32)s->dist[i], &p, 0, &r, false) >= 0 && !strcmp(def_outcome(&r), "counter");
            break;
        }
    }
    match_assets_free(a);
    free(a);
    return works;
}

static int def_defender(const char *def_name, const DefSpec *d, const char *srcs, bool verbose, HitsTally *tally)
{
    s32 dg = 0, dk = -1;
    if (!xgamesim_fighter(def_name, &dg, &dk)) return 0;
    int bad = 0;
    if (d->kind == DEF_COUNTER && !def_counter_works(dg, dk, d)) {
        printf("defend: NATIVE %s *: its own game's counter counters none of its own Mario's moves (left out)\n", def_name);
        tally->nobase++;
        return 0;
    }
    for (u32 si = 0; si < SM_ARRAY_COUNT(kDefSrc); si++) {
        const DefSrc *s = &kDefSrc[si];
        if (!name_in(srcs, s->name)) continue;
        if ((s->phys == 1 && d->kind != DEF_COUNTER) || ((s->phys == 2) != (d->kind == DEF_CATCH))) continue;
        bool first = true;   // (the first entry of its name; the later ones only stand in for games the first skips)
        for (u32 k = 0; k < si; k++) first &= strcmp(kDefSrc[k].name, s->name) != 0;
        if (!first) continue;
        // the attackers: the defender's game's first; each with its game's entry of the name
        s32 ag[SM_GAME_COUNT], ak[SM_GAME_COUNT], na = 0;
        char an[SM_GAME_COUNT][48];
        const DefSrc *as[SM_GAME_COUNT];
        for (s32 pass = 0; pass < 2; pass++)
            for (s32 g = 1; g < SM_GAME_COUNT; g++) {
                if ((pass == 0) != (g == dg)) continue;
                const DefSrc *e = NULL;
                for (u32 k = si; k < SM_ARRAY_COUNT(kDefSrc) && !e; k++)
                    if (!strcmp(kDefSrc[k].name, s->name) && !(kDefSrc[k].skip & (1u << g))) e = &kDefSrc[k];
                if (!e) continue;
                snprintf(an[na], sizeof an[na], "%s:%s", kGameName[g], s->fighter);
                as[na] = e;
                if (xgamesim_fighter(an[na], &ag[na], &ak[na])) na++;
            }
        if (!na || ag[0] != dg) continue;
        MatchKey key;
        memset(&key, 0, sizeof key);
        if (!xgamesim_stage(kFlatStage[dg], &key.stage_game, &key.stage)) return bad;
        for (s32 i = 0; i < MATCH_KEY_CHARS; i++) key.kinds[i] = -1;
        key.games[0] = dg, key.kinds[0] = dk, key.nchars = 1;
        for (s32 i = 0; i < na && key.nchars < MATCH_KEY_CHARS; i++) {
            bool have = false;
            for (s32 j = 0; j < key.nchars; j++) have |= key.games[j] == ag[i] && key.kinds[j] == ak[i];
            if (!have) key.games[key.nchars] = ag[i], key.kinds[key.nchars++] = ak[i];
        }
        char err[256];
        u64 hash = 0;
        double ms = 0;
        MatchAssets *a = asset_cache_build_detached(&key, &hash, &ms, err, sizeof err);
        if (!a) {
            printf("defend: %s %s: no assets (%s)\n", def_name, s->name, err);
            continue;
        }
        s32 dchr = asset_char_for(a, dg, dk);
        // the baseline: the defender's game's attacker, at the first distance its attack lands
        DefRun bp, b;
        f32 dist = 0.0F;
        s32 bchr = asset_char_for(a, ag[0], ak[0]);
        for (s32 i = 0; i < 5 && s->dist[i]; i++) {
            if (!def_run(a, bchr, dchr, as[0], d, (f32)s->dist[i], -1, &bp, getenv("XG_ARTS") != NULL)) break;
            if (bp.contact >= 0) {
                dist = (f32)s->dist[i];
                break;
            }
        }
        if (dist == 0.0F) {
            printf("defend: %s %s: its own game's attack never lands (left out)\n", def_name, s->name);
            tally->nobase++;
            match_assets_free(a);
            free(a);
            continue;
        }
        if (verbose) printf("  %s (%s) vs %s at %.0f: plain contact %d dmg %.1f\n", def_name, kDefKind[d->kind], an[0], (double)dist, bp.contact, (double)bp.def_dmg);
        s32 blead = def_try(a, bchr, dchr, as[0], d, dist, &bp, 0, &b, verbose);
        if (blead < 0) {
            printf("defend: NATIVE %s %s %s: not defended at any lead (%s)\n", def_name, s->name, an[0], def_outcome(&b));
            tally->nobase++;
            match_assets_free(a);
            free(a);
            continue;
        }
        // (what its own game's defence must do for the check to mean anything: a counter counters a physical attack, a reflector reflects, an
        // absorber absorbs; else its own game's defence isn't there (a move not simulated, a shot it lets through) and the row is left out)
        const char *want = d->kind == DEF_REFLECT ? "reflect" : d->kind == DEF_ABSORB ? "absorb" : d->kind == DEF_CATCH ? "caught" : s->phys ? "counter" : NULL;
        if (want && strcmp(def_outcome(&b), want)) {
            printf("defend: NATIVE %s %s %s: its own game's defence: %s, not %s\n", def_name, s->name, an[0], def_outcome(&b), want);
            tally->nobase++;
            match_assets_free(a);
            free(a);
            continue;
        }
        if (b.bind) printf("defend: NATIVE %s %s %s: T-pose (%s)\n", def_name, s->name, an[0], b.bind_what);
        if (getenv("XG_PASS")) printf("defend: BASE %s %s %s: %s lead %d (shot %.1f, back %.1f, speed x%.2f)\n", def_name, s->name, an[0], def_outcome(&b), blead,
                                      (double)bp.def_dmg, (double)b.atk_dmg, b.spd_before > 0.05F ? (double)(b.spd_after / b.spd_before) : 0.0);
        for (s32 v = 1; v < na; v++) {
            DefRun fp, f;
            s32 achr = asset_char_for(a, ag[v], ak[v]);
            if (achr < 0 || !def_run(a, achr, dchr, as[v], d, dist, -1, &fp, getenv("XG_ARTS") != NULL)) {
                printf("defend: %s %s %s: couldn't run\n", def_name, s->name, an[v]);
                continue;
            }
            if (verbose) printf("    vs %s: plain contact %d dmg %.1f\n", an[v], fp.contact, (double)fp.def_dmg);
            // (a shot that never lands at this distance: the others, as the baseline's search)
            f32 fdist = dist;
            for (s32 i = 0; fp.contact < 0 && i < 5 && s->dist[i]; i++) {
                if ((f32)s->dist[i] == dist) continue;
                if (def_run(a, achr, dchr, as[v], d, (f32)s->dist[i], -1, &fp, false) && fp.contact >= 0) fdist = (f32)s->dist[i];
            }
            s32 flead = fp.contact >= 0 ? def_try(a, achr, dchr, as[v], d, fdist, &fp, blead, &f, verbose) : -1;
            if (fp.contact < 0) memset(&f, 0, sizeof f);
            tally->runs++;
            char why[512];
            def_compare(d, s, &bp, &b, &fp, &f, flead, why, sizeof why);
            if (!why[0]) {
                tally->pass++;
                if (getenv("XG_PASS"))
                    printf("defend: PASS %s %s %s: %s lead %d (shot %.1f, back %.1f, speed x%.2f)\n", def_name, s->name, an[v], def_outcome(&f), flead, (double)fp.def_dmg,
                           (double)f.atk_dmg, f.spd_before > 0.05F ? (double)(f.spd_after / f.spd_before) : 0.0);
                continue;
            }
            bool known = hits_known(def_name, s->name, an[v]);
            if (known) tally->known++;
            else tally->fail++, bad++;
            printf("defend: %s %s %s %s: %s\n", known ? "KNOWN" : "FAIL", def_name, s->name, an[v], why);
            fflush(stdout);
        }
        match_assets_free(a);
        free(a);
    }
    return bad;
}

// --defend [--def GAME:FIGHTER] [--src a,b]: one defender, or (--defend-all) every defender of kDefSpec in every game.
static int def_main(const char *def, const char *srcs, bool all, bool verbose, HitsTally *t)
{
    int bad = 0;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kDefSpec); i++) {
        const DefSpec *d = &kDefSpec[i];
        for (s32 g = 1; g < SM_GAME_COUNT; g++) {
            char name[64];
            snprintf(name, sizeof name, "%s:%s", kGameName[g], d->fighter);
            if (!all && !name_in(def, name)) continue;   // (--def a,b,...)
            s32 gg = 0, kk = -1;
            if (!xgamesim_fighter(name, &gg, &kk)) continue;
            if (d->dir == 's' && g == SM_GAME_SSB64) continue;   // (SSB64's Mario has no side special)
            bad += def_defender(name, d, srcs, verbose, t);
            fflush(stdout);
        }
    }
    return bad;
}

int xgamesim_hits_main(int argc, char **argv, GameDataPaths *gp)
{
    const char *atk = "ultimate:mario", *vic = "mario", *moves = NULL, *def = NULL, *srcs = NULL;
    bool all = false, defend = false, defend_all = false, verbose = getenv("XG_VERBOSE") != NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--hits")) continue;
        if (!strcmp(argv[i], "--atk") && i + 1 < argc) atk = argv[++i];
        else if (!strcmp(argv[i], "--vic") && i + 1 < argc) vic = argv[++i];
        else if (!strcmp(argv[i], "--moves") && i + 1 < argc) moves = argv[++i];
        else if (!strcmp(argv[i], "--hits-all")) all = true;
        else if (!strcmp(argv[i], "--defend")) defend = true;
        else if (!strcmp(argv[i], "--defend-all")) defend = defend_all = true;
        else if (!strcmp(argv[i], "--def") && i + 1 < argc) def = argv[++i], defend = true;
        else if (!strcmp(argv[i], "--src") && i + 1 < argc) srcs = argv[++i];
        else if (!strcmp(argv[i], "--hits-known") && i + 1 < argc) {
            if (!hits_load_known(argv[++i])) {
                fprintf(stderr, "xgamesim: can't read %s\n", argv[i]);
                return 2;
            }
        }
    }
    u32 every = 0;
    for (s32 g = 1; g < SM_GAME_COUNT; g++) every |= 1u << xgamesim_mgame(g);
    if ((gamedata_open(gp, every) & every) != every) {
        fprintf(stderr, "xgamesim: SKIP (the hit check needs every game's data)\n");
        return 77;
    }
    HitsTally t = { 0 };
    int bad = 0;
    if (defend) {
        bad += def_main(def ? def : "", srcs, defend_all, verbose, &t);
        printf("defend: %d runs: %d pass, %d failed, %d known; %d without a native defence\n", t.runs, t.pass, t.fail, t.known, t.nobase);
        if (!all) return bad ? 1 : 0;
        t = (HitsTally){ 0 };
    }
    if (all) {
        for (u32 i = 0; i < SM_ARRAY_COUNT(kAllAtk); i++) {
            bad += hits_attacker(kAllAtk[i].fighter, vic, moves ? moves : kAllAtk[i].moves, verbose, &t);
            fflush(stdout);
        }
    } else {
        bad += hits_attacker(atk, vic, moves, verbose, &t);
    }
    printf("hits: %d runs: %d pass, %d failed, %d known; %d moves without a baseline contact\n", t.runs, t.pass, t.fail, t.known, t.nobase);
    return bad ? 1 : 0;
}
