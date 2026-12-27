// frontend_turbo — Project M's Turbo Mode in the Melee module (World.rules.turbo; melee_states.c melee_turbo_cancel): once a move has connected, the first
// frame out of hitlag the attacker acts into any action the pad asks, through Wait's gates (ground) or Fall's (air). Fox against a standing Marth on Final
// Destination; SKIPs without the Melee disc.
//   1. OFF (the game's rule): a jab that connects is not left (a dash input after the hitlag changes nothing: the jab runs out), an aerial likewise;
//   2. ON: the ground jab that connects is left for a dash, a jump, a wavedash's jump + air dodge, another attack (a tilt); an aerial that connects for an
//      air dodge, a double jump, another aerial; a multi-hit move from its first connect (the first hit of dair);
//   3. a whiff is never cancellable; a shield hit is not unless the shield bit is set (turbo & 2);
//   4. the same run twice is the same (checksums), and the rule changes nothing of a run with no hit (a run that never connects is bit-identical OFF/ON);
//   5. TURBO-ALWAYS (turbo & 4, the timing-test mode): a move is left at ANY frame, whiff or hit, by a NEW input (a button newly pressed, a stick newly
//      leaving its deadzone), from its first frame; a button merely held from before never retriggers; an aerial leaves for an air dodge on its first
//      frame; with the bit off (0, or 1 alone) none of it happens; a run with no new input is bit-identical with the bit on and off.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fsession.h"
#include "gamedata.h"
#include "melee_game.h"

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

static FSession *make_match(u32 seed)
{
    FSession *fs = calloc(1, sizeof *fs);
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;
    fsession_init(fs, &s_content, (FSessionAssets){ get_assets, &s_cache }, seed);
    fsession_set_room(fs, 3);
    MenuState *m = &fs->st.menus;
    const char *ids[2] = { "fox", "marth" };
    for (s32 p = 0; p < 2; p++) m->active[p] = m->ready[p] = 1, m->pick[p] = (s16)session_cell_find_in(&s_content, ids[p], MGAME_MELEE), m->game[p] = MGAME_MELEE;
    s32 stage = -1;
    for (s32 i = 0; i < s_content.nstages; i++)
        if (s_content.stages[i].game == MGAME_MELEE && s_content.stages[i].ok && strstr(s_content.stages[i].label, "FINAL")) stage = i;
    m->stage = (s8)(stage >= 0 ? stage : s_content.default_stage[MGAME_MELEE]);
    m->stocks = 99;
    MatchDesc d = fsession_desc_from_menus(fs);
    fsession_start_loading(fs, &d);
    for (s32 i = 0; i < 400 && fs->st.phase != SESSION_MATCH; i++) {
        MatchKey k;
        if (fsession_pending_key(fs, &k)) asset_cache_get(&s_cache, &k, true);
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++)
            if (fsession_barrier_waiting(fs)) in[p] = pad_sys(PAD_SYS_READY);
        fsession_step(fs, in);
    }
    return fs;
}

static void step2(FSession *fs, PadFrame p0, PadFrame p1)
{
    PadFrame in[SESSION_MAX_PLAYERS];
    memset(in, 0, sizeof in);
    in[0] = p0, in[1] = p1;
    fsession_step(fs, in);
}

static const Entity *atk(const FSession *fs) { return player_active_c(&fs->sim.world, 0); }
static const Entity *vic(const FSession *fs) { return player_active_c(&fs->sim.world, 1); }

// the pair standing `dist` apart on the floor, the victim at 0 %, `turbo` set
static FSession *setup(f32 dist, u8 turbo)
{
    FSession *fs = make_match(1);
    for (s32 i = 0; i < 5; i++) step2(fs, (PadFrame){ 0 }, (PadFrame){ 0 });
    sim_place_fighter(&fs->sim, 0, -dist, 0.0F, 1);
    sim_place_fighter(&fs->sim, 1, 0.0F, 0.0F, -1);
    for (s32 i = 0; i < 90; i++) step2(fs, (PadFrame){ 0 }, (PadFrame){ 0 });
    fs->sim.world.rules.turbo = turbo;
    return fs;
}

typedef struct Obs {
    s32 hit_tick, free_tick, cancel_status, status_after[8];
    bool connected;
    u32 sum;
} Obs;

// A scripted attack at tick 0 (the pads `go` gives while the move is out), then `after` once the move has connected (the victim's percent rose) and
// the attacker is out of hitlag: held for `hold` ticks. Returns what the attacker did: the status 1, 2, 4 ticks after the input.
typedef PadFrame (*ScriptFn)(s32 t);
static Obs run_case(f32 dist, u8 turbo, ScriptFn go, PadFrame after, s32 hold, bool shield, s32 whiff_input_at)
{
    FSession *fs = setup(dist, turbo);
    Obs o;
    memset(&o, 0, sizeof o);
    o.hit_tick = o.free_tick = -1;
    const f32 p0 = vic(fs)->fighter.percent;
    s32 input_t = -1;
    for (s32 t = 0; t < 90; t++) {
        PadFrame pad = go(t), vp = { 0 };
        if (shield) vp.buttons = PAD_L, vp.l = 255;
        const Entity *a = atk(fs);
        if (!shield && vic(fs)->fighter.percent > p0 && o.hit_tick < 0) o.hit_tick = t;
        if (shield && o.hit_tick < 0 && melee_cext(a)->h.in_hitlag) o.hit_tick = t;   // (a shield hit: the attacker's hitlag, no damage)
        const bool out_of_hitlag = !melee_cext(a)->h.in_hitlag;
        if (input_t < 0 && ((o.hit_tick >= 0 && out_of_hitlag && t > o.hit_tick) || (whiff_input_at >= 0 && t >= whiff_input_at))) {
            input_t = t;
            o.free_tick = t;
        }
        if (input_t >= 0 && t < input_t + hold) pad = after;
        step2(fs, pad, vp);
        if (input_t >= 0) {
            const s32 k = t - input_t + 1;
            if (k == 1) o.cancel_status = atk(fs)->sm.id;
            if (k >= 1 && k <= 8) o.status_after[k - 1] = atk(fs)->sm.id;
        }
        if (input_t >= 0 && t > input_t + 10) break;
    }
    o.connected = o.hit_tick >= 0;
    fs->sim.world.rules.turbo = 0;   // (the rule's own byte is in the World: the comparison is of everything else)
    o.sum = (u32)sim_checksum(&fs->sim);
    fsession_free(fs);
    free(fs);
    return o;
}

static PadFrame jab_go(s32 t)
{
    PadFrame p = { 0 };
    if (t == 0) p.buttons = PAD_A;
    return p;
}
static PadFrame nair_go(s32 t)   // a short hop, the neutral air at tick 8
{
    PadFrame p = { 0 };
    if (t == 0) p.buttons = PAD_X;
    if (t == 8) p.buttons = PAD_A;
    return p;
}
static PadFrame dair_go(s32 t)
{
    PadFrame p = { 0 };
    if (t == 0) p.buttons = PAD_X;
    if (t == 8) p.cy = -127;
    return p;
}


// A scripted run: the pad of tick t from `fn`, `n` ticks, the attacker's status and frame counter after each step.
typedef struct Rec { s32 st[40], fr[40]; u32 sum; } Rec;
static Rec run_script(f32 dist, u8 turbo, ScriptFn fn, s32 n)
{
    FSession *fs = setup(dist, turbo);
    Rec r;
    memset(&r, 0, sizeof r);
    for (s32 t = 0; t < n && t < 40; t++) {
        step2(fs, fn(t), (PadFrame){ 0 });
        r.st[t] = atk(fs)->sm.id, r.fr[t] = (s32)atk(fs)->sm.frame;
    }
    fs->sim.world.rules.turbo = 0;
    r.sum = (u32)sim_checksum(&fs->sim);
    fsession_free(fs);
    free(fs);
    return r;
}
static PadFrame always_dash(s32 t)    { PadFrame p = { 0 }; if (t == 0) p.buttons = PAD_A; if (t >= 3) p.sx = 127; return p; }       // a whiffed jab, a flick at 3
static PadFrame always_jump(s32 t)    { PadFrame p = { 0 }; if (t == 0) p.buttons = PAD_A; if (t == 1) p.buttons = PAD_X; return p; }   // the jump on the jab's second frame
static PadFrame always_held(s32 t)    { PadFrame p = { 0 }; if (t < 20) p.buttons = PAD_A; return p; }                                // A held, never released
static PadFrame always_mash(s32 t)    { PadFrame p = { 0 }; if (t == 0) p.buttons = PAD_A; if (t >= 6 && t < 9) p.buttons = PAD_A, p.sx = 60; return p; }   // A, release, A + forward (a forward tilt) newly pressed at 6
static PadFrame always_air(s32 t)     { PadFrame p = { 0 }; if (t == 0) p.buttons = PAD_X; if (t == 8) p.buttons = PAD_A; if (t >= 10) p.buttons = PAD_L, p.l = 255, p.sx = 100, p.sy = -60; return p; }
static PadFrame always_none(s32 t)    { return jab_go(t); }

static bool is_attack_status(s32 s) { return s >= MS_ATTACK11 && s <= MS_ATTACKAIRLW; }

#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } else printf("ok: %s\n", msg); } while (0)

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) gamedata_arg(&paths, argc, argv, &i);
    u32 games = gamedata_open(&paths, 1u << MGAME_MELEE);
    if (!(games & (1u << MGAME_MELEE))) {
        printf("SKIP: no Melee disc\n");
        return 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
        session_content_load(&s_content, &s_manifest, games, err, sizeof err) || !(s_content.games & (1u << MGAME_MELEE))) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    int fails = 0;
    const PadFrame dash = { .sx = 127 };
    const PadFrame jump = { .buttons = PAD_X };
    const PadFrame ftilt = { .sx = 60, .buttons = PAD_A };
    const PadFrame airdodge = { .sx = 100, .sy = -60, .buttons = PAD_L };
    const PadFrame fair = { .cx = 127 };

    // 1. OFF: a connected jab runs out
    Obs a_off = run_case(12.0F, 0, jab_go, dash, 6, false, -1);
    printf("jab, OFF: connected %d at %d; statuses after a dash input: %d %d %d %d\n", a_off.connected, (int)a_off.hit_tick, a_off.status_after[0], a_off.status_after[1], a_off.status_after[2], a_off.status_after[3]);
    CHECK(a_off.connected, "OFF: the jab connects");
    CHECK(is_attack_status(a_off.status_after[0]) && is_attack_status(a_off.status_after[3]), "OFF: a dash input after the hitlag does not leave the jab");
    // 2. ON: ground
    Obs d_on = run_case(12.0F, 1, jab_go, dash, 6, false, -1);
    printf("jab, ON, dash: statuses %d %d %d %d\n", d_on.status_after[0], d_on.status_after[1], d_on.status_after[2], d_on.status_after[3]);
    CHECK(d_on.connected && d_on.status_after[0] == MS_DASH, "ON: the jab that connected is left for a dash at the first frame out of hitlag");
    Obs j_on = run_case(12.0F, 1, jab_go, jump, 3, false, -1);
    CHECK(j_on.connected && j_on.status_after[0] == MS_KNEEBEND, "ON: ... for a jump squat");
    Obs t_on = run_case(12.0F, 1, jab_go, ftilt, 4, false, -1);
    printf("jab, ON, ftilt: statuses %d %d %d %d\n", t_on.status_after[0], t_on.status_after[1], t_on.status_after[2], t_on.status_after[3]);
    CHECK(t_on.connected && (t_on.status_after[1] == MS_ATTACKS3S || t_on.status_after[2] == MS_ATTACKS3S || t_on.status_after[3] == MS_ATTACKS3S || t_on.status_after[0] == MS_ATTACKS3S), "ON: ... for a forward tilt (another attack)");
    // a wavedash: the jump squat (cancelled into), then the air dodge from the jump: two inputs in sequence
    {
        FSession *fs = setup(12.0F, 1);
        const f32 p0 = vic(fs)->fighter.percent;
        bool hit = false, went = false, dodged = false;
        s32 hit_t = -1, jump_t = -1;
        for (s32 t = 0; t < 70; t++) {
            PadFrame pad = jab_go(t);
            if (vic(fs)->fighter.percent > p0 && !hit) hit = true, hit_t = t;
            if (hit && !melee_cext(atk(fs))->h.in_hitlag && t > hit_t && jump_t < 0) jump_t = t;
            if (jump_t >= 0 && t >= jump_t && t < jump_t + 1) pad = jump;
            if (jump_t >= 0 && t >= jump_t + 3) pad = airdodge;   // (the jump squat is three ticks)
            step2(fs, pad, (PadFrame){ 0 });
            if (atk(fs)->sm.id == MS_KNEEBEND) went = true;
            if (atk(fs)->sm.id == MS_ESCAPEAIR || atk(fs)->sm.id == MS_LANDINGFALLSPECIAL) dodged = true;
        }
        CHECK(hit && went && dodged, "ON: ... a jump squat then an air dodge: a wavedash out of the connected jab");
        fsession_free(fs);
        free(fs);
    }
    // 2b. ON: air
    Obs n_off = run_case(12.0F, 0, nair_go, airdodge, 4, false, -1);
    printf("nair, OFF: connected %d; statuses after an air dodge input: %d %d %d\n", n_off.connected, n_off.status_after[0], n_off.status_after[1], n_off.status_after[2]);
    Obs ad_on = run_case(12.0F, 1, nair_go, airdodge, 4, false, -1);
    printf("nair, ON, air dodge: %d %d %d\n", ad_on.status_after[0], ad_on.status_after[1], ad_on.status_after[2]);
    CHECK(n_off.connected && !(n_off.status_after[0] == MS_ESCAPEAIR), "OFF: the connected nair is not left for an air dodge");
    CHECK(ad_on.connected && (ad_on.status_after[0] == MS_ESCAPEAIR || ad_on.status_after[1] == MS_ESCAPEAIR || ad_on.status_after[0] == MS_LANDINGFALLSPECIAL), "ON: an aerial that connected is left for an air dodge");
    Obs dj_on = run_case(12.0F, 1, nair_go, jump, 2, false, -1);
    CHECK(dj_on.connected && (dj_on.status_after[0] == MS_JUMPAERIALF || dj_on.status_after[0] == MS_JUMPAERIALB), "ON: ... for a double jump");
    Obs f_on = run_case(12.0F, 1, nair_go, fair, 2, false, -1);
    printf("nair, ON, fair: %d %d %d\n", f_on.status_after[0], f_on.status_after[1], f_on.status_after[2]);
    CHECK(f_on.connected && f_on.status_after[0] == MS_ATTACKAIRF, "ON: ... for another aerial (a forward air)");
    Obs dd_on = run_case(12.0F, 1, dair_go, airdodge, 4, false, -1);
    printf("dair, ON, air dodge: connected %d; %d %d %d\n", dd_on.connected, dd_on.status_after[0], dd_on.status_after[1], dd_on.status_after[2]);
    CHECK(dd_on.connected && (dd_on.status_after[0] == MS_ESCAPEAIR || dd_on.status_after[1] == MS_ESCAPEAIR), "ON: a multi-hit move (dair) is left from its first connect");
    // 3. a whiff, a shield hit
    Obs w_on = run_case(60.0F, 1, jab_go, dash, 8, false, 8);
    printf("jab whiff, ON: connected %d; statuses %d %d %d %d\n", w_on.connected, w_on.status_after[0], w_on.status_after[1], w_on.status_after[2], w_on.status_after[3]);
    CHECK(!w_on.connected && is_attack_status(w_on.status_after[0]) && is_attack_status(w_on.status_after[2]), "ON: a whiffed move is not cancellable");
    Obs s1 = run_case(12.0F, 1, jab_go, dash, 6, true, -1);
    printf("jab on a shield, ON (bit 0): hit %d; statuses %d %d %d\n", (int)s1.hit_tick, s1.status_after[0], s1.status_after[1], s1.status_after[2]);
    CHECK(s1.hit_tick >= 0 && is_attack_status(s1.status_after[0]) && is_attack_status(s1.status_after[2]), "ON (hits only): a shield hit is not cancellable");
    Obs s3 = run_case(12.0F, 3, jab_go, dash, 6, true, -1);
    printf("jab on a shield, ON (bits 0 and 1): hit %d; statuses %d %d %d\n", (int)s3.hit_tick, s3.status_after[0], s3.status_after[1], s3.status_after[2]);
    CHECK(s3.hit_tick >= 0 && s3.status_after[0] == MS_DASH, "ON with the shield bit: a shield hit is cancellable");
    // 4. determinism, and a run with no hit is bit-identical ON and OFF
    Obs d2 = run_case(12.0F, 1, jab_go, dash, 6, false, -1);
    CHECK(d2.sum == d_on.sum && d2.status_after[0] == d_on.status_after[0], "the same run twice is the same (checksums)");
    Obs nh_off = run_case(60.0F, 0, jab_go, dash, 8, false, 8), nh_on = run_case(60.0F, 1, jab_go, dash, 8, false, 8);
    CHECK(nh_on.sum == nh_off.sum, "a run that never connects is bit-identical with the rule on and off");
    // 5. TURBO-ALWAYS (bit 2, value 4)
    {
        Rec off = run_script(60.0F, 0, always_dash, 10), hit_only = run_script(60.0F, 1, always_dash, 10), on = run_script(60.0F, 5, always_dash, 10);
        printf("always, whiff + flick at 3: OFF st@5 %d, bit0 st@5 %d, ON st@4 %d st@5 %d\n", off.st[5], hit_only.st[5], on.st[4], on.st[5]);
        CHECK(is_attack_status(off.st[5]) && is_attack_status(hit_only.st[5]), "bit 4 off (rule off, or hits only): a whiffed jab is not left for a dash");
        CHECK(on.st[4] == MS_DASH || on.st[5] == MS_DASH, "bit 4: a whiffed jab is left for a dash by a stick flick (no hit needed)");
        Rec jump = run_script(60.0F, 5, always_jump, 8), jump_off = run_script(60.0F, 0, always_jump, 8);
        printf("always, jump on the jab's 2nd frame: ON %d %d %d, OFF %d %d %d\n", jump.st[1], jump.st[2], jump.st[3], jump_off.st[1], jump_off.st[2], jump_off.st[3]);
        CHECK(jump.st[1] == MS_KNEEBEND || jump.st[2] == MS_KNEEBEND || jump.st[3] == MS_KNEEBEND, "bit 4: ... from the move's first frames (a jump squat on the jab's second frame)");
        CHECK(is_attack_status(jump_off.st[2]), "bit 4 off: the same input does not leave the jab");
        Rec held = run_script(60.0F, 5, always_held, 14);
        bool mono = true;
        for (s32 t = 3; t < 12; t++) mono &= held.st[t] == held.st[t - 1] && held.fr[t] >= held.fr[t - 1];
        printf("always, A held: statuses %d..%d, frames %d..%d\n", held.st[3], held.st[11], held.fr[3], held.fr[11]);
        CHECK(is_attack_status(held.st[5]) && mono, "bit 4: a button merely held does not retrigger (the jab runs on, its frame counter never restarts)");
        Rec mash = run_script(60.0F, 5, always_mash, 14), mash_off = run_script(60.0F, 0, always_mash, 14);
        printf("always, A, release, A + forward at 6: ON st@7 %d (frame %d), OFF st@7 %d\n", mash.st[7], mash.fr[7], mash_off.st[7]);
        CHECK(mash.st[7] == MS_ATTACKS3S && mash.fr[7] < mash.fr[5], "bit 4: a NEW press of A (with the stick forward) leaves the jab for a forward tilt");
        CHECK(mash_off.st[7] != MS_ATTACKS3S, "bit 4 off: the same new press does not (the jab's own combo window decides)");
        Rec air = run_script(60.0F, 5, always_air, 16), air_off = run_script(60.0F, 0, always_air, 16);
        printf("always, nair + air dodge at 10: ON %d %d %d, OFF %d %d %d\n", air.st[10], air.st[11], air.st[12], air_off.st[10], air_off.st[11], air_off.st[12]);
        CHECK(air.st[10] == MS_ESCAPEAIR || air.st[11] == MS_ESCAPEAIR || air.st[12] == MS_LANDINGFALLSPECIAL, "bit 4: a whiffed aerial is left for an air dodge");
        CHECK(!(air_off.st[10] == MS_ESCAPEAIR || air_off.st[11] == MS_ESCAPEAIR), "bit 4 off: the aerial is not left");
        // a connected jab with only bit 4 (+ bit 0 for the connect) is still cancellable by a new input; bits 0 and 1 are unchanged (above)
        Rec none_on = run_script(12.0F, 4, always_none, 30), none_off = run_script(12.0F, 0, always_none, 30);
        CHECK(none_on.sum == none_off.sum, "bit 4: a run with no new input after the move starts is bit-identical with the bit on and off");
        Rec again = run_script(60.0F, 5, always_dash, 10);
        CHECK(again.sum == on.sum, "bit 4: the same run twice is the same");
    }
    printf(fails ? "FAILED (%d)\n" : "PASSED\n", fails);
    return fails != 0;
}
