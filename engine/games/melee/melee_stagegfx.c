// melee_stagegfx.c — Melee stages for the renderer: the map GObjs as animated models, the stage's
// lights and fog, and the stages' own presentation logic (which GObjs exist, which animation each
// plays, colour fades), render-side. See melee_model.h ("stages"). Render-side: libm allowed, never
// linked into the sim.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "melee_dat.h"
#include "melee_game.h"
#include "melee_ground.h"
#include "melee_model.h"
#include "melee_skel.h"
#include "melee_stage.h"
#include "sm_hit.h"

static f64 now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (f64)ts.tv_sec * 1e3 + (f64)ts.tv_nsec * 1e-6;
}

static bool in_arena(const DataArena *a, DataAddr v, u32 n) { return v >= a->base && v - a->base <= a->used && a->used - (v - a->base) >= n; }
static u32 R32(const DataArena *a, DataAddr v) { return in_arena(a, v, 4) ? be_u32(data_ptr(a, v)) : 0; }
static u16 R16(const DataArena *a, DataAddr v) { return in_arena(a, v, 2) ? be_u16(data_ptr(a, v)) : 0; }
static f32 RF(const DataArena *a, DataAddr v) { return in_arena(a, v, 4) ? be_f32(data_ptr(a, v)) : 0.0F; }

static void dat_free(MeleeDat *d)
{
    for (u32 i = 0; i < d->nroots; i++) free(d->root_names[i]);
    free(d->root_names);
    free(d->roots);
    memset(d, 0, sizeof *d);
}

static bool load_dat(DataArena *a, const char *file, MeleeDat *d)
{
    u32 size;
    u8 *buf = melee_read_file(file, &size);
    if (!buf) return false;
    bool ok = melee_dat_load(a, buf, size, d);
    free(buf);
    return ok;
}

// --- which map GObjs each stage has ---------------------------------------------------------------
//
// Every map GObj a stage's code can create, in the order the game links them for drawing
// (GObj_SetupGXLink appends; Final Destination inserts its background pieces right after GObj 3,
// HSD_GObjGXLink_803909D8), with its draw pass (Ground.x11_flags.b012: 2 far background first, then
// 1, then 0) and fog (x10_flags.b2, default on). Whether each exists, and what it plays, is the
// stage logic below.
typedef struct GobjDef { s8 id; u8 form, pass, fog, tint; } GobjDef;
#define STAGE_DEFS 40
enum { F_MAIN = 0 };
#define G(id, pass) { id, 0, pass, 1, 0 }
#define GT(id, pass) { id, 0, pass, 1, 1 }   // grMaterial_801C94D8: materials with the colour overlay stage
static const struct { const char *name; GobjDef g[STAGE_DEFS]; s8 light, fog; } kStages[] = {
    // grLast_OnInit, grLast_8021B920 (4..8 and 9 after 3), stageGObj0_OnInit / grLast_8021A91C / ...
    { "last", { G(0, 0), G(1, 1), G(2, 0), G(3, 1), GT(4, 2), GT(5, 2), GT(6, 2), GT(7, 2), GT(8, 2), GT(9, 2), { -1, 0, 0, 0, 0 } }, 3, 4 },
    // grBattle_OnInit: 0, 3 (the transition), 1 (the first background), 6; 2 and 4 are the others
    { "battle", { G(0, 0), G(3, 2), GT(1, 2), G(6, 0), GT(2, 2), GT(4, 2), { -1, 0, 0, 0, 0 } }, 6, 6 },
    // grStory_801E3030: 0, 1 (background), 3 (the stage), 2 (Randall)
    { "story", { G(0, 0), G(1, 2), G(3, 0), G(2, 0), { -1, 0, 0, 0, 0 } }, 3, 3 },
    // grIzumi_801CBB88: 0, 1, 3, then 3 creates two copies of 4 (the water columns under the side
    // platforms) and 2 (on GX link 2, which only the reflection camera draws: "pass" 3 here)
    { "izumi", { G(0, 0), G(1, 1), G(3, 1), G(4, 0), G(4, 0), G(2, 3), { -1, 0, 0, 0, 0 } }, 3, 3 },
    // grStadium_OnInit: 0, 1 (the screen), 2 (the stage, which creates 5); the forms from GrPs1..4
    { "pstadium", { G(0, 0), G(1, 1), G(2, 1), G(5, 0), { 3, 1, 0, 1, 0 }, { 4, 2, 0, 1, 0 }, { 9, 3, 0, 1, 0 },
                    { 7, 3, 0, 1, 0 }, { 8, 3, 0, 1, 0 }, { 6, 4, 0, 1, 0 }, { -1, 0, 0, 0, 0 } }, 2, 2 },
    // grOldPupupu_802107E0: 0, 3 (sky, no fog), 7 (Whispy), 5 (stage), 4, 6, 1, 8
    { "oldpupupu", { G(0, 0), { 3, 0, 2, 0, 0 }, G(7, 1), G(5, 1), G(4, 0), G(6, 0), G(1, 0), { -1, 0, 0, 0, 0 } }, 5, 5 },
    // grKongo_801D523C: 0, 10 (the bridge), 5 (the barrel cannon: left out), 3, 6 (its pass 1), 4; the
    // floats come down the falls later (1, 2 the logs, 7, 8, 9: the sim's MeleeKgState)
    { "kongo", { G(0, 0), G(10, 0), G(3, 0), G(6, 1), G(4, 0), G(1, 0), G(2, 0), G(7, 0), G(8, 0), G(9, 0), { -1, 0, 0, 0, 0 } }, 10, 10 },
    // grPura_80211D00: 0, 1 (the sky, pass 2), 4 (the course: joints only, never drawn), then the
    // balloons GObj 4's init makes (grPu_803E6AB0: one per collision joint, GObj 13 three times)
    { "pura", { G(0, 0), G(1, 2), G(4, 0), G(2, 0), G(3, 0), G(5, 0), G(6, 0), G(7, 0), G(8, 0), G(9, 0), G(10, 0),
                G(11, 0), G(12, 0), G(13, 0), G(13, 0), G(13, 0), G(14, 0), G(15, 0), G(16, 0), G(17, 0), G(18, 0),
                G(19, 0), G(20, 0), G(21, 0), G(22, 0), G(23, 0), G(24, 0), G(25, 0), G(26, 0), { -1, 0, 0, 0, 0 } }, 27, 4 },
    // grCorneria_801DD350: 7 (the sky, pass 2), 3 (the collision skeleton, never drawn: grCorneria_801DD2C0 hides it), whose init makes 0
    // (the Great Fox, which follows 3's translation), then the three scrolling backgrounds 8, 9, 4 (pass 1); the light is GObj 3's, the fog 7's
    { "corneria", { G(7, 2), G(3, 1), G(8, 1), G(9, 1), G(4, 1), { -1, 0, 0, 0, 0 } }, 3, 7 },
    // grGarden_80202B70: 0, 4, 5, 6, 1, 3, 2 (the light and fog are GObj 2's: StageCallbacks flags 0xC0000000); 0 is the sky and the
    // animated scenery, 6 the water in front (pass 2), 3 the Klaptrap
    { "garden", { G(0, 0), G(4, 1), G(5, 1), G(6, 2), G(1, 1), G(3, 1), G(2, 1), { -1, 0, 0, 0, 0 } }, 2, 2 },
};
// Poke Floats: grPu_803E6AB0, each balloon model (x8) and the collision joint it follows (x0)
static const s8 kPuraBalloon[][2] = { { 2, 0 },   { 3, 1 },   { 5, 2 },   { 6, 3 },   { 7, 4 },   { 8, 5 },   { 9, 6 },
                                      { 10, 7 },  { 11, 8 },  { 12, 9 },  { 13, 10 }, { 13, 11 }, { 13, 12 }, { 14, 13 },
                                      { 15, 14 }, { 16, 15 }, { 17, 16 }, { 18, 17 }, { 19, 18 }, { 20, 19 }, { 21, 20 },
                                      { 22, 21 }, { 23, 22 }, { 24, 23 }, { 25, 24 }, { 26, 25 } };
// grPu_803E6AA0: the sky's colours
static const u8 kPuraSky[4][3] = { { 0x00, 0x00, 0x00 }, { 0x00, 0x00, 0x50 }, { 0x1E, 0x46, 0x00 }, { 0x87, 0x87, 0x00 } };
#undef G
#undef GT

// Pokemon Stadium's form files (grpstadium.c datfiles[]), form 1..4
static const char *const kPsFiles[] = { NULL, "GrPs1.dat", "GrPs2.dat", "GrPs3.dat", "GrPs4.dat" };

// --- lights and fog -------------------------------------------------------------------------------

// ref: lobj.c:LObjLoad, GXInitLightDistAttn, GXInitLightSpot (the GX SDK's formulas)
static void dist_attn(f32 ref_dist, f32 ref_br, u32 func, f32 *k)
{
    k[0] = 1.0F, k[1] = 0.0F, k[2] = 0.0F;
    if (ref_dist < 0.0F || ref_br <= 0.0F || ref_br >= 1.0F) return;
    switch (func) {
    case 1: k[1] = (1.0F - ref_br) / (ref_br * ref_dist); break;                              // GENTLE
    case 2: k[1] = 0.5F * (1.0F - ref_br) / (ref_br * ref_dist);                              // MEDIUM
            k[2] = 0.5F * (1.0F - ref_br) / (ref_br * ref_dist * ref_dist); break;
    case 3: k[2] = (1.0F - ref_br) / (ref_br * ref_dist * ref_dist); break;                   // STEEP
    default: break;
    }
}

static void spot_attn(f32 cutoff, u32 func, f32 *a)
{
    a[0] = 1.0F, a[1] = 0.0F, a[2] = 0.0F;
    if (cutoff <= 0.0F || cutoff > 90.0F) return;
    f32 cr = cosf(cutoff * 3.14159265F / 180.0F), d;
    switch (func) {
    case 1: a[0] = -1000.0F * cr, a[1] = 1000.0F; break;                                     // FLAT
    case 2: a[0] = -cr / (1.0F - cr), a[1] = 1.0F / (1.0F - cr); break;                       // COS
    case 3: a[0] = 0.0F, a[1] = -cr / (1.0F - cr), a[2] = 1.0F / (1.0F - cr); break;          // COS2
    case 4: d = (1.0F - cr) * (1.0F - cr); a[0] = cr * (cr - 2.0F) / d, a[1] = 2.0F / d, a[2] = -1.0F / d; break;   // SHARP
    case 5: d = (1.0F - cr) * (1.0F - cr); a[0] = -4.0F * cr / d, a[1] = 4.0F * (1.0F + cr) / d, a[2] = -4.0F / d; break;
    case 6: d = (1.0F - cr) * (1.0F - cr); a[0] = 1.0F - 2.0F * cr * cr / d, a[1] = 4.0F * cr / d, a[2] = -2.0F / d; break;
    default: break;
    }
}

static Vec3 wobj_pos(const DataArena *a, DataAddr w)
{
    return w ? (Vec3){ RF(a, w + 4), RF(a, w + 8), RF(a, w + 12) } : (Vec3){ 0, 0, 0 };
}

// The light override table (map_head +0x18: {HSD_LightDesc *, u8 bits}) filters and flags a list
// (ref: ground.c:Ground_801C20E0): if any of the list's lights has an entry with bits, every
// non-ambient light without one is dropped, and the entries' bits force DIFFUSE (0x40) / SPECULAR
// (0x80).
static u8 override_bits(const DataArena *a, DataAddr mh, DataAddr desc, bool *found)
{
    *found = false;
    if (!mh) return 0;   // a scene's own lights (melee_lights_load): no override table
    DataAddr tab = R32(a, mh + 0x18);
    u32 n = R32(a, mh + 0x1C);
    for (u32 i = 0; i < n && i < 64; i++)
        if (R32(a, tab + 8 * i) == desc) {
            *found = true;
            return *(const u8 *)data_ptr(a, tab + 8 * i + 4);
        }
    return 0;
}

// A NULL-terminated LightList*[] (each {HSD_LightDesc *, HSD_LightAnim **}) into lights, the stage
// scale applied to positions (ref: lbspdisplay.c:lb_80011AC4, ground.c:Ground_801C466C / 801C2374).
static u32 load_lights(const DataArena *a, DataAddr mh, DataAddr lists, f32 scale, MeleeLight *out, u32 max)
{
    DataAddr desc[16];
    u32 nd = 0;
    for (u32 i = 0; i < 16 && lists; i++) {
        DataAddr ll = R32(a, lists + 4 * i);
        if (!ll) break;
        DataAddr d = R32(a, ll);
        if (d && in_arena(a, d, 0x1C)) desc[nd++] = d;
    }
    bool any = false;
    for (u32 i = 0; i < nd; i++) {
        bool f;
        if (override_bits(a, mh, desc[i], &f)) any = true;
    }
    u32 n = 0;
    for (u32 i = 0; i < nd && n < max; i++) {
        DataAddr d = desc[i];
        u16 flags = R16(a, d + 0x8), attn = R16(a, d + 0xA);
        u32 type = flags & 3;
        bool f;
        u8 bits = override_bits(a, mh, d, &f);
        if (any && type != 0 && !bits) continue;
        if (f && bits) {
            if (bits & 0x40) flags |= 0x4;
            if (bits & 0x80) flags |= 0x8;
        }
        if (flags & 0x20) continue;   // LOBJ_HIDDEN
        MeleeLight *l = &out[n++];
        memset(l, 0, sizeof *l);
        l->type = (u8)type;
        l->flags = flags;
        memcpy(l->col, data_ptr(a, d + 0xC), 4);
        l->pos = wobj_pos(a, R32(a, d + 0x10));
        l->interest = wobj_pos(a, R32(a, d + 0x14));
        l->pos = (Vec3){ l->pos.x * scale, l->pos.y * scale, l->pos.z * scale };
        l->interest = (Vec3){ l->interest.x * scale, l->interest.y * scale, l->interest.z * scale };
        l->a[0] = 1.0F, l->k[0] = 1.0F;
        DataAddr u = R32(a, d + 0x18);
        if (type == 2) {          // POINT
            if (attn & 1) {
                l->k[0] = RF(a, u + 12), l->k[1] = RF(a, u + 16), l->k[2] = RF(a, u + 20);
            } else if (u) {
                dist_attn(RF(a, u + 4), RF(a, u), R32(a, u + 8), l->k);
            }
        } else if (type == 3) {   // SPOT
            if (attn) {
                for (int k = 0; k < 3; k++) l->a[k] = RF(a, u + 4 * (u32)k), l->k[k] = RF(a, u + 12 + 4 * (u32)k);
            } else if (u) {
                spot_attn(RF(a, u), R32(a, u + 4), l->a);
                dist_attn(RF(a, u + 12), RF(a, u + 8), R32(a, u + 16), l->k);
            }
        }
    }
    return n;
}

u32 melee_lights_load(const DataArena *a, DataAddr lists, f32 scale, MeleeLight *out, u32 max)
{
    return load_lights(a, 0, lists, scale, out, max);
}

// ref: ground.c:Ground_803E06C8 (the lights when a stage has none): a white ambient and a white
// infinite light from (0.57, 0.57, 0.57)
static u32 default_lights(MeleeLight *out)
{
    memset(out, 0, 2 * sizeof *out);
    out[0].type = 0, out[0].flags = 0x4;
    out[1].type = 1, out[1].flags = 0x1 | 0x4 | 0x8;
    for (int i = 0; i < 2; i++) out[i].col[0] = out[i].col[1] = out[i].col[2] = out[i].col[3] = 255;
    out[1].pos = (Vec3){ 0.57F, 0.57F, 0.57F };
    out[1].a[0] = out[1].k[0] = 1.0F;
    return 2;
}

// --- loading ----------------------------------------------------------------------------------------

void melee_stage_model_free(MeleeStageModel *m)
{
    rm_free(&m->rm);
    for (u32 i = 0; i < m->ngobj; i++) {
        MeleeStageGobj *g = &m->gobj[i];
        hsd_anim_free(g->anim);
        free(g->dobj_part);
        free(g->dobj_clear);
        hsd_model_close(&g->hsd);
    }
    for (int i = 0; i < MELEE_STAGE_SCRIPTS; i++) free(m->script[i]);
    memset(m, 0, sizeof *m);
}

// A map GObj of map_head `mh` (entry `id`) as a model: its tree, its anim sets compiled, its DObjs
// imported as parts in bone space (palette slots from slot0 on).
// joint_only (not 0): a joint tree the stage's code loads by name, with no animation and no map_head entry (Fountain of Dreams'
// star field); `mh` is unused then. gx_point_size: the GXSetPointSize its draw callback sets for the model's GX points (1/6 pixel).
static bool load_gobj(MeleeStageModel *m, DataArena *a, DataAddr mh, const GobjDef *def, DataAddr joint_only, u32 gx_point_size)
{
    if (m->ngobj >= MELEE_STAGE_GOBJS) return false;
    DataAddr ent = joint_only ? 0 : R32(a, mh + 0x8) + (u32)def->id * 0x34;
    if (!joint_only && ((u32)def->id >= R32(a, mh + 0xC) || !R32(a, ent))) return false;
    MeleeStageGobj *g = &m->gobj[m->ngobj];
    memset(g, 0, sizeof *g);
    DataAddr joint = joint_only ? joint_only : R32(a, ent), alist = joint_only ? 0 : R32(a, ent + 0x4), mlist = joint_only ? 0 : R32(a, ent + 0x8);
    DataAddr loops = joint_only ? 0 : R32(a, ent + 0x28);
    DataAddr aj[32], mj[32];
    u8 lp[32];
    u32 ns = 0;
    for (; ns < 32; ns++) {
        aj[ns] = alist ? R32(a, alist + 4 * ns) : 0;
        mj[ns] = mlist ? R32(a, mlist + 4 * ns) : 0;
        lp[ns] = loops && in_arena(a, loops + ns, 1) ? *(const u8 *)data_ptr(a, loops + ns) : 0;
        if (!aj[ns] && !mj[ns]) break;
    }
    if (!hsd_model_open(&g->hsd, a, joint, ns ? mj[0] : 0)) return false;
    g->hsd.blank_image = m->blank_image;
    g->hsd.target_image = m->refl_image;
    g->map_id = def->id;
    g->form = def->form;
    g->pass = def->pass;
    g->fog = def->fog;
    g->tint = def->tint;
    g->nsets = ns;
    g->anim = hsd_anim_compile(&g->hsd, &m->rm, joint, aj, mj, lp, ns);
    g->slot0 = m->nslots;
    HsdModel *h = &g->hsd;
    g->dobj_part = malloc(sizeof *g->dobj_part * (h->ndobj ? h->ndobj : 1));
    g->dobj_clear = calloc(h->ndobj ? h->ndobj : 1, sizeof *g->dobj_clear);
    for (u32 i = 0; i < h->ndobj; i++) {
        u32 v0 = m->rm.nv, d0 = m->rm.nd;
        s32 p = hsd_model_dobj(h, i, &m->rm, 0.0F, NULL);
        g->dobj_part[i] = p;
        for (u32 v = v0; v < m->rm.nv; v++) m->rm.v[v].bone = (u16)(m->rm.v[v].bone + g->slot0);
        for (u32 d = d0; d < m->rm.nd; d++)
            if (g->fog) m->rm.d[d].flags |= RM_FOG;
        if (gx_point_size) hsd_points_size(&m->rm, d0, gx_point_size);
    }
    m->nslots += h->skin.nslots;
    if (h->target_tex >= 0) m->refl_tex = h->target_tex;
    HsdStats *s = &m->st, *q = &h->st;
    s->dobjs += q->dobjs, s->pobjs += q->pobjs, s->verts += q->verts, s->tris += q->tris;
    s->pobj_env += q->pobj_env, s->pobj_rigid += q->pobj_rigid, s->pobj_shared += q->pobj_shared;
    s->pobj_shape += q->pobj_shape, s->env_baked_right += q->env_baked_right, s->tobjs += q->tobjs;
    s->tobj_dropped += q->tobj_dropped, s->bad_prims += q->bad_prims, s->bad_images += q->bad_images;
    s->stage_overflow += q->stage_overflow, s->pe_approx += q->pe_approx;
    if (q->max_infl > s->max_infl) s->max_infl = q->max_infl;
    m->ngobj++;
    return true;
}

// A render-mode override on a joint's subtree (grMaterial_801C8858): RENDER_NO_ZUPDATE (0x20000000)
// and RENDER_ZMODE_ALWAYS (0x08000000) as the draw flags they clear.
static void subtree_clear(MeleeStageModel *m, s32 map_id, u32 joint, u32 rmode)
{
    u32 clear = ((rmode & 0x20000000u) ? RM_ZWRITE : 0u) | ((rmode & 0x08000000u) ? RM_ZTEST : 0u);
    for (u32 i = 0; i < m->ngobj; i++) {
        MeleeStageGobj *g = &m->gobj[i];
        if (g->map_id != map_id || g->form) continue;
        u32 n = hsd_anim_subtree(g->anim, joint);
        for (u32 d = 0; d < g->hsd.ndobj; d++) {
            u32 j = (u32)g->hsd.djoint[d];
            if (j < joint || j >= joint + n) continue;
            g->dobj_clear[d] |= clear;
            s32 p = g->dobj_part[d];
            if (p < 0) continue;
            for (u32 k = m->rm.p[p].first_draw; k < m->rm.p[p].first_draw + m->rm.p[p].ndraws; k++) m->rm.d[k].flags &= ~clear;
        }
    }
}

// Copy a colour overlay script (yakumono_param + off: a pointer to it) for the render-side
// interpreter (up to MELEE_SCRIPT_WORDS words; a jump out of the copy ends it).
static void copy_script(MeleeStageModel *m, const DataArena *a, DataAddr yaku, u32 off, int slot)
{
    DataAddr s = yaku ? R32(a, yaku + off) : 0;
    if (!s) return;
    u32 *w = calloc(MELEE_SCRIPT_WORDS, sizeof *w);
    for (u32 i = 0; i < MELEE_SCRIPT_WORDS; i++) w[i] = R32(a, s + 4 * i);
    m->script[slot] = w;
    m->script_addr[slot] = s;
}

bool melee_stage_model_load(MeleeStageModel *m, s32 index, char *err, size_t errlen)
{
    memset(m, 0, sizeof *m);
    f64 t0 = now_ms();
    const char *name = melee_stage_name(index), *file = melee_stage_file(index);
    if (!name) {
        snprintf(err, errlen, "no Melee stage %d", (int)index);
        return false;
    }
    m->index = index;
    rm_init(&m->rm);
    DataArena *a = calloc(1, sizeof *a);
    data_arena_init(a, 48u << 20);
    MeleeDat d;
    if (!load_dat(a, file, &d)) {
        snprintf(err, errlen, "%s unreadable (is the disc open?)", file);
        data_arena_free(a);
        free(a);
        return false;
    }
    DataAddr mh = melee_dat_root(&d, "map_head"), gp = melee_dat_root(&d, "grGroundParam");
    DataAddr star_joint = melee_dat_root(&d, "GrdIzumiStar_TopN_joint");
    DataAddr plit = melee_dat_root(&d, "map_plit"), yaku = melee_dat_root(&d, "yakumono_param");
    // Pokemon Stadium's big screen shows render targets (grStadium_801D2BEC ...: text, the live view): black here
    m->blank_image = melee_dat_root(&d, "GrdPStadiumBG_OVDummy_mat6962_GrdPStadiumDummy_0_image_desc");
    // Fountain of Dreams' water reflects what a mirrored camera draws (grIzumi_801CCD98)
    m->refl_image = melee_dat_root(&d, "GrdIzumi_cd_wt_GrdIzumiDummy1_1_image_desc");
    m->refl_tex = -1;
    dat_free(&d);
    // Every map GObj hangs under a joint scaled by grGroundParam.y (Ground_GetStageGObj)
    f32 scale = gp ? be_f32(data_ptr(a, gp)) : 1.0F;
    m->scale = scale;
    {   // ref: ground.c:Ground_801C0508 (128 without a GroundParam); lbshadow.c:lbShadow_8000F38C stores it as the shadow's u8 intensity
        const s32 si16 = gp && in_arena(a, gp + 4, 2) ? (s16)be_u16(data_ptr(a, gp + 4)) : 128;
        m->shadow_int = (u8)si16;
    }
    s32 si = -1;
    for (int i = 0; i < SM_ARRAY_COUNT(kStages); i++)
        if (!strcmp(kStages[i].name, name)) si = i;
    m->kind = si >= 0 ? (s32)si : -1;
    DataAddr form_mh[5] = { mh, 0, 0, 0, 0 };
    if (si >= 0 && !strcmp(name, "pstadium"))
        for (int k = 1; k <= 4; k++) {
            MeleeDat fd;
            if (!load_dat(a, kPsFiles[k], &fd)) continue;
            form_mh[k] = melee_dat_root(&fd, "map_head");
            dat_free(&fd);
        }
    // ref: grdatfiles.c:grDatFiles_801C6228: the materials map_head lists at +0x28 (count +0x2C) take the fighters' shadows
    // (rendermode |= RENDER_SHADOW, 1 << 26: HSD_MObjSetup appends the lbShadow textures to their TObjs)
    for (int k = 0; k < 5; k++) {
        const DataAddr h = form_mh[k];
        if (!h || !in_arena(a, h + 0x2C, 4)) continue;
        const DataAddr list = R32(a, h + 0x28);
        for (u32 i = 0, n = R32(a, h + 0x2C); list && i < n && i < 4096; i++) {
            const DataAddr md = R32(a, list + i * 4);
            if (!md || !in_arena(a, md + 4, 4)) continue;
            u8 *rm = data_ptr_mut(a, md + 4);
            rm[0] |= 0x04;   // (big-endian: bit 26 in the first byte)
        }
    }
    for (int i = 0; si >= 0 && i < STAGE_DEFS && kStages[si].g[i].id >= 0; i++) {
        const GobjDef *def = &kStages[si].g[i];
        if (form_mh[def->form]) load_gobj(m, a, form_mh[def->form], def, 0, 0);
    }
    if (si >= 0 && !strcmp(name, "izumi") && star_joint) {
        // grIzumi_801CCB18 (from the GObj 1 init): the star field, a joint tree loaded by name (Ground_801C1A20, map id -1) on
        // GX link 3 with its own draw callback, in the far background pass (b012 = 2); grIzumi_801CCB90 sets the point size 18
        // (three pixels of the 640 x 480 frame) before the stage's usual draw.
        const GobjDef def = { MELEE_STAR_MAP_ID, 0, 2, 1, 0 };
        load_gobj(m, a, 0, &def, star_joint, 18);
    }
    if (si < 0) {
        // Any other stage: map GObj 0 and whatever else exists, at set 0 (not offered in play)
        for (u32 i = 0; i < R32(a, mh + 0xC) && i < MELEE_STAGE_GOBJS; i++) {
            GobjDef def = { (s8)i, 0, 0, 1, 0 };
            load_gobj(m, a, mh, &def, 0, 0);
        }
    }
    // Lights: the map GObj the stage's callbacks flag (StageCallbacks.flags_b0) for the stage, the
    // archive's map_plit for the fighters (Ground_801C466C, Ground_801C49B4); fog from the one
    // flagged b1 (Ground_801C1E94), its start and end times the stage scale.
    s32 lid = si >= 0 ? kStages[si].light : -1, fid = si >= 0 ? kStages[si].fog : -1;
    DataAddr ents = R32(a, mh + 0x8);
    u32 nents = R32(a, mh + 0xC);
    if (lid >= 0 && (u32)lid < nents) m->nlights = load_lights(a, mh, R32(a, ents + (u32)lid * 0x34 + 0x18), scale, m->lights, MELEE_STAGE_LIGHTS);
    if (!m->nlights) m->nlights = default_lights(m->lights);
    if (plit) m->nplights = load_lights(a, mh, plit, scale, m->plights, MELEE_STAGE_LIGHTS);
    if (!m->nplights) m->nplights = default_lights(m->plights);
    if (fid >= 0 && (u32)fid < nents) {
        DataAddr fog = R32(a, ents + (u32)fid * 0x34 + 0x1C);
        if (fog && in_arena(a, fog, 0x14)) {
            m->has_fog = true;
            m->fog.type = R32(a, fog);
            m->fog.adj = R32(a, fog + 4) != 0;
            m->fog.start = RF(a, fog + 8) * scale;
            m->fog.end = RF(a, fog + 12) * scale;
            memcpy(m->fog.col, data_ptr(a, fog + 16), 4);
        }
    }
    // Render-mode overrides the stages' init callbacks put on subtrees
    if (si >= 0 && !strcmp(name, "story")) subtree_clear(m, 1, 1, 0x20000000u);                 // grStory_801E31C0
    if (si >= 0 && !strcmp(name, "oldpupupu")) subtree_clear(m, 3, 0, 0x28000000u);             // grOldPupupu_80211110
    if (yaku && in_arena(a, yaku, sizeof m->yaku)) memcpy(m->yaku, data_ptr(a, yaku), sizeof m->yaku);
    // The colour overlay scripts the logic starts (yakumono_param)
    if (si >= 0 && !strcmp(name, "battle")) {
        copy_script(m, a, yaku, 0x0, 0);   // bg_curr_color_overlay (fade in)
        copy_script(m, a, yaku, 0x4, 1);   // bg_prev_color_overlay (fade out)
    }
    if (si >= 0 && !strcmp(name, "last"))
        for (int k = 0; k < 4; k++) copy_script(m, a, yaku, 4u * (u32)k, k);
    // (the vertices stay in their joints' spaces: no meaningful model-space bounds; tools frame the
    // stage by its camera bounds)
    m->rm.bmin = (Vec3){ -1, -1, -1 };
    m->rm.bmax = (Vec3){ 1, 1, 1 };
    for (u32 i = 0; i < m->ngobj; i++) m->gobj[i].hsd.a = NULL;   // the arena goes; the models keep their copies
    data_arena_free(a);
    free(a);
    m->load_ms = (f32)(now_ms() - t0);
    if (!m->ngobj || !m->rm.np) {
        snprintf(err, errlen, "%s: no model parts", file);
        return false;
    }
    return true;
}

// --- the stage at a tick (render side) --------------------------------------------------------------

// A colour overlay script (grMaterial_801C9604 / 801C9698; the interpreter is lb_013B.c:lb_80014258
// with lbcommand.c's commands 0..9): each word's top 6 bits are its opcode.
typedef struct Overlay {
    const u32 *w;             // NULL: none running
    u32 pc;
    s32 timer;
    bool col_on, alpha_on, finished;
    f32 col[4], blend[4];
    u8 hex[4];
    f32 alpha;                // Ground.xC0 (0..255)
} Overlay;

static void ov_start(Overlay *o, const u32 *script)
{
    // ref: grmaterial.c:grMaterial_801C9604
    memset(o, 0, sizeof *o);
    o->w = script;
}

// One frame: true once the script reaches its end command (grLib_801C96E8's "finished").
static bool ov_step(Overlay *o)
{
    if (o->w && o->timer) o->timer--;
    for (int guard = 0; o->w && o->timer == 0 && guard < 256; guard++) {
        if (o->pc >= MELEE_SCRIPT_WORDS) {
            o->w = NULL;
            break;
        }
        u32 word = o->w[o->pc], op = word >> 26, val = word & 0x3FFFFFFu;
        switch (op) {
        case 0: o->w = NULL; break;                                        // Command_00: reset
        case 1: case 11: o->timer += (s32)val, o->pc++; break;             // timers (Command_01, lb_80013BB8)
        case 2: o->timer = (s32)val, o->pc++; break;                       // Command_02
        case 8: o->timer = 0x7FFFFFFF, o->pc++; break;                     // Command_08
        case 10: o->finished = true; goto done;                            // lb_80013BB0: the end
        case 12: o->col_on = false, o->pc++; break;                        // lb_80013BE4
        case 13: case 14: case 15: o->pc += 2; break;                      // the fighter light's (unused here)
        case 16: case 17: case 9: o->pc++; break;
        case 18:                                                           // lb_80014014: a colour
            o->col_on = true;
            o->pc++;
            for (int k = 0; k < 4; k++) {
                o->hex[k] = (u8)(o->w[o->pc] >> (24 - 8 * k));
                o->col[k] = o->hex[k];
                o->blend[k] = 0.0F;
            }
            o->pc++;
            break;
        case 19: {                                                         // lb_800140F8: a blend over time
            f32 f = (f32)val;
            o->pc++;
            for (int k = 0; k < 4 && o->pc < MELEE_SCRIPT_WORDS; k++)
                o->blend[k] = ((0.5F + (f32)(u8)(o->w[o->pc] >> (24 - 8 * k))) - o->hex[k]) / (f > 0.0F ? f : 1.0F);
            o->pc++;
            break;
        }
        case 20: o->col_on = false, o->pc++; break;                        // lb_80014234
        case 21:                                                           // grMaterial_801C9490: the fade alpha
            o->alpha = (f32)((word >> 18) & 0xFF);
            o->alpha_on = true;
            o->pc++;
            break;
        default: o->w = NULL; break;                                       // loops, jumps: not copied
        }
    }
done:
    if (o->col_on)
        for (int k = 0; k < 4; k++) {
            o->col[k] += o->blend[k];
            o->hex[k] = (u8)o->col[k];
        }
    return o->finished;
}

typedef struct GRt {
    bool exists, hide_all;
    HsdAnimSlot *slot;        // [njoints]
    HsdJointBase base;        // [njoints] what each joint held when its animation was requested
    Overlay ov;
    bool probed;              // which joints the sim moves (melee_ground_gobj_mtx), found once
    u16 *moved;
    u32 nmoved;
    Vec3 root_t;              // the wrapper joint's translation (Fountain of Dreams' columns)
    bool scale_child;         // Fountain of Dreams' columns: the model root's scale from the height
    f32 child_sx, child_sy;
    s8 coll;                  // Poke Floats: a balloon model's collision joint (-1 not one)
    s16 fl_set;               // Kongo Jungle: the float's set as last drawn, and its start
    u32 fl_t0;
} GRt;

enum { FD_LV = 5 };

struct MeleeStageRt {
    s32 clock;                // the stage frame last stepped to (-1: before the start)
    u32 rng;
    s32 go;                   // the stage frame GO came at (-1: not yet seen)
    bool saw_hold;
    GRt g[MELEE_STAGE_GOBJS];
    bool fog_on;
    f32 fog_cur[3];           // the fog / background colour now, and its fade (grLast_8021C40C / 8021C500)
    f32 fog_tgt[3], fog_frames;
    bool fog_done;
    union {
        struct { s32 phase; f32 timer; bool may_advance; s32 lv[6]; } fd;
        struct { s32 state, timer, curr, prev; } bf;
        struct { s32 cycle, state, blink, timer, entry, facing; } dl;   // Whispy: Ground.u.oldpupupu xC4..xD8
        struct { s32 cur, next, t; } pu;   // Poke Floats' sky: Ground.u.pura xC4, xC6, xC8
        struct { s32 kind, start; } ps;    // Pokemon Stadium's screen: the form its last change showed, the frame (kind 0: none)
    } u;
    // Poke Floats: GObj 4's joints 1..26 this frame (local SRT, hidden), the balloons' roots
    Vec3 pu_t[27], pu_r[27], pu_s[27];
    u8 pu_hid[27];
    bool iz_ready;            // Fountain of Dreams' columns placed
    s32 dl_side;              // Dream Land: the side the fighters are on from Whispy (1 right), at the last call
    f32 iz_full[2];           // their rest height (grIzumi_801CCBDC: xD8)
    // outputs
    HsdPose pose;
    Mat43 *pal;
    u32 *parts[4], nparts[4];
    RmMtx34 iz_plat[2];       // Fountain of Dreams: GObj 3's platform joints 1 and 2 this frame
    u32 *mat_part, nmat, capmat;
    RmDraw *mat;
    u8 *was_mat[MELEE_STAGE_GOBJS];   // [ndobj] its material was animated last time
    u32 *restore, nrestore;
    MeleeStageFrame fr;
};

static u32 rt_rand(MeleeStageRt *rt, u32 n)
{
    // A presentation-only generator (xorshift), seeded by the match: the stages' HSD_Randi draws
    // (gameplay RNG in the game) are cosmetic here and never touch the sim's.
    u32 x = rt->rng ? rt->rng : 0x9E3779B9u;
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    rt->rng = x;
    return n ? x % n : 0;
}
static s32 rand_range(MeleeStageRt *rt, s32 a, s32 b)   // gr/inlines.h rand_range
{
    if (a > b) return b + (a - b ? (s32)rt_rand(rt, (u32)(a - b)) : 0);
    if (a < b) return a + (b - a ? (s32)rt_rand(rt, (u32)(b - a)) : 0);
    return a;
}

static s32 gobj_index(const MeleeStageModel *m, s32 map_id, s32 nth)
{
    for (u32 i = 0; i < m->ngobj; i++)
        if (m->gobj[i].map_id == map_id && !m->gobj[i].form && nth-- == 0) return (s32)i;
    return -1;
}

// grAnime_801C8138 on a whole map GObj (joint < 0: the model reset to rest first, lb_8000B804, and
// the new animation applied at once, so frame 0 shows at `clock`) / 801C7FF8 on a joint's subtree /
// 801C8098 on one joint (the joints keep what they hold, and HSD_JObjReqAnimByFlags only requests: the
// next frame's HSD_JObjAnimAll shows `start`): the joints play set `set` at `rate`.
static void play(const MeleeStageModel *m, MeleeStageRt *rt, s32 gi, s32 joint, bool subtree, s32 set, f32 start, f32 rate,
                 s32 clock)
{
    if (gi < 0) return;
    const MeleeStageGobj *g = &m->gobj[gi];
    GRt *r = &rt->g[gi];
    u32 j0 = joint < 0 ? 0 : (u32)joint;
    u32 n = joint < 0 ? g->hsd.tree.n : subtree ? hsd_anim_subtree(g->anim, j0) : 1;
    if (joint < 0) {
        hsd_joint_base_rest(&g->hsd, &r->base, 0, g->hsd.tree.n);
    } else {
        // What every joint shows now is what it keeps where its animation has no track (a JObj's
        // values persist; an ancestor's BRANCH track changed its descendants' flags too)
        HsdPose *p = &rt->pose;
        hsd_anim_pose(&g->hsd, g->anim, r->slot, &r->base, (f32)clock, p);
        for (u32 j = 0; j < g->hsd.tree.n; j++) {
            r->base.t[j] = p->t[j], r->base.r[j] = p->r[j], r->base.s[j] = p->s[j];
            r->base.hidden[j] = p->hidden[j];
        }
    }
    f32 t0 = (f32)clock + (joint < 0 ? 0.0F : 1.0F);
    for (u32 j = j0; j < j0 + n && j < g->hsd.tree.n; j++)
        r->slot[j] = (HsdAnimSlot){ (s16)(set < (s32)g->nsets ? set : -1), -1, 3, t0, start, rate };
}
static void play_all(const MeleeStageModel *m, MeleeStageRt *rt, s32 gi, s32 set, s32 clock)
{
    if (gi < 0) return;
    rt->g[gi].exists = true;
    play(m, rt, gi, -1, true, set, 0.0F, 1.0F, clock);
}

// A joint's AObj state: its frame now and whether a non-looping one ended (grAnime_801C83D0) or a
// looping one wrapped this frame (grAnime_801C84A4).
static f32 anim_state(const MeleeStageModel *m, const MeleeStageRt *rt, s32 gi, u32 joint, s32 clock, bool *ended, bool *wrapped)
{
    const MeleeStageGobj *g = &m->gobj[gi];
    const HsdAnimSlot *s = &rt->g[gi].slot[joint];
    if (ended) *ended = true;
    if (wrapped) *wrapped = false;
    if (s->set < 0) return 0.0F;
    f32 end = hsd_anim_end(g->anim, &g->hsd, (u32)s->set, joint, 3);
    bool loop = hsd_anim_loops(g->anim, &g->hsd, (u32)s->set, joint, 3);
    f32 f = hsd_anim_frame(s, end, loop, (f32)clock, ended);
    if (wrapped && loop && end > 0.0F && s->rate > 0.0F) {
        f32 raw = s->start + ((f32)clock - s->t0) * s->rate, prev = raw - s->rate;
        *wrapped = prev >= 0.0F && floorf(raw / end) != floorf(prev / end);
    }
    return f;
}

// grAnime_801C7A94 / 7A04: change the rate, keeping the frame reached.
static void set_rate(const MeleeStageModel *m, MeleeStageRt *rt, s32 gi, u32 joint, bool subtree, f32 rate, s32 clock)
{
    const MeleeStageGobj *g = &m->gobj[gi];
    u32 n = subtree ? hsd_anim_subtree(g->anim, joint) : 1;
    for (u32 j = joint; j < joint + n && j < g->hsd.tree.n; j++) {
        HsdAnimSlot *s = &rt->g[gi].slot[j];
        if (s->set < 0) continue;
        f32 end = hsd_anim_end(g->anim, &g->hsd, (u32)s->set, j, 3);
        bool loop = hsd_anim_loops(g->anim, &g->hsd, (u32)s->set, j, 3);
        f32 f = end > 0.0F ? hsd_anim_frame(s, end, loop, (f32)clock, NULL) : s->start + ((f32)clock - s->t0) * s->rate;
        s->start = f, s->t0 = (f32)clock, s->rate = rate;
    }
}

static void set_loop(const MeleeStageModel *m, MeleeStageRt *rt, s32 gi, u32 joint, bool subtree, s8 loop)
{
    const MeleeStageGobj *g = &m->gobj[gi];
    u32 n = subtree ? hsd_anim_subtree(g->anim, joint) : 1;
    for (u32 j = joint; j < joint + n && j < g->hsd.tree.n; j++) rt->g[gi].slot[j].loop = loop;
}

static void destroy(const MeleeStageModel *m, MeleeStageRt *rt, s32 gi)
{
    if (gi < 0) return;
    GRt *r = &rt->g[gi];
    r->exists = false;
    r->hide_all = false;
    memset(&r->ov, 0, sizeof r->ov);
    for (u32 j = 0; j < m->gobj[gi].hsd.tree.n; j++) r->slot[j] = (HsdAnimSlot){ -1, -1, 3, 0, 0, 1 };
    hsd_joint_base_rest(&m->gobj[gi].hsd, &r->base, 0, m->gobj[gi].hsd.tree.n);
}

static void fog_fade(MeleeStageRt *rt, const u8 *rgb, f32 frames)
{
    // ref: grlast.c:grLast_8021C40C
    for (int k = 0; k < 3; k++) rt->fog_tgt[k] = rgb[k];
    rt->fog_frames = frames;
    rt->fog_done = false;
}

static void fog_step(MeleeStageRt *rt)
{
    // ref: grlast.c:grLast_8021C500
    if (rt->fog_done) return;
    rt->fog_frames -= 1.0F;
    if (rt->fog_frames > 0.0F) {
        for (int k = 0; k < 3; k++) rt->fog_cur[k] += (rt->fog_tgt[k] - rt->fog_cur[k]) / rt->fog_frames;
    } else {
        for (int k = 0; k < 3; k++) rt->fog_cur[k] = rt->fog_tgt[k];
        rt->fog_done = true;
    }
}

// --- Final Destination (gr/grlast.c) ---

// grNLa_803E8010: each background piece's map id, the joint its phase animations play on, the joint
// whose subtree plays its continuous animation (-1 none) and that animation's set
static const s16 kFdLv[6][4] = { { 4, 1, 2, 0 }, { 5, 1, 2, 4 }, { 6, 1, 2, 6 }, { 7, 1, 2, 8 }, { 8, 1, 2, 10 }, { 9, 0, -1, 0 } };

static void fd_anime(const MeleeStageModel *m, MeleeStageRt *rt, s32 gi, int i, int n, s32 clock)
{
    // ref: grlast.c do_anime
    if (kFdLv[i][2] != -1) {
        play(m, rt, gi, kFdLv[i][1], false, n, 0.0F, 1.0F, clock);
        set_loop(m, rt, gi, (u32)kFdLv[i][1], false, 0);
    } else {
        play(m, rt, gi, kFdLv[i][1], true, n, 0.0F, 1.0F, clock);
    }
}

static void fd_create(const MeleeStageModel *m, MeleeStageRt *rt, int i, s32 clock, s32 script)
{
    s32 gi = gobj_index(m, kFdLv[i][0], 0);
    rt->u.fd.lv[i] = gi;
    if (gi < 0) return;
    destroy(m, rt, gi);
    rt->g[gi].exists = true;
    if (kFdLv[i][2] != -1) play(m, rt, gi, kFdLv[i][2], true, kFdLv[i][3], 0.0F, 1.0F, clock);
    fd_anime(m, rt, gi, i, 0, clock);
    if (script >= 0 && m->script[script]) {
        ov_start(&rt->g[gi].ov, m->script[script]);
        ov_step(&rt->g[gi].ov);
    }
}

static void fd_enter(const MeleeStageModel *m, MeleeStageRt *rt, int phase, s32 clock)
{
    // ref: grlast.c:grLast_8021B920
    rt->u.fd.timer = 0.0F;
    rt->u.fd.phase = phase;
    static const u8 k10[3] = { 0xAA, 0xCA, 0xFF }, k13[3] = { 0xC8, 0xC8, 0xC8 }, k0[3] = { 0, 0, 0 };
    switch (phase) {
    case 1:
        for (int i = 0; i < 5; i++)
            if (rt->u.fd.lv[i] < 0 || !rt->g[rt->u.fd.lv[i]].exists) fd_create(m, rt, i, clock, -1);
        play(m, rt, gobj_index(m, 4, 0), 0x10, false, 0, 0.0F, 1.0F, clock);
        rt->u.fd.may_advance = false;
        break;
    case 2:
        for (int i = 0; i < 5; i++) fd_anime(m, rt, rt->u.fd.lv[i], i, 1, clock);
        if (gobj_index(m, 4, 0) >= 0) set_rate(m, rt, gobj_index(m, 4, 0), 0x10, false, 0.0F, clock);
        rt->u.fd.may_advance = true;
        break;
    case 3: case 4: case 5: case 6: case 7: case 8: case 9: case 11: case 12: {
        static const s8 set[13] = { 0, 0, 0, 2, 3, 4, 5, 6, 7, 8, 0, 9, 10 };
        for (int i = 0; i < 5; i++) fd_anime(m, rt, rt->u.fd.lv[i], i, set[phase], clock);
        rt->u.fd.may_advance = phase == 3 || phase == 4 || phase == 6 || phase == 8 || phase == 11;
        break;
    }
    case 10:
        fog_fade(rt, k10, 120.0F);
        if (rt->u.fd.lv[3] >= 0) set_rate(m, rt, rt->u.fd.lv[3], 5, false, 0.0F, clock);
        rt->u.fd.may_advance = true;
        break;
    case 13:
        fog_fade(rt, k13, 120.0F);
        for (int i = 0; i < 5; i++) {
            s32 gi = rt->u.fd.lv[i];
            if (gi < 0 || !m->script[0]) continue;
            ov_start(&rt->g[gi].ov, m->script[0]);
            ov_step(&rt->g[gi].ov);
        }
        rt->u.fd.may_advance = true;
        break;
    case 14:
        fog_fade(rt, k0, 60.0F);
        for (int i = 0; i < 5; i++) destroy(m, rt, rt->u.fd.lv[i]);
        fd_create(m, rt, 5, clock, 1);
        rt->fog_on = false;
        rt->u.fd.may_advance = true;
        break;
    case 15: rt->u.fd.may_advance = false; break;
    case 16:
        fog_fade(rt, k0, 60.0F);
        if (rt->u.fd.lv[5] >= 0 && m->script[2]) {
            ov_start(&rt->g[rt->u.fd.lv[5]].ov, m->script[2]);
            ov_step(&rt->g[rt->u.fd.lv[5]].ov);
        }
        rt->u.fd.may_advance = true;
        break;
    case 17:
        for (int i = 0; i < 5; i++) fd_create(m, rt, i, clock, 3);
        destroy(m, rt, rt->u.fd.lv[5]);
        rt->fog_on = true;
        rt->u.fd.may_advance = true;
        break;
    default: break;
    }
}

static bool fd_all_ended(const MeleeStageModel *m, MeleeStageRt *rt, s32 clock)
{
    for (int i = 0; i < 5; i++) {
        s32 gi = rt->u.fd.lv[i];
        bool ended = true;
        if (gi >= 0 && rt->g[gi].exists) anim_state(m, rt, gi, (u32)kFdLv[i][1], clock, &ended, NULL);
        if (!ended) return false;
    }
    return true;
}

static void fd_step(const MeleeStageModel *m, MeleeStageRt *rt, s32 clock)
{
    // ref: grlast.c:grLast_8021AAB0 (after GO: grLast_8021A9AC clears xC4_b0), 8021B2E8, 8021B5C4
    if (rt->go < 0 || clock <= rt->go) return;
    if (rt->u.fd.timer > 1800.0F) rt->u.fd.may_advance = true;
    rt->u.fd.timer += 1.0F;
    if (rt->u.fd.phase == 15 && rt->fog_done) {
        u8 c[3];
        do {
            for (int k = 0; k < 3; k++) c[k] = (u8)(rt_rand(rt, 2) * 0x1E);
        } while ((c[0] == 0x1E && c[1] == 0x1E && c[2] == 0x1E) ||
                 (c[0] == (u8)rt->fog_cur[0] && c[1] == (u8)rt->fog_cur[1]));   // the game compares g twice, never b
        fog_fade(rt, c, (f32)(rt_rand(rt, 0x3C) + 0x3C));
    }
    fog_step(rt);
    if (!rt->u.fd.may_advance) return;
    int next = 0;
    GRt *lv5 = rt->u.fd.lv[5] >= 0 ? &rt->g[rt->u.fd.lv[5]] : NULL;
    GRt *lv4 = rt->u.fd.lv[4] >= 0 ? &rt->g[rt->u.fd.lv[4]] : NULL;
    GRt *lv0 = rt->u.fd.lv[0] >= 0 ? &rt->g[rt->u.fd.lv[0]] : NULL;
    switch (rt->u.fd.phase) {
    case 1: next = 2; break;
    case 2: case 4: case 6: case 8: case 11: if (fd_all_ended(m, rt, clock)) next = rt->u.fd.phase + 1; break;
    case 3: case 5: case 7: case 12: next = rt->u.fd.phase + 1; break;
    case 9: {
        s32 gi = rt->u.fd.lv[3];
        if (gi >= 0 && (s32)anim_state(m, rt, gi, (u32)kFdLv[3][2], clock, NULL, NULL) == 100) next = 10;
        break;
    }
    case 10: {
        bool wrapped = false;
        if (rt->u.fd.lv[3] >= 0) anim_state(m, rt, rt->u.fd.lv[3], (u32)kFdLv[3][2], clock, NULL, &wrapped);
        if (wrapped) next = 11;
        break;
    }
    case 13: if (rt->fog_done && lv4 && lv4->ov.finished) next = 14; break;
    case 14: if (lv5 && lv5->ov.finished) next = 15; break;
    case 15: next = 16; break;
    case 16: if (rt->fog_done && lv5 && lv5->ov.finished) next = 17; break;
    case 17: if (lv0 && lv0->ov.finished) next = 1; break;
    default: break;
    }
    if (next) fd_enter(m, rt, next, clock);
}

// --- Battlefield (gr/grbattle.c) ---

static void bf_step(const MeleeStageModel *m, MeleeStageRt *rt, s32 clock)
{
    // ref: grbattle.c:grBattle_BG_Callback2 (the transition GObj 3's proc)
    s32 g3 = gobj_index(m, 3, 0);
    if (g3 < 0) return;
    static const s16 kBg[3] = { 1, 2, 4 };
    switch (rt->u.bf.state) {
    case 0:
        if (rt->u.bf.timer-- < 0) {
            rt->u.bf.state = 1;
            play_all(m, rt, g3, 0, clock);
        }
        break;
    case 1: {
        rt->g[g3].hide_all = false;
        bool ended;
        anim_state(m, rt, g3, 0, clock, &ended, NULL);
        if (!ended) break;
        rt->u.bf.prev = rt->u.bf.curr;
        s16 next;
        do next = kBg[rt_rand(rt, 3)];
        while (next == rt->u.bf.prev);
        rt->u.bf.curr = next;
        s32 gp = gobj_index(m, rt->u.bf.prev, 0), gc = gobj_index(m, next, 0);
        if (gp >= 0 && m->script[1]) {
            ov_start(&rt->g[gp].ov, m->script[1]);
            ov_step(&rt->g[gp].ov);
        }
        if (gc >= 0) {
            destroy(m, rt, gc);
            play_all(m, rt, gc, 0, clock);
            if (m->script[0]) {
                ov_start(&rt->g[gc].ov, m->script[0]);
                ov_step(&rt->g[gc].ov);
            }
        }
        rt->u.bf.state = 2;
        break;
    }
    case 2: {
        s32 gp = gobj_index(m, rt->u.bf.prev, 0);
        if (gp < 0 || rt->g[gp].ov.finished) {
            destroy(m, rt, gp);
            rt->g[g3].hide_all = true;
            rt->u.bf.state = 0;
            rt->u.bf.timer = (s32)rt_rand(rt, 1200) + 2400;
        }
        break;
    }
    default: break;
    }
}

// --- the stages' init (their OnInit and each GObj's on_init) ---

static s32 yaku_i32(const MeleeStageModel *m, u32 off) { return (s32)be_u32(m->yaku + off); }
static f32 yaku_f32(const MeleeStageModel *m, u32 off) { return be_f32(m->yaku + off); }

static void stage_init(const MeleeStageModel *m, MeleeStageRt *rt)
{
    for (u32 i = 0; i < m->ngobj; i++) destroy(m, rt, (s32)i);
    rt->fog_on = m->has_fog;
    for (int k = 0; k < 3; k++) rt->fog_cur[k] = m->has_fog ? m->fog.col[k] : 0.0F;
    rt->fog_done = true;
    memset(&rt->u, 0, sizeof rt->u);
    const char *name = melee_stage_name(m->index);
    if (!name) return;
    if (!strcmp(name, "last")) {
        // grLast_OnInit: 0..3 play set 0 (3's init enters phase 1: the background pieces)
        for (s32 id = 0; id < 4; id++) play_all(m, rt, gobj_index(m, id, 0), 0, 0);
        for (int i = 0; i < 6; i++) rt->u.fd.lv[i] = -1;
        fd_enter(m, rt, 1, 0);
    } else if (!strcmp(name, "battle")) {
        play_all(m, rt, gobj_index(m, 0, 0), 0, 0);
        s32 g3 = gobj_index(m, 3, 0);
        if (g3 >= 0) rt->g[g3].exists = rt->g[g3].hide_all = true;
        play_all(m, rt, gobj_index(m, 1, 0), 0, 0);
        play_all(m, rt, gobj_index(m, 6, 0), 0, 0);
        rt->u.bf.state = 0;
        rt->u.bf.timer = (s32)rt_rand(rt, 1200) + 2400;
        rt->u.bf.curr = 1;
    } else if (!strcmp(name, "story")) {
        s32 g0 = gobj_index(m, 0, 0), g3 = gobj_index(m, 3, 0);
        if (g0 >= 0) rt->g[g0].exists = true;   // no animation (NULL callbacks)
        play_all(m, rt, gobj_index(m, 1, 0), 0, 0);
        if (g3 >= 0) {
            rt->g[g3].exists = true;
            play(m, rt, g3, 0, true, 0, 0.0F, 1.0F, 0);   // grStory_801E3234
            play(m, rt, g3, 5, true, 1, 0.0F, 1.0F, 0);
        }
        play_all(m, rt, gobj_index(m, 2, 0), 0, 0);
    } else if (!strcmp(name, "izumi")) {
        play_all(m, rt, gobj_index(m, 0, 0), 0, 0);
        play_all(m, rt, gobj_index(m, 1, 0), 0, 0);
        play_all(m, rt, gobj_index(m, 3, 0), 0, 0);
        for (int i = 0; i < 2; i++) {
            s32 gi = gobj_index(m, 4, i);
            if (gi < 0) continue;
            rt->g[gi].exists = true;
            play(m, rt, gi, 0, true, 0, 0.0F, 1.0F, 0);
        }
        play_all(m, rt, gobj_index(m, 2, 0), 0, 0);   // grIzumi_801CCA64
        s32 gs_star = gobj_index(m, MELEE_STAR_MAP_ID, 0);   // grIzumi_801CCB18: the star field, no animation
        if (gs_star >= 0) rt->g[gs_star].exists = true;
    } else if (!strcmp(name, "pstadium")) {
        s32 g0 = gobj_index(m, 0, 0), g1 = gobj_index(m, 1, 0);
        if (g0 >= 0) rt->g[g0].exists = true;
        if (g1 >= 0) {
            play_all(m, rt, g1, 0, 0);   // grStadium_801D1290: looped
            set_loop(m, rt, g1, 0, true, 1);
        }
        play_all(m, rt, gobj_index(m, 2, 0), 0, 0);
        play_all(m, rt, gobj_index(m, 5, 0), 0, 0);
        for (u32 i = 0; i < m->ngobj; i++)
            if (m->gobj[i].form) play_all(m, rt, (s32)i, 0, 0);   // shown while the sim has them
    } else if (!strcmp(name, "oldpupupu")) {
        static const s8 ids[] = { 0, 3, 7, 5, 4, 1 };
        for (int i = 0; i < 6; i++) play_all(m, rt, gobj_index(m, ids[i], 0), 0, 0);
        s32 g6 = gobj_index(m, 6, 0);
        if (g6 >= 0) rt->g[g6].exists = true;
        // grOldPupupu_8021119C: Whispy faces right, idle for x8..xC frames
        rt->u.dl.cycle = rt->u.dl.state = rt->u.dl.blink = 0;
        rt->u.dl.timer = rand_range(rt, yaku_i32(m, 0xC), yaku_i32(m, 0x8));
        rt->u.dl.entry = 1;
        rt->u.dl.facing = 1;
    } else if (!strcmp(name, "kongo")) {
        // GObj 0 has no callbacks; 3, 4, 6 and the bridge play set 0; the floats exist as the sim says
        s32 g0 = gobj_index(m, 0, 0);
        if (g0 >= 0) rt->g[g0].exists = true;
        static const s8 ids[] = { 10, 3, 6, 4 };
        for (int i = 0; i < 4; i++) play_all(m, rt, gobj_index(m, ids[i], 0), 0, 0);
        for (u32 i = 0; i < m->ngobj; i++) rt->g[i].fl_set = -2;
    } else if (!strcmp(name, "pura")) {
        play_all(m, rt, gobj_index(m, 0, 0), 0, 0);
        play_all(m, rt, gobj_index(m, 1, 0), 0, 0);
        s32 g4 = gobj_index(m, 4, 0);
        if (g4 >= 0) {
            play_all(m, rt, g4, 0, 0);
            // grPura_802125F0: the balloons' joints scale uniformly (their X)
            for (u32 j = 1; j < 27 && j < m->gobj[g4].hsd.tree.n; j++) rt->g[g4].base.s[j].y = rt->g[g4].base.s[j].z = rt->g[g4].base.s[j].x;
        }
        for (u32 i = 0; i < m->ngobj; i++) rt->g[i].coll = -1;
        for (u32 k = 0; k < SM_ARRAY_COUNT(kPuraBalloon); k++) {
            s32 nth = 0;   // GObj 13's three copies
            for (u32 q = 0; q < k; q++) nth += kPuraBalloon[q][0] == kPuraBalloon[k][0];
            s32 gi = gobj_index(m, kPuraBalloon[k][0], nth);
            if (gi < 0) continue;
            play_all(m, rt, gi, 0, 0);
            rt->g[gi].coll = kPuraBalloon[k][1];
            if (m->gobj[gi].hsd.tree.n) rt->g[gi].base.t[0] = (Vec3){ 0, 0, 0 };   // its first joint at the root
        }
        // stageGObj1_OnInit: the sky's colour, and the next one it fades to
        rt->u.pu.cur = (s32)rt_rand(rt, 4);
        do rt->u.pu.next = (s32)rt_rand(rt, 4);
        while (rt->u.pu.next == rt->u.pu.cur);
        rt->u.pu.t = 0;
        rt->fog_on = m->has_fog;
        for (int k = 0; k < 3; k++) rt->fog_cur[k] = kPuraSky[rt->u.pu.cur][k];
    } else {
        for (u32 i = 0; i < m->ngobj; i++) play_all(m, rt, (s32)i, 0, 0);
        if (!strcmp(name, "garden"))
            for (u32 i = 0; i < m->ngobj; i++) rt->g[i].fl_set = -2;
    }
}

// Poke Floats' sky (stageGObj1_GObjProc): 3600 frames from one colour to the next, then another
static void pu_sky(MeleeStageRt *rt)
{
    if (rt->u.pu.t < 3600) {
        f32 t = (f32)rt->u.pu.t / 3600.0F;
        rt->u.pu.t++;
        for (int k = 0; k < 3; k++) {
            f32 a = kPuraSky[rt->u.pu.cur][k], b = kPuraSky[rt->u.pu.next][k];
            rt->fog_cur[k] = (f32)(u8)(s8)(t * (b - a) + a);
        }
        return;
    }
    rt->u.pu.cur = rt->u.pu.next;
    do rt->u.pu.next = (s32)rt_rand(rt, 4);
    while (rt->u.pu.next == rt->u.pu.cur);
    rt->u.pu.t = 0;
}

// --- Dream Land (gr/groldpupupu.c): Whispy Woods ---


// grOp_804D48C8 / 48D0 / 48D8 / 48E0: the idle (blink), blow and turn animation sets by facing, and
// the leaves' set (GObj 6) for a blow
static const s8 kWhispyIdle[2] = { 4, 0 }, kWhispyBlow[2] = { 5, 1 }, kWhispyTurn[2] = { 2, 3 }, kLeaves[2] = { 1, 0 };

static void dl_play(const MeleeStageModel *m, MeleeStageRt *rt, s32 set, s32 clock)
{
    play_all(m, rt, gobj_index(m, 7, 0), set, clock);
}

static void dl_advance(MeleeStageRt *rt)
{
    // ref: groldpupupu.c grOldPupupu_Advance: states 0 -> 1 -> 2 -> 0 (grOp_803E67D8)
    if (++rt->u.dl.cycle >= 3) rt->u.dl.cycle = 0;
    rt->u.dl.state = rt->u.dl.cycle;
    rt->u.dl.entry = 1;
}

static void dl_step(const MeleeStageModel *m, MeleeStageRt *rt, s32 clock)
{
    // ref: groldpupupu.c:grOldPupupu_802113E0 (Whispy's proc)
    s32 g7 = gobj_index(m, 7, 0);
    if (g7 < 0) return;
    bool ended;
    switch (rt->u.dl.state) {
    case 0:   // idle: blink every x2C..x30 frames, x8..xC frames in all
        if (rt->u.dl.entry) {
            rt->u.dl.entry = 0;
            rt->u.dl.timer = rand_range(rt, yaku_i32(m, 0xC), yaku_i32(m, 0x8));
            dl_play(m, rt, kWhispyIdle[rt->u.dl.facing & 1], clock);
            rt->u.dl.blink = rand_range(rt, (s32)yaku_f32(m, 0x30), (s32)yaku_f32(m, 0x2C));
        }
        rt->u.dl.timer--;
        anim_state(m, rt, g7, 0, clock, &ended, NULL);
        if (!ended) break;
        if (rt->u.dl.timer > 0) {
            if (--rt->u.dl.blink <= 0) {
                dl_play(m, rt, kWhispyIdle[rt->u.dl.facing & 1], clock);
                rt->u.dl.blink = rand_range(rt, (s32)yaku_f32(m, 0x30), (s32)yaku_f32(m, 0x2C));
            }
            break;
        }
        dl_advance(rt);
        break;
    case 1:   // turn toward the fighters (ftLib_GetOpponentsDir), or straight into the blow
        if (rt->u.dl.entry) {
            s32 side = rt->dl_side;
            rt->u.dl.entry = 0;
            rt->u.dl.timer = 0;
            if (rt->u.dl.facing == side) {
                rt->u.dl.state = 2;
                dl_play(m, rt, kWhispyBlow[rt->u.dl.facing & 1], clock);
                dl_advance(rt);
                rt->u.dl.entry = 0;   // the blow's entry already ran above (xD4 cleared by the caller's order)
                play_all(m, rt, gobj_index(m, 6, 0), kLeaves[rt->u.dl.facing & 1], clock);
                break;
            }
            rt->u.dl.facing = side;
            dl_play(m, rt, kWhispyTurn[rt->u.dl.facing & 1], clock);
        }
        anim_state(m, rt, g7, 0, clock, &ended, NULL);
        if (rt->u.dl.state == 1 && ended) dl_advance(rt);
        break;
    case 2:   // blow (the wind itself is the sim's: melee.oldpupupu.wind)
        if (rt->u.dl.entry) {
            rt->u.dl.entry = 0;
            rt->u.dl.timer = 0;
            dl_play(m, rt, kWhispyBlow[rt->u.dl.facing & 1], clock);
            play_all(m, rt, gobj_index(m, 6, 0), kLeaves[rt->u.dl.facing & 1], clock);   // grOldPupupu_80211C1C
        }
        anim_state(m, rt, g7, 0, clock, &ended, NULL);
        if (!ended) rt->u.dl.timer++;
        else dl_advance(rt);
        break;
    default: break;
    }
}

static void stage_step(const MeleeStageModel *m, MeleeStageRt *rt, s32 clock)
{
    // priority 1 (Ground_801C1CD0): the overlays; then the stages' logic (priority 4)
    for (u32 i = 0; i < m->ngobj; i++)
        if (rt->g[i].exists && rt->g[i].ov.w) ov_step(&rt->g[i].ov);
    const char *name = melee_stage_name(m->index);
    if (!name) return;
    if (!strcmp(name, "last")) fd_step(m, rt, clock);
    else if (!strcmp(name, "battle")) bf_step(m, rt, clock);
    else if (!strcmp(name, "oldpupupu")) dl_step(m, rt, clock);
    else if (!strcmp(name, "pura")) pu_sky(rt);
}

MeleeStageRt *melee_stage_rt_create(const MeleeStageModel *m)
{
    MeleeStageRt *rt = calloc(1, sizeof *rt);
    u32 maxj = 1;
    for (u32 i = 0; i < m->ngobj; i++) {
        u32 n = m->gobj[i].hsd.tree.n;
        rt->g[i].slot = calloc(n ? n : 1, sizeof *rt->g[i].slot);
        HsdJointBase *b = &rt->g[i].base;
        b->t = calloc(n ? n : 1, sizeof *b->t);
        b->r = calloc(n ? n : 1, sizeof *b->r);
        b->s = calloc(n ? n : 1, sizeof *b->s);
        b->hidden = calloc(n ? n : 1, 1);
        rt->was_mat[i] = calloc(m->gobj[i].hsd.ndobj ? m->gobj[i].hsd.ndobj : 1, 1);
        if (n > maxj) maxj = n;
    }
    hsd_pose_init(&rt->pose, maxj);
    rt->pal = calloc(m->nslots ? m->nslots : 1, sizeof *rt->pal);
    for (int p = 0; p < 4; p++) rt->parts[p] = calloc(m->rm.np ? m->rm.np : 1, sizeof *rt->parts[p]);
    rt->restore = calloc(m->rm.np ? m->rm.np : 1, sizeof *rt->restore);
    rt->clock = -1;
    rt->go = -1;
    return rt;
}

void melee_stage_rt_free(MeleeStageRt *rt)
{
    if (!rt) return;
    for (int i = 0; i < MELEE_STAGE_GOBJS; i++) {
        free(rt->g[i].slot);
        free(rt->g[i].moved);
        free(rt->g[i].base.t);
        free(rt->g[i].base.r);
        free(rt->g[i].base.s);
        free(rt->g[i].base.hidden);
        free(rt->was_mat[i]);
    }
    free(rt->restore);
    hsd_pose_free(&rt->pose);
    free(rt->pal);
    for (int p = 0; p < 4; p++) free(rt->parts[p]);
    free(rt->mat_part);
    free(rt->mat);
    free(rt);
}

// Pokemon Stadium's screen (map GObj 1): its joints 2..9 are coplanar pictures, one shown at a time
// (grStadium_801D1EF8 hides the others by the mask grStadium_801D2528 sets). Joint 2 is the live picture
// (the render targets: text, the fighters' close-ups; the blank image here), the others the forms'
// icons, which a change of form shows (grStadium_801D4548 state 2: neutral 5 -> joint 6, fire 3 -> 3,
// grass 4 -> 4, water 9 -> 9, rock 6 -> 7) for yakumono x28 frames; after that the screen's random
// programme (grStadium_801D2A60) picks the fighters' camera, the stage camera or the text (all joint 2:
// with this stage's weights the programme never picks joint 8's 15). An eliminated fighter's page
// (grStadium_801D3B4C) cuts an icon short in the game; not here.
static s32 ps_screen_joint(const MeleeStageModel *m, MeleeStageRt *rt, const MeleeGrState *gs, s32 clock)
{
    if (gs && gs->u.ps.state == 3) {
        // state 3's timer counts the frames since state 2 (the change's frame)
        rt->u.ps.kind = gs->u.ps.kind;
        rt->u.ps.start = clock - gs->u.ps.timer;
    }
    if (!rt->u.ps.kind || clock - rt->u.ps.start > yaku_i32(m, 0x28)) return 2;
    switch (rt->u.ps.kind) {
    case 5: return 6;
    case 3: return 3;
    case 4: return 4;
    case 9: return 9;
    case 6: return 7;
    default: return 2;
    }
}

static void mtx34_mul(const RmMtx34 *a, const RmMtx34 *b, RmMtx34 *out)
{
    RmMtx34 r;
    for (int i = 0; i < 3; i++)
        for (int c = 0; c < 4; c++)
            r.m[i][c] = a->m[i][0] * b->m[0][c] + a->m[i][1] * b->m[1][c] + a->m[i][2] * b->m[2][c] + (c == 3 ? a->m[i][3] : 0.0F);
    *out = r;
}

static void mtx34_inverse(const RmMtx34 *src, RmMtx34 *dst)
{
    MeleeMtx s, d;
    memcpy(s.m, src->m, sizeof s.m);
    mskel_mtx_inverse(&s, &d);
    memcpy(dst->m, d.m, sizeof d.m);
}

// Fountain of Dreams: each water column's GObj stands where GObj 3's joint 4 / 6 is (its wrapper
// translated there, grIzumi_801CBE64), and its rest height is its joint 2's (grIzumi_801CCBDC).
static void iz_setup(const MeleeStageModel *m, MeleeStageRt *rt)
{
    rt->iz_ready = true;
    s32 g3 = gobj_index(m, 3, 0);
    if (g3 < 0) return;
    const MeleeStageGobj *g = &m->gobj[g3];
    HsdPose *p = &rt->pose;
    hsd_anim_pose(&g->hsd, g->anim, rt->g[g3].slot, &rt->g[g3].base, 0.0F, p);
    hsd_pose_world(&g->hsd, p, (Vec3){ 0, 0, 0 }, m->scale);
    for (int k = 0; k < 2; k++) {
        s32 gi = gobj_index(m, 4, k);
        u32 j = k ? 6u : 4u;
        if (gi < 0 || j >= g->hsd.tree.n) continue;
        rt->g[gi].root_t = (Vec3){ p->world[j].m[0][3], p->world[j].m[1][3], p->world[j].m[2][3] };
        const MeleeStageGobj *c = &m->gobj[gi];
        hsd_anim_pose(&c->hsd, c->anim, NULL, NULL, 0.0F, p);
        hsd_pose_world(&c->hsd, p, (Vec3){ 0, 0, 0 }, 1.0F);
        rt->iz_full[k] = c->hsd.tree.n > 2 ? p->world[2].m[1][3] : 45.0F;
    }
}

static void push_mat(MeleeStageRt *rt, u32 part, const RmDraw *d)
{
    if (rt->nmat == rt->capmat) {
        rt->capmat = rt->capmat ? rt->capmat * 2 : 64;
        rt->mat_part = realloc(rt->mat_part, sizeof *rt->mat_part * rt->capmat);
        rt->mat = realloc(rt->mat, sizeof *rt->mat * rt->capmat);
    }
    rt->mat_part[rt->nmat] = part;
    rt->mat[rt->nmat++] = *d;
}

// The stage's logic brought to the World's clock (see melee_stage_rt_observe). Returns the clock.
static s32 rt_advance(MeleeStageRt *rt, const MeleeStageModel *m, const World *w)
{
    const MeleeGrState *gs = w ? melee_ground_c(w) : NULL;
    // The stage clock: frames since the stage was set up (MeleeGrState.frame, which the stages without
    // logic leave at 0: there the World's tick, which runs with it)
    s32 clock = gs && gs->frame ? (s32)gs->frame : w ? (s32)w->tick : 0;
    // GO as the World shows it: a harness replaying the game's countdown holds the stage until
    // then (melee_ground_hold); normal play has no hold, and GO is the start
    if (gs && gs->hold) rt->saw_hold = true;
    else if (gs && rt->go < 0) rt->go = rt->saw_hold ? clock : 0;
    if (!gs) rt->go = -1;
    if (clock < rt->clock || rt->clock < 0) {
        rt->rng = 0x2545F491u ^ (w ? w->rules.seed : 0u) ^ ((u32)m->index * 0x9E3779B9u);
        stage_init(m, rt);
        rt->clock = 0;
    }
    if (w) {
        // Whispy turns toward the fighters (ftLib_GetOpponentsDir from his GObj's translation, the
        // stage's origin); the World at hand stands in for the frames replayed in between
        s32 right = 0, left = 0;
        for (s32 i = 0; i < w->nentities; i++)
            if (w->entities[i].kind == SM_KIND_FIGHTER) {
                if (w->entities[i].posture.pos.x >= 0.0F) right++;
                else left++;
            }
        rt->dl_side = right >= left ? 1 : 0;
    }
    for (s32 c = rt->clock + 1; c <= clock; c++) stage_step(m, rt, c);
    rt->clock = clock;
    return clock;
}

void melee_stage_rt_observe(MeleeStageRt *rt, const MeleeStageModel *m, const World *w) { rt_advance(rt, m, w); }

const MeleeStageFrame *melee_stage_rt_eval(MeleeStageRt *rt, const MeleeStageModel *m, const World *w)
{
    const MeleeGrState *gs = w ? melee_ground_c(w) : NULL;
    s32 clock = rt_advance(rt, m, w);

    rt->nmat = 0;
    rt->nrestore = 0;
    for (int p = 0; p < 4; p++) rt->nparts[p] = 0;
    bool moves = w && gs;
    bool izumi = !strcmp(melee_stage_name(m->index), "izumi");
    bool kongo = !strcmp(melee_stage_name(m->index), "kongo"), pura = !strcmp(melee_stage_name(m->index), "pura");
    bool corneria = !strcmp(melee_stage_name(m->index), "corneria"), garden = !strcmp(melee_stage_name(m->index), "garden");
    bool pstadium = !strcmp(melee_stage_name(m->index), "pstadium");
    if (izumi && !rt->iz_ready) iz_setup(m, rt);
    s32 ps_joint = pstadium ? ps_screen_joint(m, rt, gs, clock) : -1;
    // Kongo Jungle's floats: as the sim has them (each GObj's newest)
    MeleeGrFloat fl[MELEE_KG_FLOATS];
    s32 nfl = kongo && w ? melee_ground_floats(w, fl, MELEE_KG_FLOATS) : 0;
    for (u32 i = 0; kongo && i < m->ngobj; i++) {
        s32 id = m->gobj[i].map_id;
        if (id != 1 && id != 2 && (id < 7 || id > 9)) continue;
        const MeleeGrFloat *f = NULL;
        for (s32 k = 0; k < nfl; k++)
            if (fl[k].map == id && (!f || fl[k].t0 > f->t0)) f = &fl[k];
        GRt *r = &rt->g[i];
        if (!f) {
            if (r->exists) destroy(m, rt, (s32)i);
            r->fl_set = -2;
            continue;
        }
        s16 set = f->set < 0 ? 0 : f->set;
        if (!r->exists || r->fl_set != set || r->fl_t0 != f->t0) {
            // grAnime_801C8138 at the float's start (set 0) or when it sinks (set 1)
            r->exists = true;
            hsd_joint_base_rest(&m->gobj[i].hsd, &r->base, 0, m->gobj[i].hsd.tree.n);
            for (u32 j = 0; j < m->gobj[i].hsd.tree.n; j++) r->slot[j] = (HsdAnimSlot){ set, -1, 3, (f32)f->t0, 0.0F, 1.0F };
            r->fl_set = set;
            r->fl_t0 = f->t0;
        }
        r->root_t = (Vec3){ f->x, 0.0F, 0.0F };
    }
    // Jungle Japes: Cranky's window plays the set the sim is in (grGarden_80203098), the Klaptrap its set 0 from where it started
    if (garden && w) {
        s32 cs;
        u32 ct0, kt0;
        f32 kx;
        melee_ground_garden_cranky(w, &cs, &ct0);
        s32 gc = gobj_index(m, 1, 0);
        if (gc >= 0 && (rt->g[gc].fl_set != cs || rt->g[gc].fl_t0 != ct0)) {
            play(m, rt, gc, -1, true, cs, 0.0F, 1.0F, (s32)ct0);
            rt->g[gc].fl_set = (s16)cs;
            rt->g[gc].fl_t0 = ct0;
        }
        s32 gk = gobj_index(m, 3, 0);
        bool swim = melee_ground_garden_klaptrap(w, &kt0, &kx);
        if (gk >= 0 && swim && (rt->g[gk].fl_set != 0 || rt->g[gk].fl_t0 != kt0)) {
            play(m, rt, gk, -1, true, 0, 0.0F, 1.0F, (s32)kt0);
            rt->g[gk].fl_set = 0;
            rt->g[gk].fl_t0 = kt0;
        } else if (gk >= 0 && !swim) {
            rt->g[gk].fl_set = -2;
        }
    }
    // Poke Floats: GObj 4's joints this frame, the balloons' roots
    s32 g4 = pura ? gobj_index(m, 4, 0) : -1;
    if (g4 >= 0) {
        const MeleeStageGobj *g = &m->gobj[g4];
        HsdPose *p = &rt->pose;
        hsd_anim_pose(&g->hsd, g->anim, rt->g[g4].slot, &rt->g[g4].base, (f32)clock, p);
        for (u32 j = 1; j < 27; j++) {
            bool ok = j < g->hsd.tree.n;
            rt->pu_t[j] = ok ? p->t[j] : (Vec3){ 0, 0, 0 };
            rt->pu_r[j] = ok ? p->r[j] : (Vec3){ 0, 0, 0 };
            rt->pu_s[j] = ok ? p->s[j] : (Vec3){ 1, 1, 1 };
            rt->pu_hid[j] = ok ? p->hidden[j] : 1;
        }
    }
    for (u32 i = 0; i < m->ngobj; i++) {
        const MeleeStageGobj *g = &m->gobj[i];
        GRt *r = &rt->g[i];
        bool exists = r->exists;
        // the sim's stage decides whether a Pokemon Stadium form exists
        if (w && g->form) exists = melee_ground_gobj_state(w, g->map_id) >= 0;
        else if (w && (g->map_id == 5 && !strcmp(melee_stage_name(m->index), "pstadium")))
            exists = melee_ground_gobj_state(w, 5) >= 0;
        else if (w && corneria) exists = melee_ground_gobj_state(w, g->map_id) >= 0;
        else if (w && garden && g->map_id == 3) {
            u32 kt0;
            f32 kx;
            exists = melee_ground_garden_klaptrap(w, &kt0, &kx);   // the Klaptrap is only there while it swims
        }
        if (!exists) {
            for (u32 d = 0; d < g->hsd.ndobj; d++)
                if (rt->was_mat[i][d]) {
                    rt->was_mat[i][d] = 0;
                    if (g->dobj_part[d] >= 0) rt->restore[rt->nrestore++] = (u32)g->dobj_part[d];
                }
            continue;
        }
        if (pura && (s32)i == g4) continue;   // GObj 4 has no model: the balloons follow its joints
        HsdPose *p = &rt->pose;
        hsd_anim_pose(&g->hsd, g->anim, r->slot, &r->base, (f32)clock, p);
        bool hide = r->hide_all;
        if (ps_joint >= 0 && g->map_id == 1 && !g->form)
            for (u32 j = 2; j <= 9 && j < g->hsd.tree.n; j++) p->hidden[j] = j != (u32)ps_joint;
        if (garden && w && g->map_id == 3 && g->hsd.tree.n) {
            u32 kt0;
            f32 kx = 0.0F;
            melee_ground_garden_klaptrap(w, &kt0, &kx);
            p->t[0].x = kx;   // HSD_JObjSetTranslateX(joint 0): the lane
        }
        if (kongo && g->map_id == 10 && w) {
            // the bridge's planks, trees and platforms where the sim has them (melee_ground_gobj_locals)
            MeleeGrLocal loc[32];
            s32 n = melee_ground_gobj_locals(w, 10, loc, 32);
            for (s32 k = 0; k < n; k++) {
                if (loc[k].jobj < 0 || (u32)loc[k].jobj >= g->hsd.tree.n) continue;
                if (loc[k].mask & MELEE_GR_LOCAL_RX) p->r[loc[k].jobj].x = loc[k].rx;
                if (loc[k].mask & MELEE_GR_LOCAL_RZ) p->r[loc[k].jobj].z = loc[k].rz;
            }
        }
        if (pura && r->coll >= 0) hide |= rt->pu_hid[r->coll + 1] != 0;   // stageGObj2_GObjProc: hidden with it
        if (izumi && g->map_id == 4 && gs) {
            // grIzumi_801CC358: the column under side platform k is its model scaled by the platform's
            // height (the sim's pillar) over the column's rest height, hidden while sunk (states 3, 4)
            s32 k = gobj_index(m, 4, 0) == (s32)i ? 0 : 1;
            const MeleeIzPillar *pl = &gs->u.iz[k];
            f32 f = rt->iz_full[k] != 0.0F ? pl->height / rt->iz_full[k] : 1.0F;
            if (f < 0.01F) f = 0.01F;
            if (g->hsd.tree.n > 0) p->s[0].x = 0.5F * f + 0.5F, p->s[0].y = f;
            hide |= pl->state == 3 || pl->state == 4;
        }
        f32 bgx;
        if (corneria && w && melee_ground_corneria_bg(w, g->map_id, &bgx)) r->root_t = (Vec3){ bgx, 0.0F, 0.0F };   // the scrolling backgrounds
        if (corneria && g->map_id == 3) {
            // the Great Fox: its root's translation, base plus the drift (grCorneria_801E1970)
            f32 ox = gs ? gs->u.cn.off[0] : 0.0F, oy = gs ? gs->u.cn.off[1] : 0.0F;
            r->root_t = (Vec3){ ox, MELEE_CN_BASE_Y + oy, 0.0F };
        }
        hsd_pose_world(&g->hsd, p, r->root_t, m->scale);
        f32 fm[3][4];
        if (kongo && w && r->fl_set >= 0 && g->hsd.tree.n > 2 && melee_ground_float_mtx(w, g->map_id, r->fl_t0, fm)) {
            // a float's joint 2 follows its path (HSD_A_J_PATH, which the render side's animation
            // doesn't run): the sim's matrix, its subtree along
            RmMtx34 sim, inv, dlt;
            memcpy(sim.m, fm, sizeof fm);
            mtx34_inverse(&p->world[2], &inv);
            mtx34_mul(&sim, &inv, &dlt);
            u32 n = hsd_anim_subtree(g->anim, 2);
            for (u32 q = 2; q < 2 + n && q < g->hsd.tree.n; q++) {
                RmMtx34 o = p->world[q];
                mtx34_mul(&dlt, &o, &p->world[q]);
            }
        }
        if (pura && r->coll >= 0) {
            // stageGObj2_GObjProc: the model's root takes GObj 4's joint's transform
            s32 j = r->coll + 1;
            BonePose bp = { 0 };
            bp.t = rt->pu_t[j];
            bp.s = rt->pu_s[j];
            bp.r[0] = rt->pu_r[j].x, bp.r[1] = rt->pu_r[j].y, bp.r[2] = rt->pu_r[j].z;
            s16 par = -1;
            Skeleton sk = { .njoints = 1, .parent = &par };
            MeleeMtx wm;
            mskel_world_all(&sk, &bp, &wm);
            RmMtx34 wr;
            memcpy(wr.m, wm.m, sizeof wr.m);
            for (u32 q = 0; q < g->hsd.tree.n; q++) {
                RmMtx34 o = p->world[q];
                mtx34_mul(&wr, &o, &p->world[q]);
            }
        }
        if (izumi && g->map_id == 2) {
            // grIzumi_801CC0D4: its joints 2 and 3 take GObj 3's platform joints' translation, hidden
            // below 0
            for (int k = 0; k < 2; k++) {
                u32 j = 2u + (u32)k;
                if (j >= g->hsd.tree.n) continue;
                RmMtx34 dlt = { { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } } };
                for (int row = 0; row < 3; row++) dlt.m[row][3] = rt->iz_plat[k].m[row][3] - p->world[j].m[row][3];
                u32 n = hsd_anim_subtree(g->anim, j);
                for (u32 q = j; q < j + n && q < g->hsd.tree.n; q++) {
                    RmMtx34 o = p->world[q];
                    mtx34_mul(&dlt, &o, &p->world[q]);
                    if (rt->iz_plat[k].m[1][3] < 0.0F) p->hidden[q] = 1;
                }
            }
        }
        // joints the sim moves: its matrices (their collision follows them)
        if (moves) {
            if (!r->probed) {
                f32 tmp[3][4];
                for (u32 j = 0; j < g->hsd.tree.n; j++)
                    if (melee_ground_gobj_mtx(w, g->map_id, (s32)j, tmp)) {
                        r->moved = realloc(r->moved, sizeof *r->moved * (r->nmoved + 1));
                        r->moved[r->nmoved++] = (u16)j;
                    }
                r->probed = r->nmoved > 0 || !g->form;
            }
            // The topmost moved joint of each chain takes the sim's matrix; what hangs below it follows
            // (its own animation kept: the sim places the joints below at rest)
            for (u32 k = 0; k < r->nmoved; k++) {
                u32 j = r->moved[k];
                s16 par = g->hsd.tree.parent[j];
                bool top = true;
                for (u32 q = 0; q < k && top; q++) top = (s32)r->moved[q] != par;
                f32 mt[3][4];
                if (!top || !melee_ground_gobj_mtx(w, g->map_id, (s32)j, mt)) continue;
                RmMtx34 sim, inv, dlt;
                memcpy(sim.m, mt, sizeof mt);
                mtx34_inverse(&p->world[j], &inv);
                mtx34_mul(&sim, &inv, &dlt);
                u32 n = hsd_anim_subtree(g->anim, j);
                for (u32 q = j; q < j + n && q < g->hsd.tree.n; q++) {
                    RmMtx34 o = p->world[q];
                    mtx34_mul(&dlt, &o, &p->world[q]);
                }
            }
        }
        if (izumi && g->map_id == 3 && !g->form && g->hsd.tree.n > 2) rt->iz_plat[0] = p->world[1], rt->iz_plat[1] = p->world[2];
        rm_skin_palette(&g->hsd.skin, p->world, rt->pal + g->slot0);
        HsdTint tint = { 0 };
        if (g->tint && (r->ov.col_on || r->ov.alpha_on)) {
            tint.on = 1;
            tint.color = r->ov.col_on;
            memcpy(tint.rgba, r->ov.hex, 4);
            tint.alpha = r->ov.alpha_on ? r->ov.alpha / 255.0F : 1.0F;
        }
        for (u32 d = 0; d < g->hsd.ndobj; d++) {
            s32 part = g->dobj_part[d];
            if (part < 0 || hide || p->hidden[g->hsd.djoint[d]]) continue;
            rt->parts[g->pass][rt->nparts[g->pass]++] = (u32)part;
            RmDraw tmpl;
            const HsdAnimSlot *s = &r->slot[g->hsd.djoint[d]];
            if (hsd_anim_material(&g->hsd, g->anim, d, s, (f32)clock, tint.on ? &tint : NULL, &tmpl)) {
                tmpl.flags &= ~g->dobj_clear[d];
                if (g->fog) tmpl.flags |= RM_FOG;
                push_mat(rt, (u32)part, &tmpl);
                rt->was_mat[i][d] = 1;
            } else if (rt->was_mat[i][d]) {
                rt->was_mat[i][d] = 0;
                rt->restore[rt->nrestore++] = (u32)part;
            }
        }
    }
    MeleeStageFrame *f = &rt->fr;
    f->pal = rt->pal;
    f->npal = m->nslots;
    for (int p = 0; p < 4; p++) f->parts[p] = rt->parts[p], f->nparts[p] = rt->nparts[p];
    f->nmat = rt->nmat;
    f->mat_part = rt->mat_part;
    f->mat = rt->mat;
    f->nrestore = rt->nrestore;
    f->restore = rt->restore;
    f->fog_on = m->has_fog && rt->fog_on && m->fog.type != 0;
    for (int k = 0; k < 3; k++) f->fog_col[k] = f->clear[k] = (u8)(rt->fog_cur[k] + 0.5F);
    return f;
}
