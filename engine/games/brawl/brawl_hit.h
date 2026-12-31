// brawl_hit.h — Brawl's hit rules on the core hit layer (sm_hit.h; ARCHITECTURE §2.8, §4.4).
//
// Brawl splits a hit across modules (soCollisionAttackModule, soCollisionHitModule,
// soCollisionShieldModule, soCatchModule, soDamageModule, soStopModule); this file keeps that
// split as the core's phases:
//   Place:   the model is posed from the motion (brawl_skel.c); hurtbox capsules and hitbox
//            spheres go to world space, hitboxes swept from last frame's centre;
//   Grab:    catch boxes against grabbable hurtboxes (brawl_grab.c);
//   Detect:  hitboxes against hitboxes (clanks), shields, then hurtboxes (hit_detect_victim);
//   Resolve: damage, knockback, hitlag, the damage status (brawl_damage.c), shield and clank
//            outcomes, as the game's damage module and transactor do them.
// Every rule cites the function it was read from (`// ref:`, RSBE01 rev 2, BrawlFuncMap names).
#pragma once
#include "brawl_game.h"

extern const HitRules kBrawlHitRules;
extern const XgRules kBrawlXgRules;   // the cross-game boundary (sm_xhit.h)
// An XHit as the Hitbox Brawl's victim code reads (the attacker's own words when it is Brawl's).
void brawl_xg_decode(const XHit *x, Hitbox *hb);
f32 brawl_hit_radius(const World *w, const Entity *atk, const Hitbox *hb);   // the radius a hitbox is tested with (the wide rule scales a fighter's; the stored one never changes)
f32 brawl_damage_lr(const Entity *atk, const Entity *e, const Hitbox *hb);   // (soDamageModuleImpl::getDamageLr by the attack's lr kind)
void brawl_throw_fx(World *w, Entity *v, s8 attacker, const BrawlDamage *d, u32 element);   // (the Throw Applier's victim-side effects)
// Grabs across games (sm_xhit.h; brawl_grab.c, brawl_game.c).
bool brawl_xg_hold_point(const World *w, const Entity *g, Vec3 *out);
s32 brawl_xg_holding(const World *w, const Entity *g);
void brawl_xg_let_go(World *w, Entity *g, u8 how);
bool brawl_xg_capturable(const World *w, const Entity *v, const Entity *g);
bool brawl_xg_test_grab(World *w, Entity *v, const XHit *box, u32 hurt);
void brawl_xg_capture(World *w, Entity *v, const Entity *g);
void brawl_xg_thrown(World *w, Entity *v, const Entity *g, u8 dir);
Vec3 brawl_xg_hold_anchor(const World *w, const Entity *v);
void brawl_xg_held_hit(World *w, Entity *v, const XHit *h);
void brawl_xg_release(World *w, Entity *v, u8 how, const XHit *h);
void brawl_xg_egg(World *w, Entity *v, const XEggLay *lay);   // (brawl_egg.c)
void brawl_xg_lay(World *w, Entity *e, Entity *v);            // (brawl_grab.c)
void brawl_xg_held(World *w, Entity *e);
s32 brawl_ledge_held(const World *w, const Entity *e, s32 *facing);   // XgRules.ledge_held (brawl_cliff.c)
void brawl_ledge_release(World *w, Entity *e);                        // XgRules.ledge_release (brawl_cliff.c)

// Trace export (probes/dolphin/brawl_probe.c's hit fields; probes/TRACE.md §2.1).
void brawl_trace_hits(const World *w, const Entity *e, FILE *o);   // hitboxes, shield, body, hurtboxes
void brawl_trace_events(const World *w, FILE *o);                   // the tick's "events" list
void brawl_trace_fighter_hits(const World *w, const Entity *e, FILE *o);   // a fighter's record with them

// Script ops (brawl_psa.c routes them here): 06 xx collision events. `pr` are the op's (type, value)
// pairs, np of them.
void brawl_psa_collision(World *w, Entity *e, u32 ev, const u32 *pr, u32 np);

// Status change: what the collision modules reset (hitboxes, catch boxes, hurtbox states).
void brawl_hit_status_changed(World *w, Entity *e, s32 from, s32 to);

// The fighter's hurtbox states at spawn.
void brawl_hit_spawn(World *w, Entity *e);
void brawl_hit_set_body(World *w, Entity *e, u8 state);   // whole-body state with its common-effect script (flash)

// What the harness serves for "hit.contacts" (oracle feeding): one victim's traced contacts this tick.
#define BRAWL_FEED_CONTACTS 8
typedef struct BrawlContactFeed {
    u32 n;
    struct { u8 kind; s8 attacker, hitbox, other; } c[BRAWL_FEED_CONTACTS];   // SM_HEV_HIT/SHIELD/CLANK/GRAB
} BrawlContactFeed;

// The staleness multiplier of a move the attacker uses (1.05 when fresh; brawl_hit.c).
f32 brawl_stale_mul(const World *w, const Entity *atk, s32 move);
f32 brawl_element_power_mul(const World *w, const Entity *atk, u32 element);   // ... by the element alone (a throw's)
f32 brawl_hit_power_mul(const World *w, const Entity *atk, const Hitbox *h);   // a fighter's own power multiplier of a hitbox (Lucario's Aura)
// The damage hitbox h deals to a stage part (brawl_gimmick.c), as a hit on a fighter would; a logged attack's hit enters the queue.
f32 brawl_hit_stage_damage(World *w, Entity *atk, const Hitbox *h, bool push);   // push: the attack's first stage hit this frame
// A stage's own attack (grYakumono::setAttackGimmickDetails, soCollisionAttackModule on a ground): a sphere with a hit's numbers and
// no fighter behind it. Used by Green Hill's checkpoint post (its spin, brawl_gimmick.c); the stage hazards still without one name it:
// Green Hill's pieces coming back (divergence brawl.stage.greenhill-reform-hit), Norfair's lava and its walls, PictoChat's drawings.
typedef struct BrawlStageAttack {
    Vec3 pos;           // the sphere's centre (the node and the offset as placed this frame)
    f32 radius;
    f32 damage;         // the power (a stage's attack does not stale)
    s32 angle;          // the vector (361: Sakurai)
    f32 kbg, wkb, bkb;  // knockback growth, the set (weight-dependent) knockback, the base
    f32 trip, hitlag_mul, sdi_mul;
    u8 element;         // the attribute (0 normal)
    u8 shieldable;      // a shield blocks it (isShieldable)
    u16 snd;            // the hit sound's flags as a hitbox's (bits 9.. the kind, 6..7 the level: brawl_sound_hit)
} BrawlStageAttack;
// The attack on fighter e this frame, from the resolve phase (after the fighters' own hits): false when it misses, e already took a hit
// this frame, it is intangible or invincible, or its shield takes it (no shield damage nor push: divergence brawl.stage.attack-shield).
// A hit is resolved as a fighter's (knockback, hitlag, the reaction, the spark and the sound), with no attacker: the damage log's and
// the event's attacker is -1, the damage's side the sphere's (Lr_Check_Pos).
bool brawl_stage_attack_hit(World *w, Entity *e, const BrawlStageAttack *sa);
// A connecting hit of `move` enters the attacker's (or its article's credited fighter's) queue.
#define BRAWL_STALE_LEN 9
void brawl_stale_push(World *w, const Entity *atk, s32 move);
f32 brawl_fighter_move_mul(World *w, Entity *atk, const Hitbox *h, bool push);
// An attack starts (a status entered, 0C 1C): the fighter's power multiplier read from its queue now.
void brawl_pow_mul_reset(World *w, Entity *e);
void brawl_pow_mul_reset_ex(World *w, Entity *e, bool forced);   // forced: the log command's own force (0C 1C), not the status data's bit
// Grabs (brawl_grab.c): 06 0A..0F script ops, the Grab phase, the throw's hit, the capture nodes
// (from Place's bone matrices).
void brawl_psa_grab(World *w, Entity *e, u32 ev, const u32 *pr, u32 np);
void brawl_grab_phase(World *w, Entity *e);
void brawl_throw_apply(World *w, Entity *e);
void brawl_grab_nodes(World *w, Entity *e, const Mat43 *m, u32 nb);

// Slope contour (brawl_slope.c): 18 xx script ops, the status change, the update at the end of
// the fix-position phase, and the leg IK on a posed skeleton's world matrices.
void brawl_psa_slope(World *w, Entity *e, u32 ev, const u32 *pr, u32 np);
void brawl_slope_status(World *w, Entity *e, s32 status);
void brawl_slope_update(World *w, Entity *e);
void brawl_slope_ik(const World *w, const Entity *e, Mat43 *m, u32 nb);

// An attack part (a sphere moving from a0, last frame's centre, to a1) against a hurt part (the capsule b0..b1, its world ends
// as clCapsule +0x0 and +0x34 hold them): the depth the game's capsule / sphere test leaves (brawl_capsule_sphere_depth) must be
// at least BRAWL_HIT_MIN_DEPTH. A shallower contact is only logged: no damage, no hitlag, no reaction, nothing for the attacker
// (no rehit record, no "hitbox connects"), and the search goes on to the next hurt part. Only the attack / hurt pair has the
// rule (soCollisionManager's pair table, flag byte 9): shields, reflectors, absorbers, clanks, grabs and searches touch at any
// depth. ref: soCollision::check (0x807419f4: log +0x29 = depth < 0.1), soCollisionAttackModuleImpl::checkLog (0x80745df0),
// soDamageModuleImpl::notifyEventCollisionHit (0x8076981c); claims brawl.hit.shallow-contact, brawl.hit.capsule-sphere.
#define BRAWL_HIT_MIN_DEPTH 0.1F
// The depth of a contact between a capsule (b0..b1, radius rb) and a sphere of radius ra moving from a0 to a1, negative for
// none. ref: clUtil::chkCapsuleSphereSameScale (0x8070b158): the sphere at a0 against the capsule first, then the moving sphere
// against the capsule axis's point nearest the line it moves on, the depth measured at the move's point nearest that one.
f32 brawl_capsule_sphere_depth(Vec3 a0, Vec3 a1, f32 ra, Vec3 b0, Vec3 b1, f32 rb);
// Two moving spheres (radius ra from a0 to a1, radius rb from b0 to b1: each clSphere's last frame's centre +0x34 and this
// frame's +0x0) touch: last frame's spheres overlap, or the gap closes within the frame, the two moving together (their
// relative path). A touch at any depth counts (reflectors and absorbers have no shallow-contact rule). ref: clSphere::
// chkSphere (0x8070d5a0); claim brawl.reflector.moving-sphere.
bool brawl_sphere_sweep(Vec3 a0, Vec3 a1, f32 ra, Vec3 b0, Vec3 b1, f32 rb);
// A hurt part j of vic (its world ends wa..wb, its radius at the model's scale rb) against an attack sphere moving a0 -> a1: the depth of
// the game's test, brawl_capsule_sphere_depth for an evenly scaled part, chkCapsuleSphereScale's in the bone's space for one the last
// Place found scaled unevenly (BrawlExt.hnu_part).
f32 brawl_hurt_depth(const Entity *vic, u32 j, Vec3 wa, Vec3 wb, Vec3 a0, Vec3 a1, f32 ra, f32 rb);
static inline bool brawl_hurt_contact(Vec3 a0, Vec3 a1, f32 ra, Vec3 b0, Vec3 b1, f32 rb)
{
    return brawl_capsule_sphere_depth(a0, a1, ra, b0, b1, rb) >= BRAWL_HIT_MIN_DEPTH;
}

// Contacts that aren't hits (brawl_guard.c): a shield hit, a clank.
void brawl_on_shield(World *w, Entity *atk, u32 hb, Entity *vic);
void brawl_on_clank(World *w, Entity *atk, u32 hb, Entity *vic, u32 vhb);
bool brawl_test_shield(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic);
bool brawl_test_counter(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic);   // a counter's part (BrawlExt.counter), else the shield
bool brawl_test_clank(World *w, const Entity *a, const Hitbox *ha, const Entity *b, const Hitbox *hb);
void brawl_on_clank_pair(World *w, Entity *other, u32 ho, Entity *self, u32 hs);   // HitDetect.on_clank
// Resolve stages (brawl_guard.c): the shielding fighter's frame; the attacker's (hitlag, shield push).
void brawl_resolve_shield(World *w, Entity *e, HitCtx *c);
void brawl_resolve_attacker(World *w, Entity *e, HitCtx *c);

// HitEvent.game[] slots for Brawl's trace fields
// (BRAWL_EV_ITEM: an article's contact names it, its id + 1: probes/TRACE.md "attacker_item")
enum { BRAWL_EV_HITSTUN_BITS, BRAWL_EV_LR_BITS, BRAWL_EV_LEVEL, BRAWL_EV_BEFORE_X, BRAWL_EV_BEFORE_Y, BRAWL_EV_ITEM };
enum { BRAWL_HEV_DI = SM_HEV_REBOUND + 1 };   // "di" (DI applied when hitlag ends)

