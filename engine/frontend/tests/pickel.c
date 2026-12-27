// frontend_pickel — Steve's (Ultimate kind "pickel") state machines and material math, headless: not a trace suite
// (fighters are judged in verify sessions), a check that each special runs its course and spends what it should.
//
//   frontend_pickel [GAMEDATA_USAGE] [--verbose]
//
// Steve and Ultimate Mario on Ultimate's Final Destination:
//   start    wooden tools at param_durability_data_table's row 4 (sword 25, the rest 70), the start materials;
//   tools    jabs that hit Mario wear the sword (FLOAT_ATTACK_DURABILITY a hit); worn to nothing it breaks;
//   craft    by the table (it drops in at table_entry_frame), with 10 iron and the sword broken: every tool iron
//            (the broken one made, the rest upgraded), iron paid once (4);
//   mining   the special held while walking: the dig goes on (materials grow);
//   minecart side special: RIDE -> DRIVE, the cart moving, his jump out, the empty cart driving on;
//   elytra   up special in the air: HI_WAIT -> GLIDING, far sideways before it ends;
//   TNT      down special: the TNT (50 points paid), held the redstone, released the plate; Mario on the plate
//            sets it off (Mario damaged, the TNT gone);
//   anvil    down air with iron: the anvil drops with him on it, 1 iron spent;
//   resim    a restore-and-resim across all of it is byte-identical.
// His own normals (steve_normals): the jab as the sword's partial over Wait, again while held, hitting; up tilt's axe;
// down tilt's fire and down smash's two lavas; the grab reeling in; mining while walking backwards (facing kept); the
// glide's pitch on the model.
// And Melee Fox on Brawl's Smashville: he stands on Steve's TNT, and the minecart hits him.
// SKIPs (passes) without the games' data.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "gamedata.h"
#include "melee_game.h"
#undef ATTR
#include "sm_sim.h"
#include "ult_fighters.h"
#include "ult_article.h"
#include "ult_game.h"
#include "ult_status.h"

static int s_fail, s_verbose;
#define CHECK(c, ...)                                                                                              \
    do {                                                                                                           \
        if (!(c)) {                                                                                                \
            s_fail++;                                                                                              \
            printf("FAIL: ");                                                                                      \
            printf(__VA_ARGS__);                                                                                   \
            printf("\n");                                                                                          \
        }                                                                                                          \
    } while (0)

typedef struct Ftr { s32 game, kind; } Ftr;

static Sim s_sim;
static SmPad s_pad[4];

static MatchAssets *build(s32 stage_game, s32 stage, const Ftr *f, s32 n)
{
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = stage_game;
    k.stage = stage;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    for (s32 i = 0; i < n; i++) k.games[k.nchars] = f[i].game, k.kinds[k.nchars++] = f[i].kind;
    char err[256];
    u64 hash;
    double ms;
    MatchAssets *a = asset_cache_build_detached(&k, &hash, &ms, err, sizeof err);
    if (!a) printf("  (assets: %s)\n", err);
    return a;
}

static bool start(MatchAssets *a, const Ftr *f, s32 n)
{
    sim_init(&s_sim, a, 1, SM_MAX_ENTITIES);
    SimSlot sl[4];
    for (s32 i = 0; i < n; i++) {
        s32 c = asset_char_for(a, f[i].game, f[i].kind);
        if (c < 0) return false;
        sl[i] = (SimSlot){ (CharId)c, i };
    }
    return sim_start_match(&s_sim, sl, n);
}

static Entity *fighter(s32 port)
{
    World *w = &s_sim.world;
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].fighter.port == port) return &w->entities[i];
    return NULL;
}

static void step(void) { sim_step_pads(&s_sim, s_pad, 4); }
static void idle(s32 n)
{
    memset(s_pad, 0, sizeof s_pad);
    for (s32 i = 0; i < n; i++) step();
}
static UltExt *ux(s32 port) { return ult_ext(fighter(port)); }
static s32 status(s32 port) { return ux(port)->status; }

static s32 count_kind(u16 kind)
{
    s32 n = 0;
    for (s32 i = 0; i < SM_MAX_PIECES; i++) n += piece_atc(&s_sim.world, i) && piece_atc(&s_sim.world, i)->kind == kind;
    return n;
}

// The cart's jump lock (WEAPON_PICKEL_TROLLEY_..._JUMP_DISABLE_FRAME: pkw[4]) shortened, so a test can jump out early.
static void cart_unlock(void)
{
    World *w = &s_sim.world;
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_ARTICLE && w->entities[i].art.kind == 0x231) ult_art(&w->entities[i])->pkw[4] = 0;
}

static s32 count_articles(s32 kind)
{
    s32 n = 0;
    World *w = &s_sim.world;
    for (s32 i = 0; i < w->nentities; i++) n += w->entities[i].kind == SM_KIND_ARTICLE && w->entities[i].art.kind == kind;
    return n;
}

static void settle(void)
{
    for (s32 t = 0; t < 900; t++) {
        idle(1);
        if (t > 300 && fighter(0)->situation == SM_GROUND && fighter(1)->situation == SM_GROUND && status(0) == UST_WAIT) break;
    }
}

// Steve walks toward x (stick), until within d.
static void walk_to(f32 x, f32 d)
{
    for (s32 t = 0; t < 400; t++) {
        Entity *e = fighter(0);
        f32 dx = x - e->posture.pos.x;
        if (dx < d && dx > -d) break;
        memset(s_pad, 0, sizeof s_pad);
        s_pad[0].sx = dx > 0 ? 60 : -60;
        step();
    }
    idle(10);
}

static void ultimate_fd(Ftr steve, Ftr mario)
{
    Ftr f[2] = { steve, mario };
    MatchAssets *a = build(SM_GAME_ULTIMATE, 0, f, 2);
    if (!a) return;
    if (!start(a, f, 2)) {
        printf("  no start\n");
        match_assets_free(a);
        free(a);
        return;
    }
    World *w = &s_sim.world;
    settle();
    Entity *e = fighter(0);
    // start: wooden tools, the start materials
    f32 d[4];
    s32 m[4];
    for (s32 k = 0; k < 4; k++) m[k] = ult_pickel_tool(w, e, k, &d[k]);
    printf("  start: tools %d %d %d %d, durability %.0f %.0f %.0f %.0f; materials %d %d %d %d %d %d %d\n", m[0], m[1], m[2], m[3], d[0], d[1], d[2],
           d[3], ux(0)->pk_material[0], ux(0)->pk_material[1], ux(0)->pk_material[2], ux(0)->pk_material[3], ux(0)->pk_material[4],
           ux(0)->pk_material[5], ux(0)->pk_material[6]);
    CHECK(m[0] == 1 && m[1] == 1 && m[2] == 1 && m[3] == 1 && d[0] == 25.0F && d[1] == 70.0F && d[2] == 70.0F && d[3] == 70.0F,
          "start: wooden tools 25/70/70/70");
    CHECK(count_kind(0x235) == 1, "start: the crafting table dropped in (%d)", count_kind(0x235));
    // tools: jab Mario
    walk_to(fighter(1)->posture.pos.x - 9.0F * (f32)(fighter(1)->posture.pos.x > fighter(0)->posture.pos.x ? 1 : -1), 2.0F);
    f32 sword0 = ux(0)->pk_tool_dur[0];
    f32 pc0 = fighter(1)->fighter.percent;
    for (s32 t = 0; t < 120; t++) {
        memset(s_pad, 0, sizeof s_pad);
        s_pad[0].buttons = (t % 20) < 2 ? SM_PAD_A : 0;   // forward tilts (the sword)
        s_pad[0].sx = (t % 20) < 2 ? (s8)(fighter(0)->posture.facing * 50) : 0;
        step();
        if (s_verbose && t % 10 == 0)
            printf("    jab t%d steve %.1f facing %d status %x motion %d held %d | mario %.1f\n", t, fighter(0)->posture.pos.x, fighter(0)->posture.facing,
                   status(0), ux(0)->motion, ux(0)->pk_held, fighter(1)->posture.pos.x);
    }
    idle(30);
    if (s_verbose) {
        const UltChar *uc = ult_char(w, fighter(0));
        s32 mi = 71;
        printf("    motion %d kind %llx script %llx game %u\n", mi, (unsigned long long)uc->motions[mi].kind,
               (unsigned long long)uc->motions[mi].game_script, uc->motions[mi].game);
    }
    printf("  tools: jabs: Mario %.1f%% -> %.1f%%, sword durability %.1f -> %.1f\n", pc0, fighter(1)->fighter.percent, sword0, ux(0)->pk_tool_dur[0]);
    CHECK(fighter(1)->fighter.percent > pc0, "tools: the jabs hit");
    CHECK(ux(0)->pk_tool_dur[0] < sword0, "tools: the sword wore");
    // craft: the sword broken, 10 iron, by the table
    ux(0)->pk_tool_dur[0] = 0.0F;
    ux(0)->pk_material[3] = 10;
    s32 tslot = ux(0)->pk_table_piece;
    Vec2 tp = tslot >= 0 && piece_atc(w, tslot) ? piece_pos(w, tslot, SM_GAME_ULTIMATE) : (Vec2){ 0, 0 };
    walk_to(tp.x, 3.0F);
    memset(s_pad, 0, sizeof s_pad);
    s32 seen = 0;
    for (s32 t = 0; t < 120; t++) {
        s_pad[0].buttons = t < 2 ? SM_PAD_B : 0;
        step();
        s32 s = status(0);
        if (s == UST_PK_N2) seen |= 1;
        if (s == UST_PK_N2_CRAFT) seen |= 2;
        if (s == UST_PK_N2_SUCCESS) seen |= 4;
    }
    for (s32 k = 0; k < 4; k++) m[k] = ult_pickel_tool(w, fighter(0), k, &d[k]);
    printf("  craft: statuses seen %x; tools %d %d %d %d (%.0f %.0f %.0f %.0f); iron %d\n", seen, m[0], m[1], m[2], m[3], d[0], d[1], d[2], d[3],
           ux(0)->pk_material[3]);
    CHECK(seen == 7, "craft: N2 -> N2_CRAFT -> N2_SUCCESS (seen %x)", seen);
    CHECK(m[0] == 3 && m[1] == 3 && m[2] == 3 && m[3] == 3 && ux(0)->pk_material[3] == 6, "craft: iron tools, 4 iron paid");
    // mining while walking: the special held, the stick forward
    s32 sum0 = 0, sum1 = 0;
    for (s32 k = 0; k < 7; k++) sum0 += ux(0)->pk_material[k];
    idle(70);   // (DISABLE_CRAFT_FRAME)
    walk_to(fighter(0)->posture.pos.x + 40.0F * (f32)(fighter(0)->posture.pos.x < 0 ? 1 : -1), 3.0F);
    bool walked = false;
    for (s32 t = 0; t < 120; t++) {
        memset(s_pad, 0, sizeof s_pad);
        s_pad[0].buttons = SM_PAD_B;
        if (t >= 30) s_pad[0].sx = (s8)(fighter(0)->posture.facing > 0 ? 50 : -50);
        step();
        walked |= (status(0) == UST_WALK && ux(0)->pk_ov != 0) || status(0) == 0x1EF || status(0) == 0x1F0;   // (N1_WALK, N1_WALK_BACK: the interpreted mining)
    }
    idle(20);
    for (s32 k = 0; k < 7; k++) sum1 += ux(0)->pk_material[k];
    printf("  mining: walked mining %s; materials %d -> %d\n", walked ? "yes" : "no", sum0, sum1);
    CHECK(walked && sum1 > sum0, "mining: walking keeps the dig going");
    // minecart
    idle(30);
    s32 iron0 = ux(0)->pk_material[3];
    seen = 0;
    f32 x0 = fighter(0)->posture.pos.x;
    s8 dir = fighter(0)->posture.pos.x < 0 ? 127 : -128;
    for (s32 t = 0; t < 200; t++) {
        memset(s_pad, 0, sizeof s_pad);
        if (t < 3) s_pad[0].sx = dir, s_pad[0].buttons = SM_PAD_B;
        if (t >= 60 && t < 64) s_pad[0].buttons = SM_PAD_X;
        if (t == 30) cart_unlock();   // (the game's jump lock is 90 ticks, claim ult.pickel.cart-jump-disable; the test jumps out at 60)
        step();
        s32 s = status(0);
        if (s == UST_PK_S_RIDE) seen |= 1;
        if (s == UST_PK_S_DRIVE) seen |= 2;
        if (s == UST_PK_S_JUMP) seen |= 4;
        if (t == 58 && s_verbose) printf("    cart t58: steve %.1f (from %.1f)\n", fighter(0)->posture.pos.x, x0);
    }
    printf("  minecart: statuses seen %x, moved %.1f, carts %d, iron %d -> %d\n", seen, fighter(0)->posture.pos.x - x0, count_articles(0x231), iron0,
           ux(0)->pk_material[3]);
    CHECK(seen == 7, "minecart: RIDE -> DRIVE -> JUMP (seen %x)", seen);
    CHECK(ux(0)->pk_material[3] == iron0 - 1, "minecart: 1 iron spent");
    idle(200);
    CHECK(count_articles(0x231) == 0, "minecart: the empty cart's lifetime ends it (%d left)", count_articles(0x231));
    // the empty cart's catch: Steve jumps out early, the cart runs on into Mario standing ahead
    for (s32 t = 0; t < 400 && !(fighter(1)->situation == SM_GROUND && status(1) == UST_WAIT); t++) idle(1);   // (Mario back)
    walk_to(-30.0F, 3.0F);
    walk_to(-25.0F, 1.0F);   // (facing right)
    fighter(1)->posture.pos.x = fighter(1)->posture.pos_prev.x = 22.0F;   // (was 10: the ridden cart's box is a unit in front and reaches a record early now (wave 35g, ult.pickel.cart-reach), so at 10 it hit Mario while Steve still rode it)
    idle(20);
    s32 caught = 0;
    for (s32 t = 0; t < 200; t++) {
        memset(s_pad, 0, sizeof s_pad);
        if (t < 3) s_pad[0].sx = 127, s_pad[0].buttons = SM_PAD_B;
        if (t >= 32 && t < 36) s_pad[0].buttons = SM_PAD_X;
        if (t == 24) cart_unlock();
        step();
        if (status(1) == UST_CATCHED_PICKEL_TROLLEY) caught++;
        if (s_verbose && t % 10 == 0) {
            const Entity *c = NULL;
            for (s32 i = 0; i < w->nentities; i++)
                if (w->entities[i].kind == SM_KIND_ARTICLE && w->entities[i].art.kind == 0x231) c = &w->entities[i];
            printf("    catch t%d steve %.1f st %x | cart %.1f,%.1f sit %d | mario %.1f,%.1f st %x\n", t, fighter(0)->posture.pos.x, status(0),
                   c ? c->posture.pos.x : 0.0F, c ? c->posture.pos.y : 0.0F, c ? c->situation : -1, fighter(1)->posture.pos.x,
                   fighter(1)->posture.pos.y, status(1));
        }
    }
    printf("  minecart: Mario held in the empty cart %d frames, then %x\n", caught, status(1));
    CHECK(caught > 10 && status(1) != UST_CATCHED_PICKEL_TROLLEY, "minecart: the empty cart catches, the catch ends");
    idle(120);
    // the table re-made: guard held, the special on the ground (create_table_material: 2 wood)
    s32 wood0 = ux(0)->pk_material[1];
    seen = 0;
    for (s32 t = 0; t < 60; t++) {
        memset(s_pad, 0, sizeof s_pad);
        s_pad[0].buttons = SM_PAD_R | (t >= 6 && t < 9 ? SM_PAD_B : 0);
        step();
        if (status(0) == UST_PK_RECREATE_TABLE) seen = 1;
    }
    idle(60);
    printf("  table: re-made %s, tables %d, wood %d -> %d\n", seen ? "yes" : "no", count_kind(0x235), wood0, ux(0)->pk_material[1]);
    CHECK(seen && count_kind(0x235) == 1 && ux(0)->pk_material[1] == wood0 - 2, "table: guard + special re-makes it for 2 wood");
    // the table broken: a new one 240 frames after it is gone (SPECIAL_N2_TABLE_REPLASE_FRAME = table_entry_frame), for 2 wood
    wood0 = ux(0)->pk_material[1];
    piece_destroy(&s_sim.world, ux(0)->pk_table_piece);
    idle(238);
    s32 before = count_kind(0x235);
    idle(4);
    printf("  table: broken, %d after 238 frames, %d after 242, wood %d -> %d\n", before, count_kind(0x235), wood0, ux(0)->pk_material[1]);
    CHECK(before == 0 && count_kind(0x235) == 1 && ux(0)->pk_material[1] == wood0 - 2, "table: a broken table comes back on its own 240 frames on, for 2 wood");
    // elytra: jump, up special
    walk_to(0.0F, 5.0F);
    seen = 0;
    x0 = fighter(0)->posture.pos.x;
    f32 maxdx = 0.0F;
    s32 air = 0;
    for (s32 t = 0; t < 320; t++) {
        memset(s_pad, 0, sizeof s_pad);
        if (t < 4) s_pad[0].buttons = SM_PAD_X;
        if (t >= 14 && t < 17) s_pad[0].sy = 127, s_pad[0].buttons = SM_PAD_B;
        step();
        s32 s = status(0);
        if (s == UST_PK_HI_WAIT) seen |= 1;
        if (s == UST_PK_HI_GLIDING) seen |= 2, air++;
        if (s_verbose && (s == UST_PK_HI_GLIDING || s == UST_PK_HI_WAIT) && t % 4 == 0)
            printf("    glide t%d st %x pos %.1f,%.1f angle %.1f speed %.2f v %.2f,%.2f\n", t, s, fighter(0)->posture.pos.x, fighter(0)->posture.pos.y,
                   ux(0)->sf[0], ux(0)->sf[1], ux(0)->sf[3], ux(0)->sf[4]);
        f32 dx = fighter(0)->posture.pos.x - x0;
        if (dx < 0) dx = -dx;
        if (dx > maxdx) maxdx = dx;
    }
    printf("  elytra: statuses seen %x, %d frames gliding, %.1f sideways\n", seen, air, maxdx);
    CHECK(seen == 3 && air > 30 && maxdx > 40.0F, "elytra: HI_WAIT -> GLIDING, a long glide");
    idle(200);
    // TNT: down special held, walk, release (Mario out of the way, across the stage)
    walk_to(-20.0F, 3.0F);
    fighter(1)->posture.pos.x = 50.0F;
    fighter(1)->posture.pos_prev.x = 50.0F;
    idle(10);
    s32 pts0 = ux(0)->pk_material[0] * 2 + ux(0)->pk_material[1] * 5 + ux(0)->pk_material[2] * 5 + ux(0)->pk_material[3] * 10;
    seen = 0;
    for (s32 t = 0; t < 140; t++) {
        memset(s_pad, 0, sizeof s_pad);
        s_pad[0].sy = t < 3 ? -127 : 0;
        s_pad[0].buttons = t < 80 ? SM_PAD_B : 0;
        if (t >= 50 && t < 70) s_pad[0].sx = -60;
        step();
        s32 s = status(0);
        if (s == UST_PK_LW_BOMB) seen |= 1;
        if (ux(0)->pk_ov == 3) seen |= 2;   // (the redstone walk; let go, the plate from the upper body's motion)
        if (s_verbose && t % 10 == 0)
            printf("    tnt t%d st %x ov %d pos %.1f TNT %d plate %d redstone %d\n", t, s, ux(0)->pk_ov, fighter(0)->posture.pos.x, count_kind(0x1AF),
                   count_kind(0x233), ux(0)->pk_material[5]);
    }
    s32 pts1 = ux(0)->pk_material[0] * 2 + ux(0)->pk_material[1] * 5 + ux(0)->pk_material[2] * 5 + ux(0)->pk_material[3] * 10;
    printf("  TNT: statuses seen %x, TNT %d, plates %d, points %d -> %d\n", seen, count_kind(0x1AF), count_kind(0x233), pts0, pts1);
    CHECK(seen == 3 && count_kind(0x1AF) == 1 && count_kind(0x233) == 1, "TNT: the TNT and its plate");
    CHECK(pts0 - pts1 >= 50, "TNT: 50 points paid (%d)", pts0 - pts1);
    // Mario (wherever the earlier hits left him) walks onto the plate from out of its reach
    s32 ps = -1;
    for (s32 i = 0; i < SM_MAX_PIECES; i++)
        if (piece_atc(w, i) && piece_atc(w, i)->kind == 0x233) ps = i;
    Vec2 pp = ps >= 0 ? piece_pos(w, ps, SM_GAME_ULTIMATE) : (Vec2){ 0, 0 };
    f32 mpc = fighter(1)->fighter.percent;
    bool boom = false;
    for (s32 t = 0; t < 400 && !boom; t++) {
        memset(s_pad, 0, sizeof s_pad);
        f32 dx = pp.x - fighter(1)->posture.pos.x;
        s_pad[1].sx = dx > 1.0F ? 50 : dx < -1.0F ? -50 : 0;
        step();
        boom = count_kind(0x1AF) == 0;
    }
    idle(20);
    printf("  TNT: set off %s; Mario %.1f%% -> %.1f%%\n", boom ? "yes" : "no", mpc, fighter(1)->fighter.percent);
    CHECK(boom, "TNT: the plate sets it off");
    // anvil: jump, down air
    idle(120);
    // (the blast can have thrown Steve himself: his tumble and down run the interpreter now; wait until he is on his feet)
    for (s32 t = 0; t < 400 && status(0) >= UST_DAMAGE && status(0) <= 0x5F; t++) idle(1);
    idle(20);
    ux(0)->pk_material[3] = 5;
    seen = 0;
    s32 anvils = 0;
    for (s32 t = 0; t < 120; t++) {
        memset(s_pad, 0, sizeof s_pad);
        if (t < 10) s_pad[0].buttons = SM_PAD_X;
        if (t >= 16 && t < 19) s_pad[0].sy = -127, s_pad[0].buttons = SM_PAD_A;
        step();
        if (status(0) == UST_PK_ATTACK_AIR_LW_START) seen |= 1;
        if (count_articles(0x238) > anvils) anvils = count_articles(0x238);
    }
    printf("  anvil: status seen %x, anvils %d, iron 5 -> %d\n", seen, anvils, ux(0)->pk_material[3]);
    CHECK(seen && anvils == 1 && ux(0)->pk_material[3] == 4, "anvil: one dropped, 1 iron");
    // restore and resim across Steve's specials
    size_t n = sim_state_size(&s_sim);
    u8 *snap = malloc(n), *a1 = malloc(n * 240), *b = malloc(n);
    sim_save(&s_sim, snap);
    bool same = true;
    for (int pass = 0; pass < 2; pass++) {
        sim_load(&s_sim, snap);
        for (s32 t = 0; t < 240; t++) {
            memset(s_pad, 0, sizeof s_pad);
            s32 ph = t % 80;
            if (ph < 3) s_pad[0].sx = 127, s_pad[0].buttons = SM_PAD_B;            // the cart
            if (ph >= 40 && ph < 44) s_pad[0].buttons = SM_PAD_X;
            if (ph >= 50 && ph < 53) s_pad[0].sy = -127, s_pad[0].buttons = SM_PAD_B;
            s_pad[1].buttons = (t % 15) < 2 ? SM_PAD_A : 0;
            step();
            if (pass == 0) sim_save(&s_sim, a1 + n * (size_t)t);
            else {
                sim_save(&s_sim, b);
                if (memcmp(b, a1 + n * (size_t)t, n) != 0) same = false;
            }
        }
    }
    printf("  restore-and-resim across his specials %s\n", same ? "identical" : "DIFFERS");
    CHECK(same, "the resim differs");
    free(snap);
    free(a1);
    free(b);
    match_assets_free(a);
    free(a);
}

// Steve facing Mario at distance d (Mario moved there, both settled on the floor).
static void face_mario(f32 d)
{
    idle(30);
    walk_to(-20.0F, 3.0F);
    walk_to(-15.0F, 1.0F);   // (facing right)
    fighter(1)->posture.pos.x = fighter(1)->posture.pos_prev.x = fighter(0)->posture.pos.x + d;
    idle(30);
}

// His normals that are his own (ATTACK pre 0x89470, the ATTACK variants, the articles of game_attacklw3 / _lw4, the
// fishing rod's CATCH_PULL), the mining and redstone walks backwards, the glide's pitch.
static void steve_normals(Ftr steve, Ftr mario)
{
    Ftr f[2] = { steve, mario };
    MatchAssets *a = build(SM_GAME_ULTIMATE, 0, f, 2);
    if (!a) return;
    if (!start(a, f, 2)) {
        match_assets_free(a);
        free(a);
        return;
    }
    World *w = &s_sim.world;
    settle();
    const UltChar *uc = ult_char(w, fighter(0));
    // jab: a sword swing over the standing motion (the partial attack_s3_s, its script), held: swung again
    face_mario(10.0F);
    f32 pc0 = fighter(1)->fighter.percent;
    s32 swings = 0, ov = 0, wait = 0;
    f32 last = 99.0F;
    for (s32 t = 0; t < 70; t++) {
        memset(s_pad, 0, sizeof s_pad);
        s_pad[0].buttons = SM_PAD_A;
        step();
        UltExt *x = ux(0);
        if (x->pk_ov == 4) ov++;
        if (x->status == UST_WAIT) wait++;
        if (x->part_motion >= 0 && x->part_frame < last) swings++;
        last = x->part_motion >= 0 ? x->part_frame : 99.0F;
    }
    idle(40);
    s32 sw = ult_motion_index(uc, ult_h40("attack_s3_s"));
    printf("  jab: %d frames in the swing overlay (%d standing), %d swings held; Mario %.1f%% -> %.1f%%\n", ov, wait, swings, pc0,
           fighter(1)->fighter.percent);
    CHECK(sw >= 0 && ov > 30 && wait > 30 && swings >= 2, "jab: the sword swings over Wait, again while held");
    CHECK(fighter(1)->fighter.percent > pc0, "jab: the swing hits");
    CHECK(ux(0)->pk_ov == 0 && (ux(0)->part_motion < 0 || ux(0)->part_script == 3), "jab: the overlay ends with the swing (the arm hold may remain)");
    // up tilt: the axe (attack_hi3) as the partial
    memset(s_pad, 0, sizeof s_pad);
    s_pad[0].sy = 70, s_pad[0].buttons = SM_PAD_A;
    step();
    s32 hi3 = ult_motion_index(uc, ult_h40("attack_hi3"));
    CHECK(ux(0)->pk_ov == 4 && ux(0)->part_motion == hi3, "up tilt: attack_hi3 over the movement (ov %d part %d)", ux(0)->pk_ov,
          ux(0)->part_motion);
    idle(60);
    // down tilt: the fire on the floor ahead (pickel_fire), its hits
    face_mario(6.0F);
    pc0 = fighter(1)->fighter.percent;
    s32 fires = 0;
    for (s32 t = 0; t < 60; t++) {
        memset(s_pad, 0, sizeof s_pad);
        if (t < 2) s_pad[0].sy = -70, s_pad[0].buttons = SM_PAD_A;
        step();
        if (count_articles(0x243) > fires) fires = count_articles(0x243);
        if (s_verbose && t % 5 == 0)
            for (s32 i = 0; i < w->nentities; i++)
                if (w->entities[i].kind == SM_KIND_ARTICLE && w->entities[i].art.kind == 0x243)
                    printf("    fire t%d at %.1f,%.1f (steve %.1f, mario %.1f %.1f%% st %x) hb0 state %d bone %d\n", t, w->entities[i].posture.pos.x,
                           w->entities[i].posture.pos.y, fighter(0)->posture.pos.x, fighter(1)->posture.pos.x, fighter(1)->fighter.percent, status(1), w->entities[i].hit.hb[0].state,
                           w->entities[i].hit.hb[0].bone);
    }
    idle(30);
    printf("  down tilt: fires %d, Mario %.1f%% -> %.1f%%\n", fires, pc0, fighter(1)->fighter.percent);
    CHECK(fires == 1 && fighter(1)->fighter.percent > pc0, "down tilt: the fire burns Mario");
    // down smash: two lavas (MELT_LR 1 then -1)
    face_mario(8.0F);
    pc0 = fighter(1)->fighter.percent;
    s32 melts = 0, had = 0;
    for (s32 t = 0; t < 80; t++) {
        memset(s_pad, 0, sizeof s_pad);
        if (t < 2) s_pad[0].cy = -127;
        step();
        s32 n = count_articles(0x241);
        if (n > had) melts += n - had;   // (one each side, one after the other)
        had = n;
    }
    idle(30);
    printf("  down smash: lavas %d, Mario %.1f%% -> %.1f%%\n", melts, pc0, fighter(1)->fighter.percent);
    CHECK(melts == 2 && fighter(1)->fighter.percent > pc0, "down smash: two lavas, the first burns Mario");
    // grab: the fishing rod's catch at range, reeled in, then the throw
    face_mario(11.0F);
    s32 pulled = 0, waited = 0;
    f32 gap0 = 0.0F, gap1 = 0.0F;
    for (s32 t = 0; t < 120; t++) {
        memset(s_pad, 0, sizeof s_pad);
        if (t < 2) s_pad[0].buttons = SM_PAD_Z;
        step();
        if (status(0) == UST_CATCH_PULL) {
            if (!pulled) gap0 = fighter(1)->posture.pos.x - fighter(0)->posture.pos.x;
            pulled++;
            f32 g = fighter(1)->posture.pos.x - fighter(0)->posture.pos.x;
            if (pulled == 1 || g * g < gap1 * gap1) gap1 = g;   // (the closest the line brought him)
        }
        if (status(0) == UST_CATCH_WAIT) waited++;
        if (s_verbose && t % 6 == 0)
            printf("    grab t%d steve %x %.1f lr %d mario %x %.1f gap %.1f line %.1f tj %.1f\n", t, status(0), fighter(0)->posture.pos.x,
                   fighter(0)->posture.facing, status(1), fighter(1)->posture.pos.x, fighter(1)->posture.pos.x - fighter(0)->posture.pos.x,
                   ux(0)->pk_line, ux(0)->throw_joint.x);
    }
    printf("  grab: reeled in over %d frames (gap %.1f -> at least %.1f), held %d frames\n", pulled, gap0, gap1, waited);
    CHECK(pulled >= 1 && waited > 0 && gap1 < gap0, "grab: the rod catches at range and reels in");
    for (s32 t = 0; t < 6; t++) {   // the forward throw
        memset(s_pad, 0, sizeof s_pad);
        s_pad[0].sx = (s8)(fighter(0)->posture.facing * 127);
        step();
    }
    idle(200);
    // mining walking backwards: the special held, the stick back; the facing kept, special_n1 over walk_*_b
    face_mario(60.0F);
    s32 facing = fighter(0)->posture.facing, back = 0;
    f32 x0 = fighter(0)->posture.pos.x;
    s32 n1 = ult_motion_index(uc, ult_h40("special_n1"));
    for (s32 t = 0; t < 70; t++) {
        memset(s_pad, 0, sizeof s_pad);
        s_pad[0].buttons = SM_PAD_B;
        if (t >= 10) s_pad[0].sx = (s8)(-facing * 60);
        step();
        if ((status(0) == UST_WALK && ux(0)->pk_back && ux(0)->pk_ov == 1 && ux(0)->part_motion == n1) || status(0) == 0x1F0) back++;   // (0x1F0, SPECIAL_N1_WALK_BACK: mining is the interpreted statuses in play since 48a)
        if (s_verbose && t % 8 == 0)
            printf("    mine t%d st %x ov %d back %d part %d/%.1f x %.1f lr %d\n", t, status(0), ux(0)->pk_ov, ux(0)->pk_back, ux(0)->part_motion,
                   ux(0)->part_frame, fighter(0)->posture.pos.x, fighter(0)->posture.facing);
    }
    printf("  mining backwards: %d frames, moved %.1f, facing %d -> %d\n", back, fighter(0)->posture.pos.x - x0, facing, fighter(0)->posture.facing);
    CHECK(back > 30 && fighter(0)->posture.facing == facing && (fighter(0)->posture.pos.x - x0) * (f32)facing < -5.0F,
          "mining: walking backwards, still facing, still swinging");
    idle(40);
    CHECK(ux(0)->pk_ov == 0 && ux(0)->part_motion < 0, "mining: let go, the swing follows through and ends");
    // the glide's pitch on the model: PostureModule rot x follows the glide's angle
    walk_to(0.0F, 5.0F);
    bool pitched = false;
    for (s32 t = 0; t < 80; t++) {
        memset(s_pad, 0, sizeof s_pad);
        if (t < 4) s_pad[0].buttons = SM_PAD_X;
        if (t >= 14 && t < 17) s_pad[0].sy = 127, s_pad[0].buttons = SM_PAD_B;
        step();
        if (s_verbose && status(0) == UST_PK_HI_GLIDING && t % 8 == 0) printf("    glide t%d rot %.2f sf0 %.2f\n", t, ux(0)->rot[0], ux(0)->sf[0]);
        if (status(0) == UST_PK_HI_GLIDING && ux(0)->rot[0] != 0.0F) pitched = true;   // (the interpreted glide pitches the model through PostureModule::set_rot; sf[0] is the hand port's angle)
    }
    idle(200);
    CHECK(pitched && ux(0)->rot[0] == 0.0F, "elytra: the model pitched with the glide, level after");
    match_assets_free(a);
    free(a);
}

// Another game's fighter and Steve's things: Melee Fox stands on the TNT; the minecart hits him.
static void mixed(Ftr steve, Ftr fox)
{
    Ftr f[2] = { steve, fox };
    MatchAssets *a = build(SM_GAME_BRAWL, 2, f, 2);
    if (!a) return;
    if (!start(a, f, 2)) {
        match_assets_free(a);
        free(a);
        return;
    }
    settle();
    World *w = &s_sim.world;
    // the TNT ahead of Steve; Fox jumps onto it
    for (s32 t = 0; t < 60; t++) {
        memset(s_pad, 0, sizeof s_pad);
        s_pad[0].sy = t < 3 ? -127 : 0;
        s_pad[0].buttons = t < 3 ? SM_PAD_B : 0;
        step();
    }
    s32 ts = -1;
    for (s32 i = 0; i < SM_MAX_PIECES; i++)
        if (piece_atc(w, i) && piece_atc(w, i)->kind == 0x1AF) ts = i;
    bool on = false;
    if (ts >= 0) {
        Vec2 tp = piece_pos(w, ts, fighter(1)->game);
        // Fox walks to about 18 away, then jumps holding toward it (a few tries, inside its life)
        s32 phase = 0, pt = 0;
        for (s32 t = 0; t < 360 && !on; t++) {
            memset(s_pad, 0, sizeof s_pad);
            Entity *fx = fighter(1);
            f32 dx = tp.x - fx->posture.pos.x;
            f32 adx = dx < 0 ? -dx : dx;
            if (phase == 0) {
                if (adx > 22.0F) s_pad[1].sx = dx > 0 ? 50 : -50;
                else if (adx < 14.0F) s_pad[1].sx = dx > 0 ? -50 : 50;
                else if (fx->situation == SM_GROUND) phase = 1, pt = t;
            } else {
                s_pad[1].buttons = t - pt < 8 ? SM_PAD_X : 0;
                s_pad[1].sx = adx > 1.0F ? (dx > 0 ? 70 : -70) : 0;
                if (t - pt > 70) phase = 0;
            }
            step();
            fx = fighter(1);
            if (fx->situation == SM_GROUND) {
                GameId was = sim_view_ent(w, fx);
                on = piece_of_line(w, fx->coll.floor_line) == ts;
                sim_view_as(w, was);
            }
        }
    }
    if (s_verbose)
        printf("    TNT slot %d at %.1f,%.1f (fox units); fox %.1f,%.1f sit %d; steve status %x\n", ts, ts >= 0 ? piece_pos(w, ts, fighter(1)->game).x : 0.0F,
               ts >= 0 ? piece_pos(w, ts, fighter(1)->game).y : 0.0F, fighter(1)->posture.pos.x, fighter(1)->posture.pos.y, fighter(1)->situation,
               status(0));
    printf("  mixed: melee:fox on Steve's TNT %s\n", on ? "ok" : "FAIL");
    CHECK(ts >= 0 && on, "mixed: Fox stands on the TNT");
    idle(500);   // (the TNT's life ends: it blows; the game's boxes may send Steve off the small stage, so wait for his return)
    idle(500);
    // the cart at Fox
    if (s_verbose) printf("    after the blast: steve %.1f,%.1f st %x; fox %.1f,%.1f sit %d\n", fighter(0)->posture.pos.x, fighter(0)->posture.pos.y, status(0), fighter(1)->posture.pos.x, fighter(1)->posture.pos.y, fighter(1)->situation);
    f32 pc0 = fighter(1)->fighter.percent;
    s8 dir = fighter(1)->posture.pos.x > fighter(0)->posture.pos.x ? 127 : -128;
    for (s32 t = 0; t < 160; t++) {
        memset(s_pad, 0, sizeof s_pad);
        if (t < 3) s_pad[0].sx = dir, s_pad[0].buttons = SM_PAD_B;
        step();
    }
    printf("  mixed: the minecart at melee:fox: %.1f%% -> %.1f%%\n", pc0, fighter(1)->fighter.percent);
    CHECK(fighter(1)->fighter.percent > pc0, "mixed: the cart hits Fox");
    match_assets_free(a);
    free(a);
}

int main(int argc, char **argv)
{
    GameDataPaths gp;
    memset(&gp, 0, sizeof gp);
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(&gp, argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--verbose")) s_verbose = 1;
    }
    u32 have = gamedata_open(&gp, (1u << MGAME_ULTIMATE) | (1u << MGAME_MELEE) | (1u << MGAME_BRAWL));
    if (!(have & (1u << MGAME_ULTIMATE))) {
        printf("SKIP (Ultimate's data is needed)\n");
        return 0;
    }
    s32 pk = -1, mario = -1;
    for (s32 k = 0; k < ULT_NKINDS; k++) {
        if (!strcmp(kUltKindNames[k], "pickel")) pk = k;
        if (!strcmp(kUltKindNames[k], "mario")) mario = k;
    }
    ultimate_fd((Ftr){ SM_GAME_ULTIMATE, pk }, (Ftr){ SM_GAME_ULTIMATE, mario });
    steve_normals((Ftr){ SM_GAME_ULTIMATE, pk }, (Ftr){ SM_GAME_ULTIMATE, mario });
    if ((have & (1u << MGAME_MELEE)) && (have & (1u << MGAME_BRAWL))) mixed((Ftr){ SM_GAME_ULTIMATE, pk }, (Ftr){ SM_GAME_MELEE, melee_kind_from_name("fox") });
    printf(s_fail ? "FAIL (%d)\n" : "PASS\n", s_fail);
    return s_fail ? 1 : 0;
}
