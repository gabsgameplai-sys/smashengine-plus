// frontend_rhythmfight — the rhythm fight's conductor (rhythmfight.h) on Melee: two fighters trading normals on Final Destination, a contact
// planned onto every beat. SKIPs without the Melee disc.
//
//   frontend_rhythmfight                     the checks: at 120 BPM with the mode's rules and pack (seed 7, 2400 ticks), every played exchange's
//                                            live contact is on its planned beat tick, a contact on most beats (RF_TEST_RATE %), the kinds the
//                                            conductor picks show up as planned (hits, trades, clanks, shields, spot dodges, rolls), the lookahead
//                                            matches the live sim (no checksum miss), a quarter of the exchanges aerial, no last-resort repositioning and no position jump (the
//                                            fighters move to each other), the same seed gives the same exchange log twice, and with peak
//                                            alignment (a synthetic 40 ms lead for every sound) the contacts move 2 ticks before the beat and land there
//   frontend_rhythmfight --bpm B [--ticks N] [--seed S] [--every N] [--rules MASK] [--hitstun F] [--no-params] [--no-turbo] [--groups MASK]
//                        [--kinds MASK] [--fighters A B] [--align] [--log]   one run's report
//   frontend_rhythmfight --rate [--seeds N] [--ticks N]               90 / 120 / 150 BPM summed over the seeds: the every-beat rate, bars, kinds, approaches
//   frontend_rhythmfight --ablate [--bpm B] [--seeds N] [--ticks N]   the same with each air param and act-out rule off, the params off, Turbo off, and everything off
//   frontend_rhythmfight --heal-curve [--bpm B] [--seeds N]           the same at heal limits 20..150 %
//   (any of them: --fighters A B; --heal PCT, --air MASK, --air-jumps N, --air-speed X, --air-friction X, --kb X set the run's air params / heal limit)
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "fsession.h"
#include "gamedata.h"
#include "melee_game.h"
#include "rhythmfight.h"

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static const char *s_f1 = "fox", *s_f2 = "marth";
#define RF_TEST_RATE 85   // the every-beat rate the check wants at 120 BPM (percent of the beats)
#define RF_TEST_RATE_S "85"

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

// A local Melee match: P1 `f1`, P2 `f2` on Final Destination, stocks many, no countdown; stepped to its first match tick.
static FSession *make_match(const char *f1, const char *f2, u32 seed)
{
    FSession *fs = calloc(1, sizeof *fs);
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;
    fsession_init(fs, &s_content, (FSessionAssets){ get_assets, &s_cache }, seed);
    fsession_set_room(fs, 3);
    MenuState *m = &fs->st.menus;
    const char *ids[2] = { f1, f2 };
    for (s32 p = 0; p < 2; p++) m->active[p] = m->ready[p] = 1, m->pick[p] = (s16)session_cell_find_in(&s_content, ids[p], MGAME_MELEE), m->game[p] = MGAME_MELEE;
    s32 stage = -1;
    for (s32 i = 0; i < s_content.nstages; i++)
        if (s_content.stages[i].game == MGAME_MELEE && s_content.stages[i].ok && strstr(s_content.stages[i].label, "FINAL")) stage = i;
    m->stage = (s8)(stage >= 0 ? stage : s_content.default_stage[MGAME_MELEE]);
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

// Runs the conductor over `ticks` match ticks; returns the exchange log's hash. teleports: a fighter's position jumping more than 25 units in a
// tick without a repositioning reset on that tick.
static u32 s_hits, s_hit_sounds;   // (the last run's played hits, trades, clanks and shields, and those with a hit sound: rhythmfight_hit_sound)

static u64 run(const RfConfig *cfg, s32 ticks, bool report, bool log, RfStats *out, s32 *teleports)
{
    FSession *fs = make_match(s_f1, s_f2, cfg->seed);
    RhythmFight *rf = rhythmfight_create(cfg);
    if (cfg->align_peaks)   // (a synthetic lead table: every Melee common sound id peaks 40 ms after its tick, so an aligned contact is 2 ticks early)
        for (u32 id = 0; id < 400; id++) rhythmfight_set_sound(rf, id, 40.0F, 0.5F);
    const double t0 = now_ms();
    f32 px[2] = { 0, 0 };
    bool have = false;
    s32 tele = 0;
    for (s32 i = 0; i < ticks && fs->st.phase == SESSION_MATCH; i++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        rhythmfight_step(rf, fs, in);
        const bool moved = rhythmfight_repositioned(rf);
        fsession_step(fs, in);
        const Entity *a = player_active_c(&fs->sim.world, 0), *b = player_active_c(&fs->sim.world, 1);
        if (a && b) {
            const f32 nx[2] = { a->posture.pos.x, b->posture.pos.x };
            for (s32 k = 0; k < 2; k++)
                if (have && !moved && fabsf(nx[k] - px[k]) > 25.0F) {
                    tele++;
                    if (getenv("RF_DEBUG")) fprintf(stderr, "teleport: port %d at match tick %llu: %.1f -> %.1f\n", (int)k, (unsigned long long)fs->sim.world.tick, (double)px[k], (double)nx[k]);
                }
            px[0] = nx[0], px[1] = nx[1], have = true;
        }
    }
    const double ms = now_ms() - t0;
    if (report) {
        rhythmfight_report(rf, stdout, log);
        printf("  (%d ticks in %.0f ms: %.2f ms a tick for everything)\n", (int)ticks, ms, ms / ticks);
    }
    u32 n = 0;
    const RfExchange *x = rhythmfight_exchanges(rf, &n);
    u64 hash = 1469598103934665603ull;
    s_hits = s_hit_sounds = 0;
    for (u32 i = 0; i < n; i++) {
        if (x[i].offset != RF_NO_CONTACT && !x[i].idle && x[i].kind != RFK_SPOT && x[i].kind != RFK_ROLL) s_hits++, s_hit_sounds += x[i].hit_sfx != 0;
        hash = (hash ^ x[i].beat) * 1099511628211ull;
        hash = (hash ^ (u32)(s32)x[i].offset) * 1099511628211ull;
        hash = (hash ^ (u32)(x[i].kind | x[i].seen << 4 | x[i].move_a << 8 | x[i].move_d << 16 | x[i].attacker << 24)) * 1099511628211ull;
    }
    if (out) *out = *rhythmfight_stats(rf);
    if (teleports) *teleports = tele;
    rhythmfight_destroy(rf);
    fsession_free(fs);
    free(fs);
    return hash;
}

// sums a run's rates into an aggregate (the --rate and --ablate tables)
static void add_stats(RfStats *s, const RfStats *o, s32 tele)
{
    s->beats += o->beats, s->beats_hit += o->beats_hit, s->exchanges += o->exchanges, s->on_plan += o->on_plan, s->fallbacks += o->fallbacks;
    s->missed += o->missed, s->idle += o->idle, s->checksum_miss += o->checksum_miss, s->repositions += o->repositions, s->percent_resets += o->percent_resets;
    s->teleports += (u32)tele;
    for (s32 k = 0; k < 5; k++) s->bars[k] += o->bars[k];
    for (s32 k = 0; k < RF_MOVEMENTS; k++) s->by_mov[k] += o->by_mov[k];
    s->launches += o->launches, s->lost_launch += o->lost_launch, s->lost_other += o->lost_other, s->chased += o->chased, s->aerials += o->aerials, s->air_contacts += o->air_contacts;
    for (s32 k = 0; k < RFK_COUNT; k++) s->by_kind[k] += o->by_kind[k], s->seen_ok[k] += o->seen_ok[k];
    s->gap_sum += o->gap_sum, s->travel_sum += o->travel_sum;
    s->plans += o->plans, s->rollout_ticks += o->rollout_ticks;
}

static void print_row(const char *label, const RfStats *s, double ms_tick)
{
    printf("%-22s %4u/%4u (%5.1f%%) | 4/4 %3u 3/4 %3u 2/4 %3u 1/4 %3u 0/4 %3u | exch %3u on plan %3u | fb %3u missed %3u idle %3u | launch %3u lost %3u/%3u chased %3u aerial %3u (%2.0f%%) air %3u | tele %u resets %u csum %u | %.0f rt/plan %.2f ms/tick\n", label,
           (unsigned)s->beats_hit, (unsigned)s->beats, s->beats ? 100.0 * s->beats_hit / s->beats : 0.0, (unsigned)s->bars[4], (unsigned)s->bars[3], (unsigned)s->bars[2],
           (unsigned)s->bars[1], (unsigned)s->bars[0], (unsigned)s->exchanges, (unsigned)s->on_plan, (unsigned)s->fallbacks, (unsigned)s->missed, (unsigned)s->idle,
           (unsigned)s->launches, (unsigned)s->lost_launch, (unsigned)s->lost_other, (unsigned)s->chased, (unsigned)s->aerials, s->exchanges ? 100.0 * s->aerials / s->exchanges : 0.0, (unsigned)s->air_contacts,
           (unsigned)(s->repositions + s->teleports), (unsigned)s->percent_resets, (unsigned)s->checksum_miss, s->plans ? (double)s->rollout_ticks / s->plans : 0.0, ms_tick);
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    RfConfig cfg = { .bpm = 120.0F, .pack_params = true, .pack_turbo = true, .seed = 7 };
    s32 ticks = 2400, seeds = 1;
    bool log = false, rate = false, custom = false, ablate = false, bpm_given = false, heal_curve = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--bpm") && i + 1 < argc) { custom = bpm_given = true; cfg.bpm = (f32)atof(argv[++i]); continue; }
        if (!strcmp(argv[i], "--ticks") && i + 1 < argc) { ticks = atoi(argv[++i]); continue; }
        if (!strcmp(argv[i], "--every") && i + 1 < argc) { cfg.every = atoi(argv[++i]); continue; }
        if (!strcmp(argv[i], "--kinds") && i + 1 < argc) { cfg.kinds = (u32)strtoul(argv[++i], NULL, 0); continue; }
        if (!strcmp(argv[i], "--rules") && i + 1 < argc) { cfg.rules = (u32)strtoul(argv[++i], NULL, 0); if (!cfg.rules) cfg.rules = RFR_NONE; continue; }
        if (!strcmp(argv[i], "--hitstun") && i + 1 < argc) { cfg.hitstun_from = atoi(argv[++i]); continue; }
        if (!strcmp(argv[i], "--seed") && i + 1 < argc) { cfg.seed = (u32)atoi(argv[++i]); continue; }
        if (!strcmp(argv[i], "--fighters") && i + 2 < argc) { s_f1 = argv[++i], s_f2 = argv[++i]; continue; }
        if (!strcmp(argv[i], "--no-params")) { cfg.pack_params = false; continue; }
        if (!strcmp(argv[i], "--no-turbo")) { cfg.pack_turbo = false; continue; }
        if (!strcmp(argv[i], "--align")) { cfg.align_peaks = true; continue; }
        if (!strcmp(argv[i], "--log")) { custom = log = true; continue; }
        if (!strcmp(argv[i], "--rate")) { rate = true; continue; }
        if (!strcmp(argv[i], "--ablate")) { ablate = true; continue; }
        if (!strcmp(argv[i], "--seeds") && i + 1 < argc) { seeds = atoi(argv[++i]); continue; }
        if (!strcmp(argv[i], "--groups") && i + 1 < argc) { cfg.pack_groups = (u32)atoi(argv[++i]); continue; }
        if (!strcmp(argv[i], "--heal") && i + 1 < argc) { cfg.heal_pct = (f32)atof(argv[++i]); continue; }
        if (!strcmp(argv[i], "--air") && i + 1 < argc) { cfg.air = (u32)strtoul(argv[++i], NULL, 0); if (!cfg.air) cfg.air = RFA_NONE; continue; }
        if (!strcmp(argv[i], "--air-jumps") && i + 1 < argc) { cfg.air_jumps = atoi(argv[++i]); continue; }
        if (!strcmp(argv[i], "--air-speed") && i + 1 < argc) { cfg.air_speed = (f32)atof(argv[++i]); continue; }
        if (!strcmp(argv[i], "--air-friction") && i + 1 < argc) { cfg.air_friction = (f32)atof(argv[++i]); continue; }
        if (!strcmp(argv[i], "--kb") && i + 1 < argc) { cfg.kb = (f32)atof(argv[++i]); continue; }
        if (!strcmp(argv[i], "--aerial-bias") && i + 1 < argc) { cfg.aerial_bias = (f32)atof(argv[++i]); continue; }
        if (!strcmp(argv[i], "--heal-curve")) { heal_curve = true; continue; }
        gamedata_arg(&paths, argc, argv, &i);
    }
    u32 games = gamedata_open(&paths, 1u << MGAME_MELEE);
    if (!(games & (1u << MGAME_MELEE))) {
        printf("SKIP: no Melee disc\n");
        return 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
        session_content_load(&s_content, &s_manifest, games, err, sizeof err) || !(s_content.games & (1u << MGAME_MELEE))) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    if (rate || ablate || heal_curve) {
        static const f32 bpms[] = { 90, 120, 150 };
        // (heal: 0 keeps the run's; air: 0 keeps the run's)
        static const struct { const char *name; u32 rules; bool params, turbo; u32 air; f32 heal; } kAb[] = {
            { "all", RFR_ALL, true, true, 0, 0 },
            { "- air jumps", RFR_ALL, true, true, RFA_ALL & ~(u32)RFA_JUMPS, 0 },
            { "- air speed", RFR_ALL, true, true, RFA_ALL & ~(u32)RFA_SPEED, 0 },
            { "- air friction", RFR_ALL, true, true, RFA_ALL & ~(u32)RFA_FRICTION, 0 },
            { "- kb scale", RFR_ALL, true, true, RFA_ALL & ~(u32)RFA_KB, 0 },
            { "- air params", RFR_ALL, true, true, RFA_NONE, 0 },
            { "- hitstun", RFR_ALL & ~(u32)RFR_HITSTUN, true, true, 0, 0 },
            { "- shield", RFR_ALL & ~(u32)RFR_SHIELD, true, true, 0, 0 },
            { "- landing", RFR_ALL & ~(u32)RFR_LANDING, true, true, 0, 0 },
            { "- dodge", RFR_ALL & ~(u32)RFR_DODGE, true, true, 0, 0 },
            { "- getup", RFR_ALL & ~(u32)RFR_GETUP, true, true, 0, 0 },
            { "- rebound", RFR_ALL & ~(u32)RFR_REBOUND, true, true, 0, 0 },
            { "- end lag (turbo-al.)", RFR_ALL & ~(u32)RFR_ENDLAG, true, true, 0, 0 },
            { "- params", RFR_ALL, false, true, 0, 0 },
            { "- turbo", RFR_ALL, true, false, 0, 0 },
            { "none (first pass off)", RFR_NONE, false, false, RFA_NONE, 0 },
        };
        static const f32 heals[] = { 20, 40, 60, 80, 100, 150 };
        printf("%s vs %s, %d ticks x %d seeds from %u: beats with a contact | whole bars by contacts | exchanges, on their planned tick | fallbacks, missed beats, idle beats | "
               "launches, beats lost after a launch / after another contact, contacts on the beat right after a launch, aerial exchanges, airborne contacts | teleports, percent resets, checksum misses\n",
               s_f1, s_f2, (int)ticks, (int)seeds, (unsigned)cfg.seed);
        const size_t nrows = ablate ? sizeof kAb / sizeof kAb[0] : heal_curve ? sizeof heals / sizeof heals[0] : 1;
        for (size_t i = 0; i < sizeof bpms / sizeof bpms[0]; i++) {
            if ((bpm_given || heal_curve) && bpms[i] != cfg.bpm) continue;
            for (size_t ab = 0; ab < nrows; ab++) {
                RfConfig c = cfg;
                c.bpm = bpms[i];
                char label[48];
                snprintf(label, sizeof label, "%3.0f BPM", (double)bpms[i]);
                if (ablate) {
                    c.rules = kAb[ab].rules, c.pack_params = kAb[ab].params, c.pack_turbo = kAb[ab].turbo;
                    if (kAb[ab].air) c.air = kAb[ab].air;
                    snprintf(label, sizeof label, "%3.0f BPM %s", (double)bpms[i], kAb[ab].name);
                } else if (heal_curve) {
                    c.heal_pct = heals[ab];
                    snprintf(label, sizeof label, "%3.0f BPM heal %3.0f%%", (double)bpms[i], (double)heals[ab]);
                }
                RfStats s;
                memset(&s, 0, sizeof s);
                const double t0 = now_ms();
                for (s32 sd = 0; sd < seeds; sd++) {
                    RfStats one;
                    s32 tele = 0;
                    c.seed = cfg.seed + (u32)sd;
                    run(&c, ticks, false, false, &one, &tele);
                    add_stats(&s, &one, tele);
                }
                print_row(label, &s, (now_ms() - t0) / seeds / ticks);
                if (rate) {
                    printf("    kinds (planned:shown):");
                    for (s32 k = 0; k < RFK_COUNT; k++) printf(" %s %u:%u", rhythmfight_kind_name(k), (unsigned)s.by_kind[k], (unsigned)s.seen_ok[k]);
                    printf("; approach:");
                    for (s32 m = 0; m < RF_MOVEMENTS; m++) printf(" %s %u", rhythmfight_movement_name(m), (unsigned)s.by_mov[m]);
                    printf("; distance at the start %.1f, the attacker moved %.1f\n", s.exchanges ? s.gap_sum / s.exchanges : 0.0, s.exchanges ? s.travel_sum / s.exchanges : 0.0);
                }
            }
        }
        return 0;
    }
    if (custom) {
        s32 tele = 0;
        run(&cfg, ticks, true, log, NULL, &tele);
        printf("  position jumps outside a reset: %d\n", (int)tele);
        return 0;
    }
    int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } else printf("ok: %s\n", msg); } while (0)
    RfStats a;
    s32 tele = 0;
    const u64 h1 = run(&cfg, 2400, true, false, &a, &tele);
    const u64 h2 = run(&cfg, 2400, false, false, NULL, NULL);
    s32 shown = 0;
    for (s32 k = 0; k < RFK_COUNT; k++) shown += a.seen_ok[k] > 0;
    CHECK(a.exchanges >= 50, "the conductor plays exchanges (>= 50 in 2400 ticks at 120 BPM)");
    CHECK(a.on_plan == a.exchanges && a.exact == a.exchanges, "every exchange's live contact is on its beat tick (the planned contact tick)");
    CHECK(a.beats_hit * 100 >= a.beats * RF_TEST_RATE, "a contact on at least " RF_TEST_RATE_S "% of the beats (from the first exchange's to the last one's)");
    CHECK(shown >= 5, "at least five of the six kinds show up on the beat as planned");
    CHECK(a.aerials * 4 >= a.exchanges, "at least a quarter of the exchanges have an aerial in them (the air params and the aerial preference)");
    CHECK(a.checksum_miss == 0, "the lookahead matched the live sim at the start of every exchange");
    CHECK(a.repositions == 0, "no last-resort repositioning (the fighters reach each other by moving)");
    CHECK(tele == 0, "no fighter jumps in position");
    CHECK(h1 == h2, "the same seed gives the same exchange log (the plan is deterministic)");
    printf("hit sounds (the blob's, research/ui/rhythm_fight.md §13): %u of %u hits, trades, clanks and shields have one\n", (unsigned)s_hit_sounds, (unsigned)s_hits);
    CHECK(s_hit_sounds * 10 >= s_hits * 9, "nine in ten contacts that make a sound have a hit sound (the lookahead's, no voice line or step)");
    RfConfig al = cfg;
    al.align_peaks = true;
    RfStats b;
    run(&al, 2400, false, false, &b, NULL);
    printf("peak alignment (every sound's lead 40 ms): %u exchanges, %u moved 2 ticks before the beat, %u couldn't be, %u on their planned tick, beats with a contact %u of %u\n",
           (unsigned)b.exchanges, (unsigned)b.aligned, (unsigned)b.align_failed, (unsigned)b.on_plan, (unsigned)b.beats_hit, (unsigned)b.beats);
    CHECK(b.aligned * 3 >= b.exchanges && b.on_plan == b.exchanges && b.checksum_miss == 0, "aligned to the hit sounds' peaks: most contacts planned 2 ticks early, every one on its planned tick");
    printf(fails ? "FAILED (%d)\n" : "PASSED\n", fails);
    return fails != 0;
}
