// studio_ult.c — the skin studio's Ultimate backend (studio.h): its fighters and costumes (the game's eight), a costume loaded with its CPU model kept, its labels in full
// (ult_skin_fighter) and its recolour (ult_skin_attach), the motions and poses. Presentation tooling only.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "manifest.h"
#include "models.h"
#include "studio.h"
#include "ult_fighter.h"
#include "ult_fighters.h"
#include "ult_fs.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_model.h"
#include "ult_skin.h"

typedef struct UltStudio {
    UltFighterModel fm;
    const RmMtx34 *world;          // the last pose's joint world matrices (the skeleton hooks)
    u32 nworld;
    UltSkin *skin;
    const char **dmesh, **dmat;
    const char **tnames;           // [rm.nt] pointers into texname
    s32 *skin_tex;                 // the skin's maps as the studio reads them
    SkTexMap *skin_map;
} UltStudio;

static bool available(void) { return ult_loader() != NULL; }

static s32 fighters(char (*names)[32], s32 max)
{
    s32 n = 0;
    for (s32 k = 0; k < ULT_NKINDS && n < max; k++) {
        const char *f = kUltKindNames[k];
        // the Ice Climbers' second, the Mii enemies and Giga Bowser have no costumes of their own to paint
        if (!strcmp(f, "nana") || !strncmp(f, "miienemy", 8)) continue;
        snprintf(names[n++], 32, "%s", f);
    }
    return n;
}

static const char *display(const Manifest *mf, const char *fighter, char *buf, size_t n)
{
    s32 i = mf ? manifest_find_kind(mf, MGAME_ULTIMATE, fighter) : -1;
    snprintf(buf, n, "%s", i >= 0 && mf->f[i].name[0] ? mf->f[i].name : fighter);
    return buf;
}

static s32 costumes(const char *fighter, StudioCostume *out, s32 max)
{
    s32 n = 0;
    const s32 nc = ult_mii_costume_count(fighter) ? ult_mii_costume_count(fighter) : ULT_COSTUMES;   // (the Miis' DLC costumes after the plain eight)
    for (s32 c = 0; c < nc && n < max; c++) {
        StudioCostume *s = &out[n++];
        snprintf(s->label, sizeof s->label, "c%02d", (int)c);
        s->slot = c;
    }
    return n;
}

static void fill(StudioModel *out, UltStudio *u)
{
    const UltModel *m = &u->fm.m;
    out->rm = &m->rm;
    out->texname = u->tnames;
    out->draw_mesh = u->dmesh, out->draw_mat = u->dmat;
    out->skin_lab = u->skin ? &u->skin->lab : NULL;
    out->nskin = 0;
    out->skin_tex = NULL, out->skin_map = NULL;
    if (u->skin) {
        free(u->skin_tex), free(u->skin_map);
        u->skin_tex = malloc(sizeof *u->skin_tex * (u->skin->nmaps ? u->skin->nmaps : 1));
        u->skin_map = malloc(sizeof *u->skin_map * (u->skin->nmaps ? u->skin->nmaps : 1));
        for (u32 i = 0; i < u->skin->nmaps; i++) u->skin_tex[i] = u->skin->map[i].tex, u->skin_map[i] = u->skin->map[i].map;
        out->nskin = u->skin->nmaps, out->skin_tex = u->skin_tex, out->skin_map = u->skin_map;
        out->skin_mean = (const f32(*)[3])u->skin->mean, out->skin_count = u->skin->count;
    }
}

static bool load(const char *fighter, const StudioCostume *c, StudioModel *out, char *err, size_t errlen)
{
    memset(out, 0, sizeof *out);
    const UltGame *g = ult_loader();
    if (!g) {
        snprintf(err, errlen, "Ultimate isn't open");
        return false;
    }
    UltStudio *u = calloc(1, sizeof *u);
    if (!ult_fighter_model_load(&u->fm, fighter, c->slot, err, errlen)) {
        free(u);
        return false;
    }
    if (u->fm.wait_motion >= 0) ult_fighter_motion_warm(&u->fm, u->fm.wait_motion);
    // the draws' and the textures' names
    const UltModel *m = &u->fm.m;
    u->tnames = calloc(m->rm.nt ? m->rm.nt : 1, sizeof *u->tnames);
    for (u32 t = 0; t < m->rm.nt; t++) u->tnames[t] = t < m->ntexname ? m->texname[t] : NULL;
    u->dmesh = calloc(m->rm.nd ? m->rm.nd : 1, sizeof *u->dmesh);
    u->dmat = calloc(m->rm.nd ? m->rm.nd : 1, sizeof *u->dmat);
    for (u32 i = 0; i < m->nmesh; i++) {
        const UltModelMesh *me = &m->mesh[i];
        if (me->part < 0 || (u32)me->part >= m->rm.np) continue;
        const RmPart *pt = &m->rm.p[me->part];
        for (u32 d = 0; d < pt->ndraws && pt->first_draw + d < m->rm.nd; d++) u->dmesh[pt->first_draw + d] = me->name, u->dmat[pt->first_draw + d] = me->mat;
    }
    char e2[256] = "";
    out->labels = ult_skin_fighter(fighter, true, true, e2, sizeof e2);
    if (!out->labels) fprintf(stderr, "studio: %s: no labels (%s)\n", fighter, e2);
    u->skin = ult_skin_attach(m, fighter, c->slot, 0, true, e2, sizeof e2);
    snprintf(out->fighter, sizeof out->fighter, "%s", fighter);
    out->costume = *c;
    out->game = u;
    ult_fighter_model_bounds(&u->fm, &out->bmin, &out->bmax);
    out->nmotions = (s32)u->fm.nmotions;
    out->wait_motion = u->fm.wait_motion;
    fill(out, u);
    return true;
}

static void unload(StudioModel *sm)
{
    UltStudio *u = sm->game;
    if (u) {
        ult_skin_free(u->skin);
        ult_fighter_model_free(&u->fm);
        free(u->dmesh), free(u->dmat), free(u->tnames), free(u->skin_tex), free(u->skin_map);
        free(u);
    }
    ult_skin_labels_free(sm->labels);
    memset(sm, 0, sizeof *sm);
}

static const char *motion_name(StudioModel *sm, s32 motion, char *buf, size_t n)
{
    UltStudio *u = sm->game;
    u64 h = ult_fighter_model_motion_kind(&u->fm, motion);
    const UltGame *g = ult_loader();
    const char *s = g && g->labels ? ult_label(g->labels, h) : NULL;
    if (s) snprintf(buf, n, "%s", s);
    else snprintf(buf, n, "0x%010llx", (unsigned long long)h);
    return buf;
}

static bool motion_ready(StudioModel *sm, s32 motion) { return ult_fighter_motion_ready(&((UltStudio *)sm->game)->fm, motion); }
static void motion_warm(StudioModel *sm, s32 motion) { ult_fighter_motion_warm(&((UltStudio *)sm->game)->fm, motion); }
static f32 motion_length(StudioModel *sm, s32 motion) { return ult_fighter_motion_length(&((UltStudio *)sm->game)->fm, motion); }

static bool pose(StudioModel *sm, s32 motion, f32 frame, Mat43 *pal, u32 maxpal, u32 *npal, u32 *parts, u32 *nparts)
{
    UltStudio *u = sm->game;
    UltModel *m = &u->fm.m;
    if (m->skin.nslots > maxpal || !m->nbones) return false;
    static RmMtx34 *world;
    static u32 cap;
    if (cap < m->nbones) cap = m->nbones, world = realloc(world, sizeof *world * cap);
    if (motion == STUDIO_MOTION_REST) ult_fighter_rest_pose(&u->fm, 0.0F, world);
    else ult_fighter_demo_pose(&u->fm, motion, frame, 0.0F, world);
    ult_model_palette(m, world, pal);
    u->world = world, u->nworld = m->nbones;
    *npal = m->skin.nslots;
    *nparts = ult_fighter_model_parts(&u->fm, motion, frame, 0.0F, parts);
    return true;
}

static bool draw_cached(struct Models *mc, const char *fighter, s32 costume, f32 t, f32 rot_y, s32 px, s32 py, s32 pw, s32 ph)
{
    return models_draw_ult_fighter_rect(mc, fighter, costume, "wait", t, rot_y, 1.0F, px, py, pw, ph);
}

static void forget_cached(struct Models *mc, const char *fighter) { models_ult_forget(mc, fighter); }

static s32 bones(StudioModel *sm, char (*name)[32], s16 *parent, s32 max)
{
    const UltModel *m = &((UltStudio *)sm->game)->fm.m;
    s32 n = 0;
    for (u32 j = 0; j < m->nbones; j++, n++)
        if (n < max) {
            if (name) snprintf(name[n], sizeof name[n], "%s", m->bone[j].name);
            if (parent) parent[n] = (s16)m->bone[j].parent;
        }
    return n;
}

// A slot's influences, heaviest first (at most max).
static s32 slot_joints(StudioModel *sm, u32 slot, u16 *joint, f32 *weight, s32 max)
{
    const RmSkin *sk = &((UltStudio *)sm->game)->fm.m.skin;
    if (slot >= sk->nslots || max <= 0) return 0;
    const RmSkinSlot *sl = &sk->slot[slot];
    s32 n = 0;
    for (u32 i = 0; i < sl->n; i++) {
        const RmInfl *in = &sk->infl[sl->first + i];
        if (in->weight <= 0.0F || (n == max && in->weight <= weight[max - 1])) continue;
        s32 at = n < max ? n++ : max - 1;
        while (at > 0 && weight[at - 1] < in->weight) joint[at] = joint[at - 1], weight[at] = weight[at - 1], at--;
        joint[at] = in->joint, weight[at] = in->weight;
    }
    return n;
}

static const RmMtx34 *pose_joints(StudioModel *sm, u32 *n)
{
    const UltStudio *u = sm->game;
    *n = u ? u->nworld : 0;
    return u ? u->world : NULL;
}

static const StudioBackend kUlt = {
    "ultimate", "Ultimate", SM_GAME_ULTIMATE, available, fighters, display, costumes, load, unload,
    motion_name, motion_ready, motion_warm, motion_length, pose, models_ult_light_view, draw_cached, forget_cached,
    bones, slot_joints, pose_joints, NULL,
};

const StudioBackend *studio_ult_backend(void) { return &kUlt; }
