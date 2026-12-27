// melee_cpu.c — the CPU AI of Melee's Nana (ref: ft/kinds/ftCommon/ftCo_0A01.c, ft/ftcmdscript.c, ft/ftcpuattack.c).
//
// Nana is a CPU fighter (CpuKind_Nana). Each frame her CPU step (ftCo_800B3900) runs:
//   ftCo_800B33B0  the AI's bookkeeping (a floor below?, the target's timer, the destination riding its floor)
//   ftCo_800B101C  Popo's queue and the sync (melee_players.c); out of sync, ftCo_800B0760: the target (the
//                  nearest enemy), the destination (Popo's floor point, ftCo_800A7AAC, or a ledge while his up
//                  special broke the sync, ftCo_800A8DE4) and the behaviour (x18) its state asks for (ftCo_800ADE48)
//   ftCo_800B2790  when the last command script has run out, the behaviour writes the next one (ftCo_800B4A78 ..
//                  ftCo_800B49F4): walk, run, jump or drift to the destination, recover, wait there, get up, leave
//                  a ledge, tech, mash out of a grab, DI, and the attacks: PlCo.dat's per-fighter tables
//                  (ftcpuattack.c:ftCo_800B4AB0) pick a command script of its table by where both will be
//   ftCo_800B3E04  the script's step: presses, releases, stick values and waits into her CPU pad
// and synced, ftCo_800B0AF4 then puts Popo's queued pad over it (melee_players.c).
//
// Ported: all of the above for a Nana with Popo awake (CpuKind_Nana's ftCo_800B101C), with its level from Popo's
// percent, the AI made anew at each revival (Fighter_Spawn -> ftCo_800A101C). Not ported (divergence
// melee.nana.cpu-ai): the grab's throw (behaviour 9: back to x1C at once), items (7, 13, 14 and the item tables),
// the barrel (17), the stage detours of ftCo_803C6594 and the stages' ignored floors (Big Blue, Mushroom Kingdom,
// Corneria, Venom), the floor speed under the destination, Nana alone while Popo sleeps (ftCo_800AEFB8) and the
// taunt after a KO (x88 / gm_8016C75C). Her defence pick (3, ftCo_800B9CBC) and the CpuKind_Nana paths that need
// xF9_b1 / xF9_b3 / xF9_b5 are never reached on her path. Random draws are rng_gameplay's by the game's call site
// (the trace harness serves the game's own, kRngSites in meleesim.c).
#include <string.h>

#include "melee_env.h"
#include "melee_fighters.h"
#include "melee_game.h"
#include "melee_hit.h"
#include "melee_math.h"
#include "sm_player.h"

#define X(e) melee_ext(e)
#define H(e) (&melee_ext(e)->h)

// ft/ftcmdscript.h CPUCommand
enum {
    C_PRESS_A = 1, C_RELEASE_A, C_PRESS_B, C_RELEASE_B, C_PRESS_X, C_RELEASE_X, C_PRESS_Y, C_RELEASE_Y, C_PRESS_R,
    C_RELEASE_R, C_PRESS_L, C_RELEASE_L, C_PRESS_Z, C_RELEASE_Z, C_PRESS_UP, C_RELEASE_UP, C_PRESS_DOWN, C_RELEASE_DOWN,
    C_PRESS_RIGHT, C_RELEASE_RIGHT, C_PRESS_LEFT, C_RELEASE_LEFT, C_PRESS_START, C_RELEASE_START, C_RELEASE_ALL,
    C_DONE = 0x7F,
    C_SET_LX, C_SET_LY, C_SET_CX, C_SET_CY, C_SET_R, C_SET_L,
    C_PRESS_A_FOR, C_RELEASE_A_FOR, C_PRESS_B_FOR, C_RELEASE_B_FOR, C_PRESS_X_FOR, C_RELEASE_X_FOR, C_PRESS_Y_FOR,
    C_RELEASE_Y_FOR, C_WAIT, C_L_TO_DEST, C_LX_TO_DEST, C_LX_FORWARD, C_WAIT_IF_MOTION, C_SET_X18, C_L_TO_TARGET,
    C_LX_TO_TARGET,
    C_ONE_ARG_END = 0xBF,
    C_L_TO_DEST_CLAMPED, C_LX_TO_DEST_CLAMPED, C_L_FORWARD_CLAMPED,
};
// HSD_PAD_* bits of the CPU pad
enum { P_LEFT = 0x1, P_RIGHT = 0x2, P_DOWN = 0x4, P_UP = 0x8, P_Z = 0x10, P_R = 0x20, P_L = 0x40, P_A = 0x100,
       P_B = 0x200, P_X = 0x400, P_Y = 0x800, P_START = 0x1000 };

// --- the fighter as the AI sees it ----------------------------------------------------------------

static MeleeCpu *CPU(Entity *e) { return &X(e)->follow.cpu; }
static f32 px(const Entity *e) { return e->posture.pos.x; }
static f32 py(const Entity *e) { return e->posture.pos.y; }
static bool air(const Entity *e) { return e->situation != SM_GROUND; }
static f32 facing(const Entity *e) { return (f32)e->posture.facing; }
static Vec3 pos_delta(const Entity *e) { return melee_cext(e)->pos_delta; }
static f32 absf(f32 v) { return v < 0.0F ? -v : v; }
static bool near0(f32 v) { return v < 0.00001F && v > -0.00001F; }
static f32 ecb_bottom_y(const Entity *e) { return melee_cext(e)->coll_cur.y + e->coll.diamond.bottom; }

static Entity *ent(World *w, s32 i) { return i >= 0 && i < (s32)w->nentities ? &w->entities[i] : NULL; }

// ref: Stage_GetBlastZone*Offset with CpuFighter.half_width / half_height (10): a point too near the blast zones
static bool out_of_bounds(const World *w, f32 x, f32 y)
{
    Stage st = world_stage_view(w);
    return x < st.blast.left + 10.0F || x > st.blast.right - 10.0F || y < st.blast.bottom + 10.0F || y > st.blast.top - 10.0F;
}

// --- the stage as the AI sees it (ref: mp/mplib.c, mp/mpisland.c) ---------------------------------

// mpCheckFloor on a segment (the stages' ignored floors, ftCo_800A1B38, are not ported: none on the stages the tests use)
static bool check_floor(const World *w, f32 ax, f32 ay, f32 bx, f32 by, Vec2 *out, s32 *line)
{
    if (!world_stage(w)) return false;
    Vec2 q;
    s32 l = -1;
    if (!melee_check_floor(w, ax, ay, bx, by, &q, &l)) return false;
    // the point on the line itself (the test's crossing is on the line raised 0.1)
    Stage st = world_stage_view(w);
    for (s32 s = 0; s < stage_line_nsegs(&st, l); s++) {
        Vec2 u = stage_line_vert(&st, l, s), v = stage_line_vert(&st, l, s + 1);
        f32 lo = u.x < v.x ? u.x : v.x, hi = u.x < v.x ? v.x : u.x;
        if (q.x < lo || q.x > hi || u.x == v.x) continue;
        q.y = u.y + (q.x - u.x) * (v.y - u.y) / (v.x - u.x);
        break;
    }
    if (out) *out = q;
    if (line) *line = l;
    return true;
}

// mpCheckCeiling / mpCheckLeftWall / mpCheckRightWall on a segment: does it cross a line of that kind
static bool check_lines(const World *w, LineKind kind, f32 ax, f32 ay, f32 bx, f32 by, Vec2 *out)
{
    if (!world_stage(w)) return false;
    Stage st = world_stage_view(w);
    bool hit = false;
    f32 best = 3.4e38F;
    for (s32 l = 0; l < st.nlines; l++) {
        if (st.lines[l].kind != kind || !stage_line_on(&st, l)) continue;
        for (s32 s = 0; s < stage_line_nsegs(&st, l); s++) {
            Vec2 u = stage_line_vert(&st, l, s), v = stage_line_vert(&st, l, s + 1);
            f32 rx = bx - ax, ry = by - ay, sx = v.x - u.x, sy = v.y - u.y;
            f32 den = rx * sy - ry * sx;
            if (near0(den)) continue;
            f32 t = ((u.x - ax) * sy - (u.y - ay) * sx) / den, k = ((u.x - ax) * ry - (u.y - ay) * rx) / den;
            if (t < 0.0F || t > 1.0F || k < 0.0F || k > 1.0F) continue;
            f32 d = t * t * (rx * rx + ry * ry);
            if (d < best) {
                best = d;
                hit = true;
                if (out) *out = (Vec2){ ax + t * rx, ay + t * ry };
            }
        }
    }
    return hit;
}

// mpIsland: the stage's floors in chains, built once from the floor lines in index order (mpIsland_8005A728):
// each line not yet in one starts a chain that follows the lines' next links while they are floors. x8 / x14:
// its left and right ends.
typedef struct { s32 first, last; Vec2 x8, x14; } Island;
enum { ISLANDS_MAX = 96 };

static s32 islands(const World *w, Island *out)
{
    if (!world_stage(w)) return 0;
    Stage st = world_stage_view(w);
    u8 seen[1024];
    memset(seen, 0, sizeof seen);
    s32 n = 0;
    s32 own = st.npieces ? st.piece_line0 : st.nlines;   // (the stage's own lines: runtime pieces are not the game's)
    for (s32 l = 0; l < own && l < (s32)sizeof seen && n < ISLANDS_MAX; l++) {
        if (st.lines[l].kind != SM_LINE_FLOOR || seen[l]) continue;
        s32 end = l;
        for (s32 guard = 0; guard < 256; guard++) {
            seen[end] = 1;
            s32 nx = st.lines[end].next;
            if (nx < 0 || nx == l || st.lines[nx].kind != SM_LINE_FLOOR) break;
            end = nx;
        }
        out[n].first = l, out[n].last = end;
        out[n].x8 = stage_line_p0(&st, l);
        out[n].x14 = stage_line_p1(&st, end);
        n++;
    }
    return n;
}

// ref: mpIsland_8005AB54 — the island a floor line is on (-1: none)
static s32 island_of(const World *w, const Island *is, s32 n, s32 line)
{
    if (line < 0 || !world_stage(w)) return -1;
    Stage st = world_stage_view(w);
    if (line >= st.nlines || st.lines[line].kind != SM_LINE_FLOOR || !stage_line_on(&st, line)) return -1;
    for (s32 i = 0; i < n; i++) {
        for (s32 j = is[i].first, guard = 0; j >= 0 && guard < 256; guard++) {
            if (j == line) return i;
            if (j == is[i].last) break;
            j = st.lines[j].next;
            if (j < 0 || st.lines[j].kind != SM_LINE_FLOOR) break;
        }
    }
    return -1;
}

// ref: mpIsland_8005AC14 — the island under a point (a floor within dy below it)
static s32 island_at(const World *w, const Island *is, s32 n, f32 x, f32 y, f32 dy)
{
    s32 line;
    return check_floor(w, x, y, x, y + dy, NULL, &line) ? island_of(w, is, n, line) : -1;
}

static s32 floor_island(const World *w, const Entity *e, Island *is, s32 *n)
{
    *n = islands(w, is);
    return air(e) ? -1 : island_of(w, is, *n, e->coll.floor_line);
}

// ref: ftCo_800A0DA4 — the reach of a fighter's hurt capsules about its position (x55C forward, x560 back,
// x564 their mean, x568 the top), from the capsules as its last collision step placed them
typedef struct { f32 f, b, mid, top; } Reach;
static Reach reach(const Entity *e)
{
    f32 lo = 0.0F, hi = 0.0F, top = 0.0F;
    for (u32 i = 0; i < e->hit.body.nhurt && i < SM_HURTBOXES; i++) {
        const Hurtbox *h = &e->hit.hurt[i];
        f32 r = h->radius * e->posture.scale;
        Vec3 ends[2] = { h->a, h->b };
        for (int k = 0; k < 2; k++) {
            f32 dx = ends[k].x - px(e), dy = ends[k].y - py(e);
            if (lo > dx - r) lo = dx - r;
            if (hi < dx + r) hi = dx + r;
            if (top < dy + r) top = dy + r;
        }
    }
    Reach o;
    if (facing(e) > 0.0F) o.f = hi, o.b = -lo;
    else o.f = -lo, o.b = hi;
    o.mid = 0.5F * (o.f + o.b);
    o.top = top;
    return o;
}

static f32 randf(World *w, Entity *e, const char *site)
{
    return (f32)rng_gameplay(w, entity_index(w, e), site, 65536) / 65536.0F;
}

// --- the command script (ref: ft/ftcmdscript.c) -----------------------------------------------------

static void put(Entity *e, u8 b)   // ftCo_800B463C
{
    MeleeCpu *c = CPU(e);
    if (c->wpos >= 0 && c->wpos < MELEE_CPU_SCRIPT) c->buf[c->wpos++] = (s8)b;
}
static void put1(Entity *e, u8 cmd, s32 a) { put(e, cmd), put(e, (u8)a); }                       // ftCo_800B46B8
static void put2(Entity *e, u8 cmd, s32 a, s32 b) { put(e, cmd), put(e, (u8)a), put(e, (u8)b); }  // ftCo_800B4778

// ref: ftCo_800B4A78 — the pad and the script cleared
static void reset_pad(Entity *e)
{
    MeleeFollow *m = &X(e)->follow;
    m->buttons = 0, m->lx = m->ly = m->cx = m->cy = 0, m->rt = m->lt = 0;
    m->cpu.csp = -1, m->cpu.duration = 0, m->cpu.wpos = 0;
}

// the inlines of ftCo_0A01.c / inlines.h
static void neutral(Entity *e) { put1(e, C_SET_LX, 0), put1(e, C_SET_LY, 0); }
static void finish_neutral_y(Entity *e) { put1(e, C_SET_LY, 0), put(e, C_DONE); }
static void finish_neutral(Entity *e) { neutral(e), put(e, C_DONE); }
static void back_to_x1c(Entity *e) { MeleeCpu *c = CPU(e); c->x18 = c->x1C; put(e, C_DONE); }
static void hold_up_one(Entity *e) { put1(e, C_SET_LX, 0), put1(e, C_SET_LY, 0x7F), put1(e, C_WAIT, 1), finish_neutral_y(e); }
static void tap_a(Entity *e) { put(e, C_PRESS_A), put1(e, C_WAIT, 1), put(e, C_RELEASE_A); }
static void retap_a(Entity *e) { put(e, C_RELEASE_A), put1(e, C_WAIT, 1), tap_a(e), put(e, C_DONE); }
static void tap_r(Entity *e) { put(e, C_PRESS_R), put1(e, C_WAIT, 1), put(e, C_RELEASE_R); }
static void retap_r(Entity *e) { put(e, C_RELEASE_R), put1(e, C_WAIT, 1), tap_r(e), put(e, C_DONE); }
static void turn_away_from_ledge(Entity *e)
{
    put1(e, C_SET_LY, 0), put1(e, C_SET_LX, 0), put1(e, C_WAIT, 1), put1(e, C_LX_FORWARD, 0x7F), put1(e, C_WAIT, 1);
    put1(e, C_SET_LX, 0), put(e, C_DONE);
}
static void turn_around(Entity *e)
{
    neutral(e), put1(e, C_WAIT, 1), put1(e, C_LX_FORWARD, 0xB0), put1(e, C_WAIT, 1), put1(e, C_SET_LY, 0);
    put1(e, C_WAIT, 10), put1(e, C_SET_LX, 0), put(e, C_DONE);
}

// ref: ftcmdscript.c:ftCo_800B3E04 — the script's step: run commands until one waits
static void cmd_step(World *w, Entity *e)
{
    MeleeFollow *m = &X(e)->follow;
    MeleeCpu *c = &m->cpu;
    if (c->csp < 0 || c->duration == 0) return;
    if (--c->duration != 0) return;
    s32 i = c->csp;
#define ARG() (i < MELEE_CPU_SCRIPT ? c->buf[i++] : (s8)C_DONE)
    while (c->duration == 0) {
        if (i >= MELEE_CPU_SCRIPT) { c->duration = 0, c->csp = -1; return; }
        u8 op = (u8)c->buf[i++];
        switch (op) {
        case C_PRESS_A: m->buttons |= P_A; break;
        case C_RELEASE_A: m->buttons &= ~(u32)P_A; break;
        case C_PRESS_B: m->buttons |= P_B; break;
        case C_RELEASE_B: m->buttons &= ~(u32)P_B; break;
        case C_PRESS_X: m->buttons |= P_X; break;
        case C_RELEASE_X: m->buttons &= ~(u32)P_X; break;
        case C_PRESS_Y: m->buttons |= P_Y; break;
        case C_RELEASE_Y: m->buttons &= ~(u32)P_Y; break;
        case C_PRESS_START: m->buttons |= P_START; break;
        case C_RELEASE_START: m->buttons &= ~(u32)P_START; break;
        case C_PRESS_R: m->rt = 0xFF, m->buttons |= P_R; break;
        case C_RELEASE_R: m->rt = 0, m->buttons &= ~(u32)P_R; break;
        case C_PRESS_L: m->buttons |= P_L; break;
        case C_RELEASE_L: m->buttons &= ~(u32)P_L; break;
        case C_PRESS_Z: m->buttons |= P_Z; break;
        case C_RELEASE_Z: m->buttons &= ~(u32)P_Z; break;
        case C_PRESS_UP: m->buttons |= P_UP; break;
        case C_RELEASE_UP: m->buttons &= ~(u32)P_UP; break;
        case C_PRESS_DOWN: m->buttons |= P_DOWN; break;
        case C_RELEASE_DOWN: m->buttons &= ~(u32)P_DOWN; break;
        case C_PRESS_RIGHT: m->buttons |= P_RIGHT; break;
        case C_RELEASE_RIGHT: m->buttons &= ~(u32)P_RIGHT; break;
        case C_PRESS_LEFT: m->buttons |= P_LEFT; break;
        case C_RELEASE_LEFT: m->buttons &= ~(u32)P_LEFT; break;
        case C_PRESS_A_FOR: m->buttons |= P_A, c->duration = (u8)ARG(); break;
        case C_RELEASE_A_FOR: m->buttons &= ~(u32)P_A, c->duration = (u8)ARG(); break;
        case C_PRESS_B_FOR: m->buttons |= P_B, c->duration = (u8)ARG(); break;
        case C_RELEASE_B_FOR: m->buttons &= ~(u32)P_B, c->duration = (u8)ARG(); break;
        case C_PRESS_X_FOR: m->buttons |= P_X, c->duration = (u8)ARG(); break;
        case C_RELEASE_X_FOR: m->buttons &= ~(u32)P_X, c->duration = (u8)ARG(); break;
        case C_PRESS_Y_FOR: m->buttons |= P_Y, c->duration = (u8)ARG(); break;
        case C_RELEASE_Y_FOR: m->buttons &= ~(u32)P_Y, c->duration = (u8)ARG(); break;
        case C_SET_LX: m->lx = ARG(); break;
        case C_SET_LY: m->ly = ARG(); break;
        case C_SET_CX: m->cx = ARG(); break;
        case C_SET_CY: m->cy = ARG(); break;
        case C_SET_R: m->rt = (u8)ARG(); break;
        case C_SET_L: m->lt = (u8)ARG(); break;
        case C_RELEASE_ALL: m->buttons = 0; break;
        case C_WAIT: c->duration = (u8)ARG(); break;
        case C_L_TO_DEST: {
            s32 mag = ARG();
            f32 a = melee_atan2f(c->x54.y - py(e), c->x54.x - px(e));
            m->lx = (s8)(s32)((f32)mag * melee_cosf(a));
            m->ly = (s8)(s32)((f32)mag * melee_sinf(a));
            break;
        }
        case C_LX_TO_DEST: {
            s8 v = ARG();
            m->lx = c->x54.x > px(e) ? v : (s8)-v;
            break;
        }
        case C_L_TO_TARGET: {
            s32 mag = ARG();
            Entity *t = ent(w, c->x44);
            if (t) {
                f32 a = melee_atan2f(py(t) - py(e), px(t) - px(e));
                m->lx = (s8)(s32)((f32)mag * melee_cosf(a));
                m->ly = (s8)(s32)((f32)mag * melee_sinf(a));
            }
            break;
        }
        case C_LX_TO_TARGET: {
            s8 v = ARG();
            Entity *t = ent(w, c->x44);
            if (t) m->lx = px(t) < px(e) ? (s8)-v : v;
            break;
        }
        case C_LX_FORWARD: {
            s8 v = ARG();
            m->lx = facing(e) >= 0.0F ? v : (s8)-v;
            break;
        }
        case C_WAIT_IF_MOTION: {
            u8 ms = (u8)ARG();
            if (e->sm.id == ms) {
                c->duration = 1;
                return;   // (csP stays at the command after this one, as the game's)
            }
            break;
        }
        case C_SET_X18: c->x18 = (u8)ARG(); break;
        case C_L_TO_DEST_CLAMPED: {
            s32 step = ARG(), clamp = ARG();
            f32 a = melee_atan2f(c->x54.y - py(e), c->x54.x - px(e));
            f32 ca = melee_cosf(a), sa = melee_sinf(a);
            s32 vx = m->lx + (s8)(s32)((f32)step * ca), cx = (s8)(s32)((f32)clamp * ca);
            if (vx > cx) vx = cx;
            else if (vx < -cx) vx = -cx;
            m->lx = (s8)vx;
            s32 vy = m->ly + (s8)(s32)((f32)step * sa), cy = (s8)(s32)((f32)clamp * sa);
            if (vy > cy) vy = cy;
            if (vy < -cy) vy = -cy;
            m->ly = (s8)vy;
            break;
        }
        case C_LX_TO_DEST_CLAMPED: {
            s32 dx = ARG(), clamp = ARG();
            s32 v = c->x54.x > px(e) ? m->lx + dx : m->lx - dx;
            if (v > clamp) v = clamp;
            else if (v < -clamp) v = -clamp;
            m->lx = (s8)v;
            break;
        }
        case C_L_FORWARD_CLAMPED: {
            s32 dx = ARG(), clamp = ARG();
            s32 v = facing(e) > 0.0F ? m->lx + dx : m->lx - dx;
            if (v > clamp) v = clamp;
            else if (v < -clamp) v = -clamp;
            m->lx = (s8)v;
            break;
        }
        case C_DONE:
            c->duration = 0, c->csp = -1;
            return;
        default: break;   // (unknown commands take no argument and do nothing, as the game's switch)
        }
    }
#undef ARG
    c->csp = (s16)i;
}

// --- the destination (ref: ftCo_800A1F3C, ftCo_800A49B4, ftCo_800A7AAC) ------------------------------

// ref: ftCo_800A1F3C — the destination and its radius, unless a stage detour holds it (x60). (The detour
// table ftCo_803C6594 per stage, ftCo_800A1CC4, is not ported.)
static void set_dest(Entity *e, f32 x, f32 y, f32 r)
{
    MeleeCpu *c = CPU(e);
    if (c->x60 != 0) return;
    c->x54.x = x, c->x54.y = y, c->x38 = r;
}

static void dest_dist(Entity *e)   // ftCo_800A49B4
{
    MeleeCpu *c = CPU(e);
    f32 dx = px(e) - c->x54.x, dy = py(e) - c->x54.y;
    c->x5C = melee_sqrtf(dx * dx + dy * dy);
}

// ref: ftCo_800A7AAC — the destination: Popo's place (the floor under him when he is in the air), nudged to an
// island's end when he is near one, and the end of his island when Nana is not on it and below his level
static void dest_partner(World *w, Entity *e, const Entity *lead)
{
    MeleeCpu *c = CPU(e);
    Island is[ISLANDS_MAX];
    s32 n = islands(w, is);
    f32 r = c->x56C + reach(lead).mid;
    Vec2 lp = { px(lead), py(lead) };
    if (air(lead)) {
        Vec2 fl;
        s32 line;
        if (check_floor(w, lp.x, 10.0F + lp.y, lp.x, lp.y - 1000.0F, &fl, &line)) {
            s32 i = island_of(w, is, n, line);
            // (ftCo_800A2718: the islands the AI avoids on a few stages, not ported: none)
            set_dest(e, fl.x, fl.y, r);
            if (i >= 0) {
                if (absf(is[i].x14.x - c->x54.x) < 5.0F) set_dest(e, is[i].x14.x - 5.0F, is[i].x14.y, r);
                else if (absf(is[i].x8.x - c->x54.x) < 5.0F) set_dest(e, 5.0F + is[i].x8.x, is[i].x8.y, r);
            }
        }
        return;
    }
    Vec2 fl;
    if (check_floor(w, lp.x, 2.0F + lp.y, lp.x, lp.y - 2.0F, &fl, NULL)) set_dest(e, lp.x, lp.y, r);
    else set_dest(e, px(lead), py(lead), r);
    s32 mine = air(e) ? -1 : island_of(w, is, n, e->coll.floor_line);
    s32 his = island_of(w, is, n, lead->coll.floor_line);
    bool same = mine >= 0 && his == mine;
    if (same || e->sm.id == MS_CLIFFCATCH || e->sm.id == MS_CLIFFWAIT) return;
    if (his >= 0 && c->x54.y - py(e) > 0.0F) {
        if (c->x54.x - px(e) > 0.0F) {
            if (px(e) < is[his].x8.x) set_dest(e, 5.0F + is[his].x8.x, is[his].x8.y, r);
        } else if (px(e) > is[his].x14.x) {
            set_dest(e, is[his].x14.x - 5.0F, is[his].x14.y, r);
        }
    }
}

// ref: ftCo_800A3908 (right ends, arg1 = reachable only) and ftCo_800A4038 (left ends): the nearest island end
// that a drift can reach, as the recovery's destination
static bool ledge_dest(World *w, Entity *e, bool right_ends, bool reachable)
{
    MeleeCpu *c = CPU(e);
    f32 g = ATTR(w, e, gravity), tv = ATTR(w, e, terminal_velocity), drift = ATTR(w, e, air_drift_max);
    Vec3 pd = pos_delta(e);
    s32 frames = near0(g) ? 1000 : (s32)(-(-tv - pd.y) / g);
    Island is[ISLANDS_MAX];
    s32 n = islands(w, is);
    for (s32 i = 0; i < n; i++) {
        Vec2 end = right_ends ? is[i].x14 : is[i].x8;
        if (out_of_bounds(w, end.x, end.y)) continue;
        f32 dx = right_ends ? px(e) - end.x : end.x - px(e);
        if (!(dx > 0.0F)) continue;
        s32 t = (s32)(dx / drift);
        f32 y;
        if (frames <= 0) y = pd.y * (f32)t + py(e);
        else if (t < frames) y = py(e) + (pd.y * (f32)t - 0.5F * (g * melee_sqrtf((f32)t)));
        else y = py(e) + ((pd.y * (f32)frames - 0.5F * (g * melee_sqrtf((f32)frames))) - (f32)(t - frames) * tv);
        f32 x = right_ends ? end.x - 5.0F : 5.0F + end.x;
        bool ok = check_floor(w, x, 5.0F + end.y, x, end.y - 5.0F, NULL, NULL) && !out_of_bounds(w, x, end.y);
        if (reachable) {
            if (!(y + c->x558 < end.y) && ok) {
                set_dest(e, x, end.y, 5.0F);
                dest_dist(e);
                return true;
            }
        } else if (ok) {
            f32 ex = x - px(e), ey = end.y - py(e);
            if (c->x5C > melee_sqrtf(ex * ex + ey * ey)) {
                set_dest(e, x, end.y, 5.0F);
                dest_dist(e);
            }
        }
    }
    return false;
}

// ref: ftCo_800A8DE4 — once per recovery: the ledge to make for, the facing side's first
static void recovery_dest(World *w, Entity *e)
{
    MeleeCpu *c = CPU(e);
    if (c->fa_b2) return;
    c->fa_b2 = 1;
    c->x5C = 10000.0F;
    if (facing(e) > 0.0F) {
        if (!ledge_dest(w, e, false, true) && !ledge_dest(w, e, true, true)) ledge_dest(w, e, false, false);
    } else if (!ledge_dest(w, e, true, true) && !ledge_dest(w, e, false, true)) {
        ledge_dest(w, e, true, false);
    }
}

// --- the target (ref: ftCo_800A4BEC) -----------------------------------------------------------------

static bool gone(const Entity *t)   // inlineD1 / ftCo_800A1C44: asleep, dead, not in play
{
    return t->kind != SM_KIND_FIGHTER || t->sm.id <= MS_SLEEP;
}

static s16 pick_target(World *w, Entity *e)
{
    MeleeCpu *c = CPU(e);
    Entity *best = NULL;
    f32 bd = 0.0F;
    for (s32 i = 0; i < (s32)w->nentities; i++) {
        Entity *t = &w->entities[i];
        if (t == e || t->kind != SM_KIND_FIGHTER || t->game != e->game) continue;
        if (out_of_bounds(w, px(t), py(t)) || t->fighter.port == e->fighter.port || gone(t)) continue;   // (allies: the same player)
        if (c->f9_b0) {
            if ((s16)i == c->x48) return (s16)i;
            continue;
        }
        f32 dx = px(e) - px(t), dy = py(e) - py(t), d = melee_sqrtf(dx * dx + dy * dy);
        if (!best || bd > d) best = t, bd = d;
    }
    if (!best) {
        c->f9_b0 = 0;
        return -1;
    }
    c->f9_b0 = 1;
    c->x30 = (s32)(120.0F * (0.5F * (0.5F * randf(w, e, "cpu_target"))));
    c->x48 = (s16)entity_index(w, best);
    return c->x48;
}

// --- the AI's predicates ----------------------------------------------------------------------------

// ref: ftCo_800A21FC — the destination is on her island
static bool dest_on_island(World *w, Entity *e)
{
    if (air(e)) return false;
    Island is[ISLANDS_MAX];
    s32 n, mine = floor_island(w, e, is, &n);
    if (mine < 0) return false;
    return island_at(w, is, n, CPU(e)->x54.x, 5.0F + CPU(e)->x54.y, -10.0F) == mine;
}

// ref: ftCo_800A3554 — arrived: grounded on the destination's island, within its radius
static bool arrived(World *w, Entity *e, f32 extra)
{
    MeleeCpu *c = CPU(e);
    if (air(e) || !dest_on_island(w, e)) return false;
    f32 x = c->x54.x - px(e), y = c->x54.y - py(e);
    if (melee_sqrtf(x * x + y * y) < c->x38 + extra) {
        if (c->x60 != 0) {
            c->x60 = 0;
            c->x54 = c->x64;
            return false;
        }
        return true;
    }
    return false;
}

// ref: ftCo_800A28D0 — within 5 * k of her island's end ahead
static bool near_end_ahead(World *w, Entity *e, f32 k)
{
    Island is[ISLANDS_MAX];
    s32 n, i = floor_island(w, e, is, &n);
    if (i < 0) return false;
    f32 d = facing(e) > 0.0F ? absf(is[i].x14.x - px(e)) : absf(is[i].x8.x - px(e));
    return d < 5.0F * k;
}

static bool facing_dest(Entity *e) { return facing(e) * (CPU(e)->x54.x - px(e)) >= 0.0F; }   // ftCo_800A2BD4

static bool facing_target(World *w, Entity *e)   // ftCo_800A2C08
{
    Entity *t = ent(w, CPU(e)->x44);
    if (!t) return true;
    f32 d = px(t) - px(e);
    return absf(d) < 1.0F || d * facing(e) >= 0.0F;
}

static bool wall_touch(const Entity *e) { return (melee_cext(e)->env_flags & (MELEE_COLLIDE_LWALL_MASK | MELEE_COLLIDE_RWALL_MASK)) != 0; }

static bool on_platform(World *w, const Entity *e)   // mpLineGetFlags(floor) & LINE_FLAG_PLATFORM
{
    if (e->coll.floor_line < 0 || !world_stage(w)) return false;
    Stage st = world_stage_view(w);
    return e->coll.floor_line < st.nlines && (stage_line_flags(&st, e->coll.floor_line, 0) & SM_SURF_PASS);
}

// ref: ftCo_800A2C80 — off the stage: falling steeply in the air with no floor below, and nothing in bounds
// along her fall for 1000 units
static bool offstage(World *w, Entity *e)
{
    MeleeCpu *c = CPU(e);
    if (c->fa_b6 || !air(e)) return false;   // (on the ground: a stage's ignored floor only, none here)
    if (e->sm.id == MS_PASS) return false;   // (0xF4)
    Vec3 d = pos_delta(e);
    f32 mag = d.x * d.x + d.y * d.y;
    if (near0(mag) || d.y > 0.0F) return false;
    if (melee_atan2f(d.y, absf(d.x)) > -1.0471975F) return false;
    if (c->fa_b5) return false;
    f32 inv = 1.0F / melee_sqrtf(mag);
    f32 ax = melee_cext(e)->coll_cur.x, ay = ecb_bottom_y(e);
    f32 ex = 1000.0F * d.x * inv + ax, ey = 1000.0F * d.y * inv + ay;
    Vec2 q;
    if (check_floor(w, ax, ay, ex, ey, &q, NULL) && !out_of_bounds(w, q.x, q.y)) return false;
    if (check_lines(w, SM_LINE_LWALL, ax, ay, ex, ey, &q) && !out_of_bounds(w, q.x, q.y)) return false;
    if (check_lines(w, SM_LINE_RWALL, ax, ay, ex, ey, &q) && !out_of_bounds(w, q.x, q.y)) return false;
    return true;
}

// ref: ftCo_800A3498 — falling below the destination (or against a wall), out of reach of a floor below
static bool below_dest(Entity *e)
{
    MeleeCpu *c = CPU(e);
    if (c->fa_b5 || !air(e) || pos_delta(e).y > 0.0F) return false;
    if (wall_touch(e)) return true;
    return c->x54.y > reach(e).top + ecb_bottom_y(e);
}

// ref: ftCo_800A3234 — in the air, falling, the destination not far below, and a wall ahead or no floor
// crossed this frame while the destination is above the ECB's bottom
static bool needs_jump(World *w, Entity *e)
{
    MeleeCpu *c = CPU(e);
    if (c->fa_b6) return pos_delta(e).y < 0.1F;
    if (!air(e) || pos_delta(e).y > 0.0F || e->sm.id == MS_PASS) return false;
    if (melee_atan2f(c->x54.y - py(e), absf(c->x54.x - px(e))) < -1.3089969F) return false;
    u32 fl = melee_cext(e)->env_flags;
    if (facing(e) > 0.0F ? (fl & MELEE_COLLIDE_LWALL_MASK) : (fl & MELEE_COLLIDE_RWALL_MASK)) return true;
    const MeleeExt *x = melee_cext(e);
    f32 bot = e->coll.diamond.bottom;
    if (check_floor(w, x->coll_last.x, x->coll_last.y + bot, x->coll_cur.x, x->coll_cur.y + bot, NULL, NULL)) return false;
    return c->x54.y > x->coll_last.y + bot;
}

// --- moving (ref: ftCo_800A0148 .. ftCo_800AB224) -------------------------------------------------------

// ref: ftCo_800A0148 — a jump (toward the destination when it is more than 30 across)
static void jump(World *w, Entity *e)
{
    MeleeCpu *c = CPU(e);
    Stage st = world_stage_view(w);
    if (py(e) + c->x558 > st.blast.top) {
        finish_neutral(e);
    } else if (absf(c->x54.x - px(e)) > 30.0F) {   // (ftCo_800A1CA8, Fighter.x2168, is never set here)
        put(e, C_RELEASE_Y), put1(e, C_WAIT, 1), put1(e, C_L_TO_DEST, 0x7F), put(e, C_PRESS_Y), put1(e, C_WAIT, 10);
        put(e, C_RELEASE_Y), put1(e, C_WAIT, 1), put(e, C_DONE);
    } else {
        put(e, C_RELEASE_Y), neutral(e), put1(e, C_WAIT, 1), put(e, C_PRESS_Y), put1(e, C_WAIT, 10);
        put(e, C_RELEASE_Y), put1(e, C_WAIT, 1), put(e, C_DONE);
    }
}

// ref: ftCo_800A08F0 (Nana's branch) — down through a platform
static void drop_through(Entity *e)
{
    neutral(e);
    if (e->sm.id == MS_SQUATRV || e->sm.id == MS_SQUAT || e->sm.id == MS_SQUATWAIT) {
        put1(e, C_WAIT, 1), put(e, C_DONE);
        return;
    }
    put1(e, C_WAIT, 1), put1(e, C_SET_LY, -0x7F), put1(e, C_WAIT, 5), neutral(e), put1(e, C_WAIT, 1), put(e, C_DONE);
}

// ref: ftCo_800A96B8 — the up special (Nana: the default, diagonally toward the destination)
static void up_special(Entity *e)
{
    put1(e, C_SET_LY, 0x58), put1(e, C_LX_TO_DEST, 0x58), put1(e, C_PRESS_B_FOR, 1), put(e, C_RELEASE_B);
    put1(e, C_LX_TO_DEST, 0x7F), put(e, C_DONE);
}

// the fall's height at the frame it has crossed dx (ref: the inlined predictions of ftCo_800A9904, ftCo_800A9CB4)
static f32 fall_y(World *w, Entity *e, f32 t)
{
    f32 g = ATTR(w, e, gravity), tv = ATTR(w, e, terminal_velocity);
    Vec3 pd = pos_delta(e);
    f32 tt = near0(g) ? 1000.0F : -(-tv - pd.y) / g;
    if (tt <= 0.0F) return pd.y * t + py(e);
    if (t < tt) return (f32)((f64)py(e) + ((f64)(pd.y * t) - 0.5 * (f64)(g * melee_sqrtf(t))));   // (in double, as the game's)
    return (f32)((f64)py(e) + ((f64)(pd.y * tt) - 0.5 * (f64)(g * melee_sqrtf(tt)) - (f64)((t - tt) * tv)));
}

// ref: ftCo_800A9904 — the recovery's step: a jump or the up special when below the destination, else drift
static void recover(World *w, Entity *e)
{
    MeleeCpu *c = CPU(e);
    if (below_dest(e)) {
        if (ATTR(w, e, max_jumps) > e->fighter.jumps_used) {
            put1(e, C_L_TO_DEST, 0x7F), put(e, C_PRESS_Y), put1(e, C_WAIT, 1), put(e, C_RELEASE_Y), put(e, C_DONE);
        } else {
            up_special(e);
        }
    } else if (c->fa_b5) {
        f32 dx = c->x54.x - px(e);
        f32 t = near0(pos_delta(e).x) ? 1000.0F : dx / pos_delta(e).x;
        f32 y = fall_y(w, e, t);
        s32 stick = (s32)(4.7000003F * (f32)(c->level + 1) + 80.0F);
        if (t < 0.0F || y < c->x54.y) put1(e, C_LX_TO_DEST, stick);
        else put1(e, C_SET_LX, 0);
        finish_neutral_y(e);
    } else if (check_lines(w, SM_LINE_CEIL, px(e), py(e), c->x54.x, c->x54.y, NULL)) {
        put1(e, C_LX_TO_DEST, 0x81), finish_neutral_y(e);
    } else {
        put1(e, C_LX_TO_DEST, 0x7F), finish_neutral_y(e);
    }
}

// ref: ftCo_800A9CB4 — in the air toward the destination: a jump when one is needed, else drift so the fall
// meets it
static void air_approach(World *w, Entity *e)
{
    MeleeCpu *c = CPU(e);
    if (needs_jump(w, e)) {
        if (ATTR(w, e, max_jumps) > e->fighter.jumps_used) {
            if (c->fa_b6) {
                put1(e, C_SET_LY, 0), put1(e, C_LX_FORWARD, 0x7F), put(e, C_PRESS_Y), put1(e, C_WAIT, 1);
                put(e, C_RELEASE_Y), put(e, C_DONE);
            } else {
                put1(e, C_L_TO_DEST, 0x7F), put(e, C_PRESS_Y), put1(e, C_WAIT, 1), put(e, C_RELEASE_Y), put(e, C_DONE);
            }
            return;
        }
        // (the stage cases of inline0 / inline1: Great Bay, Fourside, Icicle Mountain, Big Blue's cruise; and a
        // small fighter: none here)
        if (e->posture.scale < 1.0F) {
            up_special(e);
            return;
        }
    }
    if (c->fa_b6) {
        put1(e, C_SET_LX, 0x81), finish_neutral_y(e);
        return;
    }
    f32 dx = c->x54.x - px(e);
    f32 t = !near0(pos_delta(e).x) ? dx / pos_delta(e).x : absf(dx) > 0.0F ? -1.0F : 0.0F;
    f32 y = fall_y(w, e, t);
    if (t < 0.0F) {
        put1(e, C_LX_TO_DEST, 0x7F);
    } else if (y < c->x54.y) {
        s32 step = (s32)(c->x54.y - y) * 2;
        if (step > 0x20) step = 0x20;
        put2(e, C_LX_TO_DEST_CLAMPED, step, 0x7F);
    } else {
        put1(e, C_SET_LX, 0);
    }
    finish_neutral_y(e);
}

// ref: ftCo_800AA320 (Nana: 0x40 a step, up to 0x7F, whatever her level)
enum { NANA_STEP = 0x40, NANA_CLAMP = 0x7F };

// ref: ftCo_800AA42C — walk or run on her island toward the destination, easing off inside x3C of it
static void walk(World *w, Entity *e)
{
    MeleeCpu *c = CPU(e);
    if (e->sm.id == MS_OTTOTTO || e->sm.id == MS_OTTOTTOWAIT) {
        turn_away_from_ledge(e);
        return;
    }
    if (!facing_dest(e)) {
        turn_around(e);
        return;
    }
    f32 dx = c->x54.x - px(e), dy = c->x54.y - py(e), dist = melee_sqrtf(dx * dx + dy * dy), nr = c->x38;
    if (dist - nr > c->x3C) {
        put1(e, C_SET_LY, 0);
        if (c->f8_b0) {
            if (e->sm.id == MS_DASH || e->sm.id == MS_RUN || e->sm.id == MS_TURNRUN) {
                put1(e, C_LX_TO_DEST, 0x7F);
            } else {
                put1(e, C_LX_TO_DEST, 0), put1(e, C_WAIT, 2), put1(e, C_LX_TO_DEST, 0x7F);
            }
        } else {
            put2(e, C_LX_TO_DEST_CLAMPED, NANA_STEP, NANA_CLAMP);
        }
    } else if (dist > nr) {
        put1(e, C_SET_LY, 0);
        f32 clamp = (f32)NANA_CLAMP, far = c->x3C;
        s32 v;
        if (dist > far) {
            v = (s32)clamp;
        } else if (dist < nr) {
            v = 0;
        } else {
            f32 raw = 127.0F * CD(w, horizontal_stick_deadzone);
            if (raw > clamp) raw = clamp;
            if (raw < 80.0F) raw = 80.0F;
            v = (s32)(raw + (dist - nr) / (far - nr) * (clamp - raw));
            if (v > (s32)clamp) v = (s32)clamp;
        }
        put2(e, C_LX_TO_DEST_CLAMPED, NANA_STEP, v);
    } else {
        neutral(e);
    }
    put(e, C_DONE);
}

static void walk_forward(Entity *e) { put1(e, C_SET_LY, 0), put2(e, C_L_FORWARD_CLAMPED, NANA_STEP, NANA_CLAMP), put(e, C_DONE); }

// ref: ftCo_800AA844 — the destination ahead and not much above: walk on, jumping at her island's end
static void walk_level(World *w, Entity *e)
{
    MeleeCpu *c = CPU(e);
    if (e->sm.id == MS_OTTOTTO || e->sm.id == MS_OTTOTTOWAIT) {
        turn_away_from_ledge(e);
        return;
    }
    if (near_end_ahead(w, e, 1.0F)) {
        if (c->x54.y > py(e) || absf(c->x54.x - px(e)) > 40.0F || wall_touch(e)) jump(w, e);
        else walk_forward(e);
        return;
    }
    if (wall_touch(e)) jump(w, e);
    else walk_forward(e);
}

// ref: ftCo_800AABC8 — on, away from a teeter
static void walk_on(Entity *e)
{
    if (e->sm.id == MS_OTTOTTO || e->sm.id == MS_OTTOTTOWAIT) turn_away_from_ledge(e);
    else walk_forward(e);
}

// ref: ftCo_800AACD0 — the destination well below: down through a platform, or walk off her island toward it
static void walk_down(World *w, Entity *e)
{
    if (e->sm.id == MS_OTTOTTO || e->sm.id == MS_OTTOTTOWAIT) {
        turn_away_from_ledge(e);
        return;
    }
    if (on_platform(w, e)) {
        drop_through(e);
        return;
    }
    Island is[ISLANDS_MAX];
    s32 n, i = floor_island(w, e, is, &n);
    if (i >= 0) {
        // (mpIsland_8005ACE8: its ends where its lines are now; the stages here don't move them)
        MeleeCpu *c = CPU(e);
        if ((c->x54.x < is[i].x8.x || c->x54.x > is[i].x14.x) && !facing_dest(e)) {
            turn_around(e);
            return;
        }
    }
    if (wall_touch(e)) {   // (not on Icicle Mountain)
        jump(w, e);
        return;
    }
    walk_forward(e);
}

// ref: ftCo_800AB224 — on the ground toward the destination: walk on her island, else by its angle: jump up to
// it, walk along, or go down
static void ground_approach(World *w, Entity *e)
{
    MeleeCpu *c = CPU(e);
    // (xFA_b6, Corneria's fin, and the xF9_b1 dash attack of a target ahead are not reached: Nana's xF9_b1 is false)
    if (dest_on_island(w, e)) {
        walk(w, e);
        return;
    }
    f32 adx = absf(c->x54.x - px(e)), dy = c->x54.y - py(e);
    f32 ang = (adx < 0.00001F && adx > -0.00001F) ? (dy > 0.0F ? 1.5707964F : -1.5707964F) : melee_atan2f(dy, adx);
    if (ang > 0.61086524F) {
        const MeleeExt *x = melee_cext(e);
        if (check_lines(w, SM_LINE_CEIL, x->coll_cur.x, x->coll_cur.y, x->coll_cur.x, c->x54.y, NULL)) {
            if (near_end_ahead(w, e, 1.0F)) turn_around(e);
            else walk_on(e);   // (ftCo_800AAF48: Great Bay's islands only)
        } else if (!facing_dest(e)) {
            if (ang < 1.3089969F) turn_around(e);
            else walk_on(e);
        } else {
            jump(w, e);
        }
    } else if (ang > -0.78539816F) {
        if (!facing_dest(e)) turn_around(e);
        else walk_level(w, e);
    } else {
        walk_down(w, e);
    }
}

// ref: ftCo_800ABA34 — behaviour 1: go to the destination
static void go(World *w, Entity *e)
{
    // (the kinds 11, 12, 16 and Zelda's first branches: not Nana's.) On the revival platform with no enemy to
    // fear (ftCo_800A5CE0: one with x221D_b6 or an x2168 hold; none here): down off it (ftCo_800A08F0)
    if (e->sm.id == MS_REBIRTHWAIT) drop_through(e);
    else if (air(e)) air_approach(w, e);
    else ground_approach(w, e);
}

// --- the other behaviours ------------------------------------------------------------------------------

// ref: ftCo_800AC7D4 — behaviour 5: down on the floor; stand up, or near the target, a get-up attack or a roll away
static void down(World *w, Entity *e)
{
    MeleeCpu *c = CPU(e);
    s32 ms = e->sm.id;
    s32 k = (ms == MS_DOWNBOUNDU || ms == MS_DOWNBOUNDU + 8) ? 1 : (ms == MS_DOWNWAITU || ms == MS_DOWNWAITU + 8) ? 2 : 0;
    if (k == 0) {
        back_to_x1c(e);
        return;
    }
    if (k == 1) {
        finish_neutral(e);
        return;
    }
    Entity *t = ent(w, pick_target(w, e));
    if (!t) {
        hold_up_one(e);
        return;
    }
    f32 dx = px(e) - px(t), dy = py(e) - py(t);
    if (melee_sqrtf(dx * dx + dy * dy) < 15.0F) {
        if (randf(w, e, "cpu_down") < 0.1F * (f32)c->level) {
            put1(e, C_SET_LY, 0), put1(e, C_SET_LX, 0), retap_a(e);
        } else {
            put1(e, C_SET_LX, px(t) - px(e) < 0.0F ? 0x50 : 0xB0), put1(e, C_SET_LY, 0), put1(e, C_WAIT, 0xA);
            put1(e, C_SET_LX, 0), put(e, C_DONE);
        }
    } else {
        hold_up_one(e);
    }
}

// ref: ftCo_800A0AF4 — leave a ledge: climb (0.6), roll (0.2), attack (0.1) or jump
static void ledge_leave(World *w, Entity *e)
{
    f32 r = randf(w, e, "cpu_ledge");
    if (r < 0.6F) {
        put1(e, C_SET_LX, 0), put1(e, C_SET_LY, 0x50), put1(e, C_WAIT, 1), finish_neutral_y(e);
    } else if (r < 0.8F) {
        retap_r(e);
    } else if (r < 0.9F) {
        retap_a(e);
    } else {
        put(e, C_RELEASE_Y), put1(e, C_WAIT, 1), put(e, C_PRESS_Y), put1(e, C_WAIT, 1), put(e, C_RELEASE_Y), put(e, C_DONE);
    }
}

// ref: ftCo_800ACB44 — behaviour 6: on a ledge; with the target near, a roll or an attack
static void ledge(World *w, Entity *e)
{
    MeleeCpu *c = CPU(e);
    if (e->sm.id == MS_CLIFFCATCH) {
        finish_neutral(e);
        return;
    }
    if (e->sm.id != MS_CLIFFWAIT) {
        back_to_x1c(e);
        return;
    }
    Entity *t = ent(w, pick_target(w, e));
    if (!t) {
        ledge_leave(w, e);
        return;
    }
    f32 dx = px(e) - px(t), dy = py(e) - py(t);
    if (c->f9_b2 && melee_sqrtf(dx * dx + dy * dy) < 30.0F) {
        if (0.1F * (f32)c->level > randf(w, e, "cpu_ledge2")) retap_r(e);
        else retap_a(e);
    } else {
        ledge_leave(w, e);
    }
}

// ref: ftCo_800A6700 — of the islands' ends (5 in from each), the one farthest from p
static bool far_end(World *w, Vec2 p, Vec2 *out)
{
    Island is[ISLANDS_MAX];
    s32 n = islands(w, is);
    f32 best = -1.0F;
    for (s32 i = 0; i < n; i++) {   // (ftCo_800A2718's avoided islands: none here)
        Vec2 ends[2] = { { is[i].x8.x + 5.0F, is[i].x8.y }, { is[i].x14.x - 5.0F, is[i].x14.y } };
        for (int k = 0; k < 2; k++) {
            Vec2 q = ends[k];
            if (!check_floor(w, q.x, q.y + 5.0F, q.x, q.y - 5.0F, NULL, NULL) || out_of_bounds(w, q.x, q.y)) continue;
            f32 dx = q.x - p.x, dy = q.y - p.y, d = dx * dx + dy * dy;
            if (d > best) best = d, *out = q;
        }
    }
    return !(best < 0.0F);
}

// ref: ftCo_800ABBA8 — behaviour 15: tumbling (DamageFall) from level 5: away from the target (the island end
// farthest from it), a tech when the floor is near (from 8), else drift there. (The shield against a target below
// in its own tumble is the game's too.)
static void tumble(World *w, Entity *e)
{
    MeleeCpu *c = CPU(e);
    Entity *tg = ent(w, c->x44);
    if (c->level < 5 || e->sm.id != MS_DAMAGEFALL) {
        c->x18 = c->x1C;
        put1(e, C_SET_LX, 0), put(e, C_RELEASE_R), put(e, C_DONE);
        return;
    }
    Vec2 away;
    if (tg && far_end(w, (Vec2){ px(tg), py(tg) }, &away)) set_dest(e, away.x, away.y, 5.0F);
    if (c->level > 7) {
        Vec2 fl;
        if (check_floor(w, px(e), py(e), px(e), py(e) - 1000.0F, &fl, NULL)) {
            f32 g = -ATTR(w, e, gravity), v = pos_delta(e).y, h = fl.y - ecb_bottom_y(e);
            s32 t;
            if (!near0(g)) t = (s32)((-melee_sqrtf(absf(2.0F * g * h + v * v)) - v) / g);
            else t = !near0(v) ? (s32)(h / v) : 100;
            if (t < 10) {
                put1(e, C_SET_LY, 0), put1(e, C_LX_TO_DEST, 0x7F), put(e, C_PRESS_R), put(e, C_DONE);
                return;
            }
        }
    }
    Entity *below = ent(w, pick_target(w, e));
    if (!below) {
        back_to_x1c(e);
        return;
    }
    if (py(below) < py(e)) {   // just above the target in its own tumble (motions 0x38, 0x3F): a shield, then down
        Reach rb = reach(below), rm = reach(e);
        if (absf(py(below) - py(e)) < rb.top + rm.top && absf(px(below) - px(e)) < 5.0F + (rb.mid + rm.mid) &&
            (below->sm.id == 0x38 || below->sm.id == 0x3F)) {
            put(e, C_RELEASE_R), put1(e, C_WAIT, 1), put(e, C_PRESS_R), put1(e, C_WAIT, 1), neutral(e), put(e, C_RELEASE_R);
            put1(e, C_WAIT, 0x32), put1(e, C_SET_LY, 0x81), put1(e, C_WAIT, 1), finish_neutral_y(e);
            return;
        }
    }
    f32 dx = c->x54.x - px(e);
    f32 t = near0(pos_delta(e).x) ? 1000.0F : dx / pos_delta(e).x;
    if (t < 0.0F || fall_y(w, e, t) < c->x54.y) put1(e, C_LX_TO_DEST, 0x7F);
    else put1(e, C_SET_LX, 0);
    finish_neutral_y(e);
}

// ref: ftCo_800AC30C — behaviour 16: held, buried or shouldered; mash the stick every third frame
static void mash(World *w, Entity *e)
{
    MeleeCpu *c = CPU(e);
    s32 ms = e->sm.id;
    if (!(ms == 224 || ms == 227 || (ms >= 266 && ms <= 270))) {
        back_to_x1c(e);
        return;
    }
    if (c->x7C % 3 == 0 && !((f32)c->level * 0.1F < randf(w, e, "cpu_mash"))) {
        put1(e, C_SET_LX, X(e)->follow.lx < 0 ? 0x7F : -0x7F);
        put(e, C_DONE);
    }
}

// ref: ftCo_800AC5A0 — behaviour 18: a launch's hitlag; DI along the launch (its stick as the game writes it,
// x and y crossed), and the shield for a tech when xFA_b1
static void hitlag_di(World *w, Entity *e)
{
    MeleeCpu *c = CPU(e);
    if (!H(e)->kb_hitlag) {
        c->x18 = c->x1C;
        put(e, C_RELEASE_R), put(e, C_DONE);
        return;
    }
    if (c->x7C % 120 > 120 - c->level * 12) {
        Vec2 kb = { e->kin.ch[KIN_KNOCKBACK].x, e->kin.ch[KIN_KNOCKBACK].y };
        f32 mag = melee_sqrtf(kb.x * kb.x + kb.y * kb.y);
        s8 sx = 0, sy = 0;   // (the game's are uninitialised for a zero launch)
        if (!near0(mag)) {
            f32 x = kb.x * (1.0F / mag), y = kb.y * (1.0F / mag);
            if (kb.x > 0.0F) sy = (s8)(s32)(127.0F * -y), sx = (s8)(s32)(127.0F * x);
            else sy = (s8)(s32)(127.0F * y), sx = (s8)(s32)(127.0F * -x);
        }
        put1(e, C_SET_LX, sy), put1(e, C_SET_LY, sx);
    } else {
        neutral(e);
    }
    if (c->fa_b1) put(e, C_PRESS_R);
    put1(e, C_WAIT, 1), put(e, C_DONE);
    (void)w;
}

// ref: ftCo_800ACD5C — behaviour 10: at the destination; face the target and wait (the charge-up specials and
// the taunt after a KO are not Nana's / not ported)
static void wait_there(World *w, Entity *e)
{
    if (!arrived(w, e, 1.0F)) {
        back_to_x1c(e);
        return;
    }
    if (!facing_target(w, e)) {
        turn_around(e);
        return;
    }
    finish_neutral(e);
}

// --- attacks (ref: ft/ftcpuattack.c) ----------------------------------------------------------------------

// PlCo.dat pData[22] (Fighter_804D64FC): the command scripts (+0) and, per fighter kind, its attack tables: +4 on
// the ground, +8 in the air, +0x10 against a shield, +0x1C against a target with no floor below
enum { T_SCRIPTS = 0x0, T_GROUND = 0x4, T_AIR = 0x8, T_SHIELD = 0x10, T_EDGE = 0x1C };

static const u8 *cpu_tables(World *w, DataAddr *base)
{
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    const u8 *pd = data_ptr(a, world_assets(w)->game_words[SM_GAME_MELEE][MELEE_WORD_PDATA]);
    DataAddr t = pd ? be_u32(pd + 22 * 4) : 0;
    if (base) *base = t;
    return t ? data_ptr(a, t) : NULL;
}

// the fighter's attack table at `off` (0: none)
static DataAddr attack_table(World *w, Entity *e, u32 off)
{
    const u8 *d = cpu_tables(w, NULL);
    if (!d) return 0;
    DataAddr arr = be_u32(d + off);
    if (!arr) return 0;
    return be_u32(data_ptr(world_data(w, SM_GAME_MELEE), arr) + 4u * melee_ft_row(melee_char(w, e)->base.kind));
}

// ref: ftCo_800B4880 — a command script of the table into the buffer (its arguments copied by the game's test,
// which looks at the first argument to decide on the second)
static void put_script(World *w, Entity *e, s32 idx)
{
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    const u8 *d = cpu_tables(w, NULL);
    if (!d || idx <= 0) return;
    DataAddr arr = be_u32(d + T_SCRIPTS);
    DataAddr s = arr ? be_u32(data_ptr(a, arr) + 4u * (u32)idx) : 0;
    if (!s) return;
    const u8 *p = data_ptr(a, s);
    for (s32 guard = 0; *p != C_DONE && guard < MELEE_CPU_SCRIPT; guard++) {
        put(e, *p);
        if (*p > C_ONE_ARG_END) put(e, *++p);
        if (*p > C_DONE) put(e, *++p);
        p++;
    }
    put(e, *p);
}

// ftCo_AttackEntry, big-endian in the table
typedef struct { s32 cmd, frames; f32 x08, x0C, x10, x14, weight; s32 every, level; } AttackEntry;
static AttackEntry entry_at(const u8 *p)
{
    AttackEntry a = { be_s32(p), be_s32(p + 4), be_f32(p + 8), be_f32(p + 12), be_f32(p + 16), be_f32(p + 20),
                      be_f32(p + 24), be_s32(p + 28), be_s32(p + 32) };
    return a;
}

// the place a fall reaches after t frames (the inlined predictions of ftCo_800B4AB0)
static f32 predict_y(f32 y, f32 vy, f32 g, f32 tv_neg, f32 t)
{
    f32 v = near0(g) ? 1000.0F : -(tv_neg - vy) / g;
    if (v <= 0.0F) return vy * t + y;
    if (t < v) return (f32)((f64)y + ((f64)(vy * t) - 0.5 * (f64)(g * melee_sqrtf(t))));
    return (f32)((f64)y + ((f64)(tv_neg * (t - v)) + ((f64)(vy * t) - 0.5 * (f64)(g * melee_sqrtf(v)))));
}

// ref: ftCo_800B4AB0 — of the table's attacks her level allows and the queues don't rule out, those whose box
// (scaled by x570) meets the target where both will be after the attack's frames; one of them by weight
static s32 pick_attack(World *w, Entity *e, Entity *t, DataAddr list)
{
    MeleeCpu *c = CPU(e);
    c->x74 = c->x6C = (Vec2){ 0.0F, 0.0F };
    f32 half = (f32)(0.5 * (f64)c->x570 + 0.5);
    if (!list) return 0;
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    f32 fg = ATTR(w, e, gravity), ftv = -ATTR(w, e, terminal_velocity);
    f32 tg = ATTR(w, t, gravity), ttv = -ATTR(w, t, terminal_velocity);
    Vec3 fv = pos_delta(e), tvv = pos_delta(t);
    Reach tr = reach(t);
    f32 right = facing(t) > 0.0F ? tr.f : tr.b, left = facing(t) > 0.0F ? tr.b : tr.f;
    f32 scale = e->posture.scale;
    AttackEntry picks[32];
    s32 n = 0;
    for (const u8 *p = data_ptr(a, list); be_s32(p) != 0 && n < 32; p += 0x24) {
        AttackEntry en = entry_at(p);
        if (en.level > c->level) continue;
        bool skip = false;
        for (s32 j = 0; j < c->xEC; j++) skip |= c->xCC[j] == en.cmd;
        if (skip) continue;
        f32 tt = (f32)en.frames;
        f32 relx = (tvv.x * tt + px(t)) - (fv.x * tt + px(e));
        f32 fy = air(t) ? predict_y(py(e), fv.y, fg, ftv, tt) : fv.y * tt + py(e);
        f32 rely;
        if (air(t)) {
            f32 v = near0(tg) ? 1000.0F : -(ttv - tvv.y) / tg;
            if (v <= 0.0F) rely = (tvv.y * tt + py(t)) - fy;
            else if (tt < v) rely = (f32)(((f64)(tvv.y * tt + py(t)) - 0.5 * (f64)(tg * melee_sqrtf(tt))) - (f64)fy);
            else rely = (f32)(((f64)(ttv * (tt - v)) + ((f64)(tvv.y * tt + py(t)) - 0.5 * (f64)(tg * melee_sqrtf(v)))) - (f64)fy);
        } else {
            rely = (tvv.y * tt + py(t)) - fy;
        }
        f32 dx0, dx1;
        if (facing(e) > 0.0F) dx0 = en.x08 * scale, dx1 = en.x0C * scale;
        else dx0 = -en.x0C * scale, dx1 = -en.x08 * scale;
        dx0 *= half, dx1 *= half;
        f32 up = en.x14 * scale * half, lo = en.x10 * scale * half;
        if (up > rely && lo < rely + tr.top && dx0 < relx + right && dx1 > relx - left) {
            if (c->xC8 != 0) {
                for (s32 j = 0; j < c->xC8 && n < 32; j++)
                    if (c->xA8[j] == en.cmd) picks[n++] = en;
            } else if (en.every > 0 ? c->x80 % en.every == 0 : c->x80 == 0) {   // (a zero modulus: PPC's divw leaves x80)
                picks[n++] = en;
            }
        }
    }
    if (n == 0) return 0;
    f32 r = randf(w, e, "cpu_attack"), sum = 0.0F;
    for (s32 i = 0; i < n; i++) sum += picks[i].weight;
    if (near0(sum)) return 0;
    f32 inv = (f32)(1.0 / (f64)sum), acc = 0.0F;
    for (s32 i = 0; i < n; i++) {
        acc += picks[i].weight;
        if (acc * inv >= r) {
            c->x6C = (Vec2){ scale * picks[i].x08, scale * picks[i].x10 };
            c->x74 = (Vec2){ scale * picks[i].x0C, scale * picks[i].x14 };
            return picks[i].cmd;
        }
    }
    return 0;
}

static void queue_cc(MeleeCpu *c, s32 v) { if (c->xEC < 8) c->xCC[c->xEC++] = v; }
static void queue_a8(MeleeCpu *c, s32 v) { if (c->xC8 < 8) c->xA8[c->xC8++] = v; }

// ref: ftCo_800B885C — the low levels' rests: true while the level holds back
static bool resting(const MeleeCpu *c)
{
    switch (c->level) {
    case 0: return !(c->x80 % 300 > 240);
    case 1: return !(c->x80 % 300 > 180);
    case 2: return !(c->x80 % 300 > 120);
    case 3: return !(c->x80 % 240 > 120);
    case 4: return !(c->x80 % 240 > 60);
    default: return false;
    }
}

static bool on_ledge(const Entity *t) { return t->sm.id == MS_CLIFFCATCH || t->sm.id == MS_CLIFFWAIT; }   // ftCo_800A3200
static bool lying(const Entity *t)   // ftCo_800A3134
{
    s32 ms = t->sm.id;
    return ms == MS_DOWNBOUNDU || ms == MS_DOWNBOUNDU + 8 || ms == MS_DOWNWAITU || ms == MS_DOWNWAITU + 8;
}

// ref: ftCo_800B8A9C — an attack on the target from the tables, by her place and its state
static bool want_attack(World *w, Entity *e)
{
    MeleeCpu *c = CPU(e);
    if (!c->f9_b2) return false;
    Entity *t = ent(w, c->x44);
    c->xEC = 0, c->xC8 = 0;
    if (!t || e->sm.id == MS_PASS || gone(t) || resting(c)) {
        c->xA4 = 0;
        return false;
    }
    if ((t->sm.id >= MS_CATCH && t->sm.id <= MS_ESCAPEAIR) || t->posture.scale > e->posture.scale) {
        queue_cc(c, 0x28), queue_cc(c, 0x29);
    }
    // (ftCo_800B77E8: the other fighters' exclusions; none for Nana)
    s32 r;
    if (air(e)) {
        // ftCo_800B89CC (Kongo Jungle's middle and Bowser's case aside)
        if ((on_ledge(t) || (c->f9_b4 && c->level >= 4)) && (r = pick_attack(w, e, t, attack_table(w, e, T_AIR))) != 0) {
            c->xA4 = r;
            return true;
        }
        c->xA4 = 0;
        return false;
    }
    if (lying(t) || on_ledge(t)) {
        queue_a8(c, 0xA), queue_a8(c, 0xE);
        if ((r = pick_attack(w, e, t, attack_table(w, e, T_GROUND))) != 0) {
            c->xA4 = r;
            return true;
        }
        c->xA4 = 0;
        return false;
    }
    // (a held weapon's table, x18: no items here)
    if (c->level > 5 && (t->sm.id == MS_GUARDON || t->sm.id == MS_GUARD) &&
        (r = pick_attack(w, e, t, attack_table(w, e, T_SHIELD))) != 0) {
        c->xA4 = r;
        return true;
    }
    if (!on_ledge(t) && !check_floor(w, px(t), 5.0F + py(t), px(t), py(t) - 1000.0F, NULL, NULL) &&
        (r = pick_attack(w, e, t, attack_table(w, e, T_EDGE))) != 0) {
        c->xA4 = r;
        c->f8_b7 = 1;
        return true;
    }
    if ((r = pick_attack(w, e, t, attack_table(w, e, T_GROUND))) != 0) {
        c->xA4 = r;
        return true;
    }
    c->xA4 = 0;
    return false;
}

static void clear_target_finish(Entity *e)   // ftCo_CpuClearTargetAndFinish
{
    MeleeCpu *c = CPU(e);
    c->x44 = -1;
    c->x18 = c->x1C;
    put(e, C_DONE);
}

// ref: ftCo_800B630C — in an attack (the common ones, or any state of her own)
static bool attacking(const Entity *e) { return (e->sm.id >= MS_ATTACK11 && e->sm.id <= MS_ATTACKAIRLW) || e->sm.id >= MS_COUNT; }

// ref: ftCo_800B63D8 — a wait before the attack, shorter with the level
static void attack_delay(World *w, Entity *e)
{
    f32 r = randf(w, e, "cpu_attack_wait");
    static const s32 kSpan[9] = { 40, 35, 30, 25, 25, 20, 15, 10, 5 }, kAdd[9] = { 5, 5, 5, 5, 0, 0, 0, 0, 0 };
    s32 lv = CPU(e)->level;
    if (lv >= 0 && lv < 9) put1(e, C_WAIT, (s32)((f32)kSpan[lv] * r) + kAdd[lv]);
}

// ref: ftCo_800B658C — behaviour 2: the attack picked, after its wait; picked again when it was spent
static void attack(World *w, Entity *e)
{
    MeleeCpu *c = CPU(e);
    if (!ent(w, c->x44)) {
        clear_target_finish(e);
        return;
    }
    // (xF8_b6, the dash attack of ftCo_800BA2E8, is not set on Nana's path)
    if (attacking(e)) {
        put(e, C_DONE);
        c->xA4 = 0;
        return;
    }
    if (c->xA4 == 0) {
        if (!air(e) && !facing_target(w, e)) {
            turn_around(e);   // ftCo_800A0098
            return;
        }
        if (!want_attack(w, e)) {
            clear_target_finish(e);
            return;
        }
    }
    attack_delay(w, e);
    put_script(w, e, c->xA4);
    c->xA4 = 0;
}

// ref: ftCo_800B732C — a target on a ledge above (steeply, no ceiling between): jump at it (her xF9_b3 is
// false, so not the other cases)
static s32 want_jump_at(World *w, Entity *e)
{
    Entity *t = ent(w, CPU(e)->x44);
    if (!t || air(e) || !on_ledge(t) || py(t) < py(e)) return 0;
    if (check_lines(w, SM_LINE_CEIL, px(e), py(e), px(t), py(t), NULL)) return 0;
    return melee_atan2f(py(t) - py(e), absf(px(t) - px(e))) > 1.3089969F ? 1 : 0;
}

// ref: ftCo_800B7180 — behaviour 8: the jump at a target above, then drift to it
static void jump_at(World *w, Entity *e)
{
    MeleeCpu *c = CPU(e);
    Entity *t = ent(w, c->x44);
    if (!t) {
        c->x18 = c->x1C, c->f8_b34 = 0;
        put(e, C_DONE);
    }
    Stage st = world_stage_view(w);
    switch (c->f8_b34) {
    case 1:   // ftCo_800A05F4
        if (py(e) + c->x558 > st.blast.top) finish_neutral(e);
        else {
            neutral(e), put(e, C_RELEASE_Y), put1(e, C_WAIT, 1), put1(e, C_L_TO_TARGET, 0x7F), put(e, C_PRESS_Y);
            put1(e, C_WAIT, 10), put(e, C_RELEASE_Y), put1(e, C_WAIT, 1), put(e, C_DONE);
        }
        c->f8_b34 = 3;
        break;
    case 2:   // ftCo_800A0798
        neutral(e), put(e, C_RELEASE_Y), put1(e, C_WAIT, 1), put1(e, C_LX_TO_TARGET, 0x7F), put(e, C_PRESS_Y);
        put1(e, C_WAIT, 1), put(e, C_RELEASE_Y), put1(e, C_WAIT, 5), put(e, C_DONE);
        c->f8_b34 = 3;
        break;
    case 3:
        if (air(e) && t) {
            if (pos_delta(e).y > 0.0F) {
                put1(e, C_SET_LY, 0), put1(e, C_LX_TO_TARGET, 0x7F), put(e, C_DONE);
                break;
            }
            if (py(t) > py(e)) {
                neutral(e), put(e, C_RELEASE_Y), put1(e, C_WAIT, 1), put1(e, C_L_TO_TARGET, 0x7F), put(e, C_PRESS_Y);
                put1(e, C_WAIT, 10), put(e, C_RELEASE_Y), put1(e, C_WAIT, 1), put(e, C_DONE);
                break;
            }
        }
        c->x18 = c->x1C, c->f8_b34 = 0;
        put(e, C_DONE);
        break;
    default:
        c->x18 = c->x1C, c->f8_b34 = 0;
        put(e, C_DONE);
        break;
    }
}

// --- the behaviour pick (ref: ftCo_800ADE48) ---------------------------------------------------------------

static void select_behaviour(World *w, Entity *e)
{
    MeleeCpu *c = CPU(e);
    // the destination kept on a floor inside the blast zones: else the floor under her, or her place
    Vec2 fl;
    bool keep = check_floor(w, c->x54.x, c->x54.y + 5.0F, c->x54.x, c->x54.y - 5.0F, NULL, NULL) &&
                !out_of_bounds(w, c->x54.x, c->x54.y);
    if (!keep) {
        c->fa_b2 = 0;
        if (air(e) && check_floor(w, px(e), py(e), px(e), py(e) - 1000.0F, &fl, NULL)) c->x54 = fl;
        else c->x54 = (Vec2){ px(e), py(e) };
    }
    dest_dist(e);
    if (c->x88 > 0) c->x88--;
    if (c->x7C % 400 == 0) c->f8_b5 = randf(w, e, "cpu_select") > 0.5F;
    // (x94: Fighter.x221B_b5, cleared; not read by Nana's behaviours)
    s32 cur = c->x18;
    if (cur == 0x12) return;
    if (H(e)->kb_hitlag) {   // launched: DI (and from level 1, maybe a tech)
        c->f9_b0 = 0;
        c->fa_b1 = 0.1F * (f32)c->level > randf(w, e, "cpu_select");
        reset_pad(e);
        c->x18 = 0x12;
        return;
    }
    if (cur == 0x11) return;   // (the barrel: not here)
    s32 ms = e->sm.id;
    if (cur == 0x13) return;
    if (ms == 0x131 || ms == 0x132) {
        reset_pad(e);
        c->x18 = 0x13;
        return;
    }
    if (cur == 5) return;
    if (ms == MS_DOWNBOUNDU || ms == MS_DOWNBOUNDU + 8 || ms == MS_DOWNWAITU || ms == MS_DOWNWAITU + 8) {   // 0xB7 0xBF 0xB8 0xC0
        reset_pad(e);
        c->x18 = 5;
        return;
    }
    if (cur == 6) return;
    if (ms == MS_CLIFFCATCH || ms == MS_CLIFFWAIT) {
        reset_pad(e);
        c->x18 = 6;
        return;
    }
    if (cur == 9) return;
    if (ms == MS_CATCHWAIT) {
        reset_pad(e);
        c->x18 = 9;
        return;
    }
    if (c->x18 == 4) return;
    if (offstage(w, e)) {
        reset_pad(e);
        c->x18 = 4;
        return;
    }
    cur = c->x18;
    if (cur == 0xF) return;
    if (c->level >= 5 && ms == MS_DAMAGEFALL) {
        reset_pad(e);
        c->x18 = 0xF;
        return;
    }
    if (cur == 0x10) return;
    if (ms == 224 || ms == 227 || (ms >= 266 && ms <= 270)) {
        reset_pad(e);
        c->x18 = 0x10;
        return;
    }
    // (7: items. 3: the defence pick, ftCo_800B9CBC, wants xF9_b5, false on Nana's path)
    if (c->x18 == 2) return;
    if (want_attack(w, e)) {
        reset_pad(e);
        c->x18 = 2;
        return;
    }
    if (c->x18 == 8) return;
    if ((c->f8_b34 = (u8)want_jump_at(w, e)) != 0) {
        c->x18 = 8;
        return;
    }
    // (13, 14: items)
    if (c->x18 == 0xA) return;
    if (c->x20 != 0 && arrived(w, e, 0.0F)) c->x18 = c->x20;
}

// --- the runner (ref: ftCo_800B2790) -------------------------------------------------------------------------

static void run_behaviour(World *w, Entity *e)
{
    MeleeCpu *c = CPU(e);
    if (c->csp >= 0 || c->duration != 0) return;
    c->x80++;
    c->f8_b7 = 0;
    c->wpos = 0;
    // (ftCo_800ADC28: the charge-up specials' release, not Nana's)
    switch (c->x18) {
    case 1: go(w, e); break;
    case 2: attack(w, e); break;
    case 4:
        recovery_dest(w, e);
        if (!air(e)) {
            back_to_x1c(e);
            c->fa_b2 = 0;
        } else {
            recover(w, e);
        }
        break;
    case 5: down(w, e); break;
    case 6: ledge(w, e); break;
    case 8: jump_at(w, e); break;
    case 9: back_to_x1c(e); break;   // (the throw, ftCo_800B683C: not ported)
    case 10: wait_there(w, e); break;
    case 15: tumble(w, e); break;
    case 16: mash(w, e); break;
    case 18: hitlag_di(w, e); break;
    case 19:
        if (e->sm.id == 0x131 || e->sm.id == 0x132) finish_neutral(e);
        else back_to_x1c(e);
        break;
    case 0:
        reset_pad(e);
        put(e, C_DONE);
        break;
    default: put(e, C_DONE); break;
    }
    // ftCo_800B49F4: the script ends and starts next frame's step
    put(e, C_DONE);
    c->csp = 0;
    c->duration = 1;
}

// --- the CPU step (ref: ftCo_800B3900) -----------------------------------------------------------------------

// ref: ftCo_800A101C for CpuKind_Nana: her AI at its creation. The game makes every fighter's CPU data at its
// creation, each drawing two numbers (x7C, then ftCo_800B9704's x34): Popo's are drawn just before hers.
void melee_cpu_init(World *w, Entity *p, bool after_leader)
{
    MeleeCpu *c = CPU(p);
    memset(c, 0, sizeof *c);
    if (after_leader) {
        (void)randf(w, p, "cpu_init");
        (void)randf(w, p, "cpu_init_x34");
    }
    c->x3C = 15.0F;
    c->level = 0;
    c->x18 = c->x1C = 1;
    c->x20 = 0xA;
    c->x38 = 5.0F;
    c->x44 = c->x48 = -1;
    Vec2 fl;
    if (check_floor(w, px(p), 10.0F + py(p), px(p), py(p) - 1000.0F, &fl, NULL)) c->x54 = c->x64 = fl;
    else c->x54 = c->x64 = (Vec2){ px(p), py(p) };
    s32 r = (s32)(10.0F * randf(w, p, "cpu_init"));
    c->x7C = c->x80 = r;
    c->csp = -1;
    c->fa_b34 = 1;
    f32 g = ATTR(w, p, gravity), v = ATTR(w, p, jump_v_initial_velocity) * ATTR(w, p, air_jump_v_multiplier);
    c->x558 = near0(g) ? 10.0F : (f32)((f64)v * (f64)v / (2.0 * (f64)g));
    c->x570 = 1.0F;
    c->x34 = (s32)((f32)(10 - c->level) * (randf(w, p, "cpu_init_x34") * 15.0F + 15.0F) + 10.0F);   // ftCo_800B9704
    c->x56C = 1.0F;
}

// ref: ftCo_800B33B0 — every frame before the behaviours
void melee_cpu_pre(World *w, Entity *e)
{
    MeleeCpu *c = CPU(e);
    if (c->x7C % 300 == 0) c->fa_b34 = randf(w, e, "cpu_tick") < 0.04F * (f32)c->level + 0.3F;
    Vec2 fl;
    c->fa_b5 = check_floor(w, px(e), 10.0F + py(e), px(e), py(e) - 1000.0F, &fl, NULL) && !out_of_bounds(w, fl.x, fl.y);
    const MeleeExt *x = melee_cext(e);
    f32 vx = x->coll_cur.x - x->coll_last.x, vy = x->coll_cur.y - x->coll_last.y;
    if (melee_sqrtf(vx * vx + vy * vy) < 0.01F) c->x84++;
    else c->x84 = 0;
    if (c->f9_b0) {
        if (c->x30 != 0) c->x30--;
        else c->f9_b0 = 0;
    } else {
        c->x30 = (s32)(120.0F * (0.5F * (0.5F * randf(w, e, "cpu_tick"))));
    }
    if (c->x60 != 0 && --c->x60 == 0) c->x54 = c->x64;
    // (the destination riding its floor, mpGetSpeed / grLib_801C9E60: the stages here don't move)
    if (c->x7C % 30 == 0) c->x570 = (f32)(0.05 * (f64)(c->level + 1) + 0.05 * (f64)randf(w, e, "cpu_tick"));
    if (c->x7C % 600 == 0) {   // ftCo_800A0CB0 (Nana: 1.0)
        f32 r = randf(w, e, "cpu_spacing");
        c->x56C = 1.0F - r * r * r;
    }
    // (xFA_b6: Corneria's fin)
}

// ftCo_CpuShouldAct
static bool should_act(Entity *e)
{
    MeleeCpu *c = CPU(e);
    if (c->x18 != c->x20 && c->x18 != c->x1C) c->x60 = 0;
    if (c->x18 == 4) return false;
    c->fa_b2 = 0;
    return true;
}

// ref: ftCo_800B101C's synced branch: the destination stays Popo's
void melee_cpu_synced(World *w, Entity *e, const Entity *lead) { dest_partner(w, e, lead); }

// ref: ftCo_800B0760 — out of sync
void melee_cpu_desynced(World *w, Entity *e, const Entity *lead)
{
    MeleeCpu *c = CPU(e);
    c->f8_b0 = 1;
    c->f9_b2 = c->f9_b4 = 1;
    c->f9_b3 = c->f9_b5 = c->f9_b6 = c->f9_b7 = c->f9_b1 = 0;
    c->x44 = pick_target(w, e);
    // (the items she might go for: not ported, items are off in her scenarios)
    if (should_act(e)) {
        if (X(e)->follow.upb) recovery_dest(w, e);
        else dest_partner(w, e, lead);
    }
    select_behaviour(w, e);
}

bool melee_cpu_acting(const Entity *e) { return melee_cext(e)->follow.cpu.x18 != 4; }   // ftCo_CpuShouldAct's test, without its writes

void melee_cpu_on_resync(Entity *e)
{
    MeleeCpu *c = CPU(e);
    c->x18 = 0;
    c->f9_b2 = c->f9_b4 = 0;
}

void melee_cpu_on_desync(Entity *e) { MeleeCpu *c = CPU(e); c->x18 = c->x1C; }

void melee_cpu_run(World *w, Entity *e)
{
    run_behaviour(w, e);
    cmd_step(w, e);
}

void melee_cpu_level(Entity *e, f32 leader_percent)
{
    s32 v = (s32)(leader_percent / 20.0F);
    CPU(e)->level = v > 9 ? 9 : v;
}

void melee_cpu_tick_end(Entity *e) { CPU(e)->x7C++; }
