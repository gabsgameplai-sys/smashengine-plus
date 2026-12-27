// frontend_brawl_gimmicks — Brawl's Norfair, Hanenbow and Green Hill Zone (PB-B-STG2B; engine/games/brawl/brawl_gimmick.h,
// research/brawl/stages.md) through the Sim API, Fox against Marth.
//
//   frontend_brawl_gimmicks [--brawl-iso BRAWL_ISO]
//
// Per stage: the collision's line and object counts, the blast zone, the four spawns and the ledges, as the stage file has them
// (brawltool stage NAME); then a 1700-tick match whose moving parts are checked at a few ticks, with a restore of K ticks back and a
// resim every 23 ticks that must give the same checksum and the same state bytes:
//   Norfair: hazards off, the escape capsule's collision (two objects) off from the first tick;
//   Hanenbow: Fox's down smashes (every 50 ticks from 260) turn the leaf he stands on, which carries him (he stays on the ground);
//   Luigi's Mansion: the pillars are broken as a last hit would (the upper ones after tick 300, the lower after 320): their rooms' collision goes,
//     the left upper room has collapsed at 358, all four are down for 1200 frames and rebuild (4 at 1650, their floors growing);
//   Green Hill Zone: the middle piece's lifetime cut to 10 frames at tick 300 (the probe's poke in the game): it crumbles at 310,
//     its collision is gone from 335 to 1474, the pieces across its seams have their ledges while it is gone, and it stands
//     again from 1535 (the game's frames in the poked probe run). The checkpoint post comes up after 180 frames (the game's
//     snd 0x1D17 at 177 in probe stage_greenhill) and stands; a hit at 400 spins it (240 frames and the clip's wrap) and it stands
//     again; Marth, put in the air beside the spinning ball at 404, takes its hit (10%, launched away from it) once; the first
//     background runner sets off at 901 and runs.
// The Green Hill pose (brawl_gimmick_pose_greenhill) shows the post standing and a runner while it runs.
// Then the other games' fighters on each stage (SSB64's Mario with Melee's Fox, Smash 4's Mario with Ultimate's, those whose data
// opens): 1200 ticks standing still, Green Hill's middle piece cut short as above, nobody KO'd, positions finite, restore and resim.
// SKIPs without the Brawl disc.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "brawl_fighters.h"
#include "brawl_game.h"
#include "brawl_gimmick.h"
#include "brawl_ground.h"
#include "gamedata.h"
#include "melee_game.h"
#include "sm4sh_fighters.h"
#include "sm_sim.h"
#include "ult_fighters.h"

#define K 7
#define T 1700

static int fails;
#define CHECK(c, ...)                                                                                                             \
    do {                                                                                                                          \
        if (!(c)) {                                                                                                               \
            printf("  FAIL: ");                                                                                                   \
            printf(__VA_ARGS__);                                                                                                  \
            printf("\n");                                                                                                         \
            fails++;                                                                                                              \
        }                                                                                                                         \
    } while (0)

static s32 kind_of(const char *name)
{
    for (s32 i = 0; i < BRAWL_NFIGHTERS; i++)
        if (!strcmp(kBrawlFighters[i].name, name)) return kBrawlFighters[i].kind;
    return -1;
}

// Marth (entity 1) in the air just right of the post's ball as it spins (Green Hill), still
static void place_by_post(World *w)
{
    Vec2 p = brawl_gimmick_marker_pos(w);
    Entity *m = &w->entities[1];
    m->posture.pos.x = p.x + 6.0F;
    m->posture.pos.y = p.y + 14.0F;
    m->situation = SM_AIR;
}

static s32 stage_id(const char *name)
{
    for (s32 i = 0; i < MATCH_BRAWL_STAGES; i++)
        if (match_brawl_stage(i) && !strcmp(match_brawl_stage(i), name)) return i;
    return -1;
}

typedef struct Expect {
    const char *name;
    s32 nlines, nobjects, nledges;
    f32 blast[4];   // left, right, top, bottom
} Expect;

static void run_stage(const Expect *x)
{
    printf("%s\n", x->name);
    s32 id = stage_id(x->name);
    CHECK(id >= 0, "%s is not a match_brawl_stage", x->name);
    if (id < 0) return;
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = SM_GAME_BRAWL;
    k.stage = id;
    k.nchars = 2;
    k.games[0] = k.games[1] = SM_GAME_BRAWL;
    k.kinds[0] = kind_of("fox");
    k.kinds[1] = kind_of("marth");
    for (s32 q = 2; q < MATCH_KEY_CHARS; q++) k.kinds[q] = -1;
    AssetCache cache;
    asset_cache_init(&cache, true);
    AssetEntry *e = asset_cache_get(&cache, &k, true);
    CHECK(e != NULL, "assets");
    if (!e) {
        asset_cache_free(&cache);
        return;
    }
    const Stage *st = &e->assets->stage;
    s32 spawns = 0, ledges = 0;
    for (s32 i = 0; i < st->npoints; i++) spawns += st->points[i].kind == SM_POINT_SPAWN;
    for (s32 i = 0; i < st->nlines; i++) ledges += (st->verts[st->lines[i].v0].flags & (SM_SURF_LEDGE_L | SM_SURF_LEDGE_R)) != 0;
    s32 own = st->nlines - SM_MAX_PIECES * SM_PIECE_LINES;   // (the runtime pieces' lines come after the stage's own)
    printf("  lines %d objects %d spawns %d ledges %d blast %.1f %.1f %.1f %.1f\n", own, st->nobjects, spawns, ledges,
           (double)st->blast.left, (double)st->blast.right, (double)st->blast.top, (double)st->blast.bottom);
    CHECK(own == x->nlines, "lines %d, want %d", own, x->nlines);
    CHECK(st->nobjects == x->nobjects, "objects %d, want %d", st->nobjects, x->nobjects);
    CHECK(spawns == 4, "spawns %d", spawns);
    CHECK(ledges == x->nledges, "ledges %d, want %d", ledges, x->nledges);
    CHECK(st->blast.left == x->blast[0] && st->blast.right == x->blast[1] && st->blast.top == x->blast[2] && st->blast.bottom == x->blast[3],
          "blast zone");

    static Sim sim, tmp;
    sim_init(&sim, e->assets, 77, 4);
    sim_init(&tmp, e->assets, 77, 4);
    SimSlot slots[2] = { { (CharId)asset_char_for(e->assets, SM_GAME_BRAWL, k.kinds[0]), 0 },
                         { (CharId)asset_char_for(e->assets, SM_GAME_BRAWL, k.kinds[1]), 1 } };
    sim_start_match(&sim, slots, 2);
    size_t sz = sim_state_size(&sim);
    u8 *ring[K + 1], *a = malloc(sz), *b = malloc(sz);
    for (s32 q = 0; q <= K; q++) ring[q] = malloc(sz);
    static SmPad pads[T][2];
    bool plankton = !strcmp(x->name, "PLANKTON"), greenhill = !strcmp(x->name, "GREENHILL"), norfair = !strcmp(x->name, "NORFAIR"), mansion = !strcmp(x->name, "MANSION");
    memset(pads, 0, sizeof pads);
    if (plankton)
        for (s32 u = 260; u < 520; u += 50) pads[u][0].cy = -127, pads[u + 1][0].cy = -127;   // down smashes on the spot
    s32 resim_bad = 0, resims = 0;
    f32 leaf_max = 0.0F;
    bool fox_grounded = true, capsule_off = true, seam_open = false, gone_mid = false, back = false;
    s32 crumble_t = -1;
    s32 room_fall_t = -1;   // Mansion: the tick the left upper room has collapsed (byte 2)
    bool man_off = false, man_down = false, man_rebuild = false, man_back = false;
    s32 mark_up_t = -1;   // Green Hill: the tick the post starts coming up
    bool mark_stand = false, mark_spin = false, mark_again = false, runner = false, runner_posed = false;
    f32 marth_pct = -1.0F, marth_vx = 0.0F;   // Green Hill: Marth's percent after the post's spin hit him, and which way he went
    f32 post_kb = -1.0F;                      // and its knockback (the game's on Marth at 0%: 88.8888 with hitlag 8)
    s32 post_hitlag = -1, post_hits = 0;
    for (s32 u = 0; u < T; u++) {
        sim_save(&sim, ring[u % (K + 1)]);
        if (greenhill && u == 301) brawl_gimmick_cut_life(&sim.world, 0, 10.0F);   // (the probe's poke lands after tick 300's stage update)
        if (mansion && (u == 301 || u == 321))
            for (u32 q = u == 301 ? 0 : 1; q < 4; q += 2) brawl_gimmick_break_pillar(&sim.world, q);   // (the upper pillars, then the lower ones)
        if (greenhill && u == 404) place_by_post(&sim.world);
        sim_step_pads(&sim, pads[u], 2);
        World *w = &sim.world;
        if (norfair) {   // the capsule's two objects (gr2_StgNorfairSafetyZone, StgNorfairSafetydoor: 3 and 4)
            capsule_off = capsule_off && (w->stage.obj[3].flags & SM_OBJ_OFF) && (w->stage.obj[4].flags & SM_OBJ_OFF);
        }
        if (plankton) {
            for (u32 l = 0; l < 11; l++) {
                f32 ang = brawl_gimmick_leaf(w, l);
                if (l != 10 && (ang > leaf_max || -ang > leaf_max)) leaf_max = ang < 0.0F ? -ang : ang;
            }
            if (u > 260 && u < 700 && w->entities[0].situation != SM_GROUND) fox_grounded = false;
        }
        if (mansion) {   // the left upper room (object 5) falls 10 frames after its pillar, collapses 47 later; all four down: 1200 wait, 120 rebuild
            s32 r = brawl_gimmick_room(w, 0, NULL);
            bool off = (w->stage.obj[5].flags & SM_OBJ_OFF) != 0;
            if (r == 2 && room_fall_t < 0) room_fall_t = u;
            if (u == 330) man_off = off;
            if (u == 1500) man_down = brawl_gimmick_room(w, 3, NULL) == 3 && off;
            if (u == 1650) man_rebuild = brawl_gimmick_room(w, 3, NULL) == 4 && !off;
            if (u == 1690) man_back = brawl_gimmick_room(w, 3, NULL) == 4 && w->stage.obj[5].lin[3] > -0.5F;
        }
        if (greenhill) {
            s32 s = brawl_gimmick_piece(w, 0, NULL);
            if (s == 2 && crumble_t < 0) crumble_t = u;
            bool off = (w->stage.obj[0].flags & SM_OBJ_OFF) != 0;
            if (u == 330) CHECK(!off, "the middle piece's collision is gone too early (330)");
            if (u == 340 || u == 1470) {
                gone_mid = gone_mid || off;
                CHECK(off, "the middle piece's collision at %d", u);
            }
            if (u == 1480) CHECK(!off, "the middle piece's collision is not back at 1480");
            if (u == 1540) back = s == 1;
            if (u == 400)   // the left and right pieces' seam objects (past the stage's own 11) have their ledges
                for (s32 o = 11; o < w->stage.nobjects; o++) seam_open = seam_open || ((w->stage.obj[o].flags >> SM_OBJ_SURF_SHIFT) & 0xFFu) != 0;
            s32 mk = brawl_gimmick_marker(w, NULL);
            if (mk == 5 && mark_up_t < 0) mark_up_t = u;
            if (u == 399) mark_stand = mk == 9;
            if (u == 400) brawl_gimmick_hit_marker(w);
            if (u == 402) mark_spin = mk == 8;
            for (u32 q = 0; q < w->hitlog.n; q++)
                if (w->hitlog.ev[q].kind == SM_HEV_DAMAGE && w->hitlog.ev[q].attacker < 0 && w->hitlog.ev[q].victim == 1)
                    post_kb = w->hitlog.ev[q].knockback, post_hitlag = w->hitlog.ev[q].hitlag, post_hits++;
            if (u == 440) marth_pct = w->entities[1].fighter.percent, marth_vx = w->entities[1].posture.pos.x - (brawl_gimmick_marker_pos(w).x + 6.0F);
            if (u == 700) mark_again = mk == 9;
            if (u == 1000) {
                runner = brawl_gimmick_runner(w, 0) == 8 || brawl_gimmick_runner(w, 1) == 8 || brawl_gimmick_runner(w, 2) == 8;
                static BrawlGrPose pose;
                memset(&pose, 0, sizeof pose);
                bool posed = brawl_gimmick_pose_greenhill(w, &pose);
                bool shown = false, post = false;
                for (u32 q = 0; q < pose.n; q++) {
                    if (!strncmp(pose.m[q].model, "StgGreenhill", 12) && pose.m[q].follow_model[0] && !pose.m[q].hidden) shown = true;
                    if (!strcmp(pose.m[q].model, "StgGreenhillMarker") && !pose.m[q].hidden) post = true;
                }
                runner_posed = posed && shown && post;
            }
        }
        if (u >= K && u % 23 == 0) {
            sim_load(&tmp, ring[(u + 1 - K) % (K + 1)]);
            for (s32 v = u + 1 - K; v <= u; v++) {
                if (greenhill && v == 301) brawl_gimmick_cut_life(&tmp.world, 0, 10.0F);
                if (greenhill && v == 400) brawl_gimmick_hit_marker(&tmp.world);
                if (greenhill && v == 404) place_by_post(&tmp.world);
                if (mansion && (v == 301 || v == 321))
                    for (u32 q = v == 301 ? 0 : 1; q < 4; q += 2) brawl_gimmick_break_pillar(&tmp.world, q);
                sim_step_pads(&tmp, pads[v], 2);
            }
            sim_save(&sim, a);
            sim_save(&tmp, b);
            resims++;
            if (sim_checksum(&tmp) != sim_checksum(&sim) || memcmp(a, b, sz)) resim_bad++;
        }
    }
    printf("  resims %d (%d differ)", resims, resim_bad);
    if (plankton) printf(", largest leaf turn %.1f, Fox grounded %s", (double)leaf_max, fox_grounded ? "yes" : "no");
    if (greenhill)
        printf(", crumbled at %d, back %s, seam ledges %s, post up at %d, stands %s, spins %s, again %s, Marth hit to %.1f%% (moved %.1f), runner %s (posed %s)", crumble_t, back ? "yes" : "no",
               seam_open ? "yes" : "no", mark_up_t, mark_stand ? "yes" : "no", mark_spin ? "yes" : "no", mark_again ? "yes" : "no", (double)marth_pct, (double)marth_vx,
               runner ? "yes" : "no", runner_posed ? "yes" : "no");
    if (norfair) printf(", capsule off %s", capsule_off ? "yes" : "no");
    if (mansion) printf(", room collapsed at %d, collision off %s, all down %s, rebuilding %s, rising %s", room_fall_t, man_off ? "yes" : "no", man_down ? "yes" : "no", man_rebuild ? "yes" : "no", man_back ? "yes" : "no");
    printf("\n");
    CHECK(resim_bad == 0, "restore and resim differ");
    if (norfair) CHECK(capsule_off, "the capsule's collision was on");
    if (mansion) {
        CHECK(room_fall_t == 358, "the left upper room collapsed at %d, want 358", room_fall_t);
        CHECK(man_off && man_down && man_rebuild && man_back, "the mansion's fall and rebuild");
    }
    if (plankton) CHECK(leaf_max >= 8.0F && fox_grounded, "the leaf did not turn under Fox's down smashes, or he left the ground");
    if (greenhill) {
        CHECK(crumble_t == 310, "crumbled at %d, want 310", crumble_t);
        CHECK(gone_mid && back, "the piece's cycle");
        CHECK(seam_open, "the seams' ledges while the middle piece is gone");
        CHECK(mark_up_t >= 178 && mark_up_t <= 182, "the post came up at %d, want 180", mark_up_t);
        CHECK(mark_stand && mark_spin && mark_again, "the post's stand, spin on a hit and stand again");
        CHECK(marth_pct == 10.0F && marth_vx > 10.0F, "the spin's hit on Marth: %.2f%%, %.1f away (want 10%%, launched right)", (double)marth_pct, (double)marth_vx);
        CHECK(post_hits == 1 && post_kb > 88.88F && post_kb < 88.89F && post_hitlag == 8, "the spin's hit: %d hits, knockback %.4f, hitlag %d (want 1, 88.8888, 8)", post_hits,
              (double)post_kb, post_hitlag);
        CHECK(runner && runner_posed, "a background runner at 1000 (and the pose showing it and the post)");
    }
    for (s32 q = 0; q <= K; q++) free(ring[q]);
    free(a);
    free(b);
    asset_cache_free(&cache);
}

// Two fighters of other games on the stage, standing still: none is KO'd (a floor under each spawn, through Green Hill's crumble of
// the middle piece, which nobody stands on), positions finite, restore and resim identical.
static void run_mixed(const char *stage, const GameId *g, const s32 *kind, const char *label)
{
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = SM_GAME_BRAWL;
    k.stage = stage_id(stage);
    k.nchars = 2;
    for (s32 q = 0; q < MATCH_KEY_CHARS; q++) k.kinds[q] = -1;
    for (s32 q = 0; q < 2; q++) k.games[q] = g[q], k.kinds[q] = kind[q];
    AssetCache cache;
    asset_cache_init(&cache, true);
    AssetEntry *e = asset_cache_get(&cache, &k, true);
    CHECK(e != NULL, "%s on %s: assets", label, stage);
    if (!e) {
        asset_cache_free(&cache);
        return;
    }
    static Sim sim, tmp;
    sim_init(&sim, e->assets, 5, 4);
    sim_init(&tmp, e->assets, 5, 4);
    SimSlot slots[2] = { { (CharId)asset_char_for(e->assets, g[0], kind[0]), 0 }, { (CharId)asset_char_for(e->assets, g[1], kind[1]), 1 } };
    sim_start_match(&sim, slots, 2);
    sim_rules_enable(&sim, 2);
    size_t sz = sim_state_size(&sim);
    u8 *ring[K + 1];
    for (s32 q = 0; q <= K; q++) ring[q] = malloc(sz);
    SmPad pads[2];
    memset(pads, 0, sizeof pads);
    s32 bad = 0, kos = 0;
    bool finite = true;
    for (s32 u = 0; u < 1200; u++) {
        sim_save(&sim, ring[u % (K + 1)]);
        if (u == 301) brawl_gimmick_cut_life(&sim.world, 0, 10.0F);
        sim_step_pads(&sim, pads, 2);
        const World *w = &sim.world;
        kos = w->rules.kos[0] + w->rules.kos[1];
        for (s32 q = 0; q < w->nentities; q++)
            if (w->entities[q].kind == SM_KIND_FIGHTER) {
                Vec3 p = w->entities[q].posture.pos;
                if (!(p.x == p.x && p.y == p.y) || p.x > 1e5F || p.x < -1e5F) finite = false;
            }
        if (u >= K && u % 23 == 0) {
            sim_load(&tmp, ring[(u + 1 - K) % (K + 1)]);
            for (s32 v = u + 1 - K; v <= u; v++) {
                if (v == 301) brawl_gimmick_cut_life(&tmp.world, 0, 10.0F);
                sim_step_pads(&tmp, pads, 2);
            }
            if (sim_checksum(&tmp) != sim_checksum(&sim)) bad++;
        }
    }
    printf("  %-28s on %-9s KOs %d, finite %s, resims differing %d\n", label, stage, kos, finite ? "yes" : "NO", bad);
    CHECK(kos == 0 && finite && bad == 0, "%s on %s", label, stage);
    for (s32 q = 0; q <= K; q++) free(ring[q]);
    asset_cache_free(&cache);
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) gamedata_arg(&paths, argc, argv, &i);
    u32 games = gamedata_open(&paths, GAMEDATA_ALL_GAMES);
    if (!(games & (1u << MGAME_BRAWL))) {
        printf("SKIP: no Brawl disc\n");
        return 0;
    }
    // (counts from brawltool stage NAME: the characters' planes; Green Hill's four seam lines on objects of their own)
    static const Expect kStages[] = {
        { "NORFAIR", 64, 8, 6, { -230.0F, 230.0F, 180.0F, -125.0F } },
        { "PLANKTON", 25, 12, 3, { -220.0F, 220.0F, 190.0F, -130.0F } },
        { "GREENHILL", 50, 15, 2, { -170.0F, 190.0F, 170.0F, -148.0F } },
        { "MANSION", 48, 8, 2, { -260.0F, 260.0F, 200.0F, -115.0F } },
    };
    for (size_t i = 0; i < sizeof kStages / sizeof kStages[0]; i++) run_stage(&kStages[i]);
    s32 sm4_mario = -1, ult_mario = -1;
    for (s32 q = 0; q < SM4SH_NKINDS_V117; q++)
        if (!strcmp(kSm4shKindNamesV117[q], "mario")) sm4_mario = q;
    for (s32 q = 0; q < ULT_NKINDS; q++)
        if (!strcmp(kUltKindNames[q], "mario")) ult_mario = q;
    printf("other games' fighters\n");
    for (size_t i = 0; i < sizeof kStages / sizeof kStages[0]; i++) {
        if ((games & (1u << MGAME_SSB64)) && (games & (1u << MGAME_MELEE))) {
            const GameId g[2] = { SM_GAME_SSB64, SM_GAME_MELEE };
            const s32 kd[2] = { 0, melee_kind_from_name("fox") };   // (SSB64's Mario is nFTKindMario, 0)
            run_mixed(kStages[i].name, g, kd, "ssb64:mario + melee:fox");
        }
        if ((games & (1u << MGAME_SM4SH)) && (games & (1u << MGAME_ULTIMATE))) {
            const GameId g[2] = { SM_GAME_SM4SH, SM_GAME_ULTIMATE };
            const s32 kd[2] = { sm4_mario, ult_mario };
            run_mixed(kStages[i].name, g, kd, "sm4sh:mario + ultimate:mario");
        }
    }
    printf(fails ? "FAIL (%d)\n" : "PASS\n", fails);
    return fails != 0;
}
