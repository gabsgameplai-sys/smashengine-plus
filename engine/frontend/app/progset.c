// progset.c — a game's program set in the import cache (progset.h).
#include "progset.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bakeport.h"
#include "sm_cache.h"

#define PS_MAGIC 0x31535350u   // "PSS1"
static const char *const kGame[5] = { "ssb64", "melee", "brawl", "sm4sh", "ultimate" };

void progset_init(Progset *s, s32 game)
{
    memset(s, 0, sizeof *s);
    s->game = game;
}

void progset_free(Progset *s)
{
    free(s->e);
    free(s->ix);
    s32 g = s->game;
    memset(s, 0, sizeof *s);
    s->game = g;
}

static void ix_put(Progset *s, u32 i)
{
    u32 j = (u32)s->e[i].h & (s->ixcap - 1);
    while (s->ix[j]) j = (j + 1) & (s->ixcap - 1);
    s->ix[j] = i + 1;
}

static void ix_grow(Progset *s)
{
    if (s->ixcap && (s->n + 1) * 2 < s->ixcap) return;
    free(s->ix);
    s->ixcap = s->ixcap ? s->ixcap * 2 : 1024;
    while (s->ixcap < (s->n + 1) * 2) s->ixcap *= 2;
    s->ix = calloc(s->ixcap, sizeof *s->ix);
    for (u32 i = 0; i < s->n; i++) ix_put(s, i);
}

static s32 find(const Progset *s, u64 h, const MeshProgRec *r)
{
    if (!s->ixcap) return -1;
    for (u32 j = (u32)h & (s->ixcap - 1); s->ix[j]; j = (j + 1) & (s->ixcap - 1)) {
        const ProgsetEnt *e = &s->e[s->ix[j] - 1];
        if (e->h == h && !memcmp(e->rec.b, r->b, sizeof r->b)) return (s32)(s->ix[j] - 1);
    }
    return -1;
}

bool progset_has(const Progset *s, const MeshProgRec *r) { return find(s, mesh_progrec_hash(r), r) >= 0; }

bool progset_add(Progset *s, const MeshProgRec *r, s32 cls, s32 kind, s32 costume)
{
    const u64 h = mesh_progrec_hash(r);
    s32 i = find(s, h, r);
    if (i >= 0) {
        if (cls < s->e[i].cls) s->e[i].cls = (u8)cls, s->e[i].kind = (s16)kind, s->e[i].costume = (s16)costume, s->dirty = true;
        return false;
    }
    ix_grow(s);
    if (s->n == s->cap) {
        s->cap = s->cap ? s->cap * 2 : 256;
        s->e = realloc(s->e, sizeof *s->e * s->cap);
    }
    ProgsetEnt *e = &s->e[s->n];
    e->rec = *r, e->h = h, e->kh = mesh_progrec_key_hash(r);
    e->cls = (u8)cls, e->kind = (s16)kind, e->costume = (s16)costume;
    ix_put(s, s->n);
    s->n++;
    s->dirty = true;
    return true;
}

static bool key_of(const Progset *s, const char *which, SmCacheKey *k, char *item, size_t n)
{
    if (s->game < -1 || s->game > 4) return false;
    const u64 src = s->game < 0 ? 0x73686172656400ull : bakeport_game_source(s->game);   // (-1: the records no game claimed)
    if (!src) return false;
    snprintf(item, n, "%s.%s", s->game < 0 ? "shared" : kGame[s->game], which);
    k->game = "gpu", k->kind = "progset", k->item = item;
    k->source = sm_cache_mix(src, ((u64)MESH_PROGREC_VERSION << 32) | MESH_PROGREC_BYTES);
    k->version = 1;
    return true;
}

bool progset_load(Progset *s, const char *which)
{
    SmCacheKey k;
    char item[48];
    if (!key_of(s, which, &k, item, sizeof item)) return false;
    u8 *b = NULL;
    size_t len = 0;
    if (!sm_cache_get(&k, &b, &len)) return false;
    progset_free(s);
    SmReader r = { b, len, 0, false };
    bool ok = false;
    if (sm_get_u32(&r) == PS_MAGIC) {
        const u32 cnt = sm_get_u32(&r);
        const size_t per = MESH_PROGREC_BYTES + 6;
        if (cnt < (1u << 22) && r.pos + (size_t)cnt * per <= r.len) {
            for (u32 i = 0; i < cnt && !r.bad; i++) {
                MeshProgRec rec;
                sm_get_bytes(&r, rec.b, MESH_PROGREC_BYTES);
                const u8 cls = sm_get_u8(&r);
                sm_get_u8(&r);
                const s16 kind = (s16)sm_get_u16(&r), cos = (s16)sm_get_u16(&r);
                progset_add(s, &rec, cls < PS_CLASSES ? cls : PS_STAGE, kind, cos);
            }
            ok = !r.bad;
        }
    }
    free(b);
    s->dirty = false;
    return ok;
}

bool progset_have(s32 game, const char *which)
{
    Progset t;
    progset_init(&t, game);
    SmCacheKey k;
    char item[48];
    return key_of(&t, which, &k, item, sizeof item) && sm_cache_has(&k, NULL);
}

bool progset_save(Progset *s, const char *which)
{
    if (!s->dirty) return true;
    SmCacheKey k;
    char item[48];
    if (!key_of(s, which, &k, item, sizeof item)) return false;
    SmWriter w = { 0 };
    sm_put_u32(&w, PS_MAGIC);
    sm_put_u32(&w, s->n);
    for (u32 i = 0; i < s->n; i++) {
        sm_put_bytes(&w, s->e[i].rec.b, MESH_PROGREC_BYTES);
        sm_put_u8(&w, s->e[i].cls);
        sm_put_u8(&w, 0);
        sm_put_u16(&w, (u16)s->e[i].kind);
        sm_put_u16(&w, (u16)s->e[i].costume);
    }
    bool ok = sm_cache_put(&k, w.buf, w.len);
    free(w.buf);
    if (ok) s->dirty = false;
    return ok;
}

u32 progset_programs(const Progset *s)
{
    // (distinct keys: a small open table of key hashes)
    u32 cap = 64;
    while (cap < s->n * 2 + 2) cap *= 2;
    u64 *t = calloc(cap, sizeof *t);
    if (!t) return 0;
    u32 n = 0;
    for (u32 i = 0; i < s->n; i++) {
        u64 h = s->e[i].kh | 1;
        u32 j = (u32)h & (cap - 1);
        while (t[j] && t[j] != h) j = (j + 1) & (cap - 1);
        if (!t[j]) t[j] = h, n++;
    }
    free(t);
    return n;
}

// The competitive stage lists (the starters and counterpicks most rulesets of each game use, by our content's stage labels): the shader
// job builds these right after the default costumes. Matched case-insensitively on the label's letters and digits.
static const char *const kStage1[5][10] = {
    { "dreamland", "peachscastle", "hyrulecastle", "kongojungle", "saffroncity", NULL },
    { "battlefield", "finaldestination", "dreamland", "fountainofdreams", "yoshisstory", "pokemonstadium", NULL },
    { "battlefield", "finaldestination", "smashville", "yoshisisland", "lylatcruise", "pokemonstadium2", "castlesiege", NULL },
    { "battlefield", "finaldestination", "smashville", "townandcity", "duckhunt", "lylatcruise", "dreamland", NULL },
    { "battlefield", "finaldestination", "smashville", "townandcity", "pokemonstadium2", "kalospokemonleague", "smallbattlefield",
      "hollowbastion", NULL },
};

s32 progset_stage_class(s32 game, const char *stage_name)
{
    if (game < 0 || game > 4 || !stage_name) return PS_STAGE;
    char n[64];
    size_t o = 0;
    for (const char *p = stage_name; *p && o + 1 < sizeof n; p++)
        if (isalnum((unsigned char)*p)) n[o++] = (char)tolower((unsigned char)*p);
    n[o] = 0;
    for (int i = 0; i < 10 && kStage1[game][i]; i++)
        if (!strcmp(n, kStage1[game][i])) return PS_STAGE1;
    return PS_STAGE;
}
