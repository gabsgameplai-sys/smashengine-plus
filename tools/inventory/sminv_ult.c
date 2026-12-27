// sminv_ult.c — the inventory helper's Ultimate family (sminv.h): the songs' format and the param dump.
//
//   format "nus3audio"            a stream:/sound/bgm .nus3audio: its "OPUS" entry (ult_audio_data.h) decoded
//                                 by the engine's Opus reader (ult_audio_opus.h), or an "IDSP" entry (some mods'
//                                 songs) by au_idsp; length and loop from the entry's header
//   sminv ult prc-json FILE [LABELS_DIR]   a .prc as JSON, keys and hashes labelled (ult_prc_write_json;
//                                 labels: ParamLabels.csv and Hashes in LABELS_DIR, default the import cache's)
#include "sminv.h"

#include <stdlib.h>
#include <string.h>

#include "au_idsp.h"
#include "sm_cache.h"
#include "ult_audio_data.h"
#include "ult_audio_opus.h"
#include "ult_hash.h"
#include "ult_prc.h"

typedef struct UltIn {
    UltOpusStream *s;
    s64 left;       // frames before the song's end (the reader loops; a clip never does)
} UltIn;

static u32 ult_in_read(void *user, s16 *out, u32 frames)
{
    UltIn *u = user;
    if (u->left <= 0) return 0;
    if ((s64)frames > u->left) frames = (u32)u->left;
    u32 got = ult_opus_read(u->s, out, frames);
    u->left -= got;
    return got;
}

static void ult_in_close(void *user)
{
    UltIn *u = user;
    if (u->s) ult_opus_close(u->s);
    free(u);
}

// An IDSP entry (some mods' songs, victory themes): decoded whole by the engine's au_idsp.
typedef struct PcmIn {
    s16 *pcm;
    u32 frames, ch, at;
} PcmIn;

static u32 pcm_read(void *user, s16 *out, u32 frames)
{
    PcmIn *p = user;
    u32 n = p->frames - p->at < frames ? p->frames - p->at : frames;
    for (u32 i = 0; i < n; i++) {
        const s16 *s = p->pcm + (size_t)(p->at + i) * p->ch;
        out[2 * i] = s[0];
        out[2 * i + 1] = p->ch > 1 ? s[1] : s[0];
    }
    p->at += n;
    return n;
}

static void pcm_close(void *user)
{
    PcmIn *p = user;
    free(p->pcm);
    free(p);
}

static bool idsp_entry(const u8 *e, u32 len, InvAudio *out, char *err, size_t errlen)
{
    AuIdsp h;
    if (!au_idsp_parse(e, len, &h)) {
        snprintf(err, errlen, "bad IDSP entry");
        return false;
    }
    PcmIn *p = calloc(1, sizeof *p);
    p->pcm = au_idsp_decode_all(&h, &p->frames, &p->ch);
    if (!p->pcm || !p->ch) {
        free(p->pcm);
        free(p);
        snprintf(err, errlen, "IDSP didn't decode");
        return false;
    }
    memset(out, 0, sizeof *out);
    out->rate = h.rate;
    out->channels = p->ch;
    out->frames = p->frames;
    out->loop_start = h.loop ? (s64)h.loop_start : -1;
    out->loop_end = h.loop ? (s64)h.loop_end : -1;
    out->user = p;
    out->read = pcm_read;
    out->close = pcm_close;
    return true;
}

static bool nus3audio_open(const u8 *b, size_t n, InvAudio *out, char *err, size_t errlen)
{
    UltNus3Audio au;
    if (!ult_nus3audio_parse(b, (u32)n, &au)) {
        snprintf(err, errlen, "not a nus3audio");
        return false;
    }
    if (!au.n) {
        ult_nus3audio_free(&au);
        snprintf(err, errlen, "no entries");
        return false;
    }
    const u8 *e = b + au.off[0];
    u32 len = au.len[0];
    ult_nus3audio_free(&au);
    if (len >= 4 && !memcmp(e, "IDSP", 4)) return idsp_entry(e, len, out, err, errlen);
    UltOpusHead h;
    if (len < 4 || memcmp(e, "OPUS", 4) || !ult_opus_head(e, len, &h)) {
        snprintf(err, errlen, "entry 0 isn't OPUS (%.4s)", len >= 4 ? (const char *)e : "");
        return false;
    }
    UltOpusStream *s = ult_opus_open(e, len);
    if (!s) {
        snprintf(err, errlen, ult_opus_available() ? "opus didn't open" : "built without libopus");
        return false;
    }
    memset(out, 0, sizeof *out);
    UltIn *u = calloc(1, sizeof *u);
    u->s = s;
    u->left = h.samples;
    out->rate = ult_opus_rate(s);
    out->channels = h.channels == 1 ? 1 : 2;
    out->frames = h.samples;
    out->loop_start = h.loop ? (s64)h.loop_start : -1;
    out->loop_end = h.loop ? (s64)h.loop_end : -1;
    out->user = u;
    out->read = ult_in_read;
    out->close = ult_in_close;
    return true;
}

static const InvFormat kNus3audio = { "nus3audio", nus3audio_open };
static const InvFormat *const kFormats[] = { &kNus3audio, NULL };

const InvFormat *const *inv_formats_ult(void) { return kFormats; }

static int prc_json(const char *file, const char *labels_dir)
{
    size_t n = 0;
    u8 *b = inv_read_file(file, &n);
    if (!b) {
        fprintf(stderr, "sminv ult: can't read %s\n", file);
        return 1;
    }
    UltPrc p;
    char err[256];
    bool ok = ult_prc_parse(b, (u32)n, &p, err, sizeof err);
    free(b);
    if (!ok) {
        fprintf(stderr, "sminv ult: %s: %s\n", file, err);
        return 1;
    }
    UltLabels *l = ult_labels_new();
    char dir[1024];
    if (labels_dir) snprintf(dir, sizeof dir, "%s", labels_dir);
    else snprintf(dir, sizeof dir, "%s/ultimate/labels", sm_cache_root());
    ult_labels_load_dir(l, dir);
    ult_prc_write_json(stdout, &p.root, l, 0);
    printf("\n");
    ult_labels_free(l);
    ult_prc_free(&p);
    return 0;
}

int inv_main_ult(int argc, char **argv)
{
    if (argc >= 3 && !strcmp(argv[1], "prc-json")) return prc_json(argv[2], argc >= 4 ? argv[3] : NULL);
    fprintf(stderr, "usage: sminv ult prc-json FILE [LABELS_DIR]\n");
    return 2;
}
