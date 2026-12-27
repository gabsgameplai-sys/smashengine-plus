// victoryx.c — see victoryx.h. The shared part (the lists, the script walk, the extraction and its index) and the SSB64
// and Melee collectors; Brawl's, Smash 4's and Ultimate's are in victoryx_<game>.c.
#include "victoryx.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "fsession.h"
#include "gamedata.h"
#include "gen/ssb64_victory.h"
#include "manifest.h"
#include "melee_dat.h"
#include "melee_fighters.h"
#include "melee_game.h"
#include "melee_script.h"
#include "melee_sound.h"
#include "selpicksx.h"
#include "sm_cache.h"
#include "sm_lock.h"
#include "sm_path.h"
#include "sm_script.h"
#include "victory.h"

const char *const kVicMotions[] = { "selected", "win1", "win2", "win3", "win4", "appeal_hi", "appeal_s", "appeal_lw" };
const u32 kVicNMotions = sizeof kVicMotions / sizeof kVicMotions[0];

// --- the lists -------------------------------------------------------------------------------------------------------

void vic_list_free(VicList *l)
{
    free(l->ev);
    memset(l, 0, sizeof *l);
}

VicEv *vic_list_add(VicList *l, const char *motion, f32 frame)
{
    if (l->n == l->cap) {
        u32 cap = l->cap ? l->cap * 2 : 64;
        VicEv *e = realloc(l->ev, sizeof *e * cap);
        if (!e) return NULL;
        l->ev = e, l->cap = cap;
    }
    VicEv *e = &l->ev[l->n++];
    memset(e, 0, sizeof *e);
    snprintf(e->motion, sizeof e->motion, "%s", motion);
    e->frame = frame < 0.0F ? 0.0F : frame;
    e->gain = 1.0F;
    return e;
}

void vic_list_mark(VicList *l, const char *motion)
{
    for (u32 i = 0; i < l->n; i++)
        if (!strcmp(l->ev[i].motion, motion)) return;
    vic_list_add(l, motion, 0.0F);
}

// --- the script walk -------------------------------------------------------------------------------------------------

static f32 fbits(u32 w)
{
    f32 f;
    memcpy(&f, &w, sizeof f);
    return f;
}

void vic_walk(const Script *s, f32 max_frame, VicOpFn fn, void *user)
{
    if (!s || !s->words) return;
    u32 pc = 0, ret[8], lpc[8];
    s32 sp = 0, lsp = 0, lcount[8];
    f32 frame = 0.0F;
    for (u32 guard = 0; guard < 200000 && pc < s->nwords && frame <= max_frame; guard++) {
        u32 h = s->words[pc], op = SM_SCRIPT_OP(h), n = SM_SCRIPT_NARGS(h);
        if (pc + 1 + n > s->nwords) break;
        const u32 *a = &s->words[pc + 1];
        u32 next = pc + 1 + n;
        switch (op) {
        case SOP_END: return;
        case SOP_WAIT_REL: if (n) frame += fbits(a[0]); break;
        case SOP_WAIT_ABS: if (n && fbits(a[0]) > frame) frame = fbits(a[0]); break;
        case SOP_WAIT_LOOP: return;   // (the motion's end: a victory pose plays once)
        case SOP_YIELD: frame += 1.0F; break;
        case SOP_LOOP_BEGIN:
            if (lsp < 8) lpc[lsp] = next, lcount[lsp] = n ? (s32)a[0] : 0, lsp++;
            break;
        case SOP_LOOP_END:
            if (lsp && (lcount[lsp - 1] == 0 || --lcount[lsp - 1] > 0)) next = lpc[lsp - 1];   // (0: forever, to max_frame)
            else if (lsp) lsp--;
            break;
        case SOP_LOOP_BREAK:
            if (lsp) lsp--;
            if (n) next = a[0];
            break;
        case SOP_CALL:
            if (sp < 8) ret[sp++] = next;
            if (n) next = a[0];
            break;
        case SOP_RETURN:
            if (!sp) return;
            next = ret[--sp];
            break;
        case SOP_GOTO:
            if (n) next = a[0];
            break;
        case SOP_IF_EXEC:   // the thread executes (not fast-forwarding): the plain guard falls through, the negated one jumps
            if (n > 1 && (a[1] & 1)) next = a[0];
            break;
        case SOP_GAME:
            if (n && fn) {
                u32 r = fn(user, frame, a, n);
                if (r == SM_SOP_STOP) return;
                if (r != SM_SOP_NEXT) next = r;
            }
            break;
        default: break;   // flags, locals, SOP_EXEC_AT, SOP_IF_LOCAL (falls through)
        }
        if (next <= pc && frame > max_frame) return;
        pc = next;
    }
}

// --- SSB64 (gen/ssb64_victory.h: the decomp's demo motion scripts) --------------------------------------------------

// ref: ssb64 src/mn/mnplayers/mnplayersvs.c:mnPlayersVSGetStatusSelected (as ssb64_model.c ssb64_css_selected_demo)
static s32 ssb64_selected_demo(s32 kind)
{
    switch (kind) {
    case 1: case 3: return 4;
    case 2: case 4: case 5: case 7: return 1;
    case 6: case 10: case 11: return 2;
    case 0: case 8: return 3;
    default: return 1;
    }
}

s32 vic_collect_ssb64(s32 kind, const char *fid, VicList *out, FILE *log)
{
    (void)fid, (void)log;
    if (kind < 0 || kind >= 12) return -1;   // (the twelve: the others have no demo motions of their own)
    s32 found = 0;
    for (u32 m = 0; m < 5; m++) {   // selected, win1..win4
        const s32 demo = m == 0 ? ssb64_selected_demo(kind) : (s32)m;
        for (u32 i = 0; i < SSB64_VIC_NEV; i++) {
            const Ssb64VicEv *v = &kSsb64VicEv[i];
            if (v->kind != kind || v->demo != demo) continue;
            if (v->op == 2 || v->op == 3) continue;   // (a loop sound, a random smash voice: none in the demo motions)
            VicEv *e = vic_list_add(out, kVicMotions[m], (f32)v->frame);
            if (!e) return found;
            e->nalt = 1;
            e->voice = v->op == 1 || v->fgm >= SSB64_VIC_VOICE0;
            snprintf(e->alt[0], VIC_NAME, "fgm_%u", (unsigned)v->fgm);
        }
        vic_list_mark(out, kVicMotions[m]);
        found++;
    }
    return found;
}

// --- Melee: the demo motions of ftData.x14 (Pl<Xx>.dat) --------------------------------------------------------------

typedef struct MeleeWalk {
    VicList *out;
    const char *motion;
    const DataArena *a;
    DataAddr smash;   // FtSFX.smash (an FtSFXArr), 0 none
} MeleeWalk;

static void dat_free(MeleeDat *d)
{
    for (u32 i = 0; i < d->nroots; i++) free(d->root_names[i]);
    free(d->root_names);
    free(d->roots);
    memset(d, 0, sizeof *d);
}

static bool arena_has(const DataArena *a, DataAddr v, u32 n) { return v >= a->base && v + n <= a->base + a->used; }

static u32 melee_op(void *user, f32 frame, const u32 *args, u32 nargs)
{
    MeleeWalk *w = user;
    if (nargs < 2 || args[0] != MELEE_SOP_COSMETIC) return SM_SOP_NEXT;
    const u32 *r = args + 1;   // the command's raw words
    const u32 nr = nargs - 1, op = r[0] >> 26;
    VicEv *e = NULL;
    switch (op) {
    case 0x11:     // ref: ftAction_80071B50: behaviour (bits 18..25) 0-6 play (2: the voice track), 10-15 key off
    case 0x27: {   // ref: ftAction_80072320: a sound object
        if (nr < 3) break;
        u32 beh = (r[0] >> 18) & 0xFF;
        if (op == 0x11 && beh > 6) break;
        s32 id = (s32)r[1];
        if (id < 0 || id >= MELEE_SFX_NONE) break;
        e = vic_list_add(w->out, w->motion, frame);
        if (!e) break;
        e->nalt = 1;
        snprintf(e->alt[0], VIC_NAME, "sfx_%d", (int)id);
        e->voice = op == 0x11 && beh == 2;
        if (op == 0x11) e->gain = (f32)((r[2] >> 8) & 0xFF) / 127.0F;
        break;
    }
    case 0x26: {   // ref: ftAction_80071FC8: one of up to six ids, HSD_Randi(range)
        if (nr < 7) break;
        u32 range = r[0] & 0x3F;
        if (!range) break;
        e = vic_list_add(w->out, w->motion, frame);
        if (!e) break;
        for (u32 k = 0; k < range && k < 6 && e->nalt < VIC_ALTS; k++)
            if ((s32)r[1 + k] >= 0 && (s32)r[1 + k] < MELEE_SFX_NONE) snprintf(e->alt[e->nalt++], VIC_NAME, "sfx_%d", (int)r[1 + k]);
        e->gain = (f32)((r[0] >> 18) & 0xFF) / 127.0F;
        break;
    }
    case 0x12: {   // ref: ftAction_80071CCC: a random smash voice (FtSFX.smash: count, ids)
        if (!w->smash || !arena_has(w->a, w->smash, 8)) break;
        const u8 *p = data_ptr(w->a, w->smash);
        s32 cnt = be_s32(p);
        DataAddr ids = be_u32(p + 4);
        if (cnt <= 0 || !arena_has(w->a, ids, 4u * (u32)cnt)) break;
        e = vic_list_add(w->out, w->motion, frame);
        if (!e) break;
        e->voice = 1;
        for (s32 k = 0; k < cnt && e->nalt < VIC_ALTS; k++) snprintf(e->alt[e->nalt++], VIC_NAME, "sfx_%d", (int)be_s32(data_ptr(w->a, ids + 4u * (u32)k)));
        break;
    }
    default: break;   // (0x36 / 0x37 footsteps and landings: the floor's; none on a select screen)
    }
    if (e) {
        e->gain = e->gain < 0.0F ? 0.0F : e->gain > 1.0F ? 1.0F : e->gain;
        if (!e->nalt) w->out->n--;
    }
    return SM_SOP_NEXT;
}

s32 vic_collect_melee(s32 kind, const char *fid, VicList *out, FILE *log)
{
    (void)fid;
    if (kind < 0 || kind >= (s32)(sizeof kMeleeFighters / sizeof kMeleeFighters[0])) return -1;
    u32 size = 0;
    u8 *buf = melee_read_file(kMeleeFighters[kind].file, &size);
    if (!buf) return -1;
    DataArena a;
    data_arena_init(&a, size + 64);
    MeleeDat d;
    s32 found = -1;
    if (melee_dat_load(&a, buf, size, &d)) {
        DataAddr fd = melee_dat_root(&d, kMeleeFighters[kind].root);
        if (fd && arena_has(&a, fd, 0x50)) {
            found = 0;
            const u8 *fp = data_ptr(&a, fd);
            DataAddr tab = be_u32(fp + 0x14), sfx = be_u32(fp + 0x4C);
            MeleeWalk w = { out, NULL, &a, sfx && arena_has(&a, sfx, 4) ? be_u32(data_ptr(&a, sfx)) : 0 };
            // MELEE_DEMO_* (melee_model.h): 0 win1, 2 win2, 5 win3, 7 selected (ftData.x14's rows, ref: ftdemo.c)
            static const struct { s32 row; const char *motion; } kRows[] = { { 7, "selected" }, { 0, "win1" }, { 2, "win2" }, { 5, "win3" } };
            for (u32 i = 0; tab && i < sizeof kRows / sizeof kRows[0]; i++) {
                DataAddr e = tab + (u32)kRows[i].row * 0x18;
                if (!arena_has(&a, e, 0x18) || !be_u32(data_ptr(&a, e)) || !be_u32(data_ptr(&a, e + 8))) continue;   // (no such motion)
                DataAddr sc = be_u32(data_ptr(&a, e + 0xC));
                MeleeScriptDiag diag;
                memset(&diag, 0, sizeof diag);
                const Script *s = sc && arena_has(&a, sc, 4) ? melee_script_translate(&a, sc, kRows[i].motion, &diag) : NULL;
                w.motion = kRows[i].motion;
                vic_walk(s, 900.0F, melee_op, &w);
                if (s) melee_script_free(s);
                vic_list_mark(out, kRows[i].motion);
                found++;
            }
        } else if (log) fprintf(log, "victory: melee %s: no %s\n", kMeleeFighters[kind].file, kMeleeFighters[kind].root);
        dat_free(&d);
    }
    data_arena_free(&a);
    free(buf);
    return found;
}

// --- the extraction --------------------------------------------------------------------------------------------------

VicCollect victoryx_collector(s32 game)
{
    switch (game) {
    case MGAME_SSB64: return vic_collect_ssb64;
    case MGAME_MELEE: return vic_collect_melee;
    case MGAME_BRAWL: return vic_collect_brawl;
    case MGAME_SM4SH: return vic_collect_sm4sh;
    case MGAME_ULTIMATE: return vic_collect_ult;
    default: return NULL;
    }
}

VicCollectCostumes victoryx_costume_collector(s32 game)
{
    switch (game) {
    case MGAME_SM4SH: return vic_collect_sm4sh_costumes;
    case MGAME_ULTIMATE: return vic_collect_ult_costumes;
    default: return NULL;
    }
}

u32 vic_sum_pcm(const s16 *data, u32 samples)
{
    u32 h = 2166136261u;
    for (u32 i = 0; data && i < samples; i++) h = (h ^ (u16)data[i]) * 16777619u;
    return h ? h : 1u;
}

bool victoryx_dir(s32 game, char *out, size_t n)
{
    if (game < 0 || game >= MGAME_COUNT) return false;
    char rel[96];
    snprintf(rel, sizeof rel, "%s/sysaudio/victory", kManifestGameKeys[game]);
    return sm_cache_path(out, n, rel) != NULL;
}

bool victoryx_index_path(s32 game, char *out, size_t n)
{
    char d[1100];
    if (!victoryx_dir(game, d, sizeof d)) return false;
    snprintf(out, n, "%s/index.tsv", d);
    return true;
}

static void safe_id(const char *in, char *out, size_t n)
{
    size_t k = 0;
    for (; *in && k + 1 < n; in++) out[k++] = (isalnum((unsigned char)*in) || *in == '_' || *in == '-') ? *in : '_';
    out[k] = 0;
}

// Same motion, frame and sounds: one (SSB64's loops replay a sound on one frame: the same sound once, divergence noted
// in docs/ui/victory_sounds.md).
static bool dup_of(const VicList *l, u32 i)
{
    const VicEv *e = &l->ev[i];
    for (u32 k = 0; k < i; k++) {
        const VicEv *o = &l->ev[k];
        if (o->nalt == e->nalt && fabsf(o->frame - e->frame) < 0.5F && !strcmp(o->motion, e->motion) && !strcmp(o->alt[0], e->alt[0])) return true;
    }
    return false;
}

// Two costumes' lists the same: the same events, sounds and recordings (a costume whose banks are the fighter's, or
// hold the same recordings, plays costume 0's set).
static bool same_list(const VicList *a, const VicList *b)
{
    if (a->n != b->n) return false;
    for (u32 i = 0; i < a->n; i++) {
        const VicEv *x = &a->ev[i], *y = &b->ev[i];
        if (x->nalt != y->nalt || x->voice != y->voice || fabsf(x->frame - y->frame) > 0.01F || strcmp(x->motion, y->motion)) return false;
        for (u32 k = 0; k < x->nalt; k++)
            if (x->sum[k] != y->sum[k] || strcmp(x->alt[k], y->alt[k])) return false;
    }
    return true;
}

#define MAX_CLIPS 256   // (selpicksx.c MAX_NAMES)
#define MAX_VARIANTS 16   // a fighter's costumes collected (Smash 4's Little Mac has 16)

typedef struct Clips {   // a fighter's distinct sounds: a name and its recording (sum) each, and the bank to render it from
    char names[MAX_CLIPS][VIC_NAME], banks[MAX_CLIPS][VIC_NAME], paths[MAX_CLIPS][1300];
    u32 sum[MAX_CLIPS];
    f32 peak[MAX_CLIPS];
    u32 n;
} Clips;

static s32 clip_of(const Clips *c, const char *name, u32 sum)
{
    for (u32 i = 0; i < c->n; i++)
        if (c->sum[i] == sum && !strcmp(c->names[i], name)) return (s32)i;
    return -1;
}

// One list's rows (fighter column `row_id`) into `rows`; returns its sound events written.
static s32 write_rows(s32 game, const char *row_id, const char *sid, const VicList *l, const Clips *cl, FILE *rows, FILE *log)
{
    s32 events = 0;
    for (u32 m = 0; m < kVicNMotions; m++) {
        const char *mo = kVicMotions[m];
        bool has = false;
        f32 top = 0.0F;   // the motion's loudest clip: the balance the levelled clips lost
        for (u32 i = 0; i < l->n; i++) {
            if (strcmp(l->ev[i].motion, mo)) continue;
            has = true;
            for (u32 k = 0; k < l->ev[i].nalt; k++) {
                s32 c = clip_of(cl, l->ev[i].alt[k], l->ev[i].sum[k]);
                if (c >= 0 && cl->peak[c] * l->ev[i].gain > top) top = cl->peak[c] * l->ev[i].gain;
            }
        }
        if (!has) continue;
        s32 rows_of = 0;
        for (u32 i = 0; i < l->n; i++) {
            const VicEv *e = &l->ev[i];
            if (strcmp(e->motion, mo) || !e->nalt || dup_of(l, i)) continue;
            char clip[600] = "", snd[800] = "";
            f32 pk = 0.0F;
            for (u32 k = 0; k < e->nalt; k++) {
                s32 c = clip_of(cl, e->alt[k], e->sum[k]);
                size_t sl = strlen(snd);
                snprintf(snd + sl, sizeof snd - sl, "%s%s", sl ? "|" : "", e->alt[k]);
                if (c < 0 || cl->peak[c] <= 0.0F) continue;
                size_t cn = strlen(clip);
                snprintf(clip + cn, sizeof clip - cn, "%s%s/%u.wav", cn ? "|" : "", sid, (unsigned)c);
                if (cl->peak[c] > pk) pk = cl->peak[c];
            }
            if (!clip[0]) {
                if (log) fprintf(log, "victory: %s %s %s: %s can't be extracted: skipped\n", kManifestGameKeys[game], row_id, mo, snd);
                continue;
            }
            f32 g = top > 0.0F ? pk * e->gain / top : 1.0F;
            fprintf(rows, "%s\t%s\t%.4f\t%s\t%.3f\t0\t%s\t%d\tscript\n", row_id, mo, (double)(e->frame / 60.0F), clip, (double)(g < 0.05F ? 0.05F : g), snd, (int)e->voice);
            rows_of++;
        }
        if (!rows_of) fprintf(rows, "%s\t%s\t-1\t-\t0\t0\t-\t0\tscript\n", row_id, mo);   // (the motion plays nothing)
        events += rows_of;
    }
    return events;
}

// One fighter: its events' clips rendered into victory/<fighter>/<n>.wav, its rows appended to `rows` (a growing text).
// Smash 4 and Ultimate: each costume (`costumes`, the game's own numbers; costumes[0] is 0) whose sounds differ from
// costume 0's (its own voice bank: VicCollectCostumes) gets a set of its own, "<fighter>@c<NN>" (victory.h). Returns its
// sound events written (costume 0's).
static s32 one_fighter(s32 game, s32 kind, const char *fid, const s32 *costumes, u32 ncostumes, FILE *rows, FILE *log)
{
    VicCollect fn = victoryx_collector(game);
    VicCollectCostumes fnc = victoryx_costume_collector(game);
    if (!fn) return 0;
    if (!fnc || ncostumes < 1) ncostumes = 1;
    if (ncostumes > MAX_VARIANTS) ncostumes = MAX_VARIANTS;
    VicList l[MAX_VARIANTS];
    memset(l, 0, sizeof l);
    if (game == MGAME_ULTIMATE) vic_prefetch_ult(kind, costumes, ncostumes);   // (the ultx runs before the lock, not under it)
    sm_lock(fsession_sm_game(game));
    const s32 c0 = 0;
    s32 found = fnc ? fnc(kind, fid, ncostumes > 1 ? costumes : &c0, ncostumes, l, log) : fn(kind, fid, &l[0], log);
    char dir[1100], sid[64];
    safe_id(fid, sid, sizeof sid);
    if (found <= 0 || !victoryx_dir(game, dir, sizeof dir)) {
        sm_unlock(fsession_sm_game(game));
        if (found < 0 && log) fprintf(log, "victory: %s %s: its data can't be read\n", kManifestGameKeys[game], fid);
        for (u32 v = 0; v < MAX_VARIANTS; v++) vic_list_free(&l[v]);
        return 0;
    }
    // the costumes with sounds of their own (another recording, another sound): the others play costume 0's set
    bool own[MAX_VARIANTS] = { false };
    u32 nown = 0;
    for (u32 v = 1; v < ncostumes; v++) own[v] = !same_list(&l[0], &l[v]), nown += own[v];
    // the distinct sounds -> clips
    static Clips cl;
    memset(cl.sum, 0, sizeof cl.sum);
    memset(cl.peak, 0, sizeof cl.peak);
    cl.n = 0;
    const char *np[MAX_CLIPS], *bp[MAX_CLIPS], *pp[MAX_CLIPS];
    for (u32 v = 0; v < ncostumes; v++) {
        if (v && !own[v]) continue;
        for (u32 i = 0; i < l[v].n; i++)
            for (u32 k = 0; k < l[v].ev[i].nalt; k++) {
                const VicEv *e = &l[v].ev[i];
                if (clip_of(&cl, e->alt[k], e->sum[k]) >= 0 || cl.n >= MAX_CLIPS) continue;
                const u32 c = cl.n++;
                snprintf(cl.names[c], VIC_NAME, "%s", e->alt[k]);
                snprintf(cl.banks[c], VIC_NAME, "%s", e->bank);
                snprintf(cl.paths[c], sizeof cl.paths[c], "%s/%s/%u.wav", dir, sid, (unsigned)c);
                cl.sum[c] = e->sum[k];
                np[c] = cl.names[c], bp[c] = cl.banks[c], pp[c] = cl.paths[c];
            }
    }
    u32 wrote = cl.n ? selpicksx_render(game, np, bp, pp, cl.n, cl.peak, log) : 0;
    sm_unlock(fsession_sm_game(game));
    s32 events = write_rows(game, fid, sid, &l[0], &cl, rows, log);
    for (u32 v = 1; v < ncostumes; v++) {
        if (!own[v]) continue;
        char rid[64];
        snprintf(rid, sizeof rid, "%s@c%02d", fid, (int)costumes[v]);
        write_rows(game, rid, sid, &l[v], &cl, rows, log);
    }
    if (log) {
        fprintf(log, "victory: %s %s: %u motions, %d sound events, %u of %u clips", kManifestGameKeys[game], fid, (unsigned)found, (int)events, (unsigned)wrote, (unsigned)cl.n);
        if (nown) {
            fprintf(log, ", costumes with sounds of their own:");
            for (u32 v = 1; v < ncostumes; v++)
                if (own[v]) fprintf(log, " c%02d", (int)costumes[v]);
        }
        fprintf(log, "\n");
    }
    for (u32 v = 0; v < MAX_VARIANTS; v++) vic_list_free(&l[v]);
    return events;
}

void vic_release_brawl(void);   // (victoryx_brawl.c: its adapter, kept for the names over a game's fighters)

static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;
static volatile bool s_stop;
static pthread_mutex_t s_hold_mu = PTHREAD_MUTEX_INITIALIZER;   // (victoryx_pause)
static pthread_cond_t s_hold_cv = PTHREAD_COND_INITIALIZER;
static bool s_hold;

void victoryx_stop(bool stop)   // (one extraction at a time: the content below is large)
{
    pthread_mutex_lock(&s_hold_mu);
    s_stop = stop;
    pthread_cond_broadcast(&s_hold_cv);
    pthread_mutex_unlock(&s_hold_mu);
}

void victoryx_pause(bool pause)
{
    pthread_mutex_lock(&s_hold_mu);
    if (s_hold != pause) {
        s_hold = pause;
        pthread_cond_broadcast(&s_hold_cv);
    }
    pthread_mutex_unlock(&s_hold_mu);
}

static bool (*volatile s_yield)(s32 smgame);

void victoryx_set_yield(bool (*wanted)(s32 smgame)) { s_yield = wanted; }

// (between fighters: while the app holds the extraction, nothing of the game's is read; while the game's lock is wanted
// elsewhere, an importer job queued or running, it waits for that too, up to YIELD_MAX_MS a fighter so it still finishes)
#define YIELD_MAX_MS 5000
static void hold_wait(void)
{
    pthread_mutex_lock(&s_hold_mu);
    while (s_hold && !s_stop) pthread_cond_wait(&s_hold_cv, &s_hold_mu);
    pthread_mutex_unlock(&s_hold_mu);
}

static void yield_wait(s32 game)
{
    bool (*wanted)(s32) = s_yield;
    for (u32 ms = 0; wanted && ms < YIELD_MAX_MS && !s_stop && wanted(fsession_sm_game(game)); ms += 20) {
        struct timespec ts = { 0, 20 * 1000000L };
        nanosleep(&ts, NULL);
    }
}

s32 victoryx_extract_game(s32 game, const char *only, FILE *log)
{
    char ip[1200], tmp[1300], part[1300], dir[1100];
    if (game < 0 || game >= MGAME_COUNT || !gamedata_is_open(game) || !victoryx_dir(game, dir, sizeof dir) || !sm_cache_mkdirs(dir)) return -1;
    if (!victoryx_index_path(game, ip, sizeof ip)) return -1;
    pthread_mutex_lock(&s_mu);
    static Manifest man;
    static SessionContent content;
    char mpath[1200], err[256];
    snprintf(mpath, sizeof mpath, "%s/fighters.toml", sm_data_dir());
    s32 ok = -1;
    sm_lock(fsession_sm_game(game));
    bool loaded = !manifest_load(&man, mpath, err, sizeof err) && !session_content_load(&content, &man, 1u << game, err, sizeof err);
    sm_unlock(fsession_sm_game(game));
    if (!loaded) {
        if (log) fprintf(log, "victory: %s: no roster (%s)\n", kManifestGameKeys[game], err);
        pthread_mutex_unlock(&s_mu);
        return -1;
    }
    snprintf(tmp, sizeof tmp, "%s.tmp", ip);
    snprintf(part, sizeof part, "%s.part", ip);
    // A run stopped part way (the app quit: Ultimate's whole roster takes minutes from a slow disk, and a match pauses it) keeps what
    // it made as index.tsv.part, each finished fighter marked "#done <id>": the next run takes those rows and goes on from there
    // instead of starting over (on the Windows PC every session re-extracted the same first fighters, against the select screen).
    static char done[256][48];
    s32 ndone = 0;
    if (!only) {   // (a run that ended without stopping the worker, a crash or a kill, left its rows in the .tmp: the newest of the two)
        FILE *t = fopen(tmp, "r");
        if (t) fclose(t), sm_cache_rename(tmp, part);
    }
    FILE *f = fopen(tmp, "w");
    if (f) {
        ok = 0;
        fprintf(f, "%s %d %s\n", VIC_INDEX_MAGIC, VIC_INDEX_VERSION, kManifestGameKeys[game]);
        fprintf(f, "# fighter\tmotion\ttime_s\tclip\tgain\tpitch\tsound\tvoice\torigin\n");
        FILE *pf = only ? NULL : fopen(part, "r");
        if (pf) {
            char line[4096], head[128];
            snprintf(head, sizeof head, "%s %d %s\n", VIC_INDEX_MAGIC, VIC_INDEX_VERSION, kManifestGameKeys[game]);
            if (fgets(line, sizeof line, pf) && !strcmp(line, head)) {
                while (fgets(line, sizeof line, pf)) {
                    if (!strncmp(line, "#done\t", 6)) {
                        line[strcspn(line, "\r\n")] = 0;
                        if (ndone < 256) snprintf(done[ndone++], sizeof done[0], "%s", line + 6);
                        fprintf(f, "%s\n", line);
                    } else if (line[0] != '#') {
                        fputs(line, f);
                    }
                }
                if (log && ndone) fprintf(log, "victory: %s: %d fighters already extracted by an earlier run\n", kManifestGameKeys[game], (int)ndone);
            }
            fclose(pf);
        }
        // with `only`: the other fighters' rows as they were
        if (only) {
            FILE *old = fopen(ip, "r");
            char line[4096];
            size_t ol = strlen(only);
            while (old && fgets(line, sizeof line, old))
                if (line[0] != '#' && strncmp(line, VIC_INDEX_MAGIC, strlen(VIC_INDEX_MAGIC)) && !(!strncmp(line, only, ol) && (line[ol] == '\t' || line[ol] == '@')))
                    fputs(line, f);   // (its costumes' sets, "<fighter>@c<NN>", go with it)
            if (old) fclose(old);
        }
        for (s32 i = 0; i < content.nroster; i++) {
            const SessionFighter *sf = &content.roster[i];
            if (sf->game != game || sf->fighter < 0 || !sf->avail) continue;
            const char *fid = man.f[sf->fighter].id;
            if (only && strcmp(only, fid)) continue;
            hold_wait();
            if (s_stop) break;
            bool seen = false;   // (a fighter twice in the roster: once)
            for (s32 k = 0; k < i && !seen; k++) seen = content.roster[k].game == game && content.roster[k].fighter == sf->fighter;
            if (seen) continue;
            for (s32 k = 0; k < ndone && !seen; k++) seen = !strcmp(done[k], fid);
            if (seen) continue;
            s32 cs[MAX_VARIANTS];   // its costumes, the game's own numbers, costume 0 first (each once)
            u32 ncs = 0;
            cs[ncs++] = 0;
            for (s32 k = 0; k < sf->ncostumes && ncs < MAX_VARIANTS; k++) {
                const s32 slot = session_costume(&content, i, k).slot;
                bool dup = slot < 0;
                for (u32 j = 0; j < ncs && !dup; j++) dup = cs[j] == slot;
                if (!dup) cs[ncs++] = slot;
            }
            yield_wait(game);
            if (s_stop) break;
            if (one_fighter(game, sf->kind, fid, cs, ncs, f, log) > 0) ok++;
            if (!only) fprintf(f, "#done\t%s\n", fid), fflush(f);
        }
        fclose(f);
        if (s_stop) {   // (stopped part way: no index; what was made is kept for the next run)
            ok = -1;
            if (only || sm_cache_rename(tmp, part)) remove(tmp);
        } else if (sm_cache_rename(tmp, ip)) {
            if (log) fprintf(log, "victory: %s: the index can't be renamed into place (%s): extracted again next run\n", kManifestGameKeys[game], strerror(errno));
            ok = -1;
        } else if (!only) {
            remove(part);
        }
    }
    session_content_free(&content);
    vic_release_brawl();
    pthread_mutex_unlock(&s_mu);
    return ok;
}
