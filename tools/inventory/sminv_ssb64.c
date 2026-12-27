// sminv_ssb64.c — the inventory helper's ssb64 family: its music formats and commands (sminv.h).
#include "sminv.h"

static const InvFormat *const kFormats[] = { NULL };

const InvFormat *const *inv_formats_ssb64(void) { return kFormats; }

int inv_main_ssb64(int argc, char **argv)
{
    (void)argc, (void)argv;
    fprintf(stderr, "sminv ssb64: no commands\n");
    return 2;
}
