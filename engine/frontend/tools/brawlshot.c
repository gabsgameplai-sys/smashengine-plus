// brawlshot — render Brawl models through the frontend's model pass into PNGs, for looking at the
// importer's output (FRONTEND §3.5, §3.6). Opens a small window for the GL context.
//
//   brawlshot [--iso GAME] --out DIR [--fighters a,b,...]
//
// Writes into DIR (default outside the repo; extracted game art may be committed in the repo):
//   fighters_rest.png   a grid of fighters at rest (Wait1 frame 0), front
//   fighters_side.png   the same from the side
//   fighters_pose.png   their first victory motion 45 frames in
//   fighters_lose.png   their Lose motion
//   costumes.png        every costume of a few fighters
//   stage_<name>.png    each stage at rest, framed on its camera bounds
//   match_<stage>*.png  a sim-driven match (the sim's bone matrices), with the debug shapes on top
//   match_lasers*.png   Fox vs Fox: a laser on its way into the other's reflector, then coming back his
//   art.png             renders, stock icons, cell icons and in-match portraits through the UI hooks
#include "sm_imagepath.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_article.h"
#include "brawl_fighters.h"
#include "brawl_game.h"
#include "brawl_model.h"
#include "ddraw.h"
#include "debug_world.h"
#include "gfx.h"
#include "mesh.h"
#include "models.h"
#include "rm_png.h"
#include "sm_sim.h"
#include "ui_render.h"
#include "sm_cache.h"

static GfxDevice *s_gfx;
static const char *s_out;

static bool frame(u32 *w, u32 *h)
{
    GfxFrameResult r = gfx_frame_begin(s_gfx, w, h);
    if (r != GFX_FRAME_OK) return false;
    gfx_clear(0.16F, 0.17F, 0.21F);
    return true;
}

static void save(const char *name, u32 w, u32 h)
{
    u8 *px = malloc((size_t)w * h * 4);
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", s_out, name);
    if (gfx_read_pixels(s_gfx, w, h, px)) {
        for (size_t i = 0; i < (size_t)w * h; i++) px[i * 4 + 3] = 255;
        rm_write_png(path, px, w, h);
        printf("wrote %s (%ux%u)\n", path, w, h);
    }
    free(px);
    gfx_frame_submit(s_gfx);
}

static s32 kind_of(const char *name)
{
    const BrawlFighterFiles *ff = brawl_fighter_by_name(name);
    return ff ? ff->kind : -1;
}

static void grid(Models *m, const char *const *names, s32 n, s32 cols, s32 demo, f32 t, f32 rot, const char *file)
{
    u32 w, h;
    if (!frame(&w, &h)) return;
    s32 rows = (n + cols - 1) / cols;
    s32 cw = (s32)w / cols, ch = (s32)h / rows;
    for (s32 i = 0; i < n; i++) {
        s32 k = kind_of(names[i]);
        s32 x = (i % cols) * cw, y = (s32)h - (i / cols + 1) * ch;
        if (k >= 0) models_draw_brawl_fighter_rect(m, k, 0, demo, t, rot, 1.0F, x + 4, y + 4, cw - 8, ch - 8);
    }
    mesh_viewport_reset(w, h);
    save(file, w, h);
}

static void costumes(Models *m, const char *const *names, s32 n, const char *file)
{
    u32 w, h;
    if (!frame(&w, &h)) return;
    s32 cols = 6, rows = n;
    s32 cw = (s32)w / cols, ch = (s32)h / rows;
    for (s32 i = 0; i < n; i++) {
        s32 k = kind_of(names[i]), nc = brawl_costume_count(k);
        for (s32 c = 0; c < nc && c < cols; c++) {
            s32 x = c * cw, y = (s32)h - (i + 1) * ch;
            models_draw_brawl_fighter_rect(m, k, c, BRAWL_DEMO_WAIT, 0.0F, 0.4F, 1.0F, x + 4, y + 4, cw - 8, ch - 8);
        }
    }
    mesh_viewport_reset(w, h);
    save(file, w, h);
}

// Scripted pads for match_shot. The default: P1 walks right then jumps; P2 dashes left then attacks.
static void pads_walk(s32 t, s32 ticks, SmPad *pads)
{
    if (t > 30 && t < 70) pads[0].sx = 60;
    if (t == 75) pads[0].buttons = SM_PAD_X;
    if (t > 30 && t < 55) pads[1].sx = -127;
    if (t >= ticks - 8) pads[1].buttons = SM_PAD_A;
}

// Fox vs Fox: P2 holds his reflector, P1 fires into it (the shot turned round on its way back).
static void pads_lasers(s32 t, s32 ticks, SmPad *pads)
{
    (void)ticks;
    if (t == 10) pads[1].sy = -127, pads[1].buttons = SM_PAD_B;
    if (t > 10) pads[1].buttons = SM_PAD_B;
    if (t == 14) pads[0].buttons = SM_PAD_B;
}

// A match scene: a Brawl stage and fighters from a sim stepped `ticks` frames with scripted pads,
// the debug shapes (collision, bones, hurtboxes, the articles and reflectors) drawn over the models.
static void match_shot(Models *m, const char *stage, const char *const *fighters, s32 nf, s32 ticks, const char *file,
                       void (*script)(s32 t, s32 ticks, SmPad *pads))
{
    char err[256];
    MatchAssets *assets = calloc(1, sizeof *assets);
    match_assets_init(assets);
    if (brawl_match_begin(assets, err, sizeof err)) {
        printf("match: %s\n", err);
        return;
    }
    SimSlot slots[4];
    for (s32 i = 0; i < nf; i++) {
        slots[i].chr = brawl_match_add_char(assets, fighters[i]);
        slots[i].port = i;
        if (slots[i].chr < 0) {
            printf("match: %s failed to load\n", fighters[i]);
            return;
        }
    }
    if (brawl_match_set_stage(assets, stage, err, sizeof err)) {
        printf("match: %s\n", err);
        return;
    }
    brawl_match_end(assets);
    static Sim sim;
    sim_init(&sim, assets, 1, nf + BRAWL_ARTICLE_SLOTS);
    if (!sim_start_match(&sim, slots, nf)) {
        printf("match: spawn failed\n");
        return;
    }
    // The match flow's GO (brawlsim's harness does the same from the trace): control on.
    for (s32 i = 0; i < sim.world.nentities; i++)
        if (sim.world.entities[i].kind == SM_KIND_FIGHTER) brawl_ext(&sim.world.entities[i])->input_enabled = 1;
    static Sim prev;   // a whole Sim: posing from it finds the assets through the enclosing Sim
    for (s32 t = 0; t < ticks; t++) {
        SmPad pads[4];
        memset(pads, 0, sizeof pads);
        script(t, ticks, pads);
        prev = sim;
        sim_step_pads(&sim, pads, nf);
    }
    const Stage *st = world_stage(&sim.world);
    MatchDesc d;
    memset(&d, 0, sizeof d);
    u32 w, h;
    if (!frame(&w, &h)) return;
    f32 cx = (st->camera.left + st->camera.right) * 0.5F, cy = (st->camera.top + st->camera.bottom) * 0.5F;
    f32 hy = (st->camera.top - st->camera.bottom) * 0.35F, hx = hy * (f32)w / (f32)h;
    if (!(hy > 1.0F)) {
        cx = 0, cy = 30, hy = 80, hx = hy * (f32)w / (f32)h;
    }
    Vec2 cc = { cx, cy - hy * 0.2F }, ch = { hx, hy };
    models_draw_world_brawl(m, &sim.world, &prev.world, 1.0F, stage, &d, cc, ch, 1.0F, w, h);
    DebugLayers l = debug_layers_default();
    l.bones = true;
    ddraw_begin();
    debug_draw_world(&sim.world, NULL, 1.0F, 1.0F, &l);
    ddraw_flush(cc, ch);
    save(file, w, h);
    // Close up on the fighters, models only, then with the debug shapes.
    f32 x0 = 1e9F, x1 = -1e9F, y0 = 1e9F, y1 = -1e9F;
    for (s32 i = 0; i < sim.world.nentities; i++) {
        if (sim.world.entities[i].kind != SM_KIND_FIGHTER) continue;   // frame the fighters, not their projectiles
        Vec3 p = sim.world.entities[i].posture.pos;
        if (p.x < x0) x0 = p.x;
        if (p.x > x1) x1 = p.x;
        if (p.y < y0) y0 = p.y;
        if (p.y > y1) y1 = p.y;
    }
    for (int pass = 0; pass < 2; pass++) {
        if (!frame(&w, &h)) return;
        Vec2 zc = { (x0 + x1) * 0.5F, (y0 + y1) * 0.5F + 9.0F }, zh = { 0, 16.0F + (y1 - y0) * 0.5F };
        zh.x = zh.y * (f32)w / (f32)h;
        if ((x1 - x0) * 0.5F + 14.0F > zh.x) zh.x = (x1 - x0) * 0.5F + 14.0F, zh.y = zh.x * (f32)h / (f32)w;
        models_draw_world_brawl(m, &sim.world, &prev.world, 1.0F, stage, &d, zc, zh, 1.0F, w, h);
        if (pass) {
            ddraw_begin();
            debug_draw_world(&sim.world, NULL, 1.0F, 1.0F, &l);
            ddraw_flush(zc, zh);
        }
        char zf[96];
        snprintf(zf, sizeof zf, "%.*s_close%s.png", (int)(strlen(file) - 4), file, pass ? "_debug" : "");
        save(zf, w, h);
    }
}

static void stage_shot(Models *m, const char *name)
{
    char err[256], file[64];
    static MatchAssets assets;
    match_assets_init(&assets);
    Stage st;
    memset(&st, 0, sizeof st);
    if (!brawl_match_begin(&assets, err, sizeof err) && !brawl_match_set_stage(&assets, name, err, sizeof err)) {
        brawl_match_end(&assets);
        st = assets.stage;
    } else {
        printf("stage %s: no collision (%s); framing a default\n", name, err);
    }
    if (st.camera.right <= st.camera.left || st.camera.top <= st.camera.bottom) {
        st.camera = st.bounds;
        st.camera.top += (st.bounds.right - st.bounds.left) * 0.4F;
    }
    if (st.camera.right <= st.camera.left) st.camera = (typeof(st.camera)){ 0 }, st.camera.left = -150, st.camera.right = 150,
                                           st.camera.bottom = -60, st.camera.top = 120;
    u32 w, h;
    if (!frame(&w, &h)) return;
    f32 cx = (st.camera.left + st.camera.right) * 0.5F, cy = (st.camera.top + st.camera.bottom) * 0.5F;
    f32 hy = (st.camera.top - st.camera.bottom) * 0.5F, hx = (st.camera.right - st.camera.left) * 0.5F;
    if (hx < hy * (f32)w / (f32)h) hx = hy * (f32)w / (f32)h;
    else hy = hx * (f32)h / (f32)w;
    Vec2 cc = { cx, cy }, ch = { hx, hy };
    static Sim none;   // an empty match on the stage's assets (models.c reads the world's assets)
    sim_init(&none, &assets, 1, 1);
    models_draw_world_brawl(m, &none.world, NULL, 1.0F, name, NULL, cc, ch, 1.0F, w, h);
    snprintf(file, sizeof file, "stage_%s.png", name);
    save(file, w, h);
}

// Costume order check: each row a fighter, its character select renders over its costume models.
static void costume_check(Models *m)
{
    static const char *const names[] = { "mario", "fox", "wario", "pikachu", "marth" };
    u32 w, h;
    if (!frame(&w, &h)) return;
    static UiDrawList dl;
    dl.count = 0;
    for (s32 r = 0; r < 5; r++) {
        s32 k = kind_of(names[r]), nc = brawl_costume_count(k);
        for (s32 c = 0; c < nc && c < 12; c++)
            uidl_image(&dl, 4.0F + (f32)c * 26.0F, 2.0F + (f32)r * 36.0F, 12.0F, 15.0F, UI_IMG_BRAWL_RENDER(k, c), 0xFFFFFFFFu, 0);
    }
    for (s32 r = 0; r < 5; r++) {
        s32 k = kind_of(names[r]), nc = brawl_costume_count(k);
        for (s32 c = 0; c < nc && c < 12; c++) {
            // UI x -> pixels: the draw list maps 320x180 onto the window
            s32 px = (s32)((4.0F + (f32)c * 26.0F + 12.0F) * (f32)w / 320.0F), pw = (s32)(13.0F * (f32)w / 320.0F);
            s32 ph = (s32)(17.0F * (f32)h / 180.0F), py = (s32)h - (s32)((2.0F + (f32)r * 36.0F) * (f32)h / 180.0F) - ph;
            models_draw_brawl_fighter_rect(m, k, c, BRAWL_DEMO_WAIT, 0.0F, 0.3F, 1.0F, px, py, pw, ph);
        }
    }
    mesh_viewport_reset(w, h);
    ui_render_draw(&dl, w, h);
    save("costume_check.png", w, h);
}

static void art_shot(void)
{
    static UiDrawList dl;
    dl.count = 0;
    static const char *const names[] = { "mario", "fox", "falco", "marth", "metaknight", "popo", "pikmin", "diddy",
                                         "snake", "pikachu", "samus", "zelda" };
    for (s32 i = 0; i < 12; i++) {
        s32 k = kind_of(names[i]);
        f32 x = 6.0F + (f32)i * 25.5F;
        uidl_image(&dl, x, 4.0F, 24.0F, 30.0F, UI_IMG_BRAWL_RENDER(k, i % 3), 0xFFFFFFFFu, 0);
        uidl_image(&dl, x + 4.0F, 36.0F, 16.0F, 16.0F, UI_IMG_BRAWL_STOCK(k, i % 3), 0xFFFFFFFFu, 0);
        uidl_image(&dl, x, 54.0F, 24.0F, 18.0F, UI_IMG_BRAWL_PORTRAIT(k), 0xFFFFFFFFu, 0);
        uidl_image(&dl, x + 2.0F, 74.0F, 20.0F, 20.0F, UI_IMG_BRAWL_FACE(k, i % 3), 0xFFFFFFFFu, 0);
    }
    u32 w, h;
    if (!frame(&w, &h)) return;
    ui_render_draw(&dl, w, h);
    save("art.png", w, h);
}

int main(int argc, char **argv)
{
    const char *iso = getenv("BRAWL_ISO");
    for (int i = 1; i < argc; i++) {
        if (sm_cache_arg(argc, argv, &i)) continue;   // --cache-dir DIR, --no-cache (sm_cache.h)
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) s_out = argv[++i];
        else {
            fprintf(stderr, "usage: brawlshot [--iso GAME] --out DIR\n");
            return 2;
        }
    }
    if (!s_out) {
        fprintf(stderr, "usage: brawlshot [--iso GAME] --out DIR\n");
        return 2;
    }
    if (!iso) iso = SM_IMAGE_BRAWL();
    char err[256];
    if (brawl_open(iso, err, sizeof err)) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    rm_mkdirs(s_out);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    gfx_pre_window_setup();
    SDL_Window *win = SDL_CreateWindow("brawlshot", 1280, 720, gfx_window_flags());
    if (!win) {
        fprintf(stderr, "window: %s\n", SDL_GetError());
        return 1;
    }
    s_gfx = gfx_device_create(win, false);
    if (!s_gfx || !ddraw_init() || !ui_render_init()) return 1;
    Models *m = models_create(false);
    if (!m) return 1;
    models_install_ui_hooks(m);
    for (int i = 0; i < 3; i++) SDL_PumpEvents();

    static const char *const cast[] = { "metaknight", "popo", "pikmin", "diddy", "marth", "snake", "falco", "pikachu",
                                        "mario", "fox", "kirby", "koopa", "zelda", "sonic", "ike", "wario" };
    grid(m, cast, 8, 4, BRAWL_DEMO_WAIT, 0.0F, 0.0F, "fighters_rest.png");
    grid(m, cast + 8, 8, 4, BRAWL_DEMO_WAIT, 0.0F, 0.0F, "fighters_rest2.png");
    grid(m, cast, 16, 8, BRAWL_DEMO_WAIT, 0.0F, 1.5707963F, "fighters_side.png");
    grid(m, cast, 16, 8, BRAWL_DEMO_WIN1, 45.0F, 0.0F, "fighters_pose.png");
    grid(m, cast, 16, 8, BRAWL_DEMO_LOSE, 30.0F, 0.0F, "fighters_lose.png");
    static const char *const cos[] = { "metaknight", "fox", "marth", "popo" };
    costumes(m, cos, 4, "costumes.png");
    static const char *const stages[] = { "FINAL", "BATTLEFIELD", "VILLAGE_00_en", "STARFOX_GDIFF", "CRAYON", "RESULT_en" };
    for (size_t s = 0; s < sizeof stages / sizeof stages[0]; s++) stage_shot(m, stages[s]);
    static const char *const duo[] = { "fox", "marth" };
    match_shot(m, "FINAL", duo, 2, 90, "match_final.png", pads_walk);
    static const char *const duo2[] = { "metaknight", "falco" };
    match_shot(m, "BATTLEFIELD", duo2, 2, 60, "match_battlefield.png", pads_walk);
    static const char *const foxes[] = { "fox", "fox" };
    match_shot(m, "FINAL", foxes, 2, 30, "match_lasers.png", pads_lasers);
    match_shot(m, "FINAL", foxes, 2, 44, "match_lasers_back.png", pads_lasers);
    art_shot();
    costume_check(m);
    models_destroy(m);
    gfx_device_destroy(s_gfx);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
