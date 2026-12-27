// au_aux.h — the effects of the mixer's aux buses (au_mix.h "Effects"): a reverb or a delay that a game runs live
// on a bus its sounds send to, not baked into their samples. Presentation only (libm is fine; nothing synced reads it).
//
// A chain is up to AU_AUX_STAGES stages run in order over a stereo signal, each a structure one of the games uses:
//   AU_AUX_AX_REVERB   the Wii SDK's AXFXReverbHi (NW4R FxReverbHi; Brawl's aux buses). Per channel: a pre-delay,
//                      3 parallel feedback combs (summed), 2 series allpasses, a one-pole lowpass, a last allpass;
//                      then x 0.6, the channels' crosstalk, x the output gain. Delay lengths are the SDK's at 32 kHz
//                      (read from Brawl's live AXFX_REVERBHI_EXP: combs 1789/1999/2333, allpasses 433/149, last
//                      47 L / 73 R), scaled to AU_RATE; each comb's feedback 10^(-3 len / (time rate)), the allpass
//                      coefficient the coloration, the lowpass 1 - damping (per 32 kHz sample, rescaled). Wet only.
//                      p = { pre-delay s (0..0.1), time s (RT60 of the combs), coloration, damping, crosstalk, out }.
//                      ref: Brawl RSBE01 rev 2 AXFXReverbHiExpCallback 0x80202a58 (claim brawl.audio.aux-reverb)
//   AU_AUX_AX_DELAY    the SDK's AXFXDelay (FxDelay): per channel y = out x line[n - D], line = x + fb x line[n - D]
//                      (the gains in 1/128 steps). Wet only. p = { delay ms, feedback 0..0.99, out 0..1 }.
//                      ref: ogws src/revolution/AXFX/AXFXDelay.c AXFXDelayCallback
// Both stages are aux returns (wet only). A chain's output is x `gain`.
#pragma once
#include "sm_types.h"

#define AU_AUX_STAGES 2
#define AU_AUX_PARAMS 6

typedef enum AuAuxKind { AU_AUX_NONE, AU_AUX_AX_REVERB, AU_AUX_AX_DELAY } AuAuxKind;

typedef struct AuAuxStage {
    u8 kind;               // AuAuxKind
    f32 p[AU_AUX_PARAMS];
} AuAuxStage;

typedef struct AuAuxDesc {
    AuAuxStage stage[AU_AUX_STAGES];
    f32 gain;              // the chain's output level (the bus's return)
} AuAuxDesc;

typedef struct AuAux AuAux;

// A chain for `d` at AU_RATE, its delay lines zeroed (heap); NULL if `d` has no stage or a bad parameter.
AuAux *au_aux_create(const AuAuxDesc *d);
void au_aux_destroy(AuAux *a);
void au_aux_clear(AuAux *a);   // every delay line silent (a reset; the parameters kept)
// Run `frames` interleaved stereo frames of `io` through the chain in place.
void au_aux_process(AuAux *a, f32 *io, u32 frames);
// Frames after its input stops until the chain's output is below -100 dB of its peak (an upper bound: the mixer
// stops running a silent bus after it).
u32 au_aux_tail(const AuAux *a);
