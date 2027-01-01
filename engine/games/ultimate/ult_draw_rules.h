// ult_draw_rules.h — draw-layer rules for Ultimate models and effects, kept apart (header-only, no game data) so a test can check them on
// synthetic inputs (engine/games/ultimate/tests/draw_rules.c). Presentation only: render-side math, never sim state.
#ifndef ULT_DRAW_RULES_H
#define ULT_DRAW_RULES_H

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// A billboard bone (claim ult.model.billboard): the skeleton entry's byte 13 names a kind. Every kind the files use:
//   8  (*_BILLBOARD* bones: Pac-Man's ghosts, every stage billboard) the bone takes the camera's rotation (Dream Land's sky, claim
//      ult.stage.dl-billboard, measured);
//   2  (*_BILLBOARDYAXISV*: the Grapple Beam's 26 strip joints, Samus and Dark Samus) the bone keeps its y axis and turns about it until its
//      z axis points at the eye (the strips lie in the joint's x-y plane, so they show their face whichever way the chain runs).
//   4  (Rosalina's Gravitational Pull pointer, PointerC_BILLBOARD__O_OBJ_O_HIR; claim ult.rosetta.pointer-draw) the bone turns about both axes until its
//      z axis points at the eye, its y axis as near the camera's up as that leaves (ssbh's XYAxisViewPointAligned; the star faces the camera in the game's
//      frames, sp_rosetta_grav_hit 334 .. 342).
// The bone keeps its place and its axes' lengths; a mirrored matrix stays mirrored. Any other kind is left as posed. w is a 3x4 matrix
// (columns: the axes, then the place), cam the camera's world rotation (columns: its axes), eye its place. Returns whether w changed.
static inline bool ult_billboard_bone(uint8_t kind, float w[3][4], const float cam[3][3], const float eye[3])
{
    float len[3], ax[3][3];
    for (int c = 0; c < 3; c++) len[c] = sqrtf(w[0][c] * w[0][c] + w[1][c] * w[1][c] + w[2][c] * w[2][c]);
    const float det = w[0][0] * (w[1][1] * w[2][2] - w[1][2] * w[2][1]) - w[0][1] * (w[1][0] * w[2][2] - w[1][2] * w[2][0]) +
                      w[0][2] * (w[1][0] * w[2][1] - w[1][1] * w[2][0]);
    if (kind == 8) {
        for (int c = 0; c < 3; c++)
            for (int r = 0; r < 3; r++) ax[c][r] = cam[r][c];
    } else if (kind == 2) {
        if (len[1] <= 0.0F) return false;
        float y[3], d[3];
        for (int r = 0; r < 3; r++) y[r] = w[r][1] / len[1], d[r] = eye[r] - w[r][3];
        const float dy = d[0] * y[0] + d[1] * y[1] + d[2] * y[2];
        for (int r = 0; r < 3; r++) d[r] -= dy * y[r];
        const float dl = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (dl < 1e-6F) return false;   // the eye on the axis: any turn about it is as good
        for (int r = 0; r < 3; r++) ax[2][r] = d[r] / dl, ax[1][r] = y[r];
        ax[0][0] = y[1] * ax[2][2] - y[2] * ax[2][1];
        ax[0][1] = y[2] * ax[2][0] - y[0] * ax[2][2];
        ax[0][2] = y[0] * ax[2][1] - y[1] * ax[2][0];
    } else if (kind == 4) {
        float d[3];
        for (int r = 0; r < 3; r++) d[r] = eye[r] - w[r][3];
        const float dl = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (dl < 1e-6F) return false;
        for (int r = 0; r < 3; r++) ax[2][r] = d[r] / dl;
        const float up[3] = { cam[0][1], cam[1][1], cam[2][1] };
        float x[3] = { up[1] * ax[2][2] - up[2] * ax[2][1], up[2] * ax[2][0] - up[0] * ax[2][2], up[0] * ax[2][1] - up[1] * ax[2][0] };
        const float xl = sqrtf(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
        if (xl < 1e-6F) return false;   // the eye straight above or below: no up to keep
        for (int r = 0; r < 3; r++) ax[0][r] = x[r] / xl;
        ax[1][0] = ax[2][1] * ax[0][2] - ax[2][2] * ax[0][1];
        ax[1][1] = ax[2][2] * ax[0][0] - ax[2][0] * ax[0][2];
        ax[1][2] = ax[2][0] * ax[0][1] - ax[2][1] * ax[0][0];
    } else
        return false;
    const float sx = det < 0.0F ? -1.0F : 1.0F;
    for (int c = 0; c < 3; c++)
        for (int r = 0; r < 3; r++) w[r][c] = ax[c][r] * len[c] * (c == 0 ? sx : 1.0F);
    return true;
}

// The placement that lays a straight chain model (its rest chain from the origin along +z, rest_len long) from p0 to p1: +z along p1 - p0 and
// stretched to its length, x and y unit and square to it (which way round does not matter for a chain of billboard strips: they turn to the
// camera about the chain). The air tethers' hang (the Grapple Beam from the gun to the ledge; claim ult.tether.beam-draw). False when the
// points coincide or rest_len is not positive.
static inline bool ult_lay_chain(const float p0[3], const float p1[3], float rest_len, float out[3][4])
{
    const float d[3] = { p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2] };
    const float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l < 1e-4F || rest_len <= 0.0F) return false;
    const float z[3] = { d[0] / l, d[1] / l, d[2] / l };
    const float h[3] = { fabsf(z[2]) < 0.9F ? 0.0F : 1.0F, 0.0F, fabsf(z[2]) < 0.9F ? 1.0F : 0.0F };   // a hint not along the chain: world depth, else x
    float x[3] = { h[1] * z[2] - h[2] * z[1], h[2] * z[0] - h[0] * z[2], h[0] * z[1] - h[1] * z[0] };
    const float xl = sqrtf(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
    for (int r = 0; r < 3; r++) x[r] /= xl;
    const float y[3] = { z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0] };
    const float s = l / rest_len;
    for (int r = 0; r < 3; r++) out[r][0] = x[r], out[r][1] = y[r], out[r][2] = z[r] * s, out[r][3] = p0[r];
    return true;
}

// Whether a mesh emitter keeps an upright frame (world y up, turned only about it) whatever the joint it follows does (claim ult.vfx.upright-frame, superseding the open ult.vfx.piyo-frame): bit 24
// of word 0x754. Over the roster's mesh emitters the bit is on the hit sets, the ground circles (Bayonetta's), the reflector's hexagons, the shield bubble and
// SYS_PIYOPIYO's ring and stars (line1 / star1, on the head joint: the ring lies round the head in the game, sp_mewtwo_disable_hit); the emitters that must
// turn with their joint (the sword flares, Joker's knife, Bayonetta's bullets: the other candidate field, 0x8A8's low byte, is 1 on them) do not have it.
// Not when bytes 0x754 and 0x755 are both 1 (0x1000101; claim ult.vfx.upright-frame-sword): Ganondorf's GANON_SWORD_FLARE Sword1 on his HaveR lies along his
// sword in the game's frames (sp_ganon_nrm_usmash_dsmash 480, 883) and stood upright over his hand with the bit alone; the same pair marks 843 emitters of 381
// sets, sword auras and the swing winds among them (Hero's elemental swords, Meta Knight's Drill Rush winds, the Mii Swordfighter's), while the stun ring is
// 0x1000100 and the hit sets 0x1000001.
static inline bool ult_vfx_upright_frame(const uint8_t *rec)
{
    return (rec[0x757] & 1u) != 0 && !(rec[0x754] == 1 && rec[0x755] == 1);
}

// A gradient (flare) sprite that is drawn although gradient sprites in general are not (claim ult.vfx.flat-flare): one laid in the effect's plane
// (facing kind 0x8AA 4: the ground, 6: the x-y plane) and not additive (blend byte 0x89E != 1): a dark or tinted decal on the floor, Greninja's Shadow
// Sneak shadow (GEKKOUGA_KAGEUCHI_SHADOW shadow1 / shadow2: kind 4, blend 3, colour (0.022, 0.008, 0.056) alpha 0.6). Camera-facing additive
// flares (the glows) stay out. rec is the emitter record (ULT_EFF_REC bytes).
static inline bool ult_vfx_flat_flare(const uint8_t *rec)
{
    return (rec[0x8AA] == 4 || rec[0x8AA] == 6) && rec[0x89E] != 1;
}

// Whether an effect texture (RGBA8 after its channel swizzle, n texels) has no alpha of its own, so that its red is its shape (claim
// ult.vfx.raw-opaque-red-alpha): every texel's alpha at least 200. The sprite path (tex_of) has read such maps so since the first rounds; the
// effect shader's raw maps (tex_raw) read them so too since PB-U-GLOW (Mega Man's jab spark drew as an opaque square of the env colour).
static inline bool ult_vfx_tex_alpha_from_red(const uint8_t *rgba, size_t n)
{
    if (!n) return false;
    for (size_t i = 0; i < n; i++)
        if (rgba[i * 4 + 3] < 200) return false;
    return true;
}

// A map with no alpha of its own that is a picture, not a mask (claim ult.vfx.opaque-picture): opaque (ult_vfx_tex_alpha_from_red) and either
// coloured (the texels' mean chroma, max - min channel, at least 0.08) or without a black ground (under 5 % of the texels with a red below 16).
// Steve's block icons (ef_pickel_soilicon00, woodicon00, stoneicon00 ...: 16 x 16 opaque pixel art on the cube models p_pickelicon_block*) are; the
// masks the red-for-alpha rule was made for are shapes on black (ef_rockman_shot00: 84 % black; the ramp ef_cmn_grade00: 56 %).
static inline bool ult_vfx_tex_picture(const uint8_t *rgba, size_t n)
{
    if (!ult_vfx_tex_alpha_from_red(rgba, n)) return false;
    uint64_t c = 0;
    size_t dark = 0;
    for (size_t i = 0; i < n; i++) {
        const uint8_t *q = rgba + i * 4;
        const uint8_t hi = q[0] > q[1] ? (q[0] > q[2] ? q[0] : q[2]) : (q[1] > q[2] ? q[1] : q[2]);
        const uint8_t lo = q[0] < q[1] ? (q[0] < q[2] ? q[0] : q[2]) : (q[1] < q[2] ? q[1] : q[2]);
        c += (uint64_t)(hi - lo);
        dark += q[0] < 16;
    }
    return c * 100u >= (uint64_t)n * 255u * 8u || dark * 20u < n;
}

// An emitter that takes EffectModule::set_custom_uv_offset on its first sampler (claim ult.vfx.custom-uv, tier 4: our reading of the records): the
// record's word 0x924 = 4 with 0x928's bit 8 or 9 set and its sampler block's word 0xA58 = 1. Of the packages read, the gauges (Steve's
// P_PickelCraftGauge gauge1 and Shulk's P_ShulkMonadArtsGauge gauge1 / gauge2, both set by their status code each frame) and Pac-Man's tractor beam.
static inline bool ult_vfx_rec_custom_uv(const uint8_t *rec)
{
    uint32_t w928, wa58;
    memcpy(&w928, rec + 0x928, 4), memcpy(&wa58, rec + 0xA58, 4);
    return rec[0x924] == 4 && (w928 & 0x300u) != 0 && wa58 == 1;
}

// The same record with its sampler block's 0xA58 = 0 (claim ult.r10.ink-gauge-uv): Inkling's tank gauge and its marker; they take an offset the status code gives.
static inline bool ult_vfx_rec_custom_uv0(const uint8_t *rec)
{
    uint32_t w928, wa58;
    memcpy(&w928, rec + 0x928, 4), memcpy(&wa58, rec + 0xA58, 4);
    return rec[0x924] == 4 && (w928 & 0x300u) != 0 && wa58 == 0;
}

// Whether sampler k's coordinates slide (claim ult.vfx.uv-translate-flag, tier 3): the byte 0xA51 + 0x10 k of the record, beside the turn's 0xA52 + 0x10 k. The game
// compiles the slide (the scroll per frame, the offset and its random part of the block at 0x2C0 + 0x50 k) into the emitter's vertex program only where it is set.
// BUDDY_AIR_N's arc1 / arc2 (byte 0, scroll 0.75 a frame, offset -1.75) keep ef_buddy_arc00 still at the mesh's own 0 .. 1 through the spin in the game's draws;
// Yoshi's SYS_ATTACK_ARC_D ArcAlpha1 (byte 1, scroll -0.08) slides.
static inline bool ult_vfx_rec_uv_slides(const uint8_t *rec, unsigned k)
{
    return rec[0xA51 + 0x10 * k] != 0;
}

// The sparkle sheets only (claim ult.vfx.quarter-sheet): the detector below finds a bright corner in line strips, a sword blade or a target ring as well; the quarter-sheet
// convention is the sparkles' (ef_*_flash0n, flare0n, light0n, parts0n).
static inline bool ult_vfx_quarter_name(const char *tex)
{
    return tex && (strstr(tex, "flash0") || strstr(tex, "flare0") || strstr(tex, "light0") || strstr(tex, "parts0"));
}

// Whether an effect texture (RGBA8, alpha as the sprite path reads it) is ONE QUARTER of a symmetric sprite (claim ult.vfx.quarter-sheet, PB-E8-FOX): the
// four-pointed star of ef_cmn_flash03 / 04 / 06, ef_fox_flash00, a disc quarter (ef_cmn_flare03). The game draws the sheet mirrored into the other three quadrants;
// the one quarter on its own is a bright corner with thin arms along two edges (the "V" a sprite draw gave). Returns 0 for none, else the corner the sprite's
// centre sits in: 1 lower right, 2 lower left, 3 upper right, 4 upper left. A corner patch (an eighth of each side) of mean alpha at least 0.5 while the other
// three stay under 0.15 and the opposite one under 0.02, with the whole image sparse (mean alpha under 0.2: the stars 0.08 .. 0.12, the line strips of Ness and the items 0.25 stay as they are); a full star, a ring, a glow, a flipbook strip fail.
static inline int ult_vfx_quarter_corner(const uint8_t *rgba, uint32_t w, uint32_t h)
{
    if (!rgba || w < 8 || h < 8) return 0;
    const uint32_t pw = w / 8, ph = h / 8;
    double m[4] = { 0, 0, 0, 0 }, all = 0;   // (0 upper left, 1 upper right, 2 lower left, 3 lower right)
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++) {
            const double a = rgba[((size_t)y * w + x) * 4 + 3] / 255.0;
            all += a;
            const int right = x >= w - pw, left = x < pw, bottom = y >= h - ph, top = y < ph;
            if (top && left) m[0] += a;
            if (top && right) m[1] += a;
            if (bottom && left) m[2] += a;
            if (bottom && right) m[3] += a;
        }
    for (int i = 0; i < 4; i++) m[i] /= (double)pw * ph;
    if (all / ((double)w * h) >= 0.2) return 0;
    for (int i = 0; i < 4; i++) {
        if (m[i] < 0.5) continue;
        int others = 1;
        for (int j = 0; j < 4; j++)
            if (j != i && m[j] >= 0.15) others = 0;
        if (m[3 - i] >= 0.02) others = 0;   // (3 - i is the opposite corner)
        if (others) return i == 3 ? 1 : i == 2 ? 2 : i == 1 ? 3 : 4;
    }
    return 0;
}

#endif
