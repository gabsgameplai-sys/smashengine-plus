// backdrop_melee_menu.c — Melee's main-menu backdrop (backdrop.h, id "melee:menu"): the animated scene behind the
// menu panels, drawn from the user's disc (MnMaAll.usd) as the game draws it.
//
// What the game does (ref: melee src/melee/mn/mnmain.c; research/ui_backdrops.md "Melee: the main menu"):
//   - mnMain_Scene_OnEnter loads MnMaAll's MenMainBack_Top (joint, animjoint, matanim_joint; its shapeanim_joint has
//     no animations), the camera ScMenMain_cam_int1_camera, the lights ScMenMain_scene_lights and the fog ScMenMain_fog;
//   - mn_80229B2C makes the backdrop's GObj: HSD_JObjAddAnimAll, HSD_JObjReqAnimAll(0), and every frame
//     mn_8022EAE0 -> HSD_JObjAnimAll. Its tracks are 800 frames long and loop (AOBJ_LOOP), joints and textures;
//   - the camera GObj (mn_8022BE34) erases the screen to the fog's colour (fn_8022BDB4: HSD_SetEraseColor), the fog
//     GObj (mn_8022BCF8) sets the fog for everything drawn after it, the backdrop is drawn in GX link 2 under the menu
//     camera (a perspective: eye (0, 0, 51) looking at the origin, fovy 41.5, 4:3, near 1, far 5000);
//   - the lights (lb_80011AC4): an ambient (hidden: HSD_LObjSetup skips it, and its animations are never requested)
//     and two point lights with no distance falloff. The first point light takes the colour of the hovered main-menu
//     item (mn_8022C068 / fn_8022C128, lerped over 16 frames on a change); the menu opens on 1P, so it is 1P's
//     blue here (mn_804D4B50).
//   The camera's sub-stick tilt (mn_8022BA1C: the eye swung up to 30 degrees by any pad's C-stick) is not reproduced:
//   a backdrop has no pads.
//
// Presentation only: nothing here touches a match. step(t) only records the frame (t * 60); draw evaluates the
// animation at that frame, so the same t always gives the same picture.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "backdrop.h"
#include "manifest.h"
#include "melee_dat.h"
#include "melee_game.h"
#include "melee_hsd.h"
#include "melee_model.h"
#include "mesh.h"
#include "sm_be.h"
#include "sm_hit.h"

#define MENU_LIGHTS 8

struct Backdrop {
    DataArena a;                   // MnMaAll, alive with the model (the material animations read it)
    MeleeDat d;
    HsdModel hsd;
    HsdAnimLib *anim;
    MeshGpu *gpu;
    s32 *dobj_part;                // [hsd.ndobj] RmPart, -1 draws nothing
    u8 *was_mat;                   // [hsd.ndobj] its material was animated last draw
    HsdAnimSlot *slot;             // [joints]
    HsdPose pose;
    Mat43 *pal;                    // [hsd.skin.nslots]
    u32 *parts;                    // [hsd.ndobj]
    // the camera (HSD_CameraDescPerspective)
    Vec3 eye, at;
    f32 fovy, aspect, znear, zfar;
    MeleeLight lights[MENU_LIGHTS];
    u32 nlights;
    MeleeFog fog;
    f32 frame;
};

static bool in_arena(const DataArena *a, DataAddr v, u32 n) { return v >= a->base && v - a->base <= a->used && a->used - (v - a->base) >= n; }
static u32 R32(const DataArena *a, DataAddr v) { return in_arena(a, v, 4) ? be_u32(data_ptr(a, v)) : 0; }
static f32 RF(const DataArena *a, DataAddr v) { return in_arena(a, v, 4) ? be_f32(data_ptr(a, v)) : 0.0F; }

static void melee_menu_destroy(Backdrop *b)
{
    if (!b) return;
    if (b->gpu) mesh_destroy(b->gpu);
    hsd_anim_free(b->anim);
    hsd_pose_free(&b->pose);
    hsd_model_close(&b->hsd);
    free(b->dobj_part);
    free(b->was_mat);
    free(b->slot);
    free(b->pal);
    free(b->parts);
    data_arena_free(&b->a);
    free(b);
}

// HSD_CameraDesc (cobj.h): +0x18 eye WObjDesc, +0x1C interest WObjDesc (their position at +4), +0x28 near, +0x2C far,
// and for a perspective (projection type 1 at +6) +0x30 fovy, +0x34 aspect.
static bool load_camera(Backdrop *b, DataAddr cam)
{
    const DataArena *a = &b->a;
    if (!cam || !in_arena(a, cam, 0x38) || (R32(a, cam + 4) & 0xFFFFu) != 1) return false;
    DataAddr e = R32(a, cam + 0x18), i = R32(a, cam + 0x1C);
    if (!e || !i) return false;
    b->eye = (Vec3){ RF(a, e + 4), RF(a, e + 8), RF(a, e + 12) };
    b->at = (Vec3){ RF(a, i + 4), RF(a, i + 8), RF(a, i + 12) };
    b->znear = RF(a, cam + 0x28), b->zfar = RF(a, cam + 0x2C);
    b->fovy = RF(a, cam + 0x30), b->aspect = RF(a, cam + 0x34);
    return b->fovy > 0.0F && b->aspect > 0.0F && b->zfar > b->znear;
}

static Backdrop *melee_menu_create(char *err, size_t errlen)
{
    if (!melee_is_open()) {
        snprintf(err, errlen, "Melee's disc isn't open");
        return NULL;
    }
    // mnmain.c loads "MnMaAll" through lbArchive_LoadSymbols, which picks the .usd on a US disc
    const char *file = "MnMaAll.usd";
    u32 size = 0;
    u8 *buf = melee_read_file(file, &size);
    if (!buf) buf = melee_read_file(file = "MnMaAll.dat", &size);
    if (!buf) {
        snprintf(err, errlen, "no MnMaAll.usd / .dat on the disc");
        return NULL;
    }
    Backdrop *b = calloc(1, sizeof *b);
    data_arena_init(&b->a, size + 256);
    bool ok = melee_dat_load(&b->a, buf, size, &b->d);
    free(buf);
    if (!ok) {
        snprintf(err, errlen, "%s: not an HSD archive", file);
        melee_menu_destroy(b);
        return NULL;
    }
    DataAddr joint = melee_dat_root(&b->d, "MenMainBack_Top_joint");
    DataAddr aj = melee_dat_root(&b->d, "MenMainBack_Top_animjoint");
    DataAddr mj = melee_dat_root(&b->d, "MenMainBack_Top_matanim_joint");
    if (!joint || !hsd_model_open(&b->hsd, &b->a, joint, mj)) {
        snprintf(err, errlen, "%s: no MenMainBack_Top_joint", file);
        melee_menu_destroy(b);
        return NULL;
    }
    if (!load_camera(b, melee_dat_root(&b->d, "ScMenMain_cam_int1_camera"))) {
        snprintf(err, errlen, "%s: no perspective camera ScMenMain_cam_int1_camera", file);
        melee_menu_destroy(b);
        return NULL;
    }
    HsdModel *h = &b->hsd;
    RmModel rm;
    rm_init(&rm);
    b->anim = hsd_anim_compile(h, &rm, joint, &aj, &mj, NULL, 1);
    u32 nd = h->ndobj ? h->ndobj : 1, nj = h->tree.n ? h->tree.n : 1;
    b->dobj_part = malloc(sizeof *b->dobj_part * nd);
    b->was_mat = calloc(nd, 1);
    b->parts = malloc(sizeof *b->parts * nd);
    b->slot = malloc(sizeof *b->slot * nj);
    // the fog GObj's HSD_FogSet stands for every draw after it (GX fog is global state): all of the backdrop's
    for (u32 i = 0; i < h->ndobj; i++) {
        u32 d0 = rm.nd;
        b->dobj_part[i] = hsd_model_dobj(h, i, &rm, 0.0F, NULL);
        for (u32 d = d0; d < rm.nd; d++) rm.d[d].flags |= RM_FOG;
    }
    for (u32 j = 0; j < h->tree.n; j++) b->slot[j] = (HsdAnimSlot){ 0, -1, 3, 0.0F, 0.0F, 1.0F };
    b->pal = calloc(h->skin.nslots ? h->skin.nslots : 1, sizeof *b->pal);
    hsd_pose_init(&b->pose, h->tree.n);
    b->gpu = mesh_upload(&rm);
    rm_free(&rm);
    if (!b->anim || !b->gpu) {
        snprintf(err, errlen, "%s: the backdrop didn't import", file);
        melee_menu_destroy(b);
        return NULL;
    }
    // lights: the first point light in the menu's colour for 1P, the item the menu opens on (mn_8022C068 picks the
    // first light with LOBJ_POINT's bit, which a spot light has too)
    b->nlights = melee_lights_load(&b->a, melee_dat_root(&b->d, "ScMenMain_scene_lights"), 1.0F, b->lights, MENU_LIGHTS);
    static const u8 k1p[3] = { 0x5A, 0x73, 0xFF };   // mn_804D4B50
    for (u32 i = 0; i < b->nlights; i++)
        if (b->lights[i].type & 2) {
            memcpy(b->lights[i].col, k1p, 3);
            break;
        }
    // HSD_FogDesc: type, adj (a pointer: range adjustment when set), start, end, colour
    DataAddr fog = melee_dat_root(&b->d, "ScMenMain_fog");
    if (fog && in_arena(&b->a, fog, 0x14)) {
        b->fog.type = R32(&b->a, fog);
        b->fog.adj = R32(&b->a, fog + 4) != 0;
        b->fog.start = RF(&b->a, fog + 8);
        b->fog.end = RF(&b->a, fog + 12);
        memcpy(b->fog.col, data_ptr(&b->a, fog + 16), 4);
    }
    return b;
}

static void melee_menu_step(Backdrop *b, f64 t)
{
    if (b) b->frame = (f32)(t * 60.0);
}

// The scene's lights as the mesh pass's (backdrop.h; lobj.c:HSD_LObjSetupInit): no ambient (the menu's is hidden), point lights at
// their positions with their attenuation; a light neither diffuse nor specular is not used.
void backdrop_melee_lights(const MeleeLight *lights, u32 n, MeshView *v)
{
    v->nlights = 0;
    v->ambient[0] = v->ambient[1] = v->ambient[2] = 0.0F;
    bool amb = false;
    for (u32 i = 0; i < n && v->nlights < MESH_MAX_LIGHTS; i++) {
        const MeleeLight *s = &lights[i];
        if (s->type == 0) {
            if (!amb && (s->flags & 0x4))
                for (int k = 0; k < 3; k++) v->ambient[k] = s->col[k] / 255.0F;
            amb = true;
            continue;
        }
        if (!(s->flags & 0xC)) continue;
        MeshLight *o = &v->lights[v->nlights++];
        memset(o, 0, sizeof *o);
        o->diffuse = (s->flags & 0x4) != 0;
        o->specular = (s->flags & 0x8) != 0;
        for (int k = 0; k < 3; k++) o->col[k] = s->col[k] / 255.0F, o->a[k] = s->a[k], o->k[k] = s->k[k];
        if (s->type == 1) {
            f32 len = sqrtf(s->pos.x * s->pos.x + s->pos.y * s->pos.y + s->pos.z * s->pos.z);
            o->type = MESH_LIGHT_INFINITE;
            o->pos = len > 1e-9F ? (Vec3){ s->pos.x / len, s->pos.y / len, s->pos.z / len } : (Vec3){ 0, 0, 1 };
        } else {
            o->type = s->type == 2 ? MESH_LIGHT_POINT : MESH_LIGHT_SPOT;
            o->pos = s->pos;
            Vec3 d = { s->interest.x - s->pos.x, s->interest.y - s->pos.y, s->interest.z - s->pos.z };
            f32 len = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
            o->dir = len > 1e-9F ? (Vec3){ d.x / len, d.y / len, d.z / len } : (Vec3){ 0, -1, 0 };
        }
    }
    if (!v->nlights) {   // channel 0 the ambient alone: a black light keeps the stand-in light off
        MeshLight *o = &v->lights[v->nlights++];
        memset(o, 0, sizeof *o);
        o->type = MESH_LIGHT_INFINITE;
        o->diffuse = true;
        o->pos = (Vec3){ 0, 0, 1 };
        o->a[0] = o->k[0] = 1.0F;
    }
}

static void melee_menu_draw(Backdrop *b, s32 x, s32 y, s32 w, s32 h, u8 mask, bool own_mask)
{
    (void)mask, (void)own_mask;   // drawn everywhere: the menu's backdrop fills the screen
    if (!b || w <= 0 || h <= 0) return;
    HsdModel *m = &b->hsd;
    // the pose and the animated materials at this frame (every joint plays set 0 from frame 0, the data's loop flags)
    hsd_anim_pose(m, b->anim, b->slot, NULL, b->frame, &b->pose);
    hsd_pose_world(m, &b->pose, (Vec3){ 0, 0, 0 }, 1.0F);
    hsd_model_palette(m, b->pose.world, b->pal);
    u32 np = 0;
    for (u32 d = 0; d < m->ndobj; d++) {
        s32 part = b->dobj_part[d];
        if (part < 0 || b->pose.hidden[m->djoint[d]]) continue;
        b->parts[np++] = (u32)part;
        RmDraw tmpl;
        if (hsd_anim_material(m, b->anim, d, &b->slot[m->djoint[d]], b->frame, NULL, &tmpl)) {
            tmpl.flags |= RM_FOG;
            mesh_set_part_material(b->gpu, (u32)part, &tmpl);
            b->was_mat[d] = 1;
        } else if (b->was_mat[d]) {
            mesh_set_part_material(b->gpu, (u32)part, NULL);
            b->was_mat[d] = 0;
        }
    }
    // The game's 4:3 picture: a wider viewport keeps its height (and its vertical field of view) and sees more at the
    // sides, a narrower one keeps its width.
    f32 va = (f32)w / (f32)h, fovy = b->fovy;
    if (va < b->aspect) {
        const f32 deg = 3.14159265F / 180.0F;
        fovy = 2.0F * atanf(tanf(b->fovy * 0.5F * deg) * b->aspect / va) / deg;
    }
    MeshView v;
    memset(&v, 0, sizeof v);
    f32 proj[16];
    mesh_mat_perspective(proj, fovy, va, b->znear, b->zfar);
    mesh_mat_lookat(v.view, b->eye, b->at, (Vec3){ 0.0F, 1.0F, 0.0F });
    mesh_mat_mul(v.view_proj, proj, v.view);
    for (int k = 0; k < 4; k++) v.tint[k] = 1.0F;
    backdrop_melee_lights(b->lights, b->nlights, &v);
    if (b->fog.type & 7) {
        v.fog_type = (u8)(b->fog.type & 7);
        v.fog_range = b->fog.adj;
        v.fog_start = b->fog.start;
        v.fog_end = b->fog.end;
        for (int k = 0; k < 3; k++) v.fog_col[k] = b->fog.col[k] / 255.0F;
    }
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport(x, y, w, h, true);
    mesh_clear_color(b->fog.col[0] / 255.0F, b->fog.col[1] / 255.0F, b->fog.col[2] / 255.0F);   // HSD_CObjEraseScreen
    mesh_draw(b->gpu, b->parts, np, b->pal, m->skin.nslots, &v);
    mesh_viewport(old[0], old[1], old[2], old[3], false);
    mesh_scissor(false, 0, 0, 0, 0);
}

const BackdropDesc kBackdropMeleeMenu = {
    "melee:menu", MGAME_MELEE, "Melee main menu",
    melee_menu_create, melee_menu_step, melee_menu_draw, melee_menu_destroy,
};
