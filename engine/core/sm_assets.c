// sm_assets.c — see sm_assets.h.
#include "sm_assets.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "sm_hash64 and the serialized formats assume a little-endian host"
#endif

#include <stddef.h>
// put_clip / get_clip copy a segment's seven f32s as one block.
_Static_assert(offsetof(AnimSeg, t0) == 4 && offsetof(AnimSeg, rate_target) == 24 && offsetof(AnimSeg, kind) == 28,
               "AnimSeg's f32s are contiguous");

#define ASSETS_MAGIC 0x414D4D53u   // "SMMA"
#define ASSETS_VERSION 1u

// --- hashing -------------------------------------------------------------------------------------

static inline u64 mix64(u64 x)
{
    x ^= x >> 30;
    x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 27;
    x *= 0x94D049BB133111EBull;
    x ^= x >> 31;
    return x;
}

u64 sm_hash64(const void *p, size_t n, u64 seed)
{
    const u8 *b = p;
    u64 h = seed ^ ((u64)n * 0x9E3779B97F4A7C15ull);
    // Four independent lanes, so the multiply chains overlap; combined at the end.
    u64 l0 = h, l1 = h ^ 0x6A09E667F3BCC909ull, l2 = h ^ 0xBB67AE8584CAA73Bull, l3 = h ^ 0x3C6EF372FE94F82Bull;
    while (n >= 32) {
        u64 w[4];
        memcpy(w, b, 32);
        l0 = (l0 ^ w[0]) * 0x9E3779B97F4A7C15ull;
        l1 = (l1 ^ w[1]) * 0x9E3779B97F4A7C15ull;
        l2 = (l2 ^ w[2]) * 0x9E3779B97F4A7C15ull;
        l3 = (l3 ^ w[3]) * 0x9E3779B97F4A7C15ull;
        l0 ^= l0 >> 29;
        l1 ^= l1 >> 29;
        l2 ^= l2 >> 29;
        l3 ^= l3 >> 29;
        b += 32;
        n -= 32;
    }
    h = mix64(l0) ^ mix64(l1 + 1) ^ mix64(l2 + 2) ^ mix64(l3 + 3);
    while (n >= 8) {
        u64 w;
        memcpy(&w, b, 8);
        h = mix64(h ^ w);
        b += 8;
        n -= 8;
    }
    if (n) {
        u64 w = 0;
        memcpy(&w, b, n);
        h = mix64(h ^ w ^ ((u64)n << 56));
    }
    return mix64(h);
}

// --- ownership -------------------------------------------------------------------------------------

void match_assets_init(MatchAssets *a)
{
    memset(a, 0, sizeof *a);
    a->capclips = a->capscripts = 64;
    a->clips = calloc(a->capclips, sizeof *a->clips);
    a->scripts = calloc(a->capscripts, sizeof *a->scripts);
    a->nclips = a->nscripts = 1;   // id 0 = none
}

static void clip_free(const Clip *c)
{
    if (!c) return;
    for (u16 i = 0; i < c->ntracks; i++) free((void *)c->tracks[i].seg);
    free((void *)c->tracks);
    free((void *)c->name);
    free((void *)c);
}

static void script_free(const Script *s)
{
    if (!s) return;
    free((void *)s->words);
    free((void *)s->name);
    free((void *)s);
}

static void free_stage_and_views(MatchAssets *a)
{
    free(a->stage.verts);
    free(a->stage.lines);
    free(a->stage.objects);
    free(a->stage.points);
    for (int g = 0; g < SM_GAME_COUNT; g++)
        for (int z = 0; z < SM_VIEW_SIZES; z++) {
            StageView *v = &a->view[g][z];
            free(v->stage.verts);
            free(v->stage.lines);
            free(v->stage.objects);
            free(v->stage.points);
            free(v->line_orig);
        }
}

void match_assets_free(MatchAssets *a)
{
    for (u32 k = 0; k < a->ncycle; k++) {   // (a stage cycle's: the same)
        free_stage_and_views(a->cycle[k]);
        free(a->cycle[k]);
        a->cycle[k] = NULL;
    }
    a->ncycle = 0;
    if (a->side_b) {   // (its own: the stage and its views; the rest is ours)
        free_stage_and_views(a->side_b);
        free(a->side_b);
        a->side_b = NULL;
    }
    for (u32 i = 0; i < a->nchars; i++) {
        CharData *c = a->chars[i];
        const GameModule *g = c && c->game < SM_GAME_COUNT ? a->games[c->game] : NULL;
        if (g && g->char_free) g->char_free(c);
        else free(c);
    }
    for (u32 i = 1; i < a->nclips; i++) clip_free(a->clips[i]);
    for (u32 i = 1; i < a->nscripts; i++) script_free(a->scripts[i]);
    free(a->clips);
    free(a->scripts);
    free_stage_and_views(a);
    for (int g = 0; g < SM_GAME_COUNT; g++) free(a->data[g].mem);
    memset(a, 0, sizeof *a);
}

void match_assets_add_game(MatchAssets *a, const GameModule *g)
{
    if (g->id == SM_GAME_NONE || g->id >= SM_GAME_COUNT) {
        fprintf(stderr, "sm_assets: game module %s has no valid id\n", g->name);
        abort();
    }
    a->games[g->id] = g;
}

ClipId match_assets_add_clip(MatchAssets *a, const Clip *c)
{
    if (!c) return 0;
    if (a->nclips == a->capclips) {
        a->capclips *= 2;
        a->clips = realloc(a->clips, sizeof *a->clips * a->capclips);
    }
    a->clips[a->nclips] = c;
    return a->nclips++;
}

ScriptId match_assets_add_script(MatchAssets *a, const Script *s)
{
    if (!s) return 0;
    if (a->nscripts == a->capscripts) {
        a->capscripts *= 2;
        a->scripts = realloc(a->scripts, sizeof *a->scripts * a->capscripts);
    }
    Script *own = (Script *)s;
    own->name = s->name ? strdup(s->name) : NULL;
    a->scripts[a->nscripts] = own;
    return a->nscripts++;
}

CharId match_assets_add_char(MatchAssets *a, CharData *c)
{
    if (a->nchars == SM_MAX_CHARS) {
        fprintf(stderr, "sm_assets: more than %d characters in a match\n", SM_MAX_CHARS);
        abort();
    }
    a->chars[a->nchars] = c;
    return (CharId)a->nchars++;
}

void match_assets_set_stage(MatchAssets *a, GameId game, const Stage *st)
{
    if (st->nobjects > SM_MAX_STAGE_OBJECTS) {
        fprintf(stderr, "sm_assets: stage has %d objects (World holds %d)\n", st->nobjects, SM_MAX_STAGE_OBJECTS);
        abort();
    }
    a->stage = *st;
    a->stage_game = game;
    stage_add_pieces(&a->stage, 1.0F);   // the runtime pieces' slots (sm_piece.h): derived, never serialized
}

bool match_assets_mixed(const MatchAssets *a)
{
    int n = 0;
    for (int g = 1; g < SM_GAME_COUNT; g++) n += a->games[g] != NULL;
    return n > 1;
}

f32 sm_game_scale(const MatchAssets *a, GameId game, u8 xg_size)
{
    const GameModule *g = game > 0 && game < SM_GAME_COUNT ? a->games[game] : NULL;
    f32 s = g && g->unit_scale > 0.0F ? g->unit_scale : 1.0F;
    if (xg_size == SM_XG_SIZE_NORMALISED && match_assets_mixed(a)) {
        if (game == SM_GAME_SSB64) s = s * SM_XG_SSB64_SIZE;
    }
    return s;
}

f32 sm_units_to_stage(const MatchAssets *a, GameId game, u8 xg_size)
{
    if (!a || !a->stage_game || game <= 0 || game >= SM_GAME_COUNT || game == a->stage_game) return 1.0F;
    return sm_game_scale(a, game, xg_size) / sm_game_scale(a, a->stage_game, xg_size);
}

static inline Vec2 v2(f32 x, f32 y) { return (Vec2){ x, y }; }

// --- stage views (StageView, research/crossgame.md §1.2, §1.3) ------------------------------------------

// The new line holding the end of polyline `t` (of the stage) nearest p: a split polyline's first or last
// segment, else the line itself.
static s32 view_line_at(const s32 *first, const s32 *count, const Stage *st, s32 t, Vec2 p)
{
    if (t < 0) return -1;
    if (count[t] == 1) return first[t];
    const StageLine *l = &st->lines[t];
    Vec2 a = st->verts[l->v0].pos, b = st->verts[l->v0 + l->nverts - 1].pos;
    f32 da = (a.x - p.x) * (a.x - p.x) + (a.y - p.y) * (a.y - p.y), db = (b.x - p.x) * (b.x - p.x) + (b.y - p.y) * (b.y - p.y);
    return da <= db ? first[t] : first[t] + count[t] - 1;
}

// The vertex (0 or 1 of a two-vertex line, its stored order) at its low / high end (stage_line_end's rule
// on base positions).
static s32 seg_end(const Stage *st, s32 line, bool high)
{
    const StageLine *l = &st->lines[line];
    Vec2 a = st->verts[l->v0].pos, b = st->verts[l->v0 + l->nverts - 1].pos;
    bool vertical = l->kind == SM_LINE_FLOOR || l->kind == SM_LINE_CEIL;
    f32 ca = vertical ? a.x : a.y, cb = vertical ? b.x : b.y;
    return (high ? (cb < ca) : (ca < cb)) ? 0 : l->nverts - 1;
}

static void build_view(MatchAssets *a, GameId game, u8 size)
{
    StageView *v = &a->view[game][size];
    const Stage *s = &a->stage;
    const GameModule *sg = a->games[a->stage_game], *fg = a->games[game];
    f32 k = sm_game_scale(a, a->stage_game, size) / sm_game_scale(a, game, size);
    bool split = !fg->env.polylines;
    s32 snl = stage_nlines_own(s);   // the pieces' slots are added to the view afresh, in its units
    s32 *first = calloc((size_t)snl + 1, sizeof *first), *count = calloc((size_t)snl + 1, sizeof *count);
    s32 nl = 0, nv = 0;
    for (s32 l = 0; l < snl; l++) {
        s32 segs = s->lines[l].nverts - 1;
        first[l] = nl;
        count[l] = split && segs > 1 ? segs : 1;
        nl += count[l];
        nv += split && segs > 1 ? 2 * segs : s->lines[l].nverts;
    }
    Stage *o = &v->stage;
    memset(v, 0, sizeof *v);
    v->k = k;
    v->split = split;
    o->game = s->game;
    o->nverts = nv, o->nlines = nl, o->nobjects = s->nobjects, o->npoints = s->npoints;
    o->verts = calloc((size_t)nv + 1, sizeof *o->verts);
    o->lines = calloc((size_t)nl + 1, sizeof *o->lines);
    o->objects = calloc((size_t)s->nobjects + 1, sizeof *o->objects);
    o->points = calloc((size_t)s->npoints + 1, sizeof *o->points);
    v->line_orig = calloc((size_t)nl + 1, sizeof *v->line_orig);
    s32 vi = 0;
    for (s32 l = 0; l < snl; l++) {
        const StageLine *sl = &s->lines[l];
        for (s32 c = 0; c < count[l]; c++) {
            StageLine *ol = &o->lines[first[l] + c];
            s32 n = count[l] > 1 ? 2 : sl->nverts, src = count[l] > 1 ? sl->v0 + c : sl->v0;
            *ol = *sl;
            ol->v0 = vi;
            ol->nverts = n;
            v->line_orig[first[l] + c] = l;
            for (s32 i = 0; i < n; i++) {
                const StageVertex *sv = &s->verts[src + i];
                StageVertex *ov = &o->verts[vi++];
                ov->pos = v2(sv->pos.x * k, sv->pos.y * k);
                ov->flags = sv->flags;
                u32 shared = sg->env.material_out ? sg->env.material_out(sv->material) : SM_MAT_NORMAL;
                ov->material = fg->env.material_in ? fg->env.material_in(shared) : 0;
                ov->game_flags = fg->env.surface_in ? fg->env.surface_in(sv->flags, sl->kind) : 0;
            }
        }
    }
    // links: inside a split polyline its neighbouring segment; at a polyline's end the stage's link, to the
    // segment of that line nearest the shared end
    for (s32 l = 0; l < snl; l++)
        for (s32 c = 0; c < count[l]; c++) {
            s32 nlid = first[l] + c;
            StageLine *ol = &o->lines[nlid];
            for (int hi = 0; hi < 2; hi++) {
                s32 e = seg_end(o, nlid, hi != 0);   // 0: its first stored vertex, else its last
                Vec2 p = o->verts[ol->v0 + e].pos;
                s32 nb;
                if (count[l] > 1 && e == 0 && c > 0) nb = nlid - 1;
                else if (count[l] > 1 && e != 0 && c < count[l] - 1) nb = nlid + 1;
                else nb = view_line_at(first, count, s, hi ? s->lines[l].next : s->lines[l].prev, v2(p.x / k, p.y / k));
                if (hi) ol->next = nb;
                else ol->prev = nb;
            }
        }
    // Melee's split view: its floors run left to right, as Melee stores its own (SSB64 stores some right to left; Melee's
    // floor walk, ledge corners and ledge search read the first vertex as the left end). Melee's only: Brawl's ledge code
    // reads the stored order as it is (flipped, the fuzz regression yoshi_pound_floor_under_platforms held a Brawl
    // fighter at an SSB64 ledge until it let go), and the standing check finds nothing for the other games. The two ends'
    // positions swap, the segment's surface stays on its first vertex (stage_line_flags). After the links, which
    // follow the stored order inside a split polyline and name the low (left) and high ends' neighbours: those stay.
    for (s32 l = 0; split && game == SM_GAME_MELEE && l < nl; l++) {
        StageLine *ol = &o->lines[l];
        if (ol->kind != SM_LINE_FLOOR || ol->nverts != 2 || !(o->verts[ol->v0 + 1].pos.x < o->verts[ol->v0].pos.x)) continue;
        if (ol->object >= 0 && ol->object < o->nobjects && stage_obj_linear(&o->objects[ol->object])) continue;   // (local positions: a turn or a mirror decides)
        Vec2 t = o->verts[ol->v0 + 1].pos;
        o->verts[ol->v0 + 1].pos = o->verts[ol->v0].pos;
        o->verts[ol->v0].pos = t;
    }
    for (s32 i = 0; i < s->nobjects; i++) {
        o->objects[i] = s->objects[i];
        o->objects[i].offset = v2(s->objects[i].offset.x * k, s->objects[i].offset.y * k);
        o->objects[i].vel = v2(s->objects[i].vel.x * k, s->objects[i].vel.y * k);
    }
    for (s32 i = 0; i < s->npoints; i++) {
        o->points[i] = s->points[i];
        o->points[i].pos = v3(s->points[i].pos.x * k, s->points[i].pos.y * k, s->points[i].pos.z * k);
        if (o->points[i].kind == SM_POINT_OTHER) o->points[i].game_kind = -1;   // the stage game's own kinds
    }
    StageRect r[3] = { s->blast, s->camera, s->bounds };
    for (int i = 0; i < 3; i++) r[i] = (StageRect){ r[i].left * k, r[i].right * k, r[i].top * k, r[i].bottom * k };
    o->blast = r[0], o->camera = r[1], o->bounds = r[2];
    stage_finalize(o);
    // the pieces' slots, in this view's units; each names the stage's own slot line (xg_line_key)
    stage_add_pieces(o, k);
    v->line_orig = realloc(v->line_orig, sizeof *v->line_orig * (size_t)(o->nlines + 1));
    for (s32 l = o->piece_line0; l < o->nlines; l++) v->line_orig[l] = s->piece_line0 + (l - o->piece_line0);
    v->built = 1;
    free(first);
    free(count);
}

void match_assets_build_views(MatchAssets *a)
{
    if (!a->stage_game || !a->games[a->stage_game]) return;
    for (int g = 1; g < SM_GAME_COUNT; g++) {
        if (g == a->stage_game || !a->games[g]) continue;
        for (u8 z = 0; z < SM_VIEW_SIZES; z++)
            if (!a->view[g][z].built) build_view(a, (GameId)g, z);
    }
}

void match_assets_set_side_b(MatchAssets *a, GameId game, const Stage *st, const u32 *words)
{
    if (a->side_b) {
        free_stage_and_views(a->side_b);
        free(a->side_b);
    }
    MatchAssets *b = malloc(sizeof *b);
    *b = *a;   // the games, data, characters, clips and scripts: ours, shared
    b->side_b = NULL;
    b->ncycle = 0;
    memset(b->cycle, 0, sizeof b->cycle);
    memset(&b->stage, 0, sizeof b->stage);
    memset(b->view, 0, sizeof b->view);
    if (words) memcpy(b->game_words[game], words, sizeof b->game_words[game]);
    match_assets_set_stage(b, game, st);
    a->side_b = b;
    match_assets_build_views(b);
}

bool match_assets_add_cycle(MatchAssets *a, GameId game, const Stage *st, const u32 *words)
{
    if (a->ncycle >= (u32)SM_ARRAY_COUNT(a->cycle)) return false;
    MatchAssets *b = malloc(sizeof *b);
    if (!b) return false;
    *b = *a;   // the games, data, characters, clips and scripts: ours, shared
    b->side_b = NULL;
    b->ncycle = 0;
    memset(b->cycle, 0, sizeof b->cycle);
    memset(&b->stage, 0, sizeof b->stage);
    memset(b->view, 0, sizeof b->view);
    if (words) memcpy(b->game_words[game], words, sizeof b->game_words[game]);
    match_assets_set_stage(b, game, st);
    match_assets_build_views(b);
    a->cycle[a->ncycle++] = b;
    return true;
}

MatchAssets *match_assets_with_stage(const MatchAssets *a, const Stage *st)
{
    MatchAssets *d = malloc(sizeof *d);
    if (!d) return NULL;
    *d = *a;   // the games, data, characters, clips and scripts: the original's, shared
    d->side_b = NULL;
    d->ncycle = 0;
    memset(d->cycle, 0, sizeof d->cycle);
    memset(&d->stage, 0, sizeof d->stage);
    memset(d->view, 0, sizeof d->view);
    d->stage = *st;
    stage_add_pieces(&d->stage, 1.0F);
    match_assets_build_views(d);
    return d;
}

void match_assets_free_with_stage(MatchAssets *d)
{
    if (!d) return;
    free_stage_and_views(d);
    free(d);
}

void match_assets_set_data(MatchAssets *a, GameId game, DataArena arena)
{
    free(a->data[game].mem);
    a->data[game] = arena;
}

DataAddr match_assets_more_data(MatchAssets *a, GameId game, DataArena arena)
{
    DataArena *d = &a->data[game];
    if (!d->mem || !d->used) {
        const DataAddr base = arena.base;
        match_assets_set_data(a, game, arena);
        return base;
    }
    DataArena all;
    data_arena_init(&all, d->used + arena.used + 64);
    all.base = d->base;
    (void)data_arena_add(&all, d->mem, d->used);   // (at the arena's start: every address in it stays)
    const DataAddr at = arena.used ? data_arena_add(&all, arena.mem, arena.used) : all.base + all.used;
    data_arena_free(&arena);
    match_assets_set_data(a, game, all);
    return at;
}

// --- byte streams ------------------------------------------------------------------------------------

void sm_put_bytes(SmWriter *w, const void *p, size_t n)
{
    if (w->len + n > w->cap) {
        size_t cap = w->cap ? w->cap : 4096;
        while (cap < w->len + n) cap *= 2;
        w->buf = realloc(w->buf, cap);
        w->cap = cap;
    }
    if (n) memcpy(w->buf + w->len, p, n);
    w->len += n;
}
// Room for n more bytes, returned for the caller to fill (the host is little-endian, above, so
// arrays of u32/f32 go in with one memcpy and the same bytes as element-wise puts).
static u8 *put_reserve(SmWriter *w, size_t n)
{
    if (w->len + n > w->cap) {
        size_t cap = w->cap ? w->cap : 4096;
        while (cap < w->len + n) cap *= 2;
        w->buf = realloc(w->buf, cap);
        w->cap = cap;
    }
    u8 *p = w->buf + w->len;
    w->len += n;
    return p;
}
void sm_put_u8(SmWriter *w, u8 v) { sm_put_bytes(w, &v, 1); }
void sm_put_u16(SmWriter *w, u16 v) { u8 b[2] = { (u8)v, (u8)(v >> 8) }; sm_put_bytes(w, b, 2); }
void sm_put_u32(SmWriter *w, u32 v) { u8 b[4] = { (u8)v, (u8)(v >> 8), (u8)(v >> 16), (u8)(v >> 24) }; sm_put_bytes(w, b, 4); }
void sm_put_f32(SmWriter *w, f32 v) { u32 u; memcpy(&u, &v, 4); sm_put_u32(w, u); }
void sm_put_str(SmWriter *w, const char *s)
{
    if (!s) { sm_put_u32(w, 0xFFFFFFFFu); return; }
    u32 n = (u32)strlen(s);
    sm_put_u32(w, n);
    sm_put_bytes(w, s, n);
}

void sm_get_bytes(SmReader *r, void *out, size_t n)
{
    if (r->bad || n > r->len - r->pos) {
        r->bad = true;
        memset(out, 0, n);
        return;
    }
    memcpy(out, r->p + r->pos, n);
    r->pos += n;
}
u8 sm_get_u8(SmReader *r) { u8 v; sm_get_bytes(r, &v, 1); return v; }
u16 sm_get_u16(SmReader *r) { u8 b[2]; sm_get_bytes(r, b, 2); return (u16)(b[0] | b[1] << 8); }
u32 sm_get_u32(SmReader *r)
{
    u8 b[4];
    sm_get_bytes(r, b, 4);
    return (u32)b[0] | (u32)b[1] << 8 | (u32)b[2] << 16 | (u32)b[3] << 24;
}
f32 sm_get_f32(SmReader *r) { u32 u = sm_get_u32(r); f32 f; memcpy(&f, &u, 4); return f; }
char *sm_get_str(SmReader *r)
{
    u32 n = sm_get_u32(r);
    if (n == 0xFFFFFFFFu || r->bad) return NULL;
    if (n > r->len - r->pos) { r->bad = true; return NULL; }
    char *s = malloc(n + 1);
    sm_get_bytes(r, s, n);
    s[n] = 0;
    return s;
}

// --- serialization ---------------------------------------------------------------------------------

static void put_rect(SmWriter *w, StageRect r) { sm_put_f32(w, r.left); sm_put_f32(w, r.right); sm_put_f32(w, r.top); sm_put_f32(w, r.bottom); }
static StageRect get_rect(SmReader *r)
{
    StageRect x;
    x.left = sm_get_f32(r);
    x.right = sm_get_f32(r);
    x.top = sm_get_f32(r);
    x.bottom = sm_get_f32(r);
    return x;
}

// Bit 31 of the object count: each object's flags and linear part follow its binding. Stages whose
// objects have neither keep the older bytes (and hash).
#define STAGE_OBJ_EXT 0x80000000u

static void put_stage(SmWriter *w, const Stage *st)
{
    bool ext = false;
    for (s32 i = 0; i < st->nobjects; i++) ext |= st->objects[i].flags != 0 || stage_obj_linear(&st->objects[i]);
    s32 nverts = stage_nverts_own(st), nlines = stage_nlines_own(st);   // the pieces' slots are derived
    sm_put_u32(w, (u32)nverts);
    sm_put_u32(w, (u32)nlines);
    sm_put_u32(w, (u32)st->nobjects | (ext ? STAGE_OBJ_EXT : 0u));
    sm_put_u32(w, (u32)st->npoints);
    for (s32 i = 0; i < nverts; i++) {
        const StageVertex *v = &st->verts[i];
        sm_put_f32(w, v->pos.x);
        sm_put_f32(w, v->pos.y);
        sm_put_u32(w, v->flags);
        sm_put_u32(w, v->material);
        sm_put_u32(w, v->game_flags);
    }
    for (s32 i = 0; i < nlines; i++) {
        const StageLine *l = &st->lines[i];
        sm_put_u32(w, (u32)l->v0);
        sm_put_u32(w, (u32)l->nverts);
        sm_put_u8(w, l->kind);
        sm_put_u32(w, (u32)l->object);
        sm_put_u32(w, (u32)l->prev);
        sm_put_u32(w, (u32)l->next);
        sm_put_f32(w, l->lo);
        sm_put_f32(w, l->hi);
    }
    for (s32 i = 0; i < st->nobjects; i++) {
        const StageObject *o = &st->objects[i];
        sm_put_f32(w, o->offset.x);
        sm_put_f32(w, o->offset.y);
        sm_put_f32(w, o->vel.x);
        sm_put_f32(w, o->vel.y);
        sm_put_u32(w, (u32)o->binding);
        if (ext) {
            sm_put_u32(w, o->flags);
            for (int k = 0; k < 4; k++) sm_put_f32(w, o->lin[k]);
        }
    }
    for (s32 i = 0; i < st->npoints; i++) {
        const StagePoint *p = &st->points[i];
        sm_put_f32(w, p->pos.x);
        sm_put_f32(w, p->pos.y);
        sm_put_f32(w, p->pos.z);
        sm_put_u32(w, (u32)p->kind);
        sm_put_u32(w, (u32)p->index);
        sm_put_u32(w, (u32)p->game_kind);
    }
    put_rect(w, st->blast);
    put_rect(w, st->camera);
    put_rect(w, st->bounds);
}

static bool get_stage(SmReader *r, Stage *st)
{
    memset(st, 0, sizeof *st);
    st->nverts = (s32)sm_get_u32(r);
    st->nlines = (s32)sm_get_u32(r);
    u32 nobj = sm_get_u32(r);
    bool ext = (nobj & STAGE_OBJ_EXT) != 0;
    st->nobjects = (s32)(nobj & ~STAGE_OBJ_EXT);
    st->npoints = (s32)sm_get_u32(r);
    if (r->bad || st->nverts < 0 || st->nlines < 0 || st->nobjects < 0 || st->npoints < 0 ||
        (size_t)st->nverts + st->nlines + st->nobjects + st->npoints > r->len - r->pos)
        return false;
    st->verts = calloc((size_t)st->nverts + 1, sizeof *st->verts);
    st->lines = calloc((size_t)st->nlines + 1, sizeof *st->lines);
    st->objects = calloc((size_t)st->nobjects + 1, sizeof *st->objects);
    st->points = calloc((size_t)st->npoints + 1, sizeof *st->points);
    for (s32 i = 0; i < st->nverts; i++) {
        StageVertex *v = &st->verts[i];
        v->pos.x = sm_get_f32(r);
        v->pos.y = sm_get_f32(r);
        v->flags = sm_get_u32(r);
        v->material = sm_get_u32(r);
        v->game_flags = sm_get_u32(r);
    }
    for (s32 i = 0; i < st->nlines; i++) {
        StageLine *l = &st->lines[i];
        l->v0 = (s32)sm_get_u32(r);
        l->nverts = (s32)sm_get_u32(r);
        l->kind = sm_get_u8(r);
        l->object = (s32)sm_get_u32(r);
        l->prev = (s32)sm_get_u32(r);
        l->next = (s32)sm_get_u32(r);
        l->lo = sm_get_f32(r);
        l->hi = sm_get_f32(r);
        if (l->v0 < 0 || l->nverts < 2 || l->v0 + l->nverts > st->nverts || l->object < 0 || l->object >= st->nobjects)
            r->bad = true;
    }
    for (s32 i = 0; i < st->nobjects; i++) {
        StageObject *o = &st->objects[i];
        o->offset.x = sm_get_f32(r);
        o->offset.y = sm_get_f32(r);
        o->vel.x = sm_get_f32(r);
        o->vel.y = sm_get_f32(r);
        o->binding = (s32)sm_get_u32(r);
        if (ext) {
            o->flags = sm_get_u32(r);
            for (int k = 0; k < 4; k++) o->lin[k] = sm_get_f32(r);
        }
    }
    for (s32 i = 0; i < st->npoints; i++) {
        StagePoint *p = &st->points[i];
        p->pos.x = sm_get_f32(r);
        p->pos.y = sm_get_f32(r);
        p->pos.z = sm_get_f32(r);
        p->kind = (s32)sm_get_u32(r);
        p->index = (s32)sm_get_u32(r);
        p->game_kind = (s32)sm_get_u32(r);
    }
    st->blast = get_rect(r);
    st->camera = get_rect(r);
    st->bounds = get_rect(r);
    return !r->bad;
}

void sm_stage_save(SmWriter *w, const Stage *st) { put_stage(w, st); }
bool sm_stage_load(SmReader *r, Stage *st)
{
    if (get_stage(r, st)) return true;
    free(st->verts);
    free(st->lines);
    free(st->objects);
    free(st->points);
    memset(st, 0, sizeof *st);
    return false;
}

static void put_clip(SmWriter *w, const Clip *c)
{
    sm_put_str(w, c->name);
    sm_put_f32(w, c->length);
    sm_put_f32(w, c->loop_start);
    sm_put_u8(w, c->loops);
    sm_put_u32(w, c->game_flags);
    sm_put_u16(w, c->ntracks);
    for (u16 i = 0; i < c->ntracks; i++) {
        const AnimTrack *t = &c->tracks[i];
        sm_put_u16(w, t->joint);
        // Bit 7 of the channel byte: a sampled track (its keys follow as f32s). Segment tracks keep
        // the version-1 bytes, so a match without sampled tracks hashes as before.
        sm_put_u8(w, (u8)(t->channel | (t->form == SM_TRACK_SAMPLED ? 0x80u : 0u)));
        sm_put_u16(w, t->nseg);
        if (t->form == SM_TRACK_SAMPLED) {
            u32 nv = (u32)t->nseg * (t->channel == SM_CH_ROT_Q ? 4u : 1u);
            if (nv) memcpy(put_reserve(w, (size_t)nv * 4), t->sample, (size_t)nv * 4);
            continue;
        }
        // Per segment: its seven f32s (t_from .. rate_target, contiguous) then the kind byte.
        u8 *p = put_reserve(w, (size_t)t->nseg * 29);
        for (u16 k = 0; k < t->nseg; k++, p += 29) {
            const AnimSeg *s = &t->seg[k];
            memcpy(p, &s->t_from, 28);
            p[28] = s->kind;
        }
    }
}

bool match_assets_save(const MatchAssets *a, u8 **bytes, size_t *len, char *err, size_t errlen)
{
    SmWriter w = { 0 };
    sm_put_u32(&w, ASSETS_MAGIC);
    sm_put_u32(&w, ASSETS_VERSION);
    u32 mask = 0;
    for (int g = 1; g < SM_GAME_COUNT; g++)
        if (a->games[g]) mask |= 1u << g;
    sm_put_u32(&w, mask);
    for (int g = 1; g < SM_GAME_COUNT; g++) {
        if (!a->games[g]) continue;
        sm_put_str(&w, a->games[g]->name);
        const DataArena *d = &a->data[g];
        sm_put_u32(&w, d->base);
        sm_put_u32(&w, d->used);
        sm_put_bytes(&w, d->mem, d->used);
        for (int k = 0; k < SM_GAME_WORDS; k++) sm_put_u32(&w, a->game_words[g][k]);
    }
    sm_put_u16(&w, a->stage_game);
    if (a->stage_game) put_stage(&w, &a->stage);
    sm_put_u32(&w, a->nclips);
    for (u32 i = 1; i < a->nclips; i++) put_clip(&w, a->clips[i]);
    sm_put_u32(&w, a->nscripts);
    for (u32 i = 1; i < a->nscripts; i++) {
        const Script *s = a->scripts[i];
        sm_put_str(&w, s->name);
        sm_put_u32(&w, s->nwords);
        if (s->nwords) memcpy(put_reserve(&w, (size_t)s->nwords * 4), s->words, (size_t)s->nwords * 4);
    }
    sm_put_u32(&w, a->nchars);
    for (u32 i = 0; i < a->nchars; i++) {
        const CharData *c = a->chars[i];
        const GameModule *g = c->game < SM_GAME_COUNT ? a->games[c->game] : NULL;
        if (!g || !g->char_save) {
            snprintf(err, errlen, "character %s: its game can't serialize characters", c->name ? c->name : "?");
            free(w.buf);
            return false;
        }
        sm_put_u16(&w, c->game);
        // Length-prefixed, so a reader can check the game consumed exactly its own bytes.
        size_t at = w.len;
        sm_put_u32(&w, 0);
        g->char_save(a, c, &w);
        u32 n = (u32)(w.len - at - 4);
        u8 b[4] = { (u8)n, (u8)(n >> 8), (u8)(n >> 16), (u8)(n >> 24) };
        memcpy(w.buf + at, b, 4);
    }
    // a split match's side B (sm_split.h): its stage and its stage game's words; nothing at all otherwise, so a
    // match that isn't split has the bytes (and the hash) it always had
    if (a->side_b && a->side_b->stage_game) {
        const MatchAssets *b = a->side_b;
        sm_put_u32(&w, 0x42444953u);   // "SIDB"
        sm_put_u16(&w, b->stage_game);
        for (int k = 0; k < SM_GAME_WORDS; k++) sm_put_u32(&w, b->game_words[b->stage_game][k]);
        put_stage(&w, &b->stage);
    }
    for (u32 k = 0; k < a->ncycle; k++) {   // a stage cycle's other stages (sm_cycle.h): nothing without one
        const MatchAssets *b = a->cycle[k];
        sm_put_u32(&w, 0x4C435943u);   // "CYCL"
        sm_put_u16(&w, b->stage_game);
        for (int j = 0; j < SM_GAME_WORDS; j++) sm_put_u32(&w, b->game_words[b->stage_game][j]);
        put_stage(&w, &b->stage);
    }
    *bytes = w.buf;
    *len = w.len;
    return true;
}

u64 match_assets_hash(const MatchAssets *a)
{
    u8 *b;
    size_t n;
    char err[128];
    if (!match_assets_save(a, &b, &n, err, sizeof err)) return 0;
    u64 h = match_assets_hash_bytes(b, n);
    free(b);
    return h;
}

u64 match_assets_hash_bytes(const u8 *bytes, size_t len) { return sm_hash64(bytes, len, 0x534D4D41ull); }
