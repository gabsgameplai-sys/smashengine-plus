// backdrop_brawl_css.c — Brawl's character-select backdrop (backdrop.h "brawl:css"): the white field with the slowly
// turning ring of glass panels and discs behind the grid, drawn from the user's own disc.
//
// What the game draws (research/ui_backdrops.md "Brawl: the character select", from its GX draws under Dolphin): the
// model MenSelchrBg_TopN of menu2/sc_selcharacter_en.pac (the archive's BRRES 30), first in the frame after the hand
// cursors, twenty unlit draws (material colour x texture, alpha blended, depth test without depth writes), posed by its
// own looping 999-frame CHR0 MenSelchrBg_TopN__0 (the turning ring); the camera is the archive's scene, SCN0
// CharacterSelect (BRRES 10, 4:3) or CharacterSelectWide (BRRES 11, 16:9): at (0, 0, 142) looking at the origin, 20
// degrees vertical, near 1, far 5000. Everything else on the screen (the bars, the grid, the cards, the hand) is the
// menu's, not the backdrop's.
//
// Presentation only (render thread, a current GL context with the mesh pass up): nothing here is sim state.
#include "backdrop.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_model.h"
#include "gamedata.h"
#include "mesh.h"
#include "rmodel.h"

#define CSS_ARCHIVE "menu2/sc_selcharacter_en.pac"
#define CSS_MODELS 30        // the archive's BRRES of the menu's models and animations
#define CSS_SCENE_4_3 10     // SCN0 CharacterSelect
#define CSS_SCENE_WIDE 11    // SCN0 CharacterSelectWide

struct Backdrop {
    BrawlStageModel sm;
    MeshGpu *gpu;
    BrawlSceneCamera cam[2];   // 4:3, 16:9
    f32 frame;
    // The colour look (backdrop.h BackdropLook) is a dark mode made per material: the draws as the game's materials
    // (orig, one per part) and the look they were last set to.
    BackdropLook look, applied;
    BackdropBrawl set, set_applied;   // the settings (backdrop.h BackdropBrawl) and what the materials were last made for
    bool have_applied;
    f64 t_last, t_turn;               // the step's last time; the ring's own clock (time x speed, summed)
    RmDraw *orig;
    u32 norig;
};

static const BrawlMenuModel kModels[] = {
    { "MenSelchrBg_TopN", "MenSelchrBg_TopN__0", NULL, NULL, NULL, NULL },
};

// The dark mode. Every draw of the model is a two-stage material (st0: the constant colour K0 from the white channel; st1: the
// texture either mixing K1 with K0 or multiplying K0; the alpha is the texture's x K0's alpha) blended over the field, and the
// field itself is the one untextured quad. A light shape's shading is its colour (and texture) darker than white. Dark mode: the
// field's colour becomes `base`, and every shape colour c goes through g(c) = base + ink * 0.45 * lum(c)^gain: white stays the
// brightest, shaded parts stay darker, the order of every shade is kept (the old look inverted it, a photographic negative of
// the whole picture). The texture is kept as the mix between g(0) and g(K0), so its own shading keeps its direction too.
// (the glow, kGlow in the game's first version, is BackdropBrawl.glow now: 0.45 by default)

// The parts the settings act on, by draw index: 0 the field, 1-6 the floor plane and its textured discs, 7-10 and 32-33 the untextured
// shapes (the big outline frames, the inner ring), 11-31 the gold ring, the small ovals and the glass boxes (seen by drawing each part alone).
enum { PART_FIELD, PART_DISC, PART_SOLID, PART_GLASS };
static int part_of(u32 i) { return i == 0 ? PART_FIELD : i <= 6 ? PART_DISC : i >= 11 && i <= 31 ? PART_GLASS : PART_SOLID; }

typedef struct Mat {
    const BackdropLook *l;
    const BackdropBrawl *s;
    int part;
} Mat;

static f32 look_g(const Mat *m, f32 r, f32 g, f32 b, int ch)
{
    const BackdropBrawl *s = m->s;
    const int p = m->part;
    if (!m->l->on) return (ch == 0 ? r : ch == 1 ? g : b) / 255.0F * s->tint[p][ch] * s->mul[p];   // the light look: the game's colour
    f32 y = (0.299F * r + 0.587F * g + 0.114F * b) / 255.0F;
    f32 gain = fminf(fmaxf(s->gain[p] > 0.0F ? s->gain[p] : m->l->gain, 1.0F), 4.0F);
    f32 e = powf(fminf(fmaxf(y, 0.0F), 1.0F), gain);
    f32 glow = s->glow;
    if (p == PART_GLASS) glow += s->outline * (1.0F - fminf(glow, 1.0F));   // the outline lift: the glass towards the full ink
    return m->l->base[ch] + m->l->ink[ch] * s->tint[p][ch] * glow * s->mul[p] * e;
}

static u8 look_byte(f32 x) { return (u8)(fminf(fmaxf(x, 0.0F), 1.0F) * 255.0F + 0.5F); }

// (the stage layouts above are the importer's for this model; a draw of another shape is left as the game has it)
static void look_material(const BackdropLook *l, const BackdropBrawl *set, u32 idx, RmDraw *d)
{
    if (d->nstages != 2 || d->stage[0].cin[1] != RM_IN_RAS0C || d->stage[0].cin[2] != RM_IN_KC) return;
    const Mat m = { l, set, part_of(idx) };
    RmStage *s0 = &d->stage[0], *s1 = &d->stage[1];
    const u8 k[3] = { s0->k[0], s0->k[1], s0->k[2] };
    // the opacity: the part's own, and the outline lift (the glass' faint parts show more)
    f32 al = set->alpha[m.part] * (m.part == PART_GLASS ? 1.0F + 3.0F * set->outline : 1.0F);
    s0->k[3] = look_byte((f32)s0->k[3] / 255.0F * al);
    if (d->tex[0] < 0 && s1->map < 0 && s1->cin[0] == RM_IN_STAGEC + 0 && d->count == 6) {   // the field
        for (int c = 0; c < 3; c++)
            s0->k[c] = look_byte(l->on ? l->base[c] * set->tint[0][c] * set->mul[0] : (f32)k[c] / 255.0F * set->tint[0][c] * set->mul[0]);
        return;
    }
    const f32 k1[3] = { s1->k[0], s1->k[1], s1->k[2] };
    if (s1->cin[0] == RM_IN_KC && s1->cin[1] == RM_IN_STAGEC + 0 && s1->cin[2] == RM_IN_TEXC) {   // mix(K1, K0, texture)
        for (int c = 0; c < 3; c++) s1->k[c] = look_byte(look_g(&m, k1[0], k1[1], k1[2], c));
    } else if (s1->cin[0] == RM_IN_ZERO && s1->cin[1] == RM_IN_TEXC && s1->cin[2] == RM_IN_STAGEC + 0) {   // K0 x texture
        if (l->on) {
            s1->cin[0] = RM_IN_KC, s1->cin[1] = RM_IN_STAGEC + 0, s1->cin[2] = RM_IN_TEXC, s1->cin[3] = RM_IN_ZERO;
            for (int c = 0; c < 3; c++) s1->k[c] = look_byte(look_g(&m, 0, 0, 0, c));   // the texture's dark end
        }
    }   // (else K0 alone: an untextured shape, or the texture only in the alpha)
    for (int c = 0; c < 3; c++) s0->k[c] = look_byte(look_g(&m, k[0], k[1], k[2], c));
}

static bool look_differs(const Backdrop *b)
{
    const BackdropLook *x = &b->look, *y = &b->applied;
    if (!b->have_applied) return true;
    if (memcmp(&b->set, &b->set_applied, sizeof b->set)) return true;   // (only the materials' fields differ in effect; a camera move re-makes them too, cheap)
    if (x->on != y->on) return true;
    return x->on && (memcmp(x->base, y->base, sizeof x->base) || memcmp(x->ink, y->ink, sizeof x->ink) || x->gain != y->gain);
}

void backdrop_brawl_css_set_look(Backdrop *b, const BackdropLook *look) { b->look = *look; }
void backdrop_brawl_css_set(Backdrop *b, const BackdropBrawl *s) { b->set = *s; }   // (backdrop.c's backdrop_set_look)

static Backdrop *css_create(char *err, size_t errlen)
{
    if (!gamedata_is_open(MGAME_BRAWL)) {
        snprintf(err, errlen, "Brawl's data is not open");
        return NULL;
    }
    Backdrop *b = calloc(1, sizeof *b);
    if (!b) return NULL;
    backdrop_brawl_defaults(&b->set);
    // the wide scene's camera from a scene-only load of the same archive (the model needs loading once)
    BrawlStageModel wide;
    if (!brawl_menu_scene_load(&wide, CSS_ARCHIVE, CSS_MODELS, NULL, 0, CSS_SCENE_WIDE, err, errlen)) {
        free(b);
        return NULL;
    }
    bool have_wide = brawl_stage_camera(&wide, 0, &b->cam[1]);
    brawl_stage_model_free(&wide);
    if (!brawl_menu_scene_load(&b->sm, CSS_ARCHIVE, CSS_MODELS, kModels, (u32)(sizeof kModels / sizeof kModels[0]), CSS_SCENE_4_3,
                               err, errlen)) {
        free(b);
        return NULL;
    }
    if (!have_wide || !brawl_stage_camera(&b->sm, 0, &b->cam[0])) {
        snprintf(err, errlen, "%s: no scene camera", CSS_ARCHIVE);
        brawl_stage_model_free(&b->sm);
        free(b);
        return NULL;
    }
    b->gpu = mesh_upload(&b->sm.rm);
    if (!b->gpu) {
        snprintf(err, errlen, "%s: upload failed", CSS_ARCHIVE);
        brawl_stage_model_free(&b->sm);
        free(b);
        return NULL;
    }
    b->norig = b->sm.rm.np;
    b->orig = calloc(b->norig ? b->norig : 1, sizeof *b->orig);
    if (b->orig)
        for (u32 i = 0; i < b->norig; i++) {
            const RmPart *p = &b->sm.rm.p[i];
            if (p->ndraws == 1) b->orig[i] = b->sm.rm.d[p->first_draw];
            else b->norig = 0;   // (an unexpected part: no look)
        }
    brawl_stage_model_drop_rm(&b->sm);
    return b;
}

static void css_step(Backdrop *b, f64 t)
{
    // the game's 60 Hz frame; the CHR0 loops on its own length (brawl_stage_eval). f64 -> f32 only after the
    // multiplication, so long runs keep whole frames exact.
    // the ring's clock runs at the settings' speed: the time since the last step, scaled (the game's own pace at speed 1)
    const f64 dt = t - b->t_last;
    b->t_turn = dt >= 0.0 && b->set.speed != 1.0F ? b->t_turn + dt * (f64)b->set.speed : (b->set.speed == 1.0F ? t : t * (f64)b->set.speed);
    b->t_last = t;
    b->frame = (f32)fmod(b->t_turn * 60.0, 999.0);
}

static void css_draw(Backdrop *b, s32 x, s32 y, s32 w, s32 h, u8 mask, bool own_mask)
{
    (void)mask, (void)own_mask;   // the backdrop fills the screen: no grid mask
    if (w <= 0 || h <= 0) return;
    const BrawlStageFrame *f = brawl_stage_eval(&b->sm, b->frame);
    if (!f) return;
    // the game's framing: its 4:3 or 16:9 screen (whichever the viewport is closer to) filled edge to edge, cropped
    // to the viewport's own aspect (cover, never letterboxed: the field reaches far past the screen)
    f32 a = (f32)w / (f32)h;
    bool wide = a > 0.5F * (4.0F / 3.0F + 16.0F / 9.0F);
    const BrawlSceneCamera *c = &b->cam[wide ? 1 : 0];
    f32 screen = wide ? 16.0F / 9.0F : 4.0F / 3.0F;
    const f32 zoom = b->set.zoom > 0.05F ? b->set.zoom : 1.0F;
    f32 t = tanf(c->fovy * 0.5F * 3.14159265F / 180.0F) / zoom;
    f32 ty = a > screen ? t * screen / a : t;   // a wider viewport shows less height
    f32 proj[16], view[16];
    mesh_mat_perspective(proj, 2.0F * atanf(ty) * 180.0F / 3.14159265F, c->aspect * a / screen, c->znear, c->zfar);
    const Vec3 pos = { c->pos.x + b->set.pan[0], c->pos.y + b->set.pan[1], c->pos.z };
    const Vec3 tgt = { c->target.x + b->set.pan[0], c->target.y + b->set.pan[1], c->target.z };
    mesh_mat_lookat(view, pos, tgt, (Vec3){ 0.0F, 1.0F, 0.0F });
    MeshView v;
    memset(&v, 0, sizeof v);
    mesh_mat_mul(v.view_proj, proj, view);
    memcpy(v.view, view, sizeof v.view);
    v.tint[0] = v.tint[1] = v.tint[2] = v.tint[3] = 1.0F;
    // unlit materials (their channels take the register colour): a white ambient and a black light, as an unlit scene
    v.ambient[0] = v.ambient[1] = v.ambient[2] = 1.0F;
    v.nlights = 1;
    v.lights[0].pos = (Vec3){ 0.0F, 0.0F, 1.0F };
    v.light_dir = (Vec3){ 0.0F, 0.0F, 1.0F };
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport(x, y, w, h, true);
    for (u32 i = 0; i < f->nmat; i++) mesh_set_part_material(b->gpu, f->mat_part[i], &f->mat[i]);
    if (b->orig && b->norig && look_differs(b)) {   // the look changed: every material afresh
        for (u32 i = 0; i < b->norig; i++) {
            RmDraw d = b->orig[i];
            look_material(&b->look, &b->set, i, &d);
            mesh_set_part_material(b->gpu, i, &d);
        }
        b->applied = b->look, b->set_applied = b->set, b->have_applied = true;
    }
    mesh_draw(b->gpu, f->parts, f->nparts, f->pal, f->npal, &v);   // (all of it is near: no far list)
    mesh_viewport(old[0], old[1], old[2], old[3], false);
}

static void css_destroy(Backdrop *b)
{
    if (!b) return;
    mesh_destroy(b->gpu);
    free(b->orig);
    brawl_stage_model_free(&b->sm);
    free(b);
}

const BackdropDesc kBackdropBrawlCss = {
    "brawl:css", MGAME_BRAWL, "Brawl character select", css_create, css_step, css_draw, css_destroy,
};
