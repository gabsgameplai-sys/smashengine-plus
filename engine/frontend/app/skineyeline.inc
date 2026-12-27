// skineyeline.inc — the skin studio's "eyeline" tab (FRONTEND §3.18 "Eyeline anchors"), included by skinstudio.cpp inside its
// anonymous namespace (it works on the studio's state S): the automatic eyeline detection over many sampled poses, the anchors
// file (data/anchors/<game>.toml, eyeline.h), the sunglasses drawn at the anchor, the tab's panel, and the headless batch
// (--eyeline-auto) and contact sheets (--eyeline-sheet). Presentation tooling only: nothing here reaches the sim or netplay.

// --- state ---------------------------------------------------------------------------------------------------------

struct EyeCand { s32 slot; f32 drift; u32 count; };   // a candidate slot: its drift (world units / the eye span) and its vertices near the eyes

struct EyeDet {
    bool ran;
    s32 eyes;                      // 0 none (the fallback), 1 one eye or a merged blob, 2 two eyes
    s32 nsamples, nvalid;          // the poses sampled, the ones that counted
    s32 slot;                      // the chosen slot
    f32 drift;                     // its drift / the eye span
    V3 C, fwd, up;                 // the reference sample's frame, in world
    f32 width_w;                   // the eye span in world
    V3 bmin, bmax;                 // the first sample's world bounds
    std::vector<EyeCand> cand;     // best drift first
    std::vector<Mat43> pal;        // the reference sample's palette
    std::vector<Mat43> pal0;       // the wait pose's, frame 0 (a world placement is measured there; the reference can be another pose)
    std::vector<u32> eye_v;        // the eyes' vertices (indices into the model), the reference sample
    V3 st_c3, st_n, st_g;          // (stats) the reference sample's head-to-eyes, normal and the root's facing guess
    EyeAnchor a;                   // the anchor found
};

struct EyeSheetTile { char name[40], l2[56]; int status; };

// --eye-xfer SRC:DST: one fighter's glasses in the source game, as drawn at the bind pose (world space), with its alignment joint.
struct EyeXferSrc {
    bool ok;
    Mat43 G;                       // the glasses' world matrix at the bind pose (eye_world_matrix: the tweaks applied)
    char joint[32];                // the alignment joint's name ("" none: the model's origin and height)
    V3 jp;                         // its world position at the bind pose
    f32 height;                    // the shown vertices' height at the bind pose (max y - min y)
    f32 gap;                       // the face's front-most point in front of the glasses' centre, in eye spans
    s32 eyes;
};

struct EyeBatch {
    bool on, detect, sheet;
    bool xfer;                     // --eye-xfer: games[0] the source, games[1] the destination (eye_xfer_process)
    std::vector<std::pair<std::string, EyeXferSrc>> xsrc;
    EyeFile *xout;
    s32 n_xfer;
    std::vector<const StudioBackend *> games;
    size_t gi;
    bool game_started;
    std::vector<s32> order;        // the fighters (indices into S.names)
    size_t fi;
    s32 ci;
    enum { B_GAME, B_ISSUE, B_WAIT } st;
    s32 err0;
    char want_fighter[32];
    s32 want_slot;
    u32 nv0;
    V3 base_C;                     // costume 0's detection (not its anchor) and its eye span: a variant detected away from it is dropped
    f32 base_w;
    bool base_ok;
    EyeFile *file;
    char path[700];
    // the game's results
    s32 n_fighters, n_found, n_fallback, n_none, n_variants, n_kept, n_failed, n_world;
    std::vector<std::string> high, nones, fallbacks;
    f64 t_game;
};

struct EyeSheet {
    MeshTarget *t;
    u32 W, H;
    std::vector<EyeSheetTile> tiles;
    s32 page;
    std::vector<std::string> files;
    std::vector<MeshImage *> imgs;      // the pages for the tab's panel
    std::vector<u32> img_w, img_h;
    s32 show;
    char name[48];                      // the files' stem
};

struct EyeUi {
    EyeFile *file;
    char file_game[16];
    bool loaded;                        // the current model's anchor is set up
    EyeDet det;
    EyeAnchor cur;                      // the anchor drawn (a copy; save writes it)
    bool cur_set, cost_override, dirty;
    bool show_glasses, show_points, follow_head;
    char msg[256];
    EyeBatch batch;
    EyeSheet sheet;
    MeshGpu *glasses;
    bool pending_cam;                   // the face-aligned view, once the anchor is known
};

EyeUi EU;

const u32 kSheetCols = 6, kSheetRows = 4, kTileW = 320, kTileH = 360, kBand = 34, kInset = 128;

// --- files ---------------------------------------------------------------------------------------------------------

const char *eye_dir()
{
    static char d[700];
    if (S.args.eyeline_dir && S.args.eyeline_dir[0]) {
        snprintf(d, sizeof d, "%s", S.args.eyeline_dir);
        return d;
    }
    snprintf(d, sizeof d, "%s", sk_skins_dir());
    size_t n = strlen(d);
    while (n && d[n - 1] == '/') d[--n] = 0;
    char *sl = strrchr(d, '/');
    if (sl) snprintf(sl + 1, sizeof d - (size_t)(sl + 1 - d), "anchors");
    else snprintf(d, sizeof d, "anchors");
    return d;
}

void eye_open_file()
{
    if (EU.file && !strcmp(EU.file_game, S.be->game)) return;
    eyefile_free(EU.file);
    char p[760];
    snprintf(p, sizeof p, "%s/%s.toml", eye_dir(), S.be->game);
    EU.file = eyefile_load(p);
    snprintf(EU.file_game, sizeof EU.file_game, "%s", S.be->game);
}

void eye_file_path(char *p, size_t n, const char *game)
{
    snprintf(p, n, "%s/%s.toml", eye_dir(), game);
}

bool eye_save_file(const EyeFile *f, const char *game)
{
    mkdir(eye_dir(), 0755);
    char p[760];
    eye_file_path(p, sizeof p, game);
    return eyefile_save(f, p);
}

void eye_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

// --- one sampled pose ------------------------------------------------------------------------------------------------

u8 eye_class[256];   // a label id: 2 an eye proper (sclera, iris, pupil, gloss), 1 lash or lid, 0 not an eye

void eye_class_init()
{
    for (int id = 1; id < 256; id++) {
        const char *n = sk_label_name(S.tax, (u8)id);
        eye_class[id] = 0;
        if (!n || strncmp(n, "eye.", 4)) continue;
        eye_class[id] = (!strcmp(n, "eye.lash") || !strcmp(n, "eye.lid")) ? 1 : 2;
    }
}

// The label under triangle (draw dn, first vertex i)'s centre (the picker's rule: an overlay layer where it shows, else the lowest).
u8 eye_tri_label(u32 dn, u32 i)
{
    const RmModel *rm = S.m.rm;
    const RmDraw *d = &rm->d[dn];
    s32 fk = S.flat2map[dn];
    if (fk >= 0) {
        const SkCellTex &c = S.cells.t[fk];
        u32 ci = SK_CELL(1, 0);
        return ci < c.ncells ? c.eff[ci] : 0;
    }
    s32 k = -1, slot = 0;
    f32 U = 0, V = 0;
    for (int pass = 0; pass < 2 && k < 0; pass++)
        for (int m = RM_MAPS - 1; m >= 0; m--) {
            s32 tex, mk = layer_map(dn, m, &tex);
            if (mk < 0 || (pass == 0 && !S.tex_alpha[tex])) continue;
            f32 u = 0, v = 0;
            for (int j = 0; j < 3; j++) {
                f32 a, b;
                vert_uv(d, &rm->v[d->first + i + (u32)j], m, &a, &b);
                u += a / 3.0F, v += b / 3.0F;
            }
            u -= floorf(u), v -= floorf(v);
            if (pass == 0) {
                const RmTexture *tx = &rm->t[tex];
                u32 px = (u32)(u * tx->w), py = (u32)(v * tx->h);
                if (!tx->rgba || px >= tx->w || py >= tx->h || tx->rgba[((size_t)py * tx->w + px) * 4 + 3] < 128) continue;
            }
            if (pass == 1 && k >= 0 && m > slot) continue;
            k = mk, slot = m, U = u, V = v;
            if (pass == 0) break;
        }
    if (k < 0) return 0;
    const SkTexMap *mp = &S.m.labels->tex[k];
    u32 x = (u32)(U * mp->w), y = (u32)(V * mp->h);
    if (x >= mp->w) x = mp->w - 1;
    if (y >= mp->h) y = mp->h - 1;
    u16 is;
    u8 cl;
    if (!sk_cell_at(S.m.labels, (u32)k, x, y, &is, &cl)) return 0;
    const SkCellTex &c = S.cells.t[k];
    u32 ci = SK_CELL(is, cl);
    return ci < c.ncells ? c.eff[ci] : 0;
}

struct EyeSample {
    bool ok;                       // the pose drew something
    bool eyes;                     // eye vertices found
    s32 neyes;                     // 2 when the cloud splits into two eyes, else 1 (0 when none)
    V3 C;                          // the eyes' centroid (the midpoint of the two when split)
    V3 E1, E2;
    f32 span;                      // the eye span (distance between the two, or the fallback)
    V3 nrm;                        // the mean eye normal (world)
    bool nrm_ok;
    V3 head, hmin, hmax;           // the head's reference: the top slab's centroid, the shown vertices' bounds
    f32 hext;                      // the slab's horizontal extent
    V3 hfwd;                       // forward from the head to the eyes (flattened)
    V3 c3, nflat;                  // (stats) the head-to-eyes direction, the flattened mean normal
    std::vector<u32> vi;           // the eye vertices
    std::vector<V3> pts, nrms;
};

// Pose at (motion, frame), the importer's data warmed under its lock; the skinned vertices of the shown parts in S.skinned.
bool eye_pose(s32 motion, f32 frame)
{
    S.motion = motion, S.frame = frame;
    if (!S.have) return false;
    if (motion >= 0 && !S.be->motion_ready(&S.m, motion)) {
        importer_lock(S.env.imp, S.be->lock_domain);
        S.be->motion_warm(&S.m, motion);
        importer_unlock(S.env.imp, S.be->lock_domain);
    }
    bool ok = pose_now() && s_nparts;
    S.sk_motion = -2;
    if (ok) skin_now();
    return ok;
}

V3 eye_rot(const Mat43 *m, f32 x, f32 y, f32 z)
{
    return v3(x * m->m[0][0] + y * m->m[1][0] + z * m->m[2][0], x * m->m[0][1] + y * m->m[1][1] + z * m->m[2][1],
              x * m->m[0][2] + y * m->m[1][2] + z * m->m[2][2]);
}

V3 flat_up(V3 v) { return v3(v.x, 0, v.z); }

// The way the fighter faces in the pose made: its root slot's axis nearest world +z, flattened (the studio stands every fighter
// turned toward +z, and the root's frame carries the model's own facing, whichever axis of it that is).
V3 eye_face_guess()
{
    V3 best = v3(0, 0, 1);
    if (!s_npal) return best;
    f32 bd = -2.0F;
    for (int k = 0; k < 3; k++) {
        V3 a = flat_up(v3(s_pal[0].m[k][0], s_pal[0].m[k][1], s_pal[0].m[k][2]));
        f32 l = sqrtf(dot(a, a));
        if (l < 1e-6F) continue;
        a = mul(a, 1.0F / l);
        if (a.z > bd) bd = a.z, best = a;
        if (-a.z > bd) bd = -a.z, best = mul(a, -1.0F);
    }
    return best;
}

// Smash 4: every model's bind pose faces +z and its palette is world x inverse bind, so a slot's space is the bind pose's model space
// and the face's front is the bind's +z carried by the head. The wait poses turn the head (the body faces its way, the head looks
// off it by up to ~60 degrees), so neither the root's axes nor the eyes' normals say where the face looks there: the slot most of
// the shown vertices within `rad` of `near` use (at the pose made) gives the front and the up, so the anchor's frame is the bind's
// (glasses level and square to the face at the bind pose). False for the other games (their own guesses stand).
bool eye_bind_front(V3 near, f32 rad, V3 *fwd, V3 *up)
{
    if (strcmp(S.be->game, "sm4sh") || !s_npal) return false;
    std::vector<u32> count(s_npal, 0);
    for (u32 pi = 0; pi < s_nparts; pi++) {
        const RmPart *pt = &S.m.rm->p[s_parts[pi]];
        for (u32 di = 0; di < pt->ndraws; di++) {
            const u32 dn = pt->first_draw + di;
            if (dn >= S.m.rm->nd || !draw_used(&S.m, dn)) continue;
            const RmDraw *d = &S.m.rm->d[dn];
            for (u32 i = 0; i < d->count; i++) {
                const f32 *q = S.skinned + (size_t)(d->first + i) * 3;
                const V3 dd = sub(v3(q[0], q[1], q[2]), near);
                const u16 b = S.m.rm->v[d->first + i].bone;
                if (dot(dd, dd) <= rad * rad && b < s_npal) count[b]++;
            }
        }
    }
    u32 best = 0, bn = 0;
    for (u32 b = 0; b < s_npal; b++)
        if (count[b] > bn) bn = count[b], best = b;
    if (!bn) return false;
    const V3 f = eye_rot(&s_pal[best], 0, 0, 1), u = eye_rot(&s_pal[best], 0, 1, 0);
    if (dot(f, f) < 1e-8F || dot(u, u) < 1e-8F) return false;
    *fwd = norm(f), *up = norm(u);
    return true;
}

// The eyes and the head's reference in the pose just made (eye_pose).
void eye_sample(EyeSample &r, bool keep_pts)
{
    r = EyeSample();
    const RmModel *rm = S.m.rm;
    r.ok = true;
    static std::vector<u32> stamp;
    static u32 gen;
    if (stamp.size() < rm->nv) stamp.assign(rm->nv, 0), gen = 0;
    gen++;
    V3 mn = v3(1e30F, 1e30F, 1e30F), mx = v3(-1e30F, -1e30F, -1e30F);
    struct EV { u32 vi; V3 p, n; u8 cls; };
    std::vector<EV> ev;
    bool strong = false;
    for (u32 pi = 0; pi < s_nparts; pi++) {
        const RmPart *pt = &rm->p[s_parts[pi]];
        for (u32 di = 0; di < pt->ndraws; di++) {
            u32 dn = pt->first_draw + di;
            if (dn >= rm->nd || !draw_used(&S.m, dn)) continue;
            const RmDraw *d = &rm->d[dn];
            for (u32 i = 0; i < d->count; i++) {
                const f32 *q = S.skinned + (size_t)(d->first + i) * 3;
                mn = v3(fminf(mn.x, q[0]), fminf(mn.y, q[1]), fminf(mn.z, q[2]));
                mx = v3(fmaxf(mx.x, q[0]), fmaxf(mx.y, q[1]), fmaxf(mx.z, q[2]));
            }
            bool any = S.flat2map[dn] >= 0;
            for (int k = 0; k < RM_MAPS && !any; k++) any = layer_map(dn, k, NULL) >= 0;
            if (!any || !S.m.labels) continue;
            for (u32 i = 0; i + 2 < d->count; i += 3) {
                u8 lab = eye_tri_label(dn, i);
                u8 cls = eye_class[lab];
                if (!cls) continue;
                for (u32 j = 0; j < 3; j++) {
                    u32 vi = d->first + i + j;
                    if (stamp[vi] == gen) continue;
                    stamp[vi] = gen;
                    const RmVertex *vx = &rm->v[vi];
                    const Mat43 *m = vx->bone < s_npal ? &s_pal[vx->bone] : &s_pal[0];
                    const f32 *q = S.skinned + (size_t)vi * 3;
                    V3 n;
                    if (d->flags & RM_LIT) n = eye_rot(m, (f32)(s8)vx->color[0] / 127.0F, (f32)(s8)vx->color[1] / 127.0F, (f32)(s8)vx->color[2] / 127.0F);
                    else n = eye_rot(m, (f32)vx->nrm[0] / 127.0F, (f32)vx->nrm[1] / 127.0F, (f32)vx->nrm[2] / 127.0F);
                    ev.push_back(EV{ vi, v3(q[0], q[1], q[2]), norm(n), cls });
                    strong |= cls == 2;
                }
            }
        }
    }
    if (mn.x > mx.x) {
        r.ok = false;
        return;
    }
    r.hmin = mn, r.hmax = mx;
    // the head's reference: the top slab of the shown vertices
    {
        f32 y0 = mx.y - 0.16F * (mx.y - mn.y);
        V3 sum = v3(0, 0, 0), lo = v3(1e30F, 1e30F, 1e30F), hi = v3(-1e30F, -1e30F, -1e30F);
        u32 n = 0;
        for (u32 pi = 0; pi < s_nparts; pi++) {
            const RmPart *pt = &rm->p[s_parts[pi]];
            for (u32 di = 0; di < pt->ndraws; di++) {
                u32 dn = pt->first_draw + di;
                if (dn >= rm->nd || !draw_used(&S.m, dn)) continue;
                const RmDraw *d = &rm->d[dn];
                for (u32 i = 0; i < d->count; i++) {
                    const f32 *q = S.skinned + (size_t)(d->first + i) * 3;
                    if (q[1] < y0) continue;
                    sum = add(sum, v3(q[0], q[1], q[2])), n++;
                    lo = v3(fminf(lo.x, q[0]), fminf(lo.y, q[1]), fminf(lo.z, q[2]));
                    hi = v3(fmaxf(hi.x, q[0]), fmaxf(hi.y, q[1]), fmaxf(hi.z, q[2]));
                }
            }
        }
        r.head = n ? mul(sum, 1.0F / (f32)n) : mul(add(mn, mx), 0.5F);
        r.hext = n ? fmaxf(hi.x - lo.x, hi.z - lo.z) : 0.1F * (mx.y - mn.y);
    }
    // the eyes: the proper ones when any, else lashes and lids
    std::vector<const EV *> use;
    for (const EV &e : ev)
        if (!strong || e.cls == 2) use.push_back(&e);
    if (use.size() < 3) return;
    r.eyes = true;
    V3 sum = v3(0, 0, 0), nsum = v3(0, 0, 0);
    for (const EV *e : use) sum = add(sum, e->p), nsum = add(nsum, e->n);
    const f32 inv = 1.0F / (f32)use.size();
    V3 C = mul(sum, inv);
    r.nrm = mul(nsum, inv);
    r.nrm_ok = sqrtf(dot(r.nrm, r.nrm)) >= 0.35F;
    // two eyes: the horizontal principal axis, 2-means along it, and a gap between the clusters
    f32 cxx = 0, czz = 0, cxz = 0;
    for (const EV *e : use) {
        f32 dx = e->p.x - C.x, dz = e->p.z - C.z;
        cxx += dx * dx, czz += dz * dz, cxz += dx * dz;
    }
    f32 th = 0.5F * atan2f(2.0F * cxz, cxx - czz);
    f32 ax = cosf(th), az = sinf(th);
    std::vector<f32> s(use.size());
    f32 smin = 1e30F, smax = -1e30F;
    for (size_t i = 0; i < use.size(); i++) {
        s[i] = (use[i]->p.x - C.x) * ax + (use[i]->p.z - C.z) * az;
        smin = fminf(smin, s[i]), smax = fmaxf(smax, s[i]);
    }
    f32 c1 = smin, c2 = smax;
    for (int it = 0; it < 8; it++) {
        f64 a1 = 0, a2 = 0;
        u32 n1 = 0, n2 = 0;
        for (f32 v : s) {
            if (fabsf(v - c1) <= fabsf(v - c2)) a1 += v, n1++;
            else a2 += v, n2++;
        }
        if (n1) c1 = (f32)(a1 / n1);
        if (n2) c2 = (f32)(a2 / n2);
    }
    V3 s1 = v3(0, 0, 0), s2 = v3(0, 0, 0);
    u32 n1 = 0, n2 = 0;
    f32 hi1 = -1e30F, lo2 = 1e30F;
    for (size_t i = 0; i < use.size(); i++) {
        if (fabsf(s[i] - c1) <= fabsf(s[i] - c2)) s1 = add(s1, use[i]->p), n1++, hi1 = fmaxf(hi1, s[i]);
        else s2 = add(s2, use[i]->p), n2++, lo2 = fminf(lo2, s[i]);
    }
    // two eyes: a gap between the clusters, or (eyes that touch) a blob much wider than tall
    f32 ymin = 1e30F, ymax = -1e30F;
    for (const EV *e : use) ymin = fminf(ymin, e->p.y), ymax = fmaxf(ymax, e->p.y);
    bool two = n1 >= 3 && n2 >= 3 && c2 - c1 > 1e-6F && ((lo2 - hi1) > 0.25F * (c2 - c1) || (smax - smin) > 1.6F * (ymax - ymin));
    if (two && r.hext > 0) {   // (a split whose span is no size for a face's eyes is one eye in two pieces)
        V3 d = sub(mul(s2, 1.0F / (f32)n2), mul(s1, 1.0F / (f32)n1));
        f32 sp = sqrtf(dot(d, d));
        if (sp < 0.18F * r.hext || sp > 0.75F * r.hext) two = false;
    }
    if (two) {
        r.E1 = mul(s1, 1.0F / (f32)n1), r.E2 = mul(s2, 1.0F / (f32)n2);
        r.C = mul(add(r.E1, r.E2), 0.5F);
        r.span = sqrtf(dot(sub(r.E2, r.E1), sub(r.E2, r.E1)));
        r.neyes = 2;
    } else {
        r.C = C;
        r.neyes = 1;
        f32 ext = smax - smin;   // a merged blob spans both eyes, a lone eye a part of the face
        r.span = r.hext > 0 && ext > 0.5F * r.hext ? ext * 0.75F : ext * 2.5F;
        if (r.hext > 0) r.span = fminf(fmaxf(r.span, 0.22F * r.hext), 0.6F * r.hext);
        if (r.span < 1e-4F) r.span = 0.3F * r.hext;
    }
    // eyes at the very top of the model are a cap's or a hair's mislabelled texels, not eyes
    if (r.C.y > mx.y - 0.04F * (mx.y - mn.y)) {
        r.eyes = false, r.neyes = 0;
        return;
    }
    // forward: the eyes' own span's perpendicular (two eyes), else the mean normal or the head-to-eyes direction
    V3 up = v3(0, 1, 0);
    V3 hc = r.C;
    {   // the head's centre: the shown vertices near the eyes
        V3 hs = v3(0, 0, 0);
        u32 hn = 0;
        f32 rad = 3.0F * fmaxf(r.span, 1e-4F);
        for (u32 pi = 0; pi < s_nparts; pi++) {
            const RmPart *pt = &rm->p[s_parts[pi]];
            for (u32 di = 0; di < pt->ndraws; di++) {
                u32 dn = pt->first_draw + di;
                if (dn >= rm->nd || !draw_used(&S.m, dn)) continue;
                const RmDraw *d = &rm->d[dn];
                for (u32 i = 0; i < d->count; i += 3) {
                    const f32 *q = S.skinned + (size_t)(d->first + i) * 3;
                    V3 p = v3(q[0], q[1], q[2]);
                    V3 dd = sub(p, r.C);
                    if (dot(dd, dd) < rad * rad) hs = add(hs, p), hn++;
                }
            }
        }
        if (hn) hc = mul(hs, 1.0F / (f32)hn);
    }
    V3 hdir = flat_up(sub(r.C, hc));
    V3 c3 = dot(hdir, hdir) > 1e-10F ? norm(hdir) : v3(1, 0, 0);
    V3 fwd = c3;
    if (r.nrm_ok) {
        V3 f1 = flat_up(r.nrm);
        if (dot(f1, f1) > 0.09F) {
            f1 = norm(f1);
            if (dot(f1, c3) > -0.2F) fwd = f1;
        }
    }
    if (r.neyes == 2) {
        V3 a3 = flat_up(sub(r.E2, r.E1));
        if (dot(a3, a3) > 1e-10F) {
            V3 c2v = norm(cross(a3, up));
            fwd = dot(c2v, fwd) >= 0 ? c2v : mul(c2v, -1.0F);
        }
    }
    // without a normal, a head-to-eyes direction against the root's facing is the back of the head's (a cap's, a hair's rim)
    const V3 g = eye_face_guess();
    if (!r.nrm_ok && dot(fwd, g) < -0.5F) fwd = r.neyes == 2 ? mul(fwd, -1.0F) : g;
    // one eye or a merged blob: the face's midline beside it (a mean shift of the lateral coordinate of the head's vertices at eye
    // height). A blob the midline runs through is both eyes merged; a lone eye is half the span from the midline, and the
    // glasses centre on the midline, not on the eye.
    if (r.neyes == 1 && r.hext > 0) {
        const V3 right = norm(cross(up, fwd));
        f32 lo = 1e30F, hi = -1e30F;
        for (const EV *e : use) {
            f32 l = dot(sub(e->p, C), right);
            lo = fminf(lo, l), hi = fmaxf(hi, l);
        }
        f32 m = 0;
        const f32 hw = 0.4F * r.hext;
        for (int it = 0; it < 12; it++) {
            f64 sm = 0;
            u32 n = 0;
            for (u32 pi = 0; pi < s_nparts; pi++) {
                const RmPart *pt = &rm->p[s_parts[pi]];
                for (u32 di = 0; di < pt->ndraws; di++) {
                    u32 dn = pt->first_draw + di;
                    if (dn >= rm->nd || !draw_used(&S.m, dn)) continue;
                    const RmDraw *d = &rm->d[dn];
                    for (u32 i = 0; i < d->count; i++) {
                        const f32 *q = S.skinned + (size_t)(d->first + i) * 3;
                        V3 dd = sub(v3(q[0], q[1], q[2]), C);
                        if (fabsf(dd.y) > 0.25F * r.hext || fabsf(dot(dd, fwd)) > 0.6F * r.hext) continue;
                        f32 l = dot(dd, right);
                        if (fabsf(l - m) > hw) continue;
                        sm += l, n++;
                    }
                }
            }
            if (!n) break;
            m = (f32)(sm / n);
        }
        // (the spans the tuning agents settled on: about 1.2 of a merged blob's width, and 0.2-0.38 of the head slab's extent)
        const f32 margin = 0.1F * (hi - lo);
        if (m < lo - margin || m > hi + margin) {   // a lone eye
            r.span = 2.0F * fabsf(m);
            r.C = add(C, mul(right, m));
        } else {
            r.span = 1.2F * (hi - lo);
        }
        r.span = fminf(fmaxf(r.span, 0.2F * r.hext), 0.38F * r.hext);
    }
    r.hfwd = fwd;
    r.c3 = c3, r.nflat = r.nrm_ok ? flat_up(r.nrm) : v3(0, 0, 0);
    if (keep_pts)
        for (const EV *e : use) r.vi.push_back(e->vi), r.pts.push_back(e->p), r.nrms.push_back(e->n);
}

// --- the detection -----------------------------------------------------------------------------------------------------

V3 pal_apply(const Mat43 &m, V3 p)
{
    Vec3 q = mat43_apply(&m, Vec3{ p.x, p.y, p.z });
    return v3(q.x, q.y, q.z);
}

// The anchor for slot `slot` from a world frame (position C, forward, up, eye span) at a palette (the reference sample's, or the
// wait pose's for a world placement).
bool eye_anchor_from_world(const std::vector<Mat43> &pal, s32 slot, V3 C, V3 fwd, V3 up, f32 width_w, EyeAnchor *a)
{
    if (slot < 0 || (size_t)slot >= pal.size()) return false;
    Mat43 inv;
    if (!mat43_invert(&inv, &pal[(size_t)slot])) return false;
    V3 p = pal_apply(inv, C);
    V3 f = norm(eye_rot(&inv, fwd.x, fwd.y, fwd.z));
    V3 u = eye_rot(&inv, up.x, up.y, up.z);
    u = norm(sub(u, mul(f, dot(u, f))));
    V3 right = norm(cross(up, fwd));
    V3 rs = eye_rot(&inv, right.x * width_w, right.y * width_w, right.z * width_w);
    a->slot = slot;
    a->pos[0] = p.x, a->pos[1] = p.y, a->pos[2] = p.z;
    a->fwd[0] = f.x, a->fwd[1] = f.y, a->fwd[2] = f.z;
    a->up[0] = u.x, a->up[1] = u.y, a->up[2] = u.z;
    a->width = sqrtf(dot(rs, rs));
    return true;
}

void eye_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void eye_log(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    SDL_Log("eyeline: %s", buf);
}

// Sample many poses and choose the anchor slot with the least drift. Leaves the studio's motion and frame as it found them.
void eye_detect(EyeDet &D, bool log_it)
{
    D = EyeDet();
    eye_anchor_clear(&D.a);
    if (!S.have || !S.tax) return;
    eye_class_init();
    const s32 keep_motion = S.motion;
    const f32 keep_frame = S.frame;
    struct Smp { s32 motion; f32 frame; };
    std::vector<Smp> list;
    const s32 wait = S.m.wait_motion;
    f32 wlen = 0;
    if (wait >= 0) {
        if (eye_pose(wait, 0)) D.pal0.assign(s_pal, s_pal + s_npal);   // (warms it)
        wlen = S.mlen;
    }
    const f32 wl = wlen > 1.0F ? wlen : 1.0F;
    for (int k = 0; k < 8; k++) list.push_back(Smp{ wait, wl * (f32)k / 8.0F });
    for (int k = 1; k <= 3 && S.m.nmotions > 4; k++) {
        s32 mi = S.m.nmotions * k / 4;
        if (mi == wait || mi >= S.m.nmotions) continue;
        eye_pose(mi, 0);
        f32 len = S.mlen > 1.0F ? S.mlen : 1.0F;
        for (int j = 0; j < 3; j++) list.push_back(Smp{ mi, len * (0.1F + 0.4F * (f32)j) });
    }
    D.nsamples = (s32)list.size();
    // the reference: the first pose with eyes (else the first that drew: the fallback)
    EyeSample ref, cur;
    bool have_ref = false, eye_mode = false;
    size_t ref_idx = list.size();
    for (size_t si = 0; si < list.size() && ref_idx == list.size(); si++)
        if (eye_pose(list[si].motion, list[si].frame)) {
            eye_sample(cur, false);
            if (cur.ok && cur.eyes) ref_idx = si;
        }
    if (ref_idx == list.size())
        for (size_t si = 0; si < list.size() && ref_idx == list.size(); si++)
            if (eye_pose(list[si].motion, list[si].frame)) {
                eye_sample(cur, false);
                if (cur.ok) ref_idx = si;
            }
    std::vector<s32> cand_slot;
    std::vector<V3> pS;              // each candidate's point in its slot's space
    std::vector<f64> err;
    std::vector<s32> errn;
    V3 Rref = v3(0, 0, 0);
    bool first = true;
    for (size_t si = ref_idx; si < list.size(); si++) {
        if (!eye_pose(list[si].motion, list[si].frame)) continue;
        eye_sample(cur, !have_ref);
        if (!cur.ok) continue;
        if (first) D.bmin = cur.hmin, D.bmax = cur.hmax, first = false;
        if (!have_ref) {
            ref = cur;
            eye_mode = cur.eyes;
            have_ref = true;
            D.pal.assign(s_pal, s_pal + s_npal);
            D.st_c3 = ref.c3, D.st_n = ref.nflat, D.st_g = eye_face_guess();
            // the frame
            V3 C, fwd = ref.hfwd, up = v3(0, 1, 0);
            f32 width;
            if (eye_mode) {
                C = ref.C, width = ref.span;
                D.eyes = ref.neyes;
                D.eye_v = ref.vi;
                eye_bind_front(C, fmaxf(width, 0.1F), &fwd, &up);   // (Smash 4: the bind's front, not the eyes' normals)
            } else {
                // no eyes: the head's top slab; forward guessed from the root's facing (eye_face_guess), the front surface where the eyes would be
                width = 0.38F * ref.hext;
                fwd = eye_face_guess();
                eye_bind_front(ref.head, fmaxf(0.25F * ref.hext, 0.1F), &fwd, &up);   // (Smash 4: the head's bind front)
                f32 front = 0;
                f32 y0 = ref.hmax.y - 0.16F * (ref.hmax.y - ref.hmin.y);
                for (u32 pi = 0; pi < s_nparts; pi++) {
                    const RmPart *pt = &S.m.rm->p[s_parts[pi]];
                    for (u32 di = 0; di < pt->ndraws; di++) {
                        u32 dn = pt->first_draw + di;
                        if (dn >= S.m.rm->nd || !draw_used(&S.m, dn)) continue;
                        const RmDraw *d = &S.m.rm->d[dn];
                        for (u32 i = 0; i < d->count; i++) {
                            const f32 *q = S.skinned + (size_t)(d->first + i) * 3;
                            if (q[1] < y0) continue;
                            front = fmaxf(front, dot(sub(v3(q[0], q[1], q[2]), ref.head), fwd));
                        }
                    }
                }
                C = add(ref.head, mul(fwd, front * 0.9F));
                C.y -= width;   // (the tuned anchors sit a median 1.08 eye spans below the slab's centroid: the slab is the hair, the cap)
                D.eyes = 0;
            }
            if (width < 1e-4F) width = 0.1F;
            D.C = C, D.fwd = fwd, D.up = up, D.width_w = width;
            Rref = eye_mode ? C : ref.head;
            // the candidates: every slot used by a shown vertex within 1.5 eye spans of the reference
            std::vector<u32> count(s_npal, 0);
            const f32 rad = 1.5F * width;
            for (u32 pi = 0; pi < s_nparts; pi++) {
                const RmPart *pt = &S.m.rm->p[s_parts[pi]];
                for (u32 di = 0; di < pt->ndraws; di++) {
                    u32 dn = pt->first_draw + di;
                    if (dn >= S.m.rm->nd || !draw_used(&S.m, dn)) continue;
                    const RmDraw *d = &S.m.rm->d[dn];
                    for (u32 i = 0; i < d->count; i++) {
                        const f32 *q = S.skinned + (size_t)(d->first + i) * 3;
                        V3 dd = sub(v3(q[0], q[1], q[2]), C);
                        if (dot(dd, dd) > rad * rad) continue;
                        u16 b = S.m.rm->v[d->first + i].bone;
                        if (b < s_npal) count[b]++;
                    }
                }
            }
            if (eye_mode) {   // the glasses stand in front of the face: the brows and cheeks beside the eyes (not the nose) set how far
                V3 right = norm(cross(up, fwd));
                std::vector<f32> fzs;
                for (u32 pi = 0; pi < s_nparts; pi++) {
                    const RmPart *pt = &S.m.rm->p[s_parts[pi]];
                    for (u32 di = 0; di < pt->ndraws; di++) {
                        u32 dn = pt->first_draw + di;
                        if (dn >= S.m.rm->nd || !draw_used(&S.m, dn)) continue;
                        const RmDraw *d = &S.m.rm->d[dn];
                        for (u32 i = 0; i < d->count; i++) {
                            const f32 *q = S.skinned + (size_t)(d->first + i) * 3;
                            V3 dd = sub(v3(q[0], q[1], q[2]), C);
                            f32 lat = fabsf(dot(dd, right)), ver = fabsf(dot(dd, up)), fz = dot(dd, fwd);
                            if (lat < 0.2F * width || lat > 0.8F * width || ver > 0.35F * width || fz < -0.5F * width) continue;
                            fzs.push_back(fz);
                        }
                    }
                }
                f32 lift = 0;
                if (!fzs.empty()) {   // (the 60th percentile: the surface around the eyes, not a brow's or a cheek's tip)
                    size_t k = fzs.size() * 6 / 10;
                    std::nth_element(fzs.begin(), fzs.begin() + (long)k, fzs.end());
                    lift = fmaxf(fzs[k], 0.0F);
                }
                C = add(C, mul(fwd, lift + 0.03F * width));
                D.C = C;
            }
            std::vector<s32> slots;
            for (u32 b = 0; b < s_npal; b++)
                if (count[b]) slots.push_back((s32)b);
            std::sort(slots.begin(), slots.end(), [&](s32 a, s32 b) { return count[(size_t)a] > count[(size_t)b]; });
            if (slots.size() > 400) slots.resize(400);
            for (s32 sl : slots) {
                Mat43 inv;
                if (!mat43_invert(&inv, &D.pal[(size_t)sl])) continue;
                cand_slot.push_back(sl);
                pS.push_back(pal_apply(inv, Rref));
                D.cand.push_back(EyeCand{ sl, 0, count[(size_t)sl] });
            }
            err.assign(cand_slot.size(), 0.0);
            errn.assign(cand_slot.size(), 0);
            D.nvalid = 1;
            continue;
        }
        // a later pose: each candidate's tracked point against the reference point found there
        bool usable = eye_mode ? (cur.eyes && cur.neyes == ref.neyes) : true;
        if (!usable) continue;
        V3 R = eye_mode ? cur.C : cur.head;
        if (getenv("EYE_DEBUG")) eye_log("  sample %d motion %d frame %.1f: R (%.3f %.3f %.3f) eyes %d", (int)si, (int)list[si].motion, (double)list[si].frame, (double)R.x, (double)R.y, (double)R.z, (int)cur.neyes);
        D.nvalid++;
        for (size_t c = 0; c < cand_slot.size(); c++) {
            V3 w = pal_apply(s_pal[cand_slot[c]], pS[c]);
            V3 dd = sub(w, R);
            err[c] += sqrtf(dot(dd, dd)), errn[c]++;
        }
    }
    if (!have_ref) {
        S.motion = keep_motion, S.frame = keep_frame, S.sk_motion = -2;
        return;
    }
    for (size_t c = 0; c < cand_slot.size(); c++) D.cand[c].drift = errn[c] ? (f32)(err[c] / errn[c]) / D.width_w : 0.0F;
    std::stable_sort(D.cand.begin(), D.cand.end(), [](const EyeCand &a, const EyeCand &b) { return a.drift < b.drift; });
    if (!D.cand.empty()) {
        // the minimum drift; within a hair of it, the slot with more head vertices (the skull over a lid or a brow)
        const f32 tol = 0.004F;
        size_t best = 0;
        for (size_t c = 0; c < D.cand.size() && D.cand[c].drift <= D.cand[0].drift + tol; c++)
            if (D.cand[c].count > D.cand[best].count) best = c;
        std::swap(D.cand[0], D.cand[best]);
        std::stable_sort(D.cand.begin() + 1, D.cand.end(), [](const EyeCand &a, const EyeCand &b) { return a.drift < b.drift; });
        D.slot = D.cand[0].slot, D.drift = D.cand[0].drift;
        EyeAnchor a;
        eye_anchor_clear(&a);
        if (eye_anchor_from_world(D.pal, D.slot, D.C, D.fwd, D.up, D.width_w, &a)) {
            a.set = true, a.drift = D.drift, a.eyes = D.eyes;
            snprintf(a.how, sizeof a.how, "%s", D.eyes ? "auto" : "none");
            D.a = a;
        }
    }
    D.ran = true;
    if (log_it) {
        eye_log("%s %s: %d eye%s, %d of %d poses counted, world bounds (%.1f %.1f %.1f)-(%.1f %.1f %.1f), eye span %.3f at (%.2f %.2f %.2f)", S.m.fighter,
                S.m.costume.label, D.eyes, D.eyes == 1 ? "" : "s", D.nvalid, D.nsamples, (double)D.bmin.x, (double)D.bmin.y, (double)D.bmin.z, (double)D.bmax.x,
                (double)D.bmax.y, (double)D.bmax.z, (double)D.width_w, (double)D.C.x, (double)D.C.y, (double)D.C.z);
        for (size_t c = 0; c < D.cand.size() && c < 6; c++) {
            Mat43 *m = &D.pal[(size_t)D.cand[c].slot];
            eye_log("  candidate slot %d: drift %.4f, %u vertices near, origin (%.2f %.2f %.2f)", (int)D.cand[c].slot, (double)D.cand[c].drift,
                    D.cand[c].count, (double)m->m[3][0], (double)m->m[3][1], (double)m->m[3][2]);
        }
    }
    S.motion = keep_motion, S.frame = keep_frame, S.sk_motion = -2;
    pose_now();
}

// The slot a world point (at the wait pose, frame 0) moves with: a world placement's slot when the entry names none (the point
// can be far from the detected eyes: another head, a creature's real face). The candidates are the slots of the shown vertices
// near the point; each carries the point's neighbourhood from frame 0 through sampled poses, and the one whose carried vertices
// stay closest to where those vertices really are (the least drift of the surface around the point) wins, ties to the slot with
// more vertices near. -1: nothing near. `force` >= 0 measures only that slot. *drift: the winner's surface drift / width.
s32 eye_slot_near(V3 w, f32 width, s32 force, f32 *drift)
{
    const s32 keep_motion = S.motion;
    const f32 keep_frame = S.frame;
    s32 best = -1;
    const RmModel *rm = S.m.rm;
    std::vector<u32> nv;             // the vertices near the point, and where they are at frame 0
    std::vector<V3> n0;
    std::vector<s32> cand;
    std::vector<Mat43> inv0;
    std::vector<u32> count(s_npal, 0);
    if (eye_pose(S.m.wait_motion, 0)) {
        const f32 rad = 0.9F * fmaxf(width, 1e-3F);
        for (u32 pi = 0; pi < s_nparts; pi++) {
            const RmPart *pt = &rm->p[s_parts[pi]];
            for (u32 di = 0; di < pt->ndraws; di++) {
                u32 dn = pt->first_draw + di;
                if (dn >= rm->nd || !draw_used(&S.m, dn)) continue;
                const RmDraw *d = &rm->d[dn];
                for (u32 i = 0; i < d->count; i++) {
                    const f32 *q = S.skinned + (size_t)(d->first + i) * 3;
                    V3 p = v3(q[0], q[1], q[2]);
                    V3 dd = sub(p, w);
                    if (dot(dd, dd) > rad * rad) continue;
                    u16 b = rm->v[d->first + i].bone;
                    if (b >= s_npal) continue;
                    count[b]++;
                    nv.push_back(d->first + i), n0.push_back(p);
                }
            }
        }
        std::vector<u32> ord;
        for (u32 b = 0; b < s_npal; b++)
            if (count[b]) ord.push_back(b);
        std::sort(ord.begin(), ord.end(), [&](u32 x, u32 y) { return count[x] > count[y]; });
        if (ord.size() > 16) ord.resize(16);
        if (force >= 0 && (u32)force < s_npal) ord.assign(1, (u32)force);
        for (u32 b : ord) {
            Mat43 inv;
            if (!mat43_invert(&inv, &s_pal[b])) continue;
            cand.push_back((s32)b), inv0.push_back(inv);
        }
    }
    if (nv.size() > 4000) {   // (a thinned neighbourhood measures the same)
        const size_t step = nv.size() / 4000 + 1;
        size_t k = 0;
        for (size_t i = 0; i < nv.size(); i += step) nv[k] = nv[i], n0[k] = n0[i], k++;
        nv.resize(k), n0.resize(k);
    }
    if (!cand.empty()) {
        std::vector<f64> err(cand.size(), 0.0);
        std::vector<u32> errn(cand.size(), 0);
        struct Smp { s32 motion; f32 frame; };
        std::vector<Smp> list;
        const s32 wait = S.m.wait_motion;
        if (wait >= 0 && eye_pose(wait, 0))
            for (int k = 1; k < 4; k++) list.push_back(Smp{ wait, S.mlen * (f32)k / 4.0F });
        for (s32 mi = 0; mi < S.m.nmotions; mi++) {
            if (mi == wait || !eye_pose(mi, 0)) continue;
            for (int k = 1; k < 3; k++) list.push_back(Smp{ mi, S.mlen * (f32)k / 3.0F });
            if (list.size() > 24) break;
        }
        std::vector<u8> shown(rm->nv, 0);
        for (const Smp &sm : list) {
            if (!eye_pose(sm.motion, sm.frame)) continue;
            std::fill(shown.begin(), shown.end(), 0);
            for (u32 pi = 0; pi < s_nparts; pi++) {
                const RmPart *pt = &rm->p[s_parts[pi]];
                for (u32 di = 0; di < pt->ndraws; di++) {
                    u32 dn = pt->first_draw + di;
                    if (dn >= rm->nd || !draw_used(&S.m, dn)) continue;
                    const RmDraw *d = &rm->d[dn];
                    memset(&shown[d->first], 1, d->count);
                }
            }
            for (size_t c = 0; c < cand.size(); c++) {
                Mat43 M;   // frame 0's world to this pose's world, carried by the candidate slot
                mat43_mul(&M, &s_pal[cand[c]], &inv0[c]);
                f64 e = 0;
                u32 n = 0;
                for (size_t k = 0; k < nv.size(); k++) {
                    if (!shown[nv[k]]) continue;
                    const f32 *q = S.skinned + (size_t)nv[k] * 3;
                    V3 dd = sub(pal_apply(M, n0[k]), v3(q[0], q[1], q[2]));
                    e += sqrtf(dot(dd, dd)), n++;
                }
                if (n) err[c] += e / n, errn[c]++;
            }
        }
        std::vector<f32> dr(cand.size());
        f32 dmin = 1e30F;
        for (size_t c = 0; c < cand.size(); c++) {
            dr[c] = errn[c] ? (f32)(err[c] / errn[c]) / fmaxf(width, 1e-3F) : 1e30F;
            dmin = fminf(dmin, dr[c]);
            if (getenv("EYE_DEBUG")) eye_log("  near slot %d: %u vertices, drift %.3f", (int)cand[c], count[(size_t)cand[c]], (double)dr[c]);
        }
        f32 bd = 1e30F;
        for (size_t c = 0; c < cand.size(); c++)   // (within 0.01 of the least drift, the slot with more vertices near)
            if (dr[c] <= dmin + 0.01F && (best < 0 || count[(size_t)cand[c]] > count[(size_t)best])) best = cand[c], bd = dr[c];
        if (best < 0) best = cand[0], bd = dr[0];
        if (drift) *drift = bd < 1e29F ? bd : 0.0F;
        eye_log("world placement: slot %d (%u vertices near the point, surface drift %.3f)", (int)best, count[(size_t)best], (double)bd);
    }
    S.motion = keep_motion, S.frame = keep_frame, S.sk_motion = -2;
    pose_now();
    return best;
}

// A manual world placement turned into slot space at the wait pose, frame 0 (where the close-ups measure it: the detection's
// reference can be another pose, when frame 0 blinks or swaps the eyes away); the slot is the file's, else the best candidate.
// Without a world_fwd the detected forward is carried from the reference pose to frame 0 through the slot.
bool eye_resolve_world(EyeAnchor &a, const EyeDet &D)
{
    if (!a.has_world || !D.ran || D.pal.empty()) return false;
    const std::vector<Mat43> &P = D.pal0.size() == D.pal.size() ? D.pal0 : D.pal;
    f32 sdrift = -1.0F;
    s32 slot = eye_slot_near(v3(a.world[0], a.world[1], a.world[2]), a.has_width ? a.width : D.width_w, a.slot, &sdrift);
    if (slot < 0) slot = a.slot >= 0 ? a.slot : D.cand.empty() ? 0 : D.cand[0].slot, sdrift = -1.0F;
    if ((size_t)slot >= P.size()) return false;
    V3 fwd = D.fwd;
    if (a.has_world_fwd) fwd = norm(v3(a.world_fwd[0], a.world_fwd[1], a.world_fwd[2]));
    else {
        Mat43 inv;
        if (mat43_invert(&inv, &D.pal[(size_t)slot])) {
            V3 fs = eye_rot(&inv, fwd.x, fwd.y, fwd.z);
            V3 f0 = flat_up(eye_rot(&P[(size_t)slot], fs.x, fs.y, fs.z));
            if (dot(f0, f0) > 1e-8F) fwd = norm(f0);
        }
    }
    V3 up = v3(0, 1, 0);
    f32 ww = D.width_w;
    EyeAnchor n;
    if (!eye_anchor_from_world(P, slot, v3(a.world[0], a.world[1], a.world[2]), fwd, up, ww, &n)) return false;
    memcpy(a.pos, n.pos, sizeof a.pos), memcpy(a.fwd, n.fwd, sizeof a.fwd), memcpy(a.up, n.up, sizeof a.up);
    a.slot = slot;
    if (!a.has_width) a.width = n.width;
    if (sdrift >= 0) a.drift = sdrift;   // (the surface around the point, measured through the sampled poses)
    else
        for (const EyeCand &c : D.cand)
            if (c.slot == slot) a.drift = c.drift;
    a.eyes = D.eyes;
    snprintf(a.how, sizeof a.how, "manual");
    a.has_world = false, a.has_world_fwd = false;
    return true;
}

// `reslot`: the anchor's placement at the wait pose, frame 0 (its frame, the tweaks kept as they are) moved onto another slot: the
// one given, else the slot the surface around the glasses moves with (eye_slot_near). For an anchor that sits right in the wait
// pose but slides off the head in motion (a slot of the neck, the body or a prop).
bool eye_reslot(EyeAnchor &a)
{
    if (!a.has_reslot || a.slot < 0 || !eye_pose(S.m.wait_motion, 0) || (u32)a.slot >= s_npal) return false;
    const std::vector<Mat43> P(s_pal, s_pal + s_npal);
    const Mat43 &M = P[(size_t)a.slot];
    const V3 f0 = norm(v3(a.fwd[0], a.fwd[1], a.fwd[2]));
    V3 u0 = v3(a.up[0], a.up[1], a.up[2]);
    u0 = norm(sub(u0, mul(f0, dot(u0, f0))));
    const V3 r0 = norm(cross(u0, f0));
    const V3 C = pal_apply(M, v3(a.pos[0], a.pos[1], a.pos[2]));
    const V3 fw = eye_rot(&M, f0.x, f0.y, f0.z), uw = eye_rot(&M, u0.x, u0.y, u0.z), rw = eye_rot(&M, r0.x * a.width, r0.y * a.width, r0.z * a.width);
    const f32 ww = sqrtf(dot(rw, rw));
    f32 sdrift = -1.0F;
    Mat43 loc;   // (the surface searched around the glasses as drawn, tweaks and all, widening while nothing is near)
    eye_anchor_matrix(&a, &loc);
    const V3 Cg = pal_apply(M, v3(loc.m[3][0], loc.m[3][1], loc.m[3][2]));
    s32 slot = -1;
    for (int k = 1; k <= 4 && slot < 0; k++) slot = eye_slot_near(Cg, ww * (f32)k, a.reslot, &sdrift);
    if (slot < 0 || (size_t)slot >= P.size()) return false;
    EyeAnchor n;
    if (!eye_anchor_from_world(P, slot, C, norm(fw), norm(uw), ww, &n)) return false;
    eye_log("reslot: slot %d -> %d (surface drift %.3f)", (int)a.slot, (int)slot, (double)sdrift);
    memcpy(a.pos, n.pos, sizeof a.pos), memcpy(a.fwd, n.fwd, sizeof a.fwd), memcpy(a.up, n.up, sizeof a.up);
    a.slot = slot, a.width = n.width, a.has_width = true;
    if (sdrift >= 0) a.drift = sdrift;
    snprintf(a.how, sizeof a.how, "manual");
    a.has_reslot = false;
    return true;
}

// The games whose anchors are levelled at the bind pose (eye_bind_level): their bind poses face +z, centred on x = 0, and their wait
// poses turn the head off the root's facing (Melee's Captain Falcon looks 25 degrees aside, Falco further), so a frame measured at the
// wait against the root's way (eye_face_guess, a world placement's flat +z) leaves the glasses turned on the face.
bool eye_bind_game(const char *game) { return game && (!strcmp(game, "ssb64") || !strcmp(game, "melee")); }

// `bind`: the anchor's frame re-made at the bind pose, where the model faces +z: the glasses level (up +y), facing +z, centred on the
// model's midline (x = 0, when they are within an eye span of it), just in front of the face at their height (the shown vertices
// across the eye span within a fifth of it up or down: the front-most, plus 3% of the span); the width and height kept as drawn
// (tweaks included), the slot kept, the tweaks cleared. The frame then follows the head into every motion, the wait's turn included.
bool eye_bind_level(EyeAnchor &a)
{
    if (a.slot < 0 || !eye_pose(STUDIO_MOTION_REST, 0) || (u32)a.slot >= s_npal) return false;
    const std::vector<Mat43> P(s_pal, s_pal + s_npal);
    Mat43 loc, G;
    eye_anchor_matrix(&a, &loc);
    mat43_mul(&G, &P[(size_t)a.slot], &loc);
    V3 C = v3(G.m[3][0], G.m[3][1], G.m[3][2]);
    const f32 ww = sqrtf(G.m[0][0] * G.m[0][0] + G.m[0][1] * G.m[0][1] + G.m[0][2] * G.m[0][2]);
    if (ww < 1e-6F) return false;
    if (fabsf(C.x) < ww) C.x = 0.0F;
    f32 front = -1e30F;
    const RmModel *rm = S.m.rm;
    for (u32 pi = 0; pi < s_nparts; pi++) {
        const RmPart *pt = &rm->p[s_parts[pi]];
        for (u32 di = 0; di < pt->ndraws; di++) {
            const u32 dn = pt->first_draw + di;
            if (dn >= rm->nd || !draw_used(&S.m, dn)) continue;
            const RmDraw *d = &rm->d[dn];
            for (u32 i = 0; i < d->count; i++) {
                const f32 *q = S.skinned + (size_t)(d->first + i) * 3;
                if (fabsf(q[0] - C.x) > 0.5F * ww || fabsf(q[1] - C.y) > 0.2F * ww || fabsf(q[2] - C.z) > 1.5F * ww) continue;
                front = fmaxf(front, q[2]);
            }
        }
    }
    if (front > -1e29F) C.z = front + 0.03F * ww;
    EyeAnchor n;
    if (!eye_anchor_from_world(P, a.slot, C, v3(0, 0, 1), v3(0, 1, 0), ww, &n)) return false;
    eye_log("bind: slot %d levelled at the bind pose (%.3f %.3f %.3f, span %.3f)", (int)a.slot, (double)C.x, (double)C.y, (double)C.z, (double)ww);
    memcpy(a.pos, n.pos, sizeof a.pos), memcpy(a.fwd, n.fwd, sizeof a.fwd), memcpy(a.up, n.up, sizeof a.up);
    a.width = n.width, a.has_width = true;
    for (int k = 0; k < 3; k++) a.off[k] = 0.0F, a.rot[k] = 0.0F;
    a.scale = 1.0F;
    a.has_world = a.has_world_fwd = a.has_reslot = false;
    snprintf(a.how, sizeof a.how, "manual");
    return true;
}

// --- the glasses ---------------------------------------------------------------------------------------------------------

void eye_ensure_glasses()
{
    if (EU.glasses) return;
    RmModel rm;
    eye_glasses_build(&rm);
    EU.glasses = mesh_upload(&rm);
    mesh_programs_want(&rm);
    mesh_programs_want_target(&rm);
    mesh_programs_pump(3000.0);   // (its programs built now: until they are, a draw of it can come out blank)
    rm_free(&rm);
}

// The glasses' world matrix at the pose drawn (s_pal); false when the slot isn't in the palette.
bool eye_world_matrix(const EyeAnchor &a, Mat43 *G)
{
    if (a.slot < 0 || (u32)a.slot >= s_npal) return false;
    Mat43 loc;
    eye_anchor_matrix(&a, &loc);
    mat43_mul(G, &s_pal[a.slot], &loc);
    return true;
}

void eye_draw_glasses(const MeshView *v, const EyeAnchor &a)
{
    Mat43 G;
    if (!eye_world_matrix(a, &G)) return;
    eye_ensure_glasses();
    if (!EU.glasses) return;
    u32 part = 0;
    mesh_draw(EU.glasses, &part, 1, &G, 1, v);
}

// The anchor's world origin and forward at the pose drawn.
bool eye_world_frame(const EyeAnchor &a, V3 *pos, V3 *fwd, f32 *width_w)
{
    Mat43 G;
    if (!eye_world_matrix(a, &G)) return false;
    *pos = v3(G.m[3][0], G.m[3][1], G.m[3][2]);
    *fwd = norm(v3(G.m[2][0], G.m[2][1], G.m[2][2]));
    *width_w = sqrtf(G.m[0][0] * G.m[0][0] + G.m[0][1] * G.m[0][1] + G.m[0][2] * G.m[0][2]);
    return true;
}

// A camera on the head: the anchor in the middle, the eye span filling about a fifth of the view's height.
void eye_aim_head(const EyeAnchor &a, f32 yaw_off)
{
    V3 p, f;
    f32 w;
    if (!eye_world_frame(a, &p, &f, &w)) return;
    S.target = p;
    S.dist = w * 5.5F / (2.0F * tanf(S.fov * 0.5F * 3.14159265F / 180.0F));
    S.yaw = atan2f(f.x, f.z) + yaw_off;
    S.pitch = 0.05F;
}

// --- the studio's drawing ------------------------------------------------------------------------------------------------

// The view's colour clear is the studio's; the eyeline tab draws the plain costume, then the glasses.
void draw_eyeline(const MeshView *v)
{
    mesh_set_recolor(NULL, 0);
    mesh_draw(S.gpu, s_parts, s_nparts, s_pal, s_npal, v);
    if (EU.cur_set && EU.show_glasses) eye_draw_glasses(v, EU.cur);
}

// --- the tab's model hooks -----------------------------------------------------------------------------------------------

void eye_model_changed()
{
    EU.loaded = false, EU.cur_set = false, EU.dirty = false, EU.det = EyeDet(), EU.msg[0] = 0;
}

// The costume's anchor from the file (its own entry, else the fighter's), detecting when there is none or it is a world placement.
void eye_setup(bool force_detect)
{
    if (!S.have || !S.be) return;
    eye_open_file();
    char key[16];
    eye_costume_key(S.m.costume.label, key, sizeof key);
    EyeAnchor res;
    bool own = false;
    const bool have = eyefile_resolve(EU.file, S.m.fighter, S.cur_cos > 0 ? key : NULL, &res, &own);
    EU.cost_override = own && S.cur_cos > 0;
    eye_detect(EU.det, true);
    if (have && !own && S.cur_cos > 0 && res.slot >= 0 && pose_now() && (u32)res.slot >= s_npal) {   // (another model: no such slot)
        snprintf(EU.msg, sizeof EU.msg, "costume 0's slot %d isn't in this model: detected (save as a costume override)", (int)res.slot);
        force_detect = true;
        EU.cost_override = true;
    }
    if (have && !force_detect) {
        EU.cur = res;
        if (EU.cur.has_world && eye_resolve_world(EU.cur, EU.det)) snprintf(EU.msg, sizeof EU.msg, "world placement converted to slot %d (save writes it)", (int)EU.cur.slot);
        EU.cur_set = EU.cur.slot >= 0;
    } else {
        EU.cur = EU.det.a;
        EU.cur_set = EU.det.a.set;
        if (!EU.cur_set) snprintf(EU.msg, sizeof EU.msg, "no anchor: nothing near the eyes to hang it on");
    }
    EU.loaded = true;
    EU.dirty = false;
    EU.pending_cam = true;
}

// The face-aligned three-quarter view (unless --studio-yaw was given), once the anchor exists.
void eye_face_camera()
{
    EU.pending_cam = false;
    if (!EU.cur_set || !pose_now()) return;
    V3 p, f;
    f32 w;
    if (!eye_world_frame(EU.cur, &p, &f, &w)) return;
    if (getenv("EYE_DEBUG")) {
        Mat43 G;
        eye_world_matrix(EU.cur, &G);
        const Mat43 &P = s_pal[EU.cur.slot];
        auto len = [](const f32 *r) { return sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]); };
        auto dt = [](const f32 *a, const f32 *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
        eye_log("debug G rows |x| %.3f |y| %.3f |z| %.3f  x.y %.3f x.z %.3f y.z %.3f  x (%.2f %.2f %.2f) y (%.2f %.2f %.2f) z (%.2f %.2f %.2f)", (double)len(G.m[0]), (double)len(G.m[1]),
                (double)len(G.m[2]), (double)(dt(G.m[0], G.m[1]) / len(G.m[0]) / len(G.m[1])), (double)(dt(G.m[0], G.m[2]) / len(G.m[0]) / len(G.m[2])),
                (double)(dt(G.m[1], G.m[2]) / len(G.m[1]) / len(G.m[2])), (double)G.m[0][0], (double)G.m[0][1], (double)G.m[0][2], (double)G.m[1][0], (double)G.m[1][1],
                (double)G.m[1][2], (double)G.m[2][0], (double)G.m[2][1], (double)G.m[2][2]);
        eye_log("debug slot rows |x| %.3f |y| %.3f |z| %.3f  x.y %.3f x.z %.3f y.z %.3f", (double)len(P.m[0]), (double)len(P.m[1]), (double)len(P.m[2]),
                (double)(dt(P.m[0], P.m[1]) / len(P.m[0]) / len(P.m[1])), (double)(dt(P.m[0], P.m[2]) / len(P.m[0]) / len(P.m[2])), (double)(dt(P.m[1], P.m[2]) / len(P.m[1]) / len(P.m[2])));
        for (u32 k = 0; k < 4 && k < s_npal; k++)
            eye_log("debug pal[%u] z row (%.2f %.2f %.2f) x row (%.2f %.2f %.2f)", k, (double)s_pal[k].m[2][0], (double)s_pal[k].m[2][1], (double)s_pal[k].m[2][2], (double)s_pal[k].m[0][0],
                    (double)s_pal[k].m[0][1], (double)s_pal[k].m[0][2]);
        eye_log("debug anchor world (%.3f %.3f %.3f)", (double)G.m[3][0], (double)G.m[3][1], (double)G.m[3][2]);
        if (const char *bx = getenv("EYE_DEBUG_BOX")) {   // the shown vertices in a world box: count, centroid, bounds
            f32 B[6] = { 0, 0, 0, 0, 0, 0 };
            sscanf(bx, "%f,%f,%f,%f,%f,%f", &B[0], &B[1], &B[2], &B[3], &B[4], &B[5]);
            V3 sm = v3(0, 0, 0), lo = v3(1e30F, 1e30F, 1e30F), hi = v3(-1e30F, -1e30F, -1e30F);
            u32 n = 0;
            for (u32 pi = 0; pi < s_nparts; pi++) {
                const RmPart *pt = &S.m.rm->p[s_parts[pi]];
                for (u32 di = 0; di < pt->ndraws; di++) {
                    const RmDraw *d = &S.m.rm->d[pt->first_draw + di];
                    for (u32 i = 0; i < d->count; i++) {
                        const f32 *q = S.skinned + (size_t)(d->first + i) * 3;
                        if (q[0] < B[0] || q[1] < B[1] || q[2] < B[2] || q[0] > B[3] || q[1] > B[4] || q[2] > B[5]) continue;
                        sm = add(sm, v3(q[0], q[1], q[2])), n++;
                        lo = v3(fminf(lo.x, q[0]), fminf(lo.y, q[1]), fminf(lo.z, q[2])), hi = v3(fmaxf(hi.x, q[0]), fmaxf(hi.y, q[1]), fmaxf(hi.z, q[2]));
                    }
                }
            }
            if (n) eye_log("debug box: %u vertices, centroid (%.2f %.2f %.2f), bounds (%.2f %.2f %.2f)-(%.2f %.2f %.2f)", n, (double)(sm.x / n), (double)(sm.y / n), (double)(sm.z / n),
                           (double)lo.x, (double)lo.y, (double)lo.z, (double)hi.x, (double)hi.y, (double)hi.z);
            else eye_log("debug box: empty");
        }
        if (const char *ys = getenv("EYE_DEBUG_YMIN")) {   // the eye points above a height: their centroid and lateral extent
            const f32 ymin = (f32)atof(ys);
            V3 sm = v3(0, 0, 0), lo = v3(1e30F, 1e30F, 1e30F), hi = v3(-1e30F, -1e30F, -1e30F);
            u32 n = 0;
            for (u32 vi : EU.det.eye_v) {
                const RmVertex *vx = &S.m.rm->v[vi];
                if (vx->bone >= s_npal) continue;
                V3 q = pal_apply(s_pal[vx->bone], v3(vx->pos[0], vx->pos[1], vx->pos[2]));
                if (q.y < ymin) continue;
                sm = add(sm, q), n++;
                lo = v3(fminf(lo.x, q.x), fminf(lo.y, q.y), fminf(lo.z, q.z)), hi = v3(fmaxf(hi.x, q.x), fmaxf(hi.y, q.y), fmaxf(hi.z, q.z));
            }
            if (n) eye_log("debug eye points above %.1f: %u, centroid (%.2f %.2f %.2f), bounds (%.2f %.2f %.2f)-(%.2f %.2f %.2f)", (double)ymin, n, (double)(sm.x / n), (double)(sm.y / n),
                           (double)(sm.z / n), (double)lo.x, (double)lo.y, (double)lo.z, (double)hi.x, (double)hi.y, (double)hi.z);
        }
        eye_log("debug detected fwd (%.2f %.2f %.2f) eyes %d", (double)EU.det.fwd.x, (double)EU.det.fwd.y, (double)EU.det.fwd.z, (int)EU.det.eyes);
    }
    if (!S.args.yaw_given) S.yaw = atan2f(f.x, f.z) + 0.5F;
    if (S.args.zoom && strstr(S.args.zoom, "points")) EU.show_points = true;
    if (S.args.zoom && strstr(S.args.zoom, "head")) {
        EU.follow_head = true;
        eye_aim_head(EU.cur, S.args.yaw_given ? S.yaw - atan2f(f.x, f.z) : 0.5F);
        if (S.args.yaw_given) S.yaw = S.args.yaw * 3.14159265F / 180.0F;
    }
}

// --- the panel ---------------------------------------------------------------------------------------------------------

void eye_edit()
{
    EU.dirty = true;
    snprintf(EU.cur.how, sizeof EU.cur.how, "manual");
}

void eye_save_current()
{
    if (!EU.cur_set) return;
    eye_open_file();
    char key[16];
    eye_costume_key(S.m.costume.label, key, sizeof key);
    const bool own = EU.cost_override && S.cur_cos > 0;
    if (!own && eyefile_get(EU.file, S.m.fighter, key) && S.cur_cos > 0) eyefile_remove(EU.file, S.m.fighter, key);
    EyeAnchor w = EU.cur;
    if (own) eye_anchor_uninherit(&w, eyefile_get(EU.file, S.m.fighter, NULL));   // (the fighter's tweaks stay inherited)
    EyeAnchor *e = eyefile_put(EU.file, S.m.fighter, own ? key : NULL);
    *e = w;
    e->set = true, e->has_world = false, e->has_world_fwd = false;
    if (eye_save_file(EU.file, S.be->game)) snprintf(EU.msg, sizeof EU.msg, "saved %s%s%s to %s/%s.toml", S.m.fighter, own ? "." : "", own ? key : "", eye_dir(), S.be->game);
    else snprintf(EU.msg, sizeof EU.msg, "couldn't write %s/%s.toml", eye_dir(), S.be->game);
    EU.dirty = false;
}

void eye_batch_start(const char *games, bool detect, bool sheet);

void eye_sheet_panel(f32 w, f32 h)
{
    ImGui::BeginChild("eyesheet", ImVec2(w, h), ImGuiChildFlags_Borders);
    const bool busy = EU.batch.on;
    if (busy) ImGui::BeginDisabled();
    if (ImGui::Button("contact sheet (this game)")) eye_batch_start(S.be->game, false, true);
    ImGui::SameLine();
    if (ImGui::Button("auto-detect all + sheet")) eye_batch_start(S.be->game, true, true);
    if (busy) ImGui::EndDisabled();
    ImGui::SameLine();
    if (busy) ImGui::TextColored(ImVec4(1, 0.85F, 0.3F, 1), "running: %s (%d of %d)", EU.batch.games.empty() ? "" : EU.batch.games[EU.batch.gi < EU.batch.games.size() ? EU.batch.gi : 0]->game,
                                 (int)EU.batch.fi, (int)EU.batch.order.size());
    else if (!EU.sheet.imgs.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("<") && EU.sheet.show > 0) EU.sheet.show--;
        ImGui::SameLine();
        ImGui::Text("page %d of %d", (int)EU.sheet.show + 1, (int)EU.sheet.imgs.size());
        ImGui::SameLine();
        if (ImGui::Button(">") && EU.sheet.show + 1 < (s32)EU.sheet.imgs.size()) EU.sheet.show++;
        ImGui::SameLine();
        ImGui::TextDisabled("%s", EU.sheet.files.empty() ? "" : EU.sheet.files[(size_t)EU.sheet.show].c_str());
    }
    ImVec2 avail = ImGui::GetContentRegionAvail();
    if (!EU.sheet.imgs.empty() && EU.sheet.show < (s32)EU.sheet.imgs.size() && avail.x > 8 && avail.y > 8) {
        f32 iw = (f32)EU.sheet.img_w[(size_t)EU.sheet.show], ih = (f32)EU.sheet.img_h[(size_t)EU.sheet.show];
        f32 k = fminf(avail.x / iw, avail.y / ih);
        ImGui::Image((ImTextureID)mesh_image_native(EU.sheet.imgs[(size_t)EU.sheet.show]), ImVec2(iw * k, ih * k));
    } else if (!busy) {
        ImGui::TextDisabled("the contact sheet: every fighter of the game in the wait pose, wearing the glasses (also --eyeline-sheet GAME)");
    }
    ImGui::EndChild();
}

void eye_panel(f32 h)
{
    ImGui::BeginChild("eyeright", ImVec2(0, h), ImGuiChildFlags_None);
    if (!S.have) {
        ImGui::TextDisabled("no fighter loaded");
        ImGui::EndChild();
        return;
    }
    EyeAnchor &a = EU.cur;
    ImGui::Text("%s  %s", S.m.fighter, S.m.costume.label);
    if (EU.cur_set)
        ImGui::TextColored(a.drift < 0.06F ? ImVec4(0.5F, 0.9F, 0.5F, 1) : a.drift < 0.15F ? ImVec4(1, 0.8F, 0.3F, 1) : ImVec4(1, 0.5F, 0.4F, 1),
                           "%s: slot %d, drift %.3f, width %.3f, eyes %d", a.how, (int)a.slot, (double)a.drift, (double)a.width, (int)a.eyes);
    else ImGui::TextColored(ImVec4(1, 0.5F, 0.4F, 1), "no anchor");
    ImGui::Checkbox("glasses", &EU.show_glasses);
    ImGui::SameLine();
    ImGui::Checkbox("eye points + axes", &EU.show_points);
    if (ImGui::Checkbox("follow the head", &EU.follow_head) && EU.follow_head && EU.cur_set) eye_aim_head(EU.cur, 0.5F);
    ImGui::SameLine();
    if (ImGui::Button("head close-up") && EU.cur_set) eye_aim_head(EU.cur, 0.5F);
    ImGui::Separator();
    if (EU.cur_set) {
        // the slot: the candidates with their drift
        char cur[96];
        snprintf(cur, sizeof cur, "slot %d", (int)a.slot);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##slot", cur)) {
            for (size_t i = 0; i < EU.det.cand.size(); i++) {
                const EyeCand &c = EU.det.cand[i];
                char lb[96];
                snprintf(lb, sizeof lb, "slot %d   drift %.3f   %u verts%s##c%d", (int)c.slot, (double)c.drift, c.count, i == 0 ? "   (best)" : "", (int)i);
                if (ImGui::Selectable(lb, c.slot == a.slot)) {
                    EyeAnchor n = a;
                    if (eye_anchor_from_world(EU.det.pal, c.slot, EU.det.C, EU.det.fwd, EU.det.up, EU.det.width_w, &n)) {
                        a.slot = n.slot, memcpy(a.pos, n.pos, sizeof a.pos), memcpy(a.fwd, n.fwd, sizeof a.fwd), memcpy(a.up, n.up, sizeof a.up);
                        a.width = n.width, a.drift = c.drift;
                        eye_edit();
                    }
                }
            }
            ImGui::EndCombo();
        }
        if (ImGui::DragFloat3("off (width)", a.off, 0.002F, -2.0F, 2.0F, "%.3f")) eye_edit();
        if (ImGui::DragFloat3("rot (p y r)", a.rot, 0.25F, -180.0F, 180.0F, "%.1f")) eye_edit();
        if (ImGui::DragFloat("scale", &a.scale, 0.005F, 0.1F, 4.0F, "%.3f")) eye_edit();
        if (ImGui::Checkbox("costume override", &EU.cost_override)) EU.dirty = true;
        ImGui::SameLine();
        ImGui::TextDisabled("([name.%s] beside the fighter's)", "cNN");
    }
    if (ImGui::Button("auto-detect")) eye_setup(true), EU.dirty = EU.cur_set;
    ImGui::SameLine();
    if (ImGui::Button("reset tweaks")) {
        a.off[0] = a.off[1] = a.off[2] = a.rot[0] = a.rot[1] = a.rot[2] = 0, a.scale = 1.0F;
        EU.dirty = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("reload")) eye_setup(false);
    ImGui::SameLine();
    if (ImGui::Button(EU.dirty ? "save *" : "save")) eye_save_current();
    ImGui::TextWrapped("%s", EU.msg);
    ImGui::Separator();
    ImGui::TextDisabled("%d of %d poses counted; the head's slots, by drift", (int)EU.det.nvalid, (int)EU.det.nsamples);
    ImGui::BeginChild("cands", ImVec2(0, 0), ImGuiChildFlags_Borders);
    for (size_t i = 0; i < EU.det.cand.size() && i < 40; i++) {
        const EyeCand &c = EU.det.cand[i];
        ImGui::Text("slot %5d  drift %.4f  %5u verts", (int)c.slot, (double)c.drift, c.count);
    }
    ImGui::EndChild();
    ImGui::EndChild();
}

// The eye points and the anchor slot's axes over the view (the toggle).
void eye_overlay(ImDrawList *dl, ImVec2 p0, ImVec2 size, u32 pw, u32 ph)
{
    if (!EU.show_points || !S.have) return;
    Cam c = camera(pw, ph);
    auto proj = [&](V3 p, ImVec2 *o) {
        f32 x = c.vp[0] * p.x + c.vp[4] * p.y + c.vp[8] * p.z + c.vp[12];
        f32 y = c.vp[1] * p.x + c.vp[5] * p.y + c.vp[9] * p.z + c.vp[13];
        f32 w = c.vp[3] * p.x + c.vp[7] * p.y + c.vp[11] * p.z + c.vp[15];
        if (w <= 1e-6F) return false;
        *o = ImVec2(p0.x + (x / w * 0.5F + 0.5F) * size.x, p0.y + (1.0F - (y / w * 0.5F + 0.5F)) * size.y);
        return true;
    };
    const RmModel *rm = S.m.rm;
    for (u32 vi : EU.det.eye_v) {
        if (vi >= rm->nv) continue;
        const RmVertex *vx = &rm->v[vi];
        if (vx->bone >= s_npal) continue;
        V3 p = pal_apply(s_pal[vx->bone], v3(vx->pos[0], vx->pos[1], vx->pos[2]));
        ImVec2 q;
        if (proj(p, &q)) dl->AddCircleFilled(q, 1.6F, IM_COL32(60, 255, 120, 200));
    }
    if (!EU.cur_set) return;
    Mat43 G;
    if (!eye_world_matrix(EU.cur, &G)) return;
    V3 o = v3(G.m[3][0], G.m[3][1], G.m[3][2]);
    ImVec2 a0;
    if (!proj(o, &a0)) return;
    const ImU32 col[3] = { IM_COL32(255, 80, 80, 255), IM_COL32(80, 255, 80, 255), IM_COL32(90, 140, 255, 255) };
    for (int k = 0; k < 3; k++) {
        V3 d = v3(G.m[k][0], G.m[k][1], G.m[k][2]);
        ImVec2 a1;
        if (proj(add(o, mul(d, 0.8F)), &a1)) dl->AddLine(a0, a1, col[k], 2.0F);
    }
    // the slot's own origin
    ImVec2 so;
    if (proj(v3(s_pal[EU.cur.slot].m[3][0], s_pal[EU.cur.slot].m[3][1], s_pal[EU.cur.slot].m[3][2]), &so)) dl->AddCircle(so, 5.0F, IM_COL32(255, 220, 60, 255), 12, 2.0F);
}

// --- the contact sheet ---------------------------------------------------------------------------------------------------

bool write_png(const char *path, const u8 *rgba, u32 w, u32 h)
{
    SDL_Surface *surf = SDL_CreateSurfaceFrom((int)w, (int)h, SDL_PIXELFORMAT_RGBA32, (void *)rgba, (int)(w * 4));
    bool ok = surf && SDL_SavePNG(surf, path);
    SDL_DestroySurface(surf);
    return ok;
}

void sheet_dir(char *out, size_t n)
{
    snprintf(out, n, "%s", S.args.eyeline_out && S.args.eyeline_out[0] ? S.args.eyeline_out : ".");
    mkdir(out, 0755);
}

void sheet_clear_pages()
{
    for (MeshImage *im : EU.sheet.imgs) mesh_image_destroy(im);
    EU.sheet.imgs.clear(), EU.sheet.img_w.clear(), EU.sheet.img_h.clear(), EU.sheet.files.clear(), EU.sheet.show = 0, EU.sheet.page = 0;
}

bool eye_review();

// The page drawn so far, read back, labelled and written.
void sheet_flush(const char *game)
{
    EyeSheet &sh = EU.sheet;
    if (!sh.t || sh.tiles.empty()) return;
    std::vector<f32> px((size_t)sh.W * sh.H * 4);
    if (!mesh_target_read(sh.t, px.data())) {
        SDL_Log("eyeline: the contact sheet's readback failed");
        sh.tiles.clear();
        return;
    }
    std::vector<u8> img((size_t)sh.W * sh.H * 4);
    for (u32 y = 0; y < sh.H; y++)
        for (u32 x = 0; x < sh.W; x++) {
            const f32 *q = &px[((size_t)(sh.H - 1 - y) * sh.W + x) * 4];
            u8 *o = &img[((size_t)y * sh.W + x) * 4];
            for (int k = 0; k < 3; k++) o[k] = (u8)(fminf(fmaxf(q[k], 0.0F), 1.0F) * 255.0F + 0.5F);
            o[3] = 255;
        }
    for (size_t t = 0; t < sh.tiles.size(); t++) {
        const u32 col = (u32)t % kSheetCols, row = (u32)t / kSheetCols;
        const s32 x0 = (s32)(col * kTileW), y0 = (s32)(row * kTileH);
        // the tile's frame, the inset's frame, the label band
        for (u32 x = 0; x < kTileW; x++)
            for (u32 k = 0; k < 4; k++) {
                u8 *o1 = &img[((size_t)y0 * sh.W + (size_t)x0 + x) * 4 + k];
                if (k < 3) *o1 = 70;
            }
        for (u32 y = 0; y < kTileH; y++)
            for (u32 k = 0; k < 3; k++) img[(((size_t)y0 + y) * sh.W + (size_t)x0) * 4 + k] = 70;
        if (!eye_review()) {
            const s32 ix = x0 + (s32)kTileW - (s32)kInset - 4, iy = y0 + 4;
            const u8 cc[3] = { 110, 120, 140 };
            for (u32 i = 0; i < kInset; i++) {
                for (int k = 0; k < 3; k++) {
                    img[((size_t)iy * sh.W + (size_t)ix + i) * 4 + (size_t)k] = cc[k];
                    img[((size_t)(iy + (s32)kInset - 1) * sh.W + (size_t)ix + i) * 4 + (size_t)k] = cc[k];
                    img[((size_t)(iy + (s32)i) * sh.W + (size_t)ix) * 4 + (size_t)k] = cc[k];
                    img[((size_t)(iy + (s32)i) * sh.W + (size_t)ix + kInset - 1) * 4 + (size_t)k] = cc[k];
                }
            }
        }
        const EyeSheetTile &tl = sh.tiles[t];
        const u8 white[3] = { 235, 235, 240 }, good[3] = { 120, 230, 130 }, warn[3] = { 255, 205, 80 }, bad[3] = { 255, 120, 100 };
        const u8 *c2 = tl.status == 0 ? good : tl.status == 1 ? warn : bad;
        eye_text(img.data(), (s32)sh.W, (s32)sh.H, x0 + 6, y0 + (s32)kTileH - (s32)kBand + 3, 2, tl.name, white);
        eye_text(img.data(), (s32)sh.W, (s32)sh.H, x0 + 6, y0 + (s32)kTileH - (s32)kBand + 19, 2, tl.l2, c2);
    }
    const u32 outh = (((u32)sh.tiles.size() + kSheetCols - 1) / kSheetCols) * kTileH;   // (the last page cut to its rows)
    char dir[600], path[760];
    sheet_dir(dir, sizeof dir);
    if (sh.page == 0) snprintf(path, sizeof path, "%s/eyeline_%s.png", dir, sh.name);
    else snprintf(path, sizeof path, "%s/eyeline_%s_%d.png", dir, sh.name, (int)sh.page + 1);
    if (write_png(path, img.data(), sh.W, outh)) SDL_Log("eyeline: sheet %s (%u tiles)", path, (u32)sh.tiles.size());
    else SDL_Log("eyeline: couldn't write %s: %s", path, SDL_GetError());
    // the tab's copy
    RmImage im = { (u16)sh.W, (u16)outh, img.data() };
    sh.imgs.push_back(mesh_image_upload(&im, true, false));
    sh.img_w.push_back(sh.W), sh.img_h.push_back(outh);
    sh.files.push_back(path);
    sh.tiles.clear();
    sh.page++;
    mesh_target_clear(sh.t, 0.13F, 0.14F, 0.17F, 1.0F);
    (void)game;
}

// One fighter's tile: the wait pose in a three-quarter front view, the head close-up in the corner. The model is the studio's.
// EYE_REVIEW=1 on a sheet: each tile is four head close-ups instead of the body and its inset (the wait pose three-quarter front and
// in profile, then two lively motions), every costume whose model differs (or has its own block) gets a tile, to review the glasses'
// size, depth and follow.
bool eye_review()
{
    static int r = -1;
    if (r < 0) r = getenv("EYE_REVIEW") ? 1 : 0;
    return r == 1;
}

// The first motion named in the list (NULL-terminated), -1 if none.
s32 eye_find_motion(const char *const *names)
{
    char buf[96];
    if (!S.be->motion_name) return -1;
    for (const char *const *n = names; *n; n++)
        for (s32 m = 0; m < S.m.nmotions; m++)
            if (!strcmp(S.be->motion_name(&S.m, m, buf, sizeof buf), *n)) return m;
    return -1;
}

void sheet_review_tile(const EyeAnchor *a, u32 col, u32 row)
{
    EyeSheet &sh = EU.sheet;
    static const char *const kA[] = { "run", "win1", "appeal_s", "win2", NULL };
    static const char *const kB[] = { "attack_s4_s", "win2", "appeal_hi", "win3", "lose", NULL };
    const s32 wait = S.m.wait_motion, ma = eye_find_motion(kA), mb = eye_find_motion(kB);
    struct Panel { s32 motion; f32 frac, yaw; };
    const Panel P[4] = { { wait, 0.0F, 0.35F }, { wait, 0.0F, 1.45F }, { ma, 0.35F, 0.35F }, { mb, 0.5F, 0.35F } };
    const s32 pw = (s32)kTileW / 2, ph = (s32)(kTileH - kBand) / 2;
    const f32 sy = S.yaw, sp = S.pitch, sd = S.dist;
    const V3 st = S.target;
    mesh_target_begin_load(sh.t);
    f32 view_h = 0;
    for (int p = 0; p < 4; p++) {
        const s32 x = (s32)(col * kTileW) + (p % 2) * pw, y = (s32)sh.H - (s32)(row * kTileH) - (p / 2 + 1) * ph;
        mesh_viewport(x, y, pw, ph, true);
        mesh_clear_color(p % 3 ? 0.19F : 0.16F, p % 3 ? 0.20F : 0.17F, p % 3 ? 0.24F : 0.21F);
        if (P[p].motion < 0 || !eye_pose(P[p].motion, 0)) continue;
        f32 len = P[p].frac > 0 && S.be->motion_length ? S.be->motion_length(&S.m, P[p].motion) : 0.0F;
        if (len > 0 && !eye_pose(P[p].motion, floorf(len * P[p].frac))) continue;
        V3 hp, hf;
        f32 hw;
        if (!a || a->slot < 0 || !eye_world_frame(*a, &hp, &hf, &hw)) continue;
        if (p == 0) {   // (the framing from the body's height at the wait pose, not the glasses' width: their size shows)
            f32 y0 = 1e30F, y1 = -1e30F;
            const RmModel *rm = S.m.rm;
            for (u32 pi = 0; pi < s_nparts; pi++) {
                const RmPart *pt = &rm->p[s_parts[pi]];
                for (u32 di = 0; di < pt->ndraws; di++) {
                    const RmDraw *d = &rm->d[pt->first_draw + di];
                    for (u32 i = 0; i < d->count; i++) {
                        const f32 y = S.skinned[(size_t)(d->first + i) * 3 + 1];
                        y0 = fminf(y0, y), y1 = fmaxf(y1, y);
                    }
                }
            }
            view_h = y1 > y0 ? (y1 - y0) * 0.38F : hw * 6.0F;
        }
        S.target = hp;
        S.dist = view_h / (2.0F * tanf(S.fov * 0.5F * 3.14159265F / 180.0F));
        S.yaw = atan2f(hf.x, hf.z) + P[p].yaw, S.pitch = 0.1F;
        Cam c = camera((u32)pw, (u32)ph);
        MeshView v;
        memset(&v, 0, sizeof v);
        memcpy(v.view_proj, c.vp, sizeof v.view_proj);
        memcpy(v.view, c.view, sizeof v.view);
        S.be->light(&v);
        mesh_set_recolor(NULL, 0);
        mesh_draw(S.gpu, s_parts, s_nparts, s_pal, s_npal, &v);
        eye_draw_glasses(&v, *a);
    }
    mesh_viewport_reset(sh.W, sh.H);
    mesh_target_end(sh.t);
    S.yaw = sy, S.pitch = sp, S.dist = sd, S.target = st;
}

void sheet_tile(const EyeAnchor *a, const char *name, const char *l2, int status, const char *game)
{
    EyeSheet &sh = EU.sheet;
    if (!sh.t) {
        sh.W = kSheetCols * kTileW, sh.H = kSheetRows * kTileH;
        sh.t = mesh_target_create_float(sh.W, sh.H);
        if (!sh.t) return;
        mesh_target_clear(sh.t, 0.13F, 0.14F, 0.17F, 1.0F);
    }
    if (sh.tiles.size() >= kSheetCols * kSheetRows) sheet_flush(game);
    const u32 t = (u32)sh.tiles.size(), col = t % kSheetCols, row = t / kSheetCols;
    EyeSheetTile tl;
    snprintf(tl.name, sizeof tl.name, "%s", name), snprintf(tl.l2, sizeof tl.l2, "%s", l2);
    tl.status = status;
    sh.tiles.push_back(tl);
    const s32 mot = S.m.wait_motion;
    const s32 keep_motion = S.motion;
    const f32 keep_frame = S.frame;
    if (eye_review()) {
        sheet_review_tile(a, col, row);
        S.motion = keep_motion, S.frame = keep_frame, S.sk_motion = -2;
        return;
    }
    const f32 sy = S.yaw, sp = S.pitch, sd = S.dist;
    const V3 st = S.target;
    if (!eye_pose(mot, 0)) return;
    // the body's extent
    V3 mn = v3(1e30F, 1e30F, 1e30F), mx = v3(-1e30F, -1e30F, -1e30F);
    const RmModel *rm = S.m.rm;
    for (u32 pi = 0; pi < s_nparts; pi++) {
        const RmPart *pt = &rm->p[s_parts[pi]];
        for (u32 di = 0; di < pt->ndraws; di++) {
            const RmDraw *d = &rm->d[pt->first_draw + di];
            for (u32 i = 0; i < d->count; i++) {
                const f32 *q = S.skinned + (size_t)(d->first + i) * 3;
                mn = v3(fminf(mn.x, q[0]), fminf(mn.y, q[1]), fminf(mn.z, q[2]));
                mx = v3(fmaxf(mx.x, q[0]), fmaxf(mx.y, q[1]), fmaxf(mx.z, q[2]));
            }
        }
    }
    const s32 vx = (s32)(col * kTileW), vw = (s32)kTileW, vh = (s32)(kTileH - kBand);
    const s32 vy = (s32)sh.H - (s32)((row + 1) * kTileH) + (s32)kBand;
    V3 fw = v3(1, 0, 0);
    V3 hp = v3(0, 0, 0), hf = v3(1, 0, 0);
    f32 hw = 0;
    const bool have_a = a && a->slot >= 0 && eye_world_frame(*a, &hp, &hf, &hw);
    if (have_a) fw = hf;
    const f32 phi = atan2f(fw.x, fw.z);
    mesh_target_begin_load(sh.t);
    for (int pass = 0; pass < 2; pass++) {
        s32 x = vx, y = vy, w = vw, h = vh;
        if (pass == 0) {
            const f32 aspect = (f32)w / (f32)h;
            S.target = mul(add(mn, mx), 0.5F);
            f32 H = mx.y - mn.y, Wd = (mx.x - mn.x > mx.z - mn.z ? mx.x - mn.x : mx.z - mn.z) / aspect;
            f32 size = H > Wd ? H : Wd;
            if (size < 1e-3F) size = 10.0F;
            S.dist = size * 0.5F / tanf(S.fov * 0.5F * 3.14159265F / 180.0F) * 1.15F + (mx.z - mn.z) * 0.5F;
            S.yaw = phi + 0.5F, S.pitch = 0.08F;
        } else {
            if (!have_a) continue;
            w = h = (s32)kInset;
            x = vx + (s32)kTileW - (s32)kInset - 4;
            y = (s32)sh.H - (s32)(row * kTileH) - (s32)kInset - 4;
            S.target = hp;
            S.dist = hw * 4.0F / (2.0F * tanf(S.fov * 0.5F * 3.14159265F / 180.0F));
            S.yaw = phi + 0.5F, S.pitch = 0.05F;
        }
        mesh_viewport(x, y, w, h, true);
        if (pass == 1) mesh_clear_color(0.17F, 0.18F, 0.22F);
        Cam c = camera((u32)w, (u32)h);
        MeshView v;
        memset(&v, 0, sizeof v);
        memcpy(v.view_proj, c.vp, sizeof v.view_proj);
        memcpy(v.view, c.view, sizeof v.view);
        S.be->light(&v);
        mesh_set_recolor(NULL, 0);
        mesh_draw(S.gpu, s_parts, s_nparts, s_pal, s_npal, &v);
        if (have_a) eye_draw_glasses(&v, *a);
    }
    mesh_viewport_reset(sh.W, sh.H);
    mesh_target_end(sh.t);
    S.yaw = sy, S.pitch = sp, S.dist = sd, S.target = st;
    S.motion = keep_motion, S.frame = keep_frame, S.sk_motion = -2;
}

// --- the batch -----------------------------------------------------------------------------------------------------------

void anchor_label(const EyeAnchor &a, char *l2, size_t n, int *status)
{
    if (a.slot < 0) {
        snprintf(l2, n, "NO ANCHOR");
        *status = 2;
        return;
    }
    char ws[16];
    snprintf(ws, sizeof ws, a.width >= 100.0F ? "%.0f" : a.width >= 10.0F ? "%.1f" : "%.2f", (double)a.width);
    snprintf(l2, n, "S%d D%.2f W%s E%d %s", (int)a.slot, (double)a.drift, ws, (int)a.eyes, !strcmp(a.how, "manual") ? "MAN" : !strcmp(a.how, "none") ? "NONE" : "AUTO");
    *status = !strcmp(a.how, "none") ? 2 : a.eyes == 1 || a.drift >= 0.06F ? (a.drift >= 0.15F ? 2 : 1) : 0;
    if (!strcmp(a.how, "manual") && a.drift < 0.15F) *status = 0;
}

void eye_batch_start(const char *games, bool detect, bool sheet)
{
    EyeBatch &B = EU.batch;
    B = EyeBatch();
    B.detect = detect, B.sheet = sheet;
    const StudioBackend *bes[8];
    s32 nb = studio_backends(bes, 8);
    for (s32 i = 0; i < nb; i++)
        if (!strcmp(games, "all") ? bes[i]->available() : !strcmp(bes[i]->game, games)) B.games.push_back(bes[i]);
    B.on = !B.games.empty();
    B.gi = 0, B.st = EyeBatch::B_GAME;
    if (!B.on) SDL_Log("eyeline: no game named %s is open", games);
}

void eye_batch_finish_game()
{
    EyeBatch &B = EU.batch;
    const char *game = B.games[B.gi]->game;
    if (B.sheet) sheet_flush(game);
    if (B.xfer && B.gi == 1) {   // the converted blocks, apart from the anchors file (tools/anchors_xfer_apply.py puts them in)
        char p[800];
        snprintf(p, sizeof p, "%s/%s_xfer.toml", S.args.eyeline_out && S.args.eyeline_out[0] ? S.args.eyeline_out : ".", game);
        if (eyefile_save(B.xout, p)) SDL_Log("eyeline: xfer %s -> %s: %d fighters written to %s", B.games[0]->game, game, B.n_xfer, p);
        else SDL_Log("eyeline: couldn't write %s", p);
        eyefile_free(B.xout);
        B.xout = NULL;
    }
    if (B.xfer) {
        eyefile_free(B.file);
        B.file = NULL;
        B.game_started = false;
        B.gi++;
        if (B.gi >= B.games.size()) B.on = false;
        else B.st = EyeBatch::B_GAME;
        return;
    }
    if (B.detect || B.n_world) {
        if (eye_save_file(B.file, game)) SDL_Log("eyeline: wrote %s/%s.toml", eye_dir(), game);
        else SDL_Log("eyeline: couldn't write %s/%s.toml", eye_dir(), game);
    }
    SDL_Log("eyeline: %s summary: %d fighters; found (two eyes) %d, fallback (one eye / merged) %d, none %d; costume variants %d; kept manual %d; world placements converted %d; load failures %d; %.0f s",
            game, B.n_fighters, B.n_found, B.n_fallback, B.n_none, B.n_variants, B.n_kept, B.n_world, B.n_failed, (double)(SDL_GetTicks() / 1000.0 - B.t_game));
    std::string s;
    for (const std::string &x : B.high) s += (s.empty() ? "" : ", ") + x;
    SDL_Log("eyeline: %s high drift (>= 0.15): %s", game, s.empty() ? "none" : s.c_str());
    s.clear();
    for (const std::string &x : B.fallbacks) s += (s.empty() ? "" : ", ") + x;
    SDL_Log("eyeline: %s fallback: %s", game, s.empty() ? "none" : s.c_str());
    s.clear();
    for (const std::string &x : B.nones) s += (s.empty() ? "" : ", ") + x;
    SDL_Log("eyeline: %s none: %s", game, s.empty() ? "none" : s.c_str());
    eyefile_free(B.file);
    B.file = NULL;
    B.game_started = false;
    B.gi++;
    if (B.gi >= B.games.size()) B.on = false;
    else B.st = EyeBatch::B_GAME;
}

// What a loaded costume means for the batch.
// EYE_FACING=1 on a sheet or the batch: per entry, the glasses' facing at the bind pose, where every model faces +z (the decal boxes'
// renders rely on it too): yaw (about +y, from +z toward +x), pitch (up positive) and roll of the lenses' line, in degrees. A face
// whose glasses turn more than ~25 degrees off +z there is sideways in a match from one facing or the other.
void eye_facing_log(const char *name, const char *key, const EyeAnchor &a)
{
    if (!getenv("EYE_FACING") || a.slot < 0) return;
    const s32 m0 = S.motion;
    const f32 f0 = S.frame;
    Mat43 G;
    if (!eye_pose(STUDIO_MOTION_REST, 0) || !eye_world_matrix(a, &G)) {
        eye_pose(m0, f0);
        return;
    }
    const V3 z = norm(v3(G.m[2][0], G.m[2][1], G.m[2][2])), x = norm(v3(G.m[0][0], G.m[0][1], G.m[0][2]));
    const f32 yaw = atan2f(z.x, z.z) * 57.2958F, pitch = asinf(fmaxf(-1.0F, fminf(1.0F, z.y))) * 57.2958F;
    const f32 roll = asinf(fmaxf(-1.0F, fminf(1.0F, x.y))) * 57.2958F;
    eye_log("facing %s %s yaw %.0f pitch %.0f roll %.0f pos (%.2f %.2f %.2f) width %.2f how %s%s", name, key && key[0] ? key : "c00", (double)yaw, (double)pitch,
            (double)roll, (double)G.m[3][0], (double)G.m[3][1], (double)G.m[3][2], (double)sqrtf(dot(v3(G.m[0][0], G.m[0][1], G.m[0][2]), v3(G.m[0][0], G.m[0][1], G.m[0][2]))),
            a.how, fabsf(yaw) > 25.0F ? "  SIDEWAYS" : "");
    // the same at the wait pose (frame 0): the glasses' yaw there, and the slot's own turn (its matrix on the bind's +z)
    if (eye_pose(S.m.wait_motion, 0) && eye_world_matrix(a, &G)) {
        const V3 zw = norm(v3(G.m[2][0], G.m[2][1], G.m[2][2]));
        const V3 sz = norm(eye_rot(&s_pal[a.slot], 0, 0, 1));
        eye_log("facing %s %s wait: glasses yaw %.0f, the slot turns +z to yaw %.0f pitch %.0f", name, key && key[0] ? key : "c00", (double)(atan2f(zw.x, zw.z) * 57.2958F),
                (double)(atan2f(sz.x, sz.z) * 57.2958F), (double)(asinf(fmaxf(-1.0F, fminf(1.0F, sz.y))) * 57.2958F));
    }
    // the slot the surface around the glasses moves with (eye_slot_near: least drift through the sampled poses), against the
    // entry's: an anchor on the root or a body slot sits right at the bind pose and slides off the head in motion. Smash 4 only:
    // the bind pos is the same in every slot's space, so carrying it to the wait pose on the nearby surface's commonest slot is exact.
    V3 bf, bu;
    if (!strcmp(S.be->game, "sm4sh") && eye_pose(STUDIO_MOTION_REST, 0) && eye_world_matrix(a, &G)) {
        const V3 p0 = v3(G.m[3][0], G.m[3][1], G.m[3][2]);
        const f32 w0 = sqrtf(dot(v3(G.m[0][0], G.m[0][1], G.m[0][2]), v3(G.m[0][0], G.m[0][1], G.m[0][2])));
        if (eye_bind_front(p0, fmaxf(w0, 0.1F), &bf, &bu)) {
            // (eye_bind_front's slot: the commonest near the point; found again here for its index)
            std::vector<u32> count(s_npal, 0);
            for (u32 pi = 0; pi < s_nparts; pi++) {
                const RmPart *pt = &S.m.rm->p[s_parts[pi]];
                for (u32 di = 0; di < pt->ndraws; di++) {
                    const u32 dn = pt->first_draw + di;
                    if (dn >= S.m.rm->nd || !draw_used(&S.m, dn)) continue;
                    const RmDraw *d = &S.m.rm->d[dn];
                    for (u32 i = 0; i < d->count; i++) {
                        const f32 *q = S.skinned + (size_t)(d->first + i) * 3;
                        const V3 dd = sub(v3(q[0], q[1], q[2]), p0);
                        const u16 b = S.m.rm->v[d->first + i].bone;
                        if (dot(dd, dd) <= w0 * w0 && b < s_npal) count[b]++;
                    }
                }
            }
            u32 c = 0;
            for (u32 b = 0; b < s_npal; b++)
                if (count[b] > count[c]) c = b;
            if (eye_pose(S.m.wait_motion, 0)) {
                const V3 pw = pal_apply(s_pal[c], p0);
                f32 dr = -1.0F;
                const s32 hs = eye_slot_near(pw, w0, -1, &dr);
                eye_log("facing %s %s head slot %d (surface drift %.3f), the entry's %d%s", name, key && key[0] ? key : "c00", (int)hs, (double)dr, (int)a.slot,
                        hs >= 0 && hs != a.slot ? "  RESLOT" : "");
            }
        }
    }
    eye_pose(m0, f0);
}

// --- carrying another game's glasses (--eye-xfer SRC:DST) ------------------------------------------------------------------
//
// Smash 4's glasses onto Ultimate's skeletons (data/anchors/README.md "Carried from another game"). Both games' bind poses face +z,
// level, standing on y = 0 at x = 0, and Ultimate's fighters are mostly Smash 4's models reworked at a similar size, so a placement
// moves between them through world space at the bind pose: the source's glasses as drawn (eye_world_matrix, tweaks applied), taken
// relative to an alignment joint (the head: Smash 4's HeadN is Ultimate's Head), scaled by the ratio of that joint's height above the
// floor, and put at the destination's same joint; the frame's axes stay as they are in world (both models face +z). The destination's
// anchor is then that world matrix in the slot space of the palette slot bound to the head joint alone (or the destination's current
// anchor slot), with no tweaks: how = "manual", so the prop studio edits it like any other. Costume 0 only (costume blocks are left).

// The destination's name for a source fighter where the two games name it differently (Smash 4's Charizard is Ultimate's Pokemon
// Trainer's); NULL: the same name.
const char *eye_xfer_src_name(const char *dst)
{
    static const char *const kMap[][2] = { { "plizardon", "lizardon" } };
    for (const auto &m : kMap)
        if (!strcmp(dst, m[0])) return m[1];
    return dst;
}

// A joint's name compared across games: case folded, Smash 4's trailing "N" (HeadN, NeckN) dropped.
void eye_joint_key(const char *in, char *out, size_t n)
{
    size_t k = 0;
    for (; in[k] && k + 1 < n; k++) out[k] = (char)tolower((unsigned char)in[k]);
    out[k] = 0;
    if (k > 2 && in[k - 1] == 'N' && islower((unsigned char)in[k - 2])) out[k - 1] = 0;
}

// The model's joints by key at the pose just made (eye_pose): names[i], positions[i]. Empty when the backend gives no skeleton.
void eye_joints(std::vector<std::string> &keys, std::vector<std::string> &names, std::vector<V3> &pos)
{
    keys.clear(), names.clear(), pos.clear();
    if (!S.be->bones || !S.be->pose_joints) return;
    const s32 nj = S.be->bones(&S.m, NULL, NULL, 0);
    if (nj <= 0) return;
    std::vector<char> buf((size_t)nj * 32);
    S.be->bones(&S.m, (char (*)[32])buf.data(), NULL, nj);
    u32 nw = 0;
    const RmMtx34 *w = S.be->pose_joints(&S.m, &nw);
    for (s32 j = 0; j < nj; j++) {
        char k[32];
        eye_joint_key(&buf[(size_t)j * 32], k, sizeof k);
        keys.push_back(k), names.push_back(&buf[(size_t)j * 32]);
        pos.push_back(w && (u32)j < nw ? v3(w[j].m[0][3], w[j].m[1][3], w[j].m[2][3]) : v3(0, 0, 0));
    }
}

s32 eye_joint_find(const std::vector<std::string> &keys, const char *key)
{
    for (size_t j = 0; j < keys.size(); j++)
        if (keys[j] == key) return (s32)j;
    return -1;
}

// The shown vertices' height at the pose made, and the face's front in front of a point C (the front-most vertex within half an eye
// span across, a fifth up or down and 1.5 deep, as eye_bind_level looks): (C.z - front) / ww, positive with the point outside the face.
void eye_xfer_measure(V3 C, f32 ww, f32 *height, f32 *gap)
{
    f32 ymin = 1e30F, ymax = -1e30F, front = -1e30F;
    const RmModel *rm = S.m.rm;
    for (u32 pi = 0; pi < s_nparts; pi++) {
        const RmPart *pt = &rm->p[s_parts[pi]];
        for (u32 di = 0; di < pt->ndraws; di++) {
            const u32 dn = pt->first_draw + di;
            if (dn >= rm->nd || !draw_used(&S.m, dn)) continue;
            const RmDraw *d = &rm->d[dn];
            for (u32 i = 0; i < d->count; i++) {
                const f32 *q = S.skinned + (size_t)(d->first + i) * 3;
                ymin = fminf(ymin, q[1]), ymax = fmaxf(ymax, q[1]);
                if (fabsf(q[0] - C.x) > 0.5F * ww || fabsf(q[1] - C.y) > 0.2F * ww || fabsf(q[2] - C.z) > 1.5F * ww) continue;
                front = fmaxf(front, q[2]);
            }
        }
    }
    *height = ymax > ymin ? ymax - ymin : 0.0F;
    *gap = front > -1e29F && ww > 1e-6F ? (C.z - front) / ww : 0.0F;
}

void eye_xfer_start(const char *spec)
{
    EyeBatch &B = EU.batch;
    B = EyeBatch();
    char src[16] = "", dst[16] = "";
    const char *c = strchr(spec, ':');
    if (c) snprintf(src, sizeof src, "%.*s", (int)(c - spec), spec), snprintf(dst, sizeof dst, "%s", c + 1);
    const StudioBackend *bes[8], *bs = NULL, *bd = NULL;
    s32 nb = studio_backends(bes, 8);
    for (s32 i = 0; i < nb; i++) {
        if (!strcmp(bes[i]->game, src)) bs = bes[i];
        if (!strcmp(bes[i]->game, dst)) bd = bes[i];
    }
    if (!bs || !bd || bs == bd || !bs->available() || !bd->available()) {
        SDL_Log("eyeline: --eye-xfer %s: needs two open games, SRC:DST (sm4sh:ultimate)", spec);
        return;
    }
    B.xfer = true;
    B.games.push_back(bs), B.games.push_back(bd);
    B.on = true;
    B.gi = 0, B.st = EyeBatch::B_GAME;
    B.xout = eyefile_load("");   // (empty)
}

const EyeXferSrc *eye_xfer_src(const char *dst_name)
{
    const char *sn = eye_xfer_src_name(dst_name);
    for (const auto &e : EU.batch.xsrc)
        if (e.first == sn) return &e.second;
    return NULL;
}

void eye_xfer_process()
{
    EyeBatch &B = EU.batch;
    const char *name = S.m.fighter;
    std::vector<std::string> keys, names;
    std::vector<V3> jpos;
    if (B.gi == 0) {   // the source: its glasses at the bind pose, in world
        EyeXferSrc r;
        memset(&r, 0, sizeof r);
        EyeAnchor a;
        if (!eyefile_resolve(B.file, name, NULL, &a, NULL) || a.slot < 0) {
            eye_log("xfer %s: no %s anchor, skipped", name, S.be->game);
            return;
        }
        if (!eye_pose(STUDIO_MOTION_REST, 0) || !eye_world_matrix(a, &r.G)) {
            eye_log("xfer %s: no bind pose or the slot %d isn't in the palette, skipped", name, (int)a.slot);
            return;
        }
        eye_joints(keys, names, jpos);
        s32 j = eye_joint_find(keys, "head");
        if (j >= 0) snprintf(r.joint, sizeof r.joint, "%s", keys[(size_t)j].c_str()), r.jp = jpos[(size_t)j];
        const V3 C = v3(r.G.m[3][0], r.G.m[3][1], r.G.m[3][2]);
        const f32 ww = sqrtf(dot(v3(r.G.m[0][0], r.G.m[0][1], r.G.m[0][2]), v3(r.G.m[0][0], r.G.m[0][1], r.G.m[0][2])));
        eye_xfer_measure(C, ww, &r.height, &r.gap);
        r.eyes = a.eyes;
        r.ok = true;
        B.xsrc.push_back(std::make_pair(std::string(name), r));
        eye_log("xfer %s %s: glasses (%.3f %.3f %.3f) span %.3f, joint %s (%.3f %.3f %.3f), height %.2f, face gap %.2f", S.be->game, name, (double)C.x, (double)C.y,
                (double)C.z, (double)ww, j >= 0 ? names[(size_t)j].c_str() : "-", (double)r.jp.x, (double)r.jp.y, (double)r.jp.z, (double)r.height, (double)r.gap);
        return;
    }
    // the destination
    const EyeXferSrc *r = eye_xfer_src(name);
    if (!r) return;
    if (!eye_pose(STUDIO_MOTION_REST, 0)) {
        eye_log("xfer %s: no bind pose, skipped", name);
        return;
    }
    eye_joints(keys, names, jpos);
    const s32 j = r->joint[0] ? eye_joint_find(keys, r->joint) : -1;
    f32 hd = 0.0F, gap_d = 0.0F;
    eye_xfer_measure(v3(0, 0, 0), 1.0F, &hd, &gap_d);
    // the ratio: the joint's height above the floor (the bind poses stand on y = 0), else the models' heights
    const bool by_joint = j >= 0 && r->jp.y > 1e-3F && jpos[(size_t)j].y > 1e-3F;
    const f32 k = by_joint ? jpos[(size_t)j].y / r->jp.y : r->height > 1e-6F && hd > 1e-6F ? hd / r->height : 1.0F;
    const f32 k_h = r->height > 1e-6F ? hd / r->height : 0.0F;
    const V3 o_s = by_joint ? r->jp : v3(0, 0, 0), o_d = by_joint ? jpos[(size_t)j] : v3(0, 0, 0);
    Mat43 Gd = r->G;
    for (int a = 0; a < 3; a++)
        for (int b = 0; b < 3; b++) Gd.m[a][b] = r->G.m[a][b] * k;
    const V3 Cs = v3(r->G.m[3][0], r->G.m[3][1], r->G.m[3][2]);
    const V3 Cd = add(o_d, mul(sub(Cs, o_s), k));
    Gd.m[3][0] = Cd.x, Gd.m[3][1] = Cd.y, Gd.m[3][2] = Cd.z;
    const V3 xr = v3(Gd.m[0][0], Gd.m[0][1], Gd.m[0][2]);
    const f32 ww = sqrtf(dot(xr, xr));
    // the slot: the one bound to the joint alone (weight 1), else the destination's current anchor slot, else the surface's
    s32 slot = -1;
    const char *why = "";
    if (j >= 0 && S.be->slot_joints) {
        for (u32 sl = 0; sl < s_npal && slot < 0; sl++) {
            u16 jj[2];
            f32 wt[2];
            const s32 n = S.be->slot_joints(&S.m, sl, jj, wt, 2);
            if (n == 1 && jj[0] == (u16)j && wt[0] > 0.999F) slot = (s32)sl, why = "joint";
        }
    }
    const EyeAnchor *cur = eyefile_get(B.file, name, NULL);
    if (slot < 0 && cur && cur->slot >= 0 && (u32)cur->slot < s_npal) slot = cur->slot, why = "current";
    if (slot < 0) {
        f32 dr = 0;
        slot = eye_slot_near(Cd, ww, -1, &dr), why = "surface";
        eye_pose(STUDIO_MOTION_REST, 0);
    }
    if (slot < 0) {
        eye_log("xfer %s: no slot near the glasses, skipped", name);
        return;
    }
    const std::vector<Mat43> P(s_pal, s_pal + s_npal);
    EyeAnchor n;
    eye_anchor_clear(&n);
    const V3 up = norm(v3(Gd.m[1][0], Gd.m[1][1], Gd.m[1][2])), fwd = norm(v3(Gd.m[2][0], Gd.m[2][1], Gd.m[2][2]));
    if (!eye_anchor_from_world(P, slot, Cd, fwd, up, ww, &n)) {
        eye_log("xfer %s: slot %d doesn't invert, skipped", name, (int)slot);
        return;
    }
    n.set = true, n.has_width = true, n.eyes = r->eyes;
    snprintf(n.how, sizeof n.how, "manual");
    // the round trip: the new anchor as the destination draws it, against the world matrix it was made from
    Mat43 G2;
    eye_world_matrix(n, &G2);
    f32 dpos = 0.0F, dax = 0.0F;
    for (int b = 0; b < 3; b++) dpos = fmaxf(dpos, fabsf(G2.m[3][b] - Gd.m[3][b]));
    for (int a = 0; a < 3; a++)
        for (int b = 0; b < 3; b++) dax = fmaxf(dax, fabsf(G2.m[a][b] - Gd.m[a][b]));
    f32 hh = 0.0F;
    eye_xfer_measure(Cd, ww, &hh, &gap_d);
    // the surface drift around the glasses through the destination's motions (does the slot carry them with the face?)
    f32 drift = 0.0F;
    if (eye_pose(S.m.wait_motion, 0)) {
        const V3 pw = pal_apply(s_pal[slot], v3(n.pos[0], n.pos[1], n.pos[2]));
        eye_slot_near(pw, ww, slot, &drift);
    }
    n.drift = drift;
    *eyefile_put(B.xout, name, NULL) = n;
    B.n_xfer++;
    eye_log("xfer %s %s: glasses (%.3f %.3f %.3f) span %.3f, joint %s (%.3f %.3f %.3f), height %.2f", S.be->game, name, (double)Cd.x, (double)Cd.y, (double)Cd.z, (double)ww,
            j >= 0 ? names[(size_t)j].c_str() : "-", (double)o_d.x, (double)o_d.y, (double)o_d.z, (double)hd);
    eye_log("xfer row %s | ratio %.3f (%s; heights %.3f) | joint %s | slot %d (%s; was %d) | round trip pos %.2g axes %.2g | face gap %s %.2f %s %.2f | drift %.3f",
            name, (double)k, by_joint ? "joint height" : "model height", (double)k_h, j >= 0 ? names[(size_t)j].c_str() : "-", (int)slot, why,
            cur ? (int)cur->slot : -1, (double)dpos, (double)dax, B.games[0]->game, (double)r->gap, S.be->game, (double)gap_d, (double)drift);
}

void eye_batch_process()
{
    EyeBatch &B = EU.batch;
    if (B.xfer) {
        eye_xfer_process();
        return;
    }
    const char *name = S.m.fighter;
    char key[16];
    eye_costume_key(S.m.costume.label, key, sizeof key);
    const bool base = B.ci == 0;
    EyeAnchor *ent = eyefile_get(B.file, name, base ? NULL : key);
    if (getenv("EYE_FACING") && (base || ent || (f32)abs((s32)S.m.rm->nv - (s32)B.nv0) >= 0.03F * (f32)B.nv0)) {   // (a costume of its own model too)
        EyeAnchor fa;
        if (eyefile_resolve(B.file, name, base ? NULL : key, &fa, NULL)) eye_facing_log(name, base ? "" : key, fa);
    }
    if (!base) {   // a costume of its own model: only a differing vertex count counts, and only when detecting
        if (ent && ent->has_reslot && eye_reslot(*ent)) B.n_world++;
        if (ent && ent->has_world) {   // a costume's world placement: converted against its own model
            EyeDet D;
            eye_detect(D, false);
            EyeAnchor use = *ent;
            if (eye_resolve_world(use, D)) {
                *ent = use;
                B.n_world++;
                eye_log("%s %s: world placement converted: slot %d drift %.3f", name, key, (int)use.slot, (double)use.drift);
            }
            return;
        }
        if (B.sheet && !B.detect && eye_review()) {   // (a review: a tile for a costume of its own model or with its own block)
            if (!ent && (f32)abs((s32)S.m.rm->nv - (s32)B.nv0) < 0.03F * (f32)B.nv0) return;   // (a recolour: c00's tile shows it)
            EyeAnchor use;
            if (!eyefile_resolve(B.file, name, key, &use, NULL)) return;
            char l2[56], nm[48];
            int status;
            anchor_label(use, l2, sizeof l2, &status);
            snprintf(nm, sizeof nm, "%s %s%s", name, key, ent ? "" : " (c00's)");
            sheet_tile(use.slot >= 0 ? &use : NULL, nm, l2, status, B.games[B.gi]->game);
            return;
        }
        if (!B.detect || S.m.rm->nv == B.nv0) return;
        if (ent && (!strcmp(ent->how, "manual") || eye_anchor_tweaked(ent))) return;
        EyeDet D;
        eye_detect(D, false);
        if (!D.a.set) return;
        // A model without costume 0's slot (another character on another skeleton: the Koopalings) always gets its own anchor, taking
        // none of costume 0's tweaks. Otherwise a detection away from costume 0's detection, or of another size, is a detection
        // gone wrong more often than another face (Bayonetta's, Corrin's, the Inklings' variants): costume 0's anchor applies.
        const EyeAnchor *b0 = eyefile_get(B.file, name, NULL);
        const bool b0_fits = b0 && b0->slot >= 0 && eye_pose(S.m.wait_motion, 0) && (u32)b0->slot < s_npal;
        bool other_face = false;
        if (b0_fits && B.base_ok) {
            V3 dd = sub(D.C, B.base_C);
            if (sqrtf(dot(dd, dd)) > 0.6F * B.base_w || D.width_w < 0.6F * B.base_w || D.width_w > 1.6F * B.base_w) {
                eye_log("%s %s: variant dropped (anchor %.2f spans from costume 0's detection, width %.3f vs %.3f); costume 0's applies", name, key,
                        (double)(sqrtf(dot(dd, dd)) / B.base_w), (double)D.width_w, (double)B.base_w);
                return;
            }
        } else if (!b0_fits) {
            other_face = true;
        }
        EyeAnchor *e = eyefile_put(B.file, name, key);
        *e = D.a;
        if (eye_bind_game(S.be->game) && eye_bind_level(*e)) snprintf(e->how, sizeof e->how, "%s", D.a.how);   // (eye_bind_game)
        e->no_inherit = other_face;
        B.n_variants++;
        eye_log("%s %s: variant (%u vertices vs %u): slot %d drift %.3f width %.3f eyes %d [%s]", name, key, S.m.rm->nv, B.nv0, (int)D.a.slot, (double)D.a.drift, (double)D.a.width,
                (int)D.a.eyes, D.a.how);
        return;
    }
    B.nv0 = S.m.rm->nv;
    B.n_fighters++;
    if (ent && ent->has_reslot && eye_reslot(*ent)) B.n_world++;   // (written back with the conversions)
    const bool need_det = B.detect || !ent || ent->has_world;
    EyeDet D;
    if (need_det) eye_detect(D, B.detect || !ent);
    B.base_ok = need_det && D.ran && D.a.set;
    if (B.base_ok) B.base_C = D.C, B.base_w = D.width_w;
    EyeAnchor use;
    eye_anchor_clear(&use);
    const char *verdict = "";
    if (ent && (!B.detect || !strcmp(ent->how, "manual") || eye_anchor_tweaked(ent))) {
        use = *ent;
        verdict = B.detect ? "kept (manual or tweaked)" : "from the file";
        if (B.detect) B.n_kept++;
        if (use.has_world && eye_resolve_world(use, D)) {
            EyeAnchor *e = eyefile_put(B.file, name, NULL);
            *e = use;
            B.n_world++;
            verdict = "world placement converted";
        }
    } else {
        use = D.a;
        if (use.set && B.detect && eye_bind_game(S.be->game) && eye_bind_level(use)) {   // (the frame from the bind pose: eye_bind_game)
            snprintf(use.how, sizeof use.how, "%s", D.a.how);
            eye_pose(S.m.wait_motion, 0);
        }
        if (use.set && B.detect) {
            EyeAnchor *e = eyefile_put(B.file, name, NULL);
            *e = use;
        }
        verdict = B.detect ? "detected" : "detected on the fly (no entry)";
    }
    // EYE_STATS=1: how the detection compares with each hand-tuned entry (the facing, the width, the position), to re-measure the
    // detector against the tuning (data/anchors/README.md)
    if (getenv("EYE_STATS") && ent && !strcmp(ent->how, "manual") && D.ran && ent->slot >= 0 && (size_t)ent->slot < D.pal.size()) {
        Mat43 loc, G;
        eye_anchor_matrix(ent, &loc);
        mat43_mul(&G, &D.pal[(size_t)ent->slot], &loc);
        V3 t = flat_up(v3(G.m[2][0], G.m[2][1], G.m[2][2]));
        auto ang = [&](V3 v) {
            v = flat_up(v);
            f32 l = sqrtf(dot(v, v)) * sqrtf(dot(t, t));
            return l < 1e-8F ? -1.0F : acosf(fmaxf(-1.0F, fminf(1.0F, dot(v, t) / l))) * 57.2958F;
        };
        const f32 tw = sqrtf(G.m[0][0] * G.m[0][0] + G.m[0][1] * G.m[0][1] + G.m[0][2] * G.m[0][2]);
        V3 dp = sub(v3(G.m[3][0], G.m[3][1], G.m[3][2]), D.C);
        {
            V3 rt = norm(cross(v3(0, 1, 0), D.fwd));
            eye_log("offstat %s eyes %d right %.2f up %.2f fwd %.2f (widths) truthw/hext-ish %.3f", name, (int)D.eyes, (double)(dot(dp, rt) / tw), (double)(dp.y / tw),
                    (double)(dot(dp, D.fwd) / tw), (double)(tw / fmaxf(D.width_w / 0.38F, 1e-6F)));
        }
        eye_log("truth %s eyes %d det %.0f guess %.0f c3 %.0f nrm %.0f wratio %.2f poserr %.2f", name, (int)D.eyes, (double)ang(D.fwd), (double)ang(D.st_g), (double)ang(D.st_c3),
                (double)ang(D.st_n), (double)(tw / fmaxf(D.width_w, 1e-6F)), (double)(sqrtf(dot(dp, dp)) / fmaxf(tw, 1e-6F)));
    }
    if (use.slot >= 0) {
        if (B.detect || !ent) {
            if (use.eyes == 2) B.n_found++;
            else if (use.eyes == 1) B.n_fallback++, B.fallbacks.push_back(name);
            else B.n_none++, B.nones.push_back(name);
            if (use.drift >= 0.15F) B.high.push_back(std::string(name) + " " + std::to_string(use.drift).substr(0, 5));
        }
        eye_log("%s: slot %d drift %.3f width %.3f eyes %d [%s] %s", name, (int)use.slot, (double)use.drift, (double)use.width, (int)use.eyes, use.how, verdict);
    } else {
        B.n_none++, B.nones.push_back(std::string(name) + " (no slot)");
        eye_log("%s: no anchor", name);
    }
    if (B.sheet) {
        char l2[56];
        int status;
        anchor_label(use, l2, sizeof l2, &status);
        sheet_tile(use.slot >= 0 ? &use : NULL, name, l2, status, B.games[B.gi]->game);
    }
}

// One step of the batch; false when it has to wait for a load (or is done).
bool eye_batch_step()
{
    EyeBatch &B = EU.batch;
    if (!B.on) return false;
    if (B.st == EyeBatch::B_GAME) {
        if (S.job) return false;
        const StudioBackend *be = B.games[B.gi];
        if (!be->available()) {
            SDL_Log("eyeline: %s isn't open", be->game);
            B.gi++;
            if (B.gi >= B.games.size()) B.on = false;
            return B.on;
        }
        if (be != S.be) switch_game(be, NULL, 0);
        else if (!S.nf) switch_game(be, NULL, 0);
        if (S.be != be) {
            B.gi++;
            if (B.gi >= B.games.size()) B.on = false;
            return B.on;
        }
        B.order.clear();
        char want[256];
        snprintf(want, sizeof want, ",%s,", S.args.grid ? S.args.grid : "");
        for (s32 i = 0; i < S.nf; i++) {
            char k[48];
            snprintf(k, sizeof k, ",%s,", S.names[i]);
            if (B.xfer) {   // (the fighters in both games: the source's that the destination has, then the destination's the source gave)
                bool keep = false;
                if (B.gi == 0) {
                    static s32 ndn = -1;
                    static char dnames[MAX_FIGHTERS][32];
                    if (ndn < 0) ndn = B.games[1]->fighters(dnames, MAX_FIGHTERS);
                    for (s32 d = 0; d < ndn && !keep; d++) {
                        char dk[48];
                        snprintf(dk, sizeof dk, ",%s,", dnames[d]);
                        keep = !strcmp(eye_xfer_src_name(dnames[d]), S.names[i]) && (!S.args.grid || !S.args.grid[0] || strstr(want, dk));
                    }
                } else {
                    keep = eye_xfer_src(S.names[i]) != NULL;
                }
                if (keep) B.order.push_back(i);
                continue;
            }
            if (!S.args.grid || !S.args.grid[0] || strstr(want, k)) B.order.push_back(i);
        }
        B.fi = 0, B.ci = 0;
        B.t_game = SDL_GetTicks() / 1000.0;
        char p[760];
        eye_file_path(p, sizeof p, be->game);
        B.file = eyefile_load(p);
        sheet_clear_pages();
        EU.sheet.tiles.clear(), EU.sheet.page = 0;
        const bool part = S.args.grid && S.args.grid[0];
        snprintf(EU.sheet.name, sizeof EU.sheet.name, "%s%s", be->game, part ? "_grid" : "");
        EU.sheet.show = 0;
        B.game_started = true;
        B.st = EyeBatch::B_ISSUE;
        SDL_Log("eyeline: %s: %d fighters, %s%s", be->game, (int)B.order.size(), B.detect ? "detecting" : "sheet from the file", B.sheet ? ", with a contact sheet" : "");
        return true;
    }
    if (B.st == EyeBatch::B_ISSUE) {
        if (S.job) return false;
        if (B.fi >= B.order.size()) {
            eye_batch_finish_game();
            return B.on;
        }
        s32 idx = B.order[B.fi];
        // the costumes of the fighter: costume 0, then (detecting) the official ones
        StudioCostume cos[MAX_COSTUMES];
        s32 nc = S.be->costumes(S.names[idx], cos, MAX_COSTUMES);
        if (B.ci >= nc || (B.ci > 0 && (B.xfer || !(cos[B.ci].label[0] == 'c' && isdigit((unsigned char)cos[B.ci].label[1]))))) {
            B.fi++, B.ci = 0;
            return true;
        }
        if (B.ci > 0 && !B.detect && !eye_review()) {   // (the sheet alone loads a costume only to convert its world placement; a review, all)
            char ck[16];
            eye_costume_key(cos[B.ci].label, ck, sizeof ck);
            const EyeAnchor *ce = eyefile_get(B.file, S.names[idx], ck);
            if (!ce || (!ce->has_world && !ce->has_reslot)) {
                B.ci++;
                return true;
            }
        }
        snprintf(B.want_fighter, sizeof B.want_fighter, "%s", S.names[idx]);
        B.want_slot = cos[B.ci].slot;
        B.err0 = S.load_err;
        S.cur = idx, S.ncos = nc, S.cur_cos = B.ci;
        memcpy(S.cos, cos, sizeof(StudioCostume) * (size_t)nc);
        request_load(S.names[idx], &cos[B.ci], false);
        B.st = EyeBatch::B_WAIT;
        return true;
    }
    // B_WAIT
    pump_loads();
    if (S.job || S.want_load) return false;
    B.st = EyeBatch::B_ISSUE;
    if (S.load_err != B.err0) {
        eye_log("%s costume %d: load failed (%s)", B.want_fighter, (int)B.ci, S.status);
        if (B.ci == 0) B.n_failed++, B.fi++, B.ci = 0;
        else B.ci++;
        return true;
    }
    if (!S.have || strcmp(S.m.fighter, B.want_fighter) || S.m.costume.slot != B.want_slot) {
        eye_log("%s costume %d: not loaded", B.want_fighter, (int)B.ci);
        if (B.ci == 0) B.n_failed++, B.fi++, B.ci = 0;
        else B.ci++;
        return true;
    }
    eye_batch_process();
    B.ci++;
    if (B.ci >= S.ncos) B.fi++, B.ci = 0;
    if (B.fi && B.fi % 15 == 0 && B.ci == 0 && B.detect && B.file) eye_save_file(B.file, B.games[B.gi]->game);
    return true;
}

// Before the frame begins (main.c render): the batch's loads, detections and tiles (the GPU readbacks can't run inside a frame).
void eye_pre_frame()
{
    if (!EU.batch.on) return;
    const f64 t0 = SDL_GetTicks() / 1000.0;
    while (EU.batch.on && eye_batch_step() && SDL_GetTicks() / 1000.0 - t0 < 1.5) {
    }
}
