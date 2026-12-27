// brawlefls — prints the EFLS id tables of Brawl's effect files, for tools/fxdiff.py (graphic id -> effect name).
//   brawlefls GAME [FILE...]    FILE = 0 (effect/ef_common.pac) or ftKind + 1 (the fighter's ef file in Fit<Name>.pac);
//                              default: all of them. One line per entry: "<file> <index> <name> <model>" (model: the
//                              EFLS entry's brres index, -1 for none). Names are the REFF emitter names.
// A graphic id is file << 16 | index (claim brawl.fx.file-id). Presentation-side data only; nothing here reaches a World.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_arc.h"
#include "brawl_disc.h"
#include "brawl_fighters.h"
#include "brawl_mdl0.h"
#include "brawl_reff.h"

static int g_survey, g_models;

// --survey: one row per REFF emitter reachable from an EFLS entry (through child curves):
//   E file emitter_index emitter_name | efls names (first 3, count) | ptype assist dir axis | blend src dst flags | form | tex0 | curves "type:kind,..." (particle + emitter tracks)
static void survey(s32 file, const BrfFile *f)
{
    u32 n = f->nem;
    u8 *reach = calloc(n ? n : 1, 1);
    u32 *ew = calloc(n ? n : 1, 3 * sizeof(u32));
    char (*en)[3][48] = calloc(n ? n : 1, sizeof *en);
    u32 *cnt = calloc(n ? n : 1, sizeof(u32));
    s32 *stk = malloc((n + 1) * sizeof(s32));
    for (u32 i = 0; i < f->nefls; i++) {
        s32 root = f->efls[i].emitter;
        if (root < 0) continue;
        memset(reach, 0, n);
        u32 sp = 0;
        stk[sp++] = root, reach[root] = 1;
        while (sp) {
            s32 e = stk[--sp];
            const BrfEmitter *em = &f->em[e];
            for (int t = 0; t < em->nptcl + em->nemit; t++) {
                const BrfCurve *c = t < em->nptcl ? &em->ptcl[t] : &em->emit[t - em->nptcl];
                if (c->type != 5) continue;
                for (int k = 0; k < c->nnames; k++) {
                    s32 q = c->name[k];
                    if (q >= 0 && (u32)q < n && !reach[q]) reach[q] = 1, stk[sp++] = q;
                }
            }
        }
        for (u32 e = 0; e < n; e++)
            if (reach[e]) {
                if (cnt[e] < 3) snprintf(en[e][cnt[e]], 48, "%s", f->efls[i].name);
                cnt[e]++;
            }
    }
    if (g_survey > 1)   // the textures: format, size and what the decoded alpha / colour look like (an intensity format should give alpha = intensity)
        for (u32 t = 0; t < f->ntex; t++) {
            const BrfTex *tx = &f->tex[t];
            u64 sa = 0, sr = 0, cnt = (u64)tx->w * tx->h;
            u8 amin = 255;
            for (u64 k = 0; tx->rgba && k < cnt; k++) {
                sa += tx->rgba[k * 4 + 3], sr += tx->rgba[k * 4];
                if (tx->rgba[k * 4 + 3] < amin) amin = tx->rgba[k * 4 + 3];
            }
            printf("T %d %s %ux%u fmt %u alpha min %u mean %u rgb mean %u\n", (int)file, tx->name, tx->w, tx->h, tx->fmt, amin, cnt ? (unsigned)(sa / cnt) : 0u, cnt ? (unsigned)(sr / cnt) : 0u);
        }
    for (u32 e = 0; e < n; e++) {
        const BrfEmitter *em = &f->em[e];
        const u8 *ds = brf_draw(em);
        printf("E %d %u %s | ", (int)file, e, em->name);
        for (u32 k = 0; k < 3 && k < cnt[e]; k++) printf("%s%s", k ? "," : "", en[e][k]);
        printf(" x%u | %u %u %u %u | %u %u %u 0x%x | %u | %s | ", cnt[e], ds[0xa0], ds[0xa1], ds[0xa2], ds[0xa3], ds[0x59], ds[0x5a], ds[0x5b],
               brf_u16(ds), brf_u32(em->desc + 4) & 0xFF, em->texname[0][0] ? em->texname[0] : "-");
        for (int t = 0; t < em->nptcl + em->nemit; t++) {
            const BrfCurve *c = t < em->nptcl ? &em->ptcl[t] : &em->emit[t - em->nptcl];
            printf("%s%s%u:%u", t ? "," : "", t < em->nptcl ? "p" : "e", c->type, c->kind);
            if (c->type == 3 && c->kind >= 34 && c->kind <= 39) printf("/%u", c->info_size);
        }
        if (g_survey > 1) {
            printf(" | tex %s %s %s | ind", em->texname[0], em->texname[1], em->texname[2]);
            for (int k = 0; k < 6; k++) printf(" %.3f", (double)brf_f32(ds + 0x84 + 4 * k));
            printf(" exp %d | tev", (int)(s8)ds[0x9c]);
            for (int k = 0; k < 3; k++) {
                const u8 *ca = ds + 8 + 4 * k, *aa = ds + 0x2c + 4 * k;
                printf(" [%u %u %u %u / %u %u %u %u]", ca[0], ca[1], ca[2], ca[3], aa[0], aa[1], aa[2], aa[3]);
            }
        }
        printf(" | btype %u | light %u %u %u,%u,%u,%u %u,%u,%u,%u r %.1f ind %u numtev %u fb %d", ds[0x58], ds[0x6a], ds[0x6b], ds[0x6c], ds[0x6d], ds[0x6e], ds[0x6f],
               ds[0x70], ds[0x71], ds[0x72], ds[0x73], (double)brf_f32(ds + 0x74), ds[0x7], ds[5],
               (em->texname[0][0] == 'F' && em->texname[0][1] == 'B' && !em->texname[0][2]) ? 1 : 0);
        printf("\n");
    }
    free(reach), free(ew), free(en), free(cnt), free(stk);
}


// --models: one row per draw of every effect model (the ARC's type 2 children) with the material's GX blend / z mode as its display list sets them:
//   M file brres efls_names | draw material | blend: none | src dst [sub] [logic N] | z: test/write | xlu
static const char *kBf[8] = { "0", "1", "SRCCLR|DSTCLR", "INVSRC|INVDST", "SRCA", "INVSRCA", "DSTA", "INVDSTA" };
static void models(s32 file, const BrfFile *f, const BrawlArc *ar)
{
    for (int k = 0; k < 96; k++) {
        int c = brawl_arc_find(ar, 2, k);
        if (c < 0) continue;
        u32 sz;
        u8 *own = NULL;
        const u8 *bb = brawl_arc_child_bytes(ar, (u32)c, &sz, &own);
        BrawlBres bres;
        const char *nm;
        u32 msz;
        char err[96] = "";
        if (bb && brawl_bres_open(&bres, bb, sz)) {
            const u8 *mdl = brawl_bres_file(&bres, "3DModels(NW4R)", 0, &nm, &msz);
            BrawlMdl md;
            memset(&md, 0, sizeof md);
            BrawlTexLib *tl = calloc(1, sizeof *tl);
            RmModel rm;
            if (mdl && brawl_mdl_open(&md, &bres, mdl, msz, err, sizeof err)) {
                rm_init(&rm);
                brawl_texlib_add(tl, &bres);
                brawl_mdl_import(&md, &rm, tl);
                char names[160] = "";
                for (u32 i = 0; f && i < f->nefls; i++)
                    if (f->efls[i].brres_a == k && strlen(names) < 120) snprintf(names + strlen(names), sizeof names - strlen(names), "%s%s(%u)", names[0] ? "," : "", f->efls[i].name, i);
                for (u32 d = 0; d < md.ndraws; d++) {
                    u32 b = md.draw[d].pe_blend & 0xFFFFFF, z = md.draw[d].pe_z & 0xFFFFFF;
                    printf("M %d %d %s | %s | ", (int)file, k, names, md.draw[d].mat_name);
                    if (!(md.draw[d].pe_blend >> 24)) printf("unset");
                    else if (!(b & 1)) printf("%s", b & 2 ? "logic" : "off");
                    else printf("src %s dst %s%s", kBf[(b >> 8) & 7], kBf[(b >> 5) & 7], b & 0x800 ? " SUBTRACT" : "");
                    if (b & 2) printf(" logicop %u", (b >> 12) & 15);
                    printf(" | z %s%s", (z & 1) ? "test" : "-", (z & 0x10) ? "+write" : "");
                    printf(" | xlu %u | model ind %u uvo %u mapo %u\n", md.draw[d].xlu, md.st.tev_ind, md.st.uv_overflow, md.st.map_overflow);   // (the model's counts: brawl_vfx.c model_get refuses a model with indirect stages or overflows unless listed)
                }
                brawl_mdl_close(&md);
            }
            free(tl);
        }
        free(own);
    }
}

static void print_arc(s32 file, const u8 *bytes, u32 size)
{
    BrawlArc ar;
    if (!brawl_arc_parse(bytes, size, &ar)) return;
    const u8 *p[3] = { 0 };
    u32 n[3] = { 0 };
    u8 *own[3] = { 0 };
    for (int k = 0; k < 3; k++) {
        int c = brawl_arc_find(&ar, 1, k);
        if (c >= 0) p[k] = brawl_arc_child_bytes(&ar, (u32)c, &n[k], &own[k]);
    }
    BrfFile *f = brf_load(p[0], n[0], p[1], n[1], p[2], n[2]);
    if (f && g_survey) survey(file, f);
    if (g_models) models(file, f, &ar);
    if (f && getenv("EFLS_RAW")) for (u32 i = 0; i < f->nefls; i++) {
        const u8 *r = f->efls_raw + 0x10 + 16 * i;
        printf("raw %d %u:", (int)file, i);
        for (int k = 0; k < 16; k++) printf(" %02x", r[k]);
        u32 ro = ((u32)r[8] << 24) | (r[9] << 16) | (r[10] << 8) | r[11];
        if (ro && ro + 8 < f->efls_size) { printf("  re3d@%x:", ro); for (u32 k = 0; k < 160 && ro + k < f->efls_size; k++) printf(" %02x", f->efls_raw[ro + k]); }
        printf("\n");
    }
    for (u32 i = 0; f && !g_survey && !g_models && i < f->nefls; i++)
        printf("%d %u %s %d\n", (int)file, i, f->efls[i].name[0] ? f->efls[i].name : "-", f->efls[i].brres_a);
    if (f) brf_free(f);
    for (int k = 0; k < 3; k++) free(own[k]);
    brawl_arc_free(&ar);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fputs("usage: brawlefls GAME [FILE...]\n", stderr);
        return 2;
    }
    if (argc > 2 && !strcmp(argv[2], "--models")) {
        g_models = 1;
        argv[2] = argv[1], argv++, argc--;
    }
    if (argc > 2 && !strcmp(argv[2], "--survey")) {
        g_survey = 1;
        if (argc > 3 && !strcmp(argv[3], "-v")) g_survey = 2, argv[3] = argv[1], argv += 2, argc -= 2;
        else argv[2] = argv[1], argv++, argc--;
    }
    char err[512];
    BrawlFs fs = { 0 };
    fs.disc = brawl_disc_open(argv[1], err, sizeof err);
    if (!fs.disc) { fprintf(stderr, "brawlefls: %s\n", err); return 1; }
    // a path ending in .pac (effect/ef_advcommon.pac, effect/enemy/ef_prim.pac): that effect ARC, printed as file -1
    for (int a = 2; a < argc; a++) {
        size_t l = strlen(argv[a]);
        if (l < 4 || strcmp(argv[a] + l - 4, ".pac")) continue;
        u32 n;
        u8 *bb = brawl_fs_read(&fs, argv[a], &n);
        if (bb) print_arc(-1, bb, n), free(bb);
        else fprintf(stderr, "brawlefls: no %s\n", argv[a]);
        argv[a] = "-";
    }
    for (s32 file = 0; file < 64; file++) {
        bool want = argc == 2;
        for (int a = 2; a < argc; a++) want |= atoi(argv[a]) == file && (argv[a][0] != '-');
        if (!want) continue;
        if (file == 0) {
            u32 n;
            u8 *bb = brawl_fs_read(&fs, "effect/ef_common.pac", &n);
            if (bb) print_arc(0, bb, n), free(bb);
            continue;
        }
        const BrawlFighterFiles *ff = NULL;
        for (u32 i = 0; i < sizeof kBrawlFighters / sizeof kBrawlFighters[0]; i++)
            if (kBrawlFighters[i].kind == file - 1) ff = &kBrawlFighters[i];
        if (!ff) continue;
        char path[256];
        snprintf(path, sizeof path, "fighter/%s/Fit%s.pac", ff->dir, ff->pac);
        u32 n;
        u8 *bb = brawl_fs_read(&fs, path, &n);
        BrawlArc a;
        if (bb && brawl_arc_parse(bb, n, &a)) {
            int c = brawl_arc_find(&a, 8, -1);
            if (c >= 0) {
                u32 sz;
                u8 *own = NULL;
                const u8 *eb = brawl_arc_child_bytes(&a, (u32)c, &sz, &own);
                if (eb) print_arc(file, eb, sz);
                free(own);
            }
            brawl_arc_free(&a);
        }
        free(bb);
    }
    return 0;
}
