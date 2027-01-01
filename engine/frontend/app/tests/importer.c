// app_importer — the background importer's threads and domain locks (engine/frontend/app/importer.c): two match-asset builds of
// the same cross-game fighters on two games' stages run one after the other instead of each holding one game's lock and waiting
// for the other's (the PC's netplay load that waited for good, 2026-12-31: an Ultimate-stage build held Ultimate and waited for
// Melee, a Melee-stage build of the same fighters held Melee and waited for Ultimate); importer_lock_report names what holds and
// what waits, and calls such a cycle a deadlock. A build blocked on its second game's lock gets it once the job running there ends,
// not after that game's whole queue (ImportQueue.waited: the PC's Melee-stage build that waited 16 s behind Ultimate's imports). Headless, no game data: the builds are stand-ins that take the key's locks
// (asset_key_lock) as asset_cache_build_detached does.
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "importer.h"
#include "sm_assets.h"
#include "sm_lock.h"

static int s_fail;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_fail++; } } while (0)

// Ultimate's Ness and Melee's Falco, on `stage_game`'s stage 0.
static MatchKey key_on(s32 stage_game)
{
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = stage_game;
    k.nchars = 2;
    k.games[0] = SM_GAME_ULTIMATE, k.kinds[0] = 9;
    k.games[1] = SM_GAME_MELEE, k.kinds[1] = 20;
    for (s32 i = 2; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    return k;
}

typedef struct Build {
    ImportTask t;
    MatchKey key;
    SDL_AtomicInt *started;
    SDL_AtomicInt ran;
} Build;

// The stand-in build: once the job runs (its domain's lock held by the importer), it waits for the other build to start too (at
// most 1 s: builds that share a domain never run together), then takes every lock of its key and holds them a moment.
static void build_run(ImportTask *t)
{
    Build *b = (Build *)t;
    SDL_AddAtomicInt(b->started, 1);
    for (int i = 0; i < 100 && SDL_GetAtomicInt(b->started) < 2; i++) SDL_Delay(10);
    asset_key_lock(&b->key);
    SDL_Delay(20);
    asset_key_unlock(&b->key);
    SDL_SetAtomicInt(&b->ran, 1);
}
static void build_done(ImportTask *t) { (void)t; }
static void build_drop(ImportTask *t) { (void)t; }

// A queued import of one game: holds its domain (the importer's) for 30 ms and counts itself done.
typedef struct Slow {
    ImportTask t;
    SDL_AtomicInt *done;
} Slow;
static void slow_run(ImportTask *t)
{
    SDL_Delay(30);
    SDL_AddAtomicInt(((Slow *)t)->done, 1);
}

// The cross-game build: holds its own domain (Melee's, the importer's), then takes Ultimate's while Ultimate's jobs run, and notes
// how many of them had ended when it got the lock.
typedef struct Cross {
    ImportTask t;
    SDL_AtomicInt *slow_done;
    SDL_AtomicInt got_after, ran;
} Cross;
static void cross_run(ImportTask *t)
{
    Cross *c = (Cross *)t;
    while (SDL_GetAtomicInt(c->slow_done) < 1) SDL_Delay(1);   // (Ultimate's queue under way)
    sm_lock(SM_GAME_ULTIMATE);
    SDL_SetAtomicInt(&c->got_after, SDL_GetAtomicInt(c->slow_done));
    sm_unlock(SM_GAME_ULTIMATE);
    SDL_SetAtomicInt(&c->ran, 1);
}

static void submit(Importer *im, Build *b, s32 stage_game, s32 domain, SDL_AtomicInt *started, u64 key)
{
    memset(b, 0, sizeof *b);
    b->key = key_on(stage_game);
    b->started = started;
    b->t.key = key;
    b->t.domain = domain;
    b->t.run = build_run, b->t.done = build_done, b->t.drop = build_drop;
    snprintf(b->t.what, sizeof b->t.what, "match assets, game %d stage 0", (int)stage_game);
    CHECK(importer_submit(im, &b->t, IQ_PRIO_NOW, true));
}

// Pumps until both builds ran or `ms` passed; whether they did.
static bool wait_both(Importer *im, Build *a, Build *b, u32 ms)
{
    const u64 t0 = SDL_GetTicksNS();
    while (SDL_GetTicksNS() - t0 < (u64)ms * 1000000ull) {
        importer_pump(im, ~0ull, 0.0);
        if (SDL_GetAtomicInt(&a->ran) && SDL_GetAtomicInt(&b->ran)) return true;
        SDL_Delay(5);
    }
    return false;
}

int main(void)
{
    // The domain a key's build runs in: the first game its locks are taken in (SmGame order), whatever the stage's game.
    MatchKey ku = key_on(SM_GAME_ULTIMATE), km = key_on(SM_GAME_MELEE), kb = key_on(SM_GAME_BRAWL);
    CHECK(asset_key_first_game(&ku) == SM_GAME_MELEE);
    CHECK(asset_key_first_game(&km) == SM_GAME_MELEE);
    CHECK(asset_key_first_game(&kb) == SM_GAME_MELEE);
    MatchKey ko;
    memset(&ko, 0, sizeof ko);
    ko.stage_game = SM_GAME_SM4SH;
    CHECK(asset_key_first_game(&ko) == SM_GAME_SM4SH);   // (no fighter: its stage's)
    ko.nchars = 1, ko.games[0] = SM_GAME_ULTIMATE;
    CHECK(asset_key_first_game(&ko) == SM_GAME_SM4SH);

    Importer *im = importer_create(4);
    char rep[1200];
    importer_lock_report(rep, sizeof rep);
    CHECK(!strcmp(rep, "no domain held"));

    // The two builds as the app submits them now (assetjobs.c): both in the first game's domain, so one at a time, and both finish.
    static Build a, b;
    SDL_AtomicInt started;
    SDL_SetAtomicInt(&started, 0);
    submit(im, &a, SM_GAME_ULTIMATE, asset_key_first_game(&ku), &started, 0x1001);
    submit(im, &b, SM_GAME_MELEE, asset_key_first_game(&km), &started, 0x1002);
    const bool both = wait_both(im, &a, &b, 10000);
    CHECK(both);
    if (!both) {
        importer_lock_report(rep, sizeof rep);
        printf("  locks: %s\n", rep);
    }
    for (int i = 0; i < 200; i++) {   // (a job's domain is let go just after its run returns)
        importer_lock_report(rep, sizeof rep);
        if (!strcmp(rep, "no domain held")) break;
        SDL_Delay(5);
    }
    CHECK(!strcmp(rep, "no domain held"));

    // A build waiting for its second game's lock while that game's queue runs: it gets the lock after the running job (and at most one
    // that started as it began to wait), not after the queue (24 jobs of 30 ms).
    {
        static Slow sl[24];
        static Cross cr;
        SDL_AtomicInt slow_done;
        SDL_SetAtomicInt(&slow_done, 0);
        for (int i = 0; i < 24; i++) {
            memset(&sl[i], 0, sizeof sl[i]);
            sl[i].done = &slow_done;
            sl[i].t.key = 0x3000 + (u64)i, sl[i].t.domain = SM_GAME_ULTIMATE;
            sl[i].t.run = slow_run, sl[i].t.done = build_done, sl[i].t.drop = build_drop;
            CHECK(importer_submit(im, &sl[i].t, IQ_PRIO_MATCH, true));
        }
        memset(&cr, 0, sizeof cr);
        cr.slow_done = &slow_done;
        cr.t.key = 0x3100, cr.t.domain = SM_GAME_MELEE;
        cr.t.run = cross_run, cr.t.done = build_done, cr.t.drop = build_drop;
        CHECK(importer_submit(im, &cr.t, IQ_PRIO_NOW, true));
        const u64 t0 = SDL_GetTicksNS();
        while (SDL_GetTicksNS() - t0 < 5000000000ull && SDL_GetAtomicInt(&slow_done) < 24) importer_pump(im, ~0ull, 0.0), SDL_Delay(5);
        CHECK(SDL_GetAtomicInt(&cr.ran));
        printf("the cross-game build got its second lock after %d of Ultimate's 24 queued jobs\n", SDL_GetAtomicInt(&cr.got_after));
        CHECK(SDL_GetAtomicInt(&cr.got_after) <= 3);
    }

    // The same builds in their stages' domains (the app before): each holds its stage's game and waits for the other's. The report
    // must name it. The two workers stay blocked for good, so the test ends here without destroying the importer.
    static Build c, d;
    SDL_SetAtomicInt(&started, 0);
    submit(im, &c, SM_GAME_ULTIMATE, SM_GAME_ULTIMATE, &started, 0x2001);
    submit(im, &d, SM_GAME_MELEE, SM_GAME_MELEE, &started, 0x2002);
    bool dead = false;
    for (int i = 0; i < 500 && !dead; i++) {
        SDL_Delay(10);
        dead = importer_lock_report(rep, sizeof rep);
    }
    printf("the stage-domain builds: %s\n", rep);
    CHECK(dead);
    CHECK(strstr(rep, "DEADLOCK") != NULL);
    CHECK(strstr(rep, "match assets, game 5 stage 0") != NULL && strstr(rep, "match assets, game 2 stage 0") != NULL);
    CHECK(strstr(rep, "WAITS for domain 2") != NULL && strstr(rep, "WAITS for domain 5") != NULL);

    printf("%s\n", s_fail ? "app_importer: FAILED" : "app_importer: ok");
    fflush(stdout);
    _Exit(s_fail ? 1 : 0);
}
