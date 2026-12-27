// ult_article_breath.inc — wave 9 of the weapons (research/ultimate/status_interpreter.md section 25a); included by ult_article_tier4.inc before its dispatch.

// --- the ground-skimming breaths: Bowser's, Giga Bowser's and Charizard's (claims ult.breath.*) -------------------------------------------------------------------------------------
// ref: lua2cpp_koopag koopag_breath MOVE (pre: AIR / WEAPON_KT_NORMAL / GC_KEEP; main +0x18950: HIT_FRAME = param_breath hit_frames, LIFE = life, the energy NORMAL set to cos / sin of the angle the
// fighter gave times (min_speed + 0.1 rand(10) (max_speed - min_speed)) times its speed multiplier, the motion "move"; each update fn_193c0: HIT_FRAME and LIFE count down, the attack is cleared
// when HIT_FRAME is out, a floor touch is an msc command to the native code that follows the floor, the model is turned along the speed and scaled 0.2 growing with the status frame) and the
// game script game_move (the hitbox: damage 2.0 / 1.4 / 0.8 at frames 0 / 7 / 15 for Giga Bowser). The angle, the speed multiplier and the place come from the fighter's joint and a native
// work, so the place and the velocity of the first record are the trace's (oracle item.spawn, claim ult.breath.spawn); the rest is a fit (ult.breath.floor): the speed is constant, a floor touch
// turns it from a descent of `a` degrees to an ascent of `b(a)` (the table below, one curve for the three fighters), the next records of contact add 0.9 - 0.0215 b degrees each, and the rhombus (3.6 below
// the place, scaled 0.2 + slope per motion frame up to 1.4) stands on the floor.
#define BF_TOUCH(a) ((a)->pkw[0])   // the floor was touched
#define BF_LAST(a) ((a)->pkw[1])    // the life is out: the end follows this record's move (Charizard's)
#define BF_HF(a) ((a)->pkw[2])      // HIT_FRAME left
#define BF_CAP(a) ((a)->pkf[1])     // the scale it stops growing at (Giga Bowser's falls a little every tick the breath is held)
#define BF_SLOPE(a) ((a)->pkf[0])   // how fast the rhombus grows: 0.1 x (size rate - 0.2) x the speed multiplier of the record it was made on, per motion frame
#define BF_HOLD(a) ((a)->pkf[2])    // the hold's age at this breath's birth, in records (1 = the first breath of a hold): the hit's scale curve below

static bool bf_kind(s32 kind) { return kind == ULT_WK_KOOPA_BREATH || kind == ULT_WK_KOOPAG_BREATH || kind == ULT_WK_PLIZARDON_BREATH; }
static bool bf_cz(s32 kind) { return kind == ULT_WK_PLIZARDON_BREATH; }

// The scale of the hit loop's sphere (claim ult.hit.breath-scale; the weapon's model scale, which the loop multiplies the traced size by): 0.2 + k (f + 1) for the motion frame f, with
// k = (1 - c u) (A - r u) for u = BF_HOLD (the same product for the three, which also swaps c and r / A: the two roots of one fit). Bowser A 0.18, c 0.003341, r 0.000524 (read at u 1 .. 64 and
// frames 0 .. 9: the scale reaches 1.4156 at the ninth frame of the breath of u 57, so Bowser's breath has no cap at 1 or 1.4); Giga Bowser A 0.18, c 0.00256, r 0.000299 (the first three frames of
// nine breaths of sp_koopag_w45a_nhold, exact to 5 digits: the later frames are unmeasured, so his curve is also taken uncapped); Charizard A 0.08, c 0.002634, r 0.00028 with a cap 1 - c u
// that was read directly (sp_plizardon_flamehold, 30 breaths). Not a game parameter (the growth is native code): fitted.
f32 ult_breath_hit_scale(const Entity *e)
{
    const UltArticle *a = ult_cart(e);
    f32 aa, c, r;
    if (e->art.kind == ULT_WK_KOOPA_BREATH) aa = 0.18F, c = 0.003341F, r = 0.000524F;
    else if (e->art.kind == ULT_WK_KOOPAG_BREATH) aa = 0.18F, c = 0.00256F, r = 0.000299F;
    else if (e->art.kind == ULT_WK_PLIZARDON_BREATH) aa = 0.08F, c = 0.002634F, r = 0.00028F;
    else return 1.0F;
    f32 u = BF_HOLD(a), cap = 1.0F - c * u, k = cap * (aa - r * u), sc = 0.2F + k * (f32)((s32)a->frame + 1);
    if (e->art.kind == ULT_WK_KOOPAG_BREATH) { f32 gcap = 1.4F - 0.002F * u; return sc < gcap ? sc : gcap; }   // (Giga Bowser's: capped at 1.4 less 0.002 per record of the hold's age, claim ult.hit.breath-scale-giga-cap; sp_koopag_w46d_nhold0)
    if (e->art.kind != ULT_WK_PLIZARDON_BREATH) return sc;   // (Bowser's: no cap seen)
    return sc < cap ? sc : cap;
}

// the angle the speed takes off the floor (degrees above the horizontal) by the angle it came down at (degrees below it): 20 samples of the three fighters' first contact records
static f32 bf_leave(f32 a)
{
    static const f32 kA[20] = { 18.80F, 21.73F, 22.52F, 23.90F, 30.62F, 32.15F, 37.71F, 41.51F, 43.36F, 46.40F, 47.90F, 49.10F, 51.63F, 53.31F, 53.95F, 59.77F, 59.87F, 62.23F, 65.29F, 66.17F };
    static const f32 kB[20] = { 14.08F, 12.95F, 12.65F, 12.14F, 9.79F, 9.30F, 7.60F, 6.53F, 6.04F, 5.28F, 4.92F, 4.65F, 4.09F, 3.74F, 3.61F, 2.54F, 2.52F, 2.14F, 1.70F, 1.58F };
    if (a <= kA[0]) return kB[0] + (kA[0] - a) * 0.386F;
    for (s32 i = 1; i < 20; i++)
        if (a <= kA[i]) return kB[i - 1] + (kB[i] - kB[i - 1]) * (a - kA[i - 1]) / (kA[i] - kA[i - 1]);
    return kB[19];
}

static void bf_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    if (status == ULT_WS_BF_MOVE) { xart_motion(w, e, "move", "game_move"); return; }
    hitbox_clear_all(&e->hit);   // END: no hitbox, the motion from its frame 0
    a->frame = 0.0F;
}

static void bf_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->air = owner->situation != SM_GROUND;
    a->born = w->tick;
    f32 sp[5];
    if (oracle(w, owner, "item.spawn", sp, sizeof sp)) {
        e->posture.pos = e->posture.pos_prev = v3(sp[0], sp[1], sp[4]);
        a->speed[0] = sp[2];
        a->speed[1] = sp[3];
    } else {   // no trace to read the joint from: the mouth is 14 forward and 10 up, the breath leaves 35 degrees down at the middle speed
        const char *lo = bf_cz(d->kind) ? "speed_min" : "min_speed", *hi = bf_cz(d->kind) ? "speed_max" : "max_speed";
        f32 s = 0.5F * (ult_vl(w, e, "param_breath", lo) + ult_vl(w, e, "param_breath", hi)), sn, cs;
        ult_sincos(35.0F * (ULT_PI / 180.0F), &sn, &cs);
        e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * 14.0F, owner->posture.pos.y + 10.0F, 0.0F);
        a->speed[0] = lr * s * cs;
        a->speed[1] = -s * sn;
    }
    e->posture.facing = owner->posture.facing;
    // the growth of the collision rhombus: 0.2 + slope x frame up to 1.4, the slope falling a little every tick the fighter holds the breath (the speed multiplier ramps down with it, Charizard's
    // flat from a smaller start): the first breath starts at 0.1 x 1.2 x 1.4937, the next ones from the previous breath's slope
    f32 slope = bf_cz(d->kind) ? 0.0795F : 0.17924F, dec = bf_cz(d->kind) ? 0.00047F : (d->kind == ULT_WK_KOOPA_BREATH ? 0.0011F : 0.00074F);
    f32 cap = d->kind == ULT_WK_KOOPAG_BREATH ? 1.398F : 1.4F;
    {
        const Entity *prev = NULL;
        for (s32 i = 0; i < w->nentities; i++) {
            const Entity *o = &w->entities[i];
            if (o != e && o->kind == SM_KIND_ARTICLE && o->art.kind == d->kind && o->art.spawner == e->art.spawner && ult_cart(o)->born < w->tick && (!prev || ult_cart(o)->born > ult_cart(prev)->born)) prev = o;
        }
        a->pkf[2] = prev ? ult_cart(prev)->pkf[2] + (f32)(w->tick - ult_cart(prev)->born) : 1.0F;   // (BF_HOLD: records since the hold's first breath, 1 at it)
        if (prev) slope = BF_SLOPE(ult_cart(prev)) - dec * (f32)(w->tick - ult_cart(prev)->born);
        if (prev) cap = BF_CAP(ult_cart(prev)) - (d->kind == ULT_WK_KOOPAG_BREATH ? 0.002F : 0.0F) * (f32)(w->tick - ult_cart(prev)->born);
    }
    BF_SLOPE(a) = slope;
    BF_CAP(a) = cap;
    a->pending = 0;
    a->fresh = 1;
    a->init_life = a->life = (s32)ult_vl(w, e, "param_breath", "life");
    e->art.life = (f32)a->life;
    BF_HF(a) = (s32)ult_vl(w, e, "param_breath", bf_cz(d->kind) ? "hit_frame" : "hit_frames");
    BF_TOUCH(a) = 0;
    BF_LAST(a) = 0;
    a->no_stale = 1;
    a->power_mul = 1.05F;
    e->situation = SM_AIR;
    set_status(w, e, ULT_WS_BF_MOVE);
}

static void bf_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == ULT_WS_BF_END) {   // five records standing (Charizard's), then gone
        if (a->frame >= 4.0F) { remove_weapon(w, e); return; }
        a->frame += 1.0F;
        return;
    }
    f32 was = a->frame;
    a->frame += a->rate;
    a->life--;
    e->art.life = (f32)a->life;
    if (--BF_HF(a) <= 0) hitbox_clear_all(&e->hit);
    else script_step(w, e, &e->scripts[0], a->rate, was);
    if (a->life <= 0) {
        if (bf_cz(e->art.kind)) BF_LAST(a) = 1;
        else remove_weapon(w, e);
    }
}

static void bf_move(World *w, Entity *e)
{
    (void)w;
    UltArticle *a = ult_art(e);
    if (a->status != ULT_WS_BF_MOVE) return;
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->situation = SM_AIR;
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
}

static void bf_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status != ULT_WS_BF_MOVE) return;
    f32 sc = 0.2F + BF_SLOPE(a) * (f32)(s32)a->frame, y = 0.0F;
    if (sc > BF_CAP(a)) sc = BF_CAP(a);
    if (t3_floor(w, e, 3.6F * sc, &y)) {
        e->posture.pos.y = y;
        e->situation = SM_GROUND;
        f32 vx = a->speed[0], vy = a->speed[1], ax = vx < 0.0F ? -vx : vx, sp = sm_sqrtf(vx * vx + vy * vy), up, sn, cs;
        if (vy < 0.0F && !BF_TOUCH(a)) up = bf_leave(ult_atan2(-vy, ax) * (180.0F / ULT_PI));
        else {   // each record of contact lifts it a little less than a degree (0.9 - 0.0215 b: fitted to the contact records of the three breaths)
            up = ult_atan2(vy, ax) * (180.0F / ULT_PI);
            up += 0.9F - 0.0215F * up;
        }
        BF_TOUCH(a) = 1;
        ult_sincos(up * (ULT_PI / 180.0F), &sn, &cs);
        a->speed[0] = (vx < 0.0F ? -1.0F : 1.0F) * sp * cs;
        a->speed[1] = sp * sn;
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    }
    if (BF_LAST(a)) {
        a->speed[0] = a->speed[1] = 0.0F;
        set_status(w, e, ULT_WS_BF_END);
    }
}

static void bf_hit(World *w, Entity *e)
{
    (void)w;
    if (e->art.outcome & SM_AOUT_SHIELD) ult_art(e)->ended = 1;
}
