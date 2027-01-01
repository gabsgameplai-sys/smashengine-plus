// ult_vfx_pbnd.inc — PB-NOTES-D: a fighter script effect's mesh emitters drawn as oriented models in the effect's frame. Included by ult_vfx.c
// (render side; nothing here is sim state).
//
// Before this the generic path drew an emitter that names a G3PR model (record word 0x8C8) as a camera-facing quad of its texture unless it was a
// buff / status ring: DK's Spinning Kong wind, his smash slaps, his down smash lines and the hand slap's shock ring all faced the camera, sized and
// placed by the sprite rules. The game draws the model (claim ult.vfx.mesh-emitter) with the set's matrix times the emitter's own transform, as
// the stage's effects showed exactly (claim ult.vfx.effect-locator: translation 0x770, Euler rotation 0x788 (R = Rz Ry Rx), scale 0x7A0), then
// the particle's own rotation (start angles 0x700, turn per frame 0x720 decaying by 0x72C) and size (0x9C0 x the scale keys). Facing kind
// (0x8AA, claim ult.vfx.plane-emitters): 0 turns the model's x / y to the camera's right / up, the others keep the effect frame's axes.
// Divergence ult.vfx.partial: the second / third samplers (indirect warps, masks), the depth-soft edge and the emitters' own animation tracks
// are not read.

// Euler angles (radians, R = Rz Ry Rx) applied to v.
// PB-W-UFX-SOFT (claim ult.vfx.particle-follow-pos): record 0x753 = 2, the particle keeps the axes of its birth and moves with the emitter's place.
// $SM_PTCL_FOLLOW2=0: drawn as type 0 (it moves and turns with the emitter), as before. (Used by the sprite, stripe and mesh paths.)
static bool up_follow_pos(const u8 *d)
{
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_PTCL_FOLLOW2") && !strcmp(SM_ENV_ONCE("SM_PTCL_FOLLOW2"), "0");
    return ult_vfx_rec_particle_follows_pos(d) && !off;
}
// The particle needs the frame of its birth (0x753 = 1, or 2 for the axes). $SM_PTCL_FOLLOWALL: every particle follows its emitter.
static bool up_stays(const u8 *d)
{
    return ult_vfx_rec_particle_stays(d) && (d[0x753] == 1 || up_follow_pos(d)) && !SM_ENV_ONCE("SM_PTCL_FOLLOWALL");
}

#define SLASHCLAW_X0 (-2.00713F)   // (ROCKMAN_SLASHCRAW slash1's emitter x turn, 0x788: claim ult.rockman.slashclaw-turn)

static void pbnd_rot(const f32 r[3], const f32 v[3], f32 o[3])
{
    const f32 cx = cosf(r[0]), sx = sinf(r[0]), cy = cosf(r[1]), sy = sinf(r[1]), cz = cosf(r[2]), sz = sinf(r[2]);
    const f32 b[3] = { v[0], v[1] * cx - v[2] * sx, v[1] * sx + v[2] * cx };
    const f32 c[3] = { b[0] * cy + b[2] * sy, b[1], -b[0] * sy + b[2] * cy };
    o[0] = c[0] * cz - c[1] * sz, o[1] = c[0] * sz + c[1] * cz, o[2] = c[2];
}

// The weapons' sets drawn through pbnd_mesh too (the others keep the fitted weapon paths): Link's sword beam, a crescent of mesh emitters.
static bool pbnd_art_mesh(const char *hn) { return !strncmp(hn, "LINK_SWORDBEAM", 14); }

// Whether this emitter goes through pbnd_mesh: a fighter script effect (not a hit set, a weapon's, the stage's, or a set an earlier round fitted on
// its own path) whose record names a model.
static const UpP *s_up_cur;   // PB-U-FXFIX: the particle pbnd_mesh is drawing (claim ult.vfx.ptcl), NULL outside
static u32 s_up_ei;

// A hit set's oriented model (facing kind 0x8AA not 0: not turned to the camera) placed in the world takes the hit request's rotation (PB-W-UFX-NODRAW, claim
// ult.vfx.hit-model-turn): SYS_HIT_CUT_SHOCK's shockwave1 (kind 3, a partial ring leaving along its y) is the game's white crescent standing in the slash's plane,
// facing the camera on a side swing (sp_chrom_hit 340-346); in the world's axes it lay flat, a vertical sliver beside the sword. Only the shock sets' (the
// cut shock is the one with a model): the other hit sets' models were fitted to the game's frames in the world's axes (claim ult.vfx.hit-set-models) and
// are not re-checked here. SM_PBND_NOHITTURN=1: the world's axes, as before.
static bool hit_model_turn(const UvPkg *p, const UvInst *in, const UltEffEmitter *m)
{
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_PBND_NOHITTURN") != NULL;
    return !off && in->hasq && !in->art && in->ent < 0 && ult_vfx_hit_model_turn(p->eff->h[in->handle].name, m->d[0x8AA]);
}

static bool pbnd_mesh_want(const UltVfx *u, const UvPkg *p, const UvInst *in, const UltEffEmitter *m)
{
    (void)u;
    if (in->amb || SM_ENV_ONCE("SM_PBND_NOMESH")) return false;
    // (PB-NOTES: Mario's up special's coin, SYS_S_JUMP's coin1, a hit set's mesh: a coin model, drawn as a camera-facing square of its texture before; claim ult.vfx.coin)
    const bool coin = !strcmp(p->eff->h[in->handle].name, "SYS_S_JUMP");
    // (PB-E5-RYU, claim ult.vfx.fxreq-mesh: a fighter's status-code request (ult_fxreq.h) names its models as a script's does: Ryu's / Ken's Tatsumaki wind
    // rings, p_ryutatsumakiwind_wind1 .. 3, 40 units across round the legs in the game, sp_ryu_ground 494 .. 510; as sprites a small white square at the hip)
    const bool fxreq = in->fxreq && !in->art && !SM_ENV_ONCE("SM_PBND_NOFXREQMESH");
    if (rd32(m->d + 0x8C8) == 0xFFFFFFFFu) return false;
    const bool upm = up_want(p, in, m);   // (PB-U-FXFIX: every request's model emitters, not only the scripts')
    if (!upm && !in->scr && !fxreq && !coin && !(in->art && pbnd_art_mesh(p->eff->h[in->handle].name))) return false;
    const char *hn = p->eff->h[in->handle].name;
    // PB-U-PTCL3 (claim ult.vfx.hit-set-models): the hit sets' model emitters are drawn from their records like every other request's. They had been left out
    // when the evaluator took the hit sets over (their fitted draws were a white blob and an oversized ring), which left the game's flashes, rings, rays and
    // stars of every hit undrawn: 52 emitters on Fox's and Pikachu's specials, 20 of them now equal to the game's draws tick for tick and 26 more within its
    // size. SM_PBND_NOHITMESH=1: not drawn, as before.
    // The *_SHOCK sets too (PB-W-UFX-NODRAW): they had been left out as "the game draws none of their emitters", but of the three only SYS_HIT_CUT_SHOCK has
    // a model emitter (shockwave1; NORMAL_SHOCK and ICE_SHOCK are sprites only), and the game asks it on every cut hit and draws it (claim ult.vfx.cut-shock-drawn:
    // 100k-390k pixels over the 7 ticks after marth/ftilt's hit in the fx sweep's level-3 frames). Left out it was the sweep's largest never-drawn set (586 hits).
    if (upm && !strncmp(hn, "SYS_HIT_", 8) && !SM_ENV_ONCE("SM_PBND_NOHITMESH")) return true;
    // R3-ULT-FX (claim ult.vfx.brave-flying-models): the Hero's entrance (BRAVE_FLYING) is drawn from its records like the other fighters' sets: on the old fitted
    // mesh path its swirl (tornado1 / tornado2: constant alpha 4 on thin wind streaks, which that path cut to 1 and read from unused keys) all but vanished
    // where the game's frames show bright white whirls round his feet. His other sets keep their fitted path. SM_PBND_BRAVEFLYOLD=1: as before.
    // PT1230 (claim ult.vfx.brave-chant-rings): the spell's rune rings (BRAVE_CHANT / _CHANT_FINISH magicring / blueline: facing kind 4, a band 13 high on a ring 140 across) lie
    // round him from their records too; the fitted path left them standing (it lays down only a model flat in its x-y plane), tilted 45 degrees by the start angle.
    // SM_PBND_BRAVECHANTOLD=1: as before.
    const bool brave_rec = !strcmp(hn, "BRAVE_FLYING") ? !SM_ENV_ONCE("SM_PBND_BRAVEFLYOLD") : !strncmp(hn, "BRAVE_CHANT", 11) && !SM_ENV_ONCE("SM_PBND_BRAVECHANTOLD");
    if (!strncmp(hn, "SYS_HIT_", 8) || (!strncmp(hn, "BRAVE_", 6) && !brave_rec) || !strncmp(hn, "SYS_SPECIAL_", 12) || !strncmp(hn, "SYS_STATUS_", 11) || !strncmp(hn, "MARIO_SUPERMANT", 15))
        return false;
    return true;
}

static bool pbnd_mesh(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], const UltEffEmitter *m, u32 start, u32 life, const VfxView *view, VfxDrawList *dl)
{
    const u8 *d = m->d;
    const UltEffMesh *me = ult_eff_mesh(p->eff, rd32(d + 0x8C8));
    // (a hit set placed in the world, Mario's coin: the world's axes, x along the stage, y up, z toward the camera)
    const bool upm = up_want(p, in, m);
    const bool world = !s_ax_ok && ((in->ent < 0 && !in->scr && !in->art) || upm);
    const bool cylx = !world && !in->art && ult_vfx_attack_cylinder(p->eff->h[in->handle].name, m->name);
    const bool smkx = !world && !in->art && ult_vfx_attack_smoke_mesh(p->eff->h[in->handle].name, m->name);
    if (!me || !me->ni || (!s_ax_ok && !world)) return false;
    // the frame: the instance's axes; a weapon's in its model's convention like a fighter's (z along its flight, x across: Link's beam crescent stands
    // facing the camera in the game, pbnd l_fs 320-326), turned by the request's rotation
    f32 AX[3][3];
    if (world) memset(AX, 0, sizeof AX), AX[0][0] = AX[1][1] = AX[2][2] = 1.0F;
    else memcpy(AX, s_ax, sizeof AX);
    if (world && hit_model_turn(p, in, m)) {
        const f32 qd[3] = { in->q[0] * 57.29578F, in->q[1] * 57.29578F, in->q[2] * 57.29578F };   // (the hit request's rotation, radians)
        ult_vfx_axes_turn(qd, AX);
    }
    // (PB-U-PTCL2, claim ult.vfx.weapon-frame: the instance's axes are that frame already, with the weapon's stretch; SM_ULTFX_ARTAX=0: rebuilt here as before)
    if (in->art && !(s_ax_ok && envf("SM_ULTFX_ARTAX", 1.0F) != 0.0F)) {
        const f32 fx = in->fx < 0 ? -1.0F : 1.0F;
        memset(AX, 0, sizeof AX);
        AX[0][2] = -fx, AX[1][1] = 1.0F, AX[2][0] = fx;
        ult_vfx_axes_turn(in->rot, AX);
    }
    // The frame kept upright (world y), turned only about it, for the emitters with 0x754 bit 24 (PB-E-MT's experiment, on since PB-X-DRAW: claim
    // ult.vfx.upright-frame, the rule in ult_draw_rules.h ult_vfx_upright_frame). SYS_PIYOPIYO's ring (line1, on the head joint) lies round the head as in
    // the game (sp_mewtwo_disable_hit 408-416) instead of standing as a vertical streak. SM_PBND_NOUPRIGHT=1: the joint's frame as before.
    // (Not a weapon's: its frame above is its model's convention turned by the request, which this would drop.)
    // R5-ULT-FX (claim ult.vfx.vnode-no-upright): not on a virtual node. King Dedede's DEDEDE_VACUUM funnels and ribbons (0x754 = 0x1010001, on virtualmouth)
    // draw in the node's whole frame in the game (their set matrices in sp_dedede_inhale_miss: y 10 degrees off the world's up with his head); levelled from
    // the head joint, whose x points up, the frame fell apart and the cyan ribbon rose 20 units over him. SM_ULTFX_VNODE_UPRIGHT=1: levelled, as before.
    if (!in->art && !SM_ENV_ONCE("SM_PBND_NOUPRIGHT") && ult_vfx_upright_frame(d) && !(in->vnode && !SM_ENV_ONCE("SM_ULTFX_VNODE_UPRIGHT"))) {
        // (PB-E8-FOX, claim ult.vfx.upright-frame: the upright frame is the joint's alone; the request's own rotation turns it after. Fox's smash arc (FOX_SMASH_ARC,
        // 0x754 = 0x1000100, request rotation 180 / -160 / 70) is a tilted crescent in the game, a level ring edge-on when the rotation was taken out with the joint's turn)
        if (in->rot[0] != 0.0F || in->rot[1] != 0.0F || in->rot[2] != 0.0F) {
            UvInst bare = *in;
            memset(bare.rot, 0, sizeof bare.rot);
            if (s_dw) inst_axes(&bare, s_dw, AX);
        }
        f32 x[3] = { AX[0][0], 0.0F, AX[0][2] }, l = sqrtf(x[0] * x[0] + x[2] * x[2]);
        if (l < 1e-4F) x[0] = 1.0F, x[2] = 0.0F, l = 1.0F;
        x[0] /= l, x[2] /= l;
        AX[0][0] = x[0], AX[0][1] = 0.0F, AX[0][2] = x[2];
        AX[1][0] = 0.0F, AX[1][1] = 1.0F, AX[1][2] = 0.0F;
        AX[2][0] = -x[2], AX[2][1] = 0.0F, AX[2][2] = x[0];
        ult_vfx_axes_turn(in->rot, AX);
        // (R7-U-HITFX, claim ult.vfx.hit-set-frame: a cut / sting set's frame is the world's turned by the hit request's rotation, so its upright frame is the
        // world's and the request's turn comes after it, as above: SYS_HIT_CUT line1_alpha (0x754 = 0x1000001) leaves the contact 15 degrees over the
        // horizontal in sp_cloud_hit 336; flattened to the upright frame it lay level)
        hit_frame(p, in, AX);
    }
    // PB-E7-MARIO (claim ult.vfx.attack-cylinder): the attack lines' cylinder (p_cmnattackline_cylinder1 / _b: a tube along the model's z, record kind 3, no start
    // angle or turn of its own) lies along the fighter's facing in the game (sp_mario_moves_fx 342 .. 345: the orange glow from behind the hip to past the fist), so the
    // model's z is the script frame's x (forward), its x the script's z. The script frame (x forward, z across) stood it end-on to the camera.
    if ((cylx || smkx) && !in->tfr && ult_vfx_swap_axes()) ult_vfx_attack_cylinder_axes(AX);   // (a flagged request's axes are the joint's already; every "top" request's since claim ult.vfx.joint-axes)
    if (upm && !s_up_cur) {   // one model per live particle of the record's emission
        if (!d[0x750]) return true;
        // PB-U-PTCL2 (claim ult.vfx.stripe-emitter): an emitter with a stripe section draws a ribbon through its particles, its size the ribbon's width: the
        // game's PALUTENA_WAND_LIGHT4 trace1_2 (EP01, size 8.5) is one 26-index strip 30 units long (fragment 944a46c8) where the record's model at that
        // size was eight additive discs 400 units across. The ribbon itself is not drawn yet (divergence ult.vfx.stripe-open); a stripe emitter without a model keeps
        // its quads, as wide as the ribbon (up_draw). SM_ULTFX_STRIPEQUAD=1: the models as before.
        if (m->stripe && !SM_ENV_ONCE("SM_ULTFX_STRIPEQUAD")) return true;
        UpP *pt = malloc(sizeof *pt * UP_MAX);
        if (!pt) return true;
        const u32 np = up_eval(d, m->ea, in->seed ^ (s_up_ei * 0x9E3779B1u), (f32)in->age, in->stopa ? (f32)(in->stopa - 1) : -1.0F, pt, UP_MAX);
        if (np) {   // (the roster sweep's bound check, SM_ULTFX_BOUND: the model's extent x the particle's size x the request's)
            f32 ext = 0.0F, smax = 0.0F, cover = 0.0F;
            for (u32 i = 0; i < me->nv; i++) ext = fmaxf(ext, fmaxf(fabsf(me->pos[i][0]), fmaxf(fabsf(me->pos[i][1]), fabsf(me->pos[i][2]))));
            for (u32 i = 0; i < np; i++) {
                const f32 sz = 2.0F * ext * fmaxf(fabsf(pt[i].sc[0]), fmaxf(fabsf(pt[i].sc[1]), fabsf(pt[i].sc[2]))) * in->scale / u->unit;
                smax = fmaxf(smax, sz), cover += sz * sz * fminf(fmaxf(pt[i].a0, 0.0F), 1.0F) * 0.5F;
            }
            up_bound(p->eff->h[in->handle].name, m->name, np, smax, cover, d[0x89E] == 1);
        }
        const bool nofollow = up_stays(d), posonly = up_follow_pos(d);
        for (u32 i = 0; i < np; i++) {
            s_up_cur = &pt[i];
            f32 pb[3], axb[3][3], ax0[3][3];
            bool axokb = false;
            const bool ok0 = s_ax_ok;
            if (nofollow && (pt[i].age >= 1.0F || pt[i].ef < 1.0F) && uv_frame_made(in, (u32)pt[i].age, pt[i].ef, pb, axb, &axokb)) {   // (claim ult.vfx.particle-follow: the frame of the tick the particle was made on)
                memcpy(ax0, s_ax, sizeof ax0);
                s_ax_ok = axokb;
                if (axokb) memcpy(s_ax, axb, sizeof axb);
                pbnd_mesh(u, p, in, posonly ? pos : pb, m, start, life, view, dl);   // (0x753 = 2: the place of now, the axes of its birth)
                memcpy(s_ax, ax0, sizeof ax0), s_ax_ok = ok0;
            } else pbnd_mesh(u, p, in, pos, m, start, life, view, dl);
        }
        s_up_cur = NULL;
        free(pt);
        return true;
    }
    const UpP *const uq = s_up_cur;
    UpEm uem;   // (the emitter's transform and colours: at its clock, animations included, for the record's particles; the record's alone for the earlier draws)
    if (uq) up_emitter(m, (f32)in->age, &uem);
    else {
        UltEffEmitter bare = *m;
        memset(bare.ea, 0, sizeof bare.ea);
        up_emitter(&bare, 0.0F, &uem);
    }
    if (!uq && (life == 0 || life > 600 || in->age < start)) return true;
    const f32 age = uq ? uq->age : (f32)(in->age - start);
    if (!uq && age >= (f32)life) return true;
    // PB-EFFECTS-RESEARCH: the game draws these with the effect shader family of the stages (claim ult.vfx.fighter-mesh-eft: DK's smash slap's fragment
    // program is T = s0 x s1 x s2, colour mix(colour1, colour0, T) x 0.5 x 0x3B0, alpha T.a x alpha x the set's alpha); the second and third samplers
    // and their uv animation (0x2C0 + 0x50 k) are what cut the slap's ring into the game's partial arc. SM_PBND_NOEFT=1: the old one-texture draw.
    VfxState st = vfx_state_default();
    // (the attack lines' cylinder: the one-texture draw; the EFT combine drew it a flat rod, ult.vfx.attack-cylinder)
    const bool refr = ult_vfx_rec_refraction(d);   // (PB-W-UFX-RENDER, claim ult.vfx.refraction-draw: a ripple of the scene, up_refract below)
    const bool eft = !SM_ENV_ONCE("SM_PBND_NOEFT") && !cylx && !refr && eft_state(u, p, m, &st);
    s32 t0 = ult_eff_emitter_tex(p->eff, m, 0);
    if (eft) {
        if (u->gpu.tex_create && (!st.tex || ((st.eft & EFT_T1) && !st.tex2) || ((st.eft & EFT_T2) && !st.tex3))) return true;
        st.eft_k[2] = in->alpha < 1.0F ? in->alpha : 1.0F;
        // (claim ult.vfx.colour-display: the program's 0.5 is the scene target's scale, undone by the tone map; an evaluated particle's colour x 0x3B0 as it is.
        // The earlier draws (no particle) keep the half they were compared with.)
        st.eft_k[3] = rdf(d + 0x3B0) * (s_up_cur ? 1.0F : 0.5F) * envf("SM_PBND_EFTC", 1.0F);
    } else {
        st = vfx_state_default();
        if (t0 >= 0 && strstr(p->eff->tex[t0].name, "indirect")) t0 = ult_eff_emitter_tex(p->eff, m, 1);   // (a refraction map first: the colour is the second sampler's)
        st.tex = t0 >= 0 ? tex_of(u, p, t0) : 0;
        if (t0 >= 0 && !st.tex && u->gpu.tex_create) return true;
    }
    st.soft = ult_vfx_rec_soft(d);   // (PB-W-UFX-SOFT, claim ult.vfx.soft-particle: 844 of the 1106 soft emitters are meshes: DK's spin wind rings, the slashes)
    up_box(&st, m);   // (PB-W-UFX-SOFT2, claim ult.vfx.stage-box-fade)
    // ENTRY-FX (claim ult.vfx.model-alpha-one): a model's sampler 0 whose alpha source is 2 (one) on its own colour (0x900 = 0, 0x903 = 2) draws opaque: the
    // mesh is the shape. Banjo-Kazooie's entrance jigsaw piece (BUDDY_ENTRY jigsaw_start_a / _mid / _end: a piece-shaped model, ef_buddy_flare00, alpha blend) is
    // solid navy in the game's frames; with the texture's own alpha it was half see-through, the stage showing through it (2026-12-28 playtest, banjo 1).
    // Models only: a sprite with the byte takes its shape from another sampler (the erosion, ult_vfx_ptcl_draw.inc). SM_PBND_NOALPHAONE=1: as before.
    const bool one0 = uq && t0 >= 0 && d[0x900] == 0 && d[0x903] == 2 && !SM_ENV_ONCE("SM_PBND_NOALPHAONE");
    if (one0) {
        const u32 tr = tex_rec_k(u, p, eft ? ult_eff_emitter_tex(p->eff, m, 0) : t0, 7);   // (tex_rec_k's colour source 0 (rgb), alpha source 2 (one))
        if (tr) st.tex = tr;
    } else if (uq && t0 >= 0) {   // (the record's alpha source for sampler 0)
        const u32 tr = tex_rec_d(u, p, eft ? ult_eff_emitter_tex(p->eff, m, 0) : t0, d);
        if (tr) st.tex = tr;
    } else if (t0 >= 0 && rec_picture(u, p, eft ? ult_eff_emitter_tex(p->eff, m, 0) : t0, d)) {
        const u32 tr = tex_rec_k(u, p, eft ? ult_eff_emitter_tex(p->eff, m, 0) : t0, 2);
        if (tr) st.tex = tr;
    }
    // PB-U-DRAWDIFF (claim ult.vfx.record-state): the draw state is the record's, for a model as for a sprite. 0x89E: 0 alpha, 1 additive, 2 subtractive (the game's
    // blend of Fox's Reflector ring ref1_2 is reverse-subtract SrcAlpha / One: VFX_BLEND_SUBA, claim ult.vfx.blend-kinds); 0x899 the depth test (LEQUAL, no
    // depth write: every effect draw of the game's Fox and Pikachu specials but one has it, and 1676 of the 1685 records of ef_common and their two packages).
    // SM_PBND_NOZ=1: no depth test, as before.
    st.blend = d[0x89E] == 1 ? VFX_BLEND_ADD : d[0x89E] == 2 ? VFX_BLEND_SUBA : VFX_BLEND_ALPHA;
    st.flags = (uq ? up_wrap(d) : VFX_REPEAT) | (ult_vfx_rec_ztest(d) && !SM_ENV_ONCE("SM_PBND_NOZ") ? VFX_ZTEST : 0);
    // PT1230 (claim ult.vfx.sampler-axis-wrap): a model's first sampler clamped along one axis (record byte 0x9F8 / 0x9F9 = 2; 0 mirror, 1 repeat) wraps
    // per axis: repeated in both, Donkey Kong's ground-pound wall (P_DonkeyHandSlap impact2: u repeat, v clamp) drew its texture's bottom row again as a
    // wavy band over its spikes, the playtest's "sine wave" (2026-12-30 donkeykong-fox 9). SM_ULTFX_WRAPBOTH=1: as before.
    if ((d[0x9F8] == 2) != (d[0x9F9] == 2) && d[0x9F8] <= 2 && d[0x9F9] <= 2 && !SM_ENV_ONCE("SM_ULTFX_WRAPBOTH")) {
        static const u8 kAx[3] = { 2u, 1u, 0u };   // (record code -> VfxState code)
        st.wrap0 = (u8)(16u | kAx[d[0x9F8]] | kAx[d[0x9F9]] << 2);
    }
    // PT1230b ULT-YOSHI (claim ult.vfx.sampler0-clamp-own): a first sampler clamped on both axes stays clamped when another sampler repeats (up_wrap then repeats
    // the whole draw). SYS_ATTACK_ARC_D's ArcAlpha1 (ef_cmn_line16 clamped 2 / 2, ef_cmn_grade00 repeated in u) drew its streak round the whole ring, a full
    // circle about Yoshi's jab where the game shows the one stretch of line16 over the kick (the playtest of 2026-12-30, yoshi-fox 3; sidebyside
    // sp_yoshi_nrm_jab 455 .. 467; the draw log's set axes equal the game's). SM_ULTFX_WRAP0SHARED=1: as before
    if (uq && d[0x9F8] == 2 && d[0x9F9] == 2 && (st.flags & VFX_REPEAT) && !(st.wrap0 & 16) && !SM_ENV_ONCE("SM_ULTFX_WRAP0SHARED")) st.wrap0 = 16u;
    // PB-U-STEVE3 (claim ult.vfx.custom-uv): a custom-uv emitter's first sampler slides along u by the status code's offset; its u is clamped (0x9F8 = 2), so
    // the gauge's opaque head (ef_shulk_gauge00: the first 13 of 128 columns) stretches over the bar as the offset grows. Repeated in u (up_wrap's rule
    // for a sampler with one repeated axis) the head tiled into stripes. SM_ULTFX_CUVSIGN=-1: the other sense.
    // R10-U-INKLING2 (claim ult.r10.ink-gauge-uv): Inkling's CHARGE_INK gauge (P_InklingGaugeUV gaugeUV, P_InklingGaugeMarker marker1) has the custom-uv record
    // (0x924 = 4, 0x928 bit 8) with 0xA58 = 0; its status code slides it in v each frame (the tank's fill, the bomb's cost). Such an emitter takes the offset
    // as well, without the clamp rule (no offset given: as before). SM_ULTFX_NOCUV0=1: off.
    const bool cuvk = (ult_vfx_rec_custom_uv(d) || (ult_vfx_rec_custom_uv0(d) && (in->cuv[0] != 0.0F || in->cuv[1] != 0.0F) && !SM_ENV_ONCE("SM_ULTFX_NOCUV0"))) && !SM_ENV_ONCE("SM_ULTFX_NOCUV");
    const f32 cuvs = envf("SM_ULTFX_CUVSIGN", 1.0F);
    if (cuvk && ult_vfx_rec_custom_uv(d) && d[0x9F8] == 2) st.flags &= (u8)~(VFX_REPEAT | VFX_MIRROR_S | VFX_MIRROR_T);   // (PB-U-FXFIX: an arc's streak slides off a clamped sheet; repeated it filled the whole model)
    const f32 t = uq ? uq->t : age / (f32)life;
    if (refr) {
        const f32 dz = (view->inv_view[0][3] - pos[0]) * view->inv_view[0][2] + (view->inv_view[1][3] - pos[1]) * view->inv_view[1][2] + (view->inv_view[2][3] - pos[2]) * view->inv_view[2][2];
        if (!up_refract(u, p, m, t, fabsf(dz), &st)) return true;
    }
    const u32 n0 = rd32(d + 0x60), n1 = rd32(d + 0x64), n2 = rd32(d + 0x68), n4 = rd32(d + 0x70);
    f32 c0[3] = { rdf(d + 0x9A0), rdf(d + 0x9A4), rdf(d + 0x9A8) }, c1[3] = { rdf(d + 0x9B0), rdf(d + 0x9B4), rdf(d + 0x9B8) };
    f32 a0 = rdf(d + 0x9AC), sc[3] = { 1.0F, 1.0F, 1.0F }, av[3] = { a0, a0, a0 };
    if (n0) eval_ckeys(d + 0x3C0, n0, t, c0);
    if (n2) eval_ckeys(d + 0x4C0, n2, t, c1);
    if (n1) eval_ckeys(d + 0x440, n1, t, av);
    if (n4) eval_keys(d + 0x600, n4, t, sc);
    if (uq) {
        memcpy(c0, uq->c0, sizeof c0), memcpy(c1, uq->c1, sizeof c1);
        for (int c = 0; c < 3; c++) c0[c] *= uem.c0[c], c1[c] *= uem.c1[c];   // (the emitter's own colours: the game's set colour words carry them, SYS_ATTACK_ARC arc1_add 0.45)
        av[0] = uq->a0 * (m->ea[ULT_EA_ALPHA0] ? uem.c0[3] : 1.0F), sc[0] = sc[1] = sc[2] = 1.0F;   // (an animated emitter alpha: claim ult.vfx.emitter-anim)
    }
    u8 prim[4], env[4];
    // (the game's colours are linear, its scene HDR then tone mapped; our effect pass draws encoded colours: the EFT path encodes them, 1 / 2.2, gain included)
    const f32 enc = eft && !SM_ENV_ONCE("SM_PBND_LINCOL") ? 1.0F / 2.2F : 1.0F;
    f32 tl[3];   // (PB-E6-INK: a linear script colour is stored encoded for the sprite paths: decoded here, where the colours are linear until enc)
    for (int c = 0; c < 3; c++) tl[c] = in->tenc && eft ? powf(in->tint[c], 2.2F) : in->tint[c];
    // (the attack lines are orange in the game and white in the record: the tint draw_attack fits for line1 / line2, applied to the cylinder too, ult.vfx.attack-cylinder)
    if (!in->cec && !world && !in->art && ult_vfx_attack_glow(p->eff->h[in->handle].name, m->name))
        tl[0] *= envf("SM_ULTFX_ATKR", 1.0F), tl[1] *= envf("SM_ULTFX_ATKG", 0.55F), tl[2] *= envf("SM_ULTFX_ATKB", 0.12F);
    // (a colour above 1, the attack lines' (3, 0.7, 0.2): its excess rides in the program's gain, the vertex colours being 8-bit)
    f32 hk = 1.0F;
    if (uq && eft)
        for (int c = 0; c < 3; c++) hk = fmaxf(hk, fmaxf(c0[c], c1[c]) * tl[c]);
    hk = fminf(hk, 16.0F);
    if (hk > 1.0F) st.eft_k[3] *= hk;
    for (int c = 0; c < 3; c++) prim[c] = u8c(powf(fmaxf(c0[c] * tl[c] / hk, 0.0F), enc)), env[c] = u8c(powf(fmaxf(c1[c] * tl[c] / hk, 0.0F), enc));
    // PT1219 (claim ult.vfx.eft-colour-kind-models): the colour combine 0x8F8 = 1 is texture x colour 0, no colour 1, as uv_mesh_eft
    // draws it. Bayonetta's attack arcs (BAYONETTA_ATTACK_ARC1_BLUE line1 / line2: combine 1, colour 1 white, a blue texture) were drawn mix(white, white, t):
    // pure white discs where the game shows the texture's blue (the playtest's bayonetta-fox 3, nair and up air). SM_PBND_OLDCOMB1=1: as before.
    if (eft && d[0x8F8] == 1 && !refr && !SM_ENV_ONCE("SM_PBND_OLDCOMB1")) env[0] = env[1] = env[2] = 0;
    // R4-U-FXA (claim ult.vfx.eft-colour-kind-models): combine 0 is colour 0 alone, the texture giving only the alpha, as the sprite paths already draw it
    // (ult_vfx_ptcl_draw.inc). Mewtwo's Shadow Ball sphere (sphere1: colour 0 near black, colour 1 white) was drawn mix(white, black, t): a light pink ball
    // where the game's is dark purple (sp_mewtwo_shadowball_far 480 .. 520). SM_PBND_OLDCOMB0=1: as before.
    if (eft && d[0x8F8] == 0 && !refr && !SM_ENV_ONCE("SM_PBND_OLDCOMB0")) env[0] = prim[0], env[1] = prim[1], env[2] = prim[2];
    // (PB-W-UFX-SOFT2, claim ult.vfx.refraction-colour: a refraction model's colours combine as its sprites' do, up_draw's refr2: colour gain 2, prim = colour 0 -
    // colour 1 / 2, env = colour 1 / 2 under combine 2; 2 x scene x colour 0 under combine 1)
    const bool refr2 = refr && !eft && hk <= 1.0F && (d[0x8F8] == 1 || d[0x8F8] == 2) && !SM_ENV_ONCE("SM_ULTFX_REFRACTOLD");
    if (refr2) {
        st.eft_k[3] = 2.0F;
        for (int c = 0; c < 3; c++) {
            const f32 e = d[0x8F8] == 2 ? 0.5F * (f32)env[c] : 0.0F;
            prim[c] = u8c(fmaxf((f32)prim[c] - e, 0.0F) / 255.0F), env[c] = u8c(e / 255.0F);
        }
    } else if (refr || rec_picture(u, p, eft ? ult_eff_emitter_tex(p->eff, m, 0) : t0, d)) env[0] = env[1] = env[2] = 0;   // (a refraction: the scene x colour 0)   // (an opaque picture: texture x colour 0, claim ult.vfx.opaque-picture)
    if (smkx)   // (PB-E8-FOX: the game's smoke wedges are opaque white where the record's colour is a light grey, as the clouds' ATKWHITE)
        for (int c = 0; c < 3; c++) prim[c] = u8c(((f32)prim[c] / 255.0F) * 0.15F + 0.85F);
    if (eft) st.eft_k[3] = powf(st.eft_k[3], enc);
    // R4-U-FXA (claim ult.vfx.eft-alpha-over-one): an alpha above 1 (SYS_ICE's ice_add: 2) is the program's, unclamped (the shader's alpha gain: the part above 1
    // brightens the colour); in the 8-bit vertex alpha it was cut to 1, and PK Freeze's block drew faint. Additive blends only (0x89E = 1): under the alpha
    // blend the game's src x a + dst x (1 - a) darkens the scene behind, which the gain cannot draw (Thunder Jolt's ball went white). SM_PBND_ALPHACLAMP=1: as before.
    f32 aa = av[0];
    if (eft && aa > 1.0F && d[0x8F9] != 4 && d[0x89E] == 1 && !SM_ENV_ONCE("SM_PBND_ALPHACLAMP")) st.eft_k[2] *= fminf(aa, 4.0F), aa = 1.0F;
    prim[3] = u8c(aa * (eft ? 1.0F : in->alpha < 1.0F ? in->alpha : 1.0F) * envf("SM_PBND_MALPHA", 1.0F)), env[3] = 0;
    f32 dth = -1.0F;   // (claim ult.vfx.alpha-dissolve: the threshold, against the texture's alpha x the model's vertex alpha; the set's alpha in prim's, alpha 1 the gain)
    if (uq && d[0x8F9] == 4) {
        f32 ta = in->alpha < 1.0F ? in->alpha : 1.0F;
        dth = up_dissolve(&st, uq->a0, uq->a1, &ta);
        prim[3] = u8c(ta);
        if (st.cmp0 != VFX_CMP_ALWAYS) dth = -1.0F;   // ($SM_ULTFX_DISSOLVETEST)
    }
    if (prim[3] == 0) return true;
    // sizes: the request size (in->scale / unit) scales the model (claim ult.vfx.fighter-mesh-xform: the set matrix of the game's draws carries it, DK's
    // smash slap 1.9 and down smash lines 0.9 x 0x9C0 x the keys, evaluated with the game's own vertex program); the earlier finding that it did not
    // came from frames where only the slap's partial arc shows. SM_PBND_NOMSIZE=1: size 1 (the PB-NOTES-D fit).
    // (a FOOT_EFFECT / LANDING_EFFECT's ground models at 0.45 x as well: SYS_V_SMOKE_A's splashes at DK's down smash hands, dk_ds 534-536, fitted by eye)
    const f32 rsz = SM_ENV_ONCE("SM_PBND_NOMSIZE") ? 1.0F : in->scale / u->unit * art_grow_scale(in);   // (R5-U-LOOKS2: the Charge Shot ball's growth)
    // (the attack lines' cylinder is 1.6 x the record's size against Mario's jab at sp_mario_moves_fx 343: 25 units long, a blob 4 thick at the fist, ult.vfx.attack-cylinder)
    const f32 k = rsz * envf("SM_PBND_MK", 1.0F) * (in->foot && !uq && !(smkx && !strncmp(p->eff->h[in->handle].name, "SYS_H_SMOKE", 11)) && !(ult_vfx_whirlwind(p->eff->h[in->handle].name) && !SM_ENV_ONCE("SM_PBND_WWFOOT")) ? envf("SM_PBND_FOOTK", 0.45F) : 1.0F)   /* (the horizontal smokes' wedges at the full size: Fox Illusion's start, frames of sp_fox_ground 486 .. 489; SYS_ATK_SMOKE's stay at 0.45) */ * (cylx && !uq ? envf("SM_ULTFX_ATKCYLK", 1.25F) : 1.0F);
    f32 S[3] = { uq ? uq->sc[0] : rdf(d + 0x9C0) * sc[0], uq ? uq->sc[1] : rdf(d + 0x9C4) * sc[1], uq ? uq->sc[2] : rdf(d + 0x9C8) * sc[2] };
    // PT1230b (claim ult.vfx.ground-flare-model): an additive glow model laid flat (facing kind 0x8AA 3 / 4 / 6) on a gradient ramp (ef_cmn_grade*) has its
    // size track taken from its first key: Chrom's Flare Blade ground flash (CHROM_VOLCANO_F flareGroundAdd1: cmn_flare1, radius 24.5, 0x9C0 1.4, keys
    // 4.16 -> 1.07 -> 1.75) tints the floor about 25 units around him in the game's frames (sp_chrom_neutral 348 .. 349); at 4.16 x it was 127 units and lit
    // the whole stage yellow. SM_PBND_NOFLATKEY0=1: the keys as they are.
    if (uq && t0 >= 0 && d[0x89E] == 1 && (d[0x8AA] == 3 || d[0x8AA] == 4 || d[0x8AA] == 6) && rd32(d + 0x70) > 1 && strstr(p->eff->tex[t0].name, "_grade") && !SM_ENV_ONCE("SM_PBND_NOFLATKEY0"))
        for (int c = 0; c < 3; c++) {
            const f32 k0 = rdf(d + 0x600 + 4 * c);
            if (k0 > 1.0F) S[c] /= k0;
        }
    // PT1230b (claim ult.demon.blaster-fx): the Devil Blaster's beam (DEMON_BLASTER_BEAM: unit-long models along y) reaches from Kazuya's eyes to the shot,
    // which flies param_blaster speed (10) a tick for its life (17): y x 10 x (age + 1), at most 170.
    // (lightning1, the bolt along it: its start angle and spin, z pi and y pi a frame, are not ours yet: stretched, it ran the other way; divergence
    // ult.demon.blaster-bolt)
    if (!strcmp(p->eff->h[in->handle].name, "DEMON_BLASTER_BEAM") && strcmp(m->name, "lightning1") && !SM_ENV_ONCE("SM_ULTFX_NODBLFX")) S[1] *= fminf(10.0F * (f32)(in->age + 1u), 170.0F) * envf("SM_ULTFX_DBLLEN", 1.0F);
    uem.t[0] *= wax_face(in);   // (claim ult.r10.ink-gauge-side)
    const f32 *es = uem.s, *et = uem.t, *er = uem.r;
    // (claim ult.vfx.emitter-scale-anim-places: an emitter's animated scale (EAES) spreads its particles, not their models. Palutena's Autoreticle arrows
    // (PALUTENA_TARGET target2_1: scale 8 -> 2.4 over five frames) come in from far out at the model's own size in the game (sp_palutena_ground 348-352);
    // with the scale on the model too they were three to five times the game's. The record's own scale (0x7A0) still sizes the model. SM_ULTFX_EASMESH=1: as before.)
    f32 esm[3] = { es[0], es[1], es[2] };
    if (uq && m->ea[ULT_EA_SCALE] && !SM_ENV_ONCE("SM_ULTFX_EASMESH"))
        for (int c = 0; c < 3; c++) esm[c] = rdf(d + 0x7A0 + 4 * c) > 0.0F ? rdf(d + 0x7A0 + 4 * c) : 1.0F;
    const f32 dk = rdf(d + 0x72C), nfr = age;
    const f32 spin = dk > 0.0F && dk < 0.9999F ? dk * (1.0F - powf(dk, nfr)) / (1.0F - dk) : nfr;
    // the start angles 0x700: applied for emitter kind 0x8C4 without bit 3 (DK's smash slap, kind 19: the game's particle turn is Ry(0x704 + the spin)), not
    // for kind 27 (his down smash lines, Mario's cape wind: the spin alone), measured with the game's vertex program (claim ult.vfx.fighter-mesh-xform)
    // PB-E-MT: and only when the record's 0x754 low byte is set (DK's smash slap 0x1: Ry(50) applied, measured); Mewtwo's tail swipes (P_MewtwoTailAttack*,
    // kind 19, 0x754 = 0x100, start Rx(90)) lie flat along the tail's sweep in the game (sp_mewtwo_nrm_ftilt 449-452), where the Rx(90) stood them up as
    // camera-facing arcs. 189 mesh emitters of 59 packages have a start angle with that byte clear (claim ult.vfx.mesh-start-angle-754). SM_PBND_NO754=1: the old rule.
    const bool on = SM_ENV_ONCE("SM_PBND_NO754") ? !(rd32(d + 0x8C4) & 8u) : ult_vfx_mesh_start_angles(d);
    const f32 ik = SM_ENV_ONCE("SM_PBND_INITROT") ? 1.0F : SM_ENV_ONCE("SM_PBND_NOINITROT") ? 0.0F : on ? 1.0F : 0.0F;
    f32 pr[3] = { uq ? uq->rot[0] : ik * rdf(d + 0x700) + rdf(d + 0x720) * spin, uq ? uq->rot[1] : ik * rdf(d + 0x704) + rdf(d + 0x724) * spin, uq ? uq->rot[2] : ik * rdf(d + 0x708) + rdf(d + 0x728) * spin };
    // PT1230 (claim ult.vfx.mesh-particle-start-angle): a model particle takes the same rule's start angle on an axis its record does not let turn (0x8B0 + c clear:
    // the evaluator gives it no angle there, the sprites' rule). DK's Headbutt spark (DONKEY_HEADBAT ring1_back / _front: p_donkeygiantpunch_impact0, a crown
    // rising 70 along its y, kind 19, 0x754 = 0x1000001, start Rx(90), y flag only) lies with its crown along the set's -z in the game's draws, behind and below
    // his lowered head (sp_donkey_ground 502 .. 509, the draw log's centres); standing on its y it rose over his head (the playtest of 2026-12-30, donkeykong 10).
    // SM_PBND_NOPSTART=1: as before.
    if (uq && on && !SM_ENV_ONCE("SM_PBND_NOPSTART"))
        for (int c = 0; c < 3; c++)
            if (!d[0x8B0 + c]) pr[c] += rdf(d + 0x700 + 4 * c);
    f32 us = rdf(d + 0x2E0), vs = rdf(d + 0x2E4);
    if (us == 0.0F) us = 1.0F;
    if (vs == 0.0F) vs = 1.0F;
    const f32 slk = ult_vfx_rec_uv_slides(d, 0) || getenv("SM_ULTFX_SLIDEALL") ? 1.0F : 0.0F;   // (claim ult.vfx.uv-translate-flag: the slide where the sampler compiles it in)
    const f32 uvt = age + in->facc + in->crawl;   // (the texture clock: its fraction (a set rate of 1.5 steps it 1.5, 3, 4.5 in the game) and the hit stop's creep, claim ult.vfx.hitstop-creep)
    const f32 su = rdf(d + 0x2C0) * uvt * slk, sv = rdf(d + 0x2C4) * uvt * slk;
    // PT1230b (claim ult.vfx.facing-kind-1): facing kind 1 turns to the camera as kind 0 does. Samus's charge ball flash (SAMUS_CSHOT_BULLET flash1,
    // p_samuschargeshotbullet_flash1, a star in its y-z plane) is flat toward the camera in the game's draws (world extent 19 x 22 x 3.3, pt_samus_cshot_full 618)
    // where the effect frame laid it edge on, a thin streak across the ball. SM_PBND_K1FRAME=1: kind 1 in the effect frame, as before.
    const bool bb = d[0x8AA] == 0 || (d[0x8AA] == 1 && !SM_ENV_ONCE("SM_PBND_K1FRAME"));
    // (PB-U-FXFIX: a particle's model shows one cell of sampler 0's sheet, the texture pattern of the record, as its sprites do)
    f32 cu = 0.0F, cv = 0.0F, cdu = 1.0F, cdv = 1.0F;
    if (uq) {
        const f32 fc = rdf(d + 0x308), fr = rdf(d + 0x30C);
        const u32 cols = fc >= 1.0F && fc <= 32.0F ? (u32)(fc + 0.5F) : 1, rows = fr >= 1.0F && fr <= 32.0F ? (u32)(fr + 0.5F) : 1, cell = up_cell(d, 0, uq) % (cols * rows);
        cdu = 1.0F / (f32)cols, cdv = 1.0F / (f32)rows, cu = (f32)(cell % cols) * cdu, cv = (f32)(cell / cols) * cdv;
    }
    // Facing kinds 4 and 6 are polygons in the x-z plane (claim ult.vfx.plane-emitters: they lie in the ground plane at rest): with the emitter's Rx(90) of 0x788 DK's
    // Spinning Kong wind then lies round him (pbnd dk_hi 760-768), where kind 3 (DK's down smash lines, the same Rx in 0x788 undone by the request) stands
    // (not the world-placed coin: laid into x-z it stood edge-on to the camera, a thin line 10 over the hit; upright, its turn about y (0x724, 15 degrees a frame) spins it
    // like a coin: claim ult.vfx.coin)
    bool xz = !bb && !world && (d[0x8AA] == 4 || d[0x8AA] == 6);
    if (xz && d[0x8AA] == 6 && !SM_ENV_ONCE("SM_PBND_K6LAY")) {   // (ENTRY-FX, claim ult.vfx.plane-emitter-k6-standing: a kind 6 model lies down only when it is flat in its x-y plane)
        f32 zlo = 1e30F, zhi = -1e30F, xyext = 0.0F, lo3[3] = { 1e30F, 1e30F, 1e30F }, hi3[3] = { -1e30F, -1e30F, -1e30F };
        for (u32 i = 0; i < me->nv; i++) {
            zlo = fminf(zlo, me->pos[i][2]), zhi = fmaxf(zhi, me->pos[i][2]);
            xyext = fmaxf(xyext, fmaxf(fabsf(me->pos[i][0]), fabsf(me->pos[i][1])));
            for (int a = 0; a < 3; a++) lo3[a] = fminf(lo3[a], me->pos[i][a]), hi3[a] = fmaxf(hi3[a], me->pos[i][a]);
        }
        // (PT1230: a ring already flat in its x-z plane lies down too, claim ult.vfx.plane-emitter-k6-xz-ring)
        xz = SM_ENV_ONCE("SM_PBND_K6RINGSTAND") ? ult_vfx_k6_lays(zhi - zlo, xyext) : ult_vfx_k6_lays(zhi - zlo, xyext) || ult_vfx_k6_lays3(hi3[0] - lo3[0], hi3[1] - lo3[1], hi3[2] - lo3[2]);
        // (PT1230b: the record's 0x994 bit 1 lays it whatever its shape, claim ult.vfx.plane-emitter-k6-994)
        xz = xz || (ult_vfx_k6_lays994(rd32(d + 0x994)) && !SM_ENV_ONCE("SM_PBND_NO994"));
    }
    // (a camera-facing model is drawn at 0.45 x: SYS_V_SMOKE_A's crown splash at DK's hands, pbnd dk_ds 533-536, fitted by eye; the oriented ones at 1, DK's down smash lines)
    const f32 bbk = envf("SM_PBND_BBK", uq ? 1.0F : 0.45F);   // (a particle's model at the record's size whatever its facing kind)
    // the particle's axes: the camera's (kind 0) or the effect frame's, both after the emitter's transform
    const f32 cam[3][3] = { { view->inv_view[0][0], view->inv_view[1][0], view->inv_view[2][0] }, { view->inv_view[0][1], view->inv_view[1][1], view->inv_view[2][1] },
                            { view->inv_view[0][2], view->inv_view[1][2], view->inv_view[2][2] } };
    f32 org[3];   // (the matrix T R S: the emitter's translation is not turned by its own rotation)
    for (int a = 0; a < 3; a++) org[a] = pos[a] + (AX[0][a] * et[0] + AX[1][a] * et[1] + AX[2][a] * et[2]) * k;
    // (claim ult.vfx.weapon-stretch-offset: a stretched bolt's emitter offsets are not stretched with its set. Fox's and Falco's bolt emitters stand 3.5 / 4 along
    // the set's z; scaled by the set's z stretch (up to 3) the drawn bolt began 7 to 8 units behind the game's (sp_falco_blaster 332-334, sp_fox_ground 356-357).
    // Only a z stretch with unit x / y (the blasters' and the Gunner's bolts); Thunder's y stretch is left as it was. SM_ULTFX_ETSTRETCH=1: stretched as before.)
    if (in->art && !SM_ENV_ONCE("SM_ULTFX_ETSTRETCH")) {
        f32 n[3];
        for (int r = 0; r < 3; r++) n[r] = sqrtf(AX[r][0] * AX[r][0] + AX[r][1] * AX[r][1] + AX[r][2] * AX[r][2]);
        if (fabsf(n[0] - 1.0F) < 1e-3F && fabsf(n[1] - 1.0F) < 1e-3F && n[2] > 1e-4F && fabsf(n[2] - 1.0F) >= 1e-3F)
            for (int a = 0; a < 3; a++) org[a] = pos[a] + (AX[0][a] * et[0] + AX[1][a] * et[1] + AX[2][a] * et[2] / n[2]) * k;
    }
    if (uq) {   // the particle's place in the emitter's frame
        f32 pl[3] = { uq->pos[0] * es[0], uq->pos[1] * es[1], uq->pos[2] * es[2] }, pw[3];
        pbnd_rot(er, pl, pw);
        for (int a = 0; a < 3; a++) org[a] += (AX[0][a] * pw[0] + AX[1][a] * pw[1] + AX[2][a] * pw[2]) * k;
        // PB-U-LAUNCHFX2 (claim ult.vfx.emitter-velocity): the share of the emitter's velocity at the emission (the flight aura's ring drifts back at 0.3 of it)
        f32 ev[3];
        const f32 vinh = up_vinh(d, in, uq->age, ev);   // (a child's particle: its parent particle's velocity, claim ult.vfx.child-inherit)
        if (vinh != 0.0F) {
            const f32 pa = fminf(uq->age, floorf(uq->life) - 1.0F), g1 = up_geo(rdf(d + 0xC0), pa + 1.0F);
            for (int a = 0; a < 3; a++) org[a] += vinh * ev[a] * g1;
        }
    }
    // claim ult.vfx.camera-offset: the record's 0xD8 moves the emitter's geometry that many units toward the camera (negative: away), whatever the request size.
    // R5-U-LOOKS2 (claim ult.vfx.camera-offset-depth): with offset type 0 (0x8AC) only its depth: each vertex moves along its own eye ray below, the same
    // pixels. Moved as a whole, Wolf's Reflector rings (15 units) drew 12 % large (sidebyside sp_wolf_reflector 340). SM_ULTFX_ZOFFMOVE=1: moved, as before.
    const f32 zo = SM_ENV_ONCE("SM_PBND_NOZOFF") ? 0.0F : ult_vfx_rec_camera_offset(d);
    const bool zdepth = zo != 0.0F && ult_vfx_rec_camera_offset_depth_only(d) && !SM_ENV_ONCE("SM_ULTFX_ZOFFMOVE");
    {
        f32 tc[3] = { view->inv_view[0][3] - org[0], view->inv_view[1][3] - org[1], view->inv_view[2][3] - org[2] };
        const f32 tl2 = sqrtf(tc[0] * tc[0] + tc[1] * tc[1] + tc[2] * tc[2]);
        if (zo != 0.0F && tl2 > 1e-6F && !zdepth)
            for (int a = 0; a < 3; a++) org[a] += tc[a] / tl2 * zo;
    }
    // PB-U-PTCL3 (claim ult.vfx.velocity-model): facing kind 5 on a model is the sprites' rule: the model's y lies along the particle's velocity and its x across
    // it, turned to the camera. The explosion rays (cmn_light1: a flat strip from the particle, 47 long in y, in EDGE_FIRE1_BURST light1, the PK bursts, Bayonetta's
    // quake) leave a point with a speed of 0.0001: a direction and nothing more. Drawn in the emitter's axes they all stood parallel, half the game's spread
    // (twelve rays 105 .. 118 units across where the game's span 211 .. 279). SM_PBND_NOVEL5=1: as before.
    f32 V5[3][3];
    const bool vel5 = uq && d[0x8AA] == 5 && !SM_ENV_ONCE("SM_PBND_NOVEL5");
    if (vel5) {
        f32 vl[3] = { uq->vel[0] * es[0], uq->vel[1] * es[1], uq->vel[2] * es[2] }, vr[3], vw[3];
        const f32 wz[3] = { 0.0F, 0.0F, 1.0F };
        pbnd_rot(er, vl, vr);
        for (int a = 0; a < 3; a++) vw[a] = AX[0][a] * vr[0] + AX[1][a] * vr[1] + AX[2][a] * vr[2];
        ult_vfx_velocity_axes(vw, wz, cam[0], cam[1], V5);   // (the game's program 38a478b0 crosses with the world's z, not the direction to the eye)
    }
    f32 (*W)[3] = malloc(sizeof *W * me->nv);
    bool *ok = malloc(me->ni / 3 + 1);
    if (!W || !ok) {
        free(W);
        free(ok);
        return true;
    }
    // PB-U-MODELS-B (claim ult.vfx.plane-emitter-xz-model): a kind 4 / 6 model that already lies in its x-z plane (its thinnest axis y: the common spin wind
    // p_cmnspinwind_wind1 of DK's Spinning Kong, 45 x 9.6 x 45) takes its own turn (only 0x704's random spin about y for those records) before the lay-down,
    // so the spin stays in the ring's plane; laid down first, the spin tilted each ring to a random angle and some stood facing the camera. SM_PBND_XZPRE=1: as before.
    // R7-U-LOOKS4 (claim ult.vfx.plane-emitter-lay-after): every kind 4 / 6 model is laid down after its own turn, whatever its thin axis. Thunder Jolt's arc
    // (PIKACHU_DENGEKI_BOUND ringlightning1: a ring in its y-z plane, turn (0, 0, pi) as 0x8B0 .. 0x8B2 allow, the emitter's (-pi/2, 0, pi)) has the game's
    // local-to-world map (its draws' vertex program on the logged buffers, sp_pikachu_ground 360 .. 372) R_set x R_emitter x Rx(90) x Rz(pi): laid first,
    // the ring was turned half round the camera axis, its mask's open end on the far side of the bounce (the arc drawn where the game has none, or not at all).
    // SM_PBND_XZTHIN=1: after for the x-z models only, as before; SM_PBND_XZPRE=1: before for all.
    bool lay_after = xz && !SM_ENV_ONCE("SM_PBND_XZPRE");
    // PT1230 (claim ult.vfx.brave-chant-rings): Hero's rune rings are laid down before their turn (0, pi, +-20 degrees): in the game they cross at +-20 degrees about the
    // camera's axis (sp_brave_pt_n 330 / 400 side by side); laid after, the z turn only spun them in the floor's plane, both flat. SM_PBND_BRAVECHANTAFTER=1: after.
    if (lay_after && !strncmp(p->eff->h[in->handle].name, "BRAVE_CHANT", 11) && !SM_ENV_ONCE("SM_PBND_BRAVECHANTAFTER")) lay_after = false;
    if (lay_after && SM_ENV_ONCE("SM_PBND_XZTHIN")) {
        f32 lo3[3] = { 1e30F, 1e30F, 1e30F }, hi3[3] = { -1e30F, -1e30F, -1e30F };
        for (u32 i = 0; i < me->nv; i++)
            for (int a = 0; a < 3; a++) lo3[a] = fminf(lo3[a], me->pos[i][a]), hi3[a] = fmaxf(hi3[a], me->pos[i][a]);
        lay_after = ult_vfx_mesh_thin_axis(hi3[0] - lo3[0], hi3[1] - lo3[1], hi3[2] - lo3[2]) == 1;
    }
    // PT1231b (claim ult.rockman.slashclaw-turn): Mega Man's back air crescents (ROCKMAN_SLASHCRAW slash1 .. slash3_2: facing kind 3, particle turn (90, 0, 90),
    // emitter turn 0x788 (x, 90, 0) with x -115 / 118 / 51 degrees) stand face on round him in the game (sp_rockman_nrm_bair 448 .. 456). With the emitter's whole
    // turn they stood edge on, thin vertical streaks (the playtest of 2026-12-31 megaman-fox note at 4207). Fitted: the particle's turn alone matches slash1 at 448,
    // and the other crescents' x turns less slash1's, about the particle's x, put slash2 where the game has it at 452 (the same as the emitter's turn under a fixed
    // correction of the frame, slash1's turn undone). slash3 (454 .. 456) still differs. Which records this holds for is not known, so only this set.
    // SM_PBND_SLASHCLAW_ER=1: turned as before
    const bool no_er = !strcmp(p->eff->h[in->handle].name, "ROCKMAN_SLASHCRAW") && !SM_ENV_ONCE("SM_PBND_SLASHCLAW_ER");
    for (u32 i = 0; i < me->nv; i++) {
        const f32 v0[3] = { me->pos[i][0] * S[0], me->pos[i][1] * S[1], me->pos[i][2] * S[2] };
        f32 v1[3], v2[3];
        f32 vg[3] = { v0[0], v0[1], v0[2] };
        if (xz && !lay_after) vg[1] = -v0[2], vg[2] = v0[1];   // (kinds 4 / 6: the model's x-y plane laid into the x-z plane, Rx(90))
        pbnd_rot(pr, vg, v1);   // the particle's own turn
        if (lay_after) {
            const f32 t1 = v1[1];
            v1[1] = -v1[2], v1[2] = t1;
        }
        if (vel5) {
            for (int a = 0; a < 3; a++) W[i][a] = org[a] + (V5[0][a] * v1[0] * es[0] + V5[1][a] * v1[1] * es[1] + V5[2][a] * v1[2] * es[2]) * k;
            continue;
        }
        if (bb) {
            for (int a = 0; a < 3; a++) W[i][a] = org[a] + (cam[0][a] * v1[0] * es[0] + cam[1][a] * v1[1] * es[1] + cam[2][a] * v1[2] * es[2]) * k * bbk;
            continue;
        }
        for (int a = 0; a < 3; a++) v1[a] *= esm[a];
        if (no_er) {   // (the emitter's x turn less slash1's, about the particle's x: the crescent's turn in its own plane)
            const f32 xr[3] = { er[0] - SLASHCLAW_X0, 0.0F, 0.0F };
            pbnd_rot(xr, v1, v2);
            for (int a = 0; a < 3; a++) W[i][a] = org[a] + (AX[0][a] * v2[0] + AX[1][a] * v2[1] + AX[2][a] * v2[2]) * k;
            continue;
        }
        pbnd_rot(er, v1, v2);   // the emitter's turn
        for (int a = 0; a < 3; a++) W[i][a] = org[a] + (AX[0][a] * v2[0] + AX[1][a] * v2[1] + AX[2][a] * v2[2]) * k;
    }
    if (zdepth)   // (the depth-only camera offset: each vertex along its own eye ray)
        for (u32 i = 0; i < me->nv; i++) {
            const f32 e0 = view->inv_view[0][3], e1 = view->inv_view[1][3], e2 = view->inv_view[2][3];
            const f32 tc[3] = { e0 - W[i][0], e1 - W[i][1], e2 - W[i][2] }, tl = sqrtf(tc[0] * tc[0] + tc[1] * tc[1] + tc[2] * tc[2]);
            const f32 ks = ult_vfx_camera_offset_keep_size(tl, zo);
            W[i][0] = e0 - tc[0] * ks, W[i][1] = e1 - tc[1] * ks, W[i][2] = e2 - tc[2] * ks;
        }
    if (SM_ENV_ONCE("SM_ULTFX_PMVERT") && (!SM_ENV_ONCE("SM_ULTFX_PMEM") || env_has(SM_ENV_ONCE("SM_ULTFX_PMEM"), m->name))) {   // (the first N vertices of every model particle (of the emitters named in SM_ULTFX_PMEM): model position and world position, against the game's vertex program)
        const u32 np_ = (u32)atoi(SM_ENV_ONCE("SM_ULTFX_PMVERT"));
        for (u32 i = 0; i < me->nv && i < np_; i++)
            fprintf(stderr, "pmv %s/%s age %.0f i %u mp %.5f %.5f %.5f w %.4f %.4f %.4f org %.4f %.4f %.4f k %.4f S %.4f %.4f %.4f rsz %.4f foot %d uv %.3f %.3f col %u\n", p->eff->h[in->handle].name, m->name, (double)age, i, (double)me->pos[i][0], (double)me->pos[i][1],
                    (double)me->pos[i][2], (double)W[i][0], (double)W[i][1], (double)W[i][2], (double)org[0], (double)org[1], (double)org[2], (double)k, (double)S[0], (double)S[1], (double)S[2], (double)rsz, (int)in->foot, me->uv ? (double)me->uv[i][0] : -1.0, me->uv ? (double)me->uv[i][1] : -1.0, me->col ? (unsigned)me->col[i][3] : 255u);
    }
    // _back / _front: the faces turned from / toward the camera (a mirrored frame turns the winding over)
    const f32 eye[3] = { view->inv_view[0][3], view->inv_view[1][3], view->inv_view[2][3] };
    // (PB-U-DRAWDIFF, claim ult.vfx.record-state: which faces is the record's 0x89F, not the emitter's name: 1 culls the back faces, 2 the front ones. The names
    // agree for SYS_LANDING_SMOKE's impact1_back / _front and lie for FOX_FIREFOX's impact2_front (2) and impact2_back (1); "_b" / "_f" names were not caught at all)
    const s32 cullf = SM_ENV_ONCE("SM_PBND_NAMECULL") ? (strstr(m->name, "_back") ? 2 : strstr(m->name, "_front") ? 1 : 0) : ult_vfx_rec_cull(d);
    // (EF_FLIP_ZX is the joint's own frame, not a mirror: claim ult.vfx.flip-zx)
    const bool back = cullf == 2 && !in->nocull, front = cullf == 1 && !in->nocull, flipw = in->mir != 0 && (in->mir != 2 || SM_ENV_ONCE("SM_ULTFX_OLDFLIP")) && !bb && !(in->bone == ULT_BONE_TOP && top_swap(in));
    u32 keep = 0;
    for (u32 q = 0; q < me->ni / 3; q++) {
        const f32 *A = W[me->idx[3 * q]], *B = W[me->idx[3 * q + 1]], *C = W[me->idx[3 * q + 2]];
        const f32 e1[3] = { B[0] - A[0], B[1] - A[1], B[2] - A[2] }, e2[3] = { C[0] - A[0], C[1] - A[1], C[2] - A[2] };
        const f32 nrm[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
        f32 dt = nrm[0] * (eye[0] - A[0]) + nrm[1] * (eye[1] - A[1]) + nrm[2] * (eye[2] - A[2]);
        if (flipw) dt = -dt;
        ok[q] = !((back && dt > 0.0F) || (front && dt < 0.0F)) && !feather_masked(u, p, in, m, me, 3 * q);   // (Banjo's spent Golden Feathers: claim ult.buddy.feather-mask)
        keep += ok[q];
    }
    if (SM_ENV_ONCE("SM_ULTFX_DBG")) {
        f32 xlo = 1e9F, xhi = -1e9F;
        f32 ylo = 1e9F, yhi = -1e9F;
        for (u32 i = 0; i < me->nv; i++) xlo = fminf(xlo, W[i][0]), xhi = fmaxf(xhi, W[i][0]), ylo = fminf(ylo, W[i][1]), yhi = fmaxf(yhi, W[i][1]);
        fprintf(stderr, "pbndmeshx %s/%s x %.1f .. %.1f y %.1f .. %.1f\n", p->eff->h[in->handle].name, m->name, (double)xlo, (double)xhi, (double)ylo, (double)yhi);
    }
    if (SM_ENV_ONCE("SM_ULTFX_DBG"))
        fprintf(stderr, "pbndmesh prim %u %u %u %u env %u %u %u eft %x k %.2f %.2f\n", prim[0], prim[1], prim[2], prim[3], env[0], env[1], env[2], st.eft, (double)st.eft_k[2], (double)st.eft_k[3]), fprintf(stderr, "pbndmesh %s/%s model %s tris %u/%u age %.0f/%u alpha %.2f S %.2f %.2f %.2f k %.2f T %.1f %.1f %.1f bb %d pos %.1f %.1f %.1f es %.2f %.2f %.2f\n", p->eff->h[in->handle].name, m->name, me->name, keep, me->ni / 3,
                (double)age, life, (double)av[0], (double)S[0], (double)S[1], (double)S[2], (double)k, (double)et[0], (double)et[1], (double)et[2], (int)bb, (double)pos[0], (double)pos[1], (double)pos[2], (double)es[0], (double)es[1], (double)es[2]);
    if (keep && eft) {   // the game's combine: three uv sets animated on the particle's clock, the rim fade smoothstep(0x5C8, 0x5CC, |n . v|) on smooth normals
        f32 r[3][3];
        u32 sd = (uq ? uq->seed : in->seed) ^ 0x5EEDu ^ rd32(d + 0x10) * 0x85EBCA6Bu;
        for (int a = 0; a < 3; a++)
            for (int b = 0; b < 3; b++) r[a][b] = rnd01(&sd);
        f32 (*N)[3] = calloc(me->nv, sizeof *N);
        if (N) {
            for (u32 q = 0; q + 2 < me->ni; q += 3) {
                const f32 *A = W[me->idx[q]], *B = W[me->idx[q + 1]], *C = W[me->idx[q + 2]];
                const f32 e1[3] = { B[0] - A[0], B[1] - A[1], B[2] - A[2] }, e2[3] = { C[0] - A[0], C[1] - A[1], C[2] - A[2] };
                const f32 n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
                for (int c = 0; c < 3; c++)
                    for (int a = 0; a < 3; a++) N[me->idx[q + c]][a] += n[a];
            }
            const f32 f0 = rdf(d + 0x5C8), f1 = rdf(d + 0x5CC);
            // (PB-E10-LINK, claim ult.vfx.flat-no-rim: a flat model has no rim fade; SM_PBND_FLATRIM=1: the fade for every model as before)
            bool flatm = false;
            if (!SM_ENV_ONCE("SM_PBND_FLATRIM")) {
                f32 lo3[3] = { 1e30F, 1e30F, 1e30F }, hi3[3] = { -1e30F, -1e30F, -1e30F };
                for (u32 i = 0; i < me->nv; i++)
                    for (int a = 0; a < 3; a++) lo3[a] = fminf(lo3[a], me->pos[i][a]), hi3[a] = fmaxf(hi3[a], me->pos[i][a]);
                flatm = ult_vfx_mesh_flat(hi3[0] - lo3[0], hi3[1] - lo3[1], hi3[2] - lo3[2]);
            }
            VfxVert *v = vfx_dl_tris(dl, &st, keep * 3);
            u32 oi = 0;
            for (u32 q = 0; q < me->ni / 3; q++) {
                if (!ok[q]) continue;
                for (u32 c = 0; c < 3; c++, oi++) {
                    const u32 ix = me->idx[3 * q + c];
                    memset(&v[oi], 0, sizeof v[oi]);
                    memcpy(v[oi].pos, W[ix], sizeof v[oi].pos);
                    eft_uv(d, 0, me->uv[ix][0], me->uv[ix][1], uvt, r[0], v[oi].uv);
                    v[oi].uv[0] += cu, v[oi].uv[1] += cv;
                    if (cuvk) v[oi].uv[0] += cuvs * in->cuv[0], v[oi].uv[1] += cuvs * in->cuv[1];   // (set_custom_uv_offset, claim ult.vfx.custom-uv)
                    eft_uv(d, 1, me->uv[ix][0], me->uv[ix][1], uvt, r[1], v[oi].uv2);
                    eft_uv(d, 2, me->uv[ix][0], me->uv[ix][1], uvt, r[2], v[oi].uv3);
                    const f32 vd[3] = { eye[0] - W[ix][0], eye[1] - W[ix][1], eye[2] - W[ix][2] };
                    const f32 nl = sqrtf(N[ix][0] * N[ix][0] + N[ix][1] * N[ix][1] + N[ix][2] * N[ix][2]) * sqrtf(vd[0] * vd[0] + vd[1] * vd[1] + vd[2] * vd[2]);
                    f32 rim = 1.0F;
                    if (f1 > f0 && nl > 0.0F && !flatm && !SM_ENV_ONCE("SM_PBND_NORIM")) {
                        const f32 x = fminf(1.0F, fmaxf(0.0F, (fabsf(N[ix][0] * vd[0] + N[ix][1] * vd[1] + N[ix][2] * vd[2]) / nl - f0) / (f1 - f0)));
                        rim = x * x * (3.0F - 2.0F * x);
                    }
                    const f32 vc[4] = { me->col ? me->col[ix][0] / 255.0F : 1.0F, me->col ? me->col[ix][1] / 255.0F : 1.0F, me->col ? me->col[ix][2] / 255.0F : 1.0F,
                                        me->col ? me->col[ix][3] / 255.0F : 1.0F };
                    for (int a = 0; a < 3; a++) v[oi].prim[a] = u8c(prim[a] / 255.0F * vc[a]), v[oi].env[a] = u8c(env[a] / 255.0F * vc[a]);
                    v[oi].prim[3] = u8c(prim[3] / 255.0F * vc[3] * rim), v[oi].env[3] = 0;
                    // (the dissolve's ramp is (texture alpha x vertex alpha - alpha 0) x 4: drawn as (texture alpha - alpha 0 / vertex alpha) x 4, its slope x the vertex alpha lost)
                    if (dth >= 0.0F) v[oi].prim[3] = u8c(prim[3] / 255.0F * rim), v[oi].env[3] = u8c(vc[3] > 0.0F ? fminf(dth / vc[3], 1.0F) : 1.0F);
                }
            }
            free(N);
        }
        keep = 0;
    }
    if (keep) {
        VfxVert *v = vfx_dl_tris(dl, &st, keep * 3);
        u32 oi = 0;
        for (u32 q = 0; q < me->ni / 3; q++) {
            if (!ok[q]) continue;
            for (u32 c = 0; c < 3; c++, oi++) {
                const u32 ix = me->idx[3 * q + c];
                memset(&v[oi], 0, sizeof v[oi]);
                memcpy(v[oi].pos, W[ix], sizeof v[oi].pos);
                v[oi].uv[0] = me->uv[ix][0] * us + su, v[oi].uv[1] = me->uv[ix][1] * vs + sv;
                if (uq) v[oi].uv[0] = v[oi].uv[0] * cdu + cu, v[oi].uv[1] = v[oi].uv[1] * cdv + cv;
                if (refr) memcpy(v[oi].uv2, v[oi].uv, sizeof v[oi].uv2), memcpy(v[oi].uv3, v[oi].uv, sizeof v[oi].uv3);   // (the warp and the mask: sampler 0's coordinates)
                memcpy(v[oi].prim, prim, 4);
                memcpy(v[oi].env, env, 4);
                if (me->col && me->col[ix][3] != 255) v[oi].prim[3] = (u8)((u32)prim[3] * me->col[ix][3] / 255u);
                if (dth >= 0.0F) {
                    const f32 va = me->col ? me->col[ix][3] / 255.0F : 1.0F;
                    v[oi].prim[3] = prim[3], v[oi].env[3] = u8c(va > 0.0F ? fminf(dth / va, 1.0F) : 1.0F);
                }
            }
        }
    }
    free(ok);
    free(W);
    return true;
}
