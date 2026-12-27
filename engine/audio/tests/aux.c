// audio_aux — the mixer's aux buses (au_aux.h, au_mix.h "Effects"), no game data:
//   1. each effect's impulse response: where it starts, its echoes' gains, its decay time (a Schroeder
//      backward-integrated RT60 against the parameter) and that au_aux_tail covers it;
//   2. a mixer with buses but no voice sending to them renders bit-identical to one without (other games'
//      sounds don't change), as does aux_bypass with sends;
//   3. a send adds the bus's wet return on top of the unchanged dry path; an insert (dry off) is the chain's
//      output alone; the master applies to the return; the bus idles silent after its tail;
//   4. acquiring the same chain shares the bus, a release of the last user frees it and a voice still sending
//      plays dry; a bad chain is refused; no bus ever makes a non-finite sample.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "au_aux.h"
#include "au_mix.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

#define IR_FRAMES (AU_RATE * 8)
static f32 s_ir[IR_FRAMES * 2];

// The impulse response of `d` (a unit impulse on both channels at frame 0), into s_ir.
static AuAux *impulse(const AuAuxDesc *d)
{
    AuAux *a = au_aux_create(d);
    memset(s_ir, 0, sizeof s_ir);
    s_ir[0] = s_ir[1] = 1.0F;
    for (u32 at = 0; a && at < IR_FRAMES; at += 4096) au_aux_process(a, s_ir + 2 * at, IR_FRAMES - at < 4096 ? IR_FRAMES - at : 4096);
    return a;
}

static u32 first_nonzero(u32 from)
{
    for (u32 i = from; i < IR_FRAMES; i++)
        if (s_ir[2 * i] != 0.0F || s_ir[2 * i + 1] != 0.0F) return i;
    return IR_FRAMES;
}

// RT60 from the energy decay curve (Schroeder integration), fitted between -5 and -35 dB, in seconds.
static f32 rt60(u32 from)
{
    static f64 edc[IR_FRAMES];
    f64 sum = 0.0;
    for (u32 i = IR_FRAMES; i-- > from;) {
        sum += (f64)s_ir[2 * i] * s_ir[2 * i] + (f64)s_ir[2 * i + 1] * s_ir[2 * i + 1];
        edc[i] = sum;
    }
    if (sum <= 0.0) return 0.0F;
    s32 t5 = -1, t35 = -1;
    for (u32 i = from; i < IR_FRAMES; i++) {
        f64 db = 10.0 * log10(edc[i] / edc[from] + 1e-30);
        if (t5 < 0 && db <= -5.0) t5 = (s32)i;
        if (t35 < 0 && db <= -35.0) t35 = (s32)i;
    }
    if (t5 < 0 || t35 < 0) return 0.0F;
    return (f32)(t35 - t5) / (f32)AU_RATE * 2.0F;   // 30 dB of decay, x 2
}

static f32 peak_after(u32 from)
{
    f32 p = 0.0F;
    for (u32 i = 2 * from; i < 2 * IR_FRAMES; i++) p = fabsf(s_ir[i]) > p ? fabsf(s_ir[i]) : p;
    return p;
}

static void test_impulses(void)
{
    // Brawl's Final Destination reverb (STPM: 12 ms, 0.78 s, coloration 0.3, damping 0.2, balance 0.3)
    AuAuxDesc fd = { { { AU_AUX_AX_REVERB, { 0.012F, 0.78F, 0.3F, 0.2F, 0.1F, 0.3F } } }, 1.0F };
    AuAux *a = impulse(&fd);
    CHECK(a != NULL, "AX reverb");
    u32 first = first_nonzero(0);
    // the combs' shortest line (1789 at 32 kHz = 2684 here) after the 12 ms pre-delay (576)
    CHECK(first == 576 + 2684, "AX reverb starts at the pre-delay + the first comb: %u", first);
    f32 t = rt60(first);
    CHECK(t > 0.78F * 0.75F && t < 0.78F * 1.35F, "AX reverb RT60 %.3f s for 0.78", (double)t);
    u32 tail = au_aux_tail(a);
    CHECK(tail > (u32)(0.78F * AU_RATE) && tail < 4u * AU_RATE, "tail %u", tail);
    CHECK(tail < IR_FRAMES && peak_after(tail) < 1e-5F * 0.3F, "below -100 dB after the tail: %g", (double)peak_after(tail));
    printf("AX reverb (Final Destination): first %u frames, RT60 %.3f s, tail %.2f s\n", first, (double)t, (double)tail / AU_RATE);
    au_aux_destroy(a);

    // Brawl's AUX B (sndSystem: 1.5 s, coloration 0.6, damping 0.4, no pre-delay, out 1)
    AuAuxDesc b = { { { AU_AUX_AX_REVERB, { 0.0F, 1.5F, 0.6F, 0.4F, 0.1F, 1.0F } } }, 1.0F };
    a = impulse(&b);
    first = first_nonzero(0);
    CHECK(first == 2684, "AUX B reverb starts at the first comb: %u", first);
    t = rt60(first);
    CHECK(t > 1.5F * 0.75F && t < 1.5F * 1.35F, "AUX B RT60 %.3f s for 1.5", (double)t);
    printf("AX reverb (AUX B): RT60 %.3f s, tail %.2f s\n", (double)t, (double)au_aux_tail(a) / AU_RATE);
    au_aux_destroy(a);

    // Brawl's AUX C delay: 200 ms, feedback 0.3 (38/128), out 1
    AuAuxDesc c = { { { AU_AUX_AX_DELAY, { 200.0F, 0.3F, 1.0F } } }, 1.0F };
    a = impulse(&c);
    u32 d = AU_RATE / 5;
    CHECK(first_nonzero(0) == d, "delay: first echo at %u", first_nonzero(0));
    CHECK(fabsf(s_ir[2 * d] - 1.0F) < 1e-6F, "delay: echo 1 at the output gain: %g", (double)s_ir[2 * d]);
    CHECK(fabsf(s_ir[2 * 2 * d] - 38.0F / 128.0F) < 1e-6F, "delay: echo 2 x 38/128: %g", (double)s_ir[4 * d]);
    CHECK(fabsf(s_ir[2 * 3 * d] - powf(38.0F / 128.0F, 2.0F)) < 1e-6F, "delay: echo 3: %g", (double)s_ir[6 * d]);
    CHECK(first_nonzero(d + 1) == 2 * d, "delay: nothing between the echoes");
    au_aux_destroy(a);

    // bad chains
    AuAuxDesc bad = { { { AU_AUX_AX_REVERB, { NAN, 1.0F, 0.5F, 0.5F, 0.1F, 1.0F } } }, 1.0F };
    CHECK(au_aux_create(&bad) == NULL, "a NaN parameter is refused");
    AuAuxDesc none = { { { AU_AUX_NONE, { 0 } } }, 1.0F };
    CHECK(au_aux_create(&none) == NULL, "an empty chain is refused");
}

// --- the mixer ----------------------------------------------------------------------------------------

#define N (AU_RATE * 4)
static s16 s_tone[AU_RATE / 2];
static f32 s_a[N * 2], s_b[N * 2];

static void render(AuMixer *m, f32 *out, u32 frames)
{
    for (u32 at = 0; at < frames; at += 1000) au_mix_render(m, out + 2 * at, frames - at < 1000 ? frames - at : 1000);
}

static void mixer_init(AuMixer *m)
{
    au_mix_init(m);
    f32 tmp[2 * 2048];
    au_mix_render(m, tmp, 2048);   // (past the start-up fade)
}

static u32 voice(AuMixer *m, f32 pan)
{
    AuPcm *pcm = malloc(sizeof *pcm);   // (kept for the voice's life: leaked by the test)
    *pcm = (AuPcm){ s_tone, AU_RATE / 2, AU_RATE, 1, 0, 0 };
    AuVoiceDesc d = { pcm, 0.5F, pan, 1.0F, AU_BUS_VOICE, 3, -1, 0.0F, 0, 0, 0 };
    return au_voice_start(m, &d);
}

static f32 max_abs_diff(const f32 *a, const f32 *b, u32 n)
{
    f32 d = 0.0F;
    for (u32 i = 0; i < n; i++) d = fabsf(a[i] - b[i]) > d ? fabsf(a[i] - b[i]) : d;
    return d;
}

static void test_mixer(void)
{
    for (u32 i = 0; i < AU_RATE / 2; i++) s_tone[i] = (s16)(8000.0 * sin(2.0 * 3.14159265358979 * 440.0 * i / AU_RATE) * (1.0 - (f64)i / (AU_RATE / 2)));
    static AuMixer m1, m2;
    AuAuxDesc rv = { { { AU_AUX_AX_REVERB, { 0.0F, 1.5F, 0.6F, 0.4F, 0.1F, 1.0F } } }, 1.0F };

    // 2. buses but no sends, and bypass: bit-identical to no buses
    mixer_init(&m1);
    mixer_init(&m2);
    u8 b = au_aux_acquire(&m2, &rv);
    CHECK(b >= 1, "acquire");
    voice(&m1, 0.3F);
    voice(&m2, 0.3F);
    render(&m1, s_a, N);
    render(&m2, s_b, N);
    CHECK(!memcmp(s_a, s_b, sizeof(f32) * 2 * N), "a bus nothing sends to changes nothing (max diff %g)", (double)max_abs_diff(s_a, s_b, 2 * N));
    mixer_init(&m1);
    voice(&m1, 0.3F);
    render(&m1, s_a, N);
    m2.aux_bypass = true;
    u32 h = voice(&m2, 0.3F);
    au_voice_send(&m2, h, 0, b, 1.0F);
    render(&m2, s_b, N);
    CHECK(!memcmp(s_a, s_b, sizeof(f32) * 2 * N), "aux_bypass: dry only (max diff %g)", (double)max_abs_diff(s_a, s_b, 2 * N));
    m2.aux_bypass = false;
    au_aux_release(&m2, b);
    CHECK(m2.aux[0] == NULL, "the last release frees the bus");

    // 3. a send: dry unchanged + the bus's return; the return is the chain's output of the send
    mixer_init(&m1);
    mixer_init(&m2);
    voice(&m1, 0.5F);
    b = au_aux_acquire(&m2, &rv);
    h = voice(&m2, 0.5F);
    au_voice_send(&m2, h, 0, b, 0.5F);
    render(&m1, s_a, N);
    render(&m2, s_b, N);
    // the wet = b - a; the same as the chain run on the dry signal x 0.5 by itself
    AuAux *ref = au_aux_create(&rv);
    static f32 s_w[N * 2];
    for (u32 i = 0; i < 2 * N; i++) s_w[i] = s_a[i] * 0.5F;
    for (u32 at = 0; at < N; at += 512) au_aux_process(ref, s_w + 2 * at, N - at < 512 ? N - at : 512);
    au_aux_destroy(ref);
    f32 err = 0.0F, wet = 0.0F;
    for (u32 i = 0; i < 2 * N; i++) {
        err = fabsf((s_b[i] - s_a[i]) - s_w[i]) > err ? fabsf((s_b[i] - s_a[i]) - s_w[i]) : err;
        wet = fabsf(s_w[i]) > wet ? fabsf(s_w[i]) : wet;
    }
    CHECK(wet > 1e-3F && err < 1e-5F, "send: output = dry + chain(dry x send): wet peak %g, error %g", (double)wet, (double)err);
    // the tail rings past the voice's end (0.5 s) and is gone after the chain's tail
    f32 late = 0.0F;
    for (u32 i = 2 * (AU_RATE * 6 / 10); i < 2 * (AU_RATE * 11 / 10); i++) late = fabsf(s_b[i]) > late ? fabsf(s_b[i]) : late;
    CHECK(late > 1e-4F, "the reverb rings after the voice: %g", (double)late);
    u32 tail = m2.aux[b - 1]->tail;
    static f32 s_t[2 * AU_RATE];
    for (u32 k = 0; k < (tail / AU_RATE) + 2; k++) render(&m2, s_t, AU_RATE);
    CHECK(m2.aux[b - 1]->idle > tail, "the bus idles after its tail");
    bool zero = true;
    for (u32 i = 0; i < 2 * AU_RATE; i++) zero = zero && s_t[i] == 0.0F;
    CHECK(zero, "silent after the tail");

    // the master: 0 silences the return too
    mixer_init(&m1);
    b = au_aux_acquire(&m1, &rv);
    h = voice(&m1, 0.5F);
    au_voice_send(&m1, h, 0, b, 1.0F);
    m1.master = 0.0F;
    render(&m1, s_a, N);
    zero = true;
    for (u32 i = 0; i < 2 * N; i++) zero = zero && s_a[i] == 0.0F;
    CHECK(zero, "master 0: the return is silent too");
    au_aux_release(&m1, b);

    // an insert (dry off): only the chain's output; a delay with out 0 gives silence
    AuAuxDesc unity = { { { AU_AUX_AX_DELAY, { 100.0F, 0.5F, 0.0F } } }, 1.0F };
    mixer_init(&m1);
    mixer_init(&m2);
    voice(&m1, 0.5F);
    b = au_aux_acquire(&m2, &unity);
    h = voice(&m2, 0.5F);
    au_voice_send(&m2, h, 0, b, 1.0F);
    au_voice_dry_off(&m2, h, true);
    render(&m1, s_a, N);
    render(&m2, s_b, N);
    bool silent = true;
    for (u32 i = 0; i < 2 * N; i++) silent = silent && s_b[i] == 0.0F;
    CHECK(silent, "an insert whose chain outputs nothing is silent");

    // 4. sharing, release with a voice still sending (it plays dry), a bad chain
    u8 b2 = au_aux_acquire(&m2, &unity);
    CHECK(b2 == b && m2.aux[b - 1]->refs == 2, "the same chain shares its bus");
    au_aux_release(&m2, b2);
    CHECK(m2.aux[b - 1] != NULL, "still held");
    mixer_init(&m1);
    voice(&m1, 0.5F);
    render(&m1, s_a, 1000);
    mixer_init(&m2);
    b = au_aux_acquire(&m2, &unity);
    h = voice(&m2, 0.5F);
    au_voice_send(&m2, h, 0, b, 1.0F);
    au_voice_dry_off(&m2, h, true);
    au_aux_release(&m2, b);
    render(&m2, s_b, 1000);
    CHECK(max_abs_diff(s_a, s_b, 2000) < 1e-6F, "released under a voice: it plays dry");
    AuAuxDesc bad = { { { AU_AUX_AX_DELAY, { INFINITY, 0.5F, 0.5F } } }, 1.0F };
    CHECK(au_aux_acquire(&m2, &bad) == 0, "a bad chain gets no bus");
    au_voice_send(&m2, h, 1, 5, NAN);
    CHECK(m2.faults > 0, "a non-finite send is counted");
    // every bus at once, loud: finite and under the ceiling
    mixer_init(&m1);
    AuAuxDesc all[4] = { rv, { { { AU_AUX_AX_DELAY, { 200.0F, 0.99F, 1.0F } } }, 1.0F },
                         { { { AU_AUX_AX_DELAY, { 10.0F, 0.99F, 1.0F } } }, 2.0F },
                         { { { AU_AUX_AX_DELAY, { 20.0F, 0.99F, 1.0F } } }, 4.0F } };
    u8 bb[4];
    for (u32 k = 0; k < 4; k++) bb[k] = au_aux_acquire(&m1, &all[k]);
    for (u32 v = 0; v < 8; v++) {
        h = voice(&m1, 0.5F);
        for (u32 k = 0; k < 3; k++) au_voice_send(&m1, h, k, bb[(v + k) % 4], 1.0F);
    }
    render(&m1, s_a, N);
    bool ok = true;
    for (u32 i = 0; i < 2 * N; i++) ok = ok && isfinite(s_a[i]) && fabsf(s_a[i]) <= AU_OUT_CEILING;
    CHECK(ok, "every bus loud: finite, within the ceiling");
    for (u32 k = 0; k < 4; k++) au_aux_release(&m1, bb[k]);
}

// The cost: each chain over 10 s of audio, as a share of real time (printed, not checked).
static void bench(void)
{
    const AuAuxDesc d[4] = {
        { { { AU_AUX_AX_REVERB, { 0.012F, 0.78F, 0.3F, 0.2F, 0.1F, 0.3F } } }, 1.0F },
        { { { AU_AUX_AX_DELAY, { 200.0F, 0.3F, 1.0F } } }, 1.0F },
        { { { AU_AUX_AX_DELAY, { 110.98F, 0.55F, 1.0F } }, { AU_AUX_AX_DELAY, { 55.0F, 0.4F, 0.6F } } }, 1.7F },
        { { { AU_AUX_AX_REVERB, { 0.012F, 0.78F, 0.3F, 0.2F, 0.1F, 0.3F } }, { AU_AUX_AX_DELAY, { 200.0F, 0.3F, 1.0F } } }, 1.0F },
    };
    const char *name[4] = { "AX reverb", "AX delay", "delay + delay", "reverb + delay" };
    for (int k = 0; k < 4; k++) {
        AuAux *a = au_aux_create(&d[k]);
        static f32 buf[2 * AU_AUX_CHUNK];
        for (u32 i = 0; i < 2 * AU_AUX_CHUNK; i++) buf[i] = (f32)((i * 7919u) % 1000u) / 1000.0F - 0.5F;
        clock_t t0 = clock();
        for (u32 at = 0; at < AU_RATE * 10; at += AU_AUX_CHUNK) au_aux_process(a, buf, AU_AUX_CHUNK);
        f64 s = (f64)(clock() - t0) / CLOCKS_PER_SEC;
        printf("cost: %-16s %.3f ms per second of audio (%.3f%% of one core)\n", name[k], s * 100.0, s * 10.0);
        au_aux_destroy(a);
    }
}

int main(void)
{
    bench();
    test_impulses();
    test_mixer();
    if (s_fail) {
        printf("audio_aux: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("audio_aux: ok\n");
    return 0;
}
