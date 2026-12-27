// Ultimate effects: the KO blast's star, confetti and smoke (SYS_DEAD). Included by ult_vfx.c after ult_vfx_ko_streaks.inc (uses its static helpers).
// Presentation only.
//
// claim ult.vfx.ko-star: dead1 / dead1_Center / deadflare1 (word 0x8C4 = 27, 19 on the sparkles: primitive planes) are the comic star at the blast point: the record's
// keys grow it over 16 frames, the game's frames (ult30b/ko 553-557) show it five frames, white, yellow, orange, 20 units across at its widest.
// claim ult.vfx.ko-confetti (guess for the colours and the burst shape; sizes by the rule, the record's 1.0 / 1.5 units a piece): the game's pieces are small red / white / black
// scraps, ours were never drawn (the generic path skips the item texture).
// ult.vfx.ko-smoke: NOT drawn here: the rule (bomb_indirect00 clouds 40 x 60 units a piece) is a white fog the size of the screen against the game (ult30b/ko 556-559 show none): the generic path keeps its 6-unit puffs, claim ult.vfx.ko-smoke-open.
static bool ko33_emitter(const char *hn, const char *mn)
{
    if (strcmp(hn, "SYS_DEAD")) return false;
    return !strcmp(mn, "dead1") || !strcmp(mn, "dead1_Center") || !strcmp(mn, "deadflare1") || !strncmp(mn, "confetti1", 9);
}

static void ko33_quad(VfxDrawList *dl, const VfxState *st, const f32 ct[3], const f32 R[3], const f32 U[3], f32 w, f32 h, f32 rz, const f32 uv[4], u8 prim[4], u8 env[4])
{
    static const f32 kx[4] = { -1, 1, 1, -1 }, ky[4] = { 1, 1, -1, -1 };
    const f32 cz = cosf(rz), sz = sinf(rz);
    f32 P[4][3], UV[4][2] = { { uv[0], uv[1] }, { uv[2], uv[1] }, { uv[2], uv[3] }, { uv[0], uv[3] } };
    u8 pr[4][4], en[4][4];
    for (int q = 0; q < 4; q++) {
        const f32 lx = kx[q] * w * 0.5F, ly = ky[q] * h * 0.5F, rx = lx * cz - ly * sz, ry = lx * sz + ly * cz;
        for (int a = 0; a < 3; a++) P[q][a] = ct[a] + R[a] * rx + U[a] * ry;
        memcpy(pr[q], prim, 4), memcpy(en[q], env, 4);
    }
    uv_quadk(dl, st, NULL, P, UV, pr, en);
}

static bool draw_ko33(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], u32 ei, const UltEffEmitter *m, u32 start, const VfxView *view, VfxDrawList *dl)
{
    if (in->art || in->amb || !ult_ko_old() || getenv("SM_ULTFX_NOKO33") || !ko33_emitter(p->eff->h[in->handle].name, m->name)) return false;
    if (getenv("SM_ULTFX_EMIT") && !env_has(getenv("SM_ULTFX_EMIT"), m->name)) return true;
    const u8 *d = m->d;
    const u32 life = rd32(d + 0x8B8);
    s32 t0 = ult_eff_emitter_tex(p->eff, m, 0);
    if (life == 0 || life > 200 || t0 < 0) return true;
    const f32 size = in->scale / u->unit, bw = rdf(d + 0x9C0), bh = rdf(d + 0x9C4);
    const u32 kind = rd32(d + 0x8C4);
    const f32 R[3] = { view->inv_view[0][0], view->inv_view[1][0], view->inv_view[2][0] };
    const f32 U[3] = { view->inv_view[0][1], view->inv_view[1][1], view->inv_view[2][1] };
    VfxState st = vfx_state_default();
    st.tex = tex_of(u, p, t0);
    if (!st.tex && u->gpu.tex_create) return true;
    st.blend = d[0x89E] == 1 ? VFX_BLEND_ADD : VFX_BLEND_ALPHA;
    st.flags = 0;
    const u32 n0 = rd32(d + 0x60), n1 = rd32(d + 0x64), n2 = rd32(d + 0x68), n4 = rd32(d + 0x70);
    const f32 full[4] = { 0, 0, 1, 1 };
    if (!strncmp(m->name, "dead", 4) && !getenv("SM_ULTFX_KOSTAROLD")) {
        // PB-KOFX (claim ult.vfx.ko-column): dead1 / deadflare1 are the blast's column, not a star: ef_cmn_dead02 is a tall solid column with a jagged top, drawn from the
        // blast point toward the stage, turned by the request's z (the game's frames, movement_mariod_air 484-500: a white core about 45 units wide with the player's colour
        // along its edges, taller than the screen); deadflare1 (ef_cmn_dead01, a soft glow) is the edge colour behind it
        if (!strcmp(m->name, "dead1_Center") || in->age >= life) return true;
        const f32 tt = (f32)in->age / (f32)life;
        f32 sc[3] = { 1.0F, 1.0F, 1.0F };
        if (n4) eval_keys(d + 0x600, n4, tt, sc);
        const bool core = !strcmp(m->name, "dead1");
        if (!core) {   // (ef_cmn_dead01's shape is in its red, which the generic read takes for opaque: the glow uses the column's own sheet, wider)
            for (u32 t = 0; t < p->eff->ntex; t++)
                if (!strcmp(p->eff->tex[t].name, "ef_cmn_dead02")) { st.tex = tex_of(u, p, (s32)t); break; }
        }
        const f32 K = envf("SM_ULTFX_KOCOLK", 33.0F), wv = sc[0] * rdf(core ? d + 0x9C0 : d + 0x9C0 - 0) * (core ? 1.0F : 0.32F) * K * size * (core ? 1.0F : envf("SM_ULTFX_KOCOLG", 1.45F));
        const f32 hv = envf("SM_ULTFX_KOCOLH", 200.0F) * size;
        const f32 z = in->rot[2] * (3.14159265F / 180.0F), cz = cosf(z), sz = sinf(z);
        f32 c0[3] = { rdf(d + 0x9A0), rdf(d + 0x9A4), rdf(d + 0x9A8) }, c1[3] = { rdf(d + 0x9B0), rdf(d + 0x9B4), rdf(d + 0x9B8) }, av[3] = { rdf(d + 0x9AC), 0, 0 };
        if (n0) eval_ckeys(d + 0x3C0, n0, tt, c0);
        if (n2) eval_ckeys(d + 0x4C0, n2, tt, c1);
        if (n1) eval_ckeys(d + 0x440, n1, tt, av);
        u8 prim[4], env[4];
        for (int c = 0; c < 3; c++) prim[c] = core ? 255 : u8c(c1[c] * in->tint[c]), env[c] = core ? u8c(c1[c] * in->tint[c]) : prim[c];
        const f32 ramp = fminf(1.0F, fmaxf(0.0F, ((f32)in->age - envf("SM_ULTFX_KOCOLT", 3.0F)) / 3.0F));
        prim[3] = u8c(ramp * (core ? 1.0F : av[0] * envf("SM_ULTFX_KOCOLGA", 0.5F))), env[3] = 0;
        const f32 ct[3] = { pos[0] + R[0] * (-sz * hv * 0.5F) + U[0] * (cz * hv * 0.5F), pos[1] + R[1] * (-sz * hv * 0.5F) + U[1] * (cz * hv * 0.5F), pos[2] + R[2] * (-sz * hv * 0.5F) + U[2] * (cz * hv * 0.5F) };
        ko33_quad(dl, &st, ct, R, U, wv, hv, z, full, prim, env);
        return true;
    }
    if (!strncmp(m->name, "dead", 4)) {   // the star and its glow
        const int f = (int)in->age - ESIZE_KO_STAR_FIRST;
        f32 wd, rgb[3];
        if (!esize_ko_star(f, &wd, rgb)) return true;
        if (strcmp(m->name, "dead1")) return true;   // (dead1_Center is the same sprite at the same place; deadflare1's glow shows as a flat trapezoid on its sheet: not drawn, divergence ult.vfx.partial)
        // ef_cmn_dead02 is ONE spike of the star (a solid base with a jagged top edge, drawn on a bottom-anchored quad): the star is copies of it turned about the middle
        // (claim ult.vfx.spike-fan's shape). Nine spikes, the first pointing at the launch (the game's longest spike points along it, ult30b/ko 554), lengths 0.65 .. 1.
        const f32 R0 = wd * size * 0.5F * envf("SM_ULTFX_KOSTAR", 1.0F);
        u8 prim[4] = { u8c(rgb[0]), u8c(rgb[1]), u8c(rgb[2]), 255 }, env[4] = { prim[0], prim[1], prim[2], 0 };
        const f32 base = in->koz * 0.0F;   // (the star is not turned by the launch in the frames: the long spike points right-down at 554, which is not the launch's up-left)
        u32 s = in->seed ^ 0x57A2u;
        for (int i = 0; i < 8; i++) {
            const f32 ang = base + 6.2831853F * (f32)i / 8.0F + 0.35F + (rnd01(&s) - 0.5F) * 0.3F, L = R0 * (i == 4 ? 1.0F : 0.45F + 0.4F * rnd01(&s)), bwid = L * envf("SM_ULTFX_KOSPW", 0.5F);
            const f32 ca = cosf(ang), sa = sinf(ang);   // (the spike's axis: up rotated by ang from vertical)
            static const f32 kx[4] = { -1, 1, 1, -1 }, ky[4] = { 1, 1, 0, 0 };
            f32 P[4][3], UV[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
            u8 pr[4][4], en[4][4];
            for (int q = 0; q < 4; q++) {
                const f32 lx = kx[q] * bwid * 0.5F, ly = ky[q] * L, rx = lx * ca - ly * sa, ry = lx * sa + ly * ca;
                for (int a = 0; a < 3; a++) P[q][a] = pos[a] + R[a] * rx + U[a] * ry;
                memcpy(pr[q], prim, 4), memcpy(en[q], env, 4);
            }
            uv_quadk(dl, &st, NULL, P, UV, pr, en);
        }
        return true;
    }
    // particles: radial burst from the blast point; word 0x964 the speed (units a frame, x request size), 0x814 the friction
    const u32 count = rd32(d + 0x7FC) ? rd32(d + 0x7FC) : 1;
    const f32 spd = rdf(d + 0x964), fr = rdf(d + 0x814);
    const bool conf = !strncmp(m->name, "confetti", 8);
    if (in->age < start) return true;
    for (u32 k = 0; k < count; k++) {
        u32 s = in->seed ^ (ei * 0x9E3779B1u) ^ (k * 0x85EBCA6Bu) ^ 0x33C0u;
        const f32 born = (f32)start + 3.0F * (f32)(k % 3) / 3.0F;
        const f32 age = (f32)in->age - born;
        f32 pl = (f32)life * (0.7F + 0.3F * rnd01(&s));
        if (age < 0.0F || age >= pl) continue;
        const f32 t = age / pl;
        f32 c0[3] = { rdf(d + 0x9A0), rdf(d + 0x9A4), rdf(d + 0x9A8) }, c1[3] = { rdf(d + 0x9B0), rdf(d + 0x9B4), rdf(d + 0x9B8) };
        f32 a0 = rdf(d + 0x9AC), sc[3] = { 1.0F, 1.0F, 1.0F }, av[3] = { a0, a0, a0 };
        if (n0) eval_ckeys(d + 0x3C0, n0, t, c0);
        if (n2) eval_ckeys(d + 0x4C0, n2, t, c1);
        if (n1) eval_ckeys(d + 0x440, n1, t, av);
        if (n4) eval_keys(d + 0x600, n4, t, sc);
        const f32 th = 6.2831853F * rnd01(&s), v0 = spd * size * (0.4F + 1.2F * rnd01(&s));
        const f32 dist = v0 * (fr > 0.0F && fr < 1.0F ? (1.0F - powf(1.0F - fr, age)) / fr : age);
        const f32 w = esize_emitter_world(sc[0], bw, size, kind), h = esize_emitter_world(sc[1], bh, size, kind);
        f32 ct[3];
        for (int a = 0; a < 3; a++) ct[a] = pos[a] + R[a] * cosf(th) * dist + U[a] * sinf(th) * dist;
        u8 prim[4], env[4];
        const f32 pick = rnd01(&s);
        f32 col[3] = { c0[0], c0[1], c0[2] };
        if (conf) {   // (guess from ult30b/ko 556-559: red, white and black scraps)
            if (pick < 0.5F) col[0] = 0.9F, col[1] = 0.1F, col[2] = 0.15F;
            else if (pick < 0.85F) col[0] = col[1] = col[2] = 1.0F;
            else col[0] = col[1] = col[2] = 0.05F;
        }
        for (int c = 0; c < 3; c++) prim[c] = u8c(col[c] * in->tint[c]), env[c] = conf ? prim[c] : u8c(c1[c] * in->tint[c]);
        prim[3] = u8c(conf ? fminf(1.0F, (1.0F - t) * 5.0F) : av[0]);
        env[3] = 0;
        ko33_quad(dl, &st, ct, R, U, w, h, 6.2831853F * rnd01(&s) + (conf ? age * 0.3F : 0.0F), full, prim, env);
    }
    return true;
}
