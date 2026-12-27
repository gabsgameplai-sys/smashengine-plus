// ult_audio_opus.c — Ultimate's songs through libopus (see ult_audio_opus.h).
#include "ult_audio_opus.h"

#include <stdlib.h>
#include <string.h>

#include "sm_be.h"
#include "ult_audio_data.h"

#ifdef ULT_HAVE_OPUS
#include <opus.h>

#define MAX_PACKET_SAMPLES 5760   // 120 ms at 48 kHz, Opus's longest frame

struct UltOpusStream {
    const u8 *e;
    u32 size;
    UltOpusHead h;
    OpusDecoder *dec;
    int dec_size;
    u8 *loop_dec;              // the decoder's state before the loop start's packet
    u32 loop_packet;           // that packet's offset
    s64 loop_t0;               // and its first sample's song time
    bool loop_saved;
    u32 packet;                // the next packet's offset (from the entry's start)
    s64 t0;                    // the song time of buf's first sample (decoder output - pre-skip)
    s16 buf[MAX_PACKET_SAMPLES * 2];
    u32 buf_n, buf_at;
    u32 packets;
};

bool ult_opus_available(void) { return true; }

UltOpusStream *ult_opus_open(const u8 *entry, u32 size)
{
    UltOpusStream *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    if (!ult_opus_head(entry, size, &s->h)) {
        free(s);
        return NULL;
    }
    s->e = entry;
    s->size = size;
    s->dec_size = opus_decoder_get_size((int)s->h.channels);
    s->dec = malloc((size_t)s->dec_size);
    s->loop_dec = malloc((size_t)s->dec_size);
    if (!s->dec || !s->loop_dec || opus_decoder_init(s->dec, (opus_int32)s->h.rate, (int)s->h.channels) != OPUS_OK) {
        ult_opus_close(s);
        return NULL;
    }
    s->packet = s->h.data;
    s->t0 = -(s64)s->h.preskip;
    return s;
}

u32 ult_opus_rate(const UltOpusStream *s) { return s->h.rate; }
u32 ult_opus_packets(const UltOpusStream *s) { return s->packets; }
s64 ult_opus_tell(const UltOpusStream *s) { return s->t0 + s->buf_at; }

// Decode the next packet into buf; false at the data's end or on a bad packet.
static bool next_packet(UltOpusStream *s)
{
    u32 end = s->h.data + s->h.data_size;
    if (s->packet + 8 > end) return false;
    u32 n = be_u32(s->e + s->packet);
    if (!n || s->packet + 8 + n > end) return false;
    s64 first = s->t0 + s->buf_n;   // this packet's first sample
    if (s->h.loop && !s->loop_saved) {   // a candidate for the loop's packet
        memcpy(s->loop_dec, s->dec, (size_t)s->dec_size);
        s->loop_packet = s->packet;
        s->loop_t0 = first;
    }
    int got = opus_decode(s->dec, s->e + s->packet + 8, (opus_int32)n, s->buf, MAX_PACKET_SAMPLES, 0);
    if (got <= 0) return false;
    s->packets++;
    s->packet += 8 + n;
    s->t0 = first;
    s->buf_n = (u32)got;
    s->buf_at = first < 0 ? (u32)(-first < got ? -first : got) : 0;   // the pre-skip
    if (s->h.loop && !s->loop_saved && first <= (s64)s->h.loop_start && (s64)s->h.loop_start < first + got)
        s->loop_saved = true;
    return true;
}

u32 ult_opus_read(UltOpusStream *s, s16 *out, u32 frames)
{
    u32 done = 0, guard = 0;
    u32 ch = s->h.channels;
    while (done < frames) {
        s64 t = s->t0 + s->buf_at;   // (the next sample's song time, even past this packet)
        // the loop end, or the packets' end before it (the header's loop end can lie a few dozen
        // samples past the last packet's)
        bool at_end = s->buf_at >= s->buf_n && s->packet + 8 > s->h.data + s->h.data_size;
        if (s->h.loop && s->loop_saved && (t > (s64)s->h.loop_end || at_end)) {
            // back to the loop start: its packet again, from the state before it
            if (++guard > 4) return done;
            memcpy(s->dec, s->loop_dec, (size_t)s->dec_size);
            s->packet = s->loop_packet;
            s->t0 = s->loop_t0;
            s->buf_n = s->buf_at = 0;
            if (!next_packet(s)) return done;
            s64 at = (s64)s->h.loop_start - s->t0;
            s->buf_at = at < 0 ? 0 : (u32)at;
            continue;
        }
        if (s->buf_at >= s->buf_n) {
            if (!next_packet(s)) return done;
            continue;
        }
        guard = 0;
        const s16 *p = s->buf + (size_t)s->buf_at * ch;
        out[2 * done] = p[0];
        out[2 * done + 1] = ch > 1 ? p[1] : p[0];
        s->buf_at++;
        done++;
    }
    return done;
}

void ult_opus_close(UltOpusStream *s)
{
    if (!s) return;
    free(s->dec);
    free(s->loop_dec);
    free(s);
}

#else   // no libopus: songs are silent

bool ult_opus_available(void) { return false; }
UltOpusStream *ult_opus_open(const u8 *entry, u32 size)
{
    (void)entry, (void)size;
    return NULL;
}
u32 ult_opus_rate(const UltOpusStream *s) { (void)s; return 48000; }
u32 ult_opus_read(UltOpusStream *s, s16 *out, u32 frames) { (void)s, (void)out, (void)frames; return 0; }
void ult_opus_close(UltOpusStream *s) { (void)s; }
u32 ult_opus_packets(const UltOpusStream *s) { (void)s; return 0; }
s64 ult_opus_tell(const UltOpusStream *s) { (void)s; return 0; }

#endif
