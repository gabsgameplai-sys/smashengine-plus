// brawl_art_food.c — food (itKind 64, ItmTabemono: the picture items of the item pool, 29 variations), on the article framework of brawl_article.c.
// Claims brawl.item.food*.
//
// A food is a BaseItem whose behaviour is data: item/ItmParam.pac's record of kind 64 (gravity f[7] 0.1, fall limit f[8] 1.4, its centre f[19] -0.5 over the floor
// it rests on, the trait word i[3] 0x20A0: 0x2000 eaten, 0x80 heals) and ItmCommonParam.pac's ItmTabemonoParam (subParam: one heal amount per variation, read
// as itExtendParamAccesser floats 7200 + variation by itValueAccesser::getConstantFloatCore 3501). It falls (state 3, motion 2) and lies where it lands (state 4,
// motion 6). A fighter that takes it up eats it: Item_Pickup_Light's script asks the pickable item's trait for 0x2000 (requirement 0x23) and plays LightEat
// (249; LightWalkEat 250 when moving), whose 1F 00 Pickup Item puts it in his hand (state 2, motion 1) and whose 1F 03 Consume Item, three frames later,
// eats it (Fighter::notifyUseItem: the heal, its body flash and sparkle, two sounds) and removes it.
//
// The item belongs to no fighter in the game. Here it is an article of the fighter that made it (its def is the one with weapon kind 1064 in his list: Mr. Game &
// Watch's Judge 7, brawl_ft_gamewatch.c); taken up, it is its eater's (article_hand_over). The match's own item spawner is not ported, so Judge 7 is its only source.
#include "brawl_article_int.h"

#include <string.h>

#include "brawl_env.h"
#include "brawl_fighter.h"
#include "brawl_fxevent.h"
#include "brawl_skel.h"
#include "brawl_sound.h"

#define FD_KIND 64        // itKind
#define FD_WN 1064        // the probe's 1000 + itKind
#define FD_HELD 2
#define FD_FALL 3
#define FD_REST 4
#define FDM_HELD 1
#define FDM_FALL 2
#define FDM_REST 6
#define FD_END 6          // its life out: the vanish (state 6, motion 5) for the frame it goes
#define FDM_END 5
#define FD_LIFE 1400      // its life on the floor (the probe sp_items_food_life; claim brawl.item.life)
#define FD_VARIATIONS 29

// The heal of each variation (ItmTabemonoParam's subParam floats: itExtendParamAccesser::getParamFloat 7200 + variation; claim brawl.item.food-heal)
static const f32 kFoodHeal[FD_VARIATIONS] = { 4, 1, 3, 7, 5, 9, 7, 2, 6, 6, 6, 6, 11, 7, 10, 2, 3, 4, 5, 11, 7, 5, 3, 7, 12, 11, 10, 4, 5 };

static void food_enter(World *w, Entity *a, s32 st, s32 mot)
{
    brawl_art_change_status(w, a, st);
    brawl_art_change_motion(w, a, mot);
    brawl_art(a)->frame = 0.0F;
}

// The owner's article index that is food, -1 when his list has none
static s32 food_def(const World *w, const Entity *owner)
{
    const BrawlChar *c = brawl_char(w, owner);
    for (u32 i = 0; c && i < c->narticles; i++)
        if (c->art[i].wn_kind == FD_WN) return (s32)i;
    return -1;
}

void brawl_food_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0)
{
    (void)w, (void)owner;
    BrawlArtExt *x = brawl_art(a);
    x->speed[0] = x->speed[1] = 0.0F;
    x->ground = 0;
    *motion0 = FDM_FALL;
    *status0 = FD_FALL;
}

// itManager::createItem(pos, 64, variation, ..., lr): a food falling from `pos`
Entity *brawl_food_make(World *w, Entity *owner, Vec3 pos, s32 variation, s8 lr)
{
    s32 k = food_def(w, owner);
    if (k < 0) return NULL;
    Entity *a = brawl_art_make(w, owner, (u32)k, NULL);
    if (!a) return NULL;
    BrawlArtExt *x = brawl_art(a);
    a->posture.pos = a->posture.pos_prev = pos;
    a->posture.facing = lr < 0 ? -1 : 1;
    x->la_int[0] = variation >= 0 && variation < FD_VARIATIONS ? variation : 0;   // (its variation: the picture and the heal)
    x->la_int[18] = FD_LIFE;   // (LA-Basic 18: its life, counted while it lies on the floor)
    x->frame = 0.0F;
    x->fresh = 0;   // (made in the hit phase, after the articles' steps of this tick: it falls from the next, as the probe's)
    return a;
}

s32 brawl_food_variation(const Entity *a) { return brawl_cart(a)->la_int[0]; }

// Whether it can be taken up now (lying, or still falling: soItemSearchImpl finds any item that is not held)
s32 brawl_food_lying_kind(const Entity *a)
{
    const BrawlArtExt *x = brawl_cart(a);
    return x->code == BRAWL_ARTC_FOOD && !x->remove && x->status == FD_REST ? FD_KIND : -1;
}

bool brawl_food_pickable(const Entity *a)
{
    const BrawlArtExt *x = brawl_cart(a);
    return x->code == BRAWL_ARTC_FOOD && !x->remove && (x->status == FD_FALL || x->status == FD_REST);
}

// Its trait word (ItmParam i[3]: 0x2000 eaten on pick-up, 0x80 heals)
u32 brawl_food_trait(const World *w) { return (u32)brawl_itm_i(w, FD_KIND, BII_TRAIT, 0x20A0); }

// ref: itKineticModuleImpl (gravity energy): falling at f[7] a frame, at most f[8]
bool brawl_food_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_FOOD) return false;
    if (x->status == FD_END) {   // (its vanish showed for a frame: it goes)
        brawl_art_remove(w, a);
        return true;
    }
    if (x->status == FD_FALL && x->la_int[19] == 1) {   // (pushed off its floor's edge in this tick: it falls from the next)
        x->la_int[19] = 2;
    } else if (x->status == FD_FALL) {
        x->speed[1] -= brawl_itm_f(w, FD_KIND, BIF_GRAVITY, 0.1F);
        f32 lim = brawl_itm_f(w, FD_KIND, BIF_FALL, 1.4F);
        if (x->speed[1] < -lim) x->speed[1] = -lim;
        a->posture.pos.x += x->speed[0];
        a->posture.pos.y += x->speed[1];
        a->posture.pos.z = x->la_int[19] ? x->j_z : 0.0F;   // (the depth of the node it was made at goes with its first move: the probe's 0.143, then 0; off a floor's edge the jostle's)
    }
    a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
    return true;
}

// The floor under it: it lies with its centre f[19] over the floor (the probe: 0.15 on Final Destination's 0.65, the frame its centre would pass under it)
void brawl_food_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    x->stage = 0;
    if (x->status == FD_REST) {
        // ref: BaseItem::updateLifeTime (0x80994F0C): its life counts down every frame it lies on the floor, the frame it landed in too; at 0 its vanish (state 6, motion
        // 5: EraseSmoke, sound 8111) shows for that frame and it goes (the probe sp_items_food_life: lying from row 434, state 6 in row 1833, then none; claim
        // brawl.item.life)
        if (--x->la_int[18] <= 0) {
            brawl_art_effect(w, a, 34u, -1, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);
            brawl_sound_play(w, a, BSND_ITEM_VANISH);
            x->ground = 0;
            a->situation = SM_AIR;
            food_enter(w, a, FD_END, FDM_END);
        }
        return;
    }
    if (x->status != FD_FALL || x->speed[1] > 0.0F) return;
    f32 rest = brawl_itm_f(w, FD_KIND, BIF_REST_Y, -0.5F);
    Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y - rest }, at;
    s32 line;
    if (env_line_sweep(w, SM_LINE_FLOOR, from, (Vec2){ a->posture.pos.x, a->posture.pos.y - rest }, &at, &line)) {
        a->posture.pos.y = brawl_item_floor_y(w, line, at, a->posture.pos.x) + rest;
        a->posture.pos.z = 0.0F;
        x->speed[0] = x->speed[1] = 0.0F;
        x->stage = x->ground = 1;
        x->la_int[19] = 0;
        x->la_int[18]--;   // (its life counts the frame it lands in)
        a->situation = SM_GROUND;
        food_enter(w, a, FD_REST, FDM_REST);
    }
}

// Pushed off its floor's edge by the item jostle (brawl_art_items.c brawl_item_lying_push): it falls from rest from the next tick, as the banana does (claim
// brawl.item.lying-fall; not recorded for this item). LA-Basic 19: 1 the tick it went off, 2 the fall after (its depth then follows the jostle's)
f32 brawl_food_rest(const World *w) { return brawl_itm_f(w, FD_KIND, BIF_REST_Y, -0.5F); }

void brawl_food_fall(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    x->speed[0] = x->speed[1] = 0.0F;
    x->ground = 0;
    a->situation = SM_AIR;
    a->posture.pos_prev = a->posture.pos;
    food_enter(w, a, FD_FALL, FDM_FALL);
    x->la_int[19] = 1;
}

// 1F 00 Pickup Item (LightEat's frame 2): the food `a` is in his hand. The game shows the ItemGet effect on his hand (Fighter::notifyHaveItem) but plays no take-up
// sound for it (the probe's sp_gnw_judge_apple)
void brawl_food_take(World *w, Entity *e, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    article_hand_over(w, a, e);
    x->la_int[2] = 1;   // (taken in this tick: it stays where it lay until the next, as the probe's)
    x->speed[0] = x->speed[1] = 0.0F;
    x->ground = 0;
    a->situation = SM_AIR;
    food_enter(w, a, FD_HELD, FDM_HELD);
    x->rate = 1.0F;
}

static Entity *food_held(World *w, const Entity *e)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (brawl_is_article(a) && brawl_cart(a)->code == BRAWL_ARTC_FOOD && !brawl_cart(a)->remove && brawl_cart(a)->status == FD_HELD && article_owner(w, a) == e) return a;
    }
    return NULL;
}

// ItemManage.getHaveItemInfo: a food in his hand (only for the frames between the pick-up and the eating)
bool brawl_food_held(World *w, const Entity *e, s32 *kind, s32 *wait_kind, u32 *trait)
{
    if (!food_held(w, e)) return false;
    *kind = FD_KIND;
    *wait_kind = 0;
    *trait = brawl_food_trait(w);
    return true;
}

// 1F 03 Consume Item (LightEat's frame 5): Fighter::notifyUseItem for kind 64. The heal (0x80 in the trait): Damage.heal(-h) with h the variation's
// (ftOwner::getTabemonoHealAdd, the rules' bonus, is 0 here), the heal sound 18, common script 31 (the body flash) and ef_common 54 (PtcCommonRecovery)
// following his node 0 at scale IC 3049; the eating (0x2000) plays the item's sound 101 (itValueAccesser int 23506; the probe's apple). The food goes.
// ref: Fighter::notifyUseItem (0x808456D8); claim brawl.item.food-eat
bool brawl_food_consume(World *w, Entity *e)
{
    Entity *a = food_held(w, e);
    if (!a) return false;
    s32 v = brawl_food_variation(a);
    f32 h = kFoodHeal[v >= 0 && v < FD_VARIATIONS ? v : 0];
    e->fighter.percent -= h;
    if (e->fighter.percent < 0.0F) e->fighter.percent = 0.0F;
    brawl_sound_play(w, e, 18);
    brawl_gfx_common_flash(w, e, 31);
    brawl_gfx_follow(w, e, 54u, 0, v3(0.0F, 0.0F, 0.0F), brawl_ic_basic_f(w, e, 3049));
    brawl_sound_play(w, e, 101);
    brawl_art_remove(w, a);
    return true;
}

// After this update's pose (brawl_art_late): a held food rides his RHaveN, from the tick after the pick-up
void brawl_food_late(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_FOOD || x->status != FD_HELD) return;
    if (x->la_int[2]) {
        x->la_int[2] = 0;
        return;
    }
    Entity *o = article_owner(w, a);
    if (!o) return;
    Mat43 m[SM_MAX_BONES];
    s32 hn = brawl_have_node(w, o, brawl_skel_pose(w, o, m));
    if (hn >= 0) a->posture.pos = v3(m[hn].m[3][0], m[hn].m[3][1], m[hn].m[3][2]);
}

// Its material frame: the variation is the frame of the model's PAT0 (ItmTabemono.00 .. .28; render only)
f32 brawl_food_material_frame(const Entity *a) { return (f32)brawl_cart(a)->la_int[0]; }
