// sm_wincompat.h — the few POSIX calls the engine, its tools and tests use that Windows' C library spells differently or lacks.
// Force-included into every C and C++ file of the Windows (MinGW) build (CMakeLists.txt, `if(MINGW)`), so code written against
// macOS/Linux keeps building there without a per-file #ifdef; never included on other platforms. Only calls with an exact
// Windows equivalent belong here: anything that would behave differently (alarm, fork, signals Windows lacks) is guarded
// in its own file instead.
#pragma once
#ifdef _WIN32

#ifndef _CRT_RAND_S
#define _CRT_RAND_S    // (rand_s, engine/session/hostrelay.c: it must precede the first <stdlib.h>, which is this one)
#endif
#include <errno.h>
#include <stdio.h>     // rename (declared before the macro below takes the name)
#include <stdlib.h>    // _putenv_s
#include <string.h>
#include <time.h>      // localtime_s

#include "sm_str.h"    // sm_strcasestr

// mkdir(path, mode): Windows' takes no mode (the directory gets the parent's ACL, as 0755 would on POSIX for our uses).
// (<direct.h>'s declaration, written out: that header pulls in <io.h>, whose read/write/close would collide with files' own.)
#ifdef __cplusplus
extern "C"
#endif
int __cdecl _mkdir(const char *path);
#ifndef mkdir
#define mkdir(path, ...) _mkdir(path)
#endif

// setenv / unsetenv (POSIX): the process environment through _putenv_s, which the C runtime's getenv sees.
static inline int sm_wc_setenv(const char *name, const char *value, int overwrite)
{
    if (!overwrite && getenv(name)) return 0;
    return _putenv_s(name, value ? value : "") == 0 ? 0 : -1;
}
static inline int sm_wc_unsetenv(const char *name) { return _putenv_s(name, "") == 0 ? 0 : -1; }   // ("" removes it)
#define setenv sm_wc_setenv
#define unsetenv sm_wc_unsetenv

// localtime_r (POSIX) is localtime_s with its arguments swapped and an errno_t result.
static inline struct tm *sm_wc_localtime_r(const time_t *t, struct tm *out) { return localtime_s(out, t) == 0 ? out : NULL; }
#define localtime_r sm_wc_localtime_r

// rename(from, to) replacing an existing `to`, as POSIX's does (the C runtime's fails when `to` exists: every "write a .tmp,
// rename it over the file" save would work once only). MoveFileExA, declared as <windows.h> does: that header stays out of here.
#ifdef __cplusplus
extern "C"
#endif
__declspec(dllimport) int __stdcall MoveFileExA(const char *from, const char *to, unsigned long flags);
#ifdef __cplusplus
extern "C"
#endif
__declspec(dllimport) unsigned long __stdcall GetLastError(void);
#ifdef __cplusplus
extern "C"
#endif
__declspec(dllimport) void __stdcall Sleep(unsigned long ms);
// A file another process holds open without sharing its deletion (a child process that inherited the handle while the file was
// being written: every popen'd ultx inherits the app's open files; a virus scanner reading the new file) refuses the move for
// as long as it holds it: tried again for up to a second (ERROR_ACCESS_DENIED 5, ERROR_SHARING_VIOLATION 32, ERROR_LOCK_VIOLATION
// 33), then errno says why (EACCES, ENOENT or EIO).
static inline int sm_wc_rename(const char *from, const char *to)
{
    for (int i = 0;; i++) {
        if (MoveFileExA(from, to, 0x1 | 0x2)) return 0;   // (MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED: across drives too)
        const unsigned long e = GetLastError();
        if ((e == 5 || e == 32 || e == 33) && i < 20) {
            Sleep(50);
            continue;
        }
        errno = e == 2 || e == 3 ? ENOENT : e == 5 || e == 32 || e == 33 ? EACCES : EIO;
        return -1;
    }
}
#define rename sm_wc_rename

// strcasestr (a BSD/GNU extension).
static inline char *sm_wc_strcasestr(const char *s, const char *sub) { return (char *)sm_strcasestr(s, sub); }
#define strcasestr sm_wc_strcasestr

#endif
