// ssb64_skin.c — see ssb64_skin.h. Render-side, never sim code.
#include "ssb64_skin.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_cache.h"
#include "sm_hit.h"
#include "ssb64_rom.h"

// The fighter kinds' names (nFTKind order: gen/ssb64_tables.h kSSB64Chars).
static const char *const kNames[] = { "mario", "fox", "donkey", "samus", "luigi", "link", "yoshi", "captain", "kirby", "pikachu", "purin", "ness" };

const char *ssb64_skin_name(s32 kind) { return kind >= 0 && kind < (s32)(sizeof kNames / sizeof kNames[0]) ? kNames[kind] : NULL; }

#define PALETTE 80   // joints and RM_PARENT_SLOT(joint)

void ssb64_skin_in(const SSB64FighterModel *m, SSB64SkinIn *o)
{
    memset(o, 0, sizeof *o);
    const RmModel *rm = &m->rm;
    o->texname = calloc(rm->nt ? rm->nt : 1, sizeof *o->texname);
    o->names = calloc(rm->nt ? rm->nt : 1, sizeof *o->names);
    o->draw = calloc(rm->nd ? rm->nd : 1, sizeof *o->draw);
    o->flat = calloc(rm->nd ? rm->nd : 1, sizeof *o->flat);
    for (u32 d = 0; d < rm->nd; d++) o->draw[d].skip = true;
    for (int j = 0; j < SSB64_JOINTS; j++)
        for (int mp = 0; mp < SSB64_MODELPART_IDS; mp++)
            for (int ti = 0; ti < SSB64_TEXPART_IDS; ti++) {
                s32 part = m->part[j][mp][ti];
                if (part < 0 || (u32)part >= rm->np) continue;
                char key[16];
                snprintf(key, sizeof key, "j%02d%s%.0d%s%.0d", j, mp ? "m" : "", mp, ti ? "t" : "", ti);
                const RmPart *pt = &rm->p[part];
                u32 ntex = 0;
                for (u32 k = 0; k < pt->ndraws && pt->first_draw + k < rm->nd; k++) {
                    u32 di = pt->first_draw + k;
                    const RmDraw *d = &rm->d[di];
                    SkbDraw *sd = &o->draw[di];
                    if (!sd->skip) continue;   // (a part shared by two variants: its first key)
                    bool tex = rm_draw_albedo_uv(d) && (u32)d->tex[0] < rm->nt;
                    s32 src = rm_color_source(d);
                    // a textured draw tinted by a coloured constant is the constant's (SSB64: TEXEL0 x PRIM); else the texture's
                    if (tex && src != RM_CSRC_NONE && src != RM_CSRC_VTX) {
                        f32 c[3];
                        rm_draw_color(rm, d, c);
                        if (c[0] > 250.0F && c[1] > 250.0F && c[2] > 250.0F) src = RM_CSRC_NONE;   // white: no tint
                    }
                    if (tex && (src == RM_CSRC_NONE || src == RM_CSRC_VTX)) {
                        // the part's n-th texture: "<key>", "<key>x1", ...
                        if (!o->texname[d->tex[0]]) {
                            if (ntex) snprintf(o->names[d->tex[0]], sizeof o->names[0], "%sx%u", key, ntex);
                            else snprintf(o->names[d->tex[0]], sizeof o->names[0], "%s", key);
                            o->texname[d->tex[0]] = o->names[d->tex[0]];
                            ntex++;
                        }
                    } else if (src != RM_CSRC_NONE) {
                        snprintf(o->flat[di], sizeof o->flat[0], "@%sd%u", key, k);
                        sd->flat = o->flat[di];
                    } else {
                        continue;   // lit white: nothing to recolour
                    }
                    sd->skip = false;
                    sd->flags = SK_DRAW_ANON;
                }
            }
    // the rest pose's palette (the demo wait at frame 0)
    Mat43 world[SSB64_JOINTS];
    SSB64Tree tree;
    ssb64_demo_pose(m, SSB64_DEMO_WAIT, 0.0F, (Vec3){ 0, 0, 0 }, (Vec3){ 0, 0, 0 }, 1.0F, world, &tree);
    o->rest = calloc(PALETTE, sizeof *o->rest);
    for (int i = 0; i < PALETTE; i++) o->rest[i].m[0][0] = o->rest[i].m[1][1] = o->rest[i].m[2][2] = 1.0F;
    for (int j = 0; j < SSB64_JOINTS; j++) {
        if (!tree.present[j]) continue;
        o->rest[j] = world[j];
        if (tree.parent[j] >= 0) o->rest[RM_PARENT_SLOT(j)] = world[(int)tree.parent[j]];
    }
    o->in.rm = rm;
    o->in.texname = o->texname;
    o->in.draw = o->draw;
    o->in.rest = o->rest, o->in.nrest = PALETTE;
}

void ssb64_skin_in_free(SSB64SkinIn *s)
{
    free(s->draw), free(s->texname), free(s->names), free(s->flat), free(s->rest);
    memset(s, 0, sizeof *s);
}

static SkSpecies species_for(const char *name, const SkOverrides *ov) { return ov->has_species ? ov->species : sk_species("ssb64", name); }

typedef struct BuildCtx { s32 kind; const char *name; const SkTaxonomy *t; const SkOverrides *ov; SkSpecies sp; } BuildCtx;

static bool build_fighter(void *user, SmWriter *out, char *err, size_t errlen)
{
    BuildCtx *bc = user;
    SSB64FighterModel *ms = calloc(SSB64_SKIN_COSTUMES, sizeof *ms);
    SSB64SkinIn *si = calloc(SSB64_SKIN_COSTUMES, sizeof *si);
    SkbCostume cs[SSB64_SKIN_COSTUMES];
    u32 nc = 0;
    for (s32 k = 0; k < SSB64_SKIN_COSTUMES; k++) {
        char e[256];
        if (!ssb64_fighter_model_load(&ms[nc], bc->kind, k, e, sizeof e)) continue;
        ssb64_skin_in(&ms[nc], &si[nc]);
        cs[nc].in = &si[nc].in, cs[nc].costume = (s16)k, cs[nc].mod = 0;
        nc++;
    }
    bool ok = nc && skb_build(cs, nc, bc->t, bc->ov, bc->sp, out);
    for (u32 i = 0; i < nc; i++) ssb64_skin_in_free(&si[i]), ssb64_fighter_model_free(&ms[i]);
    free(ms), free(si);
    if (!ok) snprintf(err, errlen, "%s: no costume loads", bc->name);
    return ok;
}

SkLabels *ssb64_skin_fighter(s32 kind, bool build, bool full, char *err, size_t errlen)
{
    const SkTaxonomy *t = sk_taxonomy();
    const char *name = ssb64_skin_name(kind);
    if (!t || !name) {
        snprintf(err, errlen, "no taxonomy, or not an SSB64 fighter");
        return NULL;
    }
    SkOverrides *ov = malloc(sizeof *ov);
    sk_overrides_load(ov, t, "ssb64", name);
    BuildCtx bc = { kind, name, t, ov, species_for(name, ov) };
    u64 src = sm_cache_mix(skb_source(SSB64_SKIN_VERSION, t, ov, bc.sp), ssb64_rom_source());
    SkLabels *l = skb_fighter("ssb64", name, src, SSB64_SKIN_VERSION, build, build_fighter, &bc, full, err, errlen);
    free(ov);
    return l;
}

SkSkin *ssb64_skin_attach(const SSB64FighterModel *m, s32 kind, u64 pack, s32 costume, bool build, char *err, size_t errlen)
{
    const SkTaxonomy *t = sk_taxonomy();
    if (!t || !m->rm.v) {
        snprintf(err, errlen, "no taxonomy, or the model is gone");
        return NULL;
    }
    const char *name = ssb64_skin_name(kind);
    const char *who = name ? name : "pack";
    SkOverrides *ov = malloc(sizeof *ov);
    sk_overrides_load(ov, t, "ssb64", who);
    SkLabels *fl = name && !pack ? ssb64_skin_fighter(kind, build, false, err, errlen) : NULL;
    SSB64SkinIn si;
    ssb64_skin_in(m, &si);
    char item[160];
    snprintf(item, sizeof item, "%s@%016llx/%02d", who, (unsigned long long)pack, (int)costume);
    SkSkin *s = skb_attach(&si.in, fl, "ssb64", item, t, ov, fl ? fl->species : species_for(who, ov), build, err, errlen);
    ssb64_skin_in_free(&si);
    skb_labels_free(fl);
    free(ov);
    return s;
}
