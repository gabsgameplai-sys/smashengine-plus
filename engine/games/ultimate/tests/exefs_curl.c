// exefs_curl.c — the curl-noise table read from the user's own extracted 13.0.2 executable ($SM_ULT_EXEFS; ult_exefs.h, claim ult.vfx.curl-noise):
// 32^3 cells of three bytes, accepted only when its CRC-32 is 13.0.2's. SKIPs (77) without the executable. Prints nothing of the table.
#include "../ult_exefs.h"

#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    uint32_t n = 0;
    const int8_t *t = ult_exefs_curl_table(&n);
    if (!t) {
        printf("exefs_curl: SKIP (no 13.0.2 executable: set SM_ULT_EXEFS)\n");
        return 77;
    }
    long sum = 0, zero = 0;
    for (uint32_t i = 0; i < n * n * n * 3; i++) sum += t[i] < 0 ? -t[i] : t[i], zero += t[i] == 0;
    const double mean = (double)sum / (double)(n * n * n * 3);
    // (a noise table: every value in use, the mean magnitude about a sixth of the range)
    if (n != 32 || mean < 10.0 || mean > 40.0 || zero > (long)(n * n * n * 3) / 10) {
        fprintf(stderr, "exefs_curl: FAIL n %u mean |v| %.2f zeros %ld\n", n, mean, zero);
        return 1;
    }
    printf("exefs_curl: ok\n");
    return 0;
}
