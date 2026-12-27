// audio_n64seq — the N64 sequence player (engine/audio/n64seq.c) on a hand-built bank and sequence: no game data needed.
//
// The bank: one instrument, one sound over a looped 128-sample VADPCM square wave (8 samples up, 8 down per period: 2 kHz at pitch 1,
// middle C = key 60), release 10 ms. The sequence: tempo 120, a program change, a middle C for a quarter note (0.5 s), then the end.
//
// Checks: the bank and sequence parse; the note sounds at the right pitch (zero crossings), starts and ends on time, the sequence ends
// and the player says so; the render is deterministic; a note an octave up is an octave up; a pan controller moves it; the tail is
// silent; bad bytes (every prefix, a few thousand mutations) never crash or hang a parse or a render.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n64seq.h"

static int s_fail;
#define EXPECT_HASH 0xd12e9916u
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

static void be32(u8 *p, u32 v) { p[0] = (u8)(v >> 24), p[1] = (u8)(v >> 16), p[2] = (u8)(v >> 8), p[3] = (u8)v; }
static void be16(u8 *p, u32 v) { p[0] = (u8)(v >> 8), p[1] = (u8)v; }

static u8 s_ctl[0xE0], s_tbl[72];

static void build_bank(void)
{
    memset(s_ctl, 0, sizeof s_ctl);
    be16(s_ctl, 0x4231), be16(s_ctl + 2, 1), be32(s_ctl + 4, 0x10);
    u8 *bank = s_ctl + 0x10;
    be16(bank, 1), be32(bank + 4, 32000), be32(bank + 8, 0), be32(bank + 12, 0x20);
    u8 *inst = s_ctl + 0x20;
    inst[0] = 127, inst[1] = 64, inst[2] = 10;
    be16(inst + 12, 200), be16(inst + 14, 1), be32(inst + 16, 0x40);   // (its soundArray: one pointer, at 0x30, to the sound)
    u8 *snd = s_ctl + 0x40;
    be32(snd, 0x50), be32(snd + 4, 0x60), be32(snd + 8, 0x68);
    snd[12] = 64, snd[13] = 127;
    u8 *env = s_ctl + 0x50;
    be32(env, 0), be32(env + 4, 0), be32(env + 8, 10000);
    env[12] = 127, env[13] = 127;
    u8 *km = s_ctl + 0x60;
    km[0] = 0, km[1] = 127, km[2] = 0, km[3] = 127, km[4] = 60, km[5] = 0;
    u8 *wt = s_ctl + 0x68;
    be32(wt, 0), be32(wt + 4, 72);
    wt[8] = 0;
    be32(wt + 12, 0x80), be32(wt + 16, 0xB0);
    u8 *lp = s_ctl + 0x80;
    be32(lp, 0), be32(lp + 4, 128), be32(lp + 8, 0xFFFFFFFFu);
    u8 *bk = s_ctl + 0xB0;
    be32(bk, 2), be32(bk + 4, 1);   // order 2, one predictor, a zero book
    for (u32 f = 0; f < 8; f++) {
        u8 *fr = s_tbl + 9 * f;
        fr[0] = 0xC0;   // scale 12, predictor 0
        for (u32 b = 0; b < 4; b++) fr[1 + b] = 0x77, fr[5 + b] = 0x88;
    }
}

// the sequence: `key` for a quarter note, with an optional pan controller before it
static u32 build_seq(u8 *out, u8 key, int pan)
{
    memset(out, 0, 0x44);
    be32(out + 0x40, 480);
    be32(out, 0x44);   // track 0
    u8 *p = out + 0x44;
    *p++ = 0x00;                                       // the first delta
    *p++ = 0xFF, *p++ = 0x51, *p++ = 0x07, *p++ = 0xA1, *p++ = 0x20;   // tempo 500000 (the status's three data bytes after the type)
    *p++ = 0x00;
    *p++ = 0xC0, *p++ = 0x00;                          // program change 0
    *p++ = 0x00;
    if (pan >= 0) *p++ = 0xB0, *p++ = 10, *p++ = (u8)pan, *p++ = 0x00;
    *p++ = 0x90, *p++ = key, *p++ = 0x7F, *p++ = 0x83, *p++ = 0x60;   // note on, velocity 127, 480 ticks long
    *p++ = 0x83, *p++ = 0x60;                          // 480 ticks to the next event
    *p++ = 0xFF, *p++ = 0x2F;                          // end of track
    *p++ = 0x00;
    return (u32)(p - out);
}

static u32 render_all(N64Seq *s, s16 *out, u32 max)
{
    u32 got = 0;
    while (got < max) {
        u32 n = n64seq_render(s, out + 2 * got, max - got > 1000 ? 1000 : max - got);
        if (!n) break;
        got += n;
    }
    return got;
}

static u32 crossings(const s16 *p, u32 from, u32 to)
{
    u32 n = 0;
    for (u32 i = from + 1; i < to; i++) n += (p[2 * i] >= 0) != (p[2 * (i - 1)] >= 0);
    return n;
}

static f64 energy(const s16 *p, u32 from, u32 to, int ch)
{
    f64 e = 0;
    for (u32 i = from; i < to; i++) e += (f64)p[2 * i + ch] * p[2 * i + ch];
    return e;
}

static u32 fnv(const s16 *p, u32 n)
{
    u32 h = 2166136261u;
    for (u32 i = 0; i < n; i++) h = (h ^ (u16)p[i]) * 16777619u;
    return h;
}

int main(void)
{
    build_bank();
    N64Bank *bank = n64bank_new(s_ctl, sizeof s_ctl, s_tbl, sizeof s_tbl);
    CHECK(bank != NULL, "the hand-built bank parses");
    if (!bank) return 1;
    N64BankInfo bi = n64bank_info(bank);
    CHECK(bi.rate == 32000 && bi.ninst == 1 && bi.ninst_used == 1 && bi.nsounds == 1 && bi.nwaves == 1 && bi.nloops == 1 && !bi.percussion,
          "bank info: %u slots, %u sounds, %u waves, %u loops", bi.ninst, bi.nsounds, bi.nwaves, bi.nloops);

    static u8 seq[0x80];
    u32 len = build_seq(seq, 60, -1);
    N64SeqConfig cfg = { 0, 0, 0, false, 0.0F, 0.0F };
    static s16 buf[N64SEQ_RATE * 2 * 2], buf2[N64SEQ_RATE * 2 * 2];
    N64Seq *s = n64seq_new(bank, seq, len, &cfg);
    CHECK(s != NULL, "the sequence parses");
    u32 got = render_all(s, buf, N64SEQ_RATE * 2);
    CHECK(n64seq_stopped(s), "the sequence has ended");
    CHECK(got > N64SEQ_RATE / 2 && got < N64SEQ_RATE * 3 / 4, "it lasts the note plus its release: %u frames (0.5 s = %u)", got, N64SEQ_RATE / 2);
    // the first 0.4 s: a 2 kHz square wave, 4000 crossings a second
    u32 c = crossings(buf, 3200, 3200 + N64SEQ_RATE / 4);
    CHECK(c >= 960 && c <= 1040, "middle C at the wave's own pitch: %u crossings in 0.25 s (about 1000)", c);
    f64 e_note = energy(buf, 1600, 9600, 0) + energy(buf, 1600, 9600, 1), e_tail = energy(buf, got - 32, got, 0);
    CHECK(e_note > 1e9, "the note sounds (energy %.3g)", e_note);
    CHECK(e_tail < e_note * 1e-6, "silent at the end (%.3g)", e_tail);
    f64 pk = 0;
    for (u32 i = 0; i < got * 2; i++) pk = fmax(pk, fabs((f64)buf[i]));
    CHECK(pk > 3000 && pk < 32767, "audible, not clipping: peak %.0f", pk);
    CHECK(render_all(s, buf2, 100) == 0, "rendering after the end gives nothing");
    n64seq_free(s);

    // deterministic
    N64Seq *s2 = n64seq_new(bank, seq, len, &cfg);
    u32 got2 = render_all(s2, buf2, N64SEQ_RATE * 2);
    CHECK(got2 == got && !memcmp(buf, buf2, (size_t)got * 4), "the same bytes give the same samples (hash %08x)", fnv(buf, got * 2));
    printf("  hand-built note: %u frames, hash %08x\n", got, fnv(buf, got * 2));
    CHECK(fnv(buf, got * 2) == EXPECT_HASH, "the render's hash is the pinned one (%08x, pinned %08x): a changed synth changes it; re-pin after checking it against the emulator (tools/music/ssb64_music_check.sh)", fnv(buf, got * 2), EXPECT_HASH);
    n64seq_free(s2);

    // an octave up is twice the crossings
    u32 len_hi = build_seq(seq, 72, -1);
    N64Seq *s3 = n64seq_new(bank, seq, len_hi, &cfg);
    render_all(s3, buf2, N64SEQ_RATE);
    u32 c_hi = crossings(buf2, 3200, 3200 + N64SEQ_RATE / 4);
    CHECK(c_hi >= 1900 && c_hi <= 2100, "an octave up doubles the crossings: %u", c_hi);
    n64seq_free(s3);

    // pan: hard left and hard right
    f64 el[2] = { 0, 0 }, er[2] = { 0, 0 };
    for (int k = 0; k < 2; k++) {
        u32 l = build_seq(seq, 60, k ? 127 : 0);   // (the instrument's pan 64 adds nothing: the controller sets the channel's)
        N64Seq *sp = n64seq_new(bank, seq, l, &cfg);
        render_all(sp, buf2, N64SEQ_RATE);
        el[k] = energy(buf2, 1600, 9600, 0), er[k] = energy(buf2, 1600, 9600, 1);
        n64seq_free(sp);
    }
    CHECK(el[0] > 4.0 * er[0] && er[1] > 4.0 * el[1], "pan 0 is left (%.3g vs %.3g), pan 127 right (%.3g vs %.3g)", el[0], er[0], el[1], er[1]);

    // a volume change from the player
    N64Seq *sv = n64seq_new(bank, seq, build_seq(seq, 60, -1), &cfg);
    render_all(sv, buf, 3200);
    n64seq_set_volume(sv, 0x1000);
    render_all(sv, buf + 3200 * 2, 6400);
    f64 e0 = energy(buf, 800, 3200, 0), e1 = energy(buf, 3200 + 3200, 3200 + 6400, 0);
    CHECK(e1 < e0 * 0.2, "set_volume lowers a live note (%.3g -> %.3g)", e0, e1);
    n64seq_free(sv);

    // bad bytes: every prefix of the sequence, and mutations of it and of the bank, never crash or hang
    build_seq(seq, 60, -1);
    for (u32 n = 0; n <= len; n++) {
        N64Seq *sb = n64seq_new(bank, seq, n, &cfg);
        if (sb) {
            render_all(sb, buf2, N64SEQ_RATE);
            n64seq_free(sb);
        }
    }
    u32 rng = 12345;
    for (u32 it = 0; it < 3000; it++) {
        u8 m[sizeof seq];
        memcpy(m, seq, len);
        for (u32 k = 0; k < 1 + it % 4; k++) {
            rng = rng * 1664525u + 1013904223u;
            m[0x44 + (rng >> 8) % (len - 0x44)] = (u8)(rng >> 3);
        }
        N64Seq *sb = n64seq_new(bank, m, len, &cfg);
        if (sb) {
            render_all(sb, buf2, N64SEQ_RATE / 2);
            n64seq_free(sb);
        }
    }
    for (u32 it = 0; it < 3000; it++) {
        u8 c2[sizeof s_ctl], t2[sizeof s_tbl];
        memcpy(c2, s_ctl, sizeof c2), memcpy(t2, s_tbl, sizeof t2);
        for (u32 k = 0; k < 1 + it % 6; k++) {
            rng = rng * 1664525u + 1013904223u;
            c2[(rng >> 8) % sizeof c2] = (u8)(rng >> 3);
        }
        N64Bank *bb = n64bank_new(c2, sizeof c2, t2, sizeof t2);
        if (bb) {
            N64Seq *sb = n64seq_new(bb, seq, len, &cfg);
            if (sb) {
                render_all(sb, buf2, N64SEQ_RATE / 2);
                n64seq_free(sb);
            }
            n64bank_free(bb);
        }
    }
    for (u32 n = 0; n <= sizeof s_ctl; n += 7) {
        N64Bank *bb = n64bank_new(s_ctl, n, s_tbl, sizeof s_tbl);
        n64bank_free(bb);
    }
    CHECK(n64sbk_count(seq, 4) == 0 && n64sbk_count(NULL, 0) == 0, "not an sbk");
    n64bank_free(bank);
    printf(s_fail ? "FAILED (%d)\n" : "ok\n", s_fail);
    return s_fail ? 1 : 0;
}
