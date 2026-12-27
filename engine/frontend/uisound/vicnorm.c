// vicnorm.c — see vicnorm.h. Presentation only.
#include "vicnorm.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "au_clip.h"
#include "au_lufs.h"
#include "au_mix.h"
#include "manifest.h"
#include "sm_cache.h"
#include "victory.h"
#include "victoryx.h"

void vn_init(VnTable *t) { memset(t, 0, sizeof *t); }

void vn_free(VnTable *t)
{
    free(t->row);
    memset(t, 0, sizeof *t);
}

const VnRow *vn_find(const VnTable *t, s32 game, const char *fighter, const char *motion)
{
    for (s32 i = 0; t && fighter && motion && i < t->n; i++)
        if (t->row[i].game == game && !strcmp(t->row[i].fighter, fighter) && !strcmp(t->row[i].motion, motion)) return &t->row[i];
    return NULL;
}

void vn_put(VnTable *t, s32 game, const char *fighter, const char *motion, VnLevel lv)
{
    VnRow *r = (VnRow *)vn_find(t, game, fighter, motion);
    if (!r) {
        if (t->n == t->cap) {
            s32 cap = t->cap ? t->cap * 2 : 256;
            VnRow *nr = realloc(t->row, sizeof *nr * (size_t)cap);
            if (!nr) return;
            t->row = nr, t->cap = cap;
        }
        r = &t->row[t->n++];
        memset(r, 0, sizeof *r);
        r->game = (u8)game;
        snprintf(r->fighter, sizeof r->fighter, "%s", fighter);
        snprintf(r->motion, sizeof r->motion, "%s", motion);
    }
    r->lv = lv;
}

void vn_merge(VnTable *dst, const VnTable *src, s32 game)
{
    for (s32 i = 0; i < src->n; i++)
        if (src->row[i].game == game) vn_put(dst, game, src->row[i].fighter, src->row[i].motion, src->row[i].lv);
}

// --- measuring --------------------------------------------------------------------------------------------------------

VnLevel vn_measure(const VnEvent *ev, s32 n)
{
    VnLevel lv = { AU_LUFS_SILENT, 0.0F };
    f64 end = 0.0;
    for (s32 k = 0; k < n; k++) {
        const VnEvent *e = &ev[k];
        if (!e->pcm || !e->frames || !e->srate || !(e->rate > 0.0F)) continue;
        f64 len = (f64)e->at + (f64)e->frames / ((f64)e->srate * (f64)e->rate);
        if (len > end) end = len;
    }
    if (end > (f64)VN_MAX_SECONDS) end = VN_MAX_SECONDS;
    u32 frames = (u32)(end * AU_RATE) + 1;
    f32 *mix = calloc((size_t)frames * 2, sizeof(f32));
    if (!mix) return lv;
    const f32 centre = 0.70710678F;   // (the mixer's equal-power pan of a mono voice at 0.5)
    for (s32 k = 0; k < n; k++) {
        const VnEvent *e = &ev[k];
        if (!e->pcm || !e->frames || !e->srate || !(e->rate > 0.0F) || e->at < 0.0F) continue;
        const f64 step = (f64)e->srate * (f64)e->rate / (f64)AU_RATE;
        const u32 ch = e->channels == 2 ? 2 : 1;
        const f32 g = e->gain / 32768.0F;
        f64 pos = 0.0;
        for (u32 o = (u32)((f64)e->at * AU_RATE); o < frames && pos < (f64)e->frames; o++, pos += step) {
            u32 i0 = (u32)pos, i1 = i0 + 1 < e->frames ? i0 + 1 : i0;
            f32 t = (f32)(pos - (f64)i0);
            if (ch == 1) {
                f32 s = ((f32)e->pcm[i0] + ((f32)e->pcm[i1] - (f32)e->pcm[i0]) * t) * g * centre;
                mix[2 * o] += s, mix[2 * o + 1] += s;
            } else {
                mix[2 * o] += ((f32)e->pcm[2 * i0] + ((f32)e->pcm[2 * i1] - (f32)e->pcm[2 * i0]) * t) * g;
                mix[2 * o + 1] += ((f32)e->pcm[2 * i0 + 1] + ((f32)e->pcm[2 * i1 + 1] - (f32)e->pcm[2 * i0 + 1]) * t) * g;
            }
        }
    }
    lv.lufs = au_lufs_f32(mix, frames, 2, AU_RATE, &lv.peak);
    free(mix);
    return lv;
}

static s16 *read_wav(const char *path, u32 *frames, u32 *ch, u32 *rate)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *b = len > 0 && len < (64 << 20) ? malloc((size_t)len) : NULL;
    if (b && fread(b, 1, (size_t)len, f) != (size_t)len) free(b), b = NULL;
    fclose(f);
    s16 *pcm = b ? au_clip_decode(b, (size_t)len, frames, ch, rate) : NULL;
    free(b);
    return pcm;
}

VnLevel vn_measure_files(const char *const *paths, const f32 *at, const f32 *gain, const f32 *rate, s32 n)
{
    VnEvent ev[64];
    s16 *own[64];
    s32 m = 0;
    for (s32 k = 0; k < n && m < 64; k++) {
        if (!paths[k]) continue;
        u32 fr = 0, ch = 0, sr = 0;
        s16 *pcm = read_wav(paths[k], &fr, &ch, &sr);
        if (!pcm) continue;
        own[m] = pcm;
        ev[m++] = (VnEvent){ pcm, fr, sr, (u8)ch, at[k], gain[k], rate[k] };
    }
    VnLevel lv = vn_measure(ev, m);
    for (s32 k = 0; k < m; k++) free(own[k]);
    return lv;
}

s32 vn_measure_game(const VicTable *t, s32 game, VnTable *out, FILE *log)
{
    char dir[900];
    if (!t || !victoryx_dir(game, dir, sizeof dir)) return 0;
    s32 done = 0;
    for (s32 i = 0; i < t->n; i++) {
        const VicSet *s = &t->set[i];
        if (s->game != game || s->n <= 0) continue;
        char path[VIC_SET_MAX][1100];
        const char *pp[VIC_SET_MAX];
        f32 at[VIC_SET_MAX], gain[VIC_SET_MAX], rate[VIC_SET_MAX];
        s32 n = 0;
        for (s32 k = 0; k < s->n && n < VIC_SET_MAX; k++) {
            const VicSound *e = &t->ev[s->first + k];
            size_t l = strcspn(e->clip, "|");   // (a random event: its first choice)
            if (!l || l >= VIC_CLIP_MAX) continue;
            snprintf(path[n], sizeof path[n], "%s/%.*s", dir, (int)l, e->clip);
            pp[n] = path[n], at[n] = e->at, gain[n] = e->gain, rate[n] = powf(2.0F, e->pitch / 12.0F);
            n++;
        }
        VnLevel lv = vn_measure_files(pp, at, gain, rate, n);
        vn_put(out, game, s->fighter, s->motion, lv);
        done++;
    }
    if (log) fprintf(log, "vicnorm: %s: %d victory sets measured\n", kManifestGameKeys[game], (int)done);
    return done;
}

// --- the cache ----------------------------------------------------------------------------------------------------------

// The table as text: "fighter\tmotion\tlufs\tpeak\n" per row of the game.
static char *table_text(const VnTable *t, s32 game, size_t *len)
{
    size_t cap = 256 + (size_t)t->n * 120, n = 0;
    char *b = malloc(cap);
    if (!b) return NULL;
    for (s32 i = 0; i < t->n; i++) {
        const VnRow *r = &t->row[i];
        if (r->game != game) continue;
        int w = snprintf(b + n, cap - n, "%s\t%s\t%.3f\t%.5f\n", r->fighter, r->motion, (double)r->lv.lufs, (double)r->lv.peak);
        if (w < 0 || (size_t)w >= cap - n) break;
        n += (size_t)w;
    }
    *len = n;
    return b;
}

static s32 table_parse(VnTable *t, s32 game, const char *b, size_t len)
{
    s32 rows = 0;
    for (size_t at = 0; at < len;) {
        const char *ln = b + at;
        const char *nl = memchr(ln, '\n', len - at);
        size_t l = nl ? (size_t)(nl - ln) : len - at;
        at += l + 1;
        char line[256], f[48], m[24];
        if (l >= sizeof line) continue;
        memcpy(line, ln, l), line[l] = 0;
        double lu = 0, pk = 0;
        if (sscanf(line, "%47[^\t]\t%23[^\t]\t%lf\t%lf", f, m, &lu, &pk) != 4) continue;
        vn_put(t, game, f, m, (VnLevel){ (f32)lu, (f32)pk });
        rows++;
    }
    return rows;
}

s32 vn_level_game(s32 game, VnTable *out, bool *hit, FILE *log)
{
    if (hit) *hit = false;
    char ip[1200];
    if (game < 0 || game >= MGAME_COUNT || !victoryx_index_path(game, ip, sizeof ip)) return -1;
    VicTable vt;
    vic_init(&vt);
    if (vic_load(&vt, game, ip) <= 0) {
        vic_free(&vt);
        return -1;
    }
    const u64 src = sm_cache_fingerprint_content(ip);
    SmCacheKey k = { kManifestGameKeys[game], "vicloud", "index", src, VN_VERSION };
    u8 *b = NULL;
    size_t n = 0;
    if (src && sm_cache_get(&k, &b, &n)) {
        s32 rows = table_parse(out, game, (const char *)b, n);
        free(b);
        vic_free(&vt);
        if (hit) *hit = true;
        return rows;
    }
    s32 rows = vn_measure_game(&vt, game, out, log);
    vic_free(&vt);
    size_t tl = 0;
    char *text = table_text(out, game, &tl);
    if (text && src) sm_cache_put(&k, text, tl);
    free(text);
    return rows;
}

// --- the policy -----------------------------------------------------------------------------------------------------------

f32 vn_gain(VnLevel lv, f32 target_lufs, f32 ceiling)
{
    if (!(lv.lufs > AU_LUFS_SILENT + 1.0F) || !(lv.peak > 0.0F)) return 1.0F;
    f32 g = powf(10.0F, (target_lufs - lv.lufs) / 20.0F);
    if (g > VN_MAX_BOOST) g = VN_MAX_BOOST;
    if (lv.peak * g > ceiling) g = ceiling / lv.peak;
    return g;
}
