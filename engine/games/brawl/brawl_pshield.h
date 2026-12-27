// brawl_pshield.h — Link's and Toon Link's passive shield: the Hylian shield blocks weapons while they stand or crouch
// with nothing in hand (claim brawl.link.passive-shield).
//
// Wait1, SquatWait and SquatWait2 set LA-Bit 65 (Wait2 and Wait3, the idle variations, clear it) and every status
// change clears it, so it holds only in Wait and SquatWait. ftLink's (and ftToonLink's) processFixPosition override
// raises the shield module's part while the bit is set and no item is in hand, and lowers it otherwise. The part
// (group 1, on the shield's node TateN) meets weapons only: a fighter's own hitboxes pass through it. A shieldable
// weapon that touches it is stopped as by a guard; the fighter stays in his status, takes the shield's hitlag and is
// pushed back. His guard's health, Guard_Damage and shield stun stay out of it.
#pragma once
#include "brawl_game.h"

// ref: ftLink processFixPosition (vtable ftLink+0x20, ft_link.rel): raise or lower the part (after the transition check)
void brawl_pshield_fix(World *w, Entity *e);
// Fighter::notifyEventChangeStatus for Link and Toon Link: LA-Bit 65 goes with the status
void brawl_pshield_status_change(World *w, Entity *e);
// Place: the part's shape from the shield node's matrix
void brawl_pshield_place(World *w, Entity *e, const Mat43 *m, u32 nb);
// the part is up; a weapon's hitbox (swept) touches it
bool brawl_pshield_up(const Entity *e);
bool brawl_pshield_test(const Entity *vic, const Hitbox *hb);
// The fighter's frame when weapons met the part (not guarding): hitlag and the push; true if this handled the shield contacts
bool brawl_pshield_resolve(World *w, Entity *e);
