// frontend_ctlmap — the controls profile's local part before the wire (ctlmap.h) and the controls screen's table (ctltable.h),
// research/ui/controls_plan.md §2, §3, §5; no game data, a temporary settings folder (never the user's):
//   1. the table: every tab's rows are fields of the profile, the BUTTONS group local and the GAMEPLAY group sim; the values a row
//      offers are in the field's range, start at the game's default (0) and step round; each game tab shows its §4 options
//      (Brawl's BUFFER IN A PACK right under BUFFER FRAMES, its values and words, and a profile's pack_buffer read back);
//   2. the map: a default profile is the identity (the frame unchanged, so the wire is today's); each action's buttons per game
//      (SSB64's grab by its layout); a remapped trigger loses its analog travel; SMASH pushes the stick and presses A on the
//      press's first frame only; the deadzone; a game tab's override applies to that game only;
//   3. a remap reaching the pad before the wire: a profile saved to the store and made port 2's default, read back as the app
//      does (ctlp_for_port), resolved and applied to port 2's canonical frame: the frame the input layer sends;
//   4. the one-time move of the old device screen's pad remap (pad_map, deadzone) into a profile.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ctlmap.h"
#include "ctltable.h"

static int s_fail;

static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

static PadFrame frame(u16 buttons, s8 sx, s8 sy, u8 l, u8 r)
{
    PadFrame p;
    memset(&p, 0, sizeof p);
    p.buttons = buttons, p.sx = sx, p.sy = sy, p.l = l, p.r = r;
    return p;
}

int main(void)
{
    printf("table\n");
    {
        bool fields_ok = true, groups_ok = true, values_ok = true, step_ok = true;
        for (s32 t = 0; t < CTLP_TABS; t++) {
            const CtltRow *rows;
            s32 n = ctlt_rows(t, &rows);
            bool seen_gameplay = false;
            for (s32 i = 0; i < n; i++) {
                const CtltRow *r = &rows[i];
                fields_ok &= (u32)r->field < CTL_F_COUNT && r->label && r->label[0] && ctlt_row(t, r->field) == r;
                groups_ok &= (r->group == CTLT_GROUP_GAMEPLAY) == ctlp_field_is_sim(r->field);
                if (r->group == CTLT_GROUP_GAMEPLAY) seen_gameplay = true;
                else groups_ok &= !seen_gameplay;   // (BUTTONS first)
                s32 v[CTLT_MAX_VALUES];
                s32 nv = ctlt_values(t, r->field, v);
                values_ok &= nv >= 2 && v[0] == 0;
                for (s32 k = 0; k < nv; k++) values_ok &= v[k] >= 0 && v[k] <= ctlp_field_max(r->field);
                step_ok &= ctlt_step(t, r->field, v[nv - 1], 1) == 0 && ctlt_step(t, r->field, 0, -1) == v[nv - 1] && ctlt_step(t, r->field, 0, 1) == v[1];
            }
        }
        for (s32 b = 0; b < CTLT_BUTTONS; b++) {
            s32 v[CTLT_MAX_VALUES];
            values_ok &= ctlt_values(CTLP_TAB_ALL, kCtltButtons[b], v) == CTL_ACT_COUNT;
        }
        check(fields_ok, "every row is a profile field with a label");
        check(groups_ok, "BUTTONS rows are local fields, GAMEPLAY rows sim fields, BUTTONS first");
        check(values_ok, "the offered values start at the game's default and stay in range; a button offers every action");
        check(step_ok, "stepping wraps round the offered values");
        check(ctlt_row(CTLP_TAB_GAME(MGAME_MELEE), CTL_F_UCF) && ctlt_row(CTLP_TAB_GAME(MGAME_MELEE), CTL_F_LIGHT_SHIELD) &&
                  !ctlt_row(CTLP_TAB_GAME(MGAME_MELEE), CTL_F_BUFFER),
              "Melee: UCF and the light shield, no buffer (§4.2)");
        check(ctlt_row(CTLP_TAB_GAME(MGAME_SSB64), CTL_F_LAYOUT) && !ctlt_row(CTLP_TAB_GAME(MGAME_SSB64), CTL_F_BUFFER), "SSB64: the layout, no buffer (§4.1)");
        check(ctlt_row(CTLP_TAB_GAME(MGAME_BRAWL), CTL_F_BUFFER) && !ctlt_row(CTLP_TAB_GAME(MGAME_BRAWL), CTL_F_AB_SMASH), "Brawl: the buffer (§4.3)");
        {   // the input delay (2026-12-18): a row on every game tab, none on All games; next to the buffer where the game has one
            bool every = !ctlt_row(CTLP_TAB_ALL, CTL_F_DELAY), next = true;
            for (s32 g = 0; g < MGAME_COUNT; g++) {
                const s32 t = CTLP_TAB_GAME(g);
                every &= ctlt_row(t, CTL_F_DELAY) != NULL;
                const CtltRow *rows;
                const s32 n = ctlt_rows(t, &rows);
                s32 at_buf = -1, at_delay = -1;
                for (s32 i = 0; i < n; i++) {
                    if (rows[i].field == CTL_F_BUFFER || rows[i].field == CTL_F_PACK_BUFFER) at_buf = i;
                    if (rows[i].field == CTL_F_DELAY) at_delay = i;
                }
                if (at_buf >= 0) next &= at_delay == at_buf + 1;
            }
            check(every, "INPUT DELAY on every game tab, not on All games");
            check(next, "... right after the buffer rows where the game has a buffer");
            s32 v[CTLT_MAX_VALUES];
            char w0[64], w6[64];
            const s32 nv = ctlt_values(CTLP_TAB_GAME(MGAME_ULTIMATE), CTL_F_DELAY, v);
            ctlt_value_text(CTLP_TAB_GAME(MGAME_ULTIMATE), CTL_F_DELAY, 0, w0, sizeof w0);
            ctlt_value_text(CTLP_TAB_GAME(MGAME_ULTIMATE), CTL_F_DELAY, 6, w6, sizeof w6);
            check(nv == 11 && v[0] == 0 && v[10] == 10 && !strcmp(w0, "OFF") && !strcmp(w6, "6 FRAMES"), "its values: OFF, 1 .. 10 frames");
        }
        {   // §4.3.1: BUFFER IN A PACK, right under BUFFER FRAMES on the Brawl tab only; OFF, the game's own, 2..30
            const s32 bt = CTLP_TAB_GAME(MGAME_BRAWL);
            const CtltRow *rows;
            const s32 n = ctlt_rows(bt, &rows);
            s32 at_buf = -1, at_pack = -1;
            for (s32 i = 0; i < n; i++) {
                if (rows[i].field == CTL_F_BUFFER) at_buf = i;
                if (rows[i].field == CTL_F_PACK_BUFFER) at_pack = i;
            }
            bool only_brawl = true;
            for (s32 t = 0; t < CTLP_TABS; t++) only_brawl &= (ctlt_row(t, CTL_F_PACK_BUFFER) != NULL) == (t == bt);
            check(at_buf >= 0 && at_pack == at_buf + 1 && only_brawl && !strcmp(rows[at_pack].label, "BUFFER IN A PACK"),
                  "Brawl: BUFFER IN A PACK right under BUFFER FRAMES, on no other tab (§4.3.1)");
            s32 v[CTLT_MAX_VALUES];
            const s32 nv = ctlt_values(bt, CTL_F_PACK_BUFFER, v);
            bool vals = nv == 2 + (SM_INOPT_BUFFER_MAX - 1) && v[0] == 0 && v[1] == SM_INOPT_PACKBUF_GAME;
            for (s32 k = 2; k < nv; k++) vals &= v[k] == k;
            check(vals, "its values: OFF (0), the game's own, then 2 .. 30 frames");
            char t0[96], tg[96], t5[96];
            ctlt_value_text(bt, CTL_F_PACK_BUFFER, 0, t0, sizeof t0);
            ctlt_value_text(bt, CTL_F_PACK_BUFFER, SM_INOPT_PACKBUF_GAME, tg, sizeof tg);
            ctlt_value_text(bt, CTL_F_PACK_BUFFER, 5, t5, sizeof t5);
            printf("    (%s / %s / %s)\n", t0, tg, t5);
            check(!strncmp(t0, "OFF", 3) && strstr(tg, "10 FRAMES") && !strcmp(t5, "5 FRAMES"), "its words: OFF, the game's own (10 frames), N frames");
            CtlProfile pr;
            ctlp_init(&pr, "PACK");
            check(ctlp_resolve(&pr, MGAME_BRAWL).pack_buffer == 0, "a new profile: OFF");
            check(ctlp_set(&pr, bt, CTL_F_PACK_BUFFER, SM_INOPT_PACKBUF_GAME) && ctlp_resolve(&pr, MGAME_BRAWL).pack_buffer == SM_INOPT_PACKBUF_GAME &&
                      ctlp_resolve(&pr, MGAME_ULTIMATE).pack_buffer == 0 && ctlp_resolve(&pr, MGAME_BRAWL).buffer == 0,
                  "the Brawl tab's override reaches Brawl's options only, BUFFER FRAMES untouched");
            char txt[4096], err[200];
            ctlp_write(&pr, txt, sizeof txt);
            CtlProfile back;
            ctlp_init(&back, "");
            check(strstr(txt, "pack_buffer = \"game\"") && ctlp_parse(&back, txt, strlen(txt), err, sizeof err) == 0 && !memcmp(&back, &pr, sizeof pr),
                  "the profile file: pack_buffer = \"game\" in [brawl], read back the same");
            ctlp_set(&pr, bt, CTL_F_PACK_BUFFER, 4);
            ctlp_write(&pr, txt, sizeof txt);
            ctlp_init(&back, "");
            check(strstr(txt, "pack_buffer = 4") && ctlp_parse(&back, txt, strlen(txt), err, sizeof err) == 0 && !memcmp(&back, &pr, sizeof pr),
                  "pack_buffer = 4 read back the same");
        }
        {   // Brawl's TRIGGER SHIELD (the settings' BRAWL SHIELD until 2026-12-17): the Brawl tab only, local, a partial press by default
            const s32 bt = CTLP_TAB_GAME(MGAME_BRAWL);
            bool only_brawl = true;
            for (s32 t = 0; t < CTLP_TABS; t++) only_brawl &= (ctlt_row(t, CTL_F_BRAWL_SHIELD) != NULL) == (t == bt);
            check(only_brawl && !ctlp_field_is_sim(CTL_F_BRAWL_SHIELD), "TRIGGER SHIELD: on the Brawl tab only, a local option");
            CtlProfile pr, back;
            ctlp_init(&pr, "BS");
            check(!ctlmap_resolve(&pr, MGAME_BRAWL).brawl_click, "a new profile: a partial press shields");
            ctlp_set(&pr, bt, CTL_F_BRAWL_SHIELD, CTL_BRAWL_SHIELD_CLICK);
            check(ctlmap_resolve(&pr, MGAME_BRAWL).brawl_click && !ctlmap_resolve(&pr, MGAME_MELEE).brawl_click, "CLICK reaches Brawl's map only");
            char txt[4096], err[200];
            ctlp_write(&pr, txt, sizeof txt);
            ctlp_init(&back, "");
            check(strstr(txt, "brawl_shield = \"click\"") && ctlp_parse(&back, txt, strlen(txt), err, sizeof err) == 0 && !memcmp(&back, &pr, sizeof pr),
                  "brawl_shield = \"click\" in [brawl], read back the same");
        }
        check(ctlt_row(CTLP_TAB_GAME(MGAME_SM4SH), CTL_F_AB_SMASH) && !ctlt_row(CTLP_TAB_GAME(MGAME_SM4SH), CTL_F_HOLD_BUFFER),
              "Smash 4: A+B smash, no hold buffer (§4.4)");
        check(ctlt_row(CTLP_TAB_GAME(MGAME_ULTIMATE), CTL_F_HOLD_BUFFER) && ctlt_row(CTLP_TAB_GAME(MGAME_ULTIMATE), CTL_F_SHORTHOP_MACRO) &&
                  ctlt_row(CTLP_TAB_GAME(MGAME_ULTIMATE), CTL_F_SENS),
              "Ultimate: the hold buffer, the short-hop macro, the stick sensitivity (§4.5)");
        s32 v[CTLT_MAX_VALUES], n = ctlt_values(CTLP_TAB_GAME(MGAME_SSB64), CTL_F_CSTICK, v);
        bool cb = false;
        for (s32 k = 0; k < n; k++) cb |= v[k] == SM_CSTICK_CBUTTONS;
        check(cb, "SSB64's C-stick offers its C-buttons");
        char t[96];
        check(!strcmp(ctlt_value_text(CTLP_TAB_GAME(MGAME_ULTIMATE), CTL_F_CSTICK_HOLD, 0, t, sizeof t), "GAME DEFAULT (HOLD)") &&
                  !strcmp(ctlt_value_text(CTLP_TAB_GAME(MGAME_MELEE), CTL_F_CSTICK_HOLD, 0, t, sizeof t), "GAME DEFAULT (NO HOLD)") &&
                  !strcmp(ctlt_value_text(CTLP_TAB_GAME(MGAME_BRAWL), CTL_F_BUFFER, 3, t, sizeof t), "3 FRAMES"),
              "a value's words name the game's own default");
    }

    printf("the map\n");
    {
        CtlProfile p;
        ctlp_init(&p, "T");
        bool ident = true;
        for (s32 g = 0; g < MGAME_COUNT; g++) {
            CtlLocalMap m = ctlmap_resolve(&p, g);
            CtlMapState st = { 0 };
            PadFrame f = frame(PAD_A | PAD_Z | PAD_L | PAD_DUP, 40, -3, 120, 0), f0 = f;
            ctlmap_apply(&m, g, &st, &f);
            ident &= m.identity && !memcmp(&f, &f0, sizeof f);
        }
        check(ident, "a profile of defaults leaves every game's frame as read");

        ctlp_set(&p, CTLP_TAB_ALL, CTL_F_MAP_B, CTL_ACT_JUMP);
        ctlp_set(&p, CTLP_TAB_ALL, CTL_F_MAP_Z, CTL_ACT_SHIELD);
        ctlp_set(&p, CTLP_TAB_ALL, CTL_F_MAP_R, CTL_ACT_GRAB);
        ctlp_set(&p, CTLP_TAB_ALL, CTL_F_MAP_X, CTL_ACT_NONE);
        CtlLocalMap mm = ctlmap_resolve(&p, MGAME_MELEE);
        CtlMapState st = { 0 };
        PadFrame f = frame(PAD_B, 0, 0, 0, 0);
        ctlmap_apply(&mm, MGAME_MELEE, &st, &f);
        check(f.buttons == PAD_X, "Melee: B as JUMP presses X, not B");
        f = frame(PAD_Z, 0, 0, 0, 0);
        ctlmap_apply(&mm, MGAME_MELEE, &st, &f);
        check(f.buttons == PAD_L && f.l == 255, "Z as SHIELD: the L click and a full analog L");
        f = frame(PAD_R, 0, 0, 0, 200);
        ctlmap_apply(&mm, MGAME_MELEE, &st, &f);
        check(f.buttons == PAD_Z && f.r == 0, "R as GRAB: Z, and R's analog travel goes with it");
        f = frame(PAD_X | PAD_A, 0, 0, 0, 0);
        ctlmap_apply(&mm, MGAME_MELEE, &st, &f);
        check(f.buttons == PAD_A, "X as NONE: nothing (A untouched)");
        CtlLocalMap ms = ctlmap_resolve(&p, MGAME_SSB64);
        f = frame(PAD_R, 0, 0, 0, 0);
        ctlmap_apply(&ms, MGAME_SSB64, &st, &f);
        check(f.buttons == PAD_Z, "SSB64 (its default, the GameCube layout): GRAB is Z");
        ctlp_set(&p, CTLP_TAB_GAME(MGAME_SSB64), CTL_F_LAYOUT, SM_LAYOUT_N64);
        ms = ctlmap_resolve(&p, MGAME_SSB64);
        f = frame(PAD_R, 0, 0, 0, 0);
        ctlmap_apply(&ms, MGAME_SSB64, &st, &f);
        check(f.buttons == PAD_R, "SSB64 with the classic N64 layout: GRAB is the N64 R");

        ctlp_set(&p, CTLP_TAB_GAME(MGAME_BRAWL), CTL_F_MAP_B, CTL_ACT_DEFAULT);   // (an override back to the game's own)
        CtlLocalMap mb = ctlmap_resolve(&p, MGAME_BRAWL);
        f = frame(PAD_B, 0, 0, 0, 0);
        ctlmap_apply(&mb, MGAME_BRAWL, &st, &f);
        check(f.buttons == PAD_B, "Brawl's tab overrides B back to its own: B stays B there");
        f = frame(PAD_B, 0, 0, 0, 0);
        ctlmap_apply(&mm, MGAME_MELEE, &st, &f);
        check(f.buttons == PAD_X, "... while Melee still inherits B as JUMP from All games");

        CtlProfile q;
        ctlp_init(&q, "S");
        ctlp_set(&q, CTLP_TAB_ALL, CTL_F_MAP_Y, CTL_ACT_SMASH);
        ctlp_set(&q, CTLP_TAB_ALL, CTL_F_DEADZONE, 10);
        CtlLocalMap m2 = ctlmap_resolve(&q, MGAME_SM4SH);
        CtlMapState s2 = { 0 };
        f = frame(PAD_Y, 60, 20, 0, 0);
        ctlmap_apply(&m2, MGAME_SM4SH, &s2, &f);
        check(f.buttons == PAD_A && f.sx == 127 && f.sy == 0, "SMASH: on the press, the stick pushed fully along its axis and A");
        f = frame(PAD_Y, 60, 20, 0, 0);
        ctlmap_apply(&m2, MGAME_SM4SH, &s2, &f);
        check(f.buttons == 0 && f.sx == 60, "SMASH held: nothing more (the press's first frame only)");
        f = frame(0, 0, 0, 0, 0);
        ctlmap_apply(&m2, MGAME_SM4SH, &s2, &f);
        f = frame(PAD_Y, 3, -2, 0, 0);
        ctlmap_apply(&m2, MGAME_SM4SH, &s2, &f);
        check(f.buttons == PAD_A && f.sx == 0 && f.sy == 0, "SMASH from a neutral stick: A alone (inside the deadzone the stick is 0)");
        f = frame(0, 9, -9, 0, 0);
        ctlmap_apply(&m2, MGAME_SM4SH, &s2, &f);
        check(f.sx == 0 && f.sy == 0, "the deadzone: 9, -9 inside 10 reads centre");
        f = frame(0, 10, 2, 0, 0);
        ctlmap_apply(&m2, MGAME_SM4SH, &s2, &f);
        check(f.sx == 10 && f.sy == 2, "... and 10 on one axis passes");
        check(ctlmap_action_bits(MGAME_ULTIMATE, 0, CTL_ACT_TAUNT) == PAD_DUP && ctlmap_action_bits(MGAME_ULTIMATE, 0, CTL_ACT_ATTACK) == PAD_A &&
                  ctlmap_action_bits(MGAME_ULTIMATE, 0, CTL_ACT_SPECIAL) == PAD_B && ctlmap_action_bits(MGAME_ULTIMATE, 0, CTL_ACT_SMASH) == 0,
              "TAUNT D-pad up, ATTACK A, SPECIAL B; SMASH no plain bits");
    }

    printf("a remap reaching the pad before the wire\n");
    {
        char dir[256], err[400];
        const char *tmp = getenv("TMPDIR");
        snprintf(dir, sizeof dir, "%s/sm_ctlmap_%d", tmp && *tmp ? tmp : "/tmp", (int)getpid());
        mkdir(dir, 0755);
        CtlProfile p;
        ctlp_init(&p, "JUMPER");
        ctlp_set(&p, CTLP_TAB_GAME(MGAME_ULTIMATE), CTL_F_MAP_L, CTL_ACT_JUMP);
        check(ctlp_save(dir, &p, err, sizeof err) == 0 && ctlp_set_port_default(dir, 1, "JUMPER", err, sizeof err) == 0, "saved, port 2's default");
        CtlProfile got;
        check(ctlp_for_port(dir, 1, &got, err, sizeof err) && !strcmp(got.name, "JUMPER"), "read back as the app does (ctlp_for_port)");
        CtlLocalMap mu = ctlmap_resolve(&got, MGAME_ULTIMATE), mm = ctlmap_resolve(&got, MGAME_MELEE);
        CtlMapState st = { 0 };
        PadFrame f = frame(PAD_L, 0, 0, 255, 0);
        ctlmap_apply(&mu, MGAME_ULTIMATE, &st, &f);
        check(f.buttons == PAD_X && f.l == 0, "port 2 on an Ultimate fighter: L sends X (a jump), no shield travel");
        f = frame(PAD_L, 0, 0, 255, 0);
        ctlmap_apply(&mm, MGAME_MELEE, &st, &f);
        check(f.buttons == PAD_L && f.l == 255, "... on a Melee fighter (no override there): L as read");
        CtlProfile p1;
        ctlp_for_port(dir, 0, &p1, err, sizeof err);
        CtlLocalMap m1 = ctlmap_resolve(&p1, MGAME_ULTIMATE);
        check(m1.identity, "port 1 (no default profile): the identity");
        ctlp_delete(dir, "JUMPER", err, sizeof err);
        char path[512];
        snprintf(path, sizeof path, "%s/controls/ports.toml", dir);
        unlink(path);
        snprintf(path, sizeof path, "%s/controls/profiles", dir);
        rmdir(path);
        snprintf(path, sizeof path, "%s/controls", dir);
        rmdir(path);
        rmdir(dir);
    }

    printf("the old pad remap into a profile\n");
    {
        CtlProfile p;
        ctlp_init(&p, "P1");
        s32 map[8] = { 0, 2, 1, 3, -1, 5, 4, 7 };   // B sends X, X sends B, Z nothing, R sends Z
        s32 skipped = -1, n = ctlmap_from_padmap(map, 8, &p, &skipped);
        check(n == 5 && skipped == 0, "four buttons and the deadzone moved");
        check(ctlp_get(&p, CTLP_TAB_ALL, CTL_F_MAP_B) == CTL_ACT_JUMP && ctlp_get(&p, CTLP_TAB_ALL, CTL_F_MAP_X) == CTL_ACT_SPECIAL &&
                  ctlp_get(&p, CTLP_TAB_ALL, CTL_F_MAP_Z) == CTL_ACT_NONE && ctlp_get(&p, CTLP_TAB_ALL, CTL_F_MAP_R) == CTL_ACT_GRAB &&
                  ctlp_get(&p, CTLP_TAB_ALL, CTL_F_MAP_A) == 0 && ctlp_get(&p, CTLP_TAB_ALL, CTL_F_DEADZONE) == 8,
              "as actions on the All games tab; unchanged buttons stay the default");
        s32 m2[8] = { 7, 1, 2, 3, 4, 5, 6, 0 };   // A <-> START
        CtlProfile q;
        ctlp_init(&q, "P2");
        n = ctlmap_from_padmap(m2, 0, &q, &skipped);
        check(n == 0 && skipped == 2, "START has no field: skipped and counted");
        ctlp_set(&q, CTLP_TAB_ALL, CTL_F_MAP_B, CTL_ACT_TAUNT);
        s32 m3[8] = { 0, 2, 2, 3, 4, 5, 6, 7 };
        ctlmap_from_padmap(m3, 0, &q, NULL);
        check(ctlp_get(&q, CTLP_TAB_ALL, CTL_F_MAP_B) == CTL_ACT_TAUNT, "a field the profile already sets is kept");
    }

    printf(s_fail ? "frontend_ctlmap: %d FAILED\n" : "frontend_ctlmap: all passed\n", s_fail);
    return s_fail ? 1 : 0;
}
