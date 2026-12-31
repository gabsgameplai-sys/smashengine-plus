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

// claim ult.vfx.ko-shake: the camera's offset (world units at the game's distance of 168, x right and y up) by the blast's age, the translation of the
// game's eye and interest against a straight line through the frames before and after the shake (movement_mariod_air: the request at 481, the shake from
// 483 to 501; the interest moves 1.1 to 1.2 x the eye, a small turn, taken here as the eye's and the interest's mean). Ages 0 and 1: none.
static const f32 kKoShake[][2] = {
    { -0.047F, -0.502F }, { 0.367F, 0.135F }, { -0.406F, 0.263F }, { -0.322F, -0.461F }, { 0.274F, -0.199F }, { -0.111F, 0.276F },
    { -0.483F, -0.159F }, { -0.045F, -0.445F }, { 0.178F, -0.029F }, { -0.202F, 0.147F }, { -0.344F, -0.201F }, { -0.025F, -0.345F },
    { 0.002F, -0.290F }, { -0.050F, 0.088F }, { -0.197F, -0.058F }, { -0.075F, -0.210F }, { 0.101F, -0.145F }, { 0.116F, 0.007F }, { 0.030F, 0.054F },
};
#define KO_SHAKE_FIRST 2u
#define KO_SHAKE_DIST 168.0F

// PT1230 (claim ult.vfx.quake-s): a script's quake of kind S (CAMERA_QUAKE_KIND_S, the scripts' commonest: Donkey Kong's ground pound, Link's forward tilt), the
// camera's vertical offset in world units by the frames after its request: the mean of the game's eye and interest against the frames before and after
// (sp_donkey_ground 643 .. 665, the loop's second slap; its first, 632 .. 642, the same to 0.001 until the second cuts it; sp_cloud_hit's the same shape at
// another distance, so it is not scaled with the camera's distance). Frames 2 and 15 lacked a game frame: 2 from the first slap's, 15 between its neighbours.
static const f32 kQuakeS[] = {
    -0.198F, 0.062F, 0.102F, -0.111F, -0.092F, 0.076F, 0.073F, -0.025F, -0.042F, 0.033F, 0.067F, 0.011F, -0.034F, -0.015F, 0.002F, 0.018F, 0.001F, -0.009F,
    -0.004F, 0.003F, 0.003F, 0.001F,
};

static bool uv_camera_shake(void *self, const World *w, f32 dist_ref, f32 out[2])
{
    UltVfx *u = self;
    static int off = -1, offs = -1;
    if (off < 0) off = getenv("SM_ULTFX_NOKOSHAKE") != NULL;
    if (offs < 0) offs = getenv("SM_ULTFX_NOQUAKES") != NULL;
    if (off) return false;
    // (a KO's or an L quake's shake wins: kind S is the smaller; SM_ULTFX_NOQUAKES=1: none of kind S)
    bool big = false;
    {
        const UvInst *k = ko_latest(u);
        if (k && k->age >= KO_SHAKE_FIRST && k->age - KO_SHAKE_FIRST < sizeof kKoShake / sizeof kKoShake[0]) big = true;
        if (u->quake_on && w && w->tick >= 1 && w->tick - 1 >= u->quake_tick && w->tick - 1 - u->quake_tick - KO_SHAKE_FIRST < sizeof kKoShake / sizeof kKoShake[0]) big = true;
    }
    if (!big && !offs && u->quake_s_on && w && w->tick >= u->quake_s_tick + 1u) {
        const u64 a = w->tick - u->quake_s_tick - 1u;
        if (a < sizeof kQuakeS / sizeof kQuakeS[0]) { out[0] = 0.0F, out[1] = kQuakeS[a]; (void)dist_ref; return true; }
    }
    const UvInst *in = ko_latest(u);
    u32 age = in ? in->age : 0;
    // PT1221 (claim ult.vfx.script-quake): a script's quake of kind L, when no KO blast shakes: the same table on the world's clock from its request
    // (the KO's request is Camera.req_quake of kind L too: claim ult.dead.blast-parts)
    if ((!in || in->age < KO_SHAKE_FIRST || in->age - KO_SHAKE_FIRST >= sizeof kKoShake / sizeof kKoShake[0]) && u->quake_on && w && w->tick >= 1 && w->tick - 1 >= u->quake_tick)
        in = NULL, age = (u32)(w->tick - 1 - u->quake_tick);
    else if (!in) return false;
    if (age < KO_SHAKE_FIRST || age - KO_SHAKE_FIRST >= sizeof kKoShake / sizeof kKoShake[0]) return false;
    // (a shake of the same size on the screen at any distance: the game's table is the one camera distance it was measured at)
    const f32 k = dist_ref > 1.0F ? dist_ref / KO_SHAKE_DIST : 1.0F;
    const f32 *s = kKoShake[age - KO_SHAKE_FIRST];
    out[0] = s[0] * k, out[1] = s[1] * k;   // (the game's world axes are the app's: tools/sidebyside.py hands the captured camera over as it is)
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
