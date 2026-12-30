// Ultimate effects: the blasters' muzzle effects (FOX_/FALCO_/WOLF_BLASTER_SHOT) drawn the way the game builds them. Included by ult_vfx.c before
// draw_emitter; presentation only. Claims ult.vfx.w33a-*.
//
// What the game draws (sp_fox_blaster 351-356, round 32d's frames): a purple glow behind the barrel's tip; a thin ring that stands across the barrel (a white rim, a
// soft purple halo, a faintly filled inside) opening from nothing to about 17 units across and drifting forward; and the burst "shot1", a flipbook of three sprites
// (ef_<owner>_shot00 is a 3-cell sheet: a spiky fan, a narrower flame, a thin spike) drawn on planes that all contain the barrel's axis, the sprite's top forward,
// its base at the barrel: fan at ages 1-2, flame at 3, spike at 4. The old path drew the ring's disc mesh with a uv that samples nothing and the burst from a
// 1-cell reading of the sheet. Here the sheet's cells are read as such and the planes / ring are built directly. Sizes, colours and drift are fits by eye against
// the frames (tier 4 for the structure, tier 2 for the numbers: SM_ULTFX_W33A=name:value,... overrides).

static f32 blaster_k(const char *name, f32 dflt)
{
    const char *s = getenv("SM_ULTFX_W33A");
    while (s && *s) {
        const size_t n = strcspn(s, ":");
        if (strlen(name) == n && !strncmp(s, name, n)) return (f32)atof(s + n + 1);
        s = strchr(s, ',');
        if (s) s++;
    }
    return dflt;
}

static s32 blaster_find_tex(const UvPkg *p, const char *prefix)
{
    for (u32 i = 0; i < p->eff->ntex; i++)
        if (!strncmp(p->eff->tex[i].name, prefix, strlen(prefix))) return (s32)i;
    return -1;
}

static const UltEffEmitter *blaster_emitter(const UvPkg *p, s32 si, const char *name)
{
    for (u32 k = 0; k < p->eff->set[si].count; k++) {
        const UltEffEmitter *e = &p->eff->em[p->eff->set[si].first + k];
        if (!strcmp(e->name, name)) return e;
    }
    return NULL;
}

// A flat quad of plane axis A: base centre B, length L along F, half width hw; cell c of n in its sheet (u), top of the sprite forward.
static void blaster_sprite(VfxDrawList *dl, const VfxState *st, const f32 B[3], const f32 F[3], const f32 A[3], f32 L, f32 hw, u32 c, u32 n, const u8 col[4])
{
    f32 P[4][3], UV[4][2];
    u8 pr[4][4], en[4][4] = { { 0 } };
    const f32 u0 = (f32)c / (f32)n, u1 = (f32)(c + 1) / (f32)n;
    const f32 sx[4] = { -1, 1, 1, -1 }, sl[4] = { 1, 1, 0, 0 };   // (tip, tip, base, base)
    for (int q = 0; q < 4; q++) {
        for (int a = 0; a < 3; a++) P[q][a] = B[a] + F[a] * L * sl[q] + A[a] * hw * sx[q];
        UV[q][0] = sx[q] < 0 ? u0 : u1, UV[q][1] = sl[q] > 0 ? 0.0F : 1.0F;
        memcpy(pr[q], col, 4);
    }
    vfx_dl_quad(dl, st, P, UV, pr, en);
}

// A ring of radius r and half width hw standing in the plane of U and S (across F), centred at C: `n` bands from the inside out with their own alpha each.
static void blaster_ring(VfxDrawList *dl, const VfxState *st, const f32 C[3], const f32 U[3], const f32 S[3], f32 r, f32 hw, const f32 col[3], f32 alpha)
{
    enum { M = 40 };
    f32 P[4][3], UV[4][2] = { { 0.5F, 0.5F }, { 0.5F, 0.5F }, { 0.5F, 0.5F }, { 0.5F, 0.5F } };
    u8 pr[4][4], en[4][4] = { { 0 } };
    for (u32 j = 0; j < M; j++) {
        const f32 t0 = 6.2831853F * (f32)j / (f32)M, t1 = 6.2831853F * (f32)(j + 1) / (f32)M;
        const f32 tt[4] = { t0, t1, t1, t0 }, rr[4] = { r + hw, r + hw, r - hw, r - hw };
        for (int q = 0; q < 4; q++) {
            for (int a = 0; a < 3; a++) P[q][a] = C[a] + rr[q] * (U[a] * cosf(tt[q]) + S[a] * sinf(tt[q]));
            pr[q][0] = u8c(col[0]), pr[q][1] = u8c(col[1]), pr[q][2] = u8c(col[2]), pr[q][3] = u8c(alpha);
        }
        vfx_dl_quad(dl, st, P, UV, pr, en);
    }
}

// A filled disc / glow: the radial texture (ef_cmn_grade00) over a quad of half size r facing U / S, or a flat disc when `radial` is false (centre uv).
static void blaster_glow(VfxDrawList *dl, const VfxState *st, const f32 C[3], const f32 X[3], const f32 Y[3], f32 r, const f32 col[3], f32 alpha)
{
    f32 P[4][3], UV[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
    u8 pr[4][4], en[4][4] = { { 0 } };
    const f32 sx[4] = { -1, 1, 1, -1 }, sy[4] = { -1, -1, 1, 1 };
    for (int q = 0; q < 4; q++) {
        for (int a = 0; a < 3; a++) P[q][a] = C[a] + r * (X[a] * sx[q] + Y[a] * sy[q]);
        pr[q][0] = u8c(col[0]), pr[q][1] = u8c(col[1]), pr[q][2] = u8c(col[2]), pr[q][3] = u8c(alpha);
    }
    vfx_dl_quad(dl, st, P, UV, pr, en);
}

// An emitter's constant colour 0 (0x9A0) or colour 1 (0x9B0), as displayed (encoded: claim ult.vfx.colour-display); `dflt` when the set has no such emitter.
// The muzzle's colours come from its own records (claim ult.vfx.blaster-muzzle-colour): Fox's ring is a near-white rim (colour 0) round a violet halo
// (colour 1), Falco's a white rim round a green one, his glow and burst cyan where Fox's are violet and pink.
static void blaster_rec_col(const UltEffEmitter *e, u32 which, const f32 dflt[3], f32 out[3])
{
    for (int c = 0; c < 3; c++) {
        const f32 v = e ? rdf(e->d + (which ? 0x9B0 : 0x9A0) + 4 * c) : -1.0F;
        out[c] = e && !getenv("SM_ULTFX_BLASTERFIXCOL") ? powf(fmaxf(v, 0.0F), 1.0F / 2.2F) : dflt[c];
    }
}

// The muzzle: drawn once per instance (from the set's first emitter); true = every emitter of the set is handled here.
static bool blaster_muzzle(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], u32 ei, const VfxView *view, VfxDrawList *dl)
{
    if (in->art || in->amb || !s_ax_ok || !wdir_muzzle(p->eff->h[in->handle].name)) return false;
    if (ei != 0) return true;
    const s32 si = in->set;
    const bool wolf = !strcmp(p->eff->h[in->handle].name, "WOLF_BLASTER_SHOT");
    const UltEffEmitter *shot = blaster_emitter(p, si, "shot1"), *ring = blaster_emitter(p, si, "ring1");
    const s32 ts = shot ? ult_eff_emitter_tex(p->eff, shot, 0) : -1, tg = blaster_find_tex(p, "ef_cmn_grade00");
    const f32 k = (in->scale / u->unit) * blaster_k("unit", 1.0F);
    const f32 F[3] = { s_ax[1][0], s_ax[1][1], s_ax[1][2] }, Uu[3] = { s_ax[0][0], s_ax[0][1], s_ax[0][2] }, S[3] = { s_ax[2][0], s_ax[2][1], s_ax[2][2] };
    // Fox's and Falco's muzzles show one tick after the request's record (sp_fox_ground 350 / sp_falco_blaster 327: nothing in the game's frame, the
    // spike and crescent on the next): the tables below are the game's pictures from its first visible frame (claim ult.vfx.blaster-muzzle-colour).
    // Wolf's already starts a tick late in ours (claim ult.vfx.w33a-muzzle-flipbook) and keeps its age.
    const u32 lag = wolf || getenv("SM_ULTFX_BLASTERNOLAG") ? 0u : 1u;
    if (in->age < lag) return true;
    const u32 age = in->age - lag;
    if (age > 7) return true;
    const f32 big = wolf ? blaster_k("wolf", 1.2F) : 1.0F;
    const u32 ai = wolf ? age + 1 : age;   // (Wolf's burst starts as the fan: the game's first frame is Fox's age 1)
    VfxState st = vfx_state_default();
    st.blend = VFX_BLEND_ADD;
    // the glow behind the tip (flere2 / flere1: ef_cmn_grade00), purple
    if (tg >= 0) {
        VfxState sg = st;
        sg.tex = tex_of(u, p, tg);
        if (sg.tex || !u->gpu.tex_create) {
            static const f32 ga[8] = { 0.7F, 0.9F, 0.6F, 0.35F, 0.15F, 0.05F, 0, 0 };
            static const f32 gfit[3] = { 0.62F, 0.22F, 1.0F };   // (Fox's, by eye: the fallback)
            f32 gc[3];
            blaster_rec_col(blaster_emitter(p, si, wolf ? "flere1" : "flere2"), 1, gfit, gc);
            f32 C[3];
            for (int c = 0; c < 3; c++) C[c] = pos[c] + F[c] * blaster_k("gdist", 2.0F) * k * big;
            const f32 R[3] = { view->inv_view[0][0], view->inv_view[1][0], view->inv_view[2][0] }, U2[3] = { view->inv_view[0][1], view->inv_view[1][1], view->inv_view[2][1] };
            blaster_glow(dl, &sg, C, R, U2, blaster_k("gr", 8.0F) * k * big, gc, ga[age] * blaster_k("ga", 0.8F));
        }
    }
    // the ring (Fox / Falco): opens over ages 0-2, drifts forward, its rim stays white and goes blue at the end
    if (ring && tg >= 0) {
        VfxState sr = st;
        sr.tex = tex_of(u, p, tg);
        if (sr.tex || !u->gpu.tex_create) {
            static const f32 rr[8] = { 2.5F, 8.0F, 9.0F, 9.6F, 10.0F, 10.2F, 10.3F, 10.3F }, rd[8] = { 1.0F, 3.0F, 5.0F, 7.0F, 9.0F, 11.0F, 12.5F, 14.0F };
            static const f32 ra[8] = { 0.3F, 1.0F, 1.0F, 0.9F, 0.6F, 0.3F, 0.1F, 0 };
            f32 C[3];
            for (int c = 0; c < 3; c++) C[c] = pos[c] + F[c] * (blaster_k("rbase", 4.0F) + rd[age] * blaster_k("drift", 0.0F)) * k;   // (round the burst's base, the barrel's tip: sp_falco_blaster 329-331)
            const f32 R = rr[age] * blaster_k("rr", 0.7F) * k, al = ra[age];
            static const f32 wfit[3] = { 1.0F, 0.95F, 1.0F }, hfit[3] = { 0.42F, 0.3F, 1.0F }, ffit[3] = { 0.42F, 0.15F, 0.9F };
            f32 white[3], halo[3], fill[3];
            blaster_rec_col(ring, 0, wfit, white), blaster_rec_col(ring, 1, hfit, halo), blaster_rec_col(ring, 1, ffit, fill);
            const f32 blue[3] = { 0.5F * (white[0] + halo[0]), 0.5F * (white[1] + halo[1]), 0.5F * (white[2] + halo[2]) };   // (the rim's late tint, half way to the halo)
            const f32 *rim = age >= 4 ? blue : white;
            const f32 tl = blaster_k("tilt", 60.0F) * 0.01745329F;
            f32 St[3];
            for (int c = 0; c < 3; c++) St[c] = S[c] * cosf(tl) + F[c] * sinf(tl);   // (the ring's plane turned about the up axis toward the camera)
            blaster_ring(dl, &sr, C, Uu, St, R + 1.3F * k, 1.3F * k, halo, 0.30F * al);   // (the outer halo)
            blaster_ring(dl, &sr, C, Uu, St, R, 0.4F * k, rim, al);   // (the rim)
            blaster_ring(dl, &sr, C, Uu, St, R * 0.5F, R * 0.5F, fill, 0.16F * al);   // (the inside)
        }
    }
    // the burst: the flipbook's planes (fan at 1-2, flame at 3, spike at 4+), all through the barrel's axis
    if (shot && ts >= 0 && ai <= 5) {
        VfxState ss = st;
        ss.tex = tex_of(u, p, ts);
        if (ss.tex || !u->gpu.tex_create) {
            const u32 cells = p->cells[ts] ? p->cells[ts] : 1;
            const u32 cell = ai == 0 ? 2u : ai <= 2 ? 0u : ai == 3 ? 1u : 2u;
            static const f32 Lf[6] = { 22, 17.5F, 26, 32, 34, 34 }, Wf[6] = { 3, 17, 14, 7, 4, 2 }, af[6] = { 0.8F, 1.0F, 1.0F, 0.9F, 0.7F, 0.35F };
            const f32 L = Lf[ai] * blaster_k("fl", 0.6F) * k * big, hw = Wf[ai] * 0.5F * blaster_k("fw", 0.7F) * (wolf ? 0.75F : 1.0F) * k * big;
            static const f32 sfit[3] = { 1.0F, 0.72F, 1.0F };
            f32 sc[3];
            blaster_rec_col(shot, 0, sfit, sc);
            const u8 col[4] = { u8c(sc[0]), u8c(sc[1]), u8c(sc[2]), u8c(af[ai]) };
            f32 B[3];
            for (int c = 0; c < 3; c++) B[c] = pos[c] + F[c] * blaster_k("base", 2.0F) * k;
            static const f32 ang[4] = { 0.0F, 0.7853982F, 1.5707963F, 2.3561945F };
            const u32 np = (u32)blaster_k("planes", 4.0F);
            for (u32 j = 0; j < np && j < 4; j++) {
                const f32 A[3] = { Uu[0] * cosf(ang[j]) + S[0] * sinf(ang[j]), Uu[1] * cosf(ang[j]) + S[1] * sinf(ang[j]), Uu[2] * cosf(ang[j]) + S[2] * sinf(ang[j]) };
                blaster_sprite(dl, &ss, B, F, A, L, hw, cell, cells, col);
            }
        }
    }
    return true;
}

// A "sphere" emitter whose sheet is not a noise ramp (the dissolve shader reads ef_*_fire0n / ef_cmn_wind0n; Ryu's Hadoken ball sphere1 samples ef_ryu_flare00, a flare
// sprite): the dissolve baking turned it into a pillar many times the ball's size. Claim ult.vfx.w33a-sphere-sheet (tier 4: the game's Hadoken is a compact blue ball).
static bool blaster_sphere_is_flare(const char *tex) { return !strncmp(tex, "ef_ryu_flare", 12); }

// Ryu's Hadoken ball (RYU_HADOKEN_BULLET / sphere1: ef_ryu_flare00, scale 18, start 4): the game (sp_ryu_hadohit 336-340) shows a compact ball, a white core in a blue
// glow about 7 units across (half the height of Ryu's crouch), at the bullet's place. Drawn as two radial glows of ef_cmn_grade00. Sizes by eye (tier 2); claim
// ult.vfx.w33a-hadoken-ball.
static bool blaster_hadoken_ball(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], const UltEffEmitter *m, const VfxView *view, VfxDrawList *dl)
{
    if (strcmp(p->eff->h[in->handle].name, "RYU_HADOKEN_BULLET") || strcmp(m->name, "sphere1")) return false;
    const s32 tg = blaster_find_tex(p, "ef_cmn_grade00");
    if (tg < 0) return true;
    VfxState st = vfx_state_default();
    st.blend = VFX_BLEND_ADD;
    st.tex = tex_of(u, p, tg);
    if (!st.tex && u->gpu.tex_create) return true;
    const f32 k = (in->scale / u->unit) * blaster_k("unit", 1.0F);
    const f32 R[3] = { view->inv_view[0][0], view->inv_view[1][0], view->inv_view[2][0] }, U[3] = { view->inv_view[0][1], view->inv_view[1][1], view->inv_view[2][1] };
    const f32 blue[3] = { 0.25F, 0.55F, 1.0F }, white[3] = { 1.0F, 1.0F, 1.0F };
    blaster_glow(dl, &st, pos, R, U, blaster_k("hb", 8.5F) * k, blue, 0.95F);
    blaster_glow(dl, &st, pos, R, U, blaster_k("hc", 4.5F) * k, white, 1.0F);
    return true;
}
