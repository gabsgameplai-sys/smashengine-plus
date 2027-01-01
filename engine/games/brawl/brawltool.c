// brawltool — inspect Brawl disc data through the importer.
//   brawltool GAME info                     game id, revision
//   brawltool GAME ls [FILTER]              list the disc's files
//   brawltool GAME extract PATH OUT [I/J..] write one file to OUT (may be inside or outside the repo); with I/J..,
//                                          that ARC child (then its nested ARC's child J ...), decompressed
//   brawltool GAME arc PATH                 an ARC archive's children (nested ARCs indented)
//   brawltool GAME fighter NAME             moveset header, table sizes and attributes (NAME: fox, marth...)
//   brawltool GAME common                   Fighter.pac dataCommon header and parameter arrays
//   brawltool GAME skeleton NAME            MDL0 bones of costume 00 (index, parent, rest pose); TransN
//   brawltool GAME subactions NAME          subaction table: animation, flags, blend frames, clip length
//   brawltool GAME clip NAME SUB [JOINT]    decode one subaction's (index or animation name) CHR0: header,
//                                          tracks, and JOINT's translation per frame (default TransN)
//   brawltool GAME hurtboxes NAME           the misc section's hurtboxes (bone, offset, stretch, radius, flags)
//   brawltool GAME pose NAME SUB FRAME [BONE...]  bone matrices (model space, root = identity) of the
//                                          subaction's motion at FRAME; every bone unless listed
//   brawltool GAME artpose NAME GROUP MOTION FRAME [BONE...]  an article's model (the Etc ARC's group: brawl_files.h)
//                                          posed by its MOTION-th CHR0 (-1 rest) at FRAME, root = identity
//   brawltool GAME clips NAME               decode every CHR0 in the motion file; one line each
//   brawltool GAME restsweep NAME [VS|-] [BONE..]  bones each CHR0 moves off the rest skeleton, whether that is drawn (flag 0x10), keyed on VS's
//   brawltool GAME script NAME SUB [THREAD] a subaction's script (THREAD main|gfx|sfx|other, default main)
//                                          as core IR; SUB is an index or animation name
//   brawltool GAME articles NAME [N]        the data header's article structs (word, id, group, bone, counts) and, for article N,
//                                          its actions' and subactions' scripts (main, gfx, sfx; the engine's own reading)
//   brawltool GAME section [NAME]           Fighter.pac's named sections, or one of them as a script
//                                          (statusAnimCmdGroup_CHK_GROUND, statusAnimCmdPre_Wait, ...)
//   brawltool GAME action NAME ID [exit]    an action's entry (or exit) script; IDs below 0x112 are
//                                          Fighter.pac's common actions
//   brawltool GAME stage NAME               a stage's collision as core Stage lines (NAME as on the disc:
//                                          FINAL, BATTLEFIELD), its points, blast zone and camera
//   brawltool GAME check                    compare imported data with values the Dolphin probe logged
//                                          (tests/brawl/*_movement.txt runs); PASS/FAIL per item
//   brawltool GAME scripts [NAME]           translate every script of one fighter, or of all fighters and
//                                          Fighter.pac; report decode problems and unknown events
//
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_adventure.h"
#include "brawl_arc.h"
#include "brawl_disc.h"
#include "brawl_enemy.h"
#include "brawl_fighter.h"
#include "brawl_fighters.h"
#include "brawl_files.h"
#include "brawl_game.h"
#include "brawl_script.h"
#include "brawl_skel.h"
#include "brawl_stage.h"
#include "gen/brawl_data.h"

typedef struct Ctx {
    BrawlDisc *disc;
    BrawlFs fs;
    DataArena arena;
} Ctx;

static u8 *read_file(Ctx *c, const char *path, u32 *n)
{
    u8 *b = brawl_fs_read(&c->fs, path, n);
    if (!b) fprintf(stderr, "brawltool: no %s\n", path);
    return b;
}

static void print_entry(const char *path, u32 size, bool is_dir, void *user)
{
    const char *filter = user;
    if (filter && !strstr(path, filter)) return;
    if (is_dir) printf("%s/\n", path);
    else printf("%10u  %s\n", size, path);
}

static void print_arc(const BrawlArc *a, int depth)
{
    printf("%*sARC \"%s\"%s, %u children\n", depth * 2, "", a->name, a->was_compressed ? " (compressed)" : "",
           a->nchildren);
    for (u32 i = 0; i < a->nchildren; i++) {
        const BrawlArcChild *ch = &a->child[i];
        printf("%*s[%u] type %d index %d group %u redirect %d size %u tag \"%s\"%s\n", depth * 2 + 2, "", i, ch->type,
               ch->index, ch->group, ch->redirect, ch->size, ch->tag,
               ch->data && brawl_is_compressed(ch->data, ch->size) ? " (compressed)" : "");
        if (!strcmp(ch->tag, "ARC")) {
            u8 *owned;
            u32 n;
            const u8 *b = brawl_arc_child_bytes(a, i, &n, &owned);
            BrawlArc sub;
            if (b && brawl_arc_parse(b, n, &sub)) {
                print_arc(&sub, depth + 2);
                brawl_arc_free(&sub);
            }
            free(owned);
        }
    }
}

static int cmd_arc(Ctx *c, const char *path)
{
    u32 n;
    u8 *b = read_file(c, path, &n);
    if (!b) return 1;
    BrawlArc a;
    if (!brawl_arc_parse(b, n, &a)) { fprintf(stderr, "brawltool: %s is not an ARC\n", path); free(b); return 1; }
    print_arc(&a, 0);
    brawl_arc_free(&a);
    free(b);
    return 0;
}

// --- adventure: a Subspace level's placement data (brawl_adventure.h) ----------------------------------------------------

// The first MDL0 name of each of the level archive's type-2 children (model data index -> name), "" when absent.
static void adv_model_names(const BrawlArc *pac, char (*name)[48], u32 max)
{
    for (u32 i = 0; i < max; i++) name[i][0] = 0;
    for (u32 i = 0; i < pac->nchildren; i++) {
        if (pac->child[i].redirect >= 0) continue;
        u8 *own = NULL;
        u32 sz;
        const u8 *d = brawl_arc_child_bytes(pac, i, &sz, &own);
        BrawlArc in;
        if (d && sz > 4 && !memcmp(d, "ARC", 3) && brawl_arc_parse(d, sz, &in)) {
            for (u32 k = 0; k < in.nchildren; k++) {
                const BrawlArcChild *c = &in.child[k];
                if (c->redirect >= 0 || c->type != 2 || c->index < 0 || (u32)c->index >= max) continue;
                u8 *o2 = NULL;
                u32 s2;
                const u8 *b = brawl_arc_child_bytes(&in, k, &s2, &o2);
                BrawlBres br;
                const char *nm = NULL;
                u32 ms;
                if (b && s2 > 4 && !memcmp(b, "bres", 4) && brawl_bres_open(&br, b, s2) && brawl_bres_file(&br, "3DModels(NW4R)", 0, &nm, &ms) && nm)
                    snprintf(name[c->index], sizeof name[0], "%s", nm);
                free(o2);
            }
            brawl_arc_free(&in);
        }
        free(own);
    }
}

// adventure_common.arc's step-jump table for a level number (child 3 "jump", type-1 child <level>).
static u32 adv_jumps(Ctx *c, int level, BrawlAdvJump *out, u32 max)
{
    u32 n;
    u8 *b = brawl_fs_read(&c->fs, "stage/adventure/adventure_common.arc", &n);
    if (!b) return 0;
    BrawlArc a;
    u32 w = 0;
    if (brawl_arc_parse(b, n, &a)) {
        for (u32 i = 0; i < a.nchildren && !w; i++) {
            u8 *own = NULL;
            u32 sz;
            const u8 *d = a.child[i].redirect < 0 ? brawl_arc_child_bytes(&a, i, &sz, &own) : NULL;
            BrawlArc j;
            if (d && sz > 4 && !memcmp(d, "ARC", 3) && brawl_arc_parse(d, sz, &j)) {
                if (!strcmp(j.name, "jump")) {
                    int k = brawl_arc_find(&j, 1, level);
                    u8 *o2 = NULL;
                    u32 s2;
                    const u8 *t = k >= 0 ? brawl_arc_child_bytes(&j, (u32)k, &s2, &o2) : NULL;
                    if (t) w = brawl_adv_jumps(t, s2, out, max);
                    free(o2);
                }
                brawl_arc_free(&j);
            }
            free(own);
        }
        brawl_arc_free(&a);
    }
    free(b);
    return w;
}

static void adv_print_level(Ctx *c, const char *path, const char *only, bool all)
{
    u32 n;
    u8 *b = read_file(c, path, &n);
    if (!b) return;
    BrawlArc pac;
    BrawlAdvLevel l;
    char err[128];
    if (!brawl_arc_parse(b, n, &pac)) { fprintf(stderr, "brawltool: %s is not an ARC\n", path); free(b); return; }
    free(b);
    if (!brawl_adv_level_open(&pac, &l, err, sizeof err)) { printf("%s: %s\n", path, err); brawl_arc_free(&pac); return; }
    static char name[256][48];
    adv_model_names(&pac, name, 256);
    const char *stem = strrchr(path, '/');
    stem = stem ? stem + 1 : path;
    BrawlAdvJump jump[64];
    u32 nj = adv_jumps(c, (stem[0] - '0') * 10 + (stem[1] - '0'), jump, 64);
    printf("%s: %u records (%u of unknown tags), %u enemy generators, %u doors; %u step jumps for level %.2s\n", path, (unsigned)l.nrec,
           (unsigned)l.unknown_tags, (unsigned)l.nspawn, (unsigned)l.ndoor, (unsigned)nj, stem);
    for (u32 i = 0; i < l.nrec; i++) {
        const BrawlAdvRec *r = &l.rec[i];
        if (only && strncmp(r->tag, only, 4)) continue;
        if (!all && !only && (!r->type || r->model < 0) && memcmp(r->tag, "GEG1", 4)) continue;
        printf("  %s %-3u b%u %-34s %-24s", r->tag, (unsigned)r->index, (unsigned)r->bloc, r->type ? r->type->cls : "?", r->type ? r->type->role : "");
        if (r->model >= 0) printf(" model %d %s", r->model, name[r->model]);
        if (r->coll >= 0) printf(" coll %d", r->coll);
        if (r->path >= 0) printf(" path %d %s", r->path, name[r->path]);
        if (r->has_pos) printf(" at (%g, %g) rot %g", (double)r->x, (double)r->y, (double)r->rot);
        for (u32 k = 0; k < l.ndoor; k++)
            if (l.door[k].rec == i) {
                printf(" jump %08X", (unsigned)l.door[k].jump);
                for (u32 q = 0; q < nj; q++)
                    if (jump[q].from == l.door[k].jump) printf(" -> %08X %s", (unsigned)jump[q].to, jump[q].name);
            }
        // a generator object (GENC, grAdventureEnemyCreator; research/brawl/subspace.md section 29, claim brawl.adv.enemy-creator): its hit points (+0x90), the trigger
        // it sets while it is on screen and clears when it breaks (+0xA0: the GEG1 records on that trigger are what it spawns), the one it sets when it breaks (+0x9C),
        // the one that makes it valid (+0xA4), and the spawns' offset from it (+0x70 / +0x74)
        if (!memcmp(r->tag, "GENC", 4) && r->size >= 0xAC) {
            u32 on = (u32)be_s32(r->data + 0xA0), brk = (u32)be_s32(r->data + 0x9C), val = (u32)be_s32(r->data + 0xA4);
            printf(" hp %d spawns at +(%g, %g) trigger %04X (broken %04X, valid %04X):", (int)(s16)((r->data[0x90] << 8) | r->data[0x91]),
                   (double)be_f32(r->data + 0x70), (double)be_f32(r->data + 0x74), (unsigned)(on >> 16), (unsigned)(brk >> 16), (unsigned)(val >> 16));
            for (u32 k = 0; k < l.nspawn; k++)
                if ((l.spawn[k].trigger >> 16) == (on >> 16) && (on >> 16))
                    printf(" GEG1 %u kind %u x%u (first after %g + %g x rand, refilled %g after a defeat, chance %g)", (unsigned)l.rec[l.spawn[k].rec].index,
                           (unsigned)l.spawn[k].kind, (unsigned)l.spawn[k].count, (double)l.spawn[k].delay, (double)l.spawn[k].delay_rand, (double)l.spawn[k].respawn,
                           (double)l.spawn[k].respawn_chance);
        }
        for (u32 k = 0; k < l.nspawn; k++)
            if (l.spawn[k].rec == i) {
                const BrawlAdvSpawn *s = &l.spawn[k];
                printf(" kind %u %s x%u at (%g, %g, %g) trigger %08X min tier %u", (unsigned)s->kind, s->kind < 64 ? l.enemy[s->kind] : "",
                       (unsigned)s->count, (double)s->x, (double)s->y, (double)s->z, (unsigned)s->trigger, (unsigned)s->min_level);
            }
        printf("\n");
        if (only && (!strncmp(only, "EPBM", 4) || !strncmp(only, "EPSP", 4) || !strncmp(only, "GENC", 4) || !strncmp(only, "GEG1", 4))) {   // (a generator's per-spawn data, the generator objects and records: the words, big-endian; floats beside the ones that read as one)
            for (u32 o = 0; o + 4 <= r->size; o += 4) {
                u32 v = ((u32)r->data[o] << 24) | ((u32)r->data[o + 1] << 16) | ((u32)r->data[o + 2] << 8) | r->data[o + 3];
                f32 f;
                memcpy(&f, &v, 4);
                if (v) printf("      +%02x %08x %g\n", (unsigned)o, (unsigned)v, (double)f);
            }
        }
    }
    brawl_adv_level_free(&l);
    brawl_arc_free(&pac);
}

// A level laid out as an SVG (x right, y up): its collision lines (the level archive's type-1 child 2, brawl_stage.h's format; floors dark,
// walls and ceilings grey, bone-bound objects left out), each record with a position at it (labelled with its tag and model), the enemy
// generators (red, with the enemy and count) and the doors (blue, with their jump). A check of the decode, not a renderer.
static int adv_svg(Ctx *c, const char *path, const char *out)
{
    u32 n;
    u8 *b = read_file(c, path, &n);
    BrawlArc pac;
    if (!b || !brawl_arc_parse(b, n, &pac)) { free(b); return 1; }
    free(b);
    BrawlAdvLevel l;
    char err[64];
    if (!brawl_adv_level_open(&pac, &l, err, sizeof err)) { fprintf(stderr, "brawltool: %s: %s\n", path, err); brawl_arc_free(&pac); return 1; }
    static char name[256][48];
    adv_model_names(&pac, name, 256);
    // the collision data
    u8 *coll = NULL;
    u32 ncoll = 0;
    for (u32 i = 0; i < pac.nchildren && !coll; i++) {
        u8 *own = NULL;
        u32 sz;
        const u8 *d = pac.child[i].redirect < 0 ? brawl_arc_child_bytes(&pac, i, &sz, &own) : NULL;
        BrawlArc in;
        if (d && sz > 4 && !memcmp(d, "ARC", 3) && brawl_arc_parse(d, sz, &in)) {
            int k = brawl_arc_find(&in, 1, 2);
            u8 *o2 = NULL;
            u32 s2;
            const u8 *cd = k >= 0 && brawl_arc_find(&in, 1, 5) >= 0 ? brawl_arc_child_bytes(&in, (u32)k, &s2, &o2) : NULL;
            if (cd && s2 > 0x28) coll = malloc(s2), memcpy(coll, cd, s2), ncoll = s2;
            free(o2);
            brawl_arc_free(&in);
        }
        free(own);
    }
    f32 x0 = 1e30F, x1 = -1e30F, y0 = 1e30F, y1 = -1e30F;
#define GROW(x, y) do { if ((x) < x0) x0 = (x); if ((x) > x1) x1 = (x); if ((y) < y0) y0 = (y); if ((y) > y1) y1 = (y); } while (0)
    u32 npt = 0, npl = 0, ptoff = 0, ploff = 0, nobj = 0, objoff = 0;
    u8 *bound = NULL;   // points of bone-bound objects
    if (coll) {
        npt = be_u16(coll), npl = be_u16(coll + 2), nobj = be_u16(coll + 4);
        ptoff = be_u32(coll + 8), ploff = be_u32(coll + 12), objoff = be_u32(coll + 16);
        if (ptoff + npt * 8 > ncoll || ploff + npl * 16 > ncoll || objoff + nobj * 0x6C > ncoll) npt = npl = nobj = 0;
        bound = calloc(npt ? npt : 1, 1);
        for (u32 o = 0; o < nobj; o++) {
            const u8 *ob = coll + objoff + o * 0x6C;
            if (!ob[0x2C]) continue;   // no model name: not bound
            u32 fp = be_u16(ob + 0x24), cnt = be_u16(ob + 0x26);
            for (u32 q = fp; q < fp + cnt && q < npt; q++) bound[q] = 1;
        }
        for (u32 i = 0; i < npt; i++)
            if (!bound[i]) GROW(be_f32(coll + ptoff + i * 8), be_f32(coll + ptoff + i * 8 + 4));
    }
    for (u32 i = 0; i < l.nrec; i++)
        if (l.rec[i].has_pos && l.rec[i].bloc != BADV_BLOC_SOUND) GROW(l.rec[i].x, l.rec[i].y);
    if (x0 > x1) x0 = -100, x1 = 100, y0 = -100, y1 = 100;
    f32 pad = 40, sc = 1600.0F / (x1 - x0 + 2 * pad > 1 ? x1 - x0 + 2 * pad : 1);
    if (sc > 4) sc = 4;
    f32 W = (x1 - x0 + 2 * pad) * sc, H = (y1 - y0 + 2 * pad) * sc;
#define SX(x) (((x) - x0 + pad) * sc)
#define SY(y) ((y1 - (y) + pad) * sc)
    FILE *f = fopen(out, "w");
    if (!f) { fprintf(stderr, "brawltool: can't write %s\n", out); brawl_adv_level_free(&l); brawl_arc_free(&pac); free(coll); free(bound); return 1; }
    fprintf(f, "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%.0f\" height=\"%.0f\" font-family=\"sans-serif\" font-size=\"9\">\n", (double)W, (double)H + 20);
    fprintf(f, "<rect width=\"100%%\" height=\"100%%\" fill=\"#f4f2ec\"/>\n<text x=\"6\" y=\"%.0f\" font-size=\"12\">%s: %u records, %u enemy generators, %u doors"
               " (red: enemies, blue: doors, green: gimmicks; lines: collision)</text>\n", (double)H + 14, path, (unsigned)l.nrec, (unsigned)l.nspawn, (unsigned)l.ndoor);
    for (u32 i = 0; i < npl; i++) {
        const u8 *p = coll + ploff + i * 16;
        u32 a = be_u16(p), z = be_u16(p + 2), type = be_u16(p + 10);
        if (a >= npt || z >= npt || bound[a] || bound[z]) continue;
        f32 ax = be_f32(coll + ptoff + a * 8), ay = be_f32(coll + ptoff + a * 8 + 4), zx = be_f32(coll + ptoff + z * 8), zy = be_f32(coll + ptoff + z * 8 + 4);
        bool floor = type & 1, drop = p[12] & 1;
        fprintf(f, "<line x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" stroke=\"%s\" stroke-width=\"%s\"/>\n", (double)SX(ax), (double)SY(ay), (double)SX(zx),
                (double)SY(zy), floor ? (drop ? "#7a6a40" : "#222") : "#aaa", floor ? "2" : "1");
    }
    for (u32 i = 0; i < l.nrec; i++) {
        const BrawlAdvRec *r = &l.rec[i];
        if (!r->has_pos || r->bloc == BADV_BLOC_SOUND) continue;
        f32 x = SX(r->x), y = SY(r->y);
        const BrawlAdvSpawn *s = NULL;
        const BrawlAdvDoor *d = NULL;
        for (u32 k = 0; k < l.nspawn; k++) if (l.spawn[k].rec == i) s = &l.spawn[k];
        for (u32 k = 0; k < l.ndoor; k++) if (l.door[k].rec == i) d = &l.door[k];
        if (s) {
            char who[32];   // the enemy's archive name in this file, else its kind (adventure_common.arc's: the Primid is 23)
            if (s->kind < 64 && l.enemy[s->kind][0]) snprintf(who, sizeof who, "%s", l.enemy[s->kind] + 3);
            else snprintf(who, sizeof who, "kind %u", (unsigned)s->kind);
            fprintf(f, "<path d=\"M%.1f %.1f l-5 9 h10 z\" fill=\"#d33\"/><text x=\"%.1f\" y=\"%.1f\" fill=\"#a00\">%s x%u%s</text>\n", (double)x, (double)y - 9,
                    (double)x + 6, (double)y - 2, who, (unsigned)s->count, s->path >= 0 ? " (path)" : "");
        } else if (d) {
            fprintf(f, "<rect x=\"%.1f\" y=\"%.1f\" width=\"10\" height=\"16\" fill=\"#36c\"/><text x=\"%.1f\" y=\"%.1f\" fill=\"#139\">%s jump %08X</text>\n",
                    (double)x - 5, (double)y - 16, (double)x + 7, (double)y - 6, r->tag, (unsigned)d->jump);
        } else {
            fprintf(f, "<circle cx=\"%.1f\" cy=\"%.1f\" r=\"4\" fill=\"#2a2\"/><text x=\"%.1f\" y=\"%.1f\" fill=\"#161\">%s %s</text>\n", (double)x, (double)y, (double)x + 6,
                    (double)y + 3, r->tag, r->model >= 0 ? name[r->model] : "");
        }
    }
    fprintf(f, "</svg>\n");
    fclose(f);
    printf("wrote %s (%u collision lines, %u placed records)\n", out, (unsigned)npl, (unsigned)l.nrec);
#undef SX
#undef SY
#undef GROW
    free(coll), free(bound);
    brawl_adv_level_free(&l);
    brawl_arc_free(&pac);
    return 0;
}

static void adv_scan_entry(const char *path, u32 size, bool is_dir, void *user)
{
    (void)size;
    struct { char (*p)[64]; u32 n; } *s = user;
    if (is_dir || strncmp(path, "stage/adventure/", 16) || !strstr(path, ".pac") || s->n >= 400) return;
    snprintf(s->p[s->n++], 64, "%s", path);
}

// brawltool GAME adventure [LEVEL [TAG|-a|--svg OUT]]: one level's placements (LEVEL "060001" or a path) or its layout as an SVG, or, with no
// level, every level's counts.
static int cmd_adventure(Ctx *c, const char *level, const char *opt, const char *arg)
{
    if (level) {
        char path[96];
        if (strchr(level, '/')) snprintf(path, sizeof path, "%s", level);
        else snprintf(path, sizeof path, "stage/adventure/%s%s", level, strstr(level, ".pac") ? "" : ".pac");
        if (opt && !strcmp(opt, "--svg") && arg) return adv_svg(c, path, arg);
        bool all = opt && !strcmp(opt, "-a");
        adv_print_level(c, path, opt && !all ? opt : NULL, all);
        return 0;
    }
    static char paths[400][64];
    struct { char (*p)[64]; u32 n; } s = { paths, 0 };
    brawl_disc_walk(c->disc, adv_scan_entry, &s);
    u32 tot = 0, unk = 0, sp = 0, doors = 0, levels = 0, tags[128] = { 0 }, badsize = 0;
    for (u32 i = 0; i < s.n; i++) {
        u32 n;
        u8 *b = brawl_fs_read(&c->fs, paths[i], &n);
        BrawlArc pac;
        if (!b || !brawl_arc_parse(b, n, &pac)) { free(b); continue; }
        free(b);
        BrawlAdvLevel l;
        char err[64];
        if (brawl_adv_level_open(&pac, &l, err, sizeof err)) {
            levels++, tot += l.nrec, unk += l.unknown_tags, sp += l.nspawn, doors += l.ndoor;
            for (u32 k = 0; k < l.nrec; k++)
                for (u32 t = 0; t < brawl_adv_type_count() && t < 128; t++)
                    if (l.rec[k].type == brawl_adv_type_at(t)) tags[t]++, badsize += l.rec[k].type->size && l.rec[k].size != l.rec[k].type->size;
            brawl_adv_level_free(&l);
        }
        brawl_arc_free(&pac);
    }
    printf("%u level files with placements: %u records (%u of unknown tags, %u not of their tag's size), %u enemy generators, %u doors\n",
           (unsigned)levels, (unsigned)tot, (unsigned)unk, (unsigned)badsize, (unsigned)sp, (unsigned)doors);
    for (u32 t = 0; t < brawl_adv_type_count() && t < 128; t++)
        if (tags[t]) printf("  %s %5u  %s (%s)\n", brawl_adv_type_at(t)->tag, (unsigned)tags[t], brawl_adv_type_at(t)->cls, brawl_adv_type_at(t)->role);
    return 0;
}

static void print_fields(const u8 *p, const SmFieldDesc *f, const char *const *labels, int n)
{
    for (int i = 0; i < n; i++) {
        const u8 *q = p + f[i].offset;
        printf("  0x%03X %-42s ", f[i].offset, f[i].name);
        if (f[i].kind == SM_FIELD_F32) printf("%.9g", be_f32(q));
        else printf("%d", be_s32(q));
        if (labels && labels[i][0]) printf("   (%s)", labels[i]);
        putchar('\n');
    }
}

static bool load_fighter(Ctx *c, const BrawlFighterFiles *ff, BrawlFighterData *f)
{
    char path[256];
    snprintf(path, sizeof path, "fighter/%s/Fit%s.pac", ff->dir, ff->pac);
    u32 n;
    u8 *b = read_file(c, path, &n);
    if (!b) return false;
    bool ok = brawl_fighter_load(&c->arena, b, n, f);
    free(b);
    if (!ok) fprintf(stderr, "brawltool: %s is not a fighter moveset\n", path);
    return ok;
}

static int cmd_fighter(Ctx *c, const char *name)
{
    const BrawlFighterFiles *ff = brawl_fighter_by_name(name);
    if (!ff) { fprintf(stderr, "brawltool: unknown fighter %s\n", name); return 1; }
    BrawlFighterData f;
    if (!load_fighter(c, ff, &f)) return 1;
    printf("%s (ftKind 0x%02X): archive %u bytes, %u relocations (%u zero), %u sections, %u externals (%u call sites)\n",
           ff->name, ff->kind, f.ms.data_size, f.ms.nlookup, f.ms.nlookup_zero, f.ms.nsections, f.ms.nexternal,
           f.ms.nextref);
    for (u32 i = 0; i < f.ms.nsections; i++) printf("  section %-50s @%06x\n", f.ms.sec_name[i], f.ms.sec_addr[i] - f.ms.data);
    printf("data header:\n");
    for (int i = 0; i < BRAWL_FTDATA_WORDS; i++)
        printf("  %2d %-28s %08x%s size %u\n", i, kBrawlFtDataHeader[i], f.hdr_raw[i],
               f.hdr[i] ? "" : " (value)", f.hdr_size[i]);
    printf("subactions %u, actions %u\n", f.nsubactions, f.nactions);
    DataAddr at = brawl_fighter_attrs(&f);
    if (at) {
        printf("attributes:\n");
        print_fields(data_ptr(&c->arena, at), kBrawlAttrFields, kBrawlAttrLabels, SM_ARRAY_COUNT(kBrawlAttrFields));
    }
    brawl_fighter_free(&f);
    return 0;
}

static int cmd_common(Ctx *c)
{
    u32 n;
    u8 *b = read_file(c, "fighter/Fighter.pac", &n);
    if (!b) return 1;
    BrawlCommonData cd;
    bool ok = brawl_common_load(&c->arena, b, n, &cd);
    free(b);
    if (!ok) { fprintf(stderr, "brawltool: Fighter.pac has no dataCommon\n"); return 1; }
    printf("Fighter.pac: %u sections, %u common actions\n", cd.ms.nsections, cd.nactions);
    for (int i = 0; i < (int)cd.nhdr; i++)
        printf("  %2d %-22s @%06x size %u\n", i, kBrawlFtCommonHeader[i], cd.hdr[i] ? cd.hdr[i] - cd.ms.data : 0,
               cd.hdr_size[i]);
    brawl_common_free(&cd);
    return 0;
}


static const BrawlFighterFiles *fighter_arg(const char *name)
{
    const BrawlFighterFiles *ff = brawl_fighter_by_name(name);
    if (!ff) fprintf(stderr, "brawltool: unknown fighter %s\n", name);
    return ff;
}

static int cmd_hurtboxes(Ctx *c, const char *name)
{
    const BrawlFighterFiles *ff = fighter_arg(name);
    BrawlFighterData f;
    if (!ff || !load_fighter(c, ff, &f)) return 1;
    DataAddr hb[32];
    u32 n = brawl_fighter_hurtboxes(&c->arena, &f, hb, 32);
    printf("%s: %u hurtboxes\n", name, n);
    for (u32 i = 0; i < n; i++) {
        const u8 *p = data_ptr(&c->arena, hb[i]);
        u32 fl = be_u16(p + 0x1C);
        printf("  %2u bone %3u offset(%g %g %g) stretch(%g %g %g) radius %g zone %u region %u enabled %u\n", i, fl >> 7,
               be_f32(p), be_f32(p + 4), be_f32(p + 8), be_f32(p + 12), be_f32(p + 16), be_f32(p + 20), be_f32(p + 24),
               (fl >> 3) & 3, (fl >> 5) & 3, fl & 1);
    }
    brawl_fighter_free(&f);
    return 0;
}

static int cmd_skeleton(Ctx *c, const char *name)
{
    const BrawlFighterFiles *ff = fighter_arg(name);
    if (!ff) return 1;
    BrawlSkeleton sk;
    char path[256];
    if (!brawl_fighter_skeleton(&c->fs, ff, &sk, path, sizeof path)) { fprintf(stderr, "brawltool: no skeleton\n"); return 1; }
    printf("%s: model %s (MDL0 v%u), %u bones, TransN %d, TopN %d\n", path, sk.model, sk.mdl_version, sk.nbones,
           sk.trans_n, sk.top_n);
    for (u32 i = 0; i < sk.nbones; i++) {
        const BrawlBone *b = &sk.bone[i];
        printf("  %3u %-16s parent %3d  T(%.4g %.4g %.4g) R(%.4g %.4g %.4g) S(%.4g %.4g %.4g) flags %03x\n", i, b->name, b->parent,
               b->trans.x, b->trans.y, b->trans.z, b->rot_deg.x, b->rot_deg.y, b->rot_deg.z, b->scale.x, b->scale.y,
               b->scale.z, b->flags);
    }
    brawl_skeleton_free(&sk);
    return 0;
}

static const char *anim_flag_str(u8 f, char *buf)
{
    static const char *const k[8] = { "NoOut", "Loop", "MovesChar", "FixTrans", "FixRot", "FixScale", "OutFromStart", "0x80" };
    buf[0] = 0;
    for (int i = 0; i < 8; i++)
        if (f & (1 << i)) { if (buf[0]) strcat(buf, "|"); strcat(buf, k[i]); }
    return buf;
}

static int cmd_subactions(Ctx *c, const char *name)
{
    const BrawlFighterFiles *ff = fighter_arg(name);
    BrawlFighterData f;
    if (!ff || !load_fighter(c, ff, &f)) return 1;
    BrawlMotionFile m;
    bool have_m = brawl_motion_open(&c->fs, ff, &m);
    for (u32 i = 0; i < f.nsubactions; i++) {
        DataAddr e = brawl_subaction_flags(&c->arena, &f, i);
        const u8 *p = e ? data_ptr(&c->arena, e) : NULL;
        const char *anim = brawl_subaction_anim(&c->arena, &f, i);
        char fb[96];
        u32 sz;
        const u8 *chr = have_m ? brawl_motion_chr0(&m, anim, &sz) : NULL;
        printf("  %3u 0x%03X %-24s blend %2u  %-28s", i, i, anim[0] ? anim : "-", p ? p[0] : 0, p ? anim_flag_str(p[1], fb) : "");
        if (chr) printf(" frames %u%s", be_u16(chr + 0x1C), be_u32(chr + 0x20) ? " loop" : "");
        else if (anim[0]) printf(" (no CHR0)");
        putchar('\n');
    }
    if (have_m) brawl_motion_close(&m);
    brawl_fighter_free(&f);
    return 0;
}

static const char *const kCh[SM_CH_COUNT] = { "rotX", "rotY", "rotZ", "traX", "traY", "traZ", "scaX", "scaY", "scaZ" };

static void print_clip_info(const BrawlClipInfo *in)
{
    printf("CHR0 \"%s\" v%u: %u frames, %u nodes (%u mapped, %u unmapped), policy %u, patched %u, bad %u\n", in->name,
           in->version, in->frames, in->nodes, in->mapped, in->unmapped, in->policy, in->patched, in->bad);
    printf("  formats: const %u FVS32 %u FVS48 %u FVS96 %u CV8 %u CV16 %u CV32 %u; TransN moves: %s\n", in->fmt_count[0],
           in->fmt_count[1], in->fmt_count[2], in->fmt_count[3], in->fmt_count[4], in->fmt_count[5], in->fmt_count[6],
           in->trans_n_moves ? "yes" : "no");
}

static int cmd_clip(Ctx *c, const char *name, const char *sub, const char *joint_arg)
{
    const BrawlFighterFiles *ff = fighter_arg(name);
    BrawlFighterData f;
    if (!ff || !load_fighter(c, ff, &f)) return 1;
    const char *anim = sub;
    char *end;
    long idx = strtol(sub, &end, 0);
    if (!*end) anim = brawl_subaction_anim(&c->arena, &f, (u32)idx);
    BrawlMotionFile m;
    BrawlSkeleton sk;
    char path[256];
    if (!brawl_motion_open(&c->fs, ff, &m)) { fprintf(stderr, "brawltool: no motion file\n"); return 1; }
    bool have_sk = brawl_fighter_skeleton(&c->fs, ff, &sk, path, sizeof path);
    u32 sz;
    const u8 *chr = brawl_motion_chr0(&m, anim, &sz);
    if (!chr) { fprintf(stderr, "brawltool: no CHR0 \"%s\"\n", anim); return 1; }
    BrawlClipInfo in;
    const Clip *clip = brawl_clip_load(&m.bres, chr, sz, have_sk ? &sk : NULL, &in);
    if (!clip) { fprintf(stderr, "brawltool: bad CHR0\n"); return 1; }
    print_clip_info(&in);
    for (u16 i = 0; i < clip->ntracks; i++) {
        const AnimTrack *t = &clip->tracks[i];
        if (t->nseg <= 1) continue;
        printf("  track %3u %-14s %s: %u segs\n", t->joint, have_sk && t->joint < sk.nbones ? sk.bone[t->joint].name : "",
               kCh[t->channel], t->nseg);
    }
    s32 joint = joint_arg ? (s32)strtol(joint_arg, NULL, 0) : (have_sk ? sk.trans_n : 1);
    if (joint_arg && have_sk && brawl_skeleton_find(&sk, joint_arg) >= 0) joint = brawl_skeleton_find(&sk, joint_arg);
    printf("joint %d (%s) translation and scale per frame:\n", joint, have_sk && joint >= 0 && (u32)joint < sk.nbones ? sk.bone[joint].name : "?");
    for (int fr = 0; fr <= (int)clip->length; fr++) {
        f32 v[3];
        for (int a = 0; a < 3; a++) {
            const AnimTrack *t = anim_find_track(clip, (u16)joint, (u8)(SM_CH_TRA_X + a));
            v[a] = t ? anim_track_eval(t, (f32)fr) : (have_sk ? (&sk.bone[joint].trans.x)[a] : 0.0F);
        }
        f32 sc[3];
        for (int a = 0; a < 3; a++) {
            const AnimTrack *t = anim_find_track(clip, (u16)joint, (u8)(SM_CH_SCA_X + a));
            sc[a] = t ? anim_track_eval(t, (f32)fr) : 1.0F;
        }
        printf("  %3d  %10.5f %10.5f %10.5f   scale %9.5f %9.5f %9.5f\n", fr, v[0], v[1], v[2], sc[0], sc[1], sc[2]);
    }
    brawl_clip_free(clip);
    if (have_sk) brawl_skeleton_free(&sk);
    brawl_motion_close(&m);
    brawl_fighter_free(&f);
    return 0;
}

// An article's model posed by its motion (brawl_files.h BrawlArtFiles): the group's MDL0, its CHR0 number `motion`
// (-1 the rest pose), every bone (or the listed ones) at FRAME with the root at identity; the files' CHR0 names first.
static int cmd_artpose(Ctx *c, const char *name, int group, int motion, f32 frame, int nb, char **bones)
{
    const BrawlFighterFiles *ff = fighter_arg(name);
    BrawlArtFiles af;
    if (!ff || !brawl_art_files_open(&c->fs, ff, group, &af)) {
        fprintf(stderr, "brawltool: no article files for group %d\n", group);
        return 1;
    }
    BrawlSkeleton sk;
    if (!brawl_skeleton_load(&af.model, NULL, &sk)) {
        fprintf(stderr, "brawltool: no MDL0\n");
        brawl_art_files_close(&af);
        return 1;
    }
    int nchr = af.have_anim ? brawl_bres_count(&af.anim, "AnmChr(NW4R)") : 0;
    printf("model %s: %u bones; %d CHR0\n", sk.model, sk.nbones, nchr);
    const Clip *clip = NULL;
    for (int i = 0; i < nchr; i++) {
        const char *cn = NULL;
        u32 sz;
        const u8 *chr = brawl_bres_file(&af.anim, "AnmChr(NW4R)", i, &cn, &sz);
        const Clip *cl = chr ? brawl_clip_load(&af.anim, chr, sz, &sk, NULL) : NULL;
        printf("  chr0 %d %s: %g frames\n", i, cn ? cn : "?", cl ? (double)cl->length : -1.0);
        if (i == motion) clip = cl;
        else if (cl) brawl_clip_free(cl);
    }
    Skeleton core = brawl_skeleton_core(&sk);
    static Mat43 w[SM_MAX_BONES];
    u32 n = brawl_skel_pose_clip(&core, clip, frame, -1, false, NULL, w);
    printf("motion %d frame %g\n", motion, (double)frame);
    for (u32 i = 0; i < n; i++) {
        bool want = nb == 0;
        for (int k = 0; k < nb; k++)
            if ((u32)strtol(bones[k], NULL, 0) == i || !strcmp(bones[k], sk.bone[i].name)) want = true;
        if (!want) continue;
        const f32(*a)[3] = w[i].m;
        printf("%3u %-14s x(%9.5f %9.5f %9.5f) y(%9.5f %9.5f %9.5f) z(%9.5f %9.5f %9.5f) t(%9.5f %9.5f %9.5f)\n", i,
               sk.bone[i].name, a[0][0], a[0][1], a[0][2], a[1][0], a[1][1], a[1][2], a[2][0], a[2][1], a[2][2], a[3][0],
               a[3][1], a[3][2]);
    }
    if (clip) brawl_clip_free(clip);
    brawl_skeleton_free(&sk);
    brawl_art_files_close(&af);
    return 0;
}

// Every model of a costume-file group (King Dedede's Jet Hammer, group 4): its bones, and the group's CHR0 files
static int cmd_costmodels(Ctx *c, const char *name, int group)
{
    const BrawlFighterFiles *ff = fighter_arg(name);
    BrawlArtFiles af;
    if (!ff || !brawl_art_files_open_costume(&c->fs, ff, group, &af)) {
        fprintf(stderr, "brawltool: no costume files for group %d\n", group);
        return 1;
    }
    for (int k = 0, n = brawl_bres_count(&af.model, "3DModels(NW4R)"); k < n; k++) {
        const char *nm;
        u32 sz;
        brawl_bres_file(&af.model, "3DModels(NW4R)", k, &nm, &sz);
        BrawlSkeleton sk;
        if (!brawl_skeleton_load(&af.model, nm, &sk)) { printf("model %d %s: no skeleton\n", k, nm); continue; }
        printf("model %d %s: %u bones\n", k, nm, sk.nbones);
        for (u32 i = 0; i < sk.nbones; i++) printf("   %2u %-24s parent %d\n", i, sk.bone[i].name, (int)sk.bone[i].parent);
        brawl_skeleton_free(&sk);
    }
    for (int i = 0; i < 32; i++)
        if (af.have_anims[i]) {
            const char *cn = NULL;
            u32 sz;
            const u8 *chr = brawl_bres_file(&af.anims[i], "AnmChr(NW4R)", 0, &cn, &sz);
            printf("anim %d: %s %d chr0\n", i, cn ? cn : "?", brawl_bres_count(&af.anims[i], "AnmChr(NW4R)"));
            (void)chr;
        }
    brawl_art_files_close(&af);
    return 0;
}

static int cmd_pose(Ctx *c, const char *name, const char *sub, f32 frame, int nb, char **bones)
{
    const BrawlFighterFiles *ff = fighter_arg(name);
    BrawlFighterData f;
    if (!ff || !load_fighter(c, ff, &f)) return 1;
    const char *anim = sub;
    char *end;
    long idx = strtol(sub, &end, 0);
    u32 flags = 0;
    if (!*end) {
        anim = brawl_subaction_anim(&c->arena, &f, (u32)idx);
        DataAddr fl = brawl_subaction_flags(&c->arena, &f, (u32)idx);
        if (fl) flags = data_ptr(&c->arena, fl)[1];
    }
    BrawlMotionFile m;
    BrawlSkeleton sk;
    char path[256];
    if (!brawl_motion_open(&c->fs, ff, &m) || !brawl_fighter_skeleton(&c->fs, ff, &sk, path, sizeof path)) {
        fprintf(stderr, "brawltool: no motion file or skeleton\n");
        return 1;
    }
    u32 sz;
    const u8 *chr = anim && anim[0] ? brawl_motion_chr0(&m, anim, &sz) : NULL;
    const Clip *clip = chr ? brawl_clip_load(&m.bres, chr, sz, &sk, NULL) : NULL;
    if (flags & 0x10) brawl_clip_rest_translation(clip, &sk);   // (as the match loads it: claim brawl.anim.fixed-bone-trans)
    Skeleton core = brawl_skeleton_core(&sk);
    static Mat43 w[SM_MAX_BONES];
    u32 n = brawl_skel_pose_clip(&core, clip, frame, (s16)sk.trans_n, (flags & 0x04) != 0, NULL, w);
    printf("%s %s frame %g (anim flags 0x%02x)\n", name, anim ? anim : "-", frame, flags);
    for (u32 i = 0; i < n; i++) {
        bool want = nb == 0;
        for (int k = 0; k < nb; k++)
            if ((u32)strtol(bones[k], NULL, 0) == i || !strcmp(bones[k], sk.bone[i].name)) want = true;
        if (!want) continue;
        const f32(*a)[3] = w[i].m;
        printf("%3u %-12s x(%9.5f %9.5f %9.5f) y(%9.5f %9.5f %9.5f) z(%9.5f %9.5f %9.5f) t(%9.5f %9.5f %9.5f)\n", i,
               sk.bone[i].name, a[0][0], a[0][1], a[0][2], a[1][0], a[1][1], a[1][2], a[2][0], a[2][1], a[2][2], a[3][0],
               a[3][1], a[3][2]);
    }
    if (clip) brawl_clip_free(clip);
    brawl_skeleton_free(&sk);
    brawl_motion_close(&m);
    brawl_fighter_free(&f);
    return 0;
}

static int cmd_clips(Ctx *c, const char *name)
{
    const BrawlFighterFiles *ff = fighter_arg(name);
    if (!ff) return 1;
    BrawlMotionFile m;
    BrawlSkeleton sk;
    char path[256];
    if (!brawl_motion_open(&c->fs, ff, &m)) { fprintf(stderr, "brawltool: no motion file\n"); return 1; }
    bool have_sk = brawl_fighter_skeleton(&c->fs, ff, &sk, path, sizeof path);
    int n = brawl_bres_count(&m.bres, "AnmChr(NW4R)"), bad = 0, unm = 0;
    for (int i = 0; i < n; i++) {
        const char *nm;
        u32 sz;
        const u8 *chr = brawl_bres_file(&m.bres, "AnmChr(NW4R)", i, &nm, &sz);
        BrawlClipInfo in;
        const Clip *clip = chr ? brawl_clip_load(&m.bres, chr, sz, have_sk ? &sk : NULL, &in) : NULL;
        if (!clip) { printf("  %3d %s: not decoded\n", i, nm); bad++; continue; }
        printf("  %3d %-28s %4u frames %s nodes %3u unmapped %u tracks %4u bad %u%s\n", i, nm, in.frames,
               in.policy ? "loop" : "    ", in.nodes, in.unmapped, clip->ntracks, in.bad, in.trans_n_moves ? " TransN" : "");
        if (in.unmapped) printf("        first unmapped node: %s\n", in.first_unmapped);
        if (in.bad) bad++;
        if (in.unmapped) unm++;
        brawl_clip_free(clip);
    }
    printf("%s: %d CHR0, %d with problems, %d with unmapped nodes (skeleton %s)\n", m.path, n, bad, unm, have_sk ? path : "none");
    if (have_sk) brawl_skeleton_free(&sk);
    brawl_motion_close(&m);
    return 0;
}

// restsweep NAME [VS|-] [BONE..]: every CHR0 of NAME's motion file against NAME's rest skeleton: per bone, the largest distance
// of its animated translation from the bone's rest translation and of its scale from 1, over the clip's frames, for bones off by
// more than 0.05. "drawn" says whether that translation reaches the model: the subactions playing the CHR0 with animation flag
// 0x10 keep the bones under HipN at their rest translation (brawl_clip_rest_translation, claim brawl.anim.fixed-bone-trans):
// "rest (0x10)" when every subaction naming it has the flag, "some" when only some do, "no subaction" when none names it. With VS
// (another fighter), "keyed on VS" marks a translation that is VS's rest translation of the same-named bone at every frame (an
// animation made on the other fighter's skeleton: Luigi's on Mario's). Ends with a count of the rows drawn off rest.
static int cmd_restsweep(Ctx *c, const char *name, const char *vs, char **bones, int nb)
{
    const BrawlFighterFiles *ff = fighter_arg(name), *fv = vs ? fighter_arg(vs) : NULL;
    if (!ff || (vs && !fv)) return 1;
    BrawlFighterData f;
    BrawlMotionFile m;
    BrawlSkeleton sk, sv;
    char path[256];
    if (!load_fighter(c, ff, &f)) return 1;
    if (!brawl_motion_open(&c->fs, ff, &m) || !brawl_fighter_skeleton(&c->fs, ff, &sk, path, sizeof path)) {
        fprintf(stderr, "brawltool: no motion file or skeleton\n");
        brawl_fighter_free(&f);
        return 1;
    }
    bool have_v = fv && brawl_fighter_skeleton(&c->fs, fv, &sv, path, sizeof path);
    s32 hip = brawl_skeleton_find(&sk, "HipN");
    int n = brawl_bres_count(&m.bres, "AnmChr(NW4R)"), rows = 0, drawn_off = 0;
    for (int i = 0; i < n; i++) {
        const char *nm;
        u32 sz;
        const u8 *chr = brawl_bres_file(&m.bres, "AnmChr(NW4R)", i, &nm, &sz);
        const Clip *clip = chr ? brawl_clip_load(&m.bres, chr, sz, &sk, NULL) : NULL;
        if (!clip) continue;
        u32 subs = 0, fixed = 0;
        for (u32 k = 0; k < f.nsubactions; k++) {
            if (strcmp(brawl_subaction_anim(&c->arena, &f, k), nm)) continue;
            DataAddr fl = brawl_subaction_flags(&c->arena, &f, k);
            subs++;
            if (fl && (data_ptr(&c->arena, fl)[1] & 0x10)) fixed++;
        }
        for (u32 j = 0; j < sk.nbones; j++) {
            if ((s32)j == sk.trans_n) continue;
            bool want = nb == 0;
            for (int k = 0; k < nb; k++)
                if (!strcmp(bones[k], sk.bone[j].name)) want = true;
            if (!want) continue;
            const AnimTrack *t[3], *s[3];
            bool any = false;
            for (int a = 0; a < 3; a++) {
                t[a] = anim_find_track(clip, (u16)j, (u8)(SM_CH_TRA_X + a));
                s[a] = anim_find_track(clip, (u16)j, (u8)(SM_CH_SCA_X + a));
                any |= t[a] || s[a];
            }
            if (!any) continue;
            const f32 *rest = &sk.bone[j].trans.x;
            s32 vj = have_v ? brawl_skeleton_find(&sv, sk.bone[j].name) : -1;
            const f32 *vrest = vj >= 0 ? &sv.bone[vj].trans.x : NULL;
            f32 dt = 0, ds = 0, dv = 0, worst = 0;
            for (f32 fr = 0; fr <= clip->length + 0.5F; fr += 1.0F) {
                f32 e = 0, ev = 0;
                for (int a = 0; a < 3; a++) {
                    f32 v = t[a] ? anim_track_eval(t[a], fr) : rest[a];
                    e += (v - rest[a]) * (v - rest[a]);
                    if (vrest) ev += (v - vrest[a]) * (v - vrest[a]);
                    f32 sc = s[a] ? anim_track_eval(s[a], fr) : 1.0F;
                    if (fabsf(sc - 1.0F) > ds) ds = fabsf(sc - 1.0F);
                }
                if (e > dt) dt = e, worst = fr;
                if (ev > dv) dv = ev;
            }
            dt = sqrtf(dt);
            dv = sqrtf(dv);
            if (dt <= 0.05F && ds <= 0.05F) continue;
            bool below = false;
            for (s32 a = sk.bone[j].parent; hip >= 0 && a >= 0 && (u32)a < sk.nbones && !below; a = sk.bone[a].parent) below = a == hip;
            const char *drawn = !subs ? "no subaction" : !below || dt <= 0.05F || !fixed ? "drawn" : fixed == subs ? "rest (0x10)" : "some";
            if (subs && strcmp(drawn, "rest (0x10)")) drawn_off++;
            rows++;
            printf("  %-24s %-12s trans off rest by %6.3f (frame %3g)  scale off 1 by %5.3f  %-12s%s%s\n", nm, sk.bone[j].name, (double)dt, (double)worst,
                   (double)ds, drawn, vrest && dv < 0.01F && dt > 0.05F ? "  keyed on " : "", vrest && dv < 0.01F && dt > 0.05F ? vs : "");
        }
        brawl_clip_free(clip);
    }
    printf("%s: %d CHR0, %d bone rows off rest, %d of them drawn off rest\n", m.path, n, rows, drawn_off);
    if (have_v) brawl_skeleton_free(&sv);
    brawl_skeleton_free(&sk);
    brawl_motion_close(&m);
    brawl_fighter_free(&f);
    return 0;
}

static bool load_common(Ctx *c, BrawlCommonData *cd)
{
    u32 n;
    u8 *b = read_file(c, "fighter/Fighter.pac", &n);
    if (!b) return false;
    bool ok = brawl_common_load(&c->arena, b, n, cd);
    free(b);
    if (!ok) fprintf(stderr, "brawltool: Fighter.pac has no dataCommon\n");
    return ok;
}

static const char *const kThread[4] = { "main", "gfx", "sfx", "other" };

static void print_diag(const BrawlScriptDiag *d)
{
    printf("commands %u, unknown %u, argc mismatch %u, bad args %u, bad pointers %u, null targets %u, RAM refs %u, external calls %u"
           " (unresolved %u), unterminated %u, unbalanced %u, open at end %u, late And/Or %u, filler %u\n",
           d->commands, d->unknown, d->argc_mismatch, d->bad_args, d->bad_ptrs, d->null_targets, d->ram_refs, d->external_calls,
           d->external_unresolved, d->unterminated, d->unbalanced, d->open_at_end, d->and_or_late, d->fade);
    if (d->first_bad_at) printf("  first problem: event %08X at %08x\n", d->first_bad_event, d->first_bad_at);
}

static int cmd_script(Ctx *c, const char *name, const char *sub, const char *thread, bool action, bool exit_)
{
    const BrawlFighterFiles *ff = fighter_arg(name);
    BrawlCommonData cd;
    BrawlFighterData f;
    if (!ff || !load_common(c, &cd) || !load_fighter(c, ff, &f)) return 1;
    char *end;
    long idx = strtol(sub, &end, 0);
    DataAddr at = 0;
    BrawlScriptCtx ctx = { &c->arena, &f.ms, &cd.ms, NULL, NULL, 0 };
    if (action) {
        if (idx < 0x112) {
            at = brawl_common_action_script(&c->arena, &cd, (u32)idx, exit_);
            ctx.ms = &cd.ms;
            // the fighter's own entry override of a common action (Fighter data header: entry action overrides, {action, script} pairs)
            DataAddr ovr = f.hdr[BRAWL_FTDATA_ENTRY_ACTION_OVERRIDES / 4];
            for (u32 k = 0; !exit_ && ovr && k < 64 && brawl_moveset_contains(&f.ms, ovr + 8 * k, 8); k++) {
                const u8 *p = data_ptr(&c->arena, ovr + 8 * k);
                if (be_s32(p) < 0) break;
                if (be_s32(p) == idx && brawl_moveset_contains(&f.ms, be_u32(p + 4), 8)) {
                    at = be_u32(p + 4);
                    ctx.ms = &f.ms;
                    printf("(the fighter's own override)\n");
                }
            }
        }
        else at = brawl_action_script(&c->arena, &f, (u32)(idx - 0x112), exit_);
    } else {
        if (*end) {
            for (u32 i = 0; i < f.nsubactions; i++)
                if (!strcmp(brawl_subaction_anim(&c->arena, &f, i), sub)) { idx = (long)i; break; }
        }
        int th = 0;
        for (int k = 0; k < 4 && thread; k++) if (!strcmp(thread, kThread[k])) th = k;
        at = brawl_subaction_script(&c->arena, &f, (u32)idx, th);
        printf("subaction 0x%lX %s, %s thread\n", idx, brawl_subaction_anim(&c->arena, &f, (u32)idx), kThread[th]);
    }
    if (!at) { printf("(no script)\n"); return 0; }
    BrawlScriptDiag d = { 0 };
    const Script *s = brawl_script_translate(&ctx, at, sub, &d);
    brawl_script_dump(stdout, s);
    print_diag(&d);
    brawl_script_free(s);
    brawl_fighter_free(&f);
    brawl_common_free(&cd);
    return 0;
}


// The moveset's article structs (data header words 31 on: the ones that look like an article, as brawl_article.c reads
// them) and, for article `only`, every action's entry script and every subaction's main, gfx and sfx thread.
static u32 art_word(const DataArena *a, DataAddr at) { return be_u32(data_ptr(a, at)); }

// words NAME SECTION|ADDR [N]: a fighter moveset section's (or the hex moveset address's) first N (default 16) words as hex / float, pointers followed one level
static int cmd_words(Ctx *c, const char *name, const char *sect, u32 n)
{
    const BrawlFighterFiles *ff = fighter_arg(name);
    BrawlFighterData f;
    if (!ff || !load_fighter(c, ff, &f)) return 1;
    DataAddr at = brawl_moveset_section(&f.ms, sect);
    if (!at && sect[0] != '\0' && !sect[strspn(sect, "0123456789abcdefABCDEF")]) at = (DataAddr)strtoul(sect, NULL, 16);   // (a moveset address in hex)
    if (!at) { printf("no section %s\n", sect); return 1; }
    for (u32 i = 0; i < n && brawl_moveset_contains(&f.ms, at + 4 * i, 4); i++) {
        u32 v = be_u32(data_ptr(&c->arena, at + 4 * i));
        f32 fl;
        memcpy(&fl, &v, 4);
        printf("%3u  %08x  %g\n", i, v, (double)fl);
    }
    brawl_fighter_free(&f);
    return 0;
}

static int cmd_articles(Ctx *c, const char *name, int only)
{
    const BrawlFighterFiles *ff = fighter_arg(name);
    BrawlCommonData cd;
    BrawlFighterData f;
    if (!ff || !load_common(c, &cd) || !load_fighter(c, ff, &f)) return 1;
    BrawlScriptCtx ctx = { &c->arena, &f.ms, &cd.ms, NULL, NULL, 0 };
    int n = 0;
    for (u32 k = 31; k < 128; k++) {   // (Kirby's copy articles sit past word 80: the Pikmin's is word 92)
        DataAddr at = f.data + 4 * k;
        if (!brawl_moveset_contains(&f.ms, at, 4)) break;
        DataAddr v = art_word(&c->arena, at);
        if (!v || !brawl_moveset_contains(&f.ms, v, 56)) continue;
        s32 id = (s32)art_word(&c->arena, v), group = (s32)art_word(&c->arena, v + 4), bone = (s32)art_word(&c->arena, v + 8);
        if (id < 0 || id > 1480 || group > 255 || bone > 32767) continue;
        bool ok = true;
        for (u32 q = 3; q <= 9; q++) {
            DataAddr p = art_word(&c->arena, v + 4 * q);
            if (p && !brawl_moveset_contains(&f.ms, p, 4)) ok = false;
        }
        if (!ok) continue;
        DataAddr aflags = art_word(&c->arena, v + 12), sflags = art_word(&c->arena, v + 16), actions = art_word(&c->arena, v + 20);
        DataAddr smain = art_word(&c->arena, v + 24), sgfx = art_word(&c->arena, v + 28), ssfx = art_word(&c->arena, v + 32);
        u32 na = aflags && actions > aflags ? (actions - aflags) / 16 : 0, ns = sflags && smain > sflags ? (smain - sflags) / 8 : 0;
        if (getenv("PIKMIN_COLOR") && na == 65) {   // (Olimar's Pikmin: one struct, 59 subactions, the colours' script tables at +56, +76, +96 (five pointers each))
            u32 pc = (u32)atoi(getenv("PIKMIN_COLOR"));
            ns = 59;
            smain = art_word(&c->arena, v + 56 + 4 * pc);
            sgfx = art_word(&c->arena, v + 76 + 4 * pc);
            ssfx = art_word(&c->arena, v + 96 + 4 * pc);
        }
        printf("article %d: header word %u -> %08x  id %d group %d bone %d  %u actions %u subactions\n", n, k, v, id, group, bone, na, ns);
        if (n == only) {
            for (u32 i = 0; i < na; i++) {
                DataAddr s = art_word(&c->arena, actions + 4 * i);
                printf("--- action %u (flags %08x %08x %08x %08x)\n", i, art_word(&c->arena, aflags + 16 * i), art_word(&c->arena, aflags + 16 * i + 4),
                       art_word(&c->arena, aflags + 16 * i + 8), art_word(&c->arena, aflags + 16 * i + 12));
                if (!s) continue;
                BrawlScriptDiag d = { 0 };
                const Script *sc = brawl_script_translate(&ctx, s, "art action", &d);
                brawl_script_dump(stdout, sc);
                brawl_script_free(sc);
            }
            for (u32 i = 0; i < ns; i++) {
                DataAddr th[3] = { art_word(&c->arena, smain + 4 * i), sgfx ? art_word(&c->arena, sgfx + 4 * i) : 0,
                                   ssfx ? art_word(&c->arena, ssfx + 4 * i) : 0 };
                printf("--- subaction %u (flags %08x)\n", i, art_word(&c->arena, sflags + 8 * i));
                for (int t = 0; t < 3; t++) {
                    if (!th[t]) continue;
                    BrawlScriptDiag d = { 0 };
                    const Script *sc = brawl_script_translate(&ctx, th[t], "art sub", &d);
                    printf("  [%s]\n", t == 0 ? "main" : t == 1 ? "gfx" : "sfx");
                    brawl_script_dump(stdout, sc);
                    brawl_script_free(sc);
                }
            }
        }
        n++;
    }
    brawl_fighter_free(&f);
    brawl_common_free(&cd);
    return 0;
}

// The script at a moveset address of the fighter's file (an article's per-kind script table entry, a data header pointer), ADDR in hex
static int cmd_scriptat(Ctx *c, const char *name, const char *addr)
{
    const BrawlFighterFiles *ff = fighter_arg(name);
    BrawlCommonData cd;
    BrawlFighterData f;
    if (!ff || !load_common(c, &cd) || !load_fighter(c, ff, &f)) return 1;
    BrawlScriptCtx ctx = { &c->arena, &f.ms, &cd.ms, NULL, NULL, 0 };
    DataAddr at = (DataAddr)strtoul(addr, NULL, 16);
    BrawlScriptDiag d = { 0 };
    const Script *sc = brawl_script_translate(&ctx, at, "scriptat", &d);
    brawl_script_dump(stdout, sc);
    print_diag(&d);
    brawl_script_free(sc);
    brawl_fighter_free(&f);
    brawl_common_free(&cd);
    return 0;
}

// Kirby's copy-ability moveset (fighter/kirby/FitKirby<Name>.pac child 0; Name = Mario, Fox, ...): its sections, the "data" root
// {entry table, count, exit table, count, ...} and each action's entry / exit script (the copy statuses 0x133..0x1BF; claim brawl.kirby.copy-file)
static int cmd_copyfile(Ctx *c, const char *name, int nextra, char **extra)
{
    char path[160];
    snprintf(path, sizeof path, "fighter/kirby/FitKirby%s.pac", name);
    u32 n;
    u8 *b = read_file(c, path, &n);
    if (!b) return 1;
    BrawlArc a;
    if (!brawl_arc_parse(b, n, &a)) { free(b); return 1; }
    free(b);
    u8 *owned;
    u32 sz;
    const u8 *bytes = a.nchildren ? brawl_arc_child_bytes(&a, 0, &sz, &owned) : NULL;
    BrawlMoveset ms;
    if (!bytes || !brawl_moveset_load(&c->arena, bytes, sz, &ms)) { fprintf(stderr, "brawltool: %s child 0 is not a moveset\n", path); brawl_arc_free(&a); return 1; }
    BrawlCommonData cd;
    if (!load_common(c, &cd)) return 1;
    for (u32 i = 0; i < ms.nsections; i++) printf("  section %-50s @%06x\n", ms.sec_name[i], ms.sec_addr[i] - ms.data);
    DataAddr root = brawl_moveset_section(&ms, "data");
    printf("data root:");
    for (int i = 0; i < 8 && brawl_moveset_contains(&ms, root + 4 * i, 4); i++) printf(" %08x", be_u32(data_ptr(&c->arena, root + 4 * i)));
    putchar('\n');
    BrawlScriptCtx ctx = { &c->arena, &ms, &cd.ms, NULL, NULL, 0 };
    for (int t = 0; t < 2; t++) {
        DataAddr tab = be_u32(data_ptr(&c->arena, root + 8 * t));
        u32 cnt = be_u32(data_ptr(&c->arena, root + 8 * t + 4));
        for (u32 i = 0; tab && i < cnt && brawl_moveset_contains(&ms, tab + 4 * i, 4); i++) {
            DataAddr s = be_u32(data_ptr(&c->arena, tab + 4 * i));
            printf("--- %s %u -> %08x\n", t ? "exit" : "entry", i, s);
            if (!s || !brawl_moveset_contains(&ms, s, 8)) continue;
            BrawlScriptDiag d = { 0 };
            const Script *sc = brawl_script_translate(&ctx, s, "copy action", &d);
            brawl_script_dump(stdout, sc);
            brawl_script_free(sc);
        }
    }
    for (int i = 0; i < nextra; i++) {   // further offsets of the file's data, each printed as a script and as words
        DataAddr at = (DataAddr)strtoul(extra[i], NULL, 16) | 0x20000000u;
        printf("--- at %08x\n", at);
        if (!brawl_moveset_contains(&ms, at, 8)) continue;
        for (u32 k = 0; k < 16 && brawl_moveset_contains(&ms, at + 4 * k, 4); k++) printf("  %08x", be_u32(data_ptr(&c->arena, at + 4 * k)));
        putchar('\n');
        BrawlScriptDiag d = { 0 };
        const Script *sc = brawl_script_translate(&ctx, at, "copy extra", &d);
        brawl_script_dump(stdout, sc);
        brawl_script_free(sc);
    }
    brawl_common_free(&cd);
    brawl_moveset_free(&ms);
    brawl_arc_free(&a);
    return 0;
}

// A named section of Fighter.pac as a script (statusAnimCmd_*, statusAnimCmdGroup_*, ...), or the
// section list when name is NULL.
static int cmd_section(Ctx *c, const char *name)
{
    BrawlCommonData cd;
    if (!load_common(c, &cd)) return 1;
    if (!name) {
        for (u32 i = 0; i < cd.ms.nsections; i++) printf("%08x %s\n", cd.ms.sec_addr[i], cd.ms.sec_name[i]);
        brawl_common_free(&cd);
        return 0;
    }
    DataAddr at = brawl_moveset_section(&cd.ms, name);
    if (!at) { fprintf(stderr, "brawltool: Fighter.pac has no section %s\n", name); brawl_common_free(&cd); return 1; }
    BrawlScriptCtx ctx = { &c->arena, &cd.ms, &cd.ms, NULL, NULL, 0 };
    BrawlScriptDiag d = { 0 };
    const Script *s = brawl_script_translate(&ctx, at, name, &d);
    brawl_script_dump(stdout, s);
    print_diag(&d);
    brawl_script_free(s);
    brawl_common_free(&cd);
    return 0;
}

static void add_diag(BrawlScriptDiag *t, const BrawlScriptDiag *d)
{
    t->commands += d->commands, t->unknown += d->unknown, t->argc_mismatch += d->argc_mismatch;
    t->bad_args += d->bad_args, t->bad_ptrs += d->bad_ptrs, t->external_calls += d->external_calls;
    t->external_unresolved += d->external_unresolved, t->unterminated += d->unterminated;
    t->unbalanced += d->unbalanced, t->and_or_late += d->and_or_late, t->fade += d->fade;
    t->null_targets += d->null_targets, t->open_at_end += d->open_at_end, t->ram_refs += d->ram_refs;
    for (int i = 0; i < BRAWL_SOP_COUNT; i++) t->op_count[i] += d->op_count[i];
    if (!t->first_bad_at && d->first_bad_at) t->first_bad_at = d->first_bad_at, t->first_bad_event = d->first_bad_event;
}

static u32 translate_all(Ctx *c, BrawlScriptCtx *ctx, DataAddr at, const char *where, BrawlScriptDiag *tot, u32 *nscripts)
{
    if (!at) return 0;
    BrawlScriptDiag d = { 0 };
    ctx->where = where;
    const Script *s = brawl_script_translate(ctx, at, where, &d);
    brawl_script_free(s);
    (*nscripts)++;
    u32 problems = d.bad_args + d.bad_ptrs + d.unterminated + d.unbalanced + d.external_unresolved;
    if (problems) printf("  %s: %u problems (first %08X at %08x)\n", where, problems, d.first_bad_event, d.first_bad_at);
    add_diag(tot, &d);
    return problems;
}

static int cmp_tally(const void *a, const void *b)
{
    const u32 *x = a, *y = b;
    return x[0] < y[0] ? -1 : x[0] > y[0];
}

static int cmd_scripts(Ctx *c, const char *only)
{
    BrawlCommonData cd;
    if (!load_common(c, &cd)) return 1;
    size_t mark = c->arena.used;
    static BrawlUnknownTally tally;
    BrawlScriptDiag tot = { 0 };
    u32 nscripts = 0;
    char where[96];
    BrawlScriptCtx ctx = { &c->arena, &cd.ms, &cd.ms, &tally, NULL, 0 };
    if (getenv("SM_BRAWL_TALLY_ALL")) ctx.tally_ops = 0xFFFFFFFFu;   // census every event kind too (debug aid)
    if (!only) {
        for (u32 i = 0; i < cd.nactions; i++)
            for (int ex = 0; ex < 2; ex++) {
                snprintf(where, sizeof where, "common action 0x%03X %s", i, ex ? "exit" : "entry");
                translate_all(c, &ctx, brawl_common_action_script(&c->arena, &cd, i, ex), where, &tot, &nscripts);
            }
        for (u32 i = 0; i < cd.ms.nsections; i++) {
            const char *sn = cd.ms.sec_name[i];
            if (strncmp(sn, "gameAnimCmd_", 12) && strncmp(sn, "effectAnimCmd_", 14) && strncmp(sn, "statusAnimCmd", 13))
                continue;
            snprintf(where, sizeof where, "Fighter.pac %s", sn);
            translate_all(c, &ctx, cd.ms.sec_addr[i], where, &tot, &nscripts);
        }
        printf("Fighter.pac: %u scripts\n", nscripts);
    }
    for (int k = 0; k < BRAWL_NTOTALFIGHTERS; k++) {
        const BrawlFighterFiles *ff = brawl_fighter_at(k);
        if (only && strcmp(only, ff->name)) continue;
        if (ff->mod && !brawl_fighter_available(ff)) continue;
        c->arena.used = (u32)mark;
        BrawlFighterData f;
        if (!load_fighter(c, ff, &f)) continue;
        ctx.ms = &f.ms;
        u32 before = nscripts;
        BrawlScriptDiag fd = tot;
        for (u32 i = 0; i < f.nsubactions; i++)
            for (int th = 0; th < 4; th++) {
                snprintf(where, sizeof where, "%s sub 0x%03X %s", ff->name, i, kThread[th]);
                translate_all(c, &ctx, brawl_subaction_script(&c->arena, &f, i, th), where, &tot, &nscripts);
            }
        for (u32 i = 0; i < f.nactions; i++)
            for (int ex = 0; ex < 2; ex++) {
                snprintf(where, sizeof where, "%s action 0x%03X %s", ff->name, 0x112 + i, ex ? "exit" : "entry");
                translate_all(c, &ctx, brawl_action_script(&c->arena, &f, i, ex), where, &tot, &nscripts);
            }
        printf("%-14s %4u scripts, %6u commands\n", ff->name, nscripts - before, tot.commands - fd.commands);
        brawl_fighter_free(&f);
    }
    printf("total: %u scripts, ", nscripts);
    print_diag(&tot);
    printf("ops:");
    for (int i = 0; i < BRAWL_SOP_COUNT; i++) if (tot.op_count[i]) printf(" %s %u", brawl_sop_name((u32)i), tot.op_count[i]);
    printf("\nunknown or wrong-argc events%s (%u kinds):\n", ctx.tally_ops ? " and OTHER events" : "", tally.n);
    u32 (*rows)[2] = calloc(tally.n ? tally.n : 1, sizeof *rows);
    for (u32 i = 0; i < tally.n; i++) rows[i][0] = tally.e[i].event, rows[i][1] = i;
    qsort(rows, tally.n, sizeof *rows, cmp_tally);
    for (u32 i = 0; i < tally.n; i++) {
        u32 j = rows[i][1];
        bool argc_ok;
        bool known = brawl_event_known(tally.e[j].event, &argc_ok);
        printf("  %08X x%-5u %-8s %-32s first: %s\n", tally.e[j].event, tally.e[j].count,
               known ? (argc_ok ? "known" : "argc") : "unknown",
               known ? brawl_event_name(tally.e[j].event) : "", tally.e[j].where);
    }
    free(rows);
    brawl_common_free(&cd);
    return 0;
}

// --- params: the move-level parameters (sm_param.h "move-level parameters") the scripts hold as literals ------------------
// A static census: every event a fighter's scripts could run, not the ones a match reached. Each event is counted once
// (a subroutine many moves call is one parameter) and listed with its offset, the id's slot, and the first script that has it.

typedef struct PRow { u32 tag, fc, arg, lanes, nvar; char where[64]; } PRow;
typedef struct PTab { PRow *r; u32 n, cap; } PTab;

static int cmp_prow(const void *a, const void *b)
{
    const PRow *x = a, *y = b;
    if (x->tag != y->tag) return x->tag < y->tag ? -1 : 1;
    return x->arg < y->arg ? -1 : x->arg > y->arg;
}

static void params_script(const BrawlScriptCtx *ctx, DataAddr at, const char *where, PTab *t)
{
    if (!at) return;
    const Script *s = brawl_script_translate(ctx, at, where, NULL);
    for (u32 pc = 0; s && pc < s->nwords;) {
        u32 h = s->words[pc], n = SM_SCRIPT_NARGS(h);
        const u32 *a = &s->words[pc + 1];
        if (SM_SCRIPT_OP(h) == SOP_GAME && n >= 3 && brawl_sop_has_src(a[0]) && a[2] != BRAWL_NO_TARGET) {
            for (u32 i = 0; 3 + 2 * i + 1 < n && i < 32; i++) {
                u8 k = brawl_move_arg_kind(a[1] >> 16, i);
                if (k == BRAWL_MA_NONE) continue;
                bool lit = a[3 + 2 * i] <= 1;
                if (t->n == t->cap) {
                    t->cap = t->cap ? t->cap * 2 : 1024;
                    t->r = realloc(t->r, sizeof *t->r * t->cap);
                }
                PRow *r = &t->r[t->n++];
                r->tag = a[2], r->fc = a[1] >> 16, r->arg = i, r->lanes = lit ? (k == BRAWL_MA_PACKED ? 2 : 1) : 0, r->nvar = !lit;
                snprintf(r->where, sizeof r->where, "%s", where);
            }
        }
        pc += 1 + n;
    }
    brawl_script_free(s);
}

// Sorts and merges duplicates (the first script's name stays), prints the totals and, verbose, each row.
static void params_report(const char *who, PTab *t, bool verbose, u32 *tot_lit, u32 *tot_var)
{
    qsort(t->r, t->n, sizeof *t->r, cmp_prow);
    u32 lit = 0, var = 0, events = 0, last = 0xFFFFFFFFu;
    for (u32 i = 0; i < t->n; i++) {
        if (i && t->r[i].tag == t->r[i - 1].tag && t->r[i].arg == t->r[i - 1].arg) continue;
        lit += t->r[i].lanes, var += t->r[i].nvar;
        if (t->r[i].tag != last) events++;
        last = t->r[i].tag;
        if (verbose)
            printf("  %s ev@%s0x%06X %04X arg %u%s  %s\n", who, t->r[i].tag & BRAWL_SRC_COMMON ? "common:" : "",
                   (t->r[i].tag & BRAWL_SRC_SLOT) << 3, t->r[i].fc, t->r[i].arg,
                   t->r[i].nvar ? " (variable)" : t->r[i].lanes == 2 ? " (two)" : "", t->r[i].where);
    }
    printf("%-14s %6u events, %6u literal parameters, %u variable-resolved positions\n", who, events, lit, var);
    *tot_lit += lit, *tot_var += var;
    t->n = 0;
}

static int cmd_params(Ctx *c, const char *only, bool verbose)
{
    BrawlCommonData cd;
    if (!load_common(c, &cd)) return 1;
    size_t mark = c->arena.used;
    PTab t = { 0 };
    char where[96];
    u32 tl = 0, tv = 0;
    BrawlScriptCtx ctx = { &c->arena, &cd.ms, &cd.ms, NULL, NULL, 0 };
    if (!only || !strcmp(only, "common")) {
        for (u32 i = 0; i < cd.nactions; i++)
            for (int ex = 0; ex < 2; ex++) {
                snprintf(where, sizeof where, "common action 0x%03X %s", i, ex ? "exit" : "entry");
                params_script(&ctx, brawl_common_action_script(&c->arena, &cd, i, ex), where, &t);
            }
        for (u32 i = 0; i < cd.ms.nsections; i++) {
            const char *sn = cd.ms.sec_name[i];
            if (strncmp(sn, "gameAnimCmd_", 12) && strncmp(sn, "statusAnimCmd", 13)) continue;
            snprintf(where, sizeof where, "Fighter.pac %s", sn);
            params_script(&ctx, cd.ms.sec_addr[i], where, &t);
        }
        params_report("(common)", &t, verbose, &tl, &tv);
    }
    for (int k = 0; k < BRAWL_NFIGHTERS; k++) {
        const BrawlFighterFiles *ff = &kBrawlFighters[k];
        if (only && strcmp(only, ff->name)) continue;
        c->arena.used = (u32)mark;
        BrawlFighterData f;
        if (!load_fighter(c, ff, &f)) continue;
        ctx.ms = &f.ms;
        for (u32 i = 0; i < f.nsubactions; i++)
            for (int th = 0; th < 4; th++) {
                snprintf(where, sizeof where, "%s sub 0x%03X %s", ff->name, i, th ? kThread[th] : brawl_subaction_anim(&c->arena, &f, i));
                params_script(&ctx, brawl_subaction_script(&c->arena, &f, i, th), where, &t);
            }
        for (u32 i = 0; i < f.nactions; i++)
            for (int ex = 0; ex < 2; ex++) {
                snprintf(where, sizeof where, "%s action 0x%03X %s", ff->name, 0x112 + i, ex ? "exit" : "entry");
                params_script(&ctx, brawl_action_script(&c->arena, &f, i, ex), where, &t);
            }
        params_report(ff->name, &t, verbose, &tl, &tv);
        brawl_fighter_free(&f);
    }
    printf("total: %u literal parameters, %u variable-resolved positions\n", tl, tv);
    free(t.r);
    brawl_common_free(&cd);
    return 0;
}

static int cmd_stage(Ctx *c, const char *name)
{
    Stage st;
    BrawlStageInfo in;
    BrawlStageMotions mo;
    if (!brawl_stage_load_motions(&c->fs, name, &st, &in, &mo)) { fprintf(stderr, "brawltool: no stage collision in %s\n", in.path); return 1; }
    static const char *const kKind[4] = { "floor", "ceil", "rwall", "lwall" };
    printf("%s: %u collision data, %u points, %u planes, %u objects (%u bone-bound, %u unplaced), %u planes skipped; kind mismatches %u, typeless %u,"
           " rotated positions %u\n", in.path, in.ncollisions, in.npoints, in.nplanes, in.nobjects, in.bound_objects,
           in.unplaced_objects, in.skipped_planes, in.kind_mismatch, in.typeless, in.rotated_positions);
    for (s32 i = 0; i < st.nlines; i++) {
        const StageLine *l = &st.lines[i];
        const StageVertex *v = &st.verts[l->v0];
        printf("  line %3d %-5s obj %d (%9.4f %9.4f) -> (%9.4f %9.4f) prev %3d next %3d surf %02x mat %2u raw %06x\n", i,
               kKind[l->kind], l->object, v[0].pos.x, v[0].pos.y, v[1].pos.x, v[1].pos.y, l->prev, l->next, v[0].flags,
               v[0].material, v[0].game_flags);
    }
    for (s32 i = 0; i < st.nobjects; i++) {
        printf("  object %d binding %d%s%s%s%s", i, st.objects[i].binding, i < 32 && in.obj_model[i][0] ? " model " : "",
               i < 32 ? in.obj_model[i] : "", i < 32 && in.obj_bone[i][0] ? " bone " : "", i < 32 ? in.obj_bone[i] : "");
        if (i < 32 && in.obj_model[i][0]) {
            const f32 *p = in.obj_place[i];
            printf(" place [%.4f %.4f; %.4f %.4f] + (%.4f %.4f)", p[0], p[1], p[2], p[3], p[4], p[5]);
        }
        putchar('\n');
    }
    if (in.nstdt) printf("  stdt %u words\n", in.nstdt);
    printf("  collision sets left out %u, moving objects %u\n", in.skipped_collisions, in.moving_objects);
    for (u32 i = 0; i < mo.n; i++) {
        const BrawlStageMotion *m = &mo.m[i];
        printf("  motion: object %d, %u frames a loop, frame %u at tick 0\n", m->object, m->period, m->phase);
        for (u32 f = 0; f < m->period; f += m->period / 12 ? m->period / 12 : 1) {
            const f32 *x = m->xf + 6u * f;
            printf("    frame %4u offset (%9.4f %9.4f) lin (%g %g %g %g)\n", f, x[0], x[1], x[2], x[3], x[4], x[5]);
        }
    }
    brawl_stage_motions_free(&mo);
    for (s32 i = 0; i < st.npoints; i++)
        printf("  point %-14s kind %d index %2d (%9.4f %9.4f %9.4f) bone %d\n", i < 64 ? in.point_name[i] : "", st.points[i].kind,
               st.points[i].index, st.points[i].pos.x, st.points[i].pos.y, st.points[i].pos.z, st.points[i].game_kind);
    if (in.have_blast) printf("  blast  L %.4f R %.4f T %.4f B %.4f\n", st.blast.left, st.blast.right, st.blast.top, st.blast.bottom);
    if (in.have_camera) printf("  camera L %.4f R %.4f T %.4f B %.4f\n", st.camera.left, st.camera.right, st.camera.top, st.camera.bottom);
    for (u32 k = 0; k < in.nmatfx; k++) {
        const struct BrawlMatFx *m = &in.matfx[k];
        if (m->eff[0] || m->eff[1] || m->eff[2] || !m->keep[0] || !m->keep[1] || !m->keep[2])
            printf("  matfx %d: dash/run keep %u eff %u:%u  turn keep %u eff %u:%u  land/attack keep %u eff %u:%u\n", m->id, m->keep[0], m->eff[0] >> 16, m->eff[0] & 0xFFFF,
                   m->keep[1], m->eff[1] >> 16, m->eff[1] & 0xFFFF, m->keep[2], m->eff[2] >> 16, m->eff[2] & 0xFFFF);
    }
    if (in.have_stpm_cam) {
        printf("  stpm camera (entry+0x28..):");
        for (int k = 0; k < 13; k++) printf(" %.5g", in.stpm_cam[k]);
        printf("\n");
    }
    printf("  bounds L %.4f R %.4f T %.4f B %.4f\n", st.bounds.left, st.bounds.right, st.bounds.top, st.bounds.bottom);
    brawl_stage_free(&st);
    return 0;
}

// Values the Dolphin probe logged for Fox and Marth on Final Destination (tests/brawl/
// fox_movement.txt, marth_movement.txt; RSBE01 rev 2).
static int s_fail;

static void expect(const char *what, double got, double want, double tol)
{
    bool ok = got - want <= tol && want - got <= tol;
    if (!ok) s_fail++;
    printf("  %-4s %-58s %.9g (probe %.9g)\n", ok ? "PASS" : "FAIL", what, got, want);
}

static double attr(Ctx *c, const BrawlFighterData *f, u32 off, bool is_int)
{
    const u8 *p = data_ptr(&c->arena, brawl_fighter_attrs(f)) + off;
    return is_int ? (double)be_s32(p) : (double)be_f32(p);
}

static const Clip *clip_of(Ctx *c, const BrawlFighterFiles *ff, BrawlMotionFile *m, BrawlSkeleton *sk, const char *anim)
{
    (void)c, (void)ff;
    u32 sz;
    const u8 *chr = brawl_motion_chr0(m, anim, &sz);
    return chr ? brawl_clip_load(&m->bres, chr, sz, sk, NULL) : NULL;
}

static int cmd_check(Ctx *c)
{
    static const struct { const char *name; int jumpsquat; f32 jump, hop, dj, gravity, fall, ffall; } kF[] = {
        { "fox", 4, 3.55F, 2.485F, 4.1535F, 0.175F, 1.831F, 2.5634F },
        { "marth", 5, 2.16F, 1.512F, 1.9008F, 0.06715F, 1.5F, 2.1F },
    };
    // Last anim frame the probe showed before the state ended at the animation's end (or wrapped).
    static const struct { const char *fighter, *anim; int last; } kEnd[] = {
        { "fox", "Wait1", 99 }, { "fox", "Turn", 10 }, { "fox", "SquatRv", 18 }, { "fox", "LandingLight", 14 },
        { "fox", "FallAerial", 7 }, { "marth", "Wait1", 69 }, { "marth", "Turn", 10 }, { "marth", "SquatRv", 6 },
        { "marth", "LandingLight", 14 }, { "marth", "JumpF", 44 },
    };
    printf("attributes (probe: jumpsquat frames, gravity/jump/double-jump velocities, fall speeds):\n");
    for (int i = 0; i < 2; i++) {
        BrawlFighterData f;
        const BrawlFighterFiles *ff = brawl_fighter_by_name(kF[i].name);
        if (!load_fighter(c, ff, &f)) return 1;
        char w[96];
        snprintf(w, sizeof w, "%s jump_startup_time (Jump_Squat ticks)", ff->name);
        expect(w, attr(c, &f, 0x30, true), kF[i].jumpsquat, 0);
        snprintf(w, sizeof w, "%s jump_v_initial_velocity (Jump gravity-energy y, tick 0)", ff->name);
        expect(w, attr(c, &f, 0x38, false), kF[i].jump, 1e-6);
        snprintf(w, sizeof w, "%s hop_v_initial_velocity (short hop)", ff->name);
        expect(w, attr(c, &f, 0x44, false), kF[i].hop, 1e-6);
        snprintf(w, sizeof w, "%s jump_v * air_jump_v_multiplier (Jump_Aerial y)", ff->name);
        expect(w, (f32)attr(c, &f, 0x38, false) * (f32)attr(c, &f, 0x48, false), kF[i].dj, 1e-5);
        snprintf(w, sizeof w, "%s gravity (y velocity step)", ff->name);
        expect(w, attr(c, &f, 0x64, false), kF[i].gravity, 1e-6);
        snprintf(w, sizeof w, "%s fastfall_terminal_velocity", ff->name);
        expect(w, attr(c, &f, 0x84, false), kF[i].ffall, 1e-5);
        snprintf(w, sizeof w, "%s fastfall / terminal_velocity", ff->name);
        expect(w, attr(c, &f, 0x84, false) / attr(c, &f, 0x68, false), 1.4, 1e-4);
        brawl_fighter_free(&f);
    }
    printf("animation end frames (CHR0 frames - 1 = the frame the probe's state ends or wraps on):\n");
    for (int i = 0; i < SM_ARRAY_COUNT(kEnd); i++) {
        const BrawlFighterFiles *ff = brawl_fighter_by_name(kEnd[i].fighter);
        BrawlMotionFile m;
        if (!brawl_motion_open(&c->fs, ff, &m)) return 1;
        const Clip *cl = clip_of(c, ff, &m, NULL, kEnd[i].anim);
        char w[96];
        snprintf(w, sizeof w, "%s %s Clip.length - 1", kEnd[i].fighter, kEnd[i].anim);
        expect(w, cl ? cl->length - 1.0F : -1.0, kEnd[i].last, 0);
        brawl_clip_free(cl);
        brawl_motion_close(&m);
    }
    printf("root motion (Fox Run, ticks 276-284: probe motion energy x = -dTransN.z * model scale):\n");
    {
        static const f32 frame[] = { 0.0F, 1.01389265F, 2.0277853F, 3.04167795F, 4.0555706F, 5.06946325F, 6.0833559F,
                                     7.09724855F, 8.1111412F, 9.12503433F };
        static const f32 motion[] = { -2.05708075F, -2.06442404F, -2.07093954F, -2.07662535F, -2.08148384F,
                                      -2.08551311F, -2.08871365F, -2.09108543F, -2.09263039F };
        const BrawlFighterFiles *ff = brawl_fighter_by_name("fox");
        BrawlFighterData f;
        BrawlMotionFile m;
        BrawlSkeleton sk;
        char path[256];
        if (!load_fighter(c, ff, &f) || !brawl_motion_open(&c->fs, ff, &m) ||
            !brawl_fighter_skeleton(&c->fs, ff, &sk, path, sizeof path))
            return 1;
        f32 scale = (f32)attr(c, &f, 0xB4, false);
        const Clip *cl = clip_of(c, ff, &m, &sk, "Run");
        const AnimTrack *tz = cl ? anim_find_track(cl, (u16)sk.trans_n, SM_CH_TRA_Z) : NULL;
        for (int i = 0; i < 9 && tz; i++) {
            char w[96];
            snprintf(w, sizeof w, "fox Run TransN z %.4f -> %.4f, * -%.2f", frame[i], frame[i + 1], scale);
            f32 d = anim_track_eval(tz, frame[i + 1]) - anim_track_eval(tz, frame[i]);
            expect(w, -d * scale, motion[i], 2e-4);
        }
        brawl_clip_free(cl);
        brawl_skeleton_free(&sk);
        brawl_motion_close(&m);
        brawl_fighter_free(&f);
    }
    printf("Final Destination (probe: fighters stand at y = 0.65; port 0 spawns at x = 60, port 1 at -60):\n");
    {
        Stage st;
        BrawlStageInfo in;
        if (!brawl_stage_load(&c->fs, "FINAL", &st, &in)) return 1;
        f32 top = -1e9F;
        int ledges = 0;
        for (s32 i = 0; i < st.nlines; i++) {
            if (st.lines[i].kind == SM_LINE_FLOOR && st.verts[st.lines[i].v0].pos.y > top) top = st.verts[st.lines[i].v0].pos.y;
            ledges += (st.verts[st.lines[i].v0].flags & (SM_SURF_LEDGE_L | SM_SURF_LEDGE_R)) != 0;
        }
        expect("FD main floor y (+0.01 = the probe's standing y, see claims)", top + 0.01F, 0.65F, 1e-5);
        expect("FD ledge lines", ledges, 2, 0);
        f32 sx[2] = { 0, 0 };
        for (s32 i = 0; i < st.npoints; i++)
            if (st.points[i].kind == SM_POINT_SPAWN && st.points[i].index >= 0 && st.points[i].index < 2)
                sx[st.points[i].index] = st.points[i].pos.x;
        expect("FD Player1N x (port 0's spawn in the probe)", sx[1], 60.0, 1e-4);
        expect("FD Player0N x (port 1's spawn in the probe)", sx[0], -60.0, 1e-4);
        brawl_stage_free(&st);
    }
    printf("%s: %d failures\n", s_fail ? "FAIL" : "PASS", s_fail);
    return s_fail ? 1 : 0;
}

// brawltool GAME enemy [KIND]: a Subspace Emissary enemy's subactions (name, motion frames, hitboxes) and parameter words (default KIND 23, the Primid)
static int cmd_enemy(Ctx *c, int kind)
{
    static BrawlEnemyData d;
    BrawlEnemyHurtOut ho = { NULL, 0, NULL, 0 };
    if (!brawl_enemy_load_ex(&c->fs, kind, &d, &ho)) {
        fprintf(stderr, "brawltool: enemy %d: not in stage/adventure/adventure_common.arc\n", kind);
        free(ho.pose), free(ho.ltrk);
        return 1;
    }
    printf("enemy kind %d: %u subactions\n", kind, d.nsub);
    // the hurt parts (HitDataSet; claim brawl.enemy.hurt-parts) and, for a kind hit through them, each part posed at the first frame of the first subaction (Wait for Tabuu)
    printf("hurt parts (HitDataSet): %u%s\n", d.nhurt, ho.n ? ", posed (forward up, model space at the model's scale)" : "");
    s32 wsub = brawl_enemy_sub(&d, "Wait");
    for (u32 k = 0; k < d.nhurt; k++) {
        printf("  part %u: bone %d offset (%g %g %g) stretch (%g %g %g) radius %g", k, (int)d.hurt[k].bone, (double)d.hurt[k].a[0], (double)d.hurt[k].a[1], (double)d.hurt[k].a[2],
               (double)d.hurt[k].b[0], (double)d.hurt[k].b[1], (double)d.hurt[k].b[2], (double)d.hurt[k].radius);
        if (ho.n && wsub >= 0 && d.hurt_nsmp[wsub]) {
            const BrawlEnemyHurtPose *p = &ho.pose[d.hurt_sub[wsub] + k];
            printf("  Wait f0: (%.1f %.1f)-(%.1f %.1f) r %.2f", p->a[0] / 16.0, p->a[1] / 16.0, p->b[0] / 16.0, p->b[1] / 16.0, p->r / 256.0);
        }
        printf("\n");
    }
    if (ho.n) printf("  posed: %u samples x parts (%u bytes)\n", ho.n, (unsigned)(ho.n * sizeof *ho.pose));
    free(ho.pose), free(ho.ltrk);
    printf("param:");
    for (int k = 0; k < 24; k++) printf(" %g", (double)d.param[k]);
    printf("\nIC floats 4000+k:");
    for (int k = 0; k < 16; k++) printf(" %g", (double)d.icf[k]);
    printf("\nown block (header word 6; word: float / int bits):");
    for (int k = 0; k < BEN_NOWN; k++) {
        u32 b;
        memcpy(&b, &d.own[k], 4);
        printf(" %d:%g/%d", k, (double)d.own[k], (int)b);
    }
    printf("\nstatus descriptors' word 3 (situation << 28, jostle bit 1):");
    for (u32 k = 0; k < BEN_MAX_STATUS && k < 40; k++) if (d.st_word3[k]) printf(" %u:%08x", k, (unsigned)d.st_word3[k]);
    printf("\nIC ints 24000+k:");
    for (int k = 0; k < 8; k++) printf(" %d", (int)d.ici[k]);
    printf("\nkinetic records (66 xx record numbers 14 +; type speed accel floor ceiling angle; 35791 leaves a value): %u\n", d.nkin);
    for (u32 k = 0; k < d.nkin; k++)
        printf("  rec %2u: %g %g %g %g %g %g  (per D: speed %g accel %g floor %g ceiling %g)\n", 14 + k, (double)d.kin[k][0], (double)d.kin[k][1], (double)d.kin[k][3], (double)d.kin[k][5], (double)d.kin[k][7], (double)d.kin[k][9], (double)d.kin[k][2], (double)d.kin[k][4], (double)d.kin[k][6], (double)d.kin[k][8]);
    printf("target-search units (area id, interval) and the area records of IC 44001 (id 6+: group shape x y w h; box centred x * facing, y from the enemy):\n");
    for (u32 k = 0; k < d.nsu; k++) printf("  unit %u: area %d interval %d + %g D\n", k, (int)d.su_id[k], (int)d.su_int[k], (double)d.su_intk[k]);
    for (u32 k = 0; k < d.narea; k++)
        printf("  area %u: group %u shape %u at (%g %g) size %g + %g L12 x %g + %g L12\n", 6 + k, d.area[k].group, d.area[k].shape, (double)d.area[k].x, (double)d.area[k].y, (double)d.area[k].w,
               (double)d.area[k].wk, (double)d.area[k].h, (double)d.area[k].hk);
    printf("motion path (a level's path model, else the debug sway): %u frames, %s, %s; first (%g %g), middle (%g %g), last (%g %g)\n", d.npath, d.path_loop ? "looped" : "once",
           d.path_level ? "from its level file" : "synthetic", (double)d.path[0][0], (double)d.path[0][1], (double)d.path[d.npath / 2][0], (double)d.path[d.npath / 2][1],
           (double)d.path[d.npath ? d.npath - 1 : 0][0], (double)d.path[d.npath ? d.npath - 1 : 0][1]);
    printf("values (emValueAccesser id=value; 3047..3059 / 3070 the enemy's own, the rest EnmCommon's):");
    for (int id = 3000; id <= 3072; id++)
        if (brawl_enemy_common(&d, id) != 0.0F) printf(" %d=%g", id, (double)brawl_enemy_common(&d, id));
    printf("\n");
    for (u32 i = 0; i < d.nsub; i++) {
        const BrawlEnemySub *s = &d.sub[i];
        printf("%3u %-28s blend %u flags %02x frames %d clip %d hitboxes %u%s\n", i, s->name, s->blend, s->flags, s->nframes, s->clip, s->nhb, "");
        for (u32 q = 0; q < s->nw; q++)
            printf("      weapon %u: descriptor %u (IC %u) at frame %d, bone place (model space) (%.2f %.2f %.2f)\n", q, s->wdesc[q], 44000u + d.wpn_tab[s->wdesc[q]], s->wfr[q], (double)s->wpos[q][0],
                   (double)s->wpos[q][1], (double)s->wpos[q][2]);
        if (s->move_z != 0.0F) printf("      TransN travels %.4f forward per frame\n", (double)s->move_z);
        for (u32 h = 0; h < s->nhb; h++) {
            const BrawlEnemyHb *b = &s->hb[h];
            printf("      f%d-%-3d id %d bone %d dmg %g%+g D ang %d kbg %g%+g D bkb %g%+g D wkb %g%+g D r %g off (%g %g %g) flags %08x\n", b->frame, b->end, b->id, b->bone,
                   (double)b->damage, (double)b->per_d[0], b->angle, (double)b->kbg, (double)b->per_d[1], (double)b->bkb, (double)b->per_d[2], (double)b->wkb, (double)b->per_d[3],
                   (double)b->radius, (double)b->off[0], (double)b->off[1], (double)b->off[2], b->flags);
            if (b->ntrack) {
                printf("        posed centre (model space) at its first / last frame: (%.2f %.2f %.2f) / (%.2f %.2f %.2f)\n", (double)b->trk[0][0], (double)b->trk[0][1], (double)b->trk[0][2],
                       (double)b->trk[b->ntrack - 1][0], (double)b->trk[b->ntrack - 1][1], (double)b->trk[b->ntrack - 1][2]);
            }
        }
    }
    for (u32 k = 0; k < BEN_WPNS; k++) {
        const BrawlEnemyWpn *wp = &d.wpn[k];
        if (!wp->valid) continue;
        printf("weapon descriptor %u (IC %u): slot %d life %d model %d (group %d) scale %g bone %d off (%g %g) speed [%g %g %g %g] angle [%g %g %g %g] acc %g flags %02x%02x%02x%02x, %u hitbox(es)\n", k,
               44000u + d.wpn_tab[k], wp->slot, wp->life, wp->model, wp->model + 10, (double)wp->scale, wp->bone, (double)wp->off[0], (double)wp->off[1], (double)wp->spd[0], (double)wp->spd[1],
               (double)wp->spd[2], (double)wp->spd[3], (double)wp->ang[0], (double)wp->ang[1], (double)wp->ang[2], (double)wp->ang[3], (double)wp->acc, wp->flags[0], wp->flags[1], wp->flags[2],
               wp->flags[3], wp->nhb);
        for (u32 h = 0; h < wp->nhb; h++) {
            const BrawlEnemyHb *b = &wp->hb[h];
            printf("      hitbox id %d bone %d dmg %g ang %d kbg %g bkb %g r %g off (%g %g %g) flags %08x\n", b->id, b->bone, (double)b->damage, b->angle, (double)b->kbg, (double)b->bkb,
                   (double)b->radius, (double)b->off[0], (double)b->off[1], (double)b->off[2], b->flags);
        }
    }
    return 0;
}

// One moveset-format child (a Sakurai archive, child 0 of ARC child `idx`) of adventure_common.arc, loaded into the arena.
static bool enemy_archive(Ctx *c, const BrawlArc *ac, int idx, BrawlMoveset *ms)
{
    int i = brawl_arc_find(ac, 1, idx);
    u32 sz = 0, fn = 0;
    u8 *own = NULL, *own2 = NULL;
    const u8 *cb = i >= 0 ? brawl_arc_child_bytes(ac, (u32)i, &sz, &own) : NULL;
    BrawlArc ca = { 0 };
    bool ok = false;
    if (cb && brawl_arc_parse(cb, sz, &ca)) {
        int i0 = brawl_arc_find(&ca, 1, 0);
        const u8 *f = i0 >= 0 ? brawl_arc_child_bytes(&ca, (u32)i0, &fn, &own2) : NULL;
        ok = f && brawl_moveset_load(&c->arena, f, fn, ms);
        brawl_arc_free(&ca);
    }
    free(own), free(own2);
    return ok;
}

// brawltool GAME enemyscripts [KIND [SUBNAME|SECTION]]: a Subspace enemy's archive as scripts (research/brawl/subspace.md §3): its sections and EnmCommon's (child 300),
// the data root's words, then each subaction's scripts of header tables 10..18 (all of them, or the subactions whose name holds SUBNAME), external calls resolved
// into EnmCommon by name; a SECTION name of either archive (statusAnimCmd_CommonWait...) dumps that section as a script.
static int cmd_enemyscripts(Ctx *c, int kind, const char *only)
{
    BrawlEnemyHome home;
    bool ok = brawl_enemy_home_open(&c->fs, kind, &home);
    BrawlMoveset ms, cm;
    memset(&ms, 0, sizeof ms), memset(&cm, 0, sizeof cm);
    if (!ok || !enemy_archive(c, home.home, 2 * kind, &ms) || !enemy_archive(c, &home.common, 300, &cm)) {
        fprintf(stderr, "brawltool: enemy %d or EnmCommon: not a moveset\n", kind);
        if (ok) brawl_enemy_home_close(&home);
        return 1;
    }
    BrawlScriptCtx ctx = { &c->arena, &ms, &cm, NULL, NULL, 0 };
    if (only && !strncmp(only, "hex:", 4)) {   // "hex:SECTION[:BYTES]" or "hex:=OFF[:BYTES]": raw words of the enemy archive (pointers relative to its data)
        char nm[96];
        snprintf(nm, sizeof nm, "%s", only + 4);
        char *colon = strchr(nm, ':');
        u32 nb = colon ? (u32)strtoul(colon + 1, NULL, 0) : 256u;
        if (colon) *colon = 0;
        DataAddr at = nm[0] == '=' ? ms.data + (u32)strtoul(nm + 1, NULL, 16) : brawl_moveset_section(&ms, nm);
        for (u32 o = 0; at && o < nb && brawl_moveset_contains(&ms, at + o, 4); o += 4) {
            u32 v = be_u32(data_ptr(&c->arena, at + o));
            f32 fv;
            memcpy(&fv, &v, 4);
            bool ptr = brawl_moveset_contains(&ms, v, 1) && v != 0;
            printf("@%06x +%03x  %08x  %s%x  %g\n", (unsigned)(at + o - ms.data), (unsigned)o, (unsigned)v, ptr ? "ptr =" : "", ptr ? (unsigned)(v - ms.data) : 0u, (double)fv);
        }
        brawl_moveset_free(&ms), brawl_moveset_free(&cm), brawl_enemy_home_close(&home);
        return 0;
    }
    for (int pass = 0; pass < 2 && only; pass++) {   // a section of either archive
        const BrawlMoveset *m = pass ? &cm : &ms;
        DataAddr at = brawl_moveset_section(m, only);
        if (!at) continue;
        BrawlScriptCtx sc_ctx = { &c->arena, m, &cm, NULL, NULL, 0 };
        BrawlScriptDiag d = { 0 };
        const Script *sc = brawl_script_translate(&sc_ctx, at, only, &d);
        printf("--- section %s (%s)\n", only, pass ? "EnmCommon" : "enemy");
        brawl_script_dump(stdout, sc);
        brawl_script_free(sc);
        brawl_moveset_free(&ms), brawl_moveset_free(&cm), brawl_enemy_home_close(&home);
        return 0;
    }
    if (!only) {
        for (u32 i = 0; i < ms.nsections; i++) printf("enemy section %-44s @%06x\n", ms.sec_name[i], ms.sec_addr[i] - ms.data);
        for (u32 i = 0; i < ms.nexternal; i++) printf("enemy external %s\n", ms.ext_name[i]);
        for (u32 i = 0; i < cm.nsections; i++) printf("EnmCommon section %-40s @%06x\n", cm.sec_name[i], cm.sec_addr[i] - cm.data);
    }
    DataAddr root = brawl_moveset_section(&ms, "data");
    if (only && !strcmp(only, "aiscripts")) {   // "aiscripts": each AI record's check and exec script as a script (its own, or EnmCommon's section by name)
        DataAddr tab = be_u32(data_ptr(&c->arena, root + 4 * 22));
        for (u32 i = 0; tab && i < BEN_MAX_AI && brawl_moveset_contains(&ms, tab + 4 * i, 4); i++) {
            DataAddr r = be_u32(data_ptr(&c->arena, tab + 4 * i));
            if (!r || !brawl_moveset_contains(&ms, r, 0x18)) break;
            for (u32 k = 0; k < 2; k++) {
                const char *ext = brawl_moveset_external_at(&ms, r + 8 + 4 * k);
                DataAddr sp = ext ? brawl_moveset_section(&cm, ext) : be_u32(data_ptr(&c->arena, r + 8 + 4 * k));
                const BrawlMoveset *m = ext ? &cm : &ms;
                if (!sp || !brawl_moveset_contains(m, sp, 8)) continue;
                printf("=== ai %u %s %s\n", i, k ? "exec" : "check", ext ? ext : "(own)");
                BrawlScriptCtx sc_ctx = { &c->arena, m, &cm, NULL, NULL, 0 };
                BrawlScriptDiag d = { 0 };
                const Script *sc = brawl_script_translate(&sc_ctx, sp, "ai", &d);
                brawl_script_dump(stdout, sc);
                brawl_script_free(sc);
            }
        }
        brawl_moveset_free(&ms), brawl_moveset_free(&cm), brawl_enemy_home_close(&home);
        return 0;
    }
    if (only && !strcmp(only, "ai")) {   // "ai": the AI records (data root word 22: priority, slot mask, check, exec, status, enabled, lock; external calls by name)
        DataAddr tab = be_u32(data_ptr(&c->arena, root + 4 * 22));
        for (u32 i = 0; tab && i < BEN_MAX_AI && brawl_moveset_contains(&ms, tab + 4 * i, 4); i++) {
            DataAddr r = be_u32(data_ptr(&c->arena, tab + 4 * i));
            if (!r || !brawl_moveset_contains(&ms, r, 0x18)) break;
            const char *cx = brawl_moveset_external_at(&ms, r + 8), *ex = brawl_moveset_external_at(&ms, r + 12);
            const u8 *b = data_ptr(&c->arena, r + 20);
            char cs[64], es[64];   // (an own script is named by its offset: brawltool GAME enemyscripts KIND =OFF[,OFF..] prints it)
            snprintf(cs, sizeof cs, "%s", cx ? cx : "(own)");
            snprintf(es, sizeof es, "%s", ex ? ex : "(own)");
            if (!cx) snprintf(cs, sizeof cs, "(own =%x)", (unsigned)be_u32(data_ptr(&c->arena, r + 8)));
            if (!ex) snprintf(es, sizeof es, "(own =%x)", (unsigned)be_u32(data_ptr(&c->arena, r + 12)));
            printf("ai %2u prio %4d slots %03x check %-44s exec %-30s status %3d on %u lock %u\n", i, (s32)be_u32(data_ptr(&c->arena, r)), be_u32(data_ptr(&c->arena, r + 4)),
                   cs, es, (s32)be_u32(data_ptr(&c->arena, r + 16)), b[0], b[1]);
        }
        brawl_moveset_free(&ms), brawl_moveset_free(&cm), brawl_enemy_home_close(&home);
        return 0;
    }
    if (only && !strcmp(only, "wpn")) {   // "wpn": each weapon descriptor's activation script (word 6) and every entry of its anim-cmd pack (word 28 -> {list, n})
        // ref: m41:3091c (the activation script), m41:318ac (executeAnimCmd(i): the pack list's entry i); descriptor offsets from the class's accessor (brawl_enemy_acc.c)
        DataAddr swb = brawl_moveset_contains(&ms, root + 4 * 8, 4) ? be_u32(data_ptr(&c->arena, root + 4 * 8)) : 0;
        const BrawlEnemyAcc *wac = brawl_enemy_acc(brawl_enemy_base_kind(kind));
        BrawlEnemyData *wd = calloc(1, sizeof *wd);   // (its weapon slots' tables: BrawlEnemyData.wpn_tab)
        if (wd && !brawl_enemy_load(&c->fs, kind, wd)) memset(wd->wpn_tab, 0xFF, sizeof wd->wpn_tab);
        for (u32 k = 0; swb && wac && wd && k < BEN_WPNS; k++) {
            u32 woff = 0xFFFFFFFFu;
            for (u32 j = 0; j < wac->np; j++)
                if (wac->p[j][0] == wd->wpn_tab[k]) woff = wac->p[j][1];
            DataAddr dd = swb + woff;
            if (woff == 0xFFFFFFFFu || !brawl_moveset_contains(&ms, dd, 4 * 31)) continue;
            DataAddr act = be_u32(data_ptr(&c->arena, dd + 4 * 6)), ps = be_u32(data_ptr(&c->arena, dd + 4 * 28));
            DataAddr list = ps && brawl_moveset_contains(&ms, ps, 8) ? be_u32(data_ptr(&c->arena, ps)) : 0;
            u32 cnt = list ? be_u32(data_ptr(&c->arena, ps + 4)) : 0;
            printf("=== weapon %u (IC %u) activation @%06x, pack of %u\n", k, 44000u + wd->wpn_tab[k], act ? act - ms.data : 0, cnt);
            if (act && brawl_moveset_contains(&ms, act, 8)) {
                BrawlScriptDiag d = { 0 };
                const Script *sc = brawl_script_translate(&ctx, act, "weapon activation", &d);
                brawl_script_dump(stdout, sc);
                brawl_script_free(sc);
            }
            for (u32 i = 0; list && i < cnt && i < 16 && brawl_moveset_contains(&ms, list + 8 * i, 8); i++) {
                DataAddr sp = be_u32(data_ptr(&c->arena, list + 8 * i));
                printf("--- pack entry %u @%06x\n", i, sp ? sp - ms.data : 0);
                if (!sp || !brawl_moveset_contains(&ms, sp, 8)) continue;
                BrawlScriptDiag d = { 0 };
                const Script *sc = brawl_script_translate(&ctx, sp, "weapon pack", &d);
                brawl_script_dump(stdout, sc);
                brawl_script_free(sc);
            }
        }
        free(wd);
        brawl_moveset_free(&ms), brawl_moveset_free(&cm), brawl_enemy_home_close(&home);
        return 0;
    }
    if (only && only[0] == '=') {   // "=OFF[,OFF..]": the scripts at these data offsets (hex; the AI records' check / exec scripts)
        for (const char *q = only + 1; *q;) {
            char *end;
            DataAddr sp = ms.data + (DataAddr)strtoul(q, &end, 16);
            printf("=== at %06x\n", sp - ms.data);
            if (brawl_moveset_contains(&ms, sp, 8)) {
                BrawlScriptDiag d = { 0 };
                const Script *sc = brawl_script_translate(&ctx, sp, only, &d);
                brawl_script_dump(stdout, sc);
                brawl_script_free(sc);
            }
            if (end == q) break;
            q = *end == ',' ? end + 1 : end;
        }
        brawl_moveset_free(&ms), brawl_moveset_free(&cm), brawl_enemy_home_close(&home);
        return 0;
    }
    if (only && only[0] == '@') {   // "@W": the table at data-root word W, every entry a script (the status tables: words 19..21)
        u32 wd = (u32)atoi(only + 1);
        DataAddr tab = brawl_moveset_contains(&ms, root + 4 * wd, 4) ? be_u32(data_ptr(&c->arena, root + 4 * wd)) : 0;
        for (u32 i = 0; tab && i < 160 && brawl_moveset_contains(&ms, tab + 4 * i, 4); i++) {
            DataAddr sp = be_u32(data_ptr(&c->arena, tab + 4 * i));
            if (!sp || !brawl_moveset_contains(&ms, sp, 8)) continue;
            if (!be_u32(data_ptr(&c->arena, sp)) && !be_u32(data_ptr(&c->arena, sp + 4))) continue;
            printf("=== word %u entry %u @%06x\n", wd, i, sp - ms.data);
            BrawlScriptDiag d = { 0 };
            const Script *sc = brawl_script_translate(&ctx, sp, only, &d);
            brawl_script_dump(stdout, sc);
            brawl_script_free(sc);
        }
        brawl_moveset_free(&ms), brawl_moveset_free(&cm), brawl_enemy_home_close(&home);
        return 0;
    }
    printf("data root:");
    for (int i = 0; i < 32 && brawl_moveset_contains(&ms, root + 4 * i, 4); i++) printf(" %08x", be_u32(data_ptr(&c->arena, root + 4 * i)));
    putchar('\n');
    // data root word 27 (emValueAccesser IC 43027): the ground shape's data, given to the ground module (m41:2b43c); its first words as floats
    DataAddr gs = brawl_moveset_contains(&ms, root + 4 * 27, 4) ? (DataAddr)be_u32(data_ptr(&c->arena, root + 4 * 27)) : 0;
    if (gs && brawl_moveset_contains(&ms, gs, 48)) {
        printf("ground shape (data root word 27):");
        for (int i = 0; i < 12; i++) {
            u32 v = be_u32(data_ptr(&c->arena, gs + 4 * i));
            f32 f;
            memcpy(&f, &v, 4);
            printf(" %08x(%g)", v, (double)f);
        }
        putchar('\n');
    }
    DataAddr ft = root ? (DataAddr)be_u32(data_ptr(&c->arena, root)) : 0;   // (the loader relocates pointers to arena addresses)
    for (u32 i = 0; i < BEN_MAX_SUB && ft && brawl_moveset_contains(&ms, ft + 8 * i, 8); i++) {
        u32 np = be_u32(data_ptr(&c->arena, ft + 8 * i + 4));
        if (!np || !brawl_moveset_contains(&ms, np, 4)) break;
        const char *nm = (const char *)data_ptr(&c->arena, np);
        if (*nm < 'A' || *nm > 'z') break;
        if (only && !strstr(nm, only)) continue;
        printf("=== sub %u %s\n", i, nm);
        for (u32 t = 10; t < 19; t++) {
            u32 tab = be_u32(data_ptr(&c->arena, root + 4 * t));
            if (!tab || !brawl_moveset_contains(&ms, tab + 4 * i, 4)) continue;
            u32 sp = be_u32(data_ptr(&c->arena, tab + 4 * i));
            if (!sp || !brawl_moveset_contains(&ms, sp, 8) || !be_u32(data_ptr(&c->arena, sp))) continue;
            printf("--- table %u\n", t);
            BrawlScriptDiag d = { 0 };
            const Script *sc = brawl_script_translate(&ctx, sp, nm, &d);
            brawl_script_dump(stdout, sc);
            brawl_script_free(sc);
        }
    }
    brawl_moveset_free(&ms), brawl_moveset_free(&cm), brawl_enemy_home_close(&home);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fputs("usage: brawltool GAME info|ls [FILTER]|extract PATH OUT [CHILD[/CHILD..]]|arc PATH|fighter NAME|common|skeleton NAME|\n"
              "       subactions NAME|clip NAME SUB [JOINT]|clips NAME|restsweep NAME [VS|-] [BONE..]|script NAME SUB [THREAD]|\n"
              "       action NAME ID [exit]|section [NAME]|scripts [NAME]|params [NAME|common] [-v]|stage NAME|check|\n"
              "       adventure [LEVEL [TAG|-a|--svg OUT]]\n", stderr);
        return 2;
    }
    char err[512];
    Ctx c = { 0 };
    c.disc = brawl_disc_open(argv[1], err, sizeof err);
    if (!c.disc) { fprintf(stderr, "brawltool: %s\n", err); return 1; }
    c.fs.disc = c.disc;
    brawl_fs_borrow(&c.fs);   // brawl_fighter_available (mod fighters) reads this filesystem in tools
    data_arena_init(&c.arena, 512u << 20);
    const char *cmd = argv[2];
    int rc = 0;
    if (!strcmp(cmd, "info")) {
        printf("%s rev %d\n", brawl_disc_game_id(c.disc), brawl_disc_revision(c.disc));
    } else if (!strcmp(cmd, "ls")) {
        brawl_disc_walk(c.disc, print_entry, argc > 3 ? argv[3] : NULL);
    } else if (!strcmp(cmd, "extract") && argc > 4) {
        u32 n;
        u8 *buf = read_file(&c, argv[3], &n);
        if (!buf) return 1;
        // a child path I/J/..: walk nested ARCs, each child decompressed (brawl_arc_child_bytes; `arc PATH` lists them)
        for (const char *p = argc > 5 ? argv[5] : NULL; p && *p;) {
            char *end;
            long idx = strtol(p, &end, 10);
            BrawlArc arc;
            if (end == p || !brawl_arc_parse(buf, n, &arc)) {
                fprintf(stderr, "brawltool: not an ARC at child path %s\n", p);
                free(buf);
                return 1;
            }
            if (idx < 0 || idx >= arc.nchildren) {
                fprintf(stderr, "brawltool: no child %ld (the ARC has %u)\n", idx, arc.nchildren);
                brawl_arc_free(&arc);
                free(buf);
                return 1;
            }
            u8 *owned = NULL;
            u32 cn = 0;
            const u8 *cb = brawl_arc_child_bytes(&arc, (u32)idx, &cn, &owned);
            u8 *copy = cb ? malloc(cn ? cn : 1) : NULL;
            if (copy) memcpy(copy, cb, cn);
            free(owned);
            brawl_arc_free(&arc);
            free(buf);
            if (!copy) { fprintf(stderr, "brawltool: child %ld has no data\n", idx); return 1; }
            buf = copy, n = cn;
            p = *end == '/' ? end + 1 : end;
        }
        FILE *o = fopen(argv[4], "wb");
        if (!o) { fprintf(stderr, "brawltool: cannot write %s\n", argv[4]); return 1; }
        fwrite(buf, 1, n, o);
        fclose(o);
        free(buf);
    } else if (!strcmp(cmd, "arc") && argc > 3) {
        rc = cmd_arc(&c, argv[3]);
    } else if (!strcmp(cmd, "fighter") && argc > 3) {
        rc = cmd_fighter(&c, argv[3]);
    } else if (!strcmp(cmd, "common")) {
        rc = cmd_common(&c);
    } else if (!strcmp(cmd, "skeleton") && argc > 3) {
        rc = cmd_skeleton(&c, argv[3]);
    } else if (!strcmp(cmd, "subactions") && argc > 3) {
        rc = cmd_subactions(&c, argv[3]);
    } else if (!strcmp(cmd, "clip") && argc > 4) {
        rc = cmd_clip(&c, argv[3], argv[4], argc > 5 ? argv[5] : NULL);
    } else if (!strcmp(cmd, "hurtboxes") && argc > 3) {
        rc = cmd_hurtboxes(&c, argv[3]);
    } else if (!strcmp(cmd, "artpose") && argc > 6) {
        rc = cmd_artpose(&c, argv[3], atoi(argv[4]), atoi(argv[5]), (f32)atof(argv[6]), argc - 7, argv + 7);
    } else if (!strcmp(cmd, "pose") && argc > 5) {
        rc = cmd_pose(&c, argv[3], argv[4], (f32)atof(argv[5]), argc - 6, argv + 6);
    } else if (!strcmp(cmd, "clips") && argc > 3) {
        rc = cmd_clips(&c, argv[3]);
    } else if (!strcmp(cmd, "restsweep") && argc > 3) {
        rc = cmd_restsweep(&c, argv[3], argc > 4 && strcmp(argv[4], "-") ? argv[4] : NULL, argv + 5, argc > 5 ? argc - 5 : 0);
    } else if (!strcmp(cmd, "script") && argc > 4) {
        rc = cmd_script(&c, argv[3], argv[4], argc > 5 ? argv[5] : NULL, false, false);
    } else if (!strcmp(cmd, "action") && argc > 4) {
        rc = cmd_script(&c, argv[3], argv[4], NULL, true, argc > 5 && !strcmp(argv[5], "exit"));
    } else if (!strcmp(cmd, "words") && argc > 4) {
        rc = cmd_words(&c, argv[3], argv[4], argc > 5 ? (u32)atoi(argv[5]) : 16);
    } else if (!strcmp(cmd, "costmodels") && argc > 4) {
        rc = cmd_costmodels(&c, argv[3], atoi(argv[4]));
    } else if (!strcmp(cmd, "articles") && argc > 3) {
        rc = cmd_articles(&c, argv[3], argc > 4 ? atoi(argv[4]) : -1);
    } else if (!strcmp(cmd, "scriptat") && argc > 4) {
        rc = cmd_scriptat(&c, argv[3], argv[4]);
    } else if (!strcmp(cmd, "copyfile") && argc > 3) {
        rc = cmd_copyfile(&c, argv[3], argc - 4, argv + 4);
    } else if (!strcmp(cmd, "enemyscripts")) {
        rc = cmd_enemyscripts(&c, argc > 3 ? atoi(argv[3]) : 23, argc > 4 ? argv[4] : NULL);
    } else if (!strcmp(cmd, "enemy")) {
        rc = cmd_enemy(&c, argc > 3 ? atoi(argv[3]) : 23);
    } else if (!strcmp(cmd, "section")) {
        rc = cmd_section(&c, argc > 3 ? argv[3] : NULL);
    } else if (!strcmp(cmd, "check")) {
        rc = cmd_check(&c);
    } else if (!strcmp(cmd, "adventure")) {
        rc = cmd_adventure(&c, argc > 3 ? argv[3] : NULL, argc > 4 ? argv[4] : NULL, argc > 5 ? argv[5] : NULL);
    } else if (!strcmp(cmd, "stage") && argc > 3) {
        rc = cmd_stage(&c, argv[3]);
    } else if (!strcmp(cmd, "params")) {
        const char *who = argc > 3 && strcmp(argv[3], "-v") ? argv[3] : NULL;
        rc = cmd_params(&c, who, argc > 3 && !strcmp(argv[argc - 1], "-v"));
    } else if (!strcmp(cmd, "scripts")) {
        rc = cmd_scripts(&c, argc > 3 ? argv[3] : NULL);
    } else {
        fprintf(stderr, "brawltool: unknown command %s\n", cmd);
        rc = 2;
    }
    data_arena_free(&c.arena);
    brawl_disc_close(c.disc);
    return rc;
}
