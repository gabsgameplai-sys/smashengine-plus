// gameprep.c — the games made ready in the background: the bake runner, its progress, the grid gate (gameprep.h).
#include "gameprep.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "bakedart.h"
#include "bakeport.h"
#include "library.h"
#include "manifest.h"
#include "progset.h"
#include "shaderjob.h"
#include "sm_cache.h"

static const char *const kGameArg[5] = { "ssb64", "melee", "brawl", "sm4sh", "ultimate" };

typedef struct PrepEnt {
    s16 game, kind, costume;
    bool grid;          // the cell's picture's bake (costume 0); else a costume's still
    bool have;          // (the checker's)
    bool checked;       // looked at once (a bake there from the start isn't news)
    bool flipped;       // turned present since the main thread last looked
    u8 nalt;            // while the portrait size moves (bakeport_res_moving): the other sizes' sources of the same item, whose bake
    u64 alt[BAKE_SIZES - 1];   // stands in for the gate (the grid shows it until the new size's is made)
    char item[96];
    SmCacheKey k;
} PrepEnt;

static struct {
    bool inited, baked, passive;
    char exe[1100];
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
    bool open[5];
    // the runner
    SDL_Process *proc;
    s32 pgame, pphase;
    u64 pstart;
    s32 pgrid0;           // the game's grid count when it started (the ETA)
    u8 tried[5][4];       // attempts this run, by phase
    bool stopped;         // taken down for a match: started again after it
    bool hold;            // gameprep_hold: no child (the storage page deletes entries)
    bool settled;         // the moving portrait size's bakes are all made (gameprep_take_settled)
    s32 grid_ok[5];       // grid cells with a bake at the current size or a stand-in at another (the gate)
    f64 grid_rate[5];     // cells a second while its grid phase ran
} P;

// ---- the checker thread: which bakes the cache holds ----

static int checker(void *u)
{
    (void)u;
    SDL_LockMutex(P.mu);
    while (!SDL_GetAtomicInt(&P.quit)) {
        const u32 gen = P.gen;
        s32 gh[5] = { 0 }, gt[5] = { 0 }, ah[5] = { 0 }, at[5] = { 0 }, go[5] = { 0 };
        bool aborted = false;
        for (u32 i = 0; i < P.n; i++) {
            SmCacheKey k = P.e[i].k;
            char item[96];
            memcpy(item, P.e[i].item, sizeof item);
            k.item = item;
            const s32 g = P.e[i].game;
            const bool grid = P.e[i].grid;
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
            if (grid) gt[g]++, gh[g] += has, go[g] += stand;
            else at[g]++, ah[g] += has;
        }
        if (!aborted) {
            memcpy(P.grid_have, gh, sizeof gh), memcpy(P.grid_total, gt, sizeof gt);
            memcpy(P.all_have, ah, sizeof ah), memcpy(P.all_total, at, sizeof at);
            memcpy(P.grid_ok, go, sizeof go);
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
        for (s32 cos = 0; cos < f->ncostumes; cos++) {
            BakeSpec sp;
            if (!bakedart_spec(f->game, id, cos, &sp) || sp.skip) continue;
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
    SDL_LockMutex(P.mu);
    free(P.e);
    P.e = e, P.n = n, P.gen++;
    memcpy(P.open, open, sizeof open);
    memset(P.grid_have, 0, sizeof P.grid_have), memset(P.grid_total, 0, sizeof P.grid_total);
    memset(P.all_have, 0, sizeof P.all_have), memset(P.all_total, 0, sizeof P.all_total);
    memset(P.grid_ok, 0, sizeof P.grid_ok);
    for (u32 i = 0; i < n; i++) {   // (until the first pass: every one missing)
        if (e[i].grid) P.grid_total[e[i].game]++;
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
#else
    snprintf(P.exe, sizeof P.exe, "%sportraitbake", base);
#endif
    SDL_PathInfo pi;
    return SDL_GetPathInfo(P.exe, &pi) && pi.type == SDL_PATHTYPE_FILE;
}

static void start(s32 g, s32 phase)
{
    const char *root = sm_cache_root(), *lib = library_list_path();
    if (!root) return;
    char out[1100], logp[1100];
    snprintf(out, sizeof out, "%s/prep", root);
    SDL_CreateDirectory(out);
    snprintf(logp, sizeof logp, "%s/prep/portraitbake_%s.log", root, kGameArg[g]);
    const char *av[36];
    s32 n = 0;
    char res[16];
    snprintf(res, sizeof res, "%u", (unsigned)bakeport_res());   // (the player's PORTRAIT SIZE: the keys this module and bakedart look up)
    av[n++] = P.exe, av[n++] = "--out", av[n++] = out, av[n++] = "--cache-dir", av[n++] = root, av[n++] = "--res", av[n++] = res;
    av[n++] = "--games", av[n++] = kGameArg[g];
    if (lib) av[n++] = "--library", av[n++] = lib;
    av[n++] = "--nice", av[n++] = "--jobs", av[n++] = "1", av[n++] = "--threads", av[n++] = "2", av[n++] = "--import-threads", av[n++] = "1";
    if (phase == GP_GRID) av[n++] = "--fighters", av[n++] = "all", av[n++] = "--costumes", av[n++] = "0";
    else av[n++] = "--all";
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
        SDL_Log("gameprep: portraitbake didn't start (%s): %s's %s waits", SDL_GetError(), kGameArg[g],
                phase == GP_GRID ? "grid" : phase == GP_SCAN ? "program scan" : "costumes");
        return;
    }
    P.pgame = g, P.pphase = phase, P.pstart = SDL_GetTicksNS();
    SDL_LockMutex(P.mu);
    P.pgrid0 = P.grid_have[g];
    SDL_SignalCondition(P.cv);
    SDL_UnlockMutex(P.mu);
    SDL_Log("gameprep: %s: %s (portraitbake in the background; its log %s)", kGameArg[g],
            phase == GP_GRID ? "the select screen's grid bakes" : phase == GP_SCAN ? "the program set's scan" : "the other costumes' bakes", logp);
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
    SDL_Log("gameprep: %s: portraitbake %s after %.0f s (exit %d)", kGameArg[P.pgame], stop ? "stopped (a match, a size change or the storage page)" : "done", s, code);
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
    P.runner = !(e && e[0] == '0') && !passive && find_exe(exe_dir);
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
                                       "no portraitbake beside the app (or $SM_GAMEPREP=0): the bakes the cache has are shown, nothing is gated");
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
    // every game's grid first, then each one's costumes, then its program scan
    for (s32 phase = GP_GRID; phase <= GP_SCAN; phase++)
        for (s32 g = 0; g < 5; g++)
            if (want(g, phase)) {
                start(g, phase);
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
    // (a grid phase that ran to its end opens the gate whatever it couldn't make: a failing bake never locks a game out)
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

void gameprep_filter(const FSession *s, PadFrame *pads, const s32 *ports, s32 n)
{
    if (!P.inited || !s || !s->content || s->st.phase != SESSION_CSS) return;
    const MenuState *ms = &s->st.menus;
    for (s32 i = 0; i < n; i++) {
        const s32 p = ports[i];
        if (p < 0 || p >= SESSION_MAX_PLAYERS || !ms->active[p] || pad_sys_code(&pads[i])) continue;   // (joining is never held back)
        const s32 g = fsession_player_game(s, p);
        if (gameprep_ready(g)) continue;
        const u16 b = pads[i].buttons;
        if (css_hover_cell(ms, s->content, p) >= 0) pads[i].buttons &= (u16)~PAD_A;   // (no pick of a game still preparing)
        pads[i].buttons &= (u16)~PAD_START;
        static u64 logged;
        if (b != pads[i].buttons && (!logged || SDL_GetTicksNS() - logged > 2000000000ull)) {
            logged = SDL_GetTicksNS();
            SDL_Log("gameprep: P%d's %s held back: %s's grid is still being made (%d%%)", (int)p + 1, b & PAD_A ? "pick" : "START", kGameArg[g],
                    (int)gameprep_grid_pct(g));
        }
    }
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
