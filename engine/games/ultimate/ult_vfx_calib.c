// ult_vfx_calib.c — see ult_vfx_calib.h. Presentation only.
#include "ult_vfx_calib.h"

#include <stdio.h>
#include <stdlib.h>

#include <math.h>

#include "ult_article.h"

#define CALIB_MAX 512

// Per-kind yaw (degrees) of the model about its vertical axis, fitted against the game's frames (cache ult32d/game/<scenario>/shot_*.png).
static const struct { s32 kind; f32 deg; } kYaw[] = {
    { ULT_WK_DEDEDE_GORDO, -90.0F },   // (the ring of spikes faces the screen and the eyes face away, as in the game's frames 326-337 of sp_dedede_gordo; claim ult.vfx.w33b-gordo-yaw)
};

void ult_vfx_calib_turn(s32 kind, f32 root[3][4])
{
    f32 deg = 0.0F;
    for (u32 i = 0; i < sizeof kYaw / sizeof *kYaw; i++)
        if (kYaw[i].kind == kind) deg = kYaw[i].deg;
    if (getenv("SM_W33B_YAW")) deg = (f32)atof(getenv("SM_W33B_YAW"));
    if (deg == 0.0F) return;
    const f32 c = cosf(deg * 0.017453292F), s = sinf(deg * 0.017453292F);
    for (int r = 0; r < 3; r++) {
        const f32 x = root[r][0], z = root[r][2];
        root[r][0] = c * x - s * z;
        root[r][2] = s * x + c * z;
    }
}

static struct { s32 tick; f32 p[3]; } g_pin[CALIB_MAX];
static s32 g_npin = -1, g_toff;

bool ult_vfx_calib_pin(u32 tick, f32 root[3][4])
{
    if (g_npin < 0) {
        g_npin = 0;
        const char *fn = getenv("SM_W33B_PIN");
        FILE *f = fn ? fopen(fn, "r") : NULL;
        if (f) {
            while (g_npin < CALIB_MAX && fscanf(f, "%d %f %f %f", &g_pin[g_npin].tick, &g_pin[g_npin].p[0], &g_pin[g_npin].p[1], &g_pin[g_npin].p[2]) == 4) g_npin++;
            fclose(f);
        }
        g_toff = 0;
    }
    for (s32 i = 0; i < g_npin; i++)
        if (g_pin[i].tick - g_toff == (s32)tick) {
            for (int a = 0; a < 3; a++) root[a][3] = g_pin[i].p[a];
            return true;
        }
    return false;
}
