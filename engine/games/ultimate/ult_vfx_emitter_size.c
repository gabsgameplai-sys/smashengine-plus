// Ultimate effects: see ult_vfx_emitter_size.h. Presentation only. Values marked "fit" are read off Eden frames, not decoded.
#include "ult_vfx_emitter_size.h"

f32 esize_emitter_world(f32 key, f32 base, f32 size, u32 kind_8c4)
{
    if (!(base > 0.0F)) base = 1.0F;
    return key * base * size * (kind_8c4 ? ESIZE_PLANE : 1.0F);
}

bool esize_ko_star(int f, f32 *width, f32 rgb[3])
{
    // (fit, ult30b/ko 553-557 at about 14.5 px a unit, Hero as the ruler; request size 1.19: 60 / 290 / 255 / 170 / 130 px)
    static const f32 w[5] = { 4.0F, 20.0F, 17.5F, 12.0F, 9.0F };
    static const f32 c[5][3] = { { 1, 1, 1 }, { 1, 1, 1 }, { 1, 1, 1 }, { 1.0F, 0.92F, 0.0F }, { 1.0F, 0.75F, 0.0F } };
    if (f < 0 || f >= 5) return false;
    *width = w[f] / 1.19F;
    for (int i = 0; i < 3; i++) rgb[i] = c[f][i];
    return true;
}
