// core_xhit_sound — who plays a cross-game hit's sound (sm_xhit.h xg_sound_hit, research/crossgame.md §2.13), with stand-in games
// and no game data: each stand-in's XgRules.play_hit emits one event naming what it played, and the test reads the events.
//   1. attacker's game (the default): its own sound for its hitbox, on its own entity, as its own game's event;
//   2. its hitbox has no sound of its own (a throw's hit): its own of the shared kind, the kind its sound_kind names, else the
//      one the boundary derives from the element and damage (xg_sound_guess);
//   3. an attacker's game with no hit sounds at all: the victim's game, by the shared kind, on the victim;
//   4. the victim's game setting: the victim's own sound of the shared kind;
//   5. the stage's game setting: a third game's sound goes out as that game's event with no owner entity (Sim.emit_as);
//      the attacker's own when the stage is its game's;
//   6. a same-game hit plays nothing here (its game's own path does);
//   7. a clank's one sound: the stronger side's, a tie the tester's; the mute window of the games' own clank sounds;
//   8. the derived kinds and levels.
//
//   build/core_xhit_sound
#include <stdio.h>
#include <string.h>

#include "sm_sim.h"
#include "sm_xhit.h"

static int s_fail;
#define CHECK(c, ...) do { bool ok_ = (c); if (!ok_) s_fail++; printf("  %s  ", ok_ ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); } while (0)

// The events the stand-ins emitted (kind 0x777: args[0] the playing game's own mark, [1] native, [2] shared kind, [3] level)
static SimEvent s_ev[16];
static u32 s_nev;
static void sink(void *u, const SimEvent *ev)
{
    (void)u;
    if (s_nev < 16) s_ev[s_nev++] = *ev;
}

// A stand-in game's hit sound: a native one only for a real hitbox (slot >= 0), a shared one always unless `mute`
static bool play(World *w, Entity *emitter, const XHit *h, bool native, u32 ks, u32 mark)
{
    if (native && h->hitbox < 0) return false;
    u32 a[4] = { mark, native, native ? 0 : xsnd_kind(ks), native ? 0 : xsnd_level(ks) };
    sim_emit(w, emitter, 0x777, a, 4);
    return true;
}
static bool play_a(World *w, Entity *e, const Entity *atk, const XHit *h, bool native, u32 ks) { (void)atk; return play(w, e, h, native, ks, 0xA); }
static bool play_v(World *w, Entity *e, const Entity *atk, const XHit *h, bool native, u32 ks) { (void)atk; return play(w, e, h, native, ks, 0xB); }
static bool play_c(World *w, Entity *e, const Entity *atk, const XHit *h, bool native, u32 ks) { (void)atk; return play(w, e, h, native, ks, 0xC); }
// game A names its hitboxes' kinds: slot 2 a kick at level M, the others none (derived)
static u32 kind_a(const World *w, const Entity *atk, const XHit *h)
{
    (void)w, (void)atk;
    return h->hitbox == 2 ? xsnd(SM_SK_KICK, SM_SL_M) : 0;
}

static XgRules s_xa = { .sound_kind = kind_a, .play_hit = play_a };
static XgRules s_xv = { .play_hit = play_v };
static XgRules s_xc = { .play_hit = play_c };
static XgRules s_xnone = { 0 };
static GameModule s_ga, s_gv, s_gc;

static XHit hit(u8 game, s8 atk, s8 hitbox, u16 element, f32 damage)
{
    XHit h;
    memset(&h, 0, sizeof h);
    h.game = game, h.attacker = atk, h.hitbox = hitbox, h.element = element, h.damage = damage;
    return h;
}

int main(void)
{
    static Sim sim;
    static MatchAssets assets;
    World *w = &sim.world;
    sim.magic = SIM_MAGIC;
    sim.assets = &assets;
    sim.events.emit = sink;
    s_ga.xg = &s_xa, s_gv.xg = &s_xv, s_gc.xg = &s_xc;
    // Melee attacks (A), Brawl is hit (V), the stage is SSB64's (C)
    assets.games[SM_GAME_MELEE] = &s_ga, assets.games[SM_GAME_BRAWL] = &s_gv, assets.games[SM_GAME_SSB64] = &s_gc;
    assets.stage_game = SM_GAME_SSB64;
    w->nentities = 3;
    Entity *atk = &w->entities[0], *vic = &w->entities[1], *atk2 = &w->entities[2];
    atk->game = SM_GAME_MELEE, vic->game = SM_GAME_BRAWL, atk2->game = SM_GAME_BRAWL;
    atk->kind = vic->kind = atk2->kind = SM_KIND_FIGHTER;

    printf("1. the attacker's game (default)\n");
    xg_sound_set_mode(SM_XS_ATTACKER);
    XHit h = hit(SM_GAME_MELEE, 0, 0, SM_EL_NORMAL, 8.0F);
    s_nev = 0;
    xg_sound_hit(w, vic, &h);
    CHECK(s_nev == 1, "one sound (%u)", s_nev);
    CHECK(s_ev[0].game == SM_GAME_MELEE && s_ev[0].entity == 0 && s_ev[0].args[0] == 0xA && s_ev[0].args[1] == 1,
          "the attacker's game's own (native) sound, on the attacker, as its game's event");

    printf("2. no sound of its own for the hitbox: its own of the shared kind\n");
    h = hit(SM_GAME_MELEE, 0, -1, SM_EL_FIRE, 12.0F);   // (a throw's hit)
    s_nev = 0;
    xg_sound_hit(w, vic, &h);
    CHECK(s_nev == 1 && s_ev[0].args[0] == 0xA && s_ev[0].args[1] == 0 && s_ev[0].args[2] == SM_SK_FIRE && s_ev[0].args[3] == SM_SL_L,
          "the attacker's game plays fire at L (derived from the element and 12 damage)");

    printf("3. an attacker's game with no hit sounds: the victim's, by the shared kind\n");
    s_ga.xg = &s_xnone;
    h = hit(SM_GAME_MELEE, 0, 0, SM_EL_ELECTRIC, 3.0F);
    s_nev = 0;
    xg_sound_hit(w, vic, &h);
    CHECK(s_nev == 1 && s_ev[0].game == SM_GAME_BRAWL && s_ev[0].entity == 1 && s_ev[0].args[0] == 0xB && s_ev[0].args[2] == SM_SK_ELECTRIC &&
              s_ev[0].args[3] == SM_SL_S, "the victim's game plays electric at S on the victim");
    s_ga.xg = &s_xa;

    printf("4. the victim's game setting\n");
    xg_sound_set_mode(SM_XS_VICTIM);
    h = hit(SM_GAME_MELEE, 0, 2, SM_EL_NORMAL, 20.0F);
    s_nev = 0;
    xg_sound_hit(w, vic, &h);
    CHECK(s_nev == 1 && s_ev[0].game == SM_GAME_BRAWL && s_ev[0].entity == 1 && s_ev[0].args[0] == 0xB && s_ev[0].args[2] == SM_SK_KICK &&
              s_ev[0].args[3] == SM_SL_M, "the victim's game plays the kind the attacker's game names (kick, M)");

    printf("5. the stage's game setting\n");
    xg_sound_set_mode(SM_XS_STAGE);
    s_nev = 0;
    xg_sound_hit(w, vic, &h);
    CHECK(s_nev == 1 && s_ev[0].game == SM_GAME_SSB64 && s_ev[0].entity == -1 && s_ev[0].args[0] == 0xC && s_ev[0].args[2] == SM_SK_KICK,
          "a third game's sound: its event, no owner entity (game %u entity %d)", (unsigned)s_ev[0].game, (int)s_ev[0].entity);
    CHECK(sim.emit_as == 0, "the event game override is cleared after");
    assets.stage_game = SM_GAME_MELEE;
    s_nev = 0;
    xg_sound_hit(w, vic, &h);
    CHECK(s_nev == 1 && s_ev[0].game == SM_GAME_MELEE && s_ev[0].entity == 0 && s_ev[0].args[1] == 1, "the stage is the attacker's game's: its own sound");
    assets.stage_game = SM_GAME_SSB64;
    xg_sound_set_mode(SM_XS_ATTACKER);

    printf("6. a same-game hit\n");
    h = hit(SM_GAME_BRAWL, 2, 0, SM_EL_NORMAL, 8.0F);
    s_nev = 0;
    xg_sound_hit(w, vic, &h);
    CHECK(s_nev == 0, "nothing here (its game's own path plays it)");

    printf("7. clanks\n");
    XHit p = hit(SM_GAME_MELEE, 0, 0, 0, 0.0F), q = hit(SM_GAME_BRAWL, 1, 0, 0, 0.0F);
    p.priority = 12.0F, q.priority = 9.0F;
    CHECK(xg_clank_sound_mine(&p, &q, false) && !xg_clank_sound_mine(&q, &p, true), "the stronger hit's game plays it, tester or not");
    q.priority = 12.0F;
    CHECK(xg_clank_sound_mine(&q, &p, true) && !xg_clank_sound_mine(&p, &q, false), "a tie: the tester's");
    w->tick = 100;
    sim.xg_clank_mute[1] = 102;   // (a cross clank on tick 100)
    CHECK(xg_clank_muted(w, vic), "its own clank sound muted on the clank's tick");
    w->tick = 101;
    CHECK(xg_clank_muted(w, vic) && !xg_clank_muted(w, atk), "... and the next, the other entity untouched");
    w->tick = 102;
    CHECK(!xg_clank_muted(w, vic), "... not after");

    printf("8. derived kinds\n");
    XHit g = hit(SM_GAME_MELEE, 0, 0, SM_EL_SLASH, 4.9F);
    CHECK(xg_sound_guess(&g) == xsnd(SM_SK_SLASH, SM_SL_S), "slash at 4.9 damage: S");
    g.element = SM_EL_DARK, g.damage = 17.0F;
    CHECK(xg_sound_guess(&g) == xsnd(SM_SK_MAGIC, SM_SL_LL), "darkness at 17: magic, LL");
    g.element = SM_EL_SLEEP, g.damage = 9.0F;
    CHECK(xg_sound_guess(&g) == xsnd(SM_SK_PUNCH, SM_SL_M), "anything else at 9: punch, M");
    g.hitbox = 2;
    CHECK(xg_sound_of(w, &g) == xsnd(SM_SK_KICK, SM_SL_M), "the attacker's game's own naming first");

    printf(s_fail ? "FAIL (%d)\n" : "PASS\n", s_fail);
    return s_fail ? 1 : 0;
}
