// smdesync — diff two peers' desync dumps (desyncdump.h): the ticks both hold, the first that differs, and in
// it the parts that differ, the first one's bytes shown. Build it at the dumps' revision (the log header and
// the report's report.txt name it): a dump's layout is its build's.
//
//   smdesync A.smds B.smds
//
// Exit: 0 the common ticks are equal, 1 they differ (the last line: FIRST DIFFERENCE tick T: part (+offset)),
// 2 not comparable or unreadable.
#include <stdio.h>

#include "desyncdump.h"

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: smdesync A.smds B.smds\n");
        return 2;
    }
    DesyncDump a, b;
    char err[300], first[200];
    if (!desync_dump_read(argv[1], &a, err, sizeof err) || !desync_dump_read(argv[2], &b, err, sizeof err)) {
        fprintf(stderr, "smdesync: %s\n", err);
        return 2;
    }
    int r = desync_diff(&a, &b, stdout, first, sizeof first);
    desync_dump_free(&a);
    desync_dump_free(&b);
    return r;
}
