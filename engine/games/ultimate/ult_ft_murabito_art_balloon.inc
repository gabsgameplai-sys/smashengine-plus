// ult_ft_murabito_art_balloon.inc — Balloon Trip's balloons (Villager's and Isabelle's pair, WEAPON_KIND_MURABITO_BALLOON / SHIZUE_BALLOON): the attached place, the detach at the landing and the
// free flight; claim ult.shizue.balloon-places, research/ultimate/status_interpreter.md 54h.
// Included from ult_article_tier1.inc (static helpers of ult_article.c are in scope).

#include <stdlib.h>

// The records of a balloon: the pair is born together at the up special's frame 5 (the air clip) or 7 (the ground clip); state 0 hangs from the fighter's model, state 2 flies free for 120 records.
// The fighter's SPECIAL_HI_LANDING (492) lets them go: both stay at the attached place of that record, with the speeds below; from the next record the x speed approaches 0 by 0.005 a tick, the y speed
// rises 0.03 a tick and the place moves by the new speed (sp_shizue_air 1087 .. 1206: (-0.5795, 0.1677) and (0.2790, -0.3117), the 4 draws of the game's `state2` stream are the speeds; the
// sim keeps the first sample, which five of the six recordings show).
#define MB_LIFE 120

// The attached place. Villager's pair rides the fighter's `throw` joint (x and y of its world place, depth 0: the trace's balloon equals the joint to 0.01 over the 76 records of the loop,
// sp_murabito_uphit 368 .. 444, the 0.1 drift being the joint's); Isabelle's rise out of the settling clip of the first ten records and then stand 16.536 over her (the 17 records of
// claim ult.shizue.balloon-places), x mirrored with her facing
static void mb_place(World *w, Entity *e)
{
    const Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER) return;
    const UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_SHIZUE_BALLOON) {
        static const f32 kRel[10][2] = { { 1.0F, 13.882056F }, { 1.0F, 14.929392F }, { 0.740747F, 15.825872F }, { 0.25926F, 16.85734F }, { 0.0F, 17.774612F },
                                         { 0.0F, 18.117755F }, { 0.0F, 17.86976F }, { 0.0F, 17.326261F }, { 0.0F, 16.783094F }, { 0.0F, 16.536343F } };
        u32 age = w->tick - a->born;
        if (age > 9) age = 9;
        e->posture.pos.x = own->posture.pos.x - (f32)own->posture.facing * kRel[age][0];
        e->posture.pos.y = own->posture.pos.y + kRel[age][1];
    } else {
        Vec3 j;
        if (!ult_joint_world(w, own, H("throw"), &j)) return;
        e->posture.pos.x = j.x;
        e->posture.pos.y = j.y;
    }
    e->posture.pos.z = 0.0F;
}

// Villager's let-go record shows the balloon at the `throw` joint of the pose the owner had BEFORE the landing status changed his motion (sp_murabito_uphit 445: the joint at
// (-8.8668, 13.8955, 0.4294), the old clip one frame on; the landing clip's first pose puts it at (-9.3473, 13.7581, 1.6443)), with the joint's depth; the loop records show depth 0.
// The balloon notes the owner's motion and frame at every record of the loop and reads the joint again from them (claim ult.shizue.balloon-places).
static void mb_letgo_place(World *w, Entity *e, Entity *own)
{
    UltArticle *a = ult_art(e);
    UltExt *ox = ult_ext(own);
    const u64 om = ox->motion;
    const f32 of = ox->frame;
    ox->motion = (u64)(u32)a->pkw[4] | ((u64)(u32)a->pkw[5] << 32);
    ox->frame = a->pkf[0] + a->pkf[1];
    Vec3 j;
    const bool ok = ult_joint_world(w, own, H("throw"), &j);
    ox->motion = om;
    ox->frame = of;
    if (!ok) return;
    e->posture.pos.x = j.x;
    e->posture.pos.y = j.y;
    e->posture.pos.z = j.z;
}

static void mb_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    const bool vil = e->art.kind != ULT_WK_SHIZUE_BALLOON && own && own->kind == SM_KIND_FIGHTER;
    if (a->status == 0) {
        e->situation = w->tick == a->born ? SM_GROUND : SM_AIR;
        mb_place(w, e);
        if (vil) {
            const UltExt *ox = ult_cext(own);
            a->pkw[4] = (s32)(u32)(ox->motion & 0xFFFFFFFFu);
            a->pkw[5] = (s32)(u32)(ox->motion >> 32);
            a->pkf[0] = ox->frame;
            a->pkf[1] = ox->rate;
        }
    } else if (a->status == 2 && a->life == a->init_life) {
        mb_place(w, e);   // (the record of the let-go still shows the attached place)
        if (vil && a->pkw[4]) mb_letgo_place(w, e, own);
    }
}

// The status the owner's lua sets (Article.change_status_exist): DETACH (2). ref: lua2cpp_murabito/shizue shizue_balloon DETACH main: the speed is (base_speed_x + randf x random_speed_x, negated for
// the balloon numbered 0) by base_speed_y + randf x random_speed_y, accel_y up, decel_x braking, the life param_balloon life
static void mb_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    // BURST (1): the up special's end (lua2cpp_murabito fn_1f700, SPECIAL_HI end) bursts the pair when the next status is none of Balloon Trip's own nor the
    // ledge catch (a hit, a KO): hidden and out of the hit from that record (BURST main: Visibility.set_whole(0), Hit.set_whole(OFF)), gone the next. Before it the
    // burst was not taken and the balloons hung where the owner was hit for the match (the fuzzer's obj_stuck / obj_long_lived 256 / 471); claim ult.murabito.balloon-burst
    if (status == 1) {
        a->visible = 0;
        hitbox_clear_all(&e->hit);
        return;
    }
    if (status != 2) return;
    // sv_math::randf(h"weapon", 1) twice per balloon, x then y: the game's weapon stream (claim ult.rng.streams)
    u32 wx = 0, wy = 0;
    (void)ult_game_rand(w, ult_h40("weapon"), &wx);
    (void)ult_game_rand(w, ult_h40("weapon"), &wy);
    const f32 r1 = (f32)wx * 1.0F * 2.3283064e-10F, r2 = (f32)wy * 1.0F * 2.3283064e-10F;
    f32 sx = ult_vl(w, e, "param_balloon", "base_speed_x") + r1 * ult_vl(w, e, "param_balloon", "random_speed_x");
    if (!a->pkw[3]) sx = -sx;
    a->speed[0] = sx;
    a->speed[1] = ult_vl(w, e, "param_balloon", "base_speed_y") + r2 * ult_vl(w, e, "param_balloon", "random_speed_y");
    a->init_life = a->life = (s32)ult_vl(w, e, "param_balloon", "life");
    e->art.life = (f32)a->life;
    e->situation = SM_AIR;
}

static void mb_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    a->frame += a->rate;
    if (a->frame > 6.0F) a->frame = 6.0F;   // (the wait clip's last frame holds: the records show 6.0 from the seventh on)
    if (a->status == 1) { remove_weapon(w, e); return; }   // (burst: gone the record after)
    if (a->status != 2) return;
    const f32 dx = ult_vl(w, e, "param_balloon", "decel_x"), lim = ult_vl(w, e, "param_balloon", "limit_speed_y");
    if (a->speed[0] > 0.0F) a->speed[0] = a->speed[0] - dx < 0.0F ? 0.0F : a->speed[0] - dx;
    else if (a->speed[0] < 0.0F) a->speed[0] = a->speed[0] + dx > 0.0F ? 0.0F : a->speed[0] + dx;
    a->speed[1] += ult_vl(w, e, "param_balloon", "accel_y");
    if (a->speed[1] > lim) a->speed[1] = lim;
    if (--a->life <= 0) { remove_weapon(w, e); return; }
    e->art.life = (f32)a->life;
}

static void mb_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status != 2) return;
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
}
