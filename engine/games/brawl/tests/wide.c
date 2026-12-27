// brawl_wide — the wide rule (sm_wide.h, research/ui/weeb_wide.md) in the Brawl sim; SKIPs (77) without the game folder.
//
//   brawl_wide [--necks]
//
// A Fox on Final Destination jabs, once with the rule off and twice with World.rules.wide = 160:
//   - every bone outside the neck's subtree has its world x and z offsets from the fighter 1.6 times the rule-off ones, y the same;
//   - the neck's matrix keeps its basis (the head's world scale stays 1) and follows the stretched body;
//   - the jab's hitbox and the hurt capsules' ends are placed 1.6 times as far out in x and z, not moved in y; the stored radius is unchanged
//     while the tested one (brawl_hit_radius) is the mean axis factor times it;
//   - the ECB (environment collision) is not changed by the rule;
//   - the two rule-on runs end on one checksum; a snapshot taken mid-jab, restored and re-stepped, gives the same checksum.
// --necks: for every fighter, the neck bone the rule found (NeckN, else HeadN, else BodyBN by name; the skeleton's shape rule is the last resort) and how far down the chain it sits.
#include <stdio.h>
#include <string.h>

#include "brawl_article.h"
#include "brawl_fighters.h"
#include "brawl_game.h"
#include "brawl_hit.h"
#include "brawl_skel.h"
#include "sm_imagepath.h"
#include "sm_player.h"
#include "sm_sim.h"
#include "sm_wide.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fail++; } } while (0)

typedef struct Probe {
    Mat43 world[SM_MAX_BONES];
    u32 nj;
    Hitbox hb;
    f32 tested_r;
    Hurtbox hurt[SM_HURTBOXES];
    Vec3 origin;
    s32 neck;
    s16 parent[SM_MAX_BONES];
    f32 ecb[4];
    bool have_hb;
} Probe;

static u64 run(const MatchAssets *a, s32 chr, u8 wide, Probe *pr, bool resim)
{
    static Sim sim, snap_sim;
    static u8 snap[sizeof(World)];
    sim_init(&sim, a, 0, 2 + BRAWL_ARTICLE_SLOTS);
    sim.world.rules.wide = wide;
    World *w = &sim.world;
    Entity *e = brawl_spawn_fighter(w, (CharId)chr, 0, v3(0.0F, 0.0F, 0.0F), 1);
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
                if (e->hit.hb[i].state != SM_HB_OFF && e->hit.hb[i].state != SM_HB_NEW) {
                    pr->hb = e->hit.hb[i], pr->have_hb = true;
                    pr->tested_r = brawl_hit_radius(w, e, &e->hit.hb[i]);
                    break;
                }
            if (pr->have_hb) {
                const BrawlChar *c = brawl_char(w, e);
                pr->nj = brawl_skel_pose(w, e, pr->world);
                memcpy(pr->hurt, e->hit.hurt, sizeof pr->hurt);
                pr->origin = e->posture.pos;
                pr->neck = c->neck;
                memcpy(pr->parent, c->skel.parent, sizeof(s16) * (c->skel.njoints < SM_MAX_BONES ? c->skel.njoints : SM_MAX_BONES));
                pr->ecb[0] = e->coll.diamond.top, pr->ecb[1] = e->coll.diamond.bottom, pr->ecb[2] = e->coll.diamond.left, pr->ecb[3] = e->coll.diamond.right;
            }
        }
        if (resim && t == 104) sim_save(&sim, snap);
    }
    const u64 ck = sim_checksum(&sim);
    if (resim) {
        sim_init(&snap_sim, a, 0, 2 + BRAWL_ARTICLE_SLOTS);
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

static bool load(MatchAssets *a, const char *name, s32 *chr)
{
    char err[256];
    match_assets_init(a);
    if (brawl_match_begin(a, err, sizeof err)) return false;
    *chr = brawl_match_add_char(a, name);
    if (*chr < 0 || brawl_match_set_stage(a, "FINAL", err, sizeof err)) return false;
    brawl_match_end(a);
    return true;
}

// The neck of each fighter: its bone's name and whether the name table (NeckN) found it or the shape rule did.
static void necks(void)
{
    static MatchAssets a;
    for (int i = 0; i < BRAWL_NFIGHTERS; i++) {
        s32 chr;
        if (!load(&a, kBrawlFighters[i].name, &chr)) { printf("%-16s (not loadable)\n", kBrawlFighters[i].name); continue; }
        static Sim sim;
        sim_init(&sim, &a, 0, 2 + BRAWL_ARTICLE_SLOTS);
        const BrawlChar *c = (const BrawlChar *)world_char(&sim.world, (CharId)chr);
        if (!c || c->neck < 0) { printf("%-16s no neck\n", kBrawlFighters[i].name); continue; }
        int depth = 0;
        for (s16 p = c->skel.parent[c->neck]; p >= 0; p = c->skel.parent[p]) depth++;
        if (!(c->joint_name && !strcmp(c->joint_name[c->neck], "NeckN"))) {   // (the shape rule's pick: its chain from the root and the bones that hang below it)
            printf("  chain:");
            s16 path[32];
            int len = 0;
            for (s16 p = c->neck; p >= 0 && len < 32; p = c->skel.parent[p]) path[len++] = p;
            while (len--) printf(" %s", c->joint_name[path[len]]);
            printf("  | below:");
            for (u32 j = 0; j < c->skel.njoints; j++)
                if (c->skel.parent[j] == c->neck) printf(" %s", c->joint_name[j]);
            printf("\n");
        }
        printf("%-16s neck %3d %-12s depth %d  %s\n", kBrawlFighters[i].name, c->neck, c->joint_name ? c->joint_name[c->neck] : "?", depth,
               c->joint_name && !strcmp(c->joint_name[c->neck], "NeckN") ? "named" : "fallback");
    }
}

static const BrawlChar *s_dump_c;
static void dump(s16 j, int d)
{
    printf("%*s%s\n", d * 2, "", s_dump_c->joint_name[j]);
    for (u32 q = 0; q < s_dump_c->skel.njoints; q++)
        if (s_dump_c->skel.parent[q] == j) dump((s16)q, d + 1);
}

int main(int argc, char **argv)
{
    char err[256];
    if (brawl_open(SM_IMAGE_BRAWL(), err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 77;
    }
    if (argc > 1 && !strcmp(argv[1], "--necks")) {
        necks();
        return 0;
    }
    if (argc > 2 && !strcmp(argv[1], "--tree")) {
        static MatchAssets t;
        s32 chr;
        static Sim sim;
        if (!load(&t, argv[2], &chr)) return 1;
        sim_init(&sim, &t, 0, 2 + BRAWL_ARTICLE_SLOTS);
        s_dump_c = (const BrawlChar *)world_char(&sim.world, (CharId)chr);
        dump(0, 0);
        return 0;
    }
    static MatchAssets a;
    s32 fox;
    if (!load(&a, "fox", &fox)) { printf("FAIL setup: fox or stage\n"); return 1; }
    static Probe off, on;
    memset(&off, 0, sizeof off), memset(&on, 0, sizeof on);
    const f32 k = 1.6F;
    run(&a, fox, 0, &off, false);
    const u64 ck1 = run(&a, fox, 160, &on, true);
    const u64 ck2 = run(&a, fox, 160, NULL, false);
    CHECK(ck1 == ck2, "determinism: two rule-on runs end on different checksums");
    CHECK(off.have_hb && on.have_hb, "the jab never made a hitbox");
    if (off.have_hb && on.have_hb) {
        const f32 ox = off.origin.x, oz = off.origin.z;
        int bodies = 0, ymoved = 0;
        CHECK(off.nj == on.nj && off.nj > 20, "bone counts differ or are few (%u, %u)", off.nj, on.nj);
        for (u32 j = 1; j < off.nj; j++) {
            bool head = false;
            for (s32 p = (s32)j, g = 0; p >= 0 && g < (s32)off.nj && !head; p = off.parent[p], g++) head = p == off.neck;
            if (head) continue;
            const Mat43 *m0 = &off.world[j], *m1 = &on.world[j];
            if (!near(m1->m[3][1], m0->m[3][1], 1e-3F)) { ymoved++; continue; }
            if (sm_absf(m0->m[3][0] - ox) < 0.5F && sm_absf(m0->m[3][2] - oz) < 0.5F) continue;
            bodies++;
            CHECK(near(m1->m[3][0] - ox, k * (m0->m[3][0] - ox), 0.02F) && near(m1->m[3][2] - oz, k * (m0->m[3][2] - oz), 0.02F),
                  "bone %u is not stretched by 1.6 about the fighter", j);
        }
        CHECK(ymoved <= 4, "%d bones moved in y", ymoved);
        CHECK(bodies >= 10, "only %d bones were stretched", bodies);
        CHECK(off.neck > 0 && off.neck == on.neck, "no neck found");
        if (off.neck > 0) {
            const Mat43 *n0 = &off.world[off.neck], *n1 = &on.world[off.neck];
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 3; c++) CHECK(near(n0->m[r][c], n1->m[r][c], 1e-4F), "the neck's basis changed at [%d][%d]", r, c);
            CHECK(!near(n0->m[3][0], n1->m[3][0], 1e-3F) || sm_absf(n0->m[3][0] - ox) < 0.5F, "the neck did not follow the stretched body");
        }
        CHECK(near(on.hb.pos.y, off.hb.pos.y, 1e-3F), "the hitbox moved in y");
        const f32 d0 = off.hb.pos.x - ox, d1 = on.hb.pos.x - ox, z0 = off.hb.pos.z - oz, z1 = on.hb.pos.z - oz;
        CHECK(sm_absf(d0) < 0.5F || near(d1, k * d0, 0.05F), "the hitbox x offset %.3f is not 1.6 times %.3f", (double)d1, (double)d0);
        CHECK(sm_absf(z0) < 0.5F || near(z1, k * z0, 0.05F), "the hitbox z offset %.3f is not 1.6 times %.3f", (double)z1, (double)z0);
        CHECK(on.hb.radius == off.hb.radius, "the stored hitbox radius changed (%.3f, %.3f)", (double)on.hb.radius, (double)off.hb.radius);
        CHECK(near(on.tested_r, sm_wide_radius(k, off.hb.radius), 1e-3F) && near(off.tested_r, off.hb.radius, 1e-6F), "the tested radius %.3f is not the mean axis factor times %.3f",
              (double)on.tested_r, (double)off.hb.radius);
        int hurts = 0, hy = 0;
        for (int i = 0; i < SM_HURTBOXES; i++) {
            if (off.hurt[i].state == SM_HURT_NONE) continue;
            hy += !near(on.hurt[i].wa.y, off.hurt[i].wa.y, 1e-3F) || !near(on.hurt[i].wb.y, off.hurt[i].wb.y, 1e-3F);
            const f32 a0 = off.hurt[i].wa.x - ox, a1 = on.hurt[i].wa.x - ox, b0 = off.hurt[i].wb.x - ox, b1 = on.hurt[i].wb.x - ox;
            hurts += (sm_absf(a0) > 1.0F && near(a1, k * a0, 0.05F)) && (sm_absf(b0) < 0.5F || near(b1, k * b0, 0.05F));
        }
        CHECK(hy <= 4, "%d hurt capsules moved in y", hy);
        CHECK(hurts >= 4, "only %d hurt capsules had both ends placed 1.6 times as far out", hurts);
        for (int i = 0; i < 4; i++) CHECK(off.ecb[i] == on.ecb[i], "the ECB changed (edge %d)", i);
    }
    printf("%s: fox jab, wide 160: checksum %016llx\n", s_fail ? "FAIL" : "PASS", (unsigned long long)ck1);
    return s_fail ? 1 : 0;
}
