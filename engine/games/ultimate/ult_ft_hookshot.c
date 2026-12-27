// ult_ft_hookshot.c — Young Link's and Toon Link's hookshot as the grabber (research/ultimate/status_interpreter.md section 46c).
//
// Their grab is the hookshot: the catch box (id 0) rides the hook, which flies 3.6 a tick in front of the fighter from a hand at rest (sp_younglink_grab 412 .. 415: 11.208, 14.808, 18.408,
// 22.008 in front of the place at the height 5.957 and the depth -0.147; sp_toonlink_grab 412 .. 414: 8.602, 12.202, 15.802 at 7.899 / -0.114). The box on the hand's joint stayed where
// the script puts it, so the grab never reached the victim. The age counts in offset2.x of the plain box (the Samus table's way). Claim ult.link.hook-grab.
#include <string.h>

#include "ult_game.h"
#include "ult_hash.h"
#include "ult_hit.h"
#include "ult_status.h"

bool ult_hook_grabbox(World *w, Entity *e, UltGrabBox *g, Vec3 *p)
{
    const char *n = ult_char(w, e)->base.name;
    bool young = !strcmp(n, "younglink"), toon = !strcmp(n, "toonlink");
    if ((!young && !toon) || g->capsule) return false;
    if (g->fresh) g->offset2.x = 0.0F;
    else g->offset2.x += 1.0F;
    f32 k = g->offset2.x;
    f32 reach = (young ? 11.20827F : 8.60190F) + 3.6F * k;
    f32 h = young ? 5.95690F : 7.89908F + 0.00043F * k;
    f32 d = young ? -0.14749F : -0.11405F - 0.00010F * k;
    *p = v3(e->posture.pos.x + (f32)e->posture.facing * reach, e->posture.pos.y + h, d);
    return true;
}

// Young Link's and Toon Link's air hookshot (AIR_LASSO 248): the fighter's hitbox 0 (on the joint `throw`) is the hook, which the game flies as a straight line. Read off
// sp_younglink_zair / _zair_fox (frames 8 .. 12) and sp_toonlink_zair / _zair_fox (frames 10 .. 12): the first record stands at a fixed place in front of the fighter and
// above it (young 8.729 / 6.830, toon 7.878 / 5.865) and every later one 3.6 further along the facing and one fall step of the launch tick lower (young -1.161 against the fighter's
// -1.161, toon -1.018 against -1.007). Claim ult.link.hook-zair. `hb->pos` is the previous record's place.
bool ult_hook_zair_tip(World *w, Entity *e, const Hitbox *hb, Vec3 *p)
{
    UltExt *x = ult_ext(e);
    if (x->status != 248) return false;
    const UltChar *c = ult_char(w, e);
    bool young = !strcmp(c->base.name, "younglink"), toon = !strcmp(c->base.name, "toonlink");
    if ((!young && !toon) || hb->bone != ult_bone_find(c, ult_hash40("throw"))) return false;
    u32 f0 = young ? 8u : 10u;
    if (x->status_frame < f0) return false;
    f32 lr = (f32)e->posture.facing;
    f32 sx = e->posture.pos.x - e->posture.pos_prev.x, sy = e->posture.pos.y - e->posture.pos_prev.y;
    if (x->status_frame == f0) {
        x->pk_line_dir[0] = lr * (young ? 3.6F : 3.597F) + sx;
        x->pk_line_dir[1] = sy * (young ? 1.0F : 1.0109F);
        *p = v3(e->posture.pos.x + lr * (young ? 8.729F : 7.878F), e->posture.pos.y + (young ? 6.830F : 5.865F), young ? 0.007F : 0.772F);
    } else {
        *p = v3(hb->pos.x + x->pk_line_dir[0], hb->pos.y + x->pk_line_dir[1], young ? 0.007F : 0.771F);
    }
    return true;
}

// The hook is gone once it has hit (the game's record after the hit has no box: sp_younglink_zair 439, sp_toonlink_zair 439, the _fox runs 438).
bool ult_hook_spent(World *w, Entity *e, const Hitbox *hb)
{
    if (ult_ext(e)->status != 248) return false;
    const char *n = ult_char(w, e)->base.name;
    if (strcmp(n, "younglink") && strcmp(n, "toonlink") && strcmp(n, "samus")) return false;   // (Samus's hook too: sp_samus_zair_airfox_b / _c)
    for (u32 i = 0; i < SM_HIT_RECORDS; i++)
        if (hb->rec[i].victim >= 0 && (hb->rec[i].flags & SM_REC_HURT)) return true;
    return false;
}

// The hookshot's pull (Young Link, Toon Link; claim ult.link.hook-pull): CATCH_PULL lasts as long as the hook is on its way back (6 ticks after a catch by the box's fourth record, 4 after the
// third: floor(reach / 3.6)) and the held fighter is carried to the grabber in steps that the capture link's whole-gap rule does not give: two slow ones (the hook turning), then the hook's
// 3.77 a tick, then the last one clamped to where the throw joint waits. Read off sp_younglink_grab 416 .. 423 and sp_toonlink_grab 415 .. 421: the step toward the grabber and the
// energy's y (the held fighter stays on the floor; the y shows the droop of the rope). Fitted on one catch each (Fox 30.0 and 23.2 away): other distances are untraced.
static const f32 kYoungStep[7] = { 3.04975F, 2.94039F, 3.75400F, 3.75357F, 3.75313F, 2.93676F, 1.96077F };
static const f32 kYoungY[7] = { -2.0551F, -2.00596F, -1.94404F, -1.88213F, -1.82023F, -2.68464F, -0.0120044F };
static const f32 kToonStep[5] = { 2.44416F, 1.52373F, 3.77483F, 3.77405F, 3.03235F };
static const f32 kToonY[5] = { -0.111621F, 0.0553508F, 0.337734F, 0.620057F, -0.0120006F };

static s32 hook_kind(World *w, const Entity *g)
{
    const char *n = ult_char(w, (Entity *)g)->base.name;
    return !strcmp(n, "younglink") ? 1 : !strcmp(n, "toonlink") ? 2 : 0;
}

// The pull's length in ticks for a holder (0: not a hookshot holder); `reach` is the box's distance at the catch.
s32 ult_hook_pull_ticks(World *w, const Entity *g, f32 reach)
{
    s32 k = hook_kind(w, g);
    if (!k) return 0;
    s32 n = (s32)(reach / 3.6F);
    return n < 1 ? 1 : n;
}

// The held fighter's step in the pull's frame f (1 ..): true and speed set while the table lasts.
bool ult_hook_pull_step(World *w, Entity *v, const Entity *g, f32 speed[2])
{
    s32 k = hook_kind(w, g);
    UltExt *xv = ult_ext(v);
    if (!k || xv->status != UST_CAPTURE_PULLED) return false;
    s32 f = (s32)xv->status_frame, n = k == 1 ? 7 : 5;
    if (f < 1 || f > n) return false;
    speed[0] = -(f32)g->posture.facing * (k == 1 ? kYoungStep[f - 1] : kToonStep[f - 1]);   // (steps toward the grabber, not a place: Young Link stops 0.07 short of the game's)
    speed[1] = k == 1 ? kYoungY[f - 1] : kToonY[f - 1];
    return true;
}
