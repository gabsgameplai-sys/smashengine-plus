// hudgame.h — the players' damage panels in each game's own HUD style (the portrait or stock icon, the percent that shakes and
// reddens as it climbs, the stocks), replacing the placeholder panel of hud.c player by player.
//
// Whose HUD: each player's panel is its fighter's own game's (HudPlayer.game: a mod-pack fighter its base game's), whatever
// the stage's game is: a Melee Fox on an Ultimate stage gets Melee's panel, the SSB64 Mario beside him SSB64's. The shared
// parts (the countdown sign readygo.h, the timer, GO/GAME, the pause screen) stay the stage's game's. A game with no
// backend, or whose files aren't there, keeps hud.c's placeholder panel for its players.
//
// A mixed row: when the players' games differ, the panels sit in the four-player layout every backend has, centred as a group
// (two players on slots 1 and 2, three on 0.5, 1.5 and 2.5): HudPlayer.mpos is the panel's place in slot units (a fraction
// where the row is odd), and a backend lerps between its neighbouring slots' places. The games' four-player rows have
// different pitches (a 4:3 game's panels are narrower on a wide screen), so each backend also spreads or tightens its row to
// the common pitch HG_MIX_PITCH (a fraction of the viewport's width) with hg_row_shift: the panels keep their own sizes, along
// the bottom as in their games, and none overlaps its neighbour at two, three or four players.
//
// Presentation only: the panels read the World (each player's percent, stocks, out flag, fighter and costume) and never
// write it. A reaction to damage (a shake, a flash) is computed render-side from the percent's change since the last
// frame drawn, so a rollback can re-run it; it never feeds the sim.
//
// A backend (hudgame_<game>.c) fills an HgDesc and is listed in kHudGames (hudgame.c): one entry per game, so the
// games' backends merge without touching each other.
#pragma once
#include "fsession.h"
#include "uidl.h"

struct HudView;
typedef struct Models Models;

#define HG_MAX_PLAYERS SESSION_MAX_PLAYERS

// One player's panel as the HUD lays it out: the panels sit along the bottom in port order, `slot` of `n`.
typedef struct HudPlayer {
    s32 slot, n;            // this panel's place along the bottom and how many there are
    s32 port;               // 0..SESSION_MAX_PLAYERS-1 (the colour and the "P1" / "CP1" tag)
    bool cpu;               // a CPU player ("CP")
    bool out;               // out of the match (no stocks left)
    s32 game;               // the active body's GameId (SM_GAME_*): the fighter's own game (a cross-game match mixes them)
    s32 slot_game;          // the slot's game index (session's, for stock_art / portraits: MatchSlot.game)
    s32 kind, costume;      // the slot's fighter kind and costume (MatchSlot)
    f32 percent;            // the body's damage
    s32 stocks;             // stocks left (0 when out)
    u32 color;              // the port's colour (ui_player_color)
    const Entity *e;        // the active body
    const char *name;       // the fighter's display name
    f32 mpos;               // the panel's place in a mixed row, in four-player slot units (0..3, may be fractional); -1: the game's own layout (slot, n)
    s32 stage_kind;         // the match's stage, its game's own id (SessionStage.gkind; -1 unknown): SSB64's emblem colours
} HudPlayer;

typedef struct HgState HgState;   // a backend's own state (opaque): its loaded art

typedef struct HgDesc {
    s32 game;   // GameId (SM_GAME_*) whose stages use this HUD
    // Load the HUD's art from the game's opened data; NULL with a message in err if it isn't there (then never tried again).
    HgState *(*create)(char *err, size_t errlen);
    void (*destroy)(HgState *g);
    // The 3D parts, if the game's HUD is models (Melee's damage digits and portraits, Brawl's info models): drawn into the
    // viewport (GL pixels, bottom-left origin) over the match and under the 2D HUD, render thread, the mesh pass up. NULL:
    // a 2D HUD. `t` is the World's tick (animations as a function of it; a damage reaction from the change since last frame).
    void (*present)(HgState *g, const World *w, const HudPlayer *p, s32 np, u32 t, s32 x, s32 y, s32 vw, s32 vh);
    // The 2D parts into the HUD's list (the UI space, hud.h HudView's visible rectangle). True when this game's panel is drawn
    // for these players (2D here, or 3D by `present`): the placeholder panel is then not drawn. False: the placeholder.
    bool (*hud)(HgState *g, const World *w, const HudPlayer *p, s32 np, u32 t, const struct HudView *v, Models *m, UiDrawList *dl);
    // The player's tag over a fighter's head (hudgame_tag); NULL: the game has none here (hud.c's text tag).
    bool (*tag)(HgState *g, const FSession *s, const struct HudView *v, const Entity *e, s32 port, bool cpu, f32 x, f32 y, UiDrawList *dl);
} HgDesc;

// The players' panels as the HUD lays them out (hud.c: active players, port order); returns how many.
s32 hud_players(const FSession *s, HudPlayer *out, s32 max);

// The 3D panels of the players' own games' HUDs (main.c, after the countdown sign, before the 2D HUD).
void hudgame_present(const FSession *s, s32 x, s32 y, s32 w, s32 h);
// The backends of the match's fighters' games built now (LOADING: main.c match_ready), not at the match's first drawn frame: Ultimate's
// reads its layouts and textures from the game's files, 5.3 s on the Windows PC's first match, a frame that stalled every peer of a
// room right after the barrier (research/perf/rollback_pacing.md NET-SOAK). Presentation only.
void hudgame_prepare(const FSession *s);
// hudgame_present faded to `opacity` (0..1: 0 draws nothing), as the HUD comes back after the pause camera (main.c). The
// games' present() read it from hudgame_opacity() (1 outside this call) into their draws' alpha.
void hudgame_present_faded(const FSession *s, s32 x, s32 y, s32 w, s32 h, f32 opacity);
f32 hudgame_opacity(void);
// The panels' fade under the fighters (FRONTEND "The HUD fades under the fighters", the HUD of the mixed matches; the player, 2026-12-20: "when a fighter
// goes underneath a player damage hud visually, have the hud fade so you can see the characters until they're not overlapping
// it"): while any fighter's on-screen box (its hurtboxes' and collision diamond's bounds through the match camera, as the
// name tags are projected) overlaps a panel's box, that panel eases to HG_FADE_MIN of its opacity over HG_FADE_TICKS of World
// time, and back once nothing overlaps. Presentation only (render-side state, never the sim's); it multiplies with the pause
// camera's fade (main.c pcam_hud_fade).
//
// A panel's box is what its backend noted while drawing it last frame (hudgame_note_*: a union per key, in the UI space);
// keys 0..HG_MAX_PLAYERS-1 are the players' damage panels (by port), HG_FADE_SSE + port the Subspace Emissary's enemy panels.
// A backend calls hudgame_player(port) before drawing a player's 3D parts (hudgame_opacity() and lytplay's opacity then carry
// that panel's fade) and hudgame_player(-1) after; its 2D parts go through hudgame_note_dl, which notes and fades them.
#define HG_FADE_MIN 0.3F      // a covered panel's opacity
#define HG_FADE_TICKS 9.0F    // the ease each way (0.15 s at 60 ticks a second)
#define HG_FADE_SSE HG_MAX_PLAYERS
#define HG_FADE_KEYS (2 * HG_MAX_PLAYERS)
// Once a frame before the HUD draws (main.c): the fighters' boxes against last frame's panel boxes, the eases stepped.
void hudgame_fade_update(const FSession *s, const struct HudView *v);
f32 hudgame_fade(s32 key);    // the panel's fade multiplier (1: shown)
void hudgame_player(s32 key); // the panel being drawn (-1: none)
// Panel boxes: in the UI space; in viewport pixels from the bottom-left of the viewport (x, y, vw, vh) a present() was given;
// the box of a draw list's commands from `from` on (which are faded by the key's fade too).
void hudgame_note_ui(s32 key, f32 x0, f32 y0, f32 x1, f32 y1);
void hudgame_note_px(s32 key, f32 x0, f32 y0, f32 x1, f32 y1, s32 x, s32 y, s32 vw, s32 vh);
void hudgame_note_dl(s32 key, UiDrawList *dl, s32 from);

// The 2D panels; drawn[i] is set for each p[i] whose game's HUD drew its panel (hud.c then skips its placeholder panel; the
// tags over the fighters' heads stay hud.c's). Returns true when any did.
bool hudgame_hud(const FSession *s, const struct HudView *v, const HudPlayer *p, s32 np, UiDrawList *dl, bool *drawn);

// The fighter's game's own over-head tag at the head point (x, y in UI units, the point hud.c computes); false: that game has
// no tag art loaded (hud.c then draws its text tag). Each fighter wears its own game's tag (e->game), as the panels follow it.
bool hudgame_tag(const FSession *s, const struct HudView *v, const Entity *e, s32 port, bool cpu, f32 x, f32 y, UiDrawList *dl);
// A tag's head point in the UI space: `over` game units above the fighter's highest placed hurtbox (the collision diamond's top
// without one), on the drawn position (Smash 4's and Ultimate's tags: their arrows follow the head, claims sm4sh.hud.tag-height,
// ult.hud.tag-height).
Vec2 hudgame_head_point(const World *w, const struct HudView *v, const Entity *e, f32 over);
// The same with the body's top times `mul` (a tag whose height over the head grows with the fighter's size: Ultimate's)
Vec2 hudgame_head_point_mul(const World *w, const struct HudView *v, const Entity *e, f32 over, f32 mul);

// A tag that shows only after the fighter has stood still a while, as SSB64's and Melee's do (SSB64 FTStruct.playertag_wait, Melee
// Fighter.x209A): a status sets a wait on entry (or keeps the one running, or clears it), the wait counts down a frame at a time to
// 1, and the tag shows at 1. Read render-side from each status's id and its frame count (StateMachine.frame), per port; a tick
// going back (a rollback, a rewind) or a jump starts it over from the status shown.
typedef struct HgTagWait {
    bool seen;
    u32 tick;          // the tick last seen
    s32 id;            // its status, and that status's frame then
    u32 frame;
    s32 entry;         // the wait the status began with (0: none; 1: shown)
} HgTagWait;
// What a status does to the wait on entry: HG_TAG_KEEP the one running, HG_TAG_CLEAR none, > 0 that wait.
enum { HG_TAG_KEEP = -1, HG_TAG_CLEAR = 0 };
// The wait after seeing status `id` at its frame `frame` on tick t (`rule` the status's entry rule; `same` true when a frame count
// going back within the same status is its own loop, not a new entry); true when the tag shows (the wait is down to 1).
bool hg_tag_wait(HgTagWait *tw, u32 t, s32 id, u32 frame, s32 rule, bool same);

#define HG_MIX_PITCH 0.2F   // the mixed row's panels' pitch, a fraction of the viewport's width

// The sideways shift (a fraction of the viewport's width) that takes a panel at place `mpos` of a game's four-player row, whose
// own pitch is `native` (a fraction of the width, the rows being centred), to the mixed row's pitch.
static inline f32 hg_row_shift(f32 mpos, f32 native) { return (mpos - 1.5F) * (HG_MIX_PITCH - native); }

// A four-slot layout's value at a mixed row's place: `v[0..3]` the slots' values, `mpos` the place (0..3).
static inline f32 hg_slot_lerp(const f32 *v, f32 mpos)
{
    s32 a = (s32)mpos;
    if (a < 0) a = 0;
    if (a > 3) a = 3;
    f32 fr = mpos - (f32)a;
    return v[a] + (v[a < 3 ? a + 1 : 3] - v[a]) * fr;
}
// Frees the loaded HUDs (render thread, the GL context current).
void hudgame_shutdown(void);

// The backends (hudgame_<game>.c). An agent adds its game's extern here and its entry in kHudGames (hudgame.c).
extern const HgDesc kHudGameSSB64;
extern const HgDesc kHudGameMelee;
extern const HgDesc kHudGameUlt;
extern const HgDesc kHudGameBrawl;
extern const HgDesc kHudGameSm4sh;
