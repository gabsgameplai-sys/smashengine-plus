// assetshot — the asset catalogue headless (asset.h): list it, render assets or their cached thumbnails to PNGs, and the
// lookup-and-draw test. Hidden window, offscreen frames, nothing audible.
//
//   assetshot [--iso MELEE] --list [--group PREFIX]
//   assetshot [--iso MELEE] --out DIR [--ids ID,ID | --group PREFIX] [--size PX] [--wire] [--bounds] [--clip N --frame F]
//   assetshot [--iso MELEE] --thumbs [--group PREFIX] [--out DIR]   render (and cache) every thumbnail; DIR: a contact sheet
//   assetshot [--iso MELEE] --test     look one Melee backdrop layer up by id and draw it (melee:GrNLa.dat#map/4: Final
//                                      Destination's background layer 0), check it covers the frame; exit 77 without the disc
//   assetshot [--iso MELEE] --test-effects [--out DIR]
//                                      replay known effects by id (a hit spark's particles, Fox's blaster shot, a stage's
//                                      particles): something plays, and a frame drawn twice (another between) is the same
//                                      picture; exit 77 without the disc
//   assetshot [--iso MELEE] --measure [--group PREFIX]
//                                      every effect replayed at its fully formed frame: its length and what is alive
//                                      then, one line each (what plays and what spawns nothing)
// An effect's shot is its replay (AssetProvider.effect_replay) at --frame F, or at its fully formed frame without one.
//   --game sm4sh [--wua DIR]           Smash 4's catalogue (its --test: Final Destination's main platform by id)
//   --game brawl (any of the above)    Brawl's catalogue instead (--iso: its extracted game folder, else BRAWL_ISO); its --test
//                                      draws Final Destination's stage (brawl:stage/melee/STGFINAL.PAC#1.1/2.2/StgFinal00stage)
//   --game ultimate [--arc data.arc]   the same for Ultimate (its --test: ultimate:stage/end/normal#model/ring_set, Final
//                                      Destination's ring; its --test-effects: ef_common's medium hit, Mario's fireball, Final
//                                      Destination's swirl; --measure counts the replay's drawn vertices); exit 77 without data.arc
// A shot is DIR/<id with ':' '#' '/' as '_'>.png.
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "asset.h"
#include "asset_brawl_fx.h"
#include "asset_melee_fx.h"
#include "asset_providers.h"
#include "assetthumb.h"
#include "ddraw.h"
#include "gfx.h"
#include "brawl_game.h"
#include "melee_game.h"
#include "sm4sh_game.h"
#include "mesh.h"
#include "rm_png.h"
#include "sm_cache.h"
#include "sm_imagepath.h"
#include "trophy.h"
#include "trophy_brawl.h"
#include "trophy_providers.h"
#include "ult_game.h"

static void file_of(const char *id, const char *dir, char *out, size_t n)
{
    char s[ASSET_ID_MAX];
    snprintf(s, sizeof s, "%s", id);
    for (char *c = s; *c; c++)
        if (*c == ':' || *c == '#' || *c == '/') *c = '_';
    snprintf(out, n, "%s/%s.png", dir, s);
}

// The effect replay's state now (particles, generators or instances, models), from the game's replay.
static void fx_live(s32 game, u32 *ptcl, u32 *gens, u32 *models)
{
    if (game == MGAME_BRAWL) brawl_fx_live(ptcl, gens, models);
    else if (game == MGAME_ULTIMATE) asset_ult_fx_last(ptcl, gens);   // (Ultimate: the drawn vertices and ops)
    else melee_fx_live(ptcl, gens, models);
}

static bool want(const AssetInfo *in, const char *ids, const char *group)
{
    if (ids) {
        char buf[4096], key[ASSET_ID_MAX + 2];
        snprintf(buf, sizeof buf, ",%s,", ids);
        snprintf(key, sizeof key, ",%s,", in->id);
        return strstr(buf, key) != NULL;
    }
    return !group || !strncmp(in->group, group, strlen(group));
}

int main(int argc, char **argv)
{
    const char *iso = NULL, *wua = SM_IMAGE_SM4SH(), *arc = SM_IMAGE_ULT(), *out = NULL, *ids = NULL, *group = NULL;
    s32 game = MGAME_MELEE;   // --game melee|brawl|sm4sh|ultimate
    bool list = false, thumbs = false, test = false, test_fx = false, frame_set = false, measure = false;
    u32 size = 512, flags = 0;
    s32 clip = -1;
    f32 frame = 0.0F;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
        else if (!strcmp(argv[i], "--wua") && i + 1 < argc) wua = argv[++i];
        else if (!strcmp(argv[i], "--arc") && i + 1 < argc) arc = argv[++i];
        else if (!strcmp(argv[i], "--game") && i + 1 < argc) {
            const char *g = argv[++i];
            game = !strcmp(g, "brawl") ? MGAME_BRAWL : !strcmp(g, "sm4sh") ? MGAME_SM4SH : !strcmp(g, "ultimate") ? MGAME_ULTIMATE : MGAME_MELEE;
        }
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "--ids") && i + 1 < argc) ids = argv[++i];
        else if (!strcmp(argv[i], "--group") && i + 1 < argc) group = argv[++i];
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) size = (u32)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--clip") && i + 1 < argc) clip = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--frame") && i + 1 < argc) frame = (f32)atof(argv[++i]), frame_set = true;
        else if (!strcmp(argv[i], "--wire")) flags |= ASSET_DRAW_WIRE;
        else if (!strcmp(argv[i], "--bounds")) flags |= ASSET_DRAW_BOUNDS;
        else if (!strcmp(argv[i], "--list")) list = true;
        else if (!strcmp(argv[i], "--thumbs")) thumbs = true;
        else if (!strcmp(argv[i], "--test")) test = true;
        else if (!strcmp(argv[i], "--test-effects")) test_fx = true;
        else if (!strcmp(argv[i], "--measure")) measure = true;
        else sm_cache_arg(argc, argv, &i);
    }
    char err[256];
    if (game == MGAME_BRAWL      ? brawl_open(iso ? iso : SM_IMAGE_BRAWL(), err, sizeof err) != 0
        : game == MGAME_SM4SH    ? sm4sh_open(wua, err, sizeof err) != 0
        : game == MGAME_ULTIMATE ? ult_open(arc, sm_cache_default_dir(0, "ultimate/arc"), sm_cache_default_dir(1, "ultimate/labels"), err, sizeof err) != 0
                                 : melee_open(iso ? iso : SM_IMAGE_MELEE(), err, sizeof err) != 0) {
        fprintf(stderr, "%s\n", err);
        return test || test_fx ? 77 : 1;
    }
    if (game == MGAME_BRAWL) {
        trophy_brawl_register();
        asset_brawl_register();
    } else if (game == MGAME_SM4SH) {
        asset_sm4sh_register();
    } else if (game == MGAME_ULTIMATE) {
        asset_ult_register();
    } else {
        trophy_melee_register();
        asset_melee_register();
    }
    asset_register_trophies();
    int n = asset_count(game);
    printf("%d %s assets\n", n, kManifestGameKeys[game]);
    if (list)
        for (int i = 0; i < n; i++) {
            AssetInfo in;
            if (asset_info(game, i, &in) && want(&in, NULL, group))
                printf("%-44s %-9s %-60s %s\n", in.id, asset_evidence_name(in.evidence), in.group, in.name);
        }
    if (!out && !thumbs && !test && !test_fx && !measure) return 0;
    if (out) rm_mkdirs(out);
    gfx_headless_hints();
    if (!SDL_Init(SDL_INIT_VIDEO)) return 1;
    gfx_pre_window_setup();
    SDL_Window *win = SDL_CreateWindow("assetshot", 256, 256, gfx_window_flags() | SDL_WINDOW_HIDDEN);
    if (!win) return 1;
    GfxDevice *gfx = gfx_device_create(win, false);
    if (!gfx || !gfx_set_offscreen(gfx, size, size) || !mesh_init() || !ddraw_init()) {
        fprintf(stderr, "no gfx\n");
        return 1;
    }
    int fails = 0, shots = 0;
    if (test) {
        // the lookup-and-draw API as a stage builder would use it: resolve the id once, draw it at a transform
        // Melee: Final Destination's background layer 0; Brawl: its stage; Smash 4: its main platform (the red half); Ultimate: its ring
        const char *id = game == MGAME_BRAWL   ? "brawl:stage/melee/STGFINAL.PAC#1.1/2.2/StgFinal00stage"
                         : game == MGAME_SM4SH ? "sm4sh:stage/melee/End_f#model/stc_End_f_base_set"
                         : game == MGAME_ULTIMATE ? "ultimate:stage/end/normal#model/ring_set"
                                               : "melee:GrNLa.dat#map/4";
        const char *bad = game == MGAME_BRAWL   ? "brawl:stage/melee/STGFINAL.PAC#1.1/2.99/StgFinal00stage"
                          : game == MGAME_SM4SH ? "sm4sh:stage/melee/End_f#model/no_such_set"
                          : game == MGAME_ULTIMATE ? "ultimate:stage/end/normal#model/no_such_set"
                                                : "melee:GrNLa.dat#map/99";
        const char *role = game == MGAME_MELEE ? "sky" : "geometry";
        AssetRef r;
        AssetInfo in;
        bool found = asset_lookup(id, &r) && asset_ref_info(r, &in);
        printf("lookup %s: %s (%s, %s)\n", id, found ? "found" : "MISSING", found ? in.name : "-", found ? in.group : "-");
        if (!found || strcmp(in.role, role) || !strstr(in.group, "Final Destination")) fails++;
        if (asset_lookup(bad, NULL) || asset_lookup("nope", NULL)) {
            printf("FAIL: an unknown id resolved\n");
            fails++;
        }
        u32 w, h;
        if (found && gfx_frame_begin(gfx, &w, &h) == GFX_FRAME_OK) {
            gfx_clear(0.0F, 0.0F, 0.0F);
            mesh_viewport_reset(w, h);
            const AssetProvider *p = asset_provider_at(r.slot);
            if (p->load) p->load(p->ctx, r.index);   // (loaded: its bounds frame the camera)
            asset_ref_info(r, &in);
            AssetDraw d;
            f32 view[16], proj[16];
            asset_frame(&in, 0.0F, 0.1F, 0.8F, (f32)w / (f32)h, view, proj);
            asset_draw_init(&d, view, proj);
            gfx_clear(0.0F, 0.0F, 0.0F);
            bool drew = asset_draw_id(id, &d);
            u8 *px = malloc((size_t)w * h * 4);
            size_t lit = 0;
            if (drew && gfx_read_pixels(gfx, w, h, px)) {
                for (size_t k = 0; k < (size_t)w * h; k++) lit += px[k * 4] + px[k * 4 + 1] + px[k * 4 + 2] > 24;
                if (out) {
                    char path[1024];
                    file_of(id, out, path, sizeof path);
                    for (size_t k = 0; k < (size_t)w * h; k++) px[k * 4 + 3] = 255;
                    rm_write_png(path, px, w, h);
                }
            }
            free(px);
            f32 cover = (f32)lit / (f32)((size_t)w * h);
            printf("drawn by id: %s, %.1f%% of the frame lit\n", drew ? "yes" : "NO", (double)cover * 100.0);
            if (!drew || cover < 0.05F) fails++;
            gfx_frame_submit(gfx);
            mesh_frame_end();
        } else if (found) fails++;
        printf("assetshot --test: %s\n", fails ? "FAILED" : "ok");
        return fails ? 1 : 0;
    }
    if (measure) {
        int played = 0, none = 0, total = 0;
        for (int i = 0; i < n; i++) {
            AssetInfo in;
            int slot, index;
            if (!asset_info(game, i, &in) || in.kind != ASSET_KIND_EFFECT || !want(&in, ids, group) || !asset_locate(game, i, &slot, &index))
                continue;
            const AssetProvider *p = asset_provider_at(slot);
            total++;
            u32 ptcl = 0, gens = 0, models = 0;
            AssetClip cl;
            memset(&cl, 0, sizeof cl);
            bool ok = p->load(p->ctx, index);
            if (ok && p->effect_replay) {
                u32 w, h;
                if (gfx_frame_begin(gfx, &w, &h) == GFX_FRAME_OK) {
                    mesh_viewport_reset(w, h);
                    asset_ref_info((AssetRef){ (s16)slot, index }, &in);
                    AssetDraw d;
                    f32 view[16], proj[16];
                    asset_frame(&in, 0.55F, 0.35F, 1.05F, 1.0F, view, proj);
                    asset_draw_init(&d, view, proj);
                    p->effect_replay(p->ctx, index, -1.0F, &d);
                    fx_live(game, &ptcl, &gens, &models);
                    gfx_frame_submit(gfx);
                    mesh_frame_end();
                }
                if (p->clip) p->clip(p->ctx, index, 0, &cl);
            }
            bool any = ptcl || models;
            played += any, none += !any;
            if (game == MGAME_ULTIMATE) {
                u32 fr = 0, pk = 0;
                bool endless = false;
                asset_ult_fx_measured(in.id, &fr, &pk, &endless);
                printf("%-4s %-60s %4u frames%s peak %3u  %5u vertices %3u ops  %s\n", any ? "PLAY" : "NONE", in.id, fr, endless ? "+" : " ", pk, ptcl, gens, in.group);
            } else
                printf("%-4s %-40s %4.0f frames%s  %4u particles %3u %s %2u models  %s\n", any ? "PLAY" : "NONE", in.id, (double)cl.frames,
                       strstr(cl.name, "endless") ? "+" : " ", ptcl, gens, game == MGAME_BRAWL ? "instances " : "generators", models, in.group);
            if (p->unload) p->unload(p->ctx, index);
        }
        printf("%d effects: %d play, %d show nothing at their peak\n", total, played, none);
        return 0;
    }
    if (test_fx) {
        // effects replayed by id, as the browser plays them: (id, frame, what must be alive at that frame)
        typedef struct { const char *id, *what; f32 frame; bool model; } FxCase;
        static const FxCase km[] = {
            { "melee:EfCoData.dat#ptcl/12", "the electric hit spark's particles (effect 0x3E9: generator 0xC)", -1.0F, false },
            { "melee:EfFxData.dat#effect/BBD", "Fox's blaster shot (effect 0x48E, it_802ADF10)", -1.0F, true },
            { "melee:GrIz.dat#ptcl/4", "a Fountain of Dreams particle generator (0x7534, grIzumi_801CBE64)", -1.0F, false },
        };
        static const FxCase kb[] = {
            { "brawl:effect/ef_common.pac#efls/1", "a normal hit's spark (ef_common 1 HitNormalA: its particles and star model)", -1.0F, false },
            { "brawl:effect/fighter/ef_fox.pac#efls/11", "Fox's blaster shot (ef_fox 11 PtcFoxBlasterShot, graphic 0x7000B)", -1.0F, false },
            { "brawl:effect/stage/rantou/ef_StgFinal.pac#efls/2", "a Final Destination stage effect (ef_StgFinal 2 PtcStgFinalStar)", -1.0F, false },
        };
        static const FxCase ku[] = {
            { "ultimate:effect/system/common#handle/SYS_HIT_NORMAL", "ef_common's medium hit set (a normal hit's spark, ult_vfx.c attr_effect)", -1.0F, false },
            { "ultimate:effect/fighter/mario#handle/MARIO_FB_BULLET_R", "Mario's fireball (the mario_fireball article's effect script)", -1.0F, false },
            { "ultimate:effect/stage/end#handle/STG_END_RINGAURA1", "Final Destination's swirl (its effect locators, type 1)", -1.0F, false },
        };
        const FxCase *k = game == MGAME_ULTIMATE ? ku : game == MGAME_BRAWL ? kb : km;
        const u32 nk = game == MGAME_ULTIMATE ? (u32)(sizeof ku / sizeof ku[0]) : game == MGAME_BRAWL ? (u32)(sizeof kb / sizeof kb[0]) : (u32)(sizeof km / sizeof km[0]);
        if (game != MGAME_MELEE && game != MGAME_ULTIMATE && game != MGAME_BRAWL) {
            printf("assetshot --test-effects: no replay for this game yet\n");
            return 77;
        }
        for (u32 t = 0; t < nk; t++) {
            AssetRef r;
            AssetInfo in;
            if (!asset_lookup(k[t].id, &r) || !asset_ref_info(r, &in) || in.kind != ASSET_KIND_EFFECT) {
                printf("FAIL: %s: not catalogued as an effect\n", k[t].id);
                fails++;
                continue;
            }
            const AssetProvider *p = asset_provider_at(r.slot);
            if (!p->effect_replay || !p->load(p->ctx, r.index)) {
                printf("FAIL: %s: no replay\n", k[t].id);
                fails++;
                continue;
            }
            asset_ref_info(r, &in);
            u8 *shot[2] = { NULL, NULL };
            u32 w = 0, h = 0, ptcl = 0, gens = 0, models = 0;
            size_t lit = 0;
            for (int pass = 0; pass < 3; pass++) {   // the frame, a later one, the frame again (a replay from the spawn)
                if (gfx_frame_begin(gfx, &w, &h) != GFX_FRAME_OK) break;
                gfx_clear(0.0F, 0.0F, 0.0F);
                mesh_viewport_reset(w, h);
                AssetDraw d;
                f32 view[16], proj[16];
                asset_frame(&in, 0.55F, 0.35F, 1.05F, (f32)w / (f32)h, view, proj);
                asset_draw_init(&d, view, proj);
                d.clip = 0, d.frame = pass == 1 ? 0.0F : k[t].frame;   // (the frame, its spawn, the frame again: stepped up from the spawn)
                p->effect_replay(p->ctx, r.index, d.frame, &d);
                if (pass == 0) fx_live(game, &ptcl, &gens, &models);
                if (pass != 1) {
                    u8 *px = malloc((size_t)w * h * 4);
                    if (gfx_read_pixels(gfx, w, h, px)) shot[pass / 2] = px;
                    else free(px);
                }
                gfx_frame_submit(gfx);
                mesh_frame_end();
            }
            bool same = shot[0] && shot[1] && !memcmp(shot[0], shot[1], (size_t)w * h * 4);
            for (size_t q = 0; shot[0] && q < (size_t)w * h; q++) lit += shot[0][q * 4] + shot[0][q * 4 + 1] + shot[0][q * 4 + 2] > 24;
            bool alive = k[t].model ? models > 0 : ptcl > 0;
            printf("%s %s: frame %.0f (-1: fully formed) of %s: %u particles, %u generators, %u models, %zu pixels lit; drawn again: %s\n",
                   alive && same && lit ? "ok" : "FAIL", k[t].id, (double)k[t].frame, k[t].what, ptcl, gens, models, lit,
                   same ? "the same" : "DIFFERENT");
            if (!alive || !same || !lit) fails++;
            if (out && shot[0]) {
                char path[1024];
                file_of(in.id, out, path, sizeof path);
                for (size_t q = 0; q < (size_t)w * h; q++) shot[0][q * 4 + 3] = 255;
                rm_write_png(path, shot[0], w, h);
            }
            free(shot[0]), free(shot[1]);
        }
        printf("assetshot --test-effects: %s\n", fails ? "FAILED" : "ok");
        return fails ? 1 : 0;
    }
    if (thumbs) {
        // every thumbnail rendered (or found in the cache); with --out a contact sheet of them, 16 a row
        int done = 0, cached = 0, nsel = 0;
        for (int i = 0; i < n; i++) {
            AssetInfo in;
            if (asset_info(game, i, &in) && want(&in, ids, group)) nsel++;
        }
        const u32 ts = ASSET_THUMB_SIZE, cols = 16, rows = (u32)(nsel + 15) / 16;
        u8 *sheet = out && nsel ? calloc((size_t)cols * ts * rows * ts * 4, 1) : NULL;
        int at = 0;
        for (int i = 0; i < n; i++) {
            AssetInfo in;
            int slot, index;
            if (!asset_info(game, i, &in) || !want(&in, ids, group) || !asset_locate(game, i, &slot, &index)) continue;
            AssetRef r = { (s16)slot, index };
            RmImage im;
            if (sheet) printf("tile %d %s | %s\n", at, in.id, in.name);   // (the sheet's key: tile k, left to right, 16 a row)
            if (asset_thumb_get(r, &im, false)) cached++;
            else if (!asset_thumb_get(r, &im, true)) {
                printf("FAIL thumbnail %s\n", in.id);
                fails++;
                at++;
                continue;
            }
            done++;
            if (sheet && im.w == ts && im.h == ts) {
                u32 cx = (u32)at % cols, cy = (u32)at / cols;
                for (u32 y = 0; y < ts; y++)
                    for (u32 x = 0; x < ts; x++) {
                        u8 *o = &sheet[(((size_t)cy * ts + y) * cols * ts + cx * ts + x) * 4];
                        const u8 *s = &im.rgba[((size_t)y * ts + x) * 4];
                        f32 a = s[3] / 255.0F;
                        for (int k = 0; k < 3; k++) o[k] = (u8)(s[k] * a + 40.0F * (1.0F - a));
                        o[3] = 255;
                    }
            }
            at++;
            rm_image_free(&im);
            const AssetProvider *p = asset_provider_at(slot);
            if (p->unload) p->unload(p->ctx, index);
            mesh_frame_end();
        }
        if (sheet) {
            char path[1024];
            snprintf(path, sizeof path, "%s/contact_%s.png", out, group ? group : "all");
            for (char *c = path + strlen(out) + 1; *c; c++)
                if (*c == '/' || *c == ' ') *c = '_';
            rm_write_png(path, sheet, cols * ts, rows * ts);
            free(sheet);
            printf("sheet %s\n", path);
        }
        printf("%d thumbnails (%d from the cache), %d failed\n", done, cached, fails);
        return 0;
    }
    for (int i = 0; i < n; i++) {
        AssetInfo in;
        int slot, index;
        if (!asset_info(game, i, &in) || !want(&in, ids, group) || !asset_locate(game, i, &slot, &index)) continue;
        AssetRef r = { (s16)slot, index };
        const AssetProvider *p = asset_provider_at(slot);
        if (!p->load(p->ctx, index)) {
            printf("FAIL load %s\n", in.id);
            fails++;
            continue;
        }
        asset_ref_info(r, &in);
        u32 w, h;
        if (gfx_frame_begin(gfx, &w, &h) != GFX_FRAME_OK) continue;
        gfx_clear(0.10F, 0.11F, 0.16F);
        mesh_viewport_reset(w, h);
        AssetDraw d;
        f32 view[16], proj[16];
        asset_frame(&in, 0.55F, 0.35F, 1.05F, (f32)w / (f32)h, view, proj);
        asset_draw_init(&d, view, proj);
        d.flags = flags, d.clip = clip, d.frame = frame;
        d.light = ASSET_LIGHT_STUDIO;
        if (in.kind == ASSET_KIND_EFFECT && p->effect_replay) p->effect_replay(p->ctx, index, frame_set ? frame : -1.0F, &d);
        else p->draw(p->ctx, index, &d);
        u8 *px = malloc((size_t)w * h * 4);
        char path[1024];
        file_of(in.id, out, path, sizeof path);
        if (gfx_read_pixels(gfx, w, h, px)) {
            for (size_t k = 0; k < (size_t)w * h; k++) px[k * 4 + 3] = 255;
            rm_write_png(path, px, w, h);
            shots++;
        }
        free(px);
        gfx_frame_submit(gfx);
        mesh_frame_end();
        if (p->unload) p->unload(p->ctx, index);
    }
    printf("%d shots, %d failed to load\n", shots, fails);
    return fails ? 1 : 0;
}
