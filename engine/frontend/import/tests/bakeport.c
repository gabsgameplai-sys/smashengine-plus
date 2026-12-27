// uiart_bakeport — the baked portraits' GPU-free half (bakeport.h): the parameters file (parse, errors, resolution
// field by field, the hash moving with the pose and not with the crop), the layered payload's round trip, the
// composite (a flat light leaving the albedo, the outline, an unlit region), the theme's recolour on a made-up portrait
// (a forced blue landing on the skin region only, its lightness kept), the cell's crop, the pop-out (its keys, the bone layer,
// the mask, its window) and the shipped file parsing.
// No game data. Exit 1 on the first failure.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bakeport.h"
#include "bakeseq.h"

static int s_fail;
#define CHECK(c, ...)                                                   \
    do {                                                                \
        if (!(c)) {                                                     \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                 \
            printf(__VA_ARGS__);                                        \
            printf("\n");                                               \
            s_fail = 1;                                                 \
        }                                                               \
    } while (0)

static void specs(const char *shipped)
{
    BakeSpecs s;
    char err[160];
    const char *text = "# comment\n[global]\npose = \"win1@-1\"\nfov = 22\n\n[ultimate]\nyaw = 10\n"
                       "[ultimate.kirby]\nanchor = \"body\"   # round\nzoom = 1.5\noffset = [0.1, -0.2]\ncostumes = [0, 3, 5]\n"
                       "[ultimate.kirby.c3]\npose = \"wait\"\nface = \"win_2@40\"\n[melee.\"ace:raichu\"]\nskip = true\n";
    CHECK(bake_specs_parse(&s, text, err, sizeof err) == 0, "parse: %s", err);
    BakeSpec a = bake_spec_resolve(&s, 4, "kirby", 0), b = bake_spec_resolve(&s, 4, "kirby", 3), c = bake_spec_resolve(&s, 1, "mario", 0);
    CHECK(!strcmp(a.motion, "win1") && a.frame == -1.0F && a.fov == 22.0F && a.yaw == 10.0F, "global and game: %s@%g fov %g yaw %g", a.motion,
          (double)a.frame, (double)a.fov, (double)a.yaw);
    CHECK(a.anchor == BAKE_ANCHOR_BODY && a.zoom == 1.5F && fabsf(a.off[0] - 0.1F) < 1e-6F && fabsf(a.off[1] + 0.2F) < 1e-6F, "fighter's crop");
    CHECK(a.ncostumes == 3 && a.costumes[2] == 5, "costumes");
    CHECK(!strcmp(b.motion, "wait") && b.frame == 0.0F && !strcmp(b.face, "win_2") && b.face_frame == 40.0F && b.zoom == 1.5F,
          "the costume's table over the fighter's, field by field");
    CHECK(!strcmp(c.motion, "win1") && c.yaw == 0.0F && c.anchor == BAKE_ANCHOR_FACE && c.zoom == 1.0F, "another game: the globals only");
    CHECK(bake_spec_resolve(&s, 1, "ace:raichu", 0).skip, "a quoted pack id");
    CHECK(!bake_spec_resolve(&s, 1, "raichu", 0).skip && !bake_spec_resolve(&s, 2, "ace:raichu", 0).skip, "a pack id is its own key, its game's");
    {   // a mod fighter's costume table (the pose studio's), beside a base fighter of the same name
        BakeSpecs m;
        CHECK(bake_specs_parse(&m, "[ssb64.wolf]\nyaw = 5\n[ssb64.\"remix:wolf\"]\nyaw = 20\n[ssb64.\"remix:wolf\".c2]\nyaw = 40\n", err, sizeof err) == 0,
              "parse: %s", err);
        CHECK(bake_spec_resolve(&m, 0, "wolf", 2).yaw == 5.0F && bake_spec_resolve(&m, 0, "remix:wolf", 0).yaw == 20.0F &&
                  bake_spec_resolve(&m, 0, "remix:wolf", 2).yaw == 40.0F,
              "base and pack ids apart, the pack's costume table over its fighter's");
    }
    CHECK(bake_spec_hash(&a) != bake_spec_hash(&b), "the hash follows the pose");
    BakeSpec a2 = a;
    a2.zoom = 3.0F, a2.off[0] = 0.4F, a2.anchor = BAKE_ANCHOR_FACE;
    CHECK(bake_spec_hash(&a) == bake_spec_hash(&a2), "the crop is the composite's: no re-bake");
    CHECK(bake_specs_parse(&s, "[global]\nwhat = 1\n", err, sizeof err) < 0 && strstr(err, "line 2"), "an unknown key: %s", err);
    CHECK(bake_specs_parse(&s, "[n64.mario]\npose = \"wait\"\n", err, sizeof err) < 0, "an unknown game");
    CHECK(bake_specs_parse(&s, "[global]\nanchor = \"feet\"\n", err, sizeof err) < 0, "a bad anchor");
    CHECK(bake_specs_parse(&s, "pose = \"wait\"\n", err, sizeof err) < 0, "a key outside a table");
    char motion[32];
    f32 fr;
    bake_pose_split("entry_l@12.5", motion, sizeof motion, &fr);
    CHECK(!strcmp(motion, "entry_l") && fr == 12.5F, "motion@frame");
    if (shipped) CHECK(bake_specs_load(&s, shipped, err, sizeof err) == 0 && s.n > 0, "the shipped file: %s", err);
}

// A made-up 16 x 16 portrait: a skin disc (region 1) over a shirt (region 2), an unlit dot (region 3), facing the camera.
#define W 16
static void make(BakePortrait *b, const SkTaxonomy *t)
{
    memset(b, 0, sizeof *b);
    b->game = 4, b->kind = 7, b->costume = 0, b->w = b->h = W, b->gain = 1.0F, b->dnear = 1.0F, b->dfar = 2.0F;
    snprintf(b->fighter, sizeof b->fighter, "test");
    b->albedo = calloc(W * W, 4), b->normal = calloc(W * W, 4), b->aux = calloc(W * W, 4);
    for (int y = 0; y < W; y++)
        for (int x = 0; x < W; x++) {
            u8 *A = b->albedo + (y * W + x) * 4, *N = b->normal + (y * W + x) * 4, *X = b->aux + (y * W + x) * 4;
            X[2] = X[3] = 0xFF;   // background depth
            if (x < 2 || x >= W - 2 || y < 2) continue;
            int r = y < 8 ? 1 : 2;
            if (x == 8 && y == 12) r = 3;
            const u8 skin[3] = { 230, 180, 150 }, shirt[3] = { 200, 40, 40 }, glow[3] = { 40, 220, 255 };
            memcpy(A, r == 1 ? skin : r == 2 ? shirt : glow, 3);
            A[3] = 255;
            N[0] = N[1] = 128, N[2] = 255, N[3] = 255;   // +z, open
            X[0] = (u8)r, X[1] = 0;
            u32 dz = 1000u + (u32)y;
            X[2] = (u8)(dz >> 8), X[3] = (u8)dz;
        }
    b->nreg = 3;
    b->reg = calloc(4, sizeof *b->reg), b->mean = calloc(4, sizeof *b->mean), b->count = calloc(4, sizeof *b->count), b->rflags = calloc(4, 1);
    const char *lab[4] = { NULL, "skin.skin", "clothing.top", "glow.emissive" };
    const u8 *col[4] = { NULL, (const u8[]){ 230, 180, 150 }, (const u8[]){ 200, 40, 40 }, (const u8[]){ 40, 220, 255 } };
    for (int r = 1; r <= 3; r++) {
        b->reg[r].label = sk_label_id(t, lab[r]);
        sk_srgb8_to_oklab(col[r], b->reg[r].lab);
        memcpy(b->mean[r], b->reg[r].lab, sizeof b->mean[r]);
        b->count[r] = 10;
        b->rflags[r] = bakeport_label_flags(t, b->reg[r].label);
    }
    b->head[0] = 2.0F / W, b->head[1] = 2.0F / W, b->head[2] = 14.0F / W, b->head[3] = 8.0F / W;
    b->body[0] = 2.0F / W, b->body[1] = 2.0F / W, b->body[2] = 14.0F / W, b->body[3] = 1.0F;
}

static void payload(const SkTaxonomy *t)
{
    BakePortrait b, r;
    make(&b, t);
    SmWriter w = { 0 }, w2 = { 0 };
    CHECK(bakeport_write(&b, &w), "write");
    CHECK(bakeport_read(&r, w.buf, w.len), "read back");
    CHECK(r.w == W && r.nreg == 3 && r.reg[1].label == b.reg[1].label && r.rflags[3] == b.rflags[3] && r.gain == 1.0F, "fields");
    CHECK(!memcmp(r.albedo, b.albedo, W * W * 4) && !memcmp(r.normal, b.normal, W * W * 4) && !memcmp(r.aux, b.aux, W * W * 4), "layers");
    BakePortrait hd;
    CHECK(bakeport_read_head(&hd, w.buf, w.len), "the header read alone");
    CHECK(hd.w == W && hd.nreg == 3 && hd.rflags && hd.rflags[3] == b.rflags[3] && hd.count[1] == b.count[1] && !hd.albedo && !hd.normal && !hd.aux,
          "the header's fields, no layers");
    bakeport_free(&hd);
    bakeport_write(&r, &w2);
    CHECK(w2.len == w.len && !memcmp(w2.buf, w.buf, w.len), "written again: the same bytes");
    w.buf[w.len / 2] ^= 0x5A;
    BakePortrait bad;
    bool ok = bakeport_read(&bad, w.buf, w.len);
    if (ok) bakeport_free(&bad);
    CHECK(bakeport_read(&bad, w.buf, 20) == false, "truncated: rejected");
    free(w.buf), free(w2.buf);
    bakeport_free(&r), bakeport_free(&b);
}

static void hue_of(const u8 *px, f32 *L, f32 *h, f32 *C)
{
    f32 lab[3];
    sk_srgb8_to_oklab(px, lab);
    *L = lab[0], *C = sk_chroma(lab[1], lab[2]), *h = sk_hue(lab[1], lab[2]);
}

static void composite(const SkTaxonomy *t)
{
    BakePortrait b;
    make(&b, t);
    u8 *o = malloc(W * W * 4), *o2 = malloc(W * W * 4);
    BakeLight l;
    bakeport_light_preset(&l, BAKE_LIGHT_STUDIO);
    bakeport_composite(&b, &l, NULL, o);
    CHECK(o[(0 * W + 0) * 4 + 3] == 0, "the background stays transparent");
    CHECK(o[(5 * W + 8) * 4 + 3] == 255, "coverage kept");
    f32 L0, h0, C0, L1, h1, C1;
    hue_of(o + (5 * W + 8) * 4, &L0, &h0, &C0);
    hue_of(b.albedo + (5 * W + 8) * 4, &L1, &h1, &C1);
    CHECK(fabsf(sk_hue_diff(h0, h1)) < 25.0F, "lit skin keeps its hue (%.0f against %.0f)", (double)h0, (double)h1);
    // the unlit region: its albedo through the exposure and shoulder only, whatever the light
    bakeport_light_preset(&l, BAKE_LIGHT_RIM);
    bakeport_composite(&b, &l, NULL, o2);
    CHECK(!memcmp(o + (12 * W + 8) * 4, o2 + (12 * W + 8) * 4, 3), "an unlit region ignores the light");
    CHECK(memcmp(o + (5 * W + 8) * 4, o2 + (5 * W + 8) * 4, 3), "a lit one doesn't");
    // the outline: the silhouette's edge darker than its inside under a light that has one
    bakeport_light_preset(&l, BAKE_LIGHT_FLAT);
    CHECK(bakeport_edge(&b, 2, 5) == 1.0F && bakeport_edge(&b, 8, 5) == 0.0F, "edges");
    bakeport_composite(&b, &l, NULL, o2);
    CHECK(o2[(5 * W + 2) * 4 + 0] < o2[(5 * W + 8) * 4 + 0], "the outline darkens the edge");
    // the second fill and the face's softening (look keys fill2, face): off by default, the arithmetic unchanged; on, the
    // second fill lights every lit region, the face's softening only the skin
    {
        BakeLight d;
        bakeport_light_preset(&d, BAKE_LIGHT_DEFAULT);
        CHECK(d.face == 0.0F && d.fill2_col[0] == 0.0F && d.fill2_col[1] == 0.0F && d.fill2_col[2] == 0.0F, "off by default");
        u8 *base = malloc(W * W * 4), *v = malloc(W * W * 4);
        bakeport_composite(&b, &d, NULL, base);
        BakeLight f = d;
        f.face = 1.0F;
        bakeport_composite(&b, &f, NULL, v);
        CHECK(memcmp(base + (5 * W + 8) * 4, v + (5 * W + 8) * 4, 3), "the face's softening changes the skin");
        CHECK(!memcmp(base + (10 * W + 8) * 4, v + (10 * W + 8) * 4, 4), "and leaves the shirt alone");
        f = d;
        f.fill2_col[0] = f.fill2_col[1] = f.fill2_col[2] = 0.5F;
        f.fill2_dir[0] = 0.0F, f.fill2_dir[1] = 0.0F, f.fill2_dir[2] = 1.0F;
        bakeport_composite(&b, &f, NULL, v);
        CHECK(v[(10 * W + 8) * 4 + 0] + v[(10 * W + 8) * 4 + 1] + v[(10 * W + 8) * 4 + 2] >
                  base[(10 * W + 8) * 4 + 0] + base[(10 * W + 8) * 4 + 1] + base[(10 * W + 8) * 4 + 2],
              "a second fill brightens the shirt");
        f32 box[5];
        bakeport_face_box(&b, box);
        CHECK(box[0] < 2.0F && box[1] < 2.0F && box[2] > 14.0F && box[3] > 8.0F && box[4] >= 1.0F, "the face's reach holds the head");
        free(base), free(v);
    }
    // the theme: skin forced blue, keeping its shading; the shirt untouched
    SkRule rule;
    const char *tg[1] = { "skin" };
    char err[128];
    CHECK(sk_rule_make(t, tg, 1, NULL, 0, "#2f6bff", "force", true, &rule, err, sizeof err), "rule: %s", err);
    f32 xf[4 * SK_XF];
    u32 n = bakeport_transforms(&b, &rule, 1, xf);
    CHECK(n == 1, "one region recoloured (%u)", n);
    bakeport_light_preset(&l, BAKE_LIGHT_STUDIO);
    bakeport_composite(&b, &l, xf, o2);
    f32 Lb, hb, Cb, Lt;
    hue_of(o2 + (5 * W + 8) * 4, &Lb, &hb, &Cb);
    f32 tlab[3];
    sk_parse_hex("#2f6bff", tlab);
    Lt = sk_hue(tlab[1], tlab[2]);
    CHECK(fabsf(sk_hue_diff(hb, Lt)) < 20.0F, "the skin turns the theme's blue (hue %.0f, target %.0f)", (double)hb, (double)Lt);
    CHECK(!memcmp(o + (10 * W + 8) * 4, o2 + (10 * W + 8) * 4, 4), "the shirt is left alone");
    // the cell: 45:43 in pixels, about the head
    BakeSpec s;
    memset(&s, 0, sizeof s);
    s.zoom = 1.0F;
    f32 cr[4];
    bakeport_cell_rect(&b, &s, cr);
    f32 aw = (cr[2] - cr[0]) * W, ah = (cr[3] - cr[1]) * W;
    CHECK(fabsf(aw / ah - 45.0F / 43.0F) < 1e-3F, "the cell's aspect %.4f", (double)(aw / ah));
    CHECK(fabsf((cr[0] + cr[2]) * 0.5F - 0.5F) < 1e-4F, "centred on the head");
    s.zoom = 2.0F;
    f32 cz[4];
    bakeport_cell_rect(&b, &s, cz);
    CHECK(fabsf((cz[3] - cz[1]) * 2.0F - (cr[3] - cr[1])) < 1e-4F, "zoom 2 halves the crop");
    s.zoom = 1.0F, s.crop_zoom = 2.0F, s.off[0] = 0.1F, s.crop_off[0] = -0.1F;   // the globals compose with the fighter's
    bakeport_cell_rect(&b, &s, cz);
    CHECK(fabsf((cz[3] - cz[1]) * 2.0F - (cr[3] - cr[1])) < 1e-4F && fabsf((cz[0] + cz[2]) - (cr[0] + cr[2])) < 1e-4F, "crop_zoom x zoom, crop_offset + offset");
    s.crop_zoom = 1.0F, s.off[0] = s.crop_off[0] = 0.0F;
    s.has_head = true, s.head[0] = 0.1F, s.head[1] = 0.1F, s.head[2] = 0.3F, s.head[3] = 0.3F;   // a head marked by hand
    bakeport_cell_rect(&b, &s, cz);
    CHECK(fabsf((cz[0] + cz[2]) * 0.5F - 0.2F) < 1e-4F, "centred on the marked head");
    s.has_head = false;
    s.anchor = BAKE_ANCHOR_BODY, s.zoom = 1.0F;
    bakeport_cell_rect(&b, &s, cz);
    CHECK(cz[1] <= b.body[1] && cz[3] >= b.body[3], "the body anchor holds the silhouette");
    free(o), free(o2);
    bakeport_free(&b);
}

// The hexagon's frame: the square holds the hexagon whatever its turn and stretch, and a camera's projection widened
// for it puts the posed box at the fill and rise the hexagon gave the fighter before, for the automatic camera and a
// close one alike (a close one keeps what it showed at its size).
static void frame(void)
{
    for (int t = 0; t < 36; t++) {
        f32 v[12], fr[3], rot = (f32)t * 0.1745F, sx = 1.0F + 0.05F * (f32)(t % 4), sy = 1.0F - 0.03F * (f32)(t % 3);
        for (int k = 0; k < 6; k++) v[2 * k] = 100.0F + 40.0F * sx * cosf(rot + (f32)k * 1.0472F), v[2 * k + 1] = 50.0F + 40.0F * sy * sinf(rot + (f32)k * 1.0472F);
        bake_frame_square(v, 6, 100.0F, 50.0F, fr);
        for (int k = 0; k < 6; k++)
            CHECK(v[2 * k] >= fr[0] - 1e-3F && v[2 * k] <= fr[0] + fr[2] + 1e-3F && v[2 * k + 1] >= fr[1] - 1e-3F && v[2 * k + 1] <= fr[1] + fr[2] + 1e-3F,
                  "turn %d: the hexagon's corner %d inside its frame", t, k);
        CHECK(fabsf(fr[0] + fr[2] * 0.5F - 100.0F) < 1e-3F && fabsf(fr[1] + fr[2] * 0.5F - 50.0F) < 1e-3F, "the frame about the hexagon's centre");
    }
    const f32 mn[3] = { -4.0F, 0.0F, -2.0F }, mx[3] = { 4.0F, 16.0F, 2.0F };
    for (int c = 0; c < 3; c++) {
        f32 cam[6], view[16], proj[16];
        if (c == 0) bake_camera_auto(mn, mx, 20.0F, cam);
        else cam[0] = 0.0F, cam[1] = 10.0F, cam[2] = 0.0F, cam[3] = c == 1 ? 25.0F : -40.0F, cam[4] = 8.0F, cam[5] = c == 1 ? 90.0F : 25.0F;
        bake_camera_matrices(cam, 20.0F, mn, mx, view, proj);
        // what the camera showed: the box's corners clamped to its square (the close camera, c == 2, cuts the legs off)
        f32 lo0[2] = { 1e30F, 1e30F }, hi0[2] = { -1e30F, -1e30F }, lo[2] = { 1e30F, 1e30F }, hi[2] = { -1e30F, -1e30F };
        f32 P2[16];
        memcpy(P2, proj, sizeof P2);
        bake_frame_projection(view, P2, mn, mx);
        for (int k = 0; k < 8; k++) {
            f32 p[3] = { (k & 1) ? mx[0] : mn[0], (k & 2) ? mx[1] : mn[1], (k & 4) ? mx[2] : mn[2] }, e[4], q[4], q2[4];
            for (int i = 0; i < 4; i++) e[i] = view[i] * p[0] + view[4 + i] * p[1] + view[8 + i] * p[2] + view[12 + i];
            for (int i = 0; i < 4; i++) q[i] = proj[i] * e[0] + proj[4 + i] * e[1] + proj[8 + i] * e[2] + proj[12 + i] * e[3];
            for (int i = 0; i < 4; i++) q2[i] = P2[i] * e[0] + P2[4 + i] * e[1] + P2[8 + i] * e[2] + P2[12 + i] * e[3];
            for (int i = 0; i < 2; i++) {
                f32 n0 = fmaxf(-1.0F, fminf(1.0F, q[i] / q[3])), n1 = q2[i] / q2[3];
                lo0[i] = fminf(lo0[i], n0), hi0[i] = fmaxf(hi0[i], n0);
                lo[i] = fminf(lo[i], n1), hi[i] = fmaxf(hi[i], n1);
            }
            CHECK(fabsf(q2[2] - q[2]) < 1e-4F * fabsf(q[2]) + 1e-5F && q2[3] == q[3], "depth untouched");
        }
        f32 a = fminf(BAKE_FRAME_FILL_H / (hi0[1] - lo0[1]), BAKE_FRAME_FILL_W / (hi0[0] - lo0[0]));
        f32 cy = (lo0[1] + hi0[1]) * 0.5F;   // where the shown part's middle lands
        f32 ny = a * (cy - cy) + BAKE_FRAME_RISE;
        CHECK(fabsf((hi0[1] - lo0[1]) * a - fminf(BAKE_FRAME_FILL_H, (hi0[1] - lo0[1]) * BAKE_FRAME_FILL_W / (hi0[0] - lo0[0]))) < 1e-3F,
              "camera %d: the shown box fills the frame as before", c);
        if (c < 2) {   // (the whole box shown: its projection is the fill exactly)
            CHECK(fabsf((hi[1] - lo[1]) - (hi0[1] - lo0[1]) * a) < 2e-3F, "camera %d: the box's height %.3f", c, (double)(hi[1] - lo[1]));
            CHECK(fabsf((lo[1] + hi[1]) * 0.5F - ny) < 2e-3F && fabsf((lo[0] + hi[0]) * 0.5F) < 2e-3F, "camera %d: centred, risen", c);
            CHECK(hi[1] - lo[1] <= BAKE_FRAME_FILL_H + 1e-3F && hi[0] - lo[0] <= BAKE_FRAME_FILL_W + 1e-3F, "camera %d: inside the fill", c);
        }
    }
}

// The default light's tone: linear below the knee, a shoulder above it that keeps the hue and saturation (the colour
// scaled as a whole), the grade's saturation about the luminance; the prototype's presets untouched by a game grade.
static void tone(void)
{
    BakeLight l;
    bakeport_light_preset(&l, BAKE_LIGHT_DEFAULT);
    CHECK(l.knee > 0.0F && l.knee < 1.0F, "the default light has a knee");
    l.sat = 1.0F;
    f32 c[3] = { 0.30F, 0.10F, 0.05F };
    bakeport_tone(&l, c);
    CHECK(fabsf(c[0] - 0.30F) < 1e-6F && fabsf(c[1] - 0.10F) < 1e-6F, "below the knee: unchanged");
    f32 h[3] = { 3.0F, 1.0F, 0.5F };
    bakeport_tone(&l, h);
    CHECK(h[0] <= 1.0F && h[0] > l.knee, "a bright red lands under white (%.3f)", (double)h[0]);
    CHECK(fabsf(h[1] / h[0] - 1.0F / 3.0F) < 1e-4F && fabsf(h[2] / h[0] - 0.5F / 3.0F) < 1e-4F, "its channels' ratios kept");
    l.sat = 1.5F;
    f32 s[3] = { 0.4F, 0.2F, 0.1F };
    bakeport_tone(&l, s);
    f32 Y = 0.2126F * 0.4F + 0.7152F * 0.2F + 0.0722F * 0.1F;
    CHECK(fabsf(0.2126F * s[0] + 0.7152F * s[1] + 0.0722F * s[2] - Y) < 1e-5F && s[0] - s[2] > 0.3F * 1.4F, "saturation about the luminance");
    BakeLight a, b;
    bakeport_light_preset(&a, BAKE_LIGHT_STUDIO);
    b = a;
    bakeport_light_game(&b, 4);
    CHECK(!memcmp(&a, &b, sizeof a), "a prototype preset ignores the game's grade");
}

// The edge expansion's top edge (bake_expand_geom) holds still while the select screen's wave turns a cell (up to 0.25 rad either way),
// on level rows (0 degrees: a vertex at the top, two edges tied) and on 10-degree ones: the same edge every turn, so no flicker.
static void expand_top(void)
{
    const f32 amt[6] = { 0.3F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F };
    for (s32 base = 0; base <= 10; base += 10) {
        s32 first = -1;
        for (s32 i = -25; i <= 25; i++) {
            const f32 rot = (f32)base * 3.14159265F / 180.0F + (f32)i * 0.01F, cr = cosf(rot), sr = sinf(rot);
            f32 vtx[6][2];
            for (s32 k = 0; k < 6; k++) {
                const f32 a = 3.14159265F / 6.0F + (f32)k * 3.14159265F / 3.0F, lx = 0.9F * 0.935F * cosf(a), ly = 0.9F * 1.069F * sinf(a);
                vtx[k][0] = lx * cr - ly * sr, vtx[k][1] = lx * sr + ly * cr;
            }
            BakeExpand ex;
            bake_expand_geom(vtx, amt, 1.62F, &ex);
            if (first < 0) first = ex.edge[0];
            CHECK(ex.edge[0] == first, "the expansion's top edge on %d-degree rows turned %+.2f rad: edge %d, not %d", (int)base, (double)(i * 0.01F), (int)ex.edge[0], (int)first);
        }
    }
}

// The pop-out (bakeport_popout): the made-up portrait with a bone layer, a root (the body) and its child "Head" with a child "Hat":
// rows 2..7 skinned to Head (slot 1), 8..15 to the root (slot 2), row 8 a blend of the two (slot 3, a quarter on Head). The spec's
// keys parse and write back; the bone layer round-trips (and a bake without it reads as before); the mask takes the head's rows,
// none of the body's, feathered across the boundary; regions force pixels in and out; the window grows to the mask's rect.
static void make_bones(BakePortrait *b)
{
    b->nbone = 3;
    b->bone = calloc(3, sizeof *b->bone);
    snprintf(b->bone[0].name, sizeof b->bone[0].name, "Root"), b->bone[0].parent = -1;
    snprintf(b->bone[1].name, sizeof b->bone[1].name, "Head"), b->bone[1].parent = 0;
    snprintf(b->bone[2].name, sizeof b->bone[2].name, "Hat"), b->bone[2].parent = 1;
    b->nslot = 4;
    b->slot = calloc(4, sizeof *b->slot);
    b->slot[1].joint[0] = 2, b->slot[1].weight[0] = 255;                                     // (the hat: under Head)
    b->slot[2].joint[0] = 0, b->slot[2].weight[0] = 255;
    b->slot[3].joint[0] = 0, b->slot[3].weight[0] = 191, b->slot[3].joint[1] = 1, b->slot[3].weight[1] = 64;
    b->bone_px = calloc(W * W, sizeof *b->bone_px);
    for (int y = 0; y < W; y++)
        for (int x = 0; x < W; x++)
            if (b->albedo[(y * W + x) * 4 + 3]) b->bone_px[y * W + x] = (u16)(y < 8 ? 1 : y == 8 ? 3 : 2);
}

// A group's bodies (bakeport.h `bodies`): three numbers an entry or five (z, yaw), parsed, resolved, written back and in the bake's key.
static void bodies(void)
{
    BakeSpecs s;
    char err[160], buf[512];
    CHECK(bake_specs_parse(&s, "[melee.ice_climbers]\nbodies = [-0.1, 0.0, 1.0]\n[ultimate.pyra]\nbodies = [0.3, 0.05, 0.9, -0.2, 15]\n", err, sizeof err) == 0,
          "bodies: %s", err);
    BakeSpec m = bake_spec_resolve(&s, 1, "ice_climbers", 0), u = bake_spec_resolve(&s, 4, "pyra", 0), d = bake_spec_resolve(&s, 4, "pyra", 1);
    CHECK(m.nbody == 1 && m.body[0][0] == -0.1F && m.body[0][3] == 0.0F && m.body[0][4] == 0.0F, "three numbers: z and yaw 0");
    CHECK(u.nbody == 1 && u.body[0][2] == 0.9F && u.body[0][3] == -0.2F && u.body[0][4] == 15.0F, "five numbers: z and yaw");
    CHECK(bake_spec_table_text(&s.t[1], buf, sizeof buf) > 0 && strstr(buf, "bodies = [0.3, 0.05, 0.9, -0.2, 15]"), "written back: %s", buf);
    CHECK(bake_spec_table_text(&s.t[0], buf, sizeof buf) > 0 && strstr(buf, "bodies = [-0.1, 0, 1, 0, 0]"), "written as five, the file's form: %s", buf);
    d.body[0][4] = 0.0F;
    CHECK(bake_spec_hash(&u) != bake_spec_hash(&d), "a body's yaw reaches the bake's key");
    CHECK(bake_specs_parse(&s, "[ultimate.pyra]\nbodies = [1, 2, 3, 4]\n", err, sizeof err) < 0, "four numbers are no entry");
}

// An expansion cleared to nothing: the pose studio writes "expand = []", which must read back (a working spec it refused failed every re-bake)
static void expand_empty(void)
{
    BakeSpecs s;
    char err[160], buf[512];
    CHECK(bake_specs_parse(&s, "[ultimate]\nexpand = [0, 0.3]\n[ultimate.pyra]\nexpand = []\n", err, sizeof err) == 0, "expand = []: %s", err);
    const BakeSpec u = bake_spec_resolve(&s, 4, "pyra", 0), w = bake_spec_resolve(&s, 4, "wario", 0);
    CHECK(u.expand[0] == 0.0F && w.expand[0] == 0.3F, "the empty list overrides the game's expansion (%g, %g)", (double)u.expand[0], (double)w.expand[0]);
    CHECK(bake_spec_table_text(&s.t[1], buf, sizeof buf) > 0 && strstr(buf, "expand = []"), "written back: %s", buf);
    CHECK(bake_specs_parse(&s, buf, err, sizeof err) == 0, "its own text reads back: %s", err);
}

// A fighter's props (bakeport.h `props`): "article key=value ..." strings, parsed, resolved, written back, in the bake's key, malformed ones refused.
static void props(void)
{
    BakeSpecs s;
    char err[160], buf[512];
    CHECK(bake_specs_parse(&s, "[ultimate.wario]\nprops = [\"wariobike x=0.5 z=-0.4 yaw=150 scale=0.75\", \"r motion=wait frame=3\"]\n", err, sizeof err) == 0,
          "props: %s", err);
    BakeSpec a = bake_spec_resolve(&s, 4, "wario", 0), b = bake_spec_resolve(&s, 4, "wario", 0), n = bake_spec_resolve(&s, 4, "mario", 0);
    CHECK(a.nprop == 2 && !strcmp(a.prop[0].art, "wariobike") && a.prop[0].pos[0] == 0.5F && a.prop[0].pos[2] == -0.4F && a.prop[0].yaw == 150.0F &&
              a.prop[0].scale == 0.75F, "first prop");
    CHECK(!strcmp(a.prop[1].art, "r") && a.prop[1].scale == 1.0F && !strcmp(a.prop[1].motion, "wait") && a.prop[1].frame == 3.0F, "second prop's defaults");
    CHECK(n.nprop == 0, "another fighter has none");
    CHECK(bake_spec_table_text(&s.t[0], buf, sizeof buf) > 0 && strstr(buf, "props = [\"wariobike x=0.5 z=-0.4 yaw=150 scale=0.75\", \"r motion=wait frame=3\"]"),
          "written back: %s", buf);
    CHECK(bake_spec_hash(&a) == bake_spec_hash(&b), "same props, same key");
    b.prop[0].pos[0] = 0.6F;
    CHECK(bake_spec_hash(&a) != bake_spec_hash(&b), "a prop's place reaches the bake's key");
    CHECK(bake_spec_hash(&n) == bake_spec_hash(&n) && bake_spec_hash(&a) != bake_spec_hash(&n), "a fighter without props keeps its key apart");
    CHECK(bake_specs_parse(&s, "[ultimate.wario]\nprops = [\"wariobike x=oops\"]\n", err, sizeof err) < 0, "a bad number is refused");
    CHECK(bake_specs_parse(&s, "[ultimate.wario]\nprops = [\"a\", \"b\", \"c\", \"d\", \"e\"]\n", err, sizeof err) < 0, "more than BAKE_PROPS are refused");
}

static void popout(const SkTaxonomy *t)
{
    BakeSpecs s;
    char err[160], buf[512];
    CHECK(bake_specs_parse(&s, "[melee.bowser]\npopout = [\"Head\", \"NeckN\"]\npopout_add = [\"hair\"]\npopout_remove = [\"mark.*\"]\n"
                                "[melee.bowser.c2]\npopout = []\n", err, sizeof err) == 0, "popout keys: %s", err);
    BakeSpec a = bake_spec_resolve(&s, 1, "bowser", 0), c2 = bake_spec_resolve(&s, 1, "bowser", 2);
    CHECK(a.npop == 2 && !strcmp(a.pop[1], "NeckN") && a.npop_add == 1 && !strcmp(a.pop_add[0], "hair") && a.npop_rem == 1, "resolved");
    CHECK(bake_spec_has_popout(&a) && c2.npop == 0 && c2.npop_add == 1, "a costume's [] clears the bones, the regions inherited");
    CHECK(bake_spec_table_text(&s.t[0], buf, sizeof buf) > 0 && strstr(buf, "popout = [\"Head\", \"NeckN\"]") && strstr(buf, "popout_remove = [\"mark.*\"]"),
          "written back: %s", buf);
    CHECK(bake_specs_parse(&s, "[global]\npopout = [\"a\", \"b\", \"c\", \"d\", \"e\", \"f\", \"g\"]\n", err, sizeof err) < 0, "too many bones");
    CHECK(bake_spec_hash(&a) == bake_spec_hash(&c2), "the pop-out is the composite's: no re-bake");
    // the layer's round trip; a bake without it
    BakePortrait b, r, old;
    make(&b, t);
    SmWriter w0 = { 0 }, w = { 0 };
    CHECK(bakeport_write(&b, &w0) && bakeport_read(&old, w0.buf, w0.len) && !old.bone_px && !old.nslot, "a bake without the bone layer");
    make_bones(&b);
    CHECK(bakeport_write(&b, &w) && w.len > w0.len && bakeport_read(&r, w.buf, w.len), "with it");
    CHECK(r.nbone == 3 && r.nslot == 4 && r.bone[2].parent == 1 && !strcmp(r.bone[1].name, "Head") && r.slot[3].weight[1] == 64 &&
          !memcmp(r.bone_px, b.bone_px, W * W * 2), "the bone layer read back");
    // the mask: Head's subtree (the hat's rows), not the body's
    BakeSpec sp;
    memset(&sp, 0, sizeof sp);
    sp.npop = 1;
    snprintf(sp.pop[0], sizeof sp.pop[0], "Head");
    u8 m[W * W];
    f32 rect[4];
    CHECK(bakeport_popout(&r, &sp, t, m, rect), "a mask");
    CHECK(m[4 * W + 8] > 240 && m[14 * W + 8] < 10 && m[0] == 0, "the head in, the body out, the background out: %d %d", m[4 * W + 8], m[14 * W + 8]);
    CHECK(m[7 * W + 8] > 20 && m[7 * W + 8] < 250, "feathered at the boundary: %d", m[7 * W + 8]);
    CHECK(fabsf(rect[1] - 2.0F / W) < 1e-6F && rect[3] > 7.0F / W && rect[3] < 12.0F / W, "its rect: %g .. %g", (double)rect[1], (double)rect[3]);
    snprintf(sp.pop[0], sizeof sp.pop[0], "Hat");
    CHECK(bakeport_popout(&r, &sp, t, m, rect) && m[4 * W + 8] > 240, "a leaf takes its own slots");
    snprintf(sp.pop[0], sizeof sp.pop[0], "Tail");
    CHECK(!bakeport_popout(&r, &sp, t, m, rect), "a name the model lacks: none");
    sp.npop = 0, sp.npop_add = 1;   // a region alone: the shirt (region 2), its unlit dot not
    snprintf(sp.pop_add[0], sizeof sp.pop_add[0], "clothing");
    CHECK(bakeport_popout(&r, &sp, t, m, rect) && m[14 * W + 4] > 240 && m[4 * W + 8] < 10, "a region's group added: %d %d", m[14 * W + 4], m[4 * W + 8]);
    sp.npop = 1, sp.npop_add = 0, sp.npop_rem = 1;
    snprintf(sp.pop[0], sizeof sp.pop[0], "Root");
    snprintf(sp.pop_rem[0], sizeof sp.pop_rem[0], "skin.*");
    CHECK(bakeport_popout(&r, &sp, t, m, rect) && m[4 * W + 8] < 10 && m[14 * W + 4] > 240, "a region taken out of the root's whole body");
    // the window: the crop grown up to the mask's top, its aspect kept, the crop inside
    const f32 crop[4] = { 0.3F, 0.4F, 0.7F, 0.8F }, pop[4] = { 0.4F, 0.2F, 0.6F, 0.5F };
    f32 win[4];
    bake_pop_window(crop, pop, win);
    CHECK(win[1] <= 0.2F + 1e-5F && win[0] <= crop[0] && win[2] >= crop[2] && win[3] >= crop[3] &&
          fabsf((win[2] - win[0]) / (win[3] - win[1]) - 1.0F) < 1e-4F, "the window: %g %g %g %g", (double)win[0], (double)win[1], (double)win[2], (double)win[3]);
    const f32 far[4] = { 0.4F, 0.0F, 0.6F, 0.1F };
    bake_pop_window(crop, far, win);
    CHECK(win[1] >= crop[1] - BAKE_POP_GROW * 0.4F - 1e-5F, "grown at most BAKE_POP_GROW crops: %g", (double)win[1]);
    f32 hex[12];
    bake_cell_hex(crop, 1.0F, 1.0F, 0.0F, hex);
    CHECK(hex[0] > 0.5F && hex[0] < 0.7F && hex[3] > 0.5F && hex[3] <= 0.8F, "the cell's hexagon in the crop");
    free(w0.buf), free(w.buf);
    bakeport_free(&b), bakeport_free(&r), bakeport_free(&old);
}

// The level layout's own framing (flat_zoom, flat_offset): parsed, resolved as a fighter's own (a costume's overriding, the defaults 1
// and 0), written back, compared, and apart from the crop's own keys.
static void flat_framing(void)
{
    BakeSpecs s;
    char err[160], buf[1024];
    CHECK(bake_specs_parse(&s, "[melee.bowser]\nzoom = 1.2\nflat_offset = [0.05, 0.2]\nflat_zoom = 0.8\n[melee.bowser.c1]\nflat_offset = [0, -0.1]\n", err,
                           sizeof err) == 0, "flat keys: %s", err);
    const BakeSpec a = bake_spec_resolve(&s, 1, "bowser", 0), c1 = bake_spec_resolve(&s, 1, "bowser", 1), m = bake_spec_resolve(&s, 1, "mario", 0);
    CHECK(fabsf(a.flat_zoom - 0.8F) < 1e-6F && fabsf(a.flat_off[0] - 0.05F) < 1e-6F && fabsf(a.flat_off[1] - 0.2F) < 1e-6F && a.zoom == 1.2F &&
          a.crop_zoom == 1.0F && a.off[0] == 0.0F, "the fighter's flat framing, the crop untouched");
    CHECK(fabsf(c1.flat_off[1] + 0.1F) < 1e-6F && fabsf(c1.flat_zoom - 0.8F) < 1e-6F, "a costume's flat_offset overrides, its zoom inherited");
    CHECK(m.flat_zoom == 1.0F && m.flat_off[0] == 0.0F && m.flat_off[1] == 0.0F, "the defaults: none");
    CHECK(bake_spec_table_text(&s.t[0], buf, sizeof buf) > 0 && strstr(buf, "flat_zoom = 0.8") && strstr(buf, "flat_offset = [0.05, 0.2]"), "written: %s", buf);
    BakeSpecTable t2 = s.t[0];
    CHECK(bake_spec_table_equal(&s.t[0], &t2), "the same table");
    t2.s.flat_off[1] = 0.3F;
    CHECK(!bake_spec_table_equal(&s.t[0], &t2), "a moved flat_offset differs");
    BakeSpec a2 = a;
    a2.flat_zoom = 0.5F, a2.flat_off[0] = 0.4F;
    CHECK(bake_spec_hash(&a) == bake_spec_hash(&a2), "the flat framing is composite-time: no re-bake");
}

// The pop-out's pieces (bake_pop_pieces): with the polygon they tile the rect, no gap and no overlap (their areas sum to the rect's),
// neighbours share their points bit for bit, each piece is convex, and keep drops the pieces off what the pop-out covers.
static f32 poly_area2(const f32 *p, s32 n)
{
    f32 a = 0.0F;
    for (s32 k = 0; k < n; k++) a += p[2 * k] * p[2 * ((k + 1) % n) + 1] - p[2 * ((k + 1) % n)] * p[2 * k + 1];
    return a;
}

static void pop_pieces(void)
{
    enum { N = 24 };
    f32 hex[2 * N], pts[N * 2 * BAKE_POP_PIECE_PTS];
    s32 np[N];
    for (int rev = 0; rev < 2; rev++)
        for (int sub = 1; sub <= 4; sub *= 4) {   // a plain hexagon and one with each edge cut in four (the lens's), both windings
            const s32 n = 6 * sub;
            for (s32 k = 0; k < n; k++) {   // a tilted, stretched hexagon off the rect's middle
                const s32 e = k / sub, j = rev ? n - 1 - k : k;
                const f32 t = (f32)(k % sub) / (f32)sub, a0 = 0.17F + (f32)e * 1.0471976F, a1 = a0 + 1.0471976F;
                const f32 x0 = 40.0F * cosf(a0) * 0.9F, y0 = 40.0F * sinf(a0) * 1.1F, x1 = 40.0F * cosf(a1) * 0.9F, y1 = 40.0F * sinf(a1) * 1.1F;
                hex[2 * j] = 103.0F + x0 + (x1 - x0) * t, hex[2 * j + 1] = 97.0F + y0 + (y1 - y0) * t;
            }
            const f32 rect[4] = { 40.0F, 30.0F, 170.0F, 180.0F };
            const s32 m = bake_pop_pieces(hex, n, rect, NULL, pts, np, N);
            CHECK(m == n, "a piece per edge (%d of %d)", (int)m, (int)n);
            f32 sum = fabsf(poly_area2(hex, n));
            bool convex = true, shared = true;
            for (s32 k = 0; k < m; k++) {
                const f32 *q = pts + 2 * BAKE_POP_PIECE_PTS * k;
                sum += fabsf(poly_area2(q, np[k]));
                f32 sg = 0.0F;
                for (s32 i = 0; i < np[k]; i++) {
                    const f32 *A = q + 2 * i, *B = q + 2 * ((i + 1) % np[k]), *C = q + 2 * ((i + 2) % np[k]);
                    const f32 cr = (B[0] - A[0]) * (C[1] - B[1]) - (B[1] - A[1]) * (C[0] - B[0]);
                    if (fabsf(cr) < 1e-3F) continue;
                    if (sg == 0.0F) sg = cr;
                    else if ((cr > 0.0F) != (sg > 0.0F)) convex = false;
                }
                const f32 *nx = pts + 2 * BAKE_POP_PIECE_PTS * ((k + 1) % m);   // piece k's last two points are piece k + 1's first two
                shared &= q[2 * (np[k] - 1)] == nx[0] && q[2 * (np[k] - 1) + 1] == nx[1] && q[2 * (np[k] - 2)] == nx[2] && q[2 * (np[k] - 2) + 1] == nx[3];
            }
            const f32 ra = 2.0F * (rect[2] - rect[0] + 2.0F) * (rect[3] - rect[1] + 2.0F);   // (grown a unit each way)
            CHECK(fabsf(sum - ra) < 1e-3F * ra, "the pieces and the polygon tile the rect (%g of %g)", (double)sum, (double)ra);
            CHECK(convex, "every piece convex (sub %d, rev %d)", sub, rev);
            CHECK(shared, "neighbours share their ray's points exactly (sub %d, rev %d)", sub, rev);
            const f32 keep[4] = { 70.0F, 30.0F, 140.0F, 50.0F };   // (what pops out over the top)
            const s32 mk = bake_pop_pieces(hex, n, rect, keep, pts, np, N);
            CHECK(mk > 0 && mk < n, "keep: only the pieces over the pop-out (%d of %d)", (int)mk, (int)n);
        }
    const f32 tiny[6] = { 0.0F, 0.0F, 1.0F, 0.0F, 2.0F, 0.0F }, rect[4] = { -5.0F, -5.0F, 5.0F, 5.0F };
    CHECK(bake_pop_pieces(tiny, 3, rect, NULL, pts, np, N) == 0, "a degenerate polygon: none");
}

// The player's frame (bake_player_frame, FRONTEND §3.13 "The wings' standing fighters"): the keys (player_zoom, player_offset, draw_top,
// draw_left, draw_right) parse, resolve, write back and stay out of the bake's key; the frame puts the body's axis on the frame's middle
// and the feet on BAKE_PLAYER_FEET whatever juts out sideways, sizes by the feet to the head, falls back from a head rect that is not
// at the top, and the feet's middle reads the bottom band of the coverage.
static void player_frame(void)
{
    BakeSpecs s;
    char err[160], buf[1024];
    CHECK(bake_specs_parse(&s, "[melee.falco]\nplayer_zoom = 0.9\nplayer_offset = [0.02, -0.03]\ndraw_top = 0.1\n[melee.falco.c1]\ndraw_left = 0.25\n", err,
                           sizeof err) == 0, "player keys: %s", err);
    const BakeSpec a = bake_spec_resolve(&s, 1, "falco", 0), c1 = bake_spec_resolve(&s, 1, "falco", 1), m = bake_spec_resolve(&s, 1, "mario", 0);
    CHECK(fabsf(a.player_zoom - 0.9F) < 1e-6F && fabsf(a.player_off[1] + 0.03F) < 1e-6F && a.has_limit[BAKE_LIMIT_TOP] &&
              fabsf(a.limit[BAKE_LIMIT_TOP] - 0.1F) < 1e-6F && !a.has_limit[BAKE_LIMIT_LEFT] && !a.has_limit[BAKE_LIMIT_RIGHT],
          "the fighter's nudge and ceiling");
    CHECK(c1.has_limit[BAKE_LIMIT_LEFT] && c1.has_limit[BAKE_LIMIT_TOP], "a costume's left limit, the ceiling inherited");
    CHECK(m.player_zoom == 1.0F && m.player_off[0] == 0.0F && !m.has_limit[0] && !m.has_limit[1] && !m.has_limit[2], "the defaults: none");
    CHECK(bake_spec_table_text(&s.t[0], buf, sizeof buf) > 0 && strstr(buf, "player_zoom = 0.9") && strstr(buf, "player_offset = [0.02, -0.03]") &&
              strstr(buf, "draw_top = 0.1"),
          "written: %s", buf);
    BakeSpecTable t2 = s.t[0];
    t2.s.limit[BAKE_LIMIT_TOP] = 0.3F;
    CHECK(!bake_spec_table_equal(&s.t[0], &t2), "a moved ceiling differs");
    BakeSpec a2 = a;
    a2.player_zoom = 2.0F, a2.limit[0] = 0.7F;
    CHECK(bake_spec_hash(&a) == bake_spec_hash(&a2), "the player's frame is draw-time: no re-bake");
    // a standing figure with an arm out to the right: its box's middle is off the body, the axis is not
    const f32 body[4] = { 0.30F, 0.15F, 0.80F, 0.73F }, head[4] = { 0.40F, 0.16F, 0.50F, 0.26F };
    f32 pf[3];
    bake_player_frame(body, head, 0.44F, NULL, pf);
    CHECK(fabsf(pf[0] + pf[2] * 0.445F - 0.5F) < 1e-5F, "the axis (head 0.45, feet 0.44) on the frame's middle: %g", (double)(pf[0] + pf[2] * 0.445F));
    CHECK(fabsf(pf[1] + pf[2] * 0.73F - BAKE_PLAYER_FEET) < 1e-5F, "the feet on the line");
    CHECK(fabsf(pf[2] - BAKE_PLAYER_HEIGHT / (0.73F - 0.16F)) < 1e-5F, "feet to the head's top sized: %g", (double)pf[2]);
    const f32 low[4] = { 0.40F, 0.40F, 0.50F, 0.50F };   // (a head rect well under the top: the silhouette's top)
    bake_player_frame(body, low, -1.0F, NULL, pf);
    CHECK(fabsf(pf[2] - BAKE_PLAYER_HEIGHT / (0.73F - 0.15F)) < 1e-5F, "a head rect far under the top is not the top");
    BakeSpec n = m;
    n.player_zoom = 1.5F, n.player_off[0] = 0.1F;
    f32 pz[3];
    bake_player_frame(body, head, 0.44F, NULL, pf);
    bake_player_frame(body, head, 0.44F, &n, pz);
    CHECK(fabsf(pz[2] - 1.5F * pf[2]) < 1e-5F && fabsf(pz[1] + pz[2] * 0.73F - BAKE_PLAYER_FEET) < 1e-5F &&
              fabsf(pz[0] + pz[2] * 0.445F - 0.6F) < 1e-5F, "player_zoom about the feet, player_offset after it");
    CHECK(fabsf(bake_body_axis(body, NULL, -1.0F) - 0.55F) < 1e-6F, "neither: the silhouette's middle");
    // the feet's middle: two feet at x 10..19 and 30..39 of a 64 x 64 bake (the bottom rows), an arm far right higher up
    BakePortrait b;
    memset(&b, 0, sizeof b);
    b.w = b.h = 64;
    b.albedo = calloc(64 * 64, 4);
    for (int y = 60; y < 64; y++)
        for (int x = 10; x < 40; x++)
            if (x < 20 || x >= 30) b.albedo[(y * 64 + x) * 4 + 3] = 255;
    for (int y = 10; y < 20; y++)
        for (int x = 10; x < 63; x++) b.albedo[(y * 64 + x) * 4 + 3] = 255;
    b.body[0] = 10.0F / 64.0F, b.body[1] = 10.0F / 64.0F, b.body[2] = 63.0F / 64.0F, b.body[3] = 1.0F;
    CHECK(fabsf(bakeport_feet_x(&b) - 25.0F / 64.0F) < 1e-4F, "the feet's middle: %g", (double)bakeport_feet_x(&b) * 64.0);
    free(b.albedo);
}

// No game open (Smash 4 given as a folder, before the folder had an identity): no key, and the key left all zero, never
// what the caller's variable held (portraitbake's bake queue read a garbage key's item and crashed).
static void no_key(void)
{
    BakeSpec sp;
    memset(&sp, 0, sizeof sp);
    snprintf(sp.motion, sizeof sp.motion, "win1");
    for (s32 g = 0; g <= 5; g++) {
        SmCacheKey k;
        memset(&k, 0xA5, sizeof k);
        char item[48] = "stale";
        CHECK(!bakeport_key(g, 3, 0, &sp, 1152u, BAKE_SS, item, sizeof item, &k), "game %d: a key without the game open", (int)g);
        CHECK(!k.game && !k.kind && !k.item && !k.source && !k.version && !item[0], "game %d: the failed key is cleared", (int)g);
        memset(&k, 0xA5, sizeof k);
        CHECK(!bakeport_variant_key(g, 3, 0, &sp, 1152u, BAKE_SS, "theme", 7u, item, sizeof item, &k) && !k.item && !k.source,
              "game %d: the variant's failed key is cleared", (int)g);
        memset(&k, 0xA5, sizeof k);
        CHECK(!bakeport_rel_key(g, 3, 0, &sp, item, sizeof item, &k) && !k.item && !k.source, "game %d: the rel bake's failed key is cleared", (int)g);
    }
    SmCacheKey k;
    memset(&k, 0xA5, sizeof k);
    char item[48];
    CHECK(!bakeport_key_source(0, 3, 3, 0, &sp, 1152u, BAKE_SS, item, sizeof item, &k) && !k.item, "source 0: no key, cleared");
    CHECK(bakeport_key_source(0x1234u, 3, 3, 0, &sp, 1152u, BAKE_SS, item, sizeof item, &k) && k.item == item && k.source,
          "a source: a key");
}

int main(int argc, char **argv)
{
    const SkTaxonomy *t = sk_taxonomy();
    CHECK(t != NULL, "the label taxonomy (data/skins/labels.toml)");
    if (!t) return 1;
    specs(argc > 1 ? argv[1] : NULL);
    payload(t);
    composite(t);
    tone();
    frame();
    expand_top();
    expand_empty();
    bodies();
    props();
    popout(t);
    flat_framing();
    player_frame();
    pop_pieces();
    no_key();
    if (!s_fail) printf("uiart_bakeport: ok\n");
    return s_fail;
}
