// brawlmodeltool — import Brawl fighter and stage models and the menu art from the game folder and report
// what came out (render-side importer check, FRONTEND §3.5, §3.6).
//
//   brawlmodeltool [--iso GAME] [--png DIR] [--costumes] [--fighter N] [--stage NAME] [--dump] [--scene FRAME]
//   brawlmodeltool [--iso GAME] --labels NAME|all [--regions]   the texture labels (brawl_skin.h, FRONTEND §3.18)
//   brawlmodeltool [--iso GAME] --stage NAME --nodes MODEL [CLIP|- [F0 F1 ..]]   a stage model's node positions (world, the
//                  model at its file's place) at rest or under CLIP (one of the stage's CHR0s) at the frames given (default 0)
//
// Prints per fighter (costume 0; every costume with --costumes; N is the cache name, "fox") and
// per stage: shapes, parts, draws (blended), stages, triangles, textures, palette slots, the most
// matrices one blend mixes, weighted/rigid shapes, demo motions, the approximations counted, bytes
// and load time, then totals. With --png, writes every model texture and the art (portraits,
// stock icons, character select icons, in-match portraits) under DIR (usually outside the repo, or the
// gitignored cache/; extracted assets may be committed in the repo). --scene FRAME prints each stage's scene
// (SCN0 light sets and fogs) and animation state at that frame. --dump prints each draw's material
// and stage program. Exit status 1 if any costume-0 model, stage or art piece failed.
#include "sm_imagepath.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "brawl_disc.h"
#include "brawl_anim.h"
#include "brawl_arc.h"
#include "brawl_brres.h"
#include "brawl_files.h"
#include "brawl_mdl0.h"
#include "brawl_skel.h"
#include "brawl_stage.h"
#include "sm_hit.h"
#include "brawl_fighters.h"
#include "brawl_game.h"
#include "brawl_hair.h"
#include "brawl_kcopy.h"
#include "brawl_model.h"
#include "brawl_raster.h"
#include "brawl_skin.h"
#include "rm_png.h"
#include "sm_cache.h"

static f64 now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (f64)ts.tv_sec * 1e3 + (f64)ts.tv_nsec * 1e-6;
}

static void model_stats(const char *what, const RmModel *m, const BrawlMdlStats *s, u32 slots, f32 ms)
{
    u32 tris = 0, blend = 0, maxst = 0;
    for (u32 i = 0; i < m->nd; i++) {
        tris += m->d[i].count / 3;
        blend += (m->d[i].flags & RM_BLEND) != 0;
        if (m->d[i].nstages > maxst) maxst = m->d[i].nstages;
    }
    printf("%-16s shapes %3u parts %3u draws %3u (blend %2u, stages<=%2u) tris %6u tex %3u slots %3u  %7.1f KB %6.1f ms\n",
           what, s->shapes, m->np, m->nd, blend, maxst, tris, m->nt, slots, (double)rm_bytes(m) / 1024.0, (double)ms);
    printf("                 rigid %u weighted %u infl<=%u tev %u; missing tex %u, bad prims %u attrs %u, lines/points %u; "
           "approx: overflow %u swap %u compare %u ind %u maps %u uv %u pe %u\n",
           s->shp_rigid, s->shp_weighted, s->max_infl, s->tev_stages, s->tex_missing, s->bad_prims, s->bad_attrs,
           s->lines_points, s->stage_overflow, s->tev_swap, s->tev_compare, s->tev_ind, s->map_overflow, s->uv_overflow,
           s->pe_approx);
}

static void dump_draws(const RmModel *m)
{
    for (u32 i = 0; i < m->nd; i++) {
        const RmDraw *d = &m->d[i];
        u32 acc[4] = { 0, 0, 0, 0 };
        for (u32 v = d->first; v < d->first + d->count; v++)
            for (int c = 0; c < 4; c++) acc[c] += m->v[v].color[c];
        u32 nv = d->count ? d->count : 1;
        f32 uvmin[4] = { 1e9F, 1e9F, 1e9F, 1e9F }, uvmax[4] = { -1e9F, -1e9F, -1e9F, -1e9F };
        for (u32 v = d->first; v < d->first + d->count; v++) {
            const f32 u[4] = { m->v[v].uv0[0], m->v[v].uv0[1], m->v[v].uv1[0], m->v[v].uv1[1] };
            for (int c = 0; c < 4; c++) uvmin[c] = u[c] < uvmin[c] ? u[c] : uvmin[c], uvmax[c] = u[c] > uvmax[c] ? u[c] : uvmax[c];
        }
        printf("  d%-3u vtx %02x%02x%02x%02x uv0 %.2f..%.2f,%.2f..%.2f uv1 %.2f..%.2f,%.2f..%.2f", i, acc[0] / nv, acc[1] / nv,
               acc[2] / nv, acc[3] / nv, (double)uvmin[0], (double)uvmax[0], (double)uvmin[1], (double)uvmax[1], (double)uvmin[2],
               (double)uvmax[2], (double)uvmin[3], (double)uvmax[3]);
        printf("  d%-3u n%-5u fl %05x chan %u tex %d,%d,%d,%d gen %u%u%u%u shin %.0f bl %u/%u aref %.3f L%u\n", i, d->count,
               d->flags, d->chan, (int)d->tex[0], (int)d->tex[1], (int)d->tex[2], (int)d->tex[3], d->texgen[0], d->texgen[1],
               d->texgen[2], d->texgen[3], (double)d->shininess, d->blend_src, d->blend_dst, (double)d->alpha_ref, d->layer);
        for (u32 s = 0; s < d->nstages; s++) {
            const RmStage *st = &d->stage[s];
            printf("      s%u map %2d c[%2u %2u %2u %2u] op%u b%u s%u a[%2u %2u %2u %2u] op%u k %02x%02x%02x%02x\n", s, st->map,
                   st->cin[0], st->cin[1], st->cin[2], st->cin[3], st->cop, st->cbias, st->cscale, st->ain[0], st->ain[1],
                   st->ain[2], st->ain[3], st->aop, st->k[0], st->k[1], st->k[2], st->k[3]);
            if (st->tswap) printf("         swap %02x\n", st->tswap);
        }
    }
}

static void write_textures(const char *dir, const char *stem, const RmModel *m)
{
    char path[1200];
    for (u32 t = 0; t < m->nt; t++) {
        snprintf(path, sizeof path, "%s/%s_tex%02u.png", dir, stem, t);
        rm_write_png(path, m->t[t].rgba, m->t[t].w, m->t[t].h);
    }
}

static bool art(const char *png, const char *what, const char *name, s32 c, bool ok, RmImage *im, int *nart)
{
    (*nart)++;
    if (!ok) {
        printf("art %-12s %s %d FAILED\n", name, what, (int)c);
        return false;
    }
    if (png) {
        char path[1200];
        snprintf(path, sizeof path, "%s/%s_%s_%d.png", png, what, name, (int)c);
        rm_write_png(path, im->rgba, im->w, im->h);
    }
    rm_image_free(im);
    return true;
}

// --labels NAME|all [--regions]: the texture labels (brawl_skin.h, FRONTEND §3.18), built into the import cache if
// absent, then each fighter's summary, and costume 0 as the renderer would recolour it.
static int labels_mode(const char *which, bool regions, const char *png)
{
    f64 area[SK_MAX_LABELS] = { 0 };
    int failed = 0, nf = 0;
    for (int k = 0; k < BRAWL_NFIGHTERS; k++) {
        const BrawlFighterFiles *ff = &kBrawlFighters[k];
        if ((strcmp(which, "all") && strcmp(which, ff->name)) || ff->kind == BRAWL_KIND_NANA || !brawl_costume_count(ff->kind)) continue;
        char err[256] = "";
        f64 t0 = now_ms();
        SkLabels *l = brawl_skin_fighter(ff->name, true, png != NULL, err, sizeof err);
        if (!l) {
            printf("%-14s FAILED: %s\n", ff->name, err);
            failed++;
            continue;
        }
        skb_report(l, ff->name, regions, now_ms() - t0, area);
        nf++;
        BrawlFighterModel m;
        if (brawl_fighter_model_load(&m, ff->kind, 0, err, sizeof err)) {
            SkSkin *s = brawl_skin_attach(&m, ff->name, 0, false, err, sizeof err);
            u32 present = 0, flats = 0;
            for (u32 r = 1; s && r <= s->lab.nreg; r++) present += s->count[r] != 0;
            for (u32 d = 0; s && d < s->ndraws; d++) flats += s->draw_region[d] != 0;
            printf("  c00 drawn: %u matched, %u alone, %u unlabelled; %u maps, %u flat draws; %u of %u regions present\n", s ? s->matched : 0,
                   s ? s->alone : 0, s ? s->unlabelled : 0, s ? s->nmaps : 0, flats, present, s ? s->lab.nreg : 0);
            skb_skin_free(s);
            if (png) {   // each texture beside its labels, its islands
                BrawlSkinIn si;
                brawl_skin_in(&m, &si);
                char dir[1024];
                snprintf(dir, sizeof dir, "%s/%s", png, ff->name);
                printf("  wrote %u overlays under %s\n", skb_write_overlays(l, &m.rm, si.texname, dir), dir);
                brawl_skin_in_free(&si);
            }
            if (regions) {   // the draws' materials and textures (what the names say)
                printf("  draws:");
                for (u32 i = 0; i < m.mdl.ndraws; i++) {
                    const BrawlMdlDraw *dc = &m.mdl.draw[i];
                    if (dc->part < 0) continue;
                    const RmDraw *d = &m.rm.d[m.rm.p[dc->part].first_draw];
                    s32 t = d->tex[0];
                    printf(" %s[%s]", dc->mat_name, t >= 0 && (u32)t < m.mdl.ntexname ? m.mdl.texname[t] : "-");
                }
                printf("\n  bones:");
                for (u32 b = 0; b < m.mdl.nbones; b++) printf(" %s", m.mdl.bone[b].name);
                printf("\n");
            }
            brawl_fighter_model_free(&m);
        }
        skb_labels_free(l);
    }
    if (nf > 1) {
        const SkTaxonomy *t = sk_taxonomy();
        printf("brawlmodeltool --labels: %d fighters (%d failed); mean area share per label:\n", nf, failed);
        for (u32 lb = 1; lb < SK_MAX_LABELS; lb++)
            if (area[lb] > 0.0) printf("  %-20s %5.1f%%\n", sk_label_name(t, (u8)lb), 100.0 * area[lb] / nf);
    }
    return failed ? 1 : 0;
}

// --nodes: a stage model's bones posed by one of the stage's clips (or at rest), their world translations (what a stage module's
// node lookups read: the markers' places, a hit part's node).
static int nodes_mode(const char *stage, int argc, char **argv, int at)
{
    const char *model = argv[at], *clipname = at + 1 < argc ? argv[at + 1] : "-";
    char path[160];
    brawl_stage_path(stage, path, sizeof path);
    u32 size;
    u8 *file = brawl_fs_read(brawl_fs(), path, &size);
    BrawlArc outer, inner;
    if (!file || !brawl_arc_parse(file, size, &outer)) {
        fprintf(stderr, "no %s\n", path);
        return 1;
    }
    for (u32 i = 0; i < outer.nchildren; i++) {
        if (outer.child[i].type != 1 || outer.child[i].index != 1) continue;
        u8 *own = NULL;
        u32 sz;
        const u8 *d = brawl_arc_child_bytes(&outer, i, &sz, &own);
        if (!d || !brawl_arc_parse(d, sz, &inner)) continue;
        for (u32 j = 0; j < inner.nchildren; j++) {
            u8 *own2 = NULL;
            u32 bs;
            const u8 *bd = brawl_arc_child_bytes(&inner, j, &bs, &own2);
            BrawlBres b;
            if (!bd || bs < 4 || memcmp(bd, "bres", 4) || !brawl_bres_open(&b, bd, bs)) continue;
            u32 ms;
            if (!brawl_bres_find(&b, "3DModels(NW4R)", model, &ms)) continue;
            BrawlSkeleton bsk;
            if (!brawl_skeleton_load(&b, model, &bsk)) continue;
            Skeleton sk = brawl_skeleton_core(&bsk);
            const Clip *cl = NULL;
            if (strcmp(clipname, "-")) {
                u32 cs;
                const u8 *c = brawl_bres_find(&b, "AnmChr(NW4R)", clipname, &cs);
                BrawlClipInfo info;
                if (c) cl = brawl_clip_load(&b, c, cs, &bsk, &info);
                if (!cl) fprintf(stderr, "no clip %s in the model's file\n", clipname);
            }
            if (cl) printf("%s: clip %s, %.0f frames%s\n", model, clipname, (double)cl->length, cl->loops ? ", loops" : "");
            int nf = argc - (at + 2);
            for (int f = 0; f < (nf > 0 ? nf : 1); f++) {
                f32 t = nf > 0 ? (f32)atof(argv[at + 2 + f]) : 0.0F;
                Mat43 out[SM_MAX_BONES];
                brawl_skel_pose_clip(&sk, cl, t, -1, false, NULL, out);
                printf("frame %.1f\n", (double)t);
                for (u32 k = 0; k < bsk.nbones && k < SM_MAX_BONES; k++)
                    printf("  %-28s (%8.3f %8.3f %8.3f)\n", bsk.bone[k].name, (double)out[k].m[3][0], (double)out[k].m[3][1], (double)out[k].m[3][2]);
            }
            return 0;
        }
    }
    fprintf(stderr, "no model %s in %s\n", model, path);
    return 1;
}

int main(int argc, char **argv)
{
    const char *iso = getenv("BRAWL_ISO"), *png = NULL, *only = NULL, *only_stage = NULL, *labels = NULL;
    bool all_costumes = false, dump = false, regions = false;
    s32 kcopy = -1;
    f32 scene_frame = -1.0F;
    int nodes_at = 0;
    for (int i = 1; i < argc; i++) {
        if (sm_cache_arg(argc, argv, &i)) continue;   // --cache-dir DIR, --no-cache (sm_cache.h)
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
        else if (!strcmp(argv[i], "--png") && i + 1 < argc) png = argv[++i];
        else if (!strcmp(argv[i], "--fighter") && i + 1 < argc) only = argv[++i];
        else if (!strcmp(argv[i], "--stage") && i + 1 < argc) only_stage = argv[++i];
        else if (!strcmp(argv[i], "--costumes")) all_costumes = true;
        else if (!strcmp(argv[i], "--dump")) dump = true;
        else if (!strcmp(argv[i], "--kirby-copy") && i + 1 < argc) kcopy = atoi(argv[++i]);   // Kirby's whole-model copy of the donor ftKind N
        else if (!strcmp(argv[i], "--scene") && i + 1 < argc) scene_frame = (f32)atof(argv[++i]);
        else if (!strcmp(argv[i], "--labels") && i + 1 < argc) labels = argv[++i];
        else if (!strcmp(argv[i], "--regions")) regions = true;
        else if (!strcmp(argv[i], "--nodes") && i + 1 < argc) {
            nodes_at = i + 1;
            break;
        }
        else {
            fprintf(stderr, "usage: brawlmodeltool [--iso GAME] [--png DIR] [--costumes] [--fighter N] [--stage NAME] [--dump] [--scene FRAME] [--kirby-copy KIND]\n");
            return 2;
        }
    }
    if (!iso) iso = SM_IMAGE_BRAWL();
    char err[256], path[1200];
    if (brawl_open(iso, err, sizeof err)) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    if (labels) return labels_mode(labels, regions, png);
    if (nodes_at && only_stage) return nodes_mode(only_stage, argc, argv, nodes_at);
    if (png) rm_mkdirs(png);
    int fails = 0, nfighters = 0, ncostumes = 0, nstages = 0, nart = 0, art_fails = 0;
    f64 t_fighters = 0, t_stages = 0, t0;
    u32 tot_tris = 0;
    for (int k = 0; k < BRAWL_NFIGHTERS && !only_stage; k++) {
        const BrawlFighterFiles *ff = &kBrawlFighters[k];   // (Nana: Popo's files, BRAWL_KIND_NANA)
        if (only && strcmp(only, ff->name)) continue;
        s32 ncost = brawl_costume_count(ff->kind);
        s32 nc = all_costumes ? ncost : ncost ? 1 : 0;
        if (!ncost) {
            printf("%-16s no costume files\n", ff->name);
            continue;
        }
        for (s32 c = 0; c < nc; c++) {
            BrawlFighterModel m;
            char what[64];
            snprintf(what, sizeof what, "%s/%d", ff->name, (int)c);
            t0 = now_ms();
            if (!brawl_fighter_model_load(&m, ff->kind == 0x05 && kcopy >= 0 ? BRAWL_KIND_COPY | kcopy : ff->kind, c, err, sizeof err)) {
                printf("%-16s FAILED: %s\n", what, err);
                if (c == 0) fails++;
                continue;
            }
            t_fighters += now_ms() - t0;
            ncostumes++;
            if (c == 0) nfighters++;
            for (u32 d = 0; d < m.rm.nd; d++) tot_tris += m.rm.d[d].count / 3;
            model_stats(what, &m.rm, &m.mdl.st, m.mdl.skin.nslots, m.load_ms);
            char demos[BRAWL_DEMO_COUNT + 1];
            for (int i = 0; i < BRAWL_DEMO_COUNT; i++) demos[i] = m.demo[i] ? "WwWwWwLSTTT"[i] : '.';
            demos[BRAWL_DEMO_COUNT] = 0;
            u32 hidden = 0;
            for (u32 i = 0; i < m.mdl.ndraws; i++) hidden += m.vis_node[i] < m.mdl.nbones && !m.vis_rest[m.vis_node[i]];
            printf("                 %s bones %u mtx %u costumes %d draws hidden at rest %u demo %s rest (%.1f %.1f %.1f)-(%.1f %.1f "
                   "%.1f)\n",
                   m.file, m.mdl.nbones, m.mdl.nmtx, (int)ncost, hidden, demos, (double)m.rest_min.x, (double)m.rest_min.y,
                   (double)m.rest_min.z, (double)m.rest_max.x, (double)m.rest_max.y, (double)m.rest_max.z);
            if (dump) {
                for (u32 i = 0; i < m.mdl.nbones; i++) {   // the bone tree (what a secondary motion chain is found in)
                    const BrawlMdlBone *bn = &m.mdl.bone[i];
                    printf("  bone %-3u %-16s parent %-3d mtx %-3d t(%.2f %.2f %.2f) r(%.0f %.0f %.0f) s(%.2f %.2f %.2f) fl %04x\n", i, bn->name,
                           (int)bn->parent, (int)bn->mtx, (double)bn->t.x, (double)bn->t.y, (double)bn->t.z, (double)bn->r_deg.x,
                           (double)bn->r_deg.y, (double)bn->r_deg.z, (double)bn->s.x, (double)bn->s.y, (double)bn->s.z, bn->flags & 0xFFFFu);
                }
                brawl_hair_desc_dump(m.hair, &m.mdl, stdout);
                printf("  model visibility: refs %u switches %u, events %u\n", m.vis_nref, m.vis_nswitch,
                       m.nsubs ? m.ev_first[m.nsubs - 1] + m.ev_n[m.nsubs - 1] : 0);
                for (u32 r = 0; r < m.vis_nref; r++)
                    for (u32 k = 0; k < m.vis_nswitch; k++) {
                        u32 base = m.sw_first[r * m.vis_nswitch + k];
                        printf("    ref %u switch %u (default %d):", r, k, (int)m.vis_dflt[k]);
                        for (u32 g = 0; g < m.sw_n[r * m.vis_nswitch + k]; g++) {
                            printf(" [");
                            for (u32 b = 0; b < m.grp_n[base + g]; b++) {
                                s16 bone = m.grp_bone[m.grp_first[base + g] + b];
                                printf(" %d:%s", bone, bone >= 0 && (u32)bone < m.mdl.nbones ? m.mdl.bone[bone].name : "?");
                            }
                            printf(" ]");
                        }
                        printf("\n");
                    }
                {   // the Model Changer events by kind (0B 00 set, 0B 01 status default), switch and group: subactions using each
                    u32 cnt[2][8][8];
                    memset(cnt, 0, sizeof cnt);
                    for (u32 si = 0; si < m.nsubs; si++)
                        for (u32 i = 0; i < m.ev_n[si]; i++) {
                            const struct BrawlVisEvent *ev = &m.ev[m.ev_first[si] + i];
                            if (ev->ref < 2 && ev->sw < 8 && ev->grp < 8) cnt[ev->ref][ev->sw][ev->grp]++;
                        }
                    for (u32 r = 0; r < 2; r++)
                        for (u32 k = 0; k < 8; k++)
                            for (u32 g = 0; g < 8; g++)
                                if (cnt[r][k][g]) printf("    event 0B 0%u switch %u group %u: %u\n", r, k, g, cnt[r][k][g]);
                }
                for (u32 i = 0; i < m.mdl.ndraws; i++) {
                    const BrawlMdlDraw *dc = &m.mdl.draw[i];
                    printf("  call %-3u mat %-3u %-20s shp %-3u vis %-3u %-16s%s part %d\n", i, dc->mat, m.mdl.m ? brawl_mdl_material_name(&m.mdl, dc->mat) : "", dc->shp, dc->vis,
                           dc->vis < m.mdl.nbones ? m.mdl.bone[dc->vis].name : "?",
                           dc->vis < m.mdl.nbones && !m.vis_rest[dc->vis] ? " (hidden)" : "", (int)dc->part);
                }
                dump_draws(&m.rm);
                // the eyes' texture animations: Wait1's at a few frames (part: maps' textures and offsets)
                for (int k = 0; k < 4; k++) {
                    static const f32 kAt[4] = { 0.0F, 32.0F, 35.0F, 45.0F };
                    const BrawlFighterMats *mt = brawl_model_materials(&m, "Wait1", kAt[k]);
                    if (!mt) {
                        printf("  texture animations: none\n");
                        break;
                    }
                    printf("  Wait1 frame %2.0f:", (double)kAt[k]);
                    for (u32 i = 0; i < mt->n; i++) {
                        const RmDraw *d = &mt->mat[i];
                        printf(" p%u[", mt->part[i]);
                        for (int q = 0; q < RM_MAPS && d->tex[q] >= 0; q++)
                            printf(" t%d(%.2f,%.2f)", (int)d->tex[q], (double)d->texmtx[q][2], (double)d->texmtx[q][5]);
                        printf(" ]");
                    }
                    printf("\n");
                }
            }
            if (png) {
                snprintf(path, sizeof path, "%s_%d", ff->name, (int)c);
                write_textures(png, path, &m.rm);
            }
            brawl_fighter_model_free(&m);
        }
    }
    static const char *const kStages[] = { "FINAL", "BATTLEFIELD", "VILLAGE_00_en", "STARFOX_GDIFF", "CRAYON", "EMBLEM_00", "MADEIN_en",
                                           "STADIUM_en", "RESULT_en", "DXPSTADIUM_en", "NORFAIR", "GREENHILL", "PLANKTON", "DOLPIC",
                                           "MANSION", "PICTCHAT_en" };
    for (size_t s = 0; s < sizeof kStages / sizeof kStages[0] && (!only || only_stage); s++) {
        if (only_stage && strcmp(only_stage, kStages[s])) continue;
        BrawlStageModel m;
        t0 = now_ms();
        if (!brawl_stage_model_load(&m, kStages[s], err, sizeof err)) {
            printf("%-16s FAILED: %s\n", kStages[s], err);
            fails++;
            continue;
        }
        t_stages += now_ms() - t0;
        nstages++;
        model_stats(kStages[s], &m.rm, &m.st, 1, m.load_ms);
        printf("                 background parts %u\n", m.nbg);
        printf("                 models %u visible parts %u bounds (%.0f %.0f %.0f)-(%.0f %.0f %.0f)\n", m.nmodels, m.nparts,
               (double)m.rm.bmin.x, (double)m.rm.bmin.y, (double)m.rm.bmin.z, (double)m.rm.bmax.x, (double)m.rm.bmax.y,
               (double)m.rm.bmax.z);
        if (dump) {
            for (u32 p = 0; p < m.rm.np; p++) printf("  part %u: %s draws %u..\n", p, brawl_stage_part_name(&m, p), m.rm.p[p].first_draw);
            dump_draws(&m.rm);
        }
        if (png) write_textures(png, kStages[s], &m.rm);
        if (scene_frame >= 0.0F) {
            f64 te = now_ms();
            for (int k = 0; k < 600; k++) brawl_stage_eval(&m, scene_frame + (f32)k);
            printf("                 animation: %.3f ms a frame (600 frames from %.0f)\n", (now_ms() - te) / 600.0, (double)scene_frame);
            const BrawlStageFrame *f = brawl_stage_eval(&m, scene_frame);
            printf("                 frame %.0f: %u near %u far parts visible, %u animated materials, scene %d\n", (double)scene_frame,
                   f ? f->nparts : 0, f ? f->nbg : 0, f ? f->nmat : 0, f ? f->scene : 0);
            for (s32 ls = 0; ls < 21; ls++) {
                BrawlLightSet L;
                if (!brawl_stage_lights(&m, scene_frame, ls, &L) || (!L.n && !L.have_amb)) continue;
                printf("                 light set %d: ambient %.2f %.2f %.2f%s\n", (int)ls, (double)L.amb[0], (double)L.amb[1],
                       (double)L.amb[2], L.have_amb ? "" : " (none)");
                for (u32 k = 0; k < L.n; k++)
                    printf("                   light %u type %u col %.2f %.2f %.2f pos %.2f %.2f %.2f dir %.2f %.2f %.2f spec %d (%g %g %g, %g) a %g %g %g k %g %g %g\n", k,
                           L.l[k].type, (double)L.l[k].col[0], (double)L.l[k].col[1], (double)L.l[k].col[2], (double)L.l[k].pos.x,
                           (double)L.l[k].pos.y, (double)L.l[k].pos.z, (double)L.l[k].dir.x, (double)L.l[k].dir.y,
                           (double)L.l[k].dir.z, L.l[k].spec, (double)L.l[k].spec_col[0], (double)L.l[k].spec_col[1],
                           (double)L.l[k].spec_col[2], (double)L.l[k].shininess, (double)L.l[k].a[0], (double)L.l[k].a[1], (double)L.l[k].a[2],
                           (double)L.l[k].k[0], (double)L.l[k].k[1], (double)L.l[k].k[2]);
            }
            for (s32 fg = 0; fg < 8; fg++) {
                BrawlFog F;
                if (brawl_stage_fog(&m, scene_frame, fg, &F))
                    printf("                 fog %d: type %u %.0f..%.0f col %.2f %.2f %.2f\n", (int)fg, F.type, (double)F.start,
                           (double)F.end, (double)F.col[0], (double)F.col[1], (double)F.col[2]);
            }
        }
        brawl_stage_model_free(&m);
    }
    // Art: every fighter with a menu id, every costume.
    for (int k = 0; k < BRAWL_NFIGHTERS && !only && !only_stage; k++) {
        const BrawlFighterFiles *ff = &kBrawlFighters[k];   // (Nana: Popo's files, BRAWL_KIND_NANA)
        if (brawl_menu_id(ff->kind) < 0) continue;
        s32 nc = brawl_costume_count(ff->kind);
        RmImage im;
        art_fails += !art(png, "cssicon", ff->name, 0, brawl_css_icon_load(ff->kind, &im), &im, &nart);
        for (s32 c = 0; c < nc; c++) {
            art_fails += !art(png, "portrait", ff->name, c, brawl_portrait_load(ff->kind, c, &im), &im, &nart);
            art_fails += !art(png, "stock", ff->name, c, brawl_stock_icon_load(ff->kind, c, &im), &im, &nart);
            art_fails += !art(png, "hudface", ff->name, c, brawl_hud_face_load(ff->kind, c, &im), &im, &nart);
        }
    }
    printf("fighters %d (costumes %d) %.0f ms, %u tris; stages %d %.0f ms; art %d (%d failed); failures %d\n", nfighters,
           ncostumes, t_fighters, tot_tris, nstages, t_stages, nart, art_fails, fails);
    return fails || art_fails ? 1 : 0;
}
