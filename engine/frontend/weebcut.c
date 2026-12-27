// weebcut.c — see weebcut.h.
#include "weebcut.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

bool weebcut_is_mask_name(const char *path)
{
    const size_t n = path ? strlen(path) : 0, k = strlen(".mask.png");
    return n > k && !strcmp(path + n - k, ".mask.png");
}

// BORDER_REFLECT_101 (OpenCV's GaussianBlur default, what bleed() ran with): -1 -> 1, n -> n - 2.
static int reflect(int i, int n)
{
    if (n == 1) return 0;
    while (i < 0 || i >= n) i = i < 0 ? -i : 2 * n - 2 - i;
    return i;
}

// OpenCV's kernel for a float image at sigma s: 2 * round(4 s) + 1 taps (its createGaussianKernels: cvRound(s * 4 * 2 + 1) | 1),
// exp(-x^2 / 2s^2) normalised in double, then stored as float.
static int kernel(float s, float *k)
{
    const int n = ((int)lrint((double)s * 8.0 + 1.0)) | 1;
    double sum = 0, t[8 * WEEBCUT_MAX_SIGMA + 1];
    for (int i = 0; i < n; i++) {
        const double x = i - (n - 1) * 0.5;
        sum += t[i] = exp(-0.5 / ((double)s * s) * x * x);
    }
    for (int i = 0; i < n; i++) k[i] = (float)(t[i] / sum);
    return n;
}

int weebcut_join(unsigned char *rgba, const unsigned char *mask, int w, int h)
{
    if (!rgba || !mask || w <= 0 || h <= 0) return 0;
    const size_t np = (size_t)w * h;
    bool any = false;
    for (size_t i = 0; i < np; i++) rgba[i * 4 + 3] = mask[i], any |= mask[i] >= 128;
    if (!any) return 0;   // (no solid texel: the picture's colour, as bleed())
    // the texels to colour: under half alpha, and shown (some alpha) or next to one that is
    unsigned char *need = calloc(np, 1);
    if (!need) return 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            if (!mask[(size_t)y * w + x]) continue;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    const int X = x + dx, Y = y + dy;
                    if (X >= 0 && Y >= 0 && X < w && Y < h && mask[(size_t)Y * w + X] < 128) need[(size_t)Y * w + X] = 1;
                }
        }
    // each one: the first sigma (1, 2, 4...) whose blurred solid weight is over 1e-4 there, its colour the blurred solid colour over it
    // (bleed()'s sums, direct at the texel instead of over the whole picture; the solid texels' colour read before any is changed)
    unsigned char *src = malloc(np * 3);
    if (!src) return free(need), 0;
    for (size_t i = 0; i < np; i++) memcpy(src + i * 3, rgba + i * 4, 3);
    static float k[8 * WEEBCUT_MAX_SIGMA + 1];
    int left = 0;
    for (float s = 1.0F; s <= (float)WEEBCUT_MAX_SIGMA; s *= 2.0F) {
        const int n = kernel(s, k), r = n / 2;
        bool more = false;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                if (need[(size_t)y * w + x] != 1) continue;
                double wb = 0, cb[3] = { 0, 0, 0 };
                for (int j = 0; j < n; j++) {
                    const int Y = reflect(y + j - r, h);
                    double rw = 0, rc[3] = { 0, 0, 0 };
                    for (int i = 0; i < n; i++) {
                        const size_t q = (size_t)Y * w + (size_t)reflect(x + i - r, w);
                        if (mask[q] < 128) continue;
                        rw += k[i], rc[0] += k[i] * src[q * 3], rc[1] += k[i] * src[q * 3 + 1], rc[2] += k[i] * src[q * 3 + 2];
                    }
                    wb += k[j] * rw, cb[0] += k[j] * rc[0], cb[1] += k[j] * rc[1], cb[2] += k[j] * rc[2];
                }
                if (wb <= 1e-4) {
                    more = true;
                    continue;
                }
                unsigned char *d = rgba + ((size_t)y * w + x) * 4;
                for (int c = 0; c < 3; c++) {
                    const double v = floor(cb[c] / wb + 0.5);
                    d[c] = (unsigned char)(v < 0 ? 0 : v > 255 ? 255 : v);
                }
                need[(size_t)y * w + x] = 2;
            }
        if (!more) break;
    }
    for (size_t i = 0; i < np; i++) left += need[i] == 1 && mask[i] > 0;
    free(src);
    free(need);
    return left;
}
