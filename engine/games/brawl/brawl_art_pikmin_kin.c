// brawl_art_pikmin_kin.c — Olimar's Pikmin: the kinetic types 32..57 (wnPikminKineticTransactor::changeKinetic, ft_pikmin.rel m113:1dab8) and the update of
// the main energy by type (m113:20b38). Claim brawl.pikmin.kinetic.
//
// The Pikmin has one main energy (id 0, a soKineticEnergyNormal: BrawlArtExt.mo) and a gravity energy (BrawlArtExt.gy), both off until a type turns them on
// (en_on bit 0 and bit 2). A type sets the energy's speed, acceleration, stable speed, brake and limit from the weapon's constants and the speed the last type
// left (Kinetic.getSumSpeed). The types that follow a target (the trail, LA-Float 4 / 5) clamp their speed to the distance left.
#include "brawl_pikmin_int.h"
#include "brawl_article_int.h"
#include "brawl_status.h"
#include "brawl_math.h"

void brawl_pk_sum_speed(const BrawlArtExt *x, f32 out[2])
{
    out[0] = (x->en_on & 1u) ? x->mo.speed[0] : 0.0F;
    out[1] = ((x->en_on & 1u) ? x->mo.speed[1] : 0.0F) + ((x->en_on & 4u) ? x->gy[0] : 0.0F);
}

// m113:226dc: the follow acceleration, slower when away (LA-Bit 3: IC 4042), grown by the Pikmin's size stage (LA-Basic 8: IC 4008 / 4009)
static f32 base_spd(const BrawlArtExt *x, const BrawlArticleDef *d)
{
    f32 v = pk_la_bit(x, 3) ? brawl_pk_f(d, 4042) : brawl_pk_f(d, 4038);
    if (LAI(x, 8) == 1) v *= brawl_pk_f(d, 4008);
    else if (LAI(x, 8) == 2) v *= brawl_pk_f(d, 4009);
    return v;
}
static f32 stab_spd(const BrawlArtExt *x, const BrawlArticleDef *d) { return pk_la_bit(x, 3) ? brawl_pk_f(d, 4043) : brawl_pk_f(d, 4039); }   // m113:22580
static f32 brk_spd(const BrawlArtExt *x, const BrawlArticleDef *d) { return pk_la_bit(x, 3) ? brawl_pk_f(d, 4044) : brawl_pk_f(d, 4040); }    // m113:225f4
static f32 lim_spd(const BrawlArtExt *x, const BrawlArticleDef *d) { return pk_la_bit(x, 3) ? brawl_pk_f(d, 4045) : brawl_pk_f(d, 4041); }    // m113:22668

// a new soKineticEnergyNormal at rest (m113:1e0a0 with zeros, -1 for stable and limit) copied over the energy
static void mo_fresh(BrawlArtExt *x)
{
    memset(&x->mo, 0, sizeof x->mo);
    x->mo.stable[0] = x->mo.stable[1] = -1.0F;
    x->mo.limit[0] = x->mo.limit[1] = -1.0F;
}

static void grav_set(BrawlArtExt *x, f32 speed, f32 accel, f32 limit)
{
    x->gy[0] = speed;
    x->gy[1] = accel;
    x->gy[2] = limit;
    x->en_on |= 4u;
}

static bool tiny(f32 v) { return sm_absf(v) < 1e-05F; }

// Vec2f::normalize then m113:1e5b8 (scale): a vector set to a length
static void vec_len(f32 v[2], f32 len)
{
    f32 l = sm_sqrtf(v[0] * v[0] + v[1] * v[1]);
    if (l > 0.0F) {
        v[0] = v[0] / l * len;
        v[1] = v[1] / l * len;
    } else {
        v[0] = v[1] = 0.0F;
    }
}

void brawl_pk_kin_setup(World *w, Entity *a, s32 type)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (!d) return;
    f32 sum[2];
    brawl_pk_sum_speed(x, sum);
    f32 lr = (f32)a->posture.facing;
    f32 sc = a->posture.scale > 0.0F ? a->posture.scale : 1.0F;
    x->pk_kin = (u8)type;
    x->pk_tr[0] = x->pk_tr[1] = 0.0F;
    x->en_on &= 16u;   // (a launch's wind energy goes on through the statuses)
    x->mo.mode = type;
    switch (type) {
    case 32: {   // the pop out of the ground: a drift to the side (IC 4010, or 4012 for the Entry's), thrown up at IC 4011
        f32 f = pk_ra_bit(x, 0) ? brawl_pk_f(d, 4012) : brawl_pk_f(d, 4010);
        if (lr >= 0.0F) f = -f;
        mo_fresh(x);
        x->mo.speed[0] = f;
        x->en_on |= 1u;
        grav_set(x, brawl_pk_f(d, 4011), -brawl_pk_f(d, 4052), brawl_pk_f(d, 4053));
        break;
    }
    case 33: case 34: {   // run after the trail
        f32 sp[2] = { sum[0], sum[1] };
        if (LAI(x, 17) & 1) {
            f32 t6 = LAF(x, 7);
            if (lr * t6 >= 0.0F) {
                f32 t8 = brawl_pk_f(d, 4046);
                if (sm_sqrtf(sum[0] * sum[0] + sum[1] * sum[1]) < t8) {
                    if (tiny(sp[0]) && tiny(sp[1])) {
                        sp[0] = lr < 0.0F ? -1.0F : 1.0F;
                        sp[1] = 0.0F;
                    }
                    vec_len(sp, t8);
                }
            }
        }
        x->mo.speed[0] = sp[0];
        x->mo.speed[1] = sp[1];
        x->mo.stable[0] = stab_spd(x, d); x->mo.stable[1] = 0.0F;
        x->mo.brake[0] = brk_spd(x, d); x->mo.brake[1] = 0.0F;
        x->mo.limit[0] = lim_spd(x, d); x->mo.limit[1] = 0.0F;
        f32 f = base_spd(x, d);
        x->mo.accel[0] = lr < 0.0F ? -f : f;
        x->mo.accel[1] = 0.0F;
        x->en_on |= 1u;
        break;
    }
    case 35: {   // the air follow
        f32 sp[2] = { sum[0], sum[1] };
        if (sm_sqrtf(sum[0] * sum[0] + sum[1] * sum[1]) < brawl_pk_f(d, 4046)) {
            if (tiny(sp[0]) && tiny(sp[1])) { sp[0] = 1.0F; sp[1] = 0.0F; }
            vec_len(sp, brawl_pk_f(d, 4046));
        }
        x->mo.speed[0] = sp[0];
        x->mo.speed[1] = sp[1];
        x->mo.stable[0] = x->mo.stable[1] = brawl_pk_f(d, 4039);
        x->mo.brake[0] = x->mo.brake[1] = brawl_pk_f(d, 4040);
        x->mo.limit[0] = x->mo.limit[1] = brawl_pk_f(d, 4041);
        x->mo.accel[0] = brawl_pk_f(d, 4038);
        x->mo.accel[1] = 0.0F;
        x->en_on |= 1u;
        break;
    }
    case 36: case 52: {   // stand / water: the old speed braking away
        mo_fresh(x);
        x->mo.speed[0] = sum[0];
        x->mo.speed[1] = sum[1];
        x->mo.stable[0] = x->mo.stable[1] = 0.0F;
        x->mo.brake[0] = brawl_pk_f(d, 4040); x->mo.brake[1] = 0.0F;
        x->mo.limit[0] = brawl_pk_f(d, 4041); x->mo.limit[1] = 0.0F;
        x->en_on |= 1u | 8u;   // (bit 3: the jostle energy, which the stand's kinetic type carries: the probe, the Pikmin in 5 (type 0) are pushed in nothing but moved in 0 and 9)
        if (type == 52) grav_set(x, sum[1], 0.0F, -1.0F);
        break;
    }
    case 37: {   // the turn: pushed against its facing
        x->mo.speed[0] = sum[0];
        x->mo.speed[1] = sum[1];
        x->mo.stable[0] = stab_spd(x, d); x->mo.stable[1] = 0.0F;
        x->mo.brake[0] = brk_spd(x, d); x->mo.brake[1] = 0.0F;
        x->mo.limit[0] = lim_spd(x, d); x->mo.limit[1] = 0.0F;
        f32 f = base_spd(x, d);
        x->mo.accel[0] = lr > 0.0F ? -f : f;
        x->mo.accel[1] = 0.0F;
        x->en_on |= 1u;
        break;
    }
    case 38: {
        x->mo.speed[0] = sum[0];
        x->mo.speed[1] = sum[1];
        x->mo.stable[0] = brawl_pk_f(d, 4039); x->mo.stable[1] = 0.0F;
        x->mo.brake[0] = brawl_pk_f(d, 4040); x->mo.brake[1] = 0.0F;
        x->mo.limit[0] = brawl_pk_f(d, 4041); x->mo.limit[1] = 0.0F;
        f32 f = brawl_pk_f(d, 4047) + brawl_pk_f(d, 4038);
        x->mo.accel[0] = lr > 0.0F ? -f : f;
        x->mo.accel[1] = 0.0F;
        x->en_on |= 1u;
        break;
    }
    case 39: case 54: case 55: {   // the x speed it had, falling (39, 55) or not (54)
        if (x->status == 30) {   // the dying Pikmin's soul (action 30): drifts off against its facing at 0.2 to 0.6 (the probe: 0.4 for most, 0.3 / 0.2 / 0.6 for others, claim
            mo_fresh(x);          // brawl.pikmin.die-drift) and rises and falls by its motion's own translation, no gravity energy
            x->mo.speed[0] = lr < 0.0F ? 0.4F : -0.4F;
            x->en_on |= 1u;
            grav_set(x, 1.65F, -0.0675F, 5.0F);   // its rise: up 1.65 a tick slowing by 0.0675 (the probe's arcs peak 24 ticks on, 20 up; claim brawl.pikmin.die-drift)
            break;
        }
        if (type == 39) {
            x->mo.speed[0] = sum[0];
            x->mo.speed[1] = 0.0F;
            x->mo.accel[0] = x->mo.accel[1] = 0.0F;
            x->mo.stable[0] = stab_spd(x, d); x->mo.stable[1] = 0.0F;
            x->mo.brake[0] = brk_spd(x, d); x->mo.brake[1] = 0.0F;
            x->mo.limit[0] = lim_spd(x, d); x->mo.limit[1] = 0.0F;
        } else {
            mo_fresh(x);
            x->mo.speed[0] = sum[0];
        }
        x->en_on |= 1u;
        if (type != 54) grav_set(x, sum[1], -brawl_pk_f(d, 4052), brawl_pk_f(d, 4053));
        break;
    }
    case 40: case 41: {   // the jump: the x speed kept, up at IC 4050 (4051 for 41)
        x->mo.speed[0] = sum[0];
        x->mo.speed[1] = 0.0F;
        x->mo.accel[0] = x->mo.accel[1] = 0.0F;
        x->mo.stable[0] = stab_spd(x, d); x->mo.stable[1] = 0.0F;
        x->mo.brake[0] = brk_spd(x, d); x->mo.brake[1] = 0.0F;
        x->mo.limit[0] = lim_spd(x, d); x->mo.limit[1] = 0.0F;
        x->en_on |= 1u;
        grav_set(x, type == 40 ? brawl_pk_f(d, 4050) : brawl_pk_f(d, 4051), -brawl_pk_f(d, 4052), brawl_pk_f(d, 4053));
        break;
    }
    case 42: case 45: mo_fresh(x); x->en_on |= 1u; break;   // at rest
    case 43: {
        f32 f = brawl_pk_f(d, 4014);
        if (lr < 0.0F) f = -f;
        mo_fresh(x);
        x->mo.speed[0] = f * sc;
        f = brawl_pk_f(d, 4015);
        if (lr < 0.0F) f = -f;
        x->mo.accel[0] = f * sc;
        x->mo.stable[0] = brawl_pk_f(d, 4016);
        x->mo.brake[0] = brawl_pk_f(d, 4017);
        x->mo.limit[0] = brawl_pk_f(d, 4018);
        x->en_on |= 1u;
        grav_set(x, brawl_pk_f(d, 4019), -brawl_pk_f(d, 4020), brawl_pk_f(d, 4053));
        break;
    }
    case 44: {   // a fall at the numbers of its own
        f32 t4 = brawl_pk_f(d, 4021), t5 = brawl_pk_f(d, 4022);
        mo_fresh(x);
        x->en_on |= 1u;
        grav_set(x, sc < 1.0F ? t4 * sc : t4, sc < 1.0F ? -t5 * sc : -t5, -brawl_pk_f(d, 4023));
        break;
    }
    case 46: {   // thrown (m113:1fa18): the throw's x and y speeds (IC 4057, 4059; the Entry's Pikmin x IC 4024), turned by the aim (RA-Float 0)
        f32 v[2] = { brawl_pk_f(d, 4057), brawl_pk_f(d, 4059) };
        if (pk_ra_bit(x, 0)) v[0] *= brawl_pk_f(d, 4024);
        if (lr < 0.0F) v[0] = -v[0];
        if (sc < 1.0F) { v[0] *= sc; v[1] *= sc; }
        f32 ang = x->ra_float[0];
        if (ang != 0.0F) {
            f32 sn, cs;
            brawl_sincos_rad(-ang, &sn, &cs);
            f32 nx = v[0] * cs - v[1] * sn, ny = v[0] * sn + v[1] * cs;
            v[0] = nx;
            v[1] = ny;
            if (v[0] * lr < 0.0F) v[0] = v[1] = 0.0F;
        }
        mo_fresh(x);
        x->mo.speed[0] = v[0];
        x->mo.limit[0] = brawl_pk_f(d, 4058);
        x->mo.limit[1] = -1.0F;
        x->en_on |= 1u;
        grav_set(x, v[1], -brawl_pk_f(d, 4052), brawl_pk_f(d, 4053));
        break;
    }
    case 47: {
        mo_fresh(x);
        x->mo.speed[0] = sum[0];
        x->mo.speed[1] = sum[1];
        x->mo.stable[0] = x->mo.stable[1] = 0.0F;
        x->mo.brake[0] = x->mo.brake[1] = brawl_pk_f(d, 4040);
        x->mo.limit[0] = x->mo.limit[1] = brawl_pk_f(d, 4041);
        x->en_on |= 1u;
        break;
    }
    case 48: mo_fresh(x); x->en_on |= 1u; grav_set(x, 3.0F, -0.005F, 0.0F); break;
    case 49: {
        mo_fresh(x);
        f32 f = brawl_pk_f(d, 4060) * sc;
        x->mo.speed[0] = lr < 0.0F ? -f : f;
        x->mo.accel[0] = brawl_pk_f(d, 4061) * (lr < 0.0F ? -1.0F : 1.0F) * sc;
        x->mo.brake[0] = brawl_pk_f(d, 4062);
        x->mo.limit[0] = brawl_pk_f(d, 4063);
        x->mo.limit[1] = 0.0F;
        x->en_on |= 1u;
        break;
    }
    case 50: {
        mo_fresh(x);
        f32 f = brawl_pk_f(d, 4056);
        x->mo.speed[0] = lr >= 0.0F ? -f : f;
        x->en_on |= 1u;
        break;
    }
    case 51: {
        mo_fresh(x);
        f32 f = brawl_pk_f(d, 4025);
        x->mo.speed[0] = lr < 0.0F ? -f : f;
        x->en_on |= 1u;
        grav_set(x, brawl_pk_f(d, 4026), -brawl_pk_f(d, 4052), brawl_pk_f(d, 4053));
        break;
    }
    case 53: {   // the water's float
        x->mo.speed[0] = sum[0];
        x->mo.speed[1] = 0.0F;
        x->mo.stable[0] = x->mo.stable[1] = brawl_pk_f(d, 4039);
        x->mo.brake[0] = x->mo.brake[1] = brawl_pk_f(d, 4040);
        x->mo.limit[0] = x->mo.limit[1] = brawl_pk_f(d, 4041);
        x->en_on |= 1u;
        grav_set(x, sum[1], 0.0F, brawl_pk_f(d, 4041));
        break;
    }
    case 56: grav_set(x, sum[1], -brawl_pk_f(d, 4052), brawl_pk_f(d, 4053)); break;   // falling with the y speed it had
    case 57: grav_set(x, 0.0F, -brawl_pk_f(d, 4052), brawl_pk_f(d, 4053)); break;    // starting to fall
    default:   // wnKineticTransactor::changeKinetic's own types (0 .. 31): nothing moves
        mo_fresh(x);
        x->gy[0] = x->gy[1] = 0.0F;
        x->gy[2] = -1.0F;
        break;
    }
    x->speed[0] = (x->en_on & 1u) ? x->mo.speed[0] : 0.0F;   // (the trace's vel: the main energy's speed, there as the type is set)
    x->speed[1] = (x->en_on & 1u) ? x->mo.speed[1] : 0.0F;
}

// ref: m113:20b38 — one frame of the main energy by the type in force. The types that go to a target (LA-Float 4 / 5) clamp the speed to the distance left, so
// a Pikmin on the trail sits exactly on it.
void brawl_pk_kin_update(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (!d) return;
    f32 lr = (f32)a->posture.facing;
    f32 dx = LAF(x, 4) - a->posture.pos.x, dy = LAF(x, 5) - a->posture.pos.y;
    f32 dist2 = dx * dx + dy * dy;
    if (x->en_on & 1u) {
        switch (x->pk_kin) {
        case 33:   // m113:20d1c
        case 50:   // m113:21da8
            if (dist2 == 0.0F) {
                x->mo.speed[0] = x->mo.speed[1] = 0.0F;
            } else {
                brawl_energy_normal_update(&x->mo);
                if (x->mo.speed[0] * x->mo.speed[0] + x->mo.speed[1] * x->mo.speed[1] > dist2) {
                    vec_len(x->mo.speed, sm_sqrtf(dist2));
                }
            }
            break;
        case 34:   // m113:2114c: only toward a target ahead of it
            if (dist2 == 0.0F) {
                x->mo.speed[0] = x->mo.speed[1] = 0.0F;
            } else if (dx * lr < 0.0F) {
                x->mo.speed[0] = x->mo.speed[1] = 0.0F;
            } else {
                brawl_energy_normal_update(&x->mo);
                if (x->mo.speed[0] * x->mo.speed[0] + x->mo.speed[1] * x->mo.speed[1] > dist2) vec_len(x->mo.speed, 0.05F * sm_sqrtf(dist2));
            }
            break;
        case 37: {   // m113:20ed0
            if (dist2 == 0.0F) {
                x->mo.speed[0] = x->mo.speed[1] = 0.0F;
            } else {
                f32 f = base_spd(x, d);
                if ((LAI(x, 17) & 2) || pk_ra_bit(x, 0)) f += brawl_pk_f(d, 4047);
                if (lr > 0.0F) f = -f;
                x->mo.accel[0] = f;
                x->mo.accel[1] = 0.0F;
                brawl_energy_normal_update(&x->mo);
                if (x->mo.speed[0] * x->mo.speed[0] + x->mo.speed[1] * x->mo.speed[1] > dist2) vec_len(x->mo.speed, sm_sqrtf(dist2));
            }
            break;
        }
        case 39: case 40: case 41: {   // m113:2172c: toward the target's x (one to its side), the stable speed falling with the distance
            f32 side = (LAI(x, 17) & 16) ? 1.0F : -1.0F;
            f32 dd = (LAF(x, 4) + side) - a->posture.pos.x;
            if (dd == 0.0F) {
                x->mo.speed[0] = x->mo.speed[1] = 0.0F;
            } else {
                f32 ad = sm_absf(dd);
                f32 lim = brawl_pk_f(d, 4005);
                x->mo.stable[0] = ad >= lim ? brawl_pk_f(d, 4039) : ad / lim * brawl_pk_f(d, 4039);
                x->mo.stable[1] = 0.0F;
                f32 s = brawl_pk_f(d, 4038);
                x->mo.accel[0] = dd < 0.0F ? -s : s;
                x->mo.accel[1] = 0.0F;
                brawl_energy_normal_update(&x->mo);
                if (x->mo.speed[0] * x->mo.speed[0] + x->mo.speed[1] * x->mo.speed[1] > dd * dd) {
                    x->mo.speed[0] = dd;
                    x->mo.speed[1] = 0.0F;
                }
            }
            break;
        }
        case 42: case 48: {   // m113:219e8: to the target in LA-Basic 10 frames
            f32 dist = sm_sqrtf(dist2);
            if (dist == 0.0F) {
                x->mo.speed[0] = x->mo.speed[1] = 0.0F;
            } else {
                s32 n = LAI(x, 10) <= 0 ? 1 : LAI(x, 10);
                f32 v[2] = { dx, dy };
                if (n > 1) vec_len(v, dist / (f32)n);
                x->mo.speed[0] = v[0];
                x->mo.speed[1] = v[1];
            }
            break;
        }
        case 44:   // m113:220dc: a drift to the side while RA-Basic 0 counts
            x->mo.speed[0] = x->ra_int[0] >= 0 ? ((LAI(x, 17) & 16) ? 0.1F : -0.1F) : 0.0F;
            x->mo.speed[1] = 0.0F;
            brawl_energy_normal_update(&x->mo);
            break;
        case 35: {   // m113:21334: the air follow aims its speed at the place it makes for each frame (a speed of its own length), pushes toward it and stops on it
            if (dist2 == 0.0F) {
                x->mo.speed[0] = x->mo.speed[1] = 0.0F;
                break;
            }
            f32 dist = sm_sqrtf(dist2), dir[2] = { dx / dist, dy / dist };
            s32 fl = LAI(x, 17);
            if (fl & 12) {
                x->mo.speed[0] = dx;
                x->mo.speed[1] = dy;
                x->mo.accel[0] = x->mo.accel[1] = 0.0F;
                x->mo.stable[0] = x->mo.stable[1] = (fl & 4) ? brawl_pk_f(d, 4039) : -1.0F;
                x->mo.limit[0] = x->mo.limit[1] = (fl & 4) ? brawl_pk_f(d, 4041) : -1.0F;
            } else {
                x->mo.stable[0] = x->mo.stable[1] = brawl_pk_f(d, 4039);
                x->mo.limit[0] = x->mo.limit[1] = brawl_pk_f(d, 4041);
                f32 sl = sm_sqrtf(x->mo.speed[0] * x->mo.speed[0] + x->mo.speed[1] * x->mo.speed[1]);
                if (sl != 0.0F) {
                    x->mo.speed[0] = dir[0] * sl;
                    x->mo.speed[1] = dir[1] * sl;
                }
                x->mo.accel[0] = dir[0] * brawl_pk_f(d, 4038);
                x->mo.accel[1] = dir[1] * brawl_pk_f(d, 4038);
            }
            brawl_energy_normal_update(&x->mo);
            if (x->mo.speed[0] * x->mo.speed[0] + x->mo.speed[1] * x->mo.speed[1] > dist2) {
                x->mo.speed[0] = dir[0] * dist;
                x->mo.speed[1] = dir[1] * dist;
            }
            break;
        }
        case 45: {   // m113:21b84: the motion's own translation (Motion.updateTransMoveSpeed): the model's first bone moves along; each frame it goes on by the step from the last
            Mat43 m[64];
            u32 nb = brawl_art_pose_at(w, a, x->frame, m);
            f32 cx = 0.0F, cy = 0.0F;
            if (nb > 4) {
                cx = m[4].m[3][0] - m[0].m[3][0];
                cy = m[4].m[3][1] - m[0].m[3][1];
            }
            // (in the model's own axes: the step goes the way it faces now, a Pikmin that turns round in its motion goes on smoothly)
            f32 fl = a->posture.facing < 0 ? -1.0F : 1.0F;
            f32 cm = cx * fl;
            x->mo.speed[0] = (cm - x->pk_tr[0]) * fl;
            x->mo.speed[1] = cy - x->pk_tr[1];
            x->pk_tr[0] = cm;
            x->pk_tr[1] = cy;
            break;
        }
        default:
            brawl_energy_normal_update(&x->mo);
            break;
        }
    }
    if (x->en_on & 16u) {   // the launch's wind: braked 0.05 a tick along itself, gone at none
        f32 l = sm_sqrtf(x->pk_wind[0] * x->pk_wind[0] + x->pk_wind[1] * x->pk_wind[1]);
        if (l <= 0.05F) {
            x->pk_wind[0] = x->pk_wind[1] = 0.0F;
            x->en_on &= ~16u;
        } else {
            x->pk_wind[0] -= x->pk_wind[0] / l * 0.05F;
            x->pk_wind[1] -= x->pk_wind[1] / l * 0.05F;
        }
    }
    if (x->en_on & 4u) {
        f32 v = x->gy[0] + x->gy[1];
        if (v < 0.0F && x->gy[2] > 0.0F && sm_absf(v) > sm_absf(x->gy[2])) v = -x->gy[2];
        x->gy[0] = v;
    }
}
