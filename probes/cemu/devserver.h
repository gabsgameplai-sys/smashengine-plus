// devserver.h: interactive research server (see devserver.c)
#pragma once
#include "cemu_probe.h"

extern int dev_enabled;
void dev_start(const cemu_probe_host *host, int port);
int  dev_hook_hit(uint32_t addr, cemu_probe_cpu *cpu); // 1 if addr was a dev hook
void dev_on_vpad(int channel, uint8_t *status);
