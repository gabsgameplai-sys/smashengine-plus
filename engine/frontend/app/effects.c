// effects.c — the frontend's visual effects (see effects.h).
#include "effects.h"
#include "loadtrace.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "mesh.h"
#include "melee_game.h"
#include "melee_stage.h"
#include "brawl_vfx.h"
#include "ult_fighters.h"
#include "ult_vfx.h"
#include "ult_effmodel.h"
#include "importer.h"
#include "ult_status.h"
#include "melee_vfx.h"
#include "ssb64_rom.h"
#include "assetcache.h"
#include "sm4sh_game.h"
#include "sm4sh_vfx.h"
#include "ssb64_vfx.h"
#include "vfx_house.h"
#include "mlgchaos.h"
#include "gfx.h"
#include "sm_lock.h"
#include "vfx_dump.h"
#include "vfx_gl.h"
#include "postfx.h"
#ifdef SM_GPU
#include "vfx_gpu.h"
#include "drawlog.h"
#endif

struct AppEffects {
    Vfx vfx;
    VfxGpu gpu;
    FSession *session;          // whose hooks point here
    bool have_match;
    u32 match_key;              // whether the adapters were built for the day scene's World (1) or the match's (0): the scene starts them over, their effects are the old World's
    MatchDesc match;            // the descriptor the adapters were built for
    u32 deferred;               // the match's adapters still to build (DEFER_*): their game's importer lock was busy
    u64 defer_since_ns;         // when the match's build began (past DEFER_BLOCK_NS the rest hold their game's importer jobs back)
    u32 held;                   // the games whose importer jobs take() holds back (importer_hold_domain)
    bool gl_ok;
    MeleeVfx *melee;            // the match's Melee adapter (owned by vfx)
    Ssb64Vfx *ssb64;            // the match's SSB64 adapter (owned by vfx)
    BrawlVfx *brawl;            // the match's Brawl adapter (owned by vfx)
    UltVfx *ult;                // the match's Ultimate adapter (owned by vfx): the game's own effect packages
    Sm4shVfx *sm4sh;            // the match's Smash 4 adapter (owned by vfx): the game's own effect banks
    VfxHouse *house;            // the house effects for the match's other games (owned by vfx)
    u64 spawned, cancelled, confirmed_again;   // totals over every match
    bool perf;                  // SM_PERF=1
    u64 perf_worst_ns, perf_gl_worst_ns, perf_sec_ns;
    u32 perf_quads, perf_live;
    VfxDump *dump;              // SM_VFX_DUMP=dir: every SM_VFX_DUMP_EVERY-th frame's draw list (at most SM_VFX_DUMP_MAX) goes to dir/f<N>.vfxd (vfx_dump.h)
    const char *dump_dir;
    u32 dump_frame, dump_every, dump_left;
    MlgChaos *chaos;            // a theme's [chaos] look (mlgchaos.h): its hits' ring, fed by the step hook; its strengths set each frame
    f32 chaos_alpha;            // the frame's fraction to the next tick (the overlay source reads it)
    // Ultimate's effect models, loaded on the importer (app_effects_set_importer): never in the step that first asks for one (an ultx run
    // and an import, 160-700 ms there: the victory screen's and a match's first Plasma Whip's long frames)
    Importer *imp;
    u32 ult_gen;                // bumped with each Ultimate adapter: a job's model for an older one goes to the store
    u32 ult_pending;            // the current adapter's model jobs not yet back
    u64 ult_models_ns;          // when they were queued (LOADING waits for them up to ULT_MODELS_WAIT_NS)
    struct FxModel { char dir[ULT_VFX_DIR]; UltEffModel em; } *mstore;   // models an adapter gave back (the next adapter's: the victory screen's rebuild)
    u32 nmstore;
};

static void hk_step_begin(void *u, u64 tick) { vfx_step_begin(&((AppEffects *)u)->vfx, tick); }
static void hk_event(void *u, const SimEvent *ev) { vfx_event(&((AppEffects *)u)->vfx, ev); }
// The house effects are derived from the World right after its step, before the queue settles the step.
// A tick the match stood paused (fsession.c match_step: the pause menu open, the sim not stepped) is held: no adapter steps on
// it (vfx_hold) and nothing is derived from the World, which hasn't moved: the effects stand still through the pause, their
// emitters and loops included, and go on from the same frame at the resume (tools/test_app_pause_fx.py).
static bool tick_held(const AppEffects *fx)
{
    const FSession *s = fx->session;
    return s && s->st.phase == SESSION_MATCH && s->st.menus.paused;
}

static void hk_step_end(void *u, u64 tick)
{
    AppEffects *fx = u;
    const bool held = tick_held(fx);
    vfx_hold(&fx->vfx, tick, held);
    if (held) {
        vfx_step_end(&fx->vfx, tick);
        return;
    }
    if (fx->house) vfx_house_derive(fx->house, &fx->vfx, fx->vfx.world, tick);
    if (fx->chaos && fx->have_match) {   // (the blasts go to the adapters built for this match)
        u32 have = 0;
        for (u32 g = 1; g < SM_GAME_COUNT; g++)
            if (fx->vfx.game[g].self) have |= 1u << g;
        mlgchaos_derive(fx->chaos, &fx->vfx, fx->vfx.world, tick, have);
    }
    if (fx->ult) ult_vfx_derive(fx->ult, &fx->vfx, fx->vfx.world, tick);
    if (fx->sm4sh) sm4sh_vfx_derive(fx->sm4sh, &fx->vfx, fx->vfx.world, tick);
    vfx_step_end(&fx->vfx, tick);
}
static void hk_loaded(void *u, u64 next)
{
    AppEffects *fx = u;
    vfx_loaded(&fx->vfx, next);
    if (fx->house) vfx_house_loaded(fx->house, fx->vfx.world, next);
    if (fx->ult) ult_vfx_loaded(fx->ult, fx->vfx.world, next);
    if (fx->sm4sh) sm4sh_vfx_loaded(fx->sm4sh, fx->vfx.world, next);
}

#ifdef SM_GPU
// The gpu backend's model effects (VFX_OP_MODEL) are drawn by the mesh renderer through mesh.h, which is backend-agnostic: the hooks forward to it.
static void *mh_create(void *u, const RmModel *rm) { (void)u; return mesh_upload(rm); }
static void mh_destroy(void *u, void *m) { (void)u; mesh_destroy(m); }
static void mh_warm(void *u, const RmModel *rm) { (void)u; mesh_programs_want(rm); }
static void mh_part_material(void *u, void *m, u32 part, const RmDraw *t) { (void)u; mesh_set_part_material(m, part, t); }
static void mh_draw(void *u, void *m, const u32 *parts, u32 np, const Mat43 *pal, u32 npal, const MeshView *mv) { (void)u; mesh_draw(m, parts, np, pal, npal, mv); }
#endif

AppEffects *app_effects_create(void)
{
    AppEffects *fx = calloc(1, sizeof *fx);
    vfx_init(&fx->vfx);
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) {   // (the gpu backend's effects pass: vfx_gpu.c)
        static const VfxGpuModels kMesh = { mh_create, mh_destroy, mh_warm, mh_part_material, mh_draw, NULL };
        vfx_gpu_set_models(&kMesh);   // (before vfx_gpu_gpu(): the adapters read the hooks once)
        fx->gl_ok = vfx_gpu_init() && !SDL_getenv("SM_NO_FX");   // $SM_NO_FX: no effects (comparison frames)
        fx->gpu = vfx_gpu_gpu();
    } else
#endif
    {
        fx->gl_ok = vfx_gl_init() && !SDL_getenv("SM_NO_FX");
        fx->gpu = vfx_gl_gpu();
    }
    if (!fx->gl_ok) SDL_Log("effects: the effects pass failed to initialise; no effects");
    fx->perf = SDL_getenv("SM_PERF") != NULL;
    fx->chaos = calloc(1, sizeof *fx->chaos);
    if (fx->gl_ok && (fx->dump_dir = SDL_getenv("SM_VFX_DUMP")) != NULL) {
        VfxGpu rec;
        fx->dump = vfx_dump_new(&fx->gpu, &rec);
        fx->gpu = rec;
        const char *e = SDL_getenv("SM_VFX_DUMP_EVERY"), *m = SDL_getenv("SM_VFX_DUMP_MAX");
        fx->dump_every = e && SDL_atoi(e) > 0 ? (u32)SDL_atoi(e) : 1;
        fx->dump_left = m && SDL_atoi(m) > 0 ? (u32)SDL_atoi(m) : 40;
    }
    return fx;
}

// ---- Ultimate's effect models on the importer ----

#define ULT_MODELS_WAIT_NS 8000000000ull   // LOADING waits this long at most for the models (past it they arrive in the match)
#define ULT_MSTORE_MAX 96

typedef struct UltModelJob {
    ImportTask t;
    AppEffects *fx;
    u32 gen;
    bool ok;
    f64 ms;
    char dir[ULT_VFX_DIR], err[160];
    UltEffModel em;
} UltModelJob;

static void mstore_put(void *user, const char *dir, UltEffModel *em)
{
    AppEffects *fx = user;
    if (!fx->mstore) fx->mstore = calloc(ULT_MSTORE_MAX, sizeof *fx->mstore);
    if (!fx->mstore || fx->nmstore >= ULT_MSTORE_MAX) {
        ult_effmodel_free(em);
        return;
    }
    struct FxModel *m = &fx->mstore[fx->nmstore++];
    snprintf(m->dir, sizeof m->dir, "%s", dir);
    m->em = *em;
    memset(em, 0, sizeof *em);
}

static void mstore_clear(AppEffects *fx)
{
    for (u32 i = 0; i < fx->nmstore; i++) ult_effmodel_free(&fx->mstore[i].em);
    fx->nmstore = 0;
}

static void ult_model_run(ImportTask *t)   // (a worker, Ultimate's lock held)
{
    UltModelJob *j = (UltModelJob *)t;
    const u64 t0 = SDL_GetTicksNS();
    j->ok = ult_effmodel_load(j->dir, &j->em, j->err, sizeof j->err);
    if (!j->ok) {   // (a folder of joints only, no meshes: the step reads its skeleton and clip later; fetched now, so that read is the cache's)
        u32 fr = 0;
        free(ult_effmodel_joints(j->dir, NULL, 0, &fr));
    }
    j->ms = (f64)(SDL_GetTicksNS() - t0) * 1e-6;
}

static void ult_model_done(ImportTask *t)
{
    UltModelJob *j = (UltModelJob *)t;
    AppEffects *fx = j->fx;
    if (fx->ult && j->gen == fx->ult_gen) {
        if (fx->ult_pending) fx->ult_pending--;
        if (!ult_vfx_model_put(fx->ult, j->dir, j->ok ? &j->em : NULL) && j->ok) ult_effmodel_free(&j->em);
        if (!fx->ult_pending)
            SDL_Log("effects: Ultimate effect models: all loaded on the importer, %.0f ms after the build", (double)(SDL_GetTicksNS() - fx->ult_models_ns) * 1e-6);
    } else if (j->ok) {
        mstore_put(fx, j->dir, &j->em);   // (its adapter is gone: kept for the next one)
    }
    free(j);
}

static void ult_model_drop(ImportTask *t) { free(t); }   // (never for a sticky job but at the importer's end)

// The Ultimate adapter's wanted models (ult_vfx_models_wanted: each once): from the store when an earlier adapter had them, else queued on
// the importer (a full job table: loaded here, as the step would have). Returns how many were wanted; *reused those from the store.
static u32 ult_models_submit(AppEffects *fx, u32 *reused)
{
    char (*dirs)[ULT_VFX_DIR] = malloc(16 * sizeof *dirs);
    u32 n = 0, got_n = 0;
    for (u32 c; dirs && (c = ult_vfx_models_wanted(fx->ult, dirs, 16)) > 0;) {
        for (u32 i = 0; i < c; i++) {
            bool got = false;
            for (u32 k = 0; k < fx->nmstore && !got; k++)
                if (!strcmp(fx->mstore[k].dir, dirs[i])) {
                    got = ult_vfx_model_put(fx->ult, dirs[i], &fx->mstore[k].em);
                    if (!got) ult_effmodel_free(&fx->mstore[k].em);
                    fx->mstore[k] = fx->mstore[--fx->nmstore];
                }
            if (got) {
                got_n++;
                continue;
            }
            UltModelJob *j = calloc(1, sizeof *j);
            if (!j) continue;
            j->fx = fx, j->gen = fx->ult_gen;
            snprintf(j->dir, sizeof j->dir, "%s", dirs[i]);
            j->t.key = 0x55464D4Bull ^ ((u64)fx->ult_gen << 32) ^ ((u64)(n + i + 1) * 0x9E3779B97F4A7C15ull);
            j->t.domain = SM_GAME_ULTIMATE;
            j->t.run = ult_model_run, j->t.done = ult_model_done, j->t.drop = ult_model_drop;
            if (importer_submit(fx->imp, &j->t, IQ_PRIO_NOW, true)) {
                fx->ult_pending++;
            } else {
                sm_lock(SM_GAME_ULTIMATE);
                ult_model_run(&j->t);
                sm_unlock(SM_GAME_ULTIMATE);
                if (!ult_vfx_model_put(fx->ult, j->dir, j->ok ? &j->em : NULL) && j->ok) ult_effmodel_free(&j->em);
                free(j);
            }
        }
        n += c;
    }
    free(dirs);
    if (reused) *reused = got_n;
    return n;
}

// The new Ultimate adapter's models: every folder its packages name, wanted now (ult_vfx_models_defer) and submitted.
static void ult_models_start(AppEffects *fx)
{
    if (!fx->ult || !fx->imp || SDL_getenv("SM_ULTFX_SYNCMODELS")) return;
    ult_vfx_models_defer(fx->ult, true);
    fx->ult_gen++;
    fx->ult_pending = 0;
    fx->ult_models_ns = SDL_GetTicksNS();
    u32 reused = 0;
    const u32 n = ult_models_submit(fx, &reused);
    mstore_clear(fx);   // (the rest belong to no adapter of this match)
    SDL_Log("effects: Ultimate effect models: %u folders, %u from the last adapter, %u queued on the importer", n, reused, fx->ult_pending);
}


static void release_held(u32 *held, s32 game);

static void drop_match(AppEffects *fx)
{
    VfxStats st = vfx_stats(&fx->vfx);
    if (fx->melee) {
        MeleeVfxStats ms = melee_vfx_stats(fx->melee);
        SDL_Log("effects: match: %u effect events (%u cancelled by rollback, %llu confirmed again), %u hit sparks (%u "
                "cancelled), %u model effects and %u generators started, %u unknown ids, %.1f ms importing models",
                ms.spawned, ms.cancelled, (unsigned long long)st.confirmed_again, ms.sparks, ms.sparks_cancelled, ms.effects,
                ms.generators, ms.unknown_ids, (double)ms.load_ms);
        fx->melee = NULL;
    }
    if (fx->ssb64) {
        Ssb64VfxStats ss = ssb64_vfx_stats(fx->ssb64);
        SDL_Log("effects: SSB64: %u effect events (%u cancelled by rollback), %u particle effects and %u model effects "
                "started, %u not played, at most %u particles and %u quads, %.1f ms loading",
                ss.spawned, ss.cancelled, ss.particles, ss.models, ss.unknown, ss.peak_ptcl, ss.peak_quads, (double)ss.load_ms);
        fx->ssb64 = NULL;
    }
    if (fx->brawl) {
        BrawlVfxStats bs = brawl_vfx_stats(fx->brawl);
        SDL_Log("effects: Brawl: %u effect events (%u cancelled by rollback), %u effects started, %u not played, at most %u particles, "
                "%.1f ms loading",
                bs.spawned, bs.cancelled, bs.started, bs.unknown, bs.peak_ptcl, (double)bs.load_ms);
        fx->brawl = NULL;
    }
    if (fx->ult) {
        if (fx->imp) ult_vfx_models_take(fx->ult, mstore_put, fx);   // (the victory screen's adapter takes them again)
        fx->ult_pending = 0;
        fx->ult_gen++;
        UltVfxStats us = ult_vfx_stats(fx->ult);
        SDL_Log("effects: Ultimate: %u effect events (%u cancelled by rollback), %u effects started, %u not played, %.1f ms loading", us.spawned,
                us.cancelled, us.started, us.unknown, (double)us.load_ms);
        fx->ult = NULL;
    }
    if (fx->sm4sh) {
        Sm4shVfxStats ss = sm4sh_vfx_stats(fx->sm4sh);
        SDL_Log("effects: Smash 4: %u effect requests (%u cancelled by rollback), %u started, %u models not drawn, %u without a set, at most %u particles; the stage's %u ambient sets drew at most %u emitters at once",
                ss.requests, ss.cancelled, ss.started, ss.model_only, ss.no_set + ss.unknown_bank, ss.peak_particles, ss.stage_sets, ss.stage_drawing_peak);
        fx->sm4sh = NULL;
    }
    if (fx->house) {
        VfxHouseStats hs = vfx_house_stats(fx->house);
        SDL_Log("effects: house effects: %u hit sparks, %u shield hits, %u clanks, %u dust, %u KO blasts, %u particles, %u "
                "cancelled by rollback",
                hs.sparks, hs.shield_hits, hs.clanks, hs.dust, hs.kos, hs.particles, hs.cancelled);
        fx->house = NULL;
    }
    fx->spawned += st.spawned;
    fx->cancelled += st.cancelled;
    fx->confirmed_again += st.confirmed_again;
    vfx_clear(&fx->vfx);
    if (fx->chaos) mlgchaos_reset(fx->chaos);   // (its ring is keyed by the World's tick: a new match starts it empty)
    fx->have_match = false;
    fx->deferred = 0;
    release_held(&fx->held, -1);
}

void app_effects_destroy(AppEffects *fx)
{
    if (!fx) return;
    if (fx->session && fx->session->present[FSESSION_PRESENT_VISUAL].user == fx)
        memset(&fx->session->present[FSESSION_PRESENT_VISUAL], 0, sizeof fx->session->present[0]);
    drop_match(fx);
    SDL_Log("effects: %llu effect events (%llu cancelled by rollback, %llu confirmed again by a resimulation)",
            (unsigned long long)fx->spawned, (unsigned long long)fx->cancelled, (unsigned long long)fx->confirmed_again);
    mstore_clear(fx);
    free(fx->mstore);
    vfx_free(&fx->vfx);
    vfx_dump_free(fx->dump);
    free(fx->chaos);
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) vfx_gpu_shutdown();
    else
#endif
        vfx_gl_shutdown();
    free(fx);
}

static void hk_gone(void *u, FSession *s);

static void attach(AppEffects *fx, FSession *s)
{
    FSessionPresent *mine = s ? &s->present[FSESSION_PRESENT_VISUAL] : NULL;
    if (fx->session == s && s && mine->user == fx) return;
    if (fx->session && fx->session != s && fx->session->present[FSESSION_PRESENT_VISUAL].user == fx)
        memset(&fx->session->present[FSESSION_PRESENT_VISUAL], 0, sizeof fx->session->present[0]);
    if (fx->session != s) drop_match(fx);
    fx->session = s;
    if (s) {
        *mine = (FSessionPresent){ fx, hk_step_begin, hk_event, hk_step_end, hk_loaded, hk_gone };
        vfx_bind_world(&fx->vfx, &s->sim.world);
    }
}

// The session is being freed: unhook from it and drop its match while it's still whole (fsession_free).
static void hk_gone(void *u, FSession *s)
{
    AppEffects *fx = u;
    if (fx && fx->session == s) attach(fx, NULL);
}

// A hitbox element as each game stores it (Hitbox.element) -> the house's (claims ssb64.vfx.elements,
// brawl.vfx.elements, sm4sh.vfx.elements, ult.vfx.elements).
static u8 house_element(GameId g, u32 n)
{
    switch (g) {
    case SM_GAME_SSB64:   // nGMHitElement*: normal, fire, electric, slash, coin, freezing, sleep
        return n == 1 ? VFXH_EL_FIRE : n == 2 ? VFXH_EL_ELEC : n == 3 ? VFXH_EL_SLASH : n == 4 ? VFXH_EL_COIN : n == 5 ? VFXH_EL_ICE : VFXH_EL_NORMAL;
    case SM_GAME_BRAWL:
    case SM_GAME_SM4SH:   // the hitbox effects: 2 slash, 3 electric, 4 freezing, 5 flame, 6 coin, 0x11 water, 0x12 darkness, 0x14 aura
        switch (n) {
        case 2: return VFXH_EL_SLASH;
        case 3: return VFXH_EL_ELEC;
        case 4: return VFXH_EL_ICE;
        case 5: return VFXH_EL_FIRE;
        case 6: return VFXH_EL_COIN;
        case 0x11: return VFXH_EL_WATER;
        case 0x12: return VFXH_EL_DARK;
        case 0x14: return VFXH_EL_AURA;
        default: return VFXH_EL_NORMAL;
        }
    case SM_GAME_ULTIMATE:   // COLLISION_SOUND_ATTR_*: 3 cutup, 7 elec, 8 / 0x2D fire, 0xB bomb, 0x10 magic, 0x23 freeze
        return n == 3 ? VFXH_EL_SLASH : n == 7 ? VFXH_EL_ELEC : (n == 8 || n == 0x2D || n == 0xB) ? VFXH_EL_FIRE : n == 0x10 ? VFXH_EL_AURA
             : n == 0x23 ? VFXH_EL_ICE : VFXH_EL_NORMAL;
    default: return VFXH_EL_NORMAL;
    }
}

// Every fighter the match's players may play (game, kind): each slot's pick, then its rotation's others (a Half n Half pair's second
// fighter, a to-the-beat rotation's). The adapters load the banks of all of them: a split's second body of another game had none
// (Ultimate Roy beside Melee Link played no effects, the playtest of 2026-12-23), as audio.c's game_setup already counted them.
typedef struct Pick { s32 game, kind, port; } Pick;
#define MAX_PICKS (SESSION_MAX_PLAYERS * MATCH_ROT_MAX)
static s32 match_picks(const MatchDesc *d, Pick *out)
{
    s32 n = 0;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) {
        if (!d->slot[p].active) continue;
        out[n++] = (Pick){ d->slot[p].game, d->slot[p].kind, p };
        for (s32 k = 1; k < d->rot[p].n && k < MATCH_ROT_MAX; k++) {
            if (d->rot[p].game[k] >= MGAME_COUNT) continue;
            bool dup = false;   // (one fighter twice: its banks once)
            for (s32 q = 0; q < n; q++) dup |= out[q].game == d->rot[p].game[k] && out[q].kind == d->rot[p].kind[k];
            if (!dup) out[n++] = (Pick){ d->rot[p].game[k], d->rot[p].kind[k], p };
        }
    }
    return n;
}

// The house effects for the match's fighters of the games without an effect adapter of their own (all but
// Melee): hit sparks, shield hits, dust, KO blasts, shield bubbles (engine/fx/vfx_house.h).
static void build_house(AppEffects *fx, const MatchDesc *d)
{
    static const s32 kSmGame[MGAME_COUNT] = { SM_GAME_SSB64, SM_GAME_MELEE, SM_GAME_BRAWL, SM_GAME_SM4SH, SM_GAME_ULTIMATE };
    VfxHouseSetup hs;
    memset(&hs, 0, sizeof hs);
    Pick pk[MAX_PICKS];
    const s32 npk = match_picks(d, pk);
    for (s32 i = 0; i < npk; i++) {
        if (pk[i].game < 0 || pk[i].game >= MGAME_COUNT) continue;
        s32 g = kSmGame[pk[i].game];
        if (g == SM_GAME_SSB64 || g == SM_GAME_BRAWL || g == SM_GAME_SM4SH || g == SM_GAME_ULTIMATE) hs.games |= 1u << g;
    }
    if (!hs.games) return;
    hs.element = house_element;
    // SSB64's own adapter plays all of the house's kinds for its fighters when it's there (made first)
    if (fx->ssb64) hs.own[SM_GAME_SSB64] = ssb64_vfx_house_covered();
    // Brawl's adapter plays a hit's victim-side effects itself (brawl_hitfx.h: the spark by element, body effect, shake) in place of the house spark
    if (fx->brawl) hs.own[SM_GAME_BRAWL] |= VFXH_OWN(VFXH_EV_HIT);
    // ... and the shield's bubble is the game's own effect (ef_common 20, started by the guard statuses' scripts): Yoshi's has none (his egg is the shield), so the house's
    // stand-in bubble must not stand in for it (the playtest of 2026-10-22; claim brawl.yoshi.egg-darken)
    if (fx->brawl) hs.own[SM_GAME_BRAWL] |= VFXH_OWN_BUBBLE;
    static const f32 kPort[8][3] = {
        { 1.0F, 0.3F, 0.25F }, { 0.3F, 0.55F, 1.0F }, { 1.0F, 0.85F, 0.25F }, { 0.35F, 0.95F, 0.4F },
        { 1.0F, 0.55F, 0.16F }, { 0.16F, 0.78F, 1.0F }, { 1.0F, 0.47F, 0.78F }, { 0.63F, 0.31F, 1.0F },   // P5..P8: orange, cyan, pink, purple
    };
    memcpy(hs.port_rgb, kPort, sizeof hs.port_rgb);
    // Ultimate's adapter plays the effects the house derives for its fighters (hit sparks, dust, ...) from the game's own packages
    if (fx->ult) ult_vfx_house_setup(&hs);
    // Smash 4's adapter plays the hit sparks, shield hits and KO blasts from the game's banks; its fighters' scripts ask for their own dust
    if (fx->sm4sh) sm4sh_vfx_house_setup(&hs);
    fx->house = vfx_house_create(&hs, &fx->gpu);
    VfxGame g = vfx_house_game(fx->house);
    vfx_set_game(&fx->vfx, VFX_HOUSE_GAME, &g);
}

// Whether the match's own stage effects are left out (a weird theme's silhouette stage, theme.toml [stage_mod] silhouette: the stage is only a
// shape over the theme's background, and its own ambient effects, Final Destination's specks and swirls, would draw over that background). Asked when
// a match's adapters are built; only the stage's effects: the fighters', items' and hits' are never touched. Presentation only.
static bool (*s_stage_hidden)(const FSession *s);
void app_effects_set_stage_hidden_fn(bool (*fn)(const FSession *s)) { s_stage_hidden = fn; }
static bool s_hide_stage_fx;   // this build's answer (build_step asks once)

// SSB64's own effects for the match's SSB64 fighters (ssb64_vfx.h): the ROM's particle banks and effect files.
static void build_ssb64(AppEffects *fx, const MatchDesc *d, const SessionContent *c)
{
    Ssb64VfxSetup st;
    memset(&st, 0, sizeof st);
    for (s32 i = 0; i < 8; i++) st.fighter_kinds[i] = -1;
    st.gkind = -1;
    Pick pk[MAX_PICKS];
    const s32 npk = match_picks(d, pk);
    for (s32 i = 0; i < npk && st.nfighters < 8; i++)
        if (pk[i].game == MGAME_SSB64) st.fighter_kinds[st.nfighters++] = pk[i].kind;
    if (!st.nfighters || !fx->gl_ok || !ssb64_rom_source()) return;
    if (d->stage_game == MGAME_SSB64 && c && d->stage >= 0 && d->stage < c->nstages) st.gkind = s_hide_stage_fx ? -1 : c->stages[d->stage].gkind;
    u64 t0 = SDL_GetTicksNS();
    Ssb64Vfx *m = ssb64_vfx_create(&st, &fx->gpu);
    if (m) {
        VfxGame g = ssb64_vfx_game(m);
        vfx_set_game(&fx->vfx, SM_GAME_SSB64, &g);
        fx->ssb64 = m;
    }
    SDL_Log("effects: SSB64 effects for %d fighters: %s (%.1f ms)", (int)st.nfighters, m ? "ready" : "unavailable (the house effects)",
            (double)(SDL_GetTicksNS() - t0) * 1e-6);
    loadtrace_mark("effects SSB64");
}

// Brawl's own effects for the match's Brawl fighters (brawl_vfx.h): the fighters' ef_<name>.pac and ef_common.pac; built too, with no
// fighter, when the match holds Brawl's Subspace enemies (an enemy is a Brawl entity: its effects come from Brawl's banks whatever the
// fighters' and the stage's games; the player's report of 2026-12-20, an Ultimate fighter fought them with no effects drawn).
static void build_brawl(AppEffects *fx, const MatchDesc *d, bool enemies)
{
    BrawlVfxSetup st;
    memset(&st, 0, sizeof st);
    Pick pk[MAX_PICKS];
    const s32 npk = match_picks(d, pk);
    for (s32 i = 0; i < npk && st.nfighters < 8; i++)
        if (pk[i].game == MGAME_BRAWL && pk[i].kind >= 0) st.fighter_kinds[st.nfighters++] = pk[i].kind;
    if ((!st.nfighters && !enemies) || !fx->gl_ok || SDL_getenv("SM_BRAWLFX_OFF")) return;
    u64 t0 = SDL_GetTicksNS();
    BrawlVfx *m = brawl_vfx_create(&st, &fx->gpu);
    if (m) {
        VfxGame g = brawl_vfx_game(m);
        vfx_set_game(&fx->vfx, SM_GAME_BRAWL, &g);
        fx->brawl = m;
    }
    SDL_Log("effects: Brawl effects for %d fighters%s: %s (%.1f ms)", (int)st.nfighters, enemies ? " and the enemies" : "", m ? "ready" : "unavailable", (double)(SDL_GetTicksNS() - t0) * 1e-6);
    loadtrace_mark("effects Brawl");
}

// Ultimate's own effects for the match's Ultimate fighters (ult_vfx.h): ef_common.eff and the fighters' ef_<name>.eff.
static void build_ultimate(AppEffects *fx, const MatchDesc *d, const SessionContent *c)
{
    UltVfxSetup st;
    memset(&st, 0, sizeof st);
    Pick pk[MAX_PICKS];
    const s32 npk = match_picks(d, pk);
    for (s32 i = 0; i < npk && st.nfighters < 8; i++)
        if (pk[i].game == MGAME_ULTIMATE && pk[i].kind >= 0 && pk[i].kind < ULT_NKINDS) st.fighters[st.nfighters++] = kUltKindNames[pk[i].kind];
    // a player's other forms (the Trainer's other two Pokemon, Pyra / Mythra: ult_bodies) play their own packages once they take over: a match started as Squirtle
    // asked Ivysaur's up smash and Bullet Seed effects of a package never loaded (ef_pfushigisou: "not found, package -1"; playtest 2026-12-19, 152831 notes 2 and 3)
    for (s32 i = 0; i < npk; i++) {
        if (pk[i].game != MGAME_ULTIMATE || pk[i].kind < 0 || pk[i].kind >= ULT_NKINDS) continue;
        SmBodySpec b[4];
        const u32 nb = ult_bodies(pk[i].kind, b, 4);
        for (u32 k = 0; k < nb && st.nfighters < 8; k++) {
            if (b[k].role != SM_BODY_FORM || b[k].kind < 0 || b[k].kind >= ULT_NKINDS) continue;
            bool have = false;
            for (u32 q = 0; q < st.nfighters; q++) have |= !strcmp(st.fighters[q], kUltKindNames[b[k].kind]);
            if (!have) st.fighters[st.nfighters++] = kUltKindNames[b[k].kind];
        }
    }
    for (s32 p = 0; p < SESSION_MAX_PLAYERS && p < 8; p++) st.port_costume[p] = d->slot[p].active ? d->slot[p].costume : 0;
    if (!s_hide_stage_fx && d->stage_game == MGAME_ULTIMATE && c && d->stage >= 0 && d->stage < c->nstages) st.stage = match_ult_stage(c->stages[d->stage].gkind);
    if (!st.nfighters || !fx->gl_ok || SDL_getenv("SM_ULTFX_OFF")) return;
    u64 t0 = SDL_GetTicksNS();
    UltVfx *m = ult_vfx_create(&st, &fx->gpu);
    if (m) {
        VfxGame g = ult_vfx_game(m);
        vfx_set_game(&fx->vfx, SM_GAME_ULTIMATE, &g);
        fx->ult = m;
        ult_models_start(fx);
        // $SM_ULTFX_LIFE=FILE (dev): the adapter's per-command log of the live match, as ultimatesim --fx-out writes it (starts, kills, flashes)
        static FILE *life;
        if (!life && SDL_getenv("SM_ULTFX_LIFE")) life = fopen(SDL_getenv("SM_ULTFX_LIFE"), "w");
        if (life) ult_vfx_set_life_log(m, life);
    }
    SDL_Log("effects: Ultimate effects for %d fighters: %s (%.1f ms)", (int)st.nfighters, m ? "ready" : "unavailable (the house effects)",
            (double)(SDL_GetTicksNS() - t0) * 1e-6);
    loadtrace_mark("effects Ultimate");
}

// Smash 4's own effects for the match's Smash 4 fighters (sm4sh_vfx.h): effect/common's bank and the fighters' own, read on first use.
static void build_sm4sh(AppEffects *fx, const MatchDesc *d, const SessionContent *c)
{
    // (a Smash 4 stage's own effect bank plays whoever fights on it: its ambient sets, sm4sh_vfx.h)
    Sm4shVfxSetup st;
    memset(&st, 0, sizeof st);
    if (!s_hide_stage_fx && d->stage_game == MGAME_SM4SH && c && d->stage >= 0 && d->stage < c->nstages && !SDL_getenv("SM_S4FX_NOSTAGE"))
        st.stage = match_sm4sh_stage(c->stages[d->stage].gkind);
    bool any = st.stage != NULL;
    Pick pk[MAX_PICKS];
    const s32 npk = match_picks(d, pk);
    for (s32 i = 0; i < npk; i++) any |= pk[i].game == MGAME_SM4SH;
    if (!any || !fx->gl_ok || SDL_getenv("SM_S4FX_OFF")) return;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS && p < 32; p++)
        if (mslot_cpu(&d->slot[p])) st.cpu_ports |= 1u << p;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS && p < 8; p++) st.port_costume[p] = d->slot[p].active ? d->slot[p].costume : 0;
    Sm4shVfx *m = sm4sh_vfx_create(&st, &fx->gpu);
    if (m) {
        VfxGame g = sm4sh_vfx_game(m);
        vfx_set_game(&fx->vfx, SM_GAME_SM4SH, &g);
        fx->sm4sh = m;
        u32 cpu = 0;
        for (s32 p = 0; p < SESSION_MAX_PLAYERS && p < 32; p++) cpu |= mslot_cpu(&d->slot[p]) ? 1u << p : 0u;
        sm4sh_vfx_set_players(m, cpu);   // (the shield bubble's tint: a human's port colour, a CPU's none)
        if (SDL_getenv("SM_S4FX_LOG")) sm4sh_vfx_set_log(m, stderr);   // research: every request, one JSON line each
    }
    SDL_Log("effects: Smash 4 effects: %s", m ? "ready" : "unavailable (the house effects)");
    loadtrace_mark("effects Smash 4");
}

// A game's adapter is built once its game's importer lock is free (sm_lock.h): an importer job (the match's assets, its
// stage's model) may hold it for a few hundred ms at LOADING's start, and the main thread used to wait for it there
// (docs/PLAYTEST.md "Our app's load": SSB64's effects waited 150 ms for the MatchAssets job). Past DEFER_BLOCK_NS the rest are
// built once the game's importer jobs are held back (importer_hold_domain) and the one running lets go, so a busy importer can't keep a match's effects out (it was 0.4 s: a PC importing
// Ultimate's fighters from a USB drive then held its main thread 18 s here, each of the lock's jobs ~5 s; while LOADING
// waits the frames go on, so the room keeps hearing it; audio.c has the same bound). The house effects come once
// the game adapters are there (they ask which exist). main.c's match_ready waits until none is deferred, so the same
// adapters are there at the match's first tick as before.
enum {
    DEFER_SSB64 = 1u << SM_GAME_SSB64,
    DEFER_MELEE = 1u << SM_GAME_MELEE,
    DEFER_BRAWL = 1u << SM_GAME_BRAWL,
    DEFER_ULT = 1u << SM_GAME_ULTIMATE,
    DEFER_SM4SH = 1u << SM_GAME_SM4SH,
    DEFER_HOUSE = 1u << 30,
};
#define DEFER_BLOCK_NS 30000000000ull

static void build_melee(AppEffects *fx, const MatchDesc *d, const SessionContent *c);

// The games this side held back (importer_hold_domain) let go: `game`'s, or all of them (game < 0).
static void release_held(u32 *held, s32 game)
{
    for (s32 g = 0; g < 32; g++)
        if (((*held >> g) & 1u) && (game < 0 || g == game)) *held &= ~(1u << g), importer_hold_domain(g, false);
}

// Whether the deferred adapter `bit` is built now: its game's lock taken (held for the build, so an importer job waits for this
// short build rather than this thread for the job; the caller unlocks). Once late, the game's next importer jobs are held back
// (importer_hold_domain) until the lock is free for it; the main thread never blocks on it.
static bool take(AppEffects *fx, u32 bit, s32 game, bool late)
{
    if (!(fx->deferred & bit)) return false;
    if (late && !(fx->held & (1u << game))) fx->held |= 1u << game, importer_hold_domain(game, true);
    if (!sm_trylock(game)) return false;
    release_held(&fx->held, game);
    fx->deferred &= ~bit;
    return true;
}

static void build_step(AppEffects *fx, const FSession *s)
{
    const MatchDesc *d = &fx->match;
    const SessionContent *c = s->content;
    const bool late = SDL_GetTicksNS() - fx->defer_since_ns > DEFER_BLOCK_NS;
    s_hide_stage_fx = s_stage_hidden && s_stage_hidden(s);
    if (take(fx, DEFER_SSB64, SM_GAME_SSB64, late)) build_ssb64(fx, d, c), sm_unlock(SM_GAME_SSB64);
    if (take(fx, DEFER_BRAWL, SM_GAME_BRAWL, late)) build_brawl(fx, d, fsession_has_enemies(s, d)), sm_unlock(SM_GAME_BRAWL);
    if (take(fx, DEFER_ULT, SM_GAME_ULTIMATE, late)) build_ultimate(fx, d, c), sm_unlock(SM_GAME_ULTIMATE);
    if (take(fx, DEFER_SM4SH, SM_GAME_SM4SH, late)) build_sm4sh(fx, d, c), sm_unlock(SM_GAME_SM4SH);
    if ((fx->deferred & DEFER_HOUSE) && !(fx->deferred & (DEFER_SSB64 | DEFER_BRAWL | DEFER_ULT | DEFER_SM4SH))) {
        fx->deferred &= ~(u32)DEFER_HOUSE;
        build_house(fx, d);
    }
    if (take(fx, DEFER_MELEE, SM_GAME_MELEE, late)) build_melee(fx, d, c), sm_unlock(SM_GAME_MELEE);
    if (!fx->deferred) loadtrace_mark("effects ready");
}

bool app_effects_match_ready(const AppEffects *fx)
{
    if (!fx) return true;
    if (fx->deferred) return false;
    // (the match's first frames have the models it had before: the step loaded them then)
    return !fx->ult_pending || SDL_GetTicksNS() - fx->ult_models_ns > ULT_MODELS_WAIT_NS;
}

void app_effects_set_importer(AppEffects *fx, Importer *imp)
{
    if (fx) fx->imp = imp;
}

// The adapters for the match about to start (LOADING) or running: Melee's when the match has its stage
// or a Melee fighter (a mixed match, research/crossgame.md §6.5: events route by SimEvent.game, so each
// fighter's effects come from its own game's adapter), the house effects for the other games' fighters.
static void build_match(AppEffects *fx, const FSession *s)
{
    fx->match = s->st.desc;
    fx->have_match = true;
    fx->deferred = 0;
    release_held(&fx->held, -1);
    if (!fx->gl_ok) return;   // (no effects pass on this backend: the gpu backend's VFX port is phase 3; its init sets gl_ok)
    // (only the games the match has: another game's busy lock is nothing to wait for)
    const MatchDesc *d = &fx->match;
    fx->deferred = DEFER_HOUSE | (d->stage_game == MGAME_MELEE ? DEFER_MELEE : 0) | (d->stage_game == MGAME_SM4SH ? DEFER_SM4SH : 0);
    Pick pk[MAX_PICKS];
    const s32 npk = match_picks(d, pk);
    for (s32 i = 0; i < npk; i++) {
        switch (pk[i].game) {
        case MGAME_SSB64: fx->deferred |= DEFER_SSB64; break;
        case MGAME_MELEE: fx->deferred |= DEFER_MELEE; break;
        case MGAME_BRAWL: fx->deferred |= DEFER_BRAWL; break;
        case MGAME_ULTIMATE: fx->deferred |= DEFER_ULT; break;
        case MGAME_SM4SH: fx->deferred |= DEFER_SM4SH; break;
        default: break;
        }
    }
    if (fsession_has_enemies(s, d)) fx->deferred |= DEFER_BRAWL;   // (Brawl's enemies: build_brawl)
    fx->defer_since_ns = SDL_GetTicksNS();
    build_step(fx, s);
}

static void build_melee(AppEffects *fx, const MatchDesc *d, const SessionContent *c)
{
    bool melee = d->stage_game == MGAME_MELEE;
    Pick pk[MAX_PICKS];
    const s32 npk = match_picks(d, pk);
    for (s32 i = 0; i < npk; i++) melee |= pk[i].game == MGAME_MELEE;
    if (!c || !fx->gl_ok || !melee || !melee_is_open()) return;
    MeleeVfxSetup st;
    memset(&st, 0, sizeof st);
    for (s32 i = 0; i < 8; i++) st.fighter_kinds[i] = -1;
    if (!s_hide_stage_fx && d->stage_game == MGAME_MELEE && d->stage >= 0 && d->stage < c->nstages) st.stage = match_melee_stage(c->stages[d->stage].gkind);
    for (s32 i = 0; i < npk && st.nfighters < 8; i++)
        if (pk[i].game == MGAME_MELEE) st.fighter_kinds[st.nfighters++] = pk[i].kind;
    // the players' other bodies (Nana, Zelda/Sheik) bring their banks too
    for (s32 i = 0, n = st.nfighters; i < n && st.nfighters < 8; i++) {
        if (st.fighter_kinds[i] == 10) st.fighter_kinds[st.nfighters++] = 11;
        else if (st.fighter_kinds[i] == 19) st.fighter_kinds[st.nfighters++] = 7;
        else if (st.fighter_kinds[i] == 7) st.fighter_kinds[st.nfighters++] = 19;
    }
    u64 t0 = SDL_GetTicksNS();
    MeleeVfx *m = melee_vfx_create(&st, &fx->gpu);
    if (m) {
        VfxGame g = melee_vfx_game(m);
        vfx_set_game(&fx->vfx, SM_GAME_MELEE, &g);
        fx->melee = m;
    }
    SDL_Log("effects: Melee effects for %s with %d fighters: %s (%.1f ms)", st.stage ? st.stage : "?", (int)st.nfighters,
            m ? "ready" : "unavailable", (double)(SDL_GetTicksNS() - t0) * 1e-6);
    loadtrace_mark("effects Melee");
}

void app_effects_tick(AppEffects *fx, FSession *s, u64 final_tick)
{
    if (!fx) return;
    attach(fx, s);
    // The adapters live through the results' LIVE winner (reslive.h): the match's World goes on there, the winner's effects and articles show in its box
    const bool live = s && s->st.phase == SESSION_RESULTS && s->sim.world.rules.results;
    bool in_match = s && (s->st.phase == SESSION_LOADING || s->st.phase == SESSION_MATCH || live);
    const u32 key = s && s->st.phase == SESSION_RESULTS && s->st.dh.on ? 1u : 0u;   // (the scene's World: not the match's: only the results' phase counts, else a LOADING to MATCH step would rebuild the adapters)
    if (in_match && (!fx->have_match || memcmp(&fx->match, &s->st.desc, sizeof fx->match) || fx->match_key != key)) {
        drop_match(fx);
        build_match(fx, s);
        fx->match_key = key;
    } else if (!in_match && fx->have_match) {
        drop_match(fx);
        mstore_clear(fx);
    } else if (in_match && fx->deferred) {
        build_step(fx, s);
    }
    if (fx->ult && fx->imp && fx->ult_gen) (void)ult_models_submit(fx, NULL);   // (a folder first wanted after the build: queued too)
    const World *w = s && (s->st.phase == SESSION_MATCH || live) ? &s->sim.world : NULL;
    // (the day end's slow motion, vtrans.h VTE_DAY: the effects' clock goes on with the sim's steps, not the session's ticks, so they slow with it)
    const u32 lag = s && s->st.phase == SESSION_MATCH && s->st.timer ? vtrans_end_lag(s->st.end_kind, s->st.end_full, s->st.timer) : 0u;
    vfx_frame(&fx->vfx, s ? s->st.tick - lag : 0, final_tick, w);
}

// The match camera as models.c frames it (match_view / game_view), as a VfxView.
static void view_for(VfxView *out, const CameraPersp *persp, Vec2 cc, Vec2 ch, f32 us, u32 w, u32 h)
{
    f32 view[16], proj[16];
    if (persp) {
        f32 vp[16], aspect = h ? (f32)w / (f32)h : CAMERA_ASPECT;
        camera_persp_matrices(persp, aspect, 1.0F, view, proj, vp);
    } else {
        const f32 fovy = 30.0F;
        if (us <= 0.0F) us = 1.0F;
        Vec2 cg = { cc.x / us, cc.y / us };
        f32 hy = ch.y / us, hx = ch.x / us;
        f32 dist = hy / tanf(fovy * 0.5F * 3.14159265F / 180.0F);
        mesh_mat_perspective(proj, fovy, hx / hy, dist * 0.05F, dist + 40000.0F);
        mesh_mat_lookat(view, (Vec3){ cg.x, cg.y, dist }, (Vec3){ cg.x, cg.y, 0.0F }, (Vec3){ 0, 1, 0 });
    }
    vfx_view_from_gl(out, view, proj, w, h);
}

bool app_effects_probe(AppEffects *fx, FSession *s, AppEffectsProbe *out)
{
    memset(out, 0, sizeof *out);
    if (!fx || !s || s->st.phase != SESSION_MATCH || !fx->have_match) return false;
    VfxView v;
    view_for(&v, NULL, (Vec2){ 0.0F, 40.0F }, (Vec2){ 160.0F, 90.0F }, 1.0F, 1280, 720);
    const VfxDrawList *dl = vfx_draw(&fx->vfx, &s->sim.world, &v);
    u64 h = 1469598103934665603ull;
    const u8 *b = (const u8 *)dl->v;
    for (size_t i = 0; i < (size_t)dl->nv * sizeof *dl->v; i++) h = (h ^ b[i]) * 1099511628211ull;
    for (u32 i = 0; i < dl->nop; i++) h = (h ^ (u64)dl->op[i].kind) * 1099511628211ull;
    for (size_t i = 0; i < (size_t)dl->npal * sizeof *dl->pal; i++) h = (h ^ ((const u8 *)dl->pal)[i]) * 1099511628211ull;
    const VfxStats st = vfx_stats(&fx->vfx);
    out->hash = h, out->nv = dl->nv, out->nop = dl->nop, out->live = st.live, out->steps = st.steps, out->held = fx->vfx.held;
    return true;
}

void app_effects_draw(AppEffects *fx, FSession *s, u64 final_tick, const f32 *scene_view, const f32 *scene_proj,
                      const CameraPersp *persp, Vec2 cam_center, Vec2 cam_half, f32 unit_scale, u32 fb_w, u32 fb_h,
                      const struct MeshView *const *fighter_lights)
{
    if (!fx) return;
    u64 t0 = SDL_GetTicksNS();
    app_effects_tick(fx, s, final_tick);
    if (!s || s->st.phase != SESSION_MATCH || !fx->gl_ok) return;
    VfxView v;
    if (scene_view && scene_proj) vfx_view_from_gl(&v, scene_view, scene_proj, fb_w, fb_h);
    else view_for(&v, persp, cam_center, cam_half, unit_scale, fb_w, fb_h);
    // Melee's model effects centred on a fighter (the shine's hexagon, the shield bubble) show in front
    // of its body in the game: about half a fighter's depth toward the camera (Melee units)
    v.model_zbias = 6.0F;
#ifdef SM_GPU
    fx->vfx.dl.tagging = drawlog_armed();   // ($SM_DRAWLOG: the adapters name what they draw)
#endif
    const VfxDrawList *dl = vfx_draw(&fx->vfx, &s->sim.world, &v);
    u64 tg = SDL_GetTicksNS();
    if (fx->dump && fx->dump_left && dl->nop && fx->dump_frame++ % fx->dump_every == 0) {
        char path[1024];
        SDL_snprintf(path, sizeof path, "%s/f%05u.vfxd", fx->dump_dir, fx->dump_frame);
        if (vfx_dump_write(fx->dump, path, dl, &v)) fx->dump_left--;
    }
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) vfx_gpu_draw(dl, &v, fighter_lights);
    else
#endif
    {
        vfx_gl_target_float(postfx_hdr_active());
        vfx_gl_draw(dl, &v, fighter_lights);
    }
    // SM_PERF=1: the effects' worst time a frame each second: stepping and the draw list (CPU), and
    // the GL calls (which can wait on the driver)
    if (fx->perf) {
        u64 t1 = SDL_GetTicksNS();
        if (tg - t0 > fx->perf_worst_ns) fx->perf_worst_ns = tg - t0;
        if (t1 - tg > fx->perf_gl_worst_ns) fx->perf_gl_worst_ns = t1 - tg;
        if (dl->quads > fx->perf_quads) fx->perf_quads = dl->quads;
        VfxStats st = vfx_stats(&fx->vfx);
        if (st.live > fx->perf_live) fx->perf_live = st.live;
        if (t1 - fx->perf_sec_ns >= 1000000000ull) {
            SDL_Log("perf: effects worst %.2f ms a frame (step and draw list), %.2f ms (GL calls); most %u quads, %u live "
                    "particles/generators/models",
                    (double)fx->perf_worst_ns * 1e-6, (double)fx->perf_gl_worst_ns * 1e-6, fx->perf_quads, fx->perf_live);
            fx->perf_worst_ns = fx->perf_gl_worst_ns = 0, fx->perf_quads = fx->perf_live = 0;
            fx->perf_sec_ns = t1;
        }
    }
}

// The effects of the results' live winner into the winner's box (models.c res_actor_scene calls it with its viewport and scissor in place, the models
// already drawn): `view` / `proj` the box camera in the live World's units (the eye space the models use), `w` x `h` the box's pixels. The same
// adapters, the same events and the same display clock as the match; nothing outside the box is touched (the effects pass takes the models' cut).
void app_effects_draw_box(AppEffects *fx, FSession *s, u64 final_tick, const f32 view[16], const f32 proj[16], u32 w, u32 h)
{
    if (!fx || !s || !fx->gl_ok || s->st.phase != SESSION_RESULTS || !s->sim.world.rules.results) return;
    app_effects_tick(fx, s, final_tick);
    if (!fx->have_match) return;
    const u64 t0 = SDL_GetTicksNS();
    VfxView v;
    vfx_view_from_gl(&v, view, proj, w, h);
    v.model_zbias = 6.0F;
    const VfxDrawList *dl = vfx_draw(&fx->vfx, &s->sim.world, &v);
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) vfx_gpu_draw(dl, &v, NULL);
    else
#endif
        vfx_gl_draw(dl, &v, NULL);
    if (fx->perf) {   // SM_PERF=1: the box's effects pass, the worst CPU time a frame each second (draw list and the pass's calls)
        static u64 worst, sec;
        static u32 quads;
        const u64 t1 = SDL_GetTicksNS();
        if (t1 - t0 > worst) worst = t1 - t0;
        if (dl->quads > quads) quads = dl->quads;
        if (t1 - sec >= 1000000000ull) {
            SDL_Log("perf: results box effects worst %.2f ms a frame (CPU: draw list and the pass), most %u quads", (double)worst * 1e-6, quads);
            worst = 0, quads = 0, sec = t1;
        }
    }
}

bool app_effects_camera_shake(AppEffects *fx, const FSession *s, f32 dist_ref, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    if (!fx || !fx->have_match || !s || s->st.phase != SESSION_MATCH || !s->sim.assets) return false;
    GameId g = s->sim.assets->stage_game;   // (the stage's game's camera: its quakes shake it)
    return vfx_camera_shake(&fx->vfx, g, &s->sim.world, dist_ref, out);
}

bool app_effects_camera_motion(AppEffects *fx, const FSession *s, f32 eye[3], f32 at[3], f32 *fovy_deg)
{
    if (!fx || !fx->have_match || !s || s->st.phase != SESSION_MATCH || !s->sim.assets) return false;
    GameId g = s->sim.assets->stage_game;   // (the stage's game's units: a camera of another game's fighter on it is not drawn)
    return vfx_camera_motion(&fx->vfx, g, &s->sim.world, eye, at, fovy_deg);
}

bool app_effects_camera_quake(AppEffects *fx, const FSession *s, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    if (!fx || !fx->have_match || !s || s->st.phase != SESSION_MATCH || !s->sim.assets) return false;
    return vfx_camera_quake(&fx->vfx, s->sim.assets->stage_game, &s->sim.world, out);
}

u32 app_effects_skeleton_id(void *user, const World *w, s32 entity)
{
    AppEffects *fx = user;
    return fx && fx->have_match && fx->ssb64 ? ssb64_vfx_skeleton_id(fx->ssb64, w, entity) : 0;
}

bool app_effects_body_shake(void *user, const World *w, s32 entity, f32 out[3])
{
    AppEffects *fx = user;
    if (!fx || !fx->have_match) return false;
    return vfx_body_shake(&fx->vfx, w, entity, out);
}

bool app_effects_overlay(void *user, const World *w, s32 entity, struct MeshOverlay *out)
{
    AppEffects *fx = user;
    VfxOverlay o;
    if (!fx || !fx->have_match) return false;
    // a theme's rainbow on a hit fighter (mlgchaos.h), over whatever colour its game lays on it
    out->hue[0] = out->hue[1] = 0.0F;
    const bool hue = fx->chaos && w == fx->vfx.world && mlgchaos_hue(fx->chaos, w, entity, fx->chaos_alpha, out->hue);
    if (!vfx_overlay(&fx->vfx, w, entity, &o)) {
        if (!hue) return false;
        memset(out->col, 0, sizeof out->col), memset(out->add, 0, sizeof out->add), memset(out->mul, 0, sizeof out->mul);   // (the hue alone)
        out->dir = (Vec3){ 0, 0, 0 }, out->linear = 0.0F;
        return true;
    }
    memcpy(out->col, o.col, sizeof out->col);
    memcpy(out->add, o.add, sizeof out->add);
    memcpy(out->mul, o.mul, sizeof out->mul);
    out->dir = o.dir;
    out->linear = o.linear;
    return true;
}

void app_effects_set_chaos(AppEffects *fx, f32 shake, f32 hue, f32 blasts, bool gate, f32 alpha)
{
    if (!fx || !fx->chaos) return;
    fx->chaos->shake = shake, fx->chaos->hue = hue, fx->chaos->blasts = blasts, fx->chaos->gate = gate;
    fx->chaos_alpha = alpha;
}

bool app_effects_chaos_camera(AppEffects *fx, const FSession *s, f32 alpha, f32 unit_scale, CameraPersp *cp)
{
    if (!fx || !fx->chaos || !fx->have_match || !s || s->st.phase != SESSION_MATCH || fx->vfx.world != &s->sim.world) return false;
    return mlgchaos_camera(fx->chaos, &s->sim.world, alpha, unit_scale, cp);
}
