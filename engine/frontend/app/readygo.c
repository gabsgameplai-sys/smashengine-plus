// readygo.c — see readygo.h. The dispatcher (the stage game's sign, loaded once) and SSB64's sign, drawn in 2D from its
// interface sprites (UI_IMG_COUNTDOWN, ssb64_countdown_piece_load) the way ifCommonCountdownThread moves them.
#include "readygo.h"

#include <SDL3/SDL_log.h>

#include "hud.h"
#include "models.h"
#include "readygo_game.h"
#include "sm_start.h"
#include "ssb64_model.h"
#include "ui/vtrans.h"

// --- the 3D signs --------------------------------------------------------------------------------------------------

static const RgDesc *const kSigns[] = { &kReadyGoMelee, &kReadyGoBrawl, &kReadyGoUlt, &kReadyGoSm4sh };
#define NSIGNS (s32)(sizeof kSigns / sizeof kSigns[0])
static RgSign *s_sign[NSIGNS];
static bool s_failed[NSIGNS];
static s32 s_up = -1;       // the sign readygo_present drew last (its index), -1 none
static s32 s_end_up = -1;   // the sign readygo_end_present drew last

static s32 sign_of(GameId g)
{
    for (s32 i = 0; i < NSIGNS; i++)
        if (kSigns[i]->game == (s32)g) return i;
    return -1;
}

// The backend's sign, loaded on first use (and kept); NULL when its files aren't there (then never tried again).
static RgSign *sign_get(s32 i)
{
    if (s_failed[i]) return NULL;
    if (!s_sign[i]) {
        char err[256] = "";
        s_sign[i] = kSigns[i]->create(err, sizeof err);
        if (!s_sign[i]) {
            s_failed[i] = true;   // (the HUD's own countdown and the UI's GAME! from now on)
            SDL_Log("match signs: game %d: %s; the UI's own instead", (int)kSigns[i]->game, err);
        }
    }
    return s_sign[i];
}

void readygo_present(const FSession *s, s32 x, s32 y, s32 w, s32 h)
{
    s_up = -1;
    if (!s || s->st.phase != SESSION_MATCH || !s->sim.assets) return;
    const World *wd = &s->sim.world;
    if (!wd->go_tick || s->st.timer) return;
    const SmCountdown *cd = sm_match_countdown(wd);
    const s64 ct = sm_countdown_time(wd);   // (the sign's own clock: a mixed match may start it late, sim_countdown_enable)
    if (ct < 0 || ct >= (s64)cd->go + cd->go_show + 120) return;   // (not begun; well past every game's sign)
    s32 i = sign_of(s->sim.assets->stage_game);
    RgSign *g = i >= 0 && kSigns[i]->draw ? sign_get(i) : NULL;
    if (!g) return;
    kSigns[i]->draw(g, (u32)ct, x, y, w, h);
    s_up = i;
}

void readygo_shutdown(void)
{
    for (s32 i = 0; i < NSIGNS; i++) {
        if (s_sign[i]) kSigns[i]->destroy(s_sign[i]);
        s_sign[i] = NULL;
        s_failed[i] = false;
    }
    s_up = s_end_up = -1;
}

// --- SSB64 ---------------------------------------------------------------------------------------------------------
//
// ref: ssb64 src/if/ifcommon.c. ifCommonEntryAllThread sleeps 90 frames, then ifCommonCountdownMakeInterface makes the
// traffic light above the screen (the rod at (103, -57), the frame at (111, -23), the five dim lamps and the lit red one
// (dIFCommonTrafficSpriteData 0..5 and 10), the rod shadow at (182, -11)) and ifCommonCountdownThread:
//   - slides every sprite down 0.8833 px a frame for 60 frames (53 px);
//   - at its timer 120, 180, 240 (the narrator's "Three", "Two", "One") and 300 (GO) takes away the lit lamp (its
//     contour and its light) and makes the next one, entries 6..9 (the three yellow lamps, the blue one) with their
//     lights 11..14, the contour popping from 3x to 1x by 0.2 a frame about its centre; at GO the rod shadow lights up
//     (dIFCommonTrafficGoBacklight / GoShadow [1]) and is drawn last;
//   - at timer 360 slides everything back up for 60 frames, then is gone.
// At GO ifCommonAnnounceGoMakeInterface puts the orange "GO!" letters (dIFCommonAnnounceGoSpriteData) up for 60 frames.
// The sprites stand in the N64's 320x240 screen; here that screen is fitted to the view's height, centred.

typedef struct Traffic { s16 x, y; u8 color; } Traffic;
static const Traffic kTraffic[15] = {   // dIFCommonTrafficSpriteData: position, colour id
    { 123, -13, 0 }, { 140, -11, 1 }, { 153, -11, 1 }, { 166, -11, 1 }, { 180, -15, 2 }, { 107, -33, 3 },
    { 119, 21, 4 },  { 132, 21, 4 },  { 145, 21, 4 },  { 162, 20, 5 },  { 115, -26, 6 }, { 131, 32, 7 },
    { 144, 32, 7 },  { 157, 32, 7 },  { 167, 23, 8 },
};
// The light's timing follows the countdown table (sm_start.c). The game's own makes it at 90 and lights "Three" at its timer 120
// (tick 210); the shortened table (divergence ssb64.start.short-countdown) has "Three" at 60, so the light comes at 0 and lights
// it at its timer 60, the 60-frame slide whole: the light comes at the first call - status0, status0 = min(120, the first call).
enum { SSB64_SLIDE = 60, SSB64_STATUS0 = 120, SSB64_GO_LETTERS = 60 };
#define SSB64_SLIDE_PX 0.8833333F

typedef struct N64Screen { f32 x0, y0, s; } N64Screen;

static bool ssb64_size(Models *m, s32 piece, f32 *w, f32 *h)
{
    u32 iw = 0, ih = 0;
    if (!models_image_size(m, UI_IMG_COUNTDOWN(0, piece), &iw, &ih) || !iw || !ih) return false;
    *w = (f32)iw, *h = (f32)ih;
    return true;
}

static void ssb64_put(UiDrawList *dl, Models *m, const N64Screen *sc, s32 piece, f32 x, f32 y, f32 scale)
{
    f32 w, h;
    if (!ssb64_size(m, piece, &w, &h)) return;
    // scaled about its centre (the thread moves the sprite by (scale - 1) / 2 of its size)
    f32 k = (scale - 1.0F) * 0.5F;
    x -= k * w, y -= k * h;
    uidl_image(dl, sc->x0 + x * sc->s, sc->y0 + y * sc->s, w * scale * sc->s, h * scale * sc->s, UI_IMG_COUNTDOWN(0, piece), 0xFFFFFFFFu, 0);
}

static bool ssb64_hud(const World *w, const struct HudView *v, Models *m, UiDrawList *dl)
{
    // every piece known first (one missing: the HUD's own countdown, not half a light)
    for (s32 p = 0; p < SSB64_CD_START_COUNT; p++) {
        f32 pw, ph;
        if (!ssb64_size(m, p, &pw, &ph)) return false;
    }
    const s64 ct = sm_countdown_time(w);
    if (ct < 0) return true;
    const u32 t = (u32)ct;
    const SmCountdown *cd = sm_match_countdown(w);
    const u32 status0 = cd->call_tick[0] < SSB64_STATUS0 ? cd->call_tick[0] : SSB64_STATUS0;   // (the "Three" call's timer)
    const u32 light_at = cd->call_tick[0] - status0, out_at = status0 + 4u * 60u;   // (the game's 90 and 360)
    const f32 vh = v->ui_y1 - v->ui_y0;
    const N64Screen sc = { (v->ui_x0 + v->ui_x1) * 0.5F - 160.0F * vh / 240.0F, v->ui_y0, vh / 240.0F };
    if (t >= light_at && t < light_at + out_at + SSB64_SLIDE) {
        const u32 timer = t - light_at;
        // the slide: pieces made before it moved with it; those made after it stood in the screen's own place
        f32 dy = timer < SSB64_SLIDE ? SSB64_SLIDE_PX * (f32)(timer + 1u) : SSB64_SLIDE_PX * (f32)SSB64_SLIDE;
        if (timer >= out_at) dy -= SSB64_SLIDE_PX * (f32)(timer - out_at + 1u);
        const f32 dy_late = dy - SSB64_SLIDE_PX * (f32)SSB64_SLIDE;
        // the lit lamp: entry 5 (and light 10) until the first call, then 6..9 (and 11..14) a second apart
        s32 lamp = 5, light = 10;
        u32 since = 0;
        f32 ldy = dy, scale = 1.0F;
        if (timer >= status0) {
            u32 k = (timer - status0) / 60u;
            if (k > 3) k = 3;
            lamp = 6 + (s32)k, light = lamp + 5, ldy = dy_late;
            since = timer - status0 - k * 60u;
            scale = 3.0F - 0.2F * (f32)(since + 1u);
            if (scale < 1.0F) scale = 1.0F;
        }
        const bool go = lamp == 9;
        ssb64_put(dl, m, &sc, SSB64_CD_ROD, 103.0F, -57.0F + dy, 1.0F);
        ssb64_put(dl, m, &sc, SSB64_CD_FRAME, 111.0F, -23.0F + dy, 1.0F);
        for (s32 i = 0; i < 5; i++) ssb64_put(dl, m, &sc, SSB64_CD_LAMP + kTraffic[i].color, kTraffic[i].x, kTraffic[i].y + dy, 1.0F);
        if (!go) ssb64_put(dl, m, &sc, SSB64_CD_SHADOW, 182.0F, -11.0F + dy, 1.0F);
        ssb64_put(dl, m, &sc, SSB64_CD_LAMP + kTraffic[lamp].color, kTraffic[lamp].x, kTraffic[lamp].y + ldy, scale);
        ssb64_put(dl, m, &sc, SSB64_CD_LAMP + kTraffic[light].color, kTraffic[light].x, kTraffic[light].y + ldy, 1.0F);
        if (go) ssb64_put(dl, m, &sc, SSB64_CD_SHADOW_GO, 182.0F, -11.0F + dy, 1.0F);
    }
    const u32 go_t = cd->go;
    if (t >= go_t && t < go_t + SSB64_GO_LETTERS) {
        ssb64_put(dl, m, &sc, SSB64_CD_G, 82.0F, 93.0F, 1.0F);
        ssb64_put(dl, m, &sc, SSB64_CD_O, 144.0F, 93.0F, 1.0F);
        ssb64_put(dl, m, &sc, SSB64_CD_EXCLAIM, 214.0F, 93.0F, 1.0F);
    }
    return true;
}

bool readygo_hud(const FSession *s, const struct HudView *v, Models *m, UiDrawList *dl)
{
    if (!s || !s->sim.assets) return false;
    const World *w = &s->sim.world;
    if (!w->go_tick) return false;
    GameId g = s->sim.assets->stage_game;
    if (g == SM_GAME_SSB64) return m && ssb64_hud(w, v, m, dl);
    s32 i = sign_of(g);
    return i >= 0 && s_up == i;
}

// --- the match's end -----------------------------------------------------------------------------------------------

s32 readygo_end_kind(const FSession *s)
{
    if (!s || s->st.phase != SESSION_MATCH || !fsession_end_sign_timer(&s->st)) return -1;   // (from the decision, or under the final blow's close-up)
    return RG_END_GAME;   // (every match is decided by stocks today: no time up, no sudden death)
}

void readygo_end_present(const FSession *s, s32 x, s32 y, s32 w, s32 h)
{
    s_end_up = -1;
    const s32 kind = readygo_end_kind(s);
    if (kind < 0 || !s->sim.assets) return;
    const s32 i = sign_of(s->sim.assets->stage_game);
    RgSign *g = i >= 0 && kSigns[i]->draw_end ? sign_get(i) : NULL;
    if (g && kSigns[i]->draw_end(g, kind, fsession_end_sign_timer(&s->st), x, y, w, h)) s_end_up = i;
}

// The UI's own "GAME!" (the session's text before the games' signs): over the first VT_TEXT_UNTIL ticks of the window.
static void end_text(const FSession *s, UiDrawList *dl)
{
    if (fsession_end_sign_timer(&s->st) >= VT_TEXT_UNTIL) return;
    const char *t = "GAME!";
    const f32 h = 16.0F;
    uidl_text(dl, (UI_SPACE_W - uidl_text_w(t, h)) * 0.5F, 70.0F, h, ui_rgba(240, 220, 90, 255), t);
}

// SSB64's "GAME SET" (and "TIME UP"). ref: ssb64 src/if/ifcommon.c. At the game's end ifCommonAnnounceEndMessage calls
// ifCommonBattleSetInterface (every gobj but the interface paused: the match freezes; the "Game set" voice queued, played
// at once; restore_wait 90) and ifCommonAnnounceGameSetMakeInterface puts the blue letters up where
// dIFCommonAnnounceGameSetSpriteData places them, still, with no thread of their own; ifCommonBattleSetUpdateInterface
// counts the 90 frames down, then syTaskmanSetLoadScene: the results scene follows a few frames later. Here they stand
// from the deciding tick until the results open (the GAME! window, ui/vtrans.h: 133 ticks, the game's ~93), the N64's
// 320x240 screen fitted to the view's height as the countdown's.
typedef struct Letter { s16 x, y; u8 piece; } Letter;
static const Letter kGameSet[] = {
    { 22, 95, SSB64_CD_BLUE_G },  { 62, 95, SSB64_CD_BLUE_A },  { 104, 95, SSB64_CD_BLUE_M }, { 154, 95, SSB64_CD_BLUE_E },
    { 191, 95, SSB64_CD_BLUE_S }, { 230, 95, SSB64_CD_BLUE_E }, { 262, 95, SSB64_CD_BLUE_T },
};
static const Letter kTimeUp[] = {   // dIFCommonAnnounceTimeUpSpriteData (ifCommonAnnounceTimeUpInitInterface: the same 90 frames)
    { 45, 95, SSB64_CD_BLUE_T },  { 82, 95, SSB64_CD_BLUE_I },  { 100, 95, SSB64_CD_BLUE_M },
    { 151, 95, SSB64_CD_BLUE_E }, { 195, 95, SSB64_CD_BLUE_U }, { 238, 95, SSB64_CD_BLUE_P },
};

static bool ssb64_end_hud(s32 kind, const struct HudView *v, Models *m, UiDrawList *dl)
{
    const Letter *l = kind == RG_END_GAME ? kGameSet : kind == RG_END_TIME ? kTimeUp : NULL;
    const s32 n = kind == RG_END_GAME ? (s32)(sizeof kGameSet / sizeof *kGameSet) : (s32)(sizeof kTimeUp / sizeof *kTimeUp);
    if (!l) return false;   // (sudden death's sign is another file's letters: not drawn)
    for (s32 i = 0; i < n; i++) {
        f32 pw, ph;
        if (!ssb64_size(m, l[i].piece, &pw, &ph)) return false;   // (all or the text)
    }
    const f32 vh = v->ui_y1 - v->ui_y0;
    const N64Screen sc = { (v->ui_x0 + v->ui_x1) * 0.5F - 160.0F * vh / 240.0F, v->ui_y0, vh / 240.0F };
    for (s32 i = 0; i < n; i++) ssb64_put(dl, m, &sc, l[i].piece, l[i].x, l[i].y, 1.0F);
    return true;
}

void readygo_end_hud(const FSession *s, const struct HudView *v, Models *m, UiDrawList *dl)
{
    const s32 kind = readygo_end_kind(s);
    if (kind < 0) return;
    const GameId g = s->sim.assets ? s->sim.assets->stage_game : SM_GAME_NONE;
    if (g == SM_GAME_SSB64 && m && ssb64_end_hud(kind, v, m, dl)) return;
    if (s_end_up >= 0 && kSigns[s_end_up]->game == (s32)g) return;   // the game's own 3D sign
    end_text(s, dl);
}
