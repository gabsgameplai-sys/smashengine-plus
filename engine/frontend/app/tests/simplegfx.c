// tests/simplegfx.c — the SIMPLE graphics' stage shapes (simplegfx.h simplegfx_shapes): a closed loop of collision lines filled
// as a polygon with exactly its area, a drop-through platform as a thin slab, the ledges marked, the blast zone's four lines, a
// moved object's shapes moved with it, and a loop that doesn't close drawn as a slab instead.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "simplegfx.h"
#include "sm_stage.h"

// (simplegfx.c's drawing half wants these; the shapes alone don't)
void stagemod_flat_begin(f32 stage_scale, const f32 vp[16], Vec2 cc, Vec2 ch) { (void)stage_scale, (void)vp, (void)cc, (void)ch; }
void stagemod_flat_quad(Vec2 a, Vec2 b, Vec2 c, Vec2 d, const f32 ca[4], const f32 cb[4], const f32 cc[4], const f32 cd[4])
{
    (void)a, (void)b, (void)c, (void)d, (void)ca, (void)cb, (void)cc, (void)cd;
}
void stagemod_flat_end(void) {}
f32 stagemod_ceiling_under(const Stage *st, f32 x, f32 y) { (void)st, (void)x, (void)y; return -1e30F; }

static int s_fail;
#define CHECK(c, ...)                                                                                                                  \
    do {                                                                                                                               \
        if (!(c)) {                                                                                                                    \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                                                \
            printf(__VA_ARGS__);                                                                                                       \
            printf("\n");                                                                                                              \
            s_fail++;                                                                                                                  \
        }                                                                                                                              \
    } while (0)

typedef struct Tally {
    s32 tris, quads;
    f32 tri_area, tri_cx, tri_cy;   // the fill's area and its centroid (area-weighted)
    s32 yellow;                     // ledge squares
    s32 faint;                      // the blast zone's bands (alpha under 0.5)
    s32 teal;                       // platform slabs (green over red by far)
} Tally;

static f32 tri_area(Vec2 a, Vec2 b, Vec2 c) { return 0.5F * fabsf((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x)); }

static void sink(void *u, Vec2 a, Vec2 b, Vec2 c, Vec2 d, const f32 ca[4], const f32 cb[4], const f32 cc[4], const f32 cd[4])
{
    (void)cb, (void)cc, (void)cd;
    Tally *t = u;
    if (d.x == c.x && d.y == c.y) {
        const f32 ar = tri_area(a, b, c);
        t->tris++, t->tri_area += ar;
        t->tri_cx += ar * (a.x + b.x + c.x) / 3.0F, t->tri_cy += ar * (a.y + b.y + c.y) / 3.0F;
        return;
    }
    t->quads++;
    if (ca[3] < 0.5F) t->faint++;
    else if (ca[0] > 0.9F && ca[1] > 0.7F && ca[2] < 0.4F) t->yellow++;
    else if (ca[1] > ca[0] * 2.0F && ca[3] > 0.9F && ca[1] < 0.6F) t->teal++;
}

// A box of ground 100 wide and 20 deep with its top at y 0 (the runtime pieces' line conventions: sm_stage.c stage_add_pieces), a
// drop-through platform over it, ledges on the box's top. Object 0 the box, object 1 the platform.
enum { TOP, LW, RW, CE, PLAT, NL };
static StageVertex s_v[NL * 2];
static StageLine s_l[NL];
static StageObject s_o[2];

static Stage make_stage(void)
{
    static const f32 p[NL][4] = { [TOP] = { -50, 0, 50, 0 }, [LW] = { -50, -20, -50, 0 }, [RW] = { 50, -20, 50, 0 }, [CE] = { -50, -20, 50, -20 },
                                  [PLAT] = { -20, 30, 20, 30 } };
    static const u8 kind[NL] = { SM_LINE_FLOOR, SM_LINE_LWALL, SM_LINE_RWALL, SM_LINE_CEIL, SM_LINE_FLOOR };
    static const s32 prev[NL] = { LW, CE, CE, LW, -1 }, next[NL] = { RW, TOP, TOP, RW, -1 };
    memset(s_v, 0, sizeof s_v), memset(s_l, 0, sizeof s_l), memset(s_o, 0, sizeof s_o);
    for (s32 i = 0; i < NL; i++) {
        s_v[i * 2].pos = (Vec2){ p[i][0], p[i][1] }, s_v[i * 2 + 1].pos = (Vec2){ p[i][2], p[i][3] };
        s_l[i] = (StageLine){ .v0 = i * 2, .nverts = 2, .kind = kind[i], .object = i == PLAT, .prev = prev[i], .next = next[i] };
    }
    s_v[TOP * 2].flags = SM_SURF_LEDGE_L | SM_SURF_LEDGE_R;
    s_v[PLAT * 2].flags = SM_SURF_PASS;
    s_o[0].binding = s_o[1].binding = -1;
    Stage st = { 0 };
    st.nverts = NL * 2, st.nlines = NL, st.nobjects = 2;
    st.verts = s_v, st.lines = s_l, st.objects = s_o;
    st.blast = (StageRect){ -200, 200, 150, -120 };
    st.bounds = (StageRect){ -50, 50, 30, -20 };
    stage_finalize(&st);
    return st;
}

int main(void)
{
    Stage st = make_stage();
    Tally t = { 0 };
    simplegfx_shapes(&st, sink, &t);
    CHECK(fabsf(t.tri_area - 2000.0F) < 0.5F, "the box's fill is %.2f, not 100 x 20", (double)t.tri_area);
    CHECK(t.tris == 2, "%d triangles for a box (its corners on straight runs dropped)", t.tris);
    CHECK(fabsf(t.tri_cx / t.tri_area) < 0.01F && fabsf(t.tri_cy / t.tri_area + 10.0F) < 0.01F, "the fill's centre (%.2f, %.2f)",
          (double)(t.tri_cx / t.tri_area), (double)(t.tri_cy / t.tri_area));
    CHECK(t.teal == 1, "%d platform slabs", t.teal);
    CHECK(t.yellow == 2, "%d ledges", t.yellow);
    CHECK(t.faint == 4, "%d blast zone lines", t.faint);

    // the box's object moved (a moving platform): its fill moves with it
    s_o[0].offset = (Vec2){ 30.0F, 5.0F };
    Tally m = { 0 };
    simplegfx_shapes(&st, sink, &m);
    CHECK(fabsf(m.tri_area - 2000.0F) < 0.5F && fabsf(m.tri_cx / m.tri_area - 30.0F) < 0.01F && fabsf(m.tri_cy / m.tri_area + 5.0F) < 0.01F,
          "the moved box's fill: area %.2f centre (%.2f, %.2f)", (double)m.tri_area, (double)(m.tri_cx / m.tri_area), (double)(m.tri_cy / m.tri_area));
    s_o[0].offset = (Vec2){ 0.0F, 0.0F };

    // the platform's object off (gone this frame): no slab for it
    s_o[1].flags = SM_OBJ_OFF;
    Tally o = { 0 };
    simplegfx_shapes(&st, sink, &o);
    CHECK(o.teal == 0, "%d platform slabs with the platform off", o.teal);
    s_o[1].flags = 0;

    // a loop that doesn't close (the ceiling's link to the right wall lost): no fill, the top drawn as a slab
    s_l[CE].next = -1;
    Tally b = { 0 };
    simplegfx_shapes(&st, sink, &b);
    CHECK(b.tris == 0, "%d fill triangles for an open loop", b.tris);
    CHECK(b.quads > t.quads, "the open loop's top has no slab (%d quads, %d closed)", b.quads, t.quads);

    if (s_fail) return 1;
    printf("simplegfx: ok\n");
    return 0;
}
