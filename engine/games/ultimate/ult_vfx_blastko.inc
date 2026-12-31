// ULT-BLASTKO: the blast-zone KO's parts that are not SYS_DEAD's emitters. Included by ult_vfx.c (uses its static helpers); presentation only.
//
// The common Dead init (lua2cpp_common sub_dead_uniq_process_init, the area-out branch; claim ult.dead.blast-parts) does, on the KO's tick:
//   Effect.req(sys_dead, the blast point, (0, 0, rot z), size)          -> the evaluator draws the set (ult_vfx_common.inc ult_ko_old: no hand-fitted draw)
//   set_rgb_partial_last(get_effect_team_color(team colour, dead_effect_color))   -> the port's colour (ult_lua_nat.c n_fu_team_color)
//   request_post_effect_line_parallel_2d(dead_area_out, (sin r, -cos r x 16/9), (-sin r, cos r x 16/9), (0.5, 1.5), (0.5, 1.5), true, 4, 1)
//                                                                       -> ko_lines below: thin parallel screen lines along the blast for four frames
//   Camera.req_quake(sub_get_dead_quake_kind(CAMERA_QUAKE_KIND_L))      -> ult_ko_shake below: the camera's shake
// The lines and the shake are measured from the game's frames and cameras (tools/sidebyside.py captures, tick by tick: movement_mariod_air 479-530,
// sp_captain_ko_fs70 393-444, sp_captain_ko_us110 385-436); the post effect's own parameters (dead_area_out) and the quake table (kind L) were not found
// in the extracted data, so both are tables / fits of those frames (claims ult.vfx.ko-lines, ult.vfx.ko-shake).

// The youngest KO blast standing (a request of SYS_DEAD's handle, not the stage's or a weapon's), or NULL.
static const UvInst *ko_latest(const UltVfx *u)
{
    const UvInst *best = NULL;
    for (u32 i = 0; i < UV_INST; i++) {
        const UvInst *in = &u->inst[i];
        if (!in->used || in->amb || in->art || in->handle < 0) continue;
        const UvPkg *p = &u->pkg[in->pkg];
        if (!p->eff || strcmp(p->eff->h[in->handle].name, "SYS_DEAD")) continue;
        if (!best || in->age < best->age) best = in;
    }
    return best;
}

// The camera's quakes (claim ult.vfx.quake-curves): every kind's shake is the game's own curve, camera/system/<kind>/model.nuanmb (its one bone's x and y
// translation per frame), times a scale that grows with the camera's distance. Measured on the game's cameras (tools/sidebyside.py cam.txt: each row's
// eye-and-interest mean against the mean of its neighbours, correlated with the curve's same residual): kind S in sp_donkey_ground (r 0.999) and sp_cloud_hit
// (0.992), kind L in movement_mariod_air, sp_captain_ko_us110, sp_captain_ko_fs70, hits_smash_150 and ko_sd_walkoff (0.98 .. 0.999; a KO's quake is kind L).
// The scale per curve unit at camera distances 93 .. 370: 0.0705, 0.0781, 0.110, 0.162, 0.154 / 0.162, 0.169, which 0.0197 + 0.000529 x d fits within 5%
// once the distance past camera_melee_parameter's camera_quake_decrease_start_distance (250) counts camera_quake_decrease_coefficient (0.35) of itself.
// The curve's small pitch turn (its rotation track) is not applied: the eye and the interest move together (main.c).
enum { UQ_KINDS = 14 };
// CAMERA_QUAKE_KIND_* (lua_const): 1 KS / KEEPSMALL, 2 S_HALF, 3 S, 4 KM, 5 M, 6 KL, 7 L, 8 KXL, 9 XL, 10 POW_BLOCK, 11 KNOCKOUT, 12 DOLLY_STAGE, 13 XXL
static const char *const kQuakeDir[UQ_KINDS] = { NULL, "s_loop", "s_half", "s", "m_loop", "m", "l_loop", "l", "xl_loop", "xl", "pow_block", "knockout",
                                                 "l_dolly_stadium", "xxl" };
static bool quake_loops(u32 kind) { return kind == 1u || kind == 4u || kind == 6u || kind == 8u; }
#define UQ_FRAMES 256u
static struct { bool tried; u32 n[UQ_KINDS]; f32 (*xy)[2]; } s_qc;   // (xy: UQ_KINDS x UQ_FRAMES; read once a run, presentation only)

static void quake_curves_load(void)
{
    s_qc.tried = true;
    const UltGame *g = ult_loader();
    if (!g || !g->fs || getenv("SM_ULTFX_NOQUAKES")) return;
    s_qc.xy = calloc((size_t)UQ_KINDS * UQ_FRAMES, sizeof *s_qc.xy);
    if (!s_qc.xy) return;
    for (u32 k = 1; k < UQ_KINDS; k++) {
        char path[96], err[96];
        snprintf(path, sizeof path, "camera/system/%s/model.nuanmb", kQuakeDir[k]);
        u32 sz = 0;
        u8 *b = ult_fs_read(g->fs, path, &sz);
        UltAnim a;
        if (b && ult_anim_parse(b, sz, NULL, &a, err, sizeof err)) {
            if (a.ntracks >= 1) {
                const UltTransformTrack *t = &a.t[0];
                s_qc.n[k] = t->frames < UQ_FRAMES ? t->frames : UQ_FRAMES;
                for (u32 f = 0; f < s_qc.n[k]; f++) s_qc.xy[k * UQ_FRAMES + f][0] = t->v[f][7], s_qc.xy[k * UQ_FRAMES + f][1] = t->v[f][8];
            }
            ult_anim_free(&a);
        }
        free(b);
    }
}

// The curve's offset of kind `kind` at `frame` (a loop kind wraps), false past its end or without the file.
static bool quake_at(u32 kind, u64 frame, f32 out[2])
{
    if (!s_qc.tried) quake_curves_load();
    if (!s_qc.xy || kind == 0 || kind >= UQ_KINDS || !s_qc.n[kind]) return false;
    const u32 n = s_qc.n[kind];
    if (quake_loops(kind)) frame %= n;
    else if (frame >= n) return false;
    out[0] = s_qc.xy[kind * UQ_FRAMES + frame][0], out[1] = s_qc.xy[kind * UQ_FRAMES + frame][1];
    return true;
}

static f32 quake_scale(f32 dist)
{
    const f32 d = dist > 1.0F ? dist : 120.0F;   // (no camera distance handed over: a usual close one)
    const f32 de = d <= 250.0F ? d : 250.0F + (d - 250.0F) * 0.35F;
    return 0.0197F + 0.000529F * de;
}

// A script's request (macros::QUAKE kind, QUAKE_STOP kind): a new quake replaces the one playing unless that one is a bigger kind still running
// (a KO's L is not cut by an S); QUAKE_STOP ends its kind.
static void quake_request(UltVfx *u, u32 kind, bool stop, u64 tick, s32 ent, const World *w)
{
    if (stop) {
        if (u->quake_on && u->quake_kind == kind) u->quake_on = false;
        return;
    }
    if (kind == 0 || kind >= UQ_KINDS) return;
    f32 o[2];
    if (u->quake_on && u->quake_kind > kind && w && w->tick >= u->quake_tick && quake_at(u->quake_kind, w->tick - u->quake_tick + 1u, o)) return;
    u->quake_on = true, u->quake_kind = kind, u->quake_tick = tick, u->quake_ent = ent;
    u->quake_motion = w && ent >= 0 && ent < w->nentities ? ult_cext(&w->entities[ent])->motion : 0;
}

static bool uv_camera_shake(void *self, const World *w, f32 dist_ref, f32 out[2])
{
    UltVfx *u = self;
    static int off = -1, offs = -1;
    if (off < 0) off = getenv("SM_ULTFX_NOKOSHAKE") != NULL;
    if (offs < 0) offs = getenv("SM_ULTFX_NOQUAKES") != NULL;
    f32 c[2];
    bool on = false;
    // (a KO blast's quake, kind L on the blast's age: the blast's request is Camera.req_quake, claim ult.dead.blast-parts; it wins over a script's)
    const UvInst *in = off ? NULL : ko_latest(u);
    if (in) on = quake_at(7u, in->age, c);
    if (!on && !offs && u->quake_on && w && w->tick >= u->quake_tick) {
        // (a loop kind ends with its asker's motion too, should a QUAKE_STOP never come: a status left early)
        if (quake_loops(u->quake_kind) && u->quake_ent >= 0 && u->quake_ent < w->nentities && ult_cext(&w->entities[u->quake_ent])->motion != u->quake_motion)
            u->quake_on = false;
        else on = quake_at(u->quake_kind, w->tick - u->quake_tick + 1u, c);
    }
    if (!on) return false;
    const f32 k = quake_scale(dist_ref);
    out[0] = c[0] * k, out[1] = c[1] * k;   // (the game's world axes are the app's: tools/sidebyside.py hands the captured camera over as it is)
    static int log_on = -1;   // (research aid: SM_ULTFX_QUAKELOG=1 prints each offset)
    if (log_on < 0) log_on = getenv("SM_ULTFX_QUAKELOG") != NULL;
    if (log_on && w) fprintf(stderr, "ultquake tick %u kind %u from %u dist %.1f -> %.3f %.3f\n", (unsigned)w->tick, in ? 7u : u->quake_kind, in ? 0u : (unsigned)u->quake_tick, dist_ref, out[0], out[1]);
    return true;
}

// claim ult.vfx.ko-lines: dead_area_out, the screen's parallel lines. In the game's frames they stand on the four frames from the request's (ages 0 .. 3),
// about 60 at a time (by eye), new places every frame, in two bands either side of the screen's centre 0.5 to 1.5 half-heights from it (the call's (0.5, 1.5):
// the middle of the screen, where the column is, has none; a bottom KO's vertical lines fill x 0 .. 690 and 1230 .. 1920), 1 to 3 pixels wide at 1080 lines (by eye), white at alpha 0.25 .. 0.7 at their brightest point and clear at their ends,
// each the screen's whole length, along the call's direction (sin r, -cos r x 16 / 9 in the screen's -1 .. 1 frame: the blast's own axis as drawn, the
// column's). Drawn here as quads a short way in front of the eye, over everything (no depth test), additive.
#define KO_LINES_FRAMES 4u
#define KO_LINES_N 60u
static void ko_lines(UltVfx *u, UvPkg *p, const UvInst *in, const VfxView *view, VfxDrawList *dl)
{
    static int off = -1;
    if (off < 0) off = getenv("SM_ULTFX_NOKOLINES") != NULL;
    if (off || in->age >= KO_LINES_FRAMES || view->proj[0] != 0.0F || view->proj[3] <= 0.0F || view->proj[1] <= 0.0F) return;
    const f32 R[3] = { view->inv_view[0][0], view->inv_view[1][0], view->inv_view[2][0] };
    const f32 U[3] = { view->inv_view[0][1], view->inv_view[1][1], view->inv_view[2][1] };
    const f32 F[3] = { -view->inv_view[0][2], -view->inv_view[1][2], -view->inv_view[2][2] };
    const f32 E[3] = { view->inv_view[0][3], view->inv_view[1][3], view->inv_view[2][3] };
    // (the blast's axis in the world, up turned by the request's z, then on the screen through the camera's axes: the column's direction as drawn)
    const f32 rz = in->rot[2] * 0.017453293F;
    const f32 wd[3] = { -sinf(rz), cosf(rz), 0.0F };
    f32 dx = wd[0] * R[0] + wd[1] * R[1] + wd[2] * R[2], dy = wd[0] * U[0] + wd[1] * U[1] + wd[2] * U[2];
    const f32 dl2 = sqrtf(dx * dx + dy * dy);
    if (dl2 < 1e-4F) return;
    dx /= dl2, dy /= dl2;
    const f32 D = 10.0F;   // (any depth in front of the near plane: the quads are sized in the screen's terms)
    const f32 hh = D / view->proj[3], hw = D / view->proj[1];   // (half the view's height and width at that depth)
    const f32 px = 2.0F * hh / 1080.0F;   // (one pixel of a 1080-line frame: the lines keep their share of the screen at any size)
    const f32 L = 1.2F * sqrtf(hh * hh + hw * hw);   // (longer than the screen's diagonal half: every line crosses the whole view)
    VfxState st = vfx_state_default();
    st.tex = 0;
    st.blend = VFX_BLEND_ADD;
    st.flags = 0;
    (void)u, (void)p;
    u32 s = in->seed ^ 0xB1A57u ^ (in->age * 0x9E3779B1u);
    const f32 nx = -dy, ny = dx;   // (across the lines)
    for (u32 k = 0; k < KO_LINES_N; k++) {
        const f32 o = (k & 1u ? 1.0F : -1.0F) * (0.5F + rnd01(&s)) * hh;   // (the call's (0.5, 1.5): 0.5 to 1.5 half-heights either side of the screen's centre)
        const f32 w = (0.5F + rnd01(&s)) * 2.0F * px * 0.5F;   // (half its width: 1 .. 3 pixels across)
        const f32 a = 0.25F + 0.45F * rnd01(&s);
        const f32 sl = (rnd01(&s) - 0.5F) * L;   // (where its brightest part lies along it)
        // (two quads, from each end (clear) to its brightest point (alpha a): the game's lines fade out along their length)
        const f32 cx = nx * o + dx * sl, cy = ny * o + dy * sl;
        for (int h = 0; h < 2; h++) {
            f32 P[4][3], UV[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
            u8 pr[4][4], en[4][4];
            const f32 e = h ? L : -L;
            const f32 lx[4] = { -w, w, w, -w }, ly[4] = { 0.0F, 0.0F, e, e };
            for (int q = 0; q < 4; q++) {
                const f32 sx = cx + nx * lx[q] + dx * ly[q], sy = cy + ny * lx[q] + dy * ly[q];
                for (int c = 0; c < 3; c++) P[q][c] = E[c] + F[c] * D + R[c] * sx + U[c] * sy;
                pr[q][0] = pr[q][1] = pr[q][2] = 255, pr[q][3] = q < 2 ? (u8)(a * 255.0F) : 0;
                memcpy(en[q], pr[q], 4);
            }
            uv_quadk(dl, &st, NULL, P, UV, pr, en);
        }
    }
}
