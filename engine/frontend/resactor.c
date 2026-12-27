// resactor.c — the results screen's winner as a real, controllable fighter (resactor.h).
#include "resactor.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "sm_sim.h"
#include "sm_split.h"

#define RA_PREROLL 150u         // idle ticks before the results' first tick: the fighter's entrance is over and it stands (as sndaudit does)
#define RA_FLAT_HALF 100000.0F  // the flat stage's floor runs this far each way from the middle, in canonical units (about 20 times what a fighter runs in 3000 ticks)

typedef struct RaSnap {
    bool valid;
    u32 t;          // the results tick the state is the start of
    size_t cap;     // buf's capacity
    size_t len;     // bytes saved: the World's header and its used entities
    u32 nent;
    u8 *buf;
    ResCam cam;
    SmPad prev;
} RaSnap;

struct ResActor {
    Sim sim;                // large (a World): the actor is allocated, not embedded
    MatchAssets *own;       // the flat copy of the match's assets (NULL: the match's own are in use)
    bool flat;
    s32 mgame, kind, port;
    u32 next;               // the results tick the next step is for (0xFFFFFFFF: none yet)
    ResCam cam;
    SmPad prev;             // the last tick's pad (the D-pad's edges)
    RaSnap ring[RA_RING];
    // the session's binding (resactor_step)
    u32 match, serial;
    bool ok;
};

bool resactor_pad_active(const SmPad *p)
{
    if (p->buttons & (u16)~SM_PAD_START) return true;
    const s32 d = RA_STICK_DEAD;
    if (abs((s32)p->sx) >= d || abs((s32)p->sy) >= d || abs((s32)p->cx) >= d || abs((s32)p->cy) >= d) return true;
    return p->l >= RA_TRIGGER_DEAD || p->r >= RA_TRIGGER_DEAD;
}

// --- the flat stage -------------------------------------------------------------------------------------------------------------
// One floor, +-RA_FLAT_HALF long at y 0, carrying the surface of the match stage's longest solid floor (friction, material, the game's raw flags;
// no ledge flags, not a drop-through), one static collision object, spawn points for every port at x -10 (facing the middle), a respawn point and
// blast zones far outside. No walls, no ceiling, no ledges within reach: a fighter walks, runs and falls on it for as long as anyone plays.
static void flat_free(Stage *st);
static bool flat_stage(const MatchAssets *as, Stage *st)
{
    const Stage *o = &as->stage;
    StageVertex attr;
    memset(&attr, 0, sizeof attr);
    f32 best = -1.0F;
    for (s32 l = 0; l < stage_nlines_own(o); l++) {
        const StageLine *ln = &o->lines[l];
        if (ln->kind != SM_LINE_FLOOR) continue;
        for (s32 i = 0; i + 1 < ln->nverts; i++) {
            const StageVertex *v = &o->verts[ln->v0 + i], *n = v + 1;
            if (v->flags & SM_SURF_PASS) continue;
            const f32 len = fabsf(n->pos.x - v->pos.x);
            if (len > best) best = len, attr = *v;
        }
    }
    attr.flags &= ~(u32)(SM_SURF_PASS | SM_SURF_LEDGE_L | SM_SURF_LEDGE_R | SM_SURF_SUPERSOFT);
    // (the stage game's units: SSB64's are 1/30 of a canonical unit, so its floor is 30 times as many numbers long)
    const f32 sc = sm_game_scale(as, as->stage_game, 0);
    const f32 half = RA_FLAT_HALF / (sc > 0.0F ? sc : 1.0F);
    memset(st, 0, sizeof *st);
    st->game = o->game;
    st->verts = calloc(2, sizeof *st->verts);
    st->lines = calloc(1, sizeof *st->lines);
    st->objects = calloc(1, sizeof *st->objects);
    st->points = calloc(9, sizeof *st->points);
    if (!st->verts || !st->lines || !st->objects || !st->points) return false;
    st->verts[0] = attr, st->verts[0].pos = (Vec2){ -half, 0.0F };
    st->verts[1] = attr, st->verts[1].pos = (Vec2){ half, 0.0F };
    st->nverts = 2;
    st->lines[0] = (StageLine){ .v0 = 0, .nverts = 2, .kind = SM_LINE_FLOOR, .object = 0, .prev = -1, .next = -1 };
    st->nlines = 1;
    st->objects[0] = (StageObject){ .binding = -1 };
    st->nobjects = 1;
    for (s32 p = 0; p < 8; p++) st->points[p] = (StagePoint){ { -10.0F, 0.0F, 0.0F }, SM_POINT_SPAWN, p, 0 };
    st->points[8] = (StagePoint){ { 0.0F, 30.0F, 0.0F }, SM_POINT_RESPAWN, 0, 0 };
    st->npoints = 9;
    st->blast = (StageRect){ -100.0F * half, 100.0F * half, 100.0F * half, -100.0F * half };
    st->camera = st->blast;
    st->bounds = (StageRect){ -half, half, 0.0F, 0.0F };
    stage_finalize(st);
    return true;
}

MatchAssets *resactor_make_flat(const MatchAssets *as)
{
    Stage st;
    if (!flat_stage(as, &st)) {
        flat_free(&st);
        return NULL;
    }
    MatchAssets *own = match_assets_with_stage(as, &st);
    if (!own) flat_free(&st);
    return own;
}

void resactor_free_flat(MatchAssets *as) { match_assets_free_with_stage(as); }

static void flat_free(Stage *st)
{
    free(st->verts), free(st->lines), free(st->objects), free(st->points);
    memset(st, 0, sizeof *st);
}

// --- the state ring -------------------------------------------------------------------------------------------------------------
static void snap_save(ResActor *a, u32 t)
{
    RaSnap *r = &a->ring[t % RA_RING];
    const World *w = &a->sim.world;
    const size_t len = offsetof(World, entities) + (size_t)w->nentities * sizeof(Entity);
    if (len > r->cap) {
        u8 *nb = realloc(r->buf, len);
        if (!nb) { r->valid = false; return; }
        r->buf = nb, r->cap = len;
    }
    memcpy(r->buf, w, len);
    r->len = len, r->nent = (u32)w->nentities, r->t = t, r->cam = a->cam, r->prev = a->prev, r->valid = true;
}

static bool snap_restore(ResActor *a, u32 t)
{
    RaSnap *r = &a->ring[t % RA_RING];
    if (!r->valid || r->t != t) return false;
    World *w = &a->sim.world;
    const s32 cur = w->nentities;
    memcpy(w, r->buf, r->len);
    for (s32 i = (s32)r->nent; i < cur && i < SM_MAX_ENTITIES; i++) memset(&w->entities[i], 0, sizeof w->entities[i]);   // (entities spawned since: gone)
    a->cam = r->cam, a->prev = r->prev;
    return true;
}

// --- stepping -------------------------------------------------------------------------------------------------------------------
// The sandbox special case: a taunt left on the player's next input beyond it (any button, a stick or trigger past its deadzone, a new D-pad press).
static void maybe_cancel(ResActor *a, const SmPad *pad)
{
    World *w = &a->sim.world;
    if (w->nentities < 1) return;
    Entity *e = &w->entities[0];
    const GameModule *gm = entity_game(w, e);
    if (!gm || !gm->results_cancel || split_class(w, e) != SM_SC_TAUNT) return;
    const u16 dp = SM_PAD_DU | SM_PAD_DD | SM_PAD_DL | SM_PAD_DR;
    const bool edge = (pad->buttons & dp & (u16)~a->prev.buttons) != 0;
    SmPad rest = *pad;
    rest.buttons &= (u16)~dp;
    if (edge || resactor_pad_active(&rest)) gm->results_cancel(w, e);
}

static void step_once(ResActor *a, const SmPad *pad, u32 world_tick)
{
    SmPad pads[SM_MAX_PORTS];
    memset(pads, 0, sizeof pads);
    memset(a->sim.event_seq, 0, sizeof a->sim.event_seq);
    a->sim.world.tick = world_tick;   // (the events carry it: the session's tick, the audio queue's key)
    maybe_cancel(a, pad);             // (a cancel emits its stops: in this tick's sequence, before the step's events)
    if (a->port >= 0 && a->port < SM_MAX_PORTS) pads[a->port] = *pad;
    sim_step_pads(&a->sim, pads, a->port + 1);
    a->prev = *pad;
}

ResActor *resactor_new(const MatchAssets *as, s32 mgame, s32 kind, s32 port)
{
    ResActor *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->mgame = mgame, a->kind = kind, a->port = port, a->next = 0xFFFFFFFFu;
    // the flat stage first; a game that can't run on it falls back to the match's own stage (the fighter may then walk off it)
    for (int pass = 0; pass < 2; pass++) {
        const MatchAssets *use = as;
        if (pass == 0) {
            Stage st;
            if (!flat_stage(as, &st)) { flat_free(&st); continue; }
            a->own = match_assets_with_stage(as, &st);
            if (!a->own) { flat_free(&st); continue; }
            use = a->own;
        }
        const s32 chr = asset_char_for(use, fsession_sm_game(mgame), kind);
        if (chr < 0) { if (a->own) match_assets_free_with_stage(a->own), a->own = NULL; continue; }
        memset(&a->sim, 0, sizeof a->sim);
        sim_init(&a->sim, use, 7, SM_MAX_ENTITIES);
        const SimSlot slot = { (CharId)chr, port };
        if (sim_start_match(&a->sim, &slot, 1) && a->sim.world.nentities >= 1) {
            a->flat = pass == 0;
            break;
        }
        if (a->own) match_assets_free_with_stage(a->own), a->own = NULL;
        if (pass == 1) { free(a); return NULL; }
    }
    if (a->sim.world.nentities < 1) { resactor_destroy(a); return NULL; }
    a->sim.world.rules.lap = 1;   // (nobody is KO'd: the games' blast-zone and damage KO checks stand down, sm_world.h MatchRules.lap)
    SmPad idle;
    memset(&idle, 0, sizeof idle);
    u32 tick = 0;
    for (u32 i = 0; i < RA_PREROLL; i++) step_once(a, &idle, tick++);
    rescam_init(&a->cam, (a->sim.world.entities[0].posture.facing < 0 ? -1.0F : 1.0F) * RESCAM_START_OFFSET);
    memset(&a->prev, 0, sizeof a->prev);
    return a;
}

void resactor_destroy(ResActor *a)
{
    if (!a) return;
    for (int i = 0; i < RA_RING; i++) free(a->ring[i].buf);
    if (a->own) match_assets_free_with_stage(a->own);
    free(a);
}

bool resactor_tick(ResActor *a, u32 t, const SmPad *pad, u32 world_tick, const SimEventSink *sink)
{
    if (a->next == 0xFFFFFFFFu) a->next = t;
    if (a->next != t) {
        if (!snap_restore(a, t)) return false;
        a->next = t;
    }
    snap_save(a, t);
    a->sim.events = sink ? *sink : (SimEventSink){ NULL, NULL };
    step_once(a, pad, world_tick);
    a->sim.events = (SimEventSink){ NULL, NULL };
    rescam_step(&a->cam, resactor_pad_active(pad));
    a->next = t + 1;
    return true;
}

const Sim *resactor_core_sim(const ResActor *a) { return a ? &a->sim : NULL; }
bool resactor_core_flat(const ResActor *a) { return a && a->flat; }

u64 resactor_core_hash(const ResActor *a)
{
    u64 h = sim_checksum(&a->sim);
    h = h * 1099511628211ull ^ (u64)(u32)(a->cam.yaw * 1000.0F);
    h = h * 1099511628211ull ^ (u64)a->cam.mode ^ ((u64)a->cam.armed << 8) ^ ((u64)a->cam.timer << 16) ^ ((u64)a->cam.quiet << 32);
    h = h * 1099511628211ull ^ (u64)a->prev.buttons;
    return h;
}

// --- the session's actor --------------------------------------------------------------------------------------------------------
void resactor_free(FSession *s)
{
    resactor_destroy(s->actor);
    s->actor = NULL;
}

// The winner's pad for the actor: its synced frame, START taken out (it leaves the screen); neutral for a CPU or a player who left, while the
// next theme's popup is open (the D-pad is its menu) and on system frames. False: neutral.
bool resactor_winner_pad(const FSession *s, const PadFrame *in, SmPad *out)
{
    memset(out, 0, sizeof *out);
    const s32 w = s->st.stats.winner;
    if (w < 0 || w >= SESSION_MAX_PLAYERS) return false;
    const MatchSlot *sl = &s->st.desc.slot[w];
    if (!sl->active || mslot_cpu(sl) || ((s->st.room.gone >> w) & 1u) || s->st.party.popup == PARTY_POPUP_THEME || pad_sys_code(&in[w])) return false;
    memcpy(out, &in[w], sizeof *out);   // (the same 8 bytes: PadFrame == SmPad)
    out->buttons &= (u16)~PAD_START;
    return true;
}

static u32 s_serial;   // (the renderer restarts its framing on a new serial)

static ResActor *build_session_actor(FSession *s)
{
    const MatchAssets *as = fsession_match_assets(s);
    const MatchStats *m = &s->st.stats;
    if (!as || m->winner >= SESSION_MAX_PLAYERS) return NULL;
    const MatchSlot *sl = &s->st.desc.slot[m->winner];
    if (!sl->active) return NULL;
    ResActor *a = resactor_new(as, sl->game, sl->kind, (s32)m->winner);
    if (!a) return NULL;
    a->match = s->st.match_count, a->serial = ++s_serial, a->ok = true;
    return a;
}

void resactor_step(FSession *s, const PadFrame *in)
{
    const MatchStats *m = &s->st.stats;
    if (m->winner >= SESSION_MAX_PLAYERS || s->st.phase != SESSION_RESULTS) {
        resactor_free(s);
        return;
    }
    const u32 t = s->st.timer;
    ResActor *a = s->actor;
    if (a && (a->match != s->st.match_count || a->port != (s32)m->winner)) resactor_free(s), a = NULL;
    if (!a) {
        a = build_session_actor(s);
        s->actor = a;
        if (getenv("SM_RES_FRAME")) fprintf(stderr, "res actor: build at results tick %u: %s (match %u port %d)\n", (unsigned)t, a ? "ok" : "FAILED", (unsigned)s->st.match_count, (int)m->winner);
        if (!a) return;
    }
    SmPad pad;
    resactor_winner_pad(s, in, &pad);
    if (!resactor_tick(a, t, &pad, (u32)s->st.tick, &s->sim.events)) {   // (no state for this tick: a fresh actor, idle, from here)
        resactor_free(s);
        a = build_session_actor(s);
        s->actor = a;
        if (getenv("SM_RES_FRAME")) fprintf(stderr, "res actor: fresh at results tick %u: %s\n", (unsigned)t, a ? "ok" : "FAILED");
        if (!a) return;
        resactor_tick(a, t, &pad, (u32)s->st.tick, &s->sim.events);
    }
    if (getenv("SM_RES_FRAME") && t % 10 == 0) {
        const Entity *e = &a->sim.world.entities[0];
        fprintf(stderr, "res actor: tick %u status %d pos %.1f %.1f cam yaw %.1f mode %d\n", (unsigned)t, (int)e->sm.id, (double)e->posture.pos.x, (double)e->posture.pos.y, (double)a->cam.yaw, (int)a->cam.mode);
    }
}

const Sim *resactor_sim(const FSession *s, s32 *port)
{
    const ResActor *a = s ? s->actor : NULL;
    if (!a || !a->ok) return NULL;
    if (port) *port = a->port;
    return &a->sim;
}

bool resactor_camera(const FSession *s, f32 *yaw_deg, u32 *serial)
{
    const ResActor *a = s ? s->actor : NULL;
    if (!a || !a->ok) return false;
    if (yaw_deg) *yaw_deg = a->cam.yaw;
    if (serial) *serial = a->serial;
    return true;
}
