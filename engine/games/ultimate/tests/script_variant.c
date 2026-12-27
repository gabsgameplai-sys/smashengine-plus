// script_variant.c — a format-level rule of PB-E-IC (the Ice Climbers' deep dive), checked without game data:
//   a sub fighter's "<script>_nana" names are found from the motion list's plain hash40 alone (ult_hash40_append: CRC-32 continued over the suffix), so the
//   variant binds though its name was never labelled (claim ult.nana.script-variant).
#include "ult_hash.h"

#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void)
{
    static const char *const kNames[] = { "game_attack11", "effect_attacklw4", "sound_throwf", "expression_appealhil", "game_specialairn" };
    for (unsigned i = 0; i < sizeof kNames / sizeof kNames[0]; i++) {
        char v[64];
        snprintf(v, sizeof v, "%s_nana", kNames[i]);
        CHECK(ult_hash40_append(ult_hash40(kNames[i]), "_nana") == ult_hash40(v));
    }
    CHECK(ult_hash40_append(ult_hash40("game_attacklw4"), "_nana") == 0x13ea1a7e8full);   // (the script the Switch ran for Nana's down smash)
    CHECK(ult_hash40_append(ult_hash40(""), "") == ult_hash40(""));

    if (fails) return 1;
    printf("script_variant: ok\n");
    return 0;
}
