// Melee's colour animations (melee_colanim.h) on a hand-built table: the script ops (colour, blend, wait, loop, goto,
// end, the light), the priorities, the two slots (the persistent one shown first, the state-bound one reset by a motion
// change), the frames limit, the timed invincibility's re-apply and the light's direction by facing. No disc needed.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "melee_colanim.h"

static int s_fail;
#define CHECK(c)                                                                  \
    do {                                                                          \
        if (!(c)) {                                                               \
            fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); \
            s_fail++;                                                             \
        }                                                                         \
    } while (0)

static u8 s_blob[4096];
static u32 s_n;   // bytes used
static void w32(u32 off, u32 v) { s_blob[off] = (u8)(v >> 24), s_blob[off + 1] = (u8)(v >> 16), s_blob[off + 2] = (u8)(v >> 8), s_blob[off + 3] = (u8)v; }
static u32 put(u32 v) { w32(s_n, v); s_n += 4; return s_n - 4; }
static u32 op(u32 o, u32 v) { return o << 26 | (v & 0x3FFFFFFu); }

enum { NIDS = 12, TABLE = 0, SCRIPTS = 8 * NIDS };

static void entry(u32 id, u32 script, u8 pri, u8 slot)
{
    w32(TABLE + 8 * id, script ? SM_DATA_BASE + script : 0);
    s_blob[TABLE + 8 * id + 4] = pri;
    s_blob[TABLE + 8 * id + 5] = slot;
}

static bool near(f32 a, f32 b) { return fabsf(a - b) < 0.01F; }

int main(void)
{
    s_n = SCRIPTS;
    // 2 (slot 0, priority 30): white at 0x5A, blended to 0x28 over 4 frames, off 2, again (PlCo's intangibility)
    u32 s2 = put(op(18, 0));
    put(0xFFFFFF5A);
    put(op(19, 4));
    put(0xFFFFFF28);
    put(op(11, 4));
    put(op(20, 0));
    put(op(11, 2));
    put(op(7, 0));
    put(SM_DATA_BASE + s2);
    // 1 (slot 0, priority 30): off and end
    u32 s1 = put(op(12, 0));
    put(op(10, 0));
    // 9 (slot 0, priority 11): red, 3 frames, end (the timed invincibility's stand-in)
    u32 s9 = put(op(18, 0));
    put(0xFF000080);
    put(op(11, 3));
    put(op(10, 0));
    // 4 (slot 1, priority 60): loop 2 { blue 1 frame, off 1 frame }, then an alpha light, wait forever
    u32 s4 = put(op(3, 2));
    put(op(18, 0));
    put(0x0000FF40);
    put(op(11, 1));
    put(op(20, 0));
    put(op(11, 1));
    put(op(4, 0));
    put(op(13, 1u << 25 | (90u & 0xFFF) << 12 | 0));   // alpha light, x 90, yz 0
    put(0xFF000080);
    put(op(11, 1000));
    put(op(10, 0));
    // 5 (slot 1, priority 10): green, waits
    u32 s5 = put(op(18, 0));
    put(0x00FF0080);
    put(op(11, 1000));
    put(op(10, 0));
    entry(1, s1, 30, 0);
    entry(2, s2, 30, 0);
    entry(9, s9, 11, 0);
    entry(4, s4, 60, 1);
    entry(5, s5, 10, 1);

    DataArena a;
    data_arena_init(&a, 1u << 16);
    DataAddr base = data_arena_add(&a, s_blob, s_n);
    CHECK(base == SM_DATA_BASE);
    MeleeCaTable t = { &a, base };
    CHECK(melee_ca_priority(&t, 2) == 30 && melee_ca_slot_of(&t, 4) == 1 && melee_ca_slot_of(&t, 200) == -1);

    MeleeCaFighter f;
    memset(&f, 0, sizeof f);
    MeleeCaLook l;
    CHECK(!melee_ca_look(&f, &l));

    // the intangibility flash: 0x5A, then blending down 8 a frame (0x5A -> 0x28.5 over 4), off, back again
    CHECK(melee_ca_apply(&f, &t, 2, 0, 0));
    melee_ca_step(&f, &t, NULL, NULL);
    CHECK(melee_ca_look(&f, &l) && l.id == 2 && near(l.col[0], 1.0F));
    f32 a1 = l.col[3];
    melee_ca_step(&f, &t, NULL, NULL);
    melee_ca_look(&f, &l);
    CHECK(l.col[3] < a1);
    for (int k = 0; k < 3; k++) melee_ca_step(&f, &t, NULL, NULL);
    CHECK(!melee_ca_look(&f, &l));   // off for 2
    melee_ca_step(&f, &t, NULL, NULL);
    melee_ca_step(&f, &t, NULL, NULL);
    CHECK(melee_ca_look(&f, &l) && near(l.col[3], 0x5A / 255.0F - (0x5A + 0.5F - 0x28) / 4.0F / 255.0F));   // looped

    // a lower priority one is refused; an equal one takes over (the status back to normal: 1 ends it)
    CHECK(!melee_ca_apply(&f, &t, 9, 0, 0));
    CHECK(melee_ca_apply(&f, &t, 1, 0, 0));
    melee_ca_step(&f, &t, NULL, NULL);
    CHECK(f.s[0].id == 0 && !melee_ca_look(&f, &l));

    // the timed invincibility: its end re-applies it while the fighter is still timed (resetColAnimX408)
    f.timed = true;
    CHECK(melee_ca_apply(&f, &t, 9, 0, 0));
    for (int k = 0; k < 3; k++) melee_ca_step(&f, &t, NULL, NULL);
    CHECK(f.s[0].id == 9 && f.s[0].timer == 1);
    melee_ca_step(&f, &t, NULL, NULL);
    CHECK(f.s[0].id == 9 && f.s[0].timer == 3);   // ended, came back and ran its first frame
    f.timed = false;
    melee_ca_reset(&f, &t, 9);
    CHECK(f.s[0].id == 0);

    // the state-bound slot: shown while the persistent one is empty, reset by a motion change
    CHECK(melee_ca_apply(&f, &t, 4, 0, 0));
    melee_ca_step(&f, &t, NULL, NULL);
    CHECK(melee_ca_look(&f, &l) && l.id == 4 && near(l.col[2], 1.0F));
    melee_ca_step(&f, &t, NULL, NULL);
    CHECK(!melee_ca_look(&f, &l));
    melee_ca_step(&f, &t, NULL, NULL);
    CHECK(melee_ca_look(&f, &l) && l.col[3] > 0.0F);   // the loop's second pass
    melee_ca_step(&f, &t, NULL, NULL);
    melee_ca_step(&f, &t, NULL, NULL);
    CHECK(melee_ca_look(&f, &l) && l.light_on && l.light_alpha && near(l.light[0], 128.0F / 255.0F) && l.col[3] == 0.0F);
    Vec3 dr = melee_ca_light_dir(&l, 1.0F), dl = melee_ca_light_dir(&l, -1.0F);
    CHECK(near(dr.x, 1.0F) && near(dl.x, -1.0F) && near(dr.y, 0.0F));
    // the persistent slot shows over it
    f.timed = false;
    CHECK(melee_ca_apply(&f, &t, 2, 0, 0));
    melee_ca_step(&f, &t, NULL, NULL);
    CHECK(melee_ca_look(&f, &l) && l.id == 2);
    melee_ca_reset(&f, &t, 2);
    CHECK(melee_ca_look(&f, &l) && l.id == 4);
    melee_ca_motion(&f);
    CHECK(!melee_ca_look(&f, &l) && f.s[1].id == 0);

    // the frames limit (the script command's): ends after that many frames
    CHECK(melee_ca_apply(&f, &t, 5, 3, 7));
    CHECK(f.s[1].group == 7);
    for (int k = 0; k < 2; k++) melee_ca_step(&f, &t, NULL, NULL);
    CHECK(f.s[1].id == 5);
    melee_ca_step(&f, &t, NULL, NULL);
    CHECK(f.s[1].id == 0);

    data_arena_free(&a);
    if (s_fail) {
        fprintf(stderr, "colanim: %d failures\n", s_fail);
        return 1;
    }
    printf("colanim: ok\n");
    return 0;
}
