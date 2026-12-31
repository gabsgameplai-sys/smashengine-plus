// melee_vfx_joints — every Melee effect model's joints are real numbers (MELEE-FXROT):
//   - each effect bank's EF_EffectDesc table ends where the file's relocations say (melee_dat_eftable_count): a bank with no
//     particle block (Link's, Peach's, Ness's, Donkey Kong's, Kirby's copy banks) used to be read to the end of its file, its
//     textures and vertices taken for descs, and their "joints" gave rotations like Peach's -1.9e18 (an UndefinedBehaviorSanitizer
//     stop in melee_sinf's reduce at the first model import after a match with Peach);
//   - every desc's joint tree opens (hsd_model_open) with finite, sane rest rotations, scales and translations, and stays so
//     through its joint animation frame by frame;
//   - every model the game's dispatch names lies inside its table (spot checks: EfCoData's 47 descs, Peach's one);
//   - melee_vfx_create imports every bank's models (the match LOADING's warm-up, which hit the bad joint) for every fighter.
//
//   melee_vfx_joints [--iso melee.iso]
// SKIPs (passes) without the disc.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_dat.h"
#include "melee_game.h"
#include "melee_hsd.h"
#include "melee_vfx.h"
#include "sm_be.h"
#include "sm_imagepath.h"

static int s_fail;
#define CHECK(c, ...)                                                                                                  \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL: ");                                                                                          \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
            s_fail++;                                                                                                  \
        }                                                                                                              \
    } while (0)

static bool in_arena(const DataArena *a, DataAddr v, u32 n) { return v >= a->base && v - a->base <= a->used && a->used - (v - a->base) >= n; }
static u32 R32(const DataArena *a, DataAddr v) { return in_arena(a, v, 4) ? be_u32(data_ptr(a, v)) : 0; }

// Radians, a scale and model units: a joint past these is no joint (the largest the disc's models use are far below).
static bool sane(Vec3 v, f32 lim) { return isfinite(v.x) && isfinite(v.y) && isfinite(v.z) && fabsf(v.x) <= lim && fabsf(v.y) <= lim && fabsf(v.z) <= lim; }

static u32 s_trees, s_joints, s_frames, s_bad;
static f32 s_max_r, s_max_s, s_max_t;

static void check_tree(const HsdTree *t, u32 gfx, f32 frame)
{
    for (u32 j = 0; j < t->n; j++) {
        bool ok = sane(t->r[j], 1000.0F) && sane(t->s[j], 1.0e4F) && sane(t->t[j], 1.0e5F);
        if (!ok && s_bad++ < 20)
            printf("FAIL: gfx %u frame %.0f joint %u (desc %#x): r %g %g %g s %g %g %g t %g %g %g\n", gfx, (double)frame, j, t->desc[j],
                   (double)t->r[j].x, (double)t->r[j].y, (double)t->r[j].z, (double)t->s[j].x, (double)t->s[j].y, (double)t->s[j].z,
                   (double)t->t[j].x, (double)t->t[j].y, (double)t->t[j].z);
        if (ok) {
            f32 r = fmaxf(fabsf(t->r[j].x), fmaxf(fabsf(t->r[j].y), fabsf(t->r[j].z)));
            f32 s = fmaxf(fabsf(t->s[j].x), fmaxf(fabsf(t->s[j].y), fabsf(t->s[j].z)));
            f32 tt = fmaxf(fabsf(t->t[j].x), fmaxf(fabsf(t->t[j].y), fabsf(t->t[j].z)));
            s_max_r = fmaxf(s_max_r, r), s_max_s = fmaxf(s_max_s, s), s_max_t = fmaxf(s_max_t, tt);
        }
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 4; c++) CHECK(isfinite(t->world[j].m[r][c]), "gfx %u frame %.0f joint %u: world matrix not finite", gfx, (double)frame, j);
    }
}

// The last key frame of a joint animation (HSD_AObjDesc +4 end_frame on each joint's AObj).
static f32 anim_end(const DataArena *a, DataAddr aj, int depth)
{
    f32 end = 0.0F;
    for (int g = 0; aj && g < 1024 && depth < 64; g++) {
        DataAddr aobj = R32(a, aj + 8);
        if (aobj && in_arena(a, aobj, 16)) end = fmaxf(end, be_f32(data_ptr(a, aobj + 4)));
        DataAddr child = R32(a, aj);
        if (child) end = fmaxf(end, anim_end(a, child, depth + 1));
        aj = R32(a, aj + 4);
    }
    return end;
}

static void check_bank(u32 b, const char *file)
{
    u32 size;
    u8 *buf = melee_read_file(file, &size);
    CHECK(buf != NULL, "bank %u: %s unreadable", b, file);
    if (!buf) return;
    DataArena a;
    MeleeDat d;
    data_arena_init(&a, size + (64u << 10));
    bool ok = melee_dat_load(&a, buf, size, &d);
    CHECK(ok, "bank %u: %s not an archive", b, file);
    u32 n = ok ? melee_dat_eftable_count(buf, size) : 0;
    free(buf);
    if (!ok) return;
    DataAddr table = d.nroots ? d.roots[0] : 0;
    if (b == 0) CHECK(n == 47, "EfCoData: %u descs, want 47 (the dispatch names 0..46)", n);
    if (b == 15) CHECK(n == 1, "EfPeData: %u descs, want 1 (its table is one desc before the textures)", n);
    for (u32 i = 0; i < n; i++) {
        DataAddr e = table + 8 + 20 * i, joint = R32(&a, e + 4), aj = R32(&a, e + 8);
        if (!joint) continue;
        HsdModel h;
        u32 gfx = b * 1000 + i;
        bool open = hsd_model_open(&h, &a, joint, R32(&a, e + 12));
        CHECK(open, "gfx %u: joint %#x doesn't open", gfx, joint);
        if (!open) continue;
        s_trees++, s_joints += h.tree.n;
        check_tree(&h.tree, gfx, 0.0F);
        f32 end = aj ? fminf(anim_end(&a, aj, 0), 600.0F) : 0.0F;
        for (f32 f = 0.0F; aj && f <= end; f += 1.0F) {
            hsd_tree_animate(&a, &h.tree, aj, f);
            check_tree(&h.tree, gfx, f);
            s_frames++;
        }
        hsd_model_close(&h);
    }
    for (u32 i = 0; i < d.nroots; i++) free(d.root_names[i]);
    free(d.root_names);
    free(d.roots);
    data_arena_free(&a);
}

static u32 s_warm;
static void warm(void *user, const RmModel *rm)
{
    (void)user, (void)rm;
    s_warm++;
}

int main(int argc, char **argv)
{
    const char *iso = SM_IMAGE_MELEE();
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
    char err[256];
    if (melee_open(iso, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    u32 banks = 0;
    for (u32 b = 0; b < 50; b++) {
        const char *f = melee_vfx_bank_file(b);
        if (!f) continue;
        banks++;
        check_bank(b, f);
    }
    CHECK(s_bad == 0, "%u joints out of range", s_bad);
    CHECK(banks == 34 && s_trees >= 130, "%u banks, %u models", banks, s_trees);
    printf("%u banks, %u models, %u joints, %u animated frames; largest |rotation| %.2f, |scale| %.2f, |translation| %.2f\n", banks, s_trees,
           s_joints, s_frames, (double)s_max_r, (double)s_max_s, (double)s_max_t);

    // The match LOADING's warm-up: every loaded bank's models imported (desc_build), Kirby with every copy bank
    VfxGpu gpu;
    memset(&gpu, 0, sizeof gpu);
    gpu.model_warm = warm;
    for (s32 k0 = 0; k0 < 27; k0 += 7) {
        MeleeVfxSetup st;
        memset(&st, 0, sizeof st);
        for (int i = 0; i < 8; i++) st.fighter_kinds[i] = -1;
        st.fighter_kinds[st.nfighters++] = 4;   // Kirby
        for (s32 k = k0; k < k0 + 7 && k < 27; k++)
            if (k != 4) st.fighter_kinds[st.nfighters++] = k;
        MeleeVfx *m = melee_vfx_create(&st, &gpu);
        CHECK(m != NULL, "melee_vfx_create");
        if (!m) continue;
        VfxGame g = melee_vfx_game(m);
        g.destroy(g.self);
    }
    CHECK(s_warm >= 130, "the warm-up readied %u models", s_warm);
    printf("warm-up: %u models imported and readied over 4 matches\n", s_warm);
    if (s_fail) {
        printf("%d failure(s)\n", s_fail);
        return 1;
    }
    printf("PASS\n");
    return 0;
}
