// frontend_pieces — runtime collision pieces (engine/core/sm_piece.h, research/crossgame.md §15) under every
// game's fighters, on every game's stage, headless.
//
//   frontend_pieces [GAMEDATA_USAGE] [--verbose]
//
// For each stage (SSB64's Dream Land, Melee's and Brawl's and Smash 4's and Ultimate's Final Destination) and
// each game's fighter alone on it (SSB64 Mario, Melee Fox, Brawl Mario, Smash 4 Mario, Ultimate Mario), a
// scripted piece (no game's own: kind 0, which no game's PieceRules touch), sizes in modern units through each
// game's scale:
//   land     the fighter jumps; a solid box 16 wide, 6 high appears under it; it lands on the box's top;
//   ride     the box drifts right 0.25 a frame for 40 frames, then up 0.1 a frame for 30: the fighter, standing
//            still, moves with it (within 1.5 and 0.5);
//   walk off it dashes right off the box's end and lands on the stage's floor;
//   wall     walking back left, the box's right wall stops it (it never gets past the box's middle) and its
//            collision says it met a wall;
//   pass     the box goes; a drop-through one appears under its next jump; holding the stick down drops it
//            through (Ultimate has no drop-through status yet: crossgame.md §12.7, so it stays: reported);
//   solid    a solid one under its next jump: holding down it stays on it;
//   vanish   the box goes under it: it falls to the floor.
// Then mixed matches (Melee Fox and Ultimate Mario on Brawl's Smashville and on SSB64's Dream Land): both jump,
// one wide box appears under both, both stand on it; and a restore-and-resim around a spawn, a drift, and a
// destroy is byte-identical at every tick (with a negative control: a different spawn tick diverges).
// Then Steve (Ultimate, engine/games/ultimate/ult_ft_pickel.c) with Ultimate Mario on Final Destination and with Melee
// Fox on Smashville and Dream Land: 280 frames of mining give the stage-common table's first 20 entries; an aerial
// neutral special makes a block under him (2 dirt) and he lands on it; the other fighter's jabs break it; nine blocks
// leave eight (generate_max); a restore-and-resim across his blocks is byte-identical.
// SKIPs (passes) without the games' data; a missing game's rows are skipped.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "brawl_fighters.h"
#include "gamedata.h"
#include "melee_game.h"
#undef ATTR
#include "sm4sh_fighters.h"
#include "sm_sim.h"
#include "ssb64_game.h"
#include "ssb64_stage.h"
#undef ATTR
#include "ult_fighters.h"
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

static u32 mgame_of(s32 game)
{
    switch (game) {
    case SM_GAME_SSB64: return MGAME_SSB64;
    case SM_GAME_MELEE: return MGAME_MELEE;
    case SM_GAME_BRAWL: return MGAME_BRAWL;
    case SM_GAME_SM4SH: return MGAME_SM4SH;
    default: return MGAME_ULTIMATE;
    }
}
static const char *gname(s32 g)
{
    static const char *const n[] = { "-", "ssb64", "melee", "brawl", "sm4sh", "ultimate" };
    return g >= 0 && g <= 5 ? n[g] : "?";
}

typedef struct Stg { s32 game, idx; const char *name; } Stg;
typedef struct Ftr { s32 game, kind; const char *name; } Ftr;

static MatchAssets *build(Stg st, const Ftr *f, s32 n)
{
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = st.game;
    k.stage = st.idx;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    for (s32 i = 0; i < n; i++) k.games[k.nchars] = f[i].game, k.kinds[k.nchars++] = f[i].kind;
    char err[256];
    u64 hash;
    double ms;
    MatchAssets *a = asset_cache_build_detached(&k, &hash, &ms, err, sizeof err);
    if (!a) printf("  (assets: %s)\n", err);
    return a;
}

static Sim s_sim;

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

// modern units -> game g's
static f32 mu(s32 g) { return 1.0F / sm_game_scale(world_assets(&s_sim.world), (GameId)g, 0); }

static SmPad s_pad[4];
static void step(void) { sim_step_pads(&s_sim, s_pad, 4); }
static void idle(s32 n)
{
    memset(s_pad, 0, sizeof s_pad);
    for (s32 i = 0; i < n; i++) step();
}

// The piece whose top the fighter stands on, or -1.
static s32 on_piece(const Entity *e)
{
    if (e->situation != SM_GROUND) return -1;
    GameId was = sim_view_as(&s_sim.world, e->game);
    s32 p = piece_of_line(&s_sim.world, e->coll.floor_line);
    sim_view_as(&s_sim.world, was);
    return p;
}

// Jump (port p), then spawn a box under the fighter once it is `up` above where it took off; true when it lands
// on it within 120 frames.
static s32 jump_onto(s32 p, u8 flags, f32 w_m, f32 h_m, f32 x_m_off, bool *landed)
{
    Entity *e = fighter(p);
    f32 k = mu(e->game);
    f32 y0 = e->posture.pos.y;
    memset(s_pad, 0, sizeof s_pad);
    s32 slot = -1;
    *landed = false;
    for (s32 t = 0; t < 160; t++) {
        s_pad[p].buttons = t < 3 ? SM_PAD_X : 0;   // a full hop
        step();
        e = fighter(p);
        if (slot < 0 && e->posture.pos.y > y0 + (h_m + 2.0F) * k) {
            PieceDesc d = { { e->posture.pos.x + x_m_off * k, y0 }, { w_m * k, h_m * k }, flags, SM_MAT_NORMAL, 0, -1.0F, { 0 } };
            slot = piece_spawn(&s_sim.world, entity_index(&s_sim.world, e), e->game, &d);
        }
        if (slot >= 0 && on_piece(e) == slot) {
            *landed = true;
            break;
        }
    }
    idle(40);   // past the landing (a stick held down through it would only crouch)
    return slot;
}

static void row(Stg st, Ftr f)
{
    Ftr fs[1] = { f };
    MatchAssets *a = build(st, fs, 1);
    if (!a) return;
    if (!start(a, fs, 1)) {
        printf("  %s on %s:%s: no start\n", f.name, gname(st.game), st.name);
        match_assets_free(a);
        free(a);
        return;
    }
    // until it stands (an entrance may take a while)
    for (s32 t = 0; t < 900; t++) {
        idle(1);
        if (t > 240 && fighter(0) && fighter(0)->situation == SM_GROUND) break;
    }
    idle(30);
    World *w = &s_sim.world;
    Entity *e = fighter(0);
    f32 k = mu(f.game);
    char res[8][16];
    for (int i = 0; i < 8; i++) strcpy(res[i], "-");
    CHECK(e && e->situation == SM_GROUND, "%s on %s: not standing after 240 ticks", f.name, st.name);
    if (!e) return;
    f32 floor_y = e->posture.pos.y;
    // land
    bool landed;
    s32 slot = jump_onto(0, SM_PIECE_SOLID, 16.0F, 6.0F, 0.0F, &landed);
    e = fighter(0);
    f32 top = floor_y + 6.0F * k;
    bool ok = landed && on_piece(e) == slot && sm_absf(e->posture.pos.y - top) < 0.5F * k;
    strcpy(res[0], ok ? "ok" : "FAIL");
    CHECK(ok, "%s on %s: land (slot %d, y %.2f, top %.2f, on %d)", f.name, st.name, slot, e->posture.pos.y, top, on_piece(e));
    // ride
    if (ok) {
        f32 x0 = e->posture.pos.x, ya = e->posture.pos.y;
        piece_set_drift(w, slot, f.game, (Vec2){ 0.25F * k, 0.0F });
        idle(40);
        piece_set_drift(w, slot, f.game, (Vec2){ 0.0F, 0.1F * k });
        idle(30);
        piece_set_drift(w, slot, f.game, (Vec2){ 0.0F, 0.0F });
        idle(5);
        e = fighter(0);
        f32 dx = (e->posture.pos.x - x0) / k, dy = (e->posture.pos.y - ya) / k;
        bool rok = sm_absf(dx - 10.0F) < 1.5F && sm_absf(dy - 3.0F) < 0.5F && on_piece(e) == slot;
        strcpy(res[1], rok ? "ok" : "FAIL");
        CHECK(rok, "%s on %s: ride (moved %.2f, %.2f of 10, 3; on %d)", f.name, st.name, dx, dy, on_piece(e));
    }
    // walk (dash) off the right end, onto the floor
    {
        Vec2 pp = piece_pos(w, slot, f.game), ps = piece_size(w, slot, f.game);
        bool left = false, back = false;
        memset(s_pad, 0, sizeof s_pad);
        for (s32 t = 0; t < 240 && !back; t++) {
            s_pad[0].sx = 127;
            step();
            e = fighter(0);
            if (on_piece(e) != slot) left = true;
            if (left && e->situation == SM_GROUND && on_piece(e) < 0 && e->posture.pos.y < pp.y + 0.5F * k) back = true;
        }
        idle(30);
        strcpy(res[2], back ? "ok" : "FAIL");
        CHECK(back, "%s on %s: walk off (left %d, y %.2f, floor %.2f)", f.name, st.name, left, fighter(0)->posture.pos.y, floor_y);
        // the wall: walk back left
        bool met = false;
        f32 minx = 1e9F;
        memset(s_pad, 0, sizeof s_pad);
        for (s32 t = 0; t < 120; t++) {
            s_pad[0].sx = -50;
            step();
            e = fighter(0);
            if (e->coll.mask_curr & (SM_COLL_RWALL | SM_COLL_LWALL)) met = true;
            if (e->posture.pos.x < minx) minx = e->posture.pos.x;
        }
        idle(10);
        bool wok = met && minx > pp.x + 0.25F * ps.x;
        strcpy(res[3], wok ? "ok" : "FAIL");
        CHECK(wok, "%s on %s: wall (met %d, min x %.2f, box %.2f..%.2f)", f.name, st.name, met, minx, pp.x - 0.5F * ps.x, pp.x + 0.5F * ps.x);
        // walk away from it before the next jumps
        memset(s_pad, 0, sizeof s_pad);
        for (s32 t = 0; t < 20; t++) s_pad[0].sx = 50, step();
        idle(20);
    }
    piece_destroy(w, slot);
    // pass: a drop-through box; holding down drops through it
    {
        s32 s2 = jump_onto(0, SM_PIECEF_PASS, 16.0F, 6.0F, 0.0F, &landed);
        bool dropped = false;
        if (landed) {
            memset(s_pad, 0, sizeof s_pad);
            for (s32 t = 0; t < 40; t++) {
                s_pad[0].sy = -127;
                step();
                if (s_verbose && t < 12) printf("    t%d state %d sit %d floor %d flags %x y %.2f\n", t, fighter(0)->sm.id, fighter(0)->situation, fighter(0)->coll.floor_line, fighter(0)->coll.floor_flags, fighter(0)->posture.pos.y);
                if (on_piece(fighter(0)) != s2) dropped = true;
            }
            idle(60);
        }
        bool exp_drop = true;
        strcpy(res[4], landed && dropped == exp_drop ? "ok" : "FAIL");
        CHECK(landed && dropped == exp_drop, "%s on %s: pass (landed %d, dropped %d)", f.name, st.name, landed, dropped);
        piece_destroy(w, s2);
        idle(30);
    }
    // solid: holding down stays
    {
        s32 s3 = jump_onto(0, SM_PIECE_SOLID, 16.0F, 6.0F, 0.0F, &landed);
        bool stayed = landed;
        memset(s_pad, 0, sizeof s_pad);
        for (s32 t = 0; t < 40 && landed; t++) {
            s_pad[0].sy = -127;
            step();
            if (on_piece(fighter(0)) != s3) stayed = false;
        }
        idle(10);
        strcpy(res[5], stayed ? "ok" : "FAIL");
        CHECK(stayed, "%s on %s: solid stays (landed %d)", f.name, st.name, landed);
        // vanish: the box goes, it falls to the floor
        piece_destroy(w, s3);
        idle(90);
        e = fighter(0);
        bool fell = e->situation == SM_GROUND && sm_absf(e->posture.pos.y - floor_y) < 0.5F * k;
        strcpy(res[6], fell ? "ok" : "FAIL");
        CHECK(fell, "%s on %s: vanish (y %.2f, floor %.2f, situation %d)", f.name, st.name, e->posture.pos.y, floor_y, e->situation);
    }
    printf("  %-14s on %-6s %-14s land %-4s ride %-4s walk-off %-4s wall %-4s pass %-6s solid %-4s vanish %-4s\n", f.name, gname(st.game),
           st.name, res[0], res[1], res[2], res[3], res[4], res[5], res[6]);
    match_assets_free(a);
    free(a);
}

// Both fighters jump, one wide box under both; then a restore-and-resim around spawns, a drift and a destroy.
static void mixed(Stg st, const Ftr *f)
{
    MatchAssets *a = build(st, f, 2);
    if (!a) return;
    if (!start(a, f, 2)) {
        match_assets_free(a);
        free(a);
        return;
    }
    idle(240);
    World *w = &s_sim.world;
    Entity *e0 = fighter(0), *e1 = fighter(1);
    // walk them to either side of the stage's middle, 5 apart (Dream Land's side platforms are above where they start)
    memset(s_pad, 0, sizeof s_pad);
    for (s32 t = 0; t < 400; t++) {
        bool done = true;
        for (s32 p = 0; p < 2; p++) {
            Entity *e = fighter(p);
            f32 x = e->posture.pos.x / mu(e->game), want = p == 0 ? -2.5F : 2.5F;
            s32 sp = sm_absf(x - want) > 8.0F ? 127 : 40;   // a dash off a platform (a walk only teeters at its end)
            s_pad[p].sx = (s8)(x < want - 1.0F ? sp : x > want + 1.0F ? -sp : 0);
            done &= s_pad[p].sx == 0;
        }
        if (done) break;
        step();
        if (s_verbose && t % 20 == 0) printf("    walk t%d p1 state %d sit %d x %.2f y %.2f sx %d\n", t, fighter(1)->sm.id, fighter(1)->situation, fighter(1)->posture.pos.x, fighter(1)->posture.pos.y, s_pad[1].sx);
    }
    idle(30);
    e0 = fighter(0), e1 = fighter(1);
    f32 y0 = e0->posture.pos.y, k0 = mu(e0->game);
    f32 xm = 0.5F * (e0->posture.pos.x + e1->posture.pos.x * k0 / mu(e1->game));
    s32 slot = -1;
    bool both = false;
    memset(s_pad, 0, sizeof s_pad);
    for (s32 t = 0; t < 160 && !both; t++) {
        s_pad[0].buttons = s_pad[1].buttons = t < 3 ? SM_PAD_X : 0;
        step();
        e0 = fighter(0), e1 = fighter(1);
        f32 h1 = (e1->posture.pos.y / mu(e1->game)) - (y0 / k0);
        if (slot < 0 && e0->posture.pos.y > y0 + 8.0F * k0 && h1 > 8.0F) {
            PieceDesc d = { { xm, y0 }, { 40.0F * k0, 6.0F * k0 }, SM_PIECE_SOLID, SM_MAT_NORMAL, 0, -1.0F, { 0 } };
            slot = piece_spawn(w, 0, e0->game, &d);
        }
        both = slot >= 0 && on_piece(e0) == slot && on_piece(e1) == slot;
    }
    if (!both) printf("    (p0 %.2f,%.2f sit %d on %d; p1 %.2f,%.2f sit %d on %d; box at %.2f slot %d)\n", e0->posture.pos.x, e0->posture.pos.y, e0->situation, on_piece(e0),
                      e1->posture.pos.x, e1->posture.pos.y, e1->situation, on_piece(e1), xm, slot);
    printf("  mixed %s:%s %s + %s: both on one box %s\n", gname(st.game), st.name, f[0].name, f[1].name, both ? "ok" : "FAIL");
    CHECK(both, "mixed on %s: both on the box (on %d, %d)", st.name, on_piece(e0), on_piece(e1));
    // restore and resim: from a snapshot, ticks of jabs, a drift, a second box, a destroy
    size_t n = sim_state_size(&s_sim);
    u8 *snap = malloc(n), *a1 = malloc(n * 120), *b = malloc(n);
    sim_save(&s_sim, snap);
    for (int pass = 0; pass < 3; pass++) {
        sim_load(&s_sim, snap);
        s32 spawn_at = pass == 2 ? 31 : 30;   // the negative control spawns a frame later
        s32 s2 = -1;
        bool same = true;
        for (s32 t = 0; t < 120; t++) {
            memset(s_pad, 0, sizeof s_pad);
            s_pad[0].buttons = (t % 20) < 2 ? SM_PAD_A : 0;
            s_pad[1].sx = t < 60 ? 40 : -40;
            if (t == 10) piece_set_drift(w, slot, e0->game, (Vec2){ 0.2F * k0, 0.0F });
            if (t == spawn_at) {
                PieceDesc d = { { xm + 30.0F * k0, y0 + 20.0F * k0 }, { 10.0F * k0, 10.0F * k0 }, SM_PIECE_SOLID, SM_MAT_NORMAL, 0, -1.0F, { 0 } };
                s2 = piece_spawn(w, 1, e0->game, &d);
            }
            if (t == 70) piece_set_drift(w, slot, e0->game, (Vec2){ 0.0F, 0.0F });
            if (t == 90) piece_destroy(w, s2);
            if (t == 100) piece_destroy(w, slot);
            step();
            if (pass == 0) sim_save(&s_sim, a1 + n * (size_t)t);
            else {
                sim_save(&s_sim, b);
                if (memcmp(b, a1 + n * (size_t)t, n) != 0) same = false;
            }
        }
        if (pass == 1) {
            printf("  mixed %s:%s: restore-and-resim across spawns and destroys %s\n", gname(st.game), st.name, same ? "identical" : "DIFFERS");
            CHECK(same, "mixed on %s: the resim differs", st.name);
        } else if (pass == 2) {
            CHECK(!same, "mixed on %s: the negative control (a later spawn) didn't diverge", st.name);
        }
    }
    free(snap);
    free(a1);
    free(b);
    match_assets_free(a);
    free(a);
}

static void mats(const Entity *e, s32 m[7])
{
    for (s32 k = 0; k < 7; k++) m[k] = ult_pickel_material(&s_sim.world, e, k);
}

static s32 count_blocks(void)
{
    s32 n = 0;
    for (s32 i = 0; i < SM_MAX_PIECES; i++) n += piece_atc(&s_sim.world, i) && piece_atc(&s_sim.world, i)->kind == 0x1AE;
    return n;
}

static s32 last_block(void)
{
    s32 slot = -1;
    u32 best = 0;
    for (s32 i = 0; i < SM_MAX_PIECES; i++) {
        const Piece *p = piece_atc(&s_sim.world, i);
        if (p && p->kind == 0x1AE && (slot < 0 || p->serial > best)) slot = i, best = p->serial;
    }
    return slot;
}

// Steve (Ultimate) and another game's fighter: he mines, makes a block in the air and lands on it; the other
// breaks it; nine blocks leave eight; a restore-and-resim across his blocks.
static void steve(Stg st, Ftr other, s32 pk)
{
    Ftr f[2] = { { SM_GAME_ULTIMATE, pk, "ultimate:pickel" }, other };
    MatchAssets *a = build(st, f, 2);
    if (!a) return;
    if (!start(a, f, 2)) {
        printf("  steve on %s: no start\n", st.name);
        match_assets_free(a);
        free(a);
        return;
    }
    for (s32 t = 0; t < 900; t++) {
        idle(1);
        if (t > 240 && fighter(0)->situation == SM_GROUND && fighter(1)->situation == SM_GROUND) break;
    }
    idle(30);
    World *w = &s_sim.world;
    s32 m0[7], m1[7];
    mats(fighter(0), m0);
    // mining: hold the special on the ground for 282 frames (14-frame digs with the wooden pickaxe, counted from the
    // status's first exec: 20 of the stage-common table)
    memset(s_pad, 0, sizeof s_pad);
    for (s32 t = 0; t < 282; t++) {
        s_pad[0].buttons = SM_PAD_B;
        step();
    }
    idle(30);
    mats(fighter(0), m1);
    printf("  steve on %-6s %-14s materials (dirt wood stone iron gold redstone diamond) %d %d %d %d %d %d %d, after 282 frames' "
           "mining %d %d %d %d %d %d %d\n",
           gname(st.game), st.name, m0[0], m0[1], m0[2], m0[3], m0[4], m0[5], m0[6], m1[0], m1[1], m1[2], m1[3], m1[4], m1[5], m1[6]);
    // the common table's first 20 entries: 0 1 2 3 5 1 3 0 2 3 1 2 5 1 2 3 0 4 0 5: dirt 4, wood 4, stone 4, iron 4,
    // redstone 3 x 3 (capped at 15), gold 4 x 1
    s32 red = m0[5] + 9 > 15 ? 15 : m0[5] + 9;
    CHECK(m1[0] - m0[0] == 4 && m1[1] - m0[1] == 4 && m1[2] - m0[2] == 4 && m1[3] - m0[3] == 4 && m1[4] - m0[4] == 4 && m1[5] == red,
          "steve on %s: mining's yield", st.name);
    // a block: jump, the special near the top of the jump; he lands on it
    Entity *e = fighter(0);
    f32 y0 = e->posture.pos.y;
    s32 blocks0 = count_blocks();
    bool on = false, made = false;
    memset(s_pad, 0, sizeof s_pad);
    for (s32 t = 0; t < 150 && !on; t++) {
        s_pad[0].buttons = t < 12 ? SM_PAD_X : (t >= 26 && t < 29) ? SM_PAD_B : 0;
        step();
        e = fighter(0);
        if (!made && count_blocks() > blocks0 && s_verbose) {
            s32 lb = last_block();
            Vec2 q = piece_pos(w, lb, e->game);
            printf("    t%d block at %.2f,%.2f; steve %.2f,%.2f (floor %.2f) status %x\n", t, q.x, q.y, e->posture.pos.x, e->posture.pos.y, y0, ult_cext(e)->status);
        }
        made |= count_blocks() > blocks0;
        s32 p = on_piece(e);
        on = p >= 0 && piece_atc(w, p)->kind == 0x1AE;
    }
    mats(fighter(0), m0);
    printf("  steve on %-6s %-14s block made %s, he lands on it %s (%.2f above the floor), dirt %d -> %d\n", gname(st.game), st.name,
           made ? "ok" : "FAIL", on ? "ok" : "FAIL", fighter(0)->posture.pos.y - y0, m1[0], m0[0]);
    CHECK(made && on && m0[0] == m1[0] - 2, "steve on %s: a block under him (made %d, on %d)", st.name, made, on);
    idle(20);
    s32 slot = last_block();
    f32 hp0 = slot >= 0 ? piece_atc(w, slot)->hp : 0.0F;
    // Steve runs off it; the other walks under it and jumps at it with aerials, or jabs it from the side, until it breaks
    Entity *o = fighter(1);
    Vec2 bp = slot >= 0 ? piece_pos(w, slot, o->game) : (Vec2){ 0, 0 };
    Vec2 bs = slot >= 0 ? piece_size(w, slot, o->game) : (Vec2){ 0, 0 };
    s32 hits = 0;
    bool broke = slot < 0;
    for (s32 t = 0; t < 1200 && !broke; t++) {
        o = fighter(1);
        e = fighter(0);
        memset(s_pad, 0, sizeof s_pad);
        if (t < 14) s_pad[0].sx = e->posture.pos.x > o->posture.pos.x ? 127 : -127;   // Steve leaves it (away from the other: either side, the stage game's start points)
        f32 dx = bp.x - o->posture.pos.x;
        f32 reach = 0.5F * bs.x + 4.0F * (o->game == SM_GAME_SSB64 ? 30.0F : 1.0F);
        if (sm_absf(dx) > reach) s_pad[1].sx = (s8)(sm_absf(dx) > 3.0F * reach ? (dx > 0 ? 127 : -127) : (dx > 0 ? 60 : -60));
        else if ((f32)o->posture.facing * dx < 0) s_pad[1].sx = dx > 0 ? 30 : -30;
        else s_pad[1].buttons = (t % 20) < 2 ? SM_PAD_A : 0;   // jabs
        // (the block decays by itself, gone ~67 records after it appears: sp_pickel_steve_block_mined; the decay is given back each frame so the other fighter's hits are what breaks it)
        if (piece_at(w, slot) && t > 0) piece_at(w, slot)->hp = piece_at(w, slot)->hp + 0.12F > hp0 ? hp0 : piece_at(w, slot)->hp + 0.12F;
        f32 before = piece_atc(w, slot) ? piece_atc(w, slot)->hp : 0.0F;
        bool had = piece_atc(w, slot) != NULL;
        step();
        if (s_verbose && piece_atc(w, slot) && t % 10 == 0) printf("    t%d hp %.2f other %.2f,%.2f block %.2f,%.2f\n", t, piece_atc(w, slot)->hp, fighter(1)->posture.pos.x, fighter(1)->posture.pos.y, bp.x, bp.y);
        if (!piece_atc(w, slot)) {
            broke = true;
            if (had && before > 0.5F) hits++;   // the breaking hit (not the decay's last drop)
        } else if (piece_atc(w, slot)->hp < before - 0.5F) {
            hits++;
        }
    }
    printf("  steve on %-6s %-14s %s breaks his block: %s (HP %.2f, %d hits)\n", gname(st.game), st.name, other.name, broke ? "ok" : "FAIL", hp0,
           hits);
    CHECK(broke && hits > 0, "steve on %s: %s breaks the block (%d hits)", st.name, other.name, hits);
    idle(60);
    // nine blocks, landing between: the ninth takes the oldest (generate_max 8). With his dirt and wood spent he builds
    // stone and iron (16 and 20 HP), which outlast nine blocks' time
    ult_ext(fighter(0))->pk_material[0] = ult_ext(fighter(0))->pk_material[1] = 0;
    // (the nine stack in one tower, which the stage's block box stops at its top (6 or 7 high: claim ult.pickel.block-limit): the box is off
    //  for this count, generate_max being the rule under test)
    setenv("SM_ULT_NOBLOCKGRID", "1", 1);
    s32 most = 0;
    for (s32 b = 0; b < 9; b++) {
        memset(s_pad, 0, sizeof s_pad);
        for (s32 t = 0; t < 80; t++) {   // (a block's forbid_generate frames, 60, pass between presses)
            s_pad[0].sx = 0;
            s_pad[0].buttons = t < 12 ? SM_PAD_X : (t >= 26 && t < 29) ? SM_PAD_B : 0;
            for (s32 q = 0; q < SM_MAX_PIECES; q++)   // (the blocks' own decay is off for this count: generate_max is the rule under test)
                if (piece_at(&s_sim.world, q) && piece_at(&s_sim.world, q)->kind == 0x1AE) piece_at(&s_sim.world, q)->hp = 100.0F;
            step();
            if (count_blocks() > most) most = count_blocks();
        }
        if (s_verbose) {
            Entity *sv = fighter(0);
            printf("    cycle %d: blocks %d, stone %d iron %d, steve %.2f,%.2f sit %d status %x forbid %d\n", b, count_blocks(),
                   ult_cext(sv)->pk_material[2], ult_cext(sv)->pk_material[3], sv->posture.pos.x, sv->posture.pos.y, sv->situation,
                   ult_cext(sv)->status, ult_cext(sv)->pk_forbid);
        }
    }
    printf("  steve on %-6s %-14s nine blocks: at most %d at once\n", gname(st.game), st.name, most);
    unsetenv("SM_ULT_NOBLOCKGRID");
    CHECK(most == 8, "steve on %s: generate_max (at most %d at once)", st.name, most);
    // restore and resim: his blocks made, stood on, hit, aged
    size_t n = sim_state_size(&s_sim);
    u8 *snap = malloc(n), *a1 = malloc(n * 200), *b = malloc(n);
    sim_save(&s_sim, snap);
    bool same = true;
    for (int pass = 0; pass < 2; pass++) {
        sim_load(&s_sim, snap);
        for (s32 t = 0; t < 200; t++) {
            memset(s_pad, 0, sizeof s_pad);
            s_pad[0].buttons = (t % 60) < 12 ? SM_PAD_X : ((t % 60) >= 26 && (t % 60) < 29) ? SM_PAD_B : 0;
            s_pad[1].buttons = (t % 15) < 2 ? SM_PAD_A : 0;
            s_pad[1].sx = t < 100 ? -40 : 40;
            step();
            if (pass == 0) sim_save(&s_sim, a1 + n * (size_t)t);
            else {
                sim_save(&s_sim, b);
                if (memcmp(b, a1 + n * (size_t)t, n) != 0) same = false;
            }
        }
    }
    printf("  steve on %-6s %-14s restore-and-resim across his blocks %s\n", gname(st.game), st.name, same ? "identical" : "DIFFERS");
    CHECK(same, "steve on %s: the resim differs", st.name);
    free(snap);
    free(a1);
    free(b);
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
    u32 all = (1u << MGAME_SSB64) | (1u << MGAME_MELEE) | (1u << MGAME_BRAWL) | (1u << MGAME_SM4SH) | (1u << MGAME_ULTIMATE);
    u32 have = gamedata_open(&gp, all);
    if (!(have & (1u << MGAME_MELEE)) || !(have & (1u << MGAME_ULTIMATE))) {
        printf("SKIP (Melee's and Ultimate's data are needed)\n");
        return 0;
    }
    const Stg stages[] = {
        { SM_GAME_SSB64, SSB64_GR_PUPUPU, "pupupu" }, { SM_GAME_MELEE, 0, "last" }, { SM_GAME_BRAWL, 0, "FINAL" },
        { SM_GAME_SM4SH, 0, "End_f" }, { SM_GAME_ULTIMATE, 0, "fd" },
    };
    const Ftr fighters[] = {
        { SM_GAME_SSB64, 0, "ssb64:mario" }, { SM_GAME_MELEE, -1, "melee:fox" }, { SM_GAME_BRAWL, 0, "brawl:mario" },
        { SM_GAME_SM4SH, 1, "sm4sh:mario" }, { SM_GAME_ULTIMATE, 0, "ultimate:mario" },
    };
    Ftr fs[5];
    memcpy(fs, fighters, sizeof fs);
    fs[1].kind = melee_kind_from_name("fox");
    for (s32 k = 0; k < SM_ARRAY_COUNT(kSSB64Chars); k++)
        if (!strcmp(kSSB64Chars[k].name, "mario")) fs[0].kind = k;
    for (s32 k = 0; k < BRAWL_NFIGHTERS; k++)
        if (!strcmp(kBrawlFighters[k].name, "mario")) fs[2].kind = kBrawlFighters[k].kind;
    for (s32 k = 0; k < SM4SH_NKINDS_V117; k++)
        if (!strcmp(kSm4shKindNamesV117[k], "mario")) fs[3].kind = k;
    for (s32 k = 0; k < ULT_NKINDS; k++)
        if (!strcmp(kUltKindNames[k], "mario")) fs[4].kind = k;
    for (u32 si = 0; si < sizeof stages / sizeof stages[0]; si++) {
        if (!(have & (1u << mgame_of(stages[si].game)))) continue;
        for (u32 fi = 0; fi < 5; fi++) {
            if (!(have & (1u << mgame_of(fs[fi].game)))) continue;
            if (fs[fi].game == SM_GAME_SSB64 && stages[si].game == SM_GAME_ULTIMATE) {
                // (not the pieces': at its spawn on Ultimate's Final Destination an SSB64 fighter falls through the
                // floor and is KO'd, before this change too; crossgame.md §15.6)
                printf("  %-14s on %-6s %-14s skipped: it falls through the stage at its spawn (an older gap)\n", fs[fi].name,
                       gname(stages[si].game), stages[si].name);
                continue;
            }
            row(stages[si], fs[fi]);
        }
    }
    Ftr mx[2] = { fs[1], fs[4] };
    if (have & (1u << MGAME_BRAWL)) mixed((Stg){ SM_GAME_BRAWL, 2, "VILLAGE_00_en" }, mx);
    if (have & (1u << MGAME_SSB64)) mixed((Stg){ SM_GAME_SSB64, SSB64_GR_PUPUPU, "pupupu" }, mx);
    s32 pk = -1;
    for (s32 k = 0; k < ULT_NKINDS; k++)
        if (!strcmp(kUltKindNames[k], "pickel")) pk = k;
    if (pk >= 0) {
        steve((Stg){ SM_GAME_ULTIMATE, 0, "fd" }, fs[4], pk);
        if (have & (1u << MGAME_BRAWL)) steve((Stg){ SM_GAME_BRAWL, 2, "VILLAGE_00_en" }, fs[1], pk);
        if (have & (1u << MGAME_SSB64)) steve((Stg){ SM_GAME_SSB64, SSB64_GR_PUPUPU, "pupupu" }, fs[1], pk);
    }
    printf(s_fail ? "FAIL (%d)\n" : "PASS\n", s_fail);
    return s_fail ? 1 : 0;
}
