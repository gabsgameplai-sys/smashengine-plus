// sm_article.c — the shared projectile interface (sm_article.h).
#include "sm_article.h"

#include "sm_sim.h"

Entity *article_spawn(World *w, const GameModule *g, const Entity *owner, s32 kind, u32 id, u32 flags)
{
    s32 credit = owner ? article_credit(w, entity_index(w, owner)) : -1;
    EntityHandle oh = entity_handle(w, owner);   // before the spawn: world_spawn doesn't move entities
    Entity *e = world_spawn(w, SM_KIND_ARTICLE, g);
    if (!e) return NULL;
    e->link.owner = oh;
    e->art.kind = kind;
    e->art.id = id;
    e->art.flags = flags;
    e->art.spawner = oh;
    e->art.credit = (s8)credit;
    e->art.dmg_mul = e->art.speed_mul = 1.0F;
    return e;
}

bool article_take_reflect(World *w, Entity *a)
{
    Entity *by = world_entity(w, a->art.by);
    if (!(a->art.outcome & SM_AOUT_REFLECT) || !by || (a->art.outcome & SM_AOUT_KEEP_OWNER)) return false;
    article_hand_over(w, a, by);
    return true;
}

void article_hand_over(World *w, Entity *a, const Entity *to)
{
    a->link.owner = entity_handle(w, to);
    a->art.credit = (s8)(to ? article_credit(w, entity_index(w, to)) : -1);
    if (a->art.reflects < 255) a->art.reflects++;
}

Entity *article_owner(World *w, const Entity *a) { return world_entity(w, a->link.owner); }

s32 article_credit(const World *w, s32 entity)
{
    if (entity < 0 || entity >= w->nentities) return -1;
    const Entity *e = &w->entities[entity];
    if (e->kind == SM_KIND_FIGHTER) return entity;
    if (e->kind == SM_KIND_ARTICLE || e->kind == SM_KIND_ITEM) return e->art.credit;
    return -1;
}

s32 article_credit_port(const World *w, s32 entity)
{
    s32 f = article_credit(w, entity);
    return f >= 0 && f < w->nentities && w->entities[f].kind == SM_KIND_FIGHTER ? w->entities[f].fighter.port : -1;
}

u32 article_flags(const Entity *a)
{
    u32 f = a->art.flags;
    for (int i = 0; i < SM_HITBOXES; i++) {
        const Hitbox *hb = &a->hit.hb[i];
        if (hb->state == SM_HB_OFF || (hb->flags & SM_HBF_GRAB)) continue;
        if (hb->flags & SM_HBF_REFLECTABLE) f |= SM_ARTF_REFLECTABLE;
        if (hb->flags & SM_HBF_ABSORBABLE) f |= SM_ARTF_ABSORBABLE;
        if (hb->flags & SM_HBF_CLANK) f |= SM_ARTF_CLANK_FIGHTER;
    }
    return f;
}

bool article_tick_life(Entity *a)
{
    a->art.life -= 1.0F;
    return a->art.life <= 0.0F;
}

static const ArticleRules *rules_of(const World *w, const Entity *e)
{
    return world_assets(w)->games[e->game]->article;
}

bool article_reflect(World *w, Entity *a, u32 hb, Entity *by)
{
    const Hitbox *h = &a->hit.hb[hb % SM_HITBOXES];
    const Reflector *r = &by->hit.reflect;
    if (!(r->mode & SM_RFL_REFLECT) || !((h->flags & SM_HBF_REFLECTABLE) || (a->art.flags & SM_ARTF_REFLECTABLE)))
        return false;
    if (r->max_damage > 0 && h->damage > (f32)r->max_damage) return false;
    // (the reflector's position in the article's units: another game's may differ, xg_unit_ratio)
    f32 bx = by->game == a->game ? by->posture.pos.x : by->posture.pos.x * xg_unit_ratio(w, by, a);
    ReflectParams p = { r->dmg_mul, r->speed_mul, bx > a->posture.pos.x ? -1.0F : 1.0F, r->keep_owner, { 0 } };
    // another game's reflector turns it back the way it came: a fast shot met in the boundary's sweep may be past the reflector's
    // centre already (Ultimate's laser at 7 a tick, 5 past Brawl's Wolf), and the side of the centre sent it on (the same game's keep their rule)
    f32 vx = a->posture.pos.x - a->posture.pos_prev.x;
    if (by->game != a->game && (vx > 1e-4F || vx < -1e-4F)) p.dir = vx > 0.0F ? -1.0F : 1.0F;
    a->art.outcome |= SM_AOUT_REFLECT | (p.keep_owner ? SM_AOUT_KEEP_OWNER : 0);
    a->art.by = entity_handle(w, by);
    a->art.dmg_mul = p.dmg_mul;
    a->art.speed_mul = p.speed_mul;
    const ArticleRules *ar = rules_of(w, a);
    if (ar && ar->reflect) ar->reflect(w, a, hb, by, &p);
    return true;
}

bool article_absorb(World *w, Entity *a, u32 hb, Entity *by)
{
    if (!(by->hit.reflect.mode & SM_RFL_ABSORB)) return false;
    return article_absorb_met(w, a, hb, by);
}

bool article_absorb_met(World *w, Entity *a, u32 hb, Entity *by)
{
    const Hitbox *h = &a->hit.hb[hb % SM_HITBOXES];
    if (!((h->flags & SM_HBF_ABSORBABLE) || (a->art.flags & SM_ARTF_ABSORBABLE)))
        return false;
    a->art.outcome |= SM_AOUT_ABSORB;
    a->art.by = entity_handle(w, by);
    const ArticleRules *ar = rules_of(w, a);
    if (ar && ar->absorb) ar->absorb(w, a, hb, by);
    return true;
}

static bool clank_capable(const Entity *e, const Hitbox *h)
{
    return (h->flags & SM_HBF_CLANK) || (e->art.flags & SM_ARTF_CLANK_ARTICLE);
}

void article_detect_articles(World *w, const ArticleMeetPolicy *p)
{
    // articles in spawn order (Link.serial), which doesn't depend on slot reuse
    s32 order[SM_MAX_ENTITIES];
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        if (w->entities[i].kind != SM_KIND_ARTICLE) continue;
        s32 k = n++;
        while (k > 0 && w->entities[order[k - 1]].link.serial > w->entities[i].link.serial) {
            order[k] = order[k - 1];
            k--;
        }
        order[k] = i;
    }
    for (s32 x = 0; x < n; x++) {
        for (s32 y = x + 1; y < n; y++) {
            Entity *a = &w->entities[order[x]], *b = &w->entities[order[y]];
            if (a->kind != SM_KIND_ARTICLE || b->kind != SM_KIND_ARTICLE) continue;   // ended by an earlier pair
            if (a->art.credit >= 0 && (a->art.credit == b->art.credit || article_credit_port(w, a->art.credit) == article_credit_port(w, b->art.credit))) continue;   // (one player's articles, both bodies')
            if (a->game != b->game) continue;   // two games' projectiles pass each other until M7c (crossgame.md §2.11)
            for (u32 i = 0; i < SM_HITBOXES; i++) {
                const Hitbox *ha = &a->hit.hb[i];
                if (ha->state == SM_HB_OFF || ha->state == SM_HB_NEW || (ha->flags & SM_HBF_GRAB)) continue;
                for (u32 j = 0; j < SM_HITBOXES; j++) {
                    const Hitbox *hb = &b->hit.hb[j];
                    if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW || (hb->flags & SM_HBF_GRAB)) continue;
                    bool may = p && p->may_meet ? p->may_meet(w, a, i, b, j) : clank_capable(a, ha) && clank_capable(b, hb);
                    if (!may) continue;
                    bool hit = p && p->test ? p->test(w, a, i, b, j)
                                            : hit_test_capsules(ha->pos_prev, ha->pos, ha->radius, hb->pos_prev, hb->pos, hb->radius);
                    if (!hit) continue;
                    if (p && p->meet) {
                        p->meet(w, a, i, b, j);
                    } else {
                        a->art.outcome |= SM_AOUT_CLANK;
                        b->art.outcome |= SM_AOUT_CLANK;
                        const ArticleRules *ra = rules_of(w, a), *rb = rules_of(w, b);
                        if (ra && ra->clank) ra->clank(w, a, i, b, j);
                        if (rb && rb->clank) rb->clank(w, b, j, a, i);
                    }
                }
            }
        }
    }
}
