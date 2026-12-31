// hud.h — the match HUD and the net panel: read-only presentation of sim and session state, built
// render-side every frame (slosh DESIGN §7: a HUD is not a synced surface and runs no in-sim UI pass).
#pragma once
#include "fsession.h"
#include "netplay.h"

typedef struct HudView {
    Vec2 cam_center, cam_half;   // the camera used for the world this frame
    const f32 *view_proj;        // a game's perspective camera instead (canonical units -> clip), or NULL
    u32 fb_w, fb_h;
    f32 ui_x0, ui_y0, ui_x1, ui_y1; // visible UI rectangle
    const World *prev;           // for interpolated label positions (nullable)
    f32 alpha;
    bool debug_paused;
    bool rewinding;              // F2 held (local play)
    u32 ticks_per_second;
    struct Models *models;       // the art (the countdown sign's sprites, readygo.h); NULL: none
    bool hitboxes;               // the hitbox display is on (its badge holds the top right: the developer's key hint moves left of it)
} HudView;

void hud_build(const FSession *s, const HudView *v, UiDrawList *dl);
// The hitbox display's badge (settings.debug_shapes, F4; FRONTEND §3.5 "The hitbox display"): "HITBOXES ON" and the key that hides
// it, at the top right of the visible UI rectangle, in the theme's palette (shell_colors.h) on its own panel, so it reads on any
// stage. Drawn in a match (and a replay) while the display is on, whatever the HUD setting.
void hud_hitbox_badge(const HudView *v, UiDrawList *dl);
// The badge's left edge in UI units (where the key hints end when it is up).
f32 hud_hitbox_badge_x(const HudView *v);
// A fighter's current state as the HUD's debug labels show it (the voice notes' players too): its id (Brawl's, Smash 4's and
// Ultimate's status, else the native state id) and its name (the game's names table; else "0x<id>" in buf, or "?").
s32 hud_state_id(const Entity *e);
const char *hud_state_name(const World *w, const Entity *e, char *buf, size_t n);
// The Subspace Emissary's enemy panel in the PvE mode (hud_sse.c): each player's last enemy hit, its name, card and hit
// points, as the adventure's level interface shows them; hud_build draws it in a match.
void hud_sse(const FSession *s, const HudView *v, UiDrawList *dl);
// The Subspace bosses' gauge (hud_sse.c): the boss fight's icon, name and hit points as the adventure draws them, from the user's
// files; false when there is no boss or the files lack it (draw_boss then draws its plain bar).
bool hud_sse_boss(const FSession *s, const HudView *v, UiDrawList *dl);
// The local net panel (FRONTEND §3.4): ping, rollback depth and frames, time sync, confirmed
// tick, desync latch; or the lobby's progress before play. `np` may be NULL (local play: nothing).
void hud_net(const Netplay *np, const HudView *v, UiDrawList *dl);
// The pause screen of a gap (FRONTEND §3.10 "Gaps", netplay_gap): over everything, on every machine of the room, while the
// session waits for a peer's input: whom it waits for and why, the seconds so far, when the room drops them, and on the host
// the drop (`drop_hold`: how far its hold of the button has got, 0..1); then the countdown before play resumes. Nothing when
// there is no gap. Presentation only.
void hud_net_gap(const Netplay *np, f32 drop_hold, UiDrawList *dl);
// The 3-2-1 before play goes on (a gap's, above; the Rhythm Game's after its pause, rhgmode.c): GET READY and the digit of `left_ms`
// of a `total_ms` countdown (a third each). Presentation only.
void hud_resume_countdown(u32 left_ms, u32 total_ms, UiDrawList *dl);
// The words for one waited-for player (P2 IS LOADING ...), for the screen and the tests.
const char *hud_gap_reason(u8 why);
