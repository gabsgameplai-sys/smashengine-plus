// render_meshwire — the match-end wireframe's recorder (meshwire.h), CPU only: a quad's shared edge counted once, the
// same draw twice adds nothing, a culled back face is skipped, a triangle behind the camera dropped, the palette moves
// the vertices, short edges are skipped, and past the cap the longest stay.
#include <stdio.h>
#include <string.h>

#include "meshwire.h"

static int s_fail;
static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

static RmModel s_m;
static void tri(f32 ax, f32 ay, f32 bx, f32 by, f32 cx, f32 cy, f32 z)
{
    RmVertex *v = rm_push_verts(&s_m, 3);
    memset(v, 0, sizeof *v * 3);
    v[0].pos[0] = ax, v[0].pos[1] = ay, v[0].pos[2] = z;
    v[1].pos[0] = bx, v[1].pos[1] = by, v[1].pos[2] = z;
    v[2].pos[0] = cx, v[2].pos[1] = cy, v[2].pos[2] = z;
}

int main(void)
{
    rm_init(&s_m);
    // draw 0: a quad (two counter-clockwise triangles sharing the diagonal); draw 1: a clockwise (back-facing) triangle;
    // draw 2: a triangle "behind the camera" (z = 2: w = 1 - z < 0 with the matrix below)
    tri(-0.5F, -0.5F, 0.5F, -0.5F, 0.5F, 0.5F, 0.0F);
    tri(-0.5F, -0.5F, 0.5F, 0.5F, -0.5F, 0.5F, 0.0F);
    tri(-0.2F, -0.2F, -0.2F, 0.2F, 0.2F, -0.2F, 0.0F);
    tri(-0.5F, -0.5F, 0.5F, -0.5F, 0.0F, 0.5F, 2.0F);
    RmDraw d[3];
    memset(d, 0, sizeof d);
    d[0].first = 0, d[0].count = 6;
    d[1].first = 6, d[1].count = 3, d[1].flags = RM_CULL_BACK;
    d[2].first = 9, d[2].count = 3;
    RmPart p[3] = { { 0, 1 }, { 1, 1 }, { 2, 1 } };
    MeshWireSrc *src = meshwire_src_make(&s_m);
    check(src && meshwire_src_bytes(src) == 12u * 14u, "the retained copy: 14 bytes a vertex");
    // clip = (x, y, 0, 1 - z): identity in x, y; w falls with z
    f32 vp[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, -1, 0, 0, 0, 1 };
    const u32 all[3] = { 0, 1, 2 };
    const MeshWireEdge *e;
    u32 tris, uniq;

    check(meshwire_begin(1000, 1000, 0) && meshwire_recording(), "a recording opens");
    meshwire_add(src, d, 3, p, 3, all, 3, vp, false);
    meshwire_add(src, d, 3, p, 3, all, 1, vp, false);   // (the quad again: a second pass of the same stage)
    u32 n = meshwire_end(&e, &tris, &uniq);
    printf("  %u edges, %u triangles\n", n, tris);
    check(n == 5 && uniq == 5, "the quad's 5 unique edges; the back face and the triangle behind the camera add none");
    check(!meshwire_recording(), "closed");

    // mirrored: the back face is a front face, the quad's are back faces (but the quad's draw doesn't cull)
    meshwire_begin(1000, 1000, 0);
    meshwire_add(src, d, 3, p, 3, all, 2, vp, true);
    n = meshwire_end(&e, NULL, NULL);
    check(n == 8, "mirrored: the culled draw's triangle shows (5 + 3)");

    // the palette moves the vertices (a translation by +0.25 in x)
    Mat43 b;
    memset(&b, 0, sizeof b);
    b.m[0][0] = b.m[1][1] = b.m[2][2] = 1.0F, b.m[3][0] = 0.25F;
    meshwire_begin(1000, 1000, 0);
    meshwire_palette(&b, 1);
    meshwire_add(src, d, 3, p, 3, all, 1, vp, false);
    n = meshwire_end(&e, NULL, NULL);
    f32 minx = 9.0F;
    for (u32 i = 0; i < n; i++) minx = e[i].a[0] < minx ? e[i].a[0] : minx, minx = e[i].b[0] < minx ? e[i].b[0] : minx;
    check(n == 5 && minx > -0.26F && minx < -0.24F, "the palette's translation moves the edges");

    // a small frame: the triangles' edges under 2.5 px are skipped (a 4x4 frame: the quad's sides are 2 px)
    meshwire_begin(4, 4, 0);
    meshwire_add(src, d, 3, p, 3, all, 1, vp, false);
    n = meshwire_end(&e, NULL, NULL);
    check(n == 1, "edges under 2.5 px skipped (the diagonal, 2.8 px, stays)");

    // the cap: the longest stay
    meshwire_begin(1000, 1000, 2);
    meshwire_add(src, d, 3, p, 3, all, 1, vp, false);
    n = meshwire_end(&e, &tris, &uniq);
    bool diag = n == 2 && (e[0].a[0] != e[0].b[0] && e[0].a[1] != e[0].b[1]);
    check(n == 2 && uniq == 5 && diag, "capped at 2: the diagonal (the longest) first");

    // world ends and the camera: the quad's ends come back as its bone-space positions (no palette), the recording's
    // camera is the matrix it drew through; a second camera's few edges are left out, the one with the most kept
    meshwire_begin(1000, 1000, 0);
    meshwire_add(src, d, 3, p, 3, all, 1, vp, false);
    f32 vp2[16];
    memcpy(vp2, vp, sizeof vp2);
    vp2[12] = 0.3F;   // (another camera: shifted)
    const u32 one[1] = { 1 };
    meshwire_add(src, d, 3, p, 3, one, 1, vp2, true);   // (mirrored, so its triangle shows: 3 edges under the other camera)
    n = meshwire_end(&e, NULL, NULL);
    f32 got[16];
    bool world = n == 5;
    for (u32 i = 0; i < n; i++) world &= e[i].wa[2] == 0.0F && (e[i].wa[0] == -0.5F || e[i].wa[0] == 0.5F) && e[i].a[0] == e[i].wa[0];
    check(world, "the world ends kept beside the projected ones");
    check(meshwire_view_proj(got) && !memcmp(got, vp, sizeof got) && meshwire_skipped() == 3,
          "the camera with the most edges is the recording's; the other's 3 edges left out");

    meshwire_src_free(src);
    rm_free(&s_m);
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail ? 1 : 0;
}
