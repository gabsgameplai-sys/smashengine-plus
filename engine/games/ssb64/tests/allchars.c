// allchars.c — every SSB64 fighter kind's match data, on every VS stage (SKIPs without the ROM).
//
//   ssb64_allchars [ROM]
//
// Claims:
//   - MatchAssets build for each of the 12 kinds with each VS stage (Samus once aborted here: her
//     rolls' figatrees keep a TraI curve between the stream header and the first stream, which a
//     header scan read as stream pointers);
//   - no clip is longer than any animation in the game (a misparsed stream runs to a huge length);
//   - Samus's rolls (EscapeF / EscapeB) move TransN along their TraI curve: their clips have
//     sampled TraX/Y/Z tracks on joint 0 that end away from the origin;
//   - four fighters (every kind across the runs) play 600 ticks of pads that attack, shield and
//     grab without a crash.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_sim.h"
#include "ssb64_game.h"
#include "ssb64_stage.h"
#include "sm_imagepath.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fail++; } } while (0)

static u32 hash32(u32 x)
{
    x ^= x >> 16, x *= 0x7FEB352Du, x ^= x >> 15, x *= 0x846CA68Bu, x ^= x >> 16;
    return x;
}

static void pad(SmPad *p, int port, u32 t)
{
    static const u16 kButtons[] = { 0, SM_PAD_A, SM_PAD_B, SM_PAD_Z, SM_PAD_R, SM_PAD_CU };
    u32 r = hash32((u32)port * 0x9E3779B9u + t / 8);
    memset(p, 0, sizeof *p);
    p->sx = (s8)((s32)(hash32(r) % 255) - 127);
    p->sy = (s8)((s32)(hash32(r + 1) % 255) - 127);
    p->buttons = (t % 8 < 2) ? kButtons[hash32(r + 2) % 6] : 0;
}

int main(int argc, char **argv)
{
    const char *rom = argc > 1 ? argv[1] : SM_IMAGE_SSB64();
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    const s32 nkinds = SM_ARRAY_COUNT(kSSB64Chars);
    for (s32 g = SSB64_GR_CASTLE; g <= SSB64_GR_INISHIE; g++) {
        for (s32 k = 0; k < nkinds; k++) {
            s32 kinds[4] = { k, (k + 1) % nkinds, (k + 4) % nkinds, (k + 7) % nkinds };
            MatchAssets *a = malloc(sizeof *a);
            match_assets_init(a);
            ssb64_match_begin(a);
            s32 chr[4];
            for (int p = 0; p < 4; p++) {
                chr[p] = -1;
                for (int q = 0; q < p; q++) if (kinds[q] == kinds[p]) chr[p] = chr[q];
                if (chr[p] < 0) chr[p] = ssb64_match_add_char(a, kinds[p]);
                CHECK(chr[p] >= 0, "kind %d did not load", (int)kinds[p]);
            }
            CHECK(!ssb64_match_set_stage(a, g, err, sizeof err), "stage %d: %s", (int)g, err);
            ssb64_match_end(a);
            if (s_fail) return 1;

            if (g == SSB64_GR_CASTLE)
                for (u32 c = 1; c < a->nclips; c++)
                    CHECK(!a->clips[c] || a->clips[c]->length < 2000.0F, "kind %d: clip %u runs %.0f frames", (int)k, c,
                          a->clips[c] ? a->clips[c]->length : 0.0F);
            if (g == SSB64_GR_CASTLE && k == 3) {   // nFTKindSamus
                const SSB64Char *sc = (const SSB64Char *)a->chars[chr[0]];
                for (s32 st = 156; st <= 157; st++) {   // EscapeF, EscapeB
                    s32 m = kSSB64StatusMotion[st];
                    const Clip *clip = a->clips[sc->clips[m]];
                    const AnimTrack *tx = anim_find_track(clip, 0, SM_CH_TRA_X), *tz = anim_find_track(clip, 0, SM_CH_TRA_Z);
                    CHECK(tx && tz && tx->form == SM_TRACK_SAMPLED && tz->form == SM_TRACK_SAMPLED,
                          "Samus status %d: no TraI-driven TransN tracks", (int)st);
                    if (tx) CHECK(anim_track_eval(tx, clip->length) != 0.0F, "Samus status %d: TransN never moves", (int)st);
                }
            }

            static Sim sim;
            sim_init(&sim, a, 0, 4);
            SimSlot slots[4];
            for (int p = 0; p < 4; p++) slots[p] = (SimSlot){ (CharId)chr[p], p };
            CHECK(sim_start_match(&sim, slots, 4), "stage %d kind %d: sim_start_match", (int)g, (int)k);
            sim_rules_enable(&sim, 99);
            for (u32 t = 0; t < 600; t++) {
                SmPad pads[4];
                for (int p = 0; p < 4; p++) pad(&pads[p], p + (int)k, t);
                sim_step_pads(&sim, pads, 4);
            }
            match_assets_free(a);
            free(a);
        }
    }
    ssb64_rom_close();
    if (s_fail) return 1;
    printf("ok: %d kinds x %d stages\n", (int)nkinds, (int)(SSB64_GR_INISHIE - SSB64_GR_CASTLE + 1));
    return 0;
}
