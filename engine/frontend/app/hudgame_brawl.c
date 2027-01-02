// hudgame_brawl.c — Brawl's players' damage panels (hudgame.h), the game's own info models drawn from the user's disc
// (info2/info_en.pac, BRRES 30), placed, coloured and animated as the game's IfPlayer does (research/brawl/claims.toml
// brawl.hud.*; Brawl has no decomp: the behaviour below is read from the game's code, IfPlayer in if_player.o, and the
// models' own animations).
//
// What a panel is (IfPlayer::createModel's model table, claim brawl.hud.models): under the player's locator node
// "pos0<k+1>" of InfPos_TopN (its CHR0 "InfPos_TopN" at frame <players> in 4:3, 10 + <players> in 16:9: the layout for
// 1..4 players is the file's own), the models
//   - InfFace_TopN: the plate (lambert106 / lambert108), the fighter's name (its PAT0 frame: the InfFace number) and the
//     portrait (material Character_Face_Mat: info/portrite/InfFace<NNN>.brres swapped in; its VIS0 frame 1 shows it),
//     coloured by the player's colour (its CLR0 frame 1 + colour, 9 for a CPU's grey);
//   - InfMark_TopN: the series symbol behind it (PAT0 frame 1 + series, CLR0 as the plate; its SRT0 "__1" scrolls);
//   - InfDamage0_TopN "%", InfDamage1/2/3_TopN the ones, tens and hundreds (PAT0 frame = the digit; leading zeros
//     hidden), coloured by the damage: CLR0 frame = percent / 10 (white, through red, to dark red at 1000);
//   - InfStock_TopN with InfStockface_TopN balls at its nodes pos02.. (one per stock up to five, PAT0 frame = the colour:
//     the game's stocks are the player's coloured balls, not the fighter's icon), past five one ball and the count in
//     InfStocknum_TopN digits at pos00 (ones) and pos01 (tens), the "x" by InfStock's VIS0 frame 6 + digits.
// The damage's reactions (IfPlayer::damage*, claim brawl.hud.damage-states):
//   - a hit of 3% or more (mlFtEvent::notifyEventOnDamage: amount k = 0.6 (d - 3) / 12 up to 15%, 1 above): the digits
//     shake the 11 frames after the hit's, a phase stepping 2 pi / 3 a frame, offset -(0.75 + 2.25 k) sin(phase) along x or y alternately per
//     digit (the axis swapping each cycle; the phase and axes as the emulator's frames show them, brawl.hud.damage-states), and flash by their CLR0 "__1" (played from frame 0) until it ends (frame 12);
//   - a KO (setDamageState 2, "burst"): each digit becomes six pieces (InfDamage4/5/6_<n>_TopN) that wait 0..9 frames,
//     then fly (vx in [-1, 1), vy in [0, 2.1), gravity 0.1 a frame) while their CLR0 flashes and fades; 60 frames, then
//     no digits until the respawn (the game draws its own random numbers: here a hash of the port and the KO count);
//   - the respawn (setDamageState 3, "rise", from stLoaderPlayer::entryEntityRebirth: the frame the fighter appears on the
//     descending revival platform, not when it leaves it): the digits' CHR0 from frame 10 (on that tick) to 40, then at rest.
//   - a lost stock's ball plays InfStockface's CHR0 / CLR0 from 0 (the drop) until its CHR0 ends.
// A panel shows from its player's entrance on (the staggered match start, sm_entry_pending): none before.
// The camera is the archive's info scene (SCN0 "Info" in BRRES 10, 16:9's in 11), as the match signs' (readygo_brawl.c).
//
// Render-side only: every panel is a function of the World and of what this file remembers of the previous frames drawn
// (the tick each reaction began, per port); a rewind drops the reactions that begin after the tick drawn.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "brawl_cliff.h"
#include "brawl_article.h"
#include "brawl_damage.h"
#include "brawl_infotag.h"
#include "brawl_model.h"
#include "brawl_skel.h"
#include "gamedata.h"
#include "hud.h"
#include "hudgame.h"
#include "manifest.h"
#include "mesh.h"
#include "camera.h"
#include "debug_world.h"
#include "sm_sim.h"
#include "sm_start.h"
#include "tri2d.h"
#include "ui_render.h"

#define INFO_ARCHIVE "info2/info_en.pac"
#define INFO_HUD 30          // the archive's BRRES of the in-match info (the panels, the timer, the pause menu)
#define INFO_SCENE_4_3 10    // its scenes (SCN0 "Info"): 4:3, 16:9
#define INFO_SCENE_WIDE 11
#define MAX_STOCK_FACES 5    // IfPlayer::updateStock: five balls, past that one and the count
#define BURST_FRAMES 60      // damageBurstInit: [this+0x210] = 60
#define RUMBLE_FRAMES 12     // damageRumbleMain: four cycles of 2 pi in steps of 2 pi / 3
#define RISE_FROM 10.0F      // damageRiseInit / Main: the digits' CHR0 from 10 until 40
#define RISE_TO 40.0F
#define RISE_LAG 0u          // the rise's CHR0 frame 10 is on the frame of the tick the fighter enters Rebirth (tools/sidebyside.py on rebirth: the game's digits rest at 412 = Rebirth 382 + 30)
#define FACE_CACHE 8
#define TAG_VARIANTS 5       // the head tag's PAT0 / CLR0 frames 1..5: P1..P4, CPU
#define TAG_PX 32.0F         // its image's pixels per info unit (the tag is ~3.2 units tall: 1/15 of the screen's height)
#define TAG_SHOW_HUMAN 180u  // stOperatorInfo::startEventCursor: a player's tag shows this many frames from the start, a CPU's longer
#define TAG_SHOW_CPU 300u
#define TAG_CURSOR_IC 3080   // the cursor point over the ground shape's top (ftExternalValueAccesser::getCursorPos): a fighter attribute (ftParamCustomize 80: Meta Knight 4.2, Toon Link 3.5)
#define TAG_FAR_IC 3216      // ftCommonParam +0x210 (ftManager::getFighterCursorForceDispDistance): past it every tag shows

// The models, in the order they're loaded (their index in the scene: brawl_menu_model_eval)
enum {
    M_POS, M_MARK, M_DMG0, M_DMG1, M_DMG2, M_DMG3, M_DMG0F, M_DMG1F, M_DMG2F, M_DMG3F, M_STOCK, M_STOCKFACE, M_STOCKNUM,
    M_FACE, M_FRAG0, M_COUNT = M_FRAG0 + 18
};
static const char *const kFragNames[18] = {
    "InfDamage4_0_TopN", "InfDamage4_1_TopN", "InfDamage4_2_TopN", "InfDamage4_3_TopN", "InfDamage4_4_TopN", "InfDamage4_5_TopN",
    "InfDamage5_0_TopN", "InfDamage5_1_TopN", "InfDamage5_2_TopN", "InfDamage5_3_TopN", "InfDamage5_4_TopN", "InfDamage5_5_TopN",
    "InfDamage6_0_TopN", "InfDamage6_1_TopN", "InfDamage6_2_TopN", "InfDamage6_3_TopN", "InfDamage6_4_TopN", "InfDamage6_5_TopN",
};
static char s_frag_anim[18][32];

typedef struct FaceSet {   // one fighter and costume's plate: InfFace_TopN with its portrait swapped in
    BrawlStageModel sm;
    MeshGpu *gpu;
    s32 kind, costume;     // ftKind, costume; kind -1 the plate without a portrait
    bool ok;
    u32 used;              // the frame it was last drawn (the cache's eviction)
} FaceSet;

typedef struct PortState {   // what this file remembers of a port between the frames it draws
    bool seen;
    u32 t;                   // the tick last drawn
    f32 pct;
    s32 stocks;
    u16 kos;
    bool reviving;
    bool rebirth;            // a Brawl fighter in its Rebirth status (on the revival platform) when last drawn
    bool dead;               // ... in its Dead status (a world with no match rules, a scenario's feed: the KO the HUD sees)
    u32 hit_t;               // the reactions' first frames (0: none)
    u32 flash_t;             // the last hit's own frame (the digits at rest on it; their flash played from it)
    f32 hit_k;
    u32 hit_par;             // the shake's axis count carried over from the shakes a hit during them restarted ([this+0x134])
    u32 ko_t;
    s32 ko_pct;              // the digits the burst scatters
    u32 rise_t;
    u32 drop_t;
    s32 drop_from, drop_to;  // the balls dropping: [drop_to, drop_from)
} PortState;

struct HgState {
    BrawlStageModel sm;
    MeshGpu *gpu;
    BrawlSceneCamera cam[2];
    bool have[2];
    Mat43 *pal;
    u32 *parts, *mat_part;
    RmDraw *mat;
    u32 cap_parts;
    FaceSet face[FACE_CACHE];
    u32 frame;
    PortState port[HG_MAX_PLAYERS];
    // the last frame's portrait rectangles (GL pixels) of the players whose portrait isn't Brawl's (hud: their own game's art)
    struct { bool on; f32 x, y, w, h; s32 slot_game, kind, costume, port; const char *name; } xport[HG_MAX_PLAYERS];
    s32 fb_h;
    Vec3 face_min, face_max;   // the portrait's rectangle (Character_Face_Mat) in the locator's space, at rest
    bool have_face_box;
    // the players' tags (brawl_tag): InfPlynm_TopN drawn once per variant (PAT0 / CLR0 frame 1..4 the ports, 5 a CPU)
    bool tag_tried;
    MeshImage *tag_im[TAG_VARIANTS];
    f32 tag_w[TAG_VARIANTS], tag_h[TAG_VARIANTS], tag_ox[TAG_VARIANTS], tag_oy[TAG_VARIANTS];
    bool tag_far[HG_MAX_PLAYERS];   // the camera is far enough out that every tag shows (with the game's hysteresis)
};

static void model_list(BrawlMenuModel *m)
{
    memset(m, 0, sizeof *m * M_COUNT);
    m[M_POS] = (BrawlMenuModel){ "InfPos_TopN", "InfPos_TopN", "InfPos_TopN", "", "", "" };
    m[M_MARK] = (BrawlMenuModel){ "InfMark_TopN", "", "", "InfMark_TopN__0", "InfMark_TopN__1", "InfMark_TopN__0" };
    static const char *const dmg[4] = { "InfDamage0_TopN", "InfDamage1_TopN", "InfDamage2_TopN", "InfDamage3_TopN" };
    static char anim[8][32];
    for (s32 i = 0; i < 4; i++) {
        snprintf(anim[i], sizeof anim[i], "%s__0", dmg[i]);
        snprintf(anim[4 + i], sizeof anim[4 + i], "%s__1", dmg[i]);
        m[M_DMG0 + i] = (BrawlMenuModel){ dmg[i], anim[i], anim[i], anim[i], "", i ? anim[i] : "" };
        m[M_DMG0F + i] = (BrawlMenuModel){ dmg[i], anim[i], anim[i], anim[4 + i], "", i ? anim[i] : "" };
    }
    m[M_STOCK] = (BrawlMenuModel){ "InfStock_TopN", "", "InfStock_TopN__0", "", "", "" };
    m[M_STOCKFACE] = (BrawlMenuModel){ "InfStockface_TopN", "InfStockface_TopN__0", "", "InfStockface_TopN__0", "", "InfStockface_TopN__0" };
    m[M_STOCKNUM] = (BrawlMenuModel){ "InfStocknum_TopN", "", "", "", "", "InfStocknum_TopN__0" };
    m[M_FACE] = (BrawlMenuModel){ "InfFace_TopN", "", "InfFace_TopN__0", "InfFace_TopN__0", "", "InfFace_TopN__0" };
    for (s32 i = 0; i < 18; i++) {
        snprintf(s_frag_anim[i], sizeof s_frag_anim[i], "%s__0", kFragNames[i]);
        m[M_FRAG0 + i] = (BrawlMenuModel){ kFragNames[i], "", "", s_frag_anim[i], "", s_frag_anim[i] };
    }
}

static void face_free(FaceSet *f)
{
    if (f->gpu) mesh_destroy(f->gpu);
    if (f->ok) brawl_stage_model_free(&f->sm);
    memset(f, 0, sizeof *f);
}

static void brawl_hud_destroy(HgState *g)
{
    if (!g) return;
    for (s32 i = 0; i < FACE_CACHE; i++) face_free(&g->face[i]);
    if (g->gpu) mesh_destroy(g->gpu);
    brawl_stage_model_free(&g->sm);
    free(g->pal);
    free(g->parts);
    free(g->mat_part);
    free(g->mat);
    for (s32 i = 0; i < TAG_VARIANTS; i++) mesh_image_destroy(g->tag_im[i]);
    free(g);
}

// The portrait's rectangle at rest (the plate's material Character_Face_Mat), where a fighter of another game shows its own art
static void face_box(HgState *g)
{
    u32 nmat = 0;
    BrawlMenuFrames f = { 0.0F, 0.0F, 0.0F, 0.0F, 0.0F };
    u32 n = brawl_menu_model_eval(&g->sm, M_FACE, &f, g->pal, g->parts, g->mat_part, g->mat, g->cap_parts, &nmat);
    (void)n;
    const RmModel *rm = &g->sm.rm;
    Vec3 mn = { 1e9F, 1e9F, 1e9F }, mx = { -1e9F, -1e9F, -1e9F };
    for (u32 pt = 0; pt < rm->np; pt++) {
        if (strcmp(brawl_stage_part_name(&g->sm, pt), "Character_Face_Mat")) continue;
        for (u32 q = 0; q < rm->p[pt].ndraws; q++) {
            const RmDraw *rd = &rm->d[rm->p[pt].first_draw + q];
            for (u32 v = rd->first; v < rd->first + rd->count; v++) {
                const RmVertex *x = &rm->v[v];
                Vec3 w = mat43_apply(&g->pal[x->bone < g->sm.npal ? x->bone : 0], (Vec3){ x->pos[0], x->pos[1], x->pos[2] });
                mn.x = w.x < mn.x ? w.x : mn.x, mn.y = w.y < mn.y ? w.y : mn.y, mn.z = w.z < mn.z ? w.z : mn.z;
                mx.x = w.x > mx.x ? w.x : mx.x, mx.y = w.y > mx.y ? w.y : mx.y, mx.z = w.z > mx.z ? w.z : mx.z;
            }
        }
    }
    g->have_face_box = mx.x > mn.x && mx.y > mn.y;
    g->face_min = mn, g->face_max = mx;
}

static HgState *brawl_hud_create(char *err, size_t errlen)
{
    if (!gamedata_is_open(MGAME_BRAWL)) {
        snprintf(err, errlen, "Brawl's data is not open");
        return NULL;
    }
    HgState *g = calloc(1, sizeof *g);
    if (!g) return NULL;
    BrawlMenuModel models[M_COUNT];
    model_list(models);
    if (!brawl_menu_scene_load(&g->sm, INFO_ARCHIVE, INFO_HUD, models, M_COUNT, INFO_SCENE_4_3, err, errlen)) {
        free(g);
        return NULL;
    }
    g->have[0] = brawl_stage_camera(&g->sm, 0, &g->cam[0]);
    BrawlStageModel wide;   // the wide scene's camera from a scene-only load of the same archive
    char e2[160];
    if (brawl_menu_scene_load(&wide, INFO_ARCHIVE, INFO_HUD, NULL, 0, INFO_SCENE_WIDE, e2, sizeof e2)) {
        g->have[1] = brawl_stage_camera(&wide, 0, &g->cam[1]);
        brawl_stage_model_free(&wide);
    }
    g->gpu = mesh_upload(&g->sm.rm);
    if (!g->gpu || (!g->have[0] && !g->have[1])) {
        snprintf(err, errlen, "%s: %s", INFO_ARCHIVE, g->gpu ? "no info scene camera" : "upload failed");
        brawl_hud_destroy(g);
        return NULL;
    }
    g->cap_parts = g->sm.rm.np ? g->sm.rm.np : 1;
    g->parts = malloc(sizeof *g->parts * g->cap_parts);
    g->mat_part = malloc(sizeof *g->mat_part * g->cap_parts);
    g->mat = malloc(sizeof *g->mat * g->cap_parts);
    g->pal = malloc(sizeof *g->pal * (g->sm.npal ? g->sm.npal : 1));
    face_box(g);
    brawl_stage_model_drop_rm(&g->sm);
    SDL_Log("hud: Brawl: %u info models of %s BRRES %d, scene cameras %d %d", (unsigned)g->sm.nmodels, INFO_ARCHIVE, INFO_HUD,
            (int)g->have[0], (int)g->have[1]);
    return g;
}

// A fighter's plate with its portrait (the face texture of info/portrite/InfFace<NNN>.brres in place of InfFace.000), loaded
// on first use and kept (FACE_CACHE of them); kind -1: the plate with no portrait (a fighter of another game).
static FaceSet *face_get(HgState *g, s32 kind, s32 costume)
{
    FaceSet *lru = &g->face[0];
    for (s32 i = 0; i < FACE_CACHE; i++) {
        FaceSet *f = &g->face[i];
        if (f->used && f->kind == kind && f->costume == costume) {
            f->used = g->frame;
            return f->ok ? f : NULL;
        }
        if (!f->used || f->used < lru->used) lru = f;
    }
    face_free(lru);
    lru->kind = kind, lru->costume = costume, lru->used = g->frame;
    BrawlMenuModel m[M_COUNT];
    model_list(m);
    char err[160];
    if (!brawl_menu_scene_load(&lru->sm, INFO_ARCHIVE, INFO_HUD, &m[M_FACE], 1, -1, err, sizeof err)) {
        SDL_Log("hud: Brawl: InfFace_TopN: %s", err);
        return NULL;
    }
    lru->ok = true;
    RmImage im = { 0 };
    if (kind >= 0 && brawl_hud_face_load(kind, costume, &im)) {
        if (!brawl_stage_model_set_texture(&lru->sm, "InfFace.000", &im)) SDL_Log("hud: Brawl: InfFace_TopN has no InfFace.000 to swap");
        rm_image_free(&im);
    }
    lru->gpu = mesh_upload(&lru->sm.rm);
    brawl_stage_model_drop_rm(&lru->sm);
    if (!lru->gpu) {
        face_free(lru);
        lru->kind = kind, lru->costume = costume, lru->used = g->frame;   // (not tried again)
        return NULL;
    }
    return lru;
}

// --- the per-port memory (the reactions' first frames) ---

static u32 hash32(u32 x)
{
    x ^= x >> 16, x *= 0x7FEB352Du, x ^= x >> 15, x *= 0x846CA68Bu, x ^= x >> 16;
    return x;
}
static f32 rand01(u32 seed) { return (f32)(hash32(seed) >> 8) / 16777216.0F; }

static void port_update(PortState *s, const World *w, const HudPlayer *p, u32 t)
{
    const Entity *e = p->e;
    const GameModule *gm = e ? entity_game(w, e) : NULL;
    bool reviving = e && gm && gm->reviving && gm->reviving(w, e);
    u16 kos = p->port >= 0 && p->port < SM_MAX_PORTS ? w->rules.kos[p->port] : 0;
    // ref: stLoaderPlayer::entryEntityRebirth -> IfPlayer::setDamageState(3): the rise starts as the fighter enters Rebirth (claim brawl.hud.damage-states)
    bool rebirth = e && e->game == SM_GAME_BRAWL && brawl_cext(e)->status == BST_REBIRTH;
    // (a world without the match rules (tools/sidebyside.py's scenario feed) counts no KO: the fighter's Dead status stands for it there)
    bool dead = e && e->game == SM_GAME_BRAWL && brawl_cext(e)->status == BST_DEAD;
    bool ko = kos > s->kos || (!w->rules.enabled && dead && !s->dead);
    if (!s->seen || t < s->t) {   // a new match or a rewind: the reactions after this tick never happened
        if (!s->seen || t + 600 < s->t) memset(s, 0, sizeof *s);
        if (s->hit_t > t) s->hit_t = 0;
        if (s->flash_t > t) s->flash_t = 0;
        if (s->ko_t > t) s->ko_t = 0;
        if (s->rise_t > t + RISE_LAG) s->rise_t = 0;
        if (s->drop_t > t) s->drop_t = 0;
        s->seen = true, s->t = t, s->pct = p->percent, s->stocks = p->stocks, s->kos = kos, s->reviving = reviving, s->rebirth = rebirth, s->dead = dead;
        return;
    }
    if (t == s->t) return;
    if (ko) {   // KO'd: the digits burst (mlFtEvent::notifyEventDead), the lost stock's ball drops
        s->ko_t = t, s->ko_pct = (s32)s->pct, s->hit_t = 0, s->rise_t = 0;
    } else if (s->ko_t && !p->out && ((rebirth && !s->rebirth) ||
                                      (!reviving && (s->reviving || ((!gm || !gm->reviving) && t - s->ko_t >= BURST_FRAMES) || t - s->ko_t > 600)))) {
        // on the revival platform (a Brawl fighter: as it enters Rebirth; another game's: as its revival ends; a game with no revival:
        // once the burst is over): the digits rise
        s->rise_t = t + (rebirth ? RISE_LAG : 0u), s->ko_t = 0;
    } else if (p->percent > s->pct && !reviving) {
        // a hit (mlFtEvent::notifyEventOnDamage): the number changes at once; 3% or more shakes it
        f32 d = p->percent - s->pct;
        if (d >= 3.0F) {
            bool again = s->hit_t && t - s->hit_t < RUMBLE_FRAMES;
            s->hit_k = d <= 15.0F ? 0.6F * ((d - 3.0F) / (15.0F - 3.0F)) : 1.0F;
            // (a hit during the shake keeps its phase and its axis count, and counts its four wraps again: damageRumbleInit from state 1)
            s->flash_t = t;
            if (!again) s->hit_t = t, s->hit_par = 0;
            else s->hit_par += (t - s->hit_t) / 3u, s->hit_t = t - ((t - s->hit_t) % 3u);
        }
    }
    if (p->stocks < s->stocks) s->drop_t = t, s->drop_from = s->stocks, s->drop_to = p->stocks;
    s->t = t, s->pct = p->percent, s->stocks = p->stocks, s->kos = kos, s->reviving = reviving, s->rebirth = rebirth, s->dead = dead;
}

// --- drawing ---

typedef struct Draw {
    HgState *g;
    MeshView v;
    Mat43 player;   // the player's locator (InfPos node pos0<k+1>)
    s32 gx, gy, gw, gh;   // the scene's screen in the viewport (GL pixels)
    f32 box[4];     // the drawn models' nodes' screen box (x0, y0, x1, y1, GL pixels): the panel's box (hudgame.h)
    bool nobox;     // (drawing the KO's flying pieces: not the panel's box)
} Draw;

static void project(const f32 *vp, const Mat43 *m, Vec3 p, s32 gx, s32 gy, s32 gw, s32 gh, f32 *ox, f32 *oy);

static Mat43 mat_trans(f32 x, f32 y, f32 z) { return (Mat43){ { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { x, y, z } } }; }

// Model k of `sm` (its GPU copy `gpu`, its palette scratch `pal`) at frames `f`, under `parent`, drawn.
static void draw_model(Draw *d, BrawlStageModel *sm, MeshGpu *gpu, Mat43 *pal, u32 k, const BrawlMenuFrames *f, const Mat43 *parent)
{
    HgState *g = d->g;
    u32 nmat = 0;
    u32 n = brawl_menu_model_eval(sm, k, f, pal, g->parts, g->mat_part, g->mat, g->cap_parts, &nmat);
    if (!n) return;
    for (u32 i = 0; i < sm->npal; i++) {
        Mat43 o;
        mat43_mul(&o, parent, &pal[i]);
        pal[i] = o;
    }
    for (u32 i = 0; i < nmat; i++) mesh_set_part_material(gpu, g->mat_part[i], &g->mat[i]);
    mesh_draw(gpu, g->parts, n, pal, sm->npal, &d->v);
    if (!d->nobox) {   // (each part's place, the parent's origin: the panel's box; the models' other nodes reach well past it)
        f32 qx, qy;
        project(d->v.view_proj, parent, (Vec3){ 0, 0, 0 }, d->gx, d->gy, d->gw, d->gh, &qx, &qy);
        if (qx < d->box[0]) d->box[0] = qx;
        if (qy < d->box[1]) d->box[1] = qy;
        if (qx > d->box[2]) d->box[2] = qx;
        if (qy > d->box[3]) d->box[3] = qy;
    }
}

static void draw_hud(Draw *d, u32 k, const BrawlMenuFrames *f, const Mat43 *parent)
{
    draw_model(d, &d->g->sm, d->g->gpu, d->g->pal, k, f, parent);
}

// The player's colour (IfPlayer::appear: the port's, a CPU's grey 4) -> the plate's CLR0 frame (setStockMarkColor)
static s32 color_index(const HudPlayer *p) { return p->cpu && p->port < 4 ? 4 : p->port & 3; }   // (P5..P8 keep a port colour frame; the plate art has four + the CPU's)
static f32 color_frame(s32 col) { return col < 4 ? 1.0F + (f32)col : 9.0F + (f32)(col - 4); }

static void draw_digits(Draw *d, const PortState *s, const HudPlayer *p, u32 t)
{
    Mat43 m;
    // which state the digits are in (IfPlayer [this+0x14]: none 0, rumble 1, burst 2, rise 3, absent 4)
    bool burst = s->ko_t && t - s->ko_t < BURST_FRAMES;
    bool absent = (s->ko_t && !burst) || (p->out && !burst);
    if (absent) return;
    s32 v = burst ? s->ko_pct : (s32)p->percent;
    if (v > 999) v = 999;
    if (v < 0) v = 0;
    s32 dig[3], nd = 0;
    for (s32 x = v; nd < 3 && (x || !nd); x /= 10) dig[nd++] = x % 10;
    const f32 col = (f32)v / 10.0F > 100.0F ? 100.0F : (f32)v / 10.0F;   // setDamageNumColor
    if (burst) {
        // damageBurstMain: 19 movers (the 18 pieces, then the "%"), each waiting 0..9 frames, then falling
        u32 n = t - s->ko_t;
        u32 seed = hash32((u32)p->port * 7919u + s->kos * 104729u + s->ko_t);
        d->nobox = true;
        for (s32 i = 0; i < 19; i++) {
            s32 pos = i / 6;
            if (i < 18 && pos >= nd) continue;
            u32 wait = (u32)(10.0F * rand01(seed + (u32)i * 3u));
            f32 vx = 2.0F * rand01(seed + (u32)i * 3u + 1u) - 1.0F, vy = 2.1F * rand01(seed + (u32)i * 3u + 2u);
            f32 x = 0.0F, y = 0.0F;
            if (n >= wait) {
                f32 k = (f32)(n - wait + 1);
                x = vx * k, y = vy * k - 0.1F * k * (k - 1.0F) * 0.5F;
            }
            m = mat_trans(x, y, 0.0F);
            Mat43 pm;
            mat43_mul(&pm, &d->player, &m);
            if (i == 18) {
                BrawlMenuFrames f = { 0.0F, 1.0F, col, 0.0F, 0.0F };
                draw_hud(d, M_DMG0, &f, &pm);
            } else {
                BrawlMenuFrames f = { 0.0F, 0.0F, (f32)n, 0.0F, (f32)dig[pos] };
                draw_hud(d, (u32)(M_FRAG0 + i), &f, &pm);
            }
        }
        d->nobox = false;
        return;
    }
    f32 chr = 0.0F;
    if (s->rise_t && t < s->rise_t) chr = RISE_FROM;   // (the rise's lag: its first frame, below the panel)
    else if (s->rise_t && (f32)(t - s->rise_t) < RISE_TO - RISE_FROM) chr = RISE_FROM + (f32)(t - s->rise_t);
    bool rumble = s->hit_t && t - s->hit_t < RUMBLE_FRAMES;
    f32 off = 0.0F;
    u32 par = 0;
    if (rumble && t > s->flash_t) {
        // damageRumbleMain: the phase steps 2 pi / 3 a frame from 0, each wrap of 2 pi swaps the axis, the fourth wrap ends it. The
        // game's picture of a hit's own frame shows the new number at rest; the frames after it step on from the phase the shake
        // had (hits_bowser_fsmash through tools/sidebyside.py: the 10.5% hit at 345 rests at 348, 351, 354, the 24% one during it
        // at 355 and then at 357, 360, 363)
        u32 n = t - s->hit_t;
        par = n / 3u + s->hit_par;
        f32 phase = 2.0943952F * (f32)(n % 3u);
        off = -(0.75F + 2.25F * s->hit_k) * sinf(phase);   // (the first step after a rest is the -sin one: the emulator's frames)
    }
    for (s32 i = 0; i <= nd; i++) {   // the "%" (model 0), then the ones, tens, hundreds
        u32 k = (u32)((rumble ? M_DMG0F : M_DMG0) + (i == 0 ? 0 : i));
        f32 ox = 0.0F, oy = 0.0F;
        if (rumble) ((u32)i + par) % 2u == 1 ? (ox = off) : (oy = off);
        m = mat_trans(ox, oy, 0.0F);
        Mat43 pm;
        mat43_mul(&pm, &d->player, &m);
        BrawlMenuFrames f = { chr, 1.0F, rumble ? (f32)(t - (s->flash_t ? s->flash_t : s->hit_t)) : col, 0.0F, i ? (f32)dig[i - 1] : 0.0F };
        draw_hud(d, k, &f, &pm);
    }
}

static void draw_stocks(Draw *d, const PortState *s, const HudPlayer *p, u32 t)
{
    if (p->out && !(s->drop_t && t - s->drop_t < 120)) return;
    const f32 col = (f32)color_index(p);
    s32 n = p->stocks > 99 ? 99 : p->stocks;
    Mat43 node, m;
    char nm[8];
    if (n <= MAX_STOCK_FACES) {
        BrawlMenuFrames fs = { 0.0F, 5.0F, 0.0F, 0.0F, 0.0F };
        draw_hud(d, M_STOCK, &fs, &d->player);
        s32 hi = s->drop_t && s->drop_from > n ? (s->drop_from > MAX_STOCK_FACES ? MAX_STOCK_FACES : s->drop_from) : n;
        for (s32 i = 0; i < hi; i++) {
            BrawlMenuFrames f = { 0.0F, 0.0F, 0.0F, 0.0F, col };
            if (i >= n) {   // stockFaceDropInit: its CHR0 (and CLR0) from 0 until the CHR0 ends
                f32 a = (f32)(t - s->drop_t);
                f.chr = a, f.clr = a;
                if (a > 120.0F) continue;
            }
            snprintf(nm, sizeof nm, "pos%02d", (int)(i + 2));
            if (!brawl_menu_model_node(&d->g->sm, M_STOCK, nm, 0.0F, &node)) continue;
            mat43_mul(&m, &d->player, &node);
            draw_hud(d, M_STOCKFACE, &f, &m);
        }
        return;
    }
    s32 nd = n >= 10 ? 2 : 1;
    BrawlMenuFrames fs = { 0.0F, 6.0F + (f32)nd, 0.0F, 0.0F, 0.0F };
    draw_hud(d, M_STOCK, &fs, &d->player);
    if (brawl_menu_model_node(&d->g->sm, M_STOCK, "pos02", 0.0F, &node)) {
        BrawlMenuFrames f = { 0.0F, 0.0F, 0.0F, 0.0F, col };
        mat43_mul(&m, &d->player, &node);
        draw_hud(d, M_STOCKFACE, &f, &m);
    }
    for (s32 i = 0, x = n; i < nd; i++, x /= 10) {
        snprintf(nm, sizeof nm, "pos%02d", (int)i);
        if (!brawl_menu_model_node(&d->g->sm, M_STOCK, nm, 0.0F, &node)) continue;
        BrawlMenuFrames f = { 0.0F, 0.0F, 0.0F, 0.0F, (f32)(x % 10) };
        mat43_mul(&m, &d->player, &node);
        draw_hud(d, M_STOCKNUM, &f, &m);
    }
}

// The fighter's ftKind and costume for its Brawl portrait, false for a fighter of another game
static bool brawl_face_of(const World *w, const HudPlayer *p, s32 *kind, s32 *costume)
{
    if (p->game != SM_GAME_BRAWL || !p->e) return false;
    const CharData *cd = entity_char(w, p->e);
    *kind = cd ? cd->kind : p->kind;   // (a transformed Zelda shows Sheik: IfPlayer::setStockFace on the change)
    *costume = p->costume < 0 ? 0 : p->costume;
    return brawl_menu_id(*kind) >= 0;
}

static void project(const f32 *vp, const Mat43 *m, Vec3 p, s32 gx, s32 gy, s32 gw, s32 gh, f32 *ox, f32 *oy)
{
    Vec3 q = mat43_apply(m, p);
    f32 cx = vp[0] * q.x + vp[4] * q.y + vp[8] * q.z + vp[12], cy = vp[1] * q.x + vp[5] * q.y + vp[9] * q.z + vp[13];
    f32 cw = vp[3] * q.x + vp[7] * q.y + vp[11] * q.z + vp[15];
    if (cw == 0.0F) cw = 1.0F;
    *ox = (f32)gx + (cx / cw * 0.5F + 0.5F) * (f32)gw;
    *oy = (f32)gy + (cy / cw * 0.5F + 0.5F) * (f32)gh;
}

static void brawl_hud_present(HgState *g, const World *w, const HudPlayer *p, s32 np, u32 t, s32 x, s32 y, s32 vw, s32 vh)
{
    if (!g || vw <= 0 || vh <= 0 || np <= 0) return;
    g->frame++;
    g->fb_h = vh;
    for (s32 i = 0; i < HG_MAX_PLAYERS; i++) g->xport[i].on = false;
    // the scene the viewport is closer to (4:3 or 16:9); its picture fitted inside the viewport, along the bottom
    f32 a = (f32)vw / (f32)vh;
    s32 ci = (a > 0.5F * (4.0F / 3.0F + 16.0F / 9.0F) && g->have[1]) || !g->have[0] ? 1 : 0;
    const BrawlSceneCamera *c = &g->cam[ci];
    const f32 screen = c->aspect > 0.0F ? c->aspect : ci ? 16.0F / 9.0F : 4.0F / 3.0F;
    s32 gh = vh, gw = (s32)((f32)vh * screen + 0.5F);
    if (gw > vw) gw = vw, gh = (s32)((f32)vw / screen + 0.5F);
    s32 gx = x + (vw - gw) / 2, gy = y;
    Draw d;
    memset(&d, 0, sizeof d);
    d.g = g, d.gx = gx, d.gy = gy, d.gw = gw, d.gh = gh;
    f32 proj[16], view[16];
    mesh_mat_perspective(proj, c->fovy, screen, c->znear, c->zfar);
    mesh_mat_lookat(view, c->pos, c->target, (Vec3){ 0.0F, 1.0F, 0.0F });
    mesh_mat_mul(d.v.view_proj, proj, view);
    memcpy(d.v.view, view, sizeof d.v.view);
    d.v.tint[0] = d.v.tint[1] = d.v.tint[2] = 1.0F, d.v.tint[3] = hudgame_opacity();   // (the HUD fading back in after the pause camera)
    d.v.ambient[0] = d.v.ambient[1] = d.v.ambient[2] = 1.0F;   // unlit: the materials' register colours
    d.v.nlights = 1;
    d.v.lights[0].pos = (Vec3){ 0.0F, 0.0F, 1.0F };
    d.v.light_dir = (Vec3){ 0.0F, 0.0F, 1.0F };
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport(gx, gy, gw, gh, true);
    // the layout: InfPos_TopN at frame <players> (+ 10 wide), the panel at node pos0<slot + 1> (the file's frames hold two to four;
    // five players on use the four-player frame, P5..P8 in a second row above it: shifted along the HUD camera's up axis)
    for (s32 i = 0; i < np; i++) {
        const HudPlayer *pl = &p[i];
        // a player whose staggered entrance has not begun has no panel yet: the game makes it with the fighter
        // (stOperatorAppearanceFighter; claim brawl.entry.stagger); the others keep their places
        if (pl->e && sm_entry_pending(w, pl->e)) continue;
        char nm[8];
        // (a mixed row: the four-player frame's nodes, the panel at the row's place between two of them: hudgame.h)
        const bool mixed = pl->mpos >= 0.0F;
        const s32 slot = mixed ? (s32)pl->mpos : pl->slot % 4;
        const f32 frame = (ci ? 10.0F : 0.0F) + (f32)(mixed ? 4 : pl->n > 4 ? 4 : pl->n);
        snprintf(nm, sizeof nm, "pos%02d", (int)(slot + 1));
        if (!brawl_menu_model_node(&g->sm, M_POS, nm, frame, &d.player)) continue;
        if (mixed) {
            Mat43 n0, n1, b = d.player;
            snprintf(nm, sizeof nm, "pos%02d", (int)(slot < 3 ? slot + 2 : 4));
            if (brawl_menu_model_node(&g->sm, M_POS, nm, frame, &b)) {
                const f32 fr = pl->mpos - (f32)slot;
                for (s32 k = 0; k < 3; k++) d.player.m[3][k] += (b.m[3][k] - d.player.m[3][k]) * fr;
            }
            // spread to the mixed row's pitch: the native pitch from the first two nodes' screen places, the screen's pixels per unit
            // along x from a unit step of this one
            if (brawl_menu_model_node(&g->sm, M_POS, "pos01", frame, &n0) && brawl_menu_model_node(&g->sm, M_POS, "pos02", frame, &n1)) {
                f32 ax, ay, bx, by, ox, oy, nx, ny;
                project(d.v.view_proj, &n0, (Vec3){ 0, 0, 0 }, gx, gy, gw, gh, &ax, &ay);
                project(d.v.view_proj, &n1, (Vec3){ 0, 0, 0 }, gx, gy, gw, gh, &bx, &by);
                Mat43 o = d.player;
                o.m[3][0] += 1.0F;
                project(d.v.view_proj, &d.player, (Vec3){ 0, 0, 0 }, gx, gy, gw, gh, &ox, &oy);
                project(d.v.view_proj, &o, (Vec3){ 0, 0, 0 }, gx, gy, gw, gh, &nx, &ny);
                const f32 per = nx - ox;
                if (per != 0.0F) d.player.m[3][0] += hg_row_shift(pl->mpos, fabsf(bx - ax) / (f32)vw) * (f32)vw / per;
            }
        }
        // P5..P8: a second row above the four-player frame's places (InfPos has only four nodes): a panel row is 11.5% of
        // the HUD screen's height, moved along the camera's up axis (perpendicular to its view, so the panel's depth stays)
        if (pl->port >= 4) {
            Vec3 fw = { c->target.x - c->pos.x, c->target.y - c->pos.y, c->target.z - c->pos.z };
            const f32 fl = sqrtf(fw.x * fw.x + fw.y * fw.y + fw.z * fw.z);
            if (fl > 0.0F) fw.x /= fl, fw.y /= fl, fw.z /= fl;
            Vec3 rt = { -fw.z, 0.0F, fw.x };
            const f32 rl = sqrtf(rt.x * rt.x + rt.z * rt.z);
            if (rl > 0.0F) rt.x /= rl, rt.z /= rl;
            const Vec3 up = { rt.y * fw.z - rt.z * fw.y, rt.z * fw.x - rt.x * fw.z, rt.x * fw.y - rt.y * fw.x };
            f32 ox, oy, nx, ny;
            project(d.v.view_proj, &d.player, (Vec3){ 0, 0, 0 }, gx, gy, gw, gh, &ox, &oy);
            Mat43 o = d.player;
            o.m[3][0] += up.x, o.m[3][1] += up.y, o.m[3][2] += up.z;
            project(d.v.view_proj, &o, (Vec3){ 0, 0, 0 }, gx, gy, gw, gh, &nx, &ny);
            const f32 per = ny - oy;
            if (fabsf(per) > 1e-6F) {
                const f32 off = 0.115F * (f32)gh / per;
                d.player.m[3][0] += up.x * off, d.player.m[3][1] += up.y * off, d.player.m[3][2] += up.z * off;
            }
        }
        PortState *s = &g->port[(u32)pl->port % HG_MAX_PLAYERS];
        port_update(s, w, pl, t);
        hudgame_player(pl->port);   // (its fade under the fighters, with the pause camera's)
        d.v.tint[3] = hudgame_opacity();
        d.box[0] = d.box[1] = 1e30F, d.box[2] = d.box[3] = -1e30F;
        const s32 col = color_index(pl);
        s32 kind = -1, costume = 0, menu = -1;
        bool own = brawl_face_of(w, pl, &kind, &costume);
        if (own) menu = brawl_menu_id(kind);
        // the series symbol, then the plate (its portrait, its name), the stocks, the digits
        s32 series = own ? brawl_menu_series(menu) : -1;
        if (series >= 0) {
            BrawlMenuFrames f = { 0.0F, 0.0F, color_frame(col), (f32)(t % 80u), 1.0F + (f32)series };
            draw_hud(&d, M_MARK, &f, &d.player);
        }
        FaceSet *fs = face_get(g, own ? kind : -1, own ? costume : 0);
        BrawlMenuFrames ff = { 0.0F, own ? 0.0F : 1.0F, color_frame(col), 0.0F, own ? (f32)(menu * 10 + 1 + costume) : 0.0F };
        if (fs) {
            Mat43 *fpal = malloc(sizeof *fpal * (fs->sm.npal ? fs->sm.npal : 1));
            if (fpal) draw_model(&d, &fs->sm, fs->gpu, fpal, 0, &ff, &d.player);
            free(fpal);
        } else {
            draw_hud(&d, M_FACE, &ff, &d.player);
        }
        if (!own && g->have_face_box && i < HG_MAX_PLAYERS) {   // its own game's art in the portrait's place (hud)
            f32 x0, y0, x1, y1;
            project(d.v.view_proj, &d.player, g->face_min, gx, gy, gw, gh, &x0, &y0);
            project(d.v.view_proj, &d.player, (Vec3){ g->face_max.x, g->face_max.y, g->face_min.z }, gx, gy, gw, gh, &x1, &y1);
            g->xport[i].on = true;
            g->xport[i].x = x0, g->xport[i].y = y0, g->xport[i].w = x1 - x0, g->xport[i].h = y1 - y0;
            g->xport[i].slot_game = pl->slot_game, g->xport[i].kind = pl->kind, g->xport[i].costume = pl->costume;
            g->xport[i].name = pl->name, g->xport[i].port = pl->port;
        }
        draw_stocks(&d, s, pl, t);
        draw_digits(&d, s, pl, t);
        if (g->have_face_box) {   // (the portrait's box)
            f32 fx[2], fy[2];
            project(d.v.view_proj, &d.player, g->face_min, gx, gy, gw, gh, &fx[0], &fy[0]);
            project(d.v.view_proj, &d.player, (Vec3){ g->face_max.x, g->face_max.y, g->face_min.z }, gx, gy, gw, gh, &fx[1], &fy[1]);
            d.box[0] = fminf(d.box[0], fminf(fx[0], fx[1])), d.box[1] = fminf(d.box[1], fminf(fy[0], fy[1]));
            d.box[2] = fmaxf(d.box[2], fmaxf(fx[0], fx[1])), d.box[3] = fmaxf(d.box[3], fmaxf(fy[0], fy[1]));
        }
        // (the parts' places: out by a quarter of the box's height for the digits' own size)
        const f32 mg = 0.25F * (d.box[3] - d.box[1]);
        hudgame_note_px(pl->port, d.box[0] - mg, d.box[1] - mg, d.box[2] + mg, d.box[3] + mg, x, y, vw, vh);
    }
    hudgame_player(-1);
    mesh_viewport(old[0], old[1], old[2], old[3], false);
}

// A fighter of another game: its own game's art where Brawl's portrait would be
static u32 other_art(s32 game, s32 kind, s32 costume)
{
    if (kind < 0) return 0;
    costume = costume < 0 ? 0 : costume;
    switch (game) {
    case MGAME_SSB64: return UI_IMG_PORTRAIT((u32)kind);
    case MGAME_MELEE: return UI_IMG_MELEE_STOCK((u32)kind, (u32)(costume & 7));
    case MGAME_SM4SH: return UI_IMG_SM4SH_ICON((u32)kind, (u32)(costume & 15));
    case MGAME_ULTIMATE: return UI_IMG_ULT_ICON((u32)kind, (u32)(costume & 7));
    default: return 0;
    }
}

static bool brawl_hud_hud(HgState *g, const World *w, const HudPlayer *p, s32 np, u32 t, const HudView *v, Models *m, UiDrawList *dl)
{
    (void)w, (void)t, (void)m;
    if (!g) return false;
    // the panels are the 3D models (present); here only the portraits of fighters Brawl has none for
    f32 sc = v->fb_h ? (v->ui_y1 - v->ui_y0) / (f32)v->fb_h : 0.0F;
    for (s32 i = 0; i < np && i < HG_MAX_PLAYERS && sc > 0.0F; i++) {
        if (!g->xport[i].on) continue;
        const s32 from = dl->count;
        u32 art = other_art(g->xport[i].slot_game, g->xport[i].kind, g->xport[i].costume);
        f32 x = v->ui_x0 + g->xport[i].x * sc, wdt = g->xport[i].w * sc, h = g->xport[i].h * sc;
        f32 y = v->ui_y0 + ((f32)v->fb_h - g->xport[i].y) * sc - h;
        if (art) uidl_image(dl, x, y, wdt, h, art, 0xFFFFFFFFu, UI_IMGF_CONTAIN);
        if (g->xport[i].name) {   // its name where Brawl's name texture goes (under the portrait), in the game's white capitals
            char up[48];
            size_t k = 0;
            for (const char *c = g->xport[i].name; *c && k + 1 < sizeof up; c++) up[k++] = (char)(*c >= 'a' && *c <= 'z' ? *c - 32 : *c);
            up[k] = 0;
            // (the shell's body face, squeezed to the room as a game's own text box does: uidl.h ui_text_fit)
            const f32 h0 = h * 0.2F;
            f32 sx, th;
            ui_text_fit(ui_text_w_face(UI_FACE_TEXT, up, h0), h0, wdt * 1.6F, 0.6F, &sx, &th);
            const f32 tw = ui_text_w_face(UI_FACE_TEXT, up, th) * sx;
            uidl_text_face_sx(dl, UI_FACE_TEXT, x + wdt * 0.5F - tw * 0.5F + wdt * 0.15F, y + h + h * 0.08F + 0.5F * (h0 - th), th, 0xFFFFFFFFu, up, sx);
        }
        hudgame_note_dl(g->xport[i].port, dl, from);
    }
    return true;
}

// ---- the player's tag over the head (hudgame.h hudgame_tag; claim brawl.hud.tag) ----
// The game's head cursor (IfPlayer, the model InfPlynm_TopN: brawl_infotag.h), its "P1".."P4" or "CPU" over a triangle in the
// port's colour, the triangle's tip just above the fighter's cursor point; drawn as an image of the model at rest (it has no
// motion in the label mode), at the info scene's scale (24.07 units to half the screen's height, whatever the window).
// When it shows (stOperatorInfo::updatePlayerCursor): from the match's start (startEventCursor at scMelee::start; the cursors
// update from when the match camera runs, ~GO) for 180 frames, a CPU's for 300; and whenever the camera is far out (its
// distance times its half field of view past ftCommonParam +0x210, with one unit of hysteresis), the tag of every fighter. A
// fighter whose script turned its tag off (PSA 0C 25, hud.c tag_hidden) never shows one; a player's other bodies (Nana) have
// none: the game has one head cursor per player. The named players' name tag, the stamina mode's HP (mode 2) and the team
// frames (10..12) aren't drawn.
static bool tag_load(HgState *g)
{
    if (g->tag_tried) return g->tag_im[0] != NULL;
    g->tag_tried = true;
    for (s32 i = 0; i < TAG_VARIANTS; i++) {
        RmImage im;
        f32 ox = 0.0F, oy = 0.0F;
        if (!brawl_info_tag_image(i + 1, TAG_PX, &im, &ox, &oy)) continue;
        g->tag_im[i] = mesh_image_upload(&im, true, false);
        g->tag_w[i] = (f32)im.w, g->tag_h[i] = (f32)im.h, g->tag_ox[i] = ox, g->tag_oy[i] = oy;
        rm_image_free(&im);
    }
    if (!g->tag_im[0]) SDL_Log("hud: Brawl: no player tags (InfPlynm_TopN of %s); the placeholder tags instead", INFO_ARCHIVE);
    return g->tag_im[0] != NULL;
}

// The camera's half height at the fighter (its units): the game's distance times half its field of view, near enough.
static f32 tag_view_half(const World *w, const HudView *v, const Entity *e)
{
    const f32 sc = entity_game(w, e)->unit_scale;
    const Vec2 a = { e->posture.pos.x * sc, e->posture.pos.y * sc }, b = { a.x, a.y + 10.0F };
    const Vec2 ua = v->view_proj ? camera_world_to_ui_vp(v->view_proj, v->fb_w, v->fb_h, a) : camera_world_to_ui(v->cam_center, v->cam_half, v->fb_w, v->fb_h, a);
    const Vec2 ub = v->view_proj ? camera_world_to_ui_vp(v->view_proj, v->fb_w, v->fb_h, b) : camera_world_to_ui(v->cam_center, v->cam_half, v->fb_w, v->fb_h, b);
    const f32 per = fabsf(ub.y - ua.y) / 10.0F;   // UI units per canonical unit
    return per > 0.0F && sc > 0.0F ? 0.5F * (v->ui_y1 - v->ui_y0) / per / sc : 0.0F;
}

static bool brawl_tag(HgState *g, const FSession *s, const HudView *v, const Entity *e, s32 port, bool cpu, f32 x, f32 y, UiDrawList *dl)
{
    (void)dl;
    if (!g || !s || !v || !e || port < 0 || port >= HG_MAX_PLAYERS || !tag_load(g)) return false;
    const World *w = &s->sim.world;
    if (!fsession_player_entity(w, e)) return true;   // (one head cursor per player)
    // the camera far out: shown past the distance, hidden again only below it less one
    const f32 far_at = brawl_icf(w, TAG_FAR_IC), half = tag_view_half(w, v, e);
    g->tag_far[port] = far_at > 0.0F && half > (g->tag_far[port] ? far_at : far_at + 1.0F);
    const u32 from = w->go_tick, len = cpu ? TAG_SHOW_CPU : TAG_SHOW_HUMAN;
    const bool start = (w->tick >= from && w->tick < from + len) || SDL_getenv("SM_HUD_TAG_ALWAYS");   // (captures: every tag, whatever the wait)
    if (!start && !g->tag_far[port]) return true;   // (the game hides it now)
    const s32 k = cpu ? 4 : port & 3;
    const MeshImage *im = g->tag_im[k] ? g->tag_im[k] : g->tag_im[0];
    if (!im || !v->fb_w || !v->fb_h || v->ui_x1 <= v->ui_x0 || v->ui_y1 <= v->ui_y0) return false;
    const f32 vw = (f32)v->fb_w, vh = (f32)v->fb_h;
    {   // the game's cursor point (ftExternalValueAccesser::getCursorPos): the ground shape's top plus IC 3080 x the scale plus LA-Float 18,
        // on the drawn position (claim brawl.hud.tag; hud.c's point, the top + 2, stood 1.4 low)
        const f32 sc = entity_game(w, e)->unit_scale > 0.0F ? entity_game(w, e)->unit_scale : 1.0F, fs = e->posture.scale > 0.0F ? e->posture.scale : 1.0F;
        const Vec2 p = debug_entity_pos(w, v->prev, v->alpha, (s32)(e - w->entities));
        const f32 over = brawl_char(w, e)->icf[TAG_CURSOR_IC - 3000];   // (a fighter attribute: ftParamCustomize, IC 3000..3115)
        Vec2 q = { p.x, p.y + (e->coll.diamond.top + over * fs + brawl_cext(e)->la_float[18]) * sc };
        // a model constrained to its tether grab's article: its rough position (node 301 as last placed) plus twice IC 3080 x the scale
        // (claim brawl.hud.tag-constraint: Toon Link's Catch, whose tag stood 2 high over his shape)
        const s16 rn = brawl_node(brawl_char(w, e), 301);
        Mat43 m[SM_MAX_BONES];
        f32 qz = 0.0F;
        if (rn >= 0 && brawl_cursor_constrained(w, e) && (u32)rn < brawl_skel_pose(w, e, m)) {
            const f32 dx = p.x - e->posture.pos.x * sc, dy = p.y - e->posture.pos.y * sc;   // (the drawn position's interpolation)
            q = (Vec2){ m[rn].m[3][0] * sc + dx, (m[rn].m[3][1] + 2.0F * over * fs + brawl_cext(e)->la_float[18]) * sc + dy };
            qz = m[rn].m[3][2] * sc;   // (the point is projected with its depth: the node stands off the stage's plane)
        }
        Vec2 u = v->view_proj ? camera_world_to_ui_vp(v->view_proj, v->fb_w, v->fb_h, q) : camera_world_to_ui(v->cam_center, v->cam_half, v->fb_w, v->fb_h, q);
        if (v->view_proj && qz != 0.0F) {
            const f32 *M = v->view_proj;
            f32 x0, y0, x1, y1;
            ui_render_visible(v->fb_w, v->fb_h, &x0, &y0, &x1, &y1);
            const f32 cx = M[0] * q.x + M[4] * q.y + M[8] * qz + M[12], cy = M[1] * q.x + M[5] * q.y + M[9] * qz + M[13];
            const f32 cw = fmaxf(M[3] * q.x + M[7] * q.y + M[11] * qz + M[15], 1e-6F);
            u = (Vec2){ (x0 + x1) * 0.5F + cx / cw * (x1 - x0) * 0.5F, (y0 + y1) * 0.5F - cy / cw * (y1 - y0) * 0.5F };
        }
        x = u.x, y = u.y;
    }
    // the head point in viewport pixels from the bottom-left, the image's pixel in screen pixels
    const f32 hx = (x - v->ui_x0) / (v->ui_x1 - v->ui_x0) * vw, hy = (v->ui_y1 - y) / (v->ui_y1 - v->ui_y0) * vh;
    const f32 kp = 0.5F * vh / BRAWL_INFO_HALF_H / TAG_PX;
    const f32 x0 = hx - g->tag_ox[k] * kp, x1 = hx + (g->tag_w[k] - g->tag_ox[k]) * kp;
    const f32 y1 = hy + g->tag_oy[k] * kp, y0 = hy - (g->tag_h[k] - g->tag_oy[k]) * kp;
    const f32 X0 = x0 / vw * 2.0F - 1.0F, X1 = x1 / vw * 2.0F - 1.0F, Y0 = y0 / vh * 2.0F - 1.0F, Y1 = y1 / vh * 2.0F - 1.0F;
    Tri2dVert q[6];
    const f32 c[4][4] = { { X0, Y1, 0, 0 }, { X1, Y1, 1, 0 }, { X1, Y0, 1, 1 }, { X0, Y0, 0, 1 } };
    static const int kIdx[6] = { 0, 1, 2, 0, 2, 3 };
    for (int i = 0; i < 6; i++) {
        Tri2dVert *o = &q[i];
        o->x = c[kIdx[i]][0], o->y = c[kIdx[i]][1], o->u = c[kIdx[i]][2], o->v = c[kIdx[i]][3];
        for (int j = 0; j < 4; j++) o->mul[j] = 1.0F, o->add[j] = 0.0F;
    }
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport(0, 0, (s32)v->fb_w, (s32)v->fb_h, false);
    tri2d_draw(im, q, 6, TRI2D_ALPHA);
    mesh_viewport(old[0], old[1], old[2], old[3], false);
    return true;
}

const HgDesc kHudGameBrawl = { SM_GAME_BRAWL, brawl_hud_create, brawl_hud_destroy, brawl_hud_present, brawl_hud_hud, brawl_tag };
