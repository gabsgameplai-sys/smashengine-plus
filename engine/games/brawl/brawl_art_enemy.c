// brawl_art_enemy.c — the Subspace Emissary's enemies as Brawl articles (BRAWL_ARTC_ENEMY; research/brawl/subspace.md §5, claims brawl.enemy.*).
//
// An enemy is an SM_KIND_ARTICLE entity of the Brawl module with no owner (credit -1) whose game_ext is a BrawlArtExt carrying the enemy's sim core
// (BrawlEnemy, brawl_enemy.h: POD, f32, its own LCG stream, so a snapshot of the World holds all of it). Its rules and data are Brawl's wherever it stands:
//   - it hits a fighter of any game as every Brawl article does: its hitboxes are Hitboxes on the entity (placed here from the script's 06 19 blows), a
//     Brawl fighter meets them in art_vs_fighter (brawl_article.c), another game's through brawl_art_xg_out / brawl_art_xg_back (the victim's game applies
//     its own knockback to the XHit, research/crossgame.md §2);
//   - it is hit by fighters of any game through a hittable piece (SM_PIECEF_HITTABLE | SM_PIECEF_NOTOP, sm_piece.h) that follows it: pieces_detect tests
//     every live entity's hitboxes against it, and PieceRules.hit below turns the contact (PieceHit: the attacker's damage and knockback fields) into the
//     enemy's own hit with the fighters' Brawl formula and the enemy's weight (brawl_enemy_take_hit).
// Phases: everything runs in Act (the scripted machine of brawl_enemy_psa.c, its physics against the stage's floors, the hitboxes, the piece); Move, Collide and
// Place do nothing for it. Its sounds and effects are its scripts' (0A xx raw events, 11 xx brawl_gfx_event), its hits' (the attacker's hit sound and spark).
// The enemy data (BrawlEnemyData) is in the match's data arena (BRAWL_WORD_ENEMY), built from the user's files when the match has enemies.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_article_int.h"
#include "brawl_damage.h"
#include "brawl_ground.h"
#include "brawl_hitfx.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_sound.h"
#include "sm_player.h"
#include "sm_start.h"
#include "sm_devenv.h"

#define ENEMY_BOX_W 9.0F    // the hittable piece's size: the Primid's five hurt capsules (HitDataSet: radius 3.1 body, 1.3 arms, 1.7 legs) as one box (inferred)
#define ENEMY_BOX_H 15.0F
#define ENEMY_PIECE_KIND 0x50

bool brawl_enemy_code(u8 code) { return code == BRAWL_ARTC_ENEMY; }

static const BrawlEnemySet *enemy_set(const World *w)
{
    if (!w || !world_assets(w)) return NULL;
    DataAddr at = world_assets(w)->game_words[SM_GAME_BRAWL][BRAWL_WORD_ENEMY];
    return at ? (const BrawlEnemySet *)data_ptr(world_data(w, SM_GAME_BRAWL), at) : NULL;
}

const BrawlEnemyData *brawl_enemy_data(const World *w)
{
    const BrawlEnemySet *set = enemy_set(w);
    return set && set->n ? (const BrawlEnemyData *)data_ptr(world_data(w, SM_GAME_BRAWL), set->at[0]) : NULL;
}

const BrawlEnemyData *brawl_enemy_data_of(const World *w, s32 kind)
{
    const BrawlEnemySet *set = enemy_set(w);
    for (u32 i = 0; set && i < set->n && i < BEN_KINDS; i++)
        if (set->kind[i] == kind) return (const BrawlEnemyData *)data_ptr(world_data(w, SM_GAME_BRAWL), set->at[i]);
    return NULL;
}

const BrawlEnemyData *brawl_enemy_edata(const World *w, const Entity *a) { return brawl_enemy_data_of(w, brawl_cart(a)->en_kind); }

// The motion path's place at frame f (0 <= f < npath; linear between the frames, the last frame of a looped path running on to the first). The debug spawn's path_mode
// (no level around it): bit 0 keeps the course's horizontal part only, bit 1 mirrors it.
static void path_at(const BrawlEnemyData *d, u8 mode, f32 f, f32 *x, f32 *y)
{
    s32 i = (s32)f;
    if (i < 0) i = 0;
    if (i > (s32)d->npath - 1) i = (s32)d->npath - 1;
    s32 j = i + 1 < (s32)d->npath ? i + 1 : (d->path_loop ? 0 : i);
    f32 u = f - (f32)i;
    if (u < 0.0F) u = 0.0F;
    *x = d->path[i][0] + (d->path[j][0] - d->path[i][0]) * u;
    *y = d->path[i][1] + (d->path[j][1] - d->path[i][1]) * u;
    if (mode & 1) *y = 0.0F;
    if (mode & 2) *x = -*x;
}

// The kinds whose flight ends where it meets the stage (their scripts' requirement 0x2714 is a crash, not a landing): the Killer, the Floow. Their move is swept
// against the stage's lines (floors, walls, ceilings) and stops there; `touch` and its normal tell the scripts (IC-Basic 1027, switches 1042..1053)
static bool enemy_crashes(const BrawlEnemyData *d) { return d->kind == 13 || d->kind == 21; }

// A direction word that names a node axis (35782..35787: m41:1ec18)
static bool node_dir(f32 ang) { return ang > 35781.5F && ang < 35787.5F; }

// ref: m41:1d1f8 (types 2..7: m41:1e768, a turn of the model by the speed, degrees a frame; type 20: the direction of energy en_of turned by it, m41:16094) and m41:1dc70
// (the speed with its acceleration, held to its limits). PB-B-SSE10; claim brawl.enemy.rotation
static void enemy_turns(BrawlEnemy *e)
{
    for (u32 s = 2; s < 8; s++) {
        u8 t = e->en_type[s];
        if (!((e->en_on >> s) & 1) || ((e->en_hold >> s) & 1) || !((t >= 2 && t <= 7) || t == 20)) continue;
        e->en_sp[s] += e->en_acc[s];
        if (e->en_sp[s] < e->en_lo[s]) e->en_sp[s] = e->en_lo[s];
        if (e->en_sp[s] > e->en_hi[s]) e->en_sp[s] = e->en_hi[s];
        f32 sp = e->en_sp[s];
        if (t == 20) {   // the other energy's direction, degrees, kept in 0..360 (m41:1d1f8 case 20)
            s32 o = e->en_of[s];
            if (o < 2 || o > 7 || node_dir(e->en_ang[o]) || e->en_ang[o] == BEN_ANG_GRAVITY) continue;
            f32 v = e->en_ang[o] + sp;
            while (v >= 360.0F) v -= 360.0F;
            while (v < 0.0F) v += 360.0F;
            e->en_ang[o] = v;
            continue;
        }
        // the world's z / x / y (types 2 / 3 / 4) turn against the facing (m41:1e768: x -1 when RotYLr is 90, facing right); the model's own x / y / z (5 / 6 / 7) as they are
        if (t <= 4) brawl_enemy_rotate(e, t == 2 ? 2 : t == 3 ? 0 : 1, e->facing_right ? -sp : sp, true);
        else brawl_enemy_rotate(e, t == 5 ? 0 : t == 6 ? 1 : 2, sp, false);
    }
}

static f32 floor_at(World *w, f32 x, f32 y, bool *found)
{
    f32 dist;
    s32 line = env_floor_below(w, (Vec2){ x, y }, &dist);
    *found = line >= 0;
    return line >= 0 ? y + dist : -3.0e38F;
}

// The hitboxes of this frame as Hitboxes of the entity: a blow appears (FIRST) on the frame its script puts it up, is swept from then, and goes on the frame
// the script ends it. Slot = the script's hitbox id; its group the 06 19's second argument, so one hit per victim per group: the game's recording of Tabuu's SparkBit
// (claim brawl.enemy.hit-groups) has Sonic take a bracelet (group 0, 20%) and the body (group 1, 24%) on one frame, 44% in all.
static void place_hitboxes(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlEnemyData *d = brawl_enemy_edata(w, a);
    BrawlEnemyHitbox hb[BEN_MAX_HB];
    const f32 (*lt)[3] = d && d->ltrk_at ? (const f32 (*)[3])data_ptr(world_data(w, SM_GAME_BRAWL), d->ltrk_at) : NULL;
    u32 n = d ? brawl_enemy_hitboxes(&x->en, d, lt, hb, BEN_MAX_HB) : 0;
    bool on[SM_HITBOXES] = { false };
    for (u32 i = 0; i < n; i++) {
        s32 id = hb[i].id;
        if (id < 0 || id >= SM_HITBOXES) continue;
        Hitbox *h = &a->hit.hb[id];
        Vec3 p = v3(hb[i].x, hb[i].y, a->posture.pos.z);
        if (h->state == SM_HB_OFF) {
            brawl_art_hitbox(w, a, (u32)id, hb[i].damage, hb[i].angle, hb[i].kbg, hb[i].bkb, hb[i].wkb, hb[i].radius, v3(0.0F, 0.0F, 0.0F), SM_HBF_GROUND | SM_HBF_AIR,
                             (1u << 22) | (hb[i].flags & 0x3EC0u), 0);   // (special flags bit 22: a shield stops it; bits 6-7 / 9-13 the hit sound, brawl_sound_hit)
            if (hb[i].group) hitbox_activate(&a->hit, (u32)id, hb[i].group);   // (brawl_art_hitbox activates it in group 0)
            // (a blow's rehit rate: a kind with posed parts, Tabuu, whose MachineGun, spark and teleport strike hit again at it; the other kinds' blows hit once, as before.
            // His GigantAttack beams, lines, carry 15 but hit once: the game's trace of level 420101 has Sonic take one 25% hit from them, where a rehit had our fighter,
            // launched slowly up through the sweeping beams, hit four times; inferred, claim brawl.tabuu.giant-beams)
            h->rehit = brawl_enemy_hurt_posed(d->kind) && !(hb[i].line & 2) ? hb[i].rehit : 0;
            h->shield_damage = hb[i].shield;
            h->pos = h->pos_prev = p;
            h->state = SM_HB_FIRST;
        } else {
            h->pos_prev = h->pos;
            h->pos = p;
            h->state = SM_HB_SWEPT;
            // (the id put up again with other values while it was up -- Tabuu's boomerang on its way back, 20 + 1.5 D at angle 145 -- hits with those; its records stay)
            h->damage = hb[i].damage, h->angle = hb[i].angle, h->kbg = hb[i].kbg, h->bkb = hb[i].bkb, h->wkb = hb[i].wkb, h->radius = hb[i].radius;
            h->shield_damage = hb[i].shield;
        }
        if (hb[i].line) {   // a line (Tabuu's beams): from the bone to the offset's end on every frame, its first too (claim brawl.tabuu.giant-beams)
            h->pos_prev = v3(hb[i].x0, hb[i].y0, a->posture.pos.z);
            h->state = SM_HB_SWEPT;
        }
        on[id] = true;
    }
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if (!on[i] && a->hit.hb[i].state != SM_HB_OFF) a->hit.hb[i].state = SM_HB_OFF;
}

// Spawn: an enemy of `kind` (23 the Primid) standing at (x, y) in Brawl units. NULL without the match's enemy data or a free entity slot.
Entity *brawl_enemy_make(World *w, s32 kind, f32 px, f32 py, bool facing_right, u32 index)
{
    const BrawlEnemyData *d = brawl_enemy_data_of(w, kind);
    if (!d) return NULL;   // (a kind the match holds no data for)
    Entity *a = article_spawn(w, &kBrawlGame, NULL, 5000 + kind, 1000u + index, 0);
    if (!a) return NULL;
    BrawlArtExt *x = brawl_art(a);
    memset(x, 0, sizeof *x);
    x->code = BRAWL_ARTC_ENEMY;
    x->en_kind = (u8)kind;
    x->motion = x->status = -1;
    x->pow_mul = x->atk_mul = 1.0F;
    x->visible = 1;
    // its own stream: the match seed and its index, mixed (no World stream is drawn, so a rollback re-draws the same wave)
    u32 seed = w->rules.seed * 2654435761u + (index + 1u) * 40503u + 12345u;
    brawl_enemy_spawn(&x->en, d, px, py, facing_right, seed);
    a->posture.pos = a->posture.pos_prev = v3(px, py, 0.0F);
    a->posture.facing = facing_right ? 1 : -1;
    PieceDesc pd;
    memset(&pd, 0, sizeof pd);
    pd.pos = (Vec2){ px, py };
    pd.size = (Vec2){ ENEMY_BOX_W, ENEMY_BOX_H };
    pd.flags = SM_PIECEF_HITTABLE | SM_PIECEF_NOTOP;
    pd.kind = ENEMY_PIECE_KIND;
    x->en_piece = (s8)piece_spawn(w, entity_index(w, a), SM_GAME_BRAWL, &pd);
    // a kind that starts on its generator's path (the Killer's status 4): with no level around it the debug spawn flies the path's horizontal course, mirrored when the
    // path leads away from the way it faces (toward the fighters)
    if (d->kind == 13 && d->npath >= 2) {
        f32 dx = d->path[d->npath - 1][0] - d->path[0][0];
        x->en.path_mode = (u8)(1u | ((dx >= 0.0F) != facing_right ? 2u : 0u));
    }
    return a;
}

// A flier made to fly its motion path (the Paratroopa's status 5; the Jyakeel always does): research/brawl/subspace.md section 16.
Entity *brawl_enemy_make_on_path(World *w, s32 kind, f32 px, f32 py, bool facing_right, u32 index)
{
    Entity *a = brawl_enemy_make(w, kind, px, py, facing_right, index);
    if (a) brawl_art(a)->en.on_path = 1;
    return a;
}

Entity *brawl_enemy_copy(World *w, Entity *maker, f32 x, f32 y, s32 st)
{
    s32 mi = entity_index(w, maker);
    BrawlArtExt *mx = brawl_art(maker);
    u8 kind = mx->en_kind;
    bool right = mx->en.facing_right != 0;
    u8 gen = mx->en.gen, diff = mx->en.difficulty, tier = mx->en.tier;
    Entity *c = brawl_enemy_make(w, kind, x, y, right, 3000u + (u32)w->tick * 8u + (u32)mi);
    if (!c) return NULL;
    BrawlEnemy *ce = &brawl_art(c)->en;
    const BrawlEnemyData *d = brawl_enemy_edata(w, c);
    if (d) brawl_enemy_set_level(ce, d, diff, tier);
    ce->parent = (s16)mi;
    ce->gen = (u8)(gen + 1);
    ce->sx = x, ce->sy = y;
    ce->attached = 1;
    ce->birth_st = (u8)st;
    brawl_art(&w->entities[mi])->en.nchild++;
    if (st >= 0) brawl_enemy_change_status(w, c, st);
    return c;
}

// The hurt parts posed (claim brawl.enemy.hurt-parts; a kind with posed parts: brawl_enemy_hurt_posed, Tabuu): the subaction's samples at the motion's frame (linear
// between two samples), forward along the way it faces, into the entity's hurtboxes (world ends wa / wb, as a Brawl fighter's Place leaves them: the debug layer
// draws them, and only the piece's reach below tests them: no hit path reads an article's hurtboxes). lo / hi: their bounding box. false: none posed (the fitted box).
static bool place_hurt(World *w, Entity *a, const BrawlEnemyData *d, Vec2 *lo, Vec2 *hi)
{
    const BrawlEnemy *e = &brawl_cart(a)->en;
    Hits *h = &a->hit;
    h->body.nhurt = 0;
    if (!d->hurt_at || !d->nhurt || e->sub < 0 || (u32)e->sub >= d->nsub || (u32)e->sub >= BEN_MAX_SUB || !d->hurt_nsmp[e->sub]) return false;
    const BrawlEnemyHurtPose *P = (const BrawlEnemyHurtPose *)data_ptr(world_data(w, SM_GAME_BRAWL), d->hurt_at);
    if (!P) return false;
    s32 ns = d->hurt_nsmp[e->sub];
    f32 q = (e->frame > 0.0F ? e->frame : 0.0F) * (1.0F / (f32)BEN_HURT_STEP);
    s32 k0 = (s32)q;
    f32 t = q - (f32)k0;
    if (k0 >= ns - 1) k0 = ns - 1, t = 0.0F;
    s32 k1 = k0 + 1 < ns ? k0 + 1 : k0;
    const BrawlEnemyHurtPose *p0 = &P[d->hurt_sub[e->sub] + (u32)k0 * d->nhurt], *p1 = &P[d->hurt_sub[e->sub] + (u32)k1 * d->nhurt];
    f32 side = e->facing_right ? 1.0F : -1.0F;
    u32 n = d->nhurt < SM_HURTBOXES ? d->nhurt : SM_HURTBOXES;
    bool any = false;
    for (u32 j = 0; j < n; j++) {
        Hurtbox *hu = &h->hurt[j];
        f32 ax = ((f32)p0[j].a[0] + ((f32)p1[j].a[0] - (f32)p0[j].a[0]) * t) * (1.0F / 16.0F);
        f32 ay = ((f32)p0[j].a[1] + ((f32)p1[j].a[1] - (f32)p0[j].a[1]) * t) * (1.0F / 16.0F);
        f32 bx = ((f32)p0[j].b[0] + ((f32)p1[j].b[0] - (f32)p0[j].b[0]) * t) * (1.0F / 16.0F);
        f32 by = ((f32)p0[j].b[1] + ((f32)p1[j].b[1] - (f32)p0[j].b[1]) * t) * (1.0F / 16.0F);
        f32 r = ((f32)p0[j].r + ((f32)p1[j].r - (f32)p0[j].r) * t) * (1.0F / 256.0F);
        u8 keep = h->hurt[j].state;   // (its state is the scripts': 06 07, a status change; brawl_enemy_psa.c)
        memset(hu, 0, sizeof *hu);
        hu->shape = SM_SHAPE_CAPSULE;
        hu->bone = d->hurt[j].bone;
        hu->radius = r;
        hu->state = !(r > 0.0F) ? SM_HURT_NONE : keep == SM_HURT_INVINCIBLE || keep == SM_HURT_INTANGIBLE ? keep : SM_HURT_NORMAL;
        hu->wa = v3(e->x + side * ax, e->y + ay, 0.0F);
        hu->wb = v3(e->x + side * bx, e->y + by, 0.0F);
        hu->a = hu->wa, hu->b = hu->wb, hu->pos = hu->wa;
        if (!(r > 0.0F)) continue;
        f32 l = (hu->wa.x < hu->wb.x ? hu->wa.x : hu->wb.x) - r, rr = (hu->wa.x > hu->wb.x ? hu->wa.x : hu->wb.x) + r;
        f32 b = (hu->wa.y < hu->wb.y ? hu->wa.y : hu->wb.y) - r, tp = (hu->wa.y > hu->wb.y ? hu->wa.y : hu->wb.y) + r;
        if (!any) lo->x = l, lo->y = b, hi->x = rr, hi->y = tp, any = true;
        else {
            if (l < lo->x) lo->x = l;
            if (b < lo->y) lo->y = b;
            if (rr > hi->x) hi->x = rr;
            if (tp > hi->y) hi->y = tp;
        }
    }
    h->body.nhurt = (u8)n;
    return any;
}

// ref: StageObject::processUpdate / processMapCorrection / processFixPosition, as the enemy's one step: its floor, the floor ahead and its target slots, the scripted
// machine's update (brawl_enemy_psa.c: AI, status, motion and their threads), then the motion's travel, gravity, the stage, the blast zone, its hitboxes and piece
static const f32 kGravity = 0.1F;   // inferred (the kinetic module's gravity energy is not run: claim brawl.enemy.primid-constants)
static const f32 kFall = 1.8F;      // inferred

// ref: m41:237a8 (and m41:2a21c's bits 1 / 2 / 4 / 8): target slot 0 is ftManager entry 0's fighter, 1 its sub fighter (the Ice Climbers' Nana), 2 entry 1's fighter,
// 3 its sub fighter. The entries are the players in play in port order (the adventure's two players; any game's first two), so a second player is slot 2, never 1: the
// slot weights of IC 43032 (25 10 20 8 for the Primid) give it 20, not the partner's 10. -1: a fighter no slot names (a third player, a dormant body)
static s32 enemy_slot_of(const World *w, const Entity *f)
{
    if (f->kind != SM_KIND_FIGHTER || !entity_live(f) || f->fighter.port < 0) return -1;
    s32 entry = 0;
    for (s32 port = 0; port < f->fighter.port; port++) {
        bool here = false;
        for (s32 j = 0; j < w->nentities && !here; j++)
            here = w->entities[j].kind == SM_KIND_FIGHTER && entity_live(&w->entities[j]) && w->entities[j].fighter.port == port;
        entry += here;
    }
    if (entry > 1) return -1;
    if (f->fighter.role == SM_BODY_PARTNER) return 2 * entry + 1;
    return player_is_active(w, f) ? 2 * entry : -1;
}

// The target slots (m41:237a8, m41:23a0c): 0..3 as enemy_slot_of (in Brawl units), 4 the enemy itself
static void enemy_slots(const World *w, const Entity *a, BrawlEnemy *e)
{
    e->slot_ok = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *f = &w->entities[i];
        s32 s = enemy_slot_of(w, f);
        if (s < 0 || ((e->slot_ok >> s) & 1)) continue;
        f32 k = xg_unit_ratio(w, f, a);
        e->slot_pos[s][0] = f->posture.pos.x * k, e->slot_pos[s][1] = f->posture.pos.y * k;
        e->slot_ok |= (u8)(1u << s);
    }
    e->slot_pos[4][0] = e->x, e->slot_pos[4][1] = e->y;
    e->slot_ok |= 1u << 4;
}

// The bound's condition (m41:164ec on a flat floor): in a reaction, falling, the speed's direction against the floor's normal (up) under -0.08.
static bool enemy_bounds(const BrawlEnemy *e)
{
    f32 sp2 = e->vx * e->vx + e->vy * e->vy;
    return (e->la_b & (1u << 4)) && e->vy < 0.0F && sp2 > 1e-10F && e->vy * e->vy > 0.0064F * sp2;
}

static void bullet_hits(World *w, Entity *a);
void brawl_enemy_act(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    BrawlEnemy *e = &x->en;
    if (e->wp) {   // a weapon an enemy threw
        brawl_ewpn_act(w, a);
        return;
    }
    const BrawlEnemyData *d = brawl_enemy_edata(w, a);
    if (!d) return;
    const Stage *st = world_stage(w);
    if (sm_counting_down(w)) {   // the match's countdown: it stands where it was made (its piece is already there)
        for (u32 i = 0; i < SM_HITBOXES; i++) a->hit.hb[i].state = SM_HB_OFF;
        return;
    }
    if (!e->alive) {   // defeated: gone from the stage, back at its spawn point after BEN_RESPAWN frames (the debug spawn's own rule; a boss stays defeated)
        if (e->gone < 0x7FFF) e->gone++;
        if (e->gone >= BEN_RESPAWN && !brawl_enemy_is_boss(d->kind)) {
            u32 seed = e->rng;
            u8 op = e->on_path;
            brawl_enemy_spawn(e, d, e->sx, e->sy, e->facing_right != 0, seed);
            e->on_path = op;
            memset(a->scripts, 0, sizeof a->scripts);
            a->posture.pos = a->posture.pos_prev = v3(e->x, e->y, 0.0F);
            a->posture.facing = e->facing_right ? 1 : -1;
        }
        for (u32 i = 0; i < SM_HITBOXES; i++) a->hit.hb[i].state = SM_HB_OFF;
        x->visible = e->alive;
        if (x->en_piece >= 0) piece_set_flags(w, x->en_piece, e->alive ? SM_PIECEF_HITTABLE | SM_PIECEF_NOTOP : SM_PIECEF_NOTOP);
        if (!e->alive) return;
    }
    a->posture.pos_prev = a->posture.pos;
    // a copy not yet born rides inside its maker (m41:b1e8's link; inferred: not drawn, not hit) until its scripts leave the status it was made in
    if (e->attached) {
        if (e->status != (s16)e->birth_st && e->status >= 0) e->attached = 0;
        else if (e->parent >= 0 && e->parent < w->nentities && brawl_is_article(&w->entities[e->parent]) && brawl_cart(&w->entities[e->parent])->code == BRAWL_ARTC_ENEMY) {
            const BrawlEnemy *pe = &brawl_cart(&w->entities[e->parent])->en;
            e->x = pe->x, e->y = pe->y, e->facing_right = pe->facing_right;
        }
    }
    bool found, ahead;
    f32 floor_y = floor_at(w, e->x, e->y + 3.0F, &found);
    // standing, it keeps to a sloped or moving floor
    // (a push that carries it upward -- a jump's energy 3 at an angle above the floor -- leaves the floor at once)
    bool lifting = false;
    bool directed = false;   // (some energy carries it along: a flier, a jump)
    bool pathing = false;    // (an energy rides the motion path)
    const bool crash = enemy_crashes(d);
    for (u32 s = 3; s < 8; s++) {
        if (!((e->en_on >> s) & 1) || e->en_ang[s] == BEN_ANG_GRAVITY) continue;
        if ((e->en_hold >> s) & 1) continue;
        if ((e->en_type[s] >= 2 && e->en_type[s] <= 7) || e->en_type[s] == 20) continue;   // (a turn moves nothing)
        directed = true;
        if ((e->en_path >> s) & 1) {   // a flier on its motion path: off the floor
            pathing = true;
            continue;
        }
        if (node_dir(e->en_ang[s])) {   // along a node axis (the Killer's heading): off the floor
            f32 ax[3];
            brawl_enemy_axis(e, (s32)(e->en_ang[s] + 0.5F), ax);
            lifting = lifting || crash || (e->en_sp[s] > 0.0F && ax[1] > 0.0F);
            continue;
        }
        // (the speed it will move by: with its acceleration, held to its floor and ceiling -- the Primid's jump, status 22, record 24 keeps a speed of 0 and is held to
        // its floor of 3)
        f32 v = e->en_sp[s] + e->en_acc[s];
        v = v < e->en_lo[s] ? e->en_lo[s] : v > e->en_hi[s] ? e->en_hi[s] : v;
        lifting = lifting || (v > 0.0F && e->en_ang[s] > 1.0F && e->en_ang[s] < 179.0F);
    }
    if (crash && directed) lifting = true;   // (a crasher in flight never stands on a floor: it meets it)
    // A bound (ref: m41:164ec, requirement 10004 = 0x2714): it meets the floor moving into it (the speed's direction against the floor's normal under -0.08) while in a
    // reaction (LA-Bit 4). On that frame its situation is still the air's for its scripts: the damage statuses ask "in the air and touching" for their bound sound
    // (8832; the bullet status's 8829) and the down status. Met here (a fall that reaches the floor's snap) or by the step's own landing below (`bound` 1 from there).
    bool snap = found && !lifting && !pathing && e->vy <= 0.0F && e->y - floor_y < 2.5F && floor_y - e->y < 2.5F;
    if (snap && !e->ground && !e->bound && enemy_bounds(e)) e->bound = 1;
    const bool bounce = e->bound == 1;
    e->ground = snap && !bounce;
    if (e->ground) e->y = floor_y;
    // the floor's edge: no floor within a step under the next stride (requirement 0x16, Ground.isCliffOver)
    f32 side = e->facing_right ? 1.0F : -1.0F;
    f32 fy = floor_at(w, e->x + side * 7.0F, e->y + 3.0F, &ahead);
    e->edge = (!ahead || fy < floor_y - 6.0F) ? 1 : 0;
    enemy_slots(w, a, e);
    const f32 px0 = e->x, py0 = e->y;
    brawl_enemy_psa_update(w, a);
    // a script that put it elsewhere (65 1E's point) has the floor under its new place (Tabuu's GigantMove starts at (-580, -315), under no floor: it stays there,
    // the game's trace; claim brawl.tabuu.giant-move)
    if (e->x != px0 || e->y != py0) floor_y = floor_at(w, e->x, e->y + 3.0F, &found), e->ground = found && e->y <= floor_y + 0.01F && e->y >= floor_y - 0.01F;
    e->bound = bounce ? 2 : 0;   // (its scripts have read it; 2: not again on the landing that follows at once)
    // the gravity energy (direction 35790), as the scripts left it (a status entered this update falls by its own from its first step: the Goomba's hop, claims
    // brawl.enemy.hop, brawl.enemy.travel-gravity)
    s32 grav = -1;
    for (u32 s = 3; s < 8; s++)
        if (((e->en_on >> s) & 1) && !((e->en_hold >> s) & 1) && e->en_ang[s] == BEN_ANG_GRAVITY) grav = (s32)s;
    if (e->alive && e->hitlag <= 0 && e->sub >= 0 && (u32)e->sub < d->nsub) {
        const BrawlEnemySub *s = &d->sub[e->sub];
        side = e->facing_right ? 1.0F : -1.0F;
        // a motion that moves the character (flag 0x04: Walk, RunLoop, Push) carries it by its TransN: its curve between the frames the motion stepped (claim
        // brawl.enemy.transn-curve), or the clip's mean travel a frame for a motion too long to keep
        const f32 wx0 = e->x;   // (before the motion's own travel: the step's travel, IC-Basic 1000 and the speed a 66 0B keeps, counts it as the game's energy 3 does)
        if ((s->flags & 4) && e->state != BEN_DAMAGE && e->state != BEN_FLY) {
            f32 mv = s->move_z;   // (forward positive; a -z travel goes back: pose_blows)
            // (the step the motion took -- a type 1 record's speed, else the 04 07 rate -- along its TransN curve where it was kept, else its mean travel; claim
            // brawl.enemy.transn-curve: the Ticken's Tackle stands through its wind-up and then charges, as the game's trace, level 070001)
            e->x += side * (s->ntn > 1 || s->nltn > 1 ? e->tn_step : mv * e->rate_now);
        }
        bool air = !e->ground;
        if (air || e->vy > 0.0F) {   // its gravity energy's acceleration (the status's kinetic record), else the inferred one
            // (the Primids fall by the inferred gravity without a record; a flier with an energy of its own, or any other kind, only by its gravity energy)
            bool prim = d->kind == 23 || d->kind == 28 || (d->kind >= 31 && d->kind <= 35);
            if (grav >= 0 && e->en_acc[grav] < 0.0F) e->vy += e->en_acc[grav];
            else if (prim) e->vy -= kGravity;
            else if (!directed && (e->state == BEN_DAMAGE || e->state == BEN_FLY)) e->vy -= kGravity;   // (a launch without an energy of its own)
            // the fall's limit is on the whole vertical speed: a push still rising (the hop's energy 5) leaves the gravity's part free under it
            f32 up = 0.0F;
            for (u32 k = 3; k < 8; k++)
                if (((e->en_on >> k) & 1) && !((e->en_hold >> k) & 1) && !((e->en_path >> k) & 1) && e->en_type[k] <= 1 && e->en_ang[k] >= 0.0F && e->en_ang[k] < 360.0F) {
                    f32 sn, cs;
                    brawl_sincos_rad(e->en_ang[k] * 0.017453292F, &sn, &cs);
                    if (sn > 0.0F) up += sn * e->en_sp[k];
                }
            if (e->vy < -kFall - up) e->vy = -kFall - up;
        }
        const f32 mx0 = e->x, my0 = e->y;   // (the step's start: its travel, the sweep of a crasher)
        e->touch = 0;
        enemy_turns(e);   // the turning energies first: the speeds along a node axis take the new heading
        // the jostle's push the last pass left (brawl_jostle.c; the jostle energy, soKineticEnergyJostle, along x: a fighter's 8 against the enemy's 7 moves only the
        // enemy, 0.1 a frame; claim brawl.enemy.jostle)
        e->x += x->j_disp;
        e->x += e->vx;
        e->y += e->vy;
        // the directed energies (3..7): the speed with its acceleration, held to its floor and ceiling, along its direction turned by the facing (a travel energy, 35789,
        // is one of them: its direction the travel's when its record was set, its acceleration a brake to its floor; the gravity, 35790, acts above through vy)
        for (u32 s = 3; s < 8; s++) {
            if (!((e->en_on >> s) & 1) || ((e->en_hold >> s) & 1)) continue;
            if (e->en_ang[s] == BEN_ANG_GRAVITY) continue;
            if ((e->en_type[s] >= 2 && e->en_type[s] <= 7) || e->en_type[s] == 20) continue;   // (turns: enemy_turns)
            e->en_sp[s] += e->en_acc[s];
            if (e->en_sp[s] < e->en_lo[s]) e->en_sp[s] = e->en_lo[s];
            if (e->en_sp[s] > e->en_hi[s]) e->en_sp[s] = e->en_hi[s];
            if ((e->en_path >> s) & 1) {
                // ref: m41:1dc70 (type 21 / 22: [energy+0x78] += the speed each update; the position is the path's, grGimmickMotionPath::setFrame / getTRS): the speed is in
                // path frames a tick. A looped path wraps at its frame count, a path played once stops at its end (the energy is over)
                f32 old = e->pframe, nf = (f32)d->npath;
                e->pframe += e->en_sp[s];
                if (d->path_loop) {
                    while (e->pframe >= nf) e->pframe -= nf;
                    while (e->pframe < 0.0F) e->pframe += nf;
                } else if (e->pframe >= nf - 1.0F) {
                    e->pframe = nf - 1.0F;
                    e->en_on &= (u8)~(1u << s);
                } else if (e->pframe < 0.0F) e->pframe = 0.0F;
                f32 x0, y0, x1, y1;
                path_at(d, e->path_mode, old, &x0, &y0);
                path_at(d, e->path_mode, e->pframe, &x1, &y1);
                e->x += x1 - x0;
                e->y += y1 - y0;
                // ref: m41:1d1f8 type 22 (m41:1cfc8): the model turns along the path's travel, by up to the record's word 9 x the speed degrees a frame (the Killer's 90 x 0.7)
                if (e->en_type[s] == 22 && (x1 != x0 || y1 != y0)) {
                    f32 hx[3];
                    brawl_enemy_axis(e, 35785, hx);
                    s32 rk = e->en_rec[s][0] - 14;
                    f32 lim = rk >= 0 && rk < (s32)d->nkin ? d->kin[rk][9] * (e->en_sp[s] < 0.0F ? -e->en_sp[s] : e->en_sp[s]) : 90.0F;
                    f32 dd = (brawl_atan2_rad(y1 - y0, x1 - x0) - brawl_atan2_rad(hx[1], hx[0])) * 57.29578F;
                    while (dd > 180.0F) dd -= 360.0F;
                    while (dd < -180.0F) dd += 360.0F;
                    dd = dd > lim ? lim : dd < -lim ? -lim : dd;
                    if (dd > 0.001F || dd < -0.001F) brawl_enemy_rotate(e, 2, dd, true);
                }
                continue;
            }
            if (node_dir(e->en_ang[s])) {   // along a node axis of the turned model (m41:1ec18: the Killer's +z, its heading)
                f32 ax[3];
                brawl_enemy_axis(e, (s32)(e->en_ang[s] + 0.5F), ax);
                f32 n = sm_sqrtf(ax[0] * ax[0] + ax[1] * ax[1]);
                if (n > 1e-6F) e->x += ax[0] / n * e->en_sp[s], e->y += ax[1] / n * e->en_sp[s];
                continue;
            }
            // ref: m41:1dc70 / 1c110: an energy whose speed reaches its limit (the ceiling for a rising speed, the floor for a falling one) ends and gives no more. Run for the
            // vertical swings (the Paratroopa's bob: speed +-1, acceleration +-0.0436, the other end open); the walks' and runs' own limits keep their speed (inferred)
            bool at_limit = e->en_ang[s] == 90.0F && ((e->en_acc[s] > 0.0F && e->en_sp[s] >= e->en_hi[s]) || (e->en_acc[s] < 0.0F && e->en_sp[s] <= e->en_lo[s]));
            if (at_limit) {
                e->en_on &= (u8)~(1u << s);
                continue;
            }
            f32 sn, cs;
            brawl_sincos_rad(e->en_ang[s] * 0.017453292F, &sn, &cs);
            e->x += side * cs * e->en_sp[s];
            if (!e->ground || sn > 0.0F) e->y += sn * e->en_sp[s];
        }
        // a crasher in flight: its body's centre swept from where the step began against the stage's lines; the first it crosses stops it there and is what it touched
        // (Ground.isTouch / getTouchNormal for its scripts: the Killer explodes on a steep meeting, glances off a shallow one). Not on a path (its level's course)
        if (crash && directed && !pathing) {
            const f32 cy = 7.5F;
            Vec2 a0 = { mx0, my0 + cy }, b0 = { e->x, e->y + cy }, at = b0, best = b0;
            s32 bl = -1;
            u8 bk = 0;
            f32 bd = 3.0e38F;
            static const u8 kKinds[4] = { SM_LINE_FLOOR, SM_LINE_CEIL, SM_LINE_RWALL, SM_LINE_LWALL };
            for (u32 k = 0; k < 4; k++) {
                s32 line;
                if (!env_line_sweep(w, kKinds[k], a0, b0, &at, &line)) continue;
                f32 dd = (at.x - a0.x) * (at.x - a0.x) + (at.y - a0.y) * (at.y - a0.y);
                if (dd < bd) bd = dd, best = at, bl = line, bk = kKinds[k];
            }
            if (bl >= 0) {
                f32 dist;
                Vec2 nrm = { 0.0F, 1.0F };
                if (!env_line_project(w, bl, best, &dist, &nrm))
                    nrm = bk == SM_LINE_FLOOR ? (Vec2){ 0.0F, 1.0F } : bk == SM_LINE_CEIL ? (Vec2){ 0.0F, -1.0F } : bk == SM_LINE_RWALL ? (Vec2){ -1.0F, 0.0F } : (Vec2){ 1.0F, 0.0F };
                e->touch = bk == SM_LINE_FLOOR ? 1 : bk == SM_LINE_CEIL ? 4 : 2;
                e->tv[0] = b0.x - a0.x, e->tv[1] = b0.y - a0.y;
                e->touch_n[0] = nrm.x, e->touch_n[1] = nrm.y;
                e->x = best.x + nrm.x * 0.5F, e->y = best.y + nrm.y * 0.5F - cy;
            }
        }
        if (!e->touch) e->tv[0] = e->x - wx0, e->tv[1] = e->y - my0;   // (its travel this step: a crasher's as it was meant, before the meeting stopped it)
        // (a boss put under the floor's top by his own script stays there: Tabuu's SparkBit sets him at his target's hip - 14, 4.4 under a standing fighter's feet, and the
        // game's recording keeps him there in the air through the status; claim brawl.tabuu.sparkbit-place)
        const bool sunk = brawl_enemy_is_boss(d->kind) && e->y < floor_y - 2.5F;
        if (found && e->y <= floor_y && e->vy <= 0.0F && !pathing && !(crash && directed) && !sunk) {
            // (the bound above: read by the next update's scripts)
            if (air && !e->bound && enemy_bounds(e)) e->bound = 1;
            if (air) {
                e->vx = 0.0F;   // (a launch ends on the floor)
                // and so does a jump's rising push; a travel energy keeps its part along the floor: the Goomba's hop (its travel at 75 degrees) lands sliding 0.177 a frame
                // backward, which its RunHold's loop brakes (66 0A 3 17, -0.06 a frame to 0) and stops (66 07 -1) on the floor (the game's trace, level 060001; claims
                // brawl.enemy.hop, brawl.enemy.travel-gravity)
                for (u32 k = 3; k < 8; k++) {
                    if (!((e->en_on >> k) & 1) || ((e->en_path >> k) & 1) || e->en_type[k] > 1 || !(e->en_ang[k] >= 0.0F && e->en_ang[k] < 360.0F)) continue;
                    if ((e->en_trv >> k) & 1) {
                        f32 sn, cs;
                        brawl_sincos_rad(e->en_ang[k] * 0.017453292F, &sn, &cs);
                        f32 h = cs * e->en_sp[k];
                        e->en_sp[k] = h < 0.0F ? -h : h;
                        e->en_ang[k] = h < 0.0F ? 180.0F : 0.0F;
                    } else if (e->en_ang[k] > 0.0F && e->en_ang[k] < 180.0F) e->en_on &= (u8)~(1u << k);
                }
            }
            e->y = floor_y;
            e->vy = 0.0F;
            e->ground = 1;
        }
        if ((e->state == BEN_DAMAGE || e->state == BEN_FLY) && e->ground) {   // sliding on the floor: a brake of 0.08 a frame (inferred: the kinetic records'
            f32 b = 0.08F;                                                    // brakes to rest, IC 44000 records 0 / 2 / 7: -0.08)
            e->vx = e->vx > b ? e->vx - b : e->vx < -b ? e->vx + b : 0.0F;
        } else if (e->state == BEN_DAMAGE || e->state == BEN_FLY) e->vx *= 0.98F;   // the launch's speed decays (the fighters' air friction; inferred)
        else if (e->ground) e->vx = 0.0F;
        // the blast zone: ref m41:5e74 (soGroundUtil::checkDeadArea sets RA-Bit 8 / LA-Bit 2; CommonAICheckAreaOut takes it to the area-out status, 6, whose script
        // plays its sound and ends it with 65 00)
        f32 bl = st ? st->blast.left : -300.0F, br = st ? st->blast.right : 300.0F, bb = st ? st->blast.bottom : -200.0F, bt = st ? st->blast.top : 300.0F;
        // (Tabuu on his own arena, 420101_2, is not held: his points are the game's own and his giant form's lie past the dead area, GigantMove from (-580, -315)
        // to x -444 in the game's trace; claim brawl.tabuu.giant-move)
        bool own = d->kind == BEN_KIND_TABUU && brawl_gr_world_kind(w) == BRAWL_GR_TABUU;
        if (brawl_enemy_is_boss(d->kind)) {   // a boss stays in the arena (a mapped arena has no dead area in reach of his attacks' travel; inferred)
            if (!own) e->x = e->x < bl + 10.0F ? bl + 10.0F : e->x > br - 10.0F ? br - 10.0F : e->x;
            if (!own) e->y = e->y < bb + 10.0F ? bb + 10.0F : e->y > bt - 10.0F ? bt - 10.0F : e->y;
        } else if (e->y < bb || e->y > bt || e->x < bl || e->x > br) {
            e->vx = e->vy = 0.0F;
            s32 area = d->st_area >= 0 ? d->st_area : 6;   // (the status the AreaOut record names)
            if (d->nstatus > (u32)area && d->st_init[area]) brawl_enemy_change_status(w, a, area);
            if (e->alive && sm_dev_env(SM_DEV_ENEMY_LOG)) fprintf(stderr, "enemy %d: blast zone at (%.1f %.1f) tick %u\n", (int)entity_index(w, a), (double)e->x, (double)e->y, (unsigned)w->tick);
            if (e->alive) e->alive = 0, e->state = BEN_DEAD, e->gone = 1;
        }
    }
    a->posture.pos = v3(e->x, e->y, 0.0F);   // (the jostle's depth, BrawlArtExt.j_z, is not applied: its hits are made in the plane)
    a->posture.facing = e->facing_right ? 1 : -1;
    a->kin.ch[0] = v3(e->vx, e->vy, 0.0F);
    x->frame = e->frame;
    x->motion = e->sub;
    x->status = e->status;
    x->visible = e->alive && !e->attached;
    if (!e->alive || e->attached) {
        for (u32 i = 0; i < SM_HITBOXES; i++) a->hit.hb[i].state = SM_HB_OFF;
        a->hit.body.nhurt = 0;
        if (x->en_piece >= 0) piece_set_flags(w, x->en_piece, SM_PIECEF_NOTOP);
        if (e->attached && x->en_piece >= 0) piece_place(w, x->en_piece, SM_GAME_BRAWL, (Vec2){ e->x, e->y });
        return;
    }
    if (x->en_piece >= 0) piece_set_flags(w, x->en_piece, SM_PIECEF_HITTABLE | SM_PIECEF_NOTOP);
    if (e->hitlag <= 0) hitbox_tick_records(&a->hit);   // (the rehit rates count the frames the motion runs: not its hitlag)
    place_hitboxes(w, a);
    bullet_hits(w, a);
    Vec2 lo, hi;
    if (place_hurt(w, a, d, &lo, &hi) && x->en_piece >= 0) {   // (posed hurt parts: the piece is their bounding box, enemy_piece_reach the shape inside it)
        piece_set_size(w, x->en_piece, SM_GAME_BRAWL, (Vec2){ hi.x - lo.x, hi.y - lo.y });
        piece_place(w, x->en_piece, SM_GAME_BRAWL, (Vec2){ 0.5F * (lo.x + hi.x), lo.y });
    } else if (x->en_piece >= 0) {
        piece_place(w, x->en_piece, SM_GAME_BRAWL, (Vec2){ e->x, e->y });
    }
}

// The bullet (PB-B-SSE10; claim brawl.enemy.team-switch): an enemy launched by a kill blow flies as its attacker's team (LA-Bit 1) and hurts the other enemies it meets,
// once each, with the hit that launched it (inferred: the module's bullet attack, 1C 00 IC-Basic 23009, is not read). Its body against theirs: the hittable boxes.
static void bullet_hits(World *w, Entity *a)
{
    BrawlEnemy *e = &brawl_art(a)->en;
    if (!e->team || !(e->la_b & 2u) || !e->alive || e->wp) return;
    s32 me = entity_index(w, a);
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *v = &w->entities[i];
        if (i == me || v->kind != SM_KIND_ARTICLE || v->game != SM_GAME_BRAWL || !entity_live(v) || !brawl_is_article(v) || brawl_cart(v)->code != BRAWL_ARTC_ENEMY) continue;
        BrawlEnemy *ve = &brawl_art(v)->en;
        if (ve->wp || !ve->alive || ve->team || ((e->bul_seen >> (i & 31)) & 1)) continue;
        f32 dx = ve->x - e->x, dy = ve->y - e->y;
        if (dx < -ENEMY_BOX_W || dx > ENEMY_BOX_W || dy < -ENEMY_BOX_H || dy > ENEMY_BOX_H) continue;
        const BrawlEnemyData *vd = brawl_enemy_edata(w, v);
        if (!vd) continue;
        BrawlEnemyHit h;
        memset(&h, 0, sizeof h);
        h.damage = e->bul_dmg, h.kbg = e->bul_kbg, h.bkb = e->bul_bkb, h.angle = e->bul_ang;
        h.dir = dx < 0.0F ? 1.0F : -1.0F;
        h.by_enemy = 1;
        h.hitlag = (s32)(e->bul_dmg * 0.33333334F + 4.0F);
        e->bul_seen |= 1u << (i & 31);
        if (brawl_enemy_take_hit(ve, vd, &h)) {
            v->posture.facing = ve->facing_right ? 1 : -1;
            brawl_sound_hit(w, v, me, (1u << 9) | ((e->bul_dmg >= 12.0F ? 2u : e->bul_dmg >= 6.0F ? 1u : 0u) << 6), e->bul_dmg);
            if (sm_dev_env(SM_DEV_ENEMY_LOG)) fprintf(stderr, "enemy %d: its bullet hits enemy %d (%.1f%%) at tick %u\n", (int)me, (int)i, (double)e->bul_dmg, (unsigned)w->tick);
        }
    }
}

// Resolve / Late: the enemy keeps no outcome of its hitboxes (a blow that connected is recorded by the hitbox's own group)
void brawl_enemy_resolve(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->en.wp) {   // a weapon: one that hit a fighter ends unless it is the boomerang kind (descriptor flag byte 2); claim brawl.enemy.weapon-hit
        s8 me = (s8)entity_index(w, a);
        const BrawlEnemyData *d = brawl_enemy_edata(w, a);
        for (u32 i = 0; d && i < w->hitlog.n; i++) {
            const HitEvent *h = &w->hitlog.ev[i];
            if (h->kind == SM_HEV_HIT && h->attacker == me && !d->wpn[x->en.wp_desc].flags[2] && x->en.alive && !x->en.wp_burst) {   // (a burst plays out: m41:447a0 set [+0x21b6])
                x->en.alive = 0;
                if (d->wpn[x->en.wp_desc].pack[7]) {   // (ShellHitEtc: a shot whose pack has entry 7; its effects at the place it hit)
                    x->en.alive = 1;
                    brawl_enemy_wpn_proc_end(w, a, &d->wpn[x->en.wp_desc], 2u);
                    x->en.alive = 0;
                }
            }
        }
        a->art.outcome = 0;
        x->hit = 0;
        x->connected = 0;
        x->hl_pend = 0;
        return;
    }
    // its blows that landed this frame: the target slots they hit (requirement 0x2720 asks it of the target: the Kick that follows a Punch; LA-Basic 23 holds them)
    s8 me = (s8)entity_index(w, a);
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *h = &w->hitlog.ev[i];
        if (h->kind != SM_HEV_HIT || h->attacker != me || h->victim < 0 || h->victim >= w->nentities) continue;
        const Entity *v = &w->entities[h->victim];
        if (v->kind != SM_KIND_FIGHTER) continue;
        s32 k = enemy_slot_of(w, v);   // (the slot as enemy_slots numbers it)
        if (k >= 0) x->en.la_i[23] |= 1 << k;
        // a boss's blow that lands stops him for its hitlag, with the blow's multiplier (the game's recording: Tabuu's motion frame holds 3 frames at each MachineGun
        // hit of 5%, x0.5, and 7 at SparkBit's 44%; claim brawl.tabuu.hitlag). The other kinds run on as before (divergence brawl.enemy.attacker-hitlag)
        if (brawl_enemy_hurt_posed(x->en_kind) && h->hitbox >= 0) {
            const BrawlEnemyData *dd = brawl_enemy_edata(w, a);
            const BrawlEnemyHb *bh = dd ? brawl_enemy_hb(dd, x->en.sub, h->hitbox, x->en.frame) : NULL;
            if (bh && (bh->line & 4)) continue;   // (value argument 42: none, the Off Waves; claim brawl.tabuu.no-hitlag)
            s32 hl = brawl_hitlag(w, v, h->damage, bh && bh->hl_mul > 0.0F ? bh->hl_mul : 1.0F);
            if (hl > x->en.hitlag) x->en.hitlag = (s16)hl;
        }
    }
    a->art.outcome = 0;
    x->hit = 0;
    x->connected = 0;
    x->hl_pend = 0;
}


// --- the enemies' weapons ---------------------------------------------------------------------------------------------------------------------------------
// A weapon (wnemSimple) is an enemy-coded article of its owner's kind with `en.wp` set: a point that flies from the place its motion's pose gives with a launch speed and
// direction from its descriptor (m41:47a2c: speed ranges by the level D, the angle, the acceleration along it, the facing's sign), for its life (m41:32a50 / 322f0: the frame
// counter against the limit); its hitbox is the activation script's 06 19 (BrawlEnemyWpn.hb: damage, size, knockback) at its centre; its effects its scripts'. It ends at the
// end of its life, on the floor for those whose flag byte 1 says so (the shots), in the blast zone, by a hit unless it is the boomerang kind, and by the catch (6E 5101).
// Not run (divergence brawl.enemy.weapons): the ground shape's walls, the model's turn from the bone, the hurt part (it cannot be hit), the 6E 5102 / 5103 messages.
static f32 wp_range(BrawlEnemy *own, f32 lo, f32 lo_d, f32 hi, f32 hi_d, f32 D)
{
    // ref: m41:6ad8: the two ends by D, a value drawn between them (the owner's stream) unless they are equal
    f32 a = lo_d != 0.0F ? lo + lo_d * D : lo, b = hi_d != 0.0F ? hi + hi_d * D : hi;
    if (a > b) b = a;
    if (b > a) {
        own->rng = own->rng * 1103515245u + 12345u;
        a += (b - a) * ((f32)((own->rng >> 16) & 0x7FFF) * (1.0F / 32768.0F));
    }
    return a;
}

Entity *brawl_ewpn_make(World *w, Entity *owner, s32 desc, f32 px, f32 py)
{
    if (!owner || desc < 0 || desc >= BEN_WPNS) return NULL;
    BrawlArtExt *ox = brawl_art(owner);
    const BrawlEnemyData *d = brawl_enemy_edata(w, owner);
    if (!d || !d->wpn[desc].valid) return NULL;
    const BrawlEnemyWpn *wp = &d->wpn[desc];
    s32 oi = entity_index(w, owner);
    Entity *a = article_spawn(w, &kBrawlGame, NULL, 5100 + ox->en_kind, 2000u + (u32)w->tick * 4u + (u32)desc, 0);
    if (!a) return NULL;
    BrawlArtExt *x = brawl_art(a);
    owner = &w->entities[oi];   // (the spawn may not move entities, but the pointer is cheap to re-take)
    memset(x, 0, sizeof *x);
    x->code = BRAWL_ARTC_ENEMY;
    x->en_kind = ox->en_kind;
    x->en_piece = -1;
    x->motion = x->status = -1;
    x->pow_mul = x->atk_mul = 1.0F;
    x->visible = 1;
    BrawlEnemy *e = &x->en;
    f32 D = brawl_enemy_level_d(&ox->en, d);
    f32 spd = wp_range(&ox->en, wp->spd[0], wp->spd[1], wp->spd[2], wp->spd[3], D);
    f32 ang = wp_range(&ox->en, wp->ang[0], wp->ang[1], wp->ang[2], wp->ang[3], D);
    f32 sn, cs;
    brawl_sincos_rad(ang * 0.017453292F, &sn, &cs);
    f32 lr = ox->en.facing_right ? 1.0F : -1.0F;
    e->alive = 1;
    e->wp = 1;
    e->wp_desc = (u8)desc;
    e->wp_life = (s16)wp->life;
    e->wp_owner = (s16)oi;
    e->facing_right = ox->en.facing_right;
    e->x = px, e->y = py;
    e->vx = cs * spd * lr, e->vy = sn * spd;
    e->wp_ax = cs * wp->acc * lr, e->wp_ay = sn * wp->acc;
    e->wp_scale = wp->scale;
    e->difficulty = ox->en.difficulty, e->tier = ox->en.tier;
    e->la_f[12] = D;   // (the scripts' LA-Float 12: the level)
    // LA-Float 0: the owner's difficulty (1..5), which every weapon's 06 19 scales its damage by (m41:3091c sets it from an int at the activation). The game's recording
    // of Tabuu on Normal (difficulty 4, D 4.7; then 5, D 5.5): the split clone's 24 + 2 x did 32 / 34, the comet's 30 + 2.9 x 41 (D would give 33 / 35, 43); claim
    // brawl.tabuu.split-bullets
    e->la_f[0] = (f32)ox->en.difficulty;
    e->sub = -1;
    e->status = -1;
    e->rng = ox->en.rng;
    a->posture.pos = a->posture.pos_prev = v3(px, py, owner->posture.pos.z);
    a->posture.facing = e->facing_right ? 1 : -1;
    a->kin.ch[0] = v3(e->vx, e->vy, 0.0F);
    brawl_enemy_wpn_start(w, a, wp);
    brawl_enemy_wpn_step(w, a);   // (the activation runs at once: the hitbox is up on the frame it appears)
    if (sm_dev_env(SM_DEV_ENEMY_LOG)) fprintf(stderr, "enemy %d: weapon %d (descriptor %d) at (%.1f %.1f) v (%.2f %.2f) hitboxes up %x, tick %u\n", (int)oi, (int)entity_index(w, a), (int)desc, (double)px, (double)py, (double)e->vx, (double)e->vy, (unsigned)e->hb_up, (unsigned)w->tick);
    return a;
}

u32 brawl_ewpn_live(const World *w, const Entity *owner)
{
    s32 oi = entity_index(w, owner);
    u32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *a = &w->entities[i];
        if (a->kind != SM_KIND_ARTICLE || a->game != SM_GAME_BRAWL || !brawl_is_article(a) || brawl_cart(a)->code != BRAWL_ARTC_ENEMY) continue;
        const BrawlEnemy *e = &brawl_cart(a)->en;
        n += e->wp && e->alive && e->wp_owner == oi;
    }
    return n;
}

void brawl_ewpn_message(World *w, Entity *owner, s32 slot, s32 msg, s32 value)
{
    s32 oi = entity_index(w, owner);
    // ref: m41:330d8 (5103 = 0x13EF, SET_PROC_FUNC: the proc of its value). Run for Tabuu's bullets: 32 BodySplitBulletFly (the split's clones), 34 CometBulletFly; the
    // others (the boomerangs' 1, the shots' 49) keep their behaviour by their flags. Sent right after the 65 0E that made it: the slot's weapon with no proc yet
    if (msg == 5103 && (value == 32 || value == 34)) {
        const BrawlEnemyData *d = brawl_enemy_edata(w, owner);
        for (s32 i = 0; d && i < w->nentities; i++) {
            Entity *a = &w->entities[i];
            if (a->kind != SM_KIND_ARTICLE || a->game != SM_GAME_BRAWL || !brawl_is_article(a) || brawl_cart(a)->code != BRAWL_ARTC_ENEMY) continue;
            BrawlEnemy *e = &brawl_art(a)->en;
            if (!e->wp || !e->alive || e->wp_owner != oi || e->wp_proc || d->wpn[e->wp_desc].slot != slot) continue;
            e->wp_proc = (u8)value;
            if (sm_dev_env(SM_DEV_ENEMY_LOG)) fprintf(stderr, "enemy %d: weapon %d proc %d (5103), tick %u\n", (int)oi, (int)i, (int)value, (unsigned)w->tick);
            // CometBulletFly (m41:6736c): its life is now + [block + 8] (m41:32268 SetLifeLimit); its life-zero proc the burst
            if (value == 34 && d->wpn[e->wp_desc].clife > 0) e->wp_life = (s16)(e->timer + d->wpn[e->wp_desc].clife);
        }
        return;
    }
    if (msg != 5101) return;   // the catch: the thrower has the boomerang back (its weapons end)
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (a->kind != SM_KIND_ARTICLE || a->game != SM_GAME_BRAWL || !brawl_is_article(a) || brawl_cart(a)->code != BRAWL_ARTC_ENEMY) continue;
        BrawlEnemy *e = &brawl_art(a)->en;
        if (e->wp && e->alive && e->wp_owner == oi) e->alive = 0;
    }
}

// The split clone's inert collision (06 10: an attack collision that hits nothing; m41:32d1c hands its contact to the hit proc): a sphere of radius r at the clone's
// centre against the fighters' hurt parts, those that can be hit (a dodge's intangible body does not count). A Brawl part's capsule is its Place's world ends; another
// game's, its bone's place with its radius.
static bool ewpn_inert_touch(World *w, Entity *a, f32 r)
{
    Vec3 c = v3(brawl_art(a)->en.x, brawl_art(a)->en.y, a->posture.pos.z);
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER || !entity_live(f) || f->hit.body.state != SM_HURT_NORMAL) continue;
        for (u32 j = 0; j < SM_HURTBOXES; j++) {
            const Hurtbox *h = &f->hit.hurt[j];
            if (h->state != SM_HURT_NORMAL || h->radius <= 0.0F) continue;
            bool ends = h->wa.x != 0.0F || h->wa.y != 0.0F || h->wb.x != 0.0F || h->wb.y != 0.0F;
            if (hit_test_capsules(c, c, r, ends ? h->wa : h->pos, ends ? h->wb : h->pos, h->radius)) return true;
        }
    }
    return false;
}

void brawl_ewpn_act(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    BrawlEnemy *e = &x->en;
    const BrawlEnemyData *d = brawl_enemy_edata(w, a);
    if (!d || !d->wpn[e->wp_desc].valid) return;
    const BrawlEnemyWpn *wp = &d->wpn[e->wp_desc];
    if (sm_counting_down(w)) {
        for (u32 i = 0; i < SM_HITBOXES; i++) a->hit.hb[i].state = SM_HB_OFF;
        return;
    }
    if (!e->alive) {   // ended: its hitboxes go and the entity with them (the frame after: its resolve ran)
        for (u32 i = 0; i < SM_HITBOXES; i++) a->hit.hb[i].state = SM_HB_OFF;
        x->visible = 0;
        brawl_art_remove(w, a);
        return;
    }
    a->posture.pos_prev = a->posture.pos;
    e->timer++;
    // the flight (m41:30788: the speed and the acceleration copied at the activation, applied each frame)
    e->x += e->vx, e->y += e->vy;
    e->vx += e->wp_ax, e->vy += e->wp_ay + wp->grav;
    brawl_enemy_wpn_step(w, a);
    // the boomerang (flag byte 2: it passes through what it hits) coming back to the thrower: the thrower catches it (the Catch record, brawl_enemy_wpn_back)
    if (e->alive && wp->flags[2] && e->timer * 2 > e->wp_life && e->wp_owner >= 0 && e->wp_owner < w->nentities) {
        Entity *own = &w->entities[e->wp_owner];
        const BrawlEnemy *oe = &brawl_art(own)->en;
        f32 dx = oe->x - e->x, dy = (oe->y + 8.0F) - e->y;
        if (dx * dx + dy * dy < 12.0F * 12.0F) brawl_enemy_wpn_back(own);
    }
    // the life (m41:322f0 / 32a50: the frame counter reaches the limit: the life-zero proc, deactivated). Its effects come at the place it ends: the boomerang's
    // BoomerangErase plays pack entry 2 (ef_common 34, the erase smoke), a shot's ShellErase entry 0 (the Fire Primid's flame: ef_common 25 PtcCommonFlame; the Scope's
    // shots have none). (brawl_enemy_wpn_pack; the place is the event's: an ended article's effect keeps it)
    a->posture.pos = v3(e->x, e->y, a->posture.pos.z);
    // Tabuu's bullets (claim brawl.tabuu.split-bullets): BodySplitBulletFly (proc 32, m41:6721c) makes the burst its life-zero, ground-touch and hit procs; CometBulletFly
    // (34) its life-zero one. The split's clone stops on the floor 10 over it (its ground shape's bottom) and bursts there, or where its inert collision (06 10, radius 17)
    // meets a fighter's hurt part (m41:32d1c: notifyEventCollisionAttackCheck calls the hit proc), or at its life's end; the burst stays 35 frames, then it is gone
    if (e->alive && !e->wp_burst && (e->wp_proc == 32 || e->wp_proc == 34)) {
        bool burst = e->timer >= e->wp_life;
        if (!burst && e->wp_proc == 32) {
            bool found;
            f32 fy = floor_at(w, e->x, e->y + 2.0F, &found);
            if (found && e->y - wp->bottom <= fy) {
                e->y = fy + wp->bottom;
                burst = true;
            } else if (wp->inert > 0.0F) {
                burst = ewpn_inert_touch(w, a, wp->inert);
            }
        }
        if (burst) {
            a->posture.pos = v3(e->x, e->y, a->posture.pos.z);
            brawl_enemy_wpn_burst(w, a, wp, e->wp_proc == 32 ? 0u : 1u);
        }
    }
    if (e->alive && e->timer >= e->wp_life) {
        if (e->wp_burst) {}   // (the burst's end: nothing more plays)
        else if (wp->flags[2]) brawl_enemy_wpn_pack(w, a, wp, 2u);   // (while it is alive: its scripts run only then)
        else brawl_enemy_wpn_proc_end(w, a, wp, 0u);
        e->alive = 0;
    }
    // the floor: a shot whose pack has entry 1 has ShellHitGround as its ground-touch proc (ShellFly sets it: m41:4447c), which plays entry 1 (the flame's and the Scope
    // shots' ef_common 25) and ends it; without one, flag byte 1 ([+0x21bb]) ends it on touching (m41:322f0). The boomerang has neither.
    if (e->alive && !wp->flags[2] && (wp->flags[1] || wp->pack[1])) {
        bool found;
        f32 fy = floor_at(w, e->x, e->y + 2.0F, &found);
        if (found && e->y <= fy) {
            if (wp->pack[1]) brawl_enemy_wpn_proc_end(w, a, wp, 1u);
            e->alive = 0;
        }
    }
    const Stage *st = world_stage(w);
    if (st && (e->y < st->blast.bottom || e->y > st->blast.top || e->x < st->blast.left || e->x > st->blast.right)) e->alive = 0;
    a->posture.pos = v3(e->x, e->y, a->posture.pos.z);
    a->kin.ch[0] = v3(e->vx, e->vy, 0.0F);
    x->frame = (f32)e->timer;
    x->visible = e->alive;
    if (!e->alive) {   // it ended this frame: gone now
        brawl_art_remove(w, a);
        return;
    }
    // the hitbox: the activation script's 06 19 up (hb_up) at the weapon's centre
    // (a burst's hitbox is its script's: BrawlEnemyWpn.xhb; every weapon's 06 19 scales by LA-Float 0, the owner's difficulty)
    bool on[SM_HITBOXES] = { false };
    const BrawlEnemyHb *hbs = e->wp_burst ? &wp->xhb[e->wp_burst - 1] : wp->hb;
    u32 nh = e->wp_burst ? wp->nxhb[e->wp_burst - 1] : wp->nhb;
    for (u32 k = 0; k < nh; k++) {
        const BrawlEnemyHb *h = &hbs[k];
        s32 id = h->id;
        if (id < 0 || id >= SM_HITBOXES || !((e->hb_up >> id) & 1)) continue;
        Hitbox *hbx = &a->hit.hb[id];
        Vec3 p = v3(e->x, e->y, a->posture.pos.z);
        if (hbx->state == SM_HB_OFF) {
            f32 dmg, kbg, bkb, wkb;
            brawl_enemy_hb_power(h, e->la_f[0], &dmg, &kbg, &bkb, &wkb);
            brawl_art_hitbox(w, a, (u32)id, dmg, h->angle, kbg, bkb, wkb, h->radius, v3(0.0F, 0.0F, 0.0F), SM_HBF_GROUND | SM_HBF_AIR,
                             (1u << 22) | (h->flags & 0x3EC0u), 0);
            hbx->pos = hbx->pos_prev = p;
            hbx->state = SM_HB_FIRST;
        } else {
            hbx->pos_prev = hbx->pos;
            hbx->pos = p;
            hbx->state = SM_HB_SWEPT;
        }
        on[id] = true;
    }
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if (!on[i] && a->hit.hb[i].state != SM_HB_OFF) a->hit.hb[i].state = SM_HB_OFF;
}

bool brawl_ewpn_view(const World *w, const Entity *a, s32 *kind, s32 *desc, Vec3 *pos, f32 *rot, f32 *scale, bool *right, s32 *age)
{
    if (!brawl_is_article(a) || brawl_cart(a)->code != BRAWL_ARTC_ENEMY) return false;
    const BrawlEnemy *e = &brawl_cart(a)->en;
    (void)w;
    if (!e->wp || !e->alive) return false;
    *kind = brawl_cart(a)->en_kind;
    *desc = e->wp_desc;
    *pos = a->posture.pos;
    *rot = 0.0F;
    *scale = e->wp_scale;
    *right = e->facing_right != 0;
    *age = e->timer;
    return true;
}

// An enemy of `kind` on the first floor under (cx + side * dist, cy), facing the fighters; a spot past the stage's edge is tried on the other side, then nearer in (halving
// its distance, up to three times). NULL: no spot. Shared by the debug spawn and the Subspace Army waves.
static Entity *enemy_make_near(World *w, s32 kind, u32 index, f32 cx, f32 cy, s32 side, f32 dist)
{
    for (s32 tries = 0; tries < 8; tries++, side = -side) {
        if (tries >= 2 && !(tries & 1)) dist = 0.5F * dist + 11.0F;
        f32 x = cx + (f32)side * dist, dd;
        s32 line = env_floor_below(w, (Vec2){ x, cy + 4.0F }, &dd);
        if (line < 0) continue;
        return brawl_enemy_make(w, kind, x, cy + 4.0F + dd + brawl_enemy_air_height(kind), side > 0 ? false : true, index);
    }
    return NULL;
}

// The debug spawn (`--pve-enemy`): `count` enemies of the list's kinds around the fighters, called once at the match's start (after the fighters are in play). Each stands on
// the first floor under (fighter centre +/- a distance that grows with its number, a few units' jitter from the match seed and its number), alternately left and right, facing
// the fighters; a spot with no floor is tried on the other side, then nearer in (up to three times), then skipped. Its kind is the list's next in turn, or (`draw`,
// brawl:random) ben_draw's pick. Positions and kinds are a function of the seeds alone (no World stream), so a rollback re-places the same wave. Returns how many were made.
s32 brawl_enemies_spawn(World *w, const u8 *kinds, s32 count, bool draw, u32 draw_seed, s32 *made_kind)
{
    for (s32 i = 0; made_kind && i < count; i++) made_kind[i] = -1;
    u32 nk = ben_list_len(kinds);
    if (!brawl_enemy_data(w) || count <= 0 || !nk) return 0;
    GameId was = sim_view_as(w, SM_GAME_BRAWL);
    Entity tmp;
    memset(&tmp, 0, sizeof tmp);
    tmp.game = SM_GAME_BRAWL;
    f32 cx = 0.0F, cy = 0.0F;
    s32 nf = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER || !entity_live(f)) continue;
        f32 k = xg_unit_ratio(w, f, &tmp);
        cx += f->posture.pos.x * k, cy += f->posture.pos.y * k, nf++;
    }
    if (nf) cx /= (f32)nf, cy /= (f32)nf;
    s32 made = 0;
    for (s32 i = 0; i < count; i++) {
        u32 h = (w->rules.seed + 1u) * 2654435761u ^ ((u32)i + 1u) * 40503u;
        f32 jitter = (f32)((h >> 8) & 15u) - 7.5F;
        s32 side = (i & 1) ? 1 : -1;
        f32 dist = 36.0F + 22.0F * (f32)(i / 2) + jitter;
        s32 kind = ben_list_kind(kinds, draw ? ben_draw(w->rules.seed, draw_seed, (u32)i, nk) : (u32)i % nk);
        if (enemy_make_near(w, kind, (u32)i, cx, cy, side, dist)) {
            made++;
            if (made_kind) made_kind[i] = kind;
        }
    }
    sim_view_as(w, was);
    return made;
}

// --- the Subspace Army waves (MatchRules.pve; research/brawl/subspace.md section 30) ----------------------------------------------------------------------------------
// Waves of enemies come at the players: a pool in three tiers of the kinds the audit (subspace_audit.md) found running well, the harder tiers opening up as the waves go on.
// Every choice is a function of the match seed, the wave and the enemy's number (ben_draw: no World stream) and of the sim state, so every peer and a rollback's resim agree.
// R9-SSE-ENEMIES added the Sword Primid (its blade reaches: brawl_enemy_hb), the R.O.B. Sentry and both R.O.B. Blasters, the Autolance and the Armight (their status runs
// against the traces of levels 280201 and 220003; subspace.md section 31). Still out: the Jyk ("jyakeel", kind 3: takes no damage, as in the game, so a wave would never
// clear), the Bytan (its AttackJump's flat aim leaps it off the stage: divergence brawl.enemy.attackjump-aim), the R.O.B. Launcher (its missile is inert), the Auroros
// (stays on the floor after its first dive) and the Trowlon (hovers out of reach after its first pass: divergence brawl.enemy.trowlon-dive).
static const u8 kPveTier0[] = { 0, 23, 16, 2 };                     // Goomba, Primid, Mite, Pacci
static const u8 kPveTier1[] = { 25, 13, 33, 34, 32, 15, 17, 35, 40 };   // Paratroopa, Killer, Fire Primid, Scope Primid, Boom Primid, Spaak, Ticken, Sword Primid, R.O.B. Sentry
static const u8 kPveTier2[] = { 28, 31, 19, 6, 9, 8, 14, 21, 37, 38, 41, 12 };   // Metal Primid, Big Primid, Hammer Bro, Roturret, Buckot, Giant Goomba, Roader, Floow,
                                                                                // R.O.B. Blaster (treads), R.O.B. Blaster (flying), Autolance, Armight
#define PVE_FIRST 150u    // ticks of play before wave 1
#define PVE_BREAK 150u    // ticks between a cleared wave and the next
#define PVE_GAP 40u       // ticks between enemies of one wave
#define PVE_GIVE_UP 3600u // ticks after a wave's last enemy came before the next wave starts anyway (a straggler out of reach stays)

u32 brawl_pve_pool(u8 *list)
{
    memset(list, 0, BEN_KINDS);
    const struct { const u8 *k; u32 n; } t[3] = { { kPveTier0, sizeof kPveTier0 }, { kPveTier1, sizeof kPveTier1 }, { kPveTier2, sizeof kPveTier2 } };
    for (u32 i = 0; i < 3; i++)
        for (u32 j = 0; j < t[i].n; j++) ben_list_add(list, t[i].k[j]);
    return ben_list_len(list);
}

static s32 pve_live(const World *w)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (!entity_live(e) || !brawl_is_article(e) || brawl_cart(e)->code != BRAWL_ARTC_ENEMY) continue;
        const BrawlEnemy *x = &brawl_cart(e)->en;
        n += x->alive && !x->wp && !x->attached;
    }
    return n;
}

s32 brawl_pve_wave(const World *w, s32 *cleared, s32 *live)
{
    const BrawlWorld *bw = (const BrawlWorld *)w->game_ext[SM_GAME_BRAWL];
    if (cleared) *cleared = bw ? bw->pve_waves_cleared : 0;
    if (live) *live = pve_live(w);
    return bw ? bw->pve_wave : 0;
}

static u32 pve_wave_size(s32 wave) { return (u32)(wave > 7 ? 16 : 2 + 2 * wave); }

// --- the Tabuu fight (MatchRules.pve SM_PVE_TABUU; research/brawl/tabuu.md) -----------------------------------------------------------------------------------------
// He comes on the first tick of play, at the stage's middle (his own scripts then warp him to his arena's points: the 65 1E handler), at the boss level (brawl_enemy_boss_level).
// pve_phase: 0 not yet, 2 in play; pve_spawned 1 once he was made.
#define TABUU_GEN_X 40.0F      // his generator's place on his arena (stage/adventure/420101.pac's GEG1, brawltool adventure 420101)
#define TABUU_GEN_Y 30.01F
#define TABUU_OVER_AFTER 146  // ticks from his deletion to the fight's end: the game's trace vanishes him at frame 771 and leaves the level (scMemoryChange) at 917
                              // (claim brawl.tabuu.defeat-timing; the game's results, its movie and the ending scenes after it are not reproduced)

static Entity *tabuu_entity(const World *w)
{
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (!entity_live(e) || !brawl_is_article(e) || brawl_cart(e)->code != BRAWL_ARTC_ENEMY) continue;
        const BrawlEnemy *x = &brawl_cart(e)->en;
        if (!x->wp && brawl_enemy_is_boss(brawl_cart(e)->en_kind)) return (Entity *)e;
    }
    return NULL;
}

static void tabuu_step(World *w, BrawlWorld *bw)
{
    if (bw->pve_spawned) return;
    if (!brawl_enemy_data_of(w, BEN_KIND_TABUU)) return;
    GameId was = sim_view_as(w, SM_GAME_BRAWL);
    // on his own arena at his level's generator (420101's GEG1: (40, 30.01), facing left, as the probe's trace has him), else on the floor at the stage's middle
    Entity *e = brawl_gr_world_kind(w) == BRAWL_GR_TABUU ? brawl_enemy_make(w, BEN_KIND_TABUU, TABUU_GEN_X, TABUU_GEN_Y, false, 100u)
                                                          : enemy_make_near(w, BEN_KIND_TABUU, 100u, 0.0F, 0.0F, -1, 0.0F);
    sim_view_as(w, was);
    if (!e) return;
    brawl_enemy_boss_level(&brawl_art(e)->en, brawl_enemy_data_of(w, BEN_KIND_TABUU), w->rules.pve_level ? w->rules.pve_level : BRAWL_TABUU_SSE);
    bw->pve_spawned = 1;
    bw->pve_phase = 2;
}

s32 brawl_boss_phase(const World *w, f32 *hp, f32 *hp_max)
{
    if (hp) *hp = 0.0F;
    if (hp_max) *hp_max = 0.0F;
    if (w->rules.pve != SM_PVE_TABUU) return BRAWL_BOSS_NONE;
    const BrawlWorld *bw = (const BrawlWorld *)w->game_ext[SM_GAME_BRAWL];
    const Entity *e = tabuu_entity(w);
    if (!e) return bw && bw->pve_spawned ? BRAWL_BOSS_OVER : BRAWL_BOSS_NONE;
    const BrawlEnemy *x = &brawl_cart(e)->en;
    if (hp) *hp = x->la_f[1] > 0.0F ? x->la_f[1] : 0.0F;
    if (hp_max) *hp_max = x->la_f[3];
    if (x->alive && !x->spent) return BRAWL_BOSS_FIGHT;
    return x->alive || x->gone < TABUU_OVER_AFTER ? BRAWL_BOSS_DEFEATED : BRAWL_BOSS_OVER;
}

s32 brawl_boss_kind(const World *w)
{
    if (w->rules.pve != SM_PVE_TABUU) return -1;
    const Entity *e = tabuu_entity(w);
    return e ? (s32)brawl_cart(e)->en_kind : -1;
}

void brawl_pve_step(World *w)
{
    BrawlWorld *bw = brawl_world(w);
    if (!bw || !brawl_enemy_data(w)) return;
    if (w->rules.pve == SM_PVE_TABUU) {
        tabuu_step(w, bw);
        return;
    }
    s32 live = pve_live(w);
    s32 nf = 0;
    f32 cx = 0.0F, cy = 0.0F;
    Entity tmp;
    memset(&tmp, 0, sizeof tmp);
    tmp.game = SM_GAME_BRAWL;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER || !entity_live(f) || !player_is_active(w, f)) continue;
        f32 k = xg_unit_ratio(w, f, &tmp);
        cx += f->posture.pos.x * k, cy += f->posture.pos.y * k, nf++;
    }
    if (!nf) return;   // (every player is out: the match is ending)
    cx /= (f32)nf, cy /= (f32)nf;
    if (bw->pve_phase == 0) {
        bw->pve_phase = 1;
        bw->pve_at = w->tick + PVE_FIRST;
    }
    if (bw->pve_phase == 1) {
        if (w->tick < bw->pve_at) return;
        if (bw->pve_wave < 255) bw->pve_wave++;
        bw->pve_phase = 2;
        bw->pve_left = (u16)pve_wave_size(bw->pve_wave);
        bw->pve_at = w->tick;
    }
    // the wave: an enemy at a time, up to the live cap, until its count is made; then the next wave once they are all down (or the give-up)
    if (bw->pve_left) {
        s32 cap = 3 + bw->pve_wave / 2 + nf;
        if (cap > 8) cap = 8;
        if (live >= cap || w->tick < bw->pve_at) return;
        // the tiers open with the waves: tier 0 alone for waves 1-2, tiers 0-1 for 3-4, all from the fifth
        u32 n = sizeof kPveTier0 + (bw->pve_wave >= 3 ? sizeof kPveTier1 : 0) + (bw->pve_wave >= 5 ? sizeof kPveTier2 : 0);
        u32 idx = bw->pve_spawned;
        u32 pick = ben_draw(w->rules.seed, bw->pve_wave, idx, n);
        s32 kind = pick < sizeof kPveTier0 ? kPveTier0[pick]
                   : pick < sizeof kPveTier0 + sizeof kPveTier1 ? kPveTier1[pick - sizeof kPveTier0] : kPveTier2[pick - sizeof kPveTier0 - sizeof kPveTier1];
        u32 h = (w->rules.seed + 7u) * 2654435761u ^ (idx + 1u) * 40503u ^ (u32)bw->pve_wave * 0x9E3779B1u;
        f32 jitter = (f32)((h >> 8) & 31u);
        s32 side = (h >> 20 & 1u) ? 1 : -1;
        Entity *e = enemy_make_near(w, kind, idx + 100u, cx, cy, side, 60.0F + jitter);
        if (!e) {
            bw->pve_at = w->tick + 10u;   // (no floor there just now: try again)
            return;
        }
        // harder with the waves: the hit points' tier climbs (the placement's tier of the level files)
        BrawlEnemy *x = &brawl_art(e)->en;
        const BrawlEnemyData *d = brawl_enemy_edata(w, e);
        if (d) brawl_enemy_set_level(x, d, BEN_DEF_DIFFICULTY, BEN_DEF_TIER + (bw->pve_wave > 9 ? 4 : (bw->pve_wave - 1) / 2));
        bw->pve_left--;
        bw->pve_spawned++;
        bw->pve_at = w->tick + (bw->pve_left ? PVE_GAP : PVE_GIVE_UP);
        return;
    }
    if (live == 0 || w->tick >= bw->pve_at) {
        if (live == 0) bw->pve_waves_cleared++;
        bw->pve_phase = 1;
        bw->pve_at = w->tick + PVE_BREAK;
    }
}

static BrawlEnemyPoseFn s_pose_fn;   // (render side only: never read by the sim)
void brawl_enemy_set_pose_fn(BrawlEnemyPoseFn fn) { s_pose_fn = fn; }
u32 brawl_enemy_pose(const World *w, const Entity *e, Mat43 *out, u32 max) { return s_pose_fn ? s_pose_fn(w, e, out, max) : 0; }

// The enemy's pose for drawing (render only): its subaction (BrawlEnemyData.sub), the motion's frame, and where and which way it stands.
bool brawl_enemy_view(const World *w, const Entity *a, s32 *kind, s32 *sub, f32 *frame, Vec3 *pos, bool *right)
{
    if (!brawl_is_article(a) || brawl_cart(a)->code != BRAWL_ARTC_ENEMY) return false;
    const BrawlArtExt *x = brawl_cart(a);
    (void)w;
    if (x->en.wp || !x->en.alive || x->en.attached || x->en.sub < 0) return false;
    *kind = x->en_kind;
    *sub = x->en.sub;
    *frame = x->en.frame;
    *pos = a->posture.pos;
    *right = x->en.facing_right != 0;
    return true;
}

bool brawl_enemy_view_orient(const World *w, const Entity *a, f32 out[9])
{
    (void)w;
    if (!brawl_is_article(a) || brawl_cart(a)->code != BRAWL_ARTC_ENEMY || !brawl_cart(a)->en.rot_on) return false;
    brawl_enemy_orient(&brawl_cart(a)->en, out);
    return true;
}

u32 brawl_enemy_view_nodes(const World *w, const Entity *a, BrawlNodeSet *out, u32 max)
{
    if (!brawl_is_article(a) || brawl_cart(a)->code != BRAWL_ARTC_ENEMY) return 0;
    const BrawlArtExt *x = brawl_cart(a);
    const BrawlEnemyData *d = brawl_enemy_data_of(w, x->en_kind);
    u32 n = 0;
    f32 tn[2];
    if (!brawl_enemy_prog_turns(&x->en, d, tn)) return 0;
    for (u32 j = 0; j < d->nprog && n + 3 <= max; j++) {   // (the same turns and stretch the blows' places take: brawl_enemy_prog_place, pose_blows)
        out[n++] = (BrawlNodeSet){ d->prog_node[j][0], BRAWL_NODESET_ROT, { tn[0], 0.0F, 0.0F } };
        out[n++] = (BrawlNodeSet){ d->prog_node[j][1], BRAWL_NODESET_ROT, { 0.0F, 0.0F, tn[1] } };
        out[n++] = (BrawlNodeSet){ d->prog_node[j][2], BRAWL_NODESET_TMUL, { BEN_PROG_TMUL, 0.0F, 0.0F } };
    }
    return n;
}

// --- the enemy as a target (PieceRules) -----------------------------------------------------------------------------------------------------------------
// A hitbox of another entity struck its piece: the damage the attacker's game deals (staled there) and its knockback fields become the enemy's own hit.
// ref: research/crossgame.md §2 (the attacker's game describes the hit, the victim's game applies it): the enemy's game is Brawl, so its formula and its weight.
static void enemy_piece_hit(World *w, s32 slot, const PieceHit *h)
{
    Piece *p = piece_at(w, slot);
    if (!p || p->owner < 0 || p->owner >= w->nentities) return;
    Entity *a = &w->entities[p->owner];
    if (!brawl_is_article(a) || brawl_cart(a)->code != BRAWL_ARTC_ENEMY || !brawl_cart(a)->en.alive) return;
    if (h->attacker >= 0 && h->attacker < w->nentities && brawl_is_article(&w->entities[h->attacker]) && brawl_cart(&w->entities[h->attacker])->code == BRAWL_ARTC_ENEMY)
        return;   // (enemies don't hurt each other)
    BrawlArtExt *x = brawl_art(a);
    const BrawlEnemyData *d = brawl_enemy_edata(w, a);
    if (!d) return;
    BrawlEnemyHit eh;
    memset(&eh, 0, sizeof eh);
    eh.damage = h->damage;
    eh.kbg = h->kbg;
    eh.bkb = h->bkb;
    eh.wkb = h->wkb;
    eh.angle = h->angle;
    eh.dir = h->pos.x < x->en.x ? -1.0F : 1.0F;   // the side the hitbox is on
    f32 hl = (f32)(s32)(h->damage * 0.33333334F + 4.0F) * (h->hitlag_mul > 0.0F ? h->hitlag_mul : 1.0F);
    eh.hitlag = hl > 0.0F ? (s32)hl : 0;
    if (brawl_enemy_take_hit(&x->en, d, &eh)) {
        a->posture.facing = x->en.facing_right ? 1 : -1;
        a->kin.ch[0] = v3(x->en.vx, x->en.vy, 0.0F);
        // the hit's sound (soSoundModuleImpl::playHitSE from the hitbox's sound kind and level: a Brawl attacker's own; another game's hitbox as a punch by its damage,
        // claim brawl.enemy.hit-sound) and its spark by the element (soDamageModuleImpl::notifyEventCollisionHit2nd -> reqCommonEffectParam), as a Brawl victim's
        const Entity *atk = h->attacker >= 0 && h->attacker < w->nentities ? &w->entities[h->attacker] : NULL;
        u32 flags = (1u << 9) | ((h->damage >= 12.0F ? 2u : h->damage >= 6.0F ? 1u : 0u) << 6);
        u32 elem = 0;
        if (atk && atk->game == SM_GAME_BRAWL && h->hitbox >= 0 && h->hitbox < SM_HITBOXES) flags = atk->hit.hb[h->hitbox].game, elem = atk->hit.hb[h->hitbox].element & 31u;
        brawl_sound_hit(w, a, h->attacker, flags, h->damage);
        u32 av[BHF_NARGS];
        memset(av, 0, sizeof av);
        av[BHF_ELEM] = elem;
        f32 v[7] = { h->pos.x, h->pos.y, a->posture.pos.z, h->damage, x->en.kb, eh.dir < 0.0F ? 1.0F : -1.0F, (f32)h->angle };
        memcpy(&av[BHF_POS], v, sizeof v);
        av[BHF_HITLAG] = (u32)eh.hitlag;
        av[BHF_LEVEL] = x->en.kb > 80.0F ? 3u : x->en.kb > 40.0F ? 2u : 1u;
        av[BHF_FLAGS] = BHF_F_WEAPON;   // (the spark; the fighters' body effect script is theirs)
        av[BHF_ATTACKER] = (u32)h->attacker;
        sim_emit(w, a, BRAWL_EV_HIT_FX, av, BHF_NARGS);
    }
}

bool brawl_enemy_extent(const Entity *a, Vec2 *lo, Vec2 *hi)
{
    if (!brawl_is_article(a) || brawl_cart(a)->code != BRAWL_ARTC_ENEMY || !a->hit.body.nhurt) return false;
    bool any = false;
    for (u32 j = 0; j < a->hit.body.nhurt && j < SM_HURTBOXES; j++) {
        const Hurtbox *hu = &a->hit.hurt[j];
        if (hu->state == SM_HURT_NONE) continue;
        f32 r = hu->radius, l = (hu->wa.x < hu->wb.x ? hu->wa.x : hu->wb.x) - r, rr = (hu->wa.x > hu->wb.x ? hu->wa.x : hu->wb.x) + r;
        f32 b = (hu->wa.y < hu->wb.y ? hu->wa.y : hu->wb.y) - r, t = (hu->wa.y > hu->wb.y ? hu->wa.y : hu->wb.y) + r;
        if (!any) *lo = (Vec2){ l, b }, *hi = (Vec2){ rr, t }, any = true;
        else {
            if (l < lo->x) lo->x = l;
            if (b < lo->y) lo->y = b;
            if (rr > hi->x) hi->x = rr;
            if (t > hi->y) hi->y = t;
        }
    }
    return any;
}

// The piece's shape (PieceRules.reach): an enemy with posed hurt parts is touched where a hitbox's sweep meets one of its capsules (the fighters' capsule test,
// hit_test_capsules, in the plane); any other piece is its box.
static bool enemy_piece_reach(const World *w, s32 slot, Vec2 pa, Vec2 pb, f32 r)
{
    const Piece *p = piece_atc(w, slot);
    if (!p || p->owner < 0 || p->owner >= w->nentities) return true;
    const Entity *a = &w->entities[p->owner];
    if (!brawl_is_article(a) || brawl_cart(a)->code != BRAWL_ARTC_ENEMY || !a->hit.body.nhurt) return true;
    if (a->hit.body.state != 0) return false;   // (06 05: invincible or intangible, the game's numbers; an invincible body's hit, which the game lets touch for no damage, is not one here)
    for (u32 j = 0; j < a->hit.body.nhurt && j < SM_HURTBOXES; j++) {
        const Hurtbox *hu = &a->hit.hurt[j];
        if (hu->state == SM_HURT_NORMAL && hit_test_capsules(v3(pa.x, pa.y, 0.0F), v3(pb.x, pb.y, 0.0F), r, hu->wa, hu->wb, hu->radius)) return true;
    }
    return false;
}

const PieceRules kBrawlPieceRules = { NULL, enemy_piece_hit, enemy_piece_reach };
