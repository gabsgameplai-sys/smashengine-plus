// spec_src.c — the model pass's program sources written to a folder, for tools/dev/glsl_index_check.py (ctest render_mesh_spec_index):
// the shared program's fragment and vertex stages and specialised programs whose stage selectors take every RM_IN_* value
// (rmodel.h), the out-of-range ones included, under several flag sets. A specialised program's selectors are constants, and a
// driver that folds them into the branches not taken rejects an index out of range there (NVIDIA "error C1068: array index out
// of bounds" on the RM_IN_STAGEC / STAGEA / RAS0R inputs, a player's report of 2026-12-27): the check finds any.
// Usage: render_mesh_spec_src DIR. No GPU: the sources only (the same strings mesh_gl.c and mesh_gpu.c compile).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mesh_priv.h"

#define PRELUDE "#version 330 core\n"   // (gl_api.h GFX_GLSL_PRELUDE: the GL backend's)

static int put(const char *dir, const char *name, const char *stage, const char *hdr)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "spec_src: can't write %s\n", path);
        return 1;
    }
    fprintf(f, "%s%s%s%s", PRELUDE, stage, hdr ? hdr : "", mesh_glsl_src());
    fclose(f);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: render_mesh_spec_src DIR\n");
        return 2;
    }
    const char *dir = argv[1];
    int bad = put(dir, "mesh.vert", "#define VERTEX 1\n", NULL) + put(dir, "uber.frag", "#define FRAGMENT 1\n", NULL);
    const u32 flagsets[] = {
        RM_STAGED,
        RM_STAGED | RM_LIT | RM_ALPHA_TEST | RM_FOG | RM_GX_SPEC,
        RM_STAGED | RM_PIXEL,
        RM_STAGED | RM_PIXEL | RM_BAKED | RM_SKYGLOW,
        RM_STAGED | RM_WATER,
        RM_STAGED | RM_SHADOW_RECV | RM_POINT | RM_TEXGEN,
    };
    // every input value 0 .. 47 (RM_IN_STAGEA + RM_STAGES = 44, a few past it) in each of the eight selector slots, a variant per
    // starting offset; the other fields walk their ranges too
    int n = 0;
    for (u32 fs = 0; fs < sizeof flagsets / sizeof *flagsets; fs++)
        for (int off = 0; off < 48; off += 6) {
            ProgKey k;
            memset(&k, 0, sizeof k);
            k.flags = flagsets[fs] & MESH_SPEC_FLAGS;
            k.has = 15;
            k.chan = (u8)(off & 3);
            k.nst = RM_STAGES;
            k.pmap[0] = (s8)(off % 5 - 1), k.pmap[1] = (s8)((off + 2) % 5 - 1);
            for (int m = 0; m < RM_MAPS; m++) k.texgen[m] = (u8)((off + m) & 3);
            for (int s = 0; s < RM_STAGES; s++) {
                for (int i = 0; i < 4; i++) {
                    k.st[s].cin[i] = (u8)((off + s * 8 + i) % 48);
                    k.st[s].ain[i] = (u8)((off + s * 8 + 4 + i) % 48);
                }
                k.st[s].cop = (u8)((s % 3) | ((s & 3) << 2) | (((s >> 2) & 3) << 4) | (s & 1 ? 64 : 0));
                k.st[s].aop = (u8)(((s + 1) % 2) | (((s + 1) & 3) << 2) | ((s & 3) << 4) | (s & 2 ? 64 : 0));
                k.st[s].map = (s8)((off + s) % 6 - 1);
                k.st[s].tswap = (u8)((s * 57 + off) & 255);
            }
            char *hdr = mesh_spec_header(&k);
            if (!hdr) return 1;
            char name[64];
            snprintf(name, sizeof name, "fs_%02u_%02d.frag", fs, off);
            bad += put(dir, name, "#define FRAGMENT 1\n", hdr);
            free(hdr);
            n++;
        }
    // the N64 combiner's specialisations: every selector value
    for (int off = 0; off < 32; off += 4) {
        ProgKey k;
        memset(&k, 0, sizeof k);
        k.flags = (u32)((RM_TWO_CYCLE | RM_SHADE | RM_LIT | (off & 8 ? RM_TEXGEN | RM_FOG : RM_ALPHA_TEST)) & MESH_SPEC_FLAGS);
        k.has = (u8)(off & 3);
        for (int i = 0; i < 16; i++) k.cc[i] = (u8)((off + i) % 32);
        char *hdr = mesh_spec_header(&k);
        if (!hdr) return 1;
        char name[64];
        snprintf(name, sizeof name, "fs_cc_%02d.frag", off);
        bad += put(dir, name, "#define FRAGMENT 1\n", hdr);
        free(hdr);
        n++;
    }
    printf("spec_src: %d specialised sources + the shared program's two stages in %s\n", n, dir);
    return bad ? 1 : 0;
}
