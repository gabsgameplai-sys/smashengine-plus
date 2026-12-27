// melee_gw_articles — Mr. Game & Watch's articles as the renderer sees them (the owner's playtest notes of 2026-11-21:
// white food and firefighters, no Judge facing right, the Judge's number always the same, no bucket, the normal attacks'
// articles missing).
//   - every one of his ten articles has the joint lists of it_8027CE64 (it_266F_ItemVars: body, outline shell) and loads
//     with his costume's colour as every material's diffuse (MeleeItemTint), shell parts first in the pose's part list;
//   - the Judge's sign: its number face changes the drawn parts, and the grandchild joint's Y rotation (it_802C78B8) turns it;
//   - the Oil Panic states show the bucket's model variant (melee_gw_bucket), the normal attacks map to their article
//     (melee_gw_article_view), the parachute goes at its landing's frame 30; the turtle and the sparky play on through their
//     own landings from the aerial's frame there (PB-X-MELEE: MeleeExt.air_land_frame; a back air landed early checks it);
//   - the Chef's food turns about its root's X axis by its arc's spin each frame (itGamewatchchef_UnkMotion0_Anim; sim).
//
//   melee_gw_articles [--iso melee.iso]
// SKIPs (passes) without the disc.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_game.h"
#include "melee_item.h"
#include "melee_math.h"
#include "melee_model.h"
#include "melee_specials.h"
#include "sm_sim.h"
#include "sm_imagepath.h"

static int s_fail;
static Sim s_sim;

#define CHECK(c, ...)                                                                                                  \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL: ");                                                                                          \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
            s_fail++;                                                                                                  \
        }                                                                                                              \
    } while (0)

static const u32 kStates[10] = { 4, 1, 1, 2, 2, 2, 1, 2, 2, 2 };   // each article's item states (the ItemStateTables)

int main(int argc, char **argv)
{
    const char *iso = SM_IMAGE_MELEE();
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
    char err[256];
    if (melee_open(iso, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    static MatchAssets a;
    match_assets_init(&a);
    if (melee_match_begin(&a, err, sizeof err)) return printf("FAIL: setup %s\n", err), 1;
    s32 chr = melee_match_add_char(&a, MELEE_FT_GAMEWATCH);
    if (chr < 0 || melee_match_set_stage(&a, "last", err, sizeof err)) return printf("FAIL: setup\n"), 1;
    melee_match_end(&a);
    sim_init(&s_sim, &a, 0, 4 + MELEE_ITEM_SLOTS);
    World *w = &s_sim.world;
    w->tick = (u32)-1;
    Entity *e = melee_spawn_fighter(w, (CharId)chr, 0, v3(0.0F, 0.0F, 0.0F), 1);
    if (!e) return printf("FAIL: spawn\n"), 1;
    melee_ext(e)->in.disabled = 0;
    player_add_body(w, e, SM_BODY_LEADER);
    const MeleeChar *c = melee_char(w, e);
    const DataArena *da = world_data(w, SM_GAME_MELEE);
    CHECK(c->narticles >= 10, "articles %u", c->narticles);

    // the tint and the shell, per article and costume
    for (u32 art = 0; art < 10 && art < c->narticles; art++) {
        MeleeItemTint t0, t1;
        melee_gw_item_tint(da, c->ext_attr, c->articles[art].special, 0, &t0);
        melee_gw_item_tint(da, c->ext_attr, c->articles[art].special, 1, &t1);
        CHECK(t0.vars != 0, "article %u: no joint lists", art);
        CHECK(memcmp(t0.dif, t1.dif, 3) != 0, "article %u: costumes 0 and 1 share a colour", art);
        MeleeItemModel m;
        if (!melee_item_model_load_anim(&m, da, c->articles[art].article, kStates[art], &t0, err, sizeof err)) {
            CHECK(0, "article %u: %s", art, err);
            continue;
        }
        u32 body = 0, shell = 0;
        for (u32 d = 0; d < m.hsd.ndobj; d++) body += m.drole[d] == 1, shell += m.drole[d] == 2;
        CHECK(body > 0 && shell > 0, "article %u: %u body / %u shell DObjs", art, body, shell);
        static Mat43 pal[256];
        static u32 parts[1024];
        if (m.hsd.skin.nslots <= 256) {
            u32 n = 0;   // (his articles' frames are shown and hidden by their animation: the first frame that draws)
            m.unhide_all = art == 1;   // (the manhole: shown by its item script, it_8026BB20; melee_gw_article_view says when)
            for (f32 fr = 0.0F; fr < 40.0F && n == 0; fr += 1.0F)
                n = melee_item_model_pose(&m, art == 6 ? -1 : 0, fr, art == 6 ? 5.0F : -1.0F, NULL, pal, parts);
            bool body_seen = false, order_ok = true;
            for (u32 k = 0; k < n; k++) {   // the shell's parts all come before any other
                s32 d = -1;
                for (u32 q = 0; q < m.hsd.ndobj && d < 0; q++)
                    if (m.dobj_part[q] == (s32)parts[k]) d = (s32)q;
                bool sh = d >= 0 && m.drole[d] == 2;
                if (!sh) body_seen = true;
                else if (body_seen) order_ok = false;
            }
            CHECK(n > 0 && order_ok, "article %u: %u parts, shell first %d", art, n, order_ok);
        }
        if (art == 6) {   // the Judge: the number face picks other parts; the sign's turn moves them
            u32 n1 = melee_item_model_pose(&m, -1, 0.0F, 2.0F, NULL, pal, parts);
            u32 p1[64];
            memcpy(p1, parts, sizeof p1);
            u32 n9 = melee_item_model_pose(&m, -1, 0.0F, 9.0F, NULL, pal, parts);
            bool differ = n1 != n9;
            for (u32 k = 0; !differ && k < n1 && k < 64; k++) differ = p1[k] != parts[k];
            CHECK(differ, "Judge: faces 2 and 9 draw the same parts");
            s32 g = melee_item_model_grandchild(&m);
            CHECK(g > 0, "Judge: no grandchild joint");
            m.roty_joint = g, m.roty_value = 0.0F;
            melee_item_model_pose(&m, -1, 0.0F, 9.0F, NULL, pal, parts);
            f32 x0 = m.pose.world[g + 1 < (s32)m.hsd.tree.n ? g + 1 : g].m[0][0];
            m.roty_value = (f32)MELEE_PI;
            melee_item_model_pose(&m, -1, 0.0F, 9.0F, NULL, pal, parts);
            f32 x1 = m.pose.world[g + 1 < (s32)m.hsd.tree.n ? g + 1 : g].m[0][0];
            CHECK(x0 * x1 < 0.0F, "Judge: the turn does not mirror the sign (%g, %g)", (double)x0, (double)x1);
        }
        melee_item_model_free(&m);
    }

    // the bucket and the normal attacks' articles, from his state
    s8 model[16];
    memset(model, -1, sizeof model);
    e->sm.id = 375;   // ftGw_MS_SpecialLw
    CHECK(melee_gw_bucket(e, model) && model[5] == 2 && model[6] == -1, "bucket: model 5 = %d, 6 = %d", model[5], model[6]);
    e->sm.id = MS_WAIT;
    memset(model, -1, sizeof model);
    CHECK(!melee_gw_bucket(e, model) && model[5] == -1, "bucket shown in Wait");
    // (the joint: his attack code indexes fp->parts[] by the part's name, so the raw joint 32 / 1 / 17 / 21; the manhole hidden
    // until its script's variable 0, which the Dolphin frames show between his frames 2 and 4)
    static const struct { s32 ms; s32 art, state; f32 frame; bool shown; s32 joint; } kView[] = {
        { MS_ATTACK11, 0, 0, 3.0F, true, 32 }, { MS_ATTACK100LOOP, 0, 2, 3.0F, true, 32 }, { MS_ATTACKLW3, 1, 0, 1.0F, false, 32 },
        { MS_ATTACKLW3, 1, 0, 4.0F, true, 32 }, { MS_ATTACKS4S, 2, 0, 3.0F, true, 32 }, { MS_ATTACKAIRN, 3, 0, 3.0F, true, 1 },
        { MS_LANDINGAIRN, 3, 1, 3.0F, true, 1 }, { MS_LANDINGAIRN, 3, 1, 30.0F, false, 1 }, { MS_ATTACKAIRB, 4, 0, 3.0F, true, 17 },
        { MS_ATTACKAIRHI, 5, 0, 3.0F, true, 21 }, { MS_WAIT, -1, 0, 3.0F, false, 0 },
    };
    for (u32 i = 0; i < sizeof kView / sizeof kView[0]; i++) {
        e->sm.id = kView[i].ms;
        melee_ext(e)->anim_frame = kView[i].frame;
        s32 art = -1, st = -1, part, nst;
        f32 fr;
        bool shown = melee_gw_article_view(w, e, &art, &st, &fr, &part, &nst);
        CHECK(shown == kView[i].shown &&
                  (!shown || (art == kView[i].art && st == kView[i].state && (u32)st < (u32)nst && part == kView[i].joint)),
              "article view of state %d frame %g: shown %d article %d state %d joint %d", kView[i].ms, (double)kView[i].frame, shown,
              art, st, shown ? part : -1);
    }

    // the food's spin (sim): neutral B, then the first food's root X rotation frame by frame
    sim_init(&s_sim, &a, 0, 4 + MELEE_ITEM_SLOTS);
    w = &s_sim.world;
    w->tick = (u32)-1;
    e = melee_spawn_fighter(w, (CharId)chr, 0, v3(0.0F, 0.0F, 0.0F), 1);
    melee_ext(e)->in.disabled = 0;
    player_add_body(w, e, SM_BODY_LEADER);
    f32 prev = 0.0F;
    s32 seen = 0, turned = 0;
    for (s32 t = 0; t < 60; t++) {
        InputRaw in[2];
        memset(in, 0, sizeof in);
        if (t < 2) in[0].buttons = SM_BTN_B;
        sim_step(&s_sim, in);
        Entity *it = NULL;
        for (s32 i = 0; i < w->nentities && !it; i++)
            if (w->entities[i].kind == SM_KIND_ARTICLE && melee_citem(&w->entities[i])->msid == 0) it = &w->entities[i];
        if (!it) continue;
        f32 rx = melee_citem(it)->rot.x;
        if (seen++ && fabsf(rx - prev) > 1e-4F) turned++;
        prev = rx;
    }
    CHECK(seen > 3 && turned >= seen - 2, "Chef: the food turned on %d of its %d frames", turned, seen);

    // the turtle through LandingAirB: a short hop's back air lands in its middle; the article's frame goes on from the
    // aerial's frame at the landing, one a tick (before: held at its last frame)
    sim_init(&s_sim, &a, 0, 4 + MELEE_ITEM_SLOTS);
    w = &s_sim.world;
    w->tick = (u32)-1;
    e = melee_spawn_fighter(w, (CharId)chr, 0, v3(0.0F, 0.0F, 0.0F), 1);
    melee_ext(e)->in.disabled = 0;
    player_add_body(w, e, SM_BODY_LEADER);
    f32 air_frame = -1.0F, land_view = -1.0F, land_view2 = -1.0F;
    s32 land_at = -1, land_rec = -1;
    for (s32 t = 0; t < 120; t++) {
        InputRaw in[2];
        memset(in, 0, sizeof in);
        if (t >= 10 && t < 12) in[0].buttons = SM_BTN_X;   // a short hop
        if (t >= 14 && t < 16) in[0].buttons = SM_BTN_A, in[0].stick_x = -100;   // back air (facing right)
        sim_step(&s_sim, in);
        s32 art = -1, st = -1, part, nst;
        f32 fr = -1.0F;
        bool shown = melee_gw_article_view(w, e, &art, &st, &fr, &part, &nst);
        if (e->sm.id == MS_ATTACKAIRB) air_frame = melee_ext(e)->anim_frame;
        if (e->sm.id == MS_LANDINGAIRB && land_at < 0) {
            land_at = t, land_rec = melee_ext(e)->air_land_frame;
            land_view = shown && art == 4 && st == 0 ? fr : -1.0F;
        } else if (e->sm.id == MS_LANDINGAIRB && t == land_at + 3) {
            land_view2 = shown && art == 4 && st == 0 ? fr : -1.0F;
        }
    }
    CHECK(land_at >= 0, "the back air never landed into LandingAirB");
    CHECK(land_rec >= 1 && fabsf((f32)land_rec - (air_frame + 1.0F)) <= 1.0F, "LandingAirB: the aerial's frame kept %d (its last %g)",
          land_rec, (double)air_frame);
    CHECK(land_view >= (f32)land_rec && land_view <= (f32)land_rec + 1.0F && fabsf(land_view2 - land_view - 3.0F) < 1e-4F,
          "LandingAirB: the turtle's frame %g, three ticks on %g (from the aerial's %d)", (double)land_view, (double)land_view2, land_rec);

    printf(s_fail ? "melee_gw_articles: %d failures\n" : "melee_gw_articles: ok\n", s_fail);
    return s_fail ? 1 : 0;
}
