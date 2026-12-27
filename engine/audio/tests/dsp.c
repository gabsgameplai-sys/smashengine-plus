// audio_dsp — the DSP ADPCM decoder (au_dsp.h) against hand-built frames whose output follows from
// the format's definition, sample by sample:
//   s = clamp16((nibble * 2^scale * 2048 + c0 * h1 + c1 * h2 + 1024) >> 11)
//   1. predictor 0 with zero coefficients: the output is the nibbles scaled, rounded to nearest;
//   2. a predictor of (1.0, 0) in 11-bit fixed point: a running sum (history carried across frames);
//   3. saturation at both ends;
//   4. starting mid-frame (an AXPBADDR current address past the header) with the header in force;
//      the frame boundary picks up the next header; nibble <-> sample index arithmetic;
//   5. whole-frame decoding (a stream block) agrees with the nibble-addressed path.
#include <stdio.h>
#include <string.h>

#include "au_dsp.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

// A frame: header byte, then 14 nibbles (high first).
static void frame(u8 *out, u8 header, const s8 nib[14])
{
    out[0] = header;
    for (int k = 0; k < 7; k++) out[1 + k] = (u8)(((nib[2 * k] & 0xF) << 4) | (nib[2 * k + 1] & 0xF));
}

static s16 ref(s32 nib, s32 scale, s32 c0, s32 c1, s16 *h1, s16 *h2)
{
    s32 s = (nib * (1 << scale) * 2048 + c0 * *h1 + c1 * *h2 + 1024) >> 11;
    s = s < -32768 ? -32768 : s > 32767 ? 32767 : s;
    *h2 = *h1;
    *h1 = (s16)s;
    return (s16)s;
}

int main(void)
{
    AuDspState st;
    u8 data[64];
    s16 out[128];
    // 1. scale 0 and scale 4, predictor 0 = (0, 0)
    {
        static const s8 n0[14] = { 0, 1, 2, 3, 7, -1, -2, -8, 5, -5, 4, -4, 6, -6 };
        frame(data, 0x00, n0);
        frame(data + 8, 0x04, n0);
        memset(&st, 0, sizeof st);
        u32 n = au_dsp_decode_frames(data, 16, 28, &st, out);
        CHECK(n == 28, "decoded %u", n);
        for (int i = 0; i < 14; i++) CHECK(out[i] == n0[i], "scale 0 sample %d: %d != %d", i, out[i], n0[i]);
        for (int i = 0; i < 14; i++) CHECK(out[14 + i] == n0[i] * 16, "scale 4 sample %d: %d != %d", i, out[14 + i], n0[i] * 16);
    }
    // 2. predictor 1 = (2048, 0): s = 2^scale * n + h1, history across frames
    {
        static const s8 n1[14] = { 1, 1, 1, 1, 2, 2, -3, -3, 7, 0, 0, -8, 1, 1 };
        frame(data, 0x12, n1);   // predictor 1, scale 2
        frame(data + 8, 0x10, n1);
        memset(&st, 0, sizeof st);
        st.coef[2] = 2048;
        st.hist1 = 100;
        st.hist2 = -50;
        u32 n = au_dsp_decode_frames(data, 16, 28, &st, out);
        s16 h1 = 100, h2 = -50;
        CHECK(n == 28, "decoded %u", n);
        for (int i = 0; i < 28; i++) {
            s16 e = ref(n1[i % 14], i < 14 ? 2 : 0, 2048, 0, &h1, &h2);
            CHECK(out[i] == e, "running sum sample %d: %d != %d", i, out[i], e);
        }
        CHECK(st.hist1 == h1 && st.hist2 == h2, "history carried");
    }
    // 3. saturation: a large positive then negative predictor gain
    {
        static const s8 n2[14] = { 7, 7, 7, 7, 7, 7, 7, -8, -8, -8, -8, -8, -8, -8 };
        frame(data, 0x3B, n2);   // predictor 3, scale 11
        memset(&st, 0, sizeof st);
        st.coef[6] = 4096;       // 2.0
        st.coef[7] = -2048;
        s16 h1 = 0, h2 = 0;
        u32 n = au_dsp_decode_frames(data, 8, 14, &st, out);
        CHECK(n == 14, "decoded %u", n);
        bool hit_hi = false, hit_lo = false;
        for (int i = 0; i < 14; i++) {
            s16 e = ref(n2[i], 11, 4096, -2048, &h1, &h2);
            CHECK(out[i] == e, "saturating sample %d: %d != %d", i, out[i], e);
            hit_hi |= out[i] == 32767;
            hit_lo |= out[i] == -32768;
        }
        CHECK(hit_hi && hit_lo, "both ends saturate");
    }
    // 4. nibble addressing: start at nibble 2 + 5 (mid frame 0) with the header given, end in frame 1
    {
        static const s8 a[14] = { 1, 2, 3, 4, 5, 6, 7, -1, -2, -3, -4, -5, -6, -7 };
        static const s8 b[14] = { 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3 };
        frame(data, 0x01, a);    // predictor 0, scale 1
        frame(data + 8, 0x03, b);   // scale 3
        memset(&st, 0, sizeof st);
        st.ps = 0x01;            // AXPBADPCM.pred_scale: the header in force at the start
        u32 start = 7, end = 16 + 2 + 3;   // frame 0 nibbles 7..15 (a[5..13]), frame 1's first four
        CHECK(au_dsp_sample_index(start) == 5, "index %u", au_dsp_sample_index(start));
        CHECK(au_dsp_sample_index(end) == 17, "index %u", au_dsp_sample_index(end));
        CHECK(au_dsp_samples_between(start, end) == 13, "count %u", au_dsp_samples_between(start, end));
        u32 n = au_dsp_decode(data, 16, start, end, &st, out, 128);
        CHECK(n == 13, "decoded %u", n);
        for (int i = 0; i < 9; i++) CHECK(out[i] == a[5 + i] * 2, "mid-frame sample %d: %d", i, out[i]);
        for (int i = 9; i < 13; i++) CHECK(out[i] == 3 * 8, "next frame sample %d: %d", i, out[i]);
        CHECK(st.ps == 0x03, "header picked up at the boundary: %02x", st.ps);
    }
    // 5. whole frames == nibble addresses from nibble 2
    {
        u8 rnd[8 * 6];
        u32 x = 12345;
        for (u32 i = 0; i < sizeof rnd; i++) {
            x = x * 1103515245u + 12345u;
            rnd[i] = (u8)(x >> 16);
        }
        for (u32 f = 0; f < 6; f++) rnd[8 * f] &= 0x7F;   // predictor 0..7
        AuDspState s1, s2;
        memset(&s1, 0, sizeof s1);
        for (int k = 0; k < 16; k++) s1.coef[k] = (s16)((k * 797) % 4096 - 2048);
        s2 = s1;
        s2.ps = rnd[0];
        s16 o1[84], o2[84];
        u32 n1 = au_dsp_decode_frames(rnd, sizeof rnd, 84, &s1, o1);
        u32 n2 = au_dsp_decode(rnd, sizeof rnd, 2, 16 * 6 - 1, &s2, o2, 84);
        CHECK(n1 == 84 && n2 == 84, "counts %u %u", n1, n2);
        CHECK(!memcmp(o1, o2, sizeof o1), "the two paths agree");
    }
    if (s_fail) {
        printf("audio_dsp: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("audio_dsp: ok\n");
    return 0;
}
