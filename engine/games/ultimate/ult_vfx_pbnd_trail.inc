// ult_vfx_pbnd_trail.inc — PB-NOTES-D: the sword trails of the effect scripts' AFTER_IMAGE4_ON_arg29 / AFTER_IMAGE_OFF (claim ult.vfx.after-image).
// Included by ult_vfx.c (render side; nothing here is sim state).
//
// The command (754 calls over the roster) names two textures (tex_<fighter>_sword1 / 2 in effect/fighter/<fighter>/trail/), a length, and the blade's
// two edge points as (joint, x, y, z) each: Link's are the sword joint at (1, 0, 0) and (14.6, 0.2, -0.2). The game samples the two points every
// frame and draws a ribbon through the last samples; AFTER_IMAGE_OFF's number is the frames the ribbon takes to run out. Before this nothing drew
// them: Link's forward smash and Spin Attack had no swoosh at all. Read here: the textures, the points, the length, the fade. Not read: the
// command's effect (a glint the ribbon carries), its axis / blend / cull constants and its last two numbers (1.3, 0.2); the ribbon's width
// profile and colour are the textures' as they are (divergence ult.vfx.partial).

// The reflected CRC-32 continued over more bytes from a finished CRC (hash40's low word): a texture's file name hash from its name's hash.
static u64 pbnd_h40_append(u64 h, const char *suffix)
{
    u32 c = ~(u32)h;
    size_t n = 0;
    for (; suffix[n]; n++) {
        c ^= (u8)suffix[n];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return (u64)(~c) | ((u64)((h >> 32) + n) << 32);
}

// The GPU texture of trail texture `h` (a hash40 of its name) in fighter folder `fname`: 0 when it cannot be read.
static u32 pbnd_trail_tex(UltVfx *u, const char *fname, u64 h)
{
    if (!h || !u->gpu.tex_create) return 0;
    for (u32 i = 0; i < UV_TTEX; i++)
        if (u->ttex[i].h == h) return u->ttex[i].tex;
    u32 slot = UV_TTEX;
    for (u32 i = 0; i < UV_TTEX && slot == UV_TTEX; i++)
        if (!u->ttex[i].h) slot = i;
    if (slot == UV_TTEX) return 0;
    u->ttex[slot].h = h;
    const UltGame *g = ult_loader();
    if (!g || !g->fs || !fname) return 0;
    char path[160], err[128];
    snprintf(path, sizeof path, "effect/fighter/%s/trail/#0x%010llx", fname, (unsigned long long)pbnd_h40_append(h, ".nutexb"));
    u32 sz = 0;
    u8 *b = ult_fs_read(g->fs, path, &sz);
    if (!b) return 0;
    RmImage im;
    UltTexInfo ti;
    if (ult_nutexb_decode(b, sz, &im, &ti, err, sizeof err)) {
        if (getenv("SM_PBND_TRAILDUMP")) {   // calibration: the decoded texture as raw RGBA (magick -size WxH -depth 8 rgba:F out.png)
            char fn[200];
            snprintf(fn, sizeof fn, "%s/trail_%010llx_%ux%u.rgba", getenv("SM_PBND_TRAILDUMP"), (unsigned long long)h, im.w, im.h);
            FILE *f = fopen(fn, "wb");
            if (f) fwrite(im.rgba, 4, (size_t)im.w * im.h, f), fclose(f);
        }
        u->ttex[slot].tex = u->gpu.tex_create(u->gpu.user, im.rgba, im.w, im.h, true);
        free(im.rgba);
    }
    free(b);
    return u->ttex[slot].tex;
}

// AFTER_IMAGE4_ON_arg29 (args after self: tex1, tex2, length, joint1, x1, y1, z1, joint2, x2, y2, z2, ...): the event's words (derive_events)
static void pbnd_trail_event(const UvCmd *cm, u32 a[20])
{
    const u32 *ar = cm->args, n = cm->nargs, k = cm->k0;   // (k: a raw effect!(self, MA_MSC_CMD_EFFECT_AFTER_IMAGE3_ON, ...) call, raw_cmd_of)
    const u64 t1 = a_hash(ar, n, k + 1), t2 = a_hash(ar, n, k + 2), j1 = a_hash(ar, n, k + 4), j2 = a_hash(ar, n, k + 8);
    a[1] = (u32)t1, a[2] = (u32)(t1 >> 32), a[3] = (u32)j1, a[4] = (u32)(j1 >> 32);
    for (u32 q = 0; q < 3; q++) a[5 + q] = bitsf(a_num(ar, n, k + 5 + q, 0.0F)), a[8 + q] = bitsf(a_num(ar, n, k + 9 + q, 0.0F));
    a[11] = (u32)(s32)a_num(ar, n, k + 3, 4.0F);
    a[12] = a_tag(ar, n, k + 12) == ULT_ARG_BOOL ? (ar[3 + 2 * (k + 12) + 1] ? 2u : 1u) : 0u;   // (the status-end bool: 2 true, 1 false, 0 not given)
    a[13] = (u32)j2, a[14] = (u32)(j2 >> 32), a[15] = (u32)t2, a[16] = (u32)(t2 >> 32);
    a[17] = k;   // (the AFTER_IMAGE3 form: pbnd_trail_draw)
}

static void pbnd_trail_spawn(UltVfx *u, const SimEvent *ev, const World *w, u32 kind)
{
    const s32 ent = ev->entity;
    if (getenv("SM_ULTFX_LOG")) fprintf(stderr, "ultfx: tick %u ent %d trail cmd %u\n", ev->tick, ent, kind);
    const bool pup = pup_ent(w, ent);   // (the puppet: ult_vfx_puppet)
    if (ent < 0 || (!pup && (!w || ent >= w->nentities))) return;
    const Entity *e = pup ? NULL : &w->entities[ent];
    if (e && (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE)) return;
    // PB-E2-GR (claim ult.vfx.trail-per-joint): a fighter can draw several trails at once, one per first edge joint (Greninja's up and down smash
    // start one on each hand in the same frame; the game logs two after-image requests); AFTER_IMAGE_OFF fades them all. SM_PBND_ONETRAIL=1: the
    // old one-trail-per-fighter rule.
    static int one = -1;
    if (one < 0) one = getenv("SM_PBND_ONETRAIL") != NULL;
    if (kind == UC_TRAIL_OFF) {
        for (u32 i = 0; i < UV_TRAILS; i++) {
            UvTrail *t = &u->trail[i];
            if (t->on && t->ent == ent && !t->fade) t->fade = 1, t->fade_n = (u8)(ev->args[1] ? (ev->args[1] > 30 ? 30 : ev->args[1]) : 4);
        }
        { const f32 z[3] = { 0, 0, 0 }; life_line(u, ev, "trail_off", "script", "AFTER_IMAGE", 0, 0, z, z, (f32)ev->args[1]); }   // (--fx-out, PB-U-FLASH)
        return;
    }
    const UltChar *c = e ? ult_char(w, e) : NULL;
    const u64 j1 = (u64)(ev->args[4] & 0xFF) << 32 | ev->args[3], j2 = (u64)(ev->args[14] & 0xFF) << 32 | ev->args[13];
    const s16 b1 = j1 == ult_hash40("top") ? (s16)ULT_BONE_TOP : owner_bone(w, ent, c, j1);
    UvTrail *tr = NULL;
    for (u32 i = 0; i < UV_TRAILS && !tr; i++)
        if (u->trail[i].on && u->trail[i].ent == ent && (one || (u->trail[i].b1 == b1 && !u->trail[i].fade))) tr = &u->trail[i];
    for (u32 i = 0; i < UV_TRAILS && !tr; i++)
        if (!u->trail[i].on) tr = &u->trail[i];
    if (!tr) return;
    memset(tr, 0, sizeof *tr);
    tr->on = 1, tr->ent = ent;
    tr->stend = ev->args[12] != 1u, tr->status = pup ? s_pup->status : ult_cext(e)->status;
    tr->b1 = b1, tr->a3 = ev->args[17] != 0;
    tr->b2 = j2 == ult_hash40("top") ? (s16)ULT_BONE_TOP : owner_bone(w, ent, c, j2);
    for (int q = 0; q < 3; q++) tr->o1[q] = fbits(ev->args[5 + q]), tr->o2[q] = fbits(ev->args[8 + q]);
    s32 len = (s32)ev->args[11];
    tr->len = (u8)(len < 2 ? 2 : len > UV_TRAILN - 1 ? UV_TRAILN - 1 : len) + 1;   // (the ribbon spans `length` frames: length + 1 samples)
    const s32 fk = pup ? s_pup->kind : c ? c->base.kind : -1;
    const char *fname = fk >= 0 && fk < ULT_NKINDS ? kUltKindNames[fk] : NULL;
    tr->tex[0] = pbnd_trail_tex(u, fname, (u64)(ev->args[2] & 0xFF) << 32 | ev->args[1]);
    tr->tex[1] = pbnd_trail_tex(u, fname, (u64)(ev->args[16] & 0xFF) << 32 | ev->args[15]);
    if (getenv("SM_ULTFX_LOG")) fprintf(stderr, "ultfx: trail on ent %d bones %d %d len %u tex %u %u\n", ent, tr->b1, tr->b2, tr->len, tr->tex[0], tr->tex[1]);
    life_line(u, ev, "trail_on", "script", "AFTER_IMAGE", 0, j1, tr->o1, tr->o2, (f32)tr->len);   // (--fx-out: one row per trail started, its first edge joint; tools/test_ult_notes.py)
}

// One sample a world tick: the two edge points in the world; a fading ribbon only loses its oldest.
static void pbnd_trail_step(UltVfx *u, const World *w)
{
    for (u32 i = 0; i < UV_TRAILS; i++) {
        UvTrail *tr = &u->trail[i];
        if (!tr->on) continue;
        if (tr->fade) {
            if (tr->n) tr->n--;
            if (!tr->n || ++tr->fade > tr->fade_n + 1) tr->on = 0;
            continue;
        }
        // PB-U-FLASH (claim ult.vfx.trail-status-end): the game's status change ends a trail whose command's bool is true, as Brawl's
        // soEffectModuleImpl::notifyEventChangeStatus ends the trails of group bit 0 (brawl_vfx.c) and Smash 4's new motion ends its Sword_Glow; the 16
        // calls with false are the moves that swing across statuses (Chrom's and Pyra's up special, Ike's and Hero's Final Smash start). Before this a
        // swing cut short (Marth hit in his forward smash: AFTER_IMAGE_OFF never ran) left the trail on for good. It runs out as an AFTER_IMAGE_OFF(4).
        // SM_PBND_TRAILKEEP=1: the old rule.
        static int keep = -1;
        if (keep < 0) keep = getenv("SM_PBND_TRAILKEEP") != NULL;
        if (tr->stend && !keep) {
            const bool pup = pup_ent(w, tr->ent);
            const Entity *e = !pup && w && tr->ent >= 0 && tr->ent < w->nentities ? &w->entities[tr->ent] : NULL;
            const s32 st = pup ? s_pup->status : e && e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_ULTIMATE ? ult_cext(e)->status : tr->status;
            if (st != tr->status) {
                tr->fade = 1, tr->fade_n = 4;
                if (u->life && w) {   // (--fx-out: the trail's end by the status change, the old status in "size")
                    SimEvent ev;
                    memset(&ev, 0, sizeof ev);
                    ev.tick = (u32)(w->tick ? w->tick - 1 : 0), ev.entity = tr->ent;
                    const f32 z[3] = { 0, 0, 0 };
                    life_line(u, &ev, "trail_status_end", "status", "AFTER_IMAGE", 0, 0, z, z, (f32)tr->status);
                }
                if (getenv("SM_ULTFX_LOG")) fprintf(stderr, "ultfx: trail of ent %d ends with its status %d -> %d (%u samples)\n", tr->ent, tr->status, st, tr->n);
                if (tr->n) tr->n--;
                continue;
            }
        }
        Mat43 m1, m2;
        if (tr->b1 < 0 && tr->b1 != (s16)ULT_BONE_TOP) { tr->on = 0; continue; }
        if (!bone_matrix(w, tr->ent, tr->b1, &m1) || !bone_matrix(w, tr->ent, tr->b2 < 0 && tr->b2 != (s16)ULT_BONE_TOP ? tr->b1 : tr->b2, &m2)) { tr->on = 0; continue; }
        memmove(tr->s[1], tr->s[0], sizeof tr->s - sizeof tr->s[0]);
        const Vec3 p1 = mat43_apply(&m1, (Vec3){ tr->o1[0], tr->o1[1], tr->o1[2] }), p2 = mat43_apply(&m2, (Vec3){ tr->o2[0], tr->o2[1], tr->o2[2] });
        tr->s[0][0][0] = p1.x, tr->s[0][0][1] = p1.y, tr->s[0][0][2] = p1.z;
        tr->s[0][1][0] = p2.x, tr->s[0][1][1] = p2.y, tr->s[0][1][2] = p2.z;
        if (tr->n < tr->len) tr->n++;
    }
}

// Catmull-Rom through the samples (p[k] = sample k, newest first) at k + f.
static void pbnd_cr(const f32 (*s)[2][3], u32 n, u32 k, f32 f, u32 edge, f32 out[3])
{
    const u32 k0 = k ? k - 1 : 0, k2 = k + 1 < n ? k + 1 : n - 1, k3 = k + 2 < n ? k + 2 : n - 1;
    const f32 f2 = f * f, f3 = f2 * f;
    for (int a = 0; a < 3; a++) {
        const f32 p0 = s[k0][edge][a], p1 = s[k][edge][a], p2 = s[k2][edge][a], p3 = s[k3][edge][a];
        out[a] = 0.5F * (2.0F * p1 + (-p0 + p2) * f + (2.0F * p0 - 5.0F * p1 + 4.0F * p2 - p3) * f2 + (-p0 + 3.0F * p1 - 3.0F * p2 + p3) * f3);
    }
}

static void pbnd_trail_draw(UltVfx *u, const World *w, VfxDrawList *dl)
{
    (void)w;
    for (u32 i = 0; i < UV_TRAILS; i++) {
        const UvTrail *tr = &u->trail[i];
        if (!tr->on || tr->n < 2) continue;
        enum { SUB = 4 };
        const u32 segs = (tr->n - 1) * SUB;
        f32 P[(UV_TRAILN - 1) * SUB + 1][2][3];
        for (u32 j = 0; j <= segs; j++) {
            const u32 k = j / SUB < tr->n - 1 ? j / SUB : tr->n - 2;
            const f32 f = (f32)j / (f32)SUB - (f32)k;
            pbnd_cr((const f32 (*)[2][3])tr->s, tr->n, k, f, 0, P[j][0]);
            pbnd_cr((const f32 (*)[2][3])tr->s, tr->n, k, f, 1, P[j][1]);
        }
        const f32 fade = tr->fade ? 1.0F - (f32)(tr->fade - 1) / (f32)(tr->fade_n + 1) : 1.0F;
        // tex_<f>_sword1 is the ribbon (its colour, and in alpha the swoosh's shape: wide at the newest edge (u = 1) by the tip (v = 0), tapering to the
        // oldest); tex_<f>_sword2 a ramp along u (black at the oldest end), taken here as a mask on the alpha
        if (!tr->tex[0] && u->gpu.tex_create) continue;
        VfxState st = vfx_state_default();
        st.tex = tr->tex[0];
        // R4-U-ARTICLES (claim ult.vfx.trail3-blend): the 23 raw AFTER_IMAGE3_ON calls (Greninja's water sword arcs, Kirby's, Marth's, Villager's and
        // Shulk's) name TRAIL_BLEND_BLEND_SRC_ONE, not the 754 AFTER_IMAGE4 calls' TRAIL_BLEND_ALPHA, and Greninja's and Kirby's give one texture for both
        // (tex_gekkouga_sword1: blue water, its alpha the shape). Masked by itself and added, his smashes' arcs were a faint thin teal line where the game
        // draws a wide opaque blue arc (sp_gekkouga_smash 495 / 640); blended unmasked they match. SM_PBND_TRAIL3ADD=1: the old rule
        // (Marth's, Villager's and Shulk's, two textures, are not checked and keep the AFTER_IMAGE4 rule.)
        const bool a3 = tr->a3 && tr->tex[1] == tr->tex[0] && !getenv("SM_PBND_TRAIL3ADD");
        if (tr->tex[1] && !a3) st.tex2 = tr->tex[1], st.flags |= VFX_MASK;
        // PB-E3-SW (claim ult.vfx.trail-additive): the ribbon is light, added over the scene: the black parts of tex_<f>_sword1 vanish. Alpha-blended,
        // Sephiroth's (a black texture but for blue streaks at the newest edge) was an opaque black band and Cloud's carried black streaks; the game's frames
        // (sp_edge_moves_fx 416, sp_cloud_moves_fx 411) show neither. SM_PBND_TRAILALPHA=1: the old blend
        st.blend = getenv("SM_PBND_TRAILALPHA") || a3 ? VFX_BLEND_ALPHA : VFX_BLEND_ADD;
        VfxVert *v = vfx_dl_tris(dl, &st, segs * 6);
        u32 o = 0;
        for (u32 j = 0; j < segs; j++) {
            f32 ua = 1.0F - (f32)j / (f32)segs, ub = 1.0F - (f32)(j + 1) / (f32)segs;
            const f32 *q[6] = { P[j][0], P[j][1], P[j + 1][1], P[j][0], P[j + 1][1], P[j + 1][0] };
            const f32 uu[6] = { ua, ua, ub, ua, ub, ub }, vv[6] = { 1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 1.0F };
            for (int c = 0; c < 6; c++, o++) {
                memset(&v[o], 0, sizeof v[o]);
                memcpy(v[o].pos, q[c], sizeof v[o].pos);
                v[o].uv[0] = v[o].uv2[0] = uu[c], v[o].uv[1] = v[o].uv2[1] = vv[c];
                v[o].prim[0] = v[o].prim[1] = v[o].prim[2] = 255, v[o].prim[3] = u8c(fade * envf("SM_PBND_TRAILA", 1.0F));
                v[o].env[0] = v[o].env[1] = v[o].env[2] = 0, v[o].env[3] = 0;
            }
        }
    }
}
