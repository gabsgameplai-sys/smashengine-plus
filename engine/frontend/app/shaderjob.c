// shaderjob.c — every game's programs built ahead on this machine (shaderjob.h).
#include "shaderjob.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "bakeport.h"
#include "mesh.h"
#include "progset.h"
#include "sm_cache.h"

#define SJ_SETS 6      // the five games' and [5] the shared one (no game)
#define SJ_PART 16     // records a warm takes (mesh_gpu.c MAX_WANT)
#define SJ_FLY 4
#define SJ_SAVE_NS 20000000000ull

typedef struct Group {
    s8 set;          // 0..4 a game, 5 shared
    u8 cls, state;   // state: 0 to do, 1 building, 2 built, 3 failed
    s16 kind, costume;
    u32 first, n;    // its records in S.recs
} Group;

static struct {
    bool inited, on, off_logged, rebuild, passive;
    u64 ident;
    Progset scan[5], run[SJ_SETS];
    bool scanned[5], open[5];
    u64 last_open;
    Group *g;
    u32 ng, cg;
    MeshProgRec *recs;
    u64 *rh;         // their hashes
    u32 nrec, crec;
    u32 *order;      // groups by priority
    u32 next;        // the first of `order` not yet looked at
    u64 *done;       // record hashes built here (open addressing; 0 empty)
    u32 ndone, cdone;
    bool done_dirty;
    struct { MeshWarm *w; u32 gi; } fly[SJ_FLY];
    u32 nfly, maxfly;
    u64 last_save, last_rebuild, t_prev;
    f64 active_s;    // seconds with something building (this run)
    u32 built;       // groups built this run
    f64 build_ms;    // the workers' time on them
    bool all_logged;
    u64 t_start;
    s32 hover_set, hover_kind, hover_costume;
} S;

// ---- the done set ----

static void done_key(SmCacheKey *k, char *item, size_t n)
{
    snprintf(item, n, "%016llx", (unsigned long long)S.ident);
    k->game = "gpu", k->kind = "shaderjob", k->item = item, k->source = S.ident, k->version = 1;
}

static bool done_has(u64 h)
{
    h |= 1;
    for (u32 j = (u32)h & (S.cdone - 1); S.cdone && S.done[j]; j = (j + 1) & (S.cdone - 1))
        if (S.done[j] == h) return true;
    return false;
}

static void done_add(u64 h)
{
    h |= 1;
    if ((S.ndone + 1) * 2 >= S.cdone) {
        u32 oc = S.cdone, nc = oc ? oc * 2 : 4096;
        u64 *o = S.done, *t = calloc(nc, sizeof *t);
        if (!t) return;
        for (u32 i = 0; i < oc; i++)
            if (o[i]) {
                u32 j = (u32)o[i] & (nc - 1);
                while (t[j]) j = (j + 1) & (nc - 1);
                t[j] = o[i];
            }
        free(o);
        S.done = t, S.cdone = nc;
    }
    u32 j = (u32)h & (S.cdone - 1);
    while (S.done[j] && S.done[j] != h) j = (j + 1) & (S.cdone - 1);
    if (!S.done[j]) S.done[j] = h, S.ndone++, S.done_dirty = true;
}

static void done_load(void)
{
    SmCacheKey k;
    char item[24];
    done_key(&k, item, sizeof item);
    u8 *b = NULL;
    size_t n = 0;
    if (!sm_cache_get(&k, &b, &n)) return;
    for (size_t i = 0; i + 8 <= n; i += 8) {
        u64 h;
        memcpy(&h, b + i, 8);
        done_add(h);
    }
    free(b);
    S.done_dirty = false;
}

static void done_save(void)
{
    if (!S.done_dirty) return;
    u64 *v = malloc(sizeof *v * (S.ndone ? S.ndone : 1));
    if (!v) return;
    u32 n = 0;
    for (u32 i = 0; i < S.cdone; i++)
        if (S.done[i]) v[n++] = S.done[i];
    SmCacheKey k;
    char item[24];
    done_key(&k, item, sizeof item);
    if (sm_cache_put(&k, v, (size_t)n * 8)) S.done_dirty = false;
    free(v);
}

// ---- the work list ----

static int cmp_kh(const void *a, const void *b)
{
    const ProgsetEnt *const *ea = a, *const *eb = b;
    return (*ea)->kh < (*eb)->kh ? -1 : (*ea)->kh > (*eb)->kh;
}
static Group *s_sort_g;
static int cmp_group(const void *a, const void *b)
{
    const Group *x = &s_sort_g[*(const u32 *)a], *y = &s_sort_g[*(const u32 *)b];
    if (x->cls != y->cls) return x->cls < y->cls ? -1 : 1;
    if (x->set != y->set) return x->set == 5 ? -1 : y->set == 5 ? 1 : x->set < y->set ? -1 : 1;   // (the shared set first)
    if (x->kind != y->kind) return x->kind < y->kind ? -1 : 1;
    if (x->costume != y->costume) return x->costume < y->costume ? -1 : 1;
    return *(const u32 *)a < *(const u32 *)b ? -1 : 1;
}

static void add_rec(const MeshProgRec *r, u64 h)
{
    if (S.nrec == S.crec) {
        S.crec = S.crec ? S.crec * 2 : 1024;
        S.recs = realloc(S.recs, sizeof *S.recs * S.crec);
        S.rh = realloc(S.rh, sizeof *S.rh * S.crec);
    }
    S.recs[S.nrec] = *r, S.rh[S.nrec] = h;
    S.nrec++;
}

static void add_group(s32 set, const ProgsetEnt *const *e, u32 n)
{
    for (u32 p = 0; p < n; p += SJ_PART) {
        if (S.ng == S.cg) S.cg = S.cg ? S.cg * 2 : 256, S.g = realloc(S.g, sizeof *S.g * S.cg);
        Group *g = &S.g[S.ng++];
        memset(g, 0, sizeof *g);
        g->set = (s8)set, g->first = S.nrec, g->cls = PS_CLASSES;
        bool all = true;
        for (u32 i = p; i < n && i < p + SJ_PART; i++) {
            add_rec(&e[i]->rec, e[i]->h);
            g->n++;
            all &= done_has(e[i]->h);
            if (e[i]->cls < g->cls) g->cls = e[i]->cls, g->kind = e[i]->kind, g->costume = e[i]->costume;
        }
        g->state = all ? 2 : 0;
    }
}

static void rebuild(void)
{
    S.ng = 0, S.nrec = 0, S.next = 0;
    for (s32 set = 0; set < SJ_SETS; set++) {
        Progset m;   // the set's records once: the scan's, then the run's
        progset_init(&m, set < 5 ? set : -1);
        if (set < 5)
            for (u32 i = 0; i < S.scan[set].n; i++) progset_add(&m, &S.scan[set].e[i].rec, S.scan[set].e[i].cls, S.scan[set].e[i].kind, S.scan[set].e[i].costume);
        for (u32 i = 0; i < S.run[set].n; i++) progset_add(&m, &S.run[set].e[i].rec, S.run[set].e[i].cls, S.run[set].e[i].kind, S.run[set].e[i].costume);
        if (m.n) {
            const ProgsetEnt **p = malloc(sizeof *p * m.n);
            for (u32 i = 0; i < m.n; i++) p[i] = &m.e[i];
            SDL_qsort(p, m.n, sizeof *p, cmp_kh);
            for (u32 i = 0; i < m.n;) {
                u32 j = i + 1;
                while (j < m.n && p[j]->kh == p[i]->kh) j++;
                add_group(set, p + i, j - i);
                i = j;
            }
            free(p);
        }
        progset_free(&m);
    }
    for (u32 i = 0; i < S.nfly; i++) S.fly[i].gi = UINT32_MAX;   // (in flight from the old list: their records land in the done set when they end)
    S.order = realloc(S.order, sizeof *S.order * (S.ng ? S.ng : 1));
    for (u32 i = 0; i < S.ng; i++) S.order[i] = i;
    s_sort_g = S.g;
    SDL_qsort(S.order, S.ng, sizeof *S.order, cmp_group);
    S.rebuild = false;
    S.last_rebuild = SDL_GetTicksNS();
}

// ---- the observer: what this run's uploads met ----

static void observe(void *user, u32 tag, const MeshProgRec *r)
{
    (void)user;
    const s32 g = ps_tag_game(tag), set = g >= 0 && g < 5 ? g : 5;
    if (set < 5 && progset_has(&S.scan[set], r)) return;
    if (progset_add(&S.run[set], r, ps_tag_cls(tag), tag ? ps_tag_kind(tag) : -1, tag ? ps_tag_costume(tag) : -1)) S.rebuild = true;
}

// ---- the caches' bound ----
// The machine's compiled shaders are kept within a bound, oldest first (an entry's time is when it was made: the oldest are the
// ones older shader code or another driver made, which nothing asks for again): SPIR-V 384 MB, GL program binaries 256 MB, DXBC
// 256 MB; and the done sets of other identities (a driver or app update's) go. On a thread of its own at start, once.
typedef struct TrimFile { char *path; u64 size; f64 mtime; } TrimFile;
typedef struct TrimList { TrimFile *f; u32 n, cap; u64 total; const char *keep; } TrimList;
static void trim_add(const char *path, const char *rel, u64 size, f64 mtime, void *user)
{
    TrimList *l = user;
    (void)rel;
    if (l->keep && strstr(path, l->keep)) return;
    if (l->n == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 1024;
        l->f = realloc(l->f, sizeof *l->f * l->cap);
    }
    l->f[l->n++] = (TrimFile){ SDL_strdup(path), size, mtime };
    l->total += size;
}
static int trim_cmp(const void *a, const void *b)
{
    const TrimFile *x = a, *y = b;
    return x->mtime < y->mtime ? -1 : x->mtime > y->mtime;
}
static void trim_dir(const char *sub, u64 cap, const char *keep)
{
    TrimList l = { 0 };
    l.keep = keep;
    if (!sm_cache_walk(sub, trim_add, &l)) return;
    u64 freed = 0;
    u32 nrm = 0;
    if (l.total > cap) {
        SDL_qsort(l.f, l.n, sizeof *l.f, trim_cmp);
        for (u32 i = 0; i < l.n && l.total - freed > cap * 9 / 10; i++)   // (to 90 %: not again at the next start)
            if (SDL_RemovePath(l.f[i].path)) freed += l.f[i].size, nrm++;
    } else if (cap == 0) {
        for (u32 i = 0; i < l.n; i++)
            if (SDL_RemovePath(l.f[i].path)) freed += l.f[i].size, nrm++;
    }
    if (nrm) SDL_Log("shader job: %s: %u old entries removed (%.1f MB; %.1f MB kept)", sub, nrm, (f64)freed / 1048576.0, (f64)(l.total - freed) / 1048576.0);
    for (u32 i = 0; i < l.n; i++) SDL_free(l.f[i].path);
    free(l.f);
}
static u64 s_trim_ident;
static int trim_main(void *u)
{
    (void)u;
    char keep[24];
    snprintf(keep, sizeof keep, "%016llx", (unsigned long long)s_trim_ident);
    trim_dir("gpu/spv", (u64)384 << 20, NULL);
    trim_dir("gpu/glbin", (u64)256 << 20, NULL);
    trim_dir("gpu/dxbc", (u64)256 << 20, NULL);
    trim_dir("gpu/shaderjob", 0, keep);   // (the other identities' done sets)
    return 0;
}

// ---- the interface ----

static void load_game(s32 g)
{
    progset_init(&S.scan[g], g);
    progset_init(&S.run[g], g);
    S.open[g] = bakeport_game_source(g) != 0;
    if (!S.open[g]) return;   // (the game isn't open: looked at again now and then, shaderjob_frame)
    S.scanned[g] = progset_load(&S.scan[g], "scan");
    progset_load(&S.run[g], "run");
}

void shaderjob_init(bool passive)
{
    memset(&S, 0, sizeof S);
    S.inited = true;
    S.passive = passive;
    const char *e = SDL_getenv("SM_SHADER_JOB");
    S.on = !(e && e[0] == '0') && !passive;
    S.ident = mesh_programs_identity();
    for (s32 g = 0; g < 5; g++) load_game(g);
    progset_init(&S.run[5], -1);
    progset_load(&S.run[5], "run");
    done_load();
    s32 n = SDL_GetNumLogicalCPUCores() - 2;
    n = n / 2 < 1 ? 1 : n / 2;   // (gfx_shader.c: at most half the workers take low work)
    S.maxfly = (u32)(n > SJ_FLY ? SJ_FLY : n);
    S.hover_set = -1;
    if (!passive) mesh_programs_observe(observe, NULL);
    rebuild();
    u32 todo = 0;
    for (u32 i = 0; i < S.ng; i++) todo += S.g[i].state != 2;
    if (!passive) SDL_Log("shader job: %s; %u programs in the games' sets, %u to build here (identity %016llx)", S.on ? "on" : "off ($SM_SHADER_JOB=0)", S.ng, todo,
            (unsigned long long)S.ident);
    if (!passive) {
        s_trim_ident = S.ident;
        SDL_Thread *t = SDL_CreateThread(trim_main, "gpucache-trim", NULL);
        if (t) SDL_DetachThread(t);
    }
    S.last_save = S.t_start = SDL_GetTicksNS();
    S.all_logged = todo == 0;
}

void shaderjob_reload(s32 game)
{
    if (!S.inited || game < 0 || game > 4) return;
    progset_free(&S.scan[game]);
    progset_free(&S.run[game]);
    load_game(game);
    S.rebuild = true;
}

void shaderjob_hover(s32 game, s32 kind, s32 costume)
{
    if (!S.inited) return;
    S.hover_set = game >= 0 && game < 5 ? game : -1, S.hover_kind = kind, S.hover_costume = costume;
}

static void land(u32 gi, int r, const MeshProgRec *recs, u32 n)
{
    for (u32 i = 0; r > 0 && i < n; i++) done_add(mesh_progrec_hash(&recs[i]));
    if (gi != UINT32_MAX && gi < S.ng) S.g[gi].state = r > 0 ? 2 : 3;
}

// The next group to build: the hovered fighter's (its costume first), else the list's.
static s32 pick(void)
{
    if (S.hover_set >= 0) {
        s32 best = -1;
        for (u32 i = 0; i < S.ng; i++) {
            const Group *g = &S.g[i];
            if (g->state || g->set != S.hover_set || g->kind != S.hover_kind || (g->cls != PS_FIGHTER0 && g->cls != PS_FIGHTER)) continue;
            if (g->costume == S.hover_costume) return (s32)i;
            if (best < 0) best = (s32)i;
        }
        if (best >= 0) return best;
        S.hover_set = -1;
    }
    while (S.next < S.ng && S.g[S.order[S.next]].state) S.next++;
    return S.next < S.ng ? (s32)S.order[S.next] : -1;
}

void shaderjob_frame(bool busy)
{
    if (!S.inited || !S.on) return;
    const u64 now = SDL_GetTicksNS();
    if (S.nfly && S.t_prev) S.active_s += (f64)(now - S.t_prev) * 1e-9;
    S.t_prev = now;
    for (u32 i = 0; i < S.nfly;) {
        f64 ms = 0.0;
        int r = mesh_programs_warm_poll(S.fly[i].w, &ms);
        if (!r) {
            i++;
            continue;
        }
        const u32 gi = S.fly[i].gi;
        if (gi < S.ng) land(gi, r, &S.recs[S.g[gi].first], S.g[gi].n), S.built++, S.build_ms += ms;
        S.fly[i] = S.fly[--S.nfly];
        if (!S.nfly && pick() < 0 && !S.all_logged) {
            u32 nfail = 0;
            for (u32 k = 0; k < S.ng; k++) nfail += S.g[k].state == 3;
            SDL_Log("shader job: every game's programs built here: %u this run (%u pipeline states) in %.1f s (%.1f s building, %.1f ms a program "
                    "on a worker), %u failed", S.built, mesh_programs_warm_pipelines(), (f64)(now - S.t_start) * 1e-9, S.active_s,
                    S.built ? S.build_ms / S.built : 0.0, nfail);
            S.all_logged = true;
            done_save();
        }
    }
    if (now - S.last_open > 10000000000ull) {   // (a game opened since: the library added it)
        S.last_open = now;
        for (s32 g = 0; g < 5; g++)
            if (!S.open[g] && bakeport_game_source(g)) {
                progset_save(&S.run[g], "run");
                progset_free(&S.run[g]);
                load_game(g);
                S.rebuild = true;
            }
    }
    if (S.rebuild && now - S.last_rebuild > 2000000000ull) rebuild(), S.all_logged = false;
    if (!busy) {
        while (S.nfly < S.maxfly) {
            s32 gi = pick();
            if (gi < 0) break;
            Group *g = &S.g[gi];
            bool have = true;   // (this run's live path built it already: the caches hold it)
            for (u32 i = 0; i < g->n && have; i++) have = mesh_programs_have(&S.recs[g->first + i]);
            if (have) {
                land((u32)gi, 1, &S.recs[g->first], g->n);
                continue;
            }
            MeshWarm *w = mesh_programs_warm(&S.recs[g->first], g->n);
            if (!w) {
                if (!S.off_logged) SDL_Log("shader job: nothing built ahead would be kept here (GL without its compile thread, or a GL that keeps no program binaries, as macOS's): off"), S.off_logged = true;
                S.on = false;
                break;
            }
            g->state = 1;
            S.fly[S.nfly].w = w, S.fly[S.nfly].gi = (u32)gi;
            S.nfly++;
        }
    }
    if (now - S.last_save > SJ_SAVE_NS) {
        S.last_save = now;
        done_save();
        for (s32 i = 0; i < SJ_SETS; i++) progset_save(&S.run[i], "run");
    }
}

void shaderjob_progress(s32 game, ShaderJobProgress *out)
{
    memset(out, 0, sizeof *out);
    out->eta_s = -1.0;
    if (!S.inited || game < 0 || game > 4) return;
    out->off = !S.on && !S.passive;
    out->scanned = S.scanned[game];
    u32 todo_all = 0;
    for (u32 i = 0; i < S.ng; i++) {
        const Group *g = &S.g[i];
        todo_all += g->state < 2;
        if (g->set != game) continue;
        out->total++;
        out->done += g->state >= 2;
        out->active |= g->state == 1;
    }
    if (S.built && S.active_s > 0.5) {   // (this game's to-do waits behind the groups listed before it: the whole list's rate)
        u32 before = 0;
        for (u32 k = 0; k < S.ng; k++) {
            const Group *g = &S.g[S.order[k]];
            if (g->state < 2) before++;
            if (g->set == game && g->state < 2) {   // up to this game's last one
                u32 last = before;
                for (u32 k2 = k + 1; k2 < S.ng; k2++) {
                    const Group *g2 = &S.g[S.order[k2]];
                    if (g2->state < 2) last++;
                    if (g2->set == game && g2->state < 2) before = last;
                }
                out->eta_s = (f64)before * S.active_s / (f64)S.built;
                break;
            }
        }
    }
    (void)todo_all;
}

void shaderjob_shutdown(void)
{
    if (!S.inited) return;
    mesh_programs_observe(NULL, NULL);
    for (u64 t0 = SDL_GetTicksNS(); S.nfly && SDL_GetTicksNS() - t0 < 5000000000ull;) {   // (the builds running end; a queued one is left)
        for (u32 i = 0; i < S.nfly;) {
            f64 ms;
            int r = mesh_programs_warm_poll(S.fly[i].w, &ms);
            if (!r) {
                i++;
                continue;
            }
            const u32 gi = S.fly[i].gi;
            if (gi < S.ng) land(gi, r, &S.recs[S.g[gi].first], S.g[gi].n);
            S.fly[i] = S.fly[--S.nfly];
        }
        if (S.nfly) SDL_Delay(1);
    }
    if (!S.passive) {
        done_save();
        for (s32 i = 0; i < SJ_SETS; i++) progset_save(&S.run[i], "run");
    }
    for (s32 i = 0; i < SJ_SETS; i++) progset_free(&S.run[i]);
    for (s32 i = 0; i < 5; i++) progset_free(&S.scan[i]);
    free(S.g), free(S.recs), free(S.rh), free(S.order), free(S.done);
    memset(&S, 0, sizeof S);
}
