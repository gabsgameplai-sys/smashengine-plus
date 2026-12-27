// artdec — decode texture containers (the games' own UI art) to PNGs on the engine's own decoders. A helper
// for tools/inventory; it reads loose files the script extracted into a scratch folder and writes PNGs outside
// the repo.
//
//   artdec brawl-tex FILE OUTDIR      every TEX0 in a BRRES or an ARC/.pac (compressed or not, nested
//                                     ARCs one level), with its same-name PLT0: OUTDIR/<name>.png
//   artdec bntx FILE OUTDIR           every texture of an Ultimate .bntx: OUTDIR/<index>.png
//   artdec nut FILE OUTDIR            every texture of a Smash 4 .nut: OUTDIR/<index>_<hash>.png
//   artdec melee-tex FILE OUTDIR      every HSD_TexAnim image table in a Melee .dat/.usd (found by
//                                     scanning the data block): OUTDIR/<texanim offset>_<frame>.png
//
// Each writes one line per image to stdout: "<png name> <w> <h> <format>".
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_arc.h"
#include "brawl_brres.h"
#include "brawl_mdl0.h"
#include "melee_dat.h"
#include "melee_hsd.h"
#include "rm_png.h"
#include "sm4sh_nud.h"
#include "ult_tex.h"

static u8 *read_file(const char *path, u32 *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *b = malloc(n > 0 ? (size_t)n : 1);
    if (!b || fread(b, 1, (size_t)n, f) != (size_t)n) {
        free(b);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *size = (u32)n;
    return b;
}

static u32 rd32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static u16 rd16(const u8 *p) { return (u16)(p[0] << 8 | p[1]); }

// --- Brawl ------------------------------------------------------------------------------------

static int brawl_bres(const u8 *b, u32 size, const char *out)
{
    BrawlBres br;
    if (!brawl_bres_open(&br, b, size)) return 0;
    int n = brawl_bres_count(&br, "Textures(NW4R)"), written = 0;
    for (int i = 0; i < n; i++) {
        const char *name = NULL;
        u32 ts = 0, ps = 0;
        const u8 *t = brawl_bres_file(&br, "Textures(NW4R)", i, &name, &ts);
        if (!t || !name) continue;
        const u8 *p = brawl_bres_find(&br, "Palettes(NW4R)", name, &ps);
        RmImage im;
        if (!brawl_tex0_decode(t, ts, p, ps, &im)) {
            fprintf(stderr, "brawl-tex: %s: undecodable\n", name);
            continue;
        }
        char path[1024];
        snprintf(path, sizeof path, "%s/%s.png", out, name);
        rm_write_png(path, im.rgba, im.w, im.h);
        printf("%s.png %u %u tex0:%u\n", name, (unsigned)im.w, (unsigned)im.h, (unsigned)(ts >= 0x24 ? rd32(t + 0x20) : 0));
        rm_image_free(&im);
        written++;
    }
    return written;
}

static int brawl_any(const u8 *b, u32 size, const char *out, int depth)
{
    if (size >= 4 && !memcmp(b, "bres", 4)) return brawl_bres(b, size, out);
    BrawlArc arc;
    if (!brawl_arc_parse(b, size, &arc)) {
        // a compressed BRRES (.pcs-style) on its own
        u32 n = 0;
        u8 *d = brawl_is_compressed(b, size) ? brawl_decompress(b, size, &n) : NULL;
        int w = d && n >= 4 && !memcmp(d, "bres", 4) ? brawl_bres(d, n, out) : 0;
        free(d);
        return w;
    }
    int written = 0;
    for (u32 i = 0; i < arc.nchildren; i++) {
        u8 *own = NULL;
        u32 sz = 0;
        const u8 *c = brawl_arc_child_bytes(&arc, i, &sz, &own);
        if (c && sz >= 4 && !memcmp(c, "bres", 4)) written += brawl_bres(c, sz, out);
        else if (c && sz >= 4 && !memcmp(c, "ARC", 3) && depth < 2) written += brawl_any(c, sz, out, depth + 1);
        free(own);
    }
    brawl_arc_free(&arc);
    return written;
}

// --- Ultimate, Smash 4 ------------------------------------------------------------------------

static int bntx(const u8 *b, u32 size, const char *out)
{
    int written = 0;
    for (u32 i = 0; i < 256; i++) {
        RmImage im;
        UltTexInfo info;
        char err[256];
        if (!ult_bntx_decode(b, size, i, &im, &info, err, sizeof err)) {
            if (i == 0) fprintf(stderr, "bntx: %s\n", err);
            break;
        }
        char path[1024];
        snprintf(path, sizeof path, "%s/%u.png", out, (unsigned)i);
        rm_write_png(path, im.rgba, im.w, im.h);
        printf("%u.png %u %u bntx:%#x:%s\n", (unsigned)i, (unsigned)im.w, (unsigned)im.h, (unsigned)info.fmt, info.name);
        rm_image_free(&im);
        written++;
    }
    return written;
}

static int nut(const u8 *b, u32 size, const char *out)
{
    Sm4shNut n;
    char err[256];
    if (!sm4sh_nut_parse(b, size, &n, err, sizeof err)) {
        fprintf(stderr, "nut: %s\n", err);
        return 0;
    }
    int written = 0;
    for (u32 i = 0; i < n.ntex; i++) {
        u8 *rgba = sm4sh_nut_decode(&n, i);
        if (!rgba) continue;
        char path[1024];
        snprintf(path, sizeof path, "%s/%u_%08x.png", out, (unsigned)i, (unsigned)n.tex[i].hash);
        rm_write_png(path, rgba, n.tex[i].surf.width, n.tex[i].surf.height);
        printf("%u_%08x.png %u %u nut:%u\n", (unsigned)i, (unsigned)n.tex[i].hash, (unsigned)n.tex[i].surf.width,
               (unsigned)n.tex[i].surf.height, (unsigned)n.tex[i].nut_format);
        free(rgba);
        written++;
    }
    sm4sh_nut_free(&n);
    return written;
}

// --- Melee ------------------------------------------------------------------------------------

// HSD_TexAnim: next, id, aobjdesc, imagetbl, tluttbl, u16 n_imagetbl, u16 n_tluttbl (0x18 bytes).
// A candidate is kept when its image table's entries all look like HSD_ImageDesc (a data pointer,
// a size up to 1024, a GX format).
static int melee_tex(const u8 *file, u32 size, const char *out)
{
    DataArena a;
    data_arena_init(&a, size * 2 + (1u << 20));
    MeleeDat d;
    if (!melee_dat_load(&a, file, size, &d)) {
        fprintf(stderr, "melee-tex: not an HSD archive\n");
        data_arena_free(&a);
        return 0;
    }
    for (u32 r = 0; r < d.nroots; r++) fprintf(stderr, "root %s %#x\n", d.root_names[r], (unsigned)(d.roots[r] - d.data));
    u32 lo = d.data, hi = d.data + d.data_size;
#define INDATA(v) ((v) >= lo && (v) < hi && !((v) & 3))
    const u8 *base = data_ptr(&a, d.data);
    int written = 0;
    for (u32 o = 0; o + 0x18 <= d.data_size; o += 4) {
        const u8 *t = base + o;
        u32 next = rd32(t), id = rd32(t + 4), aobj = rd32(t + 8), itbl = rd32(t + 12), ttbl = rd32(t + 16);
        u16 ni = rd16(t + 20), nt = rd16(t + 22);
        if ((next && !INDATA(next)) || id > 8 || (aobj && !INDATA(aobj)) || !INDATA(itbl) || (ttbl && !INDATA(ttbl))) continue;
        if (!ni || ni > 4096 || (ttbl && nt != ni && nt != 1) || (!ttbl && nt)) continue;
        if (itbl - lo + ni * 4u > d.data_size) continue;
        bool ok = true;
        for (u32 i = 0; i < ni && ok; i++) {
            u32 idesc = rd32(base + (itbl - lo) + i * 4);
            if (!INDATA(idesc) || idesc - lo + 0x18 > d.data_size) { ok = false; break; }
            const u8 *id8 = base + (idesc - lo);
            u32 img = rd32(id8), w = rd16(id8 + 4), h = rd16(id8 + 6), fmt = rd32(id8 + 8);
            if (!INDATA(img) || !w || !h || w > 1024 || h > 1024 || fmt > 14) ok = false;
        }
        if (!ok) continue;
        for (u32 i = 0; i < ni; i++) {
            u32 idesc = rd32(base + (itbl - lo) + i * 4);
            u32 tdesc = 0;
            if (ttbl) {
                u32 k = nt == ni ? i : 0;
                if (ttbl - lo + (k + 1) * 4 <= d.data_size) tdesc = rd32(base + (ttbl - lo) + k * 4);
                if (!INDATA(tdesc)) tdesc = 0;
            }
            RmImage im;
            if (!hsd_image_decode(&a, idesc, tdesc, &im)) continue;
            char path[1024];
            snprintf(path, sizeof path, "%s/%06x_%03u.png", out, (unsigned)o, (unsigned)i);
            rm_write_png(path, im.rgba, im.w, im.h);
            printf("%06x_%03u.png %u %u gx:%u\n", (unsigned)o, (unsigned)i, (unsigned)im.w, (unsigned)im.h,
                   (unsigned)rd32(base + (idesc - lo) + 8));
            rm_image_free(&im);
            written++;
        }
    }
    // Then every other HSD_ImageDesc a TObj points at (+0x4C image, +0x50 TLUT): the static icons.
    // Only descs referenced from a word followed by 0 or a TLUT-like pointer are taken, and each image
    // (by its pixel pointer) once: OUTDIR/tobj_<desc offset>.png.
    u32 nseen = 0, cap = 4096;
    u32 *seen = malloc(cap * sizeof *seen);
    for (u32 o = 0; o + 0x54 <= d.data_size; o += 4) {
        const u8 *t = base + o;
        u32 idesc = rd32(t + 0x4C), tdesc = rd32(t + 0x50);
        if (!INDATA(idesc) || idesc - lo + 0x18 > d.data_size) continue;
        if (tdesc && (!INDATA(tdesc) || tdesc - lo + 0x10 > d.data_size)) continue;
        const u8 *id8 = base + (idesc - lo);
        u32 img = rd32(id8), w = rd16(id8 + 4), h = rd16(id8 + 6), fmt = rd32(id8 + 8), mip = rd32(id8 + 12);
        if (!INDATA(img) || (img & 31) || w < 8 || h < 8 || w > 1024 || h > 1024 || fmt > 14 || mip > 1) continue;
        if ((fmt == 8 || fmt == 9 || fmt == 10) && !tdesc) continue;
        // the TObj's own sanity: +0x08 next TObj or 0, +0x0C GX tex map id (0..7)
        u32 nx = rd32(t + 8), mapid = rd32(t + 12);
        if ((nx && !INDATA(nx)) || mapid > 7) continue;
        bool dup = false;
        for (u32 k = 0; k < nseen && !dup; k++) dup = seen[k] == img;
        if (dup) continue;
        if (nseen == cap) seen = realloc(seen, (cap *= 2) * sizeof *seen);
        seen[nseen++] = img;
        RmImage im;
        if (!hsd_image_decode(&a, idesc, tdesc, &im)) continue;
        char path[1024];
        snprintf(path, sizeof path, "%s/tobj_%06x.png", out, (unsigned)(idesc - lo));
        rm_write_png(path, im.rgba, im.w, im.h);
        printf("tobj_%06x.png %u %u gx:%u\n", (unsigned)(idesc - lo), (unsigned)im.w, (unsigned)im.h, (unsigned)fmt);
        rm_image_free(&im);
        written++;
    }
    free(seen);
#undef INDATA
    data_arena_free(&a);
    return written;
}

int main(int argc, char **argv)
{
    if (argc != 4) {
        fprintf(stderr, "usage: artdec brawl-tex|bntx|nut|melee-tex FILE OUTDIR\n");
        return 2;
    }
    u32 size = 0;
    u8 *b = read_file(argv[2], &size);
    if (!b) {
        fprintf(stderr, "artdec: can't read %s\n", argv[2]);
        return 1;
    }
    rm_mkdirs(argv[3]);
    int n = 0;
    if (!strcmp(argv[1], "brawl-tex")) n = brawl_any(b, size, argv[3], 0);
    else if (!strcmp(argv[1], "bntx")) n = bntx(b, size, argv[3]);
    else if (!strcmp(argv[1], "nut")) n = nut(b, size, argv[3]);
    else if (!strcmp(argv[1], "melee-tex")) n = melee_tex(b, size, argv[3]);
    else {
        fprintf(stderr, "artdec: unknown command %s\n", argv[1]);
        free(b);
        return 2;
    }
    free(b);
    return n > 0 ? 0 : 1;
}
