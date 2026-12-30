// rhgame.c — the Rhythm Game mode's tracks, scoring and judgment popups (rhgame.h). No window, no audio device.
#include "rhgame.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "theme.h"

// --- tracks --------------------------------------------------------------------------------------------------------

s32 rhg_stars_for_density(f32 nps)
{
    return nps < 0.9F ? 1 : nps < 1.6F ? 2 : nps < 2.6F ? 3 : nps < 3.8F ? 4 : 5;
}

void rhg_track_from_chart(RhgTrack *t, const RhChart *c)
{
    t->notes = c->nnote;
    t->bpm = c->bpm > 0.0 ? (f32)c->bpm : 0.0F;
    if (c->nnote <= 0) return;
    const f64 first = c->note[0].ms, last = c->note[c->nnote - 1].ms + c->note[c->nnote - 1].hold_ms;
    t->first_ms = (s32)first;
    const f64 end_ms = (f64)c->end / 0.06;   // (a chart's end in song ticks)
    t->length_ms = (s32)(end_ms > last + 1500.0 ? end_ms : last + 3000.0);
    const f64 span = last - first > 4000.0 ? last - first : 4000.0;
    t->density = (f32)((f64)c->nnote / (span / 1000.0));
    t->stars = rhg_stars_for_density(t->density);
    // the preview: the window with the most notes (a quiet intro makes a poor sample), starting a second early
    s32 best = 0, best_n = 0;
    for (s32 i = 0, j = 0; i < c->nnote; i++) {
        while (j < c->nnote && c->note[j].ms < c->note[i].ms + (f64)RHG_PREVIEW_MS) j++;
        if (j - i > best_n) best_n = j - i, best = i;
    }
    f64 p = c->note[best].ms - 1000.0;
    if (p < 0.0) p = 0.0;
    t->preview_ms = (s32)p;
}

// The select's text: the title as the UI draws song names (theme_song_text: Latin capitals, Japanese and symbols kept for the
// text layer's fallback font); one with nothing left is the chart's name instead.
static void display_name(char *title, size_t n, const char *key)
{
    char out[96];
    theme_song_text(title, out, n < sizeof out ? n : sizeof out);
    if (!out[0]) {
        size_t k = 0;
        for (const char *p = !strncmp(key, "song_", 5) ? key + 5 : key; *p && k + 1 < sizeof out; p++) out[k++] = *p == '_' ? ' ' : *p;
        out[k] = 0;
        while (k > 0 && out[k - 1] == ' ') out[--k] = 0;
    }
    snprintf(title, n, "%s", out);
}

static bool file_exists(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

static int track_cmp(const void *a, const void *b)
{
    return strcasecmp(((const RhgTrack *)a)->title, ((const RhgTrack *)b)->title);
}

void rhg_track_art(RhgTrack *t, const char *content_dir, const char *lib_art)
{
    t->art_path[0] = 0;
    char p[1100];
    if (lib_art && lib_art[0]) {
        theme_lib_path(content_dir ? content_dir : ".", lib_art, p, sizeof p);   // (the night pack's copy when the content folder lacks it)
        if (file_exists(p) && snprintf(t->art_path, sizeof t->art_path, "%s", p) < (int)sizeof t->art_path) return;
    }
    const char *song = t->song_path, *slash = strrchr(song, '/'), *dot = strrchr(song, '.');
    const size_t stem = dot && (!slash || dot > slash) ? (size_t)(dot - song) : strlen(song);
    static const char *const kImg[] = { ".jpg", ".jpeg", ".png", ".JPG", ".PNG" }, *const kVid[] = { ".mp4", ".webm", ".mkv", ".mov" };
    for (size_t i = 0; i < sizeof kImg / sizeof kImg[0]; i++) {
        snprintf(p, sizeof p, "%.*s%s", (int)stem, song, kImg[i]);
        if (file_exists(p) && snprintf(t->art_path, sizeof t->art_path, "%s", p) < (int)sizeof t->art_path) return;
    }
    for (size_t i = 0; i < sizeof kVid / sizeof kVid[0]; i++) {
        snprintf(p, sizeof p, "%.*s%s", (int)stem, song, kVid[i]);
        if (strcmp(p, song) && file_exists(p) && snprintf(t->art_path, sizeof t->art_path, "%s", p) < (int)sizeof t->art_path) return;
    }
    if (dot && (!strcasecmp(dot, ".mp3") || !strcasecmp(dot, ".flac"))) snprintf(t->art_path, sizeof t->art_path, "%s", song);
}

void rhg_scan(RhgTrackList *l, const char *content_dir)
{
    memset(l, 0, sizeof *l);
    char dir[640];
    snprintf(dir, sizeof dir, "%s/rhythm", content_dir ? content_dir : ".");
    DIR *d = opendir(dir);
    if (!d) return;
    char lerr[200] = "";
    SongLib *lib = theme_songlib_load(content_dir, lerr, sizeof lerr);
    RhChart *c = calloc(1, sizeof *c);
    struct dirent *e;
    while (c && (e = readdir(d)) && l->n < RHG_MAX_TRACKS) {
        const size_t len = strlen(e->d_name);
        if (len < 6 || strcmp(e->d_name + len - 5, ".toml") || e->d_name[0] == '.') continue;
        if (!strcmp(e->d_name, "studio.toml") || !strcmp(e->d_name, "stick.toml")) continue;
        char path[1100], err[300];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        memset(c, 0, sizeof *c);
        if (rh_chart_load(c, path, err, sizeof err)) {
            l->skipped_bad++;
            continue;
        }
        if (c->nnote <= 0) {
            l->skipped_empty++;
            continue;
        }
        RhgTrack *t = &l->t[l->n];
        memset(t, 0, sizeof *t);
        snprintf(t->key, sizeof t->key, "%.*s", (int)(len - 5), e->d_name);
        snprintf(t->chart_path, sizeof t->chart_path, "%s", path);
        // the song: the chart's own `music`, else `song = "song:<id>"` (the library) or "<theme folder>/<file>"
        char song[640] = "";
        const char *lib_art = NULL;
        if (c->music[0]) snprintf(song, sizeof song, "%s", c->music);
        else if (!strncmp(c->song, "song:", 5)) {
            const SongLibSong *so = lib ? theme_songlib_song(lib, c->song + 5) : NULL;
            if (so) theme_lib_path(content_dir, so->file, song, sizeof song);   // (likewise)
            if (so) snprintf(t->title, sizeof t->title, "%s", so->title), snprintf(t->artist, sizeof t->artist, "%s", so->artist), lib_art = so->art;
        } else if (c->song[0]) snprintf(song, sizeof song, "%s/%s", content_dir, c->song);
        if (!song[0] || !file_exists(song)) {
            l->skipped_nosong++;
            continue;
        }
        snprintf(t->song_path, sizeof t->song_path, "%s", song);
        rhg_track_art(t, content_dir, lib_art);
        if (!t->title[0]) snprintf(t->title, sizeof t->title, "%s", c->title[0] ? c->title : t->key);
        display_name(t->title, sizeof t->title, t->key);
        if (!t->artist[0]) snprintf(t->artist, sizeof t->artist, "%s", "Unknown artist");
        rhg_track_from_chart(t, c);
        l->n++;
    }
    free(c);
    closedir(d);
    theme_songlib_free(lib);
    qsort(l->t, (size_t)l->n, sizeof l->t[0], track_cmp);
}

// --- scoring -------------------------------------------------------------------------------------------------------

const char *rhg_judgment_name(s32 j)
{
    return j == TTJ_EXCELLENT ? "EXCELLENT" : j == TTJ_GREAT ? "GREAT" : j == TTJ_GOOD ? "GOOD" : "MISS";
}

void rhg_judgment_color(s32 j, u8 rgb[3])
{
    static const u8 k[TTJ_COUNT][3] = { { 200, 200, 200 }, { 255, 214, 74 }, { 96, 232, 130 }, { 96, 176, 255 }, { 255, 84, 84 } };
    const s32 i = j > 0 && j < TTJ_COUNT ? j : 0;
    rgb[0] = k[i][0], rgb[1] = k[i][1], rgb[2] = k[i][2];
}

PadFrame rhg_lane_pad(s32 lane)
{
    PadFrame p;
    memset(&p, 0, sizeof p);
    switch (lane) {
    case TTL_A: p.buttons = PAD_A; break;
    case TTL_B: p.buttons = PAD_B; break;
    case TTL_X: p.buttons = PAD_X; break;
    case TTL_Y: p.buttons = PAD_Y; break;
    case TTL_L: p.buttons = PAD_L, p.l = 255; break;
    case TTL_R: p.buttons = PAD_R, p.r = 255; break;
    case TTL_Z: p.buttons = PAD_Z; break;
    case TTL_STICK: p.sx = 127; break;
    case TTL_CSTICK: p.cx = 127; break;
    case TTL_DPAD: p.buttons = PAD_DRIGHT; break;
    default: break;
    }
    return p;
}

static void player_init(RhgPlayer *p, const RhChart *c, const RhStickCfg *cfg, s32 port)
{
    memset(p, 0, sizeof *p);
    p->on = true;
    p->port = port;
    p->play = calloc(1, sizeof *p->play);
    p->seen = calloc(RH_NOTES, 1);
    if (!p->play || !p->seen) {
        free(p->play), free(p->seen);
        memset(p, 0, sizeof *p);
        return;
    }
    rh_play_init(p->play, c);
    rh_play_set_dpad_padding(p->play, cfg->dpad_merge_ms);
    rh_play_set_stick_link(p->play, cfg->hold_link_ms);
    rh_detect_init(&p->det, cfg);
    p->det.judging = true;
    p->advanced = -1;
}

static void player_free(RhgPlayer *p)
{
    free(p->play);
    free(p->seen);
    memset(p, 0, sizeof *p);
}

// Notes judged since the last look become popups (oldest note first, so the newest is the last pushed). `all`: the finish's sweep.
static void harvest(RhgPlayer *p, s32 frame, s32 now, bool all)
{
    const TtJudge *j = &p->play->judge;
    while (p->lo < j->n && p->seen[p->lo]) p->lo++;
    for (s32 i = p->lo; i < j->n; i++) {
        const TtNote *nt = &j->notes[i];
        if (!all && nt->tick > now + 20) break;
        if (nt->judgment == TTJ_NONE || p->seen[i]) continue;
        p->seen[i] = 1;
        RhgPopup *q = &p->pop[p->npop % RHG_POPUPS];
        q->born = frame, q->judgment = nt->judgment, q->lane = nt->lane, q->off = nt->off, q->id = (u32)p->npop;
        p->npop++;
    }
}

RhgMatch *rhg_match_create(const RhgTrack *t, f32 latency_ms, const RhStickCfg *stick, char *err, size_t errlen)
{
    RhgMatch *m = calloc(1, sizeof *m);
    RhChart *c = calloc(1, sizeof *c);
    if (!m || !c) {
        free(m), free(c);
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    if (rh_chart_load(c, t->chart_path, err, errlen)) {
        free(m), free(c);
        return NULL;
    }
    if (c->nnote <= 0) {
        snprintf(err, errlen, "%s has no notes", t->chart_path);
        free(m), free(c);
        return NULL;
    }
    m->chart = c;
    m->track = *t;
    m->latency_ms = latency_ms;
    m->stick = stick && stick->travel > 0.0F ? *stick : rh_stick_default();
    const RhNoteDef *last = &c->note[c->nnote - 1];
    s32 end = c->end;
    if (end < last->t + 90) end = last->t + 90 + (s32)(last->hold_ms * 0.06);   // (a chart that names no end, or ends on its last note: a tail)
    m->end_tick = end;
    m->song_f = -1e9;
    m->par = RHG_PAR_DEFAULT;
    return m;
}

void rhg_match_destroy(RhgMatch *m)
{
    if (!m) return;
    for (s32 i = 0; i < RHG_PLAYERS; i++) player_free(&m->pl[i]);
    free(m->chart);
    free(m);
}

void rhg_match_player(RhgMatch *m, s32 port, bool on)
{
    if (!m || port < 0 || port >= RHG_PLAYERS) return;
    if (!on) {
        player_free(&m->pl[port]);
        return;
    }
    if (!m->pl[port].on) player_init(&m->pl[port], m->chart, &m->stick, port);
}

s32 rhg_match_press(RhgMatch *m, s32 port, s32 lane, f64 tick, s32 now)
{
    RhgPlayer *p = port >= 0 && port < RHG_PLAYERS ? &m->pl[port] : NULL;
    if (!p || !p->on) return TTJ_NONE;
    const s32 before = p->play->judge.judged;
    RhFire f;
    rh_play_press(p->play, m->chart, lane, tick, now, &f);
    harvest(p, m->frame, now, false);
    const TtJudge *j = &p->play->judge;
    return j->judged != before && j->last_note >= 0 ? j->notes[j->last_note].judgment : TTJ_NONE;
}

static void player_feed(RhgMatch *m, RhgPlayer *p, PadFrame pad)
{
    RhLaneHit e[RH_LANES];
    const s32 n = rh_detect_feed(&p->det, pad, m->song_f / 0.06, e);   // (the song's ms: the detector's one clock)
    const f64 t_in = m->song_f - (f64)m->latency_ms * 0.06;
    RhFire f;
    for (s32 l = 0; l < RH_LANES; l++)
        if (p->det.released & (1u << l)) {
            const f64 ms = rh_detect_release_ms(&p->det, l);
            rh_play_release(p->play, m->chart, l, ms >= p->det.last_ms ? t_in : t_in - (p->det.last_ms - ms) * 0.06, m->now);
        }
    if (p->det.dpad_merged) rh_play_press(p->play, m->chart, TTL_DPAD, t_in, m->now, &f);
    for (s32 k = 0; k < n; k++) rh_play_press(p->play, m->chart, e[k].lane, t_in, m->now, &f);
}

void rhg_match_step(RhgMatch *m, f64 song_f, const PadFrame pad[RHG_PLAYERS])
{
    if (!m) return;
    m->song_f = song_f;
    m->now = (s32)floor(song_f);
    m->frame++;
    if (!m->started || m->ended) {
        if (!m->started && m->song_f > -1e8) m->started = true;
        if (m->ended) return;
    }
    for (s32 i = 0; i < RHG_PLAYERS; i++) {
        RhgPlayer *p = &m->pl[i];
        if (!p->on) continue;
        player_feed(m, p, pad ? pad[i] : (PadFrame){ 0 });
        RhFire f;
        for (s32 t = p->advanced + 1; t <= m->now; t++) rh_play_advance(p->play, m->chart, t, &f), p->advanced = t;
        harvest(p, m->frame, m->now, false);
    }
    // contest areas whose finalize tick has passed: the winner fixed (each once, in order)
    for (s32 k = 0; k < m->chart->ncontest; k++) {
        const RhContest *a = &m->chart->contest[k];
        if (m->area_done[k] || m->now < a->finalize) continue;
        RhgAreaScore sc[RHG_PLAYERS];
        bool human[RHG_PLAYERS];
        for (s32 i = 0; i < RHG_PLAYERS; i++) {
            human[i] = m->pl[i].on;
            if (human[i]) rhg_area_score(m->pl[i].play, m->chart, a, a->finalize, &sc[i]);
            else memset(&sc[i], 0, sizeof sc[i]);
        }
        s32 rule = RHG_WIN_EMPTY;
        m->area_winner[k] = (s8)rhg_area_decide(sc, human, m->par, &rule);
        m->area_rule[k] = (u8)rule;
        m->area_acc[k] = 0.0F;
        for (s32 i = 0; i < RHG_PLAYERS; i++)
            if (human[i]) m->area_acc[k] = (f32)rhg_area_accuracy(&sc[i]);
        m->area_done[k] = true, m->area_frame[k] = m->frame;
        m->areas_decided++;
    }
    if (m->now >= m->end_tick) rhg_match_finish(m);
}

void rhg_match_finish(RhgMatch *m)
{
    if (!m || m->ended) return;
    m->ended = true;
    for (s32 i = 0; i < RHG_PLAYERS; i++) {
        RhgPlayer *p = &m->pl[i];
        if (!p->on) continue;
        rh_play_finish(p->play, m->now > m->end_tick ? m->now : m->end_tick);
        harvest(p, m->frame, m->now, true);
    }
}

void rhg_player_report(const RhgPlayer *p, RhgReport *out)
{
    memset(out, 0, sizeof *out);
    out->port = p->port;
    if (!p->on || !p->play) return;
    RhReport rp;
    rh_play_report(p->play, &rp);
    const TtJudge *j = &p->play->judge;
    out->notes = rp.notes, out->judged = rp.judged;
    for (s32 k = 0; k < TTJ_COUNT; k++) out->counts[k] = rp.counts[k];
    out->extras = rp.extras, out->combo = j->combo, out->max_combo = rp.max_combo;
    out->accuracy = rp.accuracy, out->score = j->score, out->grade = rp.grade;
}

s32 rhg_match_ranking(const RhgMatch *m, s32 *ports)
{
    f64 sc[RHG_PLAYERS];
    s32 n = 0;
    for (s32 i = 0; i < RHG_PLAYERS; i++) {
        if (!m->pl[i].on) continue;
        sc[i] = m->pl[i].play->judge.score;
        ports[n++] = i;
    }
    for (s32 a = 1; a < n; a++)   // (insertion sort: stable, so a tie keeps the lower port first)
        for (s32 b = a; b > 0 && sc[ports[b]] > sc[ports[b - 1]]; b--) {
            const s32 x = ports[b];
            ports[b] = ports[b - 1], ports[b - 1] = x;
        }
    return n;
}

s32 rhg_player_popups(const RhgPlayer *p, s32 frame, const RhgPopup **out, s32 max)
{
    s32 n = 0;
    for (s32 k = 0; k < RHG_POPUPS && k < p->npop && n < max; k++) {
        const RhgPopup *q = &p->pop[(p->npop - 1 - k) % RHG_POPUPS];
        if (frame - q->born > RHG_POPUP_LIFE) break;   // (older ones are older still)
        out[n++] = q;
    }
    return n;
}

// --- contest areas -----------------------------------------------------------------------------------------------------------------

void rhg_area_score(const RhPlay *play, const RhChart *c, const RhContest *a, s32 now, RhgAreaScore *out)
{
    memset(out, 0, sizeof *out);
    if (!play) return;
    const s32 by = now < a->finalize ? now : a->finalize;
    const TtJudge *j = &play->judge;
    for (s32 i = 0; i < j->n && i < c->nnote; i++) {
        const TtNote *nt = &j->notes[i];
        if (nt->tick < a->start || nt->tick > a->finalize) continue;
        out->notes++;
        if (nt->judgment == TTJ_NONE || nt->judged_at > by) continue;
        out->judged++;
        out->points += nt->points;
        out->acc_sum += timingtest_judgment_weight(nt->judgment);
        if (nt->judgment != TTJ_MISS) out->hits++, out->off_sum += fabs((f64)nt->off);
    }
}

f64 rhg_area_accuracy(const RhgAreaScore *s) { return s->judged ? 100.0 * s->acc_sum / (f64)s->judged : 0.0; }

s32 rhg_area_decide(const RhgAreaScore sc[RHG_PLAYERS], const bool human[RHG_PLAYERS], f32 par, s32 *rule)
{
    s32 n = 0, only = -1;
    for (s32 i = 0; i < RHG_PLAYERS; i++)
        if (human[i]) n++, only = i;
    if (n == 0) return *rule = RHG_WIN_EMPTY, RHG_TIE;
    if (n == 1) {   // one human: against the par
        if (sc[only].judged == 0) return *rule = RHG_WIN_EMPTY, RHG_TIE;
        if (rhg_area_accuracy(&sc[only]) + 1e-9 >= (f64)par) return *rule = RHG_WIN_PAR, only;
        return *rule = RHG_WIN_UNDER_PAR, RHG_HOUSE;
    }
    // the most points; equal points: the smaller mean |offset| of the hits, to 0.1 ms; still equal: a tie
    s32 best = -1;
    bool tie = false, by_timing = false;
    for (s32 i = 0; i < RHG_PLAYERS; i++) {
        if (!human[i]) continue;
        if (best < 0) {
            best = i, tie = false;
            continue;
        }
        const f64 dp = sc[i].points - sc[best].points;
        if (dp > 0.5) {
            best = i, tie = false, by_timing = false;
            continue;
        }
        if (dp < -0.5) continue;
        // equal points: timing (no hits at all: no timing to compare)
        if (!sc[i].hits || !sc[best].hits) {
            if (sc[i].hits || sc[best].hits) {   // (one hit something, the other nothing: can't be, with equal points, unless both 0 points)
                if (sc[i].hits > sc[best].hits) best = i, tie = false;
                by_timing = true;
            } else
                tie = true;
            continue;
        }
        const f64 mi = floor(sc[i].off_sum / sc[i].hits * 1000.0 / 60.0 * 10.0 + 0.5), mb = floor(sc[best].off_sum / sc[best].hits * 1000.0 / 60.0 * 10.0 + 0.5);
        if (mi < mb) best = i, tie = false, by_timing = true;
        else if (mi == mb) tie = true;
        else by_timing = true;
    }
    if (tie || best < 0 || (sc[best].points < 0.5 && !sc[best].hits)) return *rule = RHG_WIN_TIE, RHG_TIE;
    *rule = by_timing ? RHG_WIN_TIMING : RHG_WIN_POINTS;
    return best;
}

// --- the pause's hold ------------------------------------------------------------------------------------------------

void rhg_hold_pause(RhgHold *h, f64 last_f)
{
    memset(h, 0, sizeof *h);
    h->state = RHG_HOLD_PAUSED;
    h->at_f = last_f + 1.0;
    h->from_f = h->at_f - (f64)RHG_RESUME_TICKS;
    h->left_ms = RHG_RESUME_MS;
}

f64 rhg_hold_resume(RhgHold *h)
{
    h->state = RHG_HOLD_RESUMING;
    h->ticks = 0;
    h->left_ms = RHG_RESUME_MS;
    return h->from_f;
}

bool rhg_hold_step(RhgHold *h, f64 song_f)
{
    if (h->state != RHG_HOLD_RESUMING) return false;
    const f64 left = h->at_f - song_f;   // (song ticks)
    if (left < 0.5 || h->ticks >= (u32)RHG_RESUME_TICKS + 60u) {
        h->state = RHG_HOLD_NONE, h->left_ms = 0;
        return false;
    }
    h->ticks++;
    const f64 ms = left > (f64)RHG_RESUME_TICKS ? (f64)RHG_RESUME_MS : left * (1000.0 / 60.0);
    h->left_ms = (u32)(ms + 0.5);
    return true;
}
