// vfx.c — the visual effects under rollback (see vfx.h).
#include "vfx.h"

#include <string.h>

#include "sm_sim.h"

static VfxGame *route(Vfx *v, const SimEvent *ev)
{
    return ev->game < SM_GAME_COUNT && v->game[ev->game].self ? &v->game[ev->game] : NULL;
}

static bool q_want(void *u, const SimEvent *ev)
{
    VfxGame *g = route(u, ev);
    return g && g->want && g->want(g->self, ev);
}

static bool q_same(void *u, const SimEvent *a, const SimEvent *b)
{
    VfxGame *g = route(u, a);
    if (g && g->same) return g->same(g->self, a, b);
    return a->kind == b->kind && a->game == b->game && a->nargs == b->nargs &&
           !memcmp(a->args, b->args, sizeof(u32) * a->nargs);
}

static void q_spawn(void *u, FxInst *fi)
{
    Vfx *v = u;
    VfxGame *g = route(v, &fi->ev);
    if (!g || !g->spawn) return;
    // The age: how far the display clock is past the event's tick. In play the clock trails the step
    // (it moves in vfx_frame, after the ticks), so a new effect has age 0 and the frame's clock step
    // gives it its first frame; a resimulated past tick's has the frames it missed.
    u32 age = 0;
    if (v->clock_set && v->clock > fi->tick) {
        u64 d = v->clock - fi->tick;
        d = d > VFX_MAX_CATCHUP ? VFX_MAX_CATCHUP : d;
        for (u64 t = fi->tick, n = d; t < fi->tick + n; t++) d -= vfx_held(v, t);   // (the paused ticks shown since: no frames missed there)
        age = (u32)d;
    }
    // An effect a mixed match's entrance pre-roll started (sm_sim.c sim_countdown_enable: World ticks run before the match's
    // first shown one, World.countdown_at) is that much along when the match is first shown: the pipe has risen as far as the
    // fighter it brings. (The pre-roll's ticks are World ticks: SimEvent.tick.)
    const World *w = v->world;
    if (w && w->go_tick && fi->ev.tick < w->countdown_at) {
        const u32 pre = w->countdown_at - fi->ev.tick;
        age += pre > VFX_MAX_PREROLL ? VFX_MAX_PREROLL : pre;
    }
    g->spawn(g->self, fi, v->world, age);
}

static void q_cancel(void *u, FxInst *fi)
{
    VfxGame *g = route(u, &fi->ev);
    if (g && g->cancel) g->cancel(g->self, fi);
}

static void q_final(void *u, FxInst *fi)
{
    VfxGame *g = route(u, &fi->ev);
    if (g && g->final) g->final(g->self, fi);
}

void vfx_init(Vfx *v)
{
    memset(v, 0, sizeof *v);
    FxHooks h = { v, q_want, q_spawn, q_cancel, q_final, q_same };
    fx_init(&v->q, &h);
}

static void drop_games(Vfx *v)
{
    for (s32 g = 0; g < SM_GAME_COUNT; g++) {
        if (v->game[g].self && v->game[g].destroy) v->game[g].destroy(v->game[g].self);
        memset(&v->game[g], 0, sizeof v->game[g]);
    }
}

void vfx_clear(Vfx *v)
{
    fx_clear(&v->q);   // the adapters' instances go with them
    drop_games(v);
    v->clock_set = false;
}

void vfx_free(Vfx *v)
{
    vfx_clear(v);
    vfx_dl_free(&v->dl);
}

void vfx_set_game(Vfx *v, GameId g, const VfxGame *game)
{
    if (g >= SM_GAME_COUNT) return;
    if (v->game[g].self && v->game[g].destroy) v->game[g].destroy(v->game[g].self);
    memset(&v->game[g], 0, sizeof v->game[g]);
    if (game) v->game[g] = *game;
}

void vfx_step_begin(Vfx *v, u64 tick) { fx_step_begin(&v->q, tick); }
void vfx_event(Vfx *v, const SimEvent *ev) { fx_event(&v->q, ev); }
void vfx_step_end(Vfx *v, u64 tick) { fx_step_end(&v->q, tick); }
void vfx_loaded(Vfx *v, u64 next_tick) { fx_rollback(&v->q, next_tick); }

void vfx_hold(Vfx *v, u64 tick, bool held)
{
    v->hold_tick[tick % VFX_HOLD_RING] = tick;
    v->hold_on[tick % VFX_HOLD_RING] = held;
}

bool vfx_held(const Vfx *v, u64 tick) { return v->hold_tick[tick % VFX_HOLD_RING] == tick && v->hold_on[tick % VFX_HOLD_RING]; }

void vfx_frame(Vfx *v, u64 display_tick, u64 final_tick, const World *w)
{
    fx_finalize(&v->q, final_tick);
    u32 n = 0;
    if (!v->clock_set) {
        v->clock_set = true;
        n = 1;
    } else if (display_tick > v->clock) {
        u64 d = display_tick - v->clock;
        n = d > VFX_MAX_CATCHUP ? VFX_MAX_CATCHUP : (u32)d;
    }
    // A clock behind the display (a rewind, a new session) resets to it without stepping back.
    v->clock = display_tick;
    for (u32 i = 0; i < n; i++) {
        if (display_tick >= n && vfx_held(v, display_tick - n + i)) {   // (the session's tick display_tick - n + i: the match paused there)
            v->held++;
            continue;
        }
        for (s32 g = 0; g < SM_GAME_COUNT; g++)
            if (v->game[g].self && v->game[g].step) v->game[g].step(v->game[g].self, w);
        v->steps++;
    }
}

// The camera in a game's units when the world (the stage's) is k of them: p_stage = k p_game. The view
// stays rigid (its translation and the eye over k): eye space is the stage's over k, which a
// perspective projection sees only in depth (its z offset over k) and an orthographic one in its scales.
static void units_view(VfxView *o, const VfxView *v, f32 k)
{
    *o = *v;
    f32 ik = 1.0F / k;
    for (int r = 0; r < 3; r++) o->view[r][3] = v->view[r][3] * ik, o->inv_view[r][3] = v->inv_view[r][3] * ik;
    o->eye = (Vec3){ v->eye.x * ik, v->eye.y * ik, v->eye.z * ik };
    if (v->proj[0] == 0.0F) o->proj[6] = v->proj[6] * ik;
    else o->proj[1] = v->proj[1] * k, o->proj[3] = v->proj[3] * k, o->proj[5] = v->proj[5] * k;
    for (int i = 0; i < 12; i++) o->view_proj[i] = v->view_proj[i] * k;   // view_proj x scale(k)
}

// An adapter's units against the stage's: a game's adapter draws in its fighters' units (a mixed match,
// research/crossgame.md §11.2), the house in the stage's (it converts as it derives).
static f32 adapter_units(const World *w, s32 g)
{
    if (g == VFX_GAME_STAGE_UNITS || !w || sim_ofc(w)->magic != SIM_MAGIC) return 1.0F;
    f32 k = sm_units_to_stage(world_assets(w), (GameId)g, w->rules.xg_size);
    return k > 0.0F ? k : 1.0F;
}

const VfxDrawList *vfx_draw(Vfx *v, const World *w, const VfxView *view)
{
    VfxDrawList *dl = &v->dl;
    vfx_dl_reset(dl);
    for (s32 g = 0; g < SM_GAME_COUNT; g++) {
        if (!v->game[g].self || !v->game[g].draw) continue;
        f32 k = adapter_units(w, g);
        if (k == 1.0F) {
            v->game[g].draw(v->game[g].self, w, view, dl);
            continue;
        }
        // drawn in its own units with the camera in them, then everything it added scaled into the stage's
        VfxView gv;
        units_view(&gv, view, k);
        u32 nv = dl->nv, nop = dl->nop, npal = dl->npal;
        v->game[g].draw(v->game[g].self, w, &gv, dl);
        for (u32 i = nv; i < dl->nv; i++)
            for (int c = 0; c < 3; c++) dl->v[i].pos[c] *= k;
        for (u32 i = npal; i < dl->npal; i++)
            for (int r = 0; r < 4; r++)
                for (int c = 0; c < 3; c++) dl->pal[i].m[r][c] *= k;
        for (u32 i = nop; i < dl->nop; i++)
            if (dl->op[i].kind == VFX_OP_MODEL) dl->op[i].units *= k;
    }
    return dl;
}

VfxStats vfx_stats(const Vfx *v)
{
    VfxStats s;
    memset(&s, 0, sizeof s);
    s.spawned = v->q.spawned;
    s.cancelled = v->q.cancelled;
    s.confirmed_again = v->q.confirmed_again;
    s.finals = v->q.finals;
    s.steps = v->steps;
    for (s32 g = 0; g < SM_GAME_COUNT; g++)
        if (v->game[g].self && v->game[g].live) s.live += v->game[g].live(v->game[g].self);
    return s;
}

bool vfx_overlay(const Vfx *v, const World *w, s32 entity, VfxOverlay *out)
{
    memset(out, 0, sizeof *out);
    if (!w || entity < 0 || entity >= w->nentities) return false;
    u32 g = w->entities[entity].game;
    if (g >= SM_GAME_COUNT || !v->game[g].self || !v->game[g].overlay) return false;
    return v->game[g].overlay(v->game[g].self, w, entity, out);
}

bool vfx_body_shake(const Vfx *v, const World *w, s32 entity, f32 out[3])
{
    out[0] = out[1] = out[2] = 0.0F;
    if (!w || entity < 0 || entity >= w->nentities) return false;
    u32 g = w->entities[entity].game;
    if (g >= SM_GAME_COUNT || !v->game[g].self || !v->game[g].body_shake) return false;
    return v->game[g].body_shake(v->game[g].self, w, entity, out);
}

bool vfx_camera_motion(const Vfx *v, GameId g, const World *w, f32 eye[3], f32 at[3], f32 *fovy_deg)
{
    if ((u32)g >= SM_GAME_COUNT || !v->game[g].self || !v->game[g].camera_motion) return false;
    return v->game[g].camera_motion(v->game[g].self, w, eye, at, fovy_deg);
}

bool vfx_camera_shake(const Vfx *v, GameId g, const World *w, f32 dist_ref, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    if ((u32)g >= SM_GAME_COUNT || !v->game[g].self || !v->game[g].camera_shake) return false;
    return v->game[g].camera_shake(v->game[g].self, w, dist_ref, out);
}

bool vfx_camera_quake(const Vfx *v, GameId g, const World *w, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    if ((u32)g >= SM_GAME_COUNT || !v->game[g].self || !v->game[g].camera_quake) return false;
    return v->game[g].camera_quake(v->game[g].self, w, out);
}
