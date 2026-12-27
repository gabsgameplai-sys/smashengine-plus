// sevent.c — the stage select's special events (sevent.h): the draw's odds and its agreement between sessions, what rules it out (no Brawl
// in the room, a weird or a special theme), and the screen's way from the tile to the match. Parts without game data run anywhere; the
// flow needs Brawl (SKIPs without it).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "bot.h"
#include "brawl_game.h"
#include "fsession.h"
#include "manifest.h"
#include "netplay.h"
#include "sevent.h"
#include "sm_imagepath.h"

static int s_fail;
static void check(bool ok, const char *what)
{
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    s_fail += !ok;
}

static SessionContent s_c, s_part, s_nobrawl, s_back;
static Manifest s_mf;

static void plain(SessionContent *c, u32 games, u32 events)
{
    memset(c, 0, sizeof *c);
    c->games = games, c->events = events;
    c->nthemes = 3;   // an ordinary theme, a special one (night only), a weird one (a set stage too)
    c->themes[1].night_only = 1;
    c->themes[2].night_only = 1, c->themes[2].nset = 1;
}

static void run_draw(void)
{
    printf("A: the draw\n");
    const u32 both = 1u << MGAME_SSB64 | 1u << MGAME_BRAWL, tabuu = 1u << SEVENT_TABUU;
    plain(&s_c, both, tabuu);
    FsState a, b;
    memset(&a, 0, sizeof a), memset(&b, 0, sizeof b);
    s32 n = 0, runs = 0, last = 0, agree = 1, ticks = 1;
    for (u32 seed = 1; seed <= 400; seed++)
        for (u32 mc = 0; mc < 50; mc++, runs++) {
            a.seed = b.seed = seed * 7919u, a.match_count = b.match_count = mc;
            a.tick = 100, b.tick = 100 + seed * 13u + mc;   // (the same select opened again, or a peer a rollback away: no other draw)
            const s32 e = sevent_draw(&a, &s_c, 0);
            agree &= e == sevent_draw(&b, &s_c, 0);
            n += e == SEVENT_TABUU, last += e != SEVENT_NONE && e != SEVENT_TABUU;
            ticks &= e == sevent_draw(&a, &s_c, 0);
        }
    printf("  %d of %d stage selects (%.2f%%)\n", (int)n, (int)runs, 100.0 * n / runs);
    check(n > runs * 0.09 && n < runs * 0.11 && !last, "one in ten");
    check(agree && ticks, "the same seed and match count draw the same, whatever the tick");
    s32 off = 0;
    for (u32 seed = 1; seed <= 2000; seed++) {
        a.seed = seed;
        a.party.theme = 1, off += sevent_draw(&a, &s_c, 0);
        a.party.theme = 2, off += sevent_draw(&a, &s_c, 0);
        a.party.theme = 0;
        a.beat.on = 1, off += sevent_draw(&a, &s_c, 0), a.beat.on = 0;
        plain(&s_nobrawl, 1u << MGAME_SSB64, 0), off += sevent_draw(&a, &s_nobrawl, 0);
        plain(&s_nobrawl, both, 0), off += sevent_draw(&a, &s_nobrawl, 0);                      // (Brawl, but not a file of the screen's)
        plain(&s_nobrawl, 1u << MGAME_SSB64, tabuu), off += sevent_draw(&a, &s_nobrawl, 0);
        off += sevent_draw(&a, &s_nobrawl, SEVENT_TABUU);                                       // (nor forced)
    }
    check(!off, "never in a special or a weird theme, a mode of its own, or a room without Brawl");
    check(sevent_draw(&a, &s_c, SEVENT_TABUU) == SEVENT_TABUU && sevent_find("tabuu") == SEVENT_TABUU && !sevent_find("nope"), "forced (the dev option)");
}

static const MatchAssets *no_assets(void *user, const MatchKey *k) { return (void)user, (void)k, (const MatchAssets *)NULL; }

static FSession *session(const SessionContent *c, s32 game, s32 force)
{
    FSession *fs = calloc(1, sizeof *fs);
    fsession_init(fs, c, (FSessionAssets){ no_assets, NULL }, 77);
    fsession_set_room(fs, 3u);
    fs->event_force = force;
    MenuState *m = &fs->st.menus;
    for (s32 p = 0; p < 2; p++) m->active[p] = m->ready[p] = 1, m->pick[p] = (s16)session_cell_find_in(c, "mario", game), m->game[p] = (u8)game;
    MatchDesc d = fsession_desc_from_menus(fs);
    fsession_open_stage_select(fs, &d);
    return fs;
}

// One tick: ready frames while a barrier waits (stream 1's a "can't show it" one with `cant`), else `b` on `port`.
static void step(FSession *fs, s32 port, u16 b, bool cant)
{
    PadFrame in[SESSION_MAX_PLAYERS];
    memset(in, 0, sizeof in);
    if (fsession_barrier_waiting(fs))
        for (s32 p = 0; p < 2; p++) in[p] = cant && p == 1 && fsession_barrier_kind(fs) == 3 ? pad_sys_ready_cant() : pad_sys(PAD_SYS_READY);
    else in[port].buttons = b;
    fsession_step(fs, in);
}

// The picker's cursor onto the Random tile, A.
static void pick_random(FSession *fs)
{
    for (s32 i = 0; i < 4; i++) step(fs, 0, 0, false);
    const s32 pk = fs->st.party.picker;
    const UiRect r = stagesel_random_rect(&fs->st, fs->content);
    fs->st.menus.cursor_x[pk] = r.x + r.w * 0.5F, fs->st.menus.cursor_y[pk] = r.y + r.h * 0.5F;
    step(fs, pk, PAD_A, false);
}

static void run_flow(void)
{
    printf("B: the tile, the screen, the match\n");
    FSession *fs = session(&s_c, MGAME_BRAWL, SEVENT_TABUU);
    check(fs->st.party.event == SEVENT_TABUU, "the stage select offers it");
    pick_random(fs);
    check(fs->st.phase == SESSION_EVENT && fsession_barrier_kind(fs) == 3, "the tile opens the screen, behind its barrier");
    MatchKey k;
    check(!fsession_pending_key(fs, &k), "no match is asked for yet");
    step(fs, 0, 0, false);
    s32 first = -1, siren = 0, out = -1, end = -1, t = 0;
    step(fs, 0, PAD_A, false);   // (too early to count)
    for (t = 1; t < 1200 && fs->st.phase == SESSION_EVENT; t++) {
        const SeventClock c = sevent_clock(&fs->st);
        if (first < 0 && c.in >= 0) first = t;
        siren += c.siren;
        if (out < 0 && c.out >= 0) out = t;
        step(fs, 1, first >= 0 && t == first + 100 ? PAD_B : 0, false);
    }
    end = t;
    check(out == first + 100 + (s32)SEVENT_OUT_AT + 1, "a press made too early isn't kept; any player's later one starts the way out");
    check(siren == 100 + (s32)(SEVENT_OUT_AT + SEVENT_OUT_TICKS) + 1 && end > out + (s32)SEVENT_OUT_TICKS, "the siren sounds to the end of the way out");
    const SessionStage *s = &s_c.stages[fs->st.desc.stage];
    check(fs->st.phase == SESSION_LOADING && s->game == MGAME_BRAWL && (s->gkind == MATCH_BRAWL_STAGE_TABUU || s->gkind == 0) && sevent_started(&fs->st),
          "then a match on Tabuu's arena (Brawl's Final Destination where the content lacks it)");
    check(fsession_pending_key(fs, &k), "... which loads");
    free(fs);

    fs = session(&s_c, MGAME_BRAWL, SEVENT_TABUU);
    pick_random(fs);
    step(fs, 0, 0, true);
    check(fs->st.phase == SESSION_LOADING && fs->st.party.event_out[0] == 0, "a machine that can't show it: straight to the match, for everyone");
    free(fs);

    fs = session(&s_c, MGAME_BRAWL, SEVENT_TABUU);
    pick_random(fs);
    for (t = 0; t < 2000 && fs->st.phase == SESSION_EVENT; t++) step(fs, 0, 0, false);
    check(t > (s32)SEVENT_HOLD_MAX && t < 2000, "nobody presses: it goes on by itself");
    free(fs);

    fs = session(&s_c, MGAME_BRAWL, SEVENT_TABUU);
    for (s32 i = 0; i < 4; i++) step(fs, 0, 0, false);
    step(fs, fs->st.party.picker, PAD_B, false);
    check(fs->st.phase == SESSION_CSS, "B on the stage select still goes back");
    free(fs);

    u32 seed = 1;
    fs = session(&s_c, MGAME_BRAWL, 0);
    while (fs->st.party.event) fs->st.seed = seed++, fs->st.party.event = (u8)sevent_draw(&fs->st, &s_c, 0);
    pick_random(fs);
    check(fs->st.phase != SESSION_EVENT && fs->st.menus.stage >= 0 && !fs->st.party.event, "not drawn: the tile is Random's");
    free(fs);

    // two sessions of one seed, the same pads, in step
    FSession *a = session(&s_c, MGAME_BRAWL, 0), *b = session(&s_c, MGAME_BRAWL, 0);
    s32 events = 0, differ = 0;
    for (u32 mc = 0; mc < 200; mc++) {
        MatchDesc d = a->st.desc;
        a->st.match_count = b->st.match_count = mc;
        fsession_open_stage_select(a, &d), fsession_open_stage_select(b, &d);
        for (s32 i = 0; i < 3; i++) step(a, 0, 0, false), step(b, 0, 0, false);
        events += a->st.party.event != 0;
        differ += memcmp(&a->st, &b->st, sizeof a->st) != 0 || a->dl.count != b->dl.count || memcmp(a->dl.cmd, b->dl.cmd, (size_t)a->dl.count * sizeof a->dl.cmd[0]) != 0;
    }
    printf("  %d events in 200 stage selects\n", (int)events);
    check(events > 5 && !differ, "two sessions with the same seed show the same tile, every time");
    free(a), free(b);
}

static void run_room(void)
{
    printf("C: what a room may draw\n");
    const SessionContent *pb[MGAME_COUNT] = { 0 };
    static SessionContent part_nofiles;
    pb[MGAME_BRAWL] = &s_part;
    u8 sum[3][SESSION_SUMMARY_MAX];
    size_t len[3];
    const u8 *sp[3] = { sum[0], sum[1], sum[2] };
    part_nofiles = s_part, part_nofiles.events = 0;
    len[0] = len[1] = session_content_summary(pb, 0, sum[0], sizeof sum[0]);
    memcpy(sum[1], sum[0], len[0]);
    pb[MGAME_BRAWL] = &part_nofiles;
    len[2] = session_content_summary(pb, 0, sum[2], sizeof sum[2]);
    SessionContentFilter f;
    u32 fl = 0;
    check(session_content_filter(sp, len, 2, &f, &fl) && f.events == 1u << SEVENT_TABUU, "two peers with the files: the room has the event");
    check(session_content_filter(sp, len, 3, &f, &fl) && !f.events, "a third one without them: it doesn't");
    static u8 tab[SESSION_TABLE_MAX];
    char err[200];
    const size_t n = session_content_table(&s_c, tab, sizeof tab);
    check(session_content_from_table(&s_back, &s_mf, tab, n, err, sizeof err) == 0 && s_back.events == s_c.events, "the content table carries it");
}

// --- two netplay peers (frontend_party's harness): the event over a channel with delay, jitter and loss ---

#define FRAMES 6000
typedef struct Mail { s32 len; u8 buf[NET_MAX_PACKET]; } Mail;
typedef struct Mach {
    Netplay *np;
    Bot bot;
    bool bot_on;
    Mail *box;
    u32 nbox, cap;
    u64 sums[FRAMES + 256];
    bool have[FRAMES + 256], seen[SESSION_EVENT + 1];
    s32 event_ticks;
} Mach;
static Mach s_m[2];
static SessionContent s_mc[2];
static const SessionContent *s_parts[MGAME_COUNT];
static AssetCache s_cache;

static void route(void *user, s32 dest, const u8 *buf, u32 len)
{
    (void)user;
    if (dest < 0 || dest > 1 || len > NET_MAX_PACKET) return;
    Mach *m = &s_m[dest];
    if (m->nbox == m->cap) m->cap = m->cap ? m->cap * 2 : 256, m->box = realloc(m->box, sizeof *m->box * m->cap);
    m->box[m->nbox].len = (s32)len;
    memcpy(m->box[m->nbox++].buf, buf, len);
}

static void on_sum(void *user, u64 tick, u64 sum)
{
    Mach *m = user;
    if (tick < FRAMES + 256) m->sums[tick] = sum, m->have[tick] = true;
}

// The bot's pad, but a picker goes to the Random tile and any player presses A on the screen.
static PadFrame event_pad(Mach *m, FSession *fs, s32 me, u32 f)
{
    if (!m->bot_on) bot_init(&m->bot, me), m->bot.rounds = 1, m->bot.match_ticks = 120, m->bot_on = true;
    PadFrame p = bot_pad(&m->bot, fs);
    if (fs->st.phase == SESSION_STAGE) {
        memset(&p, 0, sizeof p);
        if (fs->st.party.picker != me || fsession_barrier_waiting(fs)) return p;
        const UiRect r = stagesel_random_rect(&fs->st, fs->content);
        const f32 dx = r.x + r.w * 0.5F - fs->st.menus.cursor_x[me], dy = r.y + r.h * 0.5F - fs->st.menus.cursor_y[me];
        const bool in = dx > -20 && dx < 20 && dy > -20 && dy < 20;
        p.sx = (s8)(dx > 10 ? 60 : dx < -10 ? -60 : 0), p.sy = (s8)(dy > 10 ? -60 : dy < -10 ? 60 : 0);
        if (in && f % 16 < 2) p.buttons = PAD_A;
    } else if (fs->st.phase == SESSION_EVENT) {
        memset(&p, 0, sizeof p);
        if (me == 1 && sevent_clock(&fs->st).in >= 59 && f % 16 < 2) p.buttons = PAD_A;
    }
    return p;
}

static void run_net(bool cant)
{
    printf("D: two netplay peers%s\n", cant ? ", one of which can't show the screen" : "");
    char err[256];
    for (s32 i = 0; i < 2; i++) {
        Mach *m = &s_m[i];
        memset(m, 0, sizeof *m);
        NetplayConfig c;
        memset(&c, 0, sizeof c);
        c.mode = NP_LOOP, c.loop_send = route, c.loop_me = i, c.loop_addr = NET_SPEC_BASE, c.loop_streams = 2, c.loop_seed = 0x51eull;
        c.slots = 2, c.latency_ms = 40, c.jitter_ms = 30, c.loss_pct = 5;
        c.manifest = &s_mf, c.content = &s_mc[i], c.parts = s_parts, c.cache = &s_cache, c.on_sum = on_sum, c.sum_user = m;
        s_mc[i] = s_c;
        m->np = netplay_create(&c, err, sizeof err);
        if (!m->np) { check(false, err); return; }
    }
    netplay_set_event_cant(s_m[1].np, cant);
    u64 now = 1000;
    s32 after = 0;
    for (u32 f = 0; f < FRAMES && after < 60; f++) {
        now += f % 3 == 0 ? 17 : 16;
        for (s32 i = 0; i < 2; i++) {
            Mach *m = &s_m[i];
            for (u32 k = 0; k < m->nbox; k++) netplay_deliver(m->np, m->box[k].buf, (u32)m->box[k].len);
            m->nbox = 0;
            FSession *fs = netplay_fsession(m->np);
            PadFrame p;
            memset(&p, 0, sizeof p);
            if (fs) {
                fs->event_force = SEVENT_TABUU;   // (local, the same on both)
                if (m->np->me >= 0) p = event_pad(m, fs, m->np->me, f);
            }
            netplay_frame(m->np, &p, true, now);
            if (!(fs = netplay_fsession(m->np))) continue;
            m->seen[fs->st.phase] = true;
            m->event_ticks += fs->st.phase == SESSION_EVENT && sevent_clock(&fs->st).on;
        }
        const FSession *a = netplay_fsession(s_m[0].np), *b = netplay_fsession(s_m[1].np);
        after += a && b && a->st.phase == SESSION_MATCH && b->st.phase == SESSION_MATCH;
    }
    s32 cmp = 0, bad = 0;
    for (u32 t = 0; t < FRAMES + 256; t++)
        if (s_m[0].have[t] && s_m[1].have[t]) cmp++, bad += s_m[0].sums[t] != s_m[1].sums[t];
    const FSession *a = netplay_fsession(s_m[0].np);
    printf("  %d ticks compared, %d differ; the screen ran %d and %d frames\n", (int)cmp, (int)bad, (int)s_m[0].event_ticks, (int)s_m[1].event_ticks);
    check(a && a->content->events == 1u << SEVENT_TABUU, "the room agreed on the event");
    check(s_m[0].seen[SESSION_EVENT] && s_m[1].seen[SESSION_EVENT], "both reach it");
    check(after >= 60 && sevent_started(&a->st) && (a->content->stages[a->st.desc.stage].gkind == MATCH_BRAWL_STAGE_TABUU || a->content->stages[a->st.desc.stage].gkind == 0),
          "and the match after it (on Tabuu's arena, else Final Destination)");
    check(cant ? s_m[0].event_ticks < 20 : s_m[0].event_ticks > 150 && s_m[0].event_ticks < 300, cant ? "neither plays the screen" : "the screen plays, and one player's press ends it for both");
    check(cmp > 200 && !bad, "every checksum agrees");
    for (s32 i = 0; i < 2; i++) netplay_destroy(s_m[i].np), free(s_m[i].box);
}

int main(void)
{
    run_draw();
    char err[256];
    if (brawl_open(SM_IMAGE_BRAWL(), err, sizeof err)) {
        printf("SKIP the flow: %s\n", err);
        return s_fail != 0;
    }
    if (manifest_load(&s_mf, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
        session_content_load(&s_c, &s_mf, 1u << MGAME_BRAWL, err, sizeof err)) {
        printf("FAIL: %s\n", err);
        return 1;
    }
    session_content_part_load(&s_part, &s_mf, MGAME_BRAWL);
    check(s_c.events == 1u << SEVENT_TABUU && s_part.events == s_c.events, "Brawl's files have the screen");
    run_flow();
    run_room();
    asset_cache_init(&s_cache, true);
    s_parts[MGAME_BRAWL] = &s_part;
    run_net(false);
    run_net(true);
    asset_cache_free(&s_cache);
    printf(s_fail ? "%d FAILED\n" : "ok\n", s_fail);
    return s_fail != 0;
}
