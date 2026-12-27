// rhgmode.c — see rhgmode.h.
#include "rhgmode.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio.h"
#include "hud.h"
#include "hudgame.h"
#include "netplay.h"
#include "rhythmfight.h"
#include "rhythmfight_game.h"
#include "ui/pausemenu.h"
#include "ui_render.h"

_Static_assert(RHG_RESUME_MS == NETPLAY_RESUME_MS, "the Rhythm Game's 3-2-1 is the netplay gap's");

static f32 read_ini(const char *dir, const char *name, char *buf, size_t n)
{
    char p[640];
    snprintf(p, sizeof p, "%s/rhythm/%s", dir, name);
    FILE *f = fopen(p, "rb");
    buf[0] = 0;
    if (f) buf[fread(buf, 1, n - 1, f)] = 0, fclose(f);
    return 0.0F;
}

void rhgm_init(RhgMode *m, const char *content_dir, bool offline)
{
    memset(m, 0, sizeof *m);
    snprintf(m->content_dir, sizeof m->content_dir, "%s", content_dir ? content_dir : "");
    m->offline = offline;
    m->pick = m->last_pick = -1;
    // the hit feel and the lead-in as the rhythm mode has them (the studio's files in <content folder>/rhythm/)
    char text[4096], path[640];
    snprintf(path, sizeof path, "%s/rhythm/stick.toml", m->content_dir);
    m->stick = rh_stick_load(path);
    read_ini(m->content_dir, "studio.toml", text, sizeof text);
    m->lead_ms = (f32)rh_lead_parse(text);
    f32 lat;
    m->latency_ms = !offline && rh_latency_parse(text, &lat) ? lat : 0.0F;
    m->par = RHG_PAR_DEFAULT;
    m->sfx_gain = RHG_FIGHTER_SFX_GAIN;
    for (const char *p = text; *p;) {   // (studio.toml: fight = false; contest_par = 85; fighter_sfx_gain = 0.7)
        const size_t n = strcspn(p, "\n");
        char l[160], v[16];
        f32 x;
        snprintf(l, sizeof l, "%.*s", (int)(n < sizeof l - 1 ? n : sizeof l - 1), p);
        if (sscanf(l, " fight = %15s", v) == 1) m->fight_off = !strcmp(v, "false");
        if (sscanf(l, " contest_par = %f", &x) == 1 && x >= 0.0F && x <= 100.0F) m->par = x;
        if (sscanf(l, " fighter_sfx_gain = %f", &x) == 1 && x >= 0.0F && x <= 1.0F) m->sfx_gain = x;
        p += n + (p[n] ? 1 : 0);
    }
    const char *sc = SDL_getenv("SM_RHG_SCRIPT");
    if (sc) snprintf(m->script, sizeof m->script, "%s", sc);
    const char *bot = SDL_getenv("SM_RHG_BOT");   // "ms:miss%,ms:miss%,..." per port; "-" a real pad
    for (s32 i = 0; i < RHG_PLAYERS; i++) m->bot_ms[i] = -1;
    if (bot) {
        const char *p = bot;
        for (s32 i = 0; i < RHG_PLAYERS && *p; i++) {
            if (*p != '-') {
                int ms = 0, miss = 0;
                if (sscanf(p, "%d:%d", &ms, &miss) >= 1) m->bot_ms[i] = ms, m->bot_miss[i] = (u8)miss;
            }
            while (*p && *p != ',') p++;
            if (*p == ',') p++;
        }
        m->bot_on = 1;
    }
    m->bot_seed = 12345;
}

void rhgm_drop_match(RhgMode *m, AppAudio *audio)
{
    if (m->song_on && audio) app_audio_rhythm_song(audio, NULL, 0, 0, 0, 0.0, 1.0F);
    if (m->match) app_audio_set_music_quiet(audio, false), app_audio_set_fighter_gain(audio, 1.0F);   // (only the mode's own match: the studio's preview sets its own)
    if (m->match) SDL_Log("rhythm game: the match dropped (%s): the song and the chart stopped", m->hold.state == RHG_HOLD_PAUSED ? "left from the pause menu" : "left");
    rhg_match_destroy(m->match);
    m->match = NULL;
    rhythmfight_destroy(m->rf);
    m->rf = NULL;
    m->rf_armed = false, m->rf_tick = 0;
    memset(m->rf_sent, 0, sizeof m->rf_sent);
    free(m->pcm);
    m->pcm = NULL;
    m->song_on = m->end_sent = false;
    m->steps = m->end_steps = 0;
    memset(&m->hold, 0, sizeof m->hold);
}

void rhgm_free(RhgMode *m, AppAudio *audio)
{
    rhgm_drop_match(m, audio);
    rhgpv_destroy(m->pv, audio);
    m->pv = NULL;
    free(m->tracks);
    m->tracks = NULL;
}

// --- the song select -------------------------------------------------------------------------------------------------

static void open_select(RhgMode *m, AppAudio *audio)
{
    (void)audio;
    if (!m->tracks) m->tracks = calloc(1, sizeof *m->tracks);
    if (!m->tracks) return;
    rhg_scan(m->tracks, m->content_dir);   // (every visit: a chart saved in the studio since shows up)
    if (!m->pv) m->pv = rhgpv_create(m->offline);
    rhgsel_init(&m->sel, m->tracks->n, m->last_pick >= 0 && m->last_pick < m->tracks->n ? m->last_pick : 0);
    m->open = true;
    SDL_Log("rhythm game: the song select: %d tracks (%d charts without notes, %d without a song here, %d unreadable)", (int)m->tracks->n,
            (int)m->tracks->skipped_empty, (int)m->tracks->skipped_nosong, (int)m->tracks->skipped_bad);
    for (s32 i = 0; i < m->tracks->n; i++)
        SDL_Log("rhythm game:   %s: \"%s\" by %s, %d notes, %.0f BPM, %d s, %d stars", m->tracks->t[i].key, m->tracks->t[i].title, m->tracks->t[i].artist,
                (int)m->tracks->t[i].notes, (double)m->tracks->t[i].bpm, (int)(m->tracks->t[i].length_ms / 1000), (int)m->tracks->t[i].stars);
}

// SM_RHG_SCRIPT="tick:op;...": dev scripts for captures. ops: m<N> move N tracks, w<F> wheel notches, p pick, b back, d<Y> drag to Y (units), u let go.
static void run_script(RhgMode *m)
{
    const char *p = m->script;
    while (*p) {
        char *end;
        const unsigned long t = strtoul(p, &end, 10);
        if (*end != ':') break;
        p = end + 1;
        const char op = *p++;
        const double v = strtod(p, &end);
        p = end;
        if (t == m->sel.tick) {
            if (op == 'm') rhgsel_move(&m->sel, (s32)v);
            else if (op == 'w') rhgsel_wheel(&m->sel, (f32)v);
            else if (op == 'p') rhgsel_pick(&m->sel);
            else if (op == 'b') m->sel.back = true;
            else if (op == 'd') rhgsel_drag(&m->sel, true, (f32)v, 24.0F);
            else if (op == 'u') rhgsel_drag(&m->sel, false, 0.0F, 24.0F);
        }
        while (*p && *p != ';') p++;
        if (*p == ';') p++;
    }
}

void rhgm_watch(RhgMode *m, AppAudio *audio, const FSession *s, bool active)
{
    const bool stage = s && s->st.phase == SESSION_STAGE;
    if (m->open && (!s || !active || !stage)) m->open = false;   // (left the stage phase, or the mode, some other way than B or A)
    const RhgSelHere h = { m->open, active, stage, s && s->st.party.popup != PARTY_POPUP_NONE, m->covered, s ? s->st.tick : 0, m->seen_tick };
    if (!rhgsel_heard(&h) && rhgpv_busy(m->pv)) rhgpv_stop(m->pv, audio);
}

void rhgm_cover(RhgMode *m, bool covered) { m->covered = covered; }

bool rhgm_stage(RhgMode *m, AppAudio *audio, FSession *s, const PadFrame *in, bool active)
{
    if (!in) return active;
    if (!active) {
        if (m->open) m->open = false, rhgpv_stop(m->pv, audio);
        return false;
    }
    if (!m->open) open_select(m, audio);
    if (!m->tracks) return false;
    m->seen_tick = s->st.tick;
    bool human[RHG_PLAYERS];
    for (s32 i = 0; i < RHG_PLAYERS; i++) human[i] = i < SESSION_MAX_PLAYERS && s->st.menus.active[i];
    if (s->st.tick > s->st.phase_tick + 2) {   // (not on the tick the phase opens: the START that opened it is still in the pads)
        run_script(m);
        rhgsel_step(&m->sel, in, human);
    } else
        for (s32 i = 0; i < RHG_PLAYERS && i < SESSION_MAX_PLAYERS; i++) m->sel.prev_buttons[i] = in[i].buttons;
    if (m->tracks->n > 0 && !m->covered) rhgpv_update(m->pv, audio, m->tracks, m->sel.sel, (s32)m->sel.settled);
    if (m->sel.back) {
        m->open = false;
        rhgpv_stop(m->pv, audio);
        fsession_stage_back(s);
        m->sel.back = false;
        return true;
    }
    if (m->sel.chosen >= 0 && m->tracks->n > 0) {
        const s32 pick = m->sel.chosen;
        m->sel.chosen = -1;
        rhgpv_stop(m->pv, audio);
        rhgm_drop_match(m, audio);
        m->pick = pick, m->last_pick = pick;
        m->open = false;
        SDL_Log("rhythm game: picked %s (\"%s\")", m->tracks->t[pick].key, m->tracks->t[pick].title);
        // the match: its chart now (a bad one is reported and the select stays), the song at its first step
        char err[300];
        const RhgTrack *t = &m->tracks->t[pick];
        m->match = rhg_match_create(t, m->latency_ms, &m->stick, err, sizeof err);
        if (!m->match || !rhgpv_load_song(t, &m->pcm, &m->pcm_frames, &m->pcm_rate, &m->pcm_channels)) {
            SDL_Log("rhythm game: can't start %s: %s", t->key, m->match ? "the song won't decode" : err);
            rhgm_drop_match(m, audio);
            m->open = true;
            return true;
        }
        m->pick = pick;
        fsession_stage_commit(s);
        app_audio_set_music_quiet(audio, true);   // (from LOADING on: no music but the song, the theme's or the stage's, at any point)
        app_audio_set_fighter_gain(audio, m->sfx_gain);
        return true;
    }
    s->dl.count = 0;
    rhg_draw_select(&s->dl, m->tracks, &m->sel, rhgpv_playing(m->pv), "<content folder>/rhythm/");
    return true;
}

// --- the match -------------------------------------------------------------------------------------------------------

// A demo player: each note's lane pressed three ticks from its note's tick, its timing off by up to +-ms and a share of the notes skipped.
static PadFrame bot_pad(RhgMode *m, s32 port, f64 song_f)
{
    PadFrame pad;
    memset(&pad, 0, sizeof pad);
    const RhChart *c = m->match->chart;
    const f64 ms_to_ticks = 0.06;
    for (s32 i = 0; i < c->nnote; i++) {
        const RhNoteDef *n = &c->note[i];
        if ((f64)n->t < song_f - 30.0) continue;
        if ((f64)n->t > song_f + 30.0) break;
        // each note's noise: a function of (port, note), so a step sees the same offset every time
        u32 h = (u32)(i * 2654435761u) ^ (u32)(port * 40503u + 17u);
        h ^= h >> 13, h *= 0x5bd1e995u, h ^= h >> 15;
        if ((s32)(h % 100u) < (s32)m->bot_miss[port]) continue;
        const f64 off = ((f64)(h >> 8 & 1023u) / 1023.0 * 2.0 - 1.0) * (f64)m->bot_ms[port] * ms_to_ticks;
        const f64 at = (f64)n->t + off;
        if (song_f >= at && song_f < at + 3.0) {
            const PadFrame l = rhg_lane_pad(n->lane);
            pad.buttons |= l.buttons;
            if (l.sx) pad.sx = l.sx;
            if (l.cx) pad.cx = l.cx;
            if (l.l) pad.l = l.l;
            if (l.r) pad.r = l.r;
        }
    }
    return pad;
}

// The conductor's two fighters: a match of exactly two, on ports 1 and 2 (rhythmfight.c steers ports 0 and 1), both of one game the fight
// plays (rhythmfight_game.h: rf_games.c's list).
static bool fight_ok(const RhgMode *m, const FSession *s)
{
    if (m->fight_off) return false;
    s32 n = 0;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++)
        if (s->st.desc.slot[p].active) {
            if (p > 1 || !rf_game_ops_mgame(s->st.desc.slot[p].game) || s->st.desc.slot[p].game != s->st.desc.slot[0].game) return false;
            n++;
        }
    return n == 2;
}

// The fight's tick, after the seam: the conductor's pads for both fighters (a human's START kept), its targets the chart's notes from the
// song's clock (the match tick of song tick 0 fixed when the song starts: no drift correction), each contest area's winner handed to it at
// its finalize tick (one human under the par, or the CPU's area: the other fighter).
static void fight_tick(RhgMode *m, FSession *s, PadFrame in[SESSION_MAX_PLAYERS], f64 song_f)
{
    if (!fight_ok(m, s)) return;
    const World *w = &s->sim.world;
    if (!m->rf) {
        RfConfig cfg = { .bpm = 120.0F, .pack_params = true, .pack_turbo = true, .list = true, .seed = s->st.desc.seed };
        m->rf = rhythmfight_create(&cfg);
        if (!m->rf) return;
    }
    s->cpu_external = 3u;
    const RhChart *c = m->match->chart;
    if (!m->rf_armed && m->song_on && song_f > -1e8) {
        m->rf_armed = true;
        m->rf_origin = (s64)w->tick - (s64)llround(song_f);
        u32 *t = malloc(sizeof *t * (size_t)(c->nnote ? c->nnote : 1)), n = 0;
        for (s32 i = 0; t && i < c->nnote; i++)
            if (m->rf_origin + c->note[i].t > (s64)w->tick + 2) t[n++] = (u32)(m->rf_origin + c->note[i].t);
        rhythmfight_set_targets(m->rf, t, t ? n : 0, 0);
        free(t);
        RfBlow b[RH_CONTESTS];
        u32 nb = 0;
        for (s32 k = 0; k < c->ncontest; k++)
            b[nb++] = (RfBlow){ (u32)(m->rf_origin + c->contest[k].finalize), (u32)(m->rf_origin + c->contest[k].blow), c->contest[k].ko };
        if (nb) rhythmfight_set_blows(m->rf, b, nb);
        SDL_Log("rhythm game: the fight: %d notes, %d contest areas, song tick 0 at match tick %lld", (int)n, (int)nb, (long long)m->rf_origin);
    }
    for (s32 k = 0; k < c->ncontest; k++) {
        if (!m->match->area_done[k] || m->rf_sent[k]) continue;
        m->rf_sent[k] = true;
        s32 win = m->match->area_winner[k];
        if (win == RHG_HOUSE) {   // (one human under the par: the other fighter)
            win = -1;
            for (s32 p = 0; p < 2; p++)
                if (m->match->pl[p].on) win = 1 - p;
        } else if (win > 1)
            win = -1;
        rhythmfight_blow_winner(m->rf, (u32)k, win);
    }
    if (w->tick != m->rf_tick || !m->rf_tick) {   // (a paused step doesn't advance the world: the same pads again)
        m->rf_tick = w->tick;
        rhythmfight_step(m->rf, s, m->rf_out);
    }
    for (s32 p = 0; p < 2; p++) {
        const u16 keep = (u16)(in[p].buttons & PAD_START);
        in[p] = m->rf_out[p];
        in[p].buttons = (u16)((in[p].buttons & ~PAD_START) | keep);
    }
}

// The song's clock in song ticks: the audio's heard position, else (no device clock, or $SM_RHG_STEPCLOCK) the step count's.
static f64 song_clock(const RhgMode *m, AppAudio *audio)
{
    f64 heard = 0.0;
    const f64 step_clock = m->step0 + (f64)m->steps;
    return audio && app_audio_rhythm_clock(audio, &heard) && !SDL_getenv("SM_RHG_STEPCLOCK") ? heard * 60.0 : step_clock;
}

bool rhgm_match_tick(RhgMode *m, AppAudio *audio, FSession *s, PadFrame in[SESSION_MAX_PLAYERS], bool active)
{
    if (s) s->cpu_external = 0;   // (set again below while the fight steers a CPU slot)
    if (!m->match || !active) return false;
    // The song is the only music from the pick through the results (LOADING, the countdown, the match): the stage's own (the games' stream) and
    // a theme song drawn for the stage (a library song offered on it, played by the theme player) alike. Set every tick: nothing resets it mid-match.
    app_audio_set_music_quiet(audio, true);
    app_audio_set_fighter_gain(audio, m->sfx_gain);   // (the fighters' sounds a little under the song: studio.toml fighter_sfx_gain)
    if (s->st.phase == SESSION_RESULTS) {
        m->end_steps++;
        return false;
    }
    if (s->st.phase != SESSION_MATCH) return false;
    const World *w = &s->sim.world;
    // The pause menu: the pads are its (RESUME, QUIT, the camera), the song held where the last judged tick left it (rhgame.h RhgHold),
    // nothing judged. The tick the menu resumes on is a play tick (fsession.c pause_step steps the World on it): its pads are play's (the
    // seam, the conductor's), and the owner's resume press reaches the menu as a START, which no fighter acts on (B resumes too, and would be
    // a special). That tick is the World's step the pause cut off, so the song goes on from the tick after the last judged one.
    bool resume_tick = false;
    if (s->st.menus.paused) {
        if (m->song_on && m->hold.state != RHG_HOLD_PAUSED) {
            const f64 last = m->hold.state == RHG_HOLD_RESUMING ? m->hold.at_f - 1.0 : m->match->song_f;   // (paused again in a countdown: the same point)
            rhg_hold_pause(&m->hold, last);
            if (audio) app_audio_rhythm_song(audio, NULL, 0, 0, 0, 0.0, 1.0F);
            SDL_Log("rhythm game: paused after song tick %.1f (match tick %llu): the song held", last, (unsigned long long)w->tick);
        }
        const s32 o = s->st.menus.pause_owner;
        MenuState peek = s->st.menus;   // (the menu's own step on a copy: does this tick resume?)
        resume_tick = o >= 0 && o < SESSION_MAX_PLAYERS && !(s->st.menus.prev_buttons[o] & PAD_START) &&
                      pausemenu_step(&peek, &in[o], ui_pressed(&s->st.menus, in, o), pausemenu_has_lab(s->networked)) == PAUSE_RESUME;
        if (!resume_tick) {
            if (m->rf && fight_ok(m, s)) s->cpu_external = 3u;   // (the conductor's CPU slot stays its, not the engine's CPU)
            return false;
        }
        memset(&in[o], 0, sizeof in[o]);
        in[o].buttons = PAD_START;
        SDL_Log("rhythm game: the pause menu resumes at match tick %llu", (unsigned long long)w->tick);
    }
    if (m->hold.state == RHG_HOLD_PAUSED && !resume_tick) {   // resumed: the song from the countdown's length before the point; the match waits for it
        const f64 from = rhg_hold_resume(&m->hold);
        m->step0 = from - 1.0, m->steps = 0;   // (the step clock reads `from` on the countdown's first tick, as the device's does)
        if (audio) app_audio_rhythm_song(audio, m->pcm, m->pcm_frames, m->pcm_rate, m->pcm_channels, from / 60.0, 1.0F);
        SDL_Log("rhythm game: resumed: the song from song tick %.1f, the 3-2-1 to song tick %.1f (session tick %llu)", from, m->hold.at_f, (unsigned long long)s->st.tick);
    }
    bool stepped = false;   // (this tick's step counted: the countdown's)
    if (m->hold.state == RHG_HOLD_RESUMING) {
        m->steps++, stepped = true;
        if (rhg_hold_step(&m->hold, song_clock(m, audio))) {
            if (m->rf && fight_ok(m, s)) s->cpu_external = 3u;
            return true;
        }
        SDL_Log("rhythm game: play goes on at song tick %.1f (match tick %llu)", song_clock(m, audio), (unsigned long long)w->tick);
    }
    // the players: the human slots (a CPU slot has no pad and no score)
    for (s32 p = 0; p < RHG_PLAYERS && p < SESSION_MAX_PLAYERS; p++)
        rhg_match_player(m->match, p, s->st.desc.slot[p].active && !mslot_cpu(&s->st.desc.slot[p]));
    PadFrame pads[RHG_PLAYERS];
    memset(pads, 0, sizeof pads);
    f64 song_f = -1e9;
    if (!m->song_on) {
        if (w->go_tick && w->tick > w->go_tick && !s->st.timer) {   // the countdown is over: the song begins, a lead-in before its first tick
            m->song_on = true, m->steps = 0, m->step0 = -(f64)m->lead_ms * 0.06;
            if (audio) app_audio_rhythm_song(audio, m->pcm, m->pcm_frames, m->pcm_rate, m->pcm_channels, -(f64)m->lead_ms / 1000.0, 1.0F);
            SDL_Log("rhythm game: the song starts (lead-in %.1f s), %d notes, ends at song tick %d", (double)m->lead_ms / 1000.0, (int)m->match->chart->nnote, (int)m->match->end_tick);
        }
    }
    if (m->song_on && m->hold.state == RHG_HOLD_PAUSED)   // (the resume tick: the held point, judged already)
        song_f = m->hold.at_f - 1.0;
    else if (m->song_on) {
        if (!stepped) m->steps++;
        song_f = song_clock(m, audio);
        for (s32 p = 0; p < RHG_PLAYERS; p++) {
            if (!m->match->pl[p].on) continue;
            pads[p] = m->bot_on && m->bot_ms[p] >= 0 ? bot_pad(m, p, song_f) : in[p];
        }
        rhg_match_step(m->match, song_f, pads);
    }
    // THE SEAM for the fighters (research/ui/rhythm_fight.md): the sim gets no rhythm press. A human's pad is cut down to START (the pause menu)
    // and the fighters stand; whatever steers them (the rhythm fight's conductor, on rhg_match_chart / rhg_match_song_f / rhg_match_started)
    // writes in[0..] here, after this block, and nothing above reads it. RHG SEAM
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) {
        if (s->st.desc.slot[p].active && !mslot_cpu(&s->st.desc.slot[p])) {
            const u16 keep = (u16)(in[p].buttons & PAD_START);
            memset(&in[p], 0, sizeof in[p]);
            in[p].buttons = keep;
        }
    }
    if (m->song_on) m->match->par = m->par;
    fight_tick(m, s, in, song_f);
    if (m->match->ended && !m->end_sent) {   // the song is over: the match with it, the best score the winner
        m->end_sent = true;
        s32 order[RHG_PLAYERS];
        const s32 n = rhg_match_ranking(m->match, order);
        SDL_Log("rhythm game: the song ended: %d players", (int)n);
        for (s32 k = 0; k < n; k++) {
            RhgReport r;
            rhg_player_report(&m->match->pl[order[k]], &r);
            SDL_Log("rhythm game:   %d. P%d: %.0f points, %.1f%%, max combo %d, %d EXCELLENT %d GREAT %d GOOD %d MISS, %d extra presses, grade %c", (int)k + 1, (int)order[k] + 1, r.score,
                    r.accuracy, (int)r.max_combo, (int)r.counts[TTJ_EXCELLENT], (int)r.counts[TTJ_GREAT], (int)r.counts[TTJ_GOOD], (int)r.counts[TTJ_MISS], (int)r.extras, r.grade);
        }
        if (m->rf) {
            const RfStats *fs = rhythmfight_stats(m->rf);
            SDL_Log("rhythm game: the fight: %u targets, %u landed on their tick; filler %u segments; contest areas %u: %u with a winner, %u tied, %u blows landed of %u due",
                    (unsigned)fs->targets, (unsigned)fs->landed, (unsigned)fs->fill_segments, (unsigned)fs->blows, (unsigned)fs->blows_won, (unsigned)fs->blows_tied,
                    (unsigned)fs->blows_landed, (unsigned)fs->blows_due);
        }
        for (s32 k = 0; k < m->match->chart->ncontest; k++)
            SDL_Log("rhythm game:   contest %d: winner %d (rule %d)", (int)k + 1, (int)m->match->area_winner[k], (int)m->match->area_rule[k]);
        fsession_end_match(s, order, n);
        if (audio) app_audio_rhythm_song(audio, NULL, 0, 0, 0, 0.0, 1.0F);
    }
    return false;
}

// --- the overlays ----------------------------------------------------------------------------------------------------

void rhgm_overlay(RhgMode *m, const FSession *s, f32 ux0, f32 ux1, UiDrawList *dl)
{
    if (!m->match || !s) return;
    if (s->st.phase == SESSION_RESULTS) {
        rhg_draw_results(dl, m->match, (f32)m->end_steps / 40.0F);
        return;
    }
    if (s->st.phase != SESSION_MATCH) return;
    HudPlayer hp[RHG_PLAYERS];
    const s32 n = hud_players(s, hp, RHG_PLAYERS);
    f32 slot_x[RHG_PLAYERS];
    const char *names[RHG_PLAYERS] = { "P1", "P2", "P3", "P4" };
    for (s32 i = 0; i < RHG_PLAYERS; i++) slot_x[i] = -1.0F;
    for (s32 k = 0; k < n; k++)
        if (hp[k].port >= 0 && hp[k].port < RHG_PLAYERS && n > 0) slot_x[hp[k].port] = ux0 + (ux1 - ux0) * ((f32)hp[k].slot + 0.5F) / (f32)n;
    rhg_draw_match(dl, m->match, slot_x, names, ux0, ux1);
    if (m->hold.state == RHG_HOLD_RESUMING && !s->st.menus.paused) hud_resume_countdown(m->hold.left_ms, RHG_RESUME_MS, dl);   // (the netplay gap's 3-2-1)
}

// --- the mouse -------------------------------------------------------------------------------------------------------

bool rhgm_mouse(RhgMode *m, const SDL_Event *ev, f32 ww, f32 wh, const f32 vis[4])
{
    if (!m->open || !m->tracks) return false;
    f32 x = 0.0F, y = 0.0F;
    if (ev->type == SDL_EVENT_MOUSE_WHEEL) {
        rhgsel_wheel(&m->sel, -ev->wheel.y * (ev->wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0F : 1.0F));
        return true;
    }
    if (ev->type == SDL_EVENT_MOUSE_MOTION) x = ev->motion.x, y = ev->motion.y;
    else if (ev->type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev->type == SDL_EVENT_MOUSE_BUTTON_UP) x = ev->button.x, y = ev->button.y;
    else return false;
    x = vis[0] + x / (ww > 0.0F ? ww : 1.0F) * (vis[2] - vis[0]);
    y = vis[1] + y / (wh > 0.0F ? wh : 1.0F) * (vis[3] - vis[1]);
    if (ev->type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev->button.button == SDL_BUTTON_LEFT) {
        m->mouse_down = true, m->mouse_x0 = x, m->mouse_y0 = y;
        rhgsel_drag(&m->sel, true, y, 24.0F);
        return true;
    }
    if (ev->type == SDL_EVENT_MOUSE_MOTION && m->mouse_down) {
        rhgsel_drag(&m->sel, true, y, 24.0F);
        return true;
    }
    if (ev->type == SDL_EVENT_MOUSE_BUTTON_UP && ev->button.button == SDL_BUTTON_LEFT && m->mouse_down) {
        m->mouse_down = false;
        const bool click = fabsf(y - m->mouse_y0) < 1.5F && fabsf(x - m->mouse_x0) < 1.5F;
        rhgsel_drag(&m->sel, false, y, 24.0F);
        if (click) {   // a click on a card: the selected one plays, another one comes round
            const s32 base = (s32)lroundf(m->sel.pos);
            for (s32 k = -4; k <= 4; k++) {
                const RhgCard c = rhgsel_card((f32)(base + k) - m->sel.pos, m->tracks->n);
                if (c.alpha > 0.3F && fabsf(y - c.y) < c.h * 0.5F && x > c.x - c.w * 0.5F && x < c.x + c.w * 0.5F) {
                    if (k == 0) rhgsel_pick(&m->sel);
                    else rhgsel_goto(&m->sel, ((base + k) % m->tracks->n + m->tracks->n) % m->tracks->n);
                    break;
                }
            }
        }
        return true;
    }
    return false;
}
