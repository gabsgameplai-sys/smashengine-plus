// melee_item.c — Melee's items (projectiles, articles) on the core entity layer; see melee_item.h.
//
// ref: melee src/melee/it/item.c (spawn, state change, procs, destroy), it/itanimlist.c (item
// command scripts), it/itcoll.c (hitboxes), it/it_2725.c (lifetime). The fighter-side detection
// of item hitboxes (ftColl_8007925C) lives in melee_hit.c with the rest of the fighter's Detect.
#include "melee_item.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_effect.h"
#include "melee_game.h"
#include "melee_ground.h"
#include "melee_itco.h"
#include "melee_math.h"
#include "melee_script.h"
#include "melee_sound.h"
#include "melee_specials.h"

#define IT(e) melee_item(e)

static u32 fbits(f32 f) { u32 u; memcpy(&u, &f, 4); return u; }

// ItemCommonData (ItCo.usd itPublicData x0: it_804D6D28) of the match.
static const u8 *itco(const World *w)
{
    return data_ptr(world_data(w, SM_GAME_MELEE), world_assets(w)->game_words[SM_GAME_MELEE][MELEE_WORD_ITCO]);
}

// --- loading ----------------------------------------------------------------------------------

// ref: it/item.c:Item_802680CC (the model's root joint) and Item_80268E5C (the state scripts)
void melee_article_load(const DataArena *a, MatchAssets *ma, DataAddr article, s32 kind, const char *name,
                        MeleeArticle *out)
{
    memset(out, 0, sizeof *out);
    out->kind = kind;
    out->article = article;
    out->root_s = v3(1.0F, 1.0F, 1.0F);
    out->scl = 1.0F;
    if (!article) return;
    const u8 *ar = data_ptr(a, article);
    out->common = Article_x0_common_attr_v(ar);
    out->special = Article_x4_specialAttributes_v(ar);
    if (out->common) out->scl = ItemAttr_x60_scale(data_ptr(a, out->common));
    DataAddr md = Article_x10_modelDesc_v(ar);
    DataAddr joint = md ? ItemModelDesc_x0_joint_v(data_ptr(a, md)) : 0;
    if (joint == 0xFFFFFFFFu) joint = 0;   // no model joint of its own (the Ice Climbers' string builds its links)
    if (md) out->spin_level = (u8)((ItemModelDesc_xC_bit_field(data_ptr(a, md)) >> 6) & 3);
    if (joint) {
        const u8 *j = data_ptr(a, joint);
        out->root_r = v3(be_f32(j + 0x14), be_f32(j + 0x18), be_f32(j + 0x1C));
        out->root_s = v3(be_f32(j + 0x20), be_f32(j + 0x24), be_f32(j + 0x28));
        // HSD_JObjDesc: child at 0x8; rotation 0x14, scale 0x20, translation 0x2C
        DataAddr child = be_u32(j + 0x8);
        out->j1_s = v3(1.0F, 1.0F, 1.0F);
        if (child) {
            const u8 *c = data_ptr(a, child);
            out->j1_r = v3(be_f32(c + 0x14), be_f32(c + 0x18), be_f32(c + 0x1C));
            out->j1_s = v3(be_f32(c + 0x20), be_f32(c + 0x24), be_f32(c + 0x28));
            out->j1_t = v3(be_f32(c + 0x2C), be_f32(c + 0x30), be_f32(c + 0x34));
        }
    }
    DataAddr states = Article_xC_itemStates_v(ar);
    const MeleeItemDef *def = melee_specials_item(kind);   // its own state count if it gives one
    u32 nst = def && def->load_states ? def->load_states : MELEE_ITEM_STATES;
    for (u32 i = 0; states && i < nst; i++) {
        const u8 *sd = data_ptr(a, states + i * ItemStateDesc_SIZE);
        out->has_anim[i] = ItemStateDesc_x0_anim_joint_v(sd) != 0 && ItemStateDesc_x0_anim_joint_v(sd) != 0xFFFFFFFFu;   // (-1: none)
        DataAddr sc = ItemStateDesc_xC_script_v(sd);
        out->script[i] = sc ? match_assets_add_script(ma, melee_item_script_translate(a, sc, name, NULL)) : 0;
    }
}

void melee_item_settle(World *w, Entity *it) { melee_item_collide_air_ex(w, it, 0); }

// --- lookup -----------------------------------------------------------------------------------

const MeleeItemDef *melee_item_def(const World *w, const Entity *it)
{
    (void)w;
    return melee_specials_item(it->art.kind);
}

Entity *melee_item_owner(World *w, const Entity *it)
{
    Entity *o = world_entity(w, it->link.owner);
    // (another game's fighter that reflected it owns it now, but it isn't Melee's fighter: as ownerless)
    return o && o->kind == SM_KIND_FIGHTER && o->game == it->game ? o : NULL;
}

const MeleeArticle *melee_item_article(const World *w, const Entity *it)
{
    const MeleeItem *m = melee_citem(it);
    if (m->article >= MELEE_ART_COMMON) return melee_itco_article(w, m->article - MELEE_ART_COMMON);   // a common item (ItCo)
    if (m->article >= MELEE_ART_STAGE) return melee_ground_article(w, m->article - MELEE_ART_STAGE);   // the stage's own (itemdata)
    const MeleeChar *c = (const MeleeChar *)world_char(w, m->article_chr);
    if (!c) return NULL;
    return m->article >= 0 && (u32)m->article < c->narticles ? &c->articles[m->article] : NULL;
}

const u8 *melee_item_special(const World *w, const Entity *it)
{
    const MeleeArticle *ar = melee_item_article(w, it);
    return ar && ar->special ? data_ptr(world_data(w, SM_GAME_MELEE), ar->special) : NULL;
}

u32 melee_item_take_serial(World *w) { return melee_world(w)->item_serial++; }

void melee_item_set_lifetime(const World *w, Entity *it, f32 frames)
{
    it->art.life = frames;
    IT(it)->halflife = frames * ItemCommonData_x4C_float(itco(w));
}

static void place_hitbox(Entity *e, Hitbox *hb);

// ref: mplib.c:mpCheckAllRemap — the stage line nearest a that the segment a-b crosses from its
// open side (floors from above, ceilings from below, walls from their face). Our lines are
// single segments of Melee's static stages (divergence melee.item.laser-map).
bool melee_item_map_segment(const World *w, Vec2 a, Vec2 b, Vec2 *out, s32 *line)
{
    const Stage *st = world_stage(w);
    if (!st) return false;
    Stage view = world_stage_view(w);
    f32 best = 3.4e38F;
    bool hit = false;
    for (s32 l = 0; l < st->nlines; l++) {
        if (!stage_line_on(&view, l)) continue;   // mpCheckAllRemap: enabled lines only
        Vec2 p0 = stage_line_p0(&view, l), p1 = stage_line_p1(&view, l);
        Vec2 d = { p1.x - p0.x, p1.y - p0.y }, s = { b.x - a.x, b.y - a.y };
        f32 den = s.x * d.y - s.y * d.x;
        if (den == 0.0F) continue;
        f32 t = ((p0.x - a.x) * d.y - (p0.y - a.y) * d.x) / den;
        f32 u = ((p0.x - a.x) * s.y - (p0.y - a.y) * s.x) / den;
        if (t < 0.0F || t > 1.0F || u < 0.0F || u > 1.0F) continue;
        u8 k = st->lines[l].kind;
        if ((k == SM_LINE_FLOOR && s.y >= 0.0F) || (k == SM_LINE_CEIL && s.y <= 0.0F) ||
            (k == SM_LINE_RWALL && s.x >= 0.0F) || (k == SM_LINE_LWALL && s.x <= 0.0F))
            continue;
        Vec2 q = { a.x + s.x * t, a.y + s.y * t };
        f32 dd = (q.x - a.x) * (q.x - a.x) + (q.y - a.y) * (q.y - a.y);
        if (dd < best) {
            best = dd;
            *out = q;
            if (line) *line = l;
            hit = true;
        }
    }
    return hit;
}

static const u8 *item_common(const World *w, const Entity *it)
{
    const MeleeArticle *ar = melee_item_article(w, it);
    return ar && ar->common ? data_ptr(world_data(w, SM_GAME_MELEE), ar->common) : NULL;
}

// ref: mpcoll.c:mpColl_LoadECB_Fixed — the item's ECB from ItemAttr.x40's box at the item's scale, turned by the
// spin angle (mpColl_800436E4: the angle wraps once at +-tau), each side at least 1.5 (a box under 3 across is
// 3 across) and the shape clamped to contain the origin
static Diamond item_ecb_src(const MeleeItem *m, f32 up, f32 down, f32 front, f32 back)
{
    f32 angle = (m->flags & MIT_ECB_FIXED) ? 0.0F : m->spin;
    if (angle > (f32)(2.0 * MELEE_PI)) angle -= (f32)(2.0 * MELEE_PI);
    else if (angle < -(f32)(2.0 * MELEE_PI)) angle += (f32)(2.0 * MELEE_PI);
    f32 bottom_y = -down, top_y = up, right_x, left_x;
    if (m->facing >= 0.0F) right_x = front, left_x = -back;   // facing_dir == 1
    else right_x = back, left_x = -front;
    if (angle != 0.0F) {
        f32 sn = melee_sinf(angle), cs = melee_cosf(angle);
        f32 orig_top_y = top_y, orig_bottom_y = bottom_y, orig_right_x = right_x, orig_left_x = left_x;
        f32 mid_x = 0.5F * (orig_right_x + orig_left_x);
        top_y = right_x = bottom_y = left_x = 0.0F;
#define MINMAX(min, max, v) do { f32 v_ = (v); if (*(max) < v_) *(max) = v_; else if (*(min) > v_) *(min) = v_; } while (0)
        MINMAX(&left_x, &right_x, -orig_top_y * sn);
        MINMAX(&bottom_y, &top_y, orig_top_y * cs);
        MINMAX(&left_x, &right_x, -orig_bottom_y * sn);
        MINMAX(&bottom_y, &top_y, orig_bottom_y * cs);
        MINMAX(&left_x, &right_x, (orig_right_x * cs) - (mid_x * sn));
        MINMAX(&bottom_y, &top_y, (orig_right_x * sn) + (mid_x * cs));
        MINMAX(&left_x, &right_x, (orig_left_x * cs) - (mid_x * sn));
        MINMAX(&bottom_y, &top_y, (orig_left_x * sn) + (mid_x * cs));
#undef MINMAX
    }
    if (top_y < 0.0F) top_y = 0.0F;
    if (bottom_y > -0.0F) bottom_y = -0.0F;
    if (right_x < 0.0F) right_x = 0.0F;
    if (left_x > -0.0F) left_x = -0.0F;
    if (top_y - bottom_y < 3.0F) top_y = 1.5F, bottom_y = -top_y;
    if (right_x - left_x < 3.0F) right_x = 1.5F, left_x = -right_x;
    return (Diamond){ .top = top_y, .bottom = bottom_y, .side_y = 0.5F * (top_y + bottom_y), .left = left_x, .right = right_x };
}

// ref: itmaplib.c:it_80275BC8 -> it_80275D5C: a released item (it_80273F34: a throw, a drop, a let-go) collides with ItemAttr.x40
// times ItemCommonData.xE8 until its landing restores the full box (it_80275DFC, melee_item_restore_ecb); both at the item's scale.
// Claim melee.item.thrown-ecb
f32 melee_item_ecb_scale(const World *w, const Entity *it)
{
    const MeleeArticle *ar = melee_item_article(w, it);
    f32 scale = melee_citem(it)->scl != 0.0F ? melee_citem(it)->scl : ar ? ar->scl : 1.0F;
    if (melee_citem(it)->flags & MIT_RELEASE_ECB) scale *= ItemCommonData_xE8(itco(w));
    return scale;
}

void melee_item_restore_ecb(Entity *it) { IT(it)->flags &= ~(u32)MIT_RELEASE_ECB; }

static Diamond item_ecb_fixed(const World *w, const Entity *it)
{
    const u8 *ia = item_common(w, it);
    f32 scale = melee_item_ecb_scale(w, it);
    f32 up = 0.0F, down = 0.0F, front = 0.0F, back = 0.0F;
    if (ia) {
        up = ItemAttr_x40_top(ia) * scale, down = ItemAttr_x40_bottom(ia) * scale;
        front = ItemAttr_x40_right(ia) * scale, back = ItemAttr_x40_left(ia) * scale;
    }
    return item_ecb_src(melee_citem(it), up, down, front, back);
}

static u32 collide_air(World *w, Entity *it, bool own, Diamond own_src_box, u32 air_flags)
{
    MeleeItem *m = IT(it);
    if (!world_stage(w)) return 0;
    Vec3 last = m->coll_cur;                 // it_80276214: last_pos = cur_pos, cur_pos = item->pos
    m->coll_cur = it->posture.pos;
    it->posture.pos_prev = last;
    it->coll.diamond_prev = it->coll.diamond;
    it->coll.diamond = own ? item_ecb_src(m, own_src_box.top, -own_src_box.bottom, own_src_box.right, -own_src_box.left)
                           : item_ecb_fixed(w, it);
    env_air(w, it, air_flags);               // mpColl_800477E0 (SM_AIR_PROJECT): a floor pushes out, never lands
    m->coll_cur = it->posture.pos;
    return it->coll.mask_curr & (SM_COLL_FLOOR | SM_COLL_CEIL | SM_COLL_LWALL | SM_COLL_RWALL);
}

u32 melee_item_collide_air(World *w, Entity *it) { return collide_air(w, it, false, (Diamond){ 0 }, SM_AIR_PROJECT); }

// ref: itgroundcoll.c:it_8026D564 (it_80276214 + mpColl_8004B108): the item's ground move on the core's resolver — it keeps to its
// floor line (following slopes and connected lines) and leaves it at an end. true while it is on the floor; *mask the contacts
// (SM_COLL_*: the walls it met).
bool melee_item_collide_ground_mask(World *w, Entity *it, u32 *mask)
{
    MeleeItem *m = IT(it);
    if (mask) *mask = 0;
    if (!world_stage(w)) return true;
    Vec3 last = m->coll_cur;                 // it_80276214: last_pos = cur_pos, cur_pos = item->pos
    m->coll_cur = it->posture.pos;
    it->posture.pos_prev = last;
    it->coll.diamond_prev = it->coll.diamond;
    it->coll.diamond = item_ecb_fixed(w, it);
    bool on = env_ground(w, it, SM_EDGE_RUN_OFF);
    m->coll_cur = it->posture.pos;
    if (mask) *mask = it->coll.mask_curr & (SM_COLL_FLOOR | SM_COLL_CEIL | SM_COLL_LWALL | SM_COLL_RWALL);
    return on;
}

// ref: itgroundcoll.c:it_8026D8A4 (it_80276214 + mpColl_8004B2DC): the item's ground move that stops at its floor's ends
// (Collide_LeftEdge / RightEdge: *mask's SM_COLL_EDGESTOP_L / _R) instead of leaving it; true while it is on the floor
bool melee_item_collide_ground_stop(World *w, Entity *it, u32 *mask)
{
    MeleeItem *m = IT(it);
    if (mask) *mask = 0;
    if (!world_stage(w)) return true;
    Vec3 last = m->coll_cur;
    m->coll_cur = it->posture.pos;
    it->posture.pos_prev = last;
    it->coll.diamond_prev = it->coll.diamond;
    it->coll.diamond = item_ecb_fixed(w, it);
    bool on = env_ground(w, it, SM_EDGE_STOP);
    m->coll_cur = it->posture.pos;
    if (mask) *mask = (it->coll.mask_curr & (SM_COLL_FLOOR | SM_COLL_CEIL | SM_COLL_LWALL | SM_COLL_RWALL)) |
                      (it->coll.mask_stat & (SM_COLL_EDGESTOP_L | SM_COLL_EDGESTOP_R));
    return on;
}

// ref: itmaplib.c:it_80275E98 with SpawnItem.x44_flag.b0 (the initial collision) -> it_80276100: the item's collision starts
// from `from` (SpawnItem.pos: the parent's ECB centre), its ECB new, and the air collision of mpColl_800471F8 moves it to
// where it was spawned
void melee_item_initial_collision(World *w, Entity *it, Vec3 from)
{
    MeleeItem *m = IT(it);
    m->coll_cur = from;
    it->coll.diamond = (Diamond){ 0 };
    collide_air(w, it, false, (Diamond){ 0 }, 0);
}

// ref: itgroundcoll.c:it_8026DA08 (mpColl_800471F8: the same with the floor landing, flags 0)
u32 melee_item_collide_air_ex(World *w, Entity *it, u32 air_flags) { return collide_air(w, it, false, (Diamond){ 0 }, air_flags); }

// ref: itgroundcoll.c:it_8026D62C -> mpColl_8004B108 (mpColl_8004ACE4 with the run-off edge): the item rides the floor it is
// on, following slopes and links, on the core's ground resolver; false when it left the floor (or has none)
bool melee_item_collide_ground(World *w, Entity *it)
{
    MeleeItem *m = IT(it);
    if (!world_stage(w)) return false;
    Vec3 last = m->coll_cur;                 // it_80276214: last_pos = cur_pos, cur_pos = item->pos
    m->coll_cur = it->posture.pos;
    it->posture.pos_prev = last;
    it->coll.diamond_prev = it->coll.diamond;
    it->coll.diamond = item_ecb_fixed(w, it);
    bool on = env_ground(w, it, SM_EDGE_RUN_OFF);
    m->coll_cur = it->posture.pos;
    return on;
}

u32 melee_item_collide_air_src(World *w, Entity *it, f32 up, f32 down, f32 front, f32 back)
{
    // the box as CollData.ecb_source (up, down, front, back), facing the item's way
    return collide_air(w, it, true, (Diamond){ .top = up, .bottom = -down, .right = front, .left = -back }, SM_AIR_PROJECT);
}

// ref: it_80274658 (arg1: the facing-and-speed scale; the common table's x68 for most items, the Egg Throw's is its throw's)
void melee_item_spin_start(const World *w, Entity *it, f32 arg1)
{
    MeleeItem *m = IT(it);
    const u8 *ia = item_common(w, it);
    f32 spin_spd = ia ? ItemAttr_xC_spin_speed(ia) : 0.0F, speed = 0.0F;
    if (spin_spd != 0.0F) speed = 0.01F * spin_spd * (0.017453292F * arg1);
    bool facing_left = m->facing < 0.0F, moving_left = it->kin.ch[KIN_SELF].x < 0.0F;
    if (moving_left != facing_left) speed = -speed;
    if (!ia || ItemAttr_x1_3(ia) != 1) speed *= -m->facing;
    m->spin_speed = speed;
}

// ref: it_80274A64 (the move's end): the model's spinning joint turns by the speed set, in the air
void melee_item_spin_turn(Entity *it)
{
    MeleeItem *m = IT(it);
    if (m->spin_speed != 0.0F && it->situation == SM_AIR && !(m->flags & MIT_HELD)) m->spin += m->spin_speed;
}

void melee_item_spin(const World *w, Entity *it)
{
    melee_item_spin_start(w, it, ItemCommonData_x68_float(itco(w)));
    melee_item_spin_turn(it);
}

bool melee_item_mirror_coll(World *w, Entity *it, u32 mask)
{
    const u8 *ia = item_common(w, it);
    f32 x58 = ia ? ItemAttr_x58(ia) : 0.0F;
    Vec3 *v = &it->kin.ch[KIN_SELF];
    f32 speed = sm_sqrtf(v->x * v->x + v->y * v->y);
    Vec2 sum = { 0.0F, 0.0F };
    bool hit = false;
    const struct { u32 bit; Vec2 n; } surf[4] = {
        { SM_COLL_LWALL, it->coll.lwall_normal }, { SM_COLL_RWALL, it->coll.rwall_normal },
        { SM_COLL_CEIL, it->coll.ceil_normal }, { SM_COLL_FLOOR, it->coll.floor_normal } };
    for (int k = 0; k < 4; k++) {
        if (!(mask & surf[k].bit) || !(v->x * surf[k].n.x + v->y * surf[k].n.y < 0.0F)) continue;
        f32 d = 2.0F * (v->x * surf[k].n.x + v->y * surf[k].n.y);   // lbVector_Mirror
        sum.x += v->x - d * surf[k].n.x;
        sum.y += v->y - d * surf[k].n.y;
        hit = true;
    }
    if (!hit) return false;
    if (sm_sqrtf(sum.x * sum.x + sum.y * sum.y) < 0.01F) sum.x = v->x, sum.y = -1.0F * v->y;
    f32 len = sm_sqrtf(sum.x * sum.x + sum.y * sum.y);   // lbVector_NormalizeXY
    if (len != 0.0F) {
        f32 inv = 1.0F / len;
        sum.x *= inv, sum.y *= inv;
    }
    speed *= x58;
    v->x = sum.x * speed;
    v->y = sum.y * speed;
    return true;
}

// ref: it_2725.c:it_80272860 (gravity, held under the cap)
void melee_item_gravity(Entity *it, f32 g, f32 cap)
{
    f32 *vy = &it->kin.ch[KIN_SELF].y;
    s32 sg = g < 0.0F ? -1 : 1, sv = *vy < 0.0F ? -1 : 1;
    if (sv != sg && !(sm_absf(*vy) < cap)) return;
    *vy -= g;
}

void melee_item_hitbox_off(Entity *it, u32 idx)
{
    it->hit.hb[idx & 3].state = SM_HB_OFF;
    for (int i = 0; i < 4; i++) place_hitbox(it, &it->hit.hb[i]);
}

void melee_item_hitbox_on(Entity *it, u32 idx)
{
    Hitbox *hb = &it->hit.hb[idx & 3];
    if (hb->state != SM_HB_OFF) return;   // (an enabled one is only re-placed by the game: not needed by its callers)
    hb->state = SM_HB_NEW;
    place_hitbox(it, hb);
}

void melee_item_set_scl(World *w, Entity *it, f32 s)
{
    (void)w;
    MeleeItem *m = IT(it);
    m->scl = s;
    m->scale = v3(s, s, s);
    melee_item_owner_scale(it);   // the hitboxes' size (x3C) and the pick-up range times s
}

void melee_item_owner_scale(Entity *it)
{
    // it_80274DFC: the pick-up point and range take the item's scale again (each call, as the game does)
    MeleeItem *g = IT(it);
    for (int i = 0; i < 2; i++) g->grab_off[i] *= g->scale.x, g->grab_rng[i] *= g->scale.x;
    for (int i = 0; i < 4; i++)
        if (it->hit.hb[i].state != SM_HB_OFF) it->hit.hb[i].radius = IT(it)->hit_size;
}

// --- spawn, state, destroy ----------------------------------------------------------------------

// ref: item.c:Item_80268B18 -> Item_8026862C (Item_80267AA8, Item_80267130)
Entity *melee_item_spawn(World *w, const MeleeItemSpawn *s)
{
    u32 serial = melee_item_take_serial(w);   // it_804D6D10++, even for the items not simulated
    const MeleeItemDef *def = melee_specials_item(s->kind);
    if (!def || def->cosmetic || !s->owner || s->owner->kind != SM_KIND_FIGHTER) return NULL;
    const MeleeChar *c = melee_char(w, s->owner);
    s32 ai = -1;
    for (u32 i = 0; i < c->narticles; i++)
        if (c->articles[i].kind == s->kind) ai = (s32)i;
    if (ai < 0) return NULL;
    s32 owner = entity_index(w, s->owner);
    Entity *e = article_spawn(w, &kMeleeGame, s->owner, s->kind, serial, def->art_flags);
    if (!e) {
        if (sim_warn_once(w, MELEE_WARN_FEATURE | 0x500))
            fprintf(stderr, "melee: no entity slot for an item (the match's entity cap is too small)\n");
        return NULL;
    }
    const Entity *oe = &w->entities[owner];
    MeleeItem *m = IT(e);
    const MeleeArticle *ar = &c->articles[ai];
    m->msid = -1;
    m->article = ai;
    m->article_chr = s->owner->fighter.chr;
    m->facing = s->facing < 0.0F ? -1.0F : 1.0F;
    m->anim_rate = 1.0F;
    e->art.life = (f32)(s32)ItemCommonData_x30_lifetime(itco(w));   // Item_80267AA8: it_80275158
    m->dmg_mul = m->dmg_mul2 = 1.0F;
    m->victim = -1;
    m->scale = v3(ar->scl, ar->scl, ar->scl);
    m->rot = ar->root_r;
    m->bone1 = ar->j1_t;
    m->bone2 = v3(0.0F, 0.0F, 0.0F);
    m->bone2_on = 0;
    if (ar->common) {   // item.c:Item_80267AA8: Item.xBCC_unk = x30_unk, xBD4_grabRange = x38_grab_range (unscaled)
        const u8 *ca = data_ptr(world_data(w, SM_GAME_MELEE), ar->common);
        m->grab_off[0] = ItemAttr_x30_unk_x(ca), m->grab_off[1] = ItemAttr_x30_unk_y(ca);
        m->grab_rng[0] = ItemAttr_x38_grab_range_x(ca), m->grab_rng[1] = ItemAttr_x38_grab_range_y(ca);
    }
    // ItemAttr.x1_3 (xDC8.x19): the JObj turns to face (HSD_JObjSetFacingDirItem)
    const u8 *ia = ar->common ? data_ptr(world_data(w, SM_GAME_MELEE), ar->common) : NULL;
    if (ia && (be_u8(ia + 1) & 0x20)) m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);
    // it_8027B070: the owner's move and its instance (staleness)
    m->attack_id = melee_cext(oe)->h.attack_id;
    m->attack_instance = melee_cext(oe)->h.attack_instance;
    m->flags = 0;
    m->ignore_id = 0;
    e->posture.pos = e->posture.pos_prev = s->pos;
    m->coll_cur = s->pos;   // it_80275E98: CollData.cur_pos; its ECB is cleared (mpColl_80043670) and grows from nothing
    e->coll.diamond = e->coll.diamond_prev = (Diamond){ 0 };
    e->coll.floor_line = e->coll.ceil_line = e->coll.lwall_line = e->coll.rwall_line = e->coll.cliff_line = -1;   // (mpColl_InitCollData: no line yet)
    // the spinning joint's own rotation (it_80274990): the root's, or its first child's
    m->spin = ar->spin_level == 0 ? ar->root_r.z : ar->spin_level == 1 ? ar->j1_r.z : 0.0F;
    e->posture.facing = m->facing < 0.0F ? -1 : 1;
    e->situation = s->ground ? SM_GROUND : SM_AIR;
    for (int i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
    melee_item_init_hurt(w, e);   // it_8027163C
    m->holder = -1;
    m->throw_mul = 1.0F;
    if (s->state >= 0) melee_item_set_state(w, e, s->state);
    return e;
}

// --- the stage's Yaku item --------------------------------------------------------------------------------

static bool yaku_no(World *w, Entity *it) { (void)w, (void)it; return false; }
static const MeleeItemState kYakuStates[] = { { yaku_no, NULL, yaku_no }, { yaku_no, NULL, yaku_no }, { yaku_no, NULL, yaku_no } };
// ItemLogicTable of the Yaku kind (it/kinds/ityaku.c): a hit on a fighter calls the stage back and never ends the item
// ref: ityaku.c:it_2E6A_Logic117_DmgReceived: the damage it took this frame goes to the stage's callback (Corneria's cannons), the item's
// own total back to 0 (xC9C), and the item goes on
static bool yaku_hit(World *w, Entity *it)
{
    MeleeItem *m = IT(it);
    s32 dmg = m->dmg_frame;
    m->dmg_taken = 0;
    if (m->article == MELEE_ART_CANNON) melee_ground_cannon_damage(w, (f32)dmg);
    return false;
}
const MeleeItemDef kMeleeYaku = {
    .kind = IT_STAGE_YAKU, .name = "yaku", .states = kYakuStates, .nstates = 3,
    .dmg_dealt = yaku_no, .dmg_received = yaku_hit, .reflected = yaku_no, .clanked = yaku_no, .absorbed = yaku_no, .shield_bounced = yaku_no, .hit_shield = yaku_no,
    .art_flags = SM_ARTF_PIERCE,
};

// ref: item.c:Item_80268B18 -> Item_8026862C for a spawn with no parent (ityaku.c:it_802E6AEC)
Entity *melee_item_stage_spawn(World *w, Vec3 pos)
{
    u32 serial = melee_item_take_serial(w);
    Entity *e = article_spawn(w, &kMeleeGame, NULL, IT_STAGE_YAKU, serial, kMeleeYaku.art_flags);
    if (!e) return NULL;
    MeleeItem *m = IT(e);
    m->msid = -1;
    m->article = -1;
    m->facing = 0.0F;   // spawn.facing_dir = 0 (ityaku.c)
    m->anim_rate = 1.0F;
    e->art.life = (f32)(s32)ItemCommonData_x30_lifetime(itco(w));
    m->dmg_mul = m->dmg_mul2 = 1.0F;
    m->victim = -1;
    m->scale = v3(1.0F, 1.0F, 1.0F);
    m->flags = MIT_HELD;   // the stage places it: no velocity, no blast-zone check
    m->holder = -1;
    m->throw_mul = 1.0F;
    e->posture.pos = e->posture.pos_prev = pos;
    m->coll_cur = pos;
    e->coll.diamond = e->coll.diamond_prev = (Diamond){ 0 };
    e->coll.floor_line = e->coll.ceil_line = e->coll.lwall_line = e->coll.rwall_line = e->coll.cliff_line = -1;
    e->posture.facing = 1;
    e->situation = SM_AIR;
    for (int i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
    return e;
}

// ref: item.c:Item_80268B18 -> Item_8026862C for an item of the stage's own article (itemdata; it_802EAF34 and the Arwings' lasers):
// no fighter behind it, the stage's callbacks drive it. The state is set by the caller (Item_80268E5C).
Entity *melee_item_stage_spawn_kind(World *w, s32 kind, Vec3 pos, f32 facing)
{
    u32 serial = melee_item_take_serial(w);
    const MeleeItemDef *def = melee_specials_item(kind);
    s32 ai = melee_ground_article_index(w, kind);
    if (!def || ai < 0) return NULL;
    Entity *e = article_spawn(w, &kMeleeGame, NULL, kind, serial, def->art_flags);
    if (!e) return NULL;
    const MeleeArticle *ar = melee_ground_article(w, ai);
    MeleeItem *m = IT(e);
    m->msid = -1;
    m->article = MELEE_ART_STAGE + ai;
    m->article_chr = 0;
    m->facing = facing < 0.0F ? -1.0F : 1.0F;
    m->anim_rate = 1.0F;
    e->art.life = (f32)(s32)ItemCommonData_x30_lifetime(itco(w));
    m->dmg_mul = m->dmg_mul2 = 1.0F;
    m->victim = -1;
    m->scale = v3(ar->scl, ar->scl, ar->scl);
    m->rot = ar->root_r;
    m->bone1 = ar->j1_t;
    m->bone2 = v3(0.0F, 0.0F, 0.0F);
    m->bone2_on = 0;
    const u8 *ia = ar->common ? data_ptr(world_data(w, SM_GAME_MELEE), ar->common) : NULL;
    if (ia && (be_u8(ia + 1) & 0x20)) m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);   // ItemAttr.x1_3: the JObj turns to face
    m->attack_id = 0;
    m->attack_instance = 0;
    m->flags = 0;
    m->ignore_id = 0;
    e->posture.pos = e->posture.pos_prev = pos;
    m->coll_cur = pos;
    e->coll.diamond = e->coll.diamond_prev = (Diamond){ 0 };
    e->coll.floor_line = e->coll.ceil_line = e->coll.lwall_line = e->coll.rwall_line = e->coll.cliff_line = -1;
    e->posture.facing = m->facing < 0.0F ? -1 : 1;
    e->situation = SM_AIR;
    for (int i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
    melee_item_init_hurt(w, e);
    m->holder = -1;
    m->throw_mul = 1.0F;
    return e;
}

// ref: item.c:Item_80268B18 / Item_80268B5C -> Item_8026862C -> Item_80267AA8 / Item_80267130 for a common item (ItCo: kinds 0 ..
// 0x22, hold kind 0; the random spawner's, a container's drop, Peach's rare pull): the common article, its owner `owner` (NULL: none),
// at `pos` (SpawnItem.prev_pos; the collision starts there too, it_80275E98's initial collision from SpawnItem.pos = prev_pos), its
// velocity `vel`. The kind's spawned logic is the caller's (Item_8026A810 runs right after).
Entity *melee_item_spawn_common(World *w, s32 kind, const Entity *owner, Vec3 pos, Vec3 vel, f32 facing, bool ground)
{
    const MeleeArticle *ar = melee_itco_article(w, kind);
    const MeleeItemDef *def = melee_specials_item(kind);
    if (!ar || !def) {
        melee_item_take_serial(w);   // (the game's item takes its number: the later ones keep the trace's)
        return NULL;
    }
    u32 serial = melee_item_take_serial(w);
    Entity *e = article_spawn(w, &kMeleeGame, owner, kind, serial, def->art_flags);
    if (!e) {
        if (sim_warn_once(w, MELEE_WARN_FEATURE | 0x501))
            fprintf(stderr, "melee: no entity slot for a common item (the match's entity cap is too small)\n");
        return NULL;
    }
    MeleeItem *m = IT(e);
    const u8 *ia = ar->common ? data_ptr(world_data(w, SM_GAME_MELEE), ar->common) : NULL;
    m->msid = -1;
    m->article = MELEE_ART_COMMON + kind;
    m->article_chr = owner && owner->kind == SM_KIND_FIGHTER ? owner->fighter.chr : 0;
    m->facing = facing < 0.0F ? -1.0F : 1.0F;
    m->anim_rate = 1.0F;
    melee_item_set_lifetime(w, e, (f32)(s32)ItemCommonData_x30_lifetime(itco(w)));   // it_80275158
    m->dmg_mul = m->dmg_mul2 = 1.0F;
    m->victim = -1;
    m->scale = v3(ar->scl, ar->scl, ar->scl);
    m->rot = ar->root_r;
    m->bone1 = ar->j1_t;
    if (ia) {
        m->grab_off[0] = ItemAttr_x30_unk_x(ia), m->grab_off[1] = ItemAttr_x30_unk_y(ia);
        m->grab_rng[0] = ItemAttr_x38_grab_range_x(ia), m->grab_rng[1] = ItemAttr_x38_grab_range_y(ia);
        if (be_u8(ia + 1) & 0x20) m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);   // ItemAttr.x1_3: the JObj turns to face
    }
    if (owner && owner->kind == SM_KIND_FIGHTER) {   // it_8027B070: the owner's move and its instance
        m->attack_id = melee_cext(owner)->h.attack_id;
        m->attack_instance = melee_cext(owner)->h.attack_instance;
    }
    m->flags = MIT_LIFE;   // it_8026B390 (Item_80267130): xDC8.x15, grabbable and its life running
    e->posture.pos = e->posture.pos_prev = pos;
    e->kin.ch[KIN_SELF] = vel;   // it_80273500
    m->coll_cur = pos;
    e->coll.diamond = e->coll.diamond_prev = (Diamond){ 0 };
    e->coll.floor_line = e->coll.ceil_line = e->coll.lwall_line = e->coll.rwall_line = e->coll.cliff_line = -1;
    m->spin = ar->spin_level == 0 ? ar->root_r.z : ar->spin_level == 1 ? ar->j1_r.z : 0.0F;
    e->posture.facing = m->facing < 0.0F ? -1 : 1;
    e->situation = ground ? SM_GROUND : SM_AIR;
    for (int i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
    melee_item_init_hurt(w, e);   // it_8027163C
    m->holder = -1;
    m->throw_mul = 1.0F;
    melee_item_initial_collision(w, e, pos);   // it_80275E98 -> it_80276100 (SpawnItem.x44_flag.b0)
    melee_item_spin_start(w, e, ItemCommonData_x6C_float(itco(w)));   // it_80274658(x6C)
    return e;
}

static void run_script(World *w, Entity *e);

// ref: item.c:Item_80268E5C with the stage's state script (ItemStateDesc.xC_script of its article): hitboxes cleared, the script
// starts and runs its first frame
void melee_item_stage_state(World *w, Entity *e, s32 msid, ScriptId script)
{
    MeleeItem *m = IT(e);
    m->msid = msid;
    m->anim_frame = 0.0F;
    m->frame_rate = 0.0F;
    hitbox_clear_all(&e->hit);
    for (int i = 0; i < SM_SCRIPT_THREADS; i++) memset(&e->scripts[i], 0, sizeof e->scripts[i]);
    if (script) {
        script_start(&e->scripts[0], script, 0.0F, 0.0F, false);
        run_script(w, e);
    }
}

static void run_script(World *w, Entity *e)
{
    MeleeItem *m = IT(e);
    // ref: itanimlist.c:it_802799E4 (timer -= x5D0, then run while due; the frame is x5CC)
    script_step(w, e, &e->scripts[0], m->anim_rate, m->anim_frame);
}

// ref: item.c:Item_802694CC (the animation, then the script one step on), as a spawner calls it
void melee_item_step(World *w, Entity *e)
{
    melee_item_anim_advance(w, e);
    run_script(w, e);
}

void melee_item_anim_update(World *w, Entity *e) { melee_item_step(w, e); }

// ref: item.c:Item_80268E5C with ITEM_ANIM_UPDATE
void melee_item_set_state(World *w, Entity *e, s32 msid) { melee_item_set_state_ex(w, e, msid, 0); }

// The same with ITEM_HIT_PRESERVE (flags & MELEE_ISF_HIT_PRESERVE): the hitboxes of the old state go on (their victim
// records too, so a hit fighter isn't hit again), the new script's hitbox command of the same group edits them
void melee_item_set_state_ex(World *w, Entity *e, s32 msid, u32 flags)
{
    MeleeItem *m = IT(e);
    const MeleeItemDef *def = melee_item_def(w, e);
    const MeleeArticle *ar = melee_item_article(w, e);
    m->msid = msid;
    m->anim_frame = 0.0F;
    m->frame_rate = 0.0F;
    m->desc_override = 0;
    m->desc_restart = 0;
    m->jscale = 0.0F;
    m->stomp_cb = 0;                // jumped_on = NULL
    m->flags &= ~(u32)MIT_THROWN;   // xDC8.x14
    m->kb = 0.0F;                   // xCC8_knockback
    m->dmg_mul2 = (m->flags & MIT_DROP_UPDATE) ? m->throw_mul : 1.0F;   // xC40: xC44 with ITEM_DROP_UPDATE
    m->flags &= ~(u32)MIT_DROP_UPDATE;
    if (!(flags & MELEE_ISF_HIT_PRESERVE)) hitbox_clear_all(&e->hit);   // it_802725D4
    for (int i = 0; i < SM_SCRIPT_THREADS; i++) memset(&e->scripts[i], 0, sizeof e->scripts[i]);
    if (!ar || msid < 0 || msid >= (def && def->descs && def->nstates > MELEE_ITEM_STATES ? def->nstates : MELEE_ITEM_STATES)) return;
    s32 desc = def && def->descs && def->nstates > msid ? def->descs[msid] : msid;   // ItemStateTable.anim_id
    if (desc < 0 || desc >= MELEE_ITEM_STATES) return;   // HSD_JObjRemoveAnimAll, no script
    if (ar->has_anim[desc] && !(def && def->anim_frames) &&
        sim_warn_once(w, MELEE_WARN_FEATURE | 0x600 | (u32)(e->art.kind & 0xFF)))
        fprintf(stderr, "melee: item %s state %d has an animation; item animations are not simulated\n",
                def ? def->name : "?", msid);
    // the scale is the item's (HSD_JObjSetScaleItem: Item.scl); the ray items set their own each frame
    f32 scl = m->scl != 0.0F ? m->scl : ar->scl;
    m->scale = v3(scl, scl, scl);
    if (ar->script[desc]) {
        script_start(&e->scripts[0], ar->script[desc], 0.0F, 0.0F, false);
        run_script(w, e);
    }
}

// ref: item.c:Item_8026A8EC (the callbacks the sim sees; effects and sounds are presentation)
void melee_item_destroy(World *w, Entity *e) { melee_item_destroy_t(w, e, MELEE_DESTROY_NONE); }

// ref: item.c:ItemSwitch / it_2725.c:it_8027327C: destroy_type 0 plays ItemAttr.destroy_gfx (+0x64) and destroy_sfx (+0x78), types 1 and
// 2 the break pair (+0x68 / +0x7C), 3 and 4 nothing; Item_8026A8EC skips all of it for an item a fighter holds. The effect is
// it_802787B4 -> it_80278800 -> efSync_Spawn(id, item, &pos) with pos = the item's root joint (JObj 0) in world space, no parent
// kept: the ids the fighters' articles carry (0x421 the puff, 0x41C, 0x40C, 0x237) all take that plain-position branch.
// The sound is Item_8026AE84(item, sfx, 0x7F, 0x40), unless the item was made silent (xDCD.b2: the turnip's pull).
static void destroy_effect(World *w, Entity *e, int type)
{
    MeleeItem *m = IT(e);
    const MeleeArticle *ar = melee_item_article(w, e);
    if (!ar || !ar->common || (type != MELEE_DESTROY_TIMEOUT && type != MELEE_DESTROY_COLLIDE && type != MELEE_DESTROY_HIT)) return;
    if (m->flags & MIT_QUIET) return;                       // !xDCF.b2
    if ((m->flags & MIT_HELD) && m->holder >= 0) return;   // (!x13 || owner == NULL)
    const u8 *attr = data_ptr(world_data(w, SM_GAME_MELEE), ar->common);
    bool timeout = type == MELEE_DESTROY_TIMEOUT;
    s32 gfx = be_s32(attr + (timeout ? ItemAttr_destroy_gfx_OFF : 0x68));
    s32 sfx = be_s32(attr + (timeout ? ItemAttr_destroy_sfx_OFF : 0x7C));
    // The JObj's translation is set from Item.pos in the collision proc (Item_80269978) only when its callback doesn't end the item,
    // so an item that ends there (type 1) has the position it left the last tick at, one move behind: Dolphin's turnip landing at
    // tick 674 of items_catch_self is at pos - velocity to 1e-4 (the callback leaves pos alone). A callback that moves the item before
    // ending it (a floor clamp) puts this up to one move off.
    Vec3 at = e->posture.pos;
    if (type == MELEE_DESTROY_COLLIDE) at = v3_sub(at, e->kin.ch[KIN_SELF]);
    if (gfx >= 0 && gfx < 0x600) melee_gfx_at(w, e, (u32)gfx, at, 0.0F, 0.0F);   // (-1: none)
    if (!(m->flags & MIT_NO_SFX)) melee_sfx_item_play(w, e, sfx, 0x7F, 0x40);
}

void melee_item_destroy_t(World *w, Entity *e, int destroy_type)
{
    if (e->kind != SM_KIND_ARTICLE) return;
    destroy_effect(w, e, destroy_type);
    const MeleeItemDef *def = melee_item_def(w, e);
    if (def && def->destroyed) def->destroyed(w, e);
    world_despawn(w, e);
}

// --- script ops (ref: it/itanimlist.c) -----------------------------------------------------------


// ref: itcoll.c:it_80272460 — the damage, staled by the owner's queue (ft_80089228)
static void set_damage(World *w, Entity *e, Hitbox *hb, u32 dmg)
{
    MeleeItem *m = IT(e);
    hb->game = (hb->game & ~(u32)MELEE_HBG_UNSTALED) | (dmg & MELEE_HBG_UNSTALED);
    f32 d = (f32)dmg;
    Entity *o = melee_item_owner(w, e);
    if (o) {
        f32 mul = melee_stale_mul(w, o, m->attack_id);
        if (mul != 1.0F) d *= mul;
    }
    hb->damage = d;
}

// ref: itcoll.c:it_8026FCF8 — a new hitbox of an item with an ignore id takes the victim records of another live
// hitbox of its group on any item of that id (itself included), so a stream of items hits a fighter once together
static bool item_copy_sibling_records(World *w, Entity *e, Hitbox *hb)
{
    u32 id = IT(e)->ignore_id;
    if (!id) return false;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o->kind != SM_KIND_ARTICLE || o->game != SM_GAME_MELEE || IT(o)->ignore_id != id) continue;
        for (u32 k = 0; k < SM_HITBOXES; k++) {
            const Hitbox *src = &o->hit.hb[k];
            if (src != hb && src->state != SM_HB_OFF && src->group == hb->group) {
                memcpy(hb->rec, src->rec, sizeof hb->rec);
                IT(e)->phantom[hb - e->hit.hb] = IT(o)->phantom[k];
                return true;
            }
        }
    }
    return false;
}

void melee_item_script_op(World *w, Entity *e, u32 op, const u32 *a, u32 n)
{
    MeleeItem *m = IT(e);
    switch (op) {
    case MELEE_SOP_IT_HITBOX: { // ref: it_802790C0
        if (n < 21) return;
        u32 id = a[0] & 3;
        Hitbox *hb = &e->hit.hb[id];
        if (hb->state == SM_HB_OFF || hb->group != (u8)a[1]) {
            hb->group = (u8)a[1];
            hb->state = SM_HB_NEW;
            if (!item_copy_sibling_records(w, e, hb)) hitbox_clear_records(hb);   // it_8026FCF8
        }
        hb->bone = (s16)a[2];           // 0: the item's root JObj
        hb->shape = SM_SHAPE_SPHERE;
        set_damage(w, e, hb, (u32)(m->dmg_mul * ((f32)a[3] * m->dmg_mul2)));
        hb->radius = 0.003906f * (f32)a[4];
        m->hit_size = hb->radius;
        const MeleeArticle *ar = melee_item_article(w, e);
        f32 scl = m->scl != 0.0F ? m->scl : ar ? ar->scl : 1.0F;
        hb->radius *= 1.0F / scl;       // it_80275594(item, idx, 1 / item->scl)
        hb->offset = v3(0.003906f * (f32)(s32)a[5], 0.003906f * (f32)(s32)a[6], 0.003906f * (f32)(s32)a[7]);
        hb->angle = (s16)a[8];
        hb->kbg = (f32)a[9];
        hb->wkb = (f32)a[10];
        hb->bkb = (f32)a[11];
        hb->element = (u8)a[12];
        hb->shield_damage = (f32)(s32)a[14];
        hb->part = (u8)a[15];           // sfx severity
        hb->target = (u8)a[16];         // sfx kind
        u32 bits = a[20];
        hb->flags = (a[13] ? SM_HBF_CLANK : 0) | (a[17] ? SM_HBF_AIR : 0) | (a[18] ? SM_HBF_GROUND : 0) |
                    ((bits & MELEE_IHB_REFLECTABLE) ? SM_HBF_REFLECTABLE : 0) |
                    ((bits & MELEE_IHB_ABSORBABLE) ? SM_HBF_ABSORBABLE : 0);
        hb->game = (hb->game & MELEE_HBG_UNSTALED) | ((bits & MELEE_IHB_FIGHTERS) ? MELEE_HBG_FIGHTERS : 0) |
                   ((bits & MELEE_IHB_ITEMS) ? MELEE_HBG_X42B7 : 0) | ((bits & MELEE_IHB_X42B4) ? MELEE_HBG_X42B4 : 0) |
                   ((bits & MELEE_IHB_SHIELDABLE) ? MELEE_HBG_SHIELDABLE : 0) |
                   ((bits & MELEE_IHB_FACING) ? MELEE_HBG_FACING : 0) |
                   ((bits & MELEE_IHB_BOUNCE) ? MELEE_HBG_BOUNCE : 0) |
                   ((bits & MELEE_IHB_GRABBABLE) ? MELEE_HBG_GRABBABLE : 0) |
                   ((bits & MELEE_IHB_X41B4) ? MELEE_HBG_X41B4 : 0) |
                   ((bits & MELEE_IHB_X41B5) ? MELEE_HBG_X41B5 : 0) | ((bits & MELEE_IHB_X41B6) ? MELEE_HBG_X41B6 : 0);
        hb->rehit = (u8)a[19];         // x40_b4
        hb->hitlag_mul = hb->sdi_mul = 1.0F;
        hb->move = m->attack_id;
        hb->instance = m->attack_instance;
        // one made by a proc after the hitbox update (HSD_GObj_CurrentInvokedProc->s_link > 11) is
        // placed at once
        if (melee_world(w)->phase >= MELEE_PHASE_GRAB) place_hitbox(e, hb);
        return;
    }
    case MELEE_SOP_IT_HITBOX_DAMAGE: // ref: it_80279544
        if (n >= 2) set_damage(w, e, &e->hit.hb[a[0] & 3], (u32)(m->dmg_mul * ((f32)a[1] * m->dmg_mul2)));
        return;
    case MELEE_SOP_IT_HITBOX_SIZE: { // ref: it_802795EC
        if (n < 2) return;
        const MeleeArticle *ar = melee_item_article(w, e);
        Hitbox *hb = &e->hit.hb[a[0] & 3];
        hb->radius = 0.003906f * (f32)a[1];
        if (hb->state != SM_HB_OFF) hb->radius *= 1.0F / (m->scl != 0.0F ? m->scl : ar ? ar->scl : 1.0F);
        return;
    }
    case MELEE_SOP_IT_HITBOX_REMOVE: // ref: it_80272560: off, then every hitbox placed (it_8027129C x4)
        if (n >= 1) e->hit.hb[a[0] & 3].state = SM_HB_OFF;
        for (int i = 0; i < 4; i++) place_hitbox(e, &e->hit.hb[i]);
        return;
    case MELEE_SOP_IT_HITBOX_CLEAR: // ref: it_802725D4
        hitbox_clear_all(&e->hit);
        return;
    case MELEE_SOP_IT_CMD_VAR:
        if (n >= 2 && a[0] < 3) e->sm.script_flags[a[0]] = a[1];
        return;
    case MELEE_SOP_IT_CMD_FLAG:
        e->sm.script_flags[3] |= 1;
        return;
    default:   // cosmetic: effects, sounds, colour animations
        if (op == MELEE_SOP_COSMETIC && n >= 1 && !melee_sfx_item_op(w, e, a[0] >> 26, a, n))
            sim_emit(w, e, 0x40u | (a[0] >> 26), a, n);
        return;
    }
}

// --- geometry ---------------------------------------------------------------------------------

// The item's root JObj (HSD_JObjSetTranslate(pos), its rotation and scale): hitbox offsets are
// points in it (lb_8000B1CC on hit->jobj; every item here uses the root, bone 0).
Vec3 melee_item_point(const Entity *e, Vec3 off)
{
    const MeleeItem *m = melee_citem(e);
    MeleeMtx mt;
    mskel_srt_mtx(&mt, m->scale, m->rot, e->posture.pos);
    if (off.x == 0.0F && off.y == 0.0F && off.z == 0.0F) return e->posture.pos;
    return mskel_mtx_point(&mt, off);
}

// ref: itcoll.c:it_8027129C / it_8027137C
static void place_hitbox(Entity *e, Hitbox *hb)
{
    if (hb->state == SM_HB_OFF) return;
    // bone 1: the root's first child, at its rest translation (its own rotation and scale, which
    // only an offset would feel, are not kept: every bone-1 hitbox here has none)
    Vec3 off = hb->bone == 1 ? v3_add(melee_citem(e)->bone1, hb->offset)
               : hb->bone == 2 && melee_citem(e)->bone2_on
                     ? v3_add(v3_add(melee_citem(e)->bone1, melee_citem(e)->bone2), hb->offset) : hb->offset;
    if (melee_citem(e)->jscale != 0.0F) off = v3(off.x * melee_citem(e)->jscale, off.y * melee_citem(e)->jscale, off.z * melee_citem(e)->jscale);
    Vec3 p = melee_item_point(e, off);
    if (melee_citem(e)->root_pos_on) {   // the JObj's matrix is the hold's, not the item's position
        MeleeMtx mt;
        mskel_srt_mtx(&mt, melee_citem(e)->scale, melee_citem(e)->rot, melee_citem(e)->root_pos);
        p = (off.x == 0.0F && off.y == 0.0F && off.z == 0.0F) ? melee_citem(e)->root_pos : mskel_mtx_point(&mt, off);
    }
    if (hb->state == SM_HB_NEW) {
        hb->pos = hb->pos_prev = p;
        hb->state = SM_HB_FIRST;
    } else {
        hb->state = SM_HB_SWEPT;
        hb->pos_prev = hb->pos;
        hb->pos = p;
    }
    if (melee_citem(e)->cap_on) {   // the kind's own capsule (itmasterhandlaser.c: it_80275820)
        hb->pos_prev = melee_citem(e)->cap_a;
        hb->pos = melee_citem(e)->cap_b;
        hb->state = SM_HB_SWEPT;
    }
}

// --- the frame ----------------------------------------------------------------------------------

// ref: itcoll.c:itColl_chkECBOverlap — the point `t` in the box of a and b's ECB offsets summed around (x, y). The game's x20 box
// has right <= 0 <= left (its "left" is the larger x), so the test reads right <= t.x <= left.
static bool ecb_overlap(f32 x, f32 y, const f32 a[4], const f32 b[4], Vec3 t)
{
    f32 top = y + (a[0] + b[0]), bottom = y + (a[1] + b[1]), right = x + (a[2] + b[2]), left = x + (a[3] + b[3]);
    return top >= t.y && bottom <= t.y && right <= t.x && left >= t.x;
}

// ref: lb/lbvector.c:lbvector_sin / lbvector_cos — the game's quintic sine (cos(0) comes out 1.0039: the box below is that much
// larger even at rest, which is what lets two tomatoes 4.00002 apart still push: items_heal_tomato tick 1626)
static f32 lbv_sin(f32 a)
{
    if (a > (f32)MELEE_PI) a -= (f32)(2.0 * MELEE_PI);
    else if (a < -(f32)MELEE_PI) a += (f32)(2.0 * MELEE_PI);
    return 0.9878619909286499F * a - 0.15527099370956421F * a * a * a + 0.0056429998949170113F * a * a * a * a * a;
}
static f32 lbv_cos(f32 a) { return lbv_sin(a + (f32)(MELEE_PI / 2.0)); }

// ref: itcoll.c:it_80271A58 / it_80271830 (proc 9, every frame) — xBEC: ItemAttr.x20 (xBDC; unscaled at a spawn, it_80274E44 scales
// it only where a kind sets a scale), its sides swapped facing right when the model turns to face (xDC8.x19), then turned about Z by
// the spinning joint's angle (lbVector_RotateAboutUnitAxis with the axis (0, 0, 1)) and boxed again
static void item_box(const World *w, const Entity *it, f32 out[4])
{
    const u8 *ia = item_common(w, it);
    const MeleeItem *m = melee_citem(it);
    if (!ia) { out[0] = out[1] = out[2] = out[3] = 0.0F; return; }
    f32 top = ItemAttr_x20_top(ia), bottom = ItemAttr_x20_bottom(ia), right = ItemAttr_x20_right(ia), left = ItemAttr_x20_left(ia);
    if (m->facing == 1.0F && ItemAttr_x1_3(ia) == 1) {
        f32 t = -right;
        right = -left;
        left = t;
    }
    f32 a = m->spin;
    while (a < 0.0F) a += (f32)(2.0 * MELEE_PI);
    while (a > (f32)(2.0 * MELEE_PI)) a -= (f32)(2.0 * MELEE_PI);
    f32 s = lbv_sin(a), c = lbv_cos(a);
    // the four points (0, top), (0, bottom), (right, 0), (left, 0) turned: (x c - y s, x s + y c)
    f32 px[4] = { -top * s, -bottom * s, right * c, left * c }, py[4] = { top * c, bottom * c, right * s, left * s };
    f32 mx = px[0], nx = px[0], my = py[0], ny = py[0];
    for (int k = 1; k < 4; k++) {
        mx = px[k] > mx ? px[k] : mx, nx = px[k] < nx ? px[k] : nx;
        my = py[k] > my ? py[k] : my, ny = py[k] < ny ? py[k] : ny;
    }
    out[0] = my, out[1] = ny, out[2] = nx, out[3] = mx;   // top, bottom, right (the least x), left (the most)
}

// ref: itcoll.c:it_802721B8 — an item on the floor (xDC8.x1A: ItemAttr.x1_4) is pushed ItemCommonData.x7C a frame off a fighter
// standing over it (it_80271B60: their positions with the box {14, 0, -3, 3}) and off another item on the floor (it_80271D2C); right
// over one another the way is HSD_Randi(2) against an item before it in the item list, else against that item's last push (xDC8.x1B:
// its proc 1 ran this frame). The list is the spawn order (Link.serial): the others are read in it, the last overlap wins. The
// fighters' positions are the game's from the first item's proc 9 last frame (ftCo_80098634): here, where they are now (the same
// between frames).
static void nudge(World *w, Entity *e)
{
    MeleeItem *m = IT(e);
    m->nudge_next = 0.0F;
    const u8 *ia = item_common(w, e);
    if ((m->flags & (MIT_HELD | MIT_NO_NUDGE)) || e->situation != SM_GROUND || !ia || !ItemAttr_x1_4(ia)) return;
    f32 step = ItemCommonData_x7C_float(itco(w)), mine[4];
    item_box(w, e, mine);
    Vec3 p = e->posture.pos;
    static const f32 kFighterBox[4] = { 14.0F, 0.0F, -3.0F, 3.0F };   // ftCo_DownAttack.c ecb_offset
    for (s32 i = 0; i < w->nentities; i++) {   // it_80271B60
        const Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER && f->kind != SM_KIND_DORMANT) continue;
        Vec3 fp = f->posture.pos;
        if (!ecb_overlap(fp.x, fp.y, mine, kFighterBox, p)) continue;
        f32 dir;
        if (sm_absf(p.x - fp.x) < 0.001F) dir = rng_gameplay(w, entity_index(w, e), "item_nudge_ft", 2) != 0 ? 1.0F : -1.0F;
        else dir = p.x - fp.x < 0.0F ? -1.0F : 1.0F;
        m->nudge_next = step * dir;
    }
    s32 order[SM_MAX_ENTITIES], n = 0;   // the items in spawn order
    for (s32 i = 0; i < w->nentities; i++) {
        if (w->entities[i].kind != SM_KIND_ARTICLE) continue;
        s32 k = n++;
        while (k > 0 && w->entities[order[k - 1]].link.serial > w->entities[i].link.serial) order[k] = order[k - 1], k--;
        order[k] = i;
    }
    for (s32 x = 0; x < n; x++) {   // it_80271D2C
        const Entity *o = &w->entities[order[x]];
        if (o == e || o->kind != SM_KIND_ARTICLE || o->game != SM_GAME_MELEE) continue;
        const MeleeItem *om = melee_citem(o);
        if ((om->flags & (MIT_HELD | MIT_BLAST)) || o->situation != SM_GROUND) continue;
        // (an item of hold_kind 3 counts only with xDC8.x1E, set at every spawn and cleared by nothing simulated here)
        f32 theirs[4];
        item_box(w, o, theirs);
        Vec3 op = o->posture.pos;
        if (!ecb_overlap(op.x, op.y, mine, theirs, p)) continue;
        f32 dir;
        if (sm_absf(p.x - op.x) < 0.001F) {
            if (o->link.serial > e->link.serial) dir = om->nudge < 0.0F ? 1.0F : -1.0F;   // (x1B clear: not yet this frame)
            else dir = rng_gameplay(w, entity_index(w, e), "item_nudge", 2) != 0 ? 1.0F : -1.0F;
        } else {
            dir = p.x - op.x < 0.0F ? -1.0F : 1.0F;
        }
        m->nudge_next = step * dir;
    }
}

// ref: itcoll.c:it_80271F78 (from it_802721B8, after the push above) — a heavy item on the floor is pushed x7C a frame off another
// heavy item on the floor (not held, not an explosion: xDD1.b0) by their item boxes (xBEC), the last overlap in the list winning;
// right over one another the way is HSD_Randi(2) against an item whose proc 1 ran this frame (x1B: one earlier in the list), else
// against that item's last push. The party balls that land on one spot (items_kusudama) and the crates.
static void nudge_heavy(World *w, Entity *e)
{
    MeleeItem *m = IT(e);
    if ((m->flags & MIT_HELD) || e->situation != SM_GROUND || !melee_item_heavy(w, e)) return;
    f32 step = ItemCommonData_x7C_float(itco(w)), mine[4];
    item_box(w, e, mine);
    Vec3 p = e->posture.pos;
    s32 order[SM_MAX_ENTITIES], n = 0;   // the items in spawn order
    for (s32 i = 0; i < w->nentities; i++) {
        if (w->entities[i].kind != SM_KIND_ARTICLE) continue;
        s32 k = n++;
        while (k > 0 && w->entities[order[k - 1]].link.serial > w->entities[i].link.serial) order[k] = order[k - 1], k--;
        order[k] = i;
    }
    for (s32 x = 0; x < n; x++) {
        const Entity *o = &w->entities[order[x]];
        if (o == e || o->game != SM_GAME_MELEE) continue;
        const MeleeItem *om = melee_citem(o);
        if ((om->flags & (MIT_HELD | MIT_BLAST)) || o->situation != SM_GROUND || !melee_item_heavy(w, o)) continue;
        f32 theirs[4];
        item_box(w, o, theirs);
        Vec3 op = o->posture.pos;
        // (itColl_chkECBOverlap(theirs' place, my box, their box, my place): the same test as the light push's, from the other side)
        if (!ecb_overlap(op.x, op.y, mine, theirs, p)) continue;
        f32 dir;
        if (sm_absf(p.x - op.x) < 0.001F) {
            if (o->link.serial > e->link.serial) dir = om->nudge < 0.0F ? 1.0F : -1.0F;   // (x1B clear: not yet this frame)
            else dir = rng_gameplay(w, entity_index(w, e), "item_nudge_heavy", 2) != 0 ? 1.0F : -1.0F;
        } else {
            dir = p.x - op.x < 0.0F ? -1.0F : 1.0F;
        }
        m->nudge_next = step * dir;
    }
}

// ref: item.c:Item_802693E4 (proc 0), Item_80269528 (proc 1)
void melee_item_act_pass(World *w, Entity *e, u32 pass)
{
    MeleeItem *m = IT(e);
    melee_world(w)->phase = MELEE_PHASE_ACT;
    if (pass == 0) {
        if (e->art.hitlag > 0.0F) {
            e->art.hitlag -= 1.0F;
            if (e->art.hitlag <= 0.0F) {
                e->art.hitlag = 0.0F;
                m->flags &= ~(u32)(MIT_HITLAG | MIT_DMG_HITLAG);   // xB / x9; Item_8026A1E8 (exited_hitlag: none here)
            }
        }
        return;
    }
    if (pass != 1) return;
    if (!(m->flags & MIT_HITLAG)) {
        // Item_802694CC: HSD_JObjAnimAll (a kind that keeps its frames: melee_item_anim_advance; the others'
        // frame stays), then the command script
        melee_item_anim_advance(w, e);
        run_script(w, e);
        const MeleeItemDef *def = melee_item_def(w, e);
        if (def && m->msid >= 0 && m->msid < def->nstates && def->states[m->msid].anim &&
            def->states[m->msid].anim(w, e)) {
            melee_item_destroy_t(w, e, MELEE_DESTROY_TIMEOUT);   // destroy_type 0
            return;
        }
    }
    // The common items' life timer (xDC8.x15, kind < L_Gun_Ray, not xDD0.b3); fighters' items count down in their own anim
    // callbacks (it_80273130). Under ItemCommonData.x34 frames the model blinks (it_802728C8: presentation, melee_itco_hidden).
    if ((m->flags & MIT_LIFE) && m->article >= MELEE_ART_COMMON && e->art.kind < MELEE_ITCO_KINDS && !(m->flags & MIT_HELD)) {
        e->art.life -= 1.0F;
        if (e->art.life <= 0.0F) {
            melee_item_destroy_t(w, e, MELEE_DESTROY_TIMEOUT);   // destroy_type 0
            return;
        }
    }
    if (m->article >= MELEE_ART_COMMON) nudge(w, e);   // it_802721B8 (the fighters' own items: not yet, melee.item.nudge-common-only)
    if (m->article >= MELEE_ART_COMMON) nudge_heavy(w, e);
}

// ref: item.c:Item_802697D4 (proc 4)
void melee_item_move(World *w, Entity *e)
{
    MeleeItem *m = IT(e);
    m->nudge = m->nudge_next;
    melee_world(w)->phase = MELEE_PHASE_MOVE;
    const MeleeItemDef *def = melee_item_def(w, e);
    if (!(m->flags & MIT_HITLAG)) {
        if (def && m->msid >= 0 && m->msid < def->nstates && def->states[m->msid].phys) def->states[m->msid].phys(w, e);
        if (e->kind != SM_KIND_ARTICLE) return;   // its phys destroyed it (Link's boomerang, caught by nobody)
        // ref: Item_802697D4: a held item (xDC8.x13) isn't moved by its velocity, not even checked against a blast zone
        // + x70_nudge (on a sloped floor the game turns the sum along it, it_8027737C, only while sliding: not ported)
        if (!(m->flags & MIT_HELD)) e->posture.pos = v3_add(e->posture.pos, v3_add(e->kin.ch[KIN_SELF], v3(m->nudge, 0.0F, 0.0F)));
    }
    // Item_802696CC: past a blast zone (xDCC b3 with b4567 = 15 from Item_80267AA8); the top one is
    // y > 10000
    if (!(m->flags & (MIT_HELD | MIT_NO_BLAST)) && melee_stage_has_blast(w)) {
        MeleeStageInfo si = melee_stage_info(w);
        Vec3 p = e->posture.pos;
        if (p.x > si.blast_right || p.x < si.blast_left || p.y > 10000.0F || p.y < si.blast_bottom) {
            melee_item_destroy_t(w, e, MELEE_DESTROY_BLAST);   // destroy_type 3
            return;
        }
    }
    // it_80274A64: an airborne item's spin turns its model (and its ECB: it_80274990); the fighters' items do it in their own
    // phys, the common items here
    if (m->article >= MELEE_ART_COMMON && !(m->flags & MIT_HITLAG)) melee_item_spin_turn(e);
}

// ref: item.c:Item_80269978 (proc 5)
void melee_item_collide(World *w, Entity *e)
{
    MeleeItem *m = IT(e);
    const MeleeItemDef *def = melee_item_def(w, e);
    Vec3 last = m->coll_cur;
    Diamond dlast = e->coll.diamond;
    if (def && m->msid >= 0 && m->msid < def->nstates && def->states[m->msid].coll && def->states[m->msid].coll(w, e)) {
        melee_item_destroy_t(w, e, MELEE_DESTROY_COLLIDE);   // destroy_type 1
        return;
    }
    // ref: ithitbox.c:it_8027574C — the top fighters land on (xB54): its move this frame (it_80274D04: the ECB centre now less the
    // collision's start, it_8026BB88 / it_8026BBCC) and its top span (it_80274D6C). The start's ECB is the one before this frame's
    // collision (CollData.xE4_ecb).
    const Diamond *d = &e->coll.diamond;
    const Vec3 p = e->posture.pos;
    m->stomp_box[0] = p.x - last.x;
    m->stomp_box[1] = (p.y + 0.5F * (d->top + d->bottom)) - (last.y + 0.5F * (dlast.top + dlast.bottom));
    m->stomp_box[2] = d->left + p.x;
    m->stomp_box[3] = d->right + p.x;
    m->stomp_box[4] = d->side_y + p.y + d->top;
}

// ref: item.c:Item_80269A9C (proc 9, accessory) and Item_80269B60 (proc 11: it_8027137C)
void melee_item_place(World *w, Entity *e)
{
    melee_world(w)->phase = MELEE_PHASE_PLACE;
    const MeleeItemDef *def = melee_item_def(w, e);
    if (def && def->accessory && !(IT(e)->flags & MIT_HITLAG)) {   // Item_80269A9C: on_accessory
        def->accessory(w, e);
        if (e->kind != SM_KIND_ARTICLE) return;
    }
    // Item_80269B60: a fighter landed on it (xCFC) and its code listens (jumped_on)
    if (IT(e)->stomper && IT(e)->stomp_cb && def && def->jumped_on && def->jumped_on(w, e)) {
        melee_item_destroy_t(w, e, MELEE_DESTROY_HIT);   // destroy_type 2
        return;
    }
    for (int i = 0; i < 4; i++) place_hitbox(e, &e->hit.hb[i]);   // it_8027137C
    IT(e)->root_pos_on = 0;
    hitbox_tick_records(&e->hit);                                  // it_8027146C: records lapse
}

// ref: itcoll? it_26B1.c:it_8026B424 — an item's hitlag from damage
static f32 item_hitlag(const World *w, s32 dmg)
{
    const u8 *c = itco(w);
    return (f32)(s32)(((f32)dmg * ItemCommonData_xB8(c)) + ItemCommonData_xBC(c));
}

static bool call(World *w, Entity *e, bool (*cb)(World *, Entity *))
{
    if (cb && cb(w, e)) {
        melee_item_destroy_t(w, e, MELEE_DESTROY_HIT);   // destroy_type 2
        return true;
    }
    return false;
}

// ref: item.c:Item_80269F14 (reflected)
static bool on_reflect(World *w, Entity *e, const MeleeItemDef *def)
{
    MeleeItem *m = IT(e);
    if (!(m->flags & MIT_KEEP_OWNER)) article_take_reflect(w, e);
    if (call(w, e, def ? def->reflected : NULL)) return true;
    if (!(m->flags & MIT_NO_REFLECT_DMG)) {
        u32 cap = ItemCommonData_xD8(itco(w));
        for (int i = 0; i < 4; i++) {
            Hitbox *hb = &e->hit.hb[i];
            if (hb->state == SM_HB_OFF) continue;
            f32 t = hb->damage * e->art.dmg_mul + 0.99F;
            u32 d = (u32)t;
            if (d > cap) d = cap;
            set_damage(w, e, hb, d);
        }
    }
    return false;
}

// ref: item.c:Item_80269DC8 (shield)
static bool on_shield(World *w, Entity *e, const MeleeItemDef *def)
{
    MeleeItem *m = IT(e);
    const u8 *c = itco(w);
    if ((m->flags & MIT_SHIELD_BOUNCE) && e->situation == SM_AIR &&
        ((m->flags & MIT_BOUNCE_FORCED) ||
         m->shield_angle < (f32)MELEE_PI / 180.0F * (90.0F + ItemCommonData_unk_degrees(c)))) {
        if (!(m->flags & MIT_BOUNCE_FORCED)) {
            m->shield_angle -= (f32)MELEE_PI_2;
            if (m->shield_angle < 0.0F) m->shield_angle = 0.0F;
        }
        return call(w, e, def ? def->shield_bounced : NULL);
    }
    const MeleeArticle *ar = melee_item_article(w, e);
    const u8 *ia = ar && ar->common ? data_ptr(world_data(w, SM_GAME_MELEE), ar->common) : NULL;
    if (ia && (be_u8(ia + 1) & 0x08)) m->hitlag_dmg = m->shield_dmg;   // it_80274C78: xCA8 = xC50
    return call(w, e, def ? def->hit_shield : NULL);
}

// ref: item.c:Item_80269CC4 (after the resolution)
static void clear_outcomes(Entity *e)
{
    MeleeItem *m = IT(e);
    e->art.outcome = 0;
    e->art.by = SM_NO_ENTITY;
    e->art.dmg_mul = e->art.speed_mul = 1.0F;
    m->dmg_dealt = m->reflect_over = m->clank_dmg = m->shield_dmg = 0;
    m->hitlag_floor = 0.0F;
    m->victim = -1;
    m->reflect_dir = 0.0F;
    m->out_dir = 0.0F;
    m->hitlag_dmg = 0;
    m->dmg_frame = m->dmg_frame_max = 0;   // xCA0, xCA4
    m->kb = 0.0F;                          // xCC8
    m->in_dir = 0.0F;                      // xCCC
    m->src = m->touch_by = -1;             // xCEC / xCF0, toucher
    m->stomper = 0;                        // xCFC
    m->stomp_dir = 0.0F;                   // xCD0
    m->flags &= ~(u32)(MIT_SHIELD_BOUNCE | MIT_BOUNCE_FORCED | MIT_KEEP_OWNER | MIT_REFLECT_KEEP | MIT_TOUCHED);
}

// ref: item.c:Item_8026A294 (proc 14)
void melee_item_resolve(World *w, Entity *e)
{
    MeleeItem *m = IT(e);
    melee_world(w)->phase = MELEE_PHASE_RESOLVE;
    const MeleeItemDef *def = melee_item_def(w, e);
    const MeleeArticle *ar = melee_item_article(w, e);
    const u8 *ia = ar && ar->common ? data_ptr(world_data(w, SM_GAME_MELEE), ar->common) : NULL;
    bool hitlag_from_dmg = ia && (be_u8(ia + 1) & 0x08) && !(m->flags & MIT_HITLAG_OFF);   // ItemAttr.x1_5 -> xDC8.xC (it_80274C78)
    if (m->kb != 0.0F || m->dmg_frame) {
        // OnTakeDamageThink (melee_itemhit.c filled xCA0 / xCC8)
        m->dmg_taken += m->dmg_frame;
        if (m->dmg_taken > 999) m->dmg_taken = 999;
        m->hitlag_dmg = m->dmg_frame;
        m->flags |= MIT_DMG_HITLAG;
        if (call(w, e, def ? def->dmg_received : NULL)) return;
    } else if (m->shield_dmg) {
        if (on_shield(w, e, def)) return;
    } else if (m->clank_dmg) {
        if (hitlag_from_dmg) m->hitlag_dmg = m->clank_dmg;
        if (call(w, e, def ? def->clanked : NULL)) return;
    } else if (m->dmg_dealt || m->reflect_over) {
        if (hitlag_from_dmg) m->hitlag_dmg = m->dmg_dealt;
        if (call(w, e, def ? def->dmg_dealt : NULL)) return;
    } else if (e->art.outcome & SM_AOUT_REFLECT) {
        if (on_reflect(w, e, def)) return;
    } else if (e->art.outcome & SM_AOUT_ABSORB) {
        if (call(w, e, def ? def->absorbed : NULL)) return;
    } else if (m->flags & MIT_TOUCHED) {
        if (call(w, e, def ? def->touched : NULL)) return;
    }
    // ref: item.c:Item_8026A294: a hitlag floor (xCC0, a counter's: ftColl_80077688) wins over the damage's (xDC8.xD is set for every item but
    // Pikachu's Thunder, which never meets a shield); claim melee.marth.counter-item-hitlag
    if (m->hitlag_floor > 0.0F) {
        if (e->art.hitlag < m->hitlag_floor) e->art.hitlag = m->hitlag_floor;
        m->flags |= MIT_HITLAG;
    } else if (m->hitlag_dmg) {
        f32 hl = item_hitlag(w, m->hitlag_dmg);
        if (e->art.hitlag < hl) e->art.hitlag = hl;
        m->flags |= MIT_HITLAG;   // EnterHitlagThink (entered_hitlag: none here)
    }
    clear_outcomes(e);
}

// --- the projectile interface (sm_article.h): interactions another game detects ------------------
// Melee's own detection (melee_hit.c, ftColl_8007925C) records into MeleeItem directly; these are
// the same records for a reflector, absorber or hitbox of another game.

static void art_reflect(World *w, Entity *e, u32 hb, Entity *by, const ReflectParams *p)
{
    (void)w, (void)hb, (void)by;
    MeleeItem *m = IT(e);
    m->reflect_dir = p->dir;   // ftColl_80077464: xC68
    if (p->keep_owner) {
        m->flags |= MIT_REFLECT_KEEP;
        e->art.outcome &= ~(u32)SM_AOUT_KEEP_OWNER;   // Melee's handover reads xDCC_b1, not the reflector's
    }
}

static void art_clank(World *w, Entity *e, u32 hb, Entity *other, u32 ohb)
{
    (void)w, (void)hb;
    MeleeItem *m = IT(e);
    f32 d = other->hit.hb[ohb % SM_HITBOXES].damage;
    s32 dmg = d != 0.0F ? ((s32)d ? (s32)d : 1) : 0;   // ftColl_80077970: xC48 = the other's damage
    if (dmg > m->clank_dmg) m->clank_dmg = dmg;
}

const ArticleRules kMeleeArticleRules = { .destroy = melee_item_destroy, .reflect = art_reflect, .clank = art_clank };

// --- trace export (probes/TRACE.md §2.2) --------------------------------------------------------

static void f3(FILE *o, Vec3 v) { fprintf(o, "[%.9g,%.9g,%.9g]", v.x, v.y, v.z); }

static int by_serial(const void *a, const void *b)
{
    u32 x = *(const u32 *)a >> 8, y = *(const u32 *)b >> 8;
    return x < y ? -1 : x > y;
}

void melee_trace_items(const World *w, FILE *o)
{
    u32 order[SM_MAX_ENTITIES];
    u32 n = 0;
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_ARTICLE && w->entities[i].game == SM_GAME_MELEE)
            order[n++] = (w->entities[i].art.id << 8) | (u32)i;
    qsort(order, n, sizeof order[0], by_serial);
    fputs(",\"items\":[", o);
    for (u32 k = 0; k < n; k++) {
        const Entity *e = &w->entities[order[k] & 0xFF];
        const MeleeItem *m = melee_citem(e);
        const MeleeItemDef *def = melee_specials_item(e->art.kind);
        const Entity *oe = melee_item_owner((World *)w, e);   // world_entity only reads
        s32 owner = oe ? oe->fighter.port : -1;
        fprintf(o, "%s{\"id\":%u,\"kind\":%d,\"kind_name\":\"%s\",\"owner\":%d,\"state\":%d,\"anim_frame\":%.9g,\"pos\":",
                k ? "," : "", e->art.id, e->art.kind, def ? def->name : "", owner, m->msid, m->anim_frame);
        f3(o, e->posture.pos);
        fputs(",\"vel\":", o);
        f3(o, e->kin.ch[KIN_SELF]);
        fprintf(o, ",\"facing\":%.9g,\"ground\":%s,\"lifetime\":%.9g,\"hitlag\":%.9g,\"hitboxes\":[", m->facing,
                e->situation == SM_GROUND ? "true" : "false", e->art.life, e->art.hitlag);
        bool first = true;
        for (int i = 0; i < 4; i++) {
            const Hitbox *hb = &e->hit.hb[i];
            if (hb->state == SM_HB_OFF) continue;
            melee_trace_hitbox(w, o, hb, i, first);
            first = false;
        }
        fprintf(o, "],\"x\":{\"melee\":{\"damage_dealt\":%d,\"damage_taken\":%d}}}", m->dmg_dealt, m->dmg_taken);
    }
    fputc(']', o);
    (void)fbits;
}

void melee_item_set_hitbox_damage(World *w, Entity *it, Hitbox *hb, u32 dmg) { set_damage(w, it, hb, dmg); }

void melee_item_scale_damage(World *w, Entity *it, f32 mul)
{
    for (int i = 0; i < 4; i++) {
        Hitbox *hb = &it->hit.hb[i];
        if (hb->state != SM_HB_OFF) set_damage(w, it, hb, (u32)(hb->damage * mul));
    }
}
