// melee_boss — Master Hand and Crazy Hand (melee_ft_masterhand.c, melee_ft_crazyhand.c, research/melee/boss.md) on Final Destination next to a
// Fox who stands still.
//   actions  over a long fight every attack of the decomp's selection tables starts, and each returns to Wait (341 / 342) within a bound; for each
//            hand alone, and the combined attacks (Crazy Hand 377..379 with Master Hand 382..384) with both;
//   seed     the attack choice is a function of the match seed (same seed: same states every tick; another seed: another sequence);
//   hp       jabs take hit points off the boss (stamina - damage, no reaction); at zero the defeat plays (phase DEFEATED, then OVER) and the hand leaves play;
//   hands    the two-hand fight: Crazy Hand is out of play until Master Hand is down to half, then enters; the fight is over when both are down;
//   grab     each hand holds a fighter that stands still (the hold's states, the throw or slam) and one that mashes A (the cancel);
//   sound    the attacks' sounds and effects reach the event stream;
//   resim    a restore and resim of 300 ticks in mid-attack is byte-identical, with both hands.
// SKIPs (passes) without the disc.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_effect.h"
#include "melee_ft_crazyhand.h"
#include "melee_ft_masterhand.h"
#include "melee_game.h"
#include "melee_sound.h"
#include "melee_specials.h"
#include "sm_imagepath.h"
#include "sm_sim.h"

static int s_fail;
#define CHECK(c, ...)                 \
    do {                              \
        if (!(c)) {                   \
            s_fail++;                 \
            printf("FAIL: ");         \
            printf(__VA_ARGS__);      \
            printf("\n");             \
        }                             \
    } while (0)

static MatchAssets s_a;
static Sim s_s;
static s32 s_fox, s_mh, s_ch;
enum { MH_TAG_CRUSH = 382, MH_TAG_APPLAUD, MH_TAG_ROCKPAPER };   // Master Hand's combined attacks (ftMh_MS_TagCrush ..)
enum { MH_BOSS = MELEE_FT_MASTERHAND + 1, CH_BOSS = MELEE_FT_CRAZYHAND + 1, HANDS_BOSS = MELEE_BOSS_HANDS + 1 };   // `--boss` kinds (the kind + 1)

// The sounds and effects the sim emitted (the id and how many times)
typedef struct Count { u32 id, n; } Count;
static Count s_sfx[256], s_gfx[256];
static u32 s_nsfx, s_ngfx;
static void tally(Count *c, u32 *n, u32 id)
{
    for (u32 i = 0; i < *n; i++)
        if (c[i].id == id) {
            c[i].n++;
            return;
        }
    if (*n < 256) c[*n] = (Count){ id, 1 }, (*n)++;
}
static u32 count_of(const Count *c, u32 n, u32 id)
{
    for (u32 i = 0; i < n; i++)
        if (c[i].id == id) return c[i].n;
    return 0;
}
static void emit(void *user, const SimEvent *ev)
{
    (void)user;
    if (ev->kind == MELEE_EV_SFX) tally(s_sfx, &s_nsfx, ev->args[MSFX_ID]);
    if (ev->kind == MELEE_EV_GFX) tally(s_gfx, &s_ngfx, ev->args[0] & 0xFFFF);
}

// A fresh match: a Fox for port 0 at fox_x and the boss `boss` (the app's --boss kind + 1) at the stamina `hp` (0: Normal's)
static Entity *start_boss(u32 seed, s32 fox_x, s32 hp, s32 boss)
{
    sim_init(&s_s, &s_a, seed, 4 + 48);
    s_s.events = (SimEventSink){ emit, NULL };
    s_nsfx = s_ngfx = 0;
    World *w = &s_s.world;
    w->tick = (u32)-1;
    Entity *f = melee_spawn_fighter(w, (CharId)s_fox, 0, v3((f32)fox_x, 0, 0), 1);
    melee_ext(f)->in.disabled = 0;
    player_add_body(w, f, SM_BODY_LEADER);
    s32 kinds[2];
    s32 n = melee_boss_kinds(boss, kinds);
    CharId chr[2] = { 0, 0 };
    for (s32 b = 0; b < n; b++) chr[b] = (CharId)(kinds[b] == MELEE_FT_MASTERHAND ? s_mh : s_ch);
    return melee_boss_start(w, boss, chr, 2, hp);
}
static Entity *start(u32 seed, s32 fox_x, s32 hp) { return start_boss(seed, fox_x, hp, MH_BOSS); }

static bool mh_attack_state(s32 id) { return id > MS_COUNT + 2 && id != 389 && id != 390 && id != 341 && id != 342 && id != 344 && id != 345; }
// (Crazy Hand's Wait, the moving Waits, the defeat and the entry; its tag wait is a wait too)
static bool ch_attack_state(s32 id) { return id > CH_WAIT2_0 && id != CH_TAGWAIT && id != CH_DAMAGE && id != CH_DAMAGE2 && id != CH_ENTRY && id != CH_WAIT1_3 && id != CH_WAIT2_1; }

static Entity *hand(s32 kind) { return melee_boss_hand(&s_s.world, kind); }
static Entity *fox(void) { return &s_s.world.entities[0]; }

// Run `ticks` with the fox pinned at x (the idle fighter is only a target) and the hands' attacks as stretches out of Wait: the states seen,
// the longest stretch of either hand out of Wait
typedef struct Run { u8 seen[2][400]; s32 worst[2]; } Run;
static void run_pinned(Run *r, s32 ticks, s32 fox_x, InputRaw *in)
{
    s32 away[2] = { 0, 0 };
    for (int t = 0; t < ticks; t++) {
        sim_step(&s_s, in);
        fox()->fighter.percent = 0;
        fox()->posture.pos.x = (f32)fox_x;
        for (int k = 0; k < 2; k++) {
            Entity *h = hand(k ? MELEE_FT_CRAZYHAND : MELEE_FT_MASTERHAND);
            if (!h || h->kind != SM_KIND_FIGHTER) {
                away[k] = 0;
                continue;
            }
            s32 id = h->sm.id;
            if (id >= MS_COUNT && id < 400) r->seen[k][id - MS_COUNT] = 1;
            away[k] = (k ? ch_attack_state(id) : mh_attack_state(id)) ? away[k] + 1 : 0;
            if (away[k] > r->worst[k]) r->worst[k] = away[k];
        }
    }
}

static int missing(const Run *r, int k, const s32 *want, unsigned n, const char *who)
{
    int m = 0;
    for (unsigned i = 0; i < n; i++)
        if (!r->seen[k][want[i] - MS_COUNT]) {
            printf("  %s: state %d never ran\n", who, (int)want[i]);
            m++;
        }
    return m;
}

// --- the grab: a fighter caught by a hand ------------------------------------------------------------------------------------------
typedef struct GrabK { s32 hand; s32 approach, grab, squeezing0, squeeze, throw_, slam, cancel, v_first, v_last, v_damage, v_wait, v_thrown; } GrabK;
static const GrabK kMhGrab = { MELEE_FT_MASTERHAND, 373, 374, 376, 378, 379, 380, 375, 327, 330, 328, 329, 330 };
static const GrabK kChGrab = { MELEE_FT_CRAZYHAND, CH_WAIT1_1, CH_GRAB, CH_SQUEEZING0, CH_SQUEEZE, CH_THROW, CH_SLAM, CH_CANCEL, CO_MS_CAPTURECH,
                               CO_MS_THROWNCH, CO_MS_CAPTUREDAMAGECH, CO_MS_CAPTUREWAITCH, CO_MS_THROWNCH };

typedef struct Grabbed { bool grab, hold, thrown, slam, throw_, cancel, released; f32 damage; s32 end; } Grabbed;

// The fox stands at -40 and is put back whenever a hit sent it away and the hand is not holding it; with `mash` it presses A as it is held.
// Stops at the hold's end (thrown and the hand back in Wait, or released by the mash).
static Grabbed run_grab(const GrabK *g, u32 seed, bool mash, s32 ticks)
{
    Entity *h = start_boss(seed, -40, 0, g->hand == MELEE_FT_CRAZYHAND ? CH_BOSS : MH_BOSS);
    Grabbed r = { 0 };
    if (!h) return r;
    InputRaw in[SM_MAX_PORTS];
    memset(in, 0, sizeof in);
    Entity fox0;
    bool have0 = false;
    s32 mashes = 0;
    for (int t = 0; t < ticks; t++) {
        Entity *f = fox();
        memset(in, 0, sizeof in);
        bool held = (s32)f->sm.id >= g->v_first && (s32)f->sm.id <= g->v_last;
        if (mash && held && (s32)f->sm.id == g->v_damage) in[0].buttons = (mashes++ & 1) ? SM_BTN_A : 0;
        sim_step(&s_s, in);
        f = fox();
        h = hand(g->hand);
        if (t == 60) fox0 = *f, have0 = true;
        s32 hs = h->sm.id, fs = f->sm.id;
        held = fs >= g->v_first && fs <= g->v_last;
        if (hs == g->grab) r.grab = true;
        if (hs == g->squeeze || fs == g->v_damage) r.hold = true;
        if (hs == g->throw_) r.throw_ = true;
        if (hs == g->slam) r.slam = true;
        // thrown: the hand's Throw / Slam ran and the fighter is out of its fist and hurt (the common Thrown state is left within the tick)
        if ((r.throw_ || r.slam) && !held && f->fighter.percent > 0.0F && !r.thrown) r.thrown = true, r.end = t;
        if (hs == g->cancel) r.cancel = true;
        if (f->fighter.percent > r.damage) r.damage = f->fighter.percent;
        if (!held && !(hs == g->squeezing0 || hs == g->squeeze || hs == g->throw_ || hs == g->slam)) {
            if (r.cancel && fs != g->v_wait && !melee_ext(f)->invisible && hs <= 342) r.released = true;
            if (r.released || (r.thrown && hs <= 342 && fs != g->v_thrown && !(f->situation == SM_AIR))) {
                if (!mash || r.released) break;
            }
            // put the fox back where it stood once the hit's reaction is over (the hand in Wait)
            if (have0 && hs <= 342 && (f->sm.id != fox0.sm.id || f->fighter.percent > 0.0F) && !r.thrown && !r.cancel) {
                *f = fox0;
            }
            f->fighter.percent = r.thrown || r.cancel ? f->fighter.percent : 0.0F;
        }
        if (r.thrown && t > r.end + 200) break;
    }
    return r;
}

int main(int argc, char **argv)
{
    (void)argc, (void)argv;
    char err[256];
    if (melee_open(SM_IMAGE_MELEE(), err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    match_assets_init(&s_a);
    if (melee_match_begin(&s_a, err, sizeof err)) return 1;
    s_fox = melee_match_add_char(&s_a, 1);
    s_mh = melee_match_add_char(&s_a, MELEE_FT_MASTERHAND);
    s_ch = melee_match_add_char(&s_a, MELEE_FT_CRAZYHAND);
    if (s_ch < 0) return printf("FAIL: no Crazy Hand data\n"), 1;
    if (melee_match_set_stage(&s_a, "last", err, sizeof err)) return 1;
    melee_match_end(&s_a);
    InputRaw in[SM_MAX_PORTS];
    memset(in, 0, sizeof in);

    // ---- Master Hand --------------------------------------------------------------------------------------------------------------
    static u8 seq[3][4000];
    u32 seeds[3] = { 1, 1, 2 };
    for (int r = 0; r < 3; r++) {
        Entity *m = start(seeds[r], -90, 0);
        CHECK(m != NULL, "no boss");
        if (!m) return 1;
        s32 n = 0;
        Run run;
        memset(&run, 0, sizeof run);
        for (int t = 0; t < 40000; t++) {
            sim_step(&s_s, in);
            Entity *f = &s_s.world.entities[0];
            f->fighter.percent = 0;   // (the idle fighter is only a target)
            f->posture.pos.x = -90;
            s32 id = m->sm.id;
            if (id >= MS_COUNT && id < 400) run.seen[0][id - MS_COUNT] = 1;
            if (n < 4000 && (n == 0 || seq[r][n - 1] != (u8)id)) seq[r][n++] = (u8)id;
            run.worst[1] = mh_attack_state(id) ? run.worst[1] + 1 : 0;   // (worst[1]: the stretch now)
            if (run.worst[1] > run.worst[0]) run.worst[0] = run.worst[1];
        }
        if (r == 0) {
            // Slap, SweepLoop, WalkLoop, RockCrushUp, PaperCrush, Poke1, Drill, BackPunch, BackCrush, BackAirplane1, FingerBeamLoop, FingerGun2; the grab starts in Wait1_1
            static const s32 kAttacks[] = { 349, 347, 351, 355, 358, 359, 354, 370, 371, 367, 362, 365, 373 };
            int miss = missing(&run, 0, kAttacks, sizeof kAttacks / sizeof *kAttacks, "master hand");
            CHECK(!miss, "%d attacks never started in 40000 ticks", miss);
            CHECK(run.worst[0] < 900, "an attack lasted %d ticks without returning to Wait", (int)run.worst[0]);
            printf("  actions: all attacks ran; the longest stretch out of Wait: %d ticks\n", (int)run.worst[0]);
        }
    }
    CHECK(!memcmp(seq[0], seq[1], 4000), "the same seed gave two different attack sequences");
    CHECK(memcmp(seq[0], seq[2], 4000), "another seed gave the same attack sequence");

    {
        Entity *m = start(1, 40, 25);
        s32 hp_prev = melee_boss_hp(&s_s.world, NULL), drops = 0, phase_seen[4] = { 0 };
        for (int t = 0; t < 6000; t++) {
            Entity *f = &s_s.world.entities[0];
            f32 dx = m->posture.pos.x - f->posture.pos.x;
            memset(in, 0, sizeof in);
            if (dx > 12 || dx < -12) in[0].stick_x = dx > 0 ? 90 : -90;
            else in[0].buttons = (t % 10) < 3 ? SM_BTN_A : 0;
            sim_step(&s_s, in);
            s32 hp = melee_boss_hp(&s_s.world, NULL);
            if (hp < hp_prev) drops++, hp_prev = hp;
            phase_seen[melee_boss_phase(&s_s.world)] = 1;
        }
        CHECK(drops >= 2, "the jabs took hit points %d times", drops);
        CHECK(hp_prev == 0 && phase_seen[MELEE_BOSS_DEFEATED] && phase_seen[MELEE_BOSS_OVER], "the defeat did not play out (hp %d)", hp_prev);
        CHECK(m->kind == SM_KIND_DORMANT, "the defeated hand is still in play");
        printf("  hp: %d hits, defeated, the hand left play, the sequence ran to OVER\n", drops);
    }
    memset(in, 0, sizeof in);

    // ---- Crazy Hand alone ---------------------------------------------------------------------------------------------------------
    static u8 cseq[3][4000];
    for (int r = 0; r < 3; r++) {
        Entity *c = start_boss(seeds[r], -90, 0, CH_BOSS);
        CHECK(c != NULL && c->kind == SM_KIND_FIGHTER, "no Crazy Hand");
        if (!c) return 1;
        if (r == 0) {
            CHECK(melee_boss_hp(&s_s.world, NULL) == 300, "the Crazy Hand alone has %d hit points, not Normal's 300", (int)melee_boss_hp(&s_s.world, NULL));
            CHECK(melee_boss_hand(&s_s.world, MELEE_FT_MASTERHAND) == NULL, "a Master Hand in the Crazy Hand's fight");
        }
        s32 n = 0, away = 0, worst = 0;
        Run run;
        memset(&run, 0, sizeof run);
        for (int t = 0; t < 40000; t++) {
            sim_step(&s_s, in);
            fox()->fighter.percent = 0;
            fox()->posture.pos.x = -90;
            s32 id = c->sm.id;
            if (id >= MS_COUNT && id < 400) run.seen[1][id - MS_COUNT] = 1;
            if (n < 4000 && (n == 0 || cseq[r][n - 1] != (u8)(id - 340))) cseq[r][n++] = (u8)(id - 340);
            away = ch_attack_state(id) ? away + 1 : 0;
            if (away > worst) worst = away;
        }
        run.worst[1] = worst;
        if (r == 0) {
            static const s32 kAttacks[] = { CH_SLAP, CH_WAITSWEEP, CH_SWEEPLOOP, CH_SWEEPWAIT, CH_WRITHE, CH_SPIDERSTART, CH_SPIDERLOOP, CH_SPIDEREND,
                                            CH_ROCKUP, CH_ROCKWAIT, CH_ROCKDOWN, CH_PAPER, CH_POKE1, CH_POKE2, CH_DRILL, CH_BEAMSTART, CH_BEAMLOOP,
                                            CH_BEAMEND, CH_BOMB, CH_WAIT1_1, CH_GRAB, CH_DISAPPEAR, CH_BACKPUNCH, CH_BACKCRUSH, CH_AIRPLANE1,
                                            CH_AIRPLANE2, CH_AIRPLANE3 };
            int miss = missing(&run, 1, kAttacks, sizeof kAttacks / sizeof *kAttacks, "crazy hand");
            CHECK(!miss, "%d of Crazy Hand's attack states never ran in 40000 ticks", miss);
            CHECK(run.worst[1] < 900, "a Crazy Hand attack lasted %d ticks without returning to Wait", (int)run.worst[1]);
            CHECK(!run.seen[1][CH_TAGWAIT - MS_COUNT], "Crazy Hand alone went to wait for a combined attack");
            printf("  crazy hand actions: all attacks ran; the longest stretch out of Wait: %d ticks\n", (int)run.worst[1]);
        }
    }
    CHECK(!memcmp(cseq[0], cseq[1], 4000), "the same seed gave two different Crazy Hand sequences");
    CHECK(memcmp(cseq[0], cseq[2], 4000), "another seed gave the same Crazy Hand sequence");

    {
        // its sounds and effects: the entry, the sweep's and the poke's cry, the beams' three loops, the bombs, the voice; the bombs' blast
        static const u32 kSfx[] = { 320002, 320007, 320004, 320005, 320006, 320003 };
        // (the stream of the last run above is the seed 2 one: all the sounds are the attack code's, whichever the seed)
        for (unsigned k = 0; k < sizeof kSfx / sizeof *kSfx; k++)
            CHECK(count_of(s_sfx, s_nsfx, kSfx[k]) > 0, "Crazy Hand never played sound %u", (unsigned)kSfx[k]);
        CHECK(count_of(s_gfx, s_ngfx, 0x410) > 0, "no bomb blast effect (0x410)");
        printf("  crazy hand sounds: %u distinct, effects: %u distinct (bomb blast %u)\n", (unsigned)s_nsfx, (unsigned)s_ngfx, (unsigned)count_of(s_gfx, s_ngfx, 0x410));
        if (getenv("IDS")) {
            for (u32 i = 0; i < s_nsfx; i++) printf(" sfx %u x%u", (unsigned)s_sfx[i].id, (unsigned)s_sfx[i].n);
            for (u32 i = 0; i < s_ngfx; i++) printf(" gfx 0x%X x%u", (unsigned)s_gfx[i].id, (unsigned)s_gfx[i].n);
            printf("\n");
        }
    }

    {
        Entity *c = start_boss(1, 40, 25, CH_BOSS);
        s32 hp_prev = melee_boss_hp(&s_s.world, NULL), drops = 0, phase_seen[4] = { 0 };
        for (int t = 0; t < 6000; t++) {
            Entity *f = &s_s.world.entities[0];
            f32 dx = c->posture.pos.x - f->posture.pos.x;
            memset(in, 0, sizeof in);
            if (dx > 12 || dx < -12) in[0].stick_x = dx > 0 ? 90 : -90;
            else in[0].buttons = (t % 10) < 3 ? SM_BTN_A : 0;
            sim_step(&s_s, in);
            s32 hp = melee_boss_hp(&s_s.world, NULL);
            if (hp < hp_prev) drops++, hp_prev = hp;
            phase_seen[melee_boss_phase(&s_s.world)] = 1;
        }
        CHECK(drops >= 2, "the jabs took Crazy Hand's hit points %d times", drops);
        CHECK(hp_prev == 0 && phase_seen[MELEE_BOSS_DEFEATED] && phase_seen[MELEE_BOSS_OVER], "Crazy Hand's defeat did not play out (hp %d)", hp_prev);
        CHECK(c->kind == SM_KIND_DORMANT, "the defeated Crazy Hand is still in play");
        printf("  crazy hand hp: %d hits, defeated, the hand left play, the sequence ran to OVER\n", drops);
    }
    memset(in, 0, sizeof in);

    // ---- both hands -----------------------------------------------------------------------------------------------------------------
    {
        Entity *m = start_boss(1, -90, 60, HANDS_BOSS);
        Entity *c = hand(MELEE_FT_CRAZYHAND);
        CHECK(m && c, "no hands (%p %p)", (void *)m, (void *)c);
        if (!m || !c) return 1;
        s32 mx = 0, cx = 0;
        CHECK(melee_boss_hand_hp(&s_s.world, MELEE_FT_CRAZYHAND, &cx) == -1, "Crazy Hand counted before it comes");
        CHECK(c->kind == SM_KIND_DORMANT, "Crazy Hand is in play from the start");
        CHECK(melee_boss_phase(&s_s.world) == MELEE_BOSS_FIGHT, "no fight at the start");
        for (int t = 0; t < 400; t++) sim_step(&s_s, in), fox()->fighter.percent = 0;
        CHECK(c->kind == SM_KIND_DORMANT, "Crazy Hand came without Master Hand being hurt");
        m->fighter.percent = 31.0F;   // 29 of 60 left: half and below
        sim_step(&s_s, in);
        CHECK(c->kind == SM_KIND_FIGHTER && c->sm.id == CH_ENTRY, "Crazy Hand did not enter (kind %d state %d)", (int)c->kind, (int)c->sm.id);
        CHECK(melee_boss_hand_hp(&s_s.world, MELEE_FT_CRAZYHAND, &cx) == 60 && cx == 60, "Crazy Hand's stamina is %d / %d, not Master Hand's 60", (int)melee_boss_hand_hp(&s_s.world, MELEE_FT_CRAZYHAND, NULL), (int)cx);
        CHECK(melee_boss_hand_hp(&s_s.world, MELEE_FT_MASTERHAND, &mx) == 29, "Master Hand's stamina %d", (int)melee_boss_hand_hp(&s_s.world, MELEE_FT_MASTERHAND, NULL));
        CHECK(melee_boss_hp(&s_s.world, &mx) == 89 && mx == 120, "the sum is %d / %d", (int)melee_boss_hp(&s_s.world, NULL), (int)mx);
        Run run;
        memset(&run, 0, sizeof run);
        run_pinned(&run, 70000, -90, in);
        static const s32 kMhTag[] = { MH_TAG_CRUSH, MH_TAG_APPLAUD, MH_TAG_ROCKPAPER };
        static const s32 kChTag[] = { CH_TAGCRUSH, CH_TAGAPPLAUD, CH_TAGROCKPAPER };
        int miss = missing(&run, 0, kMhTag, 3, "master hand (combined)") + missing(&run, 1, kChTag, 3, "crazy hand (combined)");
        CHECK(!miss, "%d combined attack states never ran in 70000 ticks", miss);
        CHECK(run.seen[1][CH_TAGWAIT - MS_COUNT], "Crazy Hand never waited for Master Hand");
        CHECK(run.worst[0] < 900 && run.worst[1] < 900, "an attack of the pair lasted %d / %d ticks without returning to Wait", (int)run.worst[0], (int)run.worst[1]);
        printf("  hands: Crazy Hand entered at half; the combined attacks ran; the longest stretch out of Wait: %d / %d\n", (int)run.worst[0], (int)run.worst[1]);
        // the fight is over when both are down: Master Hand first, then Crazy Hand
        m->fighter.percent = 60.0F;
        for (int t = 0; t < 1500 && m->kind == SM_KIND_FIGHTER; t++) sim_step(&s_s, in), fox()->fighter.percent = 0, fox()->posture.pos.x = -90;
        CHECK(m->kind == SM_KIND_DORMANT, "Master Hand did not leave play");
        CHECK(melee_boss_phase(&s_s.world) == MELEE_BOSS_FIGHT, "the fight ended with Crazy Hand still up (phase %d)", (int)melee_boss_phase(&s_s.world));
        c->fighter.percent = 60.0F;
        s32 ph[4] = { 0 };
        for (int t = 0; t < 2500; t++) {
            sim_step(&s_s, in);
            fox()->fighter.percent = 0;
            fox()->posture.pos.x = -90;
            ph[melee_boss_phase(&s_s.world)] = 1;
        }
        CHECK(ph[MELEE_BOSS_DEFEATED] && ph[MELEE_BOSS_OVER], "the fight did not run out once both hands were down");
        CHECK(c->kind == SM_KIND_DORMANT, "Crazy Hand did not leave play");
        printf("  hands: Master Hand down (fight on), Crazy Hand down (defeated, then over)\n");
    }
    {
        // Master Hand down before Crazy Hand came: the fight ends without it (fn_8017C1A4 case 3)
        Entity *m = start_boss(1, -90, 60, HANDS_BOSS);
        Entity *c = hand(MELEE_FT_CRAZYHAND);
        m->fighter.percent = 60.0F;
        s32 ph[4] = { 0 };
        for (int t = 0; t < 2500; t++) {
            sim_step(&s_s, in);
            fox()->fighter.percent = 0;
            ph[melee_boss_phase(&s_s.world)] = 1;
        }
        CHECK(c->kind == SM_KIND_DORMANT && melee_boss_hand_hp(&s_s.world, MELEE_FT_CRAZYHAND, NULL) == -1, "Crazy Hand came after Master Hand was down");
        CHECK(ph[MELEE_BOSS_DEFEATED] && ph[MELEE_BOSS_OVER], "the fight did not end with Master Hand down alone");
        printf("  hands: Master Hand down before the half: Crazy Hand never comes, the fight ends\n");
    }

    // ---- the grabs ------------------------------------------------------------------------------------------------------------------------
    static const GrabK *kGrabs[2] = { &kMhGrab, &kChGrab };
    static const char *kNames[2] = { "master hand", "crazy hand" };
    for (int k = 0; k < 2; k++) {
        const GrabK *g = kGrabs[k];
        Grabbed best = { 0 };
        u32 used = 0;
        for (u32 seed = 1; seed <= 12 && !(best.hold && best.thrown); seed++) {
            Grabbed r = run_grab(g, seed, false, 30000);
            used = seed;
            if (r.hold && (!best.hold || r.thrown)) best = r;
        }
        CHECK(best.grab && best.hold, "%s: the grab never held the fighter (seed up to %u)", kNames[k], (unsigned)used);
        CHECK(best.thrown, "%s: the held fighter was never thrown", kNames[k]);
        CHECK(best.throw_ || best.slam, "%s: neither Throw nor Slam ran", kNames[k]);
        CHECK(best.damage > 0.0F, "%s: the throw did no damage (%.1f)", kNames[k], best.damage);
        printf("  grab %-11s hold %s, %s, thrown, damage %.1f%%\n", kNames[k], best.hold ? "yes" : "NO", best.throw_ ? "throw" : "slam", best.damage);
        Grabbed bm = { 0 };
        for (u32 seed = 1; seed <= 12 && !bm.cancel; seed++) bm = run_grab(g, seed, true, 30000);
        CHECK(bm.hold && bm.cancel, "%s: the mashing fighter never forced the hand to let go (hold %d cancel %d)", kNames[k], (int)bm.hold, (int)bm.cancel);
        CHECK(bm.released, "%s: the mashing fighter was not released", kNames[k]);
        printf("  grab %-11s mashing out: cancel %s, released %s\n", kNames[k], bm.cancel ? "yes" : "NO", bm.released ? "yes" : "NO");
    }
    memset(in, 0, sizeof in);

    // ---- a mid-attack resim with both hands ---------------------------------------------------------------------------------------------
    {
        Entity *m = start_boss(3, 0, 60, HANDS_BOSS);
        m->fighter.percent = 31.0F;
        static u8 snap[SIM_STATE_MAX];
        u64 sums[400];
        for (int t = 0; t < 2500; t++) sim_step(&s_s, in);
        Entity *c = hand(MELEE_FT_CRAZYHAND);
        CHECK(c && c->kind == SM_KIND_FIGHTER, "Crazy Hand is not in the resim test");
        sim_save(&s_s, snap);
        for (int t = 0; t < 400; t++) sim_step(&s_s, in), sums[t] = sim_checksum(&s_s);
        sim_load(&s_s, snap);
        int bad = -1;
        for (int t = 0; t < 400 && bad < 0; t++) {
            sim_step(&s_s, in);
            if (sim_checksum(&s_s) != sums[t]) bad = t;
        }
        CHECK(bad < 0, "the resim with both hands differs at tick %d", bad);
        printf("  resim: 400 ticks identical with both hands\n");
        // ...and across Crazy Hand's coming: restored from before it
        start_boss(5, 0, 60, HANDS_BOSS);
        for (int t = 0; t < 900; t++) sim_step(&s_s, in);
        sim_save(&s_s, snap);
        hand(MELEE_FT_MASTERHAND)->fighter.percent = 31.0F;
        for (int t = 0; t < 400; t++) sim_step(&s_s, in), sums[t] = sim_checksum(&s_s);
        sim_load(&s_s, snap);
        hand(MELEE_FT_MASTERHAND)->fighter.percent = 31.0F;
        bad = -1;
        for (int t = 0; t < 400 && bad < 0; t++) {
            sim_step(&s_s, in);
            if (sim_checksum(&s_s) != sums[t]) bad = t;
        }
        CHECK(bad < 0, "the resim across Crazy Hand's coming differs at tick %d", bad);
        printf("  resim: across Crazy Hand's coming identical\n");
    }
    {
        start(3, 0, 0);
        static u8 snap[SIM_STATE_MAX];
        u64 sums[300];
        for (int t = 0; t < 1500; t++) sim_step(&s_s, in);
        sim_save(&s_s, snap);
        for (int t = 0; t < 300; t++) sim_step(&s_s, in), sums[t] = sim_checksum(&s_s);
        sim_load(&s_s, snap);
        int bad = -1;
        for (int t = 0; t < 300 && bad < 0; t++) {
            sim_step(&s_s, in);
            if (sim_checksum(&s_s) != sums[t]) bad = t;
        }
        CHECK(bad < 0, "the resim differs at tick %d", bad);
        printf("  resim: 300 ticks identical\n");
    }
    printf(s_fail ? "FAIL (%d)\n" : "PASS\n", s_fail);
    return s_fail != 0;
}
