// frontend_loadtrace — the load trace's clock and marks (loadtrace.h): the time since the process started, marks in order,
// the summary clearing them for the next load.
#include <stdio.h>
#include <string.h>

#include "loadtrace.h"

static int s_fail;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_fail++; } } while (0)

int main(void)
{
    f64 t0 = loadtrace_ms();
    CHECK(t0 >= 0.0);
    CHECK(t0 < 60000.0);   // (the process started moments ago: the OS's start time, not the boot's)
    loadtrace_mark("first");
    loadtrace_mark("second");
    loadtrace_span("a span", t0);
    char buf[512];
    loadtrace_format(buf, sizeof buf);
    CHECK(strstr(buf, "first ") == buf);
    const char *a = strstr(buf, "second "), *b = strstr(buf, "a span ");
    CHECK(a && b && a < b);
    CHECK(loadtrace_ms() >= t0);
    loadtrace_summary("test");   // (prints one line, clears the marks)
    loadtrace_format(buf, sizeof buf);
    CHECK(buf[0] == 0);
    // more marks than the table holds are dropped, never written past it
    for (int i = 0; i < 100; i++) loadtrace_mark("a mark with a long name that is cut to the table's width");
    loadtrace_format(buf, sizeof buf);
    CHECK(strlen(buf) < sizeof buf);
    loadtrace_summary("full");
    if (s_fail) return 1;
    printf("frontend_loadtrace: ok\n");
    return 0;
}
