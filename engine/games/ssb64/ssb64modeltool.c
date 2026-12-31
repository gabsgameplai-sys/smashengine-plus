// ssb64modeltool — import SSB64 fighter and stage models and the character-select art from the
// ROM and report what came out (render-side importer check, FRONTEND §3.8 M5).
//
//   ssb64modeltool --rom ROM [--png DIR]
//   ssb64modeltool --rom ROM --labels NAME|all [--regions] [--png DIR]   the texture labels (ssb64_skin.h, FRONTEND §3.18)
//   ssb64modeltool --rom ROM --hud DIR   the match HUD's panel pieces (ssb64_hud_piece_load) as PNGs under DIR
//
// Prints per fighter and stage: parts, draws, triangles, textures, bytes and load time.
// With --png,
// writes the portraits, wallpapers and every model texture as PNGs under DIR (use the gitignored
// cache/, e.g. cache/ssb64/ui): extracted assets may be committed in the repo.
#include "sm_imagepath.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "sm_cache.h"
#include "ssb64_model.h"
#include "ssb64_skin.h"
#include "ssb64_stage.h"


// A minimal PNG writer: stored (uncompressed) deflate blocks, so it needs no zlib.
static u32 crc_tab[256];
static void crc_init(void)
{
    for (u32 n = 0; n < 256; n++) {
        u32 c = n;
        for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc_tab[n] = c;
    }
}
static u32 crc(u32 c, const u8 *b, size_t n)
{
    c ^= 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) c = crc_tab[(c ^ b[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}
static void be32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }
static void chunk(FILE *f, const char *type, const u8 *data, u32 n)
{
    u8 h[8];
    be32(h, n);
    memcpy(h + 4, type, 4);
    fwrite(h, 1, 8, f);
    if (n) fwrite(data, 1, n, f);
    u32 c = crc(crc(0, (const u8 *)type, 4), data, n);
    be32(h, c);
    fwrite(h, 1, 4, f);
}
static bool write_png(const char *path, const u8 *rgba, u32 w, u32 h)
{
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    static const u8 sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    fwrite(sig, 1, 8, f);
    u8 ihdr[13];
    be32(ihdr, w);
    be32(ihdr + 4, h);
    ihdr[8] = 8, ihdr[9] = 6, ihdr[10] = ihdr[11] = ihdr[12] = 0;
    chunk(f, "IHDR", ihdr, 13);
    size_t raw_n = (size_t)h * (w * 4 + 1);
    u8 *raw = malloc(raw_n);
    for (u32 y = 0; y < h; y++) {
        raw[y * (w * 4 + 1)] = 0;
        memcpy(raw + y * (w * 4 + 1) + 1, rgba + (size_t)y * w * 4, (size_t)w * 4);
    }
    size_t nblk = (raw_n + 65534) / 65535, zn = 2 + raw_n + nblk * 5 + 4;
    u8 *z = malloc(zn), *p = z;
    *p++ = 0x78, *p++ = 0x01;
    u32 a = 1, b = 0;
    for (size_t i = 0; i < raw_n; i++) a = (a + raw[i]) % 65521, b = (b + a) % 65521;
    for (size_t o = 0; o < raw_n; o += 65535) {
        u32 n = (u32)(raw_n - o < 65535 ? raw_n - o : 65535);
        *p++ = (o + n >= raw_n) ? 1 : 0;
        *p++ = (u8)n, *p++ = (u8)(n >> 8), *p++ = (u8)~n, *p++ = (u8)(~n >> 8);
        memcpy(p, raw + o, n);
        p += n;
    }
    be32(p, (b << 16) | a);
    p += 4;
    chunk(f, "IDAT", z, (u32)(p - z));
    chunk(f, "IEND", NULL, 0);
    free(raw);
    free(z);
    fclose(f);
    return true;
}

static void mkdirs(const char *d) { sm_cache_mkdirs(d); }

static void model_stats(const char *what, const RmModel *m, f32 ms)
{
    u32 tris = 0, blend = 0, lit = 0;
    for (u32 i = 0; i < m->nd; i++) {
        tris += m->d[i].count / 3;
        blend += (m->d[i].flags & RM_BLEND) != 0;
        lit += (m->d[i].flags & RM_LIT) != 0;
    }
    printf("%-12s parts %3u  draws %4u (lit %3u, blend %2u)  tris %5u  textures %3u  %6.1f KB  %5.1f ms  bounds (%.0f %.0f %.0f)-(%.0f %.0f %.0f)\n",
           what, m->np, m->nd, lit, blend, tris, m->nt, (double)rm_bytes(m) / 1024.0, (double)ms, (double)m->bmin.x,
           (double)m->bmin.y, (double)m->bmin.z, (double)m->bmax.x, (double)m->bmax.y, (double)m->bmax.z);
}

int main(int argc, char **argv)
{
    const char *rom = getenv("SSB64_ROM"), *png = NULL;
    bool regions = false;
    const char *labels = NULL, *hud = NULL;
    for (int i = 1; i < argc; i++) {
        if (sm_cache_arg(argc, argv, &i)) continue;   // --cache-dir DIR, --no-cache (sm_cache.h)
        if (!strcmp(argv[i], "--rom") && i + 1 < argc) rom = argv[++i];
        else if (!strcmp(argv[i], "--png") && i + 1 < argc) png = argv[++i];
        else if (!strcmp(argv[i], "--labels") && i + 1 < argc) labels = argv[++i];
        else if (!strcmp(argv[i], "--regions")) regions = true;
        else if (!strcmp(argv[i], "--hud") && i + 1 < argc) hud = argv[++i];
        else { fprintf(stderr, "usage: ssb64modeltool --rom ROM [--png DIR] [--labels NAME|all [--regions]] [--hud DIR]\n"); return 2; }
    }
    if (!rom) rom = SM_IMAGE_SSB64();
    char err[256], path[1200];
    if (ssb64_rom_open(rom, err, sizeof err)) { fprintf(stderr, "%s\n", err); return 1; }
    crc_init();
    if (hud) {   // --hud DIR: the damage characters (and their flash), the stock count's, each fighter's stock icons and emblem
        mkdirs(hud);
        int fails = 0, n = 0;
        for (s32 p = 0; p < SSB64_HUD_EMBLEM_ID(SSB64_GR_PUPUPU + 1, 0, 0); p++) {
            const bool emblem = p >= SSB64_HUD_EMBLEM;
            if (emblem && ((p - SSB64_HUD_EMBLEM) >> 7) != SSB64_GR_PUPUPU) continue;   // (one stage's colours)
            if (emblem && (p & 7) > 4) continue;
            if (p >= SSB64_HUD_STOCK && p < SSB64_HUD_EMBLEM && ((p - SSB64_HUD_STOCK) & 15) > 5) continue;
            if (p >= SSB64_HUD_STOCK && p < SSB64_HUD_EMBLEM && ((p - SSB64_HUD_STOCK) >> 4) >= 12) continue;
            const bool known = (p < SSB64_HUD_DAMAGE_CHARS) || (p >= SSB64_HUD_DAMAGE_FLASH && p < SSB64_HUD_DAMAGE_FLASH + SSB64_HUD_DAMAGE_CHARS) ||
                               (p >= SSB64_HUD_STOCK_DIGIT && p < SSB64_HUD_STOCK_DIGIT + SSB64_HUD_STOCK_CHARS) || p >= SSB64_HUD_STOCK ||
                               (p >= SSB64_HUD_TAG && ((p - SSB64_HUD_TAG) >> 3) < SSB64_HUD_TAGS && ((p - SSB64_HUD_TAG) & 7) < SSB64_HUD_TAG_COLOURS);
            if (!known) continue;
            RmImage im;
            if (!ssb64_hud_piece_load(p, &im)) { printf("hud piece 0x%X failed\n", (unsigned)p); fails++; continue; }
            snprintf(path, sizeof path, "%s/hud_%04X.png", hud, (unsigned)p);
            write_png(path, im.rgba, im.w, im.h);
            if (p < SSB64_HUD_STOCK || (p & 15) == 0) printf("hud piece 0x%04X %ux%u\n", (unsigned)p, im.w, im.h);
            rm_image_free(&im);
            n++;
        }
        printf("%d pieces, %d failed\n", n, fails);
        return fails ? 1 : 0;
    }
    if (labels) {   // --labels NAME|all [--regions] [--png DIR]: the texture labels (ssb64_skin.h, FRONTEND §3.18)
        f64 area[SK_MAX_LABELS] = { 0 };
        int failed = 0, nf = 0;
        for (s32 k = 0; k < 12; k++) {
            const char *name = ssb64_skin_name(k);
            if (strcmp(labels, "all") && strcmp(labels, name)) continue;
            SkLabels *l = ssb64_skin_fighter(k, true, png != NULL, err, sizeof err);
            if (!l) {
                printf("%-14s FAILED: %s\n", name, err);
                failed++;
                continue;
            }
            skb_report(l, name, regions, 0.0, area);
            nf++;
            SSB64FighterModel m;
            if (ssb64_fighter_model_load(&m, k, 0, err, sizeof err)) {
                SkSkin *s = ssb64_skin_attach(&m, k, 0, 0, false, err, sizeof err);
                u32 present = 0, flats = 0;
                for (u32 r = 1; s && r <= s->lab.nreg; r++) present += s->count[r] != 0;
                for (u32 d = 0; s && d < s->ndraws; d++) flats += s->draw_region[d] != 0;
                printf("  c00 drawn: %u matched, %u alone, %u unlabelled; %u maps, %u flat draws; %u of %u regions present\n", s ? s->matched : 0,
                       s ? s->alone : 0, s ? s->unlabelled : 0, s ? s->nmaps : 0, flats, present, s ? s->lab.nreg : 0);
                skb_skin_free(s);
                if (png) {
                    SSB64SkinIn si;
                    ssb64_skin_in(&m, &si);
                    char dir[1024];
                    snprintf(dir, sizeof dir, "%s/%s", png, name);
                    printf("  wrote %u overlays under %s\n", skb_write_overlays(l, &m.rm, si.texname, dir), dir);
                    ssb64_skin_in_free(&si);
                }
                ssb64_fighter_model_free(&m);
            }
            skb_labels_free(l);
        }
        if (nf > 1) {
            const SkTaxonomy *t = sk_taxonomy();
            printf("ssb64modeltool --labels: %d fighters (%d failed); mean area share per label:\n", nf, failed);
            for (u32 lb = 1; lb < SK_MAX_LABELS; lb++)
                if (area[lb] > 0.0) printf("  %-20s %5.1f%%\n", sk_label_name(t, (u8)lb), 100.0 * area[lb] / nf);
        }
        return failed ? 1 : 0;
    }
    if (png) mkdirs(png);
    int fails = 0;
    for (s32 k = 0; k < 12; k++) {
        SSB64FighterModel m;
        if (!ssb64_fighter_model_load(&m, k, 0, err, sizeof err)) { printf("%s: %s\n", kSSB64Chars[k].name, err); fails++; continue; }
        model_stats(kSSB64Chars[k].name, &m.rm, m.load_ms);
        s32 variants = 0;
        for (int j = 0; j < SSB64_JOINTS; j++)
            for (int a = 0; a < SSB64_MODELPART_IDS; a++)
                for (int b = 0; b < SSB64_TEXPART_IDS; b++) variants += m.part[j][a][b] >= 0 && (a || b);
        u32 nev = 0;
        for (s32 i = 0; i < m.nmotions; i++) nev += m.timeline[i].n;
        printf("             joints %d  two-list %d  part variants %d  texparts %d/%d  part events %u  demo clips %s%s%s%s%s%s\n",
               (int)m.skel.njoints, m.two_list, (int)variants, m.texpart_joint[0], m.texpart_joint[1], nev,
               m.demo[0] ? "W" : "-", m.demo[1] ? "1" : "-", m.demo[2] ? "2" : "-", m.demo[3] ? "3" : "-", m.demo[4] ? "4" : "-",
               m.demo[5] ? "L" : "-");
        if (png) {
            for (u32 t = 0; t < m.rm.nt; t++) {
                snprintf(path, sizeof path, "%s/%s_tex%02u.png", png, kSSB64Chars[k].name, t);
                write_png(path, m.rm.t[t].rgba, m.rm.t[t].w, m.rm.t[t].h);
            }
            RmImage im;
            if (ssb64_portrait_load(k, &im)) {
                snprintf(path, sizeof path, "%s/portrait_%s.png", png, kSSB64Chars[k].name);
                write_png(path, im.rgba, im.w, im.h);
                printf("             portrait %ux%u\n", im.w, im.h);
                rm_image_free(&im);
            } else printf("             portrait failed\n");
        }
        ssb64_fighter_model_free(&m);
    }
    static const char *kStage[] = { "castle", "sector", "jungle", "zebes", "hyrule", "yoster", "pupupu", "yamabuki", "inishie" };
    for (s32 gk = 0; gk < 9; gk++) {
        SSB64StageModel s;
        if (!ssb64_stage_model_load(&s, gk, err, sizeof err)) { printf("%s: %s\n", kStage[gk], err); fails++; continue; }
        model_stats(kStage[gk], &s.rm, s.load_ms);
        printf("             layers %d %d %d %d  wallpaper %ux%u\n", (int)s.layer_part[0], (int)s.layer_part[1], (int)s.layer_part[2],
               (int)s.layer_part[3], s.wallpaper.w, s.wallpaper.h);
        // the animation over the first 20 seconds: how many frames change a joint or a part
        {
            static Mat43 prev[256];
            static u32 pprev[SSB64_STAGE_LAYERS][256], np[SSB64_STAGE_LAYERS];
            u32 moved = 0, swapped = 0;
            for (u32 f = 0; f < 1200; f++) {
                const SSB64StageFrame *fr = ssb64_stage_eval(&s, f);
                if (!fr) break;
                if (f && memcmp(prev, fr->pal, sizeof(Mat43) * fr->npal)) moved++;
                bool sw = false;
                for (int L = 0; L < SSB64_STAGE_LAYERS; L++)
                    sw |= f && (np[L] != fr->nparts[L] || memcmp(pprev[L], fr->parts[L], 4 * fr->nparts[L]));
                swapped += sw;
                memcpy(prev, fr->pal, sizeof(Mat43) * fr->npal);
                for (int L = 0; L < SSB64_STAGE_LAYERS; L++) np[L] = fr->nparts[L], memcpy(pprev[L], fr->parts[L], 4 * fr->nparts[L]);
            }
            printf("             animation: %u joints, %u of 1200 frames move joints, %u swap materials; light angle %.0f %.0f\n", s.npal, moved, swapped, (double)s.light_angle[0], (double)s.light_angle[1]);
        }
        for (u32 t = 0; png && t < s.rm.nt; t++) {
            snprintf(path, sizeof path, "%s/%s_tex%02u.png", png, kStage[gk], t);
            write_png(path, s.rm.t[t].rgba, s.rm.t[t].w, s.rm.t[t].h);
        }
        if (png && s.wallpaper.rgba) {
            snprintf(path, sizeof path, "%s/wallpaper_%s.png", png, kStage[gk]);
            write_png(path, s.wallpaper.rgba, s.wallpaper.w, s.wallpaper.h);
        }
        ssb64_stage_model_free(&s);
    }
    ssb64_rom_close();
    return fails ? 1 : 0;
}

