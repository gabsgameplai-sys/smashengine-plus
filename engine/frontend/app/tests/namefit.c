// namefit.c — a HUD name's fit into its box (uidl.h ui_text_fit, used by hudgame_ult.c and hudgame_brawl.c for the names
// they set in the shell's body face): measured with the shipped faces' own metrics (data/fonts, as css/text.c's tx_measure
// measures), every name stays inside Ultimate's name pane (174 layout pixels wide, capitals 15 tall), short names keep their
// size, a long one is squeezed with its height kept, and only past the squeeze limit does the height give.
// No GL, no game data.
//
//   app_namefit DATA_FONTS_DIR
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#include "uidl.h"

static int s_fail;
#define CHECK(c, ...)                                                                                                        \
    do {                                                                                                                     \
        if (!(c)) {                                                                                                          \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                                      \
            printf(__VA_ARGS__);                                                                                             \
            printf("\n");                                                                                                    \
            s_fail++;                                                                                                        \
        }                                                                                                                    \
    } while (0)

typedef struct Face { stbtt_fontinfo fi; unsigned char *data; f32 em; f32 cap; } Face;

static bool face_load(Face *f, const char *dir, const char *file)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", dir, file);
    FILE *fp = fopen(path, "rb");
    if (!fp) return false;
    fseek(fp, 0, SEEK_END);
    const long n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    f->data = malloc((size_t)n);
    const bool ok = f->data && fread(f->data, 1, (size_t)n, fp) == (size_t)n && stbtt_InitFont(&f->fi, f->data, 0);
    fclose(fp);
    if (!ok) return false;
    int x0, y0, x1, y1;
    f->em = stbtt_ScaleForMappingEmToPixels(&f->fi, 1.0F);
    f->cap = stbtt_GetCodepointBox(&f->fi, 'H', &x0, &y0, &x1, &y1) ? (f32)y1 * f->em : 0.7F;
    return true;
}

// The line at cap height h: its advance width (tx_measure's) and its ink's extent from the pen's start (*ink0 .. *ink1).
static f32 measure(const Face *f, const char *s, f32 h, f32 *ink0, f32 *ink1)
{
    const f32 k = f->em * h / f->cap;
    f32 pen = 0.0F;
    *ink0 = 0.0F, *ink1 = 0.0F;
    for (const char *p = s; *p; p++) {
        int adv, lsb, x0, y0, x1, y1;
        stbtt_GetCodepointHMetrics(&f->fi, (u8)*p, &adv, &lsb);
        if (stbtt_GetCodepointBox(&f->fi, (u8)*p, &x0, &y0, &x1, &y1)) {
            if (pen + (f32)x0 * k < *ink0) *ink0 = pen + (f32)x0 * k;
            if (pen + (f32)x1 * k > *ink1) *ink1 = pen + (f32)x1 * k;
        }
        pen += (f32)adv * k;
    }
    return pen;
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "data/fonts";
    // the box: Ultimate's name pane set_txt_00 (174 x 24 layout pixels), the capitals 15 (hudgame_ult.c kNameCap), the
    // squeeze limit 0.6 (kNameMinSqueeze)
    const f32 box = 174.0F, cap = 15.0F, min_sx = 0.6F;

    // the rule alone
    f32 sx, h;
    ui_text_fit(100.0F, cap, box, min_sx, &sx, &h);
    CHECK(sx == 1.0F && h == cap, "a short line keeps its size (sx %g h %g)", (double)sx, (double)h);
    ui_text_fit(200.0F, cap, box, min_sx, &sx, &h);
    CHECK(fabsf(sx - 0.87F) < 1e-4F && h == cap, "a long line is squeezed, its height kept (sx %g h %g)", (double)sx, (double)h);
    ui_text_fit(400.0F, cap, box, min_sx, &sx, &h);
    CHECK(sx == min_sx && h < cap && fabsf(400.0F * sx * h / cap - box) < 1e-3F, "past the limit both shrink, filling the box (sx %g h %g)",
          (double)sx, (double)h);
    ui_text_fit(0.0F, cap, box, min_sx, &sx, &h);
    CHECK(sx == 1.0F && h == cap, "an empty line is left alone");

    // every shipped face the shell's body role can be set to (flag.params font_text), on the HUD's longest names
    static const char *const kFaces[] = { "Rajdhani-Medium.ttf", "Rajdhani-Bold.ttf", "Orbitron.ttf", "Michroma-Regular.ttf", "Exo2-SemiBold.ttf" };
    static const char *const kNames[] = {
        "MARIO", "MII SWORDFIGHTER", "MR. GAME & WATCH", "POKEMON TRAINER", "PIRANHA PLANT", "DARK SAMUS", "ZERO SUIT SAMUS",
        "CAPTAIN FALCON", "WII FIT TRAINER", "ROSALINA & LUMA", "PAC-MAN", "ENDERMAN", "KING K. ROOL", "SEPHIROTH",
        "PYRA/MYTHRA", "DONKEY KONG + YOUNG LINK", "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW",
    };
    s32 faces = 0;
    for (u32 fi = 0; fi < sizeof kFaces / sizeof kFaces[0]; fi++) {
        Face f;
        memset(&f, 0, sizeof f);
        if (!face_load(&f, dir, kFaces[fi])) {
            printf("skip %s: not in %s\n", kFaces[fi], dir);
            continue;
        }
        faces++;
        for (u32 i = 0; i < sizeof kNames / sizeof kNames[0]; i++) {
            f32 i0, i1;
            const f32 w0 = measure(&f, kNames[i], cap, &i0, &i1);
            ui_text_fit(w0, cap, box, min_sx, &sx, &h);
            const f32 w = measure(&f, kNames[i], h, &i0, &i1) * sx;
            // drawn centred (hudgame_ult.c: x = centre - w / 2), its ink from the left edge's x + i0 * sx to x + i1 * sx
            const f32 left = 0.5F * (box - w), lo = left + i0 * sx, hi = left + i1 * sx;
            CHECK(w <= box + 1e-3F, "%s, \"%s\": %g wide in a %g box", kFaces[fi], kNames[i], (double)w, (double)box);
            CHECK(lo >= -0.5F && hi <= box + 0.5F, "%s, \"%s\": ink %g..%g outside 0..%g", kFaces[fi], kNames[i], (double)lo, (double)hi,
                  (double)box);
            CHECK(h <= cap && h > 0.0F, "%s, \"%s\": height %g", kFaces[fi], kNames[i], (double)h);
            CHECK(sx >= min_sx && sx <= 1.0F, "%s, \"%s\": squeeze %g", kFaces[fi], kNames[i], (double)sx);
            if (w0 <= box) CHECK(sx == 1.0F && h == cap, "%s, \"%s\": fits, yet changed", kFaces[fi], kNames[i]);
            else if (w0 * min_sx <= box) CHECK(h == cap, "%s, \"%s\": squeezable, yet its height changed", kFaces[fi], kNames[i]);
        }
        free(f.data);
    }
    CHECK(faces > 0, "no face in %s", dir);
    if (s_fail) {
        printf("%d failures\n", s_fail);
        return 1;
    }
    printf("ok: %d faces x %u names fit\n", (int)faces, (unsigned)(sizeof kNames / sizeof kNames[0]));
    return 0;
}
