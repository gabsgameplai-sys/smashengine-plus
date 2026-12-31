// sm4sh_match.c — the Smash 4 module's match setup: the importer's data into MatchAssets.
//
// Everything the sim reads is loaded here, before tick 0 (the rollback contract, ARCHITECTURE §2.1):
// per fighter its fighter_param.bin entry and fighter_param_common.bin (as f32 arrays by field),
// every motion kind with an animation (its clip, end frame, loop flag, vl row, TransN's end
// translation, its ACMD game script), and its skeleton; the stage's collision.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "sm4sh_disc.h"
#include "sm_importreport.h"
#include "sm4sh_fighter.h"
#include "sm4sh_exe.h"
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_hit.h"
#include "sm4sh_item.h"
#include "sm4sh_msc.h"
#include "sm4sh_pikmin.h"
#include "sm4sh_stage.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"
#include "sm_be.h"
#include "sm_cache.h"

// Loader state (the image and its archive). Never read by the sim.
static Sm4shDisc *s_disc;
static Sm4shFs *s_fs;
static u64 s_source;   // the image's fingerprint (sm_cache.h), 

int sm4sh_open(const char *img, char *err, size_t errlen)
{
    if (s_fs) return 0;
    s_disc = sm4sh_disc_open(img, err, errlen);
    if (!s_disc) return 1;
    s_fs = sm4sh_fs_open(s_disc, true, err, errlen);
    // The engine's tables (the kind tables, fighter_param.bin's field numbers, the MSC script numbers) are the base
    // game's v16 and the 1.1.7 update's v304 (claim sm4sh.version.titles): another update would load with the wrong
    // ones, so it is refused here too (the game library refuses it earlier, with a hint; this catches --sm4sh-wua and
    // $SM4SH_WUA).
    u32 ver = s_fs ? (sm4sh_fs_patched(s_fs) ? sm4sh_disc_effective_version(s_disc) : sm4sh_disc_title_version(s_disc)) : 0;
    if (s_fs) importreport_note("sm4sh_open: effective version v%u (%s)", (unsigned)ver, sm4sh_fs_patched(s_fs) ? "the update's patch applied" : "the base game only");
    if (s_fs && !importreport_check(ver == 16 || ver == 304, "the engine's tables fit this version (sm4sh_open)", "v16 (base) or v304 (1.1.7)", "v%u", (unsigned)ver)) {
        snprintf(err, errlen, "Smash 4 v%u: the engine reads the base game (v16) or the 1.1.7 update (v304)", (unsigned)ver);
        sm4sh_fs_close(s_fs);
        s_fs = NULL;
    }
    if (!s_fs) {
        sm4sh_disc_close(s_disc);
        s_disc = NULL;
        return 1;
    }
    // The import cache's source identity: a .wua's own fingerprint; a folder of titles', made from the titles' files
    // (sm_cache_fingerprint_file is 0 for a folder: without this every Smash 4 cache, from the baked portraits on, was off).
    s_source = sm4sh_disc_is_wua(s_disc) ? sm_cache_fingerprint_file(img) : sm4sh_disc_folder_fingerprint(s_disc);
    return 0;
}

u64 sm4sh_source(void) { return s_fs ? s_source : 0; }

struct Sm4shFs *sm4sh_loader_fs(void) { return s_fs; }
struct Sm4shDisc *sm4sh_loader_disc(void) { return s_disc; }

int sm4sh_match_begin(MatchAssets *a, char *err, size_t errlen)
{
    if (!s_fs) {
        snprintf(err, errlen, "sm4sh_open first");
        return 1;
    }
    match_assets_add_game(a, &kSm4shGame);
    return 0;
}

// Each fighter's Thrown motions as each thrower plays them: the thrower's Thrown{F,B,Hi,Lw} animations
// posed on the held fighter's skeleton (by bone id), with the held fighter's own motion data otherwise
// (claim sm4sh.hit.thrown-anim).
void sm4sh_match_end(MatchAssets *a)
{
    for (u32 v = 0; v < a->nchars; v++) {
        if (!a->chars[v] || a->chars[v]->game != SM_GAME_SM4SH) continue;
        Sm4shChar *cv = (Sm4shChar *)a->chars[v];
        if (!cv->skel4 || cv->thrown) continue;
        cv->nthrown = a->nchars;
        cv->thrown = calloc(a->nchars, sizeof *cv->thrown);
        for (u32 t = 0; t < a->nchars; t++) {
            if (!a->chars[t] || a->chars[t]->game != SM_GAME_SM4SH) continue;
            const Sm4shChar *ct = (const Sm4shChar *)a->chars[t];
            for (u32 k = 0; k < SM4SH_THROWN_ALL; k++) {
                u32 kind = (u32)(k < SM4SH_THROWN_N ? sm4sh_thrown_kind((s32)k) : sm4sh_capt_kind(cv, k - SM4SH_THROWN_N));
                if (!ct->thrown_omo[k] || kind >= cv->nmotions) continue;
                const Clip *cl = sm4sh_clip_load(ct->thrown_omo[k], ct->thrown_size[k], cv->skel4, "Thrown", false, NULL);
                if (!cl) continue;
                Sm4shMotionDef *m = &cv->thrown[t][k];
                *m = cv->motions[kind];
                m->end = cl->length;
                m->clip = match_assets_add_clip(a, cl);
                if (k >= SM4SH_THROWN_N) m->loops = sm4sh_capt_loops(k - SM4SH_THROWN_N);   // (a capture motion's own: sm4sh_inhale.c kCaptMotion)
                m->root_moves = 0;
                for (int j = 0; j < 3; j++) m->trans_end[j] = 0.0F;
                if (cv->trans >= 0) {
                    static const u8 kCh[3] = { SM_CH_TRA_X, SM_CH_TRA_Y, SM_CH_TRA_Z };
                    for (int j = 0; j < 3; j++) {
                        const AnimTrack *tr = anim_find_track(cl, (u16)cv->trans, kCh[j]);
                        m->trans_end[j] = tr ? anim_track_eval(tr, cl->length) - anim_track_eval(tr, 0.0F) : 0.0F;
                        if (tr && tr->nseg > 1) m->root_moves = 1;
                    }
                }
            }
        }
    }
}

static f32 *param_floats(const Sm4shParamValue *v, u32 n)
{
    f32 *out = calloc(n ? n : 1, sizeof *out);
    for (u32 k = 0; k < n; k++) out[k] = (f32)sm4sh_param_num(&v[k]);
    return out;
}

static void weapon_msc(Sm4shWeaponDef *d);

static void msc_free(Sm4shChar *c)
{
    sm4sh_msc_free(c->msc);
    free(c->msc_bytes);
    for (u32 g = 0; g < c->nvl; g++) free(c->vl[g].v), free(c->vl[g].isint);
    free(c->vl);
    for (u32 i = 0; i < c->nweapons; i++) {
        sm4sh_msc_free(c->weapons[i].msc);
        free(c->weapons[i].msc_bytes);
        free(c->weapons[i].motion_hash);
        free(c->weapons[i].game);
        free(c->weapons[i].sound);
        free(c->weapons[i].limb_clip);
        const Skeleton *ls = &c->weapons[i].limb_sk;
        free((void *)ls->parent), free((void *)ls->rest_translate), free((void *)ls->rest_rotate), free((void *)ls->rest_scale);
        free((void *)ls->rest_quat);
    }
    free(c->weapons);
}

static void char_free(CharData *cd)
{
    Sm4shChar *c = (Sm4shChar *)cd;
    msc_free(c);
    free(c->fp);
    free(c->cp);
    free(c->motions);
    free(c->thrown);
    for (int k = 0; k < SM4SH_THROWN_ALL; k++) free(c->thrown_omo[k]);
    if (c->skel4) sm4sh_skeleton_free(c->skel4);
    free(c->skel4);
    free((void *)c->skel.parent);
    free((void *)c->skel.rest_translate);
    free((void *)c->skel.rest_rotate);
    free((void *)c->skel.rest_scale);
    free((void *)c->skel.rest_quat);
    free(c);
}

void sm4sh_char_free(CharData *cd) { char_free(cd); }

// --- MatchAssets serialization (GameModule.char_save) ----------------------------------------
// Everything the sim (and the render side's posing, sm4sh_pose_world) reads of a Sm4shChar. The loader's
// leftovers (skel4, thrown_omo: the inputs of sm4sh_match_end's thrown motions) aren't sent: a loaded
// character has its thrown motions already, their clips in the assets like every other.

static void put_v3(SmWriter *w, Vec3 v)
{
    sm_put_f32(w, v.x);
    sm_put_f32(w, v.y);
    sm_put_f32(w, v.z);
}

static void put_motion(SmWriter *w, const Sm4shMotionDef *m)
{
    sm_put_u32(w, m->clip);
    sm_put_f32(w, m->end);
    sm_put_f32(w, m->end_fixed);
    sm_put_u8(w, m->loops);
    sm_put_u8(w, m->blend);
    sm_put_u8(w, m->cancel_frame);
    sm_put_u8(w, m->xlu_start);
    sm_put_u8(w, m->xlu_end);
    for (int k = 0; k < 3; k++) sm_put_f32(w, m->trans_end[k]);
    sm_put_u8(w, m->root_moves);
    sm_put_u8(w, m->no_move);
    sm_put_u32(w, m->game);
    sm_put_u32(w, m->expr);
    sm_put_u32(w, m->hash);
    sm_put_u32(w, m->sound);
    sm_put_u32(w, m->art);
    sm_put_u8(w, m->art_start);
}

void sm4sh_char_save(const MatchAssets *a, const CharData *cd, SmWriter *w)
{
    (void)a;
    const Sm4shChar *c = (const Sm4shChar *)cd;
    sm_put_u32(w, (u32)c->base.kind);
    sm_put_str(w, c->base.name);
    sm_put_u32(w, c->nfp);
    for (u32 i = 0; i < c->nfp; i++) sm_put_f32(w, c->fp[i]);
    sm_put_u32(w, c->ncp);
    for (u32 i = 0; i < c->ncp; i++) sm_put_f32(w, c->cp[i]);
    sm_put_u32(w, c->nmotions);
    for (u32 i = 0; i < c->nmotions; i++) put_motion(w, &c->motions[i]);
    sm_put_u16(w, (u16)c->trans);
    sm_put_u8(w, c->njostle);
    sm_put_u8(w, c->flip);
    for (int i = 0; i < 8; i++) {
        sm_put_u16(w, (u16)c->jostle_node[i]);
        for (int k = 0; k < 3; k++) sm_put_f32(w, c->jostle_off[i][k]);
    }
    for (int k = 0; k < 8; k++) sm_put_f32(w, c->cliff_box[k]);
    sm_put_u8(w, c->nwait);
    for (u32 k = 0; k < c->nwait; k++) sm_put_u8(w, (u8)c->wait_kind[k]), sm_put_u8(w, c->wait_weight[k]);
    for (int k = 0; k < 3; k++) {
        sm_put_u8(w, c->teth_nhead[k]);
        for (u32 f = 0; f < c->teth_nhead[k]; f++) sm_put_f32(w, c->teth_head[k][f][0]), sm_put_f32(w, c->teth_head[k][f][1]);
    }
    const Skeleton *sk = &c->skel;
    sm_put_u16(w, sk->njoints);
    for (u16 j = 0; j < sk->njoints; j++) {
        sm_put_u16(w, (u16)sk->parent[j]);
        put_v3(w, sk->rest_translate[j]);
        put_v3(w, sk->rest_rotate[j]);
        put_v3(w, sk->rest_scale[j]);
        for (int k = 0; k < 4; k++) sm_put_f32(w, sk->rest_quat[j][k]);
    }
    sm_put_u8(w, c->nhurt);
    sm_put_u8(w, c->njoint_extra);
    sm_put_u16(w, (u16)c->throw_node);
    for (u32 i = 0; i < c->nhurt; i++) {
        const Sm4shHurtDef *h = &c->hurt[i];
        sm_put_u16(w, (u16)h->bone);
        sm_put_u16(w, (u16)h->joint);
        put_v3(w, h->a);
        put_v3(w, h->b);
        sm_put_f32(w, h->radius);
        sm_put_u8(w, h->kind);
        sm_put_u8(w, h->height);
    }
    for (int k = 0; k < SM4SH_JOINT_STD; k++) sm_put_u16(w, (u16)c->joint_std[k]);
    for (int k = 0; k < SM4SH_JOINT_EXTRA; k++) sm_put_u16(w, (u16)c->joint_extra[k]);
    for (int k = 0; k < 2; k++) {
        const Sm4shLegIk *L = &c->leg_ik[k];
        for (int j = 0; j < 3; j++) sm_put_u16(w, (u16)L->joint[j]);
        for (int j = 0; j < 2; j++) {
            sm_put_u8(w, L->nsub[j]);
            sm_put_f32(w, L->weight[j]);
            for (int q = 0; q < SM4SH_IK_SUB; q++) sm_put_u16(w, (u16)L->sub[j][q]);
        }
    }
    sm_put_u32(w, c->thrown ? c->nthrown : 0);
    for (u32 t = 0; c->thrown && t < c->nthrown; t++)
        for (int k = 0; k < SM4SH_THROWN_ALL; k++) put_motion(w, &c->thrown[t][k]);
    // the MSC (its bytes: the file is rebuilt), the vl groups, the weapons
    sm_put_u32(w, c->msc ? c->msc_size : 0);
    if (c->msc) sm_put_bytes(w, c->msc_bytes, c->msc_size);
    sm_put_u32(w, (u32)c->msc_first);
    sm_put_u32(w, (u32)c->msc_own_lo);
    sm_put_u32(w, (u32)c->msc_own_hi);
    sm_put_u32(w, (u32)c->msc_own_air);
    sm_put_u32(w, c->msc_specials);
    sm_put_u32(w, (u32)c->msc_param_group);
    sm_put_u32(w, (u32)c->msc_reflect_hit);
    sm_put_bytes(w, c->copy_vl, sizeof c->copy_vl);
    sm_put_u32(w, c->nvl);
    for (u32 g = 0; g < c->nvl; g++) {
        const Sm4shVlGroup *vg = &c->vl[g];
        u32 nv = vg->v ? (u32)vg->count * vg->per : 0;
        sm_put_u32(w, (u32)vg->count);
        sm_put_u32(w, vg->per);
        sm_put_u32(w, nv);
        for (u32 k = 0; k < nv; k++) sm_put_f32(w, vg->v[k]), sm_put_u8(w, vg->isint[k]);
    }
    sm_put_u32(w, c->nweapons);
    for (u32 i = 0; i < c->nweapons; i++) {
        const Sm4shWeaponDef *d = &c->weapons[i];
        sm_put_str(w, d->name);
        sm_put_u32(w, (u32)d->kind);
        sm_put_u32(w, (u32)d->article);
        sm_put_f32(w, d->speed);
        sm_put_u32(w, (u32)d->life);
        sm_put_f32(w, d->spawn_x);
        sm_put_f32(w, d->spawn_y);
        sm_put_u8(w, d->resident);
        sm_put_u8(w, d->prop);
        sm_put_u8(w, d->fly);
        sm_put_str(w, d->model);
        sm_put_str(w, d->pack);
        sm_put_u32(w, d->msc ? d->msc_size : 0);
        if (d->msc) sm_put_bytes(w, d->msc_bytes, d->msc_size);
        sm_put_u32(w, d->nmotions);
        for (u32 k = 0; k < d->nmotions; k++) sm_put_u32(w, d->motion_hash[k]), sm_put_u32(w, d->game[k]), sm_put_u32(w, d->sound ? d->sound[k] : 0);
        sm_put_u8(w, d->art);
        if (d->art) {   // a ported article's numbers
            sm_put_u16(w, (u16)d->pgroup), sm_put_u16(w, (u16)d->hold_joint), sm_put_u16(w, (u16)d->shoot_status), sm_put_u16(w, (u16)d->hit_status);
            const f32 *v[] = { &d->hold_dx, &d->hold_dy, &d->hold_dz, &d->shoot_dx, &d->shoot_dy, &d->shoot_vx, &d->shoot_vy, &d->ground_dy, &d->side_r, &d->side_dy };
            for (u32 k = 0; k < SM_ARRAY_COUNT(v); k++) sm_put_f32(w, *v[k]);
            sm_put_u32(w, d->count_int);
            sm_put_u16(w, (u16)d->drop_status), sm_put_u16(w, (u16)d->drop_status2);
            sm_put_f32(w, d->drop_dx), sm_put_f32(w, d->drop_dy), sm_put_f32(w, d->drop_vx), sm_put_f32(w, d->drop_dmg_mul);
            sm_put_u16(w, (u16)d->straight_col), sm_put_f32(w, d->spawn_z), sm_put_f32(w, d->air_spawn_x), sm_put_f32(w, d->air_spawn_y);
            sm_put_u16(w, (u16)d->pcol), sm_put_u16(w, (u16)d->first_status), sm_put_u8(w, d->pierce);
            sm_put_u8(w, (u8)d->life_col), sm_put_f32(w, d->shot_speed), sm_put_f32(w, d->shot_angle), sm_put_u32(w, d->mirror_flag), sm_put_u32(w, d->back_float);
            sm_put_u8(w, d->stand), sm_put_u32(w, d->shoot_float), sm_put_u32(w, d->init_iflags);
        }
        sm_put_u8(w, d->limb);
        if (d->limb || d->limb_sk.njoints) {   // an anchored limb, an article with boxes on its joints: its joint table, skeleton and animations
            sm_put_u16(w, (u16)d->limb_attach);
            sm_put_u8(w, (u8)d->limb_hi), sm_put_u8(w, (u8)d->limb_lw);
            sm_put_u8(w, d->limb_njtb);
            for (u32 k = 0; k < d->limb_njtb; k++) sm_put_u16(w, (u16)d->limb_jtb[k]);
            const Skeleton *ls = &d->limb_sk;
            sm_put_u16(w, ls->njoints);
            for (u16 j = 0; j < ls->njoints; j++) {
                sm_put_u16(w, (u16)ls->parent[j]);
                put_v3(w, ls->rest_translate[j]);
                put_v3(w, ls->rest_rotate[j]);
                put_v3(w, ls->rest_scale[j]);
                for (int k = 0; k < 4; k++) sm_put_f32(w, ls->rest_quat[j][k]);
            }
            for (u32 k = 0; k < d->nmotions; k++) sm_put_u32(w, d->limb_clip[k]);
        }
    }
}

// The joints a turn of joint j moves: j and its descendants (parents come before children).
static u8 subtree(const Sm4shSkeleton *sk, s16 j, s16 *out)
{
    u8 n = 0;
    for (u32 b = (u32)j; b < sk->nbones; b++) {
        s32 p = (s32)b;
        while (p >= 0 && p != j) p = sk->bone[p].parent;
        if (p != j) continue;
        if (n == SM4SH_IK_SUB) return 0xFF;
        out[n++] = (s16)b;
    }
    return n;
}

// model.ik (claim sm4sh.anim.leg-ik): "CRIK", u16 1, u16 0, then per chain (72 bytes, big-endian): u32
// thigh, knee, ankle, toe (VBN indices), u32 1, u32 0, f32 179.97, f32 20, f32 0, f32 0, f32 the knee's weight,
// f32 the thigh's (fitted: Fox's 0.6 / 0.8 only fit this way round),
// u32 1, u32 0, f32[4]. The two chains are the left and the right leg.
static void load_leg_ik(Sm4shChar *c, const Sm4shFighter *f)
{
    for (int k = 0; k < 2; k++) c->leg_ik[k].joint[0] = c->leg_ik[k].joint[1] = c->leg_ik[k].joint[2] = -1;
    if (!f->ik_bytes || f->ik_size < 8 || memcmp(f->ik_bytes, "CRIK", 4) || !f->have_skel) return;
    for (int k = 0; k < 2 && 8u + 72u * (u32)(k + 1) <= f->ik_size; k++) {
        const u8 *d = f->ik_bytes + 8 + 72 * k;
        Sm4shLegIk *L = &c->leg_ik[k];
        s16 j[3];
        for (int b = 0; b < 3; b++) j[b] = (s16)be_u32(d + 4 * b);
        if (j[0] < 0 || j[2] < 0 || (u32)j[2] >= f->skel.nbones) continue;
        u8 n0 = subtree(&f->skel, j[0], L->sub[0]), n1 = subtree(&f->skel, j[1], L->sub[1]);
        if (n0 == 0xFF || n1 == 0xFF) continue;
        L->nsub[0] = n0, L->nsub[1] = n1;
        L->weight[0] = be_f32(d + 0x2C);   // the thigh (Fox 0.8)
        L->weight[1] = be_f32(d + 0x28);   // the knee (Fox 0.6)
        memcpy(L->joint, j, sizeof j);
    }
}

// --- the MSC-run specials and the weapons (sm4sh_msc.h, sm4sh_weapon.h) ----------------------------------
// Per fighter, what the interpreter runs and the natives its MSC doesn't carry (hand data: claims
// sm4sh.msc.fighters, sm4sh.weapon.*): which specials run from the MSC, where their parameters are in the
// fighter's vl file, the status a reflect puts the reflector in, game scripts the natives run that the motion
// table doesn't name, and the weapons: their kind (the game's), their article index, and their natives'
// values (the vl group and column of the flight speed and the life, where they are generated).
typedef struct Sm4shWeaponSpec {
    const char *name;
    s32 kind, article;
    bool simulated;
    s32 speed_group, speed_col, life_group, life_col;
    f32 spawn_x, spawn_y;
} Sm4shWeaponSpec;

static const struct {
    const char *fighter;
    s32 first;
    u32 specials;
    s32 param_group;
    s32 reflect_hit;
    u32 extra_hash[2];
    Sm4shWeaponSpec weapons[2];
} kMscFighters[] = {
    // Fox: SpecialN (the blaster) and SpecialLw (the reflector, SpecialLwAttack its hitboxes); the bullet flies at
    // vl group 12 column 4 (7), lives vl group 19 column 0 (22) frames and starts 12.99 ahead, 9.22 up of a
    // standing Fox (fitted; the gun's muzzle in the game)
    { "fox", 0x152, 0xF, 12, 0x15B, { 0x91EFB548u, 0 },
      { { "blaster", 0x1A, 0, false, 0, 0, 0, 0, 0.0F, 0.0F },
        { "blaster_bullet", 0x1B, 1, true, 12, 4, 19, 0, 12.9862F, 9.2176F } } },
};

// The approximate specials (sm4sh_msc.h; data/fighters.toml specials = "approximate"): every special of every fighter runs from its own MSC on
// the guessed natives, except the ones kMscFighters runs on the traced natives (Fox's four). Until PB-S4-SPECIALS2 a table masked the specials
// that failed frontend_sm4sh_specials; each now runs (claim sm4sh.msc.approx-all).
static u32 approx_specials(s32 cfg)
{
    return cfg >= 0 ? 0xFu & ~kMscFighters[cfg].specials : 0xFu;
}

// The simple weapons (sm4sh_weapon.h): per fighter, the articles its approximate specials generate that fly
// as a plain projectile (no MSC: straight at `speed`, `life` frames, gone on a hit or the stage) with the
// hitboxes of the weapon's first motion's game script. The article numbers are the ACMD's GENERATE_ARTICLE
// arguments (read off each special's script); speed, life and the spawn point are guesses.
static const struct {
    const char *fighter, *weapon;
    s32 article;
    f32 speed, life, spawn_x, spawn_y;
} kSimpleWeapons[] = {
    { "mario", "fireball", 0, 1.6F, 60.0F, 6.0F, 8.0F },
    { "mariod", "drcapsule", 0, 1.6F, 60.0F, 6.0F, 8.0F },
    { "luigi", "fireball", 0, 1.25F, 50.0F, 8.078F, 7.461F },   // (sp_luigi_n_tap 406 .. 454: 1.25 a tick level, 8.078 ahead and 7.461 up, life 49 .. 1; R2-S4-ARTICLES)
    { "", "", 0, 0.0F, 0.0F, 0.0F, 0.0F },   // (was Pikachu's Thunder Jolt, now ported articles (kMscArticles, sm4sh_art_pika.c); kept for the kinds after it)
    { "falco", "blaster_bullet", 1, 3.8F, 35.0F, 3.84F, 12.09F },   // (gfx_blaster_falco: 3.8 a tick, his vl group 12 column 4; first seen 386 at 22.18, 25.95, life 33 there)
    { "", "", 0, 0.0F, 0.0F, 0.0F, 0.0F },   // (was Toon Link's arrow, now a ported article as Link's (kMscArticles, S4P-G1); kept for the kinds after it)
    { "", "", 0, 0.0F, 0.0F, 0.0F, 0.0F },   // (was Toon Link's boomerang, the same)
    { "pit", "bowarrow", 1, 3.5667F, 50.0F, 13.9287F, 9.1526F },    // (Cemu's sp_pit_look, sp_pit_n_charge: first flying tick 13.9287 ahead and 9.1526 up of him; its speed and life from
    { "pitb", "bowarrow", 1, 3.7625F, 50.0F, 13.9287F, 9.1526F },   // his vl group 19 with the charge, simple_weapons; claims sm4sh.pit.arrow-flight, sm4sh.pit.arrow-charge)
    { "szerosuit", "paralyzer_bullet", 1, 2.1F, 30.0F, 10.4F, 8.9F },   // (the uncharged shot: 2.1 a tick from 10.35 ahead, 8.9 up of her, sp_szerosuit_n_stun 360; its life a guess)
    { "diddy", "peanuts", 0, 2.0F, 50.0F, 8.0F, 8.0F },   // (article 0 is the popgun; its peanut stands in)
    { "wiifit", "sunbullet", 1, 2.0F, 50.0F, 8.0F, 10.0F },   // (article 1: 0 is the up special's hoop; claim sm4sh.articles.numbers)
    { "", "", 0, 0.0F, 0.0F, 0.0F, 0.0F },   // (was Pac-Man's Power Pellet, now a ported article (kMscArticles, R4-S4-PACPEACH); kept for the kinds after it)
    { "", "", 0, 0.0F, 0.0F, 0.0F, 0.0F },   // (was Duck Hunt's can, now a ported article (kMscArticles); kept so the rows after keep their kinds 0x1000 + i, which suite.sh names)
    { "", "", 0, 0.0F, 0.0F, 0.0F, 0.0F },   // (was Duck Hunt's clay, now a ported article; kept for the same reason)
    { "cloud", "wave", 0, 2.0F, 50.0F, 12.0F, 0.0F },   // (the Blade Beam's wave: its numbers by the Limit and the situation below, Sm4shWeaponDef.cwave)
    { "lucario", "auraball", 0, 2.0F, 60.0F, 8.0F, 9.0F },
    { "", "", 0, 0.0F, 0.0F, 0.0F, 0.0F },   // (was Greninja's Water Shuriken, now a ported article (kMscArticles, R8-S4-GRENINJA); kept for the same reason)
    { "mewtwo", "shadowball", 0, 2.5F, 60.0F, 8.0F, 10.0F },
    { "", "", 0, 0.0F, 0.0F, 0.0F, 0.0F },   // (was the Mii Swordfighter's Shuriken of Light, now a ported article (kMscArticles); kept for the same reason)
    { "miiswordsman", "tornadoshot", 3, 1.5F, 60.0F, 8.0F, 8.0F },
    { "sheik", "needle", 0, 5.0F, 30.0F, 8.0F, 9.0F },
    { "sheik", "fusin", 2, 0.0F, 5.0F, 0.0F, 5.0F },   // (Vanish's burst: SpecialHi's article 2, standing 5 over her, its box 3 frames; R6-S4-ARTS, claim sm4sh.sheik.vanish-burst)
    // PB-X-SM4BRAWL: the straight shots the fuzzer's audit found generated with no definition (claim sm4sh.articles.numbers names them)
    { "bayonetta", "specialn_bullet", 0, 4.0F, 20.0F, 10.0F, 10.0F },
    // (Dragon Fang Shot's tapped ball: 1.33 a tick from 10 ahead, 10 up of her, 45 ticks (gfx_kamui_n_far 407 .. 451); the charged ball's own
    // numbers (2.8 a tick, 36 ticks, one box of 11, gfx_kamui_n_far_hold) are not read: divergence sm4sh.kamui.shot-freeze; claim sm4sh.kamui.shot-flight)
    { "kamui", "ryusensya", 0, 1.33F, 46.0F, 10.0F, 10.0F },
    { "kirby", "finalcutter", 22, 2.0F, 30.0F, 8.0F, 2.0F },
    { "rockman", "chargeshot", 4, 2.0F, 60.0F, 10.0F, 9.0F },
    { "rockman", "rockmanx", S4_ROCKMAN_ARM_ARTICLE, 0.0F, 6.0F, 0.0F, 0.0F },   // (the buster arm article, kind 124: made as a normal starts, gone 6 ticks on; claim sm4sh.rockman.buster-arm)
    { "rockman", "rockbuster", 0, 2.5F, 19.0F, 7.0371F, 7.9097F },   // (Mega Buster pellet: the jab, forward tilt and neutral air; claim sm4sh.rockman.buster)
    { "robot", "beam", 2, 10.0F, 18.0F, 9.77F, 10.0F },   // (Robo Beam: 10 a tick from 9.77 ahead, 10 up of him, its life 18: sp_robot_n 404 .. 420, lifetime 17 on its first record)
};

// The charged specials' shots among the simple weapons (sm4sh_weapon.c held_*; playtest 2026-12-08 "chargeable specials fire at once",
// claim sm4sh.weapon.held-charge): made at the charge's start, each waits at its owner's spawn point (no flight, no box, no life taken)
// until the owner lets it go, and goes if the owner leaves the special first. The owner lets it go with a shoot on its article (the ACMD's
// SHOOT_ARTICLE / SHOOT_EXIST_ARTICLE / Set_ExAnchored_Article_Action, the MSC's ArticleModule 0x271A / 0x2719), or, for the shots
// whose own MSC does it in the game, as the owner enters release_status (0: by a shoot only). The list is the simple weapons the
// charges' start motions generate (sm4shtool grep GENERATE_ARTICLE over the specials) with the call that lets each go.
static const struct {
    const char *fighter, *weapon;
    s16 release_status;
} kHeldWeapons[] = {
    { "pit", "bowarrow", 0 },         // SpecialNStart's GENERATE_ARTICLE(1); SpecialNFireS / FireHi's SHOOT_ARTICLE(1)
    { "pitb", "bowarrow", 0 },        // (the same)
    { "lucario", "auraball", 0 },     // SpecialNStart's GENERATE_ARTICLE(0); SpecialNShoot's Set_ExAnchored_Article_Action(0, 2)
    { "mewtwo", "shadowball", 0 },    // (the same)
    { "wiifit", "sunbullet", 0x158 }, // her MSC's 0x2710(1) at the charge's start; the sun's own MSC flies it as she enters 0x158 (the shot)
    { "diddy", "peanuts", 0x158 },    // SpecialNStart's GENERATE_ARTICLE(0) (the popgun, the peanut stands in); the gun fires as he enters 0x158 (SpecialNShoot)
};

// Articles that are presentation only: a held or worn prop whose own game scripts make no hitbox (the fighter's body scripts
// hold the move's boxes), generated by a body script or the MSC. Defined so the generate is counted and ArticleModule's
// is_exist answers until the MSC or a Remove_Article takes it away (sm4sh_weapon.c); nothing of theirs is simulated. The
// numbers are the GENERATE_ARTICLE / sys 0x20 0x2710 arguments read off the scripts, the names the folders under
// fighter/<f>/script/animcmd/weapon (claim sm4sh.articles.numbers; "-" for a prop with no folder of its own).
static const struct { const char *fighter, *weapon; s32 article; } kPropArticles[] = {
    { "dedede", "jethammer", 0 }, { "falco", "blaster", 0 }, { "gamewatch", "panel", 3 }, { "gamewatch", "-", 4 }, { "gamewatch", "-", 6 },
    { "kirby", "hammer", 21 }, { "koopajr", "kart", 4 }, { "link", "bow", 0 }, { "link", "clawshot", 3 }, { "link", "clawshotall", 4 },
    { "toonlink", "bow", 0 }, { "toonlink", "hookshot", 3 }, { "toonlink", "hookshotall", 4 }, { "pit", "bow", 0 }, { "pitb", "bow", 0 },
    { "lizardon", "rock", 1 }, { "lucas", "himohebi", 4 }, { "mario", "mantle", 1 }, { "mario", "pump", 2 }, { "mariod", "drmantle", 2 },
    { "metaknight", "mantle", 0 }, { "murabito", "-", 1 }, { "palutena", "godwing", 0 }, { "peach", "kassar", 0 }, { "peach", "kinopio", 1 },
    { "rosetta", "pointer", 1 }, { "rosetta", "ring", 2 },   // (the pointer: Gravitational Pull's field, no box in its scripts; its pull is sm4sh.rosetta.pull-capture)
    { "samus", "gbeam", 7 }, { "samus", "gbeamall", 9 }, { "sheik", "needle_have", 1 }, { "szerosuit", "whip", 2 },
    // (gbeamall, article 9: the air grab's beam, AirCatch's GENERATE_ARTICLE(9); it has scripts of its own and no model or motions, the gbeam's
    // model and pack play it (models.c sm4sh_prop_clip; claim sm4sh.samus.gbeam-air))
};

static void prop_articles(Sm4shChar *c)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kPropArticles); i++) {
        if (strcmp(kPropArticles[i].fighter, c->base.name)) continue;
        if (!c->weapons) c->weapons = calloc(SM4SH_WEAPON_DEFS, sizeof *c->weapons);
        if (c->nweapons >= SM4SH_WEAPON_DEFS) break;
        Sm4shWeaponDef *d = &c->weapons[c->nweapons++];
        snprintf(d->name, sizeof d->name, "%s", kPropArticles[i].weapon);
        d->kind = 0x1100 + (s32)i;   // (not the game's weapon kind)
        d->article = kPropArticles[i].article;
        d->prop = 1;
    }
}

// The match start's entrance weapons (Sm4shWeaponDef.prop 2; claim sm4sh.entry.weapons): per fighter the weapon folder whose motion pack holds
// the entrance's animation (EntryL / EntryR, or the one "Entry": fighter/<f>/motion/<w>/main.pac). Found by scanning every fighter's weapon packs for an
// Entry animation; the Final Smash ones (Shulk's Dunban and Riki, Robin's Chrom), Pikmin's extra Pikmin and Donkey Kong's conga barrel are left out. Kinds
// are not the game's (the weapon is a presentation article). `article` is the game's article number where the entrance's own scripts name it
// (IS_EXIST_ARTICLE / Article_Visibility(article, 0 / 1): Donkey Kong's and Diddy Kong's barrel hidden at frame 44, Greninja's Poke Ball at 49,
// Little Mac's sweatshirt until he throws it at 70 (S4-ENTRY1, claim sm4sh.entry.article-ids); Mario's pipe at 80, Luigi's, Charizard's and
// Pikachu's Poke Ball at 49, Pac-Man's big self at 62 (S4-ENTRY2, claim sm4sh.entry.weapon-visibility); Wario's bike as it blows up at 68, Wii Fit
// Trainer's board swapped for the kicked one at 80, Samus's capsule, Jigglypuff's ball, Roy's sword, Olimar's ship (S4-ENTRY3, claim
// sm4sh.entry.article-visibility)); -3 where not known. A fighter can have two (Wii Fit Trainer's).
static const struct { const char *fighter, *weapon; s32 article; } kEntryArticles[] = {
    { "captain", "bluefalcon", -3 }, { "dedede", "shrine", -3 }, { "diddy", "dkbarrel", 4 }, { "donkey", "dkbarrel", 2 }, { "duckhunt", "grass", -3 },
    { "falco", "arwing", -3 }, { "fox", "arwing", -3 }, { "gamewatch", "entry", -3 }, { "gekkouga", "monsterball", 4 }, { "kirby", "warpstar", -3 },
    { "littlemac", "throwsweat", 2 }, { "lizardon", "monsterball", 4 }, { "lucas", "doseitable", -3 }, { "lucina", "mask", -3 }, { "luigi", "dokan", 1 },
    { "mario", "dokan", 4 }, { "mariod", "capsuleblock", -3 }, { "metaknight", "mantle", -3 }, { "murabito", "house", -3 }, { "pacman", "bigpacman", 3 },
    { "palutena", "gate", -3 }, { "peach", "kassar", -3 }, { "pikachu", "monsterball", 4 }, { "pikmin", "dolfin", 1 }, { "purin", "monsterball", 0 },
    { "reflet", "book", -3 }, { "rosetta", "tico", -3 }, { "roy", "roysword", 0 }, { "samus", "transportation", 7 }, { "szerosuit", "gunship", -3 },
    { "wario", "wariobike", 0 }, { "warioman", "wariobike", 0 }, { "wiifit", "balanceboard", 2 }, { "wiifit", "wiibo", 3 },
};

u32 sm4sh_entry_weapon_models(const char *fighter, const char **out, u32 max)
{
    u32 n = 0;
    for (u32 i = 0; fighter && i < SM_ARRAY_COUNT(kEntryArticles) && n < max; i++)
        if (!strcmp(kEntryArticles[i].fighter, fighter)) out[n++] = kEntryArticles[i].weapon;
    return n;
}

static void entry_articles(Sm4shChar *c)
{
    for (u32 i = 0; i < c->nweapons; i++)
        if (c->weapons[i].prop == 2) return;   // (made already: simple_weapons')
    for (u32 i = 0; i < SM_ARRAY_COUNT(kEntryArticles); i++) {
        if (strcmp(kEntryArticles[i].fighter, c->base.name)) continue;
        if (!c->weapons) c->weapons = calloc(SM4SH_WEAPON_DEFS, sizeof *c->weapons);
        if (c->nweapons >= SM4SH_WEAPON_DEFS) break;
        Sm4shWeaponDef *d = &c->weapons[c->nweapons++];
        snprintf(d->name, sizeof d->name, "%s", kEntryArticles[i].weapon);
        d->kind = 0x1200 + (s32)i;   // (not the game's weapon kind)
        d->article = kEntryArticles[i].article;
        d->prop = 2;
    }
}

// Olimar's Pikmin (claim sm4sh.pikmin.party): one weapon def per colour, the colour's folder for its game scripts (damage, size and effect of
// its hits), its model folder ("r", "y" ...) and the "y" pack for every colour's animations. The motions are the ones of sm4sh_pikmin.h, hashed by
// name (the colour's game.bin is keyed by the same hashes). The first def (red) is the game's article 0, the one a Pluck generates.
static void pikmin_weapons(MatchAssets *a, Sm4shChar *c)
{
    static const struct { const char *folder, *model; } kCol[S4PIK_COLOURS] = {
        { "red", "r" }, { "yellow", "y" }, { "blue", "b" }, { "white", "w" }, { "violet", "v" },
    };
    if (strcmp(c->base.name, "pikmin")) return;
    if (!c->weapons) c->weapons = calloc(SM4SH_WEAPON_DEFS, sizeof *c->weapons);
    for (u32 col = 0; col < S4PIK_COLOURS && c->nweapons < SM4SH_WEAPON_DEFS; col++) {
        Sm4shWeaponDef *d = &c->weapons[c->nweapons];
        snprintf(d->name, sizeof d->name, "%s", kCol[col].folder);
        snprintf(d->model, sizeof d->model, "%s", kCol[col].model);
        snprintf(d->pack, sizeof d->pack, "y");
        d->kind = 60;
        d->article = col == 0 ? 0 : -10 - (s32)col;
        d->art = S4ART_PIKMIN;
        d->pgroup = (s16)col;
        d->nmotions = S4PIK_MOTIONS;
        d->motion_hash = calloc(S4PIK_MOTIONS, sizeof(u32));
        d->game = calloc(S4PIK_MOTIONS, sizeof(ScriptId));
        char path[256];
        u32 ng = 0;
        snprintf(path, sizeof path, "fighter/pikmin/script/animcmd/weapon/%s/game.bin", kCol[col].folder);
        u8 *gb = sm4sh_fs_read(s_fs, path, &ng);
        Sm4shAcmdFile af;
        bool have = gb && sm4sh_acmd_open(gb, ng, &af);
        for (u32 k = 0; k < S4PIK_MOTIONS; k++) {
            d->motion_hash[k] = sm4sh_crc32_lower(kPikminMotionName[k]);
            const Script *sc = have && k < S4PIK_M_SHOWN_ONLY ? sm4sh_script_translate(&af, NULL, d->motion_hash[k], "weapon", NULL) : NULL;
            if (sc) d->game[k] = match_assets_add_script(a, sc);
        }
        free(gb);
        c->nweapons++;
    }
    c->pikmin = 1;
}

// Every weapon's sound scripts (fighter/<f>/script/animcmd/weapon/<w>/sound.bin, keyed by the weapon's motion hashes like its game.bin; claim
// sm4sh.weapon.sound-thread). The prop and entrance weapons have no motion table of their own loaded: it is read here so their scripts have a
// motion to key on (an entrance weapon's motion is EntryL / EntryR by the facing).
static void weapon_sounds(MatchAssets *a, Sm4shChar *c, Sm4shFs *fs)
{
    for (u32 i = 0; i < c->nweapons; i++) {
        Sm4shWeaponDef *d = &c->weapons[i];
        if (!d->name[0] || !strcmp(d->name, "-")) continue;
        char path[256];
        if (!d->nmotions && d->prop == 2) {   // (an entrance weapon: no game script, but its sound and effect scripts key on the motion table)
            u32 nm = 0;
            snprintf(path, sizeof path, "fighter/%s/script/animcmd/weapon/%s/motion.mtable", c->base.name, d->name);
            u8 *mt = sm4sh_fs_read(fs, path, &nm);
            if (mt && nm >= 4) {
                d->nmotions = nm / 4;
                d->motion_hash = calloc(d->nmotions, sizeof(u32));
                d->game = calloc(d->nmotions, sizeof(ScriptId));
                for (u32 k = 0; k < d->nmotions; k++) d->motion_hash[k] = be_u32(mt + 4 * k);
            }
            free(mt);
        }
        if (!d->nmotions) continue;
        u32 ns = 0;
        snprintf(path, sizeof path, "fighter/%s/script/animcmd/weapon/%s/sound.bin", c->base.name, d->name);
        u8 *sb = sm4sh_fs_read(fs, path, &ns);
        Sm4shAcmdFile af;
        if (sb && sm4sh_acmd_open(sb, ns, &af)) {
            d->sound = calloc(d->nmotions, sizeof(ScriptId));
            for (u32 k = 0; k < d->nmotions; k++) {
                const Script *sc = sm4sh_script_translate(&af, NULL, d->motion_hash[k], "weapon-sound", NULL);
                if (sc) d->sound[k] = match_assets_add_script(a, sc);
            }
            if (d->fly && d->fly < d->nmotions) d->sound[0] = d->sound[d->fly];   // (a simple weapon plays its flight motion's script from motion 0)
        }
        free(sb);
    }
}

// A prop article whose sound scripts key on the fighter's own motion hashes (its motion.mtable copies the fighter's rows: Bowser Jr.'s kart, whose
// motion follows his, SpecialSStart's 43293E83 at its row 0). The prop has no entity: its script for the fighter's motion runs on the fighter's
// article thread (sm4sh_game.c change_motion), emitting only. Claim sm4sh.koopajr.kart-sound; the other props' sound.bin files are not checked.
static const struct { const char *fighter, *weapon; } kPropSounds[] = { { "koopajr", "kart" } };

static void prop_sounds(MatchAssets *a, Sm4shChar *c, Sm4shFs *fs)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kPropSounds); i++) {
        if (strcmp(kPropSounds[i].fighter, c->base.name)) continue;
        char path[256];
        snprintf(path, sizeof path, "fighter/%s/script/animcmd/weapon/%s/sound.bin", c->base.name, kPropSounds[i].weapon);
        u32 ns = 0;
        u8 *sb = sm4sh_fs_read(fs, path, &ns);
        Sm4shAcmdFile af;
        if (sb && sm4sh_acmd_open(sb, ns, &af)) {
            for (u32 k = 0; k < c->nmotions; k++) {
                Sm4shMotionDef *m = &c->motions[k];
                if (!m->hash || m->art) continue;
                const Script *sc = sm4sh_script_translate(&af, NULL, m->hash, "prop-sound", NULL);
                if (sc) m->art_sound = match_assets_add_script(a, sc);
            }
        }
        free(sb);
    }
}

static void simple_weapons(MatchAssets *a, Sm4shChar *c)
{
    char path[256];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kSimpleWeapons); i++) {
        if (strcmp(kSimpleWeapons[i].fighter, c->base.name)) continue;
        if (!c->weapons) c->weapons = calloc(SM4SH_WEAPON_DEFS, sizeof *c->weapons);
        if (c->nweapons >= SM4SH_WEAPON_DEFS) break;
        Sm4shWeaponDef *d = &c->weapons[c->nweapons];
        snprintf(d->name, sizeof d->name, "%s", kSimpleWeapons[i].weapon);
        d->kind = 0x1000 + (s32)i;   // (not the game's weapon kind: no probe sees these)
        d->article = kSimpleWeapons[i].article;
        d->speed = kSimpleWeapons[i].speed;
        d->life = (s32)kSimpleWeapons[i].life;
        d->spawn_x = kSimpleWeapons[i].spawn_x;
        d->spawn_y = kSimpleWeapons[i].spawn_y;
        for (u32 k = 0; k < SM_ARRAY_COUNT(kHeldWeapons); k++)
            if (!strcmp(kHeldWeapons[k].fighter, c->base.name) && !strcmp(kHeldWeapons[k].weapon, d->name))
                d->hold = 1, d->release_status = kHeldWeapons[k].release_status;
        // Pit's and Dark Pit's drawn arrow rides the bow hand: 12.1 .. 13.7 ahead of him and 11.5 down to 10.0 up while it is held (the game's item
        // record, sp_pit_look 312 .. 318, its mean here), 1.4 short of the launch point ahead and 1.3 above it; claim sm4sh.pit.arrow-draw
        if (!strcmp(d->name, "bowarrow") && (!strcmp(c->base.name, "pit") || !strcmp(c->base.name, "pitb"))) {
            d->hold_x = 12.5F, d->hold_y = 10.5F;
            // its numbers are the bowarrow MSC's parameters, the owner's vl group 19 row 0 (claim sm4sh.pit.arrow-charge): 1 / 2 the speed and its gain
            // per tick of the charge, 7 / 8 the power and its gain, 10 / 11 the life and its gain; the charge is 1 + the ticks of SpecialNHold (0x157).
            // The game's item kinds: 79 Pit's, 350 Dark Pit's (sp_pit_look, sp_pitb_look; the bow is 78 / 349, not made here)
            d->kind = !strcmp(c->base.name, "pit") ? 79 : 350;
            if (c->nvl > 19 && c->vl[19].v && c->vl[19].per >= 12) {
                const f32 *g = c->vl[19].v;
                d->speed = g[1], d->charge_speed = g[2];
                d->charge_power0 = g[7], d->charge_power = g[8];
                d->life = (s32)g[10], d->charge_life = g[11];
                d->charge_status = 0x157;
                d->z_forward = 1;
                d->hi_flag = 0x2100000Eu, d->hi_x = -2.5384F, d->hi_y = 20.4723F;
            }
        }
        // Mega Man's Charge Shot (claim sm4sh.rockman.charge-shot): the game's item kind 107; his vl group 17 row 0's columns 2 .. 7 (its box's scale 1 .. 2.7,
        // its speed 2 .. 2.9, its life count 24 .. 30) by his forward smash's charge, made 4.946 ahead and 7.301 up of him (rm_fsmash_tap / _h20 / _h40,
        // gfx_s4fx_rockman_fsmash: the first records at -51.554, 7.311 with him stepped to -56.5, 0.01)
        if (!strcmp(c->base.name, "rockman") && !strcmp(d->name, "chargeshot") && c->nvl > 17 && c->vl[17].v && c->vl[17].per >= 8) {
            const f32 *g = c->vl[17].v;
            d->kind = 107;
            d->smash_shot = 1;
            d->shot_scale = g[3] - g[2];
            d->shot_pow = g[0], d->shot_pow_charge = g[1] - g[0];
            d->speed = g[4], d->charge_speed = g[5] - g[4];
            d->life = (s32)g[6], d->charge_life = g[7] - g[6];
            d->spawn_x = 4.9461F, d->spawn_y = 7.3012F;
        }
        // Corrin's Dragon Fang Shot ball: the game's kind 383, its numbers her vl group 16 row 0 (0 / 1 the speed 1.33 .. 2.8, 2 / 3 the life
        // count 47 .. 45, 4 / 5 the ball's scale 0.45 .. 1.35, its boxes' radius x it: 2.25 / 6.345 on the probe's records) by her charge (Sm4shWeaponDef.bite_charge; claim sm4sh.kamui.shot-charge)
        if (!strcmp(c->base.name, "kamui") && !strcmp(d->name, "ryusensya") && c->nvl > 16 && c->vl[16].v && c->vl[16].per >= 6) {
            const f32 *g = c->vl[16].v;
            d->bite_charge = 1;
            d->kind = 383;
            d->speed = g[0], d->charge_speed = g[1] - g[0];
            d->life = (s32)g[2] - 1, d->charge_life = g[3] - g[2];   // (the count read on its first record is the column's less its making's tick: 45 / 43)
            d->ball_scale = g[4], d->ball_scale_charge = g[5] - g[4];
        }
        if (!strcmp(c->base.name, "rockman") && !strcmp(d->name, "rockbuster")) d->kind = 103;
        if (!strcmp(c->base.name, "rockman") && !strcmp(d->name, "rockmanx")) d->kind = 124;
        // Mewtwo's Shadow Ball (claim sm4sh.mewtwo.shadowball): its numbers are his vl group 16 row 0 (0 the life 80, 2 / 3 the speed 1.6 .. 2.3 by
        // the charge, 4 the weave's turn 10 ticks) and group 12 (0 the full charge, 120 ticks; 1 / 2 his push back 0.2 .. 1.4 by the charge); held on the
        // hand's path through SpecialNStart (sm4sh_weapon.c kSballStart), then 6.5 behind and 9.3 up of him through the hold (sp_mewtwo_n_fire_hit 389 .. 399;
        // _full_hit's long hold drifts to 8.5 behind and 10.7 up: the hand it rides is not followed), let go 6.869 ahead and 9.122 over the floor (_fire_hit
        // 405, _full_hit 565, _fire_miss 423)
        if (!strcmp(c->base.name, "mewtwo") && !strcmp(d->name, "shadowball") && c->nvl > 16 && c->vl[16].v && c->vl[16].per >= 5 && c->vl[12].v) {
            const f32 *g = c->vl[16].v;
            d->kind = 358;
            d->sball = 1;
            d->life = (s32)g[0];
            d->speed = g[2], d->charge_speed = g[3] - g[2];
            d->sball_period = g[4];
            d->sball_full = c->vl[12].v[0];
            if (c->vl[12].per >= 3) d->sball_kick0 = c->vl[12].v[1], d->sball_kick1 = c->vl[12].v[2];
            d->hold_x = -6.5F, d->hold_y = 9.3F;
            d->spawn_x = 6.869F, d->spawn_y = 9.112F;   // (from his position, 0.01 over the floor)
        }
        if (!strcmp(c->base.name, "falco") && !strcmp(d->name, "blaster_bullet")) {   // (the game's item kind, gfx_blaster_falco)
            d->kind = 31;
            // its start by the situation: on the ground 1.42 ahead and 8.46 up of him, from his gun (gfx_blaster_falco_ground 388: -54.78, 8.47 at the first
            // record, life 33; the 2026-12-28 playtest's "lasers too high, not from his gun": the air's 12.09 was used on the ground); in the air 3.84
            // and 12.09 (gfx_blaster_falco 386); claim sm4sh.falco.blaster-bullet
            d->air_spawn_x = d->spawn_x, d->air_spawn_y = d->spawn_y;
            d->spawn_x = 1.42F, d->spawn_y = 8.46F;
        }
        // Cloud's Blade Beam wave (claim sm4sh.cloud.wave): the game's kind; made 12 ahead of him, on the floor (made 2 up and put on it: its first
        // record's previous place 2.01, meter_cloud_limit_n 617) or 2 up in the air, flying level (gfx_left_cloud_n_air 401, land_cloud_n 422: 1.6 a
        // tick); its numbers by the row (plain, Limit) of his vl group 17: life 50 / 41, air speed 1.6 / 2.24, ground speed 2 / 2.8
        if (!strcmp(c->base.name, "cloud") && !strcmp(d->name, "wave") && c->nvl > 17 && c->vl[17].v && c->vl[17].per >= 3 && c->vl[17].count >= 2) {
            const f32 *g = c->vl[17].v;
            const u32 per = c->vl[17].per;
            d->kind = 375;
            d->cwave = 1;
            for (u32 r = 0; r < 2; r++) d->cwave_life[r] = g[r * per], d->cwave_vair[r] = g[r * per + 1], d->cwave_vground[r] = g[r * per + 2];
            d->air_spawn_x = 12.0F, d->air_spawn_y = 2.0F;
        }
        if (!strcmp(c->base.name, "sheik") && !strcmp(d->name, "fusin")) d->kind = 67;   // (the game's item kind, sp_sheik_hi_vanish 435)   // (the game's item kind, sp_rockman_jab_far)
        // Mario's Fireball and Dr. Mario's Megavitamin: a ball that falls and bounces; its numbers are the owner's weapon group 17, row 0 (gravity, the speed,
        // the angle in degrees, the life, the bounce's speed), the start measured on the ground and in the air (claims sm4sh.mario.fireball-flight, -spawn)
        if (!strcmp(c->base.name, "mario") || !strcmp(c->base.name, "mariod")) {
            const Sm4shVlGroup *g = c->nvl > 17 ? &c->vl[17] : NULL;
            if (g && g->per >= 7) {
                d->ballistic = 1;
                d->kind = 0;
                d->grav = g->v[0];
                d->speed = g->v[3];
                d->angle = g->v[4];
                d->life = (s32)g->v[5] + 1;   // (the first tick counts as one: the trace's life reads 70 on it)
                d->bounce = g->v[6];
                d->bounce_max = g->v[7];
                d->bounce_k = g->v[2];
                d->floor_r = 3.0F;   // (the ball's centre rides 3.0 above the floor, the capsule's 1.0: sp_mario_n_hit 399, sp_mariod_n_air 436)
                d->spawn_x = 8.55F;
                d->spawn_y = 6.664F;
                d->air_spawn_x = 6.511F;
                d->air_spawn_y = 5.78F;
                if (!strcmp(c->base.name, "mariod")) {   // Dr. Mario's Megavitamin: the game's kind 190, one tick less of life shown, 0.2 lower in the air (sp_mariod_n_air)
                    d->kind = 190;
                    d->life -= 1;
                    d->air_spawn_y = 5.58F;
                    d->floor_r = 1.0F;
                    d->damage_mul = 1.12F;   // (sp_mariod_n_hit 425: 4.704 = 4 x 1.12 x the staling 1.05)
                }
            }
        }
        // The Mii Swordfighter's Gale Strike tornado (article 3, the game's kind 284; his vl group 27 row 0: 0 its life 90, 1 its speed 0.35, 2 its
        // gain 0.025 a tick, 3 the most 4, 4 its fall -0.6, 5 the fall's gain -0.013 a tick; group 28 column 2 its ground point 3.5 under it): made 7
        // ahead and 7 up of him on the ground, 4 up in the air (mii_sw_n 422 (20.655, 7.01), mii_sw_an 417 (19.455, 31.595)), it glides down to
        // ride the floor 3.51 over it (mii_sw_n 429) and speeds on; claim sm4sh.mii.gale-tornado
        if (!strcmp(c->base.name, "miiswordsman") && !strcmp(d->name, "tornadoshot") && c->nvl > 28 && c->vl[27].per >= 6 && c->vl[28].per >= 3) {
            const f32 *g = c->vl[27].v;
            d->kind = 284;
            d->glide = 1;
            d->pierce = 1;   // (it flies on through Fox, no stop, and hits him again 6 later: mii_sw_n 459, 465)
            d->life = (s32)g[0] - 1;   // (88 on its first record: 89 there in the sim's count)
            d->speed = g[1], d->glide_ax = g[2], d->glide_vmax = g[3], d->glide_vy = g[4], d->glide_ay = g[5];
            d->floor_r = -c->vl[28].v[2];
            d->spawn_x = 7.0F, d->spawn_y = 7.0F, d->air_spawn_x = 7.0F, d->air_spawn_y = 4.0F;
        }
        u32 nm = 0, ng = 0;
        snprintf(path, sizeof path, "fighter/%s/script/animcmd/weapon/%s/motion.mtable", c->base.name, d->name);
        u8 *mt = sm4sh_fs_read(s_fs, path, &nm);
        snprintf(path, sizeof path, "fighter/%s/script/animcmd/weapon/%s/game.bin", c->base.name, d->name);
        u8 *gb = sm4sh_fs_read(s_fs, path, &ng);
        Sm4shAcmdFile af;
        bool have = gb && sm4sh_acmd_open(gb, ng, &af);
        d->nmotions = mt ? nm / 4 : 0;
        d->motion_hash = calloc(d->nmotions ? d->nmotions : 1, sizeof(u32));
        d->game = calloc(d->nmotions ? d->nmotions : 1, sizeof(ScriptId));
        s32 attack = -1;   // the first motion whose script makes a hitbox (an arrow's flight, not its nock)
        for (u32 k = 0; k < d->nmotions; k++) {
            d->motion_hash[k] = be_u32(mt + 4 * k);
            const Script *sc = have ? sm4sh_script_translate(&af, NULL, d->motion_hash[k], "weapon", NULL) : NULL;
            if (!sc) continue;
            for (u32 q = 0; attack < 0 && q < sc->nwords; q++)
                if (sc->words[q] == 0xB738EABDu || sc->words[q] == 0x14FCC7E4u || sc->words[q] == 0x2988D50Fu || sc->words[q] == 0x7075DC5Au)
                    attack = (s32)k;
            d->game[k] = match_assets_add_script(a, sc);
        }
        // a simple weapon plays motion 0's script: that one
        if (attack > 0) d->game[0] = d->game[attack], d->fly = (u8)attack;   // (its sound and effect scripts too: sm4sh.weapon.sound-thread)
        free(mt);
        free(gb);
        if (d->nmotions) c->nweapons++;
    }
    prop_articles(c);
    entry_articles(c);
    pikmin_weapons(a, c);
    // Duck Hunt's duck: a weapon of the game's kind 268 that lives the whole match (sm4sh_weapon.c, claim sm4sh.duckhunt.resident-item)
    if (!strcmp(c->base.name, "duckhunt")) {
        if (!c->weapons) c->weapons = calloc(SM4SH_WEAPON_DEFS, sizeof *c->weapons);
        if (c->nweapons < SM4SH_WEAPON_DEFS) {
            Sm4shWeaponDef *d = &c->weapons[c->nweapons++];
            snprintf(d->name, sizeof d->name, "duck");
            d->kind = 268;
            d->article = -2;
            d->resident = 1;
            d->pierce = 1;   // (its shots' hits leave it as it is)
            c->duck = 1;
        }
    }
}

static const Sm4shVlGroup *vl_group(const Sm4shChar *c, s32 g) { return g >= 0 && (u32)g < c->nvl ? &c->vl[g] : NULL; }

// Build a weapon def's MSC file from its bytes (kept for streaming).
static void weapon_msc(Sm4shWeaponDef *d)
{
    char err[128];
    if (!d->msc_bytes) return;
    d->msc = sm4sh_msc_load(d->msc_bytes, d->msc_size, d->name, 1, d->kind, err, sizeof err);
    if (!d->msc) fprintf(stderr, "sm4sh: %s\n", err);
}

// The Mii fighters' motions with no animation file whose end frame the game reports (the probe's motion_end_frame; their MotionModule
// is_end turns 1 there and the statuses move on: the Brawler's SpecialHi1Start / SpecialAirHi1Start 0x235 / 0x239 end at 15, mii_b_hi,
// mii_b_ahi 414 -> 0x166; claim sm4sh.mii.motion-ends).
static void mii_motion_ends(Sm4shChar *c)
{
    static const struct { const char *fighter; u32 kind; f32 end; } kEnds[] = {
        { "miifighter", 0x235, 15.0F }, { "miifighter", 0x239, 15.0F },
        { "miifighter", 0x224, 79.0F },   // (Onslaught's flurry: mii_b_s)
        // (the Swordfighter's Chakram throws, SpecialS3 / SpecialAirS3 with no file: the main reads MotionModule end 54 and moves on at the
        // frame past it, mii_sw_s3 463, mii_sw_as3)
        { "miiswordsman", 0x231, 54.0F }, { "miiswordsman", 0x232, 54.0F },
        // (Charge Blast's shots, ground and air: mii_g_n_full 532 .. 580, mii_g_an)
        { "miigunner", 0x211, 49.0F }, { "miigunner", 0x212, 49.0F }, { "miigunner", 0x216, 49.0F },
    };
    for (u32 i = 0; i < SM_ARRAY_COUNT(kEnds); i++)
        if (!strcmp(c->base.name, kEnds[i].fighter) && kEnds[i].kind < c->nmotions && !c->motions[kEnds[i].kind].clip)
            c->motions[kEnds[i].kind].end_fixed = kEnds[i].end;
}

static void load_msc(MatchAssets *a, Sm4shChar *c, const Sm4shFighter *f)
{
    c->msc_first = 0x7FFFFFFF;
    c->msc_param_group = -1;
    c->msc_reflect_hit = -1;
    // the vl groups the natives read (1..; group 0 is the motions' table, loaded as Sm4shMotionDef)
    if (f->have_vl) {
        c->nvl = f->vl.ngroups;
        c->vl = calloc(c->nvl ? c->nvl : 1, sizeof *c->vl);
        for (u32 g = 1; g < f->vl.ngroups; g++) {
            const Sm4shParamGroup *pg = &f->vl.g[g];
            Sm4shVlGroup *vg = &c->vl[g];
            vg->count = pg->count ? pg->count : 1;
            vg->per = pg->per_entry;
            vg->v = calloc(pg->nvalues ? pg->nvalues : 1, sizeof *vg->v);
            vg->isint = calloc(pg->nvalues ? pg->nvalues : 1, 1);
            for (u32 k = 0; k < pg->nvalues; k++) {
                vg->v[k] = (f32)sm4sh_param_num(&pg->v[k]);
                vg->isint[k] = pg->v[k].type != SM4SH_P_F32;
            }
        }
    }
    s32 cfg = -1;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMscFighters); i++)
        if (!strcmp(kMscFighters[i].fighter, c->base.name)) cfg = (s32)i;
    u32 approx = approx_specials(cfg);
    if (cfg < 0 && !approx && !sm4sh_msc_common_env()) {   // (the diagnostic loads every fighter's file)
        simple_weapons(a, c);   // (a body script's shot or prop: Mega Man's forward smash, Villager's tilt)
        return;
    }
    char path[256], err[160];
    snprintf(path, sizeof path, "fighter/%s/script/msc/%s.mscsb", c->base.name, c->base.name);
    c->msc_bytes = sm4sh_fs_read(s_fs, path, &c->msc_size);
    if (!c->msc_bytes) return;
    c->msc = sm4sh_msc_load(c->msc_bytes, c->msc_size, c->base.name, 0, c->base.kind, err, sizeof err);
    if (!c->msc) {
        fprintf(stderr, "sm4sh: %s\n", err);
        return;
    }
    if (cfg < 0) {   // the approximate specials only (sm4sh_msc.h)
        c->msc_first = 0x152;
        if (!strcmp(c->base.name, "rockman")) {   // his normals' statuses, and the end frames the game reports for the motions of the buster's shot (claims sm4sh.rockman.normals, .motion-ends)
            c->msc_own_lo = 0x159, c->msc_own_hi = 0x160, c->msc_own_air = 0x34;
            static const struct { u32 kind; f32 end; u32 pose; } kEnds[] = { { 581, 5.0F, 584 }, { 582, 12.0F, 585 }, { 583, 23.0F, 586 } };
            for (u32 i = 0; i < SM_ARRAY_COUNT(kEnds); i++) {
                if (kEnds[i].kind >= c->nmotions || kEnds[i].pose >= c->nmotions) continue;
                Sm4shMotionDef *md = &c->motions[kEnds[i].kind];
                md->end_fixed = kEnds[i].end;
                md->clip = c->motions[kEnds[i].pose].clip;   // (the pose of the tilt's Start / loop / End: claim sm4sh.rockman.motion-ends)
                md->end = c->motions[kEnds[i].pose].end;
            }
        }
        if (!strcmp(c->base.name, "luigi") && c->nmotions > 597) {   // (his drop's fall and its landing, kinds with no file: the game reports ends 6 and 46, the landing's
            c->motions[593].end_fixed = 6.0F;                          // rate 46 / 67, sp_luigi_hi_ground 435, 438)
            c->motions[597].end_fixed = 46.0F;
            // (the landing plays LandingFallSpecial's animation, 47 frames, end 46: the body gets up from the drop over the landing's 67 ticks; with no
            // clip the sim held the drop's head-down pose to the end. Playtest 2026-12-20, sp_luigi_hi_ground 440 .. 500 hurtboxes; S4P-G1)
            if (c->motions[45].clip && !c->motions[597].clip) c->motions[597].clip = c->motions[45].clip;
            // (the Green Missile's misfire, kind 0x229 (its customs 0x22A, 0x22B), has no file either: the game reports SpecialS's end 43 and the
            // flight goes to 0x15A past it (sp_luigi_s_misfire 2117 .. 2160); with no end the sim flew on into Fall. Playtest 2026-12-22; claim
            // sm4sh.luigi.misfire)
            for (u32 k = 0x229; k <= 0x22B; k++)
                if (!c->motions[k].clip && c->motions[0x225].clip) c->motions[k].clip = c->motions[0x225].clip, c->motions[k].end = c->motions[0x225].end,
                                                                   c->motions[k].end_fixed = 43.0F;
        }
        if (!strcmp(c->base.name, "peach") && c->nmotions > 0x126) {   // (her air item throws, kinds with no file: the game reports ends 30 and 25 for AirF4 / AirLw4,
            c->motions[0x123].end_fixed = c->motions[0x11F].end_fixed = 30.0F;   // sp_peach_lw_item_air_fwd / _air_down 462; the light ones' AirF / AirLw unrecorded:
            c->motions[0x126].end_fixed = c->motions[0x122].end_fixed = 25.0F;   // the same; claim sm4sh.peach.turnip-motions)
            c->motions[0x124].end_fixed = c->motions[0x120].end_fixed = 30.0F;   // (and AirB4, 30, and AirHi4, 29: sp_peach_lw_item_air_dirs 886 / 466;
            c->motions[0x125].end_fixed = c->motions[0x121].end_fixed = 29.0F;   // the light AirB / AirHi taken alike)
        }
        if (!strcmp(c->base.name, "bayonetta") && c->nmotions > 0x227) {   // (Bullet Climax's shots, SpecialNFireH / SpecialAirNFireH, kinds with no file: the game
            c->motions[0x222].end_fixed = c->motions[0x227].end_fixed = 29.0F;   // reports end 29, the loop's length, and its main leaves the loop status 0x15B at
        }                                                                       // that end: the FX sweep's bayonetta sp_n 431, sp_n_air 443; claim sm4sh.bayonetta.fire-end)
        if ((!strcmp(c->base.name, "link") || !strcmp(c->base.name, "toonlink")) && c->nmotions > 0x124)   // (his air smash item throws: the game reports end 25,
            c->motions[0x123].end_fixed = c->motions[0x124].end_fixed = 25.0F;                            // sp_link_lw_throw_air_fwd / _air_back 362; S4P-G1)
        if (!strcmp(c->base.name, "link") || !strcmp(c->base.name, "toonlink") || !strcmp(c->base.name, "peach"))   // (the throw of his bomb, the common item throw, from his own file: claim sm4sh.link.bomb-throw; Peach's turnip too)
            c->msc_own_lo = c->msc_own_hi = c->msc_own_air = S4ST_ITEM_THROW;
        if (!strcmp(c->base.name, "reflet")) {   // (the throw of a spent tome or sword from his own file: sm4sh_msc_sys_s4x.c, claim sm4sh.reflet.tome-queue)
            c->msc_own_lo = 0x16D, c->msc_own_hi = 0x16E, c->msc_own_air = 0x8C;   // (and the revivals of the sword and a book, claim sm4sh.reflet.recharge)
            if (c->nmotions > 0x11E) c->motions[0x11E].end_fixed = 23.0F;   // (its motion, common kind 0x11E, has no file of its own: the game reports end 23, sp_reflet_lw_empty 713)
        }
        mii_motion_ends(c);
        c->msc_specials = approx | approx << SM4SH_MSC_APPROX;
        c->msc_param_group = 12;
        if (!strcmp(c->base.name, "miigunner")) c->msc_reflect_hit = 0x169;   // (the Reflector's turn: SpecialLw1Hit, mii_g_lw_laser 413; claim sm4sh.mii.reflector)
        simple_weapons(a, c);
        return;
    }
    c->msc_first = kMscFighters[cfg].first;
    c->msc_specials = kMscFighters[cfg].specials | approx | approx << SM4SH_MSC_APPROX;
    c->msc_param_group = kMscFighters[cfg].param_group;
    c->msc_reflect_hit = kMscFighters[cfg].reflect_hit;
    // game scripts the natives run by name (Fox's SpecialLwAttack): kept as motions past the table
    for (int k = 0; k < 2 && kMscFighters[cfg].extra_hash[k]; k++) {
        u32 h = kMscFighters[cfg].extra_hash[k];
        const Script *sc = f->have_acmd[SM4SH_ACMD_GAME] ? sm4sh_fighter_script(f, SM4SH_ACMD_GAME, h, "native", NULL) : NULL;
        if (!sc) continue;
        Sm4shMotionDef *m = realloc(c->motions, sizeof *m * (c->nmotions + 2));
        c->motions = m;
        memset(&m[c->nmotions], 0, sizeof *m * 2);
        m[c->nmotions].hash = h;
        m[c->nmotions].game = match_assets_add_script(a, sc);
        c->nmotions++;
    }
    // the weapons
    c->weapons = calloc(SM4SH_WEAPON_DEFS, sizeof *c->weapons);   // (room for the ported articles msc_articles adds: Fox's Illusion)
    for (int k = 0; k < 2; k++) {
        const Sm4shWeaponSpec *ws = &kMscFighters[cfg].weapons[k];
        if (!ws->name) continue;
        Sm4shWeaponDef *d = &c->weapons[c->nweapons++];
        snprintf(d->name, sizeof d->name, "%s", ws->name);
        d->kind = ws->kind;
        d->article = ws->article;
        d->spawn_x = ws->spawn_x;
        d->spawn_y = ws->spawn_y;
        const Sm4shVlGroup *sg = vl_group(c, ws->speed_group), *lg = vl_group(c, ws->life_group);
        d->speed = sg && (u32)ws->speed_col < sg->per ? sg->v[ws->speed_col] : 0.0F;
        d->life = lg && (u32)ws->life_col < lg->per ? (s32)lg->v[ws->life_col] : 0;
        if (!ws->simulated) continue;
        snprintf(path, sizeof path, "fighter/%s/script/msc/%s/%s.mscsb", c->base.name, ws->name, ws->name);
        d->msc_bytes = sm4sh_fs_read(s_fs, path, &d->msc_size);
        weapon_msc(d);
        // its motions and their game scripts
        u32 nm = 0, ng = 0;
        snprintf(path, sizeof path, "fighter/%s/script/animcmd/weapon/%s/motion.mtable", c->base.name, ws->name);
        u8 *mt = sm4sh_fs_read(s_fs, path, &nm);
        snprintf(path, sizeof path, "fighter/%s/script/animcmd/weapon/%s/game.bin", c->base.name, ws->name);
        u8 *gb = sm4sh_fs_read(s_fs, path, &ng);
        Sm4shAcmdFile af;
        bool have = gb && sm4sh_acmd_open(gb, ng, &af);
        d->nmotions = mt ? nm / 4 : 0;
        d->motion_hash = calloc(d->nmotions ? d->nmotions : 1, sizeof(u32));
        d->game = calloc(d->nmotions ? d->nmotions : 1, sizeof(ScriptId));
        for (u32 i = 0; i < d->nmotions; i++) {
            d->motion_hash[i] = be_u32(mt + 4 * i);
            const Script *sc = have ? sm4sh_script_translate(&af, NULL, d->motion_hash[i], "weapon", NULL) : NULL;
            if (sc) d->game[i] = match_assets_add_script(a, sc);
        }
        free(mt);
        free(gb);
    }
}

// A fighter from `fs` (the game's archive).
// Olimar's grab and throws are his Pikmin's (the article is not simulated; claim sm4sh.pikmin.stub): his body scripts of
// Catch, CatchDash, CatchTurn and the four throws hold no grab box and no throw data. The Pikmin's own game scripts
// (fighter/pikmin/script/animcmd/weapon/pikmin/game.bin) do, keyed by the same motion hashes: its CatchDash has the
// grab box and a pummel specifier, its ThrowF / B / Hi / Lw the throw's hit and applier. Those scripts run beside
// the body's (SM4SH_ART_THREAD, only their hitbox and grab / throw commands act).
static void load_article_scripts(MatchAssets *a, Sm4shChar *c, Sm4shFs *fs, const Sm4shFighter *f)
{
    // the body motion, the one whose hash names the article's script (or -1 and `hash`), the frame it leaves (claims sm4sh.pikmin.*: the smashes'
    // scripts leave on the body frame the recorded hit comes at, a smash's own article motion has no body motion of that hash)
    static const struct { s32 kind, via, start; u32 hash; } kArt[] = {
        { S4M_CATCH, S4M_CATCH + 1, 8, 0 }, { S4M_CATCH + 1, S4M_CATCH + 1, 8, 0 }, { S4M_CATCH + 2, S4M_CATCH + 1, 8, 0 },
        { S4M_ATTACK_AIR_F, S4M_ATTACK_AIR_F, 1, 0 }, { S4M_ATTACK_AIR_B, S4M_ATTACK_AIR_B, 1, 0 }, { S4M_ATTACK_AIR_HI, S4M_ATTACK_AIR_HI, 1, 0 },
        { S4M_ATTACK_AIR_LW, S4M_ATTACK_AIR_LW, 1, 0 },   // (the aerials' Pikmin: the script's clock 0 at the body's frame 1, claim sm4sh.pikmin.air-boxes)
        { S4M_CATCH + 4, S4M_CATCH + 4, 1, 0 },   // (the pummel: the article's hit comes at the motion's frame 10)
        { S4M_ATTACK_S4, -1, 10, 0x19027C79u }, { S4M_ATTACK_HI4, S4M_ATTACK_HI4, 7, 0 }, { S4M_ATTACK_LW4, S4M_ATTACK_LW4, 9, 0 },
        { S4M_THROW_F, S4M_THROW_F, 0, 0 }, { S4M_THROW_B, S4M_THROW_B, 0, 0 }, { S4M_THROW_HI, S4M_THROW_HI, 0, 0 }, { S4M_THROW_LW, S4M_THROW_LW, 0, 0 },
    };
    // the folders of the colours' scripts: the red Pikmin's are the base `pikmin` folder's (they differ from the red folder's only in an effect offset)
    static const char *const kFolder[5] = { "pikmin", "yellow", "blue", "white", "violet" };
    for (u32 col = 0; col < 5; col++) {
        char path[160];
        snprintf(path, sizeof path, "fighter/%s/script/animcmd/weapon/%s/game.bin", f->name, kFolder[col]);
        u32 n;
        u8 *b = sm4sh_fs_read(fs, path, &n);
        Sm4shAcmdFile af;
        if (!b || !sm4sh_acmd_open(b, n, &af)) { free(b); continue; }
        for (u32 i = 0; i < SM_ARRAY_COUNT(kArt); i++) {
            if ((u32)kArt[i].kind >= c->nmotions || (kArt[i].via >= 0 && (u32)kArt[i].via >= c->nmotions)) continue;
            u32 hash = kArt[i].via >= 0 ? c->motions[kArt[i].via].hash : kArt[i].hash;
            if (!hash) continue;
            const Script *s = sm4sh_script_translate(&af, f->have_common[SM4SH_ACMD_GAME] ? &f->common[SM4SH_ACMD_GAME] : NULL, hash, "article", NULL);
            if (!s) continue;
            ScriptId id = match_assets_add_script(a, s);
            if (col == 0) {
                c->motions[kArt[i].kind].art = id;
                c->motions[kArt[i].kind].art_start = (u8)kArt[i].start;
            } else c->motions[kArt[i].kind].art_c[col - 1] = id;
        }
        free(b);
    }
}

// Anchored limbs (Sm4shWeaponDef.limb; claim sm4sh.kamui.limb-articles): articles with no MSC whose game scripts hold the hitboxes of
// the owner's move, on joints of the article's own skeleton (fighter/<f>/model/<w>/c00/model.vbn, model.jtb), animated by the
// article's pack (fighter/<f>/motion/<w>/main.pac, its animations named as the article's motions) and hung from the owner's joint
// `attach`. The kinds are the game's (the probe's item kinds: sp_kamui_*). The animations are authored in the owner's model space, so
// the root hangs from the owner's TransN (fitted to the forward smash's recorded boxes, claim sm4sh.kamui.limb-joints).
// A still limb (still 1: Bayonetta's Wicked Weave arm, claim sm4sh.bayonetta.weave-arm) stands where it was made, 1 over its owner's place, and plays
// the motion named as its owner's at its owner's frame since it was made; its boxes are on its joint 0 (its place).
// A joint rider (still 2: Ness's yo-yo, its string and head, claim sm4sh.ness.yoyo) stands on its owner's joint `attach` as his pose puts it (no animation
// of its own), its boxes on its place; made as his up and down smashes start, its motion `hi` / `lw` set as their attack starts (sm4sh_weapon.c rider_*).
static const struct { const char *fighter, *weapon; s32 article, kind; const char *attach; u8 still; s8 hi, lw; } kLimbArticles[] = {
    { "kamui", "dragonhand", 1, 384, "TransN", 0, -1, -1 },
    { "kamui", "spearhand", 2, 385, "TransN", 0, -1, -1 },
    { "kamui", "waterdragon", 3, 386, "TransN", 0, -1, -1 },
    { "bayonetta", "wickedweavearm", 1, 377, "TransN", 1, -1, -1 },   // (her smashes' Wicked Weave arm: sp_bayonetta_fsmash_weave)
    { "bayonetta", "wickedweaveleg", 2, 378, "TransN", 1, -1, -1 },   // (her down smash's Wicked Weave leg, GENERATE_ARTICLE(2): sp_bayonetta_smash_hi_lw 488 ..; S4P-G4)
    // (Ness's yo-yo: the string (article 4, kind 89; no boxes, no motion of its own) is made first, then the head (5, kind 90), whose motions 1 and 2 hold the
    // up and down smashes' boxes; nrm_ness_usmash / nrm_ness_dsmash 600 .. 604)
    { "ness", "yoyo", 4, 89, "RHaveN", 2, -1, -1 },
    { "ness", "yoyohead", 5, 90, "ThrowN", 2, 1, 2 },
};

bool sm4sh_limb_kind(s32 kind)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kLimbArticles); i++)
        if (kLimbArticles[i].kind == kind) return true;
    return false;
}

// The animation name in "Fit<Fighter><Article>Main[<G><nn>]<Name>.omo" ("" when it has none; as sm4sh_artmodel.c reads them).
static void limb_anim_name(const char *entry, char *out, size_t n)
{
    out[0] = 0;
    const char *p = strstr(entry, "Main");
    size_t len = strlen(entry);
    if (!p || len < 4 || strcmp(entry + len - 4, ".omo")) return;
    p += 4;
    const char *end = entry + len - 4;
    if (end - p >= 3 && p[0] >= 'A' && p[0] <= 'Z' && p[1] >= '0' && p[1] <= '9' && p[2] >= '0' && p[2] <= '9') p += 3;
    size_t k = (size_t)(end - p);
    if (k + 1 > n) k = n - 1;
    memcpy(out, p, k);
    out[k] = 0;
}

// An article's own skeleton, joint table and each motion's animation (d->nmotions, motion_hash set): an anchored limb's, a ported
// article's that has boxes on its joints (Zelda's Phantom).
// Animations a ported article's motion plays under another name (claim sm4sh.rockman.leaf-motions: the Leaf Shield's motions Start, Shield and Fly
// and their Reverse for a left-facing owner play SpecialLwStart, SpecialLwLoopL and their Flip; the motion names are CRC-32 matches of its mtable).
#ifndef HH_ANIM
#define HH_ANIM "SpecialHiJump_hoop2"
#endif
#ifndef HH_JOINT
#define HH_JOINT "RotN"
#endif
static const struct { const char *weapon, *anim, *motion; } kArtAnimAlias[] = {
    { "leafshield", "SpecialLwStartFlip", "StartReverse" }, { "leafshield", "SpecialLwLoopFlipL", "Shield" },
    { "leafshield", "SpecialLwLoopFlipL", "Fly" }, { "leafshield", "SpecialLwLoopL", "ShieldReverse" },
    { "leafshield", "SpecialLwLoopL", "FlyReverse" },
    // (Wii Fit Trainer's hoop: its Wait is SpecialHiJump_hoop, its Shoot SpecialHiEnd_hoop; _hoop2 / _hoop3 the other sets', claim sm4sh.wiifit.hulahoop)
    { "hulahoop", HH_ANIM, "Wait" }, { "hulahoop", "SpecialHiEnd_hoop", "Shoot" },
    // (Pikachu's running Thunder Jolt: its one animation FitPikachuDengekiMain is its motion Regular, motion 0)
    { "dengeki", "Main", "Regular" },
};

static void article_model(MatchAssets *a, Sm4shWeaponDef *d, const u8 *jb, u32 nj, const Sm4shSkeleton *skp, const Sm4shPack *pk)
{
    const Sm4shSkeleton sk = *skp;
    // model.jtb: u16 count n, u16 0, then n u16 skeleton indices (the article's joints 2001 + k; as a fighter's 1 + k)
    for (u32 k = 0; jb && nj >= 4 && k < be_u16(jb) && k < SM_ARRAY_COUNT(d->limb_jtb) && 4 + 2 * k + 2 <= nj; k++)
        d->limb_jtb[d->limb_njtb++] = (s16)be_u16(jb + 4 + 2 * k);
    // (no model.jtb: the hoop's joints 2001 .. 2003 are its skeleton's 1 .. 3, Hulahoop1N .. 3N after its root HaveN; claim sm4sh.wiifit.hulahoop)
    if (!jb && d->art == S4ART_HOOP)
        for (u32 k = 0; k + 1 < skp->nbones && k < SM_ARRAY_COUNT(d->limb_jtb); k++) d->limb_jtb[d->limb_njtb++] = (s16)(k + 1);
    u32 nb = sk.nbones;
    s16 *par = malloc(sizeof *par * nb);
    Vec3 *rt = malloc(sizeof *rt * nb), *rr = malloc(sizeof *rr * nb), *rs = malloc(sizeof *rs * nb);
    f32 (*rq)[4] = malloc(sizeof *rq * nb);
    memcpy(par, sk.parent, sizeof *par * nb);
    memcpy(rt, sk.rt, sizeof *rt * nb);
    memcpy(rr, sk.rr, sizeof *rr * nb);
    memcpy(rs, sk.rs, sizeof *rs * nb);
    memcpy(rq, sk.rq, sizeof *rq * nb);
    d->limb_sk = (Skeleton){ .njoints = (u16)nb, .parent = par, .rest_translate = rt, .rest_rotate = rr, .rest_scale = rs,
                             .rest_quat = (const f32 (*)[4])rq };
    d->limb_clip = calloc(d->nmotions, sizeof(ClipId));
    for (u32 e = 0; pk && e < pk->n; e++) {
        char an[64];
        limb_anim_name(pk->e[e].name, an, sizeof an);
        if (!an[0]) {   // (an animation of no motion name, <Fit...>Main.omo: its motion from the alias table alone, as "Main")
            size_t L = strlen(pk->e[e].name);
            if (L < 8 || strcmp(pk->e[e].name + L - 8, "Main.omo")) continue;
            for (u32 i = 0; i < SM_ARRAY_COUNT(kArtAnimAlias); i++) {
                if (strcmp(kArtAnimAlias[i].weapon, d->name) || strcmp(kArtAnimAlias[i].anim, "Main")) continue;
                u32 hm = sm4sh_crc32_lower(kArtAnimAlias[i].motion);
                for (u32 k = 0; k < d->nmotions; k++) {
                    if (d->motion_hash[k] != hm || d->limb_clip[k]) continue;
                    const Clip *cl = sm4sh_clip_load(pk->e[e].data, pk->e[e].size, &sk, "Main", false, NULL);
                    if (cl) d->limb_clip[k] = match_assets_add_clip(a, cl);
                }
            }
            continue;
        }
        u32 h = sm4sh_crc32_lower(an);
        // (the forward smash's animation is AttackS4S for the motion attacks4, as the body's: claim sm4sh.motion.anim-alias)
        char al[64];
        size_t an_n = strlen(an);
        snprintf(al, sizeof al, "%s", an);
        if (an_n >= 3 && !strcmp(an + an_n - 3, "S4S")) al[an_n - 1] = 0;
        u32 h2 = sm4sh_crc32_lower(al);
        // (an animation named after the article, PhantomAttackS, is its motion AttackS: motion 12 of the Phantom's table)
        size_t wl = strlen(d->name);
        u32 h3 = an_n > wl && !strncasecmp(an, d->name, wl) ? sm4sh_crc32_lower(an + wl) : h;
        size_t pl = strlen(d->anim_prefix);
        u32 h4 = pl && an_n > pl && !strncasecmp(an, d->anim_prefix, pl) ? sm4sh_crc32_lower(an + pl) : h;
        u32 h6 = h;
        for (u32 i = 0; i < SM_ARRAY_COUNT(kArtAnimAlias); i++)
            if (!strcmp(kArtAnimAlias[i].weapon, d->name) && !strcmp(kArtAnimAlias[i].anim, an)) {
                h6 = sm4sh_crc32_lower(kArtAnimAlias[i].motion);
                for (u32 k = 0; k < d->nmotions; k++) {
                    if (d->motion_hash[k] != h6 || d->limb_clip[k]) continue;
                    const Clip *cl = sm4sh_clip_load(pk->e[e].data, pk->e[e].size, &sk, an, false, NULL);
                    if (cl) d->limb_clip[k] = match_assets_add_clip(a, cl);
                }
            }
        // (Wario's bike: its SpecialSB* / SpecialAirSB* animations are its motions SpecialS* / SpecialAirS*, SpecialSDrive 10: claim sm4sh.wario.bike-ride)
        char sb[64];
        snprintf(sb, sizeof sb, "%s", an);
        char *bp = strstr(sb, "SpecialSB") ? strstr(sb, "SpecialSB") + 8 : strstr(sb, "SpecialAirSB") ? strstr(sb, "SpecialAirSB") + 11 : NULL;
        if (bp) memmove(bp, bp + 1, strlen(bp));
        u32 h7 = bp ? sm4sh_crc32_lower(sb) : h;
        for (u32 k = 0; k < d->nmotions; k++) {
            if ((d->motion_hash[k] != h && d->motion_hash[k] != h2 && d->motion_hash[k] != h3 && d->motion_hash[k] != h4 && d->motion_hash[k] != h6 && d->motion_hash[k] != h7) ||
                d->limb_clip[k])
                continue;
            const Clip *cl = sm4sh_clip_load(pk->e[e].data, pk->e[e].size, &sk, an, false, NULL);
            if (cl) d->limb_clip[k] = match_assets_add_clip(a, cl);
        }
        // animations named after the owner's motion, not the article's (the Lloid Rocket's SpecialS is its waiting motion 0, SpecialSRide its rider's
        // wait 4, SpecialSRideLoop its flight 8: the ends the recordings show, 45, 24 and 48 frames; claim sm4sh.murabito.rocket-motions), or named
        // for what they show (the sprout's SproutUp is its growth, motion 0, 65 frames; Purupuru its shake when watered, motion 12; the tree's below)
        static const struct { const char *weapon, *anim; u8 motion; } kAlias[] = {
            { "clayrocket", "SpecialS", 0 }, { "clayrocket", "SpecialSRide", 4 }, { "clayrocket", "SpecialSRideLoop", 8 },
            { "sprout", "SproutUp", 0 }, { "sprout", "Purupuru", 12 },
            // (the tree's TreeGrow is its motion 0, Appear (crc32 of the name: 0x6C767E32), 50 frames to its status 2 at sp_murabito_lw_full 549; its
            // motion 4 Stand has no animation; TreeDamage, motion 8 Damage, is matched by name)
            { "tree", "TreeGrow", 0 }, { "tree", "TreeCutR", 12 }, { "tree", "TreeCutL", 16 }, { "tree", "TreeCutDown", 20 },   // (the felled tree: sm4sh_art_dhj.c)
        };
        for (u32 k = 0; k < SM_ARRAY_COUNT(kAlias); k++) {
            if (strcmp(kAlias[k].weapon, d->name) || strcmp(kAlias[k].anim, an) || kAlias[k].motion >= d->nmotions || d->limb_clip[kAlias[k].motion]) continue;
            const Clip *cl = sm4sh_clip_load(pk->e[e].data, pk->e[e].size, &sk, an, false, NULL);
            if (cl) d->limb_clip[kAlias[k].motion] = match_assets_add_clip(a, cl);
        }
    }
}

static void limb_articles(MatchAssets *a, Sm4shChar *c, Sm4shFs *fs, const Sm4shSkeleton *owner_sk)
{
    char path[256];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kLimbArticles); i++) {
        if (strcmp(kLimbArticles[i].fighter, c->base.name)) continue;
        if (!c->weapons) c->weapons = calloc(SM4SH_WEAPON_DEFS, sizeof *c->weapons);
        if (c->nweapons >= SM4SH_WEAPON_DEFS) break;
        const char *wn = kLimbArticles[i].weapon;
        s32 attach = sm4sh_skeleton_find(owner_sk, kLimbArticles[i].attach);
        u32 nm = 0, ng = 0, nv = 0, nj = 0, np = 0;
        snprintf(path, sizeof path, "fighter/%s/script/animcmd/weapon/%s/motion.mtable", c->base.name, wn);
        u8 *mt = sm4sh_fs_read(fs, path, &nm);
        snprintf(path, sizeof path, "fighter/%s/script/animcmd/weapon/%s/game.bin", c->base.name, wn);
        u8 *gb = sm4sh_fs_read(fs, path, &ng);
        snprintf(path, sizeof path, "fighter/%s/model/%s/c00/model.vbn", c->base.name, wn);
        u8 *vb = sm4sh_fs_read(fs, path, &nv);
        snprintf(path, sizeof path, "fighter/%s/model/%s/c00/model.jtb", c->base.name, wn);
        u8 *jb = sm4sh_fs_read(fs, path, &nj);
        snprintf(path, sizeof path, "fighter/%s/motion/%s/main.pac", c->base.name, wn);
        u8 *pb = sm4sh_fs_read(fs, path, &np);
        Sm4shAcmdFile af;
        Sm4shSkeleton sk;
        Sm4shPack pk;
        bool have_sk = vb && sm4sh_skeleton_load(vb, nv, &sk);
        bool have_pk = pb && sm4sh_pack_parse(pb, np, &pk);
        if (mt && nm >= 4 && gb && sm4sh_acmd_open(gb, ng, &af) && have_sk && attach >= 0) {
            Sm4shWeaponDef *d = &c->weapons[c->nweapons++];
            snprintf(d->name, sizeof d->name, "%s", wn);
            d->kind = kLimbArticles[i].kind;
            d->article = kLimbArticles[i].article;
            d->limb = (u8)(1 + kLimbArticles[i].still);
            d->limb_hi = kLimbArticles[i].hi, d->limb_lw = kLimbArticles[i].lw;
            d->limb_attach = (s16)attach;
            d->nmotions = nm / 4;
            d->motion_hash = calloc(d->nmotions, sizeof(u32));
            d->game = calloc(d->nmotions, sizeof(ScriptId));
            for (u32 k = 0; k < d->nmotions; k++) {
                d->motion_hash[k] = be_u32(mt + 4 * k);
                const Script *sc = sm4sh_script_translate(&af, NULL, d->motion_hash[k], "weapon", NULL);
                if (sc) d->game[k] = match_assets_add_script(a, sc);
            }
            article_model(a, d, jb, nj, &sk, have_pk ? &pk : NULL);
        }
        if (have_pk) sm4sh_pack_free(&pk);
        if (have_sk) sm4sh_skeleton_free(&sk);
        free(mt), free(gb), free(vb), free(jb), free(pb);
    }
}

// Ported articles (Sm4shWeaponDef.art; claim sm4sh.weapon.msc-articles): weapons of an approximate special that run their own MSC
// (fighter/<f>/script/msc/<w>/<w>.mscsb) and game scripts on the article natives (sm4sh_msc_sys_art.c) and kinetic types
// (sm4sh_weapon.c art_*). Per article: the game's weapon kind (the probe's item kind), the owner's article index, the vl group of its
// parameters, the statuses the owner's shoot and a hit put it in, the owner's joint it is held at, and what the game's code holds
// that no parameter gives, fitted to the recordings (where the shoot puts it and its speed then, its ground and wall points).
#define CS_HOLD_JOINT "RHaveN"   // (Samus's Charge Shot: in the game at her arm cannon's muzzle, the gun article (kind 75) not made here; divergence sm4sh.samus.cshot-hold)
static const struct {
    const char *fighter, *weapon;
    s32 article, kind, pgroup, shoot_status, hit_status, art;
    const char *hold_joint;
    f32 hold_dx, hold_dy, hold_dz, shoot_dx, shoot_dy, shoot_vx, shoot_vy, ground_dy, side_r, side_dy;
    u32 count_int;
    s32 drop_status, drop_status2;
    f32 drop_dx, drop_dy, drop_vx, drop_dmg_mul;
    s32 straight_col;
    f32 spawn_x, spawn_y, spawn_z, air_spawn_x, air_spawn_y;
    s32 pcol, first_status, pierce;
    s32 life_col;
    f32 shot_speed, shot_angle;
    u32 mirror_flag, back_float;
    u8 stand, model;
    u32 shoot_float, init_iflags;
    const char *anim_prefix;
} kMscArticles[] = {
    // Dedede's Gordo (article 3, kind 0x2A; parameters vl group 20; claims sm4sh.gordo.*): the shoot (Dedede's sys 0x20 0x271A) puts it in
    // status 1 at 20.8997 ahead and 7.5998 up of him, flying (1.99685, 0.72679) on that tick (sp_dedede_gordo_far / _hit / _miss / _air 408, 420);
    // a hit puts it in status 8 (the hop) after its stop; it stands on its ground point 2.0 above its position (every floor touch reads
    // -1.99 on FD's 0.01), its centre 7.0 up (its box's offset); held, it stands near Dedede's ThrowN (fitted, claim sm4sh.gordo.hold);
    // Dedede counts it in his instance int 0x84; taken out of the throw, he drops it: status 5 by him, then status 2 (knocked away at 3.6143,
    // its damage x 0.93345, credited to the hitter: sp_dedede_gordo_cut 383 / 384, one recording; claim sm4sh.gordo.cut)
    { "dedede", "gordo", 3, 0x2A, 20, 1, 8, S4ART_GORDO, "ThrowN", -0.215F, -5.897F, 0.24F, 20.89967F, 7.59978F, 1.996847F, 0.72679F, 2.0F, 5.0F, 7.0F, 0x10000084u,
      5, 2, 12.806F, 9.513F, 3.6143F, 0.93345F, -1, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0, 0, 0, 0, 0.0F, 0.0F, 0, 0, 0, 0, 0, 0 },
    // Mewtwo's Disable (article 1, kind 359: bindball; parameters vl group 19: life 7, speed 2.9; claims sm4sh.mewtwo.bind-*): a straight shot
    // made 7.814 ahead, 11.395 above and 0.783 in front of him (sp_mewtwo_lw_miss 405; 13.895 above in the air, _air 419), gone on its hit or
    // its life
    { "mewtwo", "bindball", 1, 359, 19, -1, -1, S4ART_BINDBALL, NULL, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0,
      -1, -1, 0.0F, 0.0F, 0.0F, 1.0F, 1, 7.814F, 11.395F, 0.7829F, 7.814F, 13.895F, 0, 0, 0, 0, 0.0F, 0.0F, 0, 0, 0, 0, 0, 0 },
    // Villager's flowerpot (article 0, kind 130; its parameters the block of vl group 16 from value 12: life 60, speed 2 / 0.1, brake 0.009,
    // gravity 0.09, fall limit 1.6, break chance 55, bounce life 45; claims sm4sh.pot.*): made held by his dash attack's GENERATE_ARTICLE, let
    // go by its SHOOT_ARTICLE into status 1 at 8.8754 ahead and 6.106 up of him (sp_murabito_pot_land 389, _land2 391, nrm_murabito_dash 392);
    // it flies on through a hit; a floor touch breaks it (status 2, gone at once) or bounces it once
    { "murabito", "flowerpot", 0, 130, 16, 1, -1, S4ART_POT, NULL, 0.0F, 0.0F, 0.0F, 8.8754F, 6.106F, 0.0F, 0.0F, 2.0F, 0.0F, 0.0F, 0,
      -1, -1, 0.0F, 0.0F, 0.0F, 1.0F, -1, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 12, 0, 1, 0, 0.0F, 0.0F, 0, 0, 0, 0, 0, 0 },
    // Yoshi's egg (article 1, kind 54; parameters vl group 16, the variant's row: life 46, gravity 0.09; claims sm4sh.egg.*): made held (status 2)
    // by his up special's flag 0xD, let go by its flag 0xE (ArticleModule 0x2719) into status 0 at 5 ahead and 13 up of him (sp_yoshi_egg_* 394,
    // the air one 406); a hit or a touch of the stage or its life's end breaks it (status 1: the explosion's box, 20 ticks, then gone); its
    // ground point 4 below its position (sp_yoshi_egg_far 431: 4.01 on FD's floor)
    { "yoshi", "tamago", 1, 54, 16, 0, 1, S4ART_EGG, NULL, 0.0F, 0.0F, 0.0F, 5.0F, 13.0F, 0.7292F, 1.4586F, -4.0F, 0.0F, 0.0F, 0,
      -1, -1, 0.0F, 0.0F, 0.0F, 1.0F, -1, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0, 2, 0, 0, 0.0F, 0.0F, 0, 0, 0, 0, 0, 0 },
    // Dedede's star (article 2, kind 41; parameters vl group 22: life 20; claims sm4sh.dedede.star-*): SpecialHiLandingL makes two, one
    // after its ON_FLAG 0x21000010 and one after 0x21000011, the second the mirror of the first: 6.65 ahead and 1.91 above him, a straight
    // shot at 1.5 and 20 degrees above the facing (sp_dedede_hi_star 470), gone at its life's end (status 0's main: 18 ticks recorded)
    { "dedede", "star", 2, 41, 22, -1, -1, S4ART_STAR, NULL, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0,
      -1, -1, 0.0F, 0.0F, 0.0F, 1.0F, -1, 6.65F, 1.9F, 0.0F, 0.0F, 0.0F, 0, 0, 0, 0, 1.5F, 20.0F, 0x21000011u, 0, 0, 0, 0, 0 },
    // Greninja's water (article 1, kind 250; parameters vl group 18: speed 4, life 17; claims sm4sh.gekkouga.water-*): Hydro Pump's
    // SpecialHi / SpecialAirHi make one at frames 1 and 6, at his joint LHaveN, a straight shot at 4 against the direction he travels (his
    // floats 0x1000006 / 7, world axes), gone at its life's end or its floor touch (its ground point 2 below it: fitted, sp_gekkouga_hi)
    { "gekkouga", "water", 1, 250, 18, -1, -1, S4ART_WATER, "LHaveN", 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 2.0F, 0.0F, 0.0F, 0,
      -1, -1, 0.0F, 0.0F, 0.0F, 1.0F, 0, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0, 0, 0, 1, 0.0F, 0.0F, 0, 0x1000006u, 0, 0, 0, 0 },
    // Zelda's Phantom (article 2, kind 38; parameters vl group 19: 0 the slide's speed 3.5, 1 its brake 0.3, 2 the speed per charge level 0.32,
    // 3 the power per level 1.2; claims sm4sh.zelda.phantom-*): SpecialLw's status 0x155 makes it 10 behind Zelda, standing; her 0x15B end
    // shoots it (status 2) with her charge level (her float 0x1000006 -> its instance float 4); its boxes hang from its own joints (2020: its
    // sword); a hit stops it and it goes on; made with its instance flag 6 (read 1 at its end, sp_zelda_lw 489)
    { "zelda", "phantom", 2, 38, 19, 2, -2, S4ART_PHANTOM, NULL, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0,
      -1, -1, 0.0F, 0.0F, 0.0F, 1.0F, -1, -10.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0, 0, 0, -1, 0.0F, 0.0F, 0, 0, 1, 1, 0x1000006u, 1u << 6 },
    // Sonic's spring (article 0, kind 187; parameters vl group 16: 2 the height 10.5, 3 the life 240, 5 the fall's gravity -0.05, 9 the bounce 1.5; claims
    // sm4sh.sonic.spring-*): SpecialHiSquat makes it at his place and it stays (status 2 for two ticks, 3 the rising animation, 48 ticks, then 1 standing
    // until its life ends); made in the air it falls (status 4) with a box and hops once on the floor (6) before it goes (sp_sonic_hi_spring 380,
    // sp_sonic_hi_air 365). Its animation (model.vbn, main.pac) gives the motions' ends
    { "sonic", "gimmickjump", 0, 187, 16, -1, -1, S4ART_SPRING, NULL, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0,
      -1, -1, 0.0F, 0.0F, 0.0F, 1.0F, -1, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0, 0, 0, -1, 0.0F, 0.0F, 0, 0, 1, 1, 0, 0 },
    // Mega Man's Rush Coil (article 2, kind 105; parameters vl group 27 row 0: 0 gravity 0.05, 1 fall limit 0.7, 2 life 120, 5 the lift 5.2; claims
    // sm4sh.rockman.rush-*): made at his place on the ground or in the air (status 3: the launch's countdown of 5 ticks, then status 4, the
    // spring), standing there and falling by its gravity in the air (sp_rockman_hi_air 330 .. 342)
    { .fighter = "rockman", .weapon = "rushcoil", .article = 2, .kind = 105, .pgroup = 27, .shoot_status = -1, .hit_status = -1, .art = S4ART_RUSH,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = 2, .first_status = 3, .stand = 1, .model = 1, .anim_prefix = "Rush" },
    // Mega Man's Crash Bomber (article 1, kind 104; parameters vl group 26 row 0: 0 life 60, 1 speed 2, 4 the stuck life 120; claims sm4sh.rockman.crash-*):
    // SpecialS makes it on frame 18, a straight shot at 2 from 13.884 ahead of him and 7.352 up (sp_rockman_s_far 398)
    { .fighter = "rockman", .weapon = "crashbomb", .article = 1, .kind = 104, .pgroup = 26, .shoot_status = -1, .hit_status = 1, .art = S4ART_CRASH,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = 1, .life_col = 0, .first_status = 0, .spawn_x = 13.884F, .spawn_y = 7.352F, .model = 1 },
    // Mega Man's Leaf Shield (article 3, kind 106; parameters vl group 28 row 0: 2 the shield's life 135, 3 the throw's speed 2.3, 4 its life 60;
    // claims sm4sh.rockman.leaf-*): SpecialLw's GENERATE_ARTICLE_ENABLE(3) makes it over him (status 0: Start, then the orbit's loop), his
    // second press throws it (status 1, a straight flight at column 3); its four leaves' boxes are on its own joints
    { .fighter = "rockman", .weapon = "leafshield", .article = 3, .kind = 106, .pgroup = 28, .shoot_status = 1, .hit_status = -1, .art = S4ART_LEAF,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .pierce = 1, .model = 1,
      .anim_prefix = "SpecialLw" },
    // Ryu's Hadoken (article 0, kind 363; parameters vl group 16: speed 0.9 / 1.2 / 1.5 and life 75 / 67 / 60 for W / M / S, columns 0 .. 5; the
    // Shakunetsu's the same from column 7; claims sm4sh.ryu.hadoken-*): made 13 ahead of Ryu and 11.5 above him on the ground and in the air by
    // the neutral special's script at its frame 12, a straight shot at the strength's speed (sp_ryu_n_tap 332, _hold8, _hold30, _air 346)
    { "ryu", "hadoken", 0, 363, 16, -1, -1, S4ART_HADOKEN, NULL, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0,
      -1, -1, 0.0F, 0.0F, 0.0F, 1.0F, 0, 13.0F, 11.5F, 0.0F, 13.0F, 11.5F, 0, 0, 0, 0, 0.0F, 0.0F, 0, 0, 0, 0, 0, 0 },
    // Robin's Thunder (article 2, kind 182; parameters vl group 16: 0 / 1 Thunder's speed 4 and life 15, 2 / 3 Elthunder's 2.5 and 46, 7 / 8
    // Arcthunder's shot 3.8 and 59, 4 its blast's life 36, 9 / 10 Thoron's speed 7 and life 70; claim sm4sh.reflet.thunder-article): made
    // 10.66 ahead, 11.22 up and 0.397 in front of Robin by SpecialN's script, its first status his level's (sm4sh_weapon.c art_thunder_first;
    // sp_reflet_n_air 432, n_press 430; Thoron's place sp_reflet_n_full 619); a hit ends the shots
    { .fighter = "reflet", .weapon = "thunder", .article = 2, .kind = 182, .pgroup = 16, .shoot_status = -1, .hit_status = -1, .art = S4ART_THUNDER,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = 0, .life_col = -1, .first_status = 0,
      .spawn_x = 10.66F, .spawn_y = 11.2232F, .spawn_z = 0.3975F },
    // Robin's Elwind blade (article 3, kind 183; parameters vl group 18; claim sm4sh.reflet.elwind-article): made where he is by SpecialHi / SpecialHi2,
    // falling (sm4sh_weapon.c art_elwind_dir), gone at its floor touch 2 under it, its life's end or its hit
    { .fighter = "reflet", .weapon = "elwind", .article = 3, .kind = 183, .pgroup = 18, .shoot_status = -1, .hit_status = -1, .art = S4ART_ELWIND,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = 0, .life_col = -1, .first_status = 0, .ground_dy = 2.0F },
    // Robin's Arcfire (article 4, kind 184; parameters vl group 17: 0 / 1 the flight's angle under the facing 25 and speed 2, 2 its life 35, 3 the pillar's
    // 30, 4 its drop 0.1; claim sm4sh.reflet.arcfire-article): made 2 ahead and 20 up of Robin by SpecialS's MSC, a straight flight onto the floor
    // (its ground point 2 under it), then the pillar's statuses 2 .. 4 standing there; it goes on through its hits (the pillar's rehit 8)
    { .fighter = "reflet", .weapon = "gigafire", .article = 4, .kind = 184, .pgroup = 17, .shoot_status = -1, .hit_status = -1, .art = S4ART_GIGAFIRE,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = 0, .life_col = -1, .first_status = 0, .ground_dy = 2.0F,
      .spawn_x = 2.0F, .spawn_y = 20.0F, .pierce = 1 },
    // Ness's and Lucas's PK Thunder head (article 2, kinds 87 / 368; parameters vl groups 21 / 23: 0 life 120, 1 speed 2 / 1.5, 2 the first
    // heading 90, 3 the stick's dead zone 0.5, 4 the turn 8 degrees a tick; claims sm4sh.pk.thunder-*): made 0.4507 ahead, 6.4958 up and 0.0379
    // behind Ness (Lucas: 0.0611, 9.8027, 1.3784) by the up special's MSC, flying along its heading and steered by its owner's stick
    // (sm4sh_weapon.c art_pk_thunder), gone at its life's end or when it touches a floor (its ground point 2 under it, sp_ness_hi_loop 435) or
    // strikes its owner (PK Thunder 2: sp_ness_hi_loop2 444, sp_lucas_hi_loop 437); Ness's flies on through a fighter it hits, no stop (sp_ness_hi_fox
    // 421 .. 538: claim sm4sh.pk.thunder-pierce; Lucas's is unrecorded)
    { .fighter = "ness", .weapon = "pkthunder", .article = 2, .kind = 87, .pgroup = 21, .shoot_status = -1, .hit_status = -1, .art = S4ART_PKTHUNDER,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .ground_dy = 2.0F,
      .spawn_x = 0.4506721F, .spawn_y = 6.4958065F, .spawn_z = -0.0378583F, .pierce = 1, .air_spawn_x = 0.4501838F, .air_spawn_y = 5.1490574F },   // (in the air:
      // its first record 5.149 up of the hovering Ness, sp_ness_hi_air_hover 433; the air pose's hand)
    // Ness's PK Fire (article 1, kind 86; parameters vl group 18, sm4sh_weapon.c art_pkfire_*; claim sm4sh.ness.pkfire-pillar): made by the side special's
    // script at its frame 20, 11.682 ahead and 2.573 up of Ness on the ground (its hit's place at once, sp_ness_s_pillar 422), 7.521 and 0.642 in the air
    // (its first record, sp_ness_s_air_pillar 434); a hit puts it in the pillar (status 1), which goes on through its hits (its boxes' rehit 11)
    { .fighter = "ness", .weapon = "pkfire", .article = 1, .kind = 86, .pgroup = 18, .shoot_status = -1, .hit_status = 1, .art = S4ART_PKFIRE,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .ground_dy = 0.1F,
      .spawn_x = 11.682F, .spawn_y = 2.573F, .air_spawn_x = 7.521F, .air_spawn_y = 0.642F },
    // Lucas's PK Fire (article 1, kind 367; parameters vl group 20: the ground flight 0.6 degrees at 2.5, the air's 0 at 2.8, the bullet's life 19, the
    // pillar's 30, its rise 1, its last scale 0.5): the same pkfire.mscsb as Ness's (byte for byte), made by the side special's script at its frame 20
    // (with Add_Momentum -0.9, 0.1 on Lucas), its first record 9.697 ahead and 6.669 up of Lucas on the ground (sp_lucas_s_far 330), 9.801 and 5.233 in
    // the air (sp_lucas_s_air_far 332); the pillar's one hit (its game script: two boxes for 20 frames). Claim sm4sh.lucas.pkfire-article
    { .fighter = "lucas", .weapon = "pkfire", .article = 1, .kind = 367, .pgroup = 20, .shoot_status = -1, .hit_status = 1, .art = S4ART_PKFIRE,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .ground_dy = 0.1F,
      .spawn_x = 9.6966F, .spawn_y = 6.6685F, .air_spawn_x = 9.8005F, .air_spawn_y = 5.2334F },
    // Zelda's Din's Fire (article 0, kind 34; parameters vl group 17: 0 its life 50, 5 / 6 / 7 its speed 0.5, gaining 0.065 a frame to 7, 8 / 9 / 10
    // the stick's threshold, its turn 1.375 degrees a frame and its limit 74.5, 11 the burst's frames 15, 12 the explosion's life 60; claims
    // sm4sh.zelda.dein-*): made by SpecialSStart's flag 0xE (the MSC's ArticleModule generate), 9.394 ahead and 15.293 up of Zelda (7.55 and 12.98 in
    // the air: sp_zelda_s_far 426, _air 438); its status 0 flies it (dein.mscsb line 4: the speed and the angle while its flag 0 is off), Zelda's end
    // (0x158's flag 0xF: ArticleModule 0x2713) or its life or a touch bursts it (status 1: still, 15 frames), and then it makes the explosion
    // (dein_s, article 3, kind 35: its own place, its life column 12) and goes
    { .fighter = "zelda", .weapon = "dein", .article = 0, .kind = 34, .pgroup = 17, .shoot_status = -1, .hit_status = -1, .art = S4ART_DEIN,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0,
      .spawn_x = 9.394F, .spawn_y = 15.293F, .air_spawn_x = 7.5496F, .air_spawn_y = 12.9831F, .pierce = 1 },
    { .fighter = "zelda", .weapon = "dein_s", .article = 3, .kind = 35, .pgroup = 17, .shoot_status = -1, .hit_status = -2, .art = S4ART_DEIN_S,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = 12, .first_status = 0 },
    // The Mii Gunner's Stealth Burst (SpecialS2's GENERATE_ARTICLE(8), kind 292, stealthbomb.mscsb; vl group 32 row 0: 0 its life 50, 1 / 2 / 3 its
    // growth (to 50 frames, scale 1 .. 1.5), 5 / 6 / 7 its speed 0.7, gaining 0.04 a frame to 5, 8 / 9 / 10 the stick's threshold, turn and limit (all 0:
    // it flies level), 11 its stop's frames 8; claim sm4sh.miigunner.stealth-burst): Din's Fire's MSC in another shape. Made 11.118 ahead and 6.242 over
    // him (6.512 in the air: mii_g_s2_art 412, _as2_art 407), its status 0 flies it until his SpecialS2End's flag 0xF (ArticleModule 0x2713) or its
    // life stops it (status 1, 8 frames), then it makes the blast (stealthbomb_s, article 9, kind 293: 7 %, life 60) at its place and goes
    { .fighter = "miigunner", .weapon = "stealthbomb", .article = 8, .kind = 292, .pgroup = 32, .shoot_status = -1, .hit_status = -1, .art = S4ART_SBURST,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0,
      .spawn_x = 11.1185F, .spawn_y = 6.2419F, .air_spawn_x = 11.1185F, .air_spawn_y = 6.5125F, .pierce = 1 },
    { .fighter = "miigunner", .weapon = "stealthbomb_s", .article = 9, .kind = 293, .pgroup = 32, .shoot_status = -1, .hit_status = -2, .art = S4ART_SBURST_S,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0 },
    // Wii Fit Trainer's Super Hoop (article 0, kind 115, hulahoop.mscsb; vl group 17 row 0; claim sm4sh.wiifit.hulahoop): made by SpecialHiStart's
    // GENERATE_ARTICLE(0), riding her joint (sm4sh_art_more.c hh_*), its boxes on its own joints, let go by SpecialHiEnd's SHOOT_EXIST_ARTICLE(0)
    { .fighter = "wiifit", .weapon = "hulahoop", .article = 0, .kind = 115, .pgroup = 17, .shoot_status = 1, .hit_status = -1, .art = S4ART_HOOP,
      .hold_joint = HH_JOINT, .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = 1, .first_status = 0, .model = 1 },
    { .fighter = "lucas", .weapon = "pkthunder", .article = 2, .kind = 368, .pgroup = 23, .shoot_status = -1, .hit_status = -1, .art = S4ART_PKTHUNDER,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .ground_dy = 2.0F,
      .spawn_x = 0.0611229F, .spawn_y = 9.8026965F, .spawn_z = -1.378409F },
    // Ness's PK Flash and Lucas's PK Freeze (article 0, kinds 85 / 366; parameters vl groups 16 / 18, sm4sh_art_vet.c PKF_*; claims sm4sh.pk.flash-*):
    // made 0.0707 ahead and 9.4701 up of Ness (Lucas: 0.1694 behind, 12.0707 up) by the neutral special's MSC, rising and pulled by the stick until
    // the owner lets go of B (its detonate), then still for its countdown (status 1) and its burst (status 2, the box grown by the charge)
    { .fighter = "ness", .weapon = "pkflash", .article = 0, .kind = 85, .pgroup = 16, .shoot_status = -1, .hit_status = -2, .art = S4ART_PKFLASH,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .ground_dy = 2.0F,
      .spawn_x = 0.0706978F, .spawn_y = 9.4701369F },
    // Wario's bike (article 0, kind 204; parameters vl group 16, sm4sh_art_vet.c WB_*; claim sm4sh.wario.bike-ride): made under Wario by his 0x161, still
    // in its start (status 0), driven from status 2 with Wario carried on it; its boxes hang from its own joints (2004 ..)
    { .fighter = "wario", .weapon = "wariobike", .article = 0, .kind = 204, .pgroup = 16, .shoot_status = -1, .hit_status = -2, .art = S4ART_WBIKE,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .stand = 1, .model = 1 },
    // Samus's Super Missile (article 6, kind 76; parameters vl group 24: 0 life 66, 1 the frames at its first speed 10, 2 that speed 0.6, 3 the gain a
    // tick 0.08; claim sm4sh.samus.super-missile): made 13.672 ahead and 11.013 up of Samus (8.104 and 14.442 in the air) by the side special's MSC (ArticleModule 0x2718), a
    // straight shot that speeds up; a hit or a touch puts it in its explosion (status 1)
    { .fighter = "samus", .weapon = "supermissile", .article = 6, .kind = 76, .pgroup = 24, .shoot_status = -1, .hit_status = 1, .art = S4ART_SMISSILE,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .spawn_x = 13.6721306F,
      .spawn_y = 11.0131705F, .air_spawn_x = 8.1037369F, .air_spawn_y = 14.4424782F },
    // Samus's homing Missile (article 2, kind 72; parameters vl group 21, sm4sh_art_samus.c HM_*; claims sm4sh.samus.missile-*): made by the side
    // special's MSC (ArticleModule 0x2718 2) when the stick crossed before B (0x162 / 0x163), 10.704 ahead and 13.042 up of Samus (9.759 and 14.011
    // in the air: sp_samus_s_homing 397, _air 417), flying at 1.3 and turning toward the nearest foe; a hit or a touch puts it in its explosion (status 1)
    { .fighter = "samus", .weapon = "missile", .article = 2, .kind = 72, .pgroup = 21, .shoot_status = -1, .hit_status = 1, .art = S4ART_HMISSILE,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .spawn_x = 10.7040405F,
      .spawn_y = 13.0422051F, .air_spawn_x = 9.7593536F, .air_spawn_y = 14.0109501F },
    // Samus's Morph Ball Bomb (article 1, kind 71; parameters vl group 27, sm4sh_art_samus.c SB_*; claims sm4sh.samus.bomb-*): made by the down
    // special's MSC at its flag 0x21000011 (ArticleModule 0x2718 1, at most column 0x18000013 of them), 0.0075 ahead of and 3.25 above her (the
    // ball's middle: sp_samus_lw_ground 390, _air 402), popped up and falling; its fuse's end or a foe's touch is its explosion (status 1),
    // whose search box lifts her (her 0x15F)
    { .fighter = "samus", .weapon = "bomb", .article = 1, .kind = 71, .pgroup = 27, .shoot_status = -1, .hit_status = 1, .art = S4ART_SBOMB,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .spawn_x = 0.0075340F,
      .spawn_y = 3.25F, .air_spawn_x = 0.0075340F, .air_spawn_y = 3.25F },
    // Greninja's Water Shuriken (article 0, kind 249; parameters vl group 17, sm4sh_art_samus.c GS_*; claim sm4sh.gekkouga.shuriken): made held by
    // SpecialNStart's GENERATE_ARTICLE(0) (status 0), its charge (status 1) from his 0x157's 0x21 0x3F3, let go by his 0x158 / 0x15A's 0x2719(0) into
    // status 2 (or 4 at the full charge) with its speed, life, size and boxes by the charge; the part-charged one ends on its hit, the full one
    // flies on through its hits. Held, it is drawn at his hand (its place is not compared)
    { .fighter = "gekkouga", .weapon = "shuriken", .article = 0, .kind = 249, .pgroup = 17, .shoot_status = 2, .hit_status = -1, .art = S4ART_GSHURIKEN,
      .hold_joint = "RHaveN", .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = 2, .first_status = 0 },
    // Samus's Charge Shot (article 0, kind 70; parameters vl group 18, sm4sh_art_samus.c CS_*; claim sm4sh.samus.cshot): made held by SpecialNStart's
    // GENERATE_ARTICLE_ENABLE(0) (status 0, at her arm cannon), let go by SpecialNFire's SHOOT_EXIST_ARTICLE(0) into status 1 with her charge, flying
    // at its speed and with its boxes' blend by the charge; a hit ends it
    { .fighter = "samus", .weapon = "cshot", .article = 0, .kind = 70, .pgroup = 18, .shoot_status = 1, .hit_status = -1, .art = S4ART_CSHOT,
      .hold_joint = CS_HOLD_JOINT, .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0 },
    { .fighter = "lucas", .weapon = "pkfreeze", .article = 0, .kind = 366, .pgroup = 18, .shoot_status = -1, .hit_status = -2, .art = S4ART_PKFLASH,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .ground_dy = 2.0F,
      .spawn_x = -0.1694107F, .spawn_y = 12.0706789F },
    // Villager's Lloid Rocket (article 7, kind 139; parameters vl group 17 row 0: 1 the flight's gain 0.05, 2 its top speed in the air 1.8, 3 its fall
    // 0.003, 4 the fall's limit, 5 the flight's life 70, 6 the slowdown's brake 0.025, 7 its fall 0.04, 10 its life 60, 11 the ridden speed's factor 1.3,
    // 15 the ridden gain 0.07, 19 the top speed on the ground 1.6, 21 its hit points 12; claim sm4sh.murabito.rocket): made by SpecialS's first tick
    // 11.5 ahead and 7 above Villager, where it waits (status 0) until his shoot (sm4sh_weapon.c art_rocket_*); its ground point 5 under it
    { .fighter = "murabito", .weapon = "clayrocket", .article = 7, .kind = 139, .pgroup = 17, .shoot_status = -1, .hit_status = -1, .art = S4ART_ROCKET,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .ground_dy = -5.0F,
      .spawn_x = 11.5F, .spawn_y = 7.0F, .model = 1 },
    // Link's arrow (article 1, kind 8; parameters vl group 18 row 0: 0 its life 40, 1 / 2 the speed 3 .. 10 by the charge, 3 / 4 the power 4 .. 12,
    // 7 the gravity 0.053; claims sm4sh.link.arrow-*): made held by SpecialNStart's GENERATE_ARTICLE(1) (status 0), let go by his MSC's 0x2719(1) when B is
    // let go (status 1: its flight, sm4sh_art_link.c); a hit ends it, the stage holds it (status 2). The held one rides the bow's string in the game: here
    // his hand's joint (its place is not compared)
    { .fighter = "link", .weapon = "bowarrow", .article = 1, .kind = 8, .pgroup = 18, .shoot_status = 1, .hit_status = -1, .art = S4ART_ARROW,
      .hold_joint = "LHaveN", .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = 0, .first_status = 0,
      .ground_dy = 0.11F },
    // Link's Gale Boomerang (article 2, kind 6; parameters vl group 17 row 0: 4 the speed 3.1, 7 the slow-down / gain 0.047, 8 the return's top speed 3,
    // 11 its turn 0.75 degrees a tick, 12 its homing 140 ticks; claims sm4sh.link.boomerang-*): made held by SpecialS1's GENERATE_ARTICLE(2) at frame 4
    // (status 1), thrown by its SHOOT_ARTICLE(2) at frame 26 (status 2: out, slowing), back toward him (status 3) after its hit or under 0.3, caught by
    // him within 9 of his WaistN (status 1 again; his 0x15A), gone at SpecialS2's Article_Event(2)
    { .fighter = "link", .weapon = "boomerang", .article = 2, .kind = 6, .pgroup = 17, .shoot_status = 2, .hit_status = -2, .art = S4ART_BOOMERANG,
      .hold_joint = "LHaveN", .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 1 },
    // Toon Link's arrow and boomerang (kinds 208 and 206; his vl groups 18 and 17, laid out as Link's; their MSC files are Link's to the byte): the same
    // articles, his own numbers (sm4sh_art_link.c's tunings; S4P-G1, playtest 2026-12-20: they left as simple weapons, too early)
    { .fighter = "toonlink", .weapon = "bowarrow", .article = 1, .kind = 208, .pgroup = 18, .shoot_status = 1, .hit_status = -1, .art = S4ART_ARROW,
      .hold_joint = "LHaveN", .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = 0, .first_status = 0,
      .ground_dy = 0.11F },
    { .fighter = "toonlink", .weapon = "boomerang", .article = 2, .kind = 206, .pgroup = 17, .shoot_status = 2, .hit_status = -2, .art = S4ART_BOOMERANG,
      .hold_joint = "LHaveN", .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 1 },
    // Timber's seed (article 8, kind 140; claim sm4sh.murabito.timber): made by SpecialLw1's game script in Villager's hand, 0.4647 along his joint
    // RHaveN's y (fitted to the recorded path within 0.006, sp_murabito_lw_full 382 .. 393), it goes with the hand until his MSC plants it (removes it
    // and makes the sprout)
    { .fighter = "murabito", .weapon = "seed", .article = 8, .kind = 140, .pgroup = 0, .shoot_status = -1, .hit_status = -1, .art = S4ART_SEED,
      .hold_joint = "RHaveN", .hold_dy = -0.4647F, .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0 },
    // Timber's sprout (article 9, kind 141; parameters vl group 23 row 0: 0 its life 840, 1 the waterings it takes 5, 3 its search box 4; claim
    // sm4sh.murabito.timber): made by the plant 10 ahead of Villager on the floor the plant test found, 0.06 over it (sp_murabito_lw_full 394: -50, 0.06),
    // standing; it grows (status 0, its motion SproutUp, 65 frames) then waits for water (status 2)
    { .fighter = "murabito", .weapon = "sprout", .article = 9, .kind = 141, .pgroup = 23, .shoot_status = -1, .hit_status = -1, .art = S4ART_SPROUT,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .spawn_x = 10.0F, .spawn_y = 0.06F,
      .model = 1 },
    // The Mii Gunner's Charge Blast (article 3, kind 287; parameters his vl group 20 row 0, Samus's group 18's layout: 0 its life 60, 1 its angle 0,
    // 2 .. 3 its speed 1.6 .. 3, 4 .. 5 its scale 0.3 .. 1, by the charge; its boxes 3 .. 22 damage; claim sm4sh.mii.charge-blast): Samus's Charge Shot's code (sm4sh_art_samus.c), let go at
    // 13.2506 ahead and 6.0415 up of him (mii_g_n_full 534, mii_g_an 409)
    { .fighter = "miigunner", .weapon = "gunnercharge", .article = 3, .kind = 287, .pgroup = 20, .shoot_status = 1, .hit_status = -1, .art = S4ART_CSHOT,
      .hold_joint = CS_HOLD_JOINT, .shoot_dx = 13.2506F, .shoot_dy = 6.0415F, .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F,
      .straight_col = -1, .life_col = -1, .first_status = 0 },
    // The Mii Gunner's Flame Pillar (article 7, kind 291: flamepillar; parameters vl group 30; claim sm4sh.mii.flame-pillar): PK Fire's article
    // (sm4sh_weapon.c art_pkfire_*) on its own MSC, made by SpecialS1's script, its first record 12.501 ahead and 7.715 up of him on the ground
    // (mii_g_s 420), 12.499 and 2.999 in the air (mii_g_as 415); its ground point 2.4 under it (column 8)
    { .fighter = "miigunner", .weapon = "flamepillar", .article = 7, .kind = 291, .pgroup = 30, .shoot_status = -1, .hit_status = 1, .art = S4ART_PKFIRE,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .ground_dy = 2.4F,
      .spawn_x = 12.5010F, .spawn_y = 7.7149F, .air_spawn_x = 12.4991F, .air_spawn_y = 2.9990F },
    // The Mii Gunner's Lunar Launch blast (article 10, kind 294: bottomshoot): SpecialHi1's GENERATE_ARTICLE(10) on frame 11 makes it at his place,
    // flying 2.8 a tick at 93 degrees under his facing (the game's code: (-0.1465, -2.7962) facing right, mii_g_ahi 406 .. 411), its life (14 on its first tick) and its
    // ground point 2.5 under it ending it (its main: sys 0x1A 0x2722, then sys 0x21 9); claim sm4sh.mii.lunar-launch
    { .fighter = "miigunner", .weapon = "bottomshoot", .article = 10, .kind = 294, .pgroup = 13, .shoot_status = -1, .hit_status = -1, .art = S4ART_BSHOOT,
      .ground_dy = 2.5F, .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0,
      .shot_speed = 2.8F, .shot_angle = -93.0F },
    // The Mii Brawler's Shot Put (article 1, kind 280; parameters vl group 17 row 0: 0 its life 72, 2 gravity 0.22, 3 fall limit 4, 6 / 7 the
    // floor bounce's 0.7 along and 0.5 across; group 18 its ground point 2.4 under it; claim sm4sh.mii.shot-put): SpecialN1's
    // GENERATE_ARTICLE_ENABLE makes it held in his hand (status 0), its SHOOT_EXIST_ARTICLE on frame 27 lets it go (status 1, kinetic type 0x20)
    // at 9.843 ahead and 11.912 up of him at 2.25 along 45 degrees (his group 12 row 0: (1.591, 1.591)); a hit stops it for the hitlag and it goes
    // on (mii_b_n 427 .. 492)
    { .fighter = "miifighter", .weapon = "ironball", .article = 1, .kind = 280, .pgroup = 17, .shoot_status = 1, .hit_status = -2, .art = S4ART_IRONBALL,
      .hold_joint = "RHaveN", .shoot_dx = 9.8431F, .shoot_dy = 11.9124F, .shoot_vx = 1.590990F, .shoot_vy = 1.590990F, .ground_dy = -2.4F, .side_r = 2.4F,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = 0, .first_status = 0 },
    // Timber's droplet (article 11, kind 144; vl group 24 row 0) and tree (article 10 here: the sprout makes it, not his MSC; kind 142; vl group 25
    // row 0: 1 its life 600): claim sm4sh.murabito.timber-water, sm4sh_art_dhj.c
    { .fighter = "murabito", .weapon = "sprinkling_water", .article = 11, .kind = 144, .pgroup = 24, .shoot_status = -1, .hit_status = -1,
      .art = S4ART_WATERING, .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0 },
    // The tree's stump (kind 143, stump.mscsb): made by the tree's status 3 (its GENERATE_ARTICLE(0)) at the tree's place as it falls; the article number 13
    // is the sim's (12 is Balloon Trip's helmet); claim sm4sh.murabito.tree-chop
    { .fighter = "murabito", .weapon = "stump", .article = 13, .kind = 143, .pgroup = 25, .shoot_status = -1, .hit_status = -1, .art = S4ART_STUMP,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .model = 1 },
    { .fighter = "murabito", .weapon = "tree", .article = 10, .kind = 142, .pgroup = 25, .shoot_status = -1, .hit_status = -1, .art = S4ART_TREE,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .model = 1 },
    // Villager's bowling ball (article 2, kind 132; parameters the block of vl group 16 from value 26: 4 its gravity 0.19, 5 its fall limit 2.8, 7 its
    // ground point 3; sm4sh_art_dhj.c): made held by his forward smash's unk_0A7BF1D4(2, 0) at frame 1, dropped by its SHOOT_ARTICLE(2) at frame 19
    { .fighter = "murabito", .weapon = "bowlingball", .article = 2, .kind = 132, .pgroup = 16, .shoot_status = 1, .hit_status = -1, .art = S4ART_BBALL,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .pcol = 26, .pierce = 1 },
    // Villager's slingshot (article 4, kind 134; sm4sh_art_dhj.c): made by his forward and back air's unk_0A7BF1D4(4, 1), it stands at him on his air
    // attack's frame and plays his motion; its own game script makes its shot (its article 0) and lets it go at frame 8
    // Pac-Man's Power Pellet (article 0, kind 299, esa.mscsb; parameters vl group 49, the variant's row: 3 the path's step / 10 (0.5), 4 its turn a
    // tick in degrees (8); claim sm4sh.pacman.pellet-steer): made by SpecialSStart's GENERATE_ARTICLE(0) 8 ahead of and 6 above him, steered by his
    // stick from his hold on, its path's points his move follows (sm4sh_art_dhj.c esa_*)
    { .fighter = "pacman", .weapon = "esa", .article = 0, .kind = 299, .pgroup = 49, .shoot_status = -1, .hit_status = -2, .art = S4ART_ESA,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0 },
    // Pac-Man's trampoline (article 1, kind 300, trampoline.mscsb; parameters vl group 55, the variant's row: int 0 its life 300; claims
    // sm4sh.pacman.trampoline-*): made by SpecialHiStart's GENERATE_ARTICLE(1) 3 above him, it stays there; his fall onto it bounces him
    // (sm4sh_art_dhj.c tramp_*)
    { .fighter = "pacman", .weapon = "trampoline", .article = 1, .kind = 300, .pgroup = 55, .shoot_status = -1, .hit_status = -1, .art = S4ART_TRAMP,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .model = 1 },
    // Pac-Man's Fire Hydrant (article 2, kind 301, firehydrant.mscsb; parameters vl group 57 row 0: int 0 its life 400, 2 / 3 / 4 its fall's first
    // speed, gravity and limit 2 / 0.1 / 3.2, int 6 its shots 2, int 7 / 8 the ticks to the first shot and between shots 90 / 120; claims
    // sm4sh.pacman.hydrant-*): made by SpecialLw's GENERATE_ARTICLE(2) at his place, it falls with its box, stands as a floor 13.01 high and shoots
    // its water (sm4sh_art_more.c hy_*). The water (kind 302, firehydrantwater.mscsb; vl group 59: 0 its speed 1.35, int 1 its life 40) is the
    // hydrant's own article 0 (sys 0x20 0x2710 from its MSC): its number here is the sim's (HY_WATER_ARTICLE), Pac-Man never makes it himself.
    // Mario's F.L.U.D.D. water (kind 3, pumpwater.mscsb; parameters vl group 19 row 0: 0 / 1 its speed 4.3 + 4.3 x the charge, 2 its fall 0.17 a tick, 4 its
    // life 12, 7 the push 55 x the charge; claims sm4sh.mario.pumpwater-*): the pump's article 0 (its MSC's sys 0x20 0x2710), made by the pump's shots on
    // Mario's side (sm4sh_art_more.c pw_*; the pump itself is a prop, kPropArticles): its number here is the sim's (PW_ARTICLE)
    { .fighter = "mario", .weapon = "pumpwater", .article = 43, .kind = 3, .pgroup = 19, .shoot_status = -1, .hit_status = -2, .art = S4ART_PWATER,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = 4, .first_status = 0, .pierce = 1 },
    { .fighter = "pacman", .weapon = "firehydrant", .article = 2, .kind = 301, .pgroup = 57, .shoot_status = -1, .hit_status = -2, .art = S4ART_HYDRANT,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .pierce = 1 },
    { .fighter = "pacman", .weapon = "firehydrantwater", .article = 42, .kind = 302, .pgroup = 59, .shoot_status = -1, .hit_status = -2, .art = S4ART_HWATER,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .pierce = 1 },
    // Mega Man's Air Shooter (up air's GENERATE_ARTICLE(8) on frame 10; kind 153, airshooter.mscsb; vl group 19 row 0: int 0 its life 51, 1 its first
    // speed 0.1, 2 its gain a tick 0.07, 3 its most 1.5; claim sm4sh.rockman.air-shooter): a whirlwind rising from 2.157 ahead and 12.202 over him, through
    // what it hits (sm4sh_art_more.c as_*). His Hard Knuckle (down air's GENERATE_ARTICLE(5) on frame 22; kind 108, hardknuckle.mscsb; vl group 18 row 0:
    // int 0 its life 13, 1 its speed 4.2, int 2 its life on the floor 5; claim sm4sh.rockman.hard-knuckle): straight down from 0.395 ahead and 1.389
    // over him, a 9-tick stop on its hit, on the floor its status 1 (no box) till its life is out
    { .fighter = "rockman", .weapon = "airshooter", .article = 8, .kind = 153, .pgroup = 19, .shoot_status = -1, .hit_status = -2, .art = S4ART_ASHOOTER,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .spawn_x = 2.157F, .spawn_y = 12.202F,
      .pierce = 1, .model = 1 },
    { .fighter = "rockman", .weapon = "hardknuckle", .article = 5, .kind = 108, .pgroup = 18, .shoot_status = -1, .hit_status = -2, .art = S4ART_HKNUCKLE,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .spawn_x = 0.395F, .spawn_y = 1.389F,
      .model = 1 },
    // The Mii Gunner's Grenade Launch (SpecialN3's GENERATE_ARTICLE(6); kind 290, grenadelauncher.mscsb; vl group 28 row 0: int 0 its life 80, float 1
    // its gravity 0.07, 2 its most fall 1.5, 3 its speed 1.3, 4 its brake 0.01, int 5 its angle 38, float 6 its bounce 0.6, int 7 its bounces 1; claim
    // sm4sh.miigunner.grenade): thrown up ahead, bouncing once, its status 1 the blast on its second floor touch, its life out or its box's hit
    { .fighter = "miigunner", .weapon = "grenadelauncher", .article = 6, .kind = 290, .pgroup = 28, .shoot_status = -1, .hit_status = 1, .art = S4ART_GRENADE,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = 0, .first_status = 0, .spawn_x = 5.0159F, .spawn_y = 6.6171F,
      .air_spawn_x = 5.0157F, .air_spawn_y = 8.2088F, .model = 1 },
    // Its Bomb Drop (SpecialLw2's GENERATE_ARTICLE(11); kind 295, groundbomb.mscsb; vl group 35 row 0: int 0 its life 60, int 1 the life its motion 1
    // starts at 45, float 2 its speed 0.6, 5 its gravity 0.05, 6 its ground point 2, 7 its bounce 0.6, 8 the speed it rests under 0.2; claim
    // sm4sh.miigunner.bomb-drop): dropped ahead, bouncing till it rests, its status 1 the blast when its life is out or its box hits
    { .fighter = "miigunner", .weapon = "groundbomb", .article = 11, .kind = 295, .pgroup = 35, .shoot_status = -1, .hit_status = 1, .art = S4ART_GBOMB,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = 0, .first_status = 0, .spawn_x = 9.7834F, .spawn_y = 3.9753F,
      .air_spawn_x = 9.7839F, .air_spawn_y = 3.9737F, .model = 1 },
    { .fighter = "murabito", .weapon = "slingshot", .article = 4, .kind = 134, .pgroup = 16, .shoot_status = -1, .hit_status = -1, .art = S4ART_SLING,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0 },
    // its shot (the slingshot's article 0, kind 135; the article number here is the sim's, ART_BULLET in sm4sh_art_dhj.c: Villager never makes it
    // himself; parameters the block of vl group 16 from value 41: 0 its speed 4.8, 2 its fall 0.1, 6 its life 14)
    { .fighter = "murabito", .weapon = "bullet", .article = 40, .kind = 135, .pgroup = 16, .shoot_status = 1, .hit_status = -1, .art = S4ART_BULLET,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .pcol = 41 },
    // Pikachu's Thunder (sm4sh_art_pika.c; claim sm4sh.pikachu.thunder-bolt): the cloud (article 1, kind 23) his SpecialLw's main makes, and its
    // bolts (kaminari, kind 22; parameters vl group 18: 0 the speed -4, 2 the fall past the node that strikes him, 8); the bolts meet his joint
    // named as the hold joint
    { .fighter = "pikachu", .weapon = "cloud", .article = 1, .kind = 23, .pgroup = 0, .shoot_status = -1, .hit_status = -2, .art = S4ART_CLOUD,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0 },
    { .fighter = "pikachu", .weapon = "kaminari", .article = 2, .kind = 22, .pgroup = 18, .shoot_status = -1, .hit_status = -2, .art = S4ART_KAMINARI,
      .hold_joint = "BustN", .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0 },
    // Pikachu's Thunder Jolt (sm4sh_art_pika.c; claims sm4sh.pikachu.jolt-*): the air ball (dengekidama, article 0, kind 20) and the ball that runs
    // along the stage (dengeki, kind 21: made by the game's code, its article number here the sim's own, 40; its model's ball carries its boxes);
    // parameters vl group 12, row 0
    { .fighter = "pikachu", .weapon = "dengekidama", .article = 0, .kind = 20, .pgroup = 12, .shoot_status = -1, .hit_status = -2, .art = S4ART_JOLT,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0 },
    { .fighter = "pikachu", .weapon = "dengeki", .article = 40, .kind = 21, .pgroup = 12, .shoot_status = -1, .hit_status = -2, .art = S4ART_JOLTG,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .model = 1 },
    // Duck Hunt's can (article 2, kind 267; parameters vl group 18, the variant's row; sm4sh_art_dhj.c)
    { .fighter = "duckhunt", .weapon = "can", .article = 2, .kind = 267, .pgroup = 18, .shoot_status = -1, .hit_status = -2, .art = S4ART_CAN,
      .hold_joint = "RHaveN", .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0 },
    // Bowser Jr.'s falling Clown Car (Abandon Ship: article 5, kind 310; parameters vl group 18, the variant's row; sm4sh_art_dhj.c)
    { .fighter = "koopajr", .weapon = "remainclown", .article = 5, .kind = 310, .pgroup = 18, .shoot_status = -1, .hit_status = -2, .art = S4ART_RCLOWN,
      .hold_joint = NULL, .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0 },
    // Duck Hunt's clay pigeon (article 1, kind 266; parameters vl group 20, the variant's row; sm4sh_art_dhj.c)
    { .fighter = "duckhunt", .weapon = "clay", .article = 1, .kind = 266, .pgroup = 20, .shoot_status = -1, .hit_status = -2, .art = S4ART_CLAY,
      .hold_joint = "RHaveN", .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0 },
    // Duck Hunt's Wild Gunman (article 0, kind 264; parameters vl group 22, the variant's row) and his shot (kind 265, the gunman's own article 1,
    // which the sim numbers 20 in Duck Hunt's table: none of his scripts makes it; sm4sh_art_dhj.c, claims sm4sh.duckhunt.gunman-*): made standing
    // 10 ahead of him (sp_duckhunt_lw_hit_near 394: 39.45 by his 29.45)
    { .fighter = "duckhunt", .weapon = "gunman", .article = 0, .kind = 264, .pgroup = 22, .shoot_status = -1, .hit_status = -2, .art = S4ART_GUNMAN,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .stand = 1, .spawn_x = 10.0F,
      .pierce = 1 },
    // The Mii Swordfighter's Shuriken of Light (article 2, kind 282; parameters vl group 24: 1 its life 30, 2 its speed 1, 3 its gain 0.1 a tick, 4 its
    // limit 4) and Chakram (article 1, kind 283; vl group 21: 2 the tapped one's life 30, 4 its speed 3, 6 its loss 0.035 a tick, 7 the limit 4), and the
    // Gunner's Laser Blaze (article 2, kind 286, rapidshot_bullet: speed 7, life 22, the game's code's); sm4sh_art_dhj.c, claims sm4sh.mii.shuriken /
    // chakram / laser-blaze. The two thrown ones are held in his hand from SpecialN2's / SpecialS3's GENERATE_ARTICLE and let go by their SHOOT_ARTICLE
    { .fighter = "miiswordsman", .weapon = "lightshuriken", .article = 2, .kind = 282, .pgroup = 24, .shoot_status = 2, .hit_status = -1, .art = S4ART_LSHURIKEN,
      .hold_joint = "LHaveN", .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 1,
      .shoot_dx = 12.5F, .shoot_dy = 5.0F, .air_spawn_x = 12.5F, .air_spawn_y = 5.0F,
      .hold_dx = 0.84F, .hold_dy = -0.05F, .hold_dz = 0.12F },   // (the held place: LHaveN's frame, least squares over the held records of mii_sw_n2 / an2)
    { .fighter = "miiswordsman", .weapon = "chakram", .article = 1, .kind = 283, .pgroup = 21, .shoot_status = 2, .hit_status = -1, .art = S4ART_CHAKRAM,
      .hold_joint = "LHaveN", .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 1,
      .shoot_dx = 10.1159433F, .shoot_dy = 5.7594588F, .air_spawn_x = 10.1161394F, .air_spawn_y = 7.439785F, .pierce = 1 },
    { .fighter = "miigunner", .weapon = "rapidshot_bullet", .article = 2, .kind = 286, .pgroup = 0, .shoot_status = -1, .hit_status = -1, .art = S4ART_RAPIDSHOT,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0,
      .spawn_x = 11.3955F, .spawn_y = 7.3698F },
    // The Mii Gunner's forward air blast (article 1, kind 296: attackairf_bullet; its parameters vl group 16: column 2 its speed 3.8): AttackAirF's
    // GENERATE_ARTICLE(1) on frame 9 makes it 13.724 ahead of and 8.478 above the Gunner, shown there on that tick, then straight at 3.8 a tick; its
    // life 14 (12 on its first record: two mains), its MSC removing it at 0 or on a stage touch (status 1); a hit ends it (the laser's rules,
    // sm4sh_art_dhj.c mii_*; mii_g_fair 395 .. 406, claim sm4sh.mii.fair-blast)
    { .fighter = "miigunner", .weapon = "attackairf_bullet", .article = 1, .kind = 296, .pgroup = 16, .shoot_status = -1, .hit_status = -1,
      .art = S4ART_RAPIDSHOT, .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0,
      .spawn_x = 13.7238F, .spawn_y = 8.4781F, .shot_speed = 3.8F },
    // Fox's Illusion and Falco's Falco Phantasm (article 2, kinds 28 / 32, parameters vl group 20 / 19: the copy's and the trail's lives 6 / 3;
    // illusion.mscsb; sm4sh_art_more.c, claim sm4sh.fox.illusion): the copy with the box, then its trail, each where its owner stood before
    { .fighter = "fox", .weapon = "illusion", .article = 2, .kind = 28, .pgroup = 20, .shoot_status = -1, .hit_status = -1, .art = S4ART_ILLUSION,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = 0, .first_status = 0, .pierce = 1 },
    { .fighter = "falco", .weapon = "illusion", .article = 2, .kind = 32, .pgroup = 19, .shoot_status = -1, .hit_status = -1, .art = S4ART_ILLUSION,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = 0, .first_status = 0, .pierce = 1 },
    // Yoshi's Yoshi Bomb stars (article 0, kind 53; star.mscsb; sm4sh_art_more.c, claim sm4sh.yoshi.bomb-stars): two from the landing, out either way
    { .fighter = "yoshi", .weapon = "star", .article = 0, .kind = 53, .pgroup = -1, .shoot_status = -1, .hit_status = -1, .art = S4ART_YSTAR,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .pierce = 1 },
    // Bowser's Fire Breath flame (article 0, kind 95, parameters vl group 16: life column 1; breath.mscsb; sm4sh_art_more.c, claim sm4sh.koopa.breath)
    { .fighter = "koopa", .weapon = "breath", .article = 0, .kind = 95, .pgroup = 16, .shoot_status = -1, .hit_status = -1, .art = S4ART_BREATH,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = 1, .first_status = 0, .pierce = 1 },
    // Charizard's Flamethrower flame (article 0, kind 221, parameters vl group 19: life column 1; breath.mscsb; sm4sh_art_more.c lz_generate, claim
    // sm4sh.lizardon.flame)
    { .fighter = "lizardon", .weapon = "breath", .article = 0, .kind = 221, .pgroup = 19, .shoot_status = -1, .hit_status = -1, .art = S4ART_BREATH,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = 1, .first_status = 0, .pierce = 1 },
    // Lucario's Force Palm blast (article 1, kind 84, qigong.mscsb): SpecialS's game script makes it at its frame 23 when nothing was caught
    // (IS_GENERATABLE_ARTICLE(1)), 13 ahead of him and 7 up (sp_lucario_s_miss 413: (-47, 7.01) by his (-60, 0.01)); its motion 0's two boxes
    // (11 % size 5.6 and 7 % size 3, angle 43, the aura's) for two frames, then gone at its frame 10 (unk_300A0A85, 423); claim
    // sm4sh.lucario.force-palm-blast
    { .fighter = "lucario", .weapon = "qigong", .article = 1, .kind = 84, .pgroup = 13, .shoot_status = -1, .hit_status = -1, .art = S4ART_BLAST,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .pierce = 1,
      .spawn_x = 13.0F, .spawn_y = 7.0F },
    // Charizard's Flare Blitz blast (article 2, kind 224, explosion.mscsb; parameters his side special's vl group 13): the blown-back status 0x159 makes it
    // at his HeadN (sp_lizardon_s_hit 411: (63.87, 7.86, 0.55), the joint to 0.01) as it begins (`20: 2718 2`, sp_lizardon_s_hit 411) once the rush has hit; it stands where it is made, its motion 0's game script two 15 % boxes
    // (radii 11 and 5, angle 361, fire), its life 3 ticks (the game's code: no column of the row holds it); claim sm4sh.lizardon.blitz-blast
    { .fighter = "lizardon", .weapon = "explosion", .article = 2, .kind = 224, .pgroup = 13, .shoot_status = -1, .hit_status = -1, .art = S4ART_BLAST,
      .hold_joint = "HeadN", .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0, .pierce = 1 },
    // Bowser Jr.'s Clown Cannon ball (article 3, kind 308, parameters vl group 17: life column 11; cannonball.mscsb; sm4sh_art_more.c, claim
    // sm4sh.koopajr.cannon): made ahead of him as he fires, straight on; a hit bounces it back (status 1)
    { .fighter = "koopajr", .weapon = "cannonball", .article = 3, .kind = 308, .pgroup = 17, .shoot_status = -1, .hit_status = -1, .art = S4ART_CANNON,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = 11, .first_status = 0 },
    { .fighter = "duckhunt", .weapon = "gunmanbullet", .article = 20, .kind = 265, .pgroup = 22, .shoot_status = -1, .hit_status = -1, .art = S4ART_GUNBULLET,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0 },
    // The captures' articles (sm4sh_art_inhale.c, no MSC run): Kirby's and Dedede's spat star (starmissile, kinds 11 and 40) and the egg of Yoshi's
    // Egg Lay (his tamago, kind 54, a second definition beside the thrown egg's: no script of his generates it, so its article number is the
    // sim's own, 32). The star's box is its motion 0's game script.
    { .fighter = "kirby", .weapon = "starmissile", .article = 23, .kind = 11, .pgroup = 0, .shoot_status = -1, .hit_status = -2, .art = S4ART_SPITSTAR,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0 },
    { .fighter = "dedede", .weapon = "starmissile", .article = 1, .kind = 40, .pgroup = 0, .shoot_status = -1, .hit_status = -2, .art = S4ART_SPITSTAR,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 0 },
    { .fighter = "yoshi", .weapon = "tamago", .article = 32, .kind = 54, .pgroup = 0, .shoot_status = -1, .hit_status = -2, .art = S4ART_LAYEGG,
      .drop_status = -1, .drop_status2 = -1, .drop_dmg_mul = 1.0F, .straight_col = -1, .life_col = -1, .first_status = 2 },
};

static void msc_articles(MatchAssets *a, Sm4shChar *c, Sm4shFs *fs, const Sm4shSkeleton *owner_sk)
{
    char path[256];
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMscArticles); i++) {
        if (strcmp(kMscArticles[i].fighter, c->base.name)) continue;
        if (!c->weapons) c->weapons = calloc(SM4SH_WEAPON_DEFS, sizeof *c->weapons);
        if (c->nweapons >= SM4SH_WEAPON_DEFS) break;
        const char *wn = kMscArticles[i].weapon;
        u32 nm = 0, ng = 0, nb = 0;
        snprintf(path, sizeof path, "fighter/%s/script/msc/%s/%s.mscsb", c->base.name, wn, wn);
        u8 *mb = sm4sh_fs_read(fs, path, &nb);
        snprintf(path, sizeof path, "fighter/%s/script/animcmd/weapon/%s/motion.mtable", c->base.name, wn);
        u8 *mt = sm4sh_fs_read(fs, path, &nm);
        snprintf(path, sizeof path, "fighter/%s/script/animcmd/weapon/%s/game.bin", c->base.name, wn);
        u8 *gb = sm4sh_fs_read(fs, path, &ng);
        Sm4shAcmdFile af;
        bool have = gb && sm4sh_acmd_open(gb, ng, &af);
        // (Timber's seed has no game scripts and no motion table: an article of no motions)
        if (!mb || ((!mt || nm < 4) && kMscArticles[i].art != S4ART_SEED)) {
            free(mb), free(mt), free(gb);
            continue;
        }
        if (!mt) nm = 0;
        Sm4shWeaponDef *d = &c->weapons[c->nweapons++];
        snprintf(d->name, sizeof d->name, "%s", wn);
        d->kind = kMscArticles[i].kind;
        d->article = kMscArticles[i].article;
        d->art = (u8)kMscArticles[i].art;
        d->pgroup = (s16)kMscArticles[i].pgroup;
        d->shoot_status = (s16)kMscArticles[i].shoot_status;
        d->hit_status = (s16)kMscArticles[i].hit_status;
        d->hold_joint = (s16)(owner_sk && kMscArticles[i].hold_joint ? sm4sh_skeleton_find(owner_sk, kMscArticles[i].hold_joint) : -1);
        d->hold_dx = kMscArticles[i].hold_dx;
        d->hold_dy = kMscArticles[i].hold_dy;
        d->hold_dz = kMscArticles[i].hold_dz;
        d->shoot_dx = kMscArticles[i].shoot_dx;
        d->shoot_dy = kMscArticles[i].shoot_dy;
        d->shoot_vx = kMscArticles[i].shoot_vx;
        d->shoot_vy = kMscArticles[i].shoot_vy;
        d->ground_dy = kMscArticles[i].ground_dy;
        d->side_r = kMscArticles[i].side_r;
        d->side_dy = kMscArticles[i].side_dy;
        d->count_int = kMscArticles[i].count_int;
        d->drop_status = (s16)kMscArticles[i].drop_status;
        d->drop_status2 = (s16)kMscArticles[i].drop_status2;
        d->drop_dx = kMscArticles[i].drop_dx;
        d->drop_dy = kMscArticles[i].drop_dy;
        d->drop_vx = kMscArticles[i].drop_vx;
        d->drop_dmg_mul = kMscArticles[i].drop_dmg_mul;
        d->straight_col = (s16)kMscArticles[i].straight_col;
        d->spawn_x = kMscArticles[i].spawn_x;
        d->spawn_y = kMscArticles[i].spawn_y;
        d->spawn_z = kMscArticles[i].spawn_z;
        d->air_spawn_x = kMscArticles[i].air_spawn_x;
        d->air_spawn_y = kMscArticles[i].air_spawn_y;
        d->pcol = (s16)kMscArticles[i].pcol;
        d->first_status = (s16)kMscArticles[i].first_status;
        d->pierce = (u8)kMscArticles[i].pierce;
        d->life_col = (s8)kMscArticles[i].life_col;
        d->shot_speed = kMscArticles[i].shot_speed;
        d->shot_angle = kMscArticles[i].shot_angle;
        d->mirror_flag = kMscArticles[i].mirror_flag;
        d->back_float = kMscArticles[i].back_float;
        d->stand = kMscArticles[i].stand;
        d->shoot_float = kMscArticles[i].shoot_float;
        d->init_iflags = kMscArticles[i].init_iflags;
        snprintf(d->anim_prefix, sizeof d->anim_prefix, "%s", kMscArticles[i].anim_prefix ? kMscArticles[i].anim_prefix : "");
        d->msc_bytes = mb;
        d->msc_size = nb;
        weapon_msc(d);
        d->nmotions = nm / 4;
        d->motion_hash = calloc(d->nmotions, sizeof(u32));
        d->game = calloc(d->nmotions, sizeof(ScriptId));
        for (u32 k = 0; k < d->nmotions; k++) {
            d->motion_hash[k] = be_u32(mt + 4 * k);
            const Script *sc = have ? sm4sh_script_translate(&af, NULL, d->motion_hash[k], "weapon", NULL) : NULL;
            if (sc) d->game[k] = match_assets_add_script(a, sc);
        }
        if (kMscArticles[i].model) {   // boxes on its own joints: its skeleton, joint table and animations
            u32 nv = 0, nj = 0, np = 0;
            snprintf(path, sizeof path, "fighter/%s/model/%s/c00/model.vbn", c->base.name, wn);
            u8 *vb = sm4sh_fs_read(fs, path, &nv);
            snprintf(path, sizeof path, "fighter/%s/model/%s/c00/model.jtb", c->base.name, wn);
            u8 *jb = sm4sh_fs_read(fs, path, &nj);
            snprintf(path, sizeof path, "fighter/%s/motion/%s/main.pac", c->base.name, wn);
            u8 *pb = sm4sh_fs_read(fs, path, &np);
            Sm4shSkeleton sk;
            Sm4shPack pk;
            bool have_pk = pb && sm4sh_pack_parse(pb, np, &pk);
            if (vb && sm4sh_skeleton_load(vb, nv, &sk)) {
                article_model(a, d, jb, nj, &sk, have_pk ? &pk : NULL);
                sm4sh_skeleton_free(&sk);
            }
            if (have_pk) sm4sh_pack_free(&pk);
            free(vb), free(jb), free(pb);
        }
        free(mt), free(gb);
    }
}

// Villager's Balloon Trip balloons (article 6, kind 138, two of them; parameters vl group 20) and helmet (article 12, kind 145): articles the game's
// code holds on his joints, their MSC not run (sm4sh_art_dhj.c, claim sm4sh.murabito.balloon-ride). The balloons' motion table is read for their
// motion's hash (its sound script and its inflation's animation); the helmet has no scripts.
static const struct { const char *fighter, *weapon; s32 article, kind, pgroup; u8 art; const char *joint; } kRideArticles[] = {
    { "murabito", "balloon", 6, 138, 20, S4ART_BALLOON, "ThrowN" },
    { "murabito", "helmet", 12, 145, -1, S4ART_HELMET, "HeadN" },
    // (Mr. Game & Watch's Fire: the Rescue (article 1, kind 230) stands where the up special began, the Parachute (article 2, kind 231) on him and,
    // open, on his TopHaveN; claim sm4sh.gamewatch.parachute-article)
    { "gamewatch", "rescue", 1, 230, -1, S4ART_GWRESCUE, "TransN" },
    { "gamewatch", "parachute", 2, 231, -1, S4ART_GWCHUTE, "TopHaveN" },
};

static void ride_articles(Sm4shChar *c, Sm4shFs *fs, const Sm4shSkeleton *owner_sk)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kRideArticles); i++) {
        if (strcmp(kRideArticles[i].fighter, c->base.name)) continue;
        if (!c->weapons) c->weapons = calloc(SM4SH_WEAPON_DEFS, sizeof *c->weapons);
        if (c->nweapons >= SM4SH_WEAPON_DEFS) break;
        Sm4shWeaponDef *d = &c->weapons[c->nweapons++];
        snprintf(d->name, sizeof d->name, "%s", kRideArticles[i].weapon);
        d->kind = kRideArticles[i].kind;
        d->article = kRideArticles[i].article;
        d->art = kRideArticles[i].art;
        d->pgroup = (s16)kRideArticles[i].pgroup;
        d->hold_joint = (s16)(owner_sk ? sm4sh_skeleton_find(owner_sk, kRideArticles[i].joint) : -1);
        d->shoot_status = d->hit_status = d->drop_status = d->drop_status2 = d->straight_col = -1;
        d->life_col = -1;
        d->drop_dmg_mul = 1.0F;
        char path[256];
        u32 nm = 0;
        snprintf(path, sizeof path, "fighter/%s/script/animcmd/weapon/%s/motion.mtable", c->base.name, d->name);
        u8 *mt = sm4sh_fs_read(fs, path, &nm);
        d->nmotions = mt ? nm / 4 : 0;
        d->motion_hash = calloc(d->nmotions ? d->nmotions : 1, sizeof(u32));
        d->game = calloc(d->nmotions ? d->nmotions : 1, sizeof(ScriptId));
        for (u32 k = 0; k < d->nmotions; k++) d->motion_hash[k] = be_u32(mt + 4 * k);
        free(mt);
    }
}

// Mega Man's Metal Blade (claims sm4sh.rockman.blade-*): an item of the item module (item/etc/metalblade, the probe's item kind 112), not
// a weapon of his. His SpecialN's GENERATE_ARTICLE_ENABLE(15) puts it in his hand and SHOOT_EXIST_ARTICLE(15) throws it; it has no MSC
// (the item's logic is the game's code, sm4sh_weapon.c blade_*), only the item's motion table and scripts under animcmd/item/metalblade/
// (motion.bin: a count, then the motions' hashes). Its flight's numbers are his vl group 20 and its box his group 22 (the custom row).
// Link's bomb (claims sm4sh.link.bomb-*): an item of the item module (item/etc/linkbomb, the probe's item kind 115) as the Metal Blade, its motions and
// scripts under animcmd/item/linkbomb/; his SpecialLw's MSC pulls it (ArticleModule 0x2728 (7)), his item throw's THROW_ITEM_OFFSET throws it. Its
// whole life is the game's code (sm4sh_art_link.c bomb_*).
// Toon Link's is the same item (item/etc/toonlinkbomb, kind 119, the same motions), pulled by the same MSC (S4P-G1).
static void linkbomb_item(MatchAssets *a, Sm4shChar *c, Sm4shFs *fs, const Sm4shSkeleton *owner_sk)
{
    const bool toon = !strcmp(c->base.name, "toonlink");
    if (strcmp(c->base.name, "link") && !toon) return;
    const char *folder = toon ? "toonlinkbomb" : "linkbomb";
    if (!c->weapons) c->weapons = calloc(SM4SH_WEAPON_DEFS, sizeof *c->weapons);
    if (c->nweapons >= SM4SH_WEAPON_DEFS) return;
    u32 nm = 0;
    char mpath[96];
    snprintf(mpath, sizeof mpath, "animcmd/item/%s/motion.bin", folder);
    u8 *mt = sm4sh_fs_read(fs, mpath, &nm);
    u32 cnt = mt && nm >= 4 ? be_u32(mt) : 0;
    if (!cnt || nm < 4 + 4 * cnt) {
        free(mt);
        return;
    }
    Sm4shWeaponDef *d = &c->weapons[c->nweapons++];
    snprintf(d->name, sizeof d->name, "%s", folder);
    d->kind = toon ? 119 : 115;
    d->article = toon ? 9 : 7;   // (his MSC's 0x2728 (9): sp_toonlink_lw_pull 316)
    d->art = S4ART_LBOMB;
    d->hold_joint = (s16)(owner_sk ? sm4sh_skeleton_find(owner_sk, "RHaveN") : -1);
    d->drop_status = d->drop_status2 = -1;
    d->straight_col = -1;
    d->life_col = -1;
    d->shoot_status = d->hit_status = -1;
    d->nmotions = cnt;
    d->motion_hash = calloc(cnt, sizeof(u32));
    d->game = calloc(cnt, sizeof(ScriptId));
    for (u32 k = 0; k < cnt; k++) d->motion_hash[k] = be_u32(mt + 4 + 4 * k);
    free(mt);
    static const char *const kCat[2] = { "game", "sound" };
    for (int ci = 0; ci < 2; ci++) {
        char path[96];
        snprintf(path, sizeof path, "animcmd/item/%s/%s.bin", folder, kCat[ci]);
        u32 ns = 0;
        u8 *sb = sm4sh_fs_read(fs, path, &ns);
        Sm4shAcmdFile af;
        if (sb && sm4sh_acmd_open(sb, ns, &af)) {
            ScriptId *dst = ci == 0 ? d->game : (d->sound = calloc(cnt, sizeof(ScriptId)));
            for (u32 k = 0; k < cnt; k++) {
                const Script *sc = sm4sh_script_translate(&af, NULL, d->motion_hash[k], ci == 0 ? "weapon" : "weapon-sound", NULL);
                if (sc) dst[k] = match_assets_add_script(a, sc);
            }
        }
        free(sb);
    }
}

// Sheik's Burst Grenade (claims sm4sh.sheik.grenade-*): an item of the item module (item/etc/explosionbomb, the probe's item kind 139) as Peach's
// turnip, its motions and scripts under animcmd/item/explosionbomb/; her side special's MSC makes it in her right hand (ArticleModule 0x2728 (5)),
// throws it (ItemModule 7) and pulls it (0x271A (5)). Its life is sm4sh_art_sheik.c.
static void sgrenade_item(MatchAssets *a, Sm4shChar *c, Sm4shFs *fs, const Sm4shSkeleton *owner_sk)
{
    if (strcmp(c->base.name, "sheik")) return;
    if (!c->weapons) c->weapons = calloc(SM4SH_WEAPON_DEFS, sizeof *c->weapons);
    if (c->nweapons >= SM4SH_WEAPON_DEFS) return;
    u32 nm = 0;
    u8 *mt = sm4sh_fs_read(fs, "animcmd/item/explosionbomb/motion.bin", &nm);
    u32 cnt = mt && nm >= 4 ? be_u32(mt) : 0;
    if (!cnt || nm < 4 + 4 * cnt) {
        free(mt);
        return;
    }
    Sm4shWeaponDef *d = &c->weapons[c->nweapons++];
    snprintf(d->name, sizeof d->name, "explosionbomb");
    d->kind = 139;
    d->article = 5;
    d->art = S4ART_SGRENADE;
    d->hold_joint = (s16)(owner_sk ? sm4sh_skeleton_find(owner_sk, "RHaveN") : -1);
    d->drop_status = d->drop_status2 = -1;
    d->straight_col = -1;
    d->life_col = -1;
    d->shoot_status = d->hit_status = -1;
    d->nmotions = cnt;
    d->motion_hash = calloc(cnt, sizeof(u32));
    d->game = calloc(cnt, sizeof(ScriptId));
    for (u32 k = 0; k < cnt; k++) d->motion_hash[k] = be_u32(mt + 4 + 4 * k);
    free(mt);
    static const char *const kCat[2] = { "game", "sound" };
    for (int ci = 0; ci < 2; ci++) {
        char path[96];
        snprintf(path, sizeof path, "animcmd/item/explosionbomb/%s.bin", kCat[ci]);
        u32 ns = 0;
        u8 *sb = sm4sh_fs_read(fs, path, &ns);
        Sm4shAcmdFile af;
        if (sb && sm4sh_acmd_open(sb, ns, &af)) {
            ScriptId *dst = ci == 0 ? d->game : (d->sound = calloc(cnt, sizeof(ScriptId)));
            for (u32 k = 0; k < cnt; k++) {
                const Script *sc = sm4sh_script_translate(&af, NULL, d->motion_hash[k], ci == 0 ? "weapon" : "weapon-sound", NULL);
                if (sc) dst[k] = match_assets_add_script(a, sc);
            }
        }
        free(sb);
    }
}

// Peach's turnip (claims sm4sh.peach.turnip-*): an item of the item module (item/etc/peachdaikon, the probe's item kind 116) as Link's bomb, its motions and
// scripts under animcmd/item/peachdaikon/; her SpecialLw's GENERATE_ARTICLE(2) pulls it into her right hand, her item throw's THROW_ITEM_OFFSET throws it.
// Its param.bin is 18 floats: eight faces' (power, weight) pairs, then a pair the code reads elsewhere (4, 180). Its life is sm4sh_art_peach.c.
static void turnip_item(MatchAssets *a, Sm4shChar *c, Sm4shFs *fs, const Sm4shSkeleton *owner_sk)
{
    if (strcmp(c->base.name, "peach")) return;
    if (!c->weapons) c->weapons = calloc(SM4SH_WEAPON_DEFS, sizeof *c->weapons);
    if (c->nweapons >= SM4SH_WEAPON_DEFS) return;
    u32 nm = 0;
    u8 *mt = sm4sh_fs_read(fs, "animcmd/item/peachdaikon/motion.bin", &nm);
    u32 cnt = mt && nm >= 4 ? be_u32(mt) : 0;
    if (!cnt || nm < 4 + 4 * cnt) {
        free(mt);
        return;
    }
    Sm4shWeaponDef *d = &c->weapons[c->nweapons++];
    snprintf(d->name, sizeof d->name, "peachdaikon");
    d->kind = 116;
    d->article = 2;
    d->art = S4ART_TURNIP;
    d->hold_joint = (s16)(owner_sk ? sm4sh_skeleton_find(owner_sk, "RHaveN") : -1);
    d->drop_status = d->drop_status2 = -1;
    d->straight_col = -1;
    d->life_col = -1;
    d->shoot_status = d->hit_status = -1;
    d->nmotions = cnt;
    d->motion_hash = calloc(cnt, sizeof(u32));
    d->game = calloc(cnt, sizeof(ScriptId));
    for (u32 k = 0; k < cnt; k++) d->motion_hash[k] = be_u32(mt + 4 + 4 * k);
    free(mt);
    static const char *const kCat[2] = { "game", "sound" };
    for (int ci = 0; ci < 2; ci++) {
        char path[96];
        snprintf(path, sizeof path, "animcmd/item/peachdaikon/%s.bin", kCat[ci]);
        u32 ns = 0;
        u8 *sb = sm4sh_fs_read(fs, path, &ns);
        Sm4shAcmdFile af;
        if (sb && sm4sh_acmd_open(sb, ns, &af)) {
            ScriptId *dst = ci == 0 ? d->game : (d->sound = calloc(cnt, sizeof(ScriptId)));
            for (u32 k = 0; k < cnt; k++) {
                const Script *sc = sm4sh_script_translate(&af, NULL, d->motion_hash[k], ci == 0 ? "weapon" : "weapon-sound", NULL);
                if (sc) dst[k] = match_assets_add_script(a, sc);
            }
        }
        free(sb);
    }
    // the faces: big-endian floats, (power, weight) pairs: 2 / 35, 2 / 6, 2 / 5, 2 / 3, 2 / 3, 6 / 4, 12 / 1, 30 / 1 (58 in all), then 4 / 180
    u32 np = 0;
    u8 *pb = sm4sh_fs_read(fs, "animcmd/item/peachdaikon/param.bin", &np);
    f32 v[16];
    u32 nv = 0;
    for (u32 o = 0; pb && o + 4 <= np && nv < 16; o += 4) {
        u32 bits = be_u32(pb + o);
        memcpy(&v[nv++], &bits, sizeof bits);
    }
    free(pb);
    for (u32 k = 0; k + 1 < nv && d->nfaces < 8; k += 2) {
        d->face_power[d->nfaces] = v[k];
        d->face_weight[d->nfaces] = v[k + 1];
        d->nfaces++;
    }
}

static void blade_item(MatchAssets *a, Sm4shChar *c, Sm4shFs *fs, const Sm4shSkeleton *owner_sk)
{
    if (strcmp(c->base.name, "rockman")) return;
    if (!c->weapons) c->weapons = calloc(SM4SH_WEAPON_DEFS, sizeof *c->weapons);
    if (c->nweapons >= SM4SH_WEAPON_DEFS) return;
    u32 nm = 0;
    u8 *mt = sm4sh_fs_read(fs, "animcmd/item/metalblade/motion.bin", &nm);
    u32 cnt = mt && nm >= 4 ? be_u32(mt) : 0;
    if (!cnt || nm < 4 + 4 * cnt) {
        free(mt);
        return;
    }
    Sm4shWeaponDef *d = &c->weapons[c->nweapons++];
    snprintf(d->name, sizeof d->name, "metalblade");
    d->kind = 112;
    d->article = 15;
    d->art = S4ART_BLADE;
    d->pgroup = 20;
    d->hold_joint = (s16)(owner_sk ? sm4sh_skeleton_find(owner_sk, "LHaveN") : -1);
    d->hold_dz = 2.4491F;   // (held 2.4491 along LHaveN's z: the nine held records of sp_rockman_n_fwd 386 .. 394 to 1e-5; claim sm4sh.rockman.blade-hold)
    d->drop_status = d->drop_status2 = -1;
    d->straight_col = -1;
    d->life_col = -1;
    d->shoot_status = d->hit_status = -1;
    d->nmotions = cnt;
    d->motion_hash = calloc(cnt, sizeof(u32));
    d->game = calloc(cnt, sizeof(ScriptId));   // (its box is the owner's group 22, not the item's game script: none is run)
    for (u32 k = 0; k < cnt; k++) d->motion_hash[k] = be_u32(mt + 4 + 4 * k);
    free(mt);
    u32 ns = 0;
    u8 *sb = sm4sh_fs_read(fs, "animcmd/item/metalblade/sound.bin", &ns);
    Sm4shAcmdFile af;
    if (sb && sm4sh_acmd_open(sb, ns, &af)) {
        d->sound = calloc(cnt, sizeof(ScriptId));
        for (u32 k = 0; k < cnt; k++) {
            const Script *sc = sm4sh_script_translate(&af, NULL, d->motion_hash[k], "weapon-sound", NULL);
            if (sc) d->sound[k] = match_assets_add_script(a, sc);
        }
    }
    free(sb);
}

// Robin's spent tome and Levin Sword thrown away (sm4sh_art_robin.c): items of the item module, kinds 127 (item/book) and 128 (item/thundersword); no
// box and no script run (claim sm4sh.reflet.discard-item)
static void reflet_discards(Sm4shChar *c)
{
    if (strcmp(c->base.name, "reflet")) return;
    if (!c->weapons) c->weapons = calloc(SM4SH_WEAPON_DEFS, sizeof *c->weapons);
    static const struct { const char *name; s32 kind; } kD[] = { { "book", 127 }, { "thundersword", 128 } };
    for (u32 i = 0; i < 2 && c->nweapons < SM4SH_WEAPON_DEFS; i++) {
        Sm4shWeaponDef *d = &c->weapons[c->nweapons++];
        snprintf(d->name, sizeof d->name, "%s", kD[i].name);
        d->kind = kD[i].kind;
        d->article = 30 + (s32)i;   // (no script generates it: his throw-away status does)
        d->art = S4ART_DISCARD;
        d->hold_joint = -1;
        d->drop_status = d->drop_status2 = -1;
        d->straight_col = -1;
        d->life_col = -1;
        d->shoot_status = d->hit_status = -1;
    }
}

// R.O.B.'s Gyro fired (sm4sh_art_gyro.c): an item of the item module, kind 117 (item/etc/robotgyro); its boxes are its own code's (claim
// sm4sh.robot.gyro-shot)
static void robot_gyro(Sm4shChar *c)
{
    if (strcmp(c->base.name, "robot")) return;
    if (!c->weapons) c->weapons = calloc(SM4SH_WEAPON_DEFS, sizeof *c->weapons);
    if (c->nweapons >= SM4SH_WEAPON_DEFS) return;
    Sm4shWeaponDef *d = &c->weapons[c->nweapons++];
    snprintf(d->name, sizeof d->name, "robotgyro");
    d->kind = 117;
    d->article = 30;   // (no script generates it: his fire's code does)
    d->art = S4ART_GYRO;
    d->hold_joint = -1;
    d->drop_status = d->drop_status2 = -1;
    d->straight_col = -1;
    d->life_col = -1;
    d->shoot_status = d->hit_status = -1;
}

// Kirby's copy hat (sm4sh_art_inhale.c): the hat article (fighter/kirby/script/msc/hat, kind 12), no motion table and no script run; the Drink's
// star makes it (claim sm4sh.inhale.star-article)
static void kirby_hat(Sm4shChar *c, const Sm4shSkeleton *owner_sk)
{
    if (strcmp(c->base.name, "kirby")) return;
    if (!c->weapons) c->weapons = calloc(SM4SH_WEAPON_DEFS, sizeof *c->weapons);
    if (c->nweapons >= SM4SH_WEAPON_DEFS) return;
    Sm4shWeaponDef *d = &c->weapons[c->nweapons++];
    snprintf(d->name, sizeof d->name, "hat");
    d->kind = 12;
    d->article = 24;   // (no script generates it)
    d->art = S4ART_HAT;
    d->hold_joint = (s16)(owner_sk ? sm4sh_skeleton_find(owner_sk, "BodyBN") : -1);   // (it stands on his BodyBN)
    d->drop_status = d->drop_status2 = -1;
    d->straight_col = -1;
    d->life_col = -1;
    d->shoot_status = d->hit_status = -1;
}

static void copy_game_scripts(MatchAssets *a, Sm4shChar *c, Sm4shFs *fs, const Sm4shFighter *f)
{
    for (u32 p = 0; p < f->ncopy; p++) {
        char path[160];
        snprintf(path, sizeof path, "fighter/%s/script/animcmd/body/game.bin", f->copy[p].kind);
        u32 n = 0;
        u8 *gb = sm4sh_fs_read(fs, path, &n);
        Sm4shAcmdFile af;
        if (!gb || !sm4sh_acmd_open(gb, n, &af)) { free(gb); continue; }
        const size_t pl = strlen(f->copy[p].kind);
        for (u32 i = 0; i < f->motions.n && i < c->nmotions; i++) {
            const Sm4shMotion *sm = &f->motions.m[i];
            if (sm->pack != p + 1 || c->motions[i].game || strlen(sm->name) <= pl) continue;
            const Script *sc = sm4sh_script_translate(&af, f->have_common[SM4SH_ACMD_GAME] ? &f->common[SM4SH_ACMD_GAME] : NULL,
                                                      sm4sh_crc32_lower(sm->name + pl), sm->name, NULL);
            if (sc) c->motions[i].game = match_assets_add_script(a, sc);
        }
        free(gb);
    }
}

// Kirby's copies read the copied fighter's own neutral special parameters: his copy of Villager's Pocket reads status int 0x15000003 as 17,
// Villager's vl group 12 row 0 column 3, where his own group 12 holds 1 (sp_kirby_copy_murabito_b3 537 `16: 6 15000003 -> 11`; Villager's
// own sp_murabito_n_laser_385 reads the same 17). Each copied fighter's group (its param group, the first of its four specials) is appended
// past Kirby's own and c->copy_vl names it by kind (claim sm4sh.kirby.copy-params).
static void copy_params(Sm4shChar *c, Sm4shFs *fs, const Sm4shFighter *f)
{
    for (u32 p = 0; p < f->ncopy; p++) {
        const s32 kind = sm4sh_kind_by_name(f->kinds, f->copy[p].kind);
        if (kind <= 0 || kind >= SM4SH_COPY_KINDS || c->nvl >= 127) continue;
        s32 pg = 12;   // (the approximate fighters' first special group, as load_msc)
        for (u32 i = 0; i < SM_ARRAY_COUNT(kMscFighters); i++)
            if (!strcmp(kMscFighters[i].fighter, f->copy[p].kind)) pg = kMscFighters[i].param_group;
        char path[160];
        snprintf(path, sizeof path, "param/fighter/fighter_param_vl_%s.bin", f->copy[p].kind);
        u32 n = 0;
        u8 *b = sm4sh_fs_read(fs, path, &n);
        Sm4shParams vl;
        if (!b || !sm4sh_params_parse(b, n, &vl)) { free(b); continue; }
        if (pg > 0 && (u32)pg < vl.ngroups && vl.g[pg].nvalues) {
            const Sm4shParamGroup *src = &vl.g[pg];
            Sm4shVlGroup *grown = realloc(c->vl, (c->nvl + 1) * sizeof *c->vl);
            if (grown) {
                c->vl = grown;
                Sm4shVlGroup *vg = &c->vl[c->nvl];
                vg->count = src->count ? src->count : 1;
                vg->per = src->per_entry;
                vg->v = calloc(src->nvalues, sizeof *vg->v);
                vg->isint = calloc(src->nvalues, 1);
                for (u32 k = 0; k < src->nvalues; k++) {
                    vg->v[k] = (f32)sm4sh_param_num(&src->v[k]);
                    vg->isint[k] = src->v[k].type != SM4SH_P_F32;
                }
                c->copy_vl[kind] = (u8)c->nvl++;
            }
        }
        sm4sh_params_free(&vl);
        free(b);
    }
}

static s32 add_char(MatchAssets *a, Sm4shFs *fs, const char *name, char *err, size_t errlen)
{
    Sm4shFighter f;
    if (!sm4sh_fighter_load(fs, name, &f)) {
        fprintf(stderr, "sm4sh: %s: %s\n", name, f.err);
        snprintf(err, errlen, "%s", f.err);
        sm4sh_fighter_free(&f);
        return -1;
    }
    Sm4shChar *c = calloc(1, sizeof *c);
    c->base.name = f.name;   // static string of the build's kind table
    c->base.kind = f.kind;
    c->base.game = SM_GAME_SM4SH;
    // "<fighter>/<part>": a companion's character (Luma), its kind past the table (sm4sh_fighters.h)
    bool part = strchr(name, '/') != NULL;
    if (part && !strcmp(name, "rosetta/tico")) c->base.name = "rosetta/tico", c->base.kind = SM4SH_KIND_TICO;
    c->tune_owner = sm4sh_tune_owner_for(c->base.name, c->base.kind);
    sm4sh_tune_register();   // (lab-mode commits to the parameters; idempotent)
    const Sm4shParamGroup *g = &f.fp.g[0];
    c->nfp = g->per_entry;
    c->fp = param_floats(&g->v[(u32)f.kind * g->per_entry], g->per_entry);
    // Dr. Mario moves slower than his fighter_param entry says (the entry equals Mario's in these fields): his dash and run read 1.3312 (Mario's 1.6 x 0.832), his hops
    // are lower and his air friction 0.012 in the recordings of S4-26 (sp_mariod_*, sp_mariod_jump_full: the apex heights follow from the launch speeds, v0 = sqrt(2 g h) -
    // g / 2 on the first tick). Measured, not read: where the game takes them from is open (claim sm4sh.mariod.movement-params).
    if (!strcmp(f.name, "mariod") && c->nfp > SM4SH_FP_AIR_FRICTION) {
        c->fp[SM4SH_FP_DASH_INITIAL] = 1.3312F;
        c->fp[SM4SH_FP_RUN_MAX] = 1.3312F;
        c->fp[SM4SH_FP_HOP_HEIGHT] = 13.7437F;
        c->fp[SM4SH_FP_JUMP_HEIGHT] = 28.5242F;
        c->fp[SM4SH_FP_AIRJUMP_HEIGHT] = 28.5242F;   // (= the full hop's, as Mario's two equal)
        c->fp[SM4SH_FP_AIR_FRICTION] = 0.012F;
        // the air drift the Cape's stop energy starts from is the sum of the two air accelerations: 0.06464 for Dr. Mario against Mario's 0.08 (sp_mariod_s_air 404); the split is unmeasured, both scaled
        c->fp[SM4SH_FP_AIR_ACCEL_ADD] *= 0.8080F;
        c->fp[SM4SH_FP_AIR_ACCEL_MUL] *= 0.8080F;
    }
    u32 n;
    u8 *b = sm4sh_fs_read(fs, "param/fighter/fighter_param_common.bin", &n);
    Sm4shParams cp;
    if (b && sm4sh_params_parse(b, n, &cp) && cp.ngroups) {
        c->ncp = cp.g[0].nvalues;
        c->cp = param_floats(cp.g[0].v, c->ncp);
        sm4sh_params_free(&cp);
    }
    free(b);
    c->trans = f.have_skel ? (s16)f.skel.trans_n : -1;
    c->neck = f.have_skel ? (s16)f.skel.neck : -1;
    c->spin_joint = f.have_skel && !strcmp(f.name, "robot") ? (s16)sm4sh_skeleton_find(&f.skel, "Waist6N") : -1;
    // Joint numbers (claim sm4sh.data.joint-numbers): model.jtb, big-endian u16 standard count n, u16
    // own count m, then n + m u16 VBN indices: joint k (1..n) is entry k - 1, joint 1000 + k is entry
    // n + k (Fox's 1001, a tail hurtbox, is TailNb). Without the file, the standard joints by name.
    for (int k = 0; k < SM4SH_JOINT_STD; k++) c->joint_std[k] = -1;
    if (f.jtb_bytes && f.jtb_size >= 4) {
        u32 ns = be_u16(f.jtb_bytes), ne = be_u16(f.jtb_bytes + 2);
        for (u32 k = 0; k < ns && 4 + 2 * k + 2 <= f.jtb_size; k++)
            if (k + 1 < SM4SH_JOINT_STD) c->joint_std[k + 1] = (s16)be_u16(f.jtb_bytes + 4 + 2 * k);
        for (u32 k = 0; k < ne && k < SM4SH_JOINT_EXTRA && 4 + 2 * (ns + k) + 2 <= f.jtb_size; k++)
            c->joint_extra[c->njoint_extra++] = (s16)be_u16(f.jtb_bytes + 4 + 2 * (ns + k));
    } else {
        for (int k = 0; k < SM4SH_JOINT_STD; k++) {
            const char *jn = sm4sh_joint_name(k);
            c->joint_std[k] = jn && f.have_skel ? (s16)sm4sh_skeleton_find(&f.skel, jn) : -1;
        }
    }
    // The jostle box's nodes: fighter_param_vl group 3, rows {bone number, offset x, y, z} (Mario:
    // head +1.8, right and left shoulder, right and left knee, hip: Ultimate's jostle_map_coll_data
    // in the same order, with the same head offsets; claim sm4sh.jostle.box). The bone numbers are
    // joint numbers (model.jtb), not VBN indices.
    if (!part && f.have_vl && f.vl.ngroups > 3 && f.vl.g[3].per_entry == 4 && f.have_skel) {
        const Sm4shParamGroup *jg = &f.vl.g[3];
        for (s32 r = 0; r < jg->count && c->njostle < SM_ARRAY_COUNT(c->jostle_node); r++) {
            s32 num = (s32)sm4sh_param_num(&jg->v[r * 4]);
            if (num < 0) break;
            c->jostle_node[c->njostle] = sm4sh_joint_bone(c, num);
            for (int k = 0; k < 3; k++) c->jostle_off[c->njostle][k] = (f32)sm4sh_param_num(&jg->v[r * 4 + 1 + k]);
            c->njostle++;
        }
    }
    // The ledge catch box: fighter_param_vl group 6, rows {x, y, width, height} (Mario 0, 7.5, 16, 13.5; the
    // Cemu probe's catches bracket x in [0, 16] and the ledge's height above the feet in [7.5, 21]; Fox's
    // 0, 12, 15, 13 likewise; claim sm4sh.cliff.catch-box). Row 0 is the one the air statuses use; row 1's width
    // (Mario's and Pit's 9.6, Fox's 9) is how far behind a ledge is caught (claim sm4sh.cliff.catch-back).
    if (f.have_vl && f.vl.ngroups > 6 && f.vl.g[6].per_entry == 4 && f.vl.g[6].count > 0)
        for (int k = 0; k < 4 * (f.vl.g[6].count > 1 ? 2 : 1); k++) c->cliff_box[k] = (f32)sm4sh_param_num(&f.vl.g[6].v[k]);
    // The idle motions' table: fighter_param_vl group 1, rows {motion kind, weight} ending at -1 (claim sm4sh.rng.wait-motion)
    if (!part && f.have_vl && f.vl.ngroups > 1 && f.vl.g[1].per_entry == 2)
        for (s32 r = 0; r < f.vl.g[1].count && c->nwait < SM_ARRAY_COUNT(c->wait_kind); r++) {
            const s32 kind = (s32)sm4sh_param_num(&f.vl.g[1].v[r * 2]), weight = (s32)sm4sh_param_num(&f.vl.g[1].v[r * 2 + 1]);
            if (kind < 0) break;
            if (weight <= 0 || weight > 255 || kind > 127) continue;
            c->wait_kind[c->nwait] = (s8)kind, c->wait_weight[c->nwait] = (u8)weight, c->nwait++;
        }
    c->throw_node = f.have_skel ? (s16)sm4sh_skeleton_find(&f.skel, "ThrowN") : -1;
    load_leg_ik(c, &f);
    // (the cargo carry's, by file name: Donkey Kong's ThrownFF .. ThrownFLw and ThrownZitabata; the motion table names
    // the held fighter's kinds only by hash, claim sm4sh.donkey.cargo-anims)
    static const char *const kCargoThrown[SM4SH_THROWN_N - 4] = { "ThrownFF", "ThrownFB", "ThrownFHi", "ThrownFLw", "ThrownZitabata" };
    for (u32 k = 0; k < SM4SH_THROWN_N && !part; k++) {
        u32 kind = S4M_THROWN_F + k;
        const Sm4shPackEntry *pe = k >= 4 ? sm4sh_pack_find_anim(&f.pac, kCargoThrown[k - 4]) : kind < f.motions.n ? f.motions.m[kind].omo : NULL;
        if (!pe) continue;
        c->thrown_omo[k] = malloc(pe->size);
        memcpy(c->thrown_omo[k], pe->data, pe->size);
        c->thrown_size[k] = pe->size;
    }
    // (the specials' capture motions the grabber animates on the fighter it holds: its own *Capture animations, sm4sh_inhale.c)
    for (u32 k = 0; k < SM4SH_CAPT_N && !part; k++) {
        const char *who, *anim;
        if (!sm4sh_capt_anim(k, &who, &anim) || strcmp(who, c->base.name)) continue;
        const Sm4shPackEntry *pe = sm4sh_pack_find_anim(&f.pac, anim);
        if (!pe) continue;
        c->thrown_omo[SM4SH_THROWN_N + k] = malloc(pe->size);
        memcpy(c->thrown_omo[SM4SH_THROWN_N + k], pe->data, pe->size);
        c->thrown_size[SM4SH_THROWN_N + k] = pe->size;
    }
    // Stance mirroring (claim sm4sh.anim.flip): fighter_param field 289 on 1.1.7 (v16's 296).
    u32 flip_field = c->nfp == 360 ? SM4SH_FP_FLIP_V16 : SM4SH_FP_FLIP;
    c->flip = c->nfp > flip_field && c->fp[flip_field] != 0.0F;
    // Hurtboxes: fighter_param_vl group 4, rows of 12 (claim sm4sh.hit.hurtbox-data). A part's: one capsule
    // on its hip, Ultimate's hit_data_tico (its own data unread: claim sm4sh.tico.hurtbox)
    if (part && f.have_skel) {
        Sm4shHurtDef *d = &c->hurt[c->nhurt++];
        d->a = v3(0.0F, 0.0F, 0.0F);
        d->b = v3(1.8F, 0.0F, 0.0F);
        d->radius = 3.0F;
        d->joint = -1;
        d->kind = 0;
        d->height = 1;
        d->bone = (s16)sm4sh_skeleton_find(&f.skel, "HipN");
    }
    if (!part && f.have_vl && f.vl.ngroups > 4 && f.vl.g[4].per_entry == 12) {
        const Sm4shParamGroup *hg = &f.vl.g[4];
        for (s32 r = 0; r < hg->count && c->nhurt < SM_HURTBOXES; r++) {
            const Sm4shParamValue *v = &hg->v[r * 12];
            Sm4shHurtDef *d = &c->hurt[c->nhurt++];
            d->a = v3((f32)sm4sh_param_num(&v[0]), (f32)sm4sh_param_num(&v[1]), (f32)sm4sh_param_num(&v[2]));
            d->b = v3((f32)sm4sh_param_num(&v[3]), (f32)sm4sh_param_num(&v[4]), (f32)sm4sh_param_num(&v[5]));
            d->radius = (f32)sm4sh_param_num(&v[6]);
            d->joint = (s16)sm4sh_param_num(&v[7]);
            d->kind = (u8)sm4sh_param_num(&v[8]);
            d->height = (u8)sm4sh_param_num(&v[9]);
            d->bone = sm4sh_joint_bone(c, d->joint);
        }
    }
    if (f.have_skel) {
        u32 nb = f.skel.nbones;
        s16 *par = malloc(sizeof *par * nb);
        Vec3 *rt = malloc(sizeof *rt * nb), *rr = malloc(sizeof *rr * nb), *rs = malloc(sizeof *rs * nb);
        f32 (*rq)[4] = malloc(sizeof *rq * nb);
        memcpy(par, f.skel.parent, sizeof *par * nb);
        memcpy(rt, f.skel.rt, sizeof *rt * nb);
        memcpy(rr, f.skel.rr, sizeof *rr * nb);
        memcpy(rs, f.skel.rs, sizeof *rs * nb);
        memcpy(rq, f.skel.rq, sizeof *rq * nb);
        c->skel = (Skeleton){ .njoints = (u16)nb, .parent = par, .rest_translate = rt, .rest_rotate = rr,
                              .rest_scale = rs, .rest_quat = (const f32 (*)[4])rq };
    }
    c->nmotions = f.motions.n;
    c->motions = calloc(c->nmotions + 1, sizeof *c->motions);
    // The executable's motion table (sm4sh_exe.h): whether the motion energy applies each motion's TransN (claim
    // sm4sh.kinetic.motion-move-flag). Without it (no executable, a part's own motions) every motion's TransN applies.
    const u16 *exe_flags = part ? NULL : sm4sh_exe_motion_flags(sm4sh_loader_disc(), sm4sh_fs_patched(fs), f.kinds->n, f.kind, f.motions.n);
    for (u32 i = 0; i < f.motions.n; i++) {
        const Sm4shMotion *sm = &f.motions.m[i];
        Sm4shMotionDef *m = &c->motions[i];
        m->no_move = exe_flags && !(exe_flags[i] & SM4SH_EXE_MOTION_MOVE);
        m->loops = sm->have_vl ? sm->vl[0] == 0 : 0;
        // (a charge loop the vl flag calls a one-shot plays over and over: Zelda's SpecialLwLoop (vl flag 1) wraps from frame 15 to 0 while
        // she holds the button, sp_zelda_lw_max 414 / 415; claim sm4sh.motion.special-loop. Not every Special*Loop: Meta Knight's
        // SpecialHiLoop is Shuttle Loop's one pass, sp_metaknight_hi_air)
        static const struct { const char *fighter, *motion; } kLoopKinds[] = {
            { "zelda", "SpecialLwLoop" }, { "zelda", "SpecialAirLwLoop" },
            // Pac-Man's Bonus Fruit hold and the Power Pellet's wait wrap too (sp_pacman_n_tap 427; claim sm4sh.pacman.loop-motions)
            { "pacman", "SpecialNHold" }, { "pacman", "SpecialAirNHold" }, { "pacman", "SpecialSLoop" }, { "pacman", "SpecialAirSLoop" },
            // Wario's Chomp chews on a wrapping SpecialNBite (wario sp_n 457: 39.0001 -> 0.0001)
            { "wario", "SpecialNBite" }, { "wario", "SpecialAirNBite" },
            // the Mii Gunner's Charge Blast charges on a wrapping SpecialN1Hold (mii_g_n_full 381 .. 384: frame 9, 10 -> 0, 2; claim sm4sh.mii.charge-blast)
            { "miigunner", "SpecialN1Hold" },
            // the Mii Brawler's Flashing Mach Punch flurry wraps until its count (vl group 12 row 1 column 2, 7) is made (mii_b_n2 422 / 423:
            // frame 37 -> 1, the status out at 523; claim sm4sh.mii.mach-punch)
            { "miifighter", "SpecialN2Loop" }, { "miifighter", "SpecialAirN2Loop" },
            // Mr. Game & Watch's bucket held (0x159, B down) wraps its SpecialLw (vl flag 1) every 36 frames, and a let-go B ends it at the next wrap
            // (sp_gamewatch_lw_hold 536 .. 542: 30 -> 0; B up at 700, 0x15C at 722 on frame 36's wrap; claim sm4sh.gamewatch.own-end)
            { "gamewatch", "SpecialLw" }, { "gamewatch", "SpecialAirLw" },
            // and his Parachute's sway, SpecialHiOpen (121 frames), wraps 120 -> 0 through a long fall (sp_gamewatch_hi_high 604 / 605; the canopy
            // swings on with it)
            { "gamewatch", "SpecialHiOpen" },
        };
        for (u32 k = 0; k < SM_ARRAY_COUNT(kLoopKinds); k++)
            if (!strcmp(kLoopKinds[k].fighter, c->base.name) && !strcmp(kLoopKinds[k].motion, sm->name)) m->loops = 1;
        // The other way: motions the vl flag calls looping that the game's MotionModule holds on their end frame (no wrap; is_end answers 1
        // there and the status restarts or changes the motion): the idle motions Wait1 .. Wait5 (not WaitItem, which wraps), SquatWait1 and
        // DamageElec of every fighter, and a few specials. Each was read off the MotionModule frame (sys 0x13 1) the status main sees on the
        // tick its frame reaches the end, over the Cemu systraces: Fox's Wait1 reads 100.0 (its end) where his Run, Fall, CatchWait and Toon
        // Link's bow loop SpecialN read the wrapped frame; claim sm4sh.motion.hold-end. Falco's blaster loop is taken as Fox's (not recorded)
        static const struct { const char *fighter, *motion; } kHoldKinds[] = {
            { NULL, "Wait1" }, { NULL, "Wait2" }, { NULL, "Wait3" }, { NULL, "Wait4" }, { NULL, "Wait5" }, { NULL, "SquatWait1" }, { NULL, "DamageElec" },
            { "fox", "SpecialNLoop" }, { "fox", "SpecialAirNLoop" }, { "falco", "SpecialNLoop" }, { "falco", "SpecialAirNLoop" },
            { "kirby", "FoxSpecialNLoop" }, { "kirby", "FoxSpecialAirNLoop" }, { "kirby", "FalcoSpecialNLoop" }, { "kirby", "FalcoSpecialAirNLoop" },
            { "lucario", "SpecialHiMove" }, { "murabito", "SpecialAirHiFlap2" }, { "sonic", "SpecialSSpin" },
            { "captain", "SpecialHiCatch" },   // (Falcon Dive's catch: its throw at the end, frame 16: sp_captain_hi_dive 410)
            // (Donkey Kong's Hand Slap: not recorded; Ultimate's motion_list clears its loop bit as for every motion above, and the status
            // decides the next slap or the end at the motion's end: wrapped, it never ended, frontend_sm4sh_specials)
            { "donkey", "SpecialLwLoop" },
            // (Ness's PSI Magnet absorb: is_end answers 1 at frame 16 and its status goes back to the hold, sp_ness_lw_laser 345; wrapped, he stood
            // in the absorb for good, the 2026-12-28 playtest's "animation lingers after it ends". Lucas's own carries the one-shot flag)
            { "ness", "SpecialLwHit" },
        };
        for (u32 k = 0; k < SM_ARRAY_COUNT(kHoldKinds); k++)
            if ((!kHoldKinds[k].fighter || !strcmp(kHoldKinds[k].fighter, c->base.name)) && !strcmp(kHoldKinds[k].motion, sm->name)) m->loops = 0;
        // Rosalina's Luma has no loop flags of its own (the vl rows are her body's): its idle motions wrap, the rest play once. Without it
        // FollowWait1 stopped on its last frame (160) and the Luma stood frozen after its first three seconds, the playtest's "it doesn't
        // animate if you idle it"; claim sm4sh.tico.loops
        if (c->base.kind == SM4SH_KIND_TICO) {
            static const char *const kTicoLoops[] = { "FollowWait1", "FollowWalk", "FollowRun", "FollowFall", "FollowGuard", "FreeWait1", "FreeWalk",
                                                      "FreeFall", "SpecialNCharge" };
            for (u32 k = 0; k < SM_ARRAY_COUNT(kTicoLoops); k++)
                if (sm->hash == sm4sh_crc32_lower(kTicoLoops[k])) m->loops = 1;
        }
        m->blend = sm->vl[1];
        m->cancel_frame = sm->vl[2];
        m->xlu_start = sm->vl[3];
        m->xlu_end = sm->vl[4];
        m->hash = sm->hash;
        // (ShieldBreakFly, common kind 0xF0, has no animation found by name: the game reports end 36, mech_shield_break 753; claim sm4sh.guard.break)
        if (i == 0xF0) m->end_fixed = 36.0F;
        // (WallCling, common kind 0xEF, has no animation by name for Sheik: the game reports end 26 and its WallClingFall plays it to there,
        // mech_cling_sheik_down 476; claim sm4sh.wall.cling-end-frame. A fighter with its own animation keeps that one's, below)
        if (i == 0xEF && !sm->omo) m->end_fixed = 26.0F;
        // (the crumple's motion, common kind 0xE8, has no animation found by name for Fox: the game reports end 29, mech_crumple_ryu35 447;
        // claim sm4sh.damage.crumple)
        if (i == 0xE8 && !sm->omo) m->end_fixed = 29.0F;
        // (the item pickup's ItemLightGet (0x111, 0x112 walking) and the grab button's toss (0x11E) have no animation by name: the game reports
        // ends 6 and 23 (item_bat_fox 1150 -> 1157 in Wait, 1400 -> 1423; Robin's 0x11E the same, sp_reflet_lw_empty); claim sm4sh.item.pickup)
        if ((i == 0x111 || i == 0x112) && !sm->omo) m->end_fixed = 6.0F;
        if (i == 0x11E && !sm->omo) m->end_fixed = 23.0F;
        if (sm->hash && f.have_acmd[SM4SH_ACMD_GAME]) {
            // the assets take the script over (and copy its name)
            const Script *s = sm4sh_fighter_script(&f, SM4SH_ACMD_GAME, sm->hash, sm->name[0] ? sm->name : "?", NULL);
            if (s) m->game = match_assets_add_script(a, s);
        }
        if (sm->hash && f.have_acmd[SM4SH_ACMD_EXPRESSION]) {
            const Script *s = sm4sh_fighter_script(&f, SM4SH_ACMD_EXPRESSION, sm->hash, sm->name[0] ? sm->name : "?", NULL);
            if (s) m->expr = match_assets_add_script(a, s);
        }
        if (sm->hash && f.have_acmd[SM4SH_ACMD_SOUND]) {   // the sound script: a thread that only emits (sm4sh_sound.h)
            const Script *s = sm4sh_fighter_script(&f, SM4SH_ACMD_SOUND, sm->hash, sm->name[0] ? sm->name : "?", NULL);
            if (s) m->sound = match_assets_add_script(a, s);
        }
        const Clip *cl = sm->omo ? sm4sh_fighter_clip(&f, i, NULL) : NULL;
        if (!cl) continue;
        m->end = cl->length;
        m->clip = match_assets_add_clip(a, cl);
        if (c->trans >= 0) {
            static const u8 kCh[3] = { SM_CH_TRA_X, SM_CH_TRA_Y, SM_CH_TRA_Z };
            for (int k = 0; k < 3; k++) {
                const AnimTrack *t = anim_find_track(cl, (u16)c->trans, kCh[k]);
                m->trans_end[k] = t ? anim_track_eval(t, cl->length) - anim_track_eval(t, 0.0F) : 0.0F;
                if (t && t->nseg > 1) m->root_moves = 1;
            }
        }
    }
    // Kirby's copies have no game scripts of their own: the copy's status runs the copied fighter's game script for the motion of the same name
    // (its MSC passes that fighter's kind and motion kind with each change, sys 0x4B 0: `4b: 0 0 211 3` with MarioSpecialN; Mario's SpecialN
    // Set_Frame_Duration(1.15) shows in sp_kirby_n_copy_mario_b's frames 530 .. 585; claim sm4sh.kirby.copy-scripts)
    if (!part) copy_game_scripts(a, c, fs, &f);
    // ShieldBreakFly (0xF0) has no animation found by name: it is drawn with DamageFlyTop's (0xD2, the straight-up launch) held to its own end
    // frame 36 (a presentation stand-in; the game's pose is not checked against frames; claim sm4sh.guard.break)
    if (c->nmotions > 0xF0 && !c->motions[0xF0].clip && c->motions[0xD2].clip) c->motions[0xF0].clip = c->motions[0xD2].clip;
    // the footstool's StepPoseAir (62) and StepPoseBack (64) have no animation found by name either: the game reports 8 for the first, StepPose's
    // (61) end, and 29 for the second (mech_fs_a376_384 384, mech_fs_g380 388). StepPoseBack is drawn with StepPose's held to its end; StepPoseAir holds the
    // pose it began with (the motions without an animation), which the stepper on it follows within 1.4 (claim sm4sh.tread.motions)
    // Bayonetta's Bullet Climax hold (SpecialNLoopH 0x221, its air twin SpecialNLoopF 0x22B): the game loops it at 14, not at its animation's 29
    // (sp_bayonetta_n_hold 416 .., the motion's frames 0 .. 13 over and over, the end frame the probe reads 14; no MSC call sets it, its change_motion
    // is once at 416). Ours played the whole 30 frames, whose second half turns into the shot (the 2026-12-28 playtest's "the firing animation starts
    // while she holds the full charge", 194704_bayonetta note 1). LoopF is not recorded: taken as its twin. Claim sm4sh.bayonetta.climax-loop
    if (!strcmp(c->base.name, "bayonetta") && c->nmotions > 0x22B) c->motions[0x221].end_fixed = c->motions[0x22B].end_fixed = 14.0F;
    if (c->nmotions > 64 && c->motions[61].clip) {
        if (!c->motions[62].clip) c->motions[62].end_fixed = c->motions[61].end;
        if (!c->motions[64].clip) c->motions[64].clip = c->motions[61].clip, c->motions[64].end_fixed = 29.0F;
    }
    if (!part) load_msc(a, c, &f);
    if (!part) copy_params(c, fs, &f);   // (past the vl groups load_msc made)
    if (!part && !strcmp(f.name, "pikmin")) load_article_scripts(a, c, fs, &f);
    if (!part && f.have_skel) limb_articles(a, c, fs, &f.skel);
    if (!part) sm4sh_tether_load(a, c, fs);
    if (!part) msc_articles(a, c, fs, f.have_skel ? &f.skel : NULL);
    if (!part) ride_articles(c, fs, f.have_skel ? &f.skel : NULL);
    if (!part) prop_sounds(a, c, fs);
    if (!part) entry_articles(c);   // (a fighter whose specials run on the traced natives, Fox, has no simple_weapons pass: his Arwing, S4-ENTRY1)
    // Fox's bullet in his throws flies from the gun on his RHaveN (claim sm4sh.fox.throw-laser-aim)
    for (u32 k = 0; k < c->nweapons && f.have_skel; k++)
        if ((!strcmp(c->base.name, "fox") && c->weapons[k].kind == 0x1B) || (!strcmp(c->base.name, "falco") && c->weapons[k].kind == 31))
            c->weapons[k].aim_joint1 = (s16)(sm4sh_skeleton_find(&f.skel, "RHaveN") + 1);
    if (!part) weapon_sounds(a, c, fs);
    if (!part) blade_item(a, c, fs, f.have_skel ? &f.skel : NULL);
    if (!part) reflet_discards(c);
    if (!part) robot_gyro(c);
    if (!part) kirby_hat(c, f.have_skel ? &f.skel : NULL);
    if (!part) linkbomb_item(a, c, fs, f.have_skel ? &f.skel : NULL);
    if (!part) turnip_item(a, c, fs, f.have_skel ? &f.skel : NULL);
    if (!part) sgrenade_item(a, c, fs, f.have_skel ? &f.skel : NULL);
    if (f.have_skel) {
        c->skel4 = malloc(sizeof *c->skel4);
        *c->skel4 = f.skel;   // taken over
        f.have_skel = false;
    }
    sm4sh_fighter_free(&f);
    return match_assets_add_char(a, &c->base);
}

s32 sm4sh_match_add_char(MatchAssets *a, const char *name)
{
    if (!s_fs) return -1;
    char err[160];
    return add_char(a, s_fs, name, err, sizeof err);
}

// A stage by its folder under stage/melee (the probe's "end" is Final Destination, End_f).
int sm4sh_match_set_stage(MatchAssets *a, const char *name, char *err, size_t errlen)
{
    // the probe's stage names (probes/cemu sm4sh_menu.c k_stages), else a folder
    static const char *const kProbe[][2] = { { "end", "End_f" }, { "battlefield", "BattleField_f" }, { "dk_returns", "DKReturns" },
                                             { "jungle64", "64Jungle" }, { "wufu", "Wufu" }, { "midgar", "Midgar_f" } };
    const char *folder = name;
    for (size_t i = 0; i < sizeof kProbe / sizeof *kProbe; i++)
        if (!strcmp(name, kProbe[i][0])) folder = kProbe[i][1];
    Stage st;
    Sm4shStageInfo info;
    if (!sm4sh_stage_load(s_fs, folder, &st, &info)) {
        snprintf(err, errlen, "stage %s unreadable", folder);
        return 1;
    }
    st.game = "sm4sh";
    DataArena dyn;
    u32 word = 0;
    bool moving = sm4sh_stage_dyn_build(s_fs, folder, &info, &st, &dyn, &word, NULL);   // the moving parts' frames (sm4sh_stage.h)
    // the item module's table (sm4sh_item.h): its kinds' scripts and numbers and the stage's spawn place, in the same arena
    DataArena items;
    bool have_items = false;
    u32 iword = 0;
    sm4sh_items_build(a, s_fs, &st, &items, &have_items, &iword);
    match_assets_set_stage(a, SM_GAME_SM4SH, &st);
    if (moving || have_items) {
        DataArena all;
        data_arena_init(&all, (moving ? dyn.used : 0) + (have_items ? items.used : 0) + 64);
        if (moving) {
            u32 w0 = data_arena_add(&all, dyn.mem, dyn.used);
            word = w0 + (word - dyn.base);
            data_arena_free(&dyn);
        }
        if (have_items) {
            iword = data_arena_add(&all, data_ptr(&items, iword), (u32)sizeof(Sm4shItemTable));
            data_arena_free(&items);
        }
        const DataAddr at = match_assets_more_data(a, SM_GAME_SM4SH, all);   // (a split's other Smash 4 stage keeps its own)
        word = moving ? at + (word - SM_DATA_BASE) : 0;
        iword = have_items ? at + (iword - SM_DATA_BASE) : 0;
    }
    a->game_words[SM_GAME_SM4SH][SM4SH_WORD_STAGE_DYN] = moving ? word : 0;
    a->game_words[SM_GAME_SM4SH][SM4SH_WORD_ITEMS] = have_items ? iword : 0;
    return 0;
}
