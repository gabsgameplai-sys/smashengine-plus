// inputlog.c — the input log's lines (see inputlog.h).
#include "inputlog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_entity.h"

static size_t names(u32 b, const char *const *nm, s32 count, char *out, size_t n)
{
    if (!n) return 0;
    size_t k = 0;
    out[0] = 0;
    for (s32 i = 0; i < count; i++) {
        if (!(b >> i & 1u) || !nm[i]) continue;
        const int w = snprintf(out + k, n - k, "%s%s", k ? " " : "", nm[i]);
        if (w < 0 || (size_t)w >= n - k) return strlen(out);
        k += (size_t)w;
    }
    if (!k) k = (size_t)snprintf(out, n, "-");
    return k < n ? k : n - 1;
}

size_t inputlog_pad_buttons(u16 b, char *out, size_t n)
{
    static const char *const kNames[16] = { "A", "B", "X", "Y", "Z", "L", "R", "START", "DUP", "DDOWN", "DLEFT", "DRIGHT",
                                            "CUP", "CDOWN", "CLEFT", "CRIGHT" };
    return names(b, kNames, 16, out, n);
}

size_t inputlog_game_buttons(u32 b, char *out, size_t n)
{
    static const char *const kNames[16] = { "A", "B", "X", "Y", "Z", "L", "R", "START", "CU", "CD", "CL", "CR",
                                            "DU", "DD", "DL", "DR" };
    return names(b, kNames, 16, out, n);
}

size_t inputlog_adapter_port(const u8 c[9], const GcStatus *st, char *out, size_t n)
{
    char btn[96];
    inputlog_pad_buttons(st->buttons, btn, sizeof btn);
    // the status byte (gcpad_parse_report: 0x10 wired, 0x20 wireless; 0x04 the rumble cable's power)
    const char *kind = (c[0] & 0x10) ? "wired" : (c[0] & 0x20) ? "wireless" : "empty";
    const int w = snprintf(out, n, "%02x %02x %02x %02x %02x %02x %02x %02x %02x | %s%s | [%s] L %u R %u | stick %d %d C %d %d", c[0], c[1], c[2],
                           c[3], c[4], c[5], c[6], c[7], c[8], kind, (c[0] & 0x04) ? ", rumble power" : "", btn, (unsigned)st->l, (unsigned)st->r,
                           (int)st->sx, (int)st->sy, (int)st->cx, (int)st->cy);
    return w < 0 ? 0 : (size_t)w < n ? (size_t)w : n - 1;
}

size_t inputlog_pad(const PadFrame *f, char *out, size_t n)
{
    char btn[96];
    inputlog_pad_buttons(f->buttons, btn, sizeof btn);
    const int w = snprintf(out, n, "[%s] L %u R %u", btn, (unsigned)f->l, (unsigned)f->r);
    return w < 0 ? 0 : (size_t)w < n ? (size_t)w : n - 1;
}

static bool moved(s32 a, s32 b, s32 step) { return abs(a - b) >= step; }

bool inputlog_adapter_due(const u8 last[9], const u8 now[9])
{
    if (last[0] != now[0] || last[1] != now[1] || last[2] != now[2]) return true;
    for (s32 i = 3; i < 7; i++)
        if (moved(last[i], now[i], INPUTLOG_STICK_STEP)) return true;
    for (s32 i = 7; i < 9; i++)
        if (moved(last[i], now[i], INPUTLOG_TRIGGER_STEP)) return true;
    return false;
}

bool inputlog_pad_due(const PadFrame *last, const PadFrame *now)
{
    return last->buttons != now->buttons || moved(last->l, now->l, INPUTLOG_TRIGGER_STEP) || moved(last->r, now->r, INPUTLOG_TRIGGER_STEP) ||
           (now->l != last->l && now->l == 0) || (now->r != last->r && now->r == 0);
}
