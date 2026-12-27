// skinsuit.inc — the skin studio's "suit" tab (FRONTEND §3.18 "Suits", data/suits/README.md), included by skinstudio.cpp inside its
// anonymous namespace after skineyeline.inc (it works on the studio's state S and the eyeline's anchors): a fighter's suit regions
// from its skeleton, the shell and its details built at the wait pose (suit.h) and drawn on the pose shown, the cloth hidden, the
// skirt simulated; the tab's panel; the batch (--suit-auto) and the contact sheets (--suit-sheet). Presentation tooling only.

// --- state ---------------------------------------------------------------------------------------------------------------

struct SuitSheetTile { char name[64], l2[120], l3[200]; int status; };

struct SuitModelSig { u32 tris, nd; f32 b[6]; };   // (the shirt sheets: suit_model_sig)

struct SuitBatch {
    bool on, detect;
    std::vector<const StudioBackend *> games;
    size_t gi;
    std::vector<s32> order;
    size_t fi;
    s32 ci, nc;                           // the fighter's costume being done, its costumes
    SuitEntry auto0;                      // costume 0's automatic entry (a costume's own block only where its model's differs)
    bool have_auto0;
    s32 n_costume_blocks, n_costumes;
    enum { B_GAME, B_ISSUE, B_WAIT } st;
    s32 err0;
    char want_fighter[32];
    SuitFile *file;
    s32 n_fighters, n_humanoid, n_band, n_none, n_skirt, n_kept, n_failed;
    std::vector<std::string> bands, nones, skirts;
    f64 t_game;
    std::vector<SuitModelSig> sigs;   // the shirt sheets: the fighter's models drawn so far (a recolour of one is left out)
    s32 n_shirt_tiles, n_dupes;
};

struct SuitSheet {
    MeshTarget *t;
    u32 W, H;
    std::vector<SuitSheetTile> tiles;
    s32 page;
    std::vector<std::string> files;
    std::vector<MeshImage *> imgs;
    std::vector<u32> img_w, img_h;
    s32 show;
    char name[48];
};

struct SuitUi {
    SuitFile *file;
    char file_game[16];
    SuitSets sets;
    bool sets_loaded;
    s32 set;                              // into sets
    bool loaded;                          // the current model's suit is set up
    SuitEntry cur;                        // the entry used (a copy; save writes it)
    bool cur_from_file, cost_override, dirty;
    char note[160];                       // why the batch chose what it chose
    // the skeleton and the classification at the reference pose
    std::vector<char> jname;              // nj x 32
    std::vector<s16> jparent;
    std::vector<u8> jcls, jreg;
    s32 nj, head;
    s32 neck_joint;                       // a head on the chest's joint: its vertices above neck_y are the head's (-1 none)
    f32 neck_y;
    bool topo;                            // classes from the skeleton's shape (a nameless one)
    std::vector<u8> vreg, vcls;           // per vertex
    std::vector<u8> dhide;                // per draw: hidden while suited
    std::vector<u8> shide;                // per palette slot: mostly on cloth joints, collapsed while suited (suit_collapse_slots)
    f32 floor_y, height;
    V3 fwd;
    SuitShellInfo info;
    bool built;
    MeshGpu *shell, *body;                // the shell; the body with the hidden draws left out (NULL: none hidden)
    MeshGpu *shoes;                       // the shoes of a hidden dress (suit_shoes_build; NULL: none)
    SuitSkirt *skirt;
    MeshGpu *skirt_gpu;
    s32 sk_motion;
    f32 sk_frame;
    // the tab
    bool show_suit, colorize, show_frames, show_body;
    char msg[256];
    SuitBatch batch;
    SuitSheet sheet;
    // the shirt sheets (--shirt): the theme's wide rule, the select screen's poses (data/css/portrait_bake.toml)
    bool shirt;
    bool dbox_decal;                      // the decal boxes' renders with the theme's decal tee drawn (--decal-boxes with --shirt: the check)
    u8 shirt_wide;
    BakeSpecs *specs;
};

SuitUi SU;

// (SUIT_SHEET_SCALE=N: tiles N times the size, for close-ups)
u32 kSuitCols = 8, kSuitRows = 2, kSuitTileW = 250, kSuitViewH = 290, kSuitBand = 30, kSuitTileH = 290 * 2 + 30;
u32 kSuitViewW = 250;   // (the shirt sheets: SUIT_SHIRT_VIEWS views side by side in a tile)
#define SUIT_SHIRT_VIEWS 4
void suit_sheet_scale()
{
    const char *e = getenv("SUIT_SHEET_SCALE");
    const f32 k = e && atof(e) > 1.0 ? (f32)atof(e) : 1.0F;
    if (SU.shirt) {   // a tile: the T-pose, the match's idle, the select screen's, the print's close-up; three lines of labels
        kSuitViewW = (u32)(250 * k), kSuitViewH = (u32)(320 * k), kSuitBand = 48;
        kSuitTileW = kSuitViewW * SUIT_SHIRT_VIEWS, kSuitTileH = kSuitViewH + kSuitBand;
        kSuitCols = k >= 2.0F ? 1 : 2, kSuitRows = k >= 2.0F ? 2 : 4;
        return;
    }
    kSuitCols = 8, kSuitRows = 2, kSuitTileW = kSuitViewW = 250, kSuitViewH = 290, kSuitBand = 30, kSuitTileH = 290 * 2 + 30;
    if (k <= 1.0F) return;
    kSuitTileW = kSuitViewW = (u32)(250 * k), kSuitViewH = (u32)(290 * k), kSuitTileH = kSuitViewH * 2 + kSuitBand;
    kSuitCols = k >= 3.0F ? 3 : 4;
}

// --- files ---------------------------------------------------------------------------------------------------------------

const char *suit_dir()
{
    static char d[700];
    if (S.args.suit_dir && S.args.suit_dir[0]) {
        snprintf(d, sizeof d, "%s", S.args.suit_dir);
        return d;
    }
    snprintf(d, sizeof d, "%s", sk_skins_dir());
    size_t n = strlen(d);
    while (n && d[n - 1] == '/') d[--n] = 0;
    char *sl = strrchr(d, '/');
    if (sl) snprintf(sl + 1, sizeof d - (size_t)(sl + 1 - d), "suits");
    else snprintf(d, sizeof d, "suits");
    return d;
}

void suit_file_path(char *p, size_t n, const char *game) { snprintf(p, n, "%s/%s.toml", suit_dir(), game); }

void suit_open_file()
{
    if (SU.file && !strcmp(SU.file_game, S.be->game)) return;
    suitfile_free(SU.file);
    char p[760];
    suit_file_path(p, sizeof p, S.be->game);
    SU.file = suitfile_load(p);
    snprintf(SU.file_game, sizeof SU.file_game, "%s", S.be->game);
}

bool suit_save_file(const SuitFile *f, const char *game)
{
    mkdir(suit_dir(), 0755);
    char p[760];
    suit_file_path(p, sizeof p, game);
    return suitfile_save(f, p);
}

void suit_load_sets()
{
    if (SU.sets_loaded) return;
    char p[760];
    snprintf(p, sizeof p, "%s/sets.toml", suit_dir());
    suit_sets_load(&SU.sets, p);
    SU.sets_loaded = true;
    SU.set = 0;
    const char *want = S.args.suit_set && S.args.suit_set[0] ? S.args.suit_set : "plain";
    for (s32 i = 0; i < SU.sets.n; i++)
        if (!strcmp(SU.sets.set[i].name, want)) SU.set = i;
}

void suit_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void suit_log(const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    SDL_Log("suit: %s", buf);
}

// --- the skeleton and the regions ---------------------------------------------------------------------------------------

const char (*suit_names())[32] { return (const char (*)[32])SU.jname.data(); }

// The joints of a palette slot (at most 4), heaviest first.
s32 suit_slot_joints(u32 slot, u16 *j, f32 *w)
{
    return S.be->slot_joints ? S.be->slot_joints(&S.m, slot, j, w, 4) : 0;
}

// The shown vertices' extent at the pose made (eye_pose): the floor and the height.
void suit_extent(f32 *floor_y, f32 *height, V3 *centre)
{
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
    if (mn.x > mx.x) mn = v3(0, 0, 0), mx = v3(1, 1, 1);
    *floor_y = mn.y, *height = mx.y - mn.y > 1e-4F ? mx.y - mn.y : 1.0F;
    if (centre) *centre = mul(add(mn, mx), 0.5F);
}

// A draw's name in the hide list: its mesh's, "mesh/material" when the mesh has other draws (a body mesh with its cloth in
// it: Smash 4's), "mat:<material>" without a mesh name, else "#<draw>".
void suit_draw_name(u32 dn, char *nm, size_t n)
{
    const char *me = S.m.draw_mesh ? S.m.draw_mesh[dn] : NULL, *ma = S.m.draw_mat ? S.m.draw_mat[dn] : NULL;
    // the mesh's other draws: with another material, with the same (or none: then the draw's place among the mesh's draws, "mesh#k")
    bool other_mat = false, same_mat = false;
    u32 k = 0;
    for (u32 o = 0; me && o < S.m.rm->nd; o++) {
        if (o == dn || !S.m.draw_mesh[o] || strcmp(S.m.draw_mesh[o], me)) continue;
        const bool same = !ma || !S.m.draw_mat[o] || !strcmp(S.m.draw_mat[o], ma);
        if (same) same_mat = true;
        else other_mat = true;
        if (o < dn) k++;
    }
    if (me && !other_mat && !same_mat) snprintf(nm, n, "%s", me);
    else if (me && !same_mat) snprintf(nm, n, "%s/%s", me, ma);
    else if (me) snprintf(nm, n, "%s#%u", me, k);
    else if (ma) {   // (a material several draws share: its k-th draw, "mat:<material>#k")
        u32 km = 0, nm2 = 0;
        for (u32 o = 0; o < S.m.rm->nd; o++)
            if (S.m.draw_mat[o] && !strcmp(S.m.draw_mat[o], ma) && !(S.m.draw_mesh && S.m.draw_mesh[o])) nm2++, km += o < dn;
        if (nm2 > 1) snprintf(nm, n, "mat:%s#%u", ma, km);
        else snprintf(nm, n, "mat:%s", ma);
    } else snprintf(nm, n, "#%u", dn);
}

bool suit_default_skirt(const char *f);

bool suit_label_excluded(u8 lab)
{
    const char *n = lab ? sk_label_name(S.tax, lab) : NULL;
    return n && (!strncmp(n, "eye.", 4) || !strncmp(n, "mouth.", 6) || !strncmp(n, "hair.", 5) || !strncmp(n, "weapon.", 7) ||
                 !strncmp(n, "glow.", 5));
}

bool suit_label_hair(u8 lab)
{
    const char *n = lab ? sk_label_name(S.tax, lab) : NULL;
    return n && !strncmp(n, "hair.", 5);
}

// eye_bind_game's games (SSB64, Melee): the details' frames face the chest's front, the bind pose's +z (every bind pose faces it)
// carried to the wait pose (frame 0) through the slots of the torso's vertices. Their waits turn the chest away from the head (Melee's
// Roy and Captain Falcon show the camera their chest while the face looks ahead), so the face's way put the tie on the chest's side.
// False (SU.fwd kept): no bind pose, or too few torso vertices.
bool suit_chest_facing()
{
    const std::vector<Mat43> W(s_pal, s_pal + s_npal);
    const bool bind = eye_pose(STUDIO_MOTION_REST, 0);
    const std::vector<Mat43> Bp(s_pal, s_pal + s_npal);
    eye_pose(S.m.wait_motion, 0);
    if (!bind || W.size() != Bp.size() || W.empty()) return false;
    std::vector<V3> sd(W.size(), v3(0, 0, 0));
    std::vector<u8> sk(W.size(), 0);   // (per slot: 0 not worked out, 1 done, 2 singular)
    V3 acc = v3(0, 0, 0);
    u32 n = 0;
    const RmModel *rm = S.m.rm;
    for (u32 pi = 0; pi < s_nparts; pi++) {
        const RmPart *pt = &rm->p[s_parts[pi]];
        for (u32 di = 0; di < pt->ndraws; di++) {
            const RmDraw *d = &rm->d[pt->first_draw + di];
            for (u32 i = 0; i < d->count; i++) {
                const RmVertex *vx = &rm->v[d->first + i];
                u16 j[4];
                f32 w[4];
                if (vx->bone >= W.size() || suit_slot_joints(vx->bone, j, w) <= 0 || j[0] >= SU.nj || SU.jcls[j[0]] != SUIT_C_TORSO) continue;
                const u32 sl = vx->bone;
                if (!sk[sl]) {
                    Mat43 inv;
                    sk[sl] = 2;
                    if (mat43_invert(&inv, &Bp[sl])) {
                        const V3 zs = eye_rot(&inv, 0, 0, 1);
                        sd[sl] = flat_up(eye_rot(&W[sl], zs.x, zs.y, zs.z)), sk[sl] = 1;
                    }
                }
                if (sk[sl] == 1) acc = add(acc, sd[sl]), n++;
            }
        }
    }
    if (n < 12 || dot(acc, acc) < 1e-8F * (f32)n * (f32)n) return false;
    const V3 f = norm(acc);
    if (getenv("SUIT_DEBUG"))
        suit_log("%s: the chest faces %.0f degrees (the face %.0f; %u torso vertices)", S.m.fighter, (double)(atan2f(f.x, f.z) * 57.2958F),
                 (double)(atan2f(SU.fwd.x, SU.fwd.z) * 57.2958F), n);
    SU.fwd = f;
    return true;
}

// The skeleton, the head and the joints' classes at the wait pose (frame 0), and the entry from the file or made from them.
// force_auto: the entry made from the classes whatever the file says.
bool suit_classify(bool force_auto)
{
    SU.nj = 0, SU.head = -1, SU.topo = false;
    if (!S.be->bones || !eye_pose(S.m.wait_motion, 0)) return false;
    const s32 nj = S.be->bones(&S.m, NULL, NULL, 0);
    if (nj <= 0) return false;
    SU.jname.assign((size_t)nj * 32, 0), SU.jparent.assign((size_t)nj, -1), SU.jcls.assign((size_t)nj, 0), SU.jreg.assign((size_t)nj, 0);
    S.be->bones(&S.m, (char (*)[32])SU.jname.data(), SU.jparent.data(), nj);
    SU.nj = nj;
    suit_extent(&SU.floor_y, &SU.height, NULL);
    u32 nworld = 0;
    const RmMtx34 *world = S.be->pose_joints ? S.be->pose_joints(&S.m, &nworld) : NULL;
    // the head: the eyeline anchor's slot's heaviest joint; the way the face looks
    SU.fwd = v3(0, 0, 1);
    eye_open_file();
    char key[16];
    eye_costume_key(S.m.costume.label, key, sizeof key);
    EyeAnchor an;
    f32 eye_y = SU.floor_y + 0.8F * SU.height;
    if (eyefile_resolve(EU.file, S.m.fighter, S.cur_cos > 0 ? key : NULL, &an, NULL) && an.slot >= 0 && (u32)an.slot < s_npal) {
        u16 j[4];
        f32 w[4];
        if (suit_slot_joints((u32)an.slot, j, w) > 0 && j[0] < nj) SU.head = j[0];
        V3 p, f;
        f32 ww;
        if (eye_world_frame(an, &p, &f, &ww)) {
            V3 ff = v3(f.x, 0, f.z);
            if (dot(ff, ff) > 1e-6F) SU.fwd = norm(ff);
            eye_y = p.y;
            // the head: the joint most of the vertices around the eyes follow (an anchor's slot can be a blend led by the chest's
            // joint, Melee's envelopes)
            const f32 r = fmaxf(1.5F * ww, 0.06F * SU.height);
            std::vector<u32> votes((size_t)nj, 0);
            const RmModel *rm = S.m.rm;
            for (u32 pi = 0; pi < s_nparts; pi++) {
                const RmPart *pt = &rm->p[s_parts[pi]];
                for (u32 di = 0; di < pt->ndraws; di++) {
                    const RmDraw *d = &rm->d[pt->first_draw + di];
                    for (u32 i = 0; i < d->count; i++) {
                        const f32 *q = S.skinned + (size_t)(d->first + i) * 3;
                        const V3 dd = sub(v3(q[0], q[1], q[2]), p);
                        u16 jj[4];
                        f32 wj[4];
                        const RmVertex *vx = &rm->v[d->first + i];
                        if (dot(dd, dd) < r * r && vx->bone < s_npal && suit_slot_joints(vx->bone, jj, wj) > 0 && jj[0] < nj) votes[jj[0]]++;
                    }
                }
            }
            u32 best = 0;
            for (s32 k = 0; k < nj; k++)
                if (votes[k] > best) best = votes[k], SU.head = k;
        }
    }
    // per joint: its vertices (the heaviest influence's) and their lowest height
    std::vector<u32> vcount((size_t)nj, 0);
    std::vector<f32> vmin((size_t)nj, 1e30F), vmax((size_t)nj, -1e30F), vsum((size_t)nj, 0.0F), vsum3((size_t)nj * 3, 0.0F);
    const RmModel *rm = S.m.rm;
    for (u32 pi = 0; pi < s_nparts; pi++) {
        const RmPart *pt = &rm->p[s_parts[pi]];
        for (u32 di = 0; di < pt->ndraws; di++) {
            const RmDraw *d = &rm->d[pt->first_draw + di];
            for (u32 i = 0; i < d->count; i++) {
                const RmVertex *vx = &rm->v[d->first + i];
                u16 j[4];
                f32 w[4];
                if (vx->bone >= s_npal || suit_slot_joints(vx->bone, j, w) <= 0 || j[0] >= nj) continue;
                const f32 *q = S.skinned + (size_t)(d->first + i) * 3;
                vcount[j[0]]++, vmin[j[0]] = fminf(vmin[j[0]], q[1]), vmax[j[0]] = fmaxf(vmax[j[0]], q[1]), vsum[j[0]] += q[1];
                for (int c = 0; c < 3; c++) vsum3[(size_t)j[0] * 3 + (size_t)c] += q[c];
            }
        }
    }
    if (SU.head < 0) {   // no anchor: the joint whose vertices sit highest (with a few of them)
        f32 best = -1e30F;
        for (s32 j = 0; j < nj; j++)
            if (vcount[j] >= 8 && vsum[j] / (f32)vcount[j] > best) best = vsum[j] / (f32)vcount[j], SU.head = j;
    }
    const s32 named = suit_classes_from_names(suit_names(), SU.jparent.data(), nj, SU.jcls.data());
    bool humanoid = false;
    if (named >= 3) {
        bool arm = false, leg = false, torso = false;
        for (s32 j = 0; j < nj; j++) arm |= SU.jcls[j] == SUIT_C_ARM && vcount[j], leg |= SU.jcls[j] == SUIT_C_LEG && vcount[j], torso |= SU.jcls[j] == SUIT_C_TORSO;
        humanoid = arm && leg && torso;
    } else if (world && nworld >= (u32)nj) {
        std::vector<f32> jpos((size_t)nj * 3);
        for (s32 j = 0; j < nj; j++) jpos[(size_t)j * 3] = world[j].m[0][3], jpos[(size_t)j * 3 + 1] = world[j].m[1][3], jpos[(size_t)j * 3 + 2] = world[j].m[2][3];
        const f32 fw[3] = { SU.fwd.x, 0, SU.fwd.z };
        humanoid = suit_classes_topology(SU.jparent.data(), nj, (const f32(*)[3])jpos.data(), vcount.data(), vmin.data(), (const f32(*)[3])vsum3.data(), SU.head,
                                         SU.floor_y, SU.height, fw, SU.jcls.data());
        SU.topo = true;
    }
    if (getenv("SUIT_DEBUG")) {
        std::string s;
        for (s32 j = 0; j < nj; j++) {   // (the joints with vertices, in lines the log takes)
            if (!vcount[j]) continue;
            s += std::string(&SU.jname[(size_t)j * 32]) + "(" + std::to_string(SU.jparent[j]) + ")=" + kSuitClassName[SU.jcls[j]] + "/" + std::to_string(vcount[j]) + " ";
            if (s.size() > 800) suit_log("%s joints (head %d, named %d): %s", S.m.fighter, (int)SU.head, (int)named, s.c_str()), s.clear();
        }
        if (!s.empty()) suit_log("%s joints (head %d, named %d): %s", S.m.fighter, (int)SU.head, (int)named, s.c_str());
    }
    if (eye_bind_game(S.be->game)) suit_chest_facing();   // (after the classes: the topology reads the face's way)
    // Smash 4: the details' facing is the chest's, not the face's. Every model's bind pose faces +z and a slot's matrix is world x
    // inverse bind, so the torso's vertices' slots carry the bind's +z to where the chest faces in the wait pose; the wait poses turn
    // the head off the chest (by up to ~60 degrees: Jigglypuff, Meta Knight, Wario), and an anchor's facing put ties and buttons on
    // the side (eye_bind_front). The torso's joints' vertices, else (a creature) those of the joint with the most of them.
    if (!strcmp(S.be->game, "sm4sh") && s_npal) {
        s32 big = -1;
        u32 ntorso = 0;
        for (s32 j = 0; j < nj; j++) {
            if (SU.jcls[j] == SUIT_C_TORSO) ntorso += vcount[j];
            if (vcount[j] && (big < 0 || vcount[j] > vcount[big])) big = j;
        }
        V3 acc = v3(0, 0, 0);
        for (u32 pi = 0; pi < s_nparts; pi++) {
            const RmPart *pt = &rm->p[s_parts[pi]];
            for (u32 di = 0; di < pt->ndraws; di++) {
                const RmDraw *d = &rm->d[pt->first_draw + di];
                for (u32 i = 0; i < d->count; i++) {
                    const RmVertex *vx = &rm->v[d->first + i];
                    u16 j[4];
                    f32 w[4];
                    if (vx->bone >= s_npal || suit_slot_joints(vx->bone, j, w) <= 0 || j[0] >= nj) continue;
                    if (ntorso >= 50 ? SU.jcls[j[0]] != SUIT_C_TORSO : (s32)j[0] != big) continue;
                    acc = add(acc, eye_rot(&s_pal[vx->bone], 0, 0, 1));
                }
            }
        }
        const V3 ff = v3(acc.x, 0, acc.z);
        if (dot(ff, ff) > 1e-6F) {
            if (getenv("SUIT_DEBUG"))
                suit_log("%s chest facing: yaw %.0f (the anchor's %.0f)", S.m.fighter, (double)(atan2f(ff.x, ff.z) * 57.2958F), (double)(atan2f(SU.fwd.x, SU.fwd.z) * 57.2958F));
            SU.fwd = norm(ff);
        }
    }
    // a face on the body (Kirby, Jigglypuff: the eyes' joint is the torso's or the hips'): no shirt to put on, a band
    // ... unless the eyes are near the top of that joint's vertices: a head carried on the chest's joint, the face cut off at the neck
    SU.neck_y = 1e30F, SU.neck_joint = -1;
    if (humanoid && SU.head >= 0 && suit_class_region(SU.jcls[SU.head]) != SUIT_R_NONE) {
        const s32 h = SU.head;
        const f32 lo = vmin[h], hi = vmax[h];
        if (vcount[h] && hi > lo && (eye_y - lo) / (hi - lo) > 0.7F) {
            SU.neck_joint = h, SU.neck_y = eye_y - 1.6F * fmaxf(hi - eye_y, 0.04F * SU.height);
        } else {
            humanoid = false;
        }
    }
    // the entry
    suit_open_file();
    SuitEntry e;
    bool own = false;
    const bool have = !force_auto && suitfile_resolve(SU.file, S.m.fighter, S.cur_cos > 0 ? key : NULL, &e, &own);
    SU.cost_override = own && S.cur_cos > 0;
    SU.cur_from_file = have;
    SU.note[0] = 0;
    if (!have) {
        suit_entry_clear(&e);
        if (humanoid) {
            suit_entry_from_classes(&e, suit_names(), SU.jparent.data(), nj, SU.jcls.data());
            snprintf(SU.note, sizeof SU.note, "humanoid: shirt and pants from the %s", SU.topo ? "skeleton's shape (nameless joints)" : "joints' names");
        } else {
            // a creature: a torso band, under the eyes and above the feet
            snprintf(e.body, sizeof e.body, "band");
            e.nshirt = e.npants = e.nnone = 0;
            for (s32 j = 0; j < nj && e.nshirt < SUIT_LIST; j++)
                if (SU.jparent[j] < 0) snprintf(e.shirt[e.nshirt++], 32, "%s", &SU.jname[(size_t)j * 32]);
            const f32 ef = (eye_y - SU.floor_y) / SU.height;
            e.cut_above = fmaxf(0.2F, fminf(0.55F, ef - 0.22F));
            e.cut_below = 0.10F;
            snprintf(SU.note, sizeof SU.note, "band: no arms and legs found in the skeleton (a creature): the body between %.2f and %.2f of its height",
                     (double)e.cut_below, (double)e.cut_above);
        }
        e.skirt = humanoid && suit_default_skirt(S.m.fighter);
        if (e.skirt) snprintf(SU.note + strlen(SU.note), sizeof SU.note - strlen(SU.note), "; skirt (the default list)");
        // the cloth that would poke through: draws mostly on cloth joints (capes, skirts); under a skirt also the draws below the waist
        // mostly on the fighter's own joints (Melee's nameless dress chains)
        std::vector<f32> cloth(rm->nd, 0.0F), tot(rm->nd, 0.0F), other(rm->nd, 0.0F), ysum(rm->nd, 0.0F), body(rm->nd, 0.0F), foot(rm->nd, 0.0F);
        std::vector<u32> vn(rm->nd, 0);
        for (u32 pi = 0; pi < s_nparts; pi++) {
            const RmPart *pt = &rm->p[s_parts[pi]];
            for (u32 di = 0; di < pt->ndraws; di++) {
                const u32 dn = pt->first_draw + di;
                const RmDraw *d = &rm->d[dn];
                for (u32 i = 0; i < d->count; i++) {
                    const RmVertex *vx = &rm->v[d->first + i];
                    u16 j[4];
                    f32 w[4];
                    const s32 n = vx->bone < s_npal ? suit_slot_joints(vx->bone, j, w) : 0;
                    for (s32 k = 0; k < n; k++)
                        if (j[k] < nj)
                            tot[dn] += w[k], cloth[dn] += SU.jcls[j[k]] == SUIT_C_CLOTH ? w[k] : 0.0F, other[dn] += SU.jcls[j[k]] == SUIT_C_OTHER ? w[k] : 0.0F,
                            body[dn] += suit_class_region(SU.jcls[j[k]]) != SUIT_R_NONE ? w[k] : 0.0F, foot[dn] += SU.jcls[j[k]] == SUIT_C_FOOT ? w[k] : 0.0F;
                    ysum[dn] += S.skinned[(size_t)(d->first + i) * 3 + 1], vn[dn]++;
                }
            }
        }
        // (by name, as the list hides: every draw of a mesh together, so a body mesh with a cape in it isn't taken for the cape)
        struct Agg { std::string name; f32 tot, cloth, other, ysum, body, foot; u32 n; };
        std::vector<Agg> agg;
        for (u32 dn = 0; dn < rm->nd; dn++) {
            if (!vn[dn]) continue;
            char nm[SUIT_NAME];
            suit_draw_name(dn, nm, sizeof nm);
            Agg *a = NULL;
            for (Agg &x : agg)
                if (x.name == nm) a = &x;
            if (!a) agg.push_back(Agg{ nm, 0, 0, 0, 0, 0, 0, 0 }), a = &agg.back();
            a->tot += tot[dn], a->cloth += cloth[dn], a->other += other[dn], a->ysum += ysum[dn], a->body += body[dn], a->foot += foot[dn], a->n += vn[dn];
        }
        for (const Agg &a : agg) {
            if (getenv("SUIT_DEBUG"))
                suit_log("  draw %s: cloth %.2f other %.2f mean height %.2f", a.name.c_str(), (double)(a.cloth / fmaxf(a.tot, 1e-6F)), (double)(a.other / fmaxf(a.tot, 1e-6F)),
                         (double)((a.ysum / (f32)a.n - SU.floor_y) / SU.height));
            if (e.nhide >= SUIT_LIST) break;
            const bool skirtish = e.skirt && a.ysum / (f32)a.n < SU.floor_y + 0.5F * SU.height && a.cloth + a.other >= 0.15F * a.tot;   // (a dress: partly on its chains)
            // (a coat with its flaps' roots in its own draw: the shell covers the coat, and the flaps' roots, cloth, would hang out of
            // it in spikes; Melee's Ice Climbers)
            const bool fringed = a.cloth >= 0.05F * a.tot && a.cloth + a.body >= 0.95F * a.tot;
            if (a.tot <= 0 || (a.cloth < 0.4F * a.tot && !skirtish && !fringed)) continue;
            snprintf(e.hide[e.nhide++], SUIT_NAME, "%s", a.name.c_str());
        }
    }
    SU.cur = e;
    return true;
}

// The per-vertex regions and classes and the hidden draws from the entry (after suit_classify; the wait pose made).
void suit_regions()
{
    const RmModel *rm = S.m.rm;
    const s32 nj = SU.nj;
    SU.vreg.assign(rm->nv, SUIT_R_NONE), SU.vcls.assign(rm->nv, SUIT_C_OTHER), SU.dhide.assign(rm->nd, 0), SU.shide.assign(s_npal, 0);
    if (nj <= 0) return;
    // the cloth taken off by the palette: the slots mostly on cloth joints (a cape in the body's own draw: Marth's, Ganondorf's)
    if (!SU.cur.keep_cloth && strcmp(SU.cur.body, "none"))
        for (u32 sl = 0; sl < s_npal; sl++) {
            u16 j[4];
            f32 w[4], tot = 0, cl = 0;
            const s32 n = suit_slot_joints(sl, j, w);
            for (s32 k = 0; k < n; k++)
                if (j[k] < nj) tot += w[k], cl += SU.jcls[j[k]] == SUIT_C_CLOTH ? w[k] : 0.0F;
            // (a quarter is enough: a flap's vertices blended toward the legs (Ultimate's Link's and Marth's tunic panels) would
            // stay and pull the collapsed ones into spikes; a body vertex taken with them is under the shell, drawn unpulled)
            SU.shide[sl] = tot > 0 && cl >= 0.25F * tot;
        }
    if (getenv("SUIT_DEBUG")) {
        u32 nc = 0;
        for (u8 x : SU.shide) nc += x;
        suit_log("%s: %u of %u palette slots on cloth (collapsed while suited)", S.m.fighter, nc, s_npal);
        for (u32 dn = 0; dn < rm->nd; dn++) {
            u32 a = 0, c = 0, o = 0, mx = 0;
            for (u32 i = 0; i < rm->d[dn].count; i++) {
                const u32 b = rm->v[rm->d[dn].first + i].bone;
                a++, c += b < s_npal && SU.shide[b], o += b >= s_npal, mx = b > mx ? b : mx;
            }
            char nm[SUIT_NAME];
            suit_draw_name(dn, nm, sizeof nm);
            if (c || o) suit_log("  draw %u %s: %u of %u vertices on collapsed slots, %u past the palette (max %u)", dn, nm, c, a, o, mx);
        }
    }
    suit_joint_regions(&SU.cur, suit_names(), SU.jparent.data(), nj, SU.jreg.data());
    const bool band = !strcmp(SU.cur.body, "band"), none = !strcmp(SU.cur.body, "none");
    // the hidden draws
    for (u32 dn = 0; dn < rm->nd; dn++) {
        char nm[SUIT_NAME];
        suit_draw_name(dn, nm, sizeof nm);
        for (s32 k = 0; k < SU.cur.nhide; k++)
            if (!strcmp(SU.cur.hide[k], nm)) SU.dhide[dn] = 1;
        // (a shadow: never shelled, still drawn). The labeller skips more than shadows (Melee's draws also in a low-detail set,
        // Melee's Samus's leg plates; SSB64's lit white draws, Yoshi's), so a skipped draw is a shadow only when it is flat (Brawl's
        // "kage", spread on the floor)
        if (!draw_used(&S.m, dn) && !(S.m.draw_flat && S.m.draw_flat[dn])) {
            f32 lo = 1e30F, hi = -1e30F;
            for (u32 i = 0; i < rm->d[dn].count; i++) {
                const RmVertex *vx = &rm->v[rm->d[dn].first + i];
                if (vx->bone >= s_npal) continue;
                const Mat43 *m = &s_pal[vx->bone];
                const f32 y = vx->pos[0] * m->m[0][1] + vx->pos[1] * m->m[1][1] + vx->pos[2] * m->m[2][1] + m->m[3][1];
                lo = fminf(lo, y), hi = fmaxf(hi, y);
            }
            if (!rm->d[dn].count || hi - lo < 0.05F * SU.height) SU.dhide[dn] |= 2;
        }
    }
    // the slots' votes, cached
    std::vector<u8> sreg(s_npal, 255), scls(s_npal, 255);
    auto slot_vote = [&](u32 slot) {
        if (sreg[slot] != 255) return;
        u16 j[4];
        f32 w[4];
        const s32 n = suit_slot_joints(slot, j, w);
        f32 rw[SUIT_REGIONS] = { 0, 0, 0 }, cw[SUIT_CLASSES] = { 0 };
        for (s32 k = 0; k < n; k++)
            if (j[k] < nj) rw[SU.jreg[j[k]]] += w[k], cw[SU.jcls[j[k]]] += w[k];
        u8 br = 0, bc = 0;
        for (int r = 1; r < SUIT_REGIONS; r++)
            if (rw[r] > rw[br]) br = (u8)r;
        for (int c = 1; c < SUIT_CLASSES; c++)
            if (cw[c] > cw[bc]) bc = (u8)c;
        sreg[slot] = br, scls[slot] = bc;
    };
    const f32 ya = SU.cur.cut_above > 0 ? SU.floor_y + SU.cur.cut_above * SU.height : 1e30F;
    const f32 yb = SU.cur.cut_below > 0 ? SU.floor_y + SU.cur.cut_below * SU.height : -1e30F;
    // every part, shown at the wait pose or not (a body the motions swap in: Kirby's, Jigglypuff's; suit_all_parts), its heights
    // through the wait pose's palette
    auto ypos = [&](u32 v) {
        const RmVertex *vx = &rm->v[v];
        const Mat43 *m = &s_pal[vx->bone];
        return vx->pos[0] * m->m[0][1] + vx->pos[1] * m->m[1][1] + vx->pos[2] * m->m[2][1] + m->m[3][1];
    };
    for (u32 pi = 0; pi < rm->np; pi++) {
        const RmPart *pt = &rm->p[pi];
        for (u32 di = 0; di < pt->ndraws; di++) {
            const u32 dn = pt->first_draw + di;
            const RmDraw *d = &rm->d[dn];
            for (u32 i = 0; i < d->count; i++) {
                const u32 v = d->first + i;
                const RmVertex *vx = &rm->v[v];
                if (vx->bone >= s_npal) continue;
                slot_vote(vx->bone);
                SU.vcls[v] = scls[vx->bone];
                u8 r = sreg[vx->bone];
                const f32 y = rm->v[v].bone < s_npal ? ypos(v) : 0.0F;
                if (band) r = (scls[vx->bone] == SUIT_C_HAND || scls[vx->bone] == SUIT_C_FOOT) ? SUIT_R_NONE : SUIT_R_SHIRT;
                if (SU.neck_joint >= 0 && y > SU.neck_y) {   // (the face on the chest's joint)
                    u16 jj[4];
                    f32 ww[4];
                    if (suit_slot_joints(vx->bone, jj, ww) > 0 && jj[0] == SU.neck_joint) r = SUIT_R_NONE, SU.vcls[v] = SUIT_C_HEAD;
                }
                if (none || (!band && (y > ya + 0.06F * SU.height || y < yb - 0.06F * SU.height))) r = SUIT_R_NONE;   // (the shell is cut exactly at the planes)
                if (band && r == SUIT_R_SHIRT) SU.vcls[v] = SUIT_C_TORSO;
                SU.vreg[v] = r;
            }
            // the labels: eyes, mouths, hair, weapons and glows are never cloth; a top's or a bottom's cloth on the hand's or the foot's
            // joints is the sleeve's or the trouser leg's cuff (Mario's rolled-up jeans)
            // ... except "hair" on a draw mostly on the torso's and limbs' joints: hair hangs from the head on its own joints, so that is
            // a texture the labels took for hair (Melee's Samus: her orange armour)
            u32 nbody = 0;
            for (u32 i = 0; i < d->count; i++) {
                const u8 c = SU.vcls[d->first + i];
                nbody += c == SUIT_C_TORSO || c == SUIT_C_ARM || c == SUIT_C_HIP || c == SUIT_C_LEG;
            }
            const bool body_draw = d->count && nbody * 2 > d->count;
            if (S.m.labels && S.cells_ok && !band && !none)
                for (u32 i = 0; i + 2 < d->count; i += 3) {
                    const u8 lab = eye_tri_label(dn, i);
                    if (body_draw && suit_label_hair(lab) && i == 0 && getenv("SUIT_DEBUG")) suit_log("  draw %u: hair label on the body's joints (kept)", dn);
                    if (suit_label_excluded(lab) && !(body_draw && suit_label_hair(lab))) {
                        for (int k = 0; k < 3; k++) SU.vreg[d->first + i + (u32)k] = SUIT_R_NONE;
                        continue;
                    }
                    const char *ln = lab ? sk_label_name(S.tax, lab) : NULL;
                    if (!ln) continue;
                    const bool top = !strcmp(ln, "clothing.top") || !strcmp(ln, "clothing.outer"), bottom = !strcmp(ln, "clothing.bottom");
                    for (int k = 0; k < 3; k++) {
                        const u32 v = d->first + i + (u32)k;
                        const f32 y = rm->v[v].bone < s_npal ? ypos(v) : 0.0F;
                        if (top && SU.vcls[v] == SUIT_C_HAND) SU.vreg[v] = SUIT_R_SHIRT, SU.vcls[v] = SUIT_C_ARM;
                        const bool shoe = !strcmp(ln, "clothing.shoes") || !strncmp(ln, "skin.", 5) || !strncmp(ln, "body.", 5);
                        if (SU.vcls[v] == SUIT_C_FOOT && !shoe && (bottom ? y > SU.floor_y + 0.03F * SU.height : y > SU.floor_y + 0.075F * SU.height))
                            SU.vreg[v] = SUIT_R_PANTS, SU.vcls[v] = SUIT_C_LEG;   // (a trouser leg over the ankle)
                    }
                }
        }
    }
    // the bare draws (`bare`): drawn, never shelled (SSB64's Link's shield, on the torso's joint)
    for (u32 dn = 0; dn < rm->nd && SU.cur.nbare; dn++) {
        char nm[SUIT_NAME];
        suit_draw_name(dn, nm, sizeof nm);
        for (s32 k = 0; k < SU.cur.nbare; k++)
            if (!strcmp(SU.cur.bare[k], nm))
                for (u32 i = 0; i < rm->d[dn].count; i++) SU.vreg[rm->d[dn].first + i] = SUIT_R_NONE;
    }
    // the shoes of a hidden dress (Ultimate's Peach, Zelda: the shoes are in the dress's draw): kept (suit_shoes_build). A boot is
    // more than the foot: the dress's vertices on the legs alone (no weight on a cloth joint: not a panel blended toward the legs)
    // below the knees are the boots' shafts (Ultimate's Zelda), taken as the feet's
    if (!band && !none)
        for (u32 dn = 0; dn < rm->nd; dn++) {
            if (!(SU.dhide[dn] & 1)) continue;
            for (u32 i = 0; i < rm->d[dn].count; i++) {
                const u32 v = rm->d[dn].first + i;
                if (SU.vcls[v] != SUIT_C_LEG || rm->v[v].bone >= s_npal || ypos(v) > SU.floor_y + 0.3F * SU.height) continue;
                u16 j[4];
                f32 w[4];
                const s32 n = suit_slot_joints(rm->v[v].bone, j, w);
                bool cloth = false;
                for (s32 k = 0; k < n; k++) cloth |= j[k] < nj && SU.jcls[j[k]] == SUIT_C_CLOTH && w[k] > 0.0F;
                if (!cloth) SU.vcls[v] = SUIT_C_FOOT;
            }
        }
    for (u32 dn = 0; dn < rm->nd; dn++) {
        if (!(SU.dhide[dn] & 1) || band || none) continue;
        u32 nf = 0;
        for (u32 i = 0; i < rm->d[dn].count; i++) nf += SU.vcls[rm->d[dn].first + i] == SUIT_C_FOOT;
        if (rm->d[dn].count && nf * 50 >= rm->d[dn].count) SU.dhide[dn] |= 4;
    }
    if (getenv("SUIT_DEBUG_DRAWS"))
        for (u32 dn = 0; dn < rm->nd; dn++) {
            u32 r[SUIT_REGIONS] = { 0, 0, 0 }, c[SUIT_CLASSES] = { 0 }, j0 = 0, nj0 = 0, jh[256] = { 0 };
            for (u32 i = 0; i < rm->d[dn].count; i++) {
                const u32 v = rm->d[dn].first + i;
                r[SU.vreg[v]]++, c[SU.vcls[v]]++;
                u16 jj[4];
                f32 ww[4];
                s32 nn = 0;
                if (rm->v[v].bone < s_npal && (nn = suit_slot_joints(rm->v[v].bone, jj, ww)) > 0) j0 = jj[0], nj0++;
                if (nn > 0 && jj[0] < 256 && SU.vreg[v] == SUIT_R_NONE) jh[jj[0]]++;
                if (i == 0)
                    for (s32 k = 0; k < nn; k++)
                        suit_log("dbg   slot %u joint %u w %.2f reg %d cls %d", rm->v[v].bone, jj[k], (double)ww[k], jj[k] < nj ? SU.jreg[jj[k]] : -1,
                                 jj[k] < nj ? SU.jcls[jj[k]] : -1);
            }
            char nm[SUIT_NAME];
            suit_draw_name(dn, nm, sizeof nm);
            std::string cs = "joints ";
            for (int k = 0; k < 256; k++)
                if (jh[k]) cs += std::to_string(k) + ":" + std::to_string(jh[k]) + " ";
            for (int k = 0; k < SUIT_CLASSES; k++)
                if (c[k]) cs += std::string(kSuitClassName[k]) + ":" + std::to_string(c[k]) + " ";
            bool shown = false;
            for (u32 pi = 0; pi < s_nparts; pi++) {
                const RmPart *pt = &rm->p[s_parts[pi]];
                shown |= dn >= pt->first_draw && dn < pt->first_draw + pt->ndraws;
            }
            cs += shown ? "SHOWN " : "";
            const u8 lab0 = S.m.labels && S.cells_ok && rm->d[dn].count >= 3 ? eye_tri_label(dn, 0) : 0;
            suit_log("dbg draw %u %s hide %d: none %u shirt %u pants %u | %s| last joint %u (%u with joints) label %s", dn, nm, (int)SU.dhide[dn], r[0], r[1],
                     r[2], cs.c_str(), j0, nj0, lab0 ? sk_label_name(S.tax, lab0) : "-");
            // the triangles' labels: per label, the triangles in the regions and those left out on the body's joints (trim, a belt)
            if (S.m.labels && S.cells_ok) {
                u32 lin[256] = { 0 }, lout[256] = { 0 };
                for (u32 i = 0; i + 2 < rm->d[dn].count; i += 3) {
                    const u8 lab = eye_tri_label(dn, i);
                    u32 nin = 0, nbody = 0;
                    for (int k = 0; k < 3; k++) {
                        const u32 v = rm->d[dn].first + i + (u32)k;
                        const u8 c = SU.vcls[v];
                        nin += SU.vreg[v] != SUIT_R_NONE;
                        nbody += c == SUIT_C_TORSO || c == SUIT_C_ARM || c == SUIT_C_HIP || c == SUIT_C_LEG;
                    }
                    if (nin >= 2) lin[lab]++;
                    else if (nbody >= 2) lout[lab]++;
                }
                std::string ls;
                for (int k = 0; k < 256; k++)
                    if (lin[k] || lout[k])
                        ls += std::string(k ? sk_label_name(S.tax, (u8)k) : "-") + " " + std::to_string(lin[k]) + "/" + std::to_string(lout[k]) + " ";
                suit_log("dbg   labels (in / out on the body): %s", ls.c_str());
            }
        }
}

// The arms' wrists and elbows (world, the pose made): a hand joint's position and its arm parent's.
s32 suit_arms(f32 (*arm)[2][3])
{
    u32 nworld = 0;
    const RmMtx34 *world = S.be->pose_joints ? S.be->pose_joints(&S.m, &nworld) : NULL;
    if (!world) return 0;
    s32 n = 0;
    for (s32 j = 0; j < SU.nj && n < 2 && (u32)j < nworld; j++) {
        const s32 p = SU.jparent[j];
        if (SU.jcls[j] != SUIT_C_HAND || p < 0 || SU.jcls[p] != SUIT_C_ARM) continue;
        // the elbow: up the arm until the joint is apart from the wrist
        s32 e = p;
        V3 W = v3(world[j].m[0][3], world[j].m[1][3], world[j].m[2][3]);
        for (int g = 0; g < 6 && e >= 0 && SU.jcls[e] == SUIT_C_ARM; g++) {
            V3 E = v3(world[e].m[0][3], world[e].m[1][3], world[e].m[2][3]);
            if (sqrtf(dot(sub(E, W), sub(E, W))) > 0.06F * SU.height) break;
            e = SU.jparent[e];
        }
        if (e < 0) continue;
        arm[n][0][0] = W.x, arm[n][0][1] = W.y, arm[n][0][2] = W.z;
        arm[n][1][0] = world[e].m[0][3], arm[n][1][1] = world[e].m[1][3], arm[n][1][2] = world[e].m[2][3];
        n++;
    }
    return n;
}

void suit_free_built()
{
    mesh_destroy(SU.shell), mesh_destroy(SU.body), mesh_destroy(SU.skirt_gpu), mesh_destroy(SU.shoes);
    SU.shell = SU.body = SU.skirt_gpu = SU.shoes = NULL;
    suit_skirt_free(SU.skirt);
    SU.skirt = NULL;
    SU.built = false;
}

void suit_upload_ready(MeshGpu *g, const RmModel *rm)
{
    (void)g;
    mesh_programs_want(rm);
    mesh_programs_want_target(rm);
    mesh_programs_pump(3000.0);
}

// The regions bake for the match (suit.h SuitBake, suitdraw.h): <cache>/suits/<game>/<fighter>.s<slot>.bin, or `to` (the prop studio's
// edits before they are saved: a scratch file of its own).
void suit_write_bake(const SuitShellIn &in, const char *to = NULL)
{
    char p[900];
    if (to && to[0]) snprintf(p, sizeof p, "%s", to);
    else if (!suitdraw_bake_path(p, sizeof p, S.be->game, S.m.fighter, S.m.costume.slot, true)) return;
    SuitBake b;
    memset(&b, 0, sizeof b);
    const RmModel *rm = S.m.rm;
    b.nv = rm->nv, b.nd = rm->nd, b.np = rm->np, b.npal = s_npal, b.nj = SU.nj;
    b.entry_hash = suit_entry_hash(&SU.cur);
    b.vreg = SU.vreg.data(), b.vcls = SU.vcls.data(), b.dhide = SU.dhide.data(), b.jcls = SU.jcls.data();
    std::vector<u8> sh(s_npal, 0);
    for (u32 i = 0; i < s_npal && i < SU.shide.size(); i++) sh[i] = SU.shide[i];
    b.shide = sh.data();
    b.floor_y = SU.floor_y, b.height = SU.height, b.fwd[0] = SU.fwd.x, b.fwd[1] = 0, b.fwd[2] = SU.fwd.z;
    b.cut_above_y = in.cut_above_y, b.cut_below_y = in.cut_below_y;
    b.narms = in.narms;
    memcpy(b.arm, in.arm, sizeof b.arm);
    if (!suit_bake_save(p, &b)) suit_log("couldn't write %s", p);
}

// The shell, the body without its hidden draws and the skirt, at the wait pose (frame 0).
void suit_build()
{
    suit_free_built();
    // the bind pose's palette, for the details' facing by the torso's own front (suit_body_facing: Brawl)
    std::vector<Mat43> rest;
    const bool body_face = suit_body_facing_game(S.be->game);
    if (S.have && SU.nj > 0 && (body_face || getenv("SUIT_DEBUG")) && eye_pose(STUDIO_MOTION_REST, 0)) rest.assign(s_pal, s_pal + s_npal);
    if (!S.have || SU.nj <= 0 || !eye_pose(S.m.wait_motion, 0)) return;
    suit_load_sets();
    const SuitSet *set = &SU.sets.set[SU.set < SU.sets.n ? SU.set : 0];
    SuitShellIn in;
    memset(&in, 0, sizeof in);
    std::vector<u32> allp(S.m.rm->np);   // (every part: a body the motions swap in gets its shell too; drawn with the parts shown)
    for (u32 p = 0; p < S.m.rm->np; p++) allp[p] = p;
    in.rm = S.m.rm, in.parts = allp.data(), in.nparts = (u32)allp.size(), in.pal = s_pal, in.npal = s_npal;
    std::vector<u8> shown(S.m.rm->np, 0);
    for (u32 i = 0; i < s_nparts; i++)
        if (s_parts[i] < S.m.rm->np) shown[s_parts[i]] = 1;
    in.part_shown = shown.data();
    in.vregion = SU.vreg.data(), in.vclass = SU.vcls.data();
    std::vector<u8> not_shelled(S.m.rm->nd, 0);   // (the hidden cloth is shelled where it isn't cloth: a dress's bodice; the body draw hides it)
    for (u32 d = 0; d < S.m.rm->nd; d++) not_shelled[d] = (SU.dhide[d] & 2) != 0;
    in.draw_hidden = not_shelled.data();
    in.cut_above_y = SU.cur.cut_above > 0 ? SU.floor_y + SU.cur.cut_above * SU.height : 1e30F;
    in.cut_below_y = SU.cur.cut_below > 0 ? SU.floor_y + SU.cur.cut_below * SU.height : -1e30F;
    in.floor_y = SU.floor_y, in.height = SU.height;
    in.fwd[0] = SU.fwd.x, in.fwd[1] = 0, in.fwd[2] = SU.fwd.z;
    suit_facing_turn(&SU.cur, in.fwd);
    if (body_face && rest.size() == s_npal) in.fwd_body = suit_body_facing(S.m.rm, s_pal, rest.data(), s_npal, SU.vcls.data(), in.fwd);
    if (getenv("SUIT_DEBUG")) {
        f32 bf[3];
        if (!rest.empty() && rest.size() == s_npal && suit_body_facing(S.m.rm, s_pal, rest.data(), s_npal, SU.vcls.data(), bf))
            suit_log("%s c%02d facing: the face's (%.2f %.2f), the torso's (%.2f %.2f), %.0f degrees apart", S.m.fighter, S.cur_cos, (double)SU.fwd.x, (double)SU.fwd.z,
                     (double)bf[0], (double)bf[2], (double)(acosf(fminf(fmaxf(SU.fwd.x * bf[0] + SU.fwd.z * bf[2], -1.0F), 1.0F)) * 57.2958F));
    }
    in.offset = (SU.cur.offset > 0 ? SU.cur.offset : SU.sets.tuning.offset > 0 ? SU.sets.tuning.offset : SUIT_OFFSET_DEFAULT) * SU.height;
    in.smooth = SU.cur.smooth >= 0 ? SU.cur.smooth : SU.sets.tuning.smooth >= 0 ? SU.sets.tuning.smooth : SUIT_SMOOTH_DEFAULT;
    in.cover = SU.sets.tuning.cover;
    in.pants = !SU.cur.skirt;
    in.colorize = SU.colorize;
    memcpy(in.color, set->color, 3);
    u8 *img[SUIT_DECALS] = { 0 };
    for (int s = 0; s < SUIT_DECALS; s++) {
        memcpy(in.decal_tweak[s], SU.cur.decal[s], sizeof in.decal_tweak[s]);
        if (!set->file[s][0]) continue;
        char p[900];
        snprintf(p, sizeof p, "%s/details/%s", suit_dir(), set->file[s]);
        img[s] = suit_detail_load(p, s, &in.decal_w[s], &in.decal_h[s]);
        if (!img[s]) suit_log("%s: can't read %s", kSuitDecalName[s], p);
        in.decal_rgba[s] = img[s];
    }
    in.narms = suit_arms(in.arm);
    RmModel rm;
    SU.built = suit_shell_build(&in, &rm, &SU.info);
    if (SU.built) {
        SU.shell = mesh_upload(&rm);
        suit_upload_ready(SU.shell, &rm);
    }
    rm_free(&rm);
    // the body without the hidden draws
    bool any = false;
    for (u32 d = 0; d < S.m.rm->nd; d++) any |= (SU.dhide[d] & 1) != 0;
    if (any) {
        RmModel cp = *S.m.rm;
        cp.d = (RmDraw *)malloc(sizeof(RmDraw) * (S.m.rm->nd ? S.m.rm->nd : 1));
        memcpy(cp.d, S.m.rm->d, sizeof(RmDraw) * S.m.rm->nd);
        for (u32 d = 0; d < cp.nd; d++)
            if (SU.dhide[d] & 1) cp.d[d].count = 0;
        SU.body = mesh_upload(&cp);
        free(cp.d);
        RmModel sh;
        if (suit_shoes_build(S.m.rm, SU.dhide.data(), SU.vcls.data(), &sh)) {
            SU.shoes = mesh_upload(&sh);
            suit_upload_ready(SU.shoes, &sh);
            rm_free(&sh);
        }
    }
    // the skirt
    u32 nworld = 0;
    const RmMtx34 *world = S.be->pose_joints ? S.be->pose_joints(&S.m, &nworld) : NULL;
    SuitSkirtDesc d;
    if (SU.cur.skirt && world && SU.built &&
        suit_skirt_desc(SU.jcls.data(), SU.jparent.data(), SU.nj, world, nworld, &SU.info, SU.floor_y, SU.height, in.offset, &d)) {
        suit_skirt_tune(&d, &SU.sets.tuning);
        SU.skirt = suit_skirt_new(&d, world, nworld);
        if (SU.skirt) {
            u8 *hem = NULL;
            s32 hw = 0, hh = 0;
            if (set->file[SUIT_D_SKIRT_HEM][0]) {
                char p[900];
                snprintf(p, sizeof p, "%s/details/%s", suit_dir(), set->file[SUIT_D_SKIRT_HEM]);
                hem = suit_detail_load(p, SUIT_D_SKIRT_HEM, &hw, &hh);
            }
            RmModel sk;
            suit_skirt_build(SU.skirt, &sk, SU.colorize ? (const u8[3]){ 230, 120, 200 } : set->color, hem, hw, hh);
            SU.skirt_gpu = mesh_upload(&sk);
            suit_upload_ready(SU.skirt_gpu, &sk);
            rm_free(&sk);
            free(hem);
            suit_skirt_step(SU.skirt, world, nworld, SU.floor_y, true);
            for (int i = 0; i < 90; i++) suit_skirt_step(SU.skirt, world, nworld, SU.floor_y, false);
            SU.sk_motion = S.m.wait_motion, SU.sk_frame = 0;
        } else {
            suit_log("%s: no skirt (no hips found)", S.m.fighter);
        }
    }
    for (int s = 0; s < SUIT_DECALS; s++) free(img[s]);
    suit_write_bake(in);
    snprintf(SU.msg, sizeof SU.msg, "%u of %u triangles shelled (%u lip), %u points; waist %.2f; details %u/%u/%u/%u/%u", SU.info.tris_shell, SU.info.tris_in,
             SU.info.tris_lip, SU.info.points_shell, (double)((SU.info.waist_y - SU.floor_y) / SU.height), SU.info.tris_decal[0], SU.info.tris_decal[1],
             SU.info.tris_decal[2], SU.info.tris_decal[3], SU.info.tris_decal[4]);
}

// The regions bake from the regions made (suit_regions, the wait pose made) without the tab's own shell (the prop studio: its edits'
// bake into a scratch file, `to`; NULL the cache's): the cuts and the arms as suit_build takes them.
void suit_write_bake_only(const char *to)
{
    if (!S.have || SU.nj <= 0 || !eye_pose(S.m.wait_motion, 0)) return;
    SuitShellIn in;
    memset(&in, 0, sizeof in);
    in.cut_above_y = SU.cur.cut_above > 0 ? SU.floor_y + SU.cur.cut_above * SU.height : 1e30F;
    in.cut_below_y = SU.cur.cut_below > 0 ? SU.floor_y + SU.cur.cut_below * SU.height : -1e30F;
    in.narms = suit_arms(in.arm);
    suit_write_bake(in, to);
}

// The skirt brought to the pose shown: a step when the frame moved a little forward, else settled from rest there.
void suit_skirt_follow()
{
    if (!SU.skirt) return;
    u32 nworld = 0;
    const RmMtx34 *world = S.be->pose_joints ? S.be->pose_joints(&S.m, &nworld) : NULL;
    if (!world) return;
    const bool step = SU.sk_motion == S.motion && S.frame > SU.sk_frame && S.frame - SU.sk_frame < 3.0F;
    if (SU.sk_motion == S.motion && S.frame == SU.sk_frame) return;
    if (step) suit_skirt_step(SU.skirt, world, nworld, SU.floor_y, false);
    else {
        suit_skirt_step(SU.skirt, world, nworld, SU.floor_y, true);
        for (int i = 0; i < 60; i++) suit_skirt_step(SU.skirt, world, nworld, SU.floor_y, false);
    }
    SU.sk_motion = S.motion, SU.sk_frame = S.frame;
}

// The suited fighter at the pose made (pose_now): the body (its hidden draws left out), the shell, the skirt.
void suit_draw(const MeshView *v)
{
    mesh_set_recolor(NULL, 0);
    if (!SU.show_suit || !SU.built) {
        mesh_draw(S.gpu, s_parts, s_nparts, s_pal, s_npal, v);
        return;
    }
    if (SU.show_body) {
        static std::vector<Mat43> cp;
        cp.resize(s_npal ? s_npal : 1);
        const bool coll = SU.shide.size() >= s_npal;
        static std::vector<f32> cen;
        static std::vector<u32> lead;
        if (coll) {
            cen.resize((size_t)s_npal * 3 + 3), suit_slot_centres(S.m.rm, s_npal, (f32(*)[3])cen.data());
            lead.resize((size_t)s_npal + 1), suit_slot_leads(S.m.rm, s_npal, SU.shide.data(), lead.data());
        }
        mesh_draw(SU.body ? SU.body : S.gpu, s_parts, s_nparts,
                  coll ? suit_collapse_slots(s_pal, s_npal, SU.shide.data(), (const f32(*)[3])cen.data(), lead.data(), cp.data()) : s_pal,
                  s_npal, v);
        if (SU.shoes) mesh_draw(SU.shoes, s_parts, s_nparts, s_pal, s_npal, v);   // (the hidden dress's shoes)
    }
    if (SU.shell) mesh_draw(SU.shell, s_parts, s_nparts, s_pal, s_npal, v);
    if (SU.skirt && SU.skirt_gpu) {
        static Mat43 spal[(SUIT_SKIRT_CHAINS + 1) * (SUIT_SKIRT_SEGS + 1)];
        const u32 n = suit_skirt_palette(SU.skirt, spal, sizeof spal / sizeof spal[0]);
        u32 part = 0;
        if (n) mesh_draw(SU.skirt_gpu, &part, 1, spal, n, v);
    }
}

// --- the tab's model hooks -----------------------------------------------------------------------------------------------

void suit_model_changed()
{
    suit_free_built();
    SU.loaded = false, SU.dirty = false, SU.msg[0] = 0;
}

void suit_setup(bool force_auto)
{
    if (!S.have || !S.be) return;
    SU.loaded = true;
    if (!suit_classify(force_auto)) {
        snprintf(SU.msg, sizeof SU.msg, "no skeleton for %s (the game's studio backend gives none)", S.m.fighter);
        return;
    }
    suit_regions();
    suit_build();
    eye_pose(S.m.wait_motion, 0);
}

// --- the drawing in the view, the overlay ------------------------------------------------------------------------------------

void suit_view_draw(const MeshView *v)
{
    suit_skirt_follow();
    suit_draw(v);
}

void suit_overlay(ImDrawList *dl, ImVec2 p0, ImVec2 size, u32 pw, u32 ph)
{
    if (!SU.show_frames || !SU.built) return;
    Cam c = camera(pw, ph);
    auto proj = [&](V3 p, ImVec2 *o) {
        f32 x = c.vp[0] * p.x + c.vp[4] * p.y + c.vp[8] * p.z + c.vp[12];
        f32 y = c.vp[1] * p.x + c.vp[5] * p.y + c.vp[9] * p.z + c.vp[13];
        f32 w = c.vp[3] * p.x + c.vp[7] * p.y + c.vp[11] * p.z + c.vp[15];
        if (w <= 1e-6F) return false;
        *o = ImVec2(p0.x + (x / w * 0.5F + 0.5F) * size.x, p0.y + (1.0F - (y / w * 0.5F + 0.5F)) * size.y);
        return true;
    };
    // (the frames are at the wait pose, frame 0: they are drawn as they were made)
    static const ImU32 col[SUIT_DECALS] = { IM_COL32(255, 210, 60, 255), IM_COL32(255, 120, 60, 255), IM_COL32(80, 230, 255, 255),
                                            IM_COL32(255, 90, 220, 255), IM_COL32(150, 255, 120, 255), IM_COL32(200, 200, 255, 255) };
    for (int s = 0; s < SUIT_DECALS; s++) {
        const SuitDecalFrame &f = SU.info.frame[s];
        if (!f.on) continue;
        V3 o = v3(f.o[0], f.o[1], f.o[2]), X = v3(f.x[0], f.x[1], f.x[2]), Y = v3(f.y[0], f.y[1], f.y[2]);
        if (!f.cyl) {
            V3 q[4] = { o, add(o, X), add(add(o, X), Y), add(o, Y) };
            ImVec2 s2[4];
            bool ok = true;
            for (int k = 0; k < 4; k++) ok = ok && proj(q[k], &s2[k]);
            if (ok) dl->AddPolyline(s2, 4, col[s], ImDrawFlags_Closed, 2.0F);
        } else {
            for (int ring = 0; ring < 2; ring++) {
                ImVec2 pts[33];
                int n = 0;
                V3 ref = X, ax = Y, side = cross(ax, ref);
                for (int k = 0; k <= 32; k++) {
                    const f32 a = 2.0F * 3.14159265F * (f32)k / 32.0F;
                    V3 p = add(add(o, mul(ax, ring ? f.h : 0.0F)), add(mul(ref, cosf(a) * f.w), mul(side, sinf(a) * f.w)));
                    if (proj(p, &pts[n])) n++;
                }
                if (n > 1) dl->AddPolyline(pts, n, col[s], 0, 1.5F);
            }
        }
    }
}

// --- the panel -----------------------------------------------------------------------------------------------------------

void suit_edit()
{
    SU.dirty = true;
    snprintf(SU.cur.how, sizeof SU.cur.how, "manual");
}

void suit_save_current()
{
    suit_open_file();
    char key[16];
    eye_costume_key(S.m.costume.label, key, sizeof key);
    const bool own = SU.cost_override && S.cur_cos > 0;
    SuitEntry *e = suitfile_put(SU.file, S.m.fighter, own ? key : NULL);
    *e = SU.cur;
    e->set = true;
    if (suit_save_file(SU.file, S.be->game)) snprintf(SU.msg, sizeof SU.msg, "saved %s%s%s to %s/%s.toml", S.m.fighter, own ? "." : "", own ? key : "", suit_dir(), S.be->game);
    else snprintf(SU.msg, sizeof SU.msg, "couldn't write %s/%s.toml", suit_dir(), S.be->game);
    SU.dirty = false;
}

void suit_batch_start(const char *games, bool detect);

void suit_sheet_clear_pages();

void suit_sheet_panel(f32 w, f32 h)
{
    ImGui::BeginChild("suitsheet", ImVec2(w, h), ImGuiChildFlags_Borders);
    const bool busy = SU.batch.on;
    if (busy) ImGui::BeginDisabled();
    if (ImGui::Button("contact sheet (this game)")) suit_batch_start(S.be->game, false);
    ImGui::SameLine();
    if (ImGui::Button("auto regions all + sheet")) suit_batch_start(S.be->game, true);
    if (busy) ImGui::EndDisabled();
    ImGui::SameLine();
    if (busy) ImGui::TextColored(ImVec4(1, 0.85F, 0.3F, 1), "running (%d of %d)", (int)SU.batch.fi, (int)SU.batch.order.size());
    else if (!SU.sheet.imgs.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("<##s") && SU.sheet.show > 0) SU.sheet.show--;
        ImGui::SameLine();
        ImGui::Text("page %d of %d", (int)SU.sheet.show + 1, (int)SU.sheet.imgs.size());
        ImGui::SameLine();
        if (ImGui::Button(">##s") && SU.sheet.show + 1 < (s32)SU.sheet.imgs.size()) SU.sheet.show++;
    }
    ImVec2 avail = ImGui::GetContentRegionAvail();
    if (!SU.sheet.imgs.empty() && SU.sheet.show < (s32)SU.sheet.imgs.size() && avail.x > 8 && avail.y > 8) {
        f32 iw = (f32)SU.sheet.img_w[(size_t)SU.sheet.show], ih = (f32)SU.sheet.img_h[(size_t)SU.sheet.show];
        f32 k = fminf(avail.x / iw, avail.y / ih);
        ImGui::Image((ImTextureID)mesh_image_native(SU.sheet.imgs[(size_t)SU.sheet.show]), ImVec2(iw * k, ih * k));
    } else if (!busy) {
        ImGui::TextDisabled("the contact sheet: every fighter suited, the wait pose over a mid-attack one (also --suit-sheet GAME)");
    }
    ImGui::EndChild();
}

bool suit_list_edit(const char *label, char (*list)[32], s32 *n)
{
    char buf[2048] = "";
    size_t k = 0;
    for (s32 i = 0; i < *n && k + 40 < sizeof buf; i++) k += (size_t)snprintf(buf + k, sizeof buf - k, "%s%s", i ? " " : "", list[i]);
    ImGui::SetNextItemWidth(-1);
    if (!ImGui::InputText(label, buf, sizeof buf, ImGuiInputTextFlags_EnterReturnsTrue)) return false;
    *n = 0;
    for (char *t = strtok(buf, " ,"); t && *n < SUIT_LIST; t = strtok(NULL, " ,")) snprintf(list[(*n)++], 32, "%s", t);
    return true;
}

void suit_panel(f32 h)
{
    ImGui::BeginChild("suitright", ImVec2(0, h), ImGuiChildFlags_None);
    if (!S.have) {
        ImGui::TextDisabled("no fighter loaded");
        ImGui::EndChild();
        return;
    }
    suit_load_sets();
    SuitEntry &e = SU.cur;
    ImGui::Text("%s  %s   [%s, %s]", S.m.fighter, S.m.costume.label, e.how, e.body);
    ImGui::TextDisabled("%s", SU.cur_from_file ? "from the file" : "made now (not in the file yet)");
    if (SU.note[0]) ImGui::TextWrapped("%s", SU.note);
    bool rebuild = false, reclass = false;
    ImGui::Checkbox("suit", &SU.show_suit);
    ImGui::SameLine();
    ImGui::Checkbox("body", &SU.show_body);
    ImGui::SameLine();
    if (ImGui::Checkbox("regions coloured", &SU.colorize)) rebuild = true;
    ImGui::SameLine();
    ImGui::Checkbox("frames", &SU.show_frames);
    // the set
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##set", SU.sets.set[SU.set].name)) {
        for (s32 i = 0; i < SU.sets.n; i++)
            if (ImGui::Selectable(SU.sets.set[i].name, i == SU.set)) SU.set = i, rebuild = true;
        ImGui::EndCombo();
    }
    ImGui::Separator();
    const char *bodies[] = { "humanoid", "band", "none" };
    s32 bi = !strcmp(e.body, "band") ? 1 : !strcmp(e.body, "none") ? 2 : 0;
    ImGui::SetNextItemWidth(140);
    if (ImGui::Combo("body", &bi, bodies, 3)) snprintf(e.body, sizeof e.body, "%s", bodies[bi]), suit_edit(), reclass = true;
    if (ImGui::Checkbox("skirt", &e.skirt)) suit_edit(), reclass = true;
    f32 off = e.offset > 0 ? e.offset : SU.sets.tuning.offset;
    ImGui::SetNextItemWidth(-90);
    if (ImGui::SliderFloat("offset", &off, 0.002F, 0.05F, "%.4f")) e.offset = off, suit_edit();
    if (ImGui::IsItemDeactivatedAfterEdit()) rebuild = true;
    s32 sm = e.smooth >= 0 ? e.smooth : SU.sets.tuning.smooth;
    ImGui::SetNextItemWidth(-90);
    if (ImGui::SliderInt("smoothing", &sm, 0, 16)) e.smooth = sm, suit_edit();
    if (ImGui::IsItemDeactivatedAfterEdit()) rebuild = true;
    ImGui::SetNextItemWidth(-90);
    if (ImGui::SliderFloat("cut above", &e.cut_above, 0.0F, 1.0F, "%.2f")) suit_edit();
    if (ImGui::IsItemDeactivatedAfterEdit()) reclass = true;
    ImGui::SetNextItemWidth(-90);
    if (ImGui::SliderFloat("cut below", &e.cut_below, 0.0F, 1.0F, "%.2f")) suit_edit();
    if (ImGui::IsItemDeactivatedAfterEdit()) reclass = true;
    ImGui::TextDisabled("shirt joints (Enter applies)");
    if (suit_list_edit("##shirt", e.shirt, &e.nshirt)) suit_edit(), reclass = true;
    ImGui::TextDisabled("pants joints");
    if (suit_list_edit("##pants", e.pants, &e.npants)) suit_edit(), reclass = true;
    ImGui::TextDisabled("none (stops a region below it)");
    if (suit_list_edit("##none", e.none, &e.nnone)) suit_edit(), reclass = true;
    // the details' tweaks
    if (ImGui::TreeNode("details' frames")) {
        for (int s = 0; s < SUIT_DECALS; s++) {
            f32 t[3] = { e.decal[s][0], e.decal[s][1], e.decal[s][2] != 0.0F ? e.decal[s][2] : 1.0F };
            if (ImGui::DragFloat3(kSuitDecalName[s], t, 0.005F, -2.0F, 4.0F, "%.3f")) memcpy(e.decal[s], t, sizeof t), suit_edit();
            if (ImGui::IsItemDeactivatedAfterEdit()) rebuild = true;
        }
        ImGui::TreePop();
    }
    // the hidden cloth: every drawn mesh, ticked when hidden
    if (ImGui::TreeNode("hidden while suited")) {
        const RmModel *rm = S.m.rm;
        std::vector<std::string> seen;
        for (u32 dn = 0; dn < rm->nd; dn++) {
            if (SU.dhide.size() > dn && (SU.dhide[dn] & 2)) continue;
            char nm[SUIT_NAME];
            suit_draw_name(dn, nm, sizeof nm);
            if (std::find(seen.begin(), seen.end(), std::string(nm)) != seen.end()) continue;
            seen.push_back(nm);
            s32 at = -1;
            for (s32 k = 0; k < e.nhide; k++)
                if (!strcmp(e.hide[k], nm)) at = k;
            bool on = at >= 0;
            if (ImGui::Checkbox(nm, &on)) {
                if (on && e.nhide < SUIT_LIST) snprintf(e.hide[e.nhide++], SUIT_NAME, "%s", nm);
                else if (!on && at >= 0) memmove(e.hide[at], e.hide[at + 1], sizeof e.hide[0] * (size_t)(e.nhide - at - 1)), e.nhide--;
                suit_edit(), reclass = true;
            }
        }
        ImGui::TreePop();
    }
    if (ImGui::Button("auto")) suit_setup(true), SU.dirty = true;
    ImGui::SameLine();
    if (ImGui::Button("reload")) suit_setup(false);
    ImGui::SameLine();
    if (ImGui::Checkbox("costume override", &SU.cost_override)) SU.dirty = true;
    ImGui::SameLine();
    if (ImGui::Button(SU.dirty ? "save *" : "save")) suit_save_current();
    ImGui::TextWrapped("%s", SU.msg);
    if (reclass) {
        eye_pose(S.m.wait_motion, 0);
        suit_regions();
        rebuild = true;
    }
    if (rebuild) suit_build();
    ImGui::EndChild();
}

// --- the contact sheet ---------------------------------------------------------------------------------------------------

void suit_sheet_dir(char *out, size_t n)
{
    snprintf(out, n, "%s", S.args.eyeline_out && S.args.eyeline_out[0] ? S.args.eyeline_out : ".");
    mkdir(out, 0755);
}

void suit_sheet_clear_pages()
{
    for (MeshImage *im : SU.sheet.imgs) mesh_image_destroy(im);
    SU.sheet.imgs.clear(), SU.sheet.img_w.clear(), SU.sheet.img_h.clear(), SU.sheet.files.clear(), SU.sheet.show = 0, SU.sheet.page = 0;
}

void suit_sheet_flush()
{
    SuitSheet &sh = SU.sheet;
    if (!sh.t || sh.tiles.empty()) return;
    std::vector<f32> px((size_t)sh.W * sh.H * 4);
    if (!mesh_target_read(sh.t, px.data())) {
        suit_log("the contact sheet's readback failed");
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
        const u32 col = (u32)t % kSuitCols, row = (u32)t / kSuitCols;
        const s32 x0 = (s32)(col * kSuitTileW), y0 = (s32)(row * kSuitTileH);
        for (u32 x = 0; x < kSuitTileW; x++)
            for (int k = 0; k < 3; k++) img[((size_t)y0 * sh.W + (size_t)x0 + x) * 4 + (size_t)k] = 70;
        for (u32 y = 0; y < kSuitTileH; y++)
            for (int k = 0; k < 3; k++) img[(((size_t)y0 + y) * sh.W + (size_t)x0) * 4 + (size_t)k] = 70;
        const SuitSheetTile &tl = sh.tiles[t];
        const u8 white[3] = { 235, 235, 240 }, good[3] = { 120, 230, 130 }, warn[3] = { 255, 205, 80 }, bad[3] = { 255, 120, 100 };
        const u8 *c2 = tl.status == 0 ? good : tl.status == 1 ? warn : bad;
        eye_text(img.data(), (s32)sh.W, (s32)sh.H, x0 + 5, y0 + (s32)kSuitTileH - (s32)kSuitBand + 2, 2, tl.name, white);
        eye_text(img.data(), (s32)sh.W, (s32)sh.H, x0 + 5, y0 + (s32)kSuitTileH - (s32)kSuitBand + 16, 1, tl.l2, tl.l3[0] ? white : c2);
        if (tl.l3[0]) eye_text(img.data(), (s32)sh.W, (s32)sh.H, x0 + 5, y0 + (s32)kSuitTileH - (s32)kSuitBand + 30, 1, tl.l3, c2);
        for (u32 v = 1; SU.shirt && v < SUIT_SHIRT_VIEWS; v++)   // (the views' dividers)
            for (u32 y = 0; y + kSuitBand < kSuitTileH; y++)
                for (int k = 0; k < 3; k++) img[(((size_t)y0 + y) * sh.W + (size_t)x0 + v * kSuitViewW) * 4 + (size_t)k] = 50;
    }
    const u32 outh = (((u32)sh.tiles.size() + kSuitCols - 1) / kSuitCols) * kSuitTileH;
    char dir[600], path[760];
    suit_sheet_dir(dir, sizeof dir);
    if (sh.page == 0) snprintf(path, sizeof path, "%s/suit_%s.png", dir, sh.name);
    else snprintf(path, sizeof path, "%s/suit_%s_%d.png", dir, sh.name, (int)sh.page + 1);
    if (write_png(path, img.data(), sh.W, outh)) suit_log("sheet %s (%u tiles)", path, (u32)sh.tiles.size());
    else suit_log("couldn't write %s: %s", path, SDL_GetError());
    {   // the sheet's tile index beside it (<sheet>.tiles.tsv: x y w h name line2 line3 status), for review tools that cut it per fighter
        char tp[800];
        snprintf(tp, sizeof tp, "%.*s.tiles.tsv", (int)(strlen(path) - 4), path);
        if (FILE *f = fopen(tp, "w")) {
            for (size_t t = 0; t < sh.tiles.size(); t++)
                fprintf(f, "%u\t%u\t%u\t%u\t%s\t%s\t%s\t%d\n", (u32)(t % kSuitCols) * kSuitTileW, (u32)(t / kSuitCols) * kSuitTileH, kSuitTileW, kSuitTileH,
                        sh.tiles[t].name, sh.tiles[t].l2, sh.tiles[t].l3, sh.tiles[t].status);
            fclose(f);
        }
    }
    RmImage im = { (u16)sh.W, (u16)outh, img.data() };
    sh.imgs.push_back(mesh_image_upload(&im, true, false));
    sh.img_w.push_back(sh.W), sh.img_h.push_back(outh);
    sh.files.push_back(path);
    sh.tiles.clear();
    sh.page++;
    mesh_target_clear(sh.t, 0.13F, 0.14F, 0.17F, 1.0F);
}

// The motion and frame of the sheet's second view: a mid-attack pose where the game's studio has attacks (Ultimate), else a victory pose.
bool suit_action_pose(s32 *motion, f32 *frame)
{
    static const char *const kWant[] = { "attack_s4_s", "attack_hi4", "attack_s3_s", "win_1", "win1", "appeal_s_r", "appeal_s", NULL };
    for (int w = 0; kWant[w]; w++)
        for (s32 i = 0; i < S.m.nmotions; i++) {
            char nm[64];
            if (strcmp(S.be->motion_name(&S.m, i, nm, sizeof nm), kWant[w])) continue;
            if (!S.be->motion_ready(&S.m, i)) {
                importer_lock(S.env.imp, S.be->lock_domain);
                S.be->motion_warm(&S.m, i);
                importer_unlock(S.env.imp, S.be->lock_domain);
            }
            const f32 len = S.be->motion_length(&S.m, i);
            *motion = i, *frame = len > 0 ? floorf(len * (w < 3 ? 0.42F : 0.35F)) : 0.0F;
            return true;
        }
    return false;
}

// One fighter's tile: the wait pose and the action pose, three-quarter front, suited.
void suit_sheet_tile(const char *name, const char *l2, int status)
{
    SuitSheet &sh = SU.sheet;
    if (!sh.t) {
        sh.W = kSuitCols * kSuitTileW, sh.H = kSuitRows * kSuitTileH;
        sh.t = mesh_target_create_float(sh.W, sh.H);
        if (!sh.t) return;
        mesh_target_clear(sh.t, 0.13F, 0.14F, 0.17F, 1.0F);
    }
    if (sh.tiles.size() >= kSuitCols * kSuitRows) suit_sheet_flush();
    const u32 t = (u32)sh.tiles.size(), col = t % kSuitCols, row = t / kSuitCols;
    SuitSheetTile tl;
    snprintf(tl.name, sizeof tl.name, "%s", name), snprintf(tl.l2, sizeof tl.l2, "%s", l2), tl.l3[0] = 0;
    tl.status = status;
    sh.tiles.push_back(tl);
    const f32 sy = S.yaw, sp = S.pitch, sd = S.dist;
    const V3 st = S.target;
    const s32 keep_motion = S.motion;
    const f32 keep_frame = S.frame;
    s32 amot = -1;
    f32 afr = 0;
    const bool have_action = suit_action_pose(&amot, &afr);
    const f32 phi = atan2f(SU.fwd.x, SU.fwd.z);
    for (int view = 0; view < 2; view++) {
        if (view == 1 && !have_action) continue;
        // the pose (and the skirt brought to it: settled at the wait, played up to the action's frame from a little before)
        if (view == 0) {
            if (!eye_pose(S.m.wait_motion, 0)) continue;
            if (SU.skirt) {
                u32 nw = 0;
                const RmMtx34 *w = S.be->pose_joints(&S.m, &nw);
                suit_skirt_step(SU.skirt, w, nw, SU.floor_y, true);
                for (int i = 0; i < 90; i++) suit_skirt_step(SU.skirt, w, nw, SU.floor_y, false);
            }
        } else {
            const f32 f0 = fmaxf(0.0F, afr - 24.0F);
            for (f32 f = f0; f <= afr; f += 1.0F) {
                if (!eye_pose(amot, f)) break;
                if (SU.skirt) {
                    u32 nw = 0;
                    const RmMtx34 *w = S.be->pose_joints(&S.m, &nw);
                    suit_skirt_step(SU.skirt, w, nw, SU.floor_y, f == f0);
                    if (f == f0)
                        for (int i = 0; i < 40; i++) suit_skirt_step(SU.skirt, w, nw, SU.floor_y, false);
                }
            }
            if (!eye_pose(amot, afr)) continue;
        }
        f32 fy, fh;
        V3 cen;
        suit_extent(&fy, &fh, &cen);
        V3 mn = v3(1e30F, 1e30F, 1e30F), mx = v3(-1e30F, -1e30F, -1e30F);
        {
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
        }
        const s32 vx = (s32)(col * kSuitTileW), vw = (s32)kSuitTileW, vh = (s32)kSuitViewH;
        const s32 vy = (s32)sh.H - (s32)(row * kSuitTileH) - (s32)((u32)(view + 1) * kSuitViewH);
        const f32 aspect = (f32)vw / (f32)vh;
        S.target = mul(add(mn, mx), 0.5F);
        f32 Hh = mx.y - mn.y, Wd = fmaxf(mx.x - mn.x, mx.z - mn.z) / aspect;
        f32 size = fmaxf(Hh, Wd);
        if (size < 1e-3F) size = 10.0F;
        S.dist = size * 0.5F / tanf(S.fov * 0.5F * 3.14159265F / 180.0F) * 1.12F + (mx.z - mn.z) * 0.5F;
        S.yaw = phi + 0.45F, S.pitch = 0.08F;
        mesh_target_begin_load(sh.t);
        mesh_viewport(vx, vy, vw, vh, true);
        if (view == 1) mesh_clear_color(0.15F, 0.155F, 0.19F);
        Cam c = camera((u32)vw, (u32)vh);
        MeshView v;
        memset(&v, 0, sizeof v);
        memcpy(v.view_proj, c.vp, sizeof v.view_proj);
        memcpy(v.view, c.view, sizeof v.view);
        S.be->light(&v);
        suit_draw(&v);
        mesh_viewport_reset(sh.W, sh.H);
        mesh_target_end(sh.t);
    }
    S.yaw = sy, S.pitch = sp, S.dist = sd, S.target = st;
    S.motion = keep_motion, S.frame = keep_frame, S.sk_motion = -2;
    SU.sk_motion = -9;
}

// --- the shirt sheets (--suit-sheet GAME --shirt): the WEEB TRASH tee as a match draws it ---------------------------------------

// The theme (--shirt-theme: a folder, or a sample theme's name) set on suitdraw as a match's would be: its props and its wide rule.
bool suit_shirt_setup()
{
    const char *a = S.args.suit_shirt;
    char dir[700], sd[600];
    if (strchr(a, '/')) snprintf(dir, sizeof dir, "%s", a);
    else snprintf(dir, sizeof dir, "%s/%s", theme_sample_dir(sd, sizeof sd), a);
    Theme *t = (Theme *)calloc(1, sizeof *t);
    char err[256] = "";
    if (theme_load(t, dir, err, sizeof err) != 0) {
        suit_log("--shirt: can't read the theme %s (%s)", dir, err);
        free(t);
        return false;
    }
    suitdraw_set_props(t->def.props, t->def.nprops, dir);
    if (S.args.suit_dir && S.args.suit_dir[0]) suitdraw_set_dirs(suit_dir(), NULL);   // (the match's build reads the same files)
    SU.shirt_wide = t->def.wide;
    free(t);
    if (!suitdraw_on()) {
        suit_log("--shirt: the theme %s has no shirt prop", dir);
        return false;
    }
    if (!SU.specs) SU.specs = (BakeSpecs *)calloc(1, sizeof *SU.specs);
    char p[900];
    snprintf(p, sizeof p, "%s/css/portrait_bake.toml", sm_data_dir());
    if (bake_specs_load(SU.specs, p, err, sizeof err) != 0) suit_log("--shirt: %s: %s (the select screen's poses are the defaults)", p, err);
    suit_log("--shirt: the theme %s (wide %.2f), %d pictures", dir, (double)(SU.shirt_wide ? SU.shirt_wide * 0.01F : 1.0F), weebart_count());
    return true;
}

// A model's shape: two costumes whose triangle counts are within 1.5% of each other, with as many draws and rest bounds within 1.5% of the
// height, are taken for recolours of one model (a costume's file can differ by a few triangles: Melee's Captain Falcon's).
SuitModelSig suit_model_sig()
{
    const RmModel *rm = S.m.rm;
    SuitModelSig g;
    g.tris = 0, g.nd = rm->nd;
    for (u32 d = 0; d < rm->nd; d++) g.tris += rm->d[d].count / 3;
    g.b[0] = S.m.bmin.x, g.b[1] = S.m.bmin.y, g.b[2] = S.m.bmin.z, g.b[3] = S.m.bmax.x, g.b[4] = S.m.bmax.y, g.b[5] = S.m.bmax.z;
    return g;
}
bool suit_model_alike(const SuitModelSig &a, const SuitModelSig &b)
{
    if (a.nd != b.nd || fabsf((f32)a.tris - (f32)b.tris) > 0.015F * (f32)(a.tris > b.tris ? a.tris : b.tris)) return false;
    const f32 h = fmaxf(fabsf(a.b[4] - a.b[1]), 1e-3F);
    for (int k = 0; k < 6; k++)
        if (fabsf(a.b[k] - b.b[k]) > 0.015F * h) return false;
    return true;
}

// The studio's motion for a select-screen pose name (bakeport.h's names; models.c bake_demo, bake_ult_motion): -1 none.
s32 suit_motion_named(const char *n)
{
    const char *g = S.be->game;
    if (!strcmp(g, "ssb64") && !strcmp(n, "selected")) {
        for (s32 k = 0; k < 32; k++) {
            const char *nm = ssb64_skin_name(k);
            if (nm && !strcmp(nm, S.m.fighter)) return ssb64_css_selected_demo(k);
        }
        return -1;
    }
    if (!strcmp(g, "melee") && !strcmp(n, "wait")) n = "selected_wait";
    if (!n[0] || (strcmp(g, "melee") && !strcmp(n, "wait"))) return S.m.wait_motion;
    static const char *const kAlias[][2] = { { "win1", "win_1" }, { "win2", "win_2" }, { "win3", "win_3" }, { "win1_wait", "win_1_wait" },
                                             { "win2_wait", "win_2_wait" }, { "win3_wait", "win_3_wait" }, { "appeal_hi", "appeal_hi_r" },
                                             { "appeal_s", "appeal_s_r" }, { "appeal_lw", "appeal_lw_r" } };
    for (int pass = 0; pass < 2; pass++) {
        const char *want = n;
        if (pass == 1) {
            want = NULL;
            for (size_t i = 0; i < sizeof kAlias / sizeof kAlias[0]; i++)
                if (!strcmp(kAlias[i][0], n)) want = kAlias[i][1];
            if (!want) break;
        }
        for (s32 i = 0; i < S.m.nmotions; i++) {
            char nm[64];
            if (!strcmp(S.be->motion_name(&S.m, i, nm, sizeof nm), want)) return i;
        }
    }
    return -1;
}

// The three poses: 0 the T-pose (the rest pose), 1 the match's idle (the wait; Melee's Wait1), 2 the select screen's (the baked still's
// pose, portrait_bake.toml: the live fighter starts there). Into *motion, *frame and a label.
bool suit_shirt_pose(int view, s32 *motion, f32 *frame, char *label, size_t n)
{
    *frame = 0.0F;
    if (view == 0) {
        *motion = STUDIO_MOTION_REST;
        snprintf(label, n, "rest");
        return true;
    }
    if (view == 1) {
        const s32 w1 = suit_motion_named("wait1");
        *motion = w1 >= 0 && !strcmp(S.be->game, "melee") ? w1 : S.m.wait_motion;
        char nm[64];
        snprintf(label, n, "%s@0", *motion >= 0 ? S.be->motion_name(&S.m, *motion, nm, sizeof nm) : "wait");
        return true;
    }
    ManifestGame g = MGAME_COUNT;
    for (int k = 0; k < MGAME_COUNT; k++)
        if (!strcmp(kManifestGameKeys[k], S.be->game)) g = (ManifestGame)k;
    const char *id = S.m.fighter;
    const s32 mi = S.env.manifest && g < MGAME_COUNT ? manifest_find_kind(S.env.manifest, g, S.m.fighter) : -1;
    if (mi >= 0) id = S.env.manifest->f[mi].id;
    BakeSpec sp = bake_spec_resolve(SU.specs, (s32)g, id, S.cur_cos);
    *motion = suit_motion_named(sp.motion);
    if (*motion < 0) {
        snprintf(label, n, "%s@%g n/a: wait", sp.motion, (double)sp.frame);
        *motion = S.m.wait_motion;
        return true;
    }
    if (!S.be->motion_ready(&S.m, *motion)) {
        importer_lock(S.env.imp, S.be->lock_domain);
        S.be->motion_warm(&S.m, *motion);
        importer_unlock(S.env.imp, S.be->lock_domain);
    }
    const f32 len = S.be->motion_length(&S.m, *motion);
    f32 f = sp.frame < 0.0F ? len + 1.0F + sp.frame : sp.frame;
    *frame = fminf(fmaxf(f, 0.0F), fmaxf(len, 0.0F));
    snprintf(label, n, "%s@%g", sp.motion, (double)sp.frame);
    return true;
}

// The fighter with its tee drawn as models.c draws a match's (the body with its hidden cloth left out and its cloth slots collapsed,
// then the shell, the hem and the picture).
void suit_shirt_draw(SuitDrawn *sd, const MeshView *v, u32 tick)
{
    mesh_set_recolor(NULL, 0);
    u32 nworld = 0;
    const RmMtx34 *world = S.be->pose_joints ? S.be->pose_joints(&S.m, &nworld) : NULL;
    suitdraw_body_begin(sd, S.gpu);
    mesh_draw(S.gpu, s_parts, s_nparts, suitdraw_body_palette(sd, s_pal, s_npal), s_npal, v);
    suitdraw_body_end();
    suitdraw_after(sd, 60, tick, s_parts, s_nparts, s_pal, s_npal, world, nworld, SU.floor_y, v);
}

// One costume's tile: its tee built as a WEEB TRASH match builds it (suitdraw, the theme's wide rule on), in the three poses and the
// print's close-up (straight on at the reference pose, framed on the picture's frame), labelled with the picture and the build.
void suit_shirt_tile(const char *label)
{
    SuitSheet &sh = SU.sheet;
    if (!sh.t) {
        sh.W = kSuitCols * kSuitTileW, sh.H = kSuitRows * kSuitTileH;
        sh.t = mesh_target_create_float(sh.W, sh.H);
        if (!sh.t) return;
        mesh_target_clear(sh.t, 0.13F, 0.14F, 0.17F, 1.0F);
    }
    suitdraw_set_wide(SU.shirt_wide);
    SuitDrawn *sd = suitdraw_build_now(S.be, S.m.fighter, S.m.costume.slot);
    const WeebArt *wa = weebart_find_kind(S.be->game, S.m.fighter, S.cur_cos);
    if (!wa || !sd) {
        suit_log("%s: no picture for it: no tee", label);
        if (sd) suitdraw_release(sd);
        suitdraw_set_wide(0);
        return;
    }
    if (sh.tiles.size() >= kSuitCols * kSuitRows) suit_sheet_flush();
    const u32 t = (u32)sh.tiles.size(), col = t % kSuitCols, row = t / kSuitCols;
    SuitSheetTile tl;
    const bool ready = suitdraw_ready(sd);
    const char *lg = suitdraw_log(sd);
    const char *file = strrchr(wa->image, '/');
    snprintf(tl.name, sizeof tl.name, "%s %s", S.be->game, label);
    tl.status = !ready || !strstr(lg, "print") || strstr(lg, " 0 print") ? 2 : strstr(lg, "a hem") || strstr(lg, "own skirt") || strstr(lg, "turned") ? 0 : 1;
    const f32 sy = S.yaw, sp = S.pitch, sd0 = S.dist;
    const V3 st = S.target;
    const s32 keep_motion = S.motion;
    const f32 keep_frame = S.frame;
    f32 phi = atan2f(SU.fwd.x, SU.fwd.z);
    {   // (the views face the print: the facing the shell used, `facing` included)
        SuitDecalFrame pf;
        if (suitdraw_print_frame(sd, &pf, NULL, NULL)) phi = atan2f(pf.z[0], pf.z[2]);
    }
    char pl[3][48] = { "", "", "" };
    for (int view = 0; view < SUIT_SHIRT_VIEWS; view++) {
        s32 mot = S.m.wait_motion;
        f32 fr = 0.0F;
        if (view < 3) suit_shirt_pose(view, &mot, &fr, pl[view], sizeof pl[view]);
        if (!eye_pose(mot, fr)) continue;
        if (getenv("SUIT_DEBUG")) {
            std::string pl;
            for (u32 i = 0; i < s_nparts; i++) pl += " " + std::to_string(s_parts[i]);
            suit_log("  view %d: motion %d frame %.1f, parts%s", view, (int)mot, (double)fr, pl.c_str());
        }
        V3 mn = v3(1e30F, 1e30F, 1e30F), mx = v3(-1e30F, -1e30F, -1e30F);
        {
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
        }
        const s32 vx = (s32)(col * kSuitTileW + (u32)view * kSuitViewW), vw = (s32)kSuitViewW, vh = (s32)kSuitViewH;
        const s32 vy = (s32)sh.H - (s32)(row * kSuitTileH) - vh;
        const f32 aspect = (f32)vw / (f32)vh, tn = tanf(S.fov * 0.5F * 3.14159265F / 180.0F);
        SuitDecalFrame pf;
        if (view == 3 && suitdraw_print_frame(sd, &pf, NULL, NULL)) {   // the close-up: straight on, the picture's frame with a margin
            if (SU.shirt_wide && suitdraw_decal_unstretched()) {   // (the decal tee's frame is the unstretched model's: stretched as the body is, about the origin)
                const f32 k = sm_wide_k_of(SU.shirt_wide);
                pf.o[0] *= k, pf.o[2] *= k, pf.x[0] *= k, pf.x[2] *= k, pf.y[0] *= k, pf.y[2] *= k, pf.w *= k;
            }
            const V3 o = v3(pf.o[0], pf.o[1], pf.o[2]), fx = v3(pf.x[0], pf.x[1], pf.x[2]), fy = v3(pf.y[0], pf.y[1], pf.y[2]);
            S.target = add(o, add(mul(fx, 0.5F), mul(fy, 0.5F)));
            const f32 size = fmaxf(pf.h, pf.w / aspect) * 1.35F;
            S.dist = size * 0.5F / tn + 0.5F * (mx.z - mn.z);
            S.yaw = atan2f(pf.z[0], pf.z[2]), S.pitch = 0.0F;
        } else {
            S.target = mul(add(mn, mx), 0.5F);
            const f32 size = fmaxf(fmaxf(mx.y - mn.y, fmaxf(mx.x - mn.x, mx.z - mn.z) / aspect), 1e-3F);
            S.dist = size * 0.5F / tn * 1.12F + (mx.z - mn.z) * 0.5F;
            S.yaw = phi + (view == 0 ? 0.0F : 0.35F), S.pitch = 0.08F;
        }
        mesh_target_begin_load(sh.t);
        mesh_viewport(vx, vy, vw, vh, true);
        if (view & 1) mesh_clear_color(0.15F, 0.155F, 0.19F);
        Cam c = camera((u32)vw, (u32)vh);
        MeshView v;
        memset(&v, 0, sizeof v);
        memcpy(v.view_proj, c.vp, sizeof v.view_proj);
        memcpy(v.view, c.view, sizeof v.view);
        S.be->light(&v);
        if (ready) suit_shirt_draw(sd, &v, 1000u * (u32)view);
        else mesh_draw(S.gpu, s_parts, s_nparts, s_pal, s_npal, &v);
        mesh_viewport_reset(sh.W, sh.H);
        mesh_target_end(sh.t);
    }
    snprintf(tl.l2, sizeof tl.l2, "%s (%s)   T: %s   idle: %s   select: %s", wa->character, file ? file + 1 : wa->image, pl[0], pl[1], pl[2]);
    snprintf(tl.l3, sizeof tl.l3, "%s", lg[0] ? lg : "nothing built");
    sh.tiles.push_back(tl);
    SU.batch.n_shirt_tiles++;
    suit_log("%s: tee: %s; %s", label, wa->character, lg);
    suitdraw_release(sd);
    suitdraw_set_wide(0);
    S.yaw = sy, S.pitch = sp, S.dist = sd0, S.target = st;
    S.motion = keep_motion, S.frame = keep_frame, S.sk_motion = -2;
    SU.sk_motion = -9;
}

// --- the decal boxes' renders (--suit-sheet GAME|all --decal-boxes DIR; data/suits/README.md "Decal boxes") ----------------------
// Each fighter's default costume in its bind pose (the T-pose), plain (no suit, no shirt, no theme), orthographic, square, framed on the
// fighter: FRONT (looking at its face side) and BACK (the model turned half round about the vertical through the frame's centre, so the
// game's light falls on the back the same). Beside the PNGs, <fighter>.json: the projection (a pixel's model point), the anchor joint the
// decal tee holds the picture in (the root: suitdraw.c sd_build) at the bind pose and at the decal's reference pose (the wait's frame 0),
// and the fighter's front axis. A pixel (px, py) (from the top left, its centre at +0.5) is the model point
//   centre + (px + 0.5 - size / 2) * upp * right + (size / 2 - py - 0.5) * upp * up        (any depth along the view)
// The page (decal_boxes/index.html, tools/themes/decal_boxes_page.py) draws the boxes on them; tools/themes/decal_boxes_import.py
// writes them into data/suits/decal_boxes.toml.
#define DBOX_SIZE 1024
#define DBOX_SS 2   // (rendered at twice the size and halved: smooth edges)

static void dbox_json_v3(FILE *f, const char *k, V3 a, bool comma = true) { fprintf(f, "\"%s\": [%.6g, %.6g, %.6g]%s", k, (double)a.x, (double)a.y, (double)a.z, comma ? ", " : ""); }
static void dbox_json_m(FILE *f, const char *k, const RmMtx34 *m)
{
    fprintf(f, "\"%s\": [", k);
    for (int r = 0; r < 3; r++)
        fprintf(f, "[%.6g, %.6g, %.6g, %.6g]%s", (double)m->m[r][0], (double)m->m[r][1], (double)m->m[r][2], (double)m->m[r][3], r < 2 ? ", " : "");
    fprintf(f, "]");
}

void suit_dbox_render()
{
    const char *fighter = S.m.fighter;
    struct WideOn {   // (the check: the theme's wide rule on, as a match draws it; the plain renders never: the boxes are drawn unstretched)
        WideOn() { if (SU.dbox_decal) suitdraw_set_wide(SU.shirt_wide); }
        ~WideOn() { if (SU.dbox_decal) suitdraw_set_wide(0); }
    } wide_on;
    // the skeleton: the root (the first joint without a parent, as suitdraw.c sd_build picks it)
    const s32 nj = S.be->bones ? S.be->bones(&S.m, NULL, NULL, 0) : 0;
    std::vector<char> jn((size_t)(nj > 0 ? nj : 1) * 32, 0);
    std::vector<s16> jp((size_t)(nj > 0 ? nj : 1), -1);
    if (nj > 0) S.be->bones(&S.m, (char (*)[32])jn.data(), jp.data(), nj);
    s32 root = nj > 0 ? 0 : -1;
    for (s32 j = 0; j < nj; j++)
        if (jp[(size_t)j] < 0) {
            root = j;
            break;
        }
    // the front: the model's +z (the studio stands every fighter's bind pose facing it; the regions' look, the eyes' at the wait pose, is
    // recorded beside it: it turns with the wait (Meta Knight looks sideways there))
    V3 fwd_raw = v3(0, 0, 1);
    if (suit_classify(false)) {
        f32 fw[3] = { SU.fwd.x, 0, SU.fwd.z };
        suit_facing_turn(&SU.cur, fw);
        fwd_raw = v3(fw[0], 0, fw[2]);
    }
    const V3 fwd = v3(0, 0, 1);
    const V3 U = v3(0, 1, 0), R = cross(U, fwd);   // (R: the screen's right in the front view, the fighter's own left)
    // the reference pose's root (the decal tee's: the wait's frame 0)
    RmMtx34 root_ref, root_bind;
    memset(&root_ref, 0, sizeof root_ref), memset(&root_bind, 0, sizeof root_bind);
    u32 nworld = 0;
    if (eye_pose(S.m.wait_motion, 0)) {
        const RmMtx34 *w = S.be->pose_joints ? S.be->pose_joints(&S.m, &nworld) : NULL;
        if (w && root >= 0 && (u32)root < nworld) root_ref = w[root];
    }
    if (!eye_pose(STUDIO_MOTION_REST, 0)) {
        suit_log("%s: decal boxes: no bind pose", fighter);
        return;
    }
    {
        const RmMtx34 *w = S.be->pose_joints ? S.be->pose_joints(&S.m, &nworld) : NULL;
        if (w && root >= 0 && (u32)root < nworld) root_bind = w[root];
    }
    // the frame: the bind pose's extent across (R), up and along the view; framed on the middle 99% of the corners each way (a stray
    // vine, a whip or a wing tip would leave the body a speck: Ivysaur, Olimar, Ridley; the middle 92% across when it is far wider than
    // tall), the whole extent kept in the json
    f32 r0 = 1e30F, r1 = -1e30F, u0 = 1e30F, u1 = -1e30F, f0 = 1e30F, f1 = -1e30F;
    std::vector<f32> pr, pu;
    const RmModel *rm = S.m.rm;
    for (u32 pi = 0; pi < s_nparts; pi++) {
        const RmPart *pt = &rm->p[s_parts[pi]];
        for (u32 di = 0; di < pt->ndraws; di++) {
            const RmDraw *d = &rm->d[pt->first_draw + di];
            for (u32 i = 0; i < d->count; i++) {
                const f32 *q = S.skinned + (size_t)(d->first + i) * 3;
                const V3 p = v3(q[0], q[1], q[2]);
                const f32 a = dot(p, R), b = dot(p, U), c = dot(p, fwd);
                r0 = fminf(r0, a), r1 = fmaxf(r1, a), u0 = fminf(u0, b), u1 = fmaxf(u1, b), f0 = fminf(f0, c), f1 = fmaxf(f1, c);
                pr.push_back(a), pu.push_back(b);
            }
        }
    }
    if (r1 <= r0 || u1 <= u0) {
        suit_log("%s: decal boxes: nothing drawn at the bind pose", fighter);
        return;
    }
    std::sort(pr.begin(), pr.end()), std::sort(pu.begin(), pu.end());
    const size_t lo = pr.size() / 200, hi = pr.size() - 1 - pr.size() / 200;
    const bool flat = (pr[hi] - pr[lo]) > 1.8F * (pu[hi] - pu[lo]);   // (far wider than tall: vines, wings; across, the middle 92%)
    const size_t lr = flat ? pr.size() / 25 : lo, hr = flat ? pr.size() - 1 - pr.size() / 25 : hi;
    const f32 qr0 = pr[lr], qr1 = pr[hr], qu0 = pu[lo], qu1 = pu[hi];
    const f32 size = fmaxf(fminf(fmaxf(qr1 - qr0, qu1 - qu0) * 1.15F, fmaxf(r1 - r0, u1 - u0) * 1.04F), 1e-3F), depth = fmaxf(f1 - f0, 1e-3F);
    const V3 ctr = add(add(mul(R, 0.5F * (fmaxf(qr0, r0) + fminf(qr1, r1))), mul(U, 0.5F * (qu0 + qu1))), mul(fwd, 0.5F * (f0 + f1)));
    const u32 N = DBOX_SIZE * DBOX_SS;
    static MeshTarget *t;
    if (!t) t = mesh_target_create_float(N, N);
    if (!t) {
        suit_log("decal boxes: no render target");
        return;
    }
    char dir[700], path[900];
    snprintf(dir, sizeof dir, "%s", S.args.decal_boxes);
    mkdir(dir, 0755);
    snprintf(dir, sizeof dir, "%s/%s", S.args.decal_boxes, S.be->game);
    mkdir(dir, 0755);
    std::vector<f32> px((size_t)N * N * 4);
    std::vector<u8> img((size_t)DBOX_SIZE * DBOX_SIZE * 4);
    static Mat43 pal[RM_MAX_BONES];
    // (the check: --shirt with the renders draws the theme's decal tee on them as a match builds it, decal_boxes.toml and all, the back
    // seen from behind instead of the model turned; the same projection)
    SuitDrawn *sd = SU.dbox_decal ? suitdraw_build_now(S.be, fighter, S.m.costume.slot) : NULL;
    if (sd && !suitdraw_ready(sd)) suitdraw_release(sd), sd = NULL;
    if (sd) suit_log("%s: decal check: %s", fighter, suitdraw_log(sd));
    for (int view = 0; view < 2; view++) {
        // the back: the palette turned half round about the vertical through ctr (p' = 2 ctr - p across, the same up)
        for (u32 i = 0; i < s_npal; i++) {
            pal[i] = s_pal[i];
            if (!view || sd) continue;
            for (int r = 0; r < 4; r++) {
                const V3 a = v3(s_pal[i].m[r][0], s_pal[i].m[r][1], s_pal[i].m[r][2]);
                V3 b = v3(-a.x, a.y, -a.z);
                if (r == 3) b = v3(2.0F * ctr.x - a.x, a.y, 2.0F * ctr.z - a.z);
                pal[i].m[r][0] = b.x, pal[i].m[r][1] = b.y, pal[i].m[r][2] = b.z;
            }
        }
        const f32 dist = depth + size;
        const V3 eye = add(ctr, mul(fwd, sd && view ? -dist : dist));
        f32 view_m[16], proj[16], vp[16];
        mesh_mat_lookat(view_m, Vec3{ eye.x, eye.y, eye.z }, Vec3{ ctr.x, ctr.y, ctr.z }, Vec3{ 0, 1, 0 });
        const f32 h = 0.5F * size, n = 0.01F * size, fz = dist + depth + size;
        memset(proj, 0, sizeof proj);
        proj[0] = 1.0F / h, proj[5] = 1.0F / h, proj[10] = -2.0F / (fz - n), proj[14] = -(fz + n) / (fz - n), proj[15] = 1.0F;
        mesh_mat_mul(vp, proj, view_m);
        mesh_target_begin(t, 0.30F, 0.31F, 0.34F);
        MeshView v;
        memset(&v, 0, sizeof v);
        memcpy(v.view_proj, vp, sizeof v.view_proj);
        memcpy(v.view, view_m, sizeof v.view);
        S.be->light(&v);
        mesh_set_recolor(NULL, 0);
        if (sd) suit_shirt_draw(sd, &v, 1000u * (u32)view);
        else mesh_draw(S.gpu, s_parts, s_nparts, pal, s_npal, &v);
        mesh_target_end(t);
        if (!mesh_target_read(t, px.data())) {
            suit_log("%s: decal boxes: readback failed", fighter);
            return;
        }
        for (u32 y = 0; y < DBOX_SIZE; y++)   // (rows bottom-up; the halving: a 2x2 mean)
            for (u32 x = 0; x < DBOX_SIZE; x++) {
                f32 acc[3] = { 0, 0, 0 };
                for (u32 sy = 0; sy < DBOX_SS; sy++)
                    for (u32 sx = 0; sx < DBOX_SS; sx++) {
                        const f32 *q = &px[((size_t)(N - 1 - (y * DBOX_SS + sy)) * N + x * DBOX_SS + sx) * 4];
                        for (int k = 0; k < 3; k++) acc[k] += fminf(fmaxf(q[k], 0.0F), 1.0F);
                    }
                u8 *o = &img[((size_t)y * DBOX_SIZE + x) * 4];
                for (int k = 0; k < 3; k++) o[k] = (u8)(acc[k] / (DBOX_SS * DBOX_SS) * 255.0F + 0.5F);
                o[3] = 255;
            }
        snprintf(path, sizeof path, "%s/%s_%s.png", dir, fighter, view ? "back" : "front");
        if (!write_png(path, img.data(), DBOX_SIZE, DBOX_SIZE)) suit_log("couldn't write %s", path);
    }
    if (sd) suitdraw_release(sd);
    // the projection
    snprintf(path, sizeof path, "%s/%s.json", dir, fighter);
    FILE *f = fopen(path, "w");
    if (!f) {
        suit_log("couldn't write %s", path);
        return;
    }
    fprintf(f, "{\"game\": \"%s\", \"fighter\": \"%s\", \"costume\": \"%s\", \"size\": %d, \"upp\": %.8g, ", S.be->game, fighter, S.m.costume.label, DBOX_SIZE,
            (double)(size / DBOX_SIZE));
    dbox_json_v3(f, "centre", ctr), dbox_json_v3(f, "front_axis", fwd), dbox_json_v3(f, "front_axis_measured", fwd_raw), dbox_json_v3(f, "up", U);
    fprintf(f, "\"views\": {\"front\": {");
    dbox_json_v3(f, "right", R), dbox_json_v3(f, "up", U), dbox_json_v3(f, "look", mul(fwd, -1.0F), false);
    fprintf(f, "}, \"back\": {");
    dbox_json_v3(f, "right", mul(R, -1.0F)), dbox_json_v3(f, "up", U), dbox_json_v3(f, "look", fwd, false);
    fprintf(f, "}}, \"anchor\": {\"joint\": %d, \"name\": \"%s\", ", (int)root, root >= 0 ? &jn[(size_t)root * 32] : "");
    dbox_json_m(f, "bind", &root_bind), fprintf(f, ", "), dbox_json_m(f, "reference", &root_ref);
    fprintf(f, "}, \"bounds\": {\"right\": [%.6g, %.6g], \"up\": [%.6g, %.6g], \"front\": [%.6g, %.6g]}}\n", (double)r0, (double)r1, (double)u0, (double)u1, (double)f0, (double)f1);
    fclose(f);
    suit_log("%s: decal boxes: %s/%s_{front,back}.png, anchor %s", fighter, dir, fighter, root >= 0 ? &jn[(size_t)root * 32] : "none");
}

// --- the batch -----------------------------------------------------------------------------------------------------------

void suit_batch_start(const char *games, bool detect)
{
    SuitBatch &B = SU.batch;
    suitfile_free(B.file);
    B = SuitBatch();
    B.detect = detect;
    const bool dbox = !detect && S.args.decal_boxes && S.args.decal_boxes[0];
    SU.shirt = !detect && !dbox && S.args.suit_shirt && S.args.suit_shirt[0] && suit_shirt_setup();
    SU.dbox_decal = dbox && S.args.suit_shirt && S.args.suit_shirt[0] && suit_shirt_setup();
    suit_sheet_scale();
    suit_load_sets();
    const StudioBackend *bes[8];
    s32 nb = studio_backends(bes, 8);
    for (s32 i = 0; i < nb; i++)
        if (!strcmp(games, "all") ? bes[i]->available() : !strcmp(bes[i]->game, games)) B.games.push_back(bes[i]);
    B.on = !B.games.empty();
    B.gi = 0, B.st = SuitBatch::B_GAME;
    SU.show_suit = SU.show_body = true;
    SU.colorize = getenv("SUIT_COLORIZE") != NULL;   // (the regions in colours on the sheets)
    if (!B.on) suit_log("no game named %s is open", games);
}

void suit_batch_finish_game()
{
    SuitBatch &B = SU.batch;
    const char *game = B.games[B.gi]->game;
    suit_sheet_flush();
    if (B.detect) {
        if (suit_save_file(B.file, game)) suit_log("wrote %s/%s.toml", suit_dir(), game);
        else suit_log("couldn't write %s/%s.toml", suit_dir(), game);
    }
    auto join = [](const std::vector<std::string> &v) {
        std::string s;
        for (const std::string &x : v) s += (s.empty() ? "" : ", ") + x;
        return s.empty() ? std::string("none") : s;
    };
    suit_log("%s summary: %d fighters (%d costumes, %d with a block of their own); humanoid %d, band %d, none %d; skirts %d; kept manual %d; load failures %d; %.0f s",
             game, B.n_fighters, B.n_costumes, B.n_costume_blocks, B.n_humanoid, B.n_band, B.n_none, B.n_skirt, B.n_kept, B.n_failed,
             (double)(SDL_GetTicks() / 1000.0 - B.t_game));
    if (SU.shirt) suit_log("%s shirt: %d tiles (unique models), %d recolours left out", game, B.n_shirt_tiles, B.n_dupes);
    suit_log("%s band: %s", game, join(B.bands).c_str());
    suit_log("%s none: %s", game, join(B.nones).c_str());
    suit_log("%s skirt: %s", game, join(B.skirts).c_str());
    suitfile_free(B.file);
    B.file = NULL;
    B.gi++;
    if (B.gi >= B.games.size()) B.on = false;
    else B.st = SuitBatch::B_GAME;
}

// The fighters that wear a skirt (or a dress) by default: the player's list, in the file afterwards (skirt = true).
// (the games' folder names: Peach, Daisy, Zelda, Zero Suit Samus, Palutena, Lucina, Rosalina, the Wii Fit Trainer, Bayonetta, Pyra,
// Mythra, Isabelle)
bool suit_default_skirt(const char *f)
{
    static const char *const kSkirt[] = { "peach", "daisy", "zelda", "szerosuit", "sszerosuit", "zerosuitsamus", "palutena", "lucina", "rosetta",
                                          "wiifit", "bayonetta", "eflame", "elight", "shizue", NULL };
    for (int i = 0; kSkirt[i]; i++)
        if (!strcasecmp(kSkirt[i], f)) return true;
    return false;
}

// Whether two entries give the same regions, hidden draws and skirt (a costume's block is written only where they differ).
bool suit_same_regions(const SuitEntry &a, const SuitEntry &b) { return suit_entry_hash(&a) == suit_entry_hash(&b) && a.skirt == b.skirt; }

void suit_batch_process()
{
    SuitBatch &B = SU.batch;
    const char *name = S.m.fighter;
    const bool c0 = S.cur_cos == 0;
    if (S.args.decal_boxes && S.args.decal_boxes[0] && !B.detect) {   // (the decal boxes' renders: the default costume, plain)
        if (c0) B.n_fighters++, suit_open_file(), suit_dbox_render();
        return;
    }
    char key[16];
    eye_costume_key(S.m.costume.label, key, sizeof key);
    if (c0) B.n_fighters++;
    B.n_costumes++;
    SuitEntry *ent = suitfile_get(B.file, name, c0 ? NULL : key);
    const bool keep = ent && suit_entry_tweaked(ent);
    suit_open_file();
    if (B.detect) {   // (the studio's copy of the file is the batch's while it writes)
        suitfile_free(SU.file);
        SU.file = NULL;
        char p[760];
        suit_file_path(p, sizeof p, S.be->game);
        SU.file = suitfile_load(p);
        snprintf(SU.file_game, sizeof SU.file_game, "%s", S.be->game);
    }
    // the automatic entry: costume 0's kept for its costumes; a costume's own block where its model's regions differ from it
    bool force = B.detect && !keep, own_block = false, ok = false;
    if (B.detect && (ok = suit_classify(true))) {
        if (c0) B.auto0 = SU.cur, B.have_auto0 = true;
        else if (!keep) own_block = !B.have_auto0 || !suit_same_regions(SU.cur, B.auto0);
    }
    if (B.detect && !c0 && !keep && !own_block) force = false;   // (the costume takes the fighter's entry)
    if (!force) ok = suit_classify(false);   // (else the automatic entry just made)
    if (!ok) {
        if (c0) B.n_none++, B.nones.push_back(std::string(name) + " (no skeleton)");
        if (c0 && !SU.shirt) suit_sheet_tile(name, "NO SKELETON", 2);
        if (SU.shirt) suit_log("%s c%02d: no skeleton: no tee", name, (int)S.cur_cos);
        return;
    }
    if (keep && c0) B.n_kept++;
    suit_regions();
    suit_build();
    if (!SU.built && (c0 || own_block)) {
        snprintf(SU.cur.body, sizeof SU.cur.body, "none");
        snprintf(SU.note, sizeof SU.note, "none: nothing to shell (no torso or legs found)");
    }
    if (force && (c0 || own_block)) {
        SuitEntry *e = suitfile_put(B.file, name, c0 ? NULL : key);
        *e = SU.cur;
        e->set = true;
        if (!c0) {
            char note[200];
            snprintf(note, sizeof note, "%s: the costume's model differs from c00's (%s)", key, SU.note);
            suitfile_note(B.file, name, key, note);
            B.n_costume_blocks++;
        } else {
            suitfile_note(B.file, name, NULL, SU.note);
        }
    }
    char label[48];
    snprintf(label, sizeof label, "%s%s%s", name, c0 ? "" : ".", c0 ? "" : key);
    const bool band = !strcmp(SU.cur.body, "band"), none = !strcmp(SU.cur.body, "none");
    if (c0) {
        if (none) B.n_none++, B.nones.push_back(name);
        else if (band) B.n_band++, B.bands.push_back(name);
        else B.n_humanoid++;
        if (SU.cur.skirt && SU.skirt) B.n_skirt++, B.skirts.push_back(name);
    }
    suit_log("%s: %s%s, %u/%u triangles, %d hidden, %s", label, SU.cur.body, SU.cur.skirt ? " + skirt" : "", SU.info.tris_shell, SU.info.tris_in, (int)SU.cur.nhide,
             keep ? "kept (manual)" : own_block ? "auto (its own block)" : B.detect && c0 ? "auto" : B.detect ? "as c00" : "from the file");
    if (getenv("SUIT_DEBUG")) suit_log("  %s", SU.msg);
    // the shirt sheet: each costume whose model isn't a recolour of one drawn already
    if (SU.shirt) {
        if (c0) B.sigs.clear();
        const SuitModelSig sig = suit_model_sig();
        bool dup = false;
        for (const SuitModelSig &x : B.sigs) dup |= suit_model_alike(x, sig);
        char sl[48];
        snprintf(sl, sizeof sl, "%s c%02d", name, (int)S.cur_cos);
        if (dup) {
            B.n_dupes++;
            if (getenv("SUIT_DEBUG")) suit_log("%s: a recolour of a model drawn already: no tile", sl);
            return;
        }
        B.sigs.push_back(sig);
        suit_shirt_tile(sl);
        return;
    }
    // the sheet: costume 0, and each costume with a block of its own
    const SuitEntry *ce = c0 ? NULL : suitfile_get(B.file, name, key);
    if (!c0 && !ce) return;
    char l2[56];
    snprintf(l2, sizeof l2, "%s%s %s H%d %u%%", SU.topo ? "TOPO " : "", SU.cur.body, SU.cur.skirt ? "SKIRT" : "", (int)SU.cur.nhide,
             SU.info.tris_in_shown ? 100u * SU.info.tris_shell_shown / SU.info.tris_in_shown : 0u);   // (of what the tile shows)
    suit_sheet_tile(label, l2, none ? 2 : band ? 1 : 0);
}

bool suit_batch_step()
{
    SuitBatch &B = SU.batch;
    if (!B.on) return false;
    if (B.st == SuitBatch::B_GAME) {
        if (S.job) return false;
        const StudioBackend *be = B.games[B.gi];
        if (!be->available()) {
            suit_log("%s isn't open", be->game);
            B.gi++;
            if (B.gi >= B.games.size()) B.on = false;
            return B.on;
        }
        if (be != S.be || !S.nf) switch_game(be, NULL, 0);
        if (S.be != be) {
            B.gi++;
            if (B.gi >= B.games.size()) B.on = false;
            return B.on;
        }
        B.order.clear();
        char want[512];
        snprintf(want, sizeof want, ",%s,", S.args.grid ? S.args.grid : "");
        for (s32 i = 0; i < S.nf; i++) {
            char k[48];
            snprintf(k, sizeof k, ",%s,", S.names[i]);
            if (!S.args.grid || !S.args.grid[0] || strstr(want, k)) B.order.push_back(i);
        }
        B.fi = 0, B.ci = 0, B.have_auto0 = false;
        B.n_fighters = B.n_humanoid = B.n_band = B.n_none = B.n_skirt = B.n_kept = B.n_failed = B.n_costumes = B.n_costume_blocks = 0;   // (the game's own)
        B.bands.clear(), B.nones.clear(), B.skirts.clear();
        B.t_game = SDL_GetTicks() / 1000.0;
        char p[760];
        suit_file_path(p, sizeof p, be->game);
        B.file = suitfile_load(p);
        suit_sheet_clear_pages();
        SU.sheet.tiles.clear(), SU.sheet.page = 0;
        const bool part = S.args.grid && S.args.grid[0];
        snprintf(SU.sheet.name, sizeof SU.sheet.name, "%s%s%s%s%s", be->game, SU.shirt ? "_shirt" : "", part ? "_grid" : "", SU.set && !SU.shirt ? "_" : "",
                 SU.set && !SU.shirt ? SU.sets.set[SU.set].name : "");
        B.n_shirt_tiles = B.n_dupes = 0;
        B.st = SuitBatch::B_ISSUE;
        suit_log("%s: %d fighters, %s", be->game, (int)B.order.size(), B.detect ? "auto regions" : "the sheet from the file");
        return true;
    }
    if (B.st == SuitBatch::B_ISSUE) {
        if (S.job) return false;
        if (B.fi >= B.order.size()) {
            suit_batch_finish_game();
            return B.on;
        }
        const s32 idx = B.order[B.fi];
        StudioCostume cos[MAX_COSTUMES];
        const s32 nc = S.be->costumes(S.names[idx], cos, MAX_COSTUMES);
        if (nc <= 0 || B.ci >= nc || (B.ci > 0 && (getenv("SUIT_COSTUME0_ONLY") || (S.args.decal_boxes && S.args.decal_boxes[0])))) {   // (the fighter done: the next one)
            B.fi++, B.ci = 0, B.have_auto0 = false;
            return true;
        }
        B.nc = nc;
        snprintf(B.want_fighter, sizeof B.want_fighter, "%s", S.names[idx]);
        B.err0 = S.load_err;
        S.cur = idx, S.ncos = nc, S.cur_cos = B.ci;
        memcpy(S.cos, cos, sizeof(StudioCostume) * (size_t)nc);
        request_load(S.names[idx], &cos[B.ci], false);
        B.st = SuitBatch::B_WAIT;
        return true;
    }
    pump_loads();
    if (S.job || S.want_load) return false;
    B.st = SuitBatch::B_ISSUE;
    if (S.load_err != B.err0 || !S.have || strcmp(S.m.fighter, B.want_fighter)) {
        suit_log("%s c%d: load failed (%s)", B.want_fighter, (int)B.ci, S.status);
        B.n_failed++;
        if (B.ci == 0) B.fi++, B.have_auto0 = false;
        else B.ci++;
        return true;
    }
    suit_batch_process();
    SU.loaded = true;
    B.ci++;   // (the next costume; past the last, the next fighter: B_ISSUE)
    return true;
}

void suit_pre_frame()
{
    if (!SU.batch.on) return;
    const f64 t0 = SDL_GetTicks() / 1000.0;
    while (SU.batch.on && suit_batch_step() && SDL_GetTicks() / 1000.0 - t0 < 1.5) {
    }
}
