// sm_cycle.c — a stage cycle (sm_cycle.h; research/crossgame.md §23).
#include "sm_cycle.h"

#include <string.h>

#include "sm_assets.h"
#include "sm_sim.h"

// The reach a grounded body's floor is looked for, canonical units: from this far above its old height above its old
// floor, down to this far below it (the swap's floor rule; the split's own reach is 3 up and down).
#define CYCLE_REACH_UP 3.0F
#define CYCLE_REACH_DOWN 3.0F
// An airborne body's height checked for the new stage's ground inside it, canonical units (from its feet up).
#define CYCLE_BODY_H 8.0F

const MatchAssets *cycle_assets(const MatchAssets *base, s32 k)
{
    if (!base || k < 0) return NULL;
    if (k == 0) return base;
    return k - 1 < (s32)base->ncycle ? base->cycle[k - 1] : NULL;
}

// The stage as game g sees it in assets a (its view's units).
static const Stage *stage_of(const MatchAssets *a, u16 g, u8 xg_size)
{
    if (!a || !a->stage_game) return NULL;
    if (!g || g == a->stage_game || g >= SM_GAME_COUNT) return &a->stage;
    const StageView *v = &a->view[g][xg_size ? 1 : 0];
    return v->built ? &v->stage : &a->stage;
}

static Vec2 vert_at(const Stage *st, s32 line, s32 k)
{
    const StageLine *l = &st->lines[line];
    return stage_obj_point(&st->objects[l->object], st->verts[l->v0 + k].pos);
}

static bool is_floor(const Stage *st, s32 line, s32 nown)
{
    return line >= 0 && line < nown && st->lines[line].kind == SM_LINE_FLOOR && !(st->objects[st->lines[line].object].flags & SM_OBJ_OFF);
}

bool cycle_main_floor(const MatchAssets *a, u16 game, u8 xg_size, f32 *x, f32 *y)
{
    const Stage *st = stage_of(a, game, xg_size);
    if (!st || st->nlines <= 0) return false;
    const s32 nown = st->npieces ? st->piece_line0 : st->nlines;
    // Chains of floor lines linked end to end (a floor split into segments at its ledges and joints is one floor), the
    // widest wins: its middle in x, the height there.
    f32 best_w = -1.0F, best_lo = 0.0F, best_hi = 0.0F;
    s32 best_first = -1;
    for (s32 i = 0; i < nown; i++) {
        if (!is_floor(st, i, nown)) continue;
        const s32 p = st->lines[i].prev;
        if (is_floor(st, p, nown)) continue;   // (not a chain's first line)
        f32 lo = 0.0F, hi = 0.0F;
        bool any = false;
        s32 l = i;
        for (s32 guard = 0; l >= 0 && guard < nown && is_floor(st, l, nown); guard++, l = st->lines[l].next) {
            for (s32 k = 0; k < st->lines[l].nverts; k++) {
                const Vec2 v = vert_at(st, l, k);
                if (!any || v.x < lo) lo = v.x;
                if (!any || v.x > hi) hi = v.x;
                any = true;
            }
            if (st->lines[l].next == i) break;
        }
        if (any && hi - lo > best_w) best_w = hi - lo, best_lo = lo, best_hi = hi, best_first = i;
    }
    if (best_first < 0) return false;
    const f32 mx = (best_lo + best_hi) * 0.5F;
    // the height at the middle: the segment of the chain whose x range holds it
    f32 my = 0.0F;
    bool got = false;
    s32 l = best_first;
    for (s32 guard = 0; l >= 0 && guard < nown && is_floor(st, l, nown) && !got; guard++, l = st->lines[l].next) {
        for (s32 k = 0; k + 1 < st->lines[l].nverts && !got; k++) {
            const Vec2 a0 = vert_at(st, l, k), a1 = vert_at(st, l, k + 1);
            const f32 x0 = a0.x < a1.x ? a0.x : a1.x, x1 = a0.x < a1.x ? a1.x : a0.x;
            if (mx < x0 || mx > x1) continue;
            my = x1 > x0 ? a0.y + (a1.y - a0.y) * ((mx - a0.x) / (a1.x - a0.x)) : a0.y;
            got = true;
        }
        if (st->lines[l].next == best_first) break;
    }
    if (!got) my = vert_at(st, best_first, 0).y;
    *x = mx, *y = my;
    return true;
}

bool sim_cycle_enable(Sim *s, s32 n, u32 every, u32 defer)
{
    World *w = &s->world;
    const MatchAssets *base = s->cycle_base ? s->cycle_base : s->assets;
    if (n < 2 || n > SM_CYCLE_MAX || !base || (s32)base->ncycle < n - 1 || every < 2 || w->split.on) return false;
    s->cycle_base = base;
    memset(&w->cycle, 0, sizeof w->cycle);
    w->cycle.on = 1;
    w->cycle.n = (u8)n;
    w->cycle.every = every;
    w->cycle.defer = defer < every ? defer : every - 1;
    w->cycle.start = w->go_tick ? w->go_tick : w->tick;
    return true;
}

void sim_cycle_bind(Sim *s, const MatchAssets *base)
{
    if (base) s->cycle_base = base;
    if (!s->world.cycle.on || !s->cycle_base) return;
    const MatchAssets *a = cycle_assets(s->cycle_base, s->world.cycle.at);
    if (!a) return;
    s->assets = a;
    s->split_assets[0] = a;
    s->split_assets[1] = NULL;
}

// Every body the swap carries: fighters in play and asleep, articles, items.
static bool carried(const Entity *e)
{
    return e->kind == SM_KIND_FIGHTER || e->kind == SM_KIND_DORMANT || e->kind == SM_KIND_ARTICLE || e->kind == SM_KIND_ITEM;
}

// What the swap does to one body, worked out with the new stage in place (its objects at their start).
typedef struct Carry {
    Vec2 off;        // the main floors' offset in the body's units
    s32 line;        // grounded: its floor on the new stage (-1: none in reach)
    f32 y;           // grounded: its new height (the new floor's, plus its old height above its old floor)
    bool grounded;
    bool inside;     // airborne: the new stage's ground is inside its body
} Carry;

// The body's offset (the new stage's main floor less the old one's, in its units).
static Vec2 body_off(const MatchAssets *old, const MatchAssets *nw, u16 game, u8 xg)
{
    f32 ox = 0.0F, oy = 0.0F, nx = 0.0F, ny = 0.0F;
    if (!cycle_main_floor(old, game, xg, &ox, &oy) || !cycle_main_floor(nw, game, xg, &nx, &ny)) return (Vec2){ 0.0F, 0.0F };
    return (Vec2){ nx - ox, ny - oy };
}

// Its height above its floor on the stage in place (the old one): 0 when it has none.
static f32 above_floor(World *w, const Entity *e)
{
    if (e->coll.floor_line < 0) return 0.0F;
    f32 dist = 0.0F;
    Vec2 n;
    u32 fl;
    GameId was = sim_view_ent(w, e);
    const bool on = env_floor_project(w, e->coll.floor_line, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &dist, &n, &fl);
    sim_view_as(w, was);
    return on ? -dist : 0.0F;
}

// The body against the stage in place (the new one), from its old position and height.
static void probe(World *w, const Entity *e, Vec2 off, f32 h, bool grounded, Carry *c)
{
    memset(c, 0, sizeof *c);
    c->off = off, c->line = -1, c->grounded = grounded;
    const f32 sc = split_scale(w, e->game) > 0.0F ? split_scale(w, e->game) : 1.0F;
    const Vec2 p = { e->posture.pos.x + off.x, e->posture.pos.y + off.y };
    GameId was = sim_view_ent(w, e);
    if (grounded) {
        // the floor under its feet: from its old floor's height (its feet less its height above it) a reach up and down
        const f32 fy = p.y - h, up = CYCLE_REACH_UP / sc, down = CYCLE_REACH_DOWN / sc;
        f32 dist = 0.0F;
        const s32 line = env_floor_below(w, (Vec2){ p.x, fy + up }, &dist);
        if (line >= 0 && dist <= 0.0F && -dist <= up + down) c->line = line, c->y = fy + up + dist + h;
    } else {
        // the new stage's ground inside the body: a floor between its feet and its body's height above them
        f32 dist = 0.0F;
        const f32 bh = CYCLE_BODY_H / sc;
        const s32 line = env_floor_below(w, (Vec2){ p.x, p.y + bh }, &dist);
        c->inside = line >= 0 && dist <= 0.0F && -dist < bh;
    }
    sim_view_as(w, was);
}

// Run fn with stage `to` in place, its objects at their start, then put the stage in place back: the safe check's view.
typedef struct Held {
    const MatchAssets *assets;
    s32 nobjects;
    StageObject obj[SM_STAGE_OBJ_CAP];
} Held;
static void hold_new(World *w, const MatchAssets *nw, Held *hd)
{
    Sim *s = sim_of(w);
    hd->assets = s->assets;
    hd->nobjects = w->stage.nobjects;
    memcpy(hd->obj, w->stage.obj, sizeof hd->obj);
    s->assets = nw;
    w->stage.nobjects = nw->stage.nobjects < SM_MAX_STAGE_OBJECTS ? nw->stage.nobjects : SM_MAX_STAGE_OBJECTS;
    for (s32 i = 0; i < w->stage.nobjects; i++) w->stage.obj[i] = nw->stage.objects[i];
    for (s32 i = SM_PIECE_OBJ0; i < SM_STAGE_OBJ_CAP; i++) w->stage.obj[i].flags |= SM_OBJ_OFF;   // (no pieces on the new stage)
}
static void hold_back(World *w, const Held *hd)
{
    sim_of(w)->assets = hd->assets;
    w->stage.nobjects = hd->nobjects;
    memcpy(w->stage.obj, hd->obj, sizeof hd->obj);
}

static bool on_ledge(const Entity *e) { return e->situation == SM_LEDGE || e->coll.cliff_line >= 0; }
static bool grounded(const Entity *e) { return e->situation == SM_GROUND && e->coll.floor_line >= 0; }

#define SAFE_BLAST 25.0F
bool cycle_safe(World *w, s32 to)
{
    Sim *s = sim_of(w);
    const CycleState *c = &w->cycle;
    const MatchAssets *nw = c->on ? cycle_assets(s->cycle_base, to) : NULL;
    if (!nw || to == c->at) return false;
    const MatchAssets *old = s->assets;
    f32 h[SM_MAX_ENTITIES];
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        h[i] = 0.0F;
        if (e->kind != SM_KIND_FIGHTER && e->kind != SM_KIND_ARTICLE && e->kind != SM_KIND_ITEM) continue;
        if (e->kind == SM_KIND_FIGHTER && on_ledge(e)) return false;
        if (grounded(e)) h[i] = above_floor(w, e);
    }
    Held hd;   // (about 9 KB)
    hold_new(w, nw, &hd);
    bool ok = true;
    for (s32 i = 0; i < w->nentities && ok; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER && e->kind != SM_KIND_ARTICLE && e->kind != SM_KIND_ITEM) continue;
        Carry cy;
        const Vec2 off = body_off(old, nw, e->game, w->rules.xg_size);
        probe(w, e, off, h[i], grounded(e), &cy);
        if (cy.grounded ? cy.line < 0 : cy.inside) ok = false;
        // a fighter well inside the new stage's blast zone (a swap never KOs anyone): SAFE_BLAST canonical units in from it
        if (ok && e->kind == SM_KIND_FIGHTER) {
            const f32 se = sm_game_scale(nw, e->game, w->rules.xg_size), ss = sm_game_scale(nw, nw->stage_game, w->rules.xg_size);
            const f32 px = (e->posture.pos.x + off.x) * se, py = (e->posture.pos.y + off.y) * se;
            const StageRect *b = &nw->stage.blast;
            if (b->right > b->left && (px < b->left * ss + SAFE_BLAST || px > b->right * ss - SAFE_BLAST || py < b->bottom * ss + SAFE_BLAST ||
                                       py > b->top * ss - SAFE_BLAST))
                ok = false;
        }
    }
    hold_back(w, &hd);
    return ok;
}

static void move_by(Entity *e, Vec2 d)
{
    if (d.x == 0.0F && d.y == 0.0F) return;
    e->posture.pos.x += d.x, e->posture.pos.y += d.y;
    e->posture.pos_prev.x += d.x, e->posture.pos_prev.y += d.y;
    for (s32 k = 0; k < SM_HITBOXES; k++) {
        Hitbox *b = &e->hit.hb[k];
        b->pos.x += d.x, b->pos.y += d.y, b->pos_prev.x += d.x, b->pos_prev.y += d.y;
    }
    for (s32 k = 0; k < SM_HURTBOXES; k++) {
        Hurtbox *b = &e->hit.hurt[k];
        b->pos.x += d.x, b->pos.y += d.y;
        b->wa.x += d.x, b->wa.y += d.y, b->wb.x += d.x, b->wb.y += d.y;
        b->pwa.x += d.x, b->pwa.y += d.y, b->pwb.x += d.x, b->pwb.y += d.y;
    }
}

static void clear_lines(Entity *e)
{
    CollState *c = &e->coll;
    c->floor_line = c->ceil_line = c->lwall_line = c->rwall_line = c->cliff_line = c->ignore_line = -1;
    c->floor_dist = 0.0F;
    c->carry = (Vec2){ 0.0F, 0.0F };
}

bool cycle_swap(World *w, s32 to)
{
    Sim *s = sim_of(w);
    CycleState *c = &w->cycle;
    const MatchAssets *nw = c->on ? cycle_assets(s->cycle_base, to) : NULL;
    if (!nw || to == c->at) return false;
    const MatchAssets *old = s->assets;
    const u8 xg = w->rules.xg_size;
    // before: each grounded body's height above its floor, on the old stage
    f32 h[SM_MAX_ENTITIES];
    bool gr[SM_MAX_ENTITIES], ledge[SM_MAX_ENTITIES];
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        gr[i] = carried(e) && e->kind != SM_KIND_DORMANT && grounded(e);
        ledge[i] = e->kind == SM_KIND_FIGHTER && on_ledge(e);
        h[i] = gr[i] ? above_floor(w, e) : 0.0F;
    }
    // the old stage's own entities leave with it (their sounds cut, as the results handoff puts entities away)
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_STAGE) continue;
        const GameModule *g = entity_game(w, e);
        if (g && g->results_silence) g->results_silence(w, e);
        world_despawn(w, e);
    }
    // the new stage in place, its moving state from its start
    s->assets = nw;
    s->split_assets[0] = nw, s->split_assets[1] = NULL;
    s->view_game = 0;
    world_reset_stage(w, &nw->stage);
    {   // the offset in canonical units (the stage's own units times its scale): presentation reads it (the camera's carry)
        f32 ox = 0.0F, oy = 0.0F, nx = 0.0F, ny = 0.0F;
        const f32 ko = sm_game_scale(old, old->stage_game, xg), kn = sm_game_scale(nw, nw->stage_game, xg);
        if (cycle_main_floor(old, old->stage_game, xg, &ox, &oy) && cycle_main_floor(nw, nw->stage_game, xg, &nx, &ny))
            c->dx = nx * kn - ox * ko, c->dy = ny * kn - oy * ko;
        else c->dx = c->dy = 0.0F;
    }
    // each body carried: moved by the offset, its old stage's lines gone, a grounded one on the new floor under it
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!carried(e)) continue;
        const Vec2 off = body_off(old, nw, e->game, xg);
        Carry cy;
        if (e->kind != SM_KIND_DORMANT && !ledge[i]) probe(w, e, off, h[i], gr[i], &cy);
        move_by(e, off);
        clear_lines(e);
        if (e->kind == SM_KIND_DORMANT) continue;
        if (ledge[i] || (gr[i] && cy.line < 0)) {
            // forced: no floor under it (or it held a ledge): its game's wake stands it on the nearest floor in reach, else it falls
            if (e->kind == SM_KIND_FIGHTER && sim_place_body(s, e, e->posture.pos.x, e->posture.pos.y, e->posture.facing)) c->forced++;
            else if (e->kind != SM_KIND_FIGHTER) e->situation = SM_AIR;
            continue;
        }
        if (!gr[i]) continue;
        GameId was = sim_view_ent(w, e);
        f32 dist = 0.0F;
        Vec2 n = { 0.0F, 1.0F };
        u32 fl = 0;
        e->posture.pos.y = cy.y;
        e->posture.pos_prev.y = cy.y;
        e->coll.floor_line = cy.line;
        if (env_floor_project(w, cy.line, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &dist, &n, &fl)) e->coll.floor_normal = n, e->coll.floor_flags = fl;
        sim_view_as(w, was);
    }
    c->from = c->at;
    c->at = (u8)to;
    c->last_swap = w->tick;
    c->swaps++;
    return true;
}

void cycle_step(World *w)
{
    CycleState *c = &w->cycle;
    if (!c->on || w->rules.lap || w->rules.results) return;
    if (w->go_tick && c->start < w->go_tick) c->start = w->go_tick;   // (a countdown enabled after the cycle: count from its GO)
    u32 due = c->start + (c->swaps + 1u) * c->every;
    // a swap that waited long leaves the next at least half an interval later: the next slot of the schedule past that
    // (so two swaps never come a few ticks apart, and the swaps stay on the schedule's grid: a beat's)
    const u32 gap = c->last_swap ? c->last_swap + c->every / 2u : 0u;
    if (due < gap) due = c->start + ((gap - c->start + c->every - 1u) / c->every) * c->every;
    if (w->tick < due) return;
    const s32 to = (c->at + 1) % c->n;
    if (w->tick < due + c->defer && !cycle_safe(w, to)) return;
    cycle_swap(w, to);
}
_Static_assert(SM_CYCLE_MAX - 1 == 7, "MatchAssets.cycle holds SM_CYCLE_MAX - 1");
