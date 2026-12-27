// victory.c — see victory.h.
#include "victory.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void vic_init(VicTable *t) { memset(t, 0, sizeof *t); }

void vic_free(VicTable *t)
{
    free(t->set);
    free(t->ev);
    memset(t, 0, sizeof *t);
}

void vic_norm_motion(const char *in, char *out, size_t n)
{
    char b[64];
    size_t k = 0;
    for (const char *p = in ? in : ""; *p && k + 1 < sizeof b; p++) {
        if (*p == '_' && k == 3 && b[0] == 'w' && b[1] == 'i' && b[2] == 'n' && p[1] >= '0' && p[1] <= '9') continue;   // win_2 -> win2
        b[k++] = *p;
    }
    b[k] = 0;
    k = strlen(b);
    if (!strncmp(b, "appeal_", 7) && k > 2 && (!strcmp(b + k - 2, "_r") || !strcmp(b + k - 2, "_l"))) b[k - 2] = 0;
    snprintf(out, n, "%s", b);
}

const char *vic_default_motion(s32 game) { return game == 0 ? "selected" : "win1"; }

static void drop_game(VicTable *t, s32 game)
{
    s32 w = 0;
    for (s32 i = 0; i < t->n; i++)
        if (t->set[i].game != game) t->set[w++] = t->set[i];
    t->n = w;   // (their events stay in ev[]: unreferenced)
}

static VicSet *set_for(VicTable *t, s32 game, const char *fighter, const char *motion)
{
    for (s32 i = t->n - 1; i >= 0; i--)
        if (t->set[i].game == game && !strcmp(t->set[i].fighter, fighter) && !strcmp(t->set[i].motion, motion)) return &t->set[i];
    if (t->n == t->cap) {
        s32 cap = t->cap ? t->cap * 2 : 256;
        VicSet *s = realloc(t->set, sizeof *s * (size_t)cap);
        if (!s) return NULL;
        t->set = s, t->cap = cap;
    }
    VicSet *s = &t->set[t->n++];
    memset(s, 0, sizeof *s);
    s->game = (u8)game;
    snprintf(s->fighter, sizeof s->fighter, "%s", fighter);
    snprintf(s->motion, sizeof s->motion, "%s", motion);
    s->first = t->nev;
    return s;
}

static bool add_ev(VicTable *t, VicSet *s, const VicSound *e)
{
    if (s->n >= VIC_SET_MAX) return false;
    if (s->first + s->n != t->nev) {   // (the set's rows aren't together: move them to the end)
        if (t->nev + s->n + 1 > t->evcap) {
            s32 cap = (t->evcap ? t->evcap * 2 : 1024) + s->n + 1;
            VicSound *ev = realloc(t->ev, sizeof *ev * (size_t)cap);
            if (!ev) return false;
            t->ev = ev, t->evcap = cap;
        }
        memmove(&t->ev[t->nev], &t->ev[s->first], sizeof *t->ev * (size_t)s->n);
        s->first = t->nev;
        t->nev += s->n;
    }
    if (t->nev == t->evcap) {
        s32 cap = t->evcap ? t->evcap * 2 : 1024;
        VicSound *ev = realloc(t->ev, sizeof *ev * (size_t)cap);
        if (!ev) return false;
        t->ev = ev, t->evcap = cap;
    }
    // by time (a stable insert)
    s32 k = s->n;
    while (k > 0 && t->ev[s->first + k - 1].at > e->at) k--;
    memmove(&t->ev[s->first + k + 1], &t->ev[s->first + k], sizeof *t->ev * (size_t)(s->n - k));
    t->ev[s->first + k] = *e;
    s->n++;
    t->nev++;
    return true;
}

static char *field(char **p)
{
    char *s = *p;
    if (!s) return NULL;
    char *tab = strchr(s, '\t');
    if (tab) *tab = 0, *p = tab + 1;
    else *p = NULL;
    return s;
}

int vic_parse(VicTable *t, s32 game, const char *text, size_t len)
{
    if (game < 0 || game > 31) return -1;
    char head[64];
    snprintf(head, sizeof head, "%s %d ", VIC_INDEX_MAGIC, VIC_INDEX_VERSION);
    if (len < strlen(head) || strncmp(text, head, strlen(head))) return -1;
    drop_game(t, game);
    t->loaded |= 1u << game;
    s32 before = t->n;
    const char *p = text, *end = text + len;
    char line[2048];
    while (p < end) {
        const char *eol = memchr(p, '\n', (size_t)(end - p));
        size_t n = (size_t)((eol ? eol : end) - p);
        if (n >= sizeof line) n = sizeof line - 1;
        memcpy(line, p, n);
        line[n] = 0;
        p = eol ? eol + 1 : end;
        if (n && line[n - 1] == '\r') line[--n] = 0;
        if (!n || line[0] == '#') continue;
        char *c = line;
        char *fi = field(&c), *mo = field(&c), *at = field(&c), *cl = field(&c), *ga = field(&c), *pi = field(&c);
        char *snd = field(&c), *vo = field(&c), *org = field(&c);
        (void)snd;
        if (!fi || !mo || !at || !cl || !fi[0] || !mo[0]) continue;
        char m[24];
        vic_norm_motion(mo, m, sizeof m);
        VicSet *s = set_for(t, game, fi, m);
        if (!s) break;
        f32 tt = strtof(at, NULL);
        if (tt < 0.0F || !strcmp(cl, "-") || !cl[0]) continue;   // (the motion plays nothing: the set stays empty)
        VicSound e;
        memset(&e, 0, sizeof e);
        e.at = tt > 60.0F ? 60.0F : tt;
        e.gain = ga ? strtof(ga, NULL) : 1.0F;
        e.gain = e.gain < 0.0F ? 0.0F : e.gain > 1.0F ? 1.0F : e.gain;
        e.pitch = pi ? strtof(pi, NULL) : 0.0F;
        e.pitch = e.pitch < -24.0F ? -24.0F : e.pitch > 24.0F ? 24.0F : e.pitch;
        e.voice = vo && vo[0] == '1';
        e.fallback = org && !strncmp(org, "fallback", 8);
        snprintf(e.clip, sizeof e.clip, "%s", cl);
        add_ev(t, s, &e);
    }
    return t->n - before;
}

int vic_load(VicTable *t, s32 game, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = n > 0 && n < (32 << 20) ? malloc((size_t)n + 1) : NULL;
    bool ok = b && fread(b, 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    int r = ok ? vic_parse(t, game, b, (size_t)n) : -1;
    free(b);
    return r < 0 ? -1 : 1;
}

static const VicSet *exact(const VicTable *t, s32 game, const char *fighter, const char *motion)
{
    for (s32 i = 0; i < t->n; i++)
        if (t->set[i].game == game && !strcmp(t->set[i].fighter, fighter) && !strcmp(t->set[i].motion, motion)) return &t->set[i];
    return NULL;
}

const VicSet *vic_find(const VicTable *t, s32 game, const char *fighter, const char *motion)
{
    if (!t || !fighter || !fighter[0]) return NULL;
    char m[24];
    vic_norm_motion(motion && motion[0] ? motion : vic_default_motion(game), m, sizeof m);
    const VicSet *s = exact(t, game, fighter, m);
    if (s) return s;
    bool any = false;   // (a fighter the index doesn't list at all: none)
    for (s32 i = 0; i < t->n && !any; i++) any = t->set[i].game == game && !strcmp(t->set[i].fighter, fighter);
    if (!any) return NULL;
    // the live model's fallbacks (bakeseq.c bake_motion_fallbacks): another win from the next one round, then the tail
    int num = 0;
    char b[24];
    if (sscanf(m, "win%d", &num) == 1 && num >= 1) {
        const int nwin = game == 0 ? 4 : 3;
        for (int k = 1; k < nwin; k++) {
            snprintf(b, sizeof b, "win%d", (num - 1 + k) % nwin + 1);
            if ((s = exact(t, game, fighter, b))) return s;
        }
    }
    static const char *const kTail[] = { "win1", "win2", "win3", "appeal_hi", "appeal_s", "appeal_lw", "selected" };
    for (unsigned i = 0; i < sizeof kTail / sizeof kTail[0]; i++)
        if ((s = exact(t, game, fighter, kTail[i]))) return s;
    return NULL;
}

const VicSet *vic_find_costume(const VicTable *t, s32 game, const char *fighter, s32 costume, const char *motion)
{
    if (costume > 0 && fighter && fighter[0]) {
        char id[64];
        snprintf(id, sizeof id, "%s@c%02d", fighter, (int)costume);
        const VicSet *s = vic_find(t, game, id, motion);
        if (s) return s;
    }
    return vic_find(t, game, fighter, motion);
}
