// sm4sh_lance.c — Corrin's Dragon Lunge meeting the stage: the lance's stab (SpecialSAttack 0x15B) becomes the hang on it (SpecialSWall
// 0x15D) when the spear's tip reaches a floor or a wall. In the game this is the spearhand's collision callback (native code: Corrin's MSC
// only runs the hang and what follows it, kamui.mscsb script_2305 / 2306 for 0x15D, then 0x15E WallEnd, 0x15F / 0x160 the kicks, 0x161 the
// jump), so the test is fitted to the Cemu recordings (claim sm4sh.kamui.lance-stick). It reads only the stage's collision lines, so it works on
// every game's stage the same way.
#include "sm4sh_game.h"
#include "sm4sh_fighters.h"

#include <string.h>

#define ST_LANCE_STAB 0x15B
#define ST_LANCE_HANG 0x15D
#define M_STAB_GROUND 0x223   // SpecialSAttack (the spearhand's 4EAA317B: its boxes from its frame 2)
#define M_STAB_AIR 0x224      // SpecialAirSAttack (CBEFFA95: from its frame 8)
// The tip box (the spearhand's box 1 on its joint 2006, radius 3.2) and the spear's line through it from box 0: the same place from Corrin's
// position all through the stab, on the ground and in the air (sp_kamui_s_stick 391: (45.24, -2.70) from (17.40, 9.66); sp_kamui_s_wall_b370
// 379: (-87.42, -5.80) from (-115.26, 6.56); box 0 8.62 ahead and 3.18 up)
#define TIP_AHEAD 27.84F
#define TIP_BELOW 12.36F
#define SPEAR_DX 0.7778F   // (the line from box 0 to the tip: (19.22, -15.54), normalised)
#define SPEAR_DY -0.6285F
// The test, on the two frames the spear's boxes are out (the record's status frames 3 .. 4 on the ground, 9 .. 10 in the air: the weapon's
// script a frame behind its motion): a wall of the lunge's side crossed by the spear's line from 20 behind the tip to REACH past it, or the tip
// at most FLOOR_REACH over the floor under it. REACH: 0.67 past the tip sticks (b370, Final Destination's vertical wall), 1.27 does not (b374,
// its slanted part; also 1.47 at the next frame, 2.29 b368); the sim takes 0.9. FLOOR_REACH: the ground stab's tip is under the floor at once
// (sp_kamui_s_stick 2.7 below); an air tip 3.37 over it does not stick (sp_kamui_s_air); Ultimate's bracket 0.132 .. 0.451 (claim
// ult.kamui.lance-floor) is taken, 0.29.
#define SPEAR_BACK 20.0F
#define SPEAR_REACH 0.9F
#define FLOOR_REACH 0.29F

static bool is_kamui(const World *w, const Entity *e)
{
    return e && e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_SM4SH && !strcmp(sm4sh_char(w, e)->base.name, "kamui");
}

s32 sm4sh_lance_tick(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->status != ST_LANCE_STAB || x->stopped || x->next_status >= 0 || !is_kamui(w, e)) return -1;
    u32 f0 = x->motion == M_STAB_GROUND ? 3u : x->motion == M_STAB_AIR ? 9u : 0u;
    if (!f0 || x->status_frame < f0 || x->status_frame > f0 + 1) return -1;
    const f32 dir = (f32)e->posture.facing;
    const Vec2 tip = { e->posture.pos.x + dir * TIP_AHEAD, e->posture.pos.y - TIP_BELOW };
    const Vec2 a = { tip.x - dir * SPEAR_DX * SPEAR_BACK, tip.y - SPEAR_DY * SPEAR_BACK };
    const Vec2 b = { tip.x + dir * SPEAR_DX * SPEAR_REACH, tip.y + SPEAR_DY * SPEAR_REACH };
    Vec2 at;
    s32 line;
    if (env_line_sweep(w, dir < 0.0F ? SM_LINE_RWALL : SM_LINE_LWALL, a, b, &at, &line)) return ST_LANCE_HANG;
    if (env_line_sweep(w, SM_LINE_FLOOR, a, b, &at, &line)) return ST_LANCE_HANG;
    // (the floor under the tip, looked for from Corrin's height: the tip may be under the surface already)
    f32 d = 0.0F;
    if (env_floor_below(w, (Vec2){ tip.x, e->posture.pos.y }, &d) >= 0 && tip.y - (e->posture.pos.y + d) <= FLOOR_REACH) return ST_LANCE_HANG;
    return -1;
}
