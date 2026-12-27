// nightrewind.h — the night victory screen's REWIND variation's settings (nightrewind.c; FRONTEND §3.10 "The night victory screen: rewind").
// The studio edits them (bumperstudio.cpp saves them as rw_* keys). Presentation only.
#pragma once
#include "sm_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NrConfig {
    f32 speed;   // World ticks shown per results tick; 0: automatic (the match's length over ~25 s, held to 2..4)
    f32 zoom;    // the camera's distance as a share of the one that frames the stage's camera box (1: framed; <1 closer)
    bool look;   // the tape look: light scanlines, a little desaturation and a cool tint, a vignette
} NrConfig;

NrConfig *nightrewind_config(void);
// For the studio's panel: the speed in force and the match's length in World ticks (0: no replay yet).
f32 nightrewind_speed_now(u32 *len_out);

#ifdef __cplusplus
}
#endif
