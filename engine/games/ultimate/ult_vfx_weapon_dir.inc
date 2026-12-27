// Ultimate effects: weapon sprites that point along their flight, muzzle effects, held weapons. Included by ult_vfx.c (it uses UvInst);
// presentation only, nothing here touches the sim. Claims ult.vfx.w31d-*.

// A weapon's flight sprite (the emitters whose record byte 0x8AA is 3, the directional kind: Pit's arrow ef_pit_arrow00, the blasters' bolts) lies along
// the way the weapon moves: the angle (radians, in the view's right / up axes, as the streaks' `rz`) that turns the sprite's up axis onto the weapon's
// last step. False when the weapon stands still (no direction).
// ref: claim ult.vfx.w31d-flight-sprite (tier 4: the record's kind byte against the game's frames of sp_pit_arrow 340-350)
static bool wdir_flight_turn(const UvInst *in, const f32 R[3], const f32 U[3], f32 *rz)
{
    if (!in->art || !in->follow || !in->trn) return false;
    const f32 dx = in->trail[0][0] - in->trail[3][0], dy = in->trail[0][1] - in->trail[3][1], dz = in->trail[0][2] - in->trail[3][2];
    const f32 sx = dx * R[0] + dy * R[1] + dz * R[2], sy = dx * U[0] + dy * U[1] + dz * U[2];
    if (sx * sx + sy * sy < 1e-6F) return false;
    *rz = atan2f(-sx, sy);
    return true;
}

// Which flight sprite a texture is: 1 = the arrowhead (ef_pit_arrow00: a half head, top forward), 2 = the shaft streak (ef_pit_arrow01: bright at the top, a notched
// fade below; the quad hangs behind the weapon, its top at the weapon). 0 = not one.
static s32 wdir_flight_sprite(const char *tex)
{
    if (!strncmp(tex, "ef_pit_arrow00", 14)) return 1;
    if (!strncmp(tex, "ef_pit_arrow01", 14)) return 2;
    return 0;
}

// The sprites' quad in world units (fitted to the game's frames of sp_pit_arrow 341-345: a white head about 3.5 long, a thin bright shaft about 18 long). Guesses, claim
// ult.vfx.w31d-flight-sprite.
static void wdir_flight_size(s32 kind, f32 *w, f32 *h)
{
    f32 v[4] = { 2.2F, 9.0F, 0.9F, 18.0F };
    *w = v[kind == 1 ? 0 : 2], *h = v[kind == 1 ? 1 : 3];
}

// Muzzle effects (the SHOT set a weapon script requests on the fighter's root joint at the moment of firing): their frame is turned a quarter about z from the
// effect frame of the root joint: the ring's "ground" plane (kind 4) is perpendicular to the barrel and the burst sprites (kind 6) have their top along the barrel.
// Read off the game's frames of sp_falco_blaster 328-333 (a ring standing across the barrel, a spiky burst fanned forward), claim ult.vfx.w31d-muzzle-frame (tier 4).
static bool wdir_muzzle(const char *handle)
{
    static const char *const kNames[] = { "FALCO_BLASTER_SHOT", "FOX_BLASTER_SHOT", "WOLF_BLASTER_SHOT" };
    for (u32 i = 0; i < sizeof kNames / sizeof *kNames; i++)
        if (!strcmp(handle, kNames[i])) return true;
    return false;
}
static void wdir_muzzle_axes(f32 ax[3][3])
{
    for (int a = 0; a < 3; a++) {   // (the root joint's frame: x sideways, y up, z forward -> x up, y forward, z sideways)
        const f32 side = ax[0][a], up = ax[1][a], fwd = ax[2][a];
        ax[0][a] = up, ax[1][a] = fwd, ax[2][a] = side;
    }
}
