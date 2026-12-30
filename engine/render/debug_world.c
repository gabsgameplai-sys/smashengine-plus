// debug_world.c — World -> debug shapes (see debug_world.h).
#include "debug_world.h"

#include "ddraw.h"
#include "sm_sim.h"

DebugLayers debug_layers_default(void)
{
    DebugLayers l = { .stage = true, .ledges = true, .points = true, .blast = true, .camera_rect = false,
                      .diamond = true, .root = true, .cliffcatch = true, .floor_link = true, .bones = true,
                      .hurtboxes = true, .hitboxes = true };
    return l;
}

u32 debug_port_color(s32 port)
{
    static const u32 k[4] = { 0xFF4848E8u, 0xFFE87848u, 0xFF30D0F0u, 0xFF58C858u }; // SSB64 port colours
    return k[port & 3];
}

// Canonical units per game unit for this entity (its game module's unit_scale).
// The entity's game's scale to canonical units in this match (xgame.size: sm_game_scale).
static f32 unit_scale(const World *w, const Entity *e)
{
    const GameModule *g = e->kind != SM_KIND_NONE ? entity_game(w, e) : NULL;
    return g ? sm_game_scale(world_assets(w), e->game, w->rules.xg_size) : 1.0F;
}

static f32 stage_units(const World *w)
{
    const MatchAssets *a = world_assets(w);
    return a->stage_game ? sm_game_scale(a, a->stage_game, w->rules.xg_size) : 1.0F;
}

static Vec2 sv(Vec2 p, f32 s) { return (Vec2){ p.x * s, p.y * s }; }

static u32 line_color(const Stage *st, s32 line, s32 seg)
{
    u32 f = stage_line_surf(st, line, seg)->flags;
    switch (st->lines[line].kind) {
    case SM_LINE_FLOOR: return (f & SM_SURF_PASS) ? dd_rgba(90, 200, 230, 255) : dd_rgba(90, 230, 110, 255);
    case SM_LINE_CEIL: return dd_rgba(235, 80, 80, 255);
    case SM_LINE_RWALL: return (f & SM_SURF_NO_WALLJUMP) ? dd_rgba(150, 110, 60, 255) : dd_rgba(240, 160, 60, 255);
    case SM_LINE_LWALL: return (f & SM_SURF_NO_WALLJUMP) ? dd_rgba(150, 130, 60, 255) : dd_rgba(240, 220, 70, 255);
    default: return dd_rgba(200, 200, 200, 255);
    }
}

static void draw_stage(const Stage *st, f32 s, const DebugLayers *l)
{
    if (l->blast) ddraw_box(st->blast.left * s, st->blast.bottom * s, st->blast.right * s, st->blast.top * s, dd_rgba(200, 60, 200, 160));
    if (l->camera_rect)
        ddraw_box(st->camera.left * s, st->camera.bottom * s, st->camera.right * s, st->camera.top * s, dd_rgba(120, 120, 140, 140));
    for (s32 ln = 0; ln < st->nlines && l->stage; ln++) {
        if (!stage_line_on(st, ln)) continue;   // a moving stage's lines that are gone this frame
        s32 nseg = stage_line_nsegs(st, ln);
        for (s32 g = 0; g < nseg; g++) {
            Vec2 a = sv(stage_line_vert(st, ln, g), s), b = sv(stage_line_vert(st, ln, g + 1), s);
            u32 c = line_color(st, ln, g);
            ddraw_line(a, b, c);
            // A tick on the solid side makes each line's orientation readable (sm_stage.h:
            // floors are solid below, ceilings above, a RWALL faces +x so it is solid to -x).
            static const Vec2 kSolid[SM_LINE_KIND_COUNT] = { { 0, -1 }, { 0, 1 }, { -1, 0 }, { 1, 0 } };
            Vec2 n = kSolid[st->lines[ln].kind % SM_LINE_KIND_COUNT];
            Vec2 m = { (a.x + b.x) * 0.5F, (a.y + b.y) * 0.5F };
            ddraw_line(m, (Vec2){ m.x + n.x * 1.5F, m.y + n.y * 1.5F }, (c & 0x00FFFFFFu) | 0x80000000u);
        }
        if (l->ledges && st->lines[ln].kind == SM_LINE_FLOOR) {
            // A ledge is grabbable at the line end its flag names.
            if (stage_line_surf(st, ln, 0)->flags & SM_SURF_LEDGE_L) {
                Vec2 p = sv(stage_line_end(st, ln, false), s);
                ddraw_box(p.x - 1.2F, p.y - 1.2F, p.x + 1.2F, p.y + 1.2F, dd_rgba(255, 255, 255, 255));
                ddraw_line(p, (Vec2){ p.x - 3.0F, p.y - 3.0F }, dd_rgba(255, 255, 255, 200));
            }
            if (stage_line_surf(st, ln, nseg - 1)->flags & SM_SURF_LEDGE_R ||
                stage_line_surf(st, ln, 0)->flags & SM_SURF_LEDGE_R) {
                Vec2 p = sv(stage_line_end(st, ln, true), s);
                ddraw_box(p.x - 1.2F, p.y - 1.2F, p.x + 1.2F, p.y + 1.2F, dd_rgba(255, 255, 255, 255));
                ddraw_line(p, (Vec2){ p.x + 3.0F, p.y - 3.0F }, dd_rgba(255, 255, 255, 200));
            }
        }
    }
    for (s32 i = 0; i < st->npoints && l->points; i++) {
        const StagePoint *p = &st->points[i];
        Vec2 c = { p->pos.x * s, p->pos.y * s };
        u32 col = p->kind == SM_POINT_SPAWN ? debug_port_color(p->index) : dd_rgba(140, 140, 160, 180);
        if (p->kind == SM_POINT_SPAWN || p->kind == SM_POINT_RESPAWN) ddraw_cross(c, 1.5F, (col & 0x00FFFFFFu) | 0x90000000u);
    }
}

Vec2 debug_entity_pos(const World *w, const World *prev, f32 alpha, s32 i)
{
    const Entity *e = &w->entities[i];
    f32 s = unit_scale(w, e);
    Vec3 p = e->posture.pos;
    // Only from the slot's same occupant: an article's slot is reused by later spawns (Link.serial).
    if (prev && i < prev->nentities && prev->entities[i].kind == e->kind && prev->entities[i].game == e->game &&
        prev->entities[i].fighter.port == e->fighter.port &&
        (e->kind == SM_KIND_FIGHTER || prev->entities[i].link.serial == e->link.serial)) {
        Vec3 q = prev->entities[i].posture.pos;
        p.x = q.x + (p.x - q.x) * alpha;
        p.y = q.y + (p.y - q.y) * alpha;
    }
    return (Vec2){ p.x * s, p.y * s };
}

// Hurtboxes, the shield and hitboxes of an entity: the sim's world positions, moved by `off` (the
// root's interpolation offset) so they stay on the interpolated entity.
static void draw_hits(const Entity *e, f32 s, Vec2 off, const DebugLayers *l)
{
    const Hits *h = &e->hit;
    if (l->hurtboxes) {
        for (u32 i = 0; i < h->body.nhurt && i < SM_HURTBOXES; i++) {
            const Hurtbox *hu = &h->hurt[i];
            if (hu->state == SM_HURT_NONE) continue;
            u8 st = hu->state > h->body.state ? hu->state : h->body.state;
            if (h->body.timed > st) st = h->body.timed;
            u32 c = st == SM_HURT_INTANGIBLE   ? dd_rgba(90, 140, 255, 150)
                    : st == SM_HURT_INVINCIBLE ? dd_rgba(120, 255, 140, 150)
                                               : dd_rgba(255, 230, 80, 150);
            if (hu->shape == SM_SHAPE_CAPSULE) {
                // World ends: Brawl's Place fills wa/wb; Melee's keeps them in a/b (melee_hit.c place_hurt).
                bool w_ends = hu->wa.x != 0.0F || hu->wa.y != 0.0F || hu->wb.x != 0.0F || hu->wb.y != 0.0F;
                Vec3 a = w_ends ? hu->wa : hu->a, b = w_ends ? hu->wb : hu->b;
                ddraw_capsule((Vec2){ a.x * s + off.x, a.y * s + off.y }, (Vec2){ b.x * s + off.x, b.y * s + off.y }, hu->radius * s, 12, c);
            } else {
                // A joint-space box (SSB64): its bone's point and its largest half extent.
                f32 r = hu->b.x > hu->b.y ? hu->b.x : hu->b.y;
                if (hu->b.z > r) r = hu->b.z;
                ddraw_circle((Vec2){ hu->pos.x * s + off.x, hu->pos.y * s + off.y }, r * s, 12, c);
            }
        }
        if (h->shield.active)
            ddraw_circle((Vec2){ h->shield.pos.x * s + off.x, h->shield.pos.y * s + off.y }, h->shield.radius * s, 20,
                         dd_rgba(120, 220, 255, 200));
        // a reflector / absorber volume while it is up (sm_hit.h Reflector, as the game's Place left it)
        if (h->reflect.mode && h->reflect.radius > 0.0F)
            ddraw_circle((Vec2){ h->reflect.pos.x * s + off.x, h->reflect.pos.y * s + off.y }, h->reflect.radius * s, 20,
                         (h->reflect.mode & SM_RFL_REFLECT) ? dd_rgba(90, 255, 230, 220) : dd_rgba(255, 150, 255, 220));
    }
    if (l->hitboxes) {
        for (u32 i = 0; i < SM_HITBOXES; i++) {
            const Hitbox *hb = &h->hb[i];
            if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW) continue;
            u32 c = (hb->flags & SM_HBF_GRAB) ? dd_rgba(200, 90, 255, 230) : dd_rgba(255, 60, 60, 230);
            Vec2 a = { hb->pos.x * s + off.x, hb->pos.y * s + off.y };
            Vec2 b = hb->state == SM_HB_SWEPT ? (Vec2){ hb->pos_prev.x * s + off.x, hb->pos_prev.y * s + off.y } : a;
            ddraw_capsule(b, a, hb->radius * s, 12, c);
        }
    }
}

static void draw_fighter(const World *w, const World *prev, f32 alpha, s32 i, f32 stage_scale, const DebugLayers *l)
{
    const Entity *e = &w->entities[i];
    f32 s = unit_scale(w, e);
    Vec2 p = debug_entity_pos(w, prev, alpha, i);
    u32 pc = debug_port_color(e->fighter.port);
    const Diamond *d = &e->coll.diamond;
    // its floor line in its own game's view of the stage (a mixed match: scaled, maybe split)
    const Stage *st = world_stage_for(w, e->game);
    f32 fs = world_view_for(w, e->game) ? unit_scale(w, e) : stage_scale;
    if (l->floor_link && e->situation == SM_GROUND && e->coll.floor_line >= 0 && st && e->coll.floor_line < st->nlines) {
        for (s32 g = 0; g < stage_line_nsegs(st, e->coll.floor_line); g++)
            ddraw_line(sv(stage_line_vert(st, e->coll.floor_line, g), fs),
                       sv(stage_line_vert(st, e->coll.floor_line, g + 1), fs), (pc & 0x00FFFFFFu) | 0xC0000000u);
    }
    if (l->diamond) {
        u32 c = e->situation == SM_GROUND ? dd_rgba(120, 255, 140, 255)
                : e->situation == SM_LEDGE ? dd_rgba(120, 180, 255, 255)
                                           : dd_rgba(255, 230, 90, 255);
        Vec2 top = { p.x, p.y + d->top * s }, bot = { p.x, p.y + d->bottom * s };
        Vec2 lft = { p.x + d->left * s, p.y + d->side_y * s }, rgt = { p.x + d->right * s, p.y + d->side_y * s };
        ddraw_line(top, rgt, c);
        ddraw_line(rgt, bot, c);
        ddraw_line(bot, lft, c);
        ddraw_line(lft, top, c);
    }
    if (l->root) {
        ddraw_cross(p, 1.2F, pc);
        f32 y = p.y + d->side_y * s;
        ddraw_arrow((Vec2){ p.x, y }, (Vec2){ p.x + (f32)e->posture.facing * 6.0F, y }, 1.5F, pc);
        // velocity (self + knockback), one tick's worth scaled up so it is visible
        Vec3 v = e->kin.ch[KIN_SELF];
        v.x += e->kin.ch[KIN_KNOCKBACK].x;
        v.y += e->kin.ch[KIN_KNOCKBACK].y;
        if (e->situation == SM_GROUND) v.x = e->kin.ch[KIN_SELF_GROUND].x * (f32)e->posture.facing, v.y = 0.0F;
        if (v.x != 0.0F || v.y != 0.0F)
            ddraw_arrow(p, (Vec2){ p.x + v.x * s * 4.0F, p.y + v.y * s * 4.0F }, 1.0F, dd_rgba(255, 255, 255, 150));
    }
    if (l->cliffcatch) {
        Vec2 c = { p.x + e->coll.cliffcatch.x * s * (f32)e->posture.facing, p.y + e->coll.cliffcatch.y * s };
        ddraw_line(p, c, dd_rgba(120, 180, 255, 90));
        ddraw_cross(c, 0.8F, dd_rgba(120, 180, 255, 200));
    }
    // Bones, hurtboxes, hitboxes: the sim's own world positions this tick, moved by the root's
    // interpolation offset so they stay on the interpolated fighter.
    Vec2 off = { p.x - e->posture.pos.x * s, p.y - e->posture.pos.y * s };
    if (l->bones) {
        const GameModule *g = entity_game(w, e);
        static Vec3 bp[SM_MAX_BONES];   // render-side scratch
        static s16 par[SM_MAX_BONES];
        u32 n = g && g->bones ? g->bones(w, e, bp, par, SM_MAX_BONES) : 0;
        for (u32 j = 0; j < n; j++) {
            if (par[j] < 0 || (u32)par[j] >= n) continue;
            Vec2 a = { bp[j].x * s + off.x, bp[j].y * s + off.y };
            Vec2 b = { bp[par[j]].x * s + off.x, bp[par[j]].y * s + off.y };
            ddraw_line(a, b, dd_rgba(230, 230, 240, 150));
        }
    }
    draw_hits(e, s, off, l);
}

// The port of the fighter an article belongs to (its Link owner, through owners that are articles
// themselves), -1 if none.
static s32 owner_port(const World *w, const Entity *e)
{
    for (s32 depth = 0; e && e->kind != SM_KIND_FIGHTER && depth < 4; depth++) e = world_entity((World *)w, e->link.owner);
    return e && e->kind == SM_KIND_FIGHTER ? e->fighter.port : -1;
}

// A spawned entity (a projectile, an item): its root as a diamond in its owner's colour with the
// facing and velocity, then its hurtboxes and hitboxes. It has no collision diamond or skeleton to
// show (Melee's items keep neither in the core components).
static void draw_article(const World *w, const World *prev, f32 alpha, s32 i, const DebugLayers *l)
{
    const Entity *e = &w->entities[i];
    f32 s = unit_scale(w, e);
    Vec2 p = debug_entity_pos(w, prev, alpha, i);
    s32 port = owner_port(w, e);
    u32 pc = port >= 0 ? debug_port_color(port) : dd_rgba(220, 220, 220, 255);
    if (l->root) {
        f32 r = 1.4F;
        ddraw_line((Vec2){ p.x - r, p.y }, (Vec2){ p.x, p.y + r }, pc);
        ddraw_line((Vec2){ p.x, p.y + r }, (Vec2){ p.x + r, p.y }, pc);
        ddraw_line((Vec2){ p.x + r, p.y }, (Vec2){ p.x, p.y - r }, pc);
        ddraw_line((Vec2){ p.x, p.y - r }, (Vec2){ p.x - r, p.y }, pc);
        Vec3 v = e->kin.ch[KIN_SELF];
        if (v.x != 0.0F || v.y != 0.0F)
            ddraw_arrow(p, (Vec2){ p.x + v.x * s * 2.0F, p.y + v.y * s * 2.0F }, 1.0F, (pc & 0x00FFFFFFu) | 0xB0000000u);
    }
    draw_hits(e, s, (Vec2){ p.x - e->posture.pos.x * s, p.y - e->posture.pos.y * s }, l);
}

void debug_draw_world(const World *w, const World *prev, f32 alpha, f32 stage_scale, const DebugLayers *l)
{
    // the stage as it is this frame (its objects' offsets and on/off: moving platforms)
    Stage view = world_stage(w) ? world_stage_view(w) : (Stage){ 0 };
    const Stage *st = world_stage(w) ? &view : NULL;
    if (st) draw_stage(st, stage_scale, l);
    for (s32 i = 0; i < w->nentities; i++) {
        EntityKind k = w->entities[i].kind;
        if (k == SM_KIND_FIGHTER) draw_fighter(w, prev, alpha, i, stage_scale, l);
        else if (k == SM_KIND_ARTICLE || k == SM_KIND_ITEM) draw_article(w, prev, alpha, i, l);
    }
}

// --- the hitbox display (debug_draw_boxes) ---------------------------------------------------------------------------------
// The common training-mode look: a see-through fill with a thin brighter outline, coloured by kind.
#define HURT_FILL_A 80u     // a hurtbox's fill
#define HIT_FILL_A 125u     // a hitbox's (stronger: it reads over the hurtboxes under it)
#define BOX_LINE_A 235u     // a box's outline
#define SWEEP_FILL_A 44u    // a hitbox's swept volume behind its sphere (what the sim tests this tick)

static u32 with_alpha(u32 c, u32 a) { return (c & 0x00FFFFFFu) | (a << 24); }

// the hurtbox state's colour: normal yellow, invincible green, intangible blue, armoured white
static u32 hurt_rgb(u8 st, bool armour)
{
    if (st == SM_HURT_INTANGIBLE) return dd_rgba(70, 150, 255, 255);
    if (st == SM_HURT_INVINCIBLE) return dd_rgba(70, 235, 110, 255);
    if (armour) return dd_rgba(245, 245, 250, 255);
    return dd_rgba(255, 214, 40, 255);
}

// a hitbox's colour by its slot: reds and oranges, so neighbouring ids read apart; a grab box purple
static u32 hit_rgb(u32 slot, u32 flags)
{
    static const u8 k[6][3] = { { 255, 38, 38 }, { 255, 140, 30 }, { 240, 40, 110 }, { 230, 90, 20 }, { 210, 40, 60 }, { 255, 100, 110 } };
    if (flags & SM_HBF_GRAB) return dd_rgba(176, 92, 255, 255);
    return dd_rgba(k[slot % 6][0], k[slot % 6][1], k[slot % 6][2], 255);
}

static void box(Vec2 a, Vec2 b, f32 r, u32 rgb, u32 fill_a, f32 line_px)
{
    ddraw_fill_capsule(a, b, r, with_alpha(rgb, fill_a), with_alpha(rgb, BOX_LINE_A), line_px);
}

// The convex hull of n points (n <= 8) on the screen's plane, counter-clockwise (Andrew's monotone chain); returns its count.
static int hull8(Vec2 *p, int n, Vec2 *out)
{
    for (int i = 1; i < n; i++)   // (sorted by x, then y)
        for (int j = i; j > 0 && (p[j].x < p[j - 1].x || (p[j].x == p[j - 1].x && p[j].y < p[j - 1].y)); j--) {
            const Vec2 t = p[j];
            p[j] = p[j - 1], p[j - 1] = t;
        }
    int k = 0;
    for (int pass = 0; pass < 2; pass++) {
        const int start = k;
        for (int i = 0; i < n; i++) {
            const Vec2 q = pass ? p[n - 1 - i] : p[i];
            while (k >= start + 2 && (out[k - 1].x - out[k - 2].x) * (q.y - out[k - 2].y) - (out[k - 1].y - out[k - 2].y) * (q.x - out[k - 2].x) <= 0.0F) k--;
            out[k++] = q;
        }
        k--;   // (the last point starts the other half)
    }
    return k;
}

static void boxes_hurt(const World *w, const Entity *e, f32 s, Vec2 off, f32 line_px)
{
    const Hits *h = &e->hit;
    const GameModule *g = entity_game(w, e);
    const bool armour = e->kind == SM_KIND_FIGHTER && g && g->armoured && g->armoured(w, e);
    static Mat43 mats[SM_MAX_BONES];   // (render-side scratch: the joints a joint-space box hangs on)
    u32 nmats = 0;
    for (u32 i = 0; i < h->body.nhurt && i < SM_HURTBOXES && !nmats; i++)
        if (h->hurt[i].state != SM_HURT_NONE && h->hurt[i].shape != SM_SHAPE_CAPSULE) nmats = g && g->bone_mats ? g->bone_mats(w, e, mats, SM_MAX_BONES) : 0;
    for (u32 i = 0; i < h->body.nhurt && i < SM_HURTBOXES; i++) {
        const Hurtbox *hu = &h->hurt[i];
        if (hu->state == SM_HURT_NONE) continue;
        u8 st = hu->state > h->body.state ? hu->state : h->body.state;
        if (h->body.timed > st) st = h->body.timed;
        const u32 c = hurt_rgb(st, armour);
        if (hu->shape == SM_SHAPE_CAPSULE) {
            const bool w_ends = hu->wa.x != 0.0F || hu->wa.y != 0.0F || hu->wb.x != 0.0F || hu->wb.y != 0.0F;   // (as draw_hits)
            const Vec3 a = w_ends ? hu->wa : hu->a, b = w_ends ? hu->wb : hu->b;
            box((Vec2){ a.x * s + off.x, a.y * s + off.y }, (Vec2){ b.x * s + off.x, b.y * s + off.y }, hu->radius * s, c, HURT_FILL_A, line_px);
        } else if (hu->bone >= 0 && (u32)hu->bone < nmats) {
            // SSB64's joint-space box (centre a, half extents b): its eight corners through the joint's world matrix, their outline
            Vec2 q[8], hl[17];   // (the hull's working list holds both halves)
            for (int k = 0; k < 8; k++) {
                const Vec3 cl = { hu->a.x + ((k & 1) ? hu->b.x : -hu->b.x), hu->a.y + ((k & 2) ? hu->b.y : -hu->b.y), hu->a.z + ((k & 4) ? hu->b.z : -hu->b.z) };
                const Vec3 cw = mat43_apply(&mats[hu->bone], cl);
                q[k] = (Vec2){ cw.x * s + off.x, cw.y * s + off.y };
            }
            const int nh = hull8(q, 8, hl);
            if (nh >= 3) ddraw_fill_poly(hl, nh, with_alpha(c, HURT_FILL_A), with_alpha(c, BOX_LINE_A), line_px);
        } else {   // (no joint matrices: its bone's point and its largest half extent, as draw_hits)
            f32 r = hu->b.x > hu->b.y ? hu->b.x : hu->b.y;
            if (hu->b.z > r) r = hu->b.z;
            const Vec2 p = { hu->pos.x * s + off.x, hu->pos.y * s + off.y };
            box(p, p, r * s, c, HURT_FILL_A, line_px);
        }
    }
}

static void boxes_guard(const Entity *e, f32 s, Vec2 off, s32 port, f32 line_px)
{
    const Hits *h = &e->hit;
    if (h->shield.active && h->shield.radius > 0.0F) {   // the shield as its bubble, in its player's colour, fainter than a box
        const Vec2 p = { h->shield.pos.x * s + off.x, h->shield.pos.y * s + off.y };
        const u32 c = port >= 0 ? debug_port_color(port) : dd_rgba(120, 220, 255, 255);
        ddraw_fill_capsule(p, p, h->shield.radius * s, with_alpha(c, 70u), with_alpha(c, 220u), line_px);
    }
    if (h->reflect.mode && h->reflect.radius > 0.0F) {   // a reflector (teal) or absorber (pink) while it is up
        const Vec2 p = { h->reflect.pos.x * s + off.x, h->reflect.pos.y * s + off.y };
        const u32 c = (h->reflect.mode & SM_RFL_REFLECT) ? dd_rgba(60, 240, 220, 255) : dd_rgba(255, 130, 230, 255);
        ddraw_fill_capsule(p, p, h->reflect.radius * s, with_alpha(c, 60u), with_alpha(c, 220u), line_px);
    }
}

static void boxes_hit(const Entity *e, f32 s, Vec2 off, f32 line_px)
{
    const Hits *h = &e->hit;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        const Hitbox *hb = &h->hb[i];
        if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW || hb->radius <= 0.0F) continue;
        const u32 c = hit_rgb(i, hb->flags);
        const Vec2 a = { hb->pos.x * s + off.x, hb->pos.y * s + off.y };
        if (hb->state == SM_HB_SWEPT) {   // the volume swept since the last tick, faint, behind the sphere
            const Vec2 b = { hb->pos_prev.x * s + off.x, hb->pos_prev.y * s + off.y };
            if (b.x != a.x || b.y != a.y) ddraw_fill_capsule(b, a, hb->radius * s, with_alpha(c, SWEEP_FILL_A), 0u, 0.0F);
        }
        box(a, a, hb->radius * s, c, HIT_FILL_A, line_px);
    }
}

void debug_draw_boxes(const World *w, const World *prev, f32 alpha, const DebugLayers *l, f32 line_px)
{
    // in layers: the fighters' hurtboxes, then the shields and reflectors, then every hitbox (fighters', projectiles', items',
    // the stage's hazards') over them all
    for (int pass = 0; pass < 3; pass++) {
        if ((pass < 2 && !l->hurtboxes) || (pass == 2 && !l->hitboxes)) continue;
        for (s32 i = 0; i < w->nentities; i++) {
            const Entity *e = &w->entities[i];
            const EntityKind k = e->kind;
            if (k != SM_KIND_FIGHTER && k != SM_KIND_ARTICLE && k != SM_KIND_ITEM && k != SM_KIND_STAGE) continue;
            if (pass < 2 && k != SM_KIND_FIGHTER && !(pass == 1 && k == SM_KIND_ARTICLE)) continue;   // (hurtboxes: the fighters'; reflectors: an article's too)
            const f32 s = unit_scale(w, e);
            const Vec2 p = debug_entity_pos(w, prev, alpha, i);
            const Vec2 off = { p.x - e->posture.pos.x * s, p.y - e->posture.pos.y * s };   // (the root's interpolation: draw_fighter's)
            if (pass == 0) boxes_hurt(w, e, s, off, line_px);
            else if (pass == 1) boxes_guard(e, s, off, k == SM_KIND_FIGHTER ? e->fighter.port : owner_port(w, e), line_px);
            else boxes_hit(e, s, off, line_px);
        }
    }
}

void debug_draw_pieces(const World *w, bool modelled)
{
    if (!w->pieces.n) return;
    f32 s = stage_units(w);
    static const u32 kMat[5][3] = { { 134, 96, 67 }, { 176, 138, 82 }, { 128, 128, 128 }, { 210, 210, 214 }, { 150, 150, 150 } };
    for (s32 i = 0; i < SM_MAX_PIECES; i++) {
        const Piece *p = &w->pieces.p[i];
        if (!p->used) continue;
        // (over the models: Steve's pieces have theirs, models.c ult_draw_pickel_pieces; his minecart's body and anvil's
        // top are their weapons' models)
        if (modelled && p->game == SM_GAME_ULTIMATE &&
            (p->kind == 0x1AE || p->kind == 0x1AF || p->kind == 0x235 || p->kind == 0x233 || p->kind == 0x231 || p->kind == 0x238))
            continue;
        // (Pac-Man's standing fire hydrant (ULT_WK_PACMAN_HYDRANT 320): its floor piece (ult_article.c hydrant_stand) is covered by the hydrant's own model; drawn, it was the
        // playtest's "grey square over the hydrant", PT1219)
        if (modelled && p->game == SM_GAME_ULTIMATE && p->kind == 320) continue;
        // (and Smash 4's: its floor piece's kind is the article id S4ART_HYDRANT, 62; sm4sh_art_more.c)
        if (modelled && p->game == SM_GAME_SM4SH && p->kind == 62) continue;
        // (Brawl's Subspace enemy's hittable piece, brawl_art_enemy.c: the enemy has its model; the box shows only without models)
        if (modelled && p->game == SM_GAME_BRAWL && p->kind == 0x50) continue;
        u32 m = p->kind == 0x1AE && p->words[4] < 4 ? p->words[4] : 4;   // (Ultimate's block: its material in words[4])
        u32 c = dd_rgba((u8)kMat[m][0], (u8)kMat[m][1], (u8)kMat[m][2], 255);
        // Steve's other pieces (ult_pickel_obj.c): TNT, the crafting table, the pressure plate, the minecart, the anvil
        if (p->game == SM_GAME_ULTIMATE) {
            if (p->kind == 0x1AF) c = dd_rgba(200, 40, 30, 255);
            else if (p->kind == 0x235) c = dd_rgba(160, 110, 50, 200);
            else if (p->kind == 0x233) c = dd_rgba(180, 180, 170, 255);
            else if (p->kind == 0x231) c = dd_rgba(90, 90, 95, 220);
            else if (p->kind == 0x238) c = dd_rgba(60, 60, 66, 255);
        }
        f32 l = (p->pos.x - 0.5F * p->size.x) * s, r = (p->pos.x + 0.5F * p->size.x) * s, b = p->pos.y * s, t = (p->pos.y + p->size.y) * s;
        // filled by a dense cross-hatch (ddraw draws lines only)
        for (s32 k = 1; k < 64; k++) {
            f32 y = b + (t - b) * (f32)k / 64.0F, x = l + (r - l) * (f32)k / 64.0F;
            ddraw_line((Vec2){ l, y }, (Vec2){ r, y }, c);
            ddraw_line((Vec2){ x, b }, (Vec2){ x, t }, c);
        }
        ddraw_box(l, b, r, t, dd_rgba(40, 30, 20, 255));
    }
}

void debug_draw_stage_entities(const World *w, const World *prev, f32 alpha)
{
    DebugLayers l = { .hurtboxes = true, .hitboxes = true };
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_STAGE) continue;
        const f32 s = unit_scale(w, e);
        const Vec2 p = debug_entity_pos(w, prev, alpha, i);
        ddraw_cross(p, 1.5F, dd_rgba(255, 170, 60, 230));
        draw_hits(e, s, (Vec2){ p.x - e->posture.pos.x * s, p.y - e->posture.pos.y * s }, &l);
    }
}

void debug_draw_articles(const World *w, const World *prev, f32 alpha, GameId game)
{
    DebugLayers l = { .root = true, .hitboxes = true };
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_ARTICLE && w->entities[i].game == game) draw_article(w, prev, alpha, i, &l);
}

s32 debug_camera_targets(const World *w, const World *prev, f32 alpha, CameraBox *out, s32 max)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities && n < max; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER) continue;
        f32 s = unit_scale(w, e);
        Vec2 p = debug_entity_pos(w, prev, alpha, i);
        // Keep lost fighters (far past the blast zone) from dragging the camera away.
        const Stage *st = world_stage(w);
        if (st) {
            const StageRect *b = &st->blast;
            f32 ss = stage_units(w);   // the stage's own units (a mixed match: not the fighter's)
            // SSB64's top KOs (DeadUpStar 2, DeadUpFall 3) frame the KO point held at the camera's top, not the flight
            // (camera_mode nFTCameraModeDeadUp: gmCameraSetDeadUpStarPosition; the KO's x is the fighter's, which they keep)
            if (e->game == SM_GAME_SSB64 && (e->sm.id == 2 || e->sm.id == 3) && b->top != 0.0F) {
                f32 tx = st->camera.top * e->posture.pos.x / b->top * ss, ty = st->camera.top * ss;
                out[n++] = (CameraBox){ tx + e->coll.diamond.left * s, tx + e->coll.diamond.right * s, ty + e->coll.diamond.bottom * s,
                                        ty + e->coll.diamond.top * s };
                continue;
            }
            if (p.x < b->left * ss || p.x > b->right * ss || p.y < b->bottom * ss || p.y > b->top * ss) continue;
        }
        out[n++] = (CameraBox){ p.x + e->coll.diamond.left * s, p.x + e->coll.diamond.right * s, p.y + e->coll.diamond.bottom * s,
                                p.y + e->coll.diamond.top * s };
    }
    return n;
}

CameraBox debug_camera_limit(const Stage *st, f32 s)
{
    StageRect r = st->blast;
    CameraBox b = { r.left * s, r.right * s, r.bottom * s, r.top * s };
    return b;
}
