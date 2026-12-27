// sm4sh_layout.c: the per-build layout tables (sm4sh_layout.h) and their selection.
#include <stddef.h>

#include "sm4sh_layout.h"

#define SM4SH_V16(name, v16, v304) .L_##name = v16,
#define SM4SH_V304(name, v16, v304) .L_##name = v304,

static const sm4sh_layout k_layouts[] = {
    { .build = "v16", .rpx_crc = 0x776ABB2Bu, .nkinds = 58, SM4SH_LAYOUT(SM4SH_V16) },
    { .build = "v304 (1.1.7)", .rpx_crc = SM4SH_V304_CRC, .nkinds = 65, SM4SH_LAYOUT(SM4SH_V304) },
};

const sm4sh_layout *g_layout = &k_layouts[0];

const sm4sh_layout *sm4sh_layout_select(uint32_t crc)
{
    for (size_t i = 0; i < sizeof k_layouts / sizeof *k_layouts; i++)
        if (k_layouts[i].rpx_crc == crc) return g_layout = &k_layouts[i];
    return NULL;
}
