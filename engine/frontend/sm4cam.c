// sm4cam.c — Smash 4's match camera's inputs (sm4cam.h). Presentation only.
#include "sm4cam.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_fs.h"
#include "sm4sh_game.h"
#include "sm4sh_param.h"

// Final Destination's End_f_stprm.bin with the camera's minimum distance the game runs it with (the defaults; claim
// sm4sh.camera.stage-params)
static const Sm4CamStageParams kFdParams = { false, 30.0F, 71.0F, 1000.0F, -5.0F, 0.1F, 0.1F, { 0.0F, 0.0F, 0.0F }, { 80.0F, 0.0F, 250.0F, 100.0F } };

// The stage param file's fields (ref: the probe's view of the camera's stage block, research/sm4sh/claims.toml sm4sh.camera.stage-params)
enum { SP_FOV = 6, SP_MIN = 7, SP_MAX = 8, SP_TILT = 9, SP_SWING_Y = 11, SP_SWING_X = 12, SP_CENTRE = 20, SP_OFF_Y = 42, SP_FIELDS = 46 };

static bool read_stprm(Sm4shFs *fs, const char *path, Sm4CamStageParams *out)
{
    u32 n = 0;
    u8 *b = sm4sh_fs_read(fs, path, &n);
    if (!b) return false;
    Sm4shParams p;
    bool ok = sm4sh_params_parse(b, n, &p);
    free(b);
    if (!ok) return false;
    f32 v[SP_FIELDS];
    for (u32 k = 0; k < SP_FIELDS && ok; k++) {
        const Sm4shParamValue *pv = sm4sh_param_at(&p, 0, 0, k);
        if (!pv) ok = false;
        else v[k] = (f32)sm4sh_param_num(pv);
    }
    sm4sh_params_free(&p);
    if (!ok) return false;
    Sm4CamStageParams s;
    s.fov = v[SP_FOV], s.min_dist = v[SP_MIN], s.max_dist = v[SP_MAX], s.tilt_deg = v[SP_TILT];
    s.swing_x = v[SP_SWING_X], s.swing_y = v[SP_SWING_Y];
    for (int i = 0; i < 3; i++) s.centre[i] = v[SP_CENTRE + i];
    for (int i = 0; i < 4; i++) s.off_y[i] = v[SP_OFF_Y + i];
    s.ok = s.fov > 1.0F && s.fov < 120.0F && s.max_dist >= s.min_dist && s.min_dist > 0.0F;
    if (s.ok) *out = s;
    return s.ok;
}

void sm4_cam_stage_params(const char *folder, Sm4CamStageParams *out)
{
    // (a small cache: a stage's file is read once a run; render-side state, never the sim's)
    static struct { char id[48]; Sm4CamStageParams p; } cache[8];
    static u32 ncache;
    *out = kFdParams;
    if (!folder || !folder[0]) return;
    for (u32 i = 0; i < ncache; i++)
        if (!strcmp(cache[i].id, folder)) {
            *out = cache[i].p;
            return;
        }
    Sm4shFs *fs = sm4sh_loader_fs();
    if (fs) {
        // a stage's normal form: stage/melee/<Folder>/param/<Folder>_stprm.bin (Wuhu Island's are per stop: the first), its
        // end form ("end/<Name>"): stage/end/<Name>/param/<Name>_stprm.bin
        char path[256];
        bool omega = !strncmp(folder, "end/", 4);
        const char *name = omega ? folder + 4 : folder;
        snprintf(path, sizeof path, "stage/%s/%s/param/%s_stprm.bin", omega ? "end" : "melee", name, name);
        bool ok = read_stprm(fs, path, out);
        if (!ok) {
            snprintf(path, sizeof path, "stage/%s/%s/param/%s00_stprm.bin", omega ? "end" : "melee", name, name);
            ok = read_stprm(fs, path, out);
        }
        if (!ok) {   // (a file named in other case than its folder: Street Fighter's Streetfighter_f_stprm.bin)
            char low[48];
            snprintf(low, sizeof low, "%s", name);
            for (char *c = low + 1; *c; c++)
                if (*c >= 'A' && *c <= 'Z') *c = (char)(*c - 'A' + 'a');
            snprintf(path, sizeof path, "stage/%s/%s/param/%s_stprm.bin", omega ? "end" : "melee", name, low);
            ok = read_stprm(fs, path, out);
        }
        if (!ok) *out = kFdParams;
        // Final Destination's normal form runs its camera nearer than its file's 83 (claim sm4sh.camera.stage-params)
        if (ok && !strcmp(folder, "End_f")) out->min_dist = kFdParams.min_dist;
    }
    u32 k = ncache < 8 ? ncache++ : 7;
    snprintf(cache[k].id, sizeof cache[k].id, "%s", folder);
    cache[k].p = *out;
}

bool sm4_cam_stage(const World *w, const Sm4CamStageParams *sp, BrawlCamStage *out)
{
    const MatchAssets *a = world_assets(w);
    const Stage *st = world_stage(w);
    if (!a || a->stage_game != SM_GAME_SM4SH || !st) return false;
    Sm4CamStageParams def = kFdParams;
    if (!sp) sp = &def;
    memset(out, 0, sizeof *out);
    const f32 rad = 0.017453292F;
    // the LVD's camera range and blast zone (a stage without one: the blast zone, else Final Destination's)
    StageRect cr = st->camera, br = st->blast;
    if (br.right <= br.left || br.top <= br.bottom) br = (StageRect){ -240.0F, 240.0F, 180.0F, -115.0F };
    if (cr.right <= cr.left || cr.top <= cr.bottom) cr = br;
    out->range[0] = cr.left, out->range[1] = cr.right, out->range[2] = cr.top, out->range[3] = cr.bottom;
    out->dead[0] = br.left, out->dead[1] = br.right, out->dead[2] = br.top, out->dead[3] = br.bottom;
    out->min_dist = sp->min_dist, out->max_dist = sp->max_dist;
    out->xz_k = sp->swing_x, out->y_k = sp->swing_y;
    out->centre[0] = sp->centre[0], out->centre[1] = sp->centre[1], out->centre[2] = sp->centre[2];
    out->tilt = rad * sp->tilt_deg, out->fov = rad * sp->fov;
    out->time_scale = 1.0F, out->bubble = 1.0F;
    // Smash 4's framing (claim sm4sh.camera.brawl-controller): 16:9 and the target's view whole inside the camera range (as
    // Ultimate's), Brawl's own smoothing (eye_xy_full false, zoom_still 0), the stage's vertical offset (claim sm4sh.camera.offset-y)
    out->aspect = 16.0F / 9.0F, out->range_fx = 1.0F, out->range_fy = 1.0F, out->eye_xy_full = false, out->zoom_still = 0.0F;
    memcpy(out->off_y, sp->off_y, sizeof out->off_y), out->off_k = BCAM_SM4_OFFSET_K;
    return true;
}

void sm4_cam_feed_reset(Sm4CamFeed *f) { memset(f, 0, sizeof *f); }

s32 sm4_cam_subjects(const World *w, Sm4CamFeed *feed, BrawlCamSubject *out, s32 max)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->game != SM_GAME_SM4SH || e->kind != SM_KIND_FIGHTER) continue;
        s32 slot = e->fighter.port + 8 * (e->fighter.role == SM_BODY_PARTNER ? 1 : 0);
        if (e->fighter.port < 0 || e->fighter.port >= SM_MAX_PORTS || slot >= SM4_CAM_FIGHTERS) continue;
        // ref: fighter_param.bin fields 117 .. 121 (claim sm4sh.camera.subject): the centre's height above the feet, front, back,
        // up, down; front / back mirrored with the facing, up / down about the centre (the subject stands at it)
        const Sm4shChar *ch = sm4sh_char(w, e);
        f32 cy = 7.0F, front = 22.0F, back = -9.0F, up = 10.5F, down = -7.0F;   // (Mario's: a table without them)
        if (ch && ch->fp && ch->nfp > 121 && (ch->fp[118] != 0.0F || ch->fp[120] != 0.0F))
            cy = ch->fp[117], front = ch->fp[118], back = ch->fp[119], up = ch->fp[120], down = ch->fp[121];
        bool right = e->posture.facing >= 0;
        BrawlCamSubject s;
        s.left = right ? back : -front, s.right = right ? front : -back, s.top = up, s.bottom = down;
        Vec2 pos = { e->posture.pos.x, e->posture.pos.y + cy };
        const Sm4shExt *x = sm4sh_cext(e);
        bool down_ = x->status == S4ST_DEAD || x->status == S4ST_STANDBY, rebirth = x->status == S4ST_REBIRTH;
        Sm4CamSlot *fs = &feed->f[slot];
        if (!down_ && !rebirth) {
            fs->ko = pos;
            if (n < max) s.id = (u32)slot, s.pos = pos, out[n++] = s;
        } else {
            // the KO subject: where the fighter was lost until Rebirth, then 0.094 of the way a tick to the platform's end point (the
            // first Rebirth tick it still holds); claim sm4sh.camera.ko-subject
            Vec2 end = rebirth ? x->rebirth_to : pos;
            end.y += cy;
            if (!fs->seen) fs->ko = rebirth ? end : pos;
            if (rebirth && x->status_frame > 0) {
                fs->ko.x += (end.x - fs->ko.x) * 0.094F;
                fs->ko.y += (end.y - fs->ko.y) * 0.094F;
            }
            if (n < max) s.id = (u32)slot + 16u, s.pos = fs->ko, out[n++] = s;
        }
        fs->seen = true;
    }
    return n;
}
