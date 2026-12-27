// brawl_ft_linklasso.c — Link's and Toon Link's Clawshot as the air tether: how long the hook reaches for the ledge (Air_Lasso_Reach), whether
// it falls short (Air_Lasso_Failure), how deep under the ledge they hang and how they swing there (Air_Lasso_Hang), and how they climb the
// chain (Air_Lasso_Rewind) to Cliff_Wait.
//
// The game's chain is a Havok rope (wnLassoStatusUniqProcessReach::execFixPos 0x808E8FC4 grows the hook toward the ledge until it is as long
// as the distance, or fails it at the chain's last node; wnLassoStatusUniqProcessHang / HangRewind hold and reel it), which the sim does not
// run (divergence brawl.tether.hook-model). What is here are fits of the probe's 35 presses under Final Destination's right ledge
// (tests/brawl/tether_link_zair_ledge*, tether_toonlink_zair_ledge*; claim brawl.link.air-tether):
//  - Reach lasts a number of frames by the distance from 12 above the fighter's feet to the ledge point when it starts (Link: 1, 2, 4, 5,
//    and 6 is the chain's end: Failure; Toon Link 1 to 4, farther the move's ledge box does not find the ledge);
//  - the chain then has R nodes, R = round((d - c) / s) for d the distance from 14 above the feet to the ledge point on Hang's first
//    frame (at most 22);
//  - she hangs at rest x_r out from the ledge point and A + step x R below it, reached by a swing that is the same relative to that rest
//    point whatever R is (the traced swings agree within about 1.5 units the first ten frames and settle the same way by frame 60);
//  - Rewind lasts R frames: two at rest, then up `step` a frame; Cliff_Wait begins at its own place.
// Not modelled: the chain catching on the stage's wall on its way (the probe's Failures after 1 or 2 frames of Reach: Link at 12.4 to 15.6
// from the ledge, Toon Link at 9.8; is2ndHitCollision, divergence brawl.link.air-tether).

#include "brawl_game.h"
#include "brawl_cliff.h"

typedef struct ClawDef {
    s32 kind;                   // ftKind
    f32 reach_d[5];             // Reach lasts reach_n[i] frames for a distance under reach_d[i]
    s32 reach_n[5];
    s32 nreach;
    s32 fail_n;                 // a Reach of this many frames is the chain's end: Failure (0: never)
    f32 node_s, node_c;         // the chain's nodes
    f32 rest_x, rest_a, step;   // the rest place below the ledge and the chain's step
    f32 rest_z;
    f32 wait_x, wait_y;         // Cliff_Wait's place from the ledge point (x outward)
    const f32 (*swing)[3];      // the swing, ticks 1.. of Hang, relative to the rest place (x outward)
    s32 nswing;
} ClawDef;

// tests/brawl/tether_link_zair_ledge_335: Hang ticks 1..69
static const f32 kLinkSwing[][3] = {
    { 10.46F, 19.94F, -1.05F }, { 13.16F, 19.22F, -1.05F }, { 13.48F, 18.62F, -1.03F }, { 13.74F, 18.62F, -1.01F }, { 13.94F, 18.73F, -0.98F }, { 14.02F, 18.85F, -0.98F },
    { 14.00F, 18.81F, -0.99F }, { 13.95F, 18.59F, -0.99F }, { 13.92F, 18.30F, -0.99F }, { 13.94F, 17.90F, -0.99F }, { 13.97F, 17.46F, -0.99F }, { 13.99F, 16.90F, -0.98F },
    { 14.00F, 16.28F, -0.97F }, { 13.98F, 15.65F, -0.96F }, { 13.93F, 14.99F, -0.95F }, { 13.83F, 14.33F, -0.93F }, { 13.66F, 13.74F, -0.92F }, { 13.45F, 13.32F, -0.91F },
    { 13.24F, 13.00F, -0.89F }, { 13.04F, 12.79F, -0.87F }, { 12.86F, 12.61F, -0.86F }, { 12.70F, 12.36F, -0.84F }, { 12.50F, 11.99F, -0.83F }, { 12.17F, 11.57F, -0.81F },
    { 11.63F, 10.87F, -0.79F }, { 10.79F, 9.96F, -0.77F }, { 9.56F, 8.83F, -0.75F }, { 6.91F, 7.22F, -0.71F }, { 4.25F, 5.58F, -0.64F }, { 3.05F, 4.38F, -0.55F },
    { 2.37F, 3.42F, -0.42F }, { 1.59F, 2.66F, -0.29F }, { 0.79F, 1.99F, -0.14F }, { 0.10F, 1.36F, 0.00F }, { -0.43F, 0.59F, 0.15F }, { -0.82F, 0.12F, 0.28F },
    { -1.06F, 0.01F, 0.38F }, { -1.12F, 0.13F, 0.40F }, { -0.98F, 0.17F, 0.29F }, { -0.68F, 0.15F, 0.09F }, { -0.34F, 0.20F, -0.12F }, { -0.07F, 0.25F, -0.30F },
    { 0.08F, 0.27F, -0.41F }, { 0.19F, 0.40F, -0.45F }, { 0.25F, 0.53F, -0.47F }, { 0.27F, 0.69F, -0.48F }, { 0.25F, 0.79F, -0.47F }, { 0.22F, 0.83F, -0.44F },
    { 0.18F, 0.77F, -0.41F }, { 0.15F, 0.64F, -0.36F }, { 0.12F, 0.49F, -0.32F }, { 0.08F, 0.35F, -0.26F }, { 0.05F, 0.24F, -0.21F }, { 0.02F, 0.16F, -0.16F },
    { -0.01F, 0.09F, -0.12F }, { -0.03F, 0.05F, -0.08F }, { -0.03F, 0.01F, -0.05F }, { -0.04F, 0.00F, -0.02F }, { -0.03F, -0.01F, -0.01F }, { -0.02F, 0.00F, 0.00F },
    { 0.00F, 0.00F, 0.00F },
};

// tests/brawl/tether_toonlink_zair_ledge_340: Hang ticks 1..60
static const f32 kToonSwing[][3] = {
    { 6.52F, 15.28F, 0.79F }, { 7.17F, 13.35F, 0.78F }, { 7.85F, 12.35F, 0.75F }, { 8.44F, 11.35F, 0.70F }, { 8.86F, 10.44F, 0.61F }, { 9.05F, 9.62F, 0.48F },
    { 9.03F, 8.88F, 0.30F }, { 8.90F, 8.20F, 0.10F }, { 8.70F, 7.55F, -0.08F }, { 8.48F, 6.93F, -0.24F }, { 8.26F, 6.32F, -0.38F }, { 8.01F, 5.72F, -0.50F },
    { 7.75F, 5.15F, -0.60F }, { 7.47F, 4.61F, -0.68F }, { 7.17F, 4.10F, -0.74F }, { 6.86F, 3.62F, -0.77F }, { 6.53F, 3.16F, -0.78F }, { 6.18F, 2.74F, -0.76F },
    { 5.82F, 2.37F, -0.71F }, { 5.43F, 2.03F, -0.65F }, { 5.03F, 1.73F, -0.57F }, { 4.61F, 1.45F, -0.49F }, { 4.17F, 1.19F, -0.40F }, { 3.71F, 0.96F, -0.30F },
    { 3.23F, 0.77F, -0.21F }, { 2.73F, 0.63F, -0.12F }, { 2.21F, 0.50F, -0.04F }, { 1.69F, 0.26F, 0.04F }, { 1.15F, 0.13F, 0.10F }, { 0.61F, 0.08F, 0.15F },
    { 0.05F, 0.13F, 0.19F }, { 0.04F, 0.24F, 0.20F }, { 0.06F, 0.40F, 0.20F }, { 0.10F, 0.57F, 0.21F }, { 0.17F, 0.73F, 0.20F }, { 0.27F, 0.86F, 0.20F },
    { 0.37F, 0.93F, 0.20F }, { 0.48F, 0.95F, 0.19F }, { 0.59F, 0.90F, 0.19F }, { 0.68F, 0.82F, 0.18F }, { 0.76F, 0.73F, 0.17F }, { 0.81F, 0.62F, 0.16F },
    { 0.82F, 0.51F, 0.15F }, { 0.81F, 0.40F, 0.14F }, { 0.77F, 0.31F, 0.13F }, { 0.73F, 0.23F, 0.12F }, { 0.67F, 0.17F, 0.11F }, { 0.60F, 0.12F, 0.10F },
    { 0.53F, 0.09F, 0.09F }, { 0.46F, 0.07F, 0.08F }, { 0.40F, 0.05F, 0.06F }, { 0.33F, 0.03F, 0.05F }, { 0.28F, 0.01F, 0.04F }, { 0.22F, 0.00F, 0.03F },
    { 0.17F, -0.01F, 0.03F }, { 0.13F, -0.02F, 0.02F }, { 0.09F, -0.02F, 0.01F }, { 0.06F, -0.01F, 0.01F }, { 0.03F, 0.00F, 0.00F }, { 0.00F, 0.00F, 0.00F },
};

static const ClawDef kClaws[] = {
    { 0x02, { 10.15F, 17.0F, 20.9F, 27.2F, 1e9F }, { 1, 2, 4, 5, 6 }, 5, 6, 1.415F, -3.9F, 1.50F, 24.183F, 1.2533F, 0.48F, 1.03F, -27.975F,
      kLinkSwing, (s32)(sizeof kLinkSwing / sizeof kLinkSwing[0]) },
    { 0x29, { 11.0F, 12.7F, 18.25F, 1e9F, 1e9F }, { 1, 2, 3, 4, 4 }, 4, 0, 1.33F, -6.7F, 2.261F, 15.04F, 1.1785F, -1.01F, 0.478F, -18.066F,
      kToonSwing, (s32)(sizeof kToonSwing / sizeof kToonSwing[0]) },
};

static const ClawDef *claw(s32 kind)
{
    for (u32 i = 0; i < sizeof kClaws / sizeof kClaws[0]; i++)
        if (kClaws[i].kind == kind) return &kClaws[i];
    return NULL;
}

static f32 claw_dist(Vec2 pos, Vec2 ledge, f32 h)
{
    f32 dx = pos.x - ledge.x, dy = pos.y + h - ledge.y;
    return sm_sqrtf(dx * dx + dy * dy);
}

bool brawl_claw_tether(s32 kind) { return claw(kind) != NULL; }

s32 brawl_claw_reach_ticks(s32 kind, Vec2 pos, Vec2 ledge)
{
    const ClawDef *c = claw(kind);
    if (!c) return 1;
    f32 d = claw_dist(pos, ledge, 12.0F);
    for (s32 i = 0; i < c->nreach; i++)
        if (d < c->reach_d[i]) return c->reach_n[i];
    return c->reach_n[c->nreach - 1];
}

bool brawl_claw_reach_fails(s32 kind, s32 ticks)
{
    const ClawDef *c = claw(kind);
    return c && c->fail_n > 0 && ticks >= c->fail_n;
}

s32 brawl_claw_nodes(s32 kind, Vec2 pos, Vec2 ledge)
{
    const ClawDef *c = claw(kind);
    if (!c) return 0;
    f32 v = (claw_dist(pos, ledge, 14.0F) - c->node_c) / c->node_s;
    s32 n = v > 0.0F ? (s32)(v + 0.5F) : 0;   // (rounded)
    return n < 1 ? 1 : n > 22 ? 22 : n;
}

Vec3 brawl_claw_hang(s32 kind, s32 nodes, s32 t)
{
    const ClawDef *c = claw(kind);
    if (!c) return v3(0.0F, 0.0F, 0.0F);
    Vec3 r = v3(c->rest_x, -(c->rest_a + c->step * (f32)nodes), c->rest_z);
    if (t < 1) return r;
    const f32 *s = c->swing[(t <= c->nswing ? t : c->nswing) - 1];
    return v3(r.x + s[0], r.y + s[1], r.z + s[2]);
}

Vec3 brawl_claw_rewind(s32 kind, s32 nodes, s32 t, bool *done)
{
    const ClawDef *c = claw(kind);
    *done = false;
    if (!c) return v3(0.0F, 0.0F, 0.0F);
    if (t >= nodes) {
        *done = true;
        return v3(c->wait_x, c->wait_y, 0.0F);
    }
    Vec3 r = brawl_claw_hang(kind, nodes, 0);
    if (t >= 2) r.y += c->step * (f32)(t - 1);
    return r;
}
