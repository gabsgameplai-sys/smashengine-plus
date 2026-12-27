// brawl_cliff.h — Brawl's ledges (cliffs): the catch test in the map correction, occupancy, the ledge
// statuses (Cliff_Catch_Move .. Cliff_Jump3), and the revival (Standby -> Rebirth).
#pragma once
#include "brawl_game.h"

enum {
    BST_CLIFF_CATCH_MOVE = 0x73, BST_CLIFF_CATCH = 0x74, BST_CLIFF_WAIT = 0x75, BST_CLIFF_ATTACK = 0x76,
    BST_CLIFF_CLIMB = 0x77, BST_CLIFF_ESCAPE = 0x78, BST_CLIFF_JUMP1 = 0x79, BST_CLIFF_JUMP2 = 0x7A,
    BST_CLIFF_JUMP3 = 0x7B, BST_REBIRTH = 0xBE,
    // the air tether (Air_Lasso_*): Zero Suit Samus's Plasma Whip and Wire at a ledge
    BST_LASSO_REACH = 0x80, BST_LASSO_HANG = 0x81, BST_LASSO_REWIND = 0x82, BST_LASSO_FAILURE = 0x83,
};

// A status change: the cliff check kind from the status data, hang data entry 0 (ref:
// soGroundModuleImpl::notifyEventChangeStatus, Fighter::notifyEventChangeStatus).
void brawl_cliff_status(World *w, Entity *e, s32 status);
// The air map correction's ledge test (ref: soGroundShapeOperatorAir::setting,
// grCollisionTest::testCliffCheck): call with the position after this frame's movement, before the
// correction (pre) and after it; sets BrawlExt.st_cliff and the ledge found.
void brawl_cliff_check(World *w, Entity *e, Vec2 pre);
// Requirement 0x39 (soGroundModuleImpl::isStCliff): a ledge was found this frame and no other player
// holds it.
bool brawl_cliff_st(World *w, Entity *e);
// Ledge occupancy (grCollisionManager's cliff hang table): take / release the ledge found.
void brawl_cliff_entry(World *w, Entity *e);
void brawl_cliff_leave(World *w, Entity *e);

// The revival operator's frame (ref: stOperatorFighterRebirth::processBegin): counts Standby's wait
// down and starts Rebirth when it has run out; true if it did.
bool brawl_rebirth_tick(World *w, Entity *e);
// GameModule.respawn: the stock rules counted a KO; the fighter goes on through (or is put into) the
// game's own KO flow. GameModule.reviving: in that flow for a counted KO, until the platform ends.
void brawl_rebirth_respawn(World *w, Entity *e);
bool brawl_rebirth_reviving(const World *w, const Entity *e);

// Ivysaur's Vine Whip as the air tether (brawl_ft_ivylasso.c), all relative to the ledge point with x outward: whether Reach's tick n has reached the
// ledge from her place, the rope's nodes for her distance on Hang's first tick, her place at tick t of Air_Lasso_Hang on a rope of n nodes from a start
// (x, y), and at tick t (0..n+1) of Air_Lasso_Rewind (n + 1: Cliff_Wait's first place)
bool brawl_ivysaur_reach_done(s32 n, f32 dx_out, f32 dy);
s32 brawl_ivysaur_nodes(f32 dist);
Vec3 brawl_ivysaur_swing(s32 n, s32 t, f32 sx, f32 sy);
Vec3 brawl_ivysaur_rewind(s32 n, s32 t);

// Link's and Toon Link's Clawshot as the air tether (brawl_ft_linklasso.c): Air_Lasso_Reach's ticks by the ledge's distance and whether a
// Reach that long is the chain's end (Failure), the chain's nodes, the place at tick t of Air_Lasso_Hang (0: the rest place) and of
// Air_Lasso_Rewind (from 0; `done`: Cliff_Wait's place), all relative to the ledge point with x outward
bool brawl_claw_tether(s32 kind);
s32 brawl_claw_reach_ticks(s32 kind, Vec2 pos, Vec2 ledge);
bool brawl_claw_reach_fails(s32 kind, s32 ticks);
s32 brawl_claw_nodes(s32 kind, Vec2 pos, Vec2 ledge);
Vec3 brawl_claw_hang(s32 kind, s32 nodes, s32 t);
Vec3 brawl_claw_rewind(s32 kind, s32 nodes, s32 t, bool *done);

// Olimar's Pikmin Chain as the air tether (brawl_ft_olilasso.c): the ticks of Air_Lasso_Reach by the ledge's distance, the rope's links and rest below the ledge, and his place at tick t
// (1..) of Air_Lasso_Hang from his start (x, y relative to the ledge point, x outward)
s32 brawl_olimar_reach_ticks(Vec2 pos, Vec2 ledge, s32 pikmin);
s32 brawl_olimar_rope_links(Vec2 pos, Vec2 ledge);
Vec2 brawl_olimar_rest(s32 links);
Vec3 brawl_olimar_swing(s32 links, s32 t, f32 sx, f32 sy);

// Olimar's Pikmin in the air tether (brawl_ft_olimar.c): the status that begins (Reach, Hang, Cliff_Wait)
void brawl_olimar_tether(World *w, Entity *e, s32 status);
void brawl_olimar_tether_cut(World *w, Entity *e);
void brawl_olimar_antenna(World *w, Entity *e);
void brawl_olimar_status_change(World *w, Entity *e, s32 old, s32 next);   // (from brawl_change_status: his Pikmin at the ledge)

// Uniq processes of the ledge and revival statuses (false if `status` isn't one of them).
bool brawl_cliff_init(World *w, Entity *e, s32 status);
bool brawl_cliff_exec(World *w, Entity *e, s32 status);
bool brawl_cliff_fixpos(World *w, Entity *e, s32 status);
bool brawl_cliff_exit(World *w, Entity *e, s32 status, s32 next);
