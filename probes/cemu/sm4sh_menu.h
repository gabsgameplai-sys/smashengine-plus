// sm4sh_menu.h: getting from boot into the scripted match (sm4sh_menu.c)
#pragma once
#include <stdint.h>
#include "cemu_probe.h"

typedef struct {
    int kind[4];      // fighter kind per port, -1 = empty
    int stage;        // stage id, -1 = unset
    int items_off;
    int skip_entry;
} sm4sh_setup;

extern sm4sh_setup g_setup;

int  sm4sh_stage_by_name(const char *name);
int  sm4sh_stage_kind(int stage);   // stage kind for direct=1
void sm4sh_menu_enable(const cemu_probe_host *host);
// research: stay on the character select for `frames` updates (no input), creating `trigger` at update 30
void sm4sh_menu_css_stay(long frames, const char *trigger);
void sm4sh_menu_module_loaded(void);
int  sm4sh_menu_hook(uint32_t addr, cemu_probe_cpu *cpu);
void sm4sh_menu_vpad(int channel, uint8_t *status);
// Batch runs: leave the current match (pause, quit) and drive the menus into the next one with
// g_setup; the battle is live for the tracer only while in_battle (always without menu=1).
void sm4sh_menu_end_match(void);
int  sm4sh_menu_in_battle(void);

// guest memory helpers from sm4sh_probe.c
uint32_t sm4sh_r32(uint32_t a);
void sm4sh_w32(uint32_t a, uint32_t v);
uint8_t *sm4sh_ptr(uint32_t a);
