// uisfx.c — see uisfx.h.
#include "uisfx.h"
#include "au_own.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "au_label.h"
#include "au_mix.h"

static const char *const kNames[UISFX_COUNT] = { "", "click", "daynight", "back", "play", "leave", "warning" };

const char *uisfx_event_name(UiSfxEvent e) { return e > 0 && e < UISFX_COUNT ? kNames[e] : ""; }

static void entry(UiSfxEntry *e, const char *file, f32 gain)
{
    snprintf(e->file, sizeof e->file, "%s", file);
    e->gain = gain;
}

void uisfx_config_default(UiSfxConfig *c)
{
    memset(c, 0, sizeof *c);
    // (the source files peak near full scale: levelled to about the same loudness, each under the effects volume)
    entry(&c->ev[UISFX_CLICK], "UI_29.wav", 0.25F);
    entry(&c->ev[UISFX_DAYNIGHT], "UI_24.wav", 0.43F);
    entry(&c->ev[UISFX_BACK], "UI_30.wav", 0.23F);
    entry(&c->ev[UISFX_PLAY], "UI_18.wav", 0.23F);
    entry(&c->ev[UISFX_LEAVE], "UI_17.wav", 0.41F);
    entry(&c->ev[UISFX_WARNING], "UI_35.wav", 0.48F);
    entry(&c->loop, "", 0.57F);   // (no import loop for now: UI_40.wav did not loop well)
    c->start_ms = 160.0F, c->end_ms = 700.0F, c->snap_ms = 8.0F, c->seam_ms = 80.0F, c->gap_ms = 0.0F;
    c->fade_in_ms = 40.0F, c->fade_out_ms = 250.0F;
}

static void trim(char *s)
{
    char *a = s;
    while (isspace((unsigned char)*a)) a++;
    size_t n = strlen(a);
    while (n && isspace((unsigned char)a[n - 1])) n--;
    memmove(s, a, n), s[n] = 0;
}

static bool plain_name(const char *s) { return !strchr(s, '/') && !strchr(s, '\\') && !strstr(s, ".."); }

void uisfx_config_parse(UiSfxConfig *c, const char *text)
{
    const char *p = text ? text : "";
    UiSfxEntry *cur = NULL;   // the section's entry (NULL: an unknown one)
    bool in_loop = false;
    while (*p) {
        const char *e = p + strcspn(p, "\r\n");
        char line[300];
        size_t len = (size_t)(e - p) < sizeof line - 1 ? (size_t)(e - p) : sizeof line - 1;
        memcpy(line, p, len), line[len] = 0;
        p = *e ? e + 1 : e;
        bool quoted = false;
        for (char *h = line; *h; h++) {   // (a comment starts at a # outside a quoted value)
            if (*h == '"') quoted = !quoted;
            else if (*h == '#' && !quoted) {
                *h = 0;
                break;
            }
        }
        trim(line);
        if (!line[0]) continue;
        if (line[0] == '[') {
            char *end = strchr(line, ']');
            cur = NULL, in_loop = false;
            if (!end) continue;
            *end = 0;
            const char *name = line + 1;
            if (!strcmp(name, "import_loop")) cur = &c->loop, in_loop = true;
            for (s32 i = 1; i < UISFX_COUNT && !cur; i++)
                if (!strcmp(name, kNames[i])) cur = &c->ev[i];
            continue;
        }
        char *eq = strchr(line, '=');
        if (!eq || !cur) continue;
        *eq = 0;
        char *key = line, *val = eq + 1;
        trim(key), trim(val);
        if (val[0] == '"') {
            char *close = strchr(val + 1, '"');
            if (close) *close = 0;
            if (!strcmp(key, "file") && plain_name(val + 1)) snprintf(cur->file, sizeof cur->file, "%s", val + 1);
            continue;
        }
        char *end;
        const f32 v = strtof(val, &end);
        if (end == val) continue;
        if (!strcmp(key, "gain")) cur->gain = v < 0.0F ? 0.0F : v > 2.0F ? 2.0F : v;
        else if (in_loop && v >= 0.0F) {
            if (!strcmp(key, "start_ms")) c->start_ms = v;
            else if (!strcmp(key, "end_ms")) c->end_ms = v;
            else if (!strcmp(key, "snap_ms")) c->snap_ms = v;
            else if (!strcmp(key, "seam_ms")) c->seam_ms = v;
            else if (!strcmp(key, "gap_ms")) c->gap_ms = v;
            else if (!strcmp(key, "fade_in_ms")) c->fade_in_ms = v;
            else if (!strcmp(key, "fade_out_ms")) c->fade_out_ms = v;
        }
    }
}

// --- the loop's cut ---------------------------------------------------------------------------------------------------------

static u32 ms_frames(f32 ms, u32 rate) { return (u32)lroundf(ms * (f32)rate / 1000.0F); }

// The cut points moved within +-snap to the pair where the sound after b best continues as the sound after a does (the least squared
// difference over 2 ms, and the value jump itself), so the wrap lands where the waveform already goes that way.
static void snap_cuts(const s16 *x, u32 n, u32 rate, f32 snap_ms, s32 *a, s32 *b)
{
    const s32 r = (s32)ms_frames(snap_ms, rate), w = (s32)ms_frames(2.0F, rate) > 4 ? (s32)ms_frames(2.0F, rate) : 4;
    f64 best = -1.0;
    s32 ba = *a, bb = *b;
    for (s32 da = -r; da <= r; da++) {
        const s32 aa = *a + da;
        if (aa < 0 || aa + w >= (s32)n) continue;
        for (s32 db = -r; db <= r; db++) {
            const s32 b2 = *b + db;
            if (b2 - aa < (s32)(rate / 20) || b2 + w > (s32)n) continue;
            f64 e = 0.0;
            for (s32 k = 0; k < w; k++) {
                const f64 d = (f64)x[b2 + k] - (f64)x[aa + k];
                e += d * d;
            }
            const f64 j = (f64)x[b2] - (f64)x[aa];
            e += 8.0 * j * j;
            if (best < 0.0 || e < best) best = e, ba = aa, bb = b2;
        }
    }
    *a = ba, *b = bb;
}

bool uisfx_build_loop(const s16 *x, u32 n, u32 rate, const UiSfxConfig *c, s16 **out, u32 *outn)
{
    *out = NULL, *outn = 0;
    if (!x || !n || !rate) return false;
    s32 a = (s32)ms_frames(c->start_ms, rate);
    s32 b = c->end_ms > 0.0F ? (s32)ms_frames(c->end_ms, rate) : (s32)n;
    if (b > (s32)n) b = (s32)n;
    if (a < 0 || b - a < (s32)(rate / 50)) return false;   // (under 20 ms: no loop)
    if (c->snap_ms > 0.0F) snap_cuts(x, n, rate, c->snap_ms, &a, &b);
    s32 s = (s32)ms_frames(c->seam_ms, rate);
    if (s > (b - a) / 2) s = (b - a) / 2;
    const s32 body = b - a - s, gap = (s32)ms_frames(c->gap_ms, rate);
    s16 *y = calloc((size_t)(body + gap), sizeof *y);
    if (!y) return false;
    for (s32 i = 0; i < body; i++) y[i] = x[a + i];
    for (s32 i = 0; i < s; i++) {   // the start fades in from the body's own continuation
        const f32 t = ((f32)i + 0.5F) / (f32)s, wa = sinf(t * 1.57079633F), wb = cosf(t * 1.57079633F);
        const f32 v = wa * (f32)x[a + i] + wb * (f32)x[b - s + i];
        y[i] = (s16)(v > 32767.0F ? 32767.0F : v < -32768.0F ? -32768.0F : lrintf(v));
    }
    *out = y, *outn = (u32)(body + gap);
    return true;
}

f32 uisfx_seam_jump(const s16 *y, u32 n)
{
    if (!y || n < 3) return 0.0F;
    f64 sq = 0.0;
    for (u32 i = 0; i + 1 < n; i++) {
        const f64 d = (f64)y[i + 1] - (f64)y[i];
        sq += d * d;
    }
    const f64 step = sqrt(sq / (f64)(n - 1));
    return step > 0.0 ? (f32)(fabs((f64)y[0] - (f64)y[n - 1]) / step) : 0.0F;
}

// --- the files --------------------------------------------------------------------------------------------------------------

typedef struct Clip {
    s16 *pcm;
    AuPcm d;
    f32 gain;
} Clip;

// A 16-bit PCM WAV, mono (a stereo file is mixed down), into freshly allocated samples.
static bool read_wav(const char *path, s16 **pcm, u32 *frames, u32 *rate)
{
    size_t sz = 0;
    u8 *f = SDL_LoadFile(path, &sz);
    if (!f) return false;
    bool ok = false;
    u32 ch = 0, bits = 0, tag = 0;
    *rate = 0;
    if (sz > 44 && !memcmp(f, "RIFF", 4) && !memcmp(f + 8, "WAVE", 4)) {
        for (size_t at = 12; at + 8 <= sz;) {
            const u32 clen = f[at + 4] | f[at + 5] << 8 | f[at + 6] << 16 | (u32)f[at + 7] << 24;
            const u8 *c = f + at + 8;
            const size_t avail = sz - (at + 8), cl = clen < avail ? clen : avail;
            if (!memcmp(f + at, "fmt ", 4) && cl >= 16)
                tag = c[0] | c[1] << 8, ch = c[2] | c[3] << 8, *rate = c[4] | c[5] << 8 | c[6] << 16 | (u32)c[7] << 24, bits = c[14] | c[15] << 8;
            else if (!memcmp(f + at, "data", 4) && tag == 1 && bits == 16 && (ch == 1 || ch == 2) && *rate >= 4000 && *rate <= 192000) {
                const u32 n = (u32)(cl / (2 * ch));
                s16 *y = n ? malloc((size_t)n * sizeof *y) : NULL;
                if (y) {
                    for (u32 i = 0; i < n; i++) {
                        s32 v = (s16)(c[2 * ch * i] | c[2 * ch * i + 1] << 8);
                        if (ch == 2) v = (v + (s16)(c[4 * i + 2] | c[4 * i + 3] << 8)) / 2;
                        y[i] = (s16)v;
                    }
                    *pcm = y, *frames = n, ok = true;
                }
                break;
            }
            at += 8 + (size_t)clen + (clen & 1u);
        }
    }
    SDL_free(f);
    return ok;
}

struct UiSfx {
    AuMixer mix;
    Clip clip[UISFX_COUNT], loop;
    UiSfxConfig cfg;
    bool on, want_loop;
    u32 loop_h;
};

static bool load_clip(Clip *k, const char *dir, const UiSfxEntry *e)
{
    char path[1300];
    u32 n, rate;
    if (!e->file[0] || e->gain <= 0.0F) return false;
    snprintf(path, sizeof path, "%s/%s", dir, e->file);
    if (!read_wav(path, &k->pcm, &n, &rate)) return false;
    k->d = (AuPcm){ k->pcm, n, rate, 1, 0, 0 };
    k->gain = e->gain;
    return true;
}

UiSfx *uisfx_create_cfg(const char *media_dir, const UiSfxConfig *c)
{
    AU_OWN();
    UiSfx *u = calloc(1, sizeof *u);
    if (!u) return NULL;
    au_mix_init(&u->mix);
    u->cfg = *c;
    u->on = true;
    bool any = false;
    for (s32 i = 1; i < UISFX_COUNT; i++) any |= load_clip(&u->clip[i], media_dir, &c->ev[i]);
    if (load_clip(&u->loop, media_dir, &c->loop)) {   // (cut into the loop: the file's samples are replaced by the loop's)
        s16 *y;
        u32 ny;
        const bool ok = uisfx_build_loop(u->loop.pcm, u->loop.d.frames, u->loop.d.rate, c, &y, &ny);
        free(u->loop.pcm);
        if (ok) {
            u->loop.pcm = y;
            u->loop.d = (AuPcm){ y, ny, u->loop.d.rate, 1, 1, 0 };
            any = true;
        } else {
            u->loop = (Clip){ 0 };
        }
    }
    if (!any) {
        free(u);
        return NULL;
    }
    return u;
}

UiSfx *uisfx_create(const char *dir)
{
    AU_OWN();
    UiSfxConfig c;
    uisfx_config_default(&c);
    char path[1200];
    snprintf(path, sizeof path, "%s/ui_sfx.toml", dir);
    size_t sz = 0;
    char *text = SDL_LoadFile(path, &sz);
    if (text) {
        char *z = malloc(sz + 1);   // (SDL_LoadFile's buffer is NUL terminated; this is for the plain free)
        if (z) memcpy(z, text, sz), z[sz] = 0, uisfx_config_parse(&c, z), free(z);
        SDL_free(text);
    }
    snprintf(path, sizeof path, "%s/ui_sfx/media", dir);
    return uisfx_create_cfg(path, &c);
}

void uisfx_destroy(UiSfx *u)
{
    AU_OWN();
    if (!u) return;
    for (s32 i = 0; i < UISFX_COUNT; i++) free(u->clip[i].pcm);
    free(u->loop.pcm);
    free(u);
}

bool uisfx_has(const UiSfx *u, UiSfxEvent e) { AU_OWN(); return u && e > 0 && e < UISFX_COUNT && u->clip[e].pcm; }

static void loop_sync(UiSfx *u)
{
    const bool alive = u->loop_h && au_voice_alive(&u->mix, u->loop_h);
    if (u->want_loop && u->on && u->loop.pcm && !alive) {
        AuVoiceDesc d = { &u->loop.d, u->loop.gain, 0.5F, 1.0F, AU_BUS_SFX, 1, -1, 0.0F, 0, AU_LABEL_UI, 0 };
        u->loop_h = au_voice_start(&u->mix, &d);
        au_voice_fade_in(&u->mix, u->loop_h, ms_frames(u->cfg.fade_in_ms, AU_RATE));
    } else if (alive && !(u->want_loop && u->on)) {
        au_voice_release(&u->mix, u->loop_h, ms_frames(u->cfg.fade_out_ms, AU_RATE));
        u->loop_h = 0;
    }
}

void uisfx_set(UiSfx *u, bool on, f32 master, f32 sfx)
{
    AU_OWN();
    if (!u) return;
    u->on = on;
    u->mix.master = master, u->mix.bus_vol[AU_BUS_SFX] = sfx;
    loop_sync(u);
}

void uisfx_play(UiSfx *u, UiSfxEvent e)
{
    AU_OWN();
    if (!uisfx_has(u, e) || !u->on) return;
    AuVoiceDesc d = { &u->clip[e].d, u->clip[e].gain, 0.5F, 1.0F, AU_BUS_SFX, 1, -1, 0.0F, 0, AU_LABEL_UI, 0 };
    au_voice_start(&u->mix, &d);
}

void uisfx_loop(UiSfx *u, bool on)
{
    AU_OWN();
    if (!u) return;
    u->want_loop = on;
    loop_sync(u);
}

bool uisfx_loop_playing(const UiSfx *u) { AU_OWN(); return u && u->want_loop && u->loop_h && au_voice_alive(&u->mix, u->loop_h); }

void uisfx_render_add(UiSfx *u, f32 *out, u32 frames)
{
    AU_OWN();
    if (!u) return;
    f32 buf[2 * 512];
    for (u32 at = 0; at < frames;) {
        const u32 n = frames - at > 512 ? 512 : frames - at;
        au_mix_render(&u->mix, buf, n);
        for (u32 i = 0; i < 2 * n; i++) {
            const f32 v = out[2 * at + i] + buf[i];
            out[2 * at + i] = v > AU_OUT_CEILING ? AU_OUT_CEILING : v < -AU_OUT_CEILING ? -AU_OUT_CEILING : v;
        }
        at += n;
    }
}
