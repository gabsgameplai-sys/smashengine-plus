// ult_ft_pikachu_art.inc — Pikachu's / Pichu's Thunder (research/ultimate/status_interpreter.md section 42d). Included by ult_article.c after ult_ft_gekkouga_art.inc.
//
// Read off sp_pikachu_ground / _thunder_hit / _thunder_air / _thunder_near and sp_pichu_thunder_hit (claims ult.pikachu.thunder-open, ult.pikachu.thunder-articles):
//  - the cloud (WEAPON_KIND_PIKACHU_CLOUD, made by SPECIAL_LW's game script, article 3) is listed from the record of the generate at the caster's x and 105 (Pichu 100) over his y, motion
//    frame 0, +1 a record, gone after 98 records; it makes the bolts itself: the first at its motion frame 11 (Pichu 7), the second 8 (7) frames on (ult_ft_pikachu.c has the same numbers);
//  - a bolt (KAMINARI) is listed in the cloud's record that makes it, one fall (param_kaminari speed_: 4, Pichu 4.9) below the cloud, frame 0, falls a speed a record and counts one frame a
//    record; its script's boxes (6 / 8 damage) come from the game script of its motion;
//  - on the floor (the rhombus rests REST over it) it stays 10 records (Pichu 9) and is gone. The resting height wobbles by up to 1.6 over those records in a curve that is the same for two
//    bolts at the same world tick (sp_pikachu_ground 656 .. 673) and not otherwise understood: the sim keeps the first resting height (a recorded specification).
// A hit does not end it. The strike on the caster (the bolt reaching Pikachu) is ult_ft_pikachu.c's.
// the resting height over the floor, by records since the FIRST bolt of the cast touched it (the curve is the cast's, not the bolt's: the second bolt lands at k = 8 in sp_pikachu_ground 664 and
// sp_pikachu_thunder_air 374, and shows 9.033 there; equal to 1e-3 in both); [0] is the lowest the first touch can show
static const f32 kThunderRest[18] = { 8.5067F, 8.0509F, 7.6687F, 7.4137F, 7.3397F, 7.5697F, 8.0907F, 8.6587F, 9.0227F, 9.2557F, 9.3657F, 9.4187F, 9.3857F, 9.2887F, 9.1917F, 9.1567F, 9.1737F, 9.1087F };

static f32 thu_cloud_h(const Entity *e) { return (e->art.kind == ULT_WK_PICHU_CLOUD) ? 100.0F : 105.0F; }
static f32 thu_first(const Entity *e) { return (e->art.kind == ULT_WK_PICHU_CLOUD) ? 7.0F : 11.0F; }
static f32 thu_interval(const Entity *e) { return (e->art.kind == ULT_WK_PICHU_CLOUD) ? 7.0F : 8.0F; }

static void thu_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    (void)d;
    e->posture.facing = owner->posture.facing;
    a->pending = 0;
    a->fresh = 0;
    a->born = w->tick;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->pkw[0] = 0;
    a->pkw[1] = 0;
    if (e->art.kind == ULT_WK_PICHU_CLOUD || e->art.kind == ULT_WK_PICHU_KAMINARI) {   // (Pichu's are listed among the effect-only weapons too: sp_pichu_thunder_bf 342, ids 1002, 1003 ..)
        ult_world(w)->items_spawned--;
        e->art.id = PRP_ID0 + ult_world(w)->cosm_spawned++;
    }
    if (tdu_kind(e->art.kind)) {
        a->init_life = a->life = 0;
        if (e->art.kind == ULT_WK_PICHU_UPDUMMY) {   // (the probe counts Pichu's among the effect-only weapons, apart from the numbered ones: sp_pichu_up_hit 339, id 1001)
            ult_world(w)->items_spawned--;
            e->art.id = PRP_ID0 + ult_world(w)->cosm_spawned++;
        }
    } else if (tcl_kind(e->art.kind)) {
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x, owner->posture.pos.y + thu_cloud_h(e), owner->posture.pos.z);
        a->init_life = a->life = 0;
        a->pkw[2] = 98;   // (the records it lasts; the probe's lifetime reads 0)
        e->art.life = 0.0F;
        e->situation = SM_GROUND;   // (its first record shows the ground flag, the next ones the air)
    } else {
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        a->init_life = a->life = 0;
        a->speed[0] = 0.0F;
        a->speed[1] = ult_vl(w, owner, "param_kaminari", "speed_");   // (negative in the params)
        e->kin.ch[KIN_SELF] = v3(0.0F, a->speed[1], 0.0F);
        e->art.life = 0.0F;
    }
    if (tdu_kind(e->art.kind)) {
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        a->frame = 0.0F;
        e->art.life = 0.0F;
    }
    set_status(w, e, 0);
}

static void thu_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    (void)status;
    if (tcl_kind(e->art.kind) || tdu_kind(e->art.kind)) {
        a->frame = 0.0F;
        return;
    }
    xart_motion(w, e, "regular", "game_regular");
}

// the cloud counts its frames and drops the bolts (made at its place, one fall below it)
static void thu_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    if (a->born == w->tick) return;   // (listed as made in the record of its generate)
    if (tdu_kind(e->art.kind)) return;
    if (tcl_kind(e->art.kind)) {
        e->situation = SM_AIR;
        a->frame += a->rate;
        a->pkw[2]--;
        Entity *own = world_entity(w, e->art.spawner);
        f32 f = a->frame;
        for (s32 k = 0; k < 2 && own; k++) {
            if (f == thu_first(e) + (f32)k * thu_interval(e)) {
                Entity *b = ult_article_generate(w, own, ULT_THUNDER_ARTICLE_KAMINARI);
                if (b) {
                    UltArticle *ba = ult_art(b);
                    (void)ba;
                    b->posture.pos = b->posture.pos_prev = e->posture.pos;   // (its first move, in this tick, takes it one fall down)
                    b->posture.facing = e->posture.facing;
                }
            }
        }
        return;
    }
    if (a->pkw[0]) {   // on the floor: counted out
        if (++a->pkw[1] >= (e->art.kind == ULT_WK_PICHU_KAMINARI ? 8 : 10)) { remove_weapon(w, e); return; }
    }
    a->frame += a->rate;
    script_step(w, e, &e->scripts[0], a->rate, was);
}

static Entity *thu_cloud_of(World *w, const Entity *e)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_ULTIMATE && tcl_kind(o->art.kind) && o->art.spawner == e->art.spawner && !ult_cart(o)->ended) return o;
    }
    return NULL;
}

// The floor a bolt comes to rest on: the first under it that isn't a platform over its caster. The bolt passes through every
// pass-through floor higher than the caster's feet were at the cast (the cloud's height over them, thu_cloud_h) and rests on the
// first floor at or under them: on the main floor when cast from it or in the air under the platforms, on the caster's own platform
// when cast standing there (Battlefield, the probe's sp_pikachu_thunder_bf / _plat and sp_pichu_thunder_bf / _plat: the bolts pass
// the top platform at 47.2 and the side one at 24.1 to rest 7.4 .. 9.4 over the floor at 0; cast from the top platform they rest
// 7.3 over it). Claim ult.pikachu.thunder-platforms. The height plus the standing offset of env.floor_offset; -1e9: none.
static f32 thu_floor(World *w, const Entity *e, const Entity *cl)
{
    const f32 base = cl ? cl->posture.pos.y - thu_cloud_h(cl) + 0.5F : -1.0e9F;
    Stage st = world_stage_view(w);
    Vec2 p = { e->posture.pos.x, e->posture.pos.y + 1.0F };
    for (s32 n = 0; n < 16; n++) {
        f32 fd = 0.0F;
        const s32 line = env_floor_below(w, p, &fd);
        if (line < 0) return -1.0e9F;
        const f32 fy = p.y + fd;
        if (fy <= base || !(world_line_flags(w, &st, line, 0) & SM_SURF_PASS)) return fy + 0.01F;
        p.y = fy - 0.01F;   // (a platform over the caster: on under it)
    }
    return -1.0e9F;
}

static void thu_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (tcl_kind(e->art.kind) || tdu_kind(e->art.kind)) return;
    Entity *cl = thu_cloud_of(w, e);
    const f32 floor_y = thu_floor(w, e, cl);
    if (!a->pkw[0]) {
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(0.0F, a->speed[1], 0.0F);
        if (floor_y < -1.0e8F || e->posture.pos.y > floor_y + kThunderRest[0] + 0.5F) return;
        a->pkw[0] = 1;   // touched: from the next record it is counted out
        a->pkw[1] = 0;
        if (cl && !ult_art(cl)->pkw[3]) ult_art(cl)->pkw[3] = (s32)w->tick;   // (the cast's clock starts with the first touch)
    } else if (floor_y < -1.0e8F) {
        return;
    }
    s32 k = cl && ult_art(cl)->pkw[3] ? (s32)w->tick - ult_art(cl)->pkw[3] : 0;
    if (k < 0) k = 0;
    if (k > 17) k = 17;
    f32 y = floor_y + kThunderRest[k];
    if (k == 0 && e->posture.pos.y > y) y = e->posture.pos.y;   // (the first touch shows the fall's own height when it is above the curve's start)
    e->posture.pos.y = y;
}

// ArticleModule::change_motion(SPECIALUPDUMMY, special_air_hi_1 / _2 / _end): the dummy only carries the motion (its effect scripts are keyed on it: the cheek sparks of the start and
// the end, claim ult.pikachu.quick-dummy-fx); the frame follows the caster (thu_collide). ref: lua2cpp_pikachu SPECIAL_HI_WARP / SPECIAL_HI_END main
static bool tdu_change_motion(World *w, Entity *owner, s32 article_id, u64 motion)
{
    bool any = false;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *x = &w->entities[i];
        if (!article_is(w, owner, x, article_id) || !tdu_kind(x->art.kind)) continue;
        ult_art(x)->motion = motion;
        any = true;
    }
    return any;
}

// the cloud goes with the caster's Thunder status (SPECIAL_LW and the strike's SPECIAL_LW_HIT 0x1E7): 98 records in a free cast, longer when the strike or a hit stop lasts
static void thu_collide(World *w, Entity *e)
{
    const Entity *own = world_entity(w, e->art.spawner);
    if (tdu_kind(e->art.kind)) {
        // ref: pikachu_specialupdummy: it shows the caster's place and motion frame each record (sp_pikachu_ground 775 .. 788: 14 records, the Quick Attack's start and the first of its dash)
        if (!own || (s32)w->tick - (s32)ult_art(e)->born >= (e->art.kind == ULT_WK_PICHU_UPDUMMY ? 17 : 14)) { remove_weapon(w, e); return; }   // (Pichu's: 17, sp_pichu_up_hit 339 .. 355)
        e->posture.pos = own->posture.pos;
        e->posture.facing = own->posture.facing;
        ult_art(e)->frame = ult_cext(own)->frame;
        return;
    }
    if (!tcl_kind(e->art.kind)) {
        // the strike on the caster (SPECIAL_LW_HIT) clears the attacks of his bolts in its first record (sp_pikachu_ground 654: the boxes of both bolts go, one at its frame 21 and the other at 13)
        if (own && ult_cext(own)->status == 0x1E7)
            for (u32 i = 0; i < SM_HITBOXES; i++) e->hit.hb[i].state = SM_HB_OFF;
        return;
    }
    if (own && ult_cext(own)->status != UST_SPECIAL_LW && ult_cext(own)->status != 0x1E7) remove_weapon(w, e);
}
