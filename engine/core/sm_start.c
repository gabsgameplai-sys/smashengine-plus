// sm_start.c — see sm_start.h. The per-game countdowns; where each timing comes from is cited per row.
#include "sm_start.h"

#include "sm_assets.h"
#include "sm_sim.h"

const char *const kSmCallNames[SM_CALL_COUNT] = {
    "ready", "3", "2", "1", "go", "game", "time", "sudden_death", "winner_is", "no_contest", "name", "wins",
};

#define NONE SM_CALL_COUNT

static const SmCountdown kCountdown[SM_GAME_COUNT] = {
    // no stage's game: a second between calls
    [SM_GAME_NONE] = { { 0, 60, 120, 180, 0 }, { SM_CALL_3, SM_CALL_2, SM_CALL_1, SM_CALL_GO, NONE }, 4, 180, 40,
                       "generic: a second between calls" },
    // SSB64, shortened (divergence ssb64.start.short-countdown, the player's call of 2026-12-29). The game's own: the fighters are
    // made at frame 0 (game_status Wait); ifCommonEntryAllThread sleeps 90, then ifCommonCountdownThread slides the traffic light
    // in for 60 frames, waits 60 and counts down: "Three" (470) at 210, "Two" (469) 270, "One" (467) 330, and at 390
    // ifCommonAnnounceGoSetStatus (ftParamUnlockPlayerControl on every fighter, game_status Go) and "Go" (490); the GO sprite
    // stays 60 frames. That is 6.5 s to GO where the other games take 1.4-3.8 s. Here the 90-frame sleep and the 60-frame wait
    // are left out: the light slides in from tick 0, "Three" at 60 and GO at 240 (the entrances' own idle sleeps are trimmed
    // to fit: ssb64_entry.c).
    // ref: ssb64 src/if/ifcommon.c:ifCommonEntryAllThread, ifCommonCountdownThread, ifCommonAnnounceGoSetStatus
    [SM_GAME_SSB64] = { { 60, 120, 180, 240, 0 }, { SM_CALL_3, SM_CALL_2, SM_CALL_1, SM_CALL_GO, NONE }, 4, 240, 60,
                        "ssb64 src/if/ifcommon.c:ifCommonCountdownThread, shortened (divergence ssb64.start.short-countdown)" },
    // Melee: no 3-2-1 in VS. ifStatus element 3 ("Ready", 0x7C85D at its anim frame 0, 85 frames) from the
    // fighters' spawn; its end callback fn_8016B7F8 runs ftLib_EnableAllInput (control at ~85) and the stage's GO
    // callbacks, and spawns element 4 ("GO!", 40 frames) whose voice 0x7C857 plays at its frame 10.
    // ref: melee src/melee/gm/gmvs.c:gm_Scene_Vs_OnEnter, fn_8016B7F8; if/if_2F6E.c:ifStatus_803F9628
    [SM_GAME_MELEE] = { { 0, 95, 0, 0, 0 }, { SM_CALL_READY, SM_CALL_GO, NONE, NONE, NONE }, 2, 85, 40,
                        "melee gm/gmvs.c:fn_8016B7F8, if/if_2F6E.c:ifStatus_803F9628" },
    // Brawl: GO (control) at 211 from the first fighter's appearance (the probe traces, claim brawl.start.go); the
    // calls a second apart before it (claim brawl.start.calls, unverified)
    [SM_GAME_BRAWL] = { { 31, 91, 151, 211, 0 }, { SM_CALL_3, SM_CALL_2, SM_CALL_1, SM_CALL_GO, NONE }, 4, 211, 40,
                        "claims brawl.start.go, brawl.start.calls" },
    // Smash 4: the match clock starts at 228 (probes/cemu/ADDRESSES.md; claim sm4sh.start.go); calls a second apart
    // (claim sm4sh.start.calls, unverified)
    [SM_GAME_SM4SH] = { { 48, 108, 168, 228, 0 }, { SM_CALL_3, SM_CALL_2, SM_CALL_1, SM_CALL_GO, NONE }, 4, 228, 40,
                        "claims sm4sh.start.go, sm4sh.start.calls" },
    // Ultimate: control at ~217 (the probe traces' first input; claim ult.start.go); calls a second apart (claim
    // ult.start.calls, unverified)
    [SM_GAME_ULTIMATE] = { { 37, 97, 157, 217, 0 }, { SM_CALL_3, SM_CALL_2, SM_CALL_1, SM_CALL_GO, NONE }, 4, 217, 40,
                           "claims ult.start.go, ult.start.calls" },
};

// SSB64's own countdown (see the table's row above): for the trace harnesses' recorded match starts (World.countdown_own).
static const SmCountdown kSsb64Own = { { 210, 270, 330, 390, 0 }, { SM_CALL_3, SM_CALL_2, SM_CALL_1, SM_CALL_GO, NONE }, 4, 390, 60,
                                       "ssb64 src/if/ifcommon.c:ifCommonCountdownThread" };

const SmCountdown *sm_match_countdown(const World *w)
{
    const GameId g = world_assets(w)->stage_game;
    if (g == SM_GAME_SSB64 && w->countdown_own) return &kSsb64Own;
    return sm_countdown(g);
}

const SmCountdown *sm_countdown(GameId g)
{
    if ((u32)g >= SM_GAME_COUNT || !kCountdown[g].ncalls) g = SM_GAME_NONE;
    return &kCountdown[g];
}

SmCall sm_countdown_call_at(const SmCountdown *cd, u32 t, u32 *age)
{
    SmCall c = SM_CALL_COUNT;
    u32 at = 0;
    // the numbers (and Melee's "Ready") from their calls; "GO!" from the GO itself (its voice may come later)
    for (u32 i = 0; i < cd->ncalls; i++)
        if (cd->call[i] != SM_CALL_GO && t >= cd->call_tick[i] && t < cd->go) c = (SmCall)cd->call[i], at = cd->call_tick[i];
    if (t >= cd->go) {
        c = t < (u32)cd->go + cd->go_show ? SM_CALL_GO : SM_CALL_COUNT;
        at = cd->go;
    }
    if (age) *age = t - at;
    return c;
}
