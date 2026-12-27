// ctltable.c — see ctltable.h. The rows follow research/ui/controls_plan.md §3 (the All games tab) and §4 (each game's page).
#include "ctltable.h"

#include <stdio.h>
#include <string.h>

const CtlField kCtltButtons[CTLT_BUTTONS] = { CTL_F_MAP_A, CTL_F_MAP_B, CTL_F_MAP_X, CTL_F_MAP_Y, CTL_F_MAP_Z, CTL_F_MAP_L,
                                              CTL_F_MAP_R, CTL_F_MAP_DUP, CTL_F_MAP_DDOWN, CTL_F_MAP_DLEFT, CTL_F_MAP_DRIGHT };

const char *ctlt_button_name(CtlField f)
{
    static const char *const k[] = { "A", "B", "X", "Y", "Z", "L", "R", "D-UP", "D-DOWN", "D-LEFT", "D-RIGHT", "C-STICK" };
    return f >= CTL_F_MAP_A && f <= CTL_F_MAP_CSTICK ? k[f - CTL_F_MAP_A] : "?";
}

#define B CTLT_GROUP_BUTTONS
#define G CTLT_GROUP_GAMEPLAY
static const CtltRow kDeadzone = { CTL_F_DEADZONE, B, "STICK DEADZONE", "NONE (THE GAME'S OWN)", "THIS COMPUTER: A SQUARE DEADZONE ON THE MAIN STICK, BEFORE THE GAME'S" };
static const CtltRow kRumble = { CTL_F_RUMBLE, B, "RUMBLE", "OFF", "THIS COMPUTER (STORED; NOT SENT TO PADS YET)" };

// §3: the settings every game has.
static const CtltRow kAll[] = {
    kDeadzone,
    kRumble,
    { CTL_F_CSTICK, G, "C-STICK", "EACH GAME'S", "WHAT THE C-STICK DOES; A GAME TAKES THE VALUES IT HAS" },
    { CTL_F_CSTICK_HOLD, G, "C-STICK SMASH HOLD", "EACH GAME'S", "HOLDING THE C-STICK CHARGES THE SMASH" },
    { CTL_F_TAP_JUMP, G, "TAP JUMP", "ON", "STICK UP JUMPS (EVERY GAME SHIPS IT ON)" },
    { CTL_F_BUFFER, G, "BUFFER FRAMES", "EACH GAME'S", "BRAWL, SMASH 4, ULTIMATE: 1 = NO BUFFER (SSB64 AND MELEE HAVE NONE)" },
};
// §4.1
static const CtltRow kSsb64[] = {
    kDeadzone,
    kRumble,
    { CTL_F_LAYOUT, G, "LAYOUT", "GAMECUBE", "GAMECUBE: Z GRABS, L / R SHIELD; CLASSIC N64: Z SHIELDS, R GRABS" },
    { CTL_F_CSTICK, G, "C-STICK", "SMASH (CLASSIC N64: C-BUTTONS)", "DIRECTIONAL SMASH, OR THE N64 C-BUTTONS (JUMP)" },
    { CTL_F_CSTICK_HOLD, G, "C-STICK SMASH HOLD", "NO HOLD", NULL },
    { CTL_F_TAP_JUMP, G, "TAP JUMP", "ON", NULL },
    { CTL_F_DELAY, G, "INPUT DELAY", "NONE", "THIS PLAYER ONLY: AN INPUT ACTS N FRAMES LATE, FOR PLAYERS USED TO A CONSOLE'S LAG" },
};
// §4.2
static const CtltRow kMelee[] = {
    kDeadzone,
    kRumble,
    { CTL_F_LIGHT_SHIELD, B, "LIGHT SHIELD (ANALOG)", "ON", "THIS COMPUTER: OFF, ONLY A FULL PRESS SHIELDS" },
    { CTL_F_CSTICK, G, "C-STICK", "SMASH", NULL },
    { CTL_F_CSTICK_HOLD, G, "C-STICK SMASH HOLD", "NO HOLD", NULL },
    { CTL_F_TAP_JUMP, G, "TAP JUMP", "ON", NULL },
    { CTL_F_UCF, G, "UCF 0.84", "ON (AS SLIPPI)", "THE UNIVERSAL CONTROLLER FIX: DASHBACK, SHIELD DROP, ..." },
    { CTL_F_DELAY, G, "INPUT DELAY", "NONE", "THIS PLAYER ONLY: AN INPUT ACTS N FRAMES LATE, FOR PLAYERS USED TO A CONSOLE'S LAG" },
};
// §4.3
static const CtltRow kBrawl[] = {
    kDeadzone,
    kRumble,
    // (the settings' BRAWL SHIELD until 2026-12-17: now per profile; its default is this app's partial press, not the game's click)
    { CTL_F_BRAWL_SHIELD, B, "TRIGGER SHIELD", "PARTIAL PRESS", "THIS COMPUTER: A LIGHT TRIGGER PRESS SHIELDS, OR ONLY THE CLICK AS THE GAME DOES" },
    { CTL_F_CSTICK, G, "C-STICK", "SMASH", NULL },
    { CTL_F_CSTICK_HOLD, G, "C-STICK SMASH HOLD", "NO HOLD", NULL },
    { CTL_F_TAP_JUMP, G, "TAP JUMP", "ON", NULL },
    { CTL_F_BUFFER, G, "BUFFER FRAMES", "10 FRAMES", "A PRESS COUNTS WITHIN THE LAST N FRAMES; 1 = NO BUFFER" },
    // §4.3.1: replaces BUFFER FRAMES under a pack that takes the buffer over (PM-lite does)
    { CTL_F_PACK_BUFFER, G, "BUFFER IN A PACK", "OFF", "REPLACES BUFFER FRAMES WHEN THE MATCH'S PACK TAKES THE BUFFER OVER (PM-LITE DOES)" },
    // (after BUFFER IN A PACK, which sits right under BUFFER FRAMES)
    { CTL_F_DELAY, G, "INPUT DELAY", "NONE", "THIS PLAYER ONLY: AN INPUT ACTS N FRAMES LATE, FOR PLAYERS USED TO A CONSOLE'S LAG" },
};
// §4.4
static const CtltRow kSm4sh[] = {
    kDeadzone,
    kRumble,
    { CTL_F_CSTICK, G, "C-STICK", "SMASH", NULL },
    { CTL_F_CSTICK_HOLD, G, "C-STICK SMASH HOLD", "HOLD", NULL },
    { CTL_F_TAP_JUMP, G, "TAP JUMP", "ON", NULL },
    { CTL_F_AB_SMASH, G, "A+B SMASH", "ON", "THE GAME'S OWN (IT HAS NO OPTION TO TURN IT OFF)" },
    { CTL_F_BUFFER, G, "BUFFER FRAMES", "10 FRAMES", "A PRESS COUNTS WITHIN THE LAST N FRAMES; 1 = NO BUFFER" },
    { CTL_F_DELAY, G, "INPUT DELAY", "NONE", "THIS PLAYER ONLY: AN INPUT ACTS N FRAMES LATE (SMASH 4 AND ULTIMATE ON CONSOLE: ABOUT 6-7)" },
};
// §4.5
static const CtltRow kUlt[] = {
    kDeadzone,
    kRumble,
    { CTL_F_CSTICK, G, "C-STICK", "SMASH", NULL },
    { CTL_F_CSTICK_HOLD, G, "C-STICK SMASH HOLD", "HOLD", NULL },
    { CTL_F_TAP_JUMP, G, "TAP JUMP", "ON", NULL },
    { CTL_F_AB_SMASH, G, "A+B SMASH", "ON", NULL },
    { CTL_F_SENS, G, "STICK SENSITIVITY", "THE GAME'S", NULL },
    { CTL_F_BUFFER, G, "BUFFER FRAMES", "10 FRAMES", "SPECIALS ONE FRAME LONGER; 1 = NO BUFFER" },
    { CTL_F_DELAY, G, "INPUT DELAY", "NONE", "THIS PLAYER ONLY: AN INPUT ACTS N FRAMES LATE (SMASH 4 AND ULTIMATE ON CONSOLE: ABOUT 6-7)" },
    { CTL_F_HOLD_BUFFER, G, "HOLD BUFFER", "ON", "OFF: A HELD BUTTON'S COMMAND EXPIRES AS IN SMASH 4" },
    { CTL_F_SHORTHOP_MACRO, G, "SHORT-HOP MACRO", "ON", "OFF: JUMP + ATTACK KEEPS THE JUMP BUTTON'S HEIGHT" },
};
#undef B
#undef G

typedef struct TabRows { const CtltRow *rows; s32 n; } TabRows;
#define TR(a) { a, (s32)(sizeof a / sizeof a[0]) }
static const TabRows kTabs[CTLP_TABS] = { TR(kAll), TR(kSsb64), TR(kMelee), TR(kBrawl), TR(kSm4sh), TR(kUlt) };
_Static_assert(CTLP_TABS == 6 && MGAME_SSB64 == 0 && MGAME_ULTIMATE == 4, "the tabs follow ManifestGame");

s32 ctlt_rows(s32 tab, const CtltRow **out)
{
    if (tab < 0 || tab >= CTLP_TABS) {
        *out = NULL;
        return 0;
    }
    *out = kTabs[tab].rows;
    return kTabs[tab].n;
}

const CtltRow *ctlt_row(s32 tab, CtlField field)
{
    const CtltRow *r;
    s32 n = ctlt_rows(tab, &r);
    for (s32 i = 0; i < n; i++)
        if (r[i].field == field) return &r[i];
    return NULL;
}

static bool is_map(CtlField f) { return f >= CTL_F_MAP_A && f <= CTL_F_MAP_CSTICK; }

s32 ctlt_values(s32 tab, CtlField field, s32 out[CTLT_MAX_VALUES])
{
    s32 n = 0;
    out[n++] = 0;
    if (field == CTL_F_CSTICK) {
        // the game's own list (§4): SSB64 a directional smash or its C-buttons; Melee smash (tilt: a mode §4.2 leaves to decide);
        // Brawl, Smash 4 and Ultimate their controls screens' C-stick entries
        static const u8 kAllL[] = { SM_CSTICK_SMASH, SM_CSTICK_TILT, SM_CSTICK_SPECIAL, SM_CSTICK_ATTACK, SM_CSTICK_JUMP, SM_CSTICK_SHIELD,
                                    SM_CSTICK_GRAB, SM_CSTICK_OFF };
        static const u8 kSsbL[] = { SM_CSTICK_SMASH, SM_CSTICK_CBUTTONS, SM_CSTICK_OFF };
        static const u8 kMelL[] = { SM_CSTICK_SMASH };
        static const u8 kBrwL[] = { SM_CSTICK_SMASH, SM_CSTICK_ATTACK, SM_CSTICK_SPECIAL, SM_CSTICK_JUMP, SM_CSTICK_SHIELD, SM_CSTICK_GRAB };
        static const u8 kNewL[] = { SM_CSTICK_SMASH, SM_CSTICK_TILT, SM_CSTICK_SPECIAL, SM_CSTICK_JUMP, SM_CSTICK_SHIELD, SM_CSTICK_GRAB };
        const u8 *l = kAllL;
        size_t ln = sizeof kAllL;
        if (tab == CTLP_TAB_GAME(MGAME_SSB64)) l = kSsbL, ln = sizeof kSsbL;
        else if (tab == CTLP_TAB_GAME(MGAME_MELEE)) l = kMelL, ln = sizeof kMelL;
        else if (tab == CTLP_TAB_GAME(MGAME_BRAWL)) l = kBrwL, ln = sizeof kBrwL;
        else if (tab == CTLP_TAB_GAME(MGAME_SM4SH) || tab == CTLP_TAB_GAME(MGAME_ULTIMATE)) l = kNewL, ln = sizeof kNewL;
        for (size_t i = 0; i < ln; i++) out[n++] = l[i];
        return n;
    }
    if (field == CTL_F_PACK_BUFFER) {   // off (0), the game's own, then 2.. frames (1 is off too: not offered twice)
        out[n++] = SM_INOPT_PACKBUF_GAME;
        for (s32 v = 2; v <= SM_INOPT_BUFFER_MAX && n < CTLT_MAX_VALUES; v++) out[n++] = v;
        return n;
    }
    if (field == CTL_F_DEADZONE) {   // steps of 2 stick units up to 40 (the old device screen's range)
        for (s32 v = 2; v <= 40 && n < CTLT_MAX_VALUES; v += 2) out[n++] = v;
        return n;
    }
    s32 mx = ctlp_field_max(field);
    if (is_map(field)) mx = CTL_ACT_COUNT - 1;
    for (s32 v = 1; v <= mx && n < CTLT_MAX_VALUES; v++) out[n++] = v;
    return n;
}

s32 ctlt_step(s32 tab, CtlField field, s32 v, s32 dir)
{
    s32 vals[CTLT_MAX_VALUES];
    s32 n = ctlt_values(tab, field, vals), at = -1;
    for (s32 i = 0; i < n; i++)
        if (vals[i] == v) at = i;
    if (at < 0) return vals[0];
    at += dir > 0 ? 1 : dir < 0 ? -1 : 0;
    return vals[(at % n + n) % n];
}

static void upper(char *s)
{
    for (; *s; s++)
        if (*s >= 'a' && *s <= 'z') *s = (char)(*s - 32);
        else if (*s == '_') *s = ' ';
}

const char *ctlt_value_text(s32 tab, CtlField field, s32 v, char *out, size_t n)
{
    if (field == CTL_F_PACK_BUFFER) {   // its 0 is its own default, OFF; "game default" is a value of its own here
        if (v == SM_INOPT_PACKBUF_GAME) {
            const CtltRow *b = ctlt_row(tab, CTL_F_BUFFER);
            if (b && b->game_default) snprintf(out, n, "THE GAME'S OWN (%s)", b->game_default);
            else snprintf(out, n, "THE GAME'S OWN");
        } else if (v <= 1) snprintf(out, n, "OFF (1 FRAME: NO BUFFER)");
        else snprintf(out, n, "%d FRAMES", (int)v);
        return out;
    }
    if (field == CTL_F_DELAY) {   // (0 is none: every game's own, and this row's default)
        if (v <= 0) snprintf(out, n, "OFF");
        else snprintf(out, n, v == 1 ? "1 FRAME" : "%d FRAMES", (int)v);
        return out;
    }
    if (field == CTL_F_BRAWL_SHIELD) {   // (its default is this app's, not the game's: no "GAME DEFAULT")
        snprintf(out, n, "%s", v == CTL_BRAWL_SHIELD_CLICK ? "FULL CLICK (AS THE GAME)" : "PARTIAL PRESS");
        return out;
    }
    if (v == 0) {
        if (is_map(field)) {
            snprintf(out, n, "%s", ctlt_button_default(tab, field));
            return out;
        }
        const CtltRow *r = ctlt_row(tab, field);
        if (field == CTL_F_DEADZONE) snprintf(out, n, "NONE");
        else if (!r || !r->game_default || !strcmp(r->game_default, "THE GAME'S")) snprintf(out, n, "GAME DEFAULT");
        else snprintf(out, n, "GAME DEFAULT (%s)", r->game_default);
        return out;
    }
    if (field == CTL_F_BUFFER) {
        snprintf(out, n, v == 1 ? "1 FRAME (NO BUFFER)" : "%d FRAMES", (int)v);
        return out;
    }
    if (field == CTL_F_CSTICK && v == SM_CSTICK_CBUTTONS) {
        snprintf(out, n, "C-BUTTONS");
        return out;
    }
    if (field == CTL_F_LAYOUT) {
        snprintf(out, n, "%s", v == SM_LAYOUT_GAMECUBE ? "GAMECUBE" : v == SM_LAYOUT_N64 ? "CLASSIC N64" : "?");
        return out;
    }
    ctlp_value_name(field, v, out, n);
    upper(out);
    return out;
}

const char *ctlt_button_default(s32 tab, CtlField f)
{
    const s32 g = tab - 1;   // -1 the All games tab
    switch (f) {
    case CTL_F_MAP_A: return "ATTACK";
    case CTL_F_MAP_B: return "SPECIAL";
    case CTL_F_MAP_X: case CTL_F_MAP_Y: return "JUMP";
    case CTL_F_MAP_Z: return g == MGAME_SSB64 ? "GRAB (N64 R)" : g < 0 ? "GRAB (SSB64: ITS LAYOUT)" : "GRAB";
    case CTL_F_MAP_L: return "SHIELD";
    case CTL_F_MAP_R: return g == MGAME_SSB64 ? "SHIELD (N64 Z)" : g < 0 ? "SHIELD (SSB64: ITS LAYOUT)" : "SHIELD";
    case CTL_F_MAP_DUP: return "TAUNT";
    case CTL_F_MAP_DDOWN: return g == MGAME_SSB64 ? "NOTHING" : "TAUNT";
    case CTL_F_MAP_DLEFT: case CTL_F_MAP_DRIGHT: return g == MGAME_SSB64 || g == MGAME_MELEE ? "NOTHING" : "TAUNT";
    case CTL_F_MAP_CSTICK: return "SEE C-STICK";
    default: return "NOTHING";
    }
}

const char *ctlt_tab_title(s32 tab)
{
    static const char *const k[CTLP_TABS] = { "ALL GAMES", "SSB64", "MELEE", "BRAWL", "SMASH 4", "ULTIMATE" };
    return tab >= 0 && tab < CTLP_TABS ? k[tab] : "?";
}
