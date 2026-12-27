// ult_ft_ptrainer_art.inc — wave 10 (recordings) of the weapons (research/ultimate/status_interpreter.md section 26d); included by ult_article_tier4.inc before its dispatch.

// --- Ivysaur's Bullet Seed and Razor Leaf (claims ult.pfushigisou.*; sp_pfushigisou_art) --------------------------------------------------------------------------------------
// ref: lua2cpp_pfushigisou pfushigisou_seed MOVE (pre +0xe5e0: AIR / WEAPON_KT_NORMAL; main +0xd3b0: motion "move", or "move_hard" with WEAPON_PFUSHIGISOU_SEED_INSTANCE_WORK_ID_FLAG_HARD) and
// pfushigisou_leafcutter MOVE (pre +0xc860; main +0xaf90: motion "move"; exec +0xb220: REANGLE_COUNTER, every param reangle_frame + 1 = 4 updates the flight angle takes a random step
// FLY_ANGLE + randf (2 reangle_max) - reangle_max and the speed vector is set to (cos, sin) of it times its length). The seed leaves its joint straight up at param_seed shoot_speed_y (5.0) for
// life 8 (the Bullet Seed makes four in the loop, one every 6 ticks, and a fifth at the end, the HARD one: damage 3 against 1.5, game_movehard); the leaf leaves 8 forward and 5.5 up of the
// fighter (param_special_s shoot_offset_x / _y) at shoot_s_speed 3.0 for a smash input, braked param brake (0.035) a tick along its direction for life 50, hitbox from game_move (8 -> 6 at
// frame 12 -> 4 at 31). The seeds' places are the fighter's joint: the first record of each comes from a harness (oracle item.spawn, the trace's place and velocity; live play stands the joint in
// as 0.3 behind the fighter and 11.5 up); the random step of the leaf's angle is the game's draw (sv_math::randf: a harness replays the angle the traced path shows, oracle ball.angle with a
// unit scale; live play draws). A floor under its radius 3.0 turns it up: the descent reverses and the speed goes by bound_speed_mul (0.92; the exact angle after a bounce is not read).
#define IV_AGE(a) ((a)->pkw[0])     // updates since it was made
#define IV_HEAD(a) ((a)->pkf[0])    // the flight angle (radians, world)
#define IV_LEN(a) ((a)->pkf[1])     // the speed's length

static bool iv_kind(s32 kind) { return kind == ULT_WK_PFUSH_SEED || kind == ULT_WK_PFUSH_LEAF || kind == ULT_WK_BRAVE_SLEEP || kind == ULT_WK_PZ_WATER; }

// Squirtle's Water Gun (claim ult.pzenigame.water-gun, wave 33c; ref: lua2cpp_pzenigame pzenigame_water MOVE / HIT / END): a drop leaves the mouth at param_water speed_min + speed_add (4.2) along
// the facing, turned up by the nozzle angle, and falls accel_y (0.01) a tick to a rise of at most speed_max_y; life 20. A hit on a fighter or a shield pops it (status 1) for two records;
// the end of its life does the same (status 2). Its box deals nothing and pushes (a flinchless push, the rule of F.L.U.D.D.'s water), its base knockback raised by reaction_add. The
// recordings place the first drop at the mouth (10.05 in front, 4.7 up at a 2 degree nozzle, 0.12 more per degree) and the harness replays the trace's place and velocity (oracle item.spawn).
#define PZ_N(a) ((a)->pkw[2])   // records spent in the pop

static void pz_boost(World *w, Entity *e)   // reaction_add on the box's base knockback (the push, as the pump's water)
{
    UltArticle *a = ult_art(e);
    if (!a->wpn_b[3] && e->hit.hb[0].state != SM_HB_OFF) {
        e->hit.hb[0].bkb += ult_vl(w, e, "param_water", "reaction_add");
        a->wpn_b[3] = 1;
    }
}

// the first box sweeps from the mouth: 2.68 in front of the owner and 3.0 up plus 0.018 a degree of the nozzle (sp_pzenigame_water 526: 2.755 / 3.059 at 2.2 degrees, 530: 2.68 / 3.254 at 13.1)
static void pz_sweep(Entity *e)
{
    UltArticle *a = ult_art(e);
    Hitbox *hb = &e->hit.hb[0];
    if (a->status != 0 || hb->state != SM_HB_FIRST) return;
    hb->pos_prev = v3(a->wpn_f[0], a->wpn_f[1], hb->pos.z);
    hb->state = SM_HB_SWEPT;
}
static void pz_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    if (status != 0) {
        hitbox_clear_all(&e->hit);
        a->motion = status == ULT_WS_PZ_HIT ? 0x5672ed073ULL : 0x33978ffd7ULL;   // (the pop and the end: motions without a script of their own; names not known)
        a->speed[0] = a->speed[1] = 0.0F;
        a->frame = 0.0F;
        PZ_N(a) = 0;
        return;
    }
    // the flight: motion 0x74a7103d4 and its one script (the agent has a single game script, 0xcdfb37cfb)
    const UltChar *c = ult_char(w, e);
    a->motion = 0x74a7103d4ULL;
    a->frame = 0.0F;
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    for (u32 i = 0; i < c->nascripts; i++)
        if (c->ascripts[i].agent == H("pzenigame_water")) {
            script_start(&e->scripts[0], c->ascripts[i].script, a->rate, 0.0F, false);
            script_step(w, e, &e->scripts[0], a->rate, -a->rate);
            break;
        }
    pz_boost(w, e);
}

static void pz_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing, sp[5];
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->born = w->tick;
    a->air = owner->situation != SM_GROUND;
    if (oracle(w, owner, "item.spawn", sp, sizeof sp)) {
        e->posture.pos = e->posture.pos_prev = v3(sp[0], sp[1], sp[4]);
        a->speed[0] = sp[2];
        a->speed[1] = sp[3];
    } else {
        bool first = true;   // the first drop of a hold leaves at the nozzle's first step (2 degrees), the others at the angle (12) and up to 4 degrees more by a random draw
        for (s32 i = 0; i < w->nentities; i++) {
            const Entity *o = &w->entities[i];
            if (o != e && o->kind == SM_KIND_ARTICLE && o->art.kind == ULT_WK_PZ_WATER && ult_cart(o)->use == a->use) first = false;
        }
        f32 u = (f32)rng_gameplay(w, e->art.spawner, "ult.pzenigame.water-spread", 1024) / 1024.0F;
        f32 th = (first ? ult_vl(w, owner, "param_special_n", "angle_speed") + 0.4F * u : ult_vl(w, owner, "param_special_n", "angle") + 4.0F * u), sn, cs;
        f32 v = ult_vl(w, owner, d->params, "speed_min") + ult_vl(w, owner, d->params, "speed_add");
        ult_sincos(th * (ULT_PI / 180.0F), &sn, &cs);
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 10.05F, owner->posture.pos.y + 4.455F + 0.12F * th, 0.0F);
        a->speed[0] = lr * v * cs;
        a->speed[1] = v * sn;
    }
    e->posture.facing = owner->posture.facing;
    {   // the sweep's start (pz_sweep): the mouth, from the owner's place of this tick and the nozzle angle the speed shows
        static const f32 kMouthY[6] = { 3.049F, 3.244F, 3.405F, 3.376F, 3.41F, 3.41F };   // (the mouth's height over the owner's place of the first six drops of a hold, with the head's motion)
        s32 k = (s32)(((f32)owner->sm.frame - 6.0F + 1.75F) / 3.5F);   // (which drop of the hold: one every 3.5 ticks from the loop's sixth frame)
        if (k < 0) k = 0;
        a->wpn_f[0] = owner->posture.pos.x + lr * (k ? 2.68F : 2.755F);
        a->wpn_f[1] = owner->posture.pos.y + kMouthY[k > 5 ? 5 : k];
    }
    a->pending = 0;
    a->fresh = 1;
    a->init_life = a->life = (s32)ult_vl(w, owner, d->params, "life");
    e->art.life = (f32)a->life;
    a->wpn_b[3] = 0;
    e->situation = SM_AIR;
    set_status(w, e, 0);
}

static void pz_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    a->frame += a->rate;
    if (a->status != 0) {
        if (++PZ_N(a) >= 2) { remove_weapon(w, e); return; }
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    a->life--;
    e->art.life = (f32)a->life;
    script_step(w, e, &e->scripts[0], a->rate, was);
    pz_boost(w, e);
    if (a->life <= 0) set_status(w, e, ULT_WS_PZ_END);
}

static void pz_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    e->situation = SM_AIR;
    if (a->status != 0) return;
    if (!a->fresh) {   // (the record of the make shows the place and speed it was given)
        f32 mx = ult_vl(w, e, "param_water", "speed_max_y");
        a->speed[1] -= ult_vl(w, e, "param_water", "accel_y");
        if (a->speed[1] > mx) a->speed[1] = mx;
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
    }
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
}

static void pz_hit(World *w, Entity *e)
{
    if (ult_art(e)->status == 0) set_status(w, e, ULT_WS_PZ_HIT);   // (a hit on a fighter or a shield: the pop is in the record of the contact)
}

static void iv_status(World *w, Entity *e, s32 status)
{
    (void)status;
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_PZ_WATER) { pz_status(w, e, status); return; }
    if (e->art.kind == ULT_WK_PFUSH_SEED && status == ULT_WS_IV_SEED_HIT) {   // (the pop: the water's, ult.pfushigisou.seed-pop)
        hitbox_clear_all(&e->hit);
        a->motion = 0x5672ed073ULL;
        a->speed[0] = a->speed[1] = 0.0F;
        a->frame = 0.0F;
        PZ_N(a) = 0;
        return;
    }
    if (e->art.kind == ULT_WK_BRAVE_SLEEP) xart_motion(w, e, "sleep", "game_sleep");   // (ref: lua2cpp_brave brave_sleep START main +0x47170: motion 0x050f33c2ac)
    else if (e->art.kind == ULT_WK_PFUSH_LEAF) xart_motion(w, e, "move", "game_move");
    else if (a->pkw[1]) xart_motion(w, e, "move_hard", "game_movehard");   // (the last seed of a Bullet Seed)
    else xart_motion(w, e, "move", "game_move");
}

static void iv_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    if (d->kind == ULT_WK_PZ_WATER) { pz_generate(w, owner, e, d); return; }
    UltArticle *a = ult_art(e);
    bool leaf = d->kind == ULT_WK_PFUSH_LEAF, sleep = d->kind == ULT_WK_BRAVE_SLEEP;
    f32 lr = (f32)owner->posture.facing;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->air = owner->situation != SM_GROUND;
    a->born = w->tick;
    a->pkw[1] = !leaf && ult_cext(owner)->status == 484;   // HARD: the seed the loop's end makes (SPECIAL_N_END, 484; claim ult.pfushigisou.seed-hard): listed from the record of its generate
    f32 sp[5];
    if (oracle(w, owner, (a->pkw[1] || leaf || sleep) ? "item.spawn" : "item.spawn_next", sp, sizeof sp)) {
        e->posture.pos = e->posture.pos_prev = v3(sp[0], sp[1], sp[4]);
        a->speed[0] = sp[2];
        a->speed[1] = sp[3];
    } else if (sleep) {   // ref: param_special_lw sleep_offset_x / _y from the fighter, param_sleep speed along its facing
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ult_vl(w, e, "param_special_lw", "sleep_offset_x"), owner->posture.pos.y + ult_vl(w, e, "param_special_lw", "sleep_offset_y"), 0.0F);
        a->speed[0] = lr * ult_vl(w, e, "param_sleep", "speed");
        a->speed[1] = 0.0F;
    } else if (leaf) {
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ult_vl(w, e, "param_special_s", a->air ? "air_shoot_offset_x" : "shoot_offset_x"),
                                                  owner->posture.pos.y + ult_vl(w, e, "param_special_s", a->air ? "air_shoot_offset_y" : "shoot_offset_y"), 0.0F);
        a->speed[0] = lr * ult_vl(w, e, "param_special_s", "shoot_s_speed");
        a->speed[1] = 0.0F;
    } else {
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x - lr * 0.3F, owner->posture.pos.y + 11.5F, 0.0F);
        a->speed[0] = 0.0F;
        a->speed[1] = ult_vl(w, e, "param_seed", "shoot_speed_y");
    }
    e->posture.facing = owner->posture.facing;
    if (a->pkw[1]) {   // the status change of this tick (the loop's end) is ordered before the animcmd in the game: the loop's script never made this iteration's seed (the sim runs the old script first); its id is the hard seed's
        for (s32 i = 0; i < w->nentities; i++) {
            Entity *o = &w->entities[i];
            if (o != e && o->kind == SM_KIND_ARTICLE && o->art.kind == ULT_WK_PFUSH_SEED && o->art.spawner == e->art.spawner && ult_cart(o)->born == w->tick && !ult_cart(o)->pkw[1]) {
                e->art.id = o->art.id;
                ult_world(w)->items_spawned--;
                remove_weapon(w, o);
            }
        }
    }
    IV_AGE(a) = 0;
    IV_LEN(a) = sm_sqrtf(a->speed[0] * a->speed[0] + a->speed[1] * a->speed[1]);
    IV_HEAD(a) = ult_atan2(a->speed[1], a->speed[0]);
    a->pending = (a->pkw[1] || leaf || sleep) ? 0 : 1;   // (the sleep box is listed from the record after its generate too)   // (made in the fighter's update, listed from the next record with its place untouched: claim ult.fox.bullet-spawn; the hard seed and the leaf join at once)
    a->fresh = (a->pkw[1] || leaf || sleep) ? 1 : 0;
    a->init_life = a->life = (s32)ult_vl(w, e, sleep ? "param_sleep" : leaf ? "param_leafcutter" : "param_seed", "life");
    e->art.life = (f32)a->life;
    a->no_stale = leaf ? 0 : 1;   // (the second Razor Leaf of sp_pfushigisou_razor hits for 8.736 = 8 x 1.092 where the first took 10.08: the leaf is staled like an attack and enters the queue)
    a->power_mul = leaf ? 1.0F : 1.05F;   // (the staled leaf takes the freshness bonus 1.05 from the queue, not twice)   // (the leaf's hit on Fox: 8 x 1.05 x 0.9 = 7.56, the breaths' factor; claim ult.pfushigisou.leaf-power)
    e->situation = SM_AIR;
    set_status(w, e, ULT_WS_IV_MOVE);
}

static void iv_act(World *w, Entity *e)
{
    if (e->art.kind == ULT_WK_PZ_WATER) { pz_act(w, e); return; }
    UltArticle *a = ult_art(e);
    f32 was = a->frame;
    a->frame += a->rate;
    if (e->art.kind == ULT_WK_PFUSH_SEED && a->status == ULT_WS_IV_SEED_HIT) {   // (two records of the pop, then gone: fx sweep pfushigisou nb 2296 .. 2297)
        if (++PZ_N(a) >= 2) remove_weapon(w, e);
        return;
    }
    a->life--;
    e->art.life = (f32)a->life;
    IV_AGE(a)++;
    script_step(w, e, &e->scripts[0], a->rate, was);
    if (e->art.kind == ULT_WK_PFUSH_LEAF) {   // the brake, along the direction it flies
        f32 brake = ult_vl(w, e, "param_leafcutter", "brake");
        if (IV_LEN(a) > brake) IV_LEN(a) -= brake;
        else IV_LEN(a) = 0.0F;
    }
    if (a->life <= 0) remove_weapon(w, e);
}

static void iv_move(World *w, Entity *e)
{
    if (e->art.kind == ULT_WK_PZ_WATER) { pz_move(w, e); return; }
    UltArticle *a = ult_art(e);
    e->situation = SM_AIR;
    if (e->art.kind == ULT_WK_PFUSH_SEED && a->status == ULT_WS_IV_SEED_HIT) { e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F); return; }
    if (e->art.kind == ULT_WK_PFUSH_LEAF) {
        f32 sn, cs, bmul = ult_vl(w, e, "param_leafcutter", "bound_speed_mul"), mx = ult_vl(w, e, "param_leafcutter", "reangle_max") * (ULT_PI / 180.0F);
        s32 every = (s32)ult_vl(w, e, "param_leafcutter", "reangle_frame") + 1;
        bool turn = every > 0 && IV_AGE(a) % every == 0;
        ult_sincos(IV_HEAD(a), &sn, &cs);
        f32 vx = cs * IV_LEN(a), vy = sn * IV_LEN(a), y = 0.0F;
        UltIvFeed fd = { .id = e->art.id, .tick = w->tick, .vx = 0.0F, .vy = 0.0F };
        bool fed = oracle(w, e, "item.vel", &fd, sizeof fd);
        f32 p0y = e->posture.pos.y, p0x = e->posture.pos.x;
        e->posture.pos.x = p0x + vx, e->posture.pos.y = p0y + vy;
        if (vy < 0.0F && t3_floor(w, e, 3.0F, &y)) {   // the floor under its circle of 3.0: the step runs to the touch (a fraction f of it), the rest goes the way it bounced, the height stands at floor + 3.0
            f32 dy = p0y - (p0y + vy), f = dy > 0.0F ? (p0y - y) / dy : 1.0F, nvx, nvy;
            if (f < 0.0F) f = 0.0F;
            if (f > 1.0F) f = 1.0F;
            if (fed) nvx = fd.vx, nvy = fd.vy;   // (traced: the mirror and the turn of this update in one)
            else {
                nvx = vx * bmul, nvy = -vy * bmul;
                if (turn) {
                    f32 c2, s2, d = mx * ((f32)rng_gameplay(w, e->art.spawner, "ult.pfushigisou.leaf-turn", 1024) / 512.0F - 1.0F);
                    ult_sincos(d, &s2, &c2);
                    f32 tx = nvx * c2 - nvy * s2, ty = nvx * s2 + nvy * c2;
                    nvx = tx, nvy = ty;
                }
            }
            e->posture.pos.x = p0x + f * vx + (1.0F - f) * nvx / bmul;   // (the rest of the step runs at the speed the bounce took, claim ult.pfushigisou.leaf-bounce)
            e->posture.pos.y = y;
            e->situation = SM_GROUND;
            IV_LEN(a) = sm_sqrtf(nvx * nvx + nvy * nvy);
            IV_HEAD(a) = ult_atan2(nvy, nvx);
            a->speed[0] = nvx, a->speed[1] = nvy;
        } else {
            if (turn) {
                if (fed) IV_HEAD(a) = ult_atan2(fd.vy, fd.vx);
                else IV_HEAD(a) += mx * ((f32)rng_gameplay(w, e->art.spawner, "ult.pfushigisou.leaf-turn", 1024) / 512.0F - 1.0F);
                ult_sincos(IV_HEAD(a), &sn, &cs);
                vx = cs * IV_LEN(a), vy = sn * IV_LEN(a);
                e->posture.pos.x = p0x + vx, e->posture.pos.y = p0y + vy;
            }
            a->speed[0] = vx, a->speed[1] = vy;
        }
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        return;
    }
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
}

static void iv_collide(World *w, Entity *e) { (void)w, (void)e; }

static void iv_hit(World *w, Entity *e)
{
    if (e->art.kind == ULT_WK_PZ_WATER) { pz_hit(w, e); return; }
    // a seed's hit on a fighter or a shield pops it as the water's does: status 2 in the record of the contact, the box gone, the place kept, removed two records later (the FX sweep's
    // pfushigisou nb / nb_air: every seed that hits Mario; the sim's flew on to its life's end). Claim ult.pfushigisou.seed-pop
    if (e->art.kind == ULT_WK_PFUSH_SEED && ult_art(e)->status == ULT_WS_IV_MOVE) { set_status(w, e, ULT_WS_IV_SEED_HIT); return; }
    if (e->art.outcome & SM_AOUT_SHIELD) ult_art(e)->ended = 1;
}
