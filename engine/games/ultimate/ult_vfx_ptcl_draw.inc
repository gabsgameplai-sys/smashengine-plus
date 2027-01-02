// PB-U-FXFIX: the sprite particles of an emitter drawn from the record (claim ult.vfx.ptcl; the evaluator is ult_vfx_ptcl.inc).
// The emitter's own frame in the world: O the origin, M the columns (the instance's axes x the emitter's rotation x its scale x the request size).
static void up_frame_ax(const UltVfx *u, const UvInst *in, const UpEm *em, const f32 pos[3], const f32 ax[3][3], f32 O[3], f32 M[3][3], f32 *rsz)
{
    f32 AX[3][3] = { { 1.0F, 0.0F, 0.0F }, { 0.0F, 1.0F, 0.0F }, { 0.0F, 0.0F, 1.0F } };
    if (ax) memcpy(AX, ax, sizeof AX);
    f32 k = in->scale / u->unit * art_model_scale(in) * art_grow_scale(in);   // (a breath's growing model: claim ult.vfx.breath-scale)
    // A stage's set (PB-U-FD8, claim ult.vfx.stage-ptcl-frame): the emitter stands in its locator's frame at the locator's scale, in world units.
    // The instance's own place and size already hold the emitter's transform for the mesh path (and no effect unit), so the particles of
    // Final Destination's sets were a fifth of their size around a place moved twice. $SM_ULTFX_AMBOLDK: as before.
    if (in->amb && in->amb_k > 0.0F && !getenv("SM_ULTFX_AMBOLDK")) {
        k = in->amb_k, pos = in->amb_pos;
        memcpy(AX, in->amb_ax, sizeof AX);
    }
    const f32 *er = em->r, *es = em->s;
    const f32 et[3] = { em->t[0] * wax_face(in), em->t[1], em->t[2] };   // (claim ult.r10.ink-gauge-side)
    for (int a = 0; a < 3; a++) {
        O[a] = pos[a] + (AX[0][a] * et[0] + AX[1][a] * et[1] + AX[2][a] * et[2]) * k;
    }
    for (int c = 0; c < 3; c++) {
        f32 e[3] = { 0.0F, 0.0F, 0.0F }, r[3];
        e[c] = es[c];
        pbnd_rot(er, e, r);
        for (int a = 0; a < 3; a++) M[c][a] = (AX[0][a] * r[0] + AX[1][a] * r[1] + AX[2][a] * r[2]) * k;
    }
    *rsz = k;
}

static void up_frame(const UltVfx *u, const UvInst *in, const UpEm *em, const f32 pos[3], f32 O[3], f32 M[3][3], f32 *rsz)
{
    up_frame_ax(u, in, em, pos, s_ax_ok ? s_ax : NULL, O, M, rsz);
}

static bool up_draw(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], u32 ei, const UltEffEmitter *m, const VfxView *view, VfxDrawList *dl)
{
    const u8 *d = m->d;
    if (!d[0x750]) return true;   // (an emitter that draws no particles: a parent of child emitters)
    s32 t0 = ult_eff_emitter_tex(p->eff, m, 0);
    // PB-U-FIREBREATH (claim ult.vfx.sheet-sampler): an indirect (refraction) map first draws the second sampler's texture, and that sampler's own block holds its
    // sheet division (0x358 / 0x35C) and its pattern animation (0x1A0, kind 0xA60): KOOPA_BREATH fire2 ef_koopa_fire00 is 4 x 4 with 8 frames every 2 (cells 0, 2 .. 14),
    // PLIZARDON_KAENHOUSYA fire3 16 frames looped. Read off sampler 0's block (1 x 1, no pattern) the whole sheet was drawn in every quad: sixteen small flames
    // where the game draws one big one (Bowser's breath a spray of sparks). SM_PTCL_SHEET0=1: sampler 0's block, as before.
    u32 smp = 0;
    if (t0 >= 0 && strstr(p->eff->tex[t0].name, "indirect")) t0 = ult_eff_emitter_tex(p->eff, m, 1), smp = getenv("SM_PTCL_SHEET0") ? 0u : 1u;
    if (t0 < 0) return true;
    VfxState st = vfx_state_default();
    st.tex = tex_rec_d(u, p, t0, d);
    if (!st.tex && u->gpu.tex_create) return true;
    const u8 bt = d[0x89E];
    // (0x89E, from the game's blend state per kind: 0 src-alpha / one-minus-src-alpha, 1 src-alpha / one, 2 reverse subtract src-alpha / one; claim ult.vfx.blend-kinds)
    st.blend = bt == 1 ? VFX_BLEND_ADD : bt == 2 ? VFX_BLEND_SUBA : VFX_BLEND_ALPHA;
    st.flags = ult_vfx_rec_ztest(d) ? VFX_ZTEST : 0;
    // PT1230b ULT-FXLEFT (claim ult.vfx.sprite-axis-wrap): a sprite's first sampler wraps per axis by its own bytes, as a model's does (0x9F8 u, 0x9F9 v: 0 mirror,
    // 1 repeat, 2 clamp, 3 mirror once, drawn as mirror). A quad's uvs stay within its cell, so only the texels at the sheet's border are sampled differently
    // (a repeated axis blends its far edge in). Clamped on both, as before, with SM_ULTFX_SPRITECLAMP=1.
    if (d[0x9F8] <= 3 && d[0x9F9] <= 3 && !getenv("SM_ULTFX_SPRITECLAMP")) {
        static const u8 kAx[4] = { 2u, 1u, 0u, 2u };   // (record code -> VfxState code)
        st.wrap0 = (u8)(16u | kAx[d[0x9F8]] | kAx[d[0x9F9]] << 2);
    }
    st.soft = ult_vfx_rec_soft(d);   // (PB-W-UFX-SOFT, claim ult.vfx.soft-particle)
    up_box(&st, m);   // (PB-W-UFX-SOFT2, claim ult.vfx.stage-box-fade)
    static UpP pt[UP_MAX];
    const u32 n = up_eval(d, m->ea, in->seed ^ (ei * 0x9E3779B1u), (f32)in->age, in->stopa ? (f32)(in->stopa - 1) : -1.0F, pt, UP_MAX);
    if (!n) return true;
    f32 O0[3], M0[3][3], k;
    UpEm em;
    up_emitter(m, (f32)in->age, &em);
    up_frame(u, in, &em, pos, O0, M0, &k);
    // R5-U-LOOKS2 (claim ult.vfx.sync-init-pos): a request the script followed with enable_sync_init_pos_last keeps its sprites on the emitter, whatever
    // 0x753 says. Rosalina's ROSETTA_STRACAPTURE_LINE flare1 (0x753 = 1, one 4-unit glow a frame for 60 frames, life 10): the game's frames show one glow on the
    // pointer star (sp_rosetta_grav_hit 334 .. 342); left where they were made they laid a solid band along the whole sweep. SM_ULTFX_NOSYNCINIT=1: as before.
    static int nosync = -1;
    if (nosync < 0) nosync = getenv("SM_ULTFX_NOSYNCINIT") != NULL;
    const bool posonly = up_follow_pos(d), nofollow = up_stays(d) && !(in->sync && !nosync);
    // PB-W-UFX-RENDER (claim ult.vfx.refraction-draw): a refraction emitter (0x910 = 1) draws the scene behind it moved by its warp: one state for the emitter,
    // the warp's curve at its first particle's age and the view depth of its place
    const bool refr = ult_vfx_rec_refraction(d);
    if (refr) {
        const f32 dz = (view->inv_view[0][3] - O0[0]) * view->inv_view[0][2] + (view->inv_view[1][3] - O0[1]) * view->inv_view[1][2] + (view->inv_view[2][3] - O0[2]) * view->inv_view[2][2];
        if (!up_refract(u, p, m, pt[0].t, fabsf(dz), &st)) return true;
    }
    // PB-W-UFX-SOFT2 (claim ult.vfx.refraction-colour): the refraction programs combine the colours as the others do, with 2 x the scene x the masks' colour as
    // the texture: colour combine 1 (8eacd2f3, Meta Knight's lineL2) 2 x scene x colour 0, 2 (cf310ebf, lineL1) colour 1 + 2 (colour 0 - colour 1) x scene.
    // The draw's mix(env, prim, scene) takes it with the colour gain 2: prim = colour 0 - colour 1 / 2, env = colour 1 / 2. The cape's lines have colour 1
    // 0.57 .. 1: white streaks, where colour 0 x the scene alone drew them as a faint smear. $SM_ULTFX_REFRACTOLD=1: as before.
    const u8 ccomb_r = d[0x8F8];
    const bool refr2 = refr && (ccomb_r == 1 || ccomb_r == 2) && !getenv("SM_ULTFX_REFRACTOLD");
    if (refr2) st.eft_k[3] = 2.0F;
    const f32 cR[3] = { view->inv_view[0][0], view->inv_view[1][0], view->inv_view[2][0] }, cU[3] = { view->inv_view[0][1], view->inv_view[1][1], view->inv_view[2][1] };
    const f32 cF[3] = { view->inv_view[0][2], view->inv_view[1][2], view->inv_view[2][2] }, eye[3] = { view->inv_view[0][3], view->inv_view[1][3], view->inv_view[2][3] };
    f32 fc = rdf(d + 0x308 + 0x50 * smp), fr = rdf(d + 0x30C + 0x50 * smp);
    const u32 cols = fc >= 1.0F && fc <= 32.0F ? (u32)(fc + 0.5F) : 1, rows = fr >= 1.0F && fr <= 32.0F ? (u32)(fr + 0.5F) : 1;
    const u8 kind = d[0x8AA], rep = d[0xA54], wu = d[0x9F8], wv = d[0x9F9];
    const u32 ru = (rep == 1 || rep == 3) ? 2 : 1, rv = (rep == 2 || rep == 3) ? 2 : 1;
    const f32 cgain = rdf(d + 0x3B0) > 0.0F ? rdf(d + 0x3B0) : 1.0F, cx = rdf(d + 0xD0), cy = rdf(d + 0xD4);
    // (PB-U-DRAWDIFF, claim ult.vfx.camera-offset: world units, not scaled by the request: FOX_REF_FLASH's 1.0 is 0.98 along z at request sizes 0.54 .. 1.08)
    const f32 zoff = ult_vfx_rec_camera_offset(d) * (getenv("SM_PTCL_ZOFFK") ? k : 1.0F);
    // R5-U-LOOKS2 (claim ult.vfx.camera-offset-depth): offset type 0 moves only the depth: each corner along its own eye ray, the same pixels.
    // SM_ULTFX_ZOFFMOVE=1: the whole quad moved toward the eye, as before.
    const bool zdepth = zoff != 0.0F && ult_vfx_rec_camera_offset_depth_only(d) && !getenv("SM_ULTFX_ZOFFMOVE");
    const f32 *ec0 = em.c0, *ec1 = em.c1;
    const u8 ccomb = d[0x8F8], acomb = d[0x8F9];
    // A stage set's sprite with more than one sampler (PB-U-FD8, claim ult.vfx.stage-sprite-combine): the game's program multiplies them (Final
    // Destination's ELEC lightning1, fragment program f825e882: lightning01 x lightning01 x the round flare01, its red the third's alpha), the colour
    // mix(colour 1, colour 0, product) x 0x3B0 x 0.5 in linear light, the alpha x the set's alpha. Drawn with the first sampler alone it was a
    // sheet of lightning over a third of the sky. Stage sets only: the fighters' sprites keep the one-sampler draw. $SM_ULTFX_AMBSPRITE1: as before.
    // PT1221 (claim ult.vfx.sprite-warp): a fighter's sprite whose first sampler only warps the second (0x910 = 2) is drawn by the same combine: drawn with
    // the first sampler alone it showed the warp's noise as a lit square. Sephiroth's Flare burst (EDGE_FIRE1_BURST burn1: ef_cmn_noise00 warping
    // ef_cmn_smoke18, masked by ef_brave_mask02, 16 sprites of 12 .. 18 units) stood as an orange glittering box over the blast where the game shows a
    // dissolving smoke (sp_edge_flare_hit 385 .. 415; the 2026-12-21 playtest's sephiroth note 2). SM_ULTFX_NOSPRITEWARP=1: as before.
    static int nowarp = -1;
    if (nowarp < 0) nowarp = getenv("SM_ULTFX_NOSPRITEWARP") != NULL;
    // (and one whose alpha dissolves (0x8F9 = 4) over several multiplied samplers (0x910 = 0): Aymr's landing soil (MASTER_AXE_GROUND soil1: ef_cmn_noise00 x
    // ef_cmn_smoke19 x the round ef_cmn_flare03) stood as two boxes of noise beside the axe, the game's frames a ragged puff of dust: sp_master_dhit 416 / 420)
    const bool warpq = !in->amb && !nowarp && !refr && (rd32(d + 0x910) == 2 || (rd32(d + 0x910) == 0 && d[0x8F9] == 4 && !(d[0x903] == 2 && d[0x904] == 2)));
    VfxState est = vfx_state_default();
    // ENTRY-FX (claim ult.vfx.sprite-ramp-mask): a fighter's sprite whose second sampler is a colour ramp (ef_cmn_grade*, multiplied: 0x910 = 0) is drawn by the
    // same combine, the ramp masking the first sampler. Pit's and Dark Pit's entrance light (PIT_ENTRY / PITB_ENTRY ladder1: ef_cmn_line17 x grade07 x grade05,
    // 15 streaks rising 8 x 69 units, additive) stood as a wall of white boxes with hard tops where the game's frames show faint yellow streaks fading at both
    // ends (2026-12-28 playtest, pit 1 / pitb 1). SM_ULTFX_NORAMPMASK=1: the first sampler alone, as before.
    const s32 t1r = ult_eff_emitter_tex(p->eff, m, 1);
    const bool rampq = !in->amb && !refr && rd32(d + 0x910) == 0 && t1r >= 0 && ult_vfx_ramp_tex(p->eff->tex[t1r].name) && !getenv("SM_ULTFX_NORAMPMASK");
    // PT1230b ULT-SEPH (claim ult.vfx.sprite-second-alpha): a fighter's sprite of two multiplied samplers (0x910 = 0) whose second gives the alpha (0x904 = 1) is
    // drawn by the same combine, the second sampler shaping the first. Sephiroth's down smash ground patch (EDGE_SMASHLW_IMPACT plan1_s: ef_cmn_ground00, the
    // dirt, repeated, x ef_cmn_flare00, a mirrored round mask; plan2_L the same dirt x ef_item_debris05, clamped) drew as a square of dirt on the floor, the
    // playtest's "square that should be a dirt patch" (2026-12-30 sephiroth-fox 3). SM_ULTFX_NOSECONDALPHA=1: the first sampler alone, as before.
    const bool maskq = !in->amb && !refr && rd32(d + 0x910) == 0 && t1r >= 0 && d[0x904] == 1 && d[0x903] == 0 && !getenv("SM_ULTFX_NOSECONDALPHA");
    const bool eftq = ((in->amb && rd32(d + 0x910) == 0) || warpq || rampq || maskq) && ult_eff_emitter_tex(p->eff, m, 1) >= 0 && !getenv("SM_ULTFX_AMBSPRITE1") && eft_state(u, p, m, &est);
    // PT1231b ULT-RIDLEY (claim ult.vfx.eft-sprite-display): a fighter's multi-sampler sprite (the warped fire of ef_cmn_indirect00 over ef_cmn_fire00, the
    // ramp- and mask-shaped ones) is drawn in a linear-light run, whose op decodes what the program writes. Its colours went in linear, x 0x3B0 x 0.5, and were
    // decoded again: displayed as colour x gain x 0.5 where the game's fragment programs (ab17e800 the fire's, be255e8e the smoke's: mix(colour 1, colour 0,
    // texel) x 0.5 into the half-scale scene) display (colour x gain)^(1/2.2), the rule of the one-sampler sprites (ult.vfx.colour-display). Ridley's forward
    // smash blast (RIDLEY_SMASH_BOMB fire: colour 0 (1, 0.98, 0.87), gain 1.6) was a dull dark orange under its black smoke where the game's is a yellow-white
    // fireball (sp_ridley_m_fsmash 444 .. 456; the 2026-12-31 playtest, ridley-fox 1). Now encoded as that path's, mixed in linear light. A stage's sets keep
    // their encoded blend and measured gain. SM_ULTFX_EFTLINOLD=1: as before.
    static int eftlinold = -1;
    if (eftlinold < 0) eftlinold = getenv("SM_ULTFX_EFTLINOLD") != NULL;
    const bool elin = eftq && !in->amb && !eftlinold;
    if (eftq) {
        if (u->gpu.tex_create && (!est.tex || ((est.eft & EFT_T1) && !est.tex2) || ((est.eft & EFT_T2) && !est.tex3))) return true;
        est.blend = st.blend, est.flags = st.flags, est.soft = st.soft;
        up_box(&est, m);
        est.eft_k[2] = in->alpha, est.eft_k[3] = elin ? 1.0F : cgain * 0.5F;
        est.mixlin = elin && (ccomb_r == 2 || ccomb_r == 3);
    }
    // PB-U-ALPHA (claim ult.vfx.sprite-erode): a sprite whose two samplers' alpha source bytes (0x903 / 0x904) are both 2 is coloured by the first and shaped by
    // the second's alpha eroding at alpha 1 (the game's fragment program a679af00 of Luigi's Green Missile smoke1 / smoke2, ef_cmn_smoke03 twice, a random cell
    // each): alpha = alpha 0 x the set's alpha where s1.a >= alpha 1, ramping up over ULT_ERODE_EDGE of s1.a past it; nothing below. Alpha 1 rises 0.05 -> 1 over
    // the puff's life, so the puffs are solid, then eat away from their thin parts. Drawn with the first sampler's alpha they stayed whole soft clouds to the
    // end. $SM_ULTFX_NOERODE=1: as before.
    const s32 t1s = ult_eff_emitter_tex(p->eff, m, 1);
    bool two = !eftq && !in->amb && rd32(d + 0x910) == 0 && t1s >= 0 && d[0x903] == 2 && d[0x904] == 2 && acomb == 0 && !getenv("SM_ULTFX_NOERODE");
    if (two) {
        st.tex2 = tex_raw(u, p, t1s);
        if (!st.tex2 && u->gpu.tex_create) two = false;
    }
    if (two) {
        st.prog = VFX_PROG_EFT, st.eft = EFT_T1 | EFT_DISSOLVE, st.eft2 = EFT2_ERODE, st.eft_k[0] = st.eft_k[1] = 0.0F;
        st.eft_k[2] = 0.25F / envf("SM_ULTFX_ERODEW", ULT_ERODE_EDGE);   // (the program's ramp is clamp(x / edge); the dissolve's clamp(clamp(4 x) x k) equals it for edge <= 0.25)
    }
    // claim ult.vfx.velocity-stretch-cap: the stretch was measured at 0x5F0 = 1 (SYS_RUN_SMOKE); a record above that is not read as a bigger multiplier (SYS_JUMP_SMOKE's
    // rock chips carry 7.0 and drew as needles 5 units long where the game's frames show small chips). SM_PTCL_STRETCHALL=1: the record's value, as before.
    const f32 vsraw = rdf(d + 0x5F0);
    const f32 vstretch = getenv("SM_PTCL_NOSTRETCH") ? 0.0F : (getenv("SM_PTCL_STRETCHALL") || vsraw <= 1.0F) ? vsraw : 1.0F;
    static int dbg = -1;
    if (dbg < 0) dbg = getenv("SM_ULTFX_DBG") != NULL;
    // kind 6's quads turned by the particle's own x / y angles: Steve's package only until other fighters' kind 6 sets are compared ($SM_PTCL_KIND6_ROT=1 every
    // package, =0 none)
    static int k6all = -2;
    if (k6all == -2) k6all = getenv("SM_PTCL_KIND6_ROT") && *getenv("SM_PTCL_KIND6_ROT") ? atoi(getenv("SM_PTCL_KIND6_ROT")) : -1;
    const bool kind6_rot = k6all >= 0 ? k6all != 0 : !strcmp(p->name, "pickel");
    {   // (the roster sweep's bound check, SM_ULTFX_BOUND)
        f32 smax = 0.0F, cover = 0.0F;
        for (u32 i = 0; i < n; i++) {
            const f32 w = fabsf(pt[i].sc[0] * k), h = fabsf(pt[i].sc[1] * k);
            smax = fmaxf(smax, fmaxf(w, h)), cover += w * h * fminf(fmaxf(pt[i].a0 * em.c0[3], 0.0F), 1.0F);
        }
        up_bound(p->eff->h[in->handle].name, m->name, n, smax, cover, bt == 1);
    }
    // The colour's scale (claim ult.vfx.colour-display): the fragment programs write colour x 0x3B0 x 0.5 in linear light, the 0.5 being the scene target's own
    // scale (it holds half the colour; the tone map's 1.3703 = 2^(1/2.2) undoes it), so the displayed colour is (colour x 0x3B0)^(1/2.2). The part above 1 (a
    // bright core: the product with a dark texel is still in range) rides in the op's gain, the vertex colours being 8-bit.
    f32 hk = 1.0F;
    for (u32 i = 0; i < n; i++)
        for (int c = 0; c < 3; c++) {
            const f32 tl = in->tenc ? powf(in->tint[c], 2.2F) : in->tint[c];
            hk = fmaxf(hk, fmaxf(pt[i].c0[c] * ec0[c], ccomb == 0 || ccomb == 1 ? 0.0F : pt[i].c1[c] * ec1[c]) * tl * cgain);
        }
    hk = fminf(hk, 16.0F);
    // R5-ULT-FX (claim ult.vfx.combine-mix-linear): combine 2 / 3 mixes colour 1 and colour 0 by the texel in linear light, then scales by the gain; the mix of
    // the two encoded colours kept colour 1's tint where the texel is mid-grey (Pit's entrance feathers: colour 1's red 0, the mix's red 0.65 x 1.24 = 0.81
    // where the game's is (0.65 x 1.6)^(1/2.2) = 1.02, pale blue for the game's white). The vertex colours stay encoded (8-bit), the program mixes them decoded.
    // Not refraction's (its colours are its own) nor the linear-colour quads (eftq). SM_ULTFX_MIXENC=1: the encoded mix as before.
    static int mixenc = -1;
    if (mixenc < 0) mixenc = getenv("SM_ULTFX_MIXENC") != NULL;
    st.mixlin = !mixenc && (ccomb == 2 || ccomb == 3) && !refr && !eftq;
    if (hk > 1.0F) st.eft_k[3] = powf(hk, 1.0F / 2.2F);
    else if (two) st.eft_k[3] = 1.0F;   // (the effect program multiplies by its gain: 0 would be black)
    for (u32 i = 0; i < n; i++) {
        const UpP *q = &pt[i];
        // claim ult.vfx.particle-follow: a particle of an emitter with record 0x753 = 1 keeps the emitter's frame of the tick it was made on;
        // 0x753 = 2 (claim ult.vfx.particle-follow-pos) the axes of that frame about the emitter's place of now
        f32 O[3], M[3][3];
        {
            f32 pb[3], axb[3][3], kb;
            bool axokb = false;
            if (nofollow && (q->age >= 1.0F || q->ef < 1.0F) && uv_frame_made(in, (u32)q->age, q->ef, pb, axb, &axokb)) {
                // PT1230 (claim ult.vfx.particle-follow-emitter-anim): and the emitter's own animated transform (EAER / EAET / EAES) of that tick too, not of now.
                // SYS_WHIRLWIND_R's smoke2 (0x753 = 1, an arc of 60 degrees, its emitter turned about y by EAER while it emits for 6 frames) lays its puffs in a ring
                // round the fighter in the game (Mario's down smash, the draw log's set matrices turn about 67 degrees a frame, sp_mario_nrm_usmash_dsmash 606 .. 612);
                // with the turn of now every puff stood on the arc's last place, a clump on one side. SM_PTCL_EANOW=1: the emitter of now, as before.
                static int eanow = -1;
                if (eanow < 0) eanow = getenv("SM_PTCL_EANOW") != NULL;
                UpEm emb;
                const bool anim = !eanow && (m->ea[ULT_EA_ROT] || m->ea[ULT_EA_TRANS] || m->ea[ULT_EA_SCALE]);
                if (anim) up_emitter(m, fmaxf((f32)in->age - floorf(q->age), 0.0F), &emb);
                up_frame_ax(u, in, anim ? &emb : &em, pb, axokb ? axb : NULL, O, M, &kb);
                if (posonly) memcpy(O, O0, sizeof O);
            } else memcpy(O, O0, sizeof O), memcpy(M, M0, sizeof M);
        }
        f32 ct[3], vw[3], ivs[3] = { 0.0F, 0.0F, 0.0F };
        for (int a = 0; a < 3; a++) {
            ct[a] = O[a] + M[0][a] * q->pos[0] + M[1][a] * q->pos[1] + M[2][a] * q->pos[2];
            vw[a] = M[0][a] * q->vel[0] + M[1][a] * q->vel[1] + M[2][a] * q->vel[2];
        }
        {   // claim ult.vfx.emitter-velocity: the share of the emitter's velocity at the emission (world units), moved by the particle's drag as its own velocity is
            // (a child's particle: its parent particle's velocity, claim ult.vfx.child-inherit)
            f32 ev[3];
            const f32 vinh = up_vinh(d, in, q->age, ev);
            if (vinh != 0.0F) {
                const f32 pa = fminf(q->age, floorf(q->life) - 1.0F), drag = rdf(d + 0xC0);
                const f32 g1 = up_geo(drag, pa + 1.0F), g1p = up_geo(drag, pa), kd = drag > 0.0F && drag < 0.9999F ? powf(drag, pa + 1.0F) : 1.0F;
                for (int a = 0; a < 3; a++) ct[a] += vinh * ev[a] * g1, vw[a] += vinh * ev[a] * kd, ivs[a] = vinh * ev[a] * (g1 - g1p);
            }
        }
        if (d[0x7F1]) {   // (gravity along the world's axes, not the emitter's)
            const f32 drag = rdf(d + 0xC0), g1 = up_geo(drag, q->age), g2 = drag > 0.0F && drag < 0.9999F ? (q->age - g1) / (1.0F - drag) : 0.5F * q->age * q->age;
            const f32 gl[3] = { rdf(d + 0x818) * rdf(d + 0x814), rdf(d + 0x81C) * rdf(d + 0x814), rdf(d + 0x820) * rdf(d + 0x814) };
            for (int a = 0; a < 3; a++) {
                const f32 loc = M[0][a] * gl[0] + M[1][a] * gl[1] + M[2][a] * gl[2];
                ct[a] += (gl[a] * k - loc) * g2, vw[a] += (gl[a] * k - loc) * g1;
            }
        }
        f32 toc[3] = { eye[0] - ct[0], eye[1] - ct[1], eye[2] - ct[2] };
        const f32 tl = sqrtf(toc[0] * toc[0] + toc[1] * toc[1] + toc[2] * toc[2]);
        for (int a = 0; a < 3; a++) toc[a] /= tl > 1e-6F ? tl : 1.0F, ct[a] += zdepth ? 0.0F : toc[a] * zoff;
        // the quad's axes by the facing kind: 0 / 1 the camera's, 2 upright toward the camera, 3 the emitter's x-y plane, 4 its x-z plane, 5 its height along the
        // particle's velocity and turned to the camera, 6 the same lying in the velocity's own plane
        f32 X[3], Y[3];
        const f32 w = q->sc[0] * k, h = q->sc[1] * k;
        f32 rz = q->rot[2];
        if (kind == 3 || kind == 4) {
            const f32 lx[3] = { 1.0F, 0.0F, 0.0F }, ly[3] = { 0.0F, kind == 3 ? 1.0F : 0.0F, kind == 3 ? 0.0F : 1.0F };
            f32 rx[3], ry[3];
            pbnd_rot(q->rot, lx, rx), pbnd_rot(q->rot, ly, ry);
            for (int a = 0; a < 3; a++) X[a] = (M[0][a] * rx[0] + M[1][a] * rx[1] + M[2][a] * rx[2]) / k, Y[a] = (M[0][a] * ry[0] + M[1][a] * ry[1] + M[2][a] * ry[2]) / k;
            rz = 0.0F;
        } else if (kind == 6 && kind6_rot && (q->rot[0] != 0.0F || q->rot[1] != 0.0F)) {
            // kind 6 with an x / y start angle (claim ult.pickel.magma-faces): the quad's frame is Y along the particle's way, X across it (Y x the emitter's
            // y axis, else x axis), and the particle's own angles turn the quad in that frame. Steve's up smash block (PICKEL_BLOCK_MAGMA_HEAT magma01: four
            // particles on a 5.04 circle, magma02: two), each moving 1e-4 outward and turned (90, 180, 0) degrees, is a cube of six faces each square to its
            // way (sp_pickel_steve_moves_fx 755); turned to the camera they drew a flat cross (the playtest of 2026-12-08, steve-fox 6 and 2026-12-21, 6).
            const f32 vl = sqrtf(vw[0] * vw[0] + vw[1] * vw[1] + vw[2] * vw[2]);
            f32 Yw[3], Xw[3], Nw[3];
            if (vl < 1e-9F) memcpy(Yw, cU, sizeof Yw);
            else
                for (int a = 0; a < 3; a++) Yw[a] = vw[a] / vl;
            for (int pass = 0; pass < 2; pass++) {
                f32 A[3];
                for (int a = 0; a < 3; a++) A[a] = M[pass ? 0 : 1][a];
                Xw[0] = Yw[1] * A[2] - Yw[2] * A[1], Xw[1] = Yw[2] * A[0] - Yw[0] * A[2], Xw[2] = Yw[0] * A[1] - Yw[1] * A[0];
                const f32 xl = sqrtf(Xw[0] * Xw[0] + Xw[1] * Xw[1] + Xw[2] * Xw[2]);
                if (xl > 1e-6F) {
                    for (int a = 0; a < 3; a++) Xw[a] /= xl;
                    break;
                }
                if (pass) memcpy(Xw, cR, sizeof Xw);
            }
            // (N = Y x X: with the start angle (90, 180, 0) the quad's height runs up the world for faces on a level ring: Steve's fire (PICKEL_FIRE fire_1, pivot 0xD4 = 1,
            // its quad drawn from the particle up) stands on the floor as the game's frames show, 14 tall; X x Y put it under the floor)
            Nw[0] = Yw[1] * Xw[2] - Yw[2] * Xw[1], Nw[1] = Yw[2] * Xw[0] - Yw[0] * Xw[2], Nw[2] = Yw[0] * Xw[1] - Yw[1] * Xw[0];
            const f32 lx[3] = { 1.0F, 0.0F, 0.0F }, ly[3] = { 0.0F, 1.0F, 0.0F };
            f32 rx[3], ry[3];
            pbnd_rot(q->rot, lx, rx), pbnd_rot(q->rot, ly, ry);
            for (int a = 0; a < 3; a++) X[a] = Xw[a] * rx[0] + Yw[a] * rx[1] + Nw[a] * rx[2], Y[a] = Xw[a] * ry[0] + Yw[a] * ry[1] + Nw[a] * ry[2];
            rz = 0.0F;
        } else if (kind == 5 || kind == 6) {
            const f32 vl = sqrtf(vw[0] * vw[0] + vw[1] * vw[1] + vw[2] * vw[2]);
            // (kind 5 keeps the particle's own z angle, turned about the view axis from its way: Wii Fit Trainer's WIIFIT_TAIYO_HOLD line2, kind 5 with a start z
            // of 90 degrees drifting up at 0.001 a frame, lies flat across the sun in the game's sp_wiifit_sun_hold 360 .. 440; dropped, it stood upright (the playtest
            // of 2026-12-19, wiifittrainer-fox 1; claim ult.vfx.dir-rot). Kind 6 is not compared. SM_PTCL_DIRNOROT=1: the angle dropped, as before.)
            // Only a fixed start angle (no random range 0x718): the ones with a range (the counter flash's light2 / 3, F.L.U.D.D.'s splash1: 2 pi) are not compared.
            const bool keep_rz = kind == 5 && rdf(d + 0x718) == 0.0F && !getenv("SM_PTCL_DIRNOROT");
            if (vl < 1e-9F) memcpy(Y, cU, sizeof Y);
            else
                for (int a = 0; a < 3; a++) Y[a] = vw[a] / vl;
            X[0] = Y[1] * toc[2] - Y[2] * toc[1], X[1] = Y[2] * toc[0] - Y[0] * toc[2], X[2] = Y[0] * toc[1] - Y[1] * toc[0];
            const f32 xl = sqrtf(X[0] * X[0] + X[1] * X[1] + X[2] * X[2]);
            if (xl < 1e-6F) memcpy(X, cR, sizeof X);
            else
                for (int a = 0; a < 3; a++) X[a] /= xl;
            if (!keep_rz) rz = 0.0F;
        } else if (kind == 2) {
            const f32 up[3] = { M[1][0] / k, M[1][1] / k, M[1][2] / k };
            memcpy(Y, up, sizeof Y);
            X[0] = Y[1] * cF[2] - Y[2] * cF[1], X[1] = Y[2] * cF[0] - Y[0] * cF[2], X[2] = Y[0] * cF[1] - Y[1] * cF[0];
            const f32 xl = sqrtf(X[0] * X[0] + X[1] * X[1] + X[2] * X[2]);
            for (int a = 0; a < 3; a++) X[a] /= xl > 1e-6F ? xl : 1.0F;
            rz = 0.0F;
        } else {
            memcpy(X, cR, sizeof X), memcpy(Y, cU, sizeof Y);
        }
        if (dbg && getenv("SM_ULTFX_DBG")[0] == '2')
            fprintf(stderr, "ptcl2 %s/%s i %u kind %u pos %.2f %.2f %.2f vel %.3f %.3f %.3f vw %.3f %.3f %.3f rot %.3f %.3f %.3f\n", p->eff->h[in->handle].name, m->name, i, kind,
                    (double)q->pos[0], (double)q->pos[1], (double)q->pos[2], (double)q->vel[0], (double)q->vel[1], (double)q->vel[2], (double)vw[0], (double)vw[1], (double)vw[2],
                    (double)q->rot[0], (double)q->rot[1], (double)q->rot[2]);
        const f32 cr = cosf(rz), sr = sinf(rz);
        // claim ult.vfx.velocity-stretch: the record's 0x5F0 x the particle's last step in the world (over the set's rate): each corner moves along it by the
        // cosine between the step and the corner's direction from the particle (the game's vertex program; SYS_RUN_SMOKE's smoke2b is 3.47 x 2.30 at birth, 2.03 square without)
        f32 sv[3] = { 0.0F, 0.0F, 0.0F };
        if (vstretch != 0.0F) {
            const f32 rt = in->rate > 0.0F ? in->rate : 1.0F;
            for (int a = 0; a < 3; a++) sv[a] = (M[0][a] * q->dp[0] + M[1][a] * q->dp[1] + M[2][a] * q->dp[2] + ivs[a]) * vstretch / rt;
        }
        // colours: the track or the constant x the emitter's x the script's tint; the combine kinds 0x8F8 (0 colour 0 alone, 1 colour 0 x texture,
        // 2 / 3 colour 0 where the texture is light and colour 1 where it is dark) map onto the draw's mix(env, prim, texture)
        u8 pr[4][4], en[4][4];
        f32 al = q->a0 * ec0[3] * (in->alpha < 1.0F ? in->alpha : 1.0F), dth = 0.0F;
        if (acomb == 4) al = in->alpha < 1.0F ? in->alpha : 1.0F, dth = up_dissolve(eftq ? &est : &st, q->a0, q->a1, &al);
        if (two) dth = fminf(fmaxf(q->a1, 0.0F), 1.0F);   // (the erosion's threshold: alpha 1; the base alpha 0 x the emitter's x the set's as usual)
        for (int c = 0; c < 3; c++) {
            const f32 tl = in->tenc ? powf(in->tint[c], 2.2F) : in->tint[c];
            const f32 v0 = powf(fmaxf(q->c0[c] * ec0[c] * tl * cgain / hk, 0.0F), 1.0F / 2.2F), v1 = powf(fmaxf(q->c1[c] * ec1[c] * tl * cgain / hk, 0.0F), 1.0F / 2.2F);
            pr[0][c] = u8c(v0), en[0][c] = u8c(ccomb == 0 ? v0 : ccomb == 1 ? 0.0F : v1);
            if (refr2) pr[0][c] = u8c(fmaxf(v0 - (ccomb == 2 ? 0.5F * v1 : 0.0F), 0.0F)), en[0][c] = u8c(ccomb == 2 ? 0.5F * v1 : 0.0F);   // (refr2 above)
        }
        pr[0][3] = u8c(al), en[0][3] = u8c(dth);
        if (refr && !refr2) en[0][0] = en[0][1] = en[0][2] = 0;   // (the scene x colour 0: mix(env, prim, scene) with env black)
        f32 ehk = 1.0F;
        if (elin) {   // (encoded as the one-sampler path's: (colour x tint x gain)^(1/2.2), the part above 1 in the quad's own gain; claim ult.vfx.eft-sprite-display)
            f32 tl[3];
            for (int c = 0; c < 3; c++) tl[c] = in->tenc ? powf(in->tint[c], 2.2F) : in->tint[c];
            f32 lk = 1.0F;
            for (int c = 0; c < 3; c++) lk = fmaxf(lk, fmaxf(q->c0[c] * ec0[c], ccomb == 1 ? 0.0F : q->c1[c] * ec1[c]) * tl[c] * cgain);
            lk = fminf(lk, 16.0F);
            for (int c = 0; c < 3; c++) {
                pr[0][c] = u8c(powf(fmaxf(q->c0[c] * ec0[c] * tl[c] * cgain / lk, 0.0F), 1.0F / 2.2F));
                en[0][c] = u8c(ccomb == 1 ? 0.0F : ccomb == 0 ? powf(fmaxf(q->c0[c] * ec0[c] * tl[c] * cgain / lk, 0.0F), 1.0F / 2.2F) : powf(fmaxf(q->c1[c] * ec1[c] * tl[c] * cgain / lk, 0.0F), 1.0F / 2.2F));
            }
            ehk = powf(lk, 1.0F / 2.2F);
            pr[0][3] = u8c(acomb == 4 ? al : q->a0 * ec0[3]), en[0][3] = u8c(dth);
        } else if (eftq) {   // (linear colours, the part above 1 in the quad's own gain: one state per particle)
            for (int c = 0; c < 3; c++) ehk = fmaxf(ehk, fmaxf(q->c0[c] * ec0[c], ccomb == 1 ? 0.0F : q->c1[c] * ec1[c]) * in->tint[c]);
            ehk = fminf(ehk, 16.0F);
            for (int c = 0; c < 3; c++) pr[0][c] = u8c(q->c0[c] * ec0[c] * in->tint[c] / ehk), en[0][c] = u8c(ccomb == 1 ? 0.0F : q->c1[c] * ec1[c] * in->tint[c] / ehk);
            pr[0][3] = u8c(acomb == 4 ? al : q->a0 * ec0[3]), en[0][3] = u8c(dth);   // (the dissolve: the set's alpha in prim's, alpha 1 in est's gain)
        }
        if (pr[0][3] == 0) continue;
        for (int v = 1; v < 4; v++) memcpy(pr[v], pr[0], 4), memcpy(en[v], en[0], 4);
        const u32 cell = up_cell(d, smp, q) % (cols * rows);
        u32 fs = q->seed ^ 0x2545F491u;   // 0xA55 / 0xA56: the sheet mirrored at random per particle
        (void)rng(&fs);
        const bool fu = d[0xA55] && (rng(&fs) & 1u), fv = d[0xA56] && (rng(&fs) & 1u);
        const f32 u0 = (f32)(cell % cols) / (f32)cols, v0 = (f32)(cell / cols) / (f32)rows, du = 1.0F / (f32)cols, dv = 1.0F / (f32)rows;
        if (dbg && i == 0) fprintf(stderr, "ptcl t %u %s/%s n %u age %.0f/%.0f kind %u w %.2f h %.2f at %.1f %.1f %.1f cell %u prim %u %u %u %u env %u %u %u\n", s_dw ? (u32)(s_dw->tick - s_dw->go_tick) + 221u : 0u, p->eff->h[in->handle].name, m->name, n, (double)q->age, (double)q->life, kind, (double)w, (double)h, (double)ct[0], (double)ct[1], (double)ct[2], cell, pr[0][0], pr[0][1], pr[0][2], pr[0][3], en[0][0], en[0][1], en[0][2]);
        // the quad spans -0.5 .. 0.5 of its size about (centre x, centre y); a sampler that repeats 2 x (0xA54) with a mirrored wrap shows the texture and its
        // mirror image side by side: drawn as the sub-quads
        // R10-U-INKLING2 (claim ult.r10.ink-gauge-uv): a custom-uv emitter's sprite slides by the status code's offset as the models do (ult_vfx_pbnd.inc):
        // Inkling's tank gauge (gaugeUV) and its marker are camera-facing sprites. SM_ULTFX_NOCUV0=1: not on sprites.
        const f32 cus = envf("SM_ULTFX_CUVSIGN", 1.0F);
        const bool cuq = (ult_vfx_rec_custom_uv(d) || ult_vfx_rec_custom_uv0(d)) && !getenv("SM_ULTFX_NOCUV0") && !getenv("SM_ULTFX_NOCUV");
        const f32 cuo[2] = { cuq ? cus * in->cuv[0] : 0.0F, cuq ? cus * in->cuv[1] : 0.0F };
        for (u32 iu = 0; iu < ru; iu++)
            for (u32 iv = 0; iv < rv; iv++) {
                const f32 x0 = -0.5F + (f32)iu / (f32)ru, x1 = x0 + 1.0F / (f32)ru, y0 = 0.5F - (f32)iv / (f32)rv, y1 = y0 - 1.0F / (f32)rv;
                const bool mu = (iu == 1 && wu == 0) != fu, mv = (iv == 1 && wv == 0) != fv;
                const f32 ua = mu ? u0 + du : u0, ub = mu ? u0 : u0 + du, va = mv ? v0 + dv : v0, vb = mv ? v0 : v0 + dv;
                const f32 lc[4][2] = { { x0, y0 }, { x1, y0 }, { x1, y1 }, { x0, y1 } };
                f32 P[4][3], UV[4][2] = { { ua + cuo[0], va + cuo[1] }, { ub + cuo[0], va + cuo[1] }, { ub + cuo[0], vb + cuo[1] }, { ua + cuo[0], vb + cuo[1] } };
                for (int v = 0; v < 4; v++) {
                    const f32 lx0 = (lc[v][0] + 0.5F * cx) * w, ly0 = (lc[v][1] + 0.5F * cy) * h, lx = lx0 * cr - ly0 * sr, ly = lx0 * sr + ly0 * cr;
                    for (int a = 0; a < 3; a++) P[v][a] = ct[a] + X[a] * lx + Y[a] * ly;
                    ult_vfx_velocity_stretch(P[v], ct, sv);
                    if (zdepth) {
                        const f32 tp[3] = { eye[0] - P[v][0], eye[1] - P[v][1], eye[2] - P[v][2] };
                        const f32 ks = ult_vfx_camera_offset_keep_size(sqrtf(tp[0] * tp[0] + tp[1] * tp[1] + tp[2] * tp[2]), zoff);
                        for (int a = 0; a < 3; a++) P[v][a] = eye[a] - tp[a] * ks;
                    }
                }
                if (eftq || two) {
                    VfxState qs = eftq ? est : st;
                    if (eftq) qs.eft_k[3] *= ehk;
                    // (samplers 1 and 2: their own cell of their own sheet over the same quad)
                    f32 U2[4][2], U3[4][2];
                    for (u32 k2 = 1; k2 <= 2; k2++) {
                        const f32 c2 = rdf(d + 0x308 + 0x50 * k2), r2 = rdf(d + 0x30C + 0x50 * k2);
                        const u32 cols2 = c2 >= 1.0F && c2 <= 32.0F ? (u32)(c2 + 0.5F) : 1, rows2 = r2 >= 1.0F && r2 <= 32.0F ? (u32)(r2 + 0.5F) : 1, cell2 = up_cell(d, k2, q) % (cols2 * rows2);
                        const f32 a0u = (f32)(cell2 % cols2) / (f32)cols2, a0v = (f32)(cell2 / cols2) / (f32)rows2, du2 = 1.0F / (f32)cols2, dv2 = 1.0F / (f32)rows2;
                        f32 (*o2)[2] = k2 == 1 ? U2 : U3;
                        for (int v = 0; v < 4; v++) o2[v][0] = a0u + (lc[v][0] + 0.5F) * du2, o2[v][1] = a0v + (0.5F - lc[v][1]) * dv2;
                    }
                    VfxVert *vv = vfx_dl_tris(dl, &qs, 6);
                    static const int tri[6] = { 0, 1, 2, 0, 2, 3 };
                    for (int t6 = 0; vv && t6 < 6; t6++) {
                        const int v = tri[t6];
                        memset(&vv[t6], 0, sizeof vv[t6]);
                        memcpy(vv[t6].pos, P[v], sizeof vv[t6].pos);
                        vv[t6].uv[0] = UV[v][0], vv[t6].uv[1] = UV[v][1];
                        memcpy(vv[t6].uv2, U2[v], sizeof vv[t6].uv2), memcpy(vv[t6].uv3, U3[v], sizeof vv[t6].uv3);
                        memcpy(vv[t6].prim, pr[0], 4), memcpy(vv[t6].env, en[0], 4);
                    }
                } else if (refr) {   // (the mask on its own sampler's coordinates, animated on the particle's clock: eft_uv; the warp on sampler 0's)
                    const u32 km = ult_eff_emitter_tex(p->eff, m, 2) >= 0 ? 2u : 1u;
                    f32 U2[4][2], rr[3];
                    u32 rs = q->seed ^ 0x5EEDu;
                    for (int a = 0; a < 3; a++) rr[a] = rnd01(&rs);
                    for (int v = 0; v < 4; v++) eft_uv(d, km, lc[v][0] + 0.5F, 0.5F - lc[v][1], q->age, rr, U2[v]);
                    vfx_dl_quad3(dl, &st, P, UV, U2, UV, pr, en);
                } else
                    uv_quadk(dl, &st, NULL, P, UV, pr, en);
            }
    }
    return true;
}
