// brawlintroshot — render Brawl's boot intro scenes (menu/titleloop/sunset_en.brres) through the file's SCN0
// cameras into PNGs, to see which camera belongs to which scene. Headless (hidden window, offscreen frames,
// never activated), like the app's --screenshot runs.
//
//   brawlintroshot [--iso ISO] [--out DIR] [--file PATH] [--frames N] [--info] [--no-bb] [--slot-scale]
//
// The BRRES holds two scene kits and two cameras (plus their 4:3 variants). Which camera goes with which kit
// is the question, so every camera is rendered with every kit:
//   kit "nagashi": StgOpeningSunset_nagashi + gr_nagashi + nagashi_posi slots + bil_<fighter> (billboards)
//   kit "back":    StgOpeningSunset + gake + back_posi slots + bk_<fighter>
// Fighter i (in the order of kFighters, a guess: the real order is in sora_menu_title_sunset.rel) stands at slot
// bone <posi>i+1. Output, DIR default /tmp/brawl_intro/render (extracted game art may be committed in the repo):
//   <cam>__<kit>_f<frame>.png    that camera at that frame, that kit's scenery (animated at the frame) and fighters
//   overview_<kit>.png           the kit from a free camera, wide
// The frame of the scenery's CHR0/SRT0/CLR0 is the camera's frame (both are in the same scene's time).
//
//   brawlintroshot ... --ult-cast DIR [--size WxH]
// replaces the 35 bk_<fighter> quads by DIR's cast: DIR/manifest.toml and DIR/<fighter>.png as `portraitbake --relative --yaw 270
// --rel-png DIR` writes them (every Ultimate fighter from behind at true relative size). They are laid out in rows on the cliff
// top (tallest at the back, shorter toward the camera), drawn as upright camera-facing quads, depth sorted, and seen by a camera
// that starts on the original back_cam's pose and settles behind the crowd. Writes <out>/cast_f<frame>.png (frames 0, 300, 600,
// 900, 1200), cast_hero.png (the whole crowd facing the sunset) and cast_top.png (the layout from above).
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO_WRITE
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "sm_imagepath.h"
#include "stb_image.h"
#pragma clang diagnostic pop
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_anim.h"
#include "brawl_disc.h"
#include "brawl_game.h"
#include "brawl_mdl0.h"
#include "brawl_model.h"
#include "brawl_skel.h"
#include "gfx.h"
#include "mesh.h"
#include "rm_png.h"

static const char *const kFighters[35] = {
    "mario", "donkey", "link", "samus", "yoshi", "kirby", "fox", "pikachu", "luigi", "captain", "ness", "koopa",
    "peach", "zelda", "iceclimber", "falco", "ganon", "wario", "metaknight", "pit", "pikmin", "lucas", "diddy",
    "dedede", "ike", "robot", "snake", "pokemon", "lucario", "marth", "gamewatch", "purin", "toonlink", "wolf", "sonic"
};

typedef struct Mdl {
    BrawlMdl md;
    char name[64];
    u32 slot0;
    BrawlSkeleton bsk;
    Skeleton sk;
    bool have_sk;
    const Clip *clip;
    const u8 *vis0;
    u32 vis_size;
    u8 *anim_mat;
    RmMtx34 *rest;   // rest world matrices
} Mdl;

typedef struct Scene {
    BrawlBres bres;
    BrawlTexLib tex;
    RmModel rm;
    MeshGpu *gpu;
    Mdl *mdl;
    u32 n, npal;
    const u8 *scn[8];   // every SCN0 of the file
    u32 nscn;
} Scene;

static GfxDevice *s_gfx;
static const BrawlBres *s_bres;   // the file and the SCN0 whose light sets and fog the materials index
static const u8 *s_scn;

// A scene light set and fog as the mesh pass's lights (the same mapping as models.c brawl_scene_view: the set's
// ambient is channel 0's ambient, each enabled light a GX light in world space, a specular one also the highlight).
static void scene_view(MeshView *v, const BrawlLightSet *ls, const BrawlFog *fog)
{
    v->nlights = 0;
    for (int k = 0; k < 3; k++) v->ambient[k] = ls->amb[k];
    for (u32 i = 0; i < ls->n && v->nlights < MESH_MAX_LIGHTS; i++) {
        const BrawlLight *l = &ls->l[i];
        MeshLight *o = &v->lights[v->nlights++];
        memset(o, 0, sizeof *o);
        o->type = l->type == BRAWL_LIGHT_INFINITE ? MESH_LIGHT_INFINITE : l->type == BRAWL_LIGHT_SPOT ? MESH_LIGHT_SPOT : MESH_LIGHT_POINT;
        o->diffuse = true;
        o->pos = l->pos;
        o->dir = l->dir;
        for (int k = 0; k < 3; k++) o->col[k] = l->col[k], o->a[k] = l->a[k], o->k[k] = l->k[k];
        if (l->spec && v->nlights < MESH_MAX_LIGHTS) {
            MeshLight *sp = &v->lights[v->nlights++];
            memset(sp, 0, sizeof *sp);
            sp->type = MESH_LIGHT_INFINITE;
            sp->specular = true;
            sp->pos = l->type == BRAWL_LIGHT_INFINITE ? l->pos : (Vec3){ -l->dir.x, -l->dir.y, -l->dir.z };
            for (int k = 0; k < 3; k++) sp->col[k] = l->spec_col[k], sp->a[k] = k == 0, sp->k[k] = k == 0;
        }
    }
    if (!v->nlights) {
        MeshLight *o = &v->lights[v->nlights++];
        memset(o, 0, sizeof *o);
        o->pos = (Vec3){ 0, 0, 1 };
    }
    v->fog_type = MESH_FOG_NONE;
    if (fog && fog->type) {
        v->fog_type = (u8)(fog->type & 7);
        v->fog_range = false;
        v->fog_start = fog->start, v->fog_end = fog->end;
        memcpy(v->fog_col, fog->col, sizeof v->fog_col);
    }
}
static const char *s_dump_light, *s_ult_cast;
static u32 s_fw = 1280, s_fh = 720;
typedef struct CastFighter {
    char id[48];
    f32 w_world, h_world;   // the figure's bounding size in world units
    f32 ppu;                // image pixels per world unit
    f32 foot[2];            // the feet in the 512 px image
    u32 img;                // image size
    f32 x, z, rot_unused;   // placement
    u32 row;
} CastFighter;
typedef struct Cast {
    CastFighter f[128];
    u32 n;
    RmModel rm;
    MeshGpu *gpu;
    f32 zc, width, depth, top;   // the crowd's centre z, extent (x, z) and tallest height
} Cast;
static Cast *s_castp;
static f32 s_world_per_unit = 1.0F;   // cliff world units per canonical unit (Ultimate's / Brawl's match units are one scale: Mario 15 high)
static bool s_billboard = true, s_slot_full, s_stand_in;

static Mdl *find(Scene *s, const char *name)
{
    for (u32 i = 0; i < s->n; i++)
        if (!strcmp(s->mdl[i].name, name)) return &s->mdl[i];
    return NULL;
}

static void mat_mul(f32 o[3][4], const f32 a[3][4], const f32 b[3][4])
{
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) o[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c] + (c == 3 ? a[r][3] : 0.0F);
}

static void scene_load(Scene *s, const u8 *file, u32 size)
{
    memset(s, 0, sizeof *s);
    if (!brawl_bres_open(&s->bres, file, size)) {
        fprintf(stderr, "not a BRRES\n");
        exit(1);
    }
    rm_init(&s->rm);
    brawl_texlib_add(&s->tex, &s->bres);
    int nm = brawl_bres_count(&s->bres, "3DModels(NW4R)");
    s->mdl = calloc((size_t)nm, sizeof *s->mdl);
    for (int k = 0; k < nm; k++) {
        const char *name;
        u32 msize, cs;
        const u8 *mdl = brawl_bres_file(&s->bres, "3DModels(NW4R)", k, &name, &msize);
        Mdl *m = &s->mdl[s->n];
        char e2[128];
        if (!mdl || !brawl_mdl_open(&m->md, &s->bres, mdl, msize, e2, sizeof e2)) {
            fprintf(stderr, "model %s: %s\n", name ? name : "?", mdl ? e2 : "bad");
            continue;
        }
        s->n++;
        snprintf(m->name, sizeof m->name, "%s", name);
        BrawlMdl *md = &m->md;
        md->clr0 = brawl_bres_find(&s->bres, "AnmClr(NW4R)", name, &md->clr_size);
        md->srt0 = brawl_bres_find(&s->bres, "AnmTexSrt(NW4R)", name, &md->srt_size);
        md->pat0 = brawl_bres_find(&s->bres, "AnmTexPat(NW4R)", name, &md->pat_size);
        m->vis0 = brawl_bres_find(&s->bres, "AnmVis(NW4R)", name, &m->vis_size);
        u32 nv0 = s->rm.nv;
        brawl_mdl_import(md, &s->rm, &s->tex);
        brawl_mdl_import_pat0_textures(md, &s->rm, &s->tex);
        m->slot0 = s->npal;
        s->npal += md->skin.nslots ? md->skin.nslots : 1;
        for (u32 v = nv0; v < s->rm.nv; v++) s->rm.v[v].bone = (u16)(s->rm.v[v].bone + m->slot0);
        if (brawl_skeleton_load(&s->bres, name, &m->bsk)) {
            if (m->bsk.nbones == md->nbones && m->bsk.nbones <= SM_MAX_BONES) {
                m->sk = brawl_skeleton_core(&m->bsk);
                m->have_sk = true;
                const u8 *c = brawl_bres_find(&s->bres, "AnmChr(NW4R)", name, &cs);
                BrawlClipInfo info;
                if (c) m->clip = brawl_clip_load(&s->bres, c, cs, &m->bsk, &info);
            }
        }
        m->anim_mat = calloc(md->ndraws ? md->ndraws : 1, 1);
        for (u32 d = 0; d < md->ndraws; d++) m->anim_mat[d] = brawl_mdl_material_animated(md, d);
        m->rest = calloc(md->nbones ? md->nbones : 1, sizeof *m->rest);
        brawl_mdl_rest_world(md, m->rest);
    }
    int nscn = brawl_bres_count(&s->bres, "AnmScn(NW4R)");
    for (int k = 0; k < nscn && s->nscn < 8; k++) {
        u32 ss;
        const u8 *scn = brawl_bres_file(&s->bres, "AnmScn(NW4R)", k, NULL, &ss);
        if (scn && ss >= 0x44 && !memcmp(scn, "SCN0", 4)) s->scn[s->nscn++] = scn;
    }
    s->gpu = mesh_upload(&s->rm);
}

// Pose of a model at `frame`: bone worlds (model space), from its CHR0 or at rest.
static void pose(Mdl *m, f32 frame, RmMtx34 *world)
{
    memcpy(world, m->rest, sizeof *world * m->md.nbones);
    if (!m->have_sk || !m->clip) return;
    Mat43 out[SM_MAX_BONES];
    f32 len = m->clip->length, t = m->clip->loops && len > 0.0F ? brawl_anm_frame(frame, (u32)(len + 1.0F), true) : frame > len ? len : frame;
    if (t < 0.0F) t = 0.0F;
    brawl_skel_pose_clip(&m->sk, m->clip, t, -1, false, NULL, out);
    for (u32 i = 0; i < m->bsk.nbones && i < m->md.nbones; i++)
        for (int r = 0; r < 3; r++)
            for (int k = 0; k < 4; k++) world[i].m[r][k] = out[i].m[k][r];
}

static void cross(const f32 *a, const f32 *b, f32 *o)
{
    o[0] = a[1] * b[2] - a[2] * b[1], o[1] = a[2] * b[0] - a[0] * b[2], o[2] = a[0] * b[1] - a[1] * b[0];
}

static void norm(f32 *v)
{
    f32 l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-6F) v[0] /= l, v[1] /= l, v[2] /= l;
}

// ref: ogws g3d_calcview.cpp Calc_BILLBOARD_* (modes 1..6: std, persp std, rot, persp rot, y, persp y), as brawl_vfx.c applies
// the first four: the node's own matrix is turned toward the camera, its scales kept. (The rot modes use the std result here:
// a rotation of the node about the view axis is not modelled.)
static void billboard(f32 w[3][4], u32 bb, const f32 view[3][4])
{
    f32 vm[3][4];
    mat_mul(vm, view, w);
    f32 sx = sqrtf(vm[0][0] * vm[0][0] + vm[1][0] * vm[1][0] + vm[2][0] * vm[2][0]);
    f32 sy = sqrtf(vm[0][1] * vm[0][1] + vm[1][1] * vm[1][1] + vm[2][1] * vm[2][1]);
    f32 sz = sqrtf(vm[0][2] * vm[0][2] + vm[1][2] * vm[1][2] + vm[2][2] * vm[2][2]);
    f32 vx[3], vy[3], vz[3] = { 0, 0, 1 };
    bool persp = bb == 2 || bb == 4 || bb == 6;
    if (bb >= 5) {
        vy[0] = vm[0][1] / sy, vy[1] = vm[1][1] / sy, vy[2] = vm[2][1] / sy;
        if (persp) {
            vz[0] = -vm[0][3], vz[1] = -vm[1][3], vz[2] = -vm[2][3];
            cross(vy, vz, vx);
            norm(vx);
        } else {
            vx[0] = vy[1], vx[1] = -vy[0], vx[2] = 0.0F;
            norm(vx);
        }
        cross(vx, vy, vz);
    } else {
        f32 ux = vm[0][1], uy = vm[1][1], uz = persp ? vm[2][1] : 0.0F;
        if (persp) {
            f32 l = sqrtf(vm[0][3] * vm[0][3] + vm[1][3] * vm[1][3] + vm[2][3] * vm[2][3]);
            if (l > 1e-6F) vz[0] = -vm[0][3] / l, vz[1] = -vm[1][3] / l, vz[2] = -vm[2][3] / l;
            f32 u[3] = { ux, uy, uz };
            cross(u, vz, vx);
            norm(vx);
            cross(vz, vx, vy);
        } else {
            f32 l = sqrtf(ux * ux + uy * uy);
            if (l > 1e-6F) ux /= l, uy /= l;
            else ux = 0.0F, uy = 1.0F;
            vy[0] = ux, vy[1] = uy, vy[2] = 0.0F;
            vx[0] = uy, vx[1] = -ux, vx[2] = 0.0F;
        }
    }
    // the new view rotation (columns x, y, z) times the scales, back to the world by the camera's rotation (the view's transpose)
    f32 nv[3][3] = { { vx[0] * sx, vy[0] * sy, vz[0] * sz }, { vx[1] * sx, vy[1] * sy, vz[1] * sz }, { vx[2] * sx, vy[2] * sy, vz[2] * sz } };
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) w[r][c] = view[0][r] * nv[0][c] + view[1][r] * nv[1][c] + view[2][r] * nv[2][c];
}

typedef struct Kit {
    const char *name;
    const char *sky, *ground, *posi, *prefix;   // models by name; fighters are <prefix><fighter>
    const char *slot_fmt;                       // slot bone name format
} Kit;
static const Kit kKits[2] = {
    { "nagashi", "StgOpeningSunset_nagashi", "gr_nagashi", "nagashi_posi", "bil_", "nagashi_posi%d" },
    { "back", "StgOpeningSunset", "gake", "back_posi", "bk_", "back_posi%d" },
};

typedef struct View { f32 view[3][4]; f32 fovy, aspect, znear, zfar; } View;

static void to_gl(f32 *o, const f32 m[3][4])
{
    for (int c = 0; c < 4; c++) o[c * 4 + 0] = m[0][c], o[c * 4 + 1] = m[1][c], o[c * 4 + 2] = m[2][c], o[c * 4 + 3] = c == 3 ? 1.0F : 0.0F;
}

static void draw_model(Scene *s, Mdl *m, f32 frame, const MeshView *v, Mat43 *pal, const f32 *place, bool bbfix, const View *vw)
{
    BrawlMdl *md = &m->md;
    static RmMtx34 world[4096];
    static Mat43 mp[RM_MAX_BONES];
    static u32 parts[2048];
    if (md->nbones > 4096 || md->ndraws > 2048 || md->skin.nslots > RM_MAX_BONES) return;
    pose(m, frame, world);
    if (place) {
        for (u32 i = 0; i < md->nbones; i++) {
            f32 t[3][4];
            mat_mul(t, (const f32(*)[4])place, world[i].m);
            memcpy(world[i].m, t, sizeof t);
        }
    }
    if (bbfix)
        for (u32 i = 0; i < md->nbones; i++)
            if (md->bone[i].bbmode >= 1 && md->bone[i].bbmode <= 6) billboard(world[i].m, md->bone[i].bbmode, vw->view);
    brawl_mdl_palette(md, world, mp);
    u8 vis[4096];
    for (u32 b = 0; b < md->nbones; b++) vis[b] = (md->bone[b].flags & 0x100) != 0;
    if (m->vis0) brawl_mdl_vis0_apply(&md->file, m->vis0, m->vis_size, md, frame, vis);
    // this model's palette slots land in the scene palette
    memcpy(&pal[m->slot0], mp, sizeof *mp * (md->skin.nslots ? md->skin.nslots : 1));
    u32 np = 0;
    static s8 pls[2048], pfg[2048];
    for (u32 d = 0; d < md->ndraws; d++) {
        const BrawlMdlDraw *dc = &md->draw[d];
        if (dc->part < 0 || (dc->vis < md->nbones && !vis[dc->vis])) continue;
        pls[np] = dc->lset, pfg[np] = dc->fog;
        parts[np++] = (u32)dc->part;
        if (m->anim_mat[d]) {
            RmDraw tmpl;
            if (brawl_mdl_material_at(md, &s->rm, &s->tex, d, frame, &tmpl)) mesh_set_part_material(s->gpu, (u32)dc->part, &tmpl);
        }
    }
    // grouped by (light set, fog), each drawn under the scene's lights and fog at this frame
    static u32 group[2048];
    static u8 taken[2048];
    memset(taken, 0, np);
    for (u32 first = 0; first < np; first++) {
        if (taken[first]) continue;
        u32 ng = 0;
        for (u32 i = first; i < np; i++)
            if (!taken[i] && pls[i] == pls[first] && pfg[i] == pfg[first]) group[ng++] = parts[i], taken[i] = 1;
        MeshView g = *v;
        if (s_scn && !s_stand_in) {
            BrawlLightSet L;
            BrawlFog F;
            bool okl = brawl_scn_lights(s_bres, s_scn, frame, pls[first], &L);
            bool okf = brawl_scn_fog(s_bres, s_scn, frame, pfg[first], &F);
            scene_view(&g, okl ? &L : &(BrawlLightSet){ { 1.0F, 1.0F, 1.0F }, false, 0, { { 0 } } }, okf ? &F : NULL);
        }
        mesh_draw(s->gpu, group, ng, pal, s->npal, &g);
    }
}

// The offscreen frame is fixed in size (W x H): a narrower picture (4:3) is drawn into its left w columns, which are cropped out.
static bool save(u32 w, u32 h, const char *path)
{
    u32 fw = s_fw;
    u8 *px = malloc((size_t)fw * h * 4);
    bool ok = gfx_read_pixels(s_gfx, fw, h, px);
    if (ok) {
        for (u32 y = 0; y < h; y++) {
            if (w != fw) memmove(px + (size_t)y * w * 4, px + (size_t)y * fw * 4, (size_t)w * 4);
            for (u32 x = 0; x < w; x++) px[((size_t)y * w + x) * 4 + 3] = 255;
        }
        rm_write_png(path, px, w, h);
        printf("wrote %s (%ux%u)\n", path, w, h);
    }
    free(px);
    return ok;
}


// --- the Ultimate cast ---------------------------------------------------------------------------------------------------

static bool read_manifest(Cast *c, const char *dir)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/manifest.toml", dir);
    FILE *fp = fopen(path, "r");
    if (!fp) return false;
    char line[512];
    CastFighter *cur = NULL;
    f32 bb[4] = { 0, 0, 0, 0 }, canon_h = 0, ppu = 0;
    while (fgets(line, sizeof line, fp)) {
        if (line[0] == '[') {
            if (c->n >= 128) break;
            cur = &c->f[c->n++];
            memset(cur, 0, sizeof *cur);
            char *e = strchr(line, ']');
            if (e) *e = 0;
            snprintf(cur->id, sizeof cur->id, "%s", line + 1);
            continue;
        }
        if (!cur) continue;
        if (sscanf(line, "width = %u", &cur->img) == 1) continue;
        if (sscanf(line, "bbox_px = [%f, %f, %f, %f]", &bb[0], &bb[1], &bb[2], &bb[3]) == 4) {
            cur->w_world = bb[2] - bb[0] + 1.0F, cur->h_world = bb[3] - bb[1] + 1.0F;   // pixels until px_per_unit is read
            continue;
        }
        if (sscanf(line, "foot_px = [%f, %f]", &cur->foot[0], &cur->foot[1]) == 2) continue;
        if (sscanf(line, "canonical_height = %f", &canon_h) == 1) continue;
        if (sscanf(line, "px_per_unit = %f", &ppu) == 1) {
            cur->ppu = ppu / s_world_per_unit;
            cur->w_world /= cur->ppu, cur->h_world /= cur->ppu;
        }
    }
    (void)canon_h;
    fclose(fp);
    return c->n > 0;
}

// Texels with no coverage take the colour of their covered neighbours (a few passes), so the texture filter never blends in black.
static void dilate(u8 *px, u32 w, u32 h)
{
    for (int it = 0; it < 4; it++) {
        u8 *src = malloc((size_t)w * h * 4);
        memcpy(src, px, (size_t)w * h * 4);
        for (u32 y = 0; y < h; y++)
            for (u32 x = 0; x < w; x++) {
                u8 *o = px + ((size_t)y * w + x) * 4;
                if (o[3] > 0) continue;
                u32 acc[3] = { 0, 0, 0 }, n = 0;
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        s32 xx = (s32)x + dx, yy = (s32)y + dy;
                        if (xx < 0 || yy < 0 || xx >= (s32)w || yy >= (s32)h) continue;
                        const u8 *q = src + ((size_t)yy * w + (u32)xx) * 4;
                        if (q[3] > 0) acc[0] += q[0], acc[1] += q[1], acc[2] += q[2], n++;
                    }
                if (n) o[0] = (u8)(acc[0] / n), o[1] = (u8)(acc[1] / n), o[2] = (u8)(acc[2] / n);
            }
        free(src);
    }
}

static RmDraw *quad_draw(Cast *c, s32 tex, u32 slot, f32 x0, f32 y0, f32 x1, f32 y1, bool flat, f32 alpha_k)
{
    RmDraw *d = rm_push_draw(&c->rm);
    u32 first = c->rm.nv;
    RmVertex *v = rm_push_verts(&c->rm, 6);
    f32 px[4][2] = { { x0, y0 }, { x1, y0 }, { x1, y1 }, { x0, y1 } }, uv[4][2] = { { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 } };
    static const int idx[6] = { 0, 1, 2, 0, 2, 3 };
    for (int i = 0; i < 6; i++) {
        memset(&v[i], 0, sizeof v[i]);
        int k = idx[i];
        if (flat) v[i].pos[0] = px[k][0], v[i].pos[1] = 0.0F, v[i].pos[2] = -px[k][1];   // lies on the ground: (x, z)
        else v[i].pos[0] = px[k][0], v[i].pos[1] = px[k][1], v[i].pos[2] = 0.0F;
        v[i].uv0[0] = uv[k][0], v[i].uv0[1] = flat ? 1.0F - uv[k][1] : uv[k][1], v[i].color[0] = v[i].color[1] = v[i].color[2] = 255,
        v[i].color[3] = (u8)(alpha_k * 255.0F), v[i].nrm[2] = 127, v[i].bone = (u16)slot;
    }
    memset(d, 0, sizeof *d);
    d->first = first, d->count = 6;
    d->flags = RM_STAGED | RM_BLEND | RM_ZTEST | (flat ? RM_DECAL : 0);
    d->layer = 1;
    d->tex[0] = tex, d->tex[1] = d->tex[2] = d->tex[3] = -1;
    for (int m = 0; m < RM_MAPS; m++) {
        d->wrap[m][0] = d->wrap[m][1] = RM_WRAP_CLAMP;
        d->texmtx[m][0] = 1.0F, d->texmtx[m][4] = 1.0F;
    }
    d->chan = RM_CHAN_VTX;   // the vertex colour: white, its alpha scales the shadow's
    d->nstages = 1;
    RmStage *st = &d->stage[0];
    st->cin[0] = RM_IN_ZERO, st->cin[1] = RM_IN_ZERO, st->cin[2] = RM_IN_ZERO, st->cin[3] = RM_IN_TEXC;
    st->ain[0] = RM_IN_ZERO, st->ain[1] = RM_IN_ZERO, st->ain[2] = RM_IN_ZERO, st->ain[3] = RM_IN_TEXA;
    if (alpha_k < 1.0F) st->ain[0] = RM_IN_ZERO, st->ain[1] = RM_IN_RAS0A, st->ain[2] = RM_IN_TEXA, st->ain[3] = RM_IN_ZERO;   // alpha = texa * ras0a
    st->cscale = st->ascale = RM_SCALE_1;
    st->cclamp = st->aclamp = 1;
    st->map = 0;
    return d;
}

// Rows on the cliff top: the tallest at the back (toward the sun), shorter ones nearer the camera, each row centred, a row as wide
// as its z allows (the cliff's top narrows toward the sun).
static f32 cliff_half_width(f32 z) { return fminf(fmaxf(58.0F + (z + 965.0F) * 0.30F, 58.0F), 112.0F); }

static int cmp_height(const void *a, const void *b)
{
    f32 x = ((const CastFighter *)a)->h_world, y = ((const CastFighter *)b)->h_world;
    return x < y ? 1 : x > y ? -1 : strcmp(((const CastFighter *)a)->id, ((const CastFighter *)b)->id);
}

static void cast_layout(Cast *c)
{
    qsort(c->f, c->n, sizeof c->f[0], cmp_height);
    const f32 gap = 3.5F, row_dz = 21.0F;
    u32 i = 0, row = 0;
    f32 z0 = -965.0F, zmin = 1e9F, zmax = -1e9F, wmax = 0.0F;
    while (i < c->n) {
        f32 z = z0 + (f32)row * row_dz, avail = 2.0F * cliff_half_width(z) * 0.88F, used = 0.0F;
        u32 j = i;
        while (j < c->n) {
            f32 w = fminf(c->f[j].w_world, fmaxf(c->f[j].h_world * 0.8F, 8.0F)) + gap;
            if (j > i && used + w > avail) break;
            used += w, j++;
        }
        // centre-out: the tallest in the middle, the rest alternating to either side
        u32 n = j - i;
        CastFighter tmp[64];
        for (u32 k = 0; k < n; k++) tmp[k] = c->f[i + k];
        s32 pos_of[64], lo = (s32)(n / 2) - 1, hi = (s32)(n / 2) + 1;
        for (u32 k = 0; k < n; k++) pos_of[k] = k == 0 ? (s32)(n / 2) : ((k % 2 && lo >= 0) || hi >= (s32)n) ? lo-- : hi++;
        f32 x = -used * 0.5F;
        for (u32 k = 0; k < n; k++) {
            CastFighter *f = &c->f[i + (u32)pos_of[k]];
            *f = tmp[k];
        }
        for (u32 k = 0; k < n; k++) {
            CastFighter *f = &c->f[i + k];
            f32 w = fminf(f->w_world, fmaxf(f->h_world * 0.8F, 8.0F)) + gap;
            f->x = x + w * 0.5F;
            x += w;
            f->z = z + (f32)(((k * 7 + row * 3) % 5)) - 2.0F;
            f->row = row;
            zmin = fminf(zmin, f->z), zmax = fmaxf(zmax, f->z);
        }
        wmax = fmaxf(wmax, used);
        i = j, row++;
    }
    c->zc = (zmin + zmax) * 0.5F, c->width = wmax, c->depth = zmax - zmin;
    c->top = 0.0F;
    for (u32 k = 0; k < c->n; k++) c->top = fmaxf(c->top, c->f[k].h_world);
}

static bool cast_load(Cast *c, const char *dir)
{
    if (!read_manifest(c, dir)) {
        fprintf(stderr, "no %s/manifest.toml\n", dir);
        return false;
    }
    rm_init(&c->rm);
    // the soft ground shadow's texture
    u8 *sh = calloc(64 * 64, 4);
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            f32 dx = ((f32)x - 31.5F) / 32.0F, dy = ((f32)y - 31.5F) / 32.0F, r = sqrtf(dx * dx + dy * dy), a = r >= 1.0F ? 0.0F : (1.0F - r) * (1.0F - r) * 1.2F;
            sh[((size_t)y * 64 + (size_t)x) * 4 + 3] = (u8)(fminf(a, 1.0F) * 255.0F);
        }
    s32 shtex = rm_add_texture(&c->rm, 0x5348u, 64, 64, sh);
    u32 w = 0;
    u32 kept = 0;
    for (u32 i = 0; i < c->n; i++) {
        char p[1100];
        snprintf(p, sizeof p, "%s/%s.png", dir, c->f[i].id);
        int iw, ih, ch;
        u8 *px = stbi_load(p, &iw, &ih, &ch, 4);
        if (!px) {
            fprintf(stderr, "cast: %s not readable\n", p);
            continue;
        }
        dilate(px, (u32)iw, (u32)ih);
        c->f[i].img = (u32)iw;
        if (kept != i) c->f[kept] = c->f[i];
        // the texture is owned by the model
        s32 tex = rm_add_texture(&c->rm, rm_hash(0x811C9DC5u, c->f[i].id, strlen(c->f[i].id)), (u16)iw, (u16)ih, px);
        c->f[kept].rot_unused = (f32)tex;
        kept++;
        (void)w;
    }
    c->n = kept;
    cast_layout(c);
    // parts: [0, n) ground shadows, [n, 2n) the figures (slots: n + i the shadows, i the figures; set per frame)
    for (u32 i = 0; i < c->n; i++) {
        CastFighter *f = &c->f[i];
        f32 sw = fminf(f->w_world, f->h_world) * 0.55F + 2.0F;
        u32 part = rm_part_begin(&c->rm);
        quad_draw(c, shtex, c->n + i, -sw, -sw * 0.45F, sw, sw * 0.45F, true, 0.55F);
        rm_part_end(&c->rm, part);
    }
    for (u32 i = 0; i < c->n; i++) {
        CastFighter *f = &c->f[i];
        f32 S = (f32)f->img;
        u32 part = rm_part_begin(&c->rm);
        quad_draw(c, (s32)f->rot_unused, i, (0.0F - f->foot[0]) / f->ppu, (f->foot[1] - S) / f->ppu, (S - f->foot[0]) / f->ppu, f->foot[1] / f->ppu, false, 1.0F);
        rm_part_end(&c->rm, part);
    }
    c->gpu = mesh_upload(&c->rm);
    printf("cast: %u fighters in %u rows, crowd %.0f wide x %.0f deep around z %.0f, tallest %.1f\n", c->n, c->f[c->n - 1].row + 1, (double)c->width,
           (double)c->depth, (double)c->zc, (double)c->top);
    return c->gpu != NULL;
}

// The cast drawn from `eye` (world): shadows, then the figures far to near as upright quads facing the camera.
static int s_sort_n;
static Vec3 s_sort_eye;
static const Cast *s_sort_cast;
static int cmp_far(const void *a, const void *b)
{
    const CastFighter *x = &s_sort_cast->f[*(const u32 *)a], *y = &s_sort_cast->f[*(const u32 *)b];
    f32 dx = x->x - s_sort_eye.x, dz = x->z - s_sort_eye.z, ex = y->x - s_sort_eye.x, ez = y->z - s_sort_eye.z;
    f32 d0 = dx * dx + dz * dz, d1 = ex * ex + ez * ez;
    return d0 < d1 ? 1 : d0 > d1 ? -1 : 0;
}

static void draw_cast(Cast *c, Vec3 eye, const MeshView *v)
{
    static Mat43 pal[256];
    static u32 parts[256], order[128];
    if (c->n * 2 > 256) return;
    for (u32 i = 0; i < c->n; i++) {
        const CastFighter *f = &c->f[i];
        f32 dx = eye.x - f->x, dz = eye.z - f->z, l = sqrtf(dx * dx + dz * dz);
        if (l < 1e-4F) dx = 0.0F, dz = 1.0F, l = 1.0F;
        dx /= l, dz /= l;
        pal[i] = (Mat43){ { { dz, 0, -dx }, { 0, 1, 0 }, { dx, 0, dz }, { f->x, 0.0F, f->z } } };
        pal[c->n + i] = (Mat43){ { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { f->x, 0.15F, f->z } } };
        order[i] = i;
    }
    s_sort_cast = c, s_sort_eye = eye, s_sort_n = (int)c->n;
    qsort(order, c->n, sizeof order[0], cmp_far);
    u32 np = 0;
    for (u32 i = 0; i < c->n; i++) parts[np++] = i;                   // shadows (part i)
    for (u32 i = 0; i < c->n; i++) parts[np++] = c->n + order[i];     // figures, far to near
    mesh_draw(c->gpu, parts, np, pal, c->n * 2, v);
}

// The camera: the original back_cam's pose at `frame`, settling onto the crowd's framing by frame 900 (smoothstep).
typedef struct CamPose { Vec3 pos, fwd; f32 fovy; } CamPose;
static CamPose cast_final_pose(const Cast *c, f32 elev_deg, f32 aspect)
{
    f32 th = tanf(15.0F * 3.14159265F / 180.0F);
    f32 dist = (c->width * 0.5F * 1.12F) / (th * aspect) + c->depth * 0.5F;
    f32 el = elev_deg * 3.14159265F / 180.0F;
    Vec3 tgt = { 0.0F, c->top * 0.42F, c->zc };
    CamPose p;
    p.pos = (Vec3){ 0.0F, tgt.y + dist * sinf(el), tgt.z + dist * cosf(el) };
    p.fwd = (Vec3){ 0.0F, -sinf(el), -cosf(el) };
    p.fovy = 30.0F;
    return p;
}

static void pose_view(const CamPose *p, View *vw, f32 aspect)
{
    f32 view[16];
    Vec3 at = { p->pos.x + p->fwd.x, p->pos.y + p->fwd.y, p->pos.z + p->fwd.z };
    mesh_mat_lookat(view, p->pos, at, (Vec3){ 0, 1, 0 });
    for (int col = 0; col < 4; col++)
        for (int r = 0; r < 3; r++) vw->view[r][col] = view[col * 4 + r];
    vw->fovy = p->fovy, vw->aspect = aspect, vw->znear = 1.0F, vw->zfar = 1.0e6F;
}

// One picture: the kit's scenery then its fighters, seen through `vw`. `fighters` 35 slot placements.
static void render(Scene *s, const Kit *k, f32 frame, const View *vw, u32 w, u32 h, const char *path, bool fighters_only_slots)
{
    (void)fighters_only_slots;
    u32 fw, fh;
    if (gfx_frame_begin(s_gfx, &fw, &fh) != GFX_FRAME_OK) {
        fprintf(stderr, "no frame\n");
        exit(1);
    }
    gfx_clear(0.05F, 0.06F, 0.09F);
    GfxPassDesc pd = gfx_pass_clear(NULL, 0.05F, 0.06F, 0.09F, 1.0F);
    if (!gfx_pass_begin(s_gfx, &pd)) {
        fprintf(stderr, "no pass\n");
        exit(1);
    }
    mesh_viewport(0, 0, (s32)w, (s32)h, true);
    MeshView v, far;
    memset(&v, 0, sizeof v);
    v.tint[0] = v.tint[1] = v.tint[2] = v.tint[3] = 1.0F;
    v.light_dir = (Vec3){ -0.35F, 0.55F, 0.76F };
    v.light_col[0] = v.light_col[1] = v.light_col[2] = 0.55F;
    v.ambient[0] = v.ambient[1] = v.ambient[2] = 0.45F;
    // GX lights are not read (the scene's light sets aren't used): lit the way a stage's fighters are, ambient 1 for scenery
    f32 proj[16], view[16];
    to_gl(view, vw->view);
    mesh_mat_perspective(proj, vw->fovy, vw->aspect, vw->znear, vw->zfar);
    mesh_mat_mul(v.view_proj, proj, view);
    memcpy(v.view, view, sizeof view);
    far = v;
    mesh_mat_perspective(proj, vw->fovy, vw->aspect, vw->znear > 1.0F ? 1.0F : vw->znear, 4.0e6F);
    mesh_mat_mul(far.view_proj, proj, view);
    far.no_depth = true;
    Mat43 *pal = malloc(sizeof *pal * (s->npal ? s->npal : 1));
    for (u32 i = 0; i < s->npal; i++) pal[i] = (Mat43){ { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, 0 } } };
    Mdl *sky = find(s, k->sky), *ground = find(s, k->ground), *posi = find(s, k->posi);
    if (sky) draw_model(s, sky, frame, &far, pal, NULL, false, vw);
    if (ground) draw_model(s, ground, frame, &v, pal, NULL, false, vw);
    if (s_castp) {
        // eye (world) = -R^T t of the view
        const f32(*V)[4] = vw->view;
        Vec3 eye = { -(V[0][0] * V[0][3] + V[1][0] * V[1][3] + V[2][0] * V[2][3]), -(V[0][1] * V[0][3] + V[1][1] * V[1][3] + V[2][1] * V[2][3]),
                     -(V[0][2] * V[0][3] + V[1][2] * V[1][3] + V[2][2] * V[2][3]) };
        draw_cast(s_castp, eye, &v);
    } else if (posi) {
        static RmMtx34 pw[4096];
        pose(posi, frame, pw);
        for (int i = 0; i < 35; i++) {
            char bn[64], mn[96];
            snprintf(bn, sizeof bn, k->slot_fmt, i + 1);
            snprintf(mn, sizeof mn, "%s%s", k->prefix, kFighters[i]);
            s32 b = brawl_mdl_find_bone(&posi->md, bn);
            Mdl *f = find(s, mn);
            if (b < 0 || !f) continue;
            // the slot's position only: its scale (10 in nagashi_posi) and rotation are not applied (--slot-scale keeps the whole bone)
            f32 pl[3][4] = { { 1, 0, 0, pw[b].m[0][3] }, { 0, 1, 0, pw[b].m[1][3] }, { 0, 0, 1, pw[b].m[2][3] } };
            draw_model(s, f, frame, &v, pal, s_slot_full ? &pw[b].m[0][0] : &pl[0][0], s_billboard, vw);
        }
    }
    gfx_pass_end(s_gfx);
    save(w, h, path);
    gfx_frame_submit(s_gfx);
    mesh_frame_end();
    free(pal);
}

// --dump-light FILE: the back camera's scene lighting (SCN0 0) at a few frames as TOML (world space).
static void dump_light(Scene *s, const char *path)
{
    FILE *fp = fopen(path, "w");
    if (!fp) return;
    fprintf(fp, "# Brawl boot intro, cliff scene (StgOpeningSunset00_back_cam, SCN0 0): light sets and fog from the SCN0.\n"
                "# dir_to_light is the unit world-space direction toward each light (positional lights: from their position toward the aim).\n"
                "# cam_forward is the camera's world-space view direction. dot_cam_forward > 0: the light is on the far side, in front of the\n"
                "# camera (the sunset side: backlight / rim on fighters seen from behind); < 0: behind the camera, lighting what the camera sees.\n"
                "# Material use: gake (cliff) lset 1 fog 2; StgOpeningSunset (sky/sea) lset 0 or -1, fog 0/2/-1; the bk_* fighters use\n"
                "# lset 20 (the fighters' set, as in every Brawl stage) with fog 4 where present (none in this SCN0 at these frames).\n");
    static const f32 frames[] = { 600.0F, 750.0F, 900.0F };
    for (u32 fi = 0; fi < 3; fi++) {
        BrawlSceneCamera cam;
        brawl_scn_camera(&s->bres, s->scn[0], 0, frames[fi], &cam);
        f32 fw[3] = { -cam.view[2][0], -cam.view[2][1], -cam.view[2][2] };
        fprintf(fp, "\n[frame%d]\ncam_pos = [%.1f, %.1f, %.1f]\ncam_forward = [%.4f, %.4f, %.4f]\ncam_fovy = %.2f\n", (int)frames[fi], (double)cam.pos.x,
                (double)cam.pos.y, (double)cam.pos.z, (double)fw[0], (double)fw[1], (double)fw[2], (double)cam.fovy);
        for (s32 ls = 0; ls < 24; ls++) {
            BrawlLightSet L;
            if (!brawl_scn_lights(&s->bres, s->scn[0], frames[fi], ls, &L) || (!L.n && !L.have_amb)) continue;
            fprintf(fp, "\n[frame%d.lset%d]\nambient = [%.3f, %.3f, %.3f]\nnlights = %u\n", (int)frames[fi], (int)ls, (double)L.amb[0], (double)L.amb[1],
                    (double)L.amb[2], L.n);
            for (u32 k = 0; k < L.n; k++) {
                const BrawlLight *l = &L.l[k];
                Vec3 d = l->type == BRAWL_LIGHT_INFINITE ? l->pos : (Vec3){ -l->dir.x, -l->dir.y, -l->dir.z };
                fprintf(fp, "light%u = { type = \"%s\", color = [%.3f, %.3f, %.3f], dir_to_light = [%.4f, %.4f, %.4f], dot_cam_forward = %.3f%s }\n", k,
                        l->type == BRAWL_LIGHT_INFINITE ? "infinite" : l->type == BRAWL_LIGHT_SPOT ? "spot" : "point", (double)l->col[0], (double)l->col[1],
                        (double)l->col[2], (double)d.x, (double)d.y, (double)d.z, (double)(d.x * fw[0] + d.y * fw[1] + d.z * fw[2]),
                        l->type == BRAWL_LIGHT_INFINITE ? "" : ", note = \"positional light; direction is from its position to the aim\"");
            }
        }
        for (s32 fg = 0; fg < 8; fg++) {
            BrawlFog F;
            if (!brawl_scn_fog(&s->bres, s->scn[0], frames[fi], fg, &F)) continue;
            fprintf(fp, "\n[frame%d.fog%d]\ntype = %u   # GX fog type (5 = exp2)\nstart = %.0f\nend = %.0f\ncolor = [%.3f, %.3f, %.3f]\n", (int)frames[fi], (int)fg,
                    F.type, (double)F.start, (double)F.end, (double)F.col[0], (double)F.col[1], (double)F.col[2]);
        }
    }
    fclose(fp);
    printf("wrote %s\n", path);
}

static void info(Scene *s)
{
    for (u32 i = 0; i < s->n; i++) {
        Mdl *m = &s->mdl[i];
        if (!strncmp(m->name, "bil_", 4) || !strncmp(m->name, "bk_", 3)) {
            if (strcmp(m->name, "bil_mario") && strcmp(m->name, "bk_mario")) continue;
        }
        printf("model %-28s bones %3u draws %2u clip %s vis0 %s\n", m->name, m->md.nbones, m->md.ndraws, m->clip ? "y" : "-", m->vis0 ? "y" : "-");
        printf("    bounds %.1f %.1f %.1f .. %.1f %.1f %.1f\n", (double)m->md.bmin.x, (double)m->md.bmin.y, (double)m->md.bmin.z,
               (double)m->md.bmax.x, (double)m->md.bmax.y, (double)m->md.bmax.z);
        u32 lim = m->md.nbones < 6 ? m->md.nbones : 6;
        if (!strncmp(m->name, "back_posi", 9) || !strncmp(m->name, "nagashi_posi", 12)) lim = m->md.nbones;
        for (u32 b = 0; b < lim; b++) {
            const BrawlMdlBone *bn = &m->md.bone[b];
            printf("    bone %2u %-16s bb %u flags %05x rest pos %9.2f %9.2f %9.2f scale %.2f %.2f %.2f rot %.1f %.1f %.1f\n", b, bn->name, bn->bbmode,
                   bn->flags, (double)m->rest[b].m[0][3], (double)m->rest[b].m[1][3], (double)m->rest[b].m[2][3], (double)bn->s.x, (double)bn->s.y,
                   (double)bn->s.z, (double)bn->r_deg.x, (double)bn->r_deg.y, (double)bn->r_deg.z);
        }
    }
    for (u32 k = 0; k < s->nscn; k++) {
        bool loop;
        const u8 *scn = s->scn[k];
        u32 nf = brawl_scn_frames(scn, &loop);
        printf("scn %u: frames %u loop %d cameras %u\n", k, nf, loop, brawl_scn_camera_count(&s->bres, scn));
        for (u32 c = 0; c < brawl_scn_camera_count(&s->bres, scn); c++) {
            const char *n = brawl_scn_camera_name(&s->bres, scn, c);
            for (u32 f = 0; f <= nf; f += nf / 4 ? nf / 4 : 1) {
                BrawlSceneCamera cam;
                brawl_scn_camera(&s->bres, scn, c, (f32)f, &cam);
                printf("  cam %u %s f%u: %s pos %.1f %.1f %.1f  %s %.1f %.1f %.1f  fovy %.2f aspect %.3f near %.1f far %.1f\n", c, n, f, cam.aim ? "aim" : "rot",
                       (double)cam.pos.x, (double)cam.pos.y, (double)cam.pos.z, cam.aim ? "at" : "deg", (double)cam.target.x, (double)cam.target.y,
                       (double)cam.target.z, (double)cam.fovy, (double)cam.aspect, (double)cam.znear, (double)cam.zfar);
            }
        }
    }
}

int main(int argc, char **argv)
{
    const char *iso = getenv("BRAWL_ISO"), *out = "/tmp/brawl_intro/render", *path = "menu/titleloop/sunset_en.brres";
    bool want_info = false;
    s32 nshots = 5;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "--file") && i + 1 < argc) path = argv[++i];
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) nshots = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--info")) want_info = true;
        else if (!strcmp(argv[i], "--dump-light") && i + 1 < argc) s_dump_light = argv[++i];
        else if (!strcmp(argv[i], "--ult-cast") && i + 1 < argc) s_ult_cast = argv[++i];
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) sscanf(argv[++i], "%ux%u", &s_fw, &s_fh);
        else if (!strcmp(argv[i], "--no-bb")) s_billboard = false;
        else if (!strcmp(argv[i], "--slot-scale")) s_slot_full = true;
        else if (!strcmp(argv[i], "--stand-in-light")) s_stand_in = true;   // the old fixed light (before/after comparisons)
        else {
            fprintf(stderr, "usage: brawlintroshot [--iso ISO] [--out DIR] [--file PATH] [--frames N] [--info] [--no-bb] [--slot-scale]\n");
            return 2;
        }
    }
    if (!iso || !*iso) iso = SM_IMAGE_BRAWL();
    char err[256];
    if (brawl_open(iso, err, sizeof err)) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    u32 size;
    u8 *file = brawl_fs_read(brawl_fs(), path, &size);
    if (!file) {
        fprintf(stderr, "no %s on the disc\n", path);
        return 1;
    }
    rm_mkdirs(out);
    gfx_backend_select_from_env();
    gfx_headless_hints();   // never shown, never activated: frames go to an offscreen target
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    const u32 W = s_ult_cast ? s_fw : 1280, H = s_ult_cast ? s_fh : 720;
    s_fw = W;
    gfx_pre_window_setup();
    SDL_Window *win = SDL_CreateWindow("brawlintroshot", (int)W, (int)H, gfx_window_flags() | SDL_WINDOW_HIDDEN);
    if (!win) {
        fprintf(stderr, "window: %s\n", SDL_GetError());
        return 1;
    }
    s_gfx = gfx_device_create(win, false);
    if (!s_gfx || !gfx_set_offscreen(s_gfx, W, H) || !mesh_init()) {
        fprintf(stderr, "no graphics device\n");
        return 1;
    }
    Scene *s = malloc(sizeof *s);
    scene_load(s, file, size);
    printf("loaded %u models, %u palette slots, %u SCN0\n", s->n, s->npal, s->nscn);
    if (want_info) info(s);
    if (!s->nscn) return 1;
    if (s_dump_light) {
        dump_light(s, s_dump_light);
        return 0;
    }
    bool loop;
    u32 nf = brawl_scn_frames(s->scn[0], &loop);
    if (s_ult_cast) {
        s_bres = &s->bres, s_scn = s->scn[0];
        static Cast cast;
        if (!cast_load(&cast, s_ult_cast)) return 1;
        s_castp = &cast;
        const f32 aspect = (f32)W / (f32)H;
        const Kit *k = &kKits[1];
        const f32 frames[5] = { 0, 300, 600, 900, 1200 };
        for (int q = 0; q < 6; q++) {
            f32 frame = q < 5 ? frames[q] : 900.0F;
            BrawlSceneCamera cam;
            if (!brawl_scn_camera(&s->bres, s->scn[0], 0, frame, &cam)) continue;
            CamPose a, b = cast_final_pose(&cast, q == 5 ? 12.0F : 15.0F, aspect), p;
            a.pos = cam.pos, a.fwd = (Vec3){ -cam.view[2][0], -cam.view[2][1], -cam.view[2][2] }, a.fovy = cam.fovy;
            f32 u = q == 5 ? 1.0F : frame >= 800.0F ? 1.0F : frame / 800.0F;
            u = u * u * (3.0F - 2.0F * u);
            p.pos = (Vec3){ a.pos.x + (b.pos.x - a.pos.x) * u, a.pos.y + (b.pos.y - a.pos.y) * u, a.pos.z + (b.pos.z - a.pos.z) * u };
            p.fwd = (Vec3){ a.fwd.x + (b.fwd.x - a.fwd.x) * u, a.fwd.y + (b.fwd.y - a.fwd.y) * u, a.fwd.z + (b.fwd.z - a.fwd.z) * u };
            f32 fl = sqrtf(p.fwd.x * p.fwd.x + p.fwd.y * p.fwd.y + p.fwd.z * p.fwd.z);
            p.fwd = (Vec3){ p.fwd.x / fl, p.fwd.y / fl, p.fwd.z / fl };
            p.fovy = a.fovy + (b.fovy - a.fovy) * u;
            View vw;
            pose_view(&p, &vw, aspect);
            char path[1024];
            if (q < 5) snprintf(path, sizeof path, "%s/cast_f%04d.png", out, (int)frame);
            else snprintf(path, sizeof path, "%s/cast_hero.png", out);
            render(s, k, frame, &vw, W, H, path, false);
        }
        {   // the layout from straight above
            View vw;
            f32 view[16], h = cast.depth * 1.25F + 60.0F;
            Vec3 c0 = { 0.0F, 0.0F, cast.zc };
            mesh_mat_lookat(view, (Vec3){ c0.x, h * 1.7F, c0.z + 0.01F }, c0, (Vec3){ 0, 0, -1 });
            for (int col = 0; col < 4; col++)
                for (int r = 0; r < 3; r++) vw.view[r][col] = view[col * 4 + r];
            vw.fovy = 40.0F, vw.aspect = aspect, vw.znear = 1.0F, vw.zfar = 1.0e6F;
            char path[1024];
            snprintf(path, sizeof path, "%s/cast_top.png", out);
            render(s, k, 600.0F, &vw, W, H, path, false);
        }
        gfx_device_destroy(s_gfx);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 0;
    }
    for (u32 sc = 0; sc < s->nscn; sc++) for (u32 c = 0; c < brawl_scn_camera_count(&s->bres, s->scn[sc]); c++) {
        const u8 *scn = s->scn[sc];
        s_bres = &s->bres, s_scn = scn;
        const char *cn = brawl_scn_camera_name(&s->bres, scn, c);
        nf = brawl_scn_frames(scn, &loop);
        // the 4:3 cameras draw at 4:3, the others at the camera's own aspect (16:9)
        for (int ki = 0; ki < 2; ki++) {
            for (s32 q = 0; q < nshots; q++) {
                f32 frame = nshots > 1 ? (f32)nf * (f32)q / (f32)(nshots - 1) : 0.0F;
                BrawlSceneCamera cam;
                if (!brawl_scn_camera(&s->bres, scn, c, frame, &cam)) continue;
                View vw;
                memcpy(vw.view, cam.view, sizeof vw.view);
                vw.fovy = cam.fovy, vw.aspect = cam.aspect > 0.1F ? cam.aspect : 16.0F / 9.0F, vw.znear = cam.znear, vw.zfar = cam.zfar;
                u32 w = (u32)((f32)H * vw.aspect + 0.5F);
                if (w > W) w = W;
                char p[1024];
                snprintf(p, sizeof p, "%s/%s%s__%s_f%04d.png", out, cn, vw.aspect < 1.5F ? "_4x3" : "", kKits[ki].name, (int)(frame + 0.5F));
                render(s, &kKits[ki], frame, &vw, w, H, p, false);
            }
        }
    }
    // overviews: a free camera over each kit's slots
    for (int ki = 0; ki < 2; ki++) {
        const Kit *k = &kKits[ki];
        Mdl *posi = find(s, k->posi);
        if (!posi) continue;
        Vec3 c = { 0, 0, 0 }, lo = { 1e9F, 1e9F, 1e9F }, hi = { -1e9F, -1e9F, -1e9F };
        u32 n = 0;
        for (int i = 1; i <= 35; i++) {
            char bn[64];
            snprintf(bn, sizeof bn, k->slot_fmt, i);
            s32 b = brawl_mdl_find_bone(&posi->md, bn);
            if (b < 0) continue;
            f32 *t = (f32[]){ posi->rest[b].m[0][3], posi->rest[b].m[1][3], posi->rest[b].m[2][3] };
            for (int a = 0; a < 3; a++) {
                (&c.x)[a] += t[a];
                if (t[a] < (&lo.x)[a]) (&lo.x)[a] = t[a];
                if (t[a] > (&hi.x)[a]) (&hi.x)[a] = t[a];
            }
            n++;
        }
        if (!n) continue;
        for (int a = 0; a < 3; a++) (&c.x)[a] /= (f32)n;
        f32 ext = fmaxf(fmaxf(hi.x - lo.x, hi.y - lo.y), hi.z - lo.z);
        if (ext < 10.0F) ext = 10.0F;
        f32 dist = ext * 1.6F;
        View vw;
        // looks at the middle of the slots from the front-right and above (the slots' own front is down +z)
        f32 view[16];
        mesh_mat_lookat(view, (Vec3){ c.x + dist * 0.5F, c.y + dist * 0.45F, c.z + dist }, c, (Vec3){ 0, 1, 0 });
        for (int col = 0; col < 4; col++)
            for (int r = 0; r < 3; r++) vw.view[r][col] = view[col * 4 + r];
        vw.fovy = 40.0F, vw.aspect = 16.0F / 9.0F, vw.znear = dist * 0.02F, vw.zfar = dist * 20.0F;
        char p[1024];
        snprintf(p, sizeof p, "%s/overview_%s.png", out, k->name);
        s_bres = &s->bres, s_scn = s->scn[0];
        render(s, k, (f32)nf * 0.5F, &vw, W, H, p, false);
        // and from straight above
        mesh_mat_lookat(view, (Vec3){ c.x, c.y + dist * 1.2F, c.z + 0.01F }, c, (Vec3){ 0, 0, -1 });
        for (int col = 0; col < 4; col++)
            for (int r = 0; r < 3; r++) vw.view[r][col] = view[col * 4 + r];
        snprintf(p, sizeof p, "%s/overview_%s_top.png", out, k->name);
        render(s, k, (f32)nf * 0.5F, &vw, W, H, p, false);
    }
    gfx_device_destroy(s_gfx);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
