// ult_ft_pikmin_art_chain.h — Olimar's Chain (his grab: the Pikmin carry the catch box; claims ult.pikmin.chain-*, research/ultimate/status_interpreter.md section 52e).
#pragma once
#include "ult_game.h"

// Olimar's side (called from his status code and the grab phase)
void ult_pikmin_chain_owner(World *w, Entity *owner, s32 status);          // his status changed (CATCH 0x37 starts the Chain; CATCH_WAIT / CATCH_CUT / THROW move it on)
void ult_pikmin_chain_late(World *w, Entity *owner);                       // after the status's main: THROW began, the Pikmin take the throw's states (throw_f / _b / _hi / _lw) and the held fighter is thrown
bool ult_pikmin_chain_box(World *w, Entity *owner, UltGrabBox *g, Vec3 *p);   // the catch box rides the front Pikmin (ground and air sphere)
bool ult_pikmin_chain_hold(World *w, Entity *owner, Vec3 *joint);          // the held fighter's Rot joint hangs on the front Pikmin, not on his throw joint
void ult_pikmin_chain_main(World *w, Entity *owner);                        // CATCH's main (after the motion step): the motion rate for the Pikmin out, the hold's motion and its end
bool ult_pikmin_chain_owner_lag(const Entity *art);                       // the front Pikmin's box in the Chain's throw stops its owner with the victim
const Entity *ult_pikmin_chain_thrower(const World *w, const Entity *atk);  // the owner when atk is the front Pikmin's box of a forward / up throw: its hit on the thrown fighter is the fighter's own catch-only hit (throw numbers, 'damage' event)
bool ult_pikmin_chain_caught(World *w, Entity *owner, Entity *victim);     // the grab phase found a victim: true = Olimar stays in CATCH (the Pikmin do the catching)
bool ult_pikmin_chain_node(const World *w, const Entity *victim, Mat43 *out);   // the front Pikmin's Throw node (the thrown fighter hangs on it)
