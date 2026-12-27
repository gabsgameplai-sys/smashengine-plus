// ult_ft_yoshi.c — Egg Lay after the pull (research/ultimate/status_interpreter.md section 45c).
//
// Yoshi's SPECIAL_N_2 raises its SWALLOW flag at script frame 7; the status's main (fn_281e0) sends the fighter it holds a link event. The victim (CAPTURE_YOSHI, 0xF3) turns on
// FIGHTER_INSTANCE_WORK_ID_FLAG_CAPTURE_YOSHI, goes intangible (body timed 2) and from then on hangs from Yoshi's `throw` joint by the model constraint: its Trans sits under the Rot
// joint, which is on the node. The stop energy it was pulled by is not touched again. Claim ult.yoshi.egg-swallow
#include <string.h>

#include "ult_article.h"
#include "ult_fighters.h"
#include "ult_hit.h"
#include "ult_lua.h"
#include "ult_lua_int.h"
#include "ult_math.h"
#include "ult_status.h"
#include "ult_work.h"

static s32 cv(const char *name)
{
    bool ok = false;
    u32 v = ult_lua_cval(name, &ok);
    return ok ? (s32)v : -1;
}

static bool is_yoshi(const World *w, const Entity *e) { return !strcmp(ult_char(w, e)->base.name, "yoshi") || !strcmp(ult_char(w, e)->base.name, "kirby"); }

// the victim has been swallowed: the status 0xF3 with its work flag on
bool ult_yoshi_swallowed(const Entity *e)
{
    const UltExt *x = ult_cext(e);
    bool on = false;
    s32 id = cv("FIGHTER_INSTANCE_WORK_ID_FLAG_CAPTURE_YOSHI");
    return x->status == 0xF3 && id >= 0 && ult_wk_get_flag(x, (u32)id, &on) && on;
}

// ref: yoshi fn_281e0 (SPECIAL_N_1 / _2 main): SWALLOW -> the link event to LINK_NO_CAPTURE
void ult_yoshi_swallow_event(World *w, Entity *y)
{
    UltExt *x = ult_ext(y);
    if (!is_yoshi(w, y) || x->catch_target < 0 || x->catch_target >= w->nentities) return;
    bool sw = false;
    s32 fid = cv("FIGHTER_YOSHI_STATUS_SPECIAL_N_FLAG_SWALLOW");
    if (fid < 0 || !ult_wk_get_flag(x, (u32)fid, &sw) || !sw) return;
    Entity *v = &w->entities[x->catch_target];
    if (!entity_peer(v, y)) {   // (another game's fighter, held by the boundary: in the mouth, out of sight; its spit is the lay, ult_damage.c throw_hit_body)
        if (xg_held_by(w, v) == entity_index(w, y)) xg_hold_hide(w, v, true);
        return;
    }
    if (v->game != SM_GAME_ULTIMATE || ult_ext(v)->status != 0xF3) return;
    s32 cid = cv("FIGHTER_INSTANCE_WORK_ID_FLAG_CAPTURE_YOSHI");
    if (cid < 0) return;
    (void)ult_wk_set_flag(ult_ext(v), (u32)cid, true);
    v->hit.body.state = (u8)(SM_HURT_NORMAL + 2);   // (HitModule::set_whole(XLU): the swallowed fighter cannot be hit)
    ult_ext(v)->whole_lua = 1;
}

// the swallowed fighter's place: the Rot joint on the throw joint, the Trans under it (x on the node, y a Rot height under it)
void ult_yoshi_swallow_place(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->captured_by < 0 || x->captured_by >= w->nentities) return;
    const Entity *h = &w->entities[x->captured_by];
    Vec3 node = h->posture.pos, rot = e->posture.pos;
    if (!ult_joint_world(w, h, ult_h40("throw"), &node) || !ult_joint_world(w, e, ult_h40("rot"), &rot)) return;
    f32 dy = rot.y - e->posture.pos.y;
    x->throw_joint = v3(rot.x - e->posture.pos.x, dy, 0.0F);   // (the Rot joint's offset from the Trans, kept for the release into the egg: a held fighter's throw_joint is otherwise unused)
    e->posture.pos.x = node.x;
    e->posture.pos.y = node.y - dy;
    // the model constraint lifts it off the floor: the situation is the air from the record after the swallow (the first placement is in the swallow's own record), the jump used
    // by the leaving
    if (x->capture_timer < 100) x->capture_timer++;
    if (x->capture_timer >= 2 && e->situation == SM_GROUND) ult_set_situation(w, e, SM_AIR);
}

Entity *ult_yoshi_egg_lay(World *w, Entity *yoshi, Entity *victim);

static void egg_begin(World *w, Entity *yoshi, Entity *v);
// ref: yoshi fn_281e0 SPIT -> the throw event to the swallowed fighter: it takes the egg for its object and goes to YOSHI_EGG (0xF4). The constraint lets go of it: the Trans joins the
// Rot joint's place (CaptureYoshi's exit_status: Posture.init_pos(pos + the Rot joint's offset from the top)). Claim ult.yoshi.egg-lay-egg
void ult_yoshi_spit_event(World *w, Entity *yoshi)
{
    UltExt *yx = ult_ext(yoshi);
    if (!is_yoshi(w, yoshi) || yx->catch_target < 0 || yx->catch_target >= w->nentities) return;
    bool spit = false, spited = false;
    s32 f1 = cv("FIGHTER_YOSHI_STATUS_SPECIAL_N_FLAG_SPIT"), f2 = cv("FIGHTER_YOSHI_STATUS_SPECIAL_N_FLAG_SPITED");
    if (f1 < 0 || !ult_wk_get_flag(yx, (u32)f1, &spit) || !spit) return;
    if (f2 >= 0 && ult_wk_get_flag(yx, (u32)f2, &spited) && spited) return;
    Entity *v = &w->entities[yx->catch_target];
    if (v->game != SM_GAME_ULTIMATE || !ult_yoshi_swallowed(v)) return;
    egg_begin(w, yoshi, v);
}

static void egg_begin(World *w, Entity *yoshi, Entity *v)
{
    {   // (the Rot joint's offset from the top as the last placement saw it: x is the model's z turned by the facing's yaw)
        const Vec3 off = ult_ext(v)->throw_joint;
        v->posture.pos = v->posture.pos_prev;   // (the constraint's place of the last record: this record's move by the old pull energy is not kept)
        v->posture.pos.y += off.y;
        v->posture.pos.z += off.x;
    }
    Entity *egg = ult_yoshi_egg_lay(w, yoshi, v);
    if (!egg) return;
    s32 oid = cv("FIGHTER_INSTANCE_WORK_ID_INT_YOSHI_EGG_OBJECT_ID");
    if (oid >= 0) (void)ult_wk_set_int(ult_ext(v), (u32)oid, (s32)LUA_OBJID(entity_index(w, egg)));
    s32 st = cv("FIGHTER_STATUS_KIND_YOSHI_EGG");
    if (st >= 0) ult_change_status(w, v, st);
}

// the egg state's motion: the clip the status asks for (0x93adf9e2e) is not in the fighter's list: its first record shows the request, from the next the motion is the invalid one, counting
// up from 0 at a rate of 1 (sp_yoshi_egg_lay 409 .. 412). Claim ult.yoshi.egg-lay-egg
void ult_yoshi_egg_motion(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    (void)w;
    if (x->status != 0xF4 || x->status_frame < 1 || x->xg_egg) return;   // (another game's egg: no egg is drawn, the fighter keeps its held pose)
    x->motion = -1;
    if (x->status_frame == 1) x->rate = 1.0F, x->frame = 0.0F;   // (then the engine's step goes on at the rate the status's exec sets: 1.2 for nine records after a mash, YOSHI_EGG's anim_rate)
}

// the egg's mash, taken before the status's exec reads the clatter: a button press takes 5 off, a stick flick 4, a press with its flick 9 (sp_yoshi_egg_mash: seven presses, 412 .. 436, with the
// drain of ult_special_catch_tick end the egg at 440). Claim ult.yoshi.egg-clatter
void ult_yoshi_egg_mash(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    // YOSHI_EGG's init_status ends the capture (Capture.capture_cut, after it read its holder's facing and place through LINK_NO_CAPTURE): the egg is
    // an ordinary target from then on, Yoshi's own attacks included. Without the cut the hit rules kept the fighter as Yoshi's held victim, open to
    // nobody's hitbox (the playtest's "invulnerable egg"). Taken from the status's second record: the spit's throw damage still lands through the
    // holder in the first (sp_yoshi_egg_lay 409). Claim ult.yoshi.egg-capture-cut
    if (x->status == 0xF4 && x->status_frame >= 1 && x->captured_by >= 0 && x->captured_by < w->nentities) {
        UltExt *xh = ult_ext(&w->entities[x->captured_by]);
        if (xh->catch_target == (s8)entity_index(w, e)) xh->catch_target = -1;
        x->captured = 0;
        x->captured_by = -1;
    }
    // (YOSHI_EGG's init_settings keep it out of the jostle, its fifth argument 0: the kinetic changes of its init and landing do not bring it back; Yoshi walks and dashes through the
    // egg in the game, sp_yoshi_egg_hit 455, sp_yoshi_pbn2_egg_jab 473)
    if (x->status == 0xF4) x->no_jostle = 1;
    if (x->status != 0xF4 || x->status_frame < 1 || x->catch_clatter <= 0.0F) return;
    if (x->pad.trigger & 0x7u) x->catch_clatter -= 5.0F;
    if (x->pad.flick[0] == 0 || x->pad.flick[1] == 0) x->catch_clatter -= 4.0F;
}

// ref: common FighterStatusUniqProcessYoshiEgg_check_damage (the egg's damage check): a hit on the egg takes the percent (x param_special_n damage_mul, DamageModule::set_damage_mul in
// the exec), stops the fighter for the hit's frames and takes damage_add_ x damage_recover (2) off the clatter, the damage BEFORE the egg's multiplier; no reaction, the status stays
// (the clatter's end then breaks the egg: exec_fix_pos -> FALL with the recover speed). sp_yoshi_pbn2_egg_smash 465 (12.8898 of 19.53, broken the record after: 27 x 1.21 left < 39.06),
// sp_yoshi_pbn2_egg_jab 486 (2.4948 of 3.78, 7.26 left < 7.56). Claim ult.yoshi.egg-hit
// the egg's spitter (its params are the egg's: ult_lua.c boma_hook), from the egg article the fighter carries
static const Entity *egg_spitter(const World *w, const Entity *e)
{
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *a = &w->entities[i];
        if (a->kind != SM_KIND_ARTICLE || a->game != SM_GAME_ULTIMATE || a->art.kind != 0x39 || world_entity((World *)w, a->art.spawner) != e || !ult_cart(a)->pkw[2]) continue;
        s32 k = ult_cart(a)->pkw[3] - 1;
        if (k >= 0 && k < w->nentities) return &w->entities[k];
    }
    return NULL;
}

// Another game's Yoshi's egg (ult_xg_egg): YOSHI_EGG's param_special_n reads have no Ultimate spitter to go to, and take Ultimate Yoshi's own
// numbers, the ones its egg reads at home (the native run's reads through the egg's accessor: sp_yoshi_egg_lay, claims ult.yoshi.egg-lay-egg,
// ult.yoshi.egg-clatter, ult.yoshi.egg-hit; two entries are unlabelled). Claim ult.yoshi.xg-egg-params
static const struct { u64 name; f32 v; } kForeignEggParams[] = {
    { 0x73ac73c6cull, 0.7F },      // speed_x
    { 0x74dc00cfaull, 2.0F },      // speed_y
    { 0xa97bf8b38ull, 0.66F },     // damage_mul
    { 0xe71254a8bull, 2.0F },      // damage_recover
    { 0xad4dfce77ull, 100.0F },    // hold_frame
    { 0xe0eaed429ull, 1.8F },      // hold_frame_mul
    { 0xd3f5c3177ull, 7.0F },      // clatter_frame
    { 0x986df9e4dull, 1.2F },      // anim_rate
    { 0xc61e0fa35ull, 0.45F },     // reduct_scale
    { 0x1050120d70ull, 20.0F },    // hold_scale_frame
    { 0xf3b2e424eull, 2.5F },      // recover_speed_y
    { 0xf4c2972d8ull, 0.0F },      // recover_speed_x
    { 0x110ba93f2cull, 7.0F },     // recover_xlu_frame
    { 0x1590004167ull, 0.29F },    // (unlabelled, 21 characters)
    { 0xf95134166ull, 1.0F },      // (unlabelled, 15 characters)
};
bool ult_yoshi_egg_param(const Entity *e, u64 group, u64 name, f32 *out)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE || !ult_cext(e)->xg_egg || ult_cext(e)->status != 0xF4 || group != 0xf899192aaull) return false;   // (param_special_n)
    for (u32 i = 0; i < sizeof kForeignEggParams / sizeof kForeignEggParams[0]; i++)
        if (kForeignEggParams[i].name == name) {
            *out = kForeignEggParams[i].v;
            return true;
        }
    return false;
}

static f32 egg_vl(const World *w, const Entity *e, const Entity *sp, const char *name, f32 absent)
{
    f32 v;
    if (sp) return ult_vl(w, sp, "param_special_n", name);
    return ult_yoshi_egg_param(e, 0xf899192aaull, ult_h40(name), &v) ? v : absent;
}

// DamageModule::set_damage_mul in YOSHI_EGG's exec: param_special_n damage_mul (0.66) of the spitter, read here at the hit
f32 ult_yoshi_egg_damage_mul(const World *w, const Entity *e)
{
    if (ult_cext(e)->status != 0xF4) return 1.0F;
    return egg_vl(w, e, egg_spitter(w, e), "damage_mul", 1.0F);
}

bool ult_yoshi_egg_hit(World *w, Entity *e, f32 dealt, f32 taken, f32 stop_frames)
{
    UltExt *x = ult_ext(e);
    if (x->status != 0xF4) return false;
    const Entity *sp = egg_spitter(w, e);
    e->fighter.percent += taken;
    x->catch_clatter -= dealt * egg_vl(w, e, sp, "damage_recover", 2.0F);
    s32 n = (s32)stop_frames;
    x->stop_damage = n > 0 ? n - 1 : 0;
    x->jostle_ignore = (s32)ult_cp(w, e, "hit_stop_invalid_jostle_frame");
    return true;
}
