// ult_vfx_emodel.inc — the effect models (PB-W-UFX-MODELS; claims ult.eff.handle-model, ult.vfx.effect-model). Included by ult_vfx.c.
//
// A handle whose third word names an effect model (UltEffHandle.model) plays that model folder beside its emitter set, or alone: SYS_FLYING_PLATE (the
// respawn platform, model only), Cloud's Limit gauge and Cross Slash strokes, Zero Suit Samus's Plasma Whip, Bayonetta's flurry arcs, Zelda's up smash
// traces, the Final Smashes' cards (74 handles in 17 packages, 32 with no set: ulteffecttool PKG models). The model (ult_effmodel.h) is imported on first
// use and kept; it plays from frame 0 at the instance's age on the instance's place and axes (the same frame its emitters get: inst_place / inst_axes, the
// request's rotation and size), and the instance lives at least the clip's frame count. Each instance alive at once takes its own GPU copy of the model
// (its materials move on its own frame: VfxGpu.model_part_material), up to UV_MPOOL per model; the copies are reused, freed with the adapter.
// Drawn as a VFX model op with the fighters' light (the SFX_PBS materials are the fighters' and the stages' programs). SM_ULTFX_NOMODEL=1: not played.

#define UV_MODELS 64   // (deferral registers every folder of the loaded packages at once: ult_vfx_models_defer)
#define UV_MPOOL 6
#define UV_MJ 16   // joints read per model (the most a rigged handle's elements name: Sonic's final, 8)

struct UvModel {
    char dir[160];
    u8 state;                 // 1 loaded, 2 failed, 0 wanted (deferral: the app hands it over, ult_vfx_model_put)
    u8 listed;                // (deferral) given to the app by ult_vfx_models_wanted
    UltEffModel em;
    void *gpu[UV_MPOOL];
    u8 taken[UV_MPOOL];       // this frame's draw: copy k already posed for an instance
    // PB-W-UFX-MODELS2 (claim ult.eff.group-joint): the joints its handles' group elements ride, read from the folder's skeleton and clip on first use
    // (whether or not the folder has meshes): jm[f * nj + k] is joint k's model-space matrix on frame f; jread 1 read, 2 none
    char jn[UV_MJ][ULT_EFF_NAME];
    u32 nj, jframes;
    RmMtx34 *jm;
    u8 jread;
};

// The model folder of package pk's handle h (index + 1 into u->mdl, loaded on first use whether or not it imports), 0 none.
static u16 emodel_find(UltVfx *u, s32 pk, s32 h)
{
    const UltEff *e = pk >= 0 && pk < UV_PKGS ? u->pkg[pk].eff : NULL;
    if (!e || h < 0 || h >= (s32)e->nh || e->h[h].model < 0) return 0;
    char dir[160];
    ult_effmodel_dir(u->pkg[pk].name, e->mname[e->h[h].model], dir, sizeof dir);
    for (u32 i = 0; i < u->nmdl; i++)
        if (!strcmp(u->mdl[i].dir, dir)) return (u16)(i + 1);
    if (u->nmdl >= UV_MODELS) return 0;
    if (!u->mdl) u->mdl = calloc(UV_MODELS, sizeof *u->mdl);
    struct UvModel *m = &u->mdl[u->nmdl++];
    snprintf(m->dir, sizeof m->dir, "%s", dir);
    if (u->models_defer) return (u16)u->nmdl;   // (state 0: wanted; the step goes on without it)
    char err[160];
    m->state = ult_effmodel_load(dir, &m->em, err, sizeof err) ? 1 : 2;
    if (m->state != 1) {
        if (getenv("SM_ULTFX_DBG")) fprintf(stderr, "uvmodel %s: %s\n", dir, err);
        return (u16)u->nmdl;
    }
    if (u->gpu.model_warm) u->gpu.model_warm(u->gpu.user, &m->em.m.rm);
    return (u16)u->nmdl;
}

// The model of package pk's handle h (index + 1 into u->mdl), 0 none or not loadable (a skeleton-only folder: its joints only, emodel_find).
static u16 emodel_of(UltVfx *u, s32 pk, s32 h)
{
    static int off = -1;
    if (off < 0) off = getenv("SM_ULTFX_NOMODEL") != NULL;
    if (off) return 0;
    const u16 k = emodel_find(u, pk, h);
    return k && u->mdl[k - 1].state == 1 ? k : 0;
}

// ---- PB-W-UFX-MODELS2: the group elements on the model's joints (claim ult.eff.group-joint) ----
// A handle with an effect model whose group elements name joints (ult_eff_handle_rigged: Cloud's Cross Slash strokes on kyoR / kyoL, Zero Suit Samus's
// Plasma Whip on CatchA1 .. A6, Bayonetta's flurry skulls, Zelda's up smash traces, Rosalina's arcs, Diddy's barrel break) starts each element as an instance
// of its own, on its frame of the model's clip (the element word's low half), placed every frame on that joint of the model as the model is placed (the
// request's place, axes and size: emodel_draw's), so the set is carried along the clip's path (the stroke's sweep, the whip's links). A handle without a set of
// its own is element 0 itself (its first element's set, ult_eff.c); with one, every element is a companion. SM_ULTFX_NORIG=1: the old reading (the distinct
// sets at the request's place, ult.eff.handle-group).

static s32 emodel_joint_slot(UltVfx *u, u16 mi, const char *name)
{
    struct UvModel *m = &u->mdl[mi - 1];
    for (u32 k = 0; k < m->nj; k++)
        if (!strcmp(m->jn[k], name)) return (s32)k;
    if (m->nj >= UV_MJ) return -1;
    snprintf(m->jn[m->nj], sizeof m->jn[m->nj], "%s", name);
    free(m->jm), m->jm = NULL, m->jread = 0;   // (read again with the new name)
    return (s32)m->nj++;
}

// Joint `slot`'s model-space matrix on `frame` (held at the clip's last), false when the folder has no skeleton.
static bool emodel_joint_at(UltVfx *u, u16 mi, s32 slot, u32 frame, RmMtx34 *out)
{
    struct UvModel *m = &u->mdl[mi - 1];
    if (m->state == 0) return false;   // (wanted, not handed over yet: its joints are read once it is, from the files its load fetched)
    if (!m->jread) {
        const char *nm[UV_MJ];
        for (u32 k = 0; k < m->nj; k++) nm[k] = m->jn[k];
        m->jm = ult_effmodel_joints(m->dir, nm, m->nj, &m->jframes);
        m->jread = m->jm ? 1 : 2;
        if (getenv("SM_ULTFX_DBG")) {
            fprintf(stderr, "uvrig %s: %u joints, %u frames, %s\n", m->dir, m->nj, m->jframes, m->jm ? "read" : "none");
            for (u32 f = 0; m->jm && f < m->jframes; f += (m->jframes > 8 ? m->jframes / 8 : 1))
                for (u32 k = 0; k < m->nj; k++) {
                    const RmMtx34 *q = &m->jm[(size_t)f * m->nj + k];
                    fprintf(stderr, "uvrig   f %u %s t %.2f %.2f %.2f x %.2f %.2f %.2f y %.2f %.2f %.2f\n", f, m->jn[k], (double)q->m[0][3], (double)q->m[1][3], (double)q->m[2][3],
                            (double)q->m[0][0], (double)q->m[1][0], (double)q->m[2][0], (double)q->m[0][1], (double)q->m[1][1], (double)q->m[2][1]);
                }
        }
    }
    if (m->jread != 1 || slot < 0 || (u32)slot >= m->nj || !m->jframes) return false;
    const u32 f = frame < m->jframes ? frame : m->jframes - 1;
    *out = m->jm[(size_t)f * m->nj + (u32)slot];
    return true;
}

// element k of the main instance's handle started beside it (its age the main's less its frame)
static void emodel_rig_element(UltVfx *u, UvInst *in, u32 k)
{
    const UltEff *e = u->pkg[in->pkg].eff;
    const UltEffHandle *hd = &e->h[in->handle];
    const u32 g = hd->grp_start - 1u + k;
    const u32 frm = e->gel_frame[g];
    UvInst *s = inst_start(u, in->pkg, in->handle);
    if (!s) return;
    const u32 seed = s->seed;
    *s = *in;
    s->seed = seed;
    s->mdl = 0, s->gpend = 0, s->cause = 0;   // (the model and the pending elements are the main instance's)
    s->fresh = true, s->facc = 0.0F;
    s->age = in->age > frm ? in->age - frm : 0;
    s->set = e->gel_set[g];
    s->end = set_end(e, s->set, strcmp(u->pkg[in->pkg].name, "common") != 0 && strncmp(u->pkg[in->pkg].name, "stage", 5) != 0);
    s->rig = in->rig, s->gfrm = (u16)frm;
    s->gj = (s8)emodel_joint_slot(u, in->rig, e->gel_joint[g]);
    memset(s->hok, 0, sizeof s->hok);   // (its own frame history from its first draw)
    memset(s->dbase, 0, sizeof s->dbase);
}

// start_extras's part for a rigged handle: true when it took the handle's elements (none are started the old way then)
static bool emodel_rig_start(UltVfx *u, UvInst *in)
{
    static int off = -1;
    if (off < 0) off = getenv("SM_ULTFX_NORIG") != NULL;
    const UltEff *e = u->pkg[in->pkg].eff;
    if (off || !ult_eff_handle_rigged(e, (u32)in->handle)) return false;
    const u16 mi = emodel_find(u, in->pkg, in->handle);
    if (!mi) return false;
    const UltEffHandle *hd = &e->h[in->handle];
    u32 k0 = 0;
    if (e->h[in->handle].set >= 0 && hd->grp_start && hd->grp_start - 1u < e->ngel && e->h[in->handle].set == e->gel_set[hd->grp_start - 1u] &&
        e->gel_joint[hd->grp_start - 1u][0]) {
        // (no set of its own: the handle's set is its first element's, ult_eff.c; the main instance is element 0 on its joint, from frame 0. A set of its own
        // equal to element 0's would be taken for this too: no rigged handle has one)
        in->rig = mi, in->gfrm = 0;
        in->gj = (s8)emodel_joint_slot(u, mi, e->gel_joint[hd->grp_start - 1u]);
        k0 = 1;
    }
    in->rig = in->rig ? in->rig : mi;   // (the main instance keeps the model for its elements' starts)
    for (u32 k = k0; k < hd->grp_count && k < 32; k++) {
        const u32 g = hd->grp_start - 1u + k;
        if (g < e->ngel && e->gel_set[g] >= 0) in->gpend |= 1u << k;
    }
    if (k0 == 0) in->gj = -1;   // (a set of its own: the main instance stands at the request's place)
    {   // the main instance lives at least to its last element's start (its emitters may end sooner)
        u32 last = 0;
        for (u32 k = 0; k < hd->grp_count && k < 32; k++)
            if ((in->gpend >> k) & 1u) last = e->gel_frame[hd->grp_start - 1u + k] > last ? e->gel_frame[hd->grp_start - 1u + k] : last;
        if (in->end < last + 1) in->end = last + 1;
    }
    emodel_rig_due(u, in);
    return true;
}

static void emodel_rig_due(UltVfx *u, UvInst *in)
{
    const UltEff *e = u->pkg[in->pkg].eff;
    const UltEffHandle *hd = &e->h[in->handle];
    for (u32 k = 0; k < hd->grp_count && k < 32; k++)
        if (((in->gpend >> k) & 1u) && in->age >= e->gel_frame[hd->grp_start - 1u + k]) {
            in->gpend &= ~(1u << k);
            emodel_rig_element(u, in, k);
        }
}

// The instance's place moved onto its joint: pos and s_ax become the joint's world place and turn (the model placed as emodel_draw places it). False: not drawn.
static bool emodel_rig_place(UltVfx *u, const UvInst *in, f32 pos[3])
{
    if (in->gj < 0) return true;   // (a main instance with a set of its own: at the request's place)
    RmMtx34 j;
    if (!emodel_joint_at(u, in->rig, in->gj, in->age + in->gfrm, &j)) return true;
    const f32 sz = in->scale / (u->unit > 0.0F ? u->unit : 1.0F);
    f32 ax[3][3];   // the model's axes in the world (row c: model axis c), the request's rotation inside
    for (int c = 0; c < 3; c++) {
        f32 ev[3] = { c == 0 ? 1.0F : 0.0F, c == 1 ? 1.0F : 0.0F, c == 2 ? 1.0F : 0.0F }, v[3];
        req_rot(in, ev, v);
        for (int a = 0; a < 3; a++) ax[c][a] = s_ax_ok ? v[0] * s_ax[0][a] + v[1] * s_ax[1][a] + v[2] * s_ax[2][a] : v[a];
    }
    for (int a = 0; a < 3; a++) pos[a] += sz * (j.m[0][3] * ax[0][a] + j.m[1][3] * ax[1][a] + j.m[2][3] * ax[2][a]);
    // the joint's axes (column c of its matrix) in the world, unit length (its scale is not the set's)
    f32 nx[3][3];
    for (int c = 0; c < 3; c++) {
        f32 l = 0.0F;
        for (int a = 0; a < 3; a++) {
            nx[c][a] = j.m[0][c] * ax[0][a] + j.m[1][c] * ax[1][a] + j.m[2][c] * ax[2][a];
            l += nx[c][a] * nx[c][a];
        }
        l = sqrtf(l);
        if (l < 1e-6F) return false;   // (a joint scaled to nothing: hidden)
        for (int a = 0; a < 3; a++) nx[c][a] /= l;
    }
    memcpy(s_ax, nx, sizeof s_ax), s_ax_ok = true;
    return true;
}

// inst_start's part: the handle's model and the life it needs.
static void emodel_start(UltVfx *u, UvInst *in)
{
    in->mdl = emodel_of(u, in->pkg, in->handle);
    if (in->mdl && u->mdl[in->mdl - 1].em.frames > in->end) in->end = u->mdl[in->mdl - 1].em.frames;
}

// The instance's model, drawn at its age on its place (pos) and axes (s_ax when s_ax_ok, the world's otherwise; the request's 3-D rotation after them).
static void emodel_draw(UltVfx *u, const UvInst *in, const f32 pos[3], const VfxView *view, VfxDrawList *dl)
{
    struct UvModel *m = &u->mdl[in->mdl - 1];
    f32 fr = (f32)in->age + in->mframe;   // (PT-U-UI: a frame set by the status code, MA_MSC_EFFECT_SET_FRAME, moves the clip's start)
    // PT-U-UI (claim ult.cloud.limit-gauge-fx): a looping set's model (handle flag 0x100) holds its clip's last frame while the instance stands: Cloud's MAX bar (9 frames,
    // its bar's texture offset ending at -0.4, the cyan) and the gauge's cursor (101) show until the status code kills them 60 frames after the charge, the bar cyan throughout
    // (sp_cloud_limit_gaugefx 1060, 1105: played over, it was pink at frame 1). Played once, they were gone after their clip.
    if (fr >= (f32)m->em.frames && (u->pkg[in->pkg].eff->h[in->handle].flags & 0x100) && m->em.frames) fr = (f32)(m->em.frames - 1);
    if (fr >= (f32)m->em.frames || fr < 0.0F) return;   // (played out: an instance that stays past it shows its emitters only)
    s32 k = -1;
    for (s32 j = 0; j < UV_MPOOL && k < 0; j++)
        if (!m->taken[j]) k = j;
    if (k < 0) return;
    void *g = NULL;
    if (u->gpu.model_create) {
        if (!m->gpu[k]) m->gpu[k] = u->gpu.model_create(u->gpu.user, &m->em.m.rm);
        g = m->gpu[k];
        if (!g) return;
    } else if (u->count_models) {
        g = m;   // (a tool's headless list: the op is counted, never drawn)
    } else {
        return;
    }
    m->taken[k] = 1;
    for (u32 i = 0; m->gpu[k] && u->gpu.model_part_material && i < m->em.nmat; i++) {
        RmDraw t;
        ult_effmodel_material(&m->em, i, fr, &t);
        u->gpu.model_part_material(u->gpu.user, g, (u32)m->em.mat[i].part, &t);
    }
    // the place: the request's size (in->scale is in the emitters' units: claim ult.vfx.unit), the instance's axes, the request's rotation inside them
    const f32 sz = in->scale / (u->unit > 0.0F ? u->unit : 1.0F);
    Mat43 place;
    for (int c = 0; c < 3; c++) {
        f32 e[3] = { c == 0 ? 1.0F : 0.0F, c == 1 ? 1.0F : 0.0F, c == 2 ? 1.0F : 0.0F }, v[3];
        req_rot(in, e, v);
        for (int a = 0; a < 3; a++) place.m[c][a] = sz * (s_ax_ok ? v[0] * s_ax[0][a] + v[1] * s_ax[1][a] + v[2] * s_ax[2][a] : v[a]);
    }
    // PT-U-UI (claim ult.vfx.effect-model-billboard): a folder whose skeleton has a camera billboard bone (kind 8, ult_billboard_bone: Cloud's Limit gauge, its cursor
    // and its full bar, TopN + locator1) faces the camera whatever the instance's axes: the model takes the camera's axes at the request's size. Its "top" frame
    // (the facing's turn) stood it edge on, a thin upright strip over his head. Only the root's child is turned this way; the bone's own offset is not kept.
    // SM_ULTFX_NOMODELBB=1: the instance's axes as before.
    if (m->em.m.nbb && view && !getenv("SM_ULTFX_NOMODELBB")) {
        for (int c = 0; c < 3; c++)
            for (int a = 0; a < 3; a++) place.m[c][a] = sz * view->inv_view[a][c];
    }
    place.m[3][0] = pos[0], place.m[3][1] = pos[1], place.m[3][2] = pos[2];
    static Mat43 pal[512];
    static u32 parts[256];
    u32 npal = 0;
    const u32 np = ult_effmodel_pose(&m->em, fr, &place, pal, 512, &npal, parts, 256);
    if (!np || !npal) return;
    if (dl->tagging) {
        char t[200];
        snprintf(t, sizeof t, "set=%s em=_model k=0 pkg=%s age=%u ent=%d size=%.4g org=%.4f,%.4f,%.4f", u->pkg[in->pkg].eff->h[in->handle].name, u->pkg[in->pkg].name,
                 (unsigned)in->age, (int)in->ent, (double)in->scale, (double)pos[0], (double)pos[1], (double)pos[2]);
        vfx_dl_tag(dl, t);
    }
    // the request's colour (set_rgb, UC_SET_COLOR) as the op's tint: Cloud's gauge cursor is set red (1, 0.056, 0.056) by his status code and is red in the game's frames
    // (sp_cloud_limit_gaugefx 1000); it was drawn white (PT-U-UI, claim ult.cloud.limit-gauge-fx).
    const bool tinted = in->tint[0] != 1.0F || in->tint[1] != 1.0F || in->tint[2] != 1.0F;
    const f32 tint[4] = { in->tint[0], in->tint[1], in->tint[2], 1.0F };
    vfx_dl_model(dl, g, parts, np, pal, npal, tinted ? tint : NULL);
    if (dl->nop && dl->op[dl->nop - 1].kind == VFX_OP_MODEL) {
        VfxOp *o = &dl->op[dl->nop - 1];
        o->mflags |= VFX_MODEL_NO_ZBIAS | VFX_MODEL_FIGHTER_LIGHT;   // (drawn where it is, lit as the fighters' materials are)
        o->game = SM_GAME_ULTIMATE;
    }
}

static void emodel_frame_begin(UltVfx *u)
{
    for (u32 i = 0; i < u->nmdl; i++) memset(u->mdl[i].taken, 0, sizeof u->mdl[i].taken);
}

static void emodel_free_all(UltVfx *u)
{
    for (u32 i = 0; i < u->nmdl; i++) {
        for (u32 k = 0; k < UV_MPOOL; k++)
            if (u->mdl[i].gpu[k] && u->gpu.model_destroy) u->gpu.model_destroy(u->gpu.user, u->mdl[i].gpu[k]);
        if (u->mdl[i].state == 1) ult_effmodel_free(&u->mdl[i].em);
        free(u->mdl[i].jm);
    }
    free(u->mdl);
    u->mdl = NULL, u->nmdl = 0;
}

void ult_vfx_set_count_models(UltVfx *u, bool on) { u->count_models = on; }

void ult_vfx_models_defer(UltVfx *u, bool on)
{
    if (!u) return;
    u->models_defer = on;
    if (!on) return;
    // every folder the loaded packages' handles name, wanted now (a handle's model is emodel_find's: registered, not loaded)
    for (s32 pk = 0; pk < UV_PKGS; pk++) {
        const UltEff *e = u->pkg[pk].eff;
        for (u32 h = 0; e && h < e->nh; h++)
            if (e->h[h].model >= 0) (void)emodel_find(u, pk, (s32)h);
    }
}

u32 ult_vfx_models_wanted(UltVfx *u, char (*dirs)[ULT_VFX_DIR], u32 cap)
{
    u32 n = 0;
    for (u32 i = 0; u && i < u->nmdl && n < cap; i++)
        if (u->mdl[i].state == 0 && !u->mdl[i].listed) {
            snprintf(dirs[n++], ULT_VFX_DIR, "%s", u->mdl[i].dir);
            u->mdl[i].listed = 1;
        }
    return n;
}

bool ult_vfx_model_put(UltVfx *u, const char *dir, UltEffModel *em)
{
    for (u32 i = 0; u && i < u->nmdl; i++) {
        struct UvModel *m = &u->mdl[i];
        if (m->state != 0 || strcmp(m->dir, dir)) continue;
        if (!em) {
            m->state = 2;
            return true;
        }
        m->em = *em;
        memset(em, 0, sizeof *em);
        m->state = 1;
        if (u->gpu.model_warm) u->gpu.model_warm(u->gpu.user, &m->em.m.rm);
        return true;
    }
    return false;
}

void ult_vfx_models_take(UltVfx *u, void (*fn)(void *user, const char *dir, UltEffModel *em), void *user)
{
    for (u32 i = 0; u && i < u->nmdl; i++) {
        struct UvModel *m = &u->mdl[i];
        if (m->state != 1) continue;
        for (u32 k = 0; k < UV_MPOOL; k++)   // (its GPU copies are this adapter's: the next one makes its own)
            if (m->gpu[k] && u->gpu.model_destroy) u->gpu.model_destroy(u->gpu.user, m->gpu[k]), m->gpu[k] = NULL;
        fn(user, m->dir, &m->em);
        memset(&m->em, 0, sizeof m->em);
        m->state = 2;   // (gone from this adapter: emodel_free_all leaves it)
    }
}
