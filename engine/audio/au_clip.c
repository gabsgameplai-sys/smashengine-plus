// au_clip.c — see au_clip.h. The decoders' implementations are compiled once, in vendor/au_vendor.c.
#include "au_clip.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "vendor/dr_mp3.h"
#include "vendor/dr_wav.h"
#define STB_VORBIS_HEADER_ONLY
#include "vendor/stb_vorbis.c"
#ifdef AU_HAVE_OPUS
#include <opus.h>
#include <opus_multistream.h>
#endif

// --- Ogg Opus (RFC 7845): the pages' packets, the OpusHead, then libopus -----------------------------------
// A packet of an Ogg stream: its bytes gathered across the lacing (one logical stream; the CRC isn't checked).
typedef struct OggReader {
    const u8 *b;
    size_t n, at;               // the file, and the next page's offset
    const u8 *seg;              // the page now: its segment table, how many, which is next, its body's next byte
    u32 nseg, si;
    const u8 *body;
    u8 *pkt;                    // the packet being gathered
    size_t len, cap;
    u64 granule;                // the last page read's granule position (Opus: 48 kHz samples, the pre-skip included)
} OggReader;

static bool ogg_page(OggReader *r)
{
    if (r->at + 27 > r->n || memcmp(r->b + r->at, "OggS", 4)) return false;
    const u8 *p = r->b + r->at;
    const u32 nseg = p[26];
    if (r->at + 27 + nseg > r->n) return false;
    size_t body = 0;
    for (u32 i = 0; i < nseg; i++) body += p[27 + i];
    if (r->at + 27 + nseg + body > r->n) return false;
    r->seg = p + 27, r->nseg = nseg, r->si = 0, r->body = p + 27 + nseg;
    u64 g = 0;
    for (int i = 7; i >= 0; i--) g = g << 8 | p[6 + i];
    if (g != ~0ull) r->granule = g;   // (-1: no packet ends on this page)
    r->at += 27 + nseg + body;
    return true;
}

// The next whole packet (r->pkt, r->len); false at the end.
static bool ogg_packet(OggReader *r)
{
    r->len = 0;
    for (;;) {
        if (r->si >= r->nseg && !ogg_page(r)) return false;
        while (r->si < r->nseg) {
            const u32 l = r->seg[r->si++];
            if (r->len + l > r->cap) {
                const size_t cap = (r->len + l) * 2 + 1024;
                u8 *g = realloc(r->pkt, cap);
                if (!g) return false;
                r->pkt = g, r->cap = cap;
            }
            memcpy(r->pkt + r->len, r->body, l), r->body += l, r->len += l;
            if (l < 255) return true;   // (a lacing value under 255 ends the packet)
        }
    }
}

static bool is_opus(const u8 *b, size_t n)
{
    if (n < 28 + 8 || memcmp(b, "OggS", 4)) return false;
    const u32 nseg = b[26];
    return 27 + nseg + 8 <= n && !memcmp(b + 27 + nseg, "OpusHead", 8);
}

#ifdef AU_HAVE_OPUS
// An Ogg Opus stream decoded a packet at a time (a song isn't decoded whole when it starts): 48 kHz, its channels as the head says
// (more than 2: folded by the caller), the pre-skip dropped, the head's output gain applied, the end trimmed where the last page's
// granule says. A seek goes to the page 80 ms before the sample (RFC 7845's pre-roll), decodes from there and drops up to it.
#define OPUS_PREROLL 3840u      // 80 ms at 48 kHz
typedef struct OpusDec {
    OggReader r;
    size_t audio_at;            // the first audio page's offset (after OpusHead and OpusTags): a rewind goes back to it
    OpusDecoder *d1;
    OpusMSDecoder *dm;
    u32 ch, preskip;
    f32 gain;
    u64 start;                  // the granule of the first audio sample (0 unless the stream was cut from a longer one)
    u64 pos;                    // the granule (48 kHz samples, the pre-skip included) of the decoder's next sample
    u64 drop_to;                // the samples before this granule are decoded and dropped (the pre-skip, a seek's pre-roll)
    u64 end;                    // the last page's granule: where the audio stops (0: unknown)
    s16 *buf;                   // the last packet decoded (120 ms at most), and its next frame
    u32 buf_n, buf_at;
} OpusDec;

// A page's header at `at`: its granule (~0: no packet ends on it), its flags and its whole size; false past the end or not a page.
static bool ogg_page_head(const u8 *b, size_t n, size_t at, u64 *granule, u8 *flags, size_t *size)
{
    if (at + 27 > n || memcmp(b + at, "OggS", 4)) return false;
    const u32 nseg = b[at + 26];
    if (at + 27 + nseg > n) return false;
    size_t body = 0;
    for (u32 i = 0; i < nseg; i++) body += b[at + 27 + i];
    if (at + 27 + nseg + body > n) return false;
    u64 g = 0;
    for (int i = 7; i >= 0; i--) g = g << 8 | b[at + 6 + i];
    *granule = g, *flags = b[at + 5], *size = 27 + nseg + body;
    return true;
}

static void opus_dec_reset(OpusDec *d)
{
    if (d->d1) opus_decoder_ctl(d->d1, OPUS_RESET_STATE);
    if (d->dm) opus_multistream_decoder_ctl(d->dm, OPUS_RESET_STATE);
    d->r.si = d->r.nseg = 0;   // (the next packet starts a page)
    d->buf_n = d->buf_at = 0;
}

static void opus_dec_close(OpusDec *d)
{
    if (!d) return;
    if (d->d1) opus_decoder_destroy(d->d1);
    if (d->dm) opus_multistream_decoder_destroy(d->dm);
    free(d->r.pkt);
    free(d->buf);
    free(d);
}

static OpusDec *opus_dec_open(const u8 *b, size_t n)
{
    OpusDec *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->r = (OggReader){ b, n, 0, NULL, 0, 0, NULL, NULL, 0, 0, 0 };
    OggReader *r = &d->r;
    if (!ogg_packet(r) || r->len < 19 || memcmp(r->pkt, "OpusHead", 8)) goto fail;
    d->ch = r->pkt[9], d->preskip = (u32)r->pkt[10] | (u32)r->pkt[11] << 8;
    const s16 g = (s16)((u16)r->pkt[16] | (u16)r->pkt[17] << 8);   // (Q7.8 dB)
    d->gain = powf(10.0F, (f32)g / (20.0F * 256.0F));
    const u8 family = r->pkt[18];
    int err = 0;
    if (!d->ch) goto fail;
    if (family == 0 && d->ch <= 2) d->d1 = opus_decoder_create(48000, (int)d->ch, &err);
    else if (r->len >= 21u + d->ch) d->dm = opus_multistream_decoder_create(48000, (int)d->ch, r->pkt[19], r->pkt[20], r->pkt + 21, &err);
    if (err != OPUS_OK || (!d->d1 && !d->dm)) goto fail;
    if (!ogg_packet(r)) goto fail;   // (OpusTags: it ends its page, so the audio starts on a page of its own)
    d->audio_at = r->at;
    for (size_t at = d->audio_at, sz; ; at += sz) {   // (the pages' headers only: the end's granule)
        u64 gr;
        u8 fl;
        if (!ogg_page_head(b, n, at, &gr, &fl, &sz)) break;
        if (gr != ~0ull) d->end = gr;
    }
    {   // (the first audio page's granule less the packets that end on it: where the stream starts, RFC 7845 §4)
        OggReader q = { b, n, d->audio_at, NULL, 0, 0, NULL, NULL, 0, 0, 0 };
        u64 sum = 0;
        size_t first_end = 0;
        while (ogg_packet(&q)) {
            if (!first_end) first_end = q.at;
            if (q.at != first_end) break;   // (it ended on the next page)
            const int ns = opus_packet_get_nb_samples(q.pkt, (opus_int32)q.len, 48000);
            if (ns > 0) sum += (u64)ns;
        }
        u64 g0 = 0;
        u8 fl;
        size_t sz;
        if (ogg_page_head(b, n, d->audio_at, &g0, &fl, &sz) && g0 != ~0ull && g0 >= sum) d->start = g0 - sum;
        free(q.pkt);
    }
    d->buf = malloc((size_t)5760 * d->ch * sizeof(s16));   // (120 ms at 48 kHz: the longest packet)
    if (!d->buf) goto fail;
    d->pos = d->start, d->drop_to = d->start + d->preskip;
    return d;
fail:
    opus_dec_close(d);
    return NULL;
}

// The audio's length in frames (the pre-skip off); 0 unknown.
static u64 opus_dec_frames(const OpusDec *d) { return d->end > d->start + d->preskip ? d->end - d->start - d->preskip : 0; }

// Up to `frames` frames into `out` (interleaved, the stream's channels); 0 at the end.
static u32 opus_dec_read(OpusDec *d, s16 *out, u32 frames)
{
    u32 done = 0;
    while (done < frames) {
        if (d->buf_at < d->buf_n) {
            u32 k = d->buf_n - d->buf_at;
            if (k > frames - done) k = frames - done;
            memcpy(out + (size_t)done * d->ch, d->buf + (size_t)d->buf_at * d->ch, (size_t)k * d->ch * sizeof(s16));
            d->buf_at += k, done += k;
            continue;
        }
        if (d->end && d->pos >= d->end) break;
        if (!ogg_packet(&d->r)) break;
        const int got = d->d1 ? opus_decode(d->d1, d->r.pkt, (opus_int32)d->r.len, d->buf, 5760, 0)
                              : opus_multistream_decode(d->dm, d->r.pkt, (opus_int32)d->r.len, d->buf, 5760, 0);
        if (got <= 0) continue;
        const u64 a = d->pos;
        d->pos += (u64)got;
        u64 from = a < d->drop_to ? d->drop_to - a : 0, to = (u64)got;
        if (d->end && d->pos > d->end) to = d->end > a ? d->end - a : 0;   // (the end trim)
        if (from >= to) continue;
        if (d->gain != 1.0F) au_clip_apply_gain(d->buf + (size_t)from * d->ch, (size_t)(to - from) * d->ch, d->gain);
        d->buf_at = (u32)from, d->buf_n = (u32)to;
    }
    return done;
}

static void opus_dec_rewind(OpusDec *d)
{
    opus_dec_reset(d);
    d->r.at = d->audio_at;
    d->pos = d->start, d->drop_to = d->start + d->preskip;
}

// To frame `f` (the pre-skip off): from the last page that ends 80 ms or more before it, the samples up to it dropped. False past
// the end (the stream is then where it was).
static bool opus_dec_seek(OpusDec *d, u64 f)
{
    const u64 t = d->start + d->preskip + f;
    if (d->end && t >= d->end) return false;
    size_t at = d->audio_at, best_at = d->audio_at;
    u64 best_pos = d->start;
    for (size_t sz;; at += sz) {
        u64 gr;
        u8 fl;
        if (!ogg_page_head(d->r.b, d->r.n, at, &gr, &fl, &sz)) break;
        if (gr == ~0ull) continue;
        if (gr + OPUS_PREROLL > t) break;
        u64 g2;
        u8 fl2;
        size_t sz2;
        // (a page whose next one starts with the rest of a packet isn't a place to start: that packet's head is on this one)
        if (ogg_page_head(d->r.b, d->r.n, at + sz, &g2, &fl2, &sz2) && !(fl2 & 1u)) best_at = at + sz, best_pos = gr;
    }
    opus_dec_reset(d);
    d->r.at = best_at;
    d->pos = best_pos, d->drop_to = t;
    return true;
}

// The whole file decoded (au_clip_decode), *frames and *channels set; NULL when it doesn't decode.
static s16 *opus_decode_all(const u8 *b, size_t n, u64 *frames, u32 *channels)
{
    OpusDec *d = opus_dec_open(b, n);
    if (!d) return NULL;
    u64 cap = opus_dec_frames(d) + 5760, fr = 0;
    s16 *out = malloc((size_t)cap * d->ch * sizeof(s16));
    while (out) {
        if (fr + 4096 > cap) {
            const u64 nc = cap * 2;
            s16 *g = realloc(out, (size_t)nc * d->ch * sizeof(s16));
            if (!g) break;
            out = g, cap = nc;
        }
        const u32 got = opus_dec_read(d, out + (size_t)fr * d->ch, 4096);
        if (!got) break;
        fr += got;
    }
    *channels = d->ch;
    opus_dec_close(d);
    if (!fr) {
        free(out);
        return NULL;
    }
    *frames = fr;
    return out;
}
#endif

AuClipFormat au_clip_format(const u8 *b, size_t n)
{
    if (!b || n < 4) return AU_CLIP_UNKNOWN;
    if (n >= 12 && !memcmp(b, "RIFF", 4) && !memcmp(b + 8, "WAVE", 4)) return AU_CLIP_WAV;
    if (!memcmp(b, "OggS", 4)) return is_opus(b, n) ? AU_CLIP_OPUS : AU_CLIP_OGG;
    if (!memcmp(b, "ID3", 3)) return AU_CLIP_MP3;
    if (b[0] == 0xFF && (b[1] & 0xE0) == 0xE0) return AU_CLIP_MP3;
    return AU_CLIP_UNKNOWN;
}

// Interleaved s16 of `ch` channels -> 1 or 2 (more: the first two, which is what the formats put front).
static s16 *fold(s16 *pcm, u64 frames, u32 ch, u32 *out_ch)
{
    if (ch <= 2) {
        *out_ch = ch;
        return pcm;
    }
    for (u64 i = 0; i < frames; i++) {
        pcm[2 * i] = pcm[(size_t)i * ch];
        pcm[2 * i + 1] = pcm[(size_t)i * ch + 1];
    }
    *out_ch = 2;
    return pcm;
}

s16 *au_clip_decode(const u8 *b, size_t n, u32 *frames, u32 *channels, u32 *rate)
{
    *frames = *channels = *rate = 0;
    s16 *pcm = NULL, *out = NULL;
    u64 fr = 0;
    u32 ch = 0, sr = 0;
    switch (au_clip_format(b, n)) {
    case AU_CLIP_WAV: {
        unsigned int c = 0, r = 0;
        drwav_uint64 f = 0;
        pcm = drwav_open_memory_and_read_pcm_frames_s16(b, n, &c, &r, &f, NULL);
        ch = c, sr = r, fr = f;
        if (pcm) {
            out = malloc((size_t)fr * ch * sizeof(s16) + 1);
            if (out) memcpy(out, pcm, (size_t)fr * ch * sizeof(s16));
            drwav_free(pcm, NULL);
        }
        break;
    }
    case AU_CLIP_MP3: {
        drmp3_config cfg;
        drmp3_uint64 f = 0;
        pcm = drmp3_open_memory_and_read_pcm_frames_s16(b, n, &cfg, &f, NULL);
        ch = cfg.channels, sr = cfg.sampleRate, fr = f;
        if (pcm) {
            out = malloc((size_t)fr * ch * sizeof(s16) + 1);
            if (out) memcpy(out, pcm, (size_t)fr * ch * sizeof(s16));
            drmp3_free(pcm, NULL);
        }
        break;
    }
    case AU_CLIP_OGG: {
        int c = 0, r = 0;
        short *o = NULL;
        int f = n <= 0x7FFFFFFF ? stb_vorbis_decode_memory(b, (int)n, &c, &r, &o) : -1;
        if (f > 0 && o) out = (s16 *)o, ch = (u32)c, sr = (u32)r, fr = (u64)f;
        else free(o);
        break;
    }
#ifdef AU_HAVE_OPUS
    case AU_CLIP_OPUS: {
        out = opus_decode_all(b, n, &fr, &ch);
        sr = 48000;   // (Opus decodes at 48 kHz whatever the head's input rate says)
        break;
    }
#endif
    default: return NULL;
    }
    if (!out || !fr || !ch || sr < AU_MIN_SOURCE_RATE || sr > AU_MAX_SOURCE_RATE || fr > 0xFFFFFFFFull) {
        free(out);
        return NULL;
    }
    out = fold(out, fr, ch, channels);
    *frames = (u32)fr;
    *rate = sr;
    return out;
}

f32 au_clip_loudness(const s16 *pcm, u32 frames, u32 channels, u32 rate, f32 *peak)
{
    f32 pk = 0.0F;
    size_t ns = (size_t)frames * channels;
    for (size_t i = 0; i < ns; i++) {
        f32 v = fabsf((f32)pcm[i] / 32768.0F);
        if (v > pk) pk = v;
    }
    if (peak) *peak = pk;
    u32 block = rate * 4 / 10, hop = block / 4;
    if (!frames || !channels || !block) return -100.0F;
    if (frames < block) block = frames, hop = frames;
    // block mean squares (summed over channels, as BS.1770 does)
    u32 nb = (frames - block) / hop + 1;
    f64 *ms = malloc(sizeof(f64) * nb);
    if (!ms) return -100.0F;
    for (u32 k = 0; k < nb; k++) {
        f64 acc = 0.0;
        const s16 *p = pcm + (size_t)k * hop * channels;
        for (size_t i = 0; i < (size_t)block * channels; i++) {
            f64 v = (f64)p[i] / 32768.0;
            acc += v * v;
        }
        ms[k] = acc / (f64)block;
    }
    // absolute gate (-70 dB), then relative (10 dB under the mean of what passed)
    f64 sum = 0.0;
    u32 cnt = 0;
    const f64 abs_gate = pow(10.0, -70.0 / 10.0);
    for (u32 k = 0; k < nb; k++)
        if (ms[k] > abs_gate) sum += ms[k], cnt++;
    if (!cnt) {
        free(ms);
        return -100.0F;
    }
    f64 rel_gate = sum / cnt * pow(10.0, -10.0 / 10.0);
    sum = 0.0, cnt = 0;
    for (u32 k = 0; k < nb; k++)
        if (ms[k] > abs_gate && ms[k] > rel_gate) sum += ms[k], cnt++;
    free(ms);
    if (!cnt || sum <= 0.0) return -100.0F;
    // (a mono file's level counts once; a stereo file's both channels: as BS.1770 sums them)
    return (f32)(10.0 * log10(sum / cnt));
}

f32 au_clip_norm_gain(f32 loudness_db, f32 peak, f32 target_db, f32 ceiling)
{
    if (loudness_db <= -99.0F || !(peak > 0.0F)) return 1.0F;
    f32 g = powf(10.0F, (target_db - loudness_db) / 20.0F);
    if (peak * g > ceiling) g = ceiling / peak;
    if (g > 16.0F) g = 16.0F;   // (a near-silent file stays quiet rather than turning its noise up)
    if (g < 0.01F) g = 0.01F;
    return g;
}

void au_clip_apply_gain(s16 *pcm, size_t samples, f32 gain)
{
    if (gain == 1.0F) return;
    for (size_t i = 0; i < samples; i++) {
        f32 v = (f32)pcm[i] * gain;
        pcm[i] = (s16)(v > 32767.0F ? 32767 : v < -32768.0F ? -32768 : (s32)v);
    }
}

// --- streaming -------------------------------------------------------------------------------------------

struct AuClipStream {
    AuClipFormat fmt;
    bool loop, ended;
    f32 gain;
    u32 rate, ch;
    drwav wav;
    drmp3 mp3;
    stb_vorbis *ogg;
#ifdef AU_HAVE_OPUS
    OpusDec *opus;              // (a packet at a time)
#endif
    s16 tmp[4096 * 8];
};

AuClipStream *au_clip_stream_open(const u8 *b, size_t n, bool loop, f32 gain)
{
    AuClipStream *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->fmt = au_clip_format(b, n);
    s->loop = loop;
    s->gain = gain;
    bool ok = false;
    switch (s->fmt) {
    case AU_CLIP_WAV:
        ok = drwav_init_memory(&s->wav, b, n, NULL);
        if (ok) s->rate = s->wav.sampleRate, s->ch = s->wav.channels;
        break;
    case AU_CLIP_MP3:
        ok = drmp3_init_memory(&s->mp3, b, n, NULL);
        if (ok) s->rate = s->mp3.sampleRate, s->ch = s->mp3.channels;
        break;
    case AU_CLIP_OGG: {
        int e = 0;
        s->ogg = n <= 0x7FFFFFFF ? stb_vorbis_open_memory(b, (int)n, &e, NULL) : NULL;
        ok = s->ogg != NULL;
        if (ok) {
            stb_vorbis_info in = stb_vorbis_get_info(s->ogg);
            s->rate = in.sample_rate, s->ch = (u32)in.channels;
        }
        break;
    }
#ifdef AU_HAVE_OPUS
    case AU_CLIP_OPUS: {
        s->opus = opus_dec_open(b, n);
        ok = s->opus != NULL;
        if (ok) s->rate = 48000, s->ch = s->opus->ch;
        break;
    }
#endif
    default: break;
    }
    if (!ok || !s->ch || s->ch > 8 || s->rate < AU_MIN_SOURCE_RATE || s->rate > AU_MAX_SOURCE_RATE) {
        au_clip_stream_close(s);
        return NULL;
    }
    return s;
}

u32 au_clip_stream_rate(const AuClipStream *s) { return s ? s->rate : 0; }
bool au_clip_stream_ended(const AuClipStream *s) { return !s || s->ended; }

f64 au_clip_stream_length(AuClipStream *s)
{
    if (!s || !s->rate) return 0.0;
    u64 n = 0;
    switch (s->fmt) {
    case AU_CLIP_WAV: n = s->wav.totalPCMFrameCount; break;
    case AU_CLIP_MP3: n = drmp3_get_pcm_frame_count(&s->mp3); break;
    case AU_CLIP_OGG: n = stb_vorbis_stream_length_in_samples(s->ogg); break;
#ifdef AU_HAVE_OPUS
    case AU_CLIP_OPUS: n = opus_dec_frames(s->opus); break;
#endif
    default: break;
    }
    return (f64)n / (f64)s->rate;
}

void au_clip_window_pcm(s16 *pcm, u32 *frames, u32 ch, u32 rate, f64 start_s, f64 end_s, f64 fade_s)
{
    if (!pcm || !frames || !ch || !rate) return;
    const u64 n = *frames;
    const u64 a = start_s > 0.0 ? (u64)(start_s * (f64)rate) : 0;
    u64 b = end_s > 0.0 ? (u64)(end_s * (f64)rate) : n;
    const bool cut = b < n;
    if (b > n) b = n;
    if (a >= b) return;
    if (a) memmove(pcm, pcm + (size_t)a * ch, (size_t)(b - a) * ch * sizeof(s16));
    const u32 len = (u32)(b - a);
    *frames = len;
    if (!cut || !(fade_s > 0.0)) return;
    u32 f = (u32)(fade_s * (f64)rate);
    if (f > len) f = len;
    for (u32 i = 0; i < f; i++) {   // (the last frame silent: it fades to the end, not past it)
        const f32 g = (f32)(f - 1 - i) / (f32)f;
        s16 *x = pcm + (size_t)(len - f + i) * ch;
        for (u32 c = 0; c < ch; c++) x[c] = (s16)((f32)x[c] * g);
    }
}

// Up to `frames` frames of the file's own channels into s->tmp (frames <= 4096); 0 at the end.
static u32 raw_read(AuClipStream *s, u32 frames)
{
    switch (s->fmt) {
    case AU_CLIP_WAV: return (u32)drwav_read_pcm_frames_s16(&s->wav, frames, s->tmp);
    case AU_CLIP_MP3: return (u32)drmp3_read_pcm_frames_s16(&s->mp3, frames, s->tmp);
    case AU_CLIP_OGG: return (u32)stb_vorbis_get_samples_short_interleaved(s->ogg, (int)s->ch, s->tmp, (int)(frames * s->ch));
#ifdef AU_HAVE_OPUS
    case AU_CLIP_OPUS: return opus_dec_read(s->opus, s->tmp, frames);
#endif
    default: return 0;
    }
}

static void rewind_(AuClipStream *s)
{
    switch (s->fmt) {
    case AU_CLIP_WAV: drwav_seek_to_pcm_frame(&s->wav, 0); break;
    case AU_CLIP_MP3: drmp3_seek_to_pcm_frame(&s->mp3, 0); break;
    case AU_CLIP_OGG: stb_vorbis_seek_start(s->ogg); break;
#ifdef AU_HAVE_OPUS
    case AU_CLIP_OPUS: opus_dec_rewind(s->opus); break;
#endif
    default: break;
    }
}

bool au_clip_stream_seek(AuClipStream *s, f64 seconds)
{
    if (!s) return false;
    if (!(seconds > 0.0)) {   // (the beginning)
        rewind_(s);
        s->ended = false;
        return true;
    }
    u64 f = (u64)(seconds * (f64)s->rate);
    bool ok = false;
    switch (s->fmt) {
    case AU_CLIP_WAV: ok = f < s->wav.totalPCMFrameCount && drwav_seek_to_pcm_frame(&s->wav, f); break;
    case AU_CLIP_MP3: ok = drmp3_seek_to_pcm_frame(&s->mp3, f); break;   // (decodes forward to it: exact; false past the end)
    case AU_CLIP_OGG: ok = f < stb_vorbis_stream_length_in_samples(s->ogg) && stb_vorbis_seek(s->ogg, (unsigned)f); break;
#ifdef AU_HAVE_OPUS
    case AU_CLIP_OPUS: ok = opus_dec_seek(s->opus, f); break;   // (from a page 80 ms before it: within a step or two of the whole decode)
#endif
    default: break;
    }
    if (!ok) rewind_(s);   // (past the end, or a failed seek: from the start)
    s->ended = false;
    return ok;
}

u32 au_clip_stream_read(AuClipStream *s, s16 *out, u32 frames)
{
    u32 done = 0;
    bool rewound = false;
    while (s && !s->ended && done < frames) {
        u32 want = frames - done;
        if (want > 4096) want = 4096;
        u32 got = raw_read(s, want);
        if (!got) {
            if (!s->loop || rewound) { // the end (or a file that yields nothing even from its start)
                s->ended = true;
                break;
            }
            rewind_(s);
            rewound = true;
            continue;
        }
        rewound = false;
        for (u32 i = 0; i < got; i++) {
            s32 l = s->tmp[(size_t)i * s->ch], r = s->ch > 1 ? s->tmp[(size_t)i * s->ch + 1] : l;
            f32 fl = (f32)l * s->gain, fr = (f32)r * s->gain;
            out[2 * (done + i)] = (s16)(fl > 32767.0F ? 32767 : fl < -32768.0F ? -32768 : (s32)fl);
            out[2 * (done + i) + 1] = (s16)(fr > 32767.0F ? 32767 : fr < -32768.0F ? -32768 : (s32)fr);
        }
        done += got;
    }
    return done;
}

void au_clip_stream_close(AuClipStream *s)
{
    if (!s) return;
    if (s->fmt == AU_CLIP_WAV && s->rate) drwav_uninit(&s->wav);
    if (s->fmt == AU_CLIP_MP3 && s->rate) drmp3_uninit(&s->mp3);
    if (s->ogg) stb_vorbis_close(s->ogg);
#ifdef AU_HAVE_OPUS
    opus_dec_close(s->opus);
#endif
    free(s);
}

static u32 stream_read(void *user, s16 *out, u32 frames) { return au_clip_stream_read((AuClipStream *)user, out, frames); }

AuStream au_clip_stream_au(AuClipStream *s)
{
    AuStream st = { s, au_clip_stream_rate(s), stream_read };
    return st;
}
