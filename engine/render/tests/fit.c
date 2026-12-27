// render_fit — template registration (engine/render/rm_fit.h) on synthetic art: a known crop of a
// generated "render" is recovered (with transparency, mirrored, over an opaque background, and a
// recoloured silhouette), and the rect helpers. No game data. Exit 1 on the first failure.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rm_fit.h"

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

// A figure: a body ellipse and a head circle over transparency, coloured by smooth waves and a few
// blobs, so no two places look alike.
static RmImage make_render(u32 w, u32 h, u32 seed)
{
    RmImage im = { (u16)w, (u16)h, calloc((size_t)w * h, 4) };
    u32 s = seed;
    f32 bx[12], by[12], br[12], bc[12][3];
    for (int i = 0; i < 12; i++) {
        s = s * 1664525u + 1013904223u;
        bx[i] = (f32)(s >> 8 & 0xFFFF) / 65535.0F;
        s = s * 1664525u + 1013904223u;
        by[i] = (f32)(s >> 8 & 0xFFFF) / 65535.0F;
        s = s * 1664525u + 1013904223u;
        br[i] = 0.03F + 0.06F * (f32)(s >> 8 & 0xFFFF) / 65535.0F;
        for (int c = 0; c < 3; c++) {
            s = s * 1664525u + 1013904223u;
            bc[i][c] = (f32)(s >> 8 & 0xFF);
        }
    }
    for (u32 y = 0; y < h; y++)
        for (u32 x = 0; x < w; x++) {
            f32 u = ((f32)x + 0.5F) / (f32)w, v = ((f32)y + 0.5F) / (f32)h;
            f32 body = (u - 0.5F) * (u - 0.5F) / 0.09F + (v - 0.62F) * (v - 0.62F) / 0.12F;
            f32 head = (u - 0.47F) * (u - 0.47F) + (v - 0.22F) * (v - 0.22F) * 0.8F;
            bool in = body < 1.0F || head < 0.028F;
            u8 *p = im.rgba + ((size_t)y * w + x) * 4;
            if (!in) continue;
            f32 col[3] = { 128.0F + 90.0F * sinf(u * 17.0F + v * 5.0F), 128.0F + 90.0F * sinf(v * 13.0F - u * 3.0F),
                           128.0F + 90.0F * cosf((u + v) * 11.0F) };
            for (int i = 0; i < 12; i++) {
                f32 d = (u - bx[i]) * (u - bx[i]) + (v - by[i]) * (v - by[i]);
                if (d < br[i] * br[i])
                    for (int c = 0; c < 3; c++) col[c] = bc[i][c];
            }
            for (int c = 0; c < 3; c++) p[c] = (u8)col[c];
            p[3] = 255;
        }
    return im;
}

// rm_fit_crop returns premultiplied art; the games' art is straight.
static void unpremultiply(RmImage *im)
{
    for (size_t i = 0; i < (size_t)im->w * im->h; i++) {
        u8 *p = im->rgba + i * 4;
        if (!p[3]) continue;
        for (int c = 0; c < 3; c++) p[c] = (u8)((u32)p[c] * 255u / p[3] > 255u ? 255u : (u32)p[c] * 255u / p[3]);
    }
}

static bool near_rect(RmFitRect a, RmFitRect b, f32 tol)
{
    return fabsf(a.x0 - b.x0) < tol && fabsf(a.y0 - b.y0) < tol && fabsf(a.x1 - b.x1) < tol && fabsf(a.y1 - b.y1) < tol;
}

#define PR(r) (double)(r).x0, (double)(r).y0, (double)(r).x1, (double)(r).y1

static void test_alpha(void)
{
    RmImage img = make_render(300, 360, 7);
    RmFitRect want = { 0.30F, 0.08F, 0.62F, 0.35F };   // 96 x 97.2 px: the head
    RmImage t;
    rm_fit_crop(&img, want, false, 90, 91, &t);
    unpremultiply(&t);
    RmFit f;
    CHECK(rm_fit_register(&t, &img, NULL, &f), "alpha: registered");
    CHECK(f.mode == RM_FIT_MODE_ALPHA, "alpha: mode %d", (int)f.mode);
    CHECK(!f.flip, "alpha: not mirrored");
    CHECK(f.score > 0.95F, "alpha: score %.3f", (double)f.score);
    CHECK(near_rect(f.r, want, 0.012F), "alpha: rect %.3f %.3f %.3f %.3f", PR(f.r));
    // mirrored
    RmImage tf;
    rm_fit_crop(&img, want, true, 90, 91, &tf);
    unpremultiply(&tf);
    CHECK(rm_fit_register(&tf, &img, NULL, &f), "flip: registered");
    CHECK(f.flip, "flip: mirrored");
    CHECK(f.score > 0.95F, "flip: score %.3f", (double)f.score);
    CHECK(near_rect(f.r, want, 0.012F), "flip: rect %.3f %.3f %.3f %.3f", PR(f.r));
    // a crop reaching past the image's edge (the image counts as transparent there)
    RmFitRect edge = { -0.05F, 0.40F, 0.40F, 0.78F };
    RmImage te;
    rm_fit_crop(&img, edge, false, 80, 81, &te);
    unpremultiply(&te);
    CHECK(rm_fit_register(&te, &img, NULL, &f), "edge: registered");
    CHECK(f.score > 0.9F && near_rect(f.r, edge, 0.015F), "edge: score %.3f rect %.3f %.3f %.3f %.3f", (double)f.score, PR(f.r));
    // the local search alone, from a placement a few px off
    RmFit g;
    CHECK(rm_fit_refine(&t, &img, (RmFitRect){ want.x0 + 0.01F, want.y0 - 0.008F, want.x1 + 0.02F, want.y1 }, false, RM_FIT_MODE_AUTO, &g),
          "refine");
    CHECK(g.score > 0.95F && near_rect(g.r, want, 0.012F), "refine: score %.3f rect %.3f %.3f %.3f %.3f", (double)g.score, PR(g.r));
    rm_image_free(&t);
    rm_image_free(&tf);
    rm_image_free(&te);
    rm_image_free(&img);
}

// An opaque template: the crop over a background gradient of its own (Brawl's cells), at a
// different aspect than the figure's.
static void test_masked(void)
{
    RmImage img = make_render(256, 320, 11);
    RmFitRect want = { 0.22F, 0.10F, 0.74F, 0.38F };   // 133 x 90 px
    RmImage t;
    rm_fit_crop(&img, want, false, 80, 54, &t);
    for (u32 y = 0; y < t.h; y++)
        for (u32 x = 0; x < t.w; x++) {
            u8 *p = t.rgba + ((size_t)y * t.w + x) * 4;
            u32 a = p[3], bg[3] = { 150u + y, 200u, 230u };
            for (int c = 0; c < 3; c++) p[c] = (u8)(p[c] + bg[c] * (255u - a) / 255u);   // premultiplied over the background
            p[3] = 255;
        }
    RmFit f;
    CHECK(rm_fit_register(&t, &img, NULL, &f), "masked: registered");
    CHECK(f.mode == RM_FIT_MODE_MASKED, "masked: mode %d", (int)f.mode);
    CHECK(f.score > 0.9F, "masked: score %.3f", (double)f.score);
    CHECK(near_rect(f.r, want, 0.015F), "masked: rect %.3f %.3f %.3f %.3f", PR(f.r));
    rm_image_free(&t);
    rm_image_free(&img);
}

// One costume's render inside another's: the same figure recoloured, smaller and shifted. Silhouette
// registration recovers the placement; rm_fit_map carries a crop across.
static void test_silhouette(void)
{
    RmImage a = make_render(200, 240, 3), other = make_render(200, 240, 99);
    RmFitRect place = { 0.15F, 0.10F, 0.85F, 0.80F };   // where a sits in b (a uniform scale)
    RmImage b;
    rm_fit_crop(&other, (RmFitRect){ (0.0F - place.x0) / (place.x1 - place.x0), (0.0F - place.y0) / (place.y1 - place.y0),
                                     (1.0F - place.x0) / (place.x1 - place.x0), (1.0F - place.y0) / (place.y1 - place.y0) },
                false, 200, 240, &b);
    unpremultiply(&b);
    RmFitOptions o = rm_fit_options_default();
    o.mode = RM_FIT_MODE_SILHOUETTE;
    o.min_frac = 0.4F;
    o.try_flip = false;
    RmFit f;
    CHECK(rm_fit_register(&a, &b, &o, &f), "silhouette: registered");
    CHECK(f.score > 0.9F, "silhouette: score %.3f", (double)f.score);
    CHECK(near_rect(f.r, place, 0.02F), "silhouette: rect %.3f %.3f %.3f %.3f", PR(f.r));
    RmFitRect head = { 0.3F, 0.1F, 0.6F, 0.35F }, m = rm_fit_map(head, &f);
    RmFitRect want = { place.x0 + 0.3F * 0.7F, place.y0 + 0.1F * 0.7F, place.x0 + 0.6F * 0.7F, place.y0 + 0.35F * 0.7F };
    CHECK(near_rect(m, want, 0.02F), "map: %.3f %.3f %.3f %.3f", PR(m));
    rm_image_free(&a);
    rm_image_free(&b);
    rm_image_free(&other);
}

static void test_rects(void)
{
    // 45:43 from a wide 80:56 rect in a 128x160 image: area kept, top kept, centred
    RmFitRect r = { 0.25F, 0.10F, 0.75F, 0.35F };   // 64 x 40 px
    RmFitRect a = rm_fit_to_aspect(r, 45.0F / 43.0F, 128, 160);
    f32 w = (a.x1 - a.x0) * 128.0F, h = (a.y1 - a.y0) * 160.0F;
    CHECK(fabsf(w / h - 45.0F / 43.0F) < 1e-3F, "aspect %.4f", (double)(w / h));
    CHECK(fabsf(w * h - 64.0F * 40.0F) < 1.0F, "area %.1f", (double)(w * h));
    CHECK(fabsf(a.y0 - r.y0) < 1e-6F && fabsf((a.x0 + a.x1) - (r.x0 + r.x1)) < 1e-5F, "top and centre kept");
    // a mirrored map swaps the sides
    RmFit f = { { 0.1F, 0.2F, 0.5F, 0.6F }, true, RM_FIT_MODE_ALPHA, 1.0F, 1.0F };
    RmFitRect m = rm_fit_map((RmFitRect){ 0.0F, 0.0F, 0.25F, 0.5F }, &f);
    CHECK(near_rect(m, (RmFitRect){ 0.4F, 0.2F, 0.5F, 0.4F }, 1e-5F), "mirrored map %.3f %.3f %.3f %.3f", PR(m));
    // head rule: the silhouette's top band
    RmImage img = make_render(100, 200, 5);
    RmFitRect hr;
    CHECK(rm_fit_head_rect(&img, 1.0F, 0.3F, -0.1F, &hr), "head rect");
    RmFitRect bb;
    f32 top;
    CHECK(rm_fit_silhouette(&img, &bb, &top), "silhouette");
    CHECK(top >= bb.y0 && top < bb.y1, "robust top %.3f in the box %.3f..%.3f", (double)top, (double)bb.y0, (double)bb.y1);
    CHECK(fabsf((hr.y1 - hr.y0) - 0.3F * (bb.y1 - top)) < 0.5F / 200.0F, "head height");
    CHECK(hr.y0 < top, "head starts above the silhouette's top");
    rm_image_free(&img);
}

int main(void)
{
    test_alpha();
    test_masked();
    test_silhouette();
    test_rects();
    if (!s_fail) printf("render_fit: ok\n");
    return s_fail;
}
