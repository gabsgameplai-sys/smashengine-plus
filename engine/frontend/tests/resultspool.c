// frontend_resultspool — the victory screens' pool and the match-end transition, without game data (FRONTEND §3.10
// "The victory screen"; ui/results_pool.h, ui/vtrans.h):
//   1. the bag: every screen once per round of n matches (no repeats until the bag is spent), for pools of 1..12;
//      the same seed deals the same screens (a pinned sequence: two builds agree); another seed deals another order;
//      a pool of one always deals its one; adding an entry (n + 1) still deals each once a round;
//   2. the generic screen's draw list: one kill-frame scene command (killframe.h) carrying kf_shot_at's shot (the
//      deciding KO's frame first, the next a hold later, the caption naming it; the failsafe without KOs) over the
//      paper's picture rectangle (flagged UI_MODELF_STILL: a source, not drawn); the winner's line stamped on the
//      paper once it has settled, the stats from 30, START's prompt from its start tick; a pure function of the state
//      (two emits are byte-identical);
//   2b. the paper (ui/paperfx.h): every entrance starts away from rest and settles on it by its land tick, moves
//      continuously, is deterministic, is dealt over all PAPER_ANIMS; every background fits the draw list, turns, and
//      is the same bytes twice; the rotated stroke text and shapes tessellate (ui_render's commands);
//   4. the light mode's transition (vtrans_at_light, vtrans_light_*: the pieces tile the screen at the start and leave by the end)
//   3. the transition's timing (vtrans_at_mode): none while playing; the victory lap's live game to VT_START, then the
//      live frame's radial burst over the wireframe (VT_BURST_TICKS, eased out, the lap ending with it), the drift to
//      VT_DARK_AT, DARK, in order and monotonic, all done before the results open; the debug frame-only mode.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "fsession.h"
#include "ui/mlgcine.h"
#include "ui/paperfx.h"
#include "ui/results_pool.h"
#include "ui/mlgcine.h"
#include "ui/vtrans.h"

static int s_fail;
#define CHECK(c, ...)                                                                                                            \
    do {                                                                                                                         \
        if (!(c)) {                                                                                                              \
            s_fail++;                                                                                                            \
            printf("  FAIL  ");                                                                                                  \
            printf(__VA_ARGS__);                                                                                                 \
            printf("\n");                                                                                                        \
        }                                                                                                                        \
    } while (0)

static void bag(void)
{
    printf("1. the bag\n");
    for (s32 n = 1; n <= 12; n++)
        for (u32 seed = 1; seed < 40; seed++)
            for (u32 round = 0; round < 6; round++) {
                u32 seen = 0;
                for (s32 k = 0; k < n; k++) {
                    s32 d = results_pool_deal(seed, round * (u32)n + (u32)k, n);
                    CHECK(d >= 0 && d < n, "n %d seed %u: deal %d out of range", (int)n, seed, (int)d);
                    if (d >= 0 && d < n) seen |= 1u << d;
                }
                CHECK(seen == (1u << n) - 1u, "n %d seed %u round %u: not every screen once (%x)", (int)n, seed, round, seen);
            }
    // pinned: the deal is part of the synced flow, so it must not drift between builds (a change bumps NETPLAY_BUILD_ID)
    static const s32 kPinned[10] = { 2, 1, 0, 4, 3, 1, 3, 4, 2, 0 };
    s32 got[10];
    for (u32 m = 0; m < 10; m++) got[m] = results_pool_deal(12345u, m, 5);
    printf("  seed 12345, n 5: %d %d %d %d %d | %d %d %d %d %d\n", got[0], got[1], got[2], got[3], got[4], got[5], got[6], got[7], got[8], got[9]);
    CHECK(!memcmp(got, kPinned, sizeof got), "the pinned deal for seed 12345 changed");
    bool differs = false;
    for (u32 m = 0; m < 10; m++) differs |= results_pool_deal(54321u, m, 5) != got[m];
    CHECK(differs, "another seed deals another order");
    for (u32 m = 0; m < 50; m++) CHECK(results_pool_deal(m * 77u, m, 1) == 0, "a pool of one deals its one");
    // the registered pool: the screen for the session's last match
    CHECK(kResultsScreenCount >= 1 && kResultsScreens[0].emit == results_generic_emit, "entry 0 is the generic screen");
    FsState st;
    memset(&st, 0, sizeof st);
    st.seed = 99;
    for (u32 mc = 1; mc < 20; mc++) {
        st.match_count = mc;
        const ResultsScreen *rs = results_pool_screen(&st);
        CHECK(rs == &kResultsScreens[results_pool_deal(99, mc - 1, kResultsScreenCount)], "results_pool_screen deals match %u", mc);
    }
}

static s32 find_text(const UiDrawList *dl, const char *s)
{
    for (s32 i = 0; i < dl->count; i++)
        if (dl->cmd[i].kind == UI_CMD_TEXT && strstr(dl->cmd[i].text, s)) return i;
    return -1;
}

static void generic(void)
{
    printf("2. the generic screen\n");
    static SessionContent c;
    static FsState st;
    static UiDrawList a, b;
    memset(&c, 0, sizeof c);
    memset(&st, 0, sizeof st);
    c.nroster = 3;
    const s32 games[3] = { MGAME_SSB64, MGAME_MELEE, MGAME_ULTIMATE };
    const char *labels[3] = { "MARIO", "FOX", "PIKACHU" };
    for (s32 p = 0; p < 3; p++) {
        c.roster[p].game = games[p], c.roster[p].kind = 2 + p, c.roster[p].ok = c.roster[p].avail = true;
        snprintf(c.roster[p].label, sizeof c.roster[p].label, "%s", labels[p]);
        st.desc.slot[p].active = 1, st.desc.slot[p].game = (u8)games[p], st.desc.slot[p].kind = (s16)(2 + p), st.desc.slot[p].costume = (s8)p;
    }
    st.desc.slot[2].flags = MSLOT_CPU | 5 << 4;
    st.desc.stage_game = MGAME_MELEE;
    MatchStats *m = &st.stats;
    m->nplayers = 3, m->winner = 1;
    m->place[0] = 1, m->place[1] = 0, m->place[2] = 2, m->place[3] = 0xFF;
    m->kos[1] = 3, m->falls[0] = 2, m->sds[2] = 1;
    // the winner (P2) KO'd P1 twice: the scene's shot is kf_shot_at's (the deciding KO's frame first)
    kf_log_hit(&st.kills, 1, 0, 300), kf_log_ko(&st.kills, 0, 1);
    kf_log_hit(&st.kills, 1, 0, 700), kf_log_ko(&st.kills, 0, 1);
    a.count = 0;
    results_generic_emit(&st, &c, 0, &a);
    s32 nm = 0, nshot = 0;
    for (s32 i = 0; i < a.count; i++) {
        const UiCmd *k = &a.cmd[i];
        if (k->kind != UI_CMD_MODEL) continue;
        if (k->id == UI_MODEL_MATCH_SHOT) {   // the picture: the match's screenshot of the deciding KO's hit (its IMPACT: 700 + KF_PREHIT_TICKS)
            CHECK(k->arg[0] == 700u + KF_PREHIT_TICKS, "the picture is the deciding hit's impact (tick %u)", k->arg[0]);
            nshot++;
            continue;
        }
        CHECK(k->id == UI_MODEL_KILL_FRAME, "the scene is the kill frame (scene %u)", k->id);
        CHECK(k->arg[0] == 700 && (k->arg[1] & 0xFF) == 1 && ((k->arg[1] >> 8) & 0xFF) == 0 && ((k->arg[1] >> 16) & 0xFF) == KF_SRC_KILL &&
                  (k->arg[1] >> 24) == 1 && ((k->arg[2] >> 16) & 0xFF) == 2,
              "tic 0: the deciding KO's frame (tick %u, args %08x %08x)", k->arg[0], k->arg[1], k->arg[2]);
        CHECK(k->w * 3.0F > k->h * 4.0F - 0.01F && k->w * 3.0F < k->h * 4.0F + 0.01F && k->w > 100.0F, "the scene is the paper's 4:3 picture (%.0f x %.0f)",
              (double)k->w, (double)k->h);
        CHECK((k->arg[2] >> 24) & UI_MODELF_STILL, "the scene is flagged as the picture's source (%08x)", k->arg[2]);
        nm++;
    }
    CHECK(nm == 1 && nshot == 1, "one scene command and one picture (%d, %d)", (int)nm, (int)nshot);
    a.count = 0;
    results_generic_emit(&st, &c, VICTORY_FRAME_HOLD_TICKS + 5, &a);
    for (s32 i = 0; i < a.count; i++)
        if (a.cmd[i].kind == UI_CMD_MODEL && a.cmd[i].id == UI_MODEL_KILL_FRAME)
            CHECK(a.cmd[i].arg[0] == 300 && (a.cmd[i].arg[2] & 0xFFFF) == 5, "a hold later: the first KO's frame, 5 ticks in");
    CHECK(find_text(&a, "KO 1/2") >= 0 && find_text(&a, "P2 FOX  >  P1 MARIO") >= 0, "the caption names the frame and who on whom");
    memset(&st.kills, 0, sizeof st.kills);   // (no KO, no hit: the decided tick's failsafe)
    st.kills.decided_tick = 900;
    a.count = 0;
    results_generic_emit(&st, &c, 0, &a);
    nm = 0;
    for (s32 i = 0; i < a.count; i++)
        if (a.cmd[i].kind == UI_CMD_MODEL && a.cmd[i].id == UI_MODEL_KILL_FRAME) {
            nm++;
            CHECK(((a.cmd[i].arg[1] >> 16) & 0xFF) == KF_SRC_DECIDED && a.cmd[i].arg[0] == 900, "the failsafe");
        } else if (a.cmd[i].kind == UI_CMD_MODEL && a.cmd[i].id == UI_MODEL_MATCH_SHOT) {
            CHECK(a.cmd[i].arg[0] == 900, "the failsafe's picture is the decided tick's frame (%u)", a.cmd[i].arg[0]);
        }
    CHECK(nm == 1, "one scene command without KOs either (%d)", (int)nm);
    CHECK(find_text(&a, "WINS!") < 0 && find_text(&a, "1ST") < 0, "tic 0: no winner's line, no stats yet");
    a.count = 0;
    results_generic_emit(&st, &c, 100, &a);
    s32 w = find_text(&a, "WINS!");
    CHECK(w >= 0 && strstr(a.cmd[w].text, "FOX"), "tic 100 (the paper has settled): \"FOX WINS!\"");
    a.count = 0;
    results_generic_emit(&st, &c, 30, &a);
    CHECK(find_text(&a, "KOS") < 0 && find_text(&a, "FALLS") < 0 && find_text(&a, "SDS") < 0, "tic 30: no stats panels (KOS / FALLS / SDS are gone)");
    a.count = 0;
    results_generic_emit(&st, &c, 60, &a);
    CHECK(find_text(&a, "P3 CPU") >= 0, "tic 60: the CPU is marked on its box (P3 CPU)");
    CHECK(find_text(&a, "PRESS START") < 0, "no START prompt before its tick");
    a.count = 0;
    results_generic_emit(&st, &c, 120, &a);
    CHECK(find_text(&a, "PRESS START") >= 0, "the START prompt from its tick (%d)", (int)RESULTS_GENERIC_START_TICK);
    {   // the fighter boxes (UI_MODEL_RESULT_FIGHTER): the winner's tall one at the right edge, the others' row along the bottom, 2nd place at its right
        s32 nbox = 0, wbox = -1;
        f32 xr[SESSION_MAX_PLAYERS];
        s32 pl_of[SESSION_MAX_PLAYERS];
        for (s32 i = 0; i < a.count; i++)
            if (a.cmd[i].kind == UI_CMD_MODEL && a.cmd[i].id == UI_MODEL_RESULT_FIGHTER && nbox < SESSION_MAX_PLAYERS) {
                const s32 port = (s32)((a.cmd[i].arg[0] >> 16) & 0xFF);
                xr[nbox] = a.cmd[i].x, pl_of[nbox] = port;
                if (port == (s32)st.stats.winner) wbox = nbox;
                nbox++;
            }
        CHECK(nbox == 3 && wbox >= 0, "tic 120: a fighter box per player (%d)", (int)nbox);
        f32 x2 = -1.0F, x3 = -1.0F, ywin = 0.0F, yoth = 0.0F;
        for (s32 i = 0; i < a.count; i++)
            if (a.cmd[i].kind == UI_CMD_MODEL && a.cmd[i].id == UI_MODEL_RESULT_FIGHTER) {
                const s32 port = (s32)((a.cmd[i].arg[0] >> 16) & 0xFF);
                if (port == (s32)st.stats.winner) ywin = a.cmd[i].y;
                else if (st.stats.place[port] == 1) x2 = a.cmd[i].x, yoth = a.cmd[i].y;
                else if (st.stats.place[port] == 2) x3 = a.cmd[i].x;
                CHECK(((a.cmd[i].arg[1] >> 8) & 0xF) == (port == (s32)st.stats.winner ? UI_RESF_WAIT : UI_RESF_LOSE), "the winner waits, the others applaud");
                CHECK(a.cmd[i].x + a.cmd[i].w <= UI_SPACE_W && a.cmd[i].y + a.cmd[i].h <= UI_SPACE_H, "a box is on the screen");
            }
        CHECK(x2 > x3 && x3 >= 0.0F, "2nd place at the right of 3rd (%.1f, %.1f)", (double)x2, (double)x3);
        CHECK(ywin < yoth, "the winner's box starts above the others' row");
        for (s32 i = 0; i < a.count; i++)
            if (a.cmd[i].kind == UI_CMD_MODEL && a.cmd[i].id == UI_MODEL_RESULT_FIGHTER) {
                const s32 port = (s32)((a.cmd[i].arg[0] >> 16) & 0xFF);
                if (port == (s32)st.stats.winner) {
                    CHECK(a.cmd[i].h > a.cmd[i].w * 1.4F, "the winner's box is tall (%.0f x %.0f)", (double)a.cmd[i].w, (double)a.cmd[i].h);
                    CHECK(a.cmd[i].x + a.cmd[i].w >= UI_SPACE_W - 8.0F && a.cmd[i].y <= 8.0F && a.cmd[i].y + a.cmd[i].h >= UI_SPACE_H - 14.0F,
                          "the winner's box takes the whole right section");
                } else {
                    CHECK(a.cmd[i].y + a.cmd[i].h >= UI_SPACE_H - 18.0F && a.cmd[i].x + a.cmd[i].w < 214.0F, "an other's box is in the bottom row, left of the winner's");
                }
            }
        (void)xr, (void)pl_of;
    }
    memset(&a, 0, sizeof a), memset(&b, 0, sizeof b);
    results_generic_emit(&st, &c, 77, &a);
    results_generic_emit(&st, &c, 77, &b);
    CHECK(!memcmp(&a, &b, sizeof a), "two emits of one state are byte-identical");
    printf("  %d commands at tic 77\n", (int)a.count);
}

static void paper(void)
{
    printf("2b. the paper\n");
    // the trig: close to the library's
    f32 worst = 0.0F;
    for (s32 i = -720; i <= 720; i++) {
        const f32 x = (f32)i * 0.01F * 3.14159265F;
        f32 e = pf_sin(x) - (f32)sin((double)x);
        worst = e < 0.0F ? (-e > worst ? -e : worst) : (e > worst ? e : worst);
    }
    CHECK(worst < 0.0025F, "pf_sin within 0.0025 of sin (%.4f)", (double)worst);
    // every entrance: away from rest at the start, at rest from its land tick, no jumps between ticks, the same twice
    for (s32 an = 0; an < PAPER_ANIMS; an++) {
        const u32 land = paper_land_tick(an);
        CHECK(land >= 20u && land <= 64u, "%s lands within a second (%u)", paper_anim_name(an), land);
        for (u32 seed = 1; seed < 6; seed++) {
            const f32 tilt = paper_tilt(seed);
            CHECK((tilt < -1.2F && tilt > -3.6F) || (tilt > 1.2F && tilt < 3.6F), "the rest tilt is a slight one (%.2f)", (double)tilt);
            const PaperPose p0 = paper_pose(an, seed, 0), pl = paper_pose(an, seed, land + 90);
            const f32 dx = p0.x - PAPER_REST_X, dy = p0.y - PAPER_REST_Y;
            CHECK(dx * dx + dy * dy > 4.0F || p0.sx < 0.9F || p0.sy < 0.9F || p0.sx > 1.1F || p0.alpha < 1.0F, "%s starts away from rest", paper_anim_name(an));
            const f32 ex = pl.x - PAPER_REST_X, ey = pl.y - PAPER_REST_Y, er = pl.rot - tilt;
            CHECK(ex * ex + ey * ey < 4.0F && pl.sx > 0.99F && pl.sx < 1.01F && pl.sy > 0.99F && pl.sy < 1.01F && er > -1.0F && er < 1.0F && pl.alpha == 1.0F,
                  "%s at rest after landing (%.2f,%.2f scale %.3f,%.3f rot %.2f)", paper_anim_name(an), (double)ex, (double)ey, (double)pl.sx, (double)pl.sy, (double)er);
            const PaperPose a = paper_pose(an, seed, 33), b = paper_pose(an, seed, 33);
            CHECK(!memcmp(&a, &b, sizeof a), "%s is a pure function of (seed, tick)", paper_anim_name(an));
            for (u32 t = 1; t < land + 40u; t++) {   // continuity: a tick never jumps the sheet more than it should (the slam's shake and a spin's turn aside)
                const PaperPose u = paper_pose(an, seed, t - 1), v = paper_pose(an, seed, t);
                const f32 mx = v.x - u.x, my = v.y - u.y;
                CHECK(mx * mx + my * my < 60.0F * 60.0F, "%s tick %u: no teleport (%.1f, %.1f)", paper_anim_name(an), t, (double)mx, (double)my);
                if (my * my > 60.0F * 60.0F) break;
            }
        }
    }
    // the deal: every entrance turns up over a few hundred matches
    s32 hist[PAPER_ANIMS] = { 0 };
    for (u32 m = 0; m < 400; m++) hist[paper_anim_of(paper_seed(777u, m, m & 3u))]++;
    s32 hit = 0;
    for (s32 an = 0; an < PAPER_ANIMS; an++) hit += hist[an] > 20;
    CHECK(hit == PAPER_ANIMS, "every entrance is dealt (%d of %d dealt over 20 of 400 matches)", (int)hit, PAPER_ANIMS);
    CHECK(paper_seed(1, 2, 3) == paper_seed(1, 2, 3) && paper_seed(1, 2, 3) != paper_seed(1, 3, 3), "the seed follows the match");
    // the backgrounds
    static UiDrawList a, b;
    for (s32 bg = 0; bg < PAPER_BGS; bg++) {
        a.count = 0, b.count = 0;
        paper_bg_emit(&a, bg, 100, ui_rgba(200, 60, 60, 255));
        paper_bg_emit(&b, bg, 100, ui_rgba(200, 60, 60, 255));
        CHECK(a.count > 1 && a.count < UI_DL_MAX / 2 && a.count == b.count && !memcmp(a.cmd, b.cmd, (size_t)a.count * sizeof a.cmd[0]), "background %s: %d commands, the same twice", paper_bg_name(bg), (int)a.count);
        b.count = 0;
        paper_bg_emit(&b, bg, 700, ui_rgba(200, 60, 60, 255));
        CHECK(a.count == b.count && memcmp(&a.cmd[2], &b.cmd[2], sizeof a.cmd[0]) != 0, "background %s turns with the ticks", paper_bg_name(bg));
    }
    // the screen's whole list at the worst point stays far inside the draw list
    CHECK(UI_DL_MAX >= 4 * 1700, "the list is big enough for the dot grid (%d)", UI_DL_MAX);
}

static void timing(void)
{
    printf("3. the transition's timing\n");
    CHECK(vtrans_at_mode(0, 0.5F, false).phase == VT_NONE, "playing: no transition");
    const VtFrame f1 = vtrans_at_mode(1, 0.0F, false), fl = vtrans_at_mode(VT_START - 1, 0.99F, false);
    CHECK(f1.phase == VT_LAP && fl.phase == VT_LAP && f1.wire == 0.0F && fl.burst == 0.0F,
          "the victory lap: the live game alone from tick 1 to VT_START (%u)", (unsigned)VT_START);
    const VtFrame fs = vtrans_at_mode(VT_START, 0.0F, false);
    CHECK(fs.phase == VT_BURST && fs.copy == 1.0F && fs.burst == 0.0F && fs.wire == 1.0F && fs.drift == 0.0F,
          "VT_START: the live frame whole over the wireframe, already there at full strength; the burst at its start");
    CHECK(VT_BURST_TICKS >= 12u && VT_BURST_TICKS <= 24u, "a quick burst (%u ticks)", (unsigned)VT_BURST_TICKS);
    const VtFrame fh = vtrans_at_mode(VT_START + VT_BURST_TICKS / 2, 0.0F, false);
    CHECK(fh.burst > 0.5F && fh.burst < 0.9F, "eased out: half the burst's time covers more than half the radius (%.2f)", (double)fh.burst);
    const VtFrame fe = vtrans_at_mode(VT_LAP_END, 0.0F, false);
    CHECK(fe.phase == VT_DRIFT && fe.burst == 1.0F && fe.wire == 1.0F, "the lap's end: the burst done, the edges drifting");
    CHECK(VT_LAP_END == VT_START + VT_BURST_TICKS, "the sim stops as the burst covers the screen");
    const VtFrame fm = vtrans_at_mode(VT_START + VT_DRIFT_TICKS / 2, 0.0F, false);
    CHECK(fm.drift > 0.45F && fm.drift < 0.55F, "the drift runs VT_DRIFT_TICKS from VT_START");
    const VtFrame fd = vtrans_at_mode(VT_DARK_AT, 0.0F, false);
    CHECK(fd.phase == VT_DARK && fd.drift == 1.0F && fd.wire == 0.0F && fd.burst == 1.0F, "dark at VT_DARK_AT");
    CHECK(FSESSION_GAME_TICKS == VT_GAME_TICKS && VT_DARK_AT + VT_DARK_GAP == FSESSION_GAME_TICKS && VT_DRIFT_TICKS >= 90u,
          "the GAME! window (%d) holds the lap, the burst and a drift of about 100 ticks, then a short dark gap", FSESSION_GAME_TICKS);
    // the debug frame-only mode ($SM_VTRANS_FRAME): the live frame whole, no burst, no wireframe, dimming in a straight line
    const VtFrame g1 = vtrans_at_mode(VT_START, 0.0F, true), gm = vtrans_at_mode(VT_START + VT_DRIFT_TICKS / 2, 0.0F, true);
    CHECK(g1.copy == 1.0F && g1.burst == 0.0F && g1.wire == 0.0F && gm.copy > 0.45F && gm.copy < 0.55F && gm.burst == 0.0F,
          "frame-only: the frame alone, whole, dimming linearly");
    VtFrame prev = f1;
    s32 order_bad = 0;
    for (u32 t = 1; t <= FSESSION_GAME_TICKS; t++)
        for (s32 q = 0; q < 4; q++) {
            VtFrame f = vtrans_at_mode(t, (f32)q * 0.25F, false);
            order_bad += f.phase < prev.phase || f.burst < prev.burst - 1e-6F || f.drift < prev.drift - 1e-6F || f.copy != 1.0F;
            prev = f;
        }
    CHECK(!order_bad, "phases in order, the burst and the drift only advance, the frame never dims (%d bad)", (int)order_bad);
}

// The stage game's own match end (vtrans.h VTE_*): the lap's pace, the wipe, the card, and their leaving over the results.
static void game_end(void)
{
    printf("5. the stage game's own match end (Ultimate, Smash 4: day only)\n");
    CHECK(vtrans_end_kind_for(SM_GAME_ULTIMATE, false) == VTE_ULT && vtrans_end_kind_for(SM_GAME_SM4SH, false) == VTE_SM4SH &&
          vtrans_end_kind_for(SM_GAME_ULTIMATE, true) == VTE_ENGINE && vtrans_end_kind_for(SM_GAME_MELEE, false) == VTE_ENGINE,
          "the kind: the stage's game by day, the engine's at night and for the other games");
    CHECK(vtrans_end_ticks(VTE_ENGINE, 0) == FSESSION_GAME_TICKS && vtrans_end_lap_end(VTE_ENGINE, 0) == VT_LAP_END &&
          vtrans_end_handoff(VTE_ENGINE, 0) == VT_LAP_END + 1u, "the engine's own window unchanged");
    {   // the day theme's end (VTE_DAY): the engine's window and results tick, the lap through all of it at a third of the pace, the handoff in the
        // results' own step, nothing drawn over it
        u32 n = 0, last = 0;
        for (u32 t = 0; t <= FSESSION_GAME_TICKS + 1u; t++)
            if (vtrans_end_steps(VTE_DAY, 0, t)) n++, last = t;
        const VtEndFrame f = vtrans_end_at(VTE_DAY, 0, FSESSION_GAME_TICKS, 0.5F), r = vtrans_end_results_at(VTE_DAY, 0, 0.0F);
        CHECK(vtrans_end_ticks(VTE_DAY, 0) == FSESSION_GAME_TICKS && vtrans_end_lap_end(VTE_DAY, 0) == FSESSION_GAME_TICKS &&
              vtrans_end_handoff(VTE_DAY, 0) == FSESSION_GAME_TICKS + 1u && n == FSESSION_GAME_TICKS / VTE_DAY_SLOW &&
              last == FSESSION_GAME_TICKS / VTE_DAY_SLOW * VTE_DAY_SLOW && !vtrans_end_steps(VTE_DAY, 0, 1) && f.wipe == 0.0F && f.card == 0.0F &&
              r.card == 0.0F && r.mark_a == 0.0F,
              "the day end: %u slowed steps (the last at %u) through the engine's window, the results on its tick, no wipe", (unsigned)n, (unsigned)last);
        u32 lag_ok = 1, stepped = 0;   // (the effects' clock: the ticks before t that did not step)
        for (u32 t = 1; t <= FSESSION_GAME_TICKS + 1u; t++) {
            lag_ok &= vtrans_end_lag(VTE_DAY, 0, t) == (t - 1u) - stepped;
            stepped += vtrans_end_steps(VTE_DAY, 0, t);
        }
        CHECK(lag_ok && vtrans_end_lag(VTE_ENGINE, 0, 60) == 0 && vtrans_end_lag(VTE_ULT, VTE_ULT_FULL, 60) == 0, "the day end's effects clock follows the sim's steps");
    }
    // Ultimate's full-pace records after GAME!: 16 when the sign comes up at the decision (a placement KO), none after a close-up
    // whose sign was up 16 ticks before it (ge_hit), what is left of them in between; the other kinds have none
    CHECK(vtrans_end_full(VTE_ULT, 0) == VTE_ULT_FULL && vtrans_end_full(VTE_ULT, 16) == 0 && vtrans_end_full(VTE_ULT, 40) == 0 &&
          vtrans_end_full(VTE_ULT, 10) == 6 && vtrans_end_full(VTE_SM4SH, 0) == 0 && vtrans_end_full(VTE_ENGINE, 0) == 0,
          "Ultimate's full-pace records by the sign's lead");
    for (u32 full = 0; full <= VTE_ULT_FULL; full += VTE_ULT_FULL) {
        u32 n[VTE_KINDS] = { 0 };
        for (u32 k = 0; k < VTE_KINDS; k++) {
            const u32 fk = k == VTE_ULT ? full : 0u;
            for (u32 t = 0; t <= vtrans_end_ticks(k, fk) + 1u; t++) n[k] += vtrans_end_steps(k, fk, t);
        }
        CHECK(n[VTE_ENGINE] == VT_LAP_END && n[VTE_ULT] == 25u + full && n[VTE_SM4SH] == 30u, "the lap's sim steps (full %u): %u, %u, %u (want %u, %u, 30)",
              (unsigned)full, (unsigned)n[VTE_ENGINE], (unsigned)n[VTE_ULT], (unsigned)n[VTE_SM4SH], (unsigned)VT_LAP_END, (unsigned)(25u + full));
        CHECK(vtrans_end_steps(VTE_ULT, full, full + 4u) && !vtrans_end_steps(VTE_ULT, full, full + 5u) && vtrans_end_steps(VTE_ULT, full, full + VTE_ULT_LAP) &&
              (full == 0 || (vtrans_end_steps(VTE_ULT, full, 1) && vtrans_end_steps(VTE_ULT, full, full) && !vtrans_end_steps(VTE_ULT, full, full + 1u))),
              "Ultimate (full %u): the full-pace records, then a record every 4 ticks to the lap's last", (unsigned)full);
        CHECK(vtrans_end_ticks(VTE_ULT, full) == VTE_ULT_TICKS + full && vtrans_end_handoff(VTE_ULT, full) == VTE_ULT_COVER + full,
              "Ultimate (full %u): the ink, the card and the results after the quarter pace", (unsigned)full);
    }
    CHECK(!vtrans_end_steps(VTE_SM4SH, 0, 1) && !vtrans_end_steps(VTE_SM4SH, 0, VTE_SM4SH_FREEZE) && vtrans_end_steps(VTE_SM4SH, 0, VTE_SM4SH_FREEZE + 1u) &&
          vtrans_end_steps(VTE_SM4SH, 0, VTE_SM4SH_LAP), "Smash 4's freeze first, the lap's last record on the lap's last tick");
    for (u32 k = VTE_ULT; k <= VTE_SM4SH; k++) {   // (the stage games' wipes; VTE_DAY has none: below)
        const u32 full = k == VTE_ULT ? VTE_ULT_FULL : 0u;
        const u32 lap = vtrans_end_lap_end(k, full), cover = vtrans_end_handoff(k, full), end = vtrans_end_ticks(k, full);
        const VtEndFrame a = vtrans_end_at(k, full, lap, 0.99F), b = vtrans_end_at(k, full, cover, 0.0F), c = vtrans_end_at(k, full, end, 0.99F);
        CHECK(a.wipe == 0.0F && a.card == 0.0F && b.wipe == 1.0F && b.card == 1.0F && c.card == 1.0F && lap < cover && cover < end,
              "kind %u: nothing over the lap, the screen covered at the handoff and to the results", (unsigned)k);
        f32 last = 0.0F;
        bool mono = true;
        for (u32 t = lap; t <= cover; t++) mono &= vtrans_end_at(k, full, t, 0.5F).wipe >= last, last = vtrans_end_at(k, full, t, 0.5F).wipe;
        CHECK(mono, "kind %u: the wipe only grows", (unsigned)k);
        const VtEndFrame r0 = vtrans_end_results_at(k, 0, 0.0F), r1 = vtrans_end_results_at(k, 10, 0.0F), r2 = vtrans_end_results_at(k, VTE_RES_TICKS, 0.0F);
        CHECK(r0.card == 1.0F && r1.card == 0.0F && r2.card == 0.0F && r2.mark_a == 0.0F, "kind %u: the card leaves over the results' first 10 ticks", (unsigned)k);
    }
    const VtEndFrame m = vtrans_end_at(VTE_ULT, 0, VTE_ULT_COVER + 60u, 0.0F), m16 = vtrans_end_at(VTE_ULT, VTE_ULT_FULL, VTE_ULT_COVER + VTE_ULT_FULL + 60u, 0.0F);
    CHECK(m.mark == 55.0F && m.mark_a == 1.0F && m16.mark == 55.0F && vtrans_end_results_at(VTE_ULT, 40u - 1u, 0.99F).mark > 94.0F,
          "Ultimate's mark: held at frame 55, to 95 over the results");
}

// The final blow's close-up (vtrans.h VTC_*): Ultimate's finish camera's records (ge_hit's poll log from the hit's record 335: 336 .. 343 a poll
// each, 344 .. 348 eight apart, 349 one, 350 and 351 four apart, then one a poll), its camera and burst, GAME! under it; Smash 4's zoom.
static void closeup(void)
{
    printf("6. the final blow's close-up (Ultimate's finish camera, Smash 4's zoom: day only)\n");
    CHECK(vtrans_closeup_kind_for(SM_GAME_ULTIMATE, false) == VTC_NONE &&   // (Ultimate's finish camera is off: vtrans.c)
           vtrans_closeup_kind_for(SM_GAME_SM4SH, false) == VTC_SM4SH &&
          vtrans_closeup_kind_for(SM_GAME_ULTIMATE, true) == VTC_NONE && vtrans_closeup_kind_for(SM_GAME_BRAWL, false) == VTC_NONE,
          "the kind: Smash 4's by day (Ultimate's off)");
    static const u16 kPoll[] = { 1, 2, 3, 4, 5, 6, 7, 8, 16, 24, 32, 40, 48, 49, 53, 57, 58, 59, 60, 61 };   // (records 336 .. 355, polls after 335's)
    u32 bad = 0, k = 0;
    for (u32 c = 1; c <= 61; c++) {
        const bool want = k < SM_ARRAY_COUNT(kPoll) && kPoll[k] == c;
        if (want) k++;
        bad += vtrans_closeup_steps(VTC_ULT, c) != want;
    }
    CHECK(!bad && k == SM_ARRAY_COUNT(kPoll), "Ultimate: the sim steps on the game's records (%u wrong)", (unsigned)bad);
    bool every = true;
    {   // the MLG final blow (ui/mlgcine.h): the freeze spends only the stop's records, nothing steps until the resume, shots in order
        const u32 cut = mlgcine_start(MLG_STILLS), back = mlgcine_start(MLG_RESUME);
        for (u32 stop = 0; stop < 40; stop++) {
            u32 n = 0, held = 0;
            for (u32 c = 1; c < cut; c++) n += mlgcine_steps(c, stop);
            for (u32 c = cut; c < back; c++) held += mlgcine_steps(c, stop);
            CHECK(n == (stop > 2 ? (stop - 2 < cut / 12 ? stop - 2 : cut / 12) : 0) && !held && mlgcine_steps(back, stop), "mlg: stop %u spends %u records, %u held", stop, n, held);
        }
        s32 prev = MLG_NONE, stills = 0, last = -1;
        bool order = true;
        for (u32 c = 0; c <= back; c++) {
            const MlgCine m = mlgcine_at(c, 0.0F);
            order &= m.shot >= prev && m.shot <= prev + 1 && m.u >= 0.0F && m.u <= 1.0F;
            prev = m.shot;
            if (m.shot == MLG_STILLS && m.still != last) stills++, last = m.still;
        }
        CHECK(order && prev == MLG_RESUME && stills == MLG_NSTILLS && vtrans_closeup_len(VTC_MLG) == back - 1, "mlg: the shots in order, %d stills", (int)stills);
    }
    {   // the stills' cuts: in order, the first the shot's start and the last the next shot's, each within 0.25 s of the even division of 22.50 .. 33.75 s (on
        // the song's accents; the last still runs on to FALL's start on the player's first beat, 34.07 s)
        bool cuts = mlgcine_still_start(0) == mlgcine_start(MLG_STILLS) && mlgcine_still_start(MLG_NSTILLS) == mlgcine_start(MLG_FALL);
        const f32 even = (f32)(945u - mlgcine_start(MLG_STILLS)) / (f32)MLG_NSTILLS;   // (33.75 s: tick 945)
        for (s32 i = 0; i < MLG_NSTILLS; i++) {
            const f32 d = (f32)mlgcine_still_start(i) - ((f32)mlgcine_start(MLG_STILLS) + even * (f32)i);
            cuts &= mlgcine_still_start(i + 1) > mlgcine_still_start(i) + 60u && d <= 15.0F && d >= -15.0F;
            cuts &= mlgcine_at(mlgcine_still_start(i), 0.0F).still == i && mlgcine_at(mlgcine_still_start(i + 1) - 1u, 0.0F).still == i;
        }
        CHECK(cuts, "mlg: the stills' cuts on the accents, within 0.25 s of even");
    }
    {   // the player's beats (2026-12-21): FALL, RUN, RUNUP, SPIN and NOSCOPE start on the tick nearest beats 1, 4, 7, 9 and 18; REPLAY after the shot, before RETURN
        static const struct { MlgShot shot; s32 beat; } kOn[] = { { MLG_FALL, 1 }, { MLG_RUN, 4 }, { MLG_RUNUP, 7 }, { MLG_SPIN, 9 }, { MLG_NOSCOPE, 18 } };
        bool on = true;
        for (u32 i = 0; i < SM_ARRAY_COUNT(kOn); i++) {
            const f32 at = MLG_SONG_AT + (f32)mlgcine_start(kOn[i].shot) / 60.0F, d = at - mlgcine_beat(kOn[i].beat);
            on &= d < 0.0090F && d > -0.0090F;
        }
        for (s32 b = 2; b <= MLG_NBEATS; b++) on &= mlgcine_beat(b) > mlgcine_beat(b - 1);
        on &= mlgcine_start(MLG_REPLAY) > mlgcine_start(MLG_NOSCOPE) && mlgcine_start(MLG_REPLAY) < mlgcine_start(MLG_RETURN) &&
              MLG_REPLAY_HIT > MLG_SONG_AT + (f32)mlgcine_start(MLG_REPLAY) / 60.0F && MLG_REPLAY_HIT < MLG_SONG_AT + (f32)mlgcine_start(MLG_RETURN) / 60.0F;
        CHECK(on, "mlg: the shots on the player's beats, the replay between the shot and the pause");
    }
    for (u32 c = 1; c < 300; c++) every &= vtrans_closeup_steps(VTC_SM4SH, c) && vtrans_closeup_steps(VTC_NONE, c);
    CHECK(every, "Smash 4: no slow motion");
    CHECK(vtrans_closeup_cam(VTC_ULT, 0, 0.0F, 17) == 0.0F && vtrans_closeup_cam(VTC_ULT, VTC_ULT_ZOOM / 2u, 0.0F, 17) == 0.5F &&
              vtrans_closeup_cam(VTC_ULT, VTC_ULT_ZOOM, 0.0F, 17) == 1.0F && vtrans_closeup_cam(VTC_ULT, VTC_ULT_CUT - 1u, 0.99F, 17) == 1.0F &&
              vtrans_closeup_cam(VTC_ULT, VTC_ULT_CUT, 0.0F, 17) == 1.0F && vtrans_closeup_cam(VTC_ULT, VTC_ULT_LEN, 0.0F, 17) < 0.8F &&
              vtrans_closeup_cam(VTC_ULT, VTC_ULT_LEN + 20u, 0.0F, 17) < 0.05F && vtrans_closeup_backdrop(VTC_ULT, 1, 0.0F) == 1.0F &&
              vtrans_closeup_backdrop(VTC_ULT, VTC_ULT_CUT, 0.0F) == 0.0F,
          "Ultimate: the camera moves in over the zoom, holds with the burst to the cut, then the match camera catches up");
    CHECK(vtrans_closeup_sign(VTC_ULT) > VTC_ULT_ZOOM && vtrans_closeup_sign(VTC_ULT) < VTC_ULT_CUT && vtrans_closeup_sign(VTC_SM4SH) == 0,
          "Ultimate's GAME! under the close-up, before the stop's cut; Smash 4's after the KO");
    CHECK(vtrans_closeup_cam(VTC_SM4SH, 10, 0.0F, 10) == 1.0F && vtrans_closeup_cam(VTC_SM4SH, 10 + VTC_SM4SH_OUT, 0.0F, 10) == 0.0F &&
          vtrans_closeup_cam(VTC_SM4SH, 12, 0.0F, 10) < 1.0F && vtrans_closeup_backdrop(VTC_SM4SH, 1, 0.0F) == 0.0F,
          "Smash 4: the zoom holds through the stop, leaves after it, no backdrop");
}

static void light(void)
{
    printf("4. the light mode's transition (SSB64's freeze frame, then pieces of it leaving)\n");
    CHECK(vtrans_at_light(0, 0.5F).phase == VT_NONE, "playing: none");
    CHECK(vtrans_at_light(1, 0.0F).phase == VT_LAP && vtrans_at_light(VT_START - 1, 0.99F).phase == VT_LAP, "the lap as in dark mode, to VT_START");
    const VtFrame a = vtrans_at_light(VT_START, 0.0F), b = vtrans_at_light(FSESSION_GAME_TICKS, 0.9F);
    CHECK(a.phase == VT_FREEZE && b.phase == VT_FREEZE && a.copy == 1.0F && b.copy == 1.0F && a.burst == 0.0F && a.wire == 0.0F,
          "from VT_START the frame is frozen, whole, held to the results (the same window as dark mode: %d ticks)", FSESSION_GAME_TICKS);
    f32 p = -1.0F;
    CHECK(vtrans_light_at(0, 0.0F, &p) && p == 0.0F && vtrans_light_at(VTL_TICKS - 1, 0.99F, &p) && p < 1.0F && !vtrans_light_at(VTL_TICKS, 0.0F, &p),
          "the photo shows for the results' first %u ticks and not after", (unsigned)VTL_TICKS);
    s32 kinds_seen = 0;
    for (u32 sd = 0; sd < 64u; sd++) kinds_seen |= 1 << vtrans_light_kind(sd);
    CHECK(kinds_seen == (1 << VTL_KINDS) - 1 && vtrans_light_kind(12345u) == vtrans_light_kind(12345u), "every way gets dealt, and the same seed the same way");
    for (u32 k = 0; k < VTL_KINDS; k++) {
        VtPiece pc[VTL_PIECES_MAX];
        s32 n = vtrans_light_pieces(k, 77u, 0.0F, 16.0F / 9.0F, pc, VTL_PIECES_MAX);
        f32 area = 0.0F;
        bool still = true;
        for (s32 i = 0; i < n; i++) {
            area += (pc[i].u1 - pc[i].u0) * (pc[i].v1 - pc[i].v0) * pc[i].sx * pc[i].sy * pc[i].a;
            still &= fabsf(pc[i].dx) < 0.003F && fabsf(pc[i].dy) < 0.003F && fabsf(pc[i].rot) < 0.003F && fabsf(pc[i].sx - 1.0F) < 0.003F && fabsf(pc[i].sy - 1.0F) < 0.003F && pc[i].a == 1.0F;   // (the trig's own error is ~0.001)
        }
        CHECK(n > 0 && n <= VTL_PIECES_MAX && area > 0.995F && area < 1.005F && still, "way %u: %d pieces tile the whole screen, unmoved, at progress 0", k, (int)n);
        // at the end nothing of the photo is left on the screen: each piece gone, edge-on or off the bottom
        n = vtrans_light_pieces(k, 77u, 1.0F, 16.0F / 9.0F, pc, VTL_PIECES_MAX);
        s32 left = 0;
        for (s32 i = 0; i < n; i++) left += pc[i].a > 0.01F && pc[i].sx * pc[i].sy > 0.02F && (pc[i].v0 + pc[i].v1) * 0.5F + pc[i].dy < 1.3F;
        CHECK(left == 0, "way %u: nothing of it is left at the end (%d)", k, (int)left);
        // the same input, the same pieces
        VtPiece q[VTL_PIECES_MAX];
        vtrans_light_pieces(k, 77u, 0.37F, 1.7F, pc, VTL_PIECES_MAX);
        vtrans_light_pieces(k, 77u, 0.37F, 1.7F, q, VTL_PIECES_MAX);
        CHECK(!memcmp(pc, q, sizeof pc[0] * 2), "way %u: deterministic", k);
    }
}

int main(void)
{
    bag();
    generic();
    paper();
    timing();
    light();
    game_end();
    closeup();
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail ? 1 : 0;
}
