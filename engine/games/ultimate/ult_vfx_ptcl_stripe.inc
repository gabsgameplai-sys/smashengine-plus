// PB-U-PTCL3: ribbons. An emitter with a plug-in section EP01 .. EP03 (UltEffEmitter.stripe / .ep) draws triangle strips through particle places instead of a
// quad or model per particle (claims ult.vfx.stripe-kinds, ult.vfx.stripe-join, ult.vfx.stripe-history, ult.vfx.stripe-spline). Read from the game's draws: a
// ribbon's vertex buffer holds, per cross-section, two vertices (centre in the world, + / - the width), (the centre line's step there, the place along the
// ribbon 0 .. 1) and the index; its vertex program moves each by half the width along normalize(to the eye x the step) and fades the alpha from the head's
// to the tail's. Stateless like the rest of the evaluator: a particle's earlier places are evaluated again from its seed.
//
//   EP01 (words: 0 the wing's kind, 3 = 0 the emitter itself is the head, 4 divisions per span, 6 / 7 head / tail alpha): one ribbon through the emitter's live
//        particles, newest first. PALUTENA_WAND_LIGHT4 trace1_2: 12 particles -> 67 cross-sections (5 divisions), width the particle size x the request's;
//        PIKACHU_DENKO_ELEC lightning2 / 3 (word 3 = 0): the emitter, then its particles scattered on a sphere: a zigzag.
//   EP03 (0 the wing's kind, 6 the places kept (float), 8 / 9 head / tail alpha, 10 divisions, 23 / 24 head / tail width), EP02 (5 places kept, 7 / 8 the alphas):
//        one ribbon per particle through its own last places, newest first. EDGE_FIRE1_BULLET fireline1 (20 kept, 1 division, life 16): age + 1 places while it
//        lives; dead, its head stands and the oldest place goes each frame.
// Not read: the texture's fit along a ribbon other than stretched once over it, the wing kinds other than camera-facing beyond their names (inferred), the second
// and third samplers (the ribbon draws sampler 0 with the record's two colours).
enum { UPS_HIST = 64, UPS_CS = 256 };

// A particle's centre in the world for the frame (O, M): the emitter-local place, world-axis gravity (0x7F1) as up_draw has it.
static void ups_world(const u8 *d, const UpP *q, f32 age, const f32 O[3], const f32 M[3][3], f32 k, f32 ct[3])
{
    for (int a = 0; a < 3; a++) ct[a] = O[a] + M[0][a] * q->pos[0] + M[1][a] * q->pos[1] + M[2][a] * q->pos[2];
    if (d[0x7F1]) {
        const f32 drag = rdf(d + 0xC0), g1 = up_geo(drag, age), g2 = drag > 0.0F && drag < 0.9999F ? (age - g1) / (1.0F - drag) : 0.5F * age * age;
        const f32 gl[3] = { rdf(d + 0x818) * rdf(d + 0x814), rdf(d + 0x81C) * rdf(d + 0x814), rdf(d + 0x820) * rdf(d + 0x814) };
        for (int a = 0; a < 3; a++) ct[a] += (gl[a] * k - (M[0][a] * gl[0] + M[1][a] * gl[1] + M[2][a] * gl[2])) * g2;
    }
}

typedef struct UpsPt {
    f32 p[3], w;        // centre, full width
    f32 c0[3], c1[3], a;
} UpsPt;

// PB-W-UFX-RENDER (claim ult.vfx.stripe-wing): the wing of kind 3, read from the game's vertex program 15759ad6 (NESS_PKT_BULLET lightningline1,
// wing 3): A = the axis the draw carries per point (T x the emitter's x on the one draw read: the bolt's trail in the screen plane, A in it too), B = A x T,
// C = T x the eye direction; s = (acos |B . C| + acos |eye . T|) x 2 / pi; the half width runs along normalize(B (2 - s) + A s): A when the ribbon is seen
// side-on (it faces the camera), B as it turns edge-on. Kinds 1 and 2 (the program's attribute 3: the emitter's y at the point) were already as drawn:
// 1 T x y, 2 y (Young Link's spin trails kiseki2 / kiseki1). Ours had kind 3 as kind 1: PK Thunder's trail edge-on, a line. $SM_ULTFX_WING3OLD=1: as before.
static void ups_wing3(const f32 T[3], const f32 X[3], const f32 toc[3], f32 W[3])
{
    f32 t[3], A[3], B[3], C[3];
    const f32 tl = sqrtf(T[0] * T[0] + T[1] * T[1] + T[2] * T[2]);
    for (int a = 0; a < 3; a++) t[a] = T[a] / (tl > 1e-9F ? tl : 1.0F);
#define UPS_CROSS(o, p, q) ((o)[0] = (p)[1] * (q)[2] - (p)[2] * (q)[1], (o)[1] = (p)[2] * (q)[0] - (p)[0] * (q)[2], (o)[2] = (p)[0] * (q)[1] - (p)[1] * (q)[0])
#define UPS_NORM(o) do { const f32 l_ = sqrtf((o)[0] * (o)[0] + (o)[1] * (o)[1] + (o)[2] * (o)[2]); for (int a_ = 0; a_ < 3; a_++) (o)[a_] /= l_ > 1e-9F ? l_ : 1.0F; } while (0)
    UPS_CROSS(A, t, X);
    UPS_NORM(A);
    UPS_CROSS(B, A, t);
    UPS_NORM(B);
    UPS_CROSS(C, t, toc);
    UPS_NORM(C);
    const f32 bc = fminf(fabsf(B[0] * C[0] + B[1] * C[1] + B[2] * C[2]), 1.0F), et = fminf(fabsf(toc[0] * t[0] + toc[1] * t[1] + toc[2] * t[2]), 1.0F);
    const f32 sm = (acosf(bc) + acosf(et)) * 0.63661977F;
    for (int a = 0; a < 3; a++) W[a] = B[a] * (2.0F - sm) + A[a] * sm;
    UPS_NORM(W);
#undef UPS_CROSS
#undef UPS_NORM
}

// One ribbon through n points (head first): the spline, the wings, the quads.
static void ups_ribbon(VfxDrawList *dl, VfxState *st, const u8 *d, const UpsPt *pt, u32 n, u32 div, u32 wing, const f32 up[3], const f32 xa[3], f32 a_head, f32 a_tail, f32 w_head, f32 w_tail,
                       const f32 eye[3], f32 zoff, f32 hk, const f32 cell[4])
{
    if (n < 2) return;
    static f32 src[UPS_HIST + 1][3], cs[UPS_CS][3];
    if (n > UPS_HIST + 1) n = UPS_HIST + 1;
    for (u32 i = 0; i < n; i++) memcpy(src[i], pt[i].p, sizeof src[i]);
    if (div > 15) div = 15;
    while (div > 0 && (n - 1) * (div + 1) + 1 > UPS_CS) div--;
    const u32 m = ult_vfx_stripe_spline((const f32 (*)[3])src, n, div, cs, UPS_CS);
    if (m < 2) return;
    const u8 ccomb = d[0x8F8];
    const bool refr = (st->flags & VFX_FB) != 0;
    // (R5-U-LOOKS2, claim ult.vfx.camera-offset-depth: offset type 0 only nears the depth; the ribbon keeps its pixels: its width x the same ratio)
    const bool zdepth = zoff != 0.0F && ult_vfx_rec_camera_offset_depth_only(d) && !getenv("SM_ULTFX_ZOFFMOVE");
    f32 L[2][3], R[2][3], V[2];
    u8 pr[2][4], en[2][4];
    for (u32 i = 0; i < m; i++) {
        const f32 fr = (f32)i / (f32)(m - 1), fp = fr * (f32)(n - 1);
        const u32 i0 = (u32)fp >= n - 1 ? n - 2 : (u32)fp;
        const f32 f = fp - (f32)i0;
        const UpsPt *A = &pt[i0], *B = &pt[i0 + 1];
        f32 c[3], T[3], W[3];
        memcpy(c, cs[i], sizeof c);
        const u32 ia = i ? i - 1 : 0, ib = i + 1 < m ? i + 1 : m - 1;
        for (int a = 0; a < 3; a++) T[a] = cs[ib][a] - cs[ia][a];
        f32 toc[3] = { eye[0] - c[0], eye[1] - c[1], eye[2] - c[2] };
        const f32 tl = sqrtf(toc[0] * toc[0] + toc[1] * toc[1] + toc[2] * toc[2]);
        for (int a = 0; a < 3; a++) toc[a] /= tl > 1e-6F ? tl : 1.0F, c[a] += toc[a] * zoff;
        if (wing == 2) memcpy(W, up, sizeof W);   // (the emitter's y: the ribbon stands along it)
        else if (wing == 3 && !getenv("SM_ULTFX_WING3OLD")) ups_wing3(T, xa, toc, W);
        else {
            const f32 *b = wing == 0 ? toc : up;   // (0: faces the camera; 1 / 3: lies across the emitter's y)
            W[0] = b[1] * T[2] - b[2] * T[1], W[1] = b[2] * T[0] - b[0] * T[2], W[2] = b[0] * T[1] - b[1] * T[0];
        }
        const f32 wl = sqrtf(W[0] * W[0] + W[1] * W[1] + W[2] * W[2]);
        const f32 hw = 0.5F * (A->w + (B->w - A->w) * f) * (w_head + (w_tail - w_head) * fr) / (wl > 1e-9F ? wl : 1.0F) * (zdepth ? ult_vfx_camera_offset_keep_size(tl, zoff) : 1.0F);
        const int s = (int)(i & 1u);
        for (int a = 0; a < 3; a++) L[s][a] = c[a] - W[a] * hw, R[s][a] = c[a] + W[a] * hw;
        V[s] = fr;
        for (int a = 0; a < 3; a++) {
            const f32 v0 = powf(fmaxf((A->c0[a] + (B->c0[a] - A->c0[a]) * f) / hk, 0.0F), 1.0F / 2.2F), v1 = powf(fmaxf((A->c1[a] + (B->c1[a] - A->c1[a]) * f) / hk, 0.0F), 1.0F / 2.2F);
            pr[s][a] = u8c(v0), en[s][a] = u8c(refr || ccomb == 1 ? 0.0F : ccomb == 0 ? v0 : v1);   // (a refraction: mix(env, prim, scene) with env black)
        }
        pr[s][3] = u8c((A->a + (B->a - A->a) * f) * (a_head + (a_tail - a_head) * fr)), en[s][3] = 0;
        if (!i) continue;
        const int o = 1 - s;   // (the cross-section before this one)
        if (pr[s][3] == 0 && pr[o][3] == 0) continue;
        f32 P[4][3], UV[4][2] = { { cell[0], cell[1] + cell[3] * V[o] }, { cell[0] + cell[2], cell[1] + cell[3] * V[o] }, { cell[0] + cell[2], cell[1] + cell[3] * V[s] }, { cell[0], cell[1] + cell[3] * V[s] } };
        u8 qp[4][4], qe[4][4];
        memcpy(P[0], L[o], sizeof P[0]), memcpy(P[1], R[o], sizeof P[1]), memcpy(P[2], R[s], sizeof P[2]), memcpy(P[3], L[s], sizeof P[3]);
        memcpy(qp[0], pr[o], 4), memcpy(qp[1], pr[o], 4), memcpy(qp[2], pr[s], 4), memcpy(qp[3], pr[s], 4);
        memcpy(qe[0], en[o], 4), memcpy(qe[1], en[o], 4), memcpy(qe[2], en[s], 4), memcpy(qe[3], en[s], 4);
        uv_quadk(dl, st, NULL, P, UV, qp, qe);
    }
}

// Where each of an emitter's particles stood on its last frames. now[0 .. n): the particles (evaluated by the caller, lingering ones included), npt[i] how many
// places particle i wants, back0[i] how many ticks ago its last live frame was; hp[i][h]: its place in the world h frames before that frame, have[i][h] set when
// found. A place is the particle's own position evaluated at that age in the emitter's frame of that tick (or of its birth: record 0x753 = 1).
static void ups_places(UltVfx *u, const UvInst *in, const f32 pos[3], u32 seed, const UltEffEmitter *m, const UpP *now, u32 n, const u32 *npt, const u32 *back0,
                       f32 (*hp)[UPS_HIST][3], u8 (*have)[UPS_HIST])
{
    const u8 *d = m->d;
    static UpP was[UP_MAX];
    const f32 age = (f32)in->age, stop = in->stopa ? (f32)(in->stopa - 1) : -1.0F;
    const bool nofollow = up_stays(d), posonly = up_follow_pos(d);
    f32 O0[3], M0[3][3], k;
    UpEm em;
    up_emitter(m, age, &em);
    up_frame(u, in, &em, pos, O0, M0, &k);
    u32 tmax = 0;
    for (u32 i = 0; i < n; i++) {
        memset(have[i], 0, UPS_HIST);
        if (npt[i] && back0[i] + npt[i] > tmax) tmax = back0[i] + npt[i];
    }
    if (tmax > in->age + 1) tmax = in->age + 1;
    for (u32 t = 0; t < tmax; t++) {
        const UpP *src = now;
        u32 ns = n;
        if (t) ns = up_eval(d, m->ea, seed, age - (f32)t, stop, was, UP_MAX), src = was;
        f32 Ot[3], Mt[3][3], pb[3], axb[3][3], kb;
        bool axokb = false;
        if (t && uv_frame_back(in, t, pb, axb, &axokb)) up_frame_ax(u, in, &em, pb, axokb ? axb : NULL, Ot, Mt, &kb);
        else memcpy(Ot, O0, sizeof Ot), memcpy(Mt, M0, sizeof Mt);
        for (u32 i = 0; i < n; i++) {
            if (!npt[i] || t < back0[i] || t - back0[i] >= npt[i]) continue;
            const UpP *q = NULL;
            for (u32 j = 0; j < ns && !q; j++)
                if (src[j].id == now[i].id) q = &src[j];
            if (!q || q->age >= floorf(q->life)) continue;
            f32 O[3], M[3][3];
            // (a particle that keeps the frame of its birth: that frame for every one of its places)
            // (0x753 = 2: the axes of its birth about the emitter's place of that tick)
            if (nofollow && (t + (u32)q->age >= 1u || q->ef < 1.0F) && uv_frame_made(in, t + (u32)q->age, q->ef, pb, axb, &axokb)) {
                up_frame_ax(u, in, &em, pb, axokb ? axb : NULL, O, M, &kb);
                if (posonly) memcpy(O, Ot, sizeof O);
            } else if (nofollow && t + (u32)q->age == 0) memcpy(O, O0, sizeof O), memcpy(M, M0, sizeof M);
            else memcpy(O, Ot, sizeof O), memcpy(M, Mt, sizeof M);
            const u32 h = t - back0[i];
            ups_world(d, q, q->age, O, M, k, hp[i][h]);
            have[i][h] = 1;
        }
    }
}

static f32 s_ups_hp[UP_MAX][UPS_HIST][3];
static u8 s_ups_have[UP_MAX][UPS_HIST];

static bool up_stripe(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], u32 ei, const UltEffEmitter *m, const VfxView *view, VfxDrawList *dl)
{
    const u8 *d = m->d, *ep = m->ep;
    if (!d[0x750] || !ep) return true;
    s32 t0 = ult_eff_emitter_tex(p->eff, m, 0);
    if (t0 >= 0 && strstr(p->eff->tex[t0].name, "indirect")) t0 = ult_eff_emitter_tex(p->eff, m, 1);
    if (t0 < 0) return true;
    VfxState st = vfx_state_default();
    st.tex = tex_rec_d(u, p, t0, d);
    if (!st.tex && u->gpu.tex_create) return true;
    st.soft = ult_vfx_rec_soft(d);   // (PB-W-UFX-SOFT, claim ult.vfx.soft-particle)
    up_box(&st, m);   // (PB-W-UFX-SOFT2, claim ult.vfx.stage-box-fade)
    const u8 bt = d[0x89E];
    st.blend = bt == 1 ? VFX_BLEND_ADD : bt == 2 ? VFX_BLEND_SUBA : VFX_BLEND_ALPHA;
    st.flags = (ult_vfx_rec_ztest(d) ? VFX_ZTEST : 0) | up_wrap(d);
    const bool join = m->stripe == ULT_STRIPE_JOIN;
    u32 hist = 0, div = 0;
    f32 a_head = 1.0F, a_tail = 1.0F, w_head = 1.0F, w_tail = 1.0F;
    const u32 wing = rd32(ep);
    bool head_em = false;
    if (join) div = rd32(ep + 16), a_head = rdf(ep + 24), a_tail = rdf(ep + 28), head_em = rd32(ep + 12) == 0;
    else if (m->stripe == ULT_STRIPE_HIST) hist = (u32)rdf(ep + 24), div = rd32(ep + 40), a_head = rdf(ep + 32), a_tail = rdf(ep + 36), w_head = rdf(ep + 92), w_tail = rdf(ep + 96);
    else hist = rd32(ep + 20), a_head = rdf(ep + 28), a_tail = rdf(ep + 32);
    if (div > 64) div = 0;
    if (hist > UPS_HIST) hist = UPS_HIST;
    if (!join && hist < 2) return true;
    const u32 seed = in->seed ^ (ei * 0x9E3779B1u);
    const f32 age = (f32)in->age, stop = in->stopa ? (f32)(in->stopa - 1) : -1.0F;
    static UpP now[UP_MAX];
    s_up_linger = join ? 0.0F : (f32)hist;
    const u32 n = up_eval(d, m->ea, seed, age, stop, now, UP_MAX);
    s_up_linger = 0.0F;
    if (!n) return true;
    f32 O0[3], M0[3][3], k;
    UpEm em;
    up_emitter(m, age, &em);
    up_frame(u, in, &em, pos, O0, M0, &k);
    const bool nofollow = up_stays(d), posonly = up_follow_pos(d);
    const f32 eye[3] = { view->inv_view[0][3], view->inv_view[1][3], view->inv_view[2][3] };
    if (ult_vfx_rec_refraction(d)) {   // (PB-W-UFX-RENDER, claim ult.vfx.refraction-draw: a ribbon of the scene moved by its warp, up_refract)
        const f32 dz = (eye[0] - O0[0]) * view->inv_view[0][2] + (eye[1] - O0[1]) * view->inv_view[1][2] + (eye[2] - O0[2]) * view->inv_view[2][2];
        if (!up_refract(u, p, m, now[0].t, fabsf(dz), &st)) return true;
    }
    const f32 cgain = rdf(d + 0x3B0) > 0.0F ? rdf(d + 0x3B0) : 1.0F, zoff = ult_vfx_rec_camera_offset(d);
    const u8 ccomb = d[0x8F8];
    f32 upv[3] = { M0[1][0], M0[1][1], M0[1][2] }, xv[3] = { M0[0][0], M0[0][1], M0[0][2] };
    {
        const f32 l = sqrtf(upv[0] * upv[0] + upv[1] * upv[1] + upv[2] * upv[2]), lx = sqrtf(xv[0] * xv[0] + xv[1] * xv[1] + xv[2] * xv[2]);
        for (int a = 0; a < 3; a++) upv[a] /= l > 1e-9F ? l : 1.0F, xv[a] /= lx > 1e-9F ? lx : 1.0F;
    }
    f32 tl[3], hk = 1.0F;
    for (int c = 0; c < 3; c++) tl[c] = in->tenc ? powf(in->tint[c], 2.2F) : in->tint[c];
    for (u32 i = 0; i < n; i++)
        for (int c = 0; c < 3; c++) hk = fmaxf(hk, fmaxf(now[i].c0[c] * em.c0[c], ccomb == 0 || ccomb == 1 ? 0.0F : now[i].c1[c] * em.c1[c]) * tl[c] * cgain);
    hk = fminf(hk, 16.0F);
    if (hk > 1.0F) st.eft_k[3] = powf(hk, 1.0F / 2.2F);
    const f32 fc = rdf(d + 0x308), fr = rdf(d + 0x30C);
    const u32 cols = fc >= 1.0F && fc <= 32.0F ? (u32)(fc + 0.5F) : 1, rows = fr >= 1.0F && fr <= 32.0F ? (u32)(fr + 0.5F) : 1;
    const f32 ia = in->alpha < 1.0F ? in->alpha : 1.0F;
    static UpsPt pt[UPS_HIST + 2];
#define UPS_COL(Q, PT) \
    do { \
        for (int c_ = 0; c_ < 3; c_++) (PT)->c0[c_] = (Q)->c0[c_] * em.c0[c_] * tl[c_] * cgain, (PT)->c1[c_] = (Q)->c1[c_] * em.c1[c_] * tl[c_] * cgain; \
        (PT)->a = (Q)->a0 * em.c0[3] * ia, (PT)->w = fabsf((Q)->sc[0]) * k; \
    } while (0)
    {   // (the roster sweep's bound check: a ribbon's width)
        f32 smax = 0.0F;
        for (u32 i = 0; i < n; i++) smax = fmaxf(smax, fabsf(now[i].sc[0]) * k);
        up_bound(p->eff->h[in->handle].name, m->name, n, smax, 0.0F, bt == 1);
    }
    if (join) {
        // one ribbon: the emitter (when it is the head), then the particles from the newest
        u32 order[UP_MAX], np = 0;
        for (u32 i = 0; i < n; i++) order[i] = i;
        for (u32 i = 1; i < n; i++)
            for (u32 j = i; j > 0 && (now[order[j]].age < now[order[j - 1]].age || (now[order[j]].age == now[order[j - 1]].age && now[order[j]].id > now[order[j - 1]].id)); j--) {
                const u32 t = order[j];
                order[j] = order[j - 1], order[j - 1] = t;
            }
        if (head_em) {
            UPS_COL(&now[order[0]], &pt[0]);
            memcpy(pt[0].p, O0, sizeof pt[0].p);
            np = 1;
        }
        for (u32 i = 0; i < n && np < UPS_HIST + 1; i++) {
            const UpP *q = &now[order[i]];
            f32 O[3], M[3][3], pb[3], axb[3][3], kb;
            bool axokb = false;
            if (nofollow && (q->age >= 1.0F || q->ef < 1.0F) && uv_frame_made(in, (u32)q->age, q->ef, pb, axb, &axokb)) {
                up_frame_ax(u, in, &em, pb, axokb ? axb : NULL, O, M, &kb);
                if (posonly) memcpy(O, O0, sizeof O);   // (0x753 = 2)
            } else memcpy(O, O0, sizeof O), memcpy(M, M0, sizeof M);
            ups_world(d, q, q->age, O, M, k, pt[np].p);
            UPS_COL(q, &pt[np]);
            np++;
        }
        const u32 cell = up_cell(d, 0, &now[order[0]]) % (cols * rows);
        const f32 cr[4] = { (f32)(cell % cols) / (f32)cols, (f32)(cell / cols) / (f32)rows, 1.0F / (f32)cols, 1.0F / (f32)rows };
        ups_ribbon(dl, &st, d, pt, np, div, wing, upv, xv, a_head, a_tail, 1.0F, 1.0F, eye, zoff, hk, cr);
        return true;
    }
    // one ribbon per particle: its places on its last frames. hp[i][h]: particle i's place h frames before its last live frame.
    f32 (*const hp)[UPS_HIST][3] = s_ups_hp;
    u8 (*const have)[UPS_HIST] = s_ups_have;
    u32 npt[UP_MAX], back0[UP_MAX];   // the points each ribbon holds; how many ticks ago its particle's last live frame was
    for (u32 i = 0; i < n; i++) {
        const f32 L = floorf(now[i].life);
        npt[i] = ult_vfx_stripe_points(now[i].age, L, hist);
        back0[i] = now[i].age >= L ? (u32)(now[i].age - (L - 1.0F)) : 0;
    }
    ups_places(u, in, pos, seed, m, now, n, npt, back0, hp, have);
    for (u32 i = 0; i < n; i++) {
        u32 np = 0;
        for (u32 h = 0; h < npt[i] && have[i][h]; h++) {
            memcpy(pt[np].p, hp[i][h], sizeof pt[np].p);
            UPS_COL(&now[i], &pt[np]);
            np++;
        }
        const u32 cell = up_cell(d, 0, &now[i]) % (cols * rows);
        const f32 cr[4] = { (f32)(cell % cols) / (f32)cols, (f32)(cell / cols) / (f32)rows, 1.0F / (f32)cols, 1.0F / (f32)rows };
        ups_ribbon(dl, &st, d, pt, np, div, wing, upv, xv, a_head, a_tail, w_head, w_tail, eye, zoff, hk, cr);
    }
#undef UPS_COL
    return true;
}

// PB-U-PTCL3 (claim ult.vfx.child-emitter): a child emitter (UltEffEmitter.parent) runs once for every particle of its parent, standing on that particle: its
// clock starts when the particle has lived the share of its life in the child's 0x7F8 (percent), it emits by its own record until the particle dies, and its
// particles follow the particle or stay where they were made by the child's own 0x753. Read from the game's draws of SYS_HIT_ICE (fragment_front -> flash2,
// 20 percent, rate 0.3): one sparkle at each fragment's place from its 4th or 5th frame, drawn in the world's axes with the birth clocks of the set, left
// behind as the fragment flies on. Not read: the inherited velocity, scale and colours (0x7D8 .. 0x7EC).
static void up_children(UltVfx *u, UvPkg *p, const UvInst *in, const f32 pos[3], u32 ei, const UltEffEmitter *m, const VfxView *view, VfxDrawList *dl)
{
    if (m->parent < 0 || (u32)m->parent >= p->eff->nem || s_up_kid) return;
    const UltEffEmitter *pm = &p->eff->em[m->parent];
    const u8 *pd = pm->d, *d = m->d;
    if (pm->parent >= 0 || !pd[0x750]) return;   // (one level; a parent that makes no particles has nothing to carry them)
    const u32 pei = (u32)m->parent - p->eff->set[pm->set].first;
    const u32 seed = in->seed ^ (pei * 0x9E3779B1u);
    f32 tail = d[0x8A8] ? 0.0F : (f32)rd32(d + 0x8B8);   // (how long a child's particles outlive the parent's particle)
    if (!(tail >= 0.0F) || tail > (f32)(UPS_HIST - 1)) tail = (f32)(UPS_HIST - 1);
    static UpP now[UP_MAX];
    s_up_linger = tail;
    const u32 n = up_eval(pd, pm->ea, seed, (f32)in->age, in->stopa ? (f32)(in->stopa - 1) : -1.0F, now, UP_MAX);
    s_up_linger = 0.0F;
    if (!n) return;
    u32 npt[UP_MAX], back0[UP_MAX];
    for (u32 i = 0; i < n; i++) {
        const f32 L = floorf(now[i].life);
        const bool dead = now[i].age >= L;
        const f32 live = dead ? L : now[i].age + 1.0F;   // (the frames it has lived)
        back0[i] = dead ? (u32)(now[i].age - (L - 1.0F)) : 0;
        npt[i] = live > (f32)UPS_HIST ? UPS_HIST : (u32)live;
        if (pd[0x8A8]) npt[i] = now[i].age + 1.0F > (f32)UPS_HIST ? UPS_HIST : (u32)(now[i].age + 1.0F), back0[i] = 0;
    }
    ups_places(u, in, pos, seed, pm, now, n, npt, back0, s_ups_hp, s_ups_have);
    const u32 pct = rd32(d + 0x7F8) <= 100 ? rd32(d + 0x7F8) : 0;
    static int noinh = -1;
    if (noinh < 0) noinh = getenv("SM_ULTFX_NOINHERIT") != NULL;
    const bool inherit = !noinh && ult_vfx_rec_inherit(d, &s_up_inh.r);
    static UvInst sub;
    for (u32 i = 0; i < n; i++) {
        if (!npt[i] || !s_ups_have[i][0]) continue;
        const f32 L = pd[0x8A8] ? 1.0e9F : floorf(now[i].life);
        const bool dead = now[i].age >= L;
        const f32 last = dead ? L - 1.0F : now[i].age;   // (the particle's age on its last live frame)
        f32 st = pd[0x8A8] ? 0.0F : floorf((f32)pct * L / 100.0F);
        if (st > L - 1.0F) st = L - 1.0F;
        if (last < st) continue;
        const u32 c = (u32)(last - st);   // (the child's clock on that frame)
        sub = *in;
        sub.age = c + back0[i];
        sub.seed = in->seed ^ (now[i].id * 0x85EBCA6Bu) ^ (ei * 0x9E3779B1u) ^ 0x000C411Du;
        sub.stopa = dead ? c + 1 : 0;
        if (in->stopa) {   // (the whole effect told to end: the child's emission ends on the same tick)
            const u32 since = in->age - (in->stopa - 1);
            const u32 sc = sub.age > since ? sub.age - since : 0;
            if (!sub.stopa || sc + 1 < sub.stopa) sub.stopa = sc + 1;
        }
        memset(sub.hok, 0, sizeof sub.hok);
        for (u32 h = 0; h < npt[i] && h <= c && s_ups_have[i][h]; h++) {   // (the child's frames: the particle's places, by the child's clock)
            const u32 a = c - h, hs = a % UV_HN;
            memcpy(sub.hp[hs], s_ups_hp[i][h], sizeof sub.hp[hs]);
            sub.hage[hs] = a, sub.hok[hs] = 1;
        }
        for (u32 a = c + 1; a < sub.age && a - c < UV_HN; a++) {   // (after the particle's death the child stands on its last place)
            const u32 hs = a % UV_HN;
            memcpy(sub.hp[hs], s_ups_hp[i][0], sizeof sub.hp[hs]);
            sub.hage[hs] = a, sub.hok[hs] = 1;
        }
        s_up_inh.on = inherit;   // (claim ult.vfx.child-inherit: the parent particle's velocity on the child's first frame, its rotation, colours, alphas)
        if (inherit) {
            UpInh *ih = &s_up_inh;
            ih->v0ok = c + 1 < npt[i] && s_ups_have[i][c] && s_ups_have[i][c + 1];
            for (int a = 0; a < 3; a++) {
                ih->v0[a] = ih->v0ok ? s_ups_hp[i][c][a] - s_ups_hp[i][c + 1][a] : 0.0F;
                ih->rot[a] = now[i].rot[a], ih->c0[a] = now[i].c0[a], ih->c1[a] = now[i].c1[a];
            }
            ih->a0 = now[i].a0, ih->a1 = now[i].a1;
        }
        s_up_kid = 1;
        draw_emitter(u, p, &sub, s_ups_hp[i][0], ei, m, view, dl);
        s_up_kid = 0;
        s_up_inh.on = false;
    }
}
