// wide.c — the wide rule (sm_wide.h, research/ui/weeb_wide.md) in the SSB64 sim; SKIPs without the ROM.
//
//   ssb64_wide [ROM]
//
// Mario jabs (Fox beside him), once with the rule off and twice with World.rules.wide = 140, on Dream Land:
//   - with the rule on, a body joint's world x and z offsets from the fighter's origin are 1.4 times the rule-off ones, y is the same;
//   - the neck's world matrix keeps its basis (the head's world scale stays 1) and its origin follows the stretched body;
//   - a hurtbox on a body joint and the jab's hitbox are placed 1.4 times as far out in x and z, and not moved in y;
//   - the two rule-on runs end on one checksum (determinism); a snapshot taken mid-jab, restored and re-stepped, gives the same checksum (rollback).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_imagepath.h"
#include "sm_sim.h"
#include "sm_wide.h"
#include "ssb64_game.h"
#include "ssb64_stage.h"
#include "ssb64_states.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fail++; } } while (0)

typedef struct Probe {
    Mat43 world[SSB64_JOINTS];
    Hitbox hb;
    Hurtbox hurt[SM_HURTBOXES];
    Vec3 origin;
    s32 neck;
    s8 parent[SSB64_JOINTS];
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
    sim_init(&sim, a, 0, 2 + 16);
    sim.world.rules.wide = wide;
    SimSlot slots[2] = { { (CharId)c0, 0 }, { (CharId)c1, 1 } };
    sim_start_match(&sim, slots, 2);
    SmPad pads[2];
    for (int t = 0; t < 30 + 40; t++) {
        memset(pads, 0, sizeof pads);
        if (t == 40) pads[0].buttons = SM_PAD_A;
        sim_step_pads(&sim, pads, 2);
        Entity *e = fighter(&sim, 0);
        if (pr && !pr->have_hb) {
            for (int i = 0; i < SM_HITBOXES; i++)
                if (e->hit.hb[i].state != SM_HB_OFF && e->hit.hb[i].state != SM_HB_NEW) { pr->hb = e->hit.hb[i], pr->have_hb = true; break; }
            if (pr->have_hb) {
                const SSB64Ext *x = (const SSB64Ext *)e->game_ext;
                memcpy(pr->world, x->world, sizeof pr->world);
                memcpy(pr->hurt, e->hit.hurt, sizeof pr->hurt);
                pr->origin = e->posture.pos;
                pr->neck = ssb64_char(&sim.world, e)->skel.neck;
                memcpy(pr->parent, x->tree.parent, sizeof pr->parent);
            }
        }
        if (resim && t == 50) sim_save(&sim, snap);
    }
    const u64 ck = sim_checksum(&sim);
    if (resim) {
        sim_init(&snap_sim, a, 0, 2 + 16);
        sim_load(&snap_sim, snap);
        for (int t = 51; t < 30 + 40; t++) {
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
    const char *rom = argc > 1 ? argv[1] : SM_IMAGE_SSB64();
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    static MatchAssets a;
    match_assets_init(&a);
    ssb64_match_begin(&a);
    s32 c0 = ssb64_match_add_char(&a, 0), c1 = ssb64_match_add_char(&a, 1);   // Mario, Fox
    CHECK(c0 >= 0 && c1 >= 0 && !ssb64_match_set_stage(&a, SSB64_GR_PUPUPU, err, sizeof err), "setup");
    ssb64_match_end(&a);
    static Probe off, on;
    memset(&off, 0, sizeof off), memset(&on, 0, sizeof on);
    const f32 k = 1.4F;
    run(&a, c0, c1, 0, &off, false);
    const u64 ck1 = run(&a, c0, c1, 140, &on, true);
    const u64 ck2 = run(&a, c0, c1, 140, NULL, false);
    CHECK(ck1 == ck2, "determinism: two rule-on runs end on different checksums");
    CHECK(off.have_hb && on.have_hb, "the jab never made a hitbox");
    if (off.have_hb && on.have_hb) {
        const f32 ox = off.origin.x, oz = off.origin.z;
        CHECK(near(on.origin.x, ox, 1e-3F), "the rule moved the fighter itself");
        // body joints: 4 and up that are not the neck's subtree
        int bodies = 0, heads = 0;
        for (int j = 4; j < SSB64_JOINTS; j++) {
            const Mat43 *m0 = &off.world[j], *m1 = &on.world[j];
            if (!m0->m[3][0] && !m0->m[3][1] && !m0->m[3][2]) continue;
            bool head = false;
            for (int a = j, g = 0; a >= 0 && g < SSB64_JOINTS && !head; a = off.parent[a], g++) head = a == off.neck;
            if (head) continue;
            if (near(m1->m[3][1], m0->m[3][1], 1e-3F) && !near(m1->m[3][0], m0->m[3][0], 1e-3F)) {
                bodies++;
                if (!near(m1->m[3][0] - ox, k * (m0->m[3][0] - ox), 0.05F) || !near(m1->m[3][2] - oz, k * (m0->m[3][2] - oz), 0.05F))
                    CHECK(false, "joint %d is not stretched by %.1f about the fighter", j, (double)k);
            }
        }
        CHECK(bodies >= 10, "only %d joints were stretched", bodies);
        // the head: the neck's basis is unchanged, the body's is stretched
        if (off.neck >= 4) {
            const Vec3 s0 = mat43_row_scale(&off.world[off.neck]), s1 = mat43_row_scale(&on.world[off.neck]);
            CHECK(near(s0.x, s1.x, 1e-3F) && near(s0.y, s1.y, 1e-3F) && near(s0.z, s1.z, 1e-3F), "the neck's world scale changed (%.3f -> %.3f)", (double)s0.x, (double)s1.x);
            heads++;
        }
        CHECK(heads == 1, "no neck found");
        // the hitbox and a hurtbox
        CHECK(near(on.hb.pos.y, off.hb.pos.y, 1e-3F), "the hitbox moved in y");
        const f32 d0 = off.hb.pos.x - ox, d1 = on.hb.pos.x - ox;
        CHECK(sm_absf(d0) < 1.0F || near(d1, k * d0, 0.1F), "the hitbox x offset %.2f is not 1.4 times %.2f", (double)d1, (double)d0);
        const f32 z0 = off.hb.pos.z - oz, z1 = on.hb.pos.z - oz;
        CHECK(sm_absf(z0) < 1.0F || near(z1, k * z0, 0.1F), "the hitbox z offset %.2f is not 1.4 times %.2f", (double)z1, (double)z0);
        int stretched = 0;
        for (int i = 0; i < SM_HURTBOXES; i++) {
            if (off.hurt[i].state == SM_HURT_NONE) continue;
            CHECK(near(on.hurt[i].pos.y, off.hurt[i].pos.y, 1e-3F), "hurtbox %d moved in y", i);
            const f32 h0 = off.hurt[i].pos.x - ox, h1 = on.hurt[i].pos.x - ox;
            stretched += sm_absf(h0) > 5.0F && near(h1, k * h0, 0.1F);
        }
        CHECK(stretched >= 4, "only %d hurtboxes were placed 1.4 times as far out", stretched);
    }
    printf("%s: mario jab, wide 140: checksum %016llx\n", s_fail ? "FAIL" : "PASS", (unsigned long long)ck1);
    return s_fail ? 1 : 0;
}
