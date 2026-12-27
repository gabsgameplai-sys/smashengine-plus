// env_trace.c — oracle-fed test of the core environment resolver against an SSB64 trace
// (ARCHITECTURE §5.1). Physics comes from the real game; only collision is ours.
//
//   ssb64_env_trace <trace.jsonl> [--rom <z64>] [--stage <gkind>] [-v] [--dump]
//
// For every fighter and tick k -> k+1 of the trace:
//   1. start from tick k's traced position (Posture.pos_prev);
//   2. add tick k+1's traced vel.air, then vel.damage_air (SSB64 integrates
//      pos += vel_air; pos.xy += vel_damage_air before map collision, ftMainProcPhysicsMap);
//   3. run env_ground / env_air with the edge policy / flags of the status whose proc_map ran
//      (decomp src/ft/ftcommon/ftcommonstatus.h);
//   4. compare with tick k+1's traced pos, ground and x.floor_line. A ledge catch is checked
//      by the state alone (CliffCatch sets its own position).
// Ticks whose map proc is out of scope (ledge states, no proc) are skipped and counted.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_sim.h"
#include "ssb64_rom.h"
#include "ssb64_stage.h"
#include "sm_imagepath.h"

// --- a minimal JSON reader (numbers, strings, bools, arrays, objects) ---------------------

typedef enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ } JType;
typedef struct J {
    JType t;
    double num;
    char *str;           // J_STR value
    char *key;           // member name when inside an object
    struct J *kids;      // array elements / object members
    int nkids;
} J;

static const char *jp;

static void jws(void) { while (*jp == ' ' || *jp == '\t' || *jp == '\n' || *jp == '\r') jp++; }

static char *jstring(void)
{
    const char *s = ++jp;
    while (*jp && *jp != '"') jp += (*jp == '\\') ? 2 : 1;
    size_t n = (size_t)(jp - s);
    char *r = malloc(n + 1);
    memcpy(r, s, n);
    r[n] = 0;
    if (*jp) jp++;
    return r;
}

static void jparse(J *j)
{
    jws();
    memset(j, 0, sizeof *j);
    if (*jp == '{' || *jp == '[') {
        int obj = *jp == '{';
        char close = obj ? '}' : ']';
        j->t = obj ? J_OBJ : J_ARR;
        jp++;
        int cap = 0;
        for (;;) {
            jws();
            if (*jp == close) { jp++; break; }
            if (*jp == ',') { jp++; continue; }
            if (j->nkids == cap) { cap = cap ? cap * 2 : 8; j->kids = realloc(j->kids, sizeof(J) * (size_t)cap); }
            char *key = NULL;
            if (obj) {
                key = jstring();
                jws();
                if (*jp == ':') jp++;
            }
            jparse(&j->kids[j->nkids]);
            j->kids[j->nkids++].key = key;
        }
    } else if (*jp == '"') {
        j->t = J_STR;
        j->str = jstring();
    } else if (!strncmp(jp, "true", 4)) { j->t = J_BOOL; j->num = 1; jp += 4; }
    else if (!strncmp(jp, "false", 5)) { j->t = J_BOOL; jp += 5; }
    else if (!strncmp(jp, "null", 4)) { jp += 4; }
    else { j->t = J_NUM; char *end; j->num = strtod(jp, &end); jp = end; }
}

static void jfree(J *j)
{
    for (int i = 0; i < j->nkids; i++) { jfree(&j->kids[i]); free(j->kids[i].key); }
    free(j->kids);
    free(j->str);
}

static const J *jget(const J *j, const char *key)
{
    if (!j || j->t != J_OBJ) return NULL;
    for (int i = 0; i < j->nkids; i++)
        if (!strcmp(j->kids[i].key, key)) return &j->kids[i];
    return NULL;
}
static double jnum(const J *j, const char *key, double def) { const J *v = jget(j, key); return v ? v->num : def; }
static double jidx(const J *j, int i) { return (j && i < j->nkids) ? j->kids[i].num : 0.0; }

// --- trace records ----------------------------------------------------------------------------

typedef struct Ft {
    bool present;
    int chr, state, state_frame, facing, floor_line, hitlag;
    bool ground;
    float anim_frame;
    float pos[3], vel_air[3], dmg_air[3];
    int stick[2];
    float ecb_top, ecb_bottom, ecb_left, ecb_right, ecb_center;
} Ft;

typedef struct Rec { long tick; Ft f[4]; } Rec;

static void read_ft(const J *o, Ft *f)
{
    const J *v;
    f->present = true;
    f->chr = (int)jnum(o, "char", -1);
    f->state = (int)jnum(o, "state", -1);
    f->state_frame = (int)jnum(o, "state_frame", 0);
    f->facing = (int)jnum(o, "facing", 1);
    f->hitlag = (int)jnum(o, "hitlag", 0);
    f->anim_frame = (float)jnum(o, "anim_frame", 0);
    f->ground = jnum(o, "ground", 0) != 0;
    v = jget(o, "pos");
    for (int i = 0; i < 3; i++) f->pos[i] = (float)jidx(v, i);
    const J *vel = jget(o, "vel");
    v = jget(vel, "air");
    for (int i = 0; i < 3; i++) f->vel_air[i] = (float)jidx(v, i);
    v = jget(vel, "damage_air");
    for (int i = 0; i < 3; i++) f->dmg_air[i] = (float)jidx(v, i);
    v = jget(o, "stick");
    f->stick[0] = (int)jidx(v, 0);
    f->stick[1] = (int)jidx(v, 1);
    const J *ecb = jget(o, "ecb");
    f->ecb_top = (float)jnum(ecb, "top", 0);
    f->ecb_bottom = (float)jnum(ecb, "bottom", 0);
    f->ecb_left = (float)jnum(ecb, "left", 0);
    f->ecb_right = (float)jnum(ecb, "right", 0);
    const J *x = jget(o, "x");
    f->ecb_center = (float)jnum(x, "ecb_center", 0);
    f->floor_line = (int)jnum(x, "floor_line", -1);
}

#ifdef _WIN32
// The Windows CRT has no getline.
static long getline(char **line, size_t *cap, FILE *f)
{
    size_t n = 0;
    int c;
    while ((c = fgetc(f)) != EOF) {
        if (n + 2 > *cap) *line = realloc(*line, *cap = *cap ? *cap * 2 : 4096);
        (*line)[n++] = (char)c;
        if (c == '\n') break;
    }
    if (!n) return -1;
    (*line)[n] = 0;
    return (long)n;
}
#endif

static Rec *load_trace(const char *path, int *n)
{
    FILE *fp = fopen(path, "r");
    if (!fp) { perror(path); exit(1); }
    Rec *recs = NULL;
    int cap = 0;
    *n = 0;
    size_t lcap = 0;
    char *line = NULL;
    while (getline(&line, &lcap, fp) > 0) {
        J root;
        jp = line;
        jparse(&root);
        if (*n == cap) { cap = cap ? cap * 2 : 1024; recs = realloc(recs, sizeof(Rec) * (size_t)cap); }
        Rec *r = &recs[(*n)++];
        memset(r, 0, sizeof *r);
        r->tick = (long)jnum(&root, "tick", 0);
        const J *fs = jget(&root, "fighters");
        for (int i = 0; fs && i < fs->nkids; i++) {
            int port = (int)jnum(&fs->kids[i], "port", -1);
            if (port >= 0 && port < 4) read_ft(&fs->kids[i], &r->f[port]);
        }
        jfree(&root);
    }
    free(line);
    fclose(fp);
    return recs;
}

// --- SSB64 status -> collision call -----------------------------------------------------------

// Common status ids (decomp src/ft/ftdef.h FTCommonStatus).
enum {
    ST_WAIT = 10, ST_WALKSLOW, ST_WALKMIDDLE, ST_WALKFAST, ST_WALKEND, ST_DASH, ST_RUN, ST_RUNBRAKE,
    ST_TURN, ST_TURNRUN, ST_KNEEBEND, ST_GUARDKNEEBEND, ST_JUMPF, ST_JUMPB, ST_JUMPAERIALF,
    ST_JUMPAERIALB, ST_FALL, ST_FALLAERIAL, ST_SQUAT, ST_SQUATWAIT, ST_SQUATRV, ST_LANDINGLIGHT,
    ST_LANDINGHEAVY, ST_PASS, ST_GUARDPASS, ST_OTTOTTOWAIT, ST_OTTOTTO,
    ST_FALLSPECIAL = 58, ST_LANDINGFALLSPECIAL = 59, ST_STOPCEIL = 66,
    ST_CLIFFCATCH = 84, ST_CLIFFCLIMBQUICK2 = 88, ST_CLIFFCLIMBSLOW2 = 91,
};

static const char *state_name(int s)
{
    static const char *names[] = { "Wait", "WalkSlow", "WalkMiddle", "WalkFast", "WalkEnd", "Dash", "Run",
                                   "RunBrake", "Turn", "TurnRun", "KneeBend", "GuardKneeBend", "JumpF", "JumpB",
                                   "JumpAerialF", "JumpAerialB", "Fall", "FallAerial", "Squat", "SquatWait",
                                   "SquatRv", "LandingLight", "LandingHeavy", "Pass", "GuardPass",
                                   "OttottoWait", "Ottotto" };
    if (s >= ST_WAIT && s <= ST_OTTOTTO) return names[s - ST_WAIT];
    if (s == ST_CLIFFCATCH) return "CliffCatch";
    if (s == ST_FALLSPECIAL) return "FallSpecial";
    return "?";
}

// Per-character data the test needs (decomp src/relocData/*Main.c FTAttributes); by FTKind.
static float dash_to_run(int chr) { return chr == 1 ? 12.0F : 14.0F; }            // Fox 12, Mario 14
static Vec2 cliffcatch(int chr) { return chr == 1 ? (Vec2){ 400, 400 } : (Vec2){ 400, 360 }; }

typedef enum { CALL_NONE, CALL_GROUND, CALL_AIR } CallKind;
typedef struct Call { CallKind kind; EdgePolicy edge; u32 air; } Call;

// The collision call a status's proc_map makes. `ground` is the fighter's ga when it runs
// (for procs that branch on it).
static Call status_call(int s, bool ground, float anim_frame, int chr)
{
    Call c = { CALL_NONE, SM_EDGE_RUN_OFF, 0 };
    switch (s) {
    // mpCommonProcFighterOnCliffEdge
    case ST_WAIT: case ST_WALKSLOW: case ST_WALKMIDDLE: case ST_WALKFAST: case ST_RUNBRAKE:
    case ST_LANDINGLIGHT: case ST_LANDINGHEAVY: case ST_LANDINGFALLSPECIAL:
        c.kind = CALL_GROUND; c.edge = SM_EDGE_TEETER; break;
    // ftCommonDashProcMap: teeter once the dash may become a run
    case ST_DASH:
        c.kind = CALL_GROUND; c.edge = anim_frame >= dash_to_run(chr) ? SM_EDGE_TEETER : SM_EDGE_RUN_OFF; break;
    // mpCommonSetFighterFallOnGroundBreak, ftCommonOttottoProcMap (mpCommonCheckFighterOnFloor)
    case ST_RUN: case ST_TURN: case ST_TURNRUN: case ST_KNEEBEND: case ST_GUARDKNEEBEND:
    case ST_SQUAT: case ST_SQUATWAIT: case ST_SQUATRV: case ST_OTTOTTOWAIT: case ST_OTTOTTO:
    case 67: case 68: case 69: case 70: case 71: case 72: case 81: case 82: case 83:
        c.kind = CALL_GROUND; c.edge = SM_EDGE_RUN_OFF; break;
    // mpCommonSetFighterFallOnEdgeBreak
    case 62: case 64: case 73: case 74: case 75: case 76: case 77: case 78: case 79: case 80:
        c.kind = CALL_GROUND; c.edge = SM_EDGE_STOP; break;
    // mpCommonProcFighterCliffFloorCeil
    case ST_JUMPF: case ST_JUMPB: case ST_JUMPAERIALF: case ST_JUMPAERIALB: case ST_FALL: case ST_FALLAERIAL:
    case ST_PASS: case ST_GUARDPASS: case ST_STOPCEIL:
        c.kind = CALL_AIR; c.air = SM_AIR_ALLOW_CLIFF | SM_AIR_CEIL_HEAVY; break;
    // ftCommonFallSpecialProcMap (mpCommonCheckFighterPassCliff)
    case ST_FALLSPECIAL:
        c.kind = CALL_AIR; c.air = SM_AIR_ALLOW_CLIFF; break;
    // ftCommonCliffClimbCommon2ProcMap
    case ST_CLIFFCLIMBQUICK2: case ST_CLIFFCLIMBSLOW2:
        c.kind = ground ? CALL_GROUND : CALL_AIR; c.edge = SM_EDGE_RUN_OFF; c.air = 0; break;
    default: break;
    }
    return c;
}

// Did the map proc (not the state's own update/interrupt) cause the k -> k+1 state change?
// Then the proc that ran is tick k's state's.
static bool map_transition(const Ft *a, const Ft *b)
{
    if (a->state == b->state) return false;
    switch (b->state) {
    case ST_FALL: case ST_FALLAERIAL: return a->ground;
    case ST_OTTOTTO: case ST_CLIFFCATCH: case ST_STOPCEIL: return true;
    case ST_LANDINGLIGHT: case ST_LANDINGHEAVY: case ST_LANDINGFALLSPECIAL: case ST_WAIT: return !a->ground;
    default: return false;
    }
}

// --- the walk ---------------------------------------------------------------------------------

static void dump_stage(const Stage *st)
{
    static const char *kinds[] = { "floor", "ceil", "rwall", "lwall" };
    printf("stage %s: %d lines, %d verts, %d points\n", st->game, st->nlines, st->nverts, st->npoints);
    for (s32 l = 0; l < st->nlines; l++) {
        const StageLine *ln = &st->lines[l];
        printf("  line %2d %-5s obj %d prev %2d next %2d :", l, kinds[ln->kind], ln->object, ln->prev, ln->next);
        for (s32 i = 0; i < ln->nverts; i++) {
            const StageVertex *v = &st->verts[ln->v0 + i];
            printf(" (%g,%g %04x)", v->pos.x, v->pos.y, v->game_flags);
        }
        printf("\n");
    }
    for (s32 i = 0; i < st->npoints; i++)
        printf("  point kind %d index %d game_kind 0x%x at (%g,%g)\n", st->points[i].kind, st->points[i].index,
               st->points[i].game_kind, st->points[i].pos.x, st->points[i].pos.y);
    printf("  blast L%g R%g T%g B%g  camera L%g R%g T%g B%g  bounds L%g R%g T%g B%g\n", st->blast.left,
           st->blast.right, st->blast.top, st->blast.bottom, st->camera.left, st->camera.right, st->camera.top,
           st->camera.bottom, st->bounds.left, st->bounds.right, st->bounds.top, st->bounds.bottom);
}

int main(int argc, char **argv)
{
    const char *trace = NULL, *rom = SM_IMAGE_SSB64();
    int gkind = SSB64_GR_PUPUPU, verbose = 0, dump = 0;
    float eps = 0.01F;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--rom") && i + 1 < argc) rom = argv[++i];
        else if (!strcmp(argv[i], "--stage") && i + 1 < argc) gkind = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--eps") && i + 1 < argc) eps = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "-v")) verbose = 1;
        else if (!strcmp(argv[i], "--dump")) dump = 1;
        else trace = argv[i];
    }
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) { fprintf(stderr, "%s\n", err); return 1; }
    static Stage st;
    if (ssb64_stage_load(&st, gkind, err, sizeof err)) { fprintf(stderr, "%s\n", err); return 1; }
    if (dump) dump_stage(&st);
    if (!trace) return 0;

    int n;
    Rec *recs = load_trace(trace, &n);
    // The resolver alone: a match with the stage and a module that only has the env rules.
    static GameModule gm;
    gm.name = "ssb64";
    gm.id = SM_GAME_SSB64;
    gm.env = ssb64_env_rules;
    static MatchAssets assets;
    match_assets_init(&assets);
    match_assets_add_game(&assets, &gm);
    match_assets_set_stage(&assets, SM_GAME_SSB64, &st);   // the assets own the stage now
    static Sim sim;
    sim_init(&sim, &assets, 0, 1);
    World *wp = &sim.world;

    int total = 0, pass = 0, skipped = 0, ledges = 0, ledge_ok = 0;
    // Resolver paths exercised by passing ticks.
    enum { C_LAND, C_LAND_PASS, C_TEETER, C_RUNOFF, C_STOP, C_WALL, C_CEIL, C_DROP, C_SUBSTEP, C_N };
    static const char *cov_names[C_N] = { "landings", "platform landings", "teeters", "run-offs", "edge stops",
                                          "wall contacts", "ceiling contacts", "drop-through ticks", "sub-stepped moves" };
    int cov[C_N] = { 0 };
    int ignore_line[4] = { -1, -1, -1, -1 };
    for (int k = 0; k + 1 < n; k++) {
        for (int port = 0; port < 4; port++) {
            const Ft *a = &recs[k].f[port], *b = &recs[k + 1].f[port];
            if (!a->present || !b->present) continue;
            if (b->state != ST_PASS && b->state != ST_GUARDPASS) ignore_line[port] = -1;
            else if (a->state != b->state) ignore_line[port] = a->floor_line; // ftCommonPassSetStatus
            if (b->hitlag > 0) { skipped++; continue; }

            // Leaving a ledge state: its SetStatus puts the body on the ledge's floor
            // (ftCommonCliffCommon2UpdateCollData) before physics, so tick k's position isn't
            // where this tick's move starts.
            if (a->state >= ST_CLIFFCATCH && a->state <= 99 && b->state != a->state) { skipped++; continue; }
            bool from_map = map_transition(a, b);
            int ps = from_map ? a->state : b->state;
            // ga when the proc runs: a status set this tick (before physics) set it already.
            bool ga = (!from_map && a->state != b->state) ? b->ground : a->ground;
            Call call = status_call(ps, ga, from_map ? a->anim_frame : b->anim_frame, b->chr);
            if (call.kind == CALL_NONE) { skipped++; continue; }
            // Statuses the map proc sets can overwrite the velocity that was just integrated:
            // CliffCatch and Ottotto zero vel_air, StopCeil its y, Fall clamps it to the air
            // maximum (ftCommonCliffCatchSetStatus, ftCommonOttottoSetStatus,
            // ftCommonStopCeilSetStatus, ftCommonFallSetStatus). Use tick k's velocity then: exact
            // for the constant-speed ground states that run off or teeter, an approximation for
            // the airborne ones (a ceiling snap or ledge probe tolerates a tick of gravity).
            const float *vel = b->vel_air;
            if (from_map && (b->state == ST_CLIFFCATCH || b->state == ST_OTTOTTO || b->state == ST_STOPCEIL ||
                             ((b->state == ST_FALL || b->state == ST_FALLAERIAL) && a->ground)))
                vel = a->vel_air;

            wp->nentities = 0;
            Entity *e = world_spawn(wp, SM_KIND_FIGHTER, &gm);
            e->posture.pos_prev = v3(a->pos[0], a->pos[1], a->pos[2]);
            Vec3 p = v3_add(e->posture.pos_prev, v3(vel[0], vel[1], vel[2]));
            p.x += b->dmg_air[0];
            p.y += b->dmg_air[1];
            e->posture.pos = p;
            e->posture.facing = b->facing;
            e->input.stick_x = b->stick[0];
            e->input.stick_y = b->stick[1];
            e->kin.ch[KIN_SELF] = v3(vel[0], vel[1], vel[2]);
            e->situation = ga ? SM_GROUND : SM_AIR;
            Diamond d = { a->ecb_top, a->ecb_bottom, a->ecb_center, a->ecb_left, a->ecb_right };
            e->coll.diamond = e->coll.diamond_prev = d;
            e->coll.floor_line = a->floor_line;
            e->coll.ignore_line = (ps == ST_PASS || ps == ST_GUARDPASS) ? ignore_line[port] : -1;
            e->coll.cliffcatch = cliffcatch(b->chr);

            bool got_ground, cliff = false;
            u32 res = 0;
            if (call.kind == CALL_GROUND) {
                got_ground = env_ground(wp, e, call.edge);
            } else {
                res = env_air(wp, e, call.air);
                got_ground = (res & SM_ENV_LANDED) != 0;
                cliff = (res & SM_ENV_CLIFF) != 0;
            }
            bool want_cliff = b->state == ST_CLIFFCATCH && a->state != ST_CLIFFCATCH;
            total++;
            bool ok;
            char why[160] = "";
            if (want_cliff || cliff) {
                ledges += want_cliff;
                ok = want_cliff && cliff;
                ledge_ok += ok;
                if (!ok) snprintf(why, sizeof why, "ledge: want %d got %d", want_cliff, cliff);
            } else {
                float dx = e->posture.pos.x - b->pos[0], dy = e->posture.pos.y - b->pos[1];
                bool pos_ok = dx < eps && dx > -eps && dy < eps && dy > -eps;
                bool gnd_ok = got_ground == b->ground;
                bool fl_ok = e->coll.floor_line == b->floor_line;
                ok = pos_ok && gnd_ok && fl_ok;
                if (!ok)
                    snprintf(why, sizeof why, "%s%s%s d=(%.4g,%.4g) ground %d/%d floor %d/%d", pos_ok ? "" : "pos ",
                             gnd_ok ? "" : "ground ", fl_ok ? "" : "floor", dx, dy, got_ground, b->ground,
                             e->coll.floor_line, b->floor_line);
            }
            pass += ok;
            if (ok) {
                u32 m = e->coll.mask_curr, ms = e->coll.mask_stat;
                if (call.kind == CALL_AIR && got_ground) cov[(e->coll.floor_flags & SM_SURF_PASS) ? C_LAND_PASS : C_LAND]++;
                if (ms & SM_COLL_FLOOREDGE) cov[C_TEETER]++;
                if (call.kind == CALL_GROUND && !got_ground) cov[C_RUNOFF]++;
                if (call.kind == CALL_GROUND && call.edge == SM_EDGE_STOP && e->posture.pos.x != p.x) cov[C_STOP]++;
                if (m & (SM_COLL_LWALL | SM_COLL_RWALL)) cov[C_WALL]++;
                if (m & SM_COLL_CEIL) cov[C_CEIL]++;
                if (e->coll.ignore_line >= 0) cov[C_DROP]++;
                if (sm_absf(e->coll.pos_diff.x) > ssb64_env_rules.substep_max || sm_absf(e->coll.pos_diff.y) > ssb64_env_rules.substep_max) cov[C_SUBSTEP]++;
            }
            if (!ok || verbose)
                printf("%s tick %ld p%d %s(%d)%s %s -> %s: got (%.9g, %.9g) want (%.9g, %.9g) %s\n", ok ? "ok  " : "FAIL",
                       recs[k + 1].tick, port, state_name(ps), ps, from_map ? "[map]" : "",
                       call.kind == CALL_GROUND ? "ground" : "air", state_name(b->state), e->posture.pos.x,
                       e->posture.pos.y, b->pos[0], b->pos[1], why);
        }
    }
    printf("env_trace: %d/%d fighter-ticks match (%.2f%%), %d skipped (out-of-scope map procs or hitlag); "
           "ledge catches %d/%d\n", pass, total, total ? 100.0 * pass / total : 0.0, skipped, ledge_ok, ledges);
    printf("coverage:");
    for (int i = 0; i < C_N; i++) printf(" %s %d%s", cov_names[i], cov[i], i + 1 < C_N ? "," : "\n");
    free(recs);
    match_assets_free(&assets);
    ssb64_rom_close();
    return pass == total ? 0 : 1;
}
