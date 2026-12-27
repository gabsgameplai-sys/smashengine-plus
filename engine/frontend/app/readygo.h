// readygo.h — the match start's countdown sign: each game's own "3, 2, 1, GO!" / "Ready... GO!" drawn from the user's
// files over the first frames of a match (FRONTEND §3.10 "The match start").
//
// The sign is the stage's game's, whoever the fighters are: the same rule as the countdown's timing and narrator
// (sm_start.h sm_countdown). It is presentation only, a pure function of the World's tick (World.go_tick set: a match
// with a countdown), so a rollback or a replay shows the same frames; nothing here touches the sim.
//   - SSB64: the traffic light and the "GO!" letters (interface sprites, 2D: readygo_hud);
//   - Melee: the "Ready" and "GO!" models of IfAll (3D, the HUD's camera: readygo_present);
//   - Brawl: the countdown model of info2/info_en.pac (3D, the info scene's camera: readygo_present);
//   - Ultimate: the info_center layout's count_03 / go animations (2D layout in the mesh pass: readygo_ult.c, lytplay.h).
//   - Smash 4: ui/info's count3to1 / go / gameset / timeup / sudden Lumen movies (readygo_sm4sh.c: lumen.h, drawn
//     through tri2d.h).
// Any game whose files aren't there keeps the HUD's own countdown in the UI's type (hud.c draw_countdown).
#pragma once
#include "fsession.h"
#include "uidl.h"

struct HudView;
typedef struct Models Models;

// The 3D signs (Melee, Brawl), drawn into the viewport (GL coordinates, bottom-left origin) over the match's picture and
// under the HUD. Render thread, the mesh pass up (either graphics backend). Loads the game's sign on first use (and keeps it).
void readygo_present(const FSession *s, s32 x, s32 y, s32 w, s32 h);
// The 2D signs (SSB64) into the HUD's list. True when the stage game's own sign is up at this tick (2D here, or 3D by
// readygo_present this frame or the last): the HUD then draws no countdown of its own.
bool readygo_hud(const FSession *s, const struct HudView *v, Models *m, UiDrawList *dl);
// Frees the loaded signs (render thread, the GL context current).
void readygo_shutdown(void);

// --- the match's end ---------------------------------------------------------------------------------------------
// The match end's sign: each game's own "GAME!" (SSB64's "GAME SET", Brawl's and the later games' "GAME SET" / "GAME!")
// over the GAME! window (ui/vtrans.h: FsState.timer of a decided match, 1 on the deciding tick), the stage game's, as the
// countdown's. A pure function of that timer (synced, so a rollback, a replay and every peer show the same frames).
// Where the stage game's sign isn't drawn (no backend for it, its files missing), the UI's "GAME!" text instead, as
// before (until VT_TEXT_UNTIL). The kinds a match can end with; only RG_END_GAME is reached today (no timed matches):
enum { RG_END_GAME, RG_END_TIME, RG_END_SUDDEN_DEATH, RG_END_KINDS };
// The sign's kind for a decided match (RG_END_*), -1 while it is playing or out of the match.
s32 readygo_end_kind(const FSession *s);
// The 3D signs, as readygo_present (same viewport, same pass; draws nothing outside the GAME! window).
void readygo_end_present(const FSession *s, s32 x, s32 y, s32 w, s32 h);
// The 2D signs into the HUD's list, or the UI's "GAME!" text when no sign of the game's is up (readygo_end_present drew
// none this frame). Called whatever the HUD's setting is (the text was the session's own list's, always shown).
void readygo_end_hud(const FSession *s, const struct HudView *v, Models *m, UiDrawList *dl);
