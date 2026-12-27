// wide.c — the wide rule (sm_wide.h, research/ui/weeb_wide.md) in the Smash 4 sim; SKIPs (77) without the image.
//
//   sm4sh_wide [--wua IMAGE]
//
// Mario jabs (Fox beside him) on Final Destination, once with the rule off and twice with World.rules.wide = 160:
//   - with the rule on, a body joint's world x and z offsets from the fighter's origin are 1.6 times the rule-off ones, y is the same;
//   - the neck (NeckN) keeps its basis (the head's world scale stays 1) and its origin follows the stretched body;
//   - a hurt capsule's ends on a body joint and the jab's hitbox are placed 1.6 times as far out in x and z, and not moved in y;
//   - the radius a hit is tested with is the rule's (sm_wide_radius) and the stored radius is unchanged; a head hurt capsule keeps its radius;
//   - the ECB (the collision diamond) and the raw pose (the environment's reading) are unchanged;
//   - the two rule-on runs end on one checksum (determinism); a snapshot taken mid-jab, restored and re-stepped, gives the same checksum (rollback).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_game.h"
#include "sm4sh_hit.h"
#include "sm_imagepath.h"
#include "sm_sim.h"
#include "sm_wide.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fail++; } } while (0)

typedef struct Probe {
    Mat43 world[SM_MAX_BONES], raw[SM_MAX_BONES];
    u32 nb;
    Hitbox hb;
    Hurtbox hurt[SM_HURTBOXES];
    f32 hurt_radius_mul[SM_HURTBOXES];
    f32 hb_mul;
    Vec3 origin;
    s32 neck;
    s16 parent[SM_MAX_BONES];
    bool head_hurt[SM_HURTBOXES];
    Diamond ecb;
    bool have_hb;
} Probe;

static Entity *fighter(Sim *s, s32 port)
{
    for (s32 i = 0; i < SM_MAX_ENTITIES; i++)
        if (s->world.entities[i].kind == SM_KIND_FIGHTER && s->world.entities[i].fighter.port == port) return &s->world.entities[i];
    return NULL;
}

static u64 run(const MatchAssets *a, s32 c0, s32 c1, u8 wide, Probe *pr, bool resim)
{
    static Sim sim, snap_sim;
    static u8 snap[SIM_STATE_MAX];
    sim_init(&sim, a, 0, 2 + 8);
    sim.world.rules.wide = wide;
    SimSlot slots[2] = { { (CharId)c0, 0 }, { (CharId)c1, 1 } };
    sim_start_match(&sim, slots, 2);
    SmPad pads[2];
    const s32 press = 120, total = press + 45;
    for (s32 t = 0; t < total; t++) {
        memset(pads, 0, sizeof pads);
        if (t == press) pads[0].buttons = SM_PAD_A;
        sim_step_pads(&sim, pads, 2);
        Entity *e = fighter(&sim, 0);
        if (pr && !pr->have_hb) {
            for (int i = 0; i < SM_HITBOXES; i++)
                if (e->hit.hb[i].state != SM_HB_OFF && e->hit.hb[i].state != SM_HB_NEW) { pr->hb = e->hit.hb[i], pr->have_hb = true; break; }
            if (pr->have_hb) {
                const Sm4shChar *c = sm4sh_char(&sim.world, e);
                pr->nb = sm4sh_pose_world(&sim.world, e, pr->world);
                sm4sh_pose_world_raw(&sim.world, e, pr->raw);
                memcpy(pr->hurt, e->hit.hurt, sizeof pr->hurt);
                pr->origin = e->posture.pos;
                pr->neck = c->neck;
                memcpy(pr->parent, c->skel.parent, sizeof(s16) * c->skel.njoints);
                pr->ecb = e->coll.diamond;
                pr->hb_mul = sm4sh_wide_hit_mul(&sim.world);
                for (u32 i = 0; i < c->nhurt; i++) {
                    pr->hurt_radius_mul[i] = sm4sh_wide_hurt_mul(&sim.world, e, &e->hit.hurt[i]);
                    for (s32 j = c->hurt[i].bone, g = 0; j >= 0 && g < c->skel.njoints; j = c->skel.parent[j], g++) pr->head_hurt[i] |= j == c->neck;
                }
            }
        }
        if (resim && t == press + 3) sim_save(&sim, snap);
    }
    const u64 ck = sim_checksum(&sim);
    if (resim) {
        sim_init(&snap_sim, a, 0, 2 + 8);
        sim_load(&snap_sim, snap);
        for (s32 t = press + 4; t < total; t++) {
            memset(pads, 0, sizeof pads);
            sim_step_pads(&snap_sim, pads, 2);
        }
        CHECK(sim_checksum(&snap_sim) == ck, "rollback: a snapshot restored mid-jab and re-stepped ends on another checksum");
    }
    return ck;
}

static bool near(f32 a, f32 b, f32 eps) { return a - b < eps && b - a < eps; }

int main(int argc, char **argv)
{
    const char *img = SM_IMAGE_SM4SH();
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--wua") && i + 1 < argc) img = argv[++i];
    char err[256];
    if (sm4sh_open(img, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 77;
    }
    static MatchAssets a;
    match_assets_init(&a);
    if (sm4sh_match_begin(&a, err, sizeof err)) { printf("FAIL setup: %s\n", err); return 1; }
    s32 c0 = sm4sh_match_add_char(&a, "mario"), c1 = sm4sh_match_add_char(&a, "fox");
    if (c0 < 0 || c1 < 0 || sm4sh_match_set_stage(&a, "end", err, sizeof err)) { printf("FAIL setup: fighters or stage\n"); return 1; }
    sm4sh_match_end(&a);
    static Probe off, on;
    memset(&off, 0, sizeof off), memset(&on, 0, sizeof on);
    const f32 k = 1.6F;
    run(&a, c0, c1, 0, &off, false);
    const u64 ck1 = run(&a, c0, c1, 160, &on, true);
    const u64 ck2 = run(&a, c0, c1, 160, NULL, false);
    CHECK(ck1 == ck2, "determinism: two rule-on runs end on different checksums");
    CHECK(off.have_hb && on.have_hb, "the jab never made a hitbox");
    if (off.have_hb && on.have_hb) {
        const f32 ox = off.origin.x, oz = off.origin.z;
        CHECK(near(on.origin.x, ox, 1e-3F) && near(on.origin.z, oz, 1e-3F), "the rule moved the fighter itself");
        CHECK(off.nb == on.nb && off.nb > 20, "bone count %u / %u", off.nb, on.nb);
        CHECK(off.neck >= 0, "no neck found");
        int bodies = 0;
        for (u32 j = 0; j < off.nb; j++) {
            bool head = false;
            for (s32 p = (s32)j, g = 0; p >= 0 && g < (s32)off.nb && !head; p = off.parent[p], g++) head = p == off.neck;
            const Mat43 *m0 = &off.world[j], *m1 = &on.world[j];
            CHECK(near(m1->m[3][1], m0->m[3][1], 1e-3F), "joint %u moved in y", j);
            for (int c = 0; c < 3; c++) CHECK(near(on.raw[j].m[3][c], off.raw[j].m[3][c], 1e-3F), "the raw pose of joint %u changed", j);
            if (head) continue;
            if (sm_absf(m0->m[3][0] - ox) < 0.5F && sm_absf(m0->m[3][2] - oz) < 0.5F) continue;
            bodies++;
            CHECK(near(m1->m[3][0] - ox, k * (m0->m[3][0] - ox), 0.02F) && near(m1->m[3][2] - oz, k * (m0->m[3][2] - oz), 0.02F),
                  "joint %u is not stretched by %.1f about the fighter", j, (double)k);
        }
        CHECK(bodies >= 20, "only %d joints were stretched", bodies);
        if (off.neck >= 0) {
            const Vec3 s0 = mat43_row_scale(&off.world[off.neck]), s1 = mat43_row_scale(&on.world[off.neck]);
            CHECK(near(s0.x, s1.x, 1e-3F) && near(s0.y, s1.y, 1e-3F) && near(s0.z, s1.z, 1e-3F), "the neck's world scale changed (%.3f -> %.3f)", (double)s0.x, (double)s1.x);
            const Mat43 *n0 = &off.world[off.neck], *n1 = &on.world[off.neck];
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 3; c++) CHECK(near(n0->m[r][c], n1->m[r][c], 1e-4F), "the neck's basis changed at [%d][%d]", r, c);
            CHECK(!near(n0->m[3][0], n1->m[3][0], 1e-3F) || sm_absf(n0->m[3][0] - ox) < 0.5F, "the neck did not follow the stretched body");
        }
        CHECK(near(on.hb.pos.y, off.hb.pos.y, 1e-3F), "the hitbox moved in y");
        const f32 d0 = off.hb.pos.x - ox, d1 = on.hb.pos.x - ox, z0 = off.hb.pos.z - oz, z1 = on.hb.pos.z - oz;
        CHECK(sm_absf(d0) < 0.5F || near(d1, k * d0, 0.1F), "the hitbox x offset %.3f is not 1.6 times %.3f", (double)d1, (double)d0);
        CHECK(sm_absf(z0) < 0.5F || near(z1, k * z0, 0.1F), "the hitbox z offset %.3f is not 1.6 times %.3f", (double)z1, (double)z0);
        CHECK(on.hb.radius == off.hb.radius, "the stored hitbox radius changed");
        CHECK(near(on.hb_mul, sm_wide_radius(k, 1.0F), 1e-5F) && off.hb_mul == 1.0F, "the tested hit radius factor is %.4f", (double)on.hb_mul);
        int hurts = 0, heads = 0, ymoved = 0;
        for (int i = 0; i < SM_HURTBOXES; i++) {
            if (off.hurt[i].state == SM_HURT_NONE) continue;
            ymoved += !near(on.hurt[i].wa.y, off.hurt[i].wa.y, 1e-3F) || !near(on.hurt[i].wb.y, off.hurt[i].wb.y, 1e-3F);
            CHECK(on.hurt[i].radius == off.hurt[i].radius, "the stored radius of hurtbox %d changed", i);
            if (on.head_hurt[i]) {
                heads++;
                CHECK(on.hurt_radius_mul[i] == 1.0F, "a head hurt capsule's tested radius grew");
                continue;
            }
            CHECK(near(on.hurt_radius_mul[i], sm_wide_radius(k, 1.0F), 1e-5F), "hurtbox %d's tested radius factor is %.4f", i, (double)on.hurt_radius_mul[i]);
            const f32 a0 = off.hurt[i].wa.x - ox, a1 = on.hurt[i].wa.x - ox, b0 = off.hurt[i].wb.x - ox, b1 = on.hurt[i].wb.x - ox;
            hurts += (sm_absf(a0) > 1.0F && near(a1, k * a0, 0.1F)) || (sm_absf(b0) > 1.0F && near(b1, k * b0, 0.1F));
        }
        CHECK(ymoved == 0, "%d hurt capsules moved in y", ymoved);
        CHECK(hurts >= 4, "only %d hurt capsules were placed 1.6 times as far out", hurts);
        CHECK(heads >= 1, "no head hurt capsule found");
        CHECK(!memcmp(&off.ecb, &on.ecb, sizeof off.ecb), "the ECB changed");
    }
    printf("%s: mario jab, wide 160: checksum %016llx\n", s_fail ? "FAIL" : "PASS", (unsigned long long)ck1);
    return s_fail ? 1 : 0;
}
