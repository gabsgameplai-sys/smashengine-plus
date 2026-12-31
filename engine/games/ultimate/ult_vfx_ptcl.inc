// PB-U-FXFIX: an emitter's particles from its record, as the effect runtime makes and moves them (claim ult.vfx.ptcl). Stateless: every live particle of
// an emitter is recomputed from the instance's seed and age, so a rollback or a resimulation draws the same frame. Presentation only.
//
// Record fields (the VFXB EmitterData layout; offsets from the record's start, research/ultimate/fighter_effects.md 6):
//   emission   0x7F0 one-shot, 0x7F1 world gravity, 0x7F4 first frame, 0x7FC frames it emits for, 0x800 particles per emission, 0x808 frames skipped
//              between emissions, 0x810 position jitter, 0x814 gravity, 0x818 its direction
//   shape      0x838 volume kind (0 point, 1 circle, 2 circle in equal parts, 3 disc, 4 sphere, 5 / 6 sphere in equal parts, 7 ball, 8 / 9 cylinder,
//              10 / 11 box, 12 / 13 line), 0x839 random arc start, 0x840 arc, 0x848 the arc's middle (a whole circle's start), 0x84C angle jitter (x 2 either way), 0x850 hollow ratio, 0x854 / 0x858 line
//              centre / length, 0x85C radius, 0x868 its scale, 0x880 / 0x888 equal parts of a circle / line
//   particle   0x8A8 lives forever, 0x8AA facing kind, 0x8B8 life, 0x8BC life spread (percent), 0xC0 drag per frame, 0xD0 / 0xD4 the quad's centre,
//              0xD8 its offset toward the camera (world units), 0x5F0 the velocity stretch (each corner moves along the last step by the cosine of its direction),
//              0x964 speed away from the shape's centre, 0x968 speed along 0x96C (cone 0x978 degrees), 0x980 velocity spread, 0x98C speed spread (percent),
//              0x9C0 base size, 0x9CC its spread (percent), 0x8B0 .. 0x8B2 which axes turn, 0x700 start angles, 0x710 their spread, 0x720 turn per frame, 0x72C its decay, 0x730 its spread
//   tracks     0x60 .. 0x70 key counts, 0x3C0 colour 0, 0x440 alpha 0, 0x4C0 colour 1, 0x540 alpha 1, 0x600 size; 0x99C .. 0x99F which of the four are animated
typedef struct UpP {
    f32 pos[3];    // in the emitter's frame (before its own translation / rotation / scale)
    f32 vel[3];    // its velocity now, the same frame
    f32 dp[3];     // its displacement over the last frame (the velocity stretch 0x5F0 runs along it)
    f32 sc[3];     // base size x spread x the size track
    f32 rot[3];    // radians
    f32 c0[3], c1[3], a0, a1;
    f32 age, life, t;
    u32 seed;      // for the caller's own draws (texture pattern, uv randoms)
    u32 id;        // the same particle on every frame of its life (its emission and index): a ribbon finds its earlier places by it
    f32 ef;        // where on its emission frame's path it was made: 1 the emitter's place on that frame, 0 its place a frame before (an emission by distance)
} UpP;

// PB-U-PTCL3: frames a dead particle is still returned for (0 everywhere but a history ribbon's draw, whose tail runs out after its particle: claim
// ult.vfx.stripe-history). Such a particle stands where it was on its last frame; its `age` is the true one (>= floor(life)).
static f32 s_up_linger;
static int s_up_kid;   // (set while a child emitter is drawn for one of its parent's particles)
// PB-W-UFX-RENDER (claim ult.vfx.child-inherit): while s_up_kid, what its particles take from the parent particle (ult_vfx_rec_inherit): its velocity
// on the child's first frame (v0; later frames read the instance's history of the parent's places), its rotation, colours and alphas on its last frame.
// The scale is not taken (31 children, no frame read; a base of 11 under a parent of 7 would be 77 if it multiplied). $SM_ULTFX_NOINHERIT=1: none, as before.
typedef struct UpInh {
    bool on, v0ok;
    UltVfxInherit r;
    f32 v0[3], rot[3], c0[3], c1[3], a0, a1;
} UpInh;
static UpInh s_up_inh;
// PB-W-UFX-NOISE: the curl-noise table the "FCLN" field reads (ult_exefs_curl_table, set by ult_vfx_create; NULL: that field is not evaluated)
static const int8_t *s_up_curl;
static uint32_t s_up_curl_n;
static bool s_up_nonoise;   // (SM_ULTFX_NONOISE: neither noise field, the state before PB-W-UFX-NOISE)

enum { UP_MAX = 256 };   // (PB-U-LAUNCHFX2: the flight smoke's trail by distance holds about 2.5 particles a frame for 100 frames)

// PB-U-LAUNCHFX2 (claim ult.vfx.emit-distance): the instance whose drawn places drive an emission by distance, and the emitter's index in its set (uv_draw sets them
// around each emitter's draw; NULL: an emitter by distance emits nothing, as with no travel). A child emitter (s_up_kid) keeps the clock.
#ifdef ULT_PTCL_EVAL_ONLY   // (tests/vfx_rules.c: no instances, an emitter by distance emits nothing)
typedef struct UvInst UvInst;
#endif
static const UvInst *s_up_path;
static u32 s_up_k;
static f32 s_up_wu = 1.0F;   // world units -> the units an emission by distance counts (1 / the request's size; claim ult.vfx.emit-distance-units)
static f32 s_up_lrate = 1.0F;   // the particle lives' factor (UvInst.lrate on the emitters it reaches; claim ult.vfx.life-rate)


// The clamped travel of one recorded age (0 for the emitter's first frame and before it: nothing has moved it yet).
static f32 up_dist_age(const UltVfxEmitDist *e, f32 st, f32 travel_world, u32 a)
{
    if ((f32)a <= st) return 0.0F;
    return ult_vfx_emit_distance_step(e, travel_world * s_up_wu);
}

#ifndef ULT_PTCL_EVAL_ONLY
// The emitter's clamped travel from its first frame up to each age a0 .. a1 (cum[a - a0]); false when the instance's history does not reach a1.
static bool up_dist_cum(const UvInst *in, u32 k, const UltVfxEmitDist *e, f32 st, u32 a0, u32 a1, f32 *cum)
{
    if (a1 > in->age || a1 < a0) return false;
    const u32 lo = in->age >= UV_HN - 1 ? in->age - (UV_HN - 1) : 0;   // (the oldest age the history can hold)
    f32 c = k < UV_DEM ? in->dbase[k] : 0.0F;
    for (u32 a = lo; a <= a1; a++) {
        const u32 hs = a % UV_HN;
        if (in->hok[hs] && in->hage[hs] == a) c += up_dist_age(e, st, in->hd[hs], a);
        if (a >= a0) cum[a - a0] = c;
    }
    if (a0 < lo)
        for (u32 a = a0; a < lo && a <= a1; a++) cum[a - a0] = k < UV_DEM ? in->dbase[k] : 0.0F;
    return true;
}

// The share of a velocity a particle of true age `age` takes at its emission and that velocity (world units a tick, in ev): the emitter's own (record 0x990,
// claim ult.vfx.emitter-velocity) or, for a child emitter's particle, its parent particle's (0x7D8 / 0x7E8, claim ult.vfx.child-inherit: the child's
// instance history holds the parent's places; a particle of the child's first frame has none before it and takes v0). 0: none.
static f32 up_vinh(const u8 *d, const UvInst *in, f32 age, f32 ev[3])
{
    static int off = -1;
    if (off < 0) off = getenv("SM_PTCL_NOVINH") != NULL;
    if (off) return 0.0F;
    if (s_up_kid) {
        if (!s_up_inh.on || !s_up_inh.r.vel || s_up_inh.r.vrate == 0.0F) return 0.0F;
        if (uv_vel_back(in, (u32)age, ev)) return s_up_inh.r.vrate;
        if ((u32)age >= in->age && s_up_inh.v0ok) {
            memcpy(ev, s_up_inh.v0, sizeof s_up_inh.v0);
            return s_up_inh.r.vrate;
        }
        return 0.0F;
    }
    const f32 k = ult_vfx_rec_velocity_inherit(d);
    return k != 0.0F && uv_vel_back(in, (u32)age, ev) ? k : 0.0F;
}
#else
static bool up_dist_cum(const UvInst *in, u32 k, const UltVfxEmitDist *e, f32 st, u32 a0, u32 a1, f32 *cum) { (void)in, (void)k, (void)e, (void)st, (void)a0, (void)a1, (void)cum; return false; }
#endif

static void up_dir(u32 *s, f32 o[3])
{
    const f32 y = 1.0F - 2.0F * rnd01(s), a = 6.2831853F * rnd01(s), q = sqrtf(fmaxf(0.0F, 1.0F - y * y));
    o[0] = q * sinf(a), o[1] = y, o[2] = q * cosf(a);
}

// A direction within `deg` degrees of d (unit), uniform over the cap.
static void up_cone(u32 *s, const f32 d[3], f32 deg, f32 o[3])
{
    if (!(deg > 0.0F)) {
        memcpy(o, d, sizeof(f32) * 3);
        return;
    }
    const f32 cm = cosf(fminf(deg, 180.0F) * 0.01745329F), y = cm + (1.0F - cm) * rnd01(s), a = 6.2831853F * rnd01(s), q = sqrtf(fmaxf(0.0F, 1.0F - y * y));
    f32 t1[3] = { 1.0F, 0.0F, 0.0F };
    if (fabsf(d[0]) > 0.9F) t1[0] = 0.0F, t1[1] = 1.0F;
    f32 b1[3] = { d[1] * t1[2] - d[2] * t1[1], d[2] * t1[0] - d[0] * t1[2], d[0] * t1[1] - d[1] * t1[0] };
    const f32 l = sqrtf(b1[0] * b1[0] + b1[1] * b1[1] + b1[2] * b1[2]);
    for (int c = 0; c < 3; c++) b1[c] /= l > 1e-6F ? l : 1.0F;
    const f32 b2[3] = { d[1] * b1[2] - d[2] * b1[1], d[2] * b1[0] - d[0] * b1[2], d[0] * b1[1] - d[1] * b1[0] };
    for (int c = 0; c < 3; c++) o[c] = d[c] * y + (b1[c] * cosf(a) + b2[c] * sinf(a)) * q;
}

static float up_r01(void *s) { return rnd01((u32 *)s); }

// Sum of k^i for i < a (a in frames, fractional allowed): the distance a unit velocity covers under the drag k.
static f32 up_geo(f32 k, f32 a)
{
    return k > 0.0F && k < 0.9999F ? (1.0F - powf(k, a)) / (1.0F - k) : a;
}

// `ea`: the emitter's animations (UltEffEmitter.ea, ULT_EA_*; NULL none). The per-particle fields (rate, life, base size, speeds, volume scale) take
// their value at the emission's frame (claim ult.vfx.emitter-anim: the size attribute of a particle stays what the track held when it was made).
// `stop`: the emitter's frame its emission ended on (the effect was told to end; its live particles run out), negative while it emits.
static u32 up_eval(const u8 *d, const u8 *const *ea, u32 seed, f32 age, f32 stop, UpP *out, u32 max)
{
    const bool inf = d[0x8A8] != 0;
    const f32 life0 = inf ? 1.0e9F : (f32)rd32(d + 0x8B8) * (s_up_kid ? 1.0F : s_up_lrate);
    UltVfxEmitDist ed;
    const bool bydist = !s_up_kid && ult_vfx_rec_emit_distance(d, &ed) && !getenv("SM_PTCL_NODIST");
    const f32 st = (f32)(s32)rd32(d + 0x7F4), iv = bydist ? 1.0F : (f32)(rd32(d + 0x808) < 100000u ? rd32(d + 0x808) + 1u : 1u);
    const u32 dur = rd32(d + 0x7FC);
    const bool once = d[0x7F0] != 0;
    const f32 rate = rdf(d + 0x800);
    const u8 *const ea_rate = ea ? ea[ULT_EA_RATE] : NULL;
    if (age < st || !(life0 >= 1.0F || (ea && ea[ULT_EA_LIFE])) || !(rate > 0.0F || ea_rate)) return 0;
    if (bydist && (!s_up_path || age != floorf(age))) return 0;   // (no places to travel through)
    s32 jmax = (s32)((age - st) / iv), jmin = 0;
    const u32 nem = dur > 0 ? (u32)((f32)(dur - 1) / iv) + 1u : 1u;   // (a one-shot emitter's emissions)
    if (once && jmax > (s32)nem - 1) jmax = (s32)nem - 1;
    f32 fade = 1.0F;   // (claim ult.vfx.fade-out: the emitter's alpha once its effect was told to end)
    if (stop >= 0.0F) {
        bool emits;
        fade = ult_vfx_fade_out(d, age - stop, &emits);
        if (!(fade > 0.0F) || stop < st || (inf && !d[0x755])) return 0;   // (a particle that never dies goes with its effect unless it fades)
        if (!emits) {
            const s32 jend = (s32)((stop - st) / iv);
            if (jmax > jend) jmax = jend;
        }
    }
    f32 lifemax = life0;   // (the longest life the track gives: the oldest emission that can still be alive)
    if (ea && ea[ULT_EA_LIFE] && ea[ULT_EA_LIFE][0])
        for (u32 k = 0, nk2 = rd32(ea[ULT_EA_LIFE] + 4); k < nk2 && k < 64; k++) lifemax = k ? fmaxf(lifemax, rdf(ea[ULT_EA_LIFE] + 12 + 16 * k)) : rdf(ea[ULT_EA_LIFE] + 12);
    if (!inf) {
        const f32 j0 = (age - st - lifemax - s_up_linger) / iv;
        if (j0 > 0.0F) jmin = (s32)j0;
    }
    if (inf && jmax > 0 && !once) jmax = 0;   // (a particle that never dies is made once)
    const u32 vt = d[0x838];
    const f32 R[3] = { rdf(d + 0x85C) * rdf(d + 0x868), rdf(d + 0x860) * rdf(d + 0x86C), rdf(d + 0x864) * rdf(d + 0x870) };
    const f32 sweep = rdf(d + 0x840), sw0 = rdf(d + 0x848), jit = rdf(d + 0x84C), hollow = fminf(fmaxf(1.0F - rdf(d + 0x850), 0.0F), 1.0F);
    const f32 drag = rdf(d + 0xC0), grav = rdf(d + 0x814), gd[3] = { rdf(d + 0x818) * grav, rdf(d + 0x81C) * grav, rdf(d + 0x820) * grav };
    const f32 vall = rdf(d + 0x964), vdir = rdf(d + 0x968), cone = rdf(d + 0x978);
    f32 dd[3] = { rdf(d + 0x96C), rdf(d + 0x970), rdf(d + 0x974) };
    {
        const f32 l = sqrtf(dd[0] * dd[0] + dd[1] * dd[1] + dd[2] * dd[2]);
        if (l > 1e-6F) dd[0] /= l, dd[1] /= l, dd[2] /= l;
    }
    const u32 nk[5] = { rd32(d + 0x60), rd32(d + 0x64), rd32(d + 0x68), rd32(d + 0x6C), rd32(d + 0x70) };
    u32 n = 0;
    // (an emission by distance: the clamped travel up to each emission frame, from the frame before the oldest one that can still be alive)
#ifdef ULT_PTCL_EVAL_ONLY
    enum { UV_HN = 1 };
#endif
    f32 dcum[UV_HN + 2];
    u32 da0 = 0;
    if (bydist) {
        if (jmax - jmin + 2 > UV_HN + 2) jmin = jmax - UV_HN;
        if (jmin < 0) jmin = 0;
        da0 = (u32)(st + (f32)jmin) > 0 ? (u32)(st + (f32)jmin) - 1u : 0u;
        if (jmax < jmin || !up_dist_cum(s_up_path, s_up_k, &ed, st, da0, (u32)(st + (f32)jmax), dcum)) return 0;
    }
    f32 racc = 0.0F;   // (an animated rate: the emissions before jmin summed, for the fractions carried over)
    if (ea_rate)
        for (s32 j = jmin > 4096 ? jmin - 4096 : 0; j < jmin; j++) {
            f32 rv[3] = { rate, 0.0F, 0.0F };
            ult_vfx_emitter_anim(ea_rate, st + (f32)j * iv, rv);
            racc += fmaxf(rv[0], 0.0F);
        }
    for (s32 j = jmin; j <= jmax && n < max; j++) {
        const f32 tb = st + (f32)j * iv;   // the emission's frame
        u32 cnt = ult_vfx_emit_count(rate, j, once, nem);   // (claim ult.vfx.oneshot-min-one)
        f32 dc0 = 0.0F, dc1 = 0.0F;   // (an emission by distance: the travel before this frame and after it)
        u32 dn = 0, dper = 1;
        if (bydist) {
            const u32 a = (u32)tb;
            dc1 = dcum[a - da0], dc0 = a > da0 ? dcum[a - 1 - da0] : dc1;
            dn = (u32)floorf(dc1 / ed.unit) - (u32)floorf(dc0 / ed.unit);
            // (one particle each time the travel passes the unit: with the record's rate as each emission's count, SYS_FLYROLL_AURA's sparks (rate 7) filled the
            // trail blue, b* -5.9 against the game's +11.1 on hits_smash_100; one each: +3.9)
            dper = 1u;
            cnt = dn * dper;
            if (cnt > ed.max) cnt = ed.max;
        }
        f32 life1 = life0, vall1 = vall, vdir1 = vdir, bs[3] = { rdf(d + 0x9C0), rdf(d + 0x9C4), rdf(d + 0x9C8) }, R1[3] = { R[0], R[1], R[2] };
        if (ea) {
            f32 v[3];
            if (ea_rate) {
                v[0] = rate;
                ult_vfx_emitter_anim(ea_rate, tb, v);
                const f32 r1 = fmaxf(v[0], 0.0F);
                cnt = (u32)floorf(racc + r1) - (u32)floorf(racc), racc += r1;
                if (bydist) cnt = dn * (dper = 1u) < ed.max ? dn * dper : ed.max;   // (by distance: one a crossing, as above)
            }
            if (!inf && ult_vfx_emitter_anim(ea[ULT_EA_LIFE], tb, v)) life1 = v[0];
            if (ult_vfx_emitter_anim(ea[ULT_EA_VALL], tb, v)) vall1 = v[0];
            if (ult_vfx_emitter_anim(ea[ULT_EA_VDIR], tb, v)) vdir1 = v[0];
            (void)ult_vfx_emitter_anim(ea[ULT_EA_PSIZE], tb, bs);
            if (ult_vfx_emitter_anim(ea[ULT_EA_SHAPE], tb, v))
                for (int c = 0; c < 3; c++) R1[c] = rdf(d + 0x85C + 4 * c) * v[c];
        }
        // PB-U-DRAWDIFF (claim ult.vfx.equal-parts-burst, inferred from the game's instance counts): the equal parts multiply an emission only when the emitter
        // emits on a single frame (one-shot with 0x7FC <= 1: SYS_LANDING_SMOKE's smoke2 5 at once, SYS_DOWN_SMOKE's smoke2_L 8). One that emits over several frames makes its
        // rate a frame, each particle somewhere on the arc (SYS_WHIRLWIND_R's smoke2, rate 2 over 6 frames in 11 parts: 2 a frame, 12 in all; Pikachu's Thunder
        // hit lightning2, 3 parts: one an emission). Kind 6's 64 are directions to pick from, never a count (Fox Illusion's Line1, rate 10: 12 particles).
        // R4-U-FXB (claim ult.vfx.equal-parts-interval): an endless emitter whose emissions are one frame each, spaced by 0x808, bursts its equal parts too
        // (Pac-Man's PACMAN_FRUIT_CHANGE dot1: 8 parts every 10 frames, the game's ring of eight dots; Shulk's MONADARTS_CENTER line1: 5 parts every 2).
        // $SM_ULTFX_OLDBURST=1: the old rule (one-shot only).
        static int s_oldburst = -1;
        if (s_oldburst < 0) s_oldburst = getenv("SM_ULTFX_OLDBURST") != NULL;
        const bool burst = dur <= 1 && (once || (!s_oldburst && iv > 1.0F && !bydist));   // (an emitter that is not one-shot emits for as long as its effect stands: claim ult.vfx.endless-emitter)
        u32 parts = 1;
        if (vt == 2) parts = burst ? rd32(d + 0x880) : 1;
        else if (vt == 13) parts = rd32(d + 0x888);
        else if (vt == 5) {
            static const u8 kTbl[8] = { 2, 3, 4, 6, 8, 12, 20, 32 };
            parts = kTbl[d[0x83C] & 7];
        }
        if (parts < 1 || parts > 64) parts = 1;
        // R4-U-FXA (claim ult.vfx.line-parts-stream): a line in equal parts that emits over several frames does not multiply its emissions either: each
        // particle takes the next part, from the line's +z end (Mega Man's Charge Shot rings, 3 parts, one ring every 2 frames: the game shows one ring
        // at a time stepping ahead of the cannon, sp_rockman_fsmash_full 442 .. 448; multiplied, three stood at once). SM_ULTFX_LINEPARTSALL=1: as before.
        static int lpall = -1;
        if (lpall < 0) lpall = getenv("SM_ULTFX_LINEPARTSALL") != NULL;
        const bool lstream = vt == 13 && !burst && parts > 1 && !lpall;
        const u32 cnt1 = cnt;
        if (!lstream) cnt *= parts;
        if (cnt > 64) cnt = 64;
        if (bydist) dper *= parts;
        const f32 pa_true = age - (st + (f32)j * iv);
        u32 es = seed ^ ((u32)j * 0x9E3779B1u) ^ 0x51ED270Bu;
        (void)rng(&es);
        const f32 arc0 = sw0 + (d[0x839] ? rnd01(&es) * 6.2831853F : 0.0F);
        for (u32 i = 0; i < cnt && n < max; i++) {
            u32 s = seed ^ ((u32)j * 0x85EBCA6Bu) ^ ((i + 1u) * 0xC2B2AE35u);
            (void)rng(&s);
            UpP *q = &out[n];
            q->seed = s, q->id = ((u32)j << 8) ^ i;
            q->ef = 1.0F;
            if (bydist && dc1 > dc0) {   // (the emission's point on the frame's path: where the travel passed its multiple of the unit)
                const f32 at = (floorf(dc0 / ed.unit) + (f32)(i / (dper ? dper : 1u) + 1u)) * ed.unit;
                q->ef = fminf(fmaxf((at - dc0) / (dc1 - dc0), 0.0F), 1.0F);
            }
            q->life = inf ? life0 : fmaxf(1.0F, life1 * (1.0F - rnd01(&s) * (f32)rd32(d + 0x8BC) * 0.01F));
            f32 dir[3] = { 0.0F, 0.0F, 0.0F }, p0[3] = { 0.0F, 0.0F, 0.0F };
            switch (vt) {
            case 1: case 2: case 3: case 8: case 9: {
                // PB-U-DRAWDIFF (claim ult.vfx.arc-centre): an arc shorter than the circle is centred on 0x848, and its equal parts stand on both of its ends
                // (the game's per-instance velocities: SYS_LANDING_SMOKE's smoke2, 90 degrees about 180 in 5 parts, leaves at -45 .. +45 of the joint's -z in steps of
                // 22.5; SYS_DOWN_SMOKE's smoke2_L, 120 about 0 in 8 parts, at -60 .. +60; SYS_H_SMOKE_A's smokeline1, a random 45 about 140, within 120 .. 156).
                // The jitter 0x84C reaches twice its value either way (5 degrees: -9 .. +7 of the part's angle over ten particles). A whole circle starts at 0x848.
                const bool arc = sweep > 0.0F && sweep < 6.2731853F;
                const bool spread = vt != 2 || (!burst && rd32(d + 0x880) > 1);   // (anywhere on the arc: a random circle, or equal parts emitted over several frames)
                const f32 fr = spread ? rnd01(&s) : !arc ? (f32)(i % parts) / (f32)parts : parts > 1 ? (f32)(i % parts) / (f32)(parts - 1) : 0.5F;
                const f32 th = arc0 + (arc ? (fr - 0.5F) * sweep : fr * 6.2831853F) + (2.0F * rnd01(&s) - 1.0F) * 2.0F * jit;
                dir[0] = sinf(th), dir[2] = cosf(th);
                const f32 rr = (vt == 3 || vt == 9) ? sqrtf(hollow * hollow + (1.0F - hollow * hollow) * rnd01(&s)) : 1.0F;
                p0[0] = dir[0] * R1[0] * rr, p0[2] = dir[2] * R1[2] * rr;
                if (vt == 8 || vt == 9) p0[1] = (2.0F * rnd01(&s) - 1.0F) * R1[1];
                break;
            }
            case 4: case 5: case 6: case 7: {
                up_dir(&s, dir);
                const f32 h3 = hollow * hollow * hollow, rr = vt == 7 ? cbrtf(h3 + (1.0F - h3) * rnd01(&s)) : 1.0F;
                for (int c = 0; c < 3; c++) p0[c] = dir[c] * R1[c] * rr;
                break;
            }
            case 10: case 11: {
                for (int c = 0; c < 3; c++) p0[c] = (2.0F * rnd01(&s) - 1.0F) * R1[c];
                const f32 l = sqrtf(p0[0] * p0[0] + p0[1] * p0[1] + p0[2] * p0[2]);
                if (l > 1e-6F) dir[0] = p0[0] / l, dir[1] = p0[1] / l, dir[2] = p0[2] / l;
                break;
            }
            case 12: case 13: {
                const f32 fr = lstream ? 1.0F - (f32)(((u32)j * cnt1 + i) % parts) / (f32)(parts - 1) : vt == 13 ? (parts > 1 ? (f32)(i % parts) / (f32)(parts - 1) : 0.5F) : rnd01(&s);
                // (R4-U-FXA, claim ult.vfx.line-parts-stream: the centre 0x854 is in half lengths: the Charge Shot's -1 on a line of 10 centres it 5 ahead, where
                // the whole length put its rings 5 ahead of the game's; SM_ULTFX_LINECENTRELEN=1: as before)
                // (PT1230b ULT-FXLEFT, claim ult.vfx.line-centre-sign: a line that is not streamed in parts has its centre on the other side, -0x854 half lengths:
                // SYS_HIT_CUT's flash line (line1_alpha, centre 1 on a line of 50) stands 25 along the set's -z in the game's draws, its tip just above the hit and
                // most of it below the floor, sp_kirby_cutter_hit 447 .. 452; at +z it rose as a wide white blade over every slash hit. The streamed rings of Mega
                // Man's Charge Shot keep the fitted +0x854 (frames of sp_rockman_fsmash_full: negated, they stood behind the cannon). SM_ULTFX_LINECENTREPOS=1:
                // +0x854 for every line, as before.)
                static int clen = -1, cpos = -1;
                if (clen < 0) clen = getenv("SM_ULTFX_LINECENTRELEN") != NULL;
                if (cpos < 0) cpos = getenv("SM_ULTFX_LINECENTREPOS") != NULL;
                const f32 csgn = lstream || cpos ? 0.5F : -0.5F;
                p0[2] = clen ? (fr - 0.5F + rdf(d + 0x854)) * rdf(d + 0x858) * rdf(d + 0x870) : (fr - 0.5F + csgn * rdf(d + 0x854)) * rdf(d + 0x858) * rdf(d + 0x870);
                break;
            }
            default:
                up_dir(&s, dir);
                break;
            }
            f32 v0[3], cd[3];
            up_cone(&s, dd, cone, cd);
            for (int c = 0; c < 3; c++) v0[c] = dir[c] * vall1 + cd[c] * vdir1 + rdf(d + 0x980 + 4 * c) * (2.0F * rnd01(&s) - 1.0F);
            if (rdf(d + 0x97C) != 0.0F) {
                const f32 l = sqrtf(p0[0] * p0[0] + p0[2] * p0[2]);
                if (l > 1e-6F) v0[0] += p0[0] / l * rdf(d + 0x97C), v0[2] += p0[2] / l * rdf(d + 0x97C);
            }
            const f32 vr = 1.0F - rnd01(&s) * rdf(d + 0x98C) * 0.01F, pj = rdf(d + 0x810);
            for (int c = 0; c < 3; c++) v0[c] *= vr, p0[c] += pj != 0.0F ? (2.0F * rnd01(&s) - 1.0F) * pj : 0.0F;
            const f32 szr = rnd01(&s);
            f32 rr3[3], rv3[3];
            for (int c = 0; c < 3; c++) rr3[c] = rnd01(&s), rv3[c] = rnd01(&s);
            // PB-U-DRAWDIFF (claim ult.vfx.particle-frames): a particle of life L is drawn for floor(L) frames, ages 0 .. floor(L) - 1 (the game's vertex programs
            // collapse the quad from age floor(L) on: 630 single-particle draws with fractional lives, visible at floor(L) - 1 in 295, at floor(L) in none of 35)
            if (pa_true >= floorf(q->life) + s_up_linger || pa_true < 0.0F) continue;
            const f32 pa = pa_true >= floorf(q->life) ? floorf(q->life) - 1.0F : pa_true;   // (lingering: its last frame)
            // PB-U-DRAWDIFF, from the game's sprite vertex programs and their per-instance records (claim ult.vfx.particle-clock):
            // - the tracks run on age / floor(life) (the program divides the age by the truncated life attribute);
            // - a particle has moved one step when it is first drawn: at age a it stands at p0 + the sum of a + 1 velocity steps (SYS_RUN_SMOKE's smoke2b,
            //   made on the emitter's y = 0 circle, is at y = its first velocity at age 0; its velocity record is then v0 x drag, its last-step record v0).
            q->age = pa_true, q->t = inf ? 0.0F : pa / floorf(q->life);
            // (claim ult.vfx.track-loop: a looping track's own time)
            u32 ls = q->seed ^ 0x4CF5AD43u;
            (void)rng(&ls);
            f32 tk[5];
            for (u32 k = 0; k < 5; k++) tk[k] = ult_vfx_track_time(d, k, pa, q->t, rnd01(&ls));
            const f32 ps = pa + 1.0F;
            const f32 g1 = up_geo(drag, ps), g2 = drag > 0.0F && drag < 0.9999F ? (ps - g1) / (1.0F - drag) : 0.5F * ps * ps;
            const f32 g1p = up_geo(drag, pa), g2p = drag > 0.0F && drag < 0.9999F ? (pa - g1p) / (1.0F - drag) : 0.5F * pa * pa;
            const f32 kd = drag > 0.0F && drag < 0.9999F ? powf(drag, ps) : 1.0F;
            for (int c = 0; c < 3; c++) {
                q->pos[c] = p0[c] + v0[c] * g1 + gd[c] * g2, q->vel[c] = v0[c] * kd + gd[c] * g1;
                q->dp[c] = v0[c] * (g1 - g1p) + gd[c] * (g2 - g2p);
            }
            if (ea && (ea[ULT_EA_FSPN] || ea[ULT_EA_FMAG] || ea[ULT_EA_FCOV] || ea[ULT_EA_FPAD] || ea[ULT_EA_FRN1] || ea[ULT_EA_FCOL] || (ea[ULT_EA_FRND] && !s_up_nonoise) ||
                       (ea[ULT_EA_FCLN] && s_up_curl))) {
                // (claim ult.vfx.fields: the fields act frame by frame, so the particle is stepped from its birth, one step more than its age as above; at
                // most 600 frames)
                const f32 dk = drag > 0.0F && drag < 0.9999F ? drag : 1.0F;
                u32 fs = q->seed ^ 0x68E31DA4u;
                (void)rng(&fs);
                memcpy(q->pos, p0, sizeof q->pos), memcpy(q->vel, v0, sizeof q->vel);
                // (PB-W-UFX-NOISE: the noise fields' particle randoms and clocks; the emitter's clock at a step is the emission's frame + the age)
                UltVfxFieldCtx fcx = { .drag = drag, .curl = s_up_curl, .cn = s_up_curl_n };
                {
                    u32 ns = q->seed ^ 0x2545F491u;
                    (void)rng(&ns);
                    for (int c = 0; c < 3; c++) fcx.rnd[c] = rnd01(&ns);
                }
                for (u32 fr = 0, nfr = ps < 600.0F ? (u32)ps : 600u; fr < nfr; fr++) {
                    f32 was[3];
                    memcpy(was, q->pos, sizeof was);
                    for (int c = 0; c < 3; c++) q->pos[c] += q->vel[c], q->vel[c] = q->vel[c] * dk + gd[c];
                    fcx.age = (f32)fr, fcx.etime = tb + (f32)fr;
                    ult_vfx_fields(ea, q->pos, q->vel, fr, up_r01, &fs, s_up_nonoise ? NULL : &fcx);
                    for (int c = 0; c < 3; c++) q->dp[c] = q->pos[c] - was[c];
                }
            }
            if (q->vel[0] == 0.0F && q->vel[1] == 0.0F && q->vel[2] == 0.0F) memcpy(q->vel, dir, sizeof q->vel);   // (a particle at rest faces the way it was made)
            f32 key[3] = { 1.0F, 1.0F, 1.0F };
            if (nk[4]) eval_keys(d + 0x600, nk[4], tk[4], key);
            for (int c = 0; c < 3; c++) q->sc[c] = bs[c] * (1.0F - szr * rdf(d + 0x9CC + 4 * c) * 0.01F) * key[c];
            f32 wave[3];   // (claim ult.vfx.scale-wave)
            u32 ws = q->seed ^ 0x1B873593u;
            (void)rng(&ws);
            const bool waved = ult_vfx_scale_wave(d, pa, rnd01(&ws), wave);
            if (waved) q->sc[0] *= wave[0], q->sc[1] *= wave[1], q->sc[2] *= wave[0];
            const f32 sp = up_geo(rdf(d + 0x72C), pa);
            for (int c = 0; c < 3; c++) {
                const f32 sgn = d[0x8AD + c] && (rng(&s) & 1u) ? -1.0F : 1.0F;
                q->rot[c] = !d[0x8B0 + c] ? 0.0F : sgn * (rdf(d + 0x700 + 4 * c) + rr3[c] * rdf(d + 0x710 + 4 * c) + (rdf(d + 0x720 + 4 * c) + rv3[c] * rdf(d + 0x730 + 4 * c)) * sp);
            }
            f32 av[3];
            for (int c = 0; c < 3; c++) q->c0[c] = rdf(d + 0x9A0 + 4 * c), q->c1[c] = rdf(d + 0x9B0 + 4 * c);
            q->a0 = rdf(d + 0x9AC), q->a1 = rdf(d + 0x9BC);
            // (track kind 3: the table is a palette, one entry per particle at random: its keys all sit at time 0; claim ult.vfx.colour-random)
            u32 cs = q->seed ^ 0x7F4A7C15u;
            (void)rng(&cs);
            if (d[0x99C] == 3 && nk[0]) {
                const u8 *k = d + 0x3C0 + 16 * ((u32)(rnd01(&cs) * (f32)(nk[0] > 8 ? 8 : nk[0])) % (nk[0] > 8 ? 8 : nk[0]));
                for (int c = 0; c < 3; c++) q->c0[c] = rdf(k + 4 * c);
            } else if (d[0x99C] && nk[0]) eval_keys(d + 0x3C0, nk[0], tk[0], q->c0);
            if (d[0x99D] == 3 && nk[2]) {
                const u8 *k = d + 0x4C0 + 16 * ((u32)(rnd01(&cs) * (f32)(nk[2] > 8 ? 8 : nk[2])) % (nk[2] > 8 ? 8 : nk[2]));
                for (int c = 0; c < 3; c++) q->c1[c] = rdf(k + 4 * c);
            } else if (d[0x99D] && nk[2]) eval_keys(d + 0x4C0, nk[2], tk[2], q->c1);
            if (d[0x99E] && nk[1]) eval_keys(d + 0x440, nk[1], tk[1], av), q->a0 = av[0];
            if (d[0x99F] && nk[3]) eval_keys(d + 0x540, nk[3], tk[3], av), q->a1 = av[0];
            if (s_up_kid && s_up_inh.on) {   // (claim ult.vfx.child-inherit: the parent particle's rotation, colours and alphas, on top of the child's own)
                const UpInh *ih = &s_up_inh;
                for (int c = 0; c < 3; c++) {
                    if (ih->r.rot) q->rot[c] += ih->rot[c];
                    if (ih->r.c0) q->c0[c] *= ih->c0[c];
                    if (ih->r.c1) q->c1[c] *= ih->c1[c];
                }
                if (ih->r.a0) q->a0 *= ih->a0;
                if (ih->r.a1) q->a1 *= ih->a1;
            }
            // (the wave's and the fade's alpha: on the dissolve combine 0x8F9 = 4 the texture's factor is alpha 1)
            if (d[0x8F9] == 4) q->a1 *= fade * (waved ? wave[2] : 1.0F);
            else q->a0 *= fade * (waved ? wave[2] : 1.0F);
            n++;
        }
    }
    return n;
}

// The cell of sampler k's sheet a particle shows (0xA50 + 0x10 k: 0 none, 1 over the life, 2 one step per 0x114 frames then held, 3 the same looping,
// 4 a random cell; the table at 0x120 + 0x90 k lists the cells in order, 0x110 its length).
static u32 up_cell(const u8 *d, u32 k, const UpP *q)
{
    const u8 *b = d + 0x110 + 0x90 * k;
    const u32 type = d[0xA50 + 0x10 * k];
    u32 n = (u32)rdf(b), fq = (u32)rdf(b + 4), nr = (u32)rdf(b + 8);   // (floats in the record)
    if (n > 32) n = 32;
    if (fq < 1) fq = 1;
    u32 ix = 0;
    if (type == 4) {
        u32 s = q->seed ^ 0x3C6EF372u;
        return nr ? (u32)(rnd01(&s) * (f32)nr) % nr : 0;
    }
    if (!n || !type) return 0;
    if (type == 1) ix = (u32)(q->t * (f32)n);
    else ix = (u32)q->age / fq;
    if (type == 3) ix %= n;
    if (ix >= n) ix = n - 1;
    return rd32(b + 0x10 + 4 * ix);
}

#ifndef ULT_PTCL_EVAL_ONLY   // (tests/vfx_rules.c includes the evaluator alone)
// The emitter's own transform and colours at its clock: the record's fields, or their animations' values (claim ult.vfx.emitter-anim: the game's draw carries
// the animated emitter colour in its set colour words, PIKACHU_ROCKET_HOLD2 impactring1). t translation 0x770, r rotation 0x788 (radians; the track's keys are
// degrees), s scale 0x7A0, c0 / c1 colour and alpha 0x7AC / 0x7BC.
typedef struct UpEm {
    f32 t[3], r[3], s[3], c0[4], c1[4];
} UpEm;

static void up_emitter(const UltEffEmitter *m, f32 clock, UpEm *o)
{
    const u8 *d = m->d;
    f32 v[3];
    for (int c = 0; c < 3; c++) {
        o->t[c] = rdf(d + 0x770 + 4 * c), o->r[c] = rdf(d + 0x788 + 4 * c), o->s[c] = rdf(d + 0x7A0 + 4 * c);
        o->c0[c] = rdf(d + 0x7AC + 4 * c), o->c1[c] = rdf(d + 0x7BC + 4 * c);
        if (!(o->s[c] > 0.0F)) o->s[c] = 1.0F;
    }
    o->c0[3] = rdf(d + 0x7B8), o->c1[3] = rdf(d + 0x7C8);
    (void)ult_vfx_emitter_anim(m->ea[ULT_EA_TRANS], clock, o->t);
    if (ult_vfx_emitter_anim(m->ea[ULT_EA_ROT], clock, v))
        for (int c = 0; c < 3; c++) o->r[c] = v[c] * 0.01745329F;
    if (ult_vfx_emitter_anim(m->ea[ULT_EA_SCALE], clock, v))
        for (int c = 0; c < 3; c++) o->s[c] = fmaxf(v[c], 0.0F);
    (void)ult_vfx_emitter_anim(m->ea[ULT_EA_COL0], clock, o->c0);
    (void)ult_vfx_emitter_anim(m->ea[ULT_EA_COL1], clock, o->c1);
    if (ult_vfx_emitter_anim(m->ea[ULT_EA_ALPHA0], clock, v)) o->c0[3] = v[0];
    if (ult_vfx_emitter_anim(m->ea[ULT_EA_ALPHA1], clock, v)) o->c1[3] = v[0];
}
// Sampler 0's wrap modes (0x9F8 u, 0x9F9 v: 0 mirror, 1 repeat, 2 clamp, 3 mirror once) as draw flags. The draw state has one repeat flag for both axes:
// a sampler that repeats on one axis and clamps on the other repeats on both, and so does the whole draw when its second or third sampler (a colour ramp
// scrolled along a smash arc) repeats: the draw's other textures can only repeat or clamp with the first.
static u32 up_wrap(const u8 *d)
{
    const u8 wu = d[0x9F8], wv = d[0x9F9];
    if (wu == 1 || wv == 1) return VFX_REPEAT;
    for (u32 k = 1; k < 3; k++)
        if (rd32(d + 0x9F0 + 0x20 * k) != 0xFFFFFFFFu && (d[0x9F8 + 0x20 * k] == 1 || d[0x9F9 + 0x20 * k] == 1)) return VFX_REPEAT;
    return (wu == 0 ? VFX_MIRROR_S : 0u) | (wv == 0 ? VFX_MIRROR_T : 0u);
}

// The alpha combine 0x8F9 = 4 is a dissolve (claim ult.vfx.alpha-dissolve): alpha = clamp(clamp((texture alpha - alpha 0) x 4) x alpha 1) x the set's alpha,
// alpha 0 the threshold (PB-U-ALPHA: the game's fragment programs be255e8e (sprites: SYS_DOWN_SMOKE-like smoke1 / 2 / 3) and 4960326f (models: Luigi's
// Cyclone tornado2, Mario's cape wind, where the texture alpha is x the model's vertex alpha first); SYS_DOWN_SMOKE's clouds: alpha 0 rises 0.05 -> 1 while
// they erode). Drawn by the effect program's EFT_DISSOLVE: the threshold rides in env's alpha, alpha 1 in the alpha gain (it passes 1: 1.5 .. 4 on the
// fireball's spheres and the tornado), the set's alpha in prim's. Before, an alpha test at alpha 0 / alpha 1 drew a hard edge where the game has a ramp a
// quarter of the texture's alpha range wide. Returns the threshold for env's alpha. $SM_ULTFX_DISSOLVETEST=1: the alpha test as before (the vertex alpha
// in *ta, the threshold 0).
static f32 up_dissolve(VfxState *st, f32 a0, f32 a1, f32 *ta)
{
    static int old = -1;
    if (old < 0) old = getenv("SM_ULTFX_DISSOLVETEST") != NULL;
    if (old) {
        const f32 pa = a1 < 1.0F ? (a1 > 0.0F ? a1 : 0.0F) : 1.0F, th = a1 > 1e-4F ? a0 / a1 * pa : 2.0F;
        st->cmp0 = VFX_CMP_GREATER, st->ref0 = (u8)(th >= 1.0F ? 255 : th <= 0.0F ? 0 : (u8)(th * 255.0F)), st->op = 0, st->cmp1 = VFX_CMP_ALWAYS, st->ref1 = 0;
        *ta *= th >= 1.0F ? 0.0F : pa;
        return 0.0F;
    }
    if (st->prog != VFX_PROG_EFT) st->prog = VFX_PROG_EFT, st->eft = 0, st->eft_k[0] = st->eft_k[1] = 0.0F;   // (one sampler: the program's combine is the plain mix)
    if (!(st->eft_k[3] > 0.0F)) st->eft_k[3] = 1.0F;
    st->eft |= EFT_DISSOLVE;
    st->eft_k[2] = fminf(fmaxf(a1, 0.0F), 64.0F);
    return fminf(fmaxf(a0, 0.0F), 1.0F);
}

// An emitter that is not one-shot (0x7F0 clear) emits for as long as its effect stands (claim ult.vfx.endless-emitter): PIKACHU_ROCKET_HOLD2's three emitters
// (interval 6, "duration" 1) are made every 7th frame of the game's clock through the whole 60-tick charge, from one request.
static bool up_set_endless(const UltEff *e, s32 si)
{
    if (si < 0 || si >= (s32)e->nset) return false;
    for (u32 k = 0; k < e->set[si].count; k++) {
        const u8 *d = e->em[e->set[si].first + k].d;
        if (d[0x750] && (d[0x8A8] || (!d[0x7F0] && rd32(d + 0x8B8) >= 1 && rd32(d + 0x8B8) <= 600))) return true;   // (or its particles never die)
    }
    return false;
}

// The longest particle life of a set, in frames: how long it shows after its emission stops.
static u32 up_set_tail(const UltEff *e, s32 si)
{
    u32 t = 0;
    if (si >= 0 && si < (s32)e->nset)
        for (u32 k = 0; k < e->set[si].count; k++) {
            const u8 *d = e->em[e->set[si].first + k].d;
            u32 l = d[0x8A8] ? 0 : rd32(d + 0x8B8);
            const u8 *al = e->em[e->set[si].first + k].ea[ULT_EA_LIFE];
            if (al && al[0])
                for (u32 q = 0, nq = rd32(al + 4); q < nq && q < 64; q++) l = (u32)fmaxf((f32)l, rdf(al + 12 + 16 * q));
            if (d[0x755] && rd32(d + 0x768) <= 600) l = d[0x754] && l < rd32(d + 0x768) ? l : rd32(d + 0x768);   // (claim ult.vfx.fade-out: gone when its fade is over)
            if (l <= 600 && l > t) t = l;
        }
    return t;
}

// SM_ULTFX_BOUND=1 (stderr) or =FILE (appended, one write per line: several processes may share it): the roster sweep's per-draw check (tools/dev/smdev.py fuzz ultimate --audit runs the draws without a window). One stderr line per set / emitter
// whose evaluated draw passes a bound, again each time its worst grows by a quarter: "ptclbound SET/EMITTER n N size S cover C add A": N live particles (bound 48),
// S the largest world size of one particle in stage units (bound 90, half of Final Destination's floor), C the summed alpha-weighted area of the emitter's
// particles in square units (bound 12000 additive, 40000 otherwise: a screen at the match camera is about 6000).
static void up_bound(const char *set, const char *em, u32 n, f32 size, f32 cover, bool add)
{
    static int on = -1;
    static FILE *of;
    if (on < 0) {
        const char *e = getenv("SM_ULTFX_BOUND");
        on = e != NULL;
        of = e && strcmp(e, "1") ? fopen(e, "a") : NULL;
        if (of) setvbuf(of, NULL, _IOLBF, 0);
    }
    if (!on) return;
    if (n <= 48 && size <= 90.0F && cover <= (add ? 12000.0F : 40000.0F)) return;
    static struct { u32 key; f32 worst; } tab[4096];
    u32 h = 2166136261u;
    for (const char *q = set; *q; q++) h = (h ^ (u8)*q) * 16777619u;
    for (const char *q = em; *q; q++) h = (h ^ (u8)*q) * 16777619u;
    if (!h) h = 1;
    const f32 score = (f32)n / 48.0F + size / 90.0F + cover / (add ? 12000.0F : 40000.0F);
    u32 i = h & 4095u;
    for (u32 g = 0; g < 4096 && tab[i].key && tab[i].key != h; g++) i = (i + 1) & 4095u;
    if (tab[i].key == h && score < tab[i].worst * 1.25F) return;
    tab[i].key = h, tab[i].worst = score;
    fprintf(of ? of : stderr, "ptclbound %s/%s n %u size %.1f cover %.0f add %d\n", set, em, n, (double)size, (double)cover, (int)add);
}

// Which requests take the record's particles (their sprite and model emitters): every one. PB-U-FXFIX turned the evaluator on for ef_common outside the hit sets
// and Mario's packages; PB-U-PTCLALL widened it in steps (Fox's and Pikachu's packages, the hit sets, weapons' and every fighter's packages, the stage's sets), each
// compared with the game's frames (docs/porting/ult-effects/FORMAT.md, "The evaluator's scope"). The switches are for comparisons only:
// SM_ULTFX_NOPTCL=1 none (the earlier fitted draws), SM_ULTFX_PTCLOLD=1 PB-U-FXFIX's scope, SM_ULTFX_PTCLSTEP=1 .. 3 the steps before the last.
static bool up_scope(const UvPkg *p, const UvInst *in)
{
    static int off = -1, step = 4;
    if (off < 0) {
        off = getenv("SM_ULTFX_NOPTCL") != NULL;
        if (getenv("SM_ULTFX_PTCLOLD")) step = 0;
        else if (getenv("SM_ULTFX_PTCLSTEP")) step = atoi(getenv("SM_ULTFX_PTCLSTEP"));
    }
    if (off) return false;
    if (step >= 4) return true;
    if (in->amb) return false;                                   // (step 4: the stage's sets)
    const bool own = strcmp(p->name, "common") != 0;
    const bool first = !strcmp(p->name, "mario") || !strcmp(p->name, "mariod") || (step >= 1 && (!strcmp(p->name, "fox") || !strcmp(p->name, "pikachu")));
    if (in->art || (own && !first)) return step >= 3;            // (step 3: weapons' requests and every fighter's package)
    if (!strncmp(p->eff->h[in->handle].name, "SYS_HIT_", 8)) return step >= 2;   // (step 2: the hit sets)
    return true;
}

static bool up_want(const UvPkg *p, const UvInst *in, const UltEffEmitter *m)
{
    (void)m;
    return up_scope(p, in);
}

// $SM_ULTFX_NOREFRACT=1: refraction emitters are not drawn (before PB-W-UFX-RENDER; claim ult.vfx.refraction-draw)
static bool up_norefract(void)
{
    static int v = -1;
    if (v < 0) v = getenv("SM_ULTFX_NOREFRACT") != NULL;
    return v != 0;
}
#endif
