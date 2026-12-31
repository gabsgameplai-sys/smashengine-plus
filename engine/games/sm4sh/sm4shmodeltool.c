// sm4shmodeltool — import Smash 4 fighter and stage models and the UI art from the game image and
// report what came out (render-side importer check, FRONTEND §3.5, §3.6).
//
//   sm4shmodeltool [--img IMG] [--png DIR] [--costumes] [--fighter N] [--stage FOLDER] [--dump] [--vis [ANIM]]
//   sm4shmodeltool [--img IMG] --labels NAME|all [--regions] [--png DIR]   the texture labels (sm4sh_skin.h, FRONTEND §3.18)
//   sm4shmodeltool [--img IMG] --set DIR [--png DIR] [--dump]   one model folder of the archive (a stage's render/lens_flare)
//   sm4shmodeltool [--img IMG] --effect DIR|all [--png DIR] [--dump]   an effect's model folder (sm4sh_effect_model_import; "all":
//                                every folder under effect/common/model and fighter/*/effect/*/model), with its life in frames
//
// IMG defaults to $SM4SH_IMG, else the developer's default image (below; the 1.1.7 .wua). Prints
// per fighter (costume 0; every costume with --costumes; N is a kind number or folder name, "fox") and
// per stage (End_f = Final Destination and BattleField_f unless --stage names one): meshes, polygons,
// draws (blended, alpha-tested, without a diffuse map), triangles, textures (failed decodes), palette
// slots, forms the NUD reader guessed at, bytes and load time, then totals. With --png, writes every
// model texture and the art (chr_00 icons, chr_11 portraits, chr_13 renders, stock_90 stock icons) under
// DIR (usually outside the repo; extracted assets may be committed in the repo). --dump prints each mesh and material (SM4SH_DUMP_WEIGHTS=1: also
// each polygon's joints with their vertex counts and summed weights, and every joint with its parent). --vis lists the
// meshes shown at rest (the material animations' defaults) and hidden, and with ANIM ("AttackS4S")
// the meshes that animation's visibility tracks show over its frames ("-": the defaults over the blink clock).
// Exit status 1 if any imported model (a fighter kind that has model files), stage or art piece failed.
#include "sm_imagepath.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "rm_png.h"
#include "sm4sh_fighter.h"
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_model.h"
#include "sm4sh_figure.h"
#include "sm4sh_nud.h"
#include "sm4sh_skin.h"
#include "sm_cache.h"

static f64 now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (f64)ts.tv_sec * 1e3 + (f64)ts.tv_nsec * 1e-6;
}

static void stats_line(const char *what, const RmModel *m, const Sm4shModelStats *s, f32 ms)
{
    printf("%-22s meshes %3u polys %4u draws %4u (blend %3u, atest %3u, no-diffuse %3u) tris %6u tex %3u (fail %u) slots %3u "
           "guessed %u/%u %8.1f KB %6.1f ms\n",
           what, s->meshes, s->polys, m->nd, s->blend, s->alpha_test, s->no_diffuse, s->tris, m->nt, s->tex_fail, s->slots,
           s->unknown_vtype, s->unknown_prim, (double)rm_bytes(m) / 1024.0, (double)ms);
}

static void write_textures(const char *dir, const char *stem, const RmModel *m)
{
    char path[512];
    for (u32 t = 0; t < m->nt; t++) {
        snprintf(path, sizeof path, "%s/%s_tex%02u.png", dir, stem, t);
        rm_write_png(path, m->t[t].rgba, m->t[t].w, m->t[t].h);
    }
}

// --effect all: the effect model folders (each with a model.nud)
typedef struct EffDirs { char (*dir)[160]; u32 n, cap; } EffDirs;
static void eff_dir_add(EffDirs *e, const char *d)
{
    if (e->n == e->cap) e->dir = realloc(e->dir, sizeof *e->dir * (e->cap = e->cap ? e->cap * 2 : 64));
    snprintf(e->dir[e->n++], sizeof e->dir[0], "%s", d);
}
static void eff_walk(const char *path, u32 size, u32 flags, void *user)
{
    (void)size, (void)flags;
    size_t n = strlen(path);
    if (n < 11 || strcmp(path + n - 10, "/model.nud") || !strstr(path, "effect/") || !strstr(path, "/model/")) return;
    if (strncmp(path, "effect/common/", 14) && strncmp(path, "fighter/", 8)) return;
    char d[160];
    snprintf(d, sizeof d, "%.*s", (int)(n - 10), path);
    eff_dir_add(user, d);
}

// --dump: the NUD's meshes and materials as the reader sees them.
static void dump_nud(Sm4shFs *fs, const char *path)
{
    u32 n = 0;
    u8 *b = sm4sh_fs_read(fs, path, &n);
    if (!b) return;
    Sm4shNud nud;
    char err[256];
    if (!sm4sh_nud_parse(b, n, &nud, err, sizeof err)) {
        printf("  %s: %s\n", path, err);
        free(b);
        return;
    }
    printf("  %s: %u meshes, %u bones\n", path, nud.nmeshes, nud.nbones);
    for (u32 i = 0; i < nud.nmeshes; i++) {
        const Sm4shNudMesh *me = &nud.mesh[i];
        f32 c[3] = { 0, 0, 0 };
        u32 nv = 0;
        for (u32 j = 0; j < me->npolys; j++)
            for (u32 k = 0; k < me->poly[j].nverts && me->poly[j].v; k++, nv++)
                for (int q = 0; q < 3; q++) c[q] += me->poly[j].v[k].pos[q];
        if (nv)
            for (int q = 0; q < 3; q++) c[q] /= (f32)nv;
        printf("  mesh %2u %-34s flag %u bind %4d polys %u centre (%.2f %.2f %.2f) sphere (%.2f %.2f %.2f r %.2f)%s\n", i, me->name,
               me->bone_flag, me->single_bind, me->npolys, (double)c[0], (double)c[1], (double)c[2], (double)me->sphere[0],
               (double)me->sphere[1], (double)me->sphere[2], (double)me->sphere[3], sm4sh_mesh_default_visible(me->name) ? "" : " [hidden]");
        for (u32 j = 0; j < me->npolys; j++) {
            const Sm4shNudPoly *p = &me->poly[j];
            u32 col[4] = { 0, 0, 0, 0 };
            for (u32 k = 0; k < p->nverts && p->v; k++)
                for (int q = 0; q < 4; q++) col[q] += p->v[k].col[q];
            for (int q = 0; q < 4; q++) col[q] /= p->nverts ? p->nverts : 1;
            printf("    poly %u verts %4u tris %4u vtype %02x uvtype %02x prim %04x col %02x%02x%02x%02x", j, p->nverts, p->ntri, p->vtype,
                   p->uvtype, p->prim, col[0], col[1], col[2], col[3]);
            for (u32 k = 0; k < p->nmat; k++) {
                const Sm4shNudMat *m = &p->mat[k];
                printf(" | mat%u %08x src %u dst %u at %u/%u ref %u cull %x tex", k, m->flags, m->src_factor, m->dst_factor,
                       m->alpha_test, m->alpha_func, m->alpha_ref, m->cull);
                for (u32 t = 0; t < m->ntex; t++) printf(" %08x/%u/%u%u", m->tex[t].hash, m->tex[t].map_mode, m->tex[t].wrap_s, m->tex[t].wrap_t);
                const Sm4shNudProp *uv = sm4sh_nud_prop(m, "NU_colorSamplerUV");
                if (uv) printf(" uv(%.2f %.2f %.2f %.2f)", (double)uv->v[0], (double)uv->v[1], (double)uv->v[2], (double)uv->v[3]);
                if (getenv("SM4SH_PROPS"))
                    for (u32 q = 0; q < m->nprops; q++) printf(" %s=%.2f", m->prop[q].name, (double)m->prop[q].v[0]);
                if (getenv("SM4SH_DUMP_PROPS"))
                    for (u32 q = 0; q < m->nprops; q++)
                        printf("\n        %s %.3f %.3f %.3f %.3f", m->prop[q].name, (double)m->prop[q].v[0], (double)m->prop[q].v[1],
                               (double)m->prop[q].v[2], (double)m->prop[q].v[3]);
            }
            printf("\n");
            if (getenv("SM4SH_DUMP_WEIGHTS") && p->v) {   // the bones the polygon's vertices are weighted to: bone (vertices, summed weight)
                static f32 wsum[1024];
                static u32 wn[1024];
                memset(wsum, 0, sizeof wsum), memset(wn, 0, sizeof wn);
                for (u32 k = 0; k < p->nverts; k++)
                    for (int q = 0; q < 4; q++)
                        if (p->v[k].weight[q] > 0.0F && p->v[k].bone[q] < 1024) wsum[p->v[k].bone[q]] += p->v[k].weight[q], wn[p->v[k].bone[q]]++;
                printf("        weights:");
                for (u32 q = 0; q < 1024; q++)
                    if (wn[q]) printf(" %u (%u, %.1f)", q, wn[q], (double)wsum[q]);
                printf("\n");
            }
        }
    }
    sm4sh_nud_free(&nud);
    free(b);
}

// --vis: the meshes shown at rest, and per frame of one animation's visibility row.
static void vis_list(const Sm4shFighterModel *m, const char *anim)
{
    u32 *groups = malloc(sizeof *groups * (m->ngroups ? m->ngroups : 1));
    u8 *shown = calloc(m->nmeshes ? m->nmeshes : 1, 1);
    u32 helpers = 0;
    for (u32 b = 0; b < m->nbones; b++) helpers += !strncmp(m->bone_name[b], "HLP_", 4);
    printf("  visibility: %s; %u helper-bone constraints, %u HLP_ bones\n", m->vis ? "material animations" : "names only", m->ncon, helpers);
    for (u32 i = 0; i < m->nmeshes; i++) printf("    %-40s %s\n", m->mesh[i].name, m->mesh[i].visible ? "shown" : "-");
    if (anim) {
        // "-": no animation's row, the defaults on the clock (the blink loop)
        bool clock = !strcmp(anim, "-");
        s32 row = clock ? -1 : sm4sh_model_vis_anim(m, anim);
        printf("  %s: row %d\n", anim, (int)row);
        for (s32 f = 0; (row >= 0 || clock) && f < (clock ? 700 : 300); f += clock ? 1 : 5) {
            u32 n = sm4sh_model_groups_at(m, row, clock ? 0.0F : (f32)f, clock ? (f32)f : 0.0F, groups);
            memset(shown, 0, m->nmeshes);
            for (u32 g = 0; g < n; g++)
                for (u32 i = 0; i < m->nmeshes; i++)
                    if (groups[g] == m->mesh[i].first_group) shown[i] = 1;
            char line[2048];
            int at = snprintf(line, sizeof line, "    f%3d:", (int)f);
            bool diff = false;
            for (u32 i = 0; i < m->nmeshes; i++)
                if (shown[i] != m->mesh[i].visible && at < (int)sizeof line - 80)
                    at += snprintf(line + at, sizeof line - (size_t)at, " %c%s", shown[i] ? '+' : '-', m->mesh[i].name), diff = true;
            if (diff || !clock) printf("%s\n", line);
        }
    }
    free(groups);
    free(shown);
}

static void dump_nut(Sm4shFs *fs, const char *path, const char *png, const char *stem)
{
    u32 n = 0;
    u8 *b = sm4sh_fs_read(fs, path, &n);
    if (!b) return;
    Sm4shNut nut;
    char err[256];
    if (sm4sh_nut_parse(b, n, &nut, err, sizeof err)) {
        for (u32 i = 0; i < nut.ntex; i++) {
            const Sm4shNutTex *t = &nut.tex[i];
            printf("  tex %2u %08x %4ux%-4u nut fmt %2u gx2 %s (%03x) tile %u swizzle %08x pitch %u mips %u\n", i, t->hash,
                   t->surf.width, t->surf.height, t->nut_format, gx2_format_name(t->surf.format), t->surf.format,
                   t->surf.tile_mode, t->surf.swizzle, t->surf.pitch, t->surf.mips);
            u8 *rgba = png ? sm4sh_nut_decode(&nut, i) : NULL;
            if (rgba) {   // --dump --png: every texture of the NUT by its hash
                char out[512];
                snprintf(out, sizeof out, "%s/%s_%08x.png", png, stem, t->hash);
                rm_write_png(out, rgba, t->surf.width, t->surf.height);
                free(rgba);
            }
        }
        sm4sh_nut_free(&nut);
    } else {
        printf("  %s: %s\n", path, err);
    }
    free(b);
}

static bool art(const char *png, const char *what, const char *name, s32 c, bool ok, RmImage *im, int *nart)
{
    if (!ok) {
        printf("art %s %s costume %d: FAILED\n", what, name, (int)c);
        return false;
    }
    (*nart)++;
    if (png) {
        char path[512];
        snprintf(path, sizeof path, "%s/%s_%s_%d.png", png, what, name, (int)c);
        rm_write_png(path, im->rgba, im->w, im->h);
    }
    rm_image_free(im);
    return true;
}

int main(int argc, char **argv)
{
    const char *img = getenv("SM4SH_IMG"), *png = NULL, *only = NULL, *only_stage = NULL;
    bool costumes = false, dump = false, vis = false, regions = false;
    const char *labels = NULL, *figure = NULL;
    const char *vis_anim = NULL, *only_set = NULL, *effect = NULL;
    for (int i = 1; i < argc; i++) {
        if (sm_cache_arg(argc, argv, &i)) continue;   // --cache-dir DIR, --no-cache (sm_cache.h)
        if (!strcmp(argv[i], "--img") && i + 1 < argc) img = argv[++i];
        else if (!strcmp(argv[i], "--png") && i + 1 < argc) png = argv[++i];
        else if (!strcmp(argv[i], "--fighter") && i + 1 < argc) only = argv[++i];
        else if (!strcmp(argv[i], "--stage") && i + 1 < argc) only_stage = argv[++i];
        else if (!strcmp(argv[i], "--set") && i + 1 < argc) only_set = argv[++i];
        else if (!strcmp(argv[i], "--effect") && i + 1 < argc) effect = argv[++i];
        else if (!strcmp(argv[i], "--costumes")) costumes = true;
        else if (!strcmp(argv[i], "--dump")) dump = true;
        else if (!strcmp(argv[i], "--labels") && i + 1 < argc) labels = argv[++i];
        else if (!strcmp(argv[i], "--regions")) regions = true;
        else if (!strcmp(argv[i], "--figure") && i + 1 < argc) figure = argv[++i];
        else if (!strcmp(argv[i], "--vis")) vis = true, vis_anim = i + 1 < argc && (argv[i + 1][0] != '-' || !argv[i + 1][1]) ? argv[++i] : NULL;
        else {
            fprintf(stderr, "usage: sm4shmodeltool [--img IMG] [--png DIR] [--costumes] [--fighter N] [--stage FOLDER] [--dump] [--vis [ANIM]]\n");
            return 2;
        }
    }
    if (!img) img = SM_IMAGE_SM4SH();
    char err[256];
    f64 t_open = now_ms();
    if (sm4sh_open(img, err, sizeof err)) {
        fprintf(stderr, "sm4shmodeltool: %s\n", err);
        return 1;
    }
    Sm4shFs *fs = sm4sh_loader_fs();
    const Sm4shKinds *kinds = sm4sh_fs_kinds(fs);
    if (!kinds) {
        fprintf(stderr, "sm4shmodeltool: unknown fighter kind table\n");
        return 1;
    }
    printf("image %s (%s kinds, opened in %.0f ms)\n", img, kinds->version, now_ms() - t_open);
    if (effect) {   // --effect DIR|all: effect model folders (sm4sh_effect_model_import)
        EffDirs ed = { NULL, 0, 0 };
        if (strcmp(effect, "all")) eff_dir_add(&ed, effect);
        else sm4sh_fs_walk(fs, eff_walk, &ed);
        u32 bad = 0;
        for (u32 k = 0; k < ed.n; k++) {
            Sm4shStageModel sm;
            if (!sm4sh_effect_model_import(fs, ed.dir[k], &sm, err, sizeof err)) {
                printf("effect %s FAILED: %s\n", ed.dir[k], err);
                bad++;
                continue;
            }
            stats_line(ed.dir[k], &sm.rm, &sm.st, sm.load_ms);
            printf("  life %u frames%s, %u parts, %u animated, %s\n", sm.eff_frames, sm.eff_loops ? " (loops)" : "", sm.nparts,
                   sm4sh_stage_anim_count(&sm), sm.mta ? "material tracks" : "no material tracks");
            if (png) write_textures(png, sm.name, &sm.rm);
            if (dump) {
                char path[256];
                snprintf(path, sizeof path, "%s/model.nud", ed.dir[k]);
                dump_nud(fs, path);
            }
            sm4sh_stage_model_free(&sm);
        }
        printf("%u effect model folders, %u failed\n", ed.n, bad);
        free(ed.dir);
        return bad ? 1 : 0;
    }
    if (only_set) {   // --set DIR: one model folder alone (sm4sh_stage_set_import), its meshes and textures
        Sm4shStageModel sm;
        if (!sm4sh_stage_set_import(fs, only_set, NULL, &sm, err, sizeof err)) {
            printf("set %s FAILED: %s\n", only_set, err);
            return 1;
        }
        stats_line(only_set, &sm.rm, &sm.st, sm.load_ms);
        if (png) write_textures(png, sm.name, &sm.rm);
        if (dump) {
            char path[256];
            snprintf(path, sizeof path, "%s/model.nud", only_set);
            dump_nud(fs, path);
        }
        sm4sh_stage_model_free(&sm);
        return 0;
    }
    if (figure && !strcmp(figure, "all")) {   // --figure all: every trophy's text and model (the gallery's provider reads these)
        Sm4shFigure *list;
        u32 n = sm4sh_figure_list(fs, &list), fails = 0, noname = 0, nodesc = 0, noser = 0, skel = 0, texfail = 0, noshown = 0, nbb = 0, onlybb = 0;
        u64 tris = 0, maxtris = 0;
        f64 t0 = now_ms();
        for (u32 i = 0; i < n; i++) {
            noname += !list[i].name[0], nodesc += !list[i].desc[0], noser += !list[i].series[0];
            Sm4shFighterModel m;
            if (!sm4sh_figure_import(fs, list[i].id, &m, err, sizeof err)) {
                printf("trophy %s FAILED: %s\n", list[i].id, err);
                fails++;
                continue;
            }
            u32 groups[4096];
            skel += m.nbones > 1, texfail += m.st.tex_fail != 0, noshown += m.ngroups > 4096 || !sm4sh_model_groups(&m, groups);
            tris += m.st.tris, maxtris = m.st.tris > maxtris ? m.st.tris : maxtris;
            u32 bb = 0, shown = 0;
            for (u32 k = 0; k < m.nmeshes; k++) {
                bool is = strcasestr(m.mesh[k].name, "billboard") != NULL;
                bb += is, shown += !is && m.mesh[k].visible;
            }
            nbb += bb != 0, onlybb += bb && !shown;
            if (bb && !shown) printf("trophy %s: only billboard meshes (%u)\n", list[i].id, bb);
            if (m.st.tex_fail) printf("trophy %s: %u textures failed to decode\n", list[i].id, m.st.tex_fail);
            sm4sh_fighter_model_free(&m);
        }
        for (u32 i = 0; i < n && i < 3; i++)
            printf("  %s | %s | %s | %s | %.60s\n", list[i].id, list[i].name, list[i].series, list[i].released, list[i].desc);
        printf("billboard meshes in %u trophies (hidden), in %u of them nothing else\n", nbb, onlybb);
        printf("trophies: %u, %u failed, %u with a skeleton, %u with a texture that failed, %u with nothing shown; %u without name, "
               "%u without description, %u without series; %llu triangles (most %llu); %.1f ms each\n",
               n, fails, skel, texfail, noshown, noname, nodesc, noser, (unsigned long long)tris, (unsigned long long)maxtris,
               n ? (now_ms() - t0) / n : 0.0);
        free(list);
        return fails ? 1 : 0;
    }
    if (figure) {   // --figure ID: the stand's and the trophy's NUD and NUT (model/figure/<Id>/body/c00)
        char path[160];
        for (int k = 0; k < 2; k++) {
            const char *id = k ? figure : "stand";
            snprintf(path, sizeof path, "model/figure/%s/body/c00/model.nud", id);
            printf("%s\n", id);
            dump_nud(fs, path);
            snprintf(path, sizeof path, "model/figure/%s/body/c00/model.nut", id);
            dump_nut(fs, path, png, id);
        }
        return 0;
    }
    if (labels) {   // --labels NAME|all [--regions] [--png DIR]: the texture labels (sm4sh_skin.h, FRONTEND §3.18)
        f64 area[SK_MAX_LABELS] = { 0 };
        int failed = 0, nf = 0;
        for (int k = 0; k < kinds->n; k++) {
            const char *name = kinds->names[k];
            if ((strcmp(labels, "all") && strcmp(labels, name)) || !sm4sh_costume_count(fs, name)) continue;
            f64 t0 = now_ms();
            SkLabels *l = sm4sh_skin_fighter(name, true, png != NULL, err, sizeof err);
            if (!l) {
                printf("%-14s FAILED: %s\n", name, err);
                failed++;
                continue;
            }
            skb_report(l, name, regions, now_ms() - t0, area);
            nf++;
            Sm4shFighterModel m;
            if (sm4sh_fighter_model_import(fs, name, 0, &m, err, sizeof err)) {
                SkSkin *s = sm4sh_skin_attach(&m, name, 0, 0, false, err, sizeof err);
                u32 present = 0;
                for (u32 r = 1; s && r <= s->lab.nreg; r++) present += s->count[r] != 0;
                printf("  c00 drawn: %u matched, %u alone, %u unlabelled; %u maps; %u of %u regions present\n", s ? s->matched : 0, s ? s->alone : 0,
                       s ? s->unlabelled : 0, s ? s->nmaps : 0, present, s ? s->lab.nreg : 0);
                skb_skin_free(s);
                if (png) {
                    Sm4shSkinIn si;
                    sm4sh_skin_in(&m, &si);
                    char dir[1024];
                    snprintf(dir, sizeof dir, "%s/%s", png, name);
                    printf("  wrote %u overlays under %s\n", skb_write_overlays(l, &m.rm, si.texname, dir), dir);
                    sm4sh_skin_in_free(&si);
                }
                sm4sh_fighter_model_free(&m);
            }
            skb_labels_free(l);
        }
        if (nf > 1) {
            const SkTaxonomy *t = sk_taxonomy();
            printf("sm4shmodeltool --labels: %d fighters (%d failed); mean area share per label:\n", nf, failed);
            for (u32 lb = 1; lb < SK_MAX_LABELS; lb++)
                if (area[lb] > 0.0) printf("  %-20s %5.1f%%\n", sk_label_name(t, (u8)lb), 100.0 * area[lb] / nf);
        }
        return failed ? 1 : 0;
    }
    if (png) rm_mkdirs(png);
    int fails = 0, models = 0, skipped = 0, art_fails = 0, nart = 0;
    Sm4shModelStats tot;
    memset(&tot, 0, sizeof tot);
    f64 t_all = now_ms(), fighter_ms = 0, art_ms = 0;
    for (int k = 0; k < kinds->n; k++) {
        const char *name = kinds->names[k];
        if (only && strcmp(only, name) && (only[0] < '0' || only[0] > '9' || atoi(only) != k)) continue;
        s32 nc = sm4sh_costume_count(fs, name);
        if (!nc) {
            printf("%-12s (kind %2d) no model/body files: skipped\n", name, k);
            skipped++;
            continue;
        }
        for (s32 c = 0; c < (costumes ? nc : 1); c++) {
            Sm4shFighterModel m;
            char what[64];
            snprintf(what, sizeof what, "%s c%02d/%d", name, (int)c, (int)nc);
            if (!sm4sh_fighter_model_import(fs, name, c, &m, err, sizeof err)) {
                printf("%-22s FAILED: %s\n", what, err);
                fails++;
                continue;
            }
            models++;
            fighter_ms += m.load_ms;
            stats_line(what, &m.rm, &m.st, m.load_ms);
            tot.meshes += m.st.meshes, tot.polys += m.st.polys, tot.tris += m.st.tris, tot.textures += m.st.textures;
            tot.tex_fail += m.st.tex_fail, tot.unknown_vtype += m.st.unknown_vtype, tot.unknown_prim += m.st.unknown_prim;
            if (m.st.slots > tot.slots) tot.slots = m.st.slots;
            if (vis) vis_list(&m, vis_anim);
            if (png && !dump) {
                char stem[64];
                snprintf(stem, sizeof stem, "%s_c%02d", name, (int)c);
                write_textures(png, stem, &m.rm);
            }
            if (dump) {
                char path[160];
                snprintf(path, sizeof path, "fighter/%s/model/body/c%02d/model.nud", name, (int)c);
                dump_nud(fs, path);
                snprintf(path, sizeof path, "fighter/%s/model/body/c%02d/model.nut", name, (int)c);
                char stem[64];
                snprintf(stem, sizeof stem, "%s_c%02d", name, (int)c);
                dump_nut(fs, path, png, stem);
                for (u32 b = 0; b < m.nbones && (b < 8 || getenv("SM4SH_DUMP_WEIGHTS")); b++)
                    printf("  bone %u %s parent %d bind t (%.2f %.2f %.2f)\n", b, m.bone_name[b], m.parent ? m.parent[b] : -1, (double)m.bind[b].m[0][3],
                           (double)m.bind[b].m[1][3], (double)m.bind[b].m[2][3]);
            }
            sm4sh_fighter_model_free(&m);
        }
        // art: costume 0 (every costume the menus offer with --costumes)
        s32 na = sm4sh_art_costume_count(fs, name);
        if (costumes && na && na != nc) printf("%-12s %d model costumes, %d with art\n", name, (int)nc, (int)na);
        for (s32 c = 0; c < (costumes ? na : na > 0); c++) {
            static const char *const kWhat[SM4SH_ART_COUNT] = { "icon", "portrait", "render", "stock" };
            for (u32 s = 0; s < SM4SH_ART_COUNT; s++) {
                RmImage im;
                if (!sm4sh_art_exists(fs, s, name, c)) {
                    printf("art %s %s costume %d: none in the archive\n", kWhat[s], name, (int)c);
                    continue;
                }
                f64 ta = now_ms();
                bool ok = sm4sh_art_import(fs, s, name, c, &im);
                art_ms += now_ms() - ta;
                art_fails += !art(png, kWhat[s], name, c, ok, &im, &nart);
            }
        }
        if (!na) printf("%-12s no art (a form or an enemy)\n", name);
    }
    printf("fighters: %d models in %.0f ms (%.1f ms each), %d failed, %d kinds skipped; meshes %u polys %u tris %u textures %u "
           "(fail %u), most slots %u, guessed forms %u/%u\n",
           models, fighter_ms, models ? fighter_ms / models : 0.0, fails, skipped, tot.meshes, tot.polys, tot.tris, tot.textures,
           tot.tex_fail, tot.slots, tot.unknown_vtype, tot.unknown_prim);
    printf("art: %d pieces in %.0f ms (%.2f ms each), %d failed\n", nart, art_ms, nart ? art_ms / nart : 0.0, art_fails);
    static const char *const kStages[] = { "End_f", "BattleField_f" };
    int stage_fails = 0;
    for (size_t s = 0; s < (only_stage ? 1 : sizeof kStages / sizeof *kStages); s++) {
        if (only && !only_stage) break;
        const char *folder = only_stage ? only_stage : kStages[s];
        Sm4shStageModel sm;
        if (!sm4sh_stage_model_import(fs, folder, &sm, err, sizeof err)) {
            printf("stage %-16s FAILED: %s\n", folder, err);
            stage_fails++;
            continue;
        }
        char what[64];
        snprintf(what, sizeof what, "stage %s", folder);
        stats_line(what, &sm.rm, &sm.st, sm.load_ms);
        printf("  %u model folders, %u near parts, %u far parts\n", sm.nmodels, sm.nparts, sm.nbg);
        if (png) write_textures(png, folder, &sm.rm);
        for (u32 k = 0; dump && k < sm.nmodels; k++) {
            char path[256], dir[128];
            sm4sh_stage_dir(folder, dir, sizeof dir);   // stage/melee/<F>, or stage/end/<F> for "end/<F>"
            snprintf(path, sizeof path, "%s/model/%s/model.nud", dir, sm.model_name[k]);
            dump_nud(fs, path);
        }
        sm4sh_stage_model_free(&sm);
    }
    printf("total %.0f ms\n", now_ms() - t_all);
    return fails || art_fails || stage_fails ? 1 : 0;
}
