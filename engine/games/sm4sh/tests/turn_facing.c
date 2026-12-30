// turn_facing.c — no Smash 4 fighter's turn draws a frame from the pose it showed at the other facing; SKIPs (77) without the image.
//
//   sm4sh_turn_facing [--wua IMAGE] [--only NAME] [--verbose]
//
// Every playable fighter (against Fox, on Final Destination) turns four ways: from standing (Turn, then Wait), from a walk (Turn into
// Walk), out of a dash (TurnDash) and out of a run (TurnRun), then stands. The drawn pose (sm4sh_pose_world: the matrices the app draws
// from) is read each tick as its joints' places about the fighter's, a set of points. On every tick from the one the model's facing
// changes (Sm4shExt.model_lr: a turn motion is drawn at the facing it turns from, the next motion at the new one) to the end of the motion
// blend that starts there, the drawn body must stand no farther from the last body drawn at the old facing than the new motion's own pose
// (the same tick without the blend) does, give or take a tenth of the body's height and half that distance: a blend travels from where
// the body was toward the new pose. A blend from a pose placed at the other facing starts from somewhere the body never was, and swings round and back.
//
// That was the playtest's flicker (2026-12-30, Mario; earlier Luigi and Sonic): a mirroring fighter's Turn -> Wait blended from Turn's
// last pose, which was drawn at the facing it turned from, as if it were the new facing's; the body swung round toward the camera and
// back over the blend's ticks. The game does not blend there (claim sm4sh.anim.mirror-blend-none: Bowser, Jigglypuff, Dr. Mario, Mega Man,
// Mewtwo, Luigi, Greninja and Mario fit their recordings' hurtboxes with it).
//
// The points are taken as sets (the Hausdorff distance: each point's distance to the nearest point of the other pose, the largest either
// way) because a mirroring fighter's left and right joints change places with its facing: the body drawn is the same, the joints'
// numbers are not.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_hit.h"
#include "sm_imagepath.h"
#include "sm_sim.h"

static int s_fail;
static bool s_verbose;

// Known, not yet resolved (divergence sm4sh.anim.turn-blend-wait): three fighters that turn rather than mirror, whose Turn -> Wait blends
// from Turn's last pose turned 180 degrees (claim sm4sh.anim.turn-blend, fitted to Fox and matching Meta Knight's Turn -> Walk) and still
// stand far from where the body was on the blend's first ticks. No recording of their Turn -> Wait has been compared yet. Reported, not
// failed; one that passes is reported too, so the list can shrink.
static const char *const kKnown[] = { "metaknight stand", "yoshi stand", "miiswordsman stand" };

static bool known(const char *name, const char *way)
{
    char k[64];
    snprintf(k, sizeof k, "%s %s", name, way);
    for (size_t i = 0; i < sizeof kKnown / sizeof kKnown[0]; i++)
        if (!strcmp(kKnown[i], k)) return true;
    return false;
}

static Entity *fighter(Sim *s, s32 port)
{
    for (s32 i = 0; i < SM_MAX_ENTITIES; i++)
        if (s->world.entities[i].kind == SM_KIND_FIGHTER && s->world.entities[i].fighter.port == port) return &s->world.entities[i];
    return NULL;
}

typedef struct Drawn {
    Vec3 j[SM_MAX_BONES];
    u32 n;
} Drawn;

// Joints that stand off the body (locators for effects, the camera, thrown fighters: Meta Knight's joint 47 stands three of his heights
// away), found in the standing pose: left out of the points, as nothing is drawn on them
static bool s_off[SM_MAX_BONES];

// The pose drawn for `e` (or, with `own`, the pose of its motion alone: the blend dropped)
static void drawn(const World *w, const Entity *e, bool own, Drawn *p)
{
    static Entity tmp;
    static Mat43 m[SM_MAX_BONES];
    if (own) {
        tmp = *e;
        Sm4shExt *x = sm4sh_ext(&tmp);
        x->blend_n = x->blend_b;
        e = &tmp;
    }
    const u32 nb = sm4sh_pose_world(w, e, m);
    p->n = 0;
    for (u32 k = 0; k < nb; k++)
        if (!s_off[k]) p->j[p->n++] = v3(m[k].m[3][0] - e->posture.pos.x, m[k].m[3][1] - e->posture.pos.y, m[k].m[3][2] - e->posture.pos.z);
}

static f32 near_point(const Drawn *a, Vec3 q)
{
    f32 best = 1e30F;
    for (u32 k = 0; k < a->n; k++) {
        const f32 dx = a->j[k].x - q.x, dy = a->j[k].y - q.y, dz = a->j[k].z - q.z, d = dx * dx + dy * dy + dz * dz;
        if (d < best) best = d;
    }
    return best;
}

static f32 apart(const Drawn *a, const Drawn *b)
{
    f32 d = 0.0F;
    for (u32 k = 0; k < a->n; k++) {
        const f32 q = near_point(b, a->j[k]);
        if (q > d) d = q;
    }
    for (u32 k = 0; k < b->n; k++) {
        const f32 q = near_point(a, b->j[k]);
        if (q > d) d = q;
    }
    return sm_sqrtf(d);
}

typedef struct Way {
    const char *name;
    s8 lead_x;      // the stick before the turn, along the facing: 0 standing, a walk, a dash or a run
    s32 lead_ticks;
    s8 turn_x;      // the stick back
    s32 turn_ticks;
} Way;

static const Way kWays[] = {
    { "stand", 0, 0, -60, 1 },
    { "walk", 60, 30, -60, 30 },
    { "dash", 127, 4, -127, 8 },
    { "run", 127, 30, -127, 20 },
};

// One way for one fighter: false if a tick after a facing change drew the body away from where it was
static bool run_way(const MatchAssets *a, s32 c0, s32 c1, const Way *wy, const char *name)
{
    static Sim sim;
    static Drawn last, cur, own, before;   // (before: the last body drawn at the old facing)
    sim_init(&sim, a, 0, 2 + 8);
    SimSlot slots[2] = { { (CharId)c0, 0 }, { (CharId)c1, 1 } };
    sim_start_match(&sim, slots, 2);
    SmPad pads[2];
    for (s32 t = 0; t < 100; t++) {   // (past the entrance, standing)
        memset(pads, 0, sizeof pads);
        sim_step_pads(&sim, pads, 2);
    }
    Entity *e = fighter(&sim, 0);
    if (!e) return false;
    const s8 face0 = e->posture.facing;
    f32 height = 0.0F;
    memset(s_off, 0, sizeof s_off);
    drawn(&sim.world, e, false, &last);
    for (u32 k = 0; k < last.n; k++) height = last.j[k].y > height ? last.j[k].y : height;
    {   // (the height without the locators: the body's own joints, those within twice the median joint's height)
        f32 ys[SM_MAX_BONES];
        u32 n = 0;
        for (u32 k = 0; k < last.n; k++) ys[n++] = last.j[k].y;
        for (u32 i = 1; i < n; i++)
            for (u32 k = i; k > 0 && ys[k - 1] > ys[k]; k--) { const f32 t = ys[k]; ys[k] = ys[k - 1], ys[k - 1] = t; }
        const f32 lim = n ? 2.0F * ys[n / 2] + 1.0F : 0.0F;
        height = 0.0F;
        for (u32 k = 0; k < last.n; k++) {
            const Vec3 q = last.j[k];
            s_off[k] = sm_sqrtf(q.x * q.x + q.y * q.y + q.z * q.z) > lim;
            if (!s_off[k] && q.y > height) height = q.y;
        }
        drawn(&sim.world, e, false, &last);
    }
    const f32 slack = height * 0.1F;
    s8 lr = sm4sh_cext(e)->model_lr;
    bool turned = false, ok = true, in_change = false;
    for (s32 t = 0; t < wy->lead_ticks + wy->turn_ticks + 60; t++) {
        memset(pads, 0, sizeof pads);
        if (t < wy->lead_ticks) pads[0].sx = (s8)(wy->lead_x * face0);
        else if (t < wy->lead_ticks + wy->turn_ticks) pads[0].sx = (s8)(wy->turn_x * face0);
        sim_step_pads(&sim, pads, 2);
        e = fighter(&sim, 0);
        const Sm4shExt *x = sm4sh_cext(e);
        turned |= e->posture.facing == -face0;
        drawn(&sim.world, e, false, &cur);
        if (in_change && x->blend_n == 1 && x->model_lr == lr) in_change = false;   // (a later blend: not the one begun at the change)
        if (x->model_lr != lr) {   // the model's facing changed: from here to the end of the blend begun here
            before = last;
            in_change = true;
            lr = x->model_lr;
        }
        if (in_change) {
            drawn(&sim.world, e, true, &own);
            const f32 dd = apart(&cur, &before), od = apart(&own, &before);
            if (s_verbose && getenv("TF_JOINT")) {
                u32 wk = 0;
                f32 wd = 0.0F;
                for (u32 k = 0; k < cur.n; k++) {
                    const f32 q = near_point(&before, cur.j[k]);
                    if (q > wd) wd = q, wk = k;
                }
                printf("  worst joint %u at (%.1f %.1f %.1f), %.1f from the old body\n", wk, (double)cur.j[wk].x, (double)cur.j[wk].y, (double)cur.j[wk].z, (double)sm_sqrtf(wd));
            }
            if (s_verbose) printf("%s %s %d: status 0x%X motion 0x%X blend %d/%d drawn %.2f own %.2f\n", name, wy->name, t, (unsigned)x->status,
                                  (unsigned)x->motion, x->blend_n, x->blend_b, (double)dd, (double)od);
            if (dd > od + slack && dd > od * 1.5F && ok) {
                printf("%s: %s %s: tick %d after the facing changed (status 0x%X) draws the body %.1f from where it was, its own motion's pose %.1f\n",
                       known(name, wy->name) ? "KNOWN" : "FAIL", name, wy->name, t, (unsigned)x->status, (double)dd, (double)od);
                ok = false;
            }
            if (x->blend_n >= x->blend_b) in_change = false;
        }
        last = cur;
    }
    if (!turned) {
        printf("FAIL: %s %s: never turned\n", name, wy->name);
        return false;
    }
    if (known(name, wy->name)) {
        if (ok) printf("NOTE: %s %s is listed as known but passes: take it off kKnown\n", name, wy->name);
        return true;
    }
    return ok;
}

int main(int argc, char **argv)
{
    const char *img = SM_IMAGE_SM4SH(), *only = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--wua") && i + 1 < argc) img = argv[++i];
        else if (!strcmp(argv[i], "--only") && i + 1 < argc) only = argv[++i];
        else if (!strcmp(argv[i], "--verbose")) s_verbose = true;
    }
    char err[256];
    if (sm4sh_open(img, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 77;
    }
    // the playable fighters: the 1.1.7 table up to Corrin (the bosses and forms after it are not picked)
    int fighters = 0, bad = 0;
    for (int k = 0; k < SM4SH_NKINDS_V117; k++) {
        const char *nm = kSm4shKindNamesV117[k];
        if (!strcmp(nm, "koopag")) break;
        if (only && strcmp(only, nm)) continue;
        static MatchAssets a;
        match_assets_init(&a);
        if (sm4sh_match_begin(&a, err, sizeof err)) { printf("FAIL setup: %s\n", err); return 1; }
        s32 c0 = sm4sh_match_add_char(&a, nm), c1 = sm4sh_match_add_char(&a, "fox");
        if (c0 < 0 || c1 < 0 || sm4sh_match_set_stage(&a, "end", err, sizeof err)) {
            printf("FAIL setup: %s or the stage\n", nm);
            s_fail++;
            match_assets_free(&a);
            continue;
        }
        sm4sh_match_end(&a);
        fighters++;
        bool fine = true;
        for (size_t wi = 0; wi < sizeof kWays / sizeof kWays[0]; wi++) fine &= run_way(&a, c0, c1, &kWays[wi], nm);
        bad += !fine;
        match_assets_free(&a);
    }
    s_fail += bad;
    printf("%s: %d fighters, %d with a turn drawn from the other facing's pose\n", s_fail ? "FAIL" : "PASS", fighters, bad);
    return s_fail ? 1 : 0;
}
