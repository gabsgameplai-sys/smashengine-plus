// sm_player.h — players and their bodies (ARCHITECTURE §2.9).
//
// A player is a port. World.players[port] lists the fighter bodies it owns (PlayerBodies, sm_world.h):
// the entity slot of each, which one is active, and the follow ring its partners read. Every body is an
// ordinary fighter entity whose Fighter.port is the player's and whose Fighter.role / .body say what it
// is to the player. A match that registers no bodies (a harness spawning fighters itself) behaves as
// before: each fighter is its port's only, active body.
//
// Ownership stays explicit for the frontend and the cross-game layer: a body's player is its
// Fighter.port, an article's is its owner's (Link.owner, sm_article.h), and a hit scores for the
// attacker's port whichever body dealt it. Bodies of one player never hit each other.
#pragma once
#include "sm_world.h"

// Register fighter `e` (spawned for e->fighter.port) as its player's next body in `role`. The first
// body a port gets is its active one. Returns the body index, -1 when the player has SM_PLAYER_BODIES.
s32 player_add_body(World *w, Entity *e, SmBodyRole role);
// Body i of `port`, whatever its kind now (active, dormant, out), NULL when absent.
Entity *player_body(World *w, s32 port, s32 i);
const Entity *player_body_c(const World *w, s32 port, s32 i);
// The port's active body (takes the pad; the HUD's; its KO costs a stock), NULL without bodies.
Entity *player_active(World *w, s32 port);
const Entity *player_active_c(const World *w, s32 port);
// e is its player's active body. True for a fighter whose port registered no bodies.
bool player_is_active(const World *w, const Entity *e);
// Two fighter bodies of the same player: they don't hit, grab or push each other.
static inline bool player_same(const Entity *a, const Entity *b)
{
    return a != b && a->fighter.port >= 0 && a->fighter.port == b->fighter.port;
}
// Make body `to` of `port` the active one (a FORM swap): the old active body goes dormant, `to` comes into
// play. The game carries its state over (Melee: ftCommon_8007EFC8) before or after this.
void player_set_active(World *w, s32 port, s32 to);
// The FORM a swap goes to next: the first dormant form (or the dormant leader) after the active body in
// body order (Pokemon Trainer: Squirtle, Ivysaur, Charizard, Squirtle ...), -1 without one.
s32 player_next_form(const World *w, s32 port);
// A FORM swap's common part: body `to` of src's player (src its active body) is reset to a fresh
// entity in its own slot (its character, port and role kept) at src's position and facing with src's
// damage, jumps used and input, and made the active body (src goes dormant). The game then initialises
// it the way its spawn does and carries over what else its rules carry. NULL if there is no such body.
Entity *player_form_wake(World *w, Entity *src, s32 to);
// A partner in play of `port`: the first PARTNER body that is a fighter now, NULL if none.
Entity *player_partner(World *w, s32 port);

// The follow ring: the frames of the active body its partners read, newest last.
void player_follow_push(World *w, s32 port, const FollowFrame *f);
// The frame pushed `age` pushes ago (0 = the newest).
const FollowFrame *player_follow_get(const World *w, s32 port, u32 age);
// Every frame of the ring set to f (a partner's start).
void player_follow_fill(World *w, s32 port, const FollowFrame *f);

// The generic follow, once per step before the phases (sim_step): each player whose partners belong to a
// game without GameModule.own_follow pushes its active body's raw input, and each such partner in play
// takes the one SM_FOLLOW_DELAY frames old.
void players_follow_step(World *w);
