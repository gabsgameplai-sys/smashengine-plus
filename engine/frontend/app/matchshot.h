// matchshot.h — the victory screen's picture (FRONTEND §3.10 "The victory screen"): a plain screenshot of the match at each hit the kill
// log keeps (killframe.h: its IMPACT moment, the frame drawn right after the step the hit landed in) and at the decision, as the player saw
// it (the stage, the effects, the camera; no HUD). The day version of the paper shows it as it is; the treated "bumper" look is the night
// version's, later.
//
// Capturing. A frame whose displayed World tick is one the log references (and not taken yet) draws the match's world into the screen
// capture (gfx_gpu_screen_capture_*, as victoryfx's burst does), copies it into a kept texture (cut to the match's area, a studio's
// sub-rect, and to the picture's 4:3 about its middle, scaled to MS_W wide) and draws the capture onto the screen. Only those frames pay:
// a few a match. A new match's LOADING drops the kept ones. Presentation only, this machine's own: nothing synced reads it, a peer without a shot shows the paper's placeholder.
//
// Drawing. The paper (paperfx.c) emits UI_MODEL_MATCH_SHOT where its picture is (uidl.h: centre, size, the turn and the fade); the models'
// hook calls matchshot_draw, which draws the kept texture for that tick turned with the sheet, or nothing (the placeholder shows).
// The gpu backend only (gl: nothing captured).
#pragma once
#include "fsession.h"
#include "uidl.h"

#define MS_W 960u          // a kept shot's width
#define MS_ASPECT (4.0F / 3.0F)   // its shape: the paper's picture (paperfx.h PAPER_PIC_W / PAPER_PIC_H); the match area's middle is cut to it
#define MS_MAX 48   // shots kept (the log references 49 ticks at most; the oldest unreferenced go first)

// Should this frame's world be captured (the displayed tick is a referenced one not kept yet)? Call once a frame, before the world's draws.
bool matchshot_want(const FSession *s);
// Around the world's draws of a wanted frame (the screen's pass open before and after). `rect` the match's area (GL px, origin bottom left:
// x, y, w, h), NULL the whole screen.
bool matchshot_begin(void);
void matchshot_end(const FSession *s, const s32 *rect, u32 w, u32 h);
// The paused match under the select screen appearing (main.c's ghost match: the pause menu's quit to the select screen): its first
// frame draws the world between begin and end, which keeps a copy of the window's size; the later frames draw that copy (draw) instead of
// the world again, whose stage, fighters and effects cost a Windows PC's GPU a second frame's worth under the select screen's (30 fps
// through the appearing; research/perf/rollback_pacing.md "WIN-CSSBACK"). ready: a copy of this size is kept. drop: let it go (the
// appearing is over). The gpu backend only.
bool matchshot_freeze_ready(u32 w, u32 h);
bool matchshot_freeze_begin(void);
void matchshot_freeze_end(u32 w, u32 h);
void matchshot_freeze_draw(void);
void matchshot_freeze_drop(void);
// The models' hook for UI_MODEL_MATCH_SHOT.
void matchshot_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h);
// The IMPACT tick a kill frame's shot is kept under (killframe.h KfShot: KILL / LAND by its moment; DECIDED its own tick).
void matchshot_clear(void);

// --- the spacing rule (the studio's PLAY: the match replayed, its hits known ahead) ---
// (2026-11-19, second form: the frame is searched AFTER the hit only, the victim launched; see matchshot_pick.)
// Around each hit the victory screen can show, the frame taken is not the impact's but the one nearest it, from MS_BEFORE ticks before to
// MS_AFTER after, where the attacker and the victim stand apart on screen by MS_GAP_MIN..MS_GAP_MAX of their mean height (their bodies'
// boxes: the collision diamonds, canonical units): the move about to land or just landed, the two readable, not on top of each other and
// not across the stage; the moment of contact itself (MS_AVOID about the impact) only when nothing else is spaced. No frame in the band:
// the one closest to it. The ticks are chosen from a first replay (matchshot_pick), then the
// plan (matchshot_plan) says which frame is kept under which hit's key (its IMPACT tick, as the paper asks).
#define MS_BEFORE 30u
#define MS_AFTER 40u       // the frames searched after a hit lands
#define MS_GAP_MAX_KO 2.5F // a KO's hit sends the victim off fast: its frame may be this far apart (then: any distance in front, then the
                           // first launched frame; a KO always has a picture)
#define MS_FRONT_MIN 0.15F // the victim at least this far (standing heights, box edge to edge) on the side the attacker faces
#define MS_AVOID 3u        // ...and not the connect itself: frames within this many ticks of the impact lose to any spaced one outside it
#define MS_GAP_MIN 0.25F
#define MS_BODY_W 0.6F     // a body's box is at least this x its height wide (the collision diamond is narrower than what the camera sees)
#define MS_GAP_MAX 1.0F
typedef struct MsBox {   // a fighter on a tick: its body (canonical units), its facing (+1 right on screen), whether it is in knockback
    bool ok, kb;
    f32 l, r, b, t;
    f32 facing, percent;
} MsBox;
// The World tick to take for the hit kept under `impact` by attacker `a` on victim `v`; boxes[i][port] is World tick w0 + i's (n ticks):
// from the tick after the impact to MS_AFTER after it, the first where the victim is in knockback (hitstun, its hitlag over), the two no more
// than MS_GAP_MAX apart, and the victim on the side the attacker faces by MS_FRONT_MIN at least (facing right: the victim to its right).
// False: no such frame (the hit makes no picture).
bool matchshot_pick(u32 impact, s32 a, s32 v, bool ko, u32 w0, u32 n, const MsBox (*boxes)[KF_PORTS], u32 *at);
// The plan: while on, only its frames are taken (frame at[i] kept as key[i]; none: nothing is taken, the first replay's way). Off: each
// referenced hit's impact frame, as in live play.
void matchshot_plan(bool on, const u32 *key, const u32 *at, s32 n);
void matchshot_shutdown(void);
