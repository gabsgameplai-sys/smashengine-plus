// probe.h — the interface between the generic mupen64plus frontend (m64probe.c) and a
// per-game probe module. The frontend owns the emulator; the module decides where to stop
// and what to read/write there.
#pragma once
#include <stdint.h>
#include <stdio.h>

// Memory access in N64 virtual addresses (0x80xxxxxx). Big-endian semantics, as the game sees it.
uint32_t mem_r32(uint32_t addr);
uint16_t mem_r16(uint32_t addr);
uint8_t  mem_r8(uint32_t addr);
float    mem_rf32(uint32_t addr);
void     mem_w32(uint32_t addr, uint32_t v);
void     mem_w16(uint32_t addr, uint16_t v);
void     mem_w8(uint32_t addr, uint8_t v);
// General-purpose register i (0..31) of the emulated CPU, low 32 bits. Valid inside on_break.
uint32_t cpu_gpr(int i);
// Sets general-purpose register i to v (sign-extended). Valid inside on_break, before the instruction at the breakpoint runs.
void     cpu_set_gpr(int i, uint32_t v);

typedef struct probe_ctx {
    FILE *out;          // JSONL trace output
    FILE *inputs;       // input script, or NULL
    long  max_ticks;    // stop after this many traced ticks (0 = unbounded)
    int   no_music;     // m64probe --no-music (play mode): the music (BGM) volume is forced to 0, effects and voices play
    int   bgm;          // m64probe --bgm N (--play): BGM id N is started (syAudioPlayBGM) ten seconds into the match, in place of the stage's;
                        // stored as N + 1 (0: not asked). SSB64's music renders are checked against this (tools/music/n64seq_cmp.py)
    int   play;         // play mode (m64probe --play): set the match up, then leave it to the controllers
    int   lock_port;    // m64probe --lock-router PORT (--play): each match tick's pads from tools/padrouter, written at the game's own
                        // pad hook (padlock.h, docs/PLAYTEST.md §10); 0: the controllers' own
    const char *lock_log;  // m64probe --locklog FILE: a line per tick
    int   router_port;  // m64probe --cpu-router PORT (--play): this probe is a client of tools/padrouter's client port (prcpu.h;
                        // m64probe_router()): the speed (below), and the place / CPU commands a later module may take. 0: none
    int   speedlog;     // m64probe --speedlog: every gated tick logged with its time (tests)
    // The traced tick running now (-1 before the first): the module keeps it, m64probe --frames reads it.
    long  tick;
} probe_ctx;

typedef struct probe_module {
    const char *name;
    // Execution breakpoints the module wants (virtual addresses), terminated by 0.
    const uint32_t *breakpoints;
    // The breakpoints play mode needs (the match setup only), terminated by 0.
    const uint32_t *play_breakpoints;
    // Called once before emulation starts.
    int  (*init)(probe_ctx *ctx);
    // Called on the emulation thread when a breakpoint hits. Return nonzero to stop emulation.
    int  (*on_break)(probe_ctx *ctx, uint32_t pc);
    // The frame buffer (an RDRAM address, any segment) the graphics task that just completed drew into,
    // 0 if unknown; called from the core's frame callback (m64probe --frames: which tick a presented frame
    // shows). Optional.
    uint32_t (*gfx_framebuffer)(void);
} probe_module;

extern const probe_module ssb64_probe;

// --- the router subscription (m64probe.c; play mode with --cpu-router) ---
// The frontend owns the subscription (a PL_ROLE_EMU_CPU client, prcpu.h) so every game module shares it: it keeps saying hello
// from every VI and applies the playtest's speed. A module that takes the router's other commands (the place command:
// prcpu_place_pending(m64probe_router()), the CPU commands) polls the same object; NULL when there is none.
struct PrCpu;
struct PrCpu *m64probe_router(void);
// The playtest's speed gate (docs/PLAYTEST.md "Speed, pause and step"): call at each match tick's start, with the tick's index,
// in play mode (a no-op without the subscription). Applies the router's speed to the core (M64CORE_SPEED_FACTOR in whole
// percent: 100, 50, 25, 12; the audio muted while it is not 100, restored after) and, while the router has the emulator paused,
// holds the tick here, on the emulation thread between two ticks (the debugger has the CPU stopped at the breakpoint, the
// window's events pumped), until a step is asked for: exactly one tick runs per step. Returns when the tick may run.
void m64probe_speed_gate(long tick);

