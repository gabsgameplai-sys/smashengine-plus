// stage_normal — Smash 4's normal-form stages with moving parts (PB-S4-STG2; research/sm4sh/stages.md "stage_normal") on the
// user's image: the collision as sm4sh_stage_load places it (counts, ledges, spawns, blast zone, camera, bounds), the moving
// parts at a few ticks (sm4sh_stage_dyn.c), and a match on the stage: two fighters standing through 900 ticks, a restore and
// resimulation every 37 ticks that must give the same checksum, and a fighter set down on each moving floor riding it.
//
//   sm4sh_stage_normal FOLDER [--wua IMAGE] [--print]
// SKIPs (77) without the image. --print writes the numbers the table holds (to regenerate a row).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_fs.h"
#include "sm4sh_game.h"
#include "sm4sh_stage.h"
#include "sm4sh_weapon.h"
#include "sm_env.h"
#include "sm_imagepath.h"
#include "sm_sim.h"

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

typedef struct Plate { s32 object; s32 tick; f32 x, y; } Plate;
typedef struct Row {
    const char *folder;
    s32 ncols, nsegs, nfloors, npass, ledge_l, ledge_r, nspawns, nrespawns, nmoving, unknown_bits;
    f32 spawn0x, spawn0y;
    f32 bounds[4], blast[4], camera[4];   // l, r, t, b
    Plate plate[4];                       // a moving object's offset at a tick (object -1: none)
} Row;

// From the .lvd files (sm4shtool stage <Folder>) placed by their start points; the plates' offsets from their clips
// (dyr_MovePlate_01 / 02).
static const Row kRows[] = {
    { "Midgar_f", 10, 31, 10, 4, 2, 2, 8, 8, 0, 7, -50.0F, 28.04F, { -86.88F, 86.88F, 50.86F, -50.23F }, { -250.0F, 250.0F, 192.43F, -154.07F },
      { -162.3F, 177.7F, 128.77F, -91.73F }, { { -1, 0, 0, 0 }, { -1, 0, 0, 0 }, { -1, 0, 0, 0 }, { -1, 0, 0, 0 } } },
    { "DKReturns", 5, 37, 15, 2, 1, 1, 8, 8, 0, 0, -80.0F, 31.89F, { -103.50F, 119.56F, 31.89F, -225.0F }, { -220.0F, 240.0F, 170.0F, -125.0F },
      { -148.0F, 166.0F, 92.0F, -56.0F }, { { -1, 0, 0, 0 }, { -1, 0, 0, 0 }, { -1, 0, 0, 0 }, { -1, 0, 0, 0 } } },
    { "Wufu", 2, 6, 6, 1, 1, 1, 4, 4, 0, 0, -66.0F, 0.0F, { -104.59F, 104.59F, 29.49F, 0.0F }, { -245.0F, 245.0F, 193.0F, -137.0F },
      { -165.0F, 165.0F, 131.0F, -79.0F }, { { -1, 0, 0, 0 }, { -1, 0, 0, 0 }, { -1, 0, 0, 0 }, { -1, 0, 0, 0 } } },
    { "64Jungle", 5, 11, 11, 4, 1, 1, 8, 8, 2, 0, -52.5F, 0.0F, { -81.59F, 81.62F, 54.21F, -10.0F }, { -250.0F, 250.0F, 220.0F, -197.0F },
      { -171.5F, 171.5F, 130.0F, -95.0F },
      { { 3, 1, -12.200F, 46.236F }, { 3, 150, 7.632F, 19.649F }, { 3, 300, 12.187F, 61.829F }, { 4, 450, 12.200F, 31.380F } } },
};

static bool near(f32 a, f32 b, f32 tol) { return a - b < tol && b - a < tol; }

static void counts(const Stage *st, s32 *floors, s32 *pass, s32 *ll, s32 *lr)
{
    *floors = *pass = *ll = *lr = 0;
    for (s32 l = 0; l < st->nlines; l++) {
        u32 f = st->verts[st->lines[l].v0].flags;
        *floors += st->lines[l].kind == SM_LINE_FLOOR;
        *pass += (f & SM_SURF_PASS) != 0;
        *ll += (f & SM_SURF_LEDGE_L) != 0;
        *lr += (f & SM_SURF_LEDGE_R) != 0;
    }
}

static const StagePoint *point(const Stage *st, s32 kind, s32 index)
{
    for (s32 i = 0; i < st->npoints; i++)
        if (st->points[i].kind == kind && st->points[i].index == index) return &st->points[i];
    return NULL;
}

static void check_rect(const char *what, const char *folder, StageRect r, const f32 want[4])
{
    CHECK(near(r.left, want[0], 0.01F) && near(r.right, want[1], 0.01F) && near(r.top, want[2], 0.01F) && near(r.bottom, want[3], 0.01F),
          "%s %s: %.2f %.2f %.2f %.2f, want %.2f %.2f %.2f %.2f", folder, what, (double)r.left, (double)r.right, (double)r.top, (double)r.bottom,
          (double)want[0], (double)want[1], (double)want[2], (double)want[3]);
}

static void check_load(Sm4shFs *fs, const Row *rw, bool print)
{
    Stage st;
    Sm4shStageInfo info;
    if (!sm4sh_stage_load(fs, rw->folder, &st, &info)) {
        CHECK(false, "%s: no collision", rw->folder);
        return;
    }
    s32 floors, pass, ll, lr;
    counts(&st, &floors, &pass, &ll, &lr);
    const StagePoint *s0 = point(&st, SM_POINT_SPAWN, 0);
    if (print)
        printf("%s: cols %u segs %u floors %d pass-objs %u ledges %d/%d spawns %u respawns %u spawn0 (%.2f, %.2f) bounds %.2f %.2f %.2f %.2f\n",
               rw->folder, info.ncollisions, info.nsegments, (int)floors, info.npass, (int)ll, (int)lr, info.nspawns, info.nrespawns,
               s0 ? (double)s0->pos.x : 0.0, s0 ? (double)s0->pos.y : 0.0, (double)st.bounds.left, (double)st.bounds.right, (double)st.bounds.top,
               (double)st.bounds.bottom);
    CHECK((s32)info.ncollisions == rw->ncols && (s32)info.nsegments == rw->nsegs, "%s: %u collisions, %u segments (want %d, %d)", rw->folder,
          info.ncollisions, info.nsegments, (int)rw->ncols, (int)rw->nsegs);
    CHECK(floors == rw->nfloors && (s32)info.npass == rw->npass, "%s: %d floor segments, %u drop-through collisions (want %d, %d)", rw->folder, (int)floors,
          info.npass, (int)rw->nfloors, (int)rw->npass);
    CHECK(ll == rw->ledge_l && lr == rw->ledge_r, "%s: ledges %d left %d right (want %d, %d)", rw->folder, (int)ll, (int)lr, (int)rw->ledge_l,
          (int)rw->ledge_r);
    CHECK((s32)info.nspawns == rw->nspawns && (s32)info.nrespawns == rw->nrespawns, "%s: %u spawns %u respawns", rw->folder, info.nspawns, info.nrespawns);
    // (Midgar's ring has byte-10 bits 0x01 and 0x02 on seven segments, meaning unknown: claim sm4sh.stage.midgar-ring)
    CHECK(info.cliff_mismatch == 0 && (s32)info.unknown_material_bits == rw->unknown_bits, "%s: %u cliffs off their ledge bit, %u unknown material bits",
          rw->folder, info.cliff_mismatch, info.unknown_material_bits);
    CHECK(s0 && near(s0->pos.x, rw->spawn0x, 0.01F) && near(s0->pos.y, rw->spawn0y, 0.01F), "%s: spawn 0 at (%.2f, %.2f), want (%.2f, %.2f)", rw->folder,
          s0 ? (double)s0->pos.x : 0.0, s0 ? (double)s0->pos.y : 0.0, (double)rw->spawn0x, (double)rw->spawn0y);
    if (rw->bounds[0] != 0.0F || rw->bounds[1] != 0.0F) check_rect("bounds", rw->folder, st.bounds, rw->bounds);
    check_rect("blast zone", rw->folder, st.blast, rw->blast);
    check_rect("camera", rw->folder, st.camera, rw->camera);
    // every spawn stands over a floor of the placed stage (a start point left out would leave the platform spawns in the air)
    for (s32 i = 0; i < st.npoints; i++) {
        if (st.points[i].kind != SM_POINT_SPAWN) continue;
        bool over = false;
        for (s32 l = 0; l < st.nlines && !over; l++) {
            if (st.lines[l].kind != SM_LINE_FLOOR || (st.objects[st.lines[l].object].flags & SM_OBJ_OFF)) continue;
            Vec2 a = stage_line_p0(&st, l), b = stage_line_p1(&st, l);
            f32 x = st.points[i].pos.x, y = st.points[i].pos.y;
            if (x < (a.x < b.x ? a.x : b.x) || x > (a.x < b.x ? b.x : a.x) || a.x == b.x) continue;
            f32 fy = a.y + (b.y - a.y) * (x - a.x) / (b.x - a.x);
            over = y >= fy - 0.05F && y <= fy + 2.0F;
        }
        CHECK(over, "%s: spawn %d (%.2f, %.2f) stands on no floor", rw->folder, (int)st.points[i].index, (double)st.points[i].pos.x,
              (double)st.points[i].pos.y);
    }
    sm4sh_stage_free(&st);
}

#define K 9

static void check_match(const Row *rw, bool print)
{
    char err[256];
    MatchAssets *a = malloc(sizeof *a);
    match_assets_init(a);
    s32 cm = -1, cf = -1;
    if (sm4sh_match_begin(a, err, sizeof err) || (cm = sm4sh_match_add_char(a, "mario")) < 0 || (cf = sm4sh_match_add_char(a, "fox")) < 0 ||
        sm4sh_match_set_stage(a, rw->folder, err, sizeof err)) {
        CHECK(false, "%s: match not built (%s)", rw->folder, err);
        free(a);
        return;
    }
    sm4sh_match_end(a);
    if (print)
        for (s32 i = 0; i < a->stage.npoints; i++)
            if (a->stage.points[i].kind == SM_POINT_SPAWN && a->stage.points[i].index < 2)
                printf("%s: match spawn %d at (%.3f, %.3f)\n", rw->folder, (int)a->stage.points[i].index, (double)a->stage.points[i].pos.x,
                       (double)a->stage.points[i].pos.y);
    u32 word = a->game_words[SM_GAME_SM4SH][SM4SH_WORD_STAGE_DYN];
    static Sim sim, tmp;
    sim_init(&sim, a, 7, 2 + 8);
    sim_init(&tmp, a, 7, 2 + 8);
    SimSlot slots[2] = { { (CharId)cm, 0 }, { (CharId)cf, 1 } };
    CHECK(sim_start_match(&sim, slots, 2), "%s: fighters not spawned", rw->folder);
    size_t sz = sim_state_size(&sim);
    u8 *ring[K + 1];
    for (s32 q = 0; q <= K; q++) ring[q] = malloc(sz);
    SmPad pads[2];
    memset(pads, 0, sizeof pads);
    const Stage *st0 = &a->stage;
    bool resim = true, out = false, ground[2] = { false, false };
    s32 moved = 0;
    for (s32 u = 0; u < 900; u++) {
        sim_save(&sim, ring[u % (K + 1)]);
        sim_step_pads(&sim, pads, 2);
        const World *w = &sim.world;
        for (s32 q = 0; q < 2; q++) {
            const Entity *en = &w->entities[q];
            if (en->situation == SM_GROUND) ground[q] = true;
            if (en->posture.pos.x < st0->blast.left || en->posture.pos.x > st0->blast.right || en->posture.pos.y < st0->blast.bottom) out = true;
        }
        for (s32 i = 0; i < 4; i++) {
            const Plate *p = &rw->plate[i];
            if (p->object < 0 || p->tick != (s32)w->tick) continue;
            const StageObject *so = &w->stage.obj[p->object];
            if (print) printf("%s: tick %d object %d offset (%.3f, %.3f)\n", rw->folder, (int)w->tick, (int)p->object, (double)so->offset.x, (double)so->offset.y);
            else CHECK(near(so->offset.x, p->x, 0.01F) && near(so->offset.y, p->y, 0.01F), "%s: object %d at tick %d at (%.3f, %.3f), want (%.3f, %.3f)",
                       rw->folder, (int)p->object, (int)p->tick, (double)so->offset.x, (double)so->offset.y, (double)p->x, (double)p->y);
        }
        if (u >= K && u % 37 == 0) {
            sim_load(&tmp, ring[(u + 1 - K) % (K + 1)]);
            for (s32 v = u + 1 - K; v <= u; v++) sim_step_pads(&tmp, pads, 2);
            if (sim_checksum(&tmp) != sim_checksum(&sim)) resim = false;
        }
    }
    const World *w = &sim.world;
    for (s32 o = 0; o < w->stage.nobjects; o++) {
        const StageObject *so = &w->stage.obj[o], *s0 = &st0->objects[o];
        moved += so->offset.x != s0->offset.x || so->offset.y != s0->offset.y;
    }
    // the moving objects' paths: the sampled ticks and a lap (the offset at tick n equals the one at n + the loop)
    u32 nmov = 0;
    if (word) {
        const u8 *p = data_ptr(world_data(w, SM_GAME_SM4SH), word);
        nmov = p ? be_u32(p + 4) : 0;
    }
    CHECK((s32)nmov == rw->nmoving, "%s: %u moving objects, want %d", rw->folder, nmov, (int)rw->nmoving);
    CHECK(rw->nmoving ? moved > 0 : moved == 0, "%s: %d objects off their start place after 900 ticks", rw->folder, (int)moved);
    CHECK(resim, "%s: a restore and resimulation gave another checksum", rw->folder);
    CHECK(!out && ground[0] && ground[1], "%s: the fighters %s (grounded %d %d)", rw->folder, out ? "left the blast zone" : "stood", ground[0], ground[1]);
    // a fighter set down on each moving floor rides it for 240 ticks
    Stage view = world_stage_view(w);
    for (s32 l = 0; l < view.nlines; l++) {
        const StageObject *so = &w->stage.obj[view.lines[l].object];
        if (view.lines[l].kind != SM_LINE_FLOOR || view.lines[l].object >= w->stage.nobjects) continue;
        bool mover = false;
        for (s32 i = 0; i < 4; i++) mover |= rw->plate[i].object == view.lines[l].object;
        if (!mover || !rw->nmoving || (so->flags & SM_OBJ_OFF)) continue;
        Vec2 pa = stage_line_p0(&view, l), pb = stage_line_p1(&view, l);
        Entity *en = &sim.world.entities[0];
        en->posture.pos.x = (pa.x + pb.x) * 0.5F, en->posture.pos.y = (pa.y + pb.y) * 0.5F + 0.01F;
        en->posture.pos_prev = en->posture.pos;
        en->coll.floor_line = l;
        en->coll.ignore_line = -1;
        en->situation = SM_GROUND;
        Vec2 start = so->offset;
        for (s32 u = 0; u < 240; u++) sim_step_pads(&sim, pads, 2);
        Vec2 now = w->stage.obj[view.lines[l].object].offset;
        bool rode = en->situation == SM_GROUND && en->coll.floor_line == l;
        if (print) printf("%s: rode line %d from (%.2f, %.2f) to (%.2f, %.2f): %s, fighter at (%.2f, %.2f)\n", rw->folder, (int)l, (double)start.x,
                          (double)start.y, (double)now.x, (double)now.y, rode ? "yes" : "no", (double)en->posture.pos.x, (double)en->posture.pos.y);
        CHECK(rode, "%s: a fighter set on moving floor %d did not ride it (situation %d, floor %d)", rw->folder, (int)l, (int)en->situation,
              (int)en->coll.floor_line);
        break;
    }
    for (s32 q = 0; q <= K; q++) free(ring[q]);
    match_assets_free(a);
    free(a);
}

int main(int argc, char **argv)
{
    const char *img = SM_IMAGE_SM4SH(), *folder = NULL;
    bool print = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--wua") && i + 1 < argc) img = argv[++i];
        else if (!strcmp(argv[i], "--print")) print = true;
        else folder = argv[i];
    }
    char err[256];
    if (sm4sh_open(img, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 77;
    }
    Sm4shFs *fs = sm4sh_loader_fs();
    int n = 0;
    for (size_t i = 0; i < sizeof kRows / sizeof *kRows; i++) {
        if (folder && strcmp(folder, kRows[i].folder)) continue;
        check_load(fs, &kRows[i], print);
        check_match(&kRows[i], print);
        n++;
    }
    CHECK(n > 0, "no row for %s", folder ? folder : "(none)");
    printf("stage_normal: %d stages, %d failures\n", n, s_fail);
    return s_fail ? 1 : 0;
}
