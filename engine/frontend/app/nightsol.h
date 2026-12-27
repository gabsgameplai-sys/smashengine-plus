// nightsol.h — the solitaire variation's settings (nightsol.c; the victory studio's "solitaire" panel edits them, bumperstudio.cpp saves them
// as sol_* keys of victory_studio.toml).
#pragma once
#include "sm_types.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { NSOL_BG_BLACK, NSOL_BG_FELT, NSOL_BGS };

typedef struct NsolConfig {
    s32 every;      // draw the fighters every Nth frame (1: every one, a solid smear; more: the stepped cascade)
    s32 bg;         // NSOL_BG_*
    f32 speed;      // match ticks stepped a frame
    s32 window;     // the replayed stretch's length (ticks); the busiest of the match
    bool stage;     // the frame holds the stage's extent too (else: just where the fighters go)
    f32 zoom;       // 1: the framed area just fits
} NsolConfig;

NsolConfig *nightsol_config(void);
// A studio file key (sol_*): true when it was one.
bool nightsol_key(const char *k, const char *v);

#ifdef __cplusplus
}
#endif
