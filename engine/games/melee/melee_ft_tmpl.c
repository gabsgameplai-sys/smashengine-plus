// melee_ft_tmpl.c — the generic callbacks of the approximate special moves (melee_ft_tmpl.h).
// Every template fighter's states run these; the rows (melee_ft_tmpl_rows.c) only say which
// animation, how it moves and how it ends.
#include "melee_ft_tmpl.h"

#include <string.h>

#include "melee_env.h"
#include "melee_item.h"
#include "melee_math.h"

#define X(e) melee_ext(e)
#define H(e) (&melee_ext(e)->h)
#define IN(e) (&melee_ext(e)->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define FACING(e) ((f32)(e)->posture.facing)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)
#define GACC1(e) ((e)->kin.ch[KIN_GAME2].x)
#define AF_TRANSN (1u << 31)   // x594_b0: TransN is root motion
#define PAD_B (1u << 9)

// Motion vars of a template state (the state's own; a motion change clears them)
enum { MV_T = 0x0, MV_VX = 0x4, MV_VY = 0x8, MV_FIRED = 0xC };

// --- the rows ----------------------------------------------------------------------------------

#define MT_KINDS (MELEE_FT_EMBLEM + 1)
#define MT_POOL 1024
static MeleeSpecials s_rows[MT_KINDS];
static const MtFighter *s_fighter[MT_KINDS];
static MeleeStateDef s_pool[MT_POOL];
static s32 s_pool_used;
static MeleeItemDef s_items[64];
static const MeleeItemDef *s_item_ptr[MT_KINDS][MELEE_ARTICLES];
static s32 s_nitems;
static bool s_built;

static void mt_enter_n(World *w, Entity *e);
static void mt_enter_s(World *w, Entity *e);
static void mt_enter_hi(World *w, Entity *e);
static void mt_enter_lw(World *w, Entity *e);
static void mt_enter_air_n(World *w, Entity *e);
static void mt_enter_air_s(World *w, Entity *e);
static void mt_enter_air_hi(World *w, Entity *e);
static void mt_enter_air_lw(World *w, Entity *e);
static void mt_anim(World *w, Entity *e);
static void mt_iasa(World *w, Entity *e);
static void mt_phys(World *w, Entity *e);
static void mt_coll(World *w, Entity *e);
static const MeleeItemState kProjStates[MELEE_ITEM_STATES];
static bool proj_destroy(World *w, Entity *it);
static bool proj_reflected(World *w, Entity *it);

static void build(void)
{
    static const MeleeHook kEntry[8] = { mt_enter_n, mt_enter_s, mt_enter_hi, mt_enter_lw,
                                         mt_enter_air_n, mt_enter_air_s, mt_enter_air_hi, mt_enter_air_lw };
    for (s32 i = 0; kMtFighters[i]; i++) {
        const MtFighter *f = kMtFighters[i];
        MeleeSpecials *r = &s_rows[f->kind];
        if (f->base) *r = *f->base;
        s_fighter[f->kind] = f;
        MeleeHook *slot[8] = { &r->special_n, &r->special_s, &r->special_hi, &r->special_lw,
                               &r->special_air_n, &r->special_air_s, &r->special_air_hi, &r->special_air_lw };
        for (s32 k = 0; k < 8; k++)
            if (f->entry[k]) *slot[k] = kEntry[k];
        // the state table: the base row's states, then the template's
        s32 n = f->base ? f->base->nstates : 0;
        for (s32 k = 0; k < f->nst; k++)
            if (f->st[k].ms - MS_COUNT + 1 > n) n = f->st[k].ms - MS_COUNT + 1;
        if (s_pool_used + n > MT_POOL) continue;
        MeleeStateDef *d = &s_pool[s_pool_used];
        s_pool_used += n;
        for (s32 k = 0; f->base && k < f->base->nstates; k++) d[k] = f->base->states[k];
        for (s32 k = 0; k < f->nst; k++) {
            const MtState *s = &f->st[k];
            d[s->ms - MS_COUNT] = (MeleeStateDef){ { s->name, s->ms, -1, mt_anim, mt_iasa, mt_phys, mt_coll }, s->sm, s->move };
        }
        r->states = d;
        r->nstates = n;
        // the articles it fires (ftData.x48_items[0..3]); the base row's own come first
        s32 na = 0;
        for (s32 k = 0; f->base && k < f->base->nitems && k < MELEE_ARTICLES; k++) {
            s_item_ptr[f->kind][k] = f->base->items[k];
            na = k + 1;
        }
        for (s32 k = 0; k < f->nproj && s_nitems < (s32)SM_ARRAY_COUNT(s_items); k++) {
            const MtProj *p = &f->proj[k];
            if (p->article < 0 || p->article >= 4 || s_item_ptr[f->kind][p->article]) continue;
            MeleeItemDef *def = &s_items[s_nitems++];
            *def = (MeleeItemDef){ .kind = p->kind, .name = "tmpl_projectile", .states = kProjStates, .nstates = p->state + 1,
                                   .load_states = (u8)(p->state + 1),
                                   .dmg_dealt = proj_destroy, .reflected = proj_reflected, .clanked = proj_destroy,
                                   .absorbed = proj_destroy, .hit_shield = proj_destroy,
                                   .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_STAGE_END };
            s_item_ptr[f->kind][p->article] = def;
            if (p->article + 1 > na) na = p->article + 1;
        }
        if (na) {
            r->items = s_item_ptr[f->kind];
            r->nitems = na;
        }
    }
    s_built = true;
}

const MeleeSpecials *melee_tmpl_specials(s32 kind)
{
    if (!s_built) build();   // pure function of the const rows: every caller builds the same
    return kind >= 0 && kind < MT_KINDS && s_fighter[kind] ? &s_rows[kind] : NULL;
}

static const MtFighter *fighter_of(const World *w, const Entity *e)
{
    s32 k = melee_char(w, e)->base.kind;
    return k >= 0 && k < MT_KINDS ? s_fighter[k] : NULL;
}

static const MtState *state_of(const MtFighter *f, s32 ms)
{
    for (s32 i = 0; f && i < f->nst; i++)
        if (f->st[i].ms == ms) return &f->st[i];
    return NULL;
}

static const MtState *cur(const World *w, const Entity *e) { return state_of(fighter_of(w, e), e->sm.id); }
static bool air_named(const MtState *s) { return strstr(s->name, "Air") != NULL; }
static bool rising(const MtState *s) { return s->phys == MTP_RISE || s->phys == MTP_AIM || s->phys == MTP_DROP; }

// --- moving ------------------------------------------------------------------------------------

// ref: ft_084E.c:ft_80084FA8 (root motion or traction, doubled above walk speed)
static void phys_root_or_friction(World *w, Entity *e)
{
    f32 friction = ATTR(w, e, ground_friction);
    if (sm_absf(GRV(e)) > ATTR(w, e, walk_max_vel)) friction *= CD(w, friction_when_above_walk_speed);
    if (X(e)->anim_flags & AF_TRANSN) GACC1(e) = X(e)->transn_off.z * FACING(e) - GRV(e);
    else melee_gr_deaccel(e, friction);
    melee_self_from_ground(w, e);
}

// ref: ft_084E.c:ft_80085134 (the air speed is TransN's)
static void phys_root_air(Entity *e)
{
    SELF(e).x = X(e)->transn_off.z * FACING(e);
    SELF(e).y = X(e)->transn_off.y;
}

// the velocity a state starts with (MV_VX / MV_VY): the row's, or the stick's direction
static void start_velocity(World *w, Entity *e, const MtState *s)
{
    (void)w;
    f32 vx = s->vx * FACING(e), vy = s->vy;
    if (s->phys == MTP_AIM) {
        f32 x = LSX(e), y = LSY(e);
        f32 m = melee_sqrtf(x * x + y * y);
        if (m < 0.3F) {
            x = 0.0F;
            y = 1.0F;
        } else {
            x /= m;
            y /= m;
        }
        if (x * FACING(e) < -0.1F) e->posture.facing = -e->posture.facing;
        vx = x * s->vy;
        vy = y * s->vy;
    }
    MV_F(e, MV_VX) = vx;
    MV_F(e, MV_VY) = vy;
}

static void go(World *w, Entity *e, const MtState *s)
{
    for (int i = 0; i < 4; i++) CMD_VAR(e, i) = 0;
    H(e)->throw_flags = 0;
    melee_change_motion(w, e, s->ms, MF_NONE, 0.0F, 1.0F, 0.0F);
    MV_I(e, MV_T) = 0;
    MV_I(e, MV_FIRED) = 0;
    start_velocity(w, e, s);
    if (e->situation == SM_AIR && s->phys == MTP_RISE) SELF(e).y = 0.0F;
    melee_anim_step(w, e);
}

static void enter(World *w, Entity *e, int slot)
{
    const MtFighter *f = fighter_of(w, e);
    const MtState *s = f ? state_of(f, f->entry[slot]) : NULL;
    if (s) go(w, e, s);
}
static void mt_enter_n(World *w, Entity *e) { enter(w, e, 0); }
static void mt_enter_s(World *w, Entity *e) { enter(w, e, 1); }
static void mt_enter_hi(World *w, Entity *e) { enter(w, e, 2); }
static void mt_enter_lw(World *w, Entity *e) { enter(w, e, 3); }
static void mt_enter_air_n(World *w, Entity *e) { enter(w, e, 4); }
static void mt_enter_air_s(World *w, Entity *e) { enter(w, e, 5); }
static void mt_enter_air_hi(World *w, Entity *e) { enter(w, e, 6); }
static void mt_enter_air_lw(World *w, Entity *e) { enter(w, e, 7); }

// --- the article (a straight or falling shot) --------------------------------------------------

enum { PV_VX = 0x0, PV_VY = 0x4, PV_GRAV = 0x8, PV_PX = 0xC, PV_PY = 0x10, PV_FLAGS = 0x14, PV_OX = 0x18, PV_OY = 0x1C };
#define PVF(it, off) (*(f32 *)&melee_item(it)->vars[(off)])
#define PVI(it, off) (*(s32 *)&melee_item(it)->vars[(off)])

static const MtProj *proj_of(const MtFighter *f, s32 kind)
{
    for (s32 i = 0; f && i < f->nproj; i++)
        if (f->proj[i].kind == kind) return &f->proj[i];
    return NULL;
}

static void fire(World *w, Entity *e, const MtFighter *f, s32 kind)
{
    const MtProj *p = proj_of(f, kind);
    if (!p) return;
    Vec3 pos = e->posture.pos;
    pos.x += p->x * FACING(e);
    pos.y += p->y;
    MeleeItemSpawn sp = { kind, e, v3(pos.x, pos.y, 0.0F), FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &sp);
    if (!it) return;
    melee_item_set_state(w, it, p->state);
    melee_item_set_lifetime(w, it, p->life);
    PVF(it, PV_VX) = p->vx * FACING(e);
    PVF(it, PV_VY) = p->vy;
    PVF(it, PV_GRAV) = p->grav;
    PVF(it, PV_PX) = it->posture.pos.x;
    PVF(it, PV_PY) = it->posture.pos.y;
    PVI(it, PV_FLAGS) = (p->bounce ? 1 : 0) | (p->stay ? 2 : 0);
    PVF(it, PV_OX) = p->x * FACING(e);
    PVF(it, PV_OY) = p->y;
}

static bool proj_anim(World *w, Entity *it)
{
    (void)w;
    return article_tick_life(it);
}

static void proj_phys(World *w, Entity *it)
{
    PVF(it, PV_PX) = it->posture.pos.x;
    PVF(it, PV_PY) = it->posture.pos.y;
    Vec3 *v = &it->kin.ch[KIN_SELF];
    if (PVI(it, PV_FLAGS) & 2) {   // stays at its owner's side
        Entity *o = melee_item_owner(w, it);
        *v = v3(0.0F, 0.0F, 0.0F);
        if (o) {
            v->x = o->posture.pos.x + PVF(it, PV_OX) - it->posture.pos.x;
            v->y = o->posture.pos.y + PVF(it, PV_OY) - it->posture.pos.y;
        }
        return;
    }
    PVF(it, PV_VY) -= PVF(it, PV_GRAV);
    if (PVF(it, PV_VY) < -3.0F) PVF(it, PV_VY) = -3.0F;
    *v = v3(PVF(it, PV_VX), PVF(it, PV_VY), 0.0F);
}

// through a floor or a wall: a bouncing shot hops back up, any other ends
static bool proj_coll(World *w, Entity *it)
{
    if (PVI(it, PV_FLAGS) & 2) return false;
    Vec2 q;
    Vec2 a = { PVF(it, PV_PX), PVF(it, PV_PY) }, b = { it->posture.pos.x, it->posture.pos.y };
    if (!melee_item_map_segment(w, a, b, &q, NULL)) return false;
    if (!(PVI(it, PV_FLAGS) & 1) || PVF(it, PV_VY) >= 0.0F) return true;
    it->posture.pos.x = q.x;
    it->posture.pos.y = q.y + 0.5F;
    PVF(it, PV_VY) = 1.6F;
    return false;
}

static bool proj_destroy(World *w, Entity *it) { (void)w, (void)it; return true; }

static bool proj_reflected(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    PVF(it, PV_VX) = -PVF(it, PV_VX);
    m->facing = PVF(it, PV_VX) < 0.0F ? -1.0F : 1.0F;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    return false;
}

#define PROJ_STATE { proj_anim, proj_phys, proj_coll }
static const MeleeItemState kProjStates[MELEE_ITEM_STATES] = { PROJ_STATE, PROJ_STATE, PROJ_STATE, PROJ_STATE,
                                                                PROJ_STATE, PROJ_STATE, PROJ_STATE, PROJ_STATE };

// --- the state callbacks ---------------------------------------------------------------------

static void to_state(World *w, Entity *e, s32 ms)
{
    const MtFighter *f = fighter_of(w, e);
    const MtState *s = state_of(f, ms);
    if (!s) {
        melee_idle_enter(w, e);
        return;
    }
    // the counterpart for the situation the fighter is in
    if (air_named(s) != (e->situation == SM_AIR) && s->alt) {
        const MtState *a = state_of(f, s->alt);
        if (a) s = a;
    }
    go(w, e, s);
}

static void finish(World *w, Entity *e, const MtState *s)
{
    if (s->proj && !MV_I(e, MV_FIRED)) fire(w, e, fighter_of(w, e), s->proj);   // a script without the flag
    // a zip's or a dash's speed doesn't carry on
    if ((rising(s) && (s->phys != MTP_RISE || !(X(e)->anim_flags & AF_TRANSN))) || s->phys == MTP_DASH) {
        SELF(e).x *= 0.25F;
        SELF(e).y *= 0.25F;
        GRV(e) *= 0.25F;
    }
    switch (s->end) {
    case MTE_HELPLESS:
        if (e->situation == SM_AIR) melee_fallspecial_enter(w, e, 0, 1, false, 1.0F, s->lag > 0.0F ? s->lag : 30.0F);
        else melee_wait_enter(w, e, 0.0F);
        break;
    case MTE_NEXT:
    case MTE_HOLD: to_state(w, e, s->next); break;
    default: melee_idle_enter(w, e); break;   // Wait or Fall
    }
}

static void mt_anim(World *w, Entity *e)
{
    const MtFighter *f = fighter_of(w, e);
    const MtState *s = state_of(f, e->sm.id);
    if (!s) return;
    s32 t = ++MV_I(e, MV_T);
    if (s->proj && (H(e)->throw_flags & 1)) {
        H(e)->throw_flags &= ~1;
        fire(w, e, f, s->proj);
        MV_I(e, MV_FIRED) = 1;
    }
    if (s->end != MTE_HOLD && s->hold) {   // a timed state (a zip, a dash): its animation loops
        if (t >= s->hold) finish(w, e, s);
        else if (!melee_anim_remaining(e)) melee_restart_anim(w, e, X(e)->anim_id);
        return;
    }
    if (s->end == MTE_HOLD) {
        bool held = (IN(e)->held[0] & PAD_B) != 0;
        if (t >= s->hold || ((s->flags & MTF_RELEASE) && !held)) {
            finish(w, e, s);
            return;
        }
        if (!melee_anim_remaining(e)) {
            if (held) melee_restart_anim(w, e, X(e)->anim_id);
            else finish(w, e, s);
        }
        return;
    }
    if (!melee_anim_remaining(e)) finish(w, e, s);
}

static void mt_iasa(World *w, Entity *e)
{
    const MtState *s = cur(w, e);
    if (!s || !(s->flags & MTF_IASA) || CMD_VAR(e, 0) == 0) return;
    if (e->situation == SM_AIR) melee_fall_interrupt(w, e);
    else melee_wait_interrupt(w, e);
}

static void phys_air(World *w, Entity *e, const MtState *s)
{
    bool root = (X(e)->anim_flags & AF_TRANSN) != 0 && !(s->flags & MTF_VEL);
    switch (s->phys) {
    case MTP_RISE:
        if (root) phys_root_air(e);
        else SELF(e) = v3(MV_F(e, MV_VX), MV_F(e, MV_VY), 0.0F);
        SELF(e).x += LSX(e) * 0.6F;   // steered by the stick (the decomps' lstick_angle, simplified)
        break;
    case MTP_AIM:
    case MTP_DROP: SELF(e) = v3(MV_F(e, MV_VX), MV_F(e, MV_VY), 0.0F); break;
    case MTP_DASH: SELF(e) = v3(MV_F(e, MV_VX), 0.0F, 0.0F); break;
    case MTP_HOVER: {
        f32 tv = ATTR(w, e, terminal_velocity) * 0.5F;
        SELF(e).y -= ATTR(w, e, gravity) * 0.25F;
        if (SELF(e).y < -tv) SELF(e).y = -tv;
        SELF(e).x *= 0.97F;
        break;
    }
    default:
        if (root) phys_root_air(e);
        else melee_phys_air(w, e);
        break;
    }
}

static void mt_phys(World *w, Entity *e)
{
    const MtState *s = cur(w, e);
    if (!s) return;
    if (e->situation == SM_AIR) {
        phys_air(w, e, s);
        return;
    }
    if (s->phys == MTP_DASH) {
        GRV(e) = MV_F(e, MV_VX);
        melee_self_from_ground(w, e);
        return;
    }
    phys_root_or_friction(w, e);
    // a recovery started on the ground leaves it (the scripts that don't lift it themselves)
    if (rising(s) && (s->phys != MTP_RISE || !(X(e)->anim_flags & AF_TRANSN) || X(e)->transn_off.y > 0.0F) &&
        MV_I(e, MV_T) >= 1) {
        melee_to_air(e);
        phys_air(w, e, s);
    }
}

static void land(World *w, Entity *e, const MtState *s)
{
    const MtState *l = s->land ? state_of(fighter_of(w, e), s->land) : NULL;
    if (l) {
        melee_land_from_air(w, e);
        go(w, e, l);
    } else if (rising(s) || s->end == MTE_HELPLESS) {
        melee_landingfallspecial_enter(w, e, false, s->lag > 0.0F ? s->lag : 30.0F);
    } else if (!air_named(s)) {
        melee_air_to_ground(w, e, s->ms, MF_GROUND_AIR_COLL);
    } else if (s->alt) {
        melee_air_to_ground(w, e, s->alt, MF_GROUND_AIR_COLL);
    } else {
        melee_landing_enter(w, e);
    }
}

static void mt_coll(World *w, Entity *e)
{
    const MtState *s = cur(w, e);
    if (!s) return;
    if (e->situation == SM_AIR) {
        bool falling = SELF(e).y < 0.0F;
        if ((s->flags & MTF_NOLAND) || (rising(s) && !falling)) {
            melee_env_air(w, e, MELEE_AIR_STAY_AIRBORNE, true);
            return;
        }
        u32 fl = MELEE_AIR_PLATFORM_CB;
        if ((s->flags & MTF_LEDGE) && !X(e)->ledge_cooldown) fl |= MELEE_AIR_LEDGE;
        if (melee_env_air(w, e, fl, melee_land_platforms(w, e))) land(w, e, s);
        else if (fl & MELEE_AIR_LEDGE) melee_cliff_catch(w, e);
        return;
    }
    MeleeGround mode = s->phys == MTP_DASH && s->alt ? MELEE_GROUND_RUN_OFF : MELEE_GROUND_STOP;   // runs off into its air form
    if (melee_env_ground(w, e, mode, 5)) return;
    if (s->alt && !air_named(s)) melee_ground_to_air(w, e, s->alt, MF_GROUND_AIR_COLL);
    else if (rising(s) || s->phys == MTP_DASH) melee_to_air(e);
    else melee_fall_enter(w, e);
}
