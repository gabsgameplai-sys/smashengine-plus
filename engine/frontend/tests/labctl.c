// frontend_labctl — lab mode's commit policy (labctl.h), no GUI and no game data:
//   1. a drag commits on release, once; a release with no change commits nothing;
//   2. a held pointer that settles (under 2 px a frame for 150 ms) commits while still held, and only when the value differs
//      from the last one sent; moving again and settling again commits again;
//   3. a slow drag that never rests does not commit until released; typing never commits until it ends;
//   4. the queue: the same (key, owner) replaces a waiting commit; the drain stops at the first refusal and keeps the rest in
//      order; a full queue refuses.
//
//   build/frontend_labctl
#include <stdio.h>
#include <string.h>

#include <stdlib.h>
#include <unistd.h>

#include "labctl.h"
#include "sm_cache.h"

static int s_fail;

static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

static bool take_one(void *user, u32 key, u32 owner, f32 value)
{
    int *budget = user;
    (void)key, (void)owner, (void)value;
    if (*budget <= 0) return false;
    (*budget)--;
    return true;
}

int main(void)
{
    LabSlider s;
    double t = 10.0;

    printf("release\n");
    memset(&s, 0, sizeof s);
    check(!lab_slider_step(&s, false, false, 1.0f, 0, t), "the first sight is a starting value, not an edit");
    t += 0.016;
    check(!lab_slider_step(&s, true, false, 1.0f, 100, t), "grabbed, unchanged: nothing");
    t += 0.016;
    check(!lab_slider_step(&s, true, false, 1.4f, 120, t), "dragging: nothing yet");
    t += 0.016;
    check(lab_slider_step(&s, false, false, 1.5f, 140, t), "released with a different value: commit");
    t += 0.016;
    check(!lab_slider_step(&s, false, false, 1.5f, 140, t), "and only once");
    check(!lab_slider_step(&s, true, false, 1.5f, 140, t + 0.01) && !lab_slider_step(&s, false, false, 1.5f, 140, t + 0.02), "grab and release without a change: nothing");

    printf("settling while held\n");
    memset(&s, 0, sizeof s);
    t = 20.0;
    lab_slider_step(&s, false, false, 2.0f, 0, t);
    bool fired = false;
    double fired_at = 0;
    f32 px = 200;
    for (int i = 0; i < 40; i++) {   // 40 frames: 16 of motion, then still
        t += 0.016;
        f32 v = 2.8f;   // where the drag ends
        if (i < 16) px += 6.0f, v = 2.0f + 0.05f * (f32)(i + 1);
        if (lab_slider_step(&s, true, false, v, px, t) && !fired) fired = true, fired_at = t - 20.0;
        else if (i == 15) check(!fired, "still moving: no commit");
    }
    check(fired, "the pointer rests: a commit while still held");
    check(fired_at > 0.016 * 16 + 0.149 && fired_at < 0.016 * 16 + 0.17, "...about 150 ms after it stopped");
    bool again = false;
    for (int i = 0; i < 20; i++) again |= lab_slider_step(&s, true, false, 2.8f, px, t += 0.016);
    check(!again, "holding still on the value already sent: no second commit");
    px += 30;
    for (int i = 0; i < 3; i++) lab_slider_step(&s, true, false, 3.1f, px += 6, t += 0.016);
    again = false;
    for (int i = 0; i < 20; i++) again |= lab_slider_step(&s, true, false, 3.1f, px, t += 0.016);
    check(again, "moved and rested at a new value: commits again");
    check(!lab_slider_step(&s, false, false, 3.1f, px, t += 0.016), "released on the value just sent: nothing more");

    printf("a slow drag, typing\n");
    memset(&s, 0, sizeof s);
    lab_slider_step(&s, false, false, 1.0f, 0, t += 0.016);
    bool any = false;
    px = 0;
    for (int i = 0; i < 60; i++) any |= lab_slider_step(&s, true, false, 1.0f + 0.01f * (f32)i, px += 2.5f, t += 0.016);
    check(!any, "2.5 px a frame, never resting, for ~1 s: no commit while held");
    check(lab_slider_step(&s, false, false, 1.6f, px, t += 0.016), "...it commits on release");
    memset(&s, 0, sizeof s);
    lab_slider_step(&s, false, false, 1.0f, 0, t += 0.016);
    any = false;
    for (int i = 0; i < 60; i++) any |= lab_slider_step(&s, true, true, 4.0f, 50, t += 0.016);
    check(!any, "typing (text mode) for a second: no commit");
    check(lab_slider_step(&s, false, true, 4.0f, 50, t += 0.016), "...the commit comes when the entry ends");
    memset(&s, 0, sizeof s);
    lab_slider_step(&s, false, false, 1.0f, 0, t += 0.016);
    lab_slider_step(&s, false, false, 1.7f, 0, t += 0.016);
    check(!lab_slider_step(&s, true, false, 1.7f, 50, t += 0.016) && !lab_slider_step(&s, false, false, 1.7f, 50, t += 0.016),
          "a value that changed under an idle slider (another player's commit) is followed, not re-sent");

    printf("the queue\n");
    static LabCtl l;
    memset(&l, 0, sizeof l);
    lab_push(&l, 5, 0, 1.0f);
    lab_push(&l, 6, 0, 2.0f);
    lab_push(&l, 5, 0, 3.0f);
    check(l.nq == 2 && l.q[0].value == 3.0f, "the same (key, owner) replaces a waiting commit, in place");
    int budget = 1;
    check(lab_drain(&l, take_one, &budget) == 1 && l.nq == 1 && l.q[0].key == 6, "the drain stops at the first refusal and keeps the rest in order");
    budget = 5;
    check(lab_drain(&l, take_one, &budget) == 1 && l.nq == 0, "the next frame takes it");
    bool full = true;
    for (u32 i = 0; i < LAB_QUEUE; i++) full &= lab_push(&l, 100 + i, 0, 1.0f);
    check(full && !lab_push(&l, 999, 0, 1.0f), "a full queue refuses");

    printf("the Melee attribute slider range\n");
    {
        f32 lo, hi;
        lab_attr_range(2.0f, false, &lo, &hi);
        check(lo == 0.0f && hi == 6.0f, "a float: from 0 to three times the shipped value");
        lab_attr_range(0.0f, false, &lo, &hi);
        check(lo == 0.0f && hi == 1.0f, "a shipped 0 can still be raised (at least 1 wide)");
        lab_attr_range(-3.0f, false, &lo, &hi);
        check(lo == -9.0f && hi == 0.0f, "a negative value runs the other way");
        lab_attr_range(900.0f, false, &lo, &hi);
        check(hi == 1000.0f, "never past the sim's bound");
        lab_attr_range(2.0f, true, &lo, &hi);
        check(lo == 0.0f && hi == 4.0f, "a count of 2: 0 to 4");
        lab_attr_range(1.0f, true, &lo, &hi);
        check(hi == 4.0f, "a small count still has room (at least 4)");
        lab_attr_range(10.0f, true, &lo, &hi);
        check(hi == 16.0f, "a count is capped at 16 (the sim's bound)");
    }

    printf("the move argument slider range\n");
    {
        s32 lo, hi;
        lab_int_range(4, 0, 1023, &lo, &hi);
        check(lo == 0 && hi == 20, "a damage of 4: 0 to 20 (room to raise a small value)");
        lab_int_range(100, 0, 511, &lo, &hi);
        check(lo == 0 && hi == 300, "a knockback growth of 100: 0 to 300");
        lab_int_range(400, 0, 511, &lo, &hi);
        check(hi == 511, "never past the field's own limit");
        lab_int_range(-3, -128, 127, &lo, &hi);
        check(lo == -128 && hi == 125, "a signed value: around itself, within its limits");
        lab_int_range(500, -32768, 32767, &lo, &hi);
        check(lo == -500 && hi == 1500, "a signed offset of 500: plus or minus 1000");
    }

    printf("saving a match's edits as a pack\n");
    {
        char root[160], user[200], note[300];
        snprintf(root, sizeof root, "/tmp/sm_labsave_%d", (int)getpid());
        snprintf(user, sizeof user, "%s/user", root);
        sm_cache_mkdirs(user);
        PackStore *ps = packstore_new(user, NULL, NULL);
        SmPack base;
        memset(&base, 0, sizeof base);
        sm_pack_set(&base, SM_P_XG_HIT_KB_MUL, SM_PARAM_OWNER_ALL, 1.5f);
        sm_pack_set(&base, SM_P_XG_HIT_DAMAGE_MUL, SM_PARAM_OWNER_ALL, 2.0f);
        static ParamState ed;
        memset(&ed, 0, sizeof ed);
        sm_param_commit(&ed, SM_P_XG_HIT_KB_MUL, SM_PARAM_OWNER_ALL, 3.0f);        // over the pack's
        sm_param_commit(&ed, SM_P_XG_HIT_HITLAG_MUL, SM_PARAM_OWNER_ALL, 0.5f);    // new
        check(!lab_save_pack(ps, NULL, NULL, "x", note, sizeof note, NULL) && strstr(note, "nothing to save"), "no edits and no pack: nothing to save");
        check(!lab_save_pack(ps, &base, &ed, "", note, sizeof note, NULL) && strstr(note, "name"), "a pack needs a name");
        u64 saved_hash = 0;
        check(lab_save_pack(ps, &base, &ed, "My Tuned Pack", note, sizeof note, &saved_hash) && strstr(note, "my-tuned-pack.toml"), "saved under a file named from its name");
        const PackLib *lib = packstore_lib(ps);
        check(lib->n == 1 && !strcmp(lib->e[0].name, "My Tuned Pack") && lib->e[0].n == 3, "listed: its name, three entries (the base's two, one replaced, plus a new one)");
        SmPack want;
        sm_pack_copy(&want, &base);
        sm_pack_fold(&want, &ed);
        check(lib->n == 1 && lib->e[0].hash == sm_pack_hash(&want) && saved_hash == sm_pack_hash(&want), "the saved pack is the base with the edits folded over it, and its hash is reported");
        const SmPack *back = packstore_get(ps, sm_pack_hash(&want));
        f32 v = 0;
        check(back && sm_pack_find(back, SM_P_XG_HIT_KB_MUL, 0, &v) && v == 3.0f, "an edit replaced the pack's value");
        check(back && sm_pack_find(back, SM_P_XG_HIT_DAMAGE_MUL, 0, &v) && v == 2.0f, "and an untouched one stayed");
        check(lab_save_pack(ps, &base, &ed, "Another Name", note, sizeof note, NULL) && strstr(note, "my-tuned-pack.toml") && packstore_lib(ps)->n == 1,
              "the same values under another name are the same pack: not saved twice");
        check(lab_save_pack(ps, NULL, &ed, "Edits Only", note, sizeof note, NULL) && packstore_lib(ps)->n == 2, "no base pack: the edits alone make one");
        check(!lab_save_pack(NULL, &base, &ed, "x", note, sizeof note, NULL), "no store: refused");
        sm_pack_free(&want), sm_pack_free(&base);
        packstore_free(ps);
        char cmd[220];
        snprintf(cmd, sizeof cmd, "rm -rf %s", root);
        if (system(cmd)) {}
    }

    printf("%s\n", s_fail ? "FAILED" : "all passed");
    return s_fail ? 1 : 0;
}
