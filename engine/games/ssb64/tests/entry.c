// entry.c — SSB64's match-start entrance (ssb64_entry.c) and the AObjEvent32 Appear motions (SKIPs without the ROM).
//
//   ssb64_entry [ROM]
//
// Claims:
//   - every fighter's Appear motions parse (ssb64_clip_load_animjoint): 120 frames (Ness: Start 40, Wait 50, End 30; Captain
//     Falcon: Start 90, End 30), none loops, and the clips of Mario, Luigi, Fox, Donkey Kong, Samus and Yoshi hide their
//     model until the frame their effect has brought it (Clip.game_flags: 25, 25, 60, 60, 20, 61);
//   - with the countdown on, two fighters of every kind pair begin in the Entry status, begin their Appear statuses on the
//     focus thread's schedule (the focus variant drawn by rng_gameplay: ticks 112 / 134, 195 / 210 or 150 / 210, whichever it
//     drew, a step apart, with World.countdown_own as ssb64sim --entry sets it; else the trimmed one, 0 and 22 / 15 / 30 later,
//     GO at 240: divergence ssb64.start.short-countdown), are not controllable, invisible or ghosts in Entry, and stand in Wait, at their spawn point,
//     facing as they were placed, when the entrance ends (before GO);
//   - the stock rules take no stock from a fighter during its entrance: Captain Falcon's Appear motion starts 4500 units
//     below and left of its spawn point, outside every stage's blast lines;
//   - the traces' own tick-by-tick comparison is tests/ssb64/entry_*.txt through tools/suite.sh.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_imagepath.h"
#include "sm_sim.h"
#include "sm_start.h"
#include "ssb64_anim.h"
#include "ssb64_game.h"
#include "ssb64_stage.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fail++; } } while (0)

// The Appear clips of fighter kind k: their lengths and hide frames, by motion (status names)
static void check_clips(const MatchAssets *a, s32 chr, s32 kind)
{
    static const s32 kHideUntil[12] = { 25, 60, 60, 20, 25, 0, 61, 0, 0, 0, 0, 0 };
    const SSB64Char *c = (const SSB64Char *)a->chars[chr];
    s32 n = 0;
    for (s32 k = 0; k < kSSB64Specials[kind].n; k++) {
        const char *name = kSSB64Specials[kind].s[k].name;
        if (strncmp(name, "Appear", 6)) continue;
        const Clip *clip = a->clips[c->clips[kSSB64Specials[kind].s[k].motion]];
        n++;
        CHECK(clip != NULL, "kind %d %s: no clip", (int)kind, name);
        if (!clip) continue;
        f32 want = 120.0F;
        if (kind == 7) want = strstr(name, "Start") ? 90.0F : 30.0F;
        if (kind == 11) want = !strcmp(name, "AppearWait") ? 50.0F : strstr(name, "End") ? 30.0F : 40.0F;
        CHECK(clip->length == want, "kind %d %s: %.1f frames, want %.0f", (int)kind, name, (double)clip->length, (double)want);
        CHECK(!clip->loops, "kind %d %s loops", (int)kind, name);
        int stream = -1;
        bool hidden0 = ssb64_clip_hidden(clip, 0.0F, &stream);
        CHECK(hidden0 == (kHideUntil[kind] > 0), "kind %d %s: hidden at frame 0 is %d", (int)kind, name, (int)hidden0);
        if (kHideUntil[kind] > 0) {
            CHECK(ssb64_clip_hidden(clip, (f32)kHideUntil[kind] - 1.0F, NULL), "kind %d %s: shown before frame %d", (int)kind, name,
                  (int)kHideUntil[kind]);
            CHECK(!ssb64_clip_hidden(clip, (f32)kHideUntil[kind], NULL), "kind %d %s: hidden at frame %d", (int)kind, name,
                  (int)kHideUntil[kind]);
        }
    }
    CHECK(n == (kind == 11 ? 5 : kind == 7 ? 4 : 2), "kind %d: %d Appear statuses", (int)kind, (int)n);
}

static void run_pair(const char *rom_err, s32 ka, s32 kb, bool own)
{
    (void)rom_err;
    MatchAssets *a = malloc(sizeof *a);
    match_assets_init(a);
    ssb64_match_begin(a);
    s32 ca = ssb64_match_add_char(a, ka), cb = ka == kb ? ca : ssb64_match_add_char(a, kb);
    char err[256];
    CHECK(ca >= 0 && cb >= 0, "kinds %d / %d did not load", (int)ka, (int)kb);
    CHECK(!ssb64_match_set_stage(a, SSB64_GR_PUPUPU, err, sizeof err), "stage: %s", err);
    ssb64_match_end(a);
    if (s_fail) return;
    check_clips(a, ca, ka);
    if (kb != ka) check_clips(a, cb, kb);

    static Sim sim;
    sim_init(&sim, a, 0, 2);
    SimSlot slots[2] = { { (CharId)ca, 0 }, { (CharId)cb, 1 } };
    CHECK(sim_start_match(&sim, slots, 2), "match did not start");
    World *w = &sim.world;
    Vec3 spawn[2];
    s32 face[2], ent[2] = { -1, -1 };
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind == SM_KIND_FIGHTER && e->fighter.port >= 0 && e->fighter.port < 2) ent[e->fighter.port] = i;
    }
    for (int p = 0; p < 2; p++) {
        CHECK(ent[p] >= 0, "no fighter for port %d", p);
        if (ent[p] < 0) return;
        spawn[p] = w->entities[ent[p]].posture.pos, face[p] = w->entities[ent[p]].posture.facing;
    }
    sim_rules_enable(&sim, 3);   // (the stock rules' own blast lines run during the entrance too)
    w->countdown_own = own;   // (the game's own schedule, as ssb64sim --entry runs it; else the trimmed one)
    sim_countdown_enable(&sim);
    const u32 base = w->tick;   // (the entrance's tick 0)
    s32 appear[2] = { -1, -1 }, wait[2] = { -1, -1 };
    InputRaw in[SM_MAX_PORTS];
    memset(in, 0, sizeof in);
    for (u32 t = 0; t < 400; t++) {
        for (int p = 0; p < 2; p++) {
            const Entity *e = &w->entities[ent[p]];
            const SSB64Ext *x = (const SSB64Ext *)e->game_ext;
            if (t == 0) CHECK(e->sm.id == SSB64_ST_ENTRY && x->is_invisible && x->is_ghost, "port %d: not in Entry at tick 0", p);
            if (appear[p] < 0 && e->sm.id >= SSB64_ST_SPECIALSTART) appear[p] = (s32)(w->tick - base) - 1;   // (seen after the step that made it)
            if (appear[p] >= 0 && wait[p] < 0 && e->sm.id == SSB64_ST_WAIT) {
                wait[p] = (s32)(w->tick - base) - 1;
                CHECK(e->posture.facing == face[p], "port %d: facing %d after the entrance, was %d", p, e->posture.facing, face[p]);
                CHECK(e->posture.pos.x == spawn[p].x && e->posture.pos.y == spawn[p].y, "port %d: not at its spawn point", p);
                CHECK(!x->is_ghost && !x->is_invisible && e->situation == SM_GROUND, "port %d: still a ghost, invisible or airborne", p);
            }
        }
        sim_step(&sim, in);
    }
    CHECK(appear[0] >= 0 && appear[1] >= 0 && wait[0] >= 0 && wait[1] >= 0, "kinds %d / %d: Appear %d %d, Wait %d %d", (int)ka, (int)kb,
          appear[0], appear[1], wait[0], wait[1]);
    if (appear[0] >= 0 && appear[1] >= 0) {
        s32 d = appear[1] - appear[0];
        s32 f = appear[0];   // own: 112 (22 apart), 195 (15 apart) or 150 (60 apart); trimmed: 0, then 22 / 15 / 30 apart
        if (own)
            CHECK((f == 112 && d == 22) || (f == 195 && d == 15) || (f == 150 && d == 60), "Appear at %d and %d: not a focus variant's schedule",
                  appear[0], appear[1]);
        else
            CHECK(f == 0 && (d == 22 || d == 15 || d == 30), "Appear at %d and %d: not a trimmed focus variant's schedule", appear[0], appear[1]);
    }
    for (int p = 0; p < 2; p++) CHECK(w->rules.stocks[p] == 3 && w->rules.kos[p] == 0, "port %d: kind %d lost a stock in its entrance (stocks %d)", p, (int)(p ? kb : ka), (int)w->rules.stocks[p]);
    const s32 go = (s32)w->go_tick;   // (own: 390; ours: 240, divergence ssb64.start.short-countdown)
    CHECK(go == (own ? 390 : 240), "GO at %d", go);
    CHECK(wait[0] < go && wait[1] < go, "the entrance ends at %d / %d, after GO (%d)", wait[0], wait[1], go);
}

int main(int argc, char **argv)
{
    const char *rom = argc > 1 ? argv[1] : SM_IMAGE_SSB64();
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    static const s32 kPairs[6][2] = { { 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 }, { 8, 9 }, { 10, 11 } };
    for (int i = 0; i < 6; i++) run_pair(rom, kPairs[i][0], kPairs[i][1], true), run_pair(rom, kPairs[i][0], kPairs[i][1], false);
    if (s_fail) {
        printf("%d failures\n", s_fail);
        return 1;
    }
    printf("ok: the Appear motions of all 12 fighters parse and 6 pairs enter and end in Wait (the game's own schedule and the trimmed one)\n");
    return 0;
}
