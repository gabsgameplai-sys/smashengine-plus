// ultimate_stage_forms — every stage's Battlefield and Omega form loads and has the collision its rule gives
// (research/ultimate/stage_forms.md; claims ult.stage.form-battle, ult.stage.form-end): needs the game's data (SKIPs without it,
// returns 77), and FAILS when a form is missing or its numbers are off:
//   <id>:battle  the stage's battle LVD (Battlefield's own for the stages with no battle folder; Small Battlefield keeps
//                its two platforms and a 180 blast top): three drop-through platforms at
//                y 24.119 / 47.189 / 24.119 over a main body with two ledges, 8 spawns, blast -240 / 240 / 192 / -140
//   <id>:end     the shared Omega build: the main body alone (no platform), end_common's 8 spawns and blast zone
//                -240 / 240 / 180 / -140, camera -180 / 180 / 130 / -60
//   a stage's own form id and its plain id: "fd" is the Omega form of "fd:end", "battlefield:battle" is "battlefield"
//
//   build/ultimate_stage_forms
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "sm_cache.h"
#include "sm_imagepath.h"
#include "sm_stage.h"
#include "ult_game.h"
#include "ult_stage.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: %s: ", __FILE__, __LINE__, #c); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

typedef struct Shape {
    int nlines, nledge_l, nledge_r, npass, nfloor, nspawn, nrespawn;
    f32 floor_l, floor_r, top_y;   // the non-pass floors' x extent, the highest pass floor
    bool ok;
    Stage st;
} Shape;

static Shape load(const char *id)
{
    Shape s;
    memset(&s, 0, sizeof s);
    MatchAssets a;
    char err[256] = "";
    match_assets_init(&a);
    if (ult_match_begin(&a, err, sizeof err) || ult_match_set_stage(&a, id, err, sizeof err)) {
        printf("FAIL %s: %s\n", id, err);
        s_fail++;
        match_assets_free(&a);
        return s;
    }
    const Stage *st = &a.stage;
    s.nlines = st->nlines;
    s.floor_l = 1e9F, s.floor_r = -1e9F, s.top_y = -1e9F;
    for (s32 i = 0; i < st->nlines; i++) {
        const u32 fl = stage_line_surf(st, i, 0)->flags;
        s.nledge_l += !!(fl & SM_SURF_LEDGE_L), s.nledge_r += !!(fl & SM_SURF_LEDGE_R);
        if (st->lines[i].kind != SM_LINE_FLOOR) continue;
        const Vec2 p0 = stage_line_p0(st, i), p1 = stage_line_p1(st, i);
        if (fl & SM_SURF_PASS) {
            s.npass++;
            if (p0.y > s.top_y) s.top_y = p0.y;
        } else {
            s.nfloor++;
            if (p0.x < s.floor_l) s.floor_l = p0.x;
            if (p1.x > s.floor_r) s.floor_r = p1.x;
        }
    }
    for (s32 k = 0; k < st->npoints; k++) {
        s.nspawn += st->points[k].kind == SM_POINT_SPAWN;
        s.nrespawn += st->points[k].kind == SM_POINT_RESPAWN;
    }
    s.st = *st;   // (the bounds and zones only; the arrays are freed with the match)
    s.st.verts = NULL, s.st.lines = NULL, s.st.points = NULL, s.st.objects = NULL;
    s.ok = true;
    match_assets_free(&a);
    return s;
}

static bool near(f32 a, f32 b, f32 tol) { return fabsf(a - b) <= tol; }

int main(void)
{
    char err[256];
    if (ult_open(SM_IMAGE_ULT(), sm_cache_default_dir(0, "ultimate/arc"), sm_cache_default_dir(1, "ultimate/labels"), err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 77;
    }
    int forms = 0;
    for (int i = 0; i < kUltNumLegalStages; i++) {
        const UltStageDef *d = &kUltLegalStages[i];
        for (int f = 0; f < 2; f++) {
            char id[64];
            snprintf(id, sizeof id, "%s:%s", d->id, f ? "end" : "battle");
            Shape s = load(id);
            if (!s.ok) continue;
            forms++;
            const Stage *st = &s.st;
            CHECK(ult_stage_def(id) == d, "%s: ult_stage_def", id);
            CHECK(s.nledge_l == 1 && s.nledge_r == 1, "%s: ledges %d / %d", id, s.nledge_l, s.nledge_r);
            CHECK(s.nspawn == 8 && s.nrespawn == 8, "%s: spawns %d respawns %d", id, s.nspawn, s.nrespawn);
            CHECK(near(s.floor_l, -79.9856F, 0.05F) && near(s.floor_r, 79.9893F, 0.05F), "%s: floor x %.3f .. %.3f", id, (double)s.floor_l, (double)s.floor_r);
            CHECK(near(st->blast.left, -240, 0.01F) && near(st->blast.right, 240, 0.01F) && near(st->blast.bottom, -140, 0.01F), "%s: blast %g %g %g %g", id, (double)st->blast.left,
                  (double)st->blast.right, (double)st->blast.top, (double)st->blast.bottom);
            if (f) {   // Omega: the body alone under end_common's zones
                CHECK(s.npass == 0 && s.nfloor >= 3, "%s: %d platform lines, %d floor lines", id, s.npass, s.nfloor);
                CHECK(near(st->blast.top, 180, 0.01F), "%s: blast top %g", id, (double)st->blast.top);
                CHECK(near(st->camera.left, -180, 0.01F) && near(st->camera.right, 180, 0.01F) && near(st->camera.top, 130, 0.01F) && near(st->camera.bottom, -60, 0.01F), "%s: camera %g %g %g %g", id,
                      (double)st->camera.left, (double)st->camera.right, (double)st->camera.top, (double)st->camera.bottom);
            } else {   // Battlefield: three platforms
                const bool small = !strcmp(d->id, "battlefield_s");   // Small Battlefield keeps its own shape: two platforms, one level
                CHECK(s.npass == (small ? 2 : 3) && near(s.top_y, small ? 24.119F : 47.189F, 0.01F), "%s: %d platforms, top y %.3f", id, s.npass, (double)s.top_y);
                CHECK(near(st->blast.top, small ? 180 : 192, 0.01F), "%s: blast top %g", id, (double)st->blast.top);
                // the shared body's 141 lines (140 for Small Battlefield); Peach's Castle 64 and Fountain of Dreams have their own body: two more
                // floor segments over the same extent (claim ult.stage.form-battle2; research/ultimate/stage_forms.md section 8)
                const bool own = !strcmp(d->id, "castle64") || !strcmp(d->id, "fountain");
                CHECK(s.nlines == (small ? 140 : own ? 143 : 141) && s.nfloor == (own ? 37 : 35), "%s: %d lines, %d floor lines", id, s.nlines, s.nfloor);
                CHECK(near(st->camera.left, -170, 0.01F) && near(st->camera.right, 170, 0.01F) && near(st->camera.top, 130, 0.01F) && near(st->camera.bottom, -80, 0.01F), "%s: camera %g %g %g %g", id,
                      (double)st->camera.left, (double)st->camera.right, (double)st->camera.top, (double)st->camera.bottom);
            }
        }
    }
    // the plain ids still build what they always did
    Shape fd = load("fd"), fdend = load("fd:end"), bf = load("battlefield"), bfb = load("battlefield:battle");
    CHECK(fd.ok && fdend.ok && fd.nlines == fdend.nlines && fd.npass == 0, "fd is its own Omega form (%d / %d lines)", fd.nlines, fdend.nlines);
    CHECK(bf.ok && bfb.ok && bf.nlines == bfb.nlines && bf.npass == 3, "battlefield is its own Battlefield form (%d / %d lines)", bf.nlines, bfb.nlines);
    char base[48];
    CHECK(ult_stage_form("kalos:battle", base, sizeof base) == ULT_FORM_BATTLE && !strcmp(base, "kalos"), "form parse (battle)");
    CHECK(ult_stage_form("kalos:end", base, sizeof base) == ULT_FORM_END && !strcmp(base, "kalos"), "form parse (end)");
    CHECK(ult_stage_form("kalos", base, sizeof base) == ULT_FORM_NORMAL && !strcmp(base, "kalos"), "form parse (plain)");
    CHECK(forms == kUltNumLegalStages * 2, "%d forms loaded of %d", forms, kUltNumLegalStages * 2);
    printf("%d forms checked, %d failures\n", forms, s_fail);
    return s_fail ? 1 : 0;
}
