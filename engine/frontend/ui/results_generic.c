// results_generic.c — the generic victory screen (results_pool.h entry 0), the same for every game: a synced surface
// (ui.h rules). A sheet of PAPER (paperfx.h) holds a 4:3 picture and animates onto the scene (one of PAPER_ANIMS entrances,
// dealt per match from synced state) over the theme's background (drawn by the app under this list: app/css cssview_backdrop). The picture is a
// PLACEHOLDER for now; its source is the winner's KILL FRAMES (killframe.h): the moment before each KO it scored, the
// fighters re-posed as the match drew them in studio lighting with nothing else, one at a time (kf_shot_at: the deciding
// KO first, then the others in order, VICTORY_FRAME_HOLD_TICKS each), its failsafes without one (the winner's last
// landed hit, then the decided tick, then a plain pose). One model command (UI_MODEL_KILL_FRAME, flagged
// UI_MODELF_STILL: the renderer draws nothing for it yet) carries the shot over the picture's rest rectangle: the pose's
// World tick and who it is about; the bumper studio's composite will be built from it and drawn on the paper. Captions
// on the picture name the frame; the sheet's bottom strip is stamped "<NAME> WINS!" when it has settled. A CPU player is
// marked "Pn CPU", a player who left DISCONNECTED. (No stats: the KOs / falls / self-destructs panels are gone.)
//   tic 0    the background, the paper comes in (its entrance's own length: paper_land_tick, at most ~60 ticks)
//   settled  "<NAME> WINS!" stamped on the paper (the narration's cue would be here)
//   tic 20+  the FIGHTER BOXES (UI_MODEL_RESULT_FIGHTER): the winner's is a TALL box against the right edge, the whole height of the
//            screen: its fighter is run by its game's real fighter code (resactor.h) and the WINNER plays it with their own pad (walk, jump,
//            attacks, taunts, crouch: everything the fighter does, on a very long flat floor), the camera centred on it (rescam.h: a slow
//            orbit, a boost to the profile on input); the others' are a row along the bottom, under the paper, 2nd place at the right
//            (nearest the winner's box) and 3rd, 4th towards the left (RG_LOSERS_RIGHT_TO_LEFT), each applauding in its game's "lose".
//            (PartyState.rtaunt, the winner's last D-pad edge, is the pose-by-name box's taunt: a fighter the sandbox can't spawn.)
//   tic RESULTS_GENERIC_START_TICK   START is accepted
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "paperfx.h"
#include "results_pool.h"

static void text_center(UiDrawList *dl, f32 cx, f32 y, f32 h, u32 col, const char *t)
{
    uidl_text(dl, cx - uidl_text_w(t, h) * 0.5F, y, h, col, t);
}

// "PRESS START" in the UI's subheading face (UI_FACE_SUB: flag.params font_sub, Orbitron by default; the stroke font where the app has no text
// hook), centred on cx. Its width is an estimate (a capital about PS_FACE_W of its height wide, as css.c lays out its faces): no renderer is asked.
#define PS_TEXT "PRESS START"
#define PS_H 5.0F
#define PS_FACE_W 1.0F
static void press_start(UiDrawList *dl, f32 cx, f32 y, u32 col)
{
    uidl_text_face(dl, UI_FACE_SUB, cx - PS_FACE_W * PS_H * (f32)(sizeof PS_TEXT - 1) * 0.5F, y, PS_H, col, PS_TEXT);
}

static u32 dim_of(u32 c, u32 num, u32 den)
{
    u32 r = (c & 0xFF) * num / den, g = ((c >> 8) & 0xFF) * num / den, b = ((c >> 16) & 0xFF) * num / den;
    return ui_rgba((u8)r, (u8)g, (u8)b, 255);
}

// The left area (the paper over a row of the others' boxes) and the winner's tall box against the right edge (UI units, the screen is 320 x 180).
#define RG_LEFT_W 210.0F       // the left area's width: the paper's, and the others' row's right end
#define RG_WIN_X 216.0F        // the winner's box: the whole right section, tall
#define RG_WIN_Y 5.0F
#define RG_WIN_W 98.0F
#define RG_WIN_H 170.0F
#define RG_LOSE_Y 129.0F       // the row of the others, under the paper
#define RG_LOSE_H 42.0F
#define RG_LOSE_MAXW 46.0F     // a box's widest
#define RG_BOX_GAP 3.0F
#define RG_BOX_LABEL 6.5F      // the name strip along a box's foot
#define RG_BOX_IN_TICKS 14u    // a box slides in from the right over this many ticks
#define RG_BOX_START 20u       // the winner's box comes in at this tick, the others' a few ticks apart after it
#define RG_BOX_TURN 5          // the winner's turn about its fighter: tenths of a degree per tick (0.5 degree: a lap in 12 s)
// Which end of the row 2nd place stands at: 1 the right (nearest the winner's box), 0 the left (the user's sentence says both: flip here).
#define RG_LOSERS_RIGHT_TO_LEFT 1

static const char *fighter_of(const FsState *st, const SessionContent *c, s32 p)
{
    if (p < 0 || p >= SESSION_MAX_PLAYERS || !st->desc.slot[p].active) return "?";
    return session_slot_label(c, &st->desc.slot[p]);
}

// The kill-frame moment the screen shows: KF_SHOW_MOMENT; $SM_KF_MOMENT=before|impact|after overrides it (DEVELOPMENT ONLY, to try the moments out:
// read once; it only changes this machine's own draw list, nothing synced or hashed).
s32 results_generic_moment(void)
{
    static s32 moment = -1;
    if (moment < 0) {
        const char *e = getenv("SM_KF_MOMENT");
        moment = e && !strcmp(e, "impact") ? KF_MOMENT_IMPACT : e && !strcmp(e, "after") ? KF_MOMENT_AFTER : e && !strcmp(e, "before") ? KF_MOMENT_BEFORE : KF_SHOW_MOMENT;
    }
    return moment;
}

static f32 ease_out2(f32 u)
{
    u = u < 0.0F ? 0.0F : u > 1.0F ? 1.0F : u;
    return 1.0F - (1.0F - u) * (1.0F - u);
}

// One fighter's box: a panel in the player's colour, the live fighter in it (UI_MODEL_RESULT_FIGHTER), a name strip along its foot.
static void emit_box(const FsState *st, const SessionContent *c, u32 t, UiDrawList *dl, s32 p, f32 x, f32 y, f32 w, f32 h, bool winner, u32 appear)
{
    const MatchSlot *s = &st->desc.slot[p];
    const u32 pc = ui_player_color(p), white = ui_rgba(240, 240, 248, 255);
    const f32 in = ease_out2(t < appear ? 0.0F : (f32)(t - appear) / (f32)RG_BOX_IN_TICKS);
    if (in <= 0.0F) return;
    if (winner) x += (1.0F - in) * (UI_SPACE_W - x + 4.0F);   // (the winner's slides in from the right edge, the others' rise from the bottom)
    else y += (1.0F - in) * (UI_SPACE_H - y + 2.0F);
    uidl_rect(dl, x, y, w, h, ui_rgba(14, 15, 22, 225));
    uidl_rect(dl, x, y, w, h - RG_BOX_LABEL, dim_of(pc, winner ? 1 : 1, winner ? 5 : 8));
    u32 taunt_age = 0;
    const s32 taunt = winner ? party_results_taunt(&st->party, t, &taunt_age) : RTAUNT_NONE;   // (the winner's: the real fighter code reads the record itself)
    const u32 turn = winner ? (t * (u32)RG_BOX_TURN) % 3600u : 0u;
    uidl_model(dl, x + 1.0F, y + 1.0F, w - 2.0F, h - RG_BOX_LABEL - 1.0F, UI_MODEL_RESULT_FIGHTER,
               (u32)(s->kind & 0xFF) | (u32)(s->costume < 0 ? 0 : s->costume) << 8 | (u32)p << 16 | (s->flags & MSLOT_THEME ? (u32)UI_MODELF_THEME << 24 : 0u),
               (u32)s->game | (u32)(winner ? UI_RESF_WAIT : UI_RESF_LOSE) << 8 | (u32)taunt << 12 | (t & 0xFFFFu) << 16,
               (taunt_age < 0xFFFFu ? taunt_age : 0xFFFFu) | turn << 16);
    uidl_border_w(dl, x, y, w, h, pc, winner ? 1.4F : 1.0F);
    // the foot: P1 / the fighter's name (and 1ST on the winner's)
    char buf[48];
    snprintf(buf, sizeof buf, mslot_cpu(s) ? "P%d CPU" : "P%d", (int)p + 1);
    uidl_rect(dl, x, y + h - RG_BOX_LABEL, w, RG_BOX_LABEL, dim_of(pc, 2, 3));
    const f32 th = RG_BOX_LABEL * 0.62F, ty = y + h - RG_BOX_LABEL + (RG_BOX_LABEL - th) * 0.5F;
    uidl_text(dl, x + 2.0F, ty, th, white, buf);
    const char *name = session_slot_label(c, s);
    f32 nh = th, avail = w - 4.0F - uidl_text_w(buf, th) - 3.0F;
    if (uidl_text_w(name, nh) > avail) nh = avail > 1.0F ? avail / uidl_text_w(name, 1.0F) : 1.0F;
    uidl_text(dl, x + w - 2.0F - uidl_text_w(name, nh), y + h - RG_BOX_LABEL + (RG_BOX_LABEL - nh) * 0.5F, nh, white, name);
    if ((st->stats.gone >> p) & 1u) {   // (a player who left or was dropped from the room: under the place, fitted to the box)
        const char *dc = "DISCONNECTED";
        f32 dh = (w - 4.0F) / uidl_text_w(dc, 1.0F);
        dh = dh > 3.0F ? 3.0F : dh;
        uidl_rect(dl, x + 1.0F, y + 8.0F, w - 2.0F, dh + 1.6F, ui_rgba(40, 10, 10, 200));
        uidl_text(dl, x + (w - uidl_text_w(dc, dh)) * 0.5F, y + 8.8F, dh, ui_rgba(255, 120, 100, 255), dc);
    }
    if (winner) uidl_text(dl, x + 3.0F, y + 3.0F, 5.0F, ui_rgba(255, 230, 90, 255), "1ST");
    else {
        static const char *const kPlace[4] = { "1ST", "2ND", "3RD", "4TH" };
        const char *pl = st->stats.place[p] < 4 ? kPlace[st->stats.place[p]] : "-";
        uidl_text(dl, x + 2.5F, y + 2.5F, 3.6F, ui_rgba(200, 200, 215, 255), pl);
    }
}

// The fighter boxes: the winner's tall one at the right edge, the others' row along the bottom in place order.
static void emit_boxes(const FsState *st, const SessionContent *c, u32 t, UiDrawList *dl)
{
    const MatchStats *m = &st->stats;
    if (m->winner >= SESSION_MAX_PLAYERS) return;   // (no winner: nobody to show)
    s32 order[SESSION_MAX_PLAYERS], n = 0;           // the others by place (ties by port)
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++)
        if (st->desc.slot[p].active && p != (s32)m->winner) order[n++] = p;
    for (s32 i = 1; i < n; i++)
        for (s32 j = i; j > 0 && (m->place[order[j]] < m->place[order[j - 1]]); j--) {
            s32 tmp = order[j];
            order[j] = order[j - 1], order[j - 1] = tmp;
        }
    emit_box(st, c, t, dl, (s32)m->winner, RG_WIN_X, RG_WIN_Y, RG_WIN_W, RG_WIN_H, true, RG_BOX_START);
    if (n < 1) return;
    f32 w = (RG_LEFT_W - 8.0F - (f32)(n - 1) * RG_BOX_GAP) / (f32)n;
    if (w > RG_LOSE_MAXW) w = RG_LOSE_MAXW;
    for (s32 i = 0; i < n; i++) {
        // 2nd place (i = 0) at the right end of the row and the next ones to its left; the other way round when the flag is off
        const s32 slot = RG_LOSERS_RIGHT_TO_LEFT ? n - 1 - i : i;
        const f32 x = (RG_LOSERS_RIGHT_TO_LEFT ? RG_LEFT_W - 4.0F - (f32)n * w - (f32)(n - 1) * RG_BOX_GAP : 4.0F) + (f32)slot * (w + RG_BOX_GAP);
        emit_box(st, c, t, dl, order[i], x, RG_LOSE_Y, w, RG_LOSE_H, false, RG_BOX_START + 6u + 4u * (u32)i);
    }
}

// NIGHT (session_night, 2026-11-19: the night victory screen, being built): nothing of the day's screen. A black ground and a 4:3
// picture in the middle, there from the first tick (no entrance), a PLACEHOLDER for now; the narration is the app's (Fred's
// lines, app/audio.c night_voice); START as by day.
#define RN_PIC_H 132.0F   // the picture's height (UI units; the screen is 180)
static bool s_night_single, s_night_scenes;
void results_night_single(bool on) { s_night_single = on; }
void results_night_scenes(bool on) { s_night_scenes = on; }
static bool s_night_wide;
static u32 s_night_ground;
void results_night_wide(bool on, u32 ground) { s_night_wide = on, s_night_ground = ground; }
static bool s_night_dance;
void results_night_dance(bool on) { s_night_dance = on; }
static u32 s_night_cap;
void results_night_cap(u32 n) { s_night_cap = n; }
static const KillLog *(*s_night_log)(const FsState *st);
void results_night_log(const KillLog *(*fn)(const FsState *st)) { s_night_log = fn; }
const KillLog *results_night_kills(const FsState *st)
{
    const KillLog *l = s_night_log ? s_night_log(st) : NULL;
    return l ? l : &st->kills;
}
static u32 (*s_night_warp)(u32 t);
void results_night_warp(u32 (*fn)(u32 t)) { s_night_warp = fn; }
u32 results_night_t(u32 t)
{
    if (s_night_single) return 0u;
    if (s_night_warp) t = s_night_warp(t);   // (the cuts moved onto the jingle's beats: nightbeat.h)
    return s_night_cap ? t % (s_night_cap * VICTORY_FRAME_HOLD_TICKS) : t;
}
static void results_night_pic(const FsState *st, u32 t, UiDrawList *dl);
// The night screen: its picture, then PRESS START at half the day's opacity from the tick START is accepted, fading in, under the 4:3 picture
// (bottom centre, as the day scene's), drawn after the picture so a full-window variation keeps it on top.
static void results_night_emit(const FsState *st, const SessionContent *c, u32 t, UiDrawList *dl)
{
    (void)c;
    results_night_pic(st, t, dl);
    if (t >= RESULTS_GENERIC_START_TICK) {
        const u32 k = t - RESULTS_GENERIC_START_TICK;
        const f32 a = k < 20u ? (f32)k / 20.0F : 1.0F;
        press_start(dl, UI_SPACE_W * 0.5F, UI_SPACE_H - 12.0F, ui_rgba(240, 240, 248, (u8)(0.5F * 200.0F * a)));
    }
}
static void results_night_pic(const FsState *st, u32 t, UiDrawList *dl)
{
    uidl_rect(dl, -200.0F, -200.0F, UI_SPACE_W + 400.0F, UI_SPACE_H + 400.0F, ui_rgba(0, 0, 0, 255));   // (past the edges: any window's shape)
    const MatchStats *m = &st->stats;
    const f32 h = RN_PIC_H, w = h * 4.0F / 3.0F, x = (UI_SPACE_W - w) * 0.5F, y = (UI_SPACE_H - h) * 0.5F;   // (every night screen is 4:3)
    if (s_night_wide) {   // the whole window is the variation's (the hex TV: app/nighttv.h): the ground (the match end's dark, fading to black) and the one command
        if (s_night_ground & 0xFFFFFFu) uidl_rect(dl, -200.0F, -200.0F, UI_SPACE_W + 400.0F, UI_SPACE_H + 400.0F, s_night_ground);
        uidl_model(dl, -200.0F, -200.0F, UI_SPACE_W + 400.0F, UI_SPACE_H + 400.0F, UI_MODEL_NIGHT_PICTURE, 0u, st->match_count, 0u);
        return;
    }
    if (s_night_scenes) {   // the full-frame variations (app/nightex.h, nightscene.h): the 4:3 frame is theirs; until one is drawn, a word on black
        uidl_border_w(dl, x, y, w, h, ui_rgba(90, 94, 110, 255), 1.0F);
        text_center(dl, UI_SPACE_W * 0.5F, UI_SPACE_H * 0.5F - 4.0F, 8.0F, ui_rgba(90, 94, 110, 255), "SCENES");
        uidl_model(dl, x, y, w, h, UI_MODEL_NIGHT_PICTURE, 0u, st->match_count, 0u);
        return;
    }
    uidl_rect(dl, x, y, w, h, ui_rgba(38, 40, 48, 255));
    uidl_border_w(dl, x, y, w, h, ui_rgba(90, 94, 110, 255), 1.0F);
    text_center(dl, UI_SPACE_W * 0.5F, UI_SPACE_H * 0.5F - 4.0F, 8.0F, ui_rgba(150, 154, 170, 255), "PLACEHOLDER");
    // the treated picture over it (app/nightpic.h builds it per shot; without one the placeholder shows): the shot the day screen would show
    const KfShot shot = kf_shot_at(results_night_kills(st), m->winner < SESSION_MAX_PLAYERS ? (s32)m->winner : -1, results_night_t(t), results_generic_moment());
    if (shot.src == KF_SRC_KILL || shot.src == KF_SRC_LAND || shot.src == KF_SRC_DECIDED)
        uidl_model(dl, x, y, w, h, UI_MODEL_NIGHT_PICTURE, shot.tick, st->match_count,
                   (u32)(shot.moment & 3u) | (u32)shot.src << 4 | (u32)shot.attacker << 8 | (u32)shot.victim << 16);
}

void results_generic_emit(const FsState *st, const SessionContent *c, u32 t, UiDrawList *dl)
{
    if (session_night(st) && st->cine_end && st->stats.winner < SESSION_MAX_PLAYERS) {
        // The MLG theme's winner scene (app/mlg_victor.h): the match ended with the final-blow cinematic, so the whole screen is one command (the app draws
        // the winner on the set stage playing their select pose, the name, the numbers). A pure function of the synced state; START as by night.
        uidl_model(dl, -200.0F, -200.0F, UI_SPACE_W + 400.0F, UI_SPACE_H + 400.0F, UI_MODEL_NIGHT_PICTURE, t, RESULTS_MLG_VICTOR_MAGIC, 0u);
        return;
    }
    if (session_night(st) && s_night_dance && st->stats.winner < SESSION_MAX_PLAYERS) {
        // The theme's own screen (app/weeb_victor.h): black round a screen-tall 4:3 frame the app draws whole, PRESS START over it as by night.
        uidl_rect(dl, -200.0F, -200.0F, UI_SPACE_W + 400.0F, UI_SPACE_H + 400.0F, ui_rgba(0, 0, 0, 255));
        const f32 h = UI_SPACE_H, w = h * 4.0F / 3.0F;
        uidl_model(dl, (UI_SPACE_W - w) * 0.5F, 0.0F, w, h, UI_MODEL_NIGHT_PICTURE, t, RESULTS_WEEB_DANCE_MAGIC, 0u);
        if (t >= RESULTS_GENERIC_START_TICK) {
            const u32 k = t - RESULTS_GENERIC_START_TICK;
            const f32 a = k < 20u ? (f32)k / 20.0F : 1.0F;
            press_start(dl, UI_SPACE_W * 0.5F, UI_SPACE_H - 12.0F, ui_rgba(240, 240, 248, (u8)(0.8F * 255.0F * a)));
        }
        return;
    }
    if (session_night(st)) {
        results_night_emit(st, c, t, dl);
        return;
    }
    if (st->dh.on) {   // the day scene (dayhit.h): the World is the screen (the app draws it as a match); this list is its one line
        const u32 free_at = st->dh.ok ? st->dh.free_at : 0u, from = free_at > RESULTS_GENERIC_START_TICK ? free_at : RESULTS_GENERIC_START_TICK;
        if (t >= from) {
            const f32 a = t < from + 20u ? (f32)(t - from) / 20.0F : 1.0F;
            press_start(dl, UI_SPACE_W * 0.5F, UI_SPACE_H - 12.0F, ui_rgba(240, 240, 248, (u8)(200.0F * a)));
        }
        return;
    }
    const u32 start_tick = RESULTS_GENERIC_START_TICK;
    const MatchStats *m = &st->stats;
    const MatchDesc *d = &st->desc;
    const u32 white = ui_rgba(240, 240, 248, 255), dim = ui_rgba(150, 150, 170, 255);
    u32 wc = m->winner < SESSION_MAX_PLAYERS ? ui_player_color(m->winner) : ui_rgba(90, 90, 110, 255);
    // (no background of its own: the app draws the theme's, cssview_backdrop, under this list; paper_bg_emit was the radial one)
    uidl_text(dl, 6.0F, 3.0F, 4.0F, dim, "RESULTS");

    // The paper: its entrance and rest tilt come from the session's seed, the match and the winner (the same on every peer).
    const u32 seed = paper_seed(st->seed, st->match_count, m->winner);
    const s32 anim = paper_anim_of(seed);
    const PaperPose pose = paper_pose(anim, seed, t);
    char who[64] = "", ko[16] = "", wins[48] = "";
    const KfShot shot = kf_shot_at(&st->kills, m->winner < SESSION_MAX_PLAYERS ? (s32)m->winner : -1, t, results_generic_moment());
    if (shot.src != KF_SRC_NONE) {
        bool theme = shot.attacker < SESSION_MAX_PLAYERS && (d->slot[shot.attacker].flags & MSLOT_THEME);
        // the picture's source: over the picture's rest rectangle; the renderer draws nothing for it (UI_MODELF_STILL)
        f32 px, py, pw, ph;
        paper_still_rect(&px, &py, &pw, &ph);
        uidl_model(dl, px, py, pw, ph, UI_MODEL_KILL_FRAME, shot.tick,
                   (u32)shot.attacker | (u32)shot.victim << 8 | (u32)shot.src << 16 | (u32)shot.index << 24,
                   (shot.t < 0xFFFFu ? shot.t : 0xFFFFu) | (u32)shot.count << 16 | (u32)(shot.moment & 3u) << 20 |
                       (theme ? (u32)UI_MODELF_THEME << 24 : 0u) | (u32)UI_MODELF_STILL << 24);
        if (shot.src == KF_SRC_KILL) snprintf(ko, sizeof ko, "%s %u/%u", shot.hit ? "HIT" : "KO", (unsigned)shot.index + 1, (unsigned)shot.count);
        if ((shot.src == KF_SRC_KILL || shot.src == KF_SRC_LAND) && shot.victim < SESSION_MAX_PLAYERS)
            snprintf(who, sizeof who, "P%d %s  >  P%d %s", (int)shot.attacker + 1, fighter_of(st, c, shot.attacker), (int)shot.victim + 1,
                     fighter_of(st, c, shot.victim));
    }
    const u32 stamp_at = paper_land_tick(anim) + 2u;
    if (m->winner < SESSION_MAX_PLAYERS) snprintf(wins, sizeof wins, "%s WINS!", session_slot_label(c, &d->slot[m->winner]));
    // the picture: the match's screenshot of the shot's hit (its IMPACT: app/matchshot.h) or of the decision
    const bool pic = shot.src == KF_SRC_KILL || shot.src == KF_SRC_LAND || shot.src == KF_SRC_DECIDED;
    const u32 pic_tick = shot.src == KF_SRC_DECIDED ? shot.tick : kf_moment_tick(kf_before_of(shot.tick, shot.moment), KF_MOMENT_IMPACT);
    const PaperDesc pd = { wc, t >= stamp_at && wins[0] ? wins : NULL, (s32)t - (s32)stamp_at, ko[0] ? ko : NULL, who[0] ? who : NULL, pic, pic ? pic_tick : 0u };
    paper_emit(dl, &pose, &pd);

    emit_boxes(st, c, t, dl);
    if (t >= start_tick && (t / 20u) % 2u == 0u) press_start(dl, RG_LEFT_W * 0.5F, 173.5F, white);
}
