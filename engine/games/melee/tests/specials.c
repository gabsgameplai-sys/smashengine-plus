// melee_specials — smoke test of the approximate special moves (melee_ft_tmpl.h; data/fighters.toml
// `specials = "approximate"`). Not a trace check: each template fighter, on Final Destination next
// to a dummy of its own kind, does each of its specials grounded and aerial (B with the stick
// neutral, sideways, up and down, held 20 frames), and its up special from below the ledge. Checks:
//   - nothing crashes, positions stay finite and inside the blast zone;
//   - the fighter is back in Wait (or on a ledge) within a bound, with neutral input after;
//   - the recovery from offstage reaches the ledge or the stage;
//   - restore + resim of 40 frames from mid-special gives the same checksums;
//   - at least one of the fighter's specials hurts the dummy.
//
//   melee_specials [--iso melee.iso] [-v [-v]] [fighter...]
// SKIPs (passes) without the disc.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_ft_tmpl.h"
#include "melee_game.h"
#include "melee_item.h"
#include "sm_sim.h"
#include "sm_imagepath.h"

#define FD_EDGE 85.5657F
#define BOUND 700

static int s_verbose;   // 1: a line per run, 2: and the special's frames
static int s_fail;
static Sim s_sim;
static u8 *s_snap;

static void fail(const char *who, const char *what, const char *detail)
{
    printf("FAIL %s %s: %s\n", who, what, detail);
    s_fail++;
}

static Entity *spawn(World *w, s32 chr, s32 port, f32 x, f32 y, s32 facing)
{
    w->tick = (u32)-1;
    Entity *e = melee_spawn_fighter(w, (CharId)chr, port, v3(x, y, 0.0F), facing);
    if (!e) return NULL;
    melee_ext(e)->in.disabled = 0;
    player_add_body(w, e, SM_BODY_LEADER);
    return e;
}

typedef struct Run {
    InputRaw in[BOUND][2];
    s32 len;
} Run;

static bool calm(const Entity *e)
{
    s32 id = e->sm.id;
    return id == MS_WAIT || id == MS_CLIFFWAIT || id == MS_CLIFFCATCH;
}

// One scenario: the script's inputs for port 0 (port 1 idle), from a fresh match. Returns the
// dummy's damage; *ok false on a failed check.
static f32 scenario(const MatchAssets *a, s32 chr, const char *who, const char *what, Vec2 start, bool offstage,
                    s32 jump_at, s32 b_at, s8 sx, s8 sy, bool *ok)
{
    static Run r;
    memset(&r, 0, sizeof r);
    sim_init(&s_sim, a, 0, 4 + MELEE_ITEM_SLOTS);
    World *w = &s_sim.world;
    Entity *p = spawn(w, chr, 0, start.x, start.y, offstage ? -1 : 1);
    // the player's other bodies (Nana, Zelda's Sheik), as meleesim creates them
    SmBodySpec b[SM_PLAYER_BODIES];
    u32 nb = p ? melee_bodies(melee_char(w, p)->base.kind, b, SM_PLAYER_BODIES - 1) : 0;
    for (u32 k = 0; k < nb; k++) {
        s32 bc = sim_char_for(a, SM_GAME_MELEE, b[k].kind);
        w->tick = (u32)-1;
        Entity *be = bc >= 0 ? melee_spawn_fighter(w, (CharId)bc, 0, p->posture.pos, p->posture.facing) : NULL;
        if (!be) continue;
        melee_ext(be)->in.disabled = 0;
        player_add_body(w, be, (SmBodyRole)b[k].role);
        if (b[k].role == SM_BODY_FORM) be->kind = SM_KIND_DORMANT;
    }
    Entity *d = spawn(w, chr, 1, 14.0F, 0.0F, -1);
    if (!p || !d) {
        fail(who, what, "spawn");
        *ok = false;
        return 0.0F;
    }
    s32 di = (s32)(d - w->entities);
    for (s32 t = 0; t < BOUND; t++) {
        InputRaw *in = &r.in[t][0];
        if (t >= jump_at && t < jump_at + 3 && jump_at >= 0) in->buttons = SM_BTN_X;
        if (t >= b_at && t < b_at + 20) {
            in->stick_x = (s16)(offstage ? -sx : sx);
            in->stick_y = sy;
            in->buttons |= SM_BTN_B;
        }
    }
    r.len = BOUND;
    const s32 snap_at = b_at + 6, resim = 40;
    u64 sums[40];
    bool special_seen = false, done = false;
    s32 t_done = -1;
    char buf[160];
    *ok = true;
    for (s32 t = 0; t < r.len; t++) {
        // offstage: drift back toward the stage while airborne (decided live, replayed by the resim)
        if (offstage && t >= b_at + 20 && p->situation == SM_AIR) {
            r.in[t][0].stick_x = -60;   // up and back toward the stage (an aimed recovery goes there)
            r.in[t][0].stick_y = 70;
        }
        if (t == snap_at) sim_save(&s_sim, s_snap);
        sim_step(&s_sim, r.in[t]);
        w = &s_sim.world;
        p = player_active(w, 0);   // the active body (a transformation swaps it)
        if (t >= snap_at && t < snap_at + resim) sums[t - snap_at] = sim_checksum(&s_sim);
        if (t == snap_at + resim - 1) {   // restore and resim the same frames
            sim_load(&s_sim, s_snap);
            for (s32 k = 0; k < resim; k++) {
                sim_step(&s_sim, r.in[snap_at + k]);
                if (sim_checksum(&s_sim) != sums[k]) {
                    snprintf(buf, sizeof buf, "resim differs at frame %d after the restore", k);
                    fail(who, what, buf);
                    *ok = false;
                    break;
                }
            }
            if (!*ok) return 0.0F;
            w = &s_sim.world;
            p = player_active(w, 0);   // the active body (a transformation swaps it)
        }
        Vec3 q = p->posture.pos;
        if (!isfinite(q.x) || !isfinite(q.y) || fabsf(q.x) > 260.0F || q.y < -150.0F || q.y > 250.0F) {
            snprintf(buf, sizeof buf, "position (%.1f, %.1f) at frame %d in state %d", q.x, q.y, t, p->sm.id);
            fail(who, what, buf);
            *ok = false;
            return 0.0F;
        }
        if (p->sm.id <= MS_DEADUPFALL + 4) {   // Dead* (0..10): KO'd
            snprintf(buf, sizeof buf, "KO'd at frame %d", t - b_at);
            fail(who, what, buf);
            *ok = false;
            return 0.0F;
        }
        if (t >= b_at && p->sm.id >= MS_COUNT) special_seen = true;
        if (s_verbose > 1 && t >= b_at && t < b_at + 120 && (t - b_at) % 4 == 0)
            printf("    %s %s t=%d ms=%d %s pos=(%.1f,%.1f) sit=%d\n", who, what, t - b_at, p->sm.id,
                   entity_state(w, p) ? entity_state(w, p)->name : "?", q.x, q.y, p->situation);
        if (t > b_at + 21 && special_seen && calm(p) && !done) {
            done = true;
            t_done = t - b_at;
        }
    }
    if (!special_seen && !offstage) {
        // a fighter with no special in this direction just does nothing: fine
        if (s_verbose) printf("    %s %s: no special state\n", who, what);
    }
    if (!done && special_seen) {
        snprintf(buf, sizeof buf, "not back to Wait/ledge within %d frames (state %d %s, pos %.1f,%.1f)", BOUND - b_at,
                 p->sm.id, entity_state(w, p) ? entity_state(w, p)->name : "?", p->posture.pos.x, p->posture.pos.y);
        fail(who, what, buf);
        *ok = false;
    }
    f32 dmg = w->entities[di].fighter.percent;
    if (s_verbose) printf("  %s %s: %s, done at %d, dummy %.1f%%\n", who, what, special_seen ? "special" : "none", t_done, dmg);
    return dmg;
}

int main(int argc, char **argv)
{
    const char *iso = SM_IMAGE_MELEE();
    const char *only[32];
    int nonly = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
        else if (!strcmp(argv[i], "-v")) s_verbose++;
        else if (nonly < 32) only[nonly++] = argv[i];
    }
    char err[256];
    if (melee_open(iso, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    s_snap = malloc(SIM_STATE_MAX);
    int nf = 0;
    for (s32 i = 0; kMtFighters[i]; i++) {
        s32 kind = kMtFighters[i]->kind;
        const char *who = NULL;
        static const char *const kNames[] = { "mario", "fox", "captain", "donkey", "kirby", "koopa", "link", "seak",
                                              "ness", "peach", "popo", "nana", "pikachu", "samus", "yoshi", "purin",
                                              "mewtwo", "luigi", "mars", "zelda", "clink", "drmario", "falco", "pichu",
                                              "gamewatch", "ganon", "emblem" };
        who = kNames[kind];
        bool want = nonly == 0 && kind != MELEE_FT_NANA;   // Nana: as Popo's partner
        for (int k = 0; k < nonly; k++) want |= !strcmp(only[k], who);
        if (!want) continue;
        static MatchAssets a;
        match_assets_init(&a);
        if (melee_match_begin(&a, err, sizeof err)) { fail(who, "setup", err); continue; }
        s32 chr = melee_match_add_char(&a, kind);
        if (chr < 0) { fail(who, "setup", "add char"); continue; }
        SmBodySpec bs[SM_PLAYER_BODIES];
        u32 nbs = melee_bodies(kind, bs, SM_PLAYER_BODIES - 1);
        for (u32 k = 0; k < nbs; k++) melee_match_add_char(&a, bs[k].kind);
        if (melee_match_set_stage(&a, "last", err, sizeof err)) { fail(who, "setup", err); continue; }
        melee_match_end(&a);
        nf++;
        static const struct { const char *name; s8 sx, sy; } kDir[4] = {
            { "N", 0, 0 }, { "S", 100, 0 }, { "Hi", 0, 110 }, { "Lw", 0, -110 } };
        f32 best = 0.0F;
        int ok_runs = 0, runs = 0;
        for (int d = 0; d < 4; d++) {
            char what[32];
            bool ok;
            snprintf(what, sizeof what, "ground %s", kDir[d].name);
            f32 dmg = scenario(&a, chr, who, what, (Vec2){ 0.0F, 0.0F }, false, -1, 20, kDir[d].sx, kDir[d].sy, &ok);
            runs++, ok_runs += ok;
            if (dmg > best) best = dmg;
            snprintf(what, sizeof what, "air %s", kDir[d].name);
            dmg = scenario(&a, chr, who, what, (Vec2){ 0.0F, 0.0F }, false, 20, 30, kDir[d].sx, kDir[d].sy, &ok);
            runs++, ok_runs += ok;
            if (dmg > best) best = dmg;
        }
        // the recovery: facing the stage, below and outside its right edge
        bool ok;
        scenario(&a, chr, who, "recovery Hi", (Vec2){ FD_EDGE + 22.0F, -18.0F }, true, -1, 4, 30, 110, &ok);
        runs++, ok_runs += ok;
        if (best <= 0.0F) fail(who, "hit", "no special hurt the dummy");
        printf("%s: %d/%d runs ok, best dummy damage %.1f%%\n", who, ok_runs, runs, best);
        match_assets_free(&a);
    }
    printf(s_fail ? "FAIL: %d problems over %d fighters\n" : "ok: %d problems over %d fighters\n", s_fail, nf);
    return s_fail != 0;
}
