// sm4shshot — render Smash 4 models through the frontend's model pass into PNGs, for looking at the
// importer's output (FRONTEND §3.5, §3.6). Opens a small window for the GL context.
//
//   sm4shshot [--img IMG] --out DIR [--scenario FILE [--shots T1,T2,...]] [--fighter NAME]
//   sm4shshot [--img IMG] --out DIR --roster DEMO[@FRAME]
//             only roster_NN.png: every fighter in a menu motion (DEMO: wait, appeal_hi, appeal_s,
//             appeal_lw, win, lose; 0 the bind pose) at FRAME, 8 to an image (1920x1080), its
//             visibility from the motion's material animations (the sweep for always-visible
//             alternative meshes)
//
// Writes into DIR (default outside the repo; extracted game art may be committed in the repo):
//   fighters_rest.png    a grid of fighters at rest (their bind pose), front; fighters_rest2.png more
//   fighters_side.png    the same turned to the side; fighters_back.png from behind
//   costumes.png         every costume of a few fighters
//   stage_<folder>.png   Final Destination and Battlefield at rest, framed on their camera bounds
//   match_<tick>.png     a sim-driven match from a Smash 4 trace scenario (tests/sm4sh, default
//                        hits_smash_050.txt: Mario dashes at Fox and forward-smashes him), posed by the
//                        sim's bone matrices, with the debug shapes on top; _close / _close_debug zoom
//                        on the fighters, models only then with the hurtboxes
//   art.png              icons, portraits, renders and stock icons through the UI hooks
// --fighter NAME writes only fighter_{front,side,back,costumes}.png for that fighter.
// The scenario's inputs play from Wait on Final Destination (the fighters spawn at the trace's
// positions); the match flow before the first input (the entrance) is skipped, so the ticks are the
// script's minus that offset.
#include "sm_imagepath.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ddraw.h"
#include "debug_world.h"
#include "gfx.h"
#include "mesh.h"
#include "models.h"
#include "rm_png.h"
#include "sm4sh_game.h"
#include "sm4sh_fighter.h"
#include "sm4sh_fighters.h"
#include "sm4sh_model.h"
#include "sm_sim.h"
#include "ui_render.h"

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

static void grid(Models *m, const char *const *names, s32 n, s32 cols, f32 rot, const char *file)
{
    u32 w, h;
    if (!frame(&w, &h)) return;
    s32 rows = (n + cols - 1) / cols;
    s32 cw = (s32)w / cols, ch = (s32)h / rows;
    for (s32 i = 0; i < n; i++) {
        s32 x = (i % cols) * cw, y = (s32)h - (i / cols + 1) * ch;
        if (!models_draw_sm4sh_fighter_rect(m, names[i], 0, rot, 1.0F, x + 4, y + 4, cw - 8, ch - 8)) printf("grid: %s failed\n", names[i]);
    }
    mesh_viewport_reset(w, h);
    save(file, w, h);
}

// Every fighter kind with a model, in pages of 24 (a fresh model cache per page: all of them at once
// would hold ~1 GB on the GPU).
static Models *all_grid(Models *m)
{
    Sm4shFs *fs = sm4sh_loader_fs();
    const Sm4shKinds *k = sm4sh_fs_kinds(fs);
    static const char *names[80];
    s32 n = 0;
    for (int i = 0; k && i < k->n && n < 80; i++)
        if (sm4sh_costume_count(fs, k->names[i])) names[n++] = k->names[i];
    for (s32 page = 0; page * 24 < n; page++) {
        char file[64];
        snprintf(file, sizeof file, "fighters_all%d.png", (int)page);
        grid(m, names + page * 24, n - page * 24 < 24 ? n - page * 24 : 24, 8, 0.0F, file);
        models_destroy(m);
        m = models_create(false);
        models_install_ui_hooks(m);
    }
    return m;
}

// --roster: every fighter kind with a model in a demo motion, 8 to an image (a fresh model cache per image).
static Models *roster(Models *m, const char *arg)
{
    char demo[32];
    f32 t = 0.0F;
    snprintf(demo, sizeof demo, "%s", arg);
    char *at = strchr(demo, '@');
    if (at) *at = 0, t = (f32)atof(at + 1);
    static const char *const kDemo[] = { "win", "win_wait", "lose", "wait", "appeal_hi", "appeal_s", "appeal_lw" };
    s32 d = -1;
    for (s32 i = 0; i < SM4SH_DEMO_COUNT; i++)
        if (!strcmp(demo, kDemo[i])) d = i;
    Sm4shFs *fs = sm4sh_loader_fs();
    const Sm4shKinds *k = sm4sh_fs_kinds(fs);
    static const char *names[80];
    s32 n = 0;
    for (int i = 0; k && i < k->n && n < 80; i++)
        if (sm4sh_costume_count(fs, k->names[i])) names[n++] = k->names[i];
    for (s32 i = 0; i < n; i += 8) {
        u32 w, h;
        if (!frame(&w, &h)) break;
        char file[64];
        snprintf(file, sizeof file, "roster_%02d.png", (int)(i / 8));
        for (s32 j = i; j < i + 8 && j < n; j++) {
            s32 x = ((j - i) % 4) * (s32)w / 4, y = (s32)h - ((j - i) / 4 + 1) * (s32)h / 2;
            printf("%s %d: %s\n", file, (int)(j - i), names[j]);
            bool ok = d >= 0 ? models_draw_sm4sh_demo_rect(m, names[j], 0, d, t, 0.0F, 1.0F, x + 4, y + 4, (s32)w / 4 - 8, (s32)h / 2 - 8)
                             : models_draw_sm4sh_fighter_rect(m, names[j], 0, 0.0F, 1.0F, x + 4, y + 4, (s32)w / 4 - 8, (s32)h / 2 - 8);
            if (!ok) printf("roster: %s did not draw\n", names[j]);
        }
        mesh_viewport_reset(w, h);
        save(file, w, h);
        models_destroy(m);
        m = models_create(false);
        models_install_ui_hooks(m);
    }
    return m;
}

static void costumes(Models *m, const char *const *names, s32 n, const char *file)
{
    u32 w, h;
    if (!frame(&w, &h)) return;
    Sm4shFs *fs = sm4sh_loader_fs();
    s32 cols = 8, rows = n;
    s32 cw = (s32)w / cols, ch = (s32)h / rows;
    for (s32 i = 0; i < n; i++) {
        s32 nc = sm4sh_costume_count(fs, names[i]);
        for (s32 c = 0; c < nc && c < cols; c++) {
            s32 x = c * cw, y = (s32)h - (i + 1) * ch;
            models_draw_sm4sh_fighter_rect(m, names[i], c, 0.4F, 1.0F, x + 4, y + 4, cw - 8, ch - 8);
        }
    }
    mesh_viewport_reset(w, h);
    save(file, w, h);
}

// Frame a stage's camera bounds (or its collision's) at the window's aspect.
static void stage_camera(const Stage *st, u32 w, u32 h, Vec2 *cc, Vec2 *ch)
{
    StageRect c = st->camera;
    if (c.right <= c.left || c.top <= c.bottom) c = st->bounds, c.top += (c.right - c.left) * 0.4F;
    if (c.right <= c.left || c.top <= c.bottom) c = (StageRect){ -150, 150, 120, -60 };
    f32 cx = (c.left + c.right) * 0.5F, cy = (c.top + c.bottom) * 0.5F;
    f32 hy = (c.top - c.bottom) * 0.5F, hx = (c.right - c.left) * 0.5F;
    if (hx < hy * (f32)w / (f32)h) hx = hy * (f32)w / (f32)h;
    else hy = hx * (f32)h / (f32)w;
    *cc = (Vec2){ cx, cy };
    *ch = (Vec2){ hx, hy };
}

static void stage_shot(Models *m, const char *folder)
{
    char err[256], file[96];
    static MatchAssets assets;
    match_assets_init(&assets);
    Stage st;
    memset(&st, 0, sizeof st);
    if (!sm4sh_match_begin(&assets, err, sizeof err) && !sm4sh_match_set_stage(&assets, folder, err, sizeof err)) {
        sm4sh_match_end(&assets);
        st = assets.stage;
    } else {
        printf("stage %s: no collision (%s); framing a default\n", folder, err);
    }
    u32 w, h;
    if (!frame(&w, &h)) return;
    Vec2 cc, ch;
    stage_camera(&st, w, h, &cc, &ch);
    static Sim none;
    if (!models_draw_world_sm4sh(m, &none.world, NULL, 1.0F, folder, NULL, cc, ch, 1.0F, w, h)) printf("stage %s: no model\n", folder);
    snprintf(file, sizeof file, "stage_%s.png", folder);
    save(file, w, h);
    // with the collision on top (a Sim bound to the stage's assets, no fighters)
    if (!frame(&w, &h)) return;
    models_draw_world_sm4sh(m, &none.world, NULL, 1.0F, folder, NULL, cc, ch, 1.0F, w, h);
    if (st.nlines) {
        static Sim s;
        sim_init(&s, &assets, 0, 1);
        DebugLayers l = debug_layers_default();
        ddraw_begin();
        debug_draw_world(&s.world, NULL, 1.0F, 1.0F, &l);
        ddraw_flush(cc, ch);
    }
    snprintf(file, sizeof file, "stage_%s_debug.png", folder);
    save(file, w, h);
}

// Each model folder of a stage alone, in a grid, with the stage's camera: which parts make up what.
static void stage_parts(const char *folder)
{
    Sm4shStageModel sm;
    char err[256], file[96];
    if (!sm4sh_stage_model_import(sm4sh_loader_fs(), folder, &sm, err, sizeof err)) {
        printf("stage parts %s: %s\n", folder, err);
        return;
    }
    static MatchAssets assets;
    match_assets_init(&assets);
    Stage st;
    memset(&st, 0, sizeof st);
    if (!sm4sh_match_begin(&assets, err, sizeof err) && !sm4sh_match_set_stage(&assets, folder, err, sizeof err)) st = assets.stage;
    MeshGpu *g = mesh_upload(&sm.rm);
    u32 sel[128], nsel = 0;
    for (u32 k = 0; k < sm.nmodels && nsel < 128; k++)
        sel[nsel++] = k;
    u32 w, h;
    if (!frame(&w, &h)) return;
    u32 cols = nsel <= 2 ? nsel : nsel <= 8 ? 4 : 8, rows = (nsel + cols - 1) / (cols ? cols : 1);
    u32 cw = w / cols, ch = h / (rows ? rows : 1);
    for (u32 q = 0; q < nsel; q++) {
        u32 k = sel[q];
        u32 *parts = malloc(sizeof *parts * (sm.model_nparts[k] ? sm.model_nparts[k] : 1));
        for (u32 i = 0; i < sm.model_nparts[k]; i++) parts[i] = sm.model_first_part[k] + i;
        s32 x = (s32)((q % cols) * cw), y = (s32)(h - (q / cols + 1) * ch);
        mesh_viewport(x + 2, y + 2, (s32)cw - 4, (s32)ch - 4, true);
        Vec2 cc, hh;
        stage_camera(&st, cw, ch, &cc, &hh);
        hh.x *= 1.3F, hh.y *= 1.3F;
        MeshView v;
        memset(&v, 0, sizeof v);
        f32 dist = hh.y / 0.26795F, proj[16], view[16];
        mesh_mat_perspective(proj, 30.0F, hh.x / hh.y, dist * 0.05F, dist + 1.0e6F);
        mesh_mat_lookat(view, (Vec3){ cc.x, cc.y, dist }, (Vec3){ cc.x, cc.y, 0 }, (Vec3){ 0, 1, 0 });
        mesh_mat_mul(v.view_proj, proj, view);
        memcpy(v.view, view, sizeof view);
        v.light_dir = (Vec3){ 0, 0.6F, 0.8F };
        v.light_col[0] = v.light_col[1] = v.light_col[2] = 0.5F;
        v.ambient[0] = v.ambient[1] = v.ambient[2] = 0.6F;
        v.tint[0] = v.tint[1] = v.tint[2] = v.tint[3] = 1.0F;
        static const Mat43 id = { { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, 0 } } };
        mesh_draw(g, parts, sm.model_nparts[k], &id, 1, &v);
        free(parts);
        printf("stage %s model %2u %-40s parts %u\n", folder, k, sm.model_name[k], sm.model_nparts[k]);
    }
    mesh_viewport_reset(w, h);
    snprintf(file, sizeof file, "stage_parts_%s.png", folder);
    save(file, w, h);
    mesh_destroy(g);
    sm4sh_stage_model_free(&sm);
}

// --- the scenario (probes/cemu input script: tests/sm4sh/*.txt) ---
typedef struct { long tick; int port; u32 buttons; f32 sx, sy; } Ev;
static Ev s_ev[256];
static int s_nev;
static char s_fighter[4][32];
static bool s_dummy[4];
static f32 s_percent[4];

static u32 parse_buttons(const char *s)
{
    u32 b = 0;
    if (!strcmp(s, "-")) return 0;
    for (; *s; s++) switch (*s) {
        case 'A': b |= SM_BTN_A; break; case 'B': b |= SM_BTN_B; break; case 'X': b |= SM_BTN_X; break;
        case 'Y': b |= SM_BTN_Y; break; case 'Z': b |= SM_BTN_Z; break; case 'R': b |= SM_BTN_R; break;
        case 'L': b |= SM_BTN_L; break;
        }
    return b;
}

static f32 s_start_x[4];
static int s_start_lr[4];
static bool s_start_set[4];
static long s_shot_ticks[8];   // --shots: the scenario's ticks to draw (default: the dash, standing and the first button's)
static int s_nshot_ticks;

static bool load_scenario(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return false;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char *hash = strchr(line, '#');
        if (hash) *hash = 0;
        char *tok[12];
        int n = 0;
        for (char *t = strtok(line, " \t\r\n"); t && n < 12; t = strtok(NULL, " \t\r\n")) tok[n++] = t;
        if (!n) continue;
        if (!strcmp(tok[0], "fighters")) {
            for (int i = 1; i < n && i <= 4; i++) snprintf(s_fighter[i - 1], sizeof s_fighter[0], "%s", strcmp(tok[i], "-") ? tok[i] : "");
        } else if (!strcmp(tok[0], "dummy") && n > 1) {
            int p = atoi(tok[1]);
            if (p >= 0 && p < 4) s_dummy[p] = true;
        } else if (!strcmp(tok[0], "start") && n > 3) {   // start PORT X FACING (this tool's: the match's start positions; default -60 / 60)
            int p = atoi(tok[1]);
            if (p >= 0 && p < 4) s_start_x[p] = (f32)atof(tok[2]), s_start_lr[p] = atoi(tok[3]) < 0 ? -1 : 1, s_start_set[p] = true;
        } else if (!strcmp(tok[0], "percent") && n > 2) {
            int p = atoi(tok[1]);
            if (p >= 0 && p < 4) s_percent[p] = (f32)atof(tok[2]);
        } else if (n >= 5 && tok[0][0] >= '0' && tok[0][0] <= '9' && s_nev < 256) {
            s_ev[s_nev++] = (Ev){ atol(tok[0]), atoi(tok[1]), parse_buttons(tok[2]), (f32)atof(tok[3]), (f32)atof(tok[4]) };
        }
    }
    fclose(f);
    return s_nev > 0;
}

static s16 raw_stick(f32 v)
{
    f32 r = v * (f32)SM4SH_STICK_UNIT;
    long k = (long)(r >= 0.0F ? r + 0.5F : r - 0.5F);
    return (s16)(k > 32767 ? 32767 : k < -32767 ? -32767 : k);
}

static void fighters_bounds(const World *w, f32 *x0, f32 *x1, f32 *y0, f32 *y1)
{
    *x0 = 1e9F, *x1 = -1e9F, *y0 = 1e9F, *y1 = -1e9F;
    for (s32 i = 0; i < w->nentities; i++) {
        if (w->entities[i].kind != SM_KIND_FIGHTER) continue;
        Vec3 p = w->entities[i].posture.pos;
        if (p.x < *x0) *x0 = p.x;
        if (p.x > *x1) *x1 = p.x;
        if (p.y < *y0) *y0 = p.y;
        if (p.y > *y1) *y1 = p.y;
    }
}

static void match_frames(Models *m, const Sim *sim, const Sim *prev, long tick)
{
    const Stage *st = world_stage(&sim->world);
    MatchDesc d;
    memset(&d, 0, sizeof d);
    DebugLayers l = debug_layers_default();
    l.bones = true;
    u32 w, h;
    char file[96];
    if (!frame(&w, &h)) return;
    Vec2 cc, ch;
    stage_camera(st, w, h, &cc, &ch);
    ch.x *= 0.6F, ch.y *= 0.6F;
    cc.y -= ch.y * 0.3F;
    models_draw_world_sm4sh(m, &sim->world, &prev->world, 1.0F, "End_f", &d, cc, ch, 1.0F, w, h);
    ddraw_begin();
    debug_draw_world(&sim->world, NULL, 1.0F, 1.0F, &l);
    ddraw_flush(cc, ch);
    snprintf(file, sizeof file, "match_%03ld.png", tick);
    save(file, w, h);
    f32 x0, x1, y0, y1;
    fighters_bounds(&sim->world, &x0, &x1, &y0, &y1);
    for (int pass = 0; pass < 2; pass++) {
        if (!frame(&w, &h)) return;
        Vec2 zc = { (x0 + x1) * 0.5F, (y0 + y1) * 0.5F + 9.0F }, zh = { 0, 14.0F + (y1 - y0) * 0.5F };
        zh.x = zh.y * (f32)w / (f32)h;
        if ((x1 - x0) * 0.5F + 14.0F > zh.x) zh.x = (x1 - x0) * 0.5F + 14.0F, zh.y = zh.x * (f32)h / (f32)w;
        models_draw_world_sm4sh(m, &sim->world, &prev->world, 1.0F, "End_f", &d, zc, zh, 1.0F, w, h);
        if (pass) {
            ddraw_begin();
            debug_draw_world(&sim->world, NULL, 1.0F, 1.0F, &l);
            ddraw_flush(zc, zh);
        }
        snprintf(file, sizeof file, "match_%03ld_close%s.png", tick, pass ? "_debug" : "");
        save(file, w, h);
    }
}

static void match_shot(Models *m, const char *scenario)
{
    if (!load_scenario(scenario)) {
        printf("match: cannot read %s\n", scenario);
        return;
    }
    char err[256];
    MatchAssets *assets = calloc(1, sizeof *assets);
    match_assets_init(assets);
    if (sm4sh_match_begin(assets, err, sizeof err)) {
        printf("match: %s\n", err);
        return;
    }
    CharId chr[4];
    int nf = 0;
    for (int p = 0; p < 4; p++) {
        if (!s_fighter[p][0]) continue;
        s32 id = sm4sh_match_add_char(assets, s_fighter[p]);
        if (id < 0) {
            printf("match: %s failed to load\n", s_fighter[p]);
            return;
        }
        chr[p] = (CharId)id;
        nf++;
    }
    if (sm4sh_match_set_stage(assets, "End_f", err, sizeof err)) {
        printf("match: %s\n", err);
        return;
    }
    sm4sh_match_end(assets);
    static Sim sim, prev;
    sim_init(&sim, assets, 0, nf);
    // The probe's start positions (the traces' first records): -60 facing right, 60 facing left.
    for (int p = 0; p < 4; p++) {
        if (!s_fighter[p][0]) continue;
        f32 sx = s_start_set[p] ? s_start_x[p] : p == 0 ? -60.0F : 60.0F;
        int lr = s_start_set[p] ? s_start_lr[p] : p == 0 ? 1 : -1;
        Entity *e = sm4sh_spawn_fighter(&sim.world, chr[p], p, v3(sx, 0.0F, 0.0F), lr);
        if (!e) {
            printf("match: spawn failed\n");
            return;
        }
        e->fighter.percent = s_percent[p];
        sm4sh_ext(e)->input_enabled = !s_dummy[p];
        sm4sh_ext(e)->flick_jump_bit = 0x8000u;
    }
    long off = s_ev[0].tick - 20, last = s_ev[s_nev - 1].tick - off + 60;
    InputRaw held[SM_MAX_PORTS];
    memset(held, 0, sizeof held);
    int next = 0;
    // Shots: during the dash, standing, the smash's wind-up, the hit, and the launch.
    long shots[8] = { 40, 85, 0, 0, 0, 0, 0, 0 };
    int nshots = 2;
    for (int i = 0; i < s_nev && nshots < 8; i++)
        if (s_ev[i].buttons) {
            long t = s_ev[i].tick - off;
            shots[nshots++] = t + 6;
            shots[nshots++] = t + 14;
            shots[nshots++] = t + 30;
            break;
        }
    if (s_nshot_ticks) {   // --shots: scenario ticks, as the script numbers them
        nshots = s_nshot_ticks;
        for (int k = 0; k < nshots; k++) shots[k] = s_shot_ticks[k] - off;
        if (shots[nshots - 1] + 1 > last) last = shots[nshots - 1] + 1;
    }
    for (long t = 0; t <= last; t++) {
        while (next < s_nev && s_ev[next].tick - off <= t) {
            Ev *ev = &s_ev[next++];
            if (ev->port < 0 || ev->port >= SM_MAX_PORTS) continue;
            held[ev->port].buttons = ev->buttons;
            held[ev->port].stick_x = raw_stick(ev->sx);
            held[ev->port].stick_y = raw_stick(ev->sy);
        }
        for (int p = 0; p < 4; p++)
            if (s_dummy[p]) memset(&held[p], 0, sizeof held[p]);
        prev = sim;
        sim_step(&sim, held);
        for (int k = 0; k < nshots; k++)
            if (shots[k] == t) {
                for (s32 i = 0; i < sim.world.nentities; i++) {
                    const Entity *e = &sim.world.entities[i];
                    if (e->kind != SM_KIND_FIGHTER) continue;
                    const Sm4shExt *x = sm4sh_cext(e);
                    printf("tick %ld: port %d %s status %s motion %d frame %.1f pos (%.2f %.2f) %% %.1f\n", t, e->fighter.port,
                           sm4sh_char(&sim.world, e)->base.name, sm4sh_status_name(x->status), x->motion, (double)x->frame,
                           (double)e->posture.pos.x, (double)e->posture.pos.y, (double)e->fighter.percent);
                }
                match_frames(m, &sim, &prev, t);
            }
    }
}

static void art_shot(void)
{
    static UiDrawList dl;
    dl.count = 0;
    static const char *const names[] = { "mario", "fox", "bayonetta", "cloud", "diddy", "sheik", "rosetta", "szerosuit",
                                         "sonic", "mewtwo", "mariod", "koopajr" };
    Sm4shFs *fs = sm4sh_loader_fs();
    const Sm4shKinds *k = sm4sh_fs_kinds(fs);
    for (s32 i = 0; i < 12; i++) {
        s32 kind = sm4sh_kind_by_name(k, names[i]);
        s32 c = i % 3;
        f32 x = 6.0F + (f32)i * 25.5F;
        uidl_image(&dl, x, 4.0F, 24.0F, 24.0F, UI_IMG_SM4SH_RENDER(kind, c), 0xFFFFFFFFu, 0);
        uidl_image(&dl, x, 30.0F, 24.0F, 24.0F, UI_IMG_SM4SH_PORTRAIT(kind, c), 0xFFFFFFFFu, 0);
        uidl_image(&dl, x + 2.0F, 56.0F, 20.0F, 20.0F, UI_IMG_SM4SH_ICON(kind, c), 0xFFFFFFFFu, 0);
        uidl_image(&dl, x + 5.0F, 78.0F, 14.0F, 14.0F, UI_IMG_SM4SH_STOCK(kind, c), 0xFFFFFFFFu, 0);
    }
    // every costume's stock icon and render of two fighters
    static const char *const two[] = { "mario", "bayonetta" };
    for (s32 r = 0; r < 2; r++) {
        s32 kind = sm4sh_kind_by_name(k, two[r]);
        for (s32 c = 0; c < 8; c++) {
            f32 x = 6.0F + (f32)c * 19.0F + (f32)r * 158.0F;
            uidl_image(&dl, x, 100.0F, 18.0F, 18.0F, UI_IMG_SM4SH_RENDER(kind, c), 0xFFFFFFFFu, 0);
            uidl_image(&dl, x + 3.0F, 120.0F, 12.0F, 12.0F, UI_IMG_SM4SH_STOCK(kind, c), 0xFFFFFFFFu, 0);
        }
    }
    u32 w, h;
    if (!frame(&w, &h)) return;
    ui_render_draw(&dl, w, h);
    save("art.png", w, h);
}

int main(int argc, char **argv)
{
    const char *img = getenv("SM4SH_IMG"), *scenario = SM_SOURCE_DIR "/tests/sm4sh/hits_smash_050.txt", *only = NULL, *roster_arg = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--img") && i + 1 < argc) img = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) s_out = argv[++i];
        else if (!strcmp(argv[i], "--scenario") && i + 1 < argc) scenario = argv[++i];
        else if (!strcmp(argv[i], "--fighter") && i + 1 < argc) only = argv[++i];
        else if (!strcmp(argv[i], "--roster") && i + 1 < argc) roster_arg = argv[++i];
        else if (!strcmp(argv[i], "--shots") && i + 1 < argc) {   // T1,T2,...: with --scenario, only the match's frames at those ticks
            for (char *t = strtok(argv[++i], ","); t && s_nshot_ticks < 8; t = strtok(NULL, ",")) s_shot_ticks[s_nshot_ticks++] = atol(t);
        }
        else {
            fprintf(stderr, "usage: sm4shshot [--img IMG] --out DIR [--scenario FILE] [--fighter NAME] [--roster DEMO[@FRAME]]\n");
            return 2;
        }
    }
    if (!s_out) {
        fprintf(stderr, "usage: sm4shshot [--img IMG] --out DIR [--scenario FILE] [--fighter NAME] [--roster DEMO[@FRAME]]\n");
        return 2;
    }
    if (!img) img = SM_IMAGE_SM4SH();
    char err[256];
    if (sm4sh_open(img, err, sizeof err)) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    rm_mkdirs(s_out);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    gfx_pre_window_setup();
    SDL_Window *win = SDL_CreateWindow("sm4shshot", roster_arg ? 1920 : 1280, roster_arg ? 1080 : 720, gfx_window_flags() | SDL_WINDOW_HIDDEN);   // (headless: never shown)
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

    if (roster_arg) {
        m = roster(m, roster_arg);
        models_destroy(m);
        gfx_device_destroy(s_gfx);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 0;
    }
    if (only) {   // one fighter, large: front, side, back, and its costumes
        const char *one[4] = { only, only, only, only };
        grid(m, one, 1, 1, 0.0F, "fighter_front.png");
        grid(m, one, 1, 1, 1.5707963F, "fighter_side.png");
        grid(m, one, 1, 1, 3.1415926F, "fighter_back.png");
        costumes(m, one, 1, "fighter_costumes.png");
        models_destroy(m);
        gfx_device_destroy(s_gfx);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 0;
    }
    if (scenario && s_nshot_ticks) {   // --shots: the match only
        match_shot(m, scenario);
        models_destroy(m);
        gfx_device_destroy(s_gfx);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 0;
    }
    // DESIGN §1.1's tier-1 cast first, then others with hard cases (capes, tails, the flip).
    static const char *const cast[] = { "bayonetta", "cloud", "diddy", "sheik", "rosetta", "szerosuit", "fox", "sonic",
                                        "mario", "mewtwo", "link", "pikachu", "kirby", "koopa", "marth", "gamewatch" };
    grid(m, cast, 8, 4, 0.0F, "fighters_rest.png");
    grid(m, cast + 8, 8, 4, 0.0F, "fighters_rest2.png");
    grid(m, cast, 16, 8, 1.5707963F, "fighters_side.png");
    grid(m, cast, 16, 8, 3.1415926F, "fighters_back.png");
    m = all_grid(m);
    static const char *const cos[] = { "mario", "fox", "cloud", "bayonetta" };
    costumes(m, cos, 4, "costumes.png");
    stage_shot(m, "End_f");
    stage_shot(m, "BattleField_f");
    stage_parts("End_f");
    stage_parts("BattleField_f");
    match_shot(m, scenario);
    art_shot();
    ModelsStats st = models_stats(m);
    printf("models: %u fighters, %u stages, %u images, %.1f MB on the GPU, %.0f ms importing\n", st.fighters, st.stages, st.images,
           (double)st.gpu_bytes / 1048576.0, (double)st.total_load_ms);
    models_destroy(m);
    gfx_device_destroy(s_gfx);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
