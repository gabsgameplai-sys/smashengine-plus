// ult_tex.c — see ult_tex.h. Render-side.
#include "ult_tex.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bc7tex.h"
#include "bctex.h"
#include "tegra_swizzle.h"

static u32 rd32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u64 rd64(const u8 *p) { return (u64)rd32(p) | (u64)rd32(p + 4) << 32; }

const char *ult_tf_name(u32 tf)
{
    static const char *const k[] = { "R8", "RGBA8", "BGRA8", "RGBA32F", "BC1", "BC2", "BC3", "BC4", "BC4S",
                                     "BC5", "BC5S", "BC6H", "BC6HS", "BC7", "RGB565", "?" };
    return tf <= ULT_TF_UNKNOWN ? k[tf] : "?";
}

static bool tf_block(u32 tf, u32 *bytes)
{
    switch (tf) {
    case ULT_TF_R8: *bytes = 1; return false;
    case ULT_TF_RGB565: *bytes = 2; return false;
    case ULT_TF_RGBA8: case ULT_TF_BGRA8: *bytes = 4; return false;
    case ULT_TF_RGBA32F: *bytes = 16; return false;
    case ULT_TF_BC1: case ULT_TF_BC4: case ULT_TF_BC4S: *bytes = 8; return true;
    default: *bytes = 16; return true;
    }
}

bool ult_surface_decode(u32 tf, u32 w, u32 h, u32 block_height, const u8 *src, size_t avail, u8 *rgba)
{
    if (tf >= ULT_TF_UNKNOWN || !w || !h) return false;
    u32 bpu;
    bool blocks = tf_block(tf, &bpu);
    u32 uw = blocks ? (w + 3) / 4 : w, uh = blocks ? (h + 3) / 4 : h;
    if (!block_height) block_height = tegra_block_height_mip0(uh);
    size_t lin = (size_t)uw * uh * bpu;
    u8 *l = malloc(lin);
    if (!tegra_deswizzle(src, avail, uw, uh, bpu, block_height, l)) {
        free(l);
        return false;
    }
    bool ok = true;
    size_t n = (size_t)w * h;
    switch (tf) {
    case ULT_TF_R8:
        for (size_t i = 0; i < n; i++) rgba[i * 4] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = l[i], rgba[i * 4 + 3] = 255;
        break;
    case ULT_TF_RGBA8: memcpy(rgba, l, n * 4); break;
    case ULT_TF_RGB565:   // (BNTX 0x0701, R5_G6_B5_UNORM: red in the top five bits; ef_cmn_parts01, PB-E5-RYU, claim ult.tex.rgb565)
        for (size_t i = 0; i < n; i++) {
            const u32 v = (u32)l[i * 2] | (u32)l[i * 2 + 1] << 8, r = v >> 11, g = v >> 5 & 63, b = v & 31;
            rgba[i * 4] = (u8)(r << 3 | r >> 2), rgba[i * 4 + 1] = (u8)(g << 2 | g >> 4), rgba[i * 4 + 2] = (u8)(b << 3 | b >> 2), rgba[i * 4 + 3] = 255;
        }
        break;
    case ULT_TF_BGRA8:
        for (size_t i = 0; i < n; i++) {
            rgba[i * 4] = l[i * 4 + 2], rgba[i * 4 + 1] = l[i * 4 + 1], rgba[i * 4 + 2] = l[i * 4], rgba[i * 4 + 3] = l[i * 4 + 3];
        }
        break;
    case ULT_TF_RGBA32F:
        for (size_t i = 0; i < n * 4; i++) {
            f32 f;
            memcpy(&f, l + i * 4, 4);
            rgba[i] = f <= 0.0F ? 0 : f >= 1.0F ? 255 : (u8)(f * 255.0F + 0.5F);
        }
        break;
    case ULT_TF_BC6U: ok = bptc_decode(BPTC_BC6H_UF16, w, h, l, lin, rgba); break;
    case ULT_TF_BC6S: ok = bptc_decode(BPTC_BC6H_SF16, w, h, l, lin, rgba); break;
    case ULT_TF_BC7: ok = bptc_decode(BPTC_BC7, w, h, l, lin, rgba); break;
    default: {
        static const u8 kBc[] = { [ULT_TF_BC1] = BC_FMT_BC1, [ULT_TF_BC2] = BC_FMT_BC2, [ULT_TF_BC3] = BC_FMT_BC3,
                                  [ULT_TF_BC4] = BC_FMT_BC4, [ULT_TF_BC4S] = BC_FMT_BC4_SNORM, [ULT_TF_BC5] = BC_FMT_BC5,
                                  [ULT_TF_BC5S] = BC_FMT_BC5_SNORM };
        ok = bc_size(kBc[tf], w, h) <= lin && bc_decode(kBc[tf], w, h, l, rgba);
        break;
    }
    }
    free(l);
    return ok;
}

static u32 nutexb_tf(u32 f)
{
    switch (f) {
    case 0x0100: return ULT_TF_R8;
    case 0x0400: case 0x0405: return ULT_TF_RGBA8;
    case 0x0450: case 0x0455: return ULT_TF_BGRA8;
    case 0x0434: return ULT_TF_RGBA32F;
    case 0x0480: case 0x0485: return ULT_TF_BC1;
    case 0x0490: case 0x0495: return ULT_TF_BC2;
    case 0x04A0: case 0x04A5: return ULT_TF_BC3;
    case 0x0180: return ULT_TF_BC4;
    case 0x0185: return ULT_TF_BC4S;
    case 0x0280: return ULT_TF_BC5;
    case 0x0285: return ULT_TF_BC5S;
    case 0x04D7: return ULT_TF_BC6U;
    case 0x04D8: return ULT_TF_BC6S;
    case 0x04E0: case 0x04E5: return ULT_TF_BC7;
    default: return ULT_TF_UNKNOWN;
    }
}

bool ult_nutexb_decode(const u8 *d, u32 size, RmImage *out, UltTexInfo *info, char *err, size_t errlen)
{
    memset(out, 0, sizeof *out);
    if (size < 112 || memcmp(d + size - 112, " XNT", 4) || memcmp(d + size - 8, " XET", 4)) {
        snprintf(err, errlen, "not a nutexb");
        return false;
    }
    const u8 *f = d + size - 112;
    UltTexInfo in;
    memset(&in, 0, sizeof in);
    memcpy(in.name, f + 4, sizeof in.name - 1);
    in.w = rd32(f + 0x44), in.h = rd32(f + 0x48);
    u32 depth = rd32(f + 0x4C);
    in.fmt = rd32(f + 0x50);
    in.mips = rd32(f + 0x58);
    in.layers = rd32(f + 0x60);
    if (info) *info = in;
    u32 tf = nutexb_tf(in.fmt);
    if (tf == ULT_TF_UNKNOWN || !in.w || !in.h || in.w > 16384 || in.h > 16384 || depth != 1) {
        snprintf(err, errlen, "format 0x%04x %ux%u depth %u unsupported", in.fmt, in.w, in.h, depth);
        return false;
    }
    size_t data = (size_t)size - 112 - 64 * (size_t)in.layers;
    if (data > size) {
        snprintf(err, errlen, "bad layer count %u", in.layers);
        return false;
    }
    // The mip chain (layer 0's levels, one after another; claim ult.tex.mip-chain): level l is max(1, w >> l) x max(1, h >> l),
    // swizzled with mip 0's block height halved while the level's height in units fits in half of it (tegra_swizzle's
    // mip_block_height), each level taking whole blocks (tegra_swizzled_size).
    u32 levels = in.mips ? in.mips : 1;
    if (levels > rm_max_levels(in.w, in.h)) levels = rm_max_levels(in.w, in.h);
    out->rgba = malloc(rm_chain_bytes(in.w, in.h, levels));
    if (!out->rgba || !ult_surface_decode(tf, in.w, in.h, 0, d, data, out->rgba)) {
        free(out->rgba);
        out->rgba = NULL;
        snprintf(err, errlen, "%s %ux%u: data short", ult_tf_name(tf), in.w, in.h);
        return false;
    }
    u32 bpu;
    const bool blocks = tf_block(tf, &bpu);
    const u32 uh0 = blocks ? (in.h + 3) / 4 : in.h, bh0 = tegra_block_height_mip0(uh0);
    size_t off = 0;
    u32 got = 1;
    for (u32 l = 0; l + 1 < levels; l++) {
        const u32 lw = rm_level_dim(in.w, l), lh = rm_level_dim(in.h, l);
        const u32 uw = blocks ? (lw + 3) / 4 : lw, uh = blocks ? (lh + 3) / 4 : lh;
        u32 bh = bh0;
        while (uh <= (bh / 2) * 8 && bh > 1) bh /= 2;
        off += tegra_swizzled_size(uw, uh, bpu, bh);
        const u32 nw = rm_level_dim(in.w, l + 1), nh = rm_level_dim(in.h, l + 1);
        const u32 nuh = blocks ? (nh + 3) / 4 : nh;
        u32 nbh = bh0;
        while (nuh <= (nbh / 2) * 8 && nbh > 1) nbh /= 2;
        if (off >= data || !ult_surface_decode(tf, nw, nh, nbh, d + off, data - off, out->rgba + rm_texture_level(in.w, in.h, l + 1))) break;
        got = l + 2;
    }
    out->w = (u16)in.w, out->h = (u16)in.h;
    if (info) info->levels = got;
    return true;
}

static u32 bntx_tf(u32 f)
{
    u32 ty = f >> 8, v = f & 0xFF;
    switch (ty) {
    case 0x02: return ULT_TF_R8;
    case 0x07: return ULT_TF_RGB565;
    case 0x0B: return ULT_TF_RGBA8;
    case 0x0C: return ULT_TF_BGRA8;
    case 0x1A: return ULT_TF_BC1;
    case 0x1B: return ULT_TF_BC2;
    case 0x1C: return ULT_TF_BC3;
    case 0x1D: return v == 2 ? ULT_TF_BC4S : ULT_TF_BC4;
    case 0x1E: return v == 2 ? ULT_TF_BC5S : ULT_TF_BC5;
    case 0x1F: return v == 2 || v == 5 ? ULT_TF_BC6S : ULT_TF_BC6U;
    case 0x20: return ULT_TF_BC7;
    default: return ULT_TF_UNKNOWN;
    }
}

bool ult_bntx_channels(const u8 *d, u32 size, u32 index, u8 src[4])
{
    if (size < 0x40 || memcmp(d, "BNTX", 4) || memcmp(d + 0x20, "NX  ", 4)) return false;
    const u32 count = rd32(d + 0x24);
    const u64 arr = rd64(d + 0x28);
    if (index >= count || arr + 8ull * (index + 1) > size) return false;
    const u64 bo = rd64(d + arr + 8ull * index);
    if (bo + 0x80 > size || memcmp(d + bo, "BRTI", 4)) return false;
    memcpy(src, d + bo + 0x58, 4);
    return true;
}

bool ult_bntx_decode(const u8 *d, u32 size, u32 index, RmImage *out, UltTexInfo *info, char *err, size_t errlen)
{
    memset(out, 0, sizeof *out);
    if (size < 0x40 || memcmp(d, "BNTX", 4) || memcmp(d + 0x20, "NX  ", 4)) {
        snprintf(err, errlen, "not a bntx");
        return false;
    }
    u32 count = rd32(d + 0x24);
    u64 arr = rd64(d + 0x28);
    if (index >= count || arr + 8ull * (index + 1) > size) {
        snprintf(err, errlen, "texture %u of %u", index, count);
        return false;
    }
    u64 bo = rd64(d + arr + 8ull * index);
    if (bo + 0x80 > size || memcmp(d + bo, "BRTI", 4)) {
        snprintf(err, errlen, "no BRTI");
        return false;
    }
    const u8 *t = d + bo;
    UltTexInfo in;
    memset(&in, 0, sizeof in);
    u32 tile = (u32)t[0x12] | (u32)t[0x13] << 8;
    in.mips = (u32)t[0x16] | (u32)t[0x17] << 8;
    in.fmt = rd32(t + 0x1C);
    in.w = rd32(t + 0x24), in.h = rd32(t + 0x28);
    in.layers = rd32(t + 0x30);
    u32 layout = rd32(t + 0x34);
    u64 name = rd64(t + 0x60);
    if (name + 2 < size) {
        u32 n = (u32)d[name] | (u32)d[name + 1] << 8;
        if (n >= sizeof in.name) n = sizeof in.name - 1;
        if (name + 2 + n <= size) memcpy(in.name, d + name + 2, n);
    }
    if (info) *info = in;
    u32 tf = bntx_tf(in.fmt);
    u64 mips = rd64(t + 0x70);
    if (tf == ULT_TF_UNKNOWN || tile != 0 || !in.w || !in.h || in.w > 16384 || in.h > 16384 || mips + 8 > size) {
        snprintf(err, errlen, "format 0x%04x tile %u %ux%u unsupported", in.fmt, tile, in.w, in.h);
        return false;
    }
    u64 data = rd64(d + mips);
    if (data >= size) {
        snprintf(err, errlen, "data offset past the end");
        return false;
    }
    if (getenv("SM_ULT_TEXHASH") && size - data >= 256) {   // debugging: as ult_model.c's TEXHASH, for the effect packages' textures
        u64 h = 1469598103934665603ULL;
        for (u32 k = 0; k < 256; k++) h = (h ^ d[data + k]) * 1099511628211ULL;
        fprintf(stderr, "TEXHASH %016llx bntx:%s %ux%u\n", (unsigned long long)h, in.name, in.w, in.h);
    }
    out->rgba = malloc((size_t)in.w * in.h * 4);
    if (!ult_surface_decode(tf, in.w, in.h, 1u << (layout & 7), d + data, size - data, out->rgba)) {
        free(out->rgba);
        out->rgba = NULL;
        snprintf(err, errlen, "%s %ux%u: data short", ult_tf_name(tf), in.w, in.h);
        return false;
    }
    // channel sources (+0x58): R, G, B, A each 0 zero, 1 one, 2..5 R G B A
    u8 src[4] = { t[0x58], t[0x59], t[0x5A], t[0x5B] };
    if (src[0] != 2 || src[1] != 3 || src[2] != 4 || src[3] != 5) {
        for (size_t i = 0; i < (size_t)in.w * in.h; i++) {
            u8 *p = out->rgba + i * 4, o[4];
            for (int c = 0; c < 4; c++) o[c] = src[c] == 0 ? 0 : src[c] == 1 ? 255 : src[c] <= 5 ? p[src[c] - 2] : p[c];
            memcpy(p, o, 4);
        }
    }
    out->w = (u16)in.w, out->h = (u16)in.h;
    return true;
}

void ult_ui_art_to_srgb(RmImage *im)
{
    enum { N = 4096 };   // linear -> sRGB at 12 bits, so the unpremultiplied darks don't band
    u8 lut[N];
    for (int i = 0; i < N; i++) {
        const f32 l = (f32)i / (f32)(N - 1);
        const f32 s = l <= 0.0031308F ? l * 12.92F : 1.055F * powf(l, 1.0F / 2.4F) - 0.055F;
        lut[i] = (u8)(s * 255.0F + 0.5F);
    }
    for (size_t i = 0, np = (size_t)im->w * im->h; i < np; i++) {
        u8 *p = im->rgba + 4 * i;
        const u32 a = p[3];
        if (!a) {
            p[0] = p[1] = p[2] = 0;
            continue;
        }
        for (int c = 0; c < 3; c++) {
            u32 k = (p[c] * (u32)(N - 1) * 255u + a * 255u / 2) / (a * 255u);   // round(c / a * (N - 1))
            p[c] = lut[k > N - 1 ? N - 1 : k];
        }
    }
}

// An environment cube as the shader's atlas (ult_tex.h): per mip a row of the six faces.
bool ult_nutexb_cube_atlas(const u8 *d, u32 size, u8 *atlas, f32 *range, char *err, size_t errlen)
{
    if (size < 112 || memcmp(d + size - 112, " XNT", 4) || memcmp(d + size - 8, " XET", 4)) {
        snprintf(err, errlen, "not a nutexb");
        return false;
    }
    const u8 *f = d + size - 112;
    const u32 w = rd32(f + 0x44), h = rd32(f + 0x48), fmt = rd32(f + 0x50), mips = rd32(f + 0x58), layers = rd32(f + 0x60);
    if (fmt != 0x04D7 || w != ULT_IBL_FACE || h != w || layers != 6 || mips < ULT_IBL_MIPS) {
        snprintf(err, errlen, "cube format 0x%04x %ux%u mips %u layers %u unsupported", fmt, w, h, mips, layers);
        return false;
    }
    const size_t data = (size_t)size - 112 - 64 * (size_t)layers, stride = data / layers;
    f32 px[ULT_IBL_FACE * ULT_IBL_FACE * 3];   // one face level
    f32 *all = calloc((size_t)ULT_IBL_W * ULT_IBL_H * 3, sizeof *all);
    if (!all) return false;
    const u32 bh0 = tegra_block_height_mip0((w + 3) / 4);
    for (u32 face = 0; face < 6; face++) {
        size_t off = (size_t)face * stride;
        u32 y0 = 0;
        for (u32 m = 0; m < ULT_IBL_MIPS; m++) {
            const u32 mw = w >> m ? w >> m : 1, uw = (mw + 3) / 4;
            u32 bh = bh0;
            while (uw <= (bh / 2) * 8 && bh > 1) bh /= 2;   // (tegra_swizzle's mip_block_height; the mips are square)
            const size_t sz = tegra_swizzled_size(uw, uw, 16, bh);
            u8 *lin = malloc((size_t)uw * uw * 16);
            if (!lin || off + sz > data || !tegra_deswizzle(d + off, data - off, uw, uw, 16, bh, lin)) {
                free(lin), free(all);
                snprintf(err, errlen, "cube face %u mip %u: data short", face, m);
                return false;
            }
            for (u32 by = 0; by < uw; by++)
                for (u32 bx = 0; bx < uw; bx++) {
                    f32 blk[48];
                    bc6h_block_f(lin + ((size_t)by * uw + bx) * 16, false, blk);
                    for (u32 y = 0; y < 4 && by * 4 + y < mw; y++)
                        for (u32 x = 0; x < 4 && bx * 4 + x < mw; x++)
                            memcpy(px + (((size_t)(by * 4 + y) * mw) + bx * 4 + x) * 3, blk + (y * 4 + x) * 3, 12);
                }
            free(lin);
            for (u32 y = 0; y < mw; y++)
                memcpy(all + (((size_t)(y0 + y) * ULT_IBL_W) + face * ULT_IBL_FACE) * 3, px + (size_t)y * mw * 3, (size_t)mw * 12);
            off += sz;
            y0 += mw;
        }
    }
    f32 mx = 0.0F;
    for (size_t i = 0; i < (size_t)ULT_IBL_W * ULT_IBL_H * 3; i++) mx = all[i] > mx ? all[i] : mx;
    const f32 rg = mx > 16.0F ? 16.0F : mx > 1.0F ? ceilf(mx) : 1.0F;   // (the sun's few texels reach 100+: clipped at 16, the 8-bit steps stay fine below)
    for (size_t i = 0; i < (size_t)ULT_IBL_W * ULT_IBL_H; i++) {
        for (int c = 0; c < 3; c++) {
            f32 v = all[i * 3 + c] / rg;
            v = v <= 0.0F ? 0.0F : v >= 1.0F ? 1.0F : sqrtf(v);
            atlas[i * 4 + c] = (u8)(v * 255.0F + 0.5F);
        }
        atlas[i * 4 + 3] = 255;
    }
    free(all);
    *range = rg;
    return true;
}
