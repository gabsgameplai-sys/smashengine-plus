// app_rhgame — the Rhythm Game mode's rules with no window: a press's window to its judgment, the combo, the accuracy and the score, each
// player judged on their own against the whole chart, the popups, the ranking, the track scan (empty, no notes, no song) and the song select's
// wheel (rhgame.h); the shared highway (rhythm_highway.h) with a view a player; the preview (rhgpreview.h) against a stand-in for the app's
// music path: stopped mid-load and mid-play, no preview voice is left and a decode finishing after it never starts; the select's watch rule.
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "covertag.h"
#include "rhgame.h"
#include "rhgpreview.h"
#include "rhythm_highway.h"

static int fails;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } else printf("ok: %s\n", msg); } while (0)

static void put_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (f) { fputs(text, f); fclose(f); }
}

// The app's preview voice (audio.c app_audio_preview), stood in for: one voice, the samples it plays, where, and how many were started.
static const AuPcm *g_pv_pcm;
static f64 g_pv_pos;
static s32 g_pv_starts;
void app_audio_preview(AppAudio *a, const AuPcm *pcm, f64 start_s, f32 fade_s)
{
    (void)a, (void)fade_s;
    g_pv_pcm = pcm && pcm->frames ? pcm : NULL;
    g_pv_pos = start_s;
    if (g_pv_pcm) g_pv_starts++;
}
bool app_audio_preview_pos(const AppAudio *a, f64 *s)
{
    (void)a;
    if (!g_pv_pcm) return false;
    if (s) *s = g_pv_pos;
    return true;
}

// A stereo WAV whose channels differ (left a ramp up, right a ramp down), `seconds` long at 48 kHz.
static void put_wav(const char *path, s32 seconds)
{
    const u32 rate = 48000, frames = rate * (u32)seconds, bytes = frames * 4;
    FILE *f = fopen(path, "wb");
    if (!f) return;
    const u8 hdr[44] = { 'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 2, 0,
                         0x80, 0xBB, 0, 0, 0x00, 0xEE, 0x02, 0, 4, 0, 16, 0, 'd', 'a', 't', 'a', 0, 0, 0, 0 };
    u8 h[44];
    memcpy(h, hdr, sizeof h);
    const u32 riff = 36 + bytes;
    memcpy(h + 4, &riff, 4), memcpy(h + 40, &bytes, 4);
    fwrite(h, 1, sizeof h, f);
    for (u32 i = 0; i < frames; i++) {
        const s16 v[2] = { (s16)((s32)(i % 2000) * 8 - 8000), (s16)(8000 - (s32)(i % 3000) * 5) };
        fwrite(v, sizeof v, 1, f);
    }
    fclose(f);
}

// A track's picture: the library's art, else an image or a video beside the song, else the song's own embedded cover; and that cover found
// in an ID3v2.3 tag (a back cover, then the front one, which wins) and in a FLAC PICTURE block.
static void art_tests(const char *dir)
{
    char p[700];
    RhgTrack t;
    memset(&t, 0, sizeof t);
    snprintf(t.song_path, sizeof t.song_path, "%s/a.mp3", dir);
    put_file(t.song_path, "x");
    rhg_track_art(&t, dir, NULL);
    CHECK(!strcmp(t.art_path, t.song_path), "an MP3 with nothing beside it: its embedded cover is asked for");
    snprintf(p, sizeof p, "%s/a.mp4", dir), put_file(p, "x");
    rhg_track_art(&t, dir, NULL);
    CHECK(!strcmp(t.art_path, p), "a video beside it with its name: a frame of that");
    snprintf(p, sizeof p, "%s/a.png", dir), put_file(p, "x");
    rhg_track_art(&t, dir, NULL);
    CHECK(!strcmp(t.art_path, p), "an image beside it with its name: that");
    snprintf(p, sizeof p, "%s/lib.jpg", dir), put_file(p, "x");
    rhg_track_art(&t, dir, "lib.jpg");
    CHECK(!strcmp(t.art_path, p), "the library's art first");
    rhg_track_art(&t, dir, "missing.jpg");
    CHECK(strstr(t.art_path, "/a.png") != NULL, "the library's art missing here: the next one");
    snprintf(t.song_path, sizeof t.song_path, "%s/b.wav", dir);
    rhg_track_art(&t, dir, NULL);
    CHECK(!t.art_path[0], "a WAV with nothing beside it: no picture (the placeholder)");
    // ID3v2.3: TIT2, an APIC back cover (type 4), an APIC front cover (type 3, UTF-16 description), padding
    u8 b[256];
    size_t n = 10;
    memset(b, 0, sizeof b);
    const u8 tit[] = { 'T', 'I', 'T', '2', 0, 0, 0, 3, 0, 0, 0, 'h', 'i' };
    memcpy(b + n, tit, sizeof tit), n += sizeof tit;
    const u8 back[] = { 'A', 'P', 'I', 'C', 0, 0, 0, 18, 0, 0, 0, 'i', 'm', 'a', 'g', 'e', '/', 'j', 'p', 'g', 0, 4, 'd', 0, 'B', 'A', 'C', 'K' };
    memcpy(b + n, back, sizeof back), n += sizeof back;
    const u8 front[] = { 'A', 'P', 'I', 'C', 0, 0, 0, 23, 0, 0, 1, 'i', 'm', 'a', 'g', 'e', '/', 'p', 'n', 'g', 0, 3, 0xFF, 0xFE, 'd', 0, 0, 0, 'F', 'R', 'O', 'N', 'T' };
    memcpy(b + n, front, sizeof front), n += sizeof front;
    const size_t tag = n - 10 + 16;   // (16 bytes of padding after the frames)
    memcpy(b, "ID3\x03\x00\x00", 6);
    b[6] = (u8)(tag >> 21 & 0x7F), b[7] = (u8)(tag >> 14 & 0x7F), b[8] = (u8)(tag >> 7 & 0x7F), b[9] = (u8)(tag & 0x7F);
    size_t off = 0, len = 0;
    CHECK(covertag_find(b, 10 + tag, &off, &len) && len == 5 && !memcmp(b + off, "FRONT", 5), "ID3v2.3: the front cover's bytes (over the back cover)");
    CHECK(!covertag_find(b, 10 + 20, &off, &len), "a tag cut short: no cover");
    // FLAC: STREAMINFO (34 bytes), then the last block a PICTURE
    memset(b, 0, sizeof b);
    memcpy(b, "fLaC", 4);
    b[4] = 0, b[7] = 34;
    const size_t q = 8 + 34;
    const u8 pic[] = { 0, 0, 0, 3, 0, 0, 0, 9, 'i', 'm', 'a', 'g', 'e', '/', 'p', 'n', 'g', 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 24, 0, 0, 0, 0,
                       0, 0, 0, 4, 'P', 'I', 'C', '!' };
    b[q] = 0x86, b[q + 3] = (u8)sizeof pic;
    memcpy(b + q + 4, pic, sizeof pic);
    CHECK(covertag_find(b, q + 4 + sizeof pic, &off, &len) && len == 4 && !memcmp(b + off, "PIC!", 4), "FLAC: the PICTURE block's bytes");
    snprintf(p, sizeof p, "%s/c.flac", dir);
    FILE *f = fopen(p, "wb");
    if (f) fwrite(b, 1, q + 4 + sizeof pic + 100, f), fclose(f);
    u8 *got = covertag_read(p, &len);
    CHECK(got && len == 4 && !memcmp(got, "PIC!", 4), "a FLAC file's cover read from its head");
    free(got);
    got = covertag_read(t.song_path, &len);
    CHECK(!got, "a file with no tag: no cover");
}

// The preview, stopped every way the select is left: mid-play, mid-load (a decode on its thread), and what a stop leaves behind.
static void preview_tests(const char *dir)
{
    RhgTrackList *L = calloc(1, sizeof *L);
    L->n = 2;
    for (s32 i = 0; i < 2; i++) {
        snprintf(L->t[i].key, sizeof L->t[i].key, "t%d", (int)i);
        snprintf(L->t[i].song_path, sizeof L->t[i].song_path, "%s/song%d.wav", dir, (int)i);
        put_wav(L->t[i].song_path, i ? 20 : 3);
        L->t[i].preview_ms = 500;
    }
    // mid-play (decoded in place, as a screenshot run does)
    RhgPreview *pv = rhgpv_create(true);
    rhgpv_update(pv, NULL, L, 0, 3);
    CHECK(!g_pv_pcm && !rhgpv_busy(pv), "no preview while the wheel is still spinning");
    rhgpv_update(pv, NULL, L, 0, 12);
    CHECK(g_pv_pcm && g_pv_pcm->channels == 2 && rhgpv_playing(pv), "settled: the preview plays, in stereo");
    CHECK(g_pv_pcm && fabs(g_pv_pos - 0.5) < 1e-9, "from the track's preview point");
    rhgpv_stop(pv, NULL);
    CHECK(!g_pv_pcm && !rhgpv_busy(pv) && !rhgpv_playing(pv), "left mid-play: no preview voice is left");
    const s32 starts = g_pv_starts;
    rhgpv_stop(pv, NULL);
    CHECK(g_pv_starts == starts && !g_pv_pcm, "a second stop asks nothing of the audio");
    rhgpv_update(pv, NULL, L, 0, 20);
    CHECK(g_pv_pcm && g_pv_starts == starts + 1, "back on the select: it starts again (from its cache)");
    rhgpv_stop(pv, NULL);
    rhgpv_destroy(pv, NULL);
    // mid-load: the decode runs on its thread; the select is left before it finishes, and it finishes after
    for (s32 round = 0; round < 3; round++) {
        pv = rhgpv_create(false);
        g_pv_pcm = NULL;
        const s32 s0 = g_pv_starts;
        rhgpv_update(pv, NULL, L, 1, 12);   // (asks for track 1's decode: 20 s of stereo)
        CHECK(rhgpv_busy(pv) && !g_pv_pcm, "settled on a track: its decode is under way, nothing plays yet");
        rhgpv_stop(pv, NULL);
        CHECK(!rhgpv_busy(pv), "left mid-load: the decode is abandoned");
        SDL_Delay(400);   // (the decode finishes now, after the select was left)
        rhgpv_update(pv, NULL, L, 1, 0);   // (the next visit's first, still spinning, update: a finished stray decode would show up here)
        CHECK(!g_pv_pcm && g_pv_starts == s0, "a decode that finishes after leaving never starts");
        rhgpv_destroy(pv, NULL);
    }
    // a song that won't decode: the preview of the track before it doesn't play on, and it isn't asked for again every frame
    pv = rhgpv_create(true);
    rhgpv_update(pv, NULL, L, 0, 12);
    CHECK(g_pv_pcm != NULL, "track 0 previews");
    snprintf(L->t[1].song_path, sizeof L->t[1].song_path, "%s/missing.wav", dir);
    rhgpv_update(pv, NULL, L, 1, 12);
    CHECK(!g_pv_pcm, "landing on a song that won't decode fades the last preview out");
    rhgpv_stop(pv, NULL);
    rhgpv_destroy(pv, NULL);
    // the watch's rule (rhgmode.c rhgm_watch)
    RhgSelHere h = { true, true, true, false, false, 100, 99 };
    CHECK(rhgsel_heard(&h), "on the select, stepping: heard");
    h.seen_tick = 97;
    CHECK(!rhgsel_heard(&h), "the select's step hasn't run for three ticks (another screen took the stage phase): not heard");
    h.seen_tick = 100, h.popup = true;
    CHECK(!rhgsel_heard(&h), "a popup over it: not heard");
    h.popup = false, h.covered = true;
    CHECK(!rhgsel_heard(&h), "the shell's pages over it, or the app paused: not heard");
    h.covered = false, h.active = false;
    CHECK(!rhgsel_heard(&h), "the room's theme changed (the mode off): not heard");
    h.active = true, h.stage_phase = false;
    CHECK(!rhgsel_heard(&h), "the session left the stage phase: not heard");
    h.stage_phase = true, h.open = false;
    CHECK(!rhgsel_heard(&h), "the select closed (B, a pick): not heard");
    free(L);
}



// notes at 1 s, 2 s, 3 s, 4 s: ticks 60, 120, 180, 240
static const char *kNotes = "format = 2\nnotes = [\"1000ms A\", \"2000ms B\", \"3000ms A\", \"4000ms X\"]\nend = 300\n";

static RhgMatch *make(const char *dir)
{
    char path[600], err[200];
    snprintf(path, sizeof path, "%s/rhythm/t.toml", dir);
    RhgTrack t;
    memset(&t, 0, sizeof t);
    snprintf(t.chart_path, sizeof t.chart_path, "%s", path);
    RhgMatch *m = rhg_match_create(&t, 0.0F, NULL, err, sizeof err);
    if (!m) printf("    %s\n", err);
    return m;
}

// --- the highway's note faces are each one translucent shape (rhythm_highway.c, engine/render/uishape.h) -------------------------
// A fading note (a hit's flash, a miss) and the half-alpha rims and gates are drawn with colour alpha below 1, so a point covered by two of
// a face's triangles is blended twice (the dots, spokes and seams of 2026-12-28). Sample every face's triangles on a fine grid (offsets
// that never land on a shared edge) and count the triangles over each point: never more than one. (The faces' lines, the trigger's and the
// D-pad's lit top edges, are single strokes over the fill, and the letters are text: not triangles.)
static bool glyph_ink(const UiCmd *c, bool cstick)
{
    const u32 rgb = c->rgba & 0x00FFFFFFu;   // (not the face: the stick's arrow, over the cap as the letters are over the fill, by its ink colours)
    if (rgb == 0x002020FFu) return true;   // (and the first player's ring round a flash: a mark beside the face, which the wider faces reach into)
    return rgb == (ui_rgba(12, 14, 24, 0) & 0x00FFFFFFu) || rgb == (ui_rgba(255, 220, 220, 0) & 0x00FFFFFFu) || (cstick && rgb == 0x00FFFFFFu);
}
static s32 tri_cover(const UiDrawList *dl, s32 from, f32 x, f32 y, bool cstick)
{
    s32 n = 0;
    for (s32 i = from; i < dl->count; i++) {
        const UiCmd *c = &dl->cmd[i];
        if (c->kind != UI_CMD_TRI || glyph_ink(c, cstick)) continue;
        f32 tx, ty;
        memcpy(&tx, &c->arg[0], sizeof tx), memcpy(&ty, &c->arg[1], sizeof ty);
        const f32 e0 = (c->w - c->x) * (y - c->y) - (c->h - c->y) * (x - c->x), e1 = (tx - c->w) * (y - c->h) - (ty - c->h) * (x - c->w),
                  e2 = (c->x - tx) * (y - ty) - (c->y - ty) * (x - tx);
        if ((e0 > 0.0F && e1 > 0.0F && e2 > 0.0F) || (e0 < 0.0F && e1 < 0.0F && e2 < 0.0F)) n++;
    }
    return n;
}

static void test_faces(void)
{
    static TtJudge j;
    static UiDrawList dl;
    const RhwLayout L = rhw_layout_play();
    static const u8 dirs[3] = { 0, TT_DIR_R, TT_DIR_L | TT_DIR_R };
    s32 worst = 0, faces = 0, covered = 0, twice = 0;
    for (s32 lane = 0; lane < TTL_COUNT; lane++)
        for (s32 d = 0; d < ((lane == TTL_STICK || lane == TTL_CSTICK) ? 3 : 1); d++)
            for (s32 state = 0; state < 3; state++) {   // open (whole), a hit's flash mid-fade, a miss fading past the line
                memset(&j, 0, sizeof j);
                j.n = 1, j.last_note = -1, j.extra_tick = -1000;
                TtNote *nt = &j.notes[0];
                nt->lane = (u8)lane, nt->dirs = dirs[d], nt->tick = state == 0 ? 300 : 240;
                snprintf(nt->label, sizeof nt->label, "%s", lane == TTL_A ? "A" : "B");
                if (state == 1) nt->judgment = TTJ_GREAT, nt->judged_at = 232;   // (8 ticks old: alpha 151)
                if (state == 2) nt->judgment = TTJ_MISS, nt->judged_at = 230;    // (10 ticks old: alpha 180)
                static TtJudge j2;   // (the second player hit it long ago: no flash of theirs, only the first player's and its ring)
                j2 = j;
                j2.notes[0].judgment = TTJ_GOOD, j2.notes[0].judged_at = 100;
                const RhwView v[2] = { { &j, NULL, -1, 0xFF2020FFu }, { &j2, NULL, -1, 0xFFFF2020u } };
                dl.count = 0;
                rhw_draw(&dl, &L, v, state == 1 ? 2 : 1, 240.0, 240, NULL, NULL, 0);   // (a flash with two views: the players' rings too)
                f32 x0 = 1e9F, y0 = 1e9F, x1 = -1e9F, y1 = -1e9F;
                for (s32 i = 0; i < dl.count; i++) {
                    const UiCmd *c = &dl.cmd[i];
                    if (c->kind != UI_CMD_TRI) continue;
                    f32 tx, ty;
                    memcpy(&tx, &c->arg[0], sizeof tx), memcpy(&ty, &c->arg[1], sizeof ty);
                    x0 = fminf(x0, fminf(c->x, fminf(c->w, tx))), x1 = fmaxf(x1, fmaxf(c->x, fmaxf(c->w, tx)));
                    y0 = fminf(y0, fminf(c->y, fminf(c->h, ty))), y1 = fmaxf(y1, fmaxf(c->y, fmaxf(c->h, ty)));
                }
                if (x1 < x0) continue;   // (Z: a box and its border, rects side by side)
                faces++;
                for (f32 y = y0 + 0.0137F; y < y1; y += 0.0711F)
                    for (f32 x = x0 + 0.0291F; x < x1; x += 0.0693F) {
                        const s32 n = tri_cover(&dl, 0, x, y, lane == TTL_CSTICK);
                        if (n > worst) worst = n;
                        covered += n > 0, twice += n > 1;
                    }
            }
    printf("    %d faces sampled, %d points covered, %d of them by two triangles\n", (int)faces, (int)covered, (int)twice);
    CHECK(faces == 3 * (TTL_COUNT - 1) + 2 * 2 * 3 + 1 && covered > 0, "every face but Z's box is drawn as triangles, open, flashing and missed (Z's flash: its ring)");
    CHECK(worst == 1, "no point of a note face is under two of its triangles, its feathered edge included (a fading note blends once: no dots, spokes or seams)");

    // A dense chart (a note every 6 ticks across the lanes, half of them hits flashing for four players): the faces' triangles stay within the
    // match overlay's draw list (UI_DL_MAX commands; main.c gives the Rhythm Game's overlay a list of its own), and the time it takes to build.
    // (The faces of 2026-12-23 took 1221 commands here; the one-shape faces with their feathered edges ~3.5x that.)
    memset(&j, 0, sizeof j);
    j.last_note = -1, j.extra_tick = -1000;
    for (s32 i = 0; i < 120; i++) {
        TtNote *nt = &j.notes[j.n++];
        nt->tick = 150 + i * 6, nt->lane = (u8)(i % TTL_COUNT), nt->dirs = (u8)(i % 3 == 0 ? TT_DIR_U : 0);
        snprintf(nt->label, sizeof nt->label, "A");
        if (nt->tick <= 240) nt->judgment = (i & 1) ? TTJ_EXCELLENT : TTJ_MISS, nt->judged_at = nt->tick;
    }
    const RhwView v4[4] = { { &j, NULL, -1, 0xFF2020FFu }, { &j, NULL, -1, 0xFFFF2020u }, { &j, NULL, -1, 0xFF20FF20u }, { &j, NULL, -1, 0xFF20FFFFu } };
    const u64 t0 = SDL_GetTicksNS();
    for (s32 r = 0; r < 100; r++) dl.count = 0, rhw_draw(&dl, &L, v4, 4, 240.0, 240, NULL, NULL, 0);
    const f64 us = (f64)(SDL_GetTicksNS() - t0) / 100.0 / 1000.0;
    printf("    dense highway, four players: %d commands, %.0f us a frame to build\n", (int)dl.count, us);
    CHECK(dl.count < UI_DL_MAX * 3 / 4, "a dense highway for four players fits a draw list with a quarter to spare (the overlay's strips and popups)");
}

int main(void)
{
    char dir[] = "/tmp/rhgame_test_XXXXXX";
    if (!mkdtemp(dir)) return 2;
    char p[600];
    snprintf(p, sizeof p, "%s/rhythm", dir);
    mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/rhythm/t.toml", dir);
    put_file(p, kNotes);

    // --- the windows -------------------------------------------------------------------------------------------------
    RhgMatch *m = make(dir);
    CHECK(m != NULL && m->chart->nnote == 4, "a match loads the chart's four notes");
    if (!m) return 1;
    rhg_match_player(m, 0, true);
    s32 j0 = rhg_match_press(m, 0, TTL_A, 60.0, 60);
    CHECK(j0 == TTJ_EXCELLENT, "a press on the note is EXCELLENT");
    s32 j1 = rhg_match_press(m, 0, TTL_B, 120.0 + 2.0, 122);
    CHECK(j1 == TTJ_EXCELLENT, "2 ticks late (33 ms) is still EXCELLENT");
    s32 j2 = rhg_match_press(m, 0, TTL_A, 180.0 - 4.0, 176);
    CHECK(j2 == TTJ_GREAT, "4 ticks early (66 ms) is GREAT");
    s32 j3 = rhg_match_press(m, 0, TTL_X, 240.0 + 7.0, 247);
    CHECK(j3 == TTJ_GOOD, "7 ticks late (116 ms) is GOOD");
    RhgReport r;
    rhg_player_report(&m->pl[0], &r);
    CHECK(r.judged == 4 && r.counts[TTJ_EXCELLENT] == 2 && r.counts[TTJ_GREAT] == 1 && r.counts[TTJ_GOOD] == 1 && r.counts[TTJ_MISS] == 0, "the four are counted by judgment");
    CHECK(r.combo == 4 && r.max_combo == 4, "no miss: the combo is 4");
    // 1000*(1+0/20) + 1000*(1+1/20) + 700*(1+2/20) + 400*(1+3/20)
    CHECK(fabs(r.score - (1000.0 + 1050.0 + 770.0 + 460.0)) < 1e-6, "score: base 1000/700/400 times 1 + combo/20");
    CHECK(fabs(r.accuracy - 81.25) < 1e-6, "accuracy (in %): 1 / .75 / .5 weights averaged over the notes");
    CHECK(r.grade == 'B', "a 81 % run is a B");
    rhg_match_destroy(m);

    // --- matched too far, never matched ------------------------------------------------------------------------------
    m = make(dir);
    rhg_match_player(m, 0, true);
    s32 w = rhg_match_press(m, 0, TTL_A, 60.0 + 10.0, 70);
    CHECK(w == TTJ_MISS, "a press 10 ticks off its note (beyond GOOD, inside 12) is a MISS");
    s32 none = rhg_match_press(m, 0, TTL_Y, 150.0, 150);
    CHECK(none == TTJ_NONE, "a press on a lane with no note near is an extra, not a judgment");
    rhg_player_report(&m->pl[0], &r);
    CHECK(r.extras == 1 && r.combo == 0, "the extra is counted and the combo stays at 0");
    PadFrame idle[RHG_PLAYERS];
    memset(idle, 0, sizeof idle);
    rhg_match_step(m, 60.0, idle);
    m->started = true;
    rhg_match_step(m, 400.0, idle);
    rhg_player_report(&m->pl[0], &r);
    CHECK(m->ended && r.judged == 4 && r.counts[TTJ_MISS] == 4, "a player who never presses MISSes every note when the chart ends");
    CHECK(r.score == 0.0 && r.accuracy == 0.0 && r.grade == 'D', "an all-MISS run scores 0, accuracy 0, grade D");
    rhg_match_destroy(m);

    // --- the combo breaks and builds again ---------------------------------------------------------------------------
    m = make(dir);
    rhg_match_player(m, 0, true);
    rhg_match_press(m, 0, TTL_A, 60.0, 60);
    rhg_match_press(m, 0, TTL_B, 120.0, 120);
    m->started = true;
    rhg_match_step(m, 200.0, idle);   // the note at 180 passes unhit: its MISS lands 12 ticks later
    rhg_match_press(m, 0, TTL_X, 240.0, 240);
    rhg_player_report(&m->pl[0], &r);
    CHECK(r.counts[TTJ_MISS] == 1 && r.max_combo == 2 && r.combo == 1, "a MISS breaks the combo; the best run is kept, the new one counts again");
    rhg_match_destroy(m);

    // --- two players, the whole chart each, on their own -------------------------------------------------------------
    m = make(dir);
    rhg_match_player(m, 0, true);
    rhg_match_player(m, 2, true);
    for (s32 k = 0; k < 4; k++) {
        static const s32 lane[4] = { TTL_A, TTL_B, TTL_A, TTL_X };
        const f64 tick = 60.0 * (k + 1) + (k == 1 ? 6.0 : 0.0);
        rhg_match_press(m, 0, lane[k], tick, (s32)tick);
        if (k < 2) rhg_match_press(m, 2, lane[k], 60.0 * (k + 1), 60 * (k + 1));
    }
    RhgReport a, b;
    rhg_player_report(&m->pl[0], &a);
    rhg_player_report(&m->pl[2], &b);
    CHECK(a.judged == 4 && b.judged == 2, "each player's presses take only their own notes (the other's did not use them up)");
    s32 ports[RHG_PLAYERS];
    s32 n = rhg_match_ranking(m, ports);
    CHECK(n == 2 && ports[0] == 0 && ports[1] == 2, "the ranking has the players that are on, best score first");
    CHECK(rhg_match_press(m, 1, TTL_A, 60.0, 60) == TTJ_NONE, "a player who is off has no judgments");
    {   // the highway (rhythm_highway.h), a view a player: a note one player has hit and the other hasn't judged stays drawn whole
        static UiDrawList dl;
        const RhwLayout L = rhw_layout_play();
        f64 ahead;
        const f64 behind = rhw_span(&L, &ahead);
        f64 tts;
        CHECK(fabs(behind - timingtest_highway_span(&tts)) < 1e-9 && fabs(ahead - tts) < 1e-9, "the play layout's span is the timing test's");
        RhwView v[2] = { { &m->pl[0].play->judge, m->pl[0].play->hold, -1, 0xFF0000FFu }, { &m->pl[2].play->judge, m->pl[2].play->hold, -1, 0xFFFF0000u } };
        RhgMatch *m2 = make(dir);   // (a fresh judge: nobody has judged anything)
        rhg_match_player(m2, 0, true);
        const RhwView fresh = { &m2->pl[0].play->judge, m2->pl[0].play->hold, -1, 0 };
        dl.count = 0, rhw_draw(&dl, &L, &fresh, 1, 238.0, 238, NULL, NULL, 0);
        const s32 n_open = dl.count;   // the X note at 240 whole, nothing judged
        dl.count = 0, rhw_draw(&dl, &L, &v[0], 1, 238.0, 238, NULL, NULL, 0);
        const s32 n_p0 = dl.count;     // P1 hit it at 240: no note (its flash only once it is judged: none at 238)
        dl.count = 0, rhw_draw(&dl, &L, v, 2, 238.0, 238, NULL, NULL, 0);
        const s32 n_both = dl.count;
        CHECK(n_both > n_p0 && n_open > 0, "with P3 still to judge the note, the two players' highway draws it whole");
        dl.count = 0, rhw_draw(&dl, &L, &fresh, 1, -1e9, -1000000000, NULL, NULL, 0);
        const s32 n_far = dl.count;
        dl.count = 0, rhw_draw(&dl, &L, &fresh, 1, 5000.0, 5000, NULL, NULL, 0);   // (long after: every note gone by, no press)
        CHECK(n_far == dl.count, "before the clock starts nothing but the lanes is drawn (no stale extra-press mark)");
        rhg_match_destroy(m2);
    }
    rhg_match_destroy(m);
    test_faces();

    // --- popups: several at once, newest first, they age out ---------------------------------------------------------
    m = make(dir);
    rhg_match_player(m, 0, true);
    m->frame = 100;
    rhg_match_press(m, 0, TTL_A, 60.0, 60);
    rhg_match_press(m, 0, TTL_B, 120.0, 120);
    rhg_match_press(m, 0, TTL_A, 180.0, 180);
    const RhgPopup *pop[RHG_POPUPS];
    s32 np = rhg_player_popups(&m->pl[0], 101, pop, RHG_POPUPS);
    CHECK(np == 3 && pop[0]->id > pop[1]->id && pop[1]->id > pop[2]->id, "three popups live at once, the newest first");
    np = rhg_player_popups(&m->pl[0], 100 + RHG_POPUP_LIFE + 1, pop, RHG_POPUPS);
    CHECK(np == 0, "popups are gone after their life");
    rhg_match_destroy(m);

    // --- the track scan ----------------------------------------------------------------------------------------------
    RhgTrackList L;
    memset(&L, 0, sizeof L);
    rhg_scan(&L, dir);
    CHECK(L.n == 0 && L.skipped_nosong == 1, "a chart whose song is missing is not listed");
    snprintf(p, sizeof p, "%s/rhythm/song.wav", dir);
    put_file(p, "RIFF");
    snprintf(p, sizeof p, "%s/rhythm/t.toml", dir);
    put_file(p, "music = \"song.wav\"\nformat = 2\nnotes = [\"1000ms A\", \"2000ms B\", \"3000ms A\", \"4000ms X\"]\nend = 300\n");
    memset(&L, 0, sizeof L);
    rhg_scan(&L, dir);
    CHECK(L.n == 1 && L.t[0].notes == 4, "a chart with notes and a song is a track");
    CHECK(L.t[0].first_ms == 1000 && L.t[0].length_ms >= 4000, "the track knows its first note and its length");
    snprintf(p, sizeof p, "%s/rhythm/e.toml", dir);
    put_file(p, "music = \"song.wav\"\nformat = 2\nnotes = []\n");
    memset(&L, 0, sizeof L);
    rhg_scan(&L, dir);
    CHECK(L.n == 1 && L.skipped_empty == 1, "a chart without notes is not listed");
    unlink(p);
    snprintf(p, sizeof p, "%s/rhythm/t.toml", dir);
    unlink(p);
    memset(&L, 0, sizeof L);
    rhg_scan(&L, dir);
    CHECK(L.n == 0, "no charts: no tracks (the empty state)");
    CHECK(rhg_stars_for_density(0.5F) == 1 && rhg_stars_for_density(5.0F) == 5 && rhg_stars_for_density(2.0F) == 3, "stars grow with the notes a second");

    // --- contest areas: each player's points on the area's notes, the winner at its finalize tick ---------------------
    {
        // notes on ticks 60, 120, 180, 240; the area [50, 200], finalized at 200 (the notes on 60, 120 and 180), the blow on 260
        snprintf(p, sizeof p, "%s/rhythm/area.toml", dir);
        put_file(p, "format = 4\nnotes = [\"1000ms A\", \"2000ms B\", \"3000ms A\", \"4000ms X\"]\nend = 300\n"
                    "[[contest]]\nstart = 50\nfinalize = 200\nblow = 260\n");
        RhgTrack t;
        memset(&t, 0, sizeof t);
        snprintf(t.chart_path, sizeof t.chart_path, "%s", p);
        char err[200];
        RhgMatch *am = rhg_match_create(&t, 0.0F, NULL, err, sizeof err);
        CHECK(am && am->chart->ncontest == 1, "a chart with a contest area makes a match");
        if (am) {
            rhg_match_player(am, 0, true), rhg_match_player(am, 1, true);
            rhg_match_step(am, 0.0, NULL);
            // P1 all three on the tick; P2 the first two on the tick and the third 2 ticks late (still EXCELLENT, the same points)
            rhg_match_press(am, 0, TTL_A, 60.0, 60), rhg_match_press(am, 1, TTL_A, 60.0, 60);
            rhg_match_press(am, 0, TTL_B, 120.0, 120), rhg_match_press(am, 1, TTL_B, 120.0, 120);
            rhg_match_press(am, 0, TTL_A, 180.0, 180), rhg_match_press(am, 1, TTL_A, 182.0, 182);
            RhgAreaScore a0, a1;
            rhg_area_score(am->pl[0].play, am->chart, &am->chart->contest[0], 199, &a0);
            rhg_area_score(am->pl[1].play, am->chart, &am->chart->contest[0], 199, &a1);
            CHECK(a0.notes == 3 && a0.judged == 3 && a1.judged == 3 && fabs(a0.points - a1.points) < 1e-6 && a0.points > 3000.0, "the area counts its three notes; equal judgments, equal points");
            CHECK(!am->area_done[0], "before the finalize tick nothing is decided");
            for (s32 k = 190; k <= 201; k++) rhg_match_step(am, (f64)k, NULL);
            CHECK(am->area_done[0] && am->area_winner[0] == 0 && am->area_rule[0] == RHG_WIN_TIMING && am->areas_decided == 1,
                  "at the finalize tick: equal points, P1's tighter timing wins (the tie-break)");
            rhg_match_destroy(am);
        }
        bool hu[RHG_PLAYERS] = { true, false, true, false };
        RhgAreaScore sc[RHG_PLAYERS];
        memset(sc, 0, sizeof sc);
        sc[0] = (RhgAreaScore){ .points = 3150.0, .notes = 3, .judged = 3, .hits = 3, .acc_sum = 3.0, .off_sum = 0.0 };
        sc[2] = (RhgAreaScore){ .points = 2100.0, .notes = 3, .judged = 3, .hits = 2, .acc_sum = 2.0, .off_sum = 0.0 };
        s32 rule = -1;
        CHECK(rhg_area_decide(sc, hu, 85.0F, &rule) == 0 && rule == RHG_WIN_POINTS, "two players: the most points wins");
        sc[2] = sc[0];
        CHECK(rhg_area_decide(sc, hu, 85.0F, &rule) == RHG_TIE && rule == RHG_WIN_TIE, "equal points and equal timing: a tie (no critical blow)");
        sc[0].off_sum = 1.0;   // (a mean 0.33 ticks off against 0: P3's tighter)
        CHECK(rhg_area_decide(sc, hu, 85.0F, &rule) == 2 && rule == RHG_WIN_TIMING, "equal points, P3's timing tighter: P3 wins");
        memset(sc, 0, sizeof sc);
        sc[0].judged = sc[2].judged = 3;   // (both missed everything)
        CHECK(rhg_area_decide(sc, hu, 85.0F, &rule) == RHG_TIE, "nobody hit anything: a tie");
        bool one[RHG_PLAYERS] = { true, false, false, false };
        sc[0] = (RhgAreaScore){ .points = 2000.0, .notes = 4, .judged = 4, .hits = 4, .acc_sum = 3.5, .off_sum = 4.0 };   // 87.5 %
        CHECK(rhg_area_decide(sc, one, 85.0F, &rule) == 0 && rule == RHG_WIN_PAR, "one player at 87.5 % against an 85 % par: the player's blow");
        sc[0].acc_sum = 3.25;   // 81.25 %
        CHECK(rhg_area_decide(sc, one, 85.0F, &rule) == RHG_HOUSE && rule == RHG_WIN_UNDER_PAR, "one player under the par: the other fighter's blow");
        sc[0].judged = 0;
        CHECK(rhg_area_decide(sc, one, 85.0F, &rule) == RHG_TIE && rule == RHG_WIN_EMPTY, "one player, no judged notes in the area: no blow");
        // a note still open at the finalize tick doesn't count
        snprintf(p, sizeof p, "%s/rhythm/area2.toml", dir);
        put_file(p, "format = 4\nnotes = [\"1000ms A\", \"3300ms A\"]\nend = 300\n[[contest]]\nstart = 50\nfinalize = 200\nblow = 260\n");
        snprintf(t.chart_path, sizeof t.chart_path, "%s", p);
        am = rhg_match_create(&t, 0.0F, NULL, err, sizeof err);
        if (am) {
            rhg_match_player(am, 0, true);
            rhg_match_step(am, 0.0, NULL);
            rhg_match_press(am, 0, TTL_A, 60.0, 60);
            rhg_match_press(am, 0, TTL_A, 205.0, 205);   // (the note on 198: pressed after the finalize tick)
            RhgAreaScore s0;
            rhg_area_score(am->pl[0].play, am->chart, &am->chart->contest[0], 300, &s0);
            CHECK(s0.notes == 2 && s0.judged == 1 && s0.hits == 1, "a note judged after the finalize tick isn't counted (the winner is fixed there)");
            rhg_match_destroy(am);
        }
    }

    // --- the wheel ---------------------------------------------------------------------------------------------------
    RhgSel s;
    rhgsel_init(&s, 5, 0);
    PadFrame pad[RHG_PLAYERS];
    bool act[RHG_PLAYERS] = { true, false, false, false };
    memset(pad, 0, sizeof pad);
    rhgsel_move(&s, 2);
    for (s32 i = 0; i < 90; i++) rhgsel_step(&s, pad, act);
    CHECK(s.sel == 2 && fabsf(s.pos - 2.0F) < 0.01F, "a move of two settles on that track");
    rhgsel_move(&s, 4);
    for (s32 i = 0; i < 90; i++) rhgsel_step(&s, pad, act);
    CHECK(s.sel == 1, "the wheel wraps round past the last track");
    rhgsel_wheel(&s, 1.0F);
    f32 mid = 0.0F;
    for (s32 i = 0; i < 6; i++) rhgsel_step(&s, pad, act), mid = s.pos;
    CHECK(fabsf(mid - roundf(mid)) > 0.02F, "mid-spin the wheel is between tracks (smooth, not a jump)");
    for (s32 i = 0; i < 90; i++) rhgsel_step(&s, pad, act);
    CHECK(fabsf(s.pos - roundf(s.pos)) < 0.01F, "a wheel notch ends exactly on a track (snapping)");
    RhgCard c0 = rhgsel_card(0.0F, 5), c1 = rhgsel_card(1.0F, 5);
    CHECK(c0.h > c1.h && c0.scale > c1.scale && c0.alpha >= c1.alpha, "the selected card is the biggest");
    // --- the pause's hold and the 3-2-1 after it -------------------------------------------------------------------------
    {
        RhgHold h;
        memset(&h, 0, sizeof h);
        CHECK(!rhg_hold_step(&h, 0.0), "no hold: nothing waits");
        rhg_hold_pause(&h, 170.0);   // (the last tick judged before the pause)
        CHECK(h.state == RHG_HOLD_PAUSED && h.at_f == 171.0, "the pause holds at the tick after the last judged one");
        const f64 from = rhg_hold_resume(&h);
        CHECK(from == 171.0 - RHG_RESUME_TICKS, "the song starts again the countdown's length (90 ticks) before it");
        s32 waited = 0, digits[4] = { 0, 0, 0, 0 };
        f64 clock = from;
        while (rhg_hold_step(&h, clock) && waited < 400) {
            const s32 d = (s32)((h.left_ms + RHG_RESUME_MS / 3u - 1u) / (RHG_RESUME_MS / 3u));
            if (d >= 0 && d <= 3) digits[d]++;
            waited++, clock += 1.0;   // (the song's clock a tick a tick, as the device renders it)
        }
        CHECK(waited == RHG_RESUME_TICKS && clock == 171.0, "the match waits 90 ticks, and goes on with the song's clock at the held tick");
        CHECK(digits[3] == 30 && digits[2] == 30 && digits[1] == 30, "3, 2, 1: half a second each");
        CHECK(h.state == RHG_HOLD_NONE, "the hold is over");
        rhg_hold_pause(&h, 10.0);   // (a pause in the lead-in: the restart point is before the song's tick 0)
        CHECK(rhg_hold_resume(&h) < 0.0, "a pause in the lead-in starts the song again in the lead-in");
        waited = 0;
        while (rhg_hold_step(&h, -40.0) && waited < 1000) waited++;   // (a stalled clock)
        CHECK(waited == RHG_RESUME_TICKS + 60, "a clock that won't get there ends the wait a second late, not never");
        rhg_hold_pause(&h, 300.0);
        rhg_hold_resume(&h);
        waited = 0;
        clock = 301.0 - RHG_RESUME_TICKS + 0.6;   // (a device clock between ticks: the one within half a tick of the held one is it)
        while (rhg_hold_step(&h, clock) && waited < 400) waited++, clock += 1.0;
        CHECK(waited == RHG_RESUME_TICKS - 1 && fabs(clock - 300.6) < 1e-9, "a clock between ticks: play goes on on the tick nearest the held one");
    }
    preview_tests(dir);
    art_tests(dir);
#ifdef _WIN32
    for (char *q = dir; *q; q++)
        if (*q == '/') *q = '\\';
    snprintf(p, sizeof p, "rmdir /s /q \"%s\"", dir);
#else
    snprintf(p, sizeof p, "rm -rf %s", dir);
#endif
    if (system(p)) fails++;
    printf(fails ? "FAILED\n" : "all passed\n");
    return fails ? 1 : 0;
}
