// app_uisfx — the high-level UI's sounds (uisfx.h):
//   1. the data file: defaults, a parse over them (comments, a `#` inside a quoted name, unknown sections and keys, a path in a file name
//      refused, gains clamped), and the shipped data/ui_sfx.toml reads as the defaults with the loop's cut stored in it;
//   2. the event order that decides a frame's one sound (a back press that is also a button press plays the back sound alone);
//   3. the loop's cut: a sound that ends in near silence and starts loud, looped whole, steps in loudness at the wrap; the cut with the seam
//      has no sample jump at the wrap and the gap option appends its silence;
//   4. the mixer: an event's file plays (nothing for a missing file or an off switch), the import loop starts, loops and fades out,
//      and the master volume scales the output.
// Local presentation only: nothing here is sim or wire.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "au_mix.h"
#include "uisfx.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

static void write_wav(const char *path, const s16 *x, u32 n, u32 rate)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    const u32 bytes = n * 2, br = rate * 2;
    const u16 one = 1, two = 2, bits = 16;
    const u32 sixteen = 16, riff = 36 + bytes;
    fwrite("RIFF", 1, 4, f), fwrite(&riff, 4, 1, f), fwrite("WAVEfmt ", 1, 8, f), fwrite(&sixteen, 4, 1, f);
    fwrite(&one, 2, 1, f), fwrite(&one, 2, 1, f), fwrite(&rate, 4, 1, f), fwrite(&br, 4, 1, f), fwrite(&two, 2, 1, f), fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f), fwrite(&bytes, 4, 1, f), fwrite(x, 2, n, f);
    fclose(f);
}

// A noisy sound like the shipped loop file: loud, its last 25 ms fading to nothing.
static s16 *noise(u32 n, u32 rate)
{
    s16 *x = malloc(n * sizeof *x);
    u32 s = 12345;
    for (u32 i = 0; i < n; i++) {
        s = s * 1664525u + 1013904223u;
        f32 v = ((f32)(s >> 16) / 32768.0F - 1.0F) * 6000.0F;
        const f32 left = (f32)(n - i) / (f32)rate;
        if (left < 0.025F) v *= left / 0.025F;
        x[i] = (s16)v;
    }
    return x;
}

static f32 rms(const s16 *x, u32 n)
{
    f64 s = 0;
    for (u32 i = 0; i < n; i++) s += (f64)x[i] * x[i];
    return (f32)sqrt(s / (f64)(n ? n : 1));
}

static f32 energy(const f32 *x, u32 frames)
{
    f64 s = 0;
    for (u32 i = 0; i < 2 * frames; i++) s += (f64)x[i] * x[i];
    return (f32)sqrt(s / (f64)(2 * frames));
}

int main(int argc, char **argv)
{
    // 1. the data file
    UiSfxConfig d, c;
    uisfx_config_default(&d);
    CHECK(!strcmp(d.ev[UISFX_CLICK].file, "UI_29.wav") && d.loop.file[0] == 0, "defaults name the files (no import loop)");
    c = d;
    uisfx_config_parse(&c,
        "# a comment\n[click]\nfile = \"my#click.wav\"   # trailing\ngain = 9\n[back]\nfile = \"../etc/x.wav\"\ngain = 0.5\n"
        "[bogus]\nfile = \"x.wav\"\n[import_loop]\nstart_ms = 20\nseam_ms = 12.5\nfade_out_ms = 100\nunknown = 3\n[play]\ngain = 0\n");
    CHECK(!strcmp(c.ev[UISFX_CLICK].file, "my#click.wav"), "a # inside quotes is not a comment: '%s'", c.ev[UISFX_CLICK].file);
    CHECK(c.ev[UISFX_CLICK].gain == 2.0F, "gains clamp to 2: %g", (double)c.ev[UISFX_CLICK].gain);
    CHECK(!strcmp(c.ev[UISFX_BACK].file, d.ev[UISFX_BACK].file) && c.ev[UISFX_BACK].gain == 0.5F, "a path in a file name is refused, its gain kept");
    CHECK(c.start_ms == 20.0F && c.seam_ms == 12.5F && c.fade_out_ms == 100.0F && c.end_ms == d.end_ms, "the loop's keys");
    CHECK(c.ev[UISFX_PLAY].gain == 0.0F, "a gain of 0 silences");
    if (argc > 1) {   // the shipped file
        FILE *f = fopen(argv[1], "rb");
        CHECK(f != NULL, "open %s", argv[1]);
        if (f) {
            static char text[16384];
            const size_t n = fread(text, 1, sizeof text - 1, f);
            text[n] = 0, fclose(f);
            UiSfxConfig s;
            memset(&s, 0, sizeof s);
            uisfx_config_parse(&s, text);
            for (s32 i = 1; i < UISFX_COUNT; i++)
                CHECK(!strcmp(s.ev[i].file, d.ev[i].file) && s.ev[i].gain == d.ev[i].gain, "shipped %s differs from the defaults", uisfx_event_name((UiSfxEvent)i));
            CHECK(!strcmp(s.loop.file, d.loop.file) && s.start_ms == d.start_ms && s.end_ms == d.end_ms && s.snap_ms == d.snap_ms &&
                  s.seam_ms == d.seam_ms && s.fade_in_ms == d.fade_in_ms && s.fade_out_ms == d.fade_out_ms, "shipped loop keys differ from the defaults");
        }
    }
    // 2. the order
    CHECK(UISFX_CLICK < UISFX_DAYNIGHT && UISFX_DAYNIGHT < UISFX_BACK && UISFX_BACK < UISFX_PLAY && UISFX_PLAY < UISFX_LEAVE && UISFX_LEAVE < UISFX_WARNING,
          "the event order");
    // 3. the loop's cut
    const u32 rate = 12000, n = 9400;
    s16 *x = noise(n, rate);
    UiSfxConfig w = { 0 };   // the whole file, hard
    s16 *y;
    u32 ny;
    CHECK(uisfx_build_loop(x, n, rate, &w, &y, &ny) && ny == n, "a whole-file loop");
    const f32 dip = rms(y + ny - 60, 60) / rms(y, 60);   // (the last 5 ms against the first 5 ms)
    CHECK(dip < 0.3F, "a whole file ends in near silence and starts loud: %g", (double)dip);
    free(y);
    w.start_ms = 160, w.end_ms = 700, w.snap_ms = 8, w.seam_ms = 80;
    CHECK(uisfx_build_loop(x, n, rate, &w, &y, &ny), "the cut loop");
    CHECK(ny > 4000 && ny < 6500, "its length is the span less the seam, snapped: %u", ny);
    const f32 jump = uisfx_seam_jump(y, ny);
    CHECK(jump < 1.5F, "the wrap's sample jump is within the sound's own steps: %g", (double)jump);
    const f32 lvl = rms(y + ny - 60, 60) / rms(y, 60);
    CHECK(lvl > 0.5F && lvl < 2.0F, "no loudness step at the wrap: %g", (double)lvl);
    free(y);
    w.gap_ms = 100;
    CHECK(uisfx_build_loop(x, n, rate, &w, &y, &ny), "the pulsing loop");
    CHECK(rms(y + ny - 1000, 1000) == 0.0F, "its gap is silent");
    free(y);
    UiSfxConfig bad = { 0 };
    bad.start_ms = 5000;
    CHECK(!uisfx_build_loop(x, n, rate, &bad, &y, &ny) && !y, "a span outside the file gives no loop");
    // 4. the mixer
    char dir[] = "/tmp/uisfx_test_XXXXXX";
    CHECK(mkdtemp(dir) != NULL, "temp dir");
    char path[300];
    snprintf(path, sizeof path, "%s/click.wav", dir), write_wav(path, x, 2400, rate);
    snprintf(path, sizeof path, "%s/loop.wav", dir), write_wav(path, x, n, rate);
    UiSfxConfig m;
    memset(&m, 0, sizeof m);
    snprintf(m.ev[UISFX_CLICK].file, UISFX_FILE, "click.wav"), m.ev[UISFX_CLICK].gain = 0.5F;
    snprintf(m.ev[UISFX_BACK].file, UISFX_FILE, "missing.wav"), m.ev[UISFX_BACK].gain = 0.5F;
    snprintf(m.loop.file, UISFX_FILE, "loop.wav"), m.loop.gain = 0.5F;
    m.start_ms = 160, m.end_ms = 700, m.snap_ms = 8, m.seam_ms = 80, m.fade_in_ms = 20, m.fade_out_ms = 100;
    CHECK(uisfx_create(dir) == NULL, "a data dir with no media: no sounds, no error");
    UiSfx *u = uisfx_create_cfg(dir, &m);
    CHECK(u != NULL, "created");
    CHECK(uisfx_has(u, UISFX_CLICK) && !uisfx_has(u, UISFX_BACK) && !uisfx_has(u, UISFX_PLAY), "a missing file is no sound");
    static f32 out[2 * 48000];
    uisfx_set(u, true, 1.0F, 1.0F);
    memset(out, 0, sizeof out);
    uisfx_render_add(u, out, 4800);
    CHECK(energy(out, 4800) == 0.0F, "silent until an event");
    uisfx_play(u, UISFX_CLICK), uisfx_play(u, UISFX_BACK);
    memset(out, 0, sizeof out);
    uisfx_render_add(u, out, 4800);
    const f32 e1 = energy(out, 4800);
    CHECK(e1 > 0.01F, "the click plays: %g", (double)e1);
    memset(out, 0, sizeof out);
    uisfx_render_add(u, out, 48000);   // (the first click played out)
    uisfx_set(u, true, 0.5F, 1.0F);
    uisfx_play(u, UISFX_CLICK);
    memset(out, 0, sizeof out);
    uisfx_render_add(u, out, 4800);
    CHECK(fabsf(energy(out, 4800) / e1 - 0.5F) < 0.05F, "the master volume scales it: %g", (double)(energy(out, 4800) / e1));
    memset(out, 0, sizeof out);
    uisfx_render_add(u, out, 48000);
    uisfx_set(u, false, 1.0F, 1.0F);
    uisfx_play(u, UISFX_CLICK);
    memset(out, 0, sizeof out);
    uisfx_render_add(u, out, 4800);
    CHECK(energy(out, 4800) == 0.0F, "off: silent");
    uisfx_set(u, true, 1.0F, 1.0F);
    uisfx_loop(u, true);
    CHECK(uisfx_loop_playing(u), "the loop starts");
    memset(out, 0, sizeof out);
    uisfx_render_add(u, out, 48000);   // (a second: longer than the loop, which wraps)
    CHECK(energy(out, 48000) > 0.01F && uisfx_loop_playing(u), "it plays across its wrap");
    CHECK(energy(out + 2 * 24000, 24000) > 0.01F, "and does not run out");
    uisfx_loop(u, false);
    memset(out, 0, sizeof out);
    uisfx_render_add(u, out, 48000);
    CHECK(!uisfx_loop_playing(u), "the loop is off");
    CHECK(energy(out, 480) > 0.005F && energy(out + 2 * 24000, 24000) == 0.0F, "it faded out in the 100 ms, not cut at once nor left running");
    uisfx_destroy(u);
    free(x);
    snprintf(path, sizeof path, "rm -rf %s", dir);
    if (system(path)) {}
    if (s_fail) return 1;
    printf("app_uisfx ok\n");
    return 0;
}
