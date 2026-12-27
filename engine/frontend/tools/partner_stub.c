// partner_stub.c — the partner's theme hooks for tools that share suitdraw.c but draw no partner (portraitbake): the partner is
// drawn in matches only (partner.c, which needs the app's GPU compositor), so the prop is read as off here.

#include "../app/partner.h"

void partner_set_props(const struct ThemeProp *props, int n, const char *theme_dir)
{
    (void)props, (void)n, (void)theme_dir;
}

const char *partner_art_dir(void) { return ""; }
