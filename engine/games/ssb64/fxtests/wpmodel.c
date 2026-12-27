// wpmodel.c — SSB64's weapons as render models (ssb64_wpmodel.h): every weapon kind the sim spawns imports from
// the ROM with a display list that draws triangles, the variants it should have (the bomb's two blink palettes, the
// fireball per owner), and poses to finite matrices in every mode. SKIPs (passes) without the ROM.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ssb64_rom.h"
#include "ssb64_weapon.h"
#include "ssb64_wpmodel.h"
#include "sm_imagepath.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

static bool finite_mat(const Mat43 *m)
{
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 3; c++)
            if (!isfinite(m->m[r][c])) return false;
    return true;
}

int main(int argc, char **argv)
{
    const char *rom = argc > 1 ? argv[1] : SM_IMAGE_SSB64();
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    // kind, owner (nFTKind), variants expected, nodes expected (0: any)
    static const struct { s32 kind, owner, nvar, nodes; const char *name; } kCases[] = {
        { SSB64_WP_FIREBALL, 0, 1, 1, "fireball (Mario)" },        { SSB64_WP_FIREBALL, 4, 1, 1, "fireball (Luigi)" },
        { SSB64_WP_BLASTER, 1, 1, 1, "blaster" },                  { SSB64_WP_CHARGESHOT, 3, 1, 1, "charge shot" },
        { SSB64_WP_SAMUSBOMB, 3, 2, 1, "samus bomb" },             { SSB64_WP_THUNDERJOLTAIR, 9, 1, 1, "thunder jolt (air)" },
        { SSB64_WP_THUNDERJOLTGROUND, 9, 1, 0, "thunder jolt (ground)" }, { SSB64_WP_THUNDERHEAD, 9, 1, 1, "thunder head" },
        { SSB64_WP_THUNDERTRAIL, 9, 1, 1, "thunder trail" },       { SSB64_WP_BOOMERANG, 5, 1, 0, "boomerang" },
        { SSB64_WP_SPINATTACK, 5, 1, 0, "spin attack" },           { SSB64_WP_CUTTER, 8, 1, 0, "cutter" },
        { SSB64_WP_EGGTHROW, 6, 1, 1, "egg throw" },               { SSB64_WP_PKFIRE, 11, 1, 1, "pk fire" },
        { SSB64_WP_YOSHISTAR, 6, 1, 0, "yoshi star" },             { SSB64_WP_PKTHUNDERHEAD, 11, 1, 0, "pk thunder head" },
        { SSB64_WP_PKTHUNDERTRAIL, 11, 1, 0, "pk thunder trail" }
    };
    for (size_t i = 0; i < sizeof kCases / sizeof *kCases; i++) {
        SSB64WpModel m;
        bool ok = ssb64_wpmodel_load(&m, kCases[i].kind, kCases[i].owner, err, sizeof err);
        CHECK(ok, "%s: %s", kCases[i].name, err);
        if (!ok) {
            ssb64_wpmodel_free(&m);
            continue;
        }
        CHECK(m.nvar == kCases[i].nvar, "%s: %u variants, want %d", kCases[i].name, m.nvar, kCases[i].nvar);
        CHECK(kCases[i].nodes == 0 || m.nnodes == kCases[i].nodes, "%s: %u nodes, want %d", kCases[i].name, m.nnodes, kCases[i].nodes);
        for (u32 v = 0; v < m.nvar; v++) {
            CHECK(m.part[v] >= 0, "%s: variant %u draws nothing", kCases[i].name, v);
            if (m.part[v] >= 0) CHECK(m.rm.p[m.part[v]].ndraws > 0 && m.rm.nv >= 3, "%s: variant %u has no triangles", kCases[i].name, v);
        }
        Vec3 r = { 1, 0, 0 }, u = { 0, 1, 0 }, b = { 0, 0, 1 };
        Mat43 pal[SSB64_WPM_NODES];
        if (m.nnodes > 1) ssb64_wpmodel_pose_tree(&m, 7.0F, (Vec3){ 10, 20, 0 }, (Vec3){ 0.3F, 0.2F, 0.1F }, (Vec3){ 1, 1, 1 }, r, u, b, pal);
        else pal[0] = ssb64_wpmodel_pose(m.mode, (Vec3){ 10, 20, 0 }, (Vec3){ 0.3F, 0.2F, 0.1F }, (Vec3){ 1, 1, 1 }, r, u, b);
        for (u32 n = 0; n < m.nnodes; n++) CHECK(finite_mat(&pal[n]), "%s: node %u pose isn't finite", kCases[i].name, n);
        printf("%-24s mode %u, %u variant(s), %u node(s), %u frame(s), %u verts, %.1f ms\n", kCases[i].name, m.mode, m.nvar, m.nnodes,
               m.nframes, m.rm.nv, (double)m.load_ms);
        ssb64_wpmodel_free(&m);
    }
    // a camera-facing mode keeps the camera's axes: the billboard's rows are the view's right and up when unturned
    Mat43 bb = ssb64_wpmodel_pose(SSB64_WPM_BILLBOARD, (Vec3){ 0, 0, 0 }, (Vec3){ 0, 0, 0 }, (Vec3){ 2, 3, 1 }, (Vec3){ 1, 0, 0 },
                                  (Vec3){ 0, 1, 0 }, (Vec3){ 0, 0, 1 });
    CHECK(fabsf(bb.m[0][0] - 2.0F) < 1e-5F && fabsf(bb.m[1][1] - 3.0F) < 1e-5F, "billboard scale");
    ssb64_rom_close();
    if (fails) return 1;
    printf("ok\n");
    return 0;
}
