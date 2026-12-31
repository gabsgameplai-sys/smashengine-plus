// sm_script.c — the move-script VM (ARCHITECTURE §2.5).
#include "sm_script.h"

#include <string.h>

#include "sm_sim.h"

#define PAUSED 3.40282346639e+38F   // "wait until the animation loops" (SSB64 F32_MAX)

void script_start(ScriptThread *th, ScriptId s, f32 anim_rate, f32 frame_begin, bool fast_forward)
{
    memset(th, 0, sizeof *th);
    th->script = s;
    // ref: ssb64 ftMainSetStatus: script_wait = anim_speed - frame_begin, so the first step
    // (which subtracts anim_speed) runs frame-0 events on the entry tick.
    th->timer = anim_rate - frame_begin;
    th->fast_forward = fast_forward;
}

void script_start_at(ScriptThread *th, ScriptId s, u32 pc, f32 anim_rate, f32 frame_begin, bool fast_forward)
{
    script_start(th, s, anim_rate, frame_begin, fast_forward);
    th->pc = pc;
}

static u32 arg(const Script *s, const ScriptThread *th, u32 i) { return s->words[th->pc + 1 + i]; }
static f32 argf(const Script *s, const ScriptThread *th, u32 i) { u32 u = arg(s, th, i); f32 f; memcpy(&f, &u, 4); return f; }

// SOP_IF_LOCAL's test of local `slot` against the constant bits k.
static bool local_test(const ScriptThread *th, u32 slot, u32 test, u32 k)
{
    u32 v = slot < SM_SCRIPT_LOCALS ? th->local[slot] : 0;
    int c = 0;   // sign of v - k
    if (test & SM_LTEST_F32) {
        f32 a, b;
        memcpy(&a, &v, 4), memcpy(&b, &k, 4);
        c = a < b ? -1 : a > b ? 1 : 0;   // NaN compares equal to nothing
        if (a != a || b != b) c = 2;
    } else {
        c = (s32)v < (s32)k ? -1 : (s32)v > (s32)k ? 1 : 0;
    }
    bool r;
    switch (test & 0xFF) {
    case SM_LTEST_EQ: r = c == 0; break;
    case SM_LTEST_NE: r = c != 0; break;
    case SM_LTEST_LT: r = c == -1; break;
    case SM_LTEST_LE: r = c == -1 || c == 0; break;
    case SM_LTEST_GT: r = c == 1; break;
    case SM_LTEST_GE: r = c == 1 || c == 0; break;
    default: r = (test & SM_LTEST_F32) ? (v & 0x7FFFFFFFu) != 0 : v != 0; break;
    }
    return (test & SM_LTEST_NOT) ? !r : r;
}

// ref: ssb64 ftmain.c:ftMainUpdateMotionEventsAll (timing) and ftMainParseMotionEvent (flow ops)
void script_step(World *w, Entity *e, ScriptThread *th, f32 anim_rate, f32 anim_frame)
{
    if (!th->script) return;
    const GameModule *game = entity_game(w, e);
    if (th->timer != PAUSED) th->timer -= anim_rate;
    bool wrapped = th->wrapped;
    th->wrapped = 0;
    bool wrap_used = false;   // a WAIT_LOOP of this update has taken the update's wrap (Smash 4)

    for (int guard = 0; guard < 4096 && th->script; guard++) {
        if (th->timer == PAUSED) {
            if (th->wait_reported ? !wrapped : anim_rate <= anim_frame) break;   // not wrapped yet
            // (Smash 4: one wrap releases one wait. A body of no time between two waits for the wrap (Toon Link's bow loop sound: frame(0) SE wait(1) wait_loop goto
            // start, on a pass whose wrap lands on motion frame 0) took the same wrap again and again to the iteration guard: 256 plays a pass, the "spamming" of
            // the player's 2026-12-28 note; claims sm4sh.acmd.wait-loop-once, sm4sh.acmd.loop-rest-once: the game's audio log plays Special_N02 once a pass,
            // snd_toonlink_bow_hold 359, 379 .. 459)
            if (e->game == SM_GAME_SM4SH && wrap_used) break;
            wrap_used = true;
            th->timer = -anim_frame;
            // (Smash 4: a script a frame behind its motion (anim_frame -1 on the wrap) goes on at the reported wrap at once, not a frame later:
            // Fox's rapid jab raises its point before the status's main reads it, jab_fox_rapid's systrace 428; claim sm4sh.acmd.wait-loop-clr)
            if (e->game == SM_GAME_SM4SH && th->wait_reported && th->timer > 0.0F) th->timer = 0.0F;
            th->wait_reported = 0;
        } else if (th->timer > ((e->game == SM_GAME_ULTIMATE || e->game == SM_GAME_SM4SH) && !th->rel_wait ? 2.0e-5F : 0.0F) ||
                   (th->residue_late && th->timer < 0.0F && th->timer > -1.0e-5F)) {
            // (Ultimate: a frame(N) wait the float sum leaves 2e-6 short runs in this update, sp_ness_pkfire_hit 344: frame(21) at 19.999998; not the relative
            // waits, which sit on knife edges of their own. Smash 4 the same, for every script: Samus's side special's frame 22 after 18 steps of 1 / 0.9 at
            // 21.9999962, its ON_FLAG on that tick, sp_samus_s_ground 400; claim sm4sh.acmd.frame-drift)
            // (the other side, Smash 4, Mega Man's scripts (residue_late) only: a wait the float sum overshoots by less than 1e-5 runs on the next update: his
            // SpecialLw slowed to 0.4 a frame makes the Leaf Shield at FRAME 4 on the update after the sum reads 4.0000005 (-3e-7 left) and its FRAME 12
            // speed change one update after -1.7e-6 was left, sp_rockman_lw_throw 391 / 411; an exact sum (the step 1, 0.5, 0.625) runs on the
            // update it reaches 0; claim sm4sh.acmd.wait-residue)
            break;
        }
        // Resolved every instruction: a game op may restart the thread on another script.
        const Script *sc = world_script(w, th->script);
        if (th->pc >= sc->nwords) {   // ran off its script (malformed data: a mod's): the thread ends
            th->script = 0;
            return;
        }
        u32 hdr = sc->words[th->pc];
        u32 op = SM_SCRIPT_OP(hdr), nargs = SM_SCRIPT_NARGS(hdr);
        u32 next = th->pc + 1 + nargs;

        switch (op) {
        case SOP_END:
            th->script = 0;
            return;
        case SOP_WAIT_REL:
            // Ultimate: a relative wait takes at least one update: when the overshoot of the step that released the last wait already covers it, the wait still ends on the next update
            // (Donkey Kong's headbutt: frame(4) released at 5.0 by a 1.333 step, the clear after two wait(1) comes at 7.0, not 6.0; Bayonetta's Up B: a hitbox made at 7.14 by a 1.43 step lives to
            // 8.57; claim ult.acmd.wait-min-update)
            // (the leftover of a wait that rule held back is the whole step, not an overshoot: the next wait starts from nothing; DK's headbutt, the second wait(1) after a frame(5) released by a
            // 1.333 step: the boxes live two records)
            if (e->game == SM_GAME_ULTIMATE && th->timer < 0.0F && th->timer + anim_rate > -1e-3F * anim_rate && th->timer + anim_rate < 1e-3F * anim_rate) th->timer = 0.0F;
            // Smash 4: a relative wait right after an absolute one counts from the absolute wait's frame, not from the frame the step that released it
            // reached (its overshoot is dropped): Bayonetta's jab, frame(12) released at 13.33 by a 1.667 step, then wait(4): the boxes clear at 18.33,
            // four frames of the next speed after 12 rounded up to a step; her down tilt (frame 11 at 12, wait 3: 15.75) and dash attack (frame 17 at
            // 17.5, wait 4 wait 4: 26.07) the same (the FX sweep's recordings; claim sm4sh.acmd.abs-rel-overshoot)
            // (not while a thread catches up to an inherited frame: there the waits add up to the frame reached, the debt is the skip itself; Falcon Punch
            // landing at frame 30 of SpecialN, whose sound script is frame(1) wait(3) wait(12) wait(4) wait(17): its creak at 37, land_captain_n 429, where
            // the dropped debt put every later sound 29 frames late and played the frame 5 one again; claim sm4sh.acmd.inherit-waits)
            if (e->game == SM_GAME_SM4SH && th->abs_wait && th->timer < 0.0F && !th->fast_forward) th->timer = 0.0F;
            th->abs_wait = 0;
            th->timer += argf(sc, th, 0);
            if (e->game == SM_GAME_ULTIMATE && th->timer <= 0.0F && argf(sc, th, 0) > 0.0F && anim_rate > 1.0001F) th->timer = 1e-6F;   // (a faster-than-1 step: the overshoot can cover the wait)
            if (e->game == SM_GAME_ULTIMATE || e->game == SM_GAME_SM4SH) th->rel_wait = 1;
            break;
        case SOP_WAIT_ABS:
            th->timer = argf(sc, th, 0) - (anim_frame - th->clock_off);
            // a1 = 1 (Ultimate): one frame later on an endless loop's later passes (its count has gone below 0): Wario's bite, loop { frame(21) ATTACK; ..; wait_loop }, boxes the
            // motion's frame 20 on the first pass and 21 after each wrap (sp_wario_w55c_chomp_air 371 / 417 / 462; claim ult.wario.bite-rate)
            if (nargs > 1 && arg(sc, th, 1) == 1u && th->lsp > 0 && (s32)th->loop_count[th->lsp - 1] < 0) th->timer += 1.0F;
            // Ultimate: a frame(N) inside a loop, passed by more than a frame, waits for nothing and leaves no debt: the wait(n) after it counts from this update
            // (Link's charged-bow hold: loop { frame(1); PLAY_SE; wait(20) } plays every 20 ticks in the game, ours spun the loop to the iteration guard every tick;
            // the guard's 819 plays a tick; effects-lessons round 31a)
            if (e->game == SM_GAME_ULTIMATE && th->lsp > 0 && th->timer < -1.0F) th->timer = 0.0F;
            // Smash 4: the same with no loop block needed: a frame(N) the motion has passed by more than a frame (a goto back to the script's start) waits for nothing
            // (Greninja's rapid jab sounds, frame(0) SE wait(4) SE wait(3) goto: every 7 .. 8 ticks in the game; ours carried the debt and spun to the guard, 1365 sounds a tick)
            if (e->game == SM_GAME_SM4SH && th->timer < -1.0F && !th->fast_forward) th->timer = 0.0F;   // (a catch-up keeps it: claim sm4sh.acmd.inherit-waits)
            if (e->game == SM_GAME_ULTIMATE || e->game == SM_GAME_SM4SH) th->rel_wait = 0;
            th->abs_wait = e->game == SM_GAME_SM4SH;
            break;
        case SOP_WAIT_LOOP:
            th->timer = PAUSED;
            th->abs_wait = 0;
            th->wait_reported = nargs > 0 && (arg(sc, th, 0) & 2);
            // a wrap reported before the wait began doesn't release it; but Ultimate's reported wrap of this very update does, when the body's last wait ran past it (Captain Falcon's rapid
            // jab: loop { frame(2) sub .. frame(16) sub; wait_loop_clear } on a 16-frame loop, each sub { boxes; wait(1); clear; 100_CONTINUE_CHECK }: the last check falls in the update
            // the motion wraps, and the game starts the next pass at once, a check every 2 frames; ours sat out every other pass, jab_whiff_captain 333 .. 353; claim ult.acmd.wait-loop-same-update)
            // (only after a relative wait: a frame(N) body (Ivysaur's Bullet Seed, loop { frame(1) seed; wait_loop_clear }) still waits for the next wrap, sp_pfushigisou_art)
            if (!(e->game == SM_GAME_ULTIMATE && th->wait_reported && wrapped && th->rel_wait)) wrapped = false;
            // a0 = 1: the step ends here even if the animation has already wrapped (Melee's
            // interpreter leaves its loop on timer == F32_MAX, ref: melee ftaction.c:
            // ftAction_80073240); without it the wrap is re-checked at once (SSB64).
            if (nargs > 0 && (arg(sc, th, 0) & 1)) {
                th->pc = next;
                return;
            }
            break;
        case SOP_LOOP_BEGIN:
            if (th->lsp < SM_SCRIPT_STACK) {
                th->loop_pc[th->lsp] = next;
                th->loop_count[th->lsp] = (s32)arg(sc, th, 0);
                th->lsp++;
            }
            break;
        case SOP_LOOP_END:
            if (th->lsp && --th->loop_count[th->lsp - 1] != 0) next = th->loop_pc[th->lsp - 1];
            else if (th->lsp) th->lsp--;
            break;
        case SOP_CALL:
            if (th->sp < SM_SCRIPT_STACK) th->ret[th->sp++] = next;
            next = arg(sc, th, 0);
            break;
        case SOP_RETURN:
            if (th->sp) next = th->ret[--th->sp];
            else { th->script = 0; return; }
            break;
        case SOP_GOTO:
            next = arg(sc, th, 0);
            break;
        case SOP_SET_FLAG:
            // a2 = 1: the game skips this flag while fast-forwarding (SSB64 flags 0-2).
            if (!(th->fast_forward && nargs > 2 && arg(sc, th, 2)))
                if (arg(sc, th, 0) < 4) e->sm.script_flags[arg(sc, th, 0)] = arg(sc, th, 1);
            break;
        case SOP_GAME:
            if (game && game->script_flow) {
                u32 r = game->script_flow(w, e, th, arg(sc, th, 0), &sc->words[th->pc + 2], nargs ? nargs - 1 : 0);
                if (r == SM_SOP_STOP) return;          // the op replaced or stopped this thread
                if (r != SM_SOP_NEXT) next = r;        // the game took a branch
            } else if (game && game->script_op) {
                game->script_op(w, e, arg(sc, th, 0), &sc->words[th->pc + 2], nargs ? nargs - 1 : 0);
            }
            break;
        case SOP_YIELD:
            // Resume with the next instruction on the next step. The timer keeps its remainder, so
            // waits after the yield count from it as they would after any executed instruction.
            th->timer += anim_rate;
            th->pc = next;
            return;
        case SOP_LOOP_BREAK:
            if (th->lsp) th->lsp--;
            next = arg(sc, th, 0);
            break;
        case SOP_EXEC_AT:
            if (anim_frame >= argf(sc, th, 0)) th->exec_on = 1;
            break;
        case SOP_IF_EXEC:
            if (script_executes(th) == (nargs > 1 && (arg(sc, th, 1) & 1))) next = arg(sc, th, 0);
            break;
        case SOP_IF_LOCAL:
            if (!local_test(th, arg(sc, th, 0), arg(sc, th, 1), arg(sc, th, 3))) next = arg(sc, th, 2);
            break;
        case SOP_SET_LOCAL:
            script_set_local(th, arg(sc, th, 0), arg(sc, th, 1));
            break;
        case SOP_CLOCK_CLEAR:
            // the timer keeps its remainder (Brawl's acCmdInterpreter::systemCmdFuncFrameClr only zeroes the frame), so a relative
            // wait after the clear still counts from the overshoot
            th->clock_off = anim_frame;
            break;
        default:
            break;
        }
        th->pc = next;
    }
}
