// gcpad.c — GameCube pad status and the per-game local pad policy (see gcpad.h).
#include "gcpad.h"

#include <string.h>

#include "manifest.h"

bool gcpad_parse_report(const u8 *pkt, s32 n, GcRaw out[GC_PORTS])
{
    // ref: dolphin InputCommon/GCAdapter.cpp ProcessInputPayload (payload 0x21, 9 bytes per port)
    if (n != GC_REPORT_SIZE || pkt[0] != 0x21) return false;
    for (s32 i = 0; i < GC_PORTS; i++) {
        const u8 *c = pkt + 1 + 9 * i;
        GcRaw *r = &out[i];
        r->type = (c[0] & 0x10) ? 1 : (c[0] & 0x20) ? 2 : 0;
        r->b1 = c[1];
        r->b2 = c[2];
        r->sx = c[3];
        r->sy = c[4];
        r->cx = c[5];
        r->cy = c[6];
        r->l = c[7];
        r->r = c[8];
    }
    return true;
}

// ref: melee libs/dolphin/src/dolphin/pad/pad.c ClampS8, ClampU8
static s8 clamp_s8(s8 var, s8 org)
{
    if (org > 0) {
        s8 min = (s8)(-128 + org);
        if (var < min) var = min;
    } else if (org < 0) {
        s8 max = (s8)(127 + org);
        if (max < var) var = max;
    }
    return (s8)(var - org);
}

static u8 clamp_u8(u8 var, u8 org) { return (u8)(var < org ? 0 : var - org); }

static s8 centred(u8 v) { return (s8)((s32)v - 128); }

GcStatus gcpad_status(const GcRaw *raw, const GcRaw *o)
{
    // ref: pad.c SPEC2_MakeStatus (analog mode 3, Melee's default: full 8-bit sticks and triggers)
    GcStatus s;
    s.sx = clamp_s8(centred(raw->sx), centred(o->sx));
    s.sy = clamp_s8(centred(raw->sy), centred(o->sy));
    s.cx = clamp_s8(centred(raw->cx), centred(o->cx));
    s.cy = clamp_s8(centred(raw->cy), centred(o->cy));
    s.l = clamp_u8(raw->l, o->l);
    s.r = clamp_u8(raw->r, o->r);
    u16 b = 0;
    if (raw->b1 & 0x01) b |= PAD_A;
    if (raw->b1 & 0x02) b |= PAD_B;
    if (raw->b1 & 0x04) b |= PAD_X;
    if (raw->b1 & 0x08) b |= PAD_Y;
    if (raw->b1 & 0x10) b |= PAD_DLEFT;
    if (raw->b1 & 0x20) b |= PAD_DRIGHT;
    if (raw->b1 & 0x40) b |= PAD_DDOWN;
    if (raw->b1 & 0x80) b |= PAD_DUP;
    if (raw->b2 & 0x01) b |= PAD_START;
    if (raw->b2 & 0x02) b |= PAD_Z;
    if (raw->b2 & 0x04) b |= PAD_R;
    if (raw->b2 & 0x08) b |= PAD_L;
    s.buttons = b;
    return s;
}

bool gcpad_port_update(GcPort *p, const GcRaw *raw, u64 now_ns)
{
    if (!raw->type) {
        p->connected = p->has_origin = false;
        p->combo_ns = 0;
        return false;
    }
    if (!p->connected || !p->has_origin) {
        // A new connection: its first report is the origin (SI_DeviceGCAdapter: PAD_GET_ORIGIN).
        p->origin = *raw;
        p->has_origin = p->connected = true;
        p->combo_ns = 0;
        p->combo_done = false;
    }
    // X+Y+Start (b1 X 0x04, Y 0x08; b2 Start 0x01), held: a new origin (Dolphin COMBO_ORIGIN)
    bool combo = (raw->b1 & 0x0C) == 0x0C && (raw->b2 & 0x01);
    if (!combo) {
        p->combo_ns = 0;
        p->combo_done = false;
    } else if (!p->combo_ns) {
        p->combo_ns = now_ns ? now_ns : 1;
    } else if (!p->combo_done && now_ns - p->combo_ns >= GC_RECAL_NS) {
        p->origin = *raw;
        p->combo_done = true;
    }
    return true;
}

static s32 scale(s32 v, s32 num, s32 den) { return v * num / den; }

static bool s_brawl_partial = true;   // gcpad_set_brawl_partial_shield
void gcpad_set_brawl_partial_shield(bool on) { s_brawl_partial = on; }

void gcpad_triggers(s32 game, s32 l, s32 r, s32 lclick, s32 rclick, PadContrib *out)
{
    bool brawl_click = game == MGAME_BRAWL && !s_brawl_partial;
    bool full = game == MGAME_MELEE || brawl_click;   // the click alone (no ~30% shield)
    s32 at = game == MGAME_MELEE ? PAD_CLICK_ANALOG_MELEE : brawl_click ? PAD_CLICK_ANALOG_BRAWL : PAD_CLICK_ANALOG;
    // The click: the device's own bit where it has one. Melee reads that bit alone (its air dodge is
    // a digital press: ftCo_EscapeAir.c ftCo_80099A58), and so does Brawl (ipPadConfig::setupPadStatusGc turns the
    // pad's L/R/Z button bits into the shield press and reads no analog trigger); the games whose shield has no
    // analog half also take the analog value past ~30% (SSB64 shields on its digital Z; Smash 4 and Ultimate
    // shield there anyway, sm4sh_game.c / ult_game.c input_from_pad).
    bool lc = lclick > 0 || (lclick < 0 && l > at) || (!full && l > PAD_CLICK_ANALOG);
    bool rc = rclick > 0 || (rclick < 0 && r > at) || (!full && r > PAD_CLICK_ANALOG);
    if (l > out->l) out->l = l;
    if (r > out->r) out->r = r;
    if (lc) out->buttons |= PAD_L;
    if (rc) out->buttons |= PAD_R;
}

void gcpad_contrib(const GcStatus *st, s32 game, PadContrib *out)
{
    // Sticks: GameCube units are the PadFrame's for Melee, Brawl and Smash 4. SSB64 reads a full-scale
    // byte, so 80 (a GameCube game's full tilt) is scaled to its 127. Ultimate's PadFrame axis is a
    // Switch stick (127 = the Pro Controller's 32767, before the game's own curve, ult_game.c
    // ult_pad_axis_byte), and the Switch takes a GameCube stick's 100 as that full deflection (claim
    // ult.input.gc-stick-range), so 100 is scaled to 127: the game's curve does the rest.
    s32 num = 1, den = 1;
    if (game == MGAME_SSB64) num = 127, den = 80;
    else if (game == MGAME_ULTIMATE) num = 127, den = GC_ULT_STICK_FULL;
    out->sx += scale(st->sx, num, den);
    out->sy += scale(st->sy, num, den);
    out->cx += scale(st->cx, num, den);
    out->cy += scale(st->cy, num, den);
    out->buttons |= (u16)(st->buttons & (u16)~(PAD_L | PAD_R));
    gcpad_triggers(game, st->l, st->r, (st->buttons & PAD_L) ? 1 : 0, (st->buttons & PAD_R) ? 1 : 0, out);
}
