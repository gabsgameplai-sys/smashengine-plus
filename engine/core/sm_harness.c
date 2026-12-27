// sm_harness.c — see sm_harness.h.
#include "sm_harness.h"
#include "sm_worldfeed.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#define FUZZ_DEPTH_MAX 8
#define SNAP_MAGIC 0x50414E53u   // "SNAP"

u64 harness_now_ns(void)
{
#ifdef __APPLE__
    return clock_gettime_nsec_np(CLOCK_UPTIME_RAW);   // CLOCK_MONOTONIC is microsecond-grained here
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * 1000000000ull + (u64)ts.tv_nsec;
#endif
}

bool harness_arg(HarnessOpts *o, int argc, char **argv, int *i)
{
    const char *a = argv[*i];
    if (!strcmp(a, "--rollback-fuzz") && *i + 2 < argc) {
        o->fuzz_n = (u32)strtoul(argv[*i + 1], NULL, 0);
        o->fuzz_seed = (u32)strtoul(argv[*i + 2], NULL, 0);
        *i += 2;
    } else if (!strcmp(a, "--snapshot-test")) {
        o->snapshot_test = true;
    } else if (!strcmp(a, "--snapshot-out") && *i + 2 < argc) {
        o->snap_out = argv[*i + 1];
        o->snap_at = atol(argv[*i + 2]);
        *i += 2;
    } else if (!strcmp(a, "--snapshot-in") && *i + 1 < argc) {
        o->snap_in = argv[++*i];
    } else if (!strcmp(a, "--measure")) {
        o->measure = true;
    } else if (!strcmp(a, "--tiebreak") && *i + 2 < argc) {
        o->tiebreak = !strcmp(argv[*i + 1], "random") ? SM_TIEBREAK_RANDOM : SM_TIEBREAK_FAITHFUL;
        o->tiebreak_seed = (u32)strtoul(argv[*i + 2], NULL, 0);
        *i += 2;
    } else if (!strcmp(a, "--xg-loopback")) {
        o->xg_loopback = true;
    } else if (!strcmp(a, "--no-trips")) {
        o->no_trips = true;
    } else if (!strcmp(a, "--items") && *i + 1 < argc) {
        long v = strtol(argv[++*i], NULL, 0);
        o->items = (u8)(v < 0 ? 0 : v > 5 ? 5 : v);
    } else if (!strcmp(a, "--wide") && *i + 1 < argc) {
        long v = strtol(argv[++*i], NULL, 0);
        o->wide = (u8)(v < 0 ? 0 : v > 250 ? 250 : v);
    } else if (!strcmp(a, "--phases") && *i + 1 < argc) {
        o->phases_out = argv[++*i];
    } else if (!strcmp(a, "--world-feed") && *i + 1 < argc) {
        o->world_feed = argv[++*i];
    } else if (!strcmp(a, "--input-opts") && *i + 1 < argc) {
        char err[200];
        if (harness_parse_input_opts(argv[++*i], o->input_opts, &o->input_opts_set, err, sizeof err) != 0) {
            fprintf(stderr, "harness: --input-opts %s: %s\n", argv[*i], err);
            exit(2);
        }
    } else if (!strcmp(a, "--phases-range") && *i + 2 < argc) {
        o->phases_from = atol(argv[*i + 1]);
        o->phases_to = atol(argv[*i + 2]);
        *i += 2;
    } else {
        return false;
    }
    return true;
}

int harness_parse_input_opts(const char *arg, SmInputOpts opts[SM_MAX_PORTS], u8 *set, char *err, size_t errlen)
{
    if ((arg[0] != 'P' && arg[0] != 'p') || arg[1] < '1' || arg[1] > '0' + SM_MAX_PORTS || arg[2] != ':') {
        snprintf(err, errlen, "expected P<n>:NAME=VALUE,... (n 1..%d)", SM_MAX_PORTS);
        return -1;
    }
    s32 port = arg[1] - '1';
    if (sm_inopts_parse(&opts[port], arg + 3, err, errlen) != 0) return -1;
    *set |= (u8)(1u << port);
    return 0;
}

// --- a trace record, captured so resimulated ticks can be compared ---------------------------------

typedef struct Record { char *text; size_t len; } Record;

static Record record(const Sim *s, const HarnessHooks *h, long t)
{
    Record r = { NULL, 0 };
#ifdef _WIN32
    // No open_memstream: a temporary file (deleted on close), read back.
    FILE *m = tmpfile();
    if (!m) return r;
    h->write(s, t, m, h->user);
    long n = ftell(m);
    r.text = malloc((size_t)(n > 0 ? n : 0) + 1);
    rewind(m);
    r.len = fread(r.text, 1, (size_t)(n > 0 ? n : 0), m);
    r.text[r.len] = 0;
#else
    FILE *m = open_memstream(&r.text, &r.len);
    h->write(s, t, m, h->user);
#endif
    fclose(m);
    return r;
}

// --- stage-boundary snapshots (--phases), for tools/phasefind.py ---------------------------------------

typedef struct PhaseLog {
    FILE *f;
    const Sim *s;
    const HarnessHooks *h;
    long t;
    char *last;   // the previous snapshot of this tick
    size_t nlast;
} PhaseLog;

// The fighters' bones as the game would draw them at this stage (GameModule.bones; games without one: none), as
// "bones":{"<fighter #>":[[x,y,z],...]} in the trace's fighter order. The trace carries hurtbox ends but never a
// bone itself; the finder tests an article's position against these. (Not on Windows: no open_memstream.)
static void phase_bones(const PhaseLog *p, FILE *m)
{
    const World *w = &p->s->world;
    fputs(",\"bones\":{", m);
    int nf = 0, wrote = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER) continue;
        const GameModule *g = entity_game(w, e);
        Vec3 pos[SM_MAX_BONES];
        s16 par[SM_MAX_BONES];
        u32 n = g->bones ? g->bones(w, e, pos, par, SM_MAX_BONES) : 0;
        if (n) {
            fprintf(m, "%s\"%d\":[", wrote++ ? "," : "", nf);
            for (u32 j = 0; j < n; j++) fprintf(m, "%s[%.9g,%.9g,%.9g]", j ? "," : "", pos[j].x, pos[j].y, pos[j].z);
            fputc(']', m);
        }
        nf++;
    }
    fputc('}', m);
    // the joints' axes too, where the game has them: "mats":{"<fighter #>":[[12 floats: x, y, z axis, position],...]}
    fputs(",\"mats\":{", m);
    nf = wrote = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER) continue;
        const GameModule *g = entity_game(w, e);
        Mat43 mats[SM_MAX_BONES];
        u32 n = g->bone_mats ? g->bone_mats(w, e, mats, SM_MAX_BONES) : 0;
        if (n) {
            fprintf(m, "%s\"%d\":[", wrote++ ? "," : "", nf);
            for (u32 j = 0; j < n; j++) {
                fprintf(m, "%s[", j ? "," : "");
                for (int k = 0; k < 12; k++) fprintf(m, "%s%.8g", k ? "," : "", mats[j].m[k / 3][k % 3]);
                fputc(']', m);
            }
            fputc(']', m);
        }
        nf++;
    }
    fputc('}', m);
}

static void phase_emit(PhaseLog *p, const char *name)
{
    Record r = record(p->s, p->h, p->t);
    while (r.len && (r.text[r.len - 1] == '\n' || r.text[r.len - 1] == '\r')) r.text[--r.len] = 0;
    // the record, then the bones: one text, so a stage that changed neither is "same"
    char *bt = NULL;
    size_t bl = 0;
#ifndef _WIN32
    FILE *m = open_memstream(&bt, &bl);
    if (m) {
        phase_bones(p, m);
        fclose(m);
    }
#endif
    size_t tot = r.len + bl;
    char *both = malloc(tot + 1);
    memcpy(both, r.text, r.len);
    if (bl) memcpy(both + r.len, bt, bl);
    both[tot] = 0;
    if (p->last && p->nlast == tot && !memcmp(p->last, both, tot)) {
        fprintf(p->f, "{\"tick\":%ld,\"phase\":\"%s\",\"same\":true}\n", p->t, name);
        free(both);
    } else {
        fprintf(p->f, "{\"tick\":%ld,\"phase\":\"%s\",\"rec\":", p->t, name);
        fwrite(r.text, 1, r.len, p->f);
        if (bl) fwrite(bt, 1, bl, p->f);
        fputs("}\n", p->f);
        free(p->last);
        p->last = both;
        p->nlast = tot;
    }
    free(r.text);
    free(bt);
}

static void phase_cb(void *user, const char *name, s32 entity)
{
    char buf[64];
    if (entity >= 0) snprintf(buf, sizeof buf, "%s:e%d", name, entity);
    else snprintf(buf, sizeof buf, "%s", name);
    phase_emit(user, buf);
}

typedef struct Expect { bool has; u64 ck, line; } Expect;

typedef struct Run {
    Sim *s;
    const HarnessHooks *h;
    long ticks;
    Expect *expect;          // what a speculative or second-Sim run computed for each tick
    u32 mismatches, verified;
    u8 *snap;
} Run;

static u32 xs(u32 *st)
{
    u32 x = *st;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *st = x;
}

static void expect_set(Run *r, long t, u64 ck, u64 line, const char *what)
{
    Expect *e = &r->expect[t];
    if (e->has && (e->ck != ck || e->line != line)) {
        if (r->mismatches++ < 10) fprintf(stderr, "harness: tick %ld: %s disagrees with an earlier run of the tick\n", t, what);
    }
    e->has = true;
    e->ck = ck;
    e->line = line;
}

// Step one tick and return its checksum and record hash.
static void step(Run *r, Sim *s, long t, u64 *ck, u64 *line, Record *keep)
{
    r->h->prepare(s, t, r->h->user);
    sim_step(s, NULL);
    *ck = sim_checksum(s);
    Record rec = record(s, r->h, t);
    *line = sm_hash64(rec.text, rec.len, 0);
    if (keep) *keep = rec;
    else free(rec.text);
}

// Save at tick t, run `depth` ticks ahead, restore.
static void rollback(Run *r, long t, int depth)
{
    Sim *s = r->s;
    u64 before = sim_checksum(s);
    sim_save(s, r->snap);
    for (int k = 0; k < depth && t + k < r->ticks; k++) {
        u64 ck, line;
        step(r, s, t + k, &ck, &line, NULL);
        expect_set(r, t + k, ck, line, "a speculative run");
    }
    sim_load(s, r->snap);
    r->h->rewind(s, t, r->h->user);
    if (sim_checksum(s) != before) {
        if (r->mismatches++ < 10) fprintf(stderr, "harness: tick %ld: checksum changed across save/load\n", t);
    }
}

// After tick t: the state loaded into another Sim hashes the same, and steps to the same tick t+1.
static void snapshot_check(Run *r, Sim *other, long t)
{
    Sim *s = r->s;
    sim_save(s, r->snap);
    sim_init(other, s->assets, 0, s->entity_cap);
    sim_copy_context(other, s);
    other->oracle = s->oracle;
    memset(&other->world, 0xA5, sizeof other->world);   // stale bytes past the snapshot must not matter
    sim_load(other, r->snap);
    if (sim_checksum(other) != sim_checksum(s)) {
        if (r->mismatches++ < 10) fprintf(stderr, "harness: tick %ld: snapshot loaded elsewhere hashes differently\n", t);
        return;
    }
    if (t + 1 >= r->ticks) return;
    r->h->rewind(other, t + 1, r->h->user);
    u64 ck, line;
    step(r, other, t + 1, &ck, &line, NULL);
    expect_set(r, t + 1, ck, line, "a Sim loaded from a snapshot");
    r->h->rewind(s, t + 1, r->h->user);
}

typedef struct FuzzEvent { long tick; int depth; } FuzzEvent;

static int cmp_event(const void *a, const void *b)
{
    const FuzzEvent *x = a, *y = b;
    return x->tick < y->tick ? -1 : x->tick > y->tick ? 1 : 0;
}

static bool read_snapshot(Run *r, const char *path, long *tick)
{
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "harness: cannot open %s\n", path); return false; }
    u32 hdr[2];
    u64 len64, ck;
    bool ok = fread(hdr, sizeof hdr, 1, f) == 1 && hdr[0] == SNAP_MAGIC && fread(&len64, 8, 1, f) == 1 &&
              fread(&ck, 8, 1, f) == 1 && len64 == sim_state_size(r->s) && fread(r->snap, 1, (size_t)len64, f) == (size_t)len64;
    fclose(f);
    if (!ok) { fprintf(stderr, "harness: %s is not a snapshot of this match\n", path); return false; }
    sim_load(r->s, r->snap);
    *tick = (long)hdr[1];
    u64 now = sim_checksum(r->s);
    fprintf(stderr, "harness: loaded %s: tick %ld, %llu bytes, checksum %016llx (%s)\n", path, *tick,
            (unsigned long long)len64, (unsigned long long)now, now == ck ? "matches the writer's" : "MISMATCH");
    return now == ck;
}

static bool write_snapshot(Run *r, const char *path, long tick)
{
    size_t n = sim_save(r->s, r->snap);
    u64 len64 = n, ck = sim_checksum(r->s);
    u32 hdr[2] = { SNAP_MAGIC, (u32)tick };
    FILE *f = fopen(path, "wb");
    bool ok = f && fwrite(hdr, sizeof hdr, 1, f) == 1 && fwrite(&len64, 8, 1, f) == 1 && fwrite(&ck, 8, 1, f) == 1 &&
              fwrite(r->snap, 1, n, f) == n;
    if (f) fclose(f);
    fprintf(stderr, "harness: wrote %s: tick %ld, %zu bytes, checksum %016llx\n", path, tick, n, (unsigned long long)ck);
    return ok;
}

int harness_run(Sim *s, const HarnessHooks *h, const HarnessOpts *o, long ticks, FILE *out)
{
    Run r = { s, h, ticks, calloc((size_t)(ticks > 0 ? ticks : 1), sizeof(Expect)), 0, 0, malloc(SIM_STATE_MAX) };
    int fail = 0;
    long start = 0;
    if (o->tiebreak) sim_set_tiebreak(s, o->tiebreak, o->tiebreak_seed);
    if (o->xg_loopback) s->world.rules.xg_loopback = 1;
    if (o->no_trips) s->world.rules.no_trips = 1;
    if (o->items) s->world.rules.items = o->items;
    if (o->wide) s->world.rules.wide = o->wide;
    for (s32 p = 0; p < SM_MAX_PORTS; p++) {
        // every port runs the game as the traces record it (sm_inopts_pin_recorded) unless --input-opts names the option
        SmInputOpts io = {0};
        if ((o->input_opts_set >> p) & 1u) io = o->input_opts[p];
        sm_inopts_pin_recorded(&io);
        sim_set_input_opts(s, p, &io);
    }
    if (o->snap_in) {
        long at;
        if (!read_snapshot(&r, o->snap_in, &at)) fail = 1;
        start = at + 1;
        h->rewind(s, start, h->user);
    }

    FuzzEvent *ev = NULL;
    u32 nev = 0, next = 0;
    if (o->fuzz_n && ticks > start) {
        ev = malloc(sizeof *ev * o->fuzz_n);
        u32 st = o->fuzz_seed ? o->fuzz_seed : 1;
        for (u32 i = 0; i < o->fuzz_n; i++) {
            ev[i].tick = start + (long)(xs(&st) % (u32)(ticks - start));
            ev[i].depth = 1 + (int)(xs(&st) % FUZZ_DEPTH_MAX);
        }
        qsort(ev, o->fuzz_n, sizeof *ev, cmp_event);
        nev = o->fuzz_n;
    }
    Sim *other = o->snapshot_test ? malloc(sizeof *other) : NULL;
    PhaseLog plog = { o->phases_out ? fopen(o->phases_out, "w") : NULL, s, h, 0, NULL, 0 };
    if (o->phases_out && !plog.f) { fprintf(stderr, "harness: cannot open %s\n", o->phases_out); fail = 1; }
    FILE *feed = o->world_feed ? fopen(o->world_feed, "wb") : NULL;   // (a FIFO: blocks until the reader opens it)
    if (o->world_feed && !feed) { fprintf(stderr, "harness: cannot open %s\n", o->world_feed); fail = 1; }
    WorldFeedEvents fev = { s->events, NULL, 0, 0 };   // (the feed's events: the tick's, forwarded to the sink the run had)
    if (feed) s->events = (SimEventSink){ worldfeed_sink, &fev };

    u64 step_total = 0, step_max = 0;
    u32 resim_ticks = 0;
    for (long t = start; t < ticks; t++) {
        for (; next < nev && ev[next].tick == t; next++) {
            rollback(&r, t, ev[next].depth);
            resim_ticks += (u32)ev[next].depth;
        }
        h->prepare(s, t, h->user);
        bool logging = plog.f && t >= o->phases_from && (!o->phases_to || t <= o->phases_to);
        if (logging) {
            plog.t = t;
            free(plog.last);
            plog.last = NULL;
            s->phase = phase_cb;
            s->phase_user = &plog;
        }
        u64 t0 = harness_now_ns();
        fev.n = 0;
        sim_step(s, NULL);
        u64 dt = harness_now_ns() - t0;
        if (logging) {
            s->phase = NULL;
            s->phase_user = NULL;
            phase_emit(&plog, "end");
        }
        step_total += dt;
        if (dt > step_max) step_max = dt;
        u64 ck = sim_checksum(s);
        Record rec = record(s, h, t);
        fwrite(rec.text, 1, rec.len, out);
        if (r.expect[t].has) {
            r.verified++;
            if (r.expect[t].ck != ck || r.expect[t].line != sm_hash64(rec.text, rec.len, 0)) {
                if (r.mismatches++ < 10)
                    fprintf(stderr, "harness: tick %ld: resimulated %s differs from the earlier run\n", t,
                            r.expect[t].ck != ck ? "state" : "trace record");
            }
        }
        free(rec.text);
        if (other) snapshot_check(&r, other, t);
        if (o->snap_out && t == o->snap_at && !write_snapshot(&r, o->snap_out, t)) fail = 1;
        if (feed && !worldfeed_write(feed, s, t, fev.ev, fev.n)) {   // (the reader went away: the run itself goes on)
            fclose(feed);
            feed = NULL;
        }
    }
    if (feed) fclose(feed);
    if (o->world_feed) s->events = fev.next;
    free(fev.ev);
    if (o->fuzz_n)
        fprintf(stderr, "harness: rollback-fuzz: %u rollbacks (seed %u), %u ticks resimulated, %u checked, %u mismatches\n",
                nev, o->fuzz_seed, resim_ticks, r.verified, r.mismatches);
    else if (o->snapshot_test)
        fprintf(stderr, "harness: snapshot-test: %ld ticks, %u next-tick checks, %u mismatches\n", ticks - start, r.verified,
                r.mismatches);
    if (o->measure) harness_report(s, "trace run", step_total, step_max, ticks - start);
    if (r.mismatches) fail = 1;
    if (plog.f) fclose(plog.f);
    free(plog.last);
    free(ev);
    free(other);
    free(r.expect);
    free(r.snap);
    return fail;
}

void harness_report(const Sim *s, const char *label, u64 step_ns_total, u64 step_ns_max, long nsteps)
{
    enum { REPS = 2000 };
    u8 *buf = malloc(SIM_STATE_MAX);
    Sim *tmp = malloc(sizeof *tmp);
    *tmp = *s;
    size_t live = sim_state_size(s);
    volatile u64 sink = 0;

    u64 t0 = harness_now_ns();
    for (int i = 0; i < REPS; i++) sink += sim_save(s, buf);
    u64 save_live = harness_now_ns() - t0;
    t0 = harness_now_ns();
    for (int i = 0; i < REPS; i++) { sim_load(tmp, buf); sink += tmp->world.tick; }
    u64 load_live = harness_now_ns() - t0;
    t0 = harness_now_ns();
    for (int i = 0; i < REPS; i++) { memcpy(buf, &s->world, sizeof(World)); sink += buf[i & 63]; }
    u64 save_full = harness_now_ns() - t0;
    t0 = harness_now_ns();
    for (int i = 0; i < REPS; i++) { memcpy(&tmp->world, buf, sizeof(World)); sink += tmp->world.tick; }
    u64 load_full = harness_now_ns() - t0;
    t0 = harness_now_ns();
    for (int i = 0; i < REPS; i++) sink += sim_checksum(s);
    u64 ck_live = harness_now_ns() - t0;
    t0 = harness_now_ns();
    for (int i = 0; i < REPS; i++) sink += sm_hash64(&s->world, sizeof(World), 0);
    u64 ck_full = harness_now_ns() - t0;
    (void)sink;

    double us = 1.0 / (1000.0 * REPS);
    double step_avg = nsteps ? (double)step_ns_total / 1000.0 / (double)nsteps : 0.0;
    fprintf(stderr, "measure [%s]: %d entities (cap %d); World %zu B (Entity %zu B, Pose %zu B); snapshot %zu B\n", label,
            s->world.nentities, s->entity_cap, sizeof(World), sizeof(Entity), sizeof(Pose), live);
    fprintf(stderr, "measure [%s]: world_step avg %.2f us, max %.2f us over %ld steps\n", label, step_avg,
            (double)step_ns_max / 1000.0, nsteps);
    fprintf(stderr, "measure [%s]: save snapshot %.2f us, full World %.2f us; load snapshot %.2f us, full %.2f us; checksum snapshot %.2f us, full %.2f us\n",
            label, save_live * us, save_full * us, load_live * us, load_full * us, ck_live * us, ck_full * us);
    // Worst rollback frame at depth 8 (FRONTEND §2.3): one restore, 9 steps, 9 saves, one checksum.
    double worst = load_live * us + 9.0 * (step_avg + save_live * us) + ck_live * us;
    double worst_max = load_live * us + 9.0 * ((double)step_ns_max / 1000.0 + save_live * us) + ck_live * us;
    fprintf(stderr, "measure [%s]: 8-frame rollback worst frame: %.1f us at avg step (%.1f us at max step) of a 16667 us frame\n",
            label, worst, worst_max);
    free(buf);
    free(tmp);
}
