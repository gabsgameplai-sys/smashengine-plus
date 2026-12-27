// assetthumb.c — see assetthumb.h.
#include "assetthumb.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "mesh.h"
#include "sm_cache.h"

#define THUMB_VERSION 3u   // 2: effects drawn by their replay at their fully formed frame; 3: Brawl models in G3D's translucent order, the alpha channel's own source

void asset_frame(const AssetInfo *in, f32 yaw, f32 pitch, f32 dist, f32 aspect, f32 view[16], f32 proj[16])
{
    Vec3 c = { 0, 0, 0 };
    f32 r = 1.0F;
    if (in && in->has_bounds) {
        c = (Vec3){ (in->bmin[0] + in->bmax[0]) * 0.5F, (in->bmin[1] + in->bmax[1]) * 0.5F, (in->bmin[2] + in->bmax[2]) * 0.5F };
        f32 dx = in->bmax[0] - in->bmin[0], dy = in->bmax[1] - in->bmin[1], dz = in->bmax[2] - in->bmin[2];
        r = 0.5F * sqrtf(dx * dx + dy * dy + dz * dz);
        if (!(r > 1e-4F)) r = 1.0F;
    }
    const f32 fovy = 30.0F;
    f32 half = fovy * 0.5F * 3.14159265F / 180.0F;
    f32 fit = r / sinf(half);
    if (aspect < 1.0F) fit /= aspect;
    f32 d = fit * (dist > 0.0F ? dist : 1.0F);
    Vec3 eye = { c.x + d * cosf(pitch) * sinf(yaw), c.y + d * sinf(pitch), c.z + d * cosf(pitch) * cosf(yaw) };
    mesh_mat_lookat(view, eye, c, (Vec3){ 0, 1, 0 });
    f32 zn = fmaxf(d - r * 1.5F, d * 0.01F), zf = d + r * 1.5F;
    mesh_mat_perspective(proj, fovy, aspect, zn, zf);
}

static MeshTarget *s_tgt;
static u32 s_tgt_size;

bool asset_thumb_render(AssetRef r, u32 size, RmImage *out)
{
    memset(out, 0, sizeof *out);
    const AssetProvider *p = asset_provider_at(r.slot);
    if (!p || !p->load || !p->draw || !p->load(p->ctx, r.index)) return false;
    AssetInfo in;
    if (!asset_ref_info(r, &in)) return false;   // (after the load: the bounds)
    if (!s_tgt || s_tgt_size != size) {
        if (s_tgt) mesh_target_destroy(s_tgt);
        s_tgt = mesh_target_create_float(size, size);
        s_tgt_size = size;
        if (!s_tgt) return false;
    }
    AssetDraw d;
    f32 view[16], proj[16];
    asset_frame(&in, 0.55F, 0.35F, 1.05F, 1.0F, view, proj);
    asset_draw_init(&d, view, proj);
    d.light = ASSET_LIGHT_STUDIO;
    mesh_target_begin(s_tgt, 0.0F, 0.0F, 0.0F);
    mesh_viewport(0, 0, (s32)size, (s32)size, true);
    // an effect: its replay at the frame it is fully formed (AssetProvider.effect_replay, frame < 0), else its model
    if (in.kind == ASSET_KIND_EFFECT && p->effect_replay) p->effect_replay(p->ctx, r.index, -1.0F, &d);
    else p->draw(p->ctx, r.index, &d);
    mesh_target_end(s_tgt);
    f32 *px = malloc(sizeof *px * 4 * size * size);
    bool fx = in.kind == ASSET_KIND_EFFECT && p->effect_replay;
    bool ok = mesh_target_read(s_tgt, px);
    if (ok) {
        out->w = (u16)size, out->h = (u16)size;
        out->rgba = malloc((size_t)size * size * 4);
        for (u32 y = 0; y < size; y++)
            for (u32 x = 0; x < size; x++) {
                const f32 *s = &px[((size - 1 - y) * size + x) * 4];   // (rows bottom-up)
                u8 *o = &out->rgba[(y * size + x) * 4];
                f32 a = fminf(fmaxf(s[3], 0.0F), 1.0F);
                if (fx) a = fminf(fmaxf(a, fmaxf(s[0], fmaxf(s[1], s[2]))), 1.0F);   // (additive particles leave the alpha alone: their light is their cover)
                for (int k = 0; k < 3; k++) {   // the target holds premultiplied colour over black: straight alpha for the UI
                    f32 v = a > 1e-3F ? s[k] / a : 0.0F;
                    o[k] = (u8)(fminf(fmaxf(v, 0.0F), 1.0F) * 255.0F + 0.5F);
                }
                o[3] = (u8)(a * 255.0F + 0.5F);
            }
    }
    free(px);
    return ok;
}

bool asset_thumb_get(AssetRef r, RmImage *out, bool render)
{
    memset(out, 0, sizeof *out);
    AssetInfo in;
    if (!asset_ref_info(r, &in)) return false;
    u64 src = asset_ref_source(r);
    SmCacheKey k = { kManifestGameKeys[in.game], "assetthumb", in.id, src, THUMB_VERSION };
    u8 *bytes = NULL;
    size_t len = 0;
    if (src && sm_cache_get(&k, &bytes, &len)) {
        if (len >= 4) {
            u32 w = (u32)bytes[0] | (u32)bytes[1] << 8, h = (u32)bytes[2] | (u32)bytes[3] << 8;
            if (len == 4 + (size_t)w * h * 4 && w && h) {
                out->w = (u16)w, out->h = (u16)h;
                out->rgba = malloc((size_t)w * h * 4);
                memcpy(out->rgba, bytes + 4, (size_t)w * h * 4);
                free(bytes);
                return true;
            }
        }
        free(bytes);
    }
    if (!render || !asset_thumb_render(r, ASSET_THUMB_SIZE, out)) return false;
    if (src) {
        size_t n = 4 + (size_t)out->w * out->h * 4;
        u8 *buf = malloc(n);
        buf[0] = (u8)out->w, buf[1] = (u8)(out->w >> 8), buf[2] = (u8)out->h, buf[3] = (u8)(out->h >> 8);
        memcpy(buf + 4, out->rgba, n - 4);
        sm_cache_put(&k, buf, n);
        free(buf);
    }
    return true;
}
