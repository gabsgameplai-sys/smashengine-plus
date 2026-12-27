// ult_ft_reflet_art.h — Robin's Arcfire and Elwind (research/ultimate/status_interpreter.md section 48g). Included at the end of ult_article.h.
#pragma once

// WEAPON_KIND_REFLET_GIGAFIRE 0x11C (Arcfire, SPECIAL_S): SHOOT0 flies, RISE (a hit turns it into the pillar), BURN; the ids are the trace's statuses (1, 2, 3)
enum { ULT_WK_REFLET_GIGAFIRE = 0x11C, ULT_WS_GF_SHOOT0 = 1, ULT_WS_GF_RISE = 2, ULT_WS_GF_BURN = 3, ULT_WS_GF_VANISH = 4 };
// WEAPON_KIND_REFLET_ELWIND 0x11B (Elwind, SPECIAL_HI): SHOOT0 (the first whirlwind), SHOOT1 (the next one), LANDING (the floor under either)
enum { ULT_WK_REFLET_ELWIND = 0x11B, ULT_WS_EW_SHOOT0 = 0, ULT_WS_EW_SHOOT1 = 1, ULT_WS_EW_LANDING = 2 };
