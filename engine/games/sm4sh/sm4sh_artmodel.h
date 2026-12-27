// sm4sh_artmodel.h — a Smash 4 weapon's (article's) own animations, for drawing it (FRONTEND §3.5
// "Smash 4's and Ultimate's articles"). Render-side only (library sm4shrender), nothing here is sim state.
//
// The model itself is sm4sh_fighter_model_import's with the name "<fighter>/<article>"
// (fighter/<fighter>/model/<article>/c<NN>: model.nud, .nut, .vbn). Its animations are the .omo files of
// fighter/<fighter>/motion/<article>/main.pac, named "Fit<Fighter><Article>Main[<G><nn>]<Name>.omo"
// ("FitLinkBoomerangMainBoomerang.omo", "FitLinkBoomerangMainD01SpecialS2.omo") or with no name at all
// ("FitMarioFireballMain.omo": the weapon's one animation). A weapon's motion (its motion.mtable entry:
// CRC-32 of the lowercased motion name, sm4sh_motion.h) plays the animation of that name; one that has
// none plays the pack's unnamed animation, else the one named as the article ("Boomerang", "Missile"), else
// none: the model at rest (Link's arrow: its pack holds only the bow's nock and draw, which pose it in his
// hand). Many weapons have no pack (an energy shot's look is all effect, Pikachu's thunder jolt a still
// model). Tier 4 (from the files' names; claim sm4sh.model.article-motions).
#pragma once
#include "sm4sh_anim.h"
#include "sm4sh_fs.h"
#include "sm4sh_model.h"

typedef struct Sm4shArticleMotions {
    Sm4shSkeleton *sk;            // the article costume's VBN (the clips' joints)
    u32 n;
    u32 *hash;                    // [n] CRC-32 of each animation's lowercased name (0: unnamed)
    u32 *hash_air;                // [n] the same of its air form ("SpecialLwStart" -> "SpecialAirLwStart"; 0: none)
    const Clip **clip;            // [n]
    s32 dflt;                     // what a motion without an animation of its name plays, -1 none (the rest pose)
    u32 nalias;                   // motions that play an animation of another name, beyond hash[] (one animation for several motions:
    u32 alias_hash[8];            // the Leaf Shield's Shield and Fly both play SpecialLwLoopFlipL)
    s32 alias_clip[8];
} Sm4shArticleMotions;

// fighter: the owner's folder ("link"); article: the weapon's ("boomerang"). False (out empty) without a
// pack or a skeleton: the model then draws at rest.
bool sm4sh_article_motions_load(Sm4shFs *fs, const char *fighter, const char *article, s32 costume, Sm4shArticleMotions *out);
void sm4sh_article_motions_free(Sm4shArticleMotions *am);
// The animation a weapon motion plays (by its mtable hash), the default when none has its name; -1 none.
s32 sm4sh_article_motion(const Sm4shArticleMotions *am, u32 motion_hash);
// A prop's animation for its owner's motion (sm4sh_match.c kPropArticles: the props' packs name their animations as the owner's motions,
// Mario's Cape "SpecialS" / "SpecialAirS", F.L.U.D.D. "SpecialLwStart" ..): the one of the owner motion's name, else the ground one an air
// motion has no animation of its own for (Mario's SpecialAirLwHold plays the pump's SpecialLwHold); -1 none (the prop is not shown).
s32 sm4sh_article_owner_motion(const Sm4shArticleMotions *am, u32 owner_hash);
// The entrance weapon's animation (sm4sh_weapon_entry): the one named EntryL / EntryR by the side, else the single "Entry"; -1 none.
s32 sm4sh_article_entry_motion(const Sm4shArticleMotions *am, bool left);
// The model's bones' world matrices (model space) for animation k at `frame` (wrapped on its length).
// False without it (world untouched).
bool sm4sh_article_pose(const Sm4shFighterModel *m, const Sm4shArticleMotions *am, s32 k, f32 frame, RmMtx34 *world);
// The same keeping TransN's translation: an entrance weapon's flight is its root motion (the Warp Star from the sky; the place of the
// weapon stays the fighter's). Claim sm4sh.entry.root-motion.
bool sm4sh_article_pose_root(const Sm4shFighterModel *m, const Sm4shArticleMotions *am, s32 k, f32 frame, RmMtx34 *world);
