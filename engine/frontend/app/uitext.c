// uitext.c — see uitext.h.
#include "uitext.h"

#include "css/css_int.h"
#include "gfx.h"
#include "ui_render.h"

// UI_FACE_* -> text.c's face index (0 the body: Orbitron, 1 Michroma, 2 Orbitron, 3 Rajdhani Bold: the fighters' names)
static s32 face_index(u32 face)
{
    return face == UI_FACE_TITLE ? 1 : face == UI_FACE_ORBITRON ? 2 : face == UI_FACE_NAME ? 3 : face == UI_FACE_SUB ? 4 : face == UI_FACE_TEXT ? 5 : 0;
}

static void hook_text(void *user, const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h)
{
    (void)user;
    // UI space -> pixels, as the batch's xform does it (clip = ui * xform.xy + xform.zw, y up in clip)
    const f32 px = (c->x * xform[0] + xform[2] + 1.0F) * 0.5F * (f32)fb_w;
    const f32 py = (1.0F - (c->y * xform[1] + xform[3])) * 0.5F * (f32)fb_h;
    const f32 scale = xform[0] * 0.5F * (f32)fb_w;   // pixels per UI unit
    const f32 sx = uidl_text_sx(c);
    if (sx < 1.0F) tx_text_face_sx(face_index(c->arg[0]), px, py, c->h * scale, c->rgba, c->text, sx);
    else if (c->arg[1]) tx_text_face_rot(face_index(c->arg[0]), px, py, c->h * scale, c->rgba, c->text, (f32)(s32)c->arg[1] * (3.14159265F / 1800.0F));
    else tx_text_face(face_index(c->arg[0]), px, py, c->h * scale, c->rgba, c->text);
}

static void hook_flush(void *user, u32 fb_w, u32 fb_h)
{
    (void)user;
    gfx_overlay_state();
    tx_flush((f32)fb_w, (f32)fb_h);
}

static f32 hook_width(void *user, u32 face, const char *s, f32 h)
{
    (void)user;
    return tx_measure(face_index(face), h, s);
}

bool uitext_install(void)
{
    if (!tx_init()) return false;
    const UiTextHook h = { hook_text, hook_flush, hook_width, NULL };
    ui_render_set_text_hook(&h);
    return true;
}
