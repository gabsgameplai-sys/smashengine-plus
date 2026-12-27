// work_int64.c — WorkModule's int64 values (ult_work.c): each int id holds its own 64-bit value, so any number of int64 stores never
// change another id's int or int64 (claim ult.work.int64-bank; the engine used to share six high-word slots among all ids).
#include "ult_work.h"

#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static UltExt x;

int main(void)
{
    memset(&x, 0, sizeof x);
    ult_wk_defaults(&x);
    u64 v = 0;
    s32 i = 0;

    // the instance default: INT_FORCE_DAMAGE_MOTION_KIND is hash40("invalid")
    CHECK(ult_wk_get_int64(&x, 0x1000005Fu, &v) && v == 0x7fb997a80ull);

    // an int beside int64s: STATUS_SWALLOWED_WORK_INT_PARTNER_KIND (0x11000006) next to SWALLOWED_MOTION (0x11000008)
    CHECK(ult_wk_set_int(&x, 0x11000006u, 6));
    CHECK(ult_wk_set_int64(&x, 0x11000008u, 0x12345678abull));
    CHECK(ult_wk_get_int(&x, 0x11000006u, &i) && i == 6);
    CHECK(ult_wk_get_int64(&x, 0x11000006u, &v) && v == 6);
    CHECK(ult_wk_get_int64(&x, 0x11000008u, &v) && v == 0x12345678abull);

    // more distinct int64s than the old six slots: none evicts another (Min Min's five temporaries and the arm's two kinds)
    for (u32 k = 0; k < 12; k++) CHECK(ult_wk_set_int64(&x, 0x100000C0u + k, 0x1100000000ull * (k + 1) + k));
    for (u32 k = 0; k < 12; k++) CHECK(ult_wk_get_int64(&x, 0x100000C0u + k, &v) && v == 0x1100000000ull * (k + 1) + k);
    CHECK(ult_wk_get_int64(&x, 0x1000005Fu, &v) && v == 0x7fb997a80ull);
    CHECK(ult_wk_get_int64(&x, 0x11000008u, &v) && v == 0x12345678abull);

    // a 32-bit store replaces the whole value (sign-extended)
    CHECK(ult_wk_set_int(&x, 0x100000C3u, -2));
    CHECK(ult_wk_get_int64(&x, 0x100000C3u, &v) && v == (u64)(s64)-2);

    // a status change keeps a kept int's int64 and clears the rest
    ult_wk_status_change(&x, 0, 1u << 8, 0);
    CHECK(ult_wk_get_int64(&x, 0x11000008u, &v) && v == 0x12345678abull);
    CHECK(ult_wk_get_int64(&x, 0x11000006u, &v) && v == 0);

    if (fails) return 1;
    printf("work_int64: ok\n");
    return 0;
}
