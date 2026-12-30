// themebd.c — see themebd.h.
#include "themebd.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#include "backdrop.h"

static const char *const kNames[][2] = { { "melee_menu", "melee:menu" }, { "brawl_css", "brawl:css" }, { "brawl_subspace", "brawl:subspace" },
                                         { "ssb64_css", "ssb64:css" }, { "sm4sh_flame", "sm4sh:css_flame" }, { "ultimate_flame", "ultimate:css_flame" },
                                         { "trophy_rain:melee", "melee:trophy_rain" }, { "trophy_rain:brawl", "brawl:trophy_rain" },
                                         { "trophy_rain:sm4sh", "sm4sh:trophy_rain" }, { "mlg", "mlg:rain" }, { "dmca", "dmca:vortex" },
                                         { "roster_spin:ssb64", "ssb64:roster_spin" },
                                         { "ultimate_smash", "ultimate:smash_tri" }, { "sm4sh_css", "sm4sh:css" },
                                         { "sm4sh_sky", "sm4sh:css_sky" }, { "ultimate_css", "ultimate:css" } };

// The backdrops that fill only a band of their game's 1920x1080 screen (the flames inside Smash 4's and Ultimate's grids): its
// centre and height there (y down). A theme's background shows the band over the whole screen: the backdrop is drawn into a
// larger 16:9 rectangle, scaled so the band is the screen's height and centred on it (its sides cropped).
static const struct { const char *id; f32 cy, h; } kBands[] = {
    { "sm4sh:css_flame", 370.0F, 460.0F },      // face_bg's 1920x460 at (960, 370) (backdrop_sm4sh_flame.c)
    { "ultimate:css_flame", 376.0F, 632.0F },   // chara_bg_hd's 1920x632 at (0, 164) from the centre, y up (backdrop_ult_flame.c)
};

#define SLOTS 2   // slot 0: the theme's background; slot 1: the cell window's (css_bg_set_window), drawn alone and captured
static struct {
    const BackdropDesc *d;   // the live backdrop's kind
    Backdrop *b;
    char failed[32];         // the last id that couldn't be made: tried again THEMEBD_RETRIES times, a growing wait apart, then not until another is asked for
    int tries;               // (a launch's first try can fail on its own: the cache or the GPU not ready yet; the theme's backdrop must still come)
    u64 retry_ms;            // when it may be tried again
} T[SLOTS];
#define THEMEBD_RETRIES 5
#define THEMEBD_RETRY_MS 500u   // the first wait; each later one twice the last
static BackdropBrawl s_brawl;   // themebd_set_brawl
static bool s_brawl_set;
static BackdropLook s_look;   // themebd_set_look
static UltSmashParams s_ult;  // themebd_set_ult_params
static bool s_have_ult;
static bool s_ult_band = true;   // themebd_set_ult_band

const char *themebd_id(const char *theme_bg)
{
    if (!theme_bg) return NULL;
    const char *at = strchr(theme_bg, '@');
    const size_t n = at ? (size_t)(at - theme_bg) : strlen(theme_bg);
    for (size_t i = 0; i < sizeof kNames / sizeof kNames[0]; i++)
        if (strlen(kNames[i][0]) == n && !strncmp(theme_bg, kNames[i][0], n)) return kNames[i][1];
    return NULL;
}

const char *themebd_look_name(const char *theme_bg)
{
    const char *at = theme_bg ? strchr(theme_bg, '@') : NULL;
    return at && at[1] ? at + 1 : NULL;
}

void themebd_set_brawl(const BackdropBrawl *s)
{
    s_brawl_set = s != NULL;
    if (s) s_brawl = *s;
}

void themebd_set_look(const BackdropLook *look)
{
    if (look) s_look = *look;
    else memset(&s_look, 0, sizeof s_look);
}

void themebd_set_ult_params(const UltSmashParams *p)
{
    if (p) s_ult = *p;
    s_have_ult = p != NULL;
}

void themebd_set_ult_band(bool band) { s_ult_band = band; }

void themebd_shutdown(void)
{
    for (int i = 0; i < SLOTS; i++) {
        if (T[i].b) T[i].d->destroy(T[i].b);
        T[i].b = NULL, T[i].d = NULL;
    }
}

static bool prepare_in(int slot, const char *id)
{
    if (!id) return false;
    if (!T[slot].b || strcmp(T[slot].d->id, id)) {
        if (!strcmp(T[slot].failed, id) && (T[slot].tries >= THEMEBD_RETRIES || SDL_GetTicks() < T[slot].retry_ms)) return false;
        if (T[slot].b) T[slot].d->destroy(T[slot].b);
        T[slot].b = NULL, T[slot].d = NULL;
        const BackdropDesc *d = backdrop_find(id);
        char err[256] = "";
        Backdrop *b = d ? d->create(err, sizeof err) : NULL;
        if (!b) {
            if (strcmp(T[slot].failed, id)) T[slot].tries = 0;
            snprintf(T[slot].failed, sizeof T[slot].failed, "%s", id);
            T[slot].tries = d ? T[slot].tries + 1 : THEMEBD_RETRIES;   // (no such backdrop: never)
            T[slot].retry_ms = SDL_GetTicks() + ((u64)THEMEBD_RETRY_MS << (T[slot].tries - 1 < 8 ? T[slot].tries - 1 : 8));
            SDL_Log("themebd: the %s backdrop can't be drawn: %s%s", id, d ? err : "no such backdrop",
                    T[slot].tries < THEMEBD_RETRIES ? " (tried again shortly)" : "");
            return false;
        }
        T[slot].d = d, T[slot].b = b, T[slot].failed[0] = 0, T[slot].tries = 0;
        SDL_Log("themebd: the %s backdrop%s", id, slot ? " (cell window)" : "");
    }
    return true;
}

bool themebd_prepare(const char *id) { return prepare_in(0, id); }

bool themebd_draw_in(int slot, const char *id, f64 t, u32 w, u32 h)
{
    if (slot < 0 || slot >= SLOTS || !id || !w || !h) return false;
    if (!prepare_in(slot, id)) return false;
    const BackdropDesc *d = T[slot].d;
    Backdrop *b = T[slot].b;
    if (d == &backdrop_ult_smash) backdrop_ult_smash_set_params(b, s_have_ult ? &s_ult : NULL);
    d->step(b, t);
    backdrop_set_look(d, b, &s_look);
    BackdropBrawl def;
    backdrop_brawl_defaults(&def);
    backdrop_set_brawl(d, b, s_brawl_set ? &s_brawl : &def);
    backdrop_set_ult_band(d, b, s_ult_band);
    for (size_t i = 0; i < sizeof kBands / sizeof kBands[0]; i++) {
        if (strcmp(id, kBands[i].id)) continue;
        const f32 rh = (f32)h * 1080.0F / kBands[i].h, rw = rh * 16.0F / 9.0F, s = rh / 1080.0F;
        const f32 top = (f32)h * 0.5F - kBands[i].cy * s;   // the rectangle's top edge, y down
        d->draw(b, (s32)(((f32)w - rw) * 0.5F), (s32)((f32)h - top - rh), (s32)rw, (s32)rh, 0, false);
        return true;
    }
    d->draw(b, 0, 0, (s32)w, (s32)h, 0, false);
    return true;
}

bool themebd_draw(const char *id, f64 t, u32 w, u32 h) { return themebd_draw_in(0, id, t, w, h); }
