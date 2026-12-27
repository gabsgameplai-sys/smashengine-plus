// ult_ft_gaogaen_art.h — Incineroar's Alolan Whip rope (WEAPON_KIND_GAOGAEN_ROPE 0x1BA = 442, FIGHTER_GAOGAEN_GENERATE_ARTICLE_ROPE) and the swing it drives; claims
// ult.gaogaen.rope-*, research/ultimate/status_interpreter.md section 52b. Included at the end of ult_article.h.
#pragma once

enum { ULT_WK_GAOGAEN_ROPE = 0x1BA, ULT_WS_ROPE_APPEAR = 0, ULT_WS_ROPE_WAIT = 1, ULT_WS_ROPE_BEND = 2, ULT_WS_ROPE_END_WAIT = 3, ULT_WS_ROPE_END = 4 };

// FighterSpecializer_Gaogaen::generate_rope (SPECIAL_S_THROW's main, the tick of the catch): the rope behind the holder and the victim's rope work (ult_ft_gaogaen_art.inc)
void ult_gaogaen_rope_generate(World *w, Entity *holder);
// LinkModule::send_event_nodes(holder, link, event hash): which 0 = the held fighter's THROWN event (LINK_NO_CAPTURE), 1 = the rope's (WEAPON_LINK_NO_CONSTRAINT: the throw is on its way)
void ult_gaogaen_whip_event(World *w, Entity *holder, int which);
// the held fighter's ATTACH_ROPE place: the rope's Throw_TR node (world matrix, rows = basis vectors, row 3 = place) and the offset in its frame; false without a rope
bool ult_gaogaen_rope_node(const World *w, const Entity *victim, Mat43 *out, f32 off[3]);
// the Whip's areas (the holder's lariat / lariat end / failure boxes) against the returning fighter: raises the holder's flags before its main (ult_catch_special.c tick hook)
void ult_gaogaen_whip_areas(World *w, Entity *victim, Entity *holder);
// wave 37b: the Shoulder (482) / Lariat (483) box of the holder meets the fighter it holds flying back (RETURN): the one hit a holder's box makes on its own held fighter (ult_hit.c can_target, claim ult.gaogaen.follow-hit)
bool ult_gaogaen_follow_hit(const World *w, const Entity *atk, const Entity *vic);
// the follow-up hit connected (ult_damage.c apply_hit): the held fighter goes to SHOULDER (379) / LARIAT (378)
void ult_gaogaen_follow_taken(World *w, Entity *atk, Entity *vic);
bool ult_gaogaen_follow_pair(const World *w, const Entity *atk, const Entity *vic);
bool ult_gaogaen_swing_release(const World *w, const Entity *atk, const Entity *vic);   // the Shoulder / Lariat victim leaves from its hang place
void ult_gaogaen_lariat_log(World *w, Entity *vic, s32 attacker, int phase);   // the Lariat's two logged events (ult_damage.c)
bool ult_gaogaen_lariat_status(World *w, Entity *vic, s32 attacker);   // the Lariat hit's victim status 378 in place of the damage status
bool ult_gaogaen_return_due(World *w, const Entity *victim);   // ATTACH_ROPE ends in this record: the hang is not followed to the rope's new place (claim ult.gaogaen.return-first-step)
void ult_gaogaen_whip_after(World *w, Entity *victim);   // the held fighter turns to RETURN after its ATTACH_ROPE step (ult_catch_special.c ult_special_catch_after)
