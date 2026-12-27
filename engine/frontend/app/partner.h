// partner.h — the WEEB TRASH partner (data/themes/README.md "WEEB TRASH", data/suits/README.md "The partner"): each player's
// anime character (weebart.h: the same pick as the select box's picture and the shirt's) as an upright cut-out picture that floats
// beside its fighter in a match. It follows on a spring, bobs and drifts, keeps to the side away from the nearest opponent (else
// from the screen's centre) and on the screen, tilts and jolts when its player is hit (by the hit's damage and hitlag), and spins
// away and fades at a KO, coming back with the fighter. Its look (`look = "..."`, the compositing) sets how it sits in the scene:
// a feathered edge, a glow and rim in the stage's light colour, a grade toward the stage's lights, a drop shadow, the stage's
// fog, a sticker outline, translucency and blur while it passes behind the action.
//
// A room theme turns it on with `[[props]] kind = "partner"` (art = "<folder in the theme's>", default media; look = PARTNER_LOOK_*
// name; $SM_PARTNER_LOOK overrides the look, $SM_PARTNER=0 turns it off). Presentation only, local: it reads the sim's state (the
// fighters' positions, damage, hitlag, KOs) and never writes it; nothing reaches a snapshot or netplay. Its clock is the match's
// shown tick (World.tick + the interpolation fraction), so a pause freezes it and the slow motion slows it.
#pragma once
#include <stdbool.h>

#include "sm_types.h"

#ifdef __cplusplus
extern "C" {
#endif

struct ThemeProp;
struct FSession;
struct World;
struct Models;
struct Manifest;

typedef enum PartnerLook {
    PARTNER_LOOK_PLAIN,     // the cut-out as it is (a hair of edge softening): the reference
    PARTNER_LOOK_SCENE,     // feathered edge, a soft glow and rim in the stage's light, a light grade toward it, a soft shadow; translucent and blurred behind the action
    PARTNER_LOOK_GLOW,      // feathered edge and a strong outer glow and rim in the stage's light colour
    PARTNER_LOOK_GRADED,    // feathered edge, graded toward the stage's light and ambient (tint, saturation, brightness)
    PARTNER_LOOK_SHADOW,    // feathered edge and a soft drop shadow cast away from the stage's key light
    PARTNER_LOOK_FOG,       // the stage's brightness and fog colour applied, a light grade
    PARTNER_LOOK_GHOST,     // translucent (a spirit), a glow in the stage's light, fainter and blurred behind the action
    PARTNER_LOOK_STICKER,   // a die-cut sticker: a white outline and a hard drop shadow
    PARTNER_LOOK_COUNT,
} PartnerLook;
extern const char *const kPartnerLookName[PARTNER_LOOK_COUNT];
s32 partner_look_parse(const char *name);   // -1: unknown

// The room theme's props (theme.h ThemeProp, theme_dir its folder): on with kind = "partner". Cheap to call every frame.
void partner_set_props(const struct ThemeProp *props, int n, const char *theme_dir);
bool partner_on(void);
// The partner's picture folder (theme_dir/art) while it is on, else "" (suitdraw.c hands it to weebart_set_dir).
const char *partner_art_dir(void);

// Once a frame in the match, with the GPU pass of the screen open, after the scene and its effects, under the HUD (main.c, beside
// the hit markers). The camera as the HUD gets it: view_proj (canonical units -> clip) or the orthographic framing cc / ch;
// prev / alpha the interpolation. manifest: the fighters' ids (the pictures are looked up by them).
typedef struct PartnerView {
    const f32 *view_proj;
    Vec2 cc, ch;
    u32 fb_w, fb_h;
    const struct World *prev;
    f32 alpha;
} PartnerView;
void partner_draw(struct Models *m, const struct FSession *s, const struct Manifest *man, const PartnerView *v);
// The colours behind the partners (the "frame behind" the looks grade toward): every PARTNER_BG_EVERY-th frame the world's draws go into the
// screen's capture (gfx_gpu.h gfx_gpu_screen_capture_*), which is shrunk into a small texture and drawn back onto the screen. begin before the
// world's draws (the screen's pass open; false: not this frame, nothing to end), end after the effects, before partner_draw. The gpu backend only.
#define PARTNER_BG_EVERY 2
bool partner_capture_begin(const struct FSession *s);
void partner_capture_end(void);
// A match not drawn this frame (menus, results): the partners forget their motion and come in fresh next time.
void partner_reset(void);
// The World tick of the last KO a partner reacted to and how many it has (captures: main.c's $SM_PARTNER_KO_SHOT).
u32 partner_ko_count(u64 *tick);
// How many partners the last draw showed (tests, logs).
void partner_shutdown(void);

#ifdef __cplusplus
}
#endif
