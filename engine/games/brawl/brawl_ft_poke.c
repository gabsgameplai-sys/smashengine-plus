// brawl_ft_poke.c — the Pokemon Trainer's Pokemon: Squirtle (ftKind 0x1E), Ivysaur (0x1F) and Charizard (0x1D).
//
// The Trainer's player owns three fighters (brawl_players.c: Pokemon Change hands the player over). What each one brings of its own:
//   - the stamina (ftPokemonStaminaModule, ft_pokemon_stamina_module.o; module of every Pokemon, parameters in the moveset's data header word 31):
//     100 at the start, 0.5 less a second while the Pokemon is out and 0.8 more a second while it waits in the ball, 0.5 less for each attack it
//     starts (the statuses of ftPokeLizardon's notifyEventChangeStatus switch: 0x24..0x2A, 0x2D, 0x30, 0x33 and the three specials), and
//     back to max - (max - stamina) * 0.3 when it is KO'd. Below 40 its attacks lose power (0.7 + 0.3 * stamina / max, ftPokemonStaminaModule::update ->
//     Attack.setPowerMul) and its Wait is StaminaWait (its action script compares LA-Float 19, the stamina, with LA-Float 20, the 40). The
//     stamina runs only in a match with the Trainer: ftManager::decStaminaUpdate is the Trainer's processUpdate calling every Pokemon's module.
//   - Pokemon Change itself (brawl_players.c) has no air version in the game (no SpecialAirLw subaction).
// Claims brawl.pokemon.stamina*; divergence brawl.pokemon.trainer.
#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_damage.h"
#include "brawl_fxevent.h"
#include "brawl_game.h"
#include "brawl_kirby_copy.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_sound.h"
#include "brawl_status.h"
#include "brawl_uniq.h"
#include "sm_player.h"

enum { K_LIZARDON = 0x1D, K_ZENIGAME = 0x1E, K_FUSHIGISOU = 0x1F };
enum { PK_LW = 0x115 };

// ref: the parameter struct at [ftCommonDataAccesser::getData(29..31) + 0x7c] (a dump of a match with the Trainer; identical for the three)
static const s32 kPhase[3] = { 1, 18, 0 };   // (the tick of a second modulo 60, by Charizard, Squirtle, Ivysaur)
static const f32 kMax = 100.0F, kDecSec = 0.5F, kDecAttack = 0.5F, kRegenSec = 0.8F, kMinMul = 0.7F, kLow = 40.0F, kDeadKeep = 0.3F;

u32 brawl_poke_voice(s32 kind) { return kind == K_LIZARDON ? 2150u : kind == K_ZENIGAME ? 2154u : 2158u; }

bool brawl_is_pokemon(s32 kind) { return kind == K_LIZARDON || kind == K_ZENIGAME || kind == K_FUSHIGISOU; }

// A Pokemon's stamina at its creation (Fighter::onStart -> initStamina; LA-Float 20 is the module's threshold, copied by activate).
void brawl_poke_init(BrawlExt *x, s32 kind)
{
    x->poke_on = 1;
    // (the probe's Squirtle is at 99.5 on the first tick: its module's first update came before the match, with it out; the other two wait in the ball at full)
    x->poke_stam = kind == K_ZENIGAME ? kMax - kDecSec : kMax;
    x->la_float[19] = x->poke_stam;
    x->la_float[20] = kLow;
    x->atk_mul_fighter = 0.0F;
}

// ref: ftPokemonStaminaModule::update (0x80A73544): the power multiplier from the stamina, LA-Float 19 the stamina (Fighter::onStart puts both LA
// floats back from the module after it has cleared the fighter's own: a KO's restart keeps the stamina)
static void apply_power(BrawlExt *x)
{
    f32 s = x->poke_stam;
    x->la_float[19] = s;
    x->la_float[20] = kLow;
    x->atk_mul_fighter = s < kLow ? kMinMul + (1.0F - kMinMul) * (s / kMax) : 1.0F;
}

// The match's start: the Trainer's ball where the player's first Pokemon will enter (the Pokemon's own record begins later, with its Entry)
void brawl_poke_start_ball(World *w, s32 port, Vec3 pos)
{
    brawl_trainer_ensure(w, port);
    brawl_pkball_make(w, NULL, port, 0, v3(pos.x, pos.y + 1.2F, 0.0F), 0);
}

// The Trainer of the Pokemon's player (brawl_art_poke.c brawl_trainer_*): made once, at the match's start; told what the Pokemon does
void brawl_poke_trainer_ensure(World *w, const Entity *pk)
{
    if (pk->fighter.port >= 0 && pk->fighter.port < SM_MAX_PORTS && w->players[pk->fighter.port].n >= 2) brawl_trainer_ensure(w, pk->fighter.port);
}

void brawl_poke_trainer_event(World *w, const Entity *pk, s32 ev, s32 arg, const Vec2 *at)
{
    brawl_trainer_event(w, pk->fighter.port, ev, arg, pk, at);
}

// Fighter::onStart for a Pokemon (brawl_cliff.c onstart_reset_work, after it cleared the LA variables)
void brawl_poke_start(BrawlExt *x)
{
    if (x->poke_on) apply_power(x);
}

// A stamina change for the Pokemon `e`, whether it is out or in the ball.
static void stamina_second(Entity *e, bool out)
{
    BrawlExt *x = brawl_ext(e);
    f32 s = x->poke_stam;
    if (out) {
        if (s > 0.0F) {   // ref: ftPokemonStaminaModule::decStaminaUpdate (0x80A733CC)
            s -= kDecSec;
            if (s < 0.0F) s = 0.0F;
        }
    } else if (s < kMax) {
        s += kRegenSec;
        if (s > kMax) s = kMax;
    }
    x->poke_stam = s;
    apply_power(x);
}

// The Trainer's processUpdate runs every frame and every Pokemon's module counts them (60 a second); here the player's active Pokemon does, from its
// update, for all of the player's bodies. Only a player with other bodies has a Trainer (a lone Pokemon, a test match, has none: no change).
static void tail_flame(World *w, Entity *e)
{
    brawl_art_effect(w, e, (30u << 16) | 1u, 20, v3(0.0F, 0.0F, 0.0F), v3(0.0F, -90.0F, 0.0F), 1.0F, true, false);
}

static void poke_update(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    s32 port = e->fighter.port;
    if (player_is_active(w, e)) brawl_poke_trainer_ensure(w, e);   // (a match that began without him)
    if (x->poke_hold && --x->poke_hold == 0) {   // the ball has opened: the entrance begins (the probe: Standby 18 ticks, then Entry)
        x->hidden = 0;
        brawl_change_status(w, e, BST_ENTRY);
    }
    while (x->poke_pend) {   // ref: ftPokemonStaminaModule::decStaminaAttack (0x80A734C0)
        x->poke_pend--;
        x->poke_stam -= kDecAttack;
        if (x->poke_stam < 0.0F) x->poke_stam = 0.0F;
    }
    apply_power(x);
    // Charizard's tail flame: ef_pokelizardon 1, followed on node 20 (rotated -90 degrees about y), requested at tick 128 of every match in the probe (code, not a
    // script: no request row) and alive to the end; a Charizard that comes in later starts it with its in-animation (poke_exec). Claim brawl.charizard.tail-flame.
    if (brawl_kirby_copy_code_kind(w, e) == K_LIZARDON && w->tick == 128 && player_is_active(w, e)) tail_flame(w, e);
    if (port < 0 || port >= SM_MAX_PORTS || w->players[port].n < 2 || !player_is_active(w, e)) return;
    // (each Pokemon's module counts the Trainer's frames by itself, so its seconds fall on its own ticks: the probe's Squirtle drops at 78, 138 .. (18 mod 60),
    // Ivysaur at 60k, Charizard at 60k + 1, whichever is out, and again at the same ticks when it returns: sp_pokemon_change_chain. The first second of each
    // went with the match's start; claim brawl.pokemon.stamina-phase)
    for (s32 i = 0; i < w->players[port].n; i++) {
        Entity *b = player_body(w, port, i);
        if (!b || b->game != SM_GAME_BRAWL || !brawl_is_pokemon(brawl_char(w, b)->base.kind)) continue;
        BrawlExt *bx = brawl_ext(b);
        s32 sec = ((s32)w->tick + 60 - kPhase[brawl_char(w, b)->base.kind - K_LIZARDON]) / 60;
        if (bx->poke_sec == 0) bx->poke_sec = sec + 1 < 2 ? 2 : sec + 1;   // (the first frame it is here)
        for (s32 s = bx->poke_sec; s <= sec; s++) stamina_second(b, b == e && !bx->form_wait);   // (in the ball from the out-animation's end: the wait of the blank is hers too)
        if (sec + 1 > bx->poke_sec) bx->poke_sec = sec + 1;
    }
}

// Each attack the Pokemon starts costs stamina (the status list of Fighter::notifyEventChangeStatus in m116:995c).
static void attack_cost(BrawlExt *x, s32 status)
{
    bool atk = (status >= 0x24 && status <= 0x2A) || status == 0x2D || status == 0x30 || status == 0x33 || (status >= 0x112 && status <= 0x114);
    // (the module is told by the fighter's status change and counts it in the Trainer's next update: the probe's stamina falls one tick after the attack's first record, sp_squirtle_tired)
    if (atk) x->poke_pend++;
}

static void zenigame_init(World *w, Entity *e, s32 status);
static void lizardon_exec(World *w, Entity *e, s32 status);

// ref: ftPokeLizardonStatusUniqProcessBreath::initStatus (0x80A73DA4): the sound variables, and the node of the head (HeadN, 33; 0: none). Kirby's copy turns his
// MouthN, where his flame leaves (claim brawl.kirby.copy-poke)
static void lizardon_breath_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->ra_int[3] = x->ra_int[5] = x->ra_int[7] = x->ra_int[9] = -1;
    x->ra_int[10] = brawl_char(w, e)->base.kind == 0x05 ? brawl_kirby_mouth_node(w, e) + 1 : 34;
}

static bool poke_init(World *w, Entity *e, s32 status)
{
    // Kirby's copies of Charizard, Squirtle and Ivysaur run the specials alone: no stamina, Trainer or ball (claim brawl.kirby.copy-poke)
    bool kirby = brawl_char(w, e)->base.kind == 0x05;
    if (kirby) {
        if (brawl_kirby_copy_code_kind(w, e) == K_ZENIGAME) zenigame_init(w, e, status);
        if (brawl_kirby_copy_code_kind(w, e) == K_LIZARDON && status == 0x112) lizardon_breath_init(w, e);
        return true;
    }
    attack_cost(brawl_ext(e), status);
    if (status >= 0x112 && status <= 0x114) brawl_trainer_event(w, e->fighter.port, BRAWL_TE_SPECIAL, 274 + (status - 0x112), e, NULL);   // (ftPokeTrainer::notifyEventPokemonSpecial)
    if (status == PK_LW && brawl_can_swap(w, e)) brawl_trainer_event(w, e->fighter.port, BRAWL_TE_CHANGE, 0, e, NULL);
    // the out-animation of a Pokemon Change makes the Trainer's ball where the Pokemon stands (1.2 up), with the blank it will last (brawl_art_poke.c)
    if (status == PK_LW && brawl_can_swap(w, e))
        brawl_pkball_make(w, e, e->fighter.port, 1, v3(e->posture.pos.x, e->posture.pos.y + 1.2F, 0.0F), brawl_swap_limbo(w, e));
    BrawlExt *x = brawl_ext(e);
    if (status == 0x114) x->poke_acc = v3(0.0F, 0.0F, 0.0F);   // (the movement of the frames before the status is not the motion energy's)
    if (brawl_kirby_copy_code_kind(w, e) == K_ZENIGAME) zenigame_init(w, e, status);
    if (brawl_kirby_copy_code_kind(w, e) == K_LIZARDON && status == 0x112) lizardon_breath_init(w, e);
    return true;
}

static bool poke_init_common(World *w, Entity *e, s32 status)
{
    if (brawl_char(w, e)->base.kind == 0x05) return false;   // (Kirby's copy: no stamina)
    attack_cost(brawl_ext(e), status);
    return false;
}

// Pokemon Change has no air version
// (and none while the Trainer is not ready: 58 ticks after a new Pokemon's first record; the probe's presses before are the stick down's crouch; a match's
// first ticks take no input at all, to tick 210: not the Trainer's; claim brawl.pokemon.change-ready)
static bool poke_refuse(World *w, Entity *e, s32 action)
{
    return action == PK_LW && (e->situation == SM_AIR || (s32)w->tick < brawl_cext(e)->poke_ready);
}

// A Pokemon that comes out of the ball: the Trainer takes 58 ticks to be ready for the next change
void brawl_poke_arrive(World *w, Entity *e)
{
    brawl_ext(e)->poke_ready = (s32)w->tick + 58;
    if (brawl_kirby_copy_code_kind(w, e) == K_LIZARDON) tail_flame(w, e);   // (ef_pokelizardon 1 on node 20 as he comes out: the probe's chain, tick 543)
}

// ref: the request by 0x81076fe4 on Rebirth's first frame (the probe's reqFollow of ef_pokelizardon 1 at tick 393 of sp_charizard_ko_tail, the Rebirth's
// first; the flame of before went with the KO). Without it the flame was gone for the rest of the match after his first KO (the playtest of 2026-12-03)
void brawl_poke_rebirth(World *w, Entity *e)
{
    if (brawl_kirby_copy_code_kind(w, e) == K_LIZARDON) tail_flame(w, e);
}

// A KO: ref: ftPokemonStaminaModule::incStaminaDead (0x80A734FC), at the end of the death (Fighter::onDeadEnd)
void brawl_poke_dead(Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->poke_stam = kMax - (kMax - x->poke_stam) * kDeadKeep;
    apply_power(x);
}

// --- Squirtle -----------------------------------------------------------------------------------------------------------------------------------
enum { ZS_S_START = 0x113, ZS_S_SLIDE = 0x119, ZS_S_END = 0x11A, ZS_S_STOP = 0x11B, ZS_S_OVER = 0x11C };

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n >> 5] >> (n & 31)) & 1u; }

// the main energies' summed speed (Kinetic.getSumSpeed(1))
static void main_sum(const BrawlExt *x, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    for (int i = BRAWL_KE_MOTION; i <= BRAWL_KE_STOP; i++)
        if ((x->en_on >> i) & 1u) out[0] += x->en[i].speed[0], out[1] += x->en[i].speed[1];
}

// ref: ftKineticTransactor::changeKineticImpl(6 / 10): the grounded and the airborne specials (brawl_status.c brawl_change_kinetic)
static void base_ground(World *w, Entity *e, const f32 sum[2]) { brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, sum[0], 0.0F); }
static void base_air(World *w, Entity *e, const f32 sum[2])
{
    brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sum[1]);
    brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, sum[0], 0.0F);
}

// ref: ftPokeZenigameKineticTransactor::changeKinetic (m116:1a5b8): 100 / 101 the Withdraw's start on the ground / in the air, 102 / 103 its slide,
// 104 / 105 its end (the stop energy's speed times IC 4028 / 4029). RA-Bit 16 is the status's "motion already chosen" mark: the speed is set once
static bool zenigame_kinetic(World *w, Entity *e, s32 type, const f32 sum[2], s32 prev)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    (void)prev;
    switch (type) {
    case 100: base_ground(w, e, sum); return true;
    case 101: {
        base_air(w, e, sum);
        f32 t[2];
        main_sum(x, t);
        st->speed[0] = t[0] * icf(w, e, 4007), st->speed[1] = t[1];
        return true;
    }
    case 102: case 103:
        if (type == 102) base_ground(w, e, sum); else base_air(w, e, sum);
        if (!ra_bit(x, 16)) st->speed[0] = (ra_bit(x, 17) ? icf(w, e, 4009) : icf(w, e, 4008)) * (f32)e->posture.facing;
        if (type == 102) st->brake[0] = icf(w, e, 4013), st->brake[1] = 0.0F;
        return true;
    case 104: case 105:
        if (type == 104) base_ground(w, e, sum); else base_air(w, e, sum);
        if (!ra_bit(x, 16)) st->speed[0] *= icf(w, e, type == 104 ? 4028 : 4029);
        return true;
    default: return false;
    }
}

// ref: m116:1acac (ftPokeZenigameKineticTransactor's stop energy update for the types 102 / 103), before the energy's own update: the slide keeps a
// least speed. On a wall the speed turns back by IC 4022; on flat ground the energy's acceleration is 0 above IC 4014 and +-IC 4016 below it (the
// stable speed IC 4014, the brake IC 4013 set with the type); in the air IC 4015 / IC 4017. On a floor whose normal is tilted by a whole degree or
// more (the angle to (0, 1), truncated to degrees) the acceleration is that many degrees times IC 4024 downhill (the normal's x and the speed
// of opposite sign: IC 4023), pointing to the normal's side, and the stable speed is IC 4012 (claim brawl.squirtle.slope)
static void zenigame_energy(World *w, Entity *e, int id, int post)
{
    BrawlExt *x = brawl_ext(e);
    if (post || id != BRAWL_KE_STOP || (x->kinetic != 102 && x->kinetic != 103)) return;
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    f32 v = st->speed[0];
    if (e->coll.mask_curr & (SM_COLL_LWALL | SM_COLL_RWALL)) st->speed[0] = v * -icf(w, e, 4022);
    f32 ax, stable;
    if (e->situation == SM_GROUND) {
        Vec2 n = e->coll.floor_normal;   // Vec2f::angle((0, 1), normal), 0..pi
        s32 deg = (s32)(57.29578F * BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(sm_absf(0.0F * n.y - 1.0F * n.x), 0.0F * n.x + 1.0F * n.y)));
        if (deg == 0) {
            ax = 0.0F, stable = icf(w, e, 4014);
            if (sm_absf(v) < stable) ax = v < 0.0F ? -icf(w, e, 4016) : icf(w, e, 4016);
        } else {
            f32 side = n.x < 0.0F ? -1.0F : 1.0F;
            f32 k = n.x * v < 0.0F ? icf(w, e, 4023) : icf(w, e, 4024);
            ax = (f32)deg * (side * k);
            stable = icf(w, e, 4012);
        }
    } else {
        ax = 0.0F, stable = icf(w, e, 4015);
        if (sm_absf(v) < stable) ax = v < 0.0F ? -icf(w, e, 4017) : icf(w, e, 4017);
    }
    st->accel[0] = ax, st->accel[1] = 0.0F;
    st->stable[0] = stable, st->stable[1] = 0.0F;
}

static void zenigame_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == 0x118)   // ref: ftPokeZenigameStatusUniqProcessSpecialN::initStatus (0x80A7D45C), SpecialNLight / Heavy: the shot's recoil, IC 4006 a unit of the tank
        brawl_add_speed(w, e, -((f32)x->la_int[64] * icf(w, e, 4006)), 0.0F);
    if (status == ZS_S_START) {   // ref: ftPokeZenigameStatusUniqProcessSpecialS::initStatus (m116:1afe0): a flicked stick makes the fast slide
        if ((x->pad.flick[0] & 255) < brawl_ic_basic_i(w, e, 23044)) x->ra_bit[0] |= 1u << 17;
        else x->ra_bit[0] &= ~(1u << 17);
    }
}

// ref: ...SpecialS::execStatus (m116:1b198): the slide's motion rate by its speed, and its hits' power by the speed
static void zenigame_exec(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == 0x118 && ra_bit(x, 17)) {
        // ref: ftPokeZenigameStatusUniqProcessSpecialN::execStatus (0x80A7D5DC), SpecialNHeavy once its script raised RA-Bit 17: the head (node 7) pitches
        // toward an angle by the stick's y (IC 4000 neutral, up to IC 4001, down to -IC 4002) by at most IC 4003 degrees a frame, about the rotation the
        // animation had when it began; the water leaves along the head (brawl_article.c zwater_start)
        static const f32 one[3] = { 1.0F, 1.0F, 1.0F };
        // (Kirby's copy pitches his MouthN, as his other copies' heads: the probe's hurt parts stay on the animation's; claim brawl.kirby.copy-poke)
        s32 head = brawl_char(w, e)->base.kind == 0x05 ? brawl_kirby_joint(w, e, "MouthN") : 7;
        if (head < 0) return;
        if (!ra_bit(x, 18)) {
            f32 ch[3];
            brawl_skel_node_rot_chan(w, e, head, x->frame + x->rate, ch);   // (the frame the motion is about to reach)
            x->ra_float[5] = ch[0];
            x->ra_bit[0] |= 1u << 18;
        }
        f32 sy = x->pad.stick[1];
        f32 target = sy >= 0.0F ? icf(w, e, 4000) + sy * (icf(w, e, 4001) - icf(w, e, 4000)) : icf(w, e, 4000) + -sy * (-icf(w, e, 4002) - icf(w, e, 4000));
        f32 cur = x->ra_float[4], d = target - cur, step = icf(w, e, 4003);
        d = d > step ? step : (d < -step ? -step : d);
        x->ra_float[4] = cur + d;
        if (!ra_bit(x, 19)) {
            const f32 rot[3] = { x->ra_float[5] - x->ra_float[4], 0.0F, 0.0F };
            brawl_node_override_ex(e, 0, (s16)head, BRAWL_NOV_RX | BRAWL_NOV_CHAN, rot, one);
        }
    }
    if (status != ZS_S_START && status != ZS_S_SLIDE) return;
    f32 t[2];
    main_sum(x, t);
    if (status == ZS_S_SLIDE) {
        f32 lo = icf(w, e, 4020), hi = icf(w, e, 4021);
        f32 r = lo + (sm_absf(t[0]) - icf(w, e, 4018)) / (icf(w, e, 4019) - icf(w, e, 4018)) * (hi - lo);
        r = r - lo >= 0.0F ? r : lo;
        r = r - hi >= 0.0F ? hi : r;
        x->rate = r;
    }
    x->atk_add_status = icf(w, e, 4025) * sm_absf(t[0]);
}

// The ground up special (kinetic type 63, the common Super Jump Punch script): its frame 2 sets the situation to air on the floor it stands on and the
// map correction puts the fighter back until the script's loop takes off for good (RA-Bit 17); as Mario's (brawl_ft_mario.c brawl_mario_hi_land)
static void hi_land(World *w, Entity *e, s32 motion)
{
    (void)w;
    BrawlExt *x = brawl_ext(e);
    if (e->situation == SM_AIR && x->motion == motion && !ra_bit(x, 17) && e->coll.floor_line >= 0 && e->posture.pos.y <= e->posture.pos_prev.y)
        brawl_set_situation(w, e, SM_GROUND);
}

// The three statuses of Pokemon Change: the out-animation (0x115), the wait in the ball and the in-animation (brawl_players.c)
static bool poke_exec(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    s32 kind = brawl_kirby_copy_code_kind(w, e);
    if (kind == K_ZENIGAME) zenigame_exec(w, e, status);
    if (kind == K_LIZARDON) lizardon_exec(w, e, status);
    if (kind == K_LIZARDON && status == 0x118 && e->sm.frame == 0) tail_flame(w, e);
    if (status == 0x114 && kind == K_ZENIGAME) hi_land(w, e, 0x1E0);
    if (status == 0x114 && kind == K_LIZARDON) hi_land(w, e, 0x1D7);
    if (status == PK_LW) {
        if (brawl_can_swap(w, e)) brawl_poke_ball(w, e, (s32)e->sm.frame, -1, 0);
        if (brawl_form_exec(w, e)) return true;
        return false;
    }
    if ((kind == K_ZENIGAME && status == 0x11D) || (kind == K_FUSHIGISOU && status == 0x119) || (kind == K_LIZARDON && status == 0x117)) {
        if (brawl_form_exec(w, e)) return true;
    }
    if ((kind == K_ZENIGAME && status == 0x11E) || (kind == K_FUSHIGISOU && status == 0x11A) || (kind == K_LIZARDON && status == 0x118)) {
        if (brawl_form_in_exec(w, e)) return true;
    }
    (void)x;
    return false;
}

// ref: ftPokeLizardonTransactor::init (0x80A7366C), processUpdateTransact (0x80A737C0): the Flamethrower's two fuels (LA-Float 23 the speed's, IC 4006;
// 22 the size's, IC 4008) start full; each frame out of hitlag both refill (IC 4012 / 4013) unless the Breath status is on, and in its loop (RA-Basic 2 = 1)
// they drain (IC 4010 / 4011); between the floors (IC 4007 / 4009) and the full values. A fighter we never made through init has both at 0, so the
// first update fills them (as Bowser's, brawl_ft_koopa.c).
void brawl_lizardon_fuel(World *w, Entity *e, bool breath)
{
    BrawlExt *x = brawl_ext(e);
    if (x->la_float[22] == 0.0F && x->la_float[23] == 0.0F) {
        x->la_float[23] = icf(w, e, 4006);
        x->la_float[22] = icf(w, e, 4008);
    }
    f32 f26 = x->la_float[22], f27 = x->la_float[23];
    if (!breath) {
        f26 += icf(w, e, 4013);
        f27 += icf(w, e, 4012);
    } else if (x->ra_int[2] == 1) {
        f26 -= icf(w, e, 4011);
        f27 -= icf(w, e, 4010);
    }
    f32 e1 = f27 - icf(w, e, 4007) >= 0.0F ? f27 : icf(w, e, 4007);
    x->la_float[23] = e1 - icf(w, e, 4006) >= 0.0F ? icf(w, e, 4006) : e1;
    f32 e3 = f26 - icf(w, e, 4009) >= 0.0F ? f26 : icf(w, e, 4009);
    x->la_float[22] = e3 - icf(w, e, 4008) >= 0.0F ? icf(w, e, 4008) : e3;
}

// (Kirby's copy keeps the fuels in his LA-Floats 22 / 23 too: brawl_kcopy_update runs them each frame)
static void fuel_update(World *w, Entity *e, s32 status)
{
    if (brawl_char(w, e)->base.kind != K_LIZARDON) return;
    brawl_lizardon_fuel(w, e, status == 0x112);
}

static void lizardon_exec_common(World *w, Entity *e, s32 status) { fuel_update(w, e, status); }

// ref: ftPokeLizardonStatusUniqProcessBreath::execStatus (0x80A73F6C), in its loop (RA-Basic 2 = 1): a flame every IC 24002 frames (RA-Bit 19 makes the
// action's thread generate article 0), RA-Basic 0 counts the loop's frames, and the stick's y past 0.5 turns the head (RA-Float 4, by IC 4004 x the
// stick between -IC 4003 and IC 4002), which the node (RA-Basic 10, 310 = HeadN) shows as a turn of -IC 4005 x that. The sound and rumble are left out.
static void lizardon_exec(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status < 0x112) return;
    fuel_update(w, e, status);
    if (status != 0x112) return;
    s32 t1 = x->ra_int[2];
    // ref: the same execStatus (0x80A73F6C): the loop's mode change to 2 stops the status sounds; in the loop the two breath sounds start at the loop's
    // frame 3 (snd 5417) and 11 (5418). (Their volume follows the speed fuel, Sound.setSEVol: not reproduced, divergence brawl.pokemon.breath-volume.)
    if (t1 != x->ra_int[3]) {
        x->ra_int[3] = t1;
        if (t1 == 2) {
            brawl_sound_stop(w, e, 5417);
            brawl_sound_stop(w, e, 5418);
        }
    }
    if (t1 == 1) {
        if (x->ra_int[0] >= 3) {
            if (x->ra_int[7] == -1) {
                brawl_sound_play(w, e, 5417);
                x->ra_int[7] = 1;
            } else if (x->ra_int[0] >= 11 && x->ra_int[9] == -1) {
                brawl_sound_play(w, e, 5418);
                x->ra_int[9] = 1;
            }
        }
    }
    if (t1 != 1) {
        x->nov[0].on = 0;
        return;
    }
    if (x->ra_int[4] == 0) x->ra_bit[0] |= 1u << 19;
    s32 n = x->ra_int[4] + 1;
    if (n >= brawl_ic_basic_i(w, e, 24002)) n = 0;
    x->ra_int[4] = n;
    x->ra_int[0]++;
    f32 sy = x->pad.stick[1], rot = x->ra_float[4];
    if (sm_absf(sy) > 0.5F) {
        f32 e2 = rot + icf(w, e, 4004) * sy;
        f32 e3 = e2 - -icf(w, e, 4003) >= 0.0F ? e2 : -icf(w, e, 4003);
        f32 e4 = e3 - icf(w, e, 4002) >= 0.0F ? icf(w, e, 4002) : e3;
        x->ra_float[4] = rot = e4;
    }
    if (x->ra_int[10]) {
        static const f32 one[3] = { 1.0F, 1.0F, 1.0F };
        brawl_node_override_full(e, (s16)(x->ra_int[10] - 1), -rot * icf(w, e, 4005), one);
    }
}

// ref: ftPokeLizardonKinetic... m116:9b9c (Fighter::notifyEventAnimCmd), group 0x65 type 0x2C: if the rock (article 1) is out the fighter sends it the link event 2104
// (it is struck: its status 1) and raises RA-Bit 17
bool brawl_poke_event(World *w, Entity *e, u32 code)
{
    if (code != 0x2C || brawl_kirby_copy_code_kind(w, e) != K_LIZARDON) return false;
    Entity *rock = brawl_owner_article(w, e, 1);
    if (rock) {
        brawl_art_change_status(w, rock, 1);
        brawl_ext(e)->ra_bit[0] |= 1u << 17;
    }
    return true;
}

// ref: ftPokeZenigameStatusUniqProcessSpecialN::exitStatus (0x80A7DA8C): leaving the Water Gun's hold (status 279) for Wait or Fall (0 / 14) at full charge
// (LA-Basic 64 >= IC 24000) asks for the common script 26 (the white pulse of F.L.U.D.D.'s pump max, brawl_vfx.c kFlash26); any other next status removes it.
static bool poke_exit(World *w, Entity *e, s32 status, s32 next)
{
    // ref: ftPokeLizardonStatusUniqProcessCrushRock::exitStatus (m116:dd48): leaving Rock Smash (0x113) removes the rock (article 1, Article.removeExist),
    // unless the move had taken it (RA-Bit 18, the script's frame 4) and a hit ends the move (Damage .. Damage_Fly_Roll, Shield_Break_Fly,
    // Damage_Song_Start, Tread_Damage(_Air), Slip(_Down)): then, with fewer than two rocks out, RA-Bit 19 and Article.shoot let it go (its link event:
    // the rock's status 3, brawl_pkart_rock_shoot). The rock stayed in place for good when a grab or a hit cut the move (the fuzzer's obj_orphan /
    // obj_stuck article kind 14, 2026-11-20)
    if (brawl_kirby_copy_code_kind(w, e) == K_LIZARDON && status == 0x113) {
        BrawlExt *x = brawl_ext(e);
        Entity *rock = brawl_owner_article(w, e, 1);
        bool hit = (next >= 0x43 && next <= 0x46) || next == 0x56 || next == 0x5C || next == 0x6E || next == 0x70 || next == 0x89 || next == 0x8A;
        if (rock && ((x->ra_bit[0] >> 18) & 1u) && hit && brawl_art_active_num(w, e, 1) < 2) {
            x->ra_bit[0] |= 1u << 19;
            brawl_pkart_rock_shoot(w, e, rock);
        } else {
            brawl_art_remove_index(w, e, 1);
        }
        return false;
    }
    if (brawl_kirby_copy_code_kind(w, e) != K_ZENIGAME || (status != 0x117 && status != 0x118)) return false;
    BrawlExt *x = brawl_ext(e);
    if ((next == 0 || next == 14) && status == 0x117) {
        if (x->la_int[64] >= brawl_ic_basic_i(w, e, 24000)) brawl_gfx_common_flash(w, e, 26);
    } else {
        brawl_gfx_common_remove(w, e, 26);
    }
    return false;
}

#define POKE_UNIQ(k, ...) { .kind = (k), .init = poke_init, .exec = poke_exec, .exit = poke_exit, .refuse = poke_refuse, .update = poke_update, .init_common = poke_init_common, __VA_ARGS__ }
const BrawlUniq kBrawlUniqPokeZenigame = POKE_UNIQ(K_ZENIGAME, .kinetic = zenigame_kinetic, .energy = zenigame_energy);
const BrawlUniq kBrawlUniqPokeFushigisou = POKE_UNIQ(K_FUSHIGISOU);
const BrawlUniq kBrawlUniqPokeLizardon = POKE_UNIQ(K_LIZARDON, .exec_common = lizardon_exec_common);
