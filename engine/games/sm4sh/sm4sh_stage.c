// sm4sh_stage.c — see sm4sh_stage.h.
#include "sm4sh_stage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_be.h"

#define BASE 0xEB

typedef struct Rd { const u8 *d; u32 n, p; bool bad; } Rd;

static bool need(Rd *r, u32 k) { if (r->p + k > r->n) r->bad = true; return !r->bad; }
static u8 rb(Rd *r) { return need(r, 1) ? r->d[r->p++] : 0; }
static s32 ri(Rd *r) { if (!need(r, 4)) return 0; s32 v = be_s32(r->d + r->p); r->p += 4; return v; }
static f32 rf(Rd *r) { if (!need(r, 4)) return 0; f32 v = be_f32(r->d + r->p); r->p += 4; return v; }
static s32 count(Rd *r) { rb(r); s32 n = ri(r); if (n < 0 || n > 100000) r->bad = true; return r->bad ? 0 : n; }

typedef struct Base { char name[0x39], sub[0x41], bone[0x41]; Vec3 start; bool use_start; } Base;

static void base(Rd *r, Base *b)
{
    memset(b, 0, sizeof *b);
    if (!need(r, BASE)) return;
    const u8 *q = r->d + r->p;
    memcpy(b->name, q + 13, 0x38);
    memcpy(b->sub, q + 0x46, 0x40);
    b->start = v3(be_f32(q + 0x87), be_f32(q + 0x8B), be_f32(q + 0x8F));
    b->use_start = q[0x93] != 0;
    memcpy(b->bone, q + 0xAB, 0x40);
    r->p += BASE;
}

typedef struct Grow { s32 capv, capl, capo, capp; } Grow;

static void *grow(void *p, s32 *cap, s32 need_n, size_t sz)
{
    if (need_n <= *cap) return p;
    while (*cap < need_n) *cap = *cap ? *cap * 2 : 64;
    return realloc(p, sz * (size_t)*cap);
}

static int kind_from_normal(Vec2 n)
{
    f32 ax = n.x < 0 ? -n.x : n.x, ay = n.y < 0 ? -n.y : n.y;
    if (ay >= ax) return n.y > 0 ? SM_LINE_FLOOR : SM_LINE_CEIL;
    return n.x > 0 ? SM_LINE_RWALL : SM_LINE_LWALL;
}

static void add_point(Stage *st, Grow *g, Vec2 p, s32 kind, s32 index)
{
    st->points = grow(st->points, &g->capp, st->npoints + 1, sizeof *st->points);
    st->points[st->npoints++] = (StagePoint){ v3(p.x, p.y, 0), kind, index, kind };
}

bool sm4sh_stage_parse(const u8 *d, u32 size, Stage *st, Sm4shStageInfo *info)
{
    Sm4shStageInfo scratch;
    if (!info) info = &scratch;
    memset(info, 0, sizeof *info);
    memset(st, 0, sizeof *st);
    st->game = "sm4sh";
    if (size < 10 || memcmp(d + 6, "LVD1", 4)) return false;
    Rd r = { d, size, 10, false };
    Grow g = { 0 };
    s32 nc = count(&r);
    for (s32 c = 0; c < nc && !r.bad; c++) {
        Base b;
        base(&r, &b);
        u8 fl[4];
        for (int i = 0; i < 4; i++) fl[i] = rb(&r);
        s32 nv = count(&r);
        s32 v0 = st->nverts, l0 = st->nlines;
        st->verts = grow(st->verts, &g.capv, st->nverts + 2 * nv, sizeof *st->verts);
        Vec2 *pts = malloc(sizeof *pts * (size_t)(nv ? nv : 1));
        for (s32 i = 0; i < nv; i++) { rb(&r); pts[i].x = rf(&r); pts[i].y = rf(&r); }
        s32 nn = count(&r);
        Vec2 *nrm = malloc(sizeof *nrm * (size_t)(nn ? nn : 1));
        for (s32 i = 0; i < nn; i++) { rb(&r); nrm[i].x = rf(&r); nrm[i].y = rf(&r); }
        s32 ncl = count(&r);
        struct { Vec2 p; f32 lr; s32 seg; } *cl = malloc(sizeof *cl * (size_t)(ncl ? ncl : 1));
        for (s32 i = 0; i < ncl; i++) {
            Base cb;
            base(&r, &cb);
            rb(&r);
            cl[i].p.x = rf(&r), cl[i].p.y = rf(&r), cl[i].lr = rf(&r), cl[i].seg = ri(&r);
        }
        s32 nm = count(&r);
        u8 (*mat)[12] = malloc(12 * (size_t)(nm ? nm : 1));
        for (s32 i = 0; i < nm; i++) { rb(&r); if (need(&r, 12)) memcpy(mat[i], d + r.p, 12), r.p += 12; }
        if (r.bad) { free(pts); free(nrm); free(cl); free(mat); break; }
        info->ncollisions++;
        info->ncliffs += (u32)ncl;
        if (fl[3]) info->npass++;
        if (b.bone[0]) info->bound_collisions++;
        st->objects = grow(st->objects, &g.capo, st->nobjects + 1, sizeof *st->objects);
        s32 obj = st->nobjects++;
        st->objects[obj] = (StageObject){ .binding = b.bone[0] ? obj : -1 };
        if (info->ncols < SM4SH_STAGE_MAX_COLS) {
            __typeof__(info->col[0]) *ic = &info->col[info->ncols++];
            ic->object = obj;
            memcpy(ic->name, b.name, sizeof ic->name);
            memcpy(ic->set, b.sub, sizeof ic->set);
            memcpy(ic->bone, b.bone, sizeof ic->bone);
            ic->start = b.start;
            ic->use_start = b.use_start;
            ic->dynamic = fl[1] != 0;
        }
        s32 nseg = nv - 1;
        bool closed = nv > 2 && pts[0].x == pts[nv - 1].x && pts[0].y == pts[nv - 1].y;
        st->lines = grow(st->lines, &g.capl, st->nlines + (nseg > 0 ? nseg : 0), sizeof *st->lines);
        for (s32 k = 0; k < nseg; k++) {
            Vec2 a = pts[k], bb = pts[k + 1];
            Vec2 n = k < nn ? nrm[k] : (Vec2){ -(bb.y - a.y), bb.x - a.x };
            u8 m10 = k < nm ? mat[k][10] : 0;
            u32 surf = 0;
            if (fl[3]) surf |= SM_SURF_PASS;
            if (m10 & 0x40) surf |= SM_SURF_LEDGE_L;
            if (m10 & 0x80) surf |= SM_SURF_LEDGE_R;
            if (m10 & 0x10) surf |= SM_SURF_NO_WALLJUMP;
            if (m10 & ~0xD0u) info->unknown_material_bits++;
            u32 material = k < nm ? mat[k][3] : 0;
            u32 raw = k < nm ? (u32)mat[k][8] << 24 | (u32)mat[k][9] << 16 | (u32)mat[k][10] << 8 | mat[k][11] : 0;
            StageVertex *v = &st->verts[st->nverts];
            v[0] = (StageVertex){ a, surf, material, raw };
            v[1] = (StageVertex){ bb, 0, material, raw };
            StageLine *ln = &st->lines[st->nlines];
            memset(ln, 0, sizeof *ln);
            ln->v0 = st->nverts;
            ln->nverts = 2;
            ln->kind = (u8)kind_from_normal(n);
            ln->object = obj;
            bool horiz = ln->kind == SM_LINE_FLOOR || ln->kind == SM_LINE_CEIL;
            bool start_low = horiz ? a.x <= bb.x : a.y <= bb.y;
            s32 before = k > 0 ? l0 + k - 1 : (closed ? l0 + nseg - 1 : -1);
            s32 after = k + 1 < nseg ? l0 + k + 1 : (closed ? l0 : -1);
            ln->prev = start_low ? before : after;
            ln->next = start_low ? after : before;
            st->nverts += 2;
            st->nlines++;
            info->nsegments++;
        }
        for (s32 i = 0; i < ncl; i++) {
            s32 s = cl[i].seg;
            if (s < 0 || s >= nseg) { info->cliff_mismatch++; continue; }
            u32 want = cl[i].lr < 0 ? SM_SURF_LEDGE_L : SM_SURF_LEDGE_R;
            if (!(st->verts[v0 + 2 * s].flags & want)) info->cliff_mismatch++;
        }
        free(pts);
        free(nrm);
        free(cl);
        free(mat);
    }
    for (int sec = 0; sec < 2 && !r.bad; sec++) {
        s32 n = count(&r);
        for (s32 i = 0; i < n && !r.bad; i++) {
            Base b;
            base(&r, &b);
            rb(&r);
            Vec2 p = { rf(&r), rf(&r) };
            add_point(st, &g, p, sec == 0 ? SM_POINT_SPAWN : SM_POINT_RESPAWN, i);
            if (sec == 0) info->nspawns++;
            else info->nrespawns++;
        }
    }
    for (int sec = 0; sec < 2 && !r.bad; sec++) {
        s32 n = count(&r);
        for (s32 i = 0; i < n && !r.bad; i++) {
            Base b;
            base(&r, &b);
            rb(&r);
            StageRect rc;
            rc.left = rf(&r), rc.right = rf(&r), rc.top = rf(&r), rc.bottom = rf(&r);
            if (i == 0 && sec == 0) st->camera = rc, info->have_camera = true;
            if (i == 0 && sec == 1) st->blast = rc, info->have_blast = true;
        }
    }
    if (!st->nlines) { sm4sh_stage_free(st); return false; }
    for (s32 i = 0; i < st->nverts; i++) {
        Vec2 p = st->verts[i].pos;
        if (i == 0 || p.x < st->bounds.left) st->bounds.left = p.x;
        if (i == 0 || p.x > st->bounds.right) st->bounds.right = p.x;
        if (i == 0 || p.y > st->bounds.top) st->bounds.top = p.y;
        if (i == 0 || p.y < st->bounds.bottom) st->bounds.bottom = p.y;
    }
    stage_finalize(st);
    return true;
}

typedef struct LvdFind { char *out; size_t n; bool found; } LvdFind;

static void lvd_walk(const char *path, u32 size, u32 flags, void *user)
{
    (void)size, (void)flags;
    LvdFind *f = user;
    size_t l = strlen(path);
    if (f->found || l < 5 || strcmp(path + l - 4, ".lvd")) return;
    snprintf(f->out, f->n, "%s", path);
    f->found = true;
}

// The first .lvd under stage/end/<name>/param/.
static bool omega_lvd_find(Sm4shFs *fs, const char *name, char *out, size_t n)
{
    char prefix[128];
    snprintf(prefix, sizeof prefix, "stage/end/%s/param/", name);
    LvdFind f = { out, n, false };
    sm4sh_fs_walk_prefix(fs, prefix, lvd_walk, &f);
    return f.found;
}

// A normal form's collisions at their start places (see sm4sh_stage.h), and the bounds over the placed vertices.
static void normal_place(Stage *st, const Sm4shStageInfo *info, const char *folder)
{
    // Wuhu Island's flying platform (Wufu_00: dyr_Ashiba01_set, start (0, -135)) is the exception: its vertices are already in
    // the match's frame (the spawns stand on them at y 0 and 5.44), the start being the platform's place on the island's map
    // (claim sm4sh.stage.lvd-start)
    bool wufu = !strcmp(folder, "Wufu");
    for (u32 i = 0; i < info->ncols; i++) {
        const __typeof__(info->col[0]) *c = &info->col[i];
        if (c->object < 0 || c->object >= st->nobjects) continue;
        StageObject *o = &st->objects[c->object];
        if (c->use_start && !wufu) o->offset = (Vec2){ c->start.x, c->start.y };
        // Midgar: the walls at the ring's seam (COL_00_ringL_inner / ringR_inner, x 0) stand only while a summon splits the
        // ring in two; whole, the seam is inside the floor (claim sm4sh.stage.midgar-ring)
        if (!strcmp(folder, "Midgar_f") && strstr(c->name, "_inner")) o->flags |= SM_OBJ_OFF;
    }
    // Wuhu Island: the game stands ports 0 and 1 at x -66 / 66 on the platform's flat middle (y 0), not at the file's START_00_P01 / P02
    // (-82.5 / 82.5 on the wings' rise, y 5.44): tests/sm4sh/stage_wufu.txt's recording (claim sm4sh.stage.wufu-spawns)
    for (s32 i = 0; wufu && i < st->npoints; i++)
        if (st->points[i].kind == SM_POINT_SPAWN && st->points[i].index < 2) st->points[i].pos = v3(st->points[i].index ? 66.0F : -66.0F, 0.0F, 0.0F);
    bool first = true;
    for (s32 l = 0; l < st->nlines; l++) {
        const StageObject *o = &st->objects[st->lines[l].object];
        if (o->flags & SM_OBJ_OFF) continue;
        for (s32 k = 0; k < st->lines[l].nverts; k++) {
            Vec2 p = st->verts[st->lines[l].v0 + k].pos;
            p.x += o->offset.x, p.y += o->offset.y;
            if (first || p.x < st->bounds.left) st->bounds.left = p.x;
            if (first || p.x > st->bounds.right) st->bounds.right = p.x;
            if (first || p.y > st->bounds.top) st->bounds.top = p.y;
            if (first || p.y < st->bounds.bottom) st->bounds.bottom = p.y;
            first = false;
        }
    }
}

bool sm4sh_stage_load(Sm4shFs *fs, const char *folder, Stage *st, Sm4shStageInfo *info)
{
    Sm4shStageInfo scratch;
    if (!info) info = &scratch;
    memset(info, 0, sizeof *info);
    // "end/<Name>": the stage's Omega form (stage/end/<Name>/param/Z_<Name>_00.lvd); a path ending in .lvd: that file
    static const char *const pat[] = { "stage/melee/%s/param/%s_00.lvd", "stage/melee/%s/param/%s00.lvd" };
    // The Omega files are named Z_<Name>_00.lvd, <Name>00.lvd (the _f stages: Hyrule64_f00.lvd) or, for PunchOut2, after
    // PunchOut: those two spellings first, then the folder's first .lvd (claim sm4sh.stage.omega-lvd-names).
    static const char *const opat[] = { "stage/end/%s/param/Z_%s_00.lvd", "stage/end/%s/param/%s00.lvd" };
    bool omega = !strncmp(folder, "end/", 4), path = strlen(folder) > 4 && !strcmp(folder + strlen(folder) - 4, ".lvd");
    const bool path_given = path;
    for (int i = 0; i < 3; i++) {
        if (path) {
            if (i) break;
            snprintf(info->path, sizeof info->path, "%s", folder);
        } else if (omega) {
            if (i < 2) snprintf(info->path, sizeof info->path, opat[i], folder + 4, folder + 4);
            else if (!omega_lvd_find(fs, folder + 4, info->path, sizeof info->path)) break;
        } else {
            if (i > 1) break;
            snprintf(info->path, sizeof info->path, pat[i], folder, folder);
        }
        u32 n;
        u8 *b = sm4sh_fs_read(fs, info->path, &n);
        if (!b) continue;
        char path[256];
        memcpy(path, info->path, sizeof path);
        bool ok = sm4sh_stage_parse(b, n, st, info);
        memcpy(info->path, path, sizeof path);
        if (ok && !omega && !path_given) normal_place(st, info, folder);
        free(b);
        return ok;
    }
    memset(st, 0, sizeof *st);
    return false;
}

void sm4sh_stage_free(Stage *st)
{
    free(st->verts);
    free(st->lines);
    free(st->objects);
    free(st->points);
    memset(st, 0, sizeof *st);
}
