// ult_pickel_obj.c — Steve's objects: the block, the crafting table, the TNT and its pressure plate (runtime pieces,
// engine/core/sm_piece.h: stage collision or hit targets any game's fighters meet), the minecart and the anvil
// (Ultimate weapons, ult_article.h: their hitboxes hit any game's fighters through the boundary), the TNT's blast,
// and a fighter held in a cart. ult_pickel.h says where the rules come from; the approximations are in
// research/ultimate/divergences.toml ult.pickel.*.
//
//   the block (app::pickelobject, param_pickelobject): one grid cell, solid on every side, no ledges; HP by material,
//     auto_damage a frame (x fighter_landing_damage_mul for fighter_landing_damage_mul_frame after a landing on it),
//     replace_hp once its owner is far, gone after `life`; every hit's damage off its HP.
//   the crafting table (pickel_table AIR / GROUND / BREAK, param_table): drops (accel_y to speed_y_max), stands, takes
//     hits to `hp`; crafting needs Steve by it (find_table main 0xf0de30: its area contact and a clear line).
//   TNT (item pickelbomb, param_pickelbomb): solid like a block; drops when placed in the air; a hit lights it (it
//     blows `ignition` frames later), and so does the end of its `life`; its plate lights it at once, harder.
//   the pressure plate (pickel_plate READY / ON, param_plate): a fighter of any game standing in its range_x1..x2 x
//     range_y1..y2 presses it.
//   the minecart (pickel_trolley START / DRIVE 0xa6240.., param_trolley): see cart_* below.
//   the anvil (pickel_forge FALL / WAIT, param_forge): falls (accel_y to speed_y_max) with Steve on top, hitting
//     (game_fallattackride; alone game_fallattack), lands with game_wait's shockwave and stays wait_frame frames.
#include <stdlib.h>
#include <string.h>

#include "ult_acmd.h"
#include "ult_fxreq.h"
#include "ult_hit.h"
#include "ult_math.h"
#include "ult_pickel.h"

#define H(s) ult_h40(s)

// Steve's article agents' scripts (hash40s; the extract can't name them, ult_article_motion)
#define SCR_CART_RIDDEN 0x191a7144c4ull   // pickel_trolley: 9.5%, its SEARCH on airborne targets
#define SCR_CART_EMPTY 0x1ea8ace017ull    // pickel_trolley: 7% around the cart, its SEARCH on grounded fighters
#define SCR_FORGE_RISE 0x091045b320ull    // pickel_forge, the first 8 frames: a 0-damage box (angle 361, size 4.8); frame 8 raises FLAG_UPDATE_ATTACK, the fall attack takes over
#define SCR_FORGE_RIDE 0x1397d77a71ull    // pickel_forge game_fallattackride: 18%
#define SCR_FORGE_FALL 0x0fa7e751b6ull    // pickel_forge game_fallattack: 10%
#define SCR_FORGE_WAIT 0x0996fbefc9ull    // pickel_forge game_wait: the landing's 8% shockwave
#define SCR_FIRE 0x0e20f4361aull          // pickel_fire game_attacklw3: the down tilt's flames (0.8% rapid, then 6.4%)
#define SCR_MELT 0x0ebe90a3b9ull          // pickel_melt game_attacklw4: the down smash's lava (0.6% rapid, then 14%)

static f32 tp(World *w, const Entity *e, const char *n) { return ult_vl(w, e, "param_trolley", n); }
static f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }
static f32 bits_f(u32 u) { f32 f; memcpy(&f, &u, sizeof f); return f; }
static u32 f_bits(f32 f) { u32 u; memcpy(&u, &f, sizeof u); return u; }

Piece *pk_piece(World *w, s32 slot, u32 serial)
{
    Piece *p = piece_at(w, slot);
    return p && p->game == SM_GAME_ULTIMATE && p->serial == serial ? p : NULL;
}

// --- stage queries ----------------------------------------------------------------------------------------

bool pk_floor_below(World *w, f32 x, f32 y, f32 depth, s32 skip, f32 *fy)
{
    if (!world_stage(w)) return false;
    Stage st = world_stage_view(w);
    bool found = false;
    f32 best = 0.0F;
    for (s32 l = 0; l < st.nlines; l++) {
        if (!stage_line_on(&st, l) || st.lines[l].kind != SM_LINE_FLOOR) continue;
        if (skip >= 0 && stage_line_piece(&st, l) == skip) continue;
        for (s32 sg = 0; sg < stage_line_nsegs(&st, l); sg++) {
            Vec2 a = stage_line_vert(&st, l, sg), b = stage_line_vert(&st, l, sg + 1);
            f32 x0 = a.x < b.x ? a.x : b.x, x1 = a.x < b.x ? b.x : a.x;
            if (x < x0 || x > x1 || x1 == x0) continue;
            f32 yy = a.y + (b.y - a.y) * (x - a.x) / (b.x - a.x);
            if (yy > y + 0.01F || yy < y - depth) continue;
            if (!found || yy > best) best = yy, found = true;
        }
    }
    if (found) *fy = best;
    return found;
}

static bool seg_cross(Vec2 a, Vec2 b, Vec2 c, Vec2 d)
{
    f32 d1 = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    f32 d2 = (b.x - a.x) * (d.y - a.y) - (b.y - a.y) * (d.x - a.x);
    f32 d3 = (d.x - c.x) * (a.y - c.y) - (d.y - c.y) * (a.x - c.x);
    f32 d4 = (d.x - c.x) * (b.y - c.y) - (d.y - c.y) * (b.x - c.x);
    return ((d1 > 0.0F) != (d2 > 0.0F)) && ((d3 > 0.0F) != (d4 > 0.0F));
}

bool pk_blocked(World *w, Vec2 a, Vec2 b, s32 skip)
{
    if (!world_stage(w)) return false;
    Stage st = world_stage_view(w);
    for (s32 l = 0; l < st.nlines; l++) {
        if (!stage_line_on(&st, l) || (skip >= 0 && stage_line_piece(&st, l) == skip)) continue;
        bool wall = st.lines[l].kind == SM_LINE_LWALL || st.lines[l].kind == SM_LINE_RWALL || st.lines[l].kind == SM_LINE_CEIL;
        for (s32 sg = 0; sg < stage_line_nsegs(&st, l); sg++) {
            if (!wall && (stage_line_flags(&st, l, sg) & SM_SURF_PASS)) continue;
            if (!wall) continue;   // (a floor stops nothing sideways; the falls find floors themselves)
            if (seg_cross(a, b, stage_line_vert(&st, l, sg), stage_line_vert(&st, l, sg + 1))) return true;
        }
    }
    return false;
}

// --- the block (app::pickelobject) -------------------------------------------------------------------------

enum { BW_LIFE, BW_LANDING, BW_RIDERS, BW_REPLACED, BW_MATERIAL, BW_DYING };

static Entity *owner_of(World *w, const Piece *p) { return pk_piece_owner(w, p); }

static void block_step(World *w, s32 slot)
{
    Piece *p = piece_at(w, slot);
    const Entity *o = owner_of(w, p);
    if (p->words[BW_LIFE] == 0 || --p->words[BW_LIFE] == 0) {   // life
        piece_destroy(w, slot);
        return;
    }
    // fighters standing on it (any game's): a new one starts the landing window
    u32 riders = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER || f->situation != SM_GROUND) continue;
        GameId was = sim_view_ent(w, f);
        riders += piece_of_line(w, f->coll.floor_line) == slot;
        sim_view_as(w, was);
    }
    p->words[BW_RIDERS] = riders;
    // The decay (lua2cpp_item pickelobject FLOAT's main, 0x735410): auto_damage a frame, x fighter_landing_damage_mul (8) once
    // the frames a fighter stood on it reach fighter_landing_damage_mul_frame (18), x the camera-range multiplier. The stand
    // count is not reset when he leaves: a block Steve stood on for 48 records and walked off is gone at the same record as
    // one he stays on (sp_pickel_steve_block_life / _block_mined: 18 records of 0.02 and 47.75 of 0.16 use up its 8 HP).
    // A block nobody stands on near the camera's middle loses 0.02 a frame (400 frames for dirt). claim ult.pickel.block-camera
    // (our stand test sees him from the record after the game's landing callback does: + 1)
    if (riders && p->words[BW_LANDING] < 0xffffu) p->words[BW_LANDING]++;
    f32 dmg = o ? ult_vl(w, o, "param_pickelobject", "auto_damage") : 0.02F;
    if (o && p->words[BW_LANDING] && (f32)(p->words[BW_LANDING] + 1) >= ult_vl(w, o, "param_pickelobject", "fighter_landing_damage_mul_frame"))
        dmg *= ult_vl(w, o, "param_pickelobject", "fighter_landing_damage_mul");
    const Stage *cst = world_stage(w);
    if (o && cst) {
        // camera.get_camera_limit_range: the block's distance from the range's middle as a fraction of its half size, the
        // larger of x and y, clamped to 0 .. 1; past start_rate (0.5) it ramps from _min (3) toward _max (20) over to end_rate
        Vec2 at = piece_pos(w, slot, SM_GAME_ULTIMATE);
        Vec2 sz = piece_size(w, slot, SM_GAME_ULTIMATE);
        f32 k = piece_k(w, SM_GAME_ULTIMATE);
        const StageRect *cr = &cst->camera;
        f32 cx = 0.5F * (cr->left + cr->right) * k, cy = 0.5F * (cr->top + cr->bottom) * k;
        f32 px = at.x, py = at.y + 0.5F * sz.y;
        f32 ex = (cx > px ? cr->left : cr->right) * k - cx, ey = (cy > py ? cr->bottom : cr->top) * k - cy;
        f32 fx = ex != 0.0F ? sm_absf((px - cx) / ex) : 0.0F, fy = ey != 0.0F ? sm_absf((py - cy) / ey) : 0.0F;
        f32 r = clampf(fx > fy ? fx : fy, 0.0F, 1.0F);
        f32 r0 = ult_vl(w, o, "param_pickelobject", "camera_range_damag_mul_start_rate"), r1 = ult_vl(w, o, "param_pickelobject", "camera_range_damag_mul_end_rate");
        if (r > r0 && r1 > r0) {
            f32 lo = ult_vl(w, o, "param_pickelobject", "camera_range_damag_mul_min"), hi = ult_vl(w, o, "param_pickelobject", "camera_range_damag_mul_max");
            dmg *= lo + (hi - lo) * clampf((r - r0) / (r1 - r0), 0.0F, 1.0F);
        }
    }
    p->hp -= dmg;
    // its owner far away: its HP drops to replace_hp, once
    if (o && !p->words[BW_REPLACED]) {
        Vec2 at = piece_pos(w, slot, SM_GAME_ULTIMATE);
        Vec2 sz = piece_size(w, slot, SM_GAME_ULTIMATE);
        f32 dx = sm_absf(o->posture.pos.x - at.x), dy = sm_absf(o->posture.pos.y - (at.y + 0.5F * sz.y));
        if (dx > ult_vl(w, o, "param_pickelobject", "replace_hp_range_x_from_owner") ||
            dy > ult_vl(w, o, "param_pickelobject", "replace_hp_range_y_from_owner")) {
            f32 r = ult_vl(w, o, "param_pickelobject", "replace_hp");
            if (p->hp > r) p->hp = r;
            p->words[BW_REPLACED] = 1;
        }
    }
    if (p->hp <= 0.0F && !p->words[BW_DYING]) {
        // the special held on the block (N3_WAIT): the held cast makes the block again in the record its HP runs out, with the whole HP and a landing window of its own
        // (sp_pickel_steve_blockhold_800: the HP runs out at 792 and 857 = 792 + 65; claim ult.pickel.block-hold)
        if (o && ult_pickel_block_held(o)) {
            static const char *const kHp[4] = { "hp_grade_1", "hp_wood", "hp_stone", "hp_iron" };
            p->hp = ult_vl(w, o, "param_pickelobject", kHp[p->words[BW_MATERIAL] & 3u]);
            p->words[BW_LANDING] = 0;
            p->words[BW_RIDERS] = 0;
            ult_pickel_block_recast(w, (Entity *)o);
            return;
        }
        p->words[BW_DYING] = 1;   // (the break: state 7 in the record the HP runs out, 66 in the next, the collision gone the record after: Steve falls 2 records on)
    }
    if (p->words[BW_DYING] && ++p->words[BW_DYING] > 3) piece_destroy(w, slot);
}

static void block_hit(World *w, s32 slot, const PieceHit *h)
{
    Piece *p = piece_at(w, slot);
    p->hp -= h->damage;
    if (p->hp <= 0.0F) piece_destroy(w, slot);
}

// --- dropping pieces (the table, the TNT) ----------------------------------------------------------------

// A piece falling (vy in words[k] as bits, accel, cap): onto the floor below it (none: it goes on falling).
// True when it stands.
static bool piece_fall(World *w, s32 slot, u32 k, f32 accel, f32 cap)
{
    Piece *p = piece_at(w, slot);
    Vec2 at = piece_pos(w, slot, SM_GAME_ULTIMATE);
    Vec2 sz = piece_size(w, slot, SM_GAME_ULTIMATE);
    f32 vy = bits_f(p->words[k]) - accel;
    if (vy < -cap) vy = -cap;
    f32 fy;
    if (pk_floor_below(w, at.x, at.y + 0.5F, 0.5F - vy, slot, &fy) && fy >= at.y + vy - 0.01F) {
        piece_place(w, slot, SM_GAME_ULTIMATE, (Vec2){ at.x, fy });
        p->words[k] = f_bits(0.0F);
        return true;
    }
    (void)sz;
    piece_place(w, slot, SM_GAME_ULTIMATE, (Vec2){ at.x, at.y + vy });
    p->words[k] = f_bits(vy);
    // (below the stage's blast zone it is gone)
    const Stage *st = world_stage(w);
    if (st && at.y + vy < st->blast.bottom * piece_k(w, SM_GAME_ULTIMATE)) piece_destroy(w, slot);
    return false;
}

// --- the crafting table ------------------------------------------------------------------------------------

enum { TW_STATE, TW_VY, TW_STEVE };

s32 pk_table_spawn(World *w, Entity *e, f32 x, f32 y)
{
    UltExt *xe = ult_ext(e);
    PieceDesc d;
    memset(&d, 0, sizeof d);
    d.pos = (Vec2){ x, y };
    d.size = (Vec2){ 10.0F, 10.0F };   // its hit area (vl.prc 0x1cce34a390: width, height)
    d.flags = SM_PIECEF_HITTABLE | SM_PIECEF_NOTOP;
    d.kind = PK_PIECE_TABLE;
    d.hp = ult_vl(w, e, "param_table", "hp");
    s32 slot = piece_spawn(w, entity_index(w, e), SM_GAME_ULTIMATE, &d);
    if (slot < 0) return -1;
    xe->pk_table_piece = (s8)slot;
    xe->pk_table_serial = piece_at(w, slot)->serial;
    return slot;
}

void pk_table_break(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->pk_table_piece >= 0 && pk_piece(w, x->pk_table_piece, x->pk_table_serial)) piece_destroy(w, x->pk_table_piece);
    x->pk_table_piece = -1;
}

bool pk_table_near(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    Piece *p = x->pk_table_piece >= 0 ? pk_piece(w, x->pk_table_piece, x->pk_table_serial) : NULL;
    if (!p || p->words[TW_STATE] != 1) return false;
    Vec2 at = piece_pos(w, x->pk_table_piece, SM_GAME_ULTIMATE);
    // its area (half its width) and his body's (our: the same again) overlapping, at its height, nothing between
    f32 dx = sm_absf(e->posture.pos.x - at.x), dy = sm_absf(e->posture.pos.y - at.y);
    if (dx > 10.0F || dy > 10.0F) return false;
    return !pk_blocked(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 5.0F }, (Vec2){ at.x, at.y + 5.0F }, x->pk_table_piece);
}

static void table_step(World *w, s32 slot)
{
    Piece *p = piece_at(w, slot);
    Entity *o = owner_of(w, p);
    if (!o) { piece_destroy(w, slot); return; }
    if (p->words[TW_STATE] == 0 && piece_fall(w, slot, TW_VY, ult_vl(w, o, "param_table", "accel_y"), ult_vl(w, o, "param_table", "speed_y_max")))
        p->words[TW_STATE] = 1;
    else if (p->words[TW_STATE] == 1) {
        // standing: a floor gone from under it (a block broken) drops it again
        Vec2 at = piece_pos(w, slot, SM_GAME_ULTIMATE);
        f32 fy;
        if (!pk_floor_below(w, at.x, at.y + 0.5F, 1.0F, slot, &fy)) p->words[TW_STATE] = 0;
    }
}

static void table_hit(World *w, s32 slot, const PieceHit *h)
{
    Piece *p = piece_at(w, slot);
    // PT1222 (claim ult.pickel.table-own-hits): Steve's own strikes and his articles' (the down tilt's fire, the down smash's lava) leave his table whole: in
    // sp_pickel_steve_moves_fx the game's table stays in state 1 through 7 of them (52% against its hp 30).
    if (h->credit >= 0 && h->credit == p->owner) return;
    p->hp -= h->damage;
    if (p->hp <= 0.0F) piece_destroy(w, slot);   // BREAK
}

// --- TNT and its pressure plate -------------------------------------------------------------------------

#define PK_TNT_H 8.0F
#define PK_BLAST_SMOKE 30   // the records the item stays after its blast, puffing its large smoke every 4 from the 2nd (sp_pickel_down 778 .. 806)
enum { NW_LIFE, NW_FUSE, NW_PLATE_LIT, NW_VY, NW_STAND, NW_PLATE, NW_PLATE_SERIAL, NW_FIRE };
enum { PW_LIFE, PW_TNT, PW_TNT_SERIAL, PW_STATE, PW_TIMER, PW_PRESSER, PW_FACE, PW_YMASK };   // (PW_STATE: the plate item's 0 / 1 / 2; PW_PRESSER: the fighter who pressed it, + 1)

s32 pk_tnt_spawn(World *w, Entity *e, Vec2 pos)
{
    UltExt *x = ult_ext(e);
    PieceDesc d;
    memset(&d, 0, sizeof d);
    d.pos = pos;
    d.size = (Vec2){ PK_CELL, PK_TNT_H };   // (8 tall: Steve landing on a TNT stands at its centre + 4, sp_pickel_steve_block 545: 8.02 over the floor, not 10; claim ult.pickel.tnt-height)
    for (s32 i = 0; i < SM_MAX_PIECES; i++) {   // (not into a solid piece: a block, another TNT)
        const Piece *q = piece_atc(w, i);
        if (!q || (q->flags & SM_PIECEF_NOTOP)) continue;
        Vec2 at = piece_pos(w, i, SM_GAME_ULTIMATE), sz = piece_size(w, i, SM_GAME_ULTIMATE);
        if (at.x + 0.5F * sz.x > pos.x - 4.9F && at.x - 0.5F * sz.x < pos.x + 4.9F && at.y + sz.y > pos.y + 0.1F && at.y < pos.y + 9.9F) return -1;
    }
    d.flags = SM_PIECEF_HITTABLE;   // (a floor only: fighters walk into it and are pushed by the jostle, ult.pickel.tnt-jostle)
    d.material = SM_MAT_NORMAL;
    d.kind = PK_PIECE_TNT;
    d.hp = 1000.0F;
    d.words[NW_LIFE] = (u32)ult_vl(w, e, "param_pickelbomb", "life") - 1u;   // (the blast is in the record 419 after the one it is made in: made 358, blast 777, whose hit shows in 777; ult.pickel.tnt-life)
    s32 slot = piece_spawn(w, entity_index(w, e), SM_GAME_ULTIMATE, &d);
    if (slot < 0) return -1;
    // one TNT out at a time (Article::is_generatable): the old one goes
    if (x->pk_tnt_piece >= 0 && pk_piece(w, x->pk_tnt_piece, x->pk_tnt_serial)) piece_destroy(w, x->pk_tnt_piece);
    x->pk_tnt_piece = (s8)slot;
    x->pk_tnt_serial = piece_at(w, slot)->serial;
    return slot;
}

static void blast(World *w, const Entity *steve, Vec2 at, bool plate, s32 presser);

static void tnt_explode(World *w, s32 slot)
{
    Piece *p = piece_at(w, slot);
    Entity *o = owner_of(w, p);
    Vec2 at = piece_pos(w, slot, SM_GAME_ULTIMATE);
    bool plate = p->words[NW_PLATE_LIT] != 0;
    s32 presser = -1;
    if (p->words[NW_PLATE] > 0) {
        Piece *pl = pk_piece(w, (s32)p->words[NW_PLATE] - 1, p->words[NW_PLATE_SERIAL]);
        if (pl) {
            presser = (s32)pl->words[PW_PRESSER] - 1;
            piece_destroy(w, (s32)p->words[NW_PLATE] - 1);
        }
    }
    piece_destroy(w, slot);
    if (o) {
        blast(w, o, (Vec2){ at.x, at.y + 0.5F * PK_TNT_H }, plate, presser);
        // the blast's own effect: PICKEL_TNT on the item's top joint at (-0.5, 5, 0), size 4 (sp_pickel_down 776; claim ult.pickel.tnt-smoke)
        ult_fxreq_emit(w, o, UFX_REQ, UFX_F_WORLD, H("pickel_tnt"), 0, (const f32[3]){ at.x - 0.5F, at.y + 5.0F, 0.0F }, NULL, 4.0F);
        if (ult_cext(o)->pk_tnt_piece == slot) ult_ext(o)->pk_tnt_piece = -1;
    }
}

// A TNT launched by a hit flies as an item (state 3): its speed (x in NW_FIRE, y in NW_VY, both as bits) set by the hit, gravity gravity_accel a record, the x speed braked by 0.05 in the
// first record and 0.0025 after; the position moves by the new speed in each record from the one after the hit; the floor under it lands it (state 4) in the record it would go through,
// at that record's x (sp_pickel_steve_tntone_ftilt 424 .. 443; claim ult.pickel.tnt-launch). NW_STAND is 2 + the records flown.
static void tnt_fly(World *w, s32 slot, Entity *o)
{
    Piece *p = piece_at(w, slot);
    f32 vx = bits_f(p->words[NW_FIRE]), vy = bits_f(p->words[NW_VY]);
    f32 br = p->words[NW_STAND] == 2 ? 0.05F : 0.0025F;
    vx = vx > br ? vx - br : vx < -br ? vx + br : 0.0F;
    // (the flight's gravity: not the fall's gravity_accel (0.5); the parameter is not found. A launch that points down from the floor (a flame's pull) has its y speed cut to 0 in the
    // first record, the gravity acts from the second: it lands then, ult.pickel.fire-push)
    if (p->words[NW_STAND] == 2 && vy < 0.0F) vy = 0.0F;
    else vy -= 0.12F;
    Vec2 at = piece_pos(w, slot, SM_GAME_ULTIMATE);
    f32 nx = at.x + vx, ny = at.y + vy, fy;
    if (vy < 0.0F && pk_floor_below(w, nx, at.y + 0.5F, 0.5F - vy, slot, &fy) && fy >= ny - 0.01F) {
        piece_place(w, slot, SM_GAME_ULTIMATE, (Vec2){ nx, fy });
        p->words[NW_STAND] = 1;
        p->words[NW_VY] = f_bits(0.0F);
        p->words[NW_FIRE] = 0;
        return;
    }
    piece_place(w, slot, SM_GAME_ULTIMATE, (Vec2){ nx, ny });
    p->words[NW_FIRE] = f_bits(vx);
    p->words[NW_VY] = f_bits(vy);
    p->words[NW_STAND]++;
    const Stage *st = world_stage(w);
    if (st && ny < st->blast.bottom * piece_k(w, SM_GAME_ULTIMATE)) piece_destroy(w, slot);
}

// One of the TNT's smoke puffs on its top joint (its base: req_follow at offset 0), the other puff ended first (the log's kill_kind of both
// before each request). The requester is Steve (the piece has no entity), the place the TNT's.
static void tnt_smoke_at(World *w, const Entity *o, Vec2 at, bool large)
{
    const u64 s = ult_h40("pickel_tnt_smoke_s"), l = ult_h40("pickel_tnt_smoke_l");
    ult_fxreq_emit(w, o, UFX_KILL_KIND, 0, s, 0, NULL, NULL, 1.0F);
    ult_fxreq_emit(w, o, UFX_KILL_KIND, 0, l, 0, NULL, NULL, 1.0F);
    ult_fxreq_emit(w, o, UFX_REQ, UFX_F_WORLD, large ? l : s, 0, (const f32[3]){ at.x, at.y, 0.0F }, NULL, 1.0F);
}

static void tnt_smoke(World *w, const Entity *o, s32 slot, bool large) { tnt_smoke_at(w, o, piece_pos(w, slot, SM_GAME_ULTIMATE), large); }

static void tnt_step(World *w, s32 slot)
{
    Piece *p = piece_at(w, slot);
    Entity *o = owner_of(w, p);
    if (!o) { piece_destroy(w, slot); return; }
    if (p->words[NW_STAND] >= 2) tnt_fly(w, slot, o);
    else if (!p->words[NW_STAND] && p->words[NW_PLATE_LIT] != (u32)w->tick + 1u) {   // (the plate's hop: the record it is made in shows the speed only)
        p->words[NW_STAND] = piece_fall(w, slot, NW_VY, ult_vl(w, o, "param_pickelbomb", "gravity_accel"),
                                        p->words[NW_PLATE_LIT] ? 1.62F : ult_vl(w, o, "param_pickelbomb", "gravity_accel_max"));   // (the hop falls at 1.62 at most: sp_pickel_steve_tntone_nair 469)
        if (p->words[NW_STAND] && p->words[NW_PLATE_LIT]) { tnt_explode(w, slot); return; }   // (hopped by its plate: it blows where it lands)
    }
    if (!piece_at(w, slot)) return;
    if (p->words[NW_FUSE] > 0 && --p->words[NW_FUSE] == 0) { tnt_explode(w, slot); return; }
    if (p->words[NW_LIFE] > 0 && --p->words[NW_LIFE] == 0) { tnt_explode(w, slot); return; }   // (its life over: it blows)
    // its smoke (the item's C++ asks it: no script names it; claim ult.pickel.tnt-smoke): the small puff every 14 records over the second half
    // of its life (210 .. 14 records before the blast), the large one 10, 6 and 2 records before it, lit or not (sp_pickel_down 566 .. 762, 766,
    // 770, 774, blast 776; _tnt_fire 518, 522, 526, blast 528)
    const u32 left = p->words[NW_FUSE] ? p->words[NW_FUSE] : p->words[NW_LIFE];
    if (p->words[NW_PLATE_LIT]) {   // (hopped by its plate: the large puff every 4 records till it lands and blows)
        const u32 age = (u32)w->tick + 1u - p->words[NW_PLATE_LIT];
        if (age > 0 && age % 4 == 0) tnt_smoke(w, o, slot, true);
    } else if (left == 10 || left == 6 || left == 2) tnt_smoke(w, o, slot, true);
    else if (!p->words[NW_FUSE] && left <= 210 && left >= 14 && left % 14 == 0) tnt_smoke(w, o, slot, false);
}

// The TNT's jostle body (claim ult.pickel.tnt-jostle): the game's item takes part in the jostle solve as a box of PK_TNT_HW either side of its centre, its feet to PK_TNT_H up. Fighters walk into it and
// through it (it has a floor only, no walls); the solve pushes them out of it. `falling` is its state 3 (dropping or flying), where a grounded fighter's push is the mixed ground / air one.
// ref: sp_pickel_steve_tnt_jab 400 .. 405 (Fox under the landing TNT), sp_pickel_steve_tnt_plate 444 .. 447 (Fox running into it)
#define PK_TNT_HW 3.96F
bool pk_tnt_jostle_body(const World *w, s32 slot, f32 *lo, f32 *hi, f32 *ylo, f32 *yhi, bool *falling)
{
    const Piece *p = piece_atc(w, slot);
    if (!p || p->kind != PK_PIECE_TNT) return false;
    Vec2 at = piece_pos(w, slot, SM_GAME_ULTIMATE);
    *lo = at.x - PK_TNT_HW;
    *hi = at.x + PK_TNT_HW;
    *ylo = at.y;
    *yhi = at.y + PK_TNT_H;
    // (the game's item is dropped from above the cell and takes part from the 2nd record after it is made; its drop is state 3 for 3 records, where the piece lands in one: sp_pickel_steve_tnt_jab,
    // made at 398, the first push at 400, the limited ones 400 .. 402, the full one at 403)
    u32 age = w->tick - p->tick;
    if (age < 2) return false;
    *falling = p->words[NW_STAND] != 1 || age < 5;
    return true;
}

static void tnt_hit(World *w, s32 slot, const PieceHit *h)
{
    Piece *p = piece_at(w, slot);
    Entity *o = owner_of(w, p);
    // Only fire lights it, and not at once: the down tilt's flames (1.008 each, every 9 records) hop the TNT four times and the fifth launches it and sets the fuse (blast 11 records
    // later), while a smash (18.9), a forward tilt and a jab (4.28) launch it unlit (sp_pickel_steve_tnt_fire 482 .. 529, _tnt_swing, _tnt_jab 454; claim ult.pickel.tnt-fire). The
    // sum of the flames' damage reaching 5 is the fit of that one count; the TNT's launch is not modelled (it stays where it stands).
    Entity *a = h->attacker >= 0 && h->attacker < w->nentities ? &w->entities[h->attacker] : NULL;
    if (a && a->kind == SM_KIND_FIGHTER && a->game == SM_GAME_ULTIMATE && h->hitbox >= 0 && o) {
        // a fighter's strike launches it as an item: the strike's direction (its angle, facing mirrored) as a unit vector plus 0.1 x the damage upward; the attacker stops for the strike's frames
        // (sp_pickel_steve_tntone_ftilt / _usmash, tntfar_smash / _jab: (-0.5446, 1.1787) = (-cos 57, sin 57 + 0.34) for 3.4 damage; claim ult.pickel.tnt-launch)
        const Hitbox *hb = &a->hit.hb[h->hitbox];
        {   // of the strike's live boxes of the same group that reach the TNT (a sword's boxes along the blade have other angles) the last: the game's blade reaches it with the outer boxes
            // (sp_pickel_steve_tntone_ftilt: boxes 4 .. 7 at 57 degrees, 0 .. 3 at 45 do not touch), the partial swing's pose here puts the inner ones there too
            Vec2 c = piece_pos(w, slot, SM_GAME_ULTIMATE);
            c.y += 0.5F * PK_TNT_H;
            for (s32 i = 0; i < SM_HITBOXES; i++) {
                const Hitbox *q = &a->hit.hb[i];
                if (q->state == SM_HB_OFF || q->group != hb->group) continue;
                f32 dx = sm_absf(q->pos.x - c.x) - 0.5F * PK_CELL, dy = sm_absf(q->pos.y - c.y) - 0.5F * PK_TNT_H;
                dx = dx > 0.0F ? dx : 0.0F, dy = dy > 0.0F ? dy : 0.0F;
                if (dx * dx + dy * dy <= q->radius * q->radius) hb = q;
            }
        }
        f32 deg = hb->angle >= 361 ? 45.0F : (f32)hb->angle, sn, cs;
        ult_sincos(deg * 0.017453292F, &sn, &cs);
        p->words[NW_FIRE] = f_bits(cs * (f32)a->posture.facing);
        p->words[NW_VY] = f_bits(sn + 0.1F * hb->damage);
        p->words[NW_STAND] = 2;
        s32 n = ult_hitstop_frames(w, a, hb->damage, hb->hitlag_mul);
        if (n > 0) {   // (its motion creeps through the stop, as after a plain hit)
            UltExt *ax = ult_ext(a);
            ax->stop_hit = ax->stop_hit_total = n - 1;
            ax->stop_frame0 = ax->frame;
            ax->stop_age = 0;
            ax->jostle_ignore = (s32)ult_cp(w, a, "hit_stop_invalid_jostle_frame");
            ax->en[ULT_KE_JOSTLE].speed[0] = ax->en[ULT_KE_JOSTLE].speed[1] = 0.0F;
            ax->j_e40 = ax->j_e60 = 0.0F;
        }
        return;
    }
    if (p->words[NW_STAND] >= 2) return;
    if (!a || a->kind != SM_KIND_ARTICLE || a->art.kind != ULT_WK_PICKEL_FIRE || h->hitbox < 0) return;
    // The fire's boxes launch it as the strikes do: a flame (angle 366, 0.8) pulls it toward the box that hit, the unit vector from the TNT's centre to the box's centre plus 0.1 x the damage
    // upward (sp_pickel_steve_tntfar_fire 432 .. 459: (-0.9806, -0.1161) .. (-0.4754, -0.7998) to 1e-4), the TNT standing again after each; the fifth hit is the burst (angle 54, 6.4: cos x facing,
    // sin + 0.64) and sets the fuse (blast 11 records later). Claim ult.pickel.fire-push.
    const Hitbox *fb = &a->hit.hb[h->hitbox];
    Vec3 fpos = h->pos;
    {   // the game names the box ahead of the flame 0 (here box 1 is the one ahead, so the pull names the one that reaches the TNT and lies furthest ahead)
        Vec2 tc = piece_pos(w, slot, SM_GAME_ULTIMATE);
        tc.y += 0.5F * PK_TNT_H;
        f32 best_ahead = -1.0e9F;
        for (s32 i = 0; i < SM_HITBOXES; i++) {
            const Hitbox *q = &a->hit.hb[i];
            if (q->state == SM_HB_OFF || q->group != fb->group) continue;
            f32 dx = sm_absf(q->pos.x - tc.x) - 0.5F * PK_CELL, dy = sm_absf(q->pos.y - tc.y) - 0.5F * PK_TNT_H;
            dx = dx > 0.0F ? dx : 0.0F, dy = dy > 0.0F ? dy : 0.0F;
            f32 ahead = q->pos.x * (f32)a->posture.facing;
            if (dx * dx + dy * dy <= q->radius * q->radius && ahead > best_ahead) best_ahead = ahead, fpos = q->pos;
        }
    }
    if (o) {   // the flame stops for the hit's frames like a weapon that hit a fighter (its script's 6 frames of rehit + 3 of stop = the 9 between the hits; the burst's 3 + 5)
        s32 n = ult_hitstop_frames(w, o, fb->damage, fb->hitlag_mul) - (fb->angle == 366 ? 1 : 0);   // (the burst's stop is one longer: its boxes show 8 records, 468 .. 475)
        if (n > 0 && n > ult_art(a)->hitlag) ult_art(a)->hitlag = n;
    }
    Vec2 c = piece_pos(w, slot, SM_GAME_ULTIMATE);
    c.y += 0.5F * PK_TNT_H;
    f32 vx, vy;
    if (fb->angle == 366) {
        f32 dx = fpos.x - c.x, dy = fpos.y - c.y, len = sm_sqrtf(dx * dx + dy * dy);
        if (len < 1.0e-4F) { dx = 0.0F; dy = -1.0F; len = 1.0F; }
        vx = dx / len;
        vy = dy / len + 0.1F * fb->damage;
    } else {
        f32 sn, cs;
        ult_sincos((fb->angle >= 361 ? 45.0F : (f32)fb->angle) * 0.017453292F, &sn, &cs);
        vx = cs * (f32)a->posture.facing;
        vy = sn + 0.1F * fb->damage;
        if (p->words[NW_FUSE] == 0) {
            p->words[NW_FUSE] = (u32)(o ? ult_vl(w, o, "param_pickelbomb", "ignition") : 10.0F) + 1u;   // (+1: the blast is 11 records after the burst, sp_pickel_steve_tntfar_fire 468 -> 479, _tnt_fire 518 -> 529)
            if (o) tnt_smoke(w, o, slot, false);   // (lit: a small puff, the large ones follow: sp_pickel_steve_tnt_fire 517, 518)
        }
    }
    p->words[NW_FIRE] = f_bits(vx);
    p->words[NW_VY] = f_bits(vy);
    p->words[NW_STAND] = 2;
}

bool pk_plate_spawn(World *w, Entity *e, f32 x, f32 y)
{
    UltExt *xe = ult_ext(e);
    Piece *tnt = xe->pk_tnt_piece >= 0 ? pk_piece(w, xe->pk_tnt_piece, xe->pk_tnt_serial) : NULL;
    if (!tnt) return false;
    // a TNT that has its plate gets no second one: the second tap's SPECIAL_LW_PLATE leaves the plate where it stood (sp_pickel_steve_tnt_plate 402 .. 420: the plate stays 2 ahead of him, not 10)
    if (tnt->words[NW_PLATE] > 0 && pk_piece(w, (s32)tnt->words[NW_PLATE] - 1, tnt->words[NW_PLATE_SERIAL])) return false;
    f32 fy;
    if (!pk_floor_below(w, x, y + 4.0F, 12.0F, -1, &fy)) return false;
    // the redstone may reach division_range from the TNT (pickel_stone fn_a0030); ours: the plate's own distance
    PieceDesc d;
    memset(&d, 0, sizeof d);
    d.pos = (Vec2){ x, fy };
    d.size = (Vec2){ ult_vl(w, e, "param_plate", "width"), 1.0F };
    d.flags = SM_PIECEF_NOTOP;
    d.kind = PK_PIECE_PLATE;
    d.words[PW_LIFE] = (u32)ult_vl(w, e, "param_plate", "frame");
    d.words[PW_TNT] = (u32)xe->pk_tnt_piece + 1;
    d.words[PW_TNT_SERIAL] = xe->pk_tnt_serial;
    d.words[PW_FACE] = (u32)(s32)e->posture.facing;
    d.words[PW_YMASK] = 0xFFFFFFFFu;   // (the first record: every fighter counts as on the floor)
    s32 slot = piece_spawn(w, entity_index(w, e), SM_GAME_ULTIMATE, &d);
    if (slot < 0) return false;
    // one plate per TNT: a new one replaces it
    if (tnt->words[NW_PLATE] > 0 && pk_piece(w, (s32)tnt->words[NW_PLATE] - 1, tnt->words[NW_PLATE_SERIAL]))
        piece_destroy(w, (s32)tnt->words[NW_PLATE] - 1);
    tnt->words[NW_PLATE] = (u32)slot + 1;
    tnt->words[NW_PLATE_SERIAL] = piece_at(w, slot)->serial;
    return true;
}

// The plate item's three states (sp_pickel_steve_tntone_nair 365 .. 472, _tnt_jab 463 .. 482, _platewalk_b / _r / _a; claim ult.pickel.plate-state): 0 while a fighter stands on it, 1 once
// none does (armed), 2 once one stands on it again (any fighter, the owner too). Two records after the press the TNT hops (0, 2.5; gravity_accel, falling at 1.62 at most) and the one
// who pressed it stops for 12; the TNT blows where it lands (10 records later). "Stands on it": the fighter's x of the record against a region around the plate (ahead of the plate
// as the casting fighter faced: 6.2 to leave it, 5.13 to enter it; behind it 5.6 either way) and his y of the record before within 0.2 of the floor (a jump's first record, the
// hit tumble's first, are still "on it"). The fits are of walking speeds (0.27 a record), good to that.
#define PK_PLATE_HOP_AT 1
#define PK_PLATE_STOP 12
#define PK_PLATE_AHEAD_OUT 6.2F
#define PK_PLATE_AHEAD_IN 5.13F
#define PK_PLATE_BEHIND 5.6F

static s32 plate_occupant(World *w, Piece *p, s32 slot, bool leaving)
{
    f32 face = (s32)p->words[PW_FACE] < 0 ? -1.0F : 1.0F;
    u32 ymask_prev = p->words[PW_YMASK], ymask = 0;
    s32 found = -1;
    for (s32 i = 0; i < w->nentities && i < 32; i++) {
        const Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER || !entity_live(f)) continue;
        f32 k = piece_k(w, f->game) / piece_k(w, SM_GAME_ULTIMATE);
        Vec2 at = piece_pos(w, slot, f->game);
        f32 dx = (f->posture.pos.x - at.x) * face / k, dy = (f->posture.pos.y - at.y) / k;
        if (dy > -0.5F && dy < 0.2F) ymask |= 1u << i;
        if (found >= 0 || !(ymask_prev & (1u << i))) continue;
        f32 lim = dx > 0.0F ? (leaving ? PK_PLATE_AHEAD_OUT : PK_PLATE_AHEAD_IN) : PK_PLATE_BEHIND;
        if (sm_absf(dx) <= lim) found = i;
    }
    p->words[PW_YMASK] = ymask;
    return found;
}

static void plate_step(World *w, s32 slot)
{
    Piece *p = piece_at(w, slot);
    Entity *o = owner_of(w, p);
    Piece *tnt = p->words[PW_TNT] > 0 ? pk_piece(w, (s32)p->words[PW_TNT] - 1, p->words[PW_TNT_SERIAL]) : NULL;
    if (!o || !tnt || p->words[PW_LIFE] == 0 || --p->words[PW_LIFE] == 0) { piece_destroy(w, slot); return; }
    s32 occ = plate_occupant(w, p, slot, p->words[PW_STATE] == 0);
    if (p->words[PW_STATE] == 0) {
        if (occ < 0) p->words[PW_STATE] = 1;
    } else if (p->words[PW_STATE] == 1) {
        if (occ >= 0) {
            p->words[PW_STATE] = 2;
            p->words[PW_TIMER] = 0;
            p->words[PW_PRESSER] = (u32)occ + 1u;
        }
    } else if (++p->words[PW_TIMER] == PK_PLATE_HOP_AT) {
        tnt->words[NW_VY] = f_bits(2.5F);
        tnt->words[NW_FIRE] = f_bits(0.0F);
        tnt->words[NW_STAND] = 0;
        tnt->words[NW_PLATE_LIT] = (u32)w->tick + 1u;
        tnt->words[NW_FUSE] = 0;
        {   // (lit by its plate: both puffs at once, then the large one every 4 records to the blast, sp_pickel_steve_tntone_nair 459, 463, 467, blast 469)
            Entity *to = owner_of(w, tnt);
            if (to) tnt_smoke(w, to, (s32)p->words[PW_TNT] - 1, false), tnt_smoke(w, to, (s32)p->words[PW_TNT] - 1, true);
        }
        Entity *a = p->words[PW_PRESSER] > 0 && p->words[PW_PRESSER] <= (u32)w->nentities ? &w->entities[p->words[PW_PRESSER] - 1] : NULL;
        if (a && a->kind == SM_KIND_FIGHTER && a->game == SM_GAME_ULTIMATE) {   // (a hit stop with the motion frozen)
            UltExt *ax = ult_ext(a);
            ax->stop_hit = PK_PLATE_STOP;
            ax->stop_hit_total = 0;
            ax->stop_frame0 = ax->frame;
            ax->stop_age = 0;
        }
    }
}

// --- the blast (the TNT's explosion: main's item code, not read; claims ult.pickel.tnt-blast) -------------------

// The boxes the game's blast hits fighters with (sp_pickel_steve_tnt_fire 530, _tntone_nair 472): in the air or lit by fire/life, a capsule (the centre 5 over the TNT's, 2 long) of
// radius 18 for 20 (angle 65, kbg 55, bkb 85) with a sphere of radius 28 for 10 (kbg 80) around it; on the floor after its plate's hop only a capsule along x (16 each way from
// the TNT, radius 11) hits fighters: 14, kbg 75, bkb 85 (the other two boxes have an empty check mask there). One hit per fighter (one group). The fighter who stepped on the plate
// is not hit while his stop of 12 lasts (ult_pk_blast_spares). Claim ult.pickel.tnt-blast.
static void blast(World *w, const Entity *steve, Vec2 at, bool plate, s32 presser)
{
    // no owner: it hurts Steve too (and so scores for no one)
    Entity *e = article_spawn(w, entity_game(w, steve), NULL, ULT_WK_PICKEL_BLAST, 0, SM_ARTF_PIERCE);
    if (!e) return;
    e->art.id = ult_world(w)->items_spawned++;
    e->fighter.chr = steve->fighter.chr;
    e->fighter.port = -1;
    UltArticle *a = ult_art(e);
    a->hit_victim = a->shield_victim = a->clank_other = -1;
    a->power_mul = a->speed_mul = 1.0F;
    a->rate = 1.0F;
    a->born = w->tick;
    a->life = a->init_life = 3;
    a->pkw[0] = presser + 1;
    a->pkw[1] = PK_BLAST_SMOKE;   // (after its 3 records of boxes it stays, untraced and harmless, for the item's smoke: ult_pkobj_act)
    a->pkw[2] = (s32)(steve - w->entities) + 1;
    e->art.life = 3.0F;
    e->situation = SM_AIR;
    e->posture.facing = 1;
    e->posture.pos = e->posture.pos_prev = v3(at.x, at.y, 0.0F);
    a->motion = H("explosion");
    for (u32 i = 0; i < (plate ? 1u : 2u); i++) {
        hitbox_activate(&e->hit, i, 0);
        Hitbox *hb = &e->hit.hb[i];
        hb->bone = ULT_BONE_TOP;
        hb->angle = 65;
        hb->bkb = 85.0F;
        hb->hitlag_mul = hb->sdi_mul = 1.0F;
        hb->flags = SM_HBF_GROUND | SM_HBF_AIR | ULT_HBF_LR_POS;   // (the launch runs away from the TNT)
        hb->move = (s32)(u32)H("pickelbomb");
        a->hb_attr[i] = H("collision_attr_fire");
        if (plate) {
            hb->shape = SM_SHAPE_CAPSULE;
            hb->offset = v3(-16.0F, 0.0F, 0.0F);
            hb->offset2 = v3(16.0F, 0.0F, 0.0F);
            hb->radius = 11.0F;
            hb->damage = 14.0F;
            hb->kbg = 75.0F;
        } else if (i == 0) {
            hb->shape = SM_SHAPE_CAPSULE;
            hb->offset = v3(0.0F, 5.0F, 0.0F);
            hb->offset2 = v3(0.0F, 3.0F, 0.0F);
            hb->radius = 18.0F;
            hb->damage = 20.0F;
            hb->kbg = 55.0F;
        } else {
            hb->shape = SM_SHAPE_SPHERE;
            hb->offset = v3(0.0F, 5.0F, 0.0F);
            hb->radius = 28.0F;
            hb->damage = 10.0F;
            hb->kbg = 80.0F;
        }
    }
}

bool ult_pk_blast_spares(const World *w, const Entity *atk, const Entity *vic)
{
    s32 who = ult_cart(atk)->pkw[0] - 1;
    if (who < 0 || who >= w->nentities || &w->entities[who] != vic) return false;
    return vic->game == SM_GAME_ULTIMATE && ult_cext(vic)->stop_hit > 0;
}

// --- articles: shared -----------------------------------------------------------------------------------------

bool ult_pkobj_kind(s32 kind)
{
    return kind == ULT_WK_PICKEL_TROLLEY || kind == ULT_WK_PICKEL_FORGE || kind == ULT_WK_PICKEL_BLAST || kind == ULT_WK_PICKEL_FIRE ||
           kind == ULT_WK_PICKEL_MELT || kind == ULT_WK_PICKEL_STUFF;
}

bool ult_pkobj_new_events(const Entity *e) { return e->kind == SM_KIND_ARTICLE && (e->art.kind == ULT_WK_PICKEL_TROLLEY || e->art.kind == ULT_WK_PICKEL_FIRE); }   // (the flame's hit on Fox logs a hit and a damage event naming the item, sp_pickel_steve_tnt_fire 482)

static Entity *spawn_weapon(World *w, Entity *owner, s32 kind, u32 flags)
{
    Entity *e = article_spawn(w, entity_game(w, owner), owner, kind, 0, flags);
    if (!e) return NULL;
    e->art.id = ult_world(w)->items_spawned++;
    e->fighter.chr = owner->fighter.chr;
    e->fighter.port = -1;
    UltArticle *a = ult_art(e);
    a->hit_victim = a->shield_victim = a->clank_other = -1;
    a->power_mul = a->speed_mul = 1.0F;
    a->visible = 1;
    a->rate = 1.0F;
    a->born = w->tick;
    for (s32 i = 0; i < 8; i++) a->pkw[i] = 0;
    e->posture.facing = owner->posture.facing;
    e->situation = SM_AIR;
    return e;
}

static Entity *handle_entity(World *w, s32 h) { return h == SM_NO_ENTITY ? NULL : world_entity(w, h); }

// --- the minecart --------------------------------------------------------------------------------------------
// pkw: 0 rider (Steve's handle, or none), 1 the fighter held, 2 lifetime left, 3 no-gravity frames, 4 PICKEL_JUMP_
// DISABLE_FRAME, 5 its body piece + 1, 6 that piece's serial, 7 flags; pkf: 0 speed x, 1 speed y, 2 the rider's set motion's frames left, 3 powered rail frames.
enum { CW_RIDER, CW_HELD, CW_LIFE, CW_NOGRAV, CW_JUMPOFF, CW_BODY, CW_BODY_SERIAL, CW_FLAGS };
enum { CF_GROUND = 1, CF_ATTACK = 2, CF_RIDDEN_SCRIPT = 4, CF_SET_MOTION = 8, CF_PREVIEW = 16, CF_HIT_ANIM = 32 };
enum { CS_START, CS_DRIVE };

// the cart with its rider in it (its box is the ridden script's: in front of the cart, hitting a record after the geometry); the empty cart's is its catch search
// The rise's and the fall attack's boxes ride the anvil's node, which climbs 0.3 a frame from 1.2 under its origin at frame 1 (the clip's translation: the rise's box 2.6, 2.9, 3.2 .. 4.7 over the
// anvil at the records 937 .. 944 of sp_pickel_steve_air, the fall attack's 4.6 + 1.2 at frame 9; no sample past frame 9, where it is held; claim ult.w52d.anvil-rise)
f32 ult_pkforge_node_dy(const Entity *e)
{
    const UltArticle *a = ult_cart(e);
    if (e->art.kind != ULT_WK_PICKEL_FORGE || (a->motion != SCR_FORGE_RISE && a->motion != SCR_FORGE_RIDE)) return 0.0F;
    f32 f = a->frame > 9.0F ? 9.0F : a->frame;
    return 0.3F * f - 1.5F;
}

bool ult_pkobj_ridden(const Entity *e)
{
    return e->kind == SM_KIND_ARTICLE && e->art.kind == ULT_WK_PICKEL_TROLLEY && ult_cart(e)->pkw[CW_RIDER] != SM_NO_ENTITY;
}


Entity *pk_cart_of(World *w, Entity *e)
{
    Entity *c = handle_entity(w, ult_cext(e)->pk_cart);
    return c && c->kind == SM_KIND_ARTICLE && c->art.kind == ULT_WK_PICKEL_TROLLEY && !ult_cart(c)->ended ? c : NULL;
}

f32 pk_cart_speed(const Entity *cart) { return ult_cart(cart)->pkf[0]; }
bool pk_cart_jump_ready(const Entity *cart) { return ult_cart(cart)->pkw[CW_JUMPOFF] <= 0; }

s32 ult_pkobj_work_int(World *w, const Entity *obj, u32 id)
{
    (void)w;
    if (obj->art.kind == ULT_WK_PICKEL_TROLLEY && id == 0x10000021u) return ult_cart(obj)->pkw[CW_JUMPOFF];
    return 0;
}

void pk_cart_leave(World *w, Entity *cart)
{
    UltArticle *a = ult_art(cart);
    a->pkw[CW_RIDER] = SM_NO_ENTITY;
    (void)w;
}

// The cart's origin sits -down above the floor it stands on: the ground point of its collision (map_collision_trolley down = -1) is 1 below the origin;
// the game's rider is at floor + 1.0 all through sp_pickel_ground's ride (claim ult.pickel.cart-lift)
// (and the ground correction's 0.01 margin like a fighter's: 1.0102595 on Final Destination, whose line is at 0.0002595)
static f32 cart_lift(World *w, const Entity *o) { return -ult_vl(w, o, "map_collision_trolley", "down") + 0.01F; }

static Entity *cart_spawn(World *w, Entity *o)
{
    Entity *e = spawn_weapon(w, o, ULT_WK_PICKEL_TROLLEY, SM_ARTF_PIERCE | SM_ARTF_SHIELDABLE);
    if (!e) return NULL;
    UltArticle *a = ult_art(e);
    f32 lr = (f32)o->posture.facing;
    f32 x = o->posture.pos.x + lr * ult_vl(w, o, "param_special_s", "trolley_offset_x"), y = o->posture.pos.y, fy;
    if (pk_blocked(w, (Vec2){ o->posture.pos.x, y + 4.0F }, (Vec2){ x, y + 4.0F }, -1)) x = o->posture.pos.x;   // (no room ahead)
    if (pk_floor_below(w, x, y + 2.0F, 6.0F, -1, &fy)) {
        y = fy + cart_lift(w, o);
        a->pkw[CW_FLAGS] |= CF_GROUND;
        e->situation = SM_GROUND;
    }
    e->posture.pos = e->posture.pos_prev = v3(x, y, 0.0F);
    a->status = CS_START;
    ult_ext(o)->pk_cart = entity_handle(w, e);   // (the interpreted statuses make it through ArticleModule::generate_article_enable; LinkModule::is_link reads this)
    a->pkw[CW_RIDER] = a->pkw[CW_HELD] = SM_NO_ENTITY;
    a->pkw[CW_LIFE] = (s32)tp(w, o, "lifetime");
    a->pkw[CW_NOGRAV] = (s32)tp(w, o, "frame_no_gravity_on_start");
    // its body: what hits strike (param_trolley hp), hit_data_trolley's box
    PieceDesc d;
    memset(&d, 0, sizeof d);
    d.pos = (Vec2){ x, (a->pkw[CW_FLAGS] & CF_GROUND) ? y - cart_lift(w, o) : y };
    d.size = (Vec2){ 2.0F * ult_vl(w, o, "map_collision_trolley", "half_width"), ult_vl(w, o, "map_collision_trolley", "up") };
    d.flags = SM_PIECEF_HITTABLE | SM_PIECEF_NOTOP;
    d.kind = PK_PIECE_CART;
    d.hp = tp(w, o, "hp");
    d.words[0] = (u32)entity_handle(w, e);
    s32 slot = piece_spawn(w, entity_index(w, o), SM_GAME_ULTIMATE, &d);
    if (slot >= 0) {
        a->pkw[CW_BODY] = slot + 1;
        a->pkw[CW_BODY_SERIAL] = (s32)piece_at(w, slot)->serial;
    }
    return e;
}

static Piece *cart_body(World *w, const Entity *e)
{
    const UltArticle *a = ult_cart(e);
    return a->pkw[CW_BODY] > 0 ? pk_piece(w, a->pkw[CW_BODY] - 1, (u32)a->pkw[CW_BODY_SERIAL]) : NULL;
}

static void cart_end(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Piece *b = cart_body(w, e);
    if (b) piece_destroy(w, a->pkw[CW_BODY] - 1);
    a->pkw[CW_BODY] = 0;
    a->ended = 1;
}

// The record Steve enters DRIVE already shows the cart in DRIVE at its speed, with its box, and moves it from the next one (sp_pickel_steve_cart 358: state 1, vel -2.0, the hitbox at the
// cart's x less 1, pos still 26; it moves at 359). The cart's own act ran before the fighter's status change, so the change calls this; the rider, the set motion and the counters wait for the
// act of the next record (claim ult.pickel.cart-start).
static void cart_attack(World *w, Entity *e, const Entity *o, bool ridden, bool held);
void pk_cart_preview(World *w, Entity *cart, Entity *o)
{
    UltArticle *a = ult_art(cart);
    if (a->status != CS_START) return;
    a->status = CS_DRIVE;
    a->pkw[CW_FLAGS] |= CF_PREVIEW;
    a->pkw[CW_RIDER] = entity_handle(w, o);
    a->pkf[0] = tp(w, o, "speed") * (f32)o->posture.facing;
    cart->posture.facing = o->posture.facing;
    cart->kin.ch[KIN_SELF] = v3(a->pkf[0], 0.0F, 0.0F);
    a->speed[0] = a->pkf[0], a->speed[1] = 0.0F;
    // (no cart_attack here: see ult_pkobj_collide)
}

static void cart_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *o = article_owner(w, e);
    if (!o || o->kind != SM_KIND_FIGHTER) { cart_end(w, e); return; }
    // the body's HP gone (param_trolley hp), or a fall below the stage: it breaks
    if (!cart_body(w, e) || cart_body(w, e)->hp <= 0.0F) { cart_end(w, e); return; }
    const Stage *st = world_stage(w);
    // (a ridden cart goes on below the blast zone until its rider is dead: the game's Steve dies at 500 of sp_pickel_steve_cart_edge with the cart still at -142.9)
    Entity *rider = handle_entity(w, a->pkw[CW_RIDER]);
    if (st && e->posture.pos.y < st->blast.bottom) {
        if (!rider) { cart_end(w, e); return; }
        // the rider is knocked out where it is, before the cart's next move (the game's Steve dies at 500 of sp_pickel_steve_cart_edge, position kept, with the cart still going)
        if (ult_cext(rider)->status != UST_DEAD) ult_change_status(w, rider, UST_DEAD);
        a->pkw[CW_RIDER] = SM_NO_ENTITY;
        rider = NULL;
    }
    if (rider && (rider->kind != SM_KIND_FIGHTER || ult_cext(rider)->status != UST_PK_S_DRIVE)) a->pkw[CW_RIDER] = SM_NO_ENTITY, rider = NULL;
    // DRIVE starts as Steve gets in (RIDE's end): param_trolley speed his way
    if ((a->status == CS_START || (a->pkw[CW_FLAGS] & CF_PREVIEW)) && ult_cext(o)->status == UST_PK_S_DRIVE && ult_cext(o)->pk_cart == entity_handle(w, e)) {
        a->pkw[CW_FLAGS] &= ~CF_PREVIEW;
        a->status = CS_DRIVE;
        a->pkw[CW_NOGRAV] = 1 + (s32)tp(w, o, "frame_no_gravity_on_start");   // (counted from DRIVE: the cart driven off a ledge floats 6 ticks, sp_pickel_steve_cart_edge 418 .. 424; claim ult.pickel.cart-edge)
        a->pkw[CW_RIDER] = entity_handle(w, o);
        a->pkf[0] = tp(w, o, "speed") * (f32)o->posture.facing;
        e->posture.facing = o->posture.facing;
        // the jump is off for param_trolley 0x26203b0ad3 = 9 ticks (DRIVE main @a6240 sets PICKEL_JUMP_DISABLE_FRAME to it, DRIVE exec @a38b0 counts it down, the rider's
        // DRIVE loop @4a150 jumps once it is 0; claim ult.pickel.cart-jump-disable). The 90 of 0x19d783988a is the set motion's hold alone (pkf[2]), native code's.
        a->pkw[CW_JUMPOFF] = (s32)tp(w, o, "0x26203b0ad3");
        a->pkf[2] = tp(w, o, "0x19d783988a");
        // the rider sits in the cart in special_s_set while the jump is off, special_s_drive after (sp_pickel_ground 499, 589; the game's cart sets it: the rider's own
        // main only keeps special_s_drive; claim ult.pickel.cart-set-motion; the set motion's restarts at 513, 529, 570 are not found)
        // (a cart driven off a ledge, no floor under it, gives the rider special_s_drive at once: sp_pickel_steve_cart_edge 419; claim ult.pickel.cart-edge)
        bool floor = pk_floor_below(w, e->posture.pos.x, e->posture.pos.y + 1.0F, 4.0F, -1, &(f32){ 0 });
        if (floor) {
            ult_change_motion(w, o, H("special_s_set"), 0.0F, 1.0F);
            a->pkw[CW_FLAGS] |= CF_SET_MOTION;
        } else if (ult_cext(o)->motion != ult_motion_index(ult_char(w, o), H("special_s_drive"))) {   // (the rider's own DRIVE main has started it already: not again, or its frame stays 0 a record longer, sp_pickel_steve_block 663 .. 665; claim ult.pickel.cart-open)
            ult_change_motion(w, o, H("special_s_drive"), 0.0F, 1.0F);
        }
        rider = o;
    } else if (a->status == CS_START && ult_cext(o)->status != UST_PK_S_RIDE) {
        a->status = CS_DRIVE;   // (he never got in: it drives off empty)
        a->pkw[CW_NOGRAV] = (s32)tp(w, o, "frame_no_gravity_on_start");
        a->pkf[0] = tp(w, o, "speed") * (f32)e->posture.facing;
    }
    // DRIVE exec 0xa38b0: the counters; empty and holding no one, its lifetime runs out
    if (a->pkw[CW_NOGRAV] > 0) a->pkw[CW_NOGRAV]--;
    if (rider && (a->pkw[CW_FLAGS] & CF_SET_MOTION)) {
        if (a->pkf[2] <= 0.0F) {
            a->pkw[CW_FLAGS] &= ~CF_SET_MOTION;
            ult_change_motion(w, rider, H("special_s_drive"), 0.0F, 1.0F);
        } else if (ult_cext(rider)->motion_ended) {
            ult_change_motion(w, rider, H("special_s_set"), 0.0F, 1.0F);
        }
    }
    if (a->pkw[CW_JUMPOFF] > 0) a->pkw[CW_JUMPOFF]--;
    if (a->pkf[2] > 0.0F) a->pkf[2] -= 1.0F;
    if (rider || handle_entity(w, a->pkw[CW_HELD])) a->pkw[CW_LIFE] = (s32)tp(w, o, "lifetime");
    else if (--a->pkw[CW_LIFE] <= 0) { cart_end(w, e); return; }
    // the powered rail (DRIVE loop: the special pressed again, on the ground, the rail not powered, slow enough)
    if (rider && (ult_cext(rider)->pad.trigger & 0x2) && (a->pkw[CW_FLAGS] & CF_GROUND) && a->pkf[3] <= 0.0F &&
        sm_absf(a->pkf[0]) <= tp(w, o, "0x27c11d6af0")) {
        UltExt *ro = ult_ext(rider);
        s32 mat = ro->pk_material[PK_GOLD] > 0 ? PK_GOLD : ro->pk_material[PK_REDSTONE] > 0 ? PK_REDSTONE : PK_NONE;
        if (mat >= 0) {
            pk_sub_material(rider, mat, 1);
            a->pkf[3] = tp(w, o, "0x2948150510");
            a->pkf[0] += tp(w, o, "add_speed_on_powered_rail") * (f32)e->posture.facing;
        }
    }
    a->frame += a->rate;
    script_step(w, e, &e->scripts[0], a->rate, a->frame);
}

// DRIVE's speed (param_trolley): the stick of whoever rides (accel_on_stick toward its push up to
// speed_limit_on_stick, brake_on_stick against it); braking on the rail laid under a ridden cart (brake), off
// the rail (brake_off_rail), in the air (brake_on_air) with gravity; over the limit, stable_brake back; the
// powered rail's push (accel_on_powered_rail up to speed_limit_on_powered_rail).
static void cart_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *o = article_owner(w, e);
    if (!o || a->status != CS_DRIVE) return;
    Entity *rider = handle_entity(w, a->pkw[CW_RIDER]);
    f32 vx = a->pkf[0], vy = a->pkf[1];
    f32 sgn = vx > 0.0F ? 1.0F : vx < 0.0F ? -1.0F : (f32)e->posture.facing;
    f32 sp = sm_absf(vx);
    s32 pushed = 0;   // (the rider's stick: 1 ahead, -1 back)
    bool ground = (a->pkw[CW_FLAGS] & CF_GROUND) != 0;
    if (ground) {
        f32 lim = tp(w, o, "speed_limit");
        if (rider) {
            f32 st = ult_cext(rider)->pad.prev[0] * sgn;   // (the stick of the record before: let go at 400, the cart still gains at 401, sp_pickel_cart_flat; as the Lloid Rocket's ride reads it)
            if (st > 0.2F && sp < tp(w, o, "speed_limit_on_stick")) sp += tp(w, o, "accel_on_stick"), pushed = 1;
            else if (st < -0.2F) sp -= tp(w, o, "brake_on_stick"), pushed = -1;   // (in place of the stable brake over the limit, both 0.05: 2.0 -> 1.95, sp_pickel_cart_coast 323; and with no hold at the limit: 1.5000005 -> 1.4500005, sp_pickel_cart_flat 363)
        }
        // over the speed limit only the stable brake slows it (-0.05 a tick, then it holds the limit a tick); at or under, the brake (sp_pickel_ground 499: 2.0 -> 1.95 .. 1.5, 1.5, 1.49 ..);
        // not while the rider's stick pushes either way: held back it slows by brake_on_stick alone, 0.05 a tick, and ahead it gains accel_on_stick alone, 0.03 (sp_pickel_cart_flat 363 .. 391,
        // 393 .. 401; claim ult.pickel.cart-stop)
        if (sp <= lim && !pushed) sp -= rider ? tp(w, o, "brake") : tp(w, o, "brake_off_rail");
        if (a->pkf[3] > 0.0F) {
            a->pkf[3] -= 1.0F;
            lim = tp(w, o, "speed_limit_on_powered_rail");
            sp += tp(w, o, "accel_on_powered_rail");
        }
        if (sp > lim && pushed >= 0) sp = sp - tp(w, o, "stable_brake") > lim ? sp - tp(w, o, "stable_brake") : lim;
        vy = 0.0F;
    } else {
        // over speed_limit only the stable brake slows it, in the air too (a cart driven off the ledge: 2.0, 1.95 .. 1.5, 1.5, then brake_on_air 1.48: sp_pickel_steve_cart_edge 418 .. 430)
        f32 lim = tp(w, o, "speed_limit");
        if (sp > lim) sp = sp - tp(w, o, "stable_brake") > lim ? sp - tp(w, o, "stable_brake") : lim;
        else sp -= tp(w, o, "brake_on_air");
        if (a->pkw[CW_NOGRAV] <= 0) vy -= tp(w, o, "gravity");
        if (vy < -tp(w, o, "gravity_limit")) vy = -tp(w, o, "gravity_limit");
    }
    if (sp < 0.0F && pushed < 0) {
        // the stick held back takes the cart through zero the other way by the rest of its brake: -0.05, -0.0, then +0.05 (sp_pickel_cart_flat 391 .. 393: from a stop the brake's
        // whole step); it then gains accel_on_stick with the stick ahead of it. Let go, the cart stops and stays with Steve in it (DRIVE for good: 430 .. 999)
        sgn = -sgn, sp = -sp;
    } else if (sp <= 0.0F) {
        sp = 0.0F;
    }
    vx = sp * sgn;
    a->pkf[0] = vx, a->pkf[1] = vy;
    if (vx != 0.0F && !pushed) e->posture.facing = vx > 0.0F ? 1 : -1;   // (driven backward by the stick, the cart keeps its facing until the stick is let go: sp_pickel_cart_flat 393 .. 403)
    e->posture.pos.x += vx;
    e->posture.pos.y += vy;
    e->kin.ch[KIN_SELF] = v3(vx, vy, 0.0F);
    a->speed[0] = vx, a->speed[1] = vy;
}

// The cart's hitbox: on while it runs faster than speed_threshold_no_attack (ridden) / _no_catch (empty), its power
// x attack_mul_on_speed_low .. _high by its speed between speed_threshold_low and _high (DRIVE loop).
static void cart_attack(World *w, Entity *e, const Entity *o, bool ridden, bool held)
{
    UltArticle *a = ult_art(e);
    f32 sp = sm_absf(a->pkf[0]);
    bool on = a->status == CS_DRIVE && !held && sp > tp(w, o, ridden ? "speed_threshold_no_attack" : "speed_threshold_no_catch");
    if (on) {
        f32 lo = tp(w, o, "speed_threshold_low"), hi = tp(w, o, "speed_threshold_high");
        f32 ml = tp(w, o, "attack_mul_on_speed_low"), mh = tp(w, o, "attack_mul_on_speed_high");
        f32 t = hi > lo ? (clampf(sp, lo, hi) - lo) / (hi - lo) : 1.0F;
        // the multiplier runs from 0.8 (not attack_mul_on_speed_low 0.5) at speed_threshold_low to attack_mul_on_speed_high at speed_threshold_high, read off the contact speed of four hits
        // (0.91 / 1.24 / 1.43 / 1.50: damage 10.505 / 13.294 / 14.899 / 15.491 = 9.5 x 1.2 x 1.05 x (0.7059 s + 0.2353) exactly; claim ult.pickel.cart-power)
        (void)ml;
        a->power_mul = 0.8F + (mh - 0.8F) * t;
        bool want_ridden = ridden;
        if (!(a->pkw[CW_FLAGS] & CF_ATTACK) || ((a->pkw[CW_FLAGS] & CF_RIDDEN_SCRIPT) != 0) != want_ridden) {
            hitbox_clear_all(&e->hit);
            ult_article_motion(w, e, "pickel_trolley", ridden ? SCR_CART_RIDDEN : SCR_CART_EMPTY);
            a->pkw[CW_FLAGS] = (a->pkw[CW_FLAGS] | CF_ATTACK) & ~CF_RIDDEN_SCRIPT;
            if (ridden) a->pkw[CW_FLAGS] |= CF_RIDDEN_SCRIPT;
        }
    } else if (a->pkw[CW_FLAGS] & CF_ATTACK) {
        hitbox_clear_all(&e->hit);
        a->pkw[CW_FLAGS] &= ~CF_ATTACK;
    }
}

// The empty cart's catch (its SEARCH, grounded fighters): an Ultimate fighter in its box is held
// (FIGHTER_STATUS_KIND_CATCHED_PICKEL_TROLLEY); another game's isn't (divergence ult.pickel.cart-catch).
static void cart_catch(World *w, Entity *e, const Entity *o)
{
    UltArticle *a = ult_art(e);
    if (handle_entity(w, a->pkw[CW_HELD]) || handle_entity(w, a->pkw[CW_RIDER]) || !(a->pkw[CW_FLAGS] & CF_GROUND)) return;
    if (sm_absf(a->pkf[0]) <= tp(w, o, "speed_threshold_no_catch") || a->status != CS_DRIVE) return;
    f32 half = ult_vl(w, o, "map_collision_trolley", "half_width");
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *f = &w->entities[i];
        if (f == o || f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_ULTIMATE || f->situation != SM_GROUND) continue;
        if (f->fighter.port == o->fighter.port) continue;
        UltExt *fx = ult_ext(f);
        if (!fx->in_play || fx->captured || ult_reviving(f) || f->hit.body.state != SM_HURT_NORMAL) continue;
        if (fx->status == UST_CATCHED_PICKEL_TROLLEY || fx->status == UST_DEAD) continue;
        f32 dx = f->posture.pos.x - e->posture.pos.x, dy = f->posture.pos.y - e->posture.pos.y;
        if (sm_absf(dx) > half || dy < -2.0F || dy > 8.0F) continue;
        a->pkw[CW_HELD] = entity_handle(w, f);
        fx->catched_by = entity_handle(w, e);
        ult_change_status(w, f, UST_CATCHED_PICKEL_TROLLEY);
        hitbox_clear_all(&e->hit);
        a->pkw[CW_FLAGS] &= ~CF_ATTACK;
        return;
    }
}

static void cart_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *o = article_owner(w, e);
    if (!o) return;
    Vec3 p0 = e->posture.pos_prev, p = e->posture.pos;
    bool ground = (a->pkw[CW_FLAGS] & CF_GROUND) != 0;
    // walls: it bounces back (speed_x_mul_on_wall; in the air _air)
    f32 half = ult_vl(w, o, "map_collision_trolley", "half_width"), up = ult_vl(w, o, "map_collision_trolley", "up");
    f32 sgn = a->pkf[0] >= 0.0F ? 1.0F : -1.0F;
    if (a->pkf[0] != 0.0F && pk_blocked(w, (Vec2){ p0.x, p0.y + 0.5F * up }, (Vec2){ p.x + sgn * half, p.y + 0.5F * up }, a->pkw[CW_BODY] - 1)) {
        p.x = p0.x;
        a->pkf[0] = -a->pkf[0] * tp(w, o, ground ? "speed_x_mul_on_wall" : "speed_x_mul_on_wall_air");
    }
    // the floor: landing (add_speed_on_landing its way), following it, driving off it (a little hop)
    f32 fy;
    f32 lift = cart_lift(w, o);   // (its origin rides `lift` above the floor: the ground point is `down` below it)
    if (ground) {
        if (pk_floor_below(w, p.x, p.y - lift + 2.0F, 4.0F, a->pkw[CW_BODY] - 1, &fy)) {
            p.y = fy + lift;
        } else {
            ground = false;
            a->pkf[1] = tp(w, o, "speed_y_on_cliff_jump");
            a->pkf[0] *= tp(w, o, "speed_x_mul_on_cliff_jump");
        }
    } else if (a->pkf[1] <= 0.0F && pk_floor_below(w, p.x, p0.y - lift + 0.5F, p0.y - p.y + 1.0F, a->pkw[CW_BODY] - 1, &fy) && fy + lift >= p.y - 0.01F) {
        p.y = fy + lift;
        ground = true;
        a->pkf[1] = 0.0F;
        f32 s = a->pkf[0] != 0.0F ? (a->pkf[0] > 0.0F ? 1.0F : -1.0F) : (f32)e->posture.facing;
        a->pkf[0] += tp(w, o, "add_speed_on_landing") * s;
    }
    a->pkw[CW_FLAGS] = ground ? (a->pkw[CW_FLAGS] | CF_GROUND) : (a->pkw[CW_FLAGS] & ~CF_GROUND);
    e->situation = ground ? SM_GROUND : SM_AIR;
    e->posture.pos = p;
    if (cart_body(w, e)) piece_place(w, a->pkw[CW_BODY] - 1, SM_GAME_ULTIMATE, (Vec2){ p.x, p.y - lift });
    // whoever rides it or is held in it goes with it
    Entity *rider = handle_entity(w, a->pkw[CW_RIDER]);
    if (rider) {
        rider->posture.pos = v3(p.x, p.y, rider->posture.pos.z);
        rider->posture.facing = e->posture.facing;
        if (rider->situation != SM_AIR) ult_set_situation(w, rider, SM_AIR);   // (the game's rider is in the air all through the ride, on the ground too: sp_pickel_ground 482 ..)
    }
    Entity *held = handle_entity(w, a->pkw[CW_HELD]);
    if (held && (held->kind != SM_KIND_FIGHTER || ult_cext(held)->status != UST_CATCHED_PICKEL_TROLLEY)) a->pkw[CW_HELD] = SM_NO_ENTITY, held = NULL;
    if (held) held->posture.pos = v3(p.x, p.y + 2.0F, held->posture.pos.z);
    cart_catch(w, e, o);
    cart_attack(w, e, o, rider != NULL, handle_entity(w, a->pkw[CW_HELD]) != NULL);
}

// --- the anvil (FORGE) -------------------------------------------------------------------------------------------
// pkw: 0 rider, 1 state (0 FALL, 1 WAIT), 2 wait frames left, 3 its top piece + 1, 4 that piece's serial; pkf: 0 speed y.
enum { FW_RIDER, FW_STATE, FW_WAIT, FW_TOP, FW_TOP_SERIAL };

Entity *pk_forge_of(World *w, Entity *e)
{
    Entity *f = handle_entity(w, ult_cext(e)->pk_forge);
    return f && f->kind == SM_KIND_ARTICLE && f->art.kind == ULT_WK_PICKEL_FORGE && !ult_cart(f)->ended &&
                   ult_cart(f)->pkw[FW_RIDER] == entity_handle(w, e) ? f : NULL;
}

// A falling anvil carrying this fighter (its rider, the anvil not yet landed): forge_collide places him, the ground pass leaves him be.
bool pk_forge_carries(World *w, const Entity *e)
{
    EntityHandle h = entity_handle(w, e);
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *f = &w->entities[i];
        if (f->kind == SM_KIND_ARTICLE && f->art.kind == ULT_WK_PICKEL_FORGE && !ult_cart(f)->ended && ult_cart(f)->pkw[FW_RIDER] == h && ult_cart(f)->pkw[FW_STATE] == 0) return true;
    }
    return false;
}

void pk_forge_leave(World *w, Entity *forge)
{
    UltArticle *a = ult_art(forge);
    a->pkw[FW_RIDER] = SM_NO_ENTITY;
    if (a->pkw[FW_STATE] == 0) ult_article_motion(w, forge, "pickel_forge", SCR_FORGE_FALL);
}

static Entity *forge_spawn(World *w, Entity *o)
{
    Entity *e = spawn_weapon(w, o, ULT_WK_PICKEL_FORGE, SM_ARTF_PIERCE);
    if (!e) return NULL;
    UltArticle *a = ult_art(e);
    f32 h = ult_vl(w, o, "map_collision_forge", "up");
    e->posture.pos = e->posture.pos_prev = v3(o->posture.pos.x, o->posture.pos.y - h, 0.0F);
    a->pkw[FW_RIDER] = entity_handle(w, o);
    // (the anvil is thrown UP at init_speed_y and slows by accel_y a tick before it falls: 1.2, 0.9, 0.6, 0.3, 0, then down to speed_y_max; one made with the floor less than h under Steve is
    // pushed up onto it: item 568 at y 1.2103 = floor + 1.2 in its first record, sp_pickel_steve_air 937; claim ult.w52d.anvil-rise)
    a->pkf[0] = ult_vl(w, o, "param_forge", "init_speed_y");
    f32 fl;
    if (pk_floor_below(w, e->posture.pos.x, o->posture.pos.y, 1000.0F, -1, &fl) && fl + 0.01F > e->posture.pos.y)
        e->posture.pos.y = e->posture.pos_prev.y = fl + 0.01F;   // (the height fighters stand at)
    // (its first step is the tick it is made in: 1.2 in the first record, forge_move goes on from there)
    a->pkf[0] -= ult_vl(w, o, "param_forge", "accel_y");
    e->posture.pos.y += a->pkf[0];
    a->speed[1] = a->pkf[0];
    ult_article_motion(w, e, "pickel_forge", SCR_FORGE_RISE);
    a->frame = 1.0F;   // (the first record shows frame 1; its life param_forge life 120 counts down from the record after: 119 there, and it goes with the last)
    a->status = 1;
    a->life = 119;
    a->init_life = (s32)ult_vl(w, o, "param_forge", "life");
    // its body: shown while it falls (no lines), a floor once it lands
    PieceDesc d;
    memset(&d, 0, sizeof d);
    d.pos = (Vec2){ e->posture.pos.x, e->posture.pos.y };
    d.size = (Vec2){ 2.0F * ult_vl(w, o, "map_collision_forge", "half_width"), h };
    d.flags = SM_PIECEF_NOTOP;
    d.kind = PK_PIECE_ANVIL;
    s32 slot = piece_spawn(w, entity_index(w, o), SM_GAME_ULTIMATE, &d);
    if (slot >= 0) a->pkw[FW_TOP] = slot + 1, a->pkw[FW_TOP_SERIAL] = (s32)piece_at(w, slot)->serial;
    return e;
}

static void forge_end(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    // (the item is gone in its last record, its floor a record longer: Steve stands on it through 1057 of sp_pickel_steve_air and falls at 1058; claim ult.w52d.anvil-rise. The piece's step removes it)
    Piece *top = a->pkw[FW_TOP] > 0 ? pk_piece(w, a->pkw[FW_TOP] - 1, (u32)a->pkw[FW_TOP_SERIAL]) : NULL;
    if (top && a->pkw[FW_STATE] != 2) top->words[3] = 2;
    else if (top) piece_destroy(w, a->pkw[FW_TOP] - 1);
    a->pkw[FW_TOP] = 0;
    a->ended = 1;
}

static void forge_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *o = article_owner(w, e);
    if (!o) { forge_end(w, e); return; }
    const Stage *st = world_stage(w);
    if (st && e->posture.pos.y < st->blast.bottom) { forge_end(w, e); return; }
    if (a->pkw[FW_STATE] != 2 && --a->life < 0) { forge_end(w, e); return; }
    if (a->pkw[FW_STATE] == 3) {   // landed: WAIT, game_wait's shockwave, its top a floor (fighters stand on it); Steve lands on it
        f32 h = ult_vl(w, o, "map_collision_forge", "up");
        e->situation = SM_GROUND;
        a->pkw[FW_STATE] = 1;
        a->status = 0;
        a->pkw[FW_WAIT] = (s32)ult_vl(w, o, "param_forge", "wait_frame");
        a->speed[1] = a->pkf[0] = 0.0F;
        hitbox_clear_all(&e->hit);
        ult_article_motion(w, e, "pickel_forge", SCR_FORGE_WAIT);
        if (a->pkw[FW_TOP] > 0 && pk_piece(w, a->pkw[FW_TOP] - 1, (u32)a->pkw[FW_TOP_SERIAL])) {
            piece_place(w, a->pkw[FW_TOP] - 1, SM_GAME_ULTIMATE, (Vec2){ e->posture.pos.x, e->posture.pos.y - 0.01F });
            piece_set_flags(w, a->pkw[FW_TOP] - 1, SM_PIECEF_PASS);
        }
        Entity *rider = handle_entity(w, a->pkw[FW_RIDER]);
        if (rider && rider->kind == SM_KIND_FIGHTER && ult_cext(rider)->status == UST_PK_ATTACK_AIR_LW_LOOP) {
            a->pkw[FW_RIDER] = SM_NO_ENTITY;
            ult_ext(rider)->pk_forge = SM_NO_ENTITY;
            ult_set_situation(w, rider, SM_GROUND);
            ult_change_status(w, rider, UST_LANDING_ATTACK_AIR);
            rider->posture.pos.y = e->posture.pos.y + h + 0.01F;
        }
        a->frame += a->rate;
        script_step(w, e, &e->scripts[0], a->rate, a->frame);
        return;
    }
    if (a->pkw[FW_STATE] == 2 && --a->pkw[FW_WAIT] <= 0) { forge_end(w, e); return; }
    // (the down air's anvil lives its life param (120 ticks from its making: item 568 gone at 1057 from 937, sp_pickel_steve_air), standing or not)
    // (the rise's script raises UPDATE_ATTACK at its frame 8 and the fall attack takes over a record later, its frame running on: 945 shows the 18% boxes at frame 9)
    if (a->pkw[FW_STATE] == 0 && a->motion == SCR_FORGE_RISE && a->frame >= 8.0F) {
        f32 fr = a->frame;
        ult_article_motion(w, e, "pickel_forge", SCR_FORGE_RIDE);
        a->frame = fr;
    }
    a->frame += a->rate;
    script_step(w, e, &e->scripts[0], a->rate, a->frame);
}

static void forge_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *o = article_owner(w, e);
    if (!o || a->pkw[FW_STATE] == 1 || a->pkw[FW_STATE] == 3 || (a->pkw[FW_STATE] == 2 && e->situation == SM_GROUND)) return;
    a->pkf[0] -= ult_vl(w, o, "param_forge", "accel_y");
    if (a->pkf[0] < -ult_vl(w, o, "param_forge", "speed_y_max")) a->pkf[0] = -ult_vl(w, o, "param_forge", "speed_y_max");
    e->posture.pos.y += a->pkf[0];
    a->speed[1] = a->pkf[0];
    e->kin.ch[KIN_SELF] = v3(0.0F, a->pkf[0], 0.0F);
}

static void forge_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *o = article_owner(w, e);
    if (!o) return;
    f32 h = ult_vl(w, o, "map_collision_forge", "up");
    if (a->pkw[FW_STATE] == 2) {   // the down throw's: it lands and lies there
        f32 ty;
        if (pk_floor_below(w, e->posture.pos.x, e->posture.pos_prev.y + 0.5F, e->posture.pos_prev.y - e->posture.pos.y + 1.0F, -1, &ty) &&
            ty >= e->posture.pos.y - 0.01F)
            e->posture.pos.y = ty, a->pkf[0] = a->speed[1] = 0.0F, e->situation = SM_GROUND;
        return;
    }
    Entity *rider = handle_entity(w, a->pkw[FW_RIDER]);
    // (the rider: Steve in the down air's START / LOOP / END, or in a jump squat taken on it, until he leaves the ground)
    if (rider) {
        s32 rs = rider->kind == SM_KIND_FIGHTER ? ult_cext(rider)->status : -1;
        bool on = rs == UST_PK_ATTACK_AIR_LW_START || rs == UST_PK_ATTACK_AIR_LW_LOOP || rs == UST_PK_ATTACK_AIR_LW_END || (rs == UST_JUMP_SQUAT && rider->situation == SM_GROUND);
        if (!on) {
            pk_forge_leave(w, e);
            rider = NULL;
        }
    }
    if (a->pkw[FW_STATE] == 3) return;   // (touched: the next tick's act makes it wait)
    // its first record stands h + the first rise under where Steve is after this tick's move (the game's 1.41 = 10.207 - 10 + 1.2 at 412 of the
    // 2026-12-08 check of a down air off the ledge; made from his place before the move it stood 0.77 high); the floor push as forge_spawn's
    if (rider && a->born == w->tick && a->pkw[FW_STATE] == 0) {
        f32 fl, y0 = rider->posture.pos.y - h;
        if (pk_floor_below(w, e->posture.pos.x, rider->posture.pos.y, 1000.0F, -1, &fl) && fl + 0.01F > y0) y0 = fl + 0.01F;
        e->posture.pos_prev.y = y0;
        e->posture.pos.y = y0 + a->pkf[0];
    }
    f32 fy;
    if (a->pkw[FW_STATE] == 0 && pk_floor_below(w, e->posture.pos.x, e->posture.pos_prev.y + 0.5F, e->posture.pos_prev.y - e->posture.pos.y + 1.0F, -1, &fy) &&
        fy >= e->posture.pos.y - 0.01F) {
        // touched the floor: the anvil stands on it (still in its fall status, its speed unchanged, not yet on the ground); the record after it waits and Steve, in LOOP, lands
        // (sp_pickel_steve_air 945: item 568 at the floor with vel -1.2 and state 1, Steve ATTACK_AIR_LW_LOOP, START's motion over; 946: WAIT, Steve LANDING_ATTACK_AIR;
        // claim ult.w52d.anvil-rise)
        e->posture.pos.y = fy + 0.01F;
        a->pkw[FW_STATE] = 3;
        if (rider) rider->posture.pos = v3(e->posture.pos.x, e->posture.pos_prev.y + h + 0.01F, rider->posture.pos.z);
        return;
    }
    if (a->pkw[FW_TOP] > 0 && pk_piece(w, a->pkw[FW_TOP] - 1, (u32)a->pkw[FW_TOP_SERIAL]))
        piece_place(w, a->pkw[FW_TOP] - 1, SM_GAME_ULTIMATE, (Vec2){ e->posture.pos.x, e->posture.pos.y });
    // Steve lands on it the record after it is made and stands where it stood the record before (sp_pickel_steve_air 938: 11.22 = the anvil's 1.2103 of 937 + 10.01), on the ground with his
    // jumps back and his gravity speed running on (-0.84, -0.91 ..); claim ult.w52d.anvil-rise
    if (rider && a->born != w->tick) {
        rider->posture.pos = v3(e->posture.pos.x, e->posture.pos_prev.y + h + 0.01F, rider->posture.pos.z);   // (+ the margin he stands above a floor by)
        if (rider->situation != SM_GROUND) ult_set_situation(w, rider, SM_GROUND);
    }
}

// --- the down tilt's fire and the down smash's lava (FIRE, MELT) ------------------------------------------------
// game_attacklw3 / game_attacklw4 generate them (FIGHTER_PICKEL_GENERATE_ARTICLE_FIRE / _MELT; the down smash two, its
// STATUS_ATTACK_FLOAT_ATTACK_LW4_MELT_LR 1 then -1: forward, then back). Their statuses are main's (no lua2cpp agent
// code): they drop to the floor (param_fire / param_melt accel_y to speed_y_max) and their game script hits
// (pickel_fire / pickel_melt game_attacklw3 / game_attacklw4) until its last event (fire frame 45, lava 15; claim
// ult.pickel.fire-melt). Where they appear isn't read: under the hand on their side (the flint's, the bucket's: HaveR / HaveL;
// divergence ult.pickel.fire-melt-pos).
// pkw: 0 frames left, 1 landed; pkf: 0 speed y.
enum { DW_LEFT, DW_LANDED };

static Entity *drop_spawn(World *w, Entity *o, s32 kind, const char *agent, u64 script, s32 frames, s32 lr)
{
    Entity *e = spawn_weapon(w, o, kind, SM_ARTF_PIERCE);
    if (!e) return NULL;
    UltArticle *a = ult_art(e);
    // the hand on its side (the front one for the fire and the forward lava, the back one for the other)
    Vec3 jr, jl;
    f32 x = o->posture.pos.x, y = o->posture.pos.y;
    if (ult_joint_world(w, o, H("haver"), &jr) && ult_joint_world(w, o, H("havel"), &jl)) {
        bool r = (jr.x - jl.x) * (f32)lr > 0.0F;
        x = r ? jr.x : jl.x;
        f32 jy = r ? jr.y : jl.y;
        y = jy > y ? jy : y;
    }
    e->posture.pos = e->posture.pos_prev = v3(x, y, 0.0F);
    e->posture.facing = lr;
    a->pkw[DW_LEFT] = frames;
    a->pkf[0] = 0.0F;
    if (kind == ULT_WK_PICKEL_MELT) {   // the lava stands on the floor at Steve + param_private melt_offset_x_front (9) / _back (-9) along his facing, + melt_offset_y (-0.01):
        // the game's 577 at -44.06 and -26.06 (Steve at -35.06 facing left), y 0.01, from their first record on, not moving (sp_pickel_steve_smash 628, 660)
        bool front = lr == o->posture.facing;
        f32 lx = o->posture.pos.x + ult_vl(w, o, "param_private", front ? "melt_offset_x_front" : "melt_offset_x_back") * (f32)o->posture.facing;
        f32 ly = o->posture.pos.y + ult_vl(w, o, "param_private", front ? "melt_offset_y_front" : "melt_offset_y_back");
        f32 fy;
        if (pk_floor_below(w, lx, o->posture.pos.y + 0.5F, 12.0F, -1, &fy)) {
            ly = fy + 0.01F;   // (listed at the height fighters stand at)
            e->situation = SM_GROUND;
            a->pkw[DW_LANDED] = 1;
        }
        e->posture.pos = e->posture.pos_prev = v3(lx, ly, 0.0F);
    }
    if (kind == ULT_WK_PICKEL_FIRE) a->stale_fix = 1.05F;   // (the flame's hits are always fresh: 1.008 = 0.8 x 1.05 x 1.2 at 482, 491 and 500 of sp_pickel_steve_tnt_fire; claim ult.pickel.fire-box-side)
    if (kind == ULT_WK_PICKEL_FIRE) {   // the flame stands on the floor 14 ahead of Steve in its first record (sp_pickel_steve_tntfar_fire 432: 36 -> 22; _tnt_fire 482: -20.57 -> -34.57; claim ult.pickel.fire-push)
        f32 fy;
        f32 fx = o->posture.pos.x + 14.0F * (f32)lr;
        if (pk_floor_below(w, fx, o->posture.pos.y + 0.5F, 12.0F, -1, &fy)) {
            e->posture.pos = e->posture.pos_prev = v3(fx, fy + 0.01F, o->posture.pos.z > 0.1F ? o->posture.pos.z - 0.1F : 0.0F);   // (its z is Steve's of the record after: his z closes on 0 by 0.1 a record)   // (listed at the height fighters stand at, 0.01026)
            e->situation = SM_GROUND;
            a->pkw[DW_LANDED] = 1;
        }
    }
    ult_article_motion(w, e, agent, script);
    return e;
}

static Entity *fire_spawn(World *w, Entity *o)
{
    return drop_spawn(w, o, ULT_WK_PICKEL_FIRE, "pickel_fire", SCR_FIRE, 45, o->posture.facing);
}

static Entity *melt_spawn(World *w, Entity *o)
{
    s32 lr = ult_cext(o)->pk_melt_lr < 0.0F ? -o->posture.facing : o->posture.facing;
    return drop_spawn(w, o, ULT_WK_PICKEL_MELT, "pickel_melt", SCR_MELT, 15, lr);
}

// --- the up smash's magma block (STUFF) ---------------------------------------------------------------------------
// game_attackhi4 generates FIGHTER_PICKEL_GENERATE_ARTICLE_STUFF at frame 8 (with the fighter's own 1% launcher) and removes it at 22 (ArticleModule::remove_exist). Its agent
// (hash40 0x11b8e44647, pickel_meltobject) has its own game_attackhi4: two rapid fire boxes on its top, 0.4% at 366 (9.75 up) and 113 (3.25 up), rehit 6, that hold the
// launched fighter for the swing at 22 (sp_pickel_steve_pt1231_usmash: Fox, hit at 408, takes 0.504 at 414, 420, 427, 434, 441, 447 and the 14% at 454; without the block he drifts
// out before it, the players' "the up smash misses half the time"). It stands 20 above Steve (param_stuff meltobject_offset_y: its boxes' hits fit Fox's hurtboxes at 414 and 420 only there) and
// is not listed in the game's items. Claim ult.pickel.stuff-hits
#define SCR_STUFF_HI4 0x0e6dd834baull   // pickel_meltobject game_attackhi4

static Entity *stuff_spawn(World *w, Entity *o)
{
    if (ult_ext(o)->status != UST_ATTACK_HI4) return NULL;   // (its other users, the appeals and the final, are left: only the up smash's block hits)
    Entity *e = spawn_weapon(w, o, ULT_WK_PICKEL_STUFF, SM_ARTF_PIERCE);
    if (!e) return NULL;
    UltArticle *a = ult_art(e);
    // (the block is up at param_stuff meltobject_offset_x / _y (0, 20) from his feet: Fox's hurtboxes meet its boxes there at 414 and 420 and not at 413, where a block at his feet would
    // miss both; the offset is read as the article's place, not only the mesh's)
    e->posture.pos = e->posture.pos_prev = v3(o->posture.pos.x + ult_vl(w, o, "param_stuff", "meltobject_offset_x") * (f32)o->posture.facing,
                                              o->posture.pos.y + ult_vl(w, o, "param_stuff", "meltobject_offset_y"), 0.0F);
    e->posture.facing = o->posture.facing;
    a->stale_fix = 1.05F;   // (always fresh, as the flame: 0.504 = 0.4 x 1.05 x 1.2)
    ult_article_motion(w, e, "pickel_meltobject", SCR_STUFF_HI4);
    return e;
}

static void stuff_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *o = article_owner(w, e);
    if (!o || ult_ext(o)->status != UST_ATTACK_HI4) { a->ended = 1; return; }   // (the status's end takes it with the move: a hit or a cancel before frame 22)
    if (a->hitlag > 0) { a->hitlag--; return; }
    hitbox_tick_records(&e->hit);
    a->frame += a->rate;
    script_step(w, e, &e->scripts[0], a->rate, a->frame);
}

static const char *drop_param(const Entity *e) { return e->art.kind == ULT_WK_PICKEL_FIRE ? "param_fire" : "param_melt"; }

static void drop_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (!article_owner(w, e) || --a->pkw[DW_LEFT] < 0) { a->ended = 1; return; }
    if (a->hitlag > 0) { a->hitlag--; return; }   // (a hit's stop: the script and the rehit counters wait, the life runs on; it was hit on a piece (the TNT), ult.pickel.fire-push)
    hitbox_tick_records(&e->hit);   // (the rapid hits' rehit rate: ATTACK's rehit 6 / 2)
    a->frame += a->rate;
    script_step(w, e, &e->scripts[0], a->rate, a->frame);
}

static void drop_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *o = article_owner(w, e);
    if (!o || a->pkw[DW_LANDED]) return;
    a->pkf[0] -= ult_vl(w, o, drop_param(e), "accel_y");
    f32 mx = ult_vl(w, o, drop_param(e), "speed_y_max");
    if (a->pkf[0] < -mx) a->pkf[0] = -mx;
    e->posture.pos.y += a->pkf[0];
    a->speed[1] = a->pkf[0];
}

static void drop_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    f32 fy;
    if (a->pkw[DW_LANDED]) return;
    if (pk_floor_below(w, e->posture.pos.x, e->posture.pos_prev.y + 0.5F, e->posture.pos_prev.y - e->posture.pos.y + 1.0F, -1, &fy) &&
        fy >= e->posture.pos.y - 0.01F) {
        e->posture.pos.y = fy;
        e->situation = SM_GROUND;
        a->pkw[DW_LANDED] = 1;
        a->speed[1] = a->pkf[0] = 0.0F;
    }
}

// --- the down throw's anvil (THROW main 0x76600: FORGE_GENERATE_ENABLE with check_material_attack_air_lw_generate's
// iron, which it spends; game_throwlw removes it at frame 38). It falls on the held fighter for show: the throw's own
// ATTACK_ABS does the damage (its forge's hitboxes aren't run: divergence ult.pickel.throw-anvil).
void pk_throw_forge(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    s32 need = (s32)ult_vl(w, e, "param_private", "0x188e0b0db2");
    if (x->pk_material[PK_IRON] < (need > 0 ? need : 1)) return;
    Entity *f = spawn_weapon(w, e, ULT_WK_PICKEL_FORGE, SM_ARTF_PIERCE);
    if (!f) return;
    pk_sub_material(e, PK_IRON, need > 0 ? need : 1);
    UltArticle *a = ult_art(f);
    Vec3 t = x->throw_joint;
    f->posture.pos = f->posture.pos_prev = v3(t.x, t.y + 25.0F, 0.0F);
    a->pkw[FW_RIDER] = SM_NO_ENTITY;
    a->pkw[FW_STATE] = 2;   // (the throw's: falls to the floor, no scripts)
    a->pkw[FW_WAIT] = 33;
}

// --- the article phases (ult_article.c dispatches Steve's kinds here) ----------------------------------------

Entity *ult_pkobj_generate(World *w, Entity *owner, s32 article_id)
{
    if (article_id == ULT_PICKEL_ARTICLE_TROLLEY) return cart_spawn(w, owner);
    if (article_id == ULT_PICKEL_ARTICLE_FORGE) return forge_spawn(w, owner);
    if (article_id == ULT_PICKEL_ARTICLE_FIRE) return fire_spawn(w, owner);
    if (article_id == ULT_PICKEL_ARTICLE_MELT) return melt_spawn(w, owner);
    if (article_id == ULT_PICKEL_ARTICLE_STUFF) return stuff_spawn(w, owner);
    return NULL;
}

void ult_pkobj_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born == w->tick) return;   // (made this frame: it starts on the next)
    a->status_frame++;
    if (e->art.kind == ULT_WK_PICKEL_TROLLEY && a->hitlag > 0) {   // its own hit stop: nothing advances, the rider with it (claim ult.pickel.cart-hitlag)
        a->hitlag--;
        a->frozen = 1;
        return;
    }
    if (e->art.kind == ULT_WK_PICKEL_TROLLEY) a->frozen = 0;
    if (e->art.kind == ULT_WK_PICKEL_TROLLEY) cart_act(w, e);
    else if (e->art.kind == ULT_WK_PICKEL_FORGE) forge_act(w, e);
    else if (e->art.kind == ULT_WK_PICKEL_FIRE || e->art.kind == ULT_WK_PICKEL_MELT) drop_act(w, e);
    else if (e->art.kind == ULT_WK_PICKEL_STUFF) stuff_act(w, e);
    else if (e->art.kind == ULT_WK_PICKEL_BLAST) {
        if (a->life > 0 && --a->life <= 0) {   // its boxes' 3 records over
            hitbox_clear_all(&e->hit);
            if (!a->pkw[1]) a->ended = 1;
        }
        // the item's large smoke goes on puffing where it stood (ult.pickel.tnt-smoke); the requester is Steve, as for the TNT's other puffs
        const s32 si = a->pkw[2] - 1;
        if (a->pkw[1] && si >= 0 && si < w->nentities && a->status_frame % 4 == 2)
            tnt_smoke_at(w, &w->entities[si], (Vec2){ e->posture.pos.x, e->posture.pos.y - 0.5F * PK_TNT_H }, true);
        if (a->pkw[1] && a->status_frame >= (u32)a->pkw[1]) a->ended = 1;
    }
}

void ult_pkobj_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born == w->tick) return;
    if (e->art.kind == ULT_WK_PICKEL_TROLLEY && a->frozen) return;
    if (e->art.kind == ULT_WK_PICKEL_TROLLEY) cart_move(w, e);
    else if (e->art.kind == ULT_WK_PICKEL_FORGE) forge_move(w, e);
    else if (e->art.kind == ULT_WK_PICKEL_FIRE || e->art.kind == ULT_WK_PICKEL_MELT) drop_move(w, e);
}

void ult_pkobj_collide(World *w, Entity *e)
{
    if (e->art.kind == ULT_WK_PICKEL_TROLLEY) cart_collide(w, e);
    else if (e->art.kind == ULT_WK_PICKEL_FORGE) forge_collide(w, e);
    else if (e->art.kind == ULT_WK_PICKEL_FIRE || e->art.kind == ULT_WK_PICKEL_MELT) drop_collide(w, e);
}

// the cart plays no motion until it hits something (the trace's anim_frame)
f32 ult_pkobj_anim_frame(const Entity *e)
{
    const UltArticle *a = ult_cart(e);
    if (e->art.kind == ULT_WK_PICKEL_FORGE) return a->pkw[FW_STATE] == 1 ? 1.0F : a->frame;   // (the anvil's wait shows frame 1 all through, sp_pickel_steve_air 946 ..)
    return e->art.kind == ULT_WK_PICKEL_TROLLEY && !(a->pkw[CW_FLAGS] & CF_HIT_ANIM) ? 0.0F : a->frame;
}

// (only the ridden cart takes the stop; the empty cart's hit on a fighter in front of it goes on into its catch, frontend_pickel: the recordings have no empty-cart hit)
// The outcomes: the cart and the anvil go through what they hit (a shield turns the cart round, slower:
// speed_on_reflected's way); the blast just ends.
void ult_pkobj_late(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    u32 out = e->art.outcome;
    if (e->art.kind == ULT_WK_PICKEL_TROLLEY && (out & (SM_AOUT_SHIELD | SM_AOUT_REFLECT))) {
        Entity *o = article_owner(w, e);
        f32 s = a->pkf[0] > 0.0F ? -1.0F : 1.0F;
        a->pkf[0] = s * (o ? tp(w, o, "speed_on_reflected") : 2.0F) * 0.5F;
        if (out & SM_AOUT_REFLECT) article_take_reflect(w, e);
    }
    // a hit on a fighter stops the cart for the hit's frames (the trace: hitlag 12 at the hit's record, 11, 10 .. while it stands; the victim's stop less the record it was made on)
    if (ult_pkobj_ridden(e) && (out & SM_AOUT_HIT) && a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER) {
        const UltDamageLog *l = &ult_cext(&w->entities[a->hit_victim])->dlog;
        if (l->attacker == (s8)entity_index(w, e) && l->hitstop > 0) {
            a->hitlag = l->hitstop - 1;
            a->frame = 0.0F;   // (its motion starts over at the hit and plays from the record after the stop: anim_frame 0 until then, 1, 2 .. after; sp_pickel_steve_cart 395 .. 408)
            a->pkw[CW_FLAGS] |= CF_HIT_ANIM;
        }
    }
    // the block's hit stops it with its victim and its owner: its rehit count waits the tick (the game's 420, 427, 434: seven apart after a stop, six after the reactionless first contact)
    if (e->art.kind == ULT_WK_PICKEL_STUFF && (out & SM_AOUT_HIT) && a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER) {
        const UltDamageLog *l = &ult_cext(&w->entities[a->hit_victim])->dlog;
        if (l->attacker == (s8)entity_index(w, e) && l->hitstop > 0) a->hitlag = l->hitstop - 1;
    }
    if (a->ended && e->art.kind == ULT_WK_PICKEL_TROLLEY) cart_end(w, e);
    if (a->ended && e->art.kind == ULT_WK_PICKEL_FORGE) forge_end(w, e);
}

// --- held in a cart (FIGHTER_STATUS_KIND_CATCHED_PICKEL_TROLLEY; lua2cpp_common status_CatchedPickelTrolley 0x34da0) ---
// Held at the cart's top, mashing out: catch_time + damage x catch_time_add_by_damage (at least
// catch_time_min_by_one_pattern), catch_time_decrease a frame and catch_time_dec_by_clatter a press; out ->
// CAPTURE_JUMP (ours: a fall with a hop), the cart gone -> FALL.

void pk_catched_enter(World *w, Entity *v)
{
    UltExt *x = ult_ext(v);
    Entity *cart = handle_entity(w, x->catched_by);
    ult_change_kinetic(w, v, 54);   // RESET (the cart places it)
    ult_change_motion(w, v, H("fall"), 0.0F, 0.0F);
    f32 t = 60.0F;
    if (cart) {
        t = tp(w, cart, "catch_time") + v->fighter.percent * tp(w, cart, "catch_time_add_by_damage");
        if (t < tp(w, cart, "catch_time_min_by_one_pattern")) t = tp(w, cart, "catch_time_min_by_one_pattern");
    }
    x->catch_clatter = t;
}

void pk_catched_main(World *w, Entity *v)
{
    UltExt *x = ult_ext(v);
    Entity *cart = handle_entity(w, x->catched_by);
    if (!cart || cart->art.kind != ULT_WK_PICKEL_TROLLEY || ult_cart(cart)->ended || ult_cart(cart)->pkw[CW_HELD] != entity_handle(w, v)) {
        ult_request_status(v, UST_FALL);
        return;
    }
    x->catch_clatter -= tp(w, cart, "catch_time_decrease");
    if ((x->pad.trigger & 0x1F) || x->pad.flick[0] == 0 || x->pad.flick[1] == 0) x->catch_clatter -= tp(w, cart, "catch_time_dec_by_clatter");
    if (x->catch_clatter <= 0.0F) {
        ult_art(cart)->pkw[CW_HELD] = SM_NO_ENTITY;
        ult_set_situation(w, v, SM_AIR);
        ult_request_status(v, UST_FALL);
        x->catched_by = SM_NO_ENTITY;
    }
}

void pk_catched_exit(World *w, Entity *v)
{
    UltExt *x = ult_ext(v);
    Entity *cart = handle_entity(w, x->catched_by);
    if (cart && cart->kind == SM_KIND_ARTICLE && ult_cart(cart)->pkw[CW_HELD] == entity_handle(w, v)) ult_art(cart)->pkw[CW_HELD] = SM_NO_ENTITY;
    x->catched_by = SM_NO_ENTITY;
    // (out of the cart: a little hop, CAPTURE_JUMP's)
    if (v->situation == SM_AIR) x->en[ULT_KE_GRAVITY].speed[1] = 1.5F;
}

// --- the pieces' rules (GameModule.piece: app::pickelobject and his other pieces) ------------------------------

static void cart_body_hit(World *w, s32 slot, const PieceHit *h)
{
    Piece *p = piece_at(w, slot);
    Entity *cart = handle_entity(w, (s32)p->words[0]);
    // its own hitboxes, and its driver's, don't hurt it
    if (cart && (h->attacker == entity_index(w, cart) || h->credit == p->owner)) return;
    p->hp -= h->damage;
}

static void anvil_step(World *w, s32 slot)
{
    Piece *p = piece_at(w, slot);   // (the anvil's own end leaves its floor a record: forge_end)
    if (p && p->words[3] > 0 && --p->words[3] == 0) piece_destroy(w, slot);
}

static void pieces_step_pk(World *w, s32 slot)
{
    Piece *p = piece_at(w, slot);
    if (!p) return;
    switch (p->kind) {
    case PK_PIECE_BLOCK: block_step(w, slot); break;
    case PK_PIECE_TABLE: table_step(w, slot); break;
    case PK_PIECE_TNT: tnt_step(w, slot); break;
    case PK_PIECE_PLATE: plate_step(w, slot); break;
    case PK_PIECE_ANVIL: anvil_step(w, slot); break;
    case ULT_WK_PACMAN_HYDRANT: ult_article_piece_step(w, slot); break;   // (Pac-Man's Fire Hydrant: ult_article.c)
    default: break;
    }
}

static void pieces_hit_pk(World *w, s32 slot, const PieceHit *h)
{
    Piece *p = piece_at(w, slot);
    if (!p) return;
    switch (p->kind) {
    case PK_PIECE_BLOCK: block_hit(w, slot, h); break;
    case PK_PIECE_TABLE: table_hit(w, slot, h); break;
    case PK_PIECE_TNT: tnt_hit(w, slot, h); break;
    case PK_PIECE_CART: cart_body_hit(w, slot, h); break;
    default: break;
    }
}

const PieceRules kUltPieceRules = { .step = pieces_step_pk, .hit = pieces_hit_pk };
