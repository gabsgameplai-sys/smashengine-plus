// nightex.c — see nightex.h.
#include "nightex.h"
#include "nightterm.h"
#include "nighttv.h"

void nightex_pre_frame(Models *m, const FSession *s)
{
    nightvoid_pre_frame(m, s);
    nightant_pre_frame(m, s);
    nightrewind_pre_frame(m, s);
    nightsol_pre_frame(m, s);
    nightflat_pre_frame(m, s);
    nightcutout_pre_frame(m, s);
    nightwcu_pre_frame(m, s);
    nightterm_pre_frame(m, s);
    nighttv_pre_frame(m, s);
}

bool nightex_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h)
{
    if (nightvoid_showing()) return nightvoid_draw(c, xform, fb_w, fb_h), true;
    if (nightant_showing()) return nightant_draw(c, xform, fb_w, fb_h), true;
    if (nightrewind_showing()) return nightrewind_draw(c, xform, fb_w, fb_h), true;
    if (nightsol_showing()) return nightsol_draw(c, xform, fb_w, fb_h), true;
    if (nightflat_showing()) return nightflat_draw(c, xform, fb_w, fb_h), true;
    if (nightcutout_showing()) return nightcutout_draw(c, xform, fb_w, fb_h), true;
    if (nightwcu_showing()) return nightwcu_draw(c, xform, fb_w, fb_h), true;
    if (nightterm_showing()) return nightterm_draw(c, xform, fb_w, fb_h), true;
    if (nighttv_showing()) return nighttv_draw(c, xform, fb_w, fb_h), true;
    return false;
}

void nightex_shutdown(void)
{
    nightvoid_shutdown();
    nightant_shutdown();
    nightrewind_shutdown();
    nightsol_shutdown();
    nightflat_shutdown();
    nightterm_shutdown();
    nightcutout_shutdown();
    nightwcu_shutdown();
    nighttv_shutdown();
}
