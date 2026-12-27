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

void ddraw_backend_draw(const DDrawVert *v, s32 count, const f32 vp[16])
{
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) return ddraw_gpu_draw(v, count, vp);
#endif
    ddraw_gl_draw(v, count, vp);
}

bool ddraw_init(void)
{
    g_ddraw.cpu = malloc(DDRAW_MAX_VERTS * sizeof *g_ddraw.cpu);
    if (!g_ddraw.cpu || !ddraw_backend_init()) {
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
    g_ddraw.cpu = NULL;
    g_ddraw.ready = false;
    g_ddraw.count = 0;
}

void ddraw_begin(void) { g_ddraw.count = 0; }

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
    if (!g_ddraw.ready || !g_ddraw.count) return;
    ddraw_backend_draw(g_ddraw.cpu, g_ddraw.count, vp);
}
