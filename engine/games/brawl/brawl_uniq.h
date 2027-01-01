// brawl_uniq.h — the fighters' own status code (their uniq processes and transactors), ported by hand.
//
// Brawl's specials run in C++ classes per fighter (ft<Name>StatusUniqProcess*, sora_melee.rel, read with
// tools/brawl_lift.py; docs/porting/brawl.md step 4). Each ported fighter gives one BrawlUniq: its ftKind and the
// phases it implements, called by the status machine for the fighter's own statuses (0x112 and up). A fighter
// with a BrawlUniq never runs the approximate template (brawl_special.c) for those statuses: a status it has no
// code for runs on its scripts alone, as the game's statuses without a uniq process do.
#pragma once
#include "brawl_game.h"

#define BRAWL_CATCH_STAY (-2)

typedef struct BrawlUniq {
    s32 kind;   // ftKind
    // each returns true if it handled the status (the caller skips its own default then)
    bool (*init)(World *w, Entity *e, s32 status);              // after the action script's first step
    bool (*exec)(World *w, Entity *e, s32 status);              // execStatus (each frame out of hitlag)
    bool (*exit)(World *w, Entity *e, s32 status, s32 next);    // exitStatus (the next status is set)
    bool (*fixpos)(World *w, Entity *e, s32 status);            // execFixPos (after the scripts)
    bool (*fixpos_pre)(World *w, Entity *e, s32 status);        // execFixPosCounter: before the scripts of the frame (the status machine's processFixPosition runs it first)
    bool (*fixpos_common)(World *w, Entity *e, s32 status);     // ... of the fighter's override of a common status (Yoshi's aerial out of the flutter)
    bool (*exec_stop)(World *w, Entity *e, s32 status);         // execStop (hitlag frames)
    void (*lr_changed)(World *w, Entity *e, s32 status);         // onChangeLr (a script turned the fighter)
    // the status's attack log (its ftStatusData word: log kind 2, id, force: ftLogTransactor::notifyEventChangeStatus
    // resets the attack when the id changes or force is set); false: none (the status names the move)
    bool (*log)(s32 status, u8 *id, bool *force);
    // a hitbox of `atk` (its power as dealt) met the counter part (BrawlExt.counter)
    void (*countered)(World *w, Entity *e, Entity *atk, f32 damage);
    // the fighter's own kinetic types (100 and up: ft<Name>KineticTransactor::changeKinetic), from the main
    // energies' summed speed and the type it leaves; false: not one of its own
    bool (*kinetic)(World *w, Entity *e, s32 type, const f32 sum[2], s32 prev);
    // ... whether the type leaves the wind and jostle energies off (Zelda's: her transactor's types reset only the energies they name); NULL: on
    bool (*kinetic_no_env)(s32 type);
    // its energies' own updates (the transactor's updateEnergySub per energy, by the current kinetic type):
    // `post` 0 before the energy's common update, 1 after
    void (*energy)(World *w, Entity *e, int id, int post);
    // the status's checkAttack: a hitbox of the fighter hit someone this frame (the hit phase's resolution)
    void (*attack)(World *w, Entity *e, s32 status);
    // the fighter's own Fighter::notifyEventChangeSituation override (Mario's and Luigi's: LA-Bit 61 goes off on any
    // situation but the air), called when the situation changes
    void (*situation)(World *w, Entity *e, Situation s);
    // whether the fighter's override of Fighter::notifyEventChangeSituation restores the jump count the base sets (Sonic's Spin Dash and Spin Charge statuses)
    bool (*keep_jumps)(World *w, Entity *e, s32 status);
    // the grabber's status when one of its catch boxes caught a fighter into its action `action` (the fighter's own
    // Fighter::notifyEventLink case 8: Falcon's Dive goes to its cling); -1: the common Catch_Pull
    s32 (*catch_status)(World *w, Entity *g, s32 action);   // ... BRAWL_CATCH_STAY (-2): the grabber's status does not change (Olimar's Pikmin holds)
    // the fighter's collision-check responses that run after the frame's contacts are resolved (Ike's Quick Draw search: a status
    // change in the Late phase, whose hitboxes are first placed from the new pose); called for statuses 0x112 and up
    void (*late)(World *w, Entity *e, s32 status);
    // the counter part's own sphere (its Shield data: Ike's SpecialLw holds one of size IC 4033 at (IC 4030..4032) of TopN): its centre
    // and radius, which a hitbox must touch (and which a weapon's hop off it is measured from). NULL: the part is tested as the whole body
    bool (*counter_sphere)(World *w, const Entity *e, Vec3 *centre, f32 *radius);
    // the fighter's override of a common status (below 0x112: Ness's smash attacks make the yo-yo): called by the status change after the
    // uniq process of the base class would have run its initStatus
    bool (*init_common)(World *w, Entity *e, s32 status);
    // ... and its execStatus (Ness's and Lucas's Attack_S4: the bat's reflector)
    void (*exec_common)(World *w, Entity *e, s32 status);
    // ... and its exitStatus (Lucas's Catch statuses: Rope Snake goes)
    void (*exit_common)(World *w, Entity *e, s32 status, s32 next);
    // a transition the fighter's terms found into one of its own statuses that the fighter cannot start (Donkey Kong has no air Hand
    // Slap: the game stays in its status); true: not made
    bool (*refuse)(World *w, Entity *e, s32 action);
    // the fighter's Transactor::processUpdate: every frame out of hitlag, whatever the status (Donkey Kong's stored charge makes smoke)
    void (*update)(World *w, Entity *e);
    // ... and after the frame's kinetics have moved the fighter (before the map correction): Nana's close-in is a pull on the place the energies left her at
    void (*moved)(World *w, Entity *e);

    // ... and what the transactor does after the motion's update, still in the act phase (Olimar's hand node for the Pikmin he holds: ftPikmin::processUpdate's tail)
    void (*act_end)(World *w, Entity *e);
    // a status whose data asks for the start turn (Fighter::notifyEventChangeStatus, claim brawl.status.start-turn) that the game never turns in
    bool (*no_start_turn)(s32 status);
    // an event the fighter's held victim sent to its parent (a script's 0F 03: Fighter::notifyEventLink of the grabber): Wario's bite ends on
    // event 15 (the victim's clatter ran out); true: handled
    bool (*link_event)(World *w, Entity *g, Entity *v, s32 event);
    // a status whose hit on a fighter does not freeze the attacker (the status answers the hit itself: Jigglypuff's Rollout bounces off at once)
    // the status's checkDamage: a hit of `damage` (about to be taken) is held as damage and hitlag alone, no reaction (Kirby's Stone, up to IC 4024)
    bool (*hold)(World *w, Entity *e, s32 status, f32 damage);
    bool (*no_attacker_stop)(s32 status);
    // Fighter::notifyEventLink for an event a linked fighter sends this one (soLinkModuleImpl::sendEventParents; King Dedede's inhale: the swallowed
    // fighter reached the mouth (20), struggles (24), leaves the star (25)); `from` is the sender, a / b the event's two floats
    void (*inhale_event)(World *w, Entity *e, Entity *from, s32 event, f32 a, f32 b);
    // whether the fighter's catch box may take `v` now (King Dedede's inhale takes no fighter larger than himself); NULL: any
    bool (*can_catch)(World *w, const Entity *e, const Entity *v);
    // the fighter's own Transactor::onDamage (Diddy's ftDiddyDamageTransactorImpl): the status a reacting hit puts the fighter in (given the log `d`
    // the hit left), or -1 for the common damage status
    s32 (*react)(World *w, Entity *e, const BrawlDamage *d);
    // the fighter's own pick-up (ItemPickTransactor::check / pickup, King Dedede's Waddle minions): true when something of the fighter's own is in reach of a grounded fighter
    // holding nothing; the item pick-up (Item_Pickup_Light) then starts the fighter's own status `pick_status` instead
    bool (*pick_ready)(World *w, Entity *e);
    s32 pick_status;
} BrawlUniq;

// The fighter's own code, NULL if it has none here (the template's fighters).
const BrawlUniq *brawl_uniq_for(const World *w, const Entity *e);
// The ported code of a fighter kind (Kirby's copy abilities run the donor's under his own status ids), NULL if it has none
const BrawlUniq *brawl_uniq_of_kind(s32 kind);

// The phases for the status machine: false when nothing of the fighter's own ran.
bool brawl_special_init(World *w, Entity *e, s32 status);
bool brawl_special_exec(World *w, Entity *e, s32 status);
bool brawl_special_exit(World *w, Entity *e, s32 status, s32 next);
bool brawl_special_fixpos(World *w, Entity *e, s32 status);
bool brawl_special_fixpos_pre(World *w, Entity *e, s32 status);   // ... before the scripts
bool brawl_special_exec_stop(World *w, Entity *e, s32 status);
bool brawl_special_no_attacker_stop(const World *w, const Entity *e);   // the fighter's status says its hits leave it unfrozen
void brawl_special_lr_changed(World *w, Entity *e, s32 status);
bool brawl_special_log(World *w, Entity *e, s32 status, u8 *id, bool *force);
void brawl_special_countered(World *w, Entity *e, Entity *atk, f32 damage);
bool brawl_special_kinetic(World *w, Entity *e, s32 type, const f32 sum[2], s32 prev);
bool brawl_special_kinetic_no_env(World *w, Entity *e, s32 type);
void brawl_special_attack(World *w, Entity *e, s32 status);
void brawl_special_energy(World *w, Entity *e, int id, int post);
void brawl_special_situation(World *w, Entity *e, Situation s);
bool brawl_special_keep_jumps(World *w, Entity *e);
s32 brawl_special_catch_status(World *w, Entity *g, s32 action);
void brawl_special_late(World *w, Entity *e, s32 status);
// The fighter's counter part's sphere test, -1 when it has none (the hurtbox test then), else 0 / 1.
int brawl_special_counter_test(World *w, const Entity *e, Vec3 a0, Vec3 a1, f32 r);
bool brawl_special_counter_sphere(World *w, const Entity *e, Vec3 *centre, f32 *radius);
bool brawl_special_init_common(World *w, Entity *e, s32 status);
void brawl_special_exec_common(World *w, Entity *e, s32 status);
void brawl_special_exit_common(World *w, Entity *e, s32 status, s32 next);
bool brawl_special_refuse(World *w, Entity *e, s32 action);
bool brawl_special_pick_ready(World *w, Entity *e, s32 *status);   // the fighter's own pick-up is ready (the status it starts in *status)
void brawl_special_update(World *w, Entity *e);
// Nana's CPU in and after Belay (GameModule.follow_input)
bool brawl_follow_idle(const World *w, const Entity *partner);
bool brawl_follow_input(const World *w, const Entity *partner, const Entity *lead, InputRaw *out);
bool brawl_ai_nana(World *w, Entity *partner, Entity *lead, InputRaw *out);   // Nana's CPU (brawl_ai_nana.c)
void brawl_special_moved(World *w, Entity *e);

void brawl_special_act_end(World *w, Entity *e);
bool brawl_special_link_event(World *w, Entity *g, Entity *v, s32 event);

// Wario's bike (brawl_ft_wario.c / brawl_art_wario.c): an event the bike sent its rider (Link.sendEventParents(3, event); `reply` takes the answer an
// event asks for, e.g. 2113's IC 23176), and one the rider's script sends the bike (0F 03 with the link index 6; false: not Wario's)
void brawl_wario_bike_event(World *w, Entity *rider, s32 event, s32 *reply);
bool brawl_wario_to_bike(World *w, Entity *rider, s32 index, s32 event);
// A hit on Wario while he rides (ftWarioStatusUniqProcessSpecialSStart / Common::checkDamage): true when the bike takes it (the damage is his, no reaction)
bool brawl_wario_rider_hit(World *w, Entity *e, const BrawlDamage *d);
void brawl_special_inhale_event(World *w, Entity *e, Entity *from, s32 event, f32 a, f32 b);
bool brawl_special_can_catch(World *w, const Entity *e, const Entity *v);

// The Bomb's blast reached Samus herself (brawl_ft_samus.c): the bomb jump, from the bomb's place.
void brawl_samus_bomb_jump(World *w, Entity *e, Vec3 bomb);

// ftUtil::setXAngle (0x8089DD8C): the fighter's XRotN node turned to (deg, 0, 0) (Model.setNodeRotate on node id
// 302); brawl_xangle_off drops it. The pose applies it (brawl_skel.c).
void brawl_xangle_set(Entity *e, f32 deg);
// Model.setNodeRotate (x, degrees; y and z the animation's) and setNodeScale on node `node` (a raw node index).
void brawl_node_override(Entity *e, s16 node, f32 rx_deg, const f32 scale[3]);
// ... with a slot (0 or 1) and the rotations it replaces (BRAWL_NOV_RX / RY / RZ of `rot`; the rest as the pose has them)
enum { BRAWL_NOV_RX = 1, BRAWL_NOV_RY = 2, BRAWL_NOV_RZ = 4, BRAWL_NOV_CHAN = 8 };   // CHAN: the rotations not replaced are the clip's own Euler channels (brawl_skel.c)
void brawl_node_override_ex(Entity *e, int slot, s16 node, u8 mask, const f32 rot[3], const f32 scale[3]);
// ... with the node's y and z rotation zeroed too (Model.setNodeRotate sets the whole rotation: Bowser's HeadN)
void brawl_node_override_full(Entity *e, s16 node, f32 rx_deg, const f32 scale[3]);

// Lucario's Aura (brawl_ft_lucario.c): the power multiplier of his aura attacks at a damage
f32 brawl_lucario_aura(f32 percent);

// The fighters (brawl_ft_<name>.c).
// Mario's and Luigi's ground Super Jump Punch: the air kind of its frame 2 lands again until the take-off (brawl_ft_mario.c).
void brawl_mario_hi_land(World *w, Entity *e);

bool brawl_special_hold(World *w, Entity *e, f32 damage);
s32 brawl_special_react(World *w, Entity *e, const BrawlDamage *d);   // the status of a hit the fighter's own damage transactor answers, else -1

// The fighter Kirby's Inhale holds (brawl_swallow.c: Swallowed 0xD0 .. Swallowed_Canceled 0xD5)
// The victim reached the mouth (the link event 20 to Kirby: SpecialNSwallow, brawl_ft_kirby.c)
void brawl_kirby_swallow_arrived(World *w, Entity *kirby);
// Kirby's Inhale on another game's fighter (brawl_ft_kirby.c): the hold point while he pulls it in or while it rides his star (false:
// ThrowN, the plain rule), the fighter the star holds (-1 none), and whether his spit's or swallow's hit only deals its damage (the star
// carries the fighter off)
bool brawl_kirby_xg_hold_point(World *w, const Entity *e, Vec3 *out);
s32 brawl_kirby_xg_holding(World *w, const Entity *e);
bool brawl_kirby_xg_star_hit(World *w, const Entity *e);

extern const BrawlUniq kBrawlUniqFox, kBrawlUniqFalco, kBrawlUniqWolf, kBrawlUniqMarth, kBrawlUniqPikachu, kBrawlUniqMetaknight,
    kBrawlUniqMario, kBrawlUniqLuigi, kBrawlUniqSnake, kBrawlUniqIke, kBrawlUniqZss, kBrawlUniqNess, kBrawlUniqLucas, kBrawlUniqCaptain, kBrawlUniqGanon, kBrawlUniqDonkey,
    kBrawlUniqKoopa, kBrawlUniqYoshi, kBrawlUniqPit, kBrawlUniqSamus, kBrawlUniqLink, kBrawlUniqToonLink, kBrawlUniqPurin, kBrawlUniqWario, kBrawlUniqKirby, kBrawlUniqDedede, kBrawlUniqZelda, kBrawlUniqPeach, kBrawlUniqGnw, kBrawlUniqLucario, kBrawlUniqSheik, kBrawlUniqDiddy, kBrawlUniqSonic, kBrawlUniqPopo, kBrawlUniqNana, kBrawlUniqRob,
    kBrawlUniqPokeZenigame, kBrawlUniqPokeFushigisou, kBrawlUniqPokeLizardon, kBrawlUniqOlimar;

// The Pokemon Trainer's Pokemon (brawl_ft_poke.c): their stamina
bool brawl_is_pokemon(s32 kind);
u32 brawl_poke_voice(s32 kind);   // the Trainer's call as this Pokemon comes out of the ball (2150 Charizard, 2154 Squirtle, 2158 Ivysaur)
void brawl_poke_init(BrawlExt *x, s32 kind);
void brawl_poke_dead(Entity *e);
void brawl_poke_start(BrawlExt *x);
void brawl_poke_start_ball(World *w, s32 port, Vec3 pos);   // the match's start: the Trainer's ball where the player's first Pokemon enters
s32 brawl_swap_limbo(World *w, const Entity *e);   // the blank of a Pokemon Change of this body (brawl_players.c)
void brawl_poke_rebirth(World *w, Entity *e);   // the Rebirth begins (after the KO's effects are gone): Charizard's tail flame again
void brawl_poke_arrive(World *w, Entity *e);   // a Pokemon comes out of the ball: Pokemon Change is allowed again 58 ticks later
bool brawl_poke_event(World *w, Entity *e, u32 code);   // the Pokemon Trainer's Pokemon: a fighter script event of the group 0x65 (true: handled)
void brawl_poke_trainer_event(World *w, const Entity *pk, s32 ev, s32 arg, const Vec2 *at);   // what the Pokemon does that the Trainer answers (BRAWL_TE_*: 0 change, 1 KO, 2 special, 3 taunt)
void brawl_poke_trainer_ensure(World *w, const Entity *pk);   // the Pokemon's player has his Trainer in the match (made at the match start)

// R.O.B.'s start state (brawl_ft_rob.c): the beam's charge counter
void brawl_rob_spawn(World *w, Entity *e);
