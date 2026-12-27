// sm_piece.c — runtime collision pieces (sm_piece.h, research/crossgame.md §15).
#include "sm_piece.h"

#include <string.h>

#include "sm_article.h"
#include "sm_sim.h"

static inline Vec2 v2(f32 x, f32 y) { return (Vec2){ x, y }; }

static bool slot_ok(s32 slot) { return slot >= 0 && slot < SM_MAX_PIECES; }

Piece *piece_at(World *w, s32 slot) { return slot_ok(slot) && w->pieces.p[slot].used ? &w->pieces.p[slot] : NULL; }
const Piece *piece_atc(const World *w, s32 slot) { return slot_ok(slot) && w->pieces.p[slot].used ? &w->pieces.p[slot] : NULL; }

f32 piece_k(const World *w, u8 game)
{
    const StageView *v = world_view_for(w, (GameId)game);
    return v ? v->k : 1.0F;
}

// The slot's objects follow the piece: placed (the unit box scaled to its size), moving, on or off.
static void sync(World *w, s32 slot)
{
    const Piece *p = &w->pieces.p[slot];
    StageObject *o = &w->stage.obj[SM_PIECE_OBJ0 + slot * SM_PIECE_OBJS];
    u32 surf = ((p->flags & SM_PIECEF_PASS) ? SM_SURF_PASS : 0u) | ((p->flags & SM_PIECEF_LEDGE) ? (SM_SURF_LEDGE_L | SM_SURF_LEDGE_R) : 0u);
    for (s32 i = 0; i < SM_PIECE_OBJS; i++) {
        StageObject *ob = &o[i];
        memset(ob, 0, sizeof *ob);
        ob->binding = -1;
        bool on = p->used && ((i == SM_PO_TOP && !(p->flags & SM_PIECEF_NOTOP)) || (i == SM_PO_WALLS && (p->flags & SM_PIECEF_WALLS)) ||
                              (i == SM_PO_CEIL && (p->flags & SM_PIECEF_CEIL)));
        if (!on) {
            ob->flags = SM_OBJ_OFF;
            continue;
        }
        ob->offset = p->pos;
        ob->vel = p->vel;
        ob->lin[0] = p->size.x - 1.0F;
        ob->lin[3] = p->size.y - 1.0F;
        if (i == SM_PO_TOP) ob->flags = surf << SM_OBJ_SURF_SHIFT;
    }
}

void pieces_init(World *w)
{
    memset(&w->pieces, 0, sizeof w->pieces);
    for (s32 i = 0; i < SM_MAX_PIECES; i++) sync(w, i);
}

s32 piece_spawn(World *w, s32 owner, u8 game, const PieceDesc *d)
{
    s32 slot = -1;
    for (s32 i = 0; i < SM_MAX_PIECES && slot < 0; i++)
        if (!w->pieces.p[i].used) slot = i;
    if (slot < 0) return -1;
    f32 k = piece_k(w, game);
    Piece *p = &w->pieces.p[slot];
    memset(p, 0, sizeof *p);
    p->used = 1;
    p->flags = d->flags;
    p->game = game;
    p->material = d->material;
    p->kind = d->kind;
    p->serial = w->pieces.serial++;
    p->tick = w->tick;
    p->owner = -1;
    if (owner >= 0 && owner < w->nentities && w->entities[owner].kind != SM_KIND_NONE) {
        p->owner = (s8)owner;
        p->owner_serial = w->entities[owner].link.serial;
    }
    p->pos = v2(d->pos.x / k, d->pos.y / k);
    p->size = v2(d->size.x / k, d->size.y / k);
    p->hp = d->hp;
    memcpy(p->words, d->words, sizeof p->words);
    for (s32 i = 0; i < SM_PIECE_RECS; i++) p->rec[i].attacker = -1;
    w->pieces.n++;
    sync(w, slot);
    return slot;
}

void piece_destroy(World *w, s32 slot)
{
    if (!piece_at(w, slot)) return;
    memset(&w->pieces.p[slot], 0, sizeof w->pieces.p[slot]);
    w->pieces.n--;
    sync(w, slot);
}

void piece_place(World *w, s32 slot, u8 game, Vec2 pos)
{
    Piece *p = piece_at(w, slot);
    if (!p) return;
    f32 k = piece_k(w, game);
    Vec2 q = v2(pos.x / k, pos.y / k);
    p->vel = v2(p->vel.x + (q.x - p->pos.x), p->vel.y + (q.y - p->pos.y));
    p->pos = q;
    sync(w, slot);
}

void piece_set_drift(World *w, s32 slot, u8 game, Vec2 v)
{
    Piece *p = piece_at(w, slot);
    if (!p) return;
    f32 k = piece_k(w, game);
    p->drift = v2(v.x / k, v.y / k);
}

void piece_set_flags(World *w, s32 slot, u8 flags)
{
    Piece *p = piece_at(w, slot);
    if (!p) return;
    p->flags = flags;
    sync(w, slot);
}

void piece_set_size(World *w, s32 slot, u8 game, Vec2 size)
{
    Piece *p = piece_at(w, slot);
    if (!p) return;
    f32 k = piece_k(w, game);
    p->size = v2(size.x / k, size.y / k);
    sync(w, slot);
}

Vec2 piece_pos(const World *w, s32 slot, u8 game)
{
    const Piece *p = piece_atc(w, slot);
    f32 k = piece_k(w, game);
    return p ? v2(p->pos.x * k, p->pos.y * k) : v2(0.0F, 0.0F);
}

Vec2 piece_size(const World *w, s32 slot, u8 game)
{
    const Piece *p = piece_atc(w, slot);
    f32 k = piece_k(w, game);
    return p ? v2(p->size.x * k, p->size.y * k) : v2(0.0F, 0.0F);
}

s32 piece_of_line(const World *w, s32 line)
{
    const Stage *st = world_stage(w);
    s32 slot = st ? stage_line_piece(st, line) : -1;
    return slot >= 0 && w->pieces.p[slot].used ? slot : -1;
}

u32 world_line_flags(const World *w, const Stage *st, s32 line, s32 seg)
{
    u32 f = st->verts[st->lines[line].v0 + seg].flags;
    if (!stage_line_own(st, line)) f |= (w->stage.obj[st->lines[line].object].flags >> SM_OBJ_SURF_SHIFT) & 0xFFu;
    return f;
}

bool world_line_absent(const World *w, const Stage *st, s32 line)
{
    return !stage_line_own(st, line) && (w->stage.obj[st->lines[line].object].flags & SM_OBJ_OFF);
}

void pieces_step(World *w)
{
    if (!w->pieces.n) return;
    const MatchAssets *a = world_assets(w);
    for (s32 i = 0; i < SM_MAX_PIECES; i++) {
        Piece *p = &w->pieces.p[i];
        if (!p->used) continue;
        p->vel = p->drift;
        p->pos = v2(p->pos.x + p->drift.x, p->pos.y + p->drift.y);
        // an owner that left the match (its slot freed or reused) is no owner
        if (p->owner >= 0) {
            const Entity *o = p->owner < w->nentities ? &w->entities[p->owner] : NULL;
            if (!o || o->kind == SM_KIND_NONE || o->link.serial != p->owner_serial) p->owner = -1;
        }
        sync(w, i);
    }
    for (s32 i = 0; i < SM_MAX_PIECES; i++) {
        const Piece *p = &w->pieces.p[i];
        if (!p->used) continue;
        const GameModule *g = p->game < SM_GAME_COUNT ? a->games[p->game] : NULL;
        if (!g || !g->piece || !g->piece->step) continue;
        GameId was = sim_view_as(w, (GameId)p->game);
        g->piece->step(w, i);
        sim_view_as(w, was);
    }
}

// --- hits ------------------------------------------------------------------------------------------------

// Does the segment a -> b come within r of the box [lo, hi] (x and y)? The box grown by r on every side (its
// corners square rather than round: a hitbox may reach r(sqrt 2 - 1) further at a corner), against the
// segment by slabs.
static bool seg_box(Vec2 a, Vec2 b, f32 r, Vec2 lo, Vec2 hi)
{
    f32 l[2] = { lo.x - r, lo.y - r }, h[2] = { hi.x + r, hi.y + r };
    f32 p[2] = { a.x, a.y }, d[2] = { b.x - a.x, b.y - a.y };
    f32 t0 = 0.0F, t1 = 1.0F;
    for (int k = 0; k < 2; k++) {
        if (d[k] == 0.0F) {
            if (p[k] < l[k] || p[k] > h[k]) return false;
            continue;
        }
        f32 inv = 1.0F / d[k];
        f32 u = (l[k] - p[k]) * inv, v = (h[k] - p[k]) * inv;
        if (u > v) {
            f32 s = u;
            u = v;
            v = s;
        }
        if (u > t0) t0 = u;
        if (v < t1) t1 = v;
        if (t0 > t1) return false;
    }
    return true;
}

static bool hitbox_live(const Hitbox *hb)
{
    if (hb->state != SM_HB_FIRST && hb->state != SM_HB_SWEPT) return false;
    return !(hb->flags & SM_HBF_GRAB);
}

// A hitbox with a rehit rate that struck a piece keeps a hit record of its own for it (the victim id SM_PIECE_VICTIM + the slot, which no entity index reaches), which the
// attacker's game lapses with its other records (hitbox_tick_records); the piece's record of the group lasts as long (so a rapid-hit weapon strikes a piece again at its rate).
#define SM_PIECE_VICTIM 64

static void hb_note_piece(Hitbox *hb, s32 slot)
{
    s32 free_r = -1;
    for (s32 j = 0; j < SM_HIT_RECORDS; j++) {
        if (hb->rec[j].victim == (s8)(SM_PIECE_VICTIM + slot)) { hb->rec[j].rehit = hb->rehit; return; }
        if (hb->rec[j].victim < 0 && free_r < 0) free_r = j;
    }
    if (free_r < 0) return;
    hb->rec[free_r].victim = (s8)(SM_PIECE_VICTIM + slot);
    hb->rec[free_r].flags = 0;
    hb->rec[free_r].clank_group = 0;
    hb->rec[free_r].rehit = hb->rehit;
}

static bool hb_has_piece(const Hitbox *hb, s32 slot)
{
    for (s32 j = 0; j < SM_HIT_RECORDS; j++)
        if (hb->rec[j].victim == (s8)(SM_PIECE_VICTIM + slot)) return true;
    return false;
}

// Records lapse when the group's hitboxes are made again (a FIRST one) or are gone (or, for a box with a rehit rate, when its record of the piece does).
static void recs_age(World *w, Piece *p)
{
    s32 slot = (s32)(p - w->pieces.p);
    for (s32 r = 0; r < SM_PIECE_RECS; r++) {
        PieceRec *rc = &p->rec[r];
        if (rc->attacker < 0) continue;
        const Entity *e = rc->attacker < w->nentities ? &w->entities[rc->attacker] : NULL;
        bool keep = false;
        if (e && entity_live(e) && e->link.serial == rc->serial) {
            for (s32 h = 0; h < SM_HITBOXES; h++) {
                const Hitbox *hb = &e->hit.hb[h];
                if (hb->group != rc->group || !hitbox_live(hb)) continue;
                if (hb->state == SM_HB_FIRST) {
                    keep = false;
                    break;
                }
                keep = !hb->rehit || hb_has_piece(hb, slot);
            }
        }
        if (!keep) rc->attacker = -1;
    }
}

static bool rec_has(const Piece *p, s32 atk, u32 serial, u8 group)
{
    for (s32 r = 0; r < SM_PIECE_RECS; r++)
        if (p->rec[r].attacker == atk && p->rec[r].serial == serial && p->rec[r].group == group) return true;
    return false;
}

static void rec_add(Piece *p, s32 atk, u32 serial, u8 group)
{
    for (s32 r = 0; r < SM_PIECE_RECS; r++)
        if (p->rec[r].attacker < 0) {
            p->rec[r] = (PieceRec){ (s8)atk, group, { 0, 0 }, serial };
            return;
        }
    // full: the oldest goes (records are added in order)
    memmove(&p->rec[0], &p->rec[1], sizeof p->rec[0] * (SM_PIECE_RECS - 1));
    p->rec[SM_PIECE_RECS - 1] = (PieceRec){ (s8)atk, group, { 0, 0 }, serial };
}

// One contact per attacker, piece and frame: of the attacker's hitboxes that reach the piece and whose group
// hasn't touched it, the one dealing the most (the first on a tie); every reaching group is recorded.
void pieces_detect(World *w)
{
    if (!w->pieces.n) return;
    const MatchAssets *a = world_assets(w);
    for (s32 i = 0; i < SM_MAX_PIECES; i++)
        if (w->pieces.p[i].used && (w->pieces.p[i].flags & SM_PIECEF_HITTABLE)) recs_age(w, &w->pieces.p[i]);
    for (s32 e = 0; e < w->nentities; e++) {
        Entity *atk = &w->entities[e];
        if (!entity_live(atk)) continue;
        bool any = false;
        for (u32 h = 0; h < SM_HITBOXES && !any; h++) any = hitbox_live(&atk->hit.hb[h]);
        if (!any) continue;
        const GameModule *ag = a->games[atk->game];
        f32 ka = piece_k(w, atk->game);
        for (s32 i = 0; i < SM_MAX_PIECES; i++) {
            Piece *p = &w->pieces.p[i];
            if (!p->used || !(p->flags & SM_PIECEF_HITTABLE)) continue;
            const GameModule *pgm = p->game < SM_GAME_COUNT ? a->games[p->game] : NULL;
            bool (*reach)(const World *, s32, Vec2, Vec2, f32) = pgm && pgm->piece ? pgm->piece->reach : NULL;
            f32 kr = piece_k(w, p->game) / ka;   // (the attacker's units -> the piece game's)
            Vec2 lo = v2((p->pos.x - 0.5F * p->size.x) * ka, p->pos.y * ka);
            Vec2 hi = v2((p->pos.x + 0.5F * p->size.x) * ka, (p->pos.y + p->size.y) * ka);
            s32 best = -1;
            f32 bd = 0.0F;
            u32 groups = 0;
            GameId was = sim_view_ent(w, atk);
            for (u32 h = 0; h < SM_HITBOXES; h++) {
                const Hitbox *hb = &atk->hit.hb[h];
                if (!hitbox_live(hb) || rec_has(p, e, atk->link.serial, hb->group)) continue;
                Vec2 pa = v2(hb->pos.x, hb->pos.y), pb = pa;
                if (hb->state == SM_HB_SWEPT) pa = v2(hb->pos_prev.x, hb->pos_prev.y);
                if (!seg_box(pa, pb, hb->radius, lo, hi)) continue;
                if (reach && !reach(w, i, v2(pa.x * kr, pa.y * kr), v2(pb.x * kr, pb.y * kr), hb->radius * kr)) continue;
                groups |= 1u << (hb->group & 31u);
                f32 d = ag->xg && ag->xg->piece_damage ? ag->xg->piece_damage(w, atk, h) : hb->damage;
                if (best < 0 || d > bd) best = (s32)h, bd = d;
            }
            sim_view_as(w, was);
            if (best < 0) continue;
            for (u32 g = 0; g < 32; g++)
                if (groups & (1u << g)) rec_add(p, e, atk->link.serial, (u8)g);
            for (u32 h = 0; h < SM_HITBOXES; h++) {   // (a rehit rate: the hitboxes that reached it note it, until their records lapse)
                Hitbox *rb = &atk->hit.hb[h];
                if (rb->rehit && hitbox_live(rb) && (groups & (1u << (rb->group & 31u)))) hb_note_piece(rb, i);
            }
            const Hitbox *hb = &atk->hit.hb[best];
            f32 kp = piece_k(w, p->game) / ka;
            PieceHit ph = { (s8)e, (s8)article_credit(w, e), (s8)best, atk->game, bd, v3(hb->pos.x * kp, hb->pos.y * kp, hb->pos.z * kp) };
            ph.angle = hb->angle, ph.element = hb->element, ph.kbg = hb->kbg, ph.bkb = hb->bkb, ph.wkb = hb->wkb, ph.hitlag_mul = hb->hitlag_mul;
            const GameModule *pg = p->game < SM_GAME_COUNT ? a->games[p->game] : NULL;
            if (pg && pg->piece && pg->piece->hit) {
                was = sim_view_as(w, (GameId)p->game);
                pg->piece->hit(w, i, &ph);
                sim_view_as(w, was);
            }
        }
    }
}
