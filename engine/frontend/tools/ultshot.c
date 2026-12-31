// ultshot — render Ultimate models through the frontend's model pass into PNGs, for looking at the
// importer's output (FRONTEND §3.5, §3.6). Opens a small window for the GL context.
//
//   ultshot [--arc data.arc] [--cache DIR] [--labels DIR] --out DIR [--scenario tests/ultimate/X.txt]
//           [--shots T1,T2,...] [--spawn X0,X1] [--cache-dir DIR] [--no-cache]
//   ultshot ... --out DIR --roster MOTION[@FRAME] [--roster-skip N | --roster-fighter NAME]
//           only roster_NN.png: every fighter with a body model in MOTION ("wait", "special_lw@20"),
//           8 to an image (1920x1080), front (the sweep for always-visible alternative meshes); the
//           model cache holds 64 fighters, so a second run with --roster-skip 64 draws the rest);
//           --roster-fighter: only NAME, large (roster_NAME.png)
//   ultshot ... --roster ... [--roster-per N] [--roster-list a,b,..] [--costume K] [--theme DIR] [--tag NAME]
//           N fighters to an image (default 8), the listed fighters only, costume K, recoloured by a theme folder's
//           [[costume]] rules (FRONTEND §3.18; the fighters' texture labels are built into the import cache the
//           first time: seconds each); --tag names the images (roster_<tag>_NN.png)
// The extraction cache and labels default to ultimatesim's (under the import cache's root).
//
// Writes into DIR (default outside the repo; extracted game art may be committed in the repo):
//   fighters_big.png    four fighters large in their wait motion, front (and _back)
//   fighters_rest.png   a grid of fighters in their wait motion (frame 0), front
//   fighters_side.png   the same from the side
//   fighters_pose.png   a forward smash 12 frames in (skinning under a big pose)
//   costumes.png        the eight costumes of a few fighters
//   stage_fd.png        Final Destination at rest, framed on its camera bounds
//   match_tNNN*.png     a sim-driven match (the sim's bone matrices) of the scenario's fighters with its
//                       scripted inputs, the stage, and the debug shapes over it; close-ups with and
//                       without the debug shapes
//   match_swap_tNNN*    the same with the fighters' sides swapped and the sticks mirrored
//   art.png             the UI art (cell icons, selected-fighter portraits, stock icons, renders) through
//                       the UI hooks
// The scenario's fighters spawn at --spawn (default 36,-36: the Switch probe's spawns on Final
// Destination, the tests' seed) facing the centre, standing, with control from tick 0 (no entrance:
// the scenario's GO is not replayed); its input lines play on their ticks.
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
#include "sm_cache.h"
#include "sm_sim.h"
#include "theme.h"
#include "ui_render.h"
#include "ult_fighter.h"
#include "ult_fs.h"
#include "ult_game.h"
#include "ult_model.h"

static GfxDevice *s_gfx;
static const char *s_out;
static s32 s_costume;          // --costume: the roster's costume
static s32 s_per = 8;          // --roster-per
static const char *s_tag;      // --tag
static const char *s_list;     // --roster-list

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

static void grid(Models *m, const char *const *names, s32 n, s32 cols, const char *motion, f32 t, f32 rot, const char *file)
{
    u32 w, h;
    if (!frame(&w, &h)) return;
    s32 rows = (n + cols - 1) / cols;
    s32 cw = (s32)w / cols, ch = (s32)h / rows;
    for (s32 i = 0; i < n; i++) {
        s32 x = (i % cols) * cw, y = (s32)h - (i / cols + 1) * ch;
        if (!models_draw_ult_fighter_rect(m, names[i], s_costume, motion, t, rot, 1.0F, x + 4, y + 4, cw - 8, ch - 8))
            printf("grid: %s did not draw\n", names[i]);
    }
    mesh_viewport_reset(w, h);
    save(file, w, h);
}

// --roster: every fighter kind with a body model, 8 to an image.
static void roster(Models *m, const char *arg, s32 skip, const char *only)
{
    char motion[64];
    f32 t = 0.0F;
    snprintf(motion, sizeof motion, "%s", arg);
    char *at = strchr(motion, '@');
    if (at) *at = 0, t = (f32)atof(at + 1);
    if (only) {
        char file[96];
        snprintf(file, sizeof file, "roster_%s.png", only);
        grid(m, &only, 1, 1, motion, t, 0.0F, file);
        return;
    }
    const UltGame *g = ult_loader();
    static const char *names[256];
    s32 n = 0;
    for (u32 k = 0; k < ult_game_nkinds(g) && n < 256; k++) {
        const char *name = ult_game_kind_name(g, k);
        if (!name) continue;
        if (s_list) {   // --roster-list: only those (whole names)
            const char *p = strstr(s_list, name);
            size_t ln = strlen(name);
            bool in = false;
            for (; p && !in; p = strstr(p + 1, name)) in = (p == s_list || p[-1] == ',') && (p[ln] == ',' || !p[ln]);
            if (!in) continue;
        }
        char path[160];
        snprintf(path, sizeof path, "fighter/%s/model/body/c00/model.numdlb", name);
        const char *req[1] = { path };
        if (ult_fs_fetch(g->fs, req, 1)) names[n++] = name;
    }
    s32 per = s_per > 0 ? s_per : 8, cols = per <= 8 ? 4 : per <= 18 ? 6 : per <= 32 ? 8 : 10;
    for (s32 i = skip; i < n; i += per) {
        char file[96];
        if (s_tag) snprintf(file, sizeof file, "roster_%s_%02d.png", s_tag, (int)((i - skip) / per));
        else snprintf(file, sizeof file, "roster_%02d.png", (int)(i / per));
        for (s32 k = i; k < i + per && k < n; k++) printf("%s %d: %s\n", file, (int)(k - i), names[k]);
        grid(m, names + i, n - i < per ? n - i : per, cols, motion, t, 0.0F, file);
    }
}

static void costumes(Models *m, const char *const *names, s32 n, const char *file)
{
    u32 w, h;
    if (!frame(&w, &h)) return;
    s32 cols = ULT_COSTUMES, rows = n;
    s32 cw = (s32)w / cols, ch = (s32)h / rows;
    for (s32 i = 0; i < n; i++)
        for (s32 c = 0; c < cols; c++) {
            s32 x = c * cw, y = (s32)h - (i + 1) * ch;
            if (!models_draw_ult_fighter_rect(m, names[i], c, "wait", 0.0F, 0.4F, 1.0F, x + 4, y + 4, cw - 8, ch - 8))
                printf("costumes: %s c%02d did not draw\n", names[i], (int)c);
        }
    mesh_viewport_reset(w, h);
    save(file, w, h);
}

// Camera framing of a stage's camera rectangle, widened to the window's aspect.
static void stage_frame(const Stage *st, u32 w, u32 h, Vec2 *cc, Vec2 *ch)
{
    StageRect r = st->camera;
    if (r.right <= r.left || r.top <= r.bottom) r = st->bounds, r.top += (r.right - r.left) * 0.4F;
    f32 hx = (r.right - r.left) * 0.5F, hy = (r.top - r.bottom) * 0.5F;
    if (hx < hy * (f32)w / (f32)h) hx = hy * (f32)w / (f32)h;
    else hy = hx * (f32)h / (f32)w;
    *cc = (Vec2){ (r.left + r.right) * 0.5F, (r.top + r.bottom) * 0.5F };
    *ch = (Vec2){ hx, hy };
}

static void stage_shot(Models *m, const MatchAssets *a)
{
    u32 w, h;
    if (!frame(&w, &h)) return;
    Vec2 cc, ch;
    stage_frame(&a->stage, w, h, &cc, &ch);
    static Sim none;
    if (!models_draw_world_ult(m, &none.world, NULL, 1.0F, "fd", NULL, cc, ch, 1.0F, w, h)) printf("stage fd did not draw\n");
    save("stage_fd.png", w, h);
}

// --- the scenario (tests/ultimate/*.txt: "fighters", "stage", "dummy", input lines) ----------------------

#define MAX_EV 1024
typedef struct { long tick; int port; u16 buttons; s8 sx, sy, cx, cy; } Ev;
static Ev s_ev[MAX_EV];
static int s_nev;
static char s_fighter[4][32];
static bool s_dummy[4];

static s8 axis(f32 v)
{
    f32 r = v * 120.0F;
    long k = (long)(r >= 0.0F ? r + 0.5F : r - 0.5F);
    return (s8)(k > 127 ? 127 : k < -128 ? -128 : k);
}

static bool load_scenario(const char *path)
{
    s_nev = 0;
    memset(s_fighter, 0, sizeof s_fighter);
    memset(s_dummy, 0, sizeof s_dummy);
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
        } else if (n >= 5 && tok[0][0] >= '0' && tok[0][0] <= '9' && s_nev < MAX_EV) {
            Ev *e = &s_ev[s_nev++];
            e->tick = atol(tok[0]);
            e->port = atoi(tok[1]);
            e->buttons = 0;
            for (const char *b = tok[2]; strcmp(tok[2], "-") && *b; b++) switch (*b) {
                case 'A': e->buttons |= SM_PAD_A; break; case 'B': e->buttons |= SM_PAD_B; break;
                case 'X': e->buttons |= SM_PAD_X; break; case 'Y': e->buttons |= SM_PAD_Y; break;
                case 'Z': e->buttons |= SM_PAD_Z; break; case 'R': e->buttons |= SM_PAD_R; break;
                case 'L': e->buttons |= SM_PAD_L; break;
                }
            e->sx = axis((f32)atof(tok[3])), e->sy = axis((f32)atof(tok[4]));
            e->cx = n >= 7 ? axis((f32)atof(tok[5])) : 0, e->cy = n >= 7 ? axis((f32)atof(tok[6])) : 0;
        }
    }
    fclose(f);
    return true;
}

static void shot_world(Models *m, const Sim *sim, const Sim *prev, long tick, const char *prefix)
{
    const World *w = &sim->world;
    const Stage *st = world_stage(w);
    u32 fw, fh;
    DebugLayers l = debug_layers_default();
    l.bones = true;
    char file[96];
    // the whole stage with the debug shapes
    if (!frame(&fw, &fh)) return;
    Vec2 cc, ch;
    stage_frame(st, fw, fh, &cc, &ch);
    ch.x *= 0.55F, ch.y *= 0.55F;
    cc.y = ch.y * 0.6F;
    models_draw_world_ult(m, w, &prev->world, 1.0F, "fd", NULL, cc, ch, 1.0F, fw, fh);
    ddraw_begin();
    debug_draw_world(w, NULL, 1.0F, 1.0F, &l);
    ddraw_flush(cc, ch);
    snprintf(file, sizeof file, "%s_t%03ld.png", prefix, tick);
    save(file, fw, fh);
    // close-ups on the fighters: models only, then with the debug shapes
    f32 x0 = 1e9F, x1 = -1e9F, y0 = 1e9F, y1 = -1e9F;
    for (s32 i = 0; i < w->nentities; i++) {
        if (w->entities[i].kind != SM_KIND_FIGHTER) continue;
        Vec3 p = w->entities[i].posture.pos;
        if (p.x < x0) x0 = p.x;
        if (p.x > x1) x1 = p.x;
        if (p.y < y0) y0 = p.y;
        if (p.y > y1) y1 = p.y;
    }
    for (int pass = 0; pass < 2; pass++) {
        if (!frame(&fw, &fh)) return;
        Vec2 zc = { (x0 + x1) * 0.5F, (y0 + y1) * 0.5F + 9.0F }, zh = { 0, 13.0F + (y1 - y0) * 0.5F };
        zh.x = zh.y * (f32)fw / (f32)fh;
        if ((x1 - x0) * 0.5F + 12.0F > zh.x) zh.x = (x1 - x0) * 0.5F + 12.0F, zh.y = zh.x * (f32)fh / (f32)fw;
        models_draw_world_ult(m, w, &prev->world, 1.0F, "fd", NULL, zc, zh, 1.0F, fw, fh);
        if (pass) {
            ddraw_begin();
            debug_draw_world(w, NULL, 1.0F, 1.0F, &l);
            ddraw_flush(zc, zh);
        }
        snprintf(file, sizeof file, "%s_t%03ld_close%s.png", prefix, tick, pass ? "_debug" : "");
        save(file, fw, fh);
    }
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER) continue;
        const UltExt *x = ult_cext(e);
        const char *sn = ult_status_name(x->status);
        printf("  t%ld port %d %s: status 0x%x %s frame %.1f stop %d/%d pos (%.2f, %.2f) facing %d percent %.1f hurtboxes %u\n", tick,
               (int)e->fighter.port, ult_char(w, e)->base.name, (unsigned)x->status, sn ? sn : "?", (double)x->frame, (int)x->stop_hit,
               (int)x->stop_damage, (double)e->posture.pos.x, (double)e->posture.pos.y, (int)e->posture.facing,
               (double)e->fighter.percent, e->hit.body.nhurt);
    }
}

// mirror: the fighters swap sides and every stick x is negated (the same match facing the other way).
static bool match_shots(Models *m, const char *scenario, const long *shots, int nshots, const f32 spawn[2], bool mirror,
                        const char *prefix)
{
    if (!load_scenario(scenario)) {
        printf("match: cannot read %s\n", scenario);
        return false;
    }
    char err[256];
    MatchAssets *assets = calloc(1, sizeof *assets);
    match_assets_init(assets);
    if (ult_match_begin(assets, err, sizeof err)) {
        printf("match: %s\n", err);
        return false;
    }
    CharId chr[4];
    int nf = 0;
    for (int p = 0; p < 4 && s_fighter[p][0]; p++, nf++) {
        s32 id = ult_match_add_char(assets, s_fighter[p]);
        if (id < 0) {
            printf("match: %s failed to load\n", s_fighter[p]);
            return false;
        }
        chr[p] = (CharId)id;
    }
    if (ult_match_set_stage(assets, "fd", err, sizeof err)) {
        printf("match: %s\n", err);
        return false;
    }
    ult_match_end(assets);
    stage_shot(m, assets);
    static Sim sim, prev;   // whole Sims: posing the previous tick finds its assets through the Sim
    sim_init(&sim, assets, 1, nf);
    World *w = &sim.world;
    f32 floor_y = 0.000259508F + 0.01F;   // Final Destination's floor and the fighters' offset (claim ult.stage.fd-floor)
    for (int p = 0; p < nf; p++) {
        f32 x = spawn[p & 1] * (p < 2 ? 1.0F : 0.5F) * (mirror ? -1.0F : 1.0F);
        Entity *e = ult_spawn_fighter(w, chr[p], p, v3(x, floor_y, 0.0F), x > 0.0F ? -1 : 1);
        if (!e) {
            printf("match: spawn failed\n");
            return false;
        }
        ult_ext(e)->input_enabled = !s_dummy[p];
        ult_ext(e)->cpu = p != 0;
    }
    ult_set_items_on(w, false);
    ult_match_rules_start(w);
    long last = 0;
    for (int k = 0; k < nshots; k++)
        if (shots[k] > last) last = shots[k];
    SmPad held[4];
    memset(held, 0, sizeof held);
    int next = 0, shot = 0;
    for (long t = 0; t <= last; t++) {
        while (next < s_nev && s_ev[next].tick <= t) {
            const Ev *e = &s_ev[next++];
            if (e->port < 0 || e->port >= 4 || s_dummy[e->port]) continue;
            held[e->port] = (SmPad){ (s8)(mirror ? -e->sx : e->sx), e->sy, (s8)(mirror ? -e->cx : e->cx), e->cy, 0, 0, e->buttons };
        }
        prev = sim;
        sim_step_pads(&sim, held, nf);
        for (int k = 0; k < nshots; k++)
            if (shots[k] == t) shot_world(m, &sim, &prev, t, prefix), shot++;
    }
    return shot == nshots;
}

static void art_shot(void)
{
    static UiDrawList dl;
    dl.count = 0;
    static const char *const names[] = { "mario", "fox", "pikachu", "link", "kirby", "samus", "inkling", "cloud",
                                         "pickel", "tantan", "demon", "jack" };
    for (s32 i = 0; i < 12; i++) {
        s32 k = ult_kind_from_name(names[i]);
        if (k < 0) continue;
        f32 x = 6.0F + (f32)i * 25.5F;
        s32 c = i % 8;
        uidl_image(&dl, x, 4.0F, 24.0F, 26.0F, UI_IMG_ULT_RENDER((u32)k, (u32)c), 0xFFFFFFFFu, 0);
        uidl_image(&dl, x, 32.0F, 24.0F, 24.0F, UI_IMG_ULT_PORTRAIT((u32)k, (u32)c), 0xFFFFFFFFu, 0);
        uidl_image(&dl, x + 2.0F, 58.0F, 20.0F, 20.0F, UI_IMG_ULT_ICON((u32)k, (u32)c), 0xFFFFFFFFu, 0);
        for (s32 s = 0; s < 8; s++)
            uidl_image(&dl, x + (f32)(s % 4) * 6.0F, 82.0F + (f32)(s / 4) * 7.0F, 6.0F, 6.0F, UI_IMG_ULT_STOCK((u32)k, (u32)s),
                       0xFFFFFFFFu, 0);
    }
    // one fighter's eight costumes as renders
    s32 mk = ult_kind_from_name("mario");
    for (s32 c = 0; c < 8 && mk >= 0; c++)
        uidl_image(&dl, 6.0F + (f32)c * 38.0F, 100.0F, 36.0F, 40.0F, UI_IMG_ULT_RENDER((u32)mk, (u32)c), 0xFFFFFFFFu, 0);
    s32 ik = ult_kind_from_name("inkling");
    for (s32 c = 0; c < 8 && ik >= 0; c++)
        uidl_image(&dl, 6.0F + (f32)c * 38.0F, 142.0F, 36.0F, 36.0F, UI_IMG_ULT_PORTRAIT((u32)ik, (u32)c), 0xFFFFFFFFu, 0);
    u32 w, h;
    if (!frame(&w, &h)) return;
    ui_render_draw(&dl, w, h);
    save("art.png", w, h);
}

int main(int argc, char **argv)
{
    const char *arc = getenv("ULT_ARC"), *cache = NULL, *labels = NULL;
    const char *scenario = "tests/ultimate/hits_jab.txt", *shots_arg = "240,318,381,390,400", *roster_arg = NULL;
    s32 roster_skip = 0;
    const char *roster_only = NULL, *theme_dir = NULL;
    f32 spawn[2] = { 36.0F, -36.0F };
    for (int i = 1; i < argc; i++) {
        if (sm_cache_arg(argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--arc") && i + 1 < argc) arc = argv[++i];
        else if (!strcmp(argv[i], "--cache") && i + 1 < argc) cache = argv[++i];
        else if (!strcmp(argv[i], "--labels") && i + 1 < argc) labels = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) s_out = argv[++i];
        else if (!strcmp(argv[i], "--scenario") && i + 1 < argc) scenario = argv[++i];
        else if (!strcmp(argv[i], "--shots") && i + 1 < argc) shots_arg = argv[++i];
        else if (!strcmp(argv[i], "--spawn") && i + 1 < argc) sscanf(argv[++i], "%f,%f", &spawn[0], &spawn[1]);
        else if (!strcmp(argv[i], "--roster") && i + 1 < argc) roster_arg = argv[++i];
        else if (!strcmp(argv[i], "--roster-skip") && i + 1 < argc) roster_skip = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--roster-fighter") && i + 1 < argc) roster_only = argv[++i];
        else if (!strcmp(argv[i], "--roster-per") && i + 1 < argc) s_per = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--roster-list") && i + 1 < argc) s_list = argv[++i];
        else if (!strcmp(argv[i], "--costume") && i + 1 < argc) s_costume = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--theme") && i + 1 < argc) theme_dir = argv[++i];
        else if (!strcmp(argv[i], "--tag") && i + 1 < argc) s_tag = argv[++i];
        else s_out = NULL, i = argc;
    }
    if (!s_out) {
        fprintf(stderr, "usage: ultshot [--arc data.arc] [--cache DIR] [--labels DIR] --out DIR [--scenario FILE] [--shots T,..] "
                        "[--spawn X0,X1] [--roster MOTION[@FRAME]] " SM_CACHE_USAGE "\n");
        return 2;
    }
    if (!cache) cache = sm_cache_default_dir(0, "ultimate/arc");
    if (!labels) labels = sm_cache_default_dir(1, "ultimate/labels");
    long shots[32];
    int nshots = 0;
    for (const char *p = shots_arg; *p && nshots < 32;) {
        shots[nshots++] = strtol(p, (char **)&p, 10);
        if (*p == ',') p++;
        else break;
    }
    char err[256];
    if (ult_open(arc, cache, labels, err, sizeof err)) {
        fprintf(stderr, "ultshot: %s\n", err);
        return 1;
    }
    rm_mkdirs(s_out);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    gfx_pre_window_setup();
    SDL_Window *win = SDL_CreateWindow("ultshot", roster_arg ? 1920 : 1280, roster_arg ? 1080 : 720, gfx_window_flags());
    if (!win) {
        fprintf(stderr, "window: %s\n", SDL_GetError());
        return 1;
    }
    s_gfx = gfx_device_create(win, false);
    if (!s_gfx || !ddraw_init() || !ui_render_init()) return 1;
    Models *m = models_create(false);
    if (!m) return 1;
    models_install_ui_hooks(m);
    static Theme theme;
    if (theme_dir) {   // a theme folder's costume rules
        if (theme_load(&theme, theme_dir, err, sizeof err)) {
            fprintf(stderr, "ultshot: %s: %s\n", theme_dir, err);
            return 1;
        }
        printf("theme %s: %d costume rules\n", theme.def.name, (int)theme.def.ncostume);
        models_set_costume_theme(m, theme.def.costume, theme.def.ncostume);
    }
    for (int i = 0; i < 3; i++) SDL_PumpEvents();
    if (roster_arg) {
        roster(m, roster_arg, roster_skip, roster_only);
        models_destroy(m);
        gfx_device_destroy(s_gfx);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 0;
    }

    // the tier-1 cast (DESIGN §1.1) and a few more
    static const char *const cast[] = { "pickel", "sonic", "snake", "gamewatch", "robot", "tantan", "demon", "diddy",
                                        "eflame", "elight", "luigi", "peach", "daisy", "yoshi", "fox", "jack",
                                        "mario", "pikachu", "kirby", "koopa", "link", "samus", "inkling", "cloud" };
    static const char *const big[] = { "mario", "fox", "pikachu", "inkling" };
    grid(m, big, 4, 4, "wait", 0.0F, 0.0F, "fighters_big.png");
    grid(m, big, 4, 4, "wait", 0.0F, 3.14159265F, "fighters_big_back.png");
    grid(m, big, 4, 4, "(bind)", 0.0F, 0.0F, "fighters_bind.png");
    grid(m, cast, 12, 6, "wait", 0.0F, 0.0F, "fighters_rest.png");
    grid(m, cast + 12, 12, 6, "wait", 0.0F, 0.0F, "fighters_rest2.png");
    grid(m, cast, 24, 8, "wait", 0.0F, 1.5707963F, "fighters_side.png");
    grid(m, cast, 24, 8, "attack_s4_s", 14.0F, 0.0F, "fighters_pose.png");
    static const char *const cos[] = { "mario", "fox", "inkling", "pikachu" };
    costumes(m, cos, 4, "costumes.png");
    bool ok = match_shots(m, scenario, shots, nshots, spawn, false, "match");
    // the same match mirrored: Mario (a stance-mirroring fighter) faces right, Fox (a turning one) left
    ok &= match_shots(m, scenario, shots, nshots, spawn, true, "match_swap");
    art_shot();
    models_destroy(m);
    gfx_device_destroy(s_gfx);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return ok ? 0 : 1;
}
