// brawl_infotag.h — Brawl's player tag over a fighter's head ("P1".."P4" / "CPU" over a triangle pointing down), read from the
// user's disc for the match HUD (app/hudgame_brawl.c brawl_tag). Render-side only (library brawlrender); claim brawl.hud.tag.
//
// What the game draws: IfPlayer's head cursor, the model InfPlynm_TopN of info2/info_en.pac's BRRES 30 (the same file as the
// damage panels), in the info scene, placed at the fighter's cursor point projected into it (IfPlayerObjCallback::updateMatrix,
// Vec3f::IfCommon_exchangeStageObjPosToInfoPosFastCursor: the point's clip-space position times (41.694572, 24.068632), scale 1).
// Its nodes: allw (the triangle, InfPlycrsNm.7), plyE (the label's two halves: "P" + the digit, InfPlycrsNm.6 + .1-.4, or "CP" +
// "PU", .5 + .9), mikata / mikata1 / mikata2 (the team hearts), name (a named player's text). The PAT0 and CLR0 InfPlynm_TopN__0
// pick the variant by frame (1..4 the ports in their colours, 5 a CPU's grey, 10..12 the team frames); the VIS0 by the mode
// (IfPlayer::setHeadCursorMode: frame 0 the label, 1 the name, 2 the stamina's HP). Each piece's TEV: the texture's intensity
// mixes the CLR0's dark konst (outline) to its colour (fill), its alpha times the colour's.
#pragma once
#include "rmodel.h"
#include "sm_types.h"

// The scene's units: the screen's half height in info units (the projection's y factor above).
#define BRAWL_INFO_HALF_H 24.068632F

// The tag of PAT0 / CLR0 frame `frame` (1..4 a port, 5 a CPU) in the label mode (VIS0 frame 0), drawn into an RGBA image at
// `px` pixels per info unit (straight alpha). (*ox, *oy): the model's origin (the fighter's cursor point) in the image's pixels,
// y down. False when the disc or the model isn't there.
bool brawl_info_tag_image(s32 frame, f32 px, RmImage *out, f32 *ox, f32 *oy);

// The series of a fighter by its menu id (brawl_menu_id): the game's own table (muMenu's 16-byte rows at 0x804556D8: menu id at +0,
// series at +4; claim brawl.hud.series), -1 if none. InfMark_TopN's PAT0 frame is 1 + it.
s32 brawl_menu_series(s32 menu_id);
// The damage panel's series symbol (InfMark_TopN, info2/info_en.pac BRRES 30): the texture its PAT0 shows at frame 1 + series, as
// stored (straight alpha). False when the disc or the model isn't there.
bool brawl_info_mark_image(s32 series, RmImage *out);
