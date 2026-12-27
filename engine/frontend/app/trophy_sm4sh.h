// trophy_sm4sh.h — Smash 4's trophy provider (trophy.h), registered at start-up. Needs the GL context for load / draw.
#pragma once

void trophy_sm4sh_register(void);
// Frees the provider's list and loaded trophies (the GL context still current).
void trophy_sm4sh_shutdown(void);
