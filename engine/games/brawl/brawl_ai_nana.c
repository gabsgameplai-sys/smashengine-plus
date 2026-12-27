// brawl_ai_nana.c — Nana's CPU: the sub-fighter's controller of Brawl's AI (aiInput::child_update, sora_melee 0x809034A0), its follow modes.
//
// Nana is a CPU in every match: aiMgr runs one aiInput for her, whose child_update reads her aiStat and Popo's (the AI's picture of a
// fighter: place, speed, a status "kind", flags) and sets her pad. The modes it picks between (aiInput+0x48):
//   121  copy Popo: his pad from sysPar[0x1f] = 5 frames ago (aiIpBuf::getData), buttons too -- all the follow is this
//   122  chase: walk or drift toward the place 4 (sysPar[2]) behind him; 0.75 of the stick before it, 0.6 past it
//   123  down or on a ledge (aiStat kinds 4 / 6: md_down)   124  an AI act (the aiAct scripts: recovery, Belay alone)   125..127  ladder, catch, swim
// Ported: 121 and 122 with the switching between them (the near test, the countdown in aiInput+0x70, the stick of 122 and its jump), the stray count
// of an off-stage Nana that leads to 124, md_down's wait and get-up pick (123, the branch the recording took), and 124: the game's acts from the user's
// AI data (brawl_ai_act.c; act_pad below is the stand-in when the data isn't there). Ladder, catch, swim and the chase on another floor block than Popo
// return false and the generic follow plays (divergence brawl.nana.ai-modes). While Popo is held or KO'd his aiInput::update turns the child off and Nana
// runs the whole CPU (the rule is below; brawl_ai_act.c brawl_ai_cpu; claim brawl.nana.attack-mode). The game's own act data, its place and layout: claim
// brawl.nana.ai-data.
// The AI's picture is rebuilt from the sim: place, scale, facing, speed per frame, the status's kind (the table below is ftCommonDataAccesser's
// tbl_80b8a2fc, 0 for the own statuses but 275), the floor under, and the flags child_update reads (claim brawl.nana.child-ai).
#include "brawl_uniq.h"
#include "brawl_ai.h"

#include <string.h>

#include "brawl_damage.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_status.h"
#include "sm_env.h"
#include "sm_player.h"

enum { K_POPO = 0x0F, K_NANA = 0x10 };
enum { LF_PX = 28, LF_PY = 29, LF_8C = 30 };   // (the climbers' LA-Floats 28..30: ftPopo::onStart's ring of Nana's places is the engine's follow ring, so they are free)
enum { MD_COPY = 121, MD_CHASE = 122, MD_DOWN = 123, MD_ACT = 124, MD_LADDER = 125, MD_CATCH = 126, MD_SWIM = 127 };

// ref: aiStat::update, tbl_80b8a2fc[status] (statuses 0..278; the others read ftKind::getUniqStatusTableUniqAttack: 18 for the climbers' 275, else 0)
static const u8 kAiKind[279] = {
    1, 1, 0, 3, 3, 3, 1, 0, 3, 3, 22, 2, 2, 2, 2, 2, 14, 1, 1, 0, 0, 0, 0, 1,
    0, 0, 21, 21, 0, 21, 24, 24, 24, 0, 0, 0, 18, 18, 18, 18, 18, 18, 19, 19, 18, 19, 19, 18,
    19, 19, 18, 18, 20, 0, 20, 0, 20, 10, 10, 11, 11, 9, 9, 9, 0, 9, 0, 5, 5, 5, 5, 5,
    5, 2, 4, 0, 0, 4, 0, 0, 0, 0, 0, 0, 0, 0, 9, 9, 9, 9, 9, 0, 9, 9, 0, 9,
    0, 0, 0, 0, 0, 0, 0, 0, 13, 13, 0, 0, 0, 0, 0, 0, 0, 0, 0, 6, 6, 6, 7, 7,
    7, 7, 7, 7, 1, 1, 0, 0, 0, 6, 0, 0, 0, 16, 0, 0, 0, 0, 0, 0, 0, 4, 0, 0,
    0, 0, 0, 0, 8, 0, 0, 0, 1, 0, 1, 0, 0, 0, 18, 18, 19, 18, 19, 18, 1, 1, 0, 1,
    0, 0, 0, 22, 0, 0, 0, 0, 0, 0, 0, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 0, 1, 0,
    0, 0, 0, 0, 0, 0, 0, 9, 9, 0, 9, 0, 9, 9, 0, 0, 9, 9, 9, 9, 9, 9, 9, 9,
    0, 0, 9, 0, 17, 2, 15, 1, 1, 0, 22, 0, 0, 0, 0, 0, 0, 0, 0, 0, 9, 23, 23, 23,
    0, 0, 0, 0, 0, 0, 0, 23, 23, 23, 9, 0, 0, 0, 0, 0, 23, 23, 23, 0, 23, 9, 9, 9,
    9, 9, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
};

static f32 absf(f32 v) { return v < 0.0F ? -v : v; }

// The AI's floor blocks are chains of linked floor lines (aiMgr::make_block_tbl): the first line of the chain a line is on, and the chain's ends. The chain is
// the floor lines only: the stage data links a floor's end to the wall line next to it, and a walk through those ends up on any line of the outline (Nana off
// the edge of Final Destination found another block than Popo's and her chase fell back to the generic follow; claim brawl.nana.floor-block).
static s32 block_of(const World *w, s32 line, f32 *l, f32 *r, f32 *ly, f32 *ry, u32 *bfl)
{
    s32 first = line, guard = 0;
    Vec2 p;
    for (s32 k = env_line_link(w, line, false); k >= 0 && guard < 64 && env_line_kind(w, k) == SM_LINE_FLOOR; k = env_line_link(w, k, false), guard++) first = k;
    *l = env_line_end(w, first, false, &p) ? p.x : 0.0F;
    *ly = env_line_end(w, first, false, &p) ? p.y : 0.0F;
    s32 last = line;
    guard = 0;
    for (s32 k = env_line_link(w, line, true); k >= 0 && guard < 64 && env_line_kind(w, k) == SM_LINE_FLOOR; k = env_line_link(w, k, true), guard++) last = k;
    *r = env_line_end(w, last, true, &p) ? p.x : 0.0F;
    *ry = env_line_end(w, last, true, &p) ? p.y : 0.0F;
    // the block's flags: a floor, and a ledge at its left / right end (the ends' segments' ledge flags)
    const Stage *st = world_stage(w);
    *bfl = AIB_FLOOR;
    if (st && first < st->nlines && st->verts[st->lines[first].v0].flags & SM_SURF_LEDGE_L) *bfl |= AIB_CLIFF_L;
    if (st && last < st->nlines && st->lines[last].nverts >= 2 && st->verts[st->lines[last].v0 + st->lines[last].nverts - 2].flags & SM_SURF_LEDGE_R) *bfl |= AIB_CLIFF_R;
    return first;
}

// The floor line nearest to x (aiStat::set_floor_info falls back to a block when nothing is under: get_under_floor's nearest)
static s32 nearest_floor(const World *w, f32 x)
{
    const Stage *st = world_stage(w);
    s32 best = -1;
    f32 bd = 1e30F;
    for (s32 i = 0; st && i < st->nlines; i++) {
        if (env_line_kind(w, i) != SM_LINE_FLOOR) continue;
        Vec2 a, b;
        if (!env_line_end(w, i, false, &a) || !env_line_end(w, i, true, &b)) continue;
        f32 lo = a.x < b.x ? a.x : b.x, hi = a.x < b.x ? b.x : a.x;
        f32 d = x < lo ? lo - x : x > hi ? x - hi : 0.0F;
        if (d < bd) bd = d, best = i;
    }
    return best;
}

// ref: aiStat::update (0x809129A8): the picture of one fighter, and its speed since the last call (once per AI frame)
void brawl_ai_fill(World *w, Entity *e, AiS *a)
{
    BrawlExt *x = brawl_ext(e);
    s32 st = brawl_cext(e)->status;
    a->e = e;
    a->x = e->posture.pos.x, a->y = e->posture.pos.y, a->z = e->posture.pos.z;
    a->s = 1.0F;
    a->lr = (f32)(e->posture.facing < 0 ? -1 : 1);
    u8 kk = brawl_char(w, e)->base.kind;
    if (kk == K_POPO || kk == K_NANA) {
        if (x->la_float[LF_PX] != 0.0F || x->la_float[LF_PY] != 0.0F) a->vx = a->x - x->la_float[LF_PX], a->vy = a->y - x->la_float[LF_PY];
        else a->vx = a->vy = 0.0F;
        x->la_float[LF_PX] = a->x, x->la_float[LF_PY] = a->y;
    } else {
        // (another fighter, the whole CPU's target: its move this frame; LA-Floats 28 / 29 are the climbers' only)
        a->vx = e->posture.pos.x - e->posture.pos_prev.x, a->vy = e->posture.pos.y - e->posture.pos_prev.y;
    }
    a->fl = 0;
    if (e->situation == SM_AIR) a->fl |= AIF_AIR;   // (set_floor_info: not touching a floor and not on a cliff)
    else a->fl |= AIF_GROUND;
    if (x->sit_special == 5) a->fl |= AIF_OUT;
    f32 dist;
    s32 ln = env_floor_below(w, (Vec2){ a->x, a->y + 1.0F }, &dist);
    if (ln < 0) a->fl |= AIF_NOFLOOR;
    if (ln < 0) ln = nearest_floor(w, a->x);
    a->bfl = 0;
    a->floor = ln >= 0 ? block_of(w, ln, &a->fl_l, &a->fl_r, &a->fl_ly, &a->fl_ry, &a->bfl) : -1;
    if (ln < 0) a->fl_l = a->fl_r = a->fl_ly = a->fl_ry = 0.0F;
    // A fighter whose ground module has found the ledge (Ground.isStCliff: Belay's cliff check, which is how it hooks) is on a cliff for the AI: not in the air, a floor
    // found (set_floor_info's isStCliff branch; the probe's aiStat dumps, claim brawl.nana.child-ai)
    if (x->st_cliff) a->fl &= ~(u32)(AIF_AIR | AIF_NOFLOOR);
    a->f58 = 0;
    // aiStat::update's per-character flags: Popo's 0x119 / 0x11C and Nana's 0x11B are the Belay's throw and flight (aiStat+0x58 bit 0)
    if (kk == K_POPO && (st == 281 || st == 284)) a->f58 |= 1;
    if (kk == K_NANA && st == 283) a->f58 |= 1;
    a->kind = st >= 0 && st < 279 ? kAiKind[st] : 0;
    if (!a->kind && st == 275) a->kind = 18;
    // set_floor_info's relation to the block: on it, over it in the air, or off every floor
    a->rel = !(a->fl & AIF_AIR) ? 0 : (a->fl & AIF_NOFLOOR) ? 2 : 1;
    a->st = st;
    a->ckind = kk;
    // +0xa8: the jumps left (the attribute's count, 2 for the climbers, less LA-Basic 1)
    a->jumps = 2 - x->la_int[1];
    a->dmg = e->fighter.percent;
    a->tr = x->groups;
    a->h = e->coll.diamond.top - e->coll.diamond.bottom;   // (+0xa4: the ground module's up and down points, the ECB's height)
}

bool brawl_ai_over_ground(const AiS *a)
{
    // ref: aiStat::chk_over_ground (0x80915F7C): the floor line under it (a status of kind 6 / 7 counts as over it too)
    if (!(a->fl & AIF_AIR)) return true;
    if (a->kind == 6 || a->kind == 7) return true;
    return !(a->fl & AIF_NOFLOOR);
}

// The act mode's stand-in (124), for a match without the AI data (brawl_ai_act.c runs the game's acts otherwise). It returns her to the stage as the
// recorded acts end up doing: toward the end of the floor
// block she is off, a jump (the stick flicked up, as the recorded act's) once she falls below it, Belay (up and B) when no jump is left;
// over the stage, toward Popo. auto_safe still steers a falling Nana with no button pressed, as in the game (the probe: 398).
static void act_pad(const World *w, const Entity *b, const AiS *S, const AiS *T, f32 *ax, f32 *ay, u32 *buttons)
{
    const BrawlExt *x = brawl_cext(b);
    f32 dir = 0.0F, ey = T->y;
    bool below = false;
    if (S->floor >= 0) {
        if (S->x > S->fl_r) dir = -1.0F, ey = S->fl_ry;
        else if (S->x < S->fl_l) dir = 1.0F, ey = S->fl_ly;
        else if (S->y < (S->fl_ly < S->fl_ry ? S->fl_ly : S->fl_ry) - 1.0F) {   // under the stage: out by the nearer end
            below = true;
            dir = S->x - S->fl_l < S->fl_r - S->x ? -1.0F : 1.0F;
            ey = dir < 0.0F ? S->fl_ly : S->fl_ry;
        }
    }
    *ax = *ay = 0.0F;
    *buttons = 0;
    if (dir == 0.0F) {   // over the stage: down toward Popo
        f32 dx = T->x - S->x;
        if (absf(dx) > 4.0F * S->s) *ax = dx > 0.0F ? 1.0F : -1.0F;
        return;
    }
    *ax = dir;
    if (!(S->fl & AIF_AIR) || S->vy >= 0.0F || S->y >= ey - 10.0F * S->s) return;
    if (below) return;   // (no jump into the stage's underside)
    if (x->status >= 0x112) return;   // (a special under way)
    if (x->pad.button & (SM_BTN_X | SM_BTN_B)) return;   // (a fresh press each time)
    if (x->la_int[1] < 2) {
        *buttons = SM_BTN_X;   // (the Ice Climbers' two jumps)
    } else {
        *ay = 1.0F;
        *buttons = SM_BTN_B;   // Belay by herself
    }
    (void)w;
}

static void change_md(BrawlExt *x, u8 md)
{
    // ref: aiInput::change_md (0x809049D0): the mode, its previous one, the mode's timers
    x->nai_prev = x->nai_mode;
    x->nai_mode = md;
    x->nai_c50 = x->nai_c54 = 0;
    brawl_ai_act_reset(&x->nact);
}

// ref: aiInput::md_down (0x809091A0), mode 123 for a Nana down (aiStat kind 4) or hanging from a ledge (kind 6): a wait, then a get-up
// option held on every other frame. The wait is (int)(-90 (0.8 - 0.003 L) (0.1 + 0.9 randf)) + 20 frames on a ledge (0.2 + 0.8 randf and + 15
// down), L = aiInput+0x98 = 77 for her (the probe's peek), counted by the mode's frame count (aiInput+0x54), which stands still in Down_Wait
// (74) and Cliff_Catch (116). The pick is one randf t: below 0.1 up (climb / stand), 0.25 A (the get-up attack), 0.8 the jump button, else
// the guard button (roll); with her damage at 100 or more t becomes 0.0022 L + t (1 - 0.0022 L). That is the branch the probe took (her
// flags +0x116 bit 1, a nearest opponent over a floor); the others (an opponent off the stage or under her, the danger tests of the
// floor, the rolls 7 / 8 and the drop 6 of a low level) are not ported. The probe: sp_popo_nana_stray draws at 744 (wait 18) and 762
// (0.185: the attack at 763). Claim brawl.nana.md-down.
static void md_down(World *w, Entity *b, const AiS *S, f32 *ax, f32 *ay, u32 *buttons)
{
    BrawlExt *x = brawl_ext(b);
    enum { LVL = 77 };
    const f32 k = 0.8F - 0.003F * (f32)LVL;
    *ax = *ay = 0.0F;
    *buttons = 0;
    if (x->nai_c50 == 0) {
        f32 r = brawl_randf(w, b, "nana_down_wait");
        f32 e = S->kind == 6 ? 0.1F + 0.9F * r : 0.2F + 0.8F * r;
        s32 n = (s32)(-90.0F * k * e) + (S->kind == 6 ? 20 : 15);
        x->nai_c54 = (s16)(n > 0 ? 0 : n);
        x->nai_c50 = 1;
    }
    if (x->nai_c50 == 1) {
        s32 st = x->status;
        if (st == 74 || st == 116) x->nai_c54--;
        if (x->nai_c54 >= 0) {
            f32 t = brawl_randf(w, b, "nana_down_pick");
            if (b->fighter.percent >= 100.0F) {
                f32 e5 = 0.0022F * (f32)LVL;
                t = e5 + t * (1.0F - e5);
            }
            x->nai_c50 = t < 0.1F ? 2 : t < 0.25F ? 3 : t < 0.8F ? 4 : 5;
            x->nai_c54 = 0;
        }
    }
    bool odd = (x->nai_c54 & 1) != 0;
    switch (x->nai_c50) {
    case 2: if (odd) *ay = 1.0F; break;
    case 3: if (odd) *buttons = SM_BTN_A; break;
    case 4: if (odd) *buttons = SM_BTN_X; break;
    case 5: if (odd) *buttons = SM_BTN_R; break;
    default: break;
    }
    if ((x->nai_c50 >= 2 && x->nai_c50 <= 5) && x->nai_c54 > (x->nai_c50 == 4 ? 2 : 10)) change_md(x, 1);
}

// ref: aiInput::child_update (0x809034A0)
bool brawl_ai_nana(World *w, Entity *b, Entity *lead, InputRaw *out)
{
    if (b->kind != SM_KIND_FIGHTER || brawl_char(w, b)->base.kind != K_NANA) return false;
    bool live = lead && lead != b && lead->kind == SM_KIND_FIGHTER;
    BrawlExt *x = brawl_ext(b);
    AiS S, T;
    brawl_ai_fill(w, b, &S);
    if (live) brawl_ai_fill(w, lead, &T);

    // Popo's aiInput::update (0x809032D8) turns her child control off (aiInput+0x3c bit 3; claim brawl.nana.attack-mode): while he is held (aiStat kind 9 with
    // his status below 86, 91 or from 94; read only while her mode is the copy or below), in kind 15 / 17 / 23, or out of play (+0x50 bit 15: KO'd). Her mode
    // goes to 0 then (from 121 up), and back to the copy when it clears. Meanwhile her own aiInput::update runs the whole CPU (brawl_ai_act.c brawl_ai_cpu).
    bool off;
    if (!live || brawl_cext(lead)->sit_special == 5) off = true;
    else if (T.kind == 9 && x->nai_mode <= MD_COPY) off = T.st == 91 || T.st < 86 || T.st >= 94;
    else off = T.kind == 15 || T.kind == 17 || T.kind == 23;
    if (off && !x->nai_cpu) {
        x->nai_cpu = 1;
        // (her target, aiInput+0x110: Popo's while he is out of play, as the child's acts left it, so md_attack finds it gone; else none)
        x->nai_tgt = (s8)(live && brawl_cext(lead)->sit_special == 5 ? entity_index(w, lead) : -1);
        if (x->nai_mode >= MD_COPY) brawl_ai_cpu_change_md(w, b, &S, 0);
    } else if (!off && x->nai_cpu) {
        x->nai_cpu = 0;
        if (x->nai_mode < MD_COPY) brawl_ai_cpu_change_md(w, b, &S, MD_COPY);
    }
    x->pad_cpu = 0;
    if (x->nai_cpu) {
        f32 ax = 0.0F, ay = 0.0F;
        u32 bt = 0;
        if (!brawl_ai_cpu(w, b, &S, &ax, &ay, &bt)) return false;   // (no AI data: the generic follow)
        // Vec2f::clampStick: each axis within 1, the dead zone 0.28
        if (ax > 1.0F) ax = 1.0F;
        else if (ax < -1.0F) ax = -1.0F;
        if (ay > 1.0F) ay = 1.0F;
        else if (ay < -1.0F) ay = -1.0F;
        if (absf(ax) <= 0.28F) ax = 0.0F;
        if (absf(ay) <= 0.28F) ay = 0.0F;
        memset(out, 0, sizeof *out);
        out->stick_x = (s16)(ax * 80.0F + (ax < 0.0F ? -0.5F : 0.5F));
        out->stick_y = (s16)(ay * 80.0F + (ay < 0.0F ? -0.5F : 0.5F));
        out->buttons = bt;
        x->pad_cpu = 1;
        x->nai_oy = (s8)out->stick_y;
        x->nai_ox = (s8)out->stick_x;
        return true;
    }
    if (!live) return false;
    const f32 sc = S.s;
    const f32 e1 = sc * 25.0F, e2 = sc * 50.0F, e3 = sc * 4.0F;   // (the AI system's parameters 0 / 1 / 2: the pack's aiMgr+0x13c)
    s32 port = b->fighter.port;

    f32 dx = T.x - S.x, dy = T.y - S.y, dz = T.z - S.z;
    f32 d2 = dx * dx + dy * dy + dz * dz;
    f32 dist = d2 <= 1.17549435e-38F ? 0.0F : sm_sqrtf(d2);
    if (x->nai_mode == 0 || x->nai_mode < MD_COPY) change_md(x, MD_COPY);   // (md_down ends in mode 1: the copy again)
    x->nai_c54++;   // (the mode's frame count, aiInput+0x54)

    bool r28 = true;
    if (dist <= e1 && dy < 0.7F * e1) {
        if (x->nai_mode != MD_COPY) change_md(x, MD_COPY);
    } else if (T.f58 & 1) {   // (Popo in the Belay's throw or flight: aiStat.chk_chr_stat(1, -1))
        if (x->nai_mode != MD_COPY) change_md(x, MD_COPY);
    } else {
        if (x->nai_mode != MD_DOWN && (S.kind == 4 || S.kind == 6)) change_md(x, MD_DOWN);
        if (x->nai_mode != MD_LADDER && S.kind == 8 && x->nai_mode != MD_COPY) change_md(x, MD_LADDER);
        if (S.kind == 10 && x->nai_mode != MD_CATCH) change_md(x, MD_CATCH);
        if (x->nai_mode != MD_SWIM && S.kind == 12 && x->nai_mode != MD_COPY) change_md(x, MD_SWIM);
        u8 md = x->nai_mode;
        if (md == MD_DOWN || md == MD_LADDER || md == MD_CATCH || md == MD_SWIM) {
            r28 = true;
        } else {
            if (md != MD_ACT) {
                // An off-stage Nana (no floor under her) waits a random count, then goes to the act mode if Popo is far (beyond 3 x the second
                // distance) or over a floor and beyond the first. The count is aiInput+0xd4 + (randi(100) < +0xd7 ? +0xd6 : 0) + randi(+0xd5 + 1) + 1,
                // her CPU's bytes 6, 9, 0, 0 (read live, the probe's peek of aiMgr's input for her; claim brawl.nana.stray-wait): 7..16 frames.
                // The draws are the game's (the oracle's child_update sites). Her own Belay goes to the act at once.
                bool nana_belay = (S.f58 & 1) != 0;
                if (nana_belay) {
                    if (!brawl_ai_over_ground(&S)) change_md(x, MD_ACT);
                } else if (x->nai_c58 < 0) {
                    x->nai_c58++;
                } else if (brawl_ai_over_ground(&S)) {
                    x->nai_c58 = 0;
                } else {
                    if (x->nai_c58 == 0) {
                        enum { D4 = 6, D5 = 9, D6 = 0, D7 = 0 };
                        s32 ei = entity_index(w, b);
                        u32 pct = rng_gameplay(w, ei, "nana_stray_pct", 100);
                        u32 r = rng_gameplay(w, ei, "nana_stray_wait", D5 + 1);
                        x->nai_c58 = (s16)(D4 + (pct < (u32)D7 ? D6 : 0) + (s32)r + 1);
                    }
                    if (--x->nai_c58 == 0 && (dist > 3.0F * e2 || (brawl_ai_over_ground(&T) && dist > e1))) change_md(x, MD_ACT);
                }
            }
            if (x->nai_mode == MD_ACT) {
                // (the act mode stays until the near test above: an act that ends selects the next; brawl_ai_act.c)
                if (!(S.fl & AIF_AIR) && !brawl_char(w, b)->ai_aipd) change_md(x, MD_COPY);   // (no AI data: the stand-in's end)
            } else if (x->nai_mode != MD_CHASE) {
                s32 r22 = 0;
                if (dist > e1) {
                    x->nai_c70 = 0;
                    r22 = 8;
                } else if (S.floor != T.floor) {
                    if (x->nai_c70 < 0) x->nai_c70 = 40;   // (sysPar+0x1e: 20, doubled)
                    if (dist < e1) r22 = 1;
                    else {
                        r22 = 2;
                        if (dist > 0.5F * (e1 + e2)) x->nai_c70 = 0;
                    }
                } else if (!(T.fl & AIF_AIR)) {
                    // aiStat::get_lr_tgt: the side of Popo Nana is on; with him facing away and his stick idle she is let come (r22 = 2)
                    f32 ex = S.x - T.x;
                    f32 lrt = absf(ex) < 0.01F ? T.lr : (ex < 0.0F ? -1.0F : 1.0F);
                    if (T.lr * lrt > 0.0F) {
                        f32 sx = (f32)player_follow_get(w, port, 0)->in.stick_x / 80.0F;
                        if (absf(sx) < 0.01F) r22 = 2;
                    }
                }
                if (r22 > 0) {
                    if (x->nai_c70 > 0) {
                        x->nai_c70 -= r22;
                        r28 = false;
                        if (x->nai_c70 < 0) x->nai_c70 = 0;
                    } else if (x->nai_c70 == 0) {
                        change_md(x, MD_CHASE);
                    }
                }
            }
        }
        if (r28 && x->nai_c70 >= 0) x->nai_c70 = 40;
    }

    // the output of the mode
    u8 md = x->nai_mode;
    f32 ax = 0.0F, ay = 0.0F;
    bool copied = false;
    u32 buttons = 0, act_buttons = 0;
    switch (md) {
    case MD_COPY: {
        // the default branch: Popo's pad of delay frames ago, whole; a damaged Popo (kind 4 / 6) under a non-copy mode stops her
        *out = player_follow_get(w, port, 5)->in;
        ax = (f32)out->stick_x / 80.0F, ay = (f32)out->stick_y / 80.0F;
        copied = true;
        break;
    }
    case MD_CHASE: {
        if (S.floor != T.floor) return false;   // (md_chase: not ported)
        if (S.kind == 22) {
            ay = 1.0F;
        } else if ((T.fl & AIF_AIR) && T.y > S.y + 20.0F * sc) {
            bool gr_free = S.kind == 1, air_free = S.kind == 2;
            if (gr_free || (air_free && S.vy < 0.0F)) {
                if ((f32)x->nai_oy / 80.0F <= 0.1F) ay = 1.0F;   // (aiIpBuf::getStick(0) of her own buffer: her last output's y)
            }
        }
        f32 e8 = T.x - e3 * T.lr - S.x;
        f32 e9 = T.lr * e8;
        f32 f30 = e8 > 0.0F ? 1.0F : -1.0F;
        if (brawl_ai_over_ground(&T)) {
            if (absf(e9) <= 50.0F * sc) {
                if (e9 <= 10.0F * sc) f30 *= e9 < 0.0F ? 0.75F : 0.6F;
                else f30 *= 0.75F;
            }
        }
        ax = f30;
        if (absf(e9) < e1) {
            if (e9 >= 0.0F) {
                change_md(x, MD_COPY);
            } else if ((f30 > 0.0F && (S.fl & AIF_WALL_R)) || (f30 < 0.0F && (S.fl & AIF_WALL_L))) {
                change_md(x, MD_COPY);
                x->nai_c70 = -1;
            }
        }
        // Vec2f::clampStick: / 80, clamped to 1, the dead zone 0.28
        ax = ax * 80.0F * (1.0F / 80.0F), ay = ay * 80.0F * (1.0F / 80.0F);
        if (absf(ax) <= 0.28F) ax = 0.0F;
        if (absf(ay) <= 0.28F) ay = 0.0F;
        // after it, still in 122 (not switched) and in the air with Popo within the first distance, a nudge toward the place; the stick stays within 1
        if (x->nai_mode == MD_CHASE) {
            if (S.fl & AIF_AIR) {
                if (dist < e1) {
                    f32 e12 = T.x - S.x - T.lr * e3;
                    if (absf(e12) > 1.5F * sc) ax += 0.0625F * e12;
                }
                if (T.kind == 6) ay = 0.0F;
                if (ax > 1.0F) ax = 1.0F;
                else if (ax < -1.0F) ax = -1.0F;
            } else {
                // the grounded post block (child_update 0x8090426c..0x80904694): Popo's stick of two frames ago while he runs or walks, no walking into him, and the
                // far dash dance (an output in the direction of the last one is dropped, a start from rest is full)
                const f32 tbx = (f32)player_follow_get(w, port, 2)->in.stick_x / 80.0F;
                const f32 tb2 = tbx > 1.0F ? 1.0F : tbx < -1.0F ? -1.0F : tbx;
                const f32 pox = (f32)x->nai_ox / 80.0F;
                const s32 ts = brawl_cext(lead)->status, ss = brawl_cext(b)->status;
                const bool t_run = ts == 3 || ts == 4 || ts == 5 || ts == 8, s_run = ss == 3 || ss == 4 || ss == 5 || ss == 8;
                bool dash_dance = false;
                if (dist < e2) {
                    if (t_run) {
                        if (s_run) {
                            ax = tb2;
                            if (absf(dx) < 7.0F * sc) ax = tb2 * 0.8F;
                        } else if (dist < e1 && dx * T.vx <= e3) {
                            ax = 0.0F;
                        }
                    } else if (ts == 1 && ss == 1 && dist < e1 && dist > 5.0F * sc) {
                        ax = tb2 + 0.3F * T.lr;
                    }
                    if (S.lr * T.lr > 0.0F) {
                        f32 e11 = T.vx * T.lr;
                        if (e11 >= 0.05F && dx * T.lr <= e3) ax = 0.0F;
                        if (ts == 1) {
                            if (dist < e1) {
                                if (ss == 3 || ss == 4) {
                                    ax = 0.0F;
                                } else if (absf(ax) > 0.8F && absf(pox) < 0.7F) {
                                    ax = 0.25F * ax + 0.75F * pox;
                                }
                            }
                        } else if (ts == 3 || ts == 4) {
                            if (!(ss >= 3 && ss < 9)) dash_dance = true;
                        }
                    }
                } else if (!(ss >= 3 && ss < 9) && ss != 152 && ss != 154) {
                    dash_dance = true;
                }
                if (dash_dance) {
                    if (ax * pox > 0.25F) ax = 0.0F;
                    else if (absf(ax) > 0.01F && absf(pox) < 0.01F) ax = ax > 0.0F ? 1.0F : -1.0F;
                }
                if (ax > 1.0F) ax = 1.0F;
                else if (ax < -1.0F) ax = -1.0F;
            }
        }
        break;
    }
    case MD_ACT:
        // the game's act (brawl_ai_act.c: aiAct over the AI data); the stand-in when the data isn't loaded. Vec2f::clampStick: each axis within 1,
        // the dead zone 0.28
        if (brawl_ai_act_mode(w, b, &S, &T, &ax, &ay, &act_buttons)) {
            if (ax > 1.0F) ax = 1.0F;
            else if (ax < -1.0F) ax = -1.0F;
            if (ay > 1.0F) ay = 1.0F;
            else if (ay < -1.0F) ay = -1.0F;
            if (absf(ax) <= 0.28F) ax = 0.0F;
            if (absf(ay) <= 0.28F) ay = 0.0F;
        } else {
            act_pad(w, b, &S, &T, &ax, &ay, &act_buttons);
        }
        break;
    case MD_DOWN:
        if (S.kind != 4 && S.kind != 6) {
            change_md(x, MD_COPY);
            *out = player_follow_get(w, port, 5)->in;
            ax = (f32)out->stick_x / 80.0F, ay = (f32)out->stick_y / 80.0F;
            copied = true;
            break;
        }
        {
            // Popo near and down, on a ledge, or in one of the statuses below: she holds (aiInput+0x50 = 100, an empty pad)
            s32 ts = brawl_cext(lead)->status;
            bool hold = dist <= e2 && (T.kind == 4 || T.kind == 6 || (ts >= 81 && ts <= 83) || (ts >= 118 && ts <= 123) || (ts >= 142 && ts <= 145) || ts == 190);
            if (hold) x->nai_c50 = 100;
            else if (x->nai_c50 >= 100) x->nai_c50 = x->nai_c54 = 0;
            if (x->nai_c50 < 100) md_down(w, b, &S, &ax, &ay, &act_buttons);
        }
        break;
    default:
        return false;   // (ladder, catch, swim)
    }
    if (copied) buttons = out->buttons;
    if (md == MD_ACT || (md == MD_DOWN && !copied)) buttons = act_buttons;
    // After the mode's pad (child_update 0x80904694), but in the chase: with Popo over a floor, a Nana in the air and falling with no button pressed steers back over the
    // stage (aiInput::auto_safe, a ramp of 0.5 a frame to 0.7 added to her stick x while where she will be in IC 20 frames has no floor under it, 1/12 a frame back
    // to nothing while it has)
    if (x->nai_mode != MD_CHASE && brawl_ai_over_ground(&T) && buttons == 0 && (S.fl & AIF_AIR) && S.vy < 0.0F) {
        const Stage *st = world_stage(w);
        f32 e0 = S.x + S.vx * 20.0F;
        f32 lo = S.fl_l > -240.0F + 30.0F ? S.fl_l : -240.0F + 30.0F, hi = S.fl_r < 240.0F - 30.0F ? S.fl_r : 240.0F - 30.0F;
        (void)st;
        lo += 1.0F, hi -= 1.0F;
        f32 d;
        bool floor_at = env_floor_below(w, (Vec2){ e0, S.y }, &d) >= 0;
        f32 v = x->la_float[LF_8C];
        if ((e0 < lo || e0 > hi) && !floor_at) {
            if (e0 < lo) { v += 0.5F; if (v > 0.7F) v = 0.7F; }
            else { v -= 0.5F; if (v < -0.7F) v = -0.7F; }
        } else if (v > 0.0F) {
            v -= 0.083333336F;
            if (v < 0.0F) v = 0.0F;
        } else if (v < 0.0F) {
            v += 0.083333336F;
            if (v > 0.0F) v = 0.0F;
        }
        x->la_float[LF_8C] = v;
        ax += v;
        if (ax > 1.0F) ax = 1.0F;
        else if (ax < -1.0F) ax = -1.0F;
        copied = false;
        out->stick_x = (s16)(ax * 80.0F + (ax < 0.0F ? -0.5F : 0.5F));   // (the copy keeps everything else: the C-stick, triggers, buttons)
    } else if (x->nai_mode != MD_CHASE) {
        x->la_float[LF_8C] = 0.0F;
    }
    if (!copied) {
        InputRaw keep = *out;
        memset(out, 0, sizeof *out);
        out->stick_x = (s16)(ax * 80.0F + (ax < 0.0F ? -0.5F : 0.5F));
        out->stick_y = (s16)(ay * 80.0F + (ay < 0.0F ? -0.5F : 0.5F));
        if (md == MD_COPY || (md == MD_DOWN && x->nai_mode == MD_COPY)) { out->cstick_x = keep.cstick_x; out->cstick_y = keep.cstick_y; out->l_analog = keep.l_analog; out->r_analog = keep.r_analog; out->buttons = keep.buttons; }
        if (md == MD_ACT || (md == MD_DOWN && !copied)) out->buttons = act_buttons, x->pad_cpu = 1;
    }
    x->nai_oy = (s8)out->stick_y;
    x->nai_ox = (s8)out->stick_x;
    return true;
}
