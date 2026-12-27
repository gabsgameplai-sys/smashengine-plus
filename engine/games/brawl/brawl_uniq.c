// brawl_uniq.c — see brawl_uniq.h.
#include "brawl_uniq.h"

#include "brawl_fighter.h"
#include "brawl_kirby_copy.h"

static const BrawlUniq *const kUniq[] = { &kBrawlUniqFox, &kBrawlUniqFalco, &kBrawlUniqWolf, &kBrawlUniqMarth, &kBrawlUniqPikachu,
                                           &kBrawlUniqMetaknight, &kBrawlUniqMario, &kBrawlUniqLuigi, &kBrawlUniqSnake,
                                           &kBrawlUniqIke, &kBrawlUniqZss,
                                           &kBrawlUniqNess, &kBrawlUniqLucas, &kBrawlUniqCaptain, &kBrawlUniqGanon,
                                           &kBrawlUniqDonkey, &kBrawlUniqKoopa, &kBrawlUniqYoshi, &kBrawlUniqPit, &kBrawlUniqSamus, &kBrawlUniqLink, &kBrawlUniqToonLink, &kBrawlUniqPurin, &kBrawlUniqWario,
                                           &kBrawlUniqKirby, &kBrawlUniqDedede, &kBrawlUniqZelda, &kBrawlUniqPeach, &kBrawlUniqGnw, &kBrawlUniqLucario, &kBrawlUniqSheik, &kBrawlUniqDiddy, &kBrawlUniqSonic, &kBrawlUniqPopo, &kBrawlUniqNana, &kBrawlUniqRob,
                                           &kBrawlUniqPokeZenigame, &kBrawlUniqPokeFushigisou, &kBrawlUniqPokeLizardon, &kBrawlUniqOlimar };

const BrawlUniq *brawl_uniq_of_kind(s32 kind)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kUniq); i++)
        if (kUniq[i]->kind == kind) return kUniq[i];
    return NULL;
}

const BrawlUniq *brawl_uniq_for(const World *w, const Entity *e)
{
    const BrawlChar *c = brawl_char(w, e);
    if (!c) return NULL;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kUniq); i++)
        if (kUniq[i]->kind == c->base.kind) return kUniq[i];
    return NULL;
}

// A ported fighter's own statuses are all its own: a status its code doesn't handle runs on its scripts.
bool brawl_special_init(World *w, Entity *e, s32 status)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    if (!u || status < 0x112) return false;
    if (u->init) u->init(w, e, status);
    return true;
}

bool brawl_special_exec(World *w, Entity *e, s32 status)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    if (!u || status < 0x112) return false;
    if (u->exec) u->exec(w, e, status);
    return true;
}

bool brawl_special_exit(World *w, Entity *e, s32 status, s32 next)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    return u && status >= 0x112 && u->exit && u->exit(w, e, status, next);
}

bool brawl_special_fixpos(World *w, Entity *e, s32 status)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    if (u && status < 0x112) return u->fixpos_common && u->fixpos_common(w, e, status);
    return u && u->fixpos && u->fixpos(w, e, status);
}

bool brawl_special_exec_stop(World *w, Entity *e, s32 status)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    return u && status >= 0x112 && u->exec_stop && u->exec_stop(w, e, status);
}

void brawl_special_lr_changed(World *w, Entity *e, s32 status)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    if (u && status >= 0x112 && u->lr_changed) u->lr_changed(w, e, status);
}

bool brawl_special_log(World *w, Entity *e, s32 status, u8 *id, bool *force)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    return u && status >= 0x112 && u->log && u->log(status, id, force);
}

void brawl_special_countered(World *w, Entity *e, Entity *atk, f32 damage)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    if (u && u->countered) u->countered(w, e, atk, damage);
}

void brawl_special_attack(World *w, Entity *e, s32 status)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    if (u && u->attack && status >= BRAWL_FIRST_OWN_STATUS) u->attack(w, e, status);
}

bool brawl_special_kinetic(World *w, Entity *e, s32 type, const f32 sum[2], s32 prev)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    return u && type >= 100 && u->kinetic && u->kinetic(w, e, type, sum, prev);
}

bool brawl_special_kinetic_no_env(World *w, Entity *e, s32 type)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    // (Kirby in a status of a copy ability: the donor's kinetic types, as its kinetic hook; claim brawl.kirby.copy-zelda)
    if (u && u->kind == 0x05) u = brawl_uniq_of_kind(brawl_kirby_copy_code_kind(w, e));
    return u && u->kinetic_no_env && u->kinetic_no_env(type);
}

void brawl_special_energy(World *w, Entity *e, int id, int post)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    if (u && u->energy && brawl_cext(e)->kinetic >= 100) u->energy(w, e, id, post);
}

bool brawl_special_keep_jumps(World *w, Entity *e)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    return u && u->keep_jumps && u->keep_jumps(w, e, brawl_cext(e)->status);
}

void brawl_special_situation(World *w, Entity *e, Situation s)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    if (u && u->situation) u->situation(w, e, s);
}

s32 brawl_special_catch_status(World *w, Entity *g, s32 action)
{
    const BrawlUniq *u = brawl_uniq_for(w, g);
    return u && u->catch_status ? u->catch_status(w, g, action) : -1;
}

void brawl_special_late(World *w, Entity *e, s32 status)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    if (u && u->late && status >= BRAWL_FIRST_OWN_STATUS) u->late(w, e, status);
}

bool brawl_special_counter_sphere(World *w, const Entity *e, Vec3 *centre, f32 *radius)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    return u && u->counter_sphere && u->counter_sphere(w, e, centre, radius);
}

int brawl_special_counter_test(World *w, const Entity *e, Vec3 a0, Vec3 a1, f32 r)
{
    Vec3 c;
    f32 cr;
    if (!brawl_special_counter_sphere(w, e, &c, &cr)) return -1;
    return hit_test_capsules(a0, a1, r, c, c, cr);
}

void brawl_xangle_set(Entity *e, f32 deg)
{
    BrawlExt *x = brawl_ext(e);
    x->xangle_on = 1;
    x->xangle = deg;
}

void brawl_node_override(Entity *e, s16 node, f32 rx_deg, const f32 scale[3])
{
    const f32 r[3] = { rx_deg, 0.0F, 0.0F };
    brawl_node_override_ex(e, 0, node, BRAWL_NOV_RX, r, scale);
}

void brawl_node_override_ex(Entity *e, int slot, s16 node, u8 mask, const f32 rot[3], const f32 scale[3])
{
    BrawlExt *x = brawl_ext(e);
    x->nov[slot].on = 1;
    x->nov[slot].mask = mask;
    x->nov[slot].node = node;
    for (int i = 0; i < 3; i++) x->nov[slot].r[i] = rot[i], x->nov[slot].sc[i] = scale[i];
}

void brawl_node_override_full(Entity *e, s16 node, f32 rx_deg, const f32 scale[3])
{
    const f32 r[3] = { rx_deg, 0.0F, 0.0F };
    brawl_node_override_ex(e, 0, node, BRAWL_NOV_RX | BRAWL_NOV_RY | BRAWL_NOV_RZ, r, scale);
}

bool brawl_special_init_common(World *w, Entity *e, s32 status)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    return u && status < 0x112 && u->init_common && u->init_common(w, e, status);
}

void brawl_special_exec_common(World *w, Entity *e, s32 status)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    if (u && status < 0x112 && u->exec_common) u->exec_common(w, e, status);
}

void brawl_special_exit_common(World *w, Entity *e, s32 status, s32 next)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    if (u && status < 0x112 && u->exit_common) u->exit_common(w, e, status, next);
}

bool brawl_special_refuse(World *w, Entity *e, s32 action)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    return u && action >= 0x112 && u->refuse && u->refuse(w, e, action);
}

bool brawl_special_pick_ready(World *w, Entity *e, s32 *status)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    if (!u || !u->pick_ready || !u->pick_ready(w, e)) return false;
    if (status) *status = u->pick_status;
    return true;
}

void brawl_special_update(World *w, Entity *e)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    if (u && u->update) u->update(w, e);
}

void brawl_special_moved(World *w, Entity *e)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    if (u && u->moved) u->moved(w, e);
}


void brawl_special_act_end(World *w, Entity *e)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    if (u && u->act_end) u->act_end(w, e);
}

// A uniq status's checkDamage: the hit is held (taken as damage and hitlag only)
bool brawl_special_hold(World *w, Entity *e, f32 damage)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    s32 st = brawl_cext(e)->status;
    return u && st >= 0x112 && u->hold && u->hold(w, e, st, damage);
}

// The fighter's own damage transactor (a uniq status's reaction to the hit just logged), -1: the common one
s32 brawl_special_react(World *w, Entity *e, const BrawlDamage *d)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    s32 st = brawl_cext(e)->status;
    return u && st >= 0x112 && u->react ? u->react(w, e, d) : -1;
}

bool brawl_special_link_event(World *w, Entity *g, Entity *v, s32 event)
{
    const BrawlUniq *u = brawl_uniq_for(w, g);
    return u && u->link_event && u->link_event(w, g, v, event);
}

bool brawl_special_no_attacker_stop(const World *w, const Entity *e)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    s32 st = brawl_cext(e)->status;
    return u && u->no_attacker_stop && st >= BRAWL_FIRST_OWN_STATUS && u->no_attacker_stop(st);
}

bool brawl_special_fixpos_pre(World *w, Entity *e, s32 status)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    return u && status >= 0x112 && u->fixpos_pre && u->fixpos_pre(w, e, status);
}

void brawl_special_inhale_event(World *w, Entity *e, Entity *from, s32 event, f32 a, f32 b)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    if (u && u->inhale_event) u->inhale_event(w, e, from, event, a, b);
}

bool brawl_special_can_catch(World *w, const Entity *e, const Entity *v)
{
    const BrawlUniq *u = brawl_uniq_for(w, e);
    return !u || !u->can_catch || u->can_catch(w, e, v);
}
