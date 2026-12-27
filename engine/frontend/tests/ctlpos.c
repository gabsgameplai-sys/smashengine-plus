// frontend_ctlpos — controller positions and names (ctlpos.h, ctlname.h; FRONTEND §3.10 "Controller names"):
//   - the position identity: keys round trip; the gamepads' indices (lowest free on connect, kept until disconnect: a pad
//     unplugged leaves a gap the next one fills, the others keep theirs); two adapters; a gap in an adapter's ports;
//   - names: what counts as one, the cleaning, the store (create, list, a layout per type saved and read back, delete);
//   - the names on positions: set, one name on many positions, unset, a rename / delete following, the settings lines' round trip;
//   - the move from the controls profiles: each profile a name, the ports' defaults on the positions they read, the keyboard
//     halves' keys and walk lean into the keyboard layouts, a clash of cleaned names, and nothing done twice.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ctlname.h"
#include "ctlpos.h"

static int s_fail;
static void check(bool ok, const char *what)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

typedef struct Lines { char k[32][32], v[32][8]; s32 n; } Lines;
static void put_line(void *u, const char *k, const char *v)
{
    Lines *l = u;
    if (l->n < 32) snprintf(l->k[l->n], 32, "%s", k), snprintf(l->v[l->n], 8, "%s", v), l->n++;
}

int main(void)
{
    printf("positions\n");
    {
        const CtlPos ps[] = { ctlpos_keys(0), ctlpos_keys(1), ctlpos_pad(0), ctlpos_pad(11), ctlpos_gc(0, 1), ctlpos_gc(1, 3), ctlpos_router(2) };
        bool rt = true;
        for (size_t i = 0; i < sizeof ps / sizeof ps[0]; i++) {
            char k[CTLPOS_KEY_LEN];
            CtlPos back;
            rt &= ctlpos_parse(ctlpos_key(ps[i], k, sizeof k), &back) && ctlpos_eq(back, ps[i]);
        }
        check(rt, "every kind's key reads back as the same position");
        char k[CTLPOS_KEY_LEN];
        check(!strcmp(ctlpos_key(ctlpos_gc(0, 1), k, sizeof k), "gamecube.1.2") && !strcmp(ctlpos_key(ctlpos_pad(1), k, sizeof k), "gamepad.2"),
              "keys are 1-based: gamecube.1.2 is the first adapter's port 2, gamepad.2 the second gamepad");
        CtlPos x;
        check(!ctlpos_parse("gamecube.1.5", &x) && !ctlpos_parse("keyboard.3", &x) && !ctlpos_parse("gamepad.0", &x) && !ctlpos_parse("gamepad.2x", &x) &&
                  !ctlpos_parse("p1", &x),
              "not positions: an adapter's port 5, a third keyboard half, index 0, trailing text, an old port");
        check(ctlpos_type(ctlpos_router(0)) == CTLD_GC && ctlpos_type(ctlpos_gc(1, 0)) == CTLD_GC && ctlpos_type(ctlpos_pad(3)) == CTLD_PAD &&
                  ctlpos_type(ctlpos_keys(1)) == CTLD_KEYS,
              "types: a router port and an adapter port are GameCube, an SDL pad generic, a half the keyboard");
    }
    {
        CtlPosAlloc al;
        ctlpos_alloc_init(&al);
        const s32 a = ctlpos_alloc_connect(&al, 100), b = ctlpos_alloc_connect(&al, 200), c = ctlpos_alloc_connect(&al, 300);
        check(a == 0 && b == 1 && c == 2, "pads connected in order take 1, 2, 3");
        check(ctlpos_alloc_connect(&al, 200) == 1, "a pad already connected keeps its index");
        ctlpos_alloc_disconnect(&al, 100);
        check(ctlpos_alloc_find(&al, 200) == 1 && ctlpos_alloc_find(&al, 300) == 2, "the first unplugged: the others keep theirs (no shuffle)");
        check(ctlpos_alloc_connect(&al, 400) == 0, "the next pad fills the gap: it is the first gamepad now");
        ctlpos_alloc_disconnect(&al, 200);
        ctlpos_alloc_disconnect(&al, 300);
        check(ctlpos_alloc_connect(&al, 100) == 1, "pad A back after the others left: the lowest free index, 2");
        ctlpos_alloc_disconnect(&al, 999);
        check(ctlpos_alloc_find(&al, 400) == 0 && ctlpos_alloc_find(&al, 100) == 1, "a device that holds none leaving changes nothing");
        // two adapters: adapter indices as pads; ports are the adapters' own
        CtlPosAlloc ad;
        ctlpos_alloc_init(&ad);
        const s32 a1 = ctlpos_alloc_connect(&ad, 0xA1), a2 = ctlpos_alloc_connect(&ad, 0xA2);
        check(a1 == 0 && a2 == 1, "two adapters: 1 and 2 in the order they connected");
        ctlpos_alloc_disconnect(&ad, 0xA1);
        check(ctlpos_alloc_find(&ad, 0xA2) == 1 && ctlpos_alloc_connect(&ad, 0xA1) == 0, "adapter 1 replugged is adapter 1 again; adapter 2 kept its index");
        // a gap in the ports: the positions are the printed ports
        const CtlPos p1 = ctlpos_gc(a2, 0), p3 = ctlpos_gc(a2, 2);
        check(!ctlpos_eq(p1, p3) && p3.b == 2, "ports 1 and 3 plugged in: positions 2.1 and 2.3 (a gap stays a gap)");
    }

    printf("names\n");
    {
        check(ctln_ok("FOX") && ctln_ok("A") && ctln_ok("P1") && ctln_ok("ABCD") && !ctln_ok("") && !ctln_ok("ABCDE") && !ctln_ok("fox") &&
                  !ctln_ok("A B") && !ctln_ok("-") && !ctln_ok("+"),
              "a name: 1..4 of A-Z, 0-9 (not lower case, spaces, '-' or '+', which the list uses)");
        char c[CTLN_LEN];
        ctln_clean("Melee main", c);
        bool ok1 = !strcmp(c, "MELE");
        ctln_clean("p1", c);
        bool ok2 = !strcmp(c, "P1");
        ctln_clean("!!", c);
        check(ok1 && ok2 && !c[0], "cleaning: \"Melee main\" -> MELE, \"p1\" -> P1, \"!!\" -> nothing");
    }
    char dir[256];
    {
        const char *t = getenv("TMPDIR");
        snprintf(dir, sizeof dir, "%s/frontend_ctlpos.%ld", t && *t ? t : "/tmp", (long)getpid());
        mkdir(dir, 0755);
    }
    {
        char err[300];
        check(ctln_list(dir, NULL, 0) == 0, "no names in a fresh folder");
        check(ctln_create(dir, "FOX", NULL, err, sizeof err) == 0 && ctln_create(dir, "AB", NULL, err, sizeof err) == 0, "FOX and AB made");
        check(ctln_create(dir, "FOX", NULL, err, sizeof err) != 0 && ctln_create(dir, "fox", NULL, err, sizeof err) != 0, "FOX again, or lower case: refused");
        char names[8][CTLN_LEN];
        const s32 n = ctln_list(dir, names, 8);
        check(n == 2 && !strcmp(names[0], "AB") && !strcmp(names[1], "FOX"), "listed sorted: AB, FOX");
        CtlProfile g, k, back;
        check(ctln_load(dir, "FOX", CTLD_GC, &g, err, sizeof err) == 0 && !strcmp(g.name, "FOX") && g.tab[CTLP_TAB_ALL].v[CTL_F_MAP_B] == 0,
              "a type never saved: its defaults, named FOX");
        ctlp_set(&g, CTLP_TAB_ALL, CTL_F_MAP_B, CTL_ACT_JUMP);
        ctln_load(dir, "FOX", CTLD_KEYS, &k, err, sizeof err);
        k.keys[5] = 13, ctlp_set(&k, CTLP_TAB_ALL, CTL_F_WALK, 60);
        check(ctln_save(dir, "FOX", CTLD_GC, &g, err, sizeof err) == 0 && ctln_save(dir, "FOX", CTLD_KEYS, &k, err, sizeof err) == 0, "GameCube and keyboard layouts saved");
        bool same = ctln_load(dir, "FOX", CTLD_GC, &back, err, sizeof err) == 0 && !memcmp(&back, &g, sizeof g);
        same &= ctln_load(dir, "FOX", CTLD_KEYS, &back, err, sizeof err) == 0 && !memcmp(&back, &k, sizeof k);
        check(same, "each read back the same (the keyboard's keys and walk lean too)");
        check(ctln_load(dir, "FOX", CTLD_PAD, &back, err, sizeof err) == 0 && back.tab[CTLP_TAB_ALL].v[CTL_F_MAP_B] == 0,
              "a layout per type: the gamepad's is still the defaults");
        check(ctln_save(dir, "NONE", CTLD_GC, &g, err, sizeof err) != 0 && ctln_load(dir, "NONE", CTLD_GC, &back, err, sizeof err) != 0,
              "a name that doesn't exist: no save, no load");
        check(ctln_delete(dir, "AB", err, sizeof err) == 0 && !ctln_exists(dir, "AB") && ctln_list(dir, names, 8) == 1, "AB deleted");
    }

    printf("names on positions\n");
    {
        CtlAssignments as;
        memset(&as, 0, sizeof as);
        check(!ctlpos_name(&as, ctlpos_pad(1))[0], "nothing assigned: \"\" (the strip's +)");
        check(ctlpos_set_name(&as, ctlpos_pad(1), "FOX") && ctlpos_set_name(&as, ctlpos_gc(0, 0), "FOX") && ctlpos_set_name(&as, ctlpos_keys(0), "AB"),
              "FOX on gamepad 2 and adapter 1 port 1, AB on the keyboard's left half");
        check(!strcmp(ctlpos_name(&as, ctlpos_pad(1)), "FOX") && !strcmp(ctlpos_name(&as, ctlpos_gc(0, 0)), "FOX") && !ctlpos_name(&as, ctlpos_pad(0))[0],
              "one name on two positions; gamepad 1 has none");
        check(ctlpos_set_name(&as, ctlpos_pad(1), "WOLF") && !strcmp(ctlpos_name(&as, ctlpos_pad(1)), "WOLF") && !strcmp(ctlpos_name(&as, ctlpos_gc(0, 0)), "FOX"),
              "a new name on a position replaces its old one there only");
        check(!ctlpos_set_name(&as, ctlpos_pad(2), "toolong") && !ctlpos_name(&as, ctlpos_pad(2))[0], "not a name: refused");
        Lines l = { .n = 0 };
        ctlpos_save_each(&as, put_line, &l);
        CtlAssignments back;
        memset(&back, 0, sizeof back);
        for (s32 i = 0; i < l.n; i++) ctlpos_load_kv(&back, l.k[i], l.v[i]);
        bool same = l.n == 3;
        const CtlPos ps[] = { ctlpos_pad(1), ctlpos_gc(0, 0), ctlpos_keys(0), ctlpos_pad(0) };
        for (size_t i = 0; i < 4; i++) same &= !strcmp(ctlpos_name(&as, ps[i]), ctlpos_name(&back, ps[i]));
        check(same, "the settings lines (name.gamepad.2 = WOLF ...) read back the same");
        check(ctlpos_load_kv(&back, "name.gamepad.9", "bad!") && !ctlpos_name(&back, ctlpos_pad(8))[0] && !ctlpos_load_kv(&back, "p1.pad", "0"),
              "a name line with a bad value is taken and ignored; another key is not a name line");
        check(ctlpos_rename_all(&as, "FOX", "KIT") == 1 && !strcmp(ctlpos_name(&as, ctlpos_gc(0, 0)), "KIT"), "a rename follows on every position");
        check(ctlpos_rename_all(&as, "KIT", NULL) == 1 && !ctlpos_name(&as, ctlpos_gc(0, 0))[0], "a deleted name leaves its positions");
        check(ctlpos_set_name(&as, ctlpos_pad(1), NULL) && !ctlpos_name(&as, ctlpos_pad(1))[0], "unset (the list's -)");
        bool full = true;
        for (s32 i = 0; i < CTLPOS_ASSIGN_MAX - 1; i++) full &= ctlpos_set_name(&as, ctlpos_pad(i + 10), "Z");
        check(!ctlpos_set_name(&as, ctlpos_pad(200), "Z"), "a full table refuses another");
        (void)full;
    }

    printf("the move from the profiles\n");
    {
        char d2[300], p[400], err[300];
        snprintf(d2, sizeof d2, "%s/old", dir);
        mkdir(d2, 0755);
        snprintf(p, sizeof p, "%s/controls", d2), mkdir(p, 0755);
        snprintf(p, sizeof p, "%s/controls/profiles", d2), mkdir(p, 0755);
        CtlProfile a, b, c;
        ctlp_init(&a, "P1"), ctlp_set(&a, CTLP_TAB_ALL, CTL_F_MAP_Z, CTL_ACT_NONE);
        ctlp_init(&b, "Melee main"), ctlp_set(&b, CTLP_TAB_GAME(1), CTL_F_UCF, 1);
        ctlp_init(&c, "Melee mains");   // (cleans to MELE as well: a clash)
        check(ctlp_save(d2, &a, err, sizeof err) == 0 && ctlp_save(d2, &b, err, sizeof err) == 0 && ctlp_save(d2, &c, err, sizeof err) == 0,
              "three old profiles");
        ctlp_set_port_default(d2, 0, "P1", err, sizeof err);
        ctlp_set_port_default(d2, 1, "Melee main", err, sizeof err);
        s16 keys[2][CTLP_KEYS];
        memset(keys, 0, sizeof keys);
        keys[0][5] = 13;   // (the left half's A on another key)
        CtlAssignments as;
        memset(&as, 0, sizeof as);
        const s32 made = ctln_migrate_profiles(d2, keys, 60, &as, err, sizeof err);
        char names[8][CTLN_LEN];
        const s32 n = ctln_list(d2, names, 8);
        check(made == 3 && n == 3 && !strcmp(names[0], "MEL2") && !strcmp(names[1], "MELE") && !strcmp(names[2], "P1"),
              "each profile a name: P1, MELE, and the clash MEL2");
        CtlProfile g, k;
        ctln_load(d2, "P1", CTLD_GC, &g, err, sizeof err);
        check(ctlp_get(&g, CTLP_TAB_ALL, CTL_F_MAP_Z) == CTL_ACT_NONE, "P1's GameCube layout is the old profile");
        ctln_load(d2, "MELE", CTLD_PAD, &g, err, sizeof err);
        check(ctlp_overridden(&g, CTLP_TAB_GAME(1), CTL_F_UCF), "MELE's gamepad layout kept its Melee override");
        check(!strcmp(ctlpos_name(&as, ctlpos_keys(0)), "P1") && !strcmp(ctlpos_name(&as, ctlpos_pad(0)), "P1") &&
                  !strcmp(ctlpos_name(&as, ctlpos_gc(0, 0)), "P1") && !strcmp(ctlpos_name(&as, ctlpos_keys(1)), "MELE") &&
                  !strcmp(ctlpos_name(&as, ctlpos_pad(1)), "MELE") && !strcmp(ctlpos_name(&as, ctlpos_gc(0, 1)), "MELE") &&
                  !ctlpos_name(&as, ctlpos_pad(2))[0],
              "the ports' defaults on the positions they read: P1 on the left half, gamepad 1 and adapter port 1; MELE on the right half, 2 and 2");
        ctln_load(d2, "P1", CTLD_KEYS, &k, err, sizeof err);
        check(k.keys[5] == 13 && ctlp_get(&k, CTLP_TAB_ALL, CTL_F_WALK) == 60, "the left half's keys and the walk lean in P1's keyboard layout");
        ctln_load(d2, "MELE", CTLD_KEYS, &k, err, sizeof err);
        check(k.keys[5] == 0 && ctlp_get(&k, CTLP_TAB_ALL, CTL_F_WALK) == 60, "the right half's default keys; the walk lean (every half's) there too");
        CtlAssignments again;
        memset(&again, 0, sizeof again);
        check(ctln_migrate_profiles(d2, keys, 60, &again, err, sizeof err) == 0 && !ctlpos_name(&again, ctlpos_keys(0))[0], "run again: nothing (the names exist)");
        // no profiles, custom keys on the right half only: a name of its own
        char d3[300];
        snprintf(d3, sizeof d3, "%s/keysonly", dir);
        mkdir(d3, 0755);
        memset(keys, 0, sizeof keys);
        keys[1][0] = 80;
        memset(&as, 0, sizeof as);
        check(ctln_migrate_profiles(d3, keys, 0, &as, err, sizeof err) == 1 && !strcmp(ctlpos_name(&as, ctlpos_keys(1)), "P2") && !ctlpos_name(&as, ctlpos_keys(0))[0],
              "no profiles, the right half's keys changed: a name P2 on it");
        char d4[300];
        snprintf(d4, sizeof d4, "%s/fresh", dir);
        mkdir(d4, 0755);
        memset(keys, 0, sizeof keys);
        check(ctln_migrate_profiles(d4, keys, CTL_WALK_DEFAULT, &as, err, sizeof err) == 0 && ctln_list(d4, names, 8) == 0, "nothing to move: no names");
    }
    {
        char cmd[400];
        snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
        if (system(cmd) != 0) printf("(could not remove %s)\n", dir);
    }
    printf(s_fail ? "frontend_ctlpos: %d FAILED\n" : "frontend_ctlpos: all passed\n", s_fail);
    return s_fail ? 1 : 0;
}
