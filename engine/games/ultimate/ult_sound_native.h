// ult_sound_native.h — the sounds Ultimate's weapons, hits and shield breaks make that no fighter sound script carries (round 31a).
//
// The sim runs sound scripts for fighters only (ult_sound.h). What a weapon plays is native code of its status (the arrow's hit, the
// missile's launch and burst, the fireball's bounce) or its own sound script (the boomerang's turn), and the common hit code plays the
// victim's element sound (se_common_<fire|elec>_<s|m|l>_damage) beside the hit sound. All of it is a cosmetic event (sim_emit, nothing
// read back, no state): the weapon's rules read the status and the flags the weapon already keeps (UltArticle), never anything new.
// Claims: ult.audio.weapon-se, ult.audio.element-damage-se, ult.audio.shield-break-se (research/ultimate/claims.toml).
#pragma once
#include "sm_sim.h"

struct Hitbox;

// The end of an article's late phase, before it is despawned: its sounds by its kind and what this tick did to it.
void ult_sound_native_late(World *w, Entity *e);
// A hit's sound attribute and level (Hitbox.sound's fields) where the weapon makes its hitbox natively (no ATTACK call carried them): Link's bomb
// is a kick, Toon Link's and Young Link's a bomb. Returns the element (0 none, 1 fire, 2 electric) the native hitbox carries when its script
// gave none.
u32 ult_sound_native_hit_fix(const Entity *atk, u32 *attr, u32 *level);
// A hit connected on `victim`: the element sound beside the hit's own (attr, level as ult_sound_hit emitted them).
void ult_sound_native_hit(World *w, Entity *victim, const Entity *atk, const struct Hitbox *hb, u32 attr, u32 level, u32 native_elem);
// A fighter's status change (ult_sound_status): the shield's break and the KO.
void ult_sound_native_status(World *w, Entity *e, s32 old_status, s32 new_status);
// A motion change's native sound (Link's full bow charge: se_link_special_n04); emits only (PB-NOTES-D).
void ult_sound_native_motion(World *w, Entity *e, u64 old_kind, u64 new_kind);
