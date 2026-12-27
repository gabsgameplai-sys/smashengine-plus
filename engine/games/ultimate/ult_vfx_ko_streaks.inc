// Ultimate effects: the KO blast's streaks (SYS_DEAD). Included by ult_vfx.c (uses its static helpers); presentation only.
//
// claim ult.vfx.ko-streaks (tier 4, ult30b/ko 547-556, Hero's smash KO of Fox, request log: SYS_DEAD at the blast zone (-179.5, -140), rot z -0.626, size 1.19): the
// emitters line1 / line1_black (ef_cmn_line00) and impact1 / impact1_black / impact2 (ef_cmn_line10) have word 0x8C4 = 0: plain sprites sized in world units by the
// triple at 0x9C0 (20 x 160 .. 30 x 170 units) times the request's size, spread over a box (0x858 / 0x85c, 30 .. 40 units a side) round the request's place, every
// long axis turned by the request's z (the launch angle, mirrored for a launch to the left). The generic path drew them as 5.5-unit dots (key 1 x the 5-unit factor).
static bool ko_emitter(const char *hn, const char *mn)
{
    return !strcmp(hn, "SYS_DEAD") && (!strcmp(mn, "line1") || !strcmp(mn, "line1_black") || !strcmp(mn, "impact1") || !strcmp(mn, "impact1_black") || !strcmp(mn, "impact2"));
}

static bool draw_ko_streaks(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], u32 ei, const UltEffEmitter *m, u32 start, const VfxView *view, VfxDrawList *dl)
{
    if (in->art || in->amb || !ult_ko_old() || getenv("SM_ULTFX_NOKO") || !ko_emitter(p->eff->h[in->handle].name, m->name)) return false;
    if (getenv("SM_ULTFX_EMIT") && !env_has(getenv("SM_ULTFX_EMIT"), m->name)) return true;   // (calibration: one emitter)
    const u8 *d = m->d;
    const u32 life = rd32(d + 0x8B8), count = rd32(d + 0x8BC) ? rd32(d + 0x8BC) : 1;
    if (life == 0 || life > 200 || in->age < start) return true;
    s32 t0 = ult_eff_emitter_tex(p->eff, m, 0);
    if (t0 < 0 || p->grad[t0]) return true;
    const bool black = strstr(m->name, "black") != NULL;
    if (black) return true;   // (the dark backings only darken the frame: the game's show none)
    const bool hair = !strncmp(m->name, "line1", 5);
    // (fit, ult30b/ko 549-556: the game's line1 streaks are hairlines, 0.1 unit wide against the record's 20 x size; the wedges (impact1 / impact2) are white and
    // arrive at +5, not at the request's tick: ours drew both at once, thick and pink)
    if (!hair) start += (u32)envf("SM_ULTFX_KOWD", 4.0F);
    if (in->age < start) return true;
    const f32 size = in->scale / u->unit, bw = rdf(d + 0x9C0), bh = rdf(d + 0x9C4);
    const f32 vx = rdf(d + 0x858), vy = rdf(d + 0x85C);
    const f32 spread = envf("SM_ULTFX_KOSPREAD", 5.0F);   // (fit: the streaks pile up over the first frames, 549 sparse, 552 many)
    const f32 R[3] = { view->inv_view[0][0], view->inv_view[1][0], view->inv_view[2][0] };
    const f32 U[3] = { view->inv_view[0][1], view->inv_view[1][1], view->inv_view[2][1] };
    VfxState st = vfx_state_default();
    st.tex = tex_of(u, p, t0);
    if (!st.tex && u->gpu.tex_create) return true;
    st.blend = d[0x89E] == 1 ? VFX_BLEND_ADD : VFX_BLEND_ALPHA;
    st.flags = 0;
    const u32 n0 = rd32(d + 0x60), n1 = rd32(d + 0x64), n2 = rd32(d + 0x68), n4 = rd32(d + 0x70);
    const f32 rz = in->rot[2] * (3.14159265F / 180.0F), rr = rdf(d + 0x728);
    for (u32 k = 0; k < count; k++) {
        u32 s = in->seed ^ (ei * 0x9E3779B1u) ^ (k * 0x85EBCA6Bu);
        const f32 born = (f32)start + spread * (f32)k / (f32)count;
        const f32 age = (f32)in->age - born;
        if (age < 0.0F || age >= (f32)life) continue;
        const f32 t = age / (f32)life;
        f32 c0[3] = { rdf(d + 0x9A0), rdf(d + 0x9A4), rdf(d + 0x9A8) }, c1[3] = { rdf(d + 0x9B0), rdf(d + 0x9B4), rdf(d + 0x9B8) };
        f32 a0 = rdf(d + 0x9AC), sc[3] = { 1.0F, 1.0F, 1.0F }, av[3] = { a0, a0, a0 };
        if (n0) eval_ckeys(d + 0x3C0, n0, t, c0);
        if (n2) eval_ckeys(d + 0x4C0, n2, t, c1);
        if (n1) eval_ckeys(d + 0x440, n1, t, av);
        if (n4) eval_keys(d + 0x600, n4, t, sc);
        const f32 w = sc[0] * (bw > 0.0F ? bw : 1.0F) * size * envf("SM_ULTFX_KOW", 1.0F) * (hair ? envf("SM_ULTFX_KOHW", 0.07F) : 1.0F), h = sc[1] * (bh > 0.0F ? bh : 1.0F) * size;
        const f32 ox = (rnd01(&s) * 2.0F - 1.0F) * (vx > 0.0F ? vx : 40.0F) * size, oy = (rnd01(&s) * 2.0F - 1.0F) * (vy > 0.0F ? vy : 40.0F) * size;
        const f32 z = rz + (rnd01(&s) - 0.5F) * rr * envf("SM_ULTFX_KORR", 0.3F);
        const f32 cz = cosf(z), sz = sinf(z);
        const f32 kb = envf("SM_ULTFX_KOBASE", 1.0F);   // (1: a streak stands on its scatter point and runs along the turned up axis, 0: centred there)
        u8 prim[4], env[4];
        for (int c = 0; c < 3; c++) prim[c] = u8c(c0[c] * (hair ? 1.0F : in->tint[c])), env[c] = (hair && !black) ? u8c(c1[c]) : prim[c], prim[c] = hair || black ? prim[c] : 255;   // (the wedges are white in the game: the record's purple c1 is the shading of the texture's dark part)
        prim[3] = u8c(av[0] * envf(black ? "SM_ULTFX_KOBA" : "SM_ULTFX_KOA", 1.0F));
        env[3] = 0;
        static const f32 kx[4] = { -1, 1, 1, -1 }, ky[4] = { 1, 1, -1, -1 };
        f32 P[4][3], UV[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
        u8 pr[4][4], en[4][4];
        // (the game's columns are white at the core and the player's colour at the edges: a wider, tinted copy under the white one)
        for (int pass = 1; pass < 2; pass++) {
        const f32 ww = pass ? w : w * envf("SM_ULTFX_KOGLOWW", 2.2F);
        u8 gp[4] = { u8c(c1[0] * in->tint[0]), u8c(c1[1] * in->tint[1]), u8c(c1[2] * in->tint[2]), u8c(av[0] * envf("SM_ULTFX_KOGLOWA", 0.7F)) };
        for (int q = 0; q < 4; q++) {
            const f32 lx = kx[q] * ww * 0.5F, ly = ky[q] * h * 0.5F;
            const f32 rx = ox - sz * h * 0.5F * kb + lx * cz - ly * sz, ry = oy + cz * h * 0.5F * kb + lx * sz + ly * cz;
            for (int a = 0; a < 3; a++) P[q][a] = pos[a] + R[a] * rx + U[a] * ry;
            memcpy(pr[q], pass ? prim : gp, 4), memcpy(en[q], pass ? env : gp, 4);
        }
        uv_quadk(dl, &st, NULL, P, UV, pr, en);
        }
    }
    return true;
}

// The KO blast's turn about z (radians): the victim's last launch, taken as the angle above the horizontal and mirrored with its side (one recording: -0.626 for a
// launch to the left and up at about 36 degrees; a guess that a launch to the right gives the same angle with the other sign).
static f32 ko_rot_z(const World *w, s32 ent)
{
    if (ent < 0 || ent >= w->nentities) return 0.0F;
    const Entity *e = &w->entities[ent];
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) return 0.0F;
    const f32 vx = ult_cext(e)->dlog.speed[0], vy = ult_cext(e)->dlog.speed[1];
    if (vx * vx + vy * vy < 1e-6F) return 0.0F;
    const f32 th = atan2f(vy, fabsf(vx));
    return vx < 0.0F ? -th : th;
}
