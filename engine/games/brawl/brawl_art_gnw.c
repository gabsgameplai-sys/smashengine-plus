// brawl_art_gnw.c — Mr. Game & Watch's articles, on the article framework of brawl_article.c: the Chef's food (wnGameWatchSausage, weapon kind 117, article 0;
// sora_melee.rel) and the props the moveset hangs on him, which have no scripts of their own (wnGameWatchRescue 118, Parachute 119, Panel 120, Oil 121, NormalWeapon
// 123: ft_gamewatch.rel, model only; his scripts drive them with "Set Anchored Article SubAction"). Claim brawl.gnw.articles.
//
// The food: ftGameWatchTransactor::activeArticle (0x80A5901C) picks the food kind at random among those that are neither of the last two (LA-Basic 64, 65 of the
// fighter: the count is the constants block's blk[4] = 5; it indexes the table in blk[3]: five floats a row, the x speed (times his facing), the y speed, the fall
// per frame (-accel), its fall limit and the spin), and a look (LA-Basic 66: randi(4), the next one if it is the last: motions 1..4); wnGameWatchSausage::activate
// puts the food at his node 29 + (2.5, 6.5). Its action 0 (the flight: IC 24000 = 80 frames of life) goes
// on to action 1 (IC 24001 = 30 frames, flickering, no energy) when the life runs out or the floor is met; the wall turns it round with a half of its x speed
// (wnGameWatchSausageStatusUniqProcessMove::execStatus 0x80A5CA60). Random draws: brawlsim.c kRngSites rng.gnw_food / rng.gnw_launch.
#include "brawl_article_int.h"

#include <string.h>

#include "brawl_damage.h"
#include "brawl_env.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_skel.h"

bool brawl_gnw_code(u8 code) { return code == BRAWL_ARTC_GFOOD || code == BRAWL_ARTC_GPROP; }

// ref: ftGameWatchTransactor::activeArticle (0x80A5901C): the offset from his node 29 for his own kind; any other owner (Kirby's copy) node 433 (Kirby's
// LHaveN, bone 33) + (-3, 6). Claim brawl.kirby.copy-gnw-food
static const f32 kFoodNode[2] = { 2.5F, 6.5F }, kFoodNodeKirby[2] = { -3.0F, 6.0F };
#define FOOD_NODE 29
#define FOOD_NODE_KIRBY 33
#define FOOD_RADIUS 2.0F   // the floor test's: the probe's food lands with its centre 2.0 over the floor

static f32 rf(u32 w) { f32 f; memcpy(&f, &w, 4); return f; }

void brawl_gnw_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0)
{
    (void)from;
    BrawlArtExt *x = brawl_art(a);
    BrawlExt *ox = brawl_ext(owner);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    x->visible = 1;
    if (x->code == BRAWL_ARTC_GPROP) {
        // the props have no motion or action of their own until a script gives them one (the probe: state -1), and no place (zeros) but the rescuers
        a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
        a->posture.facing = 0;
        if (x->index == 3) a->posture.facing = owner->posture.facing;   // (the Judge's panel keeps his facing)
        if (x->index == 1) {
            a->posture.pos = a->posture.pos_prev = owner->posture.pos;
            a->posture.facing = 1;   // (the probe: +1 whichever way he faces)
        }
        *motion0 = -1;
        *status0 = -1;
        return;
    }
    // the food
    s32 count = d && d->nblk > 4 ? (s32)d->blk[4] : 5;
    if (count < 1 || count > 16) count = 5;
    s32 cand[16], n = 0;
    for (s32 k = 0; k < count; k++)
        if (k != ox->la_int[64] && k != ox->la_int[65]) cand[n++] = k;
    s32 food = n ? cand[rng_gameplay(w, entity_index(w, owner), "gnw_food", (u32)n)] : 0;
    ox->la_int[65] = ox->la_int[64];
    ox->la_int[64] = food;
    s32 row = (s32)rng_gameplay(w, entity_index(w, owner), "gnw_launch", 4);
    if (ox->la_int[66] == row) row++;
    if (row >= 4) row = 0;
    ox->la_int[66] = row;
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, owner, m);
    Vec3 p = owner->posture.pos;
    bool own = brawl_char(w, owner)->base.kind == 0x12;
    u32 node = own ? FOOD_NODE : FOOD_NODE_KIRBY;
    const f32 *off = own ? kFoodNode : kFoodNodeKirby;
    if (node < nb) p = mat43_apply(&m[node], v3(off[0], off[1], 0.0F));
    a->posture.pos = a->posture.pos_prev = v3(p.x, p.y, p.z);
    a->posture.facing = owner->posture.facing;
    f32 lr = (f32)owner->posture.facing;
    const u32 *t = d ? &d->rec[food * 5] : NULL;
    x->speed[0] = t ? rf(t[0]) * lr : 0.0F;
    x->speed[1] = t ? rf(t[1]) : 0.0F;
    x->accel[1] = t ? -rf(t[2]) : 0.0F;
    x->gspeed = t ? rf(t[3]) : 0.0F;   // the fall limit
    x->rot_x = t ? rf(t[4]) * lr : 0.0F;   // the spin (degrees a frame): presentation
    x->ra_int[0] = food;
    x->ra_int[1] = (s32)w->tick + 1;   // the tick it was made in (+1: 0 is none): brawl_art_detect_fresh
    *motion0 = row == 1 ? 2 : row == 2 ? 3 : row == 3 ? 4 : 1;
    x->ra_int[2] = *motion0;   // (the look, for the draw after the landing's motion 5: brawl_art_draw_info picks the model by it)
    *status0 = 0;
}

// The food's turn about the view axis so far, degrees (render only): the table's spin per frame times the frames it has flown; claim brawl.gnw.food-spin
f32 brawl_gnw_food_spin(const World *w, const Entity *a)
{
    const BrawlArtExt *x = brawl_cart(a);
    if (x->code != BRAWL_ARTC_GFOOD) return 0.0F;
    f32 age = x->status == 0 ? (f32)((s32)w->tick + 1 - x->ra_int[1]) : x->la_float[5];
    return x->rot_x * (age > 0.0F ? age : 0.0F);
}

// Action 1 (the food landed or its flight is over): no energy
void brawl_gnw_status(World *w, Entity *a, s32 status)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_GFOOD || status != 1) return;
    x->la_float[5] = (f32)((s32)w->tick + 1 - x->ra_int[1]);   // (the turns it made in flight: it lies as it landed; render only)
    x->speed[0] = x->speed[1] = 0.0F;
    x->accel[1] = 0.0F;
}

bool brawl_gnw_move(World *w, Entity *a)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_GFOOD) return false;
    if (x->status == 0) {
        x->speed[1] += x->accel[1];
        if (x->speed[1] < -x->gspeed) x->speed[1] = -x->gspeed;
    }
    a->posture.pos.x += x->speed[0];
    a->posture.pos.y += x->speed[1];
    a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
    return true;
}

// The stage test: the floor under it (requirement 0x0C: the flight ends), a wall turns it round (Move's execStatus)
void brawl_gnw_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    x->stage = 0;
    x->ground = 0;
    if (x->status != 0) return;
    Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y }, at;
    s32 line;
    if (env_line_sweep(w, SM_LINE_FLOOR, from, (Vec2){ a->posture.pos.x, a->posture.pos.y - FOOD_RADIUS }, &at, &line)) {
        a->posture.pos.y = at.y + FOOD_RADIUS;
        x->stage = x->ground = 1;
        return;
    }
    if (x->speed[0] != 0.0F &&
        env_line_sweep(w, x->speed[0] < 0.0F ? SM_LINE_LWALL : SM_LINE_RWALL, from,
                       (Vec2){ a->posture.pos.x + (x->speed[0] < 0.0F ? -FOOD_RADIUS : FOOD_RADIUS), a->posture.pos.y }, &at, &line)) {
        a->posture.pos.x = at.x + (x->speed[0] < 0.0F ? FOOD_RADIUS : -FOOD_RADIUS);
        const BrawlArticleDef *d = brawl_art_def(w, a);
        x->speed[0] *= -(d && d->npf ? d->pf[0] : 0.5F);
    }
}

// ref: wnGameWatchSausage::notifyEventCollisionAttackCheck (0x80A5C304): its attack met a fighter (flags 1), a shield (2 / 4): Status.changeStatusRequest(1); it stays
// as the flicker of action 1 (the probe: state 1, life 30, no hitbox, at the place of the hit)
void brawl_gnw_hit(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    x->hit = 0;
    if (x->status != 1) brawl_art_change_status(w, a, 1);
}
