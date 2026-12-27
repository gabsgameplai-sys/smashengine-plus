// sm_inopts.c — see sm_inopts.h.
#include "sm_inopts.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const kNames[SM_INOPT_COUNT] = {
    "buffer", "hold", "shorthop", "tapjump", "cstick_hold", "ab_smash", "ucf", "cstick", "sensitivity", "layout", "pack_buffer",
    "delay",
};
static const char *const kCstick[SM_CSTICK_COUNT] = { "default", "smash", "tilt", "special", "attack", "jump", "shield", "grab", "off", "cbuttons" };
static const char *const kSens[SM_SENS_COUNT] = { "default", "high", "medium", "low" };
static const char *const kLayout[SM_LAYOUT_COUNT] = { "default", "gamecube", "n64" };
static const char *const kFlag[3] = { "default", "off", "on" };
static const char *const kModes[SM_INRULE_MODES] = { "choose", "default", "force" };

u8 sm_inopt_flag(SmInOpt opt)
{
    switch (opt) {
    case SM_INOPT_HOLD_BUFFER: return SM_INF_HOLD_BUFFER;
    case SM_INOPT_SHORTHOP_MACRO: return SM_INF_SHORTHOP_MACRO;
    case SM_INOPT_TAP_JUMP: return SM_INF_TAP_JUMP;
    case SM_INOPT_CSTICK_HOLD: return SM_INF_CSTICK_HOLD;
    case SM_INOPT_AB_SMASH: return SM_INF_AB_SMASH;
    case SM_INOPT_UCF: return SM_INF_UCF;
    default: return 0;
    }
}

s32 sm_inopt_max(SmInOpt opt)
{
    switch (opt) {
    case SM_INOPT_BUFFER: return SM_INOPT_BUFFER_MAX;
    case SM_INOPT_CSTICK: return SM_CSTICK_COUNT - 1;
    case SM_INOPT_SENS: return SM_SENS_COUNT - 1;
    case SM_INOPT_LAYOUT: return SM_LAYOUT_COUNT - 1;
    case SM_INOPT_PACK_BUFFER: return SM_INOPT_PACKBUF_GAME;
    case SM_INOPT_DELAY: return SM_INOPT_DELAY_MAX;
    default: return sm_inopt_flag(opt) ? SM_INV_ON : -1;
    }
}

s32 sm_inopts_get(const SmInputOpts *o, SmInOpt opt)
{
    u8 f = sm_inopt_flag(opt);
    if (f) return (o->set & f) ? ((o->on & f) ? SM_INV_ON : SM_INV_OFF) : SM_INV_DEFAULT;
    switch (opt) {
    case SM_INOPT_BUFFER: return o->buffer;
    case SM_INOPT_CSTICK: return o->cstick;
    case SM_INOPT_SENS: return o->sens;
    case SM_INOPT_LAYOUT: return o->layout;
    case SM_INOPT_PACK_BUFFER: return o->pack_buffer;
    case SM_INOPT_DELAY: return o->delay;
    default: return 0;
    }
}

bool sm_inopts_set(SmInputOpts *o, SmInOpt opt, s32 v)
{
    if ((u32)opt >= SM_INOPT_COUNT || v < 0 || v > sm_inopt_max(opt)) return false;
    u8 f = sm_inopt_flag(opt);
    if (f) {
        o->set = (u8)(v ? o->set | f : o->set & ~f);
        o->on = (u8)(v == SM_INV_ON ? o->on | f : o->on & ~f);
        return true;
    }
    switch (opt) {
    case SM_INOPT_BUFFER: o->buffer = (u8)v; break;
    case SM_INOPT_CSTICK: o->cstick = (u8)v; break;
    case SM_INOPT_SENS: o->sens = (u8)v; break;
    case SM_INOPT_LAYOUT: o->layout = (u8)v; break;
    case SM_INOPT_PACK_BUFFER: o->pack_buffer = (u8)v; break;
    case SM_INOPT_DELAY: o->delay = (u8)v; break;
    default: return false;
    }
    return true;
}

const char *sm_inopt_name(SmInOpt opt) { return (u32)opt < SM_INOPT_COUNT ? kNames[opt] : "?"; }

s32 sm_inopt_find(const char *name, size_t len)
{
    for (s32 i = 0; i < SM_INOPT_COUNT; i++)
        if (strlen(kNames[i]) == len && !memcmp(kNames[i], name, len)) return i;
    return -1;
}

static const char *const *value_names(SmInOpt opt, s32 *n)
{
    if (sm_inopt_flag(opt)) return *n = 3, kFlag;
    switch (opt) {
    case SM_INOPT_CSTICK: return *n = SM_CSTICK_COUNT, kCstick;
    case SM_INOPT_SENS: return *n = SM_SENS_COUNT, kSens;
    case SM_INOPT_LAYOUT: return *n = SM_LAYOUT_COUNT, kLayout;
    default: return *n = 0, NULL;
    }
}

const char *sm_inopt_value_name(SmInOpt opt, s32 v, char *out, size_t n)
{
    s32 nn;
    const char *const *names = value_names(opt, &nn);
    if (names && v >= 0 && v < nn) snprintf(out, n, "%s", names[v]);
    else if ((opt == SM_INOPT_BUFFER || opt == SM_INOPT_PACK_BUFFER || opt == SM_INOPT_DELAY) && v == 0) snprintf(out, n, "default");
    else if (opt == SM_INOPT_PACK_BUFFER && v == SM_INOPT_PACKBUF_GAME) snprintf(out, n, "game");
    else snprintf(out, n, "%d", (int)v);
    return out;
}

static bool word_eq(const char *t, size_t len, const char *w) { return strlen(w) == len && !memcmp(t, w, len); }

s32 sm_inopt_parse_value(SmInOpt opt, const char *text, size_t len)
{
    if ((u32)opt >= SM_INOPT_COUNT || !len) return -1;
    if (word_eq(text, len, "default")) return 0;
    if (opt == SM_INOPT_PACK_BUFFER && word_eq(text, len, "game")) return SM_INOPT_PACKBUF_GAME;
    if (opt == SM_INOPT_PACK_BUFFER && word_eq(text, len, "off")) return 1;
    s32 nn;
    const char *const *names = value_names(opt, &nn);
    for (s32 i = 0; names && i < nn; i++)
        if (word_eq(text, len, names[i])) return i;
    if (sm_inopt_flag(opt)) {
        if (word_eq(text, len, "true") || word_eq(text, len, "1") || word_eq(text, len, "yes")) return SM_INV_ON;
        if (word_eq(text, len, "false") || word_eq(text, len, "0") || word_eq(text, len, "no")) return SM_INV_OFF;
        return -1;
    }
    // a number (the buffer's frames, or an enum's index)
    s32 v = 0;
    for (size_t i = 0; i < len; i++) {
        if (text[i] < '0' || text[i] > '9' || v > 1000) return -1;
        v = v * 10 + (text[i] - '0');
    }
    return v <= sm_inopt_max(opt) ? v : -1;
}

void sm_inopts_sanitize(SmInputOpts *o)
{
    o->set &= SM_INF_ALL;
    o->on &= o->set;
    if (o->buffer > SM_INOPT_BUFFER_MAX) o->buffer = 0;
    if (o->cstick >= SM_CSTICK_COUNT) o->cstick = 0;
    if (o->sens >= SM_SENS_COUNT) o->sens = 0;
    if (o->layout >= SM_LAYOUT_COUNT) o->layout = 0;
    if (o->pack_buffer > SM_INOPT_PACKBUF_GAME) o->pack_buffer = 0;
    if (o->delay > SM_INOPT_DELAY_MAX) o->delay = 0;
}

s32 sm_inopt_pack_option(SmInOpt opt) { return opt == SM_INOPT_BUFFER ? SM_INOPT_PACK_BUFFER : -1; }

void sm_inopts_take_pack(SmInputOpts *o, u32 controls)
{
    if (controls & SM_INOPT_BIT(SM_INOPT_BUFFER)) {
        const u8 pb = o->pack_buffer;
        o->buffer = pb == 0 ? 1 : pb >= SM_INOPT_PACKBUF_GAME ? 0 : pb;   // (the row's default: no buffer)
    }
}

// Split "a=b,c=d" into its items: calls each(key, keylen, value, valuelen); stops at the first false.
typedef bool (*KvFn)(void *user, const char *k, size_t kl, const char *v, size_t vl, char *err, size_t errlen);
static int each_kv(const char *text, KvFn fn, void *user, char *err, size_t errlen)
{
    const char *p = text;
    while (p && *p) {
        while (*p == ' ' || *p == ',') p++;
        if (!*p) break;
        const char *end = p;
        while (*end && *end != ',') end++;
        const char *eq = memchr(p, '=', (size_t)(end - p));
        if (!eq) {
            snprintf(err, errlen, "'%.*s': expected NAME=VALUE", (int)(end - p), p);
            return -1;
        }
        size_t kl = (size_t)(eq - p), vl = (size_t)(end - eq - 1);
        while (kl && p[kl - 1] == ' ') kl--;
        const char *v = eq + 1;
        while (vl && *v == ' ') v++, vl--;
        while (vl && v[vl - 1] == ' ') vl--;
        if (!fn(user, p, kl, v, vl, err, errlen)) return -1;
        p = end;
    }
    return 0;
}

static bool opt_kv(void *user, const char *k, size_t kl, const char *v, size_t vl, char *err, size_t errlen)
{
    SmInputOpts *o = user;
    s32 opt = sm_inopt_find(k, kl);
    if (opt < 0) {
        snprintf(err, errlen, "'%.*s': not an input option (buffer, hold, shorthop, tapjump, cstick_hold, ab_smash, ucf, cstick, sensitivity, layout, pack_buffer, delay)", (int)kl, k);
        return false;
    }
    s32 val = sm_inopt_parse_value((SmInOpt)opt, v, vl);
    if (val < 0 || !sm_inopts_set(o, (SmInOpt)opt, val)) {
        snprintf(err, errlen, "%s=%.*s: not one of its values", kNames[opt], (int)vl, v);
        return false;
    }
    return true;
}

int sm_inopts_parse(SmInputOpts *o, const char *text, char *err, size_t errlen) { return each_kv(text, opt_kv, o, err, errlen); }

const char *sm_inopts_format(const SmInputOpts *o, char *out, size_t n)
{
    size_t at = 0;
    if (n) out[0] = 0;
    for (s32 i = 0; i < SM_INOPT_COUNT && n; i++) {
        s32 v = sm_inopts_get(o, (SmInOpt)i);
        if (!v) continue;
        char vb[16];
        int w = snprintf(out + at, n - at, "%s%s=%s", at ? "," : "", kNames[i], sm_inopt_value_name((SmInOpt)i, v, vb, sizeof vb));
        if (w < 0 || (size_t)w >= n - at) break;
        at += (size_t)w;
    }
    return out;
}

void sm_inrule_init(SmInputRule *r, u8 mode)
{
    memset(r, 0, sizeof *r);
    if (mode >= SM_INRULE_MODES) mode = SM_INRULE_CHOOSE;
    memset(r->mode, mode, sizeof r->mode);
    r->mode[SM_INOPT_PACK_BUFFER] = SM_INRULE_CHOOSE;   // (no rule of its own: the buffer's decides it)
    r->mode[SM_INOPT_DELAY] = SM_INRULE_CHOOSE;         // (no rule: always the player's)
}

bool sm_inrule_set(SmInputRule *r, SmInOpt opt, u8 mode, s32 value)
{
    if ((u32)opt >= SM_INOPT_COUNT || mode >= SM_INRULE_MODES) return false;
    if (!sm_inrule_own(opt) && mode != SM_INRULE_CHOOSE) return false;
    if (mode != SM_INRULE_FORCE) value = 0;
    if (value < 0 || value > sm_inopt_max(opt)) return false;
    r->mode[opt] = mode;
    r->value[opt] = (u8)value;
    return true;
}

void sm_inopts_apply_rule(SmInputOpts *o, const SmInputRule *r)
{
    for (s32 i = 0; i < SM_INOPT_COUNT; i++) {
        if (!sm_inrule_own((SmInOpt)i)) continue;
        if (r->mode[i] == SM_INRULE_DEFAULT) sm_inopts_set(o, (SmInOpt)i, 0);
        else if (r->mode[i] == SM_INRULE_FORCE) sm_inopts_set(o, (SmInOpt)i, r->value[i]);
    }
    // the buffer's rule decides the buffer in a pack too (the game's own for DEFAULT and a forced 0)
    if (r->mode[SM_INOPT_BUFFER] == SM_INRULE_DEFAULT) o->pack_buffer = SM_INOPT_PACKBUF_GAME;
    else if (r->mode[SM_INOPT_BUFFER] == SM_INRULE_FORCE) o->pack_buffer = r->value[SM_INOPT_BUFFER] ? r->value[SM_INOPT_BUFFER] : SM_INOPT_PACKBUF_GAME;
}

void sm_inrule_sanitize(SmInputRule *r)
{
    for (s32 i = 0; i < SM_INOPT_COUNT; i++) {
        if (r->mode[i] >= SM_INRULE_MODES) r->mode[i] = SM_INRULE_CHOOSE;
        if (r->mode[i] != SM_INRULE_FORCE) r->value[i] = 0;
        else if (r->value[i] > sm_inopt_max((SmInOpt)i)) r->mode[i] = SM_INRULE_DEFAULT, r->value[i] = 0;
        if (!sm_inrule_own((SmInOpt)i)) r->mode[i] = SM_INRULE_CHOOSE, r->value[i] = 0;
    }
}

static bool rule_kv(void *user, const char *k, size_t kl, const char *v, size_t vl, char *err, size_t errlen)
{
    SmInputRule *r = user;
    s32 opt = sm_inopt_find(k, kl);
    if (opt < 0) {
        snprintf(err, errlen, "'%.*s': not an input option", (int)kl, k);
        return false;
    }
    if (!sm_inrule_own((SmInOpt)opt)) {
        snprintf(err, errlen, "%s: a room has no rule of its own for it (the buffer in a pack: the buffer's rule decides it; the input delay: always the player's)", kNames[opt]);
        return false;
    }
    if (word_eq(v, vl, "choose")) return sm_inrule_set(r, (SmInOpt)opt, SM_INRULE_CHOOSE, 0);
    if (word_eq(v, vl, "default")) return sm_inrule_set(r, (SmInOpt)opt, SM_INRULE_DEFAULT, 0);
    if (vl > 6 && !memcmp(v, "force:", 6)) {
        s32 val = sm_inopt_parse_value((SmInOpt)opt, v + 6, vl - 6);
        if (val >= 0 && sm_inrule_set(r, (SmInOpt)opt, SM_INRULE_FORCE, val)) return true;
    }
    snprintf(err, errlen, "%s=%.*s: expected force:VALUE, default or choose", kNames[opt], (int)vl, v);
    return false;
}

int sm_inrule_parse(SmInputRule *r, const char *text, char *err, size_t errlen) { return each_kv(text, rule_kv, r, err, errlen); }

const char *sm_inrule_format(const SmInputRule *r, u8 base_mode, char *out, size_t n)
{
    size_t at = 0;
    if (n) out[0] = 0;
    for (s32 i = 0; i < SM_INOPT_COUNT && n; i++) {
        if (!sm_inrule_own((SmInOpt)i)) continue;
        u8 m = r->mode[i] < SM_INRULE_MODES ? r->mode[i] : SM_INRULE_CHOOSE;
        if (m == base_mode && (m != SM_INRULE_FORCE)) continue;
        char vb[16];
        int w = m == SM_INRULE_FORCE
                    ? snprintf(out + at, n - at, "%s%s=force:%s", at ? "," : "", kNames[i], sm_inopt_value_name((SmInOpt)i, r->value[i], vb, sizeof vb))
                    : snprintf(out + at, n - at, "%s%s=%s", at ? "," : "", kNames[i], kModes[m]);
        if (w < 0 || (size_t)w >= n - at) break;
        at += (size_t)w;
    }
    return out;
}
