// Greninja's Hydro Pump water (WEAPON_KIND_GEKKOUGA_WATER 0x138, article 1; claim ult.gekkouga.water): wave 24e. Included into ult_article.c before xart_status.
//
// ref: lua2cpp_gekkouga gekkouga_water (a single status 0 whose main counts its life and falls at param_water speed), made by the Hydro Pump's game scripts at frames 2 and 7 of each
// SPECIAL_HI_LOOP cycle (game_specialhi's twin for the loop motion: two ArticleModule::generate_article WATER). Read off sp_gekkouga_hydro:
//  - listed from the record after the generate, at the owner's place of THAT record plus an offset that depends on which of the two it is: (-lr x 0.32444, 2.43974, lr x 1.21068) for the first,
//    (-lr x 0.40555, 2.62894, lr x 1.05795) for the second (motion frame < 3 / >= 3 of the loop), life 17 shown 17, motion frame 0;
//  - each record after: motion frame +1, life -1, 4.0 (param_water speed) down; its script's ATTACK comes on motion frame 1 (a sphere of 4.7, damage 2, angle 58 at z 1.5 of its node, which
//    points down: the box stands 1.5 BELOW the water);
//  - the floor: the rhombus of map_collision_water (up 2, down -2) rests on it, the record that sinks it shows it at floor + 2 + 0.01 on the ground, and it is gone the next.
// Not traced: a hit on a fighter (the recordings have none), the column against a ledge or a platform.

static void gwat_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    (void)d;
    e->posture.pos = e->posture.pos_prev = owner->posture.pos;
    e->posture.facing = owner->posture.facing;
    a->pending = 0;   // (listed in the record of the tick that makes it, at the owner's place of that record: gwat_fresh; the loop's script makes it a tick before the cycle's motion frame says)
    a->fresh = 1;
    a->born = w->tick;
    a->init_life = a->life = (s32)ult_vl(w, owner, "param_water", "life");
    e->art.life = (f32)a->life;
    a->speed[0] = 0.0F;
    a->speed[1] = -ult_vl(w, owner, "param_water", "speed");
    e->kin.ch[KIN_SELF] = v3(0.0F, a->speed[1], 0.0F);
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->pkw[0] = 0;
    // the object pool: a water that has landed is freed in the tick this one is made, and the probe sees the same battle object keep its ordinal (sp_gekkouga_hydro 356: id 1 again)
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o == e || o->kind != SM_KIND_ARTICLE || o->game != SM_GAME_ULTIMATE || o->art.kind != e->art.kind || ult_cart(o)->ended || !ult_cart(o)->pkw[0] || world_entity(w, o->art.spawner) != owner) continue;
        e->art.id = o->art.id;
        ult_world(w)->items_spawned--;
        remove_weapon(w, o);
        break;
    }
    set_status(w, e, 0);
}

// the first record: the owner's place of that tick plus the offset of the cycle's first or second water
static void gwat_fresh(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    const Entity *own = world_entity(w, e->art.spawner);
    if (!own) return;
    f32 lr = (f32)own->posture.facing;
    bool second = ult_cext(own)->frame >= 3.0F;
    f32 ox = second ? 0.40555F : 0.32444F, oy = second ? 2.62894F : 2.43974F, oz = second ? 1.05795F : 1.21068F;
    e->posture.pos = e->posture.pos_prev = v3(own->posture.pos.x - lr * ox, own->posture.pos.y + oy, own->posture.pos.z + lr * oz);
    e->posture.facing = own->posture.facing;
    e->situation = SM_AIR;
    (void)a;
}

static void gwat_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    (void)status;
    // the water's motion (0xbf3696f1b) and its script (the two game scripts of the agent are the same)
    a->motion = 0xbf3696f1bULL;
    a->frame = 0.0F;
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    const UltChar *c = ult_char(w, e);
    ScriptId s = 0;
    for (u32 i = 0; i < c->nascripts && !s; i++)
        if (c->ascripts[i].agent == H("gekkouga_water") && c->ascripts[i].name == 0x0f8e7885a3ULL) s = c->ascripts[i].script;   // (game_<motion>: the name is not known, its hash is)
    if (s) {
        script_start(&e->scripts[0], s, a->rate, 0.0F, false);
        script_step(w, e, &e->scripts[0], a->rate, -a->rate);
    }
}

static void gwat_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    if (a->pkw[0]) { remove_weapon(w, e); return; }   // (it rested on the floor in the last record: gone with this one)
    a->frame += a->rate;
    a->life--;
    e->art.life = (f32)a->life;
    script_step(w, e, &e->scripts[0], a->rate, was);
    if (a->life <= 0) remove_weapon(w, e);
}

static void gwat_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->pkw[0]) return;
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(0.0F, a->speed[1], 0.0F);
    // the rhombus (down -2) on the floor under it: the record that sinks it shows it at floor + 2 + 0.01
    f32 fd = 0.0F;
    if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 3.0F }, &fd) >= 0) {
        f32 rest = e->posture.pos.y + 3.0F + fd + ult_vl(w, e, "map_collision_water", "up") + 0.01F;
        if (e->posture.pos.y < rest) {
            e->posture.pos.y = rest;
            e->situation = SM_GROUND;
            a->pkw[0] = 1;
            // ref: lua2cpp_gekkouga gekkouga_water L / R main loop (fn_394f0): touching the floor, EffectModule::req(gekkouga_pump_hit2, the touch place, (0, 0, -atan(normal))):
            // the splash on the floor (sp_gekkouga_hydro 346 / 355 / 368; a flat floor here). The game asks in the next tick's main, as the water goes; it is asked here,
            // a tick early, since a weapon's request has to come from a live weapon (ult_vfx.c fxreq_spawn). A weapon's own status-code request, emitted as the
            // interpreted code's are (ult_fxreq.h; claim ult.vfx.hand-weapon-requests)
            const f32 hp[3] = { e->posture.pos.x, rest - ult_vl(w, e, "map_collision_water", "up") - 0.01F, e->posture.pos.z };   // (the floor)
            ult_fxreq_emit(w, e, UFX_REQ, UFX_F_WORLD, 0x1294fbf0c0ull, 0, hp, NULL, 1.0F);
        }
    }
}

// the water's hitbox node points down: the script's z is the distance below the water
static Vec3 gwat_hb_place(const Entity *e, const Hitbox *hb)
{
    return v3(e->posture.pos.x + hb->offset.x, e->posture.pos.y - hb->offset.z + hb->offset.y, e->posture.pos.z);
}

// The water's hit comes one record after the geometry (sp_gekkouga_hydro 630 / 631: the sphere overlaps Fox's tail by 0.76 at 630, the game's hit is in 631, with the sphere long past): the hit
// test sees the hitbox as the record before showed it; the trace still shows the present one (ult_article_late brings it back).
static void gwat_lookback(Entity *e)
{
    UltArticle *a = ult_art(e);
    Hitbox *hb = &e->hit.hb[0];
    if (hb->state == SM_HB_OFF) { a->pkw[3] = 0; return; }
    Vec3 cur = hb->pos, curp = hb->pos_prev;
    if (a->pkw[3] && hb->state != SM_HB_FIRST) {
        hb->pos = v3(a->pkf[0], a->pkf[1], a->pkf[2]);
        hb->pos_prev = v3(a->pkf[3], a->pkf[4], a->pkf[5]);
        a->bl_save[0][0] = cur, a->bl_save[0][1] = curp;
        a->bl_back |= 1u;
    } else {
        a->bl_back &= (u8)~1u;
    }
    a->pkf[0] = cur.x, a->pkf[1] = cur.y, a->pkf[2] = cur.z;
    a->pkf[3] = curp.x, a->pkf[4] = curp.y, a->pkf[5] = curp.z;
    a->pkw[3] = 1;
}
