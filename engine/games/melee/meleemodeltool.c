// meleemodeltool — import Melee fighter and stage models and the menu/HUD art from the disc and
// report what came out (render-side importer check, FRONTEND §3.8 M6).
//
//   meleemodeltool [--iso ISO] [--png DIR] [--costumes] [--fighter NAME] [--dump]
//   meleemodeltool [--iso ISO] --labels NAME|all [--regions] [--png DIR]   the texture labels (melee_skin.h, FRONTEND §3.18)
//
// Prints per fighter (default costume; every costume with --costumes) and per stage: DObjs, parts,
// draws, triangles, textures, palette slots, the most joints one envelope blends, script events,
// demo motions, bytes and load time, then totals. With --png, writes every model texture and the
// portraits, stock icons and character select icons under DIR (use the gitignored cache/, e.g.
// cache/melee/ui): extracted assets may be committed in the repo. --dump prints each draw's material.
// Exit status 1 if any default costume, stage or art piece failed to import.
#include "sm_imagepath.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "melee_anim.h"
#include "melee_fighters.h"
#include "melee_game.h"
#include "melee_model.h"
#include "melee_skin.h"
#include "melee_stage.h"
#include "rm_png.h"
#include "rm_soft.h"
#include "sm_hit.h"
#include "sm_cache.h"

static f64 now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (f64)ts.tv_sec * 1e3 + (f64)ts.tv_nsec * 1e-6;
}

static void model_stats(const char *what, const RmModel *m, const HsdStats *s, f32 ms)
{
    u32 tris = 0, blend = 0, maxst = 0;
    for (u32 i = 0; i < m->nd; i++) {
        tris += m->d[i].count / 3;
        blend += (m->d[i].flags & RM_BLEND) != 0;
        if (m->d[i].nstages > maxst) maxst = m->d[i].nstages;
    }
    printf("%-14s dobjs %3u parts %3u draws %3u (blend %2u, stages<=%u) tris %6u tex %3u  %7.1f KB %6.1f ms\n", what,
           s->dobjs, m->np, m->nd, blend, maxst, tris, m->nt, (double)rm_bytes(m) / 1024.0, (double)ms);
    printf("               pobjs %u (env %u rigid %u shared %u shape %u; right baked %u) infl<=%u tobjs %u (dropped %u bump %u "
           "shadow %u) points %u lines %u bad prims %u attrs %u images %u overflow %u pe~ %u\n",
           s->pobjs, s->pobj_env, s->pobj_rigid, s->pobj_shared, s->pobj_shape, s->env_baked_right, s->max_infl, s->tobjs,
           s->tobj_dropped, s->tobj_bump, s->tobj_shadow, s->point_prims, s->line_prims, s->bad_prims, s->bad_attrs, s->bad_images, s->stage_overflow,
           s->pe_approx);
}

static void dump_draws(const RmModel *m)
{
    for (u32 i = 0; i < m->nd; i++) {
        const RmDraw *d = &m->d[i];
        printf("  d%-3u n%-5u fl %05x chan %u tex %d,%d,%d,%d gen %u%u%u%u shin %.0f bl %u/%u aref %.3f\n", i, d->count,
               d->flags, d->chan, (int)d->tex[0], (int)d->tex[1], (int)d->tex[2], (int)d->tex[3], d->texgen[0], d->texgen[1],
               d->texgen[2], d->texgen[3], (double)d->shininess, d->blend_src, d->blend_dst, (double)d->alpha_ref);
        for (u32 s = 0; s < d->nstages; s++) {
            const RmStage *st = &d->stage[s];
            printf("      s%u map %2d c[%2u %2u %2u %2u] op%u a[%2u %2u %2u %2u] op%u k %02x%02x%02x%02x\n", s, st->map, st->cin[0],
                   st->cin[1], st->cin[2], st->cin[3], st->cop, st->ain[0], st->ain[1], st->ain[2], st->ain[3], st->aop,
                   st->k[0], st->k[1], st->k[2], st->k[3]);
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

int main(int argc, char **argv)
{
    const char *iso = getenv("MELEE_ISO"), *png = NULL, *only = NULL;
    bool regions = false;
    const char *labels = NULL;
    bool all_costumes = false, dump = false;
    for (int i = 1; i < argc; i++) {
        if (sm_cache_arg(argc, argv, &i)) continue;   // --cache-dir DIR, --no-cache (sm_cache.h)
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
        else if (!strcmp(argv[i], "--png") && i + 1 < argc) png = argv[++i];
        else if (!strcmp(argv[i], "--fighter") && i + 1 < argc) only = argv[++i];
        else if (!strcmp(argv[i], "--costumes")) all_costumes = true;
        else if (!strcmp(argv[i], "--dump")) dump = true;
        else if (!strcmp(argv[i], "--labels") && i + 1 < argc) labels = argv[++i];
        else if (!strcmp(argv[i], "--regions")) regions = true;
        else {
            fprintf(stderr, "usage: meleemodeltool [--iso ISO] [--png DIR] [--costumes] [--fighter NAME] [--dump]\n");
            return 2;
        }
    }
    if (!iso) iso = SM_IMAGE_MELEE();
    char err[256], path[1200];
    if (melee_open(iso, err, sizeof err)) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    if (labels) {   // --labels NAME|all [--regions] [--png DIR]: the texture labels (melee_skin.h, FRONTEND §3.18)
        f64 area[SK_MAX_LABELS] = { 0 };
        int failed = 0, nf = 0;
        for (s32 k = 0; k < SM_ARRAY_COUNT(kMeleeFighters); k++) {
            const char *name = kMeleeFighters[k].name;
            if ((strcmp(labels, "all") && strcmp(labels, name)) || !melee_costume_count(k)) continue;
            f64 t1 = now_ms();
            SkLabels *l = melee_skin_fighter(k, true, png != NULL, err, sizeof err);
            if (!l) {
                printf("%-14s FAILED: %s\n", name, err);
                failed++;
                continue;
            }
            skb_report(l, name, regions, now_ms() - t1, area);
            nf++;
            MeleeFighterModel m;
            if (melee_fighter_model_load(&m, k, 0, err, sizeof err)) {
                SkSkin *s = melee_skin_attach(&m, k, 0, 0, false, err, sizeof err);
                u32 present = 0, flats = 0;
                for (u32 r = 1; s && r <= s->lab.nreg; r++) present += s->count[r] != 0;
                for (u32 d = 0; s && d < s->ndraws; d++) flats += s->draw_region[d] != 0;
                printf("  c00 drawn: %u matched, %u alone, %u unlabelled; %u maps, %u flat draws; %u of %u regions present\n", s ? s->matched : 0,
                       s ? s->alone : 0, s ? s->unlabelled : 0, s ? s->nmaps : 0, flats, present, s ? s->lab.nreg : 0);
                skb_skin_free(s);
                if (png) {
                    MeleeSkinIn si;
                    melee_skin_in(&m, &si);
                    char dir[1024];
                    snprintf(dir, sizeof dir, "%s/%s", png, name);
                    printf("  wrote %u overlays under %s\n", skb_write_overlays(l, &m.rm, si.texname, dir), dir);
                    melee_skin_in_free(&si);
                }
                melee_fighter_model_free(&m);
            }
            skb_labels_free(l);
        }
        if (nf > 1) {
            const SkTaxonomy *t = sk_taxonomy();
            printf("meleemodeltool --labels: %d fighters (%d failed); mean area share per label:\n", nf, failed);
            for (u32 lb = 1; lb < SK_MAX_LABELS; lb++)
                if (area[lb] > 0.0) printf("  %-20s %5.1f%%\n", sk_label_name(t, (u8)lb), 100.0 * area[lb] / nf);
        }
        return failed ? 1 : 0;
    }
    if (png) rm_mkdirs(png);
    int fails = 0, nfighters = 0, ncostumes = 0, nstages = 0, nart = 0, art_fails = 0;
    f64 t_fighters = 0, t_stages = 0, t0;
    u32 tot_tris = 0;
    for (s32 k = 0; k < SM_ARRAY_COUNT(kMeleeFighters); k++) {
        const char *name = kMeleeFighters[k].name;
        if (only && strcmp(only, name)) continue;
        s32 nc = all_costumes ? melee_costume_count(k) : 1;
        for (s32 c = 0; c < nc; c++) {
            MeleeFighterModel m;
            char what[64];
            snprintf(what, sizeof what, "%s/%d", name, (int)c);
            t0 = now_ms();
            if (!melee_fighter_model_load(&m, k, c, err, sizeof err)) {
                printf("%-14s FAILED: %s\n", what, err);
                if (c == 0) fails++;
                continue;
            }
            t_fighters += now_ms() - t0;
            ncostumes++;
            if (c == 0) nfighters++;
            for (u32 d = 0; d < m.rm.nd; d++) tot_tris += m.rm.d[d].count / 3;
            model_stats(what, &m.rm, &m.hsd.st, m.load_ms);
            u32 nev = 0;
            for (s32 i = 0; i < m.nactions; i++) nev += m.timeline[i].n;
            char demos[MELEE_DEMO_COUNT + 1];
            for (int i = 0; i < MELEE_DEMO_COUNT; i++) demos[i] = m.demo[i] ? "WwWw-WwSsL"[i] : '.';
            demos[MELEE_DEMO_COUNT] = 0;
            u32 hidden = 0, nvar = 0, ntexv = 0;
            u32 outl = 0;
            for (u32 i = 0; i < m.hsd.ndobj; i++) hidden += m.dobj_hidden[i], outl += m.dobj_outline[i];
            if (outl || m.hsd.dif_override)
                printf("               outline dobjs %u of %u, diffuse %s %02x%02x%02x%02x\n", outl, m.hsd.ndobj,
                       m.hsd.dif_override ? "override" : "own", m.hsd.dif[0], m.hsd.dif[1], m.hsd.dif[2], m.hsd.dif[3]);
            for (u32 i = 0; i < m.nmodels; i++) nvar += m.nvar[i];
            for (u32 t = 0; t < m.ntexobj; t++)
                for (int q = 0; q < MELEE_TEX_FRAMES; q++) ntexv += m.tex_part[t][q] >= 0;
            printf("               joints %u slots %u models %u (variants %u) hidden %u tex objs %u (+%u frames) actions %d "
                   "events %u demo %s scale %.2f rest (%.1f %.1f %.1f)-(%.1f %.1f %.1f)\n",
                   m.hsd.tree.n, m.hsd.skin.nslots, m.nmodels, nvar, hidden, m.ntexobj, ntexv, (int)m.nactions, nev, demos,
                   (double)m.model_scale, (double)m.rest_min.x, (double)m.rest_min.y, (double)m.rest_min.z,
                   (double)m.rest_max.x, (double)m.rest_max.y, (double)m.rest_max.z);
            if (melee_costume_count(k) != melee_fighter_costumes(k)) {
                printf("               costume tables disagree: %d vs %d\n", (int)melee_costume_count(k), melee_fighter_costumes(k));
                fails++;
            }
            if (dump) dump_draws(&m.rm);
            if (png) {
                snprintf(path, sizeof path, "%s_%d", name, (int)c);
                write_textures(png, path, &m.rm);
            }
            melee_fighter_model_free(&m);
        }
    }
    for (s32 s = 0; s < melee_stage_count() && !only; s++) {
        MeleeStageModel m;
        t0 = now_ms();
        if (!melee_stage_model_load(&m, s, err, sizeof err)) {
            printf("%-14s FAILED: %s\n", melee_stage_name(s), err);
            fails++;
            continue;
        }
        t_stages += now_ms() - t0;
        nstages++;
        model_stats(melee_stage_name(s), &m.rm, &m.st, m.load_ms);
        u32 nsets = 0;
        for (u32 g = 0; g < m.ngobj; g++) nsets += m.gobj[g].nsets;
        printf("               gobjs %u  anim sets %u  palette slots %u  lights %u / %u  fog %s\n", m.ngobj, nsets, m.nslots,
               m.nlights, m.nplights, m.has_fog ? "yes" : "no");
        for (u32 k = 0; dump && k < m.nlights + m.nplights; k++) {
            const MeleeLight *l = k < m.nlights ? &m.lights[k] : &m.plights[k - m.nlights];
            printf("  %s light %u: type %u flags %03x col %02x%02x%02x%02x pos (%.1f %.1f %.1f) interest (%.1f %.1f %.1f) a (%g %g %g) k (%g "
                   "%g %g)\n",
                   k < m.nlights ? "stage" : "player", k < m.nlights ? k : k - m.nlights, l->type, l->flags, l->col[0], l->col[1],
                   l->col[2], l->col[3], (double)l->pos.x, (double)l->pos.y, (double)l->pos.z, (double)l->interest.x,
                   (double)l->interest.y, (double)l->interest.z, (double)l->a[0], (double)l->a[1], (double)l->a[2],
                   (double)l->k[0], (double)l->k[1], (double)l->k[2]);
        }
        if (dump && m.has_fog)
            printf("  fog type %u adj %d start %.1f end %.1f col %02x%02x%02x\n", m.fog.type, m.fog.adj, (double)m.fog.start,
                   (double)m.fog.end, m.fog.col[0], m.fog.col[1], m.fog.col[2]);
        if (dump)
            for (u32 g = 0; g < m.ngobj; g++) {
                printf(" map gobj %d (form %u, pass %u): joints %u dobjs %u sets %u\n", m.gobj[g].map_id, m.gobj[g].form,
                       m.gobj[g].pass, m.gobj[g].hsd.tree.n, m.gobj[g].hsd.ndobj, m.gobj[g].nsets);
                hsd_anim_describe(m.gobj[g].anim, &m.gobj[g].hsd, stdout);
            }
        if (dump) dump_draws(&m.rm);
        if (png) write_textures(png, melee_stage_name(s), &m.rm);
        melee_stage_model_free(&m);
    }
    // Art: every playable kind's portraits and stock icons per costume, and its CSS icon.
    for (s32 k = 0; k < SM_ARRAY_COUNT(kMeleeFighters) && !only; k++) {
        const char *name = kMeleeFighters[k].name;
        bool has_hud = melee_hud_index(k) >= 0;
        for (s32 c = 0; c < melee_costume_count(k); c++) {
            RmImage im;
            if (has_hud) {
                nart++;
                if (melee_portrait_load(k, c, &im)) {
                    if (png) {
                        snprintf(path, sizeof path, "%s/portrait_%s_%d.png", png, name, (int)c);
                        rm_write_png(path, im.rgba, im.w, im.h);
                    }
                    if (c == 0) printf("art %-10s portrait %ux%u", name, im.w, im.h);
                    rm_image_free(&im);
                } else {
                    printf("art %-10s portrait %d FAILED\n", name, (int)c);
                    art_fails++;
                }
            }
            if (has_hud || !strcmp(name, "seak") || !strcmp(name, "nana")) {
                nart++;
                if (melee_stock_icon_load(k, c, &im)) {
                    if (png) {
                        snprintf(path, sizeof path, "%s/stock_%s_%d.png", png, name, (int)c);
                        rm_write_png(path, im.rgba, im.w, im.h);
                    }
                    if (c == 0) printf("%s stock %ux%u", has_hud ? "" : "art", im.w, im.h);
                    rm_image_free(&im);
                } else {
                    printf("art %-10s stock %d FAILED\n", name, (int)c);
                    art_fails++;
                }
            }
        }
        if (has_hud) {
            RmImage im;
            nart++;
            if (melee_css_icon_load(k, &im)) {
                if (png) {
                    snprintf(path, sizeof path, "%s/cssicon_%s.png", png, name);
                    rm_write_png(path, im.rgba, im.w, im.h);
                }
                printf(" css icon %ux%u\n", im.w, im.h);
                rm_image_free(&im);
            } else {
                printf(" css icon FAILED\n");
                art_fails++;
            }
        } else if (!strcmp(name, "seak") || !strcmp(name, "nana")) {
            printf("\n");
        }
    }
    printf("fighters %d (%d costumes, %.1f ms, %u tris)  stages %d (%.1f ms)  art %d/%d  failures %d\n", nfighters, ncostumes,
           t_fighters, tot_tris, nstages, t_stages, nart - art_fails, nart, fails + art_fails);
    return fails + art_fails ? 1 : 0;
}
