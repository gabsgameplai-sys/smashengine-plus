// ssb64_models test — the fighter model import (ssb64_model.h) for the 12 kinds (SKIPs without the ROM).
//
//   ssb64_models [ROM]
//
// Claims:
//   - every joint that starts with model part 0 (its DObjDesc has a list) imports a part with draws: nothing
//     the game draws at spawn is missing. Yoshi's head once was: his parts use the two-list form
//     (FTCommonPart.flags 1) but his head's model parts are one-list ones (FTModelPart.flags 0), and the
//     import read every part's list as a two-list pair;
//   - Yoshi's head imports both of its model parts (0, and 1 his motion scripts set);
//   - a joint's list that draws with vertices the joint before it loaded takes the ones its default part loaded: Kirby's forearms (joints
//     11, 16) take 18 of their 48 from the upper arm's list (10, 15); the shock's skeleton lists decoded after the upper arm once left
//     theirs, and the forearm folded into his body (claim ssb64.model.vertex-cache);
//   - a stage's part is drawn in one layer only, over its first 20 seconds: a material variant's unset DL heads once read as part 0,
//     so Meta Crystal's layer 1 drew layer 0's background crystals a second time, Z-tested, over its crates and girders (claim
//     ssb64.stage.variant-heads).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ssb64_game.h"
#include "ssb64_model.h"
#include "ssb64_rom.h"
#include "ssb64_stage.h"
#include "sm_imagepath.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fail++; } } while (0)

int main(int argc, char **argv)
{
    const char *rom = argc > 1 ? argv[1] : SM_IMAGE_SSB64();
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    enum { YOSHI = 6, YOSHI_HEAD = 7, KIRBY = 8 };
    for (s32 k = 0; k < 12; k++) {
        SSB64FighterModel *m = malloc(sizeof *m);
        if (!ssb64_fighter_model_load(m, k, 0, err, sizeof err)) {
            CHECK(0, "kind %d: %s", (int)k, err);
            free(m);
            continue;
        }
        for (int j = SSB64_JOINT_COMMON; j < m->skel.njoints && j < SSB64_JOINTS; j++)
            CHECK(m->default_mp[j] != 0 || m->part[j][0][0] >= 0, "kind %d joint %d: model part 0 imported nothing", (int)k, j);
        if (k == KIRBY)
            for (int arm = 0; arm < 2; arm++) {
                const int up = arm ? 15 : 10, fore = up + 1;
                const s32 pu = m->part[up][0][0], pf = m->part[fore][0][0];
                CHECK(pu >= 0 && pf >= 0, "Kirby's arm %d: no parts", up);
                if (pu < 0 || pf < 0) continue;
                u32 shared = 0, stray = 0;
                const RmPart *f = &m->rm.p[pf], *u = &m->rm.p[pu];
                for (u32 q = 0; q < f->ndraws; q++) {
                    const RmDraw *fd = &m->rm.d[f->first_draw + q];
                    for (u32 v = fd->first; v < fd->first + fd->count; v++) {
                        const RmVertex *fv = &m->rm.v[v];
                        if (fv->bone != up) continue;
                        shared++;
                        bool found = false;
                        for (u32 r = 0; r < u->ndraws && !found; r++) {
                            const RmDraw *ud = &m->rm.d[u->first_draw + r];
                            for (u32 w = ud->first; w < ud->first + ud->count && !found; w++)
                                found = !memcmp(m->rm.v[w].pos, fv->pos, sizeof fv->pos);
                        }
                        stray += !found;
                    }
                }
                CHECK(shared > 0 && stray == 0, "Kirby's forearm %d: %u of %u upper-arm vertices aren't the upper arm's", fore, stray, shared);
            }
        if (k == YOSHI)
            for (int mp = 0; mp < 2; mp++)
                CHECK(m->part[YOSHI_HEAD][mp][0] >= 0, "Yoshi's head: model part %d imported nothing", mp);
        ssb64_fighter_model_free(m);
        free(m);
    }
    static const s32 kStages[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, SSB64_GR_METAL };
    for (u32 si = 0; si < sizeof kStages / sizeof kStages[0]; si++) {
        SSB64StageModel *sm = malloc(sizeof *sm);
        if (!ssb64_stage_model_load(sm, kStages[si], err, sizeof err)) {
            CHECK(0, "stage %d: %s", (int)kStages[si], err);
            free(sm);
            continue;
        }
        static s8 layer_of[65536];
        memset(layer_of, -1, sizeof layer_of);
        int bad = 0;
        for (u32 f = 0; f < 1200 && !bad; f += 7) {
            const SSB64StageFrame *fr = ssb64_stage_eval(sm, f);
            for (int L = 0; fr && L < SSB64_STAGE_GROUPS && !bad; L++)
                for (u32 k = 0; k < fr->nparts[L] && !bad; k++) {
                    const u32 p = fr->parts[L][k] & 0xFFFF;
                    if (layer_of[p] < 0) layer_of[p] = (s8)L;
                    else if (layer_of[p] != L) {
                        CHECK(0, "stage %d frame %u: part %u drawn in layers %d and %d", (int)kStages[si], f, p, layer_of[p], L);
                        bad = 1;
                    }
                }
        }
        ssb64_stage_model_free(sm);
        free(sm);
    }
    printf("%s (%d failures)\n", s_fail ? "FAIL" : "PASS", s_fail);
    return s_fail ? 1 : 0;
}
