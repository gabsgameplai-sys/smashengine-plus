// brawl_skin.c — see brawl_skin.h. Render-side, never sim code.
#include "brawl_skin.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_disc.h"
#include "brawl_fighters.h"
#include "brawl_game.h"
#include "sm_cache.h"
#include "sm_hit.h"

// --- a model as the labeller sees it ---------------------------------------------------------------------------------

typedef struct BoneCtx { const BrawlMdl *md; } BoneCtx;
static const char *bone_name(void *u, u32 j) { return ((BoneCtx *)u)->md->bone[j].name; }
// Whether `s` contains `sub`, ignoring ASCII case (strcasestr isn't in Windows' C library).
static bool has_ci(const char *s, const char *sub)
{
    for (; *s; s++) {
        size_t k = 0;
        while (sub[k] && s[k] && (s[k] | 0x20) == (sub[k] | 0x20)) k++;
        if (!sub[k]) return true;
    }
    return false;
}

static s32 bone_parent(void *u, u32 j) { return ((BoneCtx *)u)->md->bone[j].parent; }

void brawl_skin_in(const BrawlFighterModel *m, BrawlSkinIn *o)
{
    memset(o, 0, sizeof *o);
    const RmModel *rm = &m->rm;
    const BrawlMdl *md = &m->mdl;
    o->texname = calloc(rm->nt ? rm->nt : 1, sizeof *o->texname);
    for (u32 t = 0; t < rm->nt; t++) o->texname[t] = t < md->ntexname && md->texname[t][0] ? md->texname[t] : NULL;
    o->draw = calloc(rm->nd ? rm->nd : 1, sizeof *o->draw);
    o->flat = calloc(rm->nd ? rm->nd : 1, sizeof *o->flat);
    for (u32 d = 0; d < rm->nd; d++) o->draw[d].skip = true;
    for (u32 i = 0; i < md->ndraws; i++) {
        const BrawlMdlDraw *dc = &md->draw[i];
        if (dc->part < 0 || (u32)dc->part >= rm->np) continue;
        const RmPart *pt = &rm->p[dc->part];
        for (u32 k = 0; k < pt->ndraws && pt->first_draw + k < rm->nd; k++) {
            u32 di = pt->first_draw + k;
            const RmDraw *d = &rm->d[di];
            SkbDraw *sd = &o->draw[di];
            // the fake shadow ("kage") isn't the fighter
            if (has_ci(dc->mat_name, "kage") || has_ci(dc->mat_name, "shadow")) continue;
            sd->skip = false;
            sd->material = dc->mat_name[0] ? dc->mat_name : NULL;
            // the materials are named after their textures ("FitMarioBodyA"): nothing says where the skin is, so
            // colour and the costumes' variance decide (skinlabel.h SK_DRAW_ANON)
            sd->flags = SK_DRAW_ANON;
            // no albedo of its own but a colour constant or vertex colours: a flat source, by material
            if (!rm_draw_albedo_uv(d) && rm_color_source(d) != RM_CSRC_NONE) {
                snprintf(o->flat[di], sizeof o->flat[di], "@%s", dc->mat_name[0] ? dc->mat_name : "draw");
                sd->flat = o->flat[di];
            }
        }
    }
    BoneCtx bc = { md };
    o->zone = skb_slot_zones(&md->skin, md->nbones, bone_name, bone_parent, &bc);
    // the rest palette (the flats' areas)
    RmMtx34 *world = malloc(sizeof *world * (md->nbones ? md->nbones : 1));
    brawl_mdl_rest_world(md, world);
    o->rest = malloc(sizeof *o->rest * (md->skin.nslots ? md->skin.nslots : 1));
    brawl_mdl_palette(md, world, o->rest);
    free(world);
    o->in.rm = rm;
    o->in.texname = o->texname;
    o->in.draw = o->draw;
    o->in.slot_zone = o->zone, o->in.nslots = md->skin.nslots;
    o->in.rest = o->rest, o->in.nrest = md->skin.nslots;
}

void brawl_skin_in_free(BrawlSkinIn *s)
{
    free(s->draw), free(s->texname), free(s->flat), free(s->zone), free(s->rest);
    memset(s, 0, sizeof *s);
}

// --- the fighter's labels --------------------------------------------------------------------------------------------

static u64 skin_source(const SkTaxonomy *t, const SkOverrides *ov, SkSpecies sp)
{
    u64 s = sm_cache_mix(skb_source(BRAWL_SKIN_VERSION, t, ov, sp), brawl_source());
    return s;
}

static SkSpecies species_for(const char *name, const SkOverrides *ov) { return ov->has_species ? ov->species : sk_species("brawl", name); }

typedef struct BuildCtx { const char *name; const SkTaxonomy *t; const SkOverrides *ov; SkSpecies sp; } BuildCtx;

static bool build_fighter(void *user, SmWriter *out, char *err, size_t errlen)
{
    BuildCtx *bc = user;
    const BrawlFighterFiles *ff = brawl_fighter_by_name(bc->name);
    if (!ff || !brawl_fs()) {
        snprintf(err, errlen, "%s: not a Brawl fighter, or Brawl isn't open", bc->name);
        return false;
    }
    BrawlFighterModel *ms = calloc(SK_MAX_COSTUMES, sizeof *ms);
    BrawlSkinIn *si = calloc(SK_MAX_COSTUMES, sizeof *si);
    SkbCostume *cs = calloc(SK_MAX_COSTUMES, sizeof *cs);
    u32 nc = 0;
    s32 ncos = brawl_costume_count(ff->kind);
    for (s32 k = 0; k < ncos && nc < SK_MAX_COSTUMES; k++) {
        char e[256];
        if (!brawl_fighter_model_load(&ms[nc], ff->kind, k, e, sizeof e)) continue;
        brawl_skin_in(&ms[nc], &si[nc]);
        cs[nc].in = &si[nc].in, cs[nc].costume = (s16)brawl_costume_file(ff->kind, k);
        nc++;
    }
    if (!nc) {
        free(ms), free(si), free(cs);
        snprintf(err, errlen, "%s: no costume loads", bc->name);
        return false;
    }
    bool ok = skb_build(cs, nc, bc->t, bc->ov, bc->sp, out);
    for (u32 i = 0; i < nc; i++) brawl_skin_in_free(&si[i]), brawl_fighter_model_free(&ms[i]);
    free(ms), free(si), free(cs);
    if (!ok) snprintf(err, errlen, "%s: labelling failed", bc->name);
    return ok;
}

SkLabels *brawl_skin_fighter(const char *name, bool build, bool full, char *err, size_t errlen)
{
    const SkTaxonomy *t = sk_taxonomy();
    if (!t) {
        snprintf(err, errlen, "no taxonomy (data/skins/labels.toml)");
        return NULL;
    }
    SkOverrides *ov = malloc(sizeof *ov);
    sk_overrides_load(ov, t, "brawl", name);
    BuildCtx bc = { name, t, ov, species_for(name, ov) };
    SkLabels *l = skb_fighter("brawl", name, skin_source(t, ov, bc.sp), BRAWL_SKIN_VERSION, build, build_fighter, &bc, full, err, errlen);
    free(ov);
    return l;
}

SkSkin *brawl_skin_attach(const BrawlFighterModel *m, const char *name, s32 slot, bool build, char *err, size_t errlen)
{
    const SkTaxonomy *t = sk_taxonomy();
    if (!t || !m->rm.v) {
        snprintf(err, errlen, "no taxonomy, or the model's textures are gone");
        return NULL;
    }
    const char *who = name && *name ? name : "costume";
    SkOverrides *ov = malloc(sizeof *ov);
    sk_overrides_load(ov, t, "brawl", who);
    SkLabels *fl = name && brawl_fighter_by_name(name) ? brawl_skin_fighter(name, build, false, err, errlen) : NULL;
    BrawlSkinIn si;
    brawl_skin_in(m, &si);
    char item[160];
    snprintf(item, sizeof item, "%s/%02d", who, (int)slot);
    SkSkin *s = skb_attach(&si.in, fl, "brawl", item, t, ov, fl ? fl->species : species_for(who, ov), build, err, errlen);
    brawl_skin_in_free(&si);
    skb_labels_free(fl);
    free(ov);
    return s;
}
