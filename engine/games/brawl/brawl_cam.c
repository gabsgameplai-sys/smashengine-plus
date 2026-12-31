// brawl_cam.c — the match camera's inputs from a World (brawl_cam.h).
#include "brawl_cam.h"

#include <string.h>

#include "brawl_cliff.h"
#include "brawl_damage.h"

// ref: Stage::testStageInfoInit 0x8092D6B0 (the block's defaults and the STPM fields it reads), Stage::initCameraParam
// 0x8092D5AC (the order of the block), claim brawl.camera.stage-params.
void brawl_cam_block_from_stage(const Stage *st, const BrawlStageInfo *info, f32 out[BRAWL_CAM_BLOCK_WORDS])
{
    bool have_camera = info->have_camera, have_blast = info->have_blast;
    const f32 *stpm = info->have_stpm_cam ? info->stpm_cam : NULL;
    f32 range[4] = { -200.0F, 200.0F, 200.0F, -230.0F }, dead[4] = { -200.0F, 200.0F, 200.0F, -230.0F };
    if (have_camera) range[0] = st->camera.left, range[1] = st->camera.right, range[2] = st->camera.top, range[3] = st->camera.bottom;
    if (have_blast) dead[0] = st->blast.left, dead[1] = st->blast.right, dead[2] = st->blast.top, dead[3] = st->blast.bottom;
    memcpy(out, range, sizeof range);
    memcpy(out + 4, dead, sizeof dead);
    // STPM entry floats: [0] fov deg (+0x28), [1] min (+0x2C), [2] max (+0x30), [3] tilt deg (+0x34), [4] tilt deg in mode 2 (+0x38),
    // [5] +0x3C, [6] +0x40, [7] bubble (+0x44), [8] +0x48, [9] time scale (+0x4C)
    out[8] = stpm ? stpm[1] : 200.0F;
    out[9] = stpm ? stpm[2] : 1000.0F;
    out[10] = stpm ? stpm[5] : 0.15F;   // (measured: block +0x18 is STPM +0x3C, +0x1C is +0x40; Yoshi's Island 0.1 / 0.2)
    out[11] = stpm ? stpm[6] : 0.2F;
    out[12] = out[13] = out[14] = 0.0F;
    // the stage's camera centre: the position model's CamCntrN (Stage::updateStagePositions copies it into the block at +0x20)
    for (s32 i = 0; i < st->npoints && i < 64; i++)
        if (!strcmp(info->point_name[i], "CamCntrN")) out[12] = st->points[i].pos.x, out[13] = st->points[i].pos.y, out[14] = st->points[i].pos.z;
    out[15] = stpm ? 0.017453292F * stpm[3] : 0.0F;
    out[16] = stpm ? 0.017453292F * stpm[0] : 0.5235988F;
    out[17] = stpm ? stpm[9] : 1.0F;
    out[18] = stpm ? stpm[7] : 1.0F;
}

bool brawl_cam_stage(const World *w, BrawlCamStage *out)
{
    const MatchAssets *a = world_assets(w);
    if (!a || a->stage_game != SM_GAME_BRAWL) return false;
    DataAddr at = a->game_words[SM_GAME_BRAWL][BRAWL_WORD_CAMERA];
    if (!at) return false;
    const u8 *p = data_ptr(world_data(w, SM_GAME_BRAWL), at);
    f32 v[BRAWL_CAM_BLOCK_WORDS];
    for (int i = 0; i < BRAWL_CAM_BLOCK_WORDS; i++) {
        u32 bits = be_u32(p + 4 * i);
        memcpy(&v[i], &bits, 4);
    }
    memset(out, 0, sizeof *out);   // (the other games' variants off: Brawl's own framing)
    memcpy(out->range, v, sizeof out->range);
    memcpy(out->dead, v + 4, sizeof out->dead);
    out->min_dist = v[8], out->max_dist = v[9], out->xz_k = v[10], out->y_k = v[11];
    out->centre[0] = v[12], out->centre[1] = v[13], out->centre[2] = v[14];
    out->tilt = v[15], out->fov = v[16], out->time_scale = v[17], out->bubble = v[18];
    return true;
}

void brawl_cam_feed_reset(BrawlCamFeed *f) { memset(f, 0, sizeof *f); }

static f32 attr_f(const u8 *a, u32 off) { return be_f32(a + off); }

s32 brawl_cam_subjects(const World *w, BrawlCamFeed *feed, BrawlCamSubject *out, s32 max)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->game != SM_GAME_BRAWL || e->kind != SM_KIND_FIGHTER) continue;
        s32 slot = e->fighter.port + 8 * (e->fighter.role == SM_BODY_PARTNER ? 1 : 0);
        if (e->fighter.port < 0 || e->fighter.port >= SM_MAX_PORTS || slot >= BRAWL_CAM_FIGHTERS) continue;
        const BrawlExt *x = brawl_cext(e);
        const BrawlChar *c = brawl_char(w, e);
        if (!c || !c->attr) continue;
        const u8 *attr = data_ptr(world_data(w, SM_GAME_BRAWL), c->attr);
        // ref: soCameraSubject::update 0x807BC220: the extents from the attributes at +0x1F8 (centre y, front, back, top, bottom),
        // mirrored with the facing; the place is the posture's plus the centre's height
        f32 dy = attr_f(attr, 0x1F8), front = attr_f(attr, 0x1FC), back = attr_f(attr, 0x200), top = attr_f(attr, 0x204), bot = attr_f(attr, 0x208);
        bool right = e->posture.facing >= 0;
        BrawlCamSubject s;
        s.left = right ? back : -front, s.right = right ? front : -back, s.top = top, s.bottom = bot;
        Vec2 pos = { e->posture.pos.x, e->posture.pos.y + dy };
        bool down = x->status == BST_DEAD || x->status == BST_STANDBY;
        bool landing = x->status == BST_REBIRTH && !((x->ra_bit[0] >> 16) & 1);   // RA-Bit 16: the platform has arrived
        BrawlCamSlot *fs = &feed->f[slot];
        if (!down && !landing) {
            fs->up = true;
            fs->ko = pos;
            fs->rebirth_ticks = 0;
            if (n < max) {
                s.id = (u32)slot, s.pos = pos;
                out[n++] = s;
            }
        } else {
            // the KO subject: still where the fighter was lost until Rebirth, then it eases to the revival point by 0.094 of
            // the way a tick (the first Rebirth tick it still holds); claim brawl.camera.ko-subject
            if (!fs->seen) fs->ko = pos;   // (first seen already down)
            if (landing) {
                if (fs->rebirth_ticks > 0) {
                    Vec2 end = { x->ra_float[6], x->ra_float[7] + dy };
                    fs->ko.x += (end.x - fs->ko.x) * 0.094F;
                    fs->ko.y += (end.y - fs->ko.y) * 0.094F;
                }
                fs->rebirth_ticks++;
            }
            fs->up = false;
            if (n < max) {
                s.id = (u32)slot + 16u, s.pos = fs->ko;
                out[n++] = s;
            }
        }
        fs->seen = true;
    }
    return n;
}
