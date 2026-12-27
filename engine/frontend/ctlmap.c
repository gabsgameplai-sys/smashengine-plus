// ctlmap.c — see ctlmap.h.
#include "ctlmap.h"
#include "gcpad.h"

#include <string.h>

static const u16 kBit[11] = { PAD_A, PAD_B, PAD_X, PAD_Y, PAD_Z, PAD_L, PAD_R, PAD_DUP, PAD_DDOWN, PAD_DLEFT, PAD_DRIGHT };
_Static_assert(CTL_F_MAP_DRIGHT - CTL_F_MAP_A + 1 == 11, "a map field per canonical button, A .. D-right");

#define SMASH_STICK_MIN 24   // a SMASH press with the stick inside this on both axes is A alone (no direction to push)

CtlLocalMap ctlmap_identity(void)
{
    CtlLocalMap m;
    memset(&m, 0, sizeof m);
    m.identity = true;
    return m;
}

CtlLocalMap ctlmap_resolve(const CtlProfile *p, s32 mgame)
{
    CtlLocalMap m = ctlmap_identity();
    if (!p) return m;
    bool any = false;
    for (s32 i = 0; i < 11; i++) {
        s32 v = ctlp_resolve_field(p, mgame, (CtlField)(CTL_F_MAP_A + i));
        m.act[i] = (u8)(v > 0 && v < CTL_ACT_COUNT ? v : 0);
        any |= m.act[i] != 0;
    }
    s32 dz = ctlp_resolve_field(p, mgame, CTL_F_DEADZONE);
    m.deadzone = (u8)(dz < 0 ? 0 : dz > 127 ? 127 : dz);
    m.light_shield = (u8)ctlp_resolve_field(p, mgame, CTL_F_LIGHT_SHIELD);
    m.rumble = (u8)ctlp_resolve_field(p, mgame, CTL_F_RUMBLE);
    m.layout = (u8)ctlp_resolve_field(p, mgame, CTL_F_LAYOUT);
    m.brawl_click = mgame == MGAME_BRAWL && ctlp_resolve_field(p, mgame, CTL_F_BRAWL_SHIELD) == CTL_BRAWL_SHIELD_CLICK;
    m.identity = !any && !m.deadzone && !(mgame == MGAME_MELEE && m.light_shield == SM_INV_OFF);
    return m;
}

u16 ctlmap_action_bits(s32 mgame, u8 layout, s32 act)
{
    switch (act) {
    case CTL_ACT_ATTACK: return PAD_A;
    case CTL_ACT_SPECIAL: return PAD_B;
    case CTL_ACT_JUMP: return PAD_X;
    case CTL_ACT_SHIELD: return PAD_L;   // (every game shields on L: SSB64 reads it as the N64 Z)
    case CTL_ACT_GRAB:
        // SSB64 reads the canonical Z as its shield and R as the N64 R (the grab macro: ssb64_game.c input_from_pad, claim
        // ssb64.input.grab-macro) on its classic N64 layout; its GameCube layout, the default (controls_plan.md §4.1), grabs with Z
        return mgame == MGAME_SSB64 && layout == SM_LAYOUT_N64 ? PAD_R : PAD_Z;
    case CTL_ACT_TAUNT: return PAD_DUP;
    default: return 0;   // DEFAULT (the button's own), SMASH (a macro), NONE
    }
}

static s32 iabs(s32 v) { return v < 0 ? -v : v; }

void ctlmap_apply(const CtlLocalMap *m, s32 mgame, CtlMapState *st, PadFrame *p)
{
    if (!m || m->identity) {
        if (st) st->held = 0;
        return;
    }
    if (m->deadzone && iabs(p->sx) < m->deadzone && iabs(p->sy) < m->deadzone) p->sx = p->sy = 0;
    const u16 in = p->buttons;
    u16 out = in, held = 0;
    for (s32 i = 0; i < 11; i++) {
        if (in & kBit[i]) held |= kBit[i];
        if (m->act[i]) out &= (u16)~kBit[i];   // a remapped button no longer presses its own
    }
    if (m->act[5]) p->l = 0;   // (a remapped trigger's analog travel goes with it)
    if (m->act[6]) p->r = 0;
    bool smash = false;
    for (s32 i = 0; i < 11; i++) {
        const u8 a = m->act[i];
        if (!a || !(in & kBit[i])) continue;
        if (a == CTL_ACT_SMASH) {
            if (!st || !(st->held & kBit[i])) smash = true;   // the press's first frame
        } else if (a == CTL_ACT_SHIELD) {
            out |= PAD_L;
            p->l = 255;
        } else {
            out |= ctlmap_action_bits(mgame, m->layout, a);
        }
    }
    if (smash) {
        const s32 ax = iabs(p->sx), ay = iabs(p->sy);
        if (ax >= SMASH_STICK_MIN || ay >= SMASH_STICK_MIN) {
            if (ax >= ay) p->sx = (s8)(p->sx < 0 ? -127 : 127), p->sy = 0;
            else p->sy = (s8)(p->sy < 0 ? -127 : 127), p->sx = 0;
        }
        out |= PAD_A;
    }
    if (mgame == MGAME_MELEE && m->light_shield == SM_INV_OFF) gcpad_light_shield_off(p);   // after the remap (a SHIELD action's 255 is full already; controls_plan.md §4.2)
    if (st) st->held = held;
    p->buttons = out;
    pad_sanitize(p);
}

s32 ctlmap_from_padmap(const s32 map[8], s32 deadzone, CtlProfile *p, s32 *skipped)
{
    // what the old remap's target button did, as an action (PadFrame A B X Y Z L R START)
    static const u8 kAct[8] = { CTL_ACT_ATTACK, CTL_ACT_SPECIAL, CTL_ACT_JUMP, CTL_ACT_JUMP, CTL_ACT_GRAB, CTL_ACT_SHIELD, CTL_ACT_SHIELD, 0 };
    s32 set = 0, skip = 0;
    for (s32 b = 0; b < 8; b++) {
        const s32 to = map[b];
        if (to == b) continue;
        if (b == 7 || to == 7) {   // START: no profile field
            skip++;
            continue;
        }
        const CtlField f = (CtlField)(CTL_F_MAP_A + b);
        if (ctlp_get(p, CTLP_TAB_ALL, f)) continue;
        s32 act = to < 0 || to > 7 ? CTL_ACT_NONE : kAct[to];
        if (ctlp_set(p, CTLP_TAB_ALL, f, act)) set++;
    }
    if (deadzone > 0 && !ctlp_get(p, CTLP_TAB_ALL, CTL_F_DEADZONE) &&
        ctlp_set(p, CTLP_TAB_ALL, CTL_F_DEADZONE, deadzone > CTL_DEADZONE_MAX ? CTL_DEADZONE_MAX : deadzone))
        set++;
    if (skipped) *skipped = skip;
    return set;
}
