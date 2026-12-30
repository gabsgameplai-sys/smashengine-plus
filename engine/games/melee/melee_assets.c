// melee_assets.c — Melee's asset catalogue: see melee_assets.h and research/assets.md. Render side (meleerender): libm
// allowed, never linked into the sim.
#include "melee_assets.h"
#include "melee_assets_int.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "melee_dat.h"
#include "melee_game.h"
#include "sm_cache.h"
#include "sm_json.h"
#include "sm_path.h"

#define CAT_VERSION 8u   // bump whenever what the indexer writes changes

static f64 now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (f64)ts.tv_sec * 1e3 + (f64)ts.tv_nsec * 1e-6;
}


void masset_dat_free(MeleeDat *d)
{
    for (u32 i = 0; i < d->nroots; i++) free(d->root_names[i]);
    free(d->root_names);
    free(d->roots);
    memset(d, 0, sizeof *d);
}

// The archive into a fresh arena (data_arena_free it after).
bool masset_load_dat(DataArena *a, const char *file, MeleeDat *d) { return masset_load_eftable(a, file, d, NULL); }

bool masset_load_eftable(DataArena *a, const char *file, MeleeDat *d, u32 *ndesc)
{
    u32 size;
    u8 *buf = melee_read_file(file, &size);
    if (!buf) return false;
    data_arena_init(a, size + (1u << 20));
    bool ok = melee_dat_load(a, buf, size, d);
    if (ndesc) *ndesc = ok ? melee_dat_eftable_count(buf, size) : 0;
    free(buf);
    if (!ok) data_arena_free(a);
    return ok;
}

// --- joint trees ----------------------------------------------------------------------------------------------------------
// HSD_Joint: +4 flags, +8 child, +C next, +10 DObj (HSD_DObjDesc: +4 next). Depth-first, as hsd_model_open numbers joints.

void masset_tree_walk(const DataArena *a, DataAddr j, TreeCount *t, int depth)
{
    for (int guard = 0; ptr_ok(a, j) && guard < 4096 && depth < 64; guard++) {
        u32 flags = R32(a, j + 4), nd = 0;
        if (!(flags & JOBJ_INSTANCE))   // (an instance's DObj slot points at another joint)
            for (DataAddr d = R32(a, j + 0x10); ptr_ok(a, d) && nd < 512; d = R32(a, d + 4)) {
                // a DObj with a material and a shape that has a display list (HSD_DObjDesc +8 / +C, HSD_PObjDesc +10): what
                // hsd_model_dobj imports; a pointer into other data (an effect bank's table read past its end) has none
                DataAddr mo = R32(a, d + 8), po = R32(a, d + 0xC);
                if (ptr_ok(a, mo) && ptr_ok(a, po) && ptr_ok(a, R32(a, po + 0x10))) nd++;
            }
        if (t->jd && t->joints < t->cap) t->jd[t->joints] = nd;
        t->joints++;
        t->dobjs += nd;
        DataAddr c = R32(a, j + 8);
        if (c && !(flags & JOBJ_INSTANCE)) masset_tree_walk(a, c, t, depth + 1);
        j = R32(a, j + 0xC);
    }
}

// The subtree size of joint `j` (depth-first index) from the tree's parent links, rebuilt from a second walk.
static void tree_parents(const DataArena *a, DataAddr j, s32 parent, s32 *par, u32 cap, u32 *n, int depth)
{
    for (int guard = 0; ptr_ok(a, j) && guard < 4096 && depth < 64; guard++) {
        u32 me = (*n)++;
        if (me < cap) par[me] = parent;
        DataAddr c = R32(a, j + 8);
        if (c && !(R32(a, j + 4) & JOBJ_INSTANCE)) tree_parents(a, c, (s32)me, par, cap, n, depth + 1);
        j = R32(a, j + 0xC);
    }
}

// --- role files -----------------------------------------------------------------------------------------------------------
// data/assets/melee/<Stem>.roles (format: research/assets.md "Role files"): per stage its display name and, per map GObj and
// singled-out joint, a category, a role name, the evidence and its reference; plus moves / creates / effect / item / pass
// / depth lines folded into the notes.

#define ROLE_GOBJS 64
#define ROLE_JOINTS 64
typedef struct RoleLine { char cat[16], name[80], ev[12], ref[176], note[300]; bool set; } RoleLine;
typedef struct RoleJoint { s16 gobj, joint; RoleLine r; } RoleJoint;
typedef struct StageRoles {
    char stem[16], name[64], decomp[32];
    RoleLine g[ROLE_GOBJS];
    char depth[ROLE_GOBJS][8];
    char extra[ROLE_GOBJS][400];   // moves / creates / effects / items, joined
    RoleJoint j[ROLE_JOINTS];
    u32 nj;
    // joint trees the archive exports by name, outside map_head ("root <symbol> | ..." lines)
    struct { char sym[64], depth[8]; RoleLine r; } root[16];
    u32 nroot;
} StageRoles;

void masset_trim(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == '\t')) s[--n] = 0;
    size_t k = 0;
    while (s[k] == ' ' || s[k] == '\t') k++;
    if (k) memmove(s, s + k, n - k + 1);
}

// Split "a | b | c" into at most max fields (in place).
int masset_fields(char *line, char **f, int max)
{
    int n = 0;
    char *p = line;
    while (n < max) {
        char *bar = strstr(p, " | ");
        f[n++] = p;
        if (!bar || n == max) break;
        *bar = 0;
        p = bar + 3;
    }
    for (int i = 0; i < n; i++) masset_trim(f[i]);
    return n;
}

static void append(char *dst, size_t n, const char *s)
{
    size_t l = strlen(dst);
    if (l + 3 >= n) return;
    snprintf(dst + l, n - l, "%s%s", l ? "; " : "", s);
}

static bool roles_load(const char *dir, const char *stem, StageRoles *r)
{
    memset(r, 0, sizeof *r);
    char path[1024];
    snprintf(path, sizeof path, "%s/%s.roles", dir, stem);
    FILE *f = fopen(path, "r");
    if (!f) return false;
    snprintf(r->stem, sizeof r->stem, "%s", stem);
    char line[1400];
    while (fgets(line, sizeof line, f)) {
        masset_trim(line);
        if (!line[0] || line[0] == '#') continue;
        char *sp = strchr(line, ' ');
        if (!sp) continue;
        *sp = 0;
        const char *kw = line;
        char *rest = sp + 1;
        char *fv[8];
        int nf = masset_fields(rest, fv, 8);
        if (!strcmp(kw, "stage") && nf >= 2) {
            snprintf(r->name, sizeof r->name, "%s", fv[1]);
            if (nf >= 3) snprintf(r->decomp, sizeof r->decomp, "%s", fv[2]);
            continue;
        }
        if (!strcmp(kw, "root") && nf >= 5 && r->nroot < 16) {
            RoleLine *l = &r->root[r->nroot].r;
            snprintf(r->root[r->nroot].sym, sizeof r->root[0].sym, "%s", fv[0]);
            snprintf(l->cat, sizeof l->cat, "%s", fv[1]);
            snprintf(l->name, sizeof l->name, "%s", fv[2]);
            snprintf(l->ev, sizeof l->ev, "%s", fv[3]);
            snprintf(l->ref, sizeof l->ref, "%s", fv[4]);
            if (nf >= 6) snprintf(l->note, sizeof l->note, "%s", fv[5]);
            l->set = true;
            r->nroot++;
            continue;
        }
        if (!strcmp(kw, "depthroot") && nf >= 2) {
            for (u32 k = 0; k < r->nroot; k++)
                if (!strcmp(r->root[k].sym, fv[0])) snprintf(r->root[k].depth, sizeof r->root[k].depth, "%s", fv[1]);
            continue;
        }
        int g = -1, jn = -1;
        if (sscanf(fv[0], "%d %d", &g, &jn) < 1 || g < 0 || g >= ROLE_GOBJS) continue;
        if (!strcmp(kw, "gobj") && nf >= 5) {
            RoleLine *l = &r->g[g];
            snprintf(l->cat, sizeof l->cat, "%s", fv[1]);
            snprintf(l->name, sizeof l->name, "%s", fv[2]);
            snprintf(l->ev, sizeof l->ev, "%s", fv[3]);
            snprintf(l->ref, sizeof l->ref, "%s", fv[4]);
            if (nf >= 6) snprintf(l->note, sizeof l->note, "%s", fv[5]);
            l->set = true;
        } else if (!strcmp(kw, "joint") && nf >= 5 && jn >= 0 && r->nj < ROLE_JOINTS) {
            RoleJoint *j = &r->j[r->nj++];
            j->gobj = (s16)g, j->joint = (s16)jn;
            snprintf(j->r.cat, sizeof j->r.cat, "%s", fv[1]);
            snprintf(j->r.name, sizeof j->r.name, "%s", fv[2]);
            snprintf(j->r.ev, sizeof j->r.ev, "%s", fv[3]);
            snprintf(j->r.ref, sizeof j->r.ref, "%s", fv[4]);
            if (nf >= 6) snprintf(j->r.note, sizeof j->r.note, "%s", fv[5]);
            j->r.set = true;
        } else if (!strcmp(kw, "depth") && nf >= 2) {
            snprintf(r->depth[g], sizeof r->depth[g], "%s", fv[1]);
        } else if (nf >= 2 && (!strcmp(kw, "moves") || !strcmp(kw, "creates") || !strcmp(kw, "effect") || !strcmp(kw, "item"))) {
            char s[200];
            if (!strcmp(kw, "moves")) snprintf(s, sizeof s, "moves: %.150s", fv[1]);
            else if (!strcmp(kw, "creates")) snprintf(s, sizeof s, "creates %s (%.120s)", fv[1], nf >= 3 ? fv[2] : "");
            else if (!strcmp(kw, "effect")) snprintf(s, sizeof s, "spawns effect %s (%.120s)", fv[1], nf >= 3 ? fv[2] : "");
            else snprintf(s, sizeof s, "item %s", fv[1]);
            append(r->extra[g], sizeof r->extra[g], s);
        }
    }
    fclose(f);
    return true;
}

// The browser's group for a role category (DESIGN: categories by what a piece does).
static const struct { const char *cat, *group, *role; } kCats[] = {
    { "geometry", "stage geometry", "geometry" },  { "platform", "platforms", "platform" },     { "backdrop", "backdrops", "backdrop" },
    { "sky", "skies", "sky" },                     { "prop", "props", "prop" },                  { "moving", "moving objects", "moving" },
    { "hazard", "hazards", "hazard" },             { "effect", "stage effects", "effect" },     { "enemy", "enemies", "enemy" },
    { "logic", "logic joints (no meshes)", "logic" }, { "reflection", "reflection", "reflection" }, { "unused", "unused by the game", "unused" },
};
static const char *cat_group(const char *cat, const char **role)
{
    for (size_t i = 0; i < SM_ARRAY_COUNT(kCats); i++)
        if (!strcmp(kCats[i].cat, cat)) {
            if (role) *role = kCats[i].role;
            return kCats[i].group;
        }
    if (role) *role = "";
    return "not yet understood";
}
static u8 ev_of(const char *ev)
{
    if (!strcmp(ev, "traced")) return MASSET_EV_TRACED;
    if (!strcmp(ev, "inferred")) return MASSET_EV_INFERRED;
    return MASSET_EV_UNKNOWN;
}

// --- the catalogue being built --------------------------------------------------------------------------------------------

MeleeAsset *masset_push(Build *b)
{
    MeleeAssetCat *c = b->c;
    if (c->n == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 512;
        c->e = realloc(c->e, sizeof *c->e * b->cap);
    }
    MeleeAsset *e = &c->e[c->n++];
    memset(e, 0, sizeof *e);
    e->b = -1;
    e->scale = 1.0F;
    e->evidence = MASSET_EV_UNKNOWN;
    return e;
}

static void on_file(void *user, const char *path, u32 size)
{
    (void)size;
    Build *b = user;
    if (strchr(path, '/')) return;   // (audio/, movies: no models)
    if (b->nfiles == b->cfiles) {
        b->cfiles = b->cfiles ? b->cfiles * 2 : 512;
        b->files = realloc(b->files, sizeof *b->files * b->cfiles);
    }
    snprintf(b->files[b->nfiles++], sizeof b->files[0], "%s", path);
}

bool masset_has_file(const Build *b, const char *name)
{
    for (u32 i = 0; i < b->nfiles; i++)
        if (!strcmp(b->files[i], name)) return true;
    return false;
}

static const char *kind_name(const Build *b, u32 kind, const char **comment)
{
    for (u32 i = b->nkinds; i-- > 0;)   // (the last of an alias run: It_PKind_Start = It_PKind_Tosakinto)
        if (b->kinds[i].kind == kind) {
            if (comment) *comment = b->kinds[i].comment;
            return b->kinds[i].name;
        }
    if (comment) *comment = "";
    return NULL;
}

static void load_tables(Build *b)
{
    char path[1024], line[1024];
    FILE *f;
    snprintf(path, sizeof path, "%s/items.roles", b->roles_dir);
    f = fopen(path, "r");
    while (f && fgets(line, sizeof line, f)) {
        unsigned k;
        char *fv[4];
        if (line[0] == '#' || sscanf(line, "itemkind %x", &k) != 1) continue;
        int nf = masset_fields(line, fv, 3);
        if (nf < 2) continue;
        b->kinds = realloc(b->kinds, sizeof *b->kinds * (b->nkinds + 1));
        b->kinds[b->nkinds].kind = k;
        snprintf(b->kinds[b->nkinds].name, sizeof b->kinds[0].name, "%s", fv[1]);
        snprintf(b->kinds[b->nkinds].comment, sizeof b->kinds[0].comment, "%s", nf >= 3 ? fv[2] : "");
        b->nkinds++;
    }
    if (f) fclose(f);
}

// An item's display name from its ItemKind: the decomp's comment ("Goomba (Kuriboh)"), else its enum name.
static void item_label(const Build *b, u32 kind, char *out, size_t n)
{
    const char *cm, *nm = kind_name(b, kind, &cm);
    if (cm && cm[0] && strncmp(cm, "/<", 2)) snprintf(out, n, "%s", cm);
    else if (nm) snprintf(out, n, "%s", !strncmp(nm, "It_Kind_", 8) ? nm + 8 : !strncmp(nm, "It_PKind_", 9) ? nm + 9 : nm);
    else snprintf(out, n, "item kind 0x%X", (unsigned)kind);
}

// An Article (item data: +0xC states, +0x10 model desc whose +0 is the joint) as an item asset; nsets its ItemStateDescs
// (16 bytes: anim joint, matanim joint, ...) up to the first with neither.
static u32 article_sets(const DataArena *a, DataAddr art)
{
    DataAddr st = R32(a, art + 0xC);
    u32 n = 0;
    while (st && n < 16 && in_arena(a, st + n * 16u, 16) && (R32(a, st + n * 16u) || R32(a, st + n * 16u + 4))) n++;
    return n;
}

static bool add_item(Build *b, const DataArena *a, const char *file, DataAddr art, const char *root, s32 list, s32 slot, u32 kind,
                     const char *group, const char *ref, u8 ev)
{
    if (!ptr_ok(a, art)) return false;
    DataAddr md = R32(a, art + 0x10), joint = ptr_ok(a, md) ? R32(a, md) : 0;
    if (!ptr_ok(a, joint)) return false;
    TreeCount t = { 0 };
    masset_tree_walk(a, joint, &t, 0);
    MeleeAsset *e = masset_push(b);
    e->type = MASSET_ITEM;
    snprintf(e->file, sizeof e->file, "%s", file);
    snprintf(e->node, sizeof e->node, "item/%X", (unsigned)kind);
    snprintf(e->root, sizeof e->root, "%s", root);
    e->a = list, e->b = slot;
    e->nsets = (u16)article_sets(a, art);
    e->kind = e->nsets ? MASSET_KIND_ANIMATED : MASSET_KIND_MODEL;
    e->ndobj = t.dobjs;
    e->evidence = ev;
    snprintf(e->role, sizeof e->role, "%s", strstr(group, "Enemies") ? "enemy" : "item");
    item_label(b, kind, e->name, sizeof e->name);
    snprintf(e->group, sizeof e->group, "%s", group);
    const char *nm = kind_name(b, kind, NULL);
    snprintf(e->ref, sizeof e->ref, "%s; ItemKind 0x%X %s (melee src/melee/it/forward.h)", ref, (unsigned)kind, nm ? nm : "?");
    return true;
}

// --- stages ---------------------------------------------------------------------------------------------------------------

static bool ends_with(const char *s, const char *t);
static void add_ui_model(Build *b, const DataArena *a, const char *file, const char *group, const char *root, s32 k, u8 type,
                         DataAddr joint, u32 nsets, DataAddr *seen, u32 *nseen);

static void index_stage(Build *b, const char *file)
{
    DataArena a;
    MeleeDat d;
    if (!masset_load_dat(&a, file, &d)) return;
    DataAddr mh = melee_dat_root(&d, "map_head"), gp = melee_dat_root(&d, "grGroundParam"), items = melee_dat_root(&d, "itemdata");
    if (!mh) {
        masset_dat_free(&d);
        data_arena_free(&a);
        return;
    }
    char stem[32];
    snprintf(stem, sizeof stem, "%s", file);
    char *dot = strchr(stem, '.');
    if (dot) *dot = 0;
    StageRoles *r = calloc(1, sizeof *r);
    bool have = roles_load(b->roles_dir, stem, r);
    char sname[80];
    snprintf(sname, sizeof sname, "%s", have && r->name[0] ? r->name : stem);
    f32 scale = gp ? RF(&a, gp) : 1.0F;
    if (!(scale > 0.0F)) scale = 1.0F;
    DataAddr ents = R32(&a, mh + 8);
    u32 n = R32(&a, mh + 0xC);
    for (u32 g = 0; g < n && g < ROLE_GOBJS; g++) {
        DataAddr ent = ents + g * 0x34, joint = R32(&a, ent);
        if (!ptr_ok(&a, joint)) continue;
        DataAddr al = R32(&a, ent + 4), ml = R32(&a, ent + 8);
        u32 ns = 0;
        while (ns < 32 && ((al && R32(&a, al + 4 * ns)) || (ml && R32(&a, ml + 4 * ns)))) ns++;
        u32 jd[4096];
        TreeCount t = { 0, 0, jd, 4096 };
        masset_tree_walk(&a, joint, &t, 0);
        if (!t.dobjs) continue;   // joints only (the logic GObjs: positions, camera, lights): nothing to draw, not a model asset
        s32 *par = calloc(t.joints ? t.joints : 1, sizeof *par);
        u32 np = 0;
        tree_parents(&a, joint, -1, par, t.joints, &np, 0);
        const RoleLine *rl = &r->g[g];
        const char *role;
        const char *grp = rl->set ? cat_group(rl->cat, &role) : cat_group("", &role);
        MeleeAsset *e = masset_push(b);
        e->type = MASSET_STAGE_GOBJ;
        snprintf(e->file, sizeof e->file, "%s", file);
        snprintf(e->node, sizeof e->node, "map/%u", (unsigned)g);
        e->a = (s32)g;
        e->nsets = (u16)ns;
        e->kind = ns ? MASSET_KIND_ANIMATED : MASSET_KIND_MODEL;
        e->scale = scale;
        e->evidence = rl->set ? ev_of(rl->ev) : MASSET_EV_UNKNOWN;
        snprintf(e->role, sizeof e->role, "%s", role);
        if (rl->set) snprintf(e->name, sizeof e->name, "%s (gobj %u)", rl->name, (unsigned)g);
        else snprintf(e->name, sizeof e->name, "map gobj %u", (unsigned)g);
        if (r->depth[g][0] && (!strcmp(role, "backdrop") || !strcmp(role, "sky")))
            snprintf(e->group, sizeof e->group, "Stages/%s/%s (%s)", sname, grp, r->depth[g]);
        else snprintf(e->group, sizeof e->group, "Stages/%s/%s", sname, grp);
        if (rl->set) snprintf(e->ref, sizeof e->ref, "melee src/melee/gr/%s", rl->ref);
        else snprintf(e->ref, sizeof e->ref, "%s", have ? "no role line for this map gobj" : "no role file for this stage yet");
        snprintf(e->note, sizeof e->note, "%s%s%s%s%u joints, %u meshes, %u animation sets", rl->note, rl->note[0] ? "; " : "", r->extra[g],
                 r->extra[g][0] ? "; " : "", (unsigned)t.joints, (unsigned)t.dobjs, (unsigned)ns);
        // the joints the code singles out: their subtrees are assets of their own (their meshes counted under their role)
        u32 gobj_dobjs = t.dobjs;
        u8 *taken = calloc(t.joints ? t.joints : 1, 1);
        for (u32 k = 0; k < r->nj; k++) {
            const RoleJoint *rj = &r->j[k];
            if (rj->gobj != (s16)g || rj->joint < 0 || (u32)rj->joint >= t.joints) continue;
            u32 sub = 0;
            for (u32 j = (u32)rj->joint; j < t.joints; j++) {
                // j is in the subtree while its parent chain reaches rj->joint
                s32 p = (s32)j;
                while (p >= 0 && p != rj->joint) p = par[p];
                if (p != rj->joint) break;
                if (!taken[j]) {
                    sub += jd[j];
                    taken[j] = 1;
                }
            }
            u32 subd = 0;
            for (u32 j = (u32)rj->joint; j < t.joints; j++) {
                s32 p = (s32)j;
                while (p >= 0 && p != rj->joint) p = par[p];
                if (p != rj->joint) break;
                subd += jd[j];
            }
            const char *jrole;
            const char *jgrp = cat_group(rj->r.cat, &jrole);
            if (!subd) {   // a joint with no meshes under it (a spawn point, a camera anchor): a line in its GObj's note, not an asset
                char s[160];
                snprintf(s, sizeof s, "j%d: %.120s", (int)rj->joint, rj->r.name);
                for (s32 q = (s32)b->c->n - 1; q >= 0; q--)
                    if (b->c->e[q].type == MASSET_STAGE_GOBJ && b->c->e[q].a == (s32)g && !strcmp(b->c->e[q].file, file)) {
                        append(b->c->e[q].note, sizeof b->c->e[q].note, s);
                        break;
                    }
                continue;
            }
            MeleeAsset *je = masset_push(b);
            je->type = MASSET_STAGE_JOINT;
            snprintf(je->file, sizeof je->file, "%s", file);
            snprintf(je->node, sizeof je->node, "map/%u/j%d", (unsigned)g, (int)rj->joint);
            je->a = (s32)g, je->b = rj->joint;
            je->nsets = (u16)ns;
            je->kind = ns ? MASSET_KIND_ANIMATED : MASSET_KIND_MODEL;
            je->scale = scale;
            je->evidence = ev_of(rj->r.ev);
            je->ndobj = sub;
            gobj_dobjs -= sub;
            snprintf(je->role, sizeof je->role, "%s", jrole);
            snprintf(je->name, sizeof je->name, "%s (gobj %u joint %d)", rj->r.name, (unsigned)g, (int)rj->joint);
            snprintf(je->group, sizeof je->group, "Stages/%s/%s", sname, jgrp);
            snprintf(je->ref, sizeof je->ref, "melee src/melee/gr/%s", rj->r.ref);
            snprintf(je->note, sizeof je->note, "%s%spart of melee:%s#map/%u; %u meshes in its subtree", rj->r.note, rj->r.note[0] ? "; " : "", file,
                     (unsigned)g, (unsigned)subd);
        }
        free(taken);
        free(par);
        for (s32 q = (s32)b->c->n - 1; q >= 0; q--)
            if (b->c->e[q].type == MASSET_STAGE_GOBJ && b->c->e[q].a == (s32)g && !strcmp(b->c->e[q].file, file)) {
                b->c->e[q].ndobj = gobj_dobjs;
                break;
            }
    }
    // the stage's own items and enemies (itemdata: {ItemKind, Article *} pairs, NULL-ended; ref: gr/ground.c Ground_801C...)
    for (u32 i = 0; items && i < 64; i++) {
        DataAddr pr = R32(&a, items + 4 * i);
        if (!ptr_ok(&a, pr)) break;
        u32 kind = R32(&a, pr);
        char group[160];
        bool enemy = kind >= 0xD1 && kind <= 0xDE;   // It_Kind_Old_Kuri .. It_Kind_Tincle: the adventure stages' actors
        snprintf(group, sizeof group, enemy ? "Enemies/%s" : "Stages/%s/items", sname);
        add_item(b, &a, file, R32(&a, pr + 4), "itemdata", -1, (s32)i, kind, group,
                 "the stage's itemdata (melee src/melee/gr/ground.c: it_8026B40C per entry)", MASSET_EV_TRACED);
    }
    // joint trees the archive exports outside map_head (Poke Floats carries Fountain of Dreams' star field,
    // GrdIzumiStar_TopN_joint): models a stage's code loads by name; what each does is not established here
    {
        DataAddr seen[512];
        u32 nseen = 0;
        char group[160];
        snprintf(group, sizeof group, "Stages/%s/other joint trees (by name)", sname);
        for (u32 k = 0; k < d.nroots; k++) {
            const char *nm = d.root_names[k];
            if (!ends_with(nm, "_joint") || ends_with(nm, "_animjoint") || ends_with(nm, "_matanim_joint") || ends_with(nm, "_shapeanim_joint")) continue;
            u32 before = b->c->n;
            add_ui_model(b, &a, file, group, nm, 0, MASSET_JOINT, d.roots[k], 0, seen, &nseen);
            if (b->c->n > before) {
                MeleeAsset *e = &b->c->e[before];
                snprintf(e->group, sizeof e->group, "%s", group);
                snprintf(e->role, sizeof e->role, "%s", "");
                e->evidence = MASSET_EV_UNKNOWN;
                for (u32 q = 0; q < r->nroot; q++) {
                    if (strcmp(r->root[q].sym, nm)) continue;
                    const RoleLine *rl = &r->root[q].r;
                    const char *role;
                    const char *grp = cat_group(rl->cat, &role);
                    snprintf(e->role, sizeof e->role, "%s", role);
                    e->evidence = ev_of(rl->ev);
                    snprintf(e->name, sizeof e->name, "%s", rl->name);
                    if (r->root[q].depth[0]) snprintf(e->group, sizeof e->group, "Stages/%s/%s (%s)", sname, grp, r->root[q].depth);
                    else snprintf(e->group, sizeof e->group, "Stages/%s/%s", sname, grp);
                    snprintf(e->ref, sizeof e->ref, "melee src/melee/gr/%s", rl->ref);
                    snprintf(e->note, sizeof e->note, "%s", rl->note);
                }
            }
        }
    }
    masset_dat_free(&d);
    free(r);
    data_arena_free(&a);
}

// --- common items ---------------------------------------------------------------------------------------------------------

static void index_items(Build *b)
{
    const char *file = masset_has_file(b, "ItCo.usd") ? "ItCo.usd" : "ItCo.dat";
    DataArena a;
    MeleeDat d;
    if (!masset_load_dat(&a, file, &d)) return;
    DataAddr pub = melee_dat_root(&d, "itPublicData");
    masset_dat_free(&d);
    const char *ref = "itPublicData (melee src/melee/it/item.c:Item_80267978, it/iteffect.c)";
    // x4: kinds 0 .. It_Kind_Kuriboh - 1 (the common items and their projectiles), x8: the monsters from Kuriboh, xC: the
    // Pokemon from It_PKind_Start
    static const struct { u32 off, first, count; const char *group; } kLists[] = {
        { 4, 0x00, 0x23, "Items/Common items" }, { 4, 0x23, 0x08, "Items/Item projectiles and parts" },
        { 8, 0x2B, 0x05, "Enemies/Common (adventure)" }, { 12, 0xA1, 0x30, "Items/Pokemon" },
    };
    for (size_t l = 0; pub && l < SM_ARRAY_COUNT(kLists); l++) {
        DataAddr list = R32(&a, pub + kLists[l].off);
        u32 base = kLists[l].off == 4 ? 0 : kLists[l].first;
        for (u32 k = kLists[l].first; ptr_ok(&a, list) && k < kLists[l].first + kLists[l].count; k++) {
            u32 slot = k - base;
            char root[16];
            snprintf(root, sizeof root, "itPublicData");
            add_item(b, &a, file, R32(&a, list + 4 * slot), root, (s32)kLists[l].off, (s32)slot, k, kLists[l].group, ref, MASSET_EV_TRACED);
        }
    }
    data_arena_free(&a);
}

// --- menus, HUD, results, cutscenes ---------------------------------------------------------------------------------------

static const struct { const char *prefix, *group; } kUiFiles[] = {
    { "Mn", "Menus" }, { "Gm", "Game screens" }, { "If", "HUD" }, { "Ir", "1P mode intros" }, { "Nt", "Notices" }, { "Vi", "Cutscenes" },
};

static bool ends_with(const char *s, const char *t)
{
    size_t a = strlen(s), b = strlen(t);
    return a >= b && !strcmp(s + a - b, t);
}

static void add_ui_model(Build *b, const DataArena *a, const char *file, const char *group, const char *root, s32 k, u8 type,
                         DataAddr joint, u32 nsets, DataAddr *seen, u32 *nseen)
{
    for (u32 i = 0; i < *nseen; i++)
        if (seen[i] == joint) return;
    if (*nseen < 512) seen[(*nseen)++] = joint;
    TreeCount t = { 0 };
    masset_tree_walk(a, joint, &t, 0);
    if (!t.dobjs) return;
    MeleeAsset *e = masset_push(b);
    e->type = type;
    snprintf(e->file, sizeof e->file, "%s", file);
    if (type == MASSET_SCENE) snprintf(e->node, sizeof e->node, "scene/%s/%d", root, (int)k);
    else snprintf(e->node, sizeof e->node, "joint/%s", root);
    snprintf(e->root, sizeof e->root, "%s", root);
    e->a = k;
    e->nsets = (u16)nsets;
    e->kind = nsets ? MASSET_KIND_ANIMATED : MASSET_KIND_MODEL;
    e->ndobj = t.dobjs;
    e->evidence = MASSET_EV_INFERRED;
    snprintf(e->role, sizeof e->role, "ui");
    char base[64];
    snprintf(base, sizeof base, "%s", root);
    char *cut = strstr(base, "_scene_");
    if (!cut && ends_with(base, "Scene")) cut = base + strlen(base) - 5;
    if (!cut) cut = strstr(base, "_Top_joint");
    if (!cut) cut = strstr(base, "_joint");
    if (cut) *cut = 0;
    if (type == MASSET_SCENE) snprintf(e->name, sizeof e->name, "%s model %d", base, (int)k);
    else snprintf(e->name, sizeof e->name, "%s", base);
    char stem[24];
    snprintf(stem, sizeof stem, "%s", file);
    char *dot = strchr(stem, '.');
    if (dot) *dot = 0;
    snprintf(e->group, sizeof e->group, "%s/%s", group, stem);
    snprintf(e->ref, sizeof e->ref, "the game's own symbol %s in %s (a %s)", root, file,
             type == MASSET_SCENE ? "SceneDesc model: melee src/melee/sc/types.h" : "top-level joint tree");
    snprintf(e->note, sizeof e->note, "%u joints, %u meshes, %u animation sets", (unsigned)t.joints, (unsigned)t.dobjs, (unsigned)nsets);
}

static u32 list_len(const DataArena *a, DataAddr list)
{
    u32 n = 0;
    while (list && n < 32 && ptr_ok(a, R32(a, list + 4 * n))) n++;
    return n;
}

static void index_ui_file(Build *b, const char *file, const char *group)
{
    DataArena a;
    MeleeDat d;
    if (!masset_load_dat(&a, file, &d)) return;
    DataAddr seen[512];
    u32 nseen = 0;
    // scenes first (their models carry their animation lists), then the bare joint trees not already seen
    for (int pass = 0; pass < 2; pass++)
        for (u32 r = 0; r < d.nroots; r++) {
            const char *nm = d.root_names[r];
            DataAddr at = d.roots[r];
            bool desc = ends_with(nm, "_scene_data") || ends_with(nm, "Scene");   // a SceneDesc (the cutscenes' visualNNNNScene too)
            if (pass == 0 && (desc || ends_with(nm, "_scene_models") || ends_with(nm, "_scene_modelset"))) {
                DataAddr models = desc ? R32(&a, at) : at;   // SceneDesc.models, else the list itself
                for (u32 k = 0; k < 32; k++) {
                    DataAddr md = R32(&a, models + 4 * k);
                    if (!ptr_ok(&a, md)) break;
                    DataAddr joint = R32(&a, md);
                    if (!ptr_ok(&a, joint)) continue;
                    DataAddr al = R32(&a, md + 4), ml = R32(&a, md + 8);
                    u32 ns = list_len(&a, al) > list_len(&a, ml) ? list_len(&a, al) : list_len(&a, ml);
                    add_ui_model(b, &a, file, group, nm, (s32)k, MASSET_SCENE, joint, ns, seen, &nseen);
                }
            }
            if (pass == 1 && ends_with(nm, "_joint") && !ends_with(nm, "_animjoint") && !ends_with(nm, "_matanim_joint") &&
                !ends_with(nm, "_shapeanim_joint")) {
                char an[96], mn[96];
                size_t l = strlen(nm) - strlen("_joint");
                snprintf(an, sizeof an, "%.*s_animjoint", (int)l, nm);
                snprintf(mn, sizeof mn, "%.*s_matanim_joint", (int)l, nm);
                u32 ns = (melee_dat_root(&d, an) || melee_dat_root(&d, mn)) ? 1 : 0;
                if (ptr_ok(&a, at)) add_ui_model(b, &a, file, group, nm, 0, MASSET_JOINT, at, ns, seen, &nseen);
            }
        }
    masset_dat_free(&d);
    data_arena_free(&a);
}

static void index_ui(Build *b)
{
    for (u32 i = 0; i < b->nfiles; i++) {
        const char *f = b->files[i];
        const char *group = NULL;
        for (size_t k = 0; k < SM_ARRAY_COUNT(kUiFiles); k++)
            if (!strncmp(f, kUiFiles[k].prefix, 2)) group = kUiFiles[k].group;
        if (!group) continue;
        bool usd = ends_with(f, ".usd"), dat = ends_with(f, ".dat");
        if (!usd && !dat) continue;
        if (dat) {   // a US disc loads the .usd where there is one (the English text and art)
            char alt[40];
            snprintf(alt, sizeof alt, "%.*s.usd", (int)(strlen(f) - 4), f);
            if (masset_has_file(b, alt)) continue;
        }
        index_ui_file(b, f, group);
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

static void cat_write(const MeleeAssetCat *c, SmWriter *w)
{
    char buf[256];
    int n = snprintf(buf, sizeof buf, "{\"version\":%u,\"dobj_ev\":[%u,%u,%u],\"assets\":[\n", CAT_VERSION, c->dobj_ev[0], c->dobj_ev[1],
                     c->dobj_ev[2]);
    sm_put_bytes(w, buf, (size_t)n);
    for (u32 i = 0; i < c->n; i++) {
        const MeleeAsset *e = &c->e[i];
        n = snprintf(buf, sizeof buf, "{\"type\":%u,\"kind\":%u,\"ev\":%u,\"a\":%d,\"b\":%d,\"nsets\":%u,\"ndobj\":%u,\"scale\":%.9g,\"play\":%u,\"pid\":%u,",
                     e->type, e->kind, e->evidence, (int)e->a, (int)e->b, e->nsets, (unsigned)e->ndobj, (double)e->scale, e->play, (unsigned)e->play_id);
        sm_put_bytes(w, buf, (size_t)n);
        jstr(w, "file", e->file, true);
        jstr(w, "node", e->node, true);
        jstr(w, "root", e->root, true);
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

static bool cat_read(MeleeAssetCat *c, const u8 *bytes, size_t len)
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
    c->e = calloc(c->n ? c->n : 1, sizeof *c->e);
    const Json *ev = json_get(root, "dobj_ev");
    for (int k = 0; k < 3; k++) c->dobj_ev[k] = (u32)json_num(json_at(ev, k), 0);
    for (u32 i = 0; i < c->n; i++) {
        const Json *o = json_at(arr, (int)i);
        MeleeAsset *e = &c->e[i];
        e->type = (u8)json_num(json_get(o, "type"), 0);
        e->kind = (u8)json_num(json_get(o, "kind"), 0);
        e->evidence = (u8)json_num(json_get(o, "ev"), 2);
        e->a = (s32)json_num(json_get(o, "a"), 0);
        e->b = (s32)json_num(json_get(o, "b"), -1);
        e->nsets = (u16)json_num(json_get(o, "nsets"), 0);
        e->ndobj = (u32)json_num(json_get(o, "ndobj"), 0);
        e->scale = (f32)json_num(json_get(o, "scale"), 1.0);
        e->play = (u8)json_num(json_get(o, "play"), 0);
        e->play_id = (u32)json_num(json_get(o, "pid"), 0);
        jcopy(e->file, sizeof e->file, o, "file");
        jcopy(e->node, sizeof e->node, o, "node");
        jcopy(e->root, sizeof e->root, o, "root");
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
    u64 h = 0x6D656C65655F726Full;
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

static void stats(MeleeAssetCat *c)
{
    memset(c->dobj_ev, 0, sizeof c->dobj_ev);
    for (u32 i = 0; i < c->n; i++) c->dobj_ev[c->e[i].evidence < 3 ? c->e[i].evidence : 2] += c->e[i].ndobj;
}

bool melee_assets_index(MeleeAssetCat *c, const char *roles_dir, bool use_cache, char *err, size_t errlen)
{
    memset(c, 0, sizeof *c);
    if (!melee_is_open()) {
        snprintf(err, errlen, "no Melee disc open");
        return false;
    }
    f64 t0 = now_ms();
    char dir[1024];
    if (roles_dir) snprintf(dir, sizeof dir, "%s", roles_dir);
    else snprintf(dir, sizeof dir, "%s/assets/melee", sm_data_dir());
    SmCacheKey key = { "melee", "assets", "catalogue", sm_cache_mix(melee_source(), roles_hash(dir)), CAT_VERSION };
    u8 *bytes = NULL;
    size_t len = 0;
    if (use_cache && key.source != sm_cache_mix(0, roles_hash(dir)) && sm_cache_get(&key, &bytes, &len)) {
        bool ok = cat_read(c, bytes, len);
        free(bytes);
        if (ok) {
            c->from_cache = true;
            c->build_ms = (f32)(now_ms() - t0);
            return true;
        }
        melee_assets_free(c);
    }
    Build b;
    memset(&b, 0, sizeof b);
    b.c = c;
    b.roles_dir = dir;
    load_tables(&b);
    melee_each_file(on_file, &b);
    for (u32 i = 0; i < b.nfiles; i++)
        if (!strncmp(b.files[i], "Gr", 2) && ends_with(b.files[i], ".dat")) index_stage(&b, b.files[i]);
    index_items(&b);
    masset_index_effects(&b);   // (after the items: it reads their scripts)
    index_ui(&b);
    free(b.files);
    free(b.kinds);
    stats(c);
    if (use_cache) {
        SmWriter w = { 0 };
        cat_write(c, &w);
        sm_cache_put(&key, w.buf, w.len);
        free(w.buf);
    }
    c->build_ms = (f32)(now_ms() - t0);
    return true;
}

void melee_assets_free(MeleeAssetCat *c)
{
    free(c->e);
    memset(c, 0, sizeof *c);
}

s32 melee_assets_find(const MeleeAssetCat *c, const char *node_id)
{
    const char *hash = strchr(node_id, '#');
    if (!hash) return -1;
    size_t fl = (size_t)(hash - node_id);
    for (u32 i = 0; i < c->n; i++)
        if (strlen(c->e[i].file) == fl && !strncmp(c->e[i].file, node_id, fl) && !strcmp(c->e[i].node, hash + 1)) return (s32)i;
    return -1;
}

// --- loading --------------------------------------------------------------------------------------------------------------

static void sets_from_lists(const DataArena *a, DataAddr al, DataAddr ml, DataAddr *aj, DataAddr *mj, u32 *ns)
{
    *ns = 0;
    for (u32 k = 0; k < 32; k++) {
        aj[k] = al ? R32(a, al + 4 * k) : 0;
        mj[k] = ml ? R32(a, ml + 4 * k) : 0;
        if (!aj[k] && !mj[k]) break;
        (*ns)++;
    }
}

bool melee_asset_model_load(const MeleeAsset *e, MeleeItemModel *m, u32 *first, u32 *count, char *err, size_t errlen)
{
    *first = *count = 0;
    DataArena a;
    MeleeDat d;
    if (!masset_load_dat(&a, e->file, &d)) {
        snprintf(err, errlen, "%s unreadable (is the disc open?)", e->file);
        return false;
    }
    DataAddr joint = 0, aj[32] = { 0 }, mj[32] = { 0 };
    u8 loops[32] = { 0 };
    u32 ns = 0;
    bool keep_root = true;
    switch (e->type) {
    case MASSET_STAGE_GOBJ:
    case MASSET_STAGE_JOINT: {
        DataAddr mh = melee_dat_root(&d, "map_head");
        DataAddr ent = R32(&a, mh + 8) + (u32)e->a * 0x34;
        if (mh && (u32)e->a < R32(&a, mh + 0xC)) {
            joint = R32(&a, ent);
            sets_from_lists(&a, R32(&a, ent + 4), R32(&a, ent + 8), aj, mj, &ns);
            DataAddr lp = R32(&a, ent + 0x28);   // map_head GObj +0x28: per set, loop forced (melee_stagegfx.c load_gobj)
            for (u32 k = 0; k < ns && lp; k++) loops[k] = in_arena(&a, lp + k, 1) ? *data_ptr(&a, lp + k) : 0;
        }
        break;
    }
    case MASSET_EFFECT: {
        DataAddr table = d.nroots ? d.roots[0] : 0, e0 = table + 8 + 20u * (u32)e->b;
        joint = R32(&a, e0 + 4);
        aj[0] = R32(&a, e0 + 8), mj[0] = R32(&a, e0 + 12);
        ns = aj[0] || mj[0] ? 1 : 0;
        keep_root = false;
        break;
    }
    case MASSET_ITEM: {
        DataAddr art = 0;
        if (e->a < 0) {
            DataAddr items = melee_dat_root(&d, "itemdata"), pr = R32(&a, items + 4u * (u32)e->b);
            art = R32(&a, pr + 4);
        } else {
            DataAddr pub = melee_dat_root(&d, e->root);
            art = R32(&a, R32(&a, pub + (u32)e->a) + 4u * (u32)e->b);
        }
        DataAddr md = R32(&a, art + 0x10), st = R32(&a, art + 0xC);
        joint = R32(&a, md);
        ns = article_sets(&a, art);
        for (u32 k = 0; k < ns; k++) aj[k] = R32(&a, st + k * 16u), mj[k] = R32(&a, st + k * 16u + 4);
        keep_root = false;
        break;
    }
    case MASSET_SCENE: {
        DataAddr at = melee_dat_root(&d, e->root);
        DataAddr models = ends_with(e->root, "_scene_data") || ends_with(e->root, "Scene") ? R32(&a, at) : at;
        DataAddr md = R32(&a, models + 4u * (u32)e->a);
        joint = R32(&a, md);
        sets_from_lists(&a, R32(&a, md + 4), R32(&a, md + 8), aj, mj, &ns);
        break;
    }
    case MASSET_JOINT: {
        joint = melee_dat_root(&d, e->root);
        char an[96], mn[96];
        size_t l = strlen(e->root) - strlen("_joint");
        snprintf(an, sizeof an, "%.*s_animjoint", (int)l, e->root);
        snprintf(mn, sizeof mn, "%.*s_matanim_joint", (int)l, e->root);
        aj[0] = melee_dat_root(&d, an), mj[0] = melee_dat_root(&d, mn);
        ns = aj[0] || mj[0] ? 1 : 0;
        break;
    }
    default: break;
    }
    masset_dat_free(&d);
    bool ok = joint && melee_joint_model_load_sets(m, &a, joint, aj, mj, loops, ns, keep_root, err, errlen);
    if (!joint) snprintf(err, errlen, "%s#%s: not found in the file", e->file, e->node);
    m->hsd.a = NULL;   // (the arena goes; the model keeps its copies, as melee_stagegfx.c)
    data_arena_free(&a);
    if (!ok) return false;
    // Fountain of Dreams' star field (and Poke Floats' unused copy): the game draws its GX points at size 18 (grIzumi_801CCB90)
    if (e->type == MASSET_JOINT && !strcmp(e->root, "GrdIzumiStar_TopN_joint")) hsd_points_size(&m->rm, 0, 18);
    if (e->type == MASSET_STAGE_JOINT && e->b >= 0 && (u32)e->b < m->hsd.tree.n) {
        *first = (u32)e->b;
        *count = hsd_anim_subtree(m->anim, (u32)e->b);
    }
    return true;
}

f32 melee_asset_clip_frames(const MeleeItemModel *m, u32 set, bool *loops)
{
    f32 end = 0.0F;
    bool lp = false;
    if (!m->animated || set >= m->nstates) {
        if (loops) *loops = false;
        return 0.0F;
    }
    // the longest track over the joints (hsd_anim_end reports a subtree's first AObj: ask every joint)
    for (u32 j = 0; j < m->hsd.tree.n; j++)
        for (u32 mask = 1; mask <= 2; mask++) {
            f32 x = hsd_anim_end(m->anim, &m->hsd, set, j, mask);
            if (x > end) end = x, lp = hsd_anim_loops(m->anim, &m->hsd, set, j, mask);
        }
    if (loops) *loops = lp;
    return end;
}
