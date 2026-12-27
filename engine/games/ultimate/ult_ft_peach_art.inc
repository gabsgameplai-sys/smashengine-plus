// ult_ft_peach_art.inc — research/ultimate/status_interpreter.md section 47a: Peach's / Daisy's Toad (WEAPON_KIND_PEACH_KINOPIO 0x68 / DAISY_KINOPIO 0x6B) and its spores
// (PEACH_KINOPIOSPORE 0x69 / DAISY_KINOPIOSPORE 0x6C). Included by ult_article.c after ult_ft_yoshi_art.inc.
//
// ref: lua2cpp_peach SPECIAL_N main (the flag GENERATE_ARTICLE, set by game_specialn at frame 0, makes Article.generate KINOPIO) and the Toad's own game scripts (none: it is a model). Read off
// sp_peach_toad (claims ult.peach.toad-*):
//  - Toad stands on the owner's place all through (a model with no hitbox: the trace's pos equals the fighter's, 0.01 above the floor), and its motion frame is the fighter's status frame (0 .. 42 in
//    SPECIAL_N; the hit's change_motion restarts both at 0 and they go on together); the game script of SPECIAL_N / SPECIAL_N_HIT removes it (remove_exist at frame 44 / 41);
//  - the guard (ShieldModule, game_specialn frames 9 .. 35) is the fighter's, a counter shield (ult_hit.c: ult_toad_counter);
//  - SPECIAL_N_HIT's game_specialnhit makes a spore at the frames 3, 6, .. 18 (six): WEAPON_PEACH_KINOPIOSPORE SHOT (lua init: speed = speed_min + (speed_max - speed_min) x randf, along (lr, 0) turned by
//    updown_degree x (2 randf - 1); exec: the speed x brake_mul every update; life 16), game_shot's ATTACK at frame 0 (a sphere of 4.5, damage 3.5, angle 45, bkb 40). It leaves the Toad at
//    (special_n_spore_offset_x x lr, special_n_spore_offset_y) from the fighter; a hit on a fighter ends it.

static bool p31_toad(s32 kind) { return kind == ULT_WK_PEACH_KINOPIO || kind == ULT_WK_DAISY_KINOPIO; }
static bool p31_spore(s32 kind) { return kind == ULT_WK_PEACH_SPORE || kind == ULT_WK_DAISY_SPORE; }
static void p31_veg_make(World *w, Entity *owner, Entity *e);
static void p31_veg_status(World *w, Entity *e, s32 status);
static void p31_veg_act(World *w, Entity *e);
static void p31_veg_move(World *w, Entity *e);
static void p31_veg_collide(World *w, Entity *e);
static void p31_veg_hit(World *w, Entity *e);

static void p31_move(World *w, Entity *e);

static void p31_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    a->pending = 0;
    a->fresh = 1;
    a->born = w->tick;
    a->air = owner->situation != SM_GROUND;
    e->situation = SM_AIR;
    if (p31_veg(d->kind)) { p31_veg_make(w, owner, e); return; }
    if (p31_toad(d->kind)) {
        // an ArticleModule article of the fighter: its ordinal is in the probe's 1000 series (not compared) and it takes none of the weapons' (the spores' ids count the weapons only: sp_peach_toad_laser)
        ult_world(w)->items_spawned--;
        e->art.id = 1000 + (u32)(e - w->entities);
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        a->init_life = a->life = 0;
        a->frame = ult_cext(owner)->frame;
        a->status = 0;
        return;
    }
    // the spore: two draws of the weapon's stream
    f32 r1 = (f32)rng_gameplay(w, entity_index(w, owner), "ult.peach.spore-speed", 1000) / 1000.0F;
    f32 r2 = (f32)rng_gameplay(w, entity_index(w, owner), "ult.peach.spore-angle", 1000) / 1000.0F;
    f32 smin = ult_vl(w, owner, "param_kinopiospore", "speed_min"), smax = ult_vl(w, owner, "param_kinopiospore", "speed_max");
    f32 ud = ult_vl(w, owner, "param_kinopiospore", "updown_degree");
    f32 sn, cs;
    ult_sincos((ud * 2.0F * r2 - ud) * (ULT_PI / 180.0F), &sn, &cs);
    f32 sp = smin + (smax - smin) * r1;
    a->speed[0] = lr * cs * sp;
    a->speed[1] = lr * sn * sp;
    // the spore leaves 7.489 forward of the fighter and 8.2 .. 9.1 up (the Toad's mouth node in its hit pose, read off sp_peach_toad_laser: the six spores at the status frames 2, 5, .. 17 stand
    // at 8.16, 8.70, 8.90, 8.98, 9.02, 9.06 up; claim ult.peach.toad-spore)
    static const f32 kSporeY[6] = { 8.16F, 8.70F, 8.90F, 8.98F, 9.02F, 9.06F };
    s32 sf = (s32)(ult_cext(owner)->frame + 0.5F);
    s32 si = (sf - 2) / 3;
    si = si < 0 ? 0 : si > 5 ? 5 : si;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 7.489F, owner->posture.pos.y + kSporeY[si] - 0.0F, 0.0F);
    a->init_life = (s32)ult_vl(w, owner, "param_kinopiospore", "life");
    a->life = a->init_life - 2;   // (listed 14 records: 380 .. 393 of sp_peach_toad_laser)
    e->art.life = (f32)a->life;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    set_status(w, e, 0);
}

static void p31_status(World *w, Entity *e, s32 status)
{
    if (p31_veg(e->art.kind)) { p31_veg_status(w, e, status); return; }
    if (p31_spore(e->art.kind)) xart_motion(w, e, "shot", "game_shot");
}

static void p31_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (p31_veg(e->art.kind)) { p31_veg_act(w, e); return; }
    if (p31_toad(e->art.kind)) {   // (its place and frame are the owner's of this record: p31_sync, from collide and late)
        Entity *own = world_entity(w, e->art.spawner);
        if (!own || own->kind != SM_KIND_FIGHTER) remove_weapon(w, e);
        return;
    }
    f32 was = a->frame;
    a->frame += a->rate;
    a->life--;
    e->art.life = (f32)a->life;
    script_step(w, e, &e->scripts[0], a->rate, was);
}

static void p31_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (p31_veg(e->art.kind)) { p31_veg_move(w, e); return; }
    if (!p31_spore(e->art.kind)) return;
    f32 m = ult_vl(w, e, "param_kinopiospore", "brake_mul");   // (exec: the speed x brake_mul, then the move: 12.65 listed, 8.86 the record after)
    a->speed[0] *= m;
    a->speed[1] *= m;
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
}

// Toad stands on the owner's place with the owner's status frame of the record (the hit changes both in the tick of the hit, so it is read again in the late phase)
static void p31_sync(World *w, Entity *e)
{
    Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER || !p31_toad(e->art.kind)) return;
    e->posture.pos_prev = e->posture.pos;
    e->posture.pos = own->posture.pos;
    ult_art(e)->frame = ult_cext(own)->frame;
}

static void p31_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (p31_veg(e->art.kind)) { p31_veg_collide(w, e); return; }
    if (p31_toad(e->art.kind)) p31_sync(w, e);
    if (p31_spore(e->art.kind) && a->life <= 0) a->ended = 1;
}

static void p31_late(World *w, Entity *e)
{
    if (p31_toad(e->art.kind)) {
        UltArticle *a = ult_art(e);
        f32 f = a->frame;
        Vec3 pp = e->posture.pos_prev;
        p31_sync(w, e);
        e->posture.pos_prev = pp;   // (the late read repeats the collide phase's: pos_prev stays the previous record's)
        (void)f;
    }
}

#include "ult_ft_peach_art_veg.inc"
#include "ult_ft_peach_art_pull.inc"
