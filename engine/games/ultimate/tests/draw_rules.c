// draw_rules.c — the draw-layer rules of ult_draw_rules.h on synthetic inputs (no game data): billboard bones (claim ult.model.billboard).
#include "../ult_draw_rules.h"

#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
#define NEAR(a, b) (fabsf((a) - (b)) < 1e-4F)

static void set(float w[3][4], const float x[3], const float y[3], const float z[3], const float t[3])
{
    for (int r = 0; r < 3; r++) w[r][0] = x[r], w[r][1] = y[r], w[r][2] = z[r], w[r][3] = t[r];
}

int main(void)
{
    const float cam[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };   // the camera looking down -z from +z
    const float eye[3] = { 0, 10, 100 };
    {   // the Grapple Beam's strip joint (kind 2) at rest: y along the chain (+z of the model), z = +x of the model
        float w[3][4];
        const float x[3] = { 0, 1, 0 }, y[3] = { 0, 0, 1 }, z[3] = { 1, 0, 0 }, t[3] = { 0, 10, 20 };
        set(w, x, y, z, t);
        CHECK(!ult_billboard_bone(2, w, cam, eye));                 // the chain points straight at the eye: no turn is defined, left as posed
        CHECK(NEAR(w[2][1], 1.0F) && NEAR(w[0][2], 1.0F));
        CHECK(NEAR(w[0][3], 0.0F) && NEAR(w[1][3], 10.0F) && NEAR(w[2][3], 20.0F));   // the place is kept
    }
    {   // the chain laid along the stage (+x): the strip's face (z) turns to the eye, its long axis stays
        float w[3][4];
        const float x[3] = { 0, 0, 1 }, y[3] = { 2, 0, 0 }, z[3] = { 0, 1, 0 }, t[3] = { 5, 10, 0 };   // edge-on to the camera; y scaled 2
        set(w, x, y, z, t);
        CHECK(ult_billboard_bone(2, w, cam, eye));
        CHECK(NEAR(w[0][1], 2.0F) && NEAR(w[1][1], 0.0F) && NEAR(w[2][1], 0.0F));   // y kept, its length too
        CHECK(NEAR(w[2][2], 1.0F));                                                 // z toward the eye (straight along +z here)
        const float det = w[0][0] * (w[1][1] * w[2][2] - w[1][2] * w[2][1]) - w[0][1] * (w[1][0] * w[2][2] - w[1][2] * w[2][0]) +
                          w[0][2] * (w[1][0] * w[2][1] - w[1][1] * w[2][0]);
        CHECK(det > 0.0F);
    }
    {   // the pointer's star (kind 4): turned about both axes, z at the eye, y up
        float w[3][4];
        const float x[3] = { 0, 0, -1 }, y[3] = { 0, 1, 0 }, z[3] = { 1, 0, 0 }, t[3] = { 0, 10, 0 };   // edge-on to the camera
        set(w, x, y, z, t);
        CHECK(ult_billboard_bone(4, w, cam, eye));
        CHECK(NEAR(w[2][2], 1.0F) && NEAR(w[1][1], 1.0F) && NEAR(w[0][0], 1.0F));
        CHECK(NEAR(w[1][3], 10.0F));
    }
    {   // a mirrored placement stays mirrored
        float w[3][4];
        const float x[3] = { 0, 0, -1 }, y[3] = { 1, 0, 0 }, z[3] = { 0, 1, 0 }, t[3] = { 0, 0, 0 };
        set(w, x, y, z, t);
        CHECK(ult_billboard_bone(2, w, cam, eye));
        const float det = w[0][0] * (w[1][1] * w[2][2] - w[1][2] * w[2][1]) - w[0][1] * (w[1][0] * w[2][2] - w[1][2] * w[2][0]) +
                          w[0][2] * (w[1][0] * w[2][1] - w[1][1] * w[2][0]);
        CHECK(det < 0.0F);
    }
    {   // kind 8 (Pac-Man's ghosts, the stages' billboards): the camera's rotation, the bone's scale and place
        const float c2[3][3] = { { 0, 0, 1 }, { 0, 1, 0 }, { -1, 0, 0 } };   // the camera turned 90 degrees about y
        float w[3][4];
        const float x[3] = { 3, 0, 0 }, y[3] = { 0, 3, 0 }, z[3] = { 0, 0, 3 }, t[3] = { 1, 2, 3 };
        set(w, x, y, z, t);
        CHECK(ult_billboard_bone(8, w, c2, eye));
        CHECK(NEAR(w[2][0], -3.0F) && NEAR(w[0][2], 3.0F) && NEAR(w[1][1], 3.0F) && NEAR(w[2][3], 3.0F));
    }
    {   // kind 0 and unknown kinds: as posed
        float w[3][4];
        const float x[3] = { 1, 0, 0 }, y[3] = { 0, 1, 0 }, z[3] = { 0, 0, 1 }, t[3] = { 0, 0, 0 };
        set(w, x, y, z, t);
        CHECK(!ult_billboard_bone(0, w, cam, eye) && !ult_billboard_bone(5, w, cam, eye));
    }
    {   // flat flares (claim ult.vfx.flat-flare): laid flat (0x8AA 4 / 6) and not additive (0x89E != 1)
        static uint8_t rec[0xAC0];
        memset(rec, 0, sizeof rec);
        rec[0x8AA] = 4, rec[0x89E] = 3;
        CHECK(ult_vfx_flat_flare(rec));    // Greninja's Shadow Sneak shadow1 / shadow2
        rec[0x8AA] = 6, rec[0x89E] = 0;
        CHECK(ult_vfx_flat_flare(rec));
        rec[0x89E] = 1;
        CHECK(!ult_vfx_flat_flare(rec));   // additive: a glow
        rec[0x8AA] = 0, rec[0x89E] = 0;
        CHECK(!ult_vfx_flat_flare(rec));   // camera-facing
    }
    {   // the upright frame (claim ult.vfx.upright-frame): 0x754 bit 24
        static uint8_t rec[0xAC0];
        memset(rec, 0, sizeof rec);
        rec[0x754] = 0x00, rec[0x755] = 0x01, rec[0x757] = 0x01;   // SYS_PIYOPIYO line1: 0x1000100
        CHECK(ult_vfx_upright_frame(rec));
        rec[0x757] = 0x00;                                         // Mewtwo's tail arc1: 0x100
        CHECK(!ult_vfx_upright_frame(rec));
        rec[0x754] = 0x01, rec[0x8A8] = 0x01;                      // a sword flare: 0x8A8's low byte 1 alone is not it
        CHECK(!ult_vfx_upright_frame(rec));
        rec[0x757] = 0x01, rec[0x755] = 0x01;                      // GANON_SWORD_FLARE Sword1: 0x1000101 turns with its joint (claim ult.vfx.upright-frame-sword)
        CHECK(!ult_vfx_upright_frame(rec));
        rec[0x755] = 0x00;                                         // a hit set's ring1: 0x1000001
        CHECK(ult_vfx_upright_frame(rec));
    }
    {   // a map with no alpha of its own is shaped by its red (claim ult.vfx.raw-opaque-red-alpha)
        uint8_t px[3 * 4] = { 0, 0, 0, 255, 255, 255, 255, 255, 40, 40, 40, 200 };   // ef_rockman_shot00-like: white sparks on opaque black
        CHECK(ult_vfx_tex_alpha_from_red(px, 3));
        px[3] = 199;                                                                   // one texel with an alpha of its own: the map keeps it
        CHECK(!ult_vfx_tex_alpha_from_red(px, 3));
        CHECK(!ult_vfx_tex_alpha_from_red(px, 0));
    }
    {   // an opaque picture keeps its colours and alpha; a shape on black is a mask (claim ult.vfx.opaque-picture)
        uint8_t px[4 * 4] = { 0, 0, 0, 255, 255, 255, 255, 255, 0, 0, 0, 255, 40, 40, 40, 255 };   // white on black: a mask
        CHECK(!ult_vfx_tex_picture(px, 4));
        uint8_t st[4 * 4] = { 77, 77, 77, 255, 120, 120, 120, 255, 160, 160, 160, 255, 90, 90, 90, 255 };   // stoneicon00-like greys: a picture
        CHECK(ult_vfx_tex_picture(st, 4));
        uint8_t so[4 * 4] = { 134, 96, 67, 255, 0, 0, 0, 255, 0, 0, 0, 255, 120, 80, 50, 255 };    // coloured (soil) with black in it: a picture
        CHECK(ult_vfx_tex_picture(so, 4));
        st[3] = 100;                                                                               // an alpha of its own: not opaque, not this rule
        CHECK(!ult_vfx_tex_picture(st, 4));
    }
    {   // a sampler's slide is compiled in only where its byte says so (claim ult.vfx.uv-translate-flag)
        static uint8_t rec[0xB00];
        memset(rec, 0, sizeof rec);
        CHECK(!ult_vfx_rec_uv_slides(rec, 0));                     // BUDDY_AIR_N arc1's first sampler: 0xA50 word 0
        rec[0xA50] = 2, rec[0xA51] = 1, rec[0xA53] = 1;            // SYS_ATTACK_ARC_D ArcAlpha1's: 02 01 00 01
        CHECK(ult_vfx_rec_uv_slides(rec, 0));
        CHECK(!ult_vfx_rec_uv_slides(rec, 1));
        rec[0xA61] = 1;                                            // arc1's second sampler (00 01 00 01) slides
        CHECK(ult_vfx_rec_uv_slides(rec, 1));
    }
    if (!fails) printf("draw_rules: ok\n");
    return fails ? 1 : 0;
}
