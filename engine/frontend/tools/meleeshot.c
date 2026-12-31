// meleeshot — render Melee models through the frontend's model pass into PNGs, for looking at the
// importer's output (FRONTEND §3.8 M6). Opens a small window for the GL context.
//
//   meleeshot [--iso ISO] [--items] [--stages] --out DIR
//
// Writes into DIR (default outside the repo; extracted game art may be committed in the repo):
//   fighters_pose.png   a grid of fighters in their first victory motion
//   fighters_rest.png   the same fighters at rest, front and side
//   costumes.png        every costume of a few fighters
//   stage_<name>.png    each Melee stage at rest, framed on its camera bounds
//   match_<stage>.png   a sim-driven match (the sim's joint matrices) with the debug shapes on top
//   match_items*.png    Fox's lasers and Sheik's needles in flight (the article models; --items: only these)
//   art.png             portraits, stock icons and character select icons through the UI hooks
//   stageanim_<stage>_<tick>.png  (--stages: only these) the moving stages as the sim has them at a
//                       few ticks of an idle match: Fountain of Dreams' platforms, Randall, Pokemon
//                       Stadium through its first transformation
#include "sm_imagepath.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ddraw.h"
#include "debug_world.h"
#include "gfx.h"
#include "melee_fighters.h"
#include "melee_game.h"
#include "melee_model.h"
#include "melee_stage.h"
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

static s32 kind_of(const char *name) { return melee_kind_from_name(name); }

static void grid(Models *m, const char *const *names, s32 n, s32 cols, s32 demo, f32 t, f32 rot, const char *file)
{
    u32 w, h;
    if (!frame(&w, &h)) return;
    s32 rows = (n + cols - 1) / cols;
    s32 cw = (s32)w / cols, ch = (s32)h / rows;
    for (s32 i = 0; i < n; i++) {
        s32 k = kind_of(names[i]);
        s32 x = (i % cols) * cw, y = (s32)h - (i / cols + 1) * ch;
        if (k >= 0) models_draw_melee_fighter_rect(m, k, 0, demo, t, rot, 1.0F, x + 4, y + 4, cw - 8, ch - 8);
    }
    mesh_viewport_reset(w, h);
    save(file, w, h);
}

// A match scene: a Melee stage and fighters from a sim stepped `ticks` frames with scripted pads,
// the debug shapes (collision, bones) drawn over the models.
static void match_shot(Models *m, const char *stage, const char *const *fighters, s32 nf, s32 ticks, bool specials,
                       const char *file)
{
    char err[256];
    MatchAssets *assets = calloc(1, sizeof *assets);
    match_assets_init(assets);
    if (melee_match_begin(assets, err, sizeof err)) {
        printf("match: %s\n", err);
        return;
    }
    SimSlot slots[4];
    for (s32 i = 0; i < nf; i++) {
        slots[i].chr = melee_match_add_char(assets, kind_of(fighters[i]));
        slots[i].port = i;
    }
    if (melee_match_set_stage(assets, stage, err, sizeof err)) {
        printf("match: %s\n", err);
        return;
    }
    melee_match_end(assets);
    static Sim sim;
    sim_init(&sim, assets, 1, nf + MELEE_ITEM_SLOTS);
    if (!sim_start_match(&sim, slots, nf)) {
        printf("match: spawn failed\n");
        return;
    }
    static Sim prev;   // a whole Sim: posing from it finds the assets through the enclosing Sim
    for (s32 t = 0; t < ticks; t++) {
        SmPad pads[4];
        memset(pads, 0, sizeof pads);
        if (specials) {
            // P1 fires its blaster twice late (the shots mustn't reach P2 before the capture); P2
            // holds B to charge needles and lets go to throw them.
            if (t == ticks - 24 || t == ticks - 12) pads[0].buttons = SM_PAD_B;
            if (t >= 20 && t < ticks - 16) pads[1].buttons = SM_PAD_B;
        } else {
            // P1 walks right then jumps; P2 dashes left then attacks.
            if (t > 30 && t < 70) pads[0].sx = 60;
            if (t == 75) pads[0].buttons = SM_PAD_X;
            if (t > 30 && t < 55) pads[1].sx = -127;
            if (t >= ticks - 8) pads[1].buttons = SM_PAD_A;
        }
        prev = sim;
        sim_step_pads(&sim, pads, nf);
    }
    const Stage *st = world_stage(&sim.world);
    MatchDesc d;
    memset(&d, 0, sizeof d);
    u32 w, h;
    if (!frame(&w, &h)) return;
    // Frame the stage's camera bounds (canonical units = Melee units).
    f32 cx = (st->camera.left + st->camera.right) * 0.5F, cy = (st->camera.top + st->camera.bottom) * 0.5F;
    f32 hy = (st->camera.top - st->camera.bottom) * 0.35F, hx = hy * (f32)w / (f32)h;
    Vec2 cc = { cx, cy - hy * 0.2F }, ch = { hx, hy };
    models_draw_world(m, &sim.world, &prev.world, 1.0F, melee_stage_index(stage), &d, cc, ch, 1.0F, w, h);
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
        models_draw_world(m, &sim.world, &prev.world, 1.0F, melee_stage_index(stage), &d, zc, zh, 1.0F, w, h);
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

// An idle two-Fox match on `stage`, the stage drawn at each of `at` (ascending ticks).
static void stage_anim_shot(Models *m, const char *stage, const s32 *at, s32 nat)
{
    char err[256];
    MatchAssets *assets = calloc(1, sizeof *assets);
    match_assets_init(assets);
    if (melee_match_begin(assets, err, sizeof err)) {
        printf("stageanim: %s\n", err);
        return;
    }
    SimSlot slots[2];
    for (s32 i = 0; i < 2; i++) {
        slots[i].chr = melee_match_add_char(assets, kind_of("fox"));
        slots[i].port = i;
    }
    if (melee_match_set_stage(assets, stage, err, sizeof err)) {
        printf("stageanim: %s\n", err);
        return;
    }
    melee_match_end(assets);
    static Sim sim, prev;
    sim_init(&sim, assets, 1, 2 + MELEE_ITEM_SLOTS);
    if (!sim_start_match(&sim, slots, 2)) return;
    s32 t = 0;
    for (s32 k = 0; k < nat; k++) {
        for (; t < at[k]; t++) {
            SmPad pads[2];
            memset(pads, 0, sizeof pads);
            prev = sim;
            sim_step_pads(&sim, pads, 2);
        }
        const Stage *st = world_stage(&sim.world);
        MatchDesc d;
        memset(&d, 0, sizeof d);
        u32 w, h;
        if (!frame(&w, &h)) return;
        f32 cx = (st->camera.left + st->camera.right) * 0.5F, cy = (st->camera.top + st->camera.bottom) * 0.5F;
        f32 hy = (st->camera.top - st->camera.bottom) * 0.5F, hx = hy * (f32)w / (f32)h;
        Vec2 cc = { cx, cy }, ch = { hx, hy };
        models_draw_world(m, &sim.world, &prev.world, 1.0F, melee_stage_index(stage), &d, cc, ch, 1.0F, w, h);
        DebugLayers l = debug_layers_default();
        ddraw_begin();
        debug_draw_world(&sim.world, NULL, 1.0F, 1.0F, &l);
        ddraw_flush(cc, ch);
        char file[96];
        snprintf(file, sizeof file, "stageanim_%s_%05d.png", stage, (int)at[k]);
        save(file, w, h);
    }
}

static void stage_shot(Models *m, s32 index)
{
    char err[256], file[64];
    // The stage's collision (for its camera bounds) through the sim's match setup, which owns the
    // loader arena melee_stage_load reads into.
    static MatchAssets assets;
    match_assets_init(&assets);
    if (melee_match_begin(&assets, err, sizeof err) || melee_match_set_stage(&assets, melee_stage_name(index), err, sizeof err)) {
        printf("stage %s: %s\n", melee_stage_name(index), err);
        return;
    }
    melee_match_end(&assets);
    Stage st = assets.stage;
    if (st.camera.right <= st.camera.left || st.camera.top <= st.camera.bottom) {
        st.camera = st.bounds;   // no camera points: frame the collision with some room above
        st.camera.top += (st.bounds.right - st.bounds.left) * 0.4F;
    }
    u32 w, h;
    if (!frame(&w, &h)) return;
    f32 cx = (st.camera.left + st.camera.right) * 0.5F, cy = (st.camera.top + st.camera.bottom) * 0.5F;
    f32 hy = (st.camera.top - st.camera.bottom) * 0.5F, hx = (st.camera.right - st.camera.left) * 0.5F;
    if (hx < hy * (f32)w / (f32)h) hx = hy * (f32)w / (f32)h;
    else hy = hx * (f32)h / (f32)w;
    Vec2 cc = { cx, cy }, ch = { hx, hy };
    static Sim none;   // no fighters: only the stage draws
    models_draw_world(m, &none.world, NULL, 1.0F, index, NULL, cc, ch, 1.0F, w, h);
    snprintf(file, sizeof file, "stage_%s.png", melee_stage_name(index));
    save(file, w, h);
}

static void art_shot(void)
{
    static UiDrawList dl;
    dl.count = 0;
    static const char *const names[] = { "mario", "fox", "falco", "marth", "sheik", "peach", "purin", "captain", "ics",
                                         "pikachu", "samus", "zelda" };
    for (s32 i = 0; i < 12; i++) {
        s32 k = kind_of(names[i]);
        f32 x = 6.0F + (f32)i * 25.5F;
        uidl_image(&dl, x, 6.0F, 24.0F, 33.0F, UI_IMG_MELEE_RENDER(k, i % 3), 0xFFFFFFFFu, 0);
        uidl_image(&dl, x + 4.0F, 44.0F, 16.0F, 16.0F, UI_IMG_MELEE_STOCK(k, i % 3), 0xFFFFFFFFu, 0);
        uidl_image(&dl, x, 66.0F, 24.0F, 21.0F, UI_IMG_MELEE_PORTRAIT(k), 0xFFFFFFFFu, 0);
    }
    u32 w, h;
    if (!frame(&w, &h)) return;
    ui_render_draw(&dl, w, h);
    save("art.png", w, h);
}

int main(int argc, char **argv)
{
    const char *iso = getenv("MELEE_ISO");
    bool items_only = false, stages_only = false;
    for (int i = 1; i < argc; i++) {
        if (sm_cache_arg(argc, argv, &i)) continue;   // --cache-dir DIR, --no-cache (sm_cache.h)
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
        else if (!strcmp(argv[i], "--items")) items_only = true;
        else if (!strcmp(argv[i], "--stages")) stages_only = true;
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) s_out = argv[++i];
        else {
            fprintf(stderr, "usage: meleeshot [--iso ISO] [--items] [--stages] --out DIR\n");
            return 2;
        }
    }
    if (!s_out) {
        fprintf(stderr, "usage: meleeshot [--iso ISO] --out DIR\n");
        return 2;
    }
    if (!iso) iso = SM_IMAGE_MELEE();
    char err[256];
    if (melee_open(iso, err, sizeof err)) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    rm_mkdirs(s_out);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    gfx_pre_window_setup();
    SDL_Window *win = SDL_CreateWindow("meleeshot", 1280, 720, gfx_window_flags());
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
    if (stages_only) {
        static const s32 iz[] = { 100, 700, 1300, 1900, 2500 }, st[] = { 100, 400, 560, 700, 1150 },
                         ps[] = { 100, 4050, 4150, 4230, 4280, 4400 };
        stage_anim_shot(m, "izumi", iz, 5);
        stage_anim_shot(m, "story", st, 5);
        stage_anim_shot(m, "pstadium", ps, 6);
        for (s32 s = 0; s < melee_stage_count(); s++) stage_shot(m, s);
    }
    static const char *const items_duo[] = { "fox", "sheik" };
    if (!stages_only) match_shot(m, "last", items_duo, 2, 110, true, "match_items.png");
    if (!items_only && !stages_only) {
        static const char *const cast[] = { "mario", "fox", "falco", "marth", "sheik", "peach", "purin", "captain",
                                            "popo", "pikachu", "samus", "link", "yoshi", "luigi", "drmario", "gamewatch" };
        grid(m, cast, 16, 8, MELEE_DEMO_WIN1, 45.0F, 0.0F, "fighters_pose.png");
        grid(m, cast, 16, 8, -1, 0.0F, 0.0F, "fighters_rest.png");
        grid(m, cast, 16, 8, -1, 0.0F, 1.5707963F, "fighters_side.png");
        grid(m, cast, 16, 8, MELEE_DEMO_LOSE, 30.0F, 0.0F, "fighters_lose.png");
        for (s32 s = 0; s < melee_stage_count(); s++) stage_shot(m, s);
        static const char *const duo[] = { "fox", "marth" };
        match_shot(m, "last", duo, 2, 90, false, "match_last.png");
        static const char *const duo2[] = { "falco", "sheik" };
        match_shot(m, "battle", duo2, 2, 60, false, "match_battle.png");
        art_shot();
    }
    models_destroy(m);
    gfx_device_destroy(s_gfx);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
