// ult_stage_dyn.c — Ultimate's moving stage collision (research/ultimate/status_interpreter.md 30a).
//
// An lvd collision flagged dynamic (bit 16) is bound to a model set of the stage by name: the base's
// dynamic string is the set ("dyr_Ashiba_hmdl_set"), with an instance suffix when the set holds several
// platforms ("dyr_RING_lift_set__VillageC__": its bone village_C), and the base's dynamic offset is that
// bone's rest position when the collision's vertices are local to it. The set's own animation
// (stage/<folder>/normal/motion/<set>/<set>_00.nuanmb) moves the bone, one frame a tick, and the
// collision follows it (claim ult.stage.dynamic-collision).
//
// At load time (importer side, once per match, from the dump) the chain of bones above the bound one is
// evaluated at every frame of the animation and the bone's world transform relative to its rest pose is
// stored as a StageObject transform (lin, offset) per frame in the match's data arena, big-endian words.
// At run time ult_stage_step picks the frame from the match tick and writes the object states into
// World.stage: a pure function of the tick, so a rollback or a resim needs nothing more. The arithmetic
// is f32 multiplies and adds (no libm: the quaternions go to matrices directly).
//   world(p) = M(frame) * M(rest)^-1 * (p + off)           (p: the lvd vertex)
// holds for the three kinds of file seen: local vertices with off = the bone's rest position (Smashville,
// Town and City), world vertices with off = 0 on a bone that stays put (Norfair's footholds), and
// Yoshi's Story's cloud whose off differs from its bone's rest position by (0.2, 6.4) (unverified).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_be.h"
#include "sm_data.h"
#include "sm_sim.h"
#include "ult_anim.h"
#include "ult_game.h"
#include "ult_stage.h"

// --- affine 3x4 matrices, column-vector convention -----------------------------------------------------

typedef struct Aff { f32 m[3][4]; } Aff;

static Aff aff_id(void)
{
    Aff a;
    memset(&a, 0, sizeof a);
    a.m[0][0] = a.m[1][1] = a.m[2][2] = 1.0F;
    return a;
}

static Aff aff_mul(const Aff *a, const Aff *b)
{
    Aff o;
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) o.m[r][c] = a->m[r][0] * b->m[0][c] + a->m[r][1] * b->m[1][c] + a->m[r][2] * b->m[2][c];
        o.m[r][3] = a->m[r][0] * b->m[0][3] + a->m[r][1] * b->m[1][3] + a->m[r][2] * b->m[2][3] + a->m[r][3];
    }
    return o;
}

// T * R(q) * S
static Aff aff_trs(const f32 t[3], const f32 q[4], const f32 s[3])
{
    f32 x = q[0], y = q[1], z = q[2], w = q[3];
    f32 n = x * x + y * y + z * z + w * w;
    f32 k = n > 0.0F ? 2.0F / n : 0.0F;
    f32 xx = x * x * k, yy = y * y * k, zz = z * z * k, xy = x * y * k, xz = x * z * k, yz = y * z * k, wx = w * x * k, wy = w * y * k, wz = w * z * k;
    Aff a;
    a.m[0][0] = (1.0F - yy - zz) * s[0], a.m[0][1] = (xy - wz) * s[1], a.m[0][2] = (xz + wy) * s[2], a.m[0][3] = t[0];
    a.m[1][0] = (xy + wz) * s[0], a.m[1][1] = (1.0F - xx - zz) * s[1], a.m[1][2] = (yz - wx) * s[2], a.m[1][3] = t[1];
    a.m[2][0] = (xz - wy) * s[0], a.m[2][1] = (yz + wx) * s[1], a.m[2][2] = (1.0F - xx - yy) * s[2], a.m[2][3] = t[2];
    return a;
}

static bool aff_inv(const Aff *a, Aff *o)
{
    const f32(*m)[4] = a->m;
    f32 c00 = m[1][1] * m[2][2] - m[1][2] * m[2][1], c01 = m[1][2] * m[2][0] - m[1][0] * m[2][2], c02 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
    f32 det = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
    if (det > -1e-12F && det < 1e-12F) return false;
    f32 id = 1.0F / det;
    o->m[0][0] = c00 * id;
    o->m[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * id;
    o->m[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * id;
    o->m[1][0] = c01 * id;
    o->m[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * id;
    o->m[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * id;
    o->m[2][0] = c02 * id;
    o->m[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * id;
    o->m[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * id;
    for (int r = 0; r < 3; r++) o->m[r][3] = -(o->m[r][0] * m[0][3] + o->m[r][1] * m[1][3] + o->m[r][2] * m[2][3]);
    return true;
}

// --- resolving a dynamic name to a bone ------------------------------------------------------------------

static void lower(char *d, size_t n, const char *s)
{
    size_t i = 0;
    for (; s[i] && i + 1 < n; i++) d[i] = (char)(s[i] >= 'A' && s[i] <= 'Z' ? s[i] + 32 : s[i]);
    d[i] = 0;
}

// A bone name reduced for matching an instance token: lower case, without the exporter's "_O_OBJ..." tail and the underscores.
static void norm_bone(char *d, size_t n, const char *s)
{
    char t[96];
    lower(t, sizeof t, s);
    char *cut = strstr(t, "_o_obj");
    if (cut) *cut = 0;
    size_t k = 0;
    for (size_t i = 0; t[i] && k + 1 < n; i++)
        if (t[i] != '_') d[k++] = t[i];
    d[k] = 0;
}

// Sets whose bones the dynamic string names instead of the set (the bone's own name; claim ult.stage.dynamic-collision).
static const struct { const char *folder, *name, *set; } kAlias[] = {
    { "yoshi_cartboard", "crifta", "cloudrift_set" },
    { "kirby_greens", "block", "block_set" },
    // PB-U-STG64 (claim ult.stage.dyn-64melee): Super Happy Tree's three clouds are named by their bone, one set each; Fountain of Dreams'
    // two floating floors share one set (the platform's model; the L / R choice is the vertices' own place)
    { "yoshi_story", "cloudl", "mclouda_set" },
    { "yoshi_story", "cloudr1", "mcloudb_set" },
    { "yoshi_story", "cloudr2", "mcloudc_set" },
    { "kirby_fountain", "float_floorl", "floating_floor_set" },
    { "kirby_fountain", "float_floorr", "floating_floor_set" },
};

// Collisions the stage's code places only while a hazard runs: their lvd places are local to bones that its script moves (no clip does), and a
// fighter placed on them in the game falls through (PB-U-STGBX recordings; claim ult.stage.gimmick-parts-off). They are off at rest: Yoshi's Island's
// two lifts (GimmickPlatform02 / 03, at the centre 2.24 above the floor in the lvd) and Flat Zone X's steps and manhole (GimmickPlatform01 / 02, all
// at the origin in the lvd).
static const struct { const char *folder, *prefix; } kGimmickOff[] = {
    { "yoshi_island", "COL_00_GimmickPlatform02" },
    { "yoshi_island", "COL_00_GimmickPlatform03" },
    { "flatzonex", "COL_00_GimmickPlatform0" },
    // Kalos Pokemon League: a match opens in the big hall (its floor and two side platforms, COL_00_Hall_*); the Fire, Water, Steel and Dragon rooms'
    // collisions are the room changes' (the stage's code swaps them in with the room, which is not run here: claim ult.stage.kalos-rooms-off). On, they
    // stood in the hall: the Steel room's swords (a floor at y 23.92 over x -15.5 .. 15.5, their tips at 45.98), the Water room's platforms at 35,
    // its bowl and its bridges, the Dragon room's ledges at 23 .. 26.75 and the Fire room's platforms at 30 (the 2026-12-23 playtest note).
    { "poke_kalos", "COL_00_Fire_" },
    { "poke_kalos", "COL_00_Water_" },
    { "poke_kalos", "COL_00_Steel_" },
    { "poke_kalos", "COL_00_Dragon_" },
    // Kongo Falls' two log footholds (COL_curve8 / 7 on bones ColAsibaL / R, no set holds them: the stage's code floats them down the river, not run here):
    // at the match's start Mario placed over either falls through it in the game (tests/ultimate/stage_kongofalls_logs.txt; claim ult.stage.kongofalls-logs-off).
    // Left on, they stood at the lvd's rest, (-79, -10.7) and (107, -14.8), with no log drawn there.
    { "dk_waterfall", "COL_curve8" },
    { "dk_waterfall", "COL_curve7" },
};

// Collisions that stand at a fixed place the recordings found, their clips not playing: Boxing Ring's hanging light (COL_00_Light_GimmickPlatform01,
// 46 either side of the middle, local to the dyr_light_set bone box00, whose rest world height is 108.343 + 106.611 - 106.730 = 108.224): a fighter
// reborn at (0, 111.4) stands on it at y 108.234 for 3000 ticks (PB-U-STGBX, tests/ultimate/stage_bx_idle.txt; claim ult.stage.boxing-light). The
// clip (240 frames: the box drops 81 units from frame 60) is some hazard's, not run here.
static const struct { const char *folder, *prefix; f32 x, y; } kFixedAt[] = {
    { "punchoutsb", "COL_00_Light_GimmickPlatform", 0.0F, 108.224F },
};

// The animation's phase: the stage clock's frame at match tick 0 (claims ult.stage.dynamic-phase, ult.stage.sv-phase). The renderer draws the bound sets at
// the same frame (ult_stage_dyn_sets). Every stage's is 0. Town and City's centre platform's height at tick 400 is its frame 400 (the loop's y at 400 is
// 55.04 against the game's 55.0). Smashville's was 67, fitted from one game frame at "tick 400" (the platform's right edge at x -40.5): Mario set over
// the middle every 50 ticks in the game (tests/ultimate/stage_sv_platform.txt, 2026-12-23) lands on the platform when phase 0 has it there and rides it
// at its per-tick speed to within 1e-5, where 67 put the collision 67 frames ahead of the game (the 2026-12-23 playtest's "disjointed" platform: the
// renderer drew it at phase 0, so the model was the game's and the collision was not).
s32 ult_stage_dyn_phase(const char *folder)
{
    (void)folder;
    return 0;
}

static u8 *read_path(UltFs *fs, const char *fmt, const char *folder, const char *set, u32 *n)
{
    char path[256];
    snprintf(path, sizeof path, fmt, folder, set, set);
    return ult_fs_read(fs, path, n);
}

// A dynamic collision with no motion to follow (its set or bone not found, or the bone stays put): when its vertices are local to the bone (their
// centre nearer the origin than half the dynamic offset: Peach's Castle's, Kongo Jungle's, Fountain of Dreams' and Super Happy Tree's all are) it
// sits at the offset; world vertices (offset 0, or the centre already near it) stay where the lvd put them (claim ult.stage.dyn-rest-offset).
static void rest_place(Stage *st, const UltStageDyn *dy, const char *folder, const char *lname)
{
    f32 sx = 0.0F, sy = 0.0F;
    s32 n = 0;
    for (s32 l = 0; l < st->nlines; l++) {
        if (st->lines[l].object != dy->object) continue;
        for (s32 k = 0; k < st->lines[l].nverts; k++) {
            Vec2 p = st->verts[st->lines[l].v0 + k].pos;
            sx += p.x, sy += p.y, n++;
        }
    }
    if (!n || dy->object >= st->nobjects) return;
    f32 cx = sx / (f32)n, cy = sy / (f32)n;
    // Fountain of Dreams' two floating floors are placed by the stage's code (kirby_fountain.stdat: the water jets' heights, funsui_init_a/b_ht 25;
    // claim ult.stage.fountain-rest): at the start the floor's top is at 25.01 (the game's fighters stand at 25.012) and its centre at x -/+48.5
    // (the game's walk-offs fall at -/+64.3 on a floor 31.5 wide). The jets move them at random (funsui_*), which is not modelled.
    if (!strcmp(folder, "kirby_fountain") && (!strcmp(lname, "float_floorl") || !strcmp(lname, "float_floorr"))) {
        st->objects[dy->object].offset = (Vec2){ (!strcmp(lname, "float_floorl") ? -48.5F : 48.5F) - cx, 25.01F - cy };
        return;
    }
    if (cx * cx + cy * cy >= 0.25F * (dy->off.x * dy->off.x + dy->off.y * dy->off.y)) return;
    st->objects[dy->object].offset = (Vec2){ dy->off.x, dy->off.y };
}

typedef struct Resolved { UltSkeleton sk; UltAnim an; s32 bone; bool ok; } Resolved;

static bool load_set(UltFs *fs, const char *folder, const char *set, Resolved *r)
{
    u32 n;
    char err[128];
    u8 *b = read_path(fs, "stage/%s/normal/model/%s/model.nusktb", folder, set, &n);
    if (!b) return false;
    bool ok = ult_skeleton_load(b, n, &r->sk, err, sizeof err);
    free(b);
    if (!ok) return false;
    memset(&r->an, 0, sizeof r->an);   // (a set with no animation: its bones stay at rest)
    b = read_path(fs, "stage/%s/normal/motion/%s/%s_00.nuanmb", folder, set, &n);
    if (!b) {   // a set whose clip is named "motion" (Kongo Jungle's moving plates)
        char path[256];
        snprintf(path, sizeof path, "stage/%s/normal/motion/%s/motion.nuanmb", folder, set);
        b = ult_fs_read(fs, path, &n);
    }
    if (b && !ult_anim_parse(b, n, &r->sk, &r->an, err, sizeof err)) memset(&r->an, 0, sizeof r->an);
    free(b);
    return true;
}

// The rest-pose world transform of a bone and the frame's.
static Aff bone_world(const Resolved *r, s32 bone, s32 frame)   // frame < 0: the rest pose
{
    s32 chain[32];
    int depth = 0;
    for (s32 j = bone; j >= 0 && depth < 32; j = r->sk.bone[j].parent) chain[depth++] = j;
    Aff w = aff_id();
    for (int d = depth - 1; d >= 0; d--) {
        s32 j = chain[d];
        const UltBone *ub = &r->sk.bone[j];
        f32 t[3] = { ub->t.x, ub->t.y, ub->t.z }, q[4] = { ub->q[0], ub->q[1], ub->q[2], ub->q[3] }, s[3] = { ub->s.x, ub->s.y, ub->s.z };
        if (frame >= 0) {
            for (u32 i = 0; i < r->an.ntracks; i++) {
                const UltTransformTrack *tk = &r->an.t[i];
                if (tk->joint != j || !tk->frames) continue;
                const f32 *v = tk->v[(u32)frame < tk->frames ? (u32)frame : tk->frames - 1];
                if (!(tk->tflags & 4)) s[0] = v[0], s[1] = v[1], s[2] = v[2];
                if (!(tk->tflags & 2)) q[0] = v[3], q[1] = v[4], q[2] = v[5], q[3] = v[6];
                if (!(tk->tflags & 1)) t[0] = v[7], t[1] = v[8], t[2] = v[9];
                break;
            }
        }
        Aff l = aff_trs(t, q, s);
        w = aff_mul(&w, &l);
    }
    return w;
}

static void put_be(u8 *p, f32 v)
{
    u32 u;
    memcpy(&u, &v, 4);
    p[0] = (u8)(u >> 24), p[1] = (u8)(u >> 16), p[2] = (u8)(u >> 8), p[3] = (u8)u;
}
static void put_be_u32(u8 *p, u32 u) { p[0] = (u8)(u >> 24), p[1] = (u8)(u >> 16), p[2] = (u8)(u >> 8), p[3] = (u8)u; }

// One frame's object transform from the bone's world at that frame: lin and offset of world(p) = A (p + off).
static void frame_object(const Aff *a, Vec3 off, f32 out[6])
{
    out[0] = a->m[0][0] - 1.0F, out[1] = a->m[0][1], out[2] = a->m[1][0], out[3] = a->m[1][1] - 1.0F;
    out[4] = a->m[0][0] * off.x + a->m[0][1] * off.y + a->m[0][2] * off.z + a->m[0][3];
    out[5] = a->m[1][0] * off.x + a->m[1][1] * off.y + a->m[1][2] * off.z + a->m[1][3];
}

// The model set a dynamic collision follows (claim ult.stage.dynamic-collision): its bone's name as a set, "<set>__<instance>__" (inst gets the
// instance), the name with "_set", or an alias. r (may be NULL: the name only) gets the set's skeleton and clip.
static bool resolve_set(UltFs *fs, const char *folder, const UltStageDyn *dy, Resolved *r, char *set, size_t setn, char *inst, size_t instn)
{
    Resolved scratch;
    if (!r) r = &scratch;
    char full[80];
    inst[0] = 0;
    lower(full, sizeof full, dy->bone);
    memset(r, 0, sizeof *r);
    bool ok = load_set(fs, folder, full, r);
    snprintf(set, setn, "%s", full);
    if (!ok) {   // "<set>__<instance>__"
        size_t L = strlen(full);
        if (L > 4 && full[L - 1] == '_' && full[L - 2] == '_') {
            char t[80];
            snprintf(t, sizeof t, "%s", full);
            t[L - 2] = 0;
            char *sep = strrchr(t, '_');
            if (sep && sep > t && sep[-1] == '_') {
                snprintf(inst, instn, "%s", sep + 1);
                sep[-1] = 0;
                snprintf(set, setn, "%s", t);
                ok = load_set(fs, folder, set, r);
            }
        }
    }
    if (!ok) {   // the bone's name with the "_set" the model sets carry (Saffron City's Floating_floorA)
        char t[96];
        snprintf(t, sizeof t, "%s_set", full);
        if (load_set(fs, folder, t, r)) ok = true, snprintf(set, setn, "%s", t);
    }
    if (!ok)
        for (u32 a = 0; a < SM_ARRAY_COUNT(kAlias) && !ok; a++)
            if (!strcmp(kAlias[a].folder, folder) && !strcmp(kAlias[a].name, full)) {
                snprintf(set, setn, "%s", kAlias[a].set);
                ok = load_set(fs, folder, set, r);
            }
    if (r == &scratch && ok) ult_anim_free(&r->an), ult_skeleton_free(&r->sk);
    return ok;
}

#define DYN_MAGIC 0x55445931u   // "UDY1"
#define DYN_HDR 16u

bool ult_stage_dyn_build(UltFs *fs, const UltStageDef *def, UltStageInfo *info, Stage *st, DataArena *arena, u32 *word)
{
    *word = 0;
    info->dyn_animated = info->dyn_static = info->dyn_unresolved = 0;
    if (!info->ndyn) return false;
    const char *folder = def->folder;
    s32 phase = ult_stage_dyn_phase(folder);
    u8 *blob = NULL;
    size_t blen = DYN_HDR, bcap = 0;
    u32 nanim = 0;
    for (s32 i = 0; i < info->ndyn; i++) {
        const UltStageDyn *dy = &info->dyn[i];
        for (u32 g = 0; g < SM_ARRAY_COUNT(kGimmickOff); g++)
            if (!strcmp(kGimmickOff[g].folder, folder) && !strncmp(dy->name, kGimmickOff[g].prefix, strlen(kGimmickOff[g].prefix)) && dy->object < st->nobjects)
                st->objects[dy->object].flags |= SM_OBJ_OFF;
        bool fixed = false;
        for (u32 g = 0; g < SM_ARRAY_COUNT(kFixedAt); g++)
            if (!strcmp(kFixedAt[g].folder, folder) && !strncmp(dy->name, kFixedAt[g].prefix, strlen(kFixedAt[g].prefix)) && dy->object < st->nobjects) {
                st->objects[dy->object].offset = (Vec2){ kFixedAt[g].x, kFixedAt[g].y };
                fixed = true;
            }
        if (fixed) {
            info->dyn_static++;
            continue;
        }
        char full[80], set[80], inst[80];
        lower(full, sizeof full, dy->bone);
        Resolved r;
        bool ok = resolve_set(fs, folder, dy, &r, set, sizeof set, inst, sizeof inst);
        if (!ok) {
            info->dyn_unresolved++;
            rest_place(st, dy, folder, full);
            continue;
        }
        // the bone: the instance's, else the one resting nearest the dynamic offset
        s32 bone = -1;
        if (inst[0]) {
            char tok[80], nb[96];
            lower(tok, sizeof tok, inst);
            size_t tl = strlen(tok);
            for (u32 j = 0; j < r.sk.nbones && bone < 0; j++) {
                norm_bone(nb, sizeof nb, r.sk.bone[j].name);
                size_t nl = strlen(nb);
                if (nl >= tl && !strcmp(nb + nl - tl, tok)) bone = (s32)j;
            }
        }
        if (bone < 0) {
            f32 best = 1e30F;
            for (u32 j = 0; j < r.sk.nbones; j++) {
                Aff w = bone_world(&r, (s32)j, -1);
                f32 dx = w.m[0][3] - dy->off.x, dy2 = w.m[1][3] - dy->off.y, d = dx * dx + dy2 * dy2;
                if (d < best - 1e-6F) best = d, bone = (s32)j;
            }
        }
        // the animation's length over the bone's chain
        u32 nf = 1;
        for (s32 j = bone; j >= 0; j = r.sk.bone[j].parent)
            for (u32 k = 0; k < r.an.ntracks; k++)
                if (r.an.t[k].joint == j && r.an.t[k].frames > nf) nf = r.an.t[k].frames;
        Aff rest = bone_world(&r, bone, -1), rinv;
        if (nf < 2 || !aff_inv(&rest, &rinv)) {   // no motion: the collision stays at its rest place, world(p) = p + off
            // (a bone that stays but whose collision is local to it: Yoshi's Island's high platform, off (0, 25.07) = its model's rest height,
            // where the game's spawns 2 and 3 stand; claim ult.stage.dyn-static-offset)
            if ((dy->off.x != 0.0F || dy->off.y != 0.0F) && dy->object < st->nobjects) st->objects[dy->object].offset = (Vec2){ dy->off.x, dy->off.y };
            info->dyn_static++;
            rest_place(st, dy, folder, full);
            ult_anim_free(&r.an);
            ult_skeleton_free(&r.sk);
            continue;
        }
        size_t need = blen + 16 + (size_t)nf * 24;
        if (need > bcap) {
            bcap = need * 2;
            blob = realloc(blob, bcap);
        }
        u8 *p = blob + blen;
        put_be_u32(p, (u32)dy->object), put_be_u32(p + 4, nf), put_be_u32(p + 8, (u32)phase), put_be_u32(p + 12, 0);
        for (u32 f = 0; f < nf; f++) {
            Aff w = bone_world(&r, bone, (s32)f), a = aff_mul(&w, &rinv);
            f32 o[6];
            frame_object(&a, dy->off, o);
            for (int k = 0; k < 6; k++) put_be(p + 16 + (size_t)f * 24 + (size_t)k * 4, o[k]);
            if (f == (u32)phase % (nf - 1) && dy->object < st->nobjects) {   // the match's start state
                StageObject *so = &st->objects[dy->object];
                so->offset = (Vec2){ o[4], o[5] };
                memcpy(so->lin, o, 4 * sizeof(f32));
            }
        }
        blen = need;
        nanim++;
        info->dyn_animated++;
        ult_anim_free(&r.an);
        ult_skeleton_free(&r.sk);
    }
    if (!nanim) {
        free(blob);
        return false;
    }
    put_be_u32(blob, DYN_MAGIC), put_be_u32(blob + 4, nanim), put_be_u32(blob + 8, (u32)blen), put_be_u32(blob + 12, 0);
    data_arena_init(arena, (u32)blen + 64);
    *word = data_arena_add(arena, blob, (u32)blen);
    free(blob);
    return *word != 0;
}

u32 ult_stage_dyn_sets(UltFs *fs, const UltStageDef *def, char (*sets)[64], u32 max, s32 *phase)
{
    *phase = ult_stage_dyn_phase(def->folder);
    Stage st;
    UltStageInfo info;
    if (!ult_stage_load(fs, def, NULL, &st, &info)) return 0;
    u32 n = 0;
    for (s32 i = 0; i < info.ndyn && n < max; i++) {
        char set[80], inst[80];
        if (!resolve_set(fs, def->folder, &info.dyn[i], NULL, set, sizeof set, inst, sizeof inst)) continue;
        bool dup = false;
        for (u32 k = 0; k < n && !dup; k++) dup = !strcmp(sets[k], set);
        if (!dup) snprintf(sets[n++], 64, "%s", set);
    }
    ult_stage_free(&st);
    return n;
}

// --- Dream Land (N64): Whispy's wind ---------------------------------------------------------------------
// kirby_pupupu64.stdat (claim ult.stage.dl-wind): a wait of whispy_wait_time_min .. max (600 .. 1200 frames), then a blow of
// whispy_wind_delay_time 45 + whispy_wind_continue_time 270 frames from one side at a time, in the area x -74 .. -18 (angle 180, pushing -x)
// or -17 .. 76 (angle 0, pushing +x), y -10 .. 40, at whispy_wind_area_speed 0.2. The game's traces (PB-STAGE-DL cap1, default seed): the
// stage starts at trace tick 2 (its ambient loop), the first breath (the right side) at 602 = 2 + the minimum wait, the push from 650 to 919
// (the energy's first step at 650), the second breath (the left side) at 2079. The first wait is taken as the minimum and the sides as
// alternating from the right (both fit the two blows seen); the later waits are the stage stream's draws in the game, which the sim does not
// replay (claim ult.rng.streams: the stage's other draws, Whispy's blinks and the encounters, come between), so they are a hash of the match
// seed and the blow's number here: the game's times after the first blow differ (divergence ult.stage.dl-wind).
#define DL_WIND_T0 2u
#define DL_WAIT_MIN 600u
#define DL_WAIT_SPAN 600u
#define DL_WIND_DELAY 48u        // the breath to the push's first step (the delay 45 and the area's start, from the trace: 602 -> 650)
#define DL_WIND_LEN 270u
#define DL_BLOW_LEN 315u         // the blow's sections, delay + continue, before the next wait starts

static u32 dl_wait(u32 seed, u32 k)
{
    if (k == 0) return DL_WAIT_MIN;
    u32 h = seed ^ (k * 0x9E3779B9u);   // (splitmix32's finaliser)
    h ^= h >> 16, h *= 0x7FEB352Du, h ^= h >> 15, h *= 0x846CA68Bu, h ^= h >> 16;
    return DL_WAIT_MIN + (u32)(((u64)h * (DL_WAIT_SPAN + 1u)) >> 32);
}

bool ult_stage_wind(const World *w, u32 tick, s32 *side, u32 *breath, bool *push)
{
    if (!world_assets(w)->game_words[SM_GAME_ULTIMATE][ULT_WORD_STAGE_WIND]) return false;
    const u32 seed = w->rules.seed;
    u32 b = DL_WIND_T0 + dl_wait(seed, 0);
    for (u32 k = 0; b <= tick; k++) {
        if (tick < b + DL_BLOW_LEN + 3u) {   // (the push runs to b + 48 + 270 = b + 318)
            *side = (k & 1u) ? -1 : 1;
            *breath = b;
            *push = tick >= b + DL_WIND_DELAY && tick < b + DL_WIND_DELAY + DL_WIND_LEN;
            return true;
        }
        b += DL_BLOW_LEN + dl_wait(seed, k + 1u);
    }
    return false;
}

f32 ult_stage_wind_at(const World *w, u32 tick, f32 x, f32 y)
{
    s32 side;
    u32 breath;
    bool push;
    if (!ult_stage_wind(w, tick, &side, &breath, &push) || !push || y < -10.0F || y > 40.0F) return 0.0F;
    if (side > 0) return x >= -17.0F && x <= 76.0F ? 0.2F : 0.0F;
    return x >= -74.0F && x <= -18.0F ? -0.2F : 0.0F;
}

// --- Lylat Cruise: the Great Fox's tilt ----------------------------------------------------------------------
// The ship rolls about the stage's origin (claim ult.stage.lylat-tilt): the game's recordings (PB-U-STGBX, tests/ultimate/stage_lylat_*.txt) show
// the platform and the floor rotating together, up to +-8 degrees, with the fighters' weights and places making no difference (the same curve with
// the two fighters swapped, and with one placed on the far wing) but the match seed's draws deciding when it starts and in what order the swings
// come (seeds 3 and 4 swing identically, seed 1 does the same two swings 1455 ticks later). A swing starts and ends level (exactly 0), runs
// 760 to 975 ticks and its peaks are round numbers (8, -5, -8): scripted keyframes, not a response to the fighters. The game's script was not read
// (the stage's code is a 35 k-token lift), so the two commonest swings are kept as keyframes, 45 and 40 ticks apart, taken from the seed-3
// recording, played in a random order and direction with random pauses of 150 .. 600 ticks drawn from the match seed: the amplitudes and rhythm
// are the game's, the order and timing are not (divergence ult.stage.lylat-tilt).
#define LY_FIRST_MIN 105u
#define LY_FIRST_SPAN 300u
#define LY_GAP_MIN 150u
#define LY_GAP_SPAN 450u
static const f32 kLyE1[] = { 0.00F, 1.22F, 3.47F, 5.91F, 7.65F, 7.94F, 7.32F, 6.19F, 4.72F, 3.11F, 1.53F, 0.18F, -1.02F, -2.31F, -3.53F, -4.48F, -4.97F, -4.78F, -3.88F, -2.62F, -1.32F, -0.33F, 0.00F };
static const f32 kLyE2[] = { 0.00F, -0.15F, -0.72F, -1.59F, -2.66F, -3.83F, -5.02F, -6.13F, -7.05F, -7.71F, -7.99F, -7.79F, -7.10F, -6.05F, -4.79F, -3.44F, -2.15F, -1.06F, -0.30F, 0.00F };

static u32 ly_hash(u32 seed, u32 k)
{
    u32 h = seed ^ (k * 0x9E3779B9u);   // (splitmix32's finaliser)
    h ^= h >> 16, h *= 0x7FEB352Du, h ^= h >> 15, h *= 0x846CA68Bu, h ^= h >> 16;
    return h;
}

// A uniform Catmull-Rom spline through the keys (zero outside them); t in ticks from the swing's start, `step` ticks between keys.
static f32 ly_swing(const f32 *key, u32 n, u32 step, u32 t)
{
    u32 i = t / step;
    if (i + 1 >= n) return 0.0F;
    const f32 u = (f32)(t - i * step) / (f32)step;
    const f32 p0 = i ? key[i - 1] : 0.0F, p1 = key[i], p2 = key[i + 1], p3 = i + 2 < n ? key[i + 2] : 0.0F;
    return 0.5F * (2.0F * p1 + (p2 - p0) * u + (2.0F * p0 - 5.0F * p1 + 4.0F * p2 - p3) * u * u + (3.0F * p1 - p0 - 3.0F * p2 + p3) * u * u * u);
}

f32 ult_stage_tilt_deg(const World *w, u32 tick)
{
    if (!world_assets(w)->game_words[SM_GAME_ULTIMATE][ULT_WORD_STAGE_TILT]) return 0.0F;
    const u32 seed = w->rules.seed;
    u32 start = LY_FIRST_MIN + ly_hash(seed, 0) % LY_FIRST_SPAN;
    for (u32 k = 1; start <= tick; k++) {
        const u32 h = ly_hash(seed, k), len1 = 22u * 45u, len2 = 19u * 40u;
        const bool second = (h >> 3) & 1u, mirror = (h >> 4) & 1u;
        const u32 len = second ? len2 : len1;
        if (tick < start + len) {
            const f32 d = second ? ly_swing(kLyE2, SM_ARRAY_COUNT(kLyE2), 40u, tick - start) : ly_swing(kLyE1, SM_ARRAY_COUNT(kLyE1), 45u, tick - start);
            return mirror ? -d : d;
        }
        start += len + LY_GAP_MIN + (h >> 8) % (LY_GAP_SPAN + 1u);
    }
    return 0.0F;
}

// sin and cos of an angle in degrees within +-12 (the tilt's range): Taylor series, no libm in the sim
static void ly_sincos(f32 deg, f32 *s, f32 *c)
{
    const f32 a = deg * 0.017453292F, a2 = a * a;
    *s = a * (1.0F - a2 * (1.0F / 6.0F - a2 * (1.0F / 120.0F - a2 * (1.0F / 5040.0F))));
    *c = 1.0F - a2 * (0.5F - a2 * (1.0F / 24.0F - a2 * (1.0F / 720.0F - a2 * (1.0F / 40320.0F))));
}

// The tilt applies to the stage's collision as a whole (every object of the file is bound to the ship's set): world(p) = R p about the origin.
static void ly_step(World *w)
{
    f32 s, c;
    ly_sincos(ult_stage_tilt_deg(w, (u32)w->tick), &s, &c);
    for (s32 o = 0; o < w->stage.nobjects && o < 4; o++) {
        StageObject *so = &w->stage.obj[o];
        so->lin[0] = c - 1.0F, so->lin[1] = -s, so->lin[2] = s, so->lin[3] = c - 1.0F;
    }
}

// What stands on a floor moves with it: its object's translation plus the roll's turn of the point this tick (the angle's change over the
// tick times the point's distance, perpendicular to it). EnvRules.line_speed.
bool ult_line_speed(const World *w, s32 line, Vec2 p, Vec2 *out)
{
    // (the stage's own geometry and the world's object states, in the stage's units: the caller scales the answer into the fighter's)
    const Stage *st = world_stage(w);
    if (!st || line < 0 || line >= st->nlines) return false;
    const s32 ob = st->lines[line].object;
    if (ob < 0 || ob >= SM_STAGE_OBJ_CAP || (w->stage.obj[ob].flags & SM_OBJ_OFF)) return false;
    *out = w->stage.obj[ob].vel;
    if (ob < 4 && world_assets(w)->game_words[SM_GAME_ULTIMATE][ULT_WORD_STAGE_TILT] && w->tick > 0) {
        const f32 d = (ult_stage_tilt_deg(w, (u32)w->tick) - ult_stage_tilt_deg(w, (u32)w->tick - 1u)) * 0.017453292F;
        out->x -= d * p.y, out->y += d * p.x;
    }
    return true;
}

// The stage's own frame: each bound object takes the transform of the animation frame the tick is at.
void ult_stage_step(World *w)
{
    if (world_assets(w)->game_words[SM_GAME_ULTIMATE][ULT_WORD_STAGE_TILT]) ly_step(w);
    u32 addr = world_assets(w)->game_words[SM_GAME_ULTIMATE][ULT_WORD_STAGE_DYN];
    if (!addr) return;
    const u8 *p = data_ptr(world_data(w, SM_GAME_ULTIMATE), addr);
    if (be_u32(p) != DYN_MAGIC) return;
    u32 n = be_u32(p + 4), at = DYN_HDR;
    for (u32 i = 0; i < n; i++) {
        u32 obj = be_u32(p + at), nf = be_u32(p + at + 4);
        s32 phase = (s32)be_u32(p + at + 8);
        const u8 *fr = p + at + 16;
        at += 16 + nf * 24;
        if (obj >= (u32)w->stage.nobjects || nf < 2) continue;
        u32 f = (u32)(((u64)w->tick + (u64)(u32)phase) % (u64)(nf - 1));   // the loop's last frame is its first
        const u8 *q = fr + (size_t)f * 24;
        StageObject *so = &w->stage.obj[obj];
        Vec2 off = { be_f32(q + 16), be_f32(q + 20) };
        so->vel = (Vec2){ off.x - so->offset.x, off.y - so->offset.y };
        so->offset = off;
        for (int k = 0; k < 4; k++) so->lin[k] = be_f32(q + (size_t)k * 4);
    }
}
