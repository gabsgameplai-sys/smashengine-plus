// frontend_pmlcheck — the PM-lite pack's fighter tuning (research/rules/pm_lite_fighters/METHOD.md): measure a fighter's moves the same
// way in Melee and in Brawl, and check that the pack's Brawl comes out as the tables say. Headless; SKIPs without the game files.
//
//   frontend_pmlcheck                                  the check (ctest): every line of research/rules/pm_lite_fighters/expected.txt,
//                                                      Brawl played with data/packs/pm_lite.toml
//   frontend_pmlcheck --measure GAME FIGHTER [--pack FILE] [--move NAME]
//                                                      print one line per move (GAME melee or brawl; FIGHTER as fighters.toml names it)
//
// How a move is measured (both games alike, so the two columns compare): Fox stands on the first stage (port 1 idles far away); the move's
// input is given on one tick (a ground move from standing, a dash attack out of a run, an aerial high in the air after a jump: the
// fighter is put 170 units over the floor's height with no speed on its jump's first tick, past the stage's edge so that no floor ends the
// aerial early: Brawl's down air fast-falls here, and with a 3.5 fast fall, Falco's reached the floor before it ended; a landing run
// stays over the stage). The move starts on the first tick its status differs
// from the one before the input; ticks count from 1 there (Melee's and the wiki's "frame 1"). For each tick the tool notes the
// status, whether any of the fighter's hitboxes is active after the tick, and (Brawl) the subaction and its animation frame.
//
//   startup     the first tick a hitbox is active
//   active_end  the last tick one is (any gap between hits included)
//   faf         the first actionable tick: the earliest tick a new jump starts when jump is pressed on every other tick from tick 2 on
//               (two runs, even and odd ticks; the input buffer off), so a move's IASA and its natural end are measured the same way
//               in both games whatever their order of script and interrupt check
//   end         the first tick in a neutral status (Wait, a fall, squat wait) with no input
//   landing     (aerials) the move's first hitbox tick + its active ticks / 2: the fighter is put just over the floor with no speed so it
//               lands on the next tick; the ticks from the first landing tick to the first actionable one (the same jump probe)
//   jumpsquat   ticks in the jump squat (a jump pressed from standing)
//
// Brawl's lines also carry the points the generator puts knots on (tools/pm_lite_gen.py): for startup, the tick after active_end and
// faf - 1, the subaction, its animation frame on that tick and the tick the subaction began ("p_startup=0x48:1:1" = subaction 0x48,
// frame 1, entered on tick 1).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "bot.h"
#include "brawl_fighters.h"
#include "brawl_game.h"
#include "brawl_status.h"
#include "fsession.h"
#include "gamedata.h"
#include "melee_game.h"
#include "packlib.h"
#include "sm_cache.h"
#include "sm_pack.h"
#include "sm_param.h"

static int s_fail;

static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

// --- moves ---------------------------------------------------------------------------------------------------------------------------

enum { R_GROUND, R_HOLD, R_DASH, R_AIR, R_JUMPSQUAT };   // (R_HOLD: the stick held from 8 ticks before the button: a tilt, never a smash)
typedef struct Move {
    const char *name;
    u8 recipe;
    s8 sx, sy, cx, cy;   // x is forward (times the fighter's facing)
    u16 buttons;
} Move;

static const Move kMoves[] = {
    { "jab", R_GROUND, 0, 0, 0, 0, PAD_A },
    { "ftilt", R_GROUND, 56, 0, 0, 0, PAD_A },
    { "utilt", R_HOLD, 0, 56, 0, 0, PAD_A },
    { "dtilt", R_HOLD, 0, -56, 0, 0, PAD_A },
    { "fsmash", R_GROUND, 0, 0, 127, 0, 0 },
    { "usmash", R_GROUND, 0, 0, 0, 127, 0 },
    { "dsmash", R_GROUND, 0, 0, 0, -127, 0 },
    { "dash_attack", R_DASH, 0, 0, 0, 0, PAD_A },
    { "grab", R_GROUND, 0, 0, 0, 0, PAD_Z },
    { "nair", R_AIR, 0, 0, 0, 0, PAD_A },
    { "fair", R_AIR, 0, 0, 127, 0, 0 },
    { "bair", R_AIR, 0, 0, -127, 0, 0 },
    { "uair", R_AIR, 0, 0, 0, 127, 0 },
    { "dair", R_AIR, 0, 0, 0, -127, 0 },
    { "neutral_b", R_GROUND, 0, 0, 0, 0, PAD_B },
    { "side_b", R_GROUND, 127, 0, 0, 0, PAD_B },
    { "up_b", R_GROUND, 0, 127, 0, 0, PAD_B },
    { "down_b", R_GROUND, 0, -127, 0, 0, PAD_B },
    { "jumpsquat", R_JUMPSQUAT, 0, 0, 0, 0, PAD_X },
};
enum { NMOVES = SM_ARRAY_COUNT(kMoves) };

static const Move *find_move(const char *name)
{
    for (int i = 0; i < NMOVES; i++)
        if (!strcmp(kMoves[i].name, name)) return &kMoves[i];
    return NULL;
}

// --- the two games' views of a fighter ---------------------------------------------------------------------------------------------

static bool s_brawl;   // the game of the run in progress
static bool s_multi;   // (Melee) the fighter of the run has the multi-jump: Kirby, Jigglypuff

static s32 status_of(const Entity *e) { return s_brawl ? brawl_cext(e)->status : (s32)e->sm.id; }

static bool iasa_of(const Entity *e) { return s_brawl ? brawl_cext(e)->iasa != 0 : melee_cext(e)->allow_interrupt != 0; }

static bool neutral(s32 st)
{
    if (s_brawl) return st == BST_WAIT || st == BST_FALL || st == BST_FALL_AERIAL || st == BST_SQUAT_WAIT;
    return st == MS_WAIT || (st >= MS_FALL && st <= MS_FALLAERIALB) || st == MS_SQUATWAIT;
}

// a jump squat, or a jump in the air; the multi-jumpers' air jumps too: Brawl's Jump_Aerial_Multi (0x0D), Melee's JumpAerialF1..F5
// (Kirby's and Jigglypuff's first five msids, melee_ft_jumps.h)
static bool jumped(s32 st)
{
    if (s_brawl) return st == BST_JUMP_SQUAT || st == BST_JUMP_AERIAL || st == 0x0D;
    return st == MS_KNEEBEND || st == MS_JUMPAERIALF || st == MS_JUMPAERIALB || (s_multi && st >= MS_COUNT && st < MS_COUNT + 5);
}

static bool is_jump(s32 st) { return s_brawl ? st == BST_JUMP : (st == MS_JUMPF || st == MS_JUMPB); }

static bool landing_air(s32 st) { return s_brawl ? st == BST_LANDING_ATTACK_AIR : (st >= MS_LANDINGAIRN && st <= MS_LANDINGAIRLW); }

static bool landing_any(s32 st)
{
    if (landing_air(st)) return true;
    return s_brawl ? (st == BST_LANDING || st == BST_LANDING_LIGHT) : st == MS_LANDING;
}

// Any hitbox or grab box out (Melee's grab boxes are hitboxes with SM_HBF_GRAB; Brawl's catch boxes are its own).
static bool hit_active(const Entity *e)
{
    for (int i = 0; i < SM_HITBOXES; i++)
        if (e->hit.hb[i].state != SM_HB_OFF) return true;
    if (s_brawl)
        for (int i = 0; i < BRAWL_CATCH_BOXES; i++)
            if (brawl_cext(e)->catch_box[i].on) return true;
    return false;
}

// Put the fighter at (x, y) with no speed (every Brawl energy, every kinetic channel).
static void teleport(Entity *e, f32 x, f32 y)
{
    e->posture.pos.x = x, e->posture.pos.y = y;
    for (int i = 0; i < KIN_COUNT; i++) e->kin.ch[i] = v3(0.0F, 0.0F, 0.0F);
    if (s_brawl) {
        BrawlExt *b = brawl_ext(e);
        for (int i = 0; i < BRAWL_KE_COUNT; i++) b->en[i].speed[0] = b->en[i].speed[1] = 0.0F;
    } else {
        MeleeExt *m = melee_ext(e);   // (Melee's collision sweeps from CollData's last position: move it too)
        m->coll_cur = m->coll_last = e->posture.pos;
    }
}

// --- one run -----------------------------------------------------------------------------------------------------------------------

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static FSession s_run;
static u32 s_games;

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

enum { MAXT = 240, T0 = 40 };
typedef struct Run {
    bool ok;            // the move started
    s32 start;          // match tick of rel tick 1
    s32 n;              // rel ticks recorded (1..n)
    s32 st[MAXT + 1];   // per rel tick: status, hitbox active, iasa flag, Brawl subaction and frame
    bool hit[MAXT + 1], ia[MAXT + 1];
    s32 sub[MAXT + 1];
    f32 frame[MAXT + 1];
    s32 act;            // (a probe run) the first rel tick of a jump, -1 none
    s32 land;           // (a landing run) the first rel tick of the landing, -1 none
    s32 land_st;        // its status
    bool fell;          // (an aerial) it landed before it ended
} Run;

// probe: 0 none, 1 / 2 jump pressed on even / odd rel ticks from 2 on; land_at > 0: the aerial lands on that rel tick.
static void run_move(bool brawl, s32 kind, const Move *mv, PackStore *packs, u64 hash, s32 probe, s32 land_at, Run *r)
{
    memset(r, 0, sizeof *r);
    r->act = r->land = r->land_st = -1;
    s_brawl = brawl;
    s_multi = !brawl && (kind == melee_kind_from_name("purin") || kind == melee_kind_from_name("kirby"));
    const s32 game = brawl ? MGAME_BRAWL : MGAME_MELEE;
    s_content.pack_hash = hash;
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;
    FSessionAssets fa = { get_assets, &s_cache };
    memset(&s_run, 0, sizeof s_run);
    fsession_init(&s_run, &s_content, fa, 99);
    fsession_set_packs(&s_run, packs);
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 4242;
    d.stage = (s16)bot_stage_index(&s_content, game, 0);
    d.stage_game = (s16)game;
    d.pack = hash;
    for (s32 p = 0; p < 2; p++) {
        s32 ro = session_roster_find(&s_content, game, kind);
        d.slot[p].active = ro >= 0;
        d.slot[p].game = (s16)game;
        d.slot[p].fighter = (s16)(ro >= 0 ? s_content.roster[ro].fighter : -1);
        d.slot[p].kind = (s16)kind;
        d.slot[p].input.buffer = 1;                       // (no buffer: a press counts on its own tick only)
        d.slot[p].input.set = SM_INF_TAP_JUMP;            // (tap jump off: an up tilt or up special never jumps)
    }
    fsession_start_loading(&s_run, &d);
    s32 mt = -1, rel = 0, prev = -1, pre = -1, jump_t = -1;
    f32 ground = 0.0F, x0 = 0.0F;
    s32 facing = 1;
    bool pressed = false;
    for (int guard = 0; guard < 4000; guard++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        if (s_run.st.phase == SESSION_MATCH) {
            mt = (s32)(s_run.st.tick - s_run.st.phase_tick);
            World *w = &s_run.sim.world;
            Entity *e = &w->entities[0];
            const s32 st = status_of(e);
            if (mt == 20) ground = e->posture.pos.y, x0 = e->posture.pos.x, facing = e->posture.facing;
            // (the floor's height once on it: a Melee fighter drops in from 10 units up and a floaty one is still falling on tick 20,
            // its position under the floor (its ECB is above it), Luigi's -3.11; before the earliest input at T0 - 14)
            if (mt > 20 && mt <= T0 - 15 && e->situation == SM_GROUND) ground = e->posture.pos.y;
            // what the last tick left
            if (rel > 0) {
                if (rel > MAXT) break;
                r->st[rel] = st, r->hit[rel] = hit_active(e), r->ia[rel] = iasa_of(e);
                if (brawl) r->sub[rel] = brawl_cext(e)->motion, r->frame[rel] = brawl_cext(e)->frame;
                r->n = rel;
                if (probe && r->act < 0 && rel >= 2 && jumped(st)) r->act = rel;
                if (land_at > 0 && r->land < 0 && landing_any(st)) r->land = rel, r->land_st = st;
                if (mv->recipe == R_AIR && land_at <= 0 && landing_any(st)) r->fell = true;
                if (probe && r->act >= 0) break;
                if (!probe && rel > 4 && neutral(st) && rel > 60) break;
                rel++;
            } else if (pressed && st != pre) {
                r->ok = true, r->start = mt, rel = 1;
                r->st[1] = st, r->hit[1] = hit_active(e), r->ia[1] = iasa_of(e);
                if (brawl) r->sub[1] = brawl_cext(e)->motion, r->frame[1] = brawl_cext(e)->frame;
                r->n = 1;
                rel = 2;
            }
            // the inputs for this tick
            const s32 now = rel;   // (the rel tick this tick's input is read on: the next one recorded)
            PadFrame *p0 = &in[0];
            if (!pressed) {
                switch (mv->recipe) {
                case R_GROUND: case R_JUMPSQUAT:
                    if (mt == T0) {
                        p0->sx = (s8)(mv->sx * facing), p0->sy = mv->sy, p0->cx = (s8)(mv->cx * facing), p0->cy = mv->cy, p0->buttons = mv->buttons;
                        pressed = true, pre = st;
                    }
                    break;
                case R_HOLD:
                    if (mt >= T0 - 8 && mt < T0) p0->sx = (s8)(mv->sx * facing), p0->sy = mv->sy;
                    if (mt == T0) {
                        p0->sx = (s8)(mv->sx * facing), p0->sy = mv->sy, p0->buttons = mv->buttons;
                        pressed = true, pre = st;
                    }
                    break;
                case R_DASH:   // (a flick from neutral 14 ticks before: a dash into a run, then A)
                    if (mt >= T0 - 14 && mt < T0) p0->sx = (s8)(127 * facing);
                    if (mt == T0) p0->sx = (s8)(127 * facing), p0->buttons = PAD_A, pressed = true, pre = st;
                    break;
                case R_AIR:
                    if (mt == T0) p0->buttons = PAD_X;
                    if (mt > T0 && jump_t < 0 && is_jump(st)) {
                        jump_t = mt;
                        // (offstage, 140 units out: Final Destination's edge is at 86.9, its side blast zones far past it)
                        teleport(e, land_at > 0 ? x0 : (x0 < 0.0F ? -140.0F : 140.0F), ground + 170.0F);
                    }
                    if (jump_t >= 0 && mt == jump_t + 1) {
                        p0->cx = (s8)(mv->cx * facing), p0->cy = mv->cy, p0->buttons = mv->buttons;
                        pressed = true, pre = st;
                    }
                    break;
                default:
                    break;
                }
            } else if (rel >= 1) {
                if (land_at > 0 && now == land_at) teleport(e, e->posture.pos.x, ground + 0.05F);
                const s32 from = land_at > 0 ? (r->land >= 0 ? r->land + 1 : 1 << 20) : 2;
                if (probe && now >= from && (now & 1) == (probe == 1 ? 0 : 1)) p0->buttons = PAD_X;
            }
            prev = st;
        }
        MatchKey k;
        if (fsession_pending_key(&s_run, &k)) asset_cache_get(&s_cache, &k, true);
        fsession_step(&s_run, in);
        asset_cache_tick(&s_cache);   // (old matches' assets evicted: the cache holds ASSET_CACHE_MAX, and the check runs a match per fighter and move)
        if (mt > 600) break;
    }
    (void)prev;
}

// --- a move's measurement ------------------------------------------------------------------------------------------------------------

typedef struct Point { s32 tick, sub, entered; f32 frame; } Point;
typedef struct Meas {
    bool ok;
    s32 startup, active_end, faf, end, iasa, landing, jumpsquat;
    s32 land_kind;          // 1 the aerial's landing, 2 a plain landing (an auto-cancel), 0 none
    bool fell;
    char statuses[160];
    Point pt[3];            // (Brawl) startup, active_end + 1, faf - 1
} Meas;

static const char *status_name(s32 st)
{
    static char buf[16];
    if (s_brawl) {
        const char *n = brawl_status_name(st);
        if (n && *n) return n;
    }
    snprintf(buf, sizeof buf, "%d", (int)st);
    return buf;
}

static Point point_at(const Run *r, s32 t)
{
    Point p = { t, -1, -1, 0.0F };
    if (t < 1 || t > r->n) return p;
    p.sub = r->sub[t], p.frame = r->frame[t];
    s32 e = t;
    while (e > 1 && r->sub[e - 1] == p.sub && r->frame[e - 1] <= r->frame[e]) e--;
    p.entered = e;
    return p;
}

static s32 first_act(const Run *a, const Run *b)
{
    s32 x = a->act, y = b->act;
    if (x < 0) return y;
    if (y < 0) return x;
    return x < y ? x : y;
}

static Meas measure(bool brawl, s32 kind, const Move *mv, PackStore *packs, u64 hash)
{
    Meas m;
    memset(&m, 0, sizeof m);
    m.startup = m.active_end = m.faf = m.end = m.iasa = m.landing = m.jumpsquat = -1;
    for (int i = 0; i < 3; i++) m.pt[i].sub = -1;
    Run base, pa, pb;
    run_move(brawl, kind, mv, packs, hash, 0, 0, &base);
    if (!base.ok) return m;
    m.ok = true;
    m.fell = base.fell;
    if (mv->recipe == R_JUMPSQUAT) {
        for (s32 t = 1; t <= base.n; t++)
            if (base.st[t] != base.st[1]) { m.jumpsquat = t - 1; break; }
        return m;
    }
    s32 last = -1;
    for (s32 t = 1; t <= base.n; t++) {
        if (neutral(base.st[t]) && m.end < 0) m.end = t;
        if (m.end >= 0) break;
        if (base.hit[t]) {
            if (m.startup < 0) m.startup = t;
            last = t;
        }
        if (t > 1 && base.ia[t] && !base.ia[t - 1] && m.iasa < 0) m.iasa = t;
    }
    m.active_end = last;
    // the statuses the move went through
    s32 lim = m.end > 0 ? m.end : base.n;
    char *o = m.statuses;
    size_t cap = sizeof m.statuses;
    for (s32 t = 1; t <= lim; t++) {
        if (t > 1 && base.st[t] == base.st[t - 1]) continue;
        size_t len = strlen(o);
        snprintf(o + len, cap - len, "%s%s@%d", len ? "," : "", status_name(base.st[t]), (int)t);
    }
    run_move(brawl, kind, mv, packs, hash, 1, 0, &pa);
    run_move(brawl, kind, mv, packs, hash, 2, 0, &pb);
    m.faf = first_act(&pa, &pb);
    if (brawl) {
        m.pt[0] = point_at(&base, m.startup);
        m.pt[1] = point_at(&base, m.active_end >= 0 ? m.active_end + 1 : -1);
        m.pt[2] = point_at(&base, m.faf > 1 ? m.faf - 1 : -1);
    }
    if (mv->recipe == R_AIR && m.startup > 0) {
        // land in the middle of the active window; when that is an auto-cancel window (a plain landing), try its other ticks
        const s32 mid = m.startup + (m.active_end - m.startup) / 2;
        const s32 tries[] = { mid, m.startup, m.active_end, mid + 1, mid - 1, m.startup + 1, m.active_end - 1 };
        for (int ti = 0; ti < (int)SM_ARRAY_COUNT(tries) && m.land_kind != 1; ti++) {
            const s32 at = tries[ti];
            if (at < m.startup || at > m.active_end) continue;
            Run la, lb;
            run_move(brawl, kind, mv, packs, hash, 1, at, &la);
            run_move(brawl, kind, mv, packs, hash, 2, at, &lb);
            s_brawl = brawl;
            const Run *lr = la.land >= 0 ? &la : &lb;
            if (lr->land < 0) continue;
            m.land_kind = landing_air(lr->land_st) ? 1 : 2;
            s32 a = -1;
            if (la.land >= 0 && la.act >= 0) a = la.act - la.land;
            if (lb.land >= 0 && lb.act >= 0 && (a < 0 || lb.act - lb.land < a)) a = lb.act - lb.land;
            m.landing = a;
        }
    }
    s_brawl = brawl;
    return m;
}

static void print_point(const char *name, const Point *p)
{
    if (p->sub < 0) return;
    printf(" p_%s=0x%x:%g:%d:%d", name, (unsigned)p->sub, (double)p->frame, (int)p->entered, (int)p->tick);
}

static void print_meas(const char *fighter, const char *game, const Move *mv, const Meas *m)
{
    printf("%s %s %s", game, fighter, mv->name);
    if (!m->ok) {
        printf(" none\n");
        return;
    }
    if (mv->recipe == R_JUMPSQUAT) {
        printf(" jumpsquat=%d\n", (int)m->jumpsquat);
        return;
    }
    printf(" startup=%d active_end=%d faf=%d iasa=%d end=%d", (int)m->startup, (int)m->active_end, (int)m->faf, (int)m->iasa, (int)m->end);
    if (mv->recipe == R_AIR) printf(" landing=%d land_kind=%d fell=%d", (int)m->landing, (int)m->land_kind, (int)m->fell);
    printf(" statuses=%s", m->statuses);
    print_point("startup", &m->pt[0]);
    print_point("off", &m->pt[1]);
    print_point("faf", &m->pt[2]);
    printf("\n");
}

// --- packs ---------------------------------------------------------------------------------------------------------------------------

static char s_user[256];

// The pack file at `path`, listed by a fresh store over a copy of it in the tool's own folder: its hash (0 on failure).
static u64 load_pack(const char *path, PackStore **store)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    static char buf[SM_PACK_MAX_FILE];
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    char out[400];
    snprintf(out, sizeof out, "%s/pmlcheck_pack.toml", s_user);
    FILE *g = fopen(out, "wb");
    if (!g) return 0;
    fwrite(buf, 1, n, g);
    fclose(g);
    *store = packstore_new(s_user, NULL, NULL);
    const PackEntry *pe = packlib_find_id(packstore_lib(*store), "pmlcheck_pack");
    return pe ? pe->hash : 0;
}

// --- movement, measured -------------------------------------------------------------------------------------------------------------
// The attributes as they play: P_FULL / P_SHORT a jump held 12 ticks / pressed 1 (the apex over the floor, the ticks off the floor),
// P_RUN a run's speed (x per tick, 40 ticks after a dash flick; in Brawl, whose run speed follows the run motion (calc_walk_speed:
// Mario's swings 1.04..2.09 over a loop), the mean over the motion's first whole loop after that, the other fighter moved out of the
// way), P_FALL the speed of a fall from 170 units up (under Melee's top blast zone) 50 ticks in, P_FFALL the same with a fast fall (the
// stick flicked down 30 ticks in), P_DRIFT the air speed after 50 ticks of such a fall with the stick held forward.
// The drag (PB-W-PML-DRAG): P_SLIDE6 / P_SLIDE25 the stick held forward from standing for 6 / 25 ticks (inside the initial dash / a run),
// then neutral: the x travelled from the release to rest (its ticks: slide6_ticks / slide25_ticks). P_HOPVX / P_HOPDRIFT a short hop out
// of a dash (the stick forward 8 ticks, then jump tapped with the stick neutral from then on): the x moved on the second tick off the
// floor (the first whole air tick; the takeoff tick's move differs by the game's physics delay) and the x from the last tick on the floor
// to the first one back on it. P_NAIRDRIFT the same with A on the first tick off the floor (the short hop nair).
enum { P_FULL, P_SHORT, P_RUN, P_FALL, P_FFALL, P_DRIFT, P_SLIDE6, P_SLIDE25, P_HOPVX, P_HOPDRIFT, P_NAIRDRIFT, P_N };
enum { PT_FULL, PT_SHORT, PT_SLIDE6, PT_SLIDE25, PT_N };
typedef struct Phys { f32 v[P_N]; s32 t[PT_N]; } Phys;
static const char *kPhysName[P_N] = { "fullhop", "shorthop", "run_speed", "fall_speed", "fastfall_speed", "air_speed",
                                      "slide6", "slide25", "hop_vx", "hop_drift", "nair_drift" };
// The check's tolerance per measure, a fraction of the wanted (Melee's) value. 1% where the pack's Brawl plays the attribute as Melee does;
// hop_vx 6%: Brawl enters the jump squat after the tick's move (brawl-facts item 6), so its first squat tick is still the dash's and the
// jump leaves 0.08 slower than Melee's (Fox 1.341 / 1.408); the drifts 15%: that, and the air time, which is the landing ECB's (METHOD.md
// section 5: Fox's short hop is 19 ticks here, 21 in Melee).
static const double kPhysTol[P_N] = { 0.01, 0.01, 0.01, 0.01, 0.01, 0.01, 0.01, 0.01, 0.06, 0.15, 0.15 };

static f32 phys_run(bool brawl, s32 kind, PackStore *packs, u64 hash, s32 which, s32 *ticks)
{
    s_brawl = brawl;
    const s32 game = brawl ? MGAME_BRAWL : MGAME_MELEE;
    s_content.pack_hash = hash;
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;
    FSessionAssets fa = { get_assets, &s_cache };
    memset(&s_run, 0, sizeof s_run);
    fsession_init(&s_run, &s_content, fa, 99);
    fsession_set_packs(&s_run, packs);
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 4242;
    d.stage = (s16)bot_stage_index(&s_content, game, 0);
    d.stage_game = (s16)game;
    d.pack = hash;
    for (s32 p = 0; p < 2; p++) {
        s32 ro = session_roster_find(&s_content, game, kind);
        d.slot[p].active = ro >= 0, d.slot[p].game = (s16)game, d.slot[p].kind = (s16)kind;
        d.slot[p].fighter = (s16)(ro >= 0 ? s_content.roster[ro].fighter : -1);
        d.slot[p].input.buffer = 1, d.slot[p].input.set = SM_INF_TAP_JUMP;
    }
    fsession_start_loading(&s_run, &d);
    f32 ground = 0.0F, x0 = 0.0F, apex = 0.0F, out = 0.0F, prev_x = 0.0F, prev_y = 0.0F, x_from = 0.0F;
    s32 facing = 1, air_t = -1, mt = -1, rel_t = -1, run_t1 = -1, run_st = -1;
    f32 run_fr = 0.0F, run_x1 = 0.0F;
    *ticks = -1;
    for (int guard = 0; guard < 2000 && mt < 300; guard++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        if (s_run.st.phase == SESSION_MATCH) {
            mt = (s32)(s_run.st.tick - s_run.st.phase_tick);
            Entity *e = &s_run.sim.world.entities[0];
            const f32 x = e->posture.pos.x, y = e->posture.pos.y;
            if (mt == 20) ground = y, x0 = x, facing = e->posture.facing;
            if (mt > 20 && mt <= T0 - 15 && e->situation == SM_GROUND) ground = y;   // (as in run_move)
            if (mt == 20 && which == P_RUN) teleport(&s_run.sim.world.entities[1], x0 - 20.0F * (f32)facing, y);   // (behind: out of the run's way)
            switch (which) {
            case P_FULL: case P_SHORT:
                if (mt >= T0 && mt < T0 + (which == P_FULL ? 12 : 1)) in[0].buttons = PAD_X;
                if (mt > T0 && e->situation == SM_AIR) {
                    if (air_t < 0) air_t = mt;
                    if (y - ground > apex) apex = y - ground;
                }
                if (air_t >= 0 && e->situation == SM_GROUND && *ticks < 0) *ticks = mt - air_t, out = apex;
                break;
            case P_RUN:
                if (mt >= T0) in[0].sx = (s8)(127 * facing);
                if (mt == T0 + 40) out = (x - prev_x) * (f32)facing, run_st = status_of(e);
                if (brawl && mt >= T0 + 40 && run_t1 != -2 && status_of(e) == run_st) {
                    const f32 fr = brawl_cext(e)->frame;
                    if (mt > T0 + 40 && fr < run_fr) {   // the motion looped on this tick
                        if (run_t1 < 0) run_t1 = mt, run_x1 = x;
                        else out = (x - run_x1) * (f32)facing / (f32)(mt - run_t1), run_t1 = -2;
                    }
                    run_fr = fr;
                }
                break;
            case P_FALL: case P_FFALL: case P_DRIFT:   // (a short hop; on its first tick off the floor, 200 units up with no speed)
                if (mt == T0) in[0].buttons = PAD_X;
                if (mt > T0 && air_t < 0 && e->situation == SM_AIR) air_t = mt, teleport(e, x0, ground + 170.0F);
                if (air_t < 0) break;
                if (which == P_FFALL && mt == air_t + 30) in[0].sy = -127;
                if (which == P_DRIFT) in[0].sx = (s8)(127 * facing);
                if (mt == air_t + 50) out = which == P_DRIFT ? (x - prev_x) * (f32)facing : prev_y - y;
                break;
            case P_SLIDE6: case P_SLIDE25: {   // (x and prev_x: where this tick and the last one left the fighter)
                const s32 n = which == P_SLIDE6 ? 6 : 25;
                if (mt >= T0 && mt < T0 + n) in[0].sx = (s8)(127 * facing);
                if (mt == T0 + n) rel_t = mt, x_from = x;
                if (rel_t >= 0 && *ticks < 0 && mt > rel_t && x == prev_x) *ticks = mt - 1 - rel_t, out = (x - x_from) * (f32)facing;
                break;
            }
            case P_HOPVX: case P_HOPDRIFT: case P_NAIRDRIFT:
                if (mt >= T0 && mt < T0 + 8) in[0].sx = (s8)(127 * facing);
                if (mt == T0 + 8) in[0].buttons = PAD_X;
                if (mt > T0 + 8 && air_t < 0 && e->situation == SM_AIR) air_t = mt, x_from = prev_x;
                if (which == P_NAIRDRIFT && mt == air_t) in[0].buttons = PAD_A;
                if (which == P_HOPVX && air_t >= 0 && mt == air_t + 1) out = (x - prev_x) * (f32)facing;
                if (which != P_HOPVX && air_t >= 0 && *ticks < 0 && e->situation == SM_GROUND) *ticks = mt - air_t, out = (x - x_from) * (f32)facing;
                break;
            default: break;
            }
            prev_x = x, prev_y = y;
        }
        MatchKey k;
        if (fsession_pending_key(&s_run, &k)) asset_cache_get(&s_cache, &k, true);
        fsession_step(&s_run, in);
        asset_cache_tick(&s_cache);   // (old matches' assets evicted: the cache holds ASSET_CACHE_MAX, and the check runs a match per fighter and move)
    }
    return out;
}

static Phys phys(bool brawl, s32 kind, PackStore *packs, u64 hash)
{
    Phys p;
    memset(&p, 0, sizeof p);
    for (s32 i = 0; i < P_N; i++) {
        s32 t;
        p.v[i] = phys_run(brawl, kind, packs, hash, i, &t);
        if (i < 2) p.t[i] = t;
        if (i == P_SLIDE6 || i == P_SLIDE25) p.t[i == P_SLIDE6 ? PT_SLIDE6 : PT_SLIDE25] = t;
    }
    return p;
}

static void print_phys(const char *fighter, const char *game, const Phys *p)
{
    printf("%s %s movement", game, fighter);
    for (s32 i = 0; i < P_N; i++) printf(" %s=%.4f", kPhysName[i], (double)p->v[i]);
    printf(" fullhop_ticks=%d shorthop_ticks=%d slide6_ticks=%d slide25_ticks=%d\n", (int)p->t[PT_FULL], (int)p->t[PT_SHORT],
           (int)p->t[PT_SLIDE6], (int)p->t[PT_SLIDE25]);
}

// --- the check ---------------------------------------------------------------------------------------------------------------------

// A fighter's attribute as the pack's Brawl reads it (a fighter in a match: its IC-Basic read through the tuning).
static bool attr_now(s32 kind, PackStore *packs, u64 hash, const char *name, f32 *out)
{
    u32 ic;
    const SmParamKeySpace *kf = sm_param_keyspace(SM_PK_BRAWL_IC_F), *ki = sm_param_keyspace(SM_PK_BRAWL_IC_I);
    bool is_int = false;
    if (kf && kf->index(name, &ic)) is_int = false;
    else if (ki && ki->index(name, &ic)) is_int = true;
    else return false;
    // Nana is not played alone: her attributes are read from the partner of a Popo match (she reads entries of her own)
    const s32 nana = brawl_kind_from_name("nana");
    Run r;
    run_move(true, kind == nana ? brawl_kind_from_name("popo") : kind, find_move("jab"), packs, hash, 0, 0, &r);   // (any match: the read is the same throughout)
    World *w = &s_run.sim.world;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER || (s32)(brawl_char(w, e)->base.kind & 0xFFFF) != kind) continue;
        *out = is_int ? (f32)brawl_ic_basic_i(w, e, (s32)ic) : brawl_ic_basic_f(w, e, (s32)ic);
        return true;
    }
    return false;
}

// The stage and the fighter's size, for the unit comparison (METHOD.md "units"): the stage's label, the x where a run to the right leaves
// the floor (the edge), and the standing ECB's top and half width.
static void geom(bool brawl, s32 kind)
{
    s_brawl = brawl;
    const s32 game = brawl ? MGAME_BRAWL : MGAME_MELEE;
    Run r;
    run_move(brawl, kind, find_move("jab"), NULL, 0, 0, 0, &r);   // (loads the match; the run below starts a fresh one)
    s_content.pack_hash = 0;
    FSessionAssets fa = { get_assets, &s_cache };
    memset(&s_run, 0, sizeof s_run);
    fsession_init(&s_run, &s_content, fa, 99);
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 4242;
    d.stage = (s16)bot_stage_index(&s_content, game, 0);
    d.stage_game = (s16)game;
    for (s32 p = 0; p < 2; p++) {
        s32 ro = session_roster_find(&s_content, game, kind);
        d.slot[p].active = ro >= 0, d.slot[p].game = (s16)game, d.slot[p].kind = (s16)kind;
        d.slot[p].fighter = (s16)(ro >= 0 ? s_content.roster[ro].fighter : -1);
    }
    fsession_start_loading(&s_run, &d);
    f32 top = 0.0F, half = 0.0F, ground = 0.0F, edge = 0.0F;
    for (int guard = 0; guard < 2000; guard++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        if (s_run.st.phase == SESSION_MATCH) {
            const s32 mt = (s32)(s_run.st.tick - s_run.st.phase_tick);
            const Entity *e = &s_run.sim.world.entities[0];
            if (mt == 20) top = e->coll.diamond.top, half = e->coll.diamond.right, ground = e->posture.pos.y;
            if (mt > 20 && e->situation == SM_AIR) {
                edge = e->posture.pos.x;
                break;
            }
            if (mt >= 20) in[0].sx = 127;
            if (mt > 400) break;
        }
        MatchKey k;
        if (fsession_pending_key(&s_run, &k)) asset_cache_get(&s_cache, &k, true);
        fsession_step(&s_run, in);
        asset_cache_tick(&s_cache);   // (old matches' assets evicted: the cache holds ASSET_CACHE_MAX, and the check runs a match per fighter and move)
    }
    printf("%s geom stage=%s ground=%g edge_x=%g ecb_top=%g ecb_half=%g\n", brawl ? "brawl" : "melee",
           s_content.stages[d.stage].label, (double)ground, (double)edge, (double)top, (double)half);
}

static void run_check(void)
{
    printf("the PM-lite pack's fighter tables (research/rules/pm_lite_fighters/expected.txt)\n");
    FILE *f = fopen(SM_SOURCE_DIR "/research/rules/pm_lite_fighters/expected.txt", "r");
    if (!f) {
        check(false, "expected.txt is there");
        return;
    }
    PackStore *ps = NULL;
    const u64 h = load_pack(SM_SOURCE_DIR "/data/packs/pm_lite.toml", &ps);
    check(h != 0, "pm_lite.toml loads");
    if (!h) {
        fclose(f);
        return;
    }
    char line[512];
    char cur_fighter[48] = "", cur_move[48] = "";
    Meas cur;
    memset(&cur, 0, sizeof cur);
    u32 lines = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        char fighter[48], move[48], rest[400];
        if (sscanf(line, "%47s %47s %399[^\n]", fighter, move, rest) != 3) continue;
        const s32 kind = brawl_kind_from_name(fighter);
        if (kind < 0) {
            check(false, fighter);
            continue;
        }
        lines++;
        if (!strcmp(move, "attr")) {
            char name[96];
            double want;
            if (sscanf(rest, "%95s %lf", name, &want) != 2) continue;
            f32 got = 0.0F;
            const bool ok = attr_now(kind, ps, h, name, &got);
            const double diff = (double)got - want;
            char what[200];
            snprintf(what, sizeof what, "%s %s = %g (want %g)", fighter, name, (double)got, want);
            check(ok && diff < 1e-4 && diff > -1e-4, what);
            continue;
        }
        if (!strcmp(move, "movement")) {   // "name value" pairs, within kPhysTol (1% for a speed in units per tick)
            Phys ph = phys(true, kind, ps, h);
            char *save = NULL;
            for (char *tok = strtok_r(rest, " \t", &save); tok; tok = strtok_r(NULL, " \t", &save)) {
                char *val = strtok_r(NULL, " \t", &save);
                if (!val) break;
                const double want = atof(val);
                s32 k = 0;
                while (k < P_N && strcmp(kPhysName[k], tok)) k++;
                const double got = k < P_N ? (double)ph.v[k] : -999.0, frac = k < P_N ? kPhysTol[k] : 0.01;
                const double tol = want * frac > 0.0 ? want * frac : 0.01;
                char what[200];
                snprintf(what, sizeof what, "%s movement %s = %.4f (want %.4f)", fighter, tok, got, want);
                check(got - want <= tol && want - got <= tol, what);
            }
            continue;
        }
        const Move *mv = find_move(move);
        if (!mv) {
            check(false, move);
            continue;
        }
        if (strcmp(cur_fighter, fighter) || strcmp(cur_move, move)) {
            cur = measure(true, kind, mv, ps, h);
            snprintf(cur_fighter, sizeof cur_fighter, "%s", fighter);
            snprintf(cur_move, sizeof cur_move, "%s", move);
        }
        // "key value" pairs
        char *save = NULL;
        for (char *tok = strtok_r(rest, " \t", &save); tok; tok = strtok_r(NULL, " \t", &save)) {
            char *val = strtok_r(NULL, " \t", &save);
            if (!val) break;
            const s32 want = atoi(val);
            s32 got = -999;
            if (!strcmp(tok, "startup")) got = cur.startup;
            else if (!strcmp(tok, "active_end")) got = cur.active_end;
            else if (!strcmp(tok, "faf")) got = cur.faf;
            else if (!strcmp(tok, "landing")) got = cur.landing;
            else if (!strcmp(tok, "jumpsquat")) got = cur.jumpsquat;
            char what[200];
            snprintf(what, sizeof what, "%s %s %s = %d (want %d)", fighter, move, tok, (int)got, (int)want);
            check(got == want, what);
        }
    }
    fclose(f);
    check(lines > 0, "expected.txt has lines");
    packstore_free(ps);
}

// --- the timing keys (no game data) ---------------------------------------------------------------------------------------------------

static void keys(void)
{
    printf("the motion-timing keys (SM_PK_BRAWL_TIME)\n");
    const char *text = "version = 1\nname = \"t\"\n[values]\n\"brawl.time.50.f1@fox\" = 5\n\"brawl.time.50.m1@fox\" = 1.25\n"
                       "\"brawl.time.1d0.m4@marth\" = 99\n\"brawl.time.48.f2@fox\" = 3\n";
    SmPack pk, pk2;
    char err[160], out[800];
    int rc = sm_pack_parse(&pk, text, strlen(text), err, sizeof err);
    check(rc == 0 && pk.n == 4 && pk.skipped == 0, "a pack names a subaction's knots and multipliers by fighter");
    check(pk.clamped == 1, "a multiplier past 20 is pulled into range");
    f32 v = 0.0F;
    const u32 fox = (u32)brawl_kind_from_name("fox");
    check(sm_pack_find(&pk, SM_PK(SM_PK_BRAWL_TIME, 0x50u << 4 | 1u), fox, &v) && v == 1.25F, "brawl.time.50.m1 is subaction 0x50's first multiplier");
    size_t len = sm_pack_write(&pk, out, sizeof out);
    check(len < sizeof out && strstr(out, "brawl.time.48.f2@fox") && sm_pack_parse(&pk2, out, len, err, sizeof err) == 0 &&
              sm_pack_hash(&pk2) == sm_pack_hash(&pk),
          "the pack writes back with the same names and hash");
    sm_pack_free(&pk2);
    // the earlier-hitbox shift: "brawl.time.<subaction>.h", whole frames 0..10
    const char *sh = "version = 1\n[values]\n\"brawl.time.1e0.h@fox\" = 2.4\n\"brawl.time.1e1.h@fox\" = 40\n";
    rc = sm_pack_parse(&pk2, sh, strlen(sh), err, sizeof err);
    f32 h0 = -1.0F, h1 = -1.0F;
    check(rc == 0 && pk2.n == 2 && pk2.skipped == 0 && sm_pack_find(&pk2, SM_PK(SM_PK_BRAWL_TIME, 0x1E0u << 4 | 8u), fox, &h0) && h0 == 2.0F &&
              sm_pack_find(&pk2, SM_PK(SM_PK_BRAWL_TIME, 0x1E1u << 4 | 8u), fox, &h1) && h1 == 10.0F,
          "brawl.time.1e0.h is subaction 0x1e0's hitbox shift, a whole number of frames up to 10");
    len = sm_pack_write(&pk2, out, sizeof out);
    check(len < sizeof out && strstr(out, "brawl.time.1e0.h@fox"), "the shift writes back by its name");
    sm_pack_free(&pk2);
    const char *bad[] = { "\"brawl.time.50.f5@fox\" = 1\n", "\"brawl.time.50.x1@fox\" = 1\n", "\"brawl.time.1000.m1@fox\" = 1\n",
                          "\"brawl.time.50.h1@fox\" = 1\n" };
    bool refused = true;
    for (int i = 0; i < 4; i++) {
        char t[200];
        snprintf(t, sizeof t, "version = 1\n[values]\n%s", bad[i]);
        refused &= sm_pack_parse(&pk2, t, strlen(t), err, sizeof err) == 0 && pk2.skipped == 1;
        sm_pack_free(&pk2);
    }
    check(refused, "a fifth knot, an unknown field, a subaction past 0xFFF, a numbered shift are not keys (skipped)");
    sm_pack_free(&pk);
}

// --- main ----------------------------------------------------------------------------------------------------------------------------

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    const char *mgame = NULL, *mfighter = NULL, *pack = NULL, *only = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--measure") && i + 2 < argc) mgame = argv[++i], mfighter = argv[++i];
        else if (!strcmp(argv[i], "--pack") && i + 1 < argc) pack = argv[++i];
        else if (!strcmp(argv[i], "--move") && i + 1 < argc) only = argv[++i];
        else gamedata_arg(&paths, argc, argv, &i);
    }
    brawl_tune_register();
    if (!mgame) keys();
    const u32 want = mgame ? (1u << (strcmp(mgame, "melee") ? MGAME_BRAWL : MGAME_MELEE)) : 1u << MGAME_BRAWL;
    s_games = gamedata_open(&paths, want);
    if (!(s_games & want)) {
        printf("SKIP the matches: no %s files\n", mgame ? mgame : "Brawl");
        printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
        return s_fail != 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
        session_content_load(&s_content, &s_manifest, s_games, err, sizeof err)) {
        printf("FAIL: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    snprintf(s_user, sizeof s_user, "/tmp/sm_pmlcheck_%d", (int)getpid());
    sm_cache_mkdirs(s_user);
    if (mgame) {
        const bool brawl = strcmp(mgame, "melee") != 0;
        const s32 kind = brawl ? brawl_kind_from_name(mfighter) : melee_kind_from_name(mfighter);
        if (kind < 0) {
            printf("unknown fighter %s\n", mfighter);
            return 1;
        }
        PackStore *ps = NULL;
        u64 h = 0;
        if (pack && !(h = load_pack(pack, &ps))) {
            printf("cannot load the pack %s\n", pack);
            return 1;
        }
        if (only && !strcmp(only, "geom")) geom(brawl, kind);
        if (!only || !strcmp(only, "movement")) {
            Phys p = phys(brawl, kind, ps, h);
            print_phys(mfighter, mgame, &p);
        }
        for (int i = 0; i < NMOVES; i++) {
            if (only && strcmp(only, kMoves[i].name)) continue;
            Meas m = measure(brawl, kind, &kMoves[i], ps, h);
            print_meas(mfighter, mgame, &kMoves[i], &m);
            fflush(stdout);
        }
        if (ps) packstore_free(ps);
    } else {
        run_check();
    }
    char cmd[400];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", s_user);
    if (system(cmd) != 0) printf("  (could not remove %s)\n", s_user);
    if (!mgame) printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
