// ult_ft_gamewatch_art.inc — Mr. Game & Watch's Chef food (WEAPON_KIND_GAMEWATCH_FOOD 0x77; claims ult.gamewatch.food-*, research/ultimate/status_interpreter.md section 49f).
// Included by ult_article.c after ult_ft_pacman_art.inc.
//
// ref: lua2cpp_gamewatch gamewatch_food (statuses MOVE 0 and STOP 1), param_food (life 80, the four kinds' speed_x_N / speed_y_N / accel_y_N, the STOP's life), made by the Chef's game script
// (ArticleModule::generate_article FOOD) at the 16th frame of SPECIAL_N. Read off sp_gamewatch_chef (claim ult.gamewatch.food-fly):
//  - listed in the record of the generate at the owner's place + (6.72 forward, 10.66 up) with the kind's speed (x forward, y up), life 80;
//  - each record after: the speed's y falls by accel_y_N, the place moves by the new speed, life -1;
//  - a hit on a fighter turns it into STOP (state 1: no box, no speed, life 30 of param_food 0x0f7359a5f2) at the place the move reached; STOP counts its life down and is gone at 0.
// Not modelled: the bounce off the floor (bound_speed_mul), the front / back speed muls of a hit food, the hit by an attack of a fighter (reflects it).

#define GFD_KIND_N 4
#define GFD_ID_ID 0x100000F4u   // the next id of these objects minus 1000 (a work int of the sim's own)
#define GFD_COUNT_ID 0x100000F3u   // the Chef's throws so far: a work int of the sim's own (Hero's ids are 0x100000E0 .. FB, none is G&W's)
static bool gfd_kind(s32 kind) { return kind == ULT_WK_GW_FOOD || kind == ULT_WK_GW_ENTRY || kind == ULT_WK_GW_BOMB || kind == ULT_WK_GW_OIL; }
#define GWB_FOOT 2.7F   // the bomb's place over the floor it touches (map_collision_bomb's rhombus: down -2.7)
#define GWB_HAND_Y 9.0F   // the drop's height over his place (shoot_pos_offset_y is from his hand; fitted on sp_gamewatch_pt_fair: the burst's hit at 368)
static void gwb_make(World *w, Entity *owner, Entity *e);
static void gwb_status(World *w, Entity *e, s32 status);
static void gwb_act(World *w, Entity *e);
static void gwo_make(World *w, Entity *owner, Entity *e);
static void gwo_act(World *w, Entity *e);

// the kind of food the Chef serves: the Nth of his throws in the match cycles through the kinds (claim ult.gamewatch.food-kind, fitted on sp_gamewatch_chefrow)
static s32 gfd_pick(World *w, Entity *owner)
{
    (void)w;
    UltExt *x = ult_cext(owner);
    s32 n = 0;
    (void)ult_wk_get_int(x, GFD_COUNT_ID, &n);
    (void)ult_wk_set_int(x, GFD_COUNT_ID, n + 1);
    return 3 + (n & 1);
}

// the ids of these objects count from 1000 apart from the weapons' (the entrance's article is 1000, the first food 1001: sp_gamewatch_chef)
static u32 gfd_id(World *w, Entity *owner)
{
    s32 n = 0;
    (void)ult_wk_get_int(ult_cext(owner), GFD_ID_ID, &n);
    (void)ult_wk_set_int(ult_cext(owner), GFD_ID_ID, n + 1);
    (void)w;
    return 1000u + (u32)n;
}

static void gfd_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    if (d->kind == ULT_WK_GW_BOMB) { gwb_make(w, owner, e); return; }
    if (d->kind == ULT_WK_GW_OIL) { gwo_make(w, owner, e); return; }
    f32 lr = (f32)owner->posture.facing;
    ult_world(w)->items_spawned--;
    e->art.id = gfd_id(w, owner);
    a->pending = 0;
    a->fresh = 1;
    a->born = w->tick;
    e->situation = SM_AIR;
    e->posture.facing = owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 6.723F, owner->posture.pos.y + 10.662F, owner->posture.pos.z + lr * 0.043F);
    s32 k = gfd_pick(w, owner);
    a->pkw[0] = k;
    char nm[24];
    snprintf(nm, sizeof nm, "speed_x_%d", (int)k);
    a->speed[0] = lr * ult_vl(w, owner, "param_food", nm);
    snprintf(nm, sizeof nm, "speed_y_%d", (int)k);
    a->speed[1] = ult_vl(w, owner, "param_food", nm);
    a->init_life = a->life = (s32)ult_vl(w, owner, "param_food", "life");
    e->art.life = (f32)a->life;
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    set_status(w, e, ULT_WS_FOOD_MOVE);
}

// the entrance's article (claim ult.gamewatch.entry-article): made in the entrance's first record, gone when its motion (0x7fb997a80, 120 frames) ends
Entity *gfd_entry(World *w, Entity *owner)
{
    const UltWeaponDef *d = &kWeaponsGamewatch[1];
    Entity *e = article_spawn(w, entity_game(w, owner), owner, d->kind, 0, d->flags);
    if (!e) return NULL;
    e->art.id = gfd_id(w, owner);
    e->fighter.chr = owner->fighter.chr;
    e->fighter.port = -1;
    UltArticle *a = ult_art(e);
    a->hit_victim = a->shield_victim = a->clank_other = -1;
    a->power_mul = a->speed_mul = 1.0F;
    a->visible = 1;
    a->rate = 1.0F;
    e->posture.facing = owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = owner->posture.pos;
    e->situation = SM_AIR;
    a->pending = 0;
    a->fresh = 1;
    a->status = 0;
    a->motion = 0x7fb997a80ULL;
    a->frame = 0.0F;
    a->init_life = a->life = 0;
    return e;
}

static void gfd_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    const UltChar *c = ult_char(w, e);
    if (e->art.kind == ULT_WK_GW_ENTRY || e->art.kind == ULT_WK_GW_OIL) return;
    if (e->art.kind == ULT_WK_GW_BOMB) { gwb_status(w, e, status); return; }
    if (status == ULT_WS_FOOD_STOP) {
        hitbox_clear_all(&e->hit);
        a->speed[0] = a->speed[1] = 0.0F;
        a->life = a->init_life = 30;
        e->art.life = 30.0F;
        a->motion = 0x4b95616b6ULL;
        a->frame = 0.0F;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        return;
    }
    static const u64 kMotion[GFD_KIND_N + 1] = { 0, 0, 0, 0x43f744433ULL, 0xcc8a80e89ULL };
    a->motion = kMotion[a->pkw[0] < 1 || a->pkw[0] > GFD_KIND_N ? 3 : a->pkw[0]];
    a->frame = 0.0F;
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    ScriptId s = 0;
    for (u32 i = 0; i < c->nascripts && !s; i++)
        if (c->ascripts[i].agent == H("gamewatch_food") && c->ascripts[i].name == 0x9d461281fULL) s = c->ascripts[i].script;   // (the MOVE motions' game script: the ATTACK)
    if (s) {
        script_start(&e->scripts[0], s, a->rate, 0.0F, false);
        script_step(w, e, &e->scripts[0], a->rate, -a->rate);
    }
}

static void gfd_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_GW_BOMB) { gwb_act(w, e); return; }
    if (e->art.kind == ULT_WK_GW_OIL) { gwo_act(w, e); return; }
    f32 was = a->frame;
    a->frame += a->rate;
    if (e->art.kind == ULT_WK_GW_ENTRY) {
        if (a->frame >= 120.0F) remove_weapon(w, e);
        return;
    }
    a->life--;
    e->art.life = (f32)a->life;
    if (a->status == ULT_WS_FOOD_MOVE) {
        char nm[24];
        snprintf(nm, sizeof nm, "accel_y_%d", (int)a->pkw[0]);
        const Entity *own = world_entity(w, e->art.spawner);
        if (own) a->speed[1] -= ult_vl(w, (Entity *)own, "param_food", nm);
        if (e->scripts[0].script) script_step(w, e, &e->scripts[0], a->rate, was);
    }
    if (a->life <= 0) remove_weapon(w, e);
}

static void gfd_move(World *w, Entity *e)
{
    (void)w;
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_GW_ENTRY || e->art.kind == ULT_WK_GW_BOMB || e->art.kind == ULT_WK_GW_OIL || a->status != ULT_WS_FOOD_MOVE) return;
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
}

// --- the forward air's bomb (WEAPON_KIND_GAMEWATCH_BOMB; claim ult.gamewatch.bomb) ------------------------------------------------------
// ref: lua2cpp_gamewatch gamewatch_bomb (WAIT 0, FLY 1, BURST 2), param_bomb, the fighter's game_attackairf (generate_article BOMB at its frame 0, ArticleModule::shoot at frame 14).
//  - WAIT: no box, held in his hand (the sim keeps it at pos_offset from his place: the probe does not list the weapon, the hand's place is not recorded);
//  - FLY (the shoot): from shoot_pos_offset_x forward and GWB_HAND_Y up, life `life`, the FLY exec moves it down by speed_y every move_interval frames; its box is a 0-damage box with the HIT
//    target kind off (it only meets shields and attacks: not modelled); the main bursts it at life 0 or on touching the ground;
//  - BURST: game_burst's 12% 45-degree explosion (size 10) for 2 frames, the weapon gone at its frame 4.
// sp_gamewatch_pt_fair: the explosion hits Fox in the record of tick 368 (12.852, launch 45 degrees), the shoot being at 353. Not modelled: the hit that ends the bomb
// in smoke (FLAG_DAMAGE), the reflect, the touch on the ground in its first frame (smoke, no burst).
static void gwb_make(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    ult_world(w)->items_spawned--;
    e->art.id = gfd_id(w, owner);
    a->pending = 0;
    a->fresh = 1;
    a->born = w->tick;
    e->situation = SM_AIR;
    e->posture.facing = owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ult_vl(w, owner, "param_bomb", "pos_offset_x"), owner->posture.pos.y + ult_vl(w, owner, "param_bomb", "pos_offset_y"), owner->posture.pos.z);
    a->speed[0] = a->speed[1] = 0.0F;
    a->init_life = a->life = (s32)ult_vl(w, owner, "param_bomb", "life");
    e->art.life = (f32)a->life;
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    set_status(w, e, ULT_WS_GWB_WAIT);
}

static void gwb_shoot(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status != ULT_WS_GWB_WAIT) return;
    f32 lr = (f32)owner->posture.facing;
    e->posture.facing = owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ult_vl(w, owner, "param_bomb", "shoot_pos_offset_x"), owner->posture.pos.y + GWB_HAND_Y, owner->posture.pos.z);
    set_status(w, e, ULT_WS_GWB_FLY);
}

static void gwb_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    const UltChar *c = ult_char(w, e);
    Entity *own = world_entity(w, e->art.spawner);
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    hitbox_clear_all(&e->hit);
    a->frame = 0.0F;
    if (status == ULT_WS_GWB_WAIT) { a->motion = 0x47dee83e5ULL; return; }   // ("wait")
    if (status == ULT_WS_GWB_FLY) {
        a->motion = 0x3538a83b3ULL;   // ("fly")
        if (own) a->init_life = a->life = (s32)ult_vl(w, own, "param_bomb", "life");
        e->art.life = (f32)a->life;
        a->speed[0] = 0.0F;
        a->speed[1] = own ? -ult_vl(w, own, "param_bomb", "speed_y") : 0.0F;
        return;
    }
    a->motion = 0x57d3ea0b0ULL;   // ("burst": game_burst, 0xa4f0dd93f)
    a->speed[0] = a->speed[1] = 0.0F;
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    a->life = a->init_life = 4;
    e->art.life = 4.0F;
    a->fresh = 1;
    ScriptId s = 0;
    for (u32 i = 0; i < c->nascripts && !s; i++)
        if (c->ascripts[i].agent == H("gamewatch_bomb") && c->ascripts[i].name == 0xa4f0dd93fULL && c->ascripts[i].category == ULT_CAT_GAME) s = c->ascripts[i].script;
    if (s) {
        script_start(&e->scripts[0], s, a->rate, 0.0F, false);
        script_step(w, e, &e->scripts[0], a->rate, -a->rate);
    }
}

static void gwb_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    f32 was = a->frame;
    a->frame += a->rate;
    if (a->status == ULT_WS_GWB_WAIT) {   // (in the hand: carried with him; gone if his air attack ends without the shoot)
        if (!own || own->kind != SM_KIND_FIGHTER || ult_cext(own)->status != 54) { remove_weapon(w, e); return; }
        f32 lr = (f32)own->posture.facing;
        e->posture.facing = own->posture.facing;
        e->posture.pos = v3(own->posture.pos.x + lr * ult_vl(w, own, "param_bomb", "pos_offset_x"), own->posture.pos.y + ult_vl(w, own, "param_bomb", "pos_offset_y"), own->posture.pos.z);
        return;
    }
    if (a->status == ULT_WS_GWB_FLY) {
        f32 fd = 0.0F, y0 = e->posture.pos.y;
        bool floor = env_floor_below(w, (Vec2){ e->posture.pos.x, y0 }, &fd) >= 0;
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(0.0F, a->speed[1], 0.0F);
        a->life--;
        e->art.life = (f32)a->life;
        bool touch = floor && e->posture.pos.y - GWB_FOOT <= y0 + fd;
        if (touch) e->posture.pos.y = y0 + fd + GWB_FOOT;
        if (touch || a->life <= 0) set_status(w, e, ULT_WS_GWB_BURST);
        return;
    }
    if (e->scripts[0].script) script_step(w, e, &e->scripts[0], a->rate, was);
    if (--a->life <= 0) remove_weapon(w, e);
    else e->art.life = (f32)a->life;
}

// Oil Panic's oil (claim ult.gamewatch.oil-article). ref: lua2cpp_gamewatch SPECIAL_LW_SHOOT (status 487): its init generates GENERATE_ARTICLE_OIL and changes its motion to
// special_lw_shoot / special_air_lw_shoot, its end removes it. sp_gamewatch_pt_oil3 501 .. 559: listed (id 0) at his place with his motion frame through the 59 records of the throw,
// gone with the status. The motion is his own (the change_motion calls name his motions), so the sim keeps it on his status: the throw's boxes are the fighter's.
static void gwo_make(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    ult_world(w)->items_spawned--;
    e->art.id = 0;
    a->pending = 0;
    a->fresh = 1;
    a->born = w->tick;
    e->situation = owner->situation;
    e->posture.facing = owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = owner->posture.pos;
    a->life = a->init_life = 0;   // (the probe lists no life for it)
    e->art.life = 0.0F;
    a->motion = owner->situation == SM_GROUND ? H("special_lw_shoot") : H("special_air_lw_shoot");
    a->frame = 0.0F;   // (made in the status's first record: frame 0)
    a->status = 0;
}

static void gwo_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER || ult_cext(own)->status != 487) { remove_weapon(w, e); return; }
    e->posture.facing = own->posture.facing;
    e->posture.pos = own->posture.pos;
    e->situation = SM_AIR;   // (listed off the ground after its first record, as the probe reads it)
    a->frame = ult_cext(own)->frame;
    a->status = 0;
}
