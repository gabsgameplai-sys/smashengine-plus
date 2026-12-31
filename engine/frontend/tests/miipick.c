// frontend_miipick — the Mii special-move loadout picker on the character select (sm_mii.h; css.c "Mii special-move loadouts").
//
//   frontend_miipick
//
// A scripted select screen (no game data): P1 and P2 join and lock Miis; A with the cursor on one of the four boxes cycles the
// slot's variant 1 -> 2 -> 3 -> 1 and does not lock; a variant the game's module doesn't run is skipped (none now: every Smash 4
// and Ultimate variant runs); the boxes show for a Mii only; each player's loadout is its own and is kept per Mii and game while another fighter is picked and the Mii comes back; the
// match descriptor carries the loadout of a human (not a CPU's, not a non-Mii's) and the Sim binds it per port.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fsession.h"
#include "sm_mii.h"

static int s_fail;
#define CHECK(c, ...)                                                                                                                 \
    do {                                                                                                                              \
        if (!(c)) {                                                                                                                   \
            printf("FAIL: " __VA_ARGS__);                                                                                             \
            printf("\n");                                                                                                             \
            s_fail++;                                                                                                                 \
        }                                                                                                                             \
    } while (0)

static Manifest s_manifest;
static SessionContent s_c;
static u32 s_seed = 777u;

static void add_cell(SessionContent *c, s32 game, s32 fighter, const char *label)
{
    SessionFighter *f = &c->roster[c->nroster];
    f->game = game, f->kind = c->nroster, f->fighter = fighter, f->ok = true, f->avail = true, f->ncostumes = 4;
    snprintf(f->label, sizeof f->label, "%s", label);
    SessionCell *cl = &c->cells[c->ncells++];
    cl->fighter = fighter;
    snprintf(cl->label, sizeof cl->label, "%s", label);
    for (s32 g = 0; g < MGAME_COUNT; g++) cl->entry[g] = -1;
    cl->entry[game] = (s16)c->nroster++;
}

static void content(SessionContent *c)
{
    memset(c, 0, sizeof *c);
    c->manifest = &s_manifest;
    c->games = (1u << MGAME_SM4SH) | (1u << MGAME_ULTIMATE);
    for (s32 g = 0; g < MGAME_COUNT; g++) c->default_stage[g] = -1;
    for (s32 g = 0; g < MGAME_COUNT; g++)
        if (c->games >> g & 1u) {
            if (!c->nstages) c->default_game = g;
            c->default_stage[g] = c->nstages;
            c->stages[c->nstages].game = g, c->stages[c->nstages].ok = true;
            c->nstages++;
        }
    static const char *const kIds[] = { "mario", "mii_brawler", "mii_swordfighter", "mii_gunner" };
    for (s32 g = MGAME_SM4SH; g <= MGAME_ULTIMATE; g++)
        for (u32 i = 0; i < sizeof kIds / sizeof *kIds; i++) {
            s32 f = manifest_find(&s_manifest, kIds[i]);
            if (f >= 0 && s_manifest.f[f].kind[g][0]) add_cell(c, g, f, s_manifest.f[f].name);
        }
    css_lattice_build(c);
}

static void step(MenuState *m, s32 p, const UiRect *r, u16 buttons)
{
    static UiDrawList dl;
    PadFrame in[UI_MAX_PLAYERS];
    memset(in, 0, sizeof in);
    if (r) {
        f32 dx = r->x + r->w * 0.5F - m->cursor_x[p], dy = r->y + r->h * 0.5F - m->cursor_y[p];
        in[p].sx = (s8)(dx > 8.0F ? 127 : dx < -8.0F ? -127 : dx > 0.4F ? 50 : dx < -0.4F ? -50 : 0);
        in[p].sy = (s8)(dy > 8.0F ? -127 : dy < -8.0F ? 127 : dy > 0.4F ? -50 : dy < -0.4F ? 50 : 0);
    }
    in[p].buttons = buttons;
    dl.count = 0;
    css_step(m, &s_c, in, &dl, s_seed);
    s_seed = s_seed * 1664525u + 1013904223u;
    ui_end_tick(m, in, UI_MAX_PLAYERS);
}

static bool inner(UiRect r, f32 x, f32 y) { return ui_hit((UiRect){ r.x + r.w * 0.25F, r.y + r.h * 0.25F, r.w * 0.5F, r.h * 0.5F }, x, y); }

// P(p) puts its cursor in a rect and presses A once.
static void click(MenuState *m, s32 p, UiRect r)
{
    for (s32 t = 0; t < 600 && !inner(r, m->cursor_x[p], m->cursor_y[p]); t++) step(m, p, &r, 0);
    step(m, p, &r, PAD_A);
    step(m, p, &r, 0);
}

// P(p) locks the cell.
static void lock(MenuState *m, s32 p, s32 cell)
{
    for (s32 t = 0; t < 8 && !(m->ready[p] && m->pick[p] == cell); t++) {
        if (m->ready[p]) step(m, p, NULL, PAD_B), step(m, p, NULL, 0);
        click(m, p, css_cell_aim(m, &s_c, p, cell));
    }
}

static void digits(const MenuState *m, s32 q, char out[5]) { sm_loadout_digits(css_mii_loadout(m, &s_c, q), out); }

static void clickbox(MenuState *m, s32 p, s32 slot) { click(m, p, css_mii_rect(m, &s_c, p, slot)); }

int main(void)
{
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) {
        printf("FAIL: manifest: %s\n", err);
        return 1;
    }
    content(&s_c);
    s32 ult_br = session_cell_find_in(&s_c, "mii_brawler", MGAME_ULTIMATE), ult_sw = session_cell_find_in(&s_c, "mii_swordfighter", MGAME_ULTIMATE),
        ult_mario = session_cell_find_in(&s_c, "mario", MGAME_ULTIMATE), s4_br = session_cell_find_in(&s_c, "mii_brawler", MGAME_SM4SH);
    if (ult_br < 0 || ult_sw < 0 || ult_mario < 0 || s4_br < 0) {
        printf("SKIP: the manifest has no Mii or Mario cells\n");
        return 0;
    }
    static MenuState m;
    memset(&m, 0, sizeof m);
    css_open(&m, &s_c);
    char d[5];
    step(&m, 0, NULL, PAD_A);
    step(&m, 0, NULL, 0);
    CHECK(css_mii_hit(&m, &s_c, 0, 0.0F, 0.0F) < 0 && css_mii_rect(&m, &s_c, 0, 0).w == 0.0F, "no boxes before a Mii is picked");

    // a Mii of Ultimate: four boxes, the default 1111
    m.game[0] = MGAME_ULTIMATE;
    lock(&m, 0, ult_br);
    CHECK(m.ready[0] && m.pick[0] == ult_br, "P1 locked the Brawler (pick %d)", (int)m.pick[0]);
    CHECK(css_mii_class(&m, &s_c, 0) == SM_MII_BRAWLER, "its class is the Brawler's");
    for (s32 sl = 0; sl < SM_MII_SLOTS; sl++) {
        UiRect r = css_mii_rect(&m, &s_c, 0, sl);
        CHECK(r.w > 0.0F && r.h > 0.0F && (sl == 0 || r.y > css_mii_rect(&m, &s_c, 0, sl - 1).y), "slot %d's box exists and stacks below the one above", (int)sl);
    }
    {   // the cursor slows over the four boxes (CssTune.mii_slow: CSS_MII_SLOW by default), the gaps between them too, not beside them
        CHECK(s_c.css.tune.mii_slow == CSS_MII_SLOW, "the tune's Mii slowing is the default (%.2f)", (double)s_c.css.tune.mii_slow);
        const UiRect b0 = css_mii_rect(&m, &s_c, 0, 0), b1 = css_mii_rect(&m, &s_c, 0, 1);
        static const struct { f32 y; bool slow; } kAt[] = { { 0.5F, true }, { -1.0F, true }, { -30.0F, false } };   // (b0's middle, b0 and b1's gap, well above)
        for (s32 k = 0; k < 3; k++) {
            const f32 y = kAt[k].y >= 0.0F ? b0.y + b0.h * kAt[k].y : kAt[k].y > -2.0F ? 0.5F * (b0.y + b0.h + b1.y) : b0.y + kAt[k].y;
            m.cursor_x[0] = b0.x + 0.2F * b0.w, m.cursor_y[0] = y;
            static UiDrawList dl;
            PadFrame in[UI_MAX_PLAYERS];
            memset(in, 0, sizeof in);
            in[0].sx = 127;   // (full right: UI_CURSOR_SPEED a tick at full speed)
            dl.count = 0;
            const f32 x0 = m.cursor_x[0];
            css_step(&m, &s_c, in, &dl, s_seed);
            ui_end_tick(&m, in, UI_MAX_PLAYERS);
            const f32 want = UI_CURSOR_SPEED * (kAt[k].slow ? CSS_MII_SLOW : 1.0F), got = m.cursor_x[0] - x0;
            CHECK(got > want - 1e-3F && got < want + 1e-3F, "case %d: the cursor moved %.3f (want %.3f)", (int)k, (double)got, (double)want);
        }
    }
    digits(&m, 0, d);
    CHECK(!strcmp(d, "1111"), "the default loadout is 1111 (%s)", d);
    clickbox(&m, 0, 0);
    digits(&m, 0, d);
    CHECK(!strcmp(d, "2111") && m.ready[0], "A on the neutral box: 2111 and still locked (%s)", d);
    clickbox(&m, 0, 0);
    clickbox(&m, 0, 2);
    digits(&m, 0, d);
    CHECK(!strcmp(d, "3121"), "neutral again, then up: 3121 (%s)", d);
    clickbox(&m, 0, 0);
    digits(&m, 0, d);
    CHECK(!strcmp(d, "1121"), "the neutral wraps 3 -> 1 (%s)", d);
    for (s32 t = 0; t < 3; t++) clickbox(&m, 0, 3);
    digits(&m, 0, d);
    CHECK(!strcmp(d, "1121"), "the down box, three presses, is where it began (%s)", d);

    // the boxes hold for this Mii and game only: Mario shows none, the Brawler of Smash 4 is its own memory, and coming back finds 1121
    step(&m, 0, NULL, PAD_B), step(&m, 0, NULL, 0);
    lock(&m, 0, ult_mario);
    CHECK(css_mii_class(&m, &s_c, 0) < 0 && css_mii_rect(&m, &s_c, 0, 0).w == 0.0F && css_mii_loadout(&m, &s_c, 0) == 0, "Mario: no boxes, no loadout");
    step(&m, 0, NULL, PAD_B), step(&m, 0, NULL, 0);
    m.game[0] = MGAME_SM4SH;
    lock(&m, 0, s4_br);
    digits(&m, 0, d);
    CHECK(css_mii_class(&m, &s_c, 0) == SM_MII_BRAWLER && !strcmp(d, "1111"), "Smash 4's Brawler has its own memory: 1111 (%s)", d);
    clickbox(&m, 0, 1);   // side 2
    clickbox(&m, 0, 2);   // up 2 (every Smash 4 variant runs since PT-S4-MIIS2: none is skipped)
    digits(&m, 0, d);
    CHECK(!strcmp(d, "1221"), "Smash 4: side 2 and up 2 taken (%s)", d);
    step(&m, 0, NULL, PAD_B), step(&m, 0, NULL, 0);
    m.game[0] = MGAME_ULTIMATE;
    lock(&m, 0, ult_br);
    digits(&m, 0, d);
    CHECK(!strcmp(d, "1121"), "back on Ultimate's Brawler: the loadout was kept (%s)", d);

    // every Ultimate variant runs (the Swordfighter's up 3, Hero's Spin, too since PT-U-MIIS): 1 -> 2 -> 3 -> 1
    step(&m, 0, NULL, PAD_B), step(&m, 0, NULL, 0);
    lock(&m, 0, ult_sw);
    clickbox(&m, 0, 2);
    clickbox(&m, 0, 2);
    digits(&m, 0, d);
    CHECK(!strcmp(d, "1131"), "Swordfighter up: 1 -> 2 -> 3 (%s)", d);
    clickbox(&m, 0, 2);
    digits(&m, 0, d);
    CHECK(!strcmp(d, "1111"), "Swordfighter up: 3 -> 1 (%s)", d);
    clickbox(&m, 0, 2);
    digits(&m, 0, d);
    CHECK(!strcmp(d, "1121") && sm_mii_move_name(SM_MII_SWORDFIGHTER, SM_MII_HI, 1)[0], "...and 2 again, with a move name (%s, %s)", d, sm_mii_move_name(SM_MII_SWORDFIGHTER, SM_MII_HI, 1));

    // P2's own
    step(&m, 1, NULL, PAD_A);
    step(&m, 1, NULL, 0);
    m.game[1] = MGAME_ULTIMATE;
    lock(&m, 1, ult_br);
    clickbox(&m, 1, 3);
    clickbox(&m, 1, 3);
    char e[5];
    digits(&m, 1, e), digits(&m, 0, d);
    CHECK(!strcmp(e, "1113") && !strcmp(d, "1121"), "P2's loadout is its own: P2 %s, P1 %s", e, d);
    CHECK(css_mii_hit(&m, &s_c, 1, m.cursor_x[1], m.cursor_y[1]) == 3, "the hit test finds the box under P2's cursor");

    // the descriptor: a human's loadout rides its slot; a CPU's and a non-Mii's is 0
    {
        static FSession fs;
        memset(&fs, 0, sizeof fs);
        fsession_init(&fs, &s_c, (FSessionAssets){ NULL, NULL }, 99u);
        fs.st.menus = m;
        MatchDesc desc = fsession_desc_from_menus(&fs);
        CHECK(desc.slot[0].active && desc.slot[0].loadout == sm_loadout_parse("1121") && desc.slot[1].loadout == sm_loadout_parse("1113"),
              "the descriptor carries each human's loadout (P1 %02x, P2 %02x)", desc.slot[0].loadout, desc.slot[1].loadout);
        fs.st.menus.pick[1] = (s16)ult_mario;
        fs.st.menus.game[1] = MGAME_ULTIMATE;
        desc = fsession_desc_from_menus(&fs);
        CHECK(desc.slot[1].loadout == 0, "a non-Mii's loadout is 0");
        fsession_free(&fs);
    }
    // the packed byte
    CHECK(sm_loadout_parse("3121") == sm_loadout_with(sm_loadout_with(sm_loadout_with(0, 0, 2), 2, 1), 1, 0) && sm_loadout_parse("0000") == 0 && sm_loadout_parse("11") == 0,
          "sm_loadout_parse");
    CHECK(sm_loadout_valid(sm_loadout_parse("3333") & 0xFF) && !sm_loadout_valid(0xFF), "sm_loadout_valid refuses a slot of 3");
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
