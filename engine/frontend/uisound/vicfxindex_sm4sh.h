// vicfxindex_sm4sh.h — Smash 4's rows of the victory effects' index (vicfxindex.h) and back: the collector writes each
// effect script command the match's adapter plays (sm4sh_vfx_cmd_parse) as a row, the backend (app/vicfx_sm4sh.c) reads the
// row back into the same command. The row's columns (docs/ui/victory_fx.md, "Smash 4"):
//   effect       id the effect id (facing right), name the command, bone the joint number, off, rot (radians), scale;
//                follow 1 a follow request; end 1 ends with the motion (the request's Terminate flag);
//                raw: verb | flags << 8, the facing-left id, the random position range xyz, the random rotation range xyz (f32 bits);
//                a the colour (r | g << 8 | b << 16, 0..255) when b is 1
//   effect_stop  id the effect id (EFFECT_OFF_KIND / EFFECT_DETACH_KIND / Terminate_Graphic_Effect), b 1 a weapon script's only
//   trail        b 1 Sword_Glow: id, a its two textures, bone, off its first point; raw: verb, the second joint, its offset xyz, the
//                length; b 0 Terminate_Sword_Glow: raw verb, the frames it runs out over
//   colour       id the overlay kind (-1 Terminate_Overlays), a its change's frames; raw verb, rgb, alpha, the light's source xy
//   prop         an article made (GENERATE_ARTICLE*, a -1) or set to an action (Set_Anchored_Article_Action, a the action): id the article
//   prop_hide    Remove_Article: id the article
//   vis          a 0 the body (Visibility), 1 an item (Item_Visibility), 2 an article (Article_Visibility, id), 3 the tag; b the state
//   part         Model_Changer: a the changer, b its state; part_revert VIS_SET_DEFAULT / VIS_BACK_DEFAULT
#pragma once
#include <stdbool.h>

#include "sm4sh_vfx.h"
#include "vicfxindex.h"

// An effect / effect_stop / trail / colour row back into the command (false: not one of these).
bool vicfx_sm4sh_cmd(const VicFxEv *e, Sm4shVfxCmd *out);
