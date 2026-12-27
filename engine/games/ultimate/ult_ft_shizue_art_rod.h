// ult_ft_shizue_art_rod.h — Isabelle's Fishing Rod (research/ultimate/status_interpreter.md section 52a). Included at the end of ult_article.h.
#pragma once

// WEAPON_KIND_SHIZUE_FISHINGROD (0x1E6, the probe's name shizue_fishingrod); FIGHTER_SHIZUE_GENERATE_ARTICLE_FISHINGROD is 12. The rod's statuses (WEAPON_SHIZUE_FISHINGROD_STATUS_KIND_*) as the trace lists them:
// START 1 (the rod in the hand, the cast), SHOOT 2 (the hook flies), REEL 3, THROW 6, END 9
// WEAPON_KIND_SHIZUE_SWING (0x1E4, shizue_swing; FIGHTER_SHIZUE_GENERATE_ARTICLE_SWING is 0x10): the model that hangs under Balloon Trip's balloons, a record behind nothing: the owner's place, its motion the up special's
enum { ULT_WK_SHIZUE_SWING = 0x1E4, ULT_SHIZUE_ARTICLE_SWING = 0x10, ULT_WK_SHIZUE_FISHINGROD = 0x1E6, ULT_SHIZUE_ARTICLE_FISHINGROD = 0x12, ULT_WS_ROD_START = 1, ULT_WS_ROD_SHOOT = 2, ULT_WS_ROD_REEL = 3, ULT_WS_ROD_THROW = 6, ULT_WS_ROD_END = 9 };

// The fighter's link event to the rod (LinkModule::send_event_nodes_struct from the Fishing Rod's statuses): the rod takes the status the owner's own status asks for
void ult_shizue_rod_event(World *w, Entity *owner);
// The owner's rod (an index into w->entities, -1 none) and an article's work float (the rod's LINE_LENGTH), for the lua natives
s32 ult_rod_find(const World *w, const Entity *owner);
bool ult_article_work_float(const World *w, const Entity *art, u32 id, f32 *out);
// Wave 37a (ult_ft_shizue_art_rod_hook.inc): the hook's height for the caught fighter's motion pick (CaptureModule::catch_node_pos_y)
bool ult_rod_catch_node_y(const World *w, const Entity *owner, f32 *y);
bool ult_rod_pull_diff(const World *w, const Entity *victim, Vec3 *diff);   // the caught fighter's stop speed in the pull
bool ult_rod_victim_held(const World *w, const Entity *victim);             // ... and its frames held through the holder's stop
bool ult_rod_thrown_place(World *w, Entity *victim);                         // ... and its place on the swing once thrown
bool ult_rod_throw_add(const World *w, const Entity *owner, f32 *add);       // ... and the damage her throw adds for the speed
// PB-W-U-ROPE: the float's place and the line's slack for drawing the line (presentation; reads the World only)
bool ult_rod_hook_place(const World *w, const Entity *rod, Vec3 *hook, f32 *slack, f32 *lead);
