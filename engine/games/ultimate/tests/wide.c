// ultimate_wide — the wide rule (sm_wide.h, research/ui/weeb_wide.md) in the Ultimate sim; SKIPs (77) without data.arc or ultx.
//
//   ultimate_wide [--arc data.arc]
//
// Mario on Final Destination jabs, once with the rule off and twice with World.rules.wide = 160:
//   - every joint outside the neck's subtree has its world x and z offsets from the fighter 1.6 times the rule-off ones, y the same;
//   - the neck's matrix keeps its basis (the head's world scale stays 1) and sits on the stretched body;
//   - the jab's hitbox centre is 1.6 times as far out in x and z, not moved in y, and its stored radius is the same (the tested radius is scaled);
//   - the hurt capsules' two ends are 1.6 times as far out, a body capsule's radius is the mean axis factor times the rule-off one;
//   - the ECB (the airborne rhombus, the ground shape) and the fighter's place are not changed by the rule;
//   - the two rule-on runs end on one checksum; a snapshot taken mid-jab, restored and re-stepped, gives the same checksum.
// And the neck lookup of a set of fighters: the joint named "Neck" where the skeleton has one (printed with the fighters that fell back on the shape).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_assets.h"
#include "sm_cache.h"
#include "sm_imagepath.h"
#include "sm_player.h"
#include "sm_sim.h"
#include "sm_wide.h"
#include "ult_anim.h"
#include "ult_fighter.h"
#include "ult_game.h"
#include "ult_hit.h"
#include "ult_status.h"

#define ULT_ARTICLE_SLOTS 16
static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fail++; } } while (0)

typedef struct Probe {
    Mat43 world[SM_MAX_BONES], raw[SM_MAX_BONES];
    u32 nj;
    Hitbox hb;
    Hurtbox hurt[SM_HURTBOXES];
    Vec3 origin;
    s32 neck;
    s16 parent[SM_MAX_BONES];
    u8 head[SM_MAX_BONES];
    Diamond rh;
    bool have_hb;
} Probe;

static u64 run(MatchAssets *a, CharId chr, u8 wide, Probe *pr, bool resim)
{
    static Sim sim, snap_sim;
    static u8 snap[sizeof(World)];
    sim_init(&sim, a, 0, 2 + ULT_ARTICLE_SLOTS);
    sim.world.rules.wide = wide;
    World *w = &sim.world;
    Entity *e = ult_spawn_fighter(w, chr, 0, v3(0.0F, 0.01F, 0.0F), 1);
    if (!e) { printf("FAIL: spawn\n"); s_fail++; return 0; }
    player_add_body(w, e, SM_BODY_LEADER);
    ult_match_rules_start(w);
    const s32 ei = (s32)(e - w->entities);
    SmPad pad[1];
    for (s32 t = 0; t < 140; t++) {
        memset(pad, 0, sizeof pad);
        if (t >= 40 && t < 42) pad[0].buttons = SM_PAD_A;
        sim_step_pads(&sim, pad, 1);
        w = &sim.world;
        e = &w->entities[ei];
        if (pr && !pr->have_hb) {
            for (int i = 0; i < SM_HITBOXES; i++)
                if (e->hit.hb[i].state != SM_HB_OFF && e->hit.hb[i].state != SM_HB_NEW && e->hit.hb[i].shape != SM_SHAPE_CAPSULE) { pr->hb = e->hit.hb[i], pr->have_hb = true; break; }
            if (pr->have_hb) {
                const UltChar *c = ult_char(w, e);
                pr->nj = ult_pose_world(w, e, pr->world);
                ult_pose_world_raw(w, e, pr->raw);
                memcpy(pr->hurt, e->hit.hurt, sizeof pr->hurt);
                pr->origin = e->posture.pos;
                pr->neck = c->neck;
                for (u32 j = 0; j < pr->nj; j++) pr->parent[j] = c->skel.parent[j], pr->head[j] = c->wide_head ? c->wide_head[j] : 0;
                pr->rh = ult_air_rhombus(w, e);
            }
        }
        if (resim && t == 44) sim_save(&sim, snap);
    }
    const u64 ck = sim_checksum(&sim);
    if (resim) {
        sim_init(&snap_sim, a, 0, 2 + ULT_ARTICLE_SLOTS);
        sim_load(&snap_sim, snap);
        for (s32 t = 45; t < 140; t++) {
            memset(pad, 0, sizeof pad);
            sim_step_pads(&snap_sim, pad, 1);
        }
        CHECK(sim_checksum(&snap_sim) == ck, "rollback: a snapshot restored mid-jab and re-stepped ends on another checksum");
    }
    return ck;
}

static bool near(f32 a, f32 b, f32 eps) { return a - b < eps && b - a < eps; }

int main(int argc, char **argv)
{
    const char *arc = SM_IMAGE_ULT();
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--arc") && i + 1 < argc) arc = argv[++i];
        else if (sm_cache_arg(argc, argv, &i)) continue;
    }
    char err[256];
    if (ult_open(arc, sm_cache_default_dir(0, "ultimate/arc"), sm_cache_default_dir(1, "ultimate/labels"), err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 77;
    }
    static MatchAssets a;
    match_assets_init(&a);
    if (ult_match_begin(&a, err, sizeof err)) { printf("FAIL setup: %s\n", err); return 1; }
    const s32 mario = ult_match_add_char(&a, "mario");
    if (mario < 0 || ult_match_set_stage(&a, "fd", err, sizeof err)) { printf("FAIL setup: mario or stage\n"); return 1; }
    ult_match_end(&a);
    static Probe off, on;
    memset(&off, 0, sizeof off), memset(&on, 0, sizeof on);
    const f32 k = 1.6F;
    run(&a, (CharId)mario, 0, &off, false);
    const u64 ck1 = run(&a, (CharId)mario, 160, &on, true);
    const u64 ck2 = run(&a, (CharId)mario, 160, NULL, false);
    CHECK(ck1 == ck2, "determinism: two rule-on runs end on different checksums");
    CHECK(off.have_hb && on.have_hb, "the jab never made a hitbox");
    if (off.have_hb && on.have_hb) {
        const f32 ox = off.origin.x, oz = off.origin.z;
        CHECK(near(ox, on.origin.x, 1e-4F) && near(oz, on.origin.z, 1e-4F), "the fighter's place changed");
        int bodies = 0, ymoved = 0;
        for (u32 j = 1; j < off.nj; j++) {
            if (on.head[j]) continue;
            const Mat43 *m0 = &off.world[j], *m1 = &on.world[j];
            ymoved += !near(m1->m[3][1], m0->m[3][1], 1e-3F);
            if (sm_absf(m0->m[3][0] - ox) < 0.5F && sm_absf(m0->m[3][2] - oz) < 0.5F) continue;
            bodies++;
            CHECK(near(m1->m[3][0] - ox, k * (m0->m[3][0] - ox), 0.02F) && near(m1->m[3][2] - oz, k * (m0->m[3][2] - oz), 0.02F),
                  "joint %u is not stretched by 1.6 about the fighter", j);
        }
        CHECK(ymoved == 0, "%d joints moved in y", ymoved);
        CHECK(bodies >= 20, "only %d joints were stretched", bodies);
        CHECK(off.neck > 0, "no neck found");
        if (off.neck > 0) {
            const Mat43 *n0 = &off.world[off.neck], *n1 = &on.world[off.neck];
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 3; c++) CHECK(near(n0->m[r][c], n1->m[r][c], 1e-4F), "the neck's basis changed at [%d][%d]", r, c);
            CHECK(!near(n0->m[3][0], n1->m[3][0], 1e-3F) || sm_absf(n0->m[3][0] - ox) < 0.5F, "the neck did not follow the stretched body");
            // the head's joints: a pure shift from the unstretched pose (the same shape, the origin where the neck's went)
            for (u32 j = 1; j < off.nj; j++) {
                if (!on.head[j]) continue;
                for (int r = 0; r < 3; r++)
                    for (int c = 0; c < 3; c++) CHECK(near(off.world[j].m[r][c], on.world[j].m[r][c], 1e-4F), "head joint %u's basis changed", j);
            }
        }
        // the unstretched pose the pose-aware code reads is the rule-off one
        for (u32 j = 0; j < off.nj; j += 7)
            for (int r = 0; r < 4; r++)
                for (int c = 0; c < 3; c++) CHECK(near(on.raw[j].m[r][c], off.world[j].m[r][c], 1e-4F), "the raw pose of joint %u is not the rule-off one", j);
        CHECK(near(on.hb.pos.y, off.hb.pos.y, 1e-3F), "the hitbox moved in y");
        CHECK(on.hb.radius == off.hb.radius, "the stored hitbox radius changed");
        const f32 d0 = off.hb.pos.x - ox, d1 = on.hb.pos.x - ox, z0 = off.hb.pos.z - oz, z1 = on.hb.pos.z - oz;
        CHECK(sm_absf(d0) < 0.5F || near(d1, k * d0, 0.05F), "the hitbox x offset %.3f is not 1.6 times %.3f", (double)d1, (double)d0);
        CHECK(sm_absf(z0) < 0.5F || near(z1, k * z0, 0.05F), "the hitbox z offset %.3f is not 1.6 times %.3f", (double)z1, (double)z0);
        int hurts = 0, ymv = 0, thick = 0;
        for (int i = 0; i < SM_HURTBOXES; i++) {
            if (off.hurt[i].state == SM_HURT_NONE) continue;
            ymv += !near(on.hurt[i].wa.y, off.hurt[i].wa.y, 1e-3F) || !near(on.hurt[i].wb.y, off.hurt[i].wb.y, 1e-3F);
            const f32 a0 = off.hurt[i].wa.x - ox, a1 = on.hurt[i].wa.x - ox, b0 = off.hurt[i].wb.x - ox, b1 = on.hurt[i].wb.x - ox;
            hurts += sm_absf(a0) > 1.0F && sm_absf(b0) > 1.0F && near(a1, k * a0, 0.05F) && near(b1, k * b0, 0.05F);   // (both ends)
            thick += on.hurt[i].radius > off.hurt[i].radius * 1.05F && near(on.hurt[i].radius, sm_wide_radius(k, off.hurt[i].radius), 1e-3F);
        }
        CHECK(ymv == 0, "%d hurt capsules moved in y", ymv);
        CHECK(hurts >= 3, "only %d hurt capsules were placed 1.6 times as far out at both ends", hurts);
        CHECK(thick >= 5, "only %d body hurt capsules are thicker", thick);
        CHECK(off.rh.top == on.rh.top && off.rh.bottom == on.rh.bottom && off.rh.left == on.rh.left && off.rh.right == on.rh.right, "the airborne rhombus (the ECB) changed");
    }
    // the neck lookup over the roster: the joint named "Neck"; the fighters that fall back on the skeleton's shape are listed, and any joint under the neck that is not part of a
    // head (an arm, a leg, a hand) is reported (the subtree rule would carry it unstretched)
    {
        const UltGame *g = ult_loader();
        const u32 nk = g ? ult_game_nkinds(g) : 0;
        u32 loaded = 0, shape = 0, odd = 0;
        for (u32 i = 0; i < nk; i++) {
            const char *nm = ult_game_kind_name(g, i);
            UltFighter f;
            memset(&f, 0, sizeof f);
            if (!nm || !ult_fighter_load(g, nm, &f)) continue;
            bool named = false;
            const s32 neck = f.have_skel ? ult_skeleton_neck(&f.skel, &named) : -1;
            if (neck >= 0) {
                loaded++;
                shape += !named;
                if (!named) printf("neck: %-12s by shape: joint %d %s\n", nm, neck, f.skel.bone[neck].name);
                for (u32 j = 0; j < f.skel.nbones; j++) {
                    bool under = false;
                    for (s32 p = (s32)j, n = 0; p >= 0 && n < 256 && !under; p = f.skel.bone[p].parent, n++) under = p == neck;
                    if (!under) continue;
                    const char *bn = f.skel.bone[j].name;
                    if (strstr(bn, "Arm") || strstr(bn, "Hand") || strstr(bn, "Leg") || strstr(bn, "Foot") || strstr(bn, "Shoulder") || strstr(bn, "Clavicle")) {
                        printf("neck: %-12s has %s under %s\n", nm, bn, f.skel.bone[neck].name);
                        odd++;
                    }
                }
            }
            ult_fighter_free(&f);
        }
        printf("neck: %u fighters with a neck, %u of them by shape, %u limb joints under a neck\n", loaded, shape, odd);
        CHECK(loaded > 80, "only %u fighters have a neck", loaded);
    }
    printf("%s: mario jab, wide 160: checksum %016llx\n", s_fail ? "FAIL" : "PASS", (unsigned long long)ck1);
    return s_fail ? 1 : 0;
}
