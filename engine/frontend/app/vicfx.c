// vicfx.c — see vicfx.h. The slots' players over the index and the game backends.
#include "vicfx.h"

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>
#include <SDL3/SDL_stdinc.h>

#include "bakeseq.h"
#include "gamedata.h"
#include "manifest.h"
#include "mesh.h"
#include "sm_lock.h"

const VicFxBackend *const kVicFxBackends[MGAME_COUNT] = {
    [MGAME_MELEE] = &kVicFxMelee,
    [MGAME_ULTIMATE] = &kVicFxUlt,
    [MGAME_BRAWL] = &kVicFxBrawl,

    [MGAME_SSB64] = &kVicFxSsb64,

    [MGAME_SM4SH] = &kVicFxSm4sh,
    // [MGAME_SSB64], [MGAME_BRAWL], [MGAME_SM4SH], [MGAME_ULTIMATE]: their agents' (docs/ui/victory_fx.md)
};

#define VICFX_CATCHUP 600.0F   // frames a (re)start fast-forwards at most (a long motion's late still)
#define VICFX_STEPS_MAX 8      // effect frames a drawn frame steps at most (a stall)
#define BAKE_SLOT MODELS_FX_SLOTS

typedef struct Slot {
    bool on;
    s32 game, kind, costume;
    const VicFxBackend *be;
    void *self;
    s32 track;
    char motion[VICFX_MOTION];
    const VicFxSet *set;
    s32 next;                 // the set's next event to fire
    f32 at;                   // the motion's frame reached (the furthest: a pingpong loop going back fires nothing again)
    f32 last;                 // the frame drawn last
    f32 clock;                // the sequence's clock last seen
    f32 acc;                  // effect frames owed (fractions of the clock)
    VicFxStats st;
} Slot;

struct VicFx {
    VicFxTable table;
    s8 index[MGAME_COUNT];        // 0 not tried, 1 read, -1 none / failed, 2 extracting
    atomic_int extracted[MGAME_COUNT];   // an extraction thread's result (0 running / none, 1 done, -1 failed)
    Slot slot[MODELS_FX_SLOTS + 1];
    bool log;
};

// The index's name of a motion (its sets are "win1", "win1_wait", "appeal_hi"): Ultimate's motion kinds, which a spec may name
// directly ("win_3", "win_2_wait", "appeal_hi_r": Peach's and Samus's select motions), map onto them. Other names are kept.
static const char *index_motion(const char *m, char *buf, size_t n)
{
    int num = 0, len = 0;
    if (!m) return m;
    if (sscanf(m, "win_%d%n", &num, &len) == 1 && len && (!m[len] || !strcmp(m + len, "_wait"))) {
        snprintf(buf, n, "win%d%s", num, m + len);
        return buf;
    }
    static const char *const kAppeal[] = { "appeal_hi", "appeal_s", "appeal_lw" };
    for (size_t i = 0; i < sizeof kAppeal / sizeof *kAppeal; i++) {
        const size_t k = strlen(kAppeal[i]);
        if (!strncmp(m, kAppeal[i], k) && (!strcmp(m + k, "_r") || !strcmp(m + k, "_l"))) {
            snprintf(buf, n, "%s", kAppeal[i]);
            return buf;
        }
    }
    return m;
}

VicFx *vicfx_create(void)
{
    VicFx *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    vicfx_table_init(&v->table);
    v->log = SDL_getenv("SM_VICFX_LOG") != NULL;
    return v;
}

static void slot_free(Slot *s)
{
    if (s->be && s->self) s->be->destroy(s->self);
    memset(s, 0, sizeof *s);
}

void vicfx_destroy(VicFx *v)
{
    if (!v) return;
    for (u32 i = 0; i <= MODELS_FX_SLOTS; i++) slot_free(&v->slot[i]);
    vicfx_table_free(&v->table);
    free(v);
}


// --- the index ---------------------------------------------------------------------------------------------------------

// A table load appends sets (another game's index) and may move the set array (realloc): the slots playing a set keep its index across
// it, not the pointer (hovering a fighter of a game whose index wasn't loaded yet freed the array under the others' slots).
static void slots_unbind_sets(VicFx *v, s32 idx[MODELS_FX_SLOTS + 1])
{
    for (s32 i = 0; i <= MODELS_FX_SLOTS; i++) idx[i] = v->slot[i].set ? (s32)(v->slot[i].set - v->table.set) : -1;
}
static void slots_rebind_sets(VicFx *v, const s32 idx[MODELS_FX_SLOTS + 1])
{
    for (s32 i = 0; i <= MODELS_FX_SLOTS; i++) v->slot[i].set = idx[i] >= 0 && idx[i] < v->table.n ? &v->table.set[idx[i]] : NULL;
}

int vicfx_load_index(VicFx *v, s32 game, bool extract)
{
    if (!v || game < 0 || game >= MGAME_COUNT || !vicfx_collector(game)) return 0;
    char ip[1200];
    if (!vicfx_index_path(game, ip, sizeof ip)) return -1;
    s32 idx[MODELS_FX_SLOTS + 1];
    slots_unbind_sets(v, idx);
    int r = vicfx_table_load(&v->table, game, ip);
    if (r <= 0 && extract && gamedata_is_open(game)) {
        if (vicfx_extract_game(game, NULL, stderr) < 0) {
            slots_rebind_sets(v, idx);
            return -1;
        }
        r = vicfx_table_load(&v->table, game, ip);
    }
    slots_rebind_sets(v, idx);
    return r;
}

typedef struct ExtractJob { VicFx *v; s32 game; } ExtractJob;

static void *extract_thread(void *arg)
{
    ExtractJob *j = arg;
    s32 r = vicfx_extract_game(j->game, NULL, stderr);
    atomic_store(&j->v->extracted[j->game], r >= 0 ? 1 : -1);
    free(j);
    return NULL;
}

// The game's index ready to play from: read it, or extract it in the background (the caller tries again next frame).
static bool index_ready(VicFx *v, s32 game)
{
    if (v->index[game] == 1) return true;
    if (v->index[game] == -1) return false;
    if (v->index[game] == 2) {
        int e = atomic_load(&v->extracted[game]);
        if (!e) return false;
        v->index[game] = e > 0 && vicfx_load_index(v, game, false) > 0 ? 1 : -1;
        return v->index[game] == 1;
    }
    int r = vicfx_load_index(v, game, false);
    if (r > 0) {
        v->index[game] = 1;
        return true;
    }
    if (!vicfx_collector(game) || !gamedata_is_open(game)) {
        v->index[game] = -1;
        return false;
    }
    ExtractJob *j = malloc(sizeof *j);
    pthread_t th;
    if (!j) return false;
    *j = (ExtractJob){ v, game };
    atomic_store(&v->extracted[game], 0);
    if (pthread_create(&th, NULL, extract_thread, j)) {
        free(j);
        v->index[game] = -1;
        return false;
    }
    pthread_detach(th);
    v->index[game] = 2;
    if (v->log) SDL_Log("vicfx: %s: extracting the victory effects' index", kManifestGameKeys[game]);
    return false;
}

// --- a slot's player ---------------------------------------------------------------------------------------------------

static void view_of(VicFxCam *out, const f32 view[16], const f32 proj[16])
{
    s32 vp[4] = { 0, 0, 0, 0 };
    mesh_viewport_get(vp);
    memcpy(out->view, view, sizeof out->view);
    memcpy(out->proj, proj, sizeof out->proj);
    out->w = vp[2] > 0 ? (u32)vp[2] : 512u, out->h = vp[3] > 0 ? (u32)vp[3] : 512u;
    vfx_view_from_gl(&out->v, view, proj, out->w, out->h);
    out->v.model_zbias = 0.0F;
}

static bool slot_bind(VicFx *v, Slot *s, s32 game, s32 kind, s32 costume)
{
    if (s->on && s->game == game && s->kind == kind && s->costume == costume) return s->self != NULL;
    const VicFxBackend *be = kVicFxBackends[game];
    // the same game's layer serves the next fighter too (reset; its pose names the kind): hovering across the roster
    // reads no effect bank twice
    void *keep = s->be == be ? s->self : NULL;
    if (s->be && s->self && !keep) s->be->destroy(s->self), s->self = NULL;
    VicFxStats st = s->st;
    memset(s, 0, sizeof *s);
    s->st = st;
    s->on = true, s->game = game, s->kind = kind, s->costume = costume, s->be = be, s->track = -2;
    if (keep) be->reset(keep);
    s->self = keep ? keep : be ? be->create(kind, costume) : NULL;
    if (v->log) SDL_Log("vicfx: %s kind %d c%d: %s", kManifestGameKeys[game], (int)kind, (int)costume, s->self ? "playing" : "no backend layer");
    return s->self != NULL;
}

static void pose_of(Slot *s, const ModelsBake *b)
{
    VicFxPose p;
    memset(&p, 0, sizeof p);
    p.kind = s->kind, p.costume = s->costume;
    if (!models_bake_skel(b, &p.skel)) return;
    s->be->pose(s->self, &p);
}

// Fire the set's events up to frame f (inclusive).
static void fire_upto(VicFx *v, Slot *s, f32 f)
{
    while (s->set && s->next < s->set->n) {
        const VicFxEv *e = &v->table.ev[s->set->first + s->next];
        if (e->frame > f + 1e-3F) break;
        s->be->fire(s->self, e);
        s->next++;
        s->st.fired++;
    }
}

static void step_once(Slot *s, const VicFxCam *view)
{
    s->be->step(s->self, view);
    s->st.steps++;
}

// From frame 0 to f->frame: the events fired at their frames with the body posed there, each frame stepped after its events (the
// frame drawn too, as the match steps before it draws: a set started on that frame shows its first frame, a trail has its sample). `fresh`:
// everything of the slot's off first (the same motion again), else the last motion's effects live on past its change.
static void start_motion(VicFx *v, Slot *s, const ModelsFxFrame *f, bool fresh)
{
    VicFxCam view;
    view_of(&view, f->view, f->proj);
    if (fresh) s->be->reset(s->self);
    else s->be->change(s->self);
    s->track = f->track;
    snprintf(s->motion, sizeof s->motion, "%s", f->motion ? f->motion : "");
    char im[VICFX_MOTION];
    s->set = vicfx_table_find_kind(&v->table, s->game, s->kind, index_motion(s->motion, im, sizeof im));
    s->next = 0;
    s->clock = f->clock, s->acc = 0.0F;
    s->st.restarts++;
    f32 end = f->frame < 0.0F ? 0.0F : f->frame > VICFX_CATCHUP ? VICFX_CATCHUP : f->frame;
    const s32 last = (s32)floorf(end);
    // (a motion with nothing listed: nothing to catch up, unless the fighter's code keeps effects of its own on: Brawl Lucario's aura)
    const bool code_fx = s->be == &kVicFxBrawl && vicfx_brawl_code_fx(s->kind);
    for (s32 k = 0; s->set && (s->set->n || code_fx) && k <= last; k++) {
        // the body at frame k (the last: the frame drawn, the caller's pose)
        ModelsBake *b = NULL;
        if (k < last && f->models) {
            ModelsBakePose p;
            memset(&p, 0, sizeof p);
            snprintf(p.motion, sizeof p.motion, "%s", s->motion);
            p.frame = (f32)k, p.yaw = f->yaw;
            char err[96];
            b = models_bake_begin(f->models, f->game, f->kind, f->costume, &p, err, sizeof err);
        }
        pose_of(s, b ? b : f->pose);
        fire_upto(v, s, k < last ? (f32)k : end);
        step_once(s, &view);   // (every frame, the one drawn too: the match steps a tick's effects after its requests, before its draw)
        if (b) models_bake_end(b);
    }
    s->at = s->last = end;
}

static void slot_frame(VicFx *v, Slot *s, const ModelsFxFrame *f, bool draw)
{
    // Another motion: its start (what the game ends at a state change ends; the rest lives on), then a fast-forward from
    // its frame 0 to the frame shown. The same motion jumping (a loop's wrap, the select track starting it over after an
    // idle that loops it, a release back to the idle, a scrub: the frame moved further than the clock lets it): everything
    // off and the same fast-forward, so a frame shows what the motion played from its start shows there. Otherwise it plays
    // on: another track going on with the same motion (the still's into its own idle loop), a pingpong loop's return
    // (which fires nothing again: events fire once past the furthest frame reached).
    const bool changed = s->track == -2 || strcmp(s->motion, f->motion ? f->motion : "");
    const f32 dclock = f->clock - s->clock, slack = fmaxf(dclock, 0.0F);
    const bool jumped = !changed && (f->frame < s->last - slack - 1.5F || f->frame > s->last + 2.0F * slack + 1.5F);
    s->track = f->track;
    if (v->log && (changed || jumped))
        SDL_Log("vicfx: slot %d: %s %s@%g%s (was %g, clock %+g)", (int)f->slot, kManifestGameKeys[s->game], f->motion ? f->motion : "", (double)f->frame,
                jumped ? " (again)" : "", (double)s->last, (double)dclock);
    if (changed || jumped) {
        start_motion(v, s, f, jumped);
    } else {
        pose_of(s, f->pose);
        VicFxCam view;
        view_of(&view, f->view, f->proj);
        const f32 dframe = f->frame - s->at;
        fire_upto(v, s, f->frame);
        // the effects' clock: the sequence's, or the frames scrubbed while it stands
        s->acc += fmaxf(dclock > 0.0F ? dclock : 0.0F, dframe > 0.0F ? dframe : 0.0F);
        s32 n = 0;
        while (s->acc >= 1.0F && n < VICFX_STEPS_MAX) step_once(s, &view), s->acc -= 1.0F, n++;
        if (s->acc > 1.0F) s->acc = 0.0F;   // (a stall: the rest dropped)
        if (f->frame > s->at) s->at = f->frame;
        s->last = f->frame;
        s->clock = f->clock;
    }
    if (draw) {
        VicFxCam view;
        view_of(&view, f->view, f->proj);
        s->be->draw(s->self, &view);
    }
}

static void hook_draw(void *user, const ModelsFxFrame *f)
{
    VicFx *v = user;
    if (!v || f->game < 0 || f->game >= MGAME_COUNT || !kVicFxBackends[f->game] || f->slot < 0 || f->slot >= MODELS_FX_SLOTS) return;
    if (!index_ready(v, f->game)) return;
    // (its files an importer job's right now: this frame without them, the next catches up: slot_frame fires what it passed)
    const s32 dom = kVicFxBackends[f->game]->domain;
    if (dom && !sm_trylock(dom)) return;
    Slot *s = &v->slot[f->slot];
    if (slot_bind(v, s, f->game, f->kind, f->costume)) slot_frame(v, s, f, true);
    if (dom) sm_unlock(dom);
}

// The objects a motion shows at a frame (ModelsFxHooks.props): its prop rows up to the frame (made, shown, given a motion, put
// away); a victory's wait (winN_wait) starts with what its victory (winN) left out, as the sequence plays it into the wait.
static void props_apply(const VicFxTable *t, const VicFxSet *set, f32 frame, bool carry, ModelsFxProp *out, u32 *n, u32 max)
{
    for (s32 i = 0; set && i < set->n; i++) {
        const VicFxEv *e = &t->ev[set->first + i];
        if (e->frame > frame + 1e-3F || (e->kind != VICFX_PROP && e->kind != VICFX_PROP_HIDE)) continue;
        char nm[VICFX_NAME];
        snprintf(nm, sizeof nm, "%s", e->name);
        char *colon = strchr(nm, ':');
        u64 motion = 0;
        if (colon) *colon = 0, motion = strtoull(colon + 1, NULL, 16);
        u32 k = 0;
        while (k < *n && strcmp(out[k].name, nm)) k++;
        if (e->kind == VICFX_PROP_HIDE) {   // put away
            if (k < *n) memmove(&out[k], &out[k + 1], sizeof *out * (*n - k - 1)), (*n)--;
            continue;
        }
        if (k == *n) {
            if (*n >= max || colon) continue;   // (a motion for an object not there)
            memset(&out[k], 0, sizeof out[k]);
            snprintf(out[k].name, sizeof out[k].name, "%s", nm);
            (*n)++;
        }
        if (motion) out[k].motion = motion;
        else if (e->a == 0) out[k].at = carry ? 0.0F : e->frame, out[k].linked = e->b != 0;   // (made; a = 1: shown again)
    }
}

static u32 hook_props(void *user, s32 game, s32 kind, const char *motion, f32 frame, ModelsFxProp *out, u32 max)
{
    VicFx *v = user;
    if (!v || game < 0 || game >= MGAME_COUNT || !motion || !index_ready(v, game)) return 0;
    char im[VICFX_MOTION];
    motion = index_motion(motion, im, sizeof im);
    u32 n = 0;
    int num = 0, len = 0;
    if (sscanf(motion, "win%d_wait%n", &num, &len) == 1 && len && !motion[len]) {
        char win[16];
        snprintf(win, sizeof win, "win%d", num);
        props_apply(&v->table, vicfx_table_find_kind(&v->table, game, kind, win), 1e9F, true, out, &n, max);
        for (u32 k = 0; k < n; k++) out[k].motion = 0;   // (the wait's own motion: the game's rule again)
    }
    props_apply(&v->table, vicfx_table_find_kind(&v->table, game, kind, motion), frame, false, out, &n, max);
    return n;
}

// The Model_Changer states a motion's scripts have set by a frame (ModelsFxHooks.parts): its part rows up to the frame, a revert clearing
// them; a victory's wait starts with what its victory set (Toon Link's win2 puts his sword and shield on his back, his win2_wait keeps them).
static void parts_apply(const VicFxTable *t, const VicFxSet *set, f32 frame, u8 *state, u32 max, bool *any)
{
    for (s32 i = 0; set && i < set->n; i++) {
        const VicFxEv *e = &t->ev[set->first + i];
        if (e->frame > frame + 1e-3F) continue;
        if (e->kind == VICFX_PART_REVERT) memset(state, 0, max), *any = true;
        else if (e->kind == VICFX_PART && e->a >= 0 && (u32)e->a < max && e->b >= 0 && e->b < 255) state[e->a] = (u8)(e->b + 1), *any = true;
    }
}

static bool hook_parts(void *user, s32 game, s32 kind, const char *motion, f32 frame, u8 *state, u32 max)
{
    VicFx *v = user;
    memset(state, 0, max);
    if (!v || game < 0 || game >= MGAME_COUNT || !motion || !index_ready(v, game)) return false;
    char im[VICFX_MOTION];
    motion = index_motion(motion, im, sizeof im);
    bool any = false;
    int num = 0, len = 0;
    if (sscanf(motion, "win%d_wait%n", &num, &len) == 1 && len && !motion[len]) {
        char win[16];
        snprintf(win, sizeof win, "win%d", num);
        parts_apply(&v->table, vicfx_table_find_kind(&v->table, game, kind, win), 1e9F, state, max, &any);
    }
    parts_apply(&v->table, vicfx_table_find_kind(&v->table, game, kind, motion), frame, state, max, &any);
    return any;
}

void vicfx_install(VicFx *v, Models *m)
{
    ModelsFxHooks h = { v, hook_draw, hook_props, hook_parts };
    models_set_fx(m, v ? &h : NULL);
}

bool vicfx_bake_draw(VicFx *v, Models *m, s32 game, s32 kind, s32 costume, const char *motion, f32 frame, f32 yaw, const ModelsBake *b,
                     const f32 view[16], const f32 proj[16])
{
    if (!v || game < 0 || game >= MGAME_COUNT || !kVicFxBackends[game] || v->index[game] < 0) return false;
    if (v->index[game] == 0) v->index[game] = vicfx_load_index(v, game, true) > 0 ? 1 : -1;
    if (v->index[game] != 1) return false;
    char im[VICFX_MOTION];
    if (!vicfx_table_find_kind(&v->table, game, kind, index_motion(motion, im, sizeof im))) return false;   // (nothing listed: nothing to draw)
    Slot *s = &v->slot[BAKE_SLOT];
    if (!slot_bind(v, s, game, kind, costume)) return false;
    s->be->reset(s->self);
    s->track = -2;   // (a bake starts over every time: deterministic)
    ModelsFxFrame f = { -1, game, kind, costume, motion, BSEQ_STILL, frame, 0.0F, b, view, proj, m, yaw };
    slot_frame(v, s, &f, true);
    return true;
}
