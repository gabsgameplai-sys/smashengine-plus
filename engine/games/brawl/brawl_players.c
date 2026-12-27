// brawl_players.c — Brawl's players with several bodies (ARCHITECTURE §2.9): the Ice Climbers' Nana,
// Zelda <-> Sheik (down B) and the Pokemon Trainer's three Pokemon (Pokemon Change, down B).
//
// Nana (ftKind 0x10, Popo's files) is a PARTNER: the core's generic follow gives her Popo's input
// SM_FOLLOW_DELAY frames late with its sync and stand-in (sm_player.c); the game's own follow code is
// unread (claim brawl.nana.follow, divergence brawl.nana.follow). Her KO costs no stock; she comes back
// with Popo's next stock, and goes down with him (the core's stock rules, GameModule.respawn: both
// through Dead, Standby and the revival platform, hers beside his). Her specials are Popo's, played
// from the delayed input (both climbers do the move; no Belay pull, no Nana-only ice).
//
// The forms swap at the end of the down special's out-animation (the action scripts' SpecialLw / the
// Pokemon's SpecialLwIn, status 0x115, read with brawltool action): the other form takes the player
// where the first stood, with its damage, facing and jumps used, and plays its in-animation (Zelda
// 0x11B SpecialLw2, Sheik 0x11E SpecialLw2; Squirtle 0x11E, Ivysaur 0x11A, Charizard 0x118, their
// SpecialLwOut). Not simulated: the Trainer (the ball's throw, his body in the background), the
// Pokemon's stamina (StaminaWait: Fatigue), the Pokemon's type effectiveness; the swap is quicker than
// the game's (no time in the ball). Samus -> Zero Suit is the Final Smash's, not simulated (Zero Suit
// Samus has a cell of her own). Divergence brawl.forms.swap.
#include <string.h>

#include "brawl_article_int.h"
#include "brawl_fxevent.h"
#include "brawl_game.h"
#include "brawl_hit.h"
#include "brawl_sound.h"
#include "brawl_status.h"
#include "brawl_uniq.h"
#include "sm_player.h"

enum { K_ZELDA = 0x0D, K_SHEIK = 0x0E, K_POPO = 0x0F, K_NANA = 0x10, K_LIZARDON = 0x1D, K_ZENIGAME = 0x1E, K_FUSHIGISOU = 0x1F };
enum { SP_LW = 0x115 };

// ref: the order the Trainer sends them out (Squirtle, Ivysaur, Charizard)
u32 brawl_bodies(s32 kind, SmBodySpec *out, u32 max)
{
    static const s32 kRot[3] = { K_ZENIGAME, K_FUSHIGISOU, K_LIZARDON };
    u32 n = 0;
    memset(out, 0, sizeof *out * max);
    switch (kind) {
    case K_POPO:
        if (max >= 1) out[n].kind = K_NANA, out[n++].role = SM_BODY_PARTNER;
        break;
    case K_ZELDA: case K_SHEIK:
        if (max >= 1) out[n].kind = kind == K_ZELDA ? K_SHEIK : K_ZELDA, out[n++].role = SM_BODY_FORM;
        break;
    case K_ZENIGAME: case K_FUSHIGISOU: case K_LIZARDON: {
        s32 at = kind == K_ZENIGAME ? 0 : kind == K_FUSHIGISOU ? 1 : 2;
        for (s32 k = 1; k < 3 && n < max; k++) out[n].kind = kRot[(at + k) % 3], out[n++].role = SM_BODY_FORM;
        break;
    }
    default:
        break;
    }
    return n;
}

// The down special's statuses of a fighter that swaps: the out-animation, the status its script goes on
// to when that ends (the Pokemon's wait in the ball: no motion), and the other form's in-animation.
typedef struct SwapDef { s32 kind, out, after, in, limbo; } SwapDef;   // (limbo: the ticks between the out-animation's end and the other form's first, 0 none)
static const SwapDef kSwaps[] = {
    // (Zelda's out-animation ends 49 frames in, then 63 ticks pass before Sheik's in-animation; Sheik's ends 36 in, then 50: the probe, sp_zelda_transform / sp_sheik_transform;
    // in the game's blank the fighter's record is gone and a transformation item (kind 152) stands where it was; claim brawl.forms.transform-time)
    { K_ZELDA, SP_LW, -1, 0x11B, 63 }, { K_SHEIK, SP_LW, -1, 0x11E, 50 },
    // (the Pokemon: the out-animation's end goes on to the motionless status and the Pokemon is gone while the ball is thrown and opens: 44 ticks when the
    // Trainer is ready, up to 25 more when he is not (the probe, chain / var scenarios: the Trainer's own state is not simulated; divergence brawl.pokemon.trainer))
    { K_ZENIGAME, SP_LW, 0x11D, 0x11E, 65 }, { K_FUSHIGISOU, SP_LW, 0x119, 0x11A, 44 }, { K_LIZARDON, SP_LW, 0x117, 0x118, 44 },
};

static const SwapDef *swap_def(s32 kind)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kSwaps); i++)
        if (kSwaps[i].kind == kind) return &kSwaps[i];
    return NULL;
}

// the blank a Pokemon Change of this body will last (the ball's wait included)
s32 brawl_swap_limbo(World *w, const Entity *e)
{
    const SwapDef *d = swap_def(brawl_char(w, e)->base.kind);
    return d ? d->limbo : 0;
}

bool brawl_can_swap(World *w, const Entity *e)
{
    return swap_def(brawl_char(w, e)->base.kind) && player_is_active(w, e) && player_next_form(w, e->fighter.port) >= 0;
}

// The Pokemon Trainer's ball (wnPokeTrainerMBall, an item of the Trainer's file; the Trainer and the ball are not simulated, divergence brawl.pokemon.trainer):
// its effects (ef_poketrainer, file 29) and sounds, requested at the ball's own ticks. Probe sp_squirtle_change (the ball is made 4 ticks into the out-animation,
// where the Pokemon stood, 1.2 above its feet): 4 ef 5 + ef 1, 5 snd 5324, 20 snd 5326; the blank's start ef 6; 28 ticks before the blank's end ef 2; 2 before it
// ef 4 + snd 5328; at its end snd 5327 and the Trainer's call 2158 (and 2162 as the Pokemon goes in, 230). The ball's model and its hold are not drawn.
// `at` counts the out-animation's frames when blank < 0, else the blank's ticks so far (`len` its length).
void brawl_poke_ball(World *w, Entity *e, s32 at, s32 blank, s32 len)
{
    const f32 y = 1.2F;
    if (blank < 0) {
        if (at == 1) brawl_sound_play(w, e, 2162);
        if (at == 4) {
            brawl_art_effect(w, e, (29u << 16) | 5u, -1, v3(0.0F, y, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);   // (ef 1 is the Trainer's own: brawl_art_poke.c)
        }
        if (at == 5) brawl_sound_play(w, e, 5324);
        if (at == 20) brawl_sound_play(w, e, 5326);
        return;
    }
    if (blank == 1) brawl_art_effect(w, e, (29u << 16) | 6u, -1, v3(0.0F, y, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);
    if (blank == len - 2) {
        brawl_art_effect(w, e, (29u << 16) | 4u, -1, v3(0.0F, y, 0.0F), v3(0.0F, 0.0F, 0.0F), 0.8F, false, false);
        brawl_sound_play(w, e, 5328);
    }
    if (blank == len) {
        brawl_sound_play(w, e, 5327);
        {   // the Trainer's call by the Pokemon that goes in (the probe's chain: Ivysaur 2158, Charizard 2150, Squirtle 2154; claim brawl.pokemon.trainer-voice)
            const Entity *nx = player_body_c(w, e->fighter.port, player_next_form(w, e->fighter.port));
            brawl_sound_play(w, e, nx ? brawl_poke_voice(brawl_char(w, nx)->base.kind) : 2158);
        }
    }
}

// Once a frame from the specials' exec: the handover at the out-animation's end. True if e handed over
// (it is dormant now).
bool brawl_form_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    const SwapDef *d = swap_def(brawl_char(w, e)->base.kind);
    if (d && !brawl_can_swap(w, e) && d->after >= 0 && x->status == d->after && x->pending_status < 0) {
        // a Pokemon with no other to send out (a match without the Trainer): the ball's wait has nothing to hand over to; it stands again
        x->pending_status = e->situation == SM_GROUND ? BST_WAIT : BST_FALL;
        return false;
    }
    if (!d || !brawl_can_swap(w, e)) return false;
    if (d->limbo > 0) {
        // Zelda and Sheik: the out-animation's action script ends with Terminate Instance (0C 05, brawl_form_terminate) and the fighter is gone for the
        // blank (hidden and untouchable here; the game's record is a stand-in item), then the other form takes over
        if (!x->form_wait) {
            // the Pokemon: no script op ends the fighter, its out-animation's end does (the script's Change Action to the motionless status)
            if (d->after < 0 || !((x->status == d->out && x->motion_ended) || x->status == d->after)) return false;
            x->form_wait = (u8)d->limbo;
            hitbox_clear_all(&e->hit);
        }
        if (brawl_is_pokemon(brawl_char(w, e)->base.kind)) brawl_poke_ball(w, e, 0, d->limbo - x->form_wait + 1, d->limbo);
        if (--x->form_wait > 0) {
            x->hidden = 1;
            hitbox_clear_all(&e->hit);
            e->hit.body.state = SM_HURT_INTANGIBLE;
            return true;
        }
        x->hidden = 0;
    } else {
        bool ended = (x->status == d->out && x->motion_ended) || (d->after >= 0 && x->status == d->after);
        if (!ended) return false;
    }
    s32 to = player_next_form(w, e->fighter.port);
    Situation sit = e->situation;
    // (the Pokemon's stamina belongs to the Pokemon: kept through the wake, brawl_ft_poke.c)
    f32 stam[2] = { 0, 0 };
    s32 stam_sec = 0;
    {
        const Entity *peek = player_body_c(w, e->fighter.port, to);
        if (peek && brawl_is_pokemon(brawl_char(w, peek)->base.kind)) {
            stam[0] = brawl_cext(peek)->poke_stam;
            stam_sec = brawl_cext(peek)->poke_sec;
        }
    }
    Entity *dst = player_form_wake(w, e, to);
    if (!dst) return false;
    if (brawl_is_pokemon(brawl_char(w, e)->base.kind)) brawl_gfx_kill_all(w, e);   // (its tail flame and the like go with the body that leaves)
    brawl_fighter_reinit(w, dst);
    BrawlExt *y = brawl_ext(dst);
    if (brawl_is_pokemon(brawl_char(w, dst)->base.kind)) {
        y->poke_stam = stam[0];
        y->poke_sec = stam_sec;
        brawl_poke_start(y);   // (LA-Float 19 / 20 from the module again: the first record already shows the stamina)
        brawl_poke_arrive(w, dst);
    }
    y->input_enabled = 1;
    y->pad = x->pad;
    y->la_int[1] = x->la_int[1];   // the jumps used (LA-Basic 1)
    // ref: the game keeps both forms as fighters of their own: Sheik's stored needles (LA-Basic 64, LA-Bit 61) survive a Transform to Zelda and back (the probe,
    // sp_sheik_form_needles: the second charge runs 36 frames, not 90) and go with a KO of either form (sp_sheik_form_ko_needles). The carrier is Zelda's own
    // LA-Basic 64 while Sheik sleeps (Zelda uses neither); claim brawl.sheik.form-needles
    if (brawl_char(w, e)->base.kind == K_SHEIK || brawl_char(w, e)->base.kind == K_ZELDA) {
        y->la_int[64] = x->la_int[64];
        y->la_bit[1] = (y->la_bit[1] & ~(1u << (61 - 32))) | (x->la_bit[1] & (1u << (61 - 32)));
    }
    // the air speed the out-animation had (its gravity and drift)
    y->en[BRAWL_KE_GRAVITY] = x->en[BRAWL_KE_GRAVITY];
    y->en[BRAWL_KE_CONTROL] = x->en[BRAWL_KE_CONTROL];
    const SwapDef *dd = swap_def(brawl_char(w, dst)->base.kind);
    brawl_set_situation(w, dst, sit);
    brawl_change_status(w, dst, dd ? dd->in : (sit == SM_GROUND ? BST_WAIT : BST_FALL));
    if (dst->situation != sit) brawl_set_situation(w, dst, sit);
    if (swap_def(brawl_char(w, e)->base.kind) && swap_def(brawl_char(w, e)->base.kind)->limbo > 0) {
        y->skip_step = 1;   // (it comes in during the frame: the rest of it only plays its animation, state frame 0 and animation frame 1 on its first record)
        // (a body earlier in the slot order has had its act already, as the one asleep: its animation is played here instead; Charizard's change to Squirtle, sp_pokemon_change_chain)
        if (entity_index(w, dst) < entity_index(w, e)) brawl_xg_held(w, dst);
    }
    return true;
}

// A KO'd Pokemon: the player goes on with the next Pokemon in the order, which enters the stage by the rebirth (the Trainer sends the next one out; the stocks and
// the damage are the player's, gmPlayerInitData). Returns its body, NULL if the player has no other.
Entity *brawl_ko_handover(World *w, Entity *e)
{
    if (!brawl_can_swap(w, e)) return NULL;
    s32 to = player_next_form(w, e->fighter.port);
    f32 stam = 0.0F;
    s32 sec = 0;
    const Entity *peek = player_body_c(w, e->fighter.port, to);
    if (peek && brawl_is_pokemon(brawl_char(w, peek)->base.kind)) stam = brawl_cext(peek)->poke_stam, sec = brawl_cext(peek)->poke_sec;
    Entity *dst = player_form_wake(w, e, to);
    if (!dst) return NULL;
    brawl_gfx_kill_all(w, e);
    brawl_fighter_reinit(w, dst);
    BrawlExt *y = brawl_ext(dst);
    y->poke_stam = stam;
    y->poke_sec = sec;
    brawl_poke_start(y);
    brawl_poke_arrive(w, dst);
    y->input_enabled = 1;
    y->pad = brawl_ext(e)->pad;
    return dst;
}

// 0C 05 (Terminate Instance) in the out-animation's action script: Zelda's and Sheik's fighter ends and the blank begins (see brawl_form_exec). False for a
// fighter that doesn't swap this way (the script's op does nothing else here)
bool brawl_form_terminate(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    const SwapDef *d = swap_def(brawl_char(w, e)->base.kind);
    if (!d || d->limbo <= 0 || x->status != d->out || x->form_wait || !brawl_can_swap(w, e)) return false;
    x->form_wait = (u8)d->limbo;
    {   // her fighter ends: the follow effects of the out-animation (PtcZeldaChangeStart on two bones) go with it (probe: lives 37 / 50 of 53)
        f32 f[3] = { 0 };
        s32 iv[3] = { (14 << 16) | 13, 0, 0 };
        brawl_gfx_event(w, e, 0x11150000u, f, iv, 3);
    }
    // ref: wnDummyFighter::activate (the stand-in item of kind 152): PtcZeldaChangeFlashA (ef_zelda 19) where she stood, for the blank (probe: life 63)
    brawl_art_effect(w, e, (14u << 16) | 19u, -1, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);
    return true;
}

// The in-animation's end: Wait or Fall (the uniq process would; the scripts' own ends may come first).
bool brawl_form_in_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    const SwapDef *d = swap_def(brawl_char(w, e)->base.kind);
    if (!d || x->status != d->in) return false;
    if (x->motion_ended && x->pending_status < 0) x->pending_status = e->situation == SM_GROUND ? BST_WAIT : BST_FALL;
    return x->pending_status >= 0;
}
