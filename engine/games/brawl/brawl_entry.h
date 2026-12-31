// brawl_entry.h — the entrance props of Brawl's match start (Fit<Name>Entry.pac): Fox's and Falco's Arwing, Mario's pipe, DK's barrel,
// Samus's ship... The game plays them beside the fighter's Entry status (research/entrances.md); here they are not sim entities but
// presentation drawn from the fighter's state, the way Kirby's props are (brawl_kirby_prop): nothing in the sim changes, so traces and
// rollback are untouched. Claim brawl.entry.prop.
#pragma once
#include "brawl_game.h"

// One fighter kind's entrance prop: Fit<pac>Entry.pac holds its animations (type 4 children: index 0 the EntryL clip, 1 EntryR) and, for
// most, its model (type 2 index 0) and textures (type 3). `etc_group` >= 0: the model is group `etc_group` of the fighter's Etc file
// (Fox's Arwing, the Blue Falcon, Peach's parasol) and the Entry file brings the textures. -1: the model is the Entry file's own.
typedef struct BrawlEntryDef {
    s32 kind;        // ftKind
    s16 etc_group;
    bool shown;      // drawn: the entry's data is understood and checked against frames
    bool turned;     // the prop plays the other side's clip with its root turned half a way round (Wario's bike, the Blue Falcon, Lucas's table, Dedede's shrine, Meta Knight's mantle)
    s16 hide_from;   // the Entry frame from which the article is hidden (its script's Article Visibility false); -1: shown to the Entry's end
    bool costume;    // `etc_group` names a group of the costume file (Fit<pac>00.pac) rather than of the Etc file: Snake's own model, Meta Knight's mantle
    s16 show[8];     // [from, to) Entry frame windows in which the article is shown (its script's Article Visibility true / false); show[1] == 0: always
    bool camo;       // drawn as the stealth camouflage (Snake's: the game's refraction look is not reproduced, a dark blue overlay stands in; divergence brawl.snake.entry-camo)
} BrawlEntryDef;
const BrawlEntryDef *brawl_entry_def(s32 kind);

// The ARC group a render-side model key uses for an entrance prop (brawl_article_model_load(kind, BRAWL_ART_GROUP_ENTRY)). Apart from the item groups of
// brawl_files.h (244..250): it was 247, Mr. Saturn's, and Peach's Vegetable drew her entrance parasol for him
#define BRAWL_ART_GROUP_ENTRY 243

// What to draw for fighter `e` now: its prop's clip (EntryR when `right`), the clip frame and where the prop's root sits.
typedef struct BrawlEntryProp { s32 kind; bool right, turned, camo; f32 frame; Vec3 pos; f32 scale; } BrawlEntryProp;   // (scale: the fighter's model scale)
bool brawl_entry_prop(const World *w, const Entity *e, BrawlEntryProp *out);
// The prop's root for fighter `e`: its place, turned by the facing the other way round (the props' x axis is the fighters' -z; a turned prop takes the
// fighter's own frame), at the fighter's model scale. The draw (models.c) and the props' own effects (brawl_vfx.c) pose the clip under it.
void brawl_entry_root(const Entity *e, const BrawlEntryProp *p, Mat43 *root);
