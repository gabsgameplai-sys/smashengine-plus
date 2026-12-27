// omega — Smash 4's Omega forms (stage/end/<Name>, claim sm4sh.stage.omega-forms) on the user's image: every form's collision
// loads through sm4sh_stage_load("end/<Name>") with the counts, bounds, spawns, ledges, blast zone and camera the data holds
// (the table is the survey in research/sm4sh/stages.md, read off the .lvd files). A stage/end folder that has a collision
// but no row here fails the test (a new form must be added), and so does a row whose form is missing. XMarioPast ships
// without a collision and is the one folder that must not load.
//
//   sm4sh_omega [--wua IMAGE]
// SKIPs (77) without the image.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "sm4sh_fs.h"
#include "sm4sh_game.h"
#include "sm4sh_stage.h"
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

typedef struct Row {
    const char *name;
    s32 nlines, nfloors, ledge_l, ledge_r, ncliffs, nspawns, nrespawns;
    f32 top, bottom, left, right;   // the highest floor, the lowest vertex, the x extent
    f32 spawn0x, spawn0y;
    f32 blast[4], camera[4];        // l, r, t, b
} Row;

// name, segments, floor segments, ledge-bit segments (left, right), cliffs, spawns, respawns, then the numbers above.
static const Row kRows[] = {
    { "Gw3", 10, 3, 1, 1, 2, 8, 8, 0.000f, -27.511f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "PunchOut", 9, 3, 1, 1, 2, 4, 4, 0.540f, -215.000f, -86.900f, 86.900f, -60.000f, 0.640f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "Miiverse", 8, 3, 1, 1, 2, 4, 4, 0.000f, -16.150f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "64Jungle", 6, 3, 1, 1, 2, 8, 8, 0.000f, -27.000f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "Angeland", 10, 3, 1, 1, 2, 8, 8, -0.160f, -33.643f, -86.900f, 86.900f, -60.000f, -0.160f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "Assault", 14, 3, 1, 1, 2, 8, 8, 0.000f, -43.531f, -86.900f, 86.900f, -60.000f, 0.817f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "BattleField_f", 14, 3, 1, 1, 2, 8, 8, 0.749f, -49.251f, -86.900f, 86.900f, -60.000f, 0.749f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "Cave", 15, 4, 1, 1, 2, 8, 8, 0.000f, -86.308f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "Colloseum_f", 17, 3, 1, 1, 2, 4, 4, -0.250f, -215.000f, -86.900f, 86.900f, -60.000f, -0.250f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "DKReturns", 17, 3, 1, 1, 2, 8, 8, 0.640f, -215.000f, -86.900f, 86.900f, -60.000f, 0.640f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "DuckHunt", 5, 3, 1, 1, 2, 8, 8, 0.640f, -215.000f, -86.900f, 86.900f, -60.000f, 0.640f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "DxOnett", 5, 3, 1, 1, 2, 8, 8, 0.600f, -215.000f, -86.900f, 86.900f, -60.000f, 0.600f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "DxShrine", 17, 3, 1, 1, 2, 8, 8, 0.640f, -56.501f, -86.900f, 86.900f, -60.000f, 0.640f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "DxYorster", 5, 3, 1, 1, 2, 8, 8, 0.000f, -215.000f, -86.900f, 86.900f, -60.000f, 0.640f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "Galaxy", 17, 7, 1, 1, 2, 8, 8, 0.000f, -90.855f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "Gamer", 5, 3, 1, 1, 2, 8, 8, 0.510f, -215.000f, -86.900f, 86.900f, -60.000f, 0.510f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "Hyrule64_f", 9, 3, 1, 1, 2, 8, 8, 0.000f, -254.142f, -86.910f, 86.880f, -60.000f, 0.749f, { -240.000f, 240.000f, 179.291f, -115.707f }, { -180.000f, 180.000f, 129.292f, -60.708f } },
    { "Kalos", 9, 3, 1, 1, 2, 8, 8, 0.731f, -215.000f, -86.900f, 86.900f, -60.000f, 0.731f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "MarioKart", 8, 3, 1, 1, 2, 4, 4, 0.000f, -20.702f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "MarioMaker_f", 14, 3, 1, 1, 2, 8, 8, -0.000f, -49.251f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "MarioU", 11, 3, 1, 1, 2, 8, 8, 0.000f, -215.000f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "Metroid", 25, 7, 1, 1, 2, 8, 8, 0.000f, -215.000f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "Midgar_f", 16, 3, 1, 1, 2, 8, 8, 0.111f, -50.229f, -86.876f, 86.876f, -60.000f, 0.749f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "Pacland", 11, 3, 1, 1, 2, 8, 8, 0.000f, -215.000f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "PeachCastle64_f", 12, 3, 1, 1, 2, 8, 8, 0.000f, -47.752f, -86.903f, 86.901f, -60.000f, 0.749f, { -239.860f, 240.373f, 179.982f, -115.320f }, { -180.003f, 179.373f, 129.925f, -59.887f } },
    { "PikminU", 14, 3, 1, 1, 2, 8, 8, 0.000f, -237.500f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "Pilotwings", 8, 3, 1, 1, 2, 8, 8, 0.000f, -17.936f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "PunchOut2", 9, 3, 1, 1, 2, 4, 4, 0.540f, -215.000f, -86.900f, 86.900f, -60.000f, 0.640f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "Pupupuland64_f", 8, 3, 1, 1, 2, 8, 8, 0.042f, -35.924f, -86.900f, 86.900f, -60.000f, 0.640f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "Skyward", 8, 3, 1, 1, 2, 4, 4, 0.640f, -22.290f, -86.900f, 86.900f, -60.000f, 0.640f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "StreetFighter_f", 11, 3, 1, 1, 2, 8, 8, 0.640f, -215.000f, -86.876f, 86.876f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "Umbra_f", 10, 3, 1, 1, 2, 8, 8, 0.750f, -30.134f, -86.900f, 86.900f, -60.000f, 0.749f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "Village2", 8, 3, 1, 1, 2, 8, 8, 0.640f, -20.393f, -86.900f, 86.900f, -60.000f, 0.640f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "WiiFit", 5, 3, 1, 1, 2, 8, 8, 0.000f, -215.000f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "Wily", 5, 3, 1, 1, 2, 8, 8, 0.000f, -215.000f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "Windyhill", 9, 3, 1, 1, 2, 8, 8, 0.640f, -215.000f, -86.900f, 86.900f, -60.000f, 0.640f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "Wrecking", 5, 3, 1, 1, 2, 8, 8, 0.000f, -215.000f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "Wufu", 12, 3, 1, 1, 2, 4, 4, 0.000f, -22.285f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "XDolpic", 8, 3, 1, 1, 2, 8, 8, 0.000f, -16.882f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "XDonkey", 8, 3, 1, 1, 2, 8, 8, 0.000f, -33.715f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "XEmblem", 11, 3, 1, 1, 2, 8, 8, 0.640f, -215.000f, -86.900f, 86.900f, -60.000f, 0.640f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "XFzero", 14, 3, 1, 1, 2, 8, 8, 0.000f, -36.324f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "XHalberd", 12, 3, 1, 1, 2, 8, 8, -0.068f, -22.257f, -86.900f, 86.900f, -60.000f, -0.068f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "XKart", 8, 3, 1, 1, 2, 8, 8, 0.000f, -16.873f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "XMansion", 27, 3, 1, 1, 2, 8, 8, 0.640f, -405.565f, -86.900f, 86.900f, -60.000f, 0.640f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "XNorfair", 12, 3, 1, 1, 2, 8, 8, 0.000f, -43.284f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "XOldin", 15, 3, 1, 1, 2, 8, 8, 0.000f, -215.000f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "XPalutena", 10, 3, 1, 1, 2, 8, 8, 0.000f, -35.277f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "XPirates_f", 11, 3, 1, 1, 2, 8, 8, 0.000f, -31.785f, -86.900f, 86.900f, -60.000f, 0.033f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "XStadium", 13, 3, 1, 1, 2, 8, 8, 0.817f, -215.000f, -86.900f, 86.900f, -60.000f, 0.817f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "XStarfox", 8, 3, 1, 1, 2, 8, 8, 0.640f, -27.019f, -86.900f, 86.900f, -60.000f, 0.640f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "XVillage", 8, 3, 1, 1, 2, 8, 8, 0.000f, -17.337f, -86.900f, 86.900f, -60.000f, 0.640f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "XenoBlade", 22, 3, 1, 1, 2, 8, 8, 0.000f, -247.610f, -87.275f, 87.275f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
    { "YoshiU", 21, 3, 1, 1, 2, 8, 8, 0.000f, -215.000f, -86.900f, 86.900f, -60.000f, 0.000f, { -240.000f, 240.000f, 180.000f, -115.000f }, { -180.000f, 180.000f, 130.000f, -60.000f } },
};
#define NROWS ((s32)(sizeof kRows / sizeof *kRows))

static bool near(f32 a, f32 b) { return fabsf(a - b) < 0.01F; }

static void check_row(Sm4shFs *fs, const Row *r)
{
    char folder[96];
    snprintf(folder, sizeof folder, "end/%s", r->name);
    Stage st;
    Sm4shStageInfo info;
    if (!sm4sh_stage_load(fs, folder, &st, &info)) {
        CHECK(false, "%s: collision doesn't load (%s)", r->name, info.path);
        return;
    }
    s32 nfloors = 0, ll = 0, lr = 0;
    f32 top = -1e9F, bottom = 1e9F, left = 1e9F, right = -1e9F;
    for (s32 i = 0; i < st.nlines; i++) {
        const StageLine *l = &st.lines[i];
        const StageVertex *v = &st.verts[l->v0];
        ll += (v->flags & SM_SURF_LEDGE_L) != 0;
        lr += (v->flags & SM_SURF_LEDGE_R) != 0;
        for (s32 k = 0; k < 2; k++) {
            Vec2 p = v[k].pos;
            if (l->kind == SM_LINE_FLOOR && p.y > top) top = p.y;
            if (p.y < bottom) bottom = p.y;
            if (p.x < left) left = p.x;
            if (p.x > right) right = p.x;
        }
        nfloors += l->kind == SM_LINE_FLOOR;
    }
    CHECK(st.nlines == r->nlines, "%s: %d segments, want %d", r->name, (int)st.nlines, (int)r->nlines);
    CHECK(nfloors == r->nfloors, "%s: %d floors, want %d", r->name, (int)nfloors, (int)r->nfloors);
    CHECK(ll == r->ledge_l && lr == r->ledge_r, "%s: ledge bits %d/%d, want %d/%d", r->name, (int)ll, (int)lr, (int)r->ledge_l, (int)r->ledge_r);
    CHECK((s32)info.ncliffs == r->ncliffs && !info.cliff_mismatch, "%s: %u cliffs (%u mismatched), want %d", r->name, (unsigned)info.ncliffs,
          (unsigned)info.cliff_mismatch, (int)r->ncliffs);
    CHECK((s32)info.nspawns == r->nspawns && (s32)info.nrespawns == r->nrespawns, "%s: %u spawns %u respawns, want %d %d", r->name,
          (unsigned)info.nspawns, (unsigned)info.nrespawns, (int)r->nspawns, (int)r->nrespawns);
    CHECK(near(top, r->top) && near(bottom, r->bottom) && near(left, r->left) && near(right, r->right),
          "%s: top %.2f bottom %.2f x %.2f..%.2f, want %.2f %.2f %.2f..%.2f", r->name, (double)top, (double)bottom, (double)left, (double)right,
          (double)r->top, (double)r->bottom, (double)r->left, (double)r->right);
    CHECK(info.have_blast && info.have_camera, "%s: blast zone %d camera %d", r->name, (int)info.have_blast, (int)info.have_camera);
    CHECK(near(st.blast.left, r->blast[0]) && near(st.blast.right, r->blast[1]) && near(st.blast.top, r->blast[2]) && near(st.blast.bottom, r->blast[3]),
          "%s: blast %.2f %.2f %.2f %.2f", r->name, (double)st.blast.left, (double)st.blast.right, (double)st.blast.top, (double)st.blast.bottom);
    CHECK(near(st.camera.left, r->camera[0]) && near(st.camera.right, r->camera[1]) && near(st.camera.top, r->camera[2]) && near(st.camera.bottom, r->camera[3]),
          "%s: camera %.2f %.2f %.2f %.2f", r->name, (double)st.camera.left, (double)st.camera.right, (double)st.camera.top, (double)st.camera.bottom);
    bool sp0 = false;
    s32 spawns = 0;
    for (s32 i = 0; i < st.npoints; i++) {
        const StagePoint *p = &st.points[i];
        if (p->kind == SM_POINT_SPAWN) {
            spawns |= 1 << p->index;
            if (p->index == 0) sp0 = near(p->pos.x, r->spawn0x) && near(p->pos.y, r->spawn0y);
        }
    }
    CHECK(sp0, "%s: spawn 0 is not at (%.2f, %.2f)", r->name, (double)r->spawn0x, (double)r->spawn0y);
    CHECK((spawns & 15) == 15, "%s: spawns 0..3 are %x", r->name, (unsigned)spawns);
    CHECK(!info.bound_collisions, "%s: %u moving collisions (an Omega form has none)", r->name, (unsigned)info.bound_collisions);
    sm4sh_stage_free(&st);
}

typedef struct Seen { char name[64]; bool lvd; } Seen;
typedef struct Scan { Seen s[96]; int n; } Scan;

static void scan(const char *path, u32 size, u32 flags, void *user)
{
    (void)size, (void)flags;
    Scan *sc = user;
    if (strncmp(path, "stage/end/", 10)) return;
    const char *rest = path + 10, *sl = strchr(rest, '/');
    if (!sl) return;
    char name[64];
    snprintf(name, sizeof name, "%.*s", (int)(sl - rest), rest);
    int k = 0;
    while (k < sc->n && strcmp(sc->s[k].name, name)) k++;
    if (k == sc->n) {
        if (sc->n == 96) return;
        snprintf(sc->s[sc->n].name, sizeof sc->s[0].name, "%s", name);
        sc->s[sc->n++].lvd = false;
    }
    size_t l = strlen(path);
    if (strstr(sl, "/param/") && l > 4 && !strcmp(path + l - 4, ".lvd")) sc->s[k].lvd = true;
}

int main(int argc, char **argv)
{
    const char *img = SM_IMAGE_SM4SH();
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--wua") && i + 1 < argc) img = argv[++i];
    char err[256];
    if (sm4sh_open(img, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 77;
    }
    Sm4shFs *fs = sm4sh_loader_fs();
    CHECK(fs != NULL, "no archive");
    if (!fs) return 1;
    for (s32 i = 0; i < NROWS; i++) check_row(fs, &kRows[i]);
    // every folder of stage/end with a collision has a row; the ones without load nothing
    static Scan sc;
    sm4sh_fs_walk_prefix(fs, "stage/end/", scan, &sc);
    CHECK(sc.n >= NROWS, "stage/end lists %d folders, the table has %d", sc.n, (int)NROWS);
    int with = 0;
    for (int i = 0; i < sc.n; i++) {
        bool row = false;
        for (s32 k = 0; k < NROWS; k++) row |= !strcmp(sc.s[i].name, kRows[k].name);
        with += sc.s[i].lvd;
        CHECK(row == sc.s[i].lvd, "stage/end/%s: %s a collision, %s a row in this test", sc.s[i].name, sc.s[i].lvd ? "has" : "has no",
              row ? "has" : "has no");
        if (!sc.s[i].lvd) {
            char folder[96];
            Stage st;
            snprintf(folder, sizeof folder, "end/%s", sc.s[i].name);
            CHECK(!sm4sh_stage_load(fs, folder, &st, NULL), "%s: loads without a collision file?", folder);
        }
    }
    printf("omega: %d folders in stage/end, %d with a collision, %d rows checked, %d failures\n", sc.n, with, (int)NROWS, s_fail);
    return s_fail ? 1 : 0;
}
