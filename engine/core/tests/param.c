// param — the parameter recorder (sm_param.h): ids, counts, recency order, off by default.
#include <stdio.h>
#include <string.h>

#include "sm_param.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main(void)
{
    SmParamId a = sm_param_id(SM_PARAM_GAME_BRAWL, 7, 0, 3005), b = sm_param_id(SM_PARAM_GAME_BRAWL, SM_PARAM_COMMON, 1, 23031);
    CHECK(sm_param_game(a) == SM_PARAM_GAME_BRAWL && sm_param_owner(a) == 7 && sm_param_table(a) == 0 && sm_param_index(a) == 3005);
    CHECK(sm_param_owner(b) == SM_PARAM_COMMON && sm_param_table(b) == 1 && sm_param_index(b) == 23031);
    CHECK(a != b);

    sm_param_clear();
    sm_param_note(a, 10, 1.5F);                 // off: nothing recorded
    CHECK(sm_param_count() == 0);

    sm_param_enable(true);
    sm_param_note(a, 10, 1.5F);
    sm_param_note(b, 12, 4.0F);
    sm_param_note(a, 20, 2.5F);                 // a read again later: the same record
    SmParamRec r[8];
    u32 n = sm_param_recent(r, 8);
    CHECK(n == 2 && sm_param_count() == 2);
    CHECK(r[0].id == a && r[0].count == 2 && r[0].last_tick == 20 && r[0].last == 2.5F);   // newest first
    CHECK(r[1].id == b && r[1].count == 1 && r[1].last_tick == 12);
    sm_param_note(b, 20, 4.0F);                 // a tie on the tick: the lower id first
    n = sm_param_recent(r, 8);
    CHECK(n == 2 && r[0].last_tick == 20 && r[1].last_tick == 20 && r[0].id < r[1].id);
    CHECK(sm_param_recent(r, 1) == 1);          // a short buffer

    // many ids: the table holds them, a resim's re-read only refreshes
    for (u32 i = 0; i < 5000; i++) sm_param_note(sm_param_id(1, i % 40, 0, 3000 + i % 120), 30 + i, (float)i);
    u32 held = sm_param_count();
    for (u32 i = 0; i < 5000; i++) sm_param_note(sm_param_id(1, i % 40, 0, 3000 + i % 120), 30 + i, (float)i);
    CHECK(sm_param_count() == held);

    // the engine registry: names unique, hashes unique, defaults inside their ranges, ids carry the owner
    for (u32 i = 0; i < SM_P_COUNT; i++) {
        const SmParamDef *d = &kSmParams[i];
        CHECK(d->name && d->name[0]);
        CHECK(d->min <= d->def && d->def <= d->max);
        CHECK(sm_param_name_hash(d->name) != 0);
        for (u32 j = i + 1; j < SM_P_COUNT; j++) {
            CHECK(strcmp(d->name, kSmParams[j].name) != 0);
            CHECK(sm_param_name_hash(d->name) != sm_param_name_hash(kSmParams[j].name));
        }
    }
    CHECK(sm_param_name_hash("a") != sm_param_name_hash("b"));
    u32 pair = sm_param_pair(2, 3);
    SmParamId eid = sm_param_engine_id(SM_P_NONE, pair);
    CHECK(sm_param_game(eid) == SM_PARAM_GAME_ENGINE && sm_param_owner(eid) == pair && sm_param_index(eid) == sm_param_name_hash("none"));
    sm_param_clear();
    sm_param_enable(true);
    CHECK(sm_param_f(SM_P_NONE, pair, 5) == kSmParams[SM_P_NONE].def);
    CHECK(sm_param_count() == 1);
    sm_param_clear();
    CHECK(sm_param_count() == 0);

    // move-level ids: every field round-trips, distinct fields give distinct ids, the table number is 2
    {
        SmParamId m = sm_param_move_id(SM_PARAM_GAME_BRAWL, 0x19, 0x3FFFFF, SM_PARAM_MOVE_LANE_LO, 31);
        CHECK(sm_param_game(m) == SM_PARAM_GAME_BRAWL && sm_param_owner(m) == 0x19 && sm_param_table(m) == SM_PARAM_T_MOVE);
        u32 ix = sm_param_index(m);
        CHECK((ix >> 30) == 0 && sm_param_move_slot(ix) == 0x3FFFFF && sm_param_move_lane(ix) == 2 && sm_param_move_arg(ix) == 31);
        SmParamId m0 = sm_param_move_id(SM_PARAM_GAME_BRAWL, SM_PARAM_COMMON, 0, 0, 0);
        CHECK(sm_param_index(m0) == 0 && sm_param_owner(m0) == SM_PARAM_COMMON && m0 != m);
        CHECK(sm_param_move_slot(sm_param_move_index(0x400001, 0, 3)) == 1);   // (a slot past 22 bits wraps: callers range-check)
        SmParamId s[5] = { sm_param_move_id(1, 7, 100, 0, 2), sm_param_move_id(1, 7, 100, 0, 3), sm_param_move_id(1, 7, 101, 0, 2),
                           sm_param_move_id(1, 8, 100, 0, 2), sm_param_move_id(1, 7, 100, 1, 2) };
        for (int i = 0; i < 5; i++)
            for (int j = i + 1; j < 5; j++) CHECK(s[i] != s[j]);
        // labels: set once on an existing record, the first wins, copied, written after a tab
        sm_param_enable(true);
        sm_param_clear();
        CHECK(sm_param_has_label(m));              // (no record yet: nothing to label)
        sm_param_note(m, 3, 12.0F);
        CHECK(!sm_param_has_label(m));
        char tmp[40] = "luigi sub 0x0A5 ev@0x10";
        sm_param_set_label(m, tmp);
        tmp[0] = 'X';
        sm_param_set_label(m, "second");
        CHECK(sm_param_has_label(m));
        SmParamRec rr[2];
        CHECK(sm_param_recent(rr, 2) == 1 && rr[0].id == m && !strcmp(sm_param_label_text(rr[0].label), "luigi sub 0x0A5 ev@0x10"));
        sm_param_clear();
    }

    // the lab panel's "Recent" list: a window up to now, newest first, distinct ticks per window, a resim counts nothing twice
    {
        sm_param_enable(true);
        sm_param_clear();
        SmParamId x = sm_param_id(SM_PARAM_GAME_MELEE, 1, 1, 0x20), y = sm_param_id(SM_PARAM_GAME_MELEE, 1, 2, 0x88), z = sm_param_engine_id(SM_P_NONE, 0);
        for (u32 t = 0; t < 600; t++) sm_param_note(x, t, 1.0F), sm_param_note(x, t, 1.0F);   // every tick, twice a tick
        for (u32 t = 100; t < 600; t += 10) sm_param_note(y, t, 2.0F);                       // every tenth tick
        sm_param_note(z, 30, 3.0F);                                                           // once, long ago
        SmParamRec w[8];
        u32 n = sm_param_recent_window(w, 8, 599, 120);   // the last 2 s
        CHECK(n == 2 && w[0].id == x && w[1].id == y);       // z is outside the window
        CHECK(w[0].last_tick == 599 && w[1].last_tick == 590);
        CHECK(w[0].ticks == 600 && w[0].count == 1200 && w[0].win == 120);   // distinct ticks, not reads
        CHECK(w[1].win == 12);
        n = sm_param_recent_window(w, 8, 599, 600);
        CHECK(n == 3 && w[2].id == z && w[2].win == 1);
        CHECK(sm_param_recent_window(w, 1, 599, 600) == 1 && w[0].id == x);   // the newest of them in a short buffer
        // a rollback to tick 540 and a resim to 599: the same reads again change nothing but the raw count
        for (u32 t = 540; t < 600; t++) sm_param_note(x, t, 5.0F);
        for (u32 t = 540; t < 600; t += 10) sm_param_note(y, t, 2.0F);
        n = sm_param_recent_window(w, 8, 599, 120);
        CHECK(n == 2 && w[0].ticks == 600 && w[0].win == 120 && w[1].win == 12 && w[0].last_tick == 599);
        CHECK(w[0].last == 5.0F);   // (the newest tick replayed: its value is the resim's)
        // a resim of an older tick never moves the newest one back
        sm_param_note(y, 400, 9.0F);
        n = sm_param_recent_window(w, 8, 599, 120);
        CHECK(w[1].last_tick == 590 && w[1].last == 2.0F);
        // a window larger than the buckets hold: the count stops at SM_PARAM_SECS seconds
        for (u32 t = 600; t < 2000; t++) sm_param_note(x, t, 1.0F);
        n = sm_param_recent_window(w, 8, 1999, 2000);
        CHECK(n >= 1 && w[0].id == x && w[0].win == SM_PARAM_SECS * SM_PARAM_SEC_TICKS - (SM_PARAM_SEC_TICKS - 1999 % SM_PARAM_SEC_TICKS - 1));
        // off: a read leaves the table as it was
        sm_param_enable(false);
        u32 before = sm_param_count();
        sm_param_note(sm_param_id(SM_PARAM_GAME_MELEE, 9, 1, 4), 5000, 1.0F);
        CHECK(sm_param_count() == before);
        sm_param_clear();
    }
    {   // the grouped chart's tables: actions entered, and each read's context (player, action)
        sm_param_enable(true);
        sm_param_clear();
        const SmParamId g = sm_param_id(SM_PARAM_GAME_MELEE, 2, 1, 0x40);
        sm_param_action(SM_PARAM_GAME_MELEE, 0, 2, 24, "KneeBend", 100);
        sm_param_action(SM_PARAM_GAME_MELEE, 0, 2, 25, "JumpF", 104);
        sm_param_action(SM_PARAM_GAME_MELEE, 1, 7, 14, "Wait", 104);
        sm_param_note_in(g, 104, 3.5F, sm_param_ctx(0, 25));
        sm_param_note_in(g, 105, 3.5F, sm_param_ctx(0, 25));
        sm_param_note_in(g, 106, 3.5F, sm_param_ctx(1, 14));   // (the same id read in another context: a second pair)
        SmParamAction a[8];
        u32 n = sm_param_actions(a, 8);
        CHECK(n == 3 && a[0].last_tick == 104 && a[0].player == 0 && a[0].action == 25 && !strcmp(sm_param_label_text(a[0].name), "JumpF"));
        CHECK(a[1].player == 1 && a[2].action == 24 && a[2].count == 1);
        SmParamSeen sp[8];
        n = sm_param_seen(sp, 8);
        CHECK(n == 2 && sp[0].ctx == sm_param_ctx(1, 14) && sp[1].ticks == 2 && sm_param_ctx_player(sp[1].ctx) == 0 && sm_param_ctx_action(sp[1].ctx) == 25);
        SmParamRec r[4];
        CHECK(sm_param_recent(r, 4) == 1 && r[0].ctx == sm_param_ctx(1, 14) && r[0].ticks == 3);
        // a resim: the same entries and reads for ticks already seen change nothing
        sm_param_action(SM_PARAM_GAME_MELEE, 0, 2, 24, "KneeBend", 100);
        sm_param_action(SM_PARAM_GAME_MELEE, 0, 2, 25, "JumpF", 104);
        sm_param_note_in(g, 104, 3.5F, sm_param_ctx(0, 25));
        n = sm_param_actions(a, 8);
        CHECK(n == 3 && a[0].count == 1 && a[2].count == 1);
        n = sm_param_seen(sp, 8);
        CHECK(n == 2 && sp[1].ticks == 2);
        sm_param_action(SM_PARAM_GAME_MELEE, 0, 2, 24, "KneeBend", 130);   // a new entry later
        n = sm_param_actions(a, 8);
        CHECK(a[0].action == 24 && a[0].count == 2 && a[0].last_tick == 130);
        sm_param_enable(false);
        sm_param_action(SM_PARAM_GAME_MELEE, 0, 2, 26, "JumpB", 200);   // off: nothing
        CHECK(sm_param_actions(a, 8) == 3);
        sm_param_clear();
        CHECK(sm_param_actions(a, 8) == 0 && sm_param_seen(sp, 8) == 0);
    }
    sm_param_enable(false);
    printf(fails ? "param: %d FAILED\n" : "param: ok\n", fails);
    return fails ? 1 : 0;
}
