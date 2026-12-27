// sm_str.h — small string helpers the C libraries don't all have (strcasestr isn't in Windows' C library).
#pragma once

#include <stddef.h>

// The first place `sub` occurs in `s`, ignoring ASCII case; NULL when it doesn't ("" matches at once).
static inline const char *sm_strcasestr(const char *s, const char *sub)
{
    if (!s || !sub) return NULL;
    for (; *s || !*sub; s++) {
        size_t k = 0;
        while (sub[k] && s[k] && (s[k] | 0x20) == (sub[k] | 0x20)) k++;
        if (!sub[k]) return s;
        if (!*s) break;
    }
    return NULL;
}
