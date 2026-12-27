// meshwire.c — see meshwire.h.
#include "meshwire.h"

#include <stdlib.h>
#include <string.h>

struct MeshWireSrc {
    u32 nv;
    f32 *p;      // xyz per vertex, bone space
    u16 *bone;   // palette slot per vertex
};

MeshWireSrc *meshwire_src_make(const RmModel *m)
{
    if (!m || !m->nv) return NULL;
    MeshWireSrc *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->nv = m->nv;
    s->p = malloc(sizeof(f32) * 3 * m->nv);
    s->bone = malloc(sizeof(u16) * m->nv);
    if (!s->p || !s->bone) {
        meshwire_src_free(s);
        return NULL;
    }
    for (u32 i = 0; i < m->nv; i++) {
        memcpy(&s->p[i * 3], m->v[i].pos, sizeof(f32) * 3);
        s->bone[i] = m->v[i].bone;
    }
    return s;
}

void meshwire_src_free(MeshWireSrc *s)
{
    if (!s) return;
    free(s->p);
    free(s->bone);
    free(s);
}

size_t meshwire_src_bytes(const MeshWireSrc *s) { return s ? (size_t)s->nv * (3 * sizeof(f32) + sizeof(u16)) : 0; }

// ---- the recording ----
#define RAW_MAX (1u << 18)    // unique edges collected before the cap's choice
#define HASH_BITS 19

typedef struct Key { s32 ax, ay, bx, by; } Key;

static struct {
    bool on;
    u32 cap, w, h;
    f32 min_len2, aspect;
    MeshWireEdge *e;          // RAW_MAX
    u32 n;
    Key *keys;                // hash table (1 << HASH_BITS)
    u8 *used;
    Mat43 pal[RM_MAX_BONES];
    u32 npal;
    u32 tris, skipped;
    // the cameras met (a layer may have its own): each edge is tagged with its draw's; the end keeps the one with the most
    f32 vps[4][16];
    u32 nvp, cur, nper[4];
    u8 *tag;                  // RAW_MAX
    bool have_vp, cam_only;
    f32 vp[16];
    MeshWireEdge *out;
    u32 nout;
} W;

bool meshwire_recording(void) { return W.on; }

bool meshwire_begin_camera(u32 fb_w, u32 fb_h)
{
    if (!meshwire_begin(fb_w, fb_h, 0)) return false;
    W.cam_only = true;
    return true;
}

bool meshwire_begin(u32 fb_w, u32 fb_h, u32 cap)
{
    if (W.on || !fb_w || !fb_h) return false;
    if (!W.e) W.e = malloc(sizeof *W.e * RAW_MAX);
    if (!W.keys) W.keys = malloc(sizeof *W.keys << HASH_BITS);
    if (!W.used) W.used = malloc((size_t)1 << HASH_BITS);
    if (!W.tag) W.tag = malloc(RAW_MAX);
    if (!W.e || !W.keys || !W.used || !W.tag) return false;
    memset(W.used, 0, (size_t)1 << HASH_BITS);
    W.cap = cap ? cap : 30000u;
    W.w = fb_w, W.h = fb_h;
    W.aspect = (f32)fb_w / (f32)fb_h;
    const f32 px = 2.5F * 2.0F / (f32)fb_h;   // an edge under ~2.5 pixels long is skipped (in NDC y units)
    W.min_len2 = px * px;
    W.n = 0, W.tris = 0, W.npal = 0, W.skipped = 0, W.have_vp = false, W.nvp = 0, W.cam_only = false;
    memset(W.nper, 0, sizeof W.nper);
    W.on = true;
    return true;
}

void meshwire_palette(const Mat43 *bones, u32 nbones)
{
    if (!W.on || !bones) return;
    if (nbones > RM_MAX_BONES) nbones = RM_MAX_BONES;
    if (nbones == 0) nbones = 1;
    memcpy(W.pal, bones, sizeof *bones * nbones);
    W.npal = nbones;
}

static u32 key_hash(const Key *k)
{
    u32 h = (u32)k->ax * 0x9E3779B1u ^ (u32)k->ay * 0x85EBCA77u ^ (u32)k->bx * 0xC2B2AE3Du ^ (u32)k->by * 0x27D4EB2Fu;
    h ^= h >> 15, h *= 0x2C1B3C6Du, h ^= h >> 12;
    return h & ((1u << HASH_BITS) - 1u);
}

static s32 q(f32 v) { return (s32)(v * 4096.0F + (v < 0.0F ? -0.5F : 0.5F)); }

// One edge between two projected points (x, y, z NDC; in front of the camera), wa / wb their world positions.
static void edge(const f32 *a, const f32 *b, const f32 *wa, const f32 *wb)
{
    const f32 dx = (b[0] - a[0]) * W.aspect, dy = b[1] - a[1];
    if (dx * dx + dy * dy < W.min_len2) return;
    // both ends off the same side of the screen: never in view
    if ((a[0] < -1.05F && b[0] < -1.05F) || (a[0] > 1.05F && b[0] > 1.05F) || (a[1] < -1.05F && b[1] < -1.05F) || (a[1] > 1.05F && b[1] > 1.05F))
        return;
    Key k = { q(a[0]), q(a[1]), q(b[0]), q(b[1]) };
    if (k.ax > k.bx || (k.ax == k.bx && k.ay > k.by)) k = (Key){ k.bx, k.by, k.ax, k.ay };   // (the ends kept as they came)
    u32 h = key_hash(&k);
    for (u32 probe = 0; probe < 64; probe++, h = (h + 1u) & ((1u << HASH_BITS) - 1u)) {
        if (!W.used[h]) {
            if (W.n >= RAW_MAX) return;   // (the unique count then reads RAW_MAX: the rest of the frame's are left out)
            W.used[h] = 1;
            W.keys[h] = k;
            W.tag[W.n] = (u8)W.cur;
            W.nper[W.cur]++;
            MeshWireEdge *e = &W.e[W.n++];
            memcpy(e->a, a, sizeof e->a);
            memcpy(e->b, b, sizeof e->b);
            memcpy(e->wa, wa, sizeof e->wa);
            memcpy(e->wb, wb, sizeof e->wb);
            return;
        }
        const Key *o = &W.keys[h];
        if (o->ax == k.ax && o->ay == k.ay && o->bx == k.bx && o->by == k.by) return;   // (seen)
    }
}

void meshwire_add(const MeshWireSrc *s, const RmDraw *d, u32 nd, const RmPart *p, u32 np, const u32 *parts, u32 nparts,
                  const f32 *vp, bool mirror)
{
    if (!W.on || !s || !d || !p || !vp) return;
    W.cur = W.nvp;
    for (u32 i = 0; i < W.nvp; i++)
        if (!memcmp(W.vps[i], vp, sizeof W.vps[i])) W.cur = i;
    if (W.cur == W.nvp) {
        if (W.nvp == 4) {   // (a fifth camera: left out)
            W.skipped++;
            return;
        }
        memcpy(W.vps[W.nvp++], vp, sizeof W.vps[0]);
    }
    if (W.cam_only) {   // (the camera alone: its draws' vertices counted, nothing transformed)
        for (u32 pi = 0; pi < nparts; pi++)
            if (parts[pi] < np)
                for (u32 k = 0; k < p[parts[pi]].ndraws; k++)
                    if (p[parts[pi]].first_draw + k < nd) W.nper[W.cur] += d[p[parts[pi]].first_draw + k].count;
        return;
    }
    for (u32 pi = 0; pi < nparts; pi++) {
        if (parts[pi] >= np) continue;
        const RmPart *pt = &p[parts[pi]];
        for (u32 k = 0; k < pt->ndraws; k++) {
            const u32 di = pt->first_draw + k;
            if (di >= nd) continue;
            const RmDraw *dr = &d[di];
            if (dr->first + dr->count > s->nv) continue;
            for (u32 t = 0; t + 2 < dr->count; t += 3) {
                f32 c[3][3], wp[3][3];
                bool ok = true;
                for (u32 j = 0; j < 3 && ok; j++) {
                    const u32 vi = dr->first + t + j;
                    const f32 *bp = &s->p[vi * 3];
                    f32 wx = bp[0], wy = bp[1], wz = bp[2];
                    if (W.npal) {   // (no palette given yet: bone space is world space)
                        const Mat43 *m = &W.pal[s->bone[vi] < W.npal ? s->bone[vi] : 0];
                        wx = bp[0] * m->m[0][0] + bp[1] * m->m[1][0] + bp[2] * m->m[2][0] + m->m[3][0];
                        wy = bp[0] * m->m[0][1] + bp[1] * m->m[1][1] + bp[2] * m->m[2][1] + m->m[3][1];
                        wz = bp[0] * m->m[0][2] + bp[1] * m->m[1][2] + bp[2] * m->m[2][2] + m->m[3][2];
                    }
                    wp[j][0] = wx, wp[j][1] = wy, wp[j][2] = wz;
                    const f32 cx = vp[0] * wx + vp[4] * wy + vp[8] * wz + vp[12];
                    const f32 cy = vp[1] * wx + vp[5] * wy + vp[9] * wz + vp[13];
                    const f32 cz = vp[2] * wx + vp[6] * wy + vp[10] * wz + vp[14];
                    const f32 cw = vp[3] * wx + vp[7] * wy + vp[11] * wz + vp[15];
                    if (cw <= 1e-4F) ok = false;   // behind the camera
                    else c[j][0] = cx / cw, c[j][1] = cy / cw, c[j][2] = cz / cw;
                }
                W.tris++;
                if (!ok) continue;
                f32 area = (c[1][0] - c[0][0]) * (c[2][1] - c[0][1]) - (c[2][0] - c[0][0]) * (c[1][1] - c[0][1]);
                if (mirror) area = -area;
                if ((dr->flags & RM_CULL_BACK) && area < 0.0F) continue;
                if ((dr->flags & RM_CULL_FRONT) && area > 0.0F) continue;
                edge(c[0], c[1], wp[0], wp[1]);
                edge(c[1], c[2], wp[1], wp[2]);
                edge(c[2], c[0], wp[2], wp[0]);
            }
        }
    }
}

bool meshwire_part_bounds(const MeshWireSrc *s, const RmDraw *d, u32 nd, const RmPart *p, u32 np, u32 part, const Mat43 *pal, u32 npal, f32 mn[3], f32 mx[3])
{
    if (!s || !d || !p || part >= np) return false;
    bool any = false;
    const RmPart *pt = &p[part];
    for (u32 k = 0; k < pt->ndraws; k++) {
        const u32 di = pt->first_draw + k;
        if (di >= nd || d[di].first + d[di].count > s->nv) continue;
        for (u32 vi = d[di].first; vi < d[di].first + d[di].count; vi++) {
            const f32 *bp = &s->p[vi * 3];
            f32 w[3] = { bp[0], bp[1], bp[2] };
            if (pal && npal) {
                const Mat43 *m = &pal[s->bone[vi] < npal ? s->bone[vi] : 0];
                for (int c = 0; c < 3; c++) w[c] = bp[0] * m->m[0][c] + bp[1] * m->m[1][c] + bp[2] * m->m[2][c] + m->m[3][c];
            }
            for (int c = 0; c < 3; c++) {
                if (!any || w[c] < mn[c]) mn[c] = w[c];
                if (!any || w[c] > mx[c]) mx[c] = w[c];
            }
            any = true;
        }
    }
    return any;
}

static f32 len2(const MeshWireEdge *e)
{
    const f32 dx = (e->b[0] - e->a[0]) * W.aspect, dy = e->b[1] - e->a[1];
    return dx * dx + dy * dy;
}
static int by_len_desc(const void *x, const void *y)
{
    const f32 a = len2(x), b = len2(y);
    return a < b ? 1 : a > b ? -1 : 0;
}

u32 meshwire_end(const MeshWireEdge **out, u32 *triangles, u32 *unique)
{
    if (triangles) *triangles = W.tris;
    if (unique) *unique = W.n;
    if (!W.on) {
        *out = NULL;
        return 0;
    }
    W.on = false;
    // the camera with the most edges is the frame's (the others' layers, a backdrop with its own, are left out: their
    // world ends wouldn't redraw in place through it)
    u32 best = 0;
    for (u32 i = 1; i < W.nvp; i++)
        if (W.nper[i] > W.nper[best]) best = i;
    if (W.nvp) {
        memcpy(W.vp, W.vps[best], sizeof W.vp), W.have_vp = true;
        u32 k = 0;
        for (u32 i = 0; i < W.n; i++)
            if (W.tag[i] == best) W.e[k++] = W.e[i];
        W.skipped += W.n - k;
        W.n = k;
    }
    if (W.n > W.cap) qsort(W.e, W.n, sizeof *W.e, by_len_desc);   // past the cap, the longest (the structure) stay
    *out = W.e;
    return W.n > W.cap ? W.cap : W.n;
}

bool meshwire_view_proj(f32 out[16])
{
    if (!W.have_vp) return false;
    memcpy(out, W.vp, sizeof W.vp);
    return true;
}

u32 meshwire_skipped(void) { return W.skipped; }   // (edges of other cameras, and a fifth camera's draws)
