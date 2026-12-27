// melee_stages2 — Corneria (gr/grcorneria.c) and Jungle Japes (gr/grgarden.c) in the engine.
//   corneria  collision (65 lines, 4 spawns, 1 respawn point, 6 ledge-flagged floor ends), the blast zone and camera range 250 up from the dat's,
//             the Great Fox's joints (3, 4) on, the Arwings' (0..2, 5..7) off; after GO the hull drifts inside +-20 of its base (0, 250);
//             the city (GObj 8) scrolls and makes the forest (9) behind it; a restore and resim of 600 ticks is byte-identical.
//   cannons   the Great Fox's two laser cannons (Yaku items) fire lasers (items 235), a laser hurts a fighter, 200 damage shoots them down
//   arwings   a near Arwing's platform comes on 600 frames after GO, moves across the ship and carries a fighter; a resim through a flyby is identical
//   garden    collision (21 lines, 4 spawns, 4 respawn points), blast zone; the Klaptrap's Yaku item exists, swims (state 2, a hitbox of
//             30 damage on its joint 8) at some tick in the first 1500 and hurts a fighter standing in it; the river carries a fighter
//             below the water level 3 units a frame to the left and leaves one above it alone; a restore and resim is byte-identical.
// SKIPs (passes) without the disc.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_game.h"
#include "melee_ground.h"
#include "melee_item.h"
#include "melee_specials.h"
#include "sm_imagepath.h"
#include "sm_sim.h"

static int s_fail;
#define CHECK(c, ...)                 \
    do {                              \
        if (!(c)) {                   \
            s_fail++;                 \
            printf("FAIL: ");         \
            printf(__VA_ARGS__);      \
            printf("\n");             \
        }                             \
    } while (0)

static MatchAssets s_a;
static Sim s_s;
static s32 s_fox;
static InputRaw s_in[SM_MAX_PORTS];

static bool setup(const char *stage, char *err, size_t n)
{
    match_assets_init(&s_a);
    if (melee_match_begin(&s_a, err, n)) return false;
    s_fox = melee_match_add_char(&s_a, 1);
    if (melee_match_set_stage(&s_a, stage, err, n)) return false;
    melee_match_end(&s_a);
    return true;
}

static Entity *start(u32 seed, Vec3 pos)
{
    sim_init(&s_s, &s_a, seed, 4 + 16);
    World *w = &s_s.world;
    w->tick = (u32)-1;
    Entity *f = melee_spawn_fighter(w, (CharId)s_fox, 0, pos, 1);
    melee_ext(f)->in.disabled = 0;
    player_add_body(w, f, SM_BODY_LEADER);
    return f;
}

static s32 count_points(const Stage *st, s32 kind)
{
    s32 n = 0;
    for (s32 i = 0; i < st->npoints; i++) n += st->points[i].kind == kind;
    return n;
}

static s32 ledge_ends(const Stage *st)
{
    s32 n = 0;
    for (s32 v = 0; v < st->nverts; v++) n += (st->verts[v].flags & (SM_SURF_LEDGE_L | SM_SURF_LEDGE_R)) != 0;
    return n;
}

static void resim(const char *name, u32 seed, int warm, int ticks)
{
    start(seed, v3(0, 400, 0));
    static u8 snap[SIM_STATE_MAX];
    static u64 sums[2000];
    for (int t = 0; t < warm; t++) sim_step(&s_s, s_in);
    sim_save(&s_s, snap);
    for (int t = 0; t < ticks; t++) sim_step(&s_s, s_in), sums[t] = sim_checksum(&s_s);
    sim_load(&s_s, snap);
    int bad = -1;
    for (int t = 0; t < ticks && bad < 0; t++) {
        sim_step(&s_s, s_in);
        if (sim_checksum(&s_s) != sums[t]) bad = t;
    }
    CHECK(bad < 0, "%s: the resim differs at tick %d", name, bad);
    printf("  %s: restore and %d ticks resim identical: %s\n", name, ticks, bad < 0 ? "yes" : "NO");
}

static void corneria(void)
{
    char err[256];
    if (!setup("corneria", err, sizeof err)) {
        printf("FAIL: corneria: %s\n", err);
        s_fail++;
        return;
    }
    start(1, v3(0, 330, 0));
    World *w = &s_s.world;
    const Stage *st = world_stage(w);
    CHECK(stage_nlines_own(st) == 65, "corneria: %d lines", (int)stage_nlines_own(st));
    CHECK(count_points(st, SM_POINT_SPAWN) == 4, "corneria: %d spawns", (int)count_points(st, SM_POINT_SPAWN));
    CHECK(count_points(st, SM_POINT_RESPAWN) == 1, "corneria: %d respawn points", (int)count_points(st, SM_POINT_RESPAWN));
    CHECK(ledge_ends(st) == 6, "corneria: %d ledge ends", (int)ledge_ends(st));
    // dat blast (-256.5, 245.7, 203.19, -99.36) and the root's 250
    CHECK(fabsf(st->blast.left + 256.5F) < 0.1F && fabsf(st->blast.right - 245.7F) < 0.1F, "corneria: blast x %.1f %.1f", (double)st->blast.left, (double)st->blast.right);
    CHECK(fabsf(st->blast.top - 453.2F) < 0.2F && fabsf(st->blast.bottom - 150.64F) < 0.2F, "corneria: blast y %.2f %.2f", (double)st->blast.top, (double)st->blast.bottom);
    CHECK(fabsf(st->points[0].pos.y - 327.375F) < 0.01F, "corneria: spawn 0 y %.3f", (double)st->points[0].pos.y);
    for (int t = 0; t < 2; t++) sim_step(&s_s, s_in);
    for (s32 j = 0; j < 8; j++) {
        bool on = !(w->stage.obj[j].flags & SM_OBJ_OFF);
        CHECK(on == (j == 3 || j == 4), "corneria: joint %d is %s", (int)j, on ? "on" : "off");
    }
    f32 y0 = w->stage.obj[3].offset.y;
    CHECK(fabsf(y0 - 250.0F) < 0.01F, "corneria: hull offset %.3f before the drift", (double)y0);
    f32 lo = 1e9F, hi = -1e9F, xlo = 1e9F, xhi = -1e9F;
    for (int t = 0; t < 1200; t++) {
        sim_step(&s_s, s_in);
        f32 y = w->stage.obj[3].offset.y, x = w->stage.obj[3].offset.x;
        lo = y < lo ? y : lo, hi = y > hi ? y : hi, xlo = x < xlo ? x : xlo, xhi = x > xhi ? x : xhi;
        if (t == 99) {   // the city moves 2 a frame from GO
            f32 cx;
            CHECK(melee_ground_corneria_bg(w, 8, &cx) && fabsf(cx - 200.0F) < 6.0F, "corneria: the city at %.1f after 100 ticks", (double)cx);
        }
    }
    CHECK(hi - lo > 1.0F && xhi - xlo > 1.0F, "corneria: the hull drifted only %.2f / %.2f", (double)(hi - lo), (double)(xhi - xlo));
    CHECK(lo > 250.0F - 25.0F && hi < 250.0F + 25.0F && xlo > -25.0F && xhi < 25.0F, "corneria: the drift left its bounds (%.1f..%.1f, %.1f..%.1f)", (double)lo, (double)hi, (double)xlo, (double)xhi);
    CHECK(w->stage.obj[3].offset.x == w->stage.obj[4].offset.x && w->stage.obj[3].offset.y == w->stage.obj[4].offset.y, "corneria: joints 3 and 4 apart");
    f32 bx;
    CHECK(melee_ground_corneria_bg(w, 9, &bx), "corneria: no forest behind the city after 1200 ticks");
    printf("  corneria: drift y %.2f..%.2f, x %.2f..%.2f; ledge ends %d\n", (double)lo, (double)hi, (double)xlo, (double)xhi, (int)ledge_ends(st));
    resim("corneria", 5, 300, 600);
}

// The laser cannons (grCorneria_801E1348): their two Yaku items exist from the start (the right one with its damage hitboxes on), the
// first volley's lasers come in the first 700 ticks, each a hitbox that hurts a fighter standing in it; once the cannons have taken
// yakumono_param x38 (200) damage the cycle ends (no more lasers, the guns' joint 4 off); a restore and resim through a volley is
// byte-identical.
static Entity *item_of_kind(World *w, s32 kind, s32 nth)
{
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_ARTICLE && w->entities[i].art.kind == kind && nth-- == 0) return &w->entities[i];
    return NULL;
}

static s32 count_kind(World *w, s32 kind)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) n += w->entities[i].kind == SM_KIND_ARTICLE && w->entities[i].art.kind == kind;
    return n;
}

static void cannons(void)
{
    char err[256];
    if (!setup("corneria", err, sizeof err)) {
        printf("FAIL: cannons: %s\n", err);
        s_fail++;
        return;
    }
    Entity *f = start(3, v3(-180, 226, 0));
    World *w = &s_s.world;
    sim_step(&s_s, s_in);
    CHECK(count_kind(w, IT_STAGE_YAKU) == 2, "cannons: %d Yaku items at the start", (int)count_kind(w, IT_STAGE_YAKU));
    bool lasers = false, hurt = false, barrel_on = false;
    s32 first = -1, seen = 0;
    for (int t = 0; t < 900; t++) {
        Entity *l = item_of_kind(w, IT_GREATFOX_LASER, 0);
        if (l && !hurt) {   // stand in the laser's hitbox
            if (first < 0) first = t;
            lasers = true;
            const Hitbox *hb = &l->hit.hb[0];
            CHECK(hb->state != SM_HB_OFF && (hb->damage == 30.0F || hb->damage == 10.0F || hb->damage == 50.0F), "cannons: a laser's damage is %.0f", (double)hb->damage);
            f->posture.pos.y = hb->pos.y - 4.0F;   // hovering where the laser flies through
            f->posture.pos_prev = f->posture.pos;
        } else if (!lasers) {
            f->posture.pos.y = 226.0F;   // under the tail, in the lasers' height, until a volley comes
            f->posture.pos_prev = f->posture.pos;
        }
        for (s32 i = 0; i < 2; i++) {
            Entity *c = item_of_kind(w, IT_STAGE_YAKU, i);
            barrel_on |= c && c->hit.hb[0].state != SM_HB_OFF;
        }
        seen += l != NULL;
        sim_step(&s_s, s_in);
        if (f->fighter.percent > 0.0F) hurt = true;
    }
    CHECK(barrel_on, "cannons: the barrels' damage hitboxes never came on");
    CHECK(lasers && first > 100 && first < 700, "cannons: the first laser at tick %d", (int)first);
    CHECK(hurt, "cannons: a laser hurt nobody standing in its hitbox");
    // shot down: 200 damage ends the cycle
    start(4, v3(0, 330, 0));
    w = &s_s.world;
    for (int t = 0; t < 5; t++) sim_step(&s_s, s_in);
    CHECK(!(w->stage.obj[4].flags & SM_OBJ_OFF), "cannons: the guns' joint is off before they are shot");
    melee_ground_cannon_damage(w, 150.0F);
    sim_step(&s_s, s_in);
    CHECK(!(w->stage.obj[4].flags & SM_OBJ_OFF), "cannons: shot down by 150 damage");
    melee_ground_cannon_damage(w, 60.0F);
    for (int t = 0; t < 3; t++) sim_step(&s_s, s_in);
    CHECK(w->stage.obj[4].flags & SM_OBJ_OFF, "cannons: not shot down by 210 damage (joint 4 still on)");
    for (int t = 0; t < 900; t++) sim_step(&s_s, s_in);
    CHECK(count_kind(w, IT_GREATFOX_LASER) == 0, "cannons: a shot-down cannon fired");
    printf("  cannons: the first laser at tick %d, hurt %s, %d laser ticks seen; shot down by 210 damage\n", (int)first, hurt ? "yes" : "NO", (int)seen);
    resim("cannons", 9, 300, 700);
}

// An Arwing's platform (collision joints 0, 1, 2, 5: a near Arwing's group): comes on at the first flyby of a near type, moves across the
// ship, and carries a fighter standing on it. A seed whose first flyby is a far Arwing has no platform: the next seed is tried.
static void arwings(void)
{
    char err[256];
    if (!setup("corneria", err, sizeof err)) {
        printf("FAIL: arwings: %s\n", err);
        s_fail++;
        return;
    }
    bool found = false;
    for (u32 seed = 1; seed < 24 && !found; seed++) {
        Entity *f = start(seed, v3(0, 330, 0));
        World *w = &s_s.world;
        s32 j = -1;
        for (int t = 0; t < 1400 && j < 0; t++) {
            sim_step(&s_s, s_in);
            f->posture.pos = v3(0.0F, 330.0F, 0.0F);   // out of the way
            f->posture.pos_prev = f->posture.pos;
            static const s32 kPlat[4] = { 0, 1, 2, 5 };
            for (int q = 0; q < 4; q++)
                if (kPlat[q] < w->stage.nobjects && !(w->stage.obj[kPlat[q]].flags & SM_OBJ_OFF)) j = kPlat[q];
        }
        if (j < 0) continue;
        found = true;
        CHECK(w->tick > 590, "arwings: a platform at tick %u, before the first flyby (600 frames after GO)", (unsigned)w->tick);
        for (int t = 0; t < 5; t++) sim_step(&s_s, s_in);   // (its first frame is the controller's unadjusted pose, 188 up)
        // put a fighter on the platform's left floor and follow it: it is carried along, not left behind
        const StageObject *o = &w->stage.obj[j];
        f->posture.pos = v3(o->offset.x - 25.0F, o->offset.y + 6.0F, 0.0F);
        f->posture.pos_prev = f->posture.pos;
        f32 ox0 = o->offset.x, fx0 = f->posture.pos.x;
        int carried = 0, shown = 0;
        for (int t = 0; t < 60; t++) {
            sim_step(&s_s, s_in);
            if (w->stage.obj[j].flags & SM_OBJ_OFF) break;
            shown++;
            if (t >= 20 && fabsf(f->posture.pos.x - w->stage.obj[j].offset.x) < 45.0F && fabsf(f->posture.pos.y - w->stage.obj[j].offset.y) < 14.0F) carried++;
        }
        f32 moved = w->stage.obj[j].offset.x - ox0;
        CHECK(shown >= 30 && carried >= 10, "arwings: platform %d: carried the fighter %d of %d ticks (it moved %.1f, the fighter %.1f)", (int)j, carried, shown, (double)moved, (double)(f->posture.pos.x - fx0));
        printf("  arwings: seed %u, platform joint %d at tick %u, carried a fighter %d of %d ticks over %.1f units\n", (unsigned)seed, (int)j, (unsigned)w->tick, carried, shown, (double)moved);
    }
    CHECK(found, "arwings: no seed of 23 had a near Arwing in its first 1400 ticks");
    resim("arwings", 11, 500, 700);
}

static Entity *yaku(World *w)
{
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_ARTICLE && w->entities[i].art.kind == IT_STAGE_YAKU) return &w->entities[i];
    return NULL;
}

static void garden(void)
{
    char err[256];
    if (!setup("garden", err, sizeof err)) {
        printf("FAIL: garden: %s\n", err);
        s_fail++;
        return;
    }
    Entity *f = start(2, v3(0, 0, 0));
    World *w = &s_s.world;
    const Stage *st = world_stage(w);
    CHECK(stage_nlines_own(st) == 21, "garden: %d lines", (int)stage_nlines_own(st));
    CHECK(count_points(st, SM_POINT_SPAWN) == 4, "garden: %d spawns", (int)count_points(st, SM_POINT_SPAWN));
    CHECK(count_points(st, SM_POINT_RESPAWN) == 4, "garden: %d respawn points", (int)count_points(st, SM_POINT_RESPAWN));
    CHECK(fabsf(st->blast.left + 222.5F) < 0.1F && fabsf(st->blast.bottom + 70.6F) < 0.1F, "garden: blast %.1f %.1f", (double)st->blast.left, (double)st->blast.bottom);
    // the river (the fighter is put in the air at each tick: one tick's move): below y -40 it is carried 3 left, above it not
    for (int t = 0; t < 200; t++) sim_step(&s_s, s_in);   // past the countdown
    for (int k = 0; k < 2; k++) {
        f32 y = k == 0 ? -50.0F : -20.0F, d = 0.0F;
        for (int t = 0; t < 3; t++) {
            f->posture.pos = v3(-150.0F, y, 0.0F);   // left of the platforms
            f->posture.pos_prev = f->posture.pos;
            sim_step(&s_s, s_in);
            d = f->posture.pos.x + 150.0F;
        }
        if (k == 0) CHECK(d < -2.5F && d > -3.5F, "garden: a fighter under the water moved %.2f in a tick", (double)d);
        else CHECK(fabsf(d) < 0.5F, "garden: a fighter above the water moved %.2f in a tick", (double)d);
    }
    // the Klaptrap: its item swims at some tick and hurts a fighter in its hitbox
    f = start(2, v3(0, 0, 0));
    w = &s_s.world;
    bool swam = false, hurt = false;
    for (int t = 0; t < 1500 && !hurt; t++) {
        Entity *it = yaku(w);
        if (it && melee_citem(it)->msid == 2) {
            swam = true;
            const Hitbox *hb = &it->hit.hb[0];
            CHECK(hb->state != SM_HB_OFF && hb->damage == 30.0F, "garden: the Klaptrap's hitbox is %d / %.0f", (int)hb->state, (double)hb->damage);
            if (it->posture.pos.y > -60.0F) {   // (below that the blast zone takes a fighter first)
                f->posture.pos = v3(it->posture.pos.x, it->posture.pos.y, 0.0F);   // stand in it
                f->posture.pos_prev = f->posture.pos;
            } else {
                f->posture.pos = v3(0.0F, 400.0F, 0.0F);
            }
        } else if (!swam) {
            f->posture.pos = v3(0.0F, 400.0F, 0.0F);   // out of its way until it comes
        }
        sim_step(&s_s, s_in);
        if (f->fighter.percent > 0.0F) hurt = true;
    }
    CHECK(swam, "garden: the Klaptrap never swam in 1500 ticks");
    CHECK(hurt, "garden: the Klaptrap hurt nobody standing in it");
    printf("  garden: the Klaptrap swam and %s\n", hurt ? "hurt" : "missed");
    resim("garden", 7, 300, 800);
}

int main(void)
{
    char err[256];
    if (melee_open(SM_IMAGE_MELEE(), err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    memset(s_in, 0, sizeof s_in);
    corneria();
    cannons();
    arwings();
    garden();
    printf(s_fail ? "FAIL (%d)\n" : "PASS\n", s_fail);
    return s_fail != 0;
}
