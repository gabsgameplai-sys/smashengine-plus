// m64offscreen.h: m64probe --offscreen, the video plugin's GL context without a window (m64offscreen.c).
#pragma once
#include "m64p_frontend.h"
#include "m64p_types.h"

// Installs the windowless video extension through the core's CoreOverrideVidExt; 0 where there is none (not macOS).
int m64_offscreen_install(ptr_CoreOverrideVidExt override);
