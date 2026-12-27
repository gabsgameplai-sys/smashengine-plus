// banks.c — the SSB64 particle system (ssb64_ptcl.h) over every particle bank in the ROM: each bank
// parses with the counts the decomp's sources have (PARTICLE_BANK_DISCOVERIES.md §1), every texture frame
// decodes, and every efcommon script runs as a particle and as a generator, drawn each frame with a fixed
// camera, until the pools empty. SKIPs (passes) without the ROM.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ssb64_ptcl.h"
#include "ssb64_rom.h"
#include "sm_imagepath.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

static void camera(VfxView *v)
{
    // look at the origin from z = +3000, 30 degree fov, 4:3
    f32 view[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -3000, 1 };
    f32 fy = 1.0F / tanf(15.0F * 3.14159265F / 180.0F), n = 100.0F, f = 20000.0F;
    f32 proj[16] = { fy / (4.0F / 3.0F), 0, 0, 0, 0, fy, 0, 0, 0, 0, (f + n) / (n - f), -1, 0, 0, 2 * f * n / (n - f), 0 };
    vfx_view_from_gl(v, view, proj, 640, 480);
}

static u32 live_any(const SptSystem *s) { return s->nptcl + s->ngen; }

int main(int argc, char **argv)
{
    const char *rom = argc > 1 ? argv[1] : SM_IMAGE_SSB64();
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    // PARTICLE_BANK_DISCOVERIES.md §1: scripts / textures per bank
    static const u32 kCounts[][2] = { { 119, 47 }, { 13, 3 }, { 4, 2 }, { 4, 2 }, { 3, 2 }, { 5, 3 }, { 8, 3 }, { 1, 1 }, { 3, 2 } };
    SptSystem *s = calloc(1, sizeof *s);
    u32 frames = 0;
    for (u32 r = 0; r < kSptBankRomCount; r++) {
        spt_init(s, NULL, NULL, NULL);
        bool ok = spt_bank_load_rom(s, 0, r);
        CHECK(ok, "bank %s doesn't load", kSptBankRom[r].name);
        if (!ok) continue;
        CHECK(s->bank[0].nscripts == kCounts[r][0] && s->bank[0].ntex == kCounts[r][1], "bank %s: %u scripts, %u textures",
              kSptBankRom[r].name, s->bank[0].nscripts, s->bank[0].ntex);
        for (u32 t = 0; t < s->bank[0].ntex; t++)
            for (u32 f = 0; f < s->bank[0].tex[t].count; f++)
                for (u32 sh = 0; sh < 2; sh++) {
                    u32 w = 0, h = 0;
                    u8 *px = spt_decode_texture(s, 0, t, f, sh != 0, &w, &h);
                    CHECK(px && w && h, "bank %s texture %u frame %u doesn't decode", kSptBankRom[r].name, t, f);
                    free(px);
                    frames++;
                }
        spt_free(s, NULL);
    }
    printf("banks: %u banks, %u texture frames decoded\n", kSptBankRomCount, frames / 2);

    // every efcommon script, as a particle and as a generator
    VfxView v;
    camera(&v);
    VfxDrawList dl;
    memset(&dl, 0, sizeof dl);
    u32 peak_p = 0, peak_q = 0, infinite = 0, nmade = 0;
    spt_init(s, NULL, NULL, NULL);
    if (!spt_bank_load_rom(s, 0, SPT_ROM_EFCOMMON)) { printf("FAIL: efcommon\n"); return 1; }
    u32 ns = s->bank[0].nscripts;
    spt_free(s, NULL);
    for (u32 id = 0; id < ns; id++) {
        for (int as_gen = 0; as_gen < 2; as_gen++) {
            spt_init(s, NULL, NULL, NULL);
            spt_bank_load_rom(s, 0, SPT_ROM_EFCOMMON);
            if (as_gen) {
                SptGen *g = spt_make_generator(s, 0, id);
                if (g) {
                    SptXf *xf = spt_xf_for_gen(s, g, SPT_XF_DEFAULT);
                    if (xf) xf->translate = (Vec3){ 100, 50, 0 };
                    nmade++;
                }
            } else {
                SptPtcl *p = spt_make_script(s, 0, id);
                if (p) {
                    SptXf *xf = spt_xf_for_ptcl(s, p, SPT_XF_DEFAULT);
                    if (xf) xf->translate = (Vec3){ -100, 50, 0 }, xf->rotate.y = 3.14159265F;
                    spt_process(s, p);
                    nmade++;
                }
            }
            u32 f;
            for (f = 0; f < 240 && live_any(s); f++) {
                spt_step(s);
                vfx_dl_reset(&dl);
                spt_draw(s, NULL, &v, &dl);
                if (dl.quads > peak_q) peak_q = dl.quads;
                CHECK(s->nptcl <= SPT_MAX_PTCL && s->ngen <= SPT_MAX_GEN && s->nxf <= SPT_MAX_XF, "pools overrun");
            }
            if (s->peak_ptcl > peak_p) peak_p = s->peak_ptcl;
            if (live_any(s)) {
                // a script still going after 240 frames: run it out by ejecting its generators
                if (!as_gen) printf("  script 0x%02X as a particle: still %u alive after 240 frames\n", id, s->nptcl);
                else printf("  script 0x%02X as a generator: still %u particles, %u generators after 240 frames\n", id, s->nptcl, s->ngen);
                infinite++;
                for (u16 c = s->ghead; c != SPT_NONE;) { u16 n = s->g[c].next; s->g[c].generator_lifetime = 1; c = n; }
                for (u32 k = 0; k < 2000 && live_any(s); k++) spt_step(s);
                CHECK(!s->ngen, "script 0x%02X: generators don't end", id);
            }
            u32 dropped = s->dropped_ptcl + s->dropped_gen + s->dropped_xf;
            CHECK(!dropped, "script 0x%02X: %u dropped (pools full)", id, dropped);
            spt_free(s, NULL);
        }
    }
    printf("efcommon: %u scripts made %u particles/generators; peak %u particles, %u quads in a frame; %u ran past 240 frames\n", ns,
           nmade, peak_p, peak_q, infinite);
    vfx_dl_free(&dl);
    free(s);
    ssb64_rom_close();
    if (fails) { printf("FAIL (%d)\n", fails); return 1; }
    printf("PASS\n");
    return 0;
}
