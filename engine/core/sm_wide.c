// sm_wide.c — see sm_wide.h
#include "sm_wide.h"

void sm_wide_mat43_body(Mat43 *m, f32 k, f32 ox, f32 oz)
{
    for (int r = 0; r < 3; r++) m->m[r][0] *= k, m->m[r][2] *= k;
    m->m[3][0] = sm_wide_px(k, ox, m->m[3][0]);
    m->m[3][2] = sm_wide_px(k, oz, m->m[3][2]);
}

void sm_wide_mat43_head(Mat43 *m, f32 shift_x, f32 shift_z) { m->m[3][0] += shift_x, m->m[3][2] += shift_z; }

void sm_wide_mtx34_body(f32 (*m)[4], f32 k, f32 ox, f32 oz)
{
    for (int c = 0; c < 3; c++) m[0][c] *= k, m[2][c] *= k;
    m[0][3] = sm_wide_px(k, ox, m[0][3]);
    m[2][3] = sm_wide_px(k, oz, m[2][3]);
}

void sm_wide_mtx34_head(f32 (*m)[4], f32 shift_x, f32 shift_z) { m[0][3] += shift_x, m[2][3] += shift_z; }

// How deep the subtree of joint r reaches (r alone: 1), capped at `cap`.
static u32 depth_of(u32 n, const s16 *parent, const u8 *present, s32 r, u32 cap)
{
    u32 best = 1;
    for (u32 j = 0; j < n && best < cap; j++) {
        if (present && !present[j]) continue;
        u32 d = 1;
        s32 a = (s32)j;
        for (; a >= 0 && a != r && d <= n; a = parent[a]) d++;
        if (a == r && d > best) best = d;
    }
    return best < cap ? best : cap;
}

s32 sm_wide_find_neck(u32 n, const s16 *parent, const u8 *present, const f32 *y) { return sm_wide_find_neck_limbs(n, parent, present, y, 1); }

s32 sm_wide_find_neck_limbs(u32 n, const s16 *parent, const u8 *present, const f32 *y, u32 limb)
{
    s32 tip = -1;
    for (u32 j = 0; j < n; j++) {
        if (present && !present[j]) continue;
        if (tip < 0 || y[j] > y[tip]) tip = (s32)j;
    }
    if (tip < 0) return -1;
    s32 path[256];
    u32 len = 0;
    for (s32 j = tip; j >= 0 && len < 256; j = parent[j]) path[len++] = j;
    // path[0] is the tip, path[len - 1] the root: walk root to tip
    s32 chest = -1;
    for (u32 i = len; i-- > 1;) {
        const s32 p = path[i], on = path[i - 1];
        u32 off = 0;
        for (u32 j = 0; j < n; j++) off += (!present || present[j]) && parent[j] == p && (s32)j != on && (limb <= 1 || depth_of(n, parent, present, (s32)j, limb) >= limb);
        if (off >= 2) chest = (s32)i;
    }
    if (chest > 0) return path[chest - 1];
    if (len < 2) return -1;
    return path[len / 4];   // no fork on the way up (a body without arms): the top quarter of the chain
}

void sm_wide_head_mask(u32 n, const s16 *parent, const u8 *present, s32 neck, u8 *mask)
{
    for (u32 j = 0; j < n; j++) {
        mask[j] = 0;
        if (neck < 0 || (present && !present[j])) continue;
        s32 a = (s32)j;
        for (u32 s = 0; a >= 0 && s < n; s++, a = parent[a])
            if (a == neck) { mask[j] = 1; break; }
    }
}
