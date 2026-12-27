// ssb64_script.h — SSB64 motion scripts as core scripts.
#pragma once
#include "sm_script.h"
#include "ssb64_common.h"

// SOP_GAME op ids for SSB64.
enum {
    SSB64_SOP_RAW = 1,       // args: the original motion-event words (opcode in the top 6 bits)
    SSB64_SOP_PARALLEL = 2,  // args: IR index where the parallel thread starts
    // SetDamageThrown: args: 24 IR indices, [script_id * 12 + thrower kind], of the subroutine the
    // thrown fighter's motion calls (SSB64_SCRIPT_NONE = none)
    SSB64_SOP_DAMAGE_THROWN = 3,
    SSB64_SOP_SOUND = 4,     // args: the sound op's word (ops 14-20, ssb64_sound.h): cosmetic, events only
    SSB64_SOP_EFFECT = 5,    // args: the effect op's four words (ops 38/39, ssb64_effect.h): cosmetic, events only
    SSB64_SOP_COLANIM = 6,   // args: the colour animation op's word (ops 44/45): cosmetic, events only
    // args: flag index, value, 1 if the game skips it while fast-forwarding: follows a SetFlag op and only emits
    // the flag's value for the fighters' effect code that reads it (ssb64_effect.h SSB64_EV_FLAG)
    SSB64_SOP_FLAG = 7,
    SSB64_SOP_AFTERIMAGE = 8, // args: the SetAfterImage op's word (op 51): cosmetic, events only (the sword trail)
    // args: the model / texture part op's word (ops 40-43): cosmetic; marks the status as having changed its parts, so a
    // status entered with SSB64_PRESERVE_MODELPART carries them (the renderer replays the part events, ssb64_model.h)
    SSB64_SOP_PARTS = 9,
};
#define SSB64_SCRIPT_NONE 0xFFFFFFFFu

// Translate the motion script starting at `entry` (and everything it reaches) into IR.
// file_base: the arena address of the file the script is in (its events' offsets, for lab mode); 0: none.
const Script *ssb64_script_translate(vaddr32 entry, const char *name, vaddr32 file_base);
