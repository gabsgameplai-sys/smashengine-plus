// ult_ft_rosetta_art.inc — Rosalina's Star Bits and her Gravitational Pull pointer (research/ultimate/status_interpreter.md section 48c). Included by ult_article.c after ult_ft_koopajr_art.inc.
//
// Star Bits (claims ult.rosetta.starbits, read off sp_rosetta_starbit_hit / _air / sp_rosetta_ground):
//  - the Luma's special_s motion sets WEAPON_ROSETTA_TICO_STATUS_SPECIAL_S_WORK_FLAG_SHOOT at its frame 9 and its status goes on every special_s_interval_frame (6) frames for three stars (frames 9, 15, 21), each made
//    with a random offset from the Luma (x 4 .. 6.6 ahead, y +2.8 .. 5, z +-0.8) and a random angle (special_s_random_angle 17 degrees either side of the facing); ult_tico.c calls ult_article_starbit;
//  - FLY: param_starpiece speed (5) along the angle, less decel (0.25) each record (the first record shows the full speed and the made place, each next one the braked speed's step), life 15 counting down a record,
//    the star is gone when it runs out; its box (3.0 damage, angle 60, kbg 50, bkb 30, size 2.3) is the agent's game script (0x0a42778531);
//  - a hit (is_penetration 0) turns it to HIT on the next record's move: it takes that record's step first, then stands (no box, speed 0, life 5, motion frame 0) and is gone when the life has gone below 0.
// Gravitational Pull's pointer (claim ult.rosetta.pointer): made with the status (SPECIAL_LW 479, frame 0), at her place, its motion frame her status frame, gone with the status.
static const char kSbitAgent[] = "rosetta_starpiece";

static Vec3 g_sbit_pos;     // the place and speed direction the next star is made with (ult_article_starbit)
static f32 g_sbit_dir[2];

void ult_article_starbit(World *w, Entity *owner, Vec3 luma_pos, f32 luma_lr, f32 random_angle)
{
    u32 oi = entity_index(w, owner);
    f32 dx = 4.0F + 2.6F * (f32)rng_gameplay(w, oi, "ult.rosetta.starbit-x", 100) / 100.0F;
    f32 dy = 2.8F + 2.2F * (f32)rng_gameplay(w, oi, "ult.rosetta.starbit-y", 100) / 100.0F;
    f32 dz = -0.8F + 1.6F * (f32)rng_gameplay(w, oi, "ult.rosetta.starbit-z", 100) / 100.0F;
    f32 an = (-1.0F + 2.0F * (f32)rng_gameplay(w, oi, "ult.rosetta.starbit-angle", 1000) / 1000.0F) * random_angle, sn, cs;
    ult_sincos(an * (ULT_PI / 180.0F), &sn, &cs);
    g_sbit_pos = v3(luma_pos.x + luma_lr * dx, luma_pos.y + dy, luma_pos.z + dz);
    g_sbit_dir[0] = luma_lr * cs;
    g_sbit_dir[1] = sn;
    f32 fed[5];
    if (oracle(w, owner, "item.spawn", fed, sizeof fed)) {   // (a harness replays the traced star: the offset and the angle are the game's random draws; the place is the made place, the velocity the full speed)
        f32 sp = sm_sqrtf(fed[2] * fed[2] + fed[3] * fed[3]);
        g_sbit_pos = v3(fed[0], fed[1], fed[4]);
        if (sp > 0.0F) g_sbit_dir[0] = fed[2] / sp, g_sbit_dir[1] = fed[3] / sp;
    }
    (void)ult_article_generate(w, owner, ULT_ROSETTA_ARTICLE_STARPIECE);
}

// Villager's slingshot pellet (claim ult.murabito.slingshot-bullet), read off sp_murabito_smash 787 .. 809 (the forward air facing left):
//  - the slingshot makes it at its motion's frame 0 and holds it in the band (no box) until the shoot at frame 9 (forward) / 12 (back); the held part is not modelled: it is made at the shoot;
//  - shot (796, status 1 SHOOT): 10.773 ahead of Villager and 7.841 up of his place in that record, flying param_bullet speed (4.8) ahead and speed x tan(angle 0.1) = 0.4816 up, the fall param_bullet gravity (0.1) a record
//    to limit_gravity (1); life 14 counting down a record (gone the record it reaches 0: 810);
//  - its boxes are the agent's game_shootf (7 / 4 / 2.5 at the script's frames 0 / 3 / 9) or game_shootb; is_penetration 0 (a hit ends it).
// The back air's shot goes behind him with the same offsets mirrored (no trace of it: unverified).
// Isabelle's pellet (claim ult.r6.shizue-bullet) is the same weapon from her own slingshot: her places, read off sp_shizue_r6_sling_bf 409 (forward) / 572 (back), and an id of the probe's
// presentation range (it was listed after the traces that came before it).
static bool g_sling_back;
static bool sling_kind(s32 kind) { return kind == ULT_WK_MURABITO_BULLET || kind == ULT_WK_SHIZUE_BULLET; }

void ult_article_sling_shot(World *w, Entity *owner, bool back)
{
    g_sling_back = back;
    (void)ult_article_generate(w, owner, ULT_MURABITO_ARTICLE_BULLET);   // (Isabelle's pellet has the same sim-own id, ULT_SHIZUE_ARTICLE_BULLET)
}

static void sling_place(World *w, Entity *e)
{
    const Entity *own = world_entity(w, e->art.spawner);
    if (!own) return;
    const f32 dir = (f32)e->posture.facing;
    if (e->art.kind == ULT_WK_SHIZUE_BULLET) {   // (forward: 9.176 ahead, 6.194 up, z -0.021; back: 9.330 behind, 6.103 up, z -0.378)
        const bool back = ult_art(e)->pkw[0] != 0;
        e->posture.pos = e->posture.pos_prev = v3(own->posture.pos.x + dir * (back ? 9.330F : 9.176F), own->posture.pos.y + (back ? 6.103F : 6.194F), back ? -0.378F : -0.021F);
        return;
    }
    e->posture.pos = e->posture.pos_prev = v3(own->posture.pos.x + dir * 10.773F, own->posture.pos.y + 7.8414F, 0.0256F);   // (the z: the band's, a fit)
}

static void sbit_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    if (r6_kind(d->kind)) { r6_make(w, owner, e, d); return; }
    if (sling_kind(d->kind)) {
        UltArticle *a = ult_art(e);
        a->pending = 0;
        a->fresh = 0;
        a->born = w->tick;
        a->air = 1;
        e->situation = SM_AIR;
        e->posture.facing = g_sling_back ? -owner->posture.facing : owner->posture.facing;
        a->pkw[0] = g_sling_back;
        if (d->kind == ULT_WK_SHIZUE_BULLET) {   // (the probe's presentation range: tracediff leaves it out)
            ult_world(w)->items_spawned--;
            e->art.id = PRP_ID0 + ult_world(w)->cosm_spawned++;
        }
        sling_place(w, e);
        a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
        a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
        e->art.life = (f32)a->life;
        f32 sn, cs, sp = ult_vl(w, owner, d->params, "speed");
        ult_sincos(ult_vl(w, owner, d->params, "angle"), &sn, &cs);
        a->speed[0] = (f32)e->posture.facing * sp;
        a->speed[1] = cs != 0.0F ? sp * sn / cs : 0.0F;
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        set_status(w, e, 1);
        return;
    }
    if (f2_kind(d->kind)) { f2_make(w, owner, e, d); return; }
    if (d->kind == ULT_WK_MEWTWO_BINDBALL) { bnd_make(w, owner, e, d); return; }
    if (rb_kind(d->kind)) { rb_make(w, owner, e, d); return; }
    if (lsb_kind(d->kind)) { lsb_make(w, owner, e, d); return; }
    if (smt_kind(d->kind)) { smt_make(w, owner, e, d); return; }
    UltArticle *a = ult_art(e);
    a->pending = 0;
    a->fresh = 0;
    a->born = w->tick;
    a->air = 1;
    e->situation = SM_AIR;
    if (d->kind == ULT_WK_EFLAME_FIREPILLAR) {   // Pyra's pillar: 15 ahead of her and a unit under the floor, its motion frame 0 in the record of the landing
        f32 lr = (f32)owner->posture.facing;
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 15.0F, owner->posture.pos.y - 1.0F, 0.0F);
        e->posture.facing = owner->posture.facing;
        a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
        a->init_life = a->life = 0;
        e->art.life = 0.0F;
        set_status(w, e, 0);
        return;
    }
    if (d->kind == ULT_WK_ROSETTA_RING) {   // the pointer: at her place, 1001 after the Luma's 1000
        e->art.id = 1001;
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        e->posture.facing = 0;
        a->init_life = a->life = 0;
        e->art.life = 0.0F;
        set_status(w, e, 0);
        return;
    }
    e->posture.pos = e->posture.pos_prev = g_sbit_pos;
    e->posture.facing = owner->posture.facing;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;   // (the three stars are one move: the staling counts it once)
    a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
    e->art.life = (f32)a->life;
    a->lerp = ult_vl(w, owner, d->params, "speed");
    a->pkf[0] = g_sbit_dir[0];
    a->pkf[1] = g_sbit_dir[1];
    a->speed[0] = a->pkf[0] * a->lerp;
    a->speed[1] = a->pkf[1] * a->lerp;
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    set_status(w, e, ULT_WS_SBIT_FLY);
}

static void sbit_status(World *w, Entity *e, s32 status)
{
    if (r6_kind(e->art.kind)) { r6_status(w, e, status); return; }
    if (f2_kind(e->art.kind)) { f2_status(w, e, status); return; }
    if (e->art.kind == ULT_WK_MEWTWO_BINDBALL) { bnd_status(w, e); return; }
    if (rb_kind(e->art.kind)) { rb_status(w, e); return; }
    if (lsb_kind(e->art.kind)) { lsb_status(w, e, status); return; }
    if (smt_kind(e->art.kind)) { return; return; }
    if (smb_kind(e->art.kind)) { smb_status(w, e, status); return; }
    if (rba_kind(e->art.kind)) return;
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_ROSETTA_RING) return;
    if (e->art.kind == ULT_WK_EFLAME_FIREPILLAR) { ult_article_motion(w, e, "eflame_firepillar", 0x0ec9002ad7ULL); return; }
    if (sling_kind(e->art.kind)) {   // (shootf / shootb: game_shootf 0x0b274f5c5f, game_shootb 0x0b20229846)
        ult_article_motion(w, e, e->art.kind == ULT_WK_SHIZUE_BULLET ? "shizue_bullet" : "murabito_bullet", a->pkw[0] ? 0x0b20229846ULL : 0x0b274f5c5fULL);
        a->motion = H(a->pkw[0] ? "shoot_b" : "shoot_f");   // (the motion (shoot_f, its scripts game_shootf ...) keys the pellet's effect_ / sound_ scripts: its trail and its PLAY_SE, the game's play_se 0x17334a3120 at the shot)
        return;
    }
    if (status == ULT_WS_SBIT_FLY) {
        ult_article_motion(w, e, kSbitAgent, 0x0a42778531ULL);
    } else {
        hitbox_clear_all(&e->hit);
        a->speed[0] = a->speed[1] = a->lerp = 0.0F;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        a->frame = 0.0F;
        a->life = 5;
        e->art.life = 5.0F;
    }
}

static void sbit_act(World *w, Entity *e)
{
    if (r6_kind(e->art.kind)) { r6_act(w, e); return; }
    if (f2_kind(e->art.kind)) { f2_act(w, e); return; }
    if (e->art.kind == ULT_WK_MEWTWO_BINDBALL) { bnd_act(w, e); return; }
    if (rb_kind(e->art.kind)) { rb_act(w, e); return; }
    if (lsb_kind(e->art.kind)) { lsb_act(w, e); return; }
    if (smt_kind(e->art.kind)) { smt_act(w, e); return; }
    if (smb_kind(e->art.kind)) { smb_act(w, e); return; }
    if (rba_kind(e->art.kind)) { rba_act(w, e); return; }
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_ROSETTA_RING || a->born == w->tick) return;   // (the pointer's frame is the fighter's, in the collide phase; a star is listed as made in the record of its generate)
    f32 was = a->frame;
    a->frame += a->rate;
    if (e->art.kind == ULT_WK_EFLAME_FIREPILLAR) {   // the pillar's motion is 13 frames (af 0 .. 12 in the records of sp_eflame_uphit 405 .. 417)
        script_step(w, e, &e->scripts[0], a->rate, was);
        if (a->frame >= 13.0F) remove_weapon(w, e);
        return;
    }
    a->life--;
    if (a->status == ULT_WS_SBIT_FLY || sling_kind(e->art.kind)) {
        if (a->life <= 0) { remove_weapon(w, e); return; }
        e->art.life = (f32)a->life;
        script_step(w, e, &e->scripts[0], a->rate, was);
    } else {
        if (a->life < 0) { remove_weapon(w, e); return; }
        e->art.life = (f32)a->life;
    }
}

static void sbit_move(World *w, Entity *e)
{
    if (r6_kind(e->art.kind)) { r6_move(w, e); return; }
    if (f2_kind(e->art.kind)) { f2_move(w, e); return; }
    if (e->art.kind == ULT_WK_MEWTWO_BINDBALL) { bnd_move(w, e); return; }
    if (rb_kind(e->art.kind)) { rb_move(w, e); return; }
    if (lsb_kind(e->art.kind)) { lsb_move(w, e); return; }
    if (smt_kind(e->art.kind)) { (void)0; return; }
    if (smb_kind(e->art.kind)) { smb_move(w, e); return; }
    if (rba_kind(e->art.kind)) return;
    UltArticle *a = ult_art(e);
    if (sling_kind(e->art.kind) && a->born != w->tick) {   // (the fall first, then the step: 0.482 shown on the shot's record, 0.382 taken on the next)
        a->speed[1] -= ult_vl(w, e, "param_bullet", "gravity");
        const f32 lim = ult_vl(w, e, "param_bullet", "limit_gravity");
        if (a->speed[1] < -lim) a->speed[1] = -lim;
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        return;
    }
    if (e->art.kind != ULT_WK_ROSETTA_STARPIECE || a->status != ULT_WS_SBIT_FLY || a->born == w->tick) return;
    f32 sp = a->lerp - ult_vl(w, e, "param_starpiece", "decel");
    a->lerp = sp < 0.0F ? 0.0F : sp;
    a->speed[0] = a->pkf[0] * a->lerp;
    a->speed[1] = a->pkf[1] * a->lerp;
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    if (a->touched_hit) set_status(w, e, ULT_WS_SBIT_HIT);   // (the hit of the record before: it took this record's step first)
}

static void sbit_hit(World *w, Entity *e)
{
    if (r6_kind(e->art.kind)) { r6_hit(w, e); return; }
    if (f2_kind(e->art.kind)) { f2_hit(w, e); return; }
    if (e->art.kind == ULT_WK_MEWTWO_BINDBALL) { bnd_hit(w, e); return; }
    if (rb_kind(e->art.kind)) { rb_hit(w, e); return; }
    if (lsb_kind(e->art.kind)) { lsb_hit(w, e); return; }
    if (smt_kind(e->art.kind)) { (void)0; return; }
    if (smb_kind(e->art.kind)) { smb_hit(w, e); return; }
    if (rba_kind(e->art.kind)) return;
    if (e->art.kind == ULT_WK_ROSETTA_STARPIECE && ult_art(e)->status == ULT_WS_SBIT_FLY) ult_art(e)->touched_hit = 1;
}

// the pointer rides her through SPECIAL_LW: her place, her status frame
static void sbit_collide(World *w, Entity *e)
{
    if (r6_kind(e->art.kind)) { r6_collide(w, e); return; }
    if (f2_kind(e->art.kind)) { f2_collide(w, e); return; }
    if (e->art.kind == ULT_WK_MEWTWO_BINDBALL) { bnd_collide(w, e); return; }
    if (rb_kind(e->art.kind)) { rb_collide(w, e); return; }
    if (lsb_kind(e->art.kind)) { lsb_collide(w, e); return; }
    if (smt_kind(e->art.kind) || smb_kind(e->art.kind)) return;
    if (rba_kind(e->art.kind)) { rba_collide(w, e); return; }
    if (sling_kind(e->art.kind)) {   // (the shot's record: placed off Villager's place after his move)
        if (ult_art(e)->born == w->tick) sling_place(w, e);
        return;
    }
    if (e->art.kind != ULT_WK_ROSETTA_RING) return;
    const Entity *own = world_entity(w, e->art.spawner);
    if (!own || ult_cext(own)->status != 479) { remove_weapon(w, e); return; }
    e->posture.pos = own->posture.pos;
    ult_art(e)->frame = ult_cext(own)->frame;
}
