// paperfx.h — the victory screen's paper and its background (FRONTEND §3.10 "The victory screen"; results_generic.c).
//
// The screen is a sheet of paper, a 4:3 picture on it with a margin like a print and a caption strip, that animates onto the
// scene (PAPER_ANIMS entrances, one dealt per match from synced state), over a background that turns slowly about the
// screen's centre (PAPER_BGS looks). Everything here is a pure function of the tick and a seed: UI draw-list code (ui.h rules:
// integer-and-float only, no libm, no wall clock), so the list stays the same bytes for every peer and every resimulation.
// The shapes are UI_CMD_QUAD / UI_CMD_TRI / rotated stroke text (uidl.h).
//
// The PICTURE is a placeholder for now (a card in the winner's colour with a silhouette and PLACEHOLDER): the bumper studio's
// composite goes in its place (paper_emit's `picture` step, paperfx.c); the screen emits the kill frame as UI_MODEL_KILL_FRAME
// with UI_MODELF_STILL over paper_still_rect, the picture's rest rectangle, as the source it will composite.
#pragma once
#include "uidl.h"

#define PAPER_ANIMS 8
#define PAPER_BGS 5

// The sheet and its picture, in UI units (the sheet's local origin is its centre; +y down).
#define PAPER_SHEET_W 144.0F
#define PAPER_SHEET_H 124.0F
#define PAPER_PIC_W 128.0F   // the picture is 4:3
#define PAPER_PIC_H 96.0F
#define PAPER_PIC_DY (-6.0F) // its centre above the sheet's centre: an 8 margin at the top and sides, 20 below for the caption
#define PAPER_REST_X 108.0F   // (in the left area: the winner's tall box takes the right section, the others' row the bottom, results_generic.c)
#define PAPER_REST_Y 63.5F

typedef struct PaperPose {
    f32 x, y;       // the sheet's centre
    f32 sx, sy;     // scale along its own axes (a flip turns sx through 0; negative: the back is showing)
    f32 rot;        // degrees clockwise
    f32 lift;       // 0 on the table .. 1 far above it (the shadow's offset and softness)
    f32 alpha;      // 0..1
} PaperPose;

// What goes on the sheet.
typedef struct PaperDesc {
    u32 color;              // the winner's colour (the picture card, the ink)
    const char *caption;    // "<NAME> WINS!" once stamped (NULL: not yet), its ticks since in stamp_t
    s32 stamp_t;
    const char *ko;         // small lines on the picture (NULL: none)
    const char *who;
    bool shot;              // the picture is the match's screenshot of World tick shot_tick (UI_MODEL_MATCH_SHOT over the placeholder)
    u32 shot_tick;
} PaperDesc;

// A match's seed -> the entrance (0..PAPER_ANIMS-1; $SM_VICTORY_ANIM forces one: DEVELOPMENT ONLY, read once) and the rest tilt (degrees).
u32 paper_seed(u32 session_seed, u32 match_count, u32 winner);
s32 paper_anim_of(u32 seed);
// The entrance every match deals from now on (0..PAPER_ANIMS-1; -1: dealt by the seed again): the victory studio's pick. DEVELOPMENT ONLY,
// as $SM_VICTORY_ANIM: it changes this machine's own draw list (a room's peers would draw another), never anything synced or hashed.
void paper_anim_force(s32 anim);
f32 paper_tilt(u32 seed);
// The background look ($SM_VICTORY_BG=0..PAPER_BGS-1: DEVELOPMENT ONLY, read once; 0 without).
const char *paper_anim_name(s32 anim);
const char *paper_bg_name(s32 bg);

// The sheet's pose `t` ticks into the results, and the tick it has settled by (the caption is stamped on it).
PaperPose paper_pose(s32 anim, u32 seed, u32 t);
u32 paper_land_tick(s32 anim);

// The background: its base fill and the turning pattern, in the winner's colour (a grey without).
void paper_bg_emit(UiDrawList *dl, s32 bg, u32 t, u32 color);
// The sheet: its shadow, the paper, the picture (placeholder) and what is written on it.
void paper_emit(UiDrawList *dl, const PaperPose *p, const PaperDesc *d);
// The picture's rest rectangle (what the bumper still will fill, unturned and unscaled).
void paper_still_rect(f32 *x, f32 *y, f32 *w, f32 *h);

// The deterministic trig of this file, for the screens (no libm in UI code).
f32 pf_sin(f32 radians);
f32 pf_cos(f32 radians);
