// nightterm.h — the night victory screen's TERMINAL variations (NV_NETSTATS "netstats", NV_STREAK "streak"; nightex.h; the plan:
// research/ui/night_variations.md, "The user's second round"): a black screen in a monospace terminal look. NETSTATS (netplay only) types
// `$ cat match_results` and lists the players ordered by the NETWORKING winner (best round trip), each row with this machine's measurements
// of that player and, to the right, a solid silhouette of the player's fighter in its idle pose, turning slowly (the fighter drawn by
// models_draw_silhouette into a target of its own, the character select's own posed 3D model). STREAK (a player has won 3 matches in a row
// with the same character in this room) types the joke `$ cat ~/.config/smashengine/consecutive_wins_for_johns_threshold`, answers `3`, and
// turns the streaking player's silhouette on the right. Both are full-screen like the exotic variations: the match's windows are not
// replayed (no match log), the screen is a CPU-rendered text image (stb_truetype, the system's mono font) plus the silhouette targets, composited by the
// night picture command.
//
// THE CONDITIONS (nightvar.h "conditions"): some variations depend on the state of the CURRENT room only, read from what every peer shares:
//   - netstats: the session is a netplay one (Netplay exists; every peer, spectators too, is in netplay). nightterm_frame (main.c, every frame)
//     tells this module; the studio's PLAY and SM_NIGHT_VARIATION force it anyway (sample numbers then).
//   - streak: the room's results history, kept HERE (presentation side, FsState has no history and may not grow): at each match's results the
//     synced winner port and its slot's (game, kind) are recorded under the match counter (idempotent, so rollbacks and re-reads agree);
//     the run is the consecutive match counters back from this one with the same winner port, game and kind; it holds at 3 or more. History
//     is reset when the session seed changes or the counter goes back (a new room). A peer that joined the room later (a spectator) lacks the
//     earlier matches and so can disagree about the streak until it has watched three; a day match in between is recorded too (nightterm_frame
//     runs for every results screen), a match this peer didn't see breaks the run.
// Presentation only: nothing here reaches a session.
#pragma once
#include "fsession.h"
#include "models.h"

#ifdef __cplusplus
extern "C" {
#endif

struct Netplay;

typedef struct NtConfig {
    f32 cps;            // typing speed, characters a second
    s32 delay;          // results ticks before the typing starts
    f32 text[3];        // the text's colour (rgb 0..1)
    f32 accent[3];      // the silhouettes' colour, and the winner's row's
    bool scanlines;     // dark scanlines over the text and the silhouettes
    f32 spin;           // the silhouettes' turn, degrees a second
} NtConfig;

NtConfig *nightterm_config(void);
void nightterm_defaults(NtConfig *c);

// Every frame (main.c): the netplay driver (NULL: a local session) for the stats and the netplay condition; records the results' history.
void nightterm_frame(const FSession *s, const struct Netplay *np);
bool nightterm_netplay(void);
// The streak condition for s's match: a player won this match and the two before it with the same character. port / len (optional): who, how many in a row.
bool nightterm_streak(const FSession *s, s32 *port, s32 *len);

// The dispatch's entry points (nightex.h).
void nightterm_pre_frame(Models *m, const FSession *s);
bool nightterm_showing(void);
void nightterm_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h);
void nightterm_shutdown(void);

#ifdef __cplusplus
}
#endif
