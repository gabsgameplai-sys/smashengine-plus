// au_idsp.c — Namco IDSP (see au_idsp.h).
#include "au_idsp.h"

#include <stdlib.h>
#include <string.h>

#include "sm_be.h"

bool au_idsp_parse(const u8 *b, u32 size, AuIdsp *out)
{
    memset(out, 0, sizeof *out);
    if (!b || size < 0x30 || memcmp(b, "IDSP", 4)) return false;
    AuIdsp h = { 0 };
    h.data = b;
    h.size = size;
    h.channels = be_u32(b + 0x08);
    h.rate = be_u32(b + 0x0C);
    h.samples = be_u32(b + 0x10);
    h.interleave = be_u32(b + 0x1C);
    u32 hdr = be_u32(b + 0x20), spacing = be_u32(b + 0x24);
    h.start = be_u32(b + 0x28);
    h.chan_size = be_u32(b + 0x2C);
    if (h.channels < 1 || h.channels > AU_IDSP_MAX_CH || !h.rate || !h.samples || h.start >= size) return false;
    if (h.interleave & 7) return false;   // whole frames only
    for (u32 c = 0; c < h.channels; c++) {
        u32 o = hdr + c * spacing;
        if ((u64)o + 0x60 > size) return false;
        const u8 *p = b + o;
        AuDspState *st = &h.init[c];
        for (int k = 0; k < 16; k++) st->coef[k] = be_s16(p + 0x1C + 2 * k);
        st->ps = (u8)be_u16(p + 0x3E);
        st->hist1 = be_s16(p + 0x40);
        st->hist2 = be_s16(p + 0x42);
        if (c == 0) {
            // the loop from the channel header (the file's own 0x14 / 0x18 say the same in samples)
            u32 lflag = be_u16(p + 0x0C), ls = be_u32(p + 0x10), le = be_u32(p + 0x14), cur = be_u32(p + 0x18);
            if (lflag && le > ls && ls >= cur) {
                h.loop = true;
                h.loop_start = au_dsp_sample_index(ls) - au_dsp_sample_index(cur);
                h.loop_end = au_dsp_sample_index(le) - au_dsp_sample_index(cur);
                if (h.loop_end >= h.samples) h.loop_end = h.samples - 1;   // vgmstream's fix_looping
                if (h.loop_start > h.loop_end) h.loop = false;
            }
        }
    }
    *out = h;
    return true;
}

u32 au_idsp_frame_offset(const AuIdsp *h, u32 c, u32 f)
{
    u64 o;
    if (h->interleave) {
        u64 byte = (u64)f * 8, block = byte / h->interleave, within = byte % h->interleave;
        o = h->start + (block * h->channels + c) * h->interleave + within;
    } else {
        o = h->start + (u64)c * h->chan_size + (u64)f * 8;
        if (h->chan_size && (u64)f * 8 >= h->chan_size) return h->size;
    }
    return o + 8 <= h->size ? (u32)o : h->size;
}

// One frame of channel c into out (14 samples); false past the data.
static bool decode_frame(const AuIdsp *h, u32 c, u32 f, AuDspState *st, s16 *out)
{
    u32 o = au_idsp_frame_offset(h, c, f);
    if (o >= h->size) return false;
    return au_dsp_decode_frames(h->data + o, 8, 14, st, out) == 14;
}

s16 *au_idsp_decode_all(const AuIdsp *h, u32 *frames, u32 *channels)
{
    u32 nch = h->channels > 2 ? 2 : h->channels;
    u32 n = h->samples, nfr = (n + 13) / 14;
    s16 *pcm = calloc((size_t)n * nch + 1, sizeof *pcm);
    if (!pcm) return NULL;
    u32 got = n;
    for (u32 c = 0; c < nch; c++) {
        AuDspState st = h->init[c];
        s16 tmp[14];
        u32 w = 0;
        for (u32 f = 0; f < nfr && w < n; f++) {
            if (!decode_frame(h, c, f, &st, tmp)) break;
            for (u32 k = 0; k < 14 && w < n; k++) pcm[(size_t)w++ * nch + c] = tmp[k];
        }
        if (w < got) got = w;
    }
    if (!got) {
        free(pcm);
        return NULL;
    }
    *frames = got;
    *channels = nch;
    return pcm;
}

void au_idsp_stream_init(AuIdspStream *s, const AuIdsp *h)
{
    memset(s, 0, sizeof *s);
    s->h = *h;
    for (u32 c = 0; c < 2 && c < h->channels; c++) s->st[c] = h->init[c];
}

static bool stream_next(AuIdspStream *s)
{
    const AuIdsp *h = &s->h;
    u32 nch = h->channels > 2 ? 2 : h->channels;
    u32 first = s->frame * 14;
    if (first >= h->samples) return false;
    // the loop's frame: keep the decoder's state before it, to come back to
    if (h->loop && !s->loop_saved && first <= h->loop_start && h->loop_start < first + 14) {
        memcpy(s->loop_st, s->st, sizeof s->st);
        s->loop_saved = true;
    }
    for (u32 c = 0; c < nch; c++)
        if (!decode_frame(h, c, s->frame, &s->st[c], s->buf[c])) return false;
    if (nch == 1) memcpy(s->buf[1], s->buf[0], sizeof s->buf[0]);
    s->pos = first;
    s->buf_n = h->samples - first < 14 ? h->samples - first : 14;
    s->buf_at = 0;
    s->frame++;
    return true;
}

u32 au_idsp_stream_read(AuIdspStream *s, s16 *out, u32 frames)
{
    const AuIdsp *h = &s->h;
    u32 done = 0, guard = 0;
    while (done < frames) {
        u32 sample = s->pos + s->buf_at;   // (the next sample, even past the current frame)
        if (h->loop && s->loop_saved && sample > h->loop_end) {
            // back to the loop start: its frame again from the saved state
            if (++guard > 4) return done;
            memcpy(s->st, s->loop_st, sizeof s->st);
            s->frame = h->loop_start / 14;
            s->buf_n = s->buf_at = 0;
            if (!stream_next(s)) return done;
            s->buf_at = h->loop_start - s->pos;
            continue;
        }
        if (s->buf_at >= s->buf_n) {
            if (!stream_next(s)) return done;
            continue;
        }
        guard = 0;
        out[2 * done] = s->buf[0][s->buf_at];
        out[2 * done + 1] = s->buf[1][s->buf_at];
        s->buf_at++;
        done++;
    }
    return done;
}
