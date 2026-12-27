// analogsim.c — an offline prototype of two subtle digital -> analog -> digital conversions, to judge the look before any of it
// goes near the renderer (it may all be thrown away). Everything here is built from what a fragment shader can do in a
// few passes: per-pixel curves, separable blurs, a screen function, hashed noise; nothing needs a history or a big kernel.
//
//   print  frame -> an inkjet / offset print (print gamut, CMYK screens at their own angles with dot gain, ink on warm paper
//          with a little misregistration and tooth) -> a flatbed scan (lamp falloff, the scanner's softness and sharpening, noise)
//   film   frame -> exposed on negative stock (halation around highlights, an H&D curve with toe and shoulder, dye cross-talk,
//          grain that lives in the mid densities) -> a film scan (each dye layer's own softness, gate weave, scanner sharpening)
//
//   cc -O2 -o analogsim tools/analogsim/analogsim.c -lm -I engine/frontend/app/css
//   analogsim print|film in.png out.png [amount=1] [key=value ...]     amount scales every effect (0: the input back)
//   analogsim print|film in.png out.png --sheet                        the input, 0.5x, 1x and 2x side by side
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#include "stb_image.h"

typedef struct { int w, h; float *p; } Img;   // RGB floats, linear

static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static float mixf(float a, float b, float t) { return a + (b - a) * t; }
static float smooth(float a, float b, float x)
{
    float t = clampf((x - a) / (b - a), 0.0F, 1.0F);
    return t * t * (3.0F - 2.0F * t);
}
static float s2l(float v) { return v <= 0.04045F ? v / 12.92F : powf((v + 0.055F) / 1.055F, 2.4F); }
static float l2s(float v)
{
    v = clampf(v, 0.0F, 1.0F);
    return v <= 0.0031308F ? v * 12.92F : 1.055F * powf(v, 1.0F / 2.4F) - 0.055F;
}

static Img img_new(int w, int h)
{
    Img i = { w, h, calloc((size_t)w * h * 3, sizeof(float)) };
    return i;
}
static Img img_copy(const Img *s)
{
    Img i = img_new(s->w, s->h);
    memcpy(i.p, s->p, (size_t)s->w * s->h * 3 * sizeof(float));
    return i;
}

// A hash noise in [0,1): the same for the same cell and seed, so a frame number animates it (the grain).
static float hash(int x, int y, int c, unsigned seed)
{
    unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u + (unsigned)c * 2147483647u + seed * 1274126177u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float)(h & 0xFFFFFF) / 16777216.0F;
}
static float gauss01(int x, int y, int c, unsigned seed)   // a roughly normal one, unit variance (sum of four uniforms)
{
    float s = 0;
    for (int k = 0; k < 4; k++) s += hash(x, y, c, seed + (unsigned)k * 977u);
    return (s - 2.0F) * 1.7320508F;
}

// Separable gaussian blur of one channel set (sigma in pixels; 0: untouched).
static void blur(Img *im, float sx, float sy)
{
    for (int pass = 0; pass < 2; pass++) {
        const float sg = pass ? sy : sx;
        if (sg < 0.05F) continue;
        const int r = (int)ceilf(sg * 3.0F);
        float *k = malloc((size_t)(2 * r + 1) * sizeof(float));
        float sum = 0;
        for (int i = -r; i <= r; i++) sum += k[i + r] = expf(-0.5F * (float)(i * i) / (sg * sg));
        for (int i = 0; i < 2 * r + 1; i++) k[i] /= sum;
        Img o = img_new(im->w, im->h);
        for (int y = 0; y < im->h; y++)
            for (int x = 0; x < im->w; x++)
                for (int c = 0; c < 3; c++) {
                    float a = 0;
                    for (int i = -r; i <= r; i++) {
                        int xx = pass ? x : x + i, yy = pass ? y + i : y;
                        xx = xx < 0 ? 0 : xx >= im->w ? im->w - 1 : xx, yy = yy < 0 ? 0 : yy >= im->h ? im->h - 1 : yy;
                        a += k[i + r] * im->p[((size_t)yy * im->w + xx) * 3 + c];
                    }
                    o.p[((size_t)y * im->w + x) * 3 + c] = a;
                }
        free(im->p);
        *im = o;
        free(k);
    }
}

// A bilinear sample with the image edges clamped.
static float tap(const Img *im, float x, float y, int c)
{
    x -= 0.5F, y -= 0.5F;
    int x0 = (int)floorf(x), y0 = (int)floorf(y);
    float fx = x - (float)x0, fy = y - (float)y0, a = 0;
    for (int j = 0; j < 2; j++)
        for (int i = 0; i < 2; i++) {
            int xx = x0 + i, yy = y0 + j;
            xx = xx < 0 ? 0 : xx >= im->w ? im->w - 1 : xx, yy = yy < 0 ? 0 : yy >= im->h ? im->h - 1 : yy;
            a += (i ? fx : 1 - fx) * (j ? fy : 1 - fy) * im->p[((size_t)yy * im->w + xx) * 3 + c];
        }
    return a;
}

// Unsharp mask (a scanner's sharpening: a little overshoot at edges).
static void sharpen(Img *im, float sigma, float amount)
{
    Img b = img_copy(im);
    blur(&b, sigma, sigma);
    for (size_t i = 0; i < (size_t)im->w * im->h * 3; i++) im->p[i] += (im->p[i] - b.p[i]) * amount;
    free(b.p);
}

// --- parameters ----------------------------------------------------------------------------------------------------

typedef struct {
    float amount, scale;     // the effects' strength; the pixels' size (1: a 1080p frame's)
    unsigned seed;
    // print
    float tg, gcr, cell, gain, regi, tooth, paper_warm, gamut, lamp, scan_soft, scan_sharp, scan_noise;
    // film
    float cx, cy, cw, ch;    // a crop of the input (cw 0: all of it)
    float halation, halo_r, grain, grain_size, toe, shoulder, xtalk, weave, film_soft, film_sharp, lift;
} P;

static void defaults(P *p)
{
    memset(p, 0, sizeof *p);
    p->amount = 1, p->scale = 1, p->seed = 1;
    p->tg = 1.8F;          // the ink amounts come from the colour encoded with this gamma (the RIP's tone curve)
    p->gcr = 0.8F;         // gray component replacement: how much of the common ink moves to black
    p->cell = 3.2F;        // the screen's pitch, pixels (fine: it shows as texture and a little moire, not as dots)
    p->gain = 0.16F;       // dot gain at the mid tones
    p->regi = 0.45F;       // plate misregistration, pixels
    p->tooth = 0.035F;     // paper tooth, a fraction of the reflectance
    p->paper_warm = 1.0F;
    p->gamut = 1.0F;       // how far the print gamut pulls the saturated colours in
    p->lamp = 0.06F;       // the scanner lamp's falloff across the page
    p->scan_soft = 0.65F;  // the scanner's softness, pixels
    p->scan_sharp = 0.5F;
    p->scan_noise = 0.006F;
    p->halation = 0.22F, p->halo_r = 7.0F;
    p->grain = 0.05F, p->grain_size = 0.9F;
    p->toe = 1.0F, p->shoulder = 1.0F, p->xtalk = 1.0F;
    p->weave = 0.35F;
    p->film_soft = 1.0F, p->film_sharp = 0.6F, p->lift = 0.012F;
}

static bool set_param(P *p, const char *k, float v)
{
#define K(n) if (!strcmp(k, #n)) { p->n = v; return true; }
    K(cx) K(cy) K(cw) K(ch) K(amount) K(scale) K(tg) K(gcr) K(cell) K(gain) K(regi) K(tooth) K(paper_warm) K(gamut) K(lamp) K(scan_soft) K(scan_sharp) K(scan_noise)
    K(halation) K(halo_r) K(grain) K(grain_size) K(toe) K(shoulder) K(xtalk) K(weave) K(film_soft) K(film_sharp) K(lift)
    if (!strcmp(k, "seed")) { p->seed = (unsigned)v; return true; }
#undef K
    return false;
}

// --- print -----------------------------------------------------------------------------------------------------------

// A screen's coverage for ink amount `a` (0..1) of one plate at the pixel: a dot on a grid turned by `ang`, its radius
// growing with the amount, edge anti-aliased over one pixel (so a fine screen never aliases into noise).
static float screen(float x, float y, float cell, float ang, float a)
{
    const float ca = cosf(ang), sa = sinf(ang);
    const float gx = (x * ca + y * sa) / cell, gy = (-x * sa + y * ca) / cell;
    const float fx = gx - floorf(gx) - 0.5F, fy = gy - floorf(gy) - 0.5F;
    const float d = sqrtf(fx * fx + fy * fy) * cell;              // pixels from the dot's centre
    const float r = sqrtf(clampf(a, 0.0F, 1.0F) / 3.14159265F) * cell;   // a dot of area a (a cell is cell^2)
    const float cov = clampf(r - d + 0.5F, 0.0F, 1.0F);
    // (a dot beyond a half coverage merges with its neighbours: the cell fills in from its corners)
    if (a > 0.785F) return mixf(cov, 1.0F, smooth(0.785F, 1.0F, a));
    return cov;
}

static void run_print(Img *im, const P *p)
{
    const int W = im->w, H = im->h;
    const float amt = p->amount, cell = p->cell * p->scale;
    Img src = img_copy(im);
    // ink colours (reflectance of a solid): a coated-paper CMYK set, a little dull
    const float inkC[3] = { 0.04F, 0.50F, 0.76F }, inkM[3] = { 0.78F, 0.07F, 0.33F }, inkY[3] = { 0.97F, 0.86F, 0.06F }, inkK[3] = { 0.03F, 0.03F, 0.032F };
    const float paper[3] = { mixf(1.0F, 0.96F, p->paper_warm * amt), mixf(1.0F, 0.945F, p->paper_warm * amt), mixf(1.0F, 0.88F, p->paper_warm * amt) };
    const float ang[4] = { 15.0F * 0.0174533F, 75.0F * 0.0174533F, 0.0F, 45.0F * 0.0174533F };   // C M Y K
    const float off[4][2] = { { 0.0F, 0.0F }, { 0.5F, -0.3F }, { -0.4F, 0.4F }, { 0.2F, 0.5F } };
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float rgb[3];
            for (int c = 0; c < 3; c++) rgb[c] = src.p[((size_t)y * W + x) * 3 + c];
            // the print gamut: the saturated colours come in (the cyans and greens most), a soft shoulder in the lights
            const float mx = fmaxf(rgb[0], fmaxf(rgb[1], rgb[2])), mn = fminf(rgb[0], fminf(rgb[1], rgb[2]));
            const float sat = mx > 1e-4F ? (mx - mn) / mx : 0.0F;
            const float pull = 0.22F * p->gamut * sat * sat;
            const float lm = 0.2126F * rgb[0] + 0.7152F * rgb[1] + 0.0722F * rgb[2];
            for (int c = 0; c < 3; c++) rgb[c] = mixf(rgb[c], lm, pull * amt);
            // (reds are brighter than a CMYK red can be: pulled to the ink's)
            // ink amounts: 1 - the colour, gray component replacement into K
            float cmy[3];
            for (int c = 0; c < 3; c++) cmy[c] = 1.0F - powf(clampf(rgb[c], 0, 1), 1.0F / p->tg);
            float k = fminf(cmy[0], fminf(cmy[1], cmy[2])) * p->gcr;
            float a[4] = { cmy[0] - k, cmy[1] - k, cmy[2] - k, k };
            // the press is calibrated (a printer's profile maps the tone back), so the print's TONE stays the picture's; what the
            // ink model contributes is its structure: the screen, the plates' misregistration and the fringes it makes.
            // refl: the screened plates at their offsets; flat: the same ink amounts as continuous tone, plates in register.
            float refl[3] = { 1, 1, 1 }, flat[3] = { 1, 1, 1 };
            const float *ink[4] = { inkC, inkM, inkY, inkK };
            for (int pl = 0; pl < 4; pl++) {
                const float g = a[pl] + p->gain * amt * 4.0F * a[pl] * (1.0F - a[pl]);   // dot gain: the dot spreads, most at the mid tones
                const float px = (float)x + 0.5F + off[pl][0] * p->regi * amt * p->scale, py = (float)y + 0.5F + off[pl][1] * p->regi * amt * p->scale;
                const float cov = screen(px, py, cell, ang[pl], g);
                for (int c = 0; c < 3; c++) refl[c] *= 1.0F - cov * (1.0F - ink[pl][c]), flat[c] *= 1.0F - g * (1.0F - ink[pl][c]);
            }
            // (the dots show in the lights and mid tones; in the darks the ink floods and the texture goes)
            const float vis = smooth(0.0F, 0.12F, lm) * (1.0F - 0.5F * smooth(0.85F, 1.0F, lm));
            float out[3];
            for (int c = 0; c < 3; c++) {
                const float ratio = clampf(refl[c] / fmaxf(flat[c], 0.03F), 0.4F, 1.8F);
                out[c] = rgb[c] * mixf(1.0F, ratio, vis * clampf(amt, 0.0F, 1.0F)) * paper[c];
            }
            // paper tooth: a low contrast fibre texture (correlated over a couple of pixels), brighter and darker flecks
            const float n = (hash(x >> 1, y >> 1, 0, p->seed) + hash(x, y, 1, p->seed) * 0.5F - 0.75F) * 1.3F;
            for (int c = 0; c < 3; c++) im->p[((size_t)y * W + x) * 3 + c] = out[c] * (1.0F + n * p->tooth * amt);
        }
    free(src.p);
    // the scan: the scanner's optics soften and then sharpen; the lamp falls off toward the page's edges; sensor noise
    const float sg = p->scan_soft * p->scale * amt;
    blur(im, sg, sg);
    sharpen(im, 1.2F * p->scale, p->scan_sharp * amt);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            const float u = ((float)x / (float)W - 0.5F), v = ((float)y / (float)H - 0.5F);
            const float lamp = 1.0F - p->lamp * amt * (u * u * 1.6F + v * v * 1.6F) * 2.0F + p->lamp * amt * 0.4F * v;   // (a cooler top: the lamp moves down the page)
            for (int c = 0; c < 3; c++) {
                float *q = &im->p[((size_t)y * W + x) * 3 + c];
                *q = *q * lamp + gauss01(x, y, c, p->seed + 7u) * p->scan_noise * amt;
            }
        }
}

// --- film ------------------------------------------------------------------------------------------------------------

// The film's net tone curve (negative and print together), per channel: a toe and a shoulder (Narkowicz's fit of a filmic S),
// the layers' contrasts a touch apart. `toe` and `shoulder` scale how far it departs from a straight line.
static float film_curve(float e, float contrast, float toe, float shoulder)
{
    e = fmaxf(e, 0.0F) * contrast;
    const float f = (e * (2.51F * e + 0.03F)) / (e * (2.43F * e + 0.59F) + 0.14F);
    const float lin = e;
    // the S's lower half is its toe, the upper its shoulder: weighted separately
    const float t = smooth(0.0F, 0.5F, e);
    const float w = mixf(toe, shoulder, t);
    return mixf(lin, clampf(f, 0.0F, 1.0F), clampf(w, 0.0F, 2.0F) * 0.5F * (1.0F + 0.0F) + 0.0F);
}

static void run_film(Img *im, const P *p)
{
    const int W = im->w, H = im->h;
    const float amt = p->amount, sc = p->scale;
    const float k = clampf(amt, 0.0F, 1.0F);
    // 1. halation: light that passes the emulsion, bounces off the base and exposes it again: a red-orange glow around the
    // brightest areas, added to the exposure before the curve
    Img hl = img_copy(im);
    for (size_t i = 0; i < (size_t)W * H; i++) {
        const float l = fmaxf(hl.p[i * 3], fmaxf(hl.p[i * 3 + 1], hl.p[i * 3 + 2]));
        const float m = smooth(0.5F, 1.1F, l);
        hl.p[i * 3] *= m, hl.p[i * 3 + 1] *= m * 0.35F, hl.p[i * 3 + 2] *= m * 0.08F;   // (the red layer lies nearest the base)
    }
    blur(&hl, p->halo_r * sc, p->halo_r * sc);
    // 2. the curve with dye cross-talk (each dye absorbs a little of the other layers' light)
    const float gam[3] = { 0.96F, 1.0F, 1.05F };
    const float xt = 0.06F * p->xtalk * amt;
    Img out = img_new(W, H);
    for (size_t i = 0; i < (size_t)W * H; i++) {
        float d[3];
        for (int c = 0; c < 3; c++) d[c] = film_curve(im->p[i * 3 + c] + hl.p[i * 3 + c] * p->halation * amt, gam[c], p->toe, p->shoulder);
        out.p[i * 3 + 0] = d[0] * (1 - 2 * xt) + (d[1] + d[2]) * xt;
        out.p[i * 3 + 1] = d[1] * (1 - 2 * xt) + (d[0] + d[2]) * xt;
        out.p[i * 3 + 2] = d[2] * (1 - 2 * xt) + (d[0] + d[1]) * xt;
    }
    free(hl.p);
    // 3. grain: noise in the density (the encoded value), correlated over the clump size, strongest in the mid densities,
    // a little different in each layer
    {
        Img g = img_new(W, H);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                const float common = gauss01(x, y, 3, p->seed);
                for (int c = 0; c < 3; c++) g.p[((size_t)y * W + x) * 3 + c] = 0.6F * gauss01(x, y, c, p->seed) + 0.4F * common;
            }
        blur(&g, p->grain_size * sc * 0.6F, p->grain_size * sc * 0.6F);
        for (size_t i = 0; i < (size_t)W * H * 3; i++) {
            const float d = l2s(out.p[i]), w = 4.0F * d * (1.0F - d);
            out.p[i] = s2l(clampf(d + g.p[i] * p->grain * amt * 2.2F * (0.2F + 0.8F * w), 0.0F, 1.0F));
        }
        free(g.p);
    }
    // 4. the scan: each dye layer's own softness (the layer nearest the base is the softest) and the gate weave (the frame a
    // fraction of a pixel off, differently each frame)
    {
        const float sgs[3] = { 0.95F * p->film_soft * sc * amt, 0.75F * p->film_soft * sc * amt, 0.55F * p->film_soft * sc * amt };
        Img ch[3];
        for (int c = 0; c < 3; c++) {
            ch[c] = img_new(W, H);
            for (size_t i = 0; i < (size_t)W * H; i++) ch[c].p[i * 3] = ch[c].p[i * 3 + 1] = ch[c].p[i * 3 + 2] = out.p[i * 3 + c];
            blur(&ch[c], sgs[c], sgs[c]);
        }
        const float wx = (hash(0, 0, 9, p->seed) - 0.5F) * 2.0F * p->weave * amt * sc, wy = (hash(1, 0, 9, p->seed) - 0.5F) * 2.0F * p->weave * amt * sc;
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                for (int c = 0; c < 3; c++) out.p[((size_t)y * W + x) * 3 + c] = tap(&ch[c], (float)x + 0.5F + wx, (float)y + 0.5F + wy, 0);
        for (int c = 0; c < 3; c++) free(ch[c].p);
    }
    // 5. the scanner: its sharpening, and a hair of lifted black (a film base is never quite clear)
    sharpen(&out, 1.0F * sc, p->film_sharp * amt);
    for (size_t i = 0; i < (size_t)W * H * 3; i++) out.p[i] = out.p[i] * (1.0F - p->lift * amt) + p->lift * amt;
    for (size_t i = 0; i < (size_t)W * H * 3; i++) im->p[i] = mixf(im->p[i], out.p[i], k) + (amt > 1.0F ? (out.p[i] - im->p[i]) * (amt - 1.0F) : 0.0F);
    free(out.p);
}

// --- io ----------------------------------------------------------------------------------------------------------------

static void put32(unsigned char *b, unsigned v) { b[0] = (unsigned char)(v >> 24), b[1] = (unsigned char)(v >> 16), b[2] = (unsigned char)(v >> 8), b[3] = (unsigned char)v; }
static unsigned crc_tab[256];
static unsigned crc(unsigned c, const unsigned char *b, size_t n)
{
    if (!crc_tab[1])
        for (unsigned i = 0; i < 256; i++) {
            unsigned x = i;
            for (int k = 0; k < 8; k++) x = (x & 1) ? 0xEDB88320u ^ (x >> 1) : x >> 1;
            crc_tab[i] = x;
        }
    c = ~c;
    for (size_t i = 0; i < n; i++) c = crc_tab[(c ^ b[i]) & 255] ^ (c >> 8);
    return ~c;
}
static void chunk(FILE *f, const char *t, const unsigned char *d, size_t n)
{
    unsigned char h[8];
    put32(h, (unsigned)n), memcpy(h + 4, t, 4);
    fwrite(h, 1, 8, f);
    if (n) fwrite(d, 1, n, f);
    unsigned c = crc(0, (const unsigned char *)t, 4);
    c = ~c, c = crc(~c, d, n);
    unsigned char e[4];
    put32(e, c);
    fwrite(e, 1, 4, f);
}
static bool write_png(const char *path, const unsigned char *rgb, int w, int h)   // RGB8, stored deflate
{
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    unsigned char ih[13];
    put32(ih, (unsigned)w), put32(ih + 4, (unsigned)h), ih[8] = 8, ih[9] = 2, ih[10] = ih[11] = ih[12] = 0;
    chunk(f, "IHDR", ih, 13);
    const size_t row = (size_t)w * 3 + 1, n = row * (size_t)h;
    unsigned char *raw = malloc(n);
    for (int y = 0; y < h; y++) raw[row * y] = 0, memcpy(raw + row * y + 1, rgb + (size_t)y * w * 3, (size_t)w * 3);
    size_t blocks = (n + 65534) / 65535, zn = 2 + n + blocks * 5 + 4;
    unsigned char *z = malloc(zn);
    size_t o = 0;
    z[o++] = 0x78, z[o++] = 0x01;
    unsigned a = 1, b = 0;
    for (size_t i = 0; i < n; i++) a = (a + raw[i]) % 65521, b = (b + a) % 65521;
    for (size_t i = 0; i < n; i += 65535) {
        size_t m = n - i < 65535 ? n - i : 65535;
        z[o++] = i + m >= n, z[o++] = (unsigned char)m, z[o++] = (unsigned char)(m >> 8), z[o++] = (unsigned char)~m, z[o++] = (unsigned char)(~m >> 8);
        memcpy(z + o, raw + i, m), o += m;
    }
    put32(z + o, (b << 16) | a), o += 4;
    chunk(f, "IDAT", z, o);
    chunk(f, "IEND", NULL, 0);
    fclose(f);
    free(raw), free(z);
    return true;
}

static Img load(const char *path)
{
    int w, h, n;
    unsigned char *d = stbi_load(path, &w, &h, &n, 3);
    Img im = { 0, 0, NULL };
    if (!d) return im;
    im = img_new(w, h);
    for (size_t i = 0; i < (size_t)w * h * 3; i++) im.p[i] = s2l((float)d[i] / 255.0F);
    stbi_image_free(d);
    return im;
}
static void to8(const Img *im, unsigned char *out)
{
    for (size_t i = 0; i < (size_t)im->w * im->h * 3; i++) out[i] = (unsigned char)(l2s(im->p[i]) * 255.0F + 0.5F);
}

int main(int argc, char **argv)
{
    if (argc < 4 || (strcmp(argv[1], "print") && strcmp(argv[1], "film"))) {
        fprintf(stderr, "usage: analogsim print|film in.png out.png [--sheet | key=value ...]\n");
        return 1;
    }
    const bool film = !strcmp(argv[1], "film");
    P p;
    defaults(&p);
    bool sheet = false;
    for (int i = 4; i < argc; i++) {
        char *eq = strchr(argv[i], '=');
        if (!strcmp(argv[i], "--sheet")) sheet = true;
        else if (eq) {
            *eq = 0;
            if (!set_param(&p, argv[i], (float)atof(eq + 1))) fprintf(stderr, "unknown key %s\n", argv[i]);
        } else p.amount = (float)atof(argv[i]);
    }
    Img in = load(argv[2]);
    if (!in.p) return fprintf(stderr, "cannot read %s\n", argv[2]), 1;
    if (p.cw > 0) {   // a crop (the effects stay sized for the whole frame)
        const int x0 = (int)p.cx, y0 = (int)p.cy, w = (int)p.cw > in.w - x0 ? in.w - x0 : (int)p.cw, h = (int)p.ch > in.h - y0 ? in.h - y0 : (int)p.ch;
        Img c = img_new(w, h);
        for (int y = 0; y < h; y++) memcpy(c.p + (size_t)y * w * 3, in.p + ((size_t)(y + y0) * in.w + x0) * 3, (size_t)w * 3 * sizeof(float));
        p.scale = p.scale * (float)in.h / 1080.0F;
        free(in.p);
        in = c;
    } else
    p.scale = p.scale * (float)in.h / 1080.0F;   // (the effects are sized for 1080 lines)
    const int n = sheet ? 3 : 1;
    unsigned char *out = malloc((size_t)in.w * n * in.h * 3);
    for (int k = 0; k < n; k++) {
        Img im = img_copy(&in);
        P q = p;
        if (sheet) q.amount = k == 0 ? 0.5F : k == 1 ? 1.0F : 2.0F;
        if (film) run_film(&im, &q);
        else run_print(&im, &q);
        unsigned char *t = malloc((size_t)im.w * im.h * 3);
        to8(&im, t);
        for (int y = 0; y < im.h; y++) memcpy(out + ((size_t)y * in.w * n + (size_t)k * in.w) * 3, t + (size_t)y * in.w * 3, (size_t)in.w * 3);
        free(t), free(im.p);
    }
    write_png(argv[3], out, in.w * n, in.h);
    return 0;
}
