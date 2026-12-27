// melee_boss_kb — what Master Hand's moves do to a fighter, and the pieces the playtest found wrong (research/melee/boss.md §7):
//   kb       every hit of the boss on a Fox at 0% and at 150%: the knockback is one of the boss's active hitboxes' own value by the decomp's formula
//            (ftcoll.c:ftColl_80079AB0, melee_knockback_at) at that percent; a hitbox with weight-set knockback (wkb != 0, most of PlMh.dat's) is the
//            same at both percents, any other grows with it. (The playtest's "barely any knockback at 180%" is the data's: wkb moves, and the spikes a
//            grounded fighter bounces off.)
//   beams    the four finger beams stand on four different finger joints (the decomp indexes Fighter.parts by joint, not by part: they had all sat on
//            joint 0), each from its finger to the floor or 500 out
//   bullets  a bullet starts at a knuckle and its model is turned a quarter about Y towards the facing (itmasterhandbullet.c:it_802F0BE8)
//   grab     a still fighter is caught (Wait1_1 -> Grab -> Squeezing0 -> Squeeze -> Throw / Slam), hidden in the fist (state 328) and thrown with damage;
//            a fighter mashing A gets out (the hand's Cancel, the fighter's CaptureWait, then its CaptureCut)
// SKIPs (passes) without the disc. `boss_kb PCT` prints the knockbacks of a fight at that percent.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_ft_masterhand.h"
#include "melee_game.h"
#include "melee_hit.h"
#include "melee_item.h"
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
static s32 s_fox, s_mh;

static Entity *start(u32 seed, f32 x)
{
    sim_init(&s_s, &s_a, seed, 4 + 16);
    World *w = &s_s.world;
    w->tick = (u32)-1;
    Entity *f = melee_spawn_fighter(w, (CharId)s_fox, 0, v3(x, 0, 0), 1);
    melee_ext(f)->in.disabled = 0;
    player_add_body(w, f, SM_BODY_LEADER);
    return melee_boss_spawn(w, (CharId)s_mh, 2, 0);
}

// --- kb ---------------------------------------------------------------------------------------------------------------

typedef struct Seen { f32 kb, kbg, wkbv, bkb, dmg; bool wkb; int n, state; } Seen;   // per (state, hitbox data)
#define NSEEN 1200

// A 12000-tick fight against a Fox that is put back (copy of its state after it landed) after every hit, at `pct`: per boss state, the
// knockback of its hits and whether every hitbox it had out had weight-set knockback. `bad`: hits whose knockback no active hitbox gives.
static void fight(f32 pct, Seen seen[NSEEN], int *bad, int *hits)
{
    Entity *m = start(1, -40.0F);
    World *w = &s_s.world;
    InputRaw in[SM_MAX_PORTS];
    memset(in, 0, sizeof in);
    Entity fox0;
    bool again = false;
    *bad = *hits = 0;
    for (int t = 0; t < 12000; t++) {
        sim_step(&s_s, in);
        Entity *f = &w->entities[0];
        if (t == 60) fox0 = *f;
        bool restore = t > 60 && (again || f->sm.id != fox0.sm.id);
        for (u32 i = 0; i < w->hitlog.n; i++) {
            HitEvent *e = &w->hitlog.ev[i];
            if (e->kind != SM_HEV_DAMAGE || e->attacker < 0) continue;
            const Entity *atk = &w->entities[e->attacker];
            if (atk != m && !(atk->kind == SM_KIND_ARTICLE && melee_item_owner(w, atk) == m)) continue;   // the hand's, or its beams' and bullets'
            again = true;
            (*hits)++;
            bool match = false;
            const Hitbox *hit = NULL;
            for (int k = 0; k < SM_HITBOXES; k++) {
                const Hitbox *h = &atk->hit.hb[k];
                if (h->state == SM_HB_OFF) continue;
                f32 kb = melee_knockback_at(w, f, h->kbg, h->wkb, h->bkb, h->damage, pct, h->damage);
                if (kb - e->knockback < 0.01F && e->knockback - kb < 0.01F) match = true, hit = h;
            }
            bool throw_ = m->sm.id == 379 || m->sm.id == 380;   // (the throw's own data, not a hitbox's)
            if (!match && !throw_) (*bad)++;
            if (hit) {
                // one slot per (state, hitbox data): the first free one, or the one with the same data
                int state = atk != m ? 999 : (int)m->sm.id;   // (999: the beams' and bullets')
                for (int q = 0; q < NSEEN; q++) {
                    Seen *s = &seen[q];
                    if (s->n && !(s->state == state && s->kbg == hit->kbg && s->wkbv == hit->wkb && s->bkb == hit->bkb && s->dmg == hit->damage)) continue;
                    s->kb = e->knockback, s->kbg = hit->kbg, s->wkbv = hit->wkb, s->bkb = hit->bkb, s->dmg = hit->damage, s->wkb = hit->wkb != 0.0F, s->state = state, s->n++;
                    break;
                }
            }
        }
        if (restore) *f = fox0, again = false;
        f->fighter.percent = pct;
    }
}

// --- grab -------------------------------------------------------------------------------------------------------------

// Fox at x, the boss with `seed`, Fox pressing A every other tick when `mash`; true when a grab of the boss's was caught and what became of it.
typedef struct GrabRun { bool squeezed, hidden, thrown, cancelled, released; f32 percent; } GrabRun;
static GrabRun grab_run(u32 seed, bool mash)
{
    GrabRun g = { 0 };
    Entity *m = start(seed, -40.0F);
    World *w = &s_s.world;
    InputRaw in[SM_MAX_PORTS];
    memset(in, 0, sizeof in);
    bool held = false;
    for (int t = 0; t < 30000; t++) {
        memset(in, 0, sizeof in);
        if (mash && held) in[0].buttons = (t & 1) ? SM_BTN_A : 0;
        sim_step(&s_s, in);
        Entity *f = &w->entities[0];
        s32 ms = m->sm.id, fs = f->sm.id;
        if (ms == 378) g.squeezed = true;                                    // Squeeze
        if (fs == 328) g.hidden = held = true;                               // CaptureDamageMasterHand
        if (ms == 375 && held) g.cancelled = true;                           // Cancel
        if (g.squeezed && (ms == 379 || ms == 380) && held && fs != 328 && fs != 329 && fs != 327) g.thrown = true;   // Throw / Slam: it left the fist (ThrownMasterHand, then its launch)
        if (g.cancelled && fs != 328 && fs != 329 && fs != 327 && !melee_ext(f)->invisible) g.released = true;
        if (g.thrown && f->fighter.percent > 0.0F) g.percent = f->fighter.percent;
        if (!held) f->fighter.percent = 0.0F;
        // a fighter that was not in the fist is put back on the floor when the hand hurts it elsewhere
        if (!held && (f->kind != SM_KIND_FIGHTER || f->posture.pos.y < -50.0F || f->posture.pos.x < -120.0F || f->posture.pos.x > 120.0F))
            return g;
        if ((mash && g.released) || (!mash && g.thrown && (ms == 341 || ms == 342))) break;
    }
    return g;
}

int main(int argc, char **argv)
{
    char err[256];
    if (melee_open(SM_IMAGE_MELEE(), err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    match_assets_init(&s_a);
    if (melee_match_begin(&s_a, err, sizeof err)) return 1;
    s_fox = melee_match_add_char(&s_a, 1);
    s_mh = melee_match_add_char(&s_a, MELEE_FT_MASTERHAND);
    if (melee_match_set_stage(&s_a, "last", err, sizeof err)) return 1;
    melee_match_end(&s_a);

    static Seen k0[NSEEN], k1[NSEEN];
    int bad0, bad1, h0, h1;
    f32 pct = argc > 1 ? (f32)atof(argv[1]) : 150.0F;
    fight(0.0F, k0, &bad0, &h0);
    fight(pct, k1, &bad1, &h1);
    int moves = 0;
    for (int i = 0; i < NSEEN; i++) {
        if (!k0[i].n) continue;
        // the same hitbox data in the other fight
        const Seen *o = NULL;
        for (int j = 0; j < NSEEN && !o; j++)
            if (k1[j].n && k1[j].state == k0[i].state && k1[j].kbg == k0[i].kbg && k1[j].wkbv == k0[i].wkbv && k1[j].bkb == k0[i].bkb && k1[j].dmg == k0[i].dmg) o = &k1[j];
        if (!o) continue;
        moves++;
        if (argc > 1) printf("  state %d (kbg %.0f wkb %.0f bkb %.0f, %.0f%%): kb %.1f -> %.1f%s\n", k0[i].state, k0[i].kbg, k0[i].wkbv, k0[i].bkb, k0[i].dmg, k0[i].kb, o->kb, k0[i].wkb ? " (weight-set)" : "");
        if (k0[i].wkb) CHECK(k0[i].kb - o->kb < 0.01F && o->kb - k0[i].kb < 0.01F, "state %d: weight-set knockback moved with the percent (%.1f -> %.1f)", k0[i].state, k0[i].kb, o->kb);
        else CHECK(o->kb > k0[i].kb, "state %d: knockback did not grow with the percent (%.1f -> %.1f)", k0[i].state, k0[i].kb, o->kb);
    }
    CHECK(h0 >= 8 && h1 >= 8, "too few hits (%d, %d)", h0, h1);
    CHECK(bad0 == 0 && bad1 == 0, "%d / %d hits had a knockback no active hitbox gives by the decomp's formula", bad0, bad1);
    printf("  kb: %d moves hit Fox at 0%% and %.0f%%, every knockback is a hitbox's by the formula\n", moves, pct);

    // beams: states 362 / 363, the four items' capsules
    {
        Entity *m = start(1, -40.0F);
        World *w = &s_s.world;
        InputRaw in[SM_MAX_PORTS];
        memset(in, 0, sizeof in);
        int checked = 0;
        for (int t = 0; t < 30000 && checked < 3; t++) {
            sim_step(&s_s, in);
            w->entities[0].fighter.percent = 0.0F;
            if ((m->sm.id != 362 && m->sm.id != 363) || t % 20) continue;
            Vec3 a[4], b[4];
            int n = 0;
            for (s32 i = 0; i < w->nentities && n < 4; i++) {
                Entity *it = &w->entities[i];
                if (it->kind != SM_KIND_ARTICLE) continue;
                const MeleeItem *mi = melee_item(it);
                if (!mi->cap_on) continue;
                a[n] = mi->cap_a, b[n] = mi->cap_b, n++;
            }
            if (n < 4) continue;
            checked++;
            for (int i = 0; i < 4; i++)
                for (int j = i + 1; j < 4; j++) {
                    f32 d = sm_absf(a[i].x - a[j].x) + sm_absf(a[i].y - a[j].y);
                    CHECK(d > 0.5F, "beams %d and %d start at the same place", i, j);
                }
            for (int i = 0; i < 4; i++) {
                f32 reach = sm_sqrtf((a[i].x - m->posture.pos.x) * (a[i].x - m->posture.pos.x) + (a[i].y - m->posture.pos.y) * (a[i].y - m->posture.pos.y));
                CHECK(reach < 90.0F, "a beam starts %.0f from the hand", reach);
                f32 len = sm_sqrtf((a[i].x - b[i].x) * (a[i].x - b[i].x) + (a[i].y - b[i].y) * (a[i].y - b[i].y));
                CHECK(len > 1.0F && len <= 501.0F, "a beam is %.0f long", len);
            }
        }
        CHECK(checked >= 3, "the beams were never out (%d looks)", checked);
        printf("  beams: four fingers, each a beam to the floor or its end\n");
    }

    // bullets: a bullet item turned a quarter round, at a knuckle
    {
        start(1, -40.0F);
        World *w = &s_s.world;
        InputRaw in[SM_MAX_PORTS];
        memset(in, 0, sizeof in);
        int seen = 0;
        for (int t = 0; t < 40000 && seen < 4; t++) {
            sim_step(&s_s, in);
            w->entities[0].fighter.percent = 0.0F;
            for (s32 i = 0; i < w->nentities; i++) {
                Entity *it = &w->entities[i];
                if (it->kind != SM_KIND_ARTICLE || it->art.kind != IT_MH_BULLET) continue;
                const MeleeItem *mi = melee_item(it);
                if (mi->rot.y == 0.0F) continue;   // (a bullet is checked once, on its first tick)
                CHECK(sm_absf(sm_absf(mi->rot.y) - 1.5707964F) < 1e-3F, "a bullet's model is turned %.3f", mi->rot.y);
                CHECK(mi->rot.y * (f32)it->posture.facing > 0.0F, "a bullet's turn does not follow its facing");
                seen++;
            }
        }
        CHECK(seen >= 4, "no bullets were fired (%d)", seen);
        printf("  bullets: %d bullet ticks seen, the model turned a quarter round towards the facing\n", seen);
    }

    // the grab: a fighter standing still, one mashing
    {
        GrabRun g = { 0 };
        for (u32 seed = 1; seed < 40 && !g.thrown; seed++) g = grab_run(seed, false);
        CHECK(g.squeezed && g.hidden && g.thrown, "the grab on a still fighter: squeezed %d, hidden in the fist %d, thrown %d", g.squeezed, g.hidden, g.thrown);
        CHECK(g.percent > 0.0F, "the thrown fighter took no damage (%.1f%%)", g.percent);
        GrabRun h = { 0 };
        for (u32 seed = 1; seed < 40 && !h.released; seed++) h = grab_run(seed, true);
        CHECK(h.hidden && h.cancelled && h.released, "the grab on a mashing fighter: hidden %d, Cancel %d, released %d", h.hidden, h.cancelled, h.released);
        printf("  grab: still fighter caught, hidden, thrown for %.0f%%; a mashing one hidden, then out through Cancel\n", g.percent);
    }
    printf(s_fail ? "FAIL (%d)\n" : "PASS\n", s_fail);
    return s_fail != 0;
}
