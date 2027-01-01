// brawl_assets_fx.c — the effect entries of Brawl's asset catalogue (brawl_assets.h, research/assets.md Brawl "Effects"):
// every entry of every effect bank's EFLS table (effect/**/*.pac) as an effect asset "<bank>#efls/<index>", grouped by owner
// and then by what spawns it, plus the banks' effect models regrouped under the same owners. Render side (brawlrender),
// GL-free; read at index time from the user's own files.
//
// What spawns an effect, in order of evidence:
//   the game's scripts  each fighter's moveset (Fit<Name>.pac: every subaction's four threads and its actions' entry / exit
//                       scripts, walked with their calls and gotos), Fighter.pac's common actions, and the Subspace enemies'
//                       archives (adventure_common.arc): a PSA graphic command (module 11) names its graphic as
//                       file << 16 | EFLS index (claim brawl.fx.file-id). Traced, the script cited. A command the walk does not
//                       reach (articles' tables, enemies' scripts) is found by a scan of the archive for module-11 events
//                       whose argument list is a relocated pointer to integer arguments: traced to the archive, not to a script.
//   our code            effects.roles `code` lines: an id the game's code asks for (hit sparks, the shield, the revival platform),
//                       with the reference our implementation cites. Traced.
//   the effect's name   effects.roles `word` lines: a word of the emitter's (or model's) name says what it is (Hit, Smoke, Shot):
//                       inferred. Nothing: "not yet understood", owner from the bank.
#include "brawl_assets.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_arc.h"
#include "brawl_brres.h"
#include "brawl_fx_banks.h"
#include "brawl_disc.h"
#include "brawl_fighter.h"
#include "brawl_files.h"
#include "brawl_fighters.h"
#include "brawl_game.h"
#include "brawl_moveset.h"
#include "sm_be.h"
#include "sm_data.h"

#define MAX_SPAWN_NOTE 6

// --- the role file ----------------------------------------------------------------------------------------------------

typedef struct KV { char a[96], b[96], c[48], d[160], e[160]; s32 file, index; } KV;
typedef struct FxRoles {
    KV *fighter, *bank, *code, *word, *enemy, *files, *name;
    u32 nfighter, nbank, ncode, nword, nenemy, nfiles, nname;
} FxRoles;

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n && isspace((unsigned char)s[n - 1])) s[--n] = 0;
    size_t k = 0;
    while (isspace((unsigned char)s[k])) k++;
    if (k) memmove(s, s + k, n - k + 1);
}

static int split(char *line, char **f, int max)
{
    int n = 0;
    char *p = line;
    while (n < max) {
        char *bar = strstr(p, " |");
        f[n++] = p;
        if (!bar || n == max) break;
        *bar = 0;
        p = bar + 2;
    }
    for (int i = 0; i < n; i++) trim(f[i]);
    return n;
}

static void kv_push(KV **t, u32 *n, char **f, int nf)
{
    if (!(*n & 63)) *t = realloc(*t, sizeof **t * (*n + 64));
    KV *k = &(*t)[(*n)++];
    memset(k, 0, sizeof *k);
    char *dst[5] = { k->a, k->b, k->c, k->d, k->e };
    size_t len[5] = { sizeof k->a, sizeof k->b, sizeof k->c, sizeof k->d, sizeof k->e };
    for (int i = 0; i < nf && i < 5; i++) snprintf(dst[i], len[i], "%s", f[i]);
}

static void roles_load(FxRoles *r, const char *dir)
{
    memset(r, 0, sizeof *r);
    char path[1100], line[1024];
    snprintf(path, sizeof path, "%s/effects.roles", dir);
    FILE *fp = fopen(path, "r");
    while (fp && fgets(line, sizeof line, fp)) {
        trim(line);
        if (!*line || *line == '#') continue;
        char *sp = strchr(line, ' ');
        if (!sp) continue;
        *sp = 0;
        char *f[6];
        int nf = split(sp + 1, f, 6);
        if (!strcmp(line, "fighter")) kv_push(&r->fighter, &r->nfighter, f, nf);
        else if (!strcmp(line, "bank")) kv_push(&r->bank, &r->nbank, f, nf);
        else if (!strcmp(line, "word")) kv_push(&r->word, &r->nword, f, nf);
        else if (!strcmp(line, "name")) kv_push(&r->name, &r->nname, f, nf);
        else if (!strcmp(line, "file")) kv_push(&r->files, &r->nfiles, f, nf);
        else if (!strcmp(line, "code")) {
            // code <file> <index> | <owner> | <what group> | <what> | <ref>
            kv_push(&r->code, &r->ncode, f, nf);
            KV *k = &r->code[r->ncode - 1];
            k->file = -1, k->index = -1;
            sscanf(f[0], "%i %i", &k->file, &k->index);
        }
    }
    if (fp) fclose(fp);
    // the enemies' English names (enemies.roles: "enemy Enm<Name> | <English> | ...")
    snprintf(path, sizeof path, "%s/enemies.roles", dir);
    fp = fopen(path, "r");
    while (fp && fgets(line, sizeof line, fp)) {
        trim(line);
        if (strncmp(line, "enemy ", 6)) continue;
        char *f[3];
        int nf = split(line + 6, f, 3);
        kv_push(&r->enemy, &r->nenemy, f, nf);
    }
    if (fp) fclose(fp);
}

static void roles_free(FxRoles *r)
{
    free(r->fighter), free(r->bank), free(r->code), free(r->word), free(r->enemy), free(r->files), free(r->name);
    memset(r, 0, sizeof *r);
}

static const KV *kv_find(const KV *t, u32 n, const char *key)
{
    for (u32 i = 0; i < n; i++)
        if (!strcasecmp(t[i].a, key)) return &t[i];
    return NULL;
}

// --- graphic file numbers -------------------------------------------------------------------------------------------------

static const BrawlFighterFiles *fighter_of_dir(const char *dir)
{
    for (int i = 0; i < BRAWL_NTOTALFIGHTERS; i++) {
        const BrawlFighterFiles *ff = brawl_fighter_at(i);
        if (!strcasecmp(ff->dir, dir) && ff->kind != 0x10) return ff;
    }
    return NULL;
}

s32 brawl_assets_fx_file(const char *bank)
{
    if (!strcmp(bank, "effect/ef_common.pac")) return 0;
    if (!strcmp(bank, "effect/ef_advcommon.pac")) return 0x103;      // claim brawl.enemy.effect-files
    if (!strncmp(bank, "effect/enemy/ef_", 16))   // the enemies' own (claim brawl.enemy.effect-banks)
        for (s32 f = BV_ENEMY_FIRST; f <= BV_ENEMY_LAST; f++) {
            const char *nm = brawl_fx_enemy_bank(f);
            size_t nl = strlen(nm);
            if (!strncasecmp(bank + 16, nm, nl) && !strcmp(bank + 16 + nl, ".pac")) return f;
        }
    if (!strncmp(bank, "effect/fighter/ef_", 18)) {
        char dir[48];
        snprintf(dir, sizeof dir, "%s", bank + 18);
        dir[strcspn(dir, ".")] = 0;
        const BrawlFighterFiles *ff = fighter_of_dir(dir);
        if (ff) return ff->kind + 1;   // claim brawl.fx.file-id
    }
    return -1;
}

s32 brawl_assets_fx_index_of(const BrawlAsset *a)
{
    const char *p = strstr(a->node, "efls/");
    return a->type == BASSET_EFFECT && p ? atoi(p + 5) : -1;
}

// --- spawns from the scripts ------------------------------------------------------------------------------------------------

typedef struct Spawn {
    u32 gid;
    char who[40];      // "Fox", "Fighter.pac", "Primid"
    char what[48];     // the subaction's motion name ("AttackS4S"), "action 0x113", "" (found by the scan)
    char where[96];    // the file and table, for the reference
    u8 code;           // the PSA command (11 xx)
} Spawn;

typedef struct Spawns {
    Spawn *s;
    u32 n, cap;
    // graphic file numbers whose bank is not known (a research log: SM_ASSETS_FXLOG=1)
    struct { s32 file; u32 n; char who[40]; } unk[64];
    u32 nunk;
} Spawns;

static void spawn_add(Spawns *sp, u32 gid, u8 code, const char *who, const char *what, const char *where)
{
    for (u32 i = sp->n; i-- > 0 && i + 64 >= sp->n;)   // (the same command reached twice in a row: a call and a goto into one routine)
        if (sp->s[i].gid == gid && !strcmp(sp->s[i].who, who) && !strcmp(sp->s[i].what, what)) return;
    if (sp->n >= sp->cap) sp->cap = sp->cap ? sp->cap * 2 : 4096, sp->s = realloc(sp->s, sizeof *sp->s * sp->cap);
    Spawn *s = &sp->s[sp->n++];
    s->gid = gid, s->code = code;
    snprintf(s->who, sizeof s->who, "%s", who);
    snprintf(s->what, sizeof s->what, "%s", what);
    snprintf(s->where, sizeof s->where, "%s", where);
}

// The graphic a module-11 command names: its first argument (11 00 / 01 / 02 / 0A / 0B / 19 / 1A..1C), the Sword Glow's attached effect (11 03 / 04,
// argument 11); integer arguments only (type 0). brawl_psa.c brawl_gfx_event reads them so.
static bool gfx_gid(const DataArena *a, const BrawlMoveset *ms, u32 ev, DataAddr args, u32 *gid, u8 *code)
{
    u32 c = (ev >> 16) & 0xFF, nargs = (ev >> 8) & 0xFF;
    u32 at;
    if (c <= 0x02 || c == 0x0A || c == 0x0B || (c >= 0x19 && c <= 0x1C)) at = 0;
    else if ((c == 0x03 || c == 0x04) && nargs >= 12) at = 11;
    else return false;
    if (nargs <= at || nargs > 32 || !brawl_moveset_contains(ms, args, 8 * nargs)) return false;
    const u8 *p = data_ptr(a, args) + 8 * at;
    if (be_u32(p) != 0) return false;
    u32 g = be_u32(p + 4);
    if (!g || (g & 0xFFFF) > 2048 || (g >> 16) > 0x400) return false;
    *gid = g, *code = (u8)c;
    return true;
}

typedef struct Walk {
    const DataArena *a;
    const BrawlMoveset *ms;
    Spawns *sp;
    const char *who, *what, *where;
    DataAddr seen[48];
    u32 nseen;
} Walk;

// One script and the routines it calls or goes to (a PSA event list: { u32 event, u32 arguments } until a 0 event).
static void walk_script(Walk *w, DataAddr at, int depth)
{
    for (u32 k = 0; k < w->nseen; k++)
        if (w->seen[k] == at) return;
    if (w->nseen < 48) w->seen[w->nseen++] = at;
    for (u32 i = 0; i < 2048 && brawl_moveset_contains(w->ms, at + 8 * i, 8); i++) {
        const u8 *p = data_ptr(w->a, at + 8 * i);
        u32 ev = be_u32(p);
        DataAddr args = be_u32(p + 4);
        if (!ev) return;
        u32 fc = ev >> 16, nargs = (ev >> 8) & 0xFF;
        u32 gid;
        u8 code;
        if ((ev >> 24) == 0x11 && gfx_gid(w->a, w->ms, ev, args, &gid, &code)) spawn_add(w->sp, gid, code, w->who, w->what, w->where);
        if ((fc == 0x0007 || fc == 0x0009) && nargs && depth < 8 && brawl_moveset_contains(w->ms, args, 8)) {
            DataAddr t = be_u32(data_ptr(w->a, args) + 4);
            if (brawl_moveset_contains(w->ms, t, 8)) walk_script(w, t, depth + 1);
            if (fc == 0x0009) return;
        }
        if (fc == 0x0008) return;
    }
}

// Every module-11 command in an archive's data: an event word 11 cc nn 00 followed by a relocated pointer to nn argument pairs.
static void scan_archive(const DataArena *a, const BrawlMoveset *ms, Spawns *sp, const char *who, const char *where)
{
    for (u32 o = 0; o + 8 <= ms->data_size; o += 4) {
        const u8 *p = data_ptr(a, ms->data + o);
        u32 ev = be_u32(p);
        if ((ev >> 24) != 0x11 || (ev & 0xFF) || !((ev >> 8) & 0xFF)) continue;
        u32 gid;
        u8 code;
        if (gfx_gid(a, ms, ev, be_u32(p + 4), &gid, &code)) spawn_add(sp, gid, code, who, "", where);
    }
}

// Graphic file numbers learned from who uses them (inferred): a fighter's Final Smash bank (the number its scripts use past the
// fighters' own, its Fit<Name>Final.pac holding the bank), a Kirby copy's (the number FitKirby<Name>.pac's scripts use, the file holding
// the bank), an enemy's own (below).
typedef struct Learned { s32 file; char bank[64], why[96]; } Learned;
typedef struct Learn { Learned l[160]; u32 n; } Learn;

static void learn(Learn *L, s32 file, const char *bank, const char *why)
{
    for (u32 i = 0; i < L->n; i++)
        if (L->l[i].file == file || !strcasecmp(L->l[i].bank, bank)) return;
    if (L->n >= 160) return;
    L->l[L->n].file = file;
    snprintf(L->l[L->n].bank, sizeof L->l[0].bank, "%s", bank);
    snprintf(L->l[L->n].why, sizeof L->l[0].why, "%s", why);
    L->n++;
}

// The name of the effect ARC (child type 8) an archive holds ("ef_FinMario"), "" none.
static void arc_bank_name(const BrawlArc *a, char *out, size_t n)
{
    out[0] = 0;
    int c = brawl_arc_find(a, 8, -1);
    u32 sz = 0;
    u8 *own = NULL;
    const u8 *b = c >= 0 ? brawl_arc_child_bytes(a, (u32)c, &sz, &own) : NULL;
    BrawlArc e;
    if (b && brawl_arc_parse(b, sz, &e)) {
        snprintf(out, n, "%s", e.name);
        brawl_arc_free(&e);
    }
    free(own);
}

// The file number most of the spawns from `first` on use, other than 0 and `own` (and within [lo, hi]); -1 none.
static s32 dominant_file(const Spawns *sp, u32 first, s32 own, s32 lo, s32 hi)
{
    s32 best = -1;
    u32 bestn = 0;
    for (u32 i = first; i < sp->n; i++) {
        s32 fl = (s32)(sp->s[i].gid >> 16);
        if (fl == 0 || fl == own || fl < lo || fl > hi) continue;
        u32 cnt = 0;
        for (u32 j = first; j < sp->n; j++) cnt += (s32)(sp->s[j].gid >> 16) == fl;
        if (cnt > bestn) bestn = cnt, best = fl;
    }
    return best;
}

static void scan_fighter(const BrawlFighterFiles *ff, const char *display, Spawns *sp, Learn *L)
{
    char path[160];
    snprintf(path, sizeof path, "fighter/%s/Fit%s.pac", ff->dir, ff->pac);
    u32 n;
    u8 *bytes = brawl_fs_read(brawl_fs(), path, &n);
    if (!bytes) return;
    u32 first = sp->n;
    DataArena a;
    data_arena_init(&a, n * 2 + (1u << 20));
    BrawlFighterData f;
    if (brawl_fighter_load(&a, bytes, n, &f)) {
        Walk w = { &a, &f.ms, sp, display, "", path, { 0 }, 0 };
        char what[48], where[96];
        for (u32 i = 0; i < f.nsubactions; i++) {
            snprintf(what, sizeof what, "%s", brawl_subaction_anim(&a, &f, i));
            if (!what[0]) snprintf(what, sizeof what, "subaction 0x%X", i);
            snprintf(where, sizeof where, "%s subaction 0x%X %s", path, i, what);
            w.what = what, w.where = where;
            for (int t = 0; t < 4; t++) {
                DataAddr s = brawl_subaction_script(&a, &f, i, t);
                w.nseen = 0;
                if (s) walk_script(&w, s, 0);
            }
        }
        for (u32 i = 0; i < f.nactions; i++)
            for (int x = 0; x < 2; x++) {
                DataAddr s = brawl_action_script(&a, &f, i, x);
                if (!s) continue;
                snprintf(what, sizeof what, "action 0x%X", 0x112 + i);
                snprintf(where, sizeof where, "%s action 0x%X %s", path, 0x112 + i, x ? "exit" : "entry");
                w.what = what, w.where = where, w.nseen = 0;
                walk_script(&w, s, 0);
            }
        scan_archive(&a, &f.ms, sp, display, path);   // (the articles' tables and anything else the walk does not reach)
        brawl_fighter_free(&f);
    }
    data_arena_free(&a);
    free(bytes);
    // its Final Smash bank: the file number past the fighters' own (0xE0 on) its scripts use most, the bank its Fit<Name>Final.pac holds
    s32 fs = dominant_file(sp, first, ff->kind + 1, 0xE0, 0x105);
    snprintf(path, sizeof path, "fighter/%s/Fit%sFinal.pac", ff->dir, ff->pac);
    bytes = fs >= 0 ? brawl_fs_read(brawl_fs(), path, &n) : NULL;
    BrawlArc fa;
    if (bytes && brawl_arc_parse(bytes, n, &fa)) {
        char nm[64], bank[96], why[96];
        arc_bank_name(&fa, nm, sizeof nm);
        snprintf(bank, sizeof bank, "effect/final/%s.pac", nm);
        snprintf(why, sizeof why, "the file number %s's scripts use for the bank in %s", display, path);
        if (nm[0]) learn(L, fs, bank, why);
        brawl_arc_free(&fa);
    }
    free(bytes);
}

// Kirby's copy abilities: fighter/kirby/FitKirby<Name>.pac holds the copy's scripts (child 1.0) and its effect bank (ef_Kb<Name>).
static void scan_kirby_copies(char *const *files, u32 nfiles, const FxRoles *r, Spawns *sp, Learn *L)
{
    for (u32 i = 0; i < nfiles; i++) {
        const char *p = files[i];
        if (strncasecmp(p, "fighter/kirby/FitKirby", 22)) continue;
        const char *x = p + 22;
        size_t xl = strcspn(x, ".");
        if (!xl || strcasecmp(x + xl, ".pac") || strpbrk(x, "0123456789")) continue;
        char who[48];
        snprintf(who, sizeof who, "%.*s", (int)xl, x);
        if (!strcmp(who, "Dark") || !strcmp(who, "Entry") || !strcmp(who, "Final") || strstr(who, "Spy") || strstr(who, "Motion")) continue;
        u32 n;
        u8 *bytes = brawl_fs_read(brawl_fs(), p, &n);
        BrawlArc a;
        if (!bytes || !brawl_arc_parse(bytes, n, &a)) {
            free(bytes);
            continue;
        }
        free(bytes);
        int c = brawl_arc_find(&a, 1, 0);
        u32 sz = 0;
        u8 *own = NULL;
        const u8 *mb = c >= 0 ? brawl_arc_child_bytes(&a, (u32)c, &sz, &own) : NULL;
        DataArena ar;
        data_arena_init(&ar, sz * 2 + (1u << 20));
        BrawlMoveset ms;
        memset(&ms, 0, sizeof ms);
        if (mb && brawl_moveset_load(&ar, mb, sz, &ms)) {
            const KV *fn = kv_find(r->fighter, r->nfighter, who);
            char disp[96];
            snprintf(disp, sizeof disp, "Kirby (%s copy)", fn ? fn->b : who);
            u32 first = sp->n;
            scan_archive(&ar, &ms, sp, disp, p);
            s32 kf = dominant_file(sp, first, 6, 1, 0x400);   // (6: Kirby's own bank)
            char nm[64], bank[96], why[96];
            arc_bank_name(&a, nm, sizeof nm);
            snprintf(bank, sizeof bank, "effect/kirby_cp/%s.pac", nm);
            snprintf(why, sizeof why, "the file number the scripts of %s use (it holds the bank)", p);
            // (a bank that is a stub, its effect list alone, names nothing: ef_KbSheik's; the Sheik copy's scripts use Zelda's bank, 0x111, which holds both)
            int ec = brawl_arc_find(&a, 8, 0);
            bool stub = ec >= 0 && a.child[ec].size <= 256;   // (ef_KbSheik: 128 bytes, an EFLS of 32)
            if (kf >= 0 && nm[0] && !stub) learn(L, kf, bank, why);
            brawl_moveset_free(&ms);
        }
        data_arena_free(&ar);
        free(own);
        brawl_arc_free(&a);
    }
}

static void scan_common(Spawns *sp)
{
    const char *path = "fighter/Fighter.pac";
    u32 n;
    u8 *bytes = brawl_fs_read(brawl_fs(), path, &n);
    if (!bytes) return;
    DataArena a;
    data_arena_init(&a, n * 2 + (1u << 20));
    BrawlCommonData cd;
    if (brawl_common_load(&a, bytes, n, &cd)) {
        Walk w = { &a, &cd.ms, sp, "Fighter.pac", "", path, { 0 }, 0 };
        char what[48], where[96];
        for (u32 i = 0; i < 0x112; i++)
            for (int x = 0; x < 2; x++) {
                DataAddr s = brawl_common_action_script(&a, &cd, i, x);
                if (!s) continue;
                snprintf(what, sizeof what, "common action 0x%X", i);
                snprintf(where, sizeof where, "%s common action 0x%X %s", path, i, x ? "exit" : "entry");
                w.what = what, w.where = where, w.nseen = 0;
                walk_script(&w, s, 0);
            }
        scan_archive(&a, &cd.ms, sp, "Fighter.pac", path);
        brawl_common_free(&cd);
    }
    data_arena_free(&a);
    free(bytes);
}

// The Subspace enemies' script archives: in every level file and adventure_common.arc, enemy kind k is the pair of children 1.<2k> (Enm<Name>, its
// child 1.0 the moveset) and 1.<2k+1> (Enm<Name>Brres) of the archive's child 1.0 (research/brawl/subspace.md 3.1); each enemy is scanned once.
// Its graphic file numbers other than ef_common's and ef_advcommon's: the one its scripts use most is taken for its own bank
// (effect/enemy/ef_<name>.pac) when that bank has every index it names (inferred; the Primid's 0xB2 is claim brawl.enemy.effect-files).
typedef struct EnemyScan {
    Spawns *sp;
    const FxRoles *r;
    char *const *files;
    u32 nfiles;
    Learn *L;
    const u32 *(*nefls_of)(const char *bank, void *u);
    void *u;
    char seen[256][40];
    u32 nseen;
} EnemyScan;

static void scan_enemy(EnemyScan *es, const BrawlArc *ca, const char *where)
{
    for (u32 i = 0; i < es->nseen; i++)
        if (!strcmp(es->seen[i], ca->name)) return;
    if (es->nseen < 256) snprintf(es->seen[es->nseen++], sizeof es->seen[0], "%s", ca->name);
    int i0 = brawl_arc_find(ca, 1, 0);
    u32 fn = 0;
    u8 *own = NULL;
    const u8 *fb = i0 >= 0 ? brawl_arc_child_bytes(ca, (u32)i0, &fn, &own) : NULL;
    DataArena a;
    data_arena_init(&a, fn * 2 + (1u << 20));
    BrawlMoveset ms;
    memset(&ms, 0, sizeof ms);
    if (fb && brawl_moveset_load(&a, fb, fn, &ms)) {
        Spawns *sp = es->sp;
        u32 first = sp->n;
        const KV *en = kv_find(es->r->enemy, es->r->nenemy, ca->name);
        scan_archive(&a, &ms, sp, en && en->b[0] ? en->b : ca->name, where);
        s32 best = dominant_file(sp, first, 0x103, 1, 0x400);
        u32 maxidx = 0;
        for (u32 i = first; i < sp->n; i++)
            if ((s32)(sp->s[i].gid >> 16) == best && (sp->s[i].gid & 0xFFFF) > maxidx) maxidx = sp->s[i].gid & 0xFFFF;
        char bank[64];
        snprintf(bank, sizeof bank, "effect/enemy/ef_%s.pac", ca->name + 3);
        for (char *q = bank + 16; *q; q++) *q = (char)tolower((unsigned char)*q);
        bool have = false;
        for (u32 i = 0; i < es->nfiles && !have; i++) have = !strcasecmp(es->files[i], bank);
        const u32 *ne = have ? es->nefls_of(bank, es->u) : NULL;
        if (best >= 0 && ne && maxidx < *ne) learn(es->L, best, bank, "the file number its enemy's scripts use most");
        brawl_moveset_free(&ms);
    }
    data_arena_free(&a);
    free(own);
}

// An archive's enemy pairs (its child ARCs named Enm<Name> that are not the Brres half), one level deep into child 1.0.
static void scan_enemy_arc(EnemyScan *es, const BrawlArc *a, const char *path, int depth)
{
    for (u32 c = 0; c < a->nchildren; c++) {
        const BrawlArcChild *ch = &a->child[c];
        if (ch->type != 1 || strcmp(ch->tag, "ARC")) continue;
        if (depth == 0 && ch->index != 0 && strncmp(path, "stage/adventure/adventure_common", 32)) continue;   // (a level file: its enemies are in child 1.0)
        u32 sz = 0;
        u8 *own = NULL;
        const u8 *cb = brawl_arc_child_bytes(a, c, &sz, &own);
        BrawlArc ca;
        if (cb && brawl_arc_parse(cb, sz, &ca)) {
            size_t nl = strlen(ca.name);
            if (!strncmp(ca.name, "Enm", 3) && !(nl > 5 && !strcmp(ca.name + nl - 5, "Brres"))) {
                char where[96];
                snprintf(where, sizeof where, "%s %s (%s)", path, depth ? "1.0 child" : "child", ca.name);
                scan_enemy(es, &ca, where);
            } else if (depth == 0) {
                scan_enemy_arc(es, &ca, path, 1);
            }
            brawl_arc_free(&ca);
        }
        free(own);
    }
}

static void scan_enemies(Spawns *sp, const FxRoles *r, char *const *files, u32 nfiles, Learn *L, const u32 *(*nefls_of)(const char *bank, void *u), void *u)
{
    static EnemyScan es;
    memset(&es, 0, sizeof es);
    es.sp = sp, es.r = r, es.files = files, es.nfiles = nfiles, es.L = L, es.nefls_of = nefls_of, es.u = u;
    for (u32 i = 0; i < nfiles; i++) {
        const char *p = files[i];
        if (strncasecmp(p, "stage/adventure/", 16) || (strcasecmp(p + strlen(p) - 4, ".pac") && strcasecmp(p + strlen(p) - 4, ".arc"))) continue;
        u32 n;
        u8 *bytes = brawl_fs_read(brawl_fs(), p, &n);
        BrawlArc a;
        if (bytes && brawl_arc_parse(bytes, n, &a)) {
            scan_enemy_arc(&es, &a, p, 0);
            brawl_arc_free(&a);
        }
        free(bytes);
    }
}

// --- the banks ------------------------------------------------------------------------------------------------------------

typedef struct Efls { s16 model; char name[64], mname[48]; } Efls;
typedef struct Bank {
    char path[96], stem[48], owner[128];
    u32 n;
    Efls *e;
    s32 file;          // its graphic file number (-1: not known)
    char learned[96];  // how the number was learned (inferred), "" a known one
} Bank;

static bool bank_load(Bank *bk)
{
    u32 n;
    u8 *bytes = brawl_fs_read(brawl_fs(), bk->path, &n);
    BrawlArc a;
    if (!bytes || !brawl_arc_parse(bytes, n, &a)) {
        free(bytes);
        return false;
    }
    free(bytes);
    int c = brawl_arc_find(&a, 1, 0);
    u32 sz = 0;
    u8 *own = NULL;
    const u8 *p = c >= 0 ? brawl_arc_child_bytes(&a, (u32)c, &sz, &own) : NULL;
    if (p && sz >= 0x10 && !memcmp(p, "EFLS", 4)) {
        u32 ne = be_u16(p + 4);
        if (0x10 + 16ull * ne <= sz) {
            bk->n = ne;
            bk->e = calloc(ne ? ne : 1, sizeof *bk->e);
            for (u32 i = 0; i < ne; i++) {
                const u8 *r = p + 0x10 + 16 * i;
                bk->e[i].model = be_s16(r);
                u32 so = be_u32(r + 4);
                if (so && so < sz) snprintf(bk->e[i].name, sizeof bk->e[i].name, "%.*s", (int)strnlen((const char *)p + so, sz - so), (const char *)p + so);
                // a model's name: the MDL0 of the ARC's type-2 BRRES of that index
                s32 mi = bk->e[i].model;
                int mc = mi >= 0 ? brawl_arc_find(&a, 2, mi) : -1;
                if (mc >= 0) {
                    u32 bsz = 0;
                    u8 *bown = NULL;
                    const u8 *bb = brawl_arc_child_bytes(&a, (u32)mc, &bsz, &bown);
                    BrawlBres br;
                    const char *nm = NULL;
                    u32 msz;
                    if (bb && brawl_bres_open(&br, bb, bsz) && brawl_bres_file(&br, "3DModels(NW4R)", 0, &nm, &msz) && nm)
                        snprintf(bk->e[i].mname, sizeof bk->e[i].mname, "%s", nm);
                    free(bown);
                }
            }
        }
    }
    free(own);
    brawl_arc_free(&a);
    return bk->e != NULL;
}

// The bank's owner (a group path under Effects/).
static void bank_owner(Bank *bk, const FxRoles *r, const char *const *stage_names, u32 nstage)
{
    const KV *o = kv_find(r->bank, r->nbank, bk->stem);
    if (o) {
        snprintf(bk->owner, sizeof bk->owner, "%s", o->b);
        return;
    }
    const char *p = bk->path + strlen("effect/");
    char folder[48] = "";
    const char *s = strchr(p, '/');
    if (s) snprintf(folder, sizeof folder, "%.*s", (int)(s - p), p);
    const char *x = !strncmp(bk->stem, "ef_", 3) ? bk->stem + 3 : bk->stem;
    const KV *fn;
    if (!strcmp(folder, "fighter")) {
        fn = kv_find(r->fighter, r->nfighter, x);
        snprintf(bk->owner, sizeof bk->owner, "Fighters/%s", fn ? fn->b : x);
    } else if (!strcmp(folder, "final") || !strcmp(folder, "kirby_cp")) {
        const char *who = x + (!strcmp(folder, "final") ? 3 : 2);   // ef_Fin<Who>, ef_Kb<Who>
        fn = kv_find(r->fighter, r->nfighter, who);
        if (!strcmp(folder, "final")) snprintf(bk->owner, sizeof bk->owner, "Fighters/%s/Final Smash", fn ? fn->b : who);
        else snprintf(bk->owner, sizeof bk->owner, "Fighters/Kirby/copy abilities/%s", fn ? fn->b : who);
    } else if (!strcmp(folder, "enemy")) {
        char key[64];
        snprintf(key, sizeof key, "Enm%s", x);
        fn = kv_find(r->enemy, r->nenemy, key);
        snprintf(bk->owner, sizeof bk->owner, "Subspace Emissary/Enemies/%s", fn ? fn->b : x);
    } else if (!strcmp(folder, "stage")) {
        bool adv = !strncmp(p, "stage/adventure/", 16);
        const char *nm = x;
        if (!adv && !strncmp(x, "Stg", 3))
            for (u32 i = 0; i + 1 < 2 * nstage; i += 2)
                if (!strcasecmp(stage_names[i], x + 3)) nm = stage_names[i + 1];
        if (adv) snprintf(bk->owner, sizeof bk->owner, "Subspace Emissary/Areas/%s", !strncmp(x, "Adv", 3) ? x + 3 : x);
        else snprintf(bk->owner, sizeof bk->owner, "Stages/%s", nm);
    } else if (!strcmp(folder, "assist")) {
        snprintf(bk->owner, sizeof bk->owner, "Items/Assist Trophies/%s", x);
    } else if (!strcmp(folder, "minigame")) {
        snprintf(bk->owner, sizeof bk->owner, "Minigames/%s", x);
    } else {
        snprintf(bk->owner, sizeof bk->owner, "%s", x);
    }
}

// --- what kind of thing an effect is --------------------------------------------------------------------------------------

// A subaction's motion name says which move or action it is (the game's own naming: AttackS4S, SpecialAirHi, ...).
static const char *move_of(const char *what)
{
    static const struct { const char *pre, *group; } k[] = {
        { "Attack11", "jab" }, { "Attack12", "jab" }, { "Attack13", "jab" }, { "Attack100", "jab" }, { "AttackEnd", "jab" },
        { "AttackDash", "dash attack" }, { "AttackS3", "tilts" }, { "AttackHi3", "tilts" }, { "AttackLw3", "tilts" },
        { "AttackS4", "smash attacks" }, { "AttackHi4", "smash attacks" }, { "AttackLw4", "smash attacks" }, { "AttackAir", "aerials" },
        { "SpecialAirN", "neutral special" }, { "SpecialN", "neutral special" }, { "SpecialAirS", "side special" }, { "SpecialS", "side special" },
        { "SpecialAirHi", "up special" }, { "SpecialHi", "up special" }, { "SpecialAirLw", "down special" }, { "SpecialLw", "down special" },
        { "Final", "Final Smash" }, { "Appeal", "taunts" }, { "Win", "victory poses" }, { "Lose", "victory poses" }, { "Entry", "entrance" },
        { "Catch", "grabs and throws" }, { "Throw", "grabs and throws" }, { "Capture", "grabs and throws" }, { "Cliff", "ledge" },
        { "Guard", "shield and dodges" }, { "Escape", "shield and dodges" }, { "Item", "items" }, { "Swing", "items" }, { "Heavy", "items" },
        { "LightGet", "items" }, { "LightThrow", "items" }, { "Damage", "damage and knockdown" }, { "Down", "damage and knockdown" },
        { "Furafura", "damage and knockdown" }, { "Death", "KO and revival" }, { "Rebirth", "KO and revival" },
        { "Jump", "movement" }, { "Dash", "movement" }, { "Run", "movement" }, { "Walk", "movement" }, { "Landing", "movement" }, { "Turn", "movement" },
        { "Squat", "movement" }, { "Pass", "movement" }, { "Wait", "movement" }, { "Fall", "movement" }, { "Glide", "movement" },
        { "Ladder", "movement" }, { "Swim", "movement" }, { "Stop", "movement" }, { "Brake", "movement" },
    };
    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++)
        if (!strncmp(what, k[i].pre, strlen(k[i].pre))) return k[i].group;
    return NULL;
}

// Which move group wins when an effect is spawned in several: the most specific first.
static int move_rank(const char *g)
{
    static const char *const order[] = { "Final Smash", "neutral special", "side special", "up special", "down special", "smash attacks", "aerials",
                                         "tilts", "jab", "dash attack", "grabs and throws", "entrance", "taunts", "victory poses", "items", "ledge",
                                         "shield and dodges", "damage and knockdown", "KO and revival", "movement" };
    for (int i = 0; i < (int)(sizeof order / sizeof order[0]); i++)
        if (!strcmp(order[i], g)) return i;
    return 99;
}

// The kind a word of the effect's own name says (effects.roles `word <Word>[,<Word>...] | <group>`; the first line that matches).
static const char *kind_of_name(const FxRoles *r, const char *name)
{
    for (u32 i = 0; i < r->nword; i++) {
        char words[96];
        snprintf(words, sizeof words, "%s", r->word[i].a);
        for (char *t = strtok(words, ","); t; t = strtok(NULL, ","))
            if (strlen(t) <= 3 ? strstr(name, t) != NULL : strcasestr(name, t) != NULL) return r->word[i].b;   // (a short word as written: "Hit", not "white")
    }
    return NULL;
}

static void append(char *dst, size_t n, const char *s)
{
    size_t l = strlen(dst);
    if (!*s || l + 3 >= n) return;
    snprintf(dst + l, n - l, "%s%s", l ? "; " : "", s);
}

typedef struct Ctx {
    BrawlAssetCat *c;
    u32 cap;
    Bank *bank;
    u32 nbank;
} Ctx;

static const u32 *nefls_of(const char *path, void *u)
{
    Ctx *x = u;
    for (u32 i = 0; i < x->nbank; i++)
        if (!strcasecmp(x->bank[i].path, path)) return &x->bank[i].n;
    return NULL;
}

static BrawlAsset *push(Ctx *x)
{
    if (x->c->n >= x->cap) {
        x->cap = x->cap ? x->cap * 2 : x->c->n + 4096;
        x->c->e = realloc(x->c->e, sizeof *x->c->e * x->cap);
    }
    BrawlAsset *e = &x->c->e[x->c->n++];
    memset(e, 0, sizeof *e);
    e->bone = -1;
    return e;
}

static int cmp_gid(const void *a, const void *b)
{
    const Spawn *s = a, *t = b;
    return s->gid < t->gid ? -1 : s->gid > t->gid;
}

void brawl_assets_fx_index(BrawlAssetCat *c, char *const *files, u32 nfiles, const char *roles_dir, const char *const *stage_names, u32 nstage)
{
    FxRoles r;
    roles_load(&r, roles_dir);
    Ctx x = { c, c->n, NULL, 0 };
    // the banks
    for (u32 i = 0; i < nfiles; i++) {
        const char *p = files[i];
        if (strncasecmp(p, "effect/", 7) || strlen(p) < 5 || strcasecmp(p + strlen(p) - 4, ".pac")) continue;
        if (!(x.nbank & 63)) x.bank = realloc(x.bank, sizeof *x.bank * (x.nbank + 64));
        Bank *bk = &x.bank[x.nbank];
        memset(bk, 0, sizeof *bk);
        snprintf(bk->path, sizeof bk->path, "%s", p);
        const char *base = strrchr(p, '/');
        snprintf(bk->stem, sizeof bk->stem, "%s", base ? base + 1 : p);
        bk->stem[strcspn(bk->stem, ".")] = 0;
        bk->file = brawl_assets_fx_file(p);
        if (!bank_load(bk)) continue;
        bank_owner(bk, &r, stage_names, nstage);
        x.nbank++;
    }
    // the scripts
    Spawns sp;
    memset(&sp, 0, sizeof sp);
    static Learn L;
    L.n = 0;
    scan_common(&sp);
    for (int i = 0; i < BRAWL_NTOTALFIGHTERS; i++) {
        const BrawlFighterFiles *ff = brawl_fighter_at(i);
        if (ff->kind == 0x10) continue;   // (Nana runs Popo's moveset)
        if (ff->mod && !brawl_fighter_available(ff)) continue;
        const KV *fn = kv_find(r.fighter, r.nfighter, ff->dir);
        scan_fighter(ff, fn ? fn->b : ff->name, &sp, &L);
    }
    scan_kirby_copies(files, nfiles, &r, &sp, &L);
    scan_enemies(&sp, &r, files, nfiles, &L, nefls_of, &x);
    for (u32 k = 0; k < r.nfiles; k++) {   // (effects.roles `file` lines: numbers neither our code nor the scan knows)
        char why[96];
        snprintf(why, sizeof why, "effects.roles: %s", r.files[k].c);
        learn(&L, (s32)strtol(r.files[k].a, NULL, 0), r.files[k].b, why);
    }
    for (u32 k = 0; k < L.n; k++)
        for (u32 i = 0; i < x.nbank; i++)
            if (!strcasecmp(x.bank[i].path, L.l[k].bank) && x.bank[i].file < 0) {
                x.bank[i].file = L.l[k].file;
                snprintf(x.bank[i].learned, sizeof x.bank[i].learned, "%s", L.l[k].why);
            }
    qsort(sp.s, sp.n, sizeof *sp.s, cmp_gid);
    // the file numbers learned, and those no bank answers to (SM_ASSETS_FXLOG=1: for research)
    for (u32 k = 0; k < L.n && getenv("SM_ASSETS_FXLOG"); k++) fprintf(stderr, "fxlog: learned file 0x%X = %s (%s)\n", L.l[k].file, L.l[k].bank, L.l[k].why);
    if (getenv("SM_ASSETS_FXLOG"))
        for (u32 i = 0; i < sp.n; i++) {
            s32 fl = (s32)(sp.s[i].gid >> 16);
            bool known = false;
            for (u32 b = 0; b < x.nbank && !known; b++) known = x.bank[b].file == fl;
            if (!known) fprintf(stderr, "fxlog: graphic 0x%X (file 0x%X) from %s %s: no bank\n", sp.s[i].gid, fl, sp.s[i].who, sp.s[i].what);
        }
    // the entries
    u32 first_fx = c->n;
    for (u32 b = 0; b < x.nbank; b++) {
        Bank *bk = &x.bank[b];
        for (u32 i = 0; i < bk->n; i++) {
            const Efls *ee = &bk->e[i];
            if (!ee->name[0] && ee->model < 0) continue;   // an empty slot
            u32 gid = bk->file >= 0 ? (u32)bk->file << 16 | i : 0xFFFFFFFFu;
            // its spawns (the sorted list's run for this graphic)
            u32 lo = 0, hi = sp.n;
            while (lo < hi) {
                u32 m = (lo + hi) / 2;
                if (sp.s[m].gid < gid) lo = m + 1;
                else hi = m;
            }
            u32 ns = 0;
            while (bk->file >= 0 && lo + ns < sp.n && sp.s[lo + ns].gid == gid) ns++;
            const KV *code = NULL;
            for (u32 k = 0; k < r.ncode && !code; k++)
                if (r.code[k].file == bk->file && r.code[k].index == (s32)i) code = &r.code[k];
            const char *nm = ee->name[0] ? ee->name : ee->mname[0] ? ee->mname : "(unnamed)";
            const KV *byname = NULL;
            for (u32 k = 0; k < r.nname && !byname; k++) {
                char pre[96];
                snprintf(pre, sizeof pre, "%s", r.name[k].a);
                char *sp2 = strchr(pre, ' ');
                if (!sp2) continue;
                *sp2 = 0;
                const char *word = sp2 + 1;
                size_t wl = strlen(word);
                bool star = wl && word[wl - 1] == '*';
                if (!strcasecmp(pre, bk->stem) && (star ? !strncmp(nm, word, wl - 1) : !strcmp(nm, word))) byname = &r.name[k];
            }
            BrawlAsset *e = push(&x);
            e->type = BASSET_EFFECT;
            e->nclips = 1;   // (its replay: app/asset_brawl_fx.h)
            e->kind = BASSET_KIND_EFFECT;
            snprintf(e->file, sizeof e->file, "%s", bk->path);
            snprintf(e->node, sizeof e->node, "efls/%u", i);
            snprintf(e->model, sizeof e->model, "%s", ee->mname);
            snprintf(e->role, sizeof e->role, "effect");
            snprintf(e->name, sizeof e->name, "%s", nm);
            const char *owner = bk->owner, *kind = NULL;
            char ref[192] = "", note[320] = "";
            if (code) {
                owner = code->b, kind = code->c;
                e->evidence = BASSET_EV_TRACED;
                snprintf(ref, sizeof ref, "%s", code->e);
                append(note, sizeof note, code->d);
            }
            if (ns) {
                // the move its spawns say it is part of, the most specific first (a special before a throw, a throw before walking: move_rank);
                // the shared bank's effects, run by every fighter, by what their name says where it says something
                const char *best = NULL;
                for (u32 k = 0; k < ns; k++) {
                    const char *g = move_of(sp.s[lo + k].what);
                    if (g && (!best || move_rank(g) < move_rank(best))) best = g;
                }
                const char *named = kind_of_name(&r, nm);
                if (!kind && bk->file == 0 && named) kind = named;
                if (!kind) kind = best ? best : named ? named : sp.s[lo].what[0] ? "other actions" : "scripts (not attributed)";
                if (!code) {
                    e->evidence = BASSET_EV_TRACED;
                    snprintf(ref, sizeof ref, "%s: PSA 11 %02X graphic 0x%X", sp.s[lo].where, sp.s[lo].code, gid);
                }
                char buf[160];
                u32 shown = 0;
                for (u32 k = 0; k < ns && shown < MAX_SPAWN_NOTE; k++) {
                    const Spawn *s = &sp.s[lo + k];
                    if (!s->what[0] && ns > 1) continue;   // (the scan's find; a walked script names the same)
                    snprintf(buf, sizeof buf, "%s %s", s->who, s->what[0] ? s->what : "(its archive)");
                    append(note, sizeof note, buf);
                    shown++;
                }
                if (ns > shown) {
                    snprintf(buf, sizeof buf, "+%u more spawns", ns - shown);
                    append(note, sizeof note, buf);
                }
            }
            if (!kind) {   // the same emitter and model as an earlier entry of the bank (a table padded with copies: ef_FinFox's 87 PtcFinFoxAct01)
                for (u32 k = 0; k < i && !kind; k++)
                    if (bk->e[k].model == ee->model && !strcmp(bk->e[k].name, ee->name) && (ee->name[0] || ee->model >= 0)) {
                        kind = "repeated table entries";
                        e->evidence = BASSET_EV_INFERRED;
                        snprintf(ref, sizeof ref, "%s entry %u: the same emitter and model as entry %u", bk->path, i, k);
                    }
            }
            if (!kind && byname) {
                owner = byname->b, kind = byname->c;
                e->evidence = BASSET_EV_INFERRED;
                snprintf(ref, sizeof ref, "%s entry %u: its name %s (%s)", bk->path, i, nm, byname->d[0] ? byname->d : "effects.roles");
            }
            if (!kind) {
                kind = kind_of_name(&r, nm);
                if (kind) {
                    e->evidence = BASSET_EV_INFERRED;
                    snprintf(ref, sizeof ref, "%s entry %u: its name %s (nothing we read spawns it)", bk->path, i, nm);
                }
            }
            if (!kind) {
                kind = "not yet understood";
                e->evidence = BASSET_EV_UNKNOWN;
                snprintf(ref, sizeof ref, "%s entry %u: nothing we read spawns it; its name says nothing we know", bk->path, i);
            }
            if (!strcmp(kind, "not yet understood")) e->role[0] = 0;
            snprintf(e->group, sizeof e->group, "Effects/%s/%s", owner, kind);
            snprintf(e->ref, sizeof e->ref, "%s", ref);
            char buf[160];
            if (bk->file >= 0) {
                snprintf(buf, sizeof buf, "graphic 0x%X%s%s%s", gid, bk->learned[0] ? " (" : "", bk->learned, bk->learned[0] ? ": inferred)" : "");
                append(note, sizeof note, buf);
            }
            if (ee->model >= 0) {
                snprintf(buf, sizeof buf, "model %s (2.%d)", ee->mname[0] ? ee->mname : "?", ee->model);
                append(note, sizeof note, buf);
            }
            if (!ee->name[0]) append(note, sizeof note, "a model alone, no emitter");
            snprintf(e->note, sizeof e->note, "%s", note);
        }
    }
    // the banks' models: under their bank's owner, with the entries that draw them. Every effect model (a bank's, a stage file's or a
    // level's effect archive's) is a model asset now: the effect that plays it is its EFLS entry (role "effect" kept)
    for (u32 i = 0; i < first_fx; i++) {
        BrawlAsset *m = &c->e[i];
        bool was_fx = m->kind == BASSET_KIND_EFFECT;
        if (was_fx) m->kind = m->nclips ? BASSET_KIND_ANIMATED : BASSET_KIND_MODEL;
        if (m->type != BASSET_MODEL || !was_fx || strncasecmp(m->file, "effect/", 7)) continue;
        for (u32 b = 0; b < x.nbank; b++) {
            Bank *bk = &x.bank[b];
            if (strcmp(bk->path, m->file)) continue;
            snprintf(m->group, sizeof m->group, "Effects/%s/effect models", bk->owner);
            s32 mi = -1;
            sscanf(m->arcpath, "2.%d", &mi);
            char buf[64], list[160] = "";
            u32 nuse = 0;
            for (u32 k = 0; k < bk->n; k++)
                if (bk->e[k].model == mi && mi >= 0) {
                    if (nuse++ < 8) snprintf(buf, sizeof buf, "%s%u", list[0] ? ", " : "", k), strncat(list, buf, sizeof list - strlen(list) - 1);
                }
            if (nuse) {
                snprintf(buf, sizeof buf, "drawn by EFLS entr%s ", nuse > 1 ? "ies" : "y");
                char t[200];
                snprintf(t, sizeof t, "%s%s%s", buf, list, nuse > 8 ? ", ..." : "");
                append(m->note, sizeof m->note, t);
            } else {
                append(m->note, sizeof m->note, "no EFLS entry draws it");
            }
            break;
        }
    }
    for (u32 b = 0; b < x.nbank; b++) free(x.bank[b].e);
    free(x.bank);
    free(sp.s);
    roles_free(&r);
}
