// gameprep.c — the games made ready in the background: the bake runner and its progress (gameprep.h).
#include "gameprep.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "bakedart.h"
#include "bakeport.h"
#include "brawl_fighters.h"
#include "gamedata.h"
#include "library.h"
#include "manifest.h"
#include "progset.h"
#include "shaderjob.h"
#include "sm_cache.h"
#include "stageprep.h"

static const char *const kGameArg[5] = { "ssb64", "melee", "brawl", "sm4sh", "ultimate" };

typedef struct PrepEnt {
    s16 game, kind, costume;
    bool grid;          // the cell's picture's bake (costume 0); else a costume's still (or, with stage, a stage)
    bool stage;         // a stage's preparation marker (stageprep.h): GP_STAGES
    bool have;          // (the checker's)
    bool checked;       // looked at once (a bake there from the start isn't news)
    bool flipped;       // turned present since the main thread last looked
    u8 nalt;            // while the portrait size moves (bakeport_res_moving): the other sizes' sources of the same item, whose bake
    u64 alt[BAKE_SIZES - 1];   // stands in (the grid shows it until the new size's is made)
    char item[96];
    SmCacheKey k;
} PrepEnt;

static struct {
    bool inited, baked, passive;
    char exe[1100];
    char smcache[1100];   // smcache beside the app (GP_STAGES' child), "" without one
    bool runner;
    u32 games;            // the games the runner may bake ($SM_GAMEPREP_GAMES=ssb64,brawl: development; default all)
    const SessionContent *c;
    s32 nroster;
    // the bakes' entries (rebuilt with the content on the main thread; the checker reads them under mu)
    SDL_Mutex *mu;
    SDL_Condition *cv;
    SDL_Thread *th;
    SDL_AtomicInt quit;
    PrepEnt *e;
    u32 n, gen;
    bool poke;
    u32 pass, need_pass;   // the checker's passes; the runner waits for this one before it looks again
    bool was_ready[5];
    // counts (the checker's last pass)
    s32 grid_have[5], grid_total[5], all_have[5], all_total[5];
    s32 stage_have[5], stage_total[5];
    bool open[5];
    bool open_st[5];      // the game has stages to prepare (stageprep_game)
    // the runner
    SDL_Process *proc;
    s32 pgame, pphase;
    u64 pstart;
    s32 pgrid0;           // the game's grid count when it started (the ETA)
    u8 tried[5][5];       // attempts this run, by phase
    bool stopped;         // taken down for a match: started again after it
    bool hold;            // gameprep_hold: no child (the storage page deletes entries)
    bool settled;         // the moving portrait size's bakes are all made (gameprep_take_settled)
    s32 grid_ok[5];       // grid cells with a bake at the current size or a stand-in at another (GamePrep.ready)
    f64 grid_rate[5];     // cells a second while its grid phase ran
} P;

// ---- the checker thread: which bakes the cache holds ----

static int checker(void *u)
{
    (void)u;
    SDL_LockMutex(P.mu);
    while (!SDL_GetAtomicInt(&P.quit)) {
        const u32 gen = P.gen;
        s32 gh[5] = { 0 }, gt[5] = { 0 }, ah[5] = { 0 }, at[5] = { 0 }, go[5] = { 0 }, sh[5] = { 0 }, stt[5] = { 0 };
        bool aborted = false;
        for (u32 i = 0; i < P.n; i++) {
            SmCacheKey k = P.e[i].k;
            char item[96];
            memcpy(item, P.e[i].item, sizeof item);
            k.item = item;
            const s32 g = P.e[i].game;
            const bool grid = P.e[i].grid, stage = P.e[i].stage;
            u64 alt[BAKE_SIZES - 1];
            const u8 nalt = P.e[i].nalt;
            memcpy(alt, P.e[i].alt, sizeof alt);
            SDL_UnlockMutex(P.mu);
            const bool has = sm_cache_has(&k, NULL);
            bool stand = has;
            for (u8 a = 0; !stand && a < nalt; a++) {   // (the old size's bake, while the size moves)
                SmCacheKey ak = k;
                ak.source = alt[a];
                stand = sm_cache_has(&ak, NULL);
            }
            SDL_LockMutex(P.mu);
            if (P.gen != gen || SDL_GetAtomicInt(&P.quit)) {
                aborted = true;
                break;
            }
            if (has && !P.e[i].have && P.e[i].checked) P.e[i].flipped = true;
            P.e[i].have = has, P.e[i].checked = true;
            if (stage) stt[g]++, sh[g] += has;
            else if (grid) gt[g]++, gh[g] += has, go[g] += stand;
            else at[g]++, ah[g] += has;
        }
        if (!aborted) {
            memcpy(P.grid_have, gh, sizeof gh), memcpy(P.grid_total, gt, sizeof gt);
            memcpy(P.all_have, ah, sizeof ah), memcpy(P.all_total, at, sizeof at);
            memcpy(P.grid_ok, go, sizeof go);
            memcpy(P.stage_have, sh, sizeof sh), memcpy(P.stage_total, stt, sizeof stt);
        }
        if (aborted) continue;
        P.poke = false;
        P.pass++;
        // (every 3 s while a bake runs, else every 20 s: a bake made by hand shows up too)
        SDL_WaitConditionTimeout(P.cv, P.mu, P.proc ? 3000 : 20000);
    }
    SDL_UnlockMutex(P.mu);
    return 0;
}

static void rebuild_entries(void)
{
    const SessionContent *c = P.c;
    u32 cap = 0, n = 0;
    PrepEnt *e = NULL;
    bool open[5] = { false };
    const bool specs = P.baked && bakedart_init();
    const u32 res = bakeport_res();
    u32 alts[BAKE_SIZES];
    const s32 nalts = bakeport_res_alt(alts);
    for (s32 r = 0; c && specs && r < c->nroster; r++) {
        const SessionFighter *f = &c->roster[r];
        if (f->game < 0 || f->game > 4 || !f->avail || !f->ok) continue;
        const char *id = c->manifest && f->fighter >= 0 && f->fighter < c->manifest->count ? c->manifest->f[f->fighter].id : NULL;
        if (!id) continue;
        char sidbuf[48];
        const char *sid = f->game == MGAME_BRAWL && brawl_mod_spec_id(f->kind, f->label, sidbuf, sizeof sidbuf) ? sidbuf : id;
        for (s32 cos = 0; cos < f->ncostumes; cos++) {
            BakeSpec sp;
            if (!bakedart_spec(f->game, sid, cos, &sp) || sp.skip) continue;
            for (s32 pass = 0; pass < (cos == 0 ? 2 : 1); pass++) {
                const bool grid = cos == 0 && pass == 0;
                BakeSpec ks = grid && bake_spec_has_cell(&sp) ? bake_spec_cell(&sp) : sp;
                if (cos == 0 && pass == 1 && !bake_spec_has_cell(&sp)) continue;   // (the still is the cell's own bake)
                if (n == cap) cap = cap ? cap * 2 : 512, e = realloc(e, sizeof *e * cap);
                PrepEnt *x = &e[n];
                memset(x, 0, sizeof *x);
                x->game = (s16)f->game, x->kind = (s16)f->kind, x->costume = (s16)cos, x->grid = grid;
                if (!bakeport_key(f->game, f->kind, cos, &ks, res, BAKE_SS, x->item, sizeof x->item, &x->k)) continue;
                for (s32 a = 0; a < nalts; a++) {   // (the same item at the other sizes: only the source differs)
                    char ai[96];
                    SmCacheKey ak;
                    if (bakeport_key(f->game, f->kind, cos, &ks, alts[a], BAKE_SS, ai, sizeof ai, &ak)) x->alt[x->nalt++] = ak.source;
                }
                x->k.item = NULL;   // (the checker points it at its copy of item)
                open[f->game] = true;
                n++;
            }
        }
    }
    // every stage of the games that have something to prepare (stageprep.h), whatever the portrait style: a stage's first load
    bool open_st[5] = { false };
    for (s32 i = 0; c && (P.runner || P.passive) && P.smcache[0] && i < c->nstages; i++) {
        const SessionStage *st = &c->stages[i];
        if (st->game < 0 || st->game > 4 || !st->ok || session_stage_event_only(st)) continue;
        if (n == cap) cap = cap ? cap * 2 : 512, e = realloc(e, sizeof *e * cap);
        PrepEnt *x = &e[n];
        memset(x, 0, sizeof *x);
        x->game = (s16)st->game, x->kind = (s16)st->gkind, x->stage = true;
        if (!stageprep_key(st->game, st->gkind, x->item, sizeof x->item, &x->k)) continue;
        x->k.item = NULL;   // (the checker points it at its copy of item)
        open_st[st->game] = true;
        n++;
    }
    SDL_LockMutex(P.mu);
    free(P.e);
    P.e = e, P.n = n, P.gen++;
    memcpy(P.open, open, sizeof open);
    memcpy(P.open_st, open_st, sizeof open_st);
    memset(P.stage_have, 0, sizeof P.stage_have), memset(P.stage_total, 0, sizeof P.stage_total);
    memset(P.grid_have, 0, sizeof P.grid_have), memset(P.grid_total, 0, sizeof P.grid_total);
    memset(P.all_have, 0, sizeof P.all_have), memset(P.all_total, 0, sizeof P.all_total);
    memset(P.grid_ok, 0, sizeof P.grid_ok);
    for (u32 i = 0; i < n; i++) {   // (until the first pass: every one missing)
        if (e[i].stage) P.stage_total[e[i].game]++;
        else if (e[i].grid) P.grid_total[e[i].game]++;
        else P.all_total[e[i].game]++;
    }
    P.poke = true;
    SDL_SignalCondition(P.cv);
    SDL_UnlockMutex(P.mu);
}

// ---- the runner ----

static bool find_exe(const char *dir)
{
    const char *base = dir ? dir : SDL_GetBasePath();
    if (!base) return false;
#ifdef _WIN32
    snprintf(P.exe, sizeof P.exe, "%sportraitbake.exe", base);
    snprintf(P.smcache, sizeof P.smcache, "%ssmcache.exe", base);
#else
    snprintf(P.exe, sizeof P.exe, "%sportraitbake", base);
    snprintf(P.smcache, sizeof P.smcache, "%ssmcache", base);
#endif
    SDL_PathInfo pi;
    if (!SDL_GetPathInfo(P.smcache, &pi) || pi.type != SDL_PATHTYPE_FILE) P.smcache[0] = 0;   // (GP_STAGES: none without it)
    return SDL_GetPathInfo(P.exe, &pi) && pi.type == SDL_PATHTYPE_FILE;
}

static const char *phase_name(s32 phase)
{
    switch (phase) {
    case GP_GRID: return "grid";
    case GP_SCAN: return "program scan";
    case GP_STAGES: return "stages";
    default: return "costumes";
    }
}

static void start(s32 g, s32 phase)
{
    const char *root = sm_cache_root(), *lib = library_list_path();
    if (!root) return;
    char out[1100], logp[1100];
    snprintf(out, sizeof out, "%s/prep", root);
    SDL_CreateDirectory(out);
    const bool stages = phase == GP_STAGES;   // (smcache prewarm-stages: stageprep.h; the rest are portraitbake's)
    snprintf(logp, sizeof logp, "%s/prep/%s_%s.log", root, stages ? "stages" : "portraitbake", kGameArg[g]);
    const char *av[40];
    s32 n = 0;
    char res[16];
    snprintf(res, sizeof res, "%u", (unsigned)bakeport_res());   // (the player's PORTRAIT SIZE: the keys this module and bakedart look up)
    if (stages) av[n++] = P.smcache, av[n++] = "--cache-dir", av[n++] = root;
    else av[n++] = P.exe, av[n++] = "--out", av[n++] = out, av[n++] = "--cache-dir", av[n++] = root, av[n++] = "--res", av[n++] = res;
    av[n++] = "--games", av[n++] = kGameArg[g];
    if (lib) av[n++] = "--library", av[n++] = lib;
    // the game as this program opened it: a copy given by a flag (--ult-arc ...) is in no library entry and maybe in no variable,
    // and the child found no game data without it (the PC's netplay test, 2026-12-31: Brawl's, Smash 4's and Ultimate's grids
    // never baked, exit 1 "not found")
    static const char *const kFlag[MGAME_COUNT] = { "--rom", "--iso", "--brawl-iso", "--sm4sh-wua", "--ult-arc" };
    const char *gp = gamedata_open_path(g);
    if (gp && *gp) av[n++] = kFlag[g], av[n++] = gp;
    // (Ultimate's Miis wear Smash 4's guest heads and their keys fold in its source: the child opens Smash 4 beside it, so it needs
    // that copy too when it came by a flag, or its Mii bakes are keyed for no Smash 4 and the select screen never finds them)
    const char *sp = g == MGAME_ULTIMATE && !stages ? gamedata_open_path(MGAME_SM4SH) : NULL;
    if (sp && *sp) av[n++] = kFlag[MGAME_SM4SH], av[n++] = sp;
    av[n++] = "--nice";
    static char only[1200];   // (the content's stages of the game: its picks may offer fewer than the game has)
    if (stages) {
        size_t o = 0;
        only[0] = 0;
        SDL_LockMutex(P.mu);
        for (u32 i = 0; i < P.n && o + 8 < sizeof only; i++)
            if (P.e[i].stage && P.e[i].game == g) o += (size_t)snprintf(only + o, sizeof only - o, "%s%d", o ? "," : "", (int)P.e[i].kind);
        SDL_UnlockMutex(P.mu);
        av[n++] = "--stages", av[n++] = only, av[n++] = "prewarm-stages";
    }
    else av[n++] = "--jobs", av[n++] = "1", av[n++] = "--threads", av[n++] = "2", av[n++] = "--import-threads", av[n++] = "1";
    if (phase == GP_GRID) av[n++] = "--fighters", av[n++] = "all", av[n++] = "--costumes", av[n++] = "0";
    else if (!stages) av[n++] = "--all";
    if (phase == GP_SCAN) av[n++] = "--progset";
    av[n] = NULL;
    SDL_PropertiesID pr = SDL_CreateProperties();
    SDL_SetPointerProperty(pr, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)av);
    SDL_SetNumberProperty(pr, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_IOStream *lf = SDL_IOFromFile(logp, "w");
    if (lf) {
        SDL_SetNumberProperty(pr, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_REDIRECT);
        SDL_SetPointerProperty(pr, SDL_PROP_PROCESS_CREATE_STDOUT_POINTER, lf);
        SDL_SetBooleanProperty(pr, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    } else {
        SDL_SetNumberProperty(pr, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_NULL);
        SDL_SetNumberProperty(pr, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);
    }
    P.proc = SDL_CreateProcessWithProperties(pr);
    SDL_DestroyProperties(pr);
    if (lf) SDL_CloseIO(lf);   // (the child holds its own handle)
    P.tried[g][phase]++;
    if (!P.proc) {
        SDL_Log("gameprep: %s didn't start (%s): %s's %s waits", stages ? "smcache" : "portraitbake", SDL_GetError(), kGameArg[g], phase_name(phase));
        return;
    }
    P.pgame = g, P.pphase = phase, P.pstart = SDL_GetTicksNS();
    SDL_LockMutex(P.mu);
    P.pgrid0 = P.grid_have[g];
    SDL_SignalCondition(P.cv);
    SDL_UnlockMutex(P.mu);
    SDL_Log("gameprep: %s: %s (%s in the background; its log %s)", kGameArg[g],
            phase == GP_GRID ? "the select screen's grid bakes" : phase == GP_SCAN ? "the program set's scan" : stages ? "its stages made fast to load the first time" : "the other costumes' bakes",
            stages ? "smcache" : "portraitbake", logp);
}

static void reap(bool stop)
{
    if (!P.proc) return;
    int code = 0;
    if (stop) {
        // Forced: SDL in the child turns a polite SIGTERM into a quit event its bake loop never reads, so the child ran on and this
        // wait held the main thread until it finished (12 s on Ultimate's stage pick, 2026-12-24). A hard stop is safe: every cache
        // write goes through a temporary file and a rename (sm_cache_put), and what was not done runs again.
        SDL_KillProcess(P.proc, true);
        SDL_WaitProcess(P.proc, true, &code);
        P.tried[P.pgame][P.pphase]--;   // (stopped, not done: it runs again)
    } else if (!SDL_WaitProcess(P.proc, false, &code)) {
        return;
    }
    const f64 s = (f64)(SDL_GetTicksNS() - P.pstart) * 1e-9;
    SDL_Log("gameprep: %s: %s %s after %.0f s (exit %d)", kGameArg[P.pgame], P.pphase == GP_STAGES ? "smcache prewarm-stages" : "portraitbake",
            stop ? "stopped (a match, a size change or the storage page)" : "done", s, code);
    SDL_DestroyProcess(P.proc);
    P.proc = NULL;
    if (!stop && P.pphase == GP_SCAN) shaderjob_reload(P.pgame);
    SDL_LockMutex(P.mu);
    P.poke = true;
    P.need_pass = P.pass + 2;   // (a pass that started before the child ended may have missed its last bakes)
    SDL_SignalCondition(P.cv);
    SDL_UnlockMutex(P.mu);
}

static bool want(s32 g, s32 phase)
{
    if (phase == GP_STAGES) return P.open_st[g] && (P.games >> g & 1u) && P.tried[g][phase] < 1 && P.stage_have[g] < P.stage_total[g];
    if (!P.open[g] || !(P.games >> g & 1u) || P.tried[g][phase] >= (phase == GP_GRID ? 2 : 1)) return false;
    switch (phase) {
    case GP_GRID: return P.grid_have[g] < P.grid_total[g];
    case GP_COSTUMES: return P.all_have[g] < P.all_total[g];
    case GP_SCAN: return !progset_have(g, "scan");
    default: return false;
    }
}

// ---- the interface ----

void gameprep_init(const char *exe_dir, bool passive)
{
    memset(&P, 0, sizeof P);
    P.inited = true;
    const char *e = SDL_getenv("SM_GAMEPREP");
    const bool found = !(e && e[0] == '0') && find_exe(exe_dir);   // (a passive run finds smcache too: the stages' count is shown)
    P.runner = found && !passive;
    const char *es = SDL_getenv("SM_GAMEPREP_STAGES");
    if (es && es[0] == '0') P.smcache[0] = 0;   // ($SM_GAMEPREP_STAGES=0: no stage preparation)
    P.passive = passive;
    P.games = 31;
    const char *gl = SDL_getenv("SM_GAMEPREP_GAMES");
    if (gl && *gl) {
        P.games = 0;
        for (s32 g = 0; g < 5; g++)
            if (strstr(gl, kGameArg[g])) P.games |= 1u << g;
    }
    P.mu = SDL_CreateMutex();
    P.cv = SDL_CreateCondition();
    P.pgame = -1;
    P.th = SDL_CreateThread(checker, "gameprep", NULL);
    if (!passive) SDL_Log("gameprep: %s", P.runner ? "portraitbake beside the app: missing bakes are made in the background" :
                                       "no portraitbake beside the app (or $SM_GAMEPREP=0): the bakes the cache has are shown, the official art for the rest");
}

void gameprep_shutdown(void)
{
    if (!P.inited) return;
    reap(true);
    SDL_SetAtomicInt(&P.quit, 1);
    SDL_LockMutex(P.mu);
    SDL_SignalCondition(P.cv);
    SDL_UnlockMutex(P.mu);
    SDL_WaitThread(P.th, NULL);
    SDL_DestroyCondition(P.cv);
    SDL_DestroyMutex(P.mu);
    free(P.e);
    memset(&P, 0, sizeof P);
}

void gameprep_set_content(const SessionContent *c, bool baked)
{
    if (!P.inited) return;
    if (c == P.c && (c ? c->nroster : 0) == P.nroster && baked == P.baked) return;
    P.c = c, P.nroster = c ? c->nroster : 0, P.baked = baked;
    rebuild_entries();
}

void gameprep_frame(bool busy)
{
    if (!P.inited) return;
    {   // the bakes that arrived: the select screen's entries for those fighters look again
        SDL_LockMutex(P.mu);
        for (u32 i = 0; i < P.n; i++)
            if (P.e[i].flipped) P.e[i].flipped = false, bakedart_forget(P.e[i].game, P.e[i].kind);
        SDL_UnlockMutex(P.mu);
    }
    if (!P.runner) return;
    if (busy || P.hold) {
        if (P.proc) reap(true), P.stopped = true;
        return;
    }
    reap(false);
    for (s32 g = 0; g < 5; g++) {
        const bool r = P.open[g] && gameprep_ready(g);
        if (r && !P.was_ready[g]) SDL_Log("gameprep: %s: the select screen's grid is ready (%d of %d cells baked)", kGameArg[g], P.grid_have[g], P.grid_total[g]);
        P.was_ready[g] = r;
    }
    if (P.proc) return;
    SDL_LockMutex(P.mu);
    const bool fresh = P.pass >= P.need_pass;
    if (!fresh) SDL_SignalCondition(P.cv);
    bool all = P.baked && P.n > 0, ran = true;   // (a moving size: every open game's bakes at the new size, or its phases run out)
    for (s32 g = 0; g < 5; g++) {
        if (!P.open[g] || !(P.games >> g & 1u)) continue;
        all = all && P.grid_have[g] >= P.grid_total[g] && P.all_have[g] >= P.all_total[g];
        ran = ran && P.tried[g][GP_GRID] > 0 && P.tried[g][GP_COSTUMES] > 0;
    }
    SDL_UnlockMutex(P.mu);
    if (!fresh) return;
    if (bakeport_res_moving() && !P.settled && P.baked && P.n > 0 && (all || ran)) {
        P.settled = true;
        SDL_Log("gameprep: the portraits at %u are %s: the old size's stand-ins are no longer looked for", (unsigned)bakeport_res(),
                all ? "all made" : "made as far as they can be");
    }
    // every game's grid first, then each one's stages (a stage's first load: stageprep.h), then its costumes, then its program scan
    static const s32 kOrder[4] = { GP_GRID, GP_STAGES, GP_COSTUMES, GP_SCAN };
    for (s32 o = 0; o < 4; o++)
        for (s32 g = 0; g < 5; g++)
            if (want(g, kOrder[o])) {
                start(g, kOrder[o]);
                return;
            }
}

void gameprep_get(s32 game, GamePrep *out)
{
    memset(out, 0, sizeof *out);
    out->grid_eta_s = -1.0;
    if (!P.inited || game < 0 || game > 4) return;
    SDL_LockMutex(P.mu);
    out->open = P.open[game];
    out->grid_have = P.grid_have[game], out->grid_total = P.grid_total[game];
    out->all_have = P.all_have[game], out->all_total = P.all_total[game];
    out->stage_have = P.stage_have[game], out->stage_total = P.stage_total[game];
    const s32 g0 = P.pgrid0;
    SDL_UnlockMutex(P.mu);
    out->runner = P.runner;
    out->phase = P.proc && P.pgame == game ? P.pphase : GP_IDLE;
    out->ready = gameprep_ready(game);
    if (out->phase == GP_GRID) {
        const f64 s = (f64)(SDL_GetTicksNS() - P.pstart) * 1e-9;
        const s32 made = out->grid_have - g0;
        if (made > 0 && s > 5.0) out->grid_eta_s = (f64)(out->grid_total - out->grid_have) * s / (f64)made;
    }
}

bool gameprep_ready(s32 game)
{
    if (!P.inited || game < 0 || game > 4 || !P.baked || !P.runner) return true;
    SDL_LockMutex(P.mu);
    const bool complete = !P.open[game] || P.grid_ok[game] >= P.grid_total[game];   // (a stand-in at the old size counts: gameprep_resize)
    SDL_UnlockMutex(P.mu);
    // (a grid phase that ran to its end counts as done whatever it couldn't make: a failing bake never leaves PREPARING up)
    const bool ran = P.tried[game][GP_GRID] > 0 && !(P.proc && P.pgame == game && P.pphase == GP_GRID);
    return complete || ran;
}

s32 gameprep_grid_pct(s32 game)
{
    if (!P.inited || game < 0 || game > 4) return 100;
    SDL_LockMutex(P.mu);
    const s32 h = P.grid_have[game], t = P.grid_total[game];
    SDL_UnlockMutex(P.mu);
    return t ? (s32)((s64)h * 100 / t) : 100;
}

// ---- the portrait size and the storage page (gameprep.h) ----

void gameprep_resize(bool again)
{
    if (!P.inited) return;
    P.settled = false;
    if (!again) {   // (the size settled: the entries without their stand-ins)
        rebuild_entries();
        return;
    }
    reap(true);   // (a child baking at the old size: started again at the new one)
    memset(P.tried, 0, sizeof P.tried);
    rebuild_entries();
    SDL_Log("gameprep: the portrait size is %u now%s", (unsigned)bakeport_res(), bakeport_res_moving() ? " (the old size's bakes stand in meanwhile)" : "");
}

void gameprep_rebake(s32 game)
{
    if (!P.inited) return;
    for (s32 g = 0; g < 5; g++)
        if (game < 0 || g == game) memset(P.tried[g], 0, sizeof P.tried[g]);
    SDL_LockMutex(P.mu);
    P.poke = true;
    P.need_pass = P.pass + 1;   // (the counts after the deletion, before the runner looks)
    SDL_SignalCondition(P.cv);
    SDL_UnlockMutex(P.mu);
}

void gameprep_hold(bool on)
{
    if (!P.inited) return;
    P.hold = on;
    if (on && P.proc) reap(true), P.stopped = true;
}

bool gameprep_baking(s32 game) { return P.inited && P.proc && (game < 0 || P.pgame == game); }

bool gameprep_take_settled(void)
{
    const bool s = P.inited && P.settled;
    P.settled = false;
    return s;
}
