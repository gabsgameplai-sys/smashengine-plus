// themesnd.c — see themesnd.h. Presentation only: it reads cosmetic events, never the World.
#include "themesnd.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_sound.h"
#include "melee_sound.h"
#include "sm4sh_sound.h"
#include "ssb64_sound.h"
#include "ult_sound.h"

const char *const kThemeSoundClassNames[5] = { "", "hit", "voice", "step", "sfx" };

ThemeSoundClass theme_sound_classify(const SimEvent *ev, char *key, size_t n)
{
    ThemeSoundClass c = TSND_NONE;
    u32 id = 0;
    const char *g = NULL;
    const u32 *a = ev->args;
    switch (ev->game) {
    case SM_GAME_SSB64:
        if (ev->kind != SSB64_EV_SFX) break;
        g = "ssb64", id = a[SSB64_SFX_ID];
        c = (a[SSB64_SFX_FLAGS] & SSB64_SFX_F_VOICE) ? TSND_VOICE : (a[SSB64_SFX_FLAGS] & SSB64_SFX_F_HIT) ? TSND_HIT : TSND_SFX;
        break;
    case SM_GAME_MELEE:
        if (ev->kind != MELEE_EV_SFX) break;
        g = "melee", id = a[MSFX_ID];
        c = (a[MSFX_FLAGS] & MSFX_F_VOICE) ? TSND_VOICE : (a[MSFX_FLAGS] & MSFX_F_STEP) ? TSND_STEP : (a[MSFX_FLAGS] & MSFX_F_SHARED) ? TSND_HIT : TSND_SFX;
        break;
    case SM_GAME_BRAWL:
        g = "brawl";
        if (ev->kind == BRAWL_EV_HIT_SFX) c = TSND_HIT, id = a[0];
        else if (ev->kind == BRAWL_EV_VOICE) c = TSND_VOICE, id = a[0];
        else if (ev->kind == BRAWL_EV_SFX) c = TSND_SFX, id = a[BSFX_ID];
        break;
    case SM_GAME_SM4SH:
        g = "sm4sh";
        if (ev->kind == S4_EV_HIT_SE) c = TSND_HIT, id = a[0];
        else if (ev->kind == S4_EV_SE) c = (a[1] & S4SE_F_STEP) ? TSND_STEP : TSND_SFX, id = a[0];
        else if (ev->kind == S4_EV_COMMON_SE) c = TSND_SFX, id = a[0];
        break;
    case SM_GAME_ULTIMATE:
        g = "ultimate";
        if (ev->kind == ULT_EV_HIT_SE) c = TSND_HIT, id = a[0];
        else if (ev->kind == ULT_EV_SE) {
            u32 f = a[USE_FLAGS];
            c = (f & (USE_F_STEP | USE_F_LANDING)) ? TSND_STEP : (f & USE_F_FLY) ? TSND_VOICE : TSND_SFX;
            id = a[USE_LABEL];
        }
        break;
    default: break;
    }
    if (key && n) {
        if (c != TSND_NONE && g) snprintf(key, n, "%s:%u", g, id);
        else key[0] = 0;
    }
    return c;
}

// A map key against an event's: "<game>:<id>" with the id decimal or hex.
static bool same_id(const char *mapkey, const char *evkey)
{
    const char *a = strchr(mapkey, ':'), *b = strchr(evkey, ':');
    if (!a || !b || a - mapkey != b - evkey || strncmp(mapkey, evkey, (size_t)(a - mapkey))) return false;
    return strtoul(a + 1, NULL, 0) == strtoul(b + 1, NULL, 10);
}

s32 theme_sound_lookup(const ThemeDef *d, u64 files, const SimEvent *ev)
{
    if (!d || !d->nsounds) return -1;
    char key[48];
    ThemeSoundClass c = theme_sound_classify(ev, key, sizeof key);
    if (c == TSND_NONE) return -1;
    s32 by_id = -1, by_class = -1, by_all = -1;
    for (s32 i = 0; i < d->nsounds; i++) {
        const char *k = d->sounds[i].key;
        s32 f = d->sounds[i].file;
        if (f < 0 || !((files >> f) & 1u)) continue;
        if (strchr(k, ':')) {
            if (by_id < 0 && same_id(k, key)) by_id = f;
        } else if (!strcmp(k, "all")) {
            if (by_all < 0) by_all = f;
        } else if (by_class < 0 && !strcmp(k, kThemeSoundClassNames[c])) {
            by_class = f;
        }
    }
    return by_id >= 0 ? by_id : by_class >= 0 ? by_class : by_all;
}
