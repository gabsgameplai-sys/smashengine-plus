// frontend_ctlprofile — the players' controls profiles (ctlprofile.h, research/ui/controls_plan.md §3, §6), in a temporary settings
// folder (never the user's), no game data:
//   1. resolution: a game tab's override, else the All games value, else the game's default; overrides even when equal to All
//      games; reset to All games (a field, a tab); copy one game's overrides to another; the sim part resolved per game;
//   2. text: write then parse is the same profile; the file holds every All games field and only the overrides per game;
//   3. the store: save / load / list / create / rename / copy / delete; atomic writes leave no temporary file; names that map to
//      one file name are refused; a malformed file is reported (its line named), skipped by the list and never overwritten by a
//      save; a version this build does not know is refused;
//   4. the per-port defaults: set, read, cleared, followed by a rename; ctlp_for_port falls back to the defaults; ctlp_port_adopt
//      (an old setting moved into a port's profile once).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ctlprofile.h"

static int s_fail;

static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

static void put_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (f) fputs(text, f), fclose(f);
}

static bool file_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    static char buf[16384];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    return buf;
}

int main(void)
{
    char dir[256];
    const char *tmp = getenv("TMPDIR");
    snprintf(dir, sizeof dir, "%s/sm_ctlprofile_%d", tmp && *tmp ? tmp : "/tmp", (int)getpid());
    mkdir(dir, 0755);
    char err[400];

    printf("resolution\n");
    CtlProfile p;
    ctlp_init(&p, "Fox");
    SmInputOpts r = ctlp_resolve(&p, MGAME_MELEE);
    check(sm_inopts_is_default(&r), "a new profile resolves to every game's defaults");
    check(ctlp_set(&p, CTLP_TAB_ALL, CTL_F_TAP_JUMP, SM_INV_OFF) && ctlp_set(&p, CTLP_TAB_ALL, CTL_F_BUFFER, 3) &&
              ctlp_set(&p, CTLP_TAB_ALL, CTL_F_MAP_X, CTL_ACT_SHIELD),
          "All games: tap jump off, buffer 3, X shields");
    check(ctlp_get(&p, CTLP_TAB_GAME(MGAME_BRAWL), CTL_F_TAP_JUMP) == SM_INV_OFF && !ctlp_overridden(&p, CTLP_TAB_GAME(MGAME_BRAWL), CTL_F_TAP_JUMP),
          "a game tab shows the All games value, not overridden");
    check(ctlp_set(&p, CTLP_TAB_GAME(MGAME_MELEE), CTL_F_TAP_JUMP, SM_INV_ON) && ctlp_set(&p, CTLP_TAB_GAME(MGAME_MELEE), CTL_F_UCF, SM_INV_OFF),
          "Melee overrides tap jump on and UCF off");
    check(ctlp_set(&p, CTLP_TAB_GAME(MGAME_ULTIMATE), CTL_F_BUFFER, 3) && ctlp_overridden(&p, CTLP_TAB_GAME(MGAME_ULTIMATE), CTL_F_BUFFER),
          "an override equal to All games is still an override");
    check(ctlp_set(&p, CTLP_TAB_GAME(MGAME_ULTIMATE), CTL_F_BUFFER, 0) && ctlp_overridden(&p, CTLP_TAB_GAME(MGAME_ULTIMATE), CTL_F_BUFFER) &&
              ctlp_resolve(&p, MGAME_ULTIMATE).buffer == 0,
          "\"game default\" is a value: Ultimate overrides the buffer back to its own");
    check(ctlp_resolve_field(&p, MGAME_MELEE, CTL_F_TAP_JUMP) == SM_INV_ON && ctlp_resolve_field(&p, MGAME_BRAWL, CTL_F_TAP_JUMP) == SM_INV_OFF &&
              ctlp_resolve_field(&p, MGAME_SSB64, CTL_F_UCF) == 0,
          "resolved: the override, else All games, else the game's default");
    r = ctlp_resolve(&p, MGAME_MELEE);
    check(sm_inopts_get(&r, SM_INOPT_TAP_JUMP) == SM_INV_ON && sm_inopts_get(&r, SM_INOPT_UCF) == SM_INV_OFF && r.buffer == 3,
          "Melee's sim options: its overrides plus All games' buffer");
    SmInputOpts all[MGAME_COUNT];
    ctlp_resolve_all(&p, all);
    check(!memcmp(&all[MGAME_MELEE], &r, sizeof r) && all[MGAME_BRAWL].buffer == 3, "resolve_all is resolve per game");
    check(!ctlp_set(&p, CTLP_TAB_ALL, CTL_F_BUFFER, 31) && !ctlp_set(&p, 9, CTL_F_BUFFER, 1) && !ctlp_set(&p, CTLP_TAB_ALL, CTL_F_MAP_A, CTL_ACT_COUNT),
          "out-of-range values and tabs refused");
    ctlp_reset(&p, CTLP_TAB_GAME(MGAME_MELEE), CTL_F_TAP_JUMP);
    check(!ctlp_overridden(&p, CTLP_TAB_GAME(MGAME_MELEE), CTL_F_TAP_JUMP) && ctlp_resolve_field(&p, MGAME_MELEE, CTL_F_TAP_JUMP) == SM_INV_OFF &&
              ctlp_overridden(&p, CTLP_TAB_GAME(MGAME_MELEE), CTL_F_UCF),
          "reset to All games: that field only");
    ctlp_copy_overrides(&p, CTLP_TAB_GAME(MGAME_MELEE), CTLP_TAB_GAME(MGAME_SSB64));
    check(ctlp_overridden(&p, CTLP_TAB_GAME(MGAME_SSB64), CTL_F_UCF) && ctlp_resolve_field(&p, MGAME_SSB64, CTL_F_UCF) == SM_INV_OFF,
          "copy Melee's overrides to SSB64");
    ctlp_reset_tab(&p, CTLP_TAB_GAME(MGAME_SSB64));
    check(!p.tab[CTLP_TAB_GAME(MGAME_SSB64)].set, "reset a whole tab");

    printf("text\n");
    ctlp_set(&p, CTLP_TAB_ALL, CTL_F_DEADZONE, 12);
    ctlp_set(&p, CTLP_TAB_GAME(MGAME_SSB64), CTL_F_LAYOUT, SM_LAYOUT_N64);
    char text[8192];
    size_t len = ctlp_write(&p, text, sizeof text);
    // the input delay (2026-12-18): per game, Ultimate's 6 and nothing elsewhere
    check(ctlp_set(&p, CTLP_TAB_GAME(MGAME_ULTIMATE), CTL_F_DELAY, 6) && !ctlp_set(&p, CTLP_TAB_GAME(MGAME_ULTIMATE), CTL_F_DELAY, 11),
          "delay 6 on the Ultimate tab; 11 refused");
    len = ctlp_write(&p, text, sizeof text);
    check(strstr(text, "delay = 6") != NULL && ctlp_resolve(&p, MGAME_ULTIMATE).delay == 6 && ctlp_resolve(&p, MGAME_MELEE).delay == 0,
          "written as delay = 6; resolved for Ultimate only");
    check(len < sizeof text && strstr(text, "[all]") && strstr(text, "[melee]") && strstr(text, "ucf = \"off\"") && !strstr(text, "[brawl]") &&
              strstr(text, "deadzone = 12") && strstr(text, "layout = \"n64\""),
          "the text: every All games field, only the overridden tabs");
    // a keyboard layout's stick angles (2026-12-31): written only where not the default, read back the same
    p.keys[0] = 13, p.keys[16] = 20;   // (MOD Y on another key)
    p.ang_deg[CTLA_X_C_LEFT] = 3250, p.ang_str[CTLA_X_C_LEFT] = 9000, p.ang_str[CTLA_Y_VERT] = 7000;
    p.ang_deg[CTLA_DIAG] = 4500;   // (the default's own value: not written)
    len = ctlp_write(&p, text, sizeof text);
    check(strstr(text, "[keys]") && strstr(text, "mod_y = 20") && strstr(text, "modx_c_left = \"32.50 0.9000\"") &&
              strstr(text, "mody_vertical = \"0.7000\"") && !strstr(text, "diagonal ="),
          "the angles: MOD X C LEFT and MOD Y VERTICAL written, the plain diagonal (its default) not");
    p.ang_deg[CTLA_DIAG] = 0;
    CtlProfile q;
    ctlp_init(&q, NULL);
    check(ctlp_parse(&q, text, len, err, sizeof err) == 0 && !memcmp(&p, &q, sizeof p), "write then parse is the same profile");
    {
        const char *old = "version = 1\nname = \"R\"\n[keys]\nreach_up = 60\nreach_left = 2\n";   // (the stick reach of the same day)
        CtlProfile r;
        ctlp_init(&r, NULL);
        check(ctlp_parse(&r, old, strlen(old), err, sizeof err) == 0, "a layout with the old reach_* lines loads (they are ignored)");
        const char *bad[] = { "version = 1\nname = \"R\"\n[keys]\nmodx_diagonal = \"95 0.8\"\n",
                              "version = 1\nname = \"R\"\n[keys]\nmodx_diagonal = \"30 1.5\"\n",
                              "version = 1\nname = \"R\"\n[keys]\nmodx_horizontal = \"20 0.5\"\n",
                              "version = 1\nname = \"R\"\n[keys]\nmodx_diagonal = 30\n" };
        bool refused = true;
        for (s32 i = 0; i < 4; i++) {
            ctlp_init(&r, NULL);
            refused &= ctlp_parse(&r, bad[i], strlen(bad[i]), err, sizeof err) != 0;
        }
        check(refused, "an angle past 89, a strength past 1, an angle on a strength-only entry, a bare number: refused");
    }
    {   // what the keys give (ctlp_key_stick): HayBox's Melee mode's bytes (x 80) exactly, by default
        CtlProfile d;
        ctlp_init(&d, "D");
        static const struct { u32 held; s32 x, y, e; } kCases[] = {
            { CTLK_RIGHT, 80, 0, -1 },
            { CTLK_LEFT | CTLK_UP, -56, 56, CTLA_DIAG },
            { CTLK_RIGHT | CTLK_DOWN | CTLK_SHIELD, 56, -55, CTLA_SHIELD_DOWN },
            { CTLK_RIGHT | CTLK_UP | CTLK_SHIELD, 56, 56, CTLA_DIAG },
            { CTLK_LEFT | CTLK_MODX, -53, 0, CTLA_X_HORIZ },
            { CTLK_DOWN | CTLK_MODX, 0, -43, CTLA_X_VERT },
            { CTLK_RIGHT | CTLK_UP | CTLK_MODX, 59, 25, CTLA_X_DIAG },
            { CTLK_RIGHT | CTLK_DOWN | CTLK_MODX | CTLK_SHIELD, 51, -30, CTLA_X_SHIELD },
            { CTLK_RIGHT | CTLK_UP | CTLK_MODX | CTLK_C_DOWN, 56, 29, CTLA_X_C_DOWN },
            { CTLK_LEFT | CTLK_UP | CTLK_MODX | CTLK_C_LEFT, -63, 39, CTLA_X_C_LEFT },
            { CTLK_RIGHT | CTLK_UP | CTLK_MODX | CTLK_C_UP, 56, 41, CTLA_X_C_UP },
            { CTLK_RIGHT | CTLK_UP | CTLK_MODX | CTLK_C_RIGHT, 49, 42, CTLA_X_C_RIGHT },
            { CTLK_RIGHT | CTLK_MODY, 27, 0, CTLA_Y_HORIZ },
            { CTLK_UP | CTLK_MODY, 0, 59, CTLA_Y_VERT },
            { CTLK_RIGHT | CTLK_UP | CTLK_MODY, 25, 59, CTLA_Y_DIAG },
            { CTLK_RIGHT | CTLK_UP | CTLK_MODY | CTLK_SHIELD, 38, 70, CTLA_Y_SHIELD_UP },
            { CTLK_LEFT | CTLK_DOWN | CTLK_MODY | CTLK_SHIELD, -40, -68, CTLA_Y_SHIELD_DOWN },
            { CTLK_RIGHT | CTLK_UP | CTLK_MODY | CTLK_C_DOWN, 29, 56, CTLA_Y_C_DOWN },
            { CTLK_RIGHT | CTLK_UP | CTLK_MODY | CTLK_C_LEFT, 39, 63, CTLA_Y_C_LEFT },
            { CTLK_RIGHT | CTLK_UP | CTLK_MODY | CTLK_C_UP, 41, 56, CTLA_Y_C_UP },
            { CTLK_RIGHT | CTLK_UP | CTLK_MODY | CTLK_C_RIGHT, 51, 61, CTLA_Y_C_RIGHT },
            { CTLK_RIGHT | CTLK_UP | CTLK_MODX | CTLK_MODY, 56, 56, CTLA_DIAG },             // (both modifiers: neither)
            { CTLK_LEFT | CTLK_RIGHT | CTLK_UP, 0, 80, -1 },                                  // (left + right: neutral x)
            { CTLK_LEFT | CTLK_RIGHT | CTLK_UP | CTLK_DOWN, 0, 0, -2 },
            { CTLK_RIGHT | CTLK_UP | CTLK_MODX | CTLK_C_DOWN | CTLK_C_RIGHT, 49, 42, CTLA_X_C_RIGHT },   // (C right wins, as HayBox)
            { CTLK_RIGHT | CTLK_WALK, 36, 0, -1 },                                            // (the walk lean, 45 %)
        };
        bool all = true;
        for (size_t i = 0; i < sizeof kCases / sizeof kCases[0]; i++) {
            f32 x, y;
            const s32 e = ctlp_key_stick(&d, kCases[i].held, &x, &y);
            const s32 bx = (s32)(x * 80.0F + (x < 0.0F ? -0.5F : 0.5F)), by = (s32)(y * 80.0F + (y < 0.0F ? -0.5F : 0.5F));
            if (bx != kCases[i].x || by != kCases[i].y || e != kCases[i].e) {
                printf("    keys %03x: %d, %d from %d (want %d, %d from %d)\n", (unsigned)kCases[i].held, (int)bx, (int)by, (int)e,
                       (int)kCases[i].x, (int)kCases[i].y, (int)kCases[i].e);
                all = false;
            }
        }
        check(all, "the keys give HayBox's Melee bytes by default (plain, MOD X, MOD Y, the shield, the C angles, both, SOCD, walk)");
        check(ctlp_key_cstick_taken(CTLK_MODX) && ctlp_key_cstick_taken(CTLK_MODY) && !ctlp_key_cstick_taken(CTLK_MODX | CTLK_MODY) &&
                  !ctlp_key_cstick_taken(0),
              "one modifier held takes the C keys; both or none leave them the C-stick");
        f32 x, y;
        d.ang_deg[CTLA_X_C_LEFT] = 4500, d.ang_str[CTLA_X_C_LEFT] = 10000;
        ctlp_key_stick(&d, CTLK_RIGHT | CTLK_UP | CTLK_MODX | CTLK_C_LEFT, &x, &y);
        check(x > 0.7070F && x < 0.7073F && y > 0.7070F && y < 0.7073F, "an edited angle (45 degrees, strength 1) is what the keys give");
    }
    if (s_fail) printf("%s\n(%s)\n", text, err);

    printf("the store\n");
    check(ctlp_save(dir, &p, err, sizeof err) == 0, "save");
    char path[1024], tmpp[1100];
    ctlp_path(dir, "Fox", path, sizeof path);
    snprintf(tmpp, sizeof tmpp, "%s.tmp", path);
    check(file_exists(path) && !file_exists(tmpp), "the file is there, no temporary left");
    CtlProfile l;
    check(ctlp_load(dir, "Fox", &l, err, sizeof err) == 0 && !memcmp(&l, &p, sizeof p), "load gives the same profile");
    check(ctlp_resolve(&l, MGAME_ULTIMATE).delay == 6 && ctlp_resolve(&l, MGAME_SM4SH).delay == 0, "the loaded profile's delay: Ultimate's 6");
    check(ctlp_create(dir, "Marth main", err, sizeof err) == 0 && ctlp_create(dir, "Marth main", err, sizeof err) != 0, "create; again refused");
    check(ctlp_create(dir, "Marth?main", err, sizeof err) != 0, "a name that maps to the same file name refused");
    printf("    (%s)\n", err);
    check(ctlp_create(dir, "bad\"name", err, sizeof err) != 0 && ctlp_create(dir, "   ", err, sizeof err) != 0 && ctlp_create(dir, "", err, sizeof err) != 0,
          "names with quotes, blank or empty refused");
    char names[CTLP_MAX_PROFILES][CTLP_NAME_MAX];
    s32 bad = 0;
    s32 n = ctlp_list(dir, names, CTLP_MAX_PROFILES, &bad);
    check(n == 2 && !strcmp(names[0], "Fox") && !strcmp(names[1], "Marth main") && bad == 0, "list: both, sorted");
    check(ctlp_copy(dir, "Fox", "Fox 2", err, sizeof err) == 0 && ctlp_load(dir, "Fox 2", &l, err, sizeof err) == 0 &&
              !memcmp(l.tab, p.tab, sizeof p.tab) && !strcmp(l.name, "Fox 2"),
          "copy: the same tabs under the new name");
    check(ctlp_copy(dir, "Fox", "Marth main", err, sizeof err) != 0, "copy onto an existing name refused");
    check(ctlp_set_port_default(dir, 1, "Fox 2", err, sizeof err) == 0, "port 2's default: Fox 2");
    check(ctlp_rename(dir, "Fox 2", "Falco", err, sizeof err) == 0 && !ctlp_exists(dir, "Fox 2") && ctlp_load(dir, "Falco", &l, err, sizeof err) == 0 &&
              !memcmp(l.tab, p.tab, sizeof p.tab),
          "rename: the old file gone, the tabs kept");
    char pd[CTLP_NAME_MAX];
    check(ctlp_port_default(dir, 1, pd, sizeof pd) && !strcmp(pd, "Falco"), "the port default follows the rename");
    check(ctlp_rename(dir, "Falco", "falco", err, sizeof err) == 0 && ctlp_load(dir, "falco", &l, err, sizeof err) == 0, "rename to a different case");
    check(ctlp_rename(dir, "falco", "Marth main", err, sizeof err) != 0, "rename onto an existing name refused");
    check(ctlp_delete(dir, "falco", err, sizeof err) == 0 && !ctlp_exists(dir, "falco"), "delete");
    check(ctlp_load(dir, "falco", &l, err, sizeof err) != 0, "a deleted profile doesn't load");

    printf("malformed files\n");
    ctlp_path(dir, "Broken", path, sizeof path);
    const char *broken = "version = 1\nname = \"Broken\"\n[all]\nbuffer = \"lots\"\n";
    put_file(path, broken);
    check(ctlp_load(dir, "Broken", &l, err, sizeof err) != 0 && strstr(err, "line 4"), "a bad value: reported with its line");
    printf("    (%s)\n", err);
    CtlProfile nb;
    ctlp_init(&nb, "Broken");
    check(ctlp_save(dir, &nb, err, sizeof err) != 0 && !strcmp(slurp(path), broken), "a save over it is refused and the file is untouched");
    printf("    (%s)\n", err);
    n = ctlp_list(dir, names, CTLP_MAX_PROFILES, &bad);
    check(n == 2 && bad == 1, "the list skips it and counts it");
    put_file(path, "version = 2\nname = \"Broken\"\n");
    check(ctlp_load(dir, "Broken", &l, err, sizeof err) != 0 && strstr(err, "version"), "a newer version refused");
    put_file(path, "version = 1\nname = \"Broken\"\n[wii]\n");
    check(ctlp_load(dir, "Broken", &l, err, sizeof err) != 0, "an unknown table refused");
    put_file(path, "version = 1\nname = \"Broken\"\n[all]\nturbo = \"on\"\n");
    check(ctlp_load(dir, "Broken", &l, err, sizeof err) != 0, "an unknown field refused");
    put_file(path, "version = 1\n[all]\n");
    check(ctlp_load(dir, "Broken", &l, err, sizeof err) != 0, "no name refused");
    put_file(path, "# comment\nversion = 1   # trailing\nname = \"Broken\"\n\n[melee]\nucf = \"on\"\r\nbuffer = 4\n");
    check(ctlp_load(dir, "Broken", &l, err, sizeof err) == 0 && ctlp_overridden(&l, CTLP_TAB_GAME(MGAME_MELEE), CTL_F_UCF) &&
              ctlp_resolve(&l, MGAME_MELEE).buffer == 4,
          "comments, CRLF and a sparse file are fine");
    check(ctlp_delete(dir, "Broken", err, sizeof err) == 0, "a malformed file can be deleted");

    printf("port defaults\n");
    CtlProfile pp;
    check(ctlp_for_port(dir, 0, &pp, err, sizeof err) && !strcmp(pp.name, "P1") && sm_inopts_is_default(&(SmInputOpts){ 0 }), "no default: P1 of defaults");
    check(ctlp_set_port_default(dir, 0, "Fox", err, sizeof err) == 0 && ctlp_for_port(dir, 0, &pp, err, sizeof err) && !strcmp(pp.name, "Fox") &&
              ctlp_resolve(&pp, MGAME_MELEE).buffer == 3,
          "port 1's default: Fox, loaded");
    check(ctlp_set_port_default(dir, 3, "Nobody", err, sizeof err) == 0 && !ctlp_for_port(dir, 3, &pp, err, sizeof err) && !strcmp(pp.name, "P4"),
          "a default that doesn't load: reported, the defaults used");
    check(ctlp_set_port_default(dir, 0, NULL, err, sizeof err) == 0 && !ctlp_port_default(dir, 0, pd, sizeof pd), "cleared");

    printf("an old setting adopted (the app's C-stick mode into the SSB64 tab)\n");
    const s32 t64 = CTLP_TAB_GAME(MGAME_SSB64);
    check(ctlp_port_adopt(dir, 2, t64, CTL_F_CSTICK, SM_CSTICK_CBUTTONS, err, sizeof err) == 1 && ctlp_port_default(dir, 2, pd, sizeof pd) &&
              !strcmp(pd, "P3") && ctlp_for_port(dir, 2, &pp, err, sizeof err) && ctlp_resolve(&pp, MGAME_SSB64).cstick == SM_CSTICK_CBUTTONS &&
              ctlp_resolve(&pp, MGAME_MELEE).cstick == 0 && ctlp_get(&pp, CTLP_TAB_ALL, CTL_F_CSTICK) == 0,
          "a port without a default: the profile P3, made its default, overrides only the SSB64 tab's cstick");
    check(ctlp_port_adopt(dir, 2, t64, CTL_F_CSTICK, SM_CSTICK_SMASH, err, sizeof err) == 0 && ctlp_for_port(dir, 2, &pp, err, sizeof err) &&
              ctlp_resolve(&pp, MGAME_SSB64).cstick == SM_CSTICK_CBUTTONS,
          "once: a tab that already overrides it keeps its own");
    check(ctlp_set_port_default(dir, 0, "Fox", err, sizeof err) == 0 && ctlp_port_adopt(dir, 0, t64, CTL_F_CSTICK, SM_CSTICK_OFF, err, sizeof err) == 1 &&
              ctlp_for_port(dir, 0, &pp, err, sizeof err) && !strcmp(pp.name, "Fox") && ctlp_resolve(&pp, MGAME_SSB64).cstick == SM_CSTICK_OFF &&
              ctlp_resolve(&pp, MGAME_MELEE).buffer == 3,
          "a port's default profile gains it, keeping the rest");
    check(ctlp_port_adopt(dir, 3, t64, CTL_F_CSTICK, SM_CSTICK_OFF, err, sizeof err) == -1, "a default that doesn't load: refused, not replaced");
    check(ctlp_set_port_default(dir, 0, NULL, err, sizeof err) == 0, "(port 1's default cleared again)");
    check(ctlp_port_adopt(dir, 0, CTLP_TAB_ALL, CTL_F_CSTICK, SM_CSTICK_OFF, err, sizeof err) == -1 &&
              ctlp_port_adopt(dir, 0, t64, CTL_F_CSTICK, SM_CSTICK_COUNT, err, sizeof err) == -1 && !ctlp_port_default(dir, 0, pd, sizeof pd),
          "the All games tab or a value out of range: refused, nothing written");
    char pf[1024];
    snprintf(pf, sizeof pf, "%s/controls/ports.toml", dir);
    put_file(pf, "garbage\n");
    check(ctlp_set_port_default(dir, 0, "Fox", err, sizeof err) != 0 && !strcmp(slurp(pf), "garbage\n"), "a malformed ports file is not overwritten");

    char cmd[400];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
    if (system(cmd)) {}
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
