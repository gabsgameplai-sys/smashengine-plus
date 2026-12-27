// winwatch: read-only check that a process owns no window. Usage: winwatch [--visible] PID [PID...]
// Prints "<pid> windows=<all, any layer, on or off screen> onscreen=<on screen> visible=<on screen, not transparent, on a
// display>" per PID (CGWindowListCopyWindowInfo). Exit status 1 if any PID has a window on screen; with --visible, only if one
// can be seen (the warm pool's parked Eden window is on screen but at opacity 0: docs/PLAYTEST.md "Warm pool").
// Build: clang -O1 -framework CoreGraphics -framework CoreFoundation winwatch.c -o winwatch
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int meets_display(CGRect r) {
    CGDirectDisplayID ids[16];
    uint32_t n = 0;
    CGGetActiveDisplayList(16, ids, &n);
    for (uint32_t i = 0; i < n; i++)
        if (CGRectIntersectsRect(r, CGDisplayBounds(ids[i]))) return 1;
    return 0;
}

static int count(pid_t pid, CGWindowListOption opt, int visible_only) {
    CFArrayRef a = CGWindowListCopyWindowInfo(opt, kCGNullWindowID);
    int n = 0;
    if (!a) return 0;
    for (CFIndex i = 0; i < CFArrayGetCount(a); i++) {
        CFDictionaryRef d = CFArrayGetValueAtIndex(a, i);
        CFNumberRef p = CFDictionaryGetValue(d, kCGWindowOwnerPID);
        int v = 0;
        if (p) CFNumberGetValue(p, kCFNumberIntType, &v);
        if (v != pid) continue;
        if (visible_only) {
            double alpha = 1;
            CFNumberRef al = CFDictionaryGetValue(d, kCGWindowAlpha);
            if (al) CFNumberGetValue(al, kCFNumberDoubleType, &alpha);
            CGRect r = CGRectZero;
            CFDictionaryRef b = CFDictionaryGetValue(d, kCGWindowBounds);
            if (b) CGRectMakeWithDictionaryRepresentation(b, &r);
            if (alpha <= 0.01 || r.size.width <= 1 || r.size.height <= 1 || !meets_display(r)) continue;
        }
        n++;
    }
    CFRelease(a);
    return n;
}

int main(int argc, char **argv) {
    int bad = 0, visible_mode = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--visible")) {
            visible_mode = 1;
            continue;
        }
        pid_t pid = atoi(argv[i]);
        int all = count(pid, kCGWindowListOptionAll, 0), on = count(pid, kCGWindowListOptionOnScreenOnly, 0);
        int vis = count(pid, kCGWindowListOptionOnScreenOnly, 1);
        printf("%d windows=%d onscreen=%d visible=%d\n", pid, all, on, vis);
        if (visible_mode ? vis : on) bad = 1;
    }
    return bad;
}
