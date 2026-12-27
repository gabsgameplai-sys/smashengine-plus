// brawl_special.c — the approximate specials' template: what a fighter's own status (0x112 on: its
// specials and their follow-ups) does here when no uniq process of it is simulated.
//
// Brawl's specials are mostly their action and subaction scripts (the moveset: motions, hitboxes,
// kinetic changes, most transitions), which the PSA interpreter runs; each fighter's C++ uniq process
// (ft<Name>StatusUniqProcess*) adds the rest: its own kinetic types, the transition out when the
// motion ends or the fighter lands, charge and loop logic, articles. None of those is read here but
// Fox's (brawl_article.c); instead, for every fighter:
//   - a kinetic type of the fighter's own is the generic stand-in (brawl_status.c brawl_change_kinetic:
//     root motion on the ground; gravity, drift and root motion in the air), which switches to the
//     air one when the fighter runs off an edge;
//   - an air stand-in that lands takes Landing_Fall_Special after an up special, else Landing_Light;
//   - a motion that ended without a transition for two frames ends the status: Wait on the ground,
//     in the air Fall_Special after an up special, else Fall;
//   - a chain of fighter statuses longer than kMaxFrames, or a looping motion held kMaxLoop frames,
//     ends the same way (charges and loops whose release isn't simulated);
//   - a status without a script of its own ends at once (the uniq process would have chosen another);
//   - an up special's ground stand-in whose motion rises takes off, the air stand-in's root motion
//     carries it at most 30 units sideways, and the special turns to the stick held back;
//   - a special's catch goes on to an automatic forward throw;
//   - a few statuses have per-fighter templates (kTmpl: Fire Fox...).
// Not trace-checked: divergence brawl.specials.approx (research/brawl/divergences.toml).
#include "brawl_article.h"
#include "brawl_damage.h"
#include "brawl_game.h"
#include "brawl_status.h"
#include "brawl_uniq.h"

enum { SP_FIRST = 0x112, SP_N = 0x112, SP_LW = 0x115, ST_FALL_SPECIAL = 0x10, ST_LANDING_FALL_SPECIAL = 0x19 };
enum { SP_HI = 3, SP_GRAB = 0x80 };   // sp_family: an up special; flag: a special's grab (auto-throw)
static const u16 kMaxFrames = 300, kMaxLoop = 120;

// Per-fighter templates for the statuses whose motion comes from their uniq process (the values are
// eyeballed, not read from the game):
//   HOLD    a charge that nearly stops the fighter in the air
//   DASH    a burst along the stick (up when neutral) at `speed` for `frames`, gravity off (Fire Fox)
//   LAUNCH  an upward launch at `speed`, gravity on (Sonic's spring)
//   GOTO    the status has no script of its own: go on to `frames` (ground) / `speed` (air) at once
enum { T_HOLD = 1, T_DASH, T_LAUNCH, T_GOTO };
typedef struct SpTmpl { u8 kind; u16 status; u8 tmpl; u16 frames; f32 speed; } SpTmpl;
static const SpTmpl kTmpl[] = {
    { 0x06, 0x114, T_HOLD, 0, 0.0F }, { 0x06, 0x118, T_DASH, 19, 3.6F },     // Fox: Fire Fox
    { 0x13, 0x114, T_HOLD, 0, 0.0F }, { 0x13, 0x118, T_DASH, 19, 3.2F },     // Falco: Fire Bird
    { 0x2F, 0x123, T_LAUNCH, 0, 3.6F },                                      // Sonic: Spring Jump
    // Pokemon Change without another Pokemon (a lone one): nothing (brawl_players.c swaps otherwise)
    { 0x1D, 0x115, T_GOTO, 0, (f32)BST_FALL }, { 0x1E, 0x115, T_GOTO, 0, (f32)BST_FALL },
    { 0x1F, 0x115, T_GOTO, 0, (f32)BST_FALL },
    { 0x07, 0x11B, T_DASH, 14, 2.6F },                                       // Pikachu: Skull Bash
    { 0x2E, 0x11F, T_GOTO, 0, (f32)BST_FALL },                               // Snake: the Nikita's aim (no missile)
    { 0x23, 0x115, T_GOTO, 0, (f32)BST_FALL },                               // R.O.B.: the Gyro's charge (no gyro)
};

static const SpTmpl *tmpl_for(World *w, Entity *e, s32 status)
{
    s32 kind = brawl_char(w, e)->base.kind;
    if (status == SP_LW && brawl_can_swap(w, e)) return NULL;   // Pokemon Change with a Pokemon to go to (brawl_players.c)
    for (u32 i = 0; i < SM_ARRAY_COUNT(kTmpl); i++)
        if (kTmpl[i].kind == kind && kTmpl[i].status == status) return &kTmpl[i];
    return NULL;
}

// The template's frame: true if it owns the fighter's movement this frame.
static void run_tmpl(World *w, Entity *e, const SpTmpl *t)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
    switch (t->tmpl) {
    case T_HOLD:
        if (e->situation != SM_AIR) break;
        g->speed[1] *= 0.5F;
        for (int i = BRAWL_KE_MOTION; i <= BRAWL_KE_STOP; i++) x->en[i].speed[0] *= 0.8F;
        break;
    case T_DASH:
        if (!x->sp_state) {
            f32 sx = x->pad.stick[0], sy = x->pad.stick[1], m = sm_sqrtf(sx * sx + sy * sy);
            if (m < 0.3F || ((x->sp_family & 0x7F) != SP_HI && sm_absf(sx) < 0.3F))   // neutral: up (up special), else forward
                sx = (x->sp_family & 0x7F) == SP_HI ? 0.0F : (f32)e->posture.facing, sy = (x->sp_family & 0x7F) == SP_HI ? 1.0F : 0.0F, m = 1.0F;
            if (e->situation == SM_GROUND && sy < 0.0F) sy = 0.0F, sx = sx < 0.0F ? -1.0F : 1.0F, m = 1.0F;
            if (sx * (f32)e->posture.facing < 0.0F) e->posture.facing = -e->posture.facing;
            x->en_on &= ~(1u << BRAWL_KE_GRAVITY | 1u << BRAWL_KE_CONTROL | 1u << BRAWL_KE_MOTION);
            brawl_energy_reset(e, BRAWL_KE_STOP, 22, sx / m * t->speed, sy / m * t->speed, 0.0F);
            x->en[BRAWL_KE_STOP].brake[1] = 0.0F;
            x->sp_state = 1;
        } else if (x->sp_state == 1 && e->sm.frame > t->frames) {
            // the burst is over: fall as the air stand-in
            x->en[BRAWL_KE_STOP].speed[0] *= 0.3F;
            x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
            x->en[BRAWL_KE_STOP].brake[0] = 0.05F;
            g->speed[1] = 0.0F;
            x->en_on |= 1u << BRAWL_KE_GRAVITY;
            x->sp_state = 2;
        }
        break;
    case T_LAUNCH:
        if (!x->sp_state) {
            g->speed[1] = t->speed;
            x->en_on |= 1u << BRAWL_KE_GRAVITY;
            x->sp_kin = 0;   // no gravity hold for this one
            x->sp_state = 1;
        }
        break;
    case T_GOTO:
        x->pending_status = e->situation == SM_GROUND ? (s32)t->frames : (s32)t->speed;
        break;
    default:
        break;
    }
}

void brawl_sp_enter(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (brawl_uniq_for(w, e)) return;   // a fighter whose own code is ported (brawl_uniq.h): no stand-ins
    x->sp_ended = 0;
    x->sp_state = 0;
    // a special's catch box caught: the common Catch_Pull (brawl_grab.c); the grab goes on to an
    // automatic throw (SP_GRAB), the command grab's own holds and throws aren't simulated
    if (status == BST_CATCH_PULL && x->prev_status >= SP_FIRST) {
        x->sp_family |= SP_GRAB;
        return;
    }
    if (status == BST_CATCH_WAIT || status == BST_THROW) return;
    if (status >= SP_N && status <= SP_LW && x->prev_status < SP_FIRST) {
        x->sp_family = (u8)(status - SP_N + 1);
        x->sp_frames = 0;
        x->sp_dist = 0;
        // the special turns to the stick held back (most uniq processes' own turn on their first frames)
        if (x->pad.stick[0] * (f32)e->posture.facing < -0.3F) e->posture.facing = -e->posture.facing;
    } else if (status < SP_FIRST && status != ST_FALL_SPECIAL && status != ST_LANDING_FALL_SPECIAL) {
        x->sp_family = 0;
        x->sp_frames = 0;
    }
}

static void sp_end(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    (void)w;
    if (e->situation == SM_GROUND) x->pending_status = BST_WAIT;
    else x->pending_status = (x->sp_family & 0x7F) == SP_HI ? ST_FALL_SPECIAL : BST_FALL;
}

void brawl_sp_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (e->kind != SM_KIND_FIGHTER) return;
    if (x->status == BST_CATCH_WAIT && (x->sp_family & SP_GRAB)) {
        // the forward throw's term (Catch_Wait's exit script picks the throw by it)
        x->sp_family &= (u8)~SP_GRAB;
        x->term_id = 10101;
        brawl_change_status(w, e, BST_THROW);
        return;
    }
    if (x->status < SP_FIRST) return;
    if (x->sp_frames < 0xFFFF) x->sp_frames++;
    // a form swap (Zelda <-> Sheik, Pokemon Change): the handover, then the other's in-animation
    if (brawl_form_exec(w, e) || brawl_form_in_exec(w, e)) return;
    const SpTmpl *t = tmpl_for(w, e, x->status);
    if (t) run_tmpl(w, e, t);
    if (x->pending_status >= 0) return;
    // a status without a script of its own (the uniq process would have gone on): end it
    const BrawlChar *c = brawl_char(w, e);
    const Script *sc = x->status < (s32)c->nactions && c->actions[x->status] ? world_script(w, c->actions[x->status]) : NULL;
    if (!sc || !sc->nwords || SM_SCRIPT_OP(sc->words[0]) == SOP_RETURN || SM_SCRIPT_OP(sc->words[0]) == SOP_END) {
        sp_end(w, e);
        return;
    }
    // an up special's ground stand-in whose motion rises: take off
    if (x->sp_kin == 1 && (x->sp_family & 0x7F) == SP_HI && e->situation == SM_GROUND && x->transn_delta.y > 0.05F) {
        brawl_set_situation(w, e, SM_AIR);
        brawl_change_kinetic(w, e, x->kinetic);
    }
    // a ground kinetic of the scripts' in the air (run off an edge): the air stand-in
    if (e->situation == SM_AIR && !(x->en_on & (1u << BRAWL_KE_GRAVITY)) && !x->sp_kin && x->sp_state == 0 &&
        (x->kinetic == 6 || x->kinetic == 7 || x->kinetic == 14 || x->kinetic == 15 || x->kinetic == 16))
        brawl_change_kinetic(w, e, 1000);
    // a ground stand-in run off an edge: the air one
    if (x->sp_kin == 1 && e->situation == SM_AIR) brawl_change_kinetic(w, e, x->kinetic);
    // an air stand-in landed (the scripts didn't change the kinetic on reading the ground)
    if (x->sp_kin == 2 && e->situation == SM_GROUND) {
        x->pending_status = (x->sp_family & 0x7F) == SP_HI ? ST_LANDING_FALL_SPECIAL : BST_LANDING_LIGHT;
        return;
    }
    x->sp_ended = x->motion_ended && !x->loop ? (u8)(x->sp_ended + 1) : 0;
    // a looping motion (a charge, a spin) held for kMaxLoop frames ends too
    if (x->sp_ended >= 2 || x->sp_frames > kMaxFrames || (x->loop && e->sm.frame > kMaxLoop)) sp_end(w, e);
}
