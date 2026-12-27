// nightterm.c — see nightterm.h.
#include "nightterm.h"
#include "nightex.h"
#include "nightvar.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "mesh.h"
#include "netplay.h"
#include "sm_path.h"
#ifdef SM_GPU
#include "cssgpu.h"
#endif

// stb_truetype's declarations; the implementation is css/text.c's.
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include "css/stb_truetype.h"
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#define NT_W 960           // the text image's size (the screen is 4:3)
#define NT_H 720
#define NT_SW 384          // each silhouette's target
#define NT_SH 512
#define NT_MAXL 24
#define NT_HIST 16

// --- the settings ------------------------------------------------------------------------------------------------------------------------

static NtConfig s_cfg;
static bool s_cfg_init;

void nightterm_defaults(NtConfig *c)
{
    memset(c, 0, sizeof *c);
    c->cps = 38.0F, c->delay = 30;
    c->text[0] = 0.40F, c->text[1] = 0.95F, c->text[2] = 0.55F;
    c->accent[0] = 0.75F, c->accent[1] = 1.0F, c->accent[2] = 0.82F;
    c->scanlines = true, c->spin = 38.0F;
}

NtConfig *nightterm_config(void)
{
    if (!s_cfg_init) s_cfg_init = true, nightterm_defaults(&s_cfg);
    return &s_cfg;
}

// --- the conditions: the netplay snapshot and the room's results history ------------------------------------------------------------------

static struct {
    bool on, watching;
    s32 me, streams;
    NetplayStats st;
} N;

typedef struct Hist { bool used; u32 match; u8 winner, game; s16 kind; } Hist;
static struct { Hist h[NT_HIST]; u32 seed, last; bool have; } R;

static void record(const FSession *s)
{
    const FsState *st = &s->st;
    if (!R.have || R.seed != st->seed || st->match_count < R.last) memset(&R, 0, sizeof R), R.have = true, R.seed = st->seed;
    if (st->phase != SESSION_RESULTS || st->match_count == 0 || st->stats.winner >= SESSION_MAX_PLAYERS) return;
    const MatchSlot *sl = &st->desc.slot[st->stats.winner];
    Hist *h = &R.h[st->match_count % NT_HIST];
    if (!h->used || h->match != st->match_count || h->winner != st->stats.winner)
        SDL_Log("nightterm: room history: match %u won by P%d (game %d, fighter kind %d)", (unsigned)st->match_count, (int)st->stats.winner + 1, (int)sl->game, (int)sl->kind);
    h->used = true, h->match = st->match_count, h->winner = st->stats.winner, h->game = sl->game, h->kind = sl->kind;
    R.last = st->match_count;
}

void nightterm_frame(const FSession *s, const Netplay *np)
{
    N.on = np != NULL;
    if (np) N.watching = np->watching, N.me = np->me, N.streams = np->streams, N.st = np->st;
    if (s) record(s);
}

bool nightterm_netplay(void) { return N.on; }

bool nightterm_streak(const FSession *s, s32 *port, s32 *len)
{
    if (!s) return false;
    record(s);
    const u32 n = s->st.match_count;
    const Hist *c = &R.h[n % NT_HIST];
    s32 run = 0;
    if (c->used && c->match == n)
        for (u32 k = 0; k < NT_HIST && k <= n; k++) {
            const Hist *h = &R.h[(n - k) % NT_HIST];
            if (!h->used || h->match != n - k || h->winner != c->winner || h->game != c->game || h->kind != c->kind) break;
            run++;
        }
    if (port) *port = run ? c->winner : -1;
    if (len) *len = run;
    return run >= 3;
}

// --- the font ------------------------------------------------------------------------------------------------------------------------------

static struct {
    bool tried, ok;
    u8 *data;
    stbtt_fontinfo font;
    f32 adv_em;       // the advance in ems (the grid's cell)
    f32 asc_em;
    char name[128];
} F;

static u8 *read_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *b = n > 0 ? malloc((size_t)n) : NULL;
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) free(b), b = NULL;
    fclose(f);
    return b;
}

// A monospace face: the data folder's fonts/mono.ttf if the user put one there, else the system's; the UI's Rajdhani on the same grid as the last resort.
static bool font_init(void)
{
    if (F.tried) return F.ok;
    F.tried = true;
    char dp[1100], rp[1100];
    snprintf(dp, sizeof dp, "%s/fonts/mono.ttf", sm_data_dir());
    snprintf(rp, sizeof rp, "%s/fonts/Rajdhani-SemiBold.ttf", sm_data_dir());
    const char *const cand[] = { dp, "/System/Library/Fonts/Menlo.ttc", "/System/Library/Fonts/Monaco.ttf", "/System/Library/Fonts/Supplemental/Andale Mono.ttf",
                                 "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf", "/usr/share/fonts/TTF/DejaVuSansMono.ttf", rp };
    for (size_t i = 0; i < sizeof cand / sizeof cand[0]; i++) {
        F.data = read_file(cand[i]);
        if (F.data && stbtt_InitFont(&F.font, F.data, stbtt_GetFontOffsetForIndex(F.data, 0))) {
            const f32 em = stbtt_ScaleForMappingEmToPixels(&F.font, 1.0F);
            int adv, lsb, asc, desc, gap;
            stbtt_GetCodepointHMetrics(&F.font, 'M', &adv, &lsb);
            stbtt_GetFontVMetrics(&F.font, &asc, &desc, &gap);
            F.adv_em = (f32)adv * em, F.asc_em = (f32)asc * em;
            snprintf(F.name, sizeof F.name, "%s", cand[i]);
            F.ok = true;
            SDL_Log("nightterm: font %s (cell %.3f em)", cand[i], (double)F.adv_em);
            return true;
        }
        free(F.data), F.data = NULL;
    }
    SDL_Log("nightterm: no font found (the text stays off)");
    return false;
}

// --- the text image ------------------------------------------------------------------------------------------------------------------------

static u8 *s_px;   // NT_W x NT_H RGBA, black
static u32 s_key;  // a hash of what the image shows (it is uploaded only when this changes)
static void mix(u32 v) { s_key = (s_key ^ v) * 16777619u; }
static void mixs(const char *t) { for (; *t; t++) mix((unsigned char)*t); }

static void glyph(f32 x, f32 base, f32 px, const f32 col[3], int ch)
{
    const f32 sc = stbtt_ScaleForMappingEmToPixels(&F.font, px);
    int x0, y0, x1, y1;
    stbtt_GetCodepointBitmapBox(&F.font, ch, sc, sc, &x0, &y0, &x1, &y1);
    const int w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0 || w > 128 || h > 128) return;
    u8 bm[128 * 128];
    memset(bm, 0, (size_t)w * (size_t)h);
    stbtt_MakeCodepointBitmap(&F.font, bm, w, h, w, sc, sc, ch);
    const int ox = (int)floorf(x) + x0, oy = (int)floorf(base) + y0;
    for (int j = 0; j < h; j++) {
        const int yy = oy + j;
        if (yy < 0 || yy >= NT_H) continue;
        for (int i = 0; i < w; i++) {
            const int xx = ox + i;
            if (xx < 0 || xx >= NT_W) continue;
            const f32 a = (f32)bm[j * w + i] / 255.0F;
            u8 *d = s_px + ((size_t)yy * NT_W + (size_t)xx) * 4;
            for (int k = 0; k < 3; k++) {
                const u8 v = (u8)SDL_clamp(col[k] * a * 255.0F, 0.0F, 255.0F);
                if (v > d[k]) d[k] = v;
            }
            d[3] = 255;
        }
    }
}

// Characters of s at the grid, the first n of them (n < 0: all); returns the right edge.
static f32 put(f32 x, f32 base, f32 px, const f32 col[3], const char *s, s32 n)
{
    const f32 cell = F.adv_em * px;
    for (s32 i = 0; s[i] && (n < 0 || i < n); i++, x += cell)
        if (s[i] != ' ') glyph(x, base, px, col, (unsigned char)s[i]);
    return x;
}

static void block(f32 x, f32 y, f32 w, f32 h, const f32 col[3])
{
    for (int j = (int)y; j < (int)(y + h); j++)
        for (int i = (int)x; i < (int)(x + w); i++) {
            if (i < 0 || i >= NT_W || j < 0 || j >= NT_H) continue;
            u8 *d = s_px + ((size_t)j * NT_W + (size_t)i) * 4;
            d[0] = (u8)(col[0] * 255.0F), d[1] = (u8)(col[1] * 255.0F), d[2] = (u8)(col[2] * 255.0F), d[3] = 255;
        }
}

// --- what is on the screen -----------------------------------------------------------------------------------------------------------------

typedef struct Row {
    s32 port, game, kind, costume;
    char label[24];
    bool self, cpu, has_ping, local;   // local: this machine's own counters belong to this row
    f32 ping, score, ahead;
    u64 rb, rbf, maxd;
} Row;

static struct {
    bool showing;
    s32 var;
    u32 match, seed;
    Row row[SESSION_MAX_PLAYERS];
    s32 nrow;
    bool fake;
    s32 streak_port, streak_len;
    MeshTarget *tgt[SESSION_MAX_PLAYERS];
    s32 shown[SESSION_MAX_PLAYERS];   // the row index each target holds (-1 none)
    MeshImage *img;
    u32 img_key;
    bool img_ok;
    u32 logged_match;
    s32 vis[SESSION_MAX_PLAYERS];     // 1: this row's silhouette is drawn this frame
    f32 sil_rect[SESSION_MAX_PLAYERS][4];   // canvas pixels
} D;

static int cmp_row(const void *a, const void *b)
{
    const Row *x = a, *y = b;
    if (x->score != y->score) return x->score < y->score ? -1 : 1;
    return x->port - y->port;
}

// The rows of the networking list (ordered): this machine's view. A player's ping is the round trip to its stream's peer; this machine's own row
// takes the mean of the others' (the link it sits behind), and carries the session's counters (rollbacks and the like are per machine, not per
// player: nothing in the protocol shares them). A CPU or a player without a stream: last, no numbers. Outside netplay (the studio, a forced
// screen): made-up numbers, so the look can be judged.
static void build_rows(const FSession *s)
{
    D.nrow = 0;
    D.fake = !N.on;
    f32 sum = 0.0F;
    s32 cnt = 0;
    if (N.on)
        for (s32 d = 0; d < N.streams && d < NET_MAX_STREAMS; d++)
            if (d != N.me && N.st.ping_ms[d] > 0.0F) sum += N.st.ping_ms[d], cnt++;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) {
        const MatchSlot *sl = &s->st.desc.slot[p];
        if (!sl->active) continue;
        Row *r = &D.row[D.nrow++];
        memset(r, 0, sizeof *r);
        r->port = p, r->game = sl->game, r->kind = sl->kind, r->costume = sl->costume < 0 ? 0 : sl->costume;
        snprintf(r->label, sizeof r->label, "%s", s->content ? session_slot_label(s->content, sl) : "?");
        r->cpu = mslot_cpu(sl);
        if (D.fake) {
            const u32 h = s->st.seed * 2654435761u + (u32)p * 40503u;
            r->self = p == 0, r->has_ping = true, r->ping = 18.0F + (f32)((h >> 8) % 90u) * 0.5F, r->local = p == 0;
            r->rb = 40u + (h >> 4) % 90u, r->rbf = r->rb * 4u, r->maxd = 3u + (h >> 12) % 5u, r->ahead = 0.5F;
            if (r->self) r->ping = 0.0F;
        } else if (N.watching || p >= N.streams) {
            r->has_ping = false;
        } else if (p == N.me) {
            r->self = true, r->local = true, r->has_ping = cnt > 0, r->ping = cnt ? sum / (f32)cnt : 0.0F;
            r->rb = N.st.rollbacks, r->rbf = N.st.resim_ticks, r->maxd = N.st.max_depth, r->ahead = N.st.frames_ahead;
        } else {
            r->has_ping = N.st.ping_ms[p] > 0.0F, r->ping = N.st.ping_ms[p];
        }
        r->score = r->cpu || (!r->has_ping && !r->self) ? 1e9F : r->ping;
    }
    if (D.fake) {   // (the made-up self is the mean of the others', as the real one)
        f32 m = 0.0F;
        s32 k = 0;
        for (s32 i = 0; i < D.nrow; i++)
            if (!D.row[i].self && D.row[i].has_ping) m += D.row[i].ping, k++;
        for (s32 i = 0; i < D.nrow; i++)
            if (D.row[i].self) D.row[i].ping = k ? m / (f32)k : 0.0F, D.row[i].has_ping = k > 0, D.row[i].score = D.row[i].ping;
    }
    qsort(D.row, (size_t)D.nrow, sizeof D.row[0], cmp_row);
}

// --- the scripts -----------------------------------------------------------------------------------------------------------------------------

typedef struct Line { char t[160]; f32 px, x, base; const f32 *col; u32 t0; bool typed; } Line;

static s32 typed_chars(const NtConfig *c, u32 now, u32 t0) { return now <= t0 ? 0 : (s32)((f32)(now - t0) * c->cps / 60.0F); }
static u32 type_ticks(const NtConfig *c, s32 n) { return (u32)ceilf((f32)n * 60.0F / (c->cps > 1.0F ? c->cps : 1.0F)); }

static const f32 kDim[3] = { 0.22F, 0.5F, 0.3F }, kWhite[3] = { 0.95F, 1.0F, 0.97F };

// Draws the lines that have started by tick `now` (results ticks): a typed line's characters so far, a block cursor at the typing's edge while it
// types, then blinking at (curx, cury) from cur_t0 on.
static void draw_lines(const NtConfig *c, const Line *L, s32 n, u32 now, f32 curx, f32 cury, f32 curpx, u32 cur_t0)
{
    bool typing = false;
    for (s32 i = 0; i < n; i++) {
        if (now < L[i].t0) continue;
        const s32 k = L[i].typed ? typed_chars(c, now, L[i].t0) : -1;
        const bool open = L[i].typed && k < (s32)strlen(L[i].t);
        mix((u32)k), mixs(L[i].t);
        const f32 e = put(L[i].x, L[i].base, L[i].px, L[i].col, L[i].t, k);
        if (open) {
            typing = true;
            block(e, L[i].base - L[i].px * 0.78F, F.adv_em * L[i].px * 0.92F, L[i].px * 0.95F, c->text);
        }
    }
    if (!typing && now >= cur_t0 && ((now - cur_t0) / 30u) % 2u == 0u) {
        block(curx, cury - curpx * 0.78F, F.adv_em * curpx * 0.92F, curpx * 0.95F, c->text);
        mix(7u);
    }
    mix(typing ? 3u : 5u);
}

// The netstats screen at results tick `now`: fills the image; vis / sil_rect for the silhouettes.
static void netstats_scene(const FSession *s, const NtConfig *c, u32 now)
{
    Line L[NT_MAXL];
    s32 n = 0;
    const u32 t0 = (u32)c->delay;
    const char *prompt = "$ cat match_results";
    const s32 pl = (s32)strlen(prompt);
    const u32 tp = t0 + type_ticks(c, pl);
    memset(L, 0, sizeof L);
    snprintf(L[n].t, sizeof L[n].t, "%s", prompt), L[n].px = 30.0F, L[n].x = 60.0F, L[n].base = 92.0F, L[n].col = c->text, L[n].t0 = t0, L[n].typed = true, n++;
    snprintf(L[n].t, sizeof L[n].t, "%s", D.fake ? "# not netplay: sample numbers, for the look" : N.watching ? "# spectating: no stream, no numbers" : "# this machine's view: ping is the round trip to each player; ranked, best first");
    L[n].px = 13.0F, L[n].x = 60.0F, L[n].base = 132.0F, L[n].col = kDim, L[n].t0 = tp + 8u, n++;
    const f32 pitch = SDL_min(190.0F, 470.0F / (f32)(D.nrow > 0 ? D.nrow : 1));
    const f32 y0 = 176.0F;
    u32 last = tp + 8u;
    for (s32 i = 0; i < D.nrow && n + 2 < NT_MAXL; i++) {
        const Row *r = &D.row[i];
        const u32 at = tp + 22u + (u32)i * 16u;
        last = at;
        const f32 top = y0 + pitch * (f32)i;
        const f32 *col = i == 0 ? kWhite : c->text;
        snprintf(L[n].t, sizeof L[n].t, "%s#%d  P%d %s%s", i == 0 ? "> " : "  ", (int)i + 1, (int)r->port + 1, r->label, r->cpu ? "  [cpu]" : r->self ? "  [you]" : "");
        L[n].px = 34.0F, L[n].x = 60.0F, L[n].base = top + pitch * 0.42F, L[n].col = col, L[n].t0 = at, n++;
        char pg[16], rb[16], rf[16], md[16], ah[16];
        if (r->has_ping) snprintf(pg, sizeof pg, "%.1fms", (double)r->ping); else snprintf(pg, sizeof pg, "--");
        if (r->local) snprintf(rb, sizeof rb, "%llu", (unsigned long long)r->rb), snprintf(rf, sizeof rf, "%llu", (unsigned long long)r->rbf),
            snprintf(md, sizeof md, "%llu", (unsigned long long)r->maxd), snprintf(ah, sizeof ah, "%+.1f", (double)r->ahead);
        else snprintf(rb, sizeof rb, "--"), snprintf(rf, sizeof rf, "--"), snprintf(md, sizeof md, "--"), snprintf(ah, sizeof ah, "--");
        snprintf(L[n].t, sizeof L[n].t, "    ping %-8s rb %-5s rb-frames %-6s depth %-3s ahead %s", pg, rb, rf, md, ah);
        L[n].px = 15.0F, L[n].x = 60.0F, L[n].base = top + pitch * 0.42F + 28.0F, L[n].col = i == 0 ? kWhite : kDim, L[n].t0 = at, n++;
        // the silhouette, to the right
        const f32 sh = pitch * 1.2F, sw = sh * (f32)NT_SW / (f32)NT_SH;
        D.vis[i] = now >= at ? 1 : 0;
        D.sil_rect[i][0] = 850.0F - 0.5F * sw, D.sil_rect[i][1] = top + 0.5F * (pitch - sh), D.sil_rect[i][2] = sw, D.sil_rect[i][3] = sh;
    }
    const u32 te = last + 24u;
    const f32 fy = y0 + pitch * (f32)D.nrow + 40.0F;
    snprintf(L[n].t, sizeof L[n].t, "$ "), L[n].px = 30.0F, L[n].x = 60.0F, L[n].base = SDL_min(fy, 690.0F), L[n].col = c->text, L[n].t0 = te, n++;
    draw_lines(c, L, n, now, 60.0F + F.adv_em * 30.0F * 2.0F, SDL_min(fy, 690.0F), 30.0F, te);
}

static void streak_scene(const FSession *s, const NtConfig *c, u32 now)
{
    (void)s;
    Line L[4];
    s32 n = 0;
    const u32 t0 = (u32)c->delay;
    const char *prompt = "$ cat ~/.config/smashengine/consecutive_wins_for_johns_threshold";
    const u32 tp = t0 + type_ticks(c, (s32)strlen(prompt));
    memset(L, 0, sizeof L);
    snprintf(L[n].t, sizeof L[n].t, "%s", prompt), L[n].px = 15.0F, L[n].x = 48.0F, L[n].base = 330.0F, L[n].col = c->text, L[n].t0 = t0, L[n].typed = true, n++;
    snprintf(L[n].t, sizeof L[n].t, "3"), L[n].px = 15.0F, L[n].x = 48.0F, L[n].base = 356.0F, L[n].col = kWhite, L[n].t0 = tp + 24u, n++;
    snprintf(L[n].t, sizeof L[n].t, "$ "), L[n].px = 15.0F, L[n].x = 48.0F, L[n].base = 382.0F, L[n].col = c->text, L[n].t0 = tp + 46u, n++;
    draw_lines(c, L, n, now, 48.0F + F.adv_em * 15.0F * 2.0F, 382.0F, 15.0F, tp + 46u);
    for (s32 i = 0; i < D.nrow; i++) D.vis[i] = 0;
    for (s32 i = 0; i < D.nrow; i++)
        if (D.row[i].port == D.streak_port) {
            D.vis[i] = now >= tp + 24u ? 1 : 0;
            D.sil_rect[i][0] = 700.0F, D.sil_rect[i][1] = 180.0F, D.sil_rect[i][2] = 225.0F, D.sil_rect[i][3] = 300.0F;
            char cap[48];
            snprintf(cap, sizeof cap, "P%d %s", (int)D.row[i].port + 1, D.row[i].label);
            if (D.vis[i]) mixs(cap), put(812.0F - 0.5F * F.adv_em * 18.0F * (f32)strlen(cap), 510.0F, 18.0F, kDim, cap, -1);
        }
}

// --- pre-frame: the silhouettes and the text image -----------------------------------------------------------------------------------------

static bool want(const FSession *s)
{
    if (!s || s->st.phase != SESSION_RESULTS || !session_night(&s->st)) return false;
    const s32 v = nightvar_pick(s);
    D.var = v;
    return v == NV_NETSTATS || v == NV_STREAK;
}

void nightterm_pre_frame(Models *m, const FSession *s)
{
    D.showing = false;
    if (!m || !want(s) || !font_init()) return;
    const NtConfig *c = nightterm_config();
    const u32 now = s->st.timer;
    if (D.match != s->st.match_count || D.seed != s->st.seed) {
        D.match = s->st.match_count, D.seed = s->st.seed;
        for (s32 i = 0; i < SESSION_MAX_PLAYERS; i++) D.shown[i] = -1;
        D.img_key = 0;
    }
    build_rows(s);
    if (D.var == NV_STREAK) {
        s32 p, len;
        const bool real = nightterm_streak(s, &p, &len);
        if (!real) p = s->st.stats.winner < SESSION_MAX_PLAYERS ? (s32)s->st.stats.winner : D.nrow ? D.row[0].port : 0, len = 0;
        D.streak_port = p, D.streak_len = len;
    }
    if (!s_px) s_px = malloc((size_t)NT_W * NT_H * 4);
    if (!s_px) return;
    memset(s_px, 0, (size_t)NT_W * NT_H * 4);
    for (s32 i = 0; i < SESSION_MAX_PLAYERS; i++) D.vis[i] = 0;
    s_key = 2166136261u;
    if (D.var == NV_NETSTATS) netstats_scene(s, c, now);
    else streak_scene(s, c, now);
    // the image: re-uploaded only when what it shows changed (the scripts' hash)
    if (!D.img || s_key != D.img_key) {
        D.img = mesh_image_update(D.img, s_px, NT_W, NT_H);
        D.img_key = s_key;
    }
    if (!D.img) return;
    // the silhouettes: each visible row's fighter, turning (the yaw from the results tick: a pure function of the synced clock)
    for (s32 i = 0; i < D.nrow; i++) {
        if (!D.vis[i]) continue;
        if (!D.tgt[i]) D.tgt[i] = mesh_target_create(NT_SW, NT_SH);
        if (!D.tgt[i]) return;
        const Row *r = &D.row[i];
        mesh_target_begin(D.tgt[i], 1.0F, 1.0F, 1.0F);
        const bool ok = models_draw_silhouette(m, r->game, r->kind, r->costume, (f32)now * c->spin / 60.0F + 55.0F * (f32)r->port, (f32)NT_SW, (f32)NT_SH);
        mesh_target_end(D.tgt[i]);
        D.shown[i] = ok ? 1 : 0;
        if (!ok) D.vis[i] = 0;
    }
    D.showing = true;
    if (D.logged_match != s->st.match_count + 1u) {
        D.logged_match = s->st.match_count + 1u;
        if (D.var == NV_NETSTATS) {
            SDL_Log("nightterm: netstats (%s): %d rows, ranked by round trip", D.fake ? "sample numbers, not netplay" : "netplay", (int)D.nrow);
            for (s32 i = 0; i < D.nrow; i++)
                SDL_Log("nightterm:   #%d P%d %s ping %s%.1f ms%s rb %llu rbf %llu depth %llu ahead %+.1f", (int)i + 1, (int)D.row[i].port + 1, D.row[i].label,
                        D.row[i].has_ping ? "" : "(none) ", (double)D.row[i].ping, D.row[i].self ? " (this machine)" : "", (unsigned long long)D.row[i].rb,
                        (unsigned long long)D.row[i].rbf, (unsigned long long)D.row[i].maxd, (double)D.row[i].ahead);
        } else {
            SDL_Log("nightterm: streak: P%d, %d in a row%s", (int)D.streak_port + 1, (int)D.streak_len, D.streak_len >= 3 ? "" : " (forced: no streak)");
        }
    }
}

bool nightterm_showing(void) { return D.showing; }

// --- the composite -------------------------------------------------------------------------------------------------------------------------

#ifdef SM_GPU
static const char *const kBlitGLSL =
    "#ifdef VERTEX\n"
    "uniform vec4 u_a;\n"
    "uniform vec4 u_b;\n"
    "uniform vec4 u_p;\n"
    "out vec2 v_uv;\n"
    "void main() {\n"
    "  int i = gl_VertexID == 0 || gl_VertexID == 3 ? 0 : gl_VertexID == 1 ? 1 : gl_VertexID == 2 || gl_VertexID == 4 ? 2 : 3;\n"
    "  vec2 p = i == 0 ? u_a.xy : i == 1 ? u_a.zw : i == 2 ? u_b.xy : u_b.zw;\n"
    "  float v = i >= 2 ? 0.0 : 1.0;\n"
    "  v_uv = vec2(i == 1 || i == 2 ? 1.0 : 0.0, u_p.y > 0.5 ? 1.0 - v : v);\n"
    "  gl_Position = vec4(p, 0.0, 1.0);\n"
    "}\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_col;\n"
    "uniform vec4 u_p;\n"
    "uniform vec4 u_c;\n"
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    "  vec4 t = texture(u_col, v_uv);\n"
    "  float scan = u_p.z > 0.5 ? 1.0 - 0.30 * step(0.5, fract(gl_FragCoord.y * 0.25)) : 1.0;\n"
    "  vec3 c;\n"
    "  if (u_p.x < 0.5) c = t.rgb;\n"
    "  else {\n"
    "    float m = smoothstep(0.04, 0.96, 1.0 - t.r);\n"
    "    float g = 0.70 + 0.30 * (1.0 - v_uv.y);\n"
    "    c = u_c.rgb * g * m;\n"
    "  }\n"
    "  o = vec4(c * scan, 1.0);\n"
    "}\n"
    "#endif\n";

static struct { bool tried, ready; CgProg prog; } G;

static bool gpu_init(void)
{
    if (G.ready) return true;
    if (G.tried) return false;
    G.tried = true;
    if (!cg_dev() || !cg_init() || !cg_compile(&G.prog, kBlitGLSL, false, NULL, "night terminal")) {
        SDL_Log("nightterm: the blit didn't build");
        return false;
    }
    cg_warm(&G.prog, CG_OPAQUE, gfx_gpu_screen_format(cg_dev()), SDL_GPU_TEXTUREFORMAT_INVALID);
    cg_warm(&G.prog, CG_OPAQUE, cg_fmt(GFX_FMT_RGBA8), SDL_GPU_TEXTUREFORMAT_INVALID);
    G.ready = true;
    return true;
}

// A rectangle of the canvas (pixels) drawn with texture `tex`: mode 0 the text image, 1 a silhouette's mask.
static void quad(const UiCmd *c, const f32 xform[4], SDL_GPUGraphicsPipeline *pl, SDL_GPUTexture *tex, const f32 r[4], f32 mode, f32 flip)
{
    const NtConfig *cf = nightterm_config();
    const f32 ux0 = c->x + c->w * r[0] / (f32)NT_W, ux1 = c->x + c->w * (r[0] + r[2]) / (f32)NT_W;
    const f32 uy0 = c->y + c->h * r[1] / (f32)NT_H, uy1 = c->y + c->h * (r[1] + r[3]) / (f32)NT_H;
    const f32 x0 = ux0 * xform[0] + xform[2], x1 = ux1 * xform[0] + xform[2], y0 = uy0 * xform[1] + xform[3], y1 = uy1 * xform[1] + xform[3];
    const f32 qa[4] = { x0, y0, x1, y0 }, qb[4] = { x1, y1, x0, y1 };
    const f32 p[4] = { mode, flip, cf->scanlines ? 1.0F : 0.0F, 0.0F }, col[4] = { cf->accent[0], cf->accent[1], cf->accent[2], 1.0F };
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    cg_set(&u, &G.prog, "u_a", qa, 16), cg_set(&u, &G.prog, "u_b", qb, 16), cg_set(&u, &G.prog, "u_p", p, 16), cg_set(&u, &G.prog, "u_c", col, 16);
    CgTex t[1] = { { "u_col", tex, true, false } };
    cg_draw(&G.prog, pl, &u, t, 1, NULL, 6);
}
#endif

void nightterm_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h)
{
    (void)fb_w, (void)fb_h;
#ifdef SM_GPU
    if (!D.showing || !D.img || !gpu_init()) return;
    GfxDevice *dev = cg_dev();
    SDL_GPUTextureFormat cf, df;
    if (!dev || !gfx_gpu_pass_formats(dev, &cf, &df)) return;
    SDL_GPUGraphicsPipeline *pl = cg_pipeline(&G.prog, CG_OPAQUE, cf, df, false);
    const f32 full[4] = { 0, 0, (f32)NT_W, (f32)NT_H };
    quad(c, xform, pl, (SDL_GPUTexture *)mesh_image_native(D.img), full, 0.0F, 1.0F);
    for (s32 i = 0; i < D.nrow; i++)
        if (D.vis[i] && D.tgt[i]) quad(c, xform, pl, (SDL_GPUTexture *)mesh_target_native(D.tgt[i]), D.sil_rect[i], 1.0F, 0.0F);
#else
    (void)c, (void)xform;
#endif
}

void nightterm_shutdown(void)
{
    for (s32 i = 0; i < SESSION_MAX_PLAYERS; i++) mesh_target_destroy(D.tgt[i]);
    mesh_image_destroy(D.img);
    free(s_px);
    s_px = NULL;
    memset(&D, 0, sizeof D);
    free(F.data);
    memset(&F, 0, sizeof F);
#ifdef SM_GPU
    if (G.ready) cg_destroy(&G.prog);
    memset(&G, 0, sizeof G);
#endif
}
