// camera.c — debug follow-fit camera (see camera.h).
#include "camera.h"

#include "mesh.h"
#include "ui_render.h"

CameraParams camera_default_params(void)
{
    CameraParams p = { .margin = 0.6F, .margin_min = 25.0F, .min_half_y = 45.0F, .pan_tau = 0.12F, .zoom_tau = 0.25F };
    return p;
}

static f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }

void camera_frame(const CameraParams *p, const CameraBox *t, s32 n, CameraBox limit, Vec2 *center, Vec2 *half)
{
    CameraBox b = limit;
    if (n > 0) {
        b = t[0];
        for (s32 i = 1; i < n; i++) {
            if (t[i].left < b.left) b.left = t[i].left;
            if (t[i].right > b.right) b.right = t[i].right;
            if (t[i].bottom < b.bottom) b.bottom = t[i].bottom;
            if (t[i].top > b.top) b.top = t[i].top;
        }
        f32 m = (b.top - b.bottom) * p->margin;
        if (m < p->margin_min) m = p->margin_min;
        b.left -= m;
        b.right += m;
        b.bottom -= m * 0.5F;
        b.top += m;
    }
    Vec2 c = { (b.left + b.right) * 0.5F, (b.bottom + b.top) * 0.5F };
    Vec2 h = { (b.right - b.left) * 0.5F, (b.top - b.bottom) * 0.5F };
    if (h.y < p->min_half_y) h.y = p->min_half_y;
    if (h.x < h.y * CAMERA_ASPECT) h.x = h.y * CAMERA_ASPECT;
    else h.y = h.x / CAMERA_ASPECT;
    camera_fit_limit(limit, &c, &h);
    *center = c;
    *half = h;
}

void camera_fit_limit(CameraBox limit, Vec2 *center, Vec2 *half)
{
    Vec2 c = *center, h = *half;
    // Never wider than the limit; slide the centre so no edge shows past it.
    f32 lw = (limit.right - limit.left) * 0.5F, lh = (limit.top - limit.bottom) * 0.5F;
    if (h.x > lw && lw > 0.0F) { h.x = lw; h.y = lw / CAMERA_ASPECT; }
    if (h.y > lh && lh > 0.0F) { h.y = lh; h.x = lh * CAMERA_ASPECT; }
    c.x = 2.0F * h.x >= limit.right - limit.left ? (limit.left + limit.right) * 0.5F : clampf(c.x, limit.left + h.x, limit.right - h.x);
    c.y = 2.0F * h.y >= limit.top - limit.bottom ? (limit.bottom + limit.top) * 0.5F : clampf(c.y, limit.bottom + h.y, limit.top - h.y);
    *center = c;
    *half = h;
}

void camera_update(Camera *cam, const CameraParams *p, const CameraBox *t, s32 n, CameraBox limit, f32 dt)
{
    Vec2 c, h;
    camera_frame(p, t, n, limit, &c, &h);
    camera_update_box(cam, p, c, h, dt);
}

void camera_update_box(Camera *cam, const CameraParams *p, Vec2 c, Vec2 h, f32 dt)
{
    if (!cam->init || dt <= 0.0F) {
        cam->center = c;
        cam->half = h;
        cam->init = true;
        return;
    }
    if (dt > 0.1F) dt = 0.1F;
    f32 kp = dt / (dt + p->pan_tau), kz = dt / (dt + p->zoom_tau);
    cam->center.x += (c.x - cam->center.x) * kp;
    cam->center.y += (c.y - cam->center.y) * kp;
    cam->half.x += (h.x - cam->half.x) * kz;
    cam->half.y += (h.y - cam->half.y) * kz;
}

void camera_view(const Camera *cam, u32 fb_w, u32 fb_h, Vec2 *center, Vec2 *half)
{
    *center = cam->center;
    *half = cam->half;
    f32 aspect = fb_h ? (f32)fb_w / (f32)fb_h : CAMERA_ASPECT;
    if (aspect > CAMERA_ASPECT) half->x = half->y * aspect;
    else half->y = half->x / aspect;
}

Vec2 camera_world_to_ui(Vec2 center, Vec2 half, u32 fb_w, u32 fb_h, Vec2 p)
{
    f32 x0, y0, x1, y1;
    ui_render_visible(fb_w, fb_h, &x0, &y0, &x1, &y1);
    f32 nx = (p.x - center.x) / half.x, ny = (p.y - center.y) / half.y; // -1..1
    Vec2 u = { (x0 + x1) * 0.5F + nx * (x1 - x0) * 0.5F, (y0 + y1) * 0.5F - ny * (y1 - y0) * 0.5F };
    return u;
}

void camera_persp_matrices(const CameraPersp *c, f32 aspect, f32 unit_scale, f32 view[16], f32 proj[16], f32 canon_vp[16])
{
    mesh_mat_perspective(proj, c->fovy_deg, aspect, 1.0F, 20000.0F);
    mesh_mat_lookat(view, c->eye, c->at, c->up.x != 0.0F || c->up.y != 0.0F || c->up.z != 0.0F ? c->up : (Vec3){ 0.0F, 1.0F, 0.0F });
    f32 us = unit_scale > 0.0F ? unit_scale : 1.0F;
    const f32 to_game[16] = { 1.0F / us, 0, 0, 0, 0, 1.0F / us, 0, 0, 0, 0, 1.0F / us, 0, 0, 0, 0, 1 };
    f32 vp[16];
    mesh_mat_mul(vp, proj, view);
    mesh_mat_mul(canon_vp, vp, to_game);
}

Vec2 camera_world_to_ui_vp(const f32 m[16], u32 fb_w, u32 fb_h, Vec2 p)
{
    f32 x0, y0, x1, y1;
    ui_render_visible(fb_w, fb_h, &x0, &y0, &x1, &y1);
    f32 cx = m[0] * p.x + m[4] * p.y + m[12], cy = m[1] * p.x + m[5] * p.y + m[13], cw = m[3] * p.x + m[7] * p.y + m[15];
    if (cw <= 1e-6F) cw = 1e-6F;
    f32 nx = cx / cw, ny = cy / cw;
    Vec2 u = { (x0 + x1) * 0.5F + nx * (x1 - x0) * 0.5F, (y0 + y1) * 0.5F - ny * (y1 - y0) * 0.5F };
    return u;
}
