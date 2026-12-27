// app_chartfight — the rhythm fight on a chart's notes (rhythmfight.h list mode, research/ui/rhythm_fight.md §10): each note a target for a
// contact, close notes merged into one target.
//
//   app_chartfight                      the checks: the merge rule (chords, a fast run, gaps at exactly the threshold, unsorted and empty
//                                       input) always; with the Melee disc, the conductor on data/rhythm/fight_test.toml (Fox vs Marth on Final
//                                       Destination, seed 7): every contact on its planned tick and that tick one of the merged targets, most
//                                       targets landed, the lookahead matching the live sim, the same seed giving the same exchange log,
//                                       nothing planned past the last target, and every contact (a dodge too) given its BLOB sound by
//                                       rhythmfight_blob_pick on the live match's sound events (the app's choice: no silent note). The Melee part
//                                       SKIPs without the disc.
//   app_chartfight --chart PATH [--gap G] [--seed S] [--fighters A B] [--log]
//                                       one chart's report (read-only: the chart is only parsed): notes, targets, merged, landed, missed
//   app_chartfight ... [--budget-ms MS] [--display-wait MS] [--vsync R]
//                                       the planner's time a tick (RfConfig.budget_ms); an idle turn of MS after each step, as a display's
//                                       swap gives one in the app (rhythmfight_idle_begin); or real-time 60 Hz frames, each the tick, R ms of
//                                       a render, then the swap's wait as an idle turn. The plans are the same, the stalls fewer
//   app_chartfight --gaps [--seeds N] [--fighters A B]
//                                       the conductor on uniform target lists 8..30 ticks apart (merging off): the share landed at each spacing
//                                       and the shortest exchange-to-exchange spacing achieved (how RF_MERGE_GAP was chosen)
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "fsession.h"
#include "gamedata.h"
#include "rhythm_chart.h"
#include "rhythm_take.h"
#include "rhythmfight.h"
#include "rhythmfight_game.h"

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static const char *s_f1, *s_f2;             // (NULL: the game's default pair, RfGameOps.f1 / f2)
static const RfGameOps *s_game;            // the game the fight plays (--game; Melee by default)
static const char *s_stage;                // a stage label to look for (--stage; NULL: the game's, RfGameOps.stage_label)
static s32 s_filler;   // RfConfig.filler (--idle: -1, the old idle waits; --filler: 1)
static f32 s_budget_ms;   // RfConfig.budget_ms (--budget-ms; 0: the default)
static f32 s_wait_ms;     // --display-wait MS: each tick, an idle turn of this long after the step (a display's swap, as the app's frames have)
static double s_frame_max, s_frame_t0;   // (--vsync: the longest frame's work before its swap, ms; frames whose work passed the refresh)
static u32 s_frames_over;
static f32 s_render_ms = -1.0F;   // --vsync R: 60 Hz frames, each the tick, R ms of other work (a render: no idle turn), then an idle turn to the frame's end
// the chart's contest areas (song ticks; used when s_contests): each area's winner at its finalize tick is port (seed + area) % 2, or none (--tie)
static RfBlow s_blow[RF_BLOWS];
static u32 s_nblow;
static bool s_contests, s_tie;
static int s_fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); s_fails++; } else { printf("ok: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

// --- the merge rule (no disc needed) ---------------------------------------------------------------------------------------------------

static bool same(const u32 *a, u32 na, const u32 *b, u32 nb)
{
    if (na != nb) return false;
    for (u32 i = 0; i < na; i++)
        if (a[i] != b[i]) return false;
    return true;
}

static void merge_checks(void)
{
    u32 out[64], abs_[64];
    {   // a chord: several notes on one tick are one target
        const u32 in[] = { 100, 100, 100, 130 }, want[] = { 100, 130 };
        const u32 n = rhythmfight_merge_targets(in, 4, 15, out, abs_);
        CHECK(same(out, n, want, 2) && abs_[0] == 2 && abs_[1] == 0, "a chord (three notes on tick 100) is one target, the note 30 later another");
    }
    {   // a fast run: greedy from its first note; each target absorbs the notes less than the gap after it
        const u32 in[] = { 0, 6, 12, 18, 24, 30, 36 }, want[] = { 0, 18, 36 };
        const u32 n = rhythmfight_merge_targets(in, 7, 15, out, abs_);
        CHECK(same(out, n, want, 3) && abs_[0] == 2 && abs_[1] == 2 && abs_[2] == 0, "a run 6 ticks apart at gap 15: targets on 0, 18, 36 (each the first note it absorbs)");
    }
    {   // exactly the threshold apart: kept; one tick under: merged
        const u32 in[] = { 0, 15, 30, 44, 58 }, want[] = { 0, 15, 30, 58 };
        const u32 n = rhythmfight_merge_targets(in, 5, 15, out, NULL);
        CHECK(same(out, n, want, 4), "notes exactly the gap apart stay targets (0, 15, 30); 14 after one is merged into it (44 into 30)");
    }
    {   // the anchor doesn't drift: a target measures the gap from its own first note, not from the last note it took in
        const u32 in[] = { 0, 10, 20, 29, 40 }, want[] = { 0, 20, 40 };
        const u32 n = rhythmfight_merge_targets(in, 5, 15, out, NULL);
        CHECK(same(out, n, want, 3), "the gap counts from the target's first note (0 takes 10; 20 starts the next and takes 29)");
    }
    {   // gap 1: only a chord merges
        const u32 in[] = { 5, 5, 6, 7, 7 }, want[] = { 5, 6, 7 };
        const u32 n = rhythmfight_merge_targets(in, 5, 1, out, NULL);
        CHECK(same(out, n, want, 3), "gap 1 merges notes on the same tick only");
    }
    {   // in place, and empty
        u32 io[] = { 1, 2, 3, 40 };
        const u32 n = rhythmfight_merge_targets(io, 4, 15, io, NULL), want[] = { 1, 40 };
        CHECK(same(io, n, want, 2) && rhythmfight_merge_targets(io, 0, 15, io, NULL) == 0, "merging in place works; no notes, no targets");
    }
}

// --- the conductor -------------------------------------------------------------------------------------------------------------------

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec * 1e-6;
}

// a stage's label against a name, case and spaces and punctuation ignored ("FINAL DEST." has "final dest", "DREAM LAND" "dream land")
static bool label_has(const char *label, const char *name)
{
    char a[64], b[64];
    size_t na = 0, nb = 0;
    for (const char *c = label; *c && na < sizeof a - 1; c++)
        if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9')) a[na++] = (char)(*c | 0x20);
    for (const char *c = name; *c && nb < sizeof b - 1; c++)
        if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9')) b[nb++] = (char)(*c | 0x20);
    a[na] = b[nb] = 0;
    return nb && strstr(a, b) != NULL;
}

// A local match of the fight's game (s_game), P1 `f1` and P2 `f2` on its stage (Melee: Final Destination), no countdown, stepped to its
// first match tick (as frontend_rhythmfight's).
static FSession *make_match(const char *f1, const char *f2, u32 seed)
{
    const s32 g = s_game->mgame;
    const char *want = s_stage ? s_stage : s_game->stage_label;
    FSession *fs = calloc(1, sizeof *fs);
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;
    fsession_init(fs, &s_content, (FSessionAssets){ get_assets, &s_cache }, seed);
    fsession_set_room(fs, 3);
    MenuState *m = &fs->st.menus;
    const char *ids[2] = { f1, f2 };
    for (s32 p = 0; p < 2; p++) m->active[p] = m->ready[p] = 1, m->pick[p] = (s16)session_cell_find_in(&s_content, ids[p], g), m->game[p] = (u8)g;
    s32 stage = -1;
    bool exact = false;   // (a label that is the name itself wins over one that only has it: Ultimate's "FINAL DEST." over "FINAL DEST. BF")
    for (s32 i = 0; i < s_content.nstages && !exact; i++)
        if (s_content.stages[i].game == g && s_content.stages[i].ok && (g == MGAME_MELEE && !s_stage ? strstr(s_content.stages[i].label, "FINAL") != NULL : label_has(s_content.stages[i].label, want)))
            stage = i, exact = g != MGAME_MELEE && label_has(want, s_content.stages[i].label);
    m->stage = (s8)(stage >= 0 ? stage : s_content.default_stage[g]);
    m->stocks = 99;
    MatchDesc d = fsession_desc_from_menus(fs);
    fsession_start_loading(fs, &d);
    for (s32 i = 0; i < 400 && fs->st.phase != SESSION_MATCH; i++) {
        MatchKey k;
        if (fsession_pending_key(fs, &k)) asset_cache_get(&s_cache, &k, true);
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++)
            if (fsession_barrier_waiting(fs)) in[p] = pad_sys(PAD_SYS_READY);
        fsession_step(fs, in);
    }
    return fs;
}

// The BLOB's pick (research/ui/rhythm_fight.md §13) on the live match's game sounds, as the app's audio makes it (main.c rf_blob_shape: each
// game sound event through rhythmfight_blob_pick): the contacts given a sound; again with every id changed (the live match choosing other
// sounds than the lookahead saw: the fallback by place); and again with each pick's sound never starting (the fallback by time only).
typedef struct BlobSink {
    RhythmFight *rf;
    RfBlobState st, st_x, st_d;
    u32 picked[512], npicked, fallbacks, picked_x[512], npicked_x, picked_d[512], npicked_d;
} BlobSink;

static void blob_event(void *user, const SimEvent *ev)
{
    BlobSink *b = user;
    u32 id, flags;
    if (!rhythmfight_sfx(b->rf, ev->kind, ev->args, ev->nargs, &id, &flags)) return;   // (the game's sound effect: its id and flags)
    u64 target;
    const s32 k = rhythmfight_blob_pick(b->rf, ev->tick, id, flags, &b->st, &target);
    if (k && b->npicked < 512) b->picked[b->npicked++] = (u32)(b->st.done - 1), b->fallbacks += k == 2;
    if (rhythmfight_blob_pick(b->rf, ev->tick, id ^ 0x40000000u, flags, &b->st_x, &target) && b->npicked_x < 512) b->picked_x[b->npicked_x++] = (u32)(b->st_x.done - 1);
    const RfBlobState keep = b->st_d;
    const s32 kd = rhythmfight_blob_pick(b->rf, ev->tick, id, flags, &b->st_d, &target);
    if (kd == 1) b->st_d = keep;   // (the pick: as if it never started)
    else if (kd && b->npicked_d < 512) b->picked_d[b->npicked_d++] = (u32)(b->st_d.done - 1);
}

static bool has(const u32 *v, u32 n, u32 x)
{
    for (u32 i = 0; i < n; i++)
        if (v[i] == x) return true;
    return false;
}

typedef struct Run {
    RfStats st;
    u64 hash;
    u32 blobs, blob_fallbacks, blobs_x, blobs_d;   // the played contacts (dodges too) given a blob sound; of those, by the fallback; with other ids; with no pick starting
    u32 nex, contacts, on_target, off_target, after_last;
    s32 min_spacing;   // the shortest contact-to-contact spacing among landed contacts (ticks)
    double ms;
    // standing still: fighter-ticks with a neutral pad in Wait (on the ground, out of hitlag), between the first target and the last
    // (`still` of `span`) and the longest such run; after the last target (`still_after` of `span_after`)
    u32 still, span, still_after, span_after, still_run;
} Run;

// The studio's way (rhstudio.cpp lv_fight_*): the match runs until the conductor has started (its tables measured) with no targets, then the
// song "starts" `lead_ms` before its 0: the note at song ms x is match tick origin + round(x * 0.06), origin = the match tick at song tick 0.
// Steps until `tail` ticks after the last note. `song_ticks` are the notes' song ticks (unmerged; the conductor merges with `gap`).
static void run(const u32 *song_ticks, u32 n, s32 gap, u32 seed, double lead_ms, s32 tail, bool report, bool log, Run *out)
{
    memset(out, 0, sizeof *out);
    out->min_spacing = 1 << 30;
    FSession *fs = make_match(s_f1 ? s_f1 : s_game->f1, s_f2 ? s_f2 : s_game->f2, seed);
    RfConfig cfg = { .bpm = 120.0F, .pack_params = true, .pack_turbo = true, .list = true, .seed = seed, .filler = s_filler, .budget_ms = s_budget_ms };
    RhythmFight *rf = rhythmfight_create(&cfg);
    PadFrame in[SESSION_MAX_PLAYERS];
    for (s32 i = 0; i < 2000 && fs->st.phase == SESSION_MATCH && !rhythmfight_running(rf); i++) {
        memset(in, 0, sizeof in);
        rhythmfight_step(rf, fs, in);
        fsession_step(fs, in);
    }
    const s64 origin = (s64)fs->sim.world.tick - 1 + (s64)floor(lead_ms * 0.06);
    u32 *tk = malloc(sizeof *tk * (n ? n : 1)), last = 0;
    for (u32 i = 0; i < n; i++) tk[i] = (u32)(origin + (s64)song_ticks[i]), last = tk[i] > last ? tk[i] : last;
    rhythmfight_set_targets(rf, tk, n, gap);
    RfBlow bl[RF_BLOWS];
    const u32 nbl = s_contests ? s_nblow : 0;
    for (u32 k = 0; k < nbl; k++) {
        bl[k] = s_blow[k];
        bl[k].finalize = (u32)(origin + (s64)s_blow[k].finalize), bl[k].blow = (u32)(origin + (s64)s_blow[k].blow);
        if (bl[k].blow > last) last = bl[k].blow;
    }
    if (nbl) rhythmfight_set_blows(rf, bl, nbl);
    u32 *mt = malloc(sizeof *mt * (n ? n : 1));
    memcpy(mt, tk, sizeof *mt * n);
    for (u32 i = 1; i < n; i++)   // (sorted for the merge, as the conductor does)
        for (u32 k = i; k > 0 && mt[k - 1] > mt[k]; k--) { const u32 t = mt[k]; mt[k] = mt[k - 1], mt[k - 1] = t; }
    const u32 nt = rhythmfight_merge_targets(mt, n, gap > 0 ? gap : RF_MERGE_GAP, mt, NULL);
    static BlobSink bs;
    memset(&bs, 0, sizeof bs);
    bs.rf = rf;
    fs->present[FSESSION_PRESENT_AUDIO].event = blob_event, fs->present[FSESSION_PRESENT_AUDIO].user = &bs;
    const double t0 = now_ms();
    const u32 first = nt ? mt[0] : 0;
    u32 run_len[2] = { 0, 0 };
    while (fs->st.phase == SESSION_MATCH && (s64)fs->sim.world.tick <= (s64)last + tail) {
        memset(in, 0, sizeof in);
        for (u32 k = 0; k < nbl; k++)   // (the mode's decision at the finalize tick)
            if (fs->sim.world.tick == bl[k].finalize) rhythmfight_blow_winner(rf, k, s_tie ? -1 : (s32)((seed + k) % 2));
        rhythmfight_step(rf, fs, in);
        const u64 T = fs->sim.world.tick;
        fsession_step(fs, in);
        if (s_wait_ms > 0.0F && rhythmfight_idle_begin(rf)) {   // (the display's wait: the planner's idle turn)
            const struct timespec ts = { 0, (long)(s_wait_ms * 1e6F) };
            nanosleep(&ts, NULL);
            rhythmfight_idle_end(rf);
        }
        if (s_render_ms >= 0.0F) {   // (a vsynced frame: the render, then the swap's wait to the next refresh)
            static double next;
            const double t = now_ms();
            if (next < t - 1000.0 / 60.0 || next == 0.0) next = t;   // (a frame over its refresh: the next one from now, as a missed vblank)
            next += 1000.0 / 60.0;
            const struct timespec rs = { 0, (long)(s_render_ms * 1e6F) };
            nanosleep(&rs, NULL);
            const double work = now_ms() - s_frame_t0;
            if (s_frame_t0 > 0.0 && work > s_frame_max) s_frame_max = work;
            if (s_frame_t0 > 0.0 && work > 1000.0 / 60.0) s_frames_over++;
            const double w = next - now_ms();
            if (w > 0.0) {
                const bool on = rhythmfight_idle_begin(rf);
                const struct timespec ws = { 0, (long)(w * 1e6) };
                nanosleep(&ws, NULL);
                if (on) rhythmfight_idle_end(rf);
            }
            s_frame_t0 = now_ms();
        }
        for (s32 p = 0; p < 2; p++) {   // (standing still: the pad neutral, the fighter in Wait after the step)
            const Entity *e = player_active_c(&fs->sim.world, p);
            const PadFrame *f = &in[p];
            const bool still = e && !f->buttons && !f->sx && !f->sy && !f->cx && !f->cy && !f->l && !f->r && s_game->is_wait(e) && e->situation == SM_GROUND && e->fighter.hitlag == 0;
            run_len[p] = still ? run_len[p] + 1 : 0;
            if (T >= first && T <= last) {
                out->span++, out->still += still;
                if (run_len[p] > out->still_run) out->still_run = run_len[p];
            } else if (T > last) out->span_after++, out->still_after += still;
        }
    }
    out->ms = now_ms() - t0;
    if (s_render_ms >= 0.0F) printf("  vsync frames: the longest frame's work %.1f ms, %u frames past their refresh\n", s_frame_max, (unsigned)s_frames_over);
    memset(in, 0, sizeof in);
    rhythmfight_step(rf, fs, in);   // (the last tick observed)
    out->st = *rhythmfight_stats(rf);
    if (report) rhythmfight_report(rf, stdout, log);
    const RfExchange *x = rhythmfight_exchanges(rf, &out->nex);
    u64 h = 1469598103934665603ull;
    s64 prev = -1;
    for (u32 i = 0; i < out->nex; i++) {
        h = (h ^ x[i].beat) * 1099511628211ull;
        h = (h ^ (u32)(s32)x[i].offset) * 1099511628211ull;
        h = (h ^ (u32)(x[i].kind | x[i].seen << 4 | x[i].move_a << 8 | x[i].move_d << 16 | x[i].attacker << 24)) * 1099511628211ull;
        if (x[i].idle || x[i].offset == RF_NO_CONTACT) continue;
        out->contacts++;
        const u32 pc = (u32)((s64)x[i].beat - x[i].lead);   // (the planned contact: the blob's)
        out->blobs += has(bs.picked, bs.npicked, pc), out->blobs_x += has(bs.picked_x, bs.npicked_x, pc), out->blobs_d += has(bs.picked_d, bs.npicked_d, pc);
        const u32 c = x[i].contact;
        bool hit = false;
        for (u32 k = 0; k < nt && !hit; k++) hit = mt[k] == c;
        for (u32 k = 0; k < nbl && !hit; k++) hit = bl[k].blow == c;   // (a critical blow's tick is a target too)
        out->on_target += hit && x[i].offset == 0, out->off_target += !hit || x[i].offset != 0;
        out->after_last += c > mt[nt ? nt - 1 : 0];
        if (prev >= 0 && (s32)(c - prev) < out->min_spacing) out->min_spacing = (s32)(c - prev);
        prev = c;
    }
    out->hash = h;
    out->blob_fallbacks = bs.fallbacks;
    fs->present[FSESSION_PRESENT_AUDIO].event = NULL;
    rhythmfight_destroy(rf);
    free(tk), free(mt);
    fsession_free(fs);
    free(fs);
}

static void print_blows(const RfStats *s)
{
    printf("  critical blows: %u areas (%u won, %u tied); %u due, %u landed on their tick; %u targets dropped for them; planning took up to %u ticks (%u late)\n", (unsigned)s->blows,
           (unsigned)s->blows_won, (unsigned)s->blows_tied, (unsigned)s->blows_due, (unsigned)s->blows_landed, (unsigned)s->blow_dropped, (unsigned)s->blow_plan_max, (unsigned)s->blow_late);
    printf("   ");
    for (u32 k = 0; k < s->blows && k < 8; k++) printf(" [%u: %s at %u%%]", (unsigned)k, s->blow_move[k] == RF_NO_MOVE ? "-" : rhythmfight_move_name(s->blow_move[k]), (unsigned)s->blow_pct[k]);
    printf("\n");
}

static bool load_chart(const char *path, u32 **ticks, u32 *n)
{
    static RhChart c;
    char err[256];
    if (rh_chart_load(&c, path, err, sizeof err)) {
        printf("FAIL: %s: %s\n", path, err);
        return false;
    }
    *ticks = malloc(sizeof **ticks * (c.nnote ? c.nnote : 1));
    *n = 0;
    for (s32 i = 0; i < c.nnote; i++) (*ticks)[(*n)++] = (u32)(s32)lround(c.note[i].ms * 0.06);   // (the studio's: rhstudio.cpp lv_build)
    s_nblow = 0;
    for (s32 i = 0; i < c.ncontest && i < RF_BLOWS; i++)
        s_blow[s_nblow++] = (RfBlow){ (u32)lround(c.contest[i].finalize_ms * 0.06), (u32)lround(c.contest[i].blow_ms * 0.06), c.contest[i].ko };
    return true;
}

// Melee's checks (the conductor's first game: these numbers are the table's byte-identical baseline): data/rhythm/fight_test.toml with Fox vs
// Marth on Final Destination, then data/rhythm/contest_test.toml's critical blows
static void melee_checks(void)
{
    s_game = &rf_game_melee;
    u32 *t = NULL, n = 0;
    if (!load_chart(SM_SOURCE_DIR "/data/rhythm/fight_test.toml", &t, &n)) return;
    Run a, b;
    run(t, n, 0, 7, 3000.0, 60, true, false, &a);
    run(t, n, 0, 7, 3000.0, 60, false, false, &b);
    printf("  test chart: %u notes -> %u targets (%u merged); %u due: %u landed, %u missed; contacts %u (%u off their target), %.0f ms\n", (unsigned)a.st.notes,
           (unsigned)a.st.targets, (unsigned)a.st.merged, (unsigned)a.st.due, (unsigned)a.st.landed, (unsigned)a.st.targets_missed, (unsigned)a.contacts, (unsigned)a.off_target, a.ms);
    CHECK(a.st.notes == n && a.st.targets > 0 && a.st.merged == a.st.notes - a.st.targets && a.st.merged >= 20, "the chart's notes merged into targets (chords, runs and near-chords: >= 20 merged)");
    CHECK(a.st.due == a.st.targets, "every target's tick passed");
    CHECK(a.contacts > 0 && a.off_target == 0 && a.on_target == a.contacts, "every contact landed exactly on its planned tick, and that tick is a (merged) target");
    CHECK(a.st.landed * 100 >= a.st.due * 85, "most targets landed (>= 85%%: %u of %u)", (unsigned)a.st.landed, (unsigned)a.st.due);
    CHECK(a.after_last == 0, "nothing planned past the last target");
    CHECK(a.st.checksum_miss == 0 && a.st.plan_miss == 0, "the lookahead matched the live sim at every exchange's start; no plan missed its tick");
    CHECK(a.st.repositions == 0, "no last-resort repositioning (the rest and the skips keep the fighters on the stage)");
    CHECK(a.hash == b.hash && a.st.landed == b.st.landed, "the same seed gives the same exchange log");
    printf("  blob sounds: %u of %u contacts (%u by the fallback); with every sound id changed %u; with each pick never starting %u (the fallback by time)\n",
           (unsigned)a.blobs, (unsigned)a.contacts, (unsigned)a.blob_fallbacks, (unsigned)a.blobs_x, (unsigned)a.blobs_d);
    CHECK(a.blobs == a.contacts, "every contact, a dodge too, has its blob sound (rhythmfight_blob_pick on the live match's sounds: no note is silent)");
    CHECK(a.blobs_x == a.contacts, "with every sound id changed (the live match's sounds not the lookahead's), every contact still has one (the sound in the pick's place)");
    free(t);

    // contest areas (research/ui/rhythm_fight.md §15): the winner decided at each finalize tick, its blow on its tick
    if (!load_chart(SM_SOURCE_DIR "/data/rhythm/contest_test.toml", &t, &n)) return;
    s_contests = true;
    u32 due = 0, landed = 0, won = 0, notes_due = 0, notes_landed = 0, off = 0, miss = 0, nb = 0;
    for (u32 sd = 1; sd <= 3; sd++) {
        Run r;
        run(t, n, 0, sd, 3000.0, 60, false, false, &r);
        due += r.st.blows_due, landed += r.st.blows_landed, won += r.st.blows_won, nb += r.st.blows;
        notes_due += r.st.due, notes_landed += r.st.landed, off += r.off_target, miss += r.st.checksum_miss;
        print_blows(&r.st);
    }
    CHECK(nb == 9 && won == 9 && due == 9, "contest areas: three a run, each with its winner at the finalize tick, each blow's tick passed");
    CHECK(landed >= 7, "the winner's blow landed on its tick in most areas (%u of %u over seeds 1-3)", (unsigned)landed, (unsigned)due);
    CHECK(off == 0 && miss == 0, "no contact off its planned tick, no checksum miss with the blows (the loser's percent patched live as planned)");
    CHECK(notes_landed * 100 >= notes_due * 75, "the other targets still land (>= 75%%, the KO's revival costs a few: %u of %u)", (unsigned)notes_landed, (unsigned)notes_due);
    s_tie = true;
    Run r;
    run(t, n, 0, 1, 3000.0, 60, false, false, &r);
    CHECK(r.st.blows_tied == 3 && r.st.blows_landed == 0 && r.st.blows_due == 0, "a tie in every area: no blow at all");
    CHECK(r.off_target == 0 && r.st.landed * 100 >= r.st.due * 80, "with no blows the chart still plays (%u of %u targets)", (unsigned)r.st.landed, (unsigned)r.st.due);
    s_tie = s_contests = false;
    free(t);
}

// Another game's checks (research/ui/rhythm_fight.md §16: what a new game's table must hold): the test chart with the game's default pair on its
// stage. Every contact on its planned tick and that tick a target; the lookahead matching the live sim; the same seed, the same log; a blob
// for every contact; at least `want` % of the targets landed (the game's own bar: SSB64 has no act-out rules, so fewer notes are reachable).
static void game_checks(const RfGameOps *g, s32 want)
{
    s_game = g;
    u32 *t = NULL, n = 0;
    if (!load_chart(SM_SOURCE_DIR "/data/rhythm/fight_test.toml", &t, &n)) return;
    Run a, b;
    run(t, n, 0, 7, 3000.0, 60, false, false, &a);
    run(t, n, 0, 7, 3000.0, 60, false, false, &b);
    printf("  %s (%s vs %s, %s): %u targets, %u due: %u landed, %u missed; contacts %u (%u off their target), checksum misses %u, teleports %u, %.0f ms\n", g->name,
           s_f1 ? s_f1 : g->f1, s_f2 ? s_f2 : g->f2, g->stage_label, (unsigned)a.st.targets, (unsigned)a.st.due, (unsigned)a.st.landed, (unsigned)a.st.targets_missed,
           (unsigned)a.contacts, (unsigned)a.off_target, (unsigned)a.st.checksum_miss, (unsigned)a.st.repositions, a.ms);
    CHECK(a.contacts > 0 && a.off_target == 0 && a.on_target == a.contacts, "%s: every contact landed exactly on its planned tick, and that tick is a target", g->name);
    CHECK(a.st.landed * 100 >= a.st.due * (u32)want, "%s: at least %d%% of the targets landed (%u of %u)", g->name, (int)want, (unsigned)a.st.landed, (unsigned)a.st.due);
    CHECK(a.st.checksum_miss == 0 && a.st.plan_miss == 0, "%s: the lookahead matched the live sim at every exchange's start", g->name);
    CHECK(a.hash == b.hash && a.st.landed == b.st.landed, "%s: the same seed gives the same exchange log", g->name);
    CHECK(a.blobs == a.contacts, "%s: every contact has its blob sound (%u of %u)", g->name, (unsigned)a.blobs, (unsigned)a.contacts);
    free(t);
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    const char *chart = NULL;
    s32 gap = 0, seeds = 3;
    u32 seed = 7;
    bool log = false, gaps = false;
    s_game = &rf_game_melee;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--chart") && i + 1 < argc) { chart = argv[++i]; continue; }
        if (!strcmp(argv[i], "--gap") && i + 1 < argc) { gap = atoi(argv[++i]); continue; }
        if (!strcmp(argv[i], "--seed") && i + 1 < argc) { seed = (u32)atoi(argv[++i]); continue; }
        if (!strcmp(argv[i], "--seeds") && i + 1 < argc) { seeds = atoi(argv[++i]); continue; }
        if (!strcmp(argv[i], "--fighters") && i + 2 < argc) { s_f1 = argv[++i], s_f2 = argv[++i]; continue; }
        if (!strcmp(argv[i], "--game") && i + 1 < argc) {
            const RfGameOps *g = rf_game_ops_mgame(gamedata_parse_game(argv[++i]));
            if (!g) return printf("FAIL: the rhythm fight doesn't play %s (rf_games.c)\n", argv[i]), 1;
            s_game = g;
            continue;
        }
        if (!strcmp(argv[i], "--stage") && i + 1 < argc) { s_stage = argv[++i]; continue; }
        if (!strcmp(argv[i], "--log")) { log = true; continue; }
        if (!strcmp(argv[i], "--budget-ms") && i + 1 < argc) { s_budget_ms = (f32)atof(argv[++i]); continue; }
        if (!strcmp(argv[i], "--display-wait") && i + 1 < argc) { s_wait_ms = (f32)atof(argv[++i]); continue; }
        if (!strcmp(argv[i], "--vsync") && i + 1 < argc) { s_render_ms = (f32)atof(argv[++i]); continue; }
        if (!strcmp(argv[i], "--idle")) { s_filler = -1; continue; }
        if (!strcmp(argv[i], "--filler")) { s_filler = 1; continue; }
        if (!strcmp(argv[i], "--gaps")) { gaps = true; continue; }
        if (!strcmp(argv[i], "--contests")) { s_contests = true; continue; }
        if (!strcmp(argv[i], "--tie")) { s_contests = s_tie = true; continue; }
        gamedata_arg(&paths, argc, argv, &i);
    }
    const bool checks = !chart && !gaps;
    if (checks) merge_checks();
    u32 want = 0, ngames;   // (the checks: every game the fight plays; one run: its game)
    const RfGameOps *const *list = rf_game_list(&ngames);
    for (u32 i = 0; i < ngames; i++)
        if (checks || list[i] == s_game) want |= 1u << list[i]->mgame;
    const u32 games = gamedata_open(&paths, want);
    if (!checks && !(games & (1u << s_game->mgame))) return printf("FAIL: no %s data\n", s_game->name), 1;
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) || (games && session_content_load(&s_content, &s_manifest, games, err, sizeof err))) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    if (gaps) {   // uniform target lists, merging off (gap 1): how close can the conductor chain contacts?
        printf("%s vs %s, uniform targets (40 of them, merging off), %d seeds from %u\n", s_f1 ? s_f1 : s_game->f1, s_f2 ? s_f2 : s_game->f2, (int)seeds, (unsigned)seed);
        for (s32 g = 8; g <= 30; g += g < 20 ? 1 : 2) {
            u32 t[40];
            for (u32 i = 0; i < 40; i++) t[i] = 60 + (u32)g * i;
            u32 due = 0, landed = 0, missed = 0, nex = 0, off = 0;
            s32 mins = 1 << 30;
            for (s32 sd = 0; sd < seeds; sd++) {
                Run r;
                run(t, 40, 1, seed + (u32)sd, 3000.0, 30, false, false, &r);
                due += r.st.due, landed += r.st.landed, missed += r.st.targets_missed, nex += r.st.exchanges, off += r.off_target;
                if (r.min_spacing < mins) mins = r.min_spacing;
            }
            printf("  every %2d ticks (%5.1f ms, %5.1f BPM): landed %3u of %3u (%5.1f%%), missed %3u, contacts off their target %u, shortest spacing %d\n", (int)g, g * 1000.0 / 60.0,
                   3600.0 / g, (unsigned)landed, (unsigned)due, due ? 100.0 * landed / due : 0.0, (unsigned)missed, (unsigned)off, (int)mins);
        }
        return 0;
    }
    if (chart) {   // one chart's numbers (only parsed: the file is never written)
        u32 *t = NULL, n = 0;
        if (!load_chart(chart, &t, &n)) return 1;
        Run r;
        run(t, n, gap, seed, 3000.0, 30, true, log, &r);
        printf("  %s: %u notes -> %u targets (%u merged, gap %d); %u due: %u landed, %u missed (%.1f%% landed); contacts %u, off their target %u; %.2f ms a tick\n", chart, (unsigned)r.st.notes,
               (unsigned)r.st.targets, (unsigned)r.st.merged, (int)r.st.merge_gap, (unsigned)r.st.due, (unsigned)r.st.landed, (unsigned)r.st.targets_missed,
               r.st.due ? 100.0 * r.st.landed / r.st.due : 0.0, (unsigned)r.contacts, (unsigned)r.off_target, r.ms / ((double)r.st.ticks + 1e-9));
        printf("  standing still (pad neutral, in Wait): %.1f%% of fighter-ticks from the first target to the last, longest %u ticks; %.1f%% after the last\n",
               r.span ? 100.0 * r.still / r.span : 0.0, (unsigned)r.still_run, r.span_after ? 100.0 * r.still_after / r.span_after : 0.0);
        if (s_contests) print_blows(&r.st);
        free(t);
        return 0;
    }
    // the checks, game by game (a game whose data isn't open SKIPs)
    if (s_content.games & (1u << MGAME_MELEE)) melee_checks();
    else printf("SKIP: no Melee disc (Melee's conductor checks)\n");
    static const struct { const RfGameOps *g; s32 want; } kOthers[] = {
        { &rf_game_ssb64, 75 },
        { &rf_game_brawl, 75 },
        { &rf_game_sm4sh, 80 },
        { &rf_game_ultimate, 75 },
    };   // (each game's landed bar: §16)
    for (size_t i = 0; i < sizeof kOthers / sizeof kOthers[0]; i++) {
        if (s_content.games & (1u << kOthers[i].g->mgame)) game_checks(kOthers[i].g, kOthers[i].want);
        else printf("SKIP: no %s data (its conductor checks)\n", kOthers[i].g->name);
    }
    printf(s_fails ? "FAILED (%d)\n" : "PASSED\n", s_fails);
    return s_fails != 0;
}
