// sm4sh_cmdwords.c — the command words of ControlModule (sys 0xE selector 0xA, categories 0 to 3) the MSC reads, in the game's bit layout.
//
// The statuses the engine runs in C read the S4_CMD_* set of sm4sh_game.c (pad_commands); the words the bytecode reads carry more than that
// set makes: the stick's flick directions (category 0 bits 27 / 28), the held-stick and flick bits of category 1, and category 2's words for
// an attack press. This file makes those, from the pad as the controller update saw it, with the lives the Cemu recordings of the pad sweeps
// show (tests/sm4sh/natives/cmd_*.txt, claims sm4sh.s414.cmd-*): a bit is set by an event (an edge) or while a condition holds (a level) and
// then stays visible for its life, in ticks counting the tick it was set on. sm4sh_msc_sys.c ORs these words into the ones it builds from the
// S4_CMD_* set. Which statuses clear which words (a status change's clear flag takes the button-made ones, the flick natives the flick ones)
// follows the same recordings.
#include "sm4sh_game.h"
#include "sm4sh_msc.h"

typedef struct CmdRule {
    u8 cat;
    u32 bit;
    u8 life;
    u8 ev;       // CE_*
    u8 clr;      // 0 stays, 1 a status change's clear flag takes it, 2 a flick native takes it
} CmdRule;

enum {
    CE_FLICK_X_POS, CE_FLICK_X_NEG, CE_FLICK_X_ANY, CE_FLICK_X_FWD, CE_FLICK_X_BACK, CE_S_FWD, CE_S_BACK,
    CE_FLICK_Y_ANY, CE_FLICK_Y_UP, CE_FLICK_Y_DN,
    CE_LV_X, CE_LV_Y_ANY, CE_LV_Y_UP, CE_LV_Y_DN, CE_REL_Y, CE_FLICK_Y_DN_FAR, CE_LV_X_OLD, CE_ESCAPE_DN, CE_PASS_DN
};

// (the thresholds: the flick crossing is the pad's 0.25 of pad_flicks; the levels use the walk / tilt stick thresholds until the recordings say more)
static const CmdRule kRules[] = {
    { 0, 0x8000000u,  13, CE_FLICK_X_POS,  2 },
    { 0, 0x10000000u, 13, CE_FLICK_X_NEG,  2 },
    { 1, 0x40u,       11, CE_FLICK_X_ANY,  1 },
    { 1, 0x4000u,     14, CE_S_FWD,        2 },
    { 1, 0x8000u,     14, CE_S_BACK,       2 },
    { 1, 0x20000u,    11, CE_S_BACK,       2 },
    { 1, 0x80u,       11, CE_LV_X,         0 },
    { 1, 0x10u,       11, CE_FLICK_Y_ANY,  2 },
    { 1, 0x10u,       10, CE_REL_Y,        2 },
    { 1, 0x100u,      11, CE_LV_Y_UP,      0 },
    // (the spot dodge's 0x10000: the stick down past common 43 within common 44 frames of its flick; the drop through's 0x200: past common 102 within
    // common 103, a slower push: mech_shield_drop_slow 404, -0.3 at 400 to -0.7 at 404, makes 0x200 alone and the guard drops through; claim sm4sh.guard.pass)
    { 1, 0x200u,      11, CE_PASS_DN,      2 },
    { 1, 0x10000u,    11, CE_ESCAPE_DN,    2 },
};
#define NRULES (sizeof kRules / sizeof kRules[0])

static inline f32 fabsf_(f32 v) { return v < 0.0F ? -v : v; }

static bool event(const Sm4shPad *p, s32 facing, u8 ev, u32 lv)
{
    f32 x = p->stick[0], y = p->stick[1], s = x * (f32)facing;
    bool fx = p->flick[0] == 0, fy = p->flick[1] == 0;
    switch (ev) {
    case CE_FLICK_X_POS: return fx && p->flick_dir[0] > 0;
    case CE_FLICK_X_NEG: return fx && p->flick_dir[0] < 0;
    case CE_FLICK_X_ANY: return fx;
    case CE_S_FWD: return s >= 0.25F && !(p->prev[0] * (f32)p->prev_facing >= 0.25F);
    case CE_S_BACK: return s <= -0.25F && !(p->prev[0] * (f32)p->prev_facing <= -0.25F);
    case CE_FLICK_X_FWD: return fx && s > 0.0F;
    case CE_FLICK_X_BACK: return fx && s < 0.0F;
    case CE_FLICK_Y_ANY: return fy;
    case CE_FLICK_Y_UP: return fy && p->flick_dir[1] > 0;
    case CE_FLICK_Y_DN: return fy && p->flick_dir[1] < 0;
    case CE_REL_Y: return fabsf_(p->prev[1]) >= 0.25F && fabsf_(y) < 0.25F;
    case CE_FLICK_Y_DN_FAR: return fy && p->flick_dir[1] < 0 && y <= -0.66F;
    case CE_LV_X: return x >= 0.2F || x <= -0.2F;
    case CE_LV_X_OLD: return x >= 0.25F || x <= -0.25F;
    case CE_ESCAPE_DN: return (lv & 1) != 0;
    case CE_PASS_DN: return (lv & 2) != 0;
    case CE_LV_Y_ANY: return y >= 0.25F || y <= -0.25F;
    case CE_LV_Y_UP: return y >= 0.25F && y > fabsf_(x);
    case CE_LV_Y_DN: return y <= -0.25F;
    default: return false;
    }
}

static void set_bits(Sm4shPad *p, u32 cat, u32 bit, u8 life)
{
    for (u32 b = 0; b < 32; b++)
        if (bit >> b & 1) {
            p->xw[cat] |= 1u << b;
            p->xl[cat][b] = life;
        }
}

static void kill_bits(Sm4shPad *p, u32 cat, u32 bit)
{
    p->xw[cat] &= ~bit;
    for (u32 b = 0; b < 32; b++)
        if (bit >> b & 1) p->xl[cat][b] = 0;
}

// Category 2's word for an attack press: which attack the stick makes of it (the recordings: neutral, forward tilt, back tilt, up, down,
// the smashes, the grab by a guarded attack or the grab button).
static u32 attack_word(World *w, Entity *e, const Sm4shPad *p)
{
    s32 facing = e->posture.facing;
    f32 x = p->stick[0], y = p->stick[1], s = x * (f32)facing, ax = x < 0.0F ? -x : x;
    f32 dash = sm4sh_cp(w, e, SM4SH_CP_DASH_STICK_X);
    if ((p->button & 0x8) != 0) return 0x1603C0u;   // a guarded attack: the grab
    if (p->ab_chord) return y >= sm4sh_cp(w, e, 58) ? 0x4004u : y <= sm4sh_cp(w, e, 60) ? 0x10008u : 0x1002u;   // A + B: the smash the stick picks (pad_ab_chord, claim sm4sh.input.ab-smash)
    if (ax >= dash && (f32)p->flick[0] < sm4sh_cp(w, e, SM4SH_CP_DASH_FLICK_X)) return 0x1002u;
    if (y >= sm4sh_cp(w, e, 58) && (f32)p->flick[1] < sm4sh_cp(w, e, 59)) return 0x4004u;
    if (y <= sm4sh_cp(w, e, 60) && (f32)p->flick[1] < sm4sh_cp(w, e, 61)) return 0x10008u;
    if (ax < sm4sh_cp(w, e, 49) && y < sm4sh_cp(w, e, 52) && y > sm4sh_cp(w, e, 53)) return 0x40280u;
    if (sm_absf(y) > ax) return y > 0.0F ? 0x4010u : 0x10020u;
    return s >= 0.0F ? 0x40480u : 0x81100u;
}

// The stick-made commands of pad_commands (dash, turn, turn dash, the stick jump): their words keep to themselves, with the command life, and a
// status change's clear flag leaves them (only the flick natives take them).
void sm4sh_cmdwords_s4(Sm4shPad *p, u32 set, u8 life)
{
    if (set & S4_CMD_DASH) set_bits(p, 0, 0x20000u, life);
    if (set & S4_CMD_TURN) set_bits(p, 0, 0x40000u, life);
    if (set & S4_CMD_TURN_DASH) set_bits(p, 0, 0x80000u, life);
    if (set & S4_CMD_JUMP) set_bits(p, 0, 0x100000u, life);
}

// The lives run down first thing in a tick: a bit set this tick shows for its whole life.
void sm4sh_cmdwords_age(Sm4shPad *p)
{
    for (u32 c = 0; c < 4; c++)
        for (u32 b = 0; b < 32; b++)
            if (p->xl[c][b] && --p->xl[c][b] == 0) p->xw[c] &= ~(1u << b);
}

void sm4sh_cmdwords_update(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    Sm4shPad *p = &x->pad;
    p->cmd_changed = event(p, e->posture.facing, CE_FLICK_X_ANY, 0) || event(p, e->posture.facing, CE_FLICK_Y_ANY, 0) ||
                     event(p, e->posture.facing, CE_S_FWD, 0) || event(p, e->posture.facing, CE_S_BACK, 0);
    const f32 fy = (f32)p->flick[1];
    const u32 lv = (p->stick[1] <= sm4sh_cp(w, e, 43) && fy < sm4sh_cp(w, e, 44) ? 1u : 0u) |
                   (p->stick[1] <= sm4sh_cp(w, e, 102) && fy < sm4sh_cp(w, e, 103) ? 2u : 0u);
    for (u32 i = 0; i < NRULES; i++)
        if (event(p, e->posture.facing, kRules[i].ev, lv)) set_bits(p, kRules[i].cat, kRules[i].bit, kRules[i].life);
    // an attack press: category 2's word (button-made: a clear flag takes it)
    u8 life = sm4sh_cmd_life(w, e);
    if (p->trigger & 0x1) set_bits(p, 2, attack_word(w, e, p), life);
    // the guard press, and the grab button (an attack press with the catch word, claim sm4sh.s414.cmd-words)
    if (p->trigger & 0x8) set_bits(p, 0, 0x400000u, life);
    if (p->trigger & 0x10) {
        set_bits(p, 0, 0x1u, life);
        set_bits(p, 2, 0x1603C0u, life);
    }
    p->prev_facing = (s8)e->posture.facing;
}

// A status change's clear flag, or ControlModule's clear: the words the buttons made go (their rules carry clr 1; category 2 wholly).
void sm4sh_cmdwords_clear(Sm4shPad *p)
{
    for (u32 i = 0; i < NRULES; i++)
        if (kRules[i].clr == 1) kill_bits(p, kRules[i].cat, kRules[i].bit);
    kill_bits(p, 2, 0xFFFFFFFFu);
    kill_bits(p, 0, 0x400000u | 0x1u);
}

// The flick natives (sys 0xE selectors 0x2719 / 0x271A): the dash, the turn and the jump consume the flick.
void sm4sh_cmdwords_flick_reset(Sm4shPad *p, u32 axis)
{
    (void)axis;
    for (u32 i = 0; i < NRULES; i++)
        if (kRules[i].clr == 2) kill_bits(p, kRules[i].cat, kRules[i].bit);
    kill_bits(p, 0, 0x20000u | 0x40000u | 0x80000u | 0x100000u);
}
