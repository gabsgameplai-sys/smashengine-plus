// shellsong.c — the shell's song draw (shellsong.h).
#include "shellsong.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void trim(char *s)
{
    char *a = s;
    while (isspace((unsigned char)*a)) a++;
    size_t n = strlen(a);
    while (n && isspace((unsigned char)a[n - 1])) n--;
    memmove(s, a, n), s[n] = 0;
}

// "<file> | <title> | <artist> | <url> | <licence>" onto the song's slot (the song must be listed above it).
static void info_line(ShellSongs *t, char *rest)
{
    char *f[5] = { rest, "", "", "", "" };
    s32 nf = 1;
    for (char *c = rest; *c && nf < 5; c++)
        if (*c == '|') *c = 0, f[nf++] = c + 1;
    for (s32 i = 0; i < nf; i++) trim(f[i]);
    for (s32 i = 0; i < t->n; i++) {
        if (strcmp(t->file[i], f[0])) continue;
        ShellSongInfo *in = &t->info[i];
        snprintf(in->title, sizeof in->title, "%s", f[1]);
        snprintf(in->artist, sizeof in->artist, "%s", f[2]);
        snprintf(in->url, sizeof in->url, "%s", f[3]);
        snprintf(in->licence, sizeof in->licence, "%s", f[4]);
    }
}

void shellsong_parse(ShellSongs *t, const char *text)
{
    memset(t, 0, sizeof *t);
    const char *p = text ? text : "";
    while (*p) {
        const char *e = p + strcspn(p, "\r\n");
        char line[512];
        size_t len = (size_t)(e - p) < sizeof line - 1 ? (size_t)(e - p) : sizeof line - 1;
        memcpy(line, p, len), line[len] = 0;
        p = *e ? e + 1 : e;
        char *hash = strchr(line, '#');
        if (hash) *hash = 0;
        char *q = line, *end;
        if (!strncmp(q, "info", 4) && isspace((unsigned char)q[4])) {
            info_line(t, q + 4);
            continue;
        }
        const long w = strtol(q, &end, 10);
        if (end == q || w <= 0 || w > 100000 || t->ngroups >= SHELLSONG_GROUPS) continue;
        q = end;
        while (isspace((unsigned char)*q)) q++;
        const bool night = !strncmp(q, "night", 5) && (isspace((unsigned char)q[5]) || !q[5]);
        if (night) q += 5;
        const bool day = !night && !strncmp(q, "day", 3) && (isspace((unsigned char)q[3]) || !q[3]);
        if (day) q += 3;
        const s32 g = t->ngroups;
        s32 added = 0;
        for (;;) {
            while (isspace((unsigned char)*q)) q++;
            if (!*q) break;
            const size_t l = strcspn(q, " \t");
            if (l < SHELLSONG_NAME && !memchr(q, '/', l) && !memchr(q, '\\', l) && t->n < SHELLSONG_MAX) {
                memcpy(t->file[t->n], q, l), t->file[t->n][l] = 0;
                t->group[t->n++] = (u8)g, added++;
            }
            q += l;
        }
        if (added) t->night[t->ngroups] = night, t->day[t->ngroups] = day, t->weight[t->ngroups++] = (u32)w;
    }
}

bool shellsong_art_name(const char *file, char *out, size_t n)
{
    const char *dot = strrchr(file, '.');
    const size_t stem = dot && dot != file ? (size_t)(dot - file) : strlen(file);
    if (!n || stem + 5 > n) return false;
    memcpy(out, file, stem), memcpy(out + stem, ".jpg", 5);
    return true;
}

u32 shellsong_day_mask(const ShellSongs *t)
{
    u32 m = 0;
    for (s32 i = 0; i < t->n; i++) if (!t->night[t->group[i]]) m |= 1u << i;
    return m;
}

u32 shellsong_night_mask(const ShellSongs *t)
{
    u32 m = 0;
    for (s32 i = 0; i < t->n; i++) if (!t->day[t->group[i]]) m |= 1u << i;
    return m;
}

u32 shellsong_plain_mask(const ShellSongs *t)
{
    return shellsong_day_mask(t) & shellsong_night_mask(t);
}

s32 shellsong_pick(const ShellSongs *t, u32 present, u64 r)
{
    s32 count[SHELLSONG_GROUPS] = { 0 };
    u64 total = 0;
    for (s32 i = 0; i < t->n; i++) if (present >> i & 1u) count[t->group[i]]++;
    for (s32 g = 0; g < t->ngroups; g++) if (count[g]) total += t->weight[g];
    if (!total) return -1;
    // two independent draws from the one number: the group by the high half, the song in it by the low
    u64 x = (r >> 32) % total;
    s32 g = 0;
    for (; g < t->ngroups; g++) {
        if (!count[g]) continue;
        if (x < t->weight[g]) break;
        x -= t->weight[g];
    }
    s32 k = (s32)((r & 0xFFFFFFFFu) % (u64)count[g]);
    for (s32 i = 0; i < t->n; i++)
        if (t->group[i] == g && (present >> i & 1u) && k-- == 0) return i;
    return -1;
}
