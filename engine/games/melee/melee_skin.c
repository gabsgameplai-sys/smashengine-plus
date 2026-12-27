// melee_skin.c — see melee_skin.h. Render-side, never sim code.
#include "melee_skin.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_fighters.h"
#include "melee_game.h"
#include "sm_cache.h"
#include "sm_hit.h"

#define NFIGHTERS ((s32)(sizeof kMeleeFighters / sizeof kMeleeFighters[0]))

const char *melee_skin_name(s32 kind) { return kind >= 0 && kind < NFIGHTERS ? kMeleeFighters[kind].name : NULL; }

static void mark_part(const MeleeFighterModel *m, MeleeSkinIn *o, s32 part, const char *texkey, const char *flatkey, bool skip)
{
    const RmModel *rm = &m->rm;
    if (part < 0 || (u32)part >= rm->np) return;
    const RmPart *pt = &rm->p[part];
    for (u32 k = 0; k < pt->ndraws && pt->first_draw + k < rm->nd; k++) {
        u32 di = pt->first_draw + k;
        const RmDraw *d = &rm->d[di];
        SkbDraw *sd = &o->draw[di];
        sd->skip = skip;
        if (skip) continue;
        sd->flags = SK_DRAW_ANON;
        // the textures' positional names (the first draw of one names it)
        for (int s = 0; s < RM_MAPS; s++) {
            s32 t = d->tex[s];
            if (t >= 0 && (u32)t < rm->nt && !o->texname[t]) {
                if (s) snprintf(o->names[t], sizeof o->names[t], "%sm%d", texkey, s);
                else snprintf(o->names[t], sizeof o->names[t], "%s", texkey);
                o->texname[t] = o->names[t];
            }
        }
        if (!rm_draw_albedo_uv(d) && rm_color_source(d) != RM_CSRC_NONE) {
            snprintf(o->flat[di], sizeof o->flat[di], "@%s", flatkey);
            sd->flat = o->flat[di];
        }
    }
}

void melee_skin_in(const MeleeFighterModel *m, MeleeSkinIn *o)
{
    memset(o, 0, sizeof *o);
    const RmModel *rm = &m->rm;
    o->texname = calloc(rm->nt ? rm->nt : 1, sizeof *o->texname);
    o->names = calloc(rm->nt ? rm->nt : 1, sizeof *o->names);
    o->draw = calloc(rm->nd ? rm->nd : 1, sizeof *o->draw);
    o->flat = calloc(rm->nd ? rm->nd : 1, sizeof *o->flat);
    for (u32 d = 0; d < rm->nd; d++) o->draw[d].skip = true;
    for (u32 i = 0; i < m->hsd.ndobj; i++) {
        char key[12];
        snprintf(key, sizeof key, "d%03u", i);
        mark_part(m, o, m->dobj_part[i], key, key, m->dobj_hidden && m->dobj_hidden[i]);
    }
    for (u32 k = 0; k < m->ntexobj && k < MELEE_COSTUME_TOBJS; k++)
        for (u32 f = 0; f < MELEE_TEX_FRAMES; f++) {
            if (m->tex_part[k][f] < 0) continue;
            char key[12], fk[12];
            snprintf(key, sizeof key, "e%uf%u", k, f);
            snprintf(fk, sizeof fk, "d%03d", (int)m->tex_dobj[k]);
            mark_part(m, o, m->tex_part[k][f], key, fk, false);
        }
    // the rest pose (zones by position, the flats' areas)
    u32 nw = m->hsd.tree.n > m->skel.njoints ? m->hsd.tree.n : m->skel.njoints;
    RmMtx34 *world = calloc(nw ? nw : 1, sizeof *world);
    melee_demo_pose(m, -1, 0.0F, (Vec3){ 0, 0, 0 }, 0.0F, 1.0F, world);
    o->rest = malloc(sizeof *o->rest * (m->hsd.skin.nslots ? m->hsd.skin.nslots : 1));
    melee_model_palette(m, world, o->rest);
    free(world);
    o->in.rm = rm;
    o->in.texname = o->texname;
    o->in.draw = o->draw;
    o->in.rest = o->rest, o->in.nrest = m->hsd.skin.nslots;
}

void melee_skin_in_free(MeleeSkinIn *s)
{
    free(s->draw), free(s->texname), free(s->names), free(s->flat), free(s->rest);
    memset(s, 0, sizeof *s);
}

static SkSpecies species_for(const char *name, const SkOverrides *ov) { return ov->has_species ? ov->species : sk_species("melee", name); }

typedef struct BuildCtx { s32 kind; const char *name; const SkTaxonomy *t; const SkOverrides *ov; SkSpecies sp; } BuildCtx;

static bool build_fighter(void *user, SmWriter *out, char *err, size_t errlen)
{
    BuildCtx *bc = user;
    if (!melee_is_open()) {
        snprintf(err, errlen, "Melee isn't open");
        return false;
    }
    s32 ncos = melee_costume_count(bc->kind);
    if (ncos > SK_MAX_COSTUMES) ncos = SK_MAX_COSTUMES;
    MeleeFighterModel *ms = calloc((size_t)(ncos ? ncos : 1), sizeof *ms);
    MeleeSkinIn *si = calloc((size_t)(ncos ? ncos : 1), sizeof *si);
    SkbCostume *cs = calloc((size_t)(ncos ? ncos : 1), sizeof *cs);
    u32 nc = 0;
    for (s32 k = 0; k < ncos; k++) {
        char e[256];
        if (!melee_fighter_model_load(&ms[nc], bc->kind, k, e, sizeof e)) continue;
        melee_skin_in(&ms[nc], &si[nc]);
        cs[nc].in = &si[nc].in, cs[nc].costume = (s16)k, cs[nc].mod = 0;
        nc++;
    }
    bool ok = nc && skb_build(cs, nc, bc->t, bc->ov, bc->sp, out);
    for (u32 i = 0; i < nc; i++) melee_skin_in_free(&si[i]), melee_fighter_model_free(&ms[i]);
    free(ms), free(si), free(cs);
    if (!ok) snprintf(err, errlen, "%s: no costume loads", bc->name);
    return ok;
}

SkLabels *melee_skin_fighter(s32 kind, bool build, bool full, char *err, size_t errlen)
{
    const SkTaxonomy *t = sk_taxonomy();
    const char *name = melee_skin_name(kind);
    if (!t || !name) {
        snprintf(err, errlen, "no taxonomy, or not a Melee fighter");
        return NULL;
    }
    SkOverrides *ov = malloc(sizeof *ov);
    sk_overrides_load(ov, t, "melee", name);
    BuildCtx bc = { kind, name, t, ov, species_for(name, ov) };
    u64 src = sm_cache_mix(skb_source(MELEE_SKIN_VERSION, t, ov, bc.sp), melee_source());
    SkLabels *l = skb_fighter("melee", name, src, MELEE_SKIN_VERSION, build, build_fighter, &bc, full, err, errlen);
    free(ov);
    return l;
}

SkSkin *melee_skin_attach(const MeleeFighterModel *m, s32 kind, u64 pack, s32 costume, bool build, char *err, size_t errlen)
{
    const SkTaxonomy *t = sk_taxonomy();
    if (!t || !m->rm.v) {
        snprintf(err, errlen, "no taxonomy, or the model's textures are gone");
        return NULL;
    }
    const char *name = melee_skin_name(kind);
    const char *who = name ? name : "pack";
    SkOverrides *ov = malloc(sizeof *ov);
    sk_overrides_load(ov, t, "melee", who);
    SkLabels *fl = name && costume < melee_costume_count(kind) && !pack ? melee_skin_fighter(kind, build, false, err, errlen) : NULL;
    MeleeSkinIn si;
    melee_skin_in(m, &si);
    char item[160];
    snprintf(item, sizeof item, "%s@%016llx/%02d", who, (unsigned long long)pack, (int)costume);
    SkSkin *s = skb_attach(&si.in, fl, "melee", item, t, ov, fl ? fl->species : species_for(who, ov), build, err, errlen);
    melee_skin_in_free(&si);
    skb_labels_free(fl);
    free(ov);
    return s;
}
