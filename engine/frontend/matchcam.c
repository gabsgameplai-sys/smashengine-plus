// matchcam.c — the Melee match camera fed from a World (see matchcam.h).
#include "matchcam.h"
#include "brawl_article.h"
#include "brawl_enemy.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "entrycam.h"
#include "melee_game.h"
#include "melee_ground.h"
#include "melee_specials.h"
#include "sm_split.h"

#define KIND_KIRBY 4   // FighterKind Ft_Kind_Kirby

// A fighter body of a port (what subject_of numbers): a fighter, or one put out or asleep.
static bool fsession_like_body(const Entity *e)
{
    return e->game != SM_GAME_NONE && (e->kind == SM_KIND_FIGHTER || e->kind == SM_KIND_DORMANT || (e->kind == SM_KIND_NONE && !e->link.freed));
}

bool matchcam_stage(const World *w, MeleeCamStage *out)
{
    MeleeCameraParams p;
    if (!melee_camera_params(w, &p)) return false;
    memset(out, 0, sizeof *out);
    out->left = p.bounds.left;
    out->right = p.bounds.right;
    out->top = p.bounds.top;
    out->bottom = p.bounds.bottom;
    out->centre = p.centre;
    out->blast_top = p.blast.top;
    out->floor = -10000.0F;   // stage_info.x724 (gr/ground.c:218); only Brinstar's lava moves it
    out->fov = p.fov;
    out->pan_deg = p.pan_deg;
    out->yaw_k = p.yaw_k;
    out->pitch_k = p.pitch_k;
    out->track_ratio = p.track_ratio;
    out->fixed_zoom = p.fixed_zoom;
    out->track_smooth = p.track_smooth;
    out->zoom_min = p.zoom_min;
    out->zoom_max = p.zoom_max;
    out->fixed = p.fixed;
    out->fixed_eye = p.fixed_eye;
    out->fixed_fov = p.fixed_fov;
    out->fixed_vert = p.fixed_vert;
    out->fixed_horz = p.fixed_horz;
    return true;
}

// The motion state's cam_cb (ref: ft/ftmotionstates.c, ft_0D31.c, ft_0D4D.c, ftcliffcommon.c,
// ftCo_Throw.c / ftCo_Thrown.c).
static u8 box_mode(const World *w, const Entity *e)
{
    s32 s = e->sm.id;
    if (s >= MS_DEADDOWN && s <= MS_DEADUP) return MCAM_BOX_KEEP;   // an empty cam_cb
    if (s >= MS_DEADUPSTAR && s <= 10) return MCAM_BOX_STAR;        // DeadUpStar(Ice), DeadUpFall*
    if (s == MS_SLEEP) return MCAM_BOX_OFF;
    if (s == MS_REBIRTH) return MCAM_BOX_AT;
    // Kirby's up throw and its victim: only the bone position moves (ftCamera_800762F4)
    if (s == MS_THROWHI && melee_char(w, e)->base.kind == KIND_KIRBY) return MCAM_BOX_KEEP;
    return MCAM_BOX_FOLLOW;
}

// A fighter body's camera subject: port + 8 x × its body index (each of a player's fighters has one in
// Melee: Popo and Nana, Zelda and Sheik), -1 past the table.
// A hybrid's bodies (research/crossgame.md §19) are one subject, its first: the active one fills it, the camera follows
// it across a swap; its dormant bodies are none (-2).
static s32 subject_of(const World *w, const Entity *e)
{
    s32 port = e->fighter.port, s = port + 8 * (s32)e->fighter.body;
    // a Classic boss (Master / Crazy Hand, no player's): its camera box frames it with the players (ftCamera_UpdateCameraBox, melee_ft_masterhand.c)
    if (e->game == SM_GAME_MELEE && port == SM_MAX_PORTS - 1) {
        const MeleeSpecials *sp = melee_specials(w, e);
        if (sp && sp->boss) return MCAM_FIGHTER_SUBJECTS - 2 + (port & 1);
    }
    // (a to-the-beat rotation's fighters likewise: research/crossgame.md §20)
    if (port >= 0 && port < SM_MAX_PORTS && (hybrid_def(w, port) || (w->beat.on && w->beat.p[port].n >= 2))) return e->kind == SM_KIND_DORMANT ? -2 : port;
    // another game's fighter: its port's subject, a partner's the second (its body index is its own game's: Ultimate's Pokemon
    // Trainer numbers its Pokemon 0..2, and Charizard's 2 fell past the table, so the camera framed nobody of that port); its
    // sleeping bodies are none, so they can't turn the active one's subject off
    if (e->game != SM_GAME_MELEE && port >= 0 && port < SM_MAX_PORTS) return e->kind == SM_KIND_DORMANT ? -2 : port + 8 * (e->fighter.role == SM_BODY_PARTNER ? 1 : 0);
    return port >= 0 && port < SM_MAX_PORTS && s < MCAM_FIGHTER_SUBJECTS ? s : -1;
}

// Another game's fighter in a match on a Melee, Brawl or Ultimate stage (research/crossgame.md §6.4, §22.2, §22.4): a generic camera
// subject from its collision diamond in the stage's units (the fighter's own units times its game's unit_scale over the
// stage's), with a margin as the games' own boxes have around the collision box. Through a KO (its own game has it dead, or
// it is past the stage's blast zone) and its revival it goes through the stage game's phases for its own fighters (below). Its
// game's own box modes (KO stars, sleeps) aren't known here.
typedef struct GenericSubject {
    Vec2 pos;      // the fighter's place, stage units
    f32 yoff;      // the diamond's middle above pos
    f32 half_w;    // half its width, margin included
    f32 half_h;    // half its height, margin included
} GenericSubject;

// What a generic subject's fighter is doing (generic_subject): in play, KO'd (its game has it dead, or it is past the blast zone),
// or reviving (its game's revival: the platform's descent and wait).
enum { GEN_PLAY, GEN_KO, GEN_REVIVE };

// The revival point a reviving fighter comes down to: the stage's restart point nearest it across (the platform comes straight
// down; ultcam.c revival_point), else where it is. Stage units.
static Vec2 generic_revival_point(const World *w, Vec2 pos)
{
    const Stage *st = world_stage(w);
    Vec2 best = pos;
    f32 bd = 3.4e38F;
    for (s32 i = 0; st && i < st->npoints; i++) {
        const StagePoint *p = &st->points[i];
        if (p->kind != SM_POINT_RESPAWN) continue;
        f32 d = fabsf(p->pos.x - pos.x);
        if (d < bd) bd = d, best = (Vec2){ p->pos.x, p->pos.y };
    }
    return best;
}

static s32 generic_phase(const World *w, const Entity *e, const GenericSubject *g)
{
    const GameModule *eg = entity_game(w, e);
    const u8 k = eg && eg->split && eg->split->klass ? eg->split->klass(w, e) : SM_SC_COUNT;
    if (k == SM_SC_DEAD) return GEN_KO;
    const Stage *st = world_stage(w);
    if (st) {
        const StageRect *b = &st->blast;
        if (g->pos.x < b->left || g->pos.x > b->right || g->pos.y < b->bottom || g->pos.y > b->top) return GEN_KO;
    }
    return k == SM_SC_REVIVE ? GEN_REVIVE : GEN_PLAY;
}

// The subject, and its phase (GEN_*).
static s32 generic_subject(const World *w, const Entity *e, GenericSubject *g)
{
    const MatchAssets *as = world_assets(w);
    f32 k = as ? sm_units_to_stage(as, e->game, w->rules.xg_size) : 1.0F;
    const Diamond *d = &e->coll.diamond;
    f32 margin = 4.0F;   // Melee's boxes reach a few units past the ECB (Fox: ftData.x3C)
    g->pos = (Vec2){ e->posture.pos.x * k, e->posture.pos.y * k };
    g->yoff = (d->top + d->bottom) * 0.5F * k;
    g->half_w = (d->right > -d->left ? d->right : -d->left) * k + margin;
    g->half_h = (d->top - d->bottom) * 0.5F * k + margin;
    return generic_phase(w, e, g);
}

static s32 generic_box(const World *w, const Entity *e, MeleeCamFighter *f)
{
    GenericSubject g;
    const s32 phase = generic_subject(w, e, &g);
    f->pos = g.pos;
    f->data[0] = g.yoff;       // y offset: the diamond's middle
    f->data[1] = g.half_w;     // front
    f->data[2] = -g.half_w;    // back
    f->data[3] = g.half_h;     // up
    f->data[4] = -g.half_h;    // down
    f->data[5] = 0.0F;         // forward
    f->facing = e->posture.facing >= 0 ? 1.0F : -1.0F;
    f->scale = 1.0F;
    return phase;
}

s32 matchcam_fighters(const World *w, const s32 *prev_state, bool first, MeleeCamFighter *out, s32 max)
{
    s32 n = max < MCAM_MAX_SUBJECTS ? max : MCAM_MAX_SUBJECTS;
    memset(out, 0, sizeof *out * (size_t)n);
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        s32 port = e->fighter.port, s = subject_of(w, e);
        if (s < 0 || s >= n || !fsession_like_body(e)) continue;
        MeleeCamFighter *f = &out[s];
        if ((e->kind == SM_KIND_NONE && !e->link.freed) || e->kind == SM_KIND_DORMANT) {
            f->box = MCAM_BOX_OFF;   // out of stocks, or a player's sleeping fighter (ftCo_800BFD04)
            continue;
        }
        if (e->game != SM_GAME_MELEE) { // another game's fighter (a mixed match): the generic source
            if (e->kind != SM_KIND_FIGHTER) continue;
            // As a Melee fighter's box goes through a KO: kept where it was (the dead states' empty cam_cb) until the revival,
            // then at the platform's end point (Rebirth: ftCo_Rebirth_Cam), set up again as the revival starts (Fighter_Spawn),
            // then following. Dropped at once, the camera closed in on the others the moment a foreign fighter was KO'd (the
            // playtests' "camera focuses on the native fighter"). Its state (matchcam_tick's c->state): -1 off, 0 following,
            // 1 kept, 2 reviving; coming back on from off or kept is its Fighter_Spawn (box_follow alone never reactivates it).
            s32 was = prev_state ? prev_state[s] : -1;
            const s32 phase = generic_box(w, e, f);
            if (phase == GEN_PLAY) {
                f->box = MCAM_BOX_FOLLOW;
                f->spawn = first || was < 0 || was == 1;
            } else if (phase == GEN_REVIVE) {
                f->box = MCAM_BOX_AT;
                f->pos = generic_revival_point(w, f->pos);
                f->spawn = first || was != 2;
            } else {
                f->box = was >= 0 && !first ? MCAM_BOX_KEEP : MCAM_BOX_OFF;   // (a KO'd fighter never framed: off)
                f->spawn = false;
            }
            continue;
        }
        if (e->kind != SM_KIND_FIGHTER || !melee_camera_box(w, e, f->data)) continue;
        f->box = box_mode(w, e);
        f->facing = (f32)e->posture.facing;
        f->scale = 1.0F;   // Fighter.x34_scale.y: the player's model scale, 1 outside special modes
        f->pos = (Vec2){ e->posture.pos.x, e->posture.pos.y };
        Vec2 target;
        if (f->box == MCAM_BOX_AT && melee_rebirth_target(e, &target)) f->pos = target;
        // Fighter_Spawn: at the match's start and when a revival starts (ftCo_800D4FF4); a form taking
        // the player over sets its box up too (ftCommon_8007EFC8: ftCamera_80076064)
        (void)port;
        s32 was = prev_state ? prev_state[s] : -1;
        f->spawn = first || was < 0 || (e->sm.id == MS_REBIRTH && was != MS_REBIRTH);
    }
    // the stage's subjects after the fighters' (Poke Floats' balloons, +-30 around each; an inactive
    // one keeps its subject, Camera_8002928C skips it)
    Vec2 pos[MCAM_MAX_SUBJECTS - MCAM_FIGHTER_SUBJECTS];
    bool on[MCAM_MAX_SUBJECTS - MCAM_FIGHTER_SUBJECTS];
    s32 ns = n > MCAM_FIGHTER_SUBJECTS ? melee_ground_cam_subjects(w, pos, on, n - MCAM_FIGHTER_SUBJECTS) : 0;
    for (s32 i = 0; i < ns; i++) {
        MeleeCamFighter *f = &out[MCAM_FIGHTER_SUBJECTS + i];
        f->box = MCAM_BOX_FIXED;
        f->pos = pos[i];
        f->data[0] = -30.0F, f->data[1] = 30.0F, f->data[2] = 30.0F, f->data[3] = -30.0F;
        f->data[4] = on[i] ? 1.0F : 0.0F;
        f->spawn = first;
    }
    return n;
}

// The Subspace enemies (the Subspace Army's waves, the Tabuu fight, the debug --pve-enemy; research/brawl/subspace.md §30) as subjects of Brawl's and Ultimate's
// cameras, after the fighters' (sub[0 .. nf), the players' subjects). Presentation only, a rule of ours (the game's own levels frame by their camera ranges, not read):
//   - a living enemy (brawl_enemy_view: not defeated, not a weapon, not a copy still inside its maker) that is not a boss (the boss has its own subject) and is inside
//     the blast zone;
//   - near a player: its middle within MCAM_ENEMY_REACH_X across and MCAM_ENEMY_REACH_Y up or down of a fighter subject's middle; one already framed stays until it
//     is MCAM_ENEMY_KEEP further out (so one walking at the edge of the reach doesn't pull the camera in and out);
//   - at most MCAM_ENEMY_MAX, the nearest to a player first.
// So the enemies the players fight are in the picture and a far-away idle one (a wave's spawn across the stage, a flier off at the top) doesn't zoom the camera
// out to the whole stage. Its box: its posed hurt parts' (Tabuu-like enemies, brawl_enemy_extent), else the hittable piece's size around its place (9 across, 16 up).
// `k`: the stage's units per Brawl unit (1 on a Brawl stage).
#define MCAM_ENEMY_REACH_X 70.0F
#define MCAM_ENEMY_REACH_Y 60.0F
#define MCAM_ENEMY_KEEP 25.0F
#define MCAM_ENEMY_MAX 4
#define MCAM_FOREIGN_ID 0x40u   // subject ids: 64 + the other game's fighter slot (0..15), its KO 0x100 + slot
#define MCAM_BOSS_ID 0x60u      // the Subspace boss's subject
#define MCAM_ENEMY_ID 0x80u     // 128 + the enemy's entity index (0..63)
static s32 enemy_subjects(MatchCam *c, const World *w, BrawlCamSubject *sub, s32 n, s32 nf, f32 k)
{
    struct { s32 i; f32 d; BrawlCamSubject s; } pick[MCAM_ENEMY_MAX + 1];
    s32 np = 0;
    u64 framed = 0;
    const Stage *st = world_stage(w);
    for (s32 i = 0; i < w->nentities && nf > 0; i++) {
        const Entity *e = &w->entities[i];
        s32 bk, bs;
        f32 bf;
        Vec3 bp;
        bool br;
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_BRAWL || !brawl_enemy_view(w, e, &bk, &bs, &bf, &bp, &br) || brawl_enemy_is_boss(bk)) continue;
        BrawlCamSubject s;
        s.id = MCAM_ENEMY_ID + (u32)i;
        Vec2 lo, hi;
        if (brawl_enemy_extent(e, &lo, &hi)) {
            s.pos = (Vec2){ 0.5F * (lo.x + hi.x) * k, 0.5F * (lo.y + hi.y) * k };
            s.right = (0.5F * (hi.x - lo.x) + 4.0F) * k, s.top = (0.5F * (hi.y - lo.y) + 4.0F) * k;
        } else {
            s.pos = (Vec2){ bp.x * k, (bp.y + 8.0F) * k };
            s.right = 9.0F * k, s.top = 8.0F * k;
        }
        s.left = -s.right, s.bottom = -s.top;
        if (st && (s.pos.x < st->blast.left || s.pos.x > st->blast.right || s.pos.y < st->blast.bottom || s.pos.y > st->blast.top)) continue;
        const bool was = i < 64 && ((c->enemy_in >> i) & 1u);
        const f32 rx = (MCAM_ENEMY_REACH_X + (was ? MCAM_ENEMY_KEEP : 0.0F)) * k, ry = (MCAM_ENEMY_REACH_Y + (was ? MCAM_ENEMY_KEEP : 0.0F)) * k;
        f32 best = -1.0F;
        for (s32 j = 0; j < nf; j++) {
            const f32 dx = fabsf(s.pos.x - sub[j].pos.x), dy = fabsf(s.pos.y - sub[j].pos.y);
            if (dx <= rx && dy <= ry && (best < 0.0F || dx + dy < best)) best = dx + dy;
        }
        if (best < 0.0F) continue;
        s32 at = np;   // (kept nearest first: insert, drop the farthest past the cap)
        while (at > 0 && pick[at - 1].d > best) at--;
        if (at >= MCAM_ENEMY_MAX) continue;
        memmove(&pick[at + 1], &pick[at], sizeof pick[0] * (size_t)(np - at));
        pick[at].i = i, pick[at].d = best, pick[at].s = s;
        if (np < MCAM_ENEMY_MAX) np++;
    }
    for (s32 q = 0; q < np && n < BCAM_MAX_SUBJECTS; q++) {
        sub[n++] = pick[q].s;
        if (pick[q].i < 64) framed |= 1ull << pick[q].i;
    }
    c->enemy_in = framed;
    return n;
}

void matchcam_reset(MatchCam *c)
{
    char keep[sizeof c->ult_stage], keep4[sizeof c->sm4_stage];
    memcpy(keep, c->ult_stage, sizeof keep);
    memcpy(keep4, c->sm4_stage, sizeof keep4);
    memset(c, 0, sizeof *c);
    memcpy(c->ult_stage, keep, sizeof keep);
    memcpy(c->sm4_stage, keep4, sizeof keep4);
    for (int i = 0; i < MCAM_MAX_SUBJECTS; i++) c->state[i] = -1;
}

// The other games' fighters on a Brawl, Smash 4 or Ultimate stage (the home game's feed has its own only): a generic subject each (ids
// 0x40 + slot, past the home ones' 0..31), and through a KO the foreign KO subject (brawl_cam.c, ultcam.c, sm4cam.c:
// claims brawl.camera.ko-subject, ult.camera.ko-subject, sm4sh.camera.ko-subject): held where the fighter was lost until its revival, then easing 0.094 of the way
// a tick to the revival point (ids 0x100 + slot). Without it the camera closed in on the others the moment a foreign fighter was
// KO'd. Presentation only. Returns the new count.
static s32 foreign_subjects(MatchCam *c, const World *w, s32 home, BrawlCamSubject *sub, s32 n)
{
    for (s32 i = 0; i < w->nentities && n < BCAM_MAX_SUBJECTS; i++) {
        const Entity *e = &w->entities[i];
        GenericSubject g;
        if (e->game == home || e->kind != SM_KIND_FIGHTER || e->fighter.port < 0 || e->fighter.port >= SM_MAX_PORTS) continue;
        const s32 slot = e->fighter.port + 8 * (e->fighter.role == SM_BODY_PARTNER ? 1 : 0);
        const s32 phase = generic_subject(w, e, &g);
        BrawlCamSubject *s = &sub[n++];
        const Vec2 pos = { g.pos.x, g.pos.y + g.yoff };
        s->left = -g.half_w, s->right = g.half_w, s->top = g.half_h, s->bottom = -g.half_h;
        MatchCamKo *k = &c->xko[slot];
        if (phase == GEN_PLAY) {
            k->ko = pos, k->rebirth = 0;
            s->id = MCAM_FOREIGN_ID + (u32)slot, s->pos = pos;
        } else {
            if (!k->seen) k->ko = pos;   // (first seen already down)
            if (phase == GEN_REVIVE) {
                if (k->rebirth > 0) {   // (the first revival tick it still holds)
                    Vec2 end = generic_revival_point(w, g.pos);
                    end.y += g.yoff;
                    k->ko.x += (end.x - k->ko.x) * 0.094F;
                    k->ko.y += (end.y - k->ko.y) * 0.094F;
                }
                k->rebirth++;
            }
            s->id = 0x100u + (u32)slot, s->pos = k->ko;
        }
        k->seen = true;
    }
    return n;
}

// Brawl's camera: one step per displayed tick from the World shown (brawl_cam.h), the controller running from
// BRAWL_CAM_START_TICK (before it the entrance cameras, which are not reproduced, so it sits on its target).
static bool brawl_tick(MatchCam *c, const World *w)
{
    BrawlCamStage st;
    if (!brawl_cam_stage(w, &st)) return false;
    if (c->active && (!c->brawl || w->tick + 600u < c->tick)) matchcam_reset(c);   // another match, or a rewind past its start
    if (c->active && w->tick == c->tick) return true;
    bool first = !c->active;
    if (first) {
        brawl_cam_reset(&c->bcam);
        brawl_cam_feed_reset(&c->bfeed);
    }
    BrawlCamSubject sub[BCAM_MAX_SUBJECTS];
    s32 n = brawl_cam_subjects(w, &c->bfeed, sub, BCAM_MAX_SUBJECTS);
    // another game's fighters (a mixed match): brawl_cam_subjects feeds Brawl's own only
    n = foreign_subjects(c, w, SM_GAME_BRAWL, sub, n);
    const s32 nf = n;   // (the fighters' subjects)
    // a Subspace boss (Tabuu): a subject over his body: his posed hurt parts' box (brawl_enemy_extent), else about 55 units from his feet (his arena's own camera
    // range, cameraRangeSet, is not read; research/brawl/tabuu.md). Presentation only
    for (s32 i = 0; i < w->nentities && n < BCAM_MAX_SUBJECTS; i++) {
        const Entity *e = &w->entities[i];
        s32 bk, bs;
        f32 bf;
        Vec3 bp;
        bool br;
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_BRAWL || !brawl_enemy_view(w, e, &bk, &bs, &bf, &bp, &br) || !brawl_enemy_is_boss(bk)) continue;
        BrawlCamSubject *s = &sub[n++];
        s->id = MCAM_BOSS_ID;
        s->pos = (Vec2){ bp.x, bp.y + 27.5F };
        s->left = -20.0F, s->right = 20.0F, s->top = 27.5F, s->bottom = -27.5F;
        Vec2 lo, hi;
        if (brawl_enemy_extent(e, &lo, &hi)) {   // (his posed hurt parts' box, 6 units around: the Cannon's raised arms, the Dive's height)
            s->pos = (Vec2){ 0.5F * (lo.x + hi.x), 0.5F * (lo.y + hi.y) };
            s->right = 0.5F * (hi.x - lo.x) + 6.0F, s->left = -s->right;
            s->top = 0.5F * (hi.y - lo.y) + 6.0F, s->bottom = -s->top;
        }
        break;
    }
    n = enemy_subjects(c, w, sub, n, nf, 1.0F);   // (the Subspace enemies near the players, after the boss)
    brawl_cam_step(&c->bcam, &st, sub, n, w->tick < BRAWL_CAM_START_TICK);
    BrawlCamPose pose = brawl_cam_pose(&c->bcam);
    // the match's start (a countdown: the live match): the entrance camera visits the players before the VS camera runs
    // (brawl_camera.h brawl_entry_cam); its overview is where the VS camera sits until then
    if (w->go_tick && w->tick < BRAWL_CAM_START_TICK) {
        BrawlEntryCam ec;
        memset(&ec, 0, sizeof ec);
        const MatchAssets *as = world_assets(w);
        for (s32 port = 0; port < SM_MAX_PORTS && ec.n < BCAM_ENTRY_MAX; port++)
            for (s32 i = 0; i < w->nentities; i++) {
                const Entity *e = &w->entities[i];
                if (e->kind != SM_KIND_FIGHTER || e->fighter.port != port || e->fighter.role != SM_BODY_LEADER) continue;
                f32 k = as && e->game != SM_GAME_BRAWL ? sm_units_to_stage(as, e->game, w->rules.xg_size) : 1.0F;
                ec.point[ec.n][0] = e->posture.pos.x * k, ec.point[ec.n][1] = e->posture.pos.y * k, ec.point[ec.n][2] = 0.0F;
                ec.n++;
                break;
            }
        if (ec.n > 0) {
            ec.overview = pose;
            ec.fovy_deg = pose.fovy_deg;
            ec.seed = w->rules.seed;
            pose = brawl_entry_cam(&ec, (s32)w->tick);
        }
    }
    c->bprev = first ? pose : c->bnow;
    c->bnow = pose;
    c->brawl = true;
    c->tick = w->tick;
    c->active = true;
    return true;
}

void matchcam_ult_stage(MatchCam *c, const char *stage_id)
{
    snprintf(c->ult_stage, sizeof c->ult_stage, "%s", stage_id ? stage_id : "");
}

void matchcam_sm4sh_stage(MatchCam *c, const char *folder)
{
    snprintf(c->sm4_stage, sizeof c->sm4_stage, "%s", folder ? folder : "");
}

// Ultimate's and Smash 4's cameras: Brawl's controller with the stage's own parameters (ultcam.h: the .stprm; sm4cam.h: the
// _stprm.bin), one step per displayed tick from the World shown, from the match's first tick; the entrance camera (entrycam.h: the
// players' shots, then back) runs over it, so its return lands on it.
static bool host_tick(MatchCam *c, const World *w)
{
    const MatchAssets *as = world_assets(w);
    const s32 game = as ? (s32)as->stage_game : SM_GAME_NONE;
    if (game != SM_GAME_ULTIMATE && game != SM_GAME_SM4SH) return false;
    const bool ult = game == SM_GAME_ULTIMATE;
    if (c->active && (!(ult ? c->ult : c->sm4) || w->tick + 600u < c->tick)) matchcam_reset(c);   // another match, or a rewind past its start
    BrawlCamStage st;
    if (ult) {
        if (strcmp(c->ult_params_of, c->ult_stage) || !c->active) {
            ult_cam_stage_params(c->ult_stage, &c->uparams);
            snprintf(c->ult_params_of, sizeof c->ult_params_of, "%s", c->ult_stage);
        }
        if (!ult_cam_stage(w, &c->uparams, &st)) return false;
    } else {
        if (strcmp(c->sm4_params_of, c->sm4_stage) || !c->active) {
            sm4_cam_stage_params(c->sm4_stage, &c->sparams);
            snprintf(c->sm4_params_of, sizeof c->sm4_params_of, "%s", c->sm4_stage);
        }
        if (!sm4_cam_stage(w, &c->sparams, &st)) return false;
    }
    if (c->active && w->tick == c->tick) return true;
    bool first = !c->active;
    if (first) {
        brawl_cam_reset(&c->bcam);
        ult_cam_feed_reset(&c->ufeed);
        sm4_cam_feed_reset(&c->sfeed);
    }
    BrawlCamSubject sub[BCAM_MAX_SUBJECTS];
    s32 n = ult ? ult_cam_subjects(w, &c->ufeed, sub, BCAM_MAX_SUBJECTS) : sm4_cam_subjects(w, &c->sfeed, sub, BCAM_MAX_SUBJECTS);
    // another game's fighters (a mixed match)
    n = foreign_subjects(c, w, game, sub, n);
    n = enemy_subjects(c, w, sub, n, n, sm_units_to_stage(as, SM_GAME_BRAWL, w->rules.xg_size));   // (the debug enemies on this stage)
    brawl_cam_step(&c->bcam, &st, sub, n, false);
    BrawlCamPose pose = brawl_cam_pose(&c->bcam);
    // the entrance camera: its box (the debug framing's units: the stage's times its game's scale) over this camera's view,
    // turned back into a pose with this camera's direction
    f32 sc = sm_game_scale(as, game, w->rules.xg_size), th = tanf(0.5F * 0.017453292F * pose.fovy_deg);
    f32 dz = pose.eye.z - pose.at.z;
    if (sc > 0.0F && th > 0.0F && dz > 1.0F) {
        Vec2 bc = { pose.at.x * sc, pose.at.y * sc }, bh = { dz * th * sc * (16.0F / 9.0F), dz * th * sc }, ec, eh;
        if (entrycam_box(w, (f32)w->tick, bc, bh, &ec, &eh)) {
            f32 d = eh.y / sc / th, k = d / dz;
            Vec3 at = { ec.x / sc, ec.y / sc, pose.at.z };
            pose.eye = (Vec3){ at.x + (pose.eye.x - pose.at.x) * k, at.y + (pose.eye.y - pose.at.y) * k, at.z + dz * k };
            pose.at = at;
        }
    }
    c->bprev = first ? pose : c->bnow;
    c->bnow = pose;
    c->ult = ult;
    c->sm4 = !ult;
    c->tick = w->tick;
    c->active = true;
    return true;
}

bool matchcam_tick(MatchCam *c, const World *w)
{
    MeleeCamStage st;
    if (w && brawl_tick(c, w)) return true;
    if (w && host_tick(c, w)) return true;
    if (!w || !matchcam_stage(w, &st)) {
        if (c->active) matchcam_reset(c);
        return false;
    }
    // Another match (or a rewind past its start): start over.
    if (c->active && (memcmp(&st, &c->stage, sizeof st) || w->tick + 600u < c->tick)) matchcam_reset(c);
    if (c->active && w->tick == c->tick) return true;
    bool first = !c->active;
    MeleeCamFighter f[MCAM_MAX_SUBJECTS];
    s32 n = matchcam_fighters(w, c->state, first, f, MCAM_MAX_SUBJECTS);
    if (first) mcam_init(&c->cam);
    c->prev = c->cam.t;
    mcam_step(&c->cam, &st, f, n);
    if (first) c->prev = c->cam.t;
    for (s32 i = 0; i < MCAM_MAX_SUBJECTS; i++) c->state[i] = -1;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        s32 s = subject_of(w, e);
        if (e->kind == SM_KIND_FIGHTER && s >= 0 && s < n)
            c->state[s] = e->game == SM_GAME_MELEE ? e->sm.id : f[s].box == MCAM_BOX_OFF ? -1 : f[s].box == MCAM_BOX_KEEP ? 1 : f[s].box == MCAM_BOX_AT ? 2 : 0;
    }
    c->stage = st;
    c->tick = w->tick;
    c->active = true;
    return true;
}

static Vec3 lerp3(Vec3 a, Vec3 b, f32 t) { return (Vec3){ a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t }; }

void matchcam_view(const MatchCam *c, f32 alpha, Vec3 *eye, Vec3 *interest, f32 *fov_deg)
{
    if (c->brawl || c->ult || c->sm4) {
        *eye = lerp3(c->bprev.eye, c->bnow.eye, alpha);
        *interest = lerp3(c->bprev.at, c->bnow.at, alpha);
        *fov_deg = c->bprev.fovy_deg + (c->bnow.fovy_deg - c->bprev.fovy_deg) * alpha;
        return;
    }
    const MeleeCamXform *a = &c->prev, *b = &c->cam.t;
    *eye = lerp3(a->eye, b->eye, alpha);
    *interest = lerp3(a->interest, b->interest, alpha);
    *fov_deg = a->fov + (b->fov - a->fov) * alpha;
}
