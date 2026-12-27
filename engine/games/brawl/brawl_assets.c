// brawl_assets.c — Brawl's asset catalogue: see brawl_assets.h and research/assets.md. Render side (brawlrender): libm
// allowed, never linked into the sim.
#include "brawl_assets.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "brawl_adventure.h"
#include "brawl_arc.h"
#include "brawl_brres.h"
#include "brawl_disc.h"
#include "brawl_game.h"
#include "brawl_mdl0.h"
#include "sm_assets.h"
#include "sm_be.h"
#include "sm_cache.h"
#include "sm_hit.h"
#include "sm_json.h"
#include "sm_path.h"

#define CAT_VERSION 8u   // (3: the effect banks' EFLS entries; 4: level objects roled by their placement records; 8: both, past the branches' 4 and 7) bump whenever what the indexer writes changes (not only the role files: they are in the key already)

static f64 now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (f64)ts.tv_sec * 1e3 + (f64)ts.tv_nsec * 1e-6;
}

static bool ends_with(const char *s, const char *t)
{
    size_t a = strlen(s), b = strlen(t);
    return a >= b && !strcasecmp(s + a - b, t);
}

static void append(char *dst, size_t n, const char *s)
{
    size_t l = strlen(dst);
    if (!*s || l + 3 >= n) return;
    snprintf(dst + l, n - l, "%s%s", l ? "; " : "", s);
}

// --- role files ---------------------------------------------------------------------------------------------------------

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == '\t')) s[--n] = 0;
    size_t k = 0;
    while (s[k] == ' ' || s[k] == '\t') k++;
    if (k) memmove(s, s + k, n - k + 1);
}

// Split "a | b | c" into at most max fields (in place).
static int fields(char *line, char **f, int max)
{
    int n = 0;
    char *p = line;
    while (n < max) {
        char *bar = strstr(p, " |");
        f[n++] = p;
        if (!bar || n == max) break;
        *bar = 0;
        p = bar + 2;
        if (*p == ' ') p++;
    }
    for (int i = 0; i < n; i++) trim(f[i]);
    return n;
}

typedef struct RoleLine {
    char cat[16], role[64], ev[12], ref[128], note[256];
} RoleLine;

typedef struct Ground {
    s32 index;
    char node[48], task[64];
    RoleLine r;
} Ground;

// "model <index>[-<last>][ <bone name>] | ..." (model data indices) or "name <MDL0 name>[*][ <bone name>] | ..." (a name, or
// every name with that prefix)
typedef struct HandRole {
    s32 index, last;        // index -1: by name
    char model[48], bone[48];
    bool prefix;
    RoleLine r;
} HandRole;

static bool hand_match(const HandRole *h, s32 index, const char *model)
{
    if (h->index >= 0) return index >= h->index && index <= h->last;
    return h->prefix ? !strncmp(model, h->model, strlen(h->model)) : !strcmp(model, h->model);
}

typedef struct StageRoles {
    char module[32], display[64], pacs[256];
    Ground *g;
    u32 ng;
    HandRole *h;
    u32 nh;
    char var[16][2][48];    // "file <STEM> | <variant name>"
    u32 nvar;
} StageRoles;

typedef struct NameRole { char key[48], name[64], ref[128], note[192]; } NameRole;   // "enemy" / "item" / "level" lines

static void roleline(RoleLine *r, char **f, int n, int at)
{
    memset(r, 0, sizeof *r);
    if (n > at) snprintf(r->cat, sizeof r->cat, "%s", f[at]);
    if (n > at + 1) snprintf(r->role, sizeof r->role, "%s", f[at + 1]);
    if (n > at + 2) snprintf(r->ev, sizeof r->ev, "%s", f[at + 2]);
    if (n > at + 3) snprintf(r->ref, sizeof r->ref, "%s", f[at + 3]);
    if (n > at + 4) snprintf(r->note, sizeof r->note, "%s", f[at + 4]);
}

static bool stage_roles_load(const char *path, StageRoles *r)
{
    memset(r, 0, sizeof *r);
    FILE *fp = fopen(path, "r");
    if (!fp) return false;
    char line[1024];
    u32 capg = 0, caph = 0;
    while (fgets(line, sizeof line, fp)) {
        trim(line);
        if (!*line || *line == '#') continue;
        char *f[10];
        if (!strncmp(line, "stage ", 6)) {
            int n = fields(line + 6, f, 3);
            snprintf(r->module, sizeof r->module, "%s", f[0]);
            if (n > 1) snprintf(r->display, sizeof r->display, "%s", f[1]);
            if (n > 2) snprintf(r->pacs, sizeof r->pacs, "%s", f[2]);
        } else if (!strncmp(line, "ground ", 7)) {
            int n = fields(line + 7, f, 9);
            if (n < 3) continue;
            if (r->ng >= capg) capg = capg ? capg * 2 : 32, r->g = realloc(r->g, sizeof *r->g * capg);
            Ground *g = &r->g[r->ng++];
            memset(g, 0, sizeof *g);
            g->index = atoi(f[0]);
            snprintf(g->node, sizeof g->node, "%s", f[1]);
            snprintf(g->task, sizeof g->task, "%s", f[2]);
            roleline(&g->r, f, n, 3);
        } else if (!strncmp(line, "model ", 6) || !strncmp(line, "name ", 5)) {
            bool byname = *line == 'n';
            int n = fields(line + (byname ? 5 : 6), f, 6);
            if (n < 2) continue;
            if (r->nh >= caph) caph = caph ? caph * 2 : 16, r->h = realloc(r->h, sizeof *r->h * caph);
            HandRole *h = &r->h[r->nh++];
            memset(h, 0, sizeof *h);
            char a[48] = "", b[48] = "";
            sscanf(f[0], "%47s %47s", a, b);
            h->index = byname ? -1 : atoi(a);
            h->last = strchr(a, '-') ? atoi(strchr(a, '-') + 1) : h->index;
            if (byname) {
                size_t l = strlen(a);
                h->prefix = l && a[l - 1] == '*';
                if (h->prefix) a[l - 1] = 0;
                snprintf(h->model, sizeof h->model, "%s", a);
            }
            snprintf(h->bone, sizeof h->bone, "%s", b);
            roleline(&h->r, f, n, 1);
        } else if (!strncmp(line, "file ", 5) && r->nvar < 16) {
            int n = fields(line + 5, f, 2);
            snprintf(r->var[r->nvar][0], sizeof r->var[0][0], "%s", f[0]);
            snprintf(r->var[r->nvar][1], sizeof r->var[0][1], "%s", n > 1 ? f[1] : f[0]);
            r->nvar++;
        }
    }
    fclose(fp);
    return true;
}

static void stage_roles_free(StageRoles *r)
{
    free(r->g);
    free(r->h);
    memset(r, 0, sizeof *r);
}

// "<kind> <key> | <name> | <ref> | <note>" lines of one file (enemies.roles, items.roles, levels.roles)
static u32 names_load(const char *path, const char *kind, NameRole **out)
{
    *out = NULL;
    FILE *fp = fopen(path, "r");
    if (!fp) return 0;
    char line[1024];
    u32 n = 0, cap = 0;
    size_t kl = strlen(kind);
    while (fgets(line, sizeof line, fp)) {
        trim(line);
        if (strncmp(line, kind, kl) || line[kl] != ' ') continue;
        char *f[4];
        int k = fields(line + kl + 1, f, 4);
        if (n >= cap) cap = cap ? cap * 2 : 64, *out = realloc(*out, sizeof **out * cap);
        NameRole *e = &(*out)[n++];
        memset(e, 0, sizeof *e);
        snprintf(e->key, sizeof e->key, "%s", f[0]);
        if (k > 1) snprintf(e->name, sizeof e->name, "%s", f[1]);
        if (k > 2) snprintf(e->ref, sizeof e->ref, "%s", f[2]);
        if (k > 3) snprintf(e->note, sizeof e->note, "%s", f[3]);
    }
    fclose(fp);
    return n;
}

static const NameRole *name_find(const NameRole *t, u32 n, const char *key)
{
    for (u32 i = 0; i < n; i++)
        if (!strcasecmp(t[i].key, key)) return &t[i];
    return NULL;
}

// The categories (research/assets.md's table, Melee's names) and their browser groups.
static const struct { const char *cat, *group; } kCats[] = {
    { "geometry", "stage geometry" }, { "platform", "platforms" },   { "backdrop", "backdrops" },     { "sky", "skies" },
    { "prop", "props" },              { "moving", "moving objects" }, { "hazard", "hazards" },        { "effect", "stage effects" },
    { "enemy", "enemies" },           { "logic", "logic" },          { "reflection", "reflection" }, { "unused", "unused by the game" },
    { "object", "level objects" },    { "unknown", "not yet understood" },
};

static const char *cat_group(const char *cat)
{
    for (size_t i = 0; i < sizeof kCats / sizeof kCats[0]; i++)
        if (!strcmp(kCats[i].cat, cat)) return kCats[i].group;
    return "not yet understood";
}

static u8 ev_of(const char *ev)
{
    if (!strcmp(ev, "traced")) return BASSET_EV_TRACED;
    if (!strcmp(ev, "inferred")) return BASSET_EV_INFERRED;
    return BASSET_EV_UNKNOWN;
}

// --- the build ----------------------------------------------------------------------------------------------------------

// A model found in an archive: what the indexer knows of it without importing it.
typedef struct ModelInfo {
    const char *arcpath;       // the BRRES's child path
    s16 btype, bindex;         // the BRRES child's type and index
    const char *arcname;       // the ARC that holds the BRRES ("2", "EnmKuriboBrres", "ef_StgBattleField")
    const char *arcname0;      // the one above it ("" at the top)
    char model[48];
    u32 nbones, ndraws;
    BrawlMdlBone *bone;        // (borrowed from the open MDL0 for the callback)
    BrawlMdlDraw *draw;
    u16 nclips;                // CHR0s: its own BRRES's and the ARC's animation BRRES's (brawl_asset_model_load's order)
    bool own_anim;             // a CHR0 / VIS0 / CLR0 / SRT0 / PAT0 named after the model (it animates by itself)
    Vec3 *dmin, *dmax;         // stages: each draw call's bounds at rest in the stage's space (NULL: not imported)
} ModelInfo;

typedef struct Bound { char model[33], bone[33]; u32 planes, floors, drop; } Bound;   // a bone-bound collision object

typedef struct Build {
    BrawlAssetCat *c;
    u32 cap;
    const char *roles_dir;
    char **files;
    u32 nfiles, capfiles;
    NameRole *enemies, *items, *levels;
    u32 nenemies, nitems, nlevels;
    // the enemies seen (listed once): their ARC name and asset index, and the files they appear in
    struct { char name[48]; u32 asset, nfiles; } *seen;
    u32 nseen, capseen;
    // per archive
    const char *file;
    u8 src;
    const StageRoles *sr;
    char stem[48], display[96];
    Bound bound[64];
    u32 nbound;
    struct Floor { f32 x0, x1, y; bool drop; } floor[512];   // the stage's floors not bound to a bone (world space)
    u32 nfloor;
    char area[48];             // a Subspace level's area (its effect archive's name)
    StageRoles adv;            // adventure.roles: the level objects by name
    struct { char id[16], area[32]; } lvarea[512];   // each level file's area, where it has an effect archive of its own
    u32 nlvarea;
    BrawlAdvLevel lv;          // a level file's placement records (brawl_adventure.h), while it is indexed
    bool has_lv;
} Build;

enum { SRC_STAGE, SRC_LEVEL, SRC_ADVCOMMON, SRC_ITEM, SRC_ITEMCOMMON, SRC_EFFECT, SRC_MENU, SRC_COLL = 0xFE };   // (SRC_COLL: a stage's collision pass)

static BrawlAsset *push(Build *b)
{
    if (b->c->n >= b->cap) {
        b->cap = b->cap ? b->cap * 2 : 1024;
        b->c->e = realloc(b->c->e, sizeof *b->c->e * b->cap);
    }
    BrawlAsset *e = &b->c->e[b->c->n++];
    memset(e, 0, sizeof *e);
    e->bone = -1;
    snprintf(e->file, sizeof e->file, "%s", b->file);
    return e;
}

static BrawlAsset *push_model(Build *b, const ModelInfo *mi, const char *cat, const char *name, u8 ev, const char *ref, const char *group)
{
    BrawlAsset *e = push(b);
    e->type = BASSET_MODEL;
    snprintf(e->arcpath, sizeof e->arcpath, "%s", mi->arcpath);
    snprintf(e->model, sizeof e->model, "%s", mi->model);
    snprintf(e->node, sizeof e->node, "%s/%s", mi->arcpath, mi->model);
    e->nclips = mi->nclips;
    e->ndraw = mi->ndraws;
    e->kind = (mi->nclips || mi->own_anim) ? BASSET_KIND_ANIMATED : BASSET_KIND_MODEL;
    e->evidence = ev;
    snprintf(e->role, sizeof e->role, "%s", !strcmp(cat, "unknown") ? "" : cat);
    snprintf(e->name, sizeof e->name, "%s", name);
    snprintf(e->ref, sizeof e->ref, "%s", ref);
    snprintf(e->group, sizeof e->group, "%s", group);
    return e;
}

static bool in_subtree(const ModelInfo *mi, u32 node, u32 root)
{
    for (u32 k = 0; k < 256 && node < mi->nbones; k++) {
        if (node == root) return true;
        if (mi->bone[node].parent < 0) return false;
        node = (u32)mi->bone[node].parent;
    }
    return false;
}

static u32 subtree_draws(const ModelInfo *mi, u32 root)
{
    u32 n = 0;
    for (u32 d = 0; d < mi->ndraws; d++) n += in_subtree(mi, mi->draw[d].vis, root);
    return n;
}

static s32 bone_find(const ModelInfo *mi, const char *name)
{
    for (u32 i = 0; i < mi->nbones; i++)
        if (!strcmp(mi->bone[i].name, name)) return (s32)i;
    return -1;
}

// A bone asset under model asset `parent` (its draws move from the model's count to the bone's).
static BrawlAsset *push_bone(Build *b, u32 parent, const ModelInfo *mi, u32 bone, const char *cat, const char *name, u8 ev, const char *ref,
                             const char *group)
{
    char node[64];
    snprintf(node, sizeof node, "%s/%s/j%u", mi->arcpath, mi->model, (unsigned)bone);
    for (u32 i = parent; i < b->c->n; i++)
        if (!strcmp(b->c->e[i].node, node) && !strcmp(b->c->e[i].file, b->file)) return NULL;   // (named twice)
    u32 nd = subtree_draws(mi, bone);
    BrawlAsset *e = push(b);
    BrawlAsset *p = &b->c->e[parent];
    e->type = BASSET_BONE;
    snprintf(e->arcpath, sizeof e->arcpath, "%s", mi->arcpath);
    snprintf(e->model, sizeof e->model, "%s", mi->model);
    snprintf(e->node, sizeof e->node, "%s", node);
    e->bone = (s32)bone;
    e->nclips = mi->nclips;
    e->kind = p->kind;
    e->evidence = ev;
    e->ndraw = nd;
    p->ndraw = p->ndraw > nd ? p->ndraw - nd : 0;
    snprintf(e->role, sizeof e->role, "%s", !strcmp(cat, "unknown") ? "" : cat);
    snprintf(e->name, sizeof e->name, "%s", name);
    snprintf(e->ref, sizeof e->ref, "%s", ref);
    snprintf(e->group, sizeof e->group, "%s", group);
    snprintf(e->note, sizeof e->note, "bone %s of %s (%s)", mi->bone[bone].name, mi->model, p->name);
    return e;
}

// The collision data's bone-bound objects (brawl_stage.h: header 0x28, point 8, plane 0x10, object 0x6C bytes; an object's
// model name at 0x2C, its bone's at 0x4C). Planes: type low bits 1 floor; material flags byte 0x01 drop through.
static void collect_bound(Build *b, const u8 *d, u32 sz)
{
    if (sz < 0x28) return;
    s32 np = be_s16(d), npl = be_s16(d + 2), nob = be_s16(d + 4);
    u32 po = be_u32(d + 8), plo = be_u32(d + 12), oo = be_u32(d + 16);
    if (np < 0 || npl < 0 || nob < 0 || po != 0x28 || plo != po + 8u * (u32)np || oo != plo + 16u * (u32)npl || oo + 0x6Cu * (u32)nob > sz) return;
    for (s32 k = 0; k < nob && b->nbound < 64; k++) {
        const u8 *o = d + oo + 0x6C * (u32)k;
        if (!o[0x2C]) {   // a static object: its floors in world space (the stage's lines)
            s32 first = be_s16(o), cnt = be_s16(o + 2);
            for (s32 q = first; q >= 0 && q < first + cnt && q < npl && b->nfloor < 512; q++) {
                const u8 *pl = d + plo + 16u * (u32)q;
                s32 p0 = be_s16(pl), p1 = be_s16(pl + 2);
                if (!(be_u16(pl + 12) & 1) || p0 < 0 || p1 < 0 || p0 >= np || p1 >= np) continue;
                f32 x0 = be_f32(d + po + 8u * (u32)p0), y0 = be_f32(d + po + 8u * (u32)p0 + 4);
                f32 x1 = be_f32(d + po + 8u * (u32)p1), y1 = be_f32(d + po + 8u * (u32)p1 + 4);
                struct Floor *fl = &b->floor[b->nfloor++];
                fl->x0 = x0 < x1 ? x0 : x1, fl->x1 = x0 < x1 ? x1 : x0, fl->y = (y0 + y1) * 0.5F;
                fl->drop = (pl[14] & 1) != 0;
            }
            continue;
        }
        Bound *x = &b->bound[b->nbound++];
        memset(x, 0, sizeof *x);
        memcpy(x->model, o + 0x2C, 32);
        memcpy(x->bone, o + 0x4C, 32);
        s32 first = be_s16(o), cnt = be_s16(o + 2);
        for (s32 q = first; q >= 0 && q < first + cnt && q < npl; q++) {
            const u8 *pl = d + plo + 16u * (u32)q;
            u16 type = be_u16(pl + 12);
            x->planes++;
            if (type & 1) x->floors++, x->drop += (pl[14] & 1) != 0;
        }
    }
}

// --- archive walk -------------------------------------------------------------------------------------------------------

static void on_model(Build *b, const ModelInfo *mi);

// The element of child i ("<type>.<index>", "~<n>" for a repeat of both among the children that hold data)
static void child_elem(const BrawlArc *a, u32 i, char *out, size_t n)
{
    const BrawlArcChild *c = &a->child[i];
    u32 nth = 0;
    for (u32 k = 0; k < i; k++)
        if (a->child[k].redirect < 0 && a->child[k].type == c->type && a->child[k].index == c->index) nth++;
    if (nth) snprintf(out, n, "%d.%d~%u", c->type, c->index, (unsigned)nth);
    else snprintf(out, n, "%d.%d", c->type, c->index);
}

static void on_brres(Build *b, const BrawlArc *a, u32 child, const BrawlBres *br, const char *arcpath, const char *arcname, const char *arcname0)
{
    int nm = brawl_bres_count(br, "3DModels(NW4R)");
    if (nm <= 0) return;
    // clips: its own CHR0s, then the ARC's animation BRRES's (type 4) when it is a model BRRES
    u32 nclips = (u32)(brawl_bres_count(br, "AnmChr(NW4R)") > 0 ? brawl_bres_count(br, "AnmChr(NW4R)") : 0);
    for (u32 i = 0; i < a->nchildren; i++) {
        if ((s32)i == (s32)child || a->child[i].type != 4) continue;
        u8 *own = NULL;
        u32 sz;
        const u8 *d = brawl_arc_child_bytes(a, i, &sz, &own);
        BrawlBres s;
        if (d && !memcmp(d, "bres", 4) && brawl_bres_open(&s, d, sz)) {
            int k = brawl_bres_count(&s, "AnmChr(NW4R)");
            nclips += k > 0 ? (u32)k : 0;
        }
        free(own);
    }
    for (int k = 0; k < nm; k++) {
        const char *name;
        u32 msize;
        const u8 *mdl = brawl_bres_file(br, "3DModels(NW4R)", k, &name, &msize);
        BrawlMdl md;
        char err[128];
        memset(&md, 0, sizeof md);
        if (!mdl || !name || !brawl_mdl_open(&md, br, mdl, msize, err, sizeof err)) continue;
        ModelInfo mi;
        memset(&mi, 0, sizeof mi);
        mi.arcpath = arcpath;
        mi.btype = a->child[child].type, mi.bindex = a->child[child].index;
        mi.arcname = arcname, mi.arcname0 = arcname0;
        snprintf(mi.model, sizeof mi.model, "%s", name);
        mi.nbones = md.nbones, mi.bone = md.bone;
        mi.ndraws = md.ndraws, mi.draw = md.draw;
        mi.nclips = (u16)(nclips > 0xFFFF ? 0xFFFF : nclips);
        static const char *const kAnm[] = { "AnmChr(NW4R)", "AnmVis(NW4R)", "AnmClr(NW4R)", "AnmTexSrt(NW4R)", "AnmTexPat(NW4R)" };
        for (size_t q = 0; q < 5 && !mi.own_anim; q++) {
            u32 s;
            char alt[96];
            snprintf(alt, sizeof alt, "%s__1", name);
            mi.own_anim = brawl_bres_find(br, kAnm[q], name, &s) || brawl_bres_find(br, kAnm[q], alt, &s);
        }
        RmModel rm;
        rm_init(&rm);
        if (b->src == SRC_STAGE && mi.ndraws) {
            // the draws' bounds at rest (no textures: an empty library), for what the collision's floors say of it
            static BrawlTexLib none;
            if (brawl_mdl_import(&md, &rm, &none)) {
                RmMtx34 *world = malloc(sizeof *world * (md.nbones ? md.nbones : 1));
                Mat43 *pal = malloc(sizeof *pal * (md.skin.nslots ? md.skin.nslots : 1));
                brawl_mdl_rest_world(&md, world);
                brawl_mdl_palette(&md, world, pal);
                mi.dmin = malloc(sizeof *mi.dmin * md.ndraws), mi.dmax = malloc(sizeof *mi.dmax * md.ndraws);
                for (u32 d = 0; d < md.ndraws; d++) {
                    mi.dmin[d] = (Vec3){ 1e30F, 1e30F, 1e30F }, mi.dmax[d] = (Vec3){ -1e30F, -1e30F, -1e30F };
                    s32 part = md.draw[d].part;
                    if (part < 0 || (u32)part >= rm.np) continue;
                    const RmPart *pt = &rm.p[part];
                    for (u32 q = pt->first_draw; q < pt->first_draw + pt->ndraws && q < rm.nd; q++)
                        for (u32 v = rm.d[q].first; v < rm.d[q].first + rm.d[q].count && v < rm.nv; v++) {
                            const RmVertex *x = &rm.v[v];
                            Vec3 w = mat43_apply(&pal[x->bone < md.skin.nslots ? x->bone : 0], (Vec3){ x->pos[0], x->pos[1], x->pos[2] });
                            const f32 *pw = &w.x;
                            for (int c = 0; c < 3; c++) {
                                if (pw[c] < (&mi.dmin[d].x)[c]) (&mi.dmin[d].x)[c] = pw[c];
                                if (pw[c] > (&mi.dmax[d].x)[c]) (&mi.dmax[d].x)[c] = pw[c];
                            }
                        }
                }
                free(world);
                free(pal);
            }
        }
        if (mi.ndraws) on_model(b, &mi);
        rm_free(&rm);
        free(mi.dmin), free(mi.dmax);
        brawl_mdl_close(&md);
    }
}

static void walk(Build *b, const BrawlArc *a, const char *prefix, const char *arcname, const char *arcname0, int depth)
{
    for (u32 i = 0; i < a->nchildren; i++) {
        if (a->child[i].redirect >= 0) continue;
        char el[24], path[48];
        child_elem(a, i, el, sizeof el);
        snprintf(path, sizeof path, "%s%s%s", prefix, *prefix ? "/" : "", el);
        u8 *own = NULL;
        u32 sz;
        const u8 *d = brawl_arc_child_bytes(a, i, &sz, &own);
        if (!d || sz < 4) {
            free(own);
            continue;
        }
        if (!memcmp(d, "bres", 4)) {
            BrawlBres br;
            if (b->src != SRC_COLL && brawl_bres_open(&br, d, sz)) on_brres(b, a, i, &br, path, arcname, arcname0);
        } else if (!memcmp(d, "ARC", 3) && depth < 5) {
            BrawlArc in;
            if (brawl_arc_parse(d, sz, &in)) {
                walk(b, &in, path, in.name, arcname, depth + 1);
                brawl_arc_free(&in);
            }
        } else if (b->src == SRC_COLL && a->child[i].type == 1) {
            collect_bound(b, d, sz);
        }
        free(own);
    }
}

// Every child ARC name under a (one level): a level's effect archive names its area ("ef_AdvJungle")
static void find_area(const BrawlArc *a, char *out, size_t n, int depth)
{
    for (u32 i = 0; i < a->nchildren && !*out; i++) {
        if (a->child[i].redirect >= 0 || (a->child[i].type != 8 && depth == 1)) continue;
        u8 *own = NULL;
        u32 sz;
        const u8 *d = brawl_arc_child_bytes(a, i, &sz, &own);
        if (d && sz > 4 && !memcmp(d, "ARC", 3)) {
            BrawlArc in;
            if (brawl_arc_parse(d, sz, &in)) {
                if (!strncmp(in.name, "ef_Adv", 6)) snprintf(out, n, "%s", in.name + 6);
                else if (depth < 1) find_area(&in, out, n, depth + 1);
                brawl_arc_free(&in);
            }
        }
        free(own);
    }
}

static bool index_file(Build *b, const char *path)
{
    u32 size;
    u8 *file = brawl_fs_read(brawl_fs(), path, &size);
    if (!file) return false;
    BrawlArc a;
    bool ok = brawl_arc_parse(file, size, &a);
    free(file);
    if (!ok) return false;
    b->file = path;
    b->nbound = 0;
    b->c->nfiles++;
    if (b->src == SRC_LEVEL) {
        b->area[0] = 0;
        find_area(&a, b->area, sizeof b->area, 0);
        const char *stem = strrchr(path, '/');
        stem = stem ? stem + 1 : path;
        if (b->area[0] && b->nlvarea < 512) {
            snprintf(b->lvarea[b->nlvarea].id, sizeof b->lvarea[0].id, "%.*s", (int)strcspn(stem, "."), stem);
            snprintf(b->lvarea[b->nlvarea].area, sizeof b->lvarea[0].area, "%s", b->area);
            b->nlvarea++;
        }
    }
    if (b->src == SRC_LEVEL) {
        char e[64];
        b->has_lv = brawl_adv_level_open(&a, &b->lv, e, sizeof e);
    }
    walk(b, &a, "", a.name, "", 0);
    if (b->has_lv) brawl_adv_level_free(&b->lv);
    b->has_lv = false;
    brawl_arc_free(&a);
    return true;
}

// --- per source: stages -------------------------------------------------------------------------------------------------

// What the stage's static floors say of a piece (its draws' bounds at rest): the floors lying on it (each floor's ends
// inside its x range, the floor at its top surface for a drop-through floor, inside its height for a solid one), and a
// piece about as wide as those floors (a background box holds every floor and is no platform). *far: its furthest
// coordinate from the origin. False when the piece has no bounds.
typedef struct OnFloors { u32 drop, solid; f32 x0, x1, y, far; } OnFloors;
static bool floors_on(const Build *b, const ModelInfo *mi, OnFloors *o)
{
    memset(o, 0, sizeof *o);
    if (!mi->dmin) return false;
    Vec3 mn = { 1e30F, 1e30F, 1e30F }, mx = { -1e30F, -1e30F, -1e30F };
    for (u32 d = 0; d < mi->ndraws; d++)
        for (int c = 0; c < 3; c++) {
            if ((&mi->dmin[d].x)[c] < (&mn.x)[c]) (&mn.x)[c] = (&mi->dmin[d].x)[c];
            if ((&mi->dmax[d].x)[c] > (&mx.x)[c]) (&mx.x)[c] = (&mi->dmax[d].x)[c];
        }
    if (mn.x > mx.x) return false;
    for (int c = 0; c < 3; c++) {
        f32 a = (&mn.x)[c] < 0 ? -(&mn.x)[c] : (&mn.x)[c], z = (&mx.x)[c] < 0 ? -(&mx.x)[c] : (&mx.x)[c];
        if (a > o->far) o->far = a;
        if (z > o->far) o->far = z;
    }
    f32 w = mx.x - mn.x, sumd = 0.0F, sums = 0.0F;
    o->x0 = 1e30F, o->x1 = -1e30F;
    for (u32 i = 0; i < b->nfloor; i++) {
        const struct Floor *f = &b->floor[i];
        if (f->x0 < mn.x - 2.0F || f->x1 > mx.x + 2.0F) continue;
        bool on = f->drop ? f->y >= mx.y - 4.0F && f->y <= mx.y + 2.0F : f->y >= mn.y - 1.0F && f->y <= mx.y + 2.0F;
        if (!on) continue;
        if (f->drop) o->drop++, sumd += f->x1 - f->x0;
        else o->solid++, sums += f->x1 - f->x0;
        if (f->x0 < o->x0) o->x0 = f->x0;
        if (f->x1 > o->x1) o->x1 = f->x1;
        o->y = f->y;
    }
    // about as wide as the floors it carries
    if (o->solid && w > 3.0F * sums + 40.0F) o->solid = 0;
    if (o->drop && w > 2.5F * sumd + 20.0F) o->drop = 0;
    return true;
}

// What the collision bound to a model (all its bones) says: planes, floors, drop-through floors.
static void bound_sum(const Build *b, const char *model, u32 *planes, u32 *floors, u32 *drop, u32 *objs)
{
    *planes = *floors = *drop = *objs = 0;
    for (u32 i = 0; i < b->nbound; i++)
        if (!strcmp(b->bound[i].model, model)) *planes += b->bound[i].planes, *floors += b->bound[i].floors, *drop += b->bound[i].drop, (*objs)++;
}

static void stage_model(Build *b, const ModelInfo *mi)
{
    const StageRoles *sr = b->sr;
    char group[160], ref[192], note[320] = "", buf[256];
    bool main_arc = !strncmp(mi->arcpath, "1.1/", 4) || !strncmp(mi->arcpath, "1.0/", 4);
    bool effect_arc = !strncmp(mi->arcname, "ef_", 3);
    s32 index = mi->btype == 2 && main_arc && !strchr(mi->arcpath + 4, '/') ? mi->bindex : -1;
    // the module's grounds on this model data index, and hand roles
    const Ground *g0 = NULL;
    u32 ng = 0;
    char tasks[256] = "";
    for (u32 i = 0; sr && index >= 0 && i < sr->ng; i++)
        if (sr->g[i].index == index) {
            if (!g0) g0 = &sr->g[i];
            ng++;
            append(tasks, sizeof tasks, sr->g[i].task);
        }
    const HandRole *hr = NULL;
    for (u32 i = 0; sr && i < sr->nh; i++)
        if (!sr->h[i].bone[0] && hand_match(&sr->h[i], index, mi->model) && !hr) hr = &sr->h[i];
    const char *cat = "unknown", *what = "";
    u8 ev = BASSET_EV_UNKNOWN;
    char name[96];
    snprintf(name, sizeof name, "%s", mi->model);
    if (hr) {
        cat = hr->r.cat, what = hr->r.role, ev = ev_of(hr->r.ev);
        snprintf(ref, sizeof ref, "%s", hr->r.ref);
        append(note, sizeof note, hr->r.note);
    } else if (g0) {
        cat = g0->r.cat, what = g0->r.role, ev = ev_of(g0->r.ev);
        if (!strcmp(cat, "unknown")) ev = BASSET_EV_UNKNOWN;
        snprintf(ref, sizeof ref, "%s: create(%d, \"%s\", \"%s\")", g0->r.ref, (int)index, g0->node, g0->task);
        append(note, sizeof note, g0->r.note);
    } else if (effect_arc) {
        cat = "effect", what = "stage effect model", ev = BASSET_EV_INFERRED;
        snprintf(ref, sizeof ref, "the stage file's effect archive %s (EFLS / REFF / REFT: the stage's effect bank)", mi->arcname);
    } else if (!strncmp(mi->arcname, "Itm", 3) || !strncmp(mi->arcname0, "Itm", 3)) {
        cat = "prop", what = "the stage's own item", ev = BASSET_EV_INFERRED;
        snprintf(ref, sizeof ref, "the stage file's item archive %s (an item only this stage makes)", !strncmp(mi->arcname, "Itm", 3) ? mi->arcname : mi->arcname0);
    } else if (index == 100) {
        cat = "logic", what = "positions (spawn, respawn, blast zone, camera)", ev = BASSET_EV_TRACED;
        snprintf(ref, sizeof ref, "brawl_stage.h: the position model (model data 100, stagePosition)");
    } else {
        snprintf(ref, sizeof ref, "%s%s: model data %d is not created by number in createObj", sr ? sr->module : "no module", sr ? ".rel" : "",
                 (int)index);
    }
    if (g0) {
        snprintf(name, sizeof name, "%s%s%s", g0->task, *what ? ": " : "", what);
        if (ng > 1) {
            snprintf(buf, sizeof buf, "grounds on this model: %s", tasks);
            append(note, sizeof note, buf);
        }
    } else if (*what) snprintf(name, sizeof name, "%s: %s", mi->model, what);
    // the collision bound to it
    u32 planes, floors, drop, objs;
    bound_sum(b, mi->model, &planes, &floors, &drop, &objs);
    if (objs) {
        snprintf(buf, sizeof buf, "collision: %u object%s bound to its bones, %u planes (%u floors, %u drop-through)", (unsigned)objs, objs > 1 ? "s" : "",
                 (unsigned)planes, (unsigned)floors, (unsigned)drop);
        append(note, sizeof note, buf);
        if (!strcmp(cat, "unknown") || (!hr && !strcmp(cat, "geometry") && floors && drop == floors)) {
            cat = floors && drop == floors ? "platform" : "geometry";
            what = floors && drop == floors ? "platform (drop-through floors)" : "solid ground";
            if (!g0) snprintf(name, sizeof name, "%s: %s", mi->model, what);
            else snprintf(name, sizeof name, "%s: %s", g0->task, what);
        }
        if (!strcmp(cat, "platform") || !strcmp(cat, "geometry") || !strcmp(cat, "moving")) {
            if (ev != BASSET_EV_TRACED) {
                ev = BASSET_EV_TRACED;
                snprintf(buf, sizeof buf, "%s; the stage's collision binds %u object%s to it", ref, (unsigned)objs, objs > 1 ? "s" : "");
                snprintf(ref, sizeof ref, "%s", buf);
            }
        }
    }
    // the stage's static floors on it, and how far it reaches
    OnFloors of;
    if (!objs && floors_on(b, mi, &of)) {
        if (of.drop || of.solid) {
            bool plat = of.drop && !of.solid;
            snprintf(buf, sizeof buf, "the stage's collision has %u %s floor%s on it (x %.0f..%.0f, y %.0f)", (unsigned)(plat ? of.drop : of.solid),
                     plat ? "drop-through" : "solid", (plat ? of.drop : of.solid) > 1 ? "s" : "", (double)of.x0, (double)of.x1, (double)of.y);
            append(note, sizeof note, buf);
            const char *dc = plat ? "platform" : "geometry";
            if (!hr && (!strcmp(cat, "unknown") || !strcmp(cat, dc) || (!strcmp(cat, "geometry") && plat))) {
                if (strcmp(cat, dc)) {
                    cat = dc, what = plat ? "platform (drop-through floor)" : "solid ground";
                    snprintf(name, sizeof name, "%s: %s", g0 ? g0->task : mi->model, what);
                }
                ev = BASSET_EV_TRACED;
                snprintf(buf, sizeof buf, "%s; collision data: %s floor on it", ref, plat ? "drop-through" : "solid");
                snprintf(ref, sizeof ref, "%s", buf);
            }
        } else if (of.far > BRAWL_STAGE_FAR && !strcmp(cat, "unknown") && !hr) {
            cat = "backdrop", what = "far background", ev = BASSET_EV_INFERRED;
            snprintf(name, sizeof name, "%s: %s", g0 ? g0->task : mi->model, what);
            snprintf(buf, sizeof buf, "%s; reaches %.0f units from the origin (past %.0f: drawn as the background, brawl_model.h)", ref, (double)of.far,
                     (double)BRAWL_STAGE_FAR);
            snprintf(ref, sizeof ref, "%s", buf);
        }
    }
    if (g0 && g0->node[0] && strcmp(g0->node, "nodeIndex")) {
        snprintf(buf, sizeof buf, "the module names node %s", g0->node);
        append(note, sizeof note, buf);
    }
    if (mi->own_anim) append(note, sizeof note, "animates by itself (an animation named after the model)");
    // group: Stages/<display>[/<variant>]/<category group>
    const char *var = NULL;
    for (u32 i = 0; sr && i < sr->nvar; i++)
        if (!strcmp(sr->var[i][0], b->stem)) var = sr->var[i][1];
    int nvar = 0;
    for (const char *p = sr ? sr->pacs : ""; *p; p++) nvar += *p == ',';
    char stagegrp[128];
    if (nvar) snprintf(stagegrp, sizeof stagegrp, "Stages/%s/%s", b->display, var ? var : b->stem);
    else snprintf(stagegrp, sizeof stagegrp, "Stages/%s", b->display);
    snprintf(group, sizeof group, "%s/%s", stagegrp, cat_group(cat));
    u32 parent = b->c->n;
    BrawlAsset *e = push_model(b, mi, cat, name, ev, ref, group);
    if (effect_arc) e->kind = BASSET_KIND_EFFECT;
    snprintf(e->note, sizeof e->note, "%s", note);
    // splits: the node the module names, hand roles on bones, and bones the collision binds that carry meshes of their own
    for (u32 i = 0; sr && i < sr->nh; i++) {
        const HandRole *h = &sr->h[i];
        if (!h->bone[0] || !hand_match(h, index, mi->model)) continue;
        s32 bn = bone_find(mi, h->bone);
        if (bn <= 0 || !subtree_draws(mi, (u32)bn)) continue;
        char g2[160], n2[96];
        snprintf(g2, sizeof g2, "%s/%s", stagegrp, cat_group(h->r.cat));
        snprintf(n2, sizeof n2, "%s: %s", h->bone, h->r.role);
        BrawlAsset *x = push_bone(b, parent, mi, (u32)bn, h->r.cat, n2, ev_of(h->r.ev), h->r.ref, g2);
        if (x && h->r.note[0]) append(x->note, sizeof x->note, h->r.note);
    }
    for (u32 i = 0; sr && index >= 0 && i < sr->ng; i++) {
        const Ground *g = &sr->g[i];
        if (g->index != index || !g->node[0]) continue;
        s32 bn = bone_find(mi, g->node);
        if (bn <= 0 || subtree_draws(mi, (u32)bn) == mi->ndraws || !subtree_draws(mi, (u32)bn)) continue;   // (the whole model: no split)
        char g2[160], n2[96], r2[192];
        const char *gc = strcmp(g->r.cat, "unknown") ? g->r.cat : cat;
        snprintf(g2, sizeof g2, "%s/%s", stagegrp, cat_group(gc));
        snprintf(n2, sizeof n2, "%s: node %s", g->task, g->node);
        snprintf(r2, sizeof r2, "%s: create(%d, \"%s\", \"%s\")", g->r.ref, (int)index, g->node, g->task);
        push_bone(b, parent, mi, (u32)bn, gc, n2, BASSET_EV_TRACED, r2, g2);
    }
    for (u32 i = 0; i < b->nbound; i++) {
        const Bound *x = &b->bound[i];
        if (strcmp(x->model, mi->model)) continue;
        s32 bn = bone_find(mi, x->bone);
        if (bn <= 0) continue;
        u32 sd = subtree_draws(mi, (u32)bn);
        if (!sd || sd == mi->ndraws) continue;
        const char *bc = x->floors && x->drop == x->floors ? "platform" : "geometry";
        char g2[160], n2[96], r2[192];
        snprintf(g2, sizeof g2, "%s/%s", stagegrp, cat_group(bc));
        snprintf(n2, sizeof n2, "%s: %s", x->bone, x->floors && x->drop == x->floors ? "platform (drop-through floors)" : "solid ground");
        snprintf(r2, sizeof r2, "the stage's collision data: an object bound to %s / %s (%u planes, %u floors, %u drop-through)", x->model, x->bone,
                 (unsigned)x->planes, (unsigned)x->floors, (unsigned)x->drop);
        push_bone(b, parent, mi, (u32)bn, bc, n2, BASSET_EV_TRACED, r2, g2);
    }
}

// --- per source: the Subspace Emissary ----------------------------------------------------------------------------------

static const char *enemy_name(const Build *b, const char *arcname, char *out, size_t n)
{
    char key[48];
    snprintf(key, sizeof key, "%s", arcname);
    size_t l = strlen(key);
    if (l > 5 && !strcmp(key + l - 5, "Brres")) key[l - 5] = 0;
    const NameRole *r = name_find(b->enemies, b->nenemies, key);
    if (r && r->name[0]) snprintf(out, n, "%s (%s)", r->name, key);
    else snprintf(out, n, "%s", key);
    return out;
}

static void enemy_model(Build *b, const ModelInfo *mi, const char *enm_arc, s32 kind)
{
    for (u32 i = 0; i < b->nseen; i++)
        if (!strcmp(b->seen[i].name, enm_arc)) {
            b->seen[i].nfiles++;
            return;
        }
    char nm[96], group[160], ref[192], note[320] = "";
    enemy_name(b, enm_arc, nm, sizeof nm);
    bool main_model = mi->btype == 2;
    snprintf(group, sizeof group, "Subspace Emissary/Enemies/%s", nm);
    if (kind >= 0)
        snprintf(ref, sizeof ref, "the enemy pair of kind %d: Enm<Name> = child %d, Enm<Name>Brres = child %d (research/brawl/subspace.md 3.1)", (int)kind,
                 (int)kind * 2, (int)kind * 2 + 1);
    else snprintf(ref, sizeof ref, "the %s archive", enm_arc);
    char name[96];
    if (main_model) snprintf(name, sizeof name, "%s", mi->model);
    else snprintf(name, sizeof name, "%s (part, model data %d.%d)", mi->model, mi->btype, mi->bindex);
    BrawlAsset *e = push_model(b, mi, "enemy", name, BASSET_EV_TRACED, ref, group);
    if (!strncmp(mi->arcname, "ef_", 3)) {
        e->kind = BASSET_KIND_EFFECT;
        snprintf(e->role, sizeof e->role, "effect");
        snprintf(e->name, sizeof e->name, "%s (its effect bank %s)", mi->model, mi->arcname);
    }
    if (mi->nclips) {
        char buf[96];
        snprintf(buf, sizeof buf, "%u motions", (unsigned)mi->nclips);
        append(note, sizeof note, buf);
    }
    snprintf(e->note, sizeof e->note, "%s", note);
    if (b->nseen >= b->capseen) b->capseen = b->capseen ? b->capseen * 2 : 64, b->seen = realloc(b->seen, sizeof *b->seen * b->capseen);
    snprintf(b->seen[b->nseen].name, sizeof b->seen[0].name, "%s/%s", enm_arc, mi->model);
    b->seen[b->nseen].asset = b->c->n - 1;
    b->seen[b->nseen].nfiles = 1;
    b->nseen++;
}

// The Enm<Name>Brres ARC on this model's path, its kind (from its child index 2k + 1 when it is a direct child of the
// level's or the common archive's enemy ARC), "" if none.
static bool enemy_of(const ModelInfo *mi, char *arc, size_t n, s32 *kind)
{
    *kind = -1;
    const char *nm = !strncmp(mi->arcname, "Enm", 3) ? mi->arcname : !strncmp(mi->arcname0, "Enm", 3) ? mi->arcname0 : NULL;
    if (!nm) return false;
    snprintf(arc, n, "%s", nm);
    // the Brres ARC's own element: the path element before the BRRES (or before the ef ARC)
    char tmp[48];
    snprintf(tmp, sizeof tmp, "%s", mi->arcpath);
    int depth = nm == mi->arcname ? 1 : 2;
    for (int k = 0; k < depth; k++) {
        char *s = strrchr(tmp, '/');
        if (!s) return true;
        *s = 0;
    }
    const char *last = strrchr(tmp, '/');
    int t, ix;
    if (sscanf(last ? last + 1 : tmp, "%d.%d", &t, &ix) == 2 && t == 1 && (ix & 1)) *kind = ix / 2;
    return true;
}

// A level model the placement records name (brawl_adventure.h): the record that passes its model data index to a create function
// (the model), else one whose motion path it is. Writes the category, evidence, role, ref and note; false when no record uses it.
static bool level_placed(const Build *b, s32 bindex, const char **cat, u8 *ev, char *role, size_t nrole, char *ref, size_t nref,
                         char *note, size_t nnote)
{
    if (!b->has_lv || bindex < 0) return false;
    u16 r[64];
    int how = BADV_REF_MODEL;
    u32 n = 0;
    for (; how <= BADV_REF_PATH && !n; how++) n = brawl_adv_level_model_refs(&b->lv, bindex, how, r, 64);
    how--;
    if (!n) return false;
    bool path = how == BADV_REF_PATH, part = how == BADV_REF_PART;
    const BrawlAdvRec *x = &b->lv.rec[r[0]];
    const BrawlAdvType *t = x->type;
    if (!t) return false;
    u32 shown = n < 64 ? n : 64, same = 0;
    for (u32 i = 0; i < shown; i++) same += !strcmp(b->lv.rec[r[i]].tag, x->tag);
    if (path) {
        *cat = "logic", *ev = t->path_ev == BADV_EV_TRACED ? BASSET_EV_TRACED : BASSET_EV_INFERRED;
        snprintf(role, nrole, "motion path (%s)", t->role[0] ? t->role : t->tag);
        snprintf(ref, nref, "BLOC %s +0x%X: %s's motion path model (sora_adv_stage.rel %s)", x->tag, (unsigned)t->path, t->cls, t->ref);
    } else if (part) {
        *cat = t->cat, *ev = BASSET_EV_INFERRED;
        snprintf(role, nrole, "%s", t->part_role);
        snprintf(ref, nref, "BLOC %s +0x%X: %s's second model, from the data (sora_adv_stage.rel %s)", x->tag, (unsigned)t->part, t->cls, t->ref);
    } else {
        *cat = t->cat, *ev = t->model_ev == BADV_EV_TRACED ? BASSET_EV_TRACED : BASSET_EV_INFERRED;
        snprintf(role, nrole, "%s", t->role[0] ? t->role : t->tag);
        snprintf(ref, nref, "BLOC %s +0x%X: the model data index %s's create takes (sora_adv_stage.rel %s)", x->tag, (unsigned)t->model, t->cls, t->ref);
    }
    int k = snprintf(note, nnote, "placed by %u %s record%s", (unsigned)n, x->tag, n > 1 ? "s" : "");
    if (same < shown && k > 0 && (size_t)k < nnote) k += snprintf(note + k, nnote - (size_t)k, " (and other tags)");
    u32 pos = 0;
    for (u32 i = 0; i < shown && pos < 4 && k > 0 && (size_t)k < nnote; i++) {
        const BrawlAdvRec *q = &b->lv.rec[r[i]];
        if (!q->has_pos) continue;
        k += snprintf(note + k, nnote - (size_t)k, "%s(%g, %g)", pos ? ", " : " at ", (double)q->x, (double)q->y);
        pos++;
    }
    if (pos && pos < n && k > 0 && (size_t)k < nnote) snprintf(note + k, nnote - (size_t)k, ", ...");
    return true;
}

// The level's placements in a line, for its terrain asset's note: its enemy generators by enemy, its doors, its gimmicks by role.
static void level_summary(const Build *b, char *out, size_t n)
{
    const BrawlAdvLevel *l = &b->lv;
    int k = snprintf(out, n, "placement data: %u records", (unsigned)l->nrec);
    // enemies: kind -> generators, enemies made
    u32 gens[64] = { 0 }, made[64] = { 0 };
    for (u32 i = 0; i < l->nspawn; i++)
        if (l->spawn[i].kind < 64) gens[l->spawn[i].kind]++, made[l->spawn[i].kind] += l->spawn[i].count;
    bool first = true;
    for (u32 e = 0; e < 64 && k > 0 && (size_t)k < n; e++) {
        if (!gens[e]) continue;
        char nm[96];
        const NameRole *r = l->enemy[e][0] ? name_find(b->enemies, b->nenemies, l->enemy[e]) : NULL;
        if (r && r->name[0]) snprintf(nm, sizeof nm, "%s", r->name);
        else if (l->enemy[e][0]) snprintf(nm, sizeof nm, "%s", l->enemy[e]);
        else snprintf(nm, sizeof nm, "kind %u", (unsigned)e);
        k += snprintf(out + k, n - (size_t)k, "%s%s x%u", first ? "; enemies: " : ", ", nm, (unsigned)made[e]);
        first = false;
    }
    if (l->ndoor && k > 0 && (size_t)k < n) k += snprintf(out + k, n - (size_t)k, "; %u door%s", (unsigned)l->ndoor, l->ndoor > 1 ? "s" : "");
    // the gimmicks with a model, by role
    const char *roles[24];
    u32 counts[24], nr = 0;
    for (u32 i = 0; i < l->nrec; i++) {
        const BrawlAdvType *t = l->rec[i].type;
        if (!t || t->model < 0 || !strncmp(t->cls, "grAdventureDoor", 15)) continue;
        u32 j = 0;
        while (j < nr && strcmp(roles[j], t->role)) j++;
        if (j == nr && nr < 24) roles[nr] = t->role, counts[nr++] = 0;
        if (j < nr) counts[j]++;
    }
    for (u32 j = 0; j < nr && k > 0 && (size_t)k < n; j++)
        k += snprintf(out + k, n - (size_t)k, "%s%u %s", j ? ", " : "; ", (unsigned)counts[j], roles[j]);
}

static void level_model(Build *b, const ModelInfo *mi)
{
    char arc[48];
    s32 kind;
    if (enemy_of(mi, arc, sizeof arc, &kind)) {
        char key[96];
        snprintf(key, sizeof key, "%s/%s", arc, mi->model);
        for (u32 i = 0; i < b->nseen; i++)
            if (!strcmp(b->seen[i].name, key)) {
                b->seen[i].nfiles++;
                return;
            }
        enemy_model(b, mi, arc, kind);
        return;
    }
    char lv[96], group[160], ref[192], name[96], note[320] = "";
    const char *stem = strrchr(b->file, '/');
    stem = stem ? stem + 1 : b->file;
    char id[16];
    snprintf(id, sizeof id, "%.*s", (int)strcspn(stem, "."), stem);
    const NameRole *lr = name_find(b->levels, b->nlevels, id);
    // "Subspace Emissary/Levels/@<NN>@/<file id>": the level number (the file name's first two digits) gets its area's name
    // once every level file is read (index_subspace)
    if (b->src == SRC_ADVCOMMON) snprintf(lv, sizeof lv, "Subspace Emissary/Common");
    else if (lr && lr->name[0]) snprintf(lv, sizeof lv, "Subspace Emissary/Levels/%.2s %s/%s", id, lr->name, id);
    else snprintf(lv, sizeof lv, "Subspace Emissary/Levels/@%.2s@/%s", id, id);
    bool level_arc = mi->btype == 2 && !strchr(mi->arcpath + 4, '/') && !strncmp(mi->arcpath, "1.1/", 4);
    const char *cat = "unknown";
    u8 ev = BASSET_EV_UNKNOWN;
    snprintf(name, sizeof name, "%s", mi->model);
    snprintf(ref, sizeof ref, "%s", "");
    if (!strncmp(mi->arcname, "ef_", 3)) {
        cat = "effect", ev = BASSET_EV_INFERRED;
        snprintf(ref, sizeof ref, "the level's effect archive %s (EFLS / REFF / REFT)", mi->arcname);
    } else if (level_arc && mi->bindex == 0) {
        cat = "geometry", ev = BASSET_EV_TRACED;
        snprintf(name, sizeof name, "%s: level terrain", mi->model);
        snprintf(ref, sizeof ref, "sora_adv_stage.rel text+2570: create(0, \"grAdventureMainBg\") (the level's model data 0)");
        if (b->has_lv) level_summary(b, note, sizeof note);
    } else if (level_arc && (mi->bindex == 2 || mi->bindex == 9)) {
        cat = "logic", ev = BASSET_EV_TRACED;
        snprintf(name, sizeof name, "%s: %s", mi->model, mi->bindex == 9 ? "fighter start positions" : "respawn positions");
        snprintf(ref, sizeof ref, "sora_adv_stage.rel text+%s: create(%d, \"%s\")", mi->bindex == 9 ? "25ac" : "25e8", (int)mi->bindex,
                 mi->bindex == 9 ? "grAdventureFighterPos" : "grAdventureRebirthPos");
    } else {
        // a level object (model data 100 on: the level's placement data puts these gimmicks in), a shared one, or an item:
        // by the record that places it (brawl_adventure.h), else by its name (adventure.roles)
        const HandRole *h = NULL;
        char prole[64], pnote[192];
        bool placed = level_arc && level_placed(b, mi->bindex, &cat, &ev, prole, sizeof prole, ref, sizeof ref, pnote, sizeof pnote);
        for (u32 i = 0; i < b->adv.nh && !h && !placed; i++)
            if (hand_match(&b->adv.h[i], -1, mi->model)) h = &b->adv.h[i];
        if (placed) {
            snprintf(name, sizeof name, "%s: %s", mi->model, prole);
            snprintf(note, sizeof note, "%s", pnote);
        } else if (h) {
            cat = h->r.cat, ev = ev_of(h->r.ev);
            snprintf(name, sizeof name, "%s: %s", mi->model, h->r.role);
            snprintf(ref, sizeof ref, "%s", h->r.ref);
        } else if (level_arc && mi->bindex >= 100) {
            cat = "object", ev = BASSET_EV_UNKNOWN;
        } else if (b->src == SRC_ADVCOMMON) {
            cat = "object", ev = BASSET_EV_UNKNOWN;
        }
        char where[128];
        if (level_arc && placed) snprintf(where, sizeof where, "model data %d", (int)mi->bindex);
        else if (level_arc) snprintf(where, sizeof where, "model data %d: no placement record names it", (int)mi->bindex);
        else if (b->src == SRC_ADVCOMMON) snprintf(where, sizeof where, "adventure_common.arc %s (shared by every level)", mi->arcname);
        else snprintf(where, sizeof where, "model data %d.%d of %s", mi->btype, mi->bindex, mi->arcname);
        char buf[200];
        snprintf(buf, sizeof buf, "%s%s%s", ref, *ref ? "; " : "", where);
        snprintf(ref, sizeof ref, "%s", buf);
    }
    snprintf(group, sizeof group, "%s/%s", lv, cat_group(cat));
    BrawlAsset *e = push_model(b, mi, cat, name, ev, ref, group);
    if (note[0]) append(e->note, sizeof e->note, note);
    if (!strcmp(cat, "effect")) e->kind = BASSET_KIND_EFFECT;
    if (mi->own_anim) append(e->note, sizeof e->note, "animates by itself (an animation named after the model)");
}

// --- per source: items, effects, menus ----------------------------------------------------------------------------------

static void strip_suffix(char *s, const char *suf)
{
    size_t a = strlen(s), b2 = strlen(suf);
    if (a > b2 && !strcmp(s + a - b2, suf)) s[a - b2] = 0;
}

static void item_model(Build *b, const ModelInfo *mi)
{
    char key[48], group[160], ref[192], name[96];
    const char *arc = mi->arcname;
    if (b->src == SRC_ITEMCOMMON) {
        // the common items: the top-level child ARC Itm<Name>Brres (child index = itKind)
        char top[48];
        snprintf(top, sizeof top, "%s", strncmp(mi->arcname0, "ItmCommon", 9) && mi->arcname0[0] && strncmp(mi->arcname0, "Itm", 3) == 0 ? mi->arcname0 : arc);
        snprintf(key, sizeof key, "%s", top);
        strip_suffix(key, "Brres");
        int t = 0, kind = -1;
        sscanf(mi->arcpath, "%d.%d", &t, &kind);
        const NameRole *r = name_find(b->items, b->nitems, key);
        snprintf(group, sizeof group, "Items/%s", r && r->name[0] ? r->name : key + (strncmp(key, "Itm", 3) ? 0 : 3));
        snprintf(ref, sizeof ref, "item/ItmCommonBrres.pac child %d (child index = itKind %d, brawl_files.h)", kind, kind);
        snprintf(name, sizeof name, "%s", mi->model);
    } else {
        // item/<folder>/<File>Brres.pac: Pkm (Poke Ball Pokemon), Asf (Assist Trophies), Itm (the rest)
        const char *base = strrchr(b->file, '/');
        snprintf(key, sizeof key, "%s", base ? base + 1 : b->file);
        key[strcspn(key, ".")] = 0;
        strip_suffix(key, "Brres");
        const char *kind = !strncmp(key, "Pkm", 3) ? "Pokemon" : !strncmp(key, "Asf", 3) ? "Assist Trophies" : "Items";
        const NameRole *r = name_find(b->items, b->nitems, key);
        if (!strcmp(kind, "Items")) snprintf(group, sizeof group, "Items/%s", r && r->name[0] ? r->name : key + (strncmp(key, "Itm", 3) ? 0 : 3));
        else snprintf(group, sizeof group, "Items/%s/%s", kind, r && r->name[0] ? r->name : key + 3);
        snprintf(ref, sizeof ref, "%s (%s: the item's own model file)", b->file, kind);
        snprintf(name, sizeof name, "%s", mi->model);
    }
    const char *cat = "prop";
    BrawlAsset *e = push_model(b, mi, cat, name, BASSET_EV_TRACED, ref, group);
    snprintf(e->role, sizeof e->role, "item");
    if (!strncmp(arc, "ef_", 3)) e->kind = BASSET_KIND_EFFECT, snprintf(e->role, sizeof e->role, "effect");
}

static void effect_model(Build *b, const ModelInfo *mi)
{
    char group[160], ref[192], bank[64];
    const char *base = strrchr(b->file, '/');
    snprintf(bank, sizeof bank, "%s", base ? base + 1 : b->file);
    bank[strcspn(bank, ".")] = 0;
    // effect/<folder>/ef_x.pac or effect/ef_x.pac
    char folder[48] = "common";
    const char *p = b->file + strlen("effect/");
    const char *s = strchr(p, '/');
    if (s) snprintf(folder, sizeof folder, "%.*s", (int)(s - p), p);
    bool enemy = !strcmp(folder, "enemy");
    if (enemy) snprintf(group, sizeof group, "Subspace Emissary/Enemy effects/%s", bank + 3);
    else snprintf(group, sizeof group, "Effects/%s/%s", folder, bank + (strncmp(bank, "ef_", 3) ? 0 : 3));
    snprintf(ref, sizeof ref, "%s: a model of the effect bank (%s)", b->file, mi->arcname);
    BrawlAsset *e = push_model(b, mi, "effect", mi->model, BASSET_EV_INFERRED, ref, group);
    e->kind = BASSET_KIND_EFFECT;
}

static void menu_model(Build *b, const ModelInfo *mi)
{
    char group[160], ref[192], stem[64];
    const char *base = strrchr(b->file, '/');
    snprintf(stem, sizeof stem, "%s", base ? base + 1 : b->file);
    stem[strcspn(stem, ".")] = 0;
    snprintf(group, sizeof group, "Menus/%s", stem);
    snprintf(ref, sizeof ref, "%s: the model's own name (not traced to the menu code)", b->file);
    BrawlAsset *e = push_model(b, mi, "prop", mi->model, BASSET_EV_INFERRED, ref, group);
    snprintf(e->role, sizeof e->role, "menu");
}

static void on_model(Build *b, const ModelInfo *mi)
{
    switch (b->src) {
    case SRC_STAGE: stage_model(b, mi); break;
    case SRC_LEVEL:
    case SRC_ADVCOMMON: level_model(b, mi); break;
    case SRC_ITEM:
    case SRC_ITEMCOMMON: item_model(b, mi); break;
    case SRC_EFFECT: effect_model(b, mi); break;
    case SRC_MENU: menu_model(b, mi); break;
    default: break;
    }
}

// --- the file list ------------------------------------------------------------------------------------------------------

static void on_fst(const char *path, u32 size, bool is_dir, void *user)
{
    (void)size;
    Build *b = user;
    if (is_dir) return;
    const char *p = path[0] == '/' ? path + 1 : path;
    if (b->nfiles >= b->capfiles) b->capfiles = b->capfiles ? b->capfiles * 2 : 4096, b->files = realloc(b->files, sizeof *b->files * b->capfiles);
    b->files[b->nfiles++] = strdup(p);
}

static int cmp_str(const void *a, const void *b2) { return strcmp(*(const char *const *)a, *(const char *const *)b2); }

static bool prefixed(const char *s, const char *pre) { return !strncasecmp(s, pre, strlen(pre)); }

static void index_stages(Build *b)
{
    // the role files st_*.roles: each names its stage files
    DIR *dd = opendir(b->roles_dir);
    char names[128][64];
    int n = 0;
    struct dirent *de;
    while (dd && (de = readdir(dd)) && n < 128)
        if (!strncmp(de->d_name, "st_", 3) && ends_with(de->d_name, ".roles")) snprintf(names[n++], sizeof names[0], "%s", de->d_name);
    if (dd) closedir(dd);
    StageRoles *sr = calloc((size_t)(n ? n : 1), sizeof *sr);
    for (int i = 0; i < n; i++) {
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", b->roles_dir, names[i]);
        stage_roles_load(path, &sr[i]);
    }
    for (u32 f = 0; f < b->nfiles; f++) {
        const char *path = b->files[f];
        if (!prefixed(path, "stage/melee/STG") || !ends_with(path, ".PAC")) continue;
        char stem[48];
        snprintf(stem, sizeof stem, "%s", path + strlen("stage/melee/STG"));
        stem[strlen(stem) - 4] = 0;
        b->sr = NULL;
        for (int i = 0; i < n && !b->sr; i++) {
            char list[260];
            snprintf(list, sizeof list, ",%s,", sr[i].pacs);
            char key[52];
            snprintf(key, sizeof key, ",%s,", stem);
            if (strstr(list, key)) b->sr = &sr[i];
        }
        snprintf(b->stem, sizeof b->stem, "%s", stem);
        snprintf(b->display, sizeof b->display, "%s", b->sr ? b->sr->display : stem);
        b->src = SRC_STAGE;
        // the collision first (bound objects decide roles), then the models
        u32 size;
        u8 *file = brawl_fs_read(brawl_fs(), path, &size);
        BrawlArc a;
        if (file && brawl_arc_parse(file, size, &a)) {
            b->file = path;
            b->nbound = 0;
            b->nfloor = 0;
            b->c->nfiles++;
            b->src = SRC_COLL;   // pass 1: the collision only
            walk(b, &a, "", a.name, "", 0);
            b->src = SRC_STAGE;
            walk(b, &a, "", a.name, "", 0);
            brawl_arc_free(&a);
        }
        free(file);
    }
    for (int i = 0; i < n; i++) stage_roles_free(&sr[i]);
    free(sr);
}

static void index_prefix(Build *b, const char *prefix, const char *suffix, u8 src)
{
    for (u32 f = 0; f < b->nfiles; f++) {
        if (!prefixed(b->files[f], prefix) || (suffix && !ends_with(b->files[f], suffix))) continue;
        b->src = src;
        index_file(b, b->files[f]);
    }
}

static void index_subspace(Build *b)
{
    char path[1100];
    snprintf(path, sizeof path, "%s/adventure.roles", b->roles_dir);
    stage_roles_load(path, &b->adv);
    u32 first = b->c->n;
    for (u32 f = 0; f < b->nfiles; f++) {
        const char *p = b->files[f];
        if (!prefixed(p, "stage/adventure/")) continue;
        if (ends_with(p, "adventure_common.arc")) b->src = SRC_ADVCOMMON;
        else if (ends_with(p, ".pac")) b->src = SRC_LEVEL;
        else continue;
        index_file(b, p);
    }
    // each level number's area: the one its files' own effect archives name (when they agree; "mixed" when not)
    for (u32 i = first; i < b->c->n; i++) {
        BrawlAsset *e = &b->c->e[i];
        char *at = strstr(e->group, "/@");
        if (!at || at[4] != '@') continue;
        char nn[3] = { at[2], at[3], 0 }, area[32] = "";
        bool mixed = false;
        for (u32 k = 0; k < b->nlvarea; k++)
            if (!strncmp(b->lvarea[k].id, nn, 2)) {
                if (!area[0]) snprintf(area, sizeof area, "%s", b->lvarea[k].area);
                else if (strcmp(area, b->lvarea[k].area)) mixed = true;
            }
        char g[200];
        snprintf(g, sizeof g, "%.*s/Level %s%s%s%s", (int)(at - e->group), e->group, nn, area[0] ? " " : "", mixed ? "mixed areas" : area, at + 5);
        snprintf(e->group, sizeof e->group, "%s", g);
    }
    stage_roles_free(&b->adv);
    // every enemy is listed once (the first file that holds it): say how many files hold it
    for (u32 i = 0; i < b->nseen; i++)
        if (b->seen[i].nfiles > 1) {
            char buf[96];
            snprintf(buf, sizeof buf, "in %u files of stage/adventure (listed from the first)", (unsigned)b->seen[i].nfiles);
            append(b->c->e[b->seen[i].asset].note, sizeof b->c->e[0].note, buf);
        }
}

static void index_items(Build *b)
{
    for (u32 f = 0; f < b->nfiles; f++) {
        const char *p = b->files[f];
        if (!prefixed(p, "item/")) continue;
        if (!strcasecmp(p, "item/ItmCommonBrres.pac")) b->src = SRC_ITEMCOMMON;
        else if (ends_with(p, "Brres.pac") && strchr(p + 5, '/')) b->src = SRC_ITEM;
        else continue;
        index_file(b, p);
    }
}

// --- the cache (JSON) -----------------------------------------------------------------------------------------------------

static void jstr(SmWriter *w, const char *k, const char *s, bool comma)
{
    char buf[1024];
    size_t o = 0;
    o += (size_t)snprintf(buf + o, sizeof buf - o, "\"%s\":\"", k);
    for (const char *p = s; *p && o + 8 < sizeof buf; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '"' || c == '\\') buf[o++] = '\\', buf[o++] = (char)c;
        else if (c < 0x20) o += (size_t)snprintf(buf + o, sizeof buf - o, "\\u%04x", c);
        else buf[o++] = (char)c;
    }
    o += (size_t)snprintf(buf + o, sizeof buf - o, "\"%s", comma ? "," : "");
    sm_put_bytes(w, buf, o);
}

static void cat_write(const BrawlAssetCat *c, SmWriter *w)
{
    char buf[256];
    int n = snprintf(buf, sizeof buf, "{\"version\":%u,\"nfiles\":%u,\"assets\":[\n", CAT_VERSION, (unsigned)c->nfiles);
    sm_put_bytes(w, buf, (size_t)n);
    for (u32 i = 0; i < c->n; i++) {
        const BrawlAsset *e = &c->e[i];
        n = snprintf(buf, sizeof buf, "{\"type\":%u,\"kind\":%u,\"ev\":%u,\"bone\":%d,\"nclips\":%u,\"ndraw\":%u,", e->type, e->kind, e->evidence, (int)e->bone,
                     e->nclips, (unsigned)e->ndraw);
        sm_put_bytes(w, buf, (size_t)n);
        jstr(w, "file", e->file, true);
        jstr(w, "arcpath", e->arcpath, true);
        jstr(w, "model", e->model, true);
        jstr(w, "node", e->node, true);
        jstr(w, "role", e->role, true);
        jstr(w, "name", e->name, true);
        jstr(w, "group", e->group, true);
        jstr(w, "ref", e->ref, true);
        jstr(w, "note", e->note, false);
        sm_put_bytes(w, i + 1 < c->n ? "},\n" : "}\n", i + 1 < c->n ? 3 : 2);
    }
    sm_put_bytes(w, "]}\n", 3);
}

static void jcopy(char *dst, size_t n, const Json *o, const char *k)
{
    const Json *j = json_get(o, k);
    snprintf(dst, n, "%s", j && j->type == JSON_STR && j->str ? j->str : "");
}

static bool cat_read(BrawlAssetCat *c, const u8 *bytes, size_t len)
{
    char *text = malloc(len + 1);
    memcpy(text, bytes, len);
    text[len] = 0;
    Json *root = json_parse(text);
    free(text);
    const Json *arr = root ? json_get(root, "assets") : NULL;
    if (!arr || arr->type != JSON_ARR || (u32)json_num(json_get(root, "version"), 0) != CAT_VERSION) {
        json_free(root);
        return false;
    }
    c->n = (u32)arr->nkids;
    c->nfiles = (u32)json_num(json_get(root, "nfiles"), 0);
    c->e = calloc(c->n ? c->n : 1, sizeof *c->e);
    for (u32 i = 0; i < c->n; i++) {
        const Json *o = json_at(arr, (int)i);
        BrawlAsset *e = &c->e[i];
        e->type = (u8)json_num(json_get(o, "type"), 0);
        e->kind = (u8)json_num(json_get(o, "kind"), 0);
        e->evidence = (u8)json_num(json_get(o, "ev"), 2);
        e->bone = (s32)json_num(json_get(o, "bone"), -1);
        e->nclips = (u16)json_num(json_get(o, "nclips"), 0);
        e->ndraw = (u32)json_num(json_get(o, "ndraw"), 0);
        jcopy(e->file, sizeof e->file, o, "file");
        jcopy(e->arcpath, sizeof e->arcpath, o, "arcpath");
        jcopy(e->model, sizeof e->model, o, "model");
        jcopy(e->node, sizeof e->node, o, "node");
        jcopy(e->role, sizeof e->role, o, "role");
        jcopy(e->name, sizeof e->name, o, "name");
        jcopy(e->group, sizeof e->group, o, "group");
        jcopy(e->ref, sizeof e->ref, o, "ref");
        jcopy(e->note, sizeof e->note, o, "note");
    }
    json_free(root);
    return true;
}

// The role files' identity (their names and contents), mixed into the cache key: an edited role file rebuilds.
static u64 roles_hash(const char *dir)
{
    u64 h = 0x627261776C5F726Full;
    DIR *dd = opendir(dir);
    if (!dd) return h;
    char names[256][64];
    int n = 0;
    struct dirent *de;
    while ((de = readdir(dd)) && n < 256)
        if (ends_with(de->d_name, ".roles")) snprintf(names[n++], sizeof names[0], "%s", de->d_name);
    closedir(dd);
    for (int i = 1; i < n; i++)   // (directory order varies: sort)
        for (int j = i; j > 0 && strcmp(names[j - 1], names[j]) > 0; j--) {
            char t[64];
            memcpy(t, names[j], sizeof t), memcpy(names[j], names[j - 1], sizeof t), memcpy(names[j - 1], t, sizeof t);
        }
    for (int i = 0; i < n; i++) {
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", dir, names[i]);
        FILE *f = fopen(path, "rb");
        if (!f) continue;
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        u8 *buf = malloc(sz > 0 ? (size_t)sz : 1);
        size_t got = fread(buf, 1, sz > 0 ? (size_t)sz : 0, f);
        fclose(f);
        h = sm_hash64(names[i], strlen(names[i]), h);
        h = sm_hash64(buf, got, h);
        free(buf);
    }
    return h;
}

static void stats(BrawlAssetCat *c)
{
    memset(c->draw_ev, 0, sizeof c->draw_ev);
    for (u32 i = 0; i < c->n; i++) c->draw_ev[c->e[i].evidence < 3 ? c->e[i].evidence : 2] += c->e[i].ndraw;
}

bool brawl_assets_index(BrawlAssetCat *c, const char *roles_dir, bool use_cache, char *err, size_t errlen)
{
    memset(c, 0, sizeof *c);
    const BrawlFs *fs = brawl_fs();
    if (!fs || !fs->disc) {
        snprintf(err, errlen, "no Brawl disc open");
        return false;
    }
    f64 t0 = now_ms();
    char dir[1024];
    if (roles_dir) snprintf(dir, sizeof dir, "%s", roles_dir);
    else snprintf(dir, sizeof dir, "%s/assets/brawl", sm_data_dir());
    u64 src = brawl_fs_source(fs);
    SmCacheKey key = { "brawl", "assets", "catalogue", sm_cache_mix(src, roles_hash(dir)), CAT_VERSION };
    u8 *bytes = NULL;
    size_t len = 0;
    if (use_cache && src && sm_cache_get(&key, &bytes, &len)) {
        bool ok = cat_read(c, bytes, len);
        free(bytes);
        if (ok) {
            c->from_cache = true;
            c->build_ms = (f32)(now_ms() - t0);
            return true;
        }
        brawl_assets_free(c);
    }
    Build b;
    memset(&b, 0, sizeof b);
    b.c = c;
    b.roles_dir = dir;
    char path[1100];
    snprintf(path, sizeof path, "%s/enemies.roles", dir);
    b.nenemies = names_load(path, "enemy", &b.enemies);
    snprintf(path, sizeof path, "%s/items.roles", dir);
    b.nitems = names_load(path, "item", &b.items);
    snprintf(path, sizeof path, "%s/levels.roles", dir);
    b.nlevels = names_load(path, "level", &b.levels);
    brawl_disc_walk(fs->disc, on_fst, &b);
    qsort(b.files, b.nfiles, sizeof *b.files, cmp_str);
    index_stages(&b);
    index_subspace(&b);
    index_items(&b);
    index_prefix(&b, "effect/", ".pac", SRC_EFFECT);
    index_prefix(&b, "menu2/", ".pac", SRC_MENU);
    {   // the effect entries (brawl_assets_fx.c), the stages' display names from their role files
        const char *names[512];
        StageRoles sr;
        u32 nst = 0;
        DIR *dd = opendir(dir);
        struct dirent *de;
        char *keep[128];
        u32 nkeep = 0;
        while (dd && (de = readdir(dd)) && nkeep < 128) {
            if (strncmp(de->d_name, "st_", 3) || !ends_with(de->d_name, ".roles")) continue;
            snprintf(path, sizeof path, "%s/%s", dir, de->d_name);
            if (!stage_roles_load(path, &sr)) continue;
            char *pacs = strdup(sr.pacs), *disp = strdup(sr.display[0] ? sr.display : sr.module);
            keep[nkeep++] = pacs;
            if (nkeep < 128) keep[nkeep++] = disp;
            for (char *t = strtok(pacs, ","); t && nst < 255; t = strtok(NULL, ",")) {
                while (*t == ' ') t++;
                names[2 * nst] = t, names[2 * nst + 1] = disp, nst++;
            }
            stage_roles_free(&sr);
        }
        if (dd) closedir(dd);
        brawl_assets_fx_index(c, b.files, b.nfiles, dir, names, nst);
        for (u32 i = 0; i < nkeep; i++) free(keep[i]);
    }
    for (u32 i = 0; i < b.nfiles; i++) free(b.files[i]);
    free(b.files);
    free(b.enemies), free(b.items), free(b.levels), free(b.seen);
    stats(c);
    if (use_cache && src) {
        SmWriter w = { 0 };
        cat_write(c, &w);
        sm_cache_put(&key, w.buf, w.len);
        free(w.buf);
    }
    c->build_ms = (f32)(now_ms() - t0);
    return true;
}

void brawl_assets_free(BrawlAssetCat *c)
{
    free(c->e);
    memset(c, 0, sizeof *c);
}

s32 brawl_assets_find(const BrawlAssetCat *c, const char *file_node)
{
    const char *hash = strchr(file_node, '#');
    if (!hash) return -1;
    size_t fl = (size_t)(hash - file_node);
    for (u32 i = 0; i < c->n; i++)
        if (strlen(c->e[i].file) == fl && !strncmp(c->e[i].file, file_node, fl) && !strcmp(c->e[i].node, hash + 1)) return (s32)i;
    return -1;
}
