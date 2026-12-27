// hit_dir.c — the hit effects' frame of ult_hitdir.h (claim ult.vfx.hit-dir) on synthetic inputs: the rotation the game logs for SYS_HIT_CUT / its shock /
// SYS_HIT_NORMAL_SHOCK from the hitbox angle alone (no attack reference joint) and from Cloud's sword joint (the inputs ultimatesim's SM_ULT_HITDIR_LOG=1 printed
// for sp_cloud_hit's first two hits; the expected rotations are the game's request log, pb_e2_cl/eden/s1, ticks 333 and 345). No game data.
#include "../ult_hitdir.h"

#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static bool near3(const float *a, float x, float y, float z, float tol)
{
    bool ok = fabsf(a[0] - x) <= tol && fabsf(a[1] - y) <= tol && fabsf(a[2] - z) <= tol;
    if (!ok) fprintf(stderr, "  got (%.4f, %.4f, %.4f), want (%.4f, %.4f, %.4f)\n", (double)a[0], (double)a[1], (double)a[2], (double)x, (double)y, (double)z);
    return ok;
}

static UltHitDirIn by_angle(float angle, float side)
{
    UltHitDirIn in;
    memset(&in, 0, sizeof in);
    in.angle_deg = angle, in.side = side, in.lr = -side;
    return in;
}

static UltHitDirIn cloud(const float a[3], const float u[3], const float v[3], const float ref[3], const float contact[3])
{
    UltHitDirIn in;
    memset(&in, 0, sizeof in);
    in.ref = true;
    memcpy(in.a, a, sizeof in.a), memcpy(in.u, u, sizeof in.u), memcpy(in.v, v, sizeof in.v);
    memcpy(in.ref_pos, ref, sizeof in.ref_pos), memcpy(in.contact, contact, sizeof in.contact);
    in.atk_x = -18.378F, in.lr = -1.0F, in.side = 1.0F, in.angle_deg = 75.0F, in.t = 0.4F, in.max_down_deg = 105.0F;
    return in;
}

int main(void)
{
    float r[3];
    // no reference joint: (0, -pi/2 f2, -a f2)
    UltHitDirIn in = by_angle(85.0F, 1.0F);   // Fox's side special on a fighter to his left (sp_fox_hit 351: (0, -1.571, -1.484))
    ult_hitdir_rot(&in, r);
    CHECK(near3(r, 0.0F, -1.5707964F, -1.4835299F, 1e-4F));
    in = by_angle(361.0F, -1.0F);   // Zelda's back air sends to the right (sp_zelda_nrm_dair_bair 601: (0, 1.571, 0))
    ult_hitdir_rot(&in, r);
    CHECK(near3(r, 0.0F, 1.5707964F, 0.0F, 1e-4F));
    in = by_angle(366.0F, 1.0F);   // a 366 box is taken as 366 degrees, not as Sakurai's 0 (sp_zelda_nrm_fsmash 468: (0, -1.571, -6.388))
    ult_hitdir_rot(&in, r);
    CHECK(near3(r, 0.0F, -1.5707964F, -6.3879f, 1e-3F));
    // Cloud's Cross Slash, his sword joint haver (axes Z, Y, X)
    {
        const float a[3] = { -0.35725F, -0.75236F, 0.55346F }, u[3] = { -0.93320F, 0.31212F, -0.17808F }, v[3] = { 0.03877F, 0.58011F, 0.81361F };
        const float ref[3] = { -20.5654F, 4.3883F, 6.6455F }, c[3] = { -33.8999F, 7.3003F, -0.4406F };
        in = cloud(a, u, v, ref, c);
        ult_hitdir_rot(&in, r);
        CHECK(near3(r, -1.1927264F, -0.9556076F, 1.5100851F, 0.03F));   // the game's log, tick 333
    }
    {
        const float a[3] = { -0.43287F, -0.65772F, -0.61646F }, u[3] = { -0.90060F, 0.28567F, 0.32759F }, v[3] = { 0.03936F, -0.69699F, 0.71600F };
        const float ref[3] = { -23.5272F, 9.8172F, -0.1011F }, c[3] = { -37.7280F, 11.5169F, 0.3584F };
        in = cloud(a, u, v, ref, c);
        ult_hitdir_rot(&in, r);
        CHECK(near3(r, 2.065763F, -0.72801673F, -1.7058469F, 0.03F));   // tick 345
    }
    {   // a slash straight down is laid at the max down angle (105 degrees from up) unless the victim stands on a passable floor
        const float a[3] = { 0.0F, -1.0F, 0.0F }, u[3] = { 1.0F, 0.0F, 0.0F }, v[3] = { 0.0F, 0.0F, 1.0F }, ref[3] = { 0.0F, 10.0F, 0.0F }, c[3] = { 0.0F, 0.0F, 0.0F };
        in = cloud(a, u, v, ref, c);
        in.atk_x = 0.0F;
        ult_hitdir_rot(&in, r);
        // D = (cos -15, -sin -15 .. ) laid: its z axis 15 degrees below the horizontal, toward +x (U.x >= 0)
        float cx = cosf(r[0]), sx = sinf(r[0]), cy = cosf(r[1]), sy = sinf(r[1]), cz = cosf(r[2]), sz = sinf(r[2]);
        float zx = cz * sy * cx + sz * sx, zy = sz * sy * cx - cz * sx;
        CHECK(fabsf(zx - 0.9659258F) < 1e-3F && fabsf(zy + 0.2588190F) < 1e-3F);
        in.passable = true;
        ult_hitdir_rot(&in, r);
        cx = cosf(r[0]), sx = sinf(r[0]), cy = cosf(r[1]), sy = sinf(r[1]), cz = cosf(r[2]), sz = sinf(r[2]);
        zy = sz * sy * cx - cz * sx;
        CHECK(zy < -0.99F);   // (not laid: straight down)
        (void)cy;
    }
    // the hit's side from the launch: the launch's x sign, turned back for a backward angle; vertical / no launch: the facing
    CHECK(ult_hitdir_side(-3.0F, 361.0F, -1.0F) == 1.0F);
    CHECK(ult_hitdir_side(-3.0F, 180.0F, 1.0F) == -1.0F);
    CHECK(ult_hitdir_side(0.0F, 45.0F, -1.0F) == 1.0F);
    CHECK(ult_hitdir_side(2.0F, 90.0F, 1.0F) == -1.0F);
    if (fails) fprintf(stderr, "%d failure(s)\n", fails);
    else printf("hit_dir: ok\n");
    return fails ? 1 : 0;
}
