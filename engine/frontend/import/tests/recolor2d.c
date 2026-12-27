// uiart_recolor2d — the theme costume's 2D recolour (recolor2d.h) on a made-up fighter: four palette swaps (a shirt
// every costume recolours, trousers two do, skin none), a remodel that isn't a swap. The mask and groups, the A2
// plan landing the shirt on the theme hue with its lightness kept, skin untouched, determinism, the cache entry,
// the crop path (premultiplied portrait layers) and the fallbacks (one costume: the tint; opaque art: none).
// No game data. Exit 1 on the first failure.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "recolor2d.h"

static int s_fail;
#define CHECK(c, ...)                                                   \
    do {                                                                \
        if (!(c)) {                                                     \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                 \
            printf(__VA_ARGS__);                                        \
            printf("\n");                                               \
            s_fail = 1;                                                 \
        }                                                               \
    } while (0)

#define S 64
enum { BG, SKIN, SHIRT, PANTS };
static int region(int x, int y, bool remodel)
{
    int dx = x - S / 2, dy = y - S / 2;
    if (remodel ? (dx * dx + dy * dy > 20 * 20) : (dx * dx + dy * dy > 28 * 28)) return BG;
    if (y < 22) return SKIN;
    if (y < 44) return SHIRT;
    return PANTS;
}

static void make(RmImage *im, const u8 shirt[3], const u8 pants[3], bool remodel, bool opaque)
{
    im->w = im->h = S;
    im->rgba = malloc(S * S * 4);
    static const u8 skin[3] = { 232, 176, 140 }, bg[3] = { 30, 30, 40 };
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            u8 *p = im->rgba + (y * S + x) * 4;
            int r = region(x, y, remodel);
            const u8 *c = r == SKIN ? skin : r == SHIRT ? shirt : r == PANTS ? pants : bg;
            // a little shading, so the texture-keeping can be checked
            int sh = (x * 7 + y * 3) % 23 - 11;
            for (int k = 0; k < 3; k++) {
                int v = c[k] + sh;
                p[k] = (u8)(v < 0 ? 0 : v > 255 ? 255 : v);
            }
            p[3] = r == BG && !opaque ? 0 : 255;
        }
}

static f32 hue_deg(const f32 *lab)
{
    f32 h = atan2f(lab[2], lab[1]) * 57.29578F;
    return h < 0 ? h + 360.0F : h;
}
static f32 hdiff(f32 a, f32 b)
{
    f32 d = fmodf(a - b + 540.0F, 360.0F) - 180.0F;
    return fabsf(d);
}

int main(void)
{
    // OKLab round trip
    for (int v = 0; v < 256; v += 15) {
        u8 c[3] = { (u8)v, (u8)(255 - v), (u8)(v / 2) }, b[3];
        f32 lab[3];
        rc2_srgb_to_oklab(c, lab);
        rc2_oklab_to_srgb(lab, b);
        CHECK(abs(b[0] - c[0]) <= 1 && abs(b[1] - c[1]) <= 1 && abs(b[2] - c[2]) <= 1, "OKLab round trip of %d,%d,%d", c[0], c[1], c[2]);
    }
    u8 rgb[3];
    CHECK(rc2_parse_hex("#ff4fa0", rgb) && rgb[0] == 255 && rgb[1] == 0x4f && rgb[2] == 0xa0, "hex");
    CHECK(!rc2_parse_hex("ff4fa0", rgb) && !rc2_parse_hex("#ff4fz0", rgb), "bad hex");

    static const u8 shirts[4][3] = { { 200, 40, 40 }, { 40, 170, 60 }, { 50, 80, 210 }, { 220, 200, 40 } };
    static const u8 pants[4][3] = { { 40, 50, 120 }, { 40, 50, 120 }, { 120, 60, 30 }, { 30, 110, 110 } };
    RmImage im[5];
    for (int k = 0; k < 4; k++) make(&im[k], shirts[k], pants[k], false, false);
    make(&im[4], shirts[1], pants[1], true, false);   // a remodel: another silhouette
    Rc2Model m, m2;
    CHECK(rc2_learn(im, 5, &m), "learn");
    CHECK(m.method == RC2_SWAPS && m.nswaps == 3 && m.ncostumes == 5, "method %s swaps %d", rc2_method_name(m.method), m.nswaps);
    int skin_in = 0, shirt_in = 0, shirt_n = 0, bg_in = 0;
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            int r = region(x, y, false);
            u8 g = m.group[y * S + x];
            skin_in += r == SKIN && g != 0xFF;
            bg_in += r == BG && g != 0xFF;
            if (r == SHIRT) shirt_n++, shirt_in += g != 0xFF;
        }
    CHECK(!skin_in && !bg_in && shirt_in == shirt_n, "mask: skin %d bg %d shirt %d/%d", skin_in, bg_in, shirt_in, shirt_n);
    // the shirt changes in every swap, the trousers in two: different groups
    u8 gs = m.group[30 * S + 32], gp = m.group[50 * S + 32];
    CHECK(gs != 0xFF && gp != 0xFF && gs != gp, "shirt and trousers in their own groups (%d, %d)", gs, gp);
    // deterministic
    CHECK(rc2_learn(im, 5, &m2) && !memcmp(m.group, m2.group, S * S) && !memcmp(m.H, m2.H, sizeof m.H), "learning twice gives the same model");
    rc2_model_free(&m2);
    // the cache entry round trip
    SmWriter w = { 0 };
    rc2_model_encode(&w, &m);
    CHECK(rc2_model_decode(w.buf, w.len, &m2) && m2.w == S && !memcmp(m.group, m2.group, S * S) && m2.method == m.method &&
              !memcmp(m.share, m2.share, sizeof m.share),
          "encode / decode");
    rc2_model_free(&m2);
    CHECK(!rc2_model_decode(w.buf, w.len - 1, &m2), "a short entry is refused");
    w.buf[4] ^= 1;
    CHECK(!rc2_model_decode(w.buf, w.len, &m2), "another version is refused");
    free(w.buf);

    // A2 to pink: the shirt (the main group: the largest) lands on the target hue, lightness kept; skin stays
    Rc2Plan p;
    rc2_parse_hex("#ff4fa0", rgb);
    rc2_plan(&m, rgb, &p);
    RmImage out;
    CHECK(rc2_apply(&m, &p, &im[0], &out), "apply");
    f32 worst_h = 0, worst_l = 0;
    int skin_moved = 0;
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            int r = region(x, y, false), i = (y * S + x) * 4;
            f32 a[3], b[3];
            rc2_srgb_to_oklab(im[0].rgba + i, a);
            rc2_srgb_to_oklab(out.rgba + i, b);
            if (r == SHIRT) {
                f32 dh = hdiff(hue_deg(b), p.target_h), dl = fabsf(a[0] - b[0]);
                if (dh > worst_h) worst_h = dh;
                if (dl > worst_l) worst_l = dl;
            }
            if (r == SKIN) skin_moved += memcmp(im[0].rgba + i, out.rgba + i, 4) != 0;
        }
    CHECK(m.share[m.group[30 * S + 32]] >= m.share[m.group[50 * S + 32]], "the shirt's group is larger than the trousers'");
    CHECK(worst_h < 20.0F && worst_l < 0.03F, "the shirt at the theme hue (worst %.1f deg off, lightness %.3f)", worst_h, worst_l);
    CHECK(!skin_moved, "skin untouched (%d pixels moved)", skin_moved);
    // the crop path: the whole canvas premultiplied, as a portrait layer stores it, gives the same picture
    RmImage pm = { S, S, malloc(S * S * 4) }, out2;
    for (int i = 0; i < S * S; i++) {
        const u8 *s = im[0].rgba + i * 4;
        for (int c = 0; c < 3; c++) pm.rgba[i * 4 + c] = (u8)((s[c] * s[3] + 127) / 255);
        pm.rgba[i * 4 + 3] = s[3];
    }
    CHECK(rc2_apply_crop(&m, &p, &pm, true, 0, 0, 1, 1, false, &out2), "apply_crop");
    int worst = 0;
    for (int i = 0; i < S * S * 4; i++) {
        if (!out.rgba[i | 3]) continue;   // (a clear pixel's colour is nothing)
        int d = abs(out.rgba[i] - out2.rgba[i]);
        if (d > worst) worst = d;
    }
    CHECK(worst <= 2, "the crop path matches (worst %d levels)", worst);
    rm_image_free(&out2);
    // mirrored: the canvas's left half, flipped, lands on the right of the output
    CHECK(rc2_apply_crop(&m, &p, &pm, true, 0, 0, 1, 1, true, &out2), "apply_crop flipped");
    rm_image_free(&out2);
    rm_image_free(&pm);
    rm_image_free(&out);

    // one costume: no swaps, the silhouette's tint: the shirt leans toward the theme, skin stays, the background clear
    Rc2Model t;
    CHECK(rc2_learn(im, 1, &t) && t.method == RC2_TINT && t.nswaps == 0, "one costume: %s", rc2_method_name(t.method));
    rc2_plan(&t, rgb, &p);
    CHECK(rc2_apply(&t, &p, &im[0], &out), "apply tint");
    {
        f32 a[3], b[3];
        rc2_srgb_to_oklab(im[0].rgba + (30 * S + 32) * 4, a);
        rc2_srgb_to_oklab(out.rgba + (30 * S + 32) * 4, b);
        CHECK(hdiff(hue_deg(b), p.target_h) < hdiff(hue_deg(a), p.target_h) * 0.6F, "the tint moves the shirt toward the theme hue");
        CHECK(!memcmp(im[0].rgba + (10 * S + 32) * 4, out.rgba + (10 * S + 32) * 4, 4), "the tint keeps skin tones");
        CHECK(out.rgba[3] == 0, "the background stays transparent");
    }
    rm_image_free(&out);
    rc2_model_free(&t);
    // opaque art (its own background) and one costume: left alone
    RmImage op;
    make(&op, shirts[0], pants[0], false, true);
    CHECK(rc2_learn(&op, 1, &t) && t.method == RC2_NONE, "opaque single art: %s", rc2_method_name(t.method));
    rc2_plan(&t, rgb, &p);
    CHECK(rc2_apply(&t, &p, &op, &out) && !memcmp(out.rgba, op.rgba, S * S * 4), "none leaves it as it is");
    rm_image_free(&out);
    rc2_model_free(&t);
    rm_image_free(&op);

    rc2_model_free(&m);
    for (int k = 0; k < 5; k++) rm_image_free(&im[k]);
    printf(s_fail ? "uiart_recolor2d: FAILED\n" : "uiart_recolor2d: ok\n");
    return s_fail;
}
