// ult_audio_stage.c — a stage's own sounds as a schedule of the match tick (see ult_audio_stage.h).
#include "ult_audio_stage.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ult_anim.h"
#include "ult_fighter.h"
#include "ult_fs.h"
#include "ult_hash.h"
#include "ult_stage.h"
#include "ult_model.h"
#include "ult_prc.h"

// The stages whose sound classes were read (research/ultimate/stage_exe.md section 10). Worlds in the order of ult_stage_world_sched.
//   amb[w]:  the loop the class plays when world w takes over (FD's event 0 / 1 / 2 = amb01 / amb02 / amb03, sent for the light / dark /
//            median world: main+0x2838700 .. 0x2838834, the labels in the class's handler main+0x2429EC0)
//   into[w]: the one-shot played when the change into world w starts (events 3 / 4 / 5 for light / dark / median, main+0x2838660)
//   tone[]:  sound_entries' tone_name -> the label the class plays for it (the entry's event is picked from the tone at the stage's
//            init, main+0x2836EE0; the handler names the label: thunder 6, cube_snake_loop 7, cube_big_loop 8, cube_deformation_loop 9)
//   start:   a stage without a world cycle: the loop its class plays in its start slot (vtable +0x40, called once when the stage's sound
//            starts) for the whole match (Battlefield's class, main+0x241AF30: se_stage_battlefield_amb01_loop; it has no events)
// (claim ult.stage.exe-sounds)
typedef struct StageSndDef {
    const char *stage, *bank, *param;   // the importer's id, the bank (no extension), the param file under <folder>/param
    const char *start;
    const char *amb[4], *into[4];
    struct { const char *tone, *label; } tone[8];
} StageSndDef;
static const StageSndDef kStageSnd[] = {
    { "fd", "sound/bank/stage/se_stage_end", "end.stdat", NULL,
      { "se_stage_end_amb02_loop", "se_stage_end_amb03_loop", "se_stage_end_amb01_loop", NULL },
      { "se_stage_end_transition_into_dark", "se_stage_end_transition_into_middle", "se_stage_end_transition_into_light", NULL },
      { { "thunder", "se_stage_end_thunder" }, { "cube_snake_loop", "se_stage_end_cube_snake_loop" },
        { "cube_big_loop", "se_stage_end_cube_big_loop" }, { "cube_deformation_loop", "se_stage_end_cube_deformation_loop" } } },
    { "battlefield", "sound/bank/stage/se_stage_battlefield", NULL, "se_stage_battlefield_amb01_loop", { NULL }, { NULL }, { { NULL, NULL } } },
    // Dream Land (N64): the ambience loop from the stage's start (the game's sound log: se_stage_kirby_pupupu64_amb1_loop, 2D, at trace tick 2); the bank's
    // other tones, breath_r / breath_l, go with Whispy's blows, whose times and sides are the stage's random draws (not modelled: claim ult.stage.dl-wind)
    { "dreamland", "sound/bank/stage/se_stage_kirby_pupupu64", NULL, "se_stage_kirby_pupupu64_amb1_loop", { NULL }, { NULL }, { { NULL, NULL } } },
    // The SSB64 / Melee stages (PB-U-STG64, claim ult.stage.snd-64melee): each bank's tone labels are name hashes (the .tonelabel's crc32 + length);
    // the ambience loop is "<bank>_amb1_loop" (Kongo Falls: "_amb_loop") by hash match. Other tones (Peach's Castle's "move" and "bumper", Super Happy
    // Tree's "cloud_out", Kongo Falls' "barrel_in") belong to the moving parts and hazards, not scheduled here.
    { "castle64", "sound/bank/stage/se_stage_mario_castle64", NULL, "se_stage_mario_castle64_amb1_loop", { NULL }, { NULL }, { { NULL, NULL } } },
    { "jungle64", "sound/bank/stage/se_stage_dk_jungle", NULL, "se_stage_dk_jungle_amb1_loop", { NULL }, { NULL }, { { NULL, NULL } } },
    { "hyrule64", "sound/bank/stage/se_stage_zelda_hyrule", NULL, "se_stage_zelda_hyrule_amb1_loop", { NULL }, { NULL }, { { NULL, NULL } } },
    { "saffron", "sound/bank/stage/se_stage_poke_yamabuki", NULL, "se_stage_poke_yamabuki_amb1_loop", { NULL }, { NULL }, { { NULL, NULL } } },
    { "mk64", "sound/bank/stage/se_stage_mario_past64", NULL, "se_stage_mario_past64_amb1_loop", { NULL }, { NULL }, { { NULL, NULL } } },
    { "fountain", "sound/bank/stage/se_stage_kirby_fountain", NULL, "se_stage_kirby_fountain_amb1_loop", { NULL }, { NULL }, { { NULL, NULL } } },
    { "kongofalls", "sound/bank/stage/se_stage_dk_waterfall", NULL, "se_stage_dk_waterfall_amb_loop", { NULL }, { NULL }, { { NULL, NULL } } },
    // Lylat Cruise, Yoshi's Island, Boxing Ring (PB-U-STGBX, claim ult.stage.bx-sounds): the ambience loop each bank names (tone amb1_loop), played from the
    // stage's start as Dream Land's is. The other tones (warp in / out, the Arwings' passes, the seasons' sounds, the lifts, the ring's ropes and lights) belong to
    // the hazards, which are not run. WarioWare's and Flat Zone X's banks hold only the microgames' and the scenes' numbered tones: no ambience.
    { "lylat", "sound/bank/stage/se_stage_fox_lylatcruise", NULL, "se_stage_fox_lylatcruise_amb1_loop", { NULL }, { NULL }, { { NULL, NULL } } },
    { "yoshis_island", "sound/bank/stage/se_stage_yoshi_island", NULL, "se_stage_yoshi_island_amb1_loop", { NULL }, { NULL }, { { NULL, NULL } } },
    { "boxing", "sound/bank/stage/se_stage_punchoutsb", NULL, "se_stage_punchoutsb_amb1_loop", { NULL }, { NULL }, { { NULL, NULL } } },
};

// --- a set's bone over its clip -----------------------------------------------------------------------------------------------

typedef struct SetPose {
    UltSkeleton sk;
    UltAnim an;
    s32 *track;   // per bone: its transform track, -1 none
    bool ok;
} SetPose;

static bool pose_load(const UltGame *g, const char *dir, const char *set, SetPose *p)
{
    memset(p, 0, sizeof *p);
    char path[256], err[96];
    u32 ns = 0, na = 0;
    snprintf(path, sizeof path, "%s/model/%s/model.nusktb", dir, set);
    u8 *sd = ult_fs_read(g->fs, path, &ns);
    snprintf(path, sizeof path, "%s/motion/%s/%s00.nuanmb", dir, set, set);
    u8 *ad = ult_fs_read(g->fs, path, &na);
    bool ok = sd && ad && ult_skeleton_load(sd, ns, &p->sk, err, sizeof err);
    if (ok && !ult_anim_parse(ad, na, &p->sk, &p->an, err, sizeof err)) {
        ult_skeleton_free(&p->sk);
        ok = false;
    }
    free(sd);
    free(ad);
    if (!ok) return false;
    p->track = malloc(sizeof(s32) * (p->sk.nbones ? p->sk.nbones : 1));
    for (u32 b = 0; b < p->sk.nbones; b++) p->track[b] = -1;
    for (u32 i = 0; i < p->an.ntracks; i++)
        if (p->an.t[i].joint >= 0 && (u32)p->an.t[i].joint < p->sk.nbones) p->track[p->an.t[i].joint] = (s32)i;
    p->ok = true;
    return true;
}

static void pose_free(SetPose *p)
{
    if (!p->ok) return;
    ult_anim_free(&p->an);
    ult_skeleton_free(&p->sk);
    free(p->track);
    memset(p, 0, sizeof *p);
}

// The bone whose lower-cased name hashes to h (the param names bones by hash40 of the lower-cased name), -1 none.
static s32 pose_bone(const SetPose *p, u64 h)
{
    for (u32 b = 0; b < p->sk.nbones; b++) {
        char lo[64];
        size_t k = 0;
        for (; p->sk.bone[b].name[k] && k + 1 < sizeof lo; k++) lo[k] = (char)tolower((unsigned char)p->sk.bone[b].name[k]);
        lo[k] = 0;
        if (ult_hash40(lo) == (h & 0xFFFFFFFFFFull)) return (s32)b;
    }
    return -1;
}

// 3x4 affine (row-major, column 3 the translation)
static void m_trs(const f32 t[3], const f32 q[4], const f32 s[3], f32 m[3][4])
{
    const f32 x = q[0], y = q[1], z = q[2], w = q[3];
    const f32 r[3][3] = { { 1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w) },
                          { 2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w) },
                          { 2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y) } };
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) m[i][j] = r[i][j] * s[j];
        m[i][3] = t[i];
    }
}

static void m_mul(const f32 a[3][4], const f32 b[3][4], f32 o[3][4])
{
    f32 r[3][4];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 4; j++) r[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j] + (j == 3 ? a[i][3] : 0.0F);
    memcpy(o, r, sizeof r);
}

// The bone's world position at a clip frame (the set sits at the world's origin: stage sets are modelled in world space).
static void pose_at(const SetPose *p, s32 bone, s32 frame, f32 out[3])
{
    f32 m[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };
    s32 chain[64], n = 0;
    for (s32 b = bone; b >= 0 && n < 64; b = p->sk.bone[b].parent) chain[n++] = b;
    for (s32 i = n - 1; i >= 0; i--) {
        const UltBone *bn = &p->sk.bone[chain[i]];
        f32 t[3] = { bn->t.x, bn->t.y, bn->t.z }, s[3] = { bn->s.x, bn->s.y, bn->s.z }, q[4] = { bn->q[0], bn->q[1], bn->q[2], bn->q[3] };
        const s32 ti = p->track[chain[i]];
        if (ti >= 0 && p->an.t[ti].frames) {
            const UltTransformTrack *tr = &p->an.t[ti];
            const u32 f = frame < 0 ? 0u : (u32)frame < tr->frames ? (u32)frame : tr->frames - 1;
            const f32 *v = tr->v[f];
            if (!(tr->tflags & 4)) s[0] = v[0], s[1] = v[1], s[2] = v[2];
            if (!(tr->tflags & 2)) q[0] = v[3], q[1] = v[4], q[2] = v[5], q[3] = v[6];
            if (!(tr->tflags & 1)) t[0] = v[7], t[1] = v[8], t[2] = v[9];
        }
        f32 l[3][4];
        m_trs(t, q, s, l);
        m_mul(m, l, m);
    }
    out[0] = m[0][3], out[1] = m[1][3], out[2] = m[2][3];
}

// --- the schedule -------------------------------------------------------------------------------------------------------------

static UltStageSound *add(UltStageSnd *o, s32 on, s32 off, u64 label, u8 kind)
{
    if (o->n == ULT_SSND_MAX || !label) return NULL;
    UltStageSound *e = &o->s[o->n++];
    memset(e, 0, sizeof *e);
    e->on = on, e->off = off, e->label = label, e->kind = kind;
    return e;
}

static void add_entry_sound(UltStageSnd *o, const SetPose *ps, s32 bone, s32 arrive, s32 on_f, s32 off_f, u64 label, bool loop)
{
    UltStageSound *e = add(o, arrive + on_f, arrive + off_f, label, loop ? ULT_SSND_LOOP : ULT_SSND_ONESHOT);
    if (!e || !ps || !ps->ok || bone < 0) return;
    e->pos3d = 1;
    e->npos = loop ? ULT_SSND_POS : 1;
    for (u32 k = 0; k < e->npos; k++) pose_at(ps, bone, on_f + (s32)((s64)(off_f - on_f) * k / e->npos), e->pos[k]);
}

bool ult_stage_snd_load(const char *stage_id, UltStageSnd *out)
{
    memset(out, 0, sizeof *out);
    const StageSndDef *def = NULL;
    char sbase[48];
    ult_stage_form(stage_id, sbase, sizeof sbase);   // (a form keeps its stage's ambience: claim ult.stage.form-audio-fx)
    for (u32 i = 0; stage_id && i < sizeof kStageSnd / sizeof kStageSnd[0]; i++)
        if (!strcmp(kStageSnd[i].stage, sbase)) def = &kStageSnd[i];
    const UltGame *g = ult_loader();
    UltWorldSched ws;
    if (!def || !g || !g->fs || getenv("SM_ULT_NOSTAGESND")) return false;
    snprintf(out->bank, sizeof out->bank, "%s", def->bank);
    if (def->start) {   // a stage without a world cycle: its class's one loop, from the stage's start to its end (period 0: no repeat)
        UltStageSound *e = add(out, -1, 0x3FFFFFFF, ult_hash40(def->start), ULT_SSND_LOOP);
        if (e) e->cycles = 1;
        return out->n > 0;
    }
    if (!ult_stage_world_sched(sbase, &ws)) return false;
    out->cycle0 = ws.arrive[0], out->period = ws.period;
    // the world controller's: the change into w at its start, w's ambience from its takeover to the next world's
    for (u32 w = 0; w < ws.nw; w++) {
        const u32 pw = (w + ws.nw - 1) % ws.nw, nx = (w + 1) % ws.nw;
        if (def->into[w]) {
            s32 t = ws.change[pw];
            if (t >= ws.arrive[0] + (s32)ws.period) t -= (s32)ws.period;
            add(out, t, t, ult_hash40(def->into[w]), ULT_SSND_ONESHOT);
        }
        if (def->amb[w]) {
            const s32 off = ws.took[nx] + (nx == 0 ? (s32)ws.period : 0);
            UltStageSound *e = add(out, ws.took[w], off, ult_hash40(def->amb[w]), ULT_SSND_LOOP);
            if (e && w == 0) {   // the first world's: from the stage's start in the first cycle (the controller's init), at its takeover after
                e->cycles = 2;
                if ((e = add(out, ws.arrive[0], ws.took[1], ult_hash40(def->amb[0]), ULT_SSND_LOOP))) e->cycles = 1;
            }
        }
    }
    // sound_entries
    char path[256];
    snprintf(path, sizeof path, "%s/param/%s", ws.dir, def->param);
    u32 n = 0;
    u8 *d = ult_fs_read(g->fs, path, &n);
    UltPrc prc;
    char err[96];
    if (d && ult_prc_parse(d, n, &prc, err, sizeof err)) {
        const UltParam *se = ult_prc_getn(&prc.root, "sound_entries");
        SetPose pose[4][4];
        memset(pose, 0, sizeof pose);
        for (u32 i = 0; se && i < se->n; i++) {
            const UltParam *e = ult_prc_at(se, i);
            const UltParam *mn = ult_prc_getn(e, "model_name"), *tn = ult_prc_getn(e, "tone_name"), *bn = ult_prc_getn(e, "bone_name");
            const UltParam *cl = ult_prc_get(e, 0x15c13ae302ull);
            // the clip flag: true = the set's clip 0, which a normal match plays (the controller starts every world's sets on clip 0; clip 1
            // is the other form's, whose sets start at frame 1000 and never change worlds: main+0x28367C8)
            if (!mn || !tn || !cl || !ult_prc_int(cl)) continue;
            u64 label = 0;
            for (u32 k = 0; k < 8 && def->tone[k].tone; k++)
                if (ult_hash40(def->tone[k].tone) == (tn->h & 0xFFFFFFFFFFull)) label = ult_hash40(def->tone[k].label);
            if (!label) continue;
            s32 w = -1, si = -1;
            for (u32 v = 0; v < ws.nw && w < 0; v++)
                for (u32 k = 0; k < ws.nsets[v]; k++)
                    if (ult_hash40(ws.set[v][k]) == (mn->h & 0xFFFFFFFFFFull)) w = (s32)v, si = (s32)k;
            if (w < 0) continue;   // (a set outside the world cycle: none on FD)
            SetPose *ps = &pose[w][si];
            if (!ps->ok) pose_load(g, ws.dir, ws.set[w][si], ps);
            const s32 bone = bn && ps->ok ? pose_bone(ps, bn->h) : -1;
            const s32 on = (s32)ult_prc_int(ult_prc_getn(e, "keyon_timing")), off = (s32)ult_prc_int(ult_prc_getn(e, "keyoff_timing"));
            const s32 a = ws.arrive[w], stop = ws.stop[w] - a;   // (the set stops playing at its world's stop frame)
            // a loop is first checked on the frame after its set starts (frame 1: the game keys on keyon 0's loops one tick after the world arrives)
            if (on == off) {
                if (on < stop) add_entry_sound(out, ps, bone, a, on, on, label, false);
            } else if (on < off) {
                if (on < stop) add_entry_sound(out, ps, bone, a, on > 1 ? on : 1, off < stop ? off : stop, label, true);
            } else {   // wraps: [1, off) and [on, stop)
                add_entry_sound(out, ps, bone, a, 1, off < stop ? off : stop, label, true);
                if (on < stop) add_entry_sound(out, ps, bone, a, on, stop, label, true);
            }
        }
        for (u32 v = 0; v < 4; v++)
            for (u32 k = 0; k < 4; k++) pose_free(&pose[v][k]);
        ult_prc_free(&prc);
    }
    free(d);
    return out->n > 0;
}

bool ult_stage_snd_pos(const UltStageSnd *s, const UltStageSound *e, s32 t, f32 out[3])
{
    (void)s;
    if (!e->pos3d || !e->npos) return false;
    if (e->npos == 1 || e->off <= e->on) {
        memcpy(out, e->pos[0], sizeof(f32) * 3);
        return true;
    }
    const f32 u = fminf(fmaxf((f32)(t - e->on) / (f32)(e->off - e->on), 0.0F), 0.999999F) * (f32)e->npos;
    const u32 k = (u32)u;
    const f32 fr = u - (f32)k;
    for (int c = 0; c < 3; c++) out[c] = e->pos[k][c] + (k + 1 < e->npos ? (e->pos[k + 1][c] - e->pos[k][c]) * fr : 0.0F);
    return true;
}
