// ssb64_tmpl.h — the approximate specials' template engine (ssb64_ft_tmpl.c): every fighter's
// special moves that have no traced code of their own and a generic weapon for their projectiles.
#pragma once
#include "ssb64_game.h"
#include "ssb64_rom.h"
#include "ssb64_weapon.h"

// The common special gates' entry (which = SSB64_SPECIAL_*): the fighter's template special.
bool ssb64_tmpl_special(World *w, Entity *e, s32 which, bool enter);
// The StateDef of a template status of fighter kind `fkind`, NULL if it isn't one.
const StateDef *ssb64_tmpl_state(s32 fkind, s32 status);
// Weapons: the kinds' code, which WPAttributes slot they use (0 wp_attr, 1 wp_attr2), and the
// fighter kind's attributes at match setup.
const SSB64WeaponDesc *ssb64_tmpl_weapon_desc(s32 kind);
u8 ssb64_tmpl_weapon_slot(s32 kind);
void ssb64_tmpl_load_weapons(SSB64Char *c, s32 fkind);
