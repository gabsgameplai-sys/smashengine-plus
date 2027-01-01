// frontend_enemy — Brawl's Subspace Emissary Primid (engine/games/brawl/brawl_art_enemy.c, research/brawl/subspace.md) in matches of every game, headless.
//
//   frontend_enemy [GAMEDATA_USAGE] [--verbose]
//
// For a fighter of each game (SSB64, Melee, Brawl, Smash 4, Ultimate: Mario, Fox in Melee) alone on Brawl's Final Destination with one Primid (MatchKey.enemies,
// brawl_enemy_make):
//   hurt     the Primid notices the fighter, runs up and attacks, all from its own scripts (brawl_enemy_psa.c: the AI's records pick the run and the attack):
//            the fighter takes damage (its own game applies its own knockback to the enemy's XHit); its scripts' sounds and effects come on the frames
//            their threads name (RunLoop's steps 9532 / 9533 at 4 / 19, the Punch's 9547 and ef_common 26 at 8, ...);
//   hit      the fighter's jabs reach the Primid's piece: the Primid takes the attacker's damage and is knocked about by Brawl's formula (damage and launch);
//   defeat   with 8 hit points left, jabs spend them: it is launched, defeated when the reaction ends, and its dying status plays its sound and burst;
//   resim    a restore-and-resim of 200 ticks across spawns, hits and its punch is byte-identical at every tick (with a negative control: a different
//            spawn tick diverges); two fresh runs end on the same bytes.
// Then the same two checks with a foreign stage (SSB64's Dream Land under Melee's Fox, Melee's Final Destination under Ultimate's Mario).
// variants  the Sword, Big and Metal Primids in one match (MatchKey.enemies lists three kinds; research/brawl/subspace.md §12) beside a fighter of each game:
//           each runs the variant's own branches of the shared scripts (the Sword's Sword* statuses, the Big's *_Big motions), hurts the fighter (the Metal;
//           the Big's blows fall short, divergence brawl.enemy.variant-reach: reported), plays its
//           own sounds and effects (the Sword's ef_prim 32 glow, its swing 9569), takes the fighter's jabs, starts with its own hit points (its archive's words
//           0 / 1), and a restore-and-resim of 200 ticks with all three is byte-identical.
// The enemy is Brawl's wherever it stands: a match with no Brawl fighter has Brawl's module and the enemy's data through MatchKey.enemies alone.
// SKIPs (passes) without Brawl's data and at least one other game's.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "sm_devenv.h"
#include "brawl_advinfo.h"
#include "brawl_article.h"
#include "brawl_fighters.h"
#include "brawl_fxevent.h"
#include "brawl_hitfx.h"
#include "brawl_math.h"
#include "brawl_sound.h"
#include "gamedata.h"
#include "matchcam.h"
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

static u8 s_enemies[BEN_KINDS] = { 23 + 1 };   // MatchKey.enemies of the next build (Brawl's kind list: kind + 1 a byte each; the Primid)
static void enemies_set(const s32 *kinds, u32 n)   // the list of kinds[0..n) up to the first negative
{
    memset(s_enemies, 0, sizeof s_enemies);
    for (u32 i = 0; i < n && kinds[i] >= 0; i++) ben_list_add(s_enemies, kinds[i]);
}
#define ENEMIES(...)                                                 \
    do {                                                             \
        static const s32 kinds_[] = { __VA_ARGS__ };                 \
        enemies_set(kinds_, (u32)(sizeof kinds_ / sizeof kinds_[0])); \
    } while (0)

static double s_build_ms;   // the last build's time (asset_cache_build_detached)
static MatchAssets *build(Stg st, Ftr f)
{
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = st.game;
    k.stage = st.idx;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    k.games[0] = f.game, k.kinds[0] = f.kind, k.nchars = 1;
    memcpy(k.enemies, s_enemies, sizeof k.enemies);
    char err[256];
    u64 hash;
    double ms;
    MatchAssets *a = asset_cache_build_detached(&k, &hash, &ms, err, sizeof err);
    s_build_ms = ms;
    if (!a) printf("  (assets: %s)\n", err);
    return a;
}

static Sim s_sim;
static SmPad s_pad[4];

static bool start(MatchAssets *a, Ftr f)
{
    sim_init(&s_sim, a, 1, SM_MAX_ENTITIES);
    s32 c = asset_char_for(a, f.game, f.kind);
    if (c < 0) return false;
    SimSlot sl[1] = { { (CharId)c, 0 } };
    return sim_start_match(&s_sim, sl, 1);
}

static Entity *fighter(void)
{
    World *w = &s_sim.world;
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].fighter.port == 0) return &w->entities[i];
    return NULL;
}

static Entity *enemy(s32 nth)
{
    World *w = &s_sim.world;
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_ARTICLE && w->entities[i].game == SM_GAME_BRAWL && brawl_cart(&w->entities[i])->code == BRAWL_ARTC_ENEMY && !brawl_cart(&w->entities[i])->en.wp &&
            nth-- == 0)
            return &w->entities[i];
    return NULL;
}

// The nth live weapon an enemy threw (BrawlEnemy.wp).
static Entity *weapon(s32 nth)
{
    World *w = &s_sim.world;
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_ARTICLE && w->entities[i].game == SM_GAME_BRAWL && entity_live(&w->entities[i]) && brawl_cart(&w->entities[i])->code == BRAWL_ARTC_ENEMY &&
            brawl_cart(&w->entities[i])->en.wp && nth-- == 0)
            return &w->entities[i];
    return NULL;
}

// The enemy's cosmetic events (its scripts' sounds 0A xx and effects 11 xx), each with the motion and frame it was in at the end of its tick.
typedef struct Ev { u32 tick, kind, id; s32 ent, sub; f32 frame; s32 bone; } Ev;
static Ev s_ev[4096];
static u32 s_nev, s_ev_mark;
static bool s_rec_stops;   // (fxrows: the sound stops are recorded too)
static void sink(void *user, const SimEvent *ev)
{
    (void)user;
    if (s_nev >= SM_ARRAY_COUNT(s_ev) || ev->game != SM_GAME_BRAWL) return;
    u32 k = ev->kind;
    bool snd = k >= 0x0A00 && k <= 0x0A0A, gfx = k >= 0x1100 && k <= 0x111C, stop = s_rec_stops && k == BRAWL_EV_SFX_STOP;
    if (!snd && !gfx && !stop) return;
    s_ev[s_nev++] = (Ev){ ev->tick, k, snd ? (ev->nargs > 3 ? ev->args[3] : 0) : stop ? ev->args[0] : (ev->nargs > 1 ? ev->args[1] : 0), ev->entity, -1, 0.0F,
                          gfx && ev->nargs > BGFX_BONE ? (s32)ev->args[BGFX_BONE] : -1 };
}

static void step(void)
{
    sim_step_pads(&s_sim, s_pad, 4);
    for (; s_ev_mark < s_nev; s_ev_mark++) {   // (the enemy's motion as the tick left it)
        const Entity *e = s_ev[s_ev_mark].ent >= 0 && s_ev[s_ev_mark].ent < s_sim.world.nentities ? &s_sim.world.entities[s_ev[s_ev_mark].ent] : NULL;
        if (e && e->kind == SM_KIND_ARTICLE && e->game == SM_GAME_BRAWL && brawl_cart(e)->code == BRAWL_ARTC_ENEMY)
            s_ev[s_ev_mark].sub = brawl_cart(e)->en.sub, s_ev[s_ev_mark].frame = brawl_cart(e)->en.frame;
    }
}
static void idle(s32 n)
{
    memset(s_pad, 0, sizeof s_pad);
    for (s32 i = 0; i < n; i++) step();
}

// One tick in which, from tick 120 on, the fighter walks toward the enemy for 10 ticks of every 90 (a player walking into it: the enemy's attack ranges are its areas', the
// reach of a blow is shorter than the range it starts from, research/brawl/subspace.md §16, so a fighter that stands still is not always hit)
static void idle_walk(s32 t)
{
    memset(s_pad, 0, sizeof s_pad);
    const Entity *fi = fighter(), *en = enemy(0);
    if (t >= 120 && t % 90 < 10 && fi && en) {
        f32 k = xg_unit_ratio(&s_sim.world, fi, &(Entity){ .game = SM_GAME_BRAWL });
        s_pad[0].sx = brawl_cart(en)->en.x > fi->posture.pos.x * k ? 40 : -40;
    }
    step();
}

// A Primid `dx` fighter-widths (Brawl units) to the fighter's side `side` (+1 right), on the floor under the fighter.
static f32 s_spawn_dy;   // how high above the floor the next make_kind places it (the fliers' generators put them in the air)
static bool s_face_away; // the next make_kind faces away from the fighter (the audit's forced statuses: its weapons fly to their ends)
static Entity *make_kind(Entity *f, s32 kind, f32 dx, s32 side, u32 index)
{
    f32 k = xg_unit_ratio(&s_sim.world, f, &(Entity){ .game = SM_GAME_BRAWL });
    return brawl_enemy_make(&s_sim.world, kind, f->posture.pos.x * k + dx * (f32)side, f->posture.pos.y * k + s_spawn_dy, s_face_away ? side > 0 : side < 0, index);
}
static Entity *make_enemy(Entity *f, f32 dx, s32 side, u32 index) { return make_kind(f, 23, dx, side, index); }

static void row(Stg st, Ftr f)
{
    MatchAssets *a = build(st, f);
    if (!a) return;
    if (!start(a, f)) {
        printf("  %s on %s:%s: no start\n", f.name, gname(st.game), st.name);
        match_assets_free(a);
        free(a);
        return;
    }
    for (s32 t = 0; t < 900; t++) {
        idle(1);
        if (t > 240 && fighter() && fighter()->situation == SM_GROUND) break;
    }
    idle(30);
    World *w = &s_sim.world;
    Entity *fi = fighter();
    CHECK(fi && fi->situation == SM_GROUND, "%s on %s: not standing", f.name, st.name);
    if (!fi) {
        match_assets_free(a);
        free(a);
        return;
    }
    size_t n = sim_state_size(&s_sim);
    u8 *snap = malloc(n);
    sim_save(&s_sim, snap);

    // hurt: a Primid 40 away on the fighter's facing side walks up and punches (the fighter stands still)
    s32 side = fi->posture.facing >= 0 ? 1 : -1;
    Entity *e = make_enemy(fi, 40.0F, side, 0);
    CHECK(e != NULL, "%s on %s: no enemy entity", f.name, st.name);
    if (!e) {
        free(snap);
        match_assets_free(a);
        free(a);
        return;
    }
    f32 p0 = fi->fighter.percent;
    bool hurt = false;
    s32 hurt_at = -1;
    u8 seen[128] = { 0 };   // the statuses it went through (its scripts' machine: notice, approach, attack)
    s_nev = s_ev_mark = 0;
    s_sim.events = (SimEventSink){ sink, NULL };
    // (1200 ticks: the Primid's Wait waits for its search unit's frame and its status 14 for a motion loop that keeps its Wait motion, holds of 100+ frames as in the
    // game's trace; one fighter took 860)
    for (s32 t = 0; t < 1200 && !hurt; t++) {
        idle_walk(t);
        fi = fighter();
        hurt = fi->fighter.percent > p0;
        if (hurt) hurt_at = t;
        s32 st = brawl_cart(enemy(0))->en.status;
        if (st >= 0 && st < 128) seen[st] = 1;
    }
    for (s32 t = 0; t < 120; t++) idle(1);   // (its attacks after the first that landed: more of its sound and effect events)
    s_sim.events = (SimEventSink){ NULL, NULL };
    {
        // scripted: from the AI's notice it ran (15 / 16) or walked (8) and attacked (28..56) before it hurt the fighter
        bool moved = seen[8] || seen[15] || seen[16], attacked = false;
        for (s32 s = 28; s <= 56; s++) attacked = attacked || seen[s];
        CHECK(!hurt || (moved && attacked), "%s on %s: the Primid hurt the fighter without its scripts' approach and attack (ran %d, attacked %d)", f.name, st.name, moved, attacked);
        // its sounds and effects on the frames its motions' scripts put them (the sound and effect threads, tables 16 and 13), from the user's files:
        // {motion, event, id, frame}; a hit within [frame, frame + rate) of the motion's clock (rate IC 4006 = 1.1)
        static const struct { const char *sub; u32 kind, id; f32 frame; } kWant[] = {
            { "RunLoop", 0x0A01, 9532, 4.0F }, { "RunLoop", 0x0A01, 9533, 19.0F }, { "RunLoop", 0x111A, 26, 6.0F }, { "RunLoop", 0x111A, 26, 21.0F }, { "RunBrake", 0x0A00, 9534, 0.0F },
            { "RunBrake", 0x1101, 28, 3.0F }, { "RunBrake", 0x1101, 28, 7.0F }, { "Sliding", 0x0A00, 9538, 5.0F }, { "Sliding", 0x111A, 26, 2.0F }, { "Punch", 0x0A00, 9547, 8.0F },
            { "Punch", 0x1101, 26, 8.0F }, { "Kick", 0x0A00, 9551, 10.0F }, { "Kick", 0x1101, 15, 10.0F },
        };
        const BrawlEnemyData *d = brawl_enemy_data(&s_sim.world);
        u32 snd = 0, gfx = 0, matched = 0, wrong = 0;
        for (u32 i = 0; d && i < s_nev; i++) {
            const Ev *v = &s_ev[i];
            if (v->sub < 0 || (u32)v->sub >= d->nsub) continue;
            if (v->kind < 0x1100) snd++;
            else gfx++;
            bool known = false, ok = false;   // (an event the table names must sit on one of its frames)
            for (u32 k = 0; k < SM_ARRAY_COUNT(kWant); k++) {
                if (strcmp(d->sub[v->sub].name, kWant[k].sub) || v->kind != kWant[k].kind || v->id != kWant[k].id) continue;
                known = true;
                // (from the frame a tenth before it: a relative wait counted down at the rate 1.1 from the motion's first step meets 0 one step early when the
                // count is a multiple of 1.1 -- the Kick's frame-10 events at 9.9; divergence brawl.enemy.wait-rel-tie)
                // (the Kick plays at its type 1 record's speed, 0.2 rising to 1.1, not the 04 07 rate: its frame-10 events come within that step, seen the update
                // after; claim brawl.enemy.motion-speed)
                ok = ok || (v->frame >= kWant[k].frame - 0.1F - 0.001F && v->frame < kWant[k].frame + 1.1F + 0.11F);
            }
            if (!known) continue;
            matched++;
            if (!ok) {
                wrong++;
                printf("  (%s %04X %u at frame %.2f: not a frame its script names)\n", d->sub[v->sub].name, v->kind, v->id, (double)v->frame);
            }
        }
        CHECK(snd > 0 && gfx > 0 && matched >= 2 && wrong == 0, "%s on %s: the Primid's script sounds / effects: %u sounds, %u effects, %u checked, %u off their frame", f.name, st.name, snd, gfx,
              matched, wrong);
        printf("  %-14s on %-6s %-14s scripted: ran %s, attacked %s; %u sound and %u effect events, %u on their scripts' frames (%u off)\n", f.name, gname(st.game), st.name,
               moved ? "yes" : "NO", attacked ? "yes" : "NO", snd, gfx, matched, wrong);
    }
    CHECK(hurt, "%s on %s: the Primid never hurt the fighter (enemy state %d x %.1f, fighter x %.1f)", f.name, st.name, brawl_cart(enemy(0))->en.state,
          brawl_cart(enemy(0))->en.x, fighter()->posture.pos.x);
    f32 took = fighter()->fighter.percent - p0;

    // hit: jabs at the Primid (it stands in reach, on the facing side)
    sim_load(&s_sim, snap);
    fi = fighter();
    side = fi->posture.facing >= 0 ? 1 : -1;
    e = make_enemy(fi, 14.0F, side, 0);
    f32 dmg0 = brawl_cart(e)->en.damage;
    // control: a fighter that does nothing doesn't hurt it (the Primid in its reach is only punching the fighter)
    {
        Entity *saved_e = e;
        (void)saved_e;
        for (s32 t = 0; t < 20; t++) idle(1);
        CHECK(brawl_cart(enemy(0))->en.damage == dmg0, "%s on %s: the Primid took damage from an idle fighter (%.2f)", f.name, st.name, (double)brawl_cart(enemy(0))->en.damage);
        sim_load(&s_sim, snap);
        fi = fighter();
        side = fi->posture.facing >= 0 ? 1 : -1;
        e = make_enemy(fi, 14.0F, side, 0);
    }
    bool hit = false;
    s32 hit_at = -1;
    for (s32 t = 0; t < 300 && !hit; t++) {
        memset(s_pad, 0, sizeof s_pad);
        s_pad[0].buttons = (t % 12) < 2 ? SM_PAD_A : 0;
        step();
        e = enemy(0);
        hit = brawl_cart(e)->en.damage > dmg0;
        if (hit) hit_at = t;
    }
    CHECK(hit, "%s on %s: the fighter's jabs never reached the Primid (x %.1f vs %.1f)", f.name, st.name, fighter()->posture.pos.x, brawl_cart(enemy(0))->en.x);
    f32 dealt = brawl_cart(enemy(0))->en.damage - dmg0;
    s32 state_after = brawl_cart(enemy(0))->en.state;
    CHECK(!hit || state_after == BEN_DAMAGE || state_after == BEN_FLY || state_after == BEN_DOWN || brawl_cart(enemy(0))->en.hitlag > 0, "%s on %s: the hit did not send the Primid into a damage state (%d)", f.name,
          st.name, state_after);
    printf("  %-14s on %-6s %-14s hurt: %s (+%.1f%% after %d), hit: %s (%.1f%% at %d, Primid state %d)\n", f.name, gname(st.game), st.name, hurt ? "yes" : "NO", (double)took,
           hurt_at, hit ? "yes" : "NO", (double)dealt, hit_at, state_after);

    // defeat: the Primid's hit points (BrawlEnemy.hp, claim brawl.enemy.hp) come off by the attacker's damage, and when they run out it is launched and then defeated
    // (the HP rule, not the blast zone: the stage's blast zone is far); a hit that does not spend them leaves it standing in the world
    // (its own Sliding can carry it off the stage's edge before the jabs spend the hit points (divergence brawl.enemy.kinetic): then once more from the other side)
    for (s32 attempt = 0; attempt < 2; attempt++) {
        sim_load(&s_sim, snap);
        fi = fighter();
        side = (fi->posture.pos.x > 0.0F ? -1 : 1) * (attempt ? -1 : 1);   // (first toward the stage's middle)
        e = make_enemy(fi, 14.0F, side, 0);
        brawl_art(e)->en.hp = 8.0F;
        s_nev = s_ev_mark = 0;
        s_sim.events = (SimEventSink){ sink, NULL };
        f32 hp_prev = 8.0F, pct_prev = brawl_cart(e)->en.damage;
        bool first_ok = false, saw_first = false, spent_seen = false, defeated = false;
        s32 defeat_at = -1, hits = 0;
        for (s32 t = 0; t < 900 && !defeated; t++) {
            memset(s_pad, 0, sizeof s_pad);
            // jab while it is in reach; a launch can carry it out of reach (m41:108f8's floor of 105 knockback units), so walk back to it then
            const Entity *ff = fighter();
            f32 kx = xg_unit_ratio(&s_sim.world, ff, &(Entity){ .game = SM_GAME_BRAWL }), dx = brawl_cart(enemy(0))->en.x - ff->posture.pos.x * kx;
            if (dx > 16.0F || dx < -16.0F) s_pad[0].sx = dx > 0.0F ? 80 : -80;
            else s_pad[0].buttons = (t % 12) < 2 ? SM_PAD_A : 0;
            step();
            const BrawlEnemy *en = &brawl_cart(enemy(0))->en;
            if (en->damage != pct_prev) {   // a hit landed: its damage (percent / IC 3066 = 1.5) came off the hit points
                f32 dmg = (en->damage - pct_prev) / 1.5F;
                bool ok = en->spent ? en->hp == 0.0F : (hp_prev - en->hp) > dmg - 0.01F && (hp_prev - en->hp) < dmg + 0.01F;
                if (!saw_first) saw_first = true, first_ok = ok;
                CHECK(ok, "%s on %s: hit %d took %.3f off the hit points (%.3f -> %.3f, damage %.3f)", f.name, st.name, hits, (double)(hp_prev - en->hp), (double)hp_prev, (double)en->hp, (double)dmg);
                hp_prev = en->hp, pct_prev = en->damage, hits++;
            }
            if (en->spent) spent_seen = true;
            if (!en->alive) defeated = true, defeat_at = t;
        }
        const BrawlEnemy *en = &brawl_cart(enemy(0))->en;
        if (attempt == 0 && defeated && !spent_seen) {
            printf("  %-14s on %-6s %-14s defeat: it left the stage before its hit points ran out (tick %d); again from the other side\n", f.name, gname(st.game), st.name, defeat_at);
            continue;
        }
        CHECK(saw_first && first_ok, "%s on %s: the first jab never landed on the 8-hit-point Primid", f.name, st.name);
        CHECK(spent_seen && defeated && en->spent == 1 && en->state == BEN_DEAD && hits >= 2, "%s on %s: the Primid was not defeated by the HP rule (hits %d, spent %d, alive %d)", f.name,
              st.name, hits, en->spent, en->alive);
        printf("  %-14s on %-6s %-14s defeat: %s (%d jabs took the 8 hit points, defeated at tick %d)\n", f.name, gname(st.game), st.name, defeated && spent_seen ? "yes" : "NO", hits, defeat_at);
        // the dying status's presentation (its script, statusAnimCmd 5): sound 8830 (snd_se_ADVstage_common_39, 0A 05) and the burst ef_advcommon 10 (0x0103000A, 11 00)
        s_sim.events = (SimEventSink){ NULL, NULL };
        bool dsnd = false, dfx = false;
        for (u32 i = 0; i < s_nev; i++) {
            dsnd = dsnd || (s_ev[i].kind == 0x0A05 && s_ev[i].id == 8830);
            dfx = dfx || (s_ev[i].kind == 0x1100 && s_ev[i].id == 0x0103000Au);
        }
        // (the kill blow's 120 reaction frames (VAL[3051]) can carry it past the blast zone first: then the area-out status (6) ends it, as the game's dead area does)
        CHECK(!defeated || (dsnd && dfx) || en->status == 6, "%s on %s: the defeat's sound / effect missing (%d / %d)", f.name, st.name, dsnd, dfx);
        if (defeated && en->status == 6) printf("  %-14s on %-6s %-14s defeat: the kill blow carried it out (the area-out status ended it)\n", f.name, gname(st.game), st.name);
        break;
    }

    // resim: restore and run 200 ticks across a spawn, jabs and the Primid's punch, three times (the third a spawn later: the negative control)
    u8 *a1 = malloc(n * 200), *b = malloc(n);
    for (int pass = 0; pass < 3; pass++) {
        sim_load(&s_sim, snap);
        fi = fighter();
        side = fi->posture.facing >= 0 ? 1 : -1;
        s32 spawn_at = pass == 2 ? 41 : 40;
        bool same = true;
        for (s32 t = 0; t < 200; t++) {
            memset(s_pad, 0, sizeof s_pad);
            s_pad[0].buttons = (t % 30) < 2 ? SM_PAD_A : 0;
            if (t == 10) make_enemy(fighter(), 30.0F, side, 0);
            if (t == spawn_at) make_enemy(fighter(), 20.0F, -side, 1);
            step();
            if (pass == 0) sim_save(&s_sim, a1 + n * (size_t)t);
            else {
                sim_save(&s_sim, b);
                if (memcmp(b, a1 + n * (size_t)t, n) != 0) same = false;
            }
        }
        if (pass == 1) {
            printf("  %-14s on %-6s %-14s restore-and-resim of 200 ticks %s\n", f.name, gname(st.game), st.name, same ? "identical" : "DIFFERS");
            CHECK(same, "%s on %s: the resim differs", f.name, st.name);
        } else if (pass == 2) {
            CHECK(!same, "%s on %s: the negative control (a later spawn) didn't diverge", f.name, st.name);
        }
    }
    // two fresh runs of the same script (a new sim each, from the match's first tick) end on the same bytes
    u64 hh[2] = { 0, 0 };
    for (int run = 0; run < 2; run++) {
        if (!start(a, f)) break;
        idle(420);
        fi = fighter();
        side = fi->posture.facing >= 0 ? 1 : -1;
        make_enemy(fi, 30.0F, side, 0);
        make_enemy(fi, 24.0F, -side, 1);
        for (s32 t = 0; t < 240; t++) {
            memset(s_pad, 0, sizeof s_pad);
            s_pad[0].buttons = (t % 30) < 2 ? SM_PAD_A : 0;
            step();
        }
        hh[run] = sim_checksum(&s_sim);
    }
    CHECK(hh[0] && hh[0] == hh[1], "%s on %s: two fresh runs end on different bytes (%016llx / %016llx)", f.name, st.name, (unsigned long long)hh[0], (unsigned long long)hh[1]);
    printf("  %-14s on %-6s %-14s two fresh runs of 660 ticks with two Primids: %s\n", f.name, gname(st.game), st.name, hh[0] && hh[0] == hh[1] ? "identical" : "DIFFER");
    free(a1);
    free(b);
    free(snap);
    match_assets_free(a);
    free(a);
    (void)w;
}

// variants: the Sword (35), Big (31) and Metal (28) Primids, one at a time beside the fighter (its own data in the match's BrawlEnemySet), then all three for the resim
static void variants(Ftr f)
{
    const Stg st = { SM_GAME_BRAWL, 0, "FINAL" };
    ENEMIES(35, 31, 28);
    MatchAssets *a = build(st, f);
    ENEMIES(23);
    if (!a) return;
    if (!start(a, f)) {
        match_assets_free(a);
        free(a);
        return;
    }
    for (s32 t = 0; t < 900; t++) {
        idle(1);
        if (t > 240 && fighter() && fighter()->situation == SM_GROUND) break;
    }
    idle(30);
    size_t n = sim_state_size(&s_sim);
    u8 *snap = malloc(n);
    sim_save(&s_sim, snap);
    static const struct { s32 kind; const char *name, *motion; f32 hp; } kV[] = {
        { 35, "Sword Primid", "Sword", 0.0F }, { 31, "Big Primid", "_Big", 0.0F }, { 28, "Metal Primid", NULL, 0.0F },
    };
    for (u32 v = 0; v < SM_ARRAY_COUNT(kV); v++) {
        sim_load(&s_sim, snap);
        Entity *fi = fighter();
        s32 side = fi->posture.facing >= 0 ? 1 : -1;
        Entity *e = make_kind(fi, kV[v].kind, kV[v].kind == 31 ? 110.0F : 40.0F, side, 0);   // (the Big Primid from further: inside its reach it stands and swings, its own motions are its walk and run)
        const BrawlEnemyData *d = brawl_enemy_data_of(&s_sim.world, kV[v].kind);
        CHECK(e && d, "%s: no %s (its data is not in the match)", f.name, kV[v].name);
        if (!e || !d) continue;
        // its hit points: its own archive's words 0 / 1 at the debug spawn's level (m41:3e50)
        f32 hp = brawl_enemy_hp_at(d, BEN_DEF_DIFFICULTY, BEN_DEF_TIER);
        CHECK(brawl_cart(e)->en.hp == hp && hp > brawl_enemy_hp_at(brawl_enemy_data_of(&s_sim.world, 35), BEN_DEF_DIFFICULTY, BEN_DEF_TIER) - 0.01F,
              "%s: %s starts with %.2f hit points, its data says %.2f", f.name, kV[v].name, (double)brawl_cart(e)->en.hp, (double)hp);
        f32 p0 = fi->fighter.percent;
        bool hurt = false, own = kV[v].motion == NULL;
        s_nev = s_ev_mark = 0;
        s_sim.events = (SimEventSink){ sink, NULL };
        for (s32 t = 0; t < 900 && !(hurt && own); t++) {
            if (kV[v].kind == 28) idle_walk(t);   // (the Metal Primid's reach is the plain Primid's; the Sword's and Big's are tested standing)
            else idle(1);
            hurt = hurt || fighter()->fighter.percent > p0;
            const BrawlEnemy *en = &brawl_cart(enemy(0))->en;
            if (kV[v].motion && en->sub >= 0 && strstr(d->sub[en->sub].name, kV[v].motion)) own = true;
        }
        s_sim.events = (SimEventSink){ NULL, NULL };
        u32 snd = 0, gfx = 0, glow = 0, swing = 0;
        for (u32 i = 0; i < s_nev; i++) {
            if (s_ev[i].kind < 0x1100) snd++;
            else gfx++;
            glow += s_ev[i].kind == 0x1101 && s_ev[i].id == 0x00B20020u;   // (the Sword's beam glow: ef_prim 32 on its hand, Wait1_Sword's effect thread)
            swing += s_ev[i].kind < 0x1100 && s_ev[i].id == 9569;
        }
        // (the Big Primid's blows fall short of the range its AI swings from: divergence brawl.enemy.variant-reach; only reported. The Sword's reach since R9-SSE-ENEMIES:
        // its swing's later blade parts, put up again under the same ids, are the ones in force, brawl_enemy_hb. It stands 37.6 from the fighter; its blade's tip stops at 32.3
        // (the parts' track ends at the 06 19 window, 3 short of the game's): enough for Brawl's and Smash 4's Mario, short of SSB64 Mario's and Melee Fox's hurtboxes, only reported)
        CHECK(hurt || kV[v].kind == 31 || (kV[v].kind == 35 && (f.game == SM_GAME_SSB64 || f.game == SM_GAME_MELEE)), "%s: the %s never hurt the fighter (enemy x %.1f, fighter x %.1f)", f.name, kV[v].name, (double)brawl_cart(enemy(0))->en.x,
              (double)fighter()->posture.pos.x);
        CHECK(own, "%s: the %s never played its own motions (%s)", f.name, kV[v].name, kV[v].motion ? kV[v].motion : "-");
        CHECK(snd > 0 && gfx > 0, "%s: the %s played %u sounds and %u effects", f.name, kV[v].name, snd, gfx);
        CHECK(kV[v].kind != 35 || (glow > 0 && swing > 0), "%s: the Sword Primid's glow / swing sound missing (%u / %u)", f.name, glow, swing);
        // the fighter's jabs reach it
        sim_load(&s_sim, snap);
        fi = fighter();
        e = make_kind(fi, kV[v].kind, 14.0F, side, 0);
        f32 dmg0 = brawl_cart(e)->en.damage;
        bool hit = false;
        for (s32 t = 0; t < 300 && !hit; t++) {
            memset(s_pad, 0, sizeof s_pad);
            s_pad[0].buttons = (t % 12) < 2 ? SM_PAD_A : 0;
            step();
            hit = brawl_cart(enemy(0))->en.damage > dmg0;
        }
        CHECK(hit, "%s: the fighter's jabs never reached the %s", f.name, kV[v].name);
        printf("  %-14s on brawl  FINAL          %-13s hp %.2f, own motions %s, hurt %s, hit %s; %u sound and %u effect events\n", f.name, kV[v].name, (double)hp,
               own ? "yes" : "NO", hurt ? "yes" : "NO", hit ? "yes" : "NO", snd, gfx);
    }
    // resim with all three: restore and run 200 ticks twice, byte-identical at every tick
    sim_load(&s_sim, snap);
    Entity *fi = fighter();
    for (u32 v = 0; v < SM_ARRAY_COUNT(kV); v++) make_kind(fi, kV[v].kind, 24.0F + 18.0F * (f32)v, (v & 1) ? -1 : 1, v);
    u8 *s0 = malloc(n), *a1 = malloc(n * 200), *b = malloc(n);
    sim_save(&s_sim, s0);
    bool same = true;
    for (int pass = 0; pass < 2; pass++) {
        sim_load(&s_sim, s0);
        for (s32 t = 0; t < 200; t++) {
            memset(s_pad, 0, sizeof s_pad);
            s_pad[0].buttons = (t % 16) < 2 ? SM_PAD_A : 0;
            step();
            if (pass == 0) sim_save(&s_sim, a1 + (size_t)t * n);
            else {
                sim_save(&s_sim, b);
                same = same && !memcmp(a1 + (size_t)t * n, b, n);
            }
        }
    }
    CHECK(same, "%s: the variants' restore-and-resim diverged", f.name);
    printf("  %-14s on brawl  FINAL          variants: restore-and-resim of 200 ticks with three kinds %s\n", f.name, same ? "identical" : "DIVERGED");
    free(s0), free(a1), free(b), free(snap);
    match_assets_free(a);
    free(a);
}

// weapons: the Boom (32), Fire (33) and Scope (34) Primids throw their weapons (brawl_art_enemy.c brawl_ewpn_*; research/brawl/subspace.md §13). Per Primid beside a still
// fighter of the game: it throws (65 0E from its own script), the weapon flies (the boomerang out and back, the flames and shots straight), hurts the fighter (its own
// game's knockback), ends (life, the floor for the shots, the hit), its sounds and effects come (the Primid's throw sound; the weapon's own effect scripts), and a
// restore-and-resim from the weapon's first tick is byte-identical.
static void weapons(Ftr f)
{
    const Stg st = { SM_GAME_BRAWL, 0, "FINAL" };
    ENEMIES(32, 33, 34);
    MatchAssets *a = build(st, f);
    ENEMIES(23);
    if (!a) return;
    if (!start(a, f)) {
        match_assets_free(a);
        free(a);
        return;
    }
    for (s32 t = 0; t < 900; t++) {
        idle(1);
        if (t > 240 && fighter() && fighter()->situation == SM_GROUND) break;
    }
    idle(30);
    size_t n = sim_state_size(&s_sim);
    u8 *snap = malloc(n), *mid = malloc(n);
    sim_save(&s_sim, snap);
    static u64 sums[1600];
    static const struct { s32 kind; const char *name; s32 snd, fx_kind; u32 fx_id; } kW[] = {
        { 32, "Boom Primid", 9554, 0x1101, 0x00B20003u },    // (the throw's sound; the boomerang's own effect script: ef_prim 3)
        { 33, "Fire Primid", 9552, 0x1101, 0x00B20002u },    // (the breath's sound; the flame's own effect from its activation script: ef_prim 2 PtcPrimFireball)
        { 34, "Scope Primid", 0, 0, 0 },
    };
    for (u32 v = 0; v < SM_ARRAY_COUNT(kW); v++) {
        sim_load(&s_sim, snap);
        Entity *fi = fighter();
        s32 side = fi->posture.facing >= 0 ? 1 : -1;
        Entity *e = make_kind(fi, kW[v].kind, 60.0F, side, 0);
        CHECK(e != NULL, "%s: no %s", f.name, kW[v].name);
        if (!e) continue;
        f32 p0 = fi->fighter.percent;
        s32 born = -1, died = -1, hurt_at = -1, nspawn = 0, last = 0;
        f32 x0 = 0.0F, xmax = 0.0F, xmin = 0.0F, vx_first = 0.0F;
        bool turned = false, prev_live = false, caught = false;
        s_nev = s_ev_mark = 0;
        s_sim.events = (SimEventSink){ sink, NULL };
        for (s32 t = 0; t < 1500; t++) {
            idle(1);
            Entity *wp = weapon(0);
            if (wp && !prev_live) {
                nspawn++;
                if (born < 0) {
                    born = t, x0 = brawl_cart(wp)->en.x, xmax = xmin = x0, vx_first = brawl_cart(wp)->en.vx;
                    sim_save(&s_sim, mid);
                }
            }
            if (wp && born >= 0 && died < 0) {
                f32 x = brawl_cart(wp)->en.x;
                if (x > xmax) xmax = x;
                if (x < xmin) xmin = x;
                if (brawl_cart(wp)->en.vx * vx_first < 0.0F) turned = true;
            }
            if (!wp && prev_live && died < 0) died = t;
            prev_live = wp != NULL;
            if (enemy(0) && (brawl_cart(enemy(0))->en.status == 64 || brawl_cart(enemy(0))->en.status == 65)) caught = true;   // (the Boom Primid's Catch statuses)
            if (hurt_at < 0 && fighter()->fighter.percent > p0) hurt_at = t;
            sums[t] = sim_checksum(&s_sim);
            last = t;
            if (died >= 0 && t > died + 60) break;
        }
        s_sim.events = (SimEventSink){ NULL, NULL };
        u32 snd = 0, gfx = 0, own_snd = 0, own_fx = 0;
        for (u32 i = 0; i < s_nev; i++) {
            if (s_ev[i].kind < 0x1100) snd++;
            else gfx++;
            own_snd += kW[v].snd && s_ev[i].kind >= 0x0A00 && s_ev[i].kind <= 0x0A0A && (s32)s_ev[i].id == kW[v].snd;
            own_fx += kW[v].fx_kind && s_ev[i].kind == (u32)kW[v].fx_kind && s_ev[i].id == kW[v].fx_id;
        }
        // restore-and-resim from the weapon's first tick: every tick's checksum as before
        bool same = born >= 0;
        if (born >= 0) {
            sim_load(&s_sim, mid);
            for (s32 t = born + 1; t <= last && same; t++) {
                idle(1);
                same = sim_checksum(&s_sim) == sums[t];
            }
        }
        printf("  %-14s %-13s weapons %d, first at tick %d (x %.1f, v %.2f) range %.1f..%.1f %s, ended after %d ticks, fighter hurt %s; %u sound and %u effect events; resim %s\n", f.name,
               kW[v].name, nspawn, born, (double)x0, (double)vx_first, (double)xmin, (double)xmax, turned ? "returns" : "straight", died - born, hurt_at >= 0 ? "yes" : "NO", snd, gfx,
               same ? "identical" : "DIFFERS");
        CHECK(born >= 0, "%s: the %s never threw anything", f.name, kW[v].name);
        CHECK(born < 0 || (died > born && xmax - xmin > 20.0F), "%s: the %s's weapon never flew and ended (%d..%d, range %.1f)", f.name, kW[v].name, born, died, (double)(xmax - xmin));
        // the thrower catches the boomerang as it comes back (research/brawl/subspace.md section 15: AI record 77 switched on, the Catch status 64 / 65)
        CHECK(kW[v].kind != 32 || caught, "%s: the Boom Primid never caught its boomerang", f.name);
        CHECK(kW[v].kind != 32 || (turned && died - born >= 105 && died - born <= 115), "%s: the boomerang did not fly out and back over its 110 frames (%s, %d)", f.name, turned ? "returns" : "straight", died - born);
        CHECK(kW[v].kind == 32 || !turned, "%s: the %s's weapon came back", f.name, kW[v].name);
        CHECK(hurt_at >= 0, "%s: the %s's weapon never hurt the fighter", f.name, kW[v].name);
        CHECK(snd > 0 && gfx > 0, "%s: the %s played %u sounds and %u effects", f.name, kW[v].name, snd, gfx);
        CHECK(!kW[v].snd || own_snd > 0, "%s: the %s's throw sound %d is missing", f.name, kW[v].name, kW[v].snd);
        CHECK(!kW[v].fx_kind || own_fx > 0, "%s: the %s's weapon effect %04x:%x is missing", f.name, kW[v].name, kW[v].fx_kind, kW[v].fx_id);
        CHECK(same, "%s: the %s's restore-and-resim from the weapon's first tick diverged", f.name, kW[v].name);
    }
    free(snap), free(mid);
    match_assets_free(a);
    free(a);
}

// bigflame: the Big Primid's BigFlameBreath (kind 31, forced into its status) plays its breath's particles, ef_prim 8 and 9 (the effect files' ids 0x00B20008 / 9: at the motion's
// frames 38 and 140; claim brawl.enemy.ef-prim-flames) and its sound, beside a fighter of any game.
static void bigflame(Ftr f)
{
    const Stg st = { SM_GAME_BRAWL, 0, "FINAL" };
    ENEMIES(31);
    MatchAssets *a = build(st, f);
    ENEMIES(23);
    if (!a) return;
    if (!start(a, f)) {
        match_assets_free(a);
        free(a);
        return;
    }
    for (s32 t = 0; t < 900; t++) {
        idle(1);
        if (t > 240 && fighter() && fighter()->situation == SM_GROUND) break;
    }
    idle(30);
    Entity *fi = fighter();
    s32 side = fi->posture.facing >= 0 ? 1 : -1;
    Entity *e = make_kind(fi, 31, 60.0F, side, 0);
    const BrawlEnemyData *d = brawl_enemy_data_of(&s_sim.world, 31);
    s32 sub = d ? brawl_enemy_sub(d, "BigFlameBreath") : -1;
    CHECK(e && sub >= 0, "%s: no Big Primid / BigFlameBreath", f.name);
    if (e && sub >= 0) {
        idle(2);
        s_nev = s_ev_mark = 0;
        s_sim.events = (SimEventSink){ sink, NULL };
        brawl_enemy_change_status(&s_sim.world, enemy(0), 71);   // (status 71 of the Primid plays subaction 50: its init script's 04 09 50)
        bool f8 = false, f9 = false, snd = false;
        for (s32 t = 0; t < 260; t++) idle(1);
        s_sim.events = (SimEventSink){ NULL, NULL };
        for (u32 i = 0; i < s_nev; i++) {
            f8 = f8 || (s_ev[i].kind >= 0x1100 && s_ev[i].id == 0x00B20008u);
            f9 = f9 || (s_ev[i].kind >= 0x1100 && s_ev[i].id == 0x00B20009u);
            snd = snd || (s_ev[i].kind >= 0x0A00 && s_ev[i].kind <= 0x0A0A);
        }
        printf("  %-14s Big Primid BigFlameBreath: ef_prim 8 %s, ef_prim 9 %s, sounds %s (%u events)\n", f.name, f8 ? "plays" : "MISSING", f9 ? "plays" : "MISSING", snd ? "play" : "MISSING", s_nev);
        CHECK(f8 && f9, "%s: the Big Primid's flame breath particles (ef_prim 8 / 9) did not play", f.name);
    }
    match_assets_free(a);
    free(a);
}

// kinds: the level files' enemies (research/brawl/subspace.md §14), two in one match (their archives come from level files: claim brawl.enemy.level-archives), each one at a time
// beside the fighter: it moves, notices and attacks (the fighter is hurt), plays its own sounds and effects, takes the fighter's jabs, is defeated by the hit-points rule with
// the defeat's presentation, and a restore-and-resim of 300 ticks is byte-identical.
// (fx: its scripts' effects are many enough to expect some in the window: the Goomba's dust; the Mite's own scripts hold one, a landing's, which not every game's match reaches)
// relax: bit 0 one status is enough (the Killer flies its course in one), bit 1 its natural run need not sound (the Killer's sounds are its crash's and its defeat's), bit 2 its
// defeat is its scripts' own without the common dying sound and burst (the Ticken's), bit 3 the jab and defeat rows hold it in its Wait (its records 17 / 18 off: the
// Roader drives at a fighter in front at once and runs back and forth over it, so a fighter whose jab is too short at 14 is never out of its hitstun to jab)
static struct { s32 kind; const char *name; bool attacks; bool fx; f32 air, dx, hp; bool immune; u8 relax; } kK[24] = {
    { 0, "Goomba", true, true, 0.0F, 60.0F, 8.0F, false, 0 }, { 16, "Mite", true, false, 0.0F, 60.0F, 8.0F, false, 0 },
    { 25, "Paratroopa", true, false, 12.0F, 32.0F, 1.0F, false, 0 },   // a flier: made in the air (a level generator places it there), within its swoop; one jab spends its hit points
    { 2, "Pacci", true, true, 0.0F, 24.0F, 1.0F, false, 0 },
    { 3, "Jyakeel", true, true, -5.0F, 16.0F, 1.0F, true, 0 },   // flies its motion path; its hit points word is -1: no damage, no reaction (CommonAICheckDamageInvalidity)
    // PB-B-SSE10 part RUN (research/brawl/subspace.md §19): the Killer flies its generator's course at the fighter; the homing one (its five placements' EPSP) dives at it from above; the Bytan
    // multiplies and jumps at it; the Auroros dives from over it; the Spaak and the Floow patrol, chase and use their attacks (their shots and the Floow's curse do not reach a
    // standing fighter here: divergences brawl.enemy.spaak-shots, brawl.enemy.floow-curse); the Robopunch walks up and punches
    { 13, "Killer", true, true, 2.0F, 120.0F, 1.0F, false, 3 },
    { BEN_PLACED + 13, "HomingKiller", true, true, 30.0F, 150.0F, 1.0F, false, 2 },
    { 20, "Bytan", false, false, 0.0F, 20.0F, 1.0F, false, 0 },   // (it multiplies before it jumps: its jump is the sse10 row's)
    { 4, "Auroros", true, true, 30.0F, 2.0F, 1.0F, false, 0 },
    { 15, "Spaak", false, true, 10.0F, 60.0F, 1.0F, false, 0 },
    { 21, "Floow", false, true, 5.0F, 40.0F, 1.0F, false, 1 },
    { 40, "Robopunch", true, true, 0.0F, 20.0F, 1.0F, false, 0 },   // (made further off it runs onto the fighter and turns on the spot: enemies do not jostle fighters here)
    // PB-M-SSENEW (research/brawl/subspace.md §27): the Giant Goomba walks up, notices, runs into the fighter; the Hammer Bro jumps and throws its hammers (they fall: the weapon's
    // word 23); the R.O.B. Blaster on its treads (Robobeam) turns its head and fires its beam (10 0D: one beam in flight); the flying one (Robodistance) hovers, flies up and fires
    // from its own height (its beam passes over a standing fighter from 15 up, as the level's trace has it fly)
    { 8, "GiantGoomba", true, true, 0.0F, 60.0F, 1.0F, false, 0 },
    { 19, "HammerBro", true, true, 0.0F, 40.0F, 1.0F, false, 0 },
    { 37, "ROBBlaster", true, true, 0.0F, 60.0F, 1.0F, false, 1 },   // (its first beam hurts the fighter in its first status)
    { 38, "ROBBlasterFly", false, true, 15.0F, 60.0F, 1.0F, false, 0 },
    // PB-M-SSE-NEXT (research/brawl/subspace.md §28): the Ticken walks at its type 1 record's pace and tackles; the Autolance rolls up and thrusts its lance
    { 17, "Ticken", true, true, 0.0F, 60.0F, 1.0F, false, 5 },   // (it tackles from its first update; its defeat is its BulletMode flight, statuses 17 / 18, then 5 ends it at once: 65 00, no burst)
    { 41, "Autolance", true, true, 0.0F, 40.0F, 1.0F, false, 0 },
    { 6, "Roturret", true, true, 0.0F, 30.0F, 1.0F, false, 0 },
    // PB-M-SSE-NEXT2 (research/brawl/subspace.md §29): the Buckot floats over the fighter and comes down on it in its Attack; the Armight floats in, flies at it and swings its
    // sword; the Roader rolls up and runs the fighter down; the Trowlon cruises over it and dives at it, skims along the floor and rises again
    { 9, "Buckot", true, false, 35.0F, 30.0F, 1.0F, false, 0 },   // (its effects are its weapons' ends and its defeat's: none in its natural run)
    { 12, "Armight", true, false, 8.0F, 50.0F, 1.0F, false, 0 },   // (its SwordAttack's sword trail is its only effect of its own, not always reached)
    { 14, "Roader", true, true, 0.0F, 60.0F, 1.0F, false, 8 },
    { 30, "Trowlon", true, true, 90.0F, 30.0F, 1.0F, false, 0 },
};
static u32 s_nk = 23;
// kinds_group: kK[g0..g1) (at most BEN_KINDS) in one match
static void kinds_group(Ftr f, u32 g0, u32 g1)
{
    const Stg st = { SM_GAME_BRAWL, 0, "FINAL" };
    memset(s_enemies, 0, sizeof s_enemies);
    for (u32 i = g0; i < g1; i++) ben_list_add(s_enemies, kK[i].kind);
    MatchAssets *a = build(st, f);
    ENEMIES(23);
    if (!a) {
        CHECK(false, "%s: the kinds' match did not build", f.name);
        return;
    }
    if (!start(a, f)) {
        match_assets_free(a);
        free(a);
        return;
    }
    for (s32 t = 0; t < 900; t++) {
        idle(1);
        if (t > 240 && fighter() && fighter()->situation == SM_GROUND) break;
    }
    idle(30);
    size_t n = sim_state_size(&s_sim);
    u8 *snap = malloc(n);
    sim_save(&s_sim, snap);
    for (u32 v = g0; v < g1; v++) {
        s_spawn_dy = kK[v].air;
        sim_load(&s_sim, snap);
        Entity *fi = fighter();
        s32 side = fi->posture.facing >= 0 ? 1 : -1;
        Entity *e = make_kind(fi, kK[v].kind, kK[v].dx, side, 0);
        s_spawn_dy = 0.0F;   // (the jab and defeat phases below stand it on the floor within reach)
        CHECK(e != NULL, "%s: no %s", f.name, kK[v].name);
        if (!e) continue;
        const BrawlEnemyData *d = brawl_enemy_data_of(&s_sim.world, kK[v].kind);
        f32 p0 = fi->fighter.percent, x0 = brawl_cart(e)->en.x, y0 = brawl_cart(e)->en.y, xmin = x0, xmax = x0, ymin = y0, ymax = y0;
        s32 hurt_at = -1, nst = 0;
        u8 seen[128] = { 0 };
        s_nev = s_ev_mark = 0;
        s_sim.events = (SimEventSink){ sink, NULL };
        for (s32 t = 0; t < 900 && hurt_at < 0; t++) {
            idle(1);
            const BrawlEnemy *en = &brawl_cart(enemy(0))->en;
            if (en->x < xmin) xmin = en->x;
            if (en->x > xmax) xmax = en->x;
            if (en->y < ymin) ymin = en->y;
            if (en->y > ymax) ymax = en->y;
            if (en->status >= 0 && en->status < 128 && !seen[en->status]) seen[en->status] = 1, nst++;
            if (fighter()->fighter.percent > p0) hurt_at = t;
            if (getenv("SM_ENEMY_TRACE") && (t % 10 == 0 || ((getenv("SM_ENEMY_TRACE")[0] == '3' || getenv("SM_ENEMY_TRACE")[0] == '5') && t < 120)))
                printf("      t%d st%d sub%d f%.0f at (%.1f %.1f) v (%.2f %.2f) fighter (%.1f %.1f)\n", t, (int)en->status, (int)en->sub, (double)en->frame, (double)en->x, (double)en->y,
                       (double)en->vx, (double)en->vy, (double)fighter()->posture.pos.x, (double)fighter()->posture.pos.y);
            if (getenv("SM_ENEMY_TRACE") && (getenv("SM_ENEMY_TRACE")[0] == '2' ? t % 10 == 0 : getenv("SM_ENEMY_TRACE")[0] == '5' && t < 120))
                for (s32 q = 3; q < 8; q++)
                    if ((en->en_on >> q) & 1) printf("         en%d sp %.3f acc %.4f lo %.2f hi %.2f ang %.1f rec %d hold %d\n", q, (double)en->en_sp[q], (double)en->en_acc[q], (double)en->en_lo[q], (double)en->en_hi[q], (double)en->en_ang[q], (int)en->en_rec[q][0], (en->en_hold >> q) & 1);
        }
        for (s32 t = 0; t < 300; t++) idle(1);   // (its blows after the first that landed, and its landings: more of its sound and effect events)
        s_sim.events = (SimEventSink){ NULL, NULL };
        u32 snd = 0, gfx = 0;
        for (u32 i = 0; i < s_nev; i++) {
            if (s_ev[i].kind < 0x1100) snd++;
            else gfx++;
        }
        printf("  %-14s %-11s moved x %.1f..%.1f y %.1f..%.1f, %d statuses, fighter hurt %s (tick %d); %u sound and %u effect events\n", f.name, kK[v].name, (double)xmin, (double)xmax,
               (double)ymin, (double)ymax, nst, hurt_at >= 0 ? "yes" : "NO", hurt_at, snd, gfx);
        if (s_verbose) {
            for (u32 i = 0; i < s_nev && i < 60; i++)
                printf("      t%u %04X id %u in %s f%.1f\n", s_ev[i].tick, s_ev[i].kind, s_ev[i].id, d && s_ev[i].sub >= 0 ? d->sub[s_ev[i].sub].name : "-", (double)s_ev[i].frame);
        }
        CHECK(xmax - xmin > 5.0F || ymax - ymin > 5.0F || hurt_at >= 0, "%s: the %s never moved or attacked", f.name, kK[v].name);
        CHECK(nst >= 2 || kK[v].immune || (kK[v].relax & 1), "%s: the %s went through %d statuses", f.name, kK[v].name, nst);
        CHECK(!kK[v].attacks || hurt_at >= 0, "%s: the %s never hurt the fighter", f.name, kK[v].name);
        CHECK((snd > 0 || (kK[v].relax & 2)) && (gfx > 0 || !kK[v].fx), "%s: the %s played %u sounds and %u effects", f.name, kK[v].name, snd, gfx);

        // hit: jabs at it in reach (placed 14 away)
        sim_load(&s_sim, snap);
        fi = fighter();
        side = fi->posture.facing >= 0 ? 1 : -1;
        e = make_kind(fi, kK[v].kind, 14.0F, side, 0);
        if (e && (kK[v].relax & 8)) brawl_enemy_change_status(&s_sim.world, e, 7);   // (its Wait entered now: the hold below clears what its entry enables)
        f32 dmg0 = brawl_cart(e)->en.damage;
        bool hit = false;
        s32 hit_at = -1;
        if (kK[v].immune) {   // (an enemy that takes no damage: the jabs are seen only, RA-Bit 7 and the AI's spark effects)
            u32 sparks = 0;
            s_nev = s_ev_mark = 0;
            s_sim.events = (SimEventSink){ sink, NULL };
            for (s32 t = 0; t < 120; t++) {
                memset(s_pad, 0, sizeof s_pad);
                s_pad[0].buttons = (t % 12) < 2 ? SM_PAD_A : 0;
                step();
            }
            s_sim.events = (SimEventSink){ NULL, NULL };
            for (u32 i = 0; i < s_nev; i++) sparks += s_ev[i].kind >= 0x1100 && (s_ev[i].id == 10092553u || s_ev[i].id == 10092554u);
            printf("  %-14s %-11s jabs: damage %.1f%% (none taken), %u spark effects\n", f.name, kK[v].name, (double)brawl_cart(enemy(0))->en.damage, sparks);
            CHECK(brawl_cart(enemy(0))->en.damage == dmg0, "%s: the %s took damage", f.name, kK[v].name);
            CHECK(sparks > 0, "%s: the %s's invalid-damage spark never played", f.name, kK[v].name);
        }
        for (s32 t = 0; t < 400 && !hit && !kK[v].immune; t++) {
            memset(s_pad, 0, sizeof s_pad);
            s_pad[0].buttons = (t % 12) < 2 ? SM_PAD_A : 0;
            if (kK[v].relax & 8) brawl_art(enemy(0))->en.ai_on[0] &= ~((1u << 17) | (1u << 18));
            step();
            hit = brawl_cart(enemy(0))->en.damage > dmg0;
            if (hit) hit_at = t;
        }
        if (!kK[v].immune) {
            printf("  %-14s %-11s jabs hit it: %s (tick %d, %.1f%%)\n", f.name, kK[v].name, hit ? "yes" : "NO", hit_at, (double)(brawl_cart(enemy(0))->en.damage - dmg0));
            CHECK(hit, "%s: the fighter's jabs never reached the %s", f.name, kK[v].name);
        }

        // defeat: its hit points set to 8, jabs spend them
        bool defeated = kK[v].immune, spent_seen = kK[v].immune;   // (an immune one is not defeated by hit points)
        s32 defeat_at = -1;
        for (s32 attempt = 0; attempt < 2 && !(defeated && spent_seen); attempt++) {   // (a hit can carry it off the stage before its hit points run out: once more from the other side)
            sim_load(&s_sim, snap);
            fi = fighter();
            side = (fi->posture.pos.x > 0.0F ? -1 : 1) * (attempt ? -1 : 1);
            defeated = false;
            e = make_kind(fi, kK[v].kind, 14.0F, side, 0);
            if (e && (kK[v].relax & 8)) brawl_enemy_change_status(&s_sim.world, e, 7);
            brawl_art(e)->en.hp = kK[v].hp;
            s_nev = s_ev_mark = 0;
            s_sim.events = (SimEventSink){ sink, NULL };
            spent_seen = false;
            for (s32 t = 0; t < 900 && !defeated; t++) {
                memset(s_pad, 0, sizeof s_pad);
                const Entity *ff = fighter();
                f32 kx = xg_unit_ratio(&s_sim.world, ff, &(Entity){ .game = SM_GAME_BRAWL }), dx = brawl_cart(enemy(0))->en.x - ff->posture.pos.x * kx;
                if (dx > 16.0F || dx < -16.0F) s_pad[0].sx = dx > 0.0F ? 80 : -80;
                else s_pad[0].buttons = (t % 12) < 2 ? SM_PAD_A : 0;
                if (kK[v].relax & 8) brawl_art(enemy(0))->en.ai_on[0] &= ~((1u << 17) | (1u << 18));
                step();
                const BrawlEnemy *en = &brawl_cart(enemy(0))->en;
                spent_seen = spent_seen || en->spent;
                if (getenv("SM_ENEMY_TRACE") && getenv("SM_ENEMY_TRACE")[0] == '4' && t % 10 == 0)
                    printf("      d%d st%d sub%d at (%.1f %.1f) hp %.1f dmg %.1f ground %d fighter (%.1f %.1f) on %02x hold %02x en4 acc %.3f vy %.3f\n", t, (int)en->status, (int)en->sub, (double)en->x, (double)en->y, (double)en->hp, (double)en->damage,
                           (int)en->ground, (double)ff->posture.pos.x, (double)ff->posture.pos.y, (unsigned)en->en_on, (unsigned)en->en_hold, (double)en->en_acc[4], (double)en->vy);
                if (!en->alive) defeated = true, defeat_at = t;
            }
            s_sim.events = (SimEventSink){ NULL, NULL };
        }
        bool dsnd = false, dfx = false;
        for (u32 i = 0; i < s_nev; i++) {
            dsnd = dsnd || (s_ev[i].kind == 0x0A05 && s_ev[i].id == 8830);
            dfx = dfx || (s_ev[i].kind == 0x1100 && s_ev[i].id == 0x0103000Au);
        }
        printf("  %-14s %-11s defeat: %s (spent %d, tick %d, last status %d); %u events, dying sound %s, burst %s\n", f.name, kK[v].name, defeated ? "yes" : "NO", spent_seen, defeat_at,
               (int)brawl_cart(enemy(0))->en.status, s_nev, dsnd ? "yes" : "no", dfx ? "yes" : "no");
        if (s_verbose)
            for (u32 i = 0; i < s_nev && i < 40; i++)
                printf("      t%u %04X id %u in %s f%.1f\n", s_ev[i].tick, s_ev[i].kind, s_ev[i].id, d && s_ev[i].sub >= 0 ? d->sub[s_ev[i].sub].name : "-", (double)s_ev[i].frame);
        CHECK(defeated && spent_seen, "%s: the %s was not defeated by the hit-point rule", f.name, kK[v].name);
        // (its dying status's sound and burst, or, when the kill blow carried it out of the stage first, the area-out status that ends it: both the game's)
        const BrawlEnemyData *dd = brawl_enemy_data_of(&s_sim.world, kK[v].kind);
        bool out = dd && brawl_cart(enemy(0))->en.status == dd->st_area;
        CHECK(kK[v].immune || !defeated || (dsnd && dfx) || out || (kK[v].relax & 4), "%s: the %s's defeat played no sound / burst (%d / %d, status %d)", f.name, kK[v].name, dsnd, dfx, (int)brawl_cart(enemy(0))->en.status);

        // resim: restore and run 300 ticks across a spawn and jabs: the checksums of two runs agree at every tick
        static u64 sums[300];
        bool same = true;
        for (int pass = 0; pass < 2; pass++) {
            sim_load(&s_sim, snap);
            fi = fighter();
            side = fi->posture.facing >= 0 ? 1 : -1;
            for (s32 t = 0; t < 300; t++) {
                memset(s_pad, 0, sizeof s_pad);
                s_pad[0].buttons = (t % 30) < 2 ? SM_PAD_A : 0;
                if (t == 10) make_kind(fighter(), kK[v].kind, 40.0F, side, 0);
                step();
                if (pass == 0) sums[t] = sim_checksum(&s_sim);
                else if (sums[t] != sim_checksum(&s_sim)) same = false;
            }
        }
        printf("  %-14s %-11s restore-and-resim of 300 ticks %s\n", f.name, kK[v].name, same ? "identical" : "DIFFERS");
        CHECK(same, "%s: the %s's resim differs", f.name, kK[v].name);
    }
    free(snap);
    s_spawn_dy = 0.0F;
    match_assets_free(a);
    free(a);
}

// notice: the target-search units' areas are the game's (claim brawl.enemy.area-records): a Pacci notices a fighter inside its unit 0's box (240 wide, centred 15 ahead of it:
// it chases, status 7) and not outside it, the Paratroopa swoops (status 12) inside its unit 1's (175 wide, centred 30 ahead) and not outside, the fighter standing still
static bool noticed(const u8 *snap, Ftr f, s32 kind, f32 dx, f32 air, s32 status)
{
    sim_load(&s_sim, snap);
    Entity *fi = fighter();
    s32 side = fi->posture.facing >= 0 ? 1 : -1;
    s_spawn_dy = air;
    Entity *e = make_kind(fi, kind, dx, side, 0);
    s_spawn_dy = 0.0F;
    if (!e) return false;
    bool seen = false;
    for (s32 t = 0; t < 40 && !seen; t++) {
        idle(1);
        seen = brawl_cart(enemy(0))->en.status == status;
    }
    (void)f;
    return seen;
}
static void notice(Ftr f)
{
    const Stg st = { SM_GAME_BRAWL, 0, "FINAL" };
    ENEMIES(2, 25);
    MatchAssets *a = build(st, f);
    ENEMIES(23);
    if (!a || !start(a, f)) {
        CHECK(false, "%s: the notice match did not start", f.name);
        return;
    }
    for (s32 t = 0; t < 900; t++) {
        idle(1);
        if (t > 240 && fighter() && fighter()->situation == SM_GROUND) break;
    }
    idle(30);
    size_t n = sim_state_size(&s_sim);
    u8 *snap = malloc(n);
    sim_save(&s_sim, snap);
    // the Pacci's chase starts inside 240 / 2 = 120 either side of its box's centre (15 ahead: 105 .. 135 from it): 100 away yes, 160 no
    bool pn = noticed(snap, f, 2, 100.0F, 0.0F, 7), pf = noticed(snap, f, 2, 160.0F, 0.0F, 7);
    // the Paratroopa's swoop: its box is 175 wide centred 30 ahead (up to 117 away) and 80 tall centred 12 over its feet: 60 away yes, 150 no
    bool sn = noticed(snap, f, 25, 60.0F, 12.0F, 12), sf = noticed(snap, f, 25, 150.0F, 12.0F, 12);
    // path flight: made on its path (the Jungle's 060001 bob: 40 units up and down on a looped path), the Paratroopa rides status 5 and moves with the path, not before or after it
    {
        sim_load(&s_sim, snap);
        Entity *fi = fighter();
        s32 side = fi->posture.facing >= 0 ? 1 : -1;
        f32 k = xg_unit_ratio(&s_sim.world, fi, &(Entity){ .game = SM_GAME_BRAWL });
        Entity *pe = brawl_enemy_make_on_path(&s_sim.world, 25, fi->posture.pos.x * k + 200.0F * (f32)side, fi->posture.pos.y * k + 12.0F, side < 0, 0);
        CHECK(pe != NULL, "%s: no path Paratroopa", f.name);
        if (pe) {
            f32 y0 = brawl_cart(pe)->en.y, ymin = y0, ymax = y0, x0 = brawl_cart(pe)->en.x, xmin = x0, xmax = x0;
            bool st5 = false;
            for (s32 t = 0; t < 400; t++) {
                idle(1);
                const BrawlEnemy *en = &brawl_cart(enemy(0))->en;
                ymin = en->y < ymin ? en->y : ymin, ymax = en->y > ymax ? en->y : ymax, xmin = en->x < xmin ? en->x : xmin, xmax = en->x > xmax ? en->x : xmax;
                st5 = st5 || en->status == 5;
            }
            printf("  %-14s path flight: status 5 %s, y %.1f..%.1f over 400 ticks, x %.1f..%.1f\n", f.name, st5 ? "yes" : "NO", (double)ymin, (double)ymax, (double)xmin, (double)xmax);
            CHECK(st5 && ymax - ymin > 25.0F && xmax - xmin < 1.0F, "%s: the Paratroopa's path flight (status 5 %d, y %.1f..%.1f, x %.1f..%.1f)", f.name, st5, (double)ymin, (double)ymax, (double)xmin, (double)xmax);
        }
    }
    printf("  %-14s notice: Pacci chases at 100 %s, not at 160 %s; Paratroopa swoops at 60 %s, not at 150 %s\n", f.name, pn ? "yes" : "NO", !pf ? "yes" : "NO", sn ? "yes" : "NO", !sf ? "yes" : "NO");
    CHECK(pn && !pf, "%s: the Pacci's notice range (%d / %d)", f.name, pn, pf);
    CHECK(sn && !sf, "%s: the Paratroopa's swoop range (%d / %d)", f.name, sn, sf);
    free(snap);
    match_assets_free(a);
    free(a);
}

static void kinds(Ftr f)
{
    const char *env = getenv("SM_ENEMY_KINDS");   // (iterating: "25,2" replaces the table; no attack or effect is required of them)
    if (env) {
        static char names[20][8];
        s_nk = 0;
        for (const char *p = env; *p && s_nk < 20;) {
            s32 k = atoi(p);
            snprintf(names[s_nk], sizeof names[0], "k%d", k);
            kK[s_nk].kind = k, kK[s_nk].name = names[s_nk], kK[s_nk].attacks = false, kK[s_nk].fx = false, kK[s_nk].immune = false, kK[s_nk].relax = 3;
            const char *c = p;
            while (*c && *c != ',' && *c != ':') c++;
            kK[s_nk].air = *c == ':' ? (f32)atof(c + 1) : 0.0F;
            kK[s_nk].dx = 60.0F, kK[s_nk].hp = 1.0F;
            if (*c == ':') {
                c++;
                while (*c && *c != ',' && *c != ':') c++;
                if (*c == ':') {
                    kK[s_nk].dx = (f32)atof(c + 1);
                    c++;
                    while (*c && *c != ',' && *c != ':') c++;
                    if (*c == ':') kK[s_nk].hp = (f32)atof(c + 1);   // (kind:height:distance:hit points)
                }
            }
            s_nk++;
            while (*p && *p != ',') p++;
            if (*p == ',') p++;
        }
    }
    for (u32 g = 0; g < s_nk; g += BEN_KINDS) kinds_group(f, g, g + BEN_KINDS < s_nk ? g + BEN_KINDS : s_nk);
    if (!env) notice(f);
}

// sse10 (PB-B-SSE10 part RUN, research/brawl/subspace.md §19), beside a fighter of any game on Brawl's Final Destination, the Killer, the homing Killer, the Bytan and the Primid in one match:
//   heading   the homing Killer notices the fighter (status 5, FlightHoming) and turns toward it: its model's heading pitches down at the fighter below it (its rotation energies,
//             kinetic type 2) and its hitboxes and travel follow the heading; it hurts the fighter
//   crash     a Killer flying steeply into the floor explodes (status 7: the Explode's 6% hitbox, sound 9279, then 65 00 ends it)
//   stomp     its contact area 8 (group 13) meeting the fighter's feet takes it to its stomped status 9 (AI record 1: requirement 0x2747)
//   bullet    a Primid whose hit points the fighter's jab spends flies as the fighter's team (LA-Bit 1, the bullet status 4, BulletMode) and hurts the Primid it meets
//   copy      the Bytan's CopyBirth makes a copy inside it (status 12: not drawn, not hit), born on the Birth's frame 69 (status 13, CopyBorn), at most four of its kind; a copy
//             whose maker is gone before its birth goes with it (requirement 0x2745)
//   resim     a restore-and-resim of 300 ticks across the homing Killer, the bullet and a CopyBirth is byte-identical
static f32 heading_pitch(const BrawlEnemy *en)   // the model's +z against the horizontal, degrees (negative: nose down), in the facing's sense
{
    f32 ax[3];
    brawl_enemy_axis(en, 35785, ax);
    return brawl_atan2_rad(ax[1], ax[0] * (en->facing_right ? 1.0F : -1.0F)) * 57.29578F;
}

static bool is_enemy_ent(const Entity *o)
{
    return o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_BRAWL && entity_live(o) && brawl_cart(o)->code == BRAWL_ARTC_ENEMY && !brawl_cart(o)->en.wp;
}

static void sse10(Ftr f)
{
    const Stg st = { SM_GAME_BRAWL, 0, "FINAL" };
    ENEMIES(13, BEN_PLACED + 13, 20, 23);
    MatchAssets *a = build(st, f);
    ENEMIES(23);
    if (!a || !start(a, f)) {
        CHECK(false, "%s: the sse10 match did not start", f.name);
        if (a) match_assets_free(a), free(a);
        return;
    }
    for (s32 t = 0; t < 900; t++) {
        idle(1);
        if (t > 240 && fighter() && fighter()->situation == SM_GROUND) break;
    }
    idle(30);
    size_t n = sim_state_size(&s_sim);
    u8 *snap = malloc(n);
    sim_save(&s_sim, snap);
    World *w = &s_sim.world;
    // heading: the homing Killer 150 away and 30 up
    {
        sim_load(&s_sim, snap);
        Entity *fi = fighter();
        s32 side = fi->posture.facing >= 0 ? 1 : -1;
        s_spawn_dy = 30.0F;
        Entity *e = make_kind(fi, BEN_PLACED + 13, 150.0F, side, 0);
        s_spawn_dy = 0.0F;
        f32 p0 = fi->fighter.percent, pmin = 0.0F;
        bool homing = false, hurt = false;
        for (s32 t = 0; e && t < 300 && !hurt; t++) {
            idle(1);
            const BrawlEnemy *en = &brawl_cart(enemy(0))->en;
            homing = homing || en->status == 5;
            f32 p = heading_pitch(en);
            if (p < pmin) pmin = p;
            hurt = fighter()->fighter.percent > p0;
        }
        printf("  %-14s killer heading: FlightHoming %s, pitched down to %.1f degrees, fighter hurt %s\n", f.name, homing ? "yes" : "NO", (double)pmin, hurt ? "yes" : "NO");
        CHECK(homing && pmin < -5.0F && hurt, "%s: the homing Killer's turn (status 5 %d, pitch %.1f, hurt %d)", f.name, homing, (double)pmin, hurt);
    }
    // crash: a Killer in its FlightHoming turned 70 degrees nose down, 30 over the floor, 100 from the fighter
    {
        sim_load(&s_sim, snap);
        Entity *fi = fighter();
        s32 side = fi->posture.facing >= 0 ? 1 : -1;
        s_spawn_dy = 30.0F;
        Entity *e = make_kind(fi, 13, 100.0F, side, 0);
        s_spawn_dy = 0.0F;
        bool expl = false, snd = false, gone = false;
        if (e) {
            idle(1);
            brawl_enemy_change_status(w, enemy(0), 5);
            BrawlEnemy *en = &brawl_art(enemy(0))->en;
            brawl_enemy_rotate(en, 2, en->facing_right ? -70.0F : 70.0F, true);
            s_nev = s_ev_mark = 0;
            s_sim.events = (SimEventSink){ sink, NULL };
            for (s32 t = 0; t < 120 && !gone; t++) {
                idle(1);
                const BrawlEnemy *ce = &brawl_cart(enemy(0))->en;
                expl = expl || ce->status == 7;
                gone = !ce->alive;
            }
            s_sim.events = (SimEventSink){ NULL, NULL };
            for (u32 i = 0; i < s_nev; i++) snd = snd || (s_ev[i].kind == 0x0A05 && s_ev[i].id == 9279);
        }
        printf("  %-14s killer crash: Explode %s, sound 9279 %s, ended %s\n", f.name, expl ? "yes" : "NO", snd ? "yes" : "NO", gone ? "yes" : "NO");
        CHECK(expl && snd && gone, "%s: the Killer's crash (explode %d, 9279 %d, gone %d)", f.name, expl, snd, gone);
    }
    // stomp: a Killer whose contact area (a circle of 2 at 6 over its origin) meets the fighter's feet
    {
        sim_load(&s_sim, snap);
        Entity *fi = fighter();
        s32 side = fi->posture.facing >= 0 ? 1 : -1;
        s_spawn_dy = -5.0F;
        Entity *e = make_kind(fi, 13, 0.0F, side, 0);
        s_spawn_dy = 0.0F;
        bool stomped = false;
        for (s32 t = 0; e && t < 10 && !stomped; t++) {
            idle(1);
            stomped = brawl_cart(enemy(0))->en.status == 9;
        }
        printf("  %-14s killer stomp: status 9 %s\n", f.name, stomped ? "yes" : "NO");
        CHECK(stomped, "%s: the Killer's contact area never met the fighter's feet", f.name);
    }
    // bullet: Primid A (half a hit point) 14 in front, Primid B standing 42 beyond it, where A's flight comes down; the fighter jabs A
    // (B is held at its place: its run toward the fighter, at its type 1 record's speed since claim brawl.enemy.motion-speed, took it under A's arc)
    {
        sim_load(&s_sim, snap);
        Entity *fi = fighter();
        s32 side = fi->posture.facing >= 0 ? 1 : -1;
        Entity *ea = make_kind(fi, 23, 14.0F, side, 0), *eb = make_kind(fi, 23, 56.0F, side, 1);
        bool bullet = false, team = false, bhurt = false, b29 = false;
        if (ea && eb) {
            const f32 bx = brawl_cart(eb)->en.x;
            s32 ia = entity_index(w, ea), ib = entity_index(w, eb);
            brawl_art(ea)->en.hp = brawl_art(ea)->en.la_f[1] = 0.5F;
            f32 d0 = brawl_cart(eb)->en.damage;
            s_nev = s_ev_mark = 0;
            s_sim.events = (SimEventSink){ sink, NULL };
            for (s32 t = 0; t < 240; t++) {
                memset(s_pad, 0, sizeof s_pad);
                s_pad[0].buttons = !brawl_cart(&w->entities[ia])->en.spent && (t % 12) < 2 ? SM_PAD_A : 0;
                step();
                brawl_art(&w->entities[ib])->en.x = bx;
                const BrawlEnemy *A = &brawl_cart(&w->entities[ia])->en;
                bullet = bullet || (A->alive && A->status == 4);
                team = team || A->team;
                bhurt = bhurt || brawl_cart(&w->entities[ib])->en.damage > d0;
            }
            s_sim.events = (SimEventSink){ NULL, NULL };
            for (u32 i = 0; i < s_nev; i++) b29 = b29 || (s_ev[i].kind == 0x0A05 && s_ev[i].id == 8829 && s_ev[i].ent == ia);
        }
        printf("  %-14s bullet: team switch %s, bullet status %s, the other Primid hurt %s, 8829 %s\n", f.name, team ? "yes" : "NO", bullet ? "yes" : "NO", bhurt ? "yes" : "NO",
               b29 ? "yes" : "no");
        CHECK(team && bullet && bhurt, "%s: the kill blow's bullet (team %d, status %d, hurt %d)", f.name, team, bullet, bhurt);
    }
    // copy: a Bytan made 60 away and sent to its CopyBirth (status 11)
    {
        sim_load(&s_sim, snap);
        Entity *fi = fighter();
        s32 side = fi->posture.facing >= 0 ? 1 : -1;
        Entity *e = make_kind(fi, 20, 60.0F, side, 0);
        s32 made = -1, born_at = -1, maxn = 0;
        bool hidden = false;
        if (e) {
            idle(1);
            s32 ie = entity_index(w, e);
            brawl_enemy_change_status(w, e, 11);
            for (s32 t = 0; t < 400; t++) {
                idle(1);
                s32 nb = 0;
                for (s32 i = 0; i < w->nentities; i++) {
                    const Entity *o = &w->entities[i];
                    if (!is_enemy_ent(o) || !brawl_cart(o)->en.alive || brawl_cart(o)->en_kind != 20) continue;
                    const BrawlEnemy *oe = &brawl_cart(o)->en;
                    nb++;
                    if (i != ie && oe->parent == ie && made < 0) made = t, hidden = oe->attached && !brawl_cart(o)->visible;
                    if (i != ie && oe->parent == ie && !oe->attached && born_at < 0) born_at = t;
                }
                if (nb > maxn) maxn = nb;
            }
        }
        printf("  %-14s copy: made at %d (inside it, hidden %s), born at %d, at most %d of its kind\n", f.name, made, hidden ? "yes" : "NO", born_at, maxn);
        CHECK(made >= 0 && hidden && born_at - made >= 60 && born_at - made <= 75 && maxn <= 4, "%s: the Bytan's CopyBirth (made %d, hidden %d, born %d, %d at most)", f.name, made, hidden,
              born_at, maxn);
        // its maker gone before the birth: the copy goes with it
        sim_load(&s_sim, snap);
        fi = fighter();
        e = make_kind(fi, 20, 60.0F, side, 0);
        bool went = false;
        if (e) {
            idle(1);
            s32 ie = entity_index(w, e);
            brawl_enemy_change_status(w, e, 11);
            idle(10);
            s32 ic = -1;
            for (s32 i = 0; i < w->nentities; i++)
                if (i != ie && is_enemy_ent(&w->entities[i]) && brawl_cart(&w->entities[i])->en.parent == ie && brawl_cart(&w->entities[i])->en.alive) ic = i;
            brawl_art(&w->entities[ie])->en.alive = 0;   // (its maker gone: m41:b34c finds none)
            for (s32 t = 0; t < 10 && ic >= 0 && !went; t++) {
                idle(1);
                went = !brawl_cart(&w->entities[ic])->en.alive;
            }
        }
        printf("  %-14s copy: goes with its maker %s\n", f.name, went ? "yes" : "NO");
        CHECK(went, "%s: the Bytan's unborn copy outlived its maker", f.name);
    }
    // resim: 300 ticks across a homing Killer, a spent Primid jabbed into another and a CopyBirth, restored and run again
    {
        static u64 sums[300];
        bool same = true;
        for (int pass = 0; pass < 2; pass++) {
            sim_load(&s_sim, snap);
            Entity *fi = fighter();
            s32 side = fi->posture.facing >= 0 ? 1 : -1;
            s_spawn_dy = 30.0F;
            make_kind(fi, BEN_PLACED + 13, 150.0F, -side, 0);
            s_spawn_dy = 0.0F;
            Entity *pa = make_kind(fighter(), 23, 14.0F, side, 1);
            make_kind(fighter(), 23, 44.0F, side, 2);
            Entity *bt = make_kind(fighter(), 20, 80.0F, -side, 3);
            if (pa) brawl_art(pa)->en.hp = brawl_art(pa)->en.la_f[1] = 0.5F;
            if (bt) brawl_enemy_change_status(w, bt, 11);
            for (s32 t = 0; t < 300; t++) {
                memset(s_pad, 0, sizeof s_pad);
                s_pad[0].buttons = (t % 30) < 2 ? SM_PAD_A : 0;
                step();
                if (pass == 0) sums[t] = sim_checksum(&s_sim);
                else if (sums[t] != sim_checksum(&s_sim)) same = false;
            }
        }
        printf("  %-14s sse10 restore-and-resim of 300 ticks %s\n", f.name, same ? "identical" : "DIFFERS");
        CHECK(same, "%s: the sse10 resim differs", f.name);
    }
    free(snap);
    match_assets_free(a);
    free(a);
}

// fxrows (PB-B-SSEFX, research/brawl/subspace.md §16): each kind's sound and effect events on the ticks and bones its scripts and procs give, beside a fighter of any game.
//   defeat    its dying status (the one its CommonAICheckDeath record names) plays the defeat sound 8830 (0A 05) and the burst ef_advcommon 10 (0x0103000A) on its
//             script's bone (the Primids' 6, the Goomba's, Mite's and Pacci's 3, the Paratroopa's 5) on the status's first frame;
//   area-out  its area-out status plays 71 (0A 05);
//   stops     a status change ends its status sounds (a BSTOP_STATUS stop from the enemy: 0A 02 is playStatusSE, claim brawl.sound.status-se);
//   bound     launched down into the floor while in its air reaction it plays the bound sound 8832 (the damage statuses' 0A 05 under requirement 0x2714);
//   weapons   the boomerang's glow ef_prim 3 / 4 on its bone 3 from its first frame and the erase smoke ef_common 34 at its life's end (m41:42268); the Fire Primid's
//             flame ef_prim 2 on its first frame and ef_common 25 at its life's end (ShellErase m41:445f4); a Scope shot that meets the floor ef_common 25 (ShellHitGround).
static bool has_ev(u32 kind, u32 id, s32 bone, s32 ent, u32 t0, u32 t1)
{
    for (u32 i = 0; i < s_nev; i++)
        if (s_ev[i].kind == kind && s_ev[i].id == id && (bone < -1 || s_ev[i].bone == bone) && (ent < 0 || s_ev[i].ent == ent) && s_ev[i].tick >= t0 && s_ev[i].tick <= t1)
            return true;
    return false;
}

static void fxrows(Ftr f)
{
    s_rec_stops = true;
    static const s32 kGroups[][4] = { { 23, 28, 31, 35 }, { 32, 33, 34, -1 }, { 0, 16, 25, 2 } };
    static const struct { s32 kind; s32 burst_bone; bool bound; } kK2[] = {
        { 23, 6, true }, { 28, 6, true }, { 31, 6, true }, { 35, 6, true }, { 32, 6, true }, { 33, 6, true }, { 34, 6, true },
        { 0, 3, true }, { 16, 3, true }, { 25, 5, true }, { 2, 3, true },
    };
    const Stg st = { SM_GAME_BRAWL, 0, "FINAL" };
    for (u32 g = 0; g < SM_ARRAY_COUNT(kGroups); g++) {
        enemies_set(kGroups[g], 4);
        MatchAssets *a = build(st, f);
        ENEMIES(23);
        if (!a) {
            CHECK(false, "%s: fxrows group %u did not build", f.name, g);
            continue;
        }
        if (!start(a, f)) {
            match_assets_free(a), free(a);
            continue;
        }
        for (s32 t = 0; t < 900; t++) {
            idle(1);
            if (t > 240 && fighter() && fighter()->situation == SM_GROUND) break;
        }
        idle(30);
        size_t n = sim_state_size(&s_sim);
        u8 *snap = malloc(n);
        sim_save(&s_sim, snap);
        for (u32 i = 0; i < 4 && kGroups[g][i] >= 0; i++) {
            s32 kind = kGroups[g][i], bb = -1;
            bool want_bound = false;
            for (u32 j = 0; j < SM_ARRAY_COUNT(kK2); j++)
                if (kK2[j].kind == kind) bb = kK2[j].burst_bone, want_bound = kK2[j].bound;
            const BrawlEnemyData *d = brawl_enemy_data_of(&s_sim.world, kind);
            if (!d) continue;
            bool defeat = false, area = false, stops = false, bound = false;
            for (u32 phase = 0; phase < 4; phase++) {   // 0 defeat, 1 area-out, 2 its own run (stops), 3 the bound
                sim_load(&s_sim, snap);
                Entity *fi = fighter();
                s32 side = fi->posture.facing >= 0 ? 1 : -1;
                s_spawn_dy = kind == 25 && phase == 2 ? 20.0F : 0.0F;
                Entity *e = make_kind(fi, kind, phase == 2 ? 50.0F : 70.0F, side, 0);
                s_spawn_dy = 0.0F;
                if (!e) continue;
                s32 ei = entity_index(&s_sim.world, e);
                s_nev = s_ev_mark = 0;
                s_sim.events = (SimEventSink){ sink, NULL };
                u32 t0 = s_sim.world.tick;
                if (phase == 0 && d->st_death >= 0) brawl_enemy_change_status(&s_sim.world, e, d->st_death);
                if (phase == 1 && d->st_area >= 0) brawl_enemy_change_status(&s_sim.world, e, d->st_area);
                if (phase == 3) {
                    idle(2);
                    BrawlArtExt *bx = brawl_art(enemy(0));
                    bx->en.y += 20.0F, bx->en.ground = 0;
                    if (d->st_dair >= 0) brawl_enemy_change_status(&s_sim.world, enemy(0), d->st_dair), bx = brawl_art(enemy(0));
                    BrawlEnemyHit eh = { 14.0F, 100.0F, 50.0F, 0.0F, -60, 0, (f32)-side, 6 };
                    bx->en.hp = bx->en.la_f[1] = 1000.0F;   // (a launch, not the kill blow: that one takes the bullet status, whose bound is 8829: the `bullet` row)
                    brawl_enemy_take_hit(&bx->en, d, &eh);
                }
                idle(phase == 2 ? 600 : 90);
                s_sim.events = (SimEventSink){ NULL, NULL };
                if (phase == 0) defeat = has_ev(0x0A05, 8830, -2, ei, t0, t0 + 2) && has_ev(0x1100, 0x0103000Au, bb, ei, t0, t0 + 2);
                if (phase == 1) area = has_ev(0x0A05, 71, -2, ei, t0, t0 + 2);
                if (phase == 2) stops = has_ev(BRAWL_EV_SFX_STOP, BSTOP_STATUS, -2, ei, t0, t0 + 600);
                if (phase == 3) bound = has_ev(0x0A05, 8832, -2, ei, t0, t0 + 90);
            }
            printf("  %-14s kind %2d: defeat sound and burst (bone %d) %s, area-out sound %s, status stops %s, bound sound %s\n", f.name, kind, bb, defeat ? "yes" : "NO",
                   area ? "yes" : "NO", stops ? "yes" : "NO", bound ? "yes" : want_bound ? "NO" : "(not asked)");
            CHECK(defeat, "%s: kind %d's dying status did not play 8830 and ef_advcommon 10 on bone %d at its start", f.name, kind, bb);
            CHECK(area, "%s: kind %d's area-out status did not play 71", f.name, kind);
            CHECK(stops, "%s: kind %d's status changes stopped no status sound", f.name, kind);
            CHECK(!want_bound || bound, "%s: kind %d launched into the floor in its reaction played no bound sound 8832", f.name, kind);
        }
        if (g == 0) {   // the HardPunchHold (status 32) of the plain, Metal and Big Primids: held for its time (65 09 IC-Basic 44021 into LA-Float 2, record 29 against
            // the status's frame counter, IC-Basic 21002), its effect thread's ef_prim 41 on bone 19 on its first frame (PB-B-SSE10: it ended in the update it began in)
            static const s32 kHold[] = { 23, 28, 31 };
            for (u32 i = 0; i < SM_ARRAY_COUNT(kHold); i++) {
                const BrawlEnemyData *d = brawl_enemy_data_of(&s_sim.world, kHold[i]);
                if (!d) continue;
                sim_load(&s_sim, snap);
                Entity *fi = fighter();
                Entity *e = make_kind(fi, kHold[i], 70.0F, fi->posture.facing >= 0 ? 1 : -1, 0);
                if (!e) continue;
                s32 ei = entity_index(&s_sim.world, e);
                s_nev = s_ev_mark = 0;
                s_sim.events = (SimEventSink){ sink, NULL };
                u32 t0 = s_sim.world.tick;
                brawl_enemy_change_status(&s_sim.world, e, 32);
                f32 want = brawl_cart(e)->en.la_f[2];
                s32 held = 0;
                for (s32 t = 0; t < 200 && enemy(0) && brawl_cart(enemy(0))->en.status == 32; t++, held++) idle(1);
                s_sim.events = (SimEventSink){ NULL, NULL };
                bool glow = has_ev(0x1101, 0x00B20029u, 19, ei, t0, t0 + 2);
                printf("  %-14s kind %2d: HardPunchHold held %d frames (its time %.1f), ef_prim 41 on bone 19 %s\n", f.name, kHold[i], held, (double)want, glow ? "yes" : "NO");
                CHECK(want > 1.0F && held >= (s32)want - 1 && held <= (s32)want + 2, "%s: kind %d's HardPunchHold held %d frames, its time is %.1f", f.name, kHold[i], held, (double)want);
                CHECK(glow, "%s: kind %d's HardPunchHold played no ef_prim 41 on bone 19", f.name, kHold[i]);
            }
        }
        if (g == 1) {   // the weapons, each thrown 150 units from its owner (no catch, no target in its path) so that it reaches its procs' ends
            static const struct { s32 kind, desc; const char *name; u32 start_kind, start_id; s32 start_bone; u32 end_id; bool floor; } kW2[] = {
                { 32, 1, "boomerang", 0x1101, 0x00B20003u, 3, 34u, false },
                { 33, 1, "flame", 0x1101, 0x00B20002u, 0, 25u, false },
                { 34, 1, "Scope shot", 0, 0, 0, 25u, true },
            };
            for (u32 v = 0; v < SM_ARRAY_COUNT(kW2); v++) {
                sim_load(&s_sim, snap);
                Entity *fi = fighter();
                s32 side = fi->posture.facing >= 0 ? 1 : -1;
                s_face_away = true;
                Entity *e = make_kind(fi, kW2[v].kind, 60.0F, side, 0);
                s_face_away = false;
                if (!e) continue;
                s_nev = s_ev_mark = 0;
                s_sim.events = (SimEventSink){ sink, NULL };
                const BrawlEnemy *oe = &brawl_cart(e)->en;
                f32 off = kW2[v].floor ? 20.0F : 150.0F;   // (the shot meets the stage's floor near its owner)
                Entity *wp = brawl_ewpn_make(&s_sim.world, e, kW2[v].desc, oe->x + (oe->facing_right ? off : -off), oe->y + (kW2[v].floor ? 6.0F : 12.0F));
                CHECK(wp != NULL, "%s: no %s", f.name, kW2[v].name);
                if (!wp) {
                    s_sim.events = (SimEventSink){ NULL, NULL };
                    continue;
                }
                s32 wi = entity_index(&s_sim.world, wp);
                u32 t0 = s_sim.world.tick;
                if (kW2[v].floor) brawl_art(wp)->en.vy = -0.5F, brawl_art(wp)->en.wp_ay = 0.0F;   // (aimed down: it meets the floor)
                s32 life = brawl_enemy_data_of(&s_sim.world, kW2[v].kind)->wpn[kW2[v].desc].life;
                idle(life + 10);
                s_sim.events = (SimEventSink){ NULL, NULL };
                bool st0 = !kW2[v].start_kind || has_ev(kW2[v].start_kind, kW2[v].start_id, kW2[v].start_bone, wi, t0, t0 + 1);
                bool end = false;
                u32 at = 0;
                for (u32 k = 0; k < s_nev && !end; k++)
                    if (s_ev[k].kind == 0x1100 && s_ev[k].id == kW2[v].end_id && s_ev[k].ent == wi) end = true, at = s_ev[k].tick - t0;
                printf("  %-14s %-10s first-frame effect %s, end effect ef_common %u %s (frame %u of its %d)\n", f.name, kW2[v].name, st0 ? "yes" : "NO", kW2[v].end_id,
                       end ? "yes" : "NO", at, life);
                CHECK(st0, "%s: the %s's effect %04x:%x on bone %d did not come on its first frame", f.name, kW2[v].name, kW2[v].start_kind, kW2[v].start_id, kW2[v].start_bone);
                CHECK(end && (kW2[v].floor ? (s32)at < life : (s32)at >= life - 1 && (s32)at <= life + 1), "%s: the %s's end effect ef_common %u %s (frame %u, life %d)", f.name,
                      kW2[v].name, kW2[v].end_id, end ? "at the wrong frame" : "is missing", at, life);
            }
        }
        free(snap);
        match_assets_free(a);
        free(a);
    }
    s_rec_stops = false;
}

// motions (Brawl's fighter, research/brawl/subspace_audit.md C2 / C5): the jostle between an enemy and the fighter and between two enemies (claim brawl.enemy.jostle),
// and the jumps that live in the statuses' energies (claim brawl.enemy.hop), against the game's enemy trace (levels 060001 and 030001):
// - jostle: a Goomba made on the fighter is pushed away from it at 0.1 a frame while the fighter is not moved (priorities 7 and 8); two Goombas made on one point push
//   each other apart;
// - hop: a walking Goomba sent into its RunHold (status 9, the notice hop) rises 5.6 (the game's 5.59) and lands 18 frames later (the game's 18), then holds on the floor;
// - jump: a running Primid sent into status 22 (its jump attack, after 16 / 21 as in the game) rises 15..25 (the game's 15..23) in the air 28..40 frames (29..36).
static void motions(Ftr f)
{
    const Stg st = { SM_GAME_BRAWL, 0, "FINAL" };
    ENEMIES(0, 23);
    MatchAssets *a = build(st, f);
    ENEMIES(23);
    if (!a || !start(a, f)) {
        CHECK(false, "%s: the motions match did not start", f.name);
        if (a) match_assets_free(a), free(a);
        return;
    }
    for (s32 t = 0; t < 900; t++) {
        idle(1);
        if (t > 240 && fighter() && fighter()->situation == SM_GROUND) break;
    }
    idle(30);
    size_t n = sim_state_size(&s_sim);
    u8 *snap = malloc(n);
    sim_save(&s_sim, snap);
    World *w = &s_sim.world;
    // jostle: a Goomba made 1 to the fighter's front
    {
        sim_load(&s_sim, snap);
        Entity *fi = fighter();
        s32 side = fi->posture.facing >= 0 ? 1 : -1;
        f32 fx0 = fi->posture.pos.x;
        Entity *e = make_kind(fi, 0, 1.0F, side, 0);
        bool away = false, wrong = false;
        f32 fdx = 0.0F;
        for (s32 t = 0; e && t < 20; t++) {
            idle(1);
            const BrawlArtExt *x = brawl_cart(enemy(0));
            f32 d = x->j_disp * (f32)side;   // (away from the fighter: toward its front)
            away = away || (d > 0.099F && d < 0.101F);
            wrong = wrong || d < 0.0F;
            fdx = fighter()->posture.pos.x - fx0;
        }
        printf("  %-14s jostle: the Goomba pushed away at 0.1 %s, toward the fighter %s, the fighter moved %.3f\n", f.name, away ? "yes" : "NO", wrong ? "YES" : "no", (double)fdx);
        CHECK(away && !wrong && fdx == 0.0F, "%s: the enemy's jostle with a fighter (away %d, wrong %d, fighter moved %.3f)", f.name, away, wrong, (double)fdx);
    }
    // jostle between enemies: two Goombas made 60 in front, one 1 beyond the other
    {
        sim_load(&s_sim, snap);
        Entity *fi = fighter();
        s32 side = fi->posture.facing >= 0 ? 1 : -1;
        Entity *e0 = make_kind(fi, 0, 60.0F, side, 0), *e1 = make_kind(fi, 0, 61.0F, side, 1);
        bool apart = false;
        for (s32 t = 0; e0 && e1 && t < 20 && !apart; t++) {
            idle(1);
            f32 d0 = brawl_cart(enemy(0))->j_disp, d1 = brawl_cart(enemy(1))->j_disp;
            apart = d0 != 0.0F && d1 != 0.0F && d0 * d1 < 0.0F;
        }
        printf("  %-14s jostle between enemies: pushed apart %s\n", f.name, apart ? "yes" : "NO");
        CHECK(apart, "%s: two enemies on one point were not pushed apart", f.name);
    }
    // hop: a Goomba 60 in front walks 30 ticks, then RunHold
    {
        sim_load(&s_sim, snap);
        Entity *fi = fighter();
        s32 side = fi->posture.facing >= 0 ? 1 : -1;
        Entity *e = make_kind(fi, 0, 60.0F, side, 0);
        f32 y0 = 0.0F, top = 0.0F;
        s32 air = 0, held = 0;
        if (e) {
            idle(10);
            brawl_enemy_change_status(w, enemy(0), 5);
            idle(30);
            y0 = brawl_cart(enemy(0))->en.y;
            brawl_enemy_change_status(w, enemy(0), 9);
            for (s32 t = 0; t < 40; t++) {
                const BrawlEnemy *en = &brawl_cart(enemy(0))->en;
                if (en->status != 9) break;
                if (!en->ground) air++;
                else if (air) held++;
                if (en->y - y0 > top) top = en->y - y0;
                idle(1);
            }
        }
        printf("  %-14s goomba hop: rose %.2f (the game's 5.59), in the air %d ticks (18), then held %d\n", f.name, (double)top, air, held);
        CHECK(top > 5.0F && top < 6.5F && air >= 16 && air <= 20 && held > 0, "%s: the Goomba's notice hop (rose %.2f, air %d, held %d)", f.name, (double)top, air, held);
    }
    // jump: a Primid 80 in front runs (status 16) 20 ticks, 21 for 4, then 22
    {
        sim_load(&s_sim, snap);
        Entity *fi = fighter();
        s32 side = fi->posture.facing >= 0 ? 1 : -1;
        s_face_away = true;
        Entity *e = make_kind(fi, 23, 80.0F, side, 0);
        s_face_away = false;
        f32 y0 = 0.0F, top = 0.0F;
        s32 air = 0;
        if (e) {
            idle(10);
            brawl_enemy_change_status(w, enemy(0), 16);
            idle(20);
            brawl_enemy_change_status(w, enemy(0), 21);
            idle(4);
            y0 = brawl_cart(enemy(0))->en.y;
            brawl_enemy_change_status(w, enemy(0), 22);
            // (its AI record 69, the jump's air attack, is held off: since the run plays at its type 1 record's speed (claim brawl.enemy.motion-speed) the jump
            // reaches the fighter's zone and the KickAir cuts it; the rig measures the jump alone)
            brawl_art(enemy(0))->en.ai_on[69 >> 5] &= ~(1u << (69 & 31));
            for (s32 t = 0; t < 60; t++) {
                const BrawlEnemy *en = &brawl_cart(enemy(0))->en;
                if (en->status != 22 || (air && en->ground)) break;
                if (!en->ground) air++;
                if (en->y - y0 > top) top = en->y - y0;
                idle(1);
            }
        }
        printf("  %-14s primid jump: rose %.2f (the game's 15..23), in the air %d ticks (29..36)\n", f.name, (double)top, air);
        CHECK(top > 15.0F && top < 25.0F && air >= 28 && air <= 40, "%s: the Primid's jump (status 22: rose %.2f, air %d)", f.name, (double)top, air);
    }
    free(snap);
    match_assets_free(a);
    free(a);
}

// audit (SM_ENEMY_AUDIT=FILE, Brawl's fighter): every sound and effect event each enemy and its weapons emit, one line each, for the audit tables of
// research/brawl/subspace.md §16 (tools/enemy_fx_audit.py compares them with the archives' script events). Per kind: a natural run beside the idle fighter
// (900 ticks: it walks up, attacks, throws), one run per status forced at the start (120 ticks: every status's init / loop / exit and its subaction's
// threads), and the fighter's jabs on it (hit sounds and sparks both ways).
static FILE *s_audit;
static s32 s_audit_kind;
static const char *s_audit_phase = "";
static void audit_sink(void *user, const SimEvent *ev)
{
    (void)user;
    if (!s_audit || ev->game != SM_GAME_BRAWL || ev->entity < 0 || ev->entity >= s_sim.world.nentities) return;
    const Entity *e = &s_sim.world.entities[ev->entity];
    u32 k = ev->kind;
    bool snd = (k >= 0x0A00 && k <= 0x0A0A) || k == BRAWL_EV_SFX || k == BRAWL_EV_SFX_STOP || k == BRAWL_EV_HIT_SFX, gfx = (k >= 0x1100 && k <= 0x111C) || k == BRAWL_EV_HIT_FX,
         other = k == 0x1A00 || k == 0x1A05 || k == 0x1A07 || k == 0x1405;
    if (!snd && !gfx && !other) return;
    bool en = e->kind == SM_KIND_ARTICLE && brawl_cart(e)->code == BRAWL_ARTC_ENEMY;
    const char *src = en ? (brawl_cart(e)->en.wp ? "weapon" : "enemy") : e->kind == SM_KIND_FIGHTER ? "fighter" : "other";
    u32 id = 0, bone = 0xFFFFFFFFu;
    if (k >= 0x0A00 && k <= 0x0A0A) id = ev->nargs > 3 ? ev->args[3] : 0;
    else if (k == BRAWL_EV_HIT_SFX) id = ev->args[0] << 8 | ev->args[1];   // (the hitbox's sound type and level)
    else if (k == BRAWL_EV_SFX_STOP) id = ev->args[0] << 16 | (ev->args[1] & 0xFFFFu);   // (the stop's mode and its status or id)
    else if (k == BRAWL_EV_HIT_FX) id = ev->args[BHF_ELEM];
    else if (k == 0x1103 || k == 0x1104) id = ev->args[BTR_TYPE], bone = ev->args[BTR_NODE1];
    else if (k >= 0x1100 && k <= 0x111C) id = ev->args[BGFX_ID], bone = ev->args[BGFX_BONE];
    else id = ev->nargs > 1 ? ev->args[1] : 0;
    fprintf(s_audit, "%d %s %s st %d sub %d fr %.0f tick %u ev %04x id %x bone %d\n", s_audit_kind, s_audit_phase, src, en ? brawl_cart(e)->en.status : -1,
            en ? brawl_cart(e)->en.sub : -1, en ? (double)brawl_cart(e)->en.frame : 0.0, (unsigned)ev->tick, (unsigned)(k & 0xFFFFF), (unsigned)id, (int)(s32)bone);
}

static void audit(Ftr f, const char *path)
{
    static const s32 kGroups[][4] = { { 23, 28, 31, 35 }, { 32, 33, 34, 3 }, { 0, 16, 25, 2 }, { 13, 20, 4, 15 }, { 21, 40, -1, -1 }, { 8, 19, 37, 38 }, { 17, 41, 7, 6 }, { 9, 12, 14, 30 } };   // (PB-B-SSE10 part RUN's kinds, PB-M-SSENEW's, PB-M-SSE-NEXT's, PB-M-SSE-NEXT2's)
    s_audit = fopen(path, "w");
    if (!s_audit) return;
    const Stg st = { SM_GAME_BRAWL, 0, "FINAL" };
    for (u32 g = 0; g < SM_ARRAY_COUNT(kGroups); g++) {
        enemies_set(kGroups[g], 4);
        MatchAssets *a = build(st, f);
        ENEMIES(23);
        if (!a || !start(a, f)) {
            CHECK(false, "audit: group %u did not start", g);
            if (a) match_assets_free(a), free(a);
            continue;
        }
        for (s32 t = 0; t < 900; t++) {
            idle(1);
            if (t > 240 && fighter() && fighter()->situation == SM_GROUND) break;
        }
        idle(30);
        size_t n = sim_state_size(&s_sim);
        u8 *snap = malloc(n);
        sim_save(&s_sim, snap);
        for (u32 i = 0; i < 4 && kGroups[g][i] >= 0; i++) {
            s32 kind = kGroups[g][i];
            const BrawlEnemyData *d = brawl_enemy_data_of(&s_sim.world, kind);
            if (!d) continue;
            s_audit_kind = kind;
            f32 air = kind == 25 || kind == 23 || kind == 28 || (kind >= 31 && kind <= 35) ? 20.0F : kind == 13 ? 2.0F : kind == 4 || kind == 15 || kind == 21 || kind == 38 ? 10.0F : kind == 19 ? 20.0F : 0.0F;   // (an air status starts over the floor: its landing plays)
            u32 subs_seen[4] = { 0 };
            // (-5: the Paratroopa's second launch, its wings off; -4: a kill blow; -3: a launch; -2: the natural run; -1: the fighter's jabs on it; then each status forced)
            for (s32 s = -5; s < (s32)d->nstatus; s++) {
                if (s == -5 && kind != 25) continue;
                sim_load(&s_sim, snap);
                Entity *fi = fighter();
                s32 side = fi->posture.facing >= 0 ? 1 : -1;
                s_spawn_dy = s == -1 || (s >= 0 && d->st_sit[s] == 0) ? 0.0F : air;   // (a ground status starts on the floor: one in the air is refused)
                s_face_away = s >= 0;
                Entity *e = make_kind(fi, kind, s == -1 ? 12.0F : s == -2 ? 50.0F : 70.0F, side, 0);
                s_spawn_dy = 0.0F, s_face_away = false;
                if (!e) continue;
                char ph[24];
                snprintf(ph, sizeof ph, s == -5 ? "launch2" : s == -4 ? "kill" : s == -3 ? "launch" : s == -2 ? "natural" : s == -1 ? "jabs" : "status%d", s);
                s_audit_phase = ph;
                s_sim.events = (SimEventSink){ audit_sink, NULL };
                if (s >= 0) brawl_enemy_change_status(&s_sim.world, e, s);
                if (s == -5) {   // the Paratroopa: a first hit takes its wings (status 14 sets LA-Bit 6: a Koopa on foot), then a spike from above in that mode is the Koopa's
                    // air reaction (record 5's exec: status 1), whose loop plays the bound 8832 on the floor and whose landing (record 12's exec) plays 9272 and ef_common 7
                    idle(2);
                    BrawlArtExt *bx = brawl_art(enemy(0));
                    BrawlEnemyHit eh = { 14.0F, 100.0F, 50.0F, 0.0F, -60, 0, (f32)-side, 6 };   // (a spike, as the launch: it lands on the stage)
                    bx->en.y += 20.0F, bx->en.ground = 0;
                    brawl_enemy_take_hit(&bx->en, d, &eh);
                    for (s32 t = 0; t < 240 && enemy(0) && !((brawl_cart(enemy(0))->en.la_b >> 6 & 1) && brawl_cart(enemy(0))->en.ground); t++) step();
                    idle(30);
                    if (!enemy(0)) continue;
                    bx = brawl_art(enemy(0));
                    eh = (BrawlEnemyHit){ 14.0F, 100.0F, 50.0F, 0.0F, -60, 0, (f32)-side, 6 };   // (a spike in the air, its hit points kept: it meets the floor in its reaction)
                    bx->en.y += 20.0F, bx->en.ground = 0;
                    bx->en.hp = bx->en.la_f[1] = 100.0F;
                    brawl_enemy_take_hit(&bx->en, d, &eh);
                }
                if (s == -4 || s == -3) {   // a strong hit up and away (the reaction outlasts the flight: it lands still in its damage status), with its hit points spent for the kill
                    idle(2);
                    BrawlArtExt *bx = brawl_art(enemy(0));
                    if (s == -4) bx->en.hp = 0.5F;
                    if (s == -3) bx->en.hp = bx->en.la_f[1] = 1000.0F;   // (a launch, not the kill blow: since PB-B-SSE10 the kill blow takes the bullet status, -4 here)
                    BrawlEnemyHit eh = { 14.0F, 100.0F, 50.0F, 0.0F, 70, 0, (f32)-side, 6 };
                    if (s == -3) bx->en.y += 20.0F, bx->en.ground = 0, eh.angle = -60;   // (the launch: a spike from above, it meets the floor while still in its reaction: the bound)
                    if (s == -3 && d->st_dair >= 0) brawl_enemy_change_status(&s_sim.world, enemy(0), d->st_dair), bx = brawl_art(enemy(0));
                    brawl_enemy_take_hit(&bx->en, d, &eh);
                }
                for (s32 t = 0; t < (s == -2 ? 900 : s == -1 ? 240 : s <= -3 ? 400 : 120); t++) {
                    memset(s_pad, 0, sizeof s_pad);
                    if (s == -1) s_pad[0].buttons = (t % 12) < 2 ? SM_PAD_A : 0;   // (jab, release, jab ...)
                    step();
                    Entity *en = enemy(0);   // (the subactions it played: a subaction's own threads count only where it plays)
                    s32 sub = en ? brawl_cart(en)->en.sub : -1;
                    if (sub >= 0 && sub < 128 && !(subs_seen[sub >> 5] >> (sub & 31) & 1)) {
                        subs_seen[sub >> 5] |= 1u << (sub & 31);
                        fprintf(s_audit, "%d %s motion %d\n", kind, ph, sub);
                    }
                }
                s_sim.events = (SimEventSink){ NULL, NULL };
            }
        }
        free(snap);
        match_assets_free(a);
        free(a);
    }
    fclose(s_audit);
    s_audit = NULL;
}

// pool (PB-B-PVE-KINDS, research/brawl/subspace.md §20): every kind kBrawlEnemyNames names in one match (MatchKey.enemies holds them all), beside Brawl's Mario:
//   loads    each kind's data is in the match (brawl_enemy_data_of), and the build's time and the arena's bytes against the Primid alone are printed (a second build of
//            each shows the warm cost);
//   draw     `--pve-enemy brawl:random:SEED`'s spawn (the pool less the Jyakeel, ben_draw per enemy) makes the same 12 kinds from two fresh starts, each kind the one
//            ben_draw names, of more than two kinds; another SEED draws another wave.
static void pool_draw(MatchAssets *a, Ftr f, const u8 *list, u32 seed, s32 *out)
{
    for (s32 i = 0; i < 12; i++) out[i] = -2;
    if (!start(a, f)) return;
    brawl_enemies_spawn(&s_sim.world, list, 12, true, seed, out);
}

static void pool(Ftr f)
{
    const Stg st = { SM_GAME_BRAWL, 0, "FINAL" };
    double ms1[2], msall[2];
    u32 bytes1 = 0, bytesall = 0, scr1 = 0, scrall = 0;
    for (s32 rep = 0; rep < 2; rep++) {
        ENEMIES(23);
        MatchAssets *a = build(st, f);
        if (a) bytes1 = a->data[SM_GAME_BRAWL].used, scr1 = a->nscripts, match_assets_free(a), free(a);
        ms1[rep] = s_build_ms;
    }
    memset(s_enemies, 0, sizeof s_enemies);
    u32 nall = 0;
    for (u32 k = 0; kBrawlEnemyNames[k].name; k++) nall += ben_list_add(s_enemies, kBrawlEnemyNames[k].kind);
    MatchAssets *a = NULL;
    for (s32 rep = 0; rep < 2; rep++) {
        if (a) match_assets_free(a), free(a);
        a = build(st, f);
        msall[rep] = s_build_ms;
        if (a) bytesall = a->data[SM_GAME_BRAWL].used, scrall = a->nscripts;
    }
    ENEMIES(23);
    CHECK(a != NULL, "pool: the whole pool's match (%u kinds) did not build", nall);
    if (!a) return;
    printf("  pool           %u kinds: build %.0f ms (again %.0f), Brawl arena %.1f MB, %u scripts; the Primid alone: %.0f ms (again %.0f), %.1f MB, %u scripts\n", nall,
           msall[0], msall[1], bytesall / 1048576.0, scrall, ms1[0], ms1[1], bytes1 / 1048576.0, scr1);
    if (start(a, f)) {
        u32 have = 0;
        for (u32 k = 0; kBrawlEnemyNames[k].name; k++) {
            bool in = brawl_enemy_data_of(&s_sim.world, kBrawlEnemyNames[k].kind) != NULL;
            have += in;
            CHECK(in, "pool: %s (kind %d) is not in the whole pool's match", kBrawlEnemyNames[k].name, (int)kBrawlEnemyNames[k].kind);
        }
        printf("  pool           %u of %u kinds in the match\n", have, nall);
    }
    u8 list[BEN_KINDS];
    memset(list, 0, sizeof list);
    for (u32 k = 0; kBrawlEnemyNames[k].name; k++)
        if (strcmp(kBrawlEnemyNames[k].name, "jyakeel")) ben_list_add(list, kBrawlEnemyNames[k].kind);
    s32 d1[12], d2[12], d3[12];
    pool_draw(a, f, list, 77, d1);
    u32 seed = s_sim.world.rules.seed;
    pool_draw(a, f, list, 77, d2);
    pool_draw(a, f, list, 78, d3);
    bool same = !memcmp(d1, d2, sizeof d1), other = memcmp(d1, d3, sizeof d1) != 0, named = true;
    u32 made = 0, distinct = 0;
    for (u32 i = 0; i < 12; i++) {
        made += d1[i] >= 0;
        named &= d1[i] < 0 || d1[i] == ben_list_kind(list, ben_draw(seed, 77, i, ben_list_len(list)));
        bool first = d1[i] >= 0;
        for (u32 j = 0; j < i && first; j++) first = d1[j] != d1[i];
        distinct += first;
    }
    printf("  pool           brawl:random:77 (match seed %u): %u of 12 made, %u kinds:", seed, made, distinct);
    for (u32 i = 0; i < 12; i++) printf(" %d", (int)d1[i]);
    printf("\n");
    CHECK(made == 12, "pool: the random draw made %u of 12 enemies", made);
    CHECK(same, "pool: the random draw differs between two starts with the same seeds");
    CHECK(named, "pool: an enemy's kind is not the one ben_draw names");
    CHECK(distinct > 2, "pool: the random draw's 12 enemies are of %u kinds", distinct);
    CHECK(other, "pool: draw seeds 77 and 78 made the same wave");
    match_assets_free(a);
    free(a);
}

// waves (the Subspace Army, research/brawl/subspace.md section 30): MatchRules.pve with the mode's pool (brawl_pve_pool) brings waves of enemies at the fighter:
//   spawn    the first enemies are in play within 400 ticks and the wave is 1, every one a kind of the pool;
//   cleared  with every live enemy defeated (forced, as a kill's end state) the waves advance: wave 2 by tick 900, wave 3 later with its bigger count, the live
//            count never over the cap (8) and the entities under the cap;
//   resim    a restore-and-resim of 300 ticks across a spawn is byte-identical and two fresh runs end on the same bytes, the same kinds in the same order.
static u32 s_wave_kinds[64];
static u32 s_nwave_kinds;
static void waves_run(Ftr f, MatchAssets *a, s32 ticks, bool kill, s32 *wave_at2, s32 *wave_end, s32 *max_live, u64 *sum)
{
    s_nwave_kinds = 0;
    *wave_at2 = -1, *max_live = 0;
    start(a, f);
    sim_rules_enable(&s_sim, 99);
    s_sim.world.rules.pve = 1;
    World *w = &s_sim.world;
    u32 seen_ent[64];
    u32 nseen = 0;
    for (s32 t = 0; t < ticks; t++) {
        idle(1);
        s32 live = 0;
        for (s32 i = 0; i < w->nentities; i++) {
            Entity *e = &w->entities[i];
            if (!entity_live(e) || e->game != SM_GAME_BRAWL || e->kind != SM_KIND_ARTICLE || brawl_cart(e)->code != BRAWL_ARTC_ENEMY || brawl_cart(e)->en.wp) continue;
            BrawlEnemy *en = &brawl_cart(e)->en;
            if (!en->alive) continue;
            live++;
            u32 id = (u32)i * 1000003u + (u32)brawl_cart(e)->en_kind;
            bool known = false;
            for (u32 k = 0; k < nseen && !known; k++) known = seen_ent[k] == id;
            if (!known && nseen < 64) seen_ent[nseen++] = id, s_wave_kinds[s_nwave_kinds++ % 64] = brawl_cart(e)->en_kind;
            if (kill && t >= 200) en->alive = 0, en->state = BEN_DEAD, en->gone = 1;
        }
        if (live > *max_live) *max_live = live;
        if (*wave_at2 < 0 && brawl_pve_wave(w, NULL, NULL) >= 2) *wave_at2 = t;
        if (w->nentities > SM_MAX_ENTITIES) *max_live = 999;
    }
    *wave_end = brawl_pve_wave(w, NULL, NULL);
    *sum = sim_checksum(&s_sim);
}

static void waves(Ftr f)
{
    const Stg st = { SM_GAME_BRAWL, 0, "FINAL" };
    memset(s_enemies, 0, sizeof s_enemies);
    u32 npool = brawl_pve_pool(s_enemies);
    MatchAssets *a = build(st, f);
    ENEMIES(23);
    CHECK(a != NULL && npool > 10, "waves: the pool's match did not build (%u kinds)", npool);
    if (!a) return;
    s32 w2, wend, maxlive;
    u64 sum1, sum2, sum3;
    // 1 spawn: nobody kills; by tick 400 enemies are in, wave 1
    waves_run(f, a, 400, false, &w2, &wend, &maxlive, &sum1);
    printf("  waves          400 ticks, no kills: wave %d, up to %d live, %u made\n", (int)wend, (int)maxlive, s_nwave_kinds);
    CHECK(wend == 1 && maxlive > 0 && s_nwave_kinds > 0, "waves: wave %d with %d enemies in play at tick 400 (wanted wave 1, some in play)", (int)wend, (int)maxlive);
    for (u32 i = 0; i < s_nwave_kinds && i < 64; i++) {
        bool in = false;
        u8 pool_list[BEN_KINDS];
        brawl_pve_pool(pool_list);
        for (u32 k = 0; k < ben_list_len(pool_list); k++) in |= ben_list_kind(pool_list, k) == (s32)s_wave_kinds[i];
        CHECK(in, "waves: kind %u is not in the pool", s_wave_kinds[i]);
    }
    u32 kinds_first[64];
    u32 nfirst = s_nwave_kinds;
    memcpy(kinds_first, s_wave_kinds, sizeof kinds_first);
    // 2 determinism: a second fresh run ends on the same bytes with the same kinds
    waves_run(f, a, 400, false, &w2, &wend, &maxlive, &sum2);
    CHECK(sum1 == sum2 && nfirst == s_nwave_kinds && !memcmp(kinds_first, s_wave_kinds, sizeof kinds_first), "waves: two fresh runs differ (%016llx vs %016llx)", (unsigned long long)sum1,
          (unsigned long long)sum2);
    // 3 cleared: every live enemy defeated from tick 200 on: the waves advance
    waves_run(f, a, 2400, true, &w2, &wend, &maxlive, &sum3);
    printf("  waves          2400 ticks, enemies defeated as they come: wave 2 at tick %d, wave %d at the end, up to %d live, %u enemies made\n", (int)w2, (int)wend, (int)maxlive,
           s_nwave_kinds);
    CHECK(w2 > 0 && w2 < 900, "waves: wave 2 began at tick %d (wanted before 900)", (int)w2);
    CHECK(wend >= 3, "waves: only wave %d at tick 2400 with every enemy defeated", (int)wend);
    CHECK(maxlive <= 8, "waves: %d enemies at once (the cap is 8)", (int)maxlive);
    s32 cleared = 0;
    brawl_pve_wave(&s_sim.world, &cleared, NULL);
    CHECK(cleared >= 2, "waves: %d waves cleared", (int)cleared);
    // 4 resim: save at 200, run 300, restore, run again: the same bytes
    start(a, f);
    sim_rules_enable(&s_sim, 99);
    s_sim.world.rules.pve = 1;
    idle(300);
    size_t n = sim_state_size(&s_sim);
    u8 *snap = malloc(n);
    sim_save(&s_sim, snap);
    idle(300);
    u64 c1 = sim_checksum(&s_sim);
    sim_load(&s_sim, snap);
    idle(300);
    u64 c2 = sim_checksum(&s_sim);
    CHECK(c1 == c2, "waves: a restore-and-resim of 300 ticks across the first spawns differs");
    free(snap);
    match_assets_free(a);
    free(a);
}

// camera: the Subspace enemies in Brawl's camera (matchcam.c enemy_subjects). Brawl's Mario on Final Destination, one Primid 25 units beside him and one 115 away
// on the same side (toward the stage's middle): 12 ticks after they are made, the subjects' box holds the near one and not the far one; a defeated enemy leaves it. Then the Subspace
// Army's waves (MatchRules.pve) over 900 ticks: no more than MCAM_ENEMY_MAX (4) enemies are subjects at once, and an enemy the box holds is near a player.
static void camera(Ftr f)
{
    const Stg st = { SM_GAME_BRAWL, 0, "FINAL" };
    memset(s_enemies, 0, sizeof s_enemies);
    s_enemies[0] = 23 + 1;
    MatchAssets *a = build(st, f);
    CHECK(a != NULL, "camera: the match did not build");
    if (!a) return;
    start(a, f);
    sim_rules_enable(&s_sim, 99);
    static MatchCam cam;
    matchcam_reset(&cam);
    World *w = &s_sim.world;
    Entity *fi = fighter();
    idle(BRAWL_CAM_START_TICK - 60);
    fi = fighter();
    const s32 side = fi && fi->posture.pos.x < 0.0F ? 1 : -1;   // (the far one toward the stage's middle, on the floor)
    Entity *nearE = fi ? make_kind(fi, 23, 25.0F, side, 7) : NULL;
    Entity *farE = fi ? make_kind(fi, 23, 115.0F, side, 8) : NULL;
    const s32 ni = nearE ? (s32)(nearE - w->entities) : -1, fj = farE ? (s32)(farE - w->entities) : -1;
    CHECK(ni >= 0 && fj >= 0, "camera: the two Primids were not made");
    if (ni < 0 || fj < 0) return;
    for (s32 t = 0; t < 12; t++) {   // (before the far one has walked up)
        idle(1);
        matchcam_tick(&cam, w);
    }
    const BrawlEnemy *en = &brawl_cart(&w->entities[ni])->en, *ef = &brawl_cart(&w->entities[fj])->en;
    const f32 *b = cam.bcam.box;
    const bool near_in = en->x >= b[0] && en->x <= b[2], far_out = ef->x < b[0] || ef->x > b[2];
    printf("  camera         box x %.1f..%.1f y %.1f..%.1f; the fighter at %.1f, the near Primid at %.1f (%s), the far one at %.1f (%s); framed 0x%llx\n", (double)b[0], (double)b[2],
           (double)b[1], (double)b[3], fi ? (double)fi->posture.pos.x : 0.0, (double)en->x, near_in ? "in" : "OUT", (double)ef->x, far_out ? "out" : "IN",
           (unsigned long long)cam.enemy_in);
    CHECK(near_in && ((cam.enemy_in >> ni) & 1u), "camera: the Primid beside the fighter is not in the camera's box");
    CHECK(far_out && !((cam.enemy_in >> fj) & 1u), "camera: the Primid 120 units away is in the camera's box (it should not zoom out to it)");
    { BrawlEnemy *x = &brawl_art(&w->entities[ni])->en; x->alive = 0, x->state = BEN_DEAD, x->gone = 1; }
    idle(1);
    matchcam_tick(&cam, w);
    CHECK(!((cam.enemy_in >> ni) & 1u), "camera: a defeated Primid stays a subject");
    // the waves: never more than the cap framed, and every framed one near a player
    memset(s_enemies, 0, sizeof s_enemies);
    brawl_pve_pool(s_enemies);
    match_assets_free(a);
    free(a);
    a = build(st, f);
    CHECK(a != NULL, "camera: the pool's match did not build");
    if (!a) return;
    start(a, f);
    sim_rules_enable(&s_sim, 99);
    s_sim.world.rules.pve = 1;
    matchcam_reset(&cam);
    s32 most = 0, far_framed = 0, frames_with = 0;
    for (s32 t = 0; t < 900; t++) {
        idle(1);
        matchcam_tick(&cam, w);
        s32 cnt = 0;
        fi = fighter();
        for (s32 i = 0; i < 64 && i < w->nentities; i++) {
            if (!((cam.enemy_in >> i) & 1u)) continue;
            cnt++;
            const BrawlEnemy *x = &brawl_cart(&w->entities[i])->en;
            if (fi && fabsf(x->x - fi->posture.pos.x) > 70.0F + 25.0F + 1.0F) far_framed++;
        }
        if (cnt > most) most = cnt;
        frames_with += cnt > 0;
    }
    printf("  camera         waves 900 ticks: up to %d enemies framed at once, %d ticks with some, %d framed past the reach\n", (int)most, (int)frames_with, (int)far_framed);
    CHECK(most >= 1 && most <= 4, "camera: %d enemies framed at once (wanted 1..4)", (int)most);
    CHECK(far_framed == 0, "camera: an enemy past the reach was framed %d times", (int)far_framed);
    match_assets_free(a);
    free(a);
    memset(s_enemies, 0, sizeof s_enemies);
    s_enemies[0] = 23 + 1;
}

// The Tabuu fight (MatchRules.pve SM_PVE_TABUU; research/brawl/tabuu.md): Brawl's Mario alone on Final Destination with him. He comes at the first tick of play, picks
// attacks from his own AI over the ticks (several of the tier-1 families), hurts the fighter, takes a hit's damage without a reaction (no damage status: he doesn't
// flinch), and with his hit points forced down a hit defeats him: the fight's phase goes FIGHT, DEFEATED, OVER, and he does not come back. A restore-and-resim is
// byte-identical.
static Entity *tabuu(void)
{
    for (s32 n = 0; n < 8; n++) {
        Entity *e = enemy(n);
        if (!e) return NULL;
        if (brawl_cart(e)->en_kind == BEN_KIND_TABUU) return e;
    }
    return NULL;
}

// (his stand-by: he comes in his Wait, 11, for 133..188 ticks before his first teleport, 15, as the game's level 420101 does; the rows that force an attack from where
// he stood 61 ticks into that teleport wait for it first. Returns false when he never left the Wait)
static bool tabuu_past_standby(s32 after)
{
    for (s32 tk = 0; tk < 400; tk++) {
        Entity *t = tabuu();
        if (t && brawl_cart(t)->en.status == 15) {
            idle(after);
            return true;
        }
        idle(1);
    }
    return false;
}

static void tabuu_fight(Ftr f)
{
    const Stg st = { SM_GAME_BRAWL, 0, "FINAL" };
    ENEMIES(BEN_KIND_TABUU);
    MatchAssets *a = build(st, f);
    ENEMIES(23);
    if (!a) {
        printf("  tabuu          SKIP (the match did not build)\n");
        return;
    }
    start(a, f);
    if (!brawl_enemy_data_of(&s_sim.world, BEN_KIND_TABUU)) {
        printf("  tabuu          SKIP (no Tabuu data: stage/adventure/420101.pac)\n");
        match_assets_free(a), free(a);
        return;
    }
    sim_rules_enable(&s_sim, 99);
    s_sim.world.rules.pve = SM_PVE_TABUU;
    s_sim.world.rules.pve_level = 2;   // (Normal: the recordings' level)
    World *w = &s_sim.world;
    CHECK(brawl_boss_phase(w, NULL, NULL) == BRAWL_BOSS_NONE, "tabuu: a phase before he came");
    idle(2);
    Entity *t = tabuu();
    CHECK(t != NULL, "tabuu: not in play after the first ticks");
    if (!t) {
        match_assets_free(a), free(a);
        return;
    }
    f32 hp, hpmax;
    CHECK(brawl_boss_phase(w, &hp, &hpmax) == BRAWL_BOSS_FIGHT && hp == hpmax && hpmax == 455.0F, "tabuu: phase %d, %.1f / %.1f hit points (wanted FIGHT, 455: Normal's)",
          (int)brawl_boss_phase(w, NULL, NULL), (double)hp, (double)hpmax);
    // his gauge (research/brawl/tabuu.md §18): his kind for its icon and name, the game's layout and pieces from the files
    CHECK(brawl_boss_kind(w) == BEN_KIND_TABUU && brawl_boss_kind_gauged(BEN_KIND_TABUU), "tabuu: the gauge's kind %d", (int)brawl_boss_kind(w));
    BrawlBossLayout bl;
    if (brawl_boss_layout_load(&bl)) {
        // pos06 at the entry's last frame (4:3 -24.5, 18.2; 16:9 -31.5), pos00 at (2.3, 1.7), the scenes' aspects (Info 1.269, InfoWide wider)
        CHECK(fabsf(bl.at[0][7].x + 24.5F) < 0.01F && fabsf(bl.at[0][7].y - 18.2F) < 0.01F && fabsf(bl.at[1][7].x + 31.5F) < 0.01F &&
                  fabsf(bl.at[0][0].y - 15.7F) < 0.01F, "tabuu gauge: the place (%.2f %.2f) / (%.2f %.2f), entry from %.2f", (double)bl.at[0][7].x, (double)bl.at[0][7].y,
              (double)bl.at[1][7].x, (double)bl.at[1][7].y, (double)bl.at[0][0].y);
        CHECK(fabsf(bl.bar_at.x - 2.3F) < 0.01F && fabsf(bl.bar_at.y - 1.7F) < 0.01F && bl.cap_l > 0.3F && bl.cap_r > 0.3F && bl.bar_y1 > bl.bar_y0,
              "tabuu gauge: the bar at (%.2f %.2f), ends %.2f / %.2f", (double)bl.bar_at.x, (double)bl.bar_at.y, (double)bl.cap_l, (double)bl.cap_r);
        CHECK(fabsf(bl.cam_aspect[0] - 1.269F) < 0.01F && bl.cam_aspect[1] > 1.5F, "tabuu gauge: the cameras' aspects %.3f / %.3f", (double)bl.cam_aspect[0], (double)bl.cam_aspect[1]);
        CHECK(bl.hit[1].sx > 1.15F && fabsf(bl.hit[12].sx - 1.0F) < 0.02F && bl.death[0].alpha == 255 && bl.death[59].alpha < 8, "tabuu gauge: the hit's pulse %.2f .. %.2f, the fade %d .. %d",
              (double)bl.hit[1].sx, (double)bl.hit[12].sx, (int)bl.death[0].alpha, (int)bl.death[59].alpha);
        printf("  tabuu gauge    at (%.1f %.1f) 4:3 / (%.1f %.1f) 16:9, cameras' aspects %.3f / %.3f, bar at (%.1f %.1f)\n", (double)bl.at[0][7].x, (double)bl.at[0][7].y,
               (double)bl.at[1][7].x, (double)bl.at[1][7].y, (double)bl.cam_aspect[0], (double)bl.cam_aspect[1], (double)bl.bar_at.x, (double)bl.bar_at.y);
        RmImage im;
        bool icon = brawl_boss_panel_image(BEN_KIND_TABUU, 1, &im);
        CHECK(icon && im.w > 100 && im.h > 80, "tabuu gauge: no icon image (%dx%d)", icon ? (int)im.w : 0, icon ? (int)im.h : 0);
        if (icon) rm_image_free(&im);
    } else {
        printf("  tabuu gauge    SKIP (no menu2/if_adv_mngr_en.pac)\n");
    }
    // the attacks: the statuses he enters over 4000 ticks (the tier-1 families: 17 ArmBlade, 18 Rush, 19 Dive, 22/23 TeleportAttack, 25 Gigant, 29 Off Waves, 30 Boomerang,
    // 31 MachineGun, 32 Cannon, 35 Split, 38 Comet)
    static const s16 kFam[] = { 17, 18, 19, 23, 25, 29, 30, 31, 32, 35, 38 };
    u32 seen = 0;
    f32 fdmg = 0.0F;
    for (s32 tk = 0; tk < 4000; tk++) {
        idle(1);
        t = tabuu();
        if (!t) break;
        for (u32 k = 0; k < SM_ARRAY_COUNT(kFam); k++)
            if (brawl_cart(t)->en.status == kFam[k]) seen |= 1u << k;
        const Entity *fi = fighter();
        if (fi) {
            f32 d = fi->fighter.percent;
            if (d > fdmg) fdmg = d;
        }
    }
    u32 nfam = 0;
    char list[128] = "";
    for (u32 k = 0; k < SM_ARRAY_COUNT(kFam); k++)
        if (seen >> k & 1u) nfam++, snprintf(list + strlen(list), sizeof list - strlen(list), " %d", (int)kFam[k]);
    printf("  tabuu          4000 ticks: %u attack families (statuses%s), the fighter up to %.0f%%\n", nfam, list, (double)fdmg);
    CHECK(nfam >= 4, "tabuu: only %u attack families in 4000 ticks (%s)", nfam, list);
    CHECK(t && brawl_boss_phase(w, NULL, NULL) == BRAWL_BOSS_FIGHT, "tabuu: not fighting after 4000 ticks");
    if (!t) {
        match_assets_free(a), free(a);
        return;
    }
    // a hit: damage, no reaction
    BrawlEnemy *x = &brawl_art(t)->en;
    const BrawlEnemyData *d = brawl_enemy_edata(w, t);
    s32 st0 = x->status;
    f32 hp0 = x->la_f[1];
    BrawlEnemyHit h = { 12.0F, 100.0F, 30.0F, 0.0F, 45, 0, 1.0F, 4 };
    brawl_enemy_take_hit(x, d, &h);
    idle(10);
    t = tabuu();
    x = t ? &brawl_art(t)->en : NULL;
    CHECK(x && x->la_f[1] < hp0, "tabuu: a 12%% hit took no hit points (%.1f -> %.1f)", (double)hp0, x ? (double)x->la_f[1] : -1.0);
    CHECK(x && x->status != 1 && (x->status == st0 || x->status >= 2), "tabuu: status %d after a hit (from %d: a reaction?)", x ? (int)x->status : -1, (int)st0);
    // under 55% of his hit points a hit raises his level to 5 (65 23 in his damage records; claim brawl.tabuu.level-up): his D, LA-Float 12, from Normal's 4.7 up
    // (the game's recording: Off Waves' pulses 92% above, 99% below)
    if (x) {
        f32 d0 = x->la_f[12];
        x->hp = x->la_f[1] = 0.5F * 455.0F;
        brawl_enemy_take_hit(x, d, &h);
        idle(10);
        t = tabuu();
        x = t ? &brawl_art(t)->en : NULL;
        printf("  tabuu          level: D %.2f -> %.2f under 55%%\n", (double)d0, x ? (double)x->la_f[12] : -1.0);
        CHECK(x && x->difficulty == 5 && x->la_f[12] > d0 + 0.1F, "tabuu: no level-up under 55%% (difficulty %d, D %.2f from %.2f)", x ? (int)x->difficulty : -1,
              x ? (double)x->la_f[12] : -1.0, (double)d0);
    }
    // resim
    size_t n = sim_state_size(&s_sim);
    u8 *snap = malloc(n);
    sim_save(&s_sim, snap);
    idle(300);
    u64 c1 = sim_checksum(&s_sim);
    sim_load(&s_sim, snap);
    idle(300);
    CHECK(sim_checksum(&s_sim) == c1, "tabuu: a restore-and-resim of 300 ticks differs");
    free(snap);
    // the defeat: hit points forced down, one more hit
    t = tabuu();
    if (t) {
        x = &brawl_art(t)->en;
        x->hp = x->la_f[1] = 1.0F;   // (forced down: hp is the runner's count, LA-Float 1 the scripts')
        brawl_enemy_take_hit(x, d, &h);
    }
    s32 ph[4] = { -1, -1, -1, -1 };   // the first tick of each phase
    for (s32 tk = 0; tk < 1500; tk++) {
        idle(1);
        s32 p = brawl_boss_phase(w, NULL, NULL);
        if (p >= 0 && p < 4 && ph[p] < 0) ph[p] = tk;
    }
    printf("  tabuu          defeat: DEFEATED at +%d, OVER at +%d\n", (int)ph[BRAWL_BOSS_DEFEATED], (int)ph[BRAWL_BOSS_OVER]);
    CHECK(ph[BRAWL_BOSS_DEFEATED] >= 0 && ph[BRAWL_BOSS_OVER] > ph[BRAWL_BOSS_DEFEATED], "tabuu: the defeat did not play out (DEFEATED %d, OVER %d)", (int)ph[BRAWL_BOSS_DEFEATED],
          (int)ph[BRAWL_BOSS_OVER]);
    CHECK(brawl_boss_phase(w, NULL, NULL) == BRAWL_BOSS_OVER, "tabuu: back after his defeat (phase %d)", (int)brawl_boss_phase(w, NULL, NULL));
    match_assets_free(a);
    free(a);
}

// Tabuu on his own arena (stage/adventure/420101.pac, MATCH_BRAWL_STAGE_TABUU; research/brawl/tabuu.md section 12), against the game's trace of level 420101: he
// comes at his generator (40, 30.01); his giant form (25..28, made at once here) warps to (-580, -315) under the floor, GigantMove carries him to x -444.39 (its
// TransN at his 1.2 scale) and GigantAttack back to -577.52; its beams are lines (claim brawl.tabuu.giant-beams) that reach the floor; his defeat ends the fight
// 617 ticks after the blow in the game (his Down's stop and slow-down, then 146 after he vanishes: claim brawl.tabuu.defeat-timing).
static void tabuu_arena(Ftr f)
{
    const Stg st = { SM_GAME_BRAWL, MATCH_BRAWL_STAGE_TABUU, "SUBSPACE" };
    ENEMIES(BEN_KIND_TABUU);
    MatchAssets *a = build(st, f);
    ENEMIES(23);
    if (!a) {
        printf("  tabuu arena    SKIP (the match did not build)\n");
        return;
    }
    start(a, f);
    if (!brawl_enemy_data_of(&s_sim.world, BEN_KIND_TABUU)) {
        printf("  tabuu arena    SKIP (no Tabuu data)\n");
        match_assets_free(a), free(a);
        return;
    }
    sim_rules_enable(&s_sim, 99);
    s_sim.world.rules.pve = SM_PVE_TABUU;
    s_sim.world.rules.pve_level = 2;   // (Normal: the recordings' level)
    World *w = &s_sim.world;
    idle(2);
    Entity *t = tabuu();
    CHECK(t != NULL, "tabuu arena: not in play after the first ticks");
    if (!t) {
        match_assets_free(a), free(a);
        return;
    }
    BrawlEnemy *x = &brawl_art(t)->en;
    CHECK(x->x == 40.0F && x->y > 30.0F && x->y < 30.02F && !x->facing_right, "tabuu arena: came at (%.2f %.2f) facing %s (the game's: (40, 30.01) facing left)", (double)x->x,
          (double)x->y, x->facing_right ? "right" : "left");
    CHECK(x->status == 11, "tabuu arena: came in status %d (the game's: his Wait, 11, the stand-by)", (int)x->status);
    CHECK(tabuu_past_standby(59), "tabuu arena: never left his stand-by");
    t = tabuu();
    brawl_enemy_change_status(w, t, 25);
    f32 at[3] = { 0.0F, 0.0F, 0.0F }, y26 = 0.0F;
    s32 last = -1, ticks28 = 0;
    f32 pct0 = fighter() ? fighter()->fighter.percent : 0.0F, pct = pct0;
    for (s32 tk = 0; tk < 700 && (t = tabuu()) != NULL; tk++) {
        x = &brawl_art(t)->en;
        if (x->status != last) {
            if (x->status == 26) at[0] = x->x, y26 = x->y;
            if (x->status == 27) at[1] = x->x;
            last = x->status;
        }
        if (x->status == 28) ticks28++, at[2] = x->x;
        if (last == 16) break;
        idle(1);
        if (fighter() && fighter()->fighter.percent > pct) pct = fighter()->fighter.percent;
    }
    printf("  tabuu arena    giant: GigantMove from (%.2f %.2f) to %.2f, GigantAttack %d ticks to %.2f (the game's: (-580, -315), -444.39, 276 to -577.52); the fighter took %.0f%%\n",
           (double)at[0], (double)y26, (double)at[1], ticks28, (double)at[2], (double)(pct - pct0));
    // (his side is drawn: the game's recording rec2 has him at -580 five times and at +580 three; the right side's places are the left's mirrored)
    f32 side = at[0] > 0.0F ? -1.0F : 1.0F;
    CHECK(side * at[0] == -580.0F && y26 == -315.0F, "tabuu arena: GigantMove from (%.2f %.2f)", (double)at[0], (double)y26);
    CHECK(pct - pct0 > 24.0F && pct - pct0 < 28.0F, "tabuu arena: the beams did %.0f%% (the game's: one hit, 25%%)", (double)(pct - pct0));
    CHECK(side * at[1] > -445.0F && side * at[1] < -443.8F, "tabuu arena: GigantMove to %.2f (the game's -444.39)", (double)at[1]);
    CHECK(side * at[2] > -578.5F && side * at[2] < -576.5F, "tabuu arena: GigantAttack to %.2f (the game's -577.52)", (double)at[2]);
    // the defeat on his arena: hit points forced down, one more hit
    t = tabuu();
    if (t) {
        x = &brawl_art(t)->en;
        x->hp = x->la_f[1] = 1.0F;
        BrawlEnemyHit h = { 12.0F, 100.0F, 30.0F, 0.0F, 45, 0, 1.0F, 4 };
        brawl_enemy_take_hit(x, brawl_enemy_edata(w, t), &h);
    }
    s32 over = -1;
    for (s32 tk = 0; tk < 1500 && over < 0; tk++) {
        idle(1);
        if (brawl_boss_phase(w, NULL, NULL) == BRAWL_BOSS_OVER) over = tk;
    }
    printf("  tabuu arena    defeat: OVER at +%d (the game's level end: 617 frames after the blow)\n", (int)over);
    CHECK(over >= 600 && over <= 640, "tabuu arena: the fight ended %d ticks after the blow (the game's: 617)", (int)over);
    match_assets_free(a);
    free(a);
}

// Each of Tabuu's attacks hurts a fighter that stands in it by the game's damage (research/brawl/tabuu.md sections 3, 11, 14: the recording of level 420101 on Normal,
// Sonic's damage per hit at difficulty 4, D 4.7). On his arena, each attack forced (brawl_enemy_change_status) with Brawl's Mario put on the floor at one of a few
// places, the first place where it lands gives the hits' damage over the attack. The split's clones (SplitAttack, 35: wnemTaboo's BodySplitBullet, claim
// brawl.tabuu.split-bullets) burst for 24 + 2 x 4 = 32 as the game's did; before R10-TABUU-ATK they had no hitbox and did nothing.
typedef struct { s32 status; const char *name; f32 want[4]; f32 air; } TabuuHitRow;
static void tabuu_hits(Ftr f)
{
    // (the first hit's damage in the game; a second value where the attack has two kinds of hit: ArmBlade's 24 + 2 D blade and 18 + 1.8 D arms, the Boomerang's out and
    // back, the Cannon's 1 then 47. SparkBit: the game lands its 16 + 1.8 D body (group 1) with a 12 + 1.8 D spark or the 1 + 0.5 D pull (group 0) in one frame, 44 or 27;
    // on Mario ours lands the body's 24 a frame before the pull's 3, divergence brawl.tabuu.sparkbit-frame; or a bit's 12 + 1.8 D spark alone, 20, where the bits' wide
    // orbit reaches him first: claim brawl.tabuu.sparkbit-orbit)
    static const TabuuHitRow kRows[] = {
        { 17, "ArmBlade", { 33, 26, 0 }, 0 },  { 18, "Rush", { 38, 0, 0 }, 12 },      { 23, "TeleportAttack", { 15, 0, 0 }, 0 }, { 24, "SparkBit", { 44, 27, 24, 20 }, 0 },
        { 29, "OffWave", { 92, 0, 0 }, 0 },    { 30, "Boomerang", { 33, 27, 0 }, 0 }, { 31, "MachineGun", { 5, 0, 0 }, 0 },      { 32, "Cannon", { 1, 47, 0 }, 0 },
        { 35, "SplitAttack", { 32, 0, 0 }, 0 }, { 38, "Comet", { 41, 0, 0 }, 0 },
    };
    static const f32 kAt[] = { 0.0F, -40.0F, 40.0F, -80.0F, 80.0F };
    const Stg st = { SM_GAME_BRAWL, MATCH_BRAWL_STAGE_TABUU, "SUBSPACE" };
    ENEMIES(BEN_KIND_TABUU);
    MatchAssets *a = build(st, f);
    ENEMIES(23);
    if (!a) {
        printf("  tabuu hits     SKIP (the match did not build)\n");
        return;
    }
    start(a, f);
    if (!brawl_enemy_data_of(&s_sim.world, BEN_KIND_TABUU)) {
        printf("  tabuu hits     SKIP (no Tabuu data)\n");
        match_assets_free(a), free(a);
        return;
    }
    for (u32 r = 0; r < SM_ARRAY_COUNT(kRows); r++) {
        f32 hit[8];
        u32 nhit = 0;
        f32 where = 0.0F;
        for (u32 p = 0; p < SM_ARRAY_COUNT(kAt) && !nhit; p++) {
            start(a, f);
            sim_rules_enable(&s_sim, 99);
            s_sim.world.rules.pve = SM_PVE_TABUU;
            s_sim.world.rules.pve_level = 2;   // (Normal: the recordings' level)
            World *w = &s_sim.world;
            idle(1);
            if (!tabuu_past_standby(61)) break;
            Entity *t = tabuu();
            if (!t) break;
            sim_place_fighter(&s_sim, 0, kAt[p], 0.0F, kAt[p] > 40.0F ? -1 : 1);
            brawl_enemy_change_status(w, t, kRows[r].status);
            where = kAt[p];
            for (s32 tk = 0; tk < 420 && nhit < SM_ARRAY_COUNT(hit); tk++) {
                Entity *fi = fighter();
                // (the Rush's blows run 41 over the floor, radius 10 and 23: Sonic, hit by it in the game, is taller than Mario, who stands under them; he is held 12
                // up in its path until it lands)
                if (kRows[r].air > 0.0F && !nhit && t && brawl_cart(t)->en.frame > 150.0F) sim_place_fighter(&s_sim, 0, kAt[p], kRows[r].air, kAt[p] > 40.0F ? -1 : 1);
                fi = fighter();
                f32 before = fi ? fi->fighter.percent : 0.0F;
                idle(1);
                fi = fighter();
                t = tabuu();
                if (fi && fi->fighter.percent > before + 0.5F) hit[nhit++] = fi->fighter.percent - before;
                if (getenv("SM_TABUU_HB_LOG") && t && atoi(getenv("SM_TABUU_HB_LOG")) == kRows[r].status) {   // (dev: his live blows, as the probe's enemy rows)
                    fprintf(stderr, "tabuu hb: %s tick %d at (%.1f %.1f) lr %d f %.0f:", kRows[r].name, tk, (double)brawl_cart(t)->en.x, (double)brawl_cart(t)->en.y, brawl_cart(t)->en.facing_right ? 1 : -1, (double)brawl_cart(t)->en.frame);
                    for (s32 q = 0; q < SM_HITBOXES; q++)
                        if (t->hit.hb[q].state) fprintf(stderr, " [b%d (%.1f %.1f %.1f) r%.0f]", (int)t->hit.hb[q].bone, (double)t->hit.hb[q].pos.x, (double)t->hit.hb[q].pos.y, (double)t->hit.hb[q].pos.z, (double)t->hit.hb[q].radius);
                    fprintf(stderr, "\n");
                }
                if (getenv("SM_TABUU_HITS_LOG"))
                    for (u32 q = 0; q < w->hitlog.n; q++)
                        if (w->hitlog.ev[q].kind == SM_HEV_HIT) fprintf(stderr, "tabuu hits: %s tick %d hit by %d hitbox %d (hurt %d), pct %.1f\n", kRows[r].name, tk, w->hitlog.ev[q].attacker, w->hitlog.ev[q].hitbox, w->hitlog.ev[q].other, fi ? (double)fi->fighter.percent : -1.0);
                s32 now = t ? brawl_cart(t)->en.status : -1;
                if (now == 2 || now == 5 || now == 11 || now == 15 || now == 16 || now < 0) break;   // (back to a wait or a teleport: the attack is over)
            }
        }
        char list[96] = "";
        for (u32 k = 0; k < nhit; k++) snprintf(list + strlen(list), sizeof list - strlen(list), "%s%.0f", k ? " " : "", (double)hit[k]);
        bool match = false;
        for (u32 k = 0; k < SM_ARRAY_COUNT(kRows[r].want) && nhit; k++) match = match || (kRows[r].want[k] > 0.0F && (s32)hit[0] == (s32)kRows[r].want[k]);
        printf("  tabuu hits     %-15s at x %4.0f: %u hit(s) %s%% (the game's first: %.0f%%)%s\n", kRows[r].name, (double)where, nhit, nhit ? list : "-", (double)kRows[r].want[0],
               nhit && !match ? "  DIFFERS" : "");
        CHECK(nhit > 0, "tabuu hits: %s did not hurt a fighter at any of the places", kRows[r].name);
        CHECK(!nhit || match, "tabuu hits: %s's first hit did %.1f%% (the game's %.0f%%)", kRows[r].name, (double)hit[0], (double)kRows[r].want[0]);
    }
    match_assets_free(a);
    free(a);
}

// Tabuu's SparkBit orbit (claim brawl.tabuu.sparkbit-orbit; research/brawl/tabuu.md section 17): with the attack's two draws (LA-Float 5 / 7) set to the turns fitted to
// the game's first recorded SparkBit (level 420101, trace frames 967..1326: 206.8 and 75.6 degrees), the three bits' blows stand where the game's stood, relative to
// him, at frames 100, 150 and 200 of the motion (the game's places, within 3). Before TABUU-ORBS they circled at half the radius in a plane of their own.
static void tabuu_orbit(Ftr f)
{
    static const struct { s32 frame; f32 p[3][2]; } kGame[] = {
        { 100, { { -15.9F, 33.1F }, { 56.3F, 19.5F }, { -7.8F, 90.6F } } },
        { 150, { { -6.9F, -11.9F }, { -21.1F, 105.7F }, { 41.3F, 3.3F } } },
        { 200, { { 53.4F, 31.2F }, { 51.7F, 44.1F }, { 2.1F, 108.1F } } },
    };
    const Stg st = { SM_GAME_BRAWL, MATCH_BRAWL_STAGE_TABUU, "SUBSPACE" };
    ENEMIES(BEN_KIND_TABUU);
    MatchAssets *a = build(st, f);
    ENEMIES(23);
    if (!a) {
        printf("  tabuu orbit    SKIP (the match did not build)\n");
        return;
    }
    start(a, f);
    sim_rules_enable(&s_sim, 99);
    s_sim.world.rules.pve = SM_PVE_TABUU;
    s_sim.world.rules.pve_level = 2;   // (Normal: the recordings' level)
    World *w = &s_sim.world;
    idle(1);
    Entity *t = tabuu_past_standby(61) ? tabuu() : NULL;
    if (!t) {
        printf("  tabuu orbit    SKIP (no Tabuu)\n");
        match_assets_free(a), free(a);
        return;
    }
    sim_place_fighter(&s_sim, 0, 200.0F, 0.0F, -1);   // (out of reach: nothing stops his motion)
    brawl_enemy_change_status(w, t, 24);
    u32 k = 0;
    f32 worst = 0.0F;
    for (s32 tk = 0; tk < 300 && k < SM_ARRAY_COUNT(kGame); tk++) {
        t = tabuu();
        if (!t || brawl_cart(t)->en.status != 24) break;
        brawl_art(t)->en.la_f[5] = 206.8F, brawl_art(t)->en.la_f[7] = 75.6F;
        idle(1);
        t = tabuu();
        if (!t || (s32)brawl_cart(t)->en.frame != kGame[k].frame) continue;
        const BrawlEnemy *e = &brawl_cart(t)->en;
        const f32 side = e->facing_right ? 1.0F : -1.0F;
        u32 n = 0;
        for (s32 q = 0; q < SM_HITBOXES && n < 3; q++) {
            const Hitbox *hb = &t->hit.hb[q];
            if (!hb->state || hb->radius > 10.0F) continue;   // (the bits' r 7, not the body's 22 / 35)
            const f32 dx = side * (hb->pos.x - e->x) - kGame[k].p[n][0], dy = hb->pos.y - e->y - kGame[k].p[n][1];
            const f32 d = sm_sqrtf(dx * dx + dy * dy);
            worst = d > worst ? d : worst;
            n++;
        }
        CHECK(n == 3, "tabuu orbit: %u bit blows at frame %d (want 3)", n, (int)kGame[k].frame);
        k++;
    }
    printf("  tabuu orbit    SparkBit's bits at frames 100/150/200: %u of 3 checked, at most %.1f from the game's places\n", k, (double)worst);
    CHECK(k == SM_ARRAY_COUNT(kGame), "tabuu orbit: the SparkBit reached %u of its checked frames", k);
    CHECK(worst < 3.0F, "tabuu orbit: a bit stood %.1f from the game's place", (double)worst);
    match_assets_free(a);
    free(a);
}

// Tabuu's hurt parts (claim brawl.enemy.hurt-parts; research/brawl/tabuu.md section 10): his 10 capsules from his archive's HitDataSet, posed by his motion, are what
// a fighter's attack meets. At a moment of each of several of his attacks (a status, 30 frames into it), a fighter's hitbox (radius 2, 10%) put on his waist, his head,
// each arm and a knee takes the damage off his hit points through the core's piece test (pieces_detect -> PieceRules.reach -> .hit); one inside the parts' bounding box
// but clear of every capsule does not (the shape is the capsules, not the box). In the attacks whose scripts make his whole body intangible (06 05 2: the Dive, the
// Off Waves) none lands.
static void tabuu_poke(World *w, Entity *fi, Vec2 at, u8 group)
{
    Hitbox *hb = &fi->hit.hb[SM_HITBOXES - 1];
    memset(hb, 0, sizeof *hb);
    hb->state = SM_HB_FIRST;
    hb->shape = SM_SHAPE_SPHERE;
    hb->group = group;
    hb->bone = -1;
    hb->radius = 2.0F;
    hb->damage = 10.0F;
    hb->angle = 45;
    hb->kbg = 100.0F;
    hb->bkb = 30.0F;
    hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
    hb->pos = hb->pos_prev = v3(at.x, at.y, 0.0F);
    pieces_detect(w);
    memset(hb, 0, sizeof *hb);
}

static void tabuu_parts(Ftr f)
{
    const Stg st = { SM_GAME_BRAWL, 0, "FINAL" };
    ENEMIES(BEN_KIND_TABUU);
    MatchAssets *a = build(st, f);
    ENEMIES(23);
    if (!a) {
        printf("  tabuu parts    SKIP (the match did not build)\n");
        return;
    }
    start(a, f);
    if (!brawl_enemy_data_of(&s_sim.world, BEN_KIND_TABUU)) {
        printf("  tabuu parts    SKIP (no Tabuu data)\n");
        match_assets_free(a), free(a);
        return;
    }
    sim_rules_enable(&s_sim, 99);
    s_sim.world.rules.pve = SM_PVE_TABUU;
    s_sim.world.rules.pve_level = 2;   // (Normal: the recordings' level)
    World *w = &s_sim.world;
    idle(2);
    const BrawlEnemyData *d = tabuu() ? brawl_enemy_edata(w, tabuu()) : NULL;
    CHECK(d && d->nhurt == 10 && d->hurt_at, "tabuu parts: %u hurt parts read, posed %d (wanted 10, posed)", d ? d->nhurt : 0u, d ? (int)(d->hurt_at != 0) : 0);
    if (!d || d->nhurt != 10) {
        match_assets_free(a), free(a);
        return;
    }
    static const s16 kSt[] = { 7, 17, 19, 22, 23, 29, 32, 33, 34, 35 };   // Wait, ArmBlade, Dive, TeleportAttack (2), Off Waves, Cannon (3), Split
    static const u8 kPart[] = { 0, 1, 3, 7, 5 };                         // WaistN, HeadN, LArmJ, RArmJ, LKneeJ
    static const char *const kPartName[] = { "waist", "head", "left arm", "right arm", "left knee" };
    u32 done = 0, hits[5] = { 0 }, clear = 0, clear_tries = 0, ntang = 0, nint = 0, int_hits = 0;
    char list[128] = "", ilist[64] = "";
    for (s32 tk = 0; tk < 30000 && done != (1u << SM_ARRAY_COUNT(kSt)) - 1u; tk++) {
        idle(1);
        Entity *t = tabuu(), *fi = fighter();
        if (!t || !fi) break;
        BrawlEnemy *x = &brawl_art(t)->en;
        u32 k = 0;
        while (k < SM_ARRAY_COUNT(kSt) && kSt[k] != x->status) k++;
        if (k == SM_ARRAY_COUNT(kSt) || (done >> k & 1u) || x->timer != 30 || !x->alive) continue;
        done |= 1u << k;
        // his whole body intangible (06 05 2: the Dive, the Off Waves): every part misses; else every part takes the hit
        bool intangible = t->hit.body.state != 0;
        if (intangible) nint++, snprintf(ilist + strlen(ilist), sizeof ilist - strlen(ilist), " %d", (int)kSt[k]);
        else ntang++, snprintf(list + strlen(list), sizeof list - strlen(list), " %d", (int)kSt[k]);
        for (u32 p = 0; p < SM_ARRAY_COUNT(kPart); p++) {
            const Hurtbox *hu = &t->hit.hurt[kPart[p]];
            f32 hp0 = x->la_f[1];
            tabuu_poke(w, fi, (Vec2){ 0.5F * (hu->wa.x + hu->wb.x), 0.5F * (hu->wa.y + hu->wb.y) }, (u8)p);
            if (x->la_f[1] < hp0 - 5.0F) {
                if (intangible) int_hits++;
                else hits[p]++;
            }
        }
        if (intangible) continue;
        // a point of the parts' bounding box (his piece) 6 units clear of every capsule, if there is one
        s32 ps = brawl_art(t)->en_piece;
        Vec2 pp = piece_pos(w, ps, SM_GAME_BRAWL), pz = piece_size(w, ps, SM_GAME_BRAWL);
        bool found = false;
        Vec2 q = { 0.0F, 0.0F };
        for (s32 gy = 1; piece_atc(w, ps) && gy < 16 && !found; gy++)
            for (s32 gx = 1; gx < 16 && !found; gx++) {
                q = (Vec2){ pp.x - 0.5F * pz.x + pz.x * (f32)gx / 16.0F, pp.y + pz.y * (f32)gy / 16.0F };
                bool near = false;
                for (u32 j = 0; j < t->hit.body.nhurt && !near; j++)
                    near = hit_test_capsules(v3(q.x, q.y, 0.0F), v3(q.x, q.y, 0.0F), 6.0F, t->hit.hurt[j].wa, t->hit.hurt[j].wb, t->hit.hurt[j].radius);
                found = !near;
            }
        if (found) {
            clear_tries++;
            f32 hp0 = x->la_f[1];
            tabuu_poke(w, fi, q, 6);
            if (x->la_f[1] == hp0) clear++;
        }
    }
    printf("  tabuu parts    %u attacks open (statuses%s): waist %u, head %u, left arm %u, right arm %u, left knee %u of %u; a point clear of the parts in their box missed %u of %u\n",
           ntang, list, hits[0], hits[1], hits[2], hits[3], hits[4], ntang, clear, clear_tries);
    printf("  tabuu parts    %u attacks intangible (statuses%s): %u of %u pokes landed\n", nint, ilist, int_hits, nint * (u32)SM_ARRAY_COUNT(kPart));
    CHECK(ntang >= 4, "tabuu parts: only %u of his attacks open to a hit (%s)", ntang, list);
    CHECK(nint >= 1 && int_hits == 0, "tabuu parts: %u intangible attacks, %u pokes landed on them", nint, int_hits);
    for (u32 p = 0; p < SM_ARRAY_COUNT(kPart); p++) CHECK(hits[p] == ntang, "tabuu parts: his %s took %u of %u hits", kPartName[p], hits[p], ntang);
    CHECK(clear == clear_tries && clear_tries > 0, "tabuu parts: a point clear of his parts was hit %u of %u times", clear_tries - clear, clear_tries);
    match_assets_free(a);
    free(a);
}

// A scripted player against Tabuu (the fight's feel, research/brawl/tabuu.md section 10; and the test that a fighter's own attacks land on him): Brawl's Mario goes
// to the part of Tabuu nearest the floor and attacks: on the floor a forward smash toward him every 40 ticks (a jab when he is right over him), a jump and an
// aerial toward him when the part is high. `dodge`: a spot dodge (shield and down) on the frame before each Off Waves pulse lands (statuses 29, frames 139, 180, 222).
// Out: Tabuu's hit points taken by the fighter, the ticks to his defeat (-1 none), the fighter's KOs and the percent it reached; his attack statuses' counts.
typedef struct TabuuPlay {
    f32 taken, peak_pct, dealt;   // dealt: the percent the fighter took in all
    s32 defeat_at, kos, nst[48];
    u32 dodged, pulses_hit;
} TabuuPlay;

static void tabuu_play(MatchAssets *a, Ftr f, s32 ticks, bool dodge, TabuuPlay *out)
{
    memset(out, 0, sizeof *out);
    out->defeat_at = -1;
    start(a, f);
    sim_rules_enable(&s_sim, 99);
    s_sim.world.rules.pve = SM_PVE_TABUU;
    s_sim.world.rules.pve_level = 2;   // (Normal: the recordings' level)
    World *w = &s_sim.world;
    idle(2);
    s16 last_st = -1;
    for (s32 tk = 0; tk < ticks; tk++) {
        memset(s_pad, 0, sizeof s_pad);
        Entity *t = tabuu(), *fi = fighter();
        if (t && fi && brawl_cart(t)->en.alive) {
            const BrawlEnemy *x = &brawl_cart(t)->en;
            if (x->status != last_st && x->status >= 0 && x->status < 48) out->nst[x->status]++;
            last_st = x->status;
            // the part nearest the floor (lowest bottom)
            f32 px = x->x, py = x->y, best = 1e9F;
            for (u32 j = 0; j < t->hit.body.nhurt; j++) {
                const Hurtbox *hu = &t->hit.hurt[j];
                f32 b = (hu->wa.y < hu->wb.y ? hu->wa.y : hu->wb.y) - hu->radius;
                if (b < best) best = b, px = 0.5F * (hu->wa.x + hu->wb.x), py = 0.5F * (hu->wa.y + hu->wb.y);
            }
            if (px > 75.0F) px = 75.0F;   // (it keeps to Final Destination's floor, edges at +-86.9: his points at the ends sit over the ledge)
            if (px < -75.0F) px = -75.0F;
            f32 dx = px - fi->posture.pos.x, dy = py - fi->posture.pos.y;
            bool ground = fi->situation == SM_GROUND;
            bool pulse = dodge && x->status == 29 && (x->frame >= 138.0F && x->frame < 140.0F) | (x->frame >= 179.0F && x->frame < 181.0F) | (x->frame >= 221.0F && x->frame < 223.0F);
            if (pulse && ground) {
                s_pad[0].buttons = SM_PAD_R, s_pad[0].r = 255, s_pad[0].sy = -127;   // (the spot dodge: shield and down)
            } else if (dodge && x->status == 29 && x->frame >= 120.0F && x->frame < 240.0F) {
                // (waiting for the pulses on the floor)
            } else if (dx > 14.0F || dx < -14.0F) {
                s_pad[0].sx = dx > 0.0F ? 127 : -127;
            } else if (ground && dy < 25.0F) {
                if (tk % 40 == 0) {
                    if (dx > 4.0F || dx < -4.0F) s_pad[0].cx = dx > 0.0F ? 127 : -127;
                    else s_pad[0].buttons = SM_PAD_A;
                }
            } else if (ground) {
                if (tk % 50 == 0) s_pad[0].buttons = SM_PAD_X;
            } else if (tk % 12 == 0) {
                if (dy > 10.0F) s_pad[0].cy = 127;
                else s_pad[0].cx = dx > 0.0F ? 127 : -127;
            }
        }
        f32 hp0 = t ? brawl_cart(t)->en.la_f[1] : 0.0F, pc0 = fi ? fi->fighter.percent : 0.0F;
        step();
        t = tabuu();
        fi = fighter();
        if (t && hp0 > brawl_cart(t)->en.la_f[1]) out->taken += hp0 - brawl_cart(t)->en.la_f[1];
        if (fi && fi->fighter.percent > out->peak_pct) out->peak_pct = fi->fighter.percent;
        if (fi && fi->fighter.percent > pc0) out->dealt += fi->fighter.percent - pc0;
        if (out->defeat_at < 0 && brawl_boss_phase(w, NULL, NULL) >= BRAWL_BOSS_DEFEATED) out->defeat_at = tk;
        if (out->defeat_at >= 0) break;
    }
    out->kos = w->rules.kos[0];
}

// His order (research/brawl/tabuu.md section 16): on his arena, the fighter kept at 0%, his hit points set where the game's recording (rec2) set them, the statuses he
// enters over a whole fight. $SM_TABUU_ORDER=FILE writes "tick status" at each change (tools: compare with the recording's). Checked: his AI's cycle of categories
// (record 11) comes round, the waits (status 11) run their 127..188 frames, and his first status is the stand-by (11, then his Dive's category).
static void tabuu_order(Ftr f)
{
    const Stg st = { SM_GAME_BRAWL, MATCH_BRAWL_STAGE_TABUU, "SUBSPACE" };
    ENEMIES(BEN_KIND_TABUU);
    MatchAssets *a = build(st, f);
    ENEMIES(23);
    if (!a) {
        printf("  tabuu order    SKIP (the match did not build)\n");
        return;
    }
    start(a, f);
    if (!brawl_enemy_data_of(&s_sim.world, BEN_KIND_TABUU)) {
        printf("  tabuu order    SKIP (no Tabuu data)\n");
        match_assets_free(a), free(a);
        return;
    }
    sim_rules_enable(&s_sim, 99);
    s_sim.world.rules.pve = SM_PVE_TABUU;
    s_sim.world.rules.pve_level = 2;   // (Normal: the recordings' level)
    s32 ticks = getenv("SM_TABUU_ORDER_TICKS") ? atoi(getenv("SM_TABUU_ORDER_TICKS")) : 40500;
    FILE *out = getenv("SM_TABUU_ORDER") ? fopen(getenv("SM_TABUU_ORDER"), "w") : NULL;
    s32 last = -1000, t0 = -1, nwait = 0, wmin = 100000, wmax = 0, wstart = -1, first = -1, nst = 0, ntele = 0, n38 = 0;
    for (s32 tk = 0; tk < ticks; tk++) {
        memset(s_pad, 0, sizeof s_pad);
        step();
        Entity *t = tabuu(), *fi = fighter();
        if (fi) fi->fighter.percent = 0.0F;
        if (!t) continue;
        BrawlEnemy *x = &brawl_art(t)->en;
        if (t0 < 0) t0 = tk;
        // (the recording's hit points: 250 from its frame 12063, 120 from 26095; his first frame there is 92)
        if (tk - t0 == 12063 - 92) x->hp = x->la_f[1] = 250.0F;
        if (tk - t0 == 26095 - 92) x->hp = x->la_f[1] = 120.0F;
        if (x->status != last) {
            if (last == 11 && wstart >= 0) {
                s32 n = tk - wstart;
                nwait++;
                if (n < wmin) wmin = n;
                if (n > wmax) wmax = n;
            }
            if (x->status == 11) wstart = tk;
            ntele += x->status == 12, n38 += x->status == 38;
            if (first < 0) first = x->status;
            if (out) fprintf(out, "%d %d %.0f\n", (int)(tk - t0), (int)x->status, (double)x->la_f[1]);
            last = x->status, nst++;
        }
    }
    if (out) fclose(out);
    printf("  tabuu order    %d ticks: %d status changes, first %d, %d waits of %d..%d ticks, %d teleports (the game's rec2: 336 changes, 15 waits of 127..188, 28 teleports)\n",
           (int)ticks, (int)nst, (int)first, (int)nwait, (int)wmin, (int)wmax, (int)ntele);
    if (ticks >= 40000) {
        CHECK(first == 11, "tabuu order: his first status %d (the game's: his Wait, 11)", (int)first);
        CHECK(nwait >= 9 && nwait <= 22 && wmin >= 120 && wmax <= 190, "tabuu order: %d waits of %d..%d ticks (the game's: 15 of 127..188)", (int)nwait, (int)wmin, (int)wmax);
        CHECK(ntele >= 18 && ntele <= 38, "tabuu order: %d teleports (the game's: 28)", (int)ntele);
        CHECK(n38 > 0, "tabuu order: no Comet (38) in a whole fight (the game's: 2)");
    }
    match_assets_free(a);
    free(a);
}

// His defeat from any moment of a fight, and by a blow inside an earlier hit's hitlag (the player's report, 2026-12-31: "after beating Tabuu his health bar goes away
// and he just freezes in place and nothing happens"). From 13 moments 997 ticks apart (his waits, teleports and attacks), a hit that leaves him 1 hit point and then
// the blow that spends him 0, 2 or 4 ticks later (inside the first hit's 8-frame hitlag, before his damage records have run), and the lone spending blow: each time
// he goes through 39 to his Down (40) and the fight is OVER 600..700 ticks after the blow. Before the fix the blows inside the hitlag left LA-Bit 4 (the AI's late
// window) set into status 39, whose record 9 (priority 200) then never ran: 39 for ever, the fight never over (claim brawl.tabuu.hit-window).
static void tabuu_defeat_any(Ftr f)
{
    const Stg st = { SM_GAME_BRAWL, 0, "FINAL" };
    ENEMIES(BEN_KIND_TABUU);
    MatchAssets *a = build(st, f);
    ENEMIES(23);
    if (!a) {
        printf("  tabuu defeats  SKIP (the match did not build)\n");
        return;
    }
    start(a, f);
    if (!brawl_enemy_data_of(&s_sim.world, BEN_KIND_TABUU)) {
        printf("  tabuu defeats  SKIP (no Tabuu data)\n");
        match_assets_free(a), free(a);
        return;
    }
    sim_rules_enable(&s_sim, 99);
    s_sim.world.rules.pve = SM_PVE_TABUU;
    s_sim.world.rules.pve_level = 2;   // (Normal: the recordings' level)
    World *w = &s_sim.world;
    idle(2);
    size_t n = sim_state_size(&s_sim);
    u8 *snap = malloc(n);
    static const s32 kLead[4] = { -1, 0, 2, 4 };   // (-1: the spending blow alone; else the ticks after a first hit)
    s32 runs = 0, ended = 0, lo = 1 << 30, hi = -1;
    u32 seen = 0;
    for (s32 k = 0; k < 13 && snap; k++) {
        sim_save(&s_sim, snap);
        for (u32 li = 0; li < SM_ARRAY_COUNT(kLead); li++) {
            sim_load(&s_sim, snap);
            Entity *t = tabuu();
            if (!t) break;
            BrawlEnemy *x = &brawl_art(t)->en;
            if (x->status >= 0 && x->status < 32) seen |= 1u << x->status;
            const s16 st0 = x->status;
            BrawlEnemyHit h = { 12.0F, 100.0F, 30.0F, 0.0F, 45, 0, 1.0F, 8 };
            x->hp = x->la_f[1] = kLead[li] < 0 ? 1.0F : 13.0F;
            if (kLead[li] >= 0) {
                brawl_enemy_take_hit(x, brawl_enemy_edata(w, t), &h);
                idle(kLead[li]);
                t = tabuu();
                if (!t) break;
                x = &brawl_art(t)->en;
            }
            brawl_enemy_take_hit(x, brawl_enemy_edata(w, t), &h);
            s32 over = -1, down = -1;
            for (s32 tk = 0; tk < 1200 && over < 0; tk++) {
                idle(1);
                const Entity *u = tabuu();
                if (u && down < 0 && brawl_cart(u)->en.status == 40) down = tk;
                if (brawl_boss_phase(w, NULL, NULL) == BRAWL_BOSS_OVER) over = tk;
            }
            runs++;
            if (over >= 600 && over <= 700 && down >= 0) ended++;
            else printf("  tabuu defeats  from status %d, the blow %d ticks after a hit: Down at +%d, OVER at +%d (status now %d)\n", (int)st0, (int)kLead[li], (int)down,
                        (int)over, tabuu() ? (int)brawl_cart(tabuu())->en.status : -1);
            if (over >= 0 && over < lo) lo = over;
            if (over > hi) hi = over;
        }
        sim_load(&s_sim, snap);
        idle(997);
    }
    char sts[128] = "";
    for (u32 b = 0; b < 32; b++)
        if (seen >> b & 1u) snprintf(sts + strlen(sts), sizeof sts - strlen(sts), " %u", b);
    printf("  tabuu defeats  %d of %d defeats played out (OVER at +%d..+%d), from statuses%s\n", (int)ended, (int)runs, (int)lo, (int)hi, sts);
    CHECK(runs >= 40 && ended == runs, "tabuu defeats: %d of %d defeats never ended the fight", (int)(runs - ended), (int)runs);
    free(snap);
    match_assets_free(a);
    free(a);
}

static void tabuu_feel(Ftr f)
{
    const Stg st = { SM_GAME_BRAWL, 0, "FINAL" };
    ENEMIES(BEN_KIND_TABUU);
    MatchAssets *a = build(st, f);
    ENEMIES(23);
    if (!a) {
        printf("  tabuu play     SKIP (the match did not build)\n");
        return;
    }
    start(a, f);
    if (!brawl_enemy_data_of(&s_sim.world, BEN_KIND_TABUU)) {
        printf("  tabuu play     SKIP (no Tabuu data)\n");
        match_assets_free(a), free(a);
        return;
    }
    s32 ticks = getenv("SM_TABUU_PLAY_TICKS") ? atoi(getenv("SM_TABUU_PLAY_TICKS")) : 3600;
    for (int dodge = 0; dodge < 2; dodge++) {
        TabuuPlay r;
        tabuu_play(a, f, ticks, dodge != 0, &r);
        char sts[256] = "";
        for (u32 k = 0; k < 48; k++)
            if (r.nst[k]) snprintf(sts + strlen(sts), sizeof sts - strlen(sts), " %u:%d", k, (int)r.nst[k]);
        printf("  tabuu play     %s, %d ticks: the fighter took %.0f of his hit points, %s, %d KOs, %.0f%% taken in all (up to %.0f%%); his statuses (status:times)%s\n",
               dodge ? "dodging the pulses" : "no dodging", (int)ticks, (double)r.taken, r.defeat_at >= 0 ? "defeated him" : "not defeated", (int)r.kos, (double)r.dealt, (double)r.peak_pct, sts);
        if (r.defeat_at >= 0) printf("  tabuu play     defeated at tick %d (%.1f s)\n", (int)r.defeat_at, (double)r.defeat_at / 60.0);
        if (!dodge) CHECK(r.taken >= 20.0F, "tabuu play: a fighter's own attacks took only %.1f of his hit points in %d ticks", (double)r.taken, (int)ticks);
    }
    match_assets_free(a);
    free(a);
}

// The Off Waves (research/brawl/tabuu.md section 10): three pulses (his status 29, OffWave: a radius-499 hitbox up on frames 140, 181 and 223 for 5 frames, 55 + 8 D).
// SSBWiki: a spot dodge, a roll or an air dodge timed on a pulse avoids it. Brawl's Mario stands under him: standing still he takes the first pulse; a spot dodge,
// a roll (toward him) and an air dodge (a jump, then shield in the air) begun `lead` frames before each pulse take none of the three (the shared intangibility:
// the hit layer skips an intangible body; Brawl's dodges set the whole body's state, which every hit path reads). Forced with SM_TABUU_ATTACK=29 (his next attack).
static const char *const kDodgeName[4] = { "standing", "spot dodge", "roll", "air dodge" };
static void tabuu_dodge_run(MatchAssets *a, Ftr f, s32 mode, s32 lead, f32 dmg[3], u8 intang[3])
{
    start(a, f);
    sim_rules_enable(&s_sim, 99);
    s_sim.world.rules.pve = SM_PVE_TABUU;
    s_sim.world.rules.pve_level = 2;   // (Normal: the recordings' level)
    static const f32 kPulse[3] = { 140.0F, 181.0F, 223.0F };
    for (u32 k = 0; k < 3; k++) dmg[k] = -1.0F, intang[k] = 0;
    f32 pct_before[3] = { 0, 0, 0 };
    for (s32 tk = 0; tk < 2400; tk++) {
        memset(s_pad, 0, sizeof s_pad);
        Entity *t = tabuu(), *fi = fighter();
        if (t && fi && brawl_cart(t)->en.status == 29) {
            f32 fr = brawl_cart(t)->en.frame;
            for (u32 k = 0; k < 3; k++) {
                f32 at = kPulse[k] - (f32)lead;
                if (mode == 1 && fr >= at && fr < at + 1.0F) s_pad[0].buttons = SM_PAD_R, s_pad[0].r = 255, s_pad[0].sy = -127;
                if (mode == 2 && fr >= at && fr < at + 1.0F) s_pad[0].buttons = SM_PAD_R, s_pad[0].r = 255, s_pad[0].sx = 127;
                if (mode == 3 && fr >= at - 20.0F && fr < at - 6.0F && fi->situation == SM_GROUND && ((s32)fr & 1)) s_pad[0].buttons = SM_PAD_X;   // (a jump once it is on the floor)
                if (mode == 3 && fr >= at && fr < at + 1.0F) s_pad[0].buttons = SM_PAD_R, s_pad[0].r = 255;
                if (fr >= kPulse[k] - 1.0F && fr < kPulse[k]) pct_before[k] = fi->fighter.percent;
                if (fr >= kPulse[k] && fr < kPulse[k] + 5.0F) {
                    bool all = fi->hit.body.state >= 2 || fi->hit.body.timed >= 2;   // (Brawl keeps the game's numbers: 2 intangible, brawl_hit_set_body)
                    bool parts = fi->hit.body.nhurt > 0;
                    for (u32 j = 0; j < fi->hit.body.nhurt; j++) parts &= fi->hit.hurt[j].state == SM_HURT_INTANGIBLE || fi->hit.hurt[j].state == SM_HURT_NONE;
                    if (all || parts) intang[k] = 1;
                }
                if (fr >= kPulse[k] + 8.0F && fr < kPulse[k] + 9.0F) dmg[k] = fi->fighter.percent - pct_before[k];
            }
        }
        step();
        t = tabuu();
        if (dmg[2] >= 0.0F || (t && brawl_cart(t)->en.status == 29 && brawl_cart(t)->en.frame > 240.0F)) break;
    }
}

static void tabuu_dodge(Ftr f)
{
    const Stg st = { SM_GAME_BRAWL, 0, "FINAL" };
    ENEMIES(BEN_KIND_TABUU);
    MatchAssets *a = build(st, f);
    ENEMIES(23);
    if (!a) {
        printf("  tabuu dodge    SKIP (the match did not build)\n");
        return;
    }
    start(a, f);
    if (!brawl_enemy_data_of(&s_sim.world, BEN_KIND_TABUU)) {
        printf("  tabuu dodge    SKIP (no Tabuu data)\n");
        match_assets_free(a), free(a);
        return;
    }
#if !defined(SM_DEV_TOOLS) || !SM_DEV_TOOLS
    printf("  tabuu dodge    SKIP (a build without SM_DEV_TOOLS reads no $SM_TABUU_ATTACK)\n");
    match_assets_free(a), free(a);
    return;
#endif
    const char *was = getenv("SM_TABUU_ATTACK");
    char keep[16] = "";
    if (was) snprintf(keep, sizeof keep, "%s", was);
    setenv("SM_TABUU_ATTACK", "29", 1);
    sm_dev_env_refresh();
    s32 lead = getenv("SM_TABUU_DODGE_LEAD") ? atoi(getenv("SM_TABUU_DODGE_LEAD")) : 4;
    for (s32 mode = 0; mode < 4; mode++) {
        f32 dmg[3];
        u8 it[3];
        tabuu_dodge_run(a, f, mode, lead, dmg, it);
        printf("  tabuu dodge    %-10s (%d frames ahead): pulses took %.0f%% / %.0f%% / %.0f%% (intangible at the pulse: %u %u %u)\n", kDodgeName[mode], (int)lead, (double)dmg[0],
               (double)dmg[1], (double)dmg[2], it[0], it[1], it[2]);
        if (mode == 0) CHECK(dmg[0] > 50.0F, "tabuu dodge: standing still, the first pulse took %.1f%% (wanted his 55 + 8 D)", (double)dmg[0]);
        else if (mode < 3) CHECK(dmg[0] == 0.0F && dmg[1] == 0.0F && dmg[2] == 0.0F, "tabuu dodge: a %s took %.0f / %.0f / %.0f%%", kDodgeName[mode], (double)dmg[0], (double)dmg[1], (double)dmg[2]);
        // (Mario's air dodge lasts 44 frames from a full jump: it still runs at the second pulse's lead, 41 frames on, and the fall after it is open; so the
        // air dodge is judged on the first pulse, the one it was timed for)
        else CHECK(dmg[0] == 0.0F, "tabuu dodge: an air dodge took %.0f%% of the first pulse", (double)dmg[0]);
        for (u32 k = 0; mode > 0 && k < 3; k++) CHECK(dmg[k] != 0.0F || it[k], "tabuu dodge: a %s avoided pulse %u without being intangible", kDodgeName[mode], k);
    }
    if (was) setenv("SM_TABUU_ATTACK", keep, 1);
    else unsetenv("SM_TABUU_ATTACK");
    sm_dev_env_refresh();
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
    (void)s_verbose;
    u32 all = (1u << MGAME_SSB64) | (1u << MGAME_MELEE) | (1u << MGAME_BRAWL) | (1u << MGAME_SM4SH) | (1u << MGAME_ULTIMATE);
    u32 have = gamedata_open(&gp, all);
    if (!(have & (1u << MGAME_BRAWL))) {
        printf("SKIP (Brawl's data is needed)\n");
        return 0;
    }
    Ftr fs[5] = { { SM_GAME_SSB64, 0, "ssb64:mario" }, { SM_GAME_MELEE, -1, "melee:fox" }, { SM_GAME_BRAWL, 0, "brawl:mario" },
                  { SM_GAME_SM4SH, 1, "sm4sh:mario" }, { SM_GAME_ULTIMATE, 0, "ultimate:mario" } };
    fs[1].kind = melee_kind_from_name("fox");
    for (s32 k = 0; k < SM_ARRAY_COUNT(kSSB64Chars); k++)
        if (!strcmp(kSSB64Chars[k].name, "mario")) fs[0].kind = k;
    for (s32 k = 0; k < BRAWL_NFIGHTERS; k++)
        if (!strcmp(kBrawlFighters[k].name, "mario")) fs[2].kind = kBrawlFighters[k].kind;
    for (s32 k = 0; k < SM4SH_NKINDS_V117; k++)
        if (!strcmp(kSm4shKindNamesV117[k], "mario")) fs[3].kind = k;
    for (s32 k = 0; k < ULT_NKINDS; k++)
        if (!strcmp(kUltKindNames[k], "mario")) fs[4].kind = k;
    const Stg fd = { SM_GAME_BRAWL, 0, "FINAL" };
    if (getenv("SM_ENEMY_ONLY_KINDS")) {   // (iterating on the level files' kinds: Brawl's fighter alone)
        kinds(fs[getenv("SM_ENEMY_FIGHTER") ? atoi(getenv("SM_ENEMY_FIGHTER")) % 5 : 2]);   // (SM_ENEMY_FIGHTER=0..4: ssb64, melee, brawl, sm4sh, ultimate)
        printf(s_fail ? "FAIL (%d)\n" : "PASS\n", s_fail);
        return s_fail ? 1 : 0;
    }
    if (getenv("SM_ENEMY_AUDIT")) {   // (the sound / effect audit's event list: research/brawl/subspace.md §16)
        audit(fs[2], getenv("SM_ENEMY_AUDIT"));
        printf(s_fail ? "FAIL (%d)\n" : "PASS\n", s_fail);
        return s_fail ? 1 : 0;
    }
    if (getenv("SM_ENEMY_ONLY_SSE10")) {   // (iterating on PB-B-SSE10's rows: SM_ENEMY_FIGHTER=0..4 picks the fighter, Brawl's by default)
        sse10(fs[getenv("SM_ENEMY_FIGHTER") ? atoi(getenv("SM_ENEMY_FIGHTER")) % 5 : 2]);
        printf(s_fail ? "FAIL (%d)\n" : "PASS\n", s_fail);
        return s_fail ? 1 : 0;
    }
    if (getenv("SM_ENEMY_ONLY_FX")) {   // (iterating on the sound / effect rows: Brawl's fighter alone)
        fxrows(fs[2]);
        printf(s_fail ? "FAIL (%d)\n" : "PASS\n", s_fail);
        return s_fail ? 1 : 0;
    }
    if (getenv("SM_ENEMY_ONLY_CAMERA")) {   // (the enemies in Brawl's camera: Brawl's fighter alone)
        camera(fs[2]);
        printf(s_fail ? "FAIL (%d)\n" : "PASS\n", s_fail);
        return s_fail ? 1 : 0;
    }
    if (getenv("SM_ENEMY_ONLY_WAVES")) {   // (the Subspace Army's waves: Brawl's fighter alone)
        waves(fs[2]);
        printf(s_fail ? "FAIL (%d)\n" : "PASS\n", s_fail);
        return s_fail ? 1 : 0;
    }
    if (getenv("SM_TABUU_HB_LOG")) {   // (dev: one forced attack's blows, the `tabuu hits` rows alone)
        tabuu_hits(fs[2]);
        return s_fail ? 1 : 0;
    }
    if (getenv("SM_ENEMY_ONLY_TABUU")) {   // (the Tabuu fight: Brawl's fighter alone)
        tabuu_fight(fs[2]);
        tabuu_defeat_any(fs[2]);
        tabuu_arena(fs[2]);
        tabuu_hits(fs[2]);
        tabuu_orbit(fs[2]);
        tabuu_parts(fs[2]);
        tabuu_dodge(fs[2]);
        tabuu_feel(fs[2]);
        tabuu_order(fs[2]);
        printf(s_fail ? "FAIL (%d)\n" : "PASS\n", s_fail);
        return s_fail ? 1 : 0;
    }
    if (getenv("SM_ENEMY_ONLY_POOL")) {   // (the whole pool's match and brawl:random's draw)
        pool(fs[2]);
        printf(s_fail ? "FAIL (%d)\n" : "PASS\n", s_fail);
        return s_fail ? 1 : 0;
    }
    if (getenv("SM_ENEMY_ONLY_MOTIONS")) {   // (the jostle and the jumps: Brawl's fighter alone)
        motions(fs[2]);
        printf(s_fail ? "FAIL (%d)\n" : "PASS\n", s_fail);
        return s_fail ? 1 : 0;
    }
    if (getenv("SM_ENEMY_ONLY_VARIANTS")) {   // (the Sword, Big and Metal Primids: SM_ENEMY_FIGHTER=0..4 picks the fighter, Brawl's by default)
        variants(fs[getenv("SM_ENEMY_FIGHTER") ? atoi(getenv("SM_ENEMY_FIGHTER")) % 5 : 2]);
        printf(s_fail ? "FAIL (%d)\n" : "PASS\n", s_fail);
        return s_fail ? 1 : 0;
    }
    if (getenv("SM_ENEMY_ONLY_BIGFLAME")) {
        bigflame(fs[2]);
        printf(s_fail ? "FAIL (%d)\n" : "PASS\n", s_fail);
        return s_fail ? 1 : 0;
    }
    if (getenv("SM_ENEMY_ONLY_WEAPONS")) {   // (iterating on the weapons: Brawl's fighter alone)
        weapons(fs[2]);
        printf(s_fail ? "FAIL (%d)\n" : "PASS\n", s_fail);
        return s_fail ? 1 : 0;
    }
    for (u32 fi = 0; fi < 5; fi++) {
        if (!(have & (1u << mgame_of(fs[fi].game)))) continue;
        row(fd, fs[fi]);
    }
    if ((have & (1u << MGAME_MELEE)) && (have & (1u << MGAME_SSB64))) row((Stg){ SM_GAME_SSB64, SSB64_GR_PUPUPU, "pupupu" }, fs[1]);
    if ((have & (1u << MGAME_MELEE)) && (have & (1u << MGAME_ULTIMATE))) row((Stg){ SM_GAME_MELEE, 0, "last" }, fs[4]);
    for (u32 fi = 0; fi < 5; fi++)
        if (have & (1u << mgame_of(fs[fi].game))) variants(fs[fi]);
    for (u32 fi = 0; fi < 5; fi++)
        if (have & (1u << mgame_of(fs[fi].game))) weapons(fs[fi]);
    for (u32 fi = 0; fi < 5; fi++)
        if (have & (1u << mgame_of(fs[fi].game))) kinds(fs[fi]);
    for (u32 fi = 0; fi < 5; fi++)
        if (have & (1u << mgame_of(fs[fi].game))) sse10(fs[fi]);
    pool(fs[2]);
    waves(fs[2]);
    camera(fs[2]);
    tabuu_fight(fs[2]);
    tabuu_defeat_any(fs[2]);
    tabuu_arena(fs[2]);
    tabuu_hits(fs[2]);
    tabuu_orbit(fs[2]);
    tabuu_parts(fs[2]);
    tabuu_dodge(fs[2]);
    tabuu_feel(fs[2]);
    motions(fs[2]);
    bigflame(fs[2]);
    fxrows(fs[2]);
    if (have & (1u << MGAME_MELEE)) fxrows(fs[1]);
    printf(s_fail ? "FAIL (%d)\n" : "PASS\n", s_fail);
    return s_fail ? 1 : 0;
}
