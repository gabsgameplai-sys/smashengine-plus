// brawl_adventure_test — the Subspace levels' placement data (brawl_adventure.h) on the user's own files: every level file's BLOCs parse
// with no unknown tag and every record of its tag's size; a known level's door, switch, item boxes and enemy generators come out where the
// game puts them; a second model (the mines' model in a GMIN record); the step-jump table joins the door to the next sub-level. SKIPs
// (77) without the game folder.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_adventure.h"
#include "brawl_arc.h"
#include "brawl_disc.h"
#include "sm_imagepath.h"

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); return 1; } } while (0)
#define NEAR(a, b) ((a) > (b) - 0.01F && (a) < (b) + 0.01F)

static BrawlFs s_fs;

static bool open_level(const char *path, BrawlAdvLevel *l)
{
    u32 n;
    u8 *b = brawl_fs_read(&s_fs, path, &n);
    BrawlArc a;
    if (!b || !brawl_arc_parse(b, n, &a)) {
        free(b);
        return false;
    }
    free(b);
    char err[64];
    bool ok = brawl_adv_level_open(&a, l, err, sizeof err);
    brawl_arc_free(&a);
    return ok;
}

static const BrawlAdvRec *find(const BrawlAdvLevel *l, const char *tag, u32 index)
{
    for (u32 i = 0; i < l->nrec; i++)
        if (!strcmp(l->rec[i].tag, tag) && l->rec[i].index == index) return &l->rec[i];
    return NULL;
}

static struct { char p[400][64]; u32 n; } s_files;
static void on_file(const char *path, u32 size, bool is_dir, void *user)
{
    (void)size, (void)user;
    if (!is_dir && !strncmp(path, "stage/adventure/", 16) && strstr(path, ".pac") && s_files.n < 400) snprintf(s_files.p[s_files.n++], 64, "%s", path);
}

int main(void)
{
    char err[256];
    BrawlDisc *disc = brawl_disc_open(SM_IMAGE_BRAWL(), err, sizeof err);
    if (!disc) {
        printf("SKIP: no Brawl game folder (%s)\n", err);
        return 77;
    }
    s_fs.disc = disc;

    // every level file
    brawl_disc_walk(disc, on_file, NULL);
    u32 levels = 0, recs = 0, unknown = 0, badsize = 0, spawns = 0, doors = 0;
    for (u32 i = 0; i < s_files.n; i++) {
        BrawlAdvLevel l;
        if (!open_level(s_files.p[i], &l)) continue;
        levels++, recs += l.nrec, unknown += l.unknown_tags, spawns += l.nspawn, doors += l.ndoor;
        for (u32 k = 0; k < l.nrec; k++) badsize += l.rec[k].type && l.rec[k].type->size && l.rec[k].size != l.rec[k].type->size;
        brawl_adv_level_free(&l);
    }
    printf("%u level files: %u records, %u enemy generators, %u doors\n", (unsigned)levels, (unsigned)recs, (unsigned)spawns, (unsigned)doors);
    CHECK(levels >= 260, "%u level files with placement data", (unsigned)levels);
    CHECK(!unknown && !badsize, "%u records of unknown tags, %u not of their tag's size", (unsigned)unknown, (unsigned)badsize);
    CHECK(recs > 9000 && spawns > 2000 && doors > 300, "counts");

    // The Jungle's first sub-level (060001): Goombas and Koopa Paratroopas, barrel cannons, one door to 060002
    BrawlAdvLevel l;
    CHECK(open_level("stage/adventure/060001.pac", &l), "060001");
    CHECK(l.nrec == 76 && l.nspawn == 25 && l.ndoor == 1, "060001: %u records, %u generators, %u doors", (unsigned)l.nrec, (unsigned)l.nspawn, (unsigned)l.ndoor);
    const BrawlAdvRec *door = find(&l, "GDOR", 0), *sw = find(&l, "GMWA", 0), *box = find(&l, "GIB2", 2), *cannon = find(&l, "GBC2", 1);
    CHECK(door && door->model == 102 && door->has_pos && NEAR(door->x, 3170) && NEAR(door->y, 190), "the door");
    CHECK(l.door[0].jump == 0x06000101u, "the door's jump %08X", (unsigned)l.door[0].jump);
    CHECK(sw && sw->model == 103 && NEAR(sw->x, 1300) && NEAR(sw->y, 15), "the switch");
    CHECK(box && box->model == 141 && box->coll == 103 && NEAR(box->x, 1344) && NEAR(box->y, 21), "the third item box");
    CHECK(cannon && cannon->model == 135 && NEAR(cannon->rot, 210), "the second cannon");
    CHECK(find(&l, "GBC2", 2) && find(&l, "GBC2", 2)->path == 111, "the third cannon rides motion path 111");
    const BrawlAdvSpawn *s0 = &l.spawn[0], *s4 = &l.spawn[4];
    CHECK(s0->kind == 0 && s0->count == 1 && NEAR(s0->x, 180) && NEAR(s0->y, -20) && s0->trigger == 0x00650100u, "generator 0");
    CHECK(s4->kind == 25 && !strcmp(l.enemy[0], "EnmKuribo") && !strcmp(l.enemy[25], "EnmPatapata"), "generator 4's Koopa Paratroopa");
    CHECK(l.spawn[5].path == 131, "generator 5 rides motion path 131");
    u16 r[8];
    CHECK(brawl_adv_level_model_refs(&l, 132, BADV_REF_MODEL, r, 8) == 5, "model 132 is five cannons");
    brawl_adv_level_free(&l);

    // a GMIN record's two models: the positions (+0x85, what the create takes) and the mine (+0x84)
    CHECK(open_level("stage/adventure/140106.pac", &l), "140106");
    const BrawlAdvRec *mine = find(&l, "GMIN", 0);
    CHECK(mine && mine->model == 121 && mine->part == 120, "the mines");
    brawl_adv_level_free(&l);

    // the step jumps of level 06: the door's jump leads to 060002's start point
    u32 n;
    u8 *b = brawl_fs_read(&s_fs, "stage/adventure/adventure_common.arc", &n);
    BrawlArc a, j;
    CHECK(b && brawl_arc_parse(b, n, &a), "adventure_common.arc");
    free(b);
    bool found = false;
    for (u32 i = 0; i < a.nchildren && !found; i++) {
        u8 *own = NULL;
        u32 sz;
        const u8 *d = a.child[i].redirect < 0 ? brawl_arc_child_bytes(&a, i, &sz, &own) : NULL;
        if (d && sz > 4 && !memcmp(d, "ARC", 3) && brawl_arc_parse(d, sz, &j)) {
            int k = !strcmp(j.name, "jump") ? brawl_arc_find(&j, 1, 6) : -1;
            if (k >= 0) {
                u8 *o2 = NULL;
                u32 s2;
                const u8 *t = brawl_arc_child_bytes(&j, (u32)k, &s2, &o2);
                BrawlAdvJump jj[64];
                u32 nj = t ? brawl_adv_jumps(t, s2, jj, 64) : 0;
                printf("level 06: %u step jumps\n", (unsigned)nj);
                for (u32 q = 0; q < nj; q++)
                    if (jj[q].from == 0x06000101u) found = jj[q].to == 0x06000200u && !strcmp(jj[q].name, "sj_02_start");
                free(o2);
            }
            brawl_arc_free(&j);
        }
        free(own);
    }
    brawl_arc_free(&a);
    CHECK(found, "the step jump 06000101 -> 06000200 sj_02_start");
    brawl_disc_close(disc);
    printf("ok\n");
    return 0;
}
