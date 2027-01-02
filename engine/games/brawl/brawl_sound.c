// brawl_sound.c — Brawl's sounds as cosmetic events (see brawl_sound.h).
//
// Everything here only emits (sim_emit), draws rng_cosmetic and writes the sfx thread's own state
// (BrawlExt.sfx), which nothing else reads: the gameplay traces are unchanged by it.
#include "brawl_sound.h"

#include <string.h>

#include "brawl_fighters.h"
#include "brawl_fxevent.h"
#include "brawl_game.h"
#include "brawl_kirby_copy.h"
#include "brawl_script.h"

// ref: the voice events' lists, read off the data (claim brawl.sound.voice-lists): Ottotto (sub 0xCE)
// plays list 4 through 0C 1D for Mario, Fox and Meta Knight and list 5 through 0C 1E for Marth and Pit,
// and those are each one's Ottotto list; Meta Knight's final smash (0C 1E) list 5; 0C 0B the attack
// voices (list 2); 0C 19 the damage voices (list 1: Fighter::notifyEventAnimCmd's case code - 5 takes the Misc Sound List by +8 per
// case, the probe's Fox 1235 / 1250 and Link's 556..559; case 19 = list 0 (event 0C 18) isn't known to any script). 0C 1F (Snake only) is taken as list 6.
s32 brawl_voice_list(u32 event)
{
    switch (event) {
    case 0x0C19: return 1;
    case 0x0C0B: return 2;
    case 0x0C1D: return 4;
    case 0x0C1E: return 5;
    case 0x0C1F: return 6;
    default: return -1;
    }
}

static s32 ft_kind(const World *w, const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER) return -1;
    const CharData *c = entity_char(w, e);
    return c ? c->kind : -1;
}

static void emit_sfx(World *w, Entity *e, u32 id, u32 flags, u32 event)
{
    bool f = e->kind == SM_KIND_FIGHTER;
    u32 motion = f ? (u32)brawl_cext(e)->motion : 0xFFFFFFFFu, status = f ? (u32)brawl_cext(e)->status : 0xFFFFFFFFu;
    u32 a[BSFX_NARGS] = { id, flags, event, (u32)ft_kind(w, e), motion, status };
    sim_emit(w, e, BRAWL_EV_SFX, a, BSFX_NARGS);
}

// A sound the sim itself decides on (not a script's event): a play of the brsar sound `id` for `e`, event 0A 00.
void brawl_sound_play(World *w, Entity *e, u32 id) { emit_sfx(w, e, id, 0, 0x0A00); }

// soSoundModuleImpl::playStatusSE(id) from the sim's own code (Fighter::processDamageFlySe's crowd sound): a play, event 0A 00.
void brawl_sound_status(World *w, Entity *e, u32 id) { emit_sfx(w, e, id, 0, 0x0A00); }

static void emit_stop(World *w, Entity *e, u32 mode, u32 id)
{
    u32 a[2] = { mode, id };
    sim_emit(w, e, BRAWL_EV_SFX_STOP, a, 2);
}

void brawl_sound_stop(World *w, Entity *e, u32 id) { emit_stop(w, e, BSTOP_ID, id); }
void brawl_sound_stop_all(World *w, Entity *e) { emit_stop(w, e, BSTOP_OWNER, 0); }
void brawl_sound_motion_stop(World *w, Entity *e, u32 status) { emit_stop(w, e, BSTOP_MOTION, status); }
void brawl_sound_gone(World *w, Entity *e) { emit_stop(w, e, BSTOP_GONE, 0); }

// ref: soSoundModuleImpl::notifyEventChangeStatus (0x80761F50): stopStatusSE (sndSystem::stopGroup of the status sounds' group, the one
// playStatusSE plays into: PSA 0A 02) unless the new status's data word 3 has bit 4 (claim brawl.sound.status-se)
void brawl_sound_status_changed(World *w, Entity *e, s32 to, u32 d3)
{
    if (!(d3 & (1u << 4))) emit_stop(w, e, BSTOP_STATUS, (u32)to);
}

// ref: ftStatusUniqProcessDead::initStatus (0x8087BE28), Dead_Mode 0 (the side and bottom exits): the common sound 71, then the fighter's KO voice,
// entry 0 of the sound-id data's list 3 (its pointer at +0x18; the Misc Sound List 3), or entry 1 when a randi(N) draw is 0 (N = the value of
// IC 23017, which the attribute order doesn't give: 6 for every fighter probed, Pit's 20; claim brawl.sound.fighter-ko). The draw is the game's
// (rng_gameplay: this tick's randi of the Dead status's initStatus in the oracle), so the sim's stream moves as the game's does. The top exit's
// Dead_Mode 1 / 2 play their own (brawl_sound_ko_star, brawl_sound_ko_screen).
void brawl_sound_ko(World *w, Entity *e)
{
    emit_sfx(w, e, BSND_KO, 0, 0x0A00);
    u32 entry = 0;
    u32 n = ft_kind(w, e) == 0x17 ? 20u : 6u;
    if (rng_gameplay(w, entity_index(w, e), "ko_voice", n) == 0) entry = 1;
    u32 a[4] = { BRAWL_VOICE_LIST_KO, entry, (u32)ft_kind(w, e), 0x0C00u };
    sim_emit(w, e, BRAWL_EV_VOICE, a, 4);
}

// ref: ftStatusUniqProcessDead::initStatus, Dead_Mode 1 (the star KO): entry 2 of the KO voice list (the sound-id data's +0x18, +0x8)
void brawl_sound_ko_star(World *w, Entity *e)
{
    u32 a[4] = { BRAWL_VOICE_LIST_KO, 2, (u32)ft_kind(w, e), 0x0C00u };
    sim_emit(w, e, BRAWL_EV_VOICE, a, 4);
}

// ref: ftStatusUniqProcessDead::execStatus, Dead_Mode 2 (the screen KO hits the camera): an entry of voice list 1 (the sound-id data's +0x8,
// its count at +0xC) by randi(count), the game's gameplay draw (the raw word, scaled by the list's length as the voice events' picks)
void brawl_sound_ko_screen(World *w, Entity *e)
{
    u32 roll = rng_gameplay(w, entity_index(w, e), "dead_fall_voice", 0) & 0x7FFFFFFFu;
    u32 a[4] = { 1, roll, (u32)ft_kind(w, e), 0x0C19u };
    sim_emit(w, e, BRAWL_EV_VOICE, a, 4);
}

// ref: soSoundModuleImpl::notifyEventAnimCmd (0x80761670) for module 0A; pm-hax Events.txt 365-432
// and BrawlCrate's event dictionary for what each code does (claim brawl.sound.psa-ops):
//   0A 00 / 0A 01 / 0A 05 / 0A 07 play; 0A 02 play a status sound (playStatusSE: it ends with the status, claim
//   brawl.sound.status-se); 0A 03 stop that id;
//   0A 09 / 0A 0A play (plus a sound for the floor's material, not reproduced: divergence
//   brawl.audio.floor-sounds); 0A 06 (no argument) stops the status sounds (stopStatusSE, as a status change does: Tabuu's
//   MachineGun ends its rapid fire 9847 with it at frame 212; claim brawl.sound.psa-ops).
// The voice events play a random entry of a Misc Sound List (brawl_voice_list); the pick is drawn from
// the cosmetic stream (divergence brawl.audio.voice-rng).
bool brawl_sound_op(World *w, Entity *e, u32 ev, const u32 *pr, u32 np)
{
    u32 code = ev >> 16;
    s32 list = brawl_voice_list(code);
    if (list >= 0) {
        // ref: Fighter::notifyEventAnimCmd (0x8083E4B8): list[randi(count)], the game's gameplay draw (mtRand: entry = raw * count >> 31); the sim
        // takes the 31-bit word and the presentation scales it by the list's length (claim brawl.sound.voice-pick)
        u32 roll = rng_gameplay(w, entity_index(w, e), "voice", 0) & 0x7FFFFFFFu;
        u32 a[4] = { (u32)list, roll, (u32)ft_kind(w, e), code };
        sim_emit(w, e, BRAWL_EV_VOICE, a, 4);
        return true;
    }
    if ((code >> 8) != 0x0A) return false;
    u32 id = np >= 1 ? pr[1] : 0xFFFFFFFFu;
    switch (code) {
    case 0x0A00: case 0x0A01: case 0x0A05: case 0x0A07: case 0x0A09: case 0x0A0A:
        if (np >= 1) emit_sfx(w, e, id, 0, code);
        return true;
    case 0x0A02:
        if (np >= 1) emit_sfx(w, e, id, BSFX_F_TRANSIENT, code);
        return true;
    case 0x0A03:
        if (np >= 1) emit_stop(w, e, BSTOP_ID, id);
        return true;
    case 0x0A06:   // ref: soSoundModuleImpl::notifyEventAnimCmd (0x80761670) case 6: stopStatusSE (0x807615C0), the status group (no status change: no status to learn)
        emit_stop(w, e, BSTOP_STATUS, 0xFFFFFFFFu);
        return true;
    default:
        return true;   // the rest (0A 04 the hit-sound flag, 0A 08 the landing sound): nothing
    }
}

// ref: soSoundModuleImpl::notifyEventCollisionHit / playHitSE (0x80761FF8, 0x80761FA4): the hitbox's sound
// level (flags bits 6-7) and type (bits 9-13; brawllib_rs script_ast HitBoxSound). The presentation maps
// them to a common sound (claim brawl.sound.hit-se). A hit of no power plays sound 15 instead whatever its type (soSoundModuleImpl::playHitSE
// 0x80761FA4: playDamageSE only when the power is above 0; the probe's Gale Boomerang wind box on Fox, sp_link_boomerang_hit; claim
// brawl.sound.hit-se-zero): the fifth argument.
void brawl_sound_hit(World *w, Entity *victim, s32 attacker, u32 flags, f32 power)
{
    u32 a[5] = { (flags >> 9) & 0x1F, (flags >> 6) & 3, (u32)attacker, flags, power > 0.0F ? 0u : 1u };
    sim_emit(w, victim, BRAWL_EV_HIT_SFX, a, 5);
}

// --- the sfx thread ------------------------------------------------------------------------------------

static const Script *gfx_script(const World *w, const Entity *e)
{
    const BrawlChar *c = brawl_char(w, e);
    const BrawlExt *x = brawl_cext(e);
    if (x->motion < 0 || (u32)x->motion >= c->nsubs || !c->subs[x->motion].gfx) return NULL;
    return world_script(w, c->subs[x->motion].gfx);
}

static const Script *sfx_script(const World *w, const Entity *e)
{
    const BrawlChar *c = brawl_char(w, e);
    const BrawlExt *x = brawl_cext(e);
    if (x->motion < 0 || (u32)x->motion >= c->nsubs || !c->subs[x->motion].sfx) return NULL;
    return world_script(w, c->subs[x->motion].sfx);
}

static bool mod_full_threads(const World *w, const Entity *e)
{
    const BrawlFighterFiles *ff = brawl_fighter_by_kind(brawl_char(w, e)->base.kind);
    return ff && ff->mod;
}

void brawl_sound_motion(World *w, Entity *e, s32 old_motion, s32 sub, f32 frame)
{
    if (e->kind != SM_KIND_FIGHTER) return;
    BrawlExt *x = brawl_ext(e);
    BrawlSfxThread *t = &x->sfx;
    bool stepped = x->sfx_tick == (u16)(w->tick + 1);   // (the old thread's step of this tick already ran the events of the frame we start at)
    // a subaction change ends nothing in the game (soSoundModuleImpl has no motion observer; the status sounds, 0A 02, end with the
    // status: brawl_sound_status_changed); the presentation ends the owner's looping sounds started in another status here as a safety
    // net for a stop our scripts miss (divergence brawl.sound.loop-status-net)
    if (old_motion >= 0) emit_stop(w, e, BSTOP_MOTION, (u32)x->status);
    if (mod_full_threads(w, e)) {
        // Mod movesets put gameplay logic in the gfx/sfx threads (hitbox termination, Change Action,
        // variables, momentum: e.g. Shovel Knight's SpecialSLoop drains its charge in the gfx thread).
        // Run them as real script threads through the gameplay VM instead of the cosmetic interpreter.
        memset(t, 0, sizeof *t);
        memset(&x->gfx, 0, sizeof x->gfx);
        const BrawlChar *mc = brawl_char(w, e);
        const BrawlSub *ms = sub >= 0 && (u32)sub < mc->nsubs ? &mc->subs[sub] : NULL;
        memset(&e->scripts[BRAWL_THREAD_GFX], 0, sizeof e->scripts[BRAWL_THREAD_GFX]);
        memset(&e->scripts[BRAWL_THREAD_SFX], 0, sizeof e->scripts[BRAWL_THREAD_SFX]);
        x->mod_gfx_fresh = x->mod_sfx_fresh = 0;
        x->switch_value[BRAWL_THREAD_GFX] = x->switch_value[BRAWL_THREAD_SFX] = 0;
        x->switch_done[BRAWL_THREAD_GFX] = x->switch_done[BRAWL_THREAD_SFX] = 0;
        x->waited &= ~((1u << BRAWL_THREAD_GFX) | (1u << BRAWL_THREAD_SFX));
        memset(x->mterm_pc[BRAWL_THREAD_GFX], 0, sizeof x->mterm_pc[BRAWL_THREAD_GFX]);
        memset(x->mterm_pc[BRAWL_THREAD_SFX], 0, sizeof x->mterm_pc[BRAWL_THREAD_SFX]);
        if (ms && ms->gfx) {
            script_start(&e->scripts[BRAWL_THREAD_GFX], ms->gfx, 1.0F, frame, frame > 0.0F);
            x->mod_gfx_fresh = 1;
        }
        if (ms && ms->sfx) {
            script_start(&e->scripts[BRAWL_THREAD_SFX], ms->sfx, 1.0F, frame, frame > 0.0F);
            x->mod_sfx_fresh = 1;
        }
        return;
    }
    memset(t, 0, sizeof *t);
    const BrawlChar *c = brawl_char(w, e);
    // the gfx thread (the graphic-effect events) starts the same way
    BrawlSfxThread *g = &x->gfx;
    memset(g, 0, sizeof *g);
    if (sub >= 0 && (u32)sub < c->nsubs && c->subs[sub].gfx) {
        g->on = 1;
        g->fresh = 1;
        g->timer = 1.0F - frame;
        g->skip = frame > 0.0F;
    }
    if (sub < 0 || (u32)sub >= c->nsubs || !c->subs[sub].sfx) return;
    t->on = 1;
    t->fresh = 1;
    // as script_start with the animation's rate 1: the first step runs the events of the start frame
    t->timer = 1.0F - frame;
    // A subaction started part-way (a walk's speed change keeps the phase) doesn't replay the sounds
    // before its start frame: its first step only catches up (as the survey's fast-forward rule,
    // research/survey/audio.md §4.2; divergence brawl.audio.sfx-pass-frame)
    t->skip = frame > 0.0F ? (stepped ? 2 : 1) : 0;   // (2: the events of the start frame have run already)
}

static f32 as_f(u32 u)
{
    union { u32 u; f32 f; } v = { u };
    return v.f;
}

// One step of the thread (sm_script.c:script_step's timing, with only the ops an sfx thread uses): script
// `s` on a clock at `frame`, `looped` when its animation wrapped this frame.
static void run(World *w, Entity *e, BrawlSfxThread *t, const Script *s, f32 rate, f32 frame, bool looped, bool fxthread)
{
    if (!s) {
        t->on = 0;
        return;
    }
    if (t->wait_loop) {
        // 01 00 "Loop Rest 1 for Goto": the thread waits for the animation to loop (claim
        // brawl.psa.loop-rest-goto), then carries on from the loop's frame
        if (!looped) return;
        t->wait_loop = 0;
        t->timer = -frame;
    } else {
        t->timer -= rate;
    }
    for (u32 guard = 0; guard < 512 && t->on && t->timer <= 0.0F; guard++) {
        if (t->pc >= s->nwords) {
            t->on = 0;
            break;
        }
        u32 h = s->words[t->pc], op = SM_SCRIPT_OP(h), n = SM_SCRIPT_NARGS(h);
        const u32 *a = &s->words[t->pc + 1];
        u32 next = t->pc + 1 + n;
        switch (op) {
        case SOP_END:
            t->on = 0;
            return;
        case SOP_WAIT_REL:
            t->timer += as_f(a[0]);
            if (!fxthread && t->skip == 1 && t->timer == 0.0F) t->skip = 0;   // (a chain of relative waits that lands on the start frame: as the absolute one below)
            break;
        case SOP_WAIT_ABS:
            t->timer = as_f(a[0]) - frame;
            // a graphics thread started part-way only drops the events before its frame: those after a wait that lands on the frame itself run
            // (Bowser's air Fire Breath, switched to the ground loop on frame 3, spawns its mouth flame on that frame: probe sp_bowser_breath_air)
            if (t->skip == 1 && t->timer == 0.0F) t->skip = 0;   // (the sfx thread too: Nana's Squall Hammer motion switched to the ground one on frame 38 plays its sound 4276 there, probe sp_popo_s_air tick 278)
            break;
        case SOP_LOOP_BEGIN:
            if (t->lsp < BRAWL_SFX_STACK) {
                t->loop_pc[t->lsp] = (u16)next;
                t->loop_n[t->lsp] = (s16)a[0];
                t->lsp++;
            }
            break;
        case SOP_LOOP_END:
            if (t->lsp && --t->loop_n[t->lsp - 1] != 0) next = t->loop_pc[t->lsp - 1];
            else if (t->lsp) t->lsp--;
            break;
        case SOP_LOOP_BREAK:
            if (t->lsp) t->lsp--;
            next = a[0];
            break;
        case SOP_CALL:
            if (t->sp < BRAWL_SFX_STACK) t->ret[t->sp++] = (u16)next;
            next = a[0];
            break;
        case SOP_RETURN:
            if (!t->sp) {
                t->on = 0;
                return;
            }
            next = t->ret[--t->sp];
            break;
        case SOP_GOTO: next = a[0]; break;
        case SOP_WAIT_LOOP:
            // 01 00 "Loop Rest 1 for Goto" (compiled to a wait for the loop, brawl_script.c): the thread waits for the animation to wrap
            // before its closing Goto replays the script. Without this the Goto spun until the guard, a frame's worth of the script's
            // events each tick (Marth's Run gfx: the run smoke 146 times a tick, the game once per 7). claim brawl.psa.loop-rest-goto
            t->wait_loop = 1;
            t->pc = (u16)next;
            return;
        case SOP_YIELD:
            t->timer += rate;
            t->pc = (u16)next;
            return;
        case SOP_GAME: {
            if (n < 3) break;
            u32 gop = a[0], ev = a[1], target = a[2];
            const u32 *pr = a + 3;
            u32 np = (n - 3) / 2;
            switch (gop) {
            case BRAWL_SOP_IF:
            case BRAWL_SOP_AND:
            case BRAWL_SOP_OR:
                // the requirements only read the fighter (brawl_psa.c req_eval)
                if (np >= 1 && target != BRAWL_NO_TARGET && !brawl_requirement(w, e, pr[1], pr + 2, np - 1)) next = target;
                break;
            case BRAWL_SOP_CASE:
                // a Switch in an sfx thread (Kirby's and Lucario's four) takes its Default: the switch's value
                // may be a gameplay draw (decide_switch), which a cosmetic thread must not make
                if (target != BRAWL_NO_TARGET) next = target;
                break;
            case BRAWL_SOP_LOOP_REST:
                if ((ev >> 16) == 0x0100) {
                    t->wait_loop = 1;
                    t->pc = (u16)next;
                    return;
                }
                break;
            case BRAWL_SOP_COSMETIC:
            case BRAWL_SOP_FIGHTER:   // 0C 1E (a voice) is classed with the fighter's events
                if (!t->skip) {
                    if (fxthread) brawl_gfx_op(w, e, ev, pr, np);
                    else brawl_sound_op(w, e, ev, pr, np);
                }
                break;
            case BRAWL_SOP_VARIABLE:
                if (fxthread && !t->skip && (ev >> 24) == 0x12) brawl_gfx_bit_op(w, e, ev, pr, np);   // (bit set / clear only: brawl_psa.c)
                break;
            default:
                break;   // no gameplay op runs here
            }
            break;
        }
        default:
            break;
        }
        t->pc = (u16)next;
    }
}

// --- the articles' sfx threads -------------------------------------------------------------------------

static const Script *art_script(const World *w, const Entity *e, u32 k)
{
    const BrawlExt *x = brawl_cext(e);
    const BrawlChar *c = brawl_char(w, e);
    u32 i = x->art_index[k], s = x->art_sub[k];
    if (i >= c->narticles || s >= BRAWL_ART_SUBS || !c->art[i].sub_sfx[s]) return NULL;
    return world_script(w, c->art[i].sub_sfx[s]);
}

static void art_steps(World *w, Entity *e, bool fresh)
{
    BrawlExt *x = brawl_ext(e);
    for (u32 k = 0; k < BRAWL_ART_SFX; k++) {
        BrawlSfxThread *t = &x->art_sfx[k];
        if (!t->on || fresh != (t->fresh != 0)) continue;
        if (x->status != x->art_status[k]) {   // the status that held the article is over
            t->on = 0;
            continue;
        }
        if (fresh) t->fresh = 0;
        else x->art_frame[k] += 1.0F;
        run(w, e, t, art_script(w, e, k), 1.0F, x->art_frame[k], false, false);
    }
}

// ref: the article's subaction sfx thread (ArticleNode +0x20, the subactions' sfx scripts, as the
// fighter's; claim brawl.sound.article-sfx), which the gameplay runtime doesn't run: started here from
// the owner's article events, on the owner (the sounds sit where the fighter is).
static void art_start(World *w, Entity *e, u32 index, u32 sub)
{
    BrawlExt *x = brawl_ext(e);
    const BrawlChar *c = brawl_char(w, e);
    if (c->base.kind == 0x05 && (index == 11 || index == 13 || index == 14)) index = brawl_kirby_copy_art_index(w, e, index);   // (Kirby's copy article)
    if (index >= c->narticles) return;
    u32 k = BRAWL_ART_SFX;
    for (u32 i = 0; i < BRAWL_ART_SFX; i++)
        if (x->art_sfx[i].on && x->art_index[i] == index) k = i;   // the same article: its new subaction
    for (u32 i = 0; i < BRAWL_ART_SFX && k == BRAWL_ART_SFX; i++)
        if (!x->art_sfx[i].on) k = i;
    if (k == BRAWL_ART_SFX) k = 0;
    BrawlSfxThread *t = &x->art_sfx[k];
    memset(t, 0, sizeof *t);
    if (sub >= BRAWL_ART_SUBS || !c->art[index].sub_sfx[sub]) return;
    x->art_index[k] = (u8)index;
    x->art_sub[k] = (u8)sub;
    x->art_status[k] = (s16)x->status;
    x->art_frame[k] = 0.0F;
    t->on = 1;
    t->fresh = 1;
    t->timer = 1.0F;
}

void brawl_sound_article(World *w, Entity *e, u32 ev, const u32 *pr, u32 np)
{
    if (e->kind != SM_KIND_FIGHTER || np < 1) return;
    BrawlExt *x = brawl_ext(e);
    if (brawl_char(w, e)->base.kind == 0x23 && pr[1] == 1) return;   // (R.O.B.'s Robo Beam runs its own sfx thread: the subaction it picks by LA-Bit 3 says which sound)
    switch ((ev >> 16) & 0xFF) {
    case 0x00: art_start(w, e, pr[1], 0); break;                    // 10 00 Generate Article (index)
    case 0x04:                                                      // 10 04 Set Anchored Article SubAction
    case 0x07:                                                      // 10 07 Set Remote Article SubAction
        if (np >= 2) art_start(w, e, pr[1], pr[3]);
        break;
    case 0x03:                                                      // 10 03 Remove Article (index)
        for (u32 k = 0; k < BRAWL_ART_SFX; k++)
            if (x->art_sfx[k].on && x->art_index[k] == pr[1]) x->art_sfx[k].on = 0;
        break;
    default: break;
    }
}

// The effect thread's step of a running status, after the frame's transition check: a status change ends the old status's script before
// its event of that tick (the probe: Ike's Quick Draw hold flashes at 347 and not at 350, the tick of the change to the dash).
void brawl_gfx_step(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER) return;
    BrawlExt *x = brawl_ext(e);
    if (mod_full_threads(w, e)) {
        if (!x->mod_gfx_fresh && e->scripts[BRAWL_THREAD_GFX].script)
            script_step(w, e, &e->scripts[BRAWL_THREAD_GFX], brawl_motion_step(w, e, x->frame_prev), x->frame);
        return;
    }
    BrawlSfxThread *g = &x->gfx;
    if (g->on && g->fresh == 0) run(w, e, g, gfx_script(w, e), brawl_motion_step(w, e, x->frame_prev), x->frame, x->motion_looped, true);
}

void brawl_sound_step(World *w, Entity *e, bool fresh)
{
    if (e->kind != SM_KIND_FIGHTER) return;
    BrawlExt *x = brawl_ext(e);
    art_steps(w, e, fresh);
    if (mod_full_threads(w, e)) {
        if (fresh) {
            if (x->mod_gfx_fresh) {
                x->mod_gfx_fresh = 0;
                if (e->scripts[BRAWL_THREAD_GFX].script) script_step(w, e, &e->scripts[BRAWL_THREAD_GFX], 1.0F, x->frame);
            }
            if (x->mod_sfx_fresh) {
                x->mod_sfx_fresh = 0;
                if (e->scripts[BRAWL_THREAD_SFX].script) script_step(w, e, &e->scripts[BRAWL_THREAD_SFX], 1.0F, x->frame);
            }
        } else if (!x->mod_sfx_fresh && e->scripts[BRAWL_THREAD_SFX].script) {
            script_step(w, e, &e->scripts[BRAWL_THREAD_SFX], brawl_motion_step(w, e, x->frame_prev), x->frame);
        }
        return;
    }
    BrawlSfxThread *g = &x->gfx;
    if (g->on && fresh && g->fresh != 0) {   // (a running effect thread steps in brawl_gfx_step, after the transition check)
        g->fresh = 0;
        run(w, e, g, gfx_script(w, e), 1.0F, x->frame, x->motion_looped, true);
        g->skip = 0;
    }
    BrawlSfxThread *t = &x->sfx;
    if (!t->on) return;
    if (fresh != (t->fresh != 0)) return;
    x->sfx_tick = (u16)(w->tick + 1);
    if (fresh) {
        t->fresh = 0;
        run(w, e, t, sfx_script(w, e), 1.0F, x->frame, x->motion_looped, false);
        t->skip = 0;
    } else {
        run(w, e, t, sfx_script(w, e), brawl_motion_step(w, e, x->frame_prev), x->frame, x->motion_looped, false);
    }
}
