// sm_split.c — see sm_split.h (research/crossgame.md §18).
#include "sm_split.h"

#include <string.h>

#include "sm_env.h"
#include "sm_player.h"
#include "sm_sim.h"

const char *split_class_name(u8 c)
{
    static const char *const k[SM_SC_COUNT] = {
        "other", "wait", "walk", "dash", "run", "turn", "squat", "jumpsquat", "jump", "jump_air", "fall", "fall_special",
        "land", "shield", "shield_stun", "dodge", "attack", "attack_air", "special", "damage", "damage_fly", "down", "ledge",
        "catch", "capture", "thrown", "entry", "dead", "revive", "taunt",
    };
    return c < SM_SC_COUNT ? k[c] : "?";
}

f32 split_scale(const World *w, GameId g) { return sm_game_scale(world_assets(w), g, w->rules.xg_size); }

s32 split_side_of(const World *w, const Entity *e) { return w->split.on ? e->side : 0; }

s32 split_side_now(const World *w) { return sim_ofc(w)->split_side; }

// Exchange the stage state in place (World.stage's own part) with the other side's (SplitState.stage_b).
static void swap_bytes(void *a, void *b, size_t n)
{
    u8 tmp[512], *pa = a, *pb = b;
    while (n) {
        size_t k = n < sizeof tmp ? n : sizeof tmp;
        memcpy(tmp, pa, k);
        memcpy(pa, pb, k);
        memcpy(pb, tmp, k);
        pa += k, pb += k, n -= k;
    }
}

void split_side_as(World *w, s32 side)
{
    Sim *s = sim_of(w);
    if (!w->split.on || side < 0 || side > 1 || s->split_side == side) return;
    SplitStage *o = &w->split.stage_b;
    s32 n = w->stage.nobjects;
    w->stage.nobjects = o->nobjects;
    o->nobjects = n;
    swap_bytes(w->stage.obj, o->obj, sizeof o->obj);   // the stage's own objects (the pieces' stay)
    swap_bytes(w->stage.game, o->game, sizeof o->game);
    s->split_side = side;
    s->assets = s->split_assets[side];
}

f32 split_target(const SplitState *s, f32 pa, f32 pb)
{
    f32 t = s->mid + s->gain * (pa - pb);
    return t < s->lo ? s->lo : t > s->hi ? s->hi : t;
}

f32 split_anchor(const World *w, const Entity *e) { return e->posture.pos.x * split_scale(w, e->game); }

s32 split_wanted_side(const World *w, const Entity *e)
{
    s32 side = split_side_of(w, e);
    f32 x = split_anchor(w, e);
    if (side == 0 && x > w->split.line + w->split.margin) return 1;
    if (side == 1 && x < w->split.line - w->split.margin) return 0;
    return side;
}

const Entity *split_twin_c(const World *w, const Entity *e)
{
    s32 port = e->fighter.port, side = split_side_of(w, e);
    if (port < 0 || port >= SM_MAX_PORTS) return NULL;
    for (s32 i = 0; i < w->players[port].n; i++) {
        const Entity *b = player_body_c(w, port, i);
        if (b && b != e && (b->kind == SM_KIND_FIGHTER || b->kind == SM_KIND_DORMANT) && split_side_of(w, b) != side) return b;
    }
    return NULL;
}

Entity *split_twin(World *w, const Entity *e) { return (Entity *)split_twin_c(w, e); }

u8 split_class(const World *w, const Entity *e)
{
    const GameModule *g = entity_game(w, e);
    return g && g->split && g->split->klass ? g->split->klass(w, e) : (u8)SM_SC_OTHER;
}

// Back to the view and the side in place before a query switched them (a query from outside the tick leaves the
// World as it found it: the side in place is part of the snapshot's bytes).
static void view_back(World *w, GameId was, s32 side)
{
    sim_view_as(w, was);
    split_side_as(w, side);
}

void split_carry(World *w, const Entity *e, SplitCarry *c)
{
    memset(c, 0, sizeof *c);
    c->intangible = e->hit.body.intangible > 0 ? e->hit.body.intangible : 0;
    c->invincible = e->hit.body.invincible > 0 ? e->hit.body.invincible : 0;
    const GameModule *g = entity_game(w, e);
    if (!g || !g->split || !g->split->carry) return;
    s32 side = split_side_now(w);
    GameId was = sim_view_ent(w, e);
    g->split->carry(w, e, c);
    view_back(w, was, side);
    if (c->kind == SM_SCARRY_DAMAGE && c->frames < 1) {
        c->frames = 0;
        if (!c->tumble) c->kind = SM_SCARRY_IDLE;   // (a flinch with no hitstun left may act; a tumble falls on)
    } else if ((c->kind == SM_SCARRY_LAND || c->kind == SM_SCARRY_JUMPSQUAT) && c->frames < 1) {
        if (c->kind == SM_SCARRY_JUMPSQUAT) c->frames = 1;   // (the squat's last frame: it leaves the ground next)
        else c->kind = SM_SCARRY_IDLE;                        // (no lag left: it may act)
    }
}

bool split_holds(World *w, const Entity *e)
{
    const GameModule *g = entity_game(w, e);
    if (!g || !g->split || !g->split->holds) return false;
    s32 side = split_side_now(w);
    GameId was = sim_view_ent(w, e);
    bool r = g->split->holds(w, e);
    view_back(w, was, side);
    return r;
}

bool split_state_swappable(World *w, const Entity *e)
{
    if (split_class_swappable(split_class(w, e))) return true;
    SplitCarry c;
    split_carry(w, e, &c);
    return c.kind != SM_SCARRY_NONE;
}

// The nearest floor of the running game's view between `up` above and `down` below p: its line and height.
static s32 floor_near(World *w, Vec2 p, f32 up, f32 down, f32 *y)
{
    f32 dist = 0.0F;   // (the floor's height less the point's: <= 0)
    s32 line = env_floor_below(w, (Vec2){ p.x, p.y + up }, &dist);
    if (line < 0 || dist > 0.0F || -dist > up + down) return -1;
    *y = p.y + up + dist;
    return line;
}

#define SPLIT_GROUND_UP 3.0F     // canonical units above the old body's feet the twin's floor may be
#define SPLIT_GROUND_DOWN 3.0F   // ... and below
#define SPLIT_SWAP_VMAX 6.0F     // canonical units a tick: a larger move at a swap is a teleport's (split_swap_to)

// The twin's own floor under the body (its view of its own stage, the body's feet converted to its units): the
// line and the height, -1 without one.
static s32 twin_floor(World *w, const Entity *e, const Entity *t, f32 *y)
{
    f32 stw = split_scale(w, t->game), r = split_scale(w, e->game) / stw;
    s32 side = split_side_now(w);
    GameId was = sim_view_ent(w, t);
    s32 line = floor_near(w, (Vec2){ e->posture.pos.x * r, e->posture.pos.y * r }, SPLIT_GROUND_UP / stw, SPLIT_GROUND_DOWN / stw, y);
    view_back(w, was, side);
    return line;
}

s32 split_twin_floor(World *w, const Entity *e, f32 *y)
{
    const Entity *t = split_twin_c(w, e);
    f32 yy = 0.0F;
    s32 line = t ? twin_floor(w, e, t, &yy) : -1;
    if (y) *y = yy;
    return line;
}

bool split_locked(World *w, const Entity *e) { return split_locked_to(w, e, split_twin_c(w, e)); }

bool split_locked_to(World *w, const Entity *e, const Entity *t)
{
    const GameModule *g = entity_game(w, e), *gt = t ? entity_game(w, t) : NULL;
    if (!g || !g->split || !g->split->wake || e->kind != SM_KIND_FIGHTER) return true;
    if (!gt || !gt->split || !gt->split->wake) return true;
    s32 side = split_side_now(w);
    GameId was = sim_view_ent(w, e);
    bool locked = false;
    if (g->reviving && g->reviving(w, e)) locked = true;   // (the respawn platform: its timers carry once off it)
    else if (g->ko && g->ko(w, e)) locked = true;
    else if (e->situation == SM_LEDGE) locked = true;
    else if (g->xg && g->xg->hitlag_left && g->xg->hitlag_left(w, e) > 0) locked = true;
    else if (g->xg && g->xg->holding && g->xg->holding(w, e) >= 0) locked = true;
    else if (!split_class_swappable(split_class(w, e))) {
        SplitCarry c;
        split_carry(w, e, &c);
        if (c.kind == SM_SCARRY_NONE) locked = true;
        else if (c.kind == SM_SCARRY_LAND || c.kind == SM_SCARRY_JUMPSQUAT) {
            // the floor rule: a lag state carries only onto the twin's own floor (falling would cancel the lag)
            f32 y = 0.0F;
            if (e->situation != SM_GROUND || twin_floor(w, e, t, &y) < 0) locked = true;
        }
    }
    if (!locked && w->xholds.n) {   // either side of a hold across games
        s32 i = entity_index(w, e);
        for (u32 k = 0; k < w->xholds.n && k < SM_XHOLDS; k++)   // (the slots past n are free and zeroed: entity 0's, read as held)
            if (w->xholds.h[k].held >= 0 && (w->xholds.h[k].held == i || w->xholds.h[k].holder == i)) locked = true;
    }
    if (!locked && w->split.on && t->side != e->side) {
        // the twin would wake outside its own stage's blast zone (the other half's stage is narrower, higher or lower than
        // this one where the body crosses): it stays this body, on its own stage, rather than be KO'd by the other half's
        // blast zone the tick it wakes (research/crossgame.md §18.14)
        const f32 r = split_scale(w, e->game) / split_scale(w, t->game);
        const Vec2 p = { e->posture.pos.x * r, e->posture.pos.y * r };
        sim_view_ent(w, t);
        const Stage *st = world_stage(w);
        if (st && (p.x <= st->blast.left || p.x >= st->blast.right || p.y >= st->blast.top || p.y <= st->blast.bottom)) locked = true;
    }
    view_back(w, was, side);
    return locked;
}

// Each live hitbox's record of `from` copied for `to` (any entity's: fighters', articles'), in a free slot.
void split_carry_records(World *w, s8 from, s8 to)
{
    for (s32 i = 0; i < w->nentities; i++) {
        if (!entity_live(&w->entities[i])) continue;   // (a dormant body's hitboxes aren't out: it stays untouched)
        Hits *h = &w->entities[i].hit;
        for (s32 k = 0; k < SM_HITBOXES; k++) {
            Hitbox *hb = &h->hb[k];
            if (hb->state == SM_HB_OFF) continue;
            const HitRecord *r = hitbox_record(hb, from);
            if (!r || hitbox_record(hb, to)) continue;
            for (s32 j = 0; j < SM_HIT_RECORDS; j++)
                if (hb->rec[j].victim < 0) {
                    hb->rec[j] = *r;
                    hb->rec[j].victim = to;
                    break;
                }
        }
    }
}

bool split_swap(World *w, Entity *e)
{
    s32 port = e->fighter.port;
    if (!split_swap_to(w, e, split_twin(w, e))) return false;
    w->split.swaps[port]++;
    w->split.last_swap[port] = w->tick;
    return true;
}

bool split_swap_to(World *w, Entity *e, Entity *t)
{
    s32 port = e->fighter.port;
    if (!t || t == e || port < 0 || port >= SM_MAX_PORTS || t->fighter.port != port || player_body_c(w, port, t->fighter.body) != t) return false;
    const GameModule *ge = entity_game(w, e), *gt = entity_game(w, t);
    if (!gt->split || !gt->split->wake) return false;
    f32 se = split_scale(w, e->game), stw = split_scale(w, t->game), r = se / stw;   // e's units -> t's
    SplitWake wk;
    memset(&wk, 0, sizeof wk);
    wk.pos = (Vec3){ e->posture.pos.x * r, e->posture.pos.y * r, 0.0F };
    // this tick's move is the velocity (any game's: its kinetics are its own)
    wk.vel = (Vec2){ (e->posture.pos.x - e->posture.pos_prev.x) * r, (e->posture.pos.y - e->posture.pos_prev.y) * r };
    // ... unless it is a teleport's, not a move: a game's pos_prev isn't where the body was last tick just after a spawn, an
    // entrance or a revival (Melee's entrance ends with its collision's last position 10 under the fighter: ft_80082A68's
    // floor probe), and the twin woke with that as its speed (a Melee Link's entrance swapped to an Ultimate Jigglypuff
    // rose 860 units, playtest 2026-12-23). No state a swap leaves moves this far in a tick (the fastest runs and fast falls
    // are under 4); a carried hitstun's speed is carry.kb / carry.self, not this.
    {
        const f32 dx = (e->posture.pos.x - e->posture.pos_prev.x) * se, dy = (e->posture.pos.y - e->posture.pos_prev.y) * se;
        if (dx > SPLIT_SWAP_VMAX || dx < -SPLIT_SWAP_VMAX || dy > SPLIT_SWAP_VMAX || dy < -SPLIT_SWAP_VMAX) wk.vel = (Vec2){ 0.0F, 0.0F };
    }
    wk.facing = e->posture.facing < 0 ? -1 : 1;
    wk.floor_line = -1;
    wk.percent = e->fighter.percent;
    wk.source = -1;
    if (ge->split && ge->split->source) {   // (KO credit: the attacker the old body's damage is credited to)
        GameId v = sim_view_ent(w, e);
        wk.source = ge->split->source(w, e);
        sim_view_as(w, v);
    }
    u8 cls = split_class(w, e);
    wk.helpless = cls == SM_SC_FALL_SPECIAL;
    // a lag or damage state, and the timers: the frames as they are, the velocity's parts in the twin's units
    split_carry(w, e, &wk.carry);
    if (split_class_swappable(cls)) wk.carry.kind = SM_SCARRY_NONE;   // (the class's own wake)
    wk.carry.kb = (Vec2){ wk.carry.kb.x * r, wk.carry.kb.y * r };
    wk.carry.self = (Vec2){ wk.carry.self.x * r, wk.carry.self.y * r };
    s32 used = 0, max = 1, tused = 0, tmax = 1;
    GameId was = sim_view_ent(w, e);
    if (ge->split && ge->split->jumps) ge->split->jumps(w, e, &used, &max);
    sim_view_ent(w, t);   // the twin's side: its stage in place
    if (gt->split->jumps) gt->split->jumps(w, t, &tused, &tmax);
    if (max < 1) max = 1;
    if (tmax < 1) tmax = 1;
    if (used < 0) used = 0;
    if (used > max) used = max;
    wk.jumps_used = wk.helpless ? tmax : (used * tmax + max / 2) / max;
    if (e->situation == SM_GROUND) {
        f32 y = 0.0F;
        s32 line = floor_near(w, (Vec2){ wk.pos.x, wk.pos.y }, SPLIT_GROUND_UP / stw, SPLIT_GROUND_DOWN / stw, &y);
        if (line >= 0) {
            if (wk.carry.kind == SM_SCARRY_DAMAGE) wk.carry.kb.y = wk.carry.self.y = 0.0F;   // (a grounded flinch)
            wk.grounded = 1;
            wk.floor_line = line;
            wk.pos.y = y;
            wk.vel.y = 0.0F;
            wk.jumps_used = 0;
        }
    }
    // a lag state without the twin's floor (split_locked keeps it from here; a test's direct swap): its fall
    if (!wk.grounded && (wk.carry.kind == SM_SCARRY_LAND || wk.carry.kind == SM_SCARRY_JUMPSQUAT || wk.carry.kind == SM_SCARRY_IDLE))
        wk.carry.kind = SM_SCARRY_NONE;
    // every live hitbox that has touched the old body has touched the twin: the move that launched it doesn't hit
    // the twin again (a swap in hitstun can come while the attack is still out)
    split_carry_records(w, (s8)entity_index(w, e), (s8)entity_index(w, t));
    // what the old body holds in its hand it lets go of before it sleeps: a held item would otherwise hang frozen at a hand
    // no longer moving, its hits live, and snap back to the hand when the body wakes (research/crossgame.md §18.16)
    if (ge->split && ge->split->release) {
        sim_view_ent(w, e);   // (as its game, its side's stage in place; the twin's back for its wake)
        ge->split->release(w, e);
        sim_view_ent(w, t);
    }
    // the twin is the player's active body from now on; the body it replaces sleeps with its state kept
    player_set_active(w, port, t->fighter.body);
    const Sim *s = sim_ofc(w);
    if (s->split_pads >> port & 1u && gt->input_from_pad) gt->input_from_pad(&s->split_pad[port], sm_port_input_opts(w, port), &t->input.raw);
    gt->split->wake(w, t, &wk);
    sim_view_as(w, was);
    return true;
}

void split_step(World *w)
{
    SplitState *sp = &w->split;
    if (!sp->on) return;
    // the two camps' mean percent (a player's camp: the side it started on); one camp empty (everyone started on one side,
    // or its players are out): the line stays in the middle
    f32 sum[2] = { 0.0F, 0.0F };
    s32 cnt[2] = { 0, 0 };
    for (s32 port = 0; port < SM_SPLIT_PORTS; port++) {
        if (!(sp->member >> port & 1u)) continue;
        const Entity *e = player_active_c(w, port);
        if (!e || e->kind != SM_KIND_FIGHTER) continue;
        const s32 camp = sp->homeb >> port & 1u;
        sum[camp] += e->fighter.percent, cnt[camp]++;
    }
    const f32 pct0 = cnt[0] && cnt[1] ? sum[0] / (f32)cnt[0] : 0.0F, pct1 = cnt[0] && cnt[1] ? sum[1] / (f32)cnt[1] : 0.0F;
    sp->target = split_target(sp, pct0, pct1);
    sp->line += (sp->target - sp->line) * sp->ease;
    for (s32 port = 0; port < SM_SPLIT_PORTS; port++) {
        if (!(sp->member >> port & 1u)) continue;
        Entity *e = player_active(w, port);
        if (!e || e->kind != SM_KIND_FIGHTER) {
            sp->pending[port] = 0;
            continue;
        }
        if (split_wanted_side(w, e) == split_side_of(w, e)) {
            sp->pending[port] = 0;
            continue;
        }
        if (split_locked(w, e)) {
            sp->pending[port] = 1;
            continue;
        }
        sp->pending[port] = 0;
        split_swap(w, e);
    }
    sim_view_as(w, 0);
    split_side_as(w, 0);
}

// --- setup -----------------------------------------------------------------------------------------------------

bool split_game_ok(const MatchAssets *a, GameId g, char *err, size_t errlen)
{
    const GameModule *G = g > 0 && g < SM_GAME_COUNT ? a->games[g] : NULL;
    if (!G) return snprintf(err, errlen, "a split's fighter game isn't in the match"), false;
    if (!G->split || !G->split->wake) return snprintf(err, errlen, "%s fighters don't play in a split", G->name), false;
    return true;
}

// --- where a body starts and comes back (research/crossgame.md §18.14) ------------------------------------------
// A body starts and revives inside its own half: past the line by its margin and SPLIT_HALF_PAD, inside its blast
// zone's sides less SPLIT_BLAST_PAD. The game's own point is kept when it is in the half (its stage's designers put it
// there for that stage's own moving parts: Poke Floats starts its fighters over a float that is yet to come), so a match
// whose halves don't cut through a stage's points plays as it always did; else the nearest of the stage's other start
// points in the half over solid ground (a floor under it that isn't a drop-through platform or moving), one no body of the
// side took; else the safe ground point when it is solid; else a start point over a platform, a moving part or nothing,
// before as risky a safe ground point. The
// safe ground point (the lowest-risk rule): of the floors of the body's own stage that reach into its half, the point
// nearest the game's own (mirrored over the half's edge, so points that differ stay apart), at least SPLIT_EDGE_PAD from
// the free ends of its run of floors (a ledge, a drop), with room over it (not under a ceiling: not inside a solid
// block), a run of floors one of the stage's own start points stands on before any other, a floor that isn't moving now
// and isn't a drop-through platform before one that is. All in the running view's units: the body's game's, its side in place.
#define SPLIT_HALF_PAD 10.0F      // canonical units inside the half, past the line and its margin
#define SPLIT_EDGE_PAD 10.0F      // ... from the free ends of a run of floors
#define SPLIT_HEAD_ROOM 16.0F     // ... clear over the point
#define SPLIT_BLAST_PAD 30.0F     // ... inside the blast zone's sides
#define SPLIT_START_DROP 40.0F    // a start point's floor at most this far under it (to prefer it)
#define SPLIT_REVIVE_RISE 40.0F   // a moved revival point's height over its floor, at least

// The half's x range (the running view's units).
static void half_range(const World *w, s32 side, f32 sc, f32 *lo, f32 *hi)
{
    const SplitState *sp = &w->split;
    const Stage st = world_stage_view(w);
    const f32 bl = st.blast.left + SPLIT_BLAST_PAD / sc, br = st.blast.right - SPLIT_BLAST_PAD / sc;
    if (side == 0) *lo = bl, *hi = (sp->line - sp->margin - SPLIT_HALF_PAD) / sc;
    else *lo = (sp->line + sp->margin + SPLIT_HALF_PAD) / sc, *hi = br;
    if (side == 0 && *hi > br) *hi = br;
    if (side == 1 && *lo < bl) *lo = bl;
}

// The floor straight under (x, from) within `drop`, standing room over it: its line (*y its height, *cost its risk: a
// moving part's, a drop-through platform's, a slope's), -1 without one.
static s32 ground_at(World *w, f32 x, f32 from, f32 drop, f32 sc, f32 *y, f32 *cost)
{
    f32 d = 0.0F;
    s32 line = env_floor_below(w, (Vec2){ x, from }, &d);
    const Stage st = world_stage_view(w);
    if (line < 0 || line >= stage_nlines_own(&st) || d > 0.0F || -d > drop) return -1;
    const f32 fy = from + d;
    Vec2 n = { 0.0F, 1.0F };
    u32 flags = 0;
    f32 dd = 0.0F;
    if (!env_floor_project(w, line, (Vec2){ x, fy + 1.0F / sc }, &dd, &n, &flags) || n.y < 0.6F) return -1;
    if (env_line_sweep(w, SM_LINE_CEIL, (Vec2){ x, fy + 0.5F / sc }, (Vec2){ x, fy + SPLIT_HEAD_ROOM / sc }, NULL, NULL)) return -1;
    Vec2 v = { 0.0F, 0.0F };
    f32 c = 0.0F;
    if (env_line_speed(w, line, &v) && (v.x != 0.0F || v.y != 0.0F)) c += 200.0F;   // (a moving part: it may not stay)
    if (flags & SM_SURF_PASS) c += 30.0F;
    if (n.y < 0.95F) c += 20.0F;
    *y = fy;
    *cost = c;
    return line;
}

// The run of floors floor `line` belongs to (the floors linked to it, either way): its left and right x, the ends where no
// floor goes on (a ledge, a drop).
static void floor_run(World *w, s32 line, f32 *l, f32 *r)
{
    Vec2 e;
    s32 at = line;
    *l = 1e30F, *r = -1e30F;
    for (s32 k = 0; k < 64 && at >= 0 && env_line_kind(w, at) == SM_LINE_FLOOR; k++) {
        if (env_line_end(w, at, false, &e) && e.x < *l) *l = e.x;
        if (env_line_end(w, at, true, &e) && e.x > *r) *r = e.x;
        const s32 nx = env_line_link(w, at, false);
        if (nx == line) break;
        at = nx;
    }
    at = line;
    for (s32 k = 0; k < 64 && at >= 0 && env_line_kind(w, at) == SM_LINE_FLOOR; k++) {
        if (env_line_end(w, at, false, &e) && e.x < *l) *l = e.x;
        if (env_line_end(w, at, true, &e) && e.x > *r) *r = e.x;
        const s32 nx = env_line_link(w, at, true);
        if (nx == line) break;
        at = nx;
    }
}

// The point mirrored into [lo, hi] over the edge it is past (points apart stay apart).
static f32 mirror_in(f32 x, f32 lo, f32 hi)
{
    if (x > hi) x = hi - (x - hi);
    if (x < lo) x = lo + (lo - x);
    return x < lo ? lo : x > hi ? hi : x;
}

// The safe ground point of the half nearest `hint` (in [lo, hi]): false when no floor of the stage reaches into it.
static bool safe_ground(World *w, f32 lo, f32 hi, f32 sc, f32 hint, Vec2 *out, f32 *risk)
{
    const Stage st = world_stage_view(w);
    const s32 n = stage_nlines_own(&st);
    // the runs of floors the stage's own start points stand on (its designers' ground: the lowest risk)
    f32 sr[16][2];
    s32 ns = 0;
    for (s32 i = 0; i < st.npoints && ns < 16; i++) {
        if (st.points[i].kind != SM_POINT_SPAWN) continue;
        f32 y, c;
        const s32 l = ground_at(w, st.points[i].pos.x, st.points[i].pos.y + 1.0F / sc, (SPLIT_START_DROP + 1.0F) / sc, sc, &y, &c);
        if (l >= 0) floor_run(w, l, &sr[ns][0], &sr[ns][1]), ns++;
    }
    f32 best = 1e30F, rk = 0.0F;
    for (s32 i = 0; i < n; i++) {
        if (env_line_kind(w, i) != SM_LINE_FLOOR) continue;
        Vec2 a, b;
        if (!env_line_end(w, i, false, &a) || !env_line_end(w, i, true, &b)) continue;
        const f32 x0 = a.x < b.x ? a.x : b.x, x1 = a.x < b.x ? b.x : a.x, top = (a.y > b.y ? a.y : b.y) + 1.0F / sc;
        f32 rl, rr;
        floor_run(w, i, &rl, &rr);
        f32 l = x0 > rl + SPLIT_EDGE_PAD / sc ? x0 : rl + SPLIT_EDGE_PAD / sc, r = x1 < rr - SPLIT_EDGE_PAD / sc ? x1 : rr - SPLIT_EDGE_PAD / sc;
        if (rr - rl < 2.0F * SPLIT_EDGE_PAD / sc) l = r = (rl + rr) * 0.5F;   // (a short run: its middle, if this floor has it)
        if (l < x0) l = x0;
        if (r > x1) r = x1;
        if (l < lo) l = lo;
        if (r > hi) r = hi;
        if (l > r) continue;
        const f32 x = hint < l ? l : hint > r ? r : hint;
        f32 d = 0.0F;
        Vec2 nn;
        u32 fl;
        if (!env_floor_project(w, i, (Vec2){ x, top }, &d, &nn, &fl)) continue;
        f32 y = 0.0F, cost = 0.0F;
        if (ground_at(w, x, top + d + 1.0F / sc, 2.0F / sc, sc, &y, &cost) != i) continue;   // (the floor's top there, room over it)
        bool spawn_run = false;
        for (s32 k = 0; k < ns; k++) spawn_run |= sr[k][0] == rl && sr[k][1] == rr;
        cost += (x > hint ? x - hint : hint - x) * sc + (spawn_run ? 0.0F : 100.0F);
        if (cost < best) best = cost, *out = (Vec2){ x, y }, rk = cost - (x > hint ? x - hint : hint - x) * sc - (spawn_run ? 0.0F : 100.0F);
    }
    if (risk) *risk = rk;
    return best < 1e30F;
}

static bool taken_at(const f32 *used, s32 nused, f32 xc)
{
    for (s32 k = 0; k < nused; k++)
        if (used[k] - xc < 8.0F && xc - used[k] < 8.0F) return true;
    return false;
}

// A start point for a body of `side` (the running view: its game's, its side in place), the game's own being `at`; used:
// the canonical x of the side's bodies placed so far. *moved: not the game's own.
static Vec3 start_point(World *w, s32 side, f32 sc, Vec3 at, const f32 *used, s32 nused, bool *moved)
{
    *moved = false;
    f32 lo, hi, y, c;
    half_range(w, side, sc, &lo, &hi);
    if (at.x >= lo && at.x <= hi) return at;
    *moved = true;
    const Stage *st = world_stage(w);
    Vec3 best = at;
    f32 bd = 1e30F;
    for (s32 i = 0; st && i < st->npoints; i++) {   // the stage's other start points in the half
        const Vec3 p = st->points[i].pos;
        if (st->points[i].kind != SM_POINT_SPAWN || p.x < lo || p.x > hi) continue;
        f32 d = p.x > at.x ? p.x - at.x : at.x - p.x;
        // (one over no floor, or over a drop-through platform or a moving part, only when the safe ground point fails)
        if (ground_at(w, p.x, p.y + 1.0F / sc, (SPLIT_START_DROP + 1.0F) / sc, sc, &y, &c) < 0 || c >= 30.0F) d += 1e4F;
        if (taken_at(used, nused, p.x * sc)) d += 1e6F;
        if (d < bd) bd = d, best = p;
    }
    if (bd < 1e4F) return best;
    // the safe ground point, the game's point's height over its own floor kept (at most the start drop)
    f32 lift = 0.0F, fy0 = 0.0F;
    if (ground_at(w, at.x, at.y + 1.0F / sc, (SPLIT_START_DROP + 1.0F) / sc, sc, &fy0, &c) >= 0 && at.y > fy0) lift = at.y - fy0;
    f32 hint = mirror_in(at.x, lo, hi);
    for (s32 tries = 0; tries < 4; tries++) {
        Vec2 g;
        f32 risk = 0.0F;
        if (!safe_ground(w, lo, hi, sc, hint, &g, &risk)) break;
        // (ground as risky as the start point's platform: the stage's point, its designers' height over it)
        if (risk >= 30.0F && bd < 1e6F) return best;
        if (!taken_at(used, nused, g.x * sc)) return (Vec3){ g.x, g.y + lift, at.z };
        hint = g.x + (side == 0 ? -20.0F : 20.0F) / sc;   // (the next body of the side further from the line)
    }
    if (bd < 1e6F) return best;   // (a start point over a platform, a moving part or nothing, untaken)
    {
        Vec2 g;
        if (safe_ground(w, lo, hi, sc, mirror_in(at.x, lo, hi), &g, NULL)) return (Vec3){ g.x, g.y + lift, at.z };   // (shared)
    }
    if (bd < 1e30F) return best;   // (only taken points: share one)
    // no floor of the stage in the half (the pairing can't keep the body there): the game's own point, inside the half
    return lo <= hi ? (Vec3){ mirror_in(at.x, lo, hi), at.y, at.z } : at;
}

Vec2 split_revival_point(World *w, const Entity *e, Vec2 p)
{
    if (!w->split.on || !e) return p;
    const s32 side = split_side_now(w);
    const GameId was = sim_view_ent(w, e);
    const f32 sc = split_scale(w, e->game);
    f32 lo, hi;
    half_range(w, e->side, sc, &lo, &hi);
    Vec2 out = p;
    // (in the half over no floor at all, the game's own point is moved too: the half's cut can leave a revival over a pit
    // the game's own drop wouldn't see, SSB64 Mushroom Kingdom's second player's between the pipes and the bricks)
    const Stage sv = world_stage_view(w);
    f32 fy, fc;
    const bool bare = p.x >= lo && p.x <= hi && ground_at(w, p.x, p.y, p.y - sv.blast.bottom, sc, &fy, &fc) < 0;
    if (!(p.x >= lo && p.x <= hi) || bare) {
        Vec2 g;
        f32 hint = bare ? p.x : mirror_in(p.x, lo, hi);
        bool found = false;
        for (s32 tries = 0; tries < 4; tries++) {   // (apart from the side's other revivals: one point for everyone would jostle them over the line)
            if (!safe_ground(w, lo, hi, sc, hint, &g, NULL)) break;
            found = true;
            bool near = false;
            for (s32 i = 0; i < w->nentities; i++) {
                const Entity *o = &w->entities[i];
                const GameModule *og = o != e && o->kind == SM_KIND_FIGHTER && o->side == e->side ? entity_game(w, o) : NULL;
                if (!og || !og->reviving || !og->reviving(w, o)) continue;
                const f32 dx = o->posture.pos.x * split_scale(w, o->game) - g.x * sc;
                near |= dx < 8.0F && dx > -8.0F;
            }
            if (!near) break;
            hint = g.x + (e->side == 0 ? -20.0F : 20.0F) / sc;
        }
        if (found) {
            out.x = g.x;
            if (out.y < g.y + SPLIT_REVIVE_RISE / sc) out.y = g.y + SPLIT_REVIVE_RISE / sc;
            const Stage st = world_stage_view(w);
            if (out.y > st.blast.top - SPLIT_BLAST_PAD / sc) out.y = st.blast.top - SPLIT_BLAST_PAD / sc;
        } else if (lo <= hi) out.x = mirror_in(p.x, lo, hi);   // (no floor in the half: the point inside it; no half left at all: the game's)
    }
    view_back(w, was, side);
    return out;
}

static Vec3 spawn_point(const Stage *st, s32 index)
{
    for (s32 i = 0; st && i < st->npoints; i++)
        if (st->points[i].kind == SM_POINT_SPAWN && st->points[i].index == index) return st->points[i].pos;
    for (s32 i = 0; st && i < st->npoints; i++)
        if (st->points[i].kind == SM_POINT_SPAWN) return st->points[i].pos;
    if (!st) return (Vec3){ 0, 0, 0 };
    f32 wd = st->bounds.right - st->bounds.left;
    return (Vec3){ st->bounds.left + wd * (0.2F + 0.2F * (f32)(index & 3)), st->bounds.top, 0.0F };
}

static void span_of(const MatchAssets *a, u8 xg_size, f32 *lo, f32 *hi)
{
    f32 k = sm_game_scale(a, a->stage_game, xg_size);
    f32 l = a->stage.bounds.left * k, r = a->stage.bounds.right * k;
    if (l < *lo) *lo = l;
    if (r > *hi) *hi = r;
}

// The centre of a stage's start points (canonical x); the middle of its collision's extent without any.
static f32 start_centre(const MatchAssets *a, u8 xg_size)
{
    const f32 k = sm_game_scale(a, a->stage_game, xg_size);
    f32 sum = 0.0F;
    s32 n = 0;
    for (s32 i = 0; i < a->stage.npoints; i++)
        if (a->stage.points[i].kind == SM_POINT_SPAWN) sum += a->stage.points[i].pos.x, n++;
    return n ? sum / (f32)n * k : (a->stage.bounds.left + a->stage.bounds.right) * 0.5F * k;
}

bool split_start(Sim *s, s32 port_a, CharId chr_a, s32 port_b, CharId chr_b, SplitRule rule)
{
    const SplitPlayer pl[2] = { { port_a, { chr_a, chr_b }, 0 }, { port_b, { chr_a, chr_b }, 1 } };
    return split_start_players(s, pl, 2, rule);
}

bool split_start_players(Sim *s, const SplitPlayer *pl, s32 n, SplitRule rule)
{
    World *w = &s->world;
    const MatchAssets *a = s->split_assets[0], *b = s->split_assets[1];
    if (!a || !b || n < 1 || n > SM_SPLIT_PORTS) return false;
    char err[160];
    u8 seen = 0;
    u8 gm[2] = { 0, 0 };
    for (s32 i = 0; i < n; i++) {   // every player: a body of each side, any game with SplitRules, its own port
        const CharData *x = world_char(w, pl[i].chr[0]), *y = world_char(w, pl[i].chr[1]);
        if (!x || !y || !split_game_ok(a, x->game, err, sizeof err) || !split_game_ok(a, y->game, err, sizeof err) || pl[i].port < 0 ||
            pl[i].port >= SM_MAX_PORTS || (seen >> pl[i].port & 1u))
            return false;
        seen |= (u8)(1u << pl[i].port);
        gm[0] = (u8)(gm[0] | 1u << x->game), gm[1] = (u8)(gm[1] | 1u << y->game);
    }
    SplitState *sp = &w->split;
    memset(sp, 0, sizeof *sp);
    sp->gmask[0] = gm[0], sp->gmask[1] = gm[1];
    for (s32 i = 0; i < n; i++) {
        sp->member |= (u8)(1u << pl[i].port);
        if (pl[i].home) sp->homeb |= (u8)(1u << pl[i].port);
    }
    sp->stage_b.nobjects = b->stage.nobjects < SM_MAX_STAGE_OBJECTS ? b->stage.nobjects : SM_MAX_STAGE_OBJECTS;
    for (s32 i = 0; i < sp->stage_b.nobjects; i++) sp->stage_b.obj[i] = b->stage.objects[i];
    sp->gain = (f32)(rule.gain ? rule.gain : SM_SPLIT_DEF_GAIN) * 0.05F;
    sp->ease = (f32)(rule.ease ? rule.ease : SM_SPLIT_DEF_EASE) / 256.0F;
    sp->band = (f32)(rule.band ? rule.band : SM_SPLIT_DEF_BAND);
    sp->margin = (f32)(rule.margin ? rule.margin : SM_SPLIT_DEF_MARGIN);
    u8 clamp = rule.clamp ? rule.clamp : SM_SPLIT_DEF_CLAMP;
    if (clamp > 49) clamp = 49;
    f32 lo = 1e30F, hi = -1e30F;
    span_of(a, w->rules.xg_size, &lo, &hi);
    span_of(b, w->rules.xg_size, &lo, &hi);
    sp->lo = lo + (hi - lo) * (f32)clamp / 100.0F;
    sp->hi = hi - (hi - lo) * (f32)clamp / 100.0F;
    // the middle: between the two stages' start points (research/crossgame.md §18.14; the middle of the combined
    // extent put Brawl Delfino's line 51 units right of the town's own middle, its collision taking in the tour's far
    // stops), within the line's range
    sp->mid = (start_centre(a, w->rules.xg_size) + start_centre(b, w->rules.xg_size)) * 0.5F;
    if (sp->mid < sp->lo) sp->mid = sp->lo;
    if (sp->mid > sp->hi) sp->mid = sp->hi;
    sp->line = sp->target = sp->mid;
    s->split_side = 0;
    s->assets = a;
    sp->on = 1;
    // each player's starting body (its home side), then its twin, each in its own half (start_point)
    f32 used[2][SM_SPLIT_PORTS];
    s32 nused[2] = { 0, 0 };
    for (s32 i = 0; i < n; i++) {
        for (s32 k = 0; k < 2; k++) {
            const s32 side = k == 0 ? (pl[i].home ? 1 : 0) : (pl[i].home ? 0 : 1);
            const CharId chr = pl[i].chr[side];
            const CharData *c = world_char(w, chr);
            const GameModule *g = a->games[c->game];
            if (!g || !g->spawn) return false;
            split_side_as(w, side);
            GameId was = sim_view_as(w, c->game);
            Vec3 at = spawn_point(world_stage(w), pl[i].port);
            s32 facing = at.x > 0.0F ? -1 : 1;
            bool moved = false;
            // (a twin sleeps where it is put and wakes where its player crosses: it takes no point from the side's bodies)
            at = start_point(w, side, split_scale(w, c->game), at, used[side], k == 0 ? nused[side] : 0, &moved);
            if (moved) facing = side == 0 ? 1 : -1;   // (a point the split chose: facing the line)
            if (k == 0 && nused[side] < SM_SPLIT_PORTS) used[side][nused[side]++] = at.x * split_scale(w, c->game);
            Entity *e = g->spawn(w, chr, pl[i].port, at, facing);
            sim_view_as(w, was);
            if (!e) {
                split_side_as(w, 0);
                return false;
            }
            e->side = (u8)side;   // (a game's spawn made it on the side in place; set outright all the same)
            player_add_body(w, e, k == 0 ? SM_BODY_LEADER : SM_BODY_TWIN);
            if (k) e->kind = SM_KIND_DORMANT;
        }
    }
    sim_view_as(w, 0);
    split_side_as(w, 0);
    return true;
}

// --- placing a fighter (a playtest's "place", docs/PLAYTEST.md) -------------------------------------------------

// A fighter put at a point as a woken twin is: the game's own wake puts it in its Wait on the floor line found under
// the point (or its Fall in the air), speeds zero, hitlag and hitstun gone, percent, stocks, held items and the rest
// of its state as they were. Called between steps by the debug/test entry points; nothing in the sim calls it.
bool sim_place_fighter(Sim *s, s32 port, f32 x, f32 y, s32 facing)
{
    World *w = &s->world;
    if (port < 0 || port >= SM_MAX_PORTS) return false;
    Entity *e = player_active(w, port);
    if (!e || e->kind != SM_KIND_FIGHTER) return false;
    if (w->rules.enabled && w->rules.out[port]) return false;
    return sim_place_body(s, e, x, y, facing);
}

bool sim_place_body(Sim *s, Entity *e, f32 x, f32 y, s32 facing)
{
    World *w = &s->world;
    if (!e || e->kind != SM_KIND_FIGHTER) return false;
    const GameModule *g = entity_game(w, e);
    if (!g || !g->split || !g->split->wake) return false;
    if (g->reviving && g->reviving(w, e)) return false;   // (on its revival platform: leave it)
    SplitWake wk;
    memset(&wk, 0, sizeof wk);
    wk.pos = (Vec3){ x, y, 0.0F };
    wk.facing = facing < 0 ? -1 : 1;
    wk.floor_line = -1;
    wk.placed = 1;
    wk.percent = e->fighter.percent;
    wk.source = -1;
    if (g->split->source) {   // (KO credit: the last attacker stays the last attacker)
        GameId v = sim_view_ent(w, e);
        wk.source = g->split->source(w, e);
        sim_view_as(w, v);
    }
    wk.jumps_used = e->fighter.jumps_used;
    wk.carry.kind = SM_SCARRY_NONE;
    wk.carry.intangible = e->hit.body.intangible > 0 ? e->hit.body.intangible : 0;
    wk.carry.invincible = e->hit.body.invincible > 0 ? e->hit.body.invincible : 0;
    f32 sc = split_scale(w, e->game);
    GameId was = sim_view_ent(w, e);   // its stage in place
    f32 fy = 0.0F;
    s32 line = floor_near(w, (Vec2){ x, y }, SPLIT_GROUND_UP / sc, SPLIT_GROUND_DOWN / sc, &fy);
    if (line >= 0) {
        wk.grounded = 1;
        wk.floor_line = line;
        wk.pos.y = fy;
        wk.jumps_used = 0;
    }
    g->split->wake(w, e, &wk);
    sim_view_as(w, was);
    return true;
}
