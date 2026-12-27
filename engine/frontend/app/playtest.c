// playtest.c — a local session recorded and replayed, its markers, and the playtest HUD line (see playtest.h).
#include "playtest.h"

#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

#include "netplay.h"
#include "prclient.h"

bool pt_record_begin(PtRecord *r, const char *path, u32 lanes, u64 seed, u64 tick0, u64 start_tick, const char *desc)
{
    if (r->on || r->stopped) return false;   // one session per recording
    memset(r, 0, sizeof *r);
    snprintf(r->path, sizeof r->path, "%s", path);
    r->f = fopen(path, "wb");
    if (!r->f) {
        SDL_Log("playtest: can't write %s", path);
        r->stopped = true;
        return false;
    }
    ReplayHeader h = { .lanes = lanes, .seed = seed, .build_id = NETPLAY_BUILD_ID, .assets_hash = 0, .tick0_checksum = tick0,
                       .start_tick = start_tick, .desc_len = (u32)strlen(desc), .desc = (const u8 *)desc };
    r->on = replay_begin(&r->w, &h, r->f);
    if (!r->on) {
        SDL_Log("playtest: recording failed to start");
        fclose(r->f);
        r->f = NULL;
        r->stopped = true;
        return false;
    }
    char mp[1100];
    snprintf(mp, sizeof mp, "%s.markers", path);
    r->markers = fopen(mp, "w");
    SDL_Log("playtest: recording this session to %s (seed %llu, tick %llu)", path, (unsigned long long)seed, (unsigned long long)start_tick);
    return true;
}

void pt_record_tick(PtRecord *r, u64 tick, u64 checksum, const PadFrame *in, s32 lanes)
{
    if (!r->on) return;
    replay_tick(&r->w, tick, checksum, in, lanes);
    if (r->w.failed) {
        SDL_Log("playtest: recording ended at tick %llu (a rewind or a gap: the ticks are no longer one line)", (unsigned long long)tick);
        pt_record_end(r);
    }
}

void pt_record_marker(PtRecord *r, u32 n, u64 tick)
{
    if (!r->markers) return;
    fprintf(r->markers, "%u %llu\n", n, (unsigned long long)tick);
    fflush(r->markers);
}

void pt_record_end(PtRecord *r)
{
    if (!r->on && !r->f) return;
    bool failed = r->w.failed;
    r->w.failed = false;   // (replay_end patches the count of what was written; a gap's ticks were never written)
    replay_end(&r->w);
    replay_free(&r->w);
    if (r->f) fclose(r->f);
    if (r->markers) fclose(r->markers);
    r->f = r->markers = NULL;
    r->on = false;
    r->stopped = true;
    SDL_Log("playtest: recording %s closed%s", r->path, failed ? " (ended early)" : "");
}

// --- replay ------------------------------------------------------------------------------------------

bool pt_replay_open(PtReplay *p, const char *path, char *err, size_t errlen)
{
    memset(p, 0, sizeof *p);
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(err, errlen, "--replay %s: can't read it", path);
        return false;
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    p->data = malloc(n > 0 ? (size_t)n : 1);
    p->n = n > 0 && fread(p->data, 1, (size_t)n, f) == (size_t)n ? (size_t)n : 0;
    fclose(f);
    if (!replay_parse_header(p->data, p->n, &p->h, &p->off)) {
        snprintf(err, errlen, "--replay %s: not a recording", path);
        pt_replay_free(p);
        return false;
    }
    if (p->h.desc_len < strlen(PT_DESC_MAGIC) || memcmp(p->h.desc, PT_DESC_MAGIC, strlen(PT_DESC_MAGIC))) {
        snprintf(err, errlen, "--replay %s: a netplay recording (smpeer --replay plays those), not a local session's", path);
        pt_replay_free(p);
        return false;
    }
    if (p->h.build_id != NETPLAY_BUILD_ID)
        SDL_Log("playtest: %s was recorded by build %016llx, this is %016llx: it may diverge", path, (unsigned long long)p->h.build_id,
                (unsigned long long)NETPLAY_BUILD_ID);
    p->tick = p->h.start_tick + 1;
    p->on = true;
    char mp[1100];
    snprintf(mp, sizeof mp, "%s.markers", path);
    FILE *m = fopen(mp, "r");
    if (m) {
        unsigned mn;
        unsigned long long mt;
        while (p->nmarkers < PT_MAX_MARKERS && fscanf(m, "%u %llu", &mn, &mt) == 2) {
            p->markers[p->nmarkers].n = mn;
            p->markers[p->nmarkers].tick = mt;
            p->nmarkers++;
        }
        fclose(m);
    }
    snprintf(mp, sizeof mp, "%s.places", path);
    FILE *pf = fopen(mp, "r");
    if (pf) {
        unsigned long long pt;
        int port, facing;
        float x, y;
        while (p->nplaces < PT_MAX_MARKERS && fscanf(pf, "%llu %d %f %f %d", &pt, &port, &x, &y, &facing) == 5)
            p->places[p->nplaces].tick = pt, p->places[p->nplaces].port = port, p->places[p->nplaces].x = x, p->places[p->nplaces].y = y,
            p->places[p->nplaces++].facing = facing;
        fclose(pf);
    }
    SDL_Log("playtest: replaying %s: %llu ticks%s, %u markers, %u places", path, (unsigned long long)p->h.ticks, p->h.ticks ? "" : " (never closed)",
            p->nmarkers, p->nplaces);
    return true;
}

bool pt_replay_desc(const PtReplay *p, const char *key, char *out, size_t n)
{
    if (!p->data) return false;
    const char *d = (const char *)p->h.desc, *end = d + p->h.desc_len;
    size_t kl = strlen(key);
    for (const char *line = d; line < end;) {
        const char *nl = memchr(line, '\n', (size_t)(end - line));
        if (!nl) nl = end;
        if ((size_t)(nl - line) > kl && !memcmp(line, key, kl) && line[kl] == '=') {
            size_t vl = (size_t)(nl - line) - kl - 1;
            if (vl >= n) vl = n - 1;
            memcpy(out, line + kl + 1, vl);
            out[vl] = 0;
            return true;
        }
        line = nl + 1;
    }
    return false;
}

bool pt_replay_peek(PtReplay *p, PadFrame *in, s32 lanes, u64 *want)
{
    if (!p->on || p->ended) return false;
    if (!p->staged) {
        // (the format's v2 adds a commit mask byte after the frame mask, and 12 bytes per committed lane after the frames:
        // replay.h; reading every record as v1's put each tick from the second on a byte off, a divergence at tick 2)
        const size_t head = p->h.version >= 2 ? 10 : 9;
        if (p->off + head > p->n) {
            p->ended = true;
            SDL_Log("playtest: replay ended at tick %llu%s", (unsigned long long)(p->tick - 1), p->diverged ? "" : " (every checksum matched)");
            return false;
        }
        const u8 *r = p->data + p->off;
        u8 mask = r[8], cmask = p->h.version >= 2 ? r[9] : 0;
        size_t need = head;
        for (u32 l = 0; l < p->h.lanes; l++) {
            if (mask & (1u << l)) need += 8;
            if (cmask & (1u << l)) need += 12;
        }
        if (p->off + need > p->n) {
            p->ended = true;
            return false;
        }
        memcpy(p->next, p->in, sizeof p->next);
        size_t q = p->off + head;
        for (u32 l = 0; l < p->h.lanes; l++)
            if (mask & (1u << l)) { pad_read(p->data + q, &p->next[l]); q += 8; }
        p->ncommits = 0;
        for (u32 l = 0; l < p->h.lanes; l++)
            if (cmask & (1u << l)) {
                p->commits[p->ncommits++] = (SessionCommit){ (s32)l, ss_r32(p->data + q), ss_r32(p->data + q + 4), ss_r32(p->data + q + 8) };
                q += 12;
            }
        p->next_sum = ss_r64(r);
        p->next_off = p->off + need;
        p->staged = true;
    }
    memset(in, 0, sizeof(PadFrame) * (size_t)lanes);
    memcpy(in, p->next, sizeof(PadFrame) * (size_t)((u32)lanes < p->h.lanes ? (u32)lanes : p->h.lanes));
    if (want) *want = p->next_sum;
    return true;
}

void pt_replay_stepped(PtReplay *p, u64 tick, u64 got)
{
    if (!p->staged) return;
    if (!p->diverged && got != p->next_sum) {
        p->diverged = true;
        p->diverged_at = tick;
        SDL_Log("playtest: REPLAY DIVERGED at tick %llu (recorded %016llx, got %016llx): the content, the build or the sim differs",
                (unsigned long long)tick, (unsigned long long)p->next_sum, (unsigned long long)got);
    }
    memcpy(p->in, p->next, sizeof p->in);
    p->off = p->next_off;
    p->staged = false;
    p->tick = tick + 1;
}

void pt_replay_free(PtReplay *p)
{
    free(p->data);
    memset(p, 0, sizeof *p);
}

// --- the HUD line ------------------------------------------------------------------------------------

void pt_hud_marker(PtHud *h, u32 n, u64 now_ns)
{
    h->marker_n = n;
    h->marker_until_ns = now_ns + 2000000000ull;
}

void pt_hud_note(PtHud *h, const char *text, bool ok, u64 now_ns)
{
    snprintf(h->note, sizeof h->note, "%s", text);
    h->note_ok = ok;
    h->note_until_ns = now_ns + 2000000000ull;
}

void pt_hud_speed(PtHud *h, s32 step, bool paused, u32 stepped, u64 now_ns)
{
    if (paused && step) snprintf(h->speed, sizeof h->speed, "PAUSED %s", pl_speed_name(step));
    else if (paused) snprintf(h->speed, sizeof h->speed, "PAUSED");
    else if (step) snprintf(h->speed, sizeof h->speed, "%s", pl_speed_name(step));
    else h->speed[0] = 0;
    if (!paused) h->step_n = 0;
    if (stepped) {
        h->step_n += stepped;
        h->step_until_ns = now_ns + 600000000ull;
    }
}

void pt_hud_cpus(PtHud *h, u8 lanes, u8 on, u8 flash, u64 now_ns)
{
    h->cpu_lanes = lanes;
    h->cpu_on = on;
    h->cpu_flash = flash;
    h->cpu_until_ns = flash ? now_ns + 2000000000ull : 0;
}

void pt_hud_rotation(PtHud *h, s32 pos, s32 nbatches, const char *const names[3])
{
    // (a text command holds 47 characters: the names are cut to 11)
    snprintf(h->rot[0], sizeof h->rot[0], "OPPONENTS %d/%d  C-STICK UR NEXT  UL PREV", (int)pos, (int)nbatches);
    snprintf(h->rot[1], sizeof h->rot[1], "P2 %.11s  P3 %.11s  P4 %.11s", names[0], names[1], names[2]);
}

void pt_hud_draw(const PtHud *h, const PtReplay *rp, u64 tick, u64 now_ns, f32 x0, f32 y0, f32 x1, UiDrawList *dl)
{
    char buf[128];
    f32 y = y0 + 2.0F;
    const u32 dim = ui_rgba(170, 170, 190, 220), live = ui_rgba(120, 230, 140, 255), off = ui_rgba(255, 190, 90, 255);
    if (prclient_enabled()) {
        s32 m = prclient_mode();
        if (m < 0) snprintf(buf, sizeof buf, "PADROUTER: NO ROUTER");
        else if (m == PL_TO_MIRROR) snprintf(buf, sizeof buf, "PADROUTER: MIRROR (BOTH LIVE)");
        else if (prclient_live()) snprintf(buf, sizeof buf, "PADROUTER: SMASHENGINE LIVE");
        else snprintf(buf, sizeof buf, "PADROUTER: EMULATOR LIVE (NEUTRAL HERE)");
        uidl_text(dl, x0 + 3.0F, y, 2.8F, m < 0 ? off : prclient_live() ? live : dim, buf);
        y += 4.0F;
    }
    // the sound (docs/PLAYTEST.md "Sound"): a small tag per side, orange when muted; the keys after it
    bool app_off = prclient_sound_off();
    s32 emu_off = prclient_emu_sound_off();
    if (prclient_enabled() || app_off) {
        f32 x = x0 + 3.0F, th = 2.8F;
        const char *tags[2] = { app_off ? "APP MUTED" : "APP SOUND", emu_off < 0 ? NULL : emu_off ? "EMU MUTED" : "EMU SOUND" };
        bool tag_off[2] = { app_off, emu_off > 0 };
        for (s32 k = 0; k < 2; k++) {
            if (!tags[k]) continue;
            f32 w = uidl_text_w(tags[k], th);
            uidl_rect(dl, x - 0.8F, y - 0.6F, w + 1.6F, th + 1.2F, tag_off[k] ? ui_rgba(90, 50, 10, 200) : ui_rgba(10, 10, 16, 150));
            uidl_text(dl, x, y, th, tag_off[k] ? off : dim, tags[k]);
            x += w + 3.0F;
        }
        uidl_text(dl, x, y, th, ui_rgba(170, 170, 190, 150), "L+R+Z + D-RIGHT  SHIFT/CTRL+F9");
        y += 4.0F;
    }
    if (h->rot[0][0]) {   // the rotation: where it is and who stands (small, in the corner's column)
        uidl_text(dl, x0 + 3.0F, y, 2.4F, dim, h->rot[0]);
        y += 3.4F;
        uidl_text(dl, x0 + 3.0F, y, 2.8F, live, h->rot[1]);
        y += 4.0F;
    }
    if (h->cpu_lanes && !(rp && rp->on)) {   // the CPUs: which fight (a replay's frames are recorded, its toggles moot)
        s32 k = snprintf(buf, sizeof buf, "CPUS:");
        for (s32 i = 0; i < 4 && k < (s32)sizeof buf; i++)
            if (h->cpu_lanes >> i & 1u) k += snprintf(buf + k, sizeof buf - (size_t)k, "  P%d %s", (int)i + 1, h->cpu_on >> i & 1u ? "ON" : "IDLE");
        if (k < (s32)sizeof buf) snprintf(buf + k, sizeof buf - (size_t)k, "   L+R+Z + B X Y: P2 P3 P4  A: ALL");
        uidl_text(dl, x0 + 3.0F, y, 2.8F, h->cpu_on & h->cpu_lanes ? live : dim, buf);
        y += 4.0F;
    }
    f32 by = y0 + 2.0F;   // the big notes, top right: the speed, a CPU toggle, then a marker under it
    if (h->speed[0]) {
        char sp[48];
        by += 8.0F;   // (under the F1 / F3 hint)
        if (now_ns < h->step_until_ns) snprintf(sp, sizeof sp, "%s  STEP %u", h->speed, h->step_n);
        else snprintf(sp, sizeof sp, "%s", h->speed);
        f32 th = 8.0F, w = uidl_text_w(sp, th);
        uidl_rect(dl, x1 - w - 8.0F, by, w + 6.0F, th + 3.0F, ui_rgba(10, 10, 16, 210));
        uidl_text(dl, x1 - w - 5.0F, by + 1.5F, th, ui_rgba(255, 170, 40, 255), sp);
        by += th + 5.0F;
    }
    if (h->cpu_flash && now_ns < h->cpu_until_ns) {
        s32 k = 0;
        buf[0] = 0;
        for (s32 i = 0; i < 4 && k < (s32)sizeof buf; i++)
            if (h->cpu_flash >> i & 1u) k += snprintf(buf + k, sizeof buf - (size_t)k, "%sP%d", k ? " " : "", (int)i + 1);
        bool on = (h->cpu_flash & h->cpu_on) == h->cpu_flash;
        if (k < (s32)sizeof buf) snprintf(buf + k, sizeof buf - (size_t)k, " CPU %s", on ? "ON" : "IDLE");
        f32 th = 6.0F, w = uidl_text_w(buf, th);
        uidl_rect(dl, x1 - w - 8.0F, by, w + 6.0F, th + 3.0F, ui_rgba(10, 10, 16, 190));
        uidl_text(dl, x1 - w - 5.0F, by + 1.5F, th, on ? live : off, buf);
        by += th + 5.0F;
    }
    if (rp && rp->on) {
        if (rp->diverged) snprintf(buf, sizeof buf, "REPLAY %llu/%llu  DIVERGED AT %llu", (unsigned long long)tick,
                                   (unsigned long long)rp->h.ticks, (unsigned long long)rp->diverged_at);
        else snprintf(buf, sizeof buf, "REPLAY %llu/%llu%s", (unsigned long long)tick, (unsigned long long)rp->h.ticks,
                      rp->ended ? "  END" : tick + 1 < rp->seek ? "  SEEKING" : "");
        uidl_text(dl, x0 + 3.0F, y, 2.8F, rp->diverged ? ui_rgba(255, 90, 90, 255) : dim, buf);
        y += 4.0F;
    }
    if (h->marker_n && now_ns < h->marker_until_ns) {
        snprintf(buf, sizeof buf, "MARKER %u", h->marker_n);
        f32 th = 6.0F, w = uidl_text_w(buf, th);
        uidl_rect(dl, x1 - w - 8.0F, by, w + 6.0F, th + 3.0F, ui_rgba(10, 10, 16, 190));
        uidl_text(dl, x1 - w - 5.0F, by + 1.5F, th, ui_rgba(250, 220, 80, 255), buf);
        by += th + 5.0F;
    }
    if (h->note[0] && now_ns < h->note_until_ns) {
        f32 th = 6.0F, w = uidl_text_w(h->note, th);
        uidl_rect(dl, x1 - w - 8.0F, by, w + 6.0F, th + 3.0F, ui_rgba(10, 10, 16, 190));
        uidl_text(dl, x1 - w - 5.0F, by + 1.5F, th, h->note_ok ? live : off, h->note);
    }
}
