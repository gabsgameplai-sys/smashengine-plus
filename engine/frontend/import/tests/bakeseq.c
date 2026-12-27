// uiart_bakeseq — the pose studio's GPU-free half (bakeseq.h): the new keys of data/css/portrait_bake.toml (parse,
// resolution, the camera in the bake's hash only when set), the file rewritten in place (unchanged when nothing is
// edited, one table rewritten with its comments kept, a table dropped, new ones inserted in order) and parsed back to
// what was written, the shipped file's round trip, the camera's matrices, and the select screen's live-fighter state
// machine: hover (the still, loading), loaded (the still's frame exactly), still_play, the blend into idle, a press
// (idle into select), the select's end (back into idle), a release, another fighter starting over, and the spin; the
// loops' parts and seams (idle_frames, idle_loop wrap / pingpong / hold, idle_seam's crossfade, the lead-in from the
// still), their keys written and parsed back; the motion names made readable (bake_motion_name); a fighter without some
// of the spec's motions (bake_motion_fallbacks, bake_spec_rename_motion, bake_spec_rebase_still); the pose studio's cell-bodies mode
// (cell_bodies seeded by the first move, reset, saved key by key and read back).
// No game data. Exit 1 on any failure.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bakeseq.h"

static int s_fail;
#define CHECK(c, ...)                                                   \
    do {                                                                \
        if (!(c)) {                                                     \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                 \
            printf(__VA_ARGS__);                                        \
            printf("\n");                                               \
            s_fail = 1;                                                 \
        }                                                               \
    } while (0)

static BakeSpecs *parse(const char *text)
{
    BakeSpecs *s = malloc(sizeof *s);
    char err[160];
    if (bake_specs_parse(s, text, err, sizeof err)) {
        printf("FAIL parse: %s\n--\n%s--\n", err, text);
        s_fail = 1;
    }
    return s;
}

static bool same_specs(const BakeSpecs *a, const BakeSpecs *b)
{
    s32 na = 0, nb = 0;
    for (s32 i = 0; i < a->n; i++) {
        if (!a->t[i].set) continue;
        na++;
        const BakeSpecTable *t = bake_specs_find(b, a->t[i].game, a->t[i].id, a->t[i].costume);
        if (!t || !bake_spec_table_equal(&a->t[i], t)) {
            printf("  differs: game %d %s c%d\n", (int)a->t[i].game, a->t[i].id, (int)a->t[i].costume);
            return false;
        }
    }
    for (s32 i = 0; i < b->n; i++) nb += b->t[i].set != 0;
    return na == nb;
}

static const char *kFile = "# The parameters.\n"
                           "[global]\n"
                           "pose = \"win1@-1\"   # the end of the first victory pose\n"
                           "fov = 20\n"
                           "\n"
                           "[ssb64]\n"
                           "pose = \"wait@0\"\n"
                           "yaw = 30\n"
                           "\n"
                           "# the set\n"
                           "[ssb64.mario]\n"
                           "costumes = [0, 2]\n"
                           "\n"
                           "[melee.kirby]\n"
                           "anchor = \"body\"\n"
                           "costumes = [0, 3]\n"
                           "\n"
                           "[melee.zelda]\n"
                           "zoom = 1.5\n"
                           "\n"
                           "[ultimate.mario]\n"
                           "costumes = [0, 3, 6]\n"
                           "zoom = 1.35\n"
                           "offset = [0.0, -0.08]\n";

static void keys(void)
{
    BakeSpecs *s = parse("[ultimate.cloud]\nstill = \"win_2@40\"\ncamera = [0, 11.5, 0.25, -20, 6.5, 48]\nstill_play = 30\nidle = \"wait_2\"\n"
                         "select = \"appeal_s_r\"\nselect_frames = [5, -10]\nblend = [10, 4, 16]\n[global]\nspin = true\n"
                         "[melee.fox]\nstill_play = \"end\"\n");
    BakeSpec c = bake_spec_resolve(s, 4, "cloud", 0), f = bake_spec_resolve(s, 1, "fox", 0), d = bake_spec_resolve(s, 2, "mario", 0);
    CHECK(!strcmp(c.motion, "win_2") && c.frame == 40.0F, "still is the pose");
    CHECK(c.has_cam && c.cam[1] == 11.5F && c.cam[3] == -20.0F && c.cam[5] == 48.0F, "camera");
    CHECK(c.still_play == 30.0F && !strcmp(c.idle, "wait_2") && !strcmp(c.select, "appeal_s_r") && c.select_from == 5.0F && c.select_to == -10.0F,
          "the sequence");
    CHECK(c.blend[0] == 10.0F && c.blend[1] == 4.0F && c.blend[2] == 16.0F && c.spin, "blends and the global spin");
    CHECK(f.still_play == BAKE_STILL_PLAY_END, "still_play end");
    // the defaults (the user's sequence): the still's own motion loops from the still on (the idle is the still's
    // motion), a press cuts into the win, then back to that loop (no select_idle); SSB64 its own select screen's
    char wd[16], ww[16], wm[16];   // (the default win: varied by fighter and game)
    snprintf(wd, sizeof wd, "win%d", (int)bake_default_win(2, "mario")), snprintf(ww, sizeof ww, "%s_wait", wd);
    snprintf(wm, sizeof wm, "win%d", (int)bake_default_win(1, "mario"));
    CHECK(bake_default_win(1, "mario") != bake_default_win(2, "mario") && bake_default_win(2, "mario") != bake_default_win(3, "mario") &&
              bake_default_win(1, "mario") != bake_default_win(3, "mario") && bake_default_win(2, "") == 1,
          "the default win varies across Melee, Brawl and Smash 4");
    for (s32 g = 1; g <= 4; g++) CHECK(bake_default_win(g, "kirby") >= 1 && bake_default_win(g, "kirby") <= 3, "1..3");
    CHECK(!d.has_cam && d.still_play == 0.0F && !strcmp(d.motion, ww) && d.frame == 0.0F && !strcmp(d.idle, ww) &&
              !strcmp(d.select, wd) && !d.select_idle[0] && d.select_from == 0.0F && d.select_to == -1.0F && d.blend[0] == 12.0F &&
              d.blend[1] == 0.0F && d.blend[2] == 0.0F && d.spin,
          "the defaults");
    BakeSpec d64 = bake_spec_resolve(s, 0, "mario", 0);
    CHECK(!strcmp(d64.motion, "selected") && d64.frame == -5.0F && !strcmp(d64.idle, "selected") && !strcmp(d64.select, "selected") &&
              d64.select_idle_link && !d64.select_idle[0] && d64.loop_from[0] == -5.0F && d64.loop_to[0] == -1.0F &&
              d64.loop_mode[0] == BAKE_LOOP_PINGPONG && d64.loop_speed[0] == 0.1F && d64.loop_speed[1] == 0.1F && d64.select_to == -5.0F &&
              d64.blend[1] == 8.0F && d64.blend[2] == 0.0F,
          "SSB64's defaults: selected's end, slowly pingponged (still, idle, select idle), selected stopping there");
    BakeSpec dm = bake_spec_resolve(s, 1, "mario", 0);
    CHECK(!strcmp(dm.motion, wm) && dm.frame == -5.0F && !strcmp(dm.idle, wm) && !strcmp(dm.select, wm) && dm.select_to == -5.0F &&
              dm.loop_from[0] == -5.0F && dm.loop_to[0] == -1.0F && dm.loop_mode[0] == BAKE_LOOP_PINGPONG && dm.loop_speed[0] == 0.1F &&
              dm.select_idle_link && !dm.select_idle[0] && dm.loop_speed[1] == 0.1F && dm.blend[2] == 0.0F,
          "Melee's default: the win's end, slowly pingponged (still, idle, select idle), the win stopping there");
    CHECK(!strcmp(bake_seq_motion(&d, 2, BSEQ_IDLE), ww) && !strcmp(bake_seq_motion(&d, 2, BSEQ_SELECT), wd) &&
              !bake_seq_motion(&d, 2, BSEQ_SELECT_IDLE)[0] && !strcmp(bake_seq_motion(&d64, 0, BSEQ_SELECT), "selected"),
          "the default motions");
    // the bake's key: the camera only when set; the animation never
    BakeSpec c2 = c;
    c2.still_play = 3.0F, c2.blend[1] = 1.0F, snprintf(c2.idle, sizeof c2.idle, "wait"), snprintf(c2.select, sizeof c2.select, "win_1");
    CHECK(bake_spec_hash(&c) == bake_spec_hash(&c2), "the animation is the live panel's: no re-bake");
    c2.cam[5] = 50.0F;
    CHECK(bake_spec_hash(&c) != bake_spec_hash(&c2), "the camera is the bake's");
    BakeSpec d2 = d;
    d2.cam[5] = 99.0F;   // (unset: ignored)
    CHECK(bake_spec_hash(&d) == bake_spec_hash(&d2), "an unset camera keeps the old keys");
    char err[128];
    BakeSpecs *t = malloc(sizeof *t);
    CHECK(bake_specs_parse(t, "[global]\ncamera = [1, 2, 3]\n", err, sizeof err) < 0, "a short camera");
    CHECK(bake_specs_parse(t, "[global]\nstill_play = \"half\"\n", err, sizeof err) < 0, "a bad still_play");
    CHECK(bake_specs_parse(t, "[global]\nblend = [1, -2, 3]\n", err, sizeof err) < 0, "a negative blend");
    CHECK(bake_specs_parse(t, "[global]\nhead = [0.5, 0.2, 0.4, 0.3]\n", err, sizeof err) < 0, "an inside-out head");
    // the globals' crop composes down the chain ([global] x [<game>]); a head mark overrides; neither is in the bake's key
    CHECK(bake_specs_parse(t,
                           "[global]\ncrop_zoom = 0.8\ncrop_offset = [0.01, 0.05]\n[brawl]\ncrop_zoom = 0.5\ncrop_offset = [0, -0.02]\n"
                           "[brawl.mario]\nzoom = 1.5\nhead = [0.4, 0.1, 0.6, 0.3]\n",
                           err, sizeof err) == 0,
          "crop globals: %s", err);
    BakeSpec gm = bake_spec_resolve(t, 2, "mario", 0), gl = bake_spec_resolve(t, 1, "mario", 0);
    CHECK(fabsf(gm.crop_zoom - 0.4F) < 1e-6F && fabsf(gm.crop_off[0] - 0.01F) < 1e-6F && fabsf(gm.crop_off[1] - 0.03F) < 1e-6F && gm.zoom == 1.5F,
          "crop_zoom multiplies, crop_offset adds (%g, %g %g)", (double)gm.crop_zoom, (double)gm.crop_off[0], (double)gm.crop_off[1]);
    CHECK(fabsf(gl.crop_zoom - 0.8F) < 1e-6F && !gl.has_head && gm.has_head && gm.head[2] == 0.6F, "another game: the global's alone; the head mark");
    BakeSpec gm2 = gm;
    gm2.crop_zoom = 2.0F, gm2.has_head = false, gm2.zoom = 3.0F;
    CHECK(bake_spec_hash(&gm) == bake_spec_hash(&gm2), "the crop is the composite's: no re-bake");
    free(t), free(s);
    // the camera's matrices: the target projects to the middle, in front
    f32 cam[6] = { 1.0F, 10.0F, -2.0F, 35.0F, 12.0F, 40.0F }, V[16], P[16];
    bake_camera_matrices(cam, 20.0F, NULL, NULL, V, P);
    f32 e[4], cl[4], tw[4] = { cam[0], cam[1], cam[2], 1.0F };
    for (int i = 0; i < 4; i++) e[i] = V[i] * tw[0] + V[4 + i] * tw[1] + V[8 + i] * tw[2] + V[12 + i] * tw[3];
    for (int i = 0; i < 4; i++) cl[i] = P[i] * e[0] + P[4 + i] * e[1] + P[8 + i] * e[2] + P[12 + i] * e[3];
    CHECK(fabsf(e[0]) < 1e-4F && fabsf(e[1]) < 1e-4F && fabsf(e[2] + 40.0F) < 1e-3F, "the target 40 in front (%g %g %g)", (double)e[0], (double)e[1],
          (double)e[2]);
    CHECK(cl[3] > 0.0F && fabsf(cl[2] / cl[3]) < 1.0F, "within the depth range");
    f32 mn[3] = { -5, 0, -2 }, mx[3] = { 5, 20, 2 }, ac[6];
    bake_camera_auto(mn, mx, 20.0F, ac);
    CHECK(ac[0] == 0.0F && ac[1] == 10.0F && ac[3] == 0.0F && ac[4] == 0.0F && fabsf(ac[5] - (10.6F / tanf(10.0F * 3.14159265F / 180.0F) + 2.0F)) < 1e-3F,
          "the automatic camera: portraitbake's framing");
}

static void rewrite(const char *shipped)
{
    BakeSpecs *was = parse(kFile);
    char *same = bake_specs_rewrite(kFile, was);
    CHECK(same && !strcmp(same, kFile), "nothing edited: the file byte for byte\n%s", same ? same : "(null)");
    free(same);
    // edits: a fighter rewritten (its comment kept), one dropped, a costume table and two fighters added, the global spin
    BakeSpecs *now = malloc(sizeof *now);
    *now = *was;
    BakeSpecTable *g = bake_specs_table(now, -1, "", -1);
    g->s.spin = true, g->set |= BS_SPIN;
    BakeSpecTable *k = bake_specs_table(now, 1, "kirby", -1);
    k->s.has_cam = true, k->set |= BS_CAMERA;
    const f32 cam[6] = { 0.0F, 4.25F, 0.0F, -15.0F, 5.0F, 31.5F };
    memcpy(k->s.cam, cam, sizeof cam);
    snprintf(k->s.select, sizeof k->s.select, "win2"), k->set |= BS_SELECT;
    k->s.blend[0] = 6.0F, k->s.blend[1] = 4.0F, k->s.blend[2] = 10.0F, k->set |= BS_BLEND;
    bake_specs_table(now, 1, "zelda", -1)->set = 0;
    BakeSpecTable *kc = bake_specs_table(now, 1, "kirby", 2);
    snprintf(kc->s.motion, sizeof kc->s.motion, "win1"), kc->s.frame = 12.0F, kc->set |= BS_POSE;
    BakeSpecTable *lu = bake_specs_table(now, 1, "luigi", -1);
    lu->s.still_play = BAKE_STILL_PLAY_END, lu->set |= BS_STILL_PLAY;
    BakeSpecTable *br = bake_specs_table(now, 2, "ace:raichu", -1);
    snprintf(br->s.idle, sizeof br->s.idle, "win1_wait"), br->set |= BS_IDLE;
    br->s.loop_from[0] = 12.0F, br->s.loop_to[0] = -20.0F, br->s.loop_mode[0] = BAKE_LOOP_PINGPONG, br->s.loop_seam[0] = 6.0F;
    br->set |= BS_IDLE_FRAMES | BS_IDLE_LOOP | BS_IDLE_SEAM;
    snprintf(br->s.select_idle, sizeof br->s.select_idle, "copy_yoshi_special_air_n_release"), br->set |= BS_SELECT_IDLE;
    br->s.loop_from[1] = 0.5F, br->s.loop_to[1] = 40.0F, br->s.loop_mode[1] = BAKE_LOOP_HOLD, br->set |= BS_SELECT_IDLE_FRAMES | BS_SELECT_IDLE_LOOP;
    BakeSpecTable *bs = bake_specs_table(now, 1, "luigi", 0);
    bs->s.loop_seam[1] = 4.0F, bs->set |= BS_SELECT_IDLE_SEAM;
    BakeSpecTable *gg = bake_specs_table(now, 4, "mario", -1);
    gg->s.zoom = 1.4F;   // (an edit of a value only)
    g->s.crop_zoom = 0.75F, g->s.crop_off[0] = 0.0F, g->s.crop_off[1] = 0.05F, g->set |= BS_CROP_ZOOM | BS_CROP_OFFSET;
    BakeSpecTable *hm = bake_specs_table(now, 2, "ness", -1);
    const f32 hd[4] = { 0.25F, 0.125F, 0.5F, 0.375F };
    memcpy(hm->s.head, hd, sizeof hd), hm->s.has_head = true, hm->set |= BS_HEAD;
    char *text = bake_specs_rewrite(kFile, now);
    CHECK(text != NULL, "rewrite");
    if (!text) return;
    BakeSpecs *back = parse(text);
    bake_specs_prune(now);
    CHECK(same_specs(now, back), "parsed back: what was written");
    CHECK(strstr(text, "# The parameters.\n[global]\n") != NULL, "the head comment kept");
    CHECK(strstr(text, "[global]\npose = \"win1@-1\"   # the end of the first victory pose\nfov = 20\nspin = true\n") != NULL,
          "a rewritten table: its unchanged keys' lines as written (the old name `pose` too), the new keys after them");
    CHECK(strstr(text, "[ssb64]\npose = \"wait@0\"\nyaw = 30\n") != NULL, "an untouched table byte for byte");
    CHECK(!strstr(text, "zelda"), "a dropped table");
    const char *pk = strstr(text, "[melee.kirby]\n"), *pc = strstr(text, "[melee.kirby.c2]\n"), *pl = strstr(text, "[melee.luigi]\n"),
               *pr = strstr(text, "[brawl.\"ace:raichu\"]\n"), *pu = strstr(text, "[ultimate.mario]\n");
    CHECK(pk && pc && pl && pr && pu && pk < pc && pc < pl && pl < pr && pr < pu, "the new tables in order");
    CHECK(strstr(text, "camera = [0, 4.25, 0, -15, 5, 31.5]\n") && strstr(text, "blend = [6, 4, 10]\n") && strstr(text, "still_play = \"end\"\n") &&
              strstr(text, "zoom = 1.4\n"),
          "the values' format");
    CHECK(strstr(text, "crop_zoom = 0.75\ncrop_offset = [0, 0.05]\n") && strstr(text, "head = [0.25, 0.125, 0.5, 0.375]\n"), "the crop's keys:\n%s", text);
    CHECK(strstr(text, "idle = \"win1_wait\"\nidle_frames = [12, -20]\nidle_loop = \"pingpong\"\nidle_seam = 6\n") &&
              strstr(text, "select_idle = \"copy_yoshi_special_air_n_release\"\nselect_idle_frames = [0.5, 40]\nselect_idle_loop = \"hold\"\n") &&
              strstr(text, "[melee.luigi.c0]\nselect_idle_seam = 4\n"),
          "the loops' keys:\n%s", text);
    CHECK(!strstr(text, "\n\n\n"), "no doubled blank lines:\n%s", text);
    // a second rewrite of what was written is the identity
    char *again = bake_specs_rewrite(text, back);
    CHECK(again && !strcmp(again, text), "rewriting the written file changes nothing");
    if (getenv("BAKESEQ_SHOW")) printf("%s", text);
    free(again), free(text), free(back), free(now), free(was);
    // a new table into an empty file, and the shipped file unchanged by a rewrite of itself
    BakeSpecs *one = malloc(sizeof *one);
    memset(one, 0, sizeof *one);
    BakeSpecTable *o = bake_specs_table(one, 3, "bayonetta", -1);
    o->s.spin = false, o->set |= BS_SPIN;
    char *t1 = bake_specs_rewrite("", one);
    CHECK(t1 && !strcmp(t1, "[sm4sh.bayonetta]\nspin = false\n"), "into an empty file: %s", t1 ? t1 : "(null)");
    free(t1), free(one);
    if (shipped) {
        FILE *f = fopen(shipped, "rb");
        if (f) {
            fseek(f, 0, SEEK_END);
            long n = ftell(f);
            fseek(f, 0, SEEK_SET);
            char *t = malloc((size_t)n + 1);
            t[fread(t, 1, (size_t)n, f)] = 0;
            fclose(f);
            BakeSpecs *s = parse(t);
            char *r = bake_specs_rewrite(t, s);
            CHECK(r && !strcmp(r, t), "the shipped file: a rewrite of itself is itself");
            free(r), free(s), free(t);
        }
    }
}

// The pose studio's cell-bodies mode (bake_table_cell_body_put / _reset): the first move seeds cell_bodies from the shared `bodies`
// (the other bodies stay where the cell shows them), the shared placement untouched; the save writes cell_bodies alone, 5 numbers a
// body, after the table's last key, every other line byte for byte; a second move rewrites that line in place; the reset takes the key
// out and the file is what it was; the shipped file's Ice Climbers round trip the same way.
static const char kGroups[] =
    "# groups\n"
    "[melee.ice_climbers]\n"
    "bodies = [-0.15, 0, 1, 0, 0]   # (the still's)\n"
    "still = \"win2@-5\"\n"
    "zoom = 1.5938\n"
    "# a note inside the table\n"
    "popout = [\"HeadN\"]   # (picked)\n"
    "\n"
    "[melee.fox]\n"
    "zoom = 2\n"
    "\n"
    "[brawl.pokemon_trainer]\n"
    "bodies = [0.3, 0, 1, 0.25, -10,  -0.42, 0, 1, -0.15, 20,  0.5, 0, 1, -0.5, -15]\n"
    "zoom = 1.8\n";

static void cell_bodies(const char *shipped)
{
    BakeSpecs *was = parse(kGroups), *now = malloc(sizeof *now);
    *now = *was;
    BakeSpec ic = bake_spec_resolve(now, 1, "ice_climbers", 0), cs = bake_spec_cell(&ic);
    CHECK(ic.nbody == 1 && cs.body[0][0] == -0.15F && !bake_spec_has_cell(&ic), "the cell follows the shared bodies before an edit");
    BakeSpecTable *t = bake_specs_table(now, 1, "ice_climbers", -1);
    const f32 b[BAKE_BODY_F] = { -0.3F, 0.05F, 1.0F, 0.1F, 0.0F };
    CHECK(!bake_table_cell_body_put(t, &cs, 1, b), "a body past the group");
    CHECK(bake_table_cell_body_put(t, &cs, 0, b) && bake_table_has_cell_bodies(t), "a move makes cell_bodies");
    BakeSpec ic2 = bake_spec_resolve(now, 1, "ice_climbers", 0), cs2 = bake_spec_cell(&ic2);
    CHECK(ic2.body[0][0] == -0.15F && ic2.body[0][3] == 0.0F, "the shared placement untouched");
    CHECK(bake_spec_has_cell(&ic2) && !memcmp(cs2.body[0], b, sizeof b), "the cell's bake takes the cell's placement");
    CHECK(bake_spec_hash(&cs2) != bake_spec_hash(&cs) && bake_spec_hash(&ic2) == bake_spec_hash(&ic), "a new key for the cell's bake, the still's the same");
    CHECK(!bake_spec_table_equal(t, bake_specs_find(was, 1, "ice_climbers", -1)), "the edit is a change (undo, dirty, save)");
    // the Trainer: one body moved, the two others seeded where the shared placement has them
    BakeSpec pt = bake_spec_resolve(now, 2, "pokemon_trainer", 0), pcs = bake_spec_cell(&pt);
    BakeSpecTable *tp = bake_specs_table(now, 2, "pokemon_trainer", -1);
    const f32 b1[BAKE_BODY_F] = { -0.3F, 0.0F, 1.0F, 0.15F, 20.0F };
    CHECK(pt.nbody == 3 && bake_table_cell_body_put(tp, &pcs, 1, b1), "the Trainer's second body");
    BakeSpec pt2 = bake_spec_resolve(now, 2, "pokemon_trainer", 0), pcs2 = bake_spec_cell(&pt2);
    CHECK(tp->s.cell.nbody_set == 3 && !memcmp(pcs2.body[0], pt.body[0], sizeof b) && !memcmp(pcs2.body[1], b1, sizeof b) && !memcmp(pcs2.body[2], pt.body[2], sizeof b),
          "seeded: the bodies not moved stay where they were");
    // the save: the new key after each table's last key, the rest byte for byte
    char *text = bake_specs_rewrite(kGroups, now);
    const char *want =
        "# groups\n"
        "[melee.ice_climbers]\n"
        "bodies = [-0.15, 0, 1, 0, 0]   # (the still's)\n"
        "still = \"win2@-5\"\n"
        "zoom = 1.5938\n"
        "# a note inside the table\n"
        "popout = [\"HeadN\"]   # (picked)\n"
        "cell_bodies = [-0.3, 0.05, 1, 0.1, 0]\n"
        "\n"
        "[melee.fox]\n"
        "zoom = 2\n"
        "\n"
        "[brawl.pokemon_trainer]\n"
        "bodies = [0.3, 0, 1, 0.25, -10,  -0.42, 0, 1, -0.15, 20,  0.5, 0, 1, -0.5, -15]\n"
        "zoom = 1.8\n"
        "cell_bodies = [0.3, 0, 1, 0.25, -10,  -0.3, 0, 1, 0.15, 20,  0.5, 0, 1, -0.5, -15]\n";
    CHECK(text && !strcmp(text, want), "saved: cell_bodies alone added\n%s", text ? text : "(null)");
    BakeSpecs *back = text ? parse(text) : NULL;
    BakeSpecs *pruned = malloc(sizeof *pruned);
    *pruned = *now;
    bake_specs_prune(pruned);
    CHECK(back && same_specs(pruned, back), "parsed back: what was saved");
    // a second move: the line rewritten where it is
    const f32 c[BAKE_BODY_F] = { -0.25F, 0.0F, 0.9F, 0.0F, 12.0F };
    bake_table_cell_body_put(t, &cs2, 0, c);
    char *text2 = back ? bake_specs_rewrite(text, now) : NULL;
    CHECK(text2 && strstr(text2, "popout = [\"HeadN\"]   # (picked)\ncell_bodies = [-0.25, 0, 0.9, 0, 12]\n\n[melee.fox]") && strlen(text2) == strlen(text) - 1,
          "a second move: in place\n%s", text2 ? text2 : "(null)");
    // the reset: the key out, the cell back to the shared placement, the file as it was
    CHECK(bake_table_cell_bodies_reset(t) && !bake_table_has_cell_bodies(t) && !(t->set & BS_CELL) && !bake_table_cell_bodies_reset(t), "the reset");
    CHECK(bake_table_cell_bodies_reset(tp), "the Trainer's reset");
    BakeSpec ic3 = bake_spec_resolve(now, 1, "ice_climbers", 0);
    CHECK(!bake_spec_has_cell(&ic3) && bake_spec_hash(&ic3) == bake_spec_hash(&ic), "reset: the cell is the still's bake again");
    char *text3 = text2 ? bake_specs_rewrite(text2, now) : NULL;
    CHECK(text3 && !strcmp(text3, kGroups), "reset and saved: the file as it was\n%s", text3 ? text3 : "(null)");
    free(text3), free(text2), free(back), free(pruned), free(text), free(now), free(was);
    // the shipped file: its Ice Climbers' cell_bodies (the player's) moved and put back: only that line changes, then nothing does
    if (!shipped) return;
    FILE *f = fopen(shipped, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *src = malloc((size_t)n + 1);
    src[fread(src, 1, (size_t)n, f)] = 0;
    fclose(f);
    BakeSpecs *sw = parse(src), *sn = malloc(sizeof *sn);
    *sn = *sw;
    BakeSpecTable *st = bake_specs_table(sn, 1, "ice_climbers", -1);
    BakeSpec sr = bake_spec_resolve(sn, 1, "ice_climbers", 0), sc = bake_spec_cell(&sr);
    f32 keep[BAKE_BODY_F], moved[BAKE_BODY_F];
    memcpy(keep, sc.body[0], sizeof keep), memcpy(moved, keep, sizeof moved);
    moved[0] += 0.125F;
    if (st && sr.nbody && bake_table_cell_body_put(st, &sc, 0, moved)) {
        char *r = bake_specs_rewrite(src, sn);
        // the lines that differ: past the common head and tail, one line in the new text (the key, added or changed), at most one in the old
        s32 na = 0, nb = 0, head = 0, tail = 0;
        const char *la[4096], *lb[4096];
        for (const char *a = src; *a && na < 4096; a = strchr(a, '\n') ? strchr(a, '\n') + 1 : a + strlen(a)) la[na++] = a;
        for (const char *a = r ? r : ""; *a && nb < 4096; a = strchr(a, '\n') ? strchr(a, '\n') + 1 : a + strlen(a)) lb[nb++] = a;
#define LEQ(x, y) (strcspn(x, "\n") == strcspn(y, "\n") && !memcmp(x, y, strcspn(x, "\n")))
        while (head < na && head < nb && LEQ(la[head], lb[head])) head++;
        while (tail < na - head && tail < nb - head && LEQ(la[na - 1 - tail], lb[nb - 1 - tail])) tail++;
#undef LEQ
        CHECK(r && nb - head - tail == 1 && na - head - tail <= 1 && !strncmp(lb[head], "cell_bodies = [", 15), "the shipped file: one line changed (%d, %d)",
              (int)(nb - head - tail), (int)(na - head - tail));
        if (sr.cell.set & BC_BODIES) bake_table_cell_body_put(st, &sc, 0, keep);   // (back: the file's own cell_bodies, or none)
        else bake_table_cell_bodies_reset(st);
        BakeSpecs *rb = r ? parse(r) : NULL;
        char *r2 = r ? bake_specs_rewrite(r, sn) : NULL;
        BakeSpecs *r2s = r2 ? parse(r2) : NULL;
        const BakeSpecTable *a1 = r2s ? bake_specs_find(r2s, 1, "ice_climbers", -1) : NULL, *a0 = bake_specs_find(sw, 1, "ice_climbers", -1);
        CHECK(a1 && a0 && bake_spec_table_equal(a1, a0), "the shipped file: moved back, the table as it was");
        free(r2s), free(r2), free(rb), free(r);
    }
    free(sn), free(sw), free(src);
}

// --- the state machine ------------------------------------------------------------------------------------------------------

static BakeSpec spec(void)
{
    BakeSpecs *s = parse("[global]\nstill = \"win1@-1\"\nidle = \"wait\"\nstill_play = 0\nblend = [10, 6, 8]\nselect_frames = [0, -1]\n");
    BakeSpec r = bake_spec_resolve(s, 4, "mario", 0);
    free(s);
    return r;
}

static void run(BakeSeq *q, const BakeSpec *s, const BakeSeqLens *l, u64 key, bool loaded, bool pressed, s32 n)
{
    for (s32 i = 0; i < n; i++) bake_seq_step(q, s, l, key, loaded, pressed, 1.0F);
}

static void machine(void)
{
    BakeSpec s = spec();
    BakeSeqLens l = { { 60.0F, 80.0F, 45.0F, -1.0F } };   // still (win1), idle, select, no select_idle (SSB64's way)
    BakeSeq q;
    bake_seq_reset(&q, 0);
    BakeSeqPose p;
    // hover: the still, the model loading
    run(&q, &s, &l, 7, false, false, 5);
    CHECK(q.phase == BSEQ_LOADING && q.live == 0.0F, "hovered: loading (%s)", kBakeSeqPhaseNames[q.phase]);
    // loaded: exactly the still's frame (the end of win1), unblended, unturned
    bake_seq_step(&q, &s, &l, 7, true, false, 1.0F);
    bake_seq_pose(&q, &p);
    CHECK(q.phase == BSEQ_PLAY && p.track[1] == BSEQ_STILL && p.t[1] == 60.0F && p.track[0] < 0 && p.rot == 0.0F, "loaded: the still's pose");
    // still_play 0: into idle at once, blended over 10 frames
    bake_seq_step(&q, &s, &l, 7, true, false, 1.0F);
    bake_seq_pose(&q, &p);
    CHECK(q.phase == BSEQ_LOOP && p.track[1] == BSEQ_IDLE && p.track[0] == BSEQ_STILL && p.w == 0.0F, "blending into idle");
    run(&q, &s, &l, 7, true, false, 5);
    bake_seq_pose(&q, &p);
    CHECK(p.w > 0.4F && p.w < 0.6F && p.t[0] == 60.0F, "halfway (w %g), the still held at its end", (double)p.w);
    run(&q, &s, &l, 7, true, false, 5);
    bake_seq_pose(&q, &p);
    CHECK(p.track[0] < 0 && p.track[1] == BSEQ_IDLE && p.t[1] == 10.0F, "idle alone, 10 frames in (%g)", (double)p.t[1]);
    run(&q, &s, &l, 7, true, false, 81);
    CHECK(q.cur_f[0] == 10.0F, "the idle loop wraps (%g)", (double)q.cur_f[0]);
    // press: idle into select (from its frame 0), 6 frames
    bake_seq_step(&q, &s, &l, 7, true, true, 1.0F);
    bake_seq_pose(&q, &p);
    CHECK(q.phase == BSEQ_SELECTING && p.track[1] == BSEQ_SELECT && p.t[1] == 0.0F && p.track[0] == BSEQ_IDLE, "pressed: into select");
    run(&q, &s, &l, 7, true, true, 44);
    CHECK(q.phase == BSEQ_SELECTING && q.cur_t == 44.0F, "the select motion plays (%g)", (double)q.cur_t);
    run(&q, &s, &l, 7, true, true, 1);
    bake_seq_pose(&q, &p);
    CHECK(q.phase == BSEQ_LOOP && p.track[1] == BSEQ_IDLE && p.track[0] == BSEQ_SELECT && p.t[0] == 45.0F, "its end: back into idle");
    run(&q, &s, &l, 7, true, true, 30);
    CHECK(q.phase == BSEQ_LOOP && q.prev < 0, "held: idle (no second select)");
    // a release, and a press again with a release half way: back into idle at once
    run(&q, &s, &l, 7, true, false, 2);
    run(&q, &s, &l, 7, true, true, 10);
    CHECK(q.phase == BSEQ_SELECTING, "pressed again");
    run(&q, &s, &l, 7, true, false, 1);
    bake_seq_pose(&q, &p);
    CHECK(q.phase == BSEQ_LOOP && p.track[1] == BSEQ_IDLE && p.track[0] == BSEQ_SELECT, "released: back into idle");
    // with a select_idle loop: at the select's end it goes on into it (blend[2]) and stays while locked in; a release
    // blends back to idle over blend[0]
    {
        BakeSeqLens lh = { { 60.0F, 80.0F, 45.0F, 50.0F } };
        BakeSeq h;
        bake_seq_reset(&h, 0);
        run(&h, &s, &lh, 9, true, false, 30);
        run(&h, &s, &lh, 9, true, true, 46);
        bake_seq_pose(&h, &p);
        CHECK(h.phase == BSEQ_HELD && p.track[1] == BSEQ_SELECT_IDLE && p.track[0] == BSEQ_SELECT, "the select's end: into select_idle (%s)",
              kBakeSeqPhaseNames[h.phase]);
        run(&h, &s, &lh, 9, true, true, 120);
        CHECK(h.phase == BSEQ_HELD && h.cur == BSEQ_SELECT_IDLE && h.cur_f[0] < 51.0F && h.cur_t < 3.0F * 51.0F, "held: select_idle loops (%g, clock %g)",
              (double)h.cur_f[0], (double)h.cur_t);
        run(&h, &s, &lh, 9, true, false, 1);
        bake_seq_pose(&h, &p);
        CHECK(h.phase == BSEQ_LOOP && p.track[1] == BSEQ_IDLE && p.track[0] == BSEQ_SELECT_IDLE && h.blend_len == s.blend[0],
              "released: back into idle over blend[0]");
    }
    // the default way: the idle is the still's own motion, so it carries on from the still's frame (no jump, no blend)
    {
        BakeSpec same = s;
        snprintf(same.idle, sizeof same.idle, "%s", same.motion);
        same.frame = 20.0F;
        BakeSeq h;
        bake_seq_reset(&h, 0);
        run(&h, &same, &l, 11, true, false, 1);   // loaded: the still's frame
        run(&h, &same, &l, 11, true, false, 1);   // into the loop
        bake_seq_pose(&h, &p);
        CHECK(h.phase == BSEQ_LOOP && p.track[1] == BSEQ_IDLE && p.track[0] < 0 && p.t[1] == 21.0F,
              "the still's own loop goes on from the still's frame (%g), unblended", (double)p.t[1]);
    }
    // still_play: 20 frames of the still's motion first (from frame 30)
    s.frame = 30.0F, s.still_play = 20.0F;
    run(&q, &s, &l, 8, false, false, 3);
    CHECK(q.phase == BSEQ_LOADING && q.key == 8, "another fighter: starts over");
    run(&q, &s, &l, 8, true, false, 1);
    CHECK(q.cur == BSEQ_STILL && q.cur_t == 30.0F, "its still's frame");
    run(&q, &s, &l, 8, true, false, 19);
    CHECK(q.phase == BSEQ_PLAY && q.cur_t == 49.0F, "playing on (%g)", (double)q.cur_t);
    run(&q, &s, &l, 8, true, false, 1);
    CHECK(q.phase == BSEQ_LOOP && q.cur == BSEQ_IDLE && q.prev == BSEQ_STILL, "after 20 frames: into idle");
    // still_play "end": to the motion's end (60)
    s.still_play = BAKE_STILL_PLAY_END;
    run(&q, &s, &l, 9, true, false, 1);
    run(&q, &s, &l, 9, true, false, 29);
    CHECK(q.phase == BSEQ_PLAY, "to the end: still playing at 59");
    run(&q, &s, &l, 9, true, false, 1);
    CHECK(q.phase == BSEQ_LOOP, "at its end: idle");
    // a press while loading: no select (the still stays; arriving pressed is no press)
    run(&q, &s, &l, 10, false, true, 5);
    run(&q, &s, &l, 10, true, true, 3);
    CHECK(q.phase == BSEQ_PLAY, "a press while loading starts nothing");
    // no select motion: a press does nothing
    BakeSeqLens nl = { { 60.0F, 80.0F, -1.0F } };
    s.still_play = 0.0F;
    run(&q, &s, &nl, 11, true, false, 15);
    run(&q, &s, &nl, 11, true, true, 3);
    CHECK(q.phase == BSEQ_LOOP && q.cur == BSEQ_IDLE, "no select motion: idle");
    // the spin: 2 degrees a frame while hovered, a press spins to the front (20 a frame) before the select motion
    s.spin = true;
    run(&q, &s, &l, 12, true, false, 1);
    CHECK(q.rot == 0.0F, "loaded: unturned");
    run(&q, &s, &l, 12, true, false, 100);
    CHECK(fabsf(q.rot - 200.0F) < 1e-3F, "turning (%g)", (double)q.rot);
    run(&q, &s, &l, 12, true, true, 1);
    CHECK(q.phase == BSEQ_SPIN && fabsf(q.rot - 220.0F) < 1e-3F, "pressed: spinning to the front (%s %g)", kBakeSeqPhaseNames[q.phase], (double)q.rot);
    run(&q, &s, &l, 12, true, true, 6);
    CHECK(q.phase == BSEQ_SPIN && fabsf(q.rot - 340.0F) < 1e-3F, "still spinning");
    run(&q, &s, &l, 12, true, true, 1);
    CHECK(q.rot == 0.0F && q.posed && q.phase == BSEQ_SELECTING, "front: the select motion");
    run(&q, &s, &l, 12, true, true, 100);
    CHECK(q.rot == 0.0F, "held while selected");
    run(&q, &s, &l, 12, true, false, 10);
    CHECK(fabsf(q.rot - 20.0F) < 1e-3F, "released: turning again");
    // css_spin_step: SSB64's rule
    f32 rot = 0.05F;
    bool posed = false;
    css_spin_step(&rot, &posed, true, 1.0F);
    CHECK(posed && rot == 0.05F, "already front: posed at once");
}

// A press while the model loads (bakeseq.h "late"): when it arrives it cuts to where the select motion would be by now, the
// state a model loaded from the start shows at the same moment.
static void late(void)
{
    BakeSpec s = spec();
    BakeSeqLens lh = { { 60.0F, 80.0F, 45.0F, 50.0F } };
    BakeSeq a, b;
    for (s32 age = 20; age <= 70; age += 50) {   // in the select motion; past it, in its select_idle loop
        bake_seq_reset(&a, 0), bake_seq_reset(&b, 0);
        run(&a, &s, &lh, 20, true, false, 30), run(&a, &s, &lh, 20, true, true, 1 + age);   // loaded all along, pressed at 31
        run(&b, &s, &lh, 20, false, false, 30), run(&b, &s, &lh, 20, false, true, age);    // pressed while loading ...
        CHECK(b.phase == BSEQ_LOADING && b.press_age == (f32)(age - 1), "pressed while loading: its age counted (%g)", (double)b.press_age);
        run(&b, &s, &lh, 20, true, true, 1);                                                // ... and in
        CHECK(a.phase == b.phase && a.cur == b.cur && a.cur_t == b.cur_t && a.prev == b.prev, "%d frames late: where it would be (%s %d@%g, the early one %s %d@%g)",
              (int)age, kBakeSeqPhaseNames[b.phase], (int)b.cur, (double)b.cur_t, kBakeSeqPhaseNames[a.phase], (int)a.cur, (double)a.cur_t);
        CHECK(b.live == (f32)age, "the hand-off as far along (%g)", (double)b.live);
    }
    CHECK(b.phase == BSEQ_HELD && b.cur == BSEQ_SELECT_IDLE, "past the select: its loop");
    // without a select_idle (SSB64's): past the select, back in idle
    BakeSeqLens l = { { 60.0F, 80.0F, 45.0F, -1.0F } };
    bake_seq_reset(&b, 0);
    run(&b, &s, &l, 21, false, false, 3), run(&b, &s, &l, 21, false, true, 80), run(&b, &s, &l, 21, true, true, 1);
    CHECK(b.phase == BSEQ_LOOP && b.cur == BSEQ_IDLE, "past the select, no select_idle: idle (%s)", kBakeSeqPhaseNames[b.phase]);
    // the caller's age (a costume change carrying the lock-in: models.c): pressed already, that far along
    bake_seq_reset(&b, 22);
    b.pressed = true, b.press_age = 30.0F;
    run(&b, &s, &lh, 22, true, true, 1);
    CHECK(b.phase == BSEQ_SELECTING && b.cur_t == 31.0F, "a carried press: 31 frames in (%g)", (double)b.cur_t);
    // arriving pressed (another fighter's key while locked in) is still no press
    run(&b, &s, &lh, 23, false, true, 5), run(&b, &s, &lh, 23, true, true, 1);
    CHECK(b.phase == BSEQ_PLAY && b.cur == BSEQ_STILL, "arriving pressed: no press (%s)", kBakeSeqPhaseNames[b.phase]);
}

// The loops: a part of the motion, closed by wrap (with and without a seam), pingpong, hold; the lead-in; the keys.
static void loops(void)
{
    char err[160];
    BakeSpecs *ss = malloc(sizeof *ss);
    CHECK(bake_specs_parse(ss,
                           "[global]\nidle_frames = [10, 30]\nidle_loop = \"wrap\"\nidle_seam = 5\n"
                           "[melee.fox]\nselect_idle_frames = [0, -11]\nselect_idle_loop = \"hold\"\n[melee.fox.c1]\nidle_loop = \"pingpong\"\n",
                           err, sizeof err) == 0,
          "the loops' keys parse: %s", err);
    BakeSpec g = bake_spec_resolve(ss, 1, "fox", 0), c1 = bake_spec_resolve(ss, 1, "fox", 1), d = bake_spec_resolve(ss, 2, "mario", 0);
    CHECK(g.loop_from[0] == 10.0F && g.loop_to[0] == 30.0F && g.loop_mode[0] == BAKE_LOOP_WRAP && g.loop_seam[0] == 5.0F, "idle_*");
    CHECK(g.loop_from[1] == 0.0F && g.loop_to[1] == -11.0F && g.loop_mode[1] == BAKE_LOOP_HOLD && g.loop_seam[1] == 0.0F, "select_idle_*");
    CHECK(c1.loop_mode[0] == BAKE_LOOP_PINGPONG && c1.loop_from[0] == 10.0F, "a costume's loop mode over the global range");
    CHECK(d.select_idle_link && !d.select_idle[0] && d.loop_from[1] == 10.0F && d.loop_to[1] == 30.0F && d.loop_seam[1] == 5.0F,
          "the default: the select idle linked, the idle loop's");
    CHECK(!g.select_idle_link, "a table setting select_idle_* unlinks");
    CHECK(d.loop_speed[0] == 1.0F && d.loop_speed[1] == 1.0F, "the speeds' default");
    // the speeds and the link: parsed, linked over a parent's own select idle, written back
    CHECK(bake_specs_parse(ss,
                           "[global]\nidle_speed = 0.5\n[melee.fox]\nselect_idle = \"win2_wait\"\nselect_idle_speed = 2\n"
                           "[melee.fox.c1]\nselect_idle_link = true\n",
                           err, sizeof err) == 0,
          "the speed and link keys parse: %s", err);
    BakeSpec f0 = bake_spec_resolve(ss, 1, "fox", 0), f1 = bake_spec_resolve(ss, 1, "fox", 1);
    CHECK(f0.loop_speed[0] == 0.5F && f0.loop_speed[1] == 2.0F && !f0.select_idle_link && !strcmp(f0.select_idle, "win2_wait"), "unlinked");
    CHECK(f1.select_idle_link && !f1.select_idle[0] && f1.loop_speed[1] == 0.5F, "linked again by a costume: the idle's");
    {
        char buf[1024];
        bake_spec_table_text(bake_specs_table(ss, 1, "fox", 1), buf, sizeof buf);
        CHECK(strstr(buf, "select_idle_link = true") != NULL, "the link written: %s", buf);
        bake_spec_table_text(bake_specs_table(ss, -1, "", -1), buf, sizeof buf);
        CHECK(strstr(buf, "idle_speed = 0.5") != NULL, "the speed written: %s", buf);
    }
    {   // the silhouette's outline: Mr. Game & Watch's by default (every game's id), a table's say over it, written back
        CHECK(bake_specs_parse(ss, "[brawl.mr_game_and_watch]\nsilhouette_outline = false\n[melee.fox]\nsilhouette_outline = true\n", err,
                               sizeof err) == 0,
              "silhouette_outline parses: %s", err);
        CHECK(bake_spec_resolve(ss, 1, "mr_game_and_watch", 0).sil_outline && bake_spec_resolve(ss, 0, "remix:mr_game_and_watch", 0).sil_outline &&
                  !bake_spec_resolve(ss, 2, "mr_game_and_watch", 0).sil_outline && bake_spec_resolve(ss, 1, "fox", 0).sil_outline &&
                  !bake_spec_resolve(ss, 1, "mario", 0).sil_outline,
              "silhouette_outline: Game & Watch on by default, a table's say over it");
        char buf[512];
        bake_spec_table_text(bake_specs_table(ss, 2, "mr_game_and_watch", -1), buf, sizeof buf);
        CHECK(strstr(buf, "silhouette_outline = false") != NULL, "silhouette_outline written: %s", buf);
        CHECK(bake_specs_parse(ss, "[global]\nsilhouette_outline = yes\n", err, sizeof err) < 0, "a bad silhouette_outline");
        CHECK(bake_specs_parse(ss, "[ultimate.zelda]\nexpand = [0, 0.3]\nexpand_on = true\npopout = [\"Head\"]\n", err, sizeof err) == 0, "expand_on parses: %s", err);
        {
            const BakeSpec z = bake_spec_resolve(ss, 4, "zelda", 0), z2 = bake_spec_resolve(ss, 4, "mario", 0);
            CHECK(bake_spec_expands(&z) && !bake_spec_has_popout(&z) && z.npop == 1 && !bake_spec_expands(&z2), "expand_on: that fighter's alone, its pop-out kept");
            char eb[512];
            bake_spec_table_text(bake_specs_find(ss, 4, "zelda", -1), eb, sizeof eb);
            CHECK(strstr(eb, "expand_on = true") && strstr(eb, "popout = [\"Head\"]"), "expand_on written: %s", eb);
        }
    }
    {   // the still's effects: off by default (every fighter), a table's opt-in, written back, in the key only when on
        CHECK(bake_specs_parse(ss, "[melee.zelda]\nfx = true\n", err, sizeof err) == 0, "fx parses: %s", err);
        const BakeSpec z = bake_spec_resolve(ss, 1, "zelda", 0), f = bake_spec_resolve(ss, 1, "fox", 0);
        CHECK(z.fx && !f.fx, "fx: off by default, the table's opt-in");
        BakeSpec z0 = z;
        z0.fx = false;
        CHECK(bake_spec_hash(&z) != bake_spec_hash(&z0), "fx: its bakes keyed apart");
        char buf[512];
        bake_spec_table_text(bake_specs_table(ss, 1, "zelda", -1), buf, sizeof buf);
        CHECK(strstr(buf, "fx = true") != NULL, "fx written: %s", buf);
        CHECK(bake_specs_parse(ss, "[global]\nfx = maybe\n", err, sizeof err) < 0, "a bad fx");
    }
    {   // the grid cell's own render (cell_*): parsed, over the still's, its own key, the still's key unchanged, written back
        CHECK(bake_specs_parse(ss, "[melee.ice_climbers]\nbodies = [-0.15, 0, 1]\ncell_bodies = [-0.3, 0, 1, 0, 0]\ncell_yaw = 12\ncell_camera = [0, 5, 0, 10, 0, 60]\n[melee.fox]\nzoom = 2\n",
                               err, sizeof err) == 0,
              "cell_* keys parse: %s", err);
        BakeSpec ic = bake_spec_resolve(ss, 1, "ice_climbers", 0), fx = bake_spec_resolve(ss, 1, "fox", 0);
        CHECK(bake_spec_has_cell(&ic) && !bake_spec_has_cell(&fx), "a cell render only where a cell_* key is set");
        BakeSpec cell = bake_spec_cell(&ic), same = bake_spec_cell(&fx);
        CHECK(cell.cell_bake && cell.body[0][0] == -0.3F && cell.yaw == 12.0F && cell.has_cam && cell.cam[1] == 5.0F && ic.body[0][0] == -0.15F && !ic.has_cam,
              "the cell's keys replace the still's in its spec, the still's own stay");
        CHECK(!same.cell_bake && bake_spec_hash(&same) == bake_spec_hash(&fx), "no cell keys: the still's bake, same key");
        CHECK(bake_spec_hash(&cell) != bake_spec_hash(&ic), "the cell's bake has its own key");
        char buf[512];
        bake_spec_table_text(bake_specs_table(ss, 1, "ice_climbers", -1), buf, sizeof buf);
        CHECK(strstr(buf, "cell_bodies = [-0.3, 0, 1, 0, 0]") && strstr(buf, "cell_yaw = 12") && strstr(buf, "cell_camera = [0, 5, 0, 10, 0, 60]"), "cell_* written back: %s", buf);
        CHECK(bake_specs_parse(ss, "[global]\ncell_zoom = 2\n", err, sizeof err) < 0, "an unknown cell_ key");
    }
    CHECK(bake_specs_parse(ss, "[global]\nidle_speed = 0\n", err, sizeof err) < 0, "a speed of 0");
    CHECK(bake_specs_parse(ss, "[global]\nidle_speed = 0.04\n", err, sizeof err) == 0, "a slow loop (0.04, the user's) parses: %s", err);
    CHECK(bake_specs_parse(ss, "[global]\nselect_idle_link = maybe\n", err, sizeof err) < 0, "a bad link");
    // a loop's clock at its speed: half speed, twice the steps to the same frame
    {
        BakeSpec h = bake_spec_resolve(NULL, 2, "mario", 0);
        h.loop_speed[0] = 0.5F, h.still_play = 0.0F;
        BakeSeqLens L = { { 40.0F, 40.0F, 30.0F, -1.0F } };
        BakeSeq q;
        bake_seq_reset(&q, 1);
        bake_seq_step(&q, &h, &L, 1, true, false, 0.0F);   // (loaded: the still)
        bake_seq_step(&q, &h, &L, 1, true, false, 0.0F);   // (into the loop)
        f32 t0 = q.cur_t;
        for (int i = 0; i < 10; i++) bake_seq_step(&q, &h, &L, 1, true, false, 1.0F);
        CHECK(q.cur == BSEQ_IDLE && fabsf(q.cur_t - t0 - 5.0F) < 1e-4F, "half speed: 10 frames advance the loop 5 (%g)", (double)(q.cur_t - t0));
    }
    CHECK(bake_specs_parse(ss, "[global]\nidle_loop = \"bounce\"\n", err, sizeof err) < 0, "a bad loop mode");
    CHECK(bake_specs_parse(ss, "[global]\nidle_seam = -2\n", err, sizeof err) < 0, "a negative seam");
    CHECK(bake_specs_parse(ss, "[global]\nidle_frames = [3]\n", err, sizeof err) < 0, "a short range");
    BakeSpec n = g;
    n.loop_from[0] = 1.0F, n.loop_seam[0] = 9.0F, n.loop_mode[0] = BAKE_LOOP_HOLD;
    CHECK(bake_spec_hash(&n) == bake_spec_hash(&g), "the loops are the live panel's: no re-bake");
    free(ss);
    // wrap without a seam: 10..30, then 10 again (a period of 21, as a whole motion's L + 1)
    BakeSpec w = g;
    w.loop_seam[0] = 0.0F;
    BakeLoopFrame lf;
    bake_seq_loop_frame(&w, BAKE_LOOP_IDLE, 59.0F, 0.0F, &lf);
    CHECK(lf.f == 10.0F && lf.w == 0.0F, "wrap: starts at from (%g)", (double)lf.f);
    bake_seq_loop_frame(&w, BAKE_LOOP_IDLE, 59.0F, 20.0F, &lf);
    CHECK(lf.f == 30.0F, "wrap: to (%g)", (double)lf.f);
    bake_seq_loop_frame(&w, BAKE_LOOP_IDLE, 59.0F, 21.0F, &lf);
    CHECK(lf.f == 10.0F, "wrap: back to from (%g)", (double)lf.f);
    bake_seq_loop_frame(&w, BAKE_LOOP_IDLE, 59.0F, 21.0F * 7.0F + 4.0F, &lf);
    CHECK(lf.f == 14.0F, "wrap: the seventh pass (%g)", (double)lf.f);
    bake_seq_loop_frame(&w, BAKE_LOOP_IDLE, 59.0F, -4.0F, &lf);
    CHECK(lf.f == 6.0F && lf.w == 0.0F, "the lead-in: before from (%g)", (double)lf.f);
    // wrap with a 5-frame seam: the head 10..14 starts under the tail 26..30, so later passes run 15..30
    bake_seq_loop_frame(&g, BAKE_LOOP_IDLE, 59.0F, 15.0F, &lf);
    CHECK(lf.f == 25.0F && lf.w == 0.0F, "seam: not yet (%g, w %g)", (double)lf.f, (double)lf.w);
    bake_seq_loop_frame(&g, BAKE_LOOP_IDLE, 59.0F, 16.0F, &lf);
    CHECK(lf.f == 26.0F && lf.f2 == 10.0F && fabsf(lf.w) < 1e-6F, "seam: begins (%g -> %g, w %g)", (double)lf.f, (double)lf.f2, (double)lf.w);
    bake_seq_loop_frame(&g, BAKE_LOOP_IDLE, 59.0F, 18.5F, &lf);
    CHECK(lf.f == 28.5F && lf.f2 == 12.5F && fabsf(lf.w - 0.5F) < 1e-6F, "seam: halfway (%g -> %g, w %g)", (double)lf.f, (double)lf.f2, (double)lf.w);
    bake_seq_loop_frame(&g, BAKE_LOOP_IDLE, 59.0F, 20.0F, &lf);
    CHECK(lf.f == 30.0F && lf.f2 == 14.0F && fabsf(lf.w - 0.8F) < 1e-6F, "seam: the tail's last frame mostly the head (w %g)", (double)lf.w);
    bake_seq_loop_frame(&g, BAKE_LOOP_IDLE, 59.0F, 21.0F, &lf);
    CHECK(lf.f == 15.0F && lf.w == 0.0F, "seam: after it the head goes on at from + seam (%g)", (double)lf.f);
    bake_seq_loop_frame(&g, BAKE_LOOP_IDLE, 59.0F, 21.0F + 16.0F, &lf);
    CHECK(lf.f == 15.0F && lf.w == 0.0F, "seam: a period of 16 after the first pass (%g)", (double)lf.f);
    bake_seq_loop_frame(&g, BAKE_LOOP_IDLE, 59.0F, 21.0F + 11.0F + 2.5F, &lf);
    CHECK(lf.f == 28.5F && fabsf(lf.w - 0.5F) < 1e-6F, "seam: again on the second pass (%g, w %g)", (double)lf.f, (double)lf.w);
    // pingpong: 10..30..10
    BakeSpec pp = g;
    pp.loop_mode[0] = BAKE_LOOP_PINGPONG;
    bake_seq_loop_frame(&pp, BAKE_LOOP_IDLE, 59.0F, 15.0F, &lf);
    CHECK(lf.f == 25.0F && lf.w == 0.0F, "pingpong: forward (%g)", (double)lf.f);
    bake_seq_loop_frame(&pp, BAKE_LOOP_IDLE, 59.0F, 25.0F, &lf);
    CHECK(lf.f == 25.0F, "pingpong: back (%g)", (double)lf.f);
    bake_seq_loop_frame(&pp, BAKE_LOOP_IDLE, 59.0F, 40.0F, &lf);
    CHECK(lf.f == 10.0F, "pingpong: at from again (%g)", (double)lf.f);
    bake_seq_loop_frame(&pp, BAKE_LOOP_IDLE, 59.0F, 43.0F, &lf);
    CHECK(lf.f == 13.0F, "pingpong: forward again (%g)", (double)lf.f);
    // hold: a half-finished pose (select_idle [0, -11] of a motion whose last frame is 59: 0..49, then 49)
    bake_seq_loop_frame(&g, BAKE_LOOP_SELECT_IDLE, 59.0F, 30.0F, &lf);
    CHECK(lf.f == 30.0F, "hold: playing (%g)", (double)lf.f);
    bake_seq_loop_frame(&g, BAKE_LOOP_SELECT_IDLE, 59.0F, 500.0F, &lf);
    CHECK(lf.f == 49.0F && lf.w == 0.0F, "hold: stops on to (%g)", (double)lf.f);
    // the machine: the still's own motion before the loop's from plays on into it (the lead-in), and the clock stays small
    BakeSpec s = g;
    snprintf(s.motion, sizeof s.motion, "win1_wait"), snprintf(s.idle, sizeof s.idle, "win1_wait");
    s.frame = 4.0F, s.still_play = 0.0F, s.select[0] = 0;
    BakeSeqLens l = { { 59.0F, 59.0F, -1.0F, -1.0F } };
    BakeSeq q;
    BakeSeqPose p;
    bake_seq_reset(&q, 0);
    run(&q, &s, &l, 3, true, false, 2);   // loaded at frame 4, then into the loop at once
    bake_seq_pose(&q, &p);
    CHECK(q.phase == BSEQ_LOOP && p.track[1] == BSEQ_IDLE && p.track[0] < 0 && p.t[1] == 5.0F, "the lead-in: on from the still (%g)", (double)p.t[1]);
    run(&q, &s, &l, 3, true, false, 5);
    bake_seq_pose(&q, &p);
    CHECK(p.t[1] == 10.0F, "the lead-in reaches from (%g)", (double)p.t[1]);
    run(&q, &s, &l, 3, true, false, 18);
    bake_seq_pose(&q, &p);
    CHECK(p.t[1] == 28.0F && p.w2[1] > 0.0F && p.t2[1] == 12.0F, "the pose carries the seam (%g -> %g, w %g)", (double)p.t[1], (double)p.t2[1],
          (double)p.w2[1]);
    run(&q, &s, &l, 3, true, false, 16 * 1000);
    bake_seq_pose(&q, &p);
    CHECK(p.t[1] == 28.0F && q.cur_t < 21.0F + 3.0F * 16.0F, "a thousand passes on: the same frame (%g), the clock small (%g)", (double)p.t[1],
          (double)q.cur_t);
    // a still past the loop's to: blends into the loop from its from
    s.frame = 40.0F;
    bake_seq_reset(&q, 0);
    run(&q, &s, &l, 4, true, false, 2);
    bake_seq_pose(&q, &p);
    CHECK(p.track[1] == BSEQ_IDLE && p.track[0] == BSEQ_STILL && p.t[1] == 10.0F, "past the loop: a blend into its from (%g)", (double)p.t[1]);
}

// The game's own names made readable.
static void names(void)
{
    static const char *const kCase[][2] = { { "Win2Wait", "win2_wait" }, { "AppealHiR", "appeal_hi_r" }, { "SpecialNLoop", "special_n_loop" },
                                            { "AttackS4S", "attack_s4_s" }, { "Attack100Start", "attack100_start" }, { "LGunShoot", "l_gun_shoot" },
                                            { "ThrowFF", "throw_f_f" }, { "AppealSR", "appeal_s_r" }, { "Wait_figatree", "wait_figatree" }, { "win1_wait", "win1_wait" },
                                            { "CopyYoshiSpecialAirNRelease", "copy_yoshi_special_air_n_release" }, { "Wait1", "wait1" } };
    for (u32 i = 0; i < sizeof kCase / sizeof kCase[0]; i++) {
        char b[48];
        bake_motion_name(kCase[i][0], b, sizeof b);
        CHECK(!strcmp(b, kCase[i][1]), "%s -> %s (want %s)", kCase[i][0], b, kCase[i][1]);
    }
}

// A fighter without some of the spec's motions (models_seq_resolve's half without the model): the order its
// replacements are tried in, the spec renamed throughout, and an older bake's fallback still rebased.
static void fallbacks(void)
{
    char c[24][BAKE_NAME];
    s32 n = bake_motion_fallbacks(2, "win2_wait", c, 24);
    CHECK(n >= 4 && !strcmp(c[0], "win3_wait") && !strcmp(c[1], "win1_wait") && !strcmp(c[2], "wait") && !strcmp(c[3], "win1"),
          "a victory's wait: the other waits, then the wait, then the wins (%d: %s %s %s %s)", (int)n, c[0], c[1], c[2], c[3]);
    n = bake_motion_fallbacks(0, "win3", c, 24);
    CHECK(n >= 3 && !strcmp(c[0], "win4") && !strcmp(c[1], "win1") && !strcmp(c[2], "win2"), "SSB64's fourth win (%s %s %s)", c[0], c[1], c[2]);
    n = bake_motion_fallbacks(4, "win_1_wait", c, 24);
    CHECK(n >= 2 && !strcmp(c[0], "win_2_wait") && !strcmp(c[1], "win_3_wait"), "Ultimate's spelling kept (%s %s)", c[0], c[1]);
    n = bake_motion_fallbacks(0, "selected", c, 24);
    CHECK(n == 7 && !strcmp(c[0], "win1") && !strcmp(c[3], "appeal_hi") && !strcmp(c[6], "wait"), "SSB64's selected: the wins, the taunts, the wait");
    bool self = false;
    for (s32 k = 0; k < n; k++) self = self || !strcmp(c[k], "selected");
    CHECK(!self, "never the missing one itself");
    n = bake_motion_fallbacks(2, "appeal_s", c, 24);
    CHECK(!strcmp(c[0], "appeal_hi") && !strcmp(c[1], "appeal_lw"), "a taunt: the other taunts first");

    // SSB64's default (the select's end looped): "selected" renamed everywhere it stood
    BakeSpecs *e = parse("");
    BakeSpec s = bake_spec_resolve(e, 0, "remix:meta_knight", 0);
    CHECK(!strcmp(s.motion, "selected") && !strcmp(s.idle, "selected") && !strcmp(s.select, "selected"), "SSB64's default is selected's end");
    bake_spec_rename_motion(&s, s.select, "win1");
    CHECK(!strcmp(s.motion, "win1") && !strcmp(s.idle, "win1") && !strcmp(s.select, "win1") && s.frame == -5.0F && s.loop_speed[0] == 0.1F,
          "renamed throughout, the frames and the loop kept");

    // an older bake that fell back to the wait: the sequence starts there and loops it whole
    BakeStill st;
    memset(&st, 0, sizeof st);
    snprintf(st.motion, sizeof st.motion, "wait");
    st.yaw = 30.0F;
    CHECK(bake_spec_rebase_still(&s, &st), "a still that isn't the spec's");
    CHECK(!strcmp(s.motion, "wait") && s.frame == 0.0F && s.yaw == 30.0F && !strcmp(s.idle, "wait") && s.loop_from[0] == 0.0F && s.loop_to[0] == -1.0F &&
              s.loop_mode[0] == BAKE_LOOP_WRAP && s.loop_speed[0] == 1.0F && s.loop_speed[1] == 1.0F,
          "the idle that was the still's motion loops the bake's whole");
    CHECK(!strcmp(s.select, "win1") && s.select_to == -1.0F && s.blend[2] == s.blend[0], "the select plays out and blends back");
    CHECK(!bake_spec_rebase_still(&s, &st), "the spec's own still: nothing to do");

    // Brawl's: an idle of its own stays
    BakeSpec b = bake_spec_resolve(e, 2, "rex:zack", 0);
    snprintf(b.idle, sizeof b.idle, "wait1");
    CHECK(bake_spec_rebase_still(&b, &st) && !strcmp(b.idle, "wait1"), "a table's own idle kept");
    // an older bake at a victory's end (Meme's fallback win1@-1): that end looped slowly
    BakeSpec w = bake_spec_resolve(e, 2, "meme:marisa", 0);
    snprintf(st.motion, sizeof st.motion, "win1"), st.frame = -1.0F, st.yaw = 0.0F;
    CHECK(bake_spec_rebase_still(&w, &st) && !strcmp(w.idle, "win1") && w.loop_from[0] == -5.0F && w.loop_to[0] == -1.0F &&
              w.loop_mode[0] == BAKE_LOOP_PINGPONG && w.loop_speed[0] == 0.1F,
          "a still at the motion's end loops its last frames");
    free(e);
}

int main(int argc, char **argv)
{
    keys();
    loops();
    names();
    fallbacks();
    rewrite(argc > 1 ? argv[1] : NULL);
    cell_bodies(argc > 1 ? argv[1] : NULL);
    machine();
    late();
    if (!s_fail) printf("uiart_bakeseq: ok\n");
    return s_fail;
}
