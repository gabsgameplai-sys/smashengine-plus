// hudgame_melee.c — Melee's players' damage panels (hudgame.h): the series emblem in the player's colour, the damage digits
// that shake when hit, redden as the damage climbs and burst apart on a KO, and the stock icons over them, all the HUD's
// own models from the user's disc (IfAll.usd / .dat), drawn under the HUD's camera as the game does.
//
// What the game does (ref: melee src/melee/if/ifall.c, ifstatus.c, ifstock.c; gm/gm_1601.c):
//   - ifAll_802F390C loads IfAll's ScInfDmg_scene_data: its model 0 is a joint tree of places (ifAll_802F370C: joints
//     2..5 the four players' panels, 6 and 7 two more for five or six; 8..10 three players', 11..12 two players', 9 one's),
//     its camera 0 the HUD's camera (GX link 11 under it) and its light 0. ifStatus_802F665C(4) in a VS match: each port's
//     panel at its own place (ifAll_802F343C), whoever plays.
//   - The digits (ifStatus_802F5EC0): DmgNum_scene_models, a root whose four children are the hundreds, tens, ones and
//     "%" (IfDamagePlace); animation set 0 from frame 0 when the panel appears (the match start, each revival). Each
//     frame (ifStatus_802F5B48, ifStatus_802F4EDC): the damage truncated to 0..999; a digit's texture is the first
//     child's texture animation at frame 2 * digit (rate 0); the hundreds hidden under 100, the tens under 10; a "1" is
//     narrower, so the digits left of a 1 move right by 0.5069 and the "%" left; the colour (the four digits' material
//     diffuse) runs from white (0%) to 0x500000 (300%) linearly; a rise in damage shakes every digit for 10 frames
//     (ifStatus_802F4B84: each digit's x and y its base plus a random +-mag, pushed 0.2028 away from zero, mag = 0.1014
//     * the rise, clamped 0.1014..1.5207; the 10th frame puts them back); a fall (healing) plays animation set 1.
//   - On a KO (ifStatus_802F6948 from Player_UpdateKOsBySlot) the digits burst (PercentOnDeathAnimationThink): each gets
//     a velocity x +-(0.6083 r + 0.3041) (alternating sides) and y 0.8110 r + 1.2165, then moves by it every frame
//     (x while |x| < 100, y while y > -100) as y loses 0.2028 a frame; the digits keep the percent they had. The
//     revival (Player_80032070 -> ifStatus_802F6E1C) puts a new panel up (set 0 again, the damage now 0).
//   - The emblem (ifStatus_802F61FC): DmgMrk_scene_models at the panel's place + 0.25 in x, its texture animation at
//     frame hud index + 0.5 (gm_80168B34; Master Hand and Giga Bowser show the wireframes' 26), its diffuse the
//     player's colour (gm_80160968(gm_80160854): P1 red, P2 blue, P3 yellow, P4 green, a CPU grey).
//   - The stocks (ifStock_802F98E8 / ifStock_802F8298): Stc_scemdls[0] at the panel's place; joints 1..5 the stock icons
//     (texture frame hud index + 30 * costume, gm_80168BF8; Sheik 0x19), each lost one playing its joint animation from
//     frame 1 to 10 (the effect 0x474 it spawns isn't drawn); past five stocks one icon and "x" with the count's digits
//     (joint 14 the group, 15 the ones, 16 the tens, as joint-animation frames); joint 8 (the coin count) hidden.
// Here: the same models posed and coloured the same way at the World's tick. Reactions (the shake, the healing animation,
// the burst, a lost stock) come from the change in each port's damage, stocks and KOs since the frame drawn last
// (HgPort), so they're presentation only and a rollback redraws them; the random numbers are a hash of the port and tick.
// The player tags over the fighters (melee_tag; ref: if/ifnametag.c NameTag_Create, fn_802FCC44, un_802FC9B4): IfAll's
// ScInfPnm_scene_models (a label over an arrow, the label's texture and the model's colour picked by its animation frame: a
// human's port frame un_803F98B8[port][3], 0 "1P" red, 5 "2P" blue, 10 "3P" yellow, 15 "4P" green; a CPU's 18, a grey "CP")
// under the name tags' camera (640 x 480, one unit a pixel) at 10 times its size; its root at the fighter's position raised
// by its name_tag_height less 2.5 (Player_800360D8; ftLib_GetNameTagHeight), through the match camera. Shown (fn_802FCC44)
// from the countdown to GO (un_802FD404 .. un_802FD428), then only once the fighter's x209A is down to 1 (ftLib_80086F4C,
// HgTagWait): Wait sets ftCommonData x5F0 on entry (ft_8008A348), Squat (and SquatWait after it) and CliffCatch (and CliffWait
// after it) the same, a launch of knockback x5E8 or more x5EC (ftCo_Damage), the revival and the star KO 1; a motion change
// clears it (Fighter_ChangeMotionState) unless Ft_MF_SkipNametagVis (the jumps in the air, DownBound, FlyReflect,
// RebirthWait, SquatWait, CliffWait). Only the player's own fighter (Player_LoadPlayerCoords: transformed[0]): Nana has none.
// Not drawn: the name tags (the sessions have none), the team colours (no teams), the 1P modes' heart.
// A fighter from another game shows the wireframes' emblem frame and its own game's stock icon (2D, over the icons'
// places); a fighter whose game has no stock art keeps a port-coloured square.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "backdrop.h"
#include "camera.h"
#include "debug_world.h"
#include "hud.h"
#include "hudgame.h"
#include "manifest.h"
#include "melee_dat.h"
#include "melee_fighters.h"
#include "melee_game.h"
#include "melee_hsd.h"
#include "melee_model.h"
#include "mesh.h"
#include "models.h"
#include "sm_be.h"

#define HG_LIGHTS 4
#define HG_NUM_SETS 2
enum { D_HUNDREDS, D_TENS, D_ONES, D_PERCENT, D_N };   // IfDamagePlace
enum { STC_ICON0 = 1, STC_ICONS = 5, STC_COINS = 8, STC_MANY = 14, STC_MANY_ONES = 15, STC_MANY_TENS = 16, STC_J = 17 };
#define EMBLEM_WIRE 26   // gm_80168B34(CKind_Boy): the wireframes' frame

typedef struct HgModel {
    HsdModel hsd;
    HsdAnimLib *anim;
    MeshGpu *gpu;
    u32 nsets;
    s32 *dobj_part;
    u8 *was_mat;
    HsdAnimSlot *slot;    // per joint: what its joint animation plays
    HsdAnimSlot *mslot;   // per DObj: what its material animation plays
    s32 *msrc;            // per DObj: whose material (the digits all take the first child's texture animation)
    u8 *difon;            // per DObj: its diffuse replaced by dif
    u8 (*dif)[4];
    HsdPose pose;
    Mat43 *pal;
    u32 *parts;
    f32 end[HG_NUM_SETS];   // each set's last frame
    bool ok;
} HgModel;

typedef struct HgPort {
    bool seen;
    u32 last_t;
    s32 pct;              // the damage shown (0..999)
    s32 stocks;
    u16 kos;
    u32 spawn_t0;         // set 0 from here (the match start, a revival)
    bool heal;            // set 1 from heal_t0
    u32 heal_t0;
    bool shake;           // shaking from shake_t0 by shake_mag
    u32 shake_t0;
    f32 shake_mag;
    bool burst;           // the digits burst at ko_t0, showing ko_pct
    bool ko_cap;          // their places at the KO taken (ko_x, ko_y)
    u32 ko_t0;
    s32 ko_pct;
    f32 ko_x[D_N], ko_y[D_N];
    u32 lost_t0[STC_ICONS];   // when each stock icon went (0: not lost)
    // the panel's stock icons in GL pixels this frame (for a cross-game fighter's 2D icons)
    s32 nicons;
    f32 icon_px[STC_ICONS][2], icon_size;
} HgPort;

struct HgState {
    DataArena a;
    MeleeDat d;
    HgModel num, mrk, stc;
    s32 digit_j[D_N];     // DmgNum's root children
    s32 digit_d[D_N];     // their first DObjs
    Vec3 place[HG_MAX_PLAYERS];   // the players' panel places (ScInfDmg model 0, joints 2..5 for P1..P4; P5..P8 a second row above)
    u16 proj;
    Vec3 eye, at;
    f32 roll, znear, zfar, p[4];
    MeleeLight lights[HG_LIGHTS];
    u32 nlights;
    HgPort port[HG_MAX_PLAYERS];
    bool tag_ok;          // ScInfPnm read: its label's and arrow's boxes (melee_tag)
    f32 tag_box[2][4];
    HgTagWait tag[HG_MAX_PLAYERS];
    u32 fb_w, fb_h;       // the viewport present drew into
    bool dump;            // $SM_HUD_MELEE_DUMP: the models and each reaction logged
};

static bool in_arena(const DataArena *a, DataAddr v, u32 n) { return v >= a->base && v - a->base <= a->used && a->used - (v - a->base) >= n; }
static u32 R32(const DataArena *a, DataAddr v) { return in_arena(a, v, 4) ? be_u32(data_ptr(a, v)) : 0; }
static f32 RF(const DataArena *a, DataAddr v) { return in_arena(a, v, 4) ? be_f32(data_ptr(a, v)) : 0.0F; }

static void model_free(HgModel *m)
{
    if (m->gpu) mesh_destroy(m->gpu);
    hsd_anim_free(m->anim);
    hsd_pose_free(&m->pose);
    hsd_model_close(&m->hsd);
    free(m->dobj_part), free(m->was_mat), free(m->slot), free(m->mslot), free(m->msrc), free(m->difon), free(m->dif);
    free(m->pal), free(m->parts);
    memset(m, 0, sizeof *m);
}

static void melee_hud_destroy(HgState *g)
{
    if (!g) return;
    model_free(&g->num), model_free(&g->mrk), model_free(&g->stc);
    data_arena_free(&g->a);
    free(g);
}

// A DynamicModelDesc (sc/types.h: joint, anims, matanims, shapeanims: each a list of sets) with its first nsets sets.
static bool model_load(HgState *g, HgModel *m, DataAddr desc, u32 nsets)
{
    const DataArena *a = &g->a;
    DataAddr joint = R32(a, desc), al = R32(a, desc + 4), ml = R32(a, desc + 8);
    DataAddr aj[HG_NUM_SETS] = { 0 }, mj[HG_NUM_SETS] = { 0 };
    for (u32 k = 0; k < nsets; k++) {
        aj[k] = al ? R32(a, al + 4u * k) : 0;
        mj[k] = ml ? R32(a, ml + 4u * k) : 0;
        if (k && !aj[k] && !mj[k]) { nsets = k; break; }
    }
    if (!joint || !hsd_model_open(&m->hsd, a, joint, mj[0])) return false;
    HsdModel *h = &m->hsd;
    RmModel rm;
    rm_init(&rm);
    m->anim = hsd_anim_compile(h, &rm, joint, aj, mj, NULL, nsets);
    m->nsets = nsets;
    u32 nd = h->ndobj ? h->ndobj : 1, nj = h->tree.n ? h->tree.n : 1;
    m->dobj_part = malloc(sizeof *m->dobj_part * nd);
    m->was_mat = calloc(nd, 1);
    m->parts = malloc(sizeof *m->parts * nd);
    m->slot = malloc(sizeof *m->slot * nj);
    m->mslot = malloc(sizeof *m->mslot * nd);
    m->msrc = malloc(sizeof *m->msrc * nd);
    m->difon = calloc(nd, 1);
    m->dif = calloc(nd, sizeof *m->dif);
    for (u32 i = 0; i < h->ndobj; i++) m->dobj_part[i] = hsd_model_dobj(h, i, &rm, 0.0F, NULL);
    m->pal = calloc(h->skin.nslots ? h->skin.nslots : 1, sizeof *m->pal);
    hsd_pose_init(&m->pose, h->tree.n);
    m->gpu = mesh_upload(&rm);
    rm_free(&rm);
    if (!m->anim || !m->gpu) return false;
    for (u32 k = 0; k < nsets && k < HG_NUM_SETS; k++) {
        m->end[k] = 0.0F;
        for (u32 j = 0; j < h->tree.n; j++)
            for (u32 mask = 1; mask <= 2; mask++) {
                f32 e = hsd_anim_end(m->anim, h, k, j, mask);
                if (e > m->end[k]) m->end[k] = e;
            }
    }
    m->ok = true;
    return true;
}

// Every joint and DObj back to set `set` from frame `start` at `rate` from clock t0, own materials, own colours.
static void model_reset(HgModel *m, s16 set, f32 t0, f32 start, f32 rate)
{
    const HsdModel *h = &m->hsd;
    for (u32 j = 0; j < h->tree.n; j++) m->slot[j] = (HsdAnimSlot){ set, 0, 3, t0, start, rate };
    for (u32 d = 0; d < h->ndobj; d++) m->mslot[d] = m->slot[h->djoint[d]], m->msrc[d] = (s32)d, m->difon[d] = 0;
}

// Joint j's subtree (depth first: j .. j + n - 1) set to one slot / hidden.
static void subtree_slot(HgModel *m, s32 j, HsdAnimSlot s)
{
    if (j < 0 || (u32)j >= m->hsd.tree.n) return;
    u32 n = hsd_anim_subtree(m->anim, (u32)j);
    for (u32 k = 0; k < n && (u32)j + k < m->hsd.tree.n; k++) m->slot[(u32)j + k] = s;
    for (u32 d = 0; d < m->hsd.ndobj; d++)
        if (m->hsd.djoint[d] >= j && (u32)m->hsd.djoint[d] < (u32)j + n) m->mslot[d] = s;
}

static void subtree_hide(HgModel *m, s32 j, bool hide)
{
    if (j < 0 || (u32)j >= m->hsd.tree.n) return;
    u32 n = hsd_anim_subtree(m->anim, (u32)j);
    for (u32 k = 0; k < n && (u32)j + k < m->hsd.tree.n; k++) m->pose.hidden[(u32)j + k] |= hide;
}

static s32 first_dobj(const HgModel *m, s32 j)
{
    for (u32 d = 0; d < m->hsd.ndobj; d++)
        if (m->hsd.djoint[d] == j) return (s32)d;
    return -1;
}

// The nth child of joint `parent` (ifStatus_802F6194), -1 if none.
static s32 child_of(const HgModel *m, s32 parent, s32 n)
{
    for (u32 j = (u32)parent + 1; j < m->hsd.tree.n; j++)
        if (m->hsd.tree.parent[j] == parent && n-- == 0) return (s32)j;
    return -1;
}

// HSD_CameraDesc (cobj.h), as readygo_melee.c reads the same camera.
static bool camera_load(HgState *g, DataAddr cam)
{
    const DataArena *a = &g->a;
    if (!cam || !in_arena(a, cam, 0x40)) return false;
    g->proj = (u16)(R32(a, cam + 4) & 0xFFFFu);
    DataAddr e = R32(a, cam + 0x18), i = R32(a, cam + 0x1C);
    if (!e || !i || (g->proj != 1 && g->proj != 3)) return false;
    g->eye = (Vec3){ RF(a, e + 4), RF(a, e + 8), RF(a, e + 12) };
    g->at = (Vec3){ RF(a, i + 4), RF(a, i + 8), RF(a, i + 12) };
    g->roll = RF(a, cam + 0x20);
    g->znear = RF(a, cam + 0x28), g->zfar = RF(a, cam + 0x2C);
    for (int k = 0; k < 4; k++) g->p[k] = RF(a, cam + 0x30 + 4u * (u32)k);
    return g->zfar > g->znear;
}

static void model_dump(const char *what, const HgModel *m)
{
    const HsdModel *h = &m->hsd;
    SDL_Log("hud melee: %s: %u joints, %u dobjs, %u sets, ends %.0f %.0f", what, (unsigned)h->tree.n, (unsigned)h->ndobj,
            (unsigned)m->nsets, (double)m->end[0], (double)m->end[1]);
    for (u32 j = 0; j < h->tree.n; j++) {
        u32 nd = 0;
        for (u32 d = 0; d < h->ndobj; d++) nd += h->djoint[d] == (s16)j;
        SDL_Log("  j%-2u parent %2d dobjs %u t %.3f %.3f %.3f s %.2f %.2f flags %x end0 %.0f end1 %.0f", (unsigned)j, (int)h->tree.parent[j],
                (unsigned)nd, (double)h->tree.t[j].x, (double)h->tree.t[j].y, (double)h->tree.t[j].z, (double)h->tree.s[j].x,
                (double)h->tree.s[j].y, (unsigned)h->tree.flags[j], (double)hsd_anim_end(m->anim, h, 0, j, 3),
                m->nsets > 1 ? (double)hsd_anim_end(m->anim, h, 1, j, 3) : -1.0);
    }
}

typedef struct HgView {
    MeshView v;
    s32 gx, gy, gw, gh;   // the game's 4:3 screen in GL pixels
} HgView;

static void project(const HgView *hv, Vec3 p, f32 out[2]);

static HgState *melee_hud_create(char *err, size_t errlen)
{
    if (!melee_is_open()) {
        snprintf(err, errlen, "Melee's disc isn't open");
        return NULL;
    }
    const char *file = "IfAll.usd";   // (ifAll_802F390C: "IfAll" through lbArchive_80016F80, the .usd on a US disc)
    u32 size = 0;
    u8 *buf = melee_read_file(file, &size);
    if (!buf) buf = melee_read_file(file = "IfAll.dat", &size);
    if (!buf) {
        snprintf(err, errlen, "no IfAll.usd / .dat on the disc");
        return NULL;
    }
    HgState *g = calloc(1, sizeof *g);
    data_arena_init(&g->a, size + 256);
    bool ok = melee_dat_load(&g->a, buf, size, &g->d);
    free(buf);
    DataAddr scene = ok ? melee_dat_root(&g->d, "ScInfDmg_scene_data") : 0;
    DataAddr num = ok ? melee_dat_root(&g->d, "DmgNum_scene_models") : 0;
    DataAddr mrk = ok ? melee_dat_root(&g->d, "DmgMrk_scene_models") : 0;
    DataAddr stc = ok ? melee_dat_root(&g->d, "Stc_scemdls") : 0;
    if (!scene || !num || !mrk || !stc) {
        snprintf(err, errlen, "%s: no ScInfDmg_scene_data / DmgNum / DmgMrk / Stc_scemdls", file);
        melee_hud_destroy(g);
        return NULL;
    }
    // SceneDesc (sc/types.h): models, cameras, lights
    DataAddr cams = R32(&g->a, scene + 4);
    if (!cams || !camera_load(g, R32(&g->a, cams))) {
        snprintf(err, errlen, "%s: ScInfDmg_scene_data has no camera this reads", file);
        melee_hud_destroy(g);
        return NULL;
    }
    g->nlights = melee_lights_load(&g->a, R32(&g->a, scene + 8), 1.0F, g->lights, HG_LIGHTS);
    // the places: model 0's joints 2..5, world positions at rest (ifAll_802F370C: lb_80011E24 + lb_8000B1CC)
    DataAddr models = R32(&g->a, scene);
    DataAddr place_joint = models ? R32(&g->a, R32(&g->a, models)) : 0;
    HsdTree tree;
    memset(&tree, 0, sizeof tree);
    if (!place_joint || !hsd_tree_load(&g->a, place_joint, &tree) || tree.n < 6) {
        snprintf(err, errlen, "%s: ScInfDmg_scene_data's places didn't load", file);
        hsd_tree_free(&tree);
        melee_hud_destroy(g);
        return NULL;
    }
    hsd_tree_world(&tree);
    for (s32 i = 0; i < 4; i++) {
        const RmMtx34 *w = &tree.world[2 + i];
        g->place[i] = (Vec3){ w->m[0][3], w->m[1][3], w->m[2][3] };
    }
    hsd_tree_free(&tree);
    // P5..P8 have no joints in ScInfDmg: a second row above P1..P4, shifted along the HUD camera's up axis so that the
    // 640x480 HUD screen puts it 60 px higher (a panel row).
    {
        HgView hv;
        memset(&hv, 0, sizeof hv);
        hv.gw = 640, hv.gh = 480;
        f32 proj[16];
        if (g->proj == 1) mesh_mat_perspective(proj, g->p[0], 4.0F / 3.0F, g->znear, g->zfar);
        else {
            const f32 l = g->p[2], r = g->p[3], b = g->p[1], tp = g->p[0], n = g->znear, f = g->zfar;
            memset(proj, 0, sizeof proj);
            proj[0] = 2.0F / (r - l), proj[5] = 2.0F / (tp - b), proj[10] = -2.0F / (f - n);
            proj[12] = -(r + l) / (r - l), proj[13] = -(tp + b) / (tp - b), proj[14] = -(f + n) / (f - n), proj[15] = 1.0F;
        }
        mesh_mat_lookat(hv.v.view, g->eye, g->at, (Vec3){ 0.0F, 1.0F, 0.0F });
        mesh_mat_mul(hv.v.view_proj, proj, hv.v.view);
        Vec3 fw = { g->at.x - g->eye.x, g->at.y - g->eye.y, g->at.z - g->eye.z };
        const f32 fl = sqrtf(fw.x * fw.x + fw.y * fw.y + fw.z * fw.z);
        if (fl > 0.0F) fw.x /= fl, fw.y /= fl, fw.z /= fl;
        Vec3 rt = { -fw.z, 0.0F, fw.x };   // fw x (0,1,0)
        const f32 rl = sqrtf(rt.x * rt.x + rt.z * rt.z);
        if (rl > 0.0F) rt.x /= rl, rt.z /= rl;
        const Vec3 up = { rt.y * fw.z - rt.z * fw.y, rt.z * fw.x - rt.x * fw.z, rt.x * fw.y - rt.y * fw.x };   // rt x fw
        f32 a[2], b[2];
        project(&hv, g->place[0], a), project(&hv, (Vec3){ g->place[0].x + up.x, g->place[0].y + up.y, g->place[0].z + up.z }, b);
        const f32 dy = b[1] - a[1];
        for (s32 i = 0; i < 4; i++) {
            g->place[4 + i] = g->place[i];
            if (fabsf(dy) > 1e-5F) {
                const f32 off = 60.0F / dy;
                g->place[4 + i].x += up.x * off, g->place[4 + i].y += up.y * off, g->place[4 + i].z += up.z * off;
            }
        }
    }
    // the models: DmgNum's two sets (0 appearing, 1 the healing), DmgMrk's and Stc's set 0
    if (!model_load(g, &g->num, R32(&g->a, num), 2) || !model_load(g, &g->mrk, R32(&g->a, mrk), 1) ||
        !model_load(g, &g->stc, R32(&g->a, stc), 1)) {
        snprintf(err, errlen, "%s: DmgNum / DmgMrk / Stc_scemdls didn't import", file);
        melee_hud_destroy(g);
        return NULL;
    }
    for (s32 i = 0; i < D_N; i++) {
        g->digit_j[i] = child_of(&g->num, 0, i);
        g->digit_d[i] = g->digit_j[i] >= 0 ? first_dobj(&g->num, g->digit_j[i]) : -1;
        if (g->digit_d[i] < 0) {
            snprintf(err, errlen, "%s: DmgNum has no digit %d", file, (int)i);
            melee_hud_destroy(g);
            return NULL;
        }
    }
    if (g->stc.hsd.tree.n < STC_J) {
        snprintf(err, errlen, "%s: Stc_scemdls has %u joints, not %d", file, (unsigned)g->stc.hsd.tree.n, STC_J);
        melee_hud_destroy(g);
        return NULL;
    }
    // the player tag's label and arrow: their quads (the images come through the import cache: UI_IMG_MELEE_TAG)
    DataAddr pnm = melee_dat_root(&g->d, "ScInfPnm_scene_models");
    DataAddr pdesc = pnm ? R32(&g->a, pnm) : 0, pjoint = pdesc ? R32(&g->a, pdesc) : 0;
    HsdModel pm;
    if (pjoint && hsd_model_open(&pm, &g->a, pjoint, 0)) {
        s32 k = 0;
        for (u32 i = 0; i < pm.ndobj && k < 2; i++) {
            RmModel rm;
            rm_init(&rm);
            if (hsd_model_dobj(&pm, i, &rm, 0.0F, NULL) >= 0 && rm.nd && rm.d[0].tex[0] >= 0 && rm.nv) {
                f32 *b = g->tag_box[k++];
                b[0] = b[1] = 1e30F, b[2] = b[3] = -1e30F;
                for (u32 v = 0; v < rm.nv; v++) {
                    b[0] = fminf(b[0], rm.v[v].pos[0]), b[2] = fmaxf(b[2], rm.v[v].pos[0]);
                    b[1] = fminf(b[1], rm.v[v].pos[1]), b[3] = fmaxf(b[3], rm.v[v].pos[1]);
                }
                const s32 j = pm.djoint[i];   // (the tag joint's translation from the root)
                if (j > 0) b[0] += pm.tree.t[j].x, b[2] += pm.tree.t[j].x, b[1] += pm.tree.t[j].y, b[3] += pm.tree.t[j].y;
            }
            rm_free(&rm);
        }
        g->tag_ok = k == 2;
        hsd_model_close(&pm);
    }
    if (!g->tag_ok) SDL_Log("hud: Melee: %s has no ScInfPnm_scene_models this reads; the text tags instead", file);
    g->dump = SDL_getenv("SM_HUD_MELEE_DUMP") != NULL;
    if (g->dump) {
        model_dump("DmgNum", &g->num), model_dump("DmgMrk", &g->mrk), model_dump("Stc", &g->stc);
        for (s32 i = 0; i < HG_MAX_PLAYERS; i++)
            SDL_Log("  place %d: %.3f %.3f %.3f", (int)i, (double)g->place[i].x, (double)g->place[i].y, (double)g->place[i].z);
        SDL_Log("  camera type %u eye %.2f %.2f %.2f at %.2f %.2f %.2f p %.3f %.3f %.3f %.3f near %.2f far %.2f", (unsigned)g->proj,
                (double)g->eye.x, (double)g->eye.y, (double)g->eye.z, (double)g->at.x, (double)g->at.y, (double)g->at.z, (double)g->p[0],
                (double)g->p[1], (double)g->p[2], (double)g->p[3], (double)g->znear, (double)g->zfar);
    }
    SDL_Log("hud: Melee: IfAll's damage digits (%u joints), emblems, stock icons; camera type %u", (unsigned)g->num.hsd.tree.n, (unsigned)g->proj);
    return g;
}

// --- per frame -------------------------------------------------------------------------------------

// HSD_Randf's stand-in: a hash of what it's for, in [0, 1).
static f32 rnd(u32 a, u32 b, u32 c)
{
    u32 h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u ^ (c + 0x165667B1u) * 0xC2B2AE3Du;
    h ^= h >> 15, h *= 0x2C1B3C6Du, h ^= h >> 12, h *= 0x297A2D39u, h ^= h >> 15;
    return (f32)(h >> 8) * (1.0F / 16777216.0F);
}

static s32 shown_pct(f32 pct)
{
    s32 d = (s32)pct;   // (Player_GetDamage's float, truncated; ifStatus_802F5B48 clamps to 0..999)
    return d < 0 ? 0 : d > 999 ? 999 : d;
}

// The digits' material colour (ifStatus_UpdateDamageDisplay): white to 0x500000 over 0..300%.
static void pct_color(s32 pct, u8 out[4])
{
    static const u8 lo[3] = { 0xFF, 0xFF, 0xFF }, hi[3] = { 0x50, 0x00, 0x00 };
    f32 f = (f32)(pct > 300 ? 300 : pct < 0 ? 0 : pct) / 300.0F;
    for (int k = 0; k < 3; k++) out[k] = (u8)(s32)(f * (f32)(hi[k] - lo[k]) + (f32)lo[k]);
    out[3] = 255;
}

// Melee's hud index (gm_80168B34's base) of a player's fighter for the emblem / the stock icon, -1 if not a Melee fighter.
static s32 hud_index(const World *w, const HudPlayer *p, bool stock)
{
    if (p->slot_game != MGAME_MELEE) return -1;
    s32 kind = p->kind;
    if (stock && p->e && p->e->game == SM_GAME_MELEE) {   // (the active body: a transformed Zelda shows Sheik's icon)
        const CharData *cd = entity_char(w, p->e);
        if (cd) kind = cd->kind;
    }
    s32 h = melee_hud_index(kind);
    if (h < 0 && kind >= 0 && kind < (s32)SM_ARRAY_COUNT(kMeleeFighters)) {
        const char *nm = kMeleeFighters[kind].name;
        if (!strcmp(nm, "seak")) h = stock ? 0x19 : 0x12;
        else if (!strcmp(nm, "nana")) h = 0x0E;
        else h = EMBLEM_WIRE;   // (Master Hand, Giga Bowser, the wireframes: CKind_Boy's)
    }
    return h;
}

// The player's colour (gm_80160854 / gm_80160968, no teams): a human's by port, a CPU's grey.
static void port_color(const HudPlayer *p, u8 out[4])
{
    static const u8 k[8][3] = {
        { 0x99, 0x1A, 0x1A }, { 0x33, 0x33, 0x80 }, { 0x80, 0x66, 0x00 }, { 0x1A, 0x66, 0x1A }, { 0x66, 0x66, 0x66 },
        { 0x99, 0x55, 0x1A }, { 0x1A, 0x70, 0x99 }, { 0x99, 0x3A, 0x6A }, { 0x5A, 0x2A, 0x99 },   // P5..P8: orange, cyan, pink, purple
    };
    // (P5..P8 keep their own colours as CPUs: four grey panels would not tell them apart)
    s32 i = p->cpu && p->port < 4 ? 4 : p->port >= 0 && p->port < 8 ? p->port : 4;
    memcpy(out, k[i], 3);
    out[3] = 255;
}

// What changed for this port since the frame drawn last: the reactions start.
static void port_update(HgState *g, const World *w, const HudPlayer *p, u32 t)
{
    HgPort *s = &g->port[p->port];
    s32 pct = shown_pct(p->percent);
    u16 kos = p->port < SM_MAX_PORTS ? w->rules.kos[p->port] : 0;
    if (!s->seen || t < s->last_t || t > s->last_t + 600u) {   // (a new match, a rewind, a seek: no reactions, the state as it is)
        memset(s, 0, sizeof *s);
        s->seen = true;
        s->pct = pct, s->stocks = p->stocks, s->kos = kos;
        s->spawn_t0 = t < 2u ? 0u : t - 1000u * (t > 1000u);   // (the appearing animation long over, unless the match just began)
        if (p->out) s->burst = true, s->ko_t0 = t > 1000u ? t - 1000u : 0u, s->ko_pct = pct;
        s->last_t = t;
        return;
    }
    if (t == s->last_t) return;
    s->last_t = t;
    if (kos != s->kos || (p->out && !s->burst)) {   // a KO: the digits burst (their place as drawn the frame before)
        s->burst = true, s->ko_cap = false, s->ko_t0 = t, s->ko_pct = s->pct;
        s->shake = false;
        if (g->dump) SDL_Log("hud melee: port %d tick %u: KO at %d%%", (int)p->port, (unsigned)t, (int)s->ko_pct);
    } else if (s->burst && !p->out && (pct < s->ko_pct || (s->ko_pct == 0 && t - s->ko_t0 > 100u))) {
        // the revival: a new panel (ifStatus_802F6E1C). The game's comes as Rebirth starts, which zeroes the damage: the
        // damage falling is the cue (a KO at 0%: after 100 frames, about when the revival platform comes)
        s->burst = false, s->heal = false, s->shake = false;
        s->spawn_t0 = t;
        if (g->dump) SDL_Log("hud melee: port %d tick %u: revival", (int)p->port, (unsigned)t);
    } else if (!s->burst) {
        if (pct > s->pct) {   // ifStatus_802F5B48: a rise shakes the digits (force_digit_shake: 10 frames)
            s->shake = true, s->shake_t0 = t;
            f32 mag = 0.1014F * (f32)(pct - s->pct);
            s->shake_mag = mag < 0.1014F ? 0.1014F : mag > 1.5207F ? 1.5207F : mag;
            if (g->dump) SDL_Log("hud melee: port %d tick %u: %d%% -> %d%%, shake %.3f", (int)p->port, (unsigned)t, (int)s->pct, (int)pct, (double)s->shake_mag);
        } else if (pct < s->pct) {   // a fall plays set 1, unless it's already playing
            bool playing = s->heal && (f32)(t - s->heal_t0) < g->num.end[1];
            if (!playing) s->heal = true, s->heal_t0 = t;
        }
    }
    if (p->stocks < s->stocks)
        for (s32 i = p->stocks; i < s->stocks && i < STC_ICONS; i++) s->lost_t0[i] = t;
    else if (p->stocks > s->stocks)
        for (s32 i = s->stocks; i < p->stocks && i < STC_ICONS; i++) s->lost_t0[i] = 0;
    s->pct = pct, s->stocks = p->stocks, s->kos = kos;
}

// --- drawing ---------------------------------------------------------------------------------------

static void model_render(HgModel *m, f32 clock, const HgView *hv)
{
    HsdModel *hm = &m->hsd;
    hsd_pose_world(hm, &m->pose, (Vec3){ 0, 0, 0 }, 1.0F);
    hsd_model_palette(hm, m->pose.world, m->pal);
    u32 np = 0;
    for (u32 d = 0; d < hm->ndobj; d++) {
        s32 part = m->dobj_part[d];
        if (part < 0 || m->pose.hidden[hm->djoint[d]]) continue;
        m->parts[np++] = (u32)part;
        RmDraw tmpl;
        u32 src = (u32)m->msrc[d];
        if (hsd_anim_material_dif(hm, m->anim, src, &m->mslot[d], clock, NULL, m->difon[d] ? m->dif[d] : NULL, &tmpl)) {
            mesh_set_part_material(m->gpu, (u32)part, &tmpl);
            m->was_mat[d] = 1;
        } else if (m->was_mat[d]) {
            mesh_set_part_material(m->gpu, (u32)part, NULL);
            m->was_mat[d] = 0;
        }
    }
    if (np) mesh_draw(m->gpu, m->parts, np, m->pal, hm->skin.nslots, &hv->v);
}

static void project(const HgView *hv, Vec3 p, f32 out[2])
{
    const f32 *m = hv->v.view_proj;
    f32 cx = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], cy = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
    f32 cw = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
    if (cw == 0.0F) cw = 1.0F;
    out[0] = (f32)hv->gx + (cx / cw * 0.5F + 0.5F) * (f32)hv->gw;
    out[1] = (f32)hv->gy + (cy / cw * 0.5F + 0.5F) * (f32)hv->gh;
}

// The screen box (viewport pixels) of a posed model's shown joints, grown into box[4] (x0, y0, x1, y1).
static void model_box(const HgModel *m, const HgView *hv, f32 box[4])
{
    for (u32 j = 0; j < m->hsd.tree.n; j++) {
        if (m->pose.hidden[j]) continue;
        const RmMtx34 *wm = &m->pose.world[j];
        f32 q[2];
        project(hv, (Vec3){ wm->m[0][3], wm->m[1][3], wm->m[2][3] }, q);
        if (q[0] < box[0]) box[0] = q[0];
        if (q[1] < box[1]) box[1] = q[1];
        if (q[0] > box[2]) box[2] = q[0];
        if (q[1] > box[3]) box[3] = q[1];
    }
}

static void draw_emblem(HgState *g, const World *w, const HudPlayer *p, Vec3 place, f32 t, const HgView *hv)
{
    HgModel *m = &g->mrk;
    model_reset(m, 0, 0.0F, 0.0F, 0.0F);
    s32 h = hud_index(w, p, false);
    if (h < 0) h = EMBLEM_WIRE;   // (another game's fighter: the wireframes' emblem)
    // the texture animation at hud index + 0.5 (rate 0.1, but the mark has no proc: one HSD_TObjAnim at setup)
    s32 d0 = child_of(m, 0, 0) >= 0 ? first_dobj(m, child_of(m, 0, 0)) : -1;
    for (u32 d = 0; d < m->hsd.ndobj; d++) {
        if ((s32)d == d0) m->mslot[d] = (HsdAnimSlot){ 0, 0, 3, 0.0F, (f32)h + 0.5F, 0.0F };
        m->difon[d] = (s32)d == d0;
    }
    if (d0 >= 0) port_color(p, m->dif[d0]);
    hsd_anim_pose(&m->hsd, m->anim, m->slot, NULL, t, &m->pose);
    m->pose.t[0] = (Vec3){ place.x + 0.25F, place.y, place.z };
    model_render(m, t, hv);
}

static void draw_digits(HgState *g, const HudPlayer *p, Vec3 place, u32 t, const HgView *hv)
{
    HgModel *m = &g->num;
    HgPort *s = &g->port[p->port];
    // the animation: set 0 from the panel's appearing, set 1 from a healing (each held at its end)
    s16 set = s->heal && m->nsets > 1 ? 1 : 0;
    f32 t0 = (f32)(set ? s->heal_t0 : s->spawn_t0);
    model_reset(m, set, t0, 0.0F, 1.0F);
    s32 pct = s->burst ? s->ko_pct : s->pct;
    s32 dig[3] = { (pct % 1000) / 100, (pct % 100) / 10, pct % 10 };
    // the digits' textures: the first child's texture animation (set 0) at 2 * digit; the "%": its own at frame 0
    for (s32 i = 0; i < D_N; i++) {
        s32 d = g->digit_d[i];
        m->msrc[d] = i < D_PERCENT ? g->digit_d[D_HUNDREDS] : d;
        m->mslot[d] = (HsdAnimSlot){ 0, 0, 3, 0.0F, i < D_PERCENT ? 2.0F * (f32)dig[i] : 0.0F, 0.0F };
        m->difon[d] = 1;
        pct_color(pct, m->dif[d]);
    }
    hsd_anim_pose(&m->hsd, m->anim, m->slot, NULL, (f32)t, &m->pose);
    m->pose.t[0] = place;
    // the hundreds hidden under 100, the tens under 10
    subtree_hide(m, g->digit_j[D_HUNDREDS], dig[0] == 0);
    subtree_hide(m, g->digit_j[D_TENS], dig[0] == 0 && dig[1] == 0);
    f32 bx[D_N], by[D_N];
    for (s32 i = 0; i < D_N; i++) bx[i] = m->pose.t[g->digit_j[i]].x, by[i] = m->pose.t[g->digit_j[i]].y;
    // a "1" is narrower: the digits left of it close up
    f32 o1 = dig[2] == 1 ? 0.5069F : 0.0F, o10 = dig[1] == 1 ? 0.5069F : 0.0F, o100 = dig[0] == 1 ? 0.5069F : 0.0F;
    f32 x[D_N] = { bx[D_HUNDREDS] + o1 + o10 + o10 + o100, bx[D_TENS] + o1 + o10, bx[D_ONES], bx[D_PERCENT] - o1 };
    f32 y[D_N] = { by[0], by[1], by[2], by[3] };
    if (s->shake && t - s->shake_t0 < 9u) {   // ifStatus_802F4B84: frames 10..2 of the shake (the last puts them back)
        for (s32 i = 0; i < D_N; i++) {
            f32 ox = s->shake_mag * 2.0F * (rnd(p->port, t, (u32)i * 2u) - 0.5F);
            f32 oy = s->shake_mag * 2.0F * (rnd(p->port, t, (u32)i * 2u + 1u) - 0.5F);
            ox += ox < 0.0F ? -0.2028F : 0.2028F;
            oy += oy < 0.0F ? -0.2028F : 0.2028F;
            x[i] = bx[i] + ox, y[i] = by[i] + oy;
        }
    }
    if (s->burst) {
        // PercentOnDeathAnimationThink: the velocities drawn on the KO's frame, then a step a frame
        if (!s->ko_cap) {
            for (s32 i = 0; i < D_N; i++) s->ko_x[i] = x[i], s->ko_y[i] = y[i];
            s->ko_cap = true;
        }
        u32 n = t - s->ko_t0;
        if (n > 400u) n = 400u;   // (long gone by then)
        for (s32 i = 0; i < D_N; i++) {
            f32 vx = 0.6083F * rnd(p->port, s->ko_t0, 100u + (u32)i) + 0.3041F;
            if (i & 1) vx = -vx;   // (alternating sides: ifStatus's static toggle)
            f32 vy = 0.811F * rnd(p->port, s->ko_t0, 200u + (u32)i) + 1.2165F;
            f32 px = s->ko_x[i], py = s->ko_y[i];
            for (u32 k = 0; k < n; k++) {
                if (fabsf(px) < 100.0F) px += vx;
                if (py > -100.0F) py += vy, vy -= 0.2028F;
            }
            x[i] = px, y[i] = py;
        }
    }
    for (s32 i = 0; i < D_N; i++) m->pose.t[g->digit_j[i]].x = x[i], m->pose.t[g->digit_j[i]].y = y[i];
    model_render(m, (f32)t, hv);
}

static void draw_stocks(HgState *g, const World *w, const HudPlayer *p, Vec3 place, u32 t, const HgView *hv)
{
    HgModel *m = &g->stc;
    HgPort *s = &g->port[p->port];
    s->nicons = 0;
    s32 stocks = p->stocks > 99 ? 99 : p->stocks;
    if (!w->rules.enabled) stocks = -1;   // (no stock rules: ifStock's time-match mode, one icon)
    model_reset(m, 0, 0.0F, 0.0F, 1.0F);
    s32 h = hud_index(w, p, true);
    s32 costume = p->costume;
    if (h >= 0 && p->slot_game == MGAME_MELEE && (costume < 0 || costume >= melee_costume_count(p->kind))) costume = 0;
    f32 tex = h >= 0 ? (f32)(h + 30 * costume) : -1.0F;
    f32 anim[STC_ICONS];
    bool show[STC_ICONS];
    bool many = stocks > STC_ICONS;
    for (s32 i = 0; i < STC_ICONS; i++) {
        if (stocks < 0) anim[i] = i ? 10.0F : 0.0F, show[i] = i == 0;
        else if (many) anim[i] = i ? 10.0F : 0.0F, show[i] = true;
        else if (i < stocks) anim[i] = 0.0F, show[i] = true;
        else if (s->lost_t0[i]) {   // (lost: frames 1..10, then held at 10)
            u32 k = t - s->lost_t0[i] + 1u;
            anim[i] = (f32)(k > 10u ? 10u : k), show[i] = true;
        } else anim[i] = 10.0F, show[i] = false;
        subtree_slot(m, STC_ICON0 + i, (HsdAnimSlot){ 0, 0, 3, 0.0F, anim[i], 0.0F });
        s32 d = first_dobj(m, STC_ICON0 + i);
        if (d >= 0 && tex >= 0.0F) m->mslot[d] = (HsdAnimSlot){ 0, 0, 3, 0.0F, tex, 0.0F };
    }
    if (many) {
        subtree_slot(m, STC_MANY_TENS, (HsdAnimSlot){ 0, 0, 3, 0.0F, (f32)(stocks >= 10 ? stocks / 10 : stocks), 0.0F });
        subtree_slot(m, STC_MANY_ONES, (HsdAnimSlot){ 0, 0, 3, 0.0F, (f32)(stocks % 10), 0.0F });
    }
    hsd_anim_pose(&m->hsd, m->anim, m->slot, NULL, (f32)t, &m->pose);
    m->pose.t[0] = place;
    subtree_hide(m, STC_COINS, true);
    subtree_hide(m, 6, true), subtree_hide(m, 7, true);   // (the two stolen-stock icons: a team's, not drawn)
    subtree_hide(m, STC_MANY, !many || stocks < 0);
    if (many && stocks < 10) subtree_hide(m, STC_MANY_ONES, true);
    for (s32 i = 0; i < STC_ICONS; i++) subtree_hide(m, STC_ICON0 + i, !show[i] || h < 0);
    if (h < 0) {   // another game's fighter: its own stock icons in 2D over the places (hud below), the 3D icons hidden
        hsd_pose_world(&m->hsd, &m->pose, (Vec3){ 0, 0, 0 }, 1.0F);
        f32 a[2], b[2];
        for (s32 i = 0; i < STC_ICONS; i++) {
            if (!show[i] || anim[i] >= 10.0F) continue;
            const RmMtx34 *wm = &m->pose.world[STC_ICON0 + i];
            project(hv, (Vec3){ wm->m[0][3], wm->m[1][3], wm->m[2][3] }, s->icon_px[s->nicons++]);
        }
        const RmMtx34 *w1 = &m->pose.world[STC_ICON0], *w2 = &m->pose.world[STC_ICON0 + 1];
        project(hv, (Vec3){ w1->m[0][3], w1->m[1][3], w1->m[2][3] }, a);
        project(hv, (Vec3){ w2->m[0][3], w2->m[1][3], w2->m[2][3] }, b);
        s->icon_size = fabsf(b[0] - a[0]) * 0.9F;
    }
    model_render(m, (f32)t, hv);
}

static void melee_hud_present(HgState *g, const World *w, const HudPlayer *p, s32 np, u32 t, s32 x, s32 y, s32 vw, s32 vh)
{
    if (!g || vw <= 0 || vh <= 0) return;
    g->fb_w = (u32)vw, g->fb_h = (u32)vh;
    for (s32 i = 0; i < np; i++)
        if (p[i].port >= 0 && p[i].port < HG_MAX_PLAYERS) port_update(g, w, &p[i], t);
    // the game's 4:3 screen inside the viewport (the height's on a wide view, centred; the width's on a tall one, at the
    // bottom: the panels stay along the bottom edge)
    HgView hv;
    memset(&hv, 0, sizeof hv);
    const f32 game_aspect = 4.0F / 3.0F;
    if ((f32)vw >= (f32)vh * game_aspect) hv.gh = vh, hv.gw = (s32)((f32)vh * game_aspect + 0.5F), hv.gx = x + (vw - hv.gw) / 2, hv.gy = y;
    else hv.gw = vw, hv.gh = (s32)((f32)vw / game_aspect + 0.5F), hv.gx = x, hv.gy = y;
    f32 proj[16];
    if (g->proj == 1) mesh_mat_perspective(proj, g->p[0], game_aspect, g->znear, g->zfar);
    else {
        f32 l = g->p[2], r = g->p[3], b = g->p[1], tp = g->p[0], n = g->znear, f = g->zfar;
        memset(proj, 0, sizeof proj);
        proj[0] = 2.0F / (r - l), proj[5] = 2.0F / (tp - b), proj[10] = -2.0F / (f - n);
        proj[12] = -(r + l) / (r - l), proj[13] = -(tp + b) / (tp - b), proj[14] = -(f + n) / (f - n), proj[15] = 1.0F;
    }
    mesh_mat_lookat(hv.v.view, g->eye, g->at, (Vec3){ 0.0F, 1.0F, 0.0F });
    mesh_mat_mul(hv.v.view_proj, proj, hv.v.view);
    for (int k = 0; k < 4; k++) hv.v.tint[k] = 1.0F;
    hv.v.tint[3] = hudgame_opacity();   // (the HUD fading back in after the pause camera)
    backdrop_melee_lights(g->lights, g->nlights, &hv.v);
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport(hv.gx, hv.gy, hv.gw, hv.gh, true);
    // in the game's order (GX link 11, each port's emblem, digits and stocks as they were made: ifStatus_802F6508)
    for (s32 i = 0; i < np; i++) {
        const HudPlayer *pl = &p[i];
        if (pl->port < 0 || pl->port >= HG_MAX_PLAYERS) continue;
        Vec3 place = g->place[pl->port];   // (VS: ifStatus_802F665C(4), the port's own place)
        if (pl->mpos >= 0.0F) {   // a mixed row: the four places lerped to the row's, spread to its pitch (hudgame.h)
            const f32 xs[4] = { g->place[0].x, g->place[1].x, g->place[2].x, g->place[3].x }, ys[4] = { g->place[0].y, g->place[1].y, g->place[2].y, g->place[3].y };
            f32 a[2], b[2];
            project(&hv, g->place[0], a), project(&hv, g->place[1], b);
            const f32 px_per_unit = (b[0] - a[0]) / (xs[1] - xs[0]);   // (the places share a depth: screen x is linear in world x)
            place.x = hg_slot_lerp(xs, pl->mpos), place.y = hg_slot_lerp(ys, pl->mpos);
            if (px_per_unit != 0.0F) place.x += hg_row_shift(pl->mpos, (b[0] - a[0]) / (f32)vw) * (f32)vw / px_per_unit;
        }
        hudgame_player(pl->port);   // (its fade under the fighters, with the pause camera's)
        hv.v.tint[3] = hudgame_opacity();
        draw_emblem(g, w, pl, place, (f32)t, &hv);
        f32 box[4] = { 1e30F, 1e30F, -1e30F, -1e30F };
        model_box(&g->mrk, &hv, box);
        draw_digits(g, pl, place, t, &hv);
        if (!g->port[pl->port].burst) model_box(&g->num, &hv, box);   // (not the KO's flying digits)
        draw_stocks(g, w, pl, place, t, &hv);
        model_box(&g->stc, &hv, box);
        // (the joints' points: out by a fifth of the panel's height for the parts' own size)
        const f32 m = 0.2F * (box[3] - box[1]);
        hudgame_note_px(pl->port, box[0] - m, box[1] - m, box[2] + m, box[3] + m, x, y, vw, vh);
    }
    hudgame_player(-1);
    mesh_viewport(old[0], old[1], old[2], old[3], false);
}

// A fighter's stock icon from its own game's art (hud.c stock_art's), 0 where the game has none imported.
static u32 other_stock_art(s32 game, s32 kind, s32 costume)
{
    if (kind < 0 || costume < 0) return 0;
    switch (game) {
    case MGAME_BRAWL: return UI_IMG_BRAWL_STOCK((u32)kind, (u32)(costume & 15));
    case MGAME_SM4SH: return UI_IMG_SM4SH_STOCK((u32)kind, (u32)(costume & 15));
    case MGAME_ULTIMATE: return UI_IMG_ULT_STOCK((u32)kind, (u32)(costume & 7));
    default: return 0;
    }
}

static bool melee_hud_hud(HgState *g, const World *w, const HudPlayer *p, s32 np, u32 t, const HudView *v, Models *mo, UiDrawList *dl)
{
    (void)w, (void)t, (void)mo;
    if (!g) return false;
    if (!g->fb_w || !g->fb_h) return true;   // (present hasn't drawn yet: nothing in 2D either)
    // GL pixels (bottom-left origin) -> the UI space's visible rectangle
    f32 sx = (v->ui_x1 - v->ui_x0) / (f32)g->fb_w, sy = (v->ui_y1 - v->ui_y0) / (f32)g->fb_h;
    for (s32 i = 0; i < np; i++) {
        const HudPlayer *pl = &p[i];
        if (pl->port < 0 || pl->port >= HG_MAX_PLAYERS || pl->slot_game == MGAME_MELEE) continue;
        const HgPort *s = &g->port[pl->port];
        const s32 from = dl->count;
        u32 art = other_stock_art(pl->slot_game, pl->kind, pl->costume);
        f32 sz = s->icon_size * sx;
        for (s32 k = 0; k < s->nicons; k++) {
            f32 ux = v->ui_x0 + s->icon_px[k][0] * sx, uy = v->ui_y1 - s->icon_px[k][1] * sy;
            if (art) uidl_image(dl, ux - sz * 0.5F, uy - sz * 0.5F, sz, sz, art, 0xFFFFFFFFu, 0);
            else uidl_rect(dl, ux - sz * 0.35F, uy - sz * 0.35F, sz * 0.7F, sz * 0.7F, pl->color);
        }
        hudgame_note_dl(pl->port, dl, from);
    }
    return true;
}

// --- the player tags --------------------------------------------------------------------------------------------------------

// What a motion change to `id` does to x209A (hudgame.h HG_TAG_*): ftCommon_8007EFC0's callers and Ft_MF_SkipNametagVis.
static s32 tag_rule(const World *w, const Entity *e, s32 id)
{
    enum { CLIFFCATCH = 252, CLIFFWAIT = 253, DOWNBOUNDU = 183, DOWNBOUNDD = 191, FLYREFLECTWALL = 247, FLYREFLECTCEIL = 248 };
    switch (id) {
    case MS_WAIT: case MS_SQUAT: case CLIFFCATCH: return (s32)CD(w, x5F0);
    case MS_REBIRTH: case MS_DEADUPSTAR: case MS_DEADUPSTARICE: return 1;
    case MS_SQUATWAIT: case CLIFFWAIT: case MS_REBIRTHWAIT: case MS_JUMPAERIALF: case MS_JUMPAERIALB: case DOWNBOUNDU: case DOWNBOUNDD:
    case FLYREFLECTWALL: case FLYREFLECTCEIL: return HG_TAG_KEEP;
    case MS_DAMAGEFLYHI: case MS_DAMAGEFLYN: case MS_DAMAGEFLYLW: case MS_DAMAGEFLYTOP: case MS_DAMAGEFLYROLL: {
        // ftCo_Damage: a knockback of x5E8 or more sets x5EC; the launch's speed is the knockback times x100 (melee_damage.c)
        const Vec3 a = e->kin.ch[KIN_KNOCKBACK];
        const f32 k = CD(w, x100), kb = k > 0.0F ? sqrtf(a.x * a.x + a.y * a.y) / k : 0.0F;
        return kb >= CD(w, x5E8) ? (s32)CD(w, x5EC) : HG_TAG_CLEAR;
    }
    default: return HG_TAG_CLEAR;
    }
}

static bool melee_tag(HgState *g, const FSession *s, const struct HudView *v, const Entity *e, s32 port, bool cpu, f32 x, f32 y, UiDrawList *dl)
{
    (void)x, (void)y;   // (the game's own point instead)
    const World *w = &s->sim.world;
    Models *m = v->models;
    if (!g->tag_ok || !m || port < 0 || port > 3) return false;   // (four ports in Melee: a fifth player keeps the text tag)
    if (!fsession_player_entity(w, e)) return true;   // (the player's own fighter only: no tag over Nana)
    const s32 frame = cpu ? 18 : port * 5;   // un_802FC9B4: un_803F98B8[port][3], or 18 (a grey "CP")
    u32 iw, ih;
    for (s32 k = 0; k < 2; k++)
        if (!models_image_size(m, UI_IMG_MELEE_TAG(frame, k), &iw, &ih)) return false;
    const bool pre_go = w->go_tick && w->tick < w->go_tick;
    bool show = hg_tag_wait(&g->tag[port], (u32)w->tick, e->sm.id, e->sm.frame, tag_rule(w, e, e->sm.id), e->sm.id == MS_WAIT) || pre_go;
    if (e->sm.id <= MS_SLEEP && e->sm.id != MS_DEADUPSTAR && e->sm.id != MS_DEADUPSTARICE) show = pre_go;   // (a KO: x221F_b1)
    if (SDL_getenv("SM_HUD_TAG_ALWAYS")) show = true;   // (captures: every tag, whatever the wait)
    if (!show) return true;
    // the root: the position raised by name_tag_height - 2.5 (Player_800360D8), through the match camera
    const s32 i = (s32)(e - w->entities);
    const GameModule *gm = entity_game(w, e);
    const f32 sc = gm && gm->unit_scale > 0.0F ? gm->unit_scale : 1.0F;
    const Vec2 p = debug_entity_pos(w, v->prev, v->alpha, i);
    const Vec2 top = { p.x, p.y + (ftCo_DatAttrs_name_tag_height(melee_attr(w, e)) - 2.5F) * sc };
    const Vec2 u = v->view_proj ? camera_world_to_ui_vp(v->view_proj, v->fb_w, v->fb_h, top)
                                : camera_world_to_ui(v->cam_center, v->cam_half, v->fb_w, v->fb_h, top);
    // the name tags' camera's 640 x 480 fitted to the view (4:3, as the HUD's), the model at 10 times
    const f32 vw = v->ui_x1 - v->ui_x0, vh = v->ui_y1 - v->ui_y0;
    const f32 k = (vw * 480.0F < vh * 640.0F ? vw / 640.0F : vh / 480.0F) * 10.0F;
    for (s32 part = 0; part < 2; part++) {
        const f32 *b = g->tag_box[part];
        uidl_image(dl, u.x + b[0] * k, u.y - b[3] * k, (b[2] - b[0]) * k, (b[3] - b[1]) * k, UI_IMG_MELEE_TAG(frame, part), 0xFFFFFFFFu, 0);
    }
    return true;
}

const HgDesc kHudGameMelee = { SM_GAME_MELEE, melee_hud_create, melee_hud_destroy, melee_hud_present, melee_hud_hud, melee_tag };
