// brawl_entry_props — the match-start entrance props (brawl_entry.h, research/entrances.md) posed as the app draws them, against the game's node
// places; SKIPs (77) without the game folder.
//
// The game's numbers are its probe's world places of the props' nodes (probes/dolphin with BRAWL_PROBE_SIMPLE=1 BRAWL_PROBE_NODES=133:16, the
// scenarios tests/brawl/misc_entry_*): the prop's clip frame and two nodes of each, within 0.05.
//   - Olimar's Hocotate ship takes his model scale, 0.95 (claim brawl.entry.prop-scale): BodyN 33.25 to his side, not 35;
//   - Wolf's Wolfen takes 1.28 and plays the other side's clip (`turned`, claim brawl.entry.prop-nodes): with his own it came in on his far side;
//   - the Ice Climbers' condor is turned too: with Popo's own clip it flew 40 units off by frame 77;
//   - Lucas's table (turned) matches at both facings: the probe lists the model's nodes in its own order, its nodes 0 .. 5 being the
//     model's 5, 8, 11, 14, 17, 18 (read against its first nodes in order, the table looked 1 .. 3 units off: R2-OLD's note, R3-MISC).
// And Sonic's eyes at the end of his entrance (EntryL, subaction 0x1C3, frame 60): his scripts show the yellow-eyed model (EyeYellowM, parts 2 and 3)
// only `If LA-Bit 6`, so with the scripts' own Model Changer state (vis_ev, none set) the green eyes (parts 0 and 1) are drawn and the yellow ones
// are not (claim brawl.model.changer-cond).
#include <stdio.h>
#include <string.h>

#include "brawl_article.h"
#include "brawl_entry.h"
#include "brawl_game.h"
#include "brawl_model.h"
#include "brawl_status.h"
#include "sm_imagepath.h"
#include "sm_sim.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fail++; } } while (0)

typedef struct Node { s32 bone; f32 x, y, z; } Node;
typedef struct Case {
    const char *fighter;
    s32 port, facing;
    f32 x, frame;
    Node n[2];
} Case;

// (port 0 stands at +60 facing left and plays EntryR, port 1 at -60 facing right; y 0.65 on Final Destination)
static const Case kCases[] = {
    { "pikmin", 0, -1, 60.0F, 22.0F, { { 4, 93.2500F, 20.3150F, 0.0F }, { 8, 97.1552F, 21.8705F, 8.8333F } } },          // BodyN, Cocpit1N (misc_entry_pikmin_lucas tick 20)
    { "wolf", 1, 1, -60.0F, 42.0F, { { 3, -51.1519F, 47.7110F, 113.0860F }, { 10, -28.9976F, 34.4363F, 109.0316F } } },   // HipN, LWingN (misc_entry_dedede_wolf tick 130)
    { "lucas", 0, -1, 60.0F, 62.0F, { { 5, 59.9570F, 5.6734F, -14.1332F }, { 8, 64.3412F, 1.7051F, -9.1797F } } },        // the table's nodes 5, 8 = the probe's 0, 1 (misc_entry_lucas_pikmin tick 60)
    { "lucas", 1, 1, -60.0F, 52.0F, { { 5, -59.9544F, 5.7906F, -14.1507F }, { 8, -64.7034F, 2.1977F, -19.1635F } } },     // (misc_entry_pikmin_lucas tick 140)
    { "popo", 0, -1, 60.0F, 77.0F, { { 3, 37.9672F, 38.3398F, 0.0F }, { 8, 32.4664F, 38.4997F, 0.0F } } },                // HipN, MouthN (misc_entry_popo_wario tick 75)
};

static bool near(f32 a, f32 b) { return a - b < 0.05F && b - a < 0.05F; }

int main(void)
{
    char err[256];
    if (brawl_open(SM_IMAGE_BRAWL(), err, sizeof err)) { printf("SKIP: %s\n", err); return 77; }
    for (size_t k = 0; k < sizeof kCases / sizeof *kCases; k++) {
        const Case *c = &kCases[k];
        static MatchAssets a;
        static Sim sim;
        match_assets_init(&a);
        if (brawl_match_begin(&a, err, sizeof err)) { printf("SKIP: %s\n", err); return 77; }
        const s32 chr = brawl_match_add_char(&a, c->fighter);
        if (chr < 0 || brawl_match_set_stage(&a, "FINAL", err, sizeof err)) { printf("SKIP: %s or the stage not loadable\n", c->fighter); return 77; }
        brawl_match_end(&a);
        sim_init(&sim, &a, 0, 2 + BRAWL_ARTICLE_SLOTS);
        World *w = &sim.world;
        Entity *e = brawl_spawn_entry_at(w, (CharId)chr, c->port, v3(c->x, 0.65F, 0.0F), c->facing, false, -1);
        CHECK(e != NULL, "%s: no fighter", c->fighter);
        if (!e) continue;
        brawl_ext(e)->frame = c->frame;
        BrawlEntryProp p;
        CHECK(brawl_entry_prop(w, e, &p), "%s: no entrance prop at frame %g", c->fighter, (double)c->frame);
        static BrawlArticleModel m;
        memset(&m, 0, sizeof m);
        if (!brawl_article_model_load(&m, p.kind, BRAWL_ART_GROUP_ENTRY, false)) { CHECK(false, "%s: the prop's model did not load", c->fighter); continue; }
        Mat43 root;
        brawl_entry_root(e, &p, &root);
        static RmMtx34 world[SM_MAX_BONES];
        CHECK(brawl_article_model_pose_entry(&m, p.right, p.frame, &root, world), "%s: the prop's clip did not pose", c->fighter);
        for (int i = 0; i < 2; i++) {
            const Node *n = &c->n[i];
            const RmMtx34 *g = &world[n->bone];
            const bool ok = near(g->m[0][3], n->x) && near(g->m[1][3], n->y) && near(g->m[2][3], n->z);
            printf("%-8s bone %2d  ours (%9.3f %9.3f %9.3f)  game (%9.3f %9.3f %9.3f)%s\n", c->fighter, n->bone, (double)g->m[0][3], (double)g->m[1][3],
                   (double)g->m[2][3], (double)n->x, (double)n->y, (double)n->z, ok ? "" : "  <-- differs");
            CHECK(ok, "%s: node %d is not where the game's is", c->fighter, n->bone);
        }
        brawl_article_model_free(&m);
    }
    static BrawlFighterModel fm;
    if (brawl_fighter_model_load(&fm, 0x2F, 0, err, sizeof err)) {
        static u32 parts[1024];
        const u8 vis_ev[8] = { 0 };
        const u32 n = brawl_model_parts_vis(&fm, 0x1C3, fm.sub_anim ? fm.sub_anim[0x1C3] : "", 60.0F, 0, vis_ev, parts);
        bool green = false, yellow = false;
        for (u32 i = 0; i < n; i++) green |= parts[i] == 0, yellow |= parts[i] == 2 || parts[i] == 3;
        printf("sonic    EntryL frame 60: green eyes %s, yellow eyes %s\n", green ? "drawn" : "hidden", yellow ? "drawn" : "hidden");
        CHECK(green && !yellow, "sonic: the eyes at the end of his entrance");
        brawl_fighter_model_free(&fm);
    } else {
        CHECK(false, "sonic: the model did not load (%s)", err);
    }
    printf("%s\n", s_fail ? "FAIL" : "PASS");
    return s_fail ? 1 : 0;
}
