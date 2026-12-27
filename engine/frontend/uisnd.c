// uisnd.c — see uisnd.h. Headless: the map's parser and the triggers' diff (pure functions of synced state).
#include "uisnd.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fsession.h"
#include "manifest.h"
#include "sm_start.h"

_Static_assert(SM_EV_UI == (SM_EV_SYSTEM | 2u), "SM_EV_UI is a system event (sm_start.h)");

const char *const kUiSndActionNames[UISND_COUNT] = {
    "css_hover", "css_select", "css_costume", "css_ready", "confirm", "stage_move", "stage_select", "forward", "back", "cursor",
    "stage_pick", "pause", "unpause",
};

s32 uisnd_fallback(s32 action)
{
    switch (action) {
    case UISND_CSS_COSTUME: return UISND_CURSOR;
    case UISND_CURSOR: return UISND_STAGE_MOVE;
    case UISND_STAGE_PICK: return UISND_STAGE_SELECT;
    default: return -1;
    }
}

s32 uisnd_action_find(const char *name)
{
    for (s32 i = 0; i < UISND_COUNT; i++)
        if (!strcmp(name, kUiSndActionNames[i])) return i;
    return -1;
}

// --- the map ---------------------------------------------------------------------------------------------

void uisnd_map_init(UiSndMap *m)
{
    memset(m, 0, sizeof *m);
    m->volume = 1.0F;
    for (s32 i = 0; i < UISND_COUNT; i++) m->e[i].volume = 1.0F;
}

typedef struct Parser {
    const char *p, *end;
    s32 line;
    char *err;
    size_t errlen;
} Parser;

static int fail(Parser *ps, const char *what)
{
    if (ps->err && ps->errlen) snprintf(ps->err, ps->errlen, "line %d: %s", (int)ps->line, what);
    return -1;
}

static void skip_ws(Parser *ps)
{
    while (ps->p < ps->end && (*ps->p == ' ' || *ps->p == '\t' || *ps->p == '\r')) ps->p++;
}

// The rest of the line must be empty or a comment.
static int line_end(Parser *ps)
{
    skip_ws(ps);
    if (ps->p < ps->end && *ps->p == '#')
        while (ps->p < ps->end && *ps->p != '\n') ps->p++;
    if (ps->p < ps->end && *ps->p != '\n') return fail(ps, "unexpected text after the value");
    return 0;
}

static bool key_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; }

static int read_key(Parser *ps, char *out, size_t n)
{
    size_t k = 0;
    skip_ws(ps);
    if (ps->p < ps->end && *ps->p == '"') {   // a quoted key
        ps->p++;
        while (ps->p < ps->end && *ps->p != '"' && *ps->p != '\n')
            if (k + 1 < n) out[k++] = *ps->p++;
            else ps->p++;
        if (ps->p >= ps->end || *ps->p != '"') return fail(ps, "unterminated key");
        ps->p++;
    } else {
        while (ps->p < ps->end && key_char(*ps->p))
            if (k + 1 < n) out[k++] = *ps->p++;
            else ps->p++;
    }
    out[k] = 0;
    return k ? 0 : fail(ps, "expected a key");
}

// A value: a basic or literal string, a number, true/false, or an inline table { k = v, ... } (one level).
typedef struct Value {
    u8 kind;   // 1 string, 2 number, 3 bool, 4 table
    char s[UISND_REF_MAX];
    f64 num;
    bool b;
    // a table's entries (strings and numbers)
    s32 n;
    char key[4][32];
    struct { u8 kind; char s[UISND_REF_MAX]; f64 num; } v[4];
} Value;

static int read_scalar(Parser *ps, u8 *kind, char *s, size_t sn, f64 *num, bool *b)
{
    skip_ws(ps);
    if (ps->p >= ps->end) return fail(ps, "expected a value");
    char q = *ps->p;
    if (q == '"' || q == '\'') {
        size_t k = 0;
        ps->p++;
        while (ps->p < ps->end && *ps->p != q && *ps->p != '\n') {
            char c = *ps->p++;
            if (q == '"' && c == '\\' && ps->p < ps->end) {
                c = *ps->p++;
                c = c == 'n' ? '\n' : c == 't' ? '\t' : c;   // (\" \\ and the rest as themselves)
            }
            if (k + 1 < sn) s[k++] = c;
        }
        if (ps->p >= ps->end || *ps->p != q) return fail(ps, "unterminated string");
        ps->p++;
        s[k] = 0;
        *kind = 1;
        return 0;
    }
    if (!strncmp(ps->p, "true", 4) || !strncmp(ps->p, "false", 5)) {
        *b = *ps->p == 't';
        ps->p += *b ? 4 : 5;
        *kind = 3;
        return 0;
    }
    char tmp[64];
    size_t k = 0;
    while (ps->p < ps->end && k + 1 < sizeof tmp && ((*ps->p >= '0' && *ps->p <= '9') || *ps->p == '.' || *ps->p == '-' || *ps->p == '+' || *ps->p == 'e' || *ps->p == 'E'))
        tmp[k++] = *ps->p++;
    tmp[k] = 0;
    char *e = NULL;
    *num = strtod(tmp, &e);
    if (!k || !e || *e) return fail(ps, "expected a string, a number or a table");
    *kind = 2;
    return 0;
}

static int read_value(Parser *ps, Value *v)
{
    memset(v, 0, sizeof *v);
    skip_ws(ps);
    if (ps->p < ps->end && *ps->p == '{') {
        ps->p++;
        v->kind = 4;
        for (;;) {
            skip_ws(ps);
            if (ps->p < ps->end && *ps->p == '}') {
                ps->p++;
                return 0;
            }
            if (v->n >= 4) return fail(ps, "too many keys in the table");
            if (read_key(ps, v->key[v->n], sizeof v->key[0])) return -1;
            skip_ws(ps);
            if (ps->p >= ps->end || *ps->p != '=') return fail(ps, "expected '=' in the table");
            ps->p++;
            bool bb;
            if (read_scalar(ps, &v->v[v->n].kind, v->v[v->n].s, sizeof v->v[0].s, &v->v[v->n].num, &bb)) return -1;
            v->n++;
            skip_ws(ps);
            if (ps->p < ps->end && *ps->p == ',') ps->p++;
            else if (ps->p >= ps->end || *ps->p != '}') return fail(ps, "expected ',' or '}' in the table");
        }
    }
    return read_scalar(ps, &v->kind, v->s, sizeof v->s, &v->num, &v->b);
}

static f32 clamp_vol(f64 v) { return v < 0.0 ? 0.0F : v > 2.0 ? 2.0F : (f32)v; }

// One layer from a string or a { sound, volume, delay } table.
static int layer_of(Parser *ps, const char *key, const Value *v, UiSndLayer *l)
{
    memset(l, 0, sizeof *l);
    l->volume = 1.0F;
    if (v->kind == 1) {
        snprintf(l->ref, sizeof l->ref, "%s", v->s);
        return 0;
    }
    if (v->kind != 4) return fail(ps, "a sound is a string, { sound = \"...\", volume = N, delay = S } or a list of them");
    bool have = false;
    for (s32 i = 0; i < v->n; i++) {
        if (!strcmp(v->key[i], "sound") || !strcmp(v->key[i], "file")) {
            if (v->v[i].kind != 1) return fail(ps, "sound must be a string");
            snprintf(l->ref, sizeof l->ref, "%s", v->v[i].s);
            have = true;
        } else if (!strcmp(v->key[i], "volume")) {
            if (v->v[i].kind != 2) return fail(ps, "volume must be a number");
            l->volume = clamp_vol(v->v[i].num);
        } else if (!strcmp(v->key[i], "delay")) {
            if (v->v[i].kind != 2 || !(v->v[i].num >= 0.0 && v->v[i].num <= 5.0)) return fail(ps, "delay is seconds (0 to 5)");
            l->delay = (f32)v->v[i].num;
        } else {
            fprintf(stderr, "ui_sounds: line %d: %s: no key \"%s\" (ignored)\n", (int)ps->line, key, v->key[i]);
        }
    }
    if (!have) return fail(ps, "the table names no sound");
    return 0;
}

static int set_sound(Parser *ps, UiSndMap *m, const char *key, const Value *v, s32 nv, const char *dir)
{
    s32 a = uisnd_action_find(key);
    if (a < 0) {
        fprintf(stderr, "ui_sounds: line %d: no action \"%s\" (ignored)\n", (int)ps->line, key);
        return 0;
    }
    if (nv < 1) return fail(ps, "an empty list (\"none\" is silence)");
    UiSndEntry e;
    memset(&e, 0, sizeof e);
    e.set = true;
    snprintf(e.dir, sizeof e.dir, "%s", dir ? dir : "");
    for (s32 i = 0; i < nv; i++) {
        UiSndLayer l;
        if (layer_of(ps, key, &v[i], &l)) return -1;
        if (i == 0) memcpy(e.ref, l.ref, sizeof e.ref), e.volume = l.volume, e.delay = l.delay;
        else e.more[e.nmore++] = l;
    }
    m->e[a] = e;
    return 0;
}

s32 uisnd_layers(const UiSndEntry *e, UiSndLayer out[UISND_LAYERS])
{
    if (!e || !e->set) return 0;
    memcpy(out[0].ref, e->ref, sizeof out[0].ref);
    out[0].volume = e->volume, out[0].delay = e->delay;
    for (s32 i = 0; i < e->nmore && i + 1 < UISND_LAYERS; i++) out[i + 1] = e->more[i];
    return 1 + (e->nmore < UISND_LAYERS - 1 ? e->nmore : UISND_LAYERS - 1);
}

int uisnd_map_parse(UiSndMap *m, const char *text, size_t len, const char *dir, char *err, size_t errlen)
{
    Parser ps = { text, text + len, 1, err, errlen };
    char table[32] = "";
    while (ps.p < ps.end) {
        skip_ws(&ps);
        if (ps.p >= ps.end) break;
        char c = *ps.p;
        if (c == '\n') {
            ps.p++, ps.line++;
            continue;
        }
        if (c == '#') {
            while (ps.p < ps.end && *ps.p != '\n') ps.p++;
            continue;
        }
        if (c == '[') {
            ps.p++;
            if (read_key(&ps, table, sizeof table)) return -1;
            skip_ws(&ps);
            if (ps.p >= ps.end || *ps.p != ']') return fail(&ps, "expected ']'");
            ps.p++;
            if (strcmp(table, "sounds")) fprintf(stderr, "ui_sounds: line %d: no table [%s] (its keys are ignored)\n", (int)ps.line, table);
            if (line_end(&ps)) return -1;
            continue;
        }
        char key[64];
        if (read_key(&ps, key, sizeof key)) return -1;
        skip_ws(&ps);
        if (ps.p >= ps.end || *ps.p != '=') return fail(&ps, "expected '='");
        ps.p++;
        static Value vs[UISND_LAYERS];   // (a list's layers; a scalar or a table is vs[0])
        Value *vp = vs;
        s32 nv = 1;
        skip_ws(&ps);
        if (ps.p < ps.end && *ps.p == '[') {   // layers: [a, { ... }, ...] on one line
            ps.p++;
            nv = 0;
            for (;;) {
                skip_ws(&ps);
                if (ps.p < ps.end && *ps.p == ']') {
                    ps.p++;
                    break;
                }
                if (nv >= UISND_LAYERS) return fail(&ps, "4 layers at most");
                if (read_value(&ps, &vs[nv])) return -1;
                nv++;
                skip_ws(&ps);
                if (ps.p < ps.end && *ps.p == ',') ps.p++;
                else if (ps.p >= ps.end || *ps.p != ']') return fail(&ps, "expected ',' or ']' in the list");
            }
            if (!table[0] || strcmp(table, "sounds")) return fail(&ps, "only [sounds] takes a list");
        } else if (read_value(&ps, &vs[0])) {
            return -1;
        }
        Value v = vs[0];
        if (line_end(&ps)) return -1;
        if (!table[0]) {
            if (!strcmp(key, "version")) {
                if (v.kind != 2 || v.num != 1.0) return fail(&ps, "version must be 1");
            } else if (!strcmp(key, "volume")) {
                if (v.kind != 2) return fail(&ps, "volume must be a number");
                m->volume = clamp_vol(v.num);
                m->set_volume = true;
            } else if (!strcmp(key, "players")) {
                if (v.kind != 1 || (strcmp(v.s, "all") && strcmp(v.s, "local"))) return fail(&ps, "players is \"all\" or \"local\"");
                m->local_only = !strcmp(v.s, "local");
                m->set_players = true;
            } else {
                fprintf(stderr, "ui_sounds: line %d: no key \"%s\" (ignored)\n", (int)ps.line, key);
            }
        } else if (!strcmp(table, "sounds")) {
            if (set_sound(&ps, m, key, vp, nv, dir)) return -1;
        }
    }
    return 0;
}

int uisnd_map_load_dir(UiSndMap *m, const char *dir, char *err, size_t errlen)
{
    char path[UISND_DIR_MAX + 32];
    snprintf(path, sizeof path, "%s/ui_sounds.toml", dir);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = n >= 0 && n < (1 << 20) ? malloc((size_t)n + 1) : NULL;
    size_t got = b ? fread(b, 1, (size_t)n, f) : 0;
    fclose(f);
    if (!b || got != (size_t)n) {
        free(b);
        if (err && errlen) snprintf(err, errlen, "%s: can't read", path);
        return -1;
    }
    UiSndMap tmp = *m;
    int r = uisnd_map_parse(&tmp, b, (size_t)n, dir, err, errlen);
    free(b);
    if (r) return -1;
    *m = tmp;
    return 1;
}

static bool has_audio_ext(const char *s)
{
    const char *d = strrchr(s, '.');
    if (!d) return false;
    char e[8];
    size_t k = 0;
    for (d++; *d && k + 1 < sizeof e; d++) e[k++] = (char)(*d >= 'A' && *d <= 'Z' ? *d + 32 : *d);
    e[k] = 0;
    return !strcmp(e, "wav") || !strcmp(e, "ogg") || !strcmp(e, "mp3");
}

UiSndRefKind uisnd_ref_parse(const UiSndEntry *e, s32 *game, char *name, size_t n)
{
    if (game) *game = -1;
    if (n) name[0] = 0;
    if (!e || !e->set) return UISND_REF_NONE;
    return uisnd_ref_parse_ref(e->ref, e->dir, game, name, n);
}

UiSndRefKind uisnd_ref_parse_ref(const char *ref, const char *dir, s32 *game, char *name, size_t n)
{
    if (game) *game = -1;
    if (n) name[0] = 0;
    if (!ref || !ref[0] || !strcmp(ref, "none")) return UISND_REF_NONE;
    if (!strcmp(ref, "name")) return UISND_REF_NAME;
    const char *colon = strchr(ref, ':');
    if (colon && colon != ref) {
        for (s32 g = 0; g < MGAME_COUNT; g++)
            if ((size_t)(colon - ref) == strlen(kManifestGameKeys[g]) && !strncmp(ref, kManifestGameKeys[g], (size_t)(colon - ref))) {
                if (game) *game = g;
                snprintf(name, n, "%s", colon + 1);
                return name[0] ? UISND_REF_GAME : UISND_REF_NONE;
            }
    }
    if (!has_audio_ext(ref)) return UISND_REF_NONE;   // (neither a game's sound nor an audio file)
    if (ref[0] == '/' || !dir || !dir[0]) snprintf(name, n, "%s", ref);
    else snprintf(name, n, "%s/%s", dir, ref);
    return UISND_REF_FILE;
}

// --- the triggers ----------------------------------------------------------------------------------------

// Most important first: a player's lower ones on the same tick give way (a lock's tick isn't also a hover's).
static const u8 kPriority[UISND_COUNT] = {
    [UISND_CONFIRM] = 10, [UISND_CSS_READY] = 9, [UISND_STAGE_SELECT] = 8, [UISND_STAGE_PICK] = 8, [UISND_CSS_SELECT] = 7, [UISND_BACK] = 6,
    [UISND_FORWARD] = 5, [UISND_CSS_HOVER] = 4, [UISND_CSS_COSTUME] = 3, [UISND_STAGE_MOVE] = 2, [UISND_CURSOR] = 1,
    [UISND_PAUSE] = 10, [UISND_UNPAUSE] = 10,
};

typedef struct Acc {
    UiSndTrig t[UISND_MAX_TRIGS * 2];
    s32 n;
} Acc;

static void add(Acc *a, s32 action, s32 port)
{
    if (a->n < (s32)SM_ARRAY_COUNT(a->t)) a->t[a->n++] = (UiSndTrig){ (u8)action, (u8)(port >= 0 && port < SESSION_MAX_PLAYERS ? port : UISND_NOBODY) };
}

static void css_diff(const FsState *a, const FsState *b, Acc *acc)
{
    const MenuState *ma = &a->menus, *mb = &b->menus;
    if (b->phase == SESSION_STAGE || (ma->css_phase != CSS_START && mb->css_phase == CSS_START)) add(acc, UISND_CONFIRM, -1);
    else if (ma->css_phase == CSS_SELECT && mb->css_phase == CSS_READY) add(acc, UISND_CSS_READY, -1);
    if (b->phase != SESSION_CSS && b->phase != SESSION_STAGE) return;
    for (s32 p = 0; p < UI_MAX_PLAYERS; p++) {
        bool ja = ma->active[p], jb = mb->active[p];
        if (ja != jb) {
            add(acc, jb ? UISND_FORWARD : UISND_BACK, p);
            continue;
        }
        if (!jb) continue;
        bool other = ma->pick[p] != mb->pick[p] || ma->game[p] != mb->game[p] || ma->form[p] != mb->form[p];   // (a zone: another body)
        bool onto_random = (mb->rnd_hover >> p & 1u) && !(ma->rnd_hover >> p & 1u);   // the Random button lit
        const bool first_on = !(ma->second >> p & 1u) && (mb->second >> p & 1u), first_off = (ma->second >> p & 1u) && !(mb->second >> p & 1u);
        if (mb->hnh && first_on && !mb->ready[p]) add(acc, UISND_CSS_SELECT, p);   // Half n Half: the first fighter locked (the second is picked next)
        else if (mb->hnh && first_off && !ma->ready[p]) add(acc, UISND_BACK, p);   // ... taken back (B on the unlocked second)
        else if (!ma->ready[p] && mb->ready[p]) add(acc, UISND_CSS_SELECT, p);
        else if (ma->ready[p] && !mb->ready[p]) add(acc, other ? UISND_CSS_HOVER : UISND_BACK, p);   // (Y: a game the lock isn't in)
        else if (mb->ready[p] && other && (mb->rnd_pick >> p & 1u)) add(acc, UISND_CSS_SELECT, p);   // Random again while locked
        else if (!mb->ready[p] && (mb->hover >> p & 1u) && (other || !(ma->hover >> p & 1u))) add(acc, UISND_CSS_HOVER, p);
        else if (mb->ready[p] && other) add(acc, UISND_CSS_HOVER, p);
        else if (onto_random) add(acc, UISND_CSS_HOVER, p);
        else if (ma->costume[p] != mb->costume[p] && !other) add(acc, UISND_CSS_COSTUME, p);
    }
    if (ma->stocks != mb->stocks || memcmp(ma->xg, mb->xg, sizeof ma->xg)) add(acc, UISND_CURSOR, -1);
}

static void stage_diff(const FsState *a, const FsState *b, Acc *acc)
{
    const PartyState *pa = &a->party, *pb = &b->party;
    if (b->phase == SESSION_CSS) {
        add(acc, UISND_BACK, pa->picker);
        return;
    }
    if (b->phase == SESSION_EVENT) {   // a special event picked: no stage sound (its crowd) over a screen that opens on black
        add(acc, UISND_FORWARD, pa->picker);
        return;
    }
    s32 pk = pb->picker;
    if (pk < 0 || pk >= SESSION_MAX_PLAYERS || pk != pa->picker) return;
    const StageSelState *sa = &a->stagesel, *sb = &b->stagesel;
    // a pick that opens the music choice (the popup's confirm then makes the match's sound) / one that goes straight on
    if (!sa->locked[pk] && sb->locked[pk]) add(acc, pb->popup == PARTY_POPUP_TRACK && pa->popup == PARTY_POPUP_NONE ? UISND_STAGE_PICK : UISND_STAGE_SELECT, pk);
    else if (!sb->locked[pk] && pa->page != pb->page) add(acc, UISND_STAGE_MOVE, pk);   // (a tab swap: one tick, at its start)
    else if (!sb->locked[pk] && sa->pick[pk] != sb->pick[pk] && !sb->swipe) add(acc, UISND_STAGE_MOVE, pk);   // (none while the tiles swipe past)
}

static void popup_diff(const FsState *a, const FsState *b, Acc *acc)
{
    const PartyState *pa = &a->party, *pb = &b->party;
    if (pb->popup != PARTY_POPUP_NONE && (pa->popup == PARTY_POPUP_NONE || pa->seq != pb->seq)) {
        add(acc, UISND_FORWARD, pb->chooser);
    } else if (pa->popup != PARTY_POPUP_NONE && pb->popup == PARTY_POPUP_NONE) {
        if (!pa->locked && a->phase == b->phase) add(acc, UISND_BACK, pa->chooser);   // (B; a flow going on is silent)
    } else if (pb->popup != PARTY_POPUP_NONE) {
        if (!pa->locked && pb->locked) add(acc, UISND_CONFIRM, pb->chooser);
        else if (!pb->locked && pa->cursor != pb->cursor) add(acc, UISND_CURSOR, pb->chooser);
    }
}

s32 uisnd_diff(const FsState *a, const FsState *b, UiSndTrig out[UISND_MAX_TRIGS])
{
    if (a->content_epoch != b->content_epoch) return 0;   // (a content switch reopens the screens: no sounds)
    Acc acc;
    acc.n = 0;
    switch (a->phase) {
    case SESSION_CSS: css_diff(a, b, &acc); break;
    case SESSION_STAGE: stage_diff(a, b, &acc); break;
    case SESSION_RESULTS:
        if (b->phase == SESSION_CSS) add(&acc, UISND_FORWARD, -1);
        break;
    case SESSION_MATCH:   // the pause (fsession.c pause_step): opened by its owner, resumed (a quit to the select screen is silent here)
        if (!a->menus.paused && b->menus.paused) add(&acc, UISND_PAUSE, b->menus.pause_owner);
        else if (a->menus.paused && !b->menus.paused && b->phase == SESSION_MATCH) add(&acc, UISND_UNPAUSE, a->menus.pause_owner);
        break;
    default: break;
    }
    popup_diff(a, b, &acc);
    // a player's most important sound, once per action, most important first
    s32 n = 0;
    for (s32 pr = 10; pr >= 1 && n < UISND_MAX_TRIGS; pr--)
        for (s32 i = 0; i < acc.n && n < UISND_MAX_TRIGS; i++) {
            const UiSndTrig *t = &acc.t[i];
            if (kPriority[t->action] != pr) continue;
            bool drop = false;
            for (s32 j = 0; j < acc.n && !drop; j++)
                drop = t->port != UISND_NOBODY && acc.t[j].port == t->port && kPriority[acc.t[j].action] > pr;
            for (s32 j = 0; j < n && !drop; j++) drop = out[j].action == t->action;
            if (!drop) out[n++] = *t;
        }
    return n;
}
