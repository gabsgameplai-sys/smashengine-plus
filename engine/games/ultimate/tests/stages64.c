// ultimate_stages64 — the SSB64 / Melee stages Ultimate has (PB-U-STG64, research/ultimate/stages.md) on the user's data.arc: each LVD's
// collision counts, bounds, spawns, ledges, blast zone, and the moving parts the stage's clips give (the dynamic collisions' frames in the
// match's data arena). Numbers are the game's files' (ultimatetool stage ID LVD) and the moving plates' heights are the emulator's
// (tests/ultimate/stage_jungle64_mario.txt, Kongo Jungle's plate 2 at ticks 900 .. 906: 20.914 .. 21.326 on a fighter standing on it).
// SKIPs (77) without data.arc or ultx.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_be.h"
#include "sm_cache.h"
#include "sm_data.h"
#include "sm_imagepath.h"
#include "ult_fs.h"
#include "ult_stage.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: %s: ", __FILE__, __LINE__, #c); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

typedef struct Want {
    const char *id;
    u32 ncoll, nseg, nledge, ndynamic, nspawn, nrespawn;
    u32 animated;            // dynamic collisions that follow a clip
    f32 blast_l, blast_r, blast_t, blast_b;
} Want;

static const Want kWant[] = {
    { "castle64", 5, 36, 4, 4, 8, 8, 3, -260.0F, 260.0F, 200.0F, -130.0F },
    { "jungle64", 5, 11, 2, 2, 8, 8, 2, -230.0F, 230.0F, 190.0F, -140.0F },
    { "hyrule64", 5, 14, 2, 0, 8, 8, 0, -324.989F, 325.122F, 280.0F, -139.997F },
    { "happytree", 9, 20, 2, 3, 8, 8, 0, -244.75F, 345.0F, 199.7F, -129.7F },
    { "saffron", 6, 27, 6, 2, 8, 8, 2, -280.0F, 280.0F, 140.0F, -150.0F },
    { "mk64", 8, 33, 2, 2, 8, 8, 0, -210.0F, 210.0F, 189.699F, -101.681F },
    { "fountain", 4, 33, 2, 2, 8, 8, 0, -240.0F, 240.0F, 192.0F, -140.0F },
    { "kongofalls", 8, 68, 8, 7, 8, 8, 0, -195.0F, 210.0F, 185.0F, -125.0F },
};

static bool near(f32 a, f32 b, f32 tol) { return fabsf(a - b) <= tol; }

// the object's frame f in the blob (ult_stage_dyn.c's layout: header 16, per object {obj, nframes, phase, 0} then 24 bytes a frame)
static bool frame_offset(const DataArena *ar, u32 word, u32 obj, u32 f, f32 *x, f32 *y)
{
    const u8 *p = data_ptr(ar, word);
    u32 n = be_u32(p + 4), at = 16;
    for (u32 i = 0; i < n; i++) {
        u32 o = be_u32(p + at), nf = be_u32(p + at + 4);
        if (o == obj) {
            const u8 *q = p + at + 16 + (size_t)(f % (nf - 1)) * 24;
            *x = be_f32(q + 16), *y = be_f32(q + 20);
            return true;
        }
        at += 16 + nf * 24;
    }
    return false;
}

int main(void)
{
    char err[256];
    UltFs *fs = ult_fs_open(SM_IMAGE_ULT(), sm_cache_default_dir(0, "ultimate/arc"), err, sizeof err);
    if (!fs) {
        printf("SKIP ultimate_stages64: %s\n", err);
        return 77;
    }
    u32 n0;
    u8 *probe = ult_fs_read(fs, "stage/mario_castle64/normal/param/peachcastle64_f00.lvd", &n0);
    if (!probe) {
        printf("SKIP ultimate_stages64: no stage data\n");
        ult_fs_close(fs);
        return 77;
    }
    free(probe);
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWant); i++) {
        const Want *w = &kWant[i];
        const UltStageDef *def = ult_stage_def(w->id);
        CHECK(def != NULL, "%s: not in kUltLegalStages", w->id);
        if (!def) continue;
        Stage st;
        UltStageInfo in;
        bool ok = ult_stage_load(fs, def, NULL, &st, &in);
        CHECK(ok, "%s: LVD does not load (%s)", w->id, in.path);
        if (!ok) continue;
        CHECK(in.version == 13, "%s: LVD v%u", w->id, in.version);
        CHECK(in.ncollisions == w->ncoll && in.nsegments == w->nseg, "%s: %u collisions %u segments", w->id, in.ncollisions, in.nsegments);
        CHECK(in.nledges == w->nledge && in.cliff_mismatch == 0, "%s: %u ledges, %u cliffs off", w->id, in.nledges, in.cliff_mismatch);
        CHECK(in.dynamic_collisions == w->ndynamic, "%s: %u dynamic collisions", w->id, in.dynamic_collisions);
        CHECK(in.nspawns == w->nspawn && in.nrespawns == w->nrespawn, "%s: %u spawns %u respawns", w->id, in.nspawns, in.nrespawns);
        CHECK(near(st.blast.left, w->blast_l, 0.01F) && near(st.blast.right, w->blast_r, 0.01F) && near(st.blast.top, w->blast_t, 0.01F) &&
                  near(st.blast.bottom, w->blast_b, 0.01F),
              "%s: blast zone l %g r %g t %g b %g", w->id, (double)st.blast.left, (double)st.blast.right, (double)st.blast.top, (double)st.blast.bottom);
        CHECK(st.camera.right > st.camera.left && st.camera.top > st.camera.bottom, "%s: camera", w->id);
        DataArena ar;
        u32 word = 0;
        bool moving = ult_stage_dyn_build(fs, def, &in, &st, &ar, &word);
        CHECK(in.dyn_animated == w->animated, "%s: %u animated dynamic collisions", w->id, in.dyn_animated);
        CHECK(moving == (w->animated > 0), "%s: motion table %d", w->id, (int)moving);
        if (moving && !strcmp(w->id, "jungle64")) {
            // plate 2 (object 4): the height gained from tick 900 to 906 (the game: 20.914 -> 21.326 under a fighter standing on it)
            // The game's heights under the fighter, trace ticks 900 .. 906: 20.914 20.965 21.022 21.087 21.158 21.237 21.326             // added: the plate's offset y; the fighter stands 0.01 above the floor). The clip has that run of rises somewhere in its loop (the match tick it falls on is the harness's).
            static const f32 kGame[7] = { 20.914F, 20.965F, 21.022F, 21.087F, 21.158F, 21.237F, 21.326F };
            bool found = false;
            for (u32 f = 0; f < 3000 && !found; f++) {
                bool all = true;
                for (u32 k = 0; k < 7 && all; k++) {
                    f32 x, y;
                    all = frame_offset(&ar, word, 4, f + k, &x, &y) && near(y + 1.4939F + 0.01F, kGame[k], 0.004F);
                }
                found = all;
            }
            CHECK(found, "jungle64: no run of plate 2 heights equals the game's 20.914 .. 21.326");
            // the plates move over the loop (their heights differ between ticks 0 and 300)
            f32 xa, ya, xb, yb;
            if (frame_offset(&ar, word, 3, 0, &xa, &ya) && frame_offset(&ar, word, 3, 300, &xb, &yb)) CHECK(!near(ya, yb, 0.05F) || !near(xa, xb, 0.05F), "jungle64: plate 1 never moves");
        }
        if (moving) data_arena_free(&ar);
        // the rest placement of the dynamic collisions without a clip (claim ult.stage.dyn-rest-offset): Fountain of Dreams' floors stand at x -/+48.5, top 25.01
        if (!strcmp(w->id, "fountain")) {
            s32 at_left = 0, at_right = 0;
            for (s32 o = 0; o < st.nobjects; o++) {
                if (near(st.objects[o].offset.x, -48.5F, 0.2F) && near(st.objects[o].offset.y, 25.0F, 0.2F)) at_left++;
                if (near(st.objects[o].offset.x, 48.5F, 0.2F) && near(st.objects[o].offset.y, 25.0F, 0.2F)) at_right++;
            }
            CHECK(at_left == 1 && at_right == 1, "fountain: floors at the left %d / right %d", at_left, at_right);
        }
        ult_stage_free(&st);
    }
    ult_fs_close(fs);
    if (!s_fail) printf("ultimate_stages64: %u stages ok\n", (u32)SM_ARRAY_COUNT(kWant));
    return s_fail != 0;
}
