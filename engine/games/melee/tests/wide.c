// melee_wide — the wide rule (sm_wide.h, research/ui/weeb_wide.md) in the Melee sim; SKIPs without the disc.
//
//   melee_wide [--iso melee.iso] [--necks]
//
// --necks: for every fighter kind, the neck the rule takes (MeleeChar.neck), the parts table's NeckN and HeadN, and the shape rule's pick.
//
// A Fox on Final Destination jabs, once with the rule off and twice with World.rules.wide = 140:
//   - every joint outside the neck's subtree has its world x and z offsets from the fighter 1.4 times the rule-off ones, y the same;
//   - the neck is Fox's NeckN (the parts table's), which the shape rule finds too;
//   - the neck's matrix keeps its basis (the head's world scale stays 1);
//   - the jab's hitbox and the hurt capsules' ends are placed 1.4 times as far out in x and z, not moved in y;
//   - the ECB (environment collision) is not changed by the rule;
//   - the two rule-on runs end on one checksum; a snapshot taken mid-jab, restored and re-stepped, gives the same checksum.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_game.h"
#include "melee_hit.h"
#include "melee_specials.h"
#include "sm_imagepath.h"
#include "sm_sim.h"
#include "sm_wide.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fail++; } } while (0)

typedef struct Probe {
    MeleeMtx world[SM_MAX_BONES];
    u32 nj;
    Hitbox hb;
    Hurtbox hurt[SM_HURTBOXES];
    Vec3 origin;
    s32 neck;
    s16 parent[SM_MAX_BONES];
    f32 ecb[4];
    bool have_hb;
} Probe;

static u64 run(const MatchAssets *a, s32 fox, u8 wide, Probe *pr, bool resim)
{
    static Sim sim, snap_sim;
    static u8 snap[sizeof(World)];
    sim_init(&sim, a, 0, 2 + MELEE_ITEM_SLOTS);
    sim.world.rules.wide = wide;
    World *w = &sim.world;
    w->tick = (u32)-1;
    Entity *e = melee_spawn_fighter(w, (CharId)fox, 0, v3(0.0F, 0.0F, 0.0F), 1);
    melee_ext(e)->in.disabled = 0;
    player_add_body(w, e, SM_BODY_LEADER);
    const s32 ei = (s32)(e - w->entities);
    InputRaw in[1];
    for (s32 t = 0; t < 140; t++) {
        memset(in, 0, sizeof in);
        if (t >= 100 && t < 102) in[0].buttons = SM_BTN_A;
        sim_step(&sim, in);
        w = &sim.world;
        e = &w->entities[ei];
        if (pr && !pr->have_hb) {
            for (int i = 0; i < SM_HITBOXES; i++)
                if (e->hit.hb[i].state != SM_HB_OFF && e->hit.hb[i].state != SM_HB_NEW) { pr->hb = e->hit.hb[i], pr->have_hb = true; break; }
            if (pr->have_hb) {
                const MeleeChar *c = melee_char(w, e);
                melee_world_all(w, e, pr->world);
                pr->nj = c->skel.njoints;
                memcpy(pr->hurt, e->hit.hurt, sizeof pr->hurt);
                pr->origin = e->posture.pos;
                pr->neck = c->neck;
                memcpy(pr->parent, c->skel.parent, sizeof pr->parent);
                pr->ecb[0] = e->coll.diamond.top, pr->ecb[1] = e->coll.diamond.bottom, pr->ecb[2] = e->coll.diamond.left, pr->ecb[3] = e->coll.diamond.right;
            }
        }
        if (resim && t == 104) sim_save(&sim, snap);
    }
    const u64 ck = sim_checksum(&sim);
    if (resim) {
        sim_init(&snap_sim, a, 0, 2 + MELEE_ITEM_SLOTS);
        sim_load(&snap_sim, snap);
        for (s32 t = 105; t < 140; t++) {
            memset(in, 0, sizeof in);
            sim_step(&snap_sim, in);
        }
        CHECK(sim_checksum(&snap_sim) == ck, "rollback: a snapshot restored mid-jab and re-stepped ends on another checksum");
    }
    return ck;
}

static bool near(f32 a, f32 b, f32 eps) { return a - b < eps && b - a < eps; }

#include "melee_fighters.h"

static void necks(void)
{
    char err[256];
    static MatchAssets a;
    const s32 n = (s32)(sizeof kMeleeFighters / sizeof kMeleeFighters[0]);
    for (s32 kind = 0; kind < n; kind++) {
        match_assets_init(&a);   // (one match per fighter: a match holds 16 characters)
        if (melee_match_begin(&a, err, sizeof err)) { printf("FAIL setup: %s\n", err); return; }
        const s32 id = melee_match_add_char(&a, kind);
        if (id < 0) printf("%-11s not loaded\n", kMeleeFighters[kind].name);
        else {
            const MeleeChar *c = (const MeleeChar *)a.chars[id];
            const s32 nk = c->neck, pk = nk >= 0 ? c->skel.parent[nk] : -1;
            s32 below = 0;   // the joints carried with the neck
            for (s32 j = 0; nk >= 0 && j < (s32)c->skel.njoints; j++)
                for (s32 p = j; p >= 0; p = c->skel.parent[p])
                    if (p == nk) { below++; break; }
            printf("%-11s joints %3u  neck %3d (parent %3d, %2d joints carried)  NeckN %3d  HeadN %3d  shape %3d\n", kMeleeFighters[kind].name,
                   (unsigned)c->skel.njoints, nk, pk, below, c->part_joint[34], c->part_joint[35], mskel_find_neck(&c->si, -1));
            if (getenv("NECKS_PARTS") && getenv("NECKS_PARTS")[0]) {
                printf("   parts:");
                for (s32 q = 0; q < MELEE_PARTS; q++) printf(" %d", c->part_joint[q]);
                printf("\n   parent:");
                for (u32 j = 0; j < c->skel.njoints; j++) printf(" %d", c->skel.parent[j]);
                printf("\n");
            }
        }
        melee_match_end(&a);
    }
}

int main(int argc, char **argv)
{
    const char *iso = SM_IMAGE_MELEE();
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
    char err[256];
    if (melee_open(iso, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--necks")) { necks(); return 0; }
    static MatchAssets a;
    match_assets_init(&a);
    if (melee_match_begin(&a, err, sizeof err)) { printf("FAIL setup: %s\n", err); return 1; }
    s32 fox = melee_match_add_char(&a, MELEE_FT_FOX);
    if (fox < 0 || melee_match_set_stage(&a, "last", err, sizeof err)) { printf("FAIL setup: fox or stage\n"); return 1; }
    melee_match_end(&a);
    {   // the neck is the parts table's NeckN (Melee's shape rule once took a joint inside the head for most of the cast: the head stretched)
        const MeleeChar *fc = (const MeleeChar *)a.chars[fox];
        CHECK(fc->neck == fc->part_joint[FTPART_NECKN] && fc->neck == mskel_find_neck(&fc->si, -1), "fox's neck %d is not its NeckN %d (shape %d)", fc->neck,
              fc->part_joint[FTPART_NECKN], mskel_find_neck(&fc->si, -1));
    }
    static Probe off, on;
    memset(&off, 0, sizeof off), memset(&on, 0, sizeof on);
    const f32 k = 1.4F;
    run(&a, fox, 0, &off, false);
    const u64 ck1 = run(&a, fox, 140, &on, true);
    const u64 ck2 = run(&a, fox, 140, NULL, false);
    CHECK(ck1 == ck2, "determinism: two rule-on runs end on different checksums");
    CHECK(off.have_hb && on.have_hb, "the jab never made a hitbox");
    if (off.have_hb && on.have_hb) {
        const f32 ox = off.origin.x, oz = off.origin.z;
        int bodies = 0, dyn = 0;
        for (u32 j = 1; j < off.nj; j++) {
            bool head = false;
            for (s32 p = (s32)j, g = 0; p >= 0 && g < (s32)off.nj && !head; p = off.parent[p], g++) head = p == off.neck;
            if (head) continue;
            const MeleeMtx *m0 = &off.world[j], *m1 = &on.world[j];
            if (!near(m1->m[1][3], m0->m[1][3], 1e-3F)) { dyn++; continue; }   // (a dynamics bone: tails and hair hang on from the stretched joints)
            if (sm_absf(m0->m[0][3] - ox) < 0.5F && sm_absf(m0->m[2][3] - oz) < 0.5F) continue;
            bodies++;
            CHECK(near(m1->m[0][3] - ox, k * (m0->m[0][3] - ox), 0.02F) && near(m1->m[2][3] - oz, k * (m0->m[2][3] - oz), 0.02F),
                  "joint %u is not stretched by 1.4 about the fighter", j);
        }
        CHECK(dyn <= 6, "%d joints moved in y (only dynamics bones may)", dyn);
        CHECK(bodies >= 10, "only %d joints were stretched", bodies);
        CHECK(off.neck > 0, "no neck found");
        if (off.neck > 0) {
            const MeleeMtx *n0 = &off.world[off.neck], *n1 = &on.world[off.neck];
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 3; c++) CHECK(near(n0->m[r][c], n1->m[r][c], 1e-4F), "the neck's basis changed at [%d][%d]", r, c);
            CHECK(!near(n0->m[0][3], n1->m[0][3], 1e-3F) || sm_absf(n0->m[0][3] - ox) < 0.5F, "the neck did not follow the stretched body");
        }
        CHECK(near(on.hb.pos.y, off.hb.pos.y, 1e-3F), "the hitbox moved in y");
        const f32 d0 = off.hb.pos.x - ox, d1 = on.hb.pos.x - ox, z0 = off.hb.pos.z - oz, z1 = on.hb.pos.z - oz;
        CHECK(sm_absf(d0) < 0.5F || near(d1, k * d0, 0.05F), "the hitbox x offset %.3f is not 1.4 times %.3f", (double)d1, (double)d0);
        CHECK(sm_absf(z0) < 0.5F || near(z1, k * z0, 0.05F), "the hitbox z offset %.3f is not 1.4 times %.3f", (double)z1, (double)z0);
        int hurts = 0, ymoved = 0;
        for (int i = 0; i < SM_HURTBOXES; i++) {
            if (off.hurt[i].state == SM_HURT_NONE) continue;
            ymoved += !near(on.hurt[i].a.y, off.hurt[i].a.y, 1e-3F);
            const f32 h0 = off.hurt[i].a.x - ox, h1 = on.hurt[i].a.x - ox;
            hurts += sm_absf(h0) > 1.0F && near(h1, k * h0, 0.05F);
        }
        CHECK(ymoved <= 3, "%d hurt capsules moved in y", ymoved);
        CHECK(hurts >= 4, "only %d hurt capsules were placed 1.4 times as far out", hurts);
        for (int i = 0; i < 4; i++) CHECK(off.ecb[i] == on.ecb[i], "the ECB changed (edge %d)", i);
    }
    printf("%s: fox jab, wide 140: checksum %016llx\n", s_fail ? "FAIL" : "PASS", (unsigned long long)ck1);
    return s_fail ? 1 : 0;
}
