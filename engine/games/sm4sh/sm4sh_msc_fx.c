// sm4sh_msc_fx.c — the status code's effect requests (the MSC's sys 0x1C, EffectModule) as presentation events.
//
// Emit only (sim_emit): nothing here reads the World back or keeps state. The one thing the sim sees is the handle a request
// answers (the game answers its slot's handle; the scripts keep it in a work int and test it for 0 before asking again: Sheik's
// Burst Grenade, sheik.mscsb at 0x57826, `if work_int(0x11000006) == 0: work_int = sys1c(3, 0x311000b, ...)`). Ours answers a
// handle made from the tick and the entity (sm4sh_code_fx_handle), so the answer does not depend on whether anything listens.
//
// The selectors (Tier 3: the stored systraces' calls against the FX sweep's effect-module log of the same requests, claim
// sm4sh.fx.msc-requests; the decoded call sites, tools/sm4sh_msc_dec.py):
//   3      a world point: (id, x, y, z, rx, ry, rz in radians, size, ?, flag) -> handle  (the module's "global" entry)
//   4      on a joint: (id, joint) -> handle                                             (its "req" entry, no offset)
//   0xB    follow a joint: (id, joint, x, y, z, rx, ry, rz in degrees, size, ?, flag, ?, ?) -> handle
//   0x31   the same shape as 0xB (Cloud's Limit gauge) -> handle
//   0x30   the handle of the last request (the handle setters' argument: Samus's charge shot)
//   0x2710 on a joint: (id, joint, x, y, z, rx, ry, rz, size, 6 random terms, flag) -> 1   (EFFECT-like: the flag takes the joint's axes)
//   0x2712 follow a joint: (id, joint, x, y, z, rx, ry, rz, size, flag) -> 1               (the flag: Terminate)
//   6      off by handle: (handle)
//   8      off by handle: (handle, kill, ?)
//   9, 0x2723  off by kind: (id, kill, ?)                                                  (EFFECT_OFF_KIND's terms)
//   0x17 / 0x18 / 0x19   a handle's offset (x, y, z), rotation (degrees), scale (x, y, z)
// The rest (0x1E, 0x1F, 0x20, 0x26, 0x271D, 0x2726, 0x2732 .. 0x2735: the screen, the colour and the camera's) ask no effect.
#include "sm4sh_msc_fx.h"
#include "sm_sim.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static f32 asf(u32 u)
{
    f32 f;
    memcpy(&f, &u, 4);
    return f;
}

static u32 asu(f32 f)
{
    u32 u;
    memcpy(&u, &f, 4);
    return u;
}

static void emit(Sm4shMscCtx *c, u32 *ev)
{
    sim_emit(c->w, c->e, S4_EV_CODE_FX, ev, 12);
}

// A request: verb, id, joint, offset, rotation (degrees), size, flags.
static void request(Sm4shMscCtx *c, u32 verb, u32 id, s32 joint, const u32 *pos, const u32 *rot, bool rad, u32 size, u32 flags, u32 h)
{
    u32 ev[12];
    memset(ev, 0, sizeof ev);
    ev[0] = verb, ev[1] = id, ev[2] = (u32)joint;
    for (u32 i = 0; i < 3; i++) {
        ev[3 + i] = pos ? pos[i] : 0;
        ev[6 + i] = rot ? (rad ? asu(asf(rot[i]) * (180.0F / 3.14159265F)) : rot[i]) : 0;
    }
    ev[9] = size, ev[10] = flags, ev[11] = h;
    emit(c, ev);
}

void sm4sh_msc_fx(Sm4shMscCtx *c, const u32 *a, u32 n, u32 *answer)
{
    *answer = 0;
    if (!c->w || !c->e || !n) return;
    const s32 ent = (s32)(c->e - c->w->entities);
    // (each request of one run answers its own handle, as the game's slots do: Wii Fit Trainer's Deep Breathing asks three effects in one
    // run, keeps the first's handle and scales that one alone each tick (wiifit.mscsb 0x57533 .. 0x5756F, script_2319 0x57AE9). With one
    // handle a tick, the scale took all three: the red disc grew to the ring's size, the 2026-12-28 evening playtest's "Deep Breathing's
    // rings misplaced"; claim sm4sh.fx.msc-handle-per-request. The bits over the tick's and the entity's: the request's count in the run, above S4CODE_H_OTHER and under the sign bit)
    const bool asks = a[0] == 3 || a[0] == 4 || a[0] == 0xB || a[0] == 0x31;
    const u32 h = sm4sh_code_fx_handle(c->w->tick, ent) | (asks ? (u32)(c->fx_n & 0xF) << 27 : 0u);
    if (asks && c->fx_n < 0xF) c->fx_n++;
    u32 ev[12];
    memset(ev, 0, sizeof ev);
    switch (a[0]) {
    case 3:
        if (n < 9) return;
        *answer = h;
        // (Sheik's Burst Grenade line, PtcSheikSakuretuLineT: asked at the world's origin, then placed by her own code (sys 0x21 0x3E8
        // 0x18 every tick): the effects layer places it from her hand to the grenade, sm4sh_vfx.c wire_place)
        request(c, S4CODE_PLACE, a[1], S4CODE_JOINT_WORLD, a + 2, a + 5, true, a[8], S4CODE_FL_JOINT_FRAME, h);
        *answer = h;
        return;
    case 4:
        if (n < 3) return;
        request(c, S4CODE_PLACE, a[1], (s32)a[2], NULL, NULL, false, asu(1.0F), S4CODE_FL_JOINT_FRAME, h);
        *answer = h;
        return;
    case 0xB: case 0x31:
        if (n < 10) return;
        request(c, S4CODE_FOLLOW, a[1], (s32)a[2], a + 3, a + 6, false, a[9],
                S4CODE_FL_JOINT_FRAME | (n > 11 && (a[11] & 0x4000) ? S4CODE_FL_TERMINATE : 0), h);
        *answer = h;
        return;
    case 0x30:   // (the last request's own handle)
        *answer = sm4sh_code_fx_handle(c->w->tick, ent) | (c->fx_n ? (u32)((c->fx_n - 1) & 0xF) << 27 : 0u);
        return;
    case 0x2710:
        if (n < 10) return;
        request(c, S4CODE_PLACE, a[1], (s32)a[2], a + 3, a + 6, false, a[9], n > 16 && a[16] ? S4CODE_FL_JOINT_FRAME : 0, h);
        return;
    case 0x2712:
        if (n < 10) return;
        request(c, S4CODE_FOLLOW, a[1], (s32)a[2], a + 3, a + 6, false, a[9], S4CODE_FL_JOINT_FRAME | (n > 10 && a[10] ? S4CODE_FL_TERMINATE : 0), h);
        return;
    case 6:
        if (n < 2 || !a[1]) return;
        ev[0] = S4CODE_HANDLE_OFF, ev[1] = a[1];
        emit(c, ev);
        return;
    case 8:   // (off by handle with a kill flag, 9's terms by handle: Ryu's Tatsumaki wind, PtcRyuTatsumakiWindR, asked by 0xB at his
              // side special's spin and ended by (handle, 0, 0) as the end status starts, the game's slot 15 ticks on: a fade; claim sm4sh.fx.msc-off-kill)
        if (n < 3 || !a[1]) return;
        ev[0] = S4CODE_HANDLE_OFF, ev[1] = a[1], ev[10] = a[2] ? S4CODE_FL_KILL : 0;
        emit(c, ev);
        return;
    case 9: case 0x2723:
        if (n < 3) return;
        ev[0] = S4CODE_OFF_KIND, ev[1] = a[1], ev[10] = a[2] ? S4CODE_FL_KILL : 0;
        emit(c, ev);
        return;
    case 0x17: case 0x18: case 0x19:
        if (n < 5 || !a[1]) return;
        ev[0] = S4CODE_HANDLE_SET, ev[1] = a[1];
        if (a[0] == 0x17) memcpy(&ev[3], &a[2], 12), ev[10] = S4CODE_SET_POS;
        else if (a[0] == 0x18) memcpy(&ev[6], &a[2], 12), ev[10] = S4CODE_SET_ROT;
        else ev[9] = a[2], ev[10] = S4CODE_SET_SIZE;   // (the x scale: every call in the systraces scales the three alike)
        emit(c, ev);
        return;
    default: return;
    }
}
