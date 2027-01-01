// sm_xhit.h — the cross-game hit boundary (research/crossgame.md §2, ARCHITECTURE §2.8).
//
// Same-game pairs run their game's own detection and resolution. A pair of fighters of two games
// (or of one game, under the loopback rule: MatchRules.xg_loopback) goes through this boundary
// instead, so neither game's code ever reads or writes the other's state:
//
//   Detect (the victim's, hit_detect_victim):
//     1. The attacker's game describes each of its hitboxes that may touch the victim this frame as
//        an XHit (XgRules.out): damage after its own staling, knockback values, the element in the
//        shared enum, the hitbox's shape in the victim's units, which side the victim is sent to,
//        and its own opaque words (for the loopback only).
//     2. Clanks: the victim's hitboxes described the same way; a clank happens when both sides are
//        clank-capable in their own games (XHF_CLANK: each game's own situation rule); each side's
//        game then decides its own outcome from the other's priority (XgRules.clank).
//     3. The victim's shield, then its hurtboxes, each tested by the victim's game on the XHit's
//        shape (XgRules.test_shield / test_hurt), the contact taken in by the victim's game
//        (XgRules.in) into its own per-frame damage state, which its Resolve consumes with native
//        contacts in one order.
//     4. What the attacker's side gets (the record that stops its hitbox group, the damage dealt,
//        its hitlag and shield push when the games differ) goes back to the attacker's game through
//        xg_back -> XgRules.back.
//   Resolve: each game resolves its own entities. The XHits of the frame stay in World.xhits
//   (cleared every step), named by HitEvent.xg and by the games' damage logs.
//
// Who decides what (crossgame.md §2.3): the attacker's game its damage, staling and which of its
// hitboxes apply; the victim's game knockback, hitstun, launch, DI, SDI, shield and its own hitlag;
// under MatchRules.xg_hitlag = VICTIM (the default) also the attacker's hitlag (the hitlag it would
// give an attacker of its own game), under LONGER both freeze for the longer of the two games'.
//
// Grabs (M7c, crossgame.md §2.10, §12): the grabber's game finds and drives the grab. Its grab search asks
// the victim's game for the body's geometry and consent (xg_grab_reach: XgRules.test_grab, capturable) and
// commits through xg_capture, which applies xgame.grab_priority and asks the victim's game to put the
// fighter in its own captured pose (XgRules.capture). While held, the victim is the boundary's: world_step
// skips its Act, Move and Collide (XgRules.held advances its pose), pins it to the hold point the grabber's
// game publishes (XgRules.hold_point) before placing it, and hits from its holder are pummels (damage only,
// XgRules.held_hit). The grabber's game ends the hold: a throw is an XHit the victim's game launches with
// (xg_throw -> XgRules.release THROW), a cut or drop lets it go (xg_let_go). The boundary checks each hold
// after Late (xg_holds_step): a victim its own game took out of the captured pose (a third party's hit, a
// KO) frees the grabber (XgRules.let_go), a grabber that stopped holding (hit, KO, off the floor) drops the
// victim, and the grab timer (the grabber's game's formula, XgRules.hold_timer, or a generic one) counts the
// victim's mashing.
//
// Projectiles (M7c, crossgame.md §2.11): an article of one game and a fighter of another meet through
// xg_detect_pair like two fighters (the article's game describes its hitboxes in `out`, the fighter's takes
// them in), after the fighter's reflector (article_reflect with the reflector's multipliers; the article's
// game applies it, the reflector's game reacts through XgRules.reflected) and absorber (article_absorb).
// Two games' articles meet in xg_detect_articles (each side's own clank rule).
#pragma once
#include "sm_hit.h"

typedef struct World World;
typedef struct Entity Entity;
struct XEggLay;

// --- the shared element enum (crossgame.md §2.5) ----------------------------------------------------
// Open-ended. Each game maps its own ids in (out) and back (in); an id with no shared meaning goes to
// SM_EL_OPAQUE | its id, which only its own game reads back (the loopback), and every other game treats
// as NORMAL. The gameplay effect is the victim's game's.
enum {
    SM_EL_NORMAL, SM_EL_FIRE, SM_EL_ELECTRIC, SM_EL_SLASH, SM_EL_COIN, SM_EL_ICE, SM_EL_NAP, SM_EL_SLEEP,
    SM_EL_GRAB, SM_EL_BURY, SM_EL_CAPE, SM_EL_INERT, SM_EL_DISABLE, SM_EL_DARK, SM_EL_SCREWBALL, SM_EL_FLOWER,
    SM_EL_LEADEAD, SM_EL_COUNT,
    SM_EL_OPAQUE = 0x8000,   // | the attacker game's own id
};

// XHit.flags
enum {
    XHF_GROUND = 1u << 0,       // the attacker's rule let it touch this target's situation (informative)
    XHF_AIR = 1u << 1,
    XHF_CLANK = 1u << 2,        // clank-capable in its own game against this target this frame
    XHF_REBOUND = 1u << 3,      // a clank can send its owner into its rebound (its own game decides)
    XHF_NO_HITLAG = 1u << 4,
    XHF_FLINCHLESS = 1u << 5,
    XHF_DIRECT = 1u << 6,
    XHF_REFLECTABLE = 1u << 7,
    XHF_ABSORBABLE = 1u << 8,
    XHF_INERT = 1u << 9,        // touches without dealing anything (Melee's inert element)
    XHF_PHANTOM_SEEN = 1u << 10,// this hitbox already phantomed this target (Melee: HitCapsule.victims_2)
    XHF_HOLDING = 1u << 11,     // its fighter is holding (a grab being resolved: Melee's x221B_b5)
    XHF_HOLDS_TARGET = 1u << 12,// its fighter holds this target
    XHF_SHIELDABLE = 1u << 13,  // an article's hitbox a shield stops (fighters' always are)
    XHF_ARTICLE = 1u << 14,     // the attacker is an article (a projectile): XHit.credit is its owner's fighter
    XHF_THROW = 1u << 15,       // a throw's hit (xg_throw): no hitlag, the victim's game launches it as thrown
    XHF_DEFERRED = 1u << 16,    // a hit found before a same-frame grab (xgame.grab_priority BOTH), delivered in
                                // Detect; nothing goes back to its attacker (held by then)
};

// Contacts
enum { SM_XC_HIT = 1, SM_XC_SHIELD, SM_XC_CLANK, SM_XC_PHANTOM, SM_XC_TOUCH, SM_XC_REFLECT, SM_XC_ABSORB, SM_XC_PENDING };

// One hitbox of one entity as it would touch one target this frame. Plain data, the target's units.
typedef struct XHit {
    u8 contact;                  // SM_XC_* once taken in (0 while a candidate)
    u8 game;                     // the attacker's GameId
    s8 attacker;                 // its entity index
    s8 credit;                   // the fighter the hit is credited to (Melee: a thrown fighter's thrower)
    s8 target;                   // the entity it would touch
    s8 hitbox;                   // the attacker's hitbox slot
    u8 group;                    // its hit group
    s8 self;                     // its index in World.xhits once stored (-1 a candidate)
    u16 element;                 // SM_EL_*
    s16 angle;                   // degrees, 361 = the Sakurai angle (the victim's game's rule); other
                                 // specials are the attacker game's and a foreign victim reads the number
    u32 flags;                   // XHF_*
    f32 damage;                  // percent to add, after the attacker's staling and multipliers
    f32 kb_damage;               // the `d` of the knockback formula (Melee: the unstaled damage)
    f32 kbg, bkb, wkb;           // growth, base, set knockback
    f32 kb_mul;                  // attacker-side knockback multiplier (1: none in Melee or Brawl)
    f32 hitlag_mul, sdi_mul;     // per-hitbox multipliers (Brawl's; 1 in Melee)
    f32 shield_damage;           // added to damage on shields (every game's convention)
    f32 trip;                    // trip chance (Brawl)
    f32 dir;                     // which side the attacker is on from the target: -1 left, +1 right
                                 // (the target is launched toward -dir; a victim facing the hit faces dir)
    f32 priority;                // clank strength: the damage its own game compares
    Vec3 pos, pos_prev;          // swept centre (target's units)
    f32 radius;
    s32 hitlag;                  // the hitlag the attacker's game would give this contact (xg_hitlag LONGER),
                                 // as H: the fighter moves again on the H-th tick after the hit's (Melee's
                                 // and Brawl's fighter.hitlag, Ultimate's hitstop frames)
    u32 native[4];               // the attacker game's own words: read back only by its own game
} XHit;

// What the victim's game hands back to the attacker's.
typedef struct XHitResult {
    u8 contact;                  // SM_XC_HIT, _PHANTOM, _SHIELD, _TOUCH
    u8 record;                   // SM_REC_* the contact is (a TOUCH: what it touched)
    u8 cross;                    // the games differ: hitlag and push below apply (set by xg_back)
    u8 counted;                  // a HIT the victim took (not intangible, not armoured): it stales
    s32 dealt;                   // the damage dealt as the victim's game counts it (an integer)
    s32 hitlag;                  // cross: the attacker's hitlag, as H (XHit.hitlag; -1: none)
    f32 push_x;                  // cross: the attacker's push off a shield, signed x speed (0: none)
    f32 hitlag_min;              // the victim's shield asks both sides for at least this hitlag (Melee)
    f32 native[2];               // same game: the victim game's own words for its own attacker side
} XHitResult;

// A game's side of the boundary (GameModule.xg).
typedef struct XgRules {
    u8 clank_later_only;         // this game tests a clank pair once, from the later entity
    u8 ledge_trump;              // its catch may take a ledge another fighter holds (Smash 4, Ultimate):
                                 // under xgame.ledge_trump TRUMP it takes one another game's fighter holds
    u8 _pad[2];
    // Attacker side. `out`: every hitbox of `atk` that may touch `target` this frame (active, not a grab
    // box, its game's target rules, its records say it hasn't touched target), each described in
    // out[slot]; returns their mask. Pure: no writes.
    u32 (*out)(World *w, const Entity *atk, const Entity *target, XHit *out);
    // The victim's game's outcome for one of atk's hitboxes (h): record it, count what was dealt, and
    // when r->cross take the hitlag and push.
    void (*back)(World *w, Entity *atk, const XHit *h, const XHitResult *r);
    // Victim side: the shape tests on the XHit (the victim's own geometry), the contact taken in (a
    // HIT on hurtbox `hurt`, or a SHIELD), and one side of a clank (`tester`: the victim whose Detect
    // found it, which logs it as its game does).
    bool (*test_shield)(World *w, Entity *vic, const XHit *h);
    bool (*test_hurt)(World *w, Entity *vic, const XHit *h, u32 hurt);
    bool (*test_clank)(World *w, const XHit *mine, const XHit *theirs);
    void (*in)(World *w, Entity *vic, const XHit *h, u8 contact, u32 hurt);
    void (*clank)(World *w, Entity *self, const XHit *mine, Entity *other, const XHit *theirs, bool tester);
    // Ledges (crossgame.md §1.5): the stage line whose end this fighter holds, and which way it faces
    // there (a line's left end is held facing right, +1), or -1. For the shared holder query below.
    s32 (*ledge_held)(const World *w, const Entity *e, s32 *facing);
    // Another game's catch took the ledge this fighter holds (xg_ledge_trump): its own game lets go, into
    // its trumped reaction where it has one (Smash 4, Ultimate), else its ledge fall with its regrab
    // lockout (crossgame.md §1.5).
    void (*ledge_release)(World *w, Entity *e);
    // The fighter's hitlag left, as H (the convention of XHit.hitlag and XHitResult.hitlag): it moves again
    // on the H-th tick from now; 0 or 1, not frozen. For the pairing invariant (xgamesim).
    s32 (*hitlag_left)(const World *w, const Entity *e);
    // Body push (crossgame.md §1.6): the x extent this fighter pushes others with this frame, in its own
    // units, or false when it pushes nobody (airborne, captured, out of play: its game's own conditions).
    // NULL: the core's stand-in (grounded: its collision diamond's width). Each game's jostle takes other
    // games' bodies through xg_jostle_other and computes its own push from them.
    bool (*jostle_box)(const World *w, const Entity *e, f32 *lo, f32 *hi);

    // --- grabs (crossgame.md §2.10; M7c) -------------------------------------------------------------------
    u8 grab_priority;            // this game's own grab-vs-hit rule on one frame (SM_XG_GRAB_WINS / _BOTH):
                                 // xgame.grab_priority GRABBER's answer when this game grabs
    // Projectiles (crossgame.md §2.11; M7c). `articles`: `out` describes an article attacker too (its own
    // damage and staling, XHF_ARTICLE, XHF_REFLECTABLE / ABSORBABLE / SHIELDABLE) and `back` takes its outcome
    // (the article's own record: it ends, bounces or pierces in its game's Resolve). `articles_loopback`: its
    // articles go through the boundary in the loopback too (its own articles on its own fighters).
    u8 articles, articles_loopback;
    u8 _pad2;
    // Victim side. May another game's grabber catch this fighter now (not intangible, not held, not in a state
    // its game makes uncatchable)? NULL: never (its fighters aren't caught across games).
    bool (*capturable)(const World *w, const Entity *vic, const Entity *grabber);
    // Its own geometry against a grab box described as an XHit (its units): does the box reach hurtbox `hurt`
    // as this game's grab test would (its grabbable parts, its shape test)? NULL: test_hurt on grabbable
    // NORMAL hurtboxes.
    bool (*test_grab)(World *w, Entity *vic, const XHit *box, u32 hurt);
    // Put the fighter in its own captured pose for another game's grabber: its capture state and animation,
    // hitboxes, shield and reflector off, no link to the grabber (the boundary holds the pair). Its sm.id
    // afterwards is the held state: any change means its game let it go.
    void (*capture)(World *w, Entity *vic, const Entity *grabber);
    // While held, in place of its Act: advance the captured animation (NULL: the pose stays).
    void (*held)(World *w, Entity *vic);
    // The holder has begun a throw in direction `dir` (XTHROW_*): the fighter's own thrown status and animation in place of the
    // captured pose (its game's Thrown F / B / Hi / Lw, as its own game's thrower would play them on it), still pinned to the
    // hold point until the release (XgRules.held advances it). Its sm.id afterwards is the held state. NULL: the captured pose
    // stays through the throw.
    void (*thrown)(World *w, Entity *vic, const Entity *grabber, u8 dir);
    // The point of the fighter the grabber's hold point holds (its XRotN or rot joint), as an offset from its
    // position in its own units. NULL: the middle of its collision diamond.
    Vec3 (*hold_anchor)(const World *w, const Entity *vic);
    // The boundary pinned it (a new position, before its Place): whatever of its own mirrors the position
    // (Melee's root joint). NULL: nothing.
    void (*pinned)(World *w, Entity *vic);
    // A hit from its holder while held (a pummel, or any of the holder's hitboxes): the damage only, its own
    // way (rounding, clamp); no reaction.
    void (*held_hit)(World *w, Entity *vic, const XHit *h);
    // The hold ended: XREL_THROW launches it with h (its own knockback, weight and hitstun, as thrown: no
    // hitlag), XREL_CUT (a grab break) and XREL_DROP (the holder was hit or left) let it go into its own
    // release or fall. Called from whatever phase the grabber's game ends the hold in.
    void (*release)(World *w, Entity *vic, u8 how, const XHit *h);
    // Another game's Yoshi laid it as an egg (xg_egg; the hold is over): its own game's egg, as its own Yoshi's egg would
    // take it (its egg status and hurtbox, its timer, mash, the egg's hits and the break), laid by `lay` (the layer's
    // place and facing in this game's units, the lay's hit: its damage only). NULL: it has no egg of its own, and is let
    // go as a drop (XREL_DROP) after the damage.
    void (*egg)(World *w, Entity *vic, const struct XEggLay *lay);
    // Grabber side. The hold point in its own units: the joint its own held fighters follow (SSB64's
    // joint_itemheavy_id, Melee's grab joint, Brawl's and Smash 4's ThrowN, Ultimate's throw). False: the held fighter
    // stays where it is (a cling: the grabber's game moves the grabber onto it, xg_hold_anchor_at).
    bool (*hold_point)(const World *w, const Entity *g, Vec3 *out);
    // The entity this fighter holds in a holding state (catching, pummelling, throwing before the release),
    // else -1. The boundary drops a held fighter its holder no longer holds.
    s32 (*holding)(const World *w, const Entity *g);
    // The fighter it held is gone (a third party's hit, its mash, its KO): leave the holding state its own
    // way (Melee's CatchCut; the others' wait or fall), dropping its own link.
    void (*let_go)(World *w, Entity *g, u8 how);
    // Its grab timer for this victim: frames' worth, the per-frame decrease and each mash's (Melee's formula
    // over the victim's percent). False: none (SSB64's grabber throws on its own timer). NULL: the generic
    // stand-in (xg_hold_timer_generic), for the games whose own timer isn't simulated.
    bool (*hold_timer)(const World *w, const Entity *g, const Entity *vic, f32 *frames, f32 *dec, f32 *mash);
    // Runtime pieces (sm_piece.h): the damage hitbox `hb` of `atk` (a fighter or an article) deals any target,
    // after its own staling and multipliers, for a piece it strikes. NULL: the hitbox's damage.
    f32 (*piece_damage)(World *w, const Entity *atk, u32 hb);
    // Reflector side: this fighter's reflector turned (or its absorber took) another game's article h: its own
    // reaction (Fox's reflector hit state; an absorber's heal).
    void (*reflected)(World *w, Entity *e, const XHit *h, bool absorbed);
    // Reflector side: does another game's article box h (described in this game's units) meet this fighter's reflector or absorber
    // now, by its own geometry? SM_RFL_REFLECT, SM_RFL_ABSORB, or 0. NULL: the shared Reflector (Hits.reflect: mode, pos, radius).
    u8 (*test_reflect)(World *w, Entity *e, const XHit *h);

    // --- hit sounds across games (crossgame.md §2.13; cosmetic: events only, never read by the rules) -------------
    // Attacker side. The shared kind and level of this game's hit h (atk: its entity; h->hitbox -1: a throw's hit), read from
    // its own hitbox's sound fields: xsnd(SM_SK_*, SM_SL_*), or 0 when it has none (the boundary then derives one from the
    // element and the damage, xg_sound_guess).
    u32 (*sound_kind)(const World *w, const Entity *atk, const XHit *h);
    // Play one of this game's hit sounds on `emitter`. native: h is this game's own (atk its entity), and it plays the sound
    // its own hitbox names, exactly as at home; otherwise the sound of shared kind and level `ks` (xsnd) by its own table.
    // False: it has nothing for it (no sound, an unknown id). The events go out as this game's (xg_sound_hit sets their game).
    bool (*play_hit)(World *w, Entity *emitter, const Entity *atk, const XHit *h, bool native, u32 ks);
    // Play this game's clank sound on `e` (its own fighter or article; mine / theirs: the two hitboxes). NULL: it has none.
    void (*play_clank)(World *w, Entity *e, const XHit *mine, const XHit *theirs);
} XgRules;

// How a hold ends for the held fighter (XgRules.release) and the holder (XgRules.let_go).
enum { XREL_THROW = 1, XREL_CUT, XREL_DROP };

// --- hit sounds across games (research/crossgame.md §2.13) ---------------------------------------------------
// The rule: the game that owns the thing making the sound plays it. A hit on a body plays the attacker's game's own hit sound
// for its hitbox (XgRules.play_hit, native) where the victim's game played its own before; the victim's game keeps its
// victim-side sounds (the damage voice, KO, a hit on an invincible body). A shield contact, a shield break and a perfect
// shield are the shield owner's; a grab, a pummel and a throw's hit the grabber's (pummels and throws are played here, by
// the boundary); a clank one sound only, the stronger hit's game's (a tie: the tester's); a reflect or absorb the
// reflector's game's. An article plays as its own game. Same-game pairs (the loopback too) never come here.
//
// The shared sound kinds: each game maps its own sound ids to them (XgRules.sound_kind) and back (play_hit, native false).
// Used only where the attacker's game has no hit sound of its own for the hitbox, and by the other routings below.
enum {
    SM_SK_NONE,       // no sound (a hitbox whose game plays none)
    SM_SK_PUNCH, SM_SK_KICK, SM_SK_SLASH, SM_SK_FIRE, SM_SK_ELECTRIC, SM_SK_ICE, SM_SK_MAGIC, SM_SK_COIN, SM_SK_BAT,
    SM_SK_FAN,        // a paper fan (Peach's Harisen, the SSB64 fan)
    SM_SK_HEAVY,      // a hammer, a heavy blunt hit (Dedede's, the Hammer item, Ultimate's HEAVY)
    SM_SK_WATER, SM_SK_BOMB, SM_SK_COUNT
};
enum { SM_SL_S, SM_SL_M, SM_SL_L, SM_SL_LL };   // the shared levels: small .. extra large
static inline u32 xsnd(u32 kind, u32 level) { return (kind & 0xFFu) | (level & 3u) << 8; }
static inline u32 xsnd_kind(u32 ks) { return ks & 0xFFu; }
static inline u32 xsnd_level(u32 ks) { return (ks >> 8) & 3u; }
// Who plays a cross-game hit's sound (the frontend's setting "Cross-game hit sounds"; presentation only, never in the World):
// the attacker's game (default), the victim's game (by the shared kind), or the stage's game (by the shared kind).
enum { SM_XS_ATTACKER = 0, SM_XS_VICTIM = 1, SM_XS_STAGE = 2, SM_XS_COUNT };
void xg_sound_set_mode(u32 mode);
// The shared kind and level of a hit as the attacker's game names it (XgRules.sound_kind), else derived from its element
// (fire, electric, slash, ice, magic for dark) and damage (S under 5, M under 10, L under 17, LL above).
u32 xg_sound_of(const World *w, const XHit *h);
u32 xg_sound_guess(const XHit *h);
// A cross-game hit h on vic's body (or a pummel, or a throw's hit): its sound, by the routing above. The victim's game calls
// it where it played its own hit sound (and keeps its own for an invincible body); a same-game h plays nothing here.
void xg_sound_hit(World *w, Entity *vic, const XHit *h);
// A cross-game clank between e's hitbox `mine` and the other's `theirs`: does e's game play the clank's one sound (the
// stronger hit's game; a tie: the tester's)? Every game's own clank sound for e is muted for the tick after a cross clank
// it lost (xg_clank_muted), so the game's status-driven clank sounds stay one.
bool xg_clank_sound_mine(const XHit *mine, const XHit *theirs, bool tester);
bool xg_clank_muted(const World *w, const Entity *e);

// --- the frame's XHits (World.xhits) -------------------------------------------------------------------
#define SM_XHITS 32
typedef struct XHitLog {
    u32 n;
    XHit h[SM_XHITS];
} XHitLog;

// --- the holds across games (World.xholds, M7c) ------------------------------------------------------------
#define SM_XHOLDS 8
typedef struct XHold {
    s8 holder, held;             // entity indices; held -1: a free slot
    u8 timed;                    // the grab timer runs (the grabber's game has one, or the stand-in)
    u8 buttons;                  // the held player's mash buttons last frame (SM_BTN_A..Z), for edges
    s32 held_state;              // the held fighter's sm.id once captured: any other means its game let go
    f32 timer, dec, mash;        // grab timer: left, per frame, per mash
    s8 side_x, side_y;           // its stick's side last frame (-1, 0, +1): a flick is a mash
    u8 carry;                    // a command grab's hold (xg_hold_carry): pinned in height too, carried off the floor
    u8 hide;                     // the held fighter isn't drawn (xg_hold_hide: inside its holder, an Inhale's mouthful)
    u8 ride;                     // carried on top: its feet, not its middle, on the hold point (xg_hold_mash: Donkey Kong's cargo)
    u8 pad_[3];
    u32 since;                   // the tick it was captured (a carry's throw restarts it: xg_hold_thrown)
} XHold;
typedef struct XHoldLog {
    u32 n;                       // holds in use (a quick "none")
    XHold h[SM_XHOLDS];
} XHoldLog;

// --- match rules (MatchRules.xg_*, crossgame.md §9) ------------------------------------------------------
enum { SM_XG_HITLAG_VICTIM = 0, SM_XG_HITLAG_LONGER = 1 };             // xgame.hitlag
enum { SM_XG_TRUMP_RELEASE = 0, SM_XG_TRUMP_EXCLUSIVE = 1 };           // xgame.ledge_trump
enum { SM_XG_SIZE_HOME = 0, SM_XG_SIZE_NORMALISED = 1 };               // xgame.size (M7b)
enum { SM_XG_GRAB_GRABBER = 0, SM_XG_GRAB_WINS, SM_XG_GRAB_HIT_WINS, SM_XG_GRAB_BOTH };   // xgame.grab_priority (M7c)

// Does the pair (atk, vic) go through the boundary? Fighters of two games, or of one game with
// boundary hooks when the loopback rule is on. A crossing pair whose games lack hooks, or that
// involves an article, is refused (xg_refused).
bool xg_crossing(const World *w, const Entity *atk, const Entity *vic);
// The loopback rule applies to this pair of one game: the match's loopback option, or the two on the two sides of a split
// match (sm_split.h; research/crossgame.md §18.12), whose bodies never share a stage, so the game's own pair code (a capture
// on the holder's floor line, a push on a shared floor, a ledge's occupant) is not theirs to run.
bool xg_loopback_pair(const World *w, const Entity *a, const Entity *b);
// Entities of two games that can't interact yet (no hooks, articles, items): the pair is skipped.
bool xg_refused(const World *w, const Entity *a, const Entity *b);
// The two games differ (a real cross-game pair, not the loopback).
bool xg_cross(const Entity *a, const Entity *b);
// Keep an XHit for this frame: its index in World.xhits (-1 when full; the contact is then dropped).
s32 xg_store(World *w, const XHit *h);
const XHit *xg_get(const World *w, s32 i);
// Per-pair multipliers (parameters xg.hit.damage_mul, kb_mul, hitlag_mul, shield_damage_mul; owner sm_param_pair(attacker's
// game, victim's game)): scale the attacker -> victim XHit h for a cross-game pair; a same-game pair and the default 1.0
// leave it untouched. Every cross-game XHit (describe, throws) goes through it; exposed for tests. xg_hit_hitlag_mul is
// the hitlag factor alone (1 for one game), for a victim game that works out the attacker's hitlag itself.
void xg_pair_scale(const World *w, const Entity *atk, const Entity *vic, XHit *h);
f32 xg_hit_hitlag_mul(const World *w, const Entity *atk, const Entity *vic);
// The victim's game hands the outcome of contact h back to the attacker's game (h->attacker), with
// the cross-game hitlag rule applied (r->hitlag, r->push_x only between two games).
void xg_back(World *w, const XHit *h, XHitResult *r);
// The boundary's detection for one pair, from hit_detect_victim (sm_hit.c). `later`: atk comes after
// vic in list order (the clank ordering).
void xg_detect_pair(World *w, Entity *atk, Entity *vic, const HitDetect *d, bool later);
// A search sphere (c, r: the searcher's units) met by one of another game's fighter's live hitboxes, as `out` describes them for
// the searcher (Smash 4's Witch Time against an attacker of another game: sm4sh_slow.c). Pure: no records, no writes.
bool xg_meets_sphere(World *w, const Entity *atk, const Entity *searcher, Vec3 c, f32 r);
// hit_detect_victim, first: another game's hits kept pending on this fighter by a same-frame grab
// (xgame.grab_priority BOTH, xg_capture).
void xg_detect_deferred(World *w, Entity *vic);
// The shared ledge-holder query (crossgame.md §1.5): is the ledge at `line`'s end, caught facing
// `facing`, held by a fighter of another game than e's? Each game checks its own fighters itself (its
// own rules, chains and ties); this adds the others. Melee, Brawl and SSB64 are exclusive (no trump):
// a held ledge can't be caught, whoever holds it.
bool xg_ledge_taken(const World *w, const Entity *e, s32 line, s32 facing);
// A catch by a fighter whose game trumps (XgRules.ledge_trump: Smash 4, Ultimate) of a ledge (line, facing
// of its view): false while another game's fighter holds it and the catch may not take it (a game without
// trumping, or xgame.ledge_trump EXCLUSIVE); otherwise each such holder is let go through its game's
// XgRules.ledge_release and the catch goes on (true). Its own game's holders are its own rule's business.
bool xg_ledge_catch(World *w, Entity *e, s32 line, s32 facing);
// A line of game g's view of the stage as the stage's own line: a ledge's or a floor's identity across
// games (views may split a polyline into several lines).
s32 xg_line_key(const World *w, u32 game, s32 line);
// Another game's fighter `o` as a body that pushes `self` (crossgame.md §1.6): its extent (XgRules.jostle_box)
// as the tick began, in self's units, and the floor it stood on as a line key (xg_line_key; -1 none).
// False: it pushes nobody, or it is self's own game's (its jostle's own business).
typedef struct XJostle { f32 lo, hi; s32 floor; } XJostle;
bool xg_jostle_other(const World *w, const Entity *self, const Entity *o, XJostle *out);
// The body J stands on self's floor or a floor line linked to it (as Melee's same-floor push rule): a body on
// a platform above or below doesn't push (Smash 4's and Ultimate's height rule, across the boundary).
bool xg_floor_shared(const World *w, const Entity *self, const XJostle *J);
// Every fighter's extent as the tick begins (world_step, before Act): what xg_jostle_other hands out, so
// no game's jostle sees another game's body half-way through the tick (the entity order doesn't matter).
void xg_jostle_begin(World *w);
// Unit ratio from a's game to b's: their scales in this match (sm_game_scale: xgame.size), 1 between games
// of one unit (Melee, Brawl, Smash 4, Ultimate).
f32 xg_unit_ratio(const World *w, const Entity *from, const Entity *to);
// How far above the respawn point `at` (e's units) a revival that starts `rise` above it may start on this stage:
// `rise` on its own game's stage; on another game's, no higher than the stage's camera rectangle's top (where Melee
// brings its own fighters in) nor the parameter xg.revival.room (canonical units, default 20) under its blast zone's top, in e's view, so a
// revival that comes down from above (Smash 4's, Ultimate's: 100 over the point) doesn't start out of a stage whose
// top is lower than its own stages' (Poke Floats: respawn 90, camera top 104.8, blast top 152). Never below the
// point. (research/crossgame.md §17.)
f32 xg_revival_rise(const World *w, const Entity *e, Vec2 at, f32 rise);

// --- grabs across games (M7c) ------------------------------------------------------------------------------
// For a grabber's grab search: does fighter v go through the boundary for g's grabs (another game's, both with
// grab hooks)? Its search then takes v only through xg_grab_reach.
bool xg_grab_crossing(const World *w, const Entity *g, const Entity *v);
// A grab box of g (swept p0 -> p1, radius, g's units; ground / air: the victim situations it takes) against
// another game's fighter v: v's game consents (capturable, not held, not g's own player's body) and its
// geometry is reached (XgRules.test_grab on each hurtbox). Pure.
bool xg_grab_reach(World *w, const Entity *g, const Entity *v, Vec3 p0, Vec3 p1, f32 radius, bool ground, bool air);
// The loopback rule (MatchRules.xg_loopback) on a grab search between two fighters of one game: the geometry
// part of xg_grab_reach alone (v's game's test_grab on the box), the game's own filters kept.
bool xg_grab_touch_loopback(World *w, const Entity *g, const Entity *v, Vec3 p0, Vec3 p1, f32 radius);
// Commit g's grab of another game's fighter v (g's game found and chose it): xgame.grab_priority first (HIT
// WINS: v's hitboxes that would hit g this frame make the grab whiff, false; BOTH: they hit g in Detect as
// well), then v's game puts it in its captured pose and the boundary holds the pair. True: g's game goes on
// into its own catch (its link to v for its own side only). Logs SM_HEV_GRAB.
bool xg_capture(World *w, Entity *g, Entity *v);
// The boundary's hold of v, or of anyone by g: the holder's / held's entity index, -1 none.
s32 xg_held_by(const World *w, const Entity *v);
s32 xg_holding(const World *w, const Entity *g);
// The held fighter v's anchor (XgRules.hold_anchor) as a place on the stage in `to`'s units: what a grabber that moves itself onto its victim
// (Brawl's clings: Falcon's and Ganondorf's Dive, Diddy's Monkey Flip) holds on to. False: v has no hooks.
bool xg_hold_anchor_at(World *w, const Entity *v, const Entity *to, Vec3 *out);
// The grabber's game releases its held fighter with a throw: v's game launches it with h (the throw's hit as
// the thrower's game describes it; g's units, converted here; XHF_THROW set). Credit is g's.
void xg_throw(World *w, Entity *g, Entity *v, XHit *h);
// The loopback rule (MatchRules.xg_loopback) on a throw between two fighters of one game: the grabber's game
// has let go natively and its throw's hit goes to the victim's game's release as an XHit, as xg_throw would
// send it across games (no hold involved). A game calls it only under the loopback rule.
void xg_throw_loopback(World *w, Entity *g, Entity *v, XHit *h);
// A command grab (Flying Slam, Flame Choke, Monkey Flip, Inhale, ...): the grabber's game holds the fighter through its own
// move, which may take it off the floor: the hold pins its height too (a plain grab's victim keeps its floor), and a drop
// in the air lets it go airborne. Call after xg_capture. timed: the grab timer (the victim's mashing) still runs (a cling the
// victim shakes off); else the move alone ends the hold.
void xg_hold_carry(World *w, Entity *v, bool timed);
// The hold of v becomes a mash-out of `mashes` (no timer running down on its own): SSB64 Donkey Kong's cargo, which the carried
// fighter leaves only by mashing (ftCommonCaptureShoulderedSetStatus's breakout count). The hold stays until the carrier
// throws, the mashing cuts it (release CUT, the carrier's let_go CUT) or either game lets go. The fighter rides on the hold
// point (its feet there, not its middle: on his shoulders, not through him) until the throw (xg_hold_thrown).
void xg_hold_mash(World *w, Entity *v, f32 mashes);
// The holder has started its throw: the grab timer stops (no game lets its victim mash out of a throw under way; Melee
// Mario's back throw lets go 42 frames in, past a light victim's timer).
void xg_hold_throwing(World *w, Entity *v);
// The holder g has started its throw of v in direction dir (XTHROW_*): xg_hold_throwing, and v's game puts it in its own
// thrown pose (XgRules.thrown) for the rest of the hold. Every grabber's game calls it as its throw begins.
enum { XTHROW_F = 0, XTHROW_B, XTHROW_HI, XTHROW_LW };
void xg_hold_thrown(World *w, Entity *g, Entity *v, u8 dir);
// The held fighter is out of sight (an Inhale's mouthful): the hold says so (xg_hold_hidden) for the renderers, which don't draw it.
void xg_hold_hide(World *w, Entity *v, bool hide);
bool xg_hold_hidden(const World *w, const Entity *v);
// The grabber's game deals its held fighter a hit with no reaction (the percent only: a command grab's hit the move's own
// release follows, Flame Choke's slam): v's game takes the damage as a pummel's; the hold stays.
void xg_held_damage(World *w, Entity *g, Entity *v, XHit *h);
// Egg Lay across games (Yoshi's neutral special, crossgame.md §24.6): the layer's game holds the fighter on the tongue and in
// the mouth (xg_capture, xg_hold_carry, xg_hold_hide), then lays it: xg_egg ends the hold and v's game puts it in its own egg
// (XgRules.egg). h: the lay's hit (its damage, the layer's game's staling; g's units, converted here).
typedef struct XEggLay {
    Vec3 from;                   // the layer's position (v's units)
    s8 facing;                   // the layer's facing (the egg is laid behind it)
    s8 layer;                    // its entity index
    u8 _pad[2];
    const XHit *hit;             // the lay's hit (v's units), in World.xhits
} XEggLay;
void xg_egg(World *w, Entity *g, Entity *v, XHit *h);
// The grabber's game lets its held fighter go without a throw (XREL_CUT: a grab break; XREL_DROP: it was hit,
// left the floor, was KO'd): v's game releases it.
void xg_let_go(World *w, Entity *g, Entity *v, u8 how);
// world_step: a held fighter skips its Act, Move and Collide (xg_is_held); its pose, pin and checks.
bool xg_is_held(const World *w, s32 i);
void xg_holds_act(World *w);        // Act: each held fighter's pose (XgRules.held)
void xg_holds_place(World *w);      // Place, after everyone else's: pin each held fighter and place it
void xg_holds_step(World *w);       // after Late: hits, KOs, holders that let go, the grab timer
// The generic grab timer (parameters xg.hold.*; the games whose own isn't simulated): 90 frames + 1 per percent (at most 300), 1 a frame, 6 a
// mash (crossgame.md §12).
void xg_hold_timer_generic(const World *w, const Entity *g, const Entity *vic, f32 *frames, f32 *dec, f32 *mash);

// --- projectiles across games (M7c) --------------------------------------------------------------------------
// Two games' articles, once a frame (world_step, before Detect): a pair whose hitboxes are clank-capable in
// their own games (SM_ARTF_CLANK_ARTICLE, or SM_HBF_CLANK) and touch clanks, each side through its own
// ArticleRules.clank.
void xg_detect_articles(World *w);
