// brawl_swallow.h — the victim of an inhale (King Dedede's Inhale, later Kirby's): Swallowed, Swallowed_Drink, Swallowed_Capture,
// Swallowed_Thrown_Star, Swallowed_Thrown and Swallowed_Canceled (0xD0..0xD5, ftStatusUniqProcessSwallowed*; brawl_swallow.c).
#pragma once
#include "brawl_game.h"

enum {
    BST_SWALLOWED = 0xD0, BST_SWALLOWED_DRINK = 0xD1, BST_SWALLOWED_CAPTURE = 0xD2, BST_SWALLOWED_STAR = 0xD3, BST_SWALLOWED_THROWN = 0xD4,
    BST_SWALLOWED_CANCEL = 0xD5,
};

// Whether `status` is one of the six
bool brawl_swallow_status(s32 status);
// The held ones (Swallowed, Drink, Capture): the grabber holds the fighter (brawl_grab.c is_capture)
bool brawl_swallow_held(s32 status);
// The status machine's phases for them (called from the brawl_grab_* entry points; false: not one of them)
bool brawl_swallow_init(World *w, Entity *e, s32 status);
bool brawl_swallow_exec(World *w, Entity *e, s32 status);
bool brawl_swallow_fixpos(World *w, Entity *e, s32 status);
bool brawl_swallow_exit(World *w, Entity *e, s32 status, s32 next);
// The grabber's link events to the swallowed fighter (soLinkModuleImpl::sendEventNodes; Fighter::notifyEventLink)
void brawl_swallow_event(World *w, Entity *victim, s32 event, f32 a, f32 b, s32 star);

// Kirby's machine for the same statuses (brawl_swallow_kirby.c; the dispatch is in brawl_swallow.c, by BrawlExt.sw_kb)
bool brawl_kswallow_init(World *w, Entity *e, s32 status);
void brawl_kswallow_exec(World *w, Entity *e, s32 status);
bool brawl_kswallow_fixpos(World *w, Entity *e, s32 status);
bool brawl_kswallow_exit(World *w, Entity *e, s32 status, s32 next);
// Kirby's spit / swallow let the victim go into `star` (link event 23)
void brawl_swallow_star(World *w, Entity *victim, Entity *star, bool drink);
