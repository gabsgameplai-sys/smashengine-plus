// fuzz_adapt.c — the per-game part of the fuzzer's view of a fighter (fuzz_adapt.h). Read only.
#include "fuzz_adapt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_game.h"
#include "brawl_skel.h"
#include "brawl_status.h"
#include "melee_game.h"
#include "melee_specials.h"
#undef ATTR
#include "sm4sh_game.h"
#include "sm4sh_hit.h"
#include "ssb64_game.h"
#undef ATTR
#include "sm_path.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_status.h"
#include "ult_vfx_pbn2.h"

// --- pose against the rest pose -------------------------------------------------------------------------

static void bone_quat(const BonePose *b, f32 q[4])
{
    if (b->flags & SM_BONE_QUAT) memcpy(q, b->r, sizeof(f32) * 4);
    else anim_euler_to_quat(b->r, q);
    anim_quat_normalize(q);
}

// Joints of pose `b` whose local rotation or translation differs from the skeleton's rest pose.
static s32 posed_joints(const Skeleton *sk, const BonePose *b, u16 n)
{
    static BonePose rest[SM_MAX_BONES];
    anim_pose_rest(sk, rest);
    s32 posed = 0;
    for (u16 j = 0; j < n; j++) {
        f32 qa[4], qb[4];
        bone_quat(&b[j], qa);
        bone_quat(&rest[j], qb);
        f32 d = qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3];
        if (d < 0.0F) d = -d;
        Vec3 t = b[j].t, r = rest[j].t;
        f32 dt = sm_absf(t.x - r.x) + sm_absf(t.y - r.y) + sm_absf(t.z - r.z);
        f32 mag = sm_absf(r.x) + sm_absf(r.y) + sm_absf(r.z);
        if (d < 0.99999F || dt > 1e-3F * (mag > 1.0F ? mag : 1.0F)) posed++;
    }
    return posed;
}

static void pose_none(FuzzPose *o)
{
    memset(o, 0, sizeof *o);
    o->motion = -1;
    o->prev_status = -1;
}

// --- SSB64 -------------------------------------------------------------------------------------------------

static const char *ssb64_name(const World *w, const Entity *e)
{
    const StateDef *d = entity_state(w, e);
    return d ? d->name : NULL;
}

static void ssb64_pose(const World *w, const Entity *e, FuzzPose *o)
{
    pose_none(o);
    const SSB64Ext *x = (const SSB64Ext *)e->game_ext;
    const SSB64Char *c = (const SSB64Char *)entity_char(w, e);
    o->motion = x->motion_id;
    o->frame = x->anim_frame;
    o->hidden = x->is_invisible != 0;
    // The renderer poses SSB64 from the sim's joint matrices (SSB64Ext.world), which keep their last values when no
    // clip plays: a missing clip shows a frozen pose rather than the rest pose, so only the missing clip is reported.
    if (c && x->motion_id >= 0 && x->motion_id < c->nmotions)
        o->clip_missing = c->motions[x->motion_id].anim_file != 0 && c->clips[x->motion_id] == 0;
}

// --- Melee -------------------------------------------------------------------------------------------------

static const char *melee_name(const World *w, const Entity *e)
{
    const StateDef *d = entity_state(w, e);
    return d ? d->name : NULL;
}

static void melee_pose(const World *w, const Entity *e, FuzzPose *o)
{
    pose_none(o);
    const MeleeExt *x = melee_cext(e);
    const MeleeChar *c = (const MeleeChar *)entity_char(w, e);
    o->motion = x->anim_id;
    o->frame = x->anim_frame;
    // (the entrance hides the body; Yoshi's egg shell takes its place in the shield and the Egg Roll: models.c)
    o->hidden = melee_entry_hidden(e) || (c && c->base.kind == MELEE_FT_YOSHI && melee_yoshi_egg_shell(e));
    if (!c) return;
    if (x->anim_id >= 0 && x->anim_id < c->nactions) o->clip_missing = c->actions[x->anim_id].clip == 0 && c->actions[x->anim_id].clip_parts == 0;
    // the displayed pose is the sim's (Entity.pose.bone through the model's joint tree: models.c melee_draw_entity)
    u16 n = c->skel.njoints < SM_MAX_BONES ? c->skel.njoints : SM_MAX_BONES;
    if (!n) return;
    o->njoints = n;
    o->posed = posed_joints(&c->skel, e->pose.bone, n);
    o->have_pose = true;
    o->bones = e->pose.bone, o->skel = &c->skel;
}

// --- Brawl -------------------------------------------------------------------------------------------------

static const char *brawl_name(const World *w, const Entity *e)
{
    (void)w;
    return brawl_status_name(e->sm.id);
}

static void brawl_pose(const World *w, const Entity *e, FuzzPose *o)
{
    pose_none(o);
    const BrawlExt *x = brawl_cext(e);
    const BrawlChar *c = brawl_char(w, e);
    o->motion = x->motion;
    o->frame = x->frame;
    o->hidden = x->hidden != 0;
    o->prev_status = x->prev_status;
    o->turning = x->turn_step != 0;
    if (!c) return;
    // brawl_skel.c pose_raw: the motion's clip on the rest pose (a held victim takes its holder's: not compared; a command grab's
    // victim plays a motion its own file has no clip for, drawn with its holder's)
    if (brawl_skel_pose_borrowed(w, e)) return;
    if (x->motion >= 0 && (u32)x->motion < c->nsubs) o->clip_missing = c->subs[x->motion].clip == 0;
    u16 n = c->skel.njoints < SM_MAX_BONES ? c->skel.njoints : SM_MAX_BONES;
    if (!n || x->motion < 0 || (u32)x->motion >= c->nsubs) return;
    static BonePose b[SM_MAX_BONES];
    anim_pose_rest(&c->skel, b);
    if (c->subs[x->motion].clip) anim_pose_apply(world_clip(w, c->subs[x->motion].clip), x->frame, b, n);
    o->njoints = n;
    o->posed = posed_joints(&c->skel, b, n);
    o->have_pose = true;
    o->bones = b, o->skel = &c->skel;
}

// --- Smash 4 -----------------------------------------------------------------------------------------------

static const char *sm4sh_name(const World *w, const Entity *e)
{
    (void)w;
    return sm4sh_status_name(e->sm.id);
}

static void sm4sh_pose(const World *w, const Entity *e, FuzzPose *o)
{
    pose_none(o);
    const Sm4shExt *x = sm4sh_cext(e);
    const Sm4shChar *c = sm4sh_char(w, e);
    o->motion = x->motion;
    o->frame = x->frame;
    if (!c) return;
    const Sm4shMotionDef *m = x->motion >= 0 ? sm4sh_motion_def(w, e, x->motion) : NULL;
    // (a special capture's victim status whose motion has no file of its own holds its pose: Yoshi's egg, 0xED, sm4sh_inhale.c)
    o->clip_missing = x->motion >= 0 && !x->pose_frozen && (!m || !m->clip) && !sm4sh_inhale_victim_status(x->status);
    o->hidden = sm4sh_inhale_hidden(w, e);   // (swallowed, in the egg or the star: models.c doesn't draw it)
    u16 n = c->skel.njoints < SM_MAX_BONES ? c->skel.njoints : SM_MAX_BONES;
    static BonePose b[SM_MAX_BONES];
    if (!n || !sm4sh_pose_local(w, e, b)) return;
    o->njoints = n;
    o->posed = posed_joints(&c->skel, b, n);
    o->have_pose = true;
    o->bones = b, o->skel = &c->skel;
}

// --- Ultimate ----------------------------------------------------------------------------------------------

// A fighter's own status (from 0x1E0) has no name the engine keeps; the motion it plays names it for the report, in lower
// case as the motion's label ("special_hi_start"), so one move's findings group across the roster by what the move is
// (fuzz.py folds the special_* families) instead of by a number every fighter means something else by. The labels are
// the bundled community list (data/ParamLabels.csv), names only.
static const char *ult_motion_label(const World *w, const Entity *e)
{
    static UltLabels *labels;
    static bool tried;
    static struct { u64 h; char *s; } cache[1024];
    static u32 ncache;
    const UltExt *x = ult_cext(e);
    const UltMotionDef *m = x->motion >= 0 ? ult_motion_def(w, e, x->motion) : NULL;
    if (!m || !m->kind) return NULL;
    for (u32 i = 0; i < ncache; i++)
        if (cache[i].h == m->kind) return cache[i].s;
    if (!tried) {
        tried = true;
        char p[1024];
        snprintf(p, sizeof p, "%s/ParamLabels.csv", sm_data_dir());
        labels = ult_labels_new();
        if (ult_labels_load_csv(labels, p) <= 0) {
            ult_labels_free(labels);
            labels = NULL;
        }
    }
    const char *l = labels ? ult_label(labels, m->kind) : NULL;
    if (!l || ncache == 1024) return NULL;
    cache[ncache].h = m->kind;
    cache[ncache].s = strdup(l);
    return cache[ncache++].s;
}

static const char *ult_name(const World *w, const Entity *e)
{
    const char *n = ult_status_name(e->sm.id);
    // (a fighter's own statuses, from 0x1E0, share their numbers across fighters: the HUD's labels past that are Steve's)
    const CharData *c = entity_char(w, e);
    if (!n && (e->sm.id < 0x1E0 || (c && c->name && !strcmp(c->name, "pickel")))) n = ult_status_label(e->sm.id);
    if (!n && e->sm.id >= 0x1E0) n = ult_motion_label(w, e);
    return n;
}

static void ult_pose(const World *w, const Entity *e, FuzzPose *o)
{
    pose_none(o);
    const UltExt *x = ult_cext(e);
    const UltChar *c = ult_char(w, e);
    o->motion = x->motion;
    o->frame = x->frame;
    o->hidden = ult_body_unseen(e) || x->vis_off;   // (Yoshi's egg's victim, a form change's limbo, an Inhale's victim, VisibilityModule::set_whole(false): models.c ult_draw_entity hides the body)
    if (!c) return;
    const UltMotionDef *m = x->motion >= 0 ? ult_motion_def(w, e, x->motion) : NULL;
    o->clip_missing = x->motion >= 0 && !x->pose_frozen && (!m || !m->clip);
    u16 n = c->skel.njoints < SM_MAX_BONES ? c->skel.njoints : SM_MAX_BONES;
    if (!n) return;
    static BonePose b[SM_MAX_BONES];
    ult_pose_local(w, e, b);
    o->njoints = n;
    o->posed = posed_joints(&c->skel, b, n);
    o->have_pose = true;
    o->bones = b, o->skel = &c->skel;
}

// The draw code's props (engine/frontend/app/models.c): Kirby's copy hat is the donor's entry in the executable's hat table
// (ult_draw_kirby_hat_ex draws none without one); Steve's tool in hand is drawn by its material (ult_draw_pickel_held: none
// for materials 0 and 5).
static bool ult_prop_missing(const World *w, const Entity *e, char *out, size_t n)
{
    const UltChar *c = ult_char(w, e);
    if (!c || !c->base.name) return false;
    if (!strcmp(c->base.name, "kirby")) {
        const UltChar *d = ult_kirby_donor(w, e);
        if (d && d->base.name && !ult_kirby_copy_hat(d->base.name)) {
            snprintf(out, n, "copy hat of %s: not in the hat table", d->base.name);
            return true;
        }
    } else if (!strcmp(c->base.name, "pickel")) {
        const UltExt *x = ult_cext(e);
        if (x->pk_held >= 0 && x->pk_held < 4 && x->pk_tool_dur[x->pk_held] > 0.0F) {
            s32 mat = x->pk_tool_mat[x->pk_held];
            if (mat <= 0 || mat >= 7 || mat == 5) {
                snprintf(out, n, "tool %d in hand of material %d: nothing drawn", x->pk_held, mat);
                return true;
            }
        }
    }
    return false;
}

static const FuzzAdapter kAdapters[] = {
    { SM_GAME_SSB64, "ssb64", "pupupu", ssb64_name, ssb64_pose, NULL, NULL },
    { SM_GAME_MELEE, "melee", "last", melee_name, melee_pose, NULL, NULL },
    { SM_GAME_BRAWL, "brawl", "FINAL", brawl_name, brawl_pose, NULL, brawl_skel_pose_draw },
    { SM_GAME_SM4SH, "sm4sh", "End_f", sm4sh_name, sm4sh_pose, NULL, sm4sh_pose_world },
    { SM_GAME_ULTIMATE, "ultimate", "fd", ult_name, ult_pose, ult_prop_missing, ult_pose_world },
};

const FuzzAdapter *fuzz_adapter(GameId game)
{
    for (u32 i = 0; i < sizeof kAdapters / sizeof kAdapters[0]; i++)
        if (kAdapters[i].game == game) return &kAdapters[i];
    return NULL;
}
