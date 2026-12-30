// sm4shfxtool — Smash 4's effect banks from the command line (sm4sh_ptcl.h, sm4sh_efc.h). Research and tests.
//
//   sm4shfxtool IMG sets PATH                 the bank's emitter sets (PATH under data/, a .ptcl)
//   sm4shfxtool IMG set PATH NAME             one set's emitters: shape, mesh, blend, textures, timing
//   sm4shfxtool IMG tex PATH NAME EM SLOT OUT.png [SLICE]   one emitter texture, decoded
//   sm4shfxtool IMG play PATH NAME [FRAMES [SEED]]  step the set at the origin: particles and bounds per frame
//   sm4shfxtool IMG efc PATH                  an effect table (.efc): each effect id's emitter set and model
//   sm4shfxtool IMG features PATH             every emitter's renderer features, one JSON line each (the FX sweep's census,
//                                             tools/sm4/s4fxsweep.py; textures decoded here to see that they can be)
// IMG is the user's own game image; nothing here writes game data anywhere but the OUT the user names.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rm_png.h"
#include "sm4sh_efc.h"
#include "sm4sh_fs.h"
#include "sm4sh_game.h"
#include "sm4sh_ptcl.h"

static u8 *read_file(const char *path, u32 *n)
{
    u8 *b = sm4sh_fs_read(sm4sh_loader_fs(), path, n);
    if (!b) fprintf(stderr, "sm4shfxtool: no %s\n", path);
    return b;
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "usage: sm4shfxtool IMG sets PATH | set PATH NAME | tex PATH NAME EM SLOT OUT.png | play PATH NAME [FRAMES [SEED]] | efc PATH\n");
        return 2;
    }
    char err[256];
    if (sm4sh_open(argv[1], err, sizeof err)) {
        fprintf(stderr, "sm4shfxtool: %s\n", err);
        return 3;
    }
    const char *cmd = argv[2];
    u32 n = 0;
    u8 *bytes = read_file(argv[3], &n);
    if (!bytes) return 1;
    if (!strcmp(cmd, "cat") && argc >= 5) {   // research: one file of the image copied to OUT, for tools that read the raw records
        FILE *f = fopen(argv[4], "wb");
        if (!f || fwrite(bytes, 1, n, f) != n) return 1;
        fclose(f);
        free(bytes);
        return 0;
    }
    if (!strcmp(cmd, "efc")) {
        Sm4shEfc efc;
        if (!sm4sh_efc_parse(bytes, n, &efc)) {
            fprintf(stderr, "sm4shfxtool: not an effect table\n");
            return 1;
        }
        printf("%u effects, %u models, bank id %04X\n", efc.count, efc.nmodels, efc.bank);
        for (u32 i = 0; i < efc.count; i++) {
            Sm4shEfcEntry e = sm4sh_efc_entry(&efc, i);
            printf("%3u  flags %04X  set %3d  model %s\n", i, e.flags, e.set, e.model ? e.model : "-");
        }
        free(bytes);
        return 0;
    }
    S4Eft *b = s4eft_open(bytes, n);
    if (!b) {
        fprintf(stderr, "sm4shfxtool: %s is not an effect bank this reads\n", argv[3]);
        return 1;
    }
    if (!strcmp(cmd, "features")) {
        for (u32 i = 0; i < s4eft_nsets(b); i++)
            for (u32 k = 0; k < s4eft_set_nemitters(b, i); k++) {
                S4EftEmitterInfo e;
                if (!s4eft_emitter_info(b, i, k, &e)) continue;
                printf("{\"set\":\"%s\",\"em\":%u,\"name\":\"%s\",\"type\":%u,\"emit_fn\":%u,\"mesh\":%u,\"prim_ok\":%d,\"vtx\":%u,\"blend\":%u,"
                       "\"rot\":%u,\"follow\":%u,\"color_mode\":%u,\"alpha_mode\":%u,\"behavior\":%u,\"ztest\":%u,\"side\":%u,\"color_src\":[%u,%u],"
                       "\"alpha_src\":[%u,%u],\"child\":%u,\"field\":%u,\"fluct\":%u,\"stripe\":%u,\"life\":%d,\"rec\":%u,\"light\":%d,\"key\":\"",
                       s4eft_set_name(b, i), k, e.name, e.type, e.emit_fn, e.mesh, e.prim_ok, e.vtx_mode, e.blend, e.rot_mode, e.follow, e.color_mode,
                       e.alpha_mode, e.behavior, e.ztest, e.side, e.color_src[0], e.color_src[1], e.alpha_src[0], e.alpha_src[1], e.child, e.field, e.fluct,
                       e.stripe, e.life, e.rec_off, e.light);
                for (u32 j = 0; j < sizeof e.frag_key; j++) printf("%02x", e.frag_key[j]);
                printf("\",\"frag_mode\":%u,\"soft\":%u,\"fresnel\":%u,\"near\":%u,\"far\":%u,\"soft_dist\":%g,\"soft_off\":%g,\"soft_vol\":%g,"
                       "\"fresnel_mm\":[%g,%g],\"sparam\":[%g,%g],\"panim\":[%u,%g,%g,%g,%g,%g],\"tex\":[", e.frag_mode, e.soft_edge, e.fresnel, e.near_alpha,
                       e.far_alpha, e.soft_dist, e.soft_alpha_offset, e.soft_volume, e.fresnel_mm[0], e.fresnel_mm[1], e.shader_param[0], e.shader_param[1], e.param_anim_on, e.param_anim[0], e.param_anim[1], e.param_anim[2], e.param_anim[3], e.param_anim[4]);
                for (u32 t = 0; t < 3; t++) {
                    u16 w = 0, h = 0;
                    u8 *px = e.tex_format[t] ? s4eft_tex_rgba(b, i, k, t, 0, &w, &h, NULL) : NULL;
                    printf("%s{\"fmt\":%u,\"decoded\":%d,\"anim\":%u,\"cells\":%u,\"period\":%d,\"used\":%d,\"slices\":%u,\"uv_anim\":%d,\"sel\":\"%08X\",\"wrap\":%u,"
                           "\"uv\":[%g,%g],\"scale\":[%g,%g],\"scroll\":[%g,%g],\"scroll_inc\":[%g,%g],\"scroll_rnd\":[%g,%g]}", t ? "," : "",
                           e.tex_format[t], px != NULL, e.tex_anim_mode[t], e.tex_ptn_num[t], e.tex_ptn_period[t], e.tex_ptn_used[t], e.tex_depth[t],
                           e.tex_uv_anim[t], e.tex_compsel[t], e.tex_wrap[t], (double)e.tex_uv_scale[t][0], (double)e.tex_uv_scale[t][1],
                           (double)e.tex_uv_init_scale[t][0], (double)e.tex_uv_init_scale[t][1], (double)e.tex_uv_init_scroll[t][0],
                           (double)e.tex_uv_init_scroll[t][1], (double)e.tex_uv_inc_scroll[t][0], (double)e.tex_uv_inc_scroll[t][1],
                           (double)e.tex_uv_scroll_random[t][0], (double)e.tex_uv_scroll_random[t][1]);
                    free(px);
                }
                printf("]}\n");
            }
        return 0;
    }
    if (!strcmp(cmd, "sets")) {
        for (u32 i = 0; i < s4eft_nsets(b); i++) printf("%3u  %-40s %u emitters\n", i, s4eft_set_name(b, i), s4eft_set_nemitters(b, i));
        return 0;
    }
    if (argc < 5) return 2;
    s32 set = s4eft_find(b, argv[4]);
    if (set < 0) {
        fprintf(stderr, "sm4shfxtool: no set %s\n", argv[4]);
        return 1;
    }
    if (!strcmp(cmd, "set")) {
        static const char *const kFn[] = { "point", "circle", "circle-even", "disc", "sphere", "sphere-even", "sphere-even64", "ball", "cylinder",
                                           "cylinder-fill", "box", "box-fill", "line", "line-even", "rectangle", "primitive" };
        static const char *const kVtx[] = { "billboard", "plate-xy", "plate-xz", "dir-y", "dir-polygon", "stripe", "complex-stripe", "primitive", "y-billboard", "?" };
        for (u32 k = 0; k < s4eft_set_nemitters(b, (u32)set); k++) {
            S4EftEmitterInfo e;
            if (!s4eft_emitter_info(b, (u32)set, k, &e)) continue;
            printf("%u %-24s %s %-13s %s %-11s blend %u rot %u follow %u  frames %d..%d every %d rate %g life %d", k, e.name,
                   e.type ? "complex" : "simple ", kFn[e.emit_fn < 16 ? e.emit_fn : 0], e.mesh == 1 ? "mesh" : e.mesh == 2 ? "stripe" : "quad",
                   kVtx[e.vtx_mode < 9 ? e.vtx_mode : 9], e.blend, e.rot_mode, e.follow, e.start, e.end, e.interval + 1, (double)e.rate, e.life);
            for (u32 t = 0; t < 3; t++)
                if (e.tex_format[t])
                    printf("  tex%u %ux%u fmt %u wrap %02X div %ux%u uv %g,%g init %g,%g", t, e.tex_w[t], e.tex_h[t], e.tex_format[t], e.tex_wrap[t],
                           e.tex_div[t][0], e.tex_div[t][1], (double)e.tex_uv_scale[t][0], (double)e.tex_uv_scale[t][1],
                           (double)e.tex_uv_init_scale[t][0], (double)e.tex_uv_init_scale[t][1]),
                    printf(" scroll %g,%g +%g,%g rnd %g,%g", (double)e.tex_uv_init_scroll[t][0], (double)e.tex_uv_init_scroll[t][1],
                           (double)e.tex_uv_inc_scroll[t][0], (double)e.tex_uv_inc_scroll[t][1], (double)e.tex_uv_scroll_random[t][0],
                           (double)e.tex_uv_scroll_random[t][1]);
            printf("  scale %g x %g (random %g)", (double)e.emit_scale[0], (double)e.scale_start[0], (double)e.scale_random[0]);
            printf("  rec 0x%X", e.rec_off);   // (the emitter record's offset in the bank: its fields by sm4sh_ptcl.c's E_* offsets)
            if (e.type) printf("  child %X field %X fluct %X stripe %X", e.child, e.field, e.fluct, e.stripe);
            if (e.type && (e.vtx_mode == 5 || e.vtx_mode == 6))
                printf("  [stripe type %u conn %u tex %u hist %u div %u every %u alpha %g..%g interp %g/%g]", e.stripe_type, e.stripe_connection,
                       e.stripe_tex_type, e.stripe_history, e.stripe_divisions, e.stripe_interval, (double)e.stripe_alpha0, (double)e.stripe_alpha1,
                       (double)e.stripe_slice_interp, (double)e.stripe_dir_interp);
            printf("\n");
        }
        return 0;
    }
    if (!strcmp(cmd, "tex") && argc >= 8) {
        u16 w, h;
        u8 *px = s4eft_tex_rgba(b, (u32)set, (u32)atoi(argv[5]), (u32)atoi(argv[6]), argc > 8 ? (u32)atoi(argv[8]) : 0, &w, &h, NULL);
        if (!px) {
            fprintf(stderr, "sm4shfxtool: no such texture\n");
            return 1;
        }
        bool ok = rm_write_png(argv[7], px, w, h);
        printf("%ux%u -> %s%s\n", w, h, argv[7], ok ? "" : " (write failed)");
        free(px);
        return ok ? 0 : 1;
    }
    if (!strcmp(cmd, "play")) {
        u32 frames = argc > 5 ? (u32)atoi(argv[5]) : 60, seed = argc > 6 ? (u32)strtoul(argv[6], NULL, 0) : 1;
        S4Ptcl *p = s4ptcl_create();
        Mat43 m = { { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, 0 } } };
        u32 h = s4ptcl_spawn(p, b, (u32)set, &m, seed);
        for (u32 f = 0; f < frames && s4ptcl_alive(p, h); f++) {
            s4ptcl_step(p);
            S4PtclStats s = s4ptcl_stats(p, 0);
            printf("%3u  emitters %u particles %3u", f, s.emitters, s.particles);
            if (s.particles) printf("  x %.2f..%.2f y %.2f..%.2f z %.2f..%.2f", (double)s.lo[0], (double)s.hi[0], (double)s.lo[1], (double)s.hi[1], (double)s.lo[2], (double)s.hi[2]);
            printf("  hash %016llx\n", (unsigned long long)s4ptcl_hash(p));
        }
        s4ptcl_destroy(p);
        return 0;
    }
    return 2;
}
