// backdrop.c — the list of the games' menu backdrops (backdrop.h). Each backdrop_<game>_<name>.c defines its
// BackdropDesc; add it here.
#include "backdrop.h"

#include <string.h>

extern const BackdropDesc kBackdropSsb64Css;   // backdrop_ssb64_css.c
extern const BackdropDesc kBackdropMeleeMenu;   // backdrop_melee_menu.c
extern const BackdropDesc kBackdropBrawlCss;   // backdrop_brawl_css.c
extern const BackdropDesc kBackdropBrawlSubspace;   // backdrop_brawl_subspace.c
extern const BackdropDesc backdrop_sm4sh_flame;   // backdrop_sm4sh_flame.c
extern const BackdropDesc backdrop_sm4sh_sky, backdrop_sm4sh_css;   // backdrop_sm4sh_sky.c
extern const BackdropDesc backdrop_ult_flame;   // backdrop_ult_flame.c
extern const BackdropDesc backdrop_ult_css;   // backdrop_ult_css.c
extern const BackdropDesc backdrop_ult_smash;   // backdrop_ult_smash.c
extern const BackdropDesc kBackdropMlgRain;   // backdrop_mlg.c
extern const BackdropDesc kBackdropDmcaVortex;   // backdrop_dmca.c
extern const BackdropDesc kBackdropSsb64RosterSpin;   // backdrop_roster_spin.c
extern const BackdropDesc kBackdropMeleeTrophyRain, kBackdropBrawlTrophyRain, kBackdropSm4shTrophyRain;   // backdrop_trophy_rain.c

static const BackdropDesc *const kBackdrops[] = {
    &kBackdropSsb64Css,
    &kBackdropMeleeMenu,
    &kBackdropBrawlCss,
    &kBackdropBrawlSubspace,
    &backdrop_sm4sh_flame,
    &backdrop_sm4sh_sky,
    &backdrop_sm4sh_css,
    &backdrop_ult_flame,
    &backdrop_ult_css,
    &backdrop_ult_smash,
    &kBackdropMeleeTrophyRain,
    &kBackdropBrawlTrophyRain,
    &kBackdropSm4shTrophyRain,
    &kBackdropMlgRain,
    &kBackdropDmcaVortex,
    &kBackdropSsb64RosterSpin,
    NULL,
};
enum { BACKDROP_N = (int)(sizeof kBackdrops / sizeof kBackdrops[0]) - 1 };

int backdrop_count(void)
{
    return BACKDROP_N;
}

const BackdropDesc *backdrop_at(int i)
{
    return i >= 0 && i < BACKDROP_N ? kBackdrops[i] : NULL;
}

const BackdropDesc *backdrop_find(const char *id)
{
    for (int i = 0; i < BACKDROP_N; i++)
        if (!strcmp(kBackdrops[i]->id, id)) return kBackdrops[i];
    return NULL;
}

void backdrop_brawl_css_set_look(Backdrop *b, const BackdropLook *look);   // backdrop_brawl_css.c

void backdrop_brawl_css_set(Backdrop *b, const BackdropBrawl *s);   // backdrop_brawl_css.c

void backdrop_brawl_defaults(BackdropBrawl *s)
{
    memset(s, 0, sizeof *s);
    s->glow = 0.45F, s->speed = 1.0F, s->zoom = 1.0F;
    for (int g = 0; g < 4; g++) s->tint[g][0] = s->tint[g][1] = s->tint[g][2] = 1.0F, s->mul[g] = 1.0F, s->alpha[g] = 1.0F;
}

void backdrop_set_brawl(const BackdropDesc *d, Backdrop *b, const BackdropBrawl *s)
{
    if (d && b && s && d == &kBackdropBrawlCss) backdrop_brawl_css_set(b, s);
}

void backdrop_ult_css_set_band(Backdrop *b, bool band);   // backdrop_ult_css.c

void backdrop_set_ult_band(const BackdropDesc *d, Backdrop *b, bool band)
{
    if (d && b && d == &backdrop_ult_css) backdrop_ult_css_set_band(b, band);
}

void backdrop_set_look(const BackdropDesc *d, Backdrop *b, const BackdropLook *look)
{
    if (d && b && look && d == &kBackdropBrawlCss) backdrop_brawl_css_set_look(b, look);
}
