// ddraw.c — debug draw, backend-independent half: the batch and the geometry (slosh src/ddraw.c).
// Render-side, so libm is allowed here.
#include "ddraw.h"

#include "gfx.h"

#include <math.h>
#include <stdlib.h>

// The shader body, shared by the gl and gpu halves.
const char *const ddraw_glsl =
    "#ifdef VERTEX\n"
    "layout(location = 0) in vec2 a_pos;\n"
    "layout(location = 1) in vec4 a_col;\n"
    "uniform mat4 u_vp;\n" // world (the z = 0 plane) -> clip
    "out vec4 v_col;\n"
    "void main() {\n"
    "    gl_Position = u_vp * vec4(a_pos, 0.0, 1.0);\n"
    "    v_col = a_col;\n"
    "}\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in vec4 v_col;\n"
    "out vec4 o_col;\n"
    "void main() { o_col = v_col; }\n"
    "#endif\n";

DDrawBatch g_ddraw;

// The backend halves (ddraw_gl.c / ddraw_gpu.c), chosen by the gfx backend.
bool ddraw_backend_init(void)
{
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) return ddraw_gpu_init();
#endif
    return ddraw_gl_init();
}

void ddraw_backend_shutdown(void)
{
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) return ddraw_gpu_shutdown();
#endif
    ddraw_gl_shutdown();
}

void ddraw_backend_draw(const DDrawVert *v, s32 count, const f32 vp[16], bool tris)
{
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) return ddraw_gpu_draw(v, count, vp, tris);
#endif
    ddraw_gl_draw(v, count, vp, tris);
}

bool ddraw_init(void)
{
    g_ddraw.cpu = malloc(DDRAW_MAX_VERTS * sizeof *g_ddraw.cpu);
    g_ddraw.tri = malloc(DDRAW_MAX_TRI_VERTS * sizeof *g_ddraw.tri);
    g_ddraw.px = 0.1F;
    if (!g_ddraw.cpu || !g_ddraw.tri || !ddraw_backend_init()) {
        ddraw_shutdown();
        return false; // fails soft: every call below no-ops
    }
    g_ddraw.ready = true;
    return true;
}

void ddraw_shutdown(void)
{
    if (g_ddraw.ready) ddraw_backend_shutdown();
    free(g_ddraw.cpu);
    free(g_ddraw.tri);
    g_ddraw.cpu = g_ddraw.tri = NULL;
    g_ddraw.ready = false;
    g_ddraw.count = g_ddraw.ntri = 0;
}

void ddraw_begin(void) { g_ddraw.count = g_ddraw.ntri = 0; }

void ddraw_set_pixel(f32 world_per_px) { g_ddraw.px = world_per_px > 1e-6F ? world_per_px : 0.1F; }

f32 ddraw_vp_pixel(const f32 vp[16], Vec2 at, u32 fb_h)
{
    // the screen distance of one world unit up from `at`, in pixels (column-major: clip = vp * (x, y, 0, 1))
    f32 ndc[2];
    for (int k = 0; k < 2; k++) {
        const f32 x = at.x, y = at.y + (f32)k;
        const f32 cy = vp[1] * x + vp[5] * y + vp[13], cw = vp[3] * x + vp[7] * y + vp[15];
        ndc[k] = fabsf(cw) > 1e-6F ? cy / cw : cy;
    }
    const f32 ppu = fabsf(ndc[1] - ndc[0]) * 0.5F * (f32)fb_h;
    return ppu > 1e-6F ? 1.0F / ppu : 0.1F;
}

void ddraw_fill_tri(Vec2 a, Vec2 b, Vec2 c, u32 rgba)
{
    if (!g_ddraw.ready || g_ddraw.ntri + 3 > DDRAW_MAX_TRI_VERTS) return;
    DDrawVert *v = &g_ddraw.tri[g_ddraw.ntri];
    v[0] = (DDrawVert){ a.x, a.y, rgba };
    v[1] = (DDrawVert){ b.x, b.y, rgba };
    v[2] = (DDrawVert){ c.x, c.y, rgba };
    g_ddraw.ntri += 3;
}

void ddraw_fill_poly(const Vec2 *p, int n, u32 fill, u32 outline, f32 outline_px)
{
    if (!g_ddraw.ready || n < 3 || n > 32) return;
    Vec2 c = { 0.0F, 0.0F };
    for (int i = 0; i < n; i++) c.x += p[i].x / (f32)n, c.y += p[i].y / (f32)n;
    for (int i = 0; i < n; i++) ddraw_fill_tri(c, p[i], p[(i + 1) % n], fill);
    const f32 ow = outline && outline_px > 0.0F ? outline_px * g_ddraw.px : 0.0F;
    if (ow <= 0.0F) return;
    for (int i = 0; i < n; i++) {   // each edge's band inside it (counter-clockwise: the inside is to the left)
        const Vec2 a = p[i], b = p[(i + 1) % n];
        const f32 dx = b.x - a.x, dy = b.y - a.y, len = sqrtf(dx * dx + dy * dy);
        if (len < 1e-6F) continue;
        const Vec2 in = { -dy / len * ow, dx / len * ow };
        const Vec2 ai = { a.x + in.x, a.y + in.y }, bi = { b.x + in.x, b.y + in.y };
        ddraw_fill_tri(a, b, bi, outline);
        ddraw_fill_tri(a, bi, ai, outline);
    }
}

// A capsule's outline as points (two half circles, b's then a's), radius r: n per half circle plus its end.
#define CAP_HALF_MAX 32
static int capsule_points(Vec2 a, Vec2 b, f32 r, int n, Vec2 *out)
{
    f32 dx = b.x - a.x, dy = b.y - a.y, len = sqrtf(dx * dx + dy * dy);
    const f32 th = len > 1e-6F ? atan2f(dy, dx) : 0.0F;
    int k = 0;
    for (int half = 0; half < 2; half++) {
        const Vec2 c = half ? a : b;
        const f32 t0 = th - 1.5707963F + (half ? 3.1415927F : 0.0F);
        for (int i = 0; i <= n; i++) {
            const f32 t = t0 + 3.1415927F * (f32)i / (f32)n;
            out[k++] = (Vec2){ c.x + r * cosf(t), c.y + r * sinf(t) };
        }
    }
    return k;
}

void ddraw_fill_capsule(Vec2 a, Vec2 b, f32 r, u32 fill, u32 outline, f32 outline_px)
{
    if (!g_ddraw.ready || r <= 0.0F) return;
    // the outline's width in world units (at most half the radius: a tiny box stays a filled dot), the half circles' segments by
    // the radius on screen (smooth at 4K, few on a small one)
    f32 ow = outline && outline_px > 0.0F ? outline_px * g_ddraw.px : 0.0F;
    if (ow > r * 0.5F) ow = r * 0.5F;
    int n = (int)(r / g_ddraw.px * 0.35F);
    n = n < 8 ? 8 : n > CAP_HALF_MAX ? CAP_HALF_MAX : n;
    Vec2 outer[2 * (CAP_HALF_MAX + 1)], inner[2 * (CAP_HALF_MAX + 1)];
    const int np = capsule_points(a, b, r, n, outer);
    capsule_points(a, b, r - ow, n, inner);
    // the fill: a fan from the middle over the inner outline (convex), then the ring between the two
    const Vec2 m = { (a.x + b.x) * 0.5F, (a.y + b.y) * 0.5F };
    for (int i = 0; i < np; i++) ddraw_fill_tri(m, inner[i], inner[(i + 1) % np], fill);
    if (ow > 0.0F)
        for (int i = 0; i < np; i++) {
            const int j = (i + 1) % np;
            ddraw_fill_tri(inner[i], outer[i], outer[j], outline);
            ddraw_fill_tri(inner[i], outer[j], inner[j], outline);
        }
}

void ddraw_line(Vec2 a, Vec2 b, u32 rgba)
{
    if (!g_ddraw.ready || g_ddraw.count + 2 > DDRAW_MAX_VERTS) return;
    DDrawVert *v = &g_ddraw.cpu[g_ddraw.count];
    v[0] = (DDrawVert){ a.x, a.y, rgba };
    v[1] = (DDrawVert){ b.x, b.y, rgba };
    g_ddraw.count += 2;
}

void ddraw_circle(Vec2 c, f32 r, int n, u32 rgba)
{
    Vec2 prev = { c.x + r, c.y };
    for (int i = 1; i <= n; i++) {
        f32 th = 6.2831853F * (f32)i / (f32)n;
        Vec2 p = { c.x + r * cosf(th), c.y + r * sinf(th) };
        ddraw_line(prev, p, rgba);
        prev = p;
    }
}

void ddraw_capsule(Vec2 a, Vec2 b, f32 r, int n, u32 rgba)
{
    ddraw_circle(a, r, n, rgba);
    f32 dx = b.x - a.x, dy = b.y - a.y, len = sqrtf(dx * dx + dy * dy);
    if (len < 1e-6F) return;
    ddraw_circle(b, r, n, rgba);
    f32 sx = -dy / len * r, sy = dx / len * r;
    ddraw_line((Vec2){ a.x + sx, a.y + sy }, (Vec2){ b.x + sx, b.y + sy }, rgba);
    ddraw_line((Vec2){ a.x - sx, a.y - sy }, (Vec2){ b.x - sx, b.y - sy }, rgba);
}

void ddraw_cross(Vec2 c, f32 r, u32 rgba)
{
    ddraw_line((Vec2){ c.x - r, c.y }, (Vec2){ c.x + r, c.y }, rgba);
    ddraw_line((Vec2){ c.x, c.y - r }, (Vec2){ c.x, c.y + r }, rgba);
}

void ddraw_box(f32 l, f32 b, f32 r, f32 t, u32 rgba)
{
    ddraw_line((Vec2){ l, b }, (Vec2){ r, b }, rgba);
    ddraw_line((Vec2){ r, b }, (Vec2){ r, t }, rgba);
    ddraw_line((Vec2){ r, t }, (Vec2){ l, t }, rgba);
    ddraw_line((Vec2){ l, t }, (Vec2){ l, b }, rgba);
}

void ddraw_arrow(Vec2 from, Vec2 to, f32 head, u32 rgba)
{
    ddraw_line(from, to, rgba);
    f32 dx = to.x - from.x, dy = to.y - from.y, len = sqrtf(dx * dx + dy * dy);
    if (len < 1e-6F) return;
    dx /= len;
    dy /= len;
    Vec2 back = { to.x - dx * head, to.y - dy * head };
    ddraw_line(to, (Vec2){ back.x - dy * head * 0.6F, back.y + dx * head * 0.6F }, rgba);
    ddraw_line(to, (Vec2){ back.x + dy * head * 0.6F, back.y - dx * head * 0.6F }, rgba);
}

void ddraw_flush(Vec2 c, Vec2 h)
{
    // clip = (world - c) / h, as a column-major matrix
    const f32 vp[16] = { 1.0F / h.x, 0, 0, 0, 0, 1.0F / h.y, 0, 0, 0, 0, 1, 0, -c.x / h.x, -c.y / h.y, 0, 1 };
    ddraw_flush_vp(vp);
}

void ddraw_flush_vp(const f32 vp[16])
{
    if (!g_ddraw.ready) return;
    if (g_ddraw.ntri) ddraw_backend_draw(g_ddraw.tri, g_ddraw.ntri, vp, true);   // (the filled shapes under the lines)
    if (g_ddraw.count) ddraw_backend_draw(g_ddraw.cpu, g_ddraw.count, vp, false);
}
