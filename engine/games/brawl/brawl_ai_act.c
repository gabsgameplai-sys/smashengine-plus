// brawl_ai_act.c — Brawl's CPU acts for Nana: the act mode (aiInput mode 124) of her controller after a desync. An act is a script of the game's AI
// data (claim brawl.nana.ai-data: the user's own Fighter.pac ai_common and FitPopoMotionEtc.pac ai_nana, loaded by brawl_match.c), picked by
// aiParam::select_action from the situation table of her AIPD and run by aiAct::update, one pass a frame, setting her stick and buttons.
//
// The script language (aiAct::update 0x80917190, its commands {opcode u8, argument count u8, size u16, 32-bit arguments}):
//   0 end the act        1 / 2 set a work float (a pair)      3 label (the next frame resumes here)   4 return (from a call; else wait a frame)
//   5 go to the next label (or the label of that id)   28 call the label of that id   6 / 7 if / if not, chained by 22 / 23 (or, or not) and
//   24 / 25 (and, and not) left to right   8 else   9 end if   10 add to the stick (x times the facing)   31 the same, x as it is   11 buttons
//   12..15 / 16..19 add, subtract, multiply, divide (a pair)   20 back to the label   21 a random value   26 set the frame count   27 end with
//   another act next   29 / 39 / 49 the return goal (aiAct::get_return_goal) or the nearer end of the floor   30 absolute values   32 / 33 wait in
//   the air / until free on the ground   34 / 35 end after a count / within a range of the floor's end   42 the command   44 a length   45 a dot
//   product   48 swing check   50 clear the stick.
// A value argument is a work float below 0x1000, a constant of the script from 0x2000, else one of get_script_value's kinds (the AI's picture of
// Nana, S, and of her target, Popo, T: their places, speeds, facing, the floor block's ends, the jump heights of the reference parameters, the
// camera's range, a random number); a condition is one of if_chk's (comparisons, the frame count, the floor and the ledges, the status kinds)
// or below 0x1000 one of aiParam::chk_situation's.
// Ported: every command but the arrival estimates (36, 37, 40, 41), the target vector (46) and the command's frame (47), which read 0 (none
// of the acts the act mode picks uses them); the conditions and values the act mode's acts read; get_return_goal; the native after the
// recovery acts (act_r_jump_aft_shot); select_action(0) with select_situation and the situations its first three entries test (0, 11, 21).
// The whole CPU (brawl_ai_cpu, below: Nana while Popo is held or KO'd) runs md_attack's acts through the same interpreter, with the command lists of the
// AIPD (get_c_req_id; claims brawl.nana.attack-mode, brawl.nana.cpu-commands, brawl.nana.cpu-rate).
// Not ported (divergences brawl.nana.ai-modes, brawl.nana.attack-mode): getSelActRatioRate's terms of flags the picture lacks, the useless acts but four,
// the floor graph's cross checks of get_return_goal on blocks narrower than 50, moving blocks, md_defend, md_chase, the native acts and aiInput::update's own reactions.
#include "brawl_ai.h"

#include <string.h>

#include "brawl_damage.h"
#include "brawl_fighter.h"
#include "sm_be.h"
#include "sm_data.h"
#include "sm_env.h"

enum { LEVEL = 77 };   // aiInput+0x98: her CPU's level (the probe's peek, claim brawl.nana.md-down)

typedef struct {
    World *w;
    Entity *b;
    const DataArena *da;
    const BrawlChar *c;
    const AiS *S, *T;
    BrawlAiAct *a;
    DataAddr scr;       // the running script's header
    f32 stick[2];
    u32 btn;
    bool cpu;           // the whole CPU (brawl_ai_cpu): T is the target aiInput+0x110 picks, the commands are mapped (get_c_req_id)
    AiS tb;             // (the target's picture in the whole CPU)
} Ctx;

static f32 absf(f32 v) { return v < 0.0F ? -v : v; }
static const u8 *at(const Ctx *k, DataAddr p) { return data_ptr(k->da, p); }
static u32 rd32(const Ctx *k, DataAddr p) { return be_u32(at(k, p)); }
static f32 rdf(const Ctx *k, DataAddr p) { return be_f32(at(k, p)); }

// tag_AI_SCRIPT_PACK::get_script (0x8091DEDC): {+4 count, +0x10 offsets} of scripts {id, code offset, constants offset, u16 work floats}
static DataAddr find_script(const Ctx *k, DataAddr pack, u32 n, u32 id)
{
    if (!pack || n < 0x10) return 0;
    u32 cnt = rd32(k, pack + 4);
    for (u32 i = 0; i < cnt && 0x10 + 4 * i + 4 <= n; i++) {
        u32 off = rd32(k, pack + 0x10 + 4 * i);
        if (off && off + 0x10 <= n && rd32(k, pack + off) == id) return pack + off;
    }
    return 0;
}

// ... and the second pass of get_script: a script whose id (bit 15 dropped) is the id's group (id & 0x7ff0): the command scripts (0xe030 runs every command
// 0x6031..0x603d, 0xe040 0x6041..0x6049)
static DataAddr find_group(const Ctx *k, DataAddr pack, u32 n, u32 id)
{
    if (!pack || n < 0x10) return 0;
    u32 cnt = rd32(k, pack + 4);
    for (u32 i = 0; i < cnt && 0x10 + 4 * i + 4 <= n; i++) {
        u32 off = rd32(k, pack + 0x10 + 4 * i);
        if (off && off + 0x10 <= n && (rd32(k, pack + off) & 0xffff7fffu) == (id & 0x7ff0u)) return pack + off;
    }
    return 0;
}

static DataAddr script_of(const Ctx *k, u8 pack, u16 id)
{
    DataAddr p = pack == 1 ? k->c->ai_pack : pack == 2 ? k->c->ai_cpack : 0;
    u32 n = pack == 1 ? k->c->ai_pack_n : k->c->ai_cpack_n;
    if (!p) return 0;
    DataAddr s = find_script(k, p, n, id);   // (an id with no low digit skips this pass in the game; the group pass then finds the same script)
    return s ? s : k->cpu ? find_group(k, p, n, id) : 0;
}

// the reference parameters of a fighter kind (aiMgr::getAiReferPar: ai_common child 0, 32 bytes a kind): +8 the width, +0x18 / +0x1c the air jump's height and length
static f32 refer(const Ctx *k, s32 kind, u32 off)
{
    if (kind < 0 || kind > 53) kind = 0;
    u32 o = (u32)kind * 32 + off;
    return k->c->ai_refer && o + 4 <= k->c->ai_refer_n ? rdf(k, k->c->ai_refer + o) : 0.0F;
}
static f32 width_of(const Ctx *k, const AiS *a) { return refer(k, a->ckind, 8) * a->s; }   // aiParam::get_width
// the AIPD's floats (aiInput+0xa4 / +0xa8 are the AIPD's +0x10 / +0x14: the probe's peek of Nana's aiInput)
static f32 aipd_f(const Ctx *k, u32 off) { return k->c->ai_aipd && off + 4 <= k->c->ai_aipd_n ? rdf(k, k->c->ai_aipd + off) : 0.0F; }

// aiStat::get_range_floor (0x809166D0): the distance from x to the floor block's end in the direction lr, less the width; negative off the block
static f32 range_floor(const Ctx *k, const AiS *a, f32 x, f32 lr)
{
    f32 d, sg = 1.0F;
    if (a->rel == 2) {
        if (x < a->fl_l) sg = -1.0F, d = absf(x - a->fl_l);
        else if (x > a->fl_r) sg = -1.0F, d = absf(x - a->fl_r);
        else d = absf(absf(x - a->fl_l) < absf(x - a->fl_r) ? -absf(x - a->fl_l) * lr : absf(x - a->fl_r) * lr);
    } else {
        d = lr * ((lr > 0.0F ? a->fl_r : a->fl_l) - x);
    }
    d -= width_of(k, a);
    if (d < 0.001F) d = 0.001F;
    return d * sg;
}

// aiStat::get_lr_tgt (0x8091663C)
static f32 lr_tgt(const AiS *a, const AiS *t)
{
    f32 e = t->x - a->x;
    return absf(e) < 0.01F ? a->lr : e < 0.0F ? -1.0F : 1.0F;
}

// aiStat::get_range (0x8091616C) with no lead: the x distance in front, less both widths
static f32 range_to(const Ctx *k, const AiS *a, const AiS *t)
{
    f32 d = a->lr * (t->x - a->x);
    f32 wd = width_of(k, a) + width_of(k, t);
    if (d >= 0.0F) {
        d -= wd;
        if (d < 0.0001F) d = 0.0001F;
    } else {
        d += wd;
        if (d > -0.0001F) d = -0.0001F;
    }
    return d;
}

// aiStat::get_distance (0x809162AC) with no lead: the distance between the two, less both widths (the places stand for their body nodes)
static f32 distance_to(const Ctx *k, const AiS *a, const AiS *t)
{
    f32 dx = t->x - a->x, dy = t->y - a->y, dz = t->z - a->z;
    f32 q = dx * dx + dy * dy + dz * dz;
    f32 d = q <= 1.17549435e-38F ? 0.0F : sm_sqrtf(q);
    d -= width_of(k, a) + width_of(k, t);
    return d < 0.0001F ? 0.0001F : d;
}

static bool air_free(const AiS *a) { return a->kind == 2 || (a->tr & 0x6400) == 0x6400; }   // aiStat::chk_stat_air_free
static bool gr_free(const AiS *a) { return a->kind == 1 || (a->tr & 0x99) == 0x99; }        // aiStat::chk_stat_gr_free

static f32 randf(Ctx *k, const char *site) { return brawl_randf(k->w, k->b, site); }

// aiAct::get_script_value (0x8091DFC4)
static f32 value(Ctx *k, u32 v, u32 comp)
{
    const AiS *S = k->S, *T = k->T;
    if (v < 0x1000) return v + comp < 24 ? k->a->v[v + comp] : 0.0F;
    if (v >= 0x2000) return rdf(k, k->scr + rd32(k, k->scr + 8) + 4 * (v - 0x2000));
    if (v == 0x1009) return 0.0F;
    if (v == 0x100a) return 1.0F;
    if (v == 0x100e) return randf(k, "nana_act_value");
    if (comp == 1) {
        switch (v) {
        case 0x1004: return S->y;
        case 0x1005: return T->y;
        case 0x1008: return S->vy;
        case 0x1016: return T->vy;
        case 0x101a: return S->y + 0.5F * S->h;
        case 0x101c: return T->y + 0.5F * T->h;
        default: return 0.0F;   // (0x1014 / 0x1018: aiStat+0x94 / +0x9c, an article's place and direction: none here)
        }
    }
    const Stage *st = world_stage(k->w);
    switch (v) {
    case 0x1000: return aipd_f(k, 0x10);
    case 0x1001: return aipd_f(k, 0x14);
    case 0x1002: return S->lr;
    case 0x1003: return lr_tgt(S, T);
    case 0x1004: return S->x;
    case 0x1005: return T->x;
    case 0x1006: return range_floor(k, S, S->x, lr_tgt(S, T));
    case 0x1007: return (f32)k->a->frame;
    case 0x1008: return S->vx;
    case 0x100b: return S->y;
    case 0x100c: return T->y;
    case 0x100d: return S->vy;
    case 0x100f: return S->kind == 14 ? 0.0F : (f32)S->jumps;
    case 0x1010: return range_floor(k, S, S->x, S->lr);
    case 0x1011: return (f32)LEVEL;
    case 0x1012: return (f32)k->a->b92;
    case 0x1013: return (f32)k->a->b93;
    case 0x1016: return T->vx;
    case 0x101a: return S->x;    // (+0x74: the body node's place; the fighter's place stands for it)
    case 0x101c: return T->x;
    case 0x101e: return S->dmg;
    case 0x101f: return T->dmg;
    case 0x1021: return 0.0F;    // (aiParam::get_jump_high / length: the AIPD's +0x1c / +0x24 by the scale)
    case 0x1022: return 0.0F;
    case 0x1023: return (0.2F + 0.8F * S->s) * (refer(k, S->ckind, 0x18) - 3.0F);   // aiParam::get_air_high
    case 0x1024: return (0.2F + 0.8F * S->s) * (refer(k, S->ckind, 0x1c) - 3.0F);   // get_air_length
    case 0x1025: return T->lr;
    case 0x1026: return T->kind == 14 ? 0.0F : (f32)T->jumps;
    case 0x1029: return range_floor(k, S, S->x, -S->lr);
    // the camera's range (aiMgr+0x360..: CameraController +0x158..0x164 at the match's start)
    case 0x102a: return st ? st->camera.bottom : 0.0F;
    case 0x102b: return st ? st->camera.top : 0.0F;
    case 0x102c: return st ? st->camera.left : 0.0F;
    case 0x102d: return st ? st->camera.right : 0.0F;
    case 0x102e: return S->fl_r - S->fl_l;
    case 0x1027: return S->h;    // (aiStat+0xa4: the ECB's height)
    case 0x1028: return T->h;
    default: return 0.0F;   // (0x1014..0x101d's other words, 0x1020: an article's or the body node's, aiInput+0xa0; 0 here)
    }
}

// aiStat::get_tgt_vector (0x809163F4): where the target will be from her after `lead` frames of both their moves (at most 0.1 lead + 0.9 of the time
// their relative speed takes to cover the distance); the places stand for the body nodes
static void tgt_vector(const AiS *a, const AiS *t, f32 lead, f32 *vx, f32 *vy)
{
    f32 rx = t->vx - a->vx, ry = t->vy - a->vy;
    f32 q = rx * rx + ry * ry, f30 = absf(q) <= 1.17549435e-38F ? 0.0F : sm_sqrtf(q);
    f32 dx = t->x - a->x, dy = t->y - a->y, dz = t->z - a->z;
    if (f30 < 0.0001F) { *vx = dx, *vy = dy; return; }
    f32 q2 = dx * dx + dy * dy + dz * dz, f0 = absf(q2) <= 1.17549435e-38F ? 0.0F : sm_sqrtf(q2);
    f32 f31 = lead;
    if (lead > f0 / f30) f31 = 0.1F * lead + 0.9F * (f0 / f30);
    *vx = t->x + f31 * rx - a->x;
    *vy = t->y + f31 * ry - a->y;
}

// get_range / get_distance with a lead (if_chk 0x1000 / 0x1001 for a target moving faster than 0.5 a frame: 0.3 aiInput+0xa0 frames)
static f32 range_lead(const Ctx *k, const AiS *a, const AiS *t, f32 lead)
{
    f32 vx, vy;
    tgt_vector(a, t, lead, &vx, &vy);
    f32 d = vx * a->lr, wd = width_of(k, a) + width_of(k, t);
    if (d >= 0.0F) { d -= wd; if (d < 0.0001F) d = 0.0001F; }
    else { d += wd; if (d > -0.0001F) d = -0.0001F; }
    return d;
}
static f32 distance_lead(const Ctx *k, const AiS *a, const AiS *t, f32 lead)
{
    f32 vx, vy;
    tgt_vector(a, t, lead, &vx, &vy);
    f32 dz = t->z - a->z, q = vx * vx + vy * vy + dz * dz;
    f32 d = absf(q) <= 1.17549435e-38F ? 0.0F : sm_sqrtf(q);
    d -= width_of(k, a) + width_of(k, t);
    return d < 0.0001F ? 0.0001F : d;
}

enum { A0X10 = 285 };   // aiInput+0xa0 = 28.5 (x 10): her CPU's reaction lead (the probe's peek of her aiInput)

// aiParam::chk_situation (0x80928C60) of her (S) and her target (T): the situations the act mode's and md_attack's tables test (+0x14 / +0x18 of aiParam are
// aiInput+0xa4 / +0xa8, the AIPD's 60 / 35)
static bool situation(Ctx *k, u32 n)
{
    const AiS *S = k->S, *T = k->T;
    f32 t3 = range_to(k, S, T), t4 = distance_to(k, S, T), p14 = aipd_f(k, 0x10), p18 = aipd_f(k, 0x14), dy = T->y - S->y;
    switch (n) {
    case 0: return true;
    case 1:   // the target off the stage: not over a floor, out beyond 10 inside either end of her block or above its top less 10 (not on a ladder)
        if (brawl_ai_over_ground(T) || T->kind == 8) return false;
        return !(T->x > 10.0F + S->fl_l && T->x < S->fl_r - 10.0F) || T->y >= (S->fl_ly > S->fl_ry ? S->fl_ly : S->fl_ry) - 10.0F;
    case 2:   // the target above: 30..80 up, or more than 15 up in the air rising (kind 5), or on another block and grounded
        if (!(dy > 1.0F)) return false;
        if (dy > 30.0F && dy < 80.0F) return true;
        if (dy > 15.0F && (T->fl & AIF_AIR) && T->kind == 5) return true;
        return S->floor != T->floor && !(T->fl & AIF_AIR);
    case 3:   // the target more than 18 below on another block, she on the floor (aiMgr::chk_goto_blk's way down is not read: the drop alone)
        return !(S->fl & AIF_AIR) && S->floor != T->floor && dy < -18.0F && brawl_ai_over_ground(T);
    case 4: return t3 >= p14;
    case 5: return t3 < p14 && t3 >= p18;
    case 6: return t3 < p18 && t3 >= 0.0F;
    case 7: return t3 < 0.0F;
    case 8: return t4 >= p14;
    case 9: return S->floor == T->floor;
    case 10: return T->kind == 4 || T->kind == 6;
    case 11: return S->jumps > 0 && S->kind != 14;   // a jump left
    case 13: return (S->fl & AIF_GROUND) != 0;
    case 17: return (S->fl & AIF_AIR) && S->vy < 0.0F;
    case 18: return (S->fl & AIF_AIR) != 0;
    case 19: return t3 < 0.5F * p18 && t3 >= 0.0F;
    case 20: return absf(t3) < 0.5F * p18;
    case 23: return t4 < 0.5F * p18;
    case 24: return !situation(k, 18) && !situation(k, 1) && !situation(k, 4) && situation(k, 2) && situation(k, 9);
    case 26: return T->kind == 5;
    case 27: return T->kind == 14;
    case 21: {   // just off the edge in front, level with the floor, and drifting along it
        if (brawl_ai_over_ground(S)) return false;
        f32 r = range_floor(k, S, S->x, S->lr);
        f32 top = S->fl_ly > S->fl_ry ? S->fl_ly : S->fl_ry;
        if (!(r > -35.0F && r < -10.0F && S->y > top - 10.0F)) return false;
        if (S->x < S->fl_l && S->vx > -0.5F) return true;
        return S->x > S->fl_r && S->vx < 0.5F;
    }
    default: return false;
    }
}

// The cliff at the nearer end of the floor block can be caught: the block has a ledge there and nobody hangs from it (if_chk 0x1018)
static bool cliff_free(Ctx *k)
{
    const AiS *S = k->S;
    f32 mid = 0.5F * (S->fl_l + S->fl_r);
    u32 side = S->x < mid ? AIB_CLIFF_L : AIB_CLIFF_R;
    if (!(S->bfl & side)) return false;
    World *w = k->w;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o->kind != SM_KIND_FIGHTER || o->game != k->b->game) continue;
        AiS oa;
        brawl_ai_fill(w, o, &oa);
        if (oa.kind == 6 && (side == AIB_CLIFF_L ? oa.x < mid : oa.x > mid)) return false;
    }
    return true;
}

// aiAct::if_chk (0x8091E4CC)
static bool cond(Ctx *k, DataAddr cmd)
{
    const AiS *S = k->S, *T = k->T;
    u8 op = at(k, cmd)[0], ac = at(k, cmd)[1];
    u32 c = rd32(k, cmd + 4);
    u32 a1 = ac >= 2 ? rd32(k, cmd + 8) : 0, a2 = ac >= 3 ? rd32(k, cmd + 12) : 0;
    bool r = false;
    if (c < 0x1000) {
        r = situation(k, c & 255);
    } else {
        switch (c) {
        case 0x1000: case 0x1001: case 0x1010: case 0x1016: {
            // 0x1000 / 0x1001: the target (aiInput+0x110) if it is an opponent, within [lo, hi) in front (get_range) or any way (get_distance); 0x1010 / 0x1016: any
            // fighter of another team (lo 0 with one value)
            f32 lo = ac >= 3 ? value(k, a1, 0) : 0.0F, hi = ac >= 3 ? value(k, a2, 0) : value(k, a1, 0);
            if (c <= 0x1001) {
                if (T->e && T->e->fighter.port == k->b->fighter.port) break;   // (an opponent only: aiStat+0xcc, the point team, differs; Nana's target is Popo)
                bool lead = T->vx * T->vx + T->vy * T->vy > 0.25F;   // (a target moving: where it will be in 0.3 aiInput+0xa0 frames)
                f32 ld = 0.3F * (0.1F * (f32)A0X10);
                f32 d = c == 0x1000 ? (lead ? range_lead(k, S, T, ld) : range_to(k, S, T)) : (lead ? distance_lead(k, S, T, ld) : distance_to(k, S, T));
                r = absf(d) < hi && absf(d) >= lo;
                break;
            }
            World *w = k->w;
            for (s32 i = 0; i < w->nentities && !r; i++) {
                Entity *o = &w->entities[i];
                if (o == k->b || o->kind != SM_KIND_FIGHTER || o->game != k->b->game) continue;
                if (o->fighter.port == k->b->fighter.port) continue;   // (the climbers are one team)
                AiS oa;
                brawl_ai_fill(w, o, &oa);
                f32 d = distance_to(k, S, &oa);
                if (absf(d) < hi && absf(d) >= lo) r = true;
            }
            break;
        }
        case 0x1002: r = k->a->frame >= (s32)value(k, a1, 0); break;
        case 0x1003: r = gr_free(S); break;
        case 0x1004: r = S->kind == 3; break;
        case 0x1005: r = (S->fl & AIF_AIR) != 0; break;
        case 0x1007: { f32 x = value(k, a1, 0); r = x > value(k, a2, 0); break; }
        case 0x1008: { f32 x = value(k, a1, 0); r = x < value(k, a2, 0); break; }
        case 0x1009: { f32 x = value(k, a1, 0); r = x >= value(k, a2, 0); break; }
        case 0x100a: { f32 x = value(k, a1, 0); r = x <= value(k, a2, 0); break; }
        case 0x100b: r = false; break;   // (on a floor that can be dropped through)
        case 0x100c: r = k->a->id == a1; break;
        case 0x100d: r = !brawl_ai_over_ground(S); break;
        case 0x100e: r = false; break;   // (on a moving block, the goal's own)
        case 0x100f: r = a1 == 2 ? S->st == 30 : a1 == 1 ? S->st == 29 : false; break;
        case 0x1011: r = k->a->req == a1; break;
        case 0x1012: r = air_free(S) || (!brawl_ai_over_ground(S) && (S->tr & 0x400)); break;
        case 0x1018: r = cliff_free(k); break;
        case 0x1015: r = true; break;   // (aiInput+0x116 bit 1: set for her, 0x02ff)
        case 0x101b: r = (T->fl & AIF_AIR) != 0; break;
        case 0x101c: r = T->kind == 9; break;
        case 0x101e: r = S->ckind == (s32)a1; break;
        case 0x101f: r = T->ckind == (s32)a1; break;
        default: r = false; break;   // (0x1006 is always false; 0x1013 .. 0x101a, 0x101d: flags and bytes of the picture that stay 0 here)
        }
    }
    if (op == 7 || op == 23 || op == 25) r = !r;
    return r;
}

static u16 cmd_size(const Ctx *k, DataAddr p) { const u8 *q = at(k, p); return (u16)(q[2] << 8 | q[3]); }

// tag_AI_SCRIPT_CMD::if_skip (0x8091E450): from an if, its else (at its own depth) or end if; from an else, its end if. An if right after an else
// is that else's ("else if": no new depth), so the chain shares one end if
static DataAddr if_skip(const Ctx *k, DataAddr p, DataAddr end)
{
    u8 first = at(k, p)[0], prev = 0;
    s32 depth = first == 8;
    for (DataAddr q = p; q < end; q += cmd_size(k, q)) {
        u8 op = at(k, q)[0];
        if (!cmd_size(k, q)) return 0;
        if ((op == 6 || op == 7) && prev != 8) depth++;
        if (first != 8 && op == 8 && depth == 1) return q;
        if (op == 9 && --depth <= 0) return q;
        prev = op;
    }
    return 0;
}

static void end_act(BrawlAiAct *a)
{
    if (a->id) a->prev = a->id;
    a->id = 0;
}

static void act_start(Ctx *k, u16 id);
static u16 get_c_req_id(Ctx *k, u16 id, u8 *hold, u8 *b93, s8 *frame);

// aiAct::get_return_goal (0x8091B0F4): the place an off-stage climber heads for. Under the stage or close below its end, out past the nearer end (20
// beyond it, a unit under the floor); out beside the stage and above 15 under its level, the end itself; else a point on the block between its ends
// (0.3 + 0.4 r of the way from the right end, r act_change's draw). (The cross checks of a block narrower than 50 are not ported.)
static void return_goal(Ctx *k, f32 *gx, f32 *gy, bool mid_only)
{
    const AiS *S = k->S;
    f32 l = S->fl_l, ly = S->fl_ly, r = S->fl_r, ry = S->fl_ry, x = S->x, y = S->y;
    if (!mid_only && !brawl_ai_over_ground(S)) {
        f32 f5, f6, f7;
        if (x > 0.5F * (l + r)) f5 = r, f6 = ry, f7 = 1.0F;
        else f5 = l, f6 = ly, f7 = -1.0F;
        bool under = false;
        if (y < f6 && f7 * (x - (f5 + 20.0F * f7)) < 0.0F) under = y < f6 - 20.0F || f7 * (x - f5) < 0.0F;
        if (under) {
            if (absf(x - l) < absf(x - r)) *gx = l - 20.0F, *gy = ly - 1.0F;
            else *gx = 20.0F + r, *gy = ry - 1.0F;
            return;
        }
        if ((x < l && y < 15.0F + ly) || (x > r && y < 15.0F + ry)) {
            if (absf(x - l) < absf(x - r)) *gx = 1.0F + l, *gy = ly;
            else *gx = r - 1.0F, *gy = ry;
            return;
        }
    }
    f32 e3 = 0.3F + 0.4F * k->a->r110, e4 = 1.0F - e3;
    *gx = l * e3 + r * e4;
    *gy = ly * e3 + ry * e4;
}

// aiAct::act_r_jump_aft_shot (0x80921D20), run after the recovery acts' script each frame: a climber over the drop near the edge, far from her
// target and above the edge by more than 60 (35 for Mario) but not far out, may press the special button (one chance in 10 L / 100 a frame)
static void jump_aft_shot(Ctx *k)
{
    const AiS *S = k->S, *T = k->T;
    if (k->btn || LEVEL < 55 || !air_free(S)) return;   // (aiInput+0x116 & 6: set for her, the probe's peek)
    f32 mid = 0.5F * (S->fl_l + S->fl_r);
    f32 ex = S->x < mid ? S->fl_l : S->fl_r, ey = S->x < mid ? S->fl_ly : S->fl_ry;   // aiStat::getNearFloorEdge
    bool shoot = false;
    if (S->ckind == 0 && S->y > ey - 10.0F && randf(k, "nana_act_shot") < 0.015F) {
        k->stick[0] = ex > S->x ? 1.0F : -1.0F;
        k->btn |= SM_BTN_B;
        return;
    }
    if (S->lr * (ex - S->x) < 0.0F) return;
    if (distance_to(k, S, T) < 60.0F) return;
    f32 f0 = S->ckind != 0 ? 60.0F : 35.0F;
    if (S->y < ey + f0) return;
    f32 e1 = absf(S->y - ey), e2 = absf(S->x - ex);
    if (0.9F * e2 > e1) return;
    shoot = randf(k, "nana_act_shot") < 0.1F * (0.01F * (f32)LEVEL);
    if (!shoot) return;
    if (S->ckind == 2 || S->ckind == 41) {
        if (!(T->f58 & 1)) { k->stick[0] = S->lr; k->stick[1] = 0.0F; k->btn |= SM_BTN_B; }
    } else {
        k->stick[0] = k->stick[1] = 0.0F;
        k->btn |= SM_BTN_B;
    }
}

// The commands of one frame (aiAct::update's loop)
static void run(Ctx *k)
{
    BrawlAiAct *a = k->a;
    DataAddr base = k->scr, end = base + rd32(k, base + 8);   // (the code ends where the constants begin)
    DataAddr p = a->pc ? base + a->pc : 0, ret = 0;
    s32 guard = 0;
    while (p && p < end && guard++ < 4096) {
        const u8 *q = at(k, p);
        u8 op = q[0], ac = q[1];
        u16 sz = (u16)(q[2] << 8 | q[3]);
        if (!sz) break;
        u32 a0 = ac >= 1 ? rd32(k, p + 4) : 0;
        DataAddr nx = p + sz;
        switch (op) {
        case 0:   // the act's end
            end_act(a);
            return;
        case 1: if (a0 < 24) a->v[a0] = value(k, rd32(k, p + 8), 0); break;
        case 2:
            if (a0 < 23) {
                u32 v = rd32(k, p + 8);
                a->v[a0] = value(k, v, 0);
                a->v[a0 + 1] = value(k, v, 1);
            }
            break;
        case 3: a->pc = a->lbl = (u16)(nx - base); break;
        case 4:   // return from a call, or wait for the next frame
            if (!ret) return;
            nx = ret + cmd_size(k, ret);
            ret = 0;
            break;
        case 5: case 28: {
            DataAddr l = 0;
            s32 ix = -1;
            if (ac == 0) {
                for (l = p; l < end && at(k, l)[0] != 3; l += cmd_size(k, l)) if (!cmd_size(k, l)) return;
                if (l >= end) return;
                a->frame = -1;
                a->pc = a->lbl = (u16)(l + cmd_size(k, l) - base);
                a->lbl_ix++;
                break;
            }
            for (l = base + rd32(k, base + 4); l < end; l += cmd_size(k, l)) {
                if (!cmd_size(k, l)) return;
                if (at(k, l)[0] != 3) continue;
                ix++;
                if (at(k, l)[1] != 0 && rd32(k, l + 4) == a0) break;
            }
            if (l >= end) return;
            if (op == 5) {
                a->lbl_ix = ix + 1;
                a->frame = -1;
                a->pc = a->lbl = (u16)(l + cmd_size(k, l) - base);
            } else {
                ret = p;
                nx = l + cmd_size(k, l);
            }
            break;
        }
        case 6: case 7: {
            bool r = cond(k, p);
            DataAddr c = p;
            for (;;) {
                DataAddr n2 = c + cmd_size(k, c);
                u8 o2 = n2 < end ? at(k, n2)[0] : 0;
                if (o2 < 22 || o2 > 25) break;
                bool t = cond(k, n2);
                r = o2 <= 23 ? (r || t) : (r && t);
                c = n2;
            }
            if (r) nx = c + cmd_size(k, c);
            else {
                DataAddr s = if_skip(k, p, end);
                if (!s) return;
                nx = s + cmd_size(k, s);
            }
            break;
        }
        case 8: {
            DataAddr s = if_skip(k, p, end);
            if (!s) return;
            nx = s + cmd_size(k, s);
            break;
        }
        case 10:
            k->stick[0] += k->S->lr * value(k, a0, 0);
            if (ac >= 2) k->stick[1] += value(k, rd32(k, p + 8), 0);
            break;
        case 31:
            k->stick[0] += value(k, a0, 0);
            if (ac >= 2) k->stick[1] += value(k, rd32(k, p + 8), 0);
            break;
        case 11:
            if (a0 & 1) k->btn |= SM_BTN_A;   // (soController::getButtonMask 0: attack, 1: special, 3: guard, 2: jump)
            if (a0 & 2) k->btn |= SM_BTN_B;
            if (a0 & 4) k->btn |= SM_BTN_R;
            if (a0 & 8) k->btn |= SM_BTN_X;
            break;
        case 12: case 13: case 14: case 15:
        case 16: case 17: case 18: case 19:
            for (u32 i = 1; i < ac && a0 < 24; i++) {
                u32 v = rd32(k, p + 4 + 4 * i);
                for (u32 cpt = 0; cpt < (op >= 16 ? 2u : 1u) && a0 + cpt < 24; cpt++) {
                    f32 y = value(k, v, cpt), *d = &a->v[a0 + cpt];
                    switch (op & 3) {   // (12 / 16 add, 13 / 17 subtract, 14 / 18 multiply, 15 / 19 divide)
                    case 0: *d += y; break;
                    case 1: *d -= y; break;
                    case 2: *d *= y; break;
                    default: *d /= y; break;
                    }
                }
            }
            break;
        case 20:
            a->pc = a->lbl;
            a->frame++;
            nx = base + a->lbl;
            break;
        case 21: {
            f32 v = ac >= 2 ? value(k, rd32(k, p + 8), 0) : 0.0F;
            f32 r = randf(k, "nana_act_rand");
            v += ac >= 3 ? value(k, rd32(k, p + 12), 0) * r : r;
            if (ac >= 5 && (f32)rng_gameplay(k->w, entity_index(k->w, k->b), "nana_act_rand_pct", 100) < value(k, rd32(k, p + 20), 0)) v += value(k, rd32(k, p + 16), 0);
            if (a0 < 24) a->v[a0] = v;
            break;
        }
        case 26: a->frame = (s32)value(k, a0, 0); break;
        case 27:   // another act next (ai_chk_useless_action: none is)
            a->next = ac >= 1 ? (u16)a0 : a->req;
            end_act(a);
            return;
        case 29: case 39: case 49: {
            const AiS *S = k->S;
            if (op == 49) {
                bool left = S->x < 0.5F * (S->fl_l + S->fl_r);
                a->goal[0] = left ? S->fl_l : S->fl_r;
                a->goal[1] = left ? S->fl_ly : S->fl_ry;
            } else {
                return_goal(k, &a->goal[0], &a->goal[1], op == 39);
            }
            a->goal[2] = S->fl_l, a->goal[3] = S->fl_ly, a->goal[4] = S->fl_r, a->goal[5] = S->fl_ry;
            if (a0 < 23) a->v[a0] = a->goal[0], a->v[a0 + 1] = a->goal[1];
            break;
        }
        case 30:
            for (u32 i = 0; i < ac; i++) {
                u32 j = rd32(k, p + 4 + 4 * i);
                if (j < 24) a->v[j] = absf(a->v[j]);
            }
            break;
        case 32:
            if (k->S->fl & AIF_AIR) { a->pc = (u16)(p - base); a->wait = 1; return; }
            break;
        case 33:
            if (!gr_free(k->S) && k->S->kind != 3) { a->pc = (u16)(p - base); a->wait = 2; return; }
            break;
        case 34: a->timeout = (s32)value(k, a0, 0); break;
        case 35: a->range = value(k, a0, 0); break;
        case 46:   // the target vector after a lead of the value (1 with none) times aiInput+0xa0 frames (the whole CPU's)
            if (k->cpu) {
                f32 vx, vy, ld = (ac >= 3 ? value(k, rd32(k, p + 12), 0) : 1.0F) * (0.1F * (f32)A0X10);
                tgt_vector(k->S, k->T, ld, &vx, &vy);
                if (a0 < 24) a->v[a0] = vx;
                if (ac >= 2 && rd32(k, p + 8) < 24) a->v[rd32(k, p + 8)] = vy;
                break;
            }
            if (a0 < 24) a->v[a0] = 0.0F;
            if (ac >= 2 && rd32(k, p + 8) < 24) a->v[rd32(k, p + 8)] = 0.0F;
            break;
        case 47:   // the command's frame: its AIPD byte (get_c_req_id of the command, +0x138) plus the value, at least 0.2 (the whole CPU's)
            if (k->cpu) {
                s8 fr = 0;
                get_c_req_id(k, a->req, NULL, NULL, &fr);
                f32 v = (f32)fr + (ac >= 2 ? value(k, rd32(k, p + 8), 0) : 0.0F);
                if (a0 < 24) a->v[a0] = v < 0.2F ? 0.2F : v;
                break;
            }
            if (a0 < 24) a->v[a0] = 0.0F;
            break;
        case 36: case 37: case 40: case 41:   // (the arrival estimates: 0)
            if (a0 < 24) a->v[a0] = 0.0F;
            break;
        case 38: if (a0 < 24) a->v[a0] = 0.0F; break;   // (aiStat+0xdc: the shield, LA-Float 3)
        case 42:   // the command: aiAct::get_c_req_id in the whole CPU (a list's pick); the act mode keeps it as named
            a->req = k->cpu ? get_c_req_id(k, (u16)a0, NULL, NULL, NULL) : (u16)a0;
            break;
        case 44: {
            f32 x = value(k, rd32(k, p + 8), 0), y = value(k, rd32(k, p + 12), 0);
            f32 q2 = x * x + y * y;
            if (a0 < 24) a->v[a0] = absf(q2) <= 1.17549435e-38F ? 0.0F : sm_sqrtf(q2);
            break;
        }
        case 45: {
            f32 x0 = value(k, rd32(k, p + 8), 0), y0 = value(k, rd32(k, p + 12), 0);
            f32 x1 = value(k, rd32(k, p + 16), 0), y1 = value(k, rd32(k, p + 20), 0);
            f32 r = 0.0F;
            if (x0 * x0 + y0 * y0 > 0.0001F && x1 * x1 + y1 * y1 > 0.0001F) {
                f32 n0 = sm_sqrtf(x0 * x0 + y0 * y0), n1 = sm_sqrtf(x1 * x1 + y1 * y1);
                r = (x0 / n0) * (x1 / n1) + (y0 / n0) * (y1 / n1);
            }
            if (a0 < 24) a->v[a0] = r;
            break;
        }
        case 50:
            if (ac == 0) k->stick[0] = k->stick[1] = 0.0F;
            else if (a0 == 0) k->stick[0] = 0.0F;
            else k->stick[1] = 0.0F;
            break;
        default: break;   // 9 end if, 22..25 (read with their if), 43, 48
        }
        p = nx;
    }
}

void brawl_ai_act_reset(BrawlAiAct *a)
{
    if (a->id) a->prev = a->id;
    a->id = 0;
    a->next = 0;
}

// The commands (aiParam over the AIPD; the whole CPU's). A command is one of 22 (0..12 the ids 0x6031.., 13..21 0x6041..); the AIPD lists them in 24 lists
// (+0x170: offsets of {command + 1, ratio at the top level, ratio at level 0} entries, 0 ending), each list asked by id 0x6011 + its index, and gives each
// command three bytes: a hold (the frames a smash is charged: +0x158 / +0x15c / +0x164 masks), a second one (0 or 3) and its frame (+0x138)
static u32 aipd_u32(const Ctx *k, u32 off) { return k->c->ai_aipd && off + 4 <= k->c->ai_aipd_n ? rd32(k, k->c->ai_aipd + off) : 0; }

// aiParam::calc_command_param (0x8092A344)
static void calc_command_param(Ctx *k, u32 cmd, u8 *hold, u8 *b93, s8 *frame)
{
    u32 bit = cmd < 32 ? 1u << cmd : 0, m158 = aipd_u32(k, 0x158), m15c = aipd_u32(k, 0x15c), m164 = aipd_u32(k, 0x164);
    u8 q = ((m15c | m164) & bit) ? 3 : 0, h;
    if ((m158 | m15c) & bit) {
        if (cmd >= 4 && cmd <= 6) {
            h = randf(k, "nana_cmd_test4") < 0.9F ? (u8)(s32)(10.0F * randf(k, "nana_cmd_low4")) : (u8)(s32)(10.0F + 50.0F * randf(k, "nana_cmd_high4"));
        } else {
            h = randf(k, "nana_cmd_test") < 0.4F ? (u8)(s32)(20.0F * randf(k, "nana_cmd_low")) : (u8)(s32)(15.0F + 45.0F * randf(k, "nana_cmd_high"));
        }
        if ((m158 & bit) && randf(k, "nana_cmd_keep") < 0.8F) q = 0;
    } else {
        h = (m164 & bit) ? (u8)(q + 7) : 0;
    }
    if (hold) *hold = h;
    if (b93) *b93 = q;
    if (frame) *frame = cmd < 22 && 0x138 + cmd < k->c->ai_aipd_n ? (s8)at(k, k->c->ai_aipd + 0x138 + cmd)[0] : 0;
}

static u16 cmd_id(u32 cmd) { return cmd < 13 ? (u16)(0x6031 + cmd) : cmd < 22 ? (u16)(0x6034 + cmd) : 0; }   // (get_act_list_id's numbering)
static s32 id_cmd(u16 id) { return id >= 0x6031 && id <= 0x603d ? id - 0x6031 : id >= 0x6041 && id <= 0x6049 ? id - 0x6034 : -1; }   // (aiAct5actId::ai_act_id2cmd)

// aiParam::get_act_list_id (0x80929EE0): a command of list n, picked by weight (ratio at the top level x L/100 + at level 0 x (1 - L/100), as floats)
static u16 get_act_list_id(Ctx *k, u32 n, u8 *hold, u8 *b93, s8 *frame)
{
    u32 off = n < 24 ? aipd_u32(k, 0x170 + 4 * n) : 0;
    if (!off || off >= k->c->ai_aipd_n) return 0;
    DataAddr L = k->c->ai_aipd + off, end = k->c->ai_aipd + k->c->ai_aipd_n;
    f32 e1 = 0.01F * (f32)LEVEL, e2 = 1.0F - e1, sum = 0.0F;
    u32 cnt = 0;
    for (DataAddr q = L; q + 3 <= end && at(k, q)[0]; q += 3, cnt++) sum += (f32)at(k, q)[1] * e1 + (f32)at(k, q)[2] * e2;
    if (!cnt) return 0;
    f32 t = sum * randf(k, "nana_list");
    DataAddr q = L;
    for (u32 i = 0; i + 1 < cnt; i++, q += 3) {
        f32 wt = (f32)at(k, q)[1] * e1 + (f32)at(k, q)[2] * e2;
        if (!(t - wt > 0.0F)) break;
        t -= wt;
    }
    u32 cmd = (u32)at(k, q)[0] - 1;
    if (cmd >= 22) return 0;
    calc_command_param(k, cmd, hold, b93, frame);
    return cmd_id(cmd);
}

// aiAct::get_c_req_id (0x80918D20), the general way: a list id (0x6011..0x6028) picks from its list, a command gets its bytes, the rest stay. (Not read: the
// cases of a character, a stage or the target's state: the targets' own disables (set_disable_cmd), Kirby's, the ledge's, the frame's per-character
// additions and chkCmdRevise, all 0 or idle for her in these matches)
static u16 get_c_req_id(Ctx *k, u16 id, u8 *hold, u8 *b93, s8 *frame)
{
    u8 h = 0, q = 0;
    s8 f = 0;
    u16 r = id;
    if (id >= 0x6011 && id <= 0x6028) r = get_act_list_id(k, id - 0x6011u, &h, &q, &f);
    else if (id_cmd(id) >= 0) calc_command_param(k, (u32)id_cmd(id), &h, &q, &f);
    if (hold) *hold = h;
    if (b93) *b93 = q;
    if (frame) *frame = f;
    return r;
}

static void cpu_change_md(Ctx *k, u8 md);

// aiAct::act_change (0x80918554) for an act id: its script and the interpreter's state; the recovery acts get act_r_jump_aft_shot after their script.
// In the whole CPU the id goes through get_c_req_id first (a list's command), and an id with no script is a native act: the waits (16 act_m_wait, the
// 0x3010 group's act_d_wait) wait their frames (the defensive wait's guard, rolls and walks are not ported: she stands); the others end at once.
static void act_start(Ctx *k, u16 id)
{
    BrawlAiAct *a = k->a;
    if (k->cpu && id) {
        if (id == 114 && range_floor(k, k->S, k->S->x, -k->S->lr) < 0.5F * aipd_f(k, 0x14) && range_to(k, k->S, k->T) < 0.5F * aipd_f(k, 0x14)
            && randf(k, "nana_act_114") < 0.8F)
            id = 113;
        id = get_c_req_id(k, id, &a->b92, &a->b93, NULL);
        if (!id) {   // (no command: the mode again)
            cpu_change_md(k, brawl_ext(k->b)->nai_mode);
            return;
        }
    }
    end_act(a);
    a->id = id;
    a->req = 0;
    a->next = 0;
    a->b80 = 0;
    a->lbl_ix = a->frame = 0;
    a->r110 = randf(k, "nana_act_change");
    a->wait = a->wait_lr = 0;
    a->timeout = 180;
    a->range = -1.0F;
    a->native = 0;
    a->pack = 0;
    a->pc = a->lbl = 0;
    DataAddr s = script_of(k, 1, id);
    if (s) a->pack = 1;
    else if ((s = script_of(k, 2, id)) != 0) a->pack = 2;
    if (s && (rd32(k, s + 0xc) >> 16) <= 24) {
        a->pc = a->lbl = (u16)rd32(k, s + 4);
        memset(a->v, 0, sizeof a->v);
    } else {
        a->pack = 0;
    }
    if (id == 0x2010 || id == 0x2040) a->native = 1;
    u16 g = id & 0x7ff0;
    if (!a->pack && k->cpu && (id == 16 || g == 0x3010 || g == 0x3030 || g == 0x3040 || g == 0x3050 || g == 0x3080 || g == 0x30e0)) {
        // act_m_wait_init (0x8092AB64): randi(100), then 10 + randi(31) frames; act_d_wait_init (0x8092ABC0): 80 + randi(161) (0x3030), 8 + randi(13) (0x30e0),
        // 5 + randi(21) in md_attack, else 10 + randi(31)
        s32 ei = entity_index(k->w, k->b);
        (void)rng_gameplay(k->w, ei, "nana_wait_pct", 100);
        u32 lo = 10, n = 31;
        if (id != 16) {
            if (id == 0x3030) lo = 80, n = 161;
            else if (id == 0x30e0) lo = 8, n = 13;
            else if (brawl_ext(k->b)->nai_mode == 1) lo = 5, n = 21;
        }
        a->c9c = (s16)(lo + rng_gameplay(k->w, ei, "nana_wait_n", n));
        a->native = id == 16 ? 2 : 3;
        return;
    }
    if (!a->pack) end_act(a);   // (the acts with no script run a native of their own: not ported)
}

// aiAct::getSelActRatioRate (0x8091B9F4): an act's rate (-1 .. 2) that moves its ratio (tag_AI_PAR_ACT::getRatio), the terms her picture has the inputs
// for: her damage and the target's (f3), the target facing away from her, its height and speed above or below her, its damage over 80, a target held or
// down (her flags +0x116 bit 1), the distance, the floor behind her. (Not read: aiStat+0x50's other bits, +0x4, +0x1ac, the weapons, the stage kind; the
// term of aiAct+0xa0, which is 1 for her (the probe's rates: 0 for the approaches), adds nothing.) The probe's rates of sp_popo_nana_grab_ledge (TRACEFN on
// getRatio at 382 and 411) are these terms'.
static f32 sel_rate(Ctx *k, u16 a1)
{
    const AiS *S = k->S, *T = k->T;
    if ((a1 & 0xf000) == 0x2000) return 0.0F;
    f32 r = 0.0F;
    f32 f3 = 0.008333334F * (120.0F - S->dmg);
    if (f3 < 0.0F) f3 = 0.0F;
    f32 e2 = 0.008F * (T->dmg - 50.0F);
    if (e2 > 0.0F) f3 += e2 > 0.8F ? 0.8F : e2;
    if (f3 > 1.0F) f3 = 1.0F;
    switch (a1) {
    case 16: r += -0.1F * f3; break;
    case 85: r += -0.3F * f3; break;
    case 0x3010: r += -0.8F * f3; break;
    case 0x3020: r += -0.2F * f3; break;
    case 0x3080: r += -0.4F * f3; break;
    case 0x30a0: r += -0.1F * f3; break;
    case 0x30b0: r += -0.2F * f3; break;
    default: break;
    }
    if (T->lr * lr_tgt(S, T) > 0.0F) {   // the target faces away from her
        switch (a1) {
        case 16: case 86: r += -0.1F; break;
        case 85: case 114: case 128: case 0x3010: case 0x3080: case 0x30a0: r += -0.9F; break;
        case 113: r += -0.7F; break;
        case 0x3020: case 0x30b0: r += -0.5F; break;
        default: break;
        }
    }
    if (a1 == 0x10d0 && absf(range_lead(k, S, T, 0.3F * (0.1F * (f32)A0X10))) > 30.0F) r += -1.0F;
    if (brawl_ext(k->b)->nai_tgt >= 0) {
        f32 e4 = 0.01F * (T->dmg - 80.0F);
        if (e4 > 0.0F) {
            if (e4 > 1.0F) e4 = 1.0F;
            if (a1 == 0x1020) r += 1.8F * e4;
            if (a1 == 0x1030) r += 1.4F * e4;
        }
    }
    f32 e5 = T->y - S->y + 0.01F * (8.0F * (T->vy - S->vy) * (f32)LEVEL);
    if (e5 > 15.0F) {
        if (a1 == 0x1010 || a1 == 0x1020 || a1 == 0x1040) r += -0.8F;
        else if (a1 == 0x1030) r += -0.6F;
        else if (a1 == 0x3020 || a1 == 0x30a0) r += e5 > 30.0F ? -10.0F : -0.5F;
    } else if (e5 < -12.0F) {
        if (a1 == 0x1010 || a1 == 0x1020 || a1 == 0x1030 || a1 == 0x1040) r += -0.95F;
        else if (a1 == 0x3020 || a1 == 0x30a0) r += e5 < -30.0F ? -10.0F : -0.5F;
    }
    if (T->kind == 9) {   // (a target held; aiStat+0x50 bits 30 / 22 are not read)
        if (T->dmg < 80.0F) {
            if (a1 == 0x1010) r += 0.5F;
            else if (a1 == 0x1020 || a1 == 0x1030) r += 0.2F;
        } else if (a1 == 0x1020 || a1 == 0x1030) {
            r += 0.8F;
        }
    }
    const Stage *st = world_stage(k->w);
    f32 e6 = (st ? st->camera.top : 0.0F) - S->y;   // (aiMgr+0x368: the camera range's top, 180 on Final Destination)
    if (e6 < 100.0F && a1 == 0x1030) {
        f32 f = 0.01F * T->dmg;
        f = f > 1.0F ? 1.0F : f < 0.2F ? 0.2F : f;
        r += f * (e6 < 50.0F ? 1.4F : 0.6F);
    }
    if (T->kind == 15) {
        if ((a1 & 0xf000) == 0x1000) r += -0.99F;
        else if (a1 == 113 || a1 == 114) r += 0.8F;
        else if (a1 == 0x3020) r += 0.5F;
    }
    f32 t19 = distance_to(k, S, T);
    if (t19 > 40.0F) {
        f32 f = -0.03125F * (t19 - 40.0F);
        if (f < -0.95F) f = -0.95F;
        if (a1 == 0x3020 || a1 == 0x30a0) r += f;
    } else if (t19 < 10.0F && a1 == 114) {
        r += 0.05F + 0.3F * (0.1F * (10.0F - t19));
    }
    if (r < -0.99F) r = -0.99F;
    // a target down, hanging, held, rising or out of control (her flags +0x116 bit 1): no wait, no approach of 0x1040 / 0x50 / 0x70, nor 0x1050 close
    if (T->kind == 4 || T->kind == 5 || T->kind == 9 || T->kind == 6 || T->kind == 7 || T->kind == 14) {
        u16 g = a1 & 0x7ff0;
        if ((a1 & 0xf000) == 0x3000 || g == 0x1040 || g == 0x70 || g == 0x50) r = -0.99F;
        else if (g == 0x1050) { if (range_to(k, S, T) < 0.8F * aipd_f(k, 0x14)) r = -0.99F; }
        else if (a1 == 33 || a1 == 34 || a1 == 49 || a1 == 50) r = -0.99F;
        else if (a1 == 0x1010) r += 0.3F;
    }
    if (range_floor(k, S, S->x, -S->lr) < 20.0F && (a1 == 0x3090 || a1 == 0x3080)) r = -1.0F;
    return r > 2.0F ? 2.0F : r < -1.0F ? -1.0F : r;
}

// aiStat::ai_chk_useless_action (0x809293D0), the rules of the acts her tables hold that her picture decides: the backward moves 33 / 49 with less than
// aiInput+0xa4 of floor behind her, 34 / 50 with the target within +0xa8 in front and less than that behind
static bool useless(Ctx *k, u16 a1)
{
    const AiS *S = k->S, *T = k->T;
    if (a1 == 33 || a1 == 49) return range_floor(k, S, S->x, -lr_tgt(S, T)) < aipd_f(k, 0x10);
    if (a1 == 34 || a1 == 50) return range_to(k, S, T) <= aipd_f(k, 0x14) && range_floor(k, S, S->x, -lr_tgt(S, T)) < aipd_f(k, 0x14);
    return false;
}

// tag_AI_PAR_ACT::getRatio (0x8092A590): the ratio at her level, moved by the rate times L / 100 (toward 100 or 255 up, toward 0 down)
static s32 act_ratio(const u8 *r, f32 f)
{
    s32 lv = LEVEL, q;
    if (lv >= r[2]) q = r[0];
    else if (lv <= r[3]) q = r[1];
    else {
        f32 e1 = (f32)(lv - r[3]) / (f32)(r[2] - r[3]);
        q = (s32)(e1 * (f32)r[0] + (1.0F - e1) * (f32)r[1]);
    }
    if (f > 0.0001F) q += q < 100 ? (s32)((f32)(100 - q) * f) : (s32)((f32)(255 - q) * f);
    else if (f < -0.0001F) q += (s32)((f32)q * f);
    return q < 0 ? 0 : q > 255 ? 255 : q;
}

// aiParam::select_action(0) (0x80928620) over Nana's AIPD: the situations from 0 to the table's byte +0x131, each with up to two conditions
// (select_situation); the first that holds gives its acts, one picked by ratio (tag_AI_PAR_ACT::getRatio by the level); none, 0x3010
static u16 select_from(Ctx *k, u32 first, u32 last, bool to2050)
{
    const BrawlChar *c = k->c;
    for (u32 sit = first; sit <= last && 0x1e0 + 4 * sit + 4 <= c->ai_aipd_n; sit++) {
        u32 e = rd32(k, c->ai_aipd + 0x1e0 + 4 * sit);
        if (!e || e + 4 > c->ai_aipd_n) continue;
        DataAddr E = c->ai_aipd + e;
        u8 c0 = at(k, E)[0], c1 = at(k, E)[1], fl = at(k, E)[2], n = at(k, E)[3];
        bool ok = true;
        if (sit < last) {   // (select_situation: the last situation is taken without a test)
            bool r = situation(k, c0);
            if (fl & 1) r = !r;
            if (r ? !(fl & 4) : (fl & 4) != 0) {
                bool r2 = situation(k, c1);
                if (fl & 2) r2 = !r2;
                r = r2;
            }
            ok = r;
        }
        if (!ok || n == 0) continue;
        DataAddr A = E + 4;   // {ratio at a high level, at a low level, the high level, the low level, id u16}
        u16 id = 0;
        // (each act's ratio moved by its rate, getSelActRatioRate; an act useless here weighs 0)
        if (n <= 1) {
            f32 t = randf(k, "nana_act_select");
            const u8 *r = at(k, A);
            u16 a1 = (u16)(r[4] << 8 | r[5]);
            s32 ratio = act_ratio(r, 0.01F * (f32)LEVEL * sel_rate(k, a1));
            id = (f32)ratio >= 100.0F * t && !useless(k, a1) ? a1 : 0;
        } else {
            f32 sum = 0.0F, wts[64];
            u32 m = n < 64 ? n : 64;
            for (u32 i = 0; i < m; i++) {
                const u8 *r = at(k, A + 6 * i);
                u16 a1 = (u16)(r[4] << 8 | r[5]);
                wts[i] = useless(k, a1) ? 0.0F : (f32)act_ratio(r, 0.01F * (f32)LEVEL * sel_rate(k, a1));
                sum += wts[i];
            }
            f32 t = sum * randf(k, "nana_act_select_n");
            u32 i = 0;
            for (; i + 1 < m && t - wts[i] > 0.0F; i++) t -= wts[i];
            const u8 *r = at(k, A + 6 * i);
            id = (u16)(r[4] << 8 | r[5]);
        }
        if (id == 0x1080 && to2050) id = 0x2050;
        if (id) return id;
    }
    return 0;
}

static u16 select_action(Ctx *k)
{
    const BrawlChar *c = k->c;
    if (!c->ai_aipd || c->ai_aipd_n < 0x1e4) return 0;
    u16 id = select_from(k, at(k, c->ai_aipd + 0x130)[0], at(k, c->ai_aipd + 0x131)[0], true);
    return id ? id : 0x3010;
}


// aiAct::update: one frame of the act (its script or native), its timeout and range, the act asked next, the stuck test. An act that ends with none next:
// the act mode selects again the next frame; the whole CPU changes its mode again (aiInput::change_md with the same mode; md_attack selects)
static void act_update(Ctx *k)
{
    BrawlAiAct *a = k->a;
    const AiS *S = k->S, *T = k->T;
    if (!(S->fl & AIF_AIR)) a->fa4 = 0.0F;
    bool go = true;
    if (a->wait) {
        bool hold = a->wait == 1 ? (S->fl & AIF_AIR) != 0 : !gr_free(S);
        if (hold) {
            go = false;
            if (a->wait_lr & 1) k->stick[0] = lr_tgt(S, T);
            else if (a->wait_lr & 2) k->stick[0] = S->x > a->goal[0] ? -1.0F : 1.0F;
        } else {
            a->wait = 0;
        }
    }
    bool ran = false;
    if (go && a->id) {
        ran = true;
        if (a->native >= 2) {
            // act_m_wait / the defensive wait's stand-in: until the frames are up (act_d_wait ends at once in the air)
            if (a->frame >= a->c9c || (a->native == 3 && (S->fl & AIF_AIR))) end_act(a);
        } else {
            k->scr = script_of(k, a->pack, a->id);
            if (k->scr) run(k);
            else end_act(a);
            if (a->native == 1) jump_aft_shot(k);
        }
        a->frame++;
    }
    if (a->timeout > 0 && --a->timeout == 0) end_act(a);
    if (a->id && a->range >= 0.0F && (S->rel == 2 || range_floor(k, S, S->x, S->lr) <= a->range)) end_act(a);
    if (!a->id) {
        u16 nx = a->next;
        a->next = 0;
        if (nx > 1) act_start(k, nx);
        else if (k->cpu && ran && nx == 0) cpu_change_md(k, brawl_ext(k->b)->nai_mode);
    } else if (!(S->fl & AIF_AIR)) {
        // the stuck test: walking at a wall (the same distance to the edge three frames running) ends in act 16
        f32 e12 = S->x - (S->lr > 0.0F ? S->fl_r : S->fl_l);
        if (S->st == 1 && absf(a->f88) > 0.4F && absf(a->f84 - e12) < 0.01F) {
            if (++a->b81 >= 3) act_start(k, 16);
        } else {
            a->b81 = 0;
        }
        a->f88 = k->stick[0], a->f8c = k->stick[1], a->f84 = e12;
    }
}

bool brawl_ai_act_mode(World *w, Entity *b, const AiS *S, const AiS *T, f32 *ax, f32 *ay, u32 *buttons)
{
    const BrawlChar *c = brawl_char(w, b);
    if (!c->ai_aipd || !c->ai_cpack) return false;
    BrawlExt *x = brawl_ext(b);
    Ctx k;
    memset(&k, 0, sizeof k);
    k.w = w, k.b = b, k.da = world_data(w, SM_GAME_BRAWL), k.c = c, k.S = S, k.T = T, k.a = &x->nact;
    if (!x->nact.id) act_start(&k, select_action(&k));
    act_update(&k);
    *ax = k.stick[0];
    *ay = k.stick[1];
    *buttons = k.btn;
    return true;
}

// --- The whole CPU (aiInput::update with the child's control off) -------------------------------------------------------------------------------------------

// The target's entity (aiInput+0x110), or NULL for none (herself)
static Entity *cpu_target(World *w, Entity *b)
{
    s32 t = brawl_ext(b)->nai_tgt;
    if (t < 0 || t >= w->nentities) return NULL;
    Entity *e = &w->entities[t];
    if (e == b || e->kind != SM_KIND_FIGHTER || e->game != b->game) return NULL;
    return e;
}

static void cpu_set_target(Ctx *k)
{
    Entity *te = cpu_target(k->w, k->b);
    if (te) brawl_ai_fill(k->w, te, &k->tb);
    else k->tb = *k->S;
    k->T = &k->tb;
}

// A fighter of another team in play (aiStat+0xcc, the point team; +0x50 bit 15 off)
static bool opponent(const Entity *b, const Entity *o)
{
    return o != b && o->kind == SM_KIND_FIGHTER && o->game == b->game && o->fighter.port != b->fighter.port;
}

// aiInput::target_check (0x80907BA4): one draw a fighter of another team in play, each scored by it; the best is the target (none: the nearest). (The
// score's other terms, aiInput+0xeb .. +0xf1's weights of distance, damage, the stage's dangers and the opponents' own targets, are not read: the draws
// alone pick, which is the whole of it with one opponent)
static void target_check(Ctx *k)
{
    World *w = k->w;
    f32 best = -2000.0F;
    s32 bi = -1;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (!opponent(k->b, o)) continue;
        f32 v = randf(k, "nana_cpu_target");
        if (v > best) best = v, bi = i;
    }
    brawl_ext(k->b)->nai_tgt = (s8)bi;
    cpu_set_target(k);
}

// aiInput::change_md (0x809049D0) to 1 / 2 (attack or defend): a mode held for its frames (+0x6a: aiInput+0xe4 = 250 attacking, +0xe6 = 50 defending), else
// drawn: f4 = r x 0.5 x 0.9 x (100 + damage) / 100 plus (her damage over 80 / under 80 by 1/128 a percent, less 0.3 for the match kind, aiMgr+0x384 = 2) x
// L / 100; above 0.6 defend, but attack a target down, grabbed or in the air out of control. (The stock and time terms are 0 in these matches: equal stocks,
// aiMgr+0x37c under 100.) md_defend is not ported: mode 2 runs md_attack.
static void cpu_change_md(Ctx *k, u8 md)
{
    BrawlExt *x = brawl_ext(k->b);
    const AiS *S = k->S;
    u8 r27 = md;
    if (md == 1 || md == 2) {
        if ((S->fl & AIF_AIR) && x->nai_6c == 2 && x->nai_6a == 0 && randf(k, "nana_cpu_md_air") < 0.01F * (f32)LEVEL) x->nai_6a = 1;
        if (x->nai_6a > 0) {
            r27 = x->nai_6c;
        } else {
            f32 r = randf(k, "nana_cpu_md");
            f32 f4 = 0.9F * (0.5F * ((0.01F * (100.0F + S->dmg)) * r));
            f32 f5 = 0.0F;
            if (S->dmg > 80.0F) f5 += 0.0078125F * (S->dmg - 80.0F);
            else if (S->dmg < 80.0F) f5 -= 0.0078125F * (80.0F - S->dmg);
            f5 -= 0.3F;
            if (f5 > 0.5F) f5 = 0.5F;
            f4 += f5 * (0.01F * (f32)LEVEL);
            r27 = f4 <= 0.6F ? 1 : 2;
            if (r27 == 2 && cpu_target(k->w, k->b)) {
                const AiS *T = k->T;
                if (T->kind == 4 || T->kind == 5 || T->kind == 9 || T->kind == 14) r27 = 1;
            }
        }
        if (r27 == 1 && cpu_target(k->w, k->b) && k->T->kind == 15) r27 = 2;
        if (x->nai_6a == 0 && (r27 == 1 || r27 == 2)) {
            x->nai_6c = r27;
            x->nai_6a = r27 == 1 ? 250 : 50;
        }
    }
    if (x->nai_mode != r27) brawl_ai_act_reset(&x->nact);
    x->nai_prev = x->nai_mode;
    x->nai_mode = r27;
    x->nai_c50 = x->nai_c54 = 0;
}

void brawl_ai_cpu_change_md(World *w, Entity *b, const AiS *S, u8 md)
{
    BrawlExt *x = brawl_ext(b);
    Ctx k;
    memset(&k, 0, sizeof k);
    k.w = w, k.b = b, k.da = world_data(w, SM_GAME_BRAWL), k.c = brawl_char(w, b), k.S = S, k.a = &x->nact, k.cpu = true;
    cpu_set_target(&k);
    if (md == 1 || md == 2) {
        cpu_change_md(&k, md);
    } else {
        if (x->nai_mode != md) brawl_ai_act_reset(&x->nact);
        x->nai_prev = x->nai_mode;
        x->nai_mode = md;
        x->nai_c50 = x->nai_c54 = 0;
    }
}

// aiParam::select_action(1) (0x80928620): md_attack's situations, AIPD +0x132 .. +0x133 (3..16 for her), as select_action(0) over its own; her flags
// (+0x116 = 0x02ff, bit 1) keep 0x1080. Then: none 0x3010; 0x3010 one time in five the 0x30e0 wait. (getSelActRatioRate's rates and ai_chk_useless_action
// are not read: the AIPD's ratios at her level decide.)
static u16 select_action_cpu(Ctx *k)
{
    const BrawlChar *c = k->c;
    if (!c->ai_aipd || c->ai_aipd_n < 0x1e4) return 0x3010;
    u32 first = at(k, c->ai_aipd + 0x132)[0], last = at(k, c->ai_aipd + 0x133)[0];
    u16 id = select_from(k, first, last, false);
    if (!id) return 0x3010;
    if (id == 0x3010 && randf(k, "nana_cpu_3010") < 0.2F) id = 0x30e0;
    return id;
}

// aiInput::md_attack (0x809072D8), the branches a Nana takes (she is no parent: +0x34 is 0; +0x113 = 0): with an act running against a target, nothing;
// else maybe a new target (target_check: always, but after the last target left the play one chance in 0.015 L), and with a target select_action(1).
// (A target on another floor block: the game's 0x3030 wait, md_chase (mode 6) or 113 / 114 are not ported: she selects as on her block; with no target
// md_relax (20) is not ported either: she stands.)
static void md_attack(Ctx *k)
{
    const AiS *S = k->S;
    BrawlAiAct *a = k->a;
    BrawlExt *x = brawl_ext(k->b);
    if ((S->kind == 24 || S->kind == 11) && !gr_free(S)) return;
    bool r31 = false;
    Entity *te = cpu_target(k->w, k->b);
    if (x->nai_tgt >= 0 && (!te || (k->T->fl & AIF_OUT))) {
        if (a->id != 0x1100) {
            x->nai_111 = 0;
            brawl_ai_act_reset(a);
            x->nai_tgt = -1;
            cpu_set_target(k);
            r31 = true;
        }
    }
    if (a->id) {
        if (x->nai_tgt >= 0) return;
        if (a->id == 144 || (a->id & 0xf000) == 0x6000) return;
    }
    if (!r31 || randf(k, "nana_cpu_retarget") < 0.015F * (f32)LEVEL) target_check(k);
    if (x->nai_tgt < 0) return;   // (md_relax)
    act_start(k, select_action_cpu(k));
}

// The whole CPU, one frame: Nana's own aiInput::update while Popo's turns her child control off (brawl_ai_nana.c has the rule): mode 0 becomes 1 (change_md's
// draw), md_attack, aiAct::update, the reaction count's draw (aiInput+0x3f: (100 - L) / 2 + randf x 8 once out of that range), the held mode's count down
bool brawl_ai_cpu(World *w, Entity *b, const AiS *S, f32 *ax, f32 *ay, u32 *buttons)
{
    const BrawlChar *c = brawl_char(w, b);
    if (!c->ai_aipd || !c->ai_cpack) return false;
    BrawlExt *x = brawl_ext(b);
    Ctx k;
    memset(&k, 0, sizeof k);
    k.w = w, k.b = b, k.da = world_data(w, SM_GAME_BRAWL), k.c = c, k.S = S, k.a = &x->nact, k.cpu = true;
    cpu_set_target(&k);
    if (x->nai_mode == 0) cpu_change_md(&k, 1);
    if (x->nai_mode == 1 || x->nai_mode == 2) md_attack(&k);
    act_update(&k);
    // the reaction count (0x80901da0 .. 0x80902100): with her stick at rest (auto_safe's +0x8c, LA-Float 30) and no recovery act
    if (absf(x->la_float[30]) < 0.1F && x->nact.id != 0x10a0 && x->nact.id != 0x1140) {
        s32 e31 = (100 - LEVEL) / 2;
        if (x->nai_3f < e31 || x->nai_3f > e31 + 8) x->nai_3f = (u8)(s32)((f32)e31 + 8.0F * randf(&k, "nana_cpu_react"));
    }
    if (x->nai_6a > 0) x->nai_6a--;
    *ax = k.stick[0];
    *ay = k.stick[1];
    *buttons = k.btn;
    return true;
}

