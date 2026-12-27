// frontend_vmask — the video-mask stage (research/crossgame.md §21, sm_vmask.h, vmask.h):
//
//   frontend_vmask [--rom smash_64.z64] [--iso melee.iso] [--brawl-iso ...] [--sm4sh-wua ...] [--ult-arc ...]
//
// 1. Preprocessing: a clip synthesised here with ffmpeg (a white half sliding over black; no media file is checked in)
//    under /tmp/smashengine/videomask: its frame count, frame rate and known pixels at known frames; the cache file's
//    round trip; vmask_prepare reading its own entry back. SKIPs without ffmpeg.
// 2. Pure: tick -> video frame (GO, the rate, the loop); a fighter's colour through the rectangle (the 3 x 3 majority,
//    the clamp at R's edge).
// 3. In a match (masks built in memory): hysteresis (a 1-2 tick flicker doesn't swap, 3 ticks do), a swap waiting
//    while the body is locked (a down smash) and happening once it may; random play on a moving split: swaps happen,
//    each body the colour it is on, dormant bodies untouched, rollback byte-identical, a flipped input diverging.
// 4. The frontend session (the descriptor's rotations and mask, P2 a CPU): rollback identity, the checksum taking the
//    mask's hash and the hysteresis.
// SKIPs what lacks game data.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "fsession.h"
#include "gamedata.h"
#include "sm_beat.h"
#include "sm_player.h"
#include "sm_split.h"
#include "sm_vmask.h"
#include "vmask.h"

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static int s_fails;

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fails++; } } while (0)
#define DIR_OUT "/tmp/smashengine/videomask"

// --- masks built in memory ------------------------------------------------------------------------------------------

typedef struct MemMask { VMask m; u8 *bits; } MemMask;

static void mem_alloc(MemMask *mm, u32 w, u32 h, u32 num, u32 den, u32 n)
{
    mm->m = (VMask){ w, h, num, den, n, (w * h + 7) / 8, 0, NULL };
    mm->bits = calloc((size_t)n, mm->m.stride);
    mm->m.bits = mm->bits;
}
static void mem_set(MemMask *mm, u32 f, u32 x, u32 y, bool white)
{
    u32 i = y * mm->m.w + x;
    u8 *b = mm->bits + (size_t)f * mm->m.stride + (i >> 3);
    if (white) *b |= (u8)(1u << (i & 7));
    else *b &= (u8)~(1u << (i & 7));
}
static void mem_fill(MemMask *mm, u32 f, bool white)
{
    memset(mm->bits + (size_t)f * mm->m.stride, white ? 0xFF : 0x00, mm->m.stride);
}
static void mem_done(MemMask *mm) { mm->m.hash = vmask_hash(&mm->m); }

// --- 1. preprocessing -----------------------------------------------------------------------------------------------

static void test_preprocess(void)
{
    if (system("command -v ffmpeg >/dev/null 2>&1 || test -x /opt/homebrew/bin/ffmpeg") != 0) {
        printf("SKIP: preprocessing: no ffmpeg\n");
        return;
    }
    system("mkdir -p " DIR_OUT);
    const char *clip = DIR_OUT "/test_split.mp4";
    // 320 x 240 at 30 fps, 4 s: black, a 160-pixel white bar entering from the left at 80 pixels a second
    char cmd[1024];
    snprintf(cmd, sizeof cmd,
             "PATH=\"$PATH:/opt/homebrew/bin\" ffmpeg -y -nostdin -v error -f lavfi -i color=black:s=320x240:r=30:d=4 -f lavfi "
             "-i color=white:s=160x240:r=30:d=4 -filter_complex \"[0][1]overlay=x='t*80-160':y=0:shortest=1,format=yuv420p\" "
             "-c:v mpeg4 -q:v 2 '%s'",
             clip);
    if (system(cmd) != 0) {
        printf("FAIL: preprocessing: ffmpeg couldn't make the test clip\n");
        s_fails++;
        return;
    }
    VMaskFile f;
    char err[256];
    if (!vmask_decode(clip, &f, NULL, NULL, err, sizeof err)) {
        printf("FAIL: preprocessing: %s\n", err);
        s_fails++;
        return;
    }
    const VMask *m = &f.m;
    printf("preprocess: %ux%u, %u/%u fps, %u frames, hash %016llx\n", (unsigned)m->w, (unsigned)m->h, (unsigned)m->fps_num, (unsigned)m->fps_den,
           (unsigned)m->nframes, (unsigned long long)m->hash);
    CHECK(m->w == 128 && m->h == 96 && m->fps_num == 30 && m->fps_den == 1 && m->nframes == 120, "preprocess: 128x96, 30/1 fps, 120 frames");
    // frame 0: all black; frame 60 (t = 2 s): the bar on the left half; frame 119: the bar on the right half
    CHECK(!vmask_pixel(m, 0, 16, 48) && !vmask_pixel(m, 0, 112, 48), "preprocess: frame 0 black");
    CHECK(vmask_pixel(m, 60, 16, 48) && vmask_pixel(m, 60, 48, 10) && !vmask_pixel(m, 60, 100, 48), "preprocess: frame 60's left half white");
    CHECK(!vmask_pixel(m, 119, 16, 48) && vmask_pixel(m, 119, 112, 80), "preprocess: frame 119's right half white");
    // the cache file's round trip (a test file here, not the import cache)
    f.key = 0x1234;
    const char *file = DIR_OUT "/test_split.smvm";
    VMaskFile g;
    CHECK(vmask_save(&f, file) && vmask_load(&g, file, 0x1234) && g.m.hash == m->hash && g.m.nframes == m->nframes, "preprocess: the file round-trips");
    VMaskFile bad;
    CHECK(!vmask_load(&bad, file, 0x1235), "preprocess: another key misses");
    vmask_free(&g);
    // vmask_prepare: decodes into the import cache once, then reads its entry back
    VMaskFile p1, p2;
    if (vmask_prepare(clip, &p1, NULL, NULL, err, sizeof err) && vmask_prepare(clip, &p2, NULL, NULL, err, sizeof err)) {
        CHECK(p1.m.hash == m->hash && p2.m.hash == m->hash && p2.from_cache, "prepare: the same mask, the second from the cache (%s)", p2.cache_path);
        CHECK(strstr(p2.cache_path, "/videomask/") && strncmp(p2.cache_path, "/tmp", 4) != 0, "prepare: kept under the import cache, not /tmp");
        printf("prepare: %s\n", p2.cache_path);
        vmask_free(&p1);
        vmask_free(&p2);
    } else {
        printf("FAIL: prepare: %s\n", err);
        s_fails++;
    }
    vmask_free(&f);
    remove(file);
}

// --- 2. pure ----------------------------------------------------------------------------------------------------------

static Sim *bare_sim(const MemMask *mm)
{
    Sim *s = calloc(1, sizeof *s);
    s->magic = SIM_MAGIC;
    s->vmask = &mm->m;
    VmaskState *v = &s->world.vmask;
    v->on = v->have = 1;
    v->w = mm->m.w, v->h = mm->m.h, v->nframes = mm->m.nframes, v->fps_num = mm->m.fps_num, v->fps_den = mm->m.fps_den;
    v->left = -100.0F, v->top = 100.0F, v->width = 200.0F, v->height = 150.0F;
    return s;
}

static void test_pure(void)
{
    // tick -> frame: 30 fps is a frame every 2 ticks; GO shifts it; the loop wraps; 29.97 (30000/1001)
    CHECK(vmask_frame_at(0, 30, 1, 100, 0) == 0 && vmask_frame_at(0, 30, 1, 100, 1) == 0 && vmask_frame_at(0, 30, 1, 100, 2) == 1 &&
              vmask_frame_at(0, 30, 1, 100, 199) == 99 && vmask_frame_at(0, 30, 1, 100, 200) == 0,
          "frame: 30 fps, a frame every 2 ticks, looping at 100");
    CHECK(vmask_frame_at(90, 30, 1, 100, 50) == 0 && vmask_frame_at(90, 30, 1, 100, 92) == 1, "frame: 0 before GO, counted from GO");
    CHECK(vmask_frame_at(0, 30000, 1001, 100000, 60060) == 30000, "frame: 29.97 fps, 1001 s of ticks is 30000 frames");
    CHECK(vmask_frame_at(0, 60, 1, 10, 7) == 7, "frame: 60 fps, one a tick");
    // colour through R (-100..100 across, 100..-50 down; 128 x 96: 1.5625 units a pixel): a white block at pixels
    // 32..63 x 24..47, one stray white pixel at (100, 80)
    MemMask mm;
    mem_alloc(&mm, 128, 96, 60, 1, 2);
    for (u32 y = 24; y < 48; y++)
        for (u32 x = 32; x < 64; x++) mem_set(&mm, 0, x, y, true);
    mem_set(&mm, 0, 100, 80, true);
    mem_fill(&mm, 1, true);
    mem_done(&mm);
    Sim *s = bare_sim(&mm);
    const World *w = &s->world;
#define PX(px) (-100.0F + ((f32)(px) + 0.5F) * 200.0F / 128.0F)
#define PY(py) (100.0F - ((f32)(py) + 0.5F) * 150.0F / 96.0F)
    CHECK(vmask_colour_at(w, 0, PX(40), PY(30)) == 0, "colour: inside the block white");
    CHECK(vmask_colour_at(w, 0, PX(10), PY(10)) == 1, "colour: outside black");
    CHECK(vmask_colour_at(w, 0, PX(100), PY(80)) == 1, "colour: a stray white pixel loses the 3x3 vote");
    CHECK(vmask_colour_at(w, 0, PX(32), PY(30)) == 0 && vmask_colour_at(w, 0, PX(31), PY(30)) == 1,
          "colour: the block's edge column wins 6 of 9, the one outside it 3 of 9");
    CHECK(vmask_colour_at(w, 1, -500.0F, 900.0F) == 0 && vmask_colour_at(w, 0, -500.0F, 900.0F) == 1, "colour: past R the edge pixel");
    s->world.vmask.have = 0;
    CHECK(vmask_colour_at(w, 0, PX(10), PY(10)) == 0, "colour: no mask reads white");
    free(s);
    free(mm.bits);
    printf("pure: frame mapping, the colour through R and its majority\n");
}

// --- 3. in a match ----------------------------------------------------------------------------------------------------

static bool have(s32 mgame) { return (s_content.games >> mgame) & 1u; }

static bool kind_of(s32 mgame, const char *id, s32 *kind)
{
    s32 cell = session_cell_find_in(&s_content, id, mgame), e = session_cell_entry(&s_content, cell, mgame);
    if (e < 0 || !s_content.roster[e].ok) return false;
    *kind = s_content.roster[e].kind;
    return true;
}

typedef struct Fx { s32 g; const char *id; } Fx;
typedef struct Setup {
    const char *label;
    s32 sgame, stage;   // SmGame, its stage id
    Fx f[2][2];         // each player's white and black fighter
} Setup;

static const MatchAssets *setup_assets(const Setup *u, CharId chr[2][2])
{
    if (!have(u->sgame - 1)) return NULL;
    for (s32 i = 0; i <= ASSET_CACHE_KEEP_TICKS; i++) asset_cache_tick(&s_cache);
    MatchKey k;
    memset(&k, 0, sizeof k);
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    k.stage_game = u->sgame, k.stage = u->stage;
    s32 kinds[2][2];
    for (s32 p = 0; p < 2; p++)
        for (s32 j = 0; j < 2; j++) {
            if (!have(u->f[p][j].g) || !kind_of(u->f[p][j].g, u->f[p][j].id, &kinds[p][j])) return NULL;
            s32 g = fsession_sm_game(u->f[p][j].g);
            bool seen = false;
            for (s32 i = 0; i < k.nchars; i++) seen |= k.games[i] == g && k.kinds[i] == kinds[p][j];
            if (!seen && k.nchars < MATCH_KEY_CHARS) k.games[k.nchars] = g, k.kinds[k.nchars++] = kinds[p][j];
        }
    AssetEntry *e = asset_cache_get(&s_cache, &k, true);
    if (!e) return NULL;
    for (s32 p = 0; p < 2; p++)
        for (s32 j = 0; j < 2; j++) {
            s32 c = sim_char_for(e->assets, (GameId)fsession_sm_game(u->f[p][j].g), kinds[p][j]);
            if (c < 0) return NULL;
            chr[p][j] = (CharId)c;
        }
    return e->assets;
}

static Sim *vm_sim(const Setup *u, const MemMask *mm, u8 hold)
{
    CharId chr[2][2];
    const MatchAssets *a = setup_assets(u, chr);
    if (!a) {
        printf("SKIP: %s: no data\n", u->label);
        return NULL;
    }
    Sim *s = malloc(sizeof *s);
    sim_init(s, a, 1234, 0);
    SimSlot slots[2] = { { chr[0][0], 0 }, { chr[1][0], 1 } };
    char err[200];
    bool ok = sim_start_match(s, slots, 2);
    for (s32 p = 0; ok && p < 2; p++)
        if (!beat_add_rotation(s, p, &chr[p][1], 1, err, sizeof err)) printf("FAIL: %s: %s\n", u->label, err), ok = false;
    if (!ok) {
        s_fails++;
        free(s);
        return NULL;
    }
    beat_start(s, (BeatRule){ .on = 1, .mode = SM_BEAT_VIDEO });
    sim_rules_enable(s, 4);
    VmaskRule r = { .on = 1, .hold = hold };
    vmask_rule_set_hash(&r, mm->m.hash);
    vmask_start(s, &mm->m, r);
    return s;
}

static void step(Sim *s, SmPad a, SmPad b)
{
    SmPad p[2] = { a, b };
    sim_step_pads(s, p, 2);
}
static const SmPad kNone;
static SmPad stick(s8 x, s8 y, u16 buttons) { SmPad p = { x, y, 0, 0, 0, 0, buttons }; return p; }

// Hysteresis and the lock: a 60 fps mask (a frame a tick), white but for black flickers of 1 and 2 frames, then a black
// run of 3 (swaps), white again (swaps back), then a long black run that starts in a down smash (waits, then swaps).
static void test_hysteresis(const Setup *u)
{
    MemMask mm;
    const u32 N = 1200;
    mem_alloc(&mm, 128, 96, 60, 1, N);
    for (u32 f = 0; f < N; f++) mem_fill(&mm, f, true);
    // (frame f is sampled at the end of the step that starts on tick f: no countdown, GO 0)
    const u32 F1 = 300, F2 = 400, F3 = 500, F4 = 600, L0 = 800;
    mem_fill(&mm, F1, false);                                     // 1 frame
    mem_fill(&mm, F2, false), mem_fill(&mm, F2 + 1, false);       // 2 frames
    for (u32 f = F3; f < F3 + 3; f++) mem_fill(&mm, f, false);    // 3 frames: the third swaps
    for (u32 f = L0; f < L0 + 200; f++) mem_fill(&mm, f, false);  // a long run, entered in a down smash
    mem_done(&mm);
    Sim *s = vm_sim(u, &mm, 3);
    if (!s) {
        free(mm.bits);
        return;
    }
    World *w = &s->world;
    BeatPlayer *bp = &w->beat.p[0];
    char label[200];
    snprintf(label, sizeof label, "%s: hysteresis", u->label);
    while (w->tick < F1 - 5) step(s, kNone, kNone);
    CHECK(w->players[0].active == 0 && bp->swaps == 0, "%s: white fighter on white", label);
    while (w->tick < F2 + 10) step(s, kNone, kNone);
    CHECK(bp->swaps == 0 && w->vmask.p[0].flips == 0, "%s: no swap on a 1- or 2-tick flicker (swaps %u)", label, (unsigned)bp->swaps);
    while (w->tick < F3 + 2) step(s, kNone, kNone);
    CHECK(bp->swaps == 0, "%s: none after 2 black ticks", label);
    step(s, kNone, kNone);   // (the step that starts on tick F3 + 2: the third black frame)
    CHECK(bp->swaps == 1 && w->players[0].active == 1 && bp->last_swap == F3 + 3, "%s: the swap on the third black tick (%u, active %d)", label,
          (unsigned)bp->last_swap, (int)w->players[0].active);
    for (s32 t = 0; t < 4; t++) step(s, kNone, kNone);
    CHECK(bp->swaps == 2 && w->players[0].active == 0 && bp->last_swap == F3 + 6, "%s: back to white 3 ticks after (%u)", label,
          (unsigned)bp->last_swap);
    (void)F4;
    // the lock: a down smash started just before the long black run
    while (w->tick < L0 - 2) step(s, kNone, kNone);
    Entity *e = player_active(w, 0);
    step(s, stick(0, -127, SM_PAD_A), kNone);
    u16 sw = bp->swaps;
    s32 pending_seen = 0, early = 0, t = 0;
    for (; t < 200 && bp->swaps == sw; t++) {
        step(s, kNone, kNone);
        if (bp->pending) pending_seen++;
        if (bp->swaps != sw && !split_state_swappable(w, e)) early++;
    }
    CHECK(bp->swaps == sw + 1 && w->players[0].active == 1 && pending_seen >= 10 && !early && bp->late >= 1,
          "%s: the swap waited through the down smash (%d ticks pending, swapped %d ticks into the run)", label, (int)pending_seen, (int)(w->tick - L0));
    printf("%s: flickers of 1 and 2 ticks kept, 3 swapped on its third tick, back after 3; a down smash held it %d ticks\n", label,
           (int)pending_seen);
    free(s);
    free(mm.bits);
}

static u32 s_rng;
static u32 rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}

static SmPad play(const World *w, s32 port)
{
    const Entity *e = player_active_c(w, port), *o = player_active_c(w, 1 - port);
    if (!e || !o || e->kind != SM_KIND_FIGHTER || o->kind != SM_KIND_FIGHTER) return kNone;
    f32 dx = split_anchor(w, o) - split_anchor(w, e);
    // wander as much as chase, so both cross the moving split
    s32 dir = (rnd() % 100) < 50 ? (dx > 0 ? 1 : -1) : ((s32)(w->tick / 90 + (u32)port) & 1 ? 1 : -1);
    SmPad p = stick((s8)(dir * 100), 0, 0);
    u32 r = rnd() % 100;
    if (r < 4) p.buttons |= SM_PAD_X;
    else if (r < 10) p.buttons |= SM_PAD_A, p.sx = (s8)(r & 1 ? p.sx / 2 : 0);
    else if (r < 12) p.buttons |= SM_PAD_Z;
    else if (r < 14) p.buttons |= SM_PAD_B, p.sy = (s8)(r & 1 ? 127 : 0);
    else if (r < 16) p.buttons |= SM_PAD_R;
    return p;
}

// A moving split: 30 fps, a 4-second loop, white left of a boundary that sweeps across and back.
static void moving_split(MemMask *mm)
{
    mem_alloc(mm, 128, 96, 30, 1, 120);
    for (u32 f = 0; f < 120; f++) {
        u32 b = f < 60 ? f * 128 / 60 : (120 - f) * 128 / 60;
        for (u32 y = 0; y < 96; y++)
            for (u32 x = 0; x < 128; x++) mem_set(mm, f, x, y, x < b);
    }
    mem_done(mm);
}

static s32 first_diff(const u8 *a, const u8 *b, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (a[i] != b[i]) return (s32)i;
    return -1;
}

#define RB_K 7
static void random_play(const Setup *u, s32 ticks)
{
    MemMask mm;
    moving_split(&mm);
    Sim *s = vm_sim(u, &mm, 3);
    if (!s) {
        free(mm.bits);
        return;
    }
    Sim *r = malloc(sizeof *r);
    World *w = &s->world;
    size_t n = sim_state_size(s);
    u8 *ring[RB_K + 1], *a = malloc(n), *b = malloc(n);
    for (s32 i = 0; i <= RB_K; i++) ring[i] = malloc(n);
    static SmPad pads[6000][2];
    s_rng = 0x5EEDu ^ (u32)ticks;
    static u8 sleep_bytes[SM_MAX_ENTITIES][sizeof(Entity)];
    bool sleep_have[SM_MAX_ENTITIES] = { false };
    s32 bad_sleep = 0, bad_rb = 0, compared = 0, bad_colour = 0, bad_lock = 0;
    u16 last_sw[2] = { 0, 0 };
    u8 last_want[2] = { w->vmask.p[0].want, w->vmask.p[1].want };
    for (s32 t = 0; t < ticks; t++) {
        sim_save(s, ring[t % (RB_K + 1)]);
        pads[t][0] = play(w, 0);
        pads[t][1] = play(w, 1);
        Entity *before[2] = { player_active(w, 0), player_active(w, 1) };
        sim_step_pads(s, pads[t], 2);
        for (s32 p = 0; p < 2; p++) {
            const BeatPlayer *bp = &w->beat.p[p];
            // the colour wanted changes only once the new one held `hold` ticks (a shorter flicker, even one seen on
            // the tick a waiting swap goes through, leaves it)
            if (w->vmask.p[p].want != last_want[p] && w->vmask.p[p].run < w->vmask.hold) bad_colour++;
            last_want[p] = w->vmask.p[p].want;
            if (bp->swaps == last_sw[p]) continue;
            last_sw[p] = bp->swaps;
            // a swap: to the body of the colour wanted; from a swappable or carried state
            if (w->players[p].active != w->vmask.p[p].want) bad_colour++;
            if (!before[p] || before[p] == player_active(w, p) || !split_state_swappable(w, before[p])) bad_lock++;   // (the old body as it slept)
        }
        for (s32 i = 0; i < w->nentities; i++) {
            const Entity *e = &w->entities[i];
            if (e->kind != SM_KIND_DORMANT) {
                sleep_have[i] = false;
                continue;
            }
            size_t so = offsetof(Entity, hit) + offsetof(Hits, stale), se = so + sizeof(StaleQueue);
            s32 at = first_diff(sleep_bytes[i], (const u8 *)e, sizeof *e);
            if (sleep_have[i] && at >= 0 && !(e->game == SM_GAME_MELEE && (size_t)at >= so && (size_t)at < se) && bad_sleep++ < 3)
                printf("FAIL: %s: the dormant body %d changed at tick %d (byte %d)\n", u->label, (int)i, (int)t, (int)at);
            memcpy(sleep_bytes[i], e, sizeof *e);
            sleep_have[i] = true;
        }
        s32 u0 = t + 1 - RB_K;
        if (u0 < 0 || (t % 3)) continue;
        *r = *s;
        sim_load(r, ring[u0 % (RB_K + 1)]);
        for (s32 k = u0; k <= t; k++) sim_step_pads(r, pads[k], 2);
        sim_save(s, a);
        sim_save(r, b);
        compared++;
        if ((memcmp(a, b, n) || sim_checksum(s) != sim_checksum(r)) && bad_rb++ < 3)
            printf("FAIL: %s: restore at %d and resimulate to %d differs\n", u->label, (int)u0, (int)t);
    }
    s32 t0 = ticks - RB_K;
    *r = *s;
    sim_load(r, ring[t0 % (RB_K + 1)]);
    Sim *q = malloc(sizeof *q);
    *q = *r;
    for (s32 k = t0; k < ticks; k++) sim_step_pads(r, pads[k], 2);
    for (s32 k = t0; k < ticks; k++) {
        SmPad f[2] = { pads[k][0], pads[k][1] };
        // (every tick of the window, both players: one flipped tick can land in a state that ignores it, a KO's wait or an air dodge, and prove nothing)
        f[0].buttons ^= SM_PAD_A, f[0].sx = (s8)(f[0].sx ? 0 : 100);
        f[1].buttons ^= SM_PAD_A, f[1].sx = (s8)(f[1].sx ? 0 : 100);
        sim_step_pads(q, f, 2);
    }
    bool diverged = sim_checksum(q) != sim_checksum(r);
    free(q);
    const BeatState *bs = &w->beat;
    printf("%s: %d ticks on a moving split, swaps P1 %u (late %u) P2 %u (late %u), flips %u/%u, KOs %u/%u, %d resims compared\n", u->label,
           (int)ticks, (unsigned)bs->p[0].swaps, (unsigned)bs->p[0].late, (unsigned)bs->p[1].swaps, (unsigned)bs->p[1].late,
           (unsigned)w->vmask.p[0].flips, (unsigned)w->vmask.p[1].flips, (unsigned)w->rules.kos[0], (unsigned)w->rules.kos[1], (int)compared);
    CHECK(bs->p[0].swaps >= 4 && bs->p[1].swaps >= 4, "%s: both players swapped", u->label);
    CHECK(!bad_colour, "%s: every swap to the colour held (%d wrong)", u->label, (int)bad_colour);
    CHECK(!bad_lock, "%s: every swap from a swappable or carried state (%d not)", u->label, (int)bad_lock);
    CHECK(!bad_sleep, "%s: dormant bodies untouched", u->label);
    CHECK(!bad_rb, "%s: rollback identity", u->label);
    CHECK(diverged, "%s: negative control: a flipped input diverged", u->label);
    for (s32 i = 0; i <= RB_K; i++) free(ring[i]);
    free(a);
    free(b);
    free(r);
    free(s);
    free(mm.bits);
}

// --- 4. the session ---------------------------------------------------------------------------------------------------

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

static s32 content_stage(s32 mgame, s32 gkind)
{
    for (s32 i = 0; i < s_content.nstages; i++)
        if (s_content.stages[i].game == mgame && s_content.stages[i].gkind == gkind && s_content.stages[i].ok) return i;
    return -1;
}

static bool session_desc(const Setup *u, const VMask *m, MatchDesc *d, bool cpu)
{
    s32 st = content_stage(u->sgame - 1, u->stage);
    if (st < 0) return false;
    memset(d, 0, sizeof *d);
    d->seed = 99;
    d->stage_game = (u8)(u->sgame - 1);
    d->stage = (s16)st;
    d->beat = (BeatRule){ .on = 1, .mode = SM_BEAT_VIDEO };
    d->vmask = (VmaskRule){ .on = 1 };
    vmask_rule_set_hash(&d->vmask, m->hash);
    for (s32 p = 0; p < 2; p++) {
        s32 k0;
        if (!kind_of(u->f[p][0].g, u->f[p][0].id, &k0)) return false;
        d->slot[p] = (MatchSlot){ 1, (u8)u->f[p][0].g, -1, (s16)k0, 0, 0 };
        MatchRot *rt = &d->rot[p];
        rt->n = 2;
        for (s32 j = 0; j < 2; j++) {
            s32 k;
            if (!kind_of(u->f[p][j].g, u->f[p][j].id, &k)) return false;
            rt->game[j] = (u8)u->f[p][j].g, rt->kind[j] = (s16)k, rt->costume[j] = -1;
        }
    }
    if (cpu) d->slot[1].flags = (u8)(MSLOT_CPU | 9u << 4);
    return true;
}

static void session_vmask(const Setup *u)
{
    MemMask mm;
    moving_split(&mm);
    MatchDesc d;
    if (!session_desc(u, &mm.m, &d, true)) {
        printf("SKIP: %s (session): no data\n", u->label);
        free(mm.bits);
        return;
    }
    static FSession run, tmp;
    FSessionAssets fa = { get_assets, &s_cache };
    fsession_init(&run, &s_content, fa, 99);
    fsession_init(&tmp, &s_content, fa, 99);
    fsession_set_vmask(&run, &mm.m);
    fsession_set_vmask(&tmp, &mm.m);
    fsession_start_loading(&run, &d);
    fsession_start_loading(&tmp, &d);
    size_t n = fsession_state_size();
    u8 *ring[RB_K + 1], *a = malloc(n), *b = malloc(n);
    for (s32 i = 0; i <= RB_K; i++) ring[i] = malloc(n);
    static PadFrame in[2000][SESSION_MAX_PLAYERS];
    s_rng = 0xC0FFEEu;
    s32 bad = 0, compared = 0, match_t = -1;
    for (s32 t = 0; t < 1500; t++) {
        fsession_save(&run, ring[t % (RB_K + 1)]);
        memset(in[t], 0, sizeof in[t]);
        if (run.st.phase == SESSION_MATCH) {
            if (match_t < 0) match_t = t;
            SmPad q = play(&run.sim.world, 0);
            memcpy(&in[t][0], &q, sizeof q);
        }
        MatchKey key;
        if (fsession_pending_key(&run, &key)) asset_cache_get(&s_cache, &key, true);
        fsession_step(&run, in[t]);
        s32 u0 = t + 1 - RB_K;
        if (u0 < 0 || match_t < 0) continue;
        fsession_load(&tmp, ring[u0 % (RB_K + 1)]);
        for (s32 k = u0; k <= t; k++) fsession_step(&tmp, in[k]);
        fsession_save(&run, a);
        fsession_save(&tmp, b);
        compared++;
        if ((memcmp(a, b, n) || fsession_checksum(&run) != fsession_checksum(&tmp)) && bad++ < 3)
            printf("FAIL: %s (session): resim %d..%d differs\n", u->label, (int)u0, (int)t);
    }
    const World *w = &run.sim.world;
    printf("%s (session): match from %d, mask bound %d, frame %u, swaps %u/%u (P2 a CPU), %d resims compared\n", u->label, (int)match_t,
           (int)w->vmask.have, (unsigned)w->vmask.frame, (unsigned)w->beat.p[0].swaps, (unsigned)w->beat.p[1].swaps, (int)compared);
    CHECK(match_t >= 0 && w->vmask.on && w->vmask.have && w->beat.mode == SM_BEAT_VIDEO, "%s (session): the descriptor's video-mask match started",
          u->label);
    CHECK(w->beat.p[0].swaps >= 2 && w->beat.p[1].swaps >= 2, "%s (session): both players swapped", u->label);
    CHECK(!bad, "%s (session): rollback identity", u->label);
    // the checksum takes the mask's hash and the hysteresis
    MatchDesc d1 = d, d2 = d;
    d1.vmask.hold = 5;
    d2.vmask.hash_lo ^= 1;
    u64 c[3];
    const MatchDesc *ds[3] = { &d, &d1, &d2 };
    for (s32 i = 0; i < 3; i++) {
        static FSession f;
        fsession_init(&f, &s_content, fa, 5);
        fsession_set_vmask(&f, &mm.m);
        fsession_start_loading(&f, ds[i]);
        static PadFrame none[SESSION_MAX_PLAYERS];
        for (s32 t = 0; t < 80; t++) {
            MatchKey key;
            if (fsession_pending_key(&f, &key)) asset_cache_get(&s_cache, &key, true);
            fsession_step(&f, none);
        }
        c[i] = fsession_checksum(&f);
    }
    CHECK(c[0] != c[1] && c[0] != c[2] && c[1] != c[2], "checksum: the mask's hash and the hysteresis are in the session's");
    for (s32 i = 0; i <= RB_K; i++) free(ring[i]);
    free(a);
    free(b);
    free(mm.bits);
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) gamedata_arg(&paths, argc, argv, &i);
    test_preprocess();
    test_pure();
    u32 games = gamedata_open(&paths, GAMEDATA_ALL_GAMES);
    if (!games) {
        printf("SKIP: no game data (preprocessing and the pure parts only)\n");
        return s_fails != 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) {
        printf("FAIL: manifest: %s\n", err);
        return 1;
    }
    if (session_content_load(&s_content, &s_manifest, games, err, sizeof err)) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;
    // (stage ids: Melee 0 Final Destination; Ultimate 0 Final Destination)
    const Setup mixed = { "P1 Melee Fox/ULT Mario | P2 64 Mario/Brawl Marth @ Melee FD", SM_GAME_MELEE, 0,
                          { { { MGAME_MELEE, "fox" }, { MGAME_ULTIMATE, "mario" } }, { { MGAME_SSB64, "mario" }, { MGAME_BRAWL, "marth" } } } };
    const Setup ult = { "P1 ULT Mario/Smash 4 Fox | P2 Melee Falco/ULT Fox @ ULT FD", SM_GAME_ULTIMATE, 0,
                        { { { MGAME_ULTIMATE, "mario" }, { MGAME_SM4SH, "fox" } }, { { MGAME_MELEE, "falco" }, { MGAME_ULTIMATE, "fox" } } } };
    test_hysteresis(&mixed);
    random_play(&mixed, 3000);
    random_play(&ult, 3000);
    session_vmask(&mixed);
    if (s_fails) printf("%d FAILED\n", s_fails);
    else printf("frontend_vmask: OK\n");
    return s_fails != 0;
}
