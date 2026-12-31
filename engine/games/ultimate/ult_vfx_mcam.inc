// ult_vfx_mcam.inc — the fighters' motion cameras (PT1230b). Included by ult_vfx.c (uses its UltVfx state); presentation only, never sim state.
//
// Claim ult.camera.motion-camera: a game script's macros::REQ_MOTION_CAMERA(file, bool) plays a camera animation, camera/fighter/<fighter>/c<NN>/<file>.nuanmb
// (one transform track, the camera node gya_camera: its place and turn in the asking fighter's frame turned 90 degrees about y, the facing mirroring x; a camera group with
// FieldOfView in radians). Only Kazuya's scripts ask one (demon.acmd: game_speciallwcatch and its two variants, d03speciallwcatch; game_throwf / b / lw /
// command, e01throw*), each behind the same chain: not VR mode, a one-on-one match (FighterCutInManager::is_one_on_one_including_thrown), the instance
// flag ENABLE_THROW_MOTION_CAMERA on, the status flag SPECIAL_LW_FLAG_ENABLE_MOTION_CAMERA on (the catch: Heaven's Door), DISABLE_THROW_MOTION_CAMERA off.
// The sim drops the request (CameraModule and FighterCutInManager are cosmetic there); this file reads the request where the effects read the scripts and
// tests the chain on the asker's work.

#define MCAM_FRAMES 256u
static s64 rd_s64(const u8 *p)
{
    s64 v;
    memcpy(&v, p, 8);
    return v;
}
typedef struct McamAnim {
    u64 hash;                 // the file's name hash, 0 a free slot
    s32 costume;
    u32 frames;               // 0: not found (tried)
    f32 (*tr)[7];             // per frame: translation x y z, quaternion x y z w
    f32 *fov;                 // per frame: the vertical field of view, radians
} McamAnim;
static McamAnim s_mcam[8];

// The camera group's FieldOfView track (group type 5; float track type 3; compression 1 one float a frame, 2 / 5 one constant), into fov[0 .. n)
static void mcam_read_fov(const u8 *d, u32 sz, f32 *fov, u32 n)
{
    for (u32 f = 0; f < n; f++) fov[f] = 30.0F * 0.017453293F;
    if (sz < 0x48 || memcmp(d + 0x10, "MINA", 4)) return;
    const u32 b = 0x10;
#define RP(o) ((o) + (u32)(s32)rd_s64(d + (o)))
    const u32 gp = RP(b + 0x18), bufp = RP(b + 0x28);
    const u32 gn = (u32)rd_s64(d + b + 0x20);
    for (u32 g = 0; g < gn && gp + g * 24 + 24 <= sz; g++) {
        const u32 go = gp + g * 24;
        if (rd_s64(d + go) != 5) continue;
        const u32 np = RP(go + 8), nn = (u32)rd_s64(d + go + 16);
        for (u32 k = 0; k < nn && np + k * 24 + 24 <= sz; k++) {
            const u32 no = np + k * 24, tp = RP(no + 8), tn = (u32)rd_s64(d + no + 16);
            for (u32 t = 0; t < tn && tp + t * 32 + 32 <= sz; t++) {
                const u32 to = tp + t * 32, nm = RP(to);
                if (nm >= sz || strncmp((const char *)d + nm, "FieldOfView", 12)) continue;
                u32 fl, fc, dof;
                memcpy(&fl, d + to + 8, 4), memcpy(&fc, d + to + 12, 4), memcpy(&dof, d + to + 20, 4);
                const u32 ty = fl & 0xFF, comp = (fl >> 8) & 0xFF;
                if (ty != 3 || bufp + dof + 4 > sz) return;
                for (u32 f = 0; f < n; f++) {
                    const u32 i = comp == 1 ? (f < fc ? f : (fc ? fc - 1 : 0)) : 0;
                    if (bufp + dof + 4 * i + 4 <= sz) memcpy(&fov[f], d + bufp + dof + 4 * i, 4);
                }
                return;
            }
        }
    }
#undef RP
}

static const McamAnim *mcam_anim(const char *fighter, s32 costume, u64 hash)
{
    for (u32 k = 0; k < 8; k++)
        if (s_mcam[k].hash == hash && s_mcam[k].costume == costume) return s_mcam[k].frames ? &s_mcam[k] : NULL;
    McamAnim *m = NULL;
    for (u32 k = 0; k < 8 && !m; k++)
        if (!s_mcam[k].hash) m = &s_mcam[k];
    if (!m) m = &s_mcam[hash % 8], free(m->tr), free(m->fov), memset(m, 0, sizeof *m);
    m->hash = hash, m->costume = costume;
    const UltGame *g = ult_loader();
    if (!g || !g->fs) return NULL;
    u8 *b = NULL;
    u32 sz = 0;
    for (s32 c = costume; c >= 0 && !b; c = c ? 0 : -1) {   // (the costume's folder, else c00)
        char path[160];
        snprintf(path, sizeof path, "camera/fighter/%s/c%02d/#0x%010llx", fighter, c, (unsigned long long)hash);
        b = ult_fs_read(g->fs, path, &sz);
    }
    if (!b) return NULL;
    UltAnim a;
    char err[96];
    if (ult_anim_parse(b, sz, NULL, &a, err, sizeof err)) {
        if (a.ntracks >= 1 && a.t[0].frames) {
            const UltTransformTrack *t = &a.t[0];
            m->frames = t->frames < MCAM_FRAMES ? t->frames : MCAM_FRAMES;
            m->tr = calloc(m->frames, sizeof *m->tr);
            m->fov = calloc(m->frames, sizeof *m->fov);
            if (m->tr && m->fov) {
                for (u32 f = 0; f < m->frames; f++) {
                    m->tr[f][0] = t->v[f][7], m->tr[f][1] = t->v[f][8], m->tr[f][2] = t->v[f][9];
                    for (u32 q = 0; q < 4; q++) m->tr[f][3 + q] = t->v[f][3 + q];
                }
                mcam_read_fov(b, sz, m->fov, m->frames);
            } else m->frames = 0;
        }
        ult_anim_free(&a);
    }
    free(b);
    return m->frames ? m : NULL;
}

static bool mcam_script_has(const Script *sc)
{
    static u32 crc;
    if (!crc) crc = ult_crc32("macros::REQ_MOTION_CAMERA", strlen("macros::REQ_MOTION_CAMERA"));
    if (getenv("SM_ULTFX_NOMOTIONCAM")) return false;
    for (u32 k = 0; k < sc->nwords; k++)
        if (sc->words[k] == crc) return true;
    return false;
}

// The request: its chain tested on the asker (the script walk took the conditions it does not evaluate as true), then the camera starts.
static void mcam_request(UltVfx *u, u64 file, u64 tick, s32 ent, const World *w)
{
    if (!w || ent < 0 || ent >= w->nentities || !file) return;
    const Entity *e = &w->entities[ent];
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) return;
    u32 leaders = 0;   // (one on one: two players' leading bodies)
    for (s32 k = 0; k < w->nentities; k++)
        if (w->entities[k].kind == SM_KIND_FIGHTER && !w->entities[k].link.freed && w->entities[k].fighter.role == 0) leaders++;
    const UltExt *x = ult_cext(e);
    bool en = false, st = false, dis = false;
    (void)ult_wk_get_flag(x, 0x200000EDu, &en);    // FIGHTER_DEMON_INSTANCE_WORK_ID_FLAG_ENABLE_THROW_MOTION_CAMERA
    (void)ult_wk_get_flag(x, 0x21000011u, &st);    // FIGHTER_DEMON_STATUS_SPECIAL_LW_FLAG_ENABLE_MOTION_CAMERA
    (void)ult_wk_get_flag(x, 0x200000EEu, &dis);   // FIGHTER_DEMON_INSTANCE_WORK_ID_FLAG_DISABLE_THROW_MOTION_CAMERA
    static int log_on = -1;
    if (log_on < 0) log_on = getenv("SM_ULTFX_MCAMLOG") != NULL;
    if (log_on) fprintf(stderr, "ultmcam request tick %llu ent %d file 0x%010llx players %u enable %d status %d disable %d\n", (unsigned long long)tick, ent,
                        (unsigned long long)file, leaders, en, st, dis);
    // (the two enable flags are the executable's: the sim never holds them, ult_vfx_cond.c answers them as on for the walk; the disable flag is the work's)
    if (getenv("SM_ULTFX_MCAMWORK") ? (!en || !st) : false) return;
    if (leaders != 2 || dis) return;
    const UltChar *c = ult_char(w, e);
    const s32 port = e->fighter.port;
    const s32 cos = port >= 0 && port < UV_PORTS && u->costume[port] >= 0 ? u->costume[port] : 0;
    if (!c || !c->base.name || !mcam_anim(c->base.name, cos, file)) return;
    u->mcam_on = true, u->mcam_back = false, u->mcam_file = file, u->mcam_tick = tick, u->mcam_ent = ent, u->mcam_costume = cos;
}

// The camera now (VfxGame.camera_motion): eye, interest and vertical field of view in world units / degrees; false when none plays.
// eye / at / fovy_deg come in as the match camera's view and go out as the view to draw. The node's frame is the world's turned 90 degrees about y (its
// x is the world's -z, its z the world's x), mirrored on x by the asker's facing, at the asker's place on every frame: Eden's camera rows of
// sp_demon_dhit 356 .. 408 are the file's frames 0 .. 51 to 0.05 units (eye = place + (lr tz, ty, -tx), the view the node's -z; the last frame held
// one tick). After it the match camera comes back as the game's does, from where the motion camera left it: 6 % of the way a tick (rows 409 .. 414,
// claim ult.camera.motion-camera-return). SM_ULTFX_MCAMBACK: that rate.
static bool uv_camera_motion(void *self, const World *w, f32 eye[3], f32 at[3], f32 *fovy_deg)
{
    UltVfx *u = self;
    if (!w) return false;
    if (!u->mcam_on) {   // (the way back)
        if (!u->mcam_back || w->tick <= u->mcam_back_tick) return false;
        const f32 a = envf("SM_ULTFX_MCAMBACK", 0.06F);
        f32 k = 1.0F;
        for (u64 n = w->tick - u->mcam_back_tick; n > 0 && k > 0.004F; n--) k *= 1.0F - a;
        if (k <= 0.004F || w->tick - u->mcam_back_tick > 400u) {
            u->mcam_back = false;
            return false;
        }
        for (int c = 0; c < 3; c++) eye[c] += (u->mcam_last[0][c] - eye[c]) * k, at[c] += (u->mcam_last[1][c] - at[c]) * k;
        *fovy_deg += (u->mcam_last_fov - *fovy_deg) * k;
        return true;
    }
    if (w->tick < u->mcam_tick || u->mcam_ent < 0 || u->mcam_ent >= w->nentities) return false;
    const Entity *e = &w->entities[u->mcam_ent];
    const UltChar *c = e->kind == SM_KIND_FIGHTER ? ult_char(w, e) : NULL;
    const McamAnim *m = c && c->base.name ? mcam_anim(c->base.name, u->mcam_costume, u->mcam_file) : NULL;
    u64 f = w->tick - u->mcam_tick;
    if (m && f == m->frames && m->frames) f = m->frames - 1;   // (the last frame is held a tick)
    if (!m || f >= m->frames) {
        u->mcam_on = false;
        u->mcam_back = m != NULL, u->mcam_back_tick = w->tick - 1;
        return u->mcam_back ? uv_camera_motion(self, w, eye, at, fovy_deg) : false;
    }
    const f32 *t = m->tr[f], *q = t + 3;
    // (the node's -z is the view, +y its up: q turns (0, 0, -1))
    const f32 fx = -2.0F * (q[0] * q[2] + q[3] * q[1]), fy = -2.0F * (q[1] * q[2] - q[3] * q[0]), fz = -(1.0F - 2.0F * (q[0] * q[0] + q[1] * q[1]));
    const f32 lr = e->posture.facing < 0 ? -1.0F : 1.0F;
    eye[0] = e->posture.pos.x + lr * t[2], eye[1] = e->posture.pos.y + t[1], eye[2] = e->posture.pos.z - t[0];
    at[0] = eye[0] + lr * fz * 10.0F, at[1] = eye[1] + fy * 10.0F, at[2] = eye[2] - fx * 10.0F;
    *fovy_deg = m->fov[f] * 57.29578F;
    if (getenv("SM_ULTFX_MCAMLOG"))
        fprintf(stderr, "ultmcam tick %llu frame %llu eye %.3f %.3f %.3f at %.3f %.3f %.3f fov %.3f\n", (unsigned long long)w->tick, (unsigned long long)f, (double)eye[0], (double)eye[1],
                (double)eye[2], (double)at[0], (double)at[1], (double)at[2], (double)*fovy_deg);
    memcpy(u->mcam_last[0], eye, sizeof u->mcam_last[0]), memcpy(u->mcam_last[1], at, sizeof u->mcam_last[1]), u->mcam_last_fov = *fovy_deg;
    return true;
}
