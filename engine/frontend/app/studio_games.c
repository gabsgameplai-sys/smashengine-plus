// studio_games.c — the skin studio's backends (studio.h) for the games labelled through skinbuild.h: Brawl, Smash 4,
// Melee and SSB64. Each lists its fighters and costumes (the game's own), loads a costume with its render model kept on the CPU, its draws' names, its flat draws, the fighter's labels
// in full and the costume's recolour, and poses it in the game's menu motions. Presentation tooling only.
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_disc.h"
#include "brawl_fighters.h"
#include "brawl_game.h"
#include "brawl_model.h"
#include "brawl_skin.h"
#include "importer.h"
#include "ssb64_model.h"
#include "ssb64_rom.h"
#include "ssb64_skin.h"
#include "melee_game.h"
#include "melee_model.h"
#include "melee_skin.h"
#include "manifest.h"
#include "models.h"
#include "sm_hit.h"
#include "studio.h"
#ifdef SM_HAVE_SM4SH
#include "sm4sh_fighter.h"
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_model.h"
#include "sm4sh_skin.h"
#endif

// --- what every game's loaded costume keeps ----------------------------------------------------------------------

typedef struct GameStudio {
    RmModel *rm;                   // the game's model's (kept with its textures)
    SkbModelIn in;                 // the model as the labeller sees it (the game's arrays)
    const char **texname, **dmat, **dmesh;
    const char **dflat;
    u8 *dskip;
    SkSkin *skin;
    s32 *skin_tex;
    SkTexMap *skin_map;
    s32 kind;
    void *g;                       // the game's own state
    const RmMtx34 *world;          // the last pose's joint world matrices (the suits' skeleton hook)
    u32 nworld;
} GameStudio;

// The StudioModel's views of a GameStudio (after the game filled in, texname, its draws and the skin).
static void fill(StudioModel *out, GameStudio *gs, Vec3 bmin, Vec3 bmax, s32 nmotions, s32 wait)
{
    const RmModel *rm = gs->rm;
    const SkbModelIn *in = &gs->in;
    gs->dmat = calloc(rm->nd ? rm->nd : 1, sizeof *gs->dmat);
    gs->dmesh = calloc(rm->nd ? rm->nd : 1, sizeof *gs->dmesh);
    gs->dflat = calloc(rm->nd ? rm->nd : 1, sizeof *gs->dflat);
    gs->dskip = calloc(rm->nd ? rm->nd : 1, 1);
    for (u32 d = 0; d < rm->nd; d++) {
        gs->dmat[d] = in->draw[d].material, gs->dmesh[d] = in->draw[d].mesh, gs->dflat[d] = in->draw[d].flat;
        gs->dskip[d] = in->draw[d].skip;
    }
    out->rm = rm;
    out->texname = in->texname;
    out->draw_mesh = gs->dmesh, out->draw_mat = gs->dmat;
    out->draw_skip = gs->dskip, out->draw_flat = gs->dflat;
    out->bmin = bmin, out->bmax = bmax;
    out->nmotions = nmotions, out->wait_motion = wait;
    out->game = gs;
    if (gs->skin) {
        SkSkin *s = gs->skin;
        gs->skin_tex = malloc(sizeof *gs->skin_tex * (s->nmaps ? s->nmaps : 1));
        gs->skin_map = malloc(sizeof *gs->skin_map * (s->nmaps ? s->nmaps : 1));
        for (u32 i = 0; i < s->nmaps; i++) gs->skin_tex[i] = s->map[i].tex, gs->skin_map[i] = s->map[i].map;
        out->skin_lab = &s->lab;
        out->nskin = s->nmaps, out->skin_tex = gs->skin_tex, out->skin_map = gs->skin_map;
        out->skin_mean = (const f32(*)[3])s->mean, out->skin_count = s->count;
        out->skin_draw_region = s->draw_region;
    }
}

static void gs_free(GameStudio *gs)
{
    skb_skin_free(gs->skin);
    free(gs->dmat), free(gs->dmesh), free(gs->dflat), free(gs->dskip), free(gs->skin_tex), free(gs->skin_map);
}

static const char *display_of(const Manifest *mf, s32 game, const char *fighter, char *buf, size_t n)
{
    s32 i = mf ? manifest_find_kind(mf, (ManifestGame)game, fighter) : -1;
    snprintf(buf, n, "%s", i >= 0 && mf->f[i].name[0] ? mf->f[i].name : fighter);
    return buf;
}

// The skeleton hooks' shared parts (studio.h bones / slot_joints / pose_joints).
static s32 put_bone(char (*name)[32], s16 *parent, s32 max, s32 n, const char *nm, s32 par)
{
    if (n < max) {
        if (name) snprintf(name[n], sizeof name[n], "%s", nm);
        if (parent) parent[n] = (s16)par;
    }
    return n + 1;
}

// A skin's slot as its influences, heaviest first (at most max).
static s32 skin_slot_infl(const RmSkin *sk, u32 slot, u16 *joint, f32 *weight, s32 max)
{
    if (!sk || slot >= sk->nslots || max <= 0) return 0;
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

static const RmMtx34 *gs_pose_joints(StudioModel *sm, u32 *n)
{
    const GameStudio *gs = sm->game;
    *n = gs ? gs->nworld : 0;
    return gs ? gs->world : NULL;
}

// --- Brawl ------------------------------------------------------------------------------------------------------

typedef struct BrawlStudio {
    BrawlFighterModel m;
    BrawlSkinIn si;
} BrawlStudio;

static bool brawl_available(void) { return brawl_fs() != NULL; }

static s32 brawl_fighters(char (*names)[32], s32 max)
{
    s32 n = 0;
    for (int i = 0; i < BRAWL_NTOTALFIGHTERS && n < max; i++) {
        const BrawlFighterFiles *ff = brawl_fighter_at(i);
        if (ff->kind == BRAWL_KIND_NANA || !brawl_costume_count(ff->kind)) continue;
        snprintf(names[n++], 32, "%s", ff->name);
    }
    return n;
}

static const char *brawl_display(const Manifest *mf, const char *fighter, char *buf, size_t n) { return display_of(mf, MGAME_BRAWL, fighter, buf, n); }

static s32 brawl_costumes(const char *fighter, StudioCostume *out, s32 max)
{
    const BrawlFighterFiles *ff = brawl_fighter_by_name(fighter);
    if (!ff) return 0;
    s32 n = 0, nc = brawl_costume_count(ff->kind);
    for (s32 k = 0; k < nc && n < max; k++) {
        StudioCostume *s = &out[n++];
        snprintf(s->label, sizeof s->label, "c%02d (Fit%s%02d)", (int)k, ff->pac, (int)brawl_costume_file(ff->kind, k));
        s->slot = k;
    }
    return n;
}

static bool brawl_load(const char *fighter, const StudioCostume *c, StudioModel *out, char *err, size_t errlen)
{
    memset(out, 0, sizeof *out);
    const BrawlFighterFiles *ff = brawl_fighter_by_name(fighter);
    if (!ff || !brawl_fs()) {
        snprintf(err, errlen, "%s: not a Brawl fighter, or Brawl isn't open", fighter);
        return false;
    }
    GameStudio *gs = calloc(1, sizeof *gs);
    BrawlStudio *b = calloc(1, sizeof *b);
    gs->g = b, gs->kind = ff->kind;
    bool ok = brawl_fighter_model_load(&b->m, ff->kind, c->slot, err, errlen);
    if (!ok) {
        free(gs), free(b);
        return false;
    }
    brawl_skin_in(&b->m, &b->si);
    gs->rm = &b->m.rm, gs->in = b->si.in;
    char e2[256] = "";
    out->labels = brawl_skin_fighter(fighter, true, true, e2, sizeof e2);
    if (!out->labels) fprintf(stderr, "studio: %s: no labels (%s)\n", fighter, e2);
    gs->skin = brawl_skin_attach(&b->m, fighter, c->slot, true, e2, sizeof e2);
    snprintf(out->fighter, sizeof out->fighter, "%s", fighter);
    out->costume = *c;
    fill(out, gs, b->m.rest_min, b->m.rest_max, BRAWL_DEMO_COUNT, BRAWL_DEMO_WAIT);
    return true;
}

static void brawl_unload(StudioModel *sm)
{
    GameStudio *gs = sm->game;
    if (gs) {
        BrawlStudio *b = gs->g;
        gs_free(gs);
        brawl_skin_in_free(&b->si);
        brawl_fighter_model_free(&b->m);
        free(b), free(gs);
    }
    skb_labels_free(sm->labels);
    memset(sm, 0, sizeof *sm);
}

static const char *const kBrawlDemo[BRAWL_DEMO_COUNT] = { "win1", "win1_wait", "win2", "win2_wait", "win3", "win3_wait", "lose", "wait",
                                                          "appeal_hi", "appeal_s", "appeal_lw" };
static const char *brawl_motion_name(StudioModel *sm, s32 motion, char *buf, size_t n)
{
    (void)sm;
    snprintf(buf, n, "%s", motion >= 0 && motion < BRAWL_DEMO_COUNT ? kBrawlDemo[motion] : "?");
    return buf;
}
static bool always_ready(StudioModel *sm, s32 motion) { (void)sm, (void)motion; return true; }
static void no_warm(StudioModel *sm, s32 motion) { (void)sm, (void)motion; }
static f32 brawl_motion_length(StudioModel *sm, s32 motion) { return brawl_demo_length(&((BrawlStudio *)((GameStudio *)sm->game)->g)->m, motion); }

static bool brawl_pose(StudioModel *sm, s32 motion, f32 frame, Mat43 *pal, u32 maxpal, u32 *npal, u32 *parts, u32 *nparts)
{
    BrawlFighterModel *m = &((BrawlStudio *)((GameStudio *)sm->game)->g)->m;
    if (m->mdl.skin.nslots > maxpal || !m->mdl.nbones || m->mdl.ndraws > 4096) return false;
    static RmMtx34 *world;
    static u32 cap;
    if (cap < m->mdl.nbones) cap = m->mdl.nbones, world = realloc(world, sizeof *world * cap);
    s32 sub = -1;
    const char *anim = NULL;
    f32 af = 0.0F;
    brawl_demo_pose(m, motion >= 0 ? motion : BRAWL_DEMO_WAIT, frame, (Vec3){ 0, 0, 0 }, 0.0F, 1.0F, world, &sub, &anim, &af);
    brawl_model_palette(m, world, pal);
    ((GameStudio *)sm->game)->world = world, ((GameStudio *)sm->game)->nworld = m->mdl.nbones;
    *npal = m->mdl.skin.nslots;
    *nparts = brawl_model_parts(m, sub, anim, af, parts);
    return true;
}

static void brawl_light(MeshView *v) { models_game_light_view(MGAME_BRAWL, v); }

static bool brawl_draw_cached(struct Models *mc, const char *fighter, s32 costume, f32 t, f32 rot_y, s32 px, s32 py, s32 pw, s32 ph)
{
    const BrawlFighterFiles *ff = brawl_fighter_by_name(fighter);
    return ff && models_draw_brawl_fighter_rect(mc, ff->kind, costume, BRAWL_DEMO_WAIT, t, rot_y, 1.0F, px, py, pw, ph);
}

static void brawl_forget(struct Models *mc, const char *fighter)
{
    const BrawlFighterFiles *ff = brawl_fighter_by_name(fighter);
    if (ff) models_skin_forget(mc, MGAME_BRAWL, ff->kind);
}

static s32 brawl_bones(StudioModel *sm, char (*name)[32], s16 *parent, s32 max)
{
    const BrawlMdl *md = &((BrawlStudio *)((GameStudio *)sm->game)->g)->m.mdl;
    s32 n = 0;
    for (u32 j = 0; j < md->nbones; j++) n = put_bone(name, parent, max, n, md->bone[j].name, md->bone[j].parent);
    return n;
}

static s32 brawl_slot_joints(StudioModel *sm, u32 slot, u16 *joint, f32 *weight, s32 max)
{
    return skin_slot_infl(&((BrawlStudio *)((GameStudio *)sm->game)->g)->m.mdl.skin, slot, joint, weight, max);
}

static const StudioBackend kBrawl = {
    "brawl", "Brawl", SM_GAME_BRAWL, brawl_available, brawl_fighters, brawl_display, brawl_costumes, brawl_load, brawl_unload,
    brawl_motion_name, always_ready, no_warm, brawl_motion_length, brawl_pose, brawl_light, brawl_draw_cached, brawl_forget,
    brawl_bones, brawl_slot_joints, gs_pose_joints, NULL,
};

const StudioBackend *studio_brawl_backend(void) { return &kBrawl; }

// --- Smash 4 ----------------------------------------------------------------------------------------------------
// The studio draws the labeller's copy of the model (sm4sh_skin_in: every vertex on its global palette slot), posed by
// one palette of every skin slot, rather than the match's palette groups.
#ifdef SM_HAVE_SM4SH
typedef struct Sm4shStudio {
    Sm4shFighterModel m;
    Sm4shSkinIn si;
    Sm4shDemoClips demo;
} Sm4shStudio;

static bool s4_available(void) { return sm4sh_loader_fs() != NULL; }

static s32 s4_fighters(char (*names)[32], s32 max)
{
    Sm4shFs *fs = sm4sh_loader_fs();
    const Sm4shKinds *k = fs ? sm4sh_fs_kinds(fs) : NULL;
    s32 n = 0;
    for (int i = 0; k && i < k->n && n < max; i++)
        if (sm4sh_costume_count(fs, k->names[i]) && strncmp(k->names[i], "miienemy", 8)) snprintf(names[n++], 32, "%s", k->names[i]);
    return n;
}

static const char *s4_display(const Manifest *mf, const char *fighter, char *buf, size_t n) { return display_of(mf, MGAME_SM4SH, fighter, buf, n); }

static s32 s4_costumes(const char *fighter, StudioCostume *out, s32 max)
{
    s32 n = 0, nc = sm4sh_costume_count(sm4sh_loader_fs(), fighter);
    for (s32 k = 0; k < nc && n < max; k++) {
        StudioCostume *s = &out[n++];
        snprintf(s->label, sizeof s->label, "c%02d", (int)k);
        s->slot = k;
    }
    return n;
}

static bool s4_load(const char *fighter, const StudioCostume *c, StudioModel *out, char *err, size_t errlen)
{
    memset(out, 0, sizeof *out);
    Sm4shFs *fs = sm4sh_loader_fs();
    if (!fs) {
        snprintf(err, errlen, "Smash 4 isn't open");
        return false;
    }
    GameStudio *gs = calloc(1, sizeof *gs);
    Sm4shStudio *b = calloc(1, sizeof *b);
    gs->g = b;
    if (!fs || !sm4sh_fighter_model_import(fs, fighter, c->slot, &b->m, err, errlen)) {
        free(gs), free(b);
        return false;
    }
    sm4sh_demo_load(fs, fighter, c->slot, &b->demo);
    sm4sh_skin_in(&b->m, &b->si);
    gs->rm = (RmModel *)b->si.in.rm, gs->in = b->si.in;
    char e2[256] = "";
    out->labels = sm4sh_skin_fighter(fighter, true, true, e2, sizeof e2);
    if (!out->labels) fprintf(stderr, "studio: %s: no labels (%s)\n", fighter, e2);
    gs->skin = sm4sh_skin_attach(&b->m, fighter, 0, c->slot, true, e2, sizeof e2);
    snprintf(out->fighter, sizeof out->fighter, "%s", fighter);
    out->costume = *c;
    fill(out, gs, b->m.rest_min, b->m.rest_max, SM4SH_DEMO_COUNT, SM4SH_DEMO_WAIT);
    return true;
}

static void s4_unload(StudioModel *sm)
{
    GameStudio *gs = sm->game;
    if (gs) {
        Sm4shStudio *b = gs->g;
        gs_free(gs);
        sm4sh_skin_in_free(&b->si);
        sm4sh_demo_free(&b->demo);
        sm4sh_fighter_model_free(&b->m);
        free(b), free(gs);
    }
    skb_labels_free(sm->labels);
    memset(sm, 0, sizeof *sm);
}

static const char *const kS4Demo[SM4SH_DEMO_COUNT] = { "win1", "win1_wait", "lose", "wait", "appeal_hi", "appeal_s", "appeal_lw" };
static const char *s4_motion_name(StudioModel *sm, s32 motion, char *buf, size_t n)
{
    (void)sm;
    snprintf(buf, n, "%s", motion >= 0 && motion < SM4SH_DEMO_COUNT ? kS4Demo[motion] : "?");
    return buf;
}
static f32 s4_motion_length(StudioModel *sm, s32 motion)
{
    Sm4shStudio *b = ((GameStudio *)sm->game)->g;
    return motion >= 0 && motion < SM4SH_DEMO_COUNT && b->demo.clip[motion] ? b->demo.len[motion] : 0.0F;
}

static bool s4_pose(StudioModel *sm, s32 motion, f32 frame, Mat43 *pal, u32 maxpal, u32 *npal, u32 *parts, u32 *nparts)
{
    Sm4shStudio *b = ((GameStudio *)sm->game)->g;
    Sm4shFighterModel *m = &b->m;
    if (m->skin.nslots > maxpal || !m->nbones || m->ngroups > 4096) return false;
    static RmMtx34 *world;
    static u32 cap;
    if (cap < m->nbones) cap = m->nbones, world = realloc(world, sizeof *world * cap);
    if (motion == STUDIO_MOTION_REST ? !sm4sh_rest_pose(m, &b->demo, world) : !sm4sh_demo_pose(m, &b->demo, motion >= 0 ? motion : SM4SH_DEMO_WAIT, frame, world))
        for (u32 j = 0; j < m->nbones; j++) world[j] = m->bind[j];
    sm4sh_model_palette(m, world, pal);
    ((GameStudio *)sm->game)->world = world, ((GameStudio *)sm->game)->nworld = m->nbones;
    *npal = m->skin.nslots;
    static u32 groups[4096];
    u32 ng = sm4sh_model_groups_at(m, -1, 0.0F, 0.0F, groups);
    for (u32 i = 0; i < ng; i++) parts[i] = m->group[groups[i]].part;
    *nparts = ng;
    return true;
}

static void s4_light(MeshView *v) { models_game_light_view(MGAME_SM4SH, v); }

static bool s4_draw_cached(struct Models *mc, const char *fighter, s32 costume, f32 t, f32 rot_y, s32 px, s32 py, s32 pw, s32 ph)
{
    return models_draw_sm4sh_demo_rect(mc, fighter, costume, SM4SH_DEMO_WAIT, t, rot_y, 1.0F, px, py, pw, ph);
}

static void s4_forget(struct Models *mc, const char *fighter)
{
    for (s32 k = 0; k < SM4SH_NKINDS_V117; k++)
        if (!strcmp(kSm4shKindNamesV117[k], fighter)) models_skin_forget(mc, MGAME_SM4SH, k);
}

static s32 s4_bones(StudioModel *sm, char (*name)[32], s16 *parent, s32 max)
{
    const Sm4shFighterModel *m = &((Sm4shStudio *)((GameStudio *)sm->game)->g)->m;
    s32 n = 0;
    for (u32 j = 0; j < m->nbones; j++) n = put_bone(name, parent, max, n, m->bone_name[j], m->parent ? m->parent[j] : -1);
    return n;
}

static s32 s4_slot_joints(StudioModel *sm, u32 slot, u16 *joint, f32 *weight, s32 max)
{
    return skin_slot_infl(&((Sm4shStudio *)((GameStudio *)sm->game)->g)->m.skin, slot, joint, weight, max);
}

static const StudioBackend kSm4sh = {
    "sm4sh", "Smash 4", SM_GAME_SM4SH, s4_available, s4_fighters, s4_display, s4_costumes, s4_load, s4_unload,
    s4_motion_name, always_ready, no_warm, s4_motion_length, s4_pose, s4_light, s4_draw_cached, s4_forget,
    s4_bones, s4_slot_joints, gs_pose_joints, NULL,
};

const StudioBackend *studio_sm4sh_backend(void) { return &kSm4sh; }
#else
const StudioBackend *studio_sm4sh_backend(void) { return NULL; }
#endif

// --- Melee ------------------------------------------------------------------------------------------------------

typedef struct MeleeStudio {
    MeleeFighterModel m;
    MeleeSkinIn si;
} MeleeStudio;

static s32 melee_kind_of(const char *fighter)
{
    for (s32 k = 0; melee_skin_name(k); k++)
        if (!strcmp(melee_skin_name(k), fighter)) return k;
    return -1;
}

static bool melee_available(void) { return melee_is_open(); }

static s32 melee_fighters(char (*names)[32], s32 max)
{
    s32 n = 0;
    for (s32 k = 0; melee_skin_name(k) && n < max; k++)
        if (melee_costume_count(k)) snprintf(names[n++], 32, "%s", melee_skin_name(k));
    return n;
}

static const char *melee_display(const Manifest *mf, const char *fighter, char *buf, size_t n) { return display_of(mf, MGAME_MELEE, fighter, buf, n); }

static s32 melee_costumes(const char *fighter, StudioCostume *out, s32 max)
{
    s32 k = melee_kind_of(fighter), n = 0, nc = k >= 0 ? melee_costume_count(k) : 0;
    for (s32 c = 0; c < nc && n < max; c++) {
        StudioCostume *s = &out[n++];
        char file[32] = "";
        melee_costume_file(k, c, file, sizeof file);
        snprintf(s->label, sizeof s->label, "c%02d %s", (int)c, file);
        s->slot = c;
    }
    return n;
}

static bool melee_load(const char *fighter, const StudioCostume *c, StudioModel *out, char *err, size_t errlen)
{
    memset(out, 0, sizeof *out);
    s32 kind = melee_kind_of(fighter);
    GameStudio *gs = calloc(1, sizeof *gs);
    MeleeStudio *b = calloc(1, sizeof *b);
    if (kind < 0 || !melee_fighter_model_load(&b->m, kind, c->slot, err, errlen)) {
        free(gs), free(b);
        return false;
    }
    gs->g = b, gs->kind = kind;
    melee_skin_in(&b->m, &b->si);
    gs->rm = &b->m.rm, gs->in = b->si.in;
    char e2[256] = "";
    out->labels = melee_skin_fighter(kind, true, true, e2, sizeof e2);
    if (!out->labels) fprintf(stderr, "studio: %s: no labels (%s)\n", fighter, e2);
    gs->skin = melee_skin_attach(&b->m, kind, 0, c->slot, true, e2, sizeof e2);
    snprintf(out->fighter, sizeof out->fighter, "%s", fighter);
    out->costume = *c;
    fill(out, gs, b->m.rest_min, b->m.rest_max, MELEE_DEMO_COUNT + 1, MELEE_DEMO_SELECTED_WAIT);
    return true;
}

static void melee_unload(StudioModel *sm)
{
    GameStudio *gs = sm->game;
    if (gs) {
        MeleeStudio *b = gs->g;
        gs_free(gs);
        melee_skin_in_free(&b->si);
        melee_fighter_model_free(&b->m);
        free(b), free(gs);
    }
    skb_labels_free(sm->labels);
    memset(sm, 0, sizeof *sm);
}

static const char *const kMeleeDemo[MELEE_DEMO_COUNT] = { "win1", "win1_wait", "win2", "win2_wait", NULL, "win3", "win3_wait", "selected", "selected_wait", "lose" };
// After the demo motions, the match's idle (the Wait1 action's animation: the shirt sheets' match pose; the studio's own wait stays the select screen's).
#define MELEE_STUDIO_WAIT1 MELEE_DEMO_COUNT
static const char *melee_motion_name(StudioModel *sm, s32 motion, char *buf, size_t n)
{
    (void)sm;
    snprintf(buf, n, "%s", motion == MELEE_STUDIO_WAIT1 ? "wait1" : motion >= 0 && motion < MELEE_DEMO_COUNT && kMeleeDemo[motion] ? kMeleeDemo[motion] : "?");
    return buf;
}
// (most fighters' AJ names the idle "Wait1"; some (Donkey Kong's, Ness's, Sheik's) name it "Wait")
static const Clip *melee_wait1_clip(MeleeFighterModel *m)
{
    static const char *const kNames[] = { "Wait1", "Wait" };
    for (int k = 0; k < 2; k++)
        for (s32 i = 0; m->act_name && i < m->nactions; i++)
            if (!strcmp(m->act_name[i], kNames[k])) return melee_action_clip(m, i);
    return NULL;
}
static f32 melee_motion_length(StudioModel *sm, s32 motion)
{
    MeleeFighterModel *m = &((MeleeStudio *)((GameStudio *)sm->game)->g)->m;
    if (motion == MELEE_STUDIO_WAIT1) {
        const Clip *c = melee_wait1_clip(m);
        return c ? c->length : 0.0F;
    }
    return melee_demo_length(m, motion);
}

static bool melee_pose(StudioModel *sm, s32 motion, f32 frame, Mat43 *pal, u32 maxpal, u32 *npal, u32 *parts, u32 *nparts)
{
    MeleeFighterModel *m = &((MeleeStudio *)((GameStudio *)sm->game)->g)->m;
    if (m->hsd.skin.nslots > maxpal || m->hsd.ndobj > 4096) return false;
    static RmMtx34 *world;
    static u32 cap;
    u32 nw = m->hsd.tree.n > m->skel.njoints ? m->hsd.tree.n : m->skel.njoints;
    if (cap < nw) cap = nw, world = realloc(world, sizeof *world * (cap ? cap : 1));
    if (motion == MELEE_STUDIO_WAIT1) melee_clip_pose(m, melee_wait1_clip(m), frame, (Vec3){ 0, 0, 0 }, 0.0F, 1.0F, world);
    else melee_demo_pose(m, motion, frame, (Vec3){ 0, 0, 0 }, 0.0F, 1.0F, world);
    melee_model_palette(m, world, pal);
    ((GameStudio *)sm->game)->world = world, ((GameStudio *)sm->game)->nworld = m->hsd.tree.n;
    *npal = m->hsd.skin.nslots;
    MeleePartState ps;
    melee_parts_default(m, &ps);
    *nparts = melee_model_parts(m, &ps, parts);
    return true;
}

static void melee_light(MeshView *v) { models_game_light_view(MGAME_MELEE, v); }

static bool melee_draw_cached(struct Models *mc, const char *fighter, s32 costume, f32 t, f32 rot_y, s32 px, s32 py, s32 pw, s32 ph)
{
    s32 k = melee_kind_of(fighter);
    return k >= 0 && models_draw_melee_fighter_rect(mc, k, costume, MELEE_DEMO_SELECTED_WAIT, t, rot_y, 1.0F, px, py, pw, ph);
}

static void melee_forget(struct Models *mc, const char *fighter) { models_skin_forget(mc, MGAME_MELEE, melee_kind_of(fighter)); }

// Melee's joints are nameless here ("joint<N>", the model's order).
static s32 melee_bones(StudioModel *sm, char (*name)[32], s16 *parent, s32 max)
{
    const MeleeFighterModel *m = &((MeleeStudio *)((GameStudio *)sm->game)->g)->m;
    const HsdTree *t = &m->hsd.tree;
    // (by index: the parts table's names (FtPart, melee_ftpart_joint) came out shifted against the model's joints for some fighters
    // in the studio, so the suits read Melee's skeleton by its shape, as SSB64's)
    s32 n = 0;
    char tmp[32];
    for (u32 j = 0; j < t->n; j++) {
        snprintf(tmp, sizeof tmp, "joint%u", (unsigned)j);
        n = put_bone(name, parent, max, n, tmp, t->parent[j]);
    }
    return n;
}

static s32 melee_slot_joints(StudioModel *sm, u32 slot, u16 *joint, f32 *weight, s32 max)
{
    return skin_slot_infl(&((MeleeStudio *)((GameStudio *)sm->game)->g)->m.hsd.skin, slot, joint, weight, max);
}

// The joints' FtPart names (melee_ftpart_joint: ftParts_GetBoneIndex's mapping, the one the wide rule's NeckN comes from), "joint<N>"
// where the table names none; a joint two parts map to takes the first. The parts tables have one entry more than the decomp's enum before
// BustN (a spine joint between the hips and the chest: "SpineN" here), so from BustN on the indices are the enum's plus one: NeckN 34
// (melee_hit.h FTPART_NECKN), the joints' places at the bind pose agree (research/melee/claims.toml melee.model.ftpart-index-shift).
// ref: melee src/melee/ft/forward.h:Fighter_Part
static s32 melee_part_names(StudioModel *sm, char (*name)[32], s32 max)
{
    static const char *const kPart[] = { "TopN", "TransN", "XRotN", "YRotN", "HipN", "WaistN", "LLegJA", "LLegJ", "LKneeJ", "LFootJA", "LFootJ",
                                         "RLegJA", "RLegJ", "RKneeJ", "RFootJA", "RFootJ", "SpineN", "BustN", "LShoulderN", "LShoulderJA",
                                         "LShoulderJ", "LArmJ", "LHandN", "L1stNa", "L1stNb", "L2ndNa", "L2ndNb", "L3rdNa", "L3rdNb", "L4thNa",
                                         "L4thNb", "LThumbNa", "LThumbNb", "LHandNb", "NeckN", "HeadN", "RShoulderN", "RShoulderJA", "RShoulderJ",
                                         "RArmJ", "RHandN", "R1stNa", "R1stNb", "R2ndNa", "R2ndNb", "R3rdNa", "R3rdNb", "R4thNa", "R4thNb",
                                         "RThumbNa", "RThumbNb", "RHandNb" };
    const MeleeFighterModel *m = &((MeleeStudio *)((GameStudio *)sm->game)->g)->m;
    const s32 n = (s32)m->hsd.tree.n < max ? (s32)m->hsd.tree.n : max;
    for (s32 j = 0; j < n; j++) snprintf(name[j], 32, "joint%d", (int)j);
    for (s32 p = (s32)(sizeof kPart / sizeof *kPart); p-- > 0;) {   // (backwards: the first part's name stays)
        const s32 j = melee_ftpart_joint(m, p);
        if (j >= 0 && j < n) snprintf(name[j], 32, "%s", kPart[p]);
    }
    return n;
}

static const StudioBackend kMelee = {
    "melee", "Melee", SM_GAME_MELEE, melee_available, melee_fighters, melee_display, melee_costumes, melee_load, melee_unload,
    melee_motion_name, always_ready, no_warm, melee_motion_length, melee_pose, melee_light, melee_draw_cached, melee_forget,
    melee_bones, melee_slot_joints, gs_pose_joints, melee_part_names,
};

const StudioBackend *studio_melee_backend(void) { return &kMelee; }

// --- SSB64 ------------------------------------------------------------------------------------------------------

typedef struct S64Studio {
    SSB64FighterModel m;
    SSB64SkinIn si;
    SSB64Tree tree;                // the last pose's joint tree and world matrices (the skeleton hooks)
    RmMtx34 world[SSB64_JOINTS];
    bool posed;
} S64Studio;

static s32 s64_kind_of(const char *fighter)
{
    for (s32 k = 0; ssb64_skin_name(k); k++)
        if (!strcmp(ssb64_skin_name(k), fighter)) return k;
    return -1;
}

static bool s64_available(void) { return ssb64_rom_source() != 0; }

static s32 s64_fighters(char (*names)[32], s32 max)
{
    s32 n = 0;
    for (s32 k = 0; ssb64_skin_name(k) && n < max; k++) snprintf(names[n++], 32, "%s", ssb64_skin_name(k));
    return n;
}

static const char *s64_display(const Manifest *mf, const char *fighter, char *buf, size_t n) { return display_of(mf, MGAME_SSB64, fighter, buf, n); }

static s32 s64_costumes(const char *fighter, StudioCostume *out, s32 max)
{
    (void)fighter;
    s32 n = 0;
    for (s32 c = 0; c < SSB64_SKIN_COSTUMES && n < max; c++) {
        StudioCostume *s = &out[n++];
        snprintf(s->label, sizeof s->label, "c%02d", (int)c);
        s->slot = c;
    }
    return n;
}

static bool s64_load(const char *fighter, const StudioCostume *c, StudioModel *out, char *err, size_t errlen)
{
    memset(out, 0, sizeof *out);
    s32 kind = s64_kind_of(fighter);
    GameStudio *gs = calloc(1, sizeof *gs);
    S64Studio *b = calloc(1, sizeof *b);
    if (kind < 0 || !ssb64_fighter_model_load(&b->m, kind, c->slot, err, errlen)) {
        free(gs), free(b);
        return false;
    }
    gs->g = b, gs->kind = kind;
    ssb64_skin_in(&b->m, &b->si);
    gs->rm = &b->m.rm, gs->in = b->si.in;
    char e2[256] = "";
    out->labels = ssb64_skin_fighter(kind, true, true, e2, sizeof e2);
    if (!out->labels) fprintf(stderr, "studio: %s: no labels (%s)\n", fighter, e2);
    gs->skin = ssb64_skin_attach(&b->m, kind, 0, c->slot, true, e2, sizeof e2);
    snprintf(out->fighter, sizeof out->fighter, "%s", fighter);
    out->costume = *c;
    fill(out, gs, b->m.rm.bmin, b->m.rm.bmax, SSB64_DEMO_MOTIONS, SSB64_DEMO_WAIT);
    return true;
}

static void s64_unload(StudioModel *sm)
{
    GameStudio *gs = sm->game;
    if (gs) {
        S64Studio *b = gs->g;
        gs_free(gs);
        ssb64_skin_in_free(&b->si);
        ssb64_fighter_model_free(&b->m);
        free(b), free(gs);
    }
    skb_labels_free(sm->labels);
    memset(sm, 0, sizeof *sm);
}

static const char *const kS64Demo[SSB64_DEMO_MOTIONS] = { "wait", "win1", "win2", "win3", "win4", "lose" };
static const char *s64_motion_name(StudioModel *sm, s32 motion, char *buf, size_t n)
{
    (void)sm;
    snprintf(buf, n, "%s", motion >= 0 && motion < SSB64_DEMO_MOTIONS ? kS64Demo[motion] : "?");
    return buf;
}
static f32 s64_motion_length(StudioModel *sm, s32 motion) { return ssb64_demo_length(&((S64Studio *)((GameStudio *)sm->game)->g)->m, motion); }

static bool s64_pose(StudioModel *sm, s32 motion, f32 frame, Mat43 *pal, u32 maxpal, u32 *npal, u32 *parts, u32 *nparts)
{
    SSB64FighterModel *m = &((S64Studio *)((GameStudio *)sm->game)->g)->m;
    if (maxpal < 80) return false;
    Mat43 world[SSB64_JOINTS];
    SSB64Tree tree;
    ssb64_demo_pose(m, motion >= 0 ? motion : SSB64_DEMO_WAIT, frame, (Vec3){ 0, 0, 0 }, (Vec3){ 0, 0, 0 }, 1.0F, world, &tree);
    for (int i = 0; i < 80; i++) {
        memset(&pal[i], 0, sizeof pal[i]);
        pal[i].m[0][0] = pal[i].m[1][1] = pal[i].m[2][2] = 1.0F;
    }
    SSB64PartState ps;
    ssb64_parts_default(m, &ps);
    {
        S64Studio *b = ((GameStudio *)sm->game)->g;
        b->tree = tree, b->posed = true;
        for (int j = 0; j < SSB64_JOINTS; j++)
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 4; c++) b->world[j].m[r][c] = world[j].m[c][r];
        ((GameStudio *)sm->game)->world = b->world, ((GameStudio *)sm->game)->nworld = SSB64_JOINTS;
    }
    u32 n = 0;
    for (int j = 0; j < SSB64_JOINTS; j++) {
        if (!tree.present[j]) continue;
        pal[j] = world[j];
        if (tree.parent[j] >= 0) pal[RM_PARENT_SLOT(j)] = world[(int)tree.parent[j]];
        if (j < SSB64_JOINT_COMMON) continue;
        s32 p = ssb64_model_part(m, j, &ps);
        if (p >= 0) parts[n++] = (u32)p;
    }
    *npal = 80, *nparts = n;
    return true;
}

static void s64_light(MeshView *v) { models_game_light_view(MGAME_SSB64, v); }

static bool s64_draw_cached(struct Models *mc, const char *fighter, s32 costume, f32 t, f32 rot_y, s32 px, s32 py, s32 pw, s32 ph)
{
    (void)mc, (void)fighter, (void)costume, (void)t, (void)rot_y, (void)px, (void)py, (void)pw, (void)ph;
    return false;   // (SSB64's fighters draw through the select screen's panel scene only)
}

static void s64_forget(struct Models *mc, const char *fighter) { models_skin_forget(mc, MGAME_SSB64, s64_kind_of(fighter)); }

// SSB64's joints are nameless ("joint<N>"); the tree is the last pose's (a joint absent from it: a root, -1).
static s32 s64_bones(StudioModel *sm, char (*name)[32], s16 *parent, s32 max)
{
    S64Studio *b = ((GameStudio *)sm->game)->g;
    if (!b->posed) return 0;
    s32 n = 0;
    char tmp[32];
    for (s32 j = 0; j < SSB64_JOINTS; j++) {
        snprintf(tmp, sizeof tmp, "joint%d", (int)j);
        n = put_bone(name, parent, max, n, tmp, b->tree.present[j] ? b->tree.parent[j] : -1);
    }
    return n;
}

// Slot j: joint j; RM_PARENT_SLOT(j): joint j's parent (rmodel.h's rigid slots).
static s32 s64_slot_joints(StudioModel *sm, u32 slot, u16 *joint, f32 *weight, s32 max)
{
    S64Studio *b = ((GameStudio *)sm->game)->g;
    if (max <= 0 || !b->posed) return 0;
    if (slot < SSB64_JOINTS) return joint[0] = (u16)slot, weight[0] = 1.0F, 1;
    if (slot >= RM_PARENT_SLOT(0) && slot < RM_PARENT_SLOT(SSB64_JOINTS) && b->tree.parent[slot - RM_PARENT_SLOT(0)] >= 0)
        return joint[0] = (u16)b->tree.parent[slot - RM_PARENT_SLOT(0)], weight[0] = 1.0F, 1;
    return 0;
}

static const StudioBackend kSsb64 = {
    "ssb64", "SSB64", SM_GAME_SSB64, s64_available, s64_fighters, s64_display, s64_costumes, s64_load, s64_unload,
    s64_motion_name, always_ready, no_warm, s64_motion_length, s64_pose, s64_light, s64_draw_cached, s64_forget,
    s64_bones, s64_slot_joints, gs_pose_joints, NULL,
};

const StudioBackend *studio_ssb64_backend(void) { return &kSsb64; }

// --- every backend ---------------------------------------------------------------------------------------------------

s32 studio_backends(const StudioBackend **out, s32 max)
{
    const StudioBackend *all[] = { studio_ult_backend(), studio_brawl_backend(), studio_sm4sh_backend(), studio_melee_backend(), studio_ssb64_backend() };
    s32 n = 0;
    for (u32 i = 0; i < sizeof all / sizeof all[0] && n < max; i++)
        if (all[i]) out[n++] = all[i];
    return n;
}
