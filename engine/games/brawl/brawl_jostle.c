// brawl_jostle.c — fighters pushing each other apart: Brawl's jostle (soJostleManager, soJostle, soJostleModuleImpl)
// and the jostle energy (soKineticEnergyJostle). Read from the disassembly of the falcopika dump; the call order within
// a frame from BRAWL_PROBE_TRACEFN on the shuttle scenario (claims brawl.jostle.*).
//
// The frame's order (the probe): the energies update (soKineticEnergyJostle reads the push the last pass left), then in
// each fighter's processHit its area follows the ground shape and its jostle module registers on the layer of its
// situation (soJostleModuleImpl::update, 0x807CCD64), then the manager's pass (soJostleManager::processEffect,
// 0x807CC1C8) pairs the registered fighters. That pass is the end of the frame here, so it runs as the next frame begins
// (brawl_game.c act, before the first Brawl fighter's own) on the state the last frame left.
//
// The box (claim brawl.jostle.box): the fighter's jostle area is a rectangle that soAreaInstance::update (0x807B1800,
// shape kind 2, no padding) sets to the bounds of the ground shape (soGroundModuleImpl::getRhombus -> grCollStatus::
// getShape: left, right, bottom, top in world coordinates), its position the fighter's. Two areas meet when their
// bounds overlap or touch (clAABBox2D::checkIntersect 0x80041D64).
//
// The pair (soJostle::check 0x807CC758, move 0x807CC524; claim brawl.jostle.push): both of a pair in one layer move
// (equal priorities). Each is pushed away from the other's position at its own speed (the jostle data's ground speed
// on layer 0, the other one off it; a nonzero push speed set on the other one would be used instead, never set here):
// at the same x the first draws a side (randi(2)) and the second takes the other. The push is the last pair's; a
// fighter met on both sides isn't pushed. Each side keeps the nearest contact and which way that one stood in depth.
//
// The depth (soJostle::updatePosZ 0x807CC888; claim brawl.jostle.depth): after the pairs, each fighter steps its depth
// by the data's step toward ±limit: away from the depth of the one it met (pushed right and the other at depth 0:
// toward +z, pushed left: -z); with no contact (or not registered) back toward 0. The jostle energy sets the position's
// z to the floor's depth (0 here) plus it.
//
// Items (claim brawl.item.jostle): every BaseItem has a jostle module too (BaseItem::__ct: soJostleModuleImpl(area 0, priority 0, data 0x80B39F80 = 0.3, 0, 0.1,
// 1.4)); a fighter's has priority 8 (its ctor in each fighter module). soJostle::check moves only the side whose priority is not above the other's, so a fighter
// pushes a lying item and is not pushed back, and two items push each other. The item's area 0 is the rectangle BaseItem::reset makes of ItmParam f[10] (top),
// f[11] (bottom), f[12] (left), f[13] (right) about its position; when f[10] and f[11] are both 0 its jostle is put to sleep (Wario's bike), and both -1 take its
// camera range instead (f[18..20]: none of the ported items).
//
// The Subspace enemies (claim brawl.enemy.jostle): every enemy has a jostle module (m41's constructor, m41:108: soJostleModuleImpl(area VAL[23023], priority
// VAL[23024], data IC[43031]); emValueAccesser m41:22760 / 229f8 read them from the enemy's own value block: words 14 and 15, and the four floats at +0x48). Every
// kind's archive holds area 0, priority 7 and the data {0.1, 0.1, 0.1, 1.4}: a fighter (8) pushes an enemy and is not pushed back, two enemies push each other, an
// enemy pushes a lying item. Whether a status takes part is its descriptor's bit 1, as a fighter's (soJostleModuleImpl::notifyEventChangeStatus; the walks, runs,
// waits and attacks do, the damage statuses do not). The area: the enemy's area 0 is taken as its hittable box (9 x 15 from its feet; inferred, the enemies' area
// table is not decoded). The push moves the enemy along x in its next update (brawl_art_enemy.c).
#include "brawl_status.h"
#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_damage.h"
#include "brawl_itemparam.h"
#include "brawl_enemy.h"

#include <string.h>

#include "sm_xhit.h"

enum { J_ZBOTH = 2 };   // soJostle +0x19 (the ctor's 2): the depth way for a fighter met on both sides alike

typedef struct JLog {
    s32 k[2];   // [0] pushed right (a contact on its left), [1] pushed left: 0 none, 1 it was at -z, 2 at 0, 3 at +z
    f32 d[2];   // that contact's distance
} JLog;

static bool pikmin(const Entity *e) { return brawl_is_article(e) && brawl_cart(e)->code == BRAWL_ARTC_PIKMIN; }

// An item lying on the floor whose jostle is awake: its item kind, else -1 (ref: BaseItem::reset: f[10] = f[11] = 0 sleeps the module)
static s32 item_kind(const World *w, const Entity *e)
{
    if (e->kind != SM_KIND_ARTICLE || !entity_live(e)) return -1;
    s32 k = brawl_item_lying_kind(w, e);
    if (k < 0 || (brawl_itm_f(w, k, BIF_HURT_YMAX, 0.0F) == 0.0F && brawl_itm_f(w, k, BIF_HURT_YMIN, 0.0F) == 0.0F)) return -1;
    return k;
}

static bool item(const World *w, const Entity *e) { return item_kind(w, e) >= 0; }

// A Subspace enemy on the field (not a copy still inside its maker), with its kind's data
static const BrawlEnemyData *enemy(const World *w, const Entity *e)
{
    if (e->kind != SM_KIND_ARTICLE || !entity_live(e) || !brawl_is_article(e) || brawl_cart(e)->code != BRAWL_ARTC_ENEMY) return NULL;
    const BrawlEnemy *en = &brawl_cart(e)->en;
    return en->alive && !en->attached && !en->wp ? brawl_enemy_edata(w, e) : NULL;   // (its weapons are enemy articles too: no jostle)
}

// an int word of the enemy's own value block (VAL[23023] / [23024]: m41:22760 reads them as ints)
static s32 enemy_own_int(const BrawlEnemyData *d, u32 k)
{
    u32 b;
    memcpy(&b, &d->own[k], 4);
    return (s32)b;
}

static bool takes_part(const World *w, const Entity *e)
{
    return (e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_BRAWL && entity_live(e)) || (pikmin(e) && entity_live(e) && !brawl_cart(e)->remove) || item(w, e) || enemy(w, e);
}

// soJostle +0x18, the priority: the fighters' 8, the items' 0, an enemy's its own value block's word 15 (7 for every kind) (the Pikmin are kept apart from all)
static s32 priority(const World *w, const Entity *e)
{
    const BrawlEnemyData *d = enemy(w, e);
    return d ? enemy_own_int(d, 15) : item(w, e) ? 0 : 8;
}

// The jostle state of a fighter or of one of Olimar's Pikmin (the article carries the same five fields)
typedef struct JS {
    u8 *status;
    s8 *layer;
    u8 *idx;
    f32 *disp, *z;
} JS;

static JS js(Entity *e)
{
    if (brawl_is_article(e)) {
        BrawlArtExt *x = brawl_art(e);
        return (JS){ &x->j_status, &x->j_layer, &x->j_idx, &x->j_disp, &x->j_z };
    }
    BrawlExt *x = brawl_ext(e);
    return (JS){ &x->j_status, &x->j_layer, &x->j_idx, &x->j_disp, &x->j_z };
}

// The Pikmin's jostle data (measured, claim brawl.pikmin.jostle): a push of 0.2 a frame along the floor, steps of 0.4 in depth up to 4; the areas are 1.9 wide (the
// pushed one stops when it is 2.0 away) and as tall as a standing one (3)
static f32 pikmin_data(s32 k)
{
    return k == 2 ? 0.4F : k == 3 ? 4.0F : 0.2F;
}

// The items' jostle data (BaseItem::__ct's 0x80B39F80): 0.3 a frame along the floor, none off it, steps of 0.1 in depth up to 1.4
static f32 item_data(s32 k)
{
    return k == 0 ? 0.3F : k == 1 ? 0.0F : k == 2 ? 0.1F : 1.4F;
}

static f32 jdata(const World *w, const Entity *e, s32 k)
{
    const BrawlEnemyData *d = enemy(w, e);
    if (d) return d->own[18 + k];   // (IC 43031: the own value block + 0x48: ground speed, air speed, depth step, depth limit)
    return pikmin(e) ? pikmin_data(k) : item(w, e) ? item_data(k) : brawl_jostle_data(w, k);
}

// The layer: the situation the module registers with (Brawl's kind: 0 ground, 1 ledge, 2 air)
static s8 layer_of(const Entity *e)
{
    if (brawl_is_article(e) && brawl_cart(e)->code == BRAWL_ARTC_ENEMY) return brawl_cart(e)->en.ground ? 0 : 2;   // (an enemy: its situation)
    if (brawl_is_article(e)) return 0;   // (an item takes part only while it lies on the floor)   // (the Pikmin's module is made with no layers of its own: the probe's Pikmin that pops out above a standing one pushes it)
    return e->situation == SM_AIR ? 2 : e->situation == SM_LEDGE ? 1 : 0;
}

typedef struct Box { f32 x0, y0, x1, y1; } Box;

// The area's position: the fighter's, but a thrown fighter's is where its map correction put its ground shape, before
// the throw's fixpos moved it on (the probe: Fox's rhombus in Meta Knight's up throw is a frame behind his position, and
// the push goes away from it; claim brawl.jostle.box)
static Vec2 area_pos(const Entity *e)
{
    if (brawl_is_article(e) && brawl_cart(e)->code == BRAWL_ARTC_ENEMY) return (Vec2){ brawl_cart(e)->en.x, brawl_cart(e)->en.y };
    if (brawl_is_article(e)) return (Vec2){ e->posture.pos.x, e->posture.pos.y };
    if (brawl_cext(e)->status == BST_CAPTURE_THROWN) return brawl_cext(e)->shape_pos;
    // ... and the frame a footstool's Tread_Jump ends: its exit puts the fighter on the trodden fighter's node after the area has followed the
    // shape (the probe: Fox's footstool on a Fox in the air, the pair checked on that frame and not pushed; claim brawl.tread.constraint)
    if (brawl_cext(e)->prev_status == 0x6D && e->sm.frame == 0) return brawl_cext(e)->shape_pos;
    return (Vec2){ e->posture.pos.x, e->posture.pos.y };
}

static Box box_of(const World *w, const Entity *e)
{
    if (enemy(w, e)) {
        const BrawlEnemy *en = &brawl_cart(e)->en;
        return (Box){ en->x - 4.5F, en->y, en->x + 4.5F, en->y + 15.0F };
    }
    if (pikmin(e)) return (Box){ e->posture.pos.x - 0.95F, e->posture.pos.y, e->posture.pos.x + 0.95F, e->posture.pos.y + 3.0F };
    s32 k = item_kind(w, e);
    if (k >= 0) {
        // ref: BaseItem::reset (the area's centre and size from f[10..13]). The area does not turn with the item's facing: the banana Diddy Kong pulls facing left
        // (the trace's facing -1, its area -6.5 .. 4.5) is first pushed by him walking in from its left at the tick the unturned area meets his body, and the push
        // ends where it no longer does (the probe sp_items_lying_edge: turned, the push starts three ticks late; claim brawl.item.jostle). Every other ported item's
        // area is even about it
        f32 x0 = brawl_itm_f(w, k, BIF_HURT_XMIN, 0.0F), x1 = brawl_itm_f(w, k, BIF_HURT_XMAX, 0.0F);
        return (Box){ e->posture.pos.x + x0, e->posture.pos.y + brawl_itm_f(w, k, BIF_HURT_YMIN, 0.0F), e->posture.pos.x + x1, e->posture.pos.y + brawl_itm_f(w, k, BIF_HURT_YMAX, 0.0F) };
    }
    const Diamond *d = &e->coll.diamond;
    Vec2 p = area_pos(e);
    return (Box){ p.x + d->left, p.y + d->bottom, p.x + d->right, p.y + d->top };
}

// ref: clAABBox2D::checkIntersect (touching counts)
static bool meet(const Box *a, const Box *b)
{
    return !(a->x1 < b->x0) && !(a->y1 < b->y0) && !(a->x0 > b->x1) && !(a->y0 > b->y1);
}

// ref: soJostle::move — self pushed away from other (x: their positions), other's depth oz; tmp is the pair's shared
// side (0 before the first of a pair moves)
static void push(World *w, Entity *e, f32 ox, f32 oz, f32 *tmp, JLog *L)
{
    JS j = js(e);
    f32 spd = jdata(w, e, *j.idx >= 1 ? 1 : 0);
    f32 sx = area_pos(e).x;
    if (sx == ox) {
        if (*tmp == 0.0F) {
            // (a recorded draw is in the trace row before the one its push first shows in: an item is moved by this pass itself, so its draw is looked up a tick
            // back; a fighter or Pikmin moves by its energy later, and its draw is this tick's)
            bool now = item(w, e);
            if (now) w->tick--;
            u32 r = rng_gameplay(w, entity_index(w, e), "jostle_side", 2);
            if (now) w->tick++;
            if (r != 0) spd = -spd;
        } else if (*tmp >= 0.0F) {
            spd = -spd;
        }
        *tmp = spd;
    } else {
        *tmp = sx > ox ? spd : -spd;
    }
    f32 dist = sm_absf(ox - sx);
    int side = *tmp > 0.0F ? 0 : 1;
    if (L->k[side] == 0 || dist < L->d[side]) {
        L->k[side] = oz == 0.0F ? 2 : oz > 0.0F ? 3 : 1;
        L->d[side] = dist;
    }
    *j.disp = L->k[0] && L->k[1] ? 0.0F : *tmp;
}

// ref: soJostle::updatePosZ
static void step_z(World *w, Entity *e, const JLog *L)
{
    JS j = js(e);
    s32 mode = 2;
    if (L) {
        s32 k0 = L->k[0], k1 = L->k[1];
        if (k0 && k1) {
            if (k0 == k1) mode = k0 == 2 ? J_ZBOTH : k0 == 3 ? 1 : 3;
            else if (k0 - k1 >= 2 || k1 - k0 >= 2) mode = J_ZBOTH;
            else mode = k0 == 1 || k1 == 1 ? 3 : 1;
        } else if (k0 || k1) {
            s32 k = k0 ? k0 : k1;
            mode = k == 1 ? 3 : k == 3 ? 1 : *j.disp < 0.0F ? 1 : 3;
        }
    }
    f32 st = jdata(w, e, 2), mx = jdata(w, e, 3);
    if (!brawl_is_article(e) && brawl_char(w, e)->base.kind == 0x10) st = 0.2F, mx = 3.8F;   // Nana's depth steps twice as fast to a limit of 3.8 (the probe: z -0.2 a frame to -3.8; where the game keeps it is unread; claim brawl.nana.jostle)
    f32 *z = j.z;
    if (mode == 2) {
        if (sm_absf(*z) < st) *z = 0.0F;
        else if (*z > 0.0F) *z -= st;
        else *z += st;
    } else if (mode == 3) {
        *z += st;
        if (*z > mx) *z = mx;
    } else if (mode == 1) {
        // (the stage's depth limit for the floor line, g_Stage vtable +0x118, isn't read: none on the traced stages)
        *z -= st;
        if (*z < -mx) *z = -mx;
    }
}

void brawl_jostle_update(World *w)
{
    s32 reg[SM_MAX_ENTITIES], n = 0;
    JLog log[SM_MAX_ENTITIES];
    // ref: soJostleModuleImpl::update — initLog (no push), then register on the situation's layer while the status
    // takes part
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!takes_part(w, e)) {
            if (brawl_is_article(e) && brawl_cart(e)->code == BRAWL_ARTC_ENEMY) brawl_art(e)->j_disp = 0.0F;   // (a defeated enemy, a copy inside its maker: no push left over)
            // an item off the floor (held, flying): its module is not registered and updatePosZ(0) takes its depth back to 0 (its own motion sets its z meanwhile)
            if (brawl_is_article(e) && !pikmin(e) && brawl_cart(e)->j_z != 0.0F) {
                BrawlArtExt *x = brawl_art(e);
                x->j_disp = 0.0F;
                x->j_z = sm_absf(x->j_z) < 0.1F ? 0.0F : x->j_z > 0.0F ? x->j_z - 0.1F : x->j_z + 0.1F;
            }
            continue;
        }
        JS j = js(e);
        *j.disp = 0.0F;
        *j.layer = -1;
        if (item(w, e)) *j.status = 1;   // (the lying statuses take part)
        if (!*j.status) continue;
        *j.layer = layer_of(e);
        *j.idx = (u8)*j.layer;
        memset(&log[n], 0, sizeof log[n]);
        reg[n++] = i;
    }
    // (the Pikmin register the other way round: the newest first, the probe's pushes of three Pikmin that stood on one point; claim brawl.pikmin.jostle)
    s32 p0 = -1, p1 = -1;
    for (s32 i = 0; i < n; i++)
        if (pikmin(&w->entities[reg[i]])) {
            if (p0 < 0) p0 = i;
            p1 = i;
        }
    for (s32 i = p0, j = p1; p0 >= 0 && i < j; i++, j--) {
        JLog t = log[i];
        s32 r = reg[i];
        log[i] = log[j];
        reg[i] = reg[j];
        log[j] = t;
        reg[j] = r;
    }
    // ref: soJostleManager::processEffect — each layer's pairs in registration order, then every depth
    for (s32 layer = 0; layer < 4; layer++) {
        for (s32 a = 0; a < n; a++) {
            Entity *A = &w->entities[reg[a]];
            if (*js(A).layer != layer) continue;
            Box ba = box_of(w, A);
            for (s32 b = a + 1; b < n; b++) {
                Entity *B = &w->entities[reg[b]];
                if (*js(B).layer != layer || pikmin(A) != pikmin(B) || B->side != A->side) continue;   // (Pikmin jostle each other, not the fighters nor the items)
                Box bb = box_of(w, B);
                if (!meet(&ba, &bb)) continue;
                if (A->kind == SM_KIND_FIGHTER && B->kind == SM_KIND_FIGHTER) {   // (fighters)
                    // the sub-fighter is not pushed by, nor does she push, another player's fighters (the probe: Nana stands in Fox's body for the length of hits_popo_fthrow
                    // with no push either way; claim brawl.nana.jostle)
                    if (A->fighter.port != B->fighter.port && (A->fighter.role == SM_BODY_PARTNER || B->fighter.role == SM_BODY_PARTNER)) continue;
                    if (A->fighter.port == B->fighter.port) {
                        // one player's bodies (Popo and Nana): nobody is pushed along x and the leader's depth stays 0, while the sub-fighter steps to -z
                        // as long as they meet (the probe, follow_popo_*: z 0, -0.2, ... -3.8 from the frame the boxes touch; claim brawl.nana.jostle)
                        JLog *Ls = A->fighter.role == SM_BODY_PARTNER ? &log[a] : B->fighter.role == SM_BODY_PARTNER ? &log[b] : NULL;
                        if (Ls && !Ls->k[0] && !Ls->k[1]) Ls->k[0] = 3;
                        continue;
                    }
                }
                // ref: soJostle::check: the side whose priority is not above the other's moves (a fighter and an item: the item only)
                s32 pa = priority(w, A), pb = priority(w, B);
                f32 tmp = 0.0F, az = *js(A).z, bz = *js(B).z;
                f32 ax = area_pos(A).x, bx = area_pos(B).x;
                if (pa <= pb) push(w, A, bx, bz, &tmp, &log[a]);
                if (pa >= pb) push(w, B, ax, az, &tmp, &log[b]);
            }
        }
    }
    // other games' grounded bodies (research/crossgame.md §1.6): a grounded fighter on a floor it shares is pushed away
    // from their extent's middle, as from a fighter at depth 0 (the other game pushes its own body by its own rule)
    for (s32 a = 0; a < n; a++) {
        Entity *A = &w->entities[reg[a]];
        if (*js(A).layer != 0 || brawl_is_article(A)) continue;
        Box ba = box_of(w, A);
        for (s32 k = 0; k < w->nentities; k++) {
            XJostle J;
            if (!xg_jostle_other(w, A, &w->entities[k], &J) || !xg_floor_shared(w, A, &J)) continue;
            if (ba.x1 < J.lo || ba.x0 > J.hi) continue;
            f32 tmp = 0.0F;
            push(w, A, (J.lo + J.hi) * 0.5F, 0.0F, &tmp, &log[a]);
        }
    }
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!takes_part(w, e)) continue;
        s32 r = -1;
        for (s32 k = 0; k < n; k++)
            if (reg[k] == i) r = k;
        step_z(w, e, r >= 0 ? &log[r] : NULL);
        // a lying item's jostle energy (itKineticModuleImpl's): moved by the push along its floor and set to its depth. The game's energy moves it in its next frame,
        // which this pass (the end of the game's frame) runs just before. Pushed past the floor's end it falls (brawl_art_items.c brawl_item_lying_push)
        if (item(w, e)) {
            BrawlArtExt *x = brawl_art(e);
            e->posture.pos.z = x->j_z;
            if (x->j_disp != 0.0F) brawl_item_lying_push(w, e, x->j_disp);
        }
    }
}

// ref: soKineticEnergyJostle::updateEnergy (0x807C25A4): the push along the floor on the ground
// (soKineticUtility::projectionNormalFollow 0x807943C0: onto the floor's tangent), and z to the floor's depth plus the
// fighter's (Ground.getZ() + Jostle.getPosZ() - Posture.pos.z as a speed)
void brawl_jostle_energy(World *w, Entity *e)
{
    (void)w;
    BrawlExt *x = brawl_ext(e);
    f32 vx = x->j_disp, vy = 0.0F;
    if (vx * vx != 0.0F && e->situation == SM_GROUND && e->coll.floor_line >= 0) {
        Vec2 n = e->coll.floor_normal;
        f32 tx = -n.y, ty = n.x, l = sm_sqrtf(tx * tx + ty * ty);
        if (l > 0.0F) {
            tx /= l;
            ty /= l;
            f32 d = vx * tx;
            vx = d * tx;
            vy = d * ty;
        }
    }
    x->en[BRAWL_KE_JOSTLE].speed[0] = vx;
    x->en[BRAWL_KE_JOSTLE].speed[1] = vy;
    e->posture.pos.z = x->j_z;
}

// XgRules.jostle_box: grounded and taking part, its area's x bounds
bool brawl_xg_jostle_box(const World *w, const Entity *e, f32 *lo, f32 *hi)
{
    (void)w;
    if (e->situation != SM_GROUND || !brawl_cext(e)->j_status) return false;
    Box b = box_of(w, e);
    *lo = b.x0;
    *hi = b.x1;
    return true;
}
