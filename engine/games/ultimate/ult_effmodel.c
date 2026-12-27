// ult_effmodel.c — Smash Ultimate's effect models (ult_effmodel.h). Render-side only.
#include "ult_effmodel.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_hit.h"
#include "ult_fighter.h"
#include "ult_fs.h"

void ult_effmodel_dir(const char *pkg, const char *name, char *out, size_t cap)
{
    char lo[96];
    size_t k = 0;
    for (; name[k] && k + 1 < sizeof lo; k++) lo[k] = (char)tolower((unsigned char)name[k]);
    lo[k] = 0;
    if (!strcmp(pkg, "common")) snprintf(out, cap, "effect/system/common/model/%s/c00", lo);
    else if (strchr(pkg, '/')) snprintf(out, cap, "effect/%s/model/%s/c00", pkg, lo);   // ("stage/<n>", "<kind>/<owner>")
    else snprintf(out, cap, "effect/fighter/%s/model/%s/c00", pkg, lo);
}

static UltEffModelMat *mat_of(UltEffModel *em, s32 part, const UltModelMesh *mm)
{
    for (u32 i = 0; i < em->nmat; i++)
        if (em->mat[i].part == part) return &em->mat[i];
    em->mat = realloc(em->mat, sizeof *em->mat * (em->nmat + 1));
    UltEffModelMat *m = &em->mat[em->nmat++];
    memset(m, 0, sizeof *m);
    m->part = part, m->emi = mm->emi_stage, m->cv8 = mm->cv8_stage;
    m->t3 = m->t8 = m->t6 = m->t31 = ULT_NO_TRACK;
    memcpy(m->base8, mm->cv8_base, sizeof m->base8);
    m->tmpl = em->m.rm.d[em->m.rm.p[part].first_draw];
    return m;
}

bool ult_effmodel_load(const char *dir, UltEffModel *em, char *err, size_t errlen)
{
    memset(em, 0, sizeof *em);
    const UltGame *g = ult_loader();
    if (!g || !g->fs) {
        snprintf(err, errlen, "ult_open first");
        return false;
    }
    if (!ult_model_import(g->fs, dir, NULL, &em->m, err, errlen)) return false;
    UltModel *um = &em->m;
    em->frames = 1;
    em->nslots = um->skin.nslots;
    em->nparts = um->rm.np;
    em->def = calloc(em->nparts ? em->nparts : 1, 1);
    for (u32 i = 0; i < um->nmesh; i++)
        if (um->mesh[i].part >= 0 && (u32)um->mesh[i].part < em->nparts) em->def[um->mesh[i].part] = um->mesh[i].draw;
    if (em->nslots) {
        RmMtx34 *world = malloc(sizeof *world * (um->nbones ? um->nbones : 1));
        em->rest = malloc(sizeof *em->rest * em->nslots);
        ult_model_rest_world(um, world);
        ult_model_palette(um, world, em->rest);
        free(world);
    }
    char path[256];
    snprintf(path, sizeof path, "%s/model.nuanmb", dir);
    u32 an = 0, ns = 0;
    u8 *ad = ult_fs_read(g->fs, path, &an);
    if (!ad) return true;   // (no clip: the rest pose, one frame)
    snprintf(path, sizeof path, "%s/model.nusktb", dir);
    u8 *sd = ult_fs_read(g->fs, path, &ns);
    u32 frames = 0;
    if (sd && em->nslots) em->pal = ult_model_clip_palettes(um, sd, ns, ad, an, dir, &frames);
    free(sd);
    // the clip's length: the transform group's, else the visibility's or the material's final frame
    UltVisAnim va;
    UltMatAnim ma;
    char e2[96];
    const bool vok = ult_vis_parse(ad, an, &va, e2, sizeof e2), mok = ult_matanim_parse(ad, an, &ma, e2, sizeof e2);
    f32 ff = frames ? (f32)frames - 1.0F : 0.0F;
    if (vok && va.final_frame > ff) ff = va.final_frame;
    if (mok && ma.final_frame > ff) ff = ma.final_frame;
    em->frames = (u32)(ff + 1.5F);
    if (em->pal && frames < em->frames) {   // (the palettes held at their last frame past the transform clip)
        em->pal = realloc(em->pal, sizeof *em->pal * em->nslots * em->frames);
        for (u32 f = frames; f < em->frames; f++) memcpy(em->pal + (size_t)f * em->nslots, em->pal + (size_t)(frames - 1) * em->nslots, sizeof *em->pal * em->nslots);
    }
    // the visibility group: a node shows / hides the mesh objects whose visibility key it names (claim ult.model.visibility)
    if (vok) {
        for (u32 t = 0; t < va.n && em->nparts; t++)
            for (u32 i = 0; i < um->nmesh; i++) {
                const s32 p = um->mesh[i].part;
                if (p < 0 || (u32)p >= em->nparts || strcmp(um->mesh[i].vis, va.t[t].node)) continue;
                if (!em->vis) {
                    em->vis = malloc((size_t)em->frames * em->nparts);
                    for (u32 f = 0; f < em->frames; f++) memcpy(em->vis + (size_t)f * em->nparts, em->def, em->nparts);
                }
                for (u32 f = 0; f < em->frames; f++) em->vis[(size_t)f * em->nparts + (u32)p] = ult_vis_at(&va.t[t], (f32)f);
                em->vis_tracks++;
            }
        ult_vis_free(&va);
    }
    // the material group: the vectors this player applies, bound to the parts of the meshes whose material they name
    if (mok) {
        for (u32 t = 0; t < ma.n; t++) {
            const u32 vec = ma.t[t].vec;
            if (vec != 3 && vec != 8 && vec != 6 && vec != 31) continue;
            s32 slot = -1;
            for (u32 i = 0; i < um->nmesh; i++) {
                const UltModelMesh *mm = &um->mesh[i];
                if (mm->part < 0 || (u32)mm->part >= em->nparts || strcmp(mm->mat, ma.t[t].node)) continue;
                if ((vec == 3 && mm->emi_stage < 0) || (vec == 8 && mm->cv8_stage < 0)) continue;
                if (slot < 0) {
                    em->track = realloc(em->track, sizeof *em->track * (em->ntrack + 1));
                    em->track[em->ntrack] = ma.t[t];
                    ma.t[t].v = NULL;
                    slot = (s32)em->ntrack++;
                    em->mat_tracks++;
                }
                UltEffModelMat *m = mat_of(em, mm->part, mm);
                if (vec == 3) m->t3 = (u32)slot;
                else if (vec == 8) m->t8 = (u32)slot;
                else if (vec == 6) m->t6 = (u32)slot;
                else m->t31 = (u32)slot;
            }
        }
        ult_matanim_free(&ma);
    }
    free(ad);
    return true;
}

RmMtx34 *ult_effmodel_joints(const char *dir, const char *const *names, u32 nn, u32 *frames)
{
    *frames = 0;
    const UltGame *g = ult_loader();
    if (!g || !g->fs) return NULL;
    char path[256];
    u32 ns = 0, an = 0;
    snprintf(path, sizeof path, "%s/model.nusktb", dir);
    u8 *sd = ult_fs_read(g->fs, path, &ns);
    if (!sd) return NULL;
    snprintf(path, sizeof path, "%s/model.nuanmb", dir);
    u8 *ad = ult_fs_read(g->fs, path, &an);
    RmMtx34 *m = ult_model_clip_joints(sd, ns, ad, an, names, nn, frames);
    free(sd), free(ad);
    return m;
}

void ult_effmodel_free(UltEffModel *em)
{
    ult_model_free(&em->m);
    free(em->pal), free(em->rest), free(em->def), free(em->vis), free(em->mat);
    for (u32 i = 0; i < em->ntrack; i++) free(em->track[i].v);
    free(em->track);
    memset(em, 0, sizeof *em);
}

u32 ult_effmodel_pose(const UltEffModel *em, f32 frame, const Mat43 *place, Mat43 *pal, u32 cap, u32 *npal, u32 *parts, u32 pcap)
{
    u32 f = frame <= 0.0F ? 0 : (u32)frame;
    if (f >= em->frames) f = em->frames - 1;
    const Mat43 *src = em->pal ? em->pal + (size_t)f * em->nslots : em->rest;
    u32 n = src ? em->nslots : 0;
    if (n > cap) n = cap;
    for (u32 i = 0; i < n; i++) mat43_mul(&pal[i], place, &src[i]);
    *npal = n;
    const u8 *on = em->vis ? em->vis + (size_t)f * em->nparts : em->def;
    u32 np = 0;
    for (u32 p = 0; p < em->nparts && np < pcap; p++)
        if (on[p]) parts[np++] = p;
    return np;
}

static u8 k8(f32 v) { return (u8)(v <= 0.0F ? 0 : v >= 1.0F ? 255 : v * 255.0F + 0.5F); }

// a uv transform (scale u, v, translation u, v) as the importer's texture matrix (ult_model.c uv_matrix)
static void uv_matrix(const f32 t[4], f32 m[6])
{
    m[0] = t[0], m[1] = 0.0F, m[2] = -t[0] * t[2];
    m[3] = 0.0F, m[4] = t[1], m[5] = 1.0F - t[1] + t[1] * t[3];
}

void ult_effmodel_material(const UltEffModel *em, u32 i, f32 frame, RmDraw *out)
{
    const UltEffModelMat *m = &em->mat[i];
    f32 f = frame <= 0.0F ? 0.0F : frame >= (f32)em->frames ? (f32)em->frames - 1.0F : frame;
    *out = m->tmpl;
    f32 c[4];
    if (m->t3 != ULT_NO_TRACK && m->emi >= 0 && m->emi < (s32)out->nstages) {   // the emission colour: as the importer's constant (models.c's stage rule)
        ult_matanim_at(&em->track[m->t3], f, c);
        RmStage *s = &out->stage[m->emi];
        const f32 div = s->cscale == RM_SCALE_2 ? 2.0F : s->cscale == RM_SCALE_4 ? 4.0F : 1.0F;
        for (int k = 0; k < 3; k++) s->k[k] = k8((c[k] > 1.0F ? powf(c[k], 1.0F / 2.2F) : c[k]) / div);
    }
    if (m->t8 != ULT_NO_TRACK && m->cv8 >= 0 && m->cv8 < (s32)out->nstages) {   // the final colour and alpha (CV8 x the stage's other factors)
        ult_matanim_at(&em->track[m->t8], f, c);
        RmStage *s = &out->stage[m->cv8];
        f32 gk[3], mx = 0.0F;
        for (int k = 0; k < 3; k++) {
            const f32 x = m->base8[k] * (c[k] > 0.0F ? c[k] : 0.0F);
            gk[k] = m->base8[3] == 2.0F && x <= 1.0F ? x : powf(x, 1.0F / 2.2F);
            mx = gk[k] > mx ? gk[k] : mx;
        }
        const f32 div = mx > 2.0F ? 4.0F : mx > 1.0F ? 2.0F : 1.0F;
        for (int k = 0; k < 3; k++) s->k[k] = k8(gk[k] / div);
        s->k[3] = k8(c[3]);
        s->cscale = div == 4.0F ? RM_SCALE_4 : div == 2.0F ? RM_SCALE_2 : RM_SCALE_1;
    }
    if (m->t6 != ULT_NO_TRACK) {   // maps 0 and 2 (Texture0 / 10, Texture5) take CustomVector6
        ult_matanim_at(&em->track[m->t6], f, c);
        uv_matrix(c, out->texmtx[0]), uv_matrix(c, out->texmtx[2]);
    }
    if (m->t31 != ULT_NO_TRACK) {   // maps 1 and 3 (Texture1, Texture14) take CustomVector31
        ult_matanim_at(&em->track[m->t31], f, c);
        uv_matrix(c, out->texmtx[1]), uv_matrix(c, out->texmtx[3]);
    }
}
