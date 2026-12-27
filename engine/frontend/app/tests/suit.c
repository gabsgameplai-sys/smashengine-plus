// The suits (app/suit.h, data/suits/README.md) without a GPU or game data: the joints' classes from names and from a nameless
// skeleton's shape, the regions file's round trip and lists, the shell over a synthetic body (a torso cylinder with a head and
// two legs: shelled where it should be, pushed out, closed by lips, the details projected), a detail picture's see-through
// magenta, and the skirt's chains (their lengths kept, above the floor, off the legs).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#include "suit.h"

static int fails;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), fails++; \
    } while (0)

static void test_names(void)
{
    // an Ultimate-like skeleton
    static const char names[][32] = { "Trans", "Rot", "Hip", "Waist", "Bust", "ClavicleL", "ShoulderL", "ArmL", "HandL", "FingerL11", "Neck", "Head",
                                      "LegL", "KneeL", "FootL", "ToeL", "S_SkirtF1", "S_SkirtF2", "TailN", "H_ElbowL" };
    static const s16 parent[] = { -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 4, 10, 2, 12, 13, 14, 2, 16, 2, 7 };
    const s32 nj = (s32)(sizeof parent / sizeof parent[0]);
    u8 cls[32];
    CHECK(suit_classes_from_names(names, parent, nj, cls) > 10);
    CHECK(cls[2] == SUIT_C_HIP && cls[3] == SUIT_C_TORSO && cls[4] == SUIT_C_TORSO);
    CHECK(cls[5] == SUIT_C_ARM && cls[7] == SUIT_C_ARM && cls[8] == SUIT_C_HAND && cls[9] == SUIT_C_HAND);
    CHECK(cls[10] == SUIT_C_NECK && cls[11] == SUIT_C_HEAD);
    CHECK(cls[12] == SUIT_C_LEG && cls[13] == SUIT_C_LEG && cls[14] == SUIT_C_FOOT && cls[15] == SUIT_C_FOOT);
    CHECK(cls[16] == SUIT_C_CLOTH && cls[17] == SUIT_C_CLOTH && cls[18] == SUIT_C_OTHER);
    CHECK(cls[19] == SUIT_C_ARM);   // (a helper under the arm, unknown by its name: the parent's)
    CHECK(cls[0] == SUIT_C_OTHER);
    // the entry made from the classes lists the region changes, and the regions come back from it
    SuitEntry e;
    suit_entry_clear(&e);
    suit_entry_from_classes(&e, names, parent, nj, cls);
    u8 reg[32];
    suit_joint_regions(&e, names, parent, nj, reg);
    for (s32 j = 0; j < nj; j++) CHECK(reg[j] == suit_class_region(cls[j]));
    CHECK(e.nshirt >= 1 && e.npants >= 1);
    // a nameless skeleton is no names at all
    static const char nameless[][32] = { "joint0", "joint1" };
    static const s16 p2[] = { -1, 0 };
    CHECK(suit_classes_from_names(nameless, p2, 2, cls) == 0);
}

static void test_topology(void)
{
    // root(0) - hips(1) - chest(2) - neck(3) - head(4); legs 5-6-7 and 8-9-10 off the hips; arms 11-12-13 and 17-18-19 off the
    // chest, each hand (13, 19) with three fingers (14-16, 20-22); a cape 23-24-25 hanging from the chest behind
    static const s16 parent[] = { -1, 0, 1, 2, 3, 1, 5, 6, 1, 8, 9, 2, 11, 12, 13, 13, 13, 2, 17, 18, 19, 19, 19, 2, 23, 24 };
    const s32 nj = (s32)(sizeof parent / sizeof parent[0]);
    f32 jpos[26][3] = {
        { 0, 0, 0 }, { 0, 1.0F, 0 }, { 0, 1.4F, 0 }, { 0, 1.6F, 0 }, { 0, 1.75F, 0 },              // spine
        { -0.15F, 0.95F, 0 }, { -0.15F, 0.5F, 0 }, { -0.15F, 0.05F, 0.05F },                          // left leg
        { 0.15F, 0.95F, 0 }, { 0.15F, 0.5F, 0 }, { 0.15F, 0.05F, 0.05F },                             // right leg
        { -0.25F, 1.5F, 0 }, { -0.5F, 1.3F, 0 }, { -0.7F, 1.1F, 0 }, { -0.75F, 1.0F, 0 }, { -0.76F, 1.0F, 0.02F }, { -0.74F, 1.0F, -0.02F },
        { 0.25F, 1.5F, 0 }, { 0.5F, 1.3F, 0 }, { 0.7F, 1.1F, 0 }, { 0.75F, 1.0F, 0 }, { 0.76F, 1.0F, 0.02F }, { 0.74F, 1.0F, -0.02F },
        { 0, 1.45F, -0.2F }, { 0, 1.0F, -0.25F }, { 0, 0.5F, -0.3F },                                // the cape
    };
    u32 vcount[26];
    f32 vmin[26], vsum[26][3];
    for (s32 j = 0; j < nj; j++) {
        vcount[j] = j == 0 ? 0 : 20;
        vmin[j] = jpos[j][1] - 0.05F;
        for (int k = 0; k < 3; k++) vsum[j][k] = jpos[j][k] * (f32)vcount[j];
    }
    vmin[7] = vmin[10] = 0.0F, vmin[25] = 0.3F;
    u8 cls[32];
    const f32 fwd[3] = { 0, 0, 1 };
    CHECK(suit_classes_topology(parent, nj, jpos, vcount, vmin, vsum, 4, 0.0F, 1.85F, fwd, cls));
    CHECK(cls[1] == SUIT_C_HIP && cls[2] == SUIT_C_TORSO && cls[3] == SUIT_C_NECK && cls[4] == SUIT_C_HEAD);
    CHECK(cls[5] == SUIT_C_LEG && cls[6] == SUIT_C_LEG && cls[7] == SUIT_C_FOOT && cls[10] == SUIT_C_FOOT);
    CHECK(cls[11] == SUIT_C_ARM && cls[12] == SUIT_C_ARM && cls[13] == SUIT_C_HAND && cls[14] == SUIT_C_HAND);
    CHECK(cls[17] == SUIT_C_ARM && cls[19] == SUIT_C_HAND && cls[21] == SUIT_C_HAND);
    CHECK(cls[23] == SUIT_C_CLOTH && cls[25] == SUIT_C_CLOTH);
}

static void test_file(const char *dir)
{
    char path[512];
    snprintf(path, sizeof path, "%s/suit_test.toml", dir);
    SuitFile *f = suitfile_load(path);   // (missing: empty)
    SuitEntry *e = suitfile_put(f, "mario", NULL);
    snprintf(e->shirt[e->nshirt++], 32, "Waist");
    snprintf(e->pants[e->npants++], 32, "Hip");
    snprintf(e->none[e->nnone++], 32, "Neck");
    snprintf(e->hide[e->nhide++], SUIT_NAME, "cape/mat_cape");
    e->offset = 0.02F, e->smooth = 2, e->skirt = true, e->keep_cloth = true;
    e->decal[SUIT_D_SHIRT_FRONT][0] = 0.1F, e->decal[SUIT_D_SHIRT_FRONT][1] = -0.05F, e->decal[SUIT_D_SHIRT_FRONT][2] = 1.25F;
    suitfile_note(f, "mario", NULL, "humanoid: a note");
    e->tee_front[0] = 0.05F, e->tee_front[2] = 0.9F, e->tee_rot = 90, e->tee_rot_set = true, e->tee_hem = 0.4F, e->tee_oversize = 1.2F;
    e->facing = 180.0F, e->tee_band[0] = 0.1F, e->tee_band[1] = 0.6F;
    SuitEntry *c = suitfile_put(f, "mario", "c03");
    c->offset = 0.03F;
    c->tee_hem = -1.0F;   // (a costume's own: no hem)
    CHECK(suitfile_save(f, path));
    suitfile_free(f);
    f = suitfile_load(path);
    SuitEntry r;
    bool own = true;
    CHECK(suitfile_resolve(f, "mario", NULL, &r, &own) && !own);
    CHECK(r.nshirt == 1 && !strcmp(r.shirt[0], "Waist") && r.npants == 1 && r.nnone == 1 && r.nhide == 1 && !strcmp(r.hide[0], "cape/mat_cape"));
    CHECK(fabsf(r.offset - 0.02F) < 1e-5F && r.smooth == 2 && r.skirt && r.keep_cloth);
    CHECK(fabsf(r.decal[SUIT_D_SHIRT_FRONT][2] - 1.25F) < 1e-4F && fabsf(r.decal[SUIT_D_SHIRT_FRONT][1] + 0.05F) < 1e-4F);
    CHECK(suit_entry_tweaked(&r));
    // the tee's knobs read back (tee_front's 4th number the turn)
    CHECK(fabsf(r.tee_front[0] - 0.05F) < 1e-4F && fabsf(r.tee_front[2] - 0.9F) < 1e-4F && r.tee_rot_set && r.tee_rot == 90);
    CHECK(fabsf(r.tee_hem - 0.4F) < 1e-4F && fabsf(r.tee_oversize - 1.2F) < 1e-4F && r.facing == 180.0F && fabsf(r.tee_band[1] - 0.6F) < 1e-4F);
    {
        f32 fw[3] = { 0.0F, 0.0F, 1.0F };
        suit_facing_turn(&r, fw);
        CHECK(fabsf(fw[2] + 1.0F) < 1e-5F && fabsf(fw[0]) < 1e-5F);   // (180: the other way)
    }
    // a costume block takes the fighter's lists, its own offset (and the fighter's tee knobs but its own hem)
    CHECK(suitfile_resolve(f, "mario", "c03", &r, &own) && own);
    CHECK(r.nshirt == 1 && fabsf(r.offset - 0.03F) < 1e-5F && r.nhide == 1);
    CHECK(r.tee_hem == -1.0F && r.tee_rot_set && r.tee_rot == 90 && fabsf(r.tee_front[2] - 0.9F) < 1e-4F && r.facing == 180.0F);
    CHECK(!suitfile_resolve(f, "luigi", NULL, &r, NULL));
    suitfile_free(f);
    // the note survives a second save (written after the header)
    char *t = NULL;
    FILE *fp = fopen(path, "rb");
    if (fp) {
        t = calloc(1, 8192);
        if (fread(t, 1, 8191, fp) == 0) t[0] = 0;
        fclose(fp);
    }
    CHECK(t && strstr(t, "[mario]\n# humanoid: a note\n"));
    free(t);
    remove(path);
    // the sets: plain always there
    SuitSets ss;
    suit_sets_load(&ss, "/nonexistent/sets.toml");
    CHECK(ss.n == 1 && suit_sets_find(&ss, "plain"));
}

// A synthetic body: a torso cylinder (slot 0) over a leg cylinder (slot 1), capped by a head ring (slot 2). Region per slot.
static void cylinder(RmModel *rm, f32 y0, f32 y1, f32 r, u16 slot, int seg)
{
    for (int i = 0; i < seg; i++) {
        const f32 a0 = 6.2831853F * (f32)i / (f32)seg, a1 = 6.2831853F * (f32)(i + 1) / (f32)seg;
        const f32 p[4][3] = { { r * sinf(a0), y0, r * cosf(a0) }, { r * sinf(a1), y0, r * cosf(a1) }, { r * sinf(a1), y1, r * cosf(a1) },
                              { r * sinf(a0), y1, r * cosf(a0) } };
        const int idx[6] = { 0, 1, 2, 0, 2, 3 };
        RmVertex *v = rm_push_verts(rm, 6);
        for (int k = 0; k < 6; k++) {
            memset(&v[k], 0, sizeof v[k]);
            memcpy(v[k].pos, p[idx[k]], sizeof v[k].pos);
            v[k].bone = slot;
        }
    }
}

static void test_shell(void)
{
    RmModel rm;
    rm_init(&rm);
    const u32 part = rm_part_begin(&rm);
    RmDraw *d = rm_push_draw(&rm);
    memset(d, 0, sizeof *d);
    d->first = 0;
    cylinder(&rm, 0.0F, 0.8F, 0.2F, 1, 24);   // the legs (as one): pants
    cylinder(&rm, 0.8F, 1.5F, 0.25F, 0, 24);  // the torso: shirt
    cylinder(&rm, 1.5F, 1.8F, 0.12F, 2, 24);  // the head: none
    d = &rm.d[0];
    d->count = rm.nv;
    rm_part_end(&rm, part);
    Mat43 pal[3];
    memset(pal, 0, sizeof pal);
    for (int s = 0; s < 3; s++) pal[s].m[0][0] = pal[s].m[1][1] = pal[s].m[2][2] = 1.0F;
    pal[1].m[3][0] = 0.0F;   // (identities: the bone space is the world)
    u8 *vreg = malloc(rm.nv), *vcls = malloc(rm.nv);
    for (u32 i = 0; i < rm.nv; i++) {
        const u16 b = rm.v[i].bone;
        vreg[i] = b == 0 ? SUIT_R_SHIRT : b == 1 ? SUIT_R_PANTS : SUIT_R_NONE;
        vcls[i] = b == 0 ? SUIT_C_TORSO : b == 1 ? SUIT_C_LEG : SUIT_C_HEAD;
    }
    // a detail: a 4 x 4 picture, magenta but for a white middle
    u8 *img = calloc(512 * 512 * 4, 1);
    for (int i = 0; i < 512 * 512; i++) img[i * 4] = 255, img[i * 4 + 2] = 255, img[i * 4 + 3] = 0;
    for (int y = 200; y < 300; y++)
        for (int x = 200; x < 300; x++) memset(img + ((size_t)y * 512 + x) * 4, 255, 4);
    u32 parts[1] = { 0 };
    SuitShellIn in;
    memset(&in, 0, sizeof in);
    in.rm = &rm, in.parts = parts, in.nparts = 1, in.pal = pal, in.npal = 3;
    in.vregion = vreg, in.vclass = vcls;
    in.floor_y = 0.0F, in.height = 1.8F, in.fwd[2] = 1.0F;
    in.offset = 0.02F, in.smooth = 3, in.pants = true;
    in.cut_above_y = 1e30F, in.cut_below_y = -1e30F;
    in.color[0] = in.color[1] = in.color[2] = 30;
    in.decal_rgba[SUIT_D_SHIRT_FRONT] = img, in.decal_w[SUIT_D_SHIRT_FRONT] = 512, in.decal_h[SUIT_D_SHIRT_FRONT] = 512;
    RmModel out;
    SuitShellInfo info;
    CHECK(suit_shell_build(&in, &out, &info));
    CHECK(info.tris_shell == 96);                                  // the torso and the legs, not the head
    CHECK(info.tris_lip > 0);                                      // the collar and the leg's open bottom closed
    CHECK(fabsf(info.waist_y - 0.8F) < 0.05F);                     // where the shirt meets the pants
    CHECK(fabsf(info.hip_r - 0.25F) < 0.06F);
    CHECK(info.frame[SUIT_D_SHIRT_FRONT].on && info.tris_decal[SUIT_D_SHIRT_FRONT] > 0);
    CHECK(info.tris_cover == info.tris_shell);                    // the cover: every shell triangle again on the body's surface
    CHECK(out.np == 1 && out.nd >= 3 && out.nt == 1 && (out.d[1].flags & RM_DECAL));
    // every shell vertex is outside the body (the cylinders' radius) by about the push
    u32 inside = 0;
    const RmDraw *sd = &out.d[0];
    for (u32 i = 0; i < info.tris_shell * 3 && i < sd->count; i++) {   // (the shell's triangles: the lips after them go into the body)
        const RmVertex *v = &out.v[sd->first + i];
        const f32 r = sqrtf(v->pos[0] * v->pos[0] + v->pos[2] * v->pos[2]);
        const f32 body = v->bone == 1 ? 0.2F : 0.25F;
        if (v->pos[1] > 0.01F && v->pos[1] < 1.49F && r < body + 0.005F) inside++;
    }
    CHECK(inside == 0);
    // a cut: nothing above 1.0 shelled
    in.cut_above_y = 1.0F;
    RmModel cut;
    SuitShellInfo ci;
    CHECK(suit_shell_build(&in, &cut, &ci));
    f32 top = -1;
    for (u32 i = 0; i < cut.d[0].count; i++) top = fmaxf(top, cut.v[cut.d[0].first + i].pos[1]);
    CHECK(top < 1.0F + 0.03F);
    rm_free(&cut);
    // the skirt: chains from the waist stay their length, above the floor and off the legs
    RmMtx34 world[2];
    memset(world, 0, sizeof world);
    for (int j = 0; j < 2; j++) world[j].m[0][0] = world[j].m[1][1] = world[j].m[2][2] = 1.0F;
    world[0].m[1][3] = 0.8F;   // the hips
    world[1].m[1][3] = 0.0F;   // the feet
    SuitSkirtDesc sd2;
    memset(&sd2, 0, sizeof sd2);
    sd2.hip = 0, sd2.ring_c[1] = 0.8F, sd2.ring_r = 0.27F, sd2.length = 0.9F, sd2.flare = 0.3F, sd2.height = 1.8F;
    sd2.ncaps = 1, sd2.cap[0][0] = 0, sd2.cap[0][1] = 1, sd2.cap_r[0] = 0.21F;
    SuitSkirt *sk = suit_skirt_new(&sd2, world, 2);
    CHECK(sk != NULL);
    if (sk) {
        suit_skirt_step(sk, world, 2, 0.0F, true);
        for (int i = 0; i < 120; i++) suit_skirt_step(sk, world, 2, 0.0F, false);
        Mat43 spal[(SUIT_SKIRT_CHAINS + 1) * (SUIT_SKIRT_SEGS + 1)];
        const u32 n = suit_skirt_palette(sk, spal, sizeof spal / sizeof spal[0]);
        CHECK(n == (SUIT_SKIRT_CHAINS + 1) * (SUIT_SKIRT_SEGS + 1));
        u32 bad = 0;
        for (u32 i = 0; i < n; i++) {
            const f32 *p = spal[i].m[3];
            if (p[1] < -1e-3F || sqrtf(p[0] * p[0] + p[2] * p[2]) < 0.21F - 1e-3F) bad++;
        }
        CHECK(bad == 0);
        RmModel sm;
        const u8 col[3] = { 30, 30, 34 };
        suit_skirt_build(sk, &sm, col, NULL, 0, 0);
        CHECK(sm.np == 1 && sm.nd == 1 && sm.nv == SUIT_SKIRT_CHAINS * SUIT_SKIRT_SEGS * 6);
        rm_free(&sm);
        suit_skirt_free(sk);
    }
    // the same skirt on a skeleton twice the size (a match's scaled joints): the chains twice as long, still off the legs
    RmMtx34 big[2];
    memcpy(big, world, sizeof big);
    for (int j = 0; j < 2; j++)
        for (int r = 0; r < 3; r++) big[j].m[r][r] = 2.0F, big[j].m[r][3] *= 2.0F;
    sk = suit_skirt_new(&sd2, world, 2);
    CHECK(sk != NULL);
    if (sk) {
        suit_skirt_step(sk, big, 2, 0.0F, true);
        for (int i = 0; i < 120; i++) suit_skirt_step(sk, big, 2, 0.0F, false);
        Mat43 spal[(SUIT_SKIRT_CHAINS + 1) * (SUIT_SKIRT_SEGS + 1)];
        const u32 n = suit_skirt_palette(sk, spal, sizeof spal / sizeof spal[0]);
        const f32 *top = spal[0].m[3], *bot = spal[SUIT_SKIRT_SEGS].m[3];
        const f32 len = sqrtf((top[0] - bot[0]) * (top[0] - bot[0]) + (top[1] - bot[1]) * (top[1] - bot[1]) + (top[2] - bot[2]) * (top[2] - bot[2]));
        CHECK(n && len > 1.5F * 0.9F && len < 2.0F * 0.9F + 1e-3F);   // (a chain bent by the legs is a little shorter end to end)
        u32 bad = 0;
        for (u32 i = 0; i < n; i++) {
            const f32 *p = spal[i].m[3];
            if (sqrtf(p[0] * p[0] + p[2] * p[2]) < 0.42F - 2e-3F) bad++;
        }
        CHECK(bad == 0);
        suit_skirt_free(sk);
    }
    // the skirt's description from a shell's waist and the skeleton: the hips the hip joint, a leg capsule
    {
        const u8 jc[2] = { SUIT_C_HIP, SUIT_C_FOOT };
        const s16 jp[2] = { -1, 0 };
        SuitShellInfo inf;
        memset(&inf, 0, sizeof inf);
        inf.waist_y = 0.8F, inf.hip_r = 0.25F;
        SuitSkirtDesc dd;
        CHECK(suit_skirt_desc(jc, jp, 2, world, 2, &inf, 0.0F, 1.8F, 0.02F, &dd));
        CHECK(dd.hip == 0 && dd.ncaps == 1 && dd.cap[0][0] == 0 && dd.cap[0][1] == 1 && fabsf(dd.length - 0.62F * 0.8F) < 1e-4F);
    }
    // the cloth slots collapsed: their basis zero, their origin kept; the others untouched
    {
        Mat43 pal[3], o[3];
        for (int i = 0; i < 3; i++) {
            memset(&pal[i], 0, sizeof pal[i]);
            pal[i].m[0][0] = pal[i].m[1][1] = pal[i].m[2][2] = 1.0F, pal[i].m[3][1] = (f32)i;
        }
        const u8 sh[3] = { 0, 1, 0 };
        const Mat43 *r = suit_collapse_slots(pal, 3, sh, NULL, NULL, o);
        CHECK(r == o && o[1].m[0][0] == 0 && o[1].m[1][1] == 0 && o[1].m[2][2] == 0 && o[1].m[3][1] == 1.0F);
        CHECK(!memcmp(&o[0], &pal[0], sizeof o[0]) && !memcmp(&o[2], &pal[2], sizeof o[2]));
    }
    // a collapsed piece goes to one point: its slot that shares triangles with the body (a strip on slots 1, 2, 3, hung from slot 0
    // by slot 1; slot 4 a piece of its own)
    {
        RmModel m;
        rm_init(&m);
        const u8 bones[5][3] = { { 0, 0, 1 }, { 1, 1, 2 }, { 2, 3, 3 }, { 2, 2, 3 }, { 4, 4, 4 } };
        for (int t = 0; t < 5; t++) {
            RmVertex *v = rm_push_verts(&m, 3);
            for (int k = 0; k < 3; k++) v[k].bone = bones[t][k], v[k].pos[0] = (f32)(t * 3 + k);
        }
        const u32 part = rm_part_begin(&m);
        RmDraw *d = rm_push_draw(&m);
        d->first = 0, d->count = 15;
        rm_part_end(&m, part);
        const u8 sh[5] = { 0, 1, 1, 1, 1 };
        u32 lead[5];
        suit_slot_leads(&m, 5, sh, lead);
        CHECK(lead[0] == 0 && lead[1] == 1 && lead[2] == 1 && lead[3] == 1 && lead[4] == 4);
        f32 cen[5][3];
        suit_slot_centres(&m, 5, cen);
        Mat43 pal[5], o[5];
        for (int i = 0; i < 5; i++) {
            memset(&pal[i], 0, sizeof pal[i]);
            pal[i].m[0][0] = pal[i].m[1][1] = pal[i].m[2][2] = 1.0F, pal[i].m[3][1] = (f32)i;
        }
        suit_collapse_slots(pal, 5, sh, (const f32(*)[3])cen, lead, o);
        CHECK(o[2].m[3][0] == o[1].m[3][0] && o[3].m[3][1] == o[1].m[3][1] && o[3].m[3][1] == 1.0F && o[4].m[3][1] == 4.0F);
        rm_free(&m);
    }
    // the tee: no trousers, a hem over the hips down to 0.3 of the waist's height below the waist, the picture from the collar to the hem
    {
        SuitShellIn t = in;
        t.pants = false, t.tee = true, t.tee_hem = 0.3F, t.tee_rot = -1;
        t.decal_aspect[SUIT_D_SHIRT_FRONT] = 0.7F;   // (a tall photograph)
        RmModel tm;
        SuitShellInfo ti;
        CHECK(suit_shell_build(&t, &tm, &ti));
        CHECK(ti.tris_hem > 0 && fabsf(ti.hem_y - 0.7F * ti.waist_y) < 1e-4F);
        const SuitDecalFrame *f = &ti.frame[SUIT_D_SHIRT_FRONT];
        CHECK(f->on && f->rot == 0 && f->o[1] + f->y[1] < ti.waist_y - 0.1F);   // (its bottom, o + y: under the waist, at the hem)
        CHECK(ti.tris_decal[SUIT_D_SHIRT_FRONT] > info.tris_decal[SUIT_D_SHIRT_FRONT]);   // (the picture on the hem too)
        // the hem's vertices on the legs' slot, all outside the legs (radius 0.2)
        u32 hem = 0, in_leg = 0;
        for (u32 i = 0; i < tm.nv; i++) {
            const RmVertex *v = &tm.v[i];
            if (v->bone != 1 || v->pos[1] > 0.8F) continue;
            hem++;
            in_leg += sqrtf(v->pos[0] * v->pos[0] + v->pos[2] * v->pos[2]) < 0.2F - 1e-3F && v->pos[1] < ti.hem_y + 0.01F;
        }
        CHECK(hem > 0 && in_leg == 0);
        rm_free(&tm);
        // a band body (no hem: here the torso's frame is a band at the waist, wide): a tall picture turned on its side; the file's turn wins
        t.tee_hem = 0.0F, t.tee_round = true;
        CHECK(suit_shell_build(&t, &tm, &ti) && ti.tris_hem == 0 && ti.frame[SUIT_D_SHIRT_FRONT].w > 1.15F * ti.frame[SUIT_D_SHIRT_FRONT].h);
        CHECK(ti.frame[SUIT_D_SHIRT_FRONT].rot == 90);
        rm_free(&tm);
        t.tee_rot = 180;
        CHECK(suit_shell_build(&t, &tm, &ti) && ti.frame[SUIT_D_SHIRT_FRONT].rot == 180);
        rm_free(&tm);
    }
    rm_free(&out);
    rm_free(&rm);
    free(vreg), free(vcls), free(img);
}

// The regions bake (the match's suits): written and read back the same; an entry's hash moves with its regions, not its tweaks.
static void test_bake(const char *dir)
{
    char path[600];
    snprintf(path, sizeof path, "%s/app_suit_bake.bin", dir);
    u8 vreg[5] = { 0, 1, 2, 1, 0 }, vcls[5] = { 3, 4, 7, 9, 1 }, dhide[3] = { 1, 0, 2 }, jcls[2] = { SUIT_C_HIP, SUIT_C_LEG }, shide[4] = { 0, 1, 1, 0 };
    SuitBake b;
    memset(&b, 0, sizeof b);
    b.nv = 5, b.nd = 3, b.np = 2, b.npal = 4, b.nj = 2, b.entry_hash = 0x1234;
    b.vreg = vreg, b.vcls = vcls, b.dhide = dhide, b.jcls = jcls, b.shide = shide;
    b.floor_y = -1.0F, b.height = 2.0F, b.fwd[2] = 1.0F, b.cut_above_y = 1e30F, b.cut_below_y = -1e30F, b.narms = 1, b.arm[0][1][2] = 0.5F;
    CHECK(suit_bake_save(path, &b));
    SuitBake r;
    CHECK(suit_bake_load(path, &r));
    CHECK(r.nv == 5 && r.nd == 3 && r.np == 2 && r.npal == 4 && r.nj == 2 && r.entry_hash == 0x1234);
    CHECK(r.vreg && !memcmp(r.vreg, vreg, 5) && !memcmp(r.vcls, vcls, 5) && !memcmp(r.dhide, dhide, 3) && !memcmp(r.jcls, jcls, 2) && !memcmp(r.shide, shide, 4));
    CHECK(r.floor_y == -1.0F && r.height == 2.0F && r.fwd[2] == 1.0F && r.narms == 1 && r.arm[0][1][2] == 0.5F && r.cut_above_y == 1e30F);
    suit_bake_free(&r);
    remove(path);
    SuitBake none;
    CHECK(!suit_bake_load(path, &none));
    SuitEntry e, f;
    suit_entry_clear(&e);
    snprintf(e.shirt[e.nshirt++], 32, "Waist");
    f = e;
    f.offset = 0.03F, f.decal[0][2] = 1.5F;   // (tweaks: the same regions)
    CHECK(suit_entry_hash(&e) == suit_entry_hash(&f));
    f.keep_cloth = true;
    CHECK(suit_entry_hash(&e) != suit_entry_hash(&f));
    f = e;
    snprintf(f.hide[f.nhide++], SUIT_NAME, "cape");
    CHECK(suit_entry_hash(&e) != suit_entry_hash(&f));
}

// A photograph on the shirt's square: the whole picture (not letterboxed), magenta kept (no colour key), opaque inside, the aspect reported.
static void test_photo(void)
{
    const char *path = "/tmp/suit_photo_test.ppm";
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n2 4\n255\n");
    for (int i = 0; i < 8; i++) fwrite("\xFF\x00\xFF", 1, 3, f);
    fclose(f);
    s32 w = 0, h = 0;
    f32 asp = 0.0F;
    u8 *a = suit_detail_load_photo(path, SUIT_D_SHIRT_FRONT, &w, &h, &asp);
    CHECK(a && w == 512 && h == 512 && fabsf(asp - 0.5F) < 1e-5F);
    if (a) {
        CHECK(a[((size_t)256 * 512 + 256) * 4 + 3] == 255 && a[((size_t)256 * 512 + 256) * 4 + 1] < 40);
        CHECK(a[((size_t)256 * 512 + 20) * 4 + 3] == 255 && a[((size_t)256 * 512 + 20) * 4 + 1] < 40);   // (to the edges: no white bars)
        free(a);
    }
    remove(path);
}

// The decal boxes' fit (suit_decal_fit): a tall box the face's square at its top across its width, a long one the face stretched to fill
// it, no face the portrait's head box, cover the whole picture over the box.
static void test_decal_fit(void)
{
    const f32 face[4] = { 0.25F, 0.10F, 0.50F, 0.25F };   // (in a 1:2 picture, aspect 0.5: the face 0.25 x 0.25 of the picture's height)
    SuitDecalFit f;
    suit_decal_fit(face, 0.5F, 2.0F, 6.0F, SUIT_FIT_BOX, &f);   // tall: the square 2 wide, the face's side 0.25 picture heights
    CHECK(f.tall && fabsf(f.pic_h - 8.0F) < 1e-4F && fabsf(f.pic_w - 4.0F) < 1e-4F);
    CHECK(fabsf(f.uv[0] - 0.5F) < 1e-6F && fabsf(f.uv[1] - 0.225F) < 1e-6F && fabsf(f.dy - 2.0F) < 1e-5F);   // (its top at the box's top)
    suit_decal_fit(face, 0.5F, 2.0F, 2.5F, SUIT_FIT_BOX, &f);   // tall but short: still the width
    CHECK(f.tall && fabsf(f.pic_h - 8.0F) < 1e-4F && fabsf(f.dy - 0.25F) < 1e-5F);
    suit_decal_fit(face, 0.5F, 6.0F, 2.0F, SUIT_FIT_BOX, &f);   // long: the face 6 x 2 exactly
    CHECK(!f.tall && fabsf(f.pic_w * face[2] - 6.0F) < 1e-4F && fabsf(f.pic_h * face[3] - 2.0F) < 1e-4F && f.dy == 0.0F);
    suit_decal_fit(face, 0.5F, 3.0F, 3.0F, SUIT_FIT_BOX, &f);   // square: long
    CHECK(!f.tall && fabsf(f.pic_w * face[2] - 3.0F) < 1e-4F && fabsf(f.pic_h * face[3] - 3.0F) < 1e-4F);
    const f32 none[4] = { 0, 0, 0, 0 };
    suit_decal_fit(none, 1.0F, 6.0F, 3.0F, SUIT_FIT_BOX, &f);   // no face: kSuitNoFaceBox
    CHECK(fabsf(f.pic_w * kSuitNoFaceBox[2] - 6.0F) < 1e-4F && fabsf(f.pic_h * kSuitNoFaceBox[3] - 3.0F) < 1e-4F);
    CHECK(fabsf(f.uv[0] - (kSuitNoFaceBox[0] + 0.5F * kSuitNoFaceBox[2])) < 1e-6F);
    suit_decal_fit(NULL, 1.0F, 2.0F, 6.0F, SUIT_FIT_BOX, &f);   // no face, tall: the square of the box's larger side 0.6 x 0.5 -> 0.6
    CHECK(f.tall && fabsf(f.pic_h - 2.0F / 0.6F) < 1e-4F && fabsf(f.pic_w - f.pic_h) < 1e-5F);
    suit_decal_fit(face, 0.5F, 9.0F, 6.0F, SUIT_FIT_COVER, &f);   // cover: 0.5 aspect over 9 x 6 -> 6 high, 3 wide
    CHECK(fabsf(f.pic_h - 6.0F) < 1e-4F && fabsf(f.pic_w - 3.0F) < 1e-4F && f.uv[0] == 0.5F && f.uv[1] == 0.5F && f.dy == 0.0F);
}

// The projection's joints (suit_decal_joints): names (a Brawl-like skeleton: the head's subtree, arms, legs, feet, a tail, a skirt kept), a
// Melee-like one with nameless extras (a tail off the hips, a cape off the chest kept), the shape (SSB64-like, nameless), a round body.
static void test_decal_joints(void)
{
    {
        static const char nm[][32] = { "TopN", "HipN", "BustN", "NeckN", "HeadN", "HairN", "LShoulderN", "LArmJ", "LHandN", "LLegJ", "LKneeJ", "LFootJ",
                                       "TailN", "S_Skirt1", "CapM" };
        static const s16 par[] = { -1, 0, 1, 2, 3, 4, 2, 6, 7, 1, 9, 10, 1, 1, 4 };
        static const f32 pos[][3] = { { 0, 0, 0 }, { 0, 5, 0 }, { 0, 7, 0 }, { 0, 8, 0 }, { 0, 9, 0 }, { 0, 10, 0 }, { 1, 8, 0 }, { 2, 8, 0 }, { 3, 8, 0 },
                                      { 1, 5, 0 }, { 1, 3, 0 }, { 1, 0.5F, 0 }, { 0, 5, -2 }, { 0, 4, 1 }, { 0, 10, 0 } };
        const s32 nj = (s32)(sizeof par / sizeof par[0]);
        u8 c[16];
        SuitDecalSkel k = { nj, nm, par, pos, 0.0F, 10.0F, NULL, false };
        CHECK(suit_decal_joints(&k, c, NULL) == 3);
        CHECK(c[0] == SUIT_DJ_TORSO && c[1] == SUIT_DJ_TORSO && c[2] == SUIT_DJ_TORSO);
        CHECK(c[3] == SUIT_DJ_HEAD && c[4] == SUIT_DJ_HEAD && c[5] == SUIT_DJ_HEAD && c[14] == SUIT_DJ_HEAD);   // (a hat's "CapM" under the head)
        CHECK(c[6] == SUIT_DJ_ARM && c[8] == SUIT_DJ_ARM && c[9] == SUIT_DJ_LEG && c[10] == SUIT_DJ_LEG && c[11] == SUIT_DJ_FOOT);
        CHECK(c[12] == SUIT_DJ_TAIL && c[13] == SUIT_DJ_CLOTH);
    }
    {   // Melee: the parts table's names, nameless extras: joint5..7 a tail off the hips, joint8..9 a cape off the chest
        static const char nm[][32] = { "TopN", "HipN", "BustN", "NeckN", "LShoulderN", "joint5", "joint6", "joint7", "joint8", "joint9", "LLegJA" };
        static const s16 par[] = { -1, 0, 1, 2, 2, 1, 5, 6, 2, 8, 1 };
        static const f32 pos[][3] = { { 0, 0, 0 }, { 0, 5, 0 }, { 0, 7, 0 }, { 0, 8, 0 }, { 1, 8, 0 }, { 0, 5, -1 }, { 0, 5.2F, -2.5F }, { 0, 5.5F, -4 },
                                      { 0, 7.5F, -0.5F }, { 0, 4, -2.5F }, { 1, 5, 0 } };
        const s32 nj = (s32)(sizeof par / sizeof par[0]);
        u8 c[16];
        SuitDecalSkel k = { nj, nm, par, pos, 0.0F, 10.0F, NULL, false };
        suit_decal_joints(&k, c, NULL);
        CHECK(c[5] == SUIT_DJ_TAIL && c[6] == SUIT_DJ_TAIL && c[7] == SUIT_DJ_TAIL);
        CHECK(c[8] == SUIT_DJ_TORSO && c[9] == SUIT_DJ_TORSO && c[3] == SUIT_DJ_HEAD && c[4] == SUIT_DJ_ARM);
    }
    {   // the shape: root 0, spine 1-2-3 (the chest 3), neck 4 and head 5, arms 6-7 / 8-9 out sideways, legs 10-11 / 12-13 down, a tail 14-15
        static const char nm[][32] = { "joint0", "joint1", "joint2", "joint3", "joint4", "joint5", "joint6", "joint7", "joint8", "joint9", "joint10",
                                       "joint11", "joint12", "joint13", "joint14", "joint15", "joint16" };
        static const s16 par[] = { -1, 0, 1, 2, 3, 4, 3, 6, 3, 8, 1, 10, 1, 12, 1, 14, 2 };
        static const f32 pos[][3] = { { 0, 0, 0 }, { 0, 5, 0 }, { 0, 6, 0 }, { 0, 7, 0 }, { 0, 8, 0 }, { 0, 9, 0 }, { 1, 7.5F, 0 }, { 3, 7.5F, 0 },
                                      { -1, 7.5F, 0 }, { -3, 7.5F, 0 }, { 0.6F, 4.5F, 0 }, { 0.7F, 0.5F, 0 }, { -0.6F, 4.5F, 0 }, { -0.7F, 0.5F, 0 },
                                      { 0, 5, -1 }, { 0, 5.5F, -3 }, { 0, 6.5F, 0.7F } };
        const s32 nj = (s32)(sizeof par / sizeof par[0]);
        u8 c[20];
        SuitDecalSkel k = { nj, nm, par, pos, 0.0F, 10.0F, NULL, false };
        CHECK(suit_decal_joints(&k, c, NULL) == 4);
        CHECK(c[0] == SUIT_DJ_TORSO && c[1] == SUIT_DJ_TORSO && c[2] == SUIT_DJ_TORSO && c[3] == SUIT_DJ_TORSO);
        CHECK(c[4] == SUIT_DJ_HEAD && c[5] == SUIT_DJ_HEAD && c[6] == SUIT_DJ_ARM && c[9] == SUIT_DJ_ARM);
        CHECK(c[10] == SUIT_DJ_LEG && c[11] == SUIT_DJ_FOOT && c[13] == SUIT_DJ_FOOT && c[14] == SUIT_DJ_TAIL && c[15] == SUIT_DJ_TAIL);
        CHECK(c[16] == SUIT_DJ_TORSO);   // (a tie hung in front: not an arm)
    }
    {   // round: the body ball on the head's root (joint3), arms out of it, feet under it on the root's chain
        static const char nm[][32] = { "joint0", "joint1", "joint2", "joint3", "joint4", "joint5", "joint6", "joint7", "joint8", "joint9", "joint10" };
        static const s16 par[] = { -1, 0, 1, 2, 3, 4, 3, 6, 1, 1, 3 };
        static const f32 pos[][3] = { { 0, 0, 0 }, { 0, 3, 0 }, { 0, 4, 0 }, { 0, 5, 0 }, { 2, 6, 0 }, { 4, 5.5F, 0 }, { -2, 6, 0 }, { -4, 5.5F, 0 },
                                      { 1.5F, 0.5F, 0 }, { -1.5F, 0.5F, 0 }, { 0, 9, 0 } };
        static const u32 vc[] = { 0, 0, 10, 1000, 30, 30, 30, 30, 40, 40, 5 };
        const s32 nj = (s32)(sizeof par / sizeof par[0]);
        u8 c[16];
        bool round = false;
        SuitDecalSkel k = { nj, nm, par, pos, 0.0F, 10.0F, vc, true };
        const s32 head = suit_decal_joints(&k, c, &round);
        CHECK(head >= 0 && round);
        CHECK(c[3] == SUIT_DJ_TORSO && c[4] == SUIT_DJ_ARM && c[5] == SUIT_DJ_ARM && c[7] == SUIT_DJ_ARM);
        CHECK(c[8] != SUIT_DJ_TORSO && c[9] != SUIT_DJ_TORSO);   // (the feet)
        k.round = false;   // (not a round body: the head's root and all on it the head's)
        suit_decal_joints(&k, c, &round);
        CHECK(!round && c[3] == SUIT_DJ_HEAD);
    }
}

int main(int argc, char **argv)
{
    test_photo();
    const char *dir = argc > 1 ? argv[1] : ".";
    test_names();
    test_topology();
    test_file(dir);
    test_shell();
    test_bake(dir);
    test_decal_fit();
    test_decal_joints();
    if (fails) fprintf(stderr, "%d failure(s)\n", fails);
    else printf("suit: ok\n");
    return fails ? 1 : 0;
}
