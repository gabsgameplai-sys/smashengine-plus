// ultmodeltool — headless check of the Ultimate render-side importer (ult_model.h): imports every
// fighter's body model (every costume with --costumes), Final Destination's model sets and the UI
// art, prints counts and timings, exits 1 if anything that exists fails to import.
//
//   ultmodeltool [--arc data.arc] [--cache DIR] [--labels DIR] [--png DIR] [--costumes] [--fighter N]
//                [--stage NAME] [--no-art] [--quiet] [--meshes [MOTION]] [--cache-dir DIR] [--no-cache]
//   ultmodeltool --labels FIGHTER|all [--png DIR] [--regions] [--cells]   (or --labels-of; --labels DIR is still the label
//                lists' folder; --cells: every island's clusters with their label and costume 0's colour there)
//                the texture labels (ult_skin.h, FRONTEND §3.18): built if the import cache hasn't them, then a
//                summary per fighter (textures, islands, regions, and per label its area and variation profile:
//                costumes changed/compared, hue offset range, median and largest dE, exotic hues,
//                the most different costumes); --png DIR writes DIR/<fighter>/<texture>_labels.png (the labels
//                over costume 0's texture), _islands.png (UV islands, shaded per colour cluster) and legend.png
//
// --meshes lists each mesh object of costume 0: its visibility key, default draw flag, whether it shows at
// rest (and over MOTION's frames, "special_lw"), its material and its draws' alpha test / blend.
// --png DIR writes (usually outside the repo; extracted game art may be committed in the repo): each imported model's
// textures (DIR/<model folder>/<k>.png) and the art (DIR/art/chara_<k>/<ui name>_<costume>.png).
// The extraction cache and label directories default to ultimatesim's: under the import cache's root
// (sm_cache.h; --cache-dir moves it). The models themselves are not kept in the import cache: an
// Ultimate fighter imports in 30-90 ms from its extracted files, less than reading its decoded
// output (10-40 MB of unindexed vertices and RGBA textures) back from the cache's drive (rm_cache.h
// "When is it worth it"); the UI art goes through it (ui_art.c).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dirent.h>
#include <sys/stat.h>

#include "rm_png.h"
#include "sm_cache.h"
#include "ult_fs.h"
#include "ult_fighter.h"
#include "ult_game.h"
#include "ult_model.h"
#include "ult_effmodel.h"
#include "ult_skin.h"
#include "skinedit.h"
#include "skinlabel.h"
#include <time.h>

static bool s_quiet;
static bool s_regions;         // --regions: --labels lists every region
static bool s_cells;           // --cells: --labels lists every island's clusters (what [[region]] overrides name)
static const char *s_meshes;   // --meshes: "" or a motion kind

static void list_meshes(UltFighterModel *fm)
{
    u32 nm = fm->m.nmesh, parts[1024];
    if (nm > 1024) return;
    u8 rest[1024] = { 0 };
    u32 n = ult_fighter_model_parts(fm, -1, 0.0F, 0.0F, parts);
    for (u32 k = 0; k < n; k++)
        for (u32 i = 0; i < nm; i++)
            if (fm->m.mesh[i].part == (s32)parts[k]) rest[i] = 1;
    for (u32 i = 0; i < nm; i++) {
        const UltModelMesh *me = &fm->m.mesh[i];
        u32 fl = 0;
        if (me->part >= 0) {
            const RmPart *pt = &fm->m.rm.p[me->part];
            for (u32 d = 0; d < pt->ndraws; d++) fl |= fm->m.rm.d[pt->first_draw + d].flags;
        }
        printf("    %-44s vis %-28s draw %u rest %u %-28s%s%s\n", me->name, me->vis, me->draw, rest[i], me->mat,
               fl & RM_ALPHA_TEST ? " test" : "", fl & RM_BLEND ? " blend" : "");
    }
    printf("  %u helper-bone constraints\n", fm->m.ncon);
    s32 mi = s_meshes[0] ? ult_fighter_model_motion(fm, s_meshes) : -1;
    f32 len = mi >= 0 ? ult_fighter_motion_length(fm, mi) : 0.0F;
    if (s_meshes[0]) printf("  %s: motion %d, %.0f frames\n", s_meshes, (int)mi, (double)len);
    // ULTMT_BONES=Name,Name..: those joints' places and axes (in the model's space) at every 5th frame of the motion (which
    // joints a layer moves, a held tool's grip; Steve's move_have_weapon)
    const char *bl = getenv("ULTMT_BONES");
    static RmMtx34 bw[1024];
    for (f32 f = 0.0F; bl && fm->m.nbones <= 1024 && f <= len; f += 5.0F) {   // (no motion: the rest pose)
        if (mi < 0) ult_model_rest_world(&fm->m, bw);
        else if (!ult_fighter_demo_pose(fm, mi, f, 0.0F, bw)) break;
        for (u32 b = 0; b < fm->m.nbones; b++) {
            const char *nm_ = fm->m.bone[b].name, *p = strstr(bl, nm_);
            size_t k = strlen(nm_);
            if (!p || (p != bl && p[-1] != ',') || (p[k] && p[k] != ',')) continue;
            const RmMtx34 *w = &bw[b];
            printf("    f%3.0f %-10s at (%6.2f %6.2f %6.2f) x (%5.2f %5.2f %5.2f) y (%5.2f %5.2f %5.2f) z (%5.2f %5.2f %5.2f)\n", (double)f, nm_,
                   (double)w->m[0][3], (double)w->m[1][3], (double)w->m[2][3], (double)w->m[0][0], (double)w->m[1][0], (double)w->m[2][0],
                   (double)w->m[0][1], (double)w->m[1][1], (double)w->m[2][1], (double)w->m[0][2], (double)w->m[1][2], (double)w->m[2][2]);
        }
    }
    for (f32 f = 0.0F; mi >= 0 && f <= len; f += 5.0F) {
        u8 cur[1024] = { 0 };
        n = ult_fighter_model_parts(fm, mi, f, 0.0F, parts);
        for (u32 k = 0; k < n; k++)
            for (u32 i = 0; i < nm; i++)
                if (fm->m.mesh[i].part == (s32)parts[k]) cur[i] = 1;
        printf("    f%3.0f:", (double)f);
        for (u32 i = 0; i < nm; i++)
            if (cur[i] != rest[i]) printf(" %c%s", cur[i] ? '+' : '-', fm->m.mesh[i].name);
        printf("\n");
    }
}

static void write_textures(const char *png, const UltModel *m)
{
    char dir[512], path[640];
    snprintf(dir, sizeof dir, "%s/%s", png, m->dir);
    rm_mkdirs(dir);
    for (u32 t = 0; t < m->rm.nt; t++) {
        snprintf(path, sizeof path, "%s/%02u.png", dir, t);
        rm_write_png(path, m->rm.t[t].rgba, m->rm.t[t].w, m->rm.t[t].h);
    }
}

static void print_stats(const char *what, const UltModelStats *s, f32 ms)
{
    if (s_quiet) return;
    printf("  %-34s %4u meshes %6u verts %6u tris %3u tex (%u missing, %u bad, %.0f ms) %4u slots (max %u bones%s) "
           "%u parented %u test %u blend %u late %u nomat %.1f ms\n",
           what, s->meshes, s->verts, s->tris, s->textures, s->tex_missing, s->tex_failed, s->tex_ms, s->slots, s->max_infl,
           s->over4 ? ", >4 cut" : "", s->parented, s->alpha_test, s->blend, s->xlu_pass, s->no_mat, ms);
}

// --- --labels: the texture labels (ult_skin.h) ----------------------------------------------------------------

static void label_rgb(const SkTaxonomy *t, u8 id, u8 out[3]) { sk_label_rgb(t, id, out); }

static void print_profile(const char *what, const SkProfile *p)
{
    if (!p->n) {
        printf(" %s -", what);
        return;
    }
    printf(" %s %u/%u", what, p->changed, p->n);
    if (p->changed)
        printf(" hue %+d..%+d dE %.2f max %.2f exotic %u", p->hmin * 2, p->hmax * 2, p->de_med / 256.0, p->de_max / 256.0, p->exotic);
}

// One fighter's labels: the summary, and with png the overlays (the label map over costume 0's texture, the
// islands). Returns 0, or 1 when the labels couldn't be built.
static int labels_one(const char *name, const char *png, f64 *area_by_group, u32 *ntex, u32 *nfighters)
{
    char err[256] = "";
    const SkTaxonomy *t = sk_taxonomy();
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    SkLabels *l = ult_skin_fighter(name, true, true, err, sizeof err);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    f64 ms = (f64)(t1.tv_sec - t0.tv_sec) * 1000.0 + (f64)(t1.tv_nsec - t0.tv_nsec) / 1e6;
    if (!l) {
        printf("%-14s FAILED: %s\n", name, err);
        return 1;
    }
    u64 total = 0;
    for (u32 lb = 1; lb < SK_MAX_LABELS; lb++) total += l->lp[lb].area;
    printf("%s: %s%s%s%s, %u costumes, %u textures, %u regions (%.0f ms)\n", name, kSkSpeciesNames[l->species.kind],
           l->species.skin && l->species.kind >= SK_CREATURE ? " +skin" : "", l->species.body ? " " : "",
           l->species.body ? sk_label_name(t, l->species.body) : "", l->ncost, l->ntex, l->nreg, ms);
    for (u32 i = 0; i < l->ntex; i++) {
        const SkTexMap *m = &l->tex[i];
        u32 rlo = 999, rhi = 0;
        for (u32 r = 1; r <= l->nreg; r++)
            if (l->reg[r].tex == i) rlo = r < rlo ? r : rlo, rhi = r;
        printf("  texture %-34s %4ux%-4u %4u islands  regions %u..%u\n", m->name, m->w, m->h, m->nislands, rlo == 999 ? 0 : rlo, rhi);
    }
    printf("  label               area   changed/n, hue range, median and max dE, exotic | most different\n");
    for (u32 lb = 1; lb < SK_MAX_LABELS; lb++) {
        const SkLabelProfile *p = &l->lp[lb];
        if (!p->area) continue;
        u32 nr = 0;
        for (u32 r = 1; r <= l->nreg; r++) nr += l->reg[r].label == lb;
        printf("  %-18s %5.1f%% %2u reg", sk_label_name(t, (u8)lb), total ? 100.0 * (f64)p->area / (f64)total : 0.0, nr);
        print_profile("off", &p->off);
        printf(" |");
        for (int s = 0; s < 3; s++)
            if (p->top[s] >= 0) printf(" c%02d %.2f", p->top[s], p->top_de[s] / 256.0);
        printf("\n");
        if (area_by_group && total) area_by_group[lb] += (f64)p->area / (f64)total;
    }
    if (s_regions) {   // --regions: every region (what an override names: its texture, island and cluster)
        static const char *const kZone[SK_NZONES] = { "-", "head", "torso", "arm", "hand", "leg", "foot", "tail", "wing", "cape", "prop" };
        for (u32 r = 1; r <= l->nreg; r++) {
            const SkRegion *g = &l->reg[r];
            printf("  region %3u %-18s %-30s island %4u cluster %u %7u texels zone %-5s L %.2f C %.3f h %3.0f%s%s", r, sk_label_name(t, g->label),
                   g->tex < l->ntex ? l->tex[g->tex].name : "?", g->island, g->cluster, g->area, g->zone < SK_NZONES ? kZone[g->zone] : "?",
                   (double)g->lab[0], (double)sk_chroma(g->lab[1], g->lab[2]), (double)sk_hue(g->lab[1], g->lab[2]),
                   g->flags & SK_REG_MERGED ? " merged" : "", g->flags & SK_REG_OVERRIDE ? " override" : "");
            print_profile("off", &g->off);
            printf("\n");
        }
    }
    {   // costume 0 as the renderer sees it: its albedo textures matched to the labels (ult_skin_attach)
        UltModel cm;
        char dir[160], e2[256] = "";
        snprintf(dir, sizeof dir, "fighter/%s/model/body/c00", name);
        if (ult_model_import(ult_loader()->fs, dir, NULL, &cm, e2, sizeof e2)) {
            UltSkin *sk = ult_skin_attach(&cm, name, 0, 0, false, e2, sizeof e2);
            u32 present = 0;
            for (u32 r = 1; sk && r <= sk->lab.nreg; r++) present += sk->count[r] != 0;
            printf("  c00 drawn: %u albedo textures matched, %u labelled alone, %u unlabelled; %u of %u regions present%s%s\n",
                   sk ? sk->matched : 0, sk ? sk->alone : 0, sk ? sk->unlabelled : 0, present, sk ? sk->lab.nreg : 0, sk ? "" : " -- ", sk ? "" : e2);
            if (s_regions && sk) {
                for (u32 i = 0; i < sk->nmaps; i++) printf("    map %u: texture %s %ux%u\n", i, cm.texname[sk->map[i].tex], sk->map[i].map.w, sk->map[i].map.h);
                for (u32 r = 1; r <= sk->lab.nreg; r++)
                    if (sk->count[r])
                        printf("    present %u %s: %u samples, L %.2f C %.3f\n", r, sk_label_name(t, sk->lab.reg[r].label), sk->count[r], (double)sk->mean[r][0],
                               (double)sk_chroma(sk->mean[r][1], sk->mean[r][2]));
            }
            ult_skin_free(sk);
            ult_model_free(&cm);
        }
    }
    if (s_cells) {   // --cells: each island's clusters (an override's [[region]] key), costume 0's colour there
        UltModel cm;
        char dir[160], e2[256] = "";
        snprintf(dir, sizeof dir, "fighter/%s/model/body/c00", name);
        bool have = ult_model_import(ult_loader()->fs, dir, NULL, &cm, e2, sizeof e2);
        SkCells cells;
        sk_cells_build(&cells, l);
        for (u32 k = 0; k < l->ntex; k++) {
            const SkTexMap *mp = &l->tex[k];
            const RmTexture *tx = NULL;
            for (u32 q = 0; have && q < cm.ntexname && q < cm.rm.nt; q++)
                if (!strcmp(cm.texname[q], mp->name)) tx = &cm.rm.t[q];
            u32 nc = cells.t[k].ncells;
            f64 (*sum)[4] = calloc(nc ? nc : 1, sizeof *sum);
            for (u32 y = 0; tx && mp->island && y < mp->h; y++)
                for (u32 x = 0; x < mp->w; x++) {
                    u32 p = y * mp->w + x, is = mp->island[p], cl = mp->cluster[p];
                    if (!is || cl >= SK_MAX_CLUSTERS) continue;
                    u32 sx = (u32)(((u64)x * 2 + 1) * tx->w / (2u * mp->w)), sy = (u32)(((u64)y * 2 + 1) * tx->h / (2u * mp->h));
                    f32 lab[3];
                    sk_srgb8_to_oklab(tx->rgba + ((size_t)sy * tx->w + sx) * 4, lab);
                    f64 *a = sum[SK_CELL(is, cl)];
                    a[0] += lab[0], a[1] += lab[1], a[2] += lab[2], a[3] += 1.0;
                }
            for (u32 ci = 0; ci < nc; ci++) {
                if (!cells.t[k].area[ci]) continue;
                const f64 *a = sum[ci];
                f32 L = a[3] > 0 ? (f32)(a[0] / a[3]) : 0, A = a[3] > 0 ? (f32)(a[1] / a[3]) : 0, B = a[3] > 0 ? (f32)(a[2] / a[3]) : 0;
                printf("  cell %-30s island %4u cluster %u %7u texels region %3u %-18s c00 L %.2f C %.3f h %3.0f\n", mp->name,
                       ci / SK_MAX_CLUSTERS, ci % SK_MAX_CLUSTERS, cells.t[k].area[ci], cells.t[k].region[ci], sk_label_name(t, cells.t[k].base[ci]),
                       (double)L, (double)sk_chroma(A, B), (double)sk_hue(A, B));
            }
            free(sum);
        }
        sk_cells_free(&cells);
        if (have) ult_model_free(&cm);
    }
    if (ntex) *ntex += l->ntex;
    if (nfighters) *nfighters += 1;
    if (png) {
        // costume 0's textures by name, for the overlay
        UltModel m;
        char dir[160];
        snprintf(dir, sizeof dir, "fighter/%s/model/body/c00", name);
        bool have = ult_model_import(ult_loader()->fs, dir, NULL, &m, err, sizeof err);
        char od[600];
        snprintf(od, sizeof od, "%s/%s", png, name);
        rm_mkdirs(od);
        for (u32 i = 0; i < l->ntex; i++) {
            const SkTexMap *mp = &l->tex[i];
            const RmTexture *tx = NULL;
            for (u32 k = 0; have && k < m.ntexname && k < m.rm.nt; k++)
                if (!strcmp(m.texname[k], mp->name)) tx = &m.rm.t[k];
            u32 n = (u32)mp->w * mp->h;
            u8 *ov = malloc((size_t)n * 8), *isl = malloc((size_t)n * 4);   // ov: the texture, then the labels beside it
            for (u32 y = 0; y < mp->h; y++)
                for (u32 x = 0; x < mp->w; x++) {
                    u32 p = y * mp->w + x, q = y * mp->w * 2 + x;
                    u8 base[3] = { 32, 32, 32 };
                    if (tx) {
                        u32 sx = (u32)(((u64)x * 2 + 1) * tx->w / (2u * mp->w)), sy = (u32)(((u64)y * 2 + 1) * tx->h / (2u * mp->h));
                        memcpy(base, tx->rgba + ((size_t)sy * tx->w + sx) * 4, 3);
                    }
                    u8 lc[3];
                    u8 r = mp->ids[p];
                    if (r) label_rgb(t, l->reg[r].label, lc);
                    u32 lum = ((u32)base[0] * 3 + (u32)base[1] * 6 + base[2]) / 10;   // the label, shaded a little by the texture
                    for (int k = 0; k < 3; k++) ov[q * 4 + k] = base[k], ov[(q + mp->w) * 4 + k] = r ? (u8)((lc[k] * 3 + lum) / 4) : (u8)(lum / 4);
                    ov[q * 4 + 3] = ov[(q + mp->w) * 4 + 3] = 255;
                    u32 is = mp->island ? mp->island[p] : 0, c = mp->cluster ? mp->cluster[p] : 0;
                    u32 hh = is ? (is * 2654435761u) ^ (c * 40503u) : 0;
                    isl[p * 4 + 0] = is ? (u8)(64 + (hh & 127)) : 0, isl[p * 4 + 1] = is ? (u8)(64 + ((hh >> 8) & 127)) : 0;
                    isl[p * 4 + 2] = is ? (u8)(64 + ((hh >> 16) & 127)) : 0, isl[p * 4 + 3] = 255;
                }
            char path[800];
            snprintf(path, sizeof path, "%s/%s_labels.png", od, mp->name);
            rm_write_png(path, ov, mp->w * 2u, mp->h);
            snprintf(path, sizeof path, "%s/%s_islands.png", od, mp->name);
            rm_write_png(path, isl, mp->w, mp->h);
            free(ov), free(isl);
        }
        // the palette of the labels it uses
        u32 nl = 0;
        u8 used[SK_MAX_LABELS] = { 0 };
        for (u32 r = 1; r <= l->nreg; r++)
            if (!used[l->reg[r].label]) used[l->reg[r].label] = 1, nl++;
        u8 *leg = calloc((size_t)nl * 16 * 64 * 4, 1);
        u32 row = 0;
        printf("  overlay colours:");
        for (u32 lb = 1; lb < SK_MAX_LABELS; lb++) {
            if (!used[lb]) continue;
            u8 c[3];
            label_rgb(t, (u8)lb, c);
            printf(" %s=#%02x%02x%02x", sk_label_name(t, (u8)lb), c[0], c[1], c[2]);
            for (u32 y = 0; y < 16; y++)
                for (u32 x = 0; x < 64; x++) memcpy(leg + (((size_t)(row * 16 + y)) * 64 + x) * 4, c, 3), leg[(((size_t)(row * 16 + y)) * 64 + x) * 4 + 3] = 255;
            row++;
        }
        printf("\n  wrote %s/*_labels.png, *_islands.png\n", od);
        if (nl) {
            char path[800];
            snprintf(path, sizeof path, "%s/legend.png", od);
            rm_write_png(path, leg, 64, nl * 16);
        }
        free(leg);
        if (have) ult_model_free(&m);
    }
    ult_skin_labels_free(l);
    return 0;
}

static int labels_mode(const char *which, const char *png)
{
    const UltGame *g = ult_loader();
    const SkTaxonomy *t = sk_taxonomy();
    if (!t) {
        fprintf(stderr, "ultmodeltool: no data/skins/labels.toml\n");
        return 1;
    }
    f64 area[SK_MAX_LABELS] = { 0 };
    u32 ntex = 0, nf = 0, failed = 0;
    for (u32 k = 0; k < ult_game_nkinds(g); k++) {
        const char *name = ult_game_kind_name(g, k);
        if (!name || (strcmp(which, "all") && strcmp(which, name))) continue;
        char path[160];
        snprintf(path, sizeof path, "fighter/%s/model/body/c00/model.numdlb", name);
        const char *req[1] = { path };
        if (!ult_fs_fetch(g->fs, req, 1)) continue;
        failed += labels_one(name, png, area, &ntex, &nf);
    }
    if (nf > 1) {
        printf("ultmodeltool --labels: %u fighters (%u failed), %u textures; mean area share per label:\n", nf, failed, ntex);
        for (u32 lb = 1; lb < SK_MAX_LABELS; lb++)
            if (area[lb] > 0.0) printf("  %-20s %5.1f%%\n", sk_label_name(t, (u8)lb), 100.0 * area[lb] / nf);
    }
    return failed ? 1 : 0;
}

// --effect-model DIR...: import effect model folders (ult_effmodel.h) and print what the player reads: parts, frames, the bound visibility and
// material tracks, and each mesh's material.
static int effect_models(char **dirs, int n)
{
    int failed = 0;
    for (int i = 0; i < n; i++) {
        UltEffModel em;
        char err[256];
        if (!ult_effmodel_load(dirs[i], &em, err, sizeof err)) {
            printf("%s FAILED: %s\n", dirs[i], err);
            failed++;
            continue;
        }
        printf("%s: %u bones, %u meshes, %u parts, %u frames, clip %s, vis tracks %u, material tracks %u (%u parts), bounds (%.1f %.1f %.1f) .. (%.1f %.1f %.1f)\n",
               dirs[i], em.m.nbones, em.m.nmesh, em.nparts, em.frames, em.pal ? "moves" : "rest", em.vis_tracks, em.mat_tracks, em.nmat, em.m.bmin.x, em.m.bmin.y,
               em.m.bmin.z, em.m.bmax.x, em.m.bmax.y, em.m.bmax.z);
        if (!s_quiet)
            for (u32 k = 0; k < em.m.nbones; k++)
                printf("  bone %-32s parent %3d billboard %u\n", em.m.bone[k].name, em.m.bone[k].parent, em.m.bone[k].bb);
        if (!s_quiet)
            for (u32 k = 0; k < em.m.nmesh; k++)
                printf("  mesh %-32s part %3d draw %u mat %s\n", em.m.mesh[k].name, em.m.mesh[k].part, em.m.mesh[k].draw, em.m.mesh[k].mat);
        if (!s_quiet)
            for (u32 k = 0; k < em.ntrack; k++) {
                printf("  track %s CV%u %u frames:", em.track[k].node, em.track[k].vec, em.track[k].frames);
                for (u32 f = 0; f < em.track[k].frames; f += em.track[k].frames / 5 + 1) {
                    f32 c[4];
                    ult_matanim_at(&em.track[k], (f32)f, c);
                    printf(" f%u(%.2f %.2f %.2f %.2f)", f, c[0], c[1], c[2], c[3]);
                }
                printf("\n");
            }
        ult_effmodel_free(&em);
    }
    return failed ? 1 : 0;
}

int main(int argc, char **argv)
{
    const char *arc = getenv("ULT_ARC"), *cache = NULL, *labels = NULL;
    const char *png = NULL, *only = NULL, *stage = "fd";
    bool costumes = false, art = true, stage_given = false;
    const char *labels_of = NULL;
    int effm = 0;
    for (int i = 1; i < argc; i++) {
        if (sm_cache_arg(argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--arc") && i + 1 < argc) arc = argv[++i];
        else if (!strcmp(argv[i], "--cache") && i + 1 < argc) cache = argv[++i];
        else if (!strcmp(argv[i], "--labels") && i + 1 < argc) {
            // a directory: the community label lists (as every Ultimate tool takes it); a fighter or "all": the
            // texture labels (--labels-of)
            struct stat st;
            const char *a = argv[++i];
            if (strchr(a, '/') || (stat(a, &st) == 0 && S_ISDIR(st.st_mode))) labels = a;
            else labels_of = a;
        }
        else if (!strcmp(argv[i], "--png") && i + 1 < argc) png = argv[++i];
        else if (!strcmp(argv[i], "--fighter") && i + 1 < argc) only = argv[++i];
        else if (!strcmp(argv[i], "--stage") && i + 1 < argc) stage = argv[++i], stage_given = true;
        else if (!strcmp(argv[i], "--costumes")) costumes = true;
        else if (!strcmp(argv[i], "--no-art")) art = false;
        else if (!strcmp(argv[i], "--quiet")) s_quiet = true;
        else if (!strcmp(argv[i], "--meshes")) s_meshes = i + 1 < argc && argv[i + 1][0] != '-' ? argv[++i] : "";
        else if (!strcmp(argv[i], "--labels-of") && i + 1 < argc) labels_of = argv[++i];
        else if (!strcmp(argv[i], "--effect-model") && i + 1 < argc) {   // (the rest of the arguments are folders)
            effm = i + 1;
            break;
        }
        else if (!strcmp(argv[i], "--regions")) s_regions = true;
        else if (!strcmp(argv[i], "--cells")) s_cells = true;
        else {
            fputs("usage: ultmodeltool [--arc data.arc] [--cache DIR] [--labels DIR] [--png DIR] [--costumes] [--fighter N]\n"
                  "                    [--stage NAME] [--no-art] [--quiet] [--meshes [MOTION]] " SM_CACHE_USAGE "\n",
                  stderr);
            return 2;
        }
    }
    if (!cache) cache = sm_cache_default_dir(0, "ultimate/arc");
    if (!labels) labels = sm_cache_default_dir(1, "ultimate/labels");
    char err[256];
    if (ult_open(arc, cache, labels, err, sizeof err)) {
        fprintf(stderr, "ultmodeltool: %s\n", err);
        return 1;
    }
    if (labels_of) return labels_mode(labels_of, png);
    if (effm) return effect_models(argv + effm, argc - effm);
    const UltGame *g = ult_loader();
    if (only && (strchr(only, '/') || !strncmp(only, "item:", 5))) {   // an article's or an item's model ("pickel/sword", "item:pickelbomb")
        UltFighterModel fm;
        if (!ult_fighter_model_load(&fm, only, 0, err, sizeof err)) {
            printf("%s FAILED: %s\n", only, err);
            return 1;
        }
        char what[96];
        snprintf(what, sizeof what, "%s (%u bones, %u meshes)", only, fm.m.nbones, fm.m.nmesh);
        print_stats(what, &fm.m.st, fm.load_ms);
        printf("  bounds (%.2f %.2f %.2f) .. (%.2f %.2f %.2f)\n", fm.m.bmin.x, fm.m.bmin.y, fm.m.bmin.z, fm.m.bmax.x, fm.m.bmax.y, fm.m.bmax.z);
        for (u32 b = 0; b < fm.m.nbones; b++)
            printf("  bone %u %s parent %d at (%.2f %.2f %.2f)\n", b, fm.m.bone[b].name, fm.m.bone[b].parent, fm.m.bone[b].bind.m[0][3],
                   fm.m.bone[b].bind.m[1][3], fm.m.bone[b].bind.m[2][3]);
        if (s_meshes) list_meshes(&fm);
        if (png) write_textures(png, &fm.m);
        ult_fighter_model_free(&fm);
        return 0;
    }
    u32 nk = ult_game_nkinds(g), fighters = 0, models = 0, failed = 0, skipped = 0, arts = 0, art_failed = 0;
    f32 total_ms = 0.0F, max_ms = 0.0F;
    UltModelStats sum;
    memset(&sum, 0, sizeof sum);
    for (u32 k = 0; k < nk; k++) {
        const char *name = ult_game_kind_name(g, k);
        if (!name) continue;
        if (only) {
            bool num = *only && strspn(only, "0123456789") == strlen(only);
            if (num ? (u32)atoi(only) != k : strcmp(only, name) != 0) continue;
        }
        // a fighter kind without a body model of its own (helpers of other fighters) is skipped
        char path[160];
        snprintf(path, sizeof path, "fighter/%s/model/body/c00/model.numdlb", name);
        const char *req[1] = { path };
        if (!ult_fs_fetch(g->fs, req, 1)) {
            if (!s_quiet) printf("%-14s no body model (skipped)\n", name);
            skipped++;
            continue;
        }
        fighters++;
        for (s32 c = 0; c < (costumes ? ULT_COSTUMES : 1); c++) {
            UltFighterModel fm;
            if (!ult_fighter_model_load(&fm, name, c, err, sizeof err)) {
                printf("%-14s c%02d FAILED: %s\n", name, (int)c, err);
                failed++;
                continue;
            }
            models++;
            total_ms += fm.load_ms;
            if (fm.load_ms > max_ms) max_ms = fm.load_ms;
            char what[96];
            u32 parts[1024];
            u32 vis = fm.m.nmesh <= 1024 ? ult_fighter_model_parts(&fm, -1, 0.0F, 0.0F, parts) : 0;
            snprintf(what, sizeof what, "%s c%02d (%u bones, %u/%u shown, %.1f MB)", name, (int)c, fm.m.nbones, vis, fm.m.nmesh,
                     (double)rm_bytes(&fm.m.rm) / 1048576.0);
            print_stats(what, &fm.m.st, fm.load_ms);
            if (s_meshes && c == 0) list_meshes(&fm);
            const UltModelStats *s = &fm.m.st;
            sum.meshes += s->meshes, sum.verts += s->verts, sum.tris += s->tris, sum.textures += s->textures;
            sum.tex_missing += s->tex_missing, sum.tex_failed += s->tex_failed, sum.tex_ms += s->tex_ms;
            if (s->slots > sum.slots) sum.slots = s->slots;
            if (s->max_infl > sum.max_infl) sum.max_infl = s->max_infl;
            if (fm.m.skin.nslots > RM_MAX_BONES) {
                printf("%-14s c%02d FAILED: %u palette slots > RM_MAX_BONES %d\n", name, (int)c, fm.m.skin.nslots, RM_MAX_BONES);
                failed++;
            }
            if (png) write_textures(png, &fm.m);
            ult_fighter_model_free(&fm);
        }
        const char *ui = ult_ui_name(name);
        bool selectable = true;   // has select-screen art (chara_0); the CPU-only Mii enemies have stock icons only
        for (s32 kind = 0; art && ui && kind < ULT_ART_KINDS; kind++) {
            RmImage im;
            if (!ult_art_load(ui, kind, 0, &im, err, sizeof err)) {
                if (kind == ULT_ART_CSS_ICON) selectable = false;
                // chara_0..3 are expected of every selectable fighter, the stock icon of every one
                if (kind == ULT_ART_STOCK || (selectable && kind <= ULT_ART_RENDER)) {
                    printf("%-14s art chara_%d: %s\n", name, (int)kind, err);
                    art_failed++;
                }
                continue;
            }
            arts++;
            if (png) {
                char dir[512], p[640];
                snprintf(dir, sizeof dir, "%s/art/chara_%d", png, (int)kind);
                rm_mkdirs(dir);
                snprintf(p, sizeof p, "%s/%s_00.png", dir, ui);
                rm_write_png(p, im.rgba, im.w, im.h);
            }
            rm_image_free(&im);
        }
    }
    if (stage && *stage && (!only || stage_given)) {
        UltStageModel sm;
        if (!ult_stage_model_load(&sm, stage, err, sizeof err)) {
            printf("stage %s FAILED: %s\n", stage, err);
            failed++;
        } else {
            if (!s_quiet) printf("stage %s: %u sets, %.1f ms\n", stage, sm.nsets, sm.load_ms);
            for (u32 i = 0; i < sm.nsets; i++) {
                print_stats(sm.set[i].dir + (strlen(sm.set[i].dir) > 34 ? strlen(sm.set[i].dir) - 34 : 0), &sm.set[i].st,
                            sm.set[i].st.ms);
                if (sm.set[i].skin.nslots > RM_MAX_BONES) {
                    printf("stage %s FAILED: %u palette slots > %d\n", stage, sm.set[i].skin.nslots, RM_MAX_BONES);
                    failed++;
                }
                if (png) write_textures(png, &sm.set[i]);
            }
            ult_stage_model_free(&sm);
        }
    }
    u32 nc, ne;
    ult_fs_stats(g->fs, &nc, &ne);
    printf("ultmodeltool: %u fighters (%u skipped), %u models, %u failed; %u meshes %u verts %u tris, %u textures "
           "(%u missing, %u undecodable, %.0f ms decoding); most slots %u, most bones on a vertex %u; %u art images "
           "(%u missing); %.0f ms importing (max %.0f ms); files: %u cache, %u extracted\n",
           fighters, skipped, models, failed, sum.meshes, sum.verts, sum.tris, sum.textures, sum.tex_missing, sum.tex_failed,
           sum.tex_ms, sum.slots, sum.max_infl, arts, art_failed, total_ms, max_ms, nc, ne);
    return failed || art_failed ? 1 : 0;
}
