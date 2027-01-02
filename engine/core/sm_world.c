// sm_world.c — world setup, the frame pipeline, RNG and oracle plumbing.
#include "sm_world.h"
#include "sm_pack.h"

#include <string.h>

#include "sm_sim.h"

void world_init(World *w, const Stage *stage)
{
    memset(w, 0, sizeof *w);
    w->rng.gameplay = 0x12345678u;
    w->rng.cosmetic = 0x9E3779B9u;
    for (s32 p = 0; p < SM_MAX_PORTS; p++) memset(w->players[p].slot, 0xFF, sizeof w->players[p].slot);
    if (stage) {
        w->stage.nobjects = stage->nobjects < SM_MAX_STAGE_OBJECTS ? stage->nobjects : SM_MAX_STAGE_OBJECTS;
        for (s32 i = 0; i < w->stage.nobjects; i++) w->stage.obj[i] = stage->objects[i];
    }
    pieces_init(w);   // every runtime piece slot empty, its objects off (sm_piece.h)
}

void world_reset_stage(World *w, const Stage *stage)
{
    memset(&w->stage, 0, sizeof w->stage);
    if (stage) {
        w->stage.nobjects = stage->nobjects < SM_MAX_STAGE_OBJECTS ? stage->nobjects : SM_MAX_STAGE_OBJECTS;
        for (s32 i = 0; i < w->stage.nobjects; i++) w->stage.obj[i] = stage->objects[i];
    }
    memset(&w->pieces, 0, sizeof w->pieces);
    pieces_init(w);
}

Entity *world_spawn(World *w, EntityKind kind, const GameModule *game)
{
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_NONE && w->entities[i].link.freed) return world_reset_entity(w, i, kind, game);
    if (w->nentities >= sim_ofc(w)->entity_cap) return NULL;
    Sim *sim = (Sim *)sim_ofc(w);   // (its context: the slots ever used, sm_sim.h entity_hw)
    if (w->nentities + 1 > sim->entity_hw) sim->entity_hw = w->nentities + 1;
    return world_reset_entity(w, w->nentities++, kind, game);
}

Entity *world_reset_entity(World *w, s32 index, EntityKind kind, const GameModule *game)
{
    Entity *e = &w->entities[index];
    u16 gen = e->link.gen;
    // a split match's side: a body made over in its own slot (a revival) keeps its side; a new entity is on the side in place
    // (the side of the body whose code made it)
    const u8 side = e->kind != SM_KIND_NONE ? e->side : w->split.on ? (u8)sim_ofc(w)->split_side : 0;
    memset(e, 0, sizeof *e);
    e->kind = kind;
    e->game = game->id;
    e->side = side;
    e->posture.facing = 1;
    e->posture.scale = 1.0F;
    e->coll.floor_line = e->coll.ceil_line = e->coll.lwall_line = e->coll.rwall_line = -1;
    e->coll.cliff_line = e->coll.ignore_line = -1;
    e->link.owner = SM_NO_ENTITY;
    e->art.spawner = e->art.by = SM_NO_ENTITY;
    e->art.credit = -1;
    e->link.serial = w->spawn_serial++;
    e->link.gen = (u16)(gen + 1u);
    return e;
}

void world_despawn(World *w, Entity *e)
{
    u16 gen = e->link.gen;
    memset(e, 0, sizeof *e);
    e->kind = SM_KIND_NONE;
    e->link.gen = gen;
    e->link.freed = 1;
    while (w->nentities > 0 && w->entities[w->nentities - 1].kind == SM_KIND_NONE &&
           w->entities[w->nentities - 1].link.freed)
        w->nentities--;
}

EntityHandle entity_handle(const World *w, const Entity *e)
{
    if (!e) return SM_NO_ENTITY;
    return (EntityHandle)((u32)(e - w->entities) | ((u32)e->link.gen << 8));
}

Entity *world_entity(World *w, EntityHandle h)
{
    if (h < 0) return NULL;
    s32 i = h & 0xFF;
    if (i >= w->nentities) return NULL;
    Entity *e = &w->entities[i];
    if (e->kind == SM_KIND_NONE || e->link.gen != (u16)((u32)h >> 8)) return NULL;
    return e;
}

// Each entity's hooks see the stage in its game's terms (sm_sim.h world_stage: Sim.view_game), and in a split
// match its side's stage (sm_split.h: its game's side put in place).
#define AS_GAME(i) ((void)sim_view_ent(w, &w->entities[i]))
// A fighter held across games (sm_xhit.h) skips its Act, Move and Collide: the boundary moves it.
#define HELD(i) (w->xholds.n && xg_is_held(w, i))
// A fighter under another game's slow (Fighter.xslow) between two of its frames: its Act, Move, Collide and Grab wait; Place,
// Detect, Resolve and Late still run (its boxes stay out where its body is, it can be hit, and its game reads this tick's hit log).
#define WAITS(i) (xwait & (1u << (i)))

// The tick's waits (Fighter.xslow): each slowed fighter's rate taken once, true for the ticks that don't complete a frame of its own.
static u32 xslow_waits(World *w)
{
    u32 m = 0;
    for (s32 i = 0; i < w->nentities && i < 32; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER || e->fighter.xslow.left <= 0) continue;
        if (!entity_live(e)) {
            memset(&e->fighter.xslow, 0, sizeof e->fighter.xslow);
            continue;
        }
        sm_slow_begin(&e->fighter.xslow);
        if (!sm_slow_frame(&e->fighter.xslow)) m |= 1u << i;
        if (e->fighter.xslow.left <= 0) memset(&e->fighter.xslow, 0, sizeof e->fighter.xslow);   // (its last slowed tick: off after it)
    }
    return m;
}

// ARCHITECTURE §2.2: each phase runs over every entity before the next phase starts.
void world_step(World *w)
{
    const MatchAssets *a = world_assets(w);
    sm_param_bind(&w->params);   // this World's committed parameters, for the length of the tick
    sm_pack_bind(sim_ofc(w)->pack);   // and the match's pack
    memset(sim_of(w)->event_seq, 0, sizeof sim_of(w)->event_seq);
    sim_of(w)->game_event_seq = 0;
    w->hitlog.n = 0;
    w->hitlog.overflow = 0;
    w->xhits.n = 0;
    if (match_assets_mixed(a)) xg_jostle_begin(w);   // the bodies as the tick begins (sm_xhit.h)
    sim_phase(w, "begin", -1);
    const u32 xwait = xslow_waits(w);
    // Act: games with sub-passes run each pass over all their entities in turn (pass 0 alongside
    // the single-pass games' act).
    if (w->xholds.n) xg_holds_act(w);   // held across games: their pose in place of their Act
    u32 passes = 1;
    for (s32 i = 0; i < w->nentities; i++) {
        if (!entity_live(&w->entities[i])) continue;
        AS_GAME(i);
        const GameModule *g = a->games[w->entities[i].game];
        if (g->act_pass && g->act_passes > passes) passes = g->act_passes;
    }
    for (u32 pass = 0; pass < passes; pass++) {
        for (s32 i = 0; i < w->nentities; i++) {
            if (!entity_live(&w->entities[i]) || HELD(i) || WAITS(i)) continue;
            AS_GAME(i);
            const GameModule *g = a->games[w->entities[i].game];
            if (g->act_pass && g->act_passes) {
                if (pass < g->act_passes) g->act_pass(w, &w->entities[i], pass);
            } else if (pass == 0 && g->act) {
                g->act(w, &w->entities[i]);
            }
            sim_phase(w, pass == 0 && passes == 1 ? "act" : pass == 0 ? "act0" : pass == 1 ? "act1" : pass == 2 ? "act2" : "act3", i);
        }
    }
    sim_of(w)->view_game = 0;   // the stage's own
    if (w->split.on) {
        // a split match: each side's stage steps with its side in place (sm_split.h)
        for (s32 side = 0; side < 2; side++) {
            split_side_as(w, side);
            const MatchAssets *sa = world_assets(w);
            if (sa->stage_game && sa->games[sa->stage_game] && sa->games[sa->stage_game]->stage_step)
                sa->games[sa->stage_game]->stage_step(w);
        }
        split_side_as(w, 0);
        a = world_assets(w);
    } else if (a->stage_game && a->games[a->stage_game] && a->games[a->stage_game]->stage_step)
        a->games[a->stage_game]->stage_step(w);
    sim_phase(w, "stage", -1);
    pieces_step(w);   // the runtime pieces' games move, age or end them, like the stage's own parts (sm_piece.h)
    for (s32 i = 0; i < w->nentities; i++) {
        if (!entity_live(&w->entities[i]) || HELD(i) || WAITS(i)) continue;
        AS_GAME(i);
        const GameModule *g = a->games[w->entities[i].game];
        if (g->move) g->move(w, &w->entities[i]);
        sim_phase(w, "move", i);
    }
    for (s32 i = 0; i < w->nentities; i++) {
        if (!entity_live(&w->entities[i]) || HELD(i) || WAITS(i)) continue;
        AS_GAME(i);
        const GameModule *g = a->games[w->entities[i].game];
        if (g->collide) g->collide(w, &w->entities[i]);
        sim_phase(w, "collide", i);
    }
    // The hit phases (sm_hit.h): each runs over every entity whose game has hit rules.
    bool any = false;
    for (s32 i = 0; i < w->nentities && !any; i++) any = entity_live(&w->entities[i]) && a->games[w->entities[i].game]->hit != NULL;
    if (any) {
        for (s32 i = 0; i < w->nentities; i++) {
            if (!entity_live(&w->entities[i]) || HELD(i)) continue;
            AS_GAME(i);
            const HitRules *h = a->games[w->entities[i].game]->hit;
            if (h && h->place) h->place(w, &w->entities[i]);
            sim_phase(w, "place", i);
        }
        // fighters held across games (sm_xhit.h): pinned to their holders' hold points, then placed
        if (w->xholds.n) xg_holds_place(w);
        // Grab: in entity (port) order, which settles every same-frame grab tie (two fighters
        // grabbing each other, two grabbers on one victim) for the earlier one, as each game does.
        // The tiebreak rule may draw the order instead (sm_world.h); the grab searches read each
        // other only through who is already caught, so nothing but those ties changes.
        s32 order[SM_MAX_ENTITIES];
        sm_tiebreak_order(w, SM_TIE_GRAB, order);
        // (the order covers the entities as the phase begins: one a grab spawns has no grab of its own this tick)
        s32 ngrab = w->nentities;
        for (s32 k = 0; k < ngrab; k++) {
            s32 i = order[k];
            if (!entity_live(&w->entities[i]) || WAITS(i)) continue;
            AS_GAME(i);
            const HitRules *h = a->games[w->entities[i].game]->hit;
            if (h && h->grab) h->grab(w, &w->entities[i]);
            sim_phase(w, "grab", i);
        }
        // two games' articles against each other (sm_xhit.h), before each game's own Detect
        if (match_assets_mixed(a)) xg_detect_articles(w);
        for (s32 i = 0; i < w->nentities; i++) {
            if (!entity_live(&w->entities[i])) continue;
            AS_GAME(i);
            const HitRules *h = a->games[w->entities[i].game]->hit;
            if (h && h->detect) h->detect(w, &w->entities[i]);
            sim_phase(w, "detect", i);
        }
        pieces_detect(w);   // every game's hitboxes against the runtime pieces (sm_piece.h)
        for (s32 i = 0; i < w->nentities; i++) {
            if (!entity_live(&w->entities[i])) continue;
            AS_GAME(i);
            const HitRules *h = a->games[w->entities[i].game]->hit;
            if (h && h->resolve.n) hit_resolve(w, &w->entities[i], &h->resolve);
            sim_phase(w, "resolve", i);
        }
        for (s32 i = 0; i < w->nentities; i++) {
            if (!entity_live(&w->entities[i])) continue;
            AS_GAME(i);
            const HitRules *h = a->games[w->entities[i].game]->hit;
            if (h && h->late) h->late(w, &w->entities[i]);
            sim_phase(w, "late", i);
        }
        // the holds across games after everyone resolved: a victim hit away, a holder that let go, mashing
        if (w->xholds.n) xg_holds_step(w);
    }
    sim_of(w)->view_game = 0;
    split_side_as(w, 0);
    sm_param_bind(NULL);
    sm_pack_bind(NULL);
    w->tick++;
}

bool oracle(World *w, const Entity *e, const char *point, void *out, size_t size)
{
    OracleSource *o = sim_of(w)->oracle;
    if (!o || !o->get) return false;
    return o->get(o, e ? entity_index(w, e) : -1, point, w->tick, out, size);
}

// xorshift32 streams; gameplay draws may be served by the oracle instead (§4.6).
static u32 xorshift(u32 *s)
{
    u32 x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *s = x;
}

u32 rng_gameplay(World *w, s32 entity, const char *purpose, u32 range)
{
    u32 v;
    OracleSource *o = sim_of(w)->oracle;
    if (o && o->get) {   // only a test harness pays for naming the point
        char point[64];
        snprintf(point, sizeof point, "rng.%s", purpose);
        if (o->get(o, entity, point, w->tick, &v, sizeof v)) return range ? v % range : v;
    }
    v = xorshift(&w->rng.gameplay);
    return range ? v % range : v;
}

u32 rng_cosmetic(World *w, u32 range)
{
    u32 v = xorshift(&w->rng.cosmetic);
    return range ? v % range : v;
}

// --- tiebreaks (sm_world.h, research/port_priority.md) -------------------------------------------

static u32 mix32(u32 h)   // murmur3's finalizer
{
    h ^= h >> 16;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13;
    h *= 0xC2B2AE35u;
    h ^= h >> 16;
    return h;
}

u32 sm_tiebreak_draw(const World *w, SmTie kind, s32 a, s32 b)
{
    u32 lo = (u32)(a < b ? a : b), hi = (u32)(a < b ? b : a);
    u32 h = mix32(w->rules.seed ^ 0x7E1EB4E4u);
    h = mix32(h ^ w->tick);
    h = mix32(h ^ ((u32)kind * 0x9E3779B9u));
    h = mix32(h ^ lo);
    return mix32(h ^ (hi * 0x85EBCA6Bu));
}

s32 sm_tiebreak(const World *w, s32 faithful, s32 other, SmTie kind)
{
    if (!sm_tiebreak_random(w) || faithful == other) return faithful;
    s32 lo = faithful < other ? faithful : other, hi = faithful < other ? other : faithful;
    return (sm_tiebreak_draw(w, kind, lo, hi) >> 7) & 1u ? hi : lo;
}

bool sm_tiebreak_swap(const World *w, s32 a, s32 b, SmTie kind)
{
    s32 lo = a < b ? a : b, hi = a < b ? b : a;
    return sm_tiebreak(w, lo, hi, kind) != lo;
}

u32 sm_tiebreak_key(const World *w, SmTie kind, s32 id)
{
    return sm_tiebreak_random(w) ? sm_tiebreak_draw(w, kind, id, -1) : (u32)id;
}

static u16 ledge_stamp(const World *w) { u16 t = (u16)(w->tick + 1u); return t ? t : 1u; }

void sm_ledge_catch_mark(World *w, Entity *e)
{
    if (sm_tiebreak_random(w)) e->fighter.ledge_tick = ledge_stamp(w);
}

bool sm_ledge_caught_now(const World *w, const Entity *e)
{
    return sm_tiebreak_random(w) && e->kind == SM_KIND_FIGHTER && e->fighter.ledge_tick == ledge_stamp(w);
}

bool sm_ledge_tie(const World *w, const Entity *holder, const Entity *e)
{
    if (holder == e || !sm_ledge_caught_now(w, holder)) return false;
    s32 h = entity_index(w, holder), me = entity_index(w, e);
    return sm_tiebreak(w, h, me, SM_TIE_LEDGE) == me;
}

void sm_tiebreak_order(const World *w, SmTie kind, s32 *order)
{
    s32 n = w->nentities;
    u32 key[SM_MAX_ENTITIES];
    for (s32 i = 0; i < n; i++) {
        order[i] = i;
        key[i] = sm_tiebreak_key(w, kind, i);
    }
    if (!sm_tiebreak_random(w)) return;
    for (s32 i = 1; i < n; i++)   // insertion sort by (key, index)
        for (s32 j = i; j > 0; j--) {
            s32 x = order[j - 1], y = order[j];
            if (key[x] < key[y] || (key[x] == key[y] && x < y)) break;
            order[j - 1] = y;
            order[j] = x;
        }
}

void sm_enter(Entity *e, const StateDef *def)
{
    e->sm.id = def->native_id;
    e->sm.frame = 0;
}
