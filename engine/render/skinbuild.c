// skinbuild.c — see skinbuild.h. Render-side (libm allowed), never sim code.
#include "skinbuild.h"

#include <dirent.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rm_png.h"
#include "sm_cache.h"
#include "sm_hit.h"

// --- a draw's colour source ---------------------------------------------------------------------------------------

static bool cc_uses(const RmCombine *c, u8 sel)
{
    for (int k = 0; k < 4; k++)
        if (c->c[k] == sel) return true;
    return false;
}

s32 rm_color_source(const RmDraw *d)
{
    if (d->flags & RM_STAGED) {
        for (u32 s = 0; s < d->nstages && s < RM_STAGES; s++)
            for (int k = 0; k < 4; k++)
                if (d->stage[s].cin[k] == RM_IN_KC) return RM_CSRC_KONST + (s32)s;
        if (d->chan == RM_CHAN_VTX || d->chan == RM_CHAN_LIT_VTX) return RM_CSRC_VTX;
        return RM_CSRC_NONE;
    }
    // the N64 combiner's selectors (rmodel.h RmCombine: 3 primitive, 4 shade, 5 environment)
    bool two = (d->flags & RM_TWO_CYCLE) != 0;
    if (cc_uses(&d->cc[0], 3) || (two && cc_uses(&d->cc[1], 3))) return RM_CSRC_PRIM;
    if (cc_uses(&d->cc[0], 5) || (two && cc_uses(&d->cc[1], 5))) {
        // an environment colour that only multiplies by white is no colour of its own
        if (!(d->env[0] == 255 && d->env[1] == 255 && d->env[2] == 255)) return RM_CSRC_ENV;
    }
    if (!(d->flags & RM_LIT) && (d->flags & RM_SHADE) && (cc_uses(&d->cc[0], 4) || (two && cc_uses(&d->cc[1], 4)))) return RM_CSRC_VTX;
    return RM_CSRC_NONE;
}

bool rm_draw_color(const RmModel *m, const RmDraw *d, f32 rgb[3])
{
    s32 s = rm_color_source(d);
    if (s == RM_CSRC_PRIM) {
        for (int k = 0; k < 3; k++) rgb[k] = d->prim[k];
        return true;
    }
    if (s == RM_CSRC_ENV) {
        for (int k = 0; k < 3; k++) rgb[k] = d->env[k];
        return true;
    }
    if (s >= RM_CSRC_KONST) {
        for (int k = 0; k < 3; k++) rgb[k] = d->stage[s - RM_CSRC_KONST].k[k];
        return true;
    }
    if (s == RM_CSRC_VTX) {
        f64 a[3] = { 0, 0, 0 };
        u32 n = 0;
        for (u32 i = 0; i < d->count && d->first + i < m->nv; i++, n++)
            for (int k = 0; k < 3; k++) a[k] += m->v[d->first + i].color[k];
        if (!n) return false;
        for (int k = 0; k < 3; k++) rgb[k] = (f32)(a[k] / n);
        return true;
    }
    return false;
}

bool rm_draw_map_uv(const RmDraw *d, int k)
{
    if (k < 0 || k >= RM_MAPS || d->tex[k] < 0) return false;
    if (d->flags & RM_STAGED) return d->texgen[k] != RM_TG_SPHERE && d->texgen[k] != RM_TG_PROJ;
    return k < 2 && !(d->flags & RM_TEXGEN);
}

void rm_draw_uv_at(const RmDraw *d, const RmVertex *v, int k, f32 *u, f32 *w)
{
    if (!(d->flags & RM_STAGED)) {   // N64: the shader samples tile 0's set 0 and tile 1's set 1 as given
        const f32 *uv = k ? v->uv1 : v->uv0;
        *u = uv[0], *w = uv[1];
        return;
    }
    const f32 *uv = rm_vertex_uv(v, d->texgen[k]);
    if (!uv) uv = v->uv0;
    f32 su = uv[0], sv = uv[1];
    const f32 *tm = d->texmtx[k];
    *u = tm[0] * su + tm[1] * sv + tm[2];
    *w = tm[3] * su + tm[4] * sv + tm[5];
}

bool rm_draw_albedo_uv(const RmDraw *d) { return rm_draw_map_uv(d, 0); }

// --- zones ---------------------------------------------------------------------------------------------------------

u8 *skb_slot_zones(const RmSkin *skin, u32 njoints, const char *(*name)(void *user, u32 j), s32 (*parent)(void *user, u32 j), void *user)
{
    u8 *z = calloc(skin->nslots ? skin->nslots : 1, 1);
    u8 *jz = malloc(njoints ? njoints : 1);
    for (u32 b = 0; b < njoints; b++) {
        // a joint without a zone word takes its nearest ancestor's (parents come first)
        const char *nm = name(user, b);
        u8 zz = nm ? sk_zone_of_bone(nm) : (u8)SK_ZONE_NONE;
        s32 p = parent(user, b);
        if (zz == SK_ZONE_NONE && p >= 0 && (u32)p < b) zz = jz[p];
        jz[b] = zz;
    }
    for (u32 s = 0; s < skin->nslots; s++) {
        const RmSkinSlot *sl = &skin->slot[s];
        f32 bw = -1.0F;
        u32 bj = 0;
        for (u32 k = 0; k < sl->n; k++)
            if (skin->infl[sl->first + k].weight > bw) bw = skin->infl[sl->first + k].weight, bj = skin->infl[sl->first + k].joint;
        z[s] = bj < njoints ? jz[bj] : (u8)SK_ZONE_NONE;
    }
    free(jz);
    return z;
}

u8 skb_zone_at(f32 x, f32 y, const f32 bmin[3], const f32 bmax[3])
{
    f32 hgt = bmax[1] - bmin[1], cx = (bmin[0] + bmax[0]) * 0.5F, half = (bmax[0] - bmin[0]) * 0.5F;
    if (hgt <= 0.0F) return SK_ZONE_NONE;
    f32 h = (y - bmin[1]) / hgt, lat = half > 0.0F ? fabsf(x - cx) / half : 0.0F;
    if (h > 0.66F && lat < 0.55F) return SK_ZONE_HEAD;   // (fighters are big-headed: Mario's face starts at two thirds)
    if (h < 0.08F) return SK_ZONE_FOOT;
    if (h < 0.4F && lat < 0.5F) return SK_ZONE_LEG;
    if (lat > 0.72F) return SK_ZONE_HAND;
    if (lat > 0.42F && h > 0.35F) return SK_ZONE_ARM;
    return SK_ZONE_TORSO;
}

// --- a model's uses ---------------------------------------------------------------------------------------------------

typedef struct TexUse {
    s32 tex;
    const char *name;
    u32 ndraws;
    SkDrawIn *draws;
    f32 *uv;
    u8 *zone;
    u32 ntri;
    u64 cover[SK_COVER];
} TexUse;

typedef struct FlatUse {
    const char *name;
    u32 ndraws, cap;
    u32 *draw;
    f64 lab[3], w;                 // colour sums (OKLab x area), weight
    f64 area3;
    u32 zh[SK_NZONES];
    const char *mesh, *material;
    u8 flags;
} FlatUse;

typedef struct Uses {
    const SkbModelIn *in;
    u32 n;
    TexUse *u;
    u32 nf;
    FlatUse *f;
    f64 density;                   // label-map texels per unit of surface (the textures'), for the flats' areas
} Uses;

static void uses_free(Uses *mu)
{
    for (u32 i = 0; i < mu->n; i++) free(mu->u[i].draws), free(mu->u[i].uv), free(mu->u[i].zone);
    for (u32 i = 0; i < mu->nf; i++) free(mu->f[i].draw);
    free(mu->u), free(mu->f);
    memset(mu, 0, sizeof *mu);
}

static Vec3 rest_pos(const SkbModelIn *in, const RmVertex *v)
{
    Vec3 p = { v->pos[0], v->pos[1], v->pos[2] };
    if (in->rest && v->bone < in->nrest) p = mat43_apply(&in->rest[v->bone], p);
    return p;
}

static f64 tri_area(Vec3 a, Vec3 b, Vec3 c)
{
    f64 ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z, vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
    f64 cx = uy * vz - uz * vy, cy = uz * vx - ux * vz, cz = ux * vy - uy * vx;
    return 0.5 * sqrt(cx * cx + cy * cy + cz * cz);
}

// The label map's size for a texture (sk_label_texture's: halved until both sides are <= SK_MAP_MAX).
static void map_size(u32 w, u32 h, u32 *mw, u32 *mh)
{
    while (w > SK_MAP_MAX || h > SK_MAP_MAX) w = (w + 1) / 2, h = (h + 1) / 2;
    *mw = w, *mh = h;
}

static void gather(const SkbModelIn *in, Uses *mu)
{
    memset(mu, 0, sizeof *mu);
    mu->in = in;
    const RmModel *rm = in->rm;
    if (!rm || !rm->v || !rm->d) return;
    // the rest bounds (zones by position)
    f32 bmin[3] = { 1e30F, 1e30F, 1e30F }, bmax[3] = { -1e30F, -1e30F, -1e30F };
    if (!in->slot_zone)
        for (u32 di = 0; di < rm->nd; di++) {
            const RmDraw *d = &rm->d[di];
            if (in->draw[di].skip) continue;
            for (u32 i = 0; i < d->count && d->first + i < rm->nv; i++) {
                Vec3 p = rest_pos(in, &rm->v[d->first + i]);
                const f32 q[3] = { p.x, p.y, p.z };
                for (int k = 0; k < 3; k++) bmin[k] = fminf(bmin[k], q[k]), bmax[k] = fmaxf(bmax[k], q[k]);
            }
        }
    f64 tex_texels = 0.0, tex_area = 0.0, all_area = 0.0;
    // the textures some draw has as its albedo (map 0): another layer's use of one adds nothing (its UV space is the
    // albedo's own, labelled from the albedo's draws)
    u8 *alb = calloc(rm->nt ? rm->nt : 1, 1);
    for (u32 di = 0; di < rm->nd; di++)
        if (!in->draw[di].skip && !in->draw[di].flat && rm_draw_map_uv(&rm->d[di], 0) && (u32)rm->d[di].tex[0] < rm->nt) alb[rm->d[di].tex[0]] = 1;
    for (u32 di = 0; di < rm->nd; di++) {
        const RmDraw *d = &rm->d[di];
        const SkbDraw *sd = &in->draw[di];
        if (sd->skip || !d->count || d->first + d->count > rm->nv) continue;
        u32 nt = d->count / 3;
        bool flat = sd->flat != NULL;
        // the colour layers it samples (map 0, and the game's other layers: SkbModelIn.layers)
        u8 slots = 0, mask = in->layers ? in->layers : 1;
        for (int k = 0; k < RM_MAPS && !flat; k++) {
            s32 tk = d->tex[k];
            if (!((mask >> k) & 1) || !rm_draw_map_uv(d, k) || (u32)tk >= rm->nt || !in->texname || !in->texname[tk]) continue;
            if (k && alb[tk]) continue;
            bool dup = false;
            for (int j = 0; j < k; j++) dup |= ((slots >> j) & 1) && d->tex[j] == tk;
            if (!dup) slots |= (u8)(1u << k);
        }
        if (!flat && !slots) continue;
        // zones and areas per triangle
        u8 *tz = malloc(nt ? nt : 1);
        f64 a3 = 0.0;
        for (u32 k = 0; k < nt; k++) {
            const RmVertex *v = &rm->v[d->first + k * 3];
            Vec3 p0 = rest_pos(in, &v[0]), p1 = rest_pos(in, &v[1]), p2 = rest_pos(in, &v[2]);
            a3 += tri_area(p0, p1, p2);
            if (in->slot_zone) {
                u8 z[3];
                for (int j = 0; j < 3; j++) z[j] = v[j].bone < in->nslots ? in->slot_zone[v[j].bone] : (u8)SK_ZONE_NONE;
                tz[k] = z[1] == z[2] ? z[1] : z[0];
            } else {
                tz[k] = skb_zone_at((p0.x + p1.x + p2.x) / 3.0F, (p0.y + p1.y + p2.y) / 3.0F, bmin, bmax);
            }
        }
        all_area += a3;
        if (flat) {
            FlatUse *f = NULL;
            for (u32 k = 0; k < mu->nf; k++)
                if (!strcmp(mu->f[k].name, sd->flat)) f = &mu->f[k];
            if (!f) {
                mu->f = realloc(mu->f, sizeof *mu->f * (mu->nf + 1));
                f = &mu->f[mu->nf++];
                memset(f, 0, sizeof *f);
                f->name = sd->flat, f->mesh = sd->mesh, f->material = sd->material, f->flags = sd->flags;
            }
            if (f->ndraws == f->cap) f->cap = f->cap ? f->cap * 2 : 4, f->draw = realloc(f->draw, sizeof *f->draw * f->cap);
            f->draw[f->ndraws++] = di;
            f32 rgb[3];
            if (rm_draw_color(rm, d, rgb)) {
                u8 c8[3] = { (u8)fminf(255.0F, rgb[0] + 0.5F), (u8)fminf(255.0F, rgb[1] + 0.5F), (u8)fminf(255.0F, rgb[2] + 0.5F) };
                f32 lab[3];
                sk_srgb8_to_oklab(c8, lab);
                f64 w = a3 > 0.0 ? a3 : 1e-6;
                for (int k = 0; k < 3; k++) f->lab[k] += lab[k] * w;
                f->w += w;
            }
            f->area3 += a3;
            for (u32 k = 0; k < nt; k++) f->zh[tz[k]]++;
            free(tz);
            continue;
        }
        tex_area += a3;
        for (int slot = 0; slot < RM_MAPS; slot++) {
            if (!((slots >> slot) & 1)) continue;
            s32 t = d->tex[slot];
            TexUse *u = NULL;
            for (u32 k = 0; k < mu->n; k++)
                if (mu->u[k].tex == t) u = &mu->u[k];
            if (!u) {
                mu->u = realloc(mu->u, sizeof *mu->u * (mu->n + 1));
                u = &mu->u[mu->n++];
                memset(u, 0, sizeof *u);
                u->tex = t, u->name = in->texname[t];
            }
            u->uv = realloc(u->uv, sizeof *u->uv * 6 * (u->ntri + nt));
            u->zone = realloc(u->zone, u->ntri + nt);
            u32 mw, mh;
            map_size(rm->t[t].w, rm->t[t].h, &mw, &mh);
            for (u32 k = 0; k < nt; k++) {
                f32 *q = u->uv + (size_t)(u->ntri + k) * 6;
                for (int j = 0; j < 3; j++) rm_draw_uv_at(d, &rm->v[d->first + k * 3 + (u32)j], slot, &q[j * 2], &q[j * 2 + 1]);
                f64 ua = 0.5 * fabs((f64)(q[2] - q[0]) * (q[5] - q[1]) - (f64)(q[4] - q[0]) * (q[3] - q[1]));
                if (!slot) tex_texels += ua * mw * mh;
            }
            memcpy(u->zone + u->ntri, tz, nt);
            u->draws = realloc(u->draws, sizeof *u->draws * (u->ndraws + 1));
            SkDrawIn *dr = &u->draws[u->ndraws++];
            memset(dr, 0, sizeof *dr);
            dr->mesh = sd->mesh, dr->material = sd->material;
            dr->ntri = nt;
            dr->uv = (const f32 *)(uintptr_t)u->ntri;   // (an offset until the arrays stop growing)
            dr->flags = (u8)(sd->flags | ((d->flags & (RM_ALPHA_TEST | RM_BLEND)) ? SK_DRAW_ALPHA : 0));
            u->ntri += nt;
        }
        free(tz);
    }
    for (u32 k = 0; k < mu->n; k++) {
        TexUse *u = &mu->u[k];
        for (u32 i = 0; i < u->ndraws; i++) {
            u32 at = (u32)(uintptr_t)u->draws[i].uv;
            u->draws[i].uv = u->uv + (size_t)at * 6;
            u->draws[i].zone = u->zone + at;
        }
        sk_cover(u->uv, u->ntri, u->cover);
    }
    free(alb);
    mu->density = tex_area > 0.0 && tex_texels > 0.0 ? tex_texels / tex_area : all_area > 0.0 ? 65536.0 / all_area : 1.0;
}

static SkImage image_of(const RmModel *rm, s32 tex)
{
    SkImage im = { 0, 0, NULL };
    if (tex >= 0 && (u32)tex < rm->nt && rm->t[tex].rgba) im = (SkImage){ rm->t[tex].w, rm->t[tex].h, rm->t[tex].rgba };
    return im;
}

static void flat_lab(const FlatUse *f, f32 lab[3])
{
    for (int k = 0; k < 3; k++) lab[k] = f->w > 0.0 ? (f32)(f->lab[k] / f->w) : (k ? 0.0F : 1.0F);
}

static u8 flat_zone(const FlatUse *f)
{
    u32 bz = 0;
    for (u32 z = 1; z < SK_NZONES; z++)
        if (f->zh[z] > f->zh[bz] || (bz == 0 && f->zh[z])) bz = z;
    return (u8)bz;
}

static u32 flat_area(const Uses *mu, const FlatUse *f)
{
    f64 a = f->area3 * mu->density;
    return a < 1.0 ? 1u : a > 4e9 ? 4000000000u : (u32)(a + 0.5);
}

// --- a fighter's labels ---------------------------------------------------------------------------------------------

typedef struct Group {
    const char *name;
    u32 n;
    struct { u32 cos, use; } mem[SK_MAX_COSTUMES];
} Group;

bool skb_build(const SkbCostume *c, u32 n, const SkTaxonomy *t, const SkOverrides *ov, SkSpecies sp, SmWriter *out)
{
    if (!n || !t) return false;
    if (n > SK_MAX_COSTUMES) n = SK_MAX_COSTUMES;
    Uses *mu = calloc(n, sizeof *mu);
    for (u32 i = 0; i < n; i++) gather(c[i].in, &mu[i]);
    // texture groups: per name, the costumes whose silhouette matches the group's first (official ones make groups,
    // mods join the best; a mod's remodel is left out)
    Group *gr = NULL;
    u32 ng = 0;
    for (u32 ci = 0; ci < n; ci++)
        for (u32 ui = 0; ui < mu[ci].n; ui++) {
            const TexUse *u = &mu[ci].u[ui];
            s32 best = -1;
            f32 bi = SKB_IOU;
            for (u32 k = 0; k < ng; k++) {
                if (strcmp(gr[k].name, u->name) || gr[k].n >= SK_MAX_COSTUMES) continue;
                const TexUse *r = &mu[gr[k].mem[0].cos].u[gr[k].mem[0].use];
                f32 iou = sk_cover_iou(u->cover, r->cover);
                if (iou >= bi) bi = iou, best = (s32)k;
            }
            if (best < 0 && c[ci].mod) continue;
            if (best < 0) {
                gr = realloc(gr, sizeof *gr * (ng + 1));
                best = (s32)ng++;
                memset(&gr[best], 0, sizeof gr[best]);
                gr[best].name = u->name;
            }
            gr[best].mem[gr[best].n].cos = ci, gr[best].mem[gr[best].n].use = ui, gr[best].n++;
        }
    // flat groups: per key
    Group *fg = NULL;
    u32 nfg = 0;
    for (u32 ci = 0; ci < n; ci++)
        for (u32 fi = 0; fi < mu[ci].nf; fi++) {
            const FlatUse *f = &mu[ci].f[fi];
            s32 best = -1;
            for (u32 k = 0; k < nfg && best < 0; k++)
                if (!strcmp(fg[k].name, f->name) && fg[k].n < SK_MAX_COSTUMES) best = (s32)k;
            if (best < 0 && c[ci].mod) continue;
            if (best < 0) {
                fg = realloc(fg, sizeof *fg * (nfg + 1));
                best = (s32)nfg++;
                memset(&fg[best], 0, sizeof fg[best]);
                fg[best].name = f->name;
            }
            // (one entry per costume: a key's draws are one colour source)
            bool have = false;
            for (u32 m = 0; m < fg[best].n; m++) have |= fg[best].mem[m].cos == ci;
            if (!have) fg[best].mem[fg[best].n].cos = ci, fg[best].mem[fg[best].n].use = fi, fg[best].n++;
        }
    SkLabels l;
    sk_labels_init(&l, sp);
    SkTexIn *in = calloc(1, sizeof *in);
    for (u32 k = 0; k < ng; k++) {
        const Uses *rc = &mu[gr[k].mem[0].cos];
        const TexUse *ru = &rc->u[gr[k].mem[0].use];
        memset(in, 0, sizeof *in);
        in->name = gr[k].name;
        in->ndraws = ru->ndraws, in->draws = ru->draws;
        in->ncost = gr[k].n;
        for (u32 i = 0; i < gr[k].n; i++) {
            const Uses *cu = &mu[gr[k].mem[i].cos];
            in->img[i] = image_of(cu->in->rm, cu->u[gr[k].mem[i].use].tex);
            in->costume[i] = c[gr[k].mem[i].cos].costume;
            in->mod[i] = c[gr[k].mem[i].cos].mod;
        }
        sk_label_texture(&l, t, ov, in);
    }
    free(in);
    SkFlatIn *fi = calloc(1, sizeof *fi);
    for (u32 k = 0; k < nfg; k++) {
        const Uses *rc = &mu[fg[k].mem[0].cos];
        const FlatUse *rf = &rc->f[fg[k].mem[0].use];
        memset(fi, 0, sizeof *fi);
        fi->name = fg[k].name;
        fi->mesh = rf->mesh, fi->material = rf->material;
        fi->zone = flat_zone(rf), fi->flags = rf->flags;
        fi->area = flat_area(rc, rf);
        fi->ncost = fg[k].n;
        for (u32 i = 0; i < fg[k].n; i++) {
            const Uses *cu = &mu[fg[k].mem[i].cos];
            flat_lab(&cu->f[fg[k].mem[i].use], fi->lab[i]);
            fi->costume[i] = c[fg[k].mem[i].cos].costume;
            fi->mod[i] = c[fg[k].mem[i].cos].mod;
        }
        sk_label_flat(&l, t, ov, fi);
    }
    free(fi);
    sk_labels_finish(&l);
    sk_labels_write(&l, out);
    sk_labels_free(&l);
    free(gr), free(fg);
    for (u32 i = 0; i < n; i++) uses_free(&mu[i]);
    free(mu);
    return true;
}

u64 skb_source(u32 version, const SkTaxonomy *t, const SkOverrides *ov, SkSpecies sp)
{
    u64 s = sm_cache_mix(version, SK_LABELLER_VERSION);
    s = sm_cache_mix(s, t ? t->hash : 0);
    s = sm_cache_mix(s, ov ? ov->hash : 0);
    return sm_cache_mix(s, (u64)sp.kind << 16 | (u64)sp.skin << 8 | sp.body);
}

SkLabels *skb_fighter(const char *game, const char *fighter, u64 source, u32 version, bool allow, SkbBuildFn build, void *user, bool full,
                      char *err, size_t errlen)
{
    SmCacheKey k = { game, "skins", fighter, source, version };
    u8 *bytes = NULL;
    size_t len = 0;
    bool ok;
    if (allow && build) {
        ok = sm_cache_get_or_build(&k, build, user, &bytes, &len, NULL, err, errlen);
    } else {
        ok = sm_cache_get(&k, &bytes, &len);
        if (!ok) snprintf(err, errlen, "%s: no labels built", fighter);
    }
    if (!ok) return NULL;
    SkLabels *l = malloc(sizeof *l);
    if (!sk_labels_read(l, bytes, len, full)) {
        snprintf(err, errlen, "%s: labels unreadable", fighter);
        free(l);
        l = NULL;
    }
    free(bytes);
    return l;
}

void skb_labels_free(SkLabels *l)
{
    if (!l) return;
    sk_labels_free(l);
    free(l);
}

// --- a costume's skin -------------------------------------------------------------------------------------------------

typedef struct AloneCtx {
    const Uses *mu;
    const u8 *want_t, *want_f;
    const SkTaxonomy *t;
    const SkOverrides *ov;
    SkSpecies sp;
} AloneCtx;

static bool build_alone(void *user, SmWriter *out, char *err, size_t errlen)
{
    AloneCtx *a = user;
    const Uses *mu = a->mu;
    SkLabels l;
    sk_labels_init(&l, a->sp);
    SkTexIn *in = calloc(1, sizeof *in);
    for (u32 i = 0; i < mu->n; i++) {
        if (!a->want_t[i]) continue;
        const TexUse *u = &mu->u[i];
        memset(in, 0, sizeof *in);
        in->name = u->name;
        in->ndraws = u->ndraws, in->draws = u->draws;
        in->ncost = 1;
        in->img[0] = image_of(mu->in->rm, u->tex);
        sk_label_texture(&l, a->t, a->ov, in);
    }
    free(in);
    SkFlatIn *fi = calloc(1, sizeof *fi);
    for (u32 i = 0; i < mu->nf; i++) {
        if (!a->want_f[i]) continue;
        const FlatUse *f = &mu->f[i];
        memset(fi, 0, sizeof *fi);
        fi->name = f->name, fi->mesh = f->mesh, fi->material = f->material;
        fi->zone = flat_zone(f), fi->flags = f->flags, fi->area = flat_area(mu, f);
        fi->ncost = 1;
        flat_lab(f, fi->lab[0]);
        sk_label_flat(&l, a->t, a->ov, fi);
    }
    free(fi);
    sk_labels_finish(&l);
    sk_labels_write(&l, out);
    sk_labels_free(&l);
    (void)err, (void)errlen;
    return true;
}

static u64 alone_hash(const Uses *mu, const u8 *want_t, const u8 *want_f)
{
    u64 h = 0x534B4241ull;
    const RmModel *rm = mu->in->rm;
    for (u32 i = 0; i < mu->n; i++) {
        if (!want_t[i]) continue;
        const RmTexture *t = &rm->t[mu->u[i].tex];
        h = sm_hash64(mu->u[i].cover, sizeof mu->u[i].cover, h);
        h = sm_hash64(t->rgba, (size_t)t->w * t->h * 4, h);
        h = sm_hash64(mu->u[i].name, strlen(mu->u[i].name), h);
    }
    for (u32 i = 0; i < mu->nf; i++) {
        if (!want_f[i]) continue;
        f32 lab[3];
        flat_lab(&mu->f[i], lab);
        h = sm_hash64(mu->f[i].name, strlen(mu->f[i].name), h);
        h = sm_hash64(lab, sizeof lab, h);
    }
    return h;
}

// A map of the fighter's labels copied into the skin (ids shifted by base; past SK_MAX_REGIONS: 0).
static void add_map(SkSkin *s, s32 tex, const SkTexMap *src, u32 base)
{
    s->map = realloc(s->map, sizeof *s->map * (s->nmaps + 1));
    SkSkinMap *m = &s->map[s->nmaps++];
    memset(m, 0, sizeof *m);
    m->tex = tex;
    snprintf(m->map.name, sizeof m->map.name, "%s", src->name);
    m->map.w = src->w, m->map.h = src->h;
    memcpy(m->map.cover, src->cover, sizeof m->map.cover);
    u32 n = (u32)src->w * src->h;
    m->map.ids = malloc(n ? n : 1);
    for (u32 i = 0; i < n; i++) {
        u32 v = src->ids[i] ? src->ids[i] + base : 0;
        m->map.ids[i] = (u8)(v <= SK_MAX_REGIONS ? v : 0);
    }
}

SkSkin *skb_attach(const SkbModelIn *in, const SkLabels *fl, const char *game, const char *item, const SkTaxonomy *t,
                   const SkOverrides *ov, SkSpecies sp, bool build, char *err, size_t errlen)
{
    if (!t || !in->rm || !in->rm->v) {
        snprintf(err, errlen, "no taxonomy, or the model's textures are gone");
        return NULL;
    }
    Uses mu;
    gather(in, &mu);
    if (!mu.n && !mu.nf) {
        uses_free(&mu);
        snprintf(err, errlen, "nothing to label");
        return NULL;
    }
    const RmModel *rm = in->rm;
    SkSkin *s = calloc(1, sizeof *s);
    s->ndraws = rm->nd;
    s->draw_region = calloc(rm->nd ? rm->nd : 1, 1);
    if (fl) {
        s->lab = *fl;
        s->lab.tex = NULL, s->lab.ntex = 0, s->lab.acc = NULL, s->lab.pend = NULL, s->lab.npend = s->lab.cappend = 0;
    } else {
        s->lab.species = sp;
    }
    u8 *want_t = calloc(mu.n ? mu.n : 1, 1), *want_f = calloc(mu.nf ? mu.nf : 1, 1);
    u32 nwant = 0;
    for (u32 i = 0; i < mu.n; i++) {
        s32 best = -1;
        f32 bi = SKB_IOU;
        for (u32 k = 0; fl && k < fl->ntex; k++) {
            if (strcmp(fl->tex[k].name, mu.u[i].name) || !fl->tex[k].ids) continue;
            f32 iou = sk_cover_iou(mu.u[i].cover, fl->tex[k].cover);
            if (iou >= bi) bi = iou, best = (s32)k;
        }
        if (best >= 0) add_map(s, mu.u[i].tex, &fl->tex[best], 0), s->matched++;
        else want_t[i] = 1, nwant++;
    }
    for (u32 i = 0; i < mu.nf; i++) {
        s32 best = -1;
        for (u32 k = 0; fl && k < fl->ntex && best < 0; k++)
            if (fl->tex[k].ids && fl->tex[k].w == 1 && fl->tex[k].h == 1 && !strcmp(fl->tex[k].name, mu.f[i].name)) best = (s32)k;
        if (best >= 0) {
            for (u32 d = 0; d < mu.f[i].ndraws; d++) s->draw_region[mu.f[i].draw[d]] = fl->tex[best].ids[0];
            s->matched++;
        } else {
            want_f[i] = 1, nwant++;
        }
    }
    if (nwant) {   // labelled alone, cached by this model's own content
        AloneCtx ac = { &mu, want_t, want_f, t, ov, s->lab.species };
        u64 src = sm_cache_mix(sm_cache_mix(sm_cache_mix(alone_hash(&mu, want_t, want_f), t->hash), ov ? ov->hash : 0), SK_LABELLER_VERSION);
        SmCacheKey k = { game, "skins-alone", item, src, 1 };
        u8 *bytes = NULL;
        size_t len = 0;
        char e2[256];
        bool ok = build ? sm_cache_get_or_build(&k, build_alone, &ac, &bytes, &len, NULL, e2, sizeof e2) : sm_cache_get(&k, &bytes, &len);
        SkLabels al;
        if (ok && sk_labels_read(&al, bytes, len, false)) {
            u32 base = s->lab.nreg;
            for (u32 r = 1; r <= al.nreg && base + r <= SK_MAX_REGIONS; r++) s->lab.reg[base + r] = al.reg[r];
            s->lab.nreg = base + al.nreg <= SK_MAX_REGIONS ? base + al.nreg : SK_MAX_REGIONS;
            for (u32 i = 0; i < mu.n; i++) {
                if (!want_t[i]) continue;
                for (u32 k2 = 0; k2 < al.ntex; k2++)
                    if (!strcmp(al.tex[k2].name, mu.u[i].name) && al.tex[k2].ids) {
                        add_map(s, mu.u[i].tex, &al.tex[k2], base);
                        s->alone++;
                        break;
                    }
            }
            for (u32 i = 0; i < mu.nf; i++) {
                if (!want_f[i]) continue;
                for (u32 k2 = 0; k2 < al.ntex; k2++)
                    if (!strcmp(al.tex[k2].name, mu.f[i].name) && al.tex[k2].ids && al.tex[k2].ids[0]) {
                        u32 v = al.tex[k2].ids[0] + base;
                        for (u32 d = 0; d < mu.f[i].ndraws; d++) s->draw_region[mu.f[i].draw[d]] = (u8)(v <= SK_MAX_REGIONS ? v : 0);
                        s->alone++;
                        break;
                    }
            }
            sk_labels_free(&al);
        }
        free(bytes);
    }
    s->unlabelled = mu.n + mu.nf - s->matched - s->alone;
    // this costume's colour per region: its textures' texels, its flats' colours (by area)
    f64 (*sum)[4] = calloc(SK_MAX_REGIONS + 1, sizeof *sum);
    for (u32 i = 0; i < s->nmaps; i++) {
        SkImage im = image_of(rm, s->map[i].tex);
        sk_region_means(&s->map[i].map, &im, 2, sum, s->count);
    }
    for (u32 i = 0; i < mu.nf; i++) {
        u8 r = mu.f[i].ndraws ? s->draw_region[mu.f[i].draw[0]] : 0;
        if (!r) continue;
        f32 lab[3];
        flat_lab(&mu.f[i], lab);
        f64 w = mu.f[i].area3 > 0.0 ? mu.f[i].area3 * mu.density : 1.0;
        for (int k = 0; k < 3; k++) sum[r][k] += lab[k] * w;
        sum[r][3] += w;
        s->count[r]++;
    }
    for (u32 r = 1; r <= SK_MAX_REGIONS; r++)
        if (s->count[r] && sum[r][3] > 0.0)
            for (int k = 0; k < 3; k++) s->mean[r][k] = (f32)(sum[r][k] / sum[r][3]);
    free(sum);
    free(want_t), free(want_f);
    bool any = s->nmaps > 0;
    for (u32 d = 0; d < s->ndraws && !any; d++) any = s->draw_region[d] != 0;
    uses_free(&mu);
    if (!any) {
        skb_skin_free(s);
        if (err && errlen && !err[0]) snprintf(err, errlen, "nothing labelled");
        return NULL;
    }
    return s;
}

void skb_skin_free(SkSkin *s)
{
    if (!s) return;
    for (u32 i = 0; i < s->nmaps; i++) free(s->map[i].map.ids);
    free(s->map);
    free(s->draw_region);
    free(s);
}

// --- tools ------------------------------------------------------------------------------------------------------------

u32 skb_write_overlays(const SkLabels *l, const RmModel *rm, const char *const *texname, const char *dir)
{
    const SkTaxonomy *t = sk_taxonomy();
    rm_mkdirs(dir);
    u32 written = 0;
    for (u32 i = 0; i < l->ntex; i++) {
        const SkTexMap *mp = &l->tex[i];
        if (mp->name[0] == '@' || !mp->ids) continue;
        const RmTexture *tx = NULL;
        for (u32 k = 0; rm && texname && k < rm->nt; k++)
            if (texname[k] && !strcmp(texname[k], mp->name)) tx = &rm->t[k];
        u32 n = (u32)mp->w * mp->h;
        u8 *ov = malloc((size_t)n * 8), *isl = malloc((size_t)n * 4);   // ov: the texture, then the labels beside it
        for (u32 y = 0; y < mp->h; y++)
            for (u32 x = 0; x < mp->w; x++) {
                u32 p = y * mp->w + x, q = y * mp->w * 2 + x;
                u8 base[3] = { 32, 32, 32 };
                if (tx && tx->rgba) {
                    u32 sx = (u32)(((u64)x * 2 + 1) * tx->w / (2u * mp->w)), sy = (u32)(((u64)y * 2 + 1) * tx->h / (2u * mp->h));
                    memcpy(base, tx->rgba + ((size_t)sy * tx->w + sx) * 4, 3);
                }
                u8 lc[3] = { 0, 0, 0 };
                u8 r = mp->ids[p];
                if (r) sk_label_rgb(t, l->reg[r].label, lc);
                u32 lum = ((u32)base[0] * 3 + (u32)base[1] * 6 + base[2]) / 10;
                for (int k = 0; k < 3; k++) ov[q * 4 + k] = base[k], ov[(q + mp->w) * 4 + k] = r ? (u8)((lc[k] * 3 + lum) / 4) : (u8)(lum / 4);
                ov[q * 4 + 3] = ov[(q + mp->w) * 4 + 3] = 255;
                u32 is = mp->island ? mp->island[p] : 0, c = mp->cluster ? mp->cluster[p] : 0;
                u32 hh = is ? (is * 2654435761u) ^ (c * 40503u) : 0;
                isl[p * 4 + 0] = is ? (u8)(64 + (hh & 127)) : 0, isl[p * 4 + 1] = is ? (u8)(64 + ((hh >> 8) & 127)) : 0;
                isl[p * 4 + 2] = is ? (u8)(64 + ((hh >> 16) & 127)) : 0, isl[p * 4 + 3] = 255;
            }
        char path[1024];
        snprintf(path, sizeof path, "%s/%s_labels.png", dir, mp->name);
        rm_write_png(path, ov, mp->w * 2u, mp->h);
        if (mp->island) {
            snprintf(path, sizeof path, "%s/%s_islands.png", dir, mp->name);
            rm_write_png(path, isl, mp->w, mp->h);
        }
        free(ov), free(isl);
        written++;
    }
    return written;
}

static void print_profile(const char *what, const SkProfile *p)
{
    if (!p->n) {
        printf(" %s -", what);
        return;
    }
    printf(" %s %u/%u", what, p->changed, p->n);
    if (p->changed) printf(" hue %+d..%+d dE %.2f max %.2f exotic %u", p->hmin * 2, p->hmax * 2, p->de_med / 256.0, p->de_max / 256.0, p->exotic);
}

void skb_report(const SkLabels *l, const char *fighter, bool regions, f64 ms, f64 *area_by_label)
{
    const SkTaxonomy *t = sk_taxonomy();
    u64 total = 0;
    for (u32 lb = 1; lb < SK_MAX_LABELS; lb++) total += l->lp[lb].area;
    u32 nflat = 0;
    for (u32 i = 0; i < l->ntex; i++) nflat += l->tex[i].name[0] == '@';
    printf("%s: %s%s%s%s, %u official + %u mod costumes, %u textures, %u flat sources, %u regions (%.0f ms)\n", fighter,
           kSkSpeciesNames[l->species.kind], l->species.skin && l->species.kind >= SK_CREATURE ? " +skin" : "", l->species.body ? " " : "",
           l->species.body ? sk_label_name(t, l->species.body) : "", l->ncost, l->nmod, l->ntex - nflat, nflat, l->nreg, ms);
    for (u32 i = 0; i < l->ntex; i++) {
        const SkTexMap *m = &l->tex[i];
        u32 rlo = 999, rhi = 0;
        for (u32 r = 1; r <= l->nreg; r++)
            if (l->reg[r].tex == i) rlo = r < rlo ? r : rlo, rhi = r;
        if (m->name[0] == '@') printf("  flat    %-34s -> region %u %s\n", m->name, m->ids ? m->ids[0] : 0, m->ids && m->ids[0] ? sk_label_name(t, l->reg[m->ids[0]].label) : "-");
        else printf("  texture %-34s %4ux%-4u %4u islands  regions %u..%u\n", m->name, m->w, m->h, m->nislands, rlo == 999 ? 0 : rlo, rhi);
    }
    printf("  label               area   official: changed/n, hue range, median and max dE, exotic | mods | most different\n");
    for (u32 lb = 1; lb < SK_MAX_LABELS; lb++) {
        const SkLabelProfile *p = &l->lp[lb];
        if (!p->area) continue;
        u32 nr = 0;
        for (u32 r = 1; r <= l->nreg; r++) nr += l->reg[r].label == lb;
        printf("  %-18s %5.1f%% %2u reg", sk_label_name(t, (u8)lb), total ? 100.0 * (f64)p->area / (f64)total : 0.0, nr);
        print_profile("off", &p->off);
        printf(" |");
        print_profile("mod", &p->mod);
        printf(" |");
        for (int s = 0; s < 3; s++)
            if (p->top[s] >= 0) printf(" c%02d %.2f", p->top[s], p->top_de[s] / 256.0);
        printf("\n");
        if (area_by_label && total) area_by_label[lb] += (f64)p->area / (f64)total;
    }
    if (regions) {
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
}
