// nightex.h — the night victory screen's EXOTIC replayed variations (nightvar.h; the plan: research/ui/night_variations.md): the void,
// the ant's view, the rewind, the solitaire trail. Each lives in its own file (nightvoid.c, nightant.c, nightrewind.c, nightsol.c) with the
// same four entry points; nightex.c calls the one this match picked. Like the scenes (nightscene.h) each replays the match from its log
// (nightrec.h: nightrec_sim_at / nightrec_step), draws into its own targets before the frame (pre_frame), and when it drew, takes the
// screen's night picture command (UI_MODEL_NIGHT_PICTURE: results_generic draws the whole screen for it, main.c results_night_scenes).
// Presentation only: nothing here reaches a session.
#pragma once
#include "fsession.h"
#include "models.h"
#include "uidl.h"

#ifdef __cplusplus
extern "C" {
#endif

// The picked exotic variation's (if any): before the frame / the night picture command (true: it drew it) / at exit.
void nightex_pre_frame(Models *m, const FSession *s);
bool nightex_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h);
void nightex_shutdown(void);

// Each variation's entry points. pre_frame runs every frame (the variation checks it is the one showing: s's night results, nightvar_pick
// == its NV_*); showing: this frame's is drawn; draw: the command (only called when showing).
void nightvoid_pre_frame(Models *m, const FSession *s);
bool nightvoid_showing(void);
void nightvoid_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h);
void nightvoid_shutdown(void);

void nightant_pre_frame(Models *m, const FSession *s);
bool nightant_showing(void);
void nightant_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h);
void nightant_shutdown(void);

void nightrewind_pre_frame(Models *m, const FSession *s);
bool nightrewind_showing(void);
void nightrewind_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h);
void nightrewind_shutdown(void);

void nightsol_pre_frame(Models *m, const FSession *s);
bool nightsol_showing(void);
void nightsol_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h);
void nightsol_shutdown(void);

void nightflat_pre_frame(Models *m, const FSession *s);
bool nightflat_showing(void);
void nightflat_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h);
void nightflat_shutdown(void);

void nightcutout_pre_frame(Models *m, const FSession *s);
bool nightcutout_showing(void);
void nightcutout_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h);
void nightcutout_shutdown(void);

void nightwcu_pre_frame(Models *m, const FSession *s);
bool nightwcu_showing(void);
void nightwcu_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h);
void nightwcu_shutdown(void);   // (nightwcu.h: the wire close-up)

void nightterm_pre_frame(Models *m, const FSession *s);
bool nightterm_showing(void);
void nightterm_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h);
void nightterm_shutdown(void);   // (nightterm.h: the netstats and streak terminals)

#ifdef __cplusplus
}
#endif
