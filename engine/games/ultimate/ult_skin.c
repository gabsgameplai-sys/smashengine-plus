// ult_skin.c — see ult_skin.h. Render-side, never sim code.
#include "ult_skin.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_cache.h"
#include "ult_fighter.h"
#include "ult_fs.h"
#include "ult_game.h"

// --- a model's albedo textures as the labeller sees them --------------------------------------------------

typedef struct TexUse {
    s32 tex;                       // RmModel texture
    s32 prm;                       // its PRM (the first draw's that has one), -1 none
    s32 emi;                       // its emissive map (Texture5, the albedo's UVs; the first draw's), -1 none
    u32 ndraws;
    SkDrawIn *draws;
    f32 *uv;                       // every draw's triangles
    u8 *zone;
    u32 ntri;
    u64 cover[SK_COVER];
} TexUse;

typedef struct ModelUses {
    const UltModel *m;
    u32 n;
    TexUse *u;
} ModelUses;

static void uses_free(ModelUses *mu)
{
    for (u32 i = 0; i < mu->n; i++) free(mu->u[i].draws), free(mu->u[i].uv), free(mu->u[i].zone);
    free(mu->u);
    memset(mu, 0, sizeof *mu);
}

// Each palette slot's body zone: its heaviest joint's name.
static u8 *slot_zones(const UltModel *m)
{
    u8 *z = calloc(m->skin.nslots ? m->skin.nslots : 1, 1);
    u8 *jz = malloc(m->nbones ? m->nbones : 1);
    for (u32 b = 0; b < m->nbones; b++) {
        // a bone without a zone word takes its nearest ancestor's ("S_Hair1" has one; "J_Swing3" its parent's)
        u8 zz = sk_zone_of_bone(m->bone[b].name);
        s32 p = m->bone[b].parent;
        while (zz == SK_ZONE_NONE && p >= 0 && (u32)p < b) zz = jz[p], p = -1;
        jz[b] = zz;
    }
    for (u32 s = 0; s < m->skin.nslots; s++) {
        const RmSkinSlot *sl = &m->skin.slot[s];
        f32 bw = -1.0F;
        u32 bj = 0;
        for (u32 k = 0; k < sl->n; k++)
            if (m->skin.infl[sl->first + k].weight > bw) bw = m->skin.infl[sl->first + k].weight, bj = m->skin.infl[sl->first + k].joint;
        z[s] = bj < m->nbones ? jz[bj] : SK_ZONE_NONE;
    }
    free(jz);
    return z;
}

static void gather(const UltModel *m, ModelUses *mu)
{
    memset(mu, 0, sizeof *mu);
    mu->m = m;
    const RmModel *rm = &m->rm;
    if (!rm->v || !rm->t) return;
    u8 *sz = slot_zones(m);
    // the textures some draw has as its albedo (map 0): the other colour layers (map 1, Texture1: an eye's iris over its
    // white; maps 2 and 3, the emission layers Texture5 and Texture14: an eye's highlight) are labelled in their own UV
    // space only where they are no albedo, so the albedos' islands stay as they were
    u8 *alb = calloc(rm->nt ? rm->nt : 1, 1);
    for (u32 k = 0; k < rm->nd; k++)
        if (rm->d[k].tex[0] >= 0 && (u32)rm->d[k].tex[0] < rm->nt) alb[rm->d[k].tex[0]] = 1;
    for (int slot = 0; slot < RM_MAPS; slot++)
    for (u32 i = 0; i < m->nmesh; i++) {
        const UltModelMesh *me = &m->mesh[i];
        if (me->part < 0 || (u32)me->part >= rm->np) continue;
        const RmPart *pt = &rm->p[me->part];
        for (u32 di = 0; di < pt->ndraws; di++) {
            const RmDraw *d = &rm->d[pt->first_draw + di];
            s32 t = d->tex[slot];
            if (t < 0 || (u32)t >= rm->nt || !d->count || (u32)t >= m->ntexname) continue;
            if (slot && (alb[t] || t == d->tex[0])) continue;
            TexUse *u = NULL;
            for (u32 k = 0; k < mu->n; k++)
                if (mu->u[k].tex == t) u = &mu->u[k];
            if (!u) {
                mu->u = realloc(mu->u, sizeof *mu->u * (mu->n + 1));
                u = &mu->u[mu->n++];
                memset(u, 0, sizeof *u);
                u->tex = t, u->prm = u->emi = -1;
            }
            u32 nt = d->count / 3;
            u->uv = realloc(u->uv, sizeof *u->uv * 6 * (u->ntri + nt));
            u->zone = realloc(u->zone, u->ntri + nt);
            const f32 *tm = d->texmtx[slot];
            bool set1 = d->texgen[slot] == RM_TG_UV1;
            for (u32 k = 0; k < nt * 3; k++) {
                const RmVertex *v = &rm->v[d->first + k];
                f32 su = set1 ? v->uv1[0] : v->uv0[0], sv = set1 ? v->uv1[1] : v->uv0[1];
                u->uv[(size_t)u->ntri * 6 + k * 2] = tm[0] * su + tm[1] * sv + tm[2];
                u->uv[(size_t)u->ntri * 6 + k * 2 + 1] = tm[3] * su + tm[4] * sv + tm[5];
            }
            for (u32 k = 0; k < nt; k++) {
                u8 z[3];
                for (int j = 0; j < 3; j++) {
                    u16 b = rm->v[d->first + k * 3 + j].bone;
                    z[j] = b < m->skin.nslots ? sz[b] : SK_ZONE_NONE;
                }
                u->zone[u->ntri + k] = z[1] == z[2] ? z[1] : z[0];
            }
            if (!slot && u->prm < 0 && d->prm_tex >= 0) u->prm = d->prm_tex;
            if (!slot && u->emi < 0 && d->tex[2] >= 0 && d->texgen[2] == d->texgen[0]) u->emi = d->tex[2];
            u->draws = realloc(u->draws, sizeof *u->draws * (u->ndraws + 1));
            SkDrawIn *dr = &u->draws[u->ndraws++];
            memset(dr, 0, sizeof *dr);
            dr->mesh = me->name, dr->material = me->mat;
            dr->ntri = nt;
            // (uv and zone point into u's arrays once they stop growing: set below)
            dr->uv = (const f32 *)(uintptr_t)u->ntri;
            dr->flags = (d->sss[3] > 0.0F ? SK_DRAW_SSS : 0) | (d->tex[2] >= 0 || d->tex[3] >= 0 ? SK_DRAW_EMISSIVE : 0) |
                        (d->flags & (RM_ALPHA_TEST | RM_BLEND) ? SK_DRAW_ALPHA : 0) | (slot >= 2 ? SK_DRAW_GLOW : 0);
            u->ntri += nt;
        }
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
    free(sz);
    free(alb);
}

static SkImage image_of(const UltModel *m, s32 tex)
{
    SkImage im = { 0, 0, NULL };
    if (tex >= 0 && (u32)tex < m->rm.nt && m->rm.t[tex].rgba) im = (SkImage){ m->rm.t[tex].w, m->rm.t[tex].h, m->rm.t[tex].rgba };
    return im;
}

static const char *tex_name(const ModelUses *mu, const TexUse *u) { return mu->m->texname[u->tex]; }

// --- the cache key ------------------------------------------------------------------------------------------

static u64 skin_source(const char *fighter, const SkTaxonomy *t, const SkOverrides *ov, SkSpecies sp)
{
    // the game's side: the official costumes' material files (small; they name every texture), so a tool opened on
    // the extraction cache alone and the app opened on data.arc agree (ult_source() differs between them)
    u64 s = sm_cache_mix(ULT_SKIN_VERSION, SK_LABELLER_VERSION);
    const UltGame *g = ult_loader();
    for (s32 c = 0; g && c < ULT_COSTUMES; c++) {
        char p[160];
        snprintf(p, sizeof p, "fighter/%s/model/body/c%02d/model.numatb", fighter, (int)c);
        u32 n = 0;
        u8 *d = ult_fs_read(g->fs, p, &n);
        s = sm_cache_mix(s, d ? sm_hash64(d, n, 0x4E554D41ull) : 0);
        free(d);
    }
    s = sm_cache_mix(s, t->hash);
    s = sm_cache_mix(s, ov->hash);
    s = sm_cache_mix(s, (u64)sp.kind << 16 | (u64)sp.skin << 8 | sp.body);
    return s;
}

static SkSpecies species_for(const char *fighter, const SkOverrides *ov) { return ov->has_species ? ov->species : sk_species("ultimate", fighter); }

// --- building a fighter's labels ----------------------------------------------------------------------------

typedef struct Costume {
    UltModel m;
    s16 costume;
    ModelUses mu;
} Costume;

typedef struct Group {
    const char *name;
    u32 n;
    struct { u32 cos, use; } mem[SK_MAX_COSTUMES];
} Group;

typedef struct BuildCtx { const char *fighter; const SkTaxonomy *t; const SkOverrides *ov; SkSpecies sp; } BuildCtx;

static bool build_fighter(void *user, SmWriter *out, char *err, size_t errlen)
{
    BuildCtx *bc = user;
    const UltGame *g = ult_loader();
    if (!g) {
        snprintf(err, errlen, "Ultimate isn't open");
        return false;
    }
    Costume *cs = calloc(SK_MAX_COSTUMES, sizeof *cs);
    u32 nc = 0;
    // the official costumes
    for (s32 c = 0; c < ULT_COSTUMES; c++) {
        char dir[160], e[256];
        snprintf(dir, sizeof dir, "fighter/%s/model/body/c%02d", bc->fighter, (int)c);
        if (!ult_model_import(g->fs, dir, NULL, &cs[nc].m, e, sizeof e)) continue;
        cs[nc].costume = (s16)c;
        gather(&cs[nc].m, &cs[nc].mu);
        nc++;
    }
    if (!nc) {
        free(cs);
        snprintf(err, errlen, "%s: no costume imports", bc->fighter);
        return false;
    }
    // layout groups: per texture name, the costumes whose silhouette matches the group's first 
    Group *gr = NULL;
    u32 ng = 0;
    for (u32 c = 0; c < nc; c++)
        for (u32 ui = 0; ui < cs[c].mu.n; ui++) {
            const TexUse *u = &cs[c].mu.u[ui];
            const char *name = tex_name(&cs[c].mu, u);
            s32 best = -1;
            f32 bi = ULT_SKIN_IOU;
            for (u32 k = 0; k < ng; k++) {
                if (strcmp(gr[k].name, name) || gr[k].n >= SK_MAX_COSTUMES) continue;
                const TexUse *r = &cs[gr[k].mem[0].cos].mu.u[gr[k].mem[0].use];
                f32 iou = sk_cover_iou(u->cover, r->cover);
                if (iou >= bi) bi = iou, best = (s32)k;
            }
            if (best < 0) {
                gr = realloc(gr, sizeof *gr * (ng + 1));
                best = (s32)ng++;
                memset(&gr[best], 0, sizeof gr[best]);
                gr[best].name = name;
            }
            gr[best].mem[gr[best].n].cos = c, gr[best].mem[gr[best].n].use = ui, gr[best].n++;
        }
    SkLabels l;
    sk_labels_init(&l, bc->sp);
    SkTexIn *in = calloc(1, sizeof *in);
    for (u32 k = 0; k < ng; k++) {
        const Costume *rc = &cs[gr[k].mem[0].cos];
        const TexUse *ru = &rc->mu.u[gr[k].mem[0].use];
        memset(in, 0, sizeof *in);
        in->name = gr[k].name;
        in->ndraws = ru->ndraws;
        in->draws = ru->draws;
        in->ncost = gr[k].n;
        for (u32 i = 0; i < gr[k].n; i++) {
            const Costume *c = &cs[gr[k].mem[i].cos];
            in->img[i] = image_of(&c->m, c->mu.u[gr[k].mem[i].use].tex);
            in->costume[i] = c->costume;
        }
        in->prm = image_of(&rc->m, ru->prm);
        in->emi = image_of(&rc->m, ru->emi);
        sk_label_texture(&l, bc->t, bc->ov, in);
    }
    free(in);
    sk_labels_finish(&l);
    sk_labels_write(&l, out);
    sk_labels_free(&l);
    free(gr);
    for (u32 c = 0; c < nc; c++) uses_free(&cs[c].mu), ult_model_free(&cs[c].m);
    free(cs);
    return true;
}

void ult_skin_labels_free(SkLabels *l)
{
    if (!l) return;
    sk_labels_free(l);
    free(l);
}

SkLabels *ult_skin_fighter(const char *fighter, bool build, bool full, char *err, size_t errlen)
{
    const SkTaxonomy *t = sk_taxonomy();
    if (!t) {
        snprintf(err, errlen, "no taxonomy (data/skins/labels.toml)");
        return NULL;
    }
    SkOverrides *ov = malloc(sizeof *ov);
    sk_overrides_load(ov, t, "ultimate", fighter);
    BuildCtx bc = { fighter, t, ov, species_for(fighter, ov) };
    SmCacheKey k = { "ultimate", "skins", fighter, skin_source(fighter, t, ov, bc.sp), ULT_SKIN_VERSION };
    u8 *bytes = NULL;
    size_t len = 0;
    bool ok;
    if (build) {
        ok = sm_cache_get_or_build(&k, build_fighter, &bc, &bytes, &len, NULL, err, errlen);
    } else {
        ok = sm_cache_get(&k, &bytes, &len);
        if (!ok) snprintf(err, errlen, "%s: no labels built", fighter);
    }
    free(ov);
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

// --- a model's skin -----------------------------------------------------------------------------------------

typedef struct AloneCtx { const UltModel *m; const ModelUses *mu; const u8 *want; const SkTaxonomy *t; const SkOverrides *ov; SkSpecies sp; s32 slot; } AloneCtx;

// The textures no group of the fighter's labels covers, labelled from this model alone.
static bool build_alone(void *user, SmWriter *out, char *err, size_t errlen)
{
    AloneCtx *a = user;
    SkLabels l;
    sk_labels_init(&l, a->sp);
    SkTexIn *in = calloc(1, sizeof *in);
    for (u32 i = 0; i < a->mu->n; i++) {
        if (!a->want[i]) continue;
        const TexUse *u = &a->mu->u[i];
        memset(in, 0, sizeof *in);
        in->name = tex_name(a->mu, u);
        in->ndraws = u->ndraws, in->draws = u->draws;
        in->ncost = 1;
        in->img[0] = image_of(a->m, u->tex);
        in->costume[0] = (s16)a->slot;
        in->prm = image_of(a->m, u->prm);
        in->emi = image_of(a->m, u->emi);
        sk_label_texture(&l, a->t, a->ov, in);
    }
    free(in);
    sk_labels_finish(&l);
    sk_labels_write(&l, out);
    sk_labels_free(&l);
    (void)err, (void)errlen;
    return true;
}

static u64 uses_hash(const ModelUses *mu, const u8 *want)
{
    u64 h = 0x554C5453ull;
    for (u32 i = 0; i < mu->n; i++) {
        if (!want[i]) continue;
        const RmTexture *t = &mu->m->rm.t[mu->u[i].tex];
        h = sm_hash64(mu->u[i].cover, sizeof mu->u[i].cover, h);
        h = sm_hash64(t->rgba, (size_t)t->w * t->h * 4, h);   // the texture's content
        h = sm_hash64(tex_name(mu, &mu->u[i]), strlen(tex_name(mu, &mu->u[i])), h);
    }
    return h;
}

// Move a texture's map into the skin, its ids shifted by `base` (ids past SK_MAX_REGIONS become 0).
static void take_map(UltSkin *s, s32 tex, SkTexMap *src, u32 base)
{
    s->map = realloc(s->map, sizeof *s->map * (s->nmaps + 1));
    UltSkinMap *m = &s->map[s->nmaps++];
    memset(m, 0, sizeof *m);
    m->tex = tex;
    m->map = *src;
    free(m->map.island), free(m->map.cluster);
    m->map.island = NULL, m->map.cluster = NULL;
    src->ids = NULL, src->island = NULL, src->cluster = NULL;
    if (base) {
        u32 n = (u32)m->map.w * m->map.h;
        for (u32 i = 0; i < n; i++) {
            u32 v = m->map.ids[i] ? m->map.ids[i] + base : 0;
            m->map.ids[i] = (u8)(v <= SK_MAX_REGIONS ? v : 0);
        }
    }
}

UltSkin *ult_skin_attach(const UltModel *m, const char *fighter, s32 slot, u64 pack, bool build, char *err, size_t errlen)
{
    const SkTaxonomy *t = sk_taxonomy();
    if (!t || !m->rm.t) {
        snprintf(err, errlen, "no taxonomy, or the model's textures are gone");
        return NULL;
    }
    ModelUses mu;
    gather(m, &mu);
    if (!mu.n) {
        uses_free(&mu);
        snprintf(err, errlen, "no albedo textures");
        return NULL;
    }
    UltSkin *s = calloc(1, sizeof *s);
    SkLabels *fl = ult_skin_fighter(fighter, build, false, err, errlen);
    u8 *want = calloc(mu.n, 1);
    u32 nwant = 0;
    if (fl) {
        s->lab = *fl;
        s->lab.tex = NULL, s->lab.ntex = 0, s->lab.acc = NULL;
    } else {
        SkOverrides ov;
        sk_overrides_load(&ov, t, "ultimate", fighter);
        s->lab.species = species_for(fighter, &ov);
    }
    for (u32 i = 0; i < mu.n; i++) {
        s32 best = -1;
        f32 bi = ULT_SKIN_IOU;
        for (u32 k = 0; fl && k < fl->ntex; k++) {
            if (strcmp(fl->tex[k].name, tex_name(&mu, &mu.u[i])) || !fl->tex[k].ids) continue;
            f32 iou = sk_cover_iou(mu.u[i].cover, fl->tex[k].cover);
            if (iou >= bi) bi = iou, best = (s32)k;
        }
        if (best >= 0) {
            take_map(s, mu.u[i].tex, &fl->tex[best], 0);
            s->matched++;
        } else {
            want[i] = 1, nwant++;
        }
    }
    if (nwant) {   // labelled alone, cached by this model's textures
        SkOverrides *ov = malloc(sizeof *ov);
        sk_overrides_load(ov, t, "ultimate", fighter);
        AloneCtx ac = { m, &mu, want, t, ov, s->lab.species, slot };
        char item[160];
        snprintf(item, sizeof item, "%s@%016llx/c%02d", fighter, (unsigned long long)pack, (int)slot);
        u64 src = sm_cache_mix(sm_cache_mix(sm_cache_mix(uses_hash(&mu, want), t->hash), ov->hash), SK_LABELLER_VERSION);
        SmCacheKey k = { "ultimate", "skins-alone", item, sm_cache_mix(src, ULT_SKIN_VERSION), ULT_SKIN_VERSION };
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
                if (!want[i]) continue;
                for (u32 k2 = 0; k2 < al.ntex; k2++)
                    if (!strcmp(al.tex[k2].name, tex_name(&mu, &mu.u[i])) && al.tex[k2].ids) {
                        take_map(s, mu.u[i].tex, &al.tex[k2], base);
                        s->alone++;
                        break;
                    }
            }
            sk_labels_free(&al);
        }
        free(bytes);
        free(ov);
    }
    s->unlabelled = mu.n - s->matched - s->alone;
    // this costume's colour per region
    f64 (*sum)[4] = calloc(SK_MAX_REGIONS + 1, sizeof *sum);
    for (u32 i = 0; i < s->nmaps; i++) {
        SkImage im = image_of(m, s->map[i].tex);
        sk_region_means(&s->map[i].map, &im, 2, sum, s->count);
    }
    for (u32 r = 1; r <= SK_MAX_REGIONS; r++)
        if (s->count[r])
            for (int k = 0; k < 3; k++) s->mean[r][k] = (f32)(sum[r][k] / sum[r][3]);
    free(sum);
    free(want);
    if (fl) ult_skin_labels_free(fl);
    uses_free(&mu);
    if (!s->nmaps) {
        ult_skin_free(s);
        if (err && errlen && !err[0]) snprintf(err, errlen, "no texture labelled");
        return NULL;
    }
    return s;
}

void ult_skin_free(UltSkin *s)
{
    if (!s) return;
    for (u32 i = 0; i < s->nmaps; i++) free(s->map[i].map.ids);
    free(s->map);
    free(s);
}
