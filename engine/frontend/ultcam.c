// ultcam.c — Ultimate's match camera's inputs (ultcam.h). Presentation only.
#include "ultcam.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ult_fighter.h"
#include "ult_game.h"
#include "ult_prc.h"
#include "ult_stage.h"

// Final Destination's stageparam_end.stprm (the defaults; claim ult.camera.stage-params)
static const UltCamStageParams kFdParams = { false, 30.0F, 83.0F, 1000.0F, -5.0F, 0.1F, 0.0F, { 0.0F, 0.0F, 0.0F }, { 80.0F, 0.0F, 250.0F, 60.0F } };

static bool prc_f(const UltParam *root, const char *name, f32 *out)
{
    const UltParam *p = ult_prc_getn(root, name);
    if (!p || p->type == ULT_P_STRUCT || p->type == ULT_P_LIST || p->type == ULT_P_NONE) return false;
    *out = ult_prc_num(p);
    return true;
}

// One .stprm by archive path ("dir/#0x<hash>" or a name): true when it is a stage param file with the camera's values.
static bool read_stprm(UltFs *fs, const char *path, UltCamStageParams *out)
{
    u32 n = 0;
    u8 *b = ult_fs_read(fs, path, &n);
    if (!b) return false;
    UltPrc prc;
    char err[128];
    bool ok = ult_prc_parse(b, n, &prc, err, sizeof err);
    free(b);
    if (!ok) return false;
    UltCamStageParams p = kFdParams;
    ok = prc_f(&prc.root, "normal_camera_fov", &p.fov) && prc_f(&prc.root, "normal_camera_min_distance", &p.min_dist) &&
         prc_f(&prc.root, "normal_camera_max_distance", &p.max_dist) && prc_f(&prc.root, "normal_camera_vertical_angle", &p.tilt_deg);
    if (ok) {
        prc_f(&prc.root, "swing_rate_x", &p.swing_x);
        prc_f(&prc.root, "swing_rate_y", &p.swing_y);
        prc_f(&prc.root, "normal_camera_center_x", &p.centre[0]);
        prc_f(&prc.root, "normal_camera_center_y", &p.centre[1]);
        prc_f(&prc.root, "normal_camera_center_z", &p.centre[2]);
        prc_f(&prc.root, "camera_offset_y_min_distance", &p.off_y[0]);
        prc_f(&prc.root, "camera_offset_y_min", &p.off_y[1]);
        prc_f(&prc.root, "camera_offset_y_max_distance", &p.off_y[2]);
        prc_f(&prc.root, "camera_offset_y_max", &p.off_y[3]);
        p.ok = p.fov > 1.0F && p.fov < 120.0F && p.max_dist >= p.min_dist;
        if (p.ok) *out = p;
    }
    ult_prc_free(&prc);
    return ok && p.ok;
}

// The stage param file of `folder`'s `form` folder ("normal", "battle", "end"): the usual names first (stageparam_<folder>.stprm,
// stageparam_<folder>_00.stprm), then any file the archive lists there that parses as one.
static bool find_stprm(UltFs *fs, const char *folder, const char *form, UltCamStageParams *out)
{
    char dir[128], path[192];
    snprintf(dir, sizeof dir, "stage/%s/%s/param", folder, form);
    const char *pat[] = { "%s/stageparam_%s.stprm", "%s/stageparam_%s_00.stprm" };
    for (int i = 0; i < 2; i++) {
        snprintf(path, sizeof path, pat[i], dir, folder);
        if (read_stprm(fs, path, out)) return true;
    }
    u64 names[32];
    u32 nn = ult_fs_list_names(fs, dir, names, 32);
    for (u32 i = 0; i < nn; i++) {
        snprintf(path, sizeof path, "%s/#0x%010llx", dir, (unsigned long long)names[i]);
        if (read_stprm(fs, path, out)) return true;
    }
    return false;
}

void ult_cam_stage_params(const char *stage_id, UltCamStageParams *out)
{
    // (a small cache: a stage's file is read once a run; render-side state, never the sim's)
    static struct { char id[48]; UltCamStageParams p; } cache[8];
    static u32 ncache;
    *out = kFdParams;
    if (!stage_id || !stage_id[0]) return;
    for (u32 i = 0; i < ncache; i++)
        if (!strcmp(cache[i].id, stage_id)) {
            *out = cache[i].p;
            return;
        }
    const UltGame *g = ult_loader();
    const UltStageDef *def = ult_stage_def(stage_id);
    if (g && g->fs && def) {
        UltForm form = ult_stage_form(stage_id, NULL, 0);
        // the form's own folder; a form without one: the Battlefield form takes Battlefield's, the Omega form Final Destination's
        bool ok = find_stprm(g->fs, def->folder, form == ULT_FORM_BATTLE ? "battle" : form == ULT_FORM_END ? "end" : "normal", out);
        if (!ok && form == ULT_FORM_BATTLE) ok = find_stprm(g->fs, "battlefield", "normal", out);
        if (!ok && form == ULT_FORM_END) ok = find_stprm(g->fs, "end", "normal", out);
        if (!ok) *out = kFdParams;
    }
    u32 k = ncache < 8 ? ncache++ : 7;
    snprintf(cache[k].id, sizeof cache[k].id, "%s", stage_id);
    cache[k].p = *out;
}

bool ult_cam_stage(const World *w, const UltCamStageParams *sp, BrawlCamStage *out)
{
    const MatchAssets *a = world_assets(w);
    const Stage *st = world_stage(w);
    if (!a || a->stage_game != SM_GAME_ULTIMATE || !st) return false;
    UltCamStageParams def = kFdParams;
    if (!sp) sp = &def;
    memset(out, 0, sizeof *out);
    const f32 rad = 0.017453292F;
    // the LVD's camera range and blast zone (a stage without one: the blast zone, else a wide default)
    StageRect cr = st->camera, br = st->blast;
    if (br.right <= br.left || br.top <= br.bottom) br = (StageRect){ -240.0F, 240.0F, 180.0F, -140.0F };
    if (cr.right <= cr.left || cr.top <= cr.bottom) cr = br;
    out->range[0] = cr.left, out->range[1] = cr.right, out->range[2] = cr.top, out->range[3] = cr.bottom;
    out->dead[0] = br.left, out->dead[1] = br.right, out->dead[2] = br.top, out->dead[3] = br.bottom;
    out->min_dist = sp->min_dist, out->max_dist = sp->max_dist;
    out->xz_k = sp->swing_x, out->y_k = sp->swing_y;
    out->centre[0] = sp->centre[0], out->centre[1] = sp->centre[1], out->centre[2] = sp->centre[2];
    out->tilt = rad * sp->tilt_deg, out->fov = rad * sp->fov;
    out->time_scale = 1.0F, out->bubble = 1.0F;
    // Ultimate's framing (claim ult.camera.brawl-controller): 16:9, the target view whole inside the camera range, the eye's
    // x and y never slowed, a camera at rest settled (the revival's zoom-in starts at once: tests/ultimate/rebirth)
    out->aspect = 16.0F / 9.0F, out->range_fx = 1.0F, out->range_fy = 1.0F, out->eye_xy_full = true, out->zoom_still = 0.01F;
    // the view raised by the stage's camera_offset_y_* when the box is framed by its width (claim ult.camera.offset-y)
    memcpy(out->off_y, sp->off_y, sizeof out->off_y), out->off_k = BCAM_ULT_OFFSET_K;
    return true;
}

void ult_cam_feed_reset(UltCamFeed *f) { memset(f, 0, sizeof *f); }

// The revival point a fighter in Rebirth comes down to: the stage's restart point nearest it across (its platform comes
// straight down), else where it is.
static Vec2 revival_point(const World *w, Vec2 pos)
{
    const Stage *st = world_stage(w);
    Vec2 best = pos;
    f32 bd = 3.4e38F;
    for (s32 i = 0; st && i < st->npoints; i++) {
        const StagePoint *p = &st->points[i];
        if (p->kind != SM_POINT_RESPAWN) continue;
        f32 d = p->pos.x - pos.x;
        d = d < 0.0F ? -d : d;
        if (d < bd) bd = d, best = (Vec2){ p->pos.x, p->pos.y };
    }
    return best;
}

s32 ult_cam_subjects(const World *w, UltCamFeed *feed, BrawlCamSubject *out, s32 max)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->game != SM_GAME_ULTIMATE || e->kind != SM_KIND_FIGHTER) continue;
        s32 slot = e->fighter.port + 8 * (e->fighter.role == SM_BODY_PARTNER ? 1 : 0);
        if (e->fighter.port < 0 || e->fighter.port >= SM_MAX_PORTS || slot >= ULT_CAM_FIGHTERS) continue;
        // ref: fighter_param.prc camera_range_* (FighterCameraModule's subject): front / back mirrored with the facing,
        // up / down from the centre, center_y above the feet; the subject stands at the centre, so the bubble scales up / down
        // about it (claim ult.camera.subject-centre)
        f32 cy = ult_fp_raw(w, e, "camera_range_center_y"), front = ult_fp_raw(w, e, "camera_range_front"),
            back = ult_fp_raw(w, e, "camera_range_back"), up = ult_fp_raw(w, e, "camera_range_up"), down = ult_fp_raw(w, e, "camera_range_down");
        if (front == 0.0F && up == 0.0F) front = 22.0F, back = -9.0F, up = 10.5F, down = -7.0F, cy = 7.0F;   // (Mario's: a table without them)
        bool right = e->posture.facing >= 0;
        BrawlCamSubject s;
        s.left = right ? back : -front, s.right = right ? front : -back, s.top = up, s.bottom = down;
        Vec2 pos = { e->posture.pos.x, e->posture.pos.y + cy };
        s32 status = ((const UltExt *)e->game_ext)->status;
        bool down_ = status == UST_DEAD || status == UST_STANDBY, rebirth = status == UST_REBIRTH;
        UltCamSlot *fs = &feed->f[slot];
        if (!down_ && !rebirth) {
            fs->ko = pos;
            if (n < max) s.id = (u32)slot, s.pos = pos, out[n++] = s;
        } else {
            // the KO subject: where the fighter was lost until Rebirth, then 0.094 of the way a tick to the revival point (the
            // first Rebirth tick it still holds); claim ult.camera.ko-subject
            Vec2 end = revival_point(w, pos);
            end.y += cy;   // (the subject's centre over the restart point)
            if (!fs->seen) fs->ko = rebirth ? end : pos;
            if (rebirth) {
                if (((const UltExt *)e->game_ext)->status_frame > 0) {
                    fs->ko.x += (end.x - fs->ko.x) * 0.094F;
                    fs->ko.y += (end.y - fs->ko.y) * 0.094F;
                }
            }
            if (n < max) s.id = (u32)slot + 16u, s.pos = fs->ko, out[n++] = s;
        }
        fs->seen = true;
    }
    return n;
}
