// ult_ft_murabito_art_tree.inc — research/ultimate/status_interpreter.md section 51e: Villager's Timber after the seed: the sprout that takes the watering can's drops, the tree it grows
// into, the chop and the tree's fall, the stump. Included at the end of ult_article_tier1.inc (the Villager's models live there); the dispatch lines are the `wt_kind` ones of w4_*.
//
// What the recordings show (sp_murabito_timber / _downhit, claims ult.murabito.tree-*; the lifted lua: lua2cpp_murabito murabito_sprout / _tree / _sprinkling_water / _stump):
//  - the sprout (259) is made 9.93 ahead of the fighter on the floor (check_offset_x 10 less 0.07), life param_sprout life (840), APPEAR for the motion's 65 frames, then GROW (the "wait" motion),
//    INT_GROW = tree_frame (5) drops to take; a drop that meets it plays motion 0x4fcc43f6f once (it keeps playing, the loop only goes back to "wait" when it ends with no new drop);
//  - the fighter's WATER status makes a drop (262) every water_interval (6) updates: 7 ahead and 3 up, speed 1.8 + random_speed x draw ahead and initial_gravity (0.4) up, gravity 0.1 a tick (the
//    speed shown is the speed the move used), life 16, its box (game_flow) a sphere of 2.9, damage 0, angle 55; it ends at its life or on touching the floor (a circle of 0.1);
//  - the fifth drop's contact (the tick after it is made) ends the sprout and makes the tree (260): 4.6 over the floor (map_collision_tree down), life 600, hp 30, APPEAR (motion "appear", 50 frames,
//    game_appear's boxes on frames 13 .. 39) then STAND (the "stand" motion, no script);
//  - a fighter's hitbox that reaches the tree's capsule (hit_data_tree) takes hp off by its damage and counts a crack on the attacker's side; the stand loop plays "damage" (29 frames) once for it;
//    two cracks on one side topple the tree (FALLEN).

#define WT_GROW(a) ((a)->pkw[0])        // sprout: drops still to take. Tree: cracks from the left
#define WT_CRACK_R(a) ((a)->pkw[1])     // tree: cracks from the right
#define WT_HITFLAG(a) ((a)->pkw[2])     // tree: a hit is to be handled by the next update
#define WT_LASTATK(a) ((a)->pkw[3])     // tree: the attack instance (+ 1) of the last hit it took
#define WT_HP(a) ((a)->pkf[0])          // tree: hit points
#define WT_REACT(a) ((a)->pkw[1])       // sprout: the reaction motion has begun
#define WT_COUNTED(a) ((a)->pkw[0])     // water: its contact with the sprout was counted

#define WT_BASEX(a) ((a)->pkf[1])       // tree: where it stood when it fell
#define WT_BASEY(a) ((a)->pkf[2])
#define WT_COS(a) ((a)->pkf[3])         // tree in BOUND: the trunk's turn (cos, sin of the angle from upright; negative sin when it fell to the left)
#define WT_SIN(a) ((a)->pkf[4])
#define WT_HITNUM(a) ((a)->pkw[4])      // tree: floor contacts so far (1: bound, 2: it lies)
#define WT_LEFT(a) ((a)->pkw[5])        // tree: fell by fallen_l

// the motion lengths the model's clips give (the articles' clips are not all loaded): the sprout's appear, the tree's appear and damage, its disappear motions
enum { WT_SPROUT_APPEAR_FRAMES = 65, WT_TREE_APPEAR_FRAMES = 50, WT_TREE_DAMAGE_FRAMES = 29, WT_TREE_DEAD_FRAMES = 35, WT_TREE_DESTRUCT_FRAMES = 40, WT_TREE_VANISH_FRAMES = 100 };

static bool vfw_kind(s32 k);   // (wave 53b: the weeds and the firework ride these dispatch points, ult_ft_murabito_art_weeds.inc)
static bool vfp_kind(s32 k);   // (PB-W-U-DESYNC4: and the flowerpot and the bowling ball)
static void vfw_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d);
static void vfw_status(World *w, Entity *e, s32 status);
static void vfw_act(World *w, Entity *e);
static void vfw_move(World *w, Entity *e);
static bool wt_kind(s32 k) { return k == ULT_WK_MURABITO_SPROUT || k == ULT_WK_MURABITO_TREE || k == ULT_WK_MURABITO_STUMP || k == ULT_WK_MURABITO_WATER || vfw_kind(k); }
static bool wt_tree(s32 k) { return k == ULT_WK_MURABITO_TREE; }

// The floor line under (x, y) (env_floor_below measures down from y)
static f32 wt_floor(World *w, f32 x, f32 y)
{
    f32 fd = 0.0F;
    if (env_floor_below(w, (Vec2){ x, y }, &fd) >= 0) return y + fd;
    return y;
}

// The stump the fall leaves (WEAPON_MURABITO_TREE_GENERATE_ARTICLE_STUMP, listed from the record of the fall, on the place the tree stood)
static void wt_stump_make(World *w, Entity *tree)
{
    Entity *own = world_entity(w, tree->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER) return;
    Entity *s = ult_article_generate(w, own, 0x100);
    if (!s) return;
    s->posture.pos = s->posture.pos_prev = v3(WT_BASEX(ult_art(tree)), WT_BASEY(ult_art(tree)), 0.0F);
    ult_art(s)->pkw[0] = entity_index(w, tree);
    s->posture.facing = 1;
}

static void wt_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    if (vfw_kind(d->kind)) { vfw_generate(w, owner, e, d); return; }
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    a->pending = 0;
    a->fresh = 1;
    a->visible = 1;
    if (d->kind == ULT_WK_MURABITO_WATER) {
        // ref: lua2cpp_murabito murabito_sprinkling_water FLOW (life param_sprinkling_water life; motion "flow"); param offset_x / offset_y from the fighter, initial_speed + random_speed x draw ahead, initial_gravity up
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ult_vl(w, owner, d->params, "offset_x"), owner->posture.pos.y + ult_vl(w, owner, d->params, "offset_y"), 0.0F);
        // (sv_math::randf on the weapon stream, drawn with or without the oracle: 1.8 + 0.01 x draw, 1.80542 / 1.80568 / 1.80113 for draws 0 .. 2 of sp_murabito_pt_wood_a
        // 472 .. 484; the tree's wood draws follow on the same stream, claim ult.murabito.wood-draw)
        u32 word = 0;
        const f32 r = ult_game_rand(w, ult_h40("weapon"), &word) ? (f32)word * 2.3283064e-10F : 0.5F;
        f32 launch[2] = { 0.0F, 0.0F };
        if (oracle(w, owner, "item.launch", launch, sizeof launch) && launch[0] != 0.0F) {
            a->speed[0] = launch[0];
            a->speed[1] = launch[1];
        } else {
            a->speed[0] = lr * (ult_vl(w, owner, d->params, "initial_speed") + ult_vl(w, owner, d->params, "random_speed") * r);
            a->speed[1] = ult_vl(w, owner, d->params, "initial_gravity");
        }
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        e->art.life = (f32)a->life;
        e->situation = SM_AIR;
        WT_COUNTED(a) = 0;
        set_status(w, e, 0);
    } else if (d->kind == ULT_WK_MURABITO_SPROUT) {
        // ref: param_special_lw check_offset_x (10) less 0.07 (sp_murabito_timber 333: x 26.07 from 36; the downhit's -12.59 from -2.66); the circle of map_collision_sprout rests 0.1506 over the floor line
        f32 x = owner->posture.pos.x + lr * (ult_vl(w, owner, "param_special_lw", "check_offset_x") - 0.07F);
        e->posture.pos = e->posture.pos_prev = v3(x, wt_floor(w, x, owner->posture.pos.y) + 0.16084419F, 0.0F);
        e->posture.facing = 1;
        a->init_life = a->life = (s32)ult_vl(w, owner, "param_sprout", "life");
        e->art.life = (f32)a->life;
        e->situation = SM_GROUND;
        WT_GROW(a) = (s32)ult_vl(w, owner, "param_sprout", "tree_frame");
        WT_REACT(a) = 0;
        set_status(w, e, 0);
    } else if (d->kind == ULT_WK_MURABITO_TREE) {
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        e->posture.facing = 1;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        e->art.life = (f32)a->life;
        WT_HP(a) = ult_vl(w, owner, d->params, "hp");
        e->situation = SM_GROUND;
        set_status(w, e, ULT_WS_TREE_APPEAR);
    } else {
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        e->situation = SM_GROUND;
        set_status(w, e, 0);
    }
}

static void wt_status(World *w, Entity *e, s32 status)
{
    if (vfw_kind(e->art.kind)) { vfw_status(w, e, status); return; }
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_MURABITO_WATER) {
        xart_motion(w, e, "flow", "game_flow");
    } else if (e->art.kind == ULT_WK_MURABITO_SPROUT) {
        a->motion = status == 0 ? H("appear") : status == 1 ? H("disappear") : H("wait");
        a->frame = 0.0F;
    } else if (e->art.kind == ULT_WK_MURABITO_TREE) {
        if (status == ULT_WS_TREE_APPEAR) xart_motion(w, e, "appear", "game_appear");
        else if (status == ULT_WS_TREE_STAND) {
            memset(&e->scripts[0], 0, sizeof e->scripts[0]);
            a->motion = H("stand");
            a->frame = 0.0F;
        } else if (status == ULT_WS_TREE_FALLEN) {
            // ref: murabito_tree FALLEN (init: kinetic WEAPON_KT_MURABITO_TREE_FALL, no ground correction; main: the stump is made, life = param_tree fallen_life, motion fallen_l when FLAG_CRACK_LEFT
            // else fallen_r; claims ult.murabito.tree-fall): the place is the clip's translation of the Tree joint added to where the tree stood
            WT_BASEX(a) = e->posture.pos.x;
            WT_BASEY(a) = e->posture.pos.y;
            WT_HITNUM(a) = 0;
            a->pkw[7] = 0;
            e->situation = SM_AIR;
            WT_LEFT(a) = WT_GROW(a) >= 2;
            a->init_life = a->life = (s32)ult_vl(w, e, "param_tree", "fallen_life");
            e->art.life = (f32)a->life;
            a->speed[0] = a->speed[1] = 0.0F;
            xart_motion(w, e, WT_LEFT(a) ? "fallen_l" : "fallen_r", "game_fallen");
            wt_stump_make(w, e);
        } else if (status == ULT_WS_TREE_DISAPPEAR) {
            memset(&e->scripts[0], 0, sizeof e->scripts[0]);
            a->motion = a->pkw[6] == 0 ? H("dead") : a->pkw[6] == 1 ? H("damage_destruct") : 0xfdaed8515ULL;
            a->frame = 0.0F;
            a->speed[0] = a->speed[1] = 0.0F;
            e->situation = SM_GROUND;
            for (s32 i = 0; i < w->nentities; i++) {   // (DISAPPEAR main: Article.change_status_exist(STUMP, DISAPPEAR))
                Entity *s = &w->entities[i];
                if (s->kind == SM_KIND_ARTICLE && s->art.kind == ULT_WK_MURABITO_STUMP && s->art.spawner == e->art.spawner && !ult_art(s)->ended && ult_art(s)->status == 0) {
                    ult_art(s)->pkw[0] = entity_index(w, e);
                    set_status(w, s, 1);
                }
            }
        }
    } else if (e->art.kind == ULT_WK_MURABITO_STUMP) {
        a->motion = status == 0 ? H("stand") : H("disappear");
        a->frame = 0.0F;
    }
}

// The sprout has taken its last drop: it is gone and the tree grows on its place (the sprout's loop tells its parent, which makes the tree)
static void wt_sprout_grown(World *w, Entity *s)
{
    UltArticle *sa = ult_art(s);
    Entity *own = world_entity(w, s->art.spawner);
    sa->ended = 1;
    if (!own || own->kind != SM_KIND_FIGHTER) return;
    Entity *t = ult_article_generate(w, own, ULT_MURABITO_ARTICLE_TREE);
    if (!t) return;
    f32 x = s->posture.pos.x;
    t->posture.pos = t->posture.pos_prev = v3(x, wt_floor(w, x, s->posture.pos.y) + 0.0102595F - ult_vl(w, own, "map_collision_tree", "down"), 0.0F);
    ult_art(t)->fresh = 0;
}

// A drop meets the sprout (the tick after it is made; the hit callback counts it whatever the sprout is doing, INT_GROW falls): in GROW the loop answers the change with the reaction motion
// (once: it keeps playing), the last drop ends the sprout
static void wt_water_contact(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (WT_COUNTED(a) || w->tick <= a->born) return;
    WT_COUNTED(a) = 1;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *s = &w->entities[i];
        if (s->kind != SM_KIND_ARTICLE || s->art.kind != ULT_WK_MURABITO_SPROUT || s->art.spawner != e->art.spawner || ult_art(s)->ended || ult_art(s)->status == 1 || ult_art(s)->status > 2) continue;   // (a fading sprout, DISAPPEAR 1, takes no water)
        f32 r = ult_vl(w, e, "param_sprout", "radius"), dx = s->posture.pos.x - e->posture.pos.x, dy = s->posture.pos.y - e->posture.pos.y;
        if (dx * dx + dy * dy > r * r) continue;
        UltArticle *sa = ult_art(s);
        WT_GROW(sa)--;
        if (sa->status != 2) return;
        if (WT_GROW(sa) > 0 && !WT_REACT(sa)) {
            WT_REACT(sa) = 1;
            sa->motion = 0x4fcc43f6fULL;
            sa->frame = 0.0F;
        }
        if (WT_GROW(sa) <= 0) wt_sprout_grown(w, s);
        return;
    }
}

static void wt_tree_fall(World *w, Entity *e);

static void wt_act(World *w, Entity *e)
{
    if (vfw_kind(e->art.kind)) { vfw_act(w, e); return; }
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    a->frame += a->rate;
    if (e->art.kind == ULT_WK_MURABITO_WATER) {
        a->life--;
        e->art.life = (f32)a->life;
        script_step(w, e, &e->scripts[0], a->rate, was);
    } else if (e->art.kind == ULT_WK_MURABITO_SPROUT) {
        // ref: murabito_sprout fn_38980 (APPEAR's and GROW's main loops): the life out sends it to DISAPPEAR, which fades it by 1/30 a record (DISAPPEAR main: alpha 1,
        // add -0.033333335) and removes it once the alpha would reach 0 (notify 0x199c462b5d). Before it the sprout stood for the match (the fuzzer's obj_long_lived /
        // obj_stuck 259). Claim ult.murabito.sprout-life
        if (a->status == 1) {
            if (a->frame >= 30.0F) remove_weapon(w, e);
            return;
        }
        a->life--;
        e->art.life = (f32)a->life;
        if (a->life <= 0) { set_status(w, e, 1); return; }
        if (a->status == 0 && a->frame >= (f32)WT_SPROUT_APPEAR_FRAMES) {
            set_status(w, e, 2);
            if (WT_GROW(a) <= 0) wt_sprout_grown(w, e);   // (the drops of its appearing took it all)
        }
    } else if (e->art.kind == ULT_WK_MURABITO_STUMP) {
        const Entity *t = a->pkw[0] >= 0 && a->pkw[0] < w->nentities ? &w->entities[a->pkw[0]] : NULL;   // (it goes with its tree)
        if (!t || t->kind != SM_KIND_ARTICLE || t->art.kind != ULT_WK_MURABITO_TREE || ult_cart(t)->ended) remove_weapon(w, e);
    } else if (wt_tree(e->art.kind)) {
        if (a->status != ULT_WS_TREE_DISAPPEAR) a->life--;
        e->art.life = (f32)a->life;
        if (a->status == ULT_WS_TREE_APPEAR || a->status == ULT_WS_TREE_STAND) {
            // ref: fn_47b80 (the life out is "dead", hit points out "damage_destruct") then fn_47e20 (the crack, the fall)
            if (a->life <= 0 || WT_HP(a) <= 0.0F) {
                a->pkw[6] = a->life <= 0 ? 0 : 1;
                set_status(w, e, ULT_WS_TREE_DISAPPEAR);
                return;
            }
        }
        if (a->status == ULT_WS_TREE_APPEAR) {
            WT_HITFLAG(a) = 0;   // (fn_47e20(false) clears the crack flag and keeps the counts; the "damage" motion is the stand loop's)
            script_step(w, e, &e->scripts[0], a->rate, was);
            if (a->frame >= (f32)WT_TREE_APPEAR_FRAMES) set_status(w, e, ULT_WS_TREE_STAND);
        } else if (a->status == ULT_WS_TREE_STAND) {
            bool in_damage = a->motion == H("damage");
            bool hit = WT_HITFLAG(a) != 0;
            WT_HITFLAG(a) = 0;
            if (hit && (WT_GROW(a) >= 2 || WT_CRACK_R(a) >= 2)) {   // (two cracks from one side topple it; the "damage" motion is skipped)
                set_status(w, e, ULT_WS_TREE_FALLEN);
                return;
            }
            if (in_damage && a->frame >= (f32)WT_TREE_DAMAGE_FRAMES) {
                a->motion = H("stand");
                a->frame = 0.0F;
            }
            if (hit && !in_damage) {
                a->motion = H("damage");
                a->frame = 0.0F;
            }
        } else if (a->status == ULT_WS_TREE_FALLEN) {
            script_step(w, e, &e->scripts[0], a->rate, was);
        } else if (a->status == ULT_WS_TREE_DISAPPEAR) {
            e->situation = SM_AIR;   // (the record of the change shows the floor, the ones after do not)
            s32 len = a->pkw[6] == 2 ? WT_TREE_DEAD_FRAMES : a->pkw[6] == 1 ? WT_TREE_DESTRUCT_FRAMES : a->pkw[7] ? WT_TREE_VANISH_FRAMES : 60;
            if (a->pkw[6] == 0 && !a->pkw[7] && a->frame >= 60.0F) {   // (game_dead: FLAG_DEAD at frame 60, then the "disappear" motion)
                a->pkw[7] = 1;
                a->motion = H("disappear");
                a->frame = 0.0F;
            } else if (a->frame >= (f32)len && (a->pkw[6] != 0 || a->pkw[7])) {
                remove_weapon(w, e);
                for (s32 i = 0; i < w->nentities; i++) {   // (the stump goes with it, whichever slot it has)
                    Entity *s = &w->entities[i];
                    if (s->kind == SM_KIND_ARTICLE && s->art.kind == ULT_WK_MURABITO_STUMP && ult_art(s)->pkw[0] == entity_index(w, e) && !ult_art(s)->ended) remove_weapon(w, s);
                }
            }
        }
    }
}

static void wt_move(World *w, Entity *e)
{
    if (vfw_kind(e->art.kind)) { vfw_move(w, e); return; }
    UltArticle *a = ult_art(e);
    if (wt_tree(e->art.kind)) {
        if (a->status == ULT_WS_TREE_FALLEN) wt_tree_fall(w, e);
        return;
    }
    if (e->art.kind != ULT_WK_MURABITO_WATER) return;
    // ref: param_sprinkling_water gravity / limit_gravity: the speed falls by the gravity, then the step is taken
    a->speed[1] -= ult_vl(w, e, "param_sprinkling_water", "gravity");
    f32 lim = -ult_vl(w, e, "param_sprinkling_water", "limit_gravity");
    if (a->speed[1] < lim) a->speed[1] = lim;
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    // the circle of map_collision_sprinkling_water (radius 0.1) touching the floor ends it
    if (e->posture.pos.y - ult_vl(w, e, "map_collision_sprinkling_water", "radius") <= wt_floor(w, e->posture.pos.x, e->posture.pos_prev.y) + 0.0102595F) a->touched = 1;
}

// The fall (claims ult.murabito.tree-fall, tree-bound): FALLEN plays fallen_l / fallen_r and the tree's place is its clip's translation of the Tree joint (z of the clip along x, y up) added
// to where it stood. Its trunk touches the floor where the point (check_ground_offset_y along the trunk, check_ground_offset_x toward the fall) reaches it: that tick the place goes
// back half the step and the tree bounds (WEAPON_KT_MURABITO_TREE_BOUND: bound_speed_mul of the step, y reversed; gravity bound_gravity a tick; the trunk keeps turning bound_rot_speed
// degrees a tick; life 120, motion "bound"); the second touch ends it (DISAPPEAR, the "dead" end motion, no more speed).
static bool wt_tree_touch(World *w, Entity *e, f32 c, f32 s)
{
    f32 oy = ult_vl(w, e, "param_tree", "check_ground_offset_y"), ox = ult_vl(w, e, "param_tree", "check_ground_offset_x");
    f32 as = s < 0.0F ? -s : s;
    f32 px = e->posture.pos.x - s * oy, py = e->posture.pos.y + c * oy - as * ox;
    return py <= wt_floor(w, px, e->posture.pos.y) + 0.0102595F;
}

static void wt_tree_fall(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (WT_HITNUM(a) == 0) {
        f32 t[12] = { 0 };
        if (!ult_wpath_get(ult_char(w, e), H("tree"), H("tree"), a->motion, a->frame, t)) return;
        f32 nx = WT_BASEX(a) + t[2], ny = WT_BASEY(a) + t[1];
        f32 sx = nx - e->posture.pos.x, sy = ny - e->posture.pos.y;
        e->posture.pos.x = nx;
        e->posture.pos.y = ny;
        a->speed[0] = sx;
        a->speed[1] = sy;
        if (wt_tree_touch(w, e, t[7], t[8])) {
            e->posture.pos.x -= 0.5F * sx;
            e->posture.pos.y -= 0.5F * sy;
            f32 m = ult_vl(w, e, "param_tree", "bound_speed_mul");
            a->speed[0] = m * sx;
            a->speed[1] = -m * sy;
            WT_COS(a) = t[7];
            WT_SIN(a) = t[8];
            WT_HITNUM(a) = 1;
            a->init_life = a->life = 120;
            e->art.life = (f32)a->life;
            xart_motion(w, e, "bound", "game_bound");
            wd_tree_bound(w, e);   // (the wood the bound leaves: ult_article_throwaway.inc, claim ult.murabito.wood-draw)
        }
    } else {
        wd_tree_tick(w, e);   // (the next pieces, item_interval frames apart)
        a->speed[1] -= ult_vl(w, e, "param_tree", "bound_gravity");
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        f32 sn, cs, c = WT_COS(a), s = WT_SIN(a);
        ult_sincos(ult_vl(w, e, "param_tree", "bound_rot_speed") * (ULT_PI / 180.0F), &sn, &cs);
        if (s < 0.0F) sn = -sn;
        WT_COS(a) = c * cs - s * sn;
        WT_SIN(a) = s * cs + c * sn;
        if (wt_tree_touch(w, e, WT_COS(a), WT_SIN(a))) {
            WT_HITNUM(a) = 2;
            a->speed[0] = a->speed[1] = 0.0F;
            a->life = a->init_life = 0;
            e->art.life = 0.0F;
            a->pkw[6] = 2;
            set_status(w, e, ULT_WS_TREE_DISAPPEAR);
        }
    }
    // ref: the FALLEN loop clears the attacks once the tree's speed is at most attack_clear_speed (0.3) after a bound (claim ult.murabito.tree-bound)
    if (WT_HITNUM(a) >= 1 && !a->pkw[7] && a->status == ULT_WS_TREE_FALLEN && sm_sqrtf(a->speed[0] * a->speed[0] + a->speed[1] * a->speed[1]) <= ult_vl(w, e, "param_tree", "attack_clear_speed")) {
        a->pkw[7] = 1;
        hitbox_clear_all(&e->hit);
    }
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
}

static void wt_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_MURABITO_WATER) {
        wt_water_contact(w, e);
        if (a->touched || a->life <= 0) remove_weapon(w, e);
    }
}

// The falling tree stops for the hit as a weapon does (the victim's stop less one) and runs on through it
static void wt_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if ((!wt_tree(e->art.kind) || a->status != ULT_WS_TREE_FALLEN) && !vfp_kind(e->art.kind)) return;   // (the flowerpot and the bowling ball stop for their hits too: fx sweep murabito dash 931 .. 936)
    if (e->art.outcome & SM_AOUT_SHIELD) return;
    s32 lag = 0;
    if (a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER && w->entities[a->hit_victim].game == SM_GAME_ULTIMATE) {
        const UltDamageLog *l = &ult_cext(&w->entities[a->hit_victim])->dlog;
        if (l->attacker == (s8)entity_index(w, e) && l->hitstop > 0) lag = l->hitstop - 1;
    }
    a->hitlag = lag;
}


// A fighter's box meets the tree: its capsule (hit_data_tree: node top, (0, 1) to (0, 7), size 4)
bool ult_article_strike_seg(const World *w, const Entity *art, Vec3 *p0, Vec3 *p1)
{
    if (art->kind == SM_KIND_ARTICLE && art->game == SM_GAME_ULTIMATE && art->art.kind == ULT_WK_PIKMIN) { olm_strike_seg(art, p0, p1); (void)w; return true; }   // (a clinging Pikmin's capsule: PT1219 round 4)
    if (art->kind == SM_KIND_ARTICLE && art->art.kind == ULT_WK_DH_GUNMAN) {   // (the Wild Gunman: hit_data_gunman, 2.5 .. 13 up the node)
        *p0 = v3(art->posture.pos.x, art->posture.pos.y + 2.5F, art->posture.pos.z);
        *p1 = v3(art->posture.pos.x, art->posture.pos.y + 13.0F, art->posture.pos.z);
        (void)w;
        return true;
    }
    if (art->kind == SM_KIND_ARTICLE && art->game == SM_GAME_ULTIMATE && art->art.kind == ULT_WK_KOOPAJR_MECHAKOOPA) {   // (Bowser Jr.'s Mechakoopa: hit_data_mechakoopa, (0, 3, 0) of top)
        *p0 = *p1 = v3(art->posture.pos.x, art->posture.pos.y + 3.0F, art->posture.pos.z);
        (void)w;
        return true;
    }
    if (art->kind != SM_KIND_ARTICLE || !wt_tree(art->art.kind)) return false;
    *p0 = v3(art->posture.pos.x, art->posture.pos.y + 1.0F, art->posture.pos.z);
    *p1 = v3(art->posture.pos.x, art->posture.pos.y + 7.0F, art->posture.pos.z);
    (void)w;
    return true;
}

bool ult_article_tree_turn(const World *w, const Entity *e, f32 frame, f32 *c, f32 *s)
{
    if (e->kind != SM_KIND_ARTICLE || !wt_tree(e->art.kind)) return false;
    const UltArticle *a = ult_cart(e);
    if (a->status != ULT_WS_TREE_FALLEN && !(a->status == ULT_WS_TREE_DISAPPEAR && a->pkw[6] == 2)) return false;
    if (WT_HITNUM(a) >= 1) {
        *c = WT_COS(a);
        *s = WT_SIN(a);
        return true;
    }
    f32 t[12] = { 0 };
    if (!ult_wpath_get(ult_char(w, e), H("tree"), H("tree"), a->motion, frame, t)) return false;
    *c = t[7];
    *s = t[8];
    return true;
}

static bool wt_tree_strikable(const World *w, const Entity *art, f32 *r)
{
    const UltArticle *a = ult_cart(art);
    if (a->ended || a->pending || a->fresh || (a->status != ULT_WS_TREE_STAND && a->status != ULT_WS_TREE_APPEAR)) return false;
    *r = 4.0F;   // hit_data_tree size
    (void)w;
    return true;
}

static bool wt_tree_struck(World *w, Entity *art, Entity *atk, u32 hbi)
{
    UltArticle *a = ult_art(art);
    const Hitbox *hb = &atk->hit.hb[hbi];
    s32 inst = (s32)(ult_cext(atk)->attack_instance * 4096u + (ult_cext(atk)->status_serial & 4095u)) + 1;   // (one hit of an attack: its identity is the attack count and the status run, as a weapon's use)
    if (WT_LASTATK(a) == inst) return false;   // one hit of an attack
    WT_LASTATK(a) = inst;
    WT_HP(a) -= hb->damage;
    if (atk->posture.pos.x >= art->posture.pos.x) WT_CRACK_R(a)++;
    else WT_GROW(a)++;
    WT_HITFLAG(a) = 1;
    {   // the chop's own news to its fighter (the hit callback sets STATUS_SPECIAL_LW_DEFOREST_FLAG_HIT: DEFOREST goes on to DEFOREST_HIT; claim ult.murabito.deforest-hit)
        bool ok = false;
        u32 id = ult_lua_cval("FIGHTER_MURABITO_STATUS_SPECIAL_LW_DEFOREST_FLAG_HIT", &ok);
        if (ok) (void)ult_wk_set_flag(ult_ext(atk), id, true);
    }
    // the attacker stops for the hit as for any hit of that damage
    UltExt *x = ult_ext(atk);
    s32 n = ult_hitstop_frames(w, atk, ult_stale_damage(w, atk, hb, false), hb->hitlag_mul);   // (the staled damage: a later chop after the tree's hit on Fox stops 13, sp_murabito_chopfox 891)
    if (n - 1 > x->stop_hit) {
        x->stop_hit = n - 1;
        x->stop_hit_total = n - 1;
        x->stop_frame0 = x->frame;
        x->stop_age = 0;
    }
    x->jostle_ignore = (s32)ult_cp(w, atk, "hit_stop_invalid_jostle_frame");
    return true;
}

// The tree's boxes ride its model's root joint (the clip's translation, claim ult.murabito.tree-root); a capsule's second end goes in pos_prev (the log's pos2)
static void wt_place(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->ended || a->pending) return;
    f32 t[12] = { 0 };
    (void)ult_wpath_get(ult_char(w, e), H("tree"), H("tree"), a->motion, a->frame, t);
    if (a->status == ULT_WS_TREE_FALLEN) {   // (the place carries the translation; the matrix rows stay)
        t[0] = t[1] = t[2] = 0.0F;
        f32 raw[12] = { 0 };
        (void)ult_wpath_get(ult_char(w, e), H("tree"), H("tree"), a->motion, a->frame, raw);
        t[7] = raw[7];
        t[8] = raw[8];
    }
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) continue;
        Vec3 p = v3(e->posture.pos.x + hb->offset.x, e->posture.pos.y + t[1] + hb->offset.y, e->posture.pos.z + hb->offset.z);
        if (a->status == ULT_WS_TREE_FALLEN) {   // (the offsets turn with the trunk: y along it, z across; the clip's matrix, then the bound's own angle)
            f32 c = WT_HITNUM(a) ? WT_COS(a) : t[7], sn = WT_HITNUM(a) ? WT_SIN(a) : t[8];
            p = v3(e->posture.pos.x + hb->offset.x, e->posture.pos.y + c * hb->offset.y + sn * hb->offset.z, e->posture.pos.z + 0.0F);
            p.x = e->posture.pos.x - sn * hb->offset.y + c * hb->offset.z;
            p.z = e->posture.pos.z + hb->offset.x;
        }
        if (hb->shape == SM_SHAPE_CAPSULE) {
            hb->pos = p;
            hb->pos_prev = v3(e->posture.pos.x + hb->offset2.x, e->posture.pos.y + t[1] + hb->offset2.y, e->posture.pos.z + hb->offset2.z);
            hb->state = hb->state == SM_HB_NEW ? SM_HB_FIRST : SM_HB_SWEPT;
        } else if (hb->state == SM_HB_NEW || (i == 0 && a->status == ULT_WS_TREE_APPEAR && hb->radius != a->pkf[5])) {   // (the box the script replaces at frame 19 starts there: its log has no sweep)
            hb->pos = hb->pos_prev = p;
            hb->state = SM_HB_FIRST;
        } else {
            hb->pos_prev = hb->pos;
            hb->pos = p;
            hb->state = SM_HB_SWEPT;
        }
        if (i == 0) a->pkf[5] = hb->radius;
    }
    // the falling tree's hits come a record after the geometry, as the Hydro Pump's (sp_murabito_chopfox 660: the box overlaps Fox at 659): the hit test sees the boxes as the record before showed
    // them (ult_article_late brings the present ones back); claim ult.murabito.tree-hit-lag
    if (a->status == ULT_WS_TREE_FALLEN) {
        for (u32 i = 0; i < 3; i++) {
            Hitbox *hb = &e->hit.hb[i];
            if (hb->state == SM_HB_OFF) { a->path_hist[39][0] = 0.0F; continue; }
            Vec3 cur = hb->pos, curp = hb->pos_prev;
            if (a->path_hist[39][0] != 0.0F && hb->state != SM_HB_FIRST) {
                hb->pos = v3(a->path_hist[i][0], a->path_hist[i][1], cur.z);
                hb->pos_prev = v3(a->path_hist[3 + i][0], a->path_hist[3 + i][1], curp.z);
                a->bl_save[i][0] = cur, a->bl_save[i][1] = curp;
                a->bl_back |= 1u << i;
            }
            a->path_hist[i][0] = cur.x, a->path_hist[i][1] = cur.y;
            a->path_hist[3 + i][0] = curp.x, a->path_hist[3 + i][1] = curp.y;
            a->path_hist[39][0] = 1.0F;
        }
    }
}
