// audio_idsp_synth — the Namco IDSP wrapper (au_idsp.h) on synthetic files, no game data:
//   1. a stereo IDSP interleaved in 0x10-byte blocks and the same sound with each channel's data whole
//      (interleave 0) decode to the same samples, each channel's being au_dsp's decode of its frames;
//   2. the header: channels, rate, samples, the loop from the channel header's nibble addresses;
//   3. the stream: it plays to the loop end, then from the loop start (mid-frame), again and again,
//      sample for sample what the whole decode says; mono comes out on both sides;
//   4. malformed headers are refused (bad magic, zero channels, data past the end, odd interleave).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_idsp.h"
#include "sm_be.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

#define NFRAMES 40                 // ADPCM frames per channel
#define NSAMPLES (NFRAMES * 14 - 5)

static u32 s_rng = 12345;
static u8 rnd(void) { s_rng = s_rng * 1103515245u + 12345u; return (u8)(s_rng >> 16); }

// Channel c's frames: a header byte (predictor 0..7, scale 0..11) and 7 random bytes.
static void make_frames(u8 *out, u32 c)
{
    for (u32 f = 0; f < NFRAMES; f++) {
        out[8 * f] = (u8)(((f + c) % 8) << 4 | (rnd() % 12));
        for (u32 k = 1; k < 8; k++) out[8 * f + k] = rnd();
    }
}

static const s16 kCoef[2][16] = {
    { 1000, -500, 2048, 0, 1500, -800, 3000, -1000, 500, 200, 0, 0, 2500, -1200, 1800, -900 },
    { 900, -400, 2000, -100, 1400, -700, 2900, -1100, 600, 100, 100, 0, 2400, -1100, 1700, -800 },
};

// An IDSP of `channels` channels over frames[c], interleaved by `il` bytes (0: whole channels).
static u8 *make_idsp(u32 channels, u32 il, u8 frames[2][NFRAMES * 8], bool loop, u32 *size)
{
    u32 hdr = 0x40, spacing = 0x60, start = hdr + spacing * channels, chan = NFRAMES * 8;
    u32 data = channels * chan;
    u8 *b = calloc(1, start + data);
    memcpy(b, "IDSP", 4);
    be_w32(b + 0x08, channels);
    be_w32(b + 0x0C, 32000);
    be_w32(b + 0x10, NSAMPLES);
    be_w32(b + 0x14, loop ? 100 : 0);
    be_w32(b + 0x18, loop ? 400 : 0);
    be_w32(b + 0x1C, il);
    be_w32(b + 0x20, hdr);
    be_w32(b + 0x24, spacing);
    be_w32(b + 0x28, start);
    be_w32(b + 0x2C, chan);
    for (u32 c = 0; c < channels; c++) {
        u8 *p = b + hdr + spacing * c;
        be_w32(p, NSAMPLES);
        be_w32(p + 4, NFRAMES * 16);
        be_w32(p + 8, 32000);
        be_w16(p + 0x0C, loop ? 1 : 0);
        // loop start sample 100 = frame 7 (98) + 2 -> nibble 16*7 + 2 + 2; end sample 400 = frame 28 (392) + 8
        be_w32(p + 0x10, loop ? 16 * 7 + 4 : 2);
        be_w32(p + 0x14, loop ? 16 * 28 + 10 : 0);
        be_w32(p + 0x18, 2);
        for (int k = 0; k < 16; k++) be_w16(p + 0x1C + 2 * k, (u16)kCoef[c][k]);
        be_w16(p + 0x3E, frames[c][0]);
    }
    for (u32 c = 0; c < channels; c++)
        for (u32 byte = 0; byte < chan; byte++) {
            u32 o = il ? start + ((byte / il) * channels + c) * il + byte % il : start + c * chan + byte;
            b[o] = frames[c][byte];
        }
    *size = start + data;
    return b;
}

int main(void)
{
    static u8 frames[2][NFRAMES * 8];
    make_frames(frames[0], 0);
    make_frames(frames[1], 1);
    // the reference: each channel through au_dsp directly
    static s16 ref[2][NFRAMES * 14];
    for (u32 c = 0; c < 2; c++) {
        AuDspState st;
        memset(&st, 0, sizeof st);
        memcpy(st.coef, kCoef[c], sizeof st.coef);
        CHECK(au_dsp_decode_frames(frames[c], sizeof frames[c], NSAMPLES, &st, ref[c]) == NSAMPLES, "reference decode");
    }

    // 1-2. interleaved and whole, stereo
    u32 s1, s2;
    u8 *f1 = make_idsp(2, 0x10, frames, true, &s1), *f2 = make_idsp(2, 0, frames, true, &s2);
    AuIdsp h1, h2;
    CHECK(au_idsp_parse(f1, s1, &h1) && au_idsp_parse(f2, s2, &h2), "parse");
    CHECK(h1.channels == 2 && h1.rate == 32000 && h1.samples == NSAMPLES && h1.interleave == 0x10, "header: %u ch %u Hz %u", h1.channels,
          h1.rate, h1.samples);
    CHECK(h1.loop && h1.loop_start == 100 && h1.loop_end == 400, "loop %u..%u", h1.loop_start, h1.loop_end);
    u32 n1, c1, n2, c2;
    s16 *p1 = au_idsp_decode_all(&h1, &n1, &c1), *p2 = au_idsp_decode_all(&h2, &n2, &c2);
    CHECK(p1 && p2 && n1 == NSAMPLES && n2 == NSAMPLES && c1 == 2 && c2 == 2, "decode_all");
    bool same = p1 && p2;
    for (u32 i = 0; same && i < NSAMPLES; i++)
        same = p1[2 * i] == ref[0][i] && p1[2 * i + 1] == ref[1][i] && p2[2 * i] == ref[0][i] && p2[2 * i + 1] == ref[1][i];
    CHECK(same, "interleaved and whole layouts decode to au_dsp's samples");

    // 3. the stream loops: 0..400, then 100..400, ...
    AuIdspStream st;
    au_idsp_stream_init(&st, &h1);
    static s16 out[3000 * 2];
    u32 got = au_idsp_stream_read(&st, out, 1500);
    bool loops = got == 1500;
    for (u32 i = 0; loops && i < 1500; i++) {
        u32 src = i <= 400 ? i : 100 + (i - 401) % 301;
        loops = out[2 * i] == p1[2 * src] && out[2 * i + 1] == p1[2 * src + 1];
        if (!loops) printf("  stream differs at %u (source %u)\n", i, src);
    }
    CHECK(loops, "the stream plays 0..400 then loops from 100 (%u frames)", got);
    // in small reads too (the loop crossed inside a read and at a read's edge)
    au_idsp_stream_init(&st, &h1);
    u32 at = 0;
    for (u32 k = 1; at < 1500; k = k % 13 + 1) at += au_idsp_stream_read(&st, out + 2 * at, at + k <= 1500 ? k : 1500 - at);
    bool chunked = true;
    for (u32 i = 0; chunked && i < 1500; i++) {
        u32 src = i <= 400 ? i : 100 + (i - 401) % 301;
        chunked = out[2 * i] == p1[2 * src] && out[2 * i + 1] == p1[2 * src + 1];
    }
    CHECK(chunked, "the same in small reads");
    // mono, unlooped: both sides, and the stream ends with the sound
    u32 s3;
    u8 *f3 = make_idsp(1, 0x10, frames, false, &s3);
    AuIdsp h3;
    CHECK(au_idsp_parse(f3, s3, &h3) && h3.channels == 1 && !h3.loop, "mono header");
    au_idsp_stream_init(&st, &h3);
    got = au_idsp_stream_read(&st, out, 3000);
    bool mono = got == NSAMPLES;
    for (u32 i = 0; mono && i < got; i++) mono = out[2 * i] == ref[0][i] && out[2 * i + 1] == ref[0][i];
    CHECK(mono, "mono: %u frames on both sides, then the end", got);

    // 4. refusals
    AuIdsp bad;
    f3[0] = 'X';
    CHECK(!au_idsp_parse(f3, s3, &bad), "bad magic");
    f3[0] = 'I';
    be_w32(f3 + 0x08, 0);
    CHECK(!au_idsp_parse(f3, s3, &bad), "no channels");
    be_w32(f3 + 0x08, 1);
    be_w32(f3 + 0x1C, 0x0C);
    CHECK(!au_idsp_parse(f3, s3, &bad), "interleave not whole frames");
    be_w32(f3 + 0x1C, 0x10);
    CHECK(!au_idsp_parse(f3, 0x50, &bad), "channel header past the end");
    free(f1), free(f2), free(f3), free(p1), free(p2);

    if (s_fail) {
        printf("audio_idsp_synth: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("audio_idsp_synth: ok\n");
    return 0;
}
