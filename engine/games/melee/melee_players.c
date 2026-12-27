// melee_players.c — Melee's players with two fighters (ARCHITECTURE §2.9): the Ice Climbers' Nana and
// any partner that follows its leader the way she does, and the Zelda <-> Sheik transformation.
//
// The game gives each player up to two fighters (pl/player.c ftMapping_list: CKind_PopoNana is Popo and
// Nana, CKind_Zelda / CKind_Seak are Zelda and Sheik with has_transformation). Here they are the core's
// bodies of one player (sm_player.h): Nana is a PARTNER, the other half of Zelda/Sheik a FORM.
//
// Nana is a CPU fighter whose CPU kind (CpuKind_Nana, ftCo_0A01.c:ftCo_800A101C) plays Popo's input
// back from a 30-entry queue: each frame her CPU step (Fighter_procCpu, between procAnim and procInput)
// pushes Popo's processed input of the frame before, with his position and facing
// (ftCo_800B0918), and while she is synced (cpu.xFA_b7) takes the entry five pushes old
// (ftCo_800B0AF4): she acts six frames after him. In states with MotionState.x9_b0 she is pulled 5%
// of the way toward the position queued with that entry and takes its facing. Out of sync, her
// CPU AI drives her until she can resync (ftCo_800B0E98); the AI is melee_cpu.c, the game's own (the
// AI alone with Popo asleep is not: a trace harness feeds that pad, oracle point "partner.cpu"; research/
// melee/divergences.toml melee.nana.cpu-ai). The queue is the player's follow ring (PlayerBodies.follow).
#include <string.h>

#include "gen/melee_ms_flags.h"
#include "melee_fighters.h"
#include "melee_env.h"
#include "melee_game.h"
#include "melee_specials.h"
#include "sm_player.h"

#define X(e) melee_ext(e)

// --- the bodies a player brings (GameModule.bodies; ref: pl/player.c ftMapping_list) -------------

u32 melee_bodies(s32 kind, SmBodySpec *out, u32 max)
{
    if (!max) return 0;
    memset(out, 0, sizeof *out);
    switch (kind) {
    case MELEE_FT_POPO: out->kind = MELEE_FT_NANA, out->role = SM_BODY_PARTNER; return 1;
    case MELEE_FT_ZELDA: out->kind = MELEE_FT_SEAK, out->role = SM_BODY_FORM; return 1;
    case MELEE_FT_SEAK: out->kind = MELEE_FT_ZELDA, out->role = SM_BODY_FORM; return 1;
    default: return 0;
    }
}

// --- the partner's CPU step (ref: ft/kinds/ftCommon/ftCo_0A01.c) ---------------------------------

bool melee_ms_follow_flag(const World *w, const Entity *e)
{
    s32 ms = e->sm.id;
    if (ms >= 0 && ms < MELEE_MS_COMMON_FLAGGED) return (kMeleeMsFollowCommon[ms >> 3] >> (ms & 7)) & 1;
    const char *file = kMeleeFighters[melee_char(w, e)->base.kind].file;
    for (u32 k = 0; k < SM_ARRAY_COUNT(kMeleeMsFollowKinds); k++) {
        if (strcmp(kMeleeMsFollowKinds[k].file, file)) continue;
        s32 i = ms - MS_COUNT;
        return i >= 0 && (u32)i < kMeleeMsFollowKinds[k].n && ((kMeleeMsFollowKinds[k].bits[i >> 3] >> (i & 7)) & 1);
    }
    return false;
}

// ref: ft_0892.c:ft_800895E0 — Fighter.x2070 (its x2071 nibble, bits and x2073), the motion state's x4_flags.
// (ft_800895E0's own substitutions, Luigi's 0x71 and a stage item's throw 0x62, aren't made.)
u32 melee_ms_x2070(const World *w, const Entity *e)
{
    s32 ms = e->sm.id;
    if (ms >= 0 && ms < (s32)SM_ARRAY_COUNT(kMeleeMsX2070Common)) return kMeleeMsX2070Common[ms];
    const char *file = kMeleeFighters[melee_char(w, e)->base.kind].file;
    for (u32 k = 0; k < SM_ARRAY_COUNT(kMeleeMsX2070Kinds); k++) {
        if (strcmp(kMeleeMsX2070Kinds[k].file, file)) continue;
        s32 i = ms - MS_COUNT;
        return i >= 0 && (u32)i < kMeleeMsX2070Kinds[k].n ? kMeleeMsX2070Kinds[k].flags[i] : 0;
    }
    return 0;
}

// ftCo_0A01.c:inlineM0: a processed stick axis back to the CPU pad's s8
static s8 stick_s8(f32 x) { return x >= 0.0F ? (s8)(s32)(127.0F * x) : (s8)(s32)(128.0F * x); }

// ref: ftCo_800B0918 — the leader's frame into the queue (its input as its last procInput left it)
static void push_leader(World *w, s32 port, const Entity *lead)
{
    const MeleeInput *in = &melee_cext(lead)->in;
    FollowFrame f;
    memset(&f, 0, sizeof f);
    f.in.stick_x = stick_s8(in->lstick[0][0]);
    f.in.stick_y = stick_s8(in->lstick[0][1]);
    f.in.cstick_x = stick_s8(in->cstick[0][0]);
    f.in.cstick_y = stick_s8(in->cstick[0][1]);
    u8 t = in->trigger[0] >= 1.0F ? 1 : 0;   // (u8)triggers[0]: the float truncated
    f.in.l_analog = f.in.r_analog = t;
    f.in.buttons = in->held[0];
    f.pos = lead->posture.pos;
    f.facing = (f32)lead->posture.facing;
    player_follow_push(w, port, &f);
}

// ref: ftCo_800A3200 (the ledge), isInCaptureWait, isInTeeter and the other states of ftCo_800B0CA8
static bool leader_busy(s32 ms)
{
    return ms == MS_CLIFFCATCH || ms == MS_CLIFFWAIT || ms == MS_CAPTUREWAITHI || ms == 227 ||
           (ms >= 266 && ms <= 270) ||                       // ShoulderedWait .. ShoulderedTurn
           ms == MS_OTTOTTO || ms == MS_OTTOTTOWAIT || ms == 288 || ms == 289 ||   // CaptureKirby, CaptureWaitKirby
           ms == MS_REBIRTH || ms == MS_REBIRTHWAIT || ms == 305 || ms == 306 ||   // WarpStarJump, WarpStarFall
           (ms >= 145 && ms <= 147);                         // ItemParasolFall .. ItemParasolDamageFall
}

// ref: ftCo_800B0CA8(fp0 = the partner, fp1 = the leader): the pair can stay (or become) synced
static bool can_sync(const World *w, const Entity *p, const Entity *lead)
{
    if (leader_busy(lead->sm.id)) return false;
    if (lead->situation == SM_GROUND && p->situation != SM_GROUND && lead->posture.pos.y > p->posture.pos.y &&
        melee_cext(p)->pos_delta.y < 0.0F)
        return false;
    if (melee_ms_follow_flag(w, p)) return true;
    switch (p->sm.id) {
    case MS_SQUAT: case MS_SQUATWAIT: case MS_LANDING: case MS_LANDINGFALLSPECIAL:
    case MS_LANDINGAIRN: case MS_LANDINGAIRF: case MS_LANDINGAIRB: case MS_LANDINGAIRHI: case MS_LANDINGAIRLW:
        return true;
    default:
        return false;
    }
}

static f32 dist2(const Entity *a, const Entity *b)
{
    f32 dx = a->posture.pos.x - b->posture.pos.x, dy = b->posture.pos.y - a->posture.pos.y;
    return dx * dx + dy * dy;
}

// The partner's own up special (msid 361..366: the Ice Climbers' Squall Hammer / Belay halves)
static bool own_up_special(const World *w, const Entity *p)
{
    s32 k = melee_char(w, p)->base.kind;
    return (k == MELEE_FT_POPO || k == MELEE_FT_NANA) && p->sm.id >= 361 && p->sm.id <= 366;
}

// ref: ftCo_800B0E98 — resync: both on the ground, near each other, moving alike, the partner free
static bool resync(const World *w, const Entity *p, const Entity *lead)
{
    if (!can_sync(w, p, lead) || lead->situation != SM_GROUND || p->situation != SM_GROUND) return false;
    if (melee_cext(p)->follow.upb || own_up_special(w, p)) return false;
    // ftCo_CpuShouldAct (the AI isn't in its recovery behaviour) or Wait
    if (!melee_cpu_acting(p) && p->sm.id != MS_WAIT) return false;
    Vec3 da = melee_cext(p)->pos_delta, db = melee_cext(lead)->pos_delta;
    f32 x = da.x - db.x, y = da.y - db.y, r = ATTR(w, p, mid_walk_point);
    if (x * x + y * y > r * r) return false;
    return dist2(p, lead) < 25.0F * 25.0F;
}

// ref: ftCo_800B101C's synced branch (inline0): what breaks the sync
static bool desync(const World *w, Entity *p, const Entity *lead)
{
    if (own_up_special(w, p)) {
        X(p)->follow.upb = 1;
        return true;
    }
    if (dist2(p, lead) > 25.0F * 25.0F) return true;
    return !can_sync(w, p, lead);
}

// The CPU pad as the trace shows it after procInput (its processed stick, buttons and trigger).
static bool fed_pad(World *w, Entity *p)
{
    MeleeFollow f;
    if (!oracle(w, p, "partner.cpu", &f, sizeof f)) return false;
    MeleeFollow *m = &X(p)->follow;
    m->lx = f.lx, m->ly = f.ly, m->cx = f.cx, m->cy = f.cy, m->lt = f.lt, m->rt = f.rt, m->buttons = f.buttons;
    return true;
}

static void neutral_pad(MeleeFollow *m)
{
    m->lx = m->ly = m->cx = m->cy = 0;
    m->lt = m->rt = 0;
    m->buttons = 0;
}

// ref: fighter.c:Fighter_procCpu -> ftCo_800B3900: ftCo_800B33B0, 800B2AFC (CpuKind_Nana: ftCo_800B101C), the
// AI's command step (ftCo_800B2790, ftCo_800B3E04), then ftCo_800B0AF4. Act pass 2, before every fighter's
// procInput. The AI is melee_cpu.c.
void melee_follow_cpu(World *w, Entity *p)
{
    s32 port = p->fighter.port;
    Entity *lead = player_active(w, port);
    MeleeFollow *m = &X(p)->follow;
    if (!m->started) melee_follow_spawn(w, p);
    melee_cpu_pre(w, p);
    // ftCo_800A589C: the player's other fighter, none while it sleeps: the AI alone (ftCo_800AEFB8, not ported:
    // a trace feeds its pad, else it is neutral; melee.nana.cpu-ai)
    if (!lead || lead == p || lead->kind != SM_KIND_FIGHTER) {
        if (!fed_pad(w, p)) neutral_pad(m);
        melee_cpu_tick_end(p);
        return;
    }
    push_leader(w, port, lead);
    melee_cpu_level(p, lead->fighter.percent);
    if (m->synced) {
        melee_cpu_synced(w, p, lead);
        if (desync(w, p, lead)) {
            m->synced = 0;
            melee_cpu_on_desync(p);
            neutral_pad(m);   // lstick, buttons and triggers zeroed (the C-stick kept, then the AI's)
        }
    } else {
        melee_cpu_desynced(w, p, lead);
        if (resync(w, p, lead)) {
            m->synced = 1;
            melee_cpu_on_resync(p);
        }
    }
    if (p->situation == SM_GROUND) m->upb = 0;
    melee_cpu_run(w, p);   // the AI's commands (ftCo_800B2790, ftCo_800B3E04)
    melee_cpu_tick_end(p);
    if (!m->synced) return;
    // ref: ftCo_800B0AF4's inlineJ0: while Popo's Blizzard plays on the ground (SpecialLw) a Nana in a common state
    // starts hers at once, facing away from him, whatever the queue holds (the pad stays as it was); not from a
    // Fire Flower shot
    if (lead->sm.id == 357 && p->sm.id < MS_COUNT && p->sm.id != 153 && p->sm.id != 154 /* ftCo_MS_FireFlowerShoot(Air) */) {
        const MeleeSpecials *sp = melee_specials(w, p);
        if (sp && sp->special_lw) {
            p->posture.facing = -lead->posture.facing;
            sp->special_lw(w, p);
            return;
        }
    }
    const FollowFrame *f = player_follow_get(w, port, 5);
    m->lx = (s8)f->in.stick_x, m->ly = (s8)f->in.stick_y;
    m->cx = (s8)f->in.cstick_x, m->cy = (s8)f->in.cstick_y;
    m->buttons = f->in.buttons;
    m->lt = f->in.l_analog, m->rt = f->in.r_analog;
    if (melee_ms_follow_flag(w, p)) {
        // (the game's lerp is in double precision; f32 here)
        p->posture.pos.x = 0.95F * p->posture.pos.x + 0.05F * f->pos.x;
        p->posture.pos.y = 0.95F * p->posture.pos.y + 0.05F * f->pos.y;
        if (p->sm.id != 357 && p->sm.id != 358) p->posture.facing = f->facing < 0.0F ? -1 : 1;   // (not in her Blizzard)
    }
}

// The partner's CPU pad as Fighter_procInput reads it (ftCo_GetCpuLStickX .. ftCo_GetCpuButtons).
static f32 axis(s8 v)
{
    f32 r = v > 0 ? (f32)v / 127.0F : (f32)v / 128.0F;
    return r > 1.0F ? 1.0F : r < -1.0F ? -1.0F : r;
}

void melee_follow_pad(const Entity *p, f32 *lx, f32 *ly, f32 *cx, f32 *cy, f32 *l, f32 *r, u32 *buttons)
{
    const MeleeFollow *m = &melee_cext(p)->follow;
    *lx = axis(m->lx), *ly = axis(m->ly), *cx = axis(m->cx), *cy = axis(m->cy);
    f32 lt = (f32)m->lt / 255.0F, rt = (f32)m->rt / 255.0F;
    *l = lt > 1.0F ? 1.0F : lt;
    *r = rt > 1.0F ? 1.0F : rt;
    *buttons = m->buttons;
}

bool melee_follows(const Entity *e) { return e->fighter.role == SM_BODY_PARTNER; }

// A partner's CPU at its spawn (ref: ftCo_800A101C for Nana: out of sync, every queue entry the
// leader's position and facing with a neutral pad), done at its first CPU step: the leader is still
// where both spawned.
void melee_follow_spawn(World *w, Entity *p)
{
    MeleeFollow *m = &X(p)->follow;
    memset(m, 0, sizeof *m);
    m->started = 1;
    const Entity *lead = player_active(w, p->fighter.port);
    melee_cpu_init(w, p, lead && lead != p);
    if (!lead || lead == p) return;
    FollowFrame f;
    memset(&f, 0, sizeof f);
    f.pos = lead->posture.pos;
    f.facing = (f32)lead->posture.facing;
    player_follow_fill(w, p->fighter.port, &f);
}

// --- the player's shared stale-move table (pl/types.h StaleMoveTable is per player) -------------

StaleQueue *melee_stale_queue(World *w, Entity *e)
{
    Entity *b = e->kind == SM_KIND_FIGHTER || e->kind == SM_KIND_DORMANT ? player_body(w, e->fighter.port, 0) : NULL;
    // (a split match's player has a body of another game too: its first body may not be Melee's, sm_split.h)
    return b && entity_peer(b, e) ? &b->hit.stale : &e->hit.stale;
}

// --- Zelda <-> Sheik: the handover (ref: ftcommon.c:ftCommon_8007EFC8) -----------------------------

Entity *melee_transform(World *w, Entity *src)
{
    s32 port = src->fighter.port;
    Entity *dst = NULL;
    for (s32 i = 0; i < w->players[port].n && !dst; i++) {
        Entity *b = player_body(w, port, i);
        if (b && b != src && b->kind == SM_KIND_DORMANT && b->fighter.role != SM_BODY_PARTNER && b->fighter.role != SM_BODY_TWIN && b->fighter.role != SM_BODY_DONOR &&
            b->game == src->game)   // (a split match's twin is another game's body, sm_split.h)
            dst = b;
    }
    if (!dst) return NULL;
    MeleeExt *s = X(src), *d = X(dst);
    // Fighter_UnkInitReset_80067C98 and ftCommon_8007E2FC on the one waking up, then what carries over
    melee_reset_body(w, dst);
    dst->posture.pos = src->posture.pos;
    dst->posture.pos_prev = src->posture.pos_prev;
    d->pos_delta = s->pos_delta;
    d->prev_pos = s->prev_pos;
    dst->posture.facing = src->posture.facing;
    d->facing_prev = src->posture.facing;   // facing_dir1 is the player's facing (Player_GetFacingDirection)
    dst->fighter.percent = src->fighter.percent;
    dst->kin.ch[KIN_SELF] = src->kin.ch[KIN_SELF];
    dst->situation = src->situation;
    dst->kin.ch[KIN_SELF_GROUND].x = src->kin.ch[KIN_SELF_GROUND].x;
    dst->kin.ch[KIN_KNOCKBACK_GROUND].x = src->kin.ch[KIN_KNOCKBACK_GROUND].x;   // xF0_ground_kb_vel
    dst->kin.ch[KIN_GAME3].x = src->kin.ch[KIN_GAME3].x;                         // xF4: the attacker-shield push
    dst->kin.ch[KIN_JOSTLE] = src->kin.ch[KIN_JOSTLE];                           // xF8_playerNudgeVel
    d->in = s->in;                                                               // input, its timers and counters
    dst->input = src->input;
    d->h.source = s->h.source;                                                   // dmg.x18c4_source_ply
    dst->fighter.jumps_used = src->fighter.jumps_used;
    d->walljump_used = s->walljump_used;
    dst->hit.shield.health = src->hit.shield.health;
    // ftColl_8007B760: the timed intangibility goes on (its `x198C = 2` test is an assignment: always)
    if (src->hit.body.intangible > 0) melee_body_timed_intangible(dst, src->hit.body.intangible);
    // ft_800849EC: mpCopyCollData
    dst->coll = src->coll;
    d->ecb_desired = s->ecb_desired;
    d->coll_last = s->coll_last;
    d->coll_cur = s->coll_cur;
    d->env_flags = s->env_flags;
    d->ecb_locked = s->ecb_locked;
    d->ecb_lock = s->ecb_lock;
    d->ledge_left = s->ledge_left;
    d->ledge_right = s->ledge_right;
    d->coll_facing = s->coll_facing;
    dst->pose.bone[0].t = dst->posture.pos;
    // ftCo_800BFD04: the other one sleeps; the player is the woken one now
    player_set_active(w, port, dst->fighter.body);
    return dst;
}
