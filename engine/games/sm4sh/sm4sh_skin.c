// sm4sh_skin.c — see sm4sh_skin.h. Render-side, never sim code.
#include "sm4sh_skin.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_game.h"
#include "sm_cache.h"
#include "sm_hit.h"

// --- a model as the labeller sees it ---------------------------------------------------------------------------------

typedef struct BoneCtx { const Sm4shFighterModel *m; } BoneCtx;
static const char *bone_name(void *u, u32 j) { return ((BoneCtx *)u)->m->bone_name[j]; }
static s32 bone_parent(void *u, u32 j) { return ((BoneCtx *)u)->m->parent[j]; }

// The model with every vertex's palette slot made global (a draw's vertices name its palette group's local slots).
typedef struct GlobalRm { RmModel rm; } GlobalRm;

void sm4sh_skin_in(const Sm4shFighterModel *m, Sm4shSkinIn *o)
{
    memset(o, 0, sizeof *o);
    const RmModel *rm = &m->rm;
    o->texname = calloc(rm->nt ? rm->nt : 1, sizeof *o->texname);
    o->names = calloc(rm->nt ? rm->nt : 1, sizeof *o->names);
    for (u32 t = 0; t < rm->nt; t++) {
        u32 h = t < m->ntexhash ? m->tex_hash[t] : 0;
        if (!h) continue;
        snprintf(o->names[t], sizeof o->names[t], "nut_%08x", h & ~0xFF00u);
        o->texname[t] = o->names[t];
    }
    o->draw = calloc(rm->nd ? rm->nd : 1, sizeof *o->draw);
    for (u32 d = 0; d < rm->nd; d++) o->draw[d].skip = true;
    // the global copy: each draw's vertices through its group's slot table
    RmModel *g = calloc(1, sizeof *g);
    *g = *rm;
    g->v = malloc(sizeof *g->v * (rm->nv ? rm->nv : 1));
    memcpy(g->v, rm->v, sizeof *g->v * rm->nv);
    for (u32 i = 0; i < m->nmeshes; i++) {
        const Sm4shModelMesh *me = &m->mesh[i];
        for (u32 gi = me->first_group; gi < me->first_group + me->ngroups && gi < m->ngroups; gi++) {
            const Sm4shPaletteGroup *pg = &m->group[gi];
            if (pg->part >= rm->np) continue;
            const RmPart *pt = &rm->p[pg->part];
            for (u32 k = 0; k < pt->ndraws && pt->first_draw + k < rm->nd; k++) {
                u32 di = pt->first_draw + k;
                const RmDraw *d = &rm->d[di];
                SkbDraw *sd = &o->draw[di];
                sd->skip = false;
                sd->mesh = me->name;
                // the materials don't say which is skin (no scattering setting in the fighters' materials): colour and
                // the costumes' variance decide (skinlabel.h SK_DRAW_ANON); a soft-lit one is skin
                sd->flags = SK_DRAW_ANON | (m->draw_flags && (m->draw_flags[di] & SM4SH_DRAW_SOFT) ? SK_DRAW_SSS : 0);
                for (u32 v = d->first; v < d->first + d->count && v < rm->nv; v++) {
                    u16 b = g->v[v].bone;
                    g->v[v].bone = b < pg->n ? m->group_slot[pg->first + b] : 0;
                }
            }
        }
    }
    BoneCtx bc = { m };
    o->zone = skb_slot_zones(&m->skin, m->nbones, bone_name, bone_parent, &bc);
    o->rest = malloc(sizeof *o->rest * (m->skin.nslots ? m->skin.nslots : 1));
    sm4sh_model_palette(m, m->bind, o->rest);
    o->in.rm = g;
    o->in.texname = o->texname;
    o->in.draw = o->draw;
    o->in.slot_zone = o->zone, o->in.nslots = m->skin.nslots;
    o->in.rest = o->rest, o->in.nrest = m->skin.nslots;
    o->in.layers = 3;   // map 0 and the second diffuse layer
}

void sm4sh_skin_in_free(Sm4shSkinIn *s)
{
    if (s->in.rm) free(((RmModel *)s->in.rm)->v), free((void *)s->in.rm);
    free(s->draw), free(s->texname), free(s->names), free(s->zone), free(s->rest);
    memset(s, 0, sizeof *s);
}

// --- the fighter's labels --------------------------------------------------------------------------------------------

static u64 skin_source(const char *name, const SkTaxonomy *t, const SkOverrides *ov, SkSpecies sp)
{
    (void)name;
    return sm_cache_mix(skb_source(SM4SH_SKIN_VERSION, t, ov, sp), sm4sh_source());
}

static SkSpecies species_for(const char *name, const SkOverrides *ov) { return ov->has_species ? ov->species : sk_species("sm4sh", name); }

typedef struct BuildCtx { const char *name; const SkTaxonomy *t; const SkOverrides *ov; SkSpecies sp; } BuildCtx;

static bool build_fighter(void *user, SmWriter *out, char *err, size_t errlen)
{
    BuildCtx *bc = user;
    Sm4shFs *fs = sm4sh_loader_fs();
    if (!fs) {
        snprintf(err, errlen, "Smash 4 isn't open");
        return false;
    }
    Sm4shFighterModel *ms = calloc(SK_MAX_COSTUMES, sizeof *ms);
    Sm4shSkinIn *si = calloc(SK_MAX_COSTUMES, sizeof *si);
    SkbCostume *cs = calloc(SK_MAX_COSTUMES, sizeof *cs);
    u32 nc = 0;
    s32 ncos = sm4sh_costume_count(fs, bc->name);
    for (s32 k = 0; k < ncos && nc < SK_MAX_COSTUMES; k++) {
        char e[256];
        if (!sm4sh_fighter_model_import(fs, bc->name, k, &ms[nc], e, sizeof e)) continue;
        sm4sh_skin_in(&ms[nc], &si[nc]);
        cs[nc].in = &si[nc].in, cs[nc].costume = (s16)k, cs[nc].mod = 0;
        nc++;
    }
    if (!nc) {
        free(ms), free(si), free(cs);
        snprintf(err, errlen, "%s: no costume imports", bc->name);
        return false;
    }
    bool ok = skb_build(cs, nc, bc->t, bc->ov, bc->sp, out);
    for (u32 i = 0; i < nc; i++) sm4sh_skin_in_free(&si[i]), sm4sh_fighter_model_free(&ms[i]);
    free(ms), free(si), free(cs);
    if (!ok) snprintf(err, errlen, "%s: labelling failed", bc->name);
    return ok;
}

SkLabels *sm4sh_skin_fighter(const char *name, bool build, bool full, char *err, size_t errlen)
{
    const SkTaxonomy *t = sk_taxonomy();
    if (!t) {
        snprintf(err, errlen, "no taxonomy (data/skins/labels.toml)");
        return NULL;
    }
    SkOverrides *ov = malloc(sizeof *ov);
    sk_overrides_load(ov, t, "sm4sh", name);
    BuildCtx bc = { name, t, ov, species_for(name, ov) };
    SkLabels *l = skb_fighter("sm4sh", name, skin_source(name, t, ov, bc.sp), SM4SH_SKIN_VERSION, build, build_fighter, &bc, full, err, errlen);
    free(ov);
    return l;
}

SkSkin *sm4sh_skin_attach(const Sm4shFighterModel *m, const char *name, u64 pack, s32 slot, bool build, char *err, size_t errlen)
{
    const SkTaxonomy *t = sk_taxonomy();
    if (!t || !m->rm.v) {
        snprintf(err, errlen, "no taxonomy, or the model's textures are gone");
        return NULL;
    }
    SkOverrides *ov = malloc(sizeof *ov);
    sk_overrides_load(ov, t, "sm4sh", name);
    SkLabels *fl = sm4sh_skin_fighter(name, build, false, err, errlen);
    Sm4shSkinIn si;
    sm4sh_skin_in(m, &si);
    char item[160];
    snprintf(item, sizeof item, "%s@%016llx/c%02d", name, (unsigned long long)pack, (int)slot);
    SkSkin *s = skb_attach(&si.in, fl, "sm4sh", item, t, ov, fl ? fl->species : species_for(name, ov), build, err, errlen);
    sm4sh_skin_in_free(&si);
    skb_labels_free(fl);
    free(ov);
    return s;
}
