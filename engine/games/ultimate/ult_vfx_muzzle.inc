// Ultimate effects: muzzle effects against the game's frames of sp_fox_blaster 350-356. Included by ult_vfx.c after ult_vfx_weapon_dir.inc; presentation
// only. Claims ult.vfx.w32d-*.

// A blaster muzzle's ring (emitter ring1: a flat disc mesh of radius 27, texture ef_fox_line03 / the Falco and Wolf equivalents: a 128 x 512 sheet whose column about
// u 0.62 is a thin white crescent with a soft glow to its left). The mesh's own uv is the angle around the disc (u) and 0.5 / 1.0 (v: centre / rim), which puts the
// crescent nowhere (the ring was invisible). The game draws a purple glowing disc with a bright white rim: radius picks the sheet's column (glow in the middle,
// the crescent at the rim), v stays in the middle of the crescent. Tier 4 (the frames), the column range is a fit.
static bool muzzle_muzzle_ring(const char *handle) { return !strcmp(handle, "FOX_BLASTER_SHOT"); }   // (Wolf's and Falco's sheets are other textures: a blue block with this column range)
static void muzzle_ring_uv(const f32 p[3], f32 uv[2])
{
    static f32 u0 = -1.0F, u1, vv;
    if (u0 < 0.0F) {
        u0 = 0.40F, u1 = 0.62F, vv = 0.5F;
    }
    const f32 r = fminf(1.0F, sqrtf(p[0] * p[0] + p[2] * p[2]) / 27.0F);
    uv[0] = u0 + (u1 - u0) * r, uv[1] = vv;
}

// The muzzle's place: the request's offset (0, 8.3, 9.5) puts the effect at the barrel's tip; the game's ring stands about 5.5 units behind it (PB-E8-FOX frames of
// sp_fox_blaster 352-355, after the root frame's axes changed: the round-32d +9 was fitted under axes that put "forward" on the camera's axis).
// Tier 2 (by eye).
static void muzzle_muzzle_shift(const char *handle, const f32 ax[3][3], f32 pos[3])
{
    (void)handle;
    f32 d = -5.5F;
    for (int a = 0; a < 3; a++) pos[a] += ax[1][a] * d;
}

// The muzzle burst (emitter shot1: four planes in a cone, 5 wide and 6.65 long in the mesh): the game's burst at 352-355 is a dense fan about 28 units long and
// 14 wide (ours: 15 x 3), so the mesh is widened and lengthened. Tier 4 for the size (frames), the factors are fitted by eye.
static void muzzle_shot_scale(f32 S[3])
{
    f32 w = 1.5F, l = 1.6F;
    S[0] *= w, S[1] *= l, S[2] *= w;
}
