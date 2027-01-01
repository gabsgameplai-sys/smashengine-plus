// brawl_hit.c — Brawl's hit phases on the core layer (see brawl_hit.h).
#include "brawl_hit.h"

#include <string.h>

#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_damage.h"
#include "brawl_fxevent.h"
#include "brawl_gimmick.h"
#include "brawl_hitfx.h"
#include "brawl_kirby_copy.h"
#include "brawl_math.h"
#include "brawl_pshield.h"
#include "sm_param.h"
#include "brawl_script.h"
#include "brawl_skel.h"
#include "sm_wide.h"
#include "brawl_status.h"
#include "brawl_uniq.h"
#include "sm_player.h"

static f32 as_scalar(u32 v) { return (f32)(s32)v / 60000.0F; }

// --- place ---------------------------------------------------------------------------------------------

// A hitbox's centre: its bone's position plus the offset turned by the bone's rotation, unscaled
// (the probe: Fox's Damage_Fly body hitbox, offset (0, 2.728, 0) on HipN, sits 2.728 from HipN, not
// 2.728 x 1.08; claim brawl.hit.offset-unscaled)
static Vec3 hitbox_centre(const Mat43 *b, Vec3 off)
{
    Vec3 p = v3(b->m[3][0], b->m[3][1], b->m[3][2]);
    const f32 *o = &off.x;
    for (int i = 0; i < 3; i++) {
        f32 l2 = b->m[i][0] * b->m[i][0] + b->m[i][1] * b->m[i][1] + b->m[i][2] * b->m[i][2];
        if (!(l2 > 0.0F) || o[i] == 0.0F) continue;
        f32 k = o[i] / sm_sqrtf(l2);
        p.x += b->m[i][0] * k, p.y += b->m[i][1] * k, p.z += b->m[i][2] * k;
    }
    return p;
}

// The hitbox's bone as a matrix: a skeleton bone, or Samus's virtual node 253 (the arm cannon's end: RArmJ with the offset of the data
// header's word 23, -7.266 -0.08 0.08 in its own axes; claim brawl.samus.cannon-node), else false
static bool hit_bone(const BrawlChar *c, const Mat43 *m, u32 nb, s16 bone, Mat43 *out)
{
    if (bone >= 0 && (u32)bone < nb) {
        *out = m[bone];
        return true;
    }
    if (bone == 253 && c->base.kind == 0x03 && nb > 43) {
        *out = m[43];
        Vec3 t = mat43_apply(&m[43], v3(-7.265999794F, -0.07999999821F, 0.07999999821F));
        out->m[3][0] = t.x, out->m[3][1] = t.y, out->m[3][2] = t.z;
        return true;
    }
    return false;
}

// A box whose sweep starts at its node, not at its offset (the game's pos_prev is the node's own place every frame): Mr. Game & Watch's wind boxes (above) and
// R.O.B.'s Arm Rotor hitboxes (06 15 on node 45 with special flags bit 4, the first arm, offset 8 up: the probe's pos_prev is pos less the offset, in sp_rob_arm; claim brawl.rob.arm-sweep)
static bool node_sweep(const World *w, const Entity *e, const Hitbox *hb)
{
    s32 kind = brawl_char(w, e)->base.kind;
    if (hb->bone <= 0) return false;
    if (kind == 0x12) return (hb->flags & SM_HBF_FLINCHLESS) != 0;
    if (kind == 0x23) return (hb->flags & SM_HBF_NODE_SWEEP) != 0;
    return false;
}

// The fighter's bones in world space, then its hurtbox capsules and hitbox spheres.
// ref: soCollisionHitModuleImpl::update (0x8074E618 -> soCollisionHitGroup::update: each part's
// clCapsule gets the bone matrix and its two ends, clCapsule::update), soCollisionAttackModuleImpl::
// update (each active part's clSphere: this frame's centre and last frame's, the swept pair; equal on
// its first frame and while the owner is in hitlag, as the probe shows)
static void place(World *w, Entity *e)
{
    if (e->kind == SM_KIND_ARTICLE) {
        brawl_art_place(w, e);
        return;
    }
    if (e->kind != SM_KIND_FIGHTER) return;
    // out of play (Dead, Standby: no motion) the model isn't recalculated and the parts keep their
    // last place (the probe's hurtboxes hold from the KO frame on); so on the revival platform (Rebirth,
    // the whole body off: its hurtboxes stay where the fighter was KO'd)
    if (brawl_cext(e)->sit_special == 5 || brawl_cext(e)->status == 0xBE) return;
    // The articles' attacks meet this fighter before its parts move this frame: they test the hurt parts
    // as the last Place left them (the probe: a bullet's contact is the part it touches against the
    // victim's previous pose; claim brawl.fox.bullet-contact). Not when contacts are fed. Its reflector
    // is placed first, in this frame's pose: Falco's thrown reflector turns Final Cutter's beam and Link's
    // boomerang on the tick its node reaches them (the xreflect matrix; claim brawl.reflector.frame-pose).
    BrawlContactFeed feed;
    const BrawlChar *c = brawl_char(w, e);
    Hits *h = &e->hit;
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, e, m);
    brawl_skel_transn_first(w, e, m, nb);
    const bool wide = sm_wide_k_of(w->rules.wide) != 1.0F;
    brawl_reflector_place(w, e, m, nb);
    if (!oracle(w, e, "hit.contacts", &feed, sizeof feed)) brawl_art_detect_fighter(w, e);
    bool hold = brawl_cext(e)->gw_hold_pose;
    brawl_ext(e)->gw_hold_pose = 0;
    u32 nnu = 0;
    for (u32 i = 0; !hold && i < c->nhurt && i < SM_HURTBOXES; i++) {
        Hurtbox *hu = &h->hurt[i];   // (the spawn's copy of the data: Yoshi_Egg replaces part 0)
        if (hu->bone < 0 || (u32)hu->bone >= nb) continue;
        const Mat43 *bm = &m[hu->bone];
        hu->pwa = hu->wa, hu->pwb = hu->wb;
        hu->wa = mat43_apply(bm, hu->a);
        hu->wb = mat43_apply(bm, hu->b);
        hu->pos = v3(bm->m[3][0], bm->m[3][1], bm->m[3][2]);
        // (a bone scaled unevenly: its part meets attacks through chkCapsuleSphereScale, measured in the bone's space; brawl_hurt_depth)
        Vec3 sc = mat43_row_scale(bm);
        Mat43 inv;
        // (the wide rule: a stretched bone is uneven by construction; its capsule is tested through the stretched ends, only the head's bones keep the bone-space test)
        const bool stretched = wide && !brawl_skel_in_head(&c->skel, c->neck, (u32)hu->bone);
        if (!stretched && nnu < BRAWL_HNU_MAX && (sm_absf(sc.x - sc.y) >= 0.001F || sm_absf(sc.x - sc.z) >= 0.001F) && mat43_invert(&inv, bm)) {
            brawl_ext(e)->hnu_part[nnu] = (u8)(i + 1);
            memcpy(brawl_ext(e)->hnu_inv[nnu], inv.m, sizeof brawl_ext(e)->hnu_inv[nnu]);
            nnu++;
        }
    }
    for (u32 k = nnu; !hold && k < BRAWL_HNU_MAX; k++) brawl_ext(e)->hnu_part[k] = 0;
    // the shield: a sphere on ThrowN (bone reference 0) scaled by the model and the shield scale
    if (h->shield.active && c->bone_ref[0] >= 0 && (u32)c->bone_ref[0] < nb) {
        const Mat43 *bm = &m[c->bone_ref[0]];
        h->shield.pos = v3(bm->m[3][0], bm->m[3][1], bm->m[3][2]);
        h->shield.radius = c->model_scale * h->shield.size;
    }
    brawl_grab_nodes(w, e, m, nb);
    brawl_pshield_place(w, e, m, nb);
    // (a uniq fix position that moved the fighter by hand after the scripts made a hitbox, the Dive's cling: the game made it where the
    // fighter was; the probe's Ganondorf hit on the cling's third frame)
    Mat43 mold[SM_MAX_BONES];
    u32 nold = 0;
    const BrawlExt *xe = brawl_cext(e);
    bool frozen = e->fighter.hitlag > 0 && !xe->fix_tele;   // (the Dive's grabber keeps sweeping from where the box was while it holds)
    // let go by a throw this frame: the hurt parts are the thrown pose's (above), but the body box its Damage_Fly just made stands on its own new
    // motion at frame 0 where the release put it (the probe: Fox's bone-11 box 9.17 over his feet on the release tick of the Bowser and Game & Watch
    // throws and the Flying Slam; claim brawl.grab.release-fixpos)
    s32 me = entity_index(w, e);
    bool released = xe->held_by >= 0 && xe->held_tick == w->tick && xe->held_by != me;
    bool after_release = xe->held_by >= 0 && xe->held_tick + 1 == w->tick && xe->held_by != me;
    Mat43 mown[SM_MAX_BONES];
    u32 nown = 0;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &h->hb[i];
        if (hb->state == SM_HB_OFF) continue;
        Vec3 p = hb->offset;
        Mat43 hm;
        if (hit_bone(brawl_char(w, e), m, nb, hb->bone, &hm)) p = hitbox_centre(&hm, hb->offset);
        if (released && hb->state == SM_HB_NEW) {
            if (!nown) nown = brawl_skel_pose_own(w, e, mown);
            if (hit_bone(brawl_char(w, e), mown, nown, hb->bone, &hm)) p = hitbox_centre(&hm, hb->offset);
        }
        if (hb->bone >= 0) brawl_air_tether_tip(w, e, hb->bone, &p);   // (a Z-air: the hitbox rides the beam's or the hook's tip)
        if (hb->state == SM_HB_NEW) {
            if (xe->fix_tele && xe->cling) {
                if (!nold) {
                    Entity tmp = *e;
                    tmp.posture.pos.x = xe->fix_from.x;
                    tmp.posture.pos.y = xe->fix_from.y;
                    nold = brawl_skel_pose(w, &tmp, mold);
                }
                if (hb->bone >= 0 && (u32)hb->bone < nold) p = hitbox_centre(&mold[hb->bone], hb->offset);
            }
            hb->pos = hb->pos_prev = p;
            // Mr. Game & Watch's wind boxes (his up aerial's: 06 15 on a node with the flinchless bit): their first sweep starts at the node itself, not at the offset
            // (the probe: pos_prev (-47.77, 24.89) for a box at +11 and one at +33, the node's own place on later frames too); claim brawl.gnw.wind-box
            if (node_sweep(w, e, hb) && hit_bone(brawl_char(w, e), m, nb, hb->bone, &hm))
                hb->pos_prev = hitbox_centre(&hm, v3(0.0F, 0.0F, 0.0F));
            hb->state = SM_HB_FIRST;
        } else {
            // (a throw's release box is not swept on the frame after either: it starts again where it is then, pos_prev = pos; the probe's
            // hits_bowser_dthrow tick 464)
            hb->pos_prev = frozen || after_release ? p : hb->pos;
            // (Mr. Game & Watch's wind boxes: the sweep runs from the node itself to the box, every frame; see above)
            if (node_sweep(w, e, hb) && hit_bone(brawl_char(w, e), m, nb, hb->bone, &hm))
                hb->pos_prev = hitbox_centre(&hm, v3(0.0F, 0.0F, 0.0F));
            hb->pos = p;
            hb->state = SM_HB_SWEPT;
        }
    }
    if (!oracle(w, e, "hit.contacts", &feed, sizeof feed)) brawl_art_detect_items(w, e);
}

// --- script ops (06 xx) --------------------------------------------------------------------------------

// ref: Fighter::notifyEventChangeCollisionHit (tbl_80ad7db8 = {-1, 1, 0, -1, 0}): the old whole-body state's common script is removed, the new one's requested
// (invincible runs script 1, intangible script 0; claim brawl.fx.flash-overlay). Not for the Entry status, nor a KO's Dead / Standby (probe, Falcon's Kick and Punch KOs).
void brawl_hit_set_body(World *w, Entity *e, u8 state)
{
    Hits *h = &e->hit;
    if (state != h->body.state) {
        static const s8 kBodyScript[5] = { -1, 1, 0, -1, 0 };
        if (h->body.state < 5 && kBodyScript[h->body.state] >= 0) brawl_gfx_common_remove(w, e, (u32)kBodyScript[h->body.state]);
        if (state != 0 && state < 5 && kBodyScript[state] >= 0 && brawl_cext(e)->status != BST_ENTRY && brawl_cext(e)->status != BST_DEAD &&
            brawl_cext(e)->status != BST_STANDBY && !brawl_cext(e)->form_wait)   // (no flash once the Transform's Terminate Instance has ended her: the script's last frames run on in ours only)
            brawl_gfx_common_flash(w, e, (u32)kBodyScript[state]);
    }
    h->body.state = state;
}

// Hitbox flags word (PSA 06 00 argument 12; brawllib_rs script_ast HitBoxArguments): effect (element)
// bits 0-4, ground 16, aerial 17, clank 27, direct 29.
static void set_hitbox(World *w, Entity *e, const u32 *pr, u32 np)
{
    if (np < 13) return;
    u32 v0 = pr[1];
    u32 id = v0 & 0xFF, group = (v0 >> 8) & 0xFF;
    s16 bone = (s16)(v0 >> 16);
    if (id >= SM_HITBOXES) return;
    Hits *h = &e->hit;
    hitbox_activate(h, id, (u8)group);
    Hitbox *hb = &h->hb[id];
    // damage: a value or a variable (06 00's second argument)
    f32 dmg = pr[2] == 5 ? brawl_var_get_f(w, e, pr[3]) : (f32)(s32)pr[3];
    hb->damage = dmg;
    hb->angle = (s16)(s32)pr[5];
    u32 kb = pr[7], sb = pr[9], fl = pr[25];
    hb->wkb = (f32)(s16)(kb >> 16);
    hb->kbg = (f32)(s16)(kb & 0xFFFF);
    hb->shield_damage = (f32)(s16)(sb >> 16);
    hb->bkb = (f32)(s16)(sb & 0xFFFF);
    hb->radius = as_scalar(pr[11]);
    hb->offset = v3(as_scalar(pr[13]), as_scalar(pr[15]), as_scalar(pr[17]));
    hb->trip = as_scalar(pr[19]);
    hb->hitlag_mul = as_scalar(pr[21]);
    hb->sdi_mul = as_scalar(pr[23]);
    hb->bone = brawl_node(brawl_char(w, e), bone);
    hb->element = (u8)(fl & 0x1F);
    hb->shape = SM_SHAPE_SPHERE;
    hb->flags = 0;
    if (fl & (1u << 16)) hb->flags |= SM_HBF_GROUND;
    if (fl & (1u << 17)) hb->flags |= SM_HBF_AIR;
    if (fl & (1u << 27)) hb->flags |= SM_HBF_CLANK | SM_HBF_REBOUND;
    if (fl & (1u << 29)) hb->flags |= SM_HBF_DIRECT;
    hb->game = fl;
    hb->move = brawl_cext(e)->log_id ? (s32)(0x20000u | (u32)brawl_cext(e)->log_id) : brawl_cext(e)->status;
    hb->instance = 0;
    hb->rehit = 0;
    hb->part = 0;   // (the lr kind: 06 00's is the attacker's position; 06 15 sets its own)
}

void brawl_psa_collision(World *w, Entity *e, u32 ev, const u32 *pr, u32 np)
{
    u32 code = (ev >> 16) & 0xFF;
    Hits *h = &e->hit;
    switch (code) {
    case 0x00:   // Offensive Collision
    case 0x15:   // Special Offensive Collision: 06 00's arguments first, then the rehit rate (frames between hits on
                 // the same target, 0 = once; claim brawl.hit.rehit); its special flags aren't read
        set_hitbox(w, e, pr, np);
        if (code == 0x15 && np >= 14 && (pr[1] & 0xFF) < SM_HITBOXES) {
            s32 r = (s32)pr[27];
            h->hb[pr[1] & 0xFF].rehit = (u8)(r > 0 && r < 256 ? r : 0);
            // its angle flipping (the 15th argument's bits 0-2; brawllib_rs AngleFlip): which way the hit sends
            // (brawl_hit.c damage_lr; claim brawl.hit.lr-kind)
            if (np >= 15) h->hb[pr[1] & 0xFF].part = (u8)(pr[29] & 7);
            // the special flags' bit 31 (flinchless: Pit's Angel Ring end, a windbox): the hit pushes and damages without a damage status (brawl_hit.c
            // below; as the articles'). The hitbox is made again by a script that does not set it, so the flag follows the script
            // (scoped to Pit, ftKind 0x17, Sheik (0x0E: her Vanish's departure blast, 0xE04F0040, pushes Fox without a damage status in sp_sheik_vanish_hit), Kirby's and King Dedede's Inhale, ftKind 5 and 0x20, whose suction hitbox pulls the victim in (claim brawl.dedede.inhale-wind): Ness's hitboxes have the bit and hit with a damage status)
            if (np >= 15 && (brawl_char(w, e)->base.kind == 0x17 || brawl_char(w, e)->base.kind == 0x05 || brawl_char(w, e)->base.kind == 0x20 || brawl_char(w, e)->base.kind == 0x12 || brawl_char(w, e)->base.kind == 0x0E)) {   // (Mr. Game & Watch's Fire: the rescuers' push, 0xE04F0040, claim brawl.gnw.fire-push)
                Hitbox *fb = &h->hb[pr[1] & 0xFF];
                if (pr[29] & (1u << 31)) fb->flags |= SM_HBF_FLINCHLESS;
                else fb->flags &= ~(u32)SM_HBF_FLINCHLESS;
            }
            // its bit 29: neither fighter freezes on the hit (as 06 2C's; Bowser Bomb's dive: "the main attack does not have any freeze frames",
            // the probe's hitlag 0 on both; claim brawl.hit.no-hitlag)
            if (np >= 15 && (pr[29] & (1u << 29))) h->hb[pr[1] & 0xFF].flags |= SM_HBF_NO_HITLAG;
            // R.O.B.'s Arm Rotor arms: the special flags' bit 4 sweeps from the node (node_sweep, claim brawl.rob.arm-sweep)
            if (np >= 15 && brawl_char(w, e)->base.kind == 0x23) {
                if (pr[29] & 0x10u) h->hb[pr[1] & 0xFF].flags |= SM_HBF_NODE_SWEEP;
                else h->hb[pr[1] & 0xFF].flags &= ~(u32)SM_HBF_NODE_SWEEP;
            }
            // the special flags with bit 6 clear and bits 16..19 all set (0x004F0083: Ganondorf's Flame Choke strike and Pit's Mirror Shield;
            // 0x004F0003: Yoshi's Egg Lay tongue; 0x004F7E00: Jigglypuff's Rollout sides) touch no fighter, as far as the traced cases go: the
            // Choke strike never hits a standing, shielding or airborne fighter in the probe (its damage is the throw's, claim
            // brawl.ganon.choke-strike), the Mirror Shield never hits the fighter whose jab hits Pit (sp_pit_shield_hit), the tongue none, the
            // Rollout's two side parts never hit while its middle one (0x004F7FC0, bit 6 set) does (sp_purin_rollout_hit); Sheik's Vanish
            // (0xE04F0040), Yoshi's roll (0x500040) and hop (0x20490043) have bit 6 and hit. Claim brawl.hit.special-flags-fighters
            if (np >= 15 && (pr[29] & 0xF0040u) == 0xF0000u) h->hb[pr[1] & 0xFF].flags &= ~(u32)(SM_HBF_GROUND | SM_HBF_AIR);
       }
        break;
    case 0x2C:   // "Bump" Collision: an Offensive Collision with two more words; the second's bit 29
                 // is no-hitlag (the flying body hitbox, Damage_Fly's action script). It acts for the
                 // fighter that launched this one (setIndirectInfo with the attacker's task, traced at
                 // the hit), so it never hits that fighter.
        set_hitbox(w, e, pr, np);
        brawl_ext(e)->indirect = brawl_cext(e)->dmg.attacker;
        {   // (an article's hit acts for its owner: the box of a fighter Snake's mortar shell launched never hits Snake, the probe's
            // misc_tech_dacus tick 283; claim brawl.snake.shell-spawn-touch)
            s32 ai = brawl_cext(e)->dmg.attacker;
            if (ai >= 0 && ai < w->nentities && brawl_is_article(&w->entities[ai])) {
                const Entity *o = article_owner(w, &w->entities[ai]);
                if (o) brawl_ext(e)->indirect = (s8)entity_index(w, o);
            }
        }
        if (np >= 15 && pr[1] % 256 < SM_HITBOXES) {
            Hitbox *hb = &h->hb[pr[1] & 0xFF];
            if (pr[29] & (1u << 29)) hb->flags |= SM_HBF_NO_HITLAG;
            else hb->flags &= ~(u32)SM_HBF_NO_HITLAG;
        }
        break;
    case 0x10:   // Inert Collision (id, bone, kind, size, offset x y z): a search sphere with no attack (Snake's C4 start looks
                 // for a fighter in it; brawl_ft_snake.c)
        if (np >= 7) {
            BrawlExt *bx = brawl_ext(e);
            bx->inert_on = 1;
            bx->inert_size = as_scalar(pr[7]);
            bx->inert_off = v3(as_scalar(pr[9]), as_scalar(pr[11]), as_scalar(pr[13]));
        }
        break;
    case 0x01:   // Change Hitbox Damage (id, damage) / 06 02 Change Hitbox Size (id, size): the live part's (Pikachu's
    case 0x02:   // Skull Bash shrinks its hitbox to 3 on frame 12; claim brawl.psa.hitbox-mod)
        if (np >= 2 && pr[1] < SM_HITBOXES && h->hb[pr[1]].state != SM_HB_OFF) {
            if (code == 0x02) h->hb[pr[1]].radius = as_scalar(pr[3]);
            else h->hb[pr[1]].damage = (f32)(s32)pr[3];
        }
        break;
    case 0x1B:   // Move Hitbox (id, bone, x, y, z): a live part goes on another bone at another offset (the Beam Sword swing's tip box moves from the hand's node to node 59; claim brawl.item.swing-tip)
        if (np >= 5 && pr[1] < SM_HITBOXES && h->hb[pr[1]].state != SM_HB_OFF) {
            Hitbox *mb = &h->hb[pr[1]];
            mb->bone = brawl_node(brawl_char(w, e), (s32)pr[3]);
            mb->offset = v3(as_scalar(pr[5]), as_scalar(pr[7]), as_scalar(pr[9]));
        }
        break;
    case 0x14:   // Add Hitbox Damage (id, amount: a value or a variable): the live part's damage raised (Donkey Kong's Giant Punch adds its
                 // charge, RA-Basic 3, to each of its hitboxes: the probe's 14 after a charge of 1 loop, 20 after 4; claim brawl.psa.hitbox-add)
        if (np >= 2 && pr[1] < SM_HITBOXES && h->hb[pr[1]].state != SM_HB_OFF)
            h->hb[pr[1]].damage += pr[2] == 5 ? (f32)brawl_var_get_i(w, e, pr[3]) : (f32)(s32)pr[3];
        break;
    case 0x03:   // Delete Hitbox id
        if (np >= 1 && pr[1] < SM_HITBOXES) h->hb[pr[1]].state = SM_HB_OFF;
        break;
    case 0x04:   // Terminate Collisions
        hitbox_clear_all(h);
        break;
    case 0x05:   // Body Collision (whole-body state): soCollisionHitModuleImpl::setWhole
        // (the game's change of the whole-body state runs the common-effect script 0, a white flash: the probe's reqCommon index 0 from
        // notifyEventChangeCollisionHit at Super Jump Punch's start; claim brawl.fx.flash-overlay)
        // (Fighter::notifyEventChangeCollisionHit: the old state's script is removed, the new one's requested; tbl_80ad7db8 = {-1, 1, 0, -1, 0}:
        // invincible runs script 1, intangible script 0; claim brawl.fx.flash-overlay)
        if (np >= 1) brawl_hit_set_body(w, e, (u8)pr[1]);
        break;
    case 0x06:   // Undo Bone Collision: every part back to normal
        for (u32 i = 0; i < SM_HURTBOXES; i++)
            if (h->hurt[i].state != SM_HURT_NONE) h->hurt[i].state = SM_HURT_NORMAL;
        break;
    case 0x17:   // Defensive Collision (kind, group, status) / 06 18 Terminate Defensive Collision
    case 0x18:   // ref: soCollisionShieldModuleImpl::notifyEventAnimCmd (0x80754674): the module whose collision kind
                 // is the first argument sets its group on (06 17) or off (06 18); kind 3 is the reflector (Falco's
                 // SpecialLw: 3 0 2, as Fox's code calls Reflector.setStatus(0, 1, 2); claim brawl.falco.reflector)
        if (np >= 1 && pr[1] == 3) brawl_ext(e)->rfl_on = code == 0x17;
        // Peach's Toad: collision kind 2 is the counter part (ftPeachTransactor::notifyEventCollisionShield; brawl_ft_peach.c); so is Lucario's Double Team's (brawl_ft_lucario.c)
        if (np >= 1 && pr[1] == 2 && (brawl_kirby_copy_code_kind(w, e) == 0x0C || brawl_char(w, e)->base.kind == 0x21)) brawl_ext(e)->counter = code == 0x17;   // (Kirby's Toad too)
        break;
    case 0x08:   // Bone Collision (bone, state): the first part on that bone (the probe: Donkey Kong has two on bone 34; his up smash's
                 // 06 08 34 2 made the first intangible and left the second normal; claim brawl.psa.bone-collision-first)
        if (np >= 2) {
            const BrawlChar *c = brawl_char(w, e);
            for (u32 i = 0; i < c->nhurt && i < SM_HURTBOXES; i++)
                if (c->hurt[i].bone == (pr[1] >= 400 && c->base.kind == 0x05 ? (s16)(pr[1] - 400) : (s16)pr[1])) {   // (Kirby's nodes are 400 + index: his dtilt names 455, 446, 457, 448)
                    h->hurt[i].state = (u8)(SM_HURT_NORMAL + pr[3]);
                    break;
                }
        }
        break;
    case 0x2D:   // Collisions 2D: soCollisionAttackModuleImpl::notifyEventAnimCmd clears m_isInflictStatus (0x94) and the current hit bit
        brawl_ext(e)->inflict = 0;
        brawl_ext(e)->inflict_status = 0;
        break;
    case 0x16:   // Hitbox Damage Multiplier: 06 16 (value): the attack module's power multiplier (+0x54; floats and float variables)
        if (np >= 1) {
            f32 v = pr[0] == 5 ? brawl_var_get_f(w, e, pr[1]) : pr[0] == 1 ? as_scalar(pr[1]) : (f32)(s32)pr[1];
            brawl_ext(e)->power_mul = v;
        }
        break;
    default:
        if (sim_warn_once(w, BRAWL_WARN_EVENT | (ev >> 8))) fprintf(stderr, "brawl: event %08X (%s) not implemented\n", ev, brawl_event_name(ev));
        break;
    }
}

void brawl_hit_spawn(World *w, Entity *e)
{
    const BrawlChar *c = brawl_char(w, e);
    Hits *h = &e->hit;
    h->body.nhurt = (u8)(c->nhurt < SM_HURTBOXES ? c->nhurt : SM_HURTBOXES);
    for (u32 i = 0; i < h->body.nhurt; i++) {
        Hurtbox *hu = &h->hurt[i];
        hu->state = SM_HURT_NORMAL;
        hu->shape = SM_SHAPE_CAPSULE;
        hu->bone = c->hurt[i].bone;
        hu->placement = c->hurt[i].height;
        hu->a = c->hurt[i].a;
        hu->b = c->hurt[i].b;
        hu->radius = c->hurt[i].radius;
        hu->flags = (c->hurt[i].part == 0 || c->hurt[i].part == 3) ? SM_HURTF_GRABBABLE : 0;
    }
    for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&h->hb[i]);
    brawl_ext(e)->indirect = -1;
    brawl_ext(e)->power_mul = 1.0F;
    brawl_ext(e)->catch_victim = brawl_ext(e)->captured_by = brawl_ext(e)->held_by = -1;
}

void brawl_hit_status_changed(World *w, Entity *e, s32 from, s32 to)
{
    (void)from;
    brawl_ext(e)->indirect = -1;
    brawl_ext(e)->rfl_on = 0;   // a script-raised reflector goes with its status (the probe: Falco's in Wait)
    memset(brawl_ext(e)->catch_box, 0, sizeof brawl_ext(e)->catch_box);   // the catch module's boxes go
    const BrawlChar *c = brawl_char(w, e);
    u32 d3 = (to >= 0 && (u32)to < c->nactions && c->status_data) ? c->status_data[to][3] : 0;
    Hits *h = &e->hit;
    // ref: soCollisionAttackModuleImpl::notifyEventChangeStatus (0x8074B198): unless the new status's
    // data keeps them (word 3 bit 11), the attack parts go
    if (!(d3 & (1u << 11))) hitbox_clear_all(h);
    // ref: soCollisionHitModuleImpl::notifyEventChangeStatus (0x80750EDC): unless word 3 bit 7 keeps
    // them, the whole-body state and every part's go back to normal
    if (!(d3 & (1u << 7))) {
        h->body.state = 0;
        for (u32 i = 0; i < h->body.nhurt; i++) h->hurt[i].state = SM_HURT_NORMAL;
    }
}

// --- trace ---------------------------------------------------------------------------------------------

static void put_v3(FILE *o, const char *key, Vec3 v) { fprintf(o, ",\"%s\":[%.9g,%.9g,%.9g]", key, v.x, v.y, v.z); }

static const char *const kHurtState[] = { "normal", "invincible", "intangible" };

void brawl_trace_hits(const World *w, const Entity *e, FILE *o)
{
    const Hits *h = &e->hit;
    fputs(",\"hitboxes\":[", o);
    int n = 0;
    // Kirby's, Wario's and Wario-Man's scripts name nodes 400+k and the game's log keeps the number as written (brawl_node maps it to k; claim brawl.hit.hurtbox-node-ids)
    s32 kind = brawl_char(w, e)->base.kind, bone_add = kind == 0x15 || kind == 0x31 || kind == 0x05 ? 400 : 0;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        const Hitbox *hb = &h->hb[i];
        if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW) continue;
        fprintf(o, "%s{\"id\":%u,\"group\":%u,\"bone\":%d,\"size\":%.9g,\"damage\":%d,\"angle\":%d,\"kbg\":%d,\"bkb\":%d,"
                   "\"wkb\":%d,\"element\":%u,\"shield_damage\":%d",
                n++ ? "," : "", i, hb->group, hb->bone >= 0 ? hb->bone + bone_add : hb->bone, hb->radius, (s32)hb->damage, hb->angle, (s32)hb->kbg, (s32)hb->bkb,
                (s32)hb->wkb, hb->element, (s32)hb->shield_damage);
        put_v3(o, "pos", hb->pos);
        put_v3(o, "pos_prev", hb->pos_prev);
        fputs("}", o);
    }
    fputs("]", o);
    brawl_trace_reflector(w, e, o);
    if (h->shield.active)   // (the guard's bubble, group 0: its place follows the shield tilt; not compared by tracediff, hits_shield_tilt reads it)
        fprintf(o, ",\"shield_part\":{\"active\":true,\"size\":%.9g,\"x\":{\"brawl\":{\"group\":0,\"pos\":[%.9g,%.9g,%.9g]}}}", h->shield.radius,
                h->shield.pos.x, h->shield.pos.y, h->shield.pos.z);
    else if (brawl_pshield_up(e))   // (the probe's "shield_part": the shield module's first live part, the passive shield's group 1; not compared)
        fprintf(o, ",\"shield_part\":{\"active\":true,\"size\":%.9g,\"x\":{\"brawl\":{\"group\":1,\"pos\":[%.9g,%.9g,%.9g]}}}", brawl_cext(e)->psh_r,
                brawl_cext(e)->psh_pos.x, brawl_cext(e)->psh_pos.y, brawl_cext(e)->psh_pos.z);
    fprintf(o, ",\"shield\":{\"active\":%s,\"health\":%.9g}", h->shield.active ? "true" : "false",
            brawl_cext(e)->la_float[BRAWL_LA_GUARD_SHIELD]);
    u32 total = h->body.state > h->body.timed ? h->body.state : h->body.timed;
    if (total <= 2)
        fprintf(o, ",\"body\":{\"state\":\"%s\",\"intangible\":%d,\"invincible\":%d}", kHurtState[total], h->body.intangible,
                h->body.invincible);
    fputs(",\"hurtboxes\":[", o);
    for (u32 i = 0; i < h->body.nhurt; i++) {
        const Hurtbox *hu = &h->hurt[i];
        fprintf(o, "%s{\"id\":%u,\"bone\":%d,\"shape\":\"capsule\",\"size\":%.9g", i ? "," : "", i, hu->bone, hu->radius);
        put_v3(o, "a", hu->wa);
        put_v3(o, "b", hu->wb);
        u32 st = hu->state >= SM_HURT_NORMAL ? hu->state - SM_HURT_NORMAL : 0;
        if (st < total) st = total;
        if (st <= 2) fprintf(o, ",\"state\":\"%s\"", kHurtState[st]);
        fputs("}", o);
    }
    fputs("]", o);
    (void)w;
}

static s32 port_of(const World *w, s32 ent) { return ent >= 0 && ent < w->nentities ? w->entities[ent].fighter.port : -1; }

// An event's attacker as the probe names it: a fighter's port, or for an article (its id kept in the
// event: it may be gone by now) the port it was credited to when the contact was logged.
static s32 attacker_port(const World *w, const HitEvent *ev)
{
    return ev->game[BRAWL_EV_ITEM] ? port_of(w, ev->owner) : port_of(w, ev->attacker);
}

static f32 bits_f(s32 b)
{
    f32 f;
    memcpy(&f, &b, 4);
    return f;
}

void brawl_trace_events(const World *w, FILE *o)
{
    const HitLog *l = &w->hitlog;
    if (!l->n) return;
    fputs(",\"events\":[", o);
    for (u32 i = 0; i < l->n; i++) {
        const HitEvent *ev = &l->ev[i];
        static const char *const kType[] = { "hit", "shield", "clank", "grab", "reflect", "absorb", "damage",
                                             "shield_resolve", "shield_push", "rebound", "di" };
        fprintf(o, "%s{\"type\":\"%s\"", i ? "," : "", ev->kind < SM_ARRAY_COUNT(kType) ? kType[ev->kind] : "?");
        if (ev->attacker >= 0) fprintf(o, ",\"attacker\":%d", attacker_port(w, ev));
        if (ev->victim >= 0 && w->entities[ev->victim].kind == SM_KIND_FIGHTER) fprintf(o, ",\"victim\":%d", port_of(w, ev->victim));   // (an article's victim is not named)
        if (ev->game[BRAWL_EV_ITEM]) fprintf(o, ",\"attacker_item\":%d", ev->game[BRAWL_EV_ITEM] - 1);
        if (ev->hitbox >= 0 && ev->kind != SM_HEV_REFLECT) fprintf(o, ",\"hitbox\":%d", ev->hitbox);
        switch (ev->kind) {
        case SM_HEV_HIT:
            if (ev->other >= 0) fprintf(o, ",\"hurtbox\":%d", ev->other);
            fprintf(o, ",\"damage\":%.9g", ev->damage);
            break;
        case SM_HEV_CLANK:
            if (ev->other >= 0) fprintf(o, ",\"victim_hitbox\":%d", ev->other);
            fprintf(o, ",\"damage\":%.9g", ev->damage);
            break;
        case SM_HEV_SHIELD:
            fprintf(o, ",\"damage\":%.9g", ev->damage);
            break;
        case SM_HEV_DAMAGE:
            if (ev->hitlag == -2) {   // (an item's damage: the amount alone; brawl_wbike_hit)
                fprintf(o, ",\"damage\":%.9g", ev->damage);
                break;
            }
            fprintf(o, ",\"damage\":%.9g,\"knockback\":%.9g,\"launch_angle\":%.9g,\"launch\":[%.9g,%.9g],\"hitstun\":%.9g",
                    ev->damage, ev->knockback, ev->launch_angle, ev->launch.x, ev->launch.y, bits_f(ev->game[BRAWL_EV_HITSTUN_BITS]));
            if (ev->hitlag >= 0) fprintf(o, ",\"hitlag\":%d", ev->hitlag);
            if (ev->hitlag_attacker >= 0) fprintf(o, ",\"hitlag_attacker\":%d", ev->hitlag_attacker);
            if (ev->source == SM_HSRC_THROW) fputs(",\"source\":\"throw\"", o);
            break;
        case BRAWL_HEV_DI:
            fprintf(o, ",\"di\":[%.9g,%.9g],\"launch\":[%.9g,%.9g]", bits_f(ev->game[BRAWL_EV_BEFORE_X]),
                    bits_f(ev->game[BRAWL_EV_BEFORE_Y]), ev->launch.x, ev->launch.y);
            break;
        default:
            break;
        }
        fputs("}", o);
    }
    fputs("]", o);
}

// --- detect --------------------------------------------------------------------------------------------

static f32 dot3(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static Vec3 mad3(Vec3 p, Vec3 d, f32 t) { return v3(p.x + d.x * t, p.y + d.y * t, p.z + d.z * t); }
static f32 clamp01(f32 t) { return t < 0.0F ? 0.0F : t > 1.0F ? 1.0F : t; }

// ref: clUtil::chkCapsuleSphereSameScale (0x8070b158), reached from clSphere::check through clUtil::chkCapsuleSphere when the
// capsule's scale vector is uniform (every hurt part the probe has read: x.brawl.svec). The capsule starts at P = +0x34 (b1)
// along d = +0x0 - +0x34; the sphere's +0x34 is last frame's centre (a0: soCollisionUtil::updateCollision) and it moves by v to
// a1. It is not a segment-to-segment distance: when the sphere at a0 misses, the capsule's point is the one nearest the line the
// sphere moves on, the moving sphere must reach that point within the move, and the depth is measured from it to the move's
// nearest point, so a glancing sweep comes out shallower than the segments' distance says (claim brawl.hit.capsule-sphere:
// hits_dedede_fsmash 365, sp_diddy_lw_trip_mid 350).
f32 brawl_capsule_sphere_depth(Vec3 a0, Vec3 a1, f32 ra, Vec3 b0, Vec3 b1, f32 rb)
{
    f32 rr = ra + rb, rr2 = rr * rr;
    Vec3 P = b1, d = v3_sub(b0, b1), v = v3_sub(a1, a0);
    Vec3 ps = v3_sub(P, a0);
    f32 dd = dot3(d, d);
    // the sphere where it was, against the capsule
    Vec3 q = dd < 1e-5F ? P : mad3(P, d, clamp01(-dot3(d, v3_sub(P, a0)) / dd));
    Vec3 wq = v3_sub(q, a0);
    f32 w2 = dot3(wq, wq);
    if (w2 < rr2) return rr - sm_sqrtf(w2);
    f32 vv = dot3(v, v);
    if (vv < 1e-5F) return -1.0F;
    Vec3 c = P;   // the capsule's point nearest the line the sphere moves on
    f32 c2 = dot3(ps, ps);
    if (dd >= 1e-5F) {
        f32 dv = dot3(d, v), den = dd * vv - dv * dv;
        f32 t = -1.0F;
        if (den < 1e-5F) {
            // (parallel: the axis's point the sphere's start projects to, else the start or the end; getPointLineParamNoClamp)
            t = dot3(v3_sub(a0, P), d) / dd;
            if (t < 0.0F || t > 1.0F) {
                f32 u = dot3(v3_sub(P, a0), v) / vv;
                t = (u >= 0.0F && u <= 1.0F) || t < 0.0F ? 0.0F : 1.0F;
            }
        } else {
            t = (vv * -dot3(ps, d) + dv * dot3(ps, v)) / den;
        }
        if (t > 0.0F) {
            c = t >= 1.0F ? b0 : mad3(P, d, t);
            ps = v3_sub(c, a0);
            c2 = dot3(ps, ps);
        }
    }
    // the moving sphere's first touch of that point must fall within the move
    f32 b = dot3(ps, v), disc = b * b - vv * (c2 - rr2);
    if (disc < 0.0F) return -1.0F;
    f32 s = (b - sm_sqrtf(disc)) / vv;
    if (s < 0.0F || s > 1.0F) return -1.0F;
    Vec3 m = v3_sub(mad3(a0, v, clamp01(b / vv)), c);
    return rr - sm_sqrtf(dot3(m, m));
}

// The closest points of the segments p0 + s (p1 - p0) and q0 + t (q1 - q0), s and t in [0, 1].
static void seg_seg(Vec3 p0, Vec3 p1, Vec3 q0, Vec3 q1, f32 *s_out, f32 *t_out)
{
    Vec3 d1 = v3_sub(p1, p0), d2 = v3_sub(q1, q0), r = v3_sub(p0, q0);
    f32 a = dot3(d1, d1), e = dot3(d2, d2), f = dot3(d2, r), s = 0.0F, t = 0.0F;
    if (a <= 1e-12F && e <= 1e-12F) {
        s = t = 0.0F;
    } else if (a <= 1e-12F) {
        t = clamp01(f / e);
    } else {
        f32 c = dot3(d1, r);
        if (e <= 1e-12F) {
            s = clamp01(-c / a);
        } else {
            f32 b = dot3(d1, d2), den = a * e - b * b;
            s = den > 1e-12F ? clamp01((b * f - c * e) / den) : 0.0F;
            t = (b * s + f) / e;
            if (t < 0.0F) t = 0.0F, s = clamp01(-c / a);
            else if (t > 1.0F) t = 1.0F, s = clamp01((b - c) / a);
        }
    }
    *s_out = s, *t_out = t;
}

// ref: clUtil::chkCapsuleSphereScale (0x8070ba6c), what clUtil::chkCapsuleSphere (0x8070bf18) takes when the capsule's scale vector
// (+0x70..0x78, the bone matrix's axis lengths) is uneven by 0.001 or more: the nearest points of the capsule's axis and the sphere's
// move (clUtil::getLines), their distance in the world and in the bone's space (the inverse of the bone matrix, +0x40), and the
// capsule's radius (its data size) carried to the world along that line: depth = ra + r x world / local - world. Claim
// brawl.hit.capsule-sphere-scale (Ivysaur's head part in his Wait).
static f32 capsule_sphere_depth_scaled(Vec3 a0, Vec3 a1, f32 ra, Vec3 b0, Vec3 b1, f32 r, const f32 inv[9])
{
    f32 s, t;
    seg_seg(b1, b0, a1, a0, &s, &t);
    Vec3 pc = mad3(b1, v3_sub(b0, b1), s), ps = mad3(a1, v3_sub(a0, a1), t), d = v3_sub(pc, ps);
    f32 dw = sm_sqrtf(dot3(d, d));
    if (dw < 1e-5F) return ra < r ? ra : r;   // (the centre on the axis: the game's depth is the smaller of the sphere and the scale, a contact)
    Vec3 l = v3(inv[0] * d.x + inv[3] * d.y + inv[6] * d.z, inv[1] * d.x + inv[4] * d.y + inv[7] * d.z, inv[2] * d.x + inv[5] * d.y + inv[8] * d.z);
    f32 dl = sm_sqrtf(dot3(l, l));
    if (dl < 1e-5F) return ra < r ? ra : r;
    return ra + r * dw / dl - dw;
}

f32 brawl_hurt_depth(const Entity *vic, u32 j, Vec3 wa, Vec3 wb, Vec3 a0, Vec3 a1, f32 ra, f32 rb)
{
    const BrawlExt *x = brawl_cext(vic);
    for (u32 k = 0; k < BRAWL_HNU_MAX && x->hnu_part[k]; k++)
        if (x->hnu_part[k] == j + 1) return capsule_sphere_depth_scaled(a0, a1, ra, wa, wb, vic->hit.hurt[j].radius, x->hnu_inv[k]);
    return brawl_capsule_sphere_depth(a0, a1, ra, wa, wb, rb);
}

bool brawl_sphere_sweep(Vec3 a0, Vec3 a1, f32 ra, Vec3 b0, Vec3 b1, f32 rb)
{
    f32 rr = ra + rb, rr2 = rr * rr;
    Vec3 p = v3_sub(a0, b0), d = v3_sub(v3_sub(a1, a0), v3_sub(b1, b0));
    f32 c = dot3(p, p) - rr2;
    if (c <= 0.0F) return true;   // (last frame's spheres overlap)
    f32 dd = dot3(d, d);
    if (dd < 1e-5F) return false;
    f32 b = dot3(p, d), disc = b * b - dd * c;
    if (disc < 0.0F) return false;
    f32 t = (-b - sm_sqrtf(disc)) / dd;   // (the first touch of the relative path; it must fall within the frame)
    return t >= 0.0F && t <= 1.0F;
}

// The world radius of a hurt part: its data size (clCapsule +0xC) times the model scale, the part's scale vector
// (clCapsule +0x70..0x78) that clCapsule::chkCapsuleScale (0x8070CB54) applies along the contact direction. With the
// shallow-contact rule (BRAWL_HIT_MIN_DEPTH) this is what the probe's contacts fit: hits logged 0.05..0.09 deep in the
// data-size radius land with it, and Pikachu's Skull Bash, which reached a Fox part 0.05 into its scaled radius a frame
// early, is a shallow contact (sp_pikachu_skull_tap). Claim brawl.hit.hurt-radius.
static f32 bone_scale(const Entity *e, const BrawlChar *c)
{
    (void)e;
    return c->model_scale;
}

// The radius a fighter's hitbox is tested with: its own, or under the wide rule (sm_wide.h) grown to the mean axis factor; the stored radius never changes.
f32 brawl_hit_radius(const World *w, const Entity *atk, const Hitbox *hb)
{
    const f32 k = sm_wide_k_of(w->rules.wide);
    return k != 1.0F && atk->kind == SM_KIND_FIGHTER ? sm_wide_radius(k, hb->radius) : hb->radius;
}

static bool test_hurt(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic, const Hurtbox *hu)
{
    const BrawlChar *cv = brawl_char(w, vic);
    // (Mr. Game & Watch's wind boxes sweep from their node on their first frame too, and reach farther than their size says: the probe's 13-wide box touches a head 16.9 away, 15.5 by the sizes; 1.3 is a fit (1.1 is too small, 1.2 misses the second hit), divergence brawl.gnw.wind-reach)
    bool gnw_wind = hb->bone > 0 && (hb->flags & SM_HBF_FLINCHLESS) && atk->kind == SM_KIND_FIGHTER && brawl_char(w, atk)->base.kind == 0x12;
    Vec3 a0 = hb->state == SM_HB_SWEPT || gnw_wind ? hb->pos_prev : hb->pos;
    Vec3 wa = hu->wa, wb = hu->wb;
    if (atk->kind == SM_KIND_FIGHTER && brawl_char(w, atk)->base.kind == 0x0F && vic->kind == SM_KIND_FIGHTER) {   // (Popo's blows see the victim as the last Place left it)
        if (hu->pwa.x != 0.0F || hu->pwa.y != 0.0F || hu->pwb.x != 0.0F || hu->pwb.y != 0.0F) wa = hu->pwa, wb = hu->pwb;
    }
    return brawl_hurt_depth(vic, (u32)(hu - vic->hit.hurt), wa, wb, a0, hb->pos, brawl_hit_radius(w, atk, hb) * (gnw_wind ? 1.3F : 1.0F), hu->radius * bone_scale(vic, cv)) >= BRAWL_HIT_MIN_DEPTH;
}

// A counter's part (BrawlExt.counter) is up as a shield would be; it is met where the hitbox meets its own sphere (Peach, Ike,
// Marth: brawl_special_counter_test; claim brawl.marth.counter-sphere), else where it meets the body
static bool shield_up(World *w, const Entity *vic)
{
    (void)w;
    return vic->hit.shield.active || brawl_cext(vic)->counter;
}

static bool test_shield_or_counter(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic)
{
    if (!brawl_cext(vic)->counter) return brawl_test_shield(w, atk, hb, vic);
    const BrawlChar *cv = brawl_char(w, vic);
    Vec3 a0 = hb->state == SM_HB_SWEPT ? hb->pos_prev : hb->pos;
    f32 reach = brawl_hit_radius(w, atk, hb) * brawl_zelda_reach_scale(atk);
    int sph = brawl_special_counter_test(w, vic, a0, hb->pos, reach);   // (a fighter whose part has its own sphere)
    if (sph >= 0) return sph != 0;
    for (u32 j = 0; j < vic->hit.body.nhurt && j < SM_HURTBOXES; j++) {
        const Hurtbox *hu = &vic->hit.hurt[j];
        if (hu->state == SM_HURT_NONE) break;
        if (hit_test_capsules(a0, hb->pos, reach, hu->wa, hu->wb, hu->radius * bone_scale(vic, cv))) return true;
    }
    return false;
}

bool brawl_test_counter(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic)
{
    return test_shield_or_counter(w, atk, hb, vic);
}

static bool hurt_open(World *w, const Entity *vic)
{
    (void)w;
    // Brawl's statuses: 0 normal, 1 invincible, 2..4 intangible (flashing variants)
    return vic->hit.body.state < 2 && vic->hit.body.timed < 2;
}

// --- staleness ---------------------------------------------------------------------------------------------

// The queue a move stales in: its fighter's (an article's: its credited fighter's).
static const StaleQueue *stale_queue(const World *w, const Entity *atk)
{
    if (atk->kind == SM_KIND_FIGHTER) return &atk->hit.stale;
    s32 c = atk->art.credit;
    // (credited to another game's fighter, a reflect's: its queue is its game's, so fresh)
    return c >= 0 && c < w->nentities && w->entities[c].game == atk->game ? &w->entities[c].hit.stale : NULL;
}

// The fighter's own multiplier of a hitbox's power: Lucario's Aura scales the attacks of element 21 (BRAWL_ELEMENT_AURA) by the fighter's LA-Float 19
// (brawl_ft_lucario.c; claim brawl.lucario.aura-mul). 1 for everything else.
f32 brawl_element_power_mul(const World *w, const Entity *atk, u32 element)
{
    if (atk->kind != SM_KIND_FIGHTER || element != BRAWL_ELEMENT_AURA || brawl_char(w, atk)->base.kind != 0x21) return 1.0F;
    return brawl_cext(atk)->la_float[19];
}
f32 brawl_hit_power_mul(const World *w, const Entity *atk, const Hitbox *h) { return brawl_element_power_mul(w, atk, h->element); }

// Staleness (claim brawl.hit.stale-queue): the attacker's queue of its last BRAWL_STALE_LEN connecting
// moves, newest first, takes (10 - k)% off per entry k that is this move; a move not in it is fresh, x1.05
// (claim brawl.hit.freshness). Articles push their hits (brawl_stale_push) and so do a fighter's own plain status
// attacks (brawl_fighter_move_mul), under different keys (divergence brawl.hit.stale-queue).
f32 brawl_stale_mul(const World *w, const Entity *atk, s32 move)
{
    // a landing attack's hit (Landing_Attack_Air, 0x18) is neither fresh nor stale: the probe's Bowser dair landing hit deals its 2 as it is
    // (claim brawl.hit.landing-unstaled)
    // ... and neither is the Z-air's (AirCatch, 0x7F): Link's and Toon Link's first hit of a match deals its 4 as it is (claim brawl.hit.zair-unstaled)
    if (move == 0x18 || move == (s32)(0x10000u | 0x18u) || move == 0x7F || move == (s32)(0x10000u | 0x7Fu)) return 1.0F;
    const StaleQueue *q = move >= 0 ? stale_queue(w, atk) : NULL;
    f32 fresh = sm_param_f(SM_P_BRAWL_STALE_FRESH, SM_PARAM_COMMON, w->tick);
    if (!q) return fresh;
    f32 mul = 1.0F;
    bool found = false;
    for (u32 k = 0; k < BRAWL_STALE_LEN; k++) {
        const StaleEntry *s = &q->e[(q->next + BRAWL_STALE_LEN - 1 - k) % BRAWL_STALE_LEN];
        if (s->instance == 0 || s->move != move) continue;
        mul -= (f32)(10 - (s32)k) / 100.0F;
        found = true;
    }
    return found ? mul : fresh;
}

// ref: ftLogTransactor::resetLogActionInfo (0x808E0E48): an attack starting (a new Attack_Serial_Id) takes its
// power multiplier from the queue then (ftLogPatternModule::getPowerMul: -(10 - k)% per older entry of the
// same log id, else the freshness bonus), and keeps it for its whole run (the probe: Fox's lasers re-fired by
// 0C 1C each take the queue as it was at their loop's start, tests/brawl/proj_laser_repeat; claim
// brawl.hit.stale-at-start). Articles take it when they are made; a fighter's own hitboxes still read at the hit.
void brawl_pow_mul_reset_ex(World *w, Entity *e, bool forced)
{
    BrawlExt *x = brawl_ext(e);
    u8 id;
    bool force;
    // a ported fighter's status with an attack log (ref: ftLogTransactor::notifyEventChangeStatus 0x808E0BE0): a new
    // attack when the id changes or the status forces it, else the attack goes on (claim brawl.hit.log-id)
    x->pow_own = 0;
    // a plain attack ends with its hitboxes: a status entered with none up starts afresh; one that keeps the last status's hitboxes (Sheik's Chain
    // from 0x113 into 0x11A) and a 0C 1C go on with it (the probe's chain re-hits Fox fresh, sp_sheik_chain_near)
    if (!forced) {
        bool up = false;
        for (u32 i = 0; i < SM_HITBOXES; i++) up = up || e->hit.hb[i].state != SM_HB_OFF;
        if (!up) x->pow_hit = 0.0F;
    }
    if (brawl_special_log(w, e, x->status, &id, &force)) {
        if (id != x->log_id || force) {
            x->log_id = id;
            x->pow_mul = brawl_stale_mul(w, e, (s32)(0x20000u | id));
        }
        return;
    }
    x->log_id = 0;
    // The climbers share the log of one entry (ftLogTransactor is the entry's): an attack status with the kind and id the entry's log
    // already holds and no new-attack bit is the same attack, so Nana starting her tilt under Popo's keeps her own pattern (1.0
    // before any attack of hers) instead of reading the freshness (the probe: Nana's ftilt after Popo's deals 7.0 of 7; claim
    // brawl.nana.shared-log). ref: ftLogTransactor::resetLogActionInfo (0x808E0E48)
    u8 kk = brawl_char(w, e)->base.kind;
    if ((kk == 0x0F || kk == 0x10) && x->status >= 0 && (u32)x->status < brawl_char(w, e)->nactions && brawl_char(w, e)->ft_status) {
        u32 sd = brawl_char(w, e)->ft_status[x->status][0];   // (word 0 of ftStatusData: bits 6-9 the log kind, 10-17 its id, 18 the new-attack bit)
        if (x->pow_mul == 0.0F) x->pow_mul = 1.0F;   // (the pattern's initial value, soParamCustomizeModuleImpl: 1.0)
        u32 kind = (sd >> 6) & 15, lid = (sd >> 10) & 255;
        bool force = forced || ((sd >> 18) & 1);
        Entity *own = e;
        if (kk == 0x10) {
            Entity *l = player_active(w, e->fighter.port);
            if (l && l != e && l->kind == SM_KIND_FIGHTER) own = l;
        }
        BrawlExt *ox = brawl_ext(own);
        if (kind != 1) {
            bool same = ox->log_kind == kind && ox->log_cur == lid;
            if (!same) { ox->log_kind = (u8)kind; ox->log_cur = (u8)lid; x->pow_mul = 1.0F; }
            if (kind == 2) {
                if (!same || force) x->pow_mul = brawl_stale_mul(w, e, (s32)(0x10000u | (u32)x->status));
                x->pow_own = 1;
            }
        }
        return;
    }
    x->pow_mul = brawl_stale_mul(w, e, (s32)(0x10000u | (u32)x->status));
}

void brawl_pow_mul_reset(World *w, Entity *e) { brawl_pow_mul_reset_ex(w, e, false); }

// A fighter's own hitbox of a plain status attack (its move the status, not a log id): the attack's staleness is read once and the
// move goes into the queue on its first connecting hit, so the attack's later hits (a multi-hit, a second victim) deal the same and
// the next use of the move is staler (the probe: Zero Suit Samus's down smash again and again on Fox deals 11.55, 9.9, 8.91, 8.03 ...;
// claim brawl.hit.stale-own). `push` is a hit on a fighter's hurtbox; a shield, a clank or a look ahead only reads.
f32 brawl_fighter_move_mul(World *w, Entity *atk, const Hitbox *h, bool push)
{
    // (and a landing attack's hit, Landing_Attack_Air: neither fresh nor stale, brawl_stale_mul)
    if (atk->kind != SM_KIND_FIGHTER || h->move < 0 || ((u32)h->move & 0x30000u) || h->move == 0x18 || h->move == 0x7F) return brawl_stale_mul(w, atk, h->move);
    BrawlExt *x = brawl_ext(atk);
    if (x->pow_hit > 0.0F) return x->pow_hit;
    // the move: the status and its subaction (the jab's three hits are one status, Attack, and three moves: the probes' second jabs deal
    // the fresh 1.05; the attack logs' ids aren't read for the common statuses). The attack lasts while its hitboxes do (brawl_pow_mul_reset_ex):
    // a subaction change within it is the same attack (Sheik's Chain hits Fox fresh again from its loop, sp_sheik_chain_near), so a jab's
    // second and third hits read and keep the first's multiplier and don't push (divergence brawl.hit.stale-queue)
    s32 key = (s32)(0x40000000u | ((u32)(x->motion & 0xFFF) << 16) | ((u32)h->move & 0xFFFFu));
    f32 m = brawl_stale_mul(w, atk, key);
    if (push) {
        x->pow_hit = m;
        brawl_stale_push(w, atk, key);
    }
    return m;
}

void brawl_stale_push(World *w, const Entity *atk, s32 move)
{
    s32 c = atk->kind == SM_KIND_FIGHTER ? entity_index(w, atk) : atk->art.credit;
    if (c < 0 || c >= w->nentities || w->entities[c].game != atk->game) return;
    StaleQueue *q = &w->entities[c].hit.stale;
    q->e[q->next % BRAWL_STALE_LEN] = (StaleEntry){ move, 1 };
    q->next = (u8)((q->next + 1) % BRAWL_STALE_LEN);
}

// --- resolve -----------------------------------------------------------------------------------------------

// The victim's side: the first hit this frame (log order) becomes the damage.
// ref: soDamageModuleImpl::notifyEventCollisionHit (0x8076981C: the damage as applied, f1) and
// notifyEventCollisionHit2nd (0x80769D10: the knockback), soDamageTransactorActor::onDamage ->
// setupDamageStatusNormal (0x8076CBC8: hitstun, level, angle, launch, hitlag, the reaction status)
// ref: soDamageModuleImpl::getDamageLr (0x807699AC): the side a hit sends from, by the attack's lr kind (its data +0x38
// bits 10-12; 06 15's angle flipping, Hitbox.part here): 0 the attacker's position, 1 its movement (its summed speed's
// x; at rest its position), 3 against its facing, 4 along it, 5 the hitbox's position; 6 and 7 none (2, a value the
// caller passes, isn't read: the position). The probe: Drill Rush (kind 1) hits Fox from the right while Meta Knight
// has drilled past him (sp_metaknight_drill_hit tick 328; claim brawl.hit.lr-kind).
f32 brawl_damage_lr(const Entity *atk, const Entity *e, const Hitbox *hb)
{
    f32 ax = atk->posture.pos.x;
    // R.O.B.'s Robo Beam is 20 units a frame: the side it sends from is its place before this frame's step (the probe, sp_rob_beam_hit: a beam that
    // has passed the victim still sends it on along its flight; claim brawl.rob.beam-lr)
    if (atk->kind != SM_KIND_FIGHTER && brawl_is_article(atk) && brawl_cart(atk)->code == BRAWL_ARTC_RBEAM) ax = atk->posture.pos_prev.x;
    switch (atk->kind == SM_KIND_FIGHTER ? hb->part : 0) {
    case 1: {
        const BrawlExt *x = brawl_cext(atk);
        f32 v = 0.0F;
        for (int i = 0; i < BRAWL_KE_COUNT; i++)
            if ((x->en_on >> i) & 1) v += x->en[i].speed[0];
        if (v != 0.0F) return v > 0.0F ? -1.0F : 1.0F;
        break;
    }
    case 3: return -(f32)atk->posture.facing;
    case 4: return (f32)atk->posture.facing;
    case 5: ax = hb->pos.x; break;
    case 6:
    case 7: return 0.0F;
    default: break;
    }
    return e->posture.pos.x > ax ? -1.0F : 1.0F;
}

// Mario's Cape (a hitbox of element 7, the cape effect; claim brawl.mario.cape-hit, observed on a grounded dummy in Wait):
// the damage is added and the victim stays in its status: the hitlag freezes it (the stop module's counter reads 0 on the
// victim, cape_hide), its damage energy takes a launch of knockback 75 (speed 75 x IC 2010) along the hitbox's angle away
// from the attacker (x only on the ground), and it turns round by the cape table (8 steps, the facing flips at 113 degrees: 3
// frames in); the motion restarts when the freeze ends.
// The other statuses' reaction isn't traced (divergence brawl.mario.cape-reaction).
static void cape_hit(World *w, Entity *e, Entity *atk, const HitEvent *hev, const Hitbox *hb)
{
    BrawlExt *x = brawl_ext(e);
    e->fighter.percent += hev->damage;
    f32 away = e->posture.pos.x >= atk->posture.pos.x ? 1.0F : -1.0F;
    f32 speed = 75.0F * brawl_ic_basic_f(w, e, 2010), s, co;
    brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(0.017453292F * (f32)hb->angle), &s, &co);
    f32 vx = (-away) * (speed * co), vy = speed * s;
    f32 brake = brawl_ic_basic_f(w, e, 3004) * brawl_ic_basic_f(w, e, 3293);
    if (e->situation == SM_GROUND) brawl_energy_reset(e, BRAWL_KE_DAMAGE, 1, vx, 0.0F, brake);
    else brawl_energy_reset(e, BRAWL_KE_DAMAGE, 2, vx, vy, brake);
    s32 hitlag = brawl_hitlag(w, e, hev->damage, brawl_hitlag_mul(w, e, hb));
    e->fighter.hitlag = hitlag;   // (no damage event: the probe's setupDamageStatus isn't called; the attacker's hitlag is its hit's)
    x->cape_hide = hitlag > 0;
    x->ik_w[0] = x->ik_w[1] = 0.0F;   // (a fighter hit into hitlag shows its bare pose: brawl_slope.c)
    brawl_turn_set(e, 2);
}

// The point a hit seems to land: the point of the hitbox's sphere nearest the hurtbox it met (the capsule's nearest point where the
// game placed one, else the part's position). Cosmetic (BRAWL_EV_HIT_FX); the game's own is the collision point the hit report carries.
static Vec3 hit_point(const Hitbox *hb, const Hurtbox *hu)
{
    Vec3 c = hb->pos, t = hu ? hu->pos : c;
    if (hu && (hu->wa.x != 0.0F || hu->wa.y != 0.0F || hu->wb.x != 0.0F || hu->wb.y != 0.0F)) {
        Vec3 a = hu->wa, b = hu->wb, ab = { b.x - a.x, b.y - a.y, b.z - a.z };
        f32 l2 = ab.x * ab.x + ab.y * ab.y + ab.z * ab.z, s = 0.0F;
        if (l2 > 1e-9F) s = ((c.x - a.x) * ab.x + (c.y - a.y) * ab.y + (c.z - a.z) * ab.z) / l2;
        s = s < 0.0F ? 0.0F : s > 1.0F ? 1.0F : s;
        t = (Vec3){ a.x + ab.x * s, a.y + ab.y * s, a.z + ab.z * s };
    }
    Vec3 d = { t.x - c.x, t.y - c.y, t.z - c.z };
    f32 l = sm_sqrtf(d.x * d.x + d.y * d.y + d.z * d.z), r = hb->radius > 0.0F ? hb->radius : 0.0F;
    if (l < 1e-6F) return c;
    f32 k = (r < l ? r : l) / l;
    return (Vec3){ c.x + d.x * k, c.y + d.y * k, c.z + d.z * k };
}

// The victim-side effects of a hit (BRAWL_EV_HIT_FX, brawl_hitfx.h): the hit spark by the hitbox's element, the body effect, the shake and
// the camera quake the game requests at damage time. ref: ftDamageEffectorImpl::reqShake (0x8085BB54), reqQuake (0x8085BFEC).
static void hit_fx(World *w, Entity *e, const HitEvent *hev, const Hitbox *hb, f32 damage, f32 knockback, f32 lr, s32 hitlag, u32 level, bool airborne,
                   bool noreact, bool armor, u32 mode_flags)
{
    const Hurtbox *hu = hev->other >= 0 && hev->other < SM_HURTBOXES ? &e->hit.hurt[hev->other] : NULL;
    Vec3 p = hit_point(hb, hu);
    u32 a[BHF_NARGS];
    memset(a, 0, sizeof a);
    u32 el = (u32)hb->element & 31;
    // a grounded victim put to sleep (or already asleep) gets no spark, body script or shake: the Song's hits made none in the probe (sp_purin_sing; the
    // victim's own Damage_Song start asks for common script 30). Claim brawl.fx.sleep-hit
    if (el == BRAWL_ELEMENT_SLEEP && e->situation == SM_GROUND) return;
    a[BHF_ELEM] = el;
    f32 v[7] = { p.x, p.y, p.z, damage, knockback, lr, (f32)hb->angle };   // BHF_POS .. BHF_ANGLE
    memcpy(&a[BHF_POS], v, sizeof v);
    a[BHF_HITLAG] = (u32)hitlag;
    a[BHF_LEVEL] = level;
    a[BHF_FLAGS] = mode_flags | (noreact ? BHF_F_NOREACT : 0u) | (armor ? BHF_F_ARMOR : 0u) | (e->situation != SM_GROUND ? BHF_F_VICTIM_AIR : 0u);   // (the victim's situation as the hit lands)
    a[BHF_ATTACKER] = (u32)hev->attacker;
    // a Sheik needle's hit makes no spark in the game (probe sp_sheik_needle_throw: the body script, the shake and the needle's EraseSmoke only; claim brawl.sheik.needle-hit-fx)
    // nor does a Pikmin's clinging bite (a hit of no knockback; the thrown red one's PtcPikminHitRed stands for it: probe sp_olimar_throw, claim brawl.pikmin.cling-fx)
    const bool no_spark = hev->attacker >= 0 && brawl_is_article(&w->entities[hev->attacker]) &&
                          (brawl_cart(&w->entities[hev->attacker])->code == BRAWL_ARTC_SNEEDLE || (brawl_cart(&w->entities[hev->attacker])->code == BRAWL_ARTC_PIKMIN && (brawl_cart(&w->entities[hev->attacker])->status == 23 || brawl_cart(&w->entities[hev->attacker])->status == 24)));
    if (!noreact && !armor) {
        // the shake: not for electric hits (only in Down_Damage; divergence brawl.fx.hit-shake) nor freezing ones; a paralyzing hit's is its hitlag
        if (el != 3 && el != 4 && hitlag > 0 && !(mode_flags & BHF_F_HELD)) {   // (a hit with no hitlag, Wario's Waft, does not shake: probe sp_wario_waft_hit; a held fighter's hit does not; a throw shakes only when its victim is in hitlag, Lucas's down throw: probe hits_lucas_dthrow)
            f32 s = (f32)hitlag * brawl_ic_basic_f(w, e, 2021) + brawl_ic_basic_f(w, e, 2022);
            a[BHF_SHAKE] = el == 20 ? (u32)hitlag : (u32)(s32)s;
        }
        // the camera quake: a level 3 hit that leaves the fighter in the air, by its knockback
        if (level == 3 && airborne && !(mode_flags & BHF_F_HELD)) {
            if (knockback >= brawl_ic_basic_f(w, e, 2036)) a[BHF_QUAKE] = 2;
            else if (knockback >= brawl_ic_basic_f(w, e, 2035)) a[BHF_QUAKE] = 1;
        }
    }
    if (no_spark) a[BHF_FLAGS] |= BHF_F_THROW;   // (after the shake is decided: the flag only drops the spark spawns)
    sim_emit(w, e, BRAWL_EV_HIT_FX, a, BHF_NARGS);
}

static void resolve_hit(World *w, Entity *e, HitCtx *c)
{
    if (e->kind != SM_KIND_FIGHTER || !c->nhits) return;
    // the first contact hit (a throw's hit, logged with no hitbox, was resolved when it was dealt);
    // of several attackers' the lower port's, or the tiebreak rule's draw (hit_first_contact)
    s8 me = (s8)entity_index(w, e);
    s32 hi = hit_first_contact(w, me, SM_HEV_HIT, (u32)c->first_hit, true);
    if (hi < 0) return;
    const HitEvent *hev = &w->hitlog.ev[hi];
    // A fighter's own attack and one of its weapons landing on the same tick (Ness's bat and the fireball it just turned): the fighter's attack is the
    // reaction (the probe logs it first and its damage event is the bat's), and every other weapon of that fighter that hit takes its damage too (below;
    // xr_mario_fireball__ness_bat 317: 25.2 + 7.875; claim brawl.hit.fighter-and-weapon)
    if (hev->owner >= 0 && hev->attacker != hev->owner) {
        for (u32 j = 0; j < w->hitlog.n; j++) {
            const HitEvent *o = &w->hitlog.ev[j];
            if (o->kind == SM_HEV_HIT && o->victim == me && o->hitbox >= 0 && o->attacker == hev->owner) { hi = (s32)j; hev = o; break; }
        }
    }
    Entity *atk = &w->entities[hev->attacker];
    const Entity *hev_owner = hev->owner >= 0 ? &w->entities[hev->owner] : NULL;
    // (the same-tick sums the rules below model for their own pairs; the general one is for the rest)
    const bool own_sum = !(atk->kind == SM_KIND_FIGHTER && brawl_kirby_copy_code_kind(w, atk) == 0x12) &&
                         !(hev_owner && hev_owner->kind == SM_KIND_FIGHTER && brawl_char(w, hev_owner)->base.kind == 0x19) &&
                         !(brawl_is_article(atk) && brawl_cart(atk)->code == BRAWL_ARTC_PSTONE);
    // The food Chef's script made in this tick lands on the fighter its pan hit: both hits' damage is taken, the reaction is the first one's from the percent after both
    // (the probe: 5.25 + 4.2 on Fox, the pan's launch with the knockback of 9.45%; claim brawl.gnw.food-order)
    if (atk->kind == SM_KIND_FIGHTER && brawl_kirby_copy_code_kind(w, atk) == 0x12) {   // (Kirby's Chef too)
        for (u32 j = 0; j < w->hitlog.n; j++) {
            const HitEvent *o = &w->hitlog.ev[j];
            if ((s32)j == hi || o->kind != SM_HEV_HIT || o->victim != me || o->hitbox < 0 || o->attacker < 0) continue;
            const Entity *oa = &w->entities[o->attacker];
            if (brawl_is_article(oa) && brawl_cart(oa)->code == BRAWL_ARTC_GFOOD && oa->art.credit == hev->attacker) e->fighter.percent += o->damage;
        }
    }
    // Olimar's jab finisher (two hitboxes) and down smash (a Pikmin on each side) hit twice in one tick: every distinct hitbox's damage is taken, the reaction is the
    // first one's from the percent after all (the probe: 5.25 + 5.25 and 13.65 + 11.55 on Fox; claim brawl.pikmin.multi-hit). The same hitbox on another part is the
    // same hit (brawl.hit.multi-part-log)
    s32 extra_j[8], nextra = 0;   // (the other hits' log entries: each makes its own spark, brawl_hit_extra_sparks)
    {
        const Entity *owner = hev->owner >= 0 ? &w->entities[hev->owner] : NULL;
        if (owner && owner->kind == SM_KIND_FIGHTER && brawl_char(w, owner)->base.kind == 0x19) {
            s32 seen_item[8], seen_hb[8], ns = 0;
            seen_item[ns] = hev->game[BRAWL_EV_ITEM];
            seen_hb[ns++] = hev->hitbox;
            for (u32 j = 0; j < w->hitlog.n; j++) {
                const HitEvent *o = &w->hitlog.ev[j];
                if ((s32)j == hi || o->kind != SM_HEV_HIT || o->victim != me || o->hitbox < 0 || o->owner != hev->owner) continue;
                bool dup = false;
                for (s32 k = 0; k < ns; k++) dup = dup || (seen_item[k] == o->game[BRAWL_EV_ITEM] && seen_hb[k] == o->hitbox);
                if (dup || ns >= 8) continue;
                seen_item[ns] = o->game[BRAWL_EV_ITEM];
                seen_hb[ns++] = o->hitbox;
                if (nextra < 8) extra_j[nextra++] = (s32)j;
                e->fighter.percent += o->damage;
            }
        }
    }
    // Charizard's Rock Smash throws its first stones together: two stones landing on the same tick both deal their damage, and the reaction is the first one's from
    // the percent after both (the probe: 5.25 + 5.25 on Fox, one damage event with the knockback of 10.5% more; claim brawl.charizard.stones)
    if (brawl_is_article(atk) && brawl_cart(atk)->code == BRAWL_ARTC_PSTONE) {
        for (u32 j = 0; j < w->hitlog.n; j++) {
            const HitEvent *o = &w->hitlog.ev[j];
            if ((s32)j == hi || o->kind != SM_HEV_HIT || o->victim != me || o->hitbox < 0 || o->attacker < 0) continue;
            const Entity *oa = &w->entities[o->attacker];
            if (brawl_is_article(oa) && brawl_cart(oa)->code == BRAWL_ARTC_PSTONE && oa->art.credit == atk->art.credit) e->fighter.percent += o->damage;
        }
    }
    // the general rule: each other attacker of the same fighter (one hit per attacker: its other parts and hitboxes touched are the same hit,
    // brawl.hit.multi-part-log) adds its damage and makes its own spark
    if (own_sum && hev->owner >= 0) {
        s32 seen[8], ns = 0;
        seen[ns++] = hev->attacker;
        for (u32 j = 0; j < w->hitlog.n; j++) {
            const HitEvent *o = &w->hitlog.ev[j];
            if ((s32)j == hi || o->kind != SM_HEV_HIT || o->victim != me || o->hitbox < 0 || o->attacker < 0 || o->owner != hev->owner) continue;
            bool dup = false;
            for (s32 k = 0; k < ns; k++) dup = dup || seen[k] == o->attacker;
            if (dup || ns >= 8) continue;
            seen[ns++] = o->attacker;
            if (nextra < 8) extra_j[nextra++] = (s32)j;
            e->fighter.percent += o->damage;
        }
    }
    // a contact across the boundary (sm_xhit.h) is read from its XHit, never from the attacker
    Hitbox tmp;
    const XHit *xh = xg_get(w, hev->xg);
    if (xh) brawl_xg_decode(xh, &tmp);
    const Hitbox *hb = xh ? &tmp : &atk->hit.hb[hev->hitbox];
    // the hit's sound (cosmetic): another game's hit sounds as its own game plays it (crossgame.md §2.13)
    if (xh && xh->game != SM_GAME_BRAWL) xg_sound_hit(w, e, xh);
    else brawl_sound_hit(w, e, hev->attacker, hb->game, hev->damage);
    BrawlDamage d;
    memset(&d, 0, sizeof d);
    d.attacker = hev->attacker;
    d.hurtbox = hev->other;
    d.damage = hev->damage;
    // A frozen victim (Ice, brawl_ice.c): its damage is taken times IC 3340 (below) and the hit takes IC 3347 x that off the ice's clatter (the fire element melts it)
    const f32 raw_damage = d.damage;   // (the formula's d and the attacker's hitlag use the hit's own damage, the percent and the victim's hitlag the taken one: the probe's smash on the frozen)
    d.damage *= brawl_ice_damage_mul(w, e);
    brawl_ice_check_damage(w, e, hb->element, d.damage);
    // the formula's d: the power as dealt; another game's hit brings its own (Melee's unstaled damage)
    // (Link's Gale Boomerang pull, a set knockback of no damage, is 2% stronger in the probe: wkb 60 and 70 on a Fox of weight 80, 67.19 and
    // 75.12 for the formula's 66.22 and 74.0; fitted, claim brawl.kb.zero-damage-set; a FLUDD push of the same kind matches the formula)
    f32 set_mul = !xh && hb->damage == 0.0F && brawl_is_article(atk) && brawl_cart(atk)->code == BRAWL_ARTC_BOOMERANG ? 1.02008F : 1.0F;
    // (Kirby's Inhale pull, a zero-damage set knockback of 20, takes the same 2%: 0.999457 on Fox; claim brawl.kb.zero-damage-set)
    if (!xh && hb->damage == 0.0F && hb->wkb != 0.0F && atk->kind == SM_KIND_FIGHTER && brawl_char(w, atk)->base.kind == 0x05) set_mul = 1.02008F;
    if (!xh && hb->damage == 0.0F && atk->kind == SM_KIND_FIGHTER && brawl_char(w, atk)->base.kind == 0x20) set_mul = 1.02008F;
    // (Sheik's Vanish blast, wkb 62 and no base knockback: the probe's push is 1.0316 where the formula gives 1.0167, a factor 1.01468; fitted, claim brawl.kb.zero-damage-set)
    if (!xh && hb->damage == 0.0F && hb->wkb != 0.0F && atk->kind == SM_KIND_FIGHTER && brawl_char(w, atk)->base.kind == 0x0E) set_mul = 1.01468F;
    if (!xh && hb->damage == 0.0F && hb->wkb != 0.0F && atk->kind == SM_KIND_FIGHTER && brawl_char(w, atk)->base.kind == 0x12) set_mul = 1.01681F;   // (Mr. Game & Watch's Fire rescuers' push, wkb 120: 0.8913 against the formula's 0.8765 on Fox; fitted, divergence brawl.gnw.push-mul)
    // (Dedede's Inhale wind above: wkb 10/30/50 give the probe's 27.52/43.39/59.25)
    d.knockback = brawl_knockback_set(w, e, e->fighter.percent + d.damage, xh ? xh->kb_damage : raw_damage, hb, set_mul);
    if (hb->element == BRAWL_ELEMENT_CAPE) {
        cape_hit(w, e, atk, hev, hb);
        return;
    }
    // A hit with no reaction (knockback 0: Fox's bullet) only adds its damage: no damage status, no hitlag
    // on either side, the damage log untouched (the probe: the dummy stays in Wait, setupDamageStatus
    // isn't called; claim brawl.hit.no-reaction).
    if (d.knockback == 0.0F) {
        hit_fx(w, e, hev, hb, d.damage, 0.0F, 1.0F, 0, 0, false, true, false, 0);
        e->fighter.percent += d.damage;
        return;
    }
    // A hit on the fighter its attacker holds (Link's throws swing a sword at it before the throw is applied) only adds its damage:
    // the victim stays held, in Capture_Thrown, and the Throw Applier launches it (the probe: Link's up throw, a hit of 5.25 at
    // frame 25 and the throw's 2.1 at 27; claim brawl.grab.held-hit)
    // (Olimar's Pikmin that holds hits for him: its pummel is his)
    const Entity *holder = atk->kind == SM_KIND_FIGHTER ? atk : brawl_is_article(atk) && brawl_cart(atk)->code == BRAWL_ARTC_PIKMIN && hev->owner >= 0 ? &w->entities[hev->owner] : NULL;
    if (holder && holder->kind == SM_KIND_FIGHTER && brawl_cext(e)->captured_by == (s8)entity_index(w, holder)) {
        e->fighter.percent += d.damage;
        d.hitlag = (hb->flags & SM_HBF_NO_HITLAG) ? 0 : brawl_hitlag(w, e, d.damage, brawl_hitlag_mul(w, e, hb));
        // a pummel: Capture_Damage (0x3F) plays over the hold and returns to Capture_Wait (claim brawl.grab.held-hit)
        if (brawl_cext(e)->status == BST_CAPTURE_WAIT) brawl_change_status(w, e, 0x3F);
        else if (brawl_cext(e)->status == 0x108) brawl_change_status(w, e, 0x109);   // (Yoshi's tongue: Capture_Wait_Yoshi -> Capture_Damage_Yoshi)
        if (brawl_cext(holder)->status != 0x3A || atk->kind != SM_KIND_FIGHTER)   // (a Pikmin's pummel is the held hit of the Dark Dive: its element's spark and body script, probe hits_pikmin_fthrow: HitFire and script 5)  // (not a pummel (Catch_Attack): a hit before the throw, Falcon's, or Dark Dive's clung hits: the spark and the damage body script, no shake: probe)
            hit_fx(w, e, hev, hb, d.damage, d.knockback, 1.0F, 0, (u32)brawl_damage_level(w, e, d.knockback * brawl_ic_basic_f(w, e, 2002)), false, false, false, BHF_F_HELD);
        else
            hit_fx(w, e, hev, hb, d.damage, 0.0F, 1.0F, 0, 0, false, true, false, 0);   // (the pummel's spark: HitNormalA + ShockWave, no body script)
        if (d.hitlag > 0) e->fighter.hitlag = d.hitlag;   // (it freezes like any victim: the probe's anim frame holds)
        return;
    }
    d.knockback *= brawl_ice_reaction_mul(w, e);
    d.hitstun = d.knockback * brawl_ic_basic_f(w, e, 2002);
    d.level = (u8)brawl_damage_level(w, e, d.hitstun);
    d.angle = brawl_damage_angle(w, e, d.knockback, hb->angle, e->situation != SM_GROUND);
    // ref: setupDamageStatusNormal: an ice hit at level 2 or more freezes the victim at level 2, launched along the bisector of its angle and up; a frozen
    // victim stays frozen whatever hits it (the knockback times IC 3341 above: Damage.setReactionMul2nd)
    {
        f32 ia = brawl_ice_angle(w, e, hb->element, d.level, d.angle);
        if (ia >= 0.0F) {
            d.angle = ia;
            d.level = 2;
            d.flags |= BRAWL_DMG_ICE;
        }
    }
    // the damage's lr: toward the attacker (Lr_Check_Pos, soDamageModuleImpl::getDamageLr)
    // (an article: the way it flies, brawl_art_damage_lr)
    f32 alr = xh ? 0.0F : brawl_art_damage_lr(w, atk, e);
    d.lr = xh ? xh->dir : alr != 0.0F ? alr : brawl_damage_lr(atk, e, hb);
    f32 speed = d.knockback * brawl_ic_basic_f(w, e, 2010);
    // The autolink angles (363, 365; ref: soDamageUtil::getDamageAngle 0x8076B508): the angle of the attacker's
    // speed (its energies summed) as seen from the damage's side; 365 launches at that very speed
    // (soDamageTransactorActor::setupDamageStatusNormal 0x8076CBC8: the damage's +0x8C, no airborne correction).
    // The probe: Meta Knight's Drill Rush, 365, carries Fox along at the drill's speed (claim brawl.hit.autolink).
    Vec2 av = { 0.0F, 0.0F };
    bool autolink = !xh && (hb->angle == 363 || hb->angle == 365);
    if (autolink && atk->kind == SM_KIND_FIGHTER) {
        const BrawlExt *ax = brawl_cext(atk);
        for (int i = 0; i < BRAWL_KE_COUNT; i++)
            if ((ax->en_on >> i) & 1) av.x += ax->en[i].speed[0], av.y += ax->en[i].speed[1];
    }
    if (autolink) {
        f32 vx = av.x * -d.lr;
        d.angle = 0.0F;
        if (av.x * av.x + av.y * av.y > 1.17549435e-38F) {
            f32 deg = BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(av.y, vx)) * 57.29578F;
            if (deg < 0.0F) deg += 360.0F;
            d.angle = 0.017453292F * deg;
        }
    }
    f32 s, co;
    brawl_sincos_rad(d.angle, &s, &co);   // (libm's, not the table: setupDamageStatusNormal; claim brawl.damage.launch-libm)
    d.launch = (Vec2){ (-d.lr) * (speed * co), speed * s };
    brawl_ground_bounce(w, e, &d);
    if (autolink && hb->angle == 365) {
        d.launch = av;
        d.flags |= BRAWL_DMG_365;   // (the log's +0x45 bit 1: the damage kinetics halve the speed later; brawl_status.c)
    }
    // A meteor (the log's +0x45 bit 3): the hitbox's own angle inside IC 22001..22002 (230..310), never 361; the damage status then
    // arms the meteor cancel (brawl_damage.c). ref: soDamageUtilActor::checkDamageMeteor (0x8076DEE0), called by
    // soDamageTransactorActor::setupDamageStatusNormal (0x8076CBC8) on the hit's angle [+0x50]. The bounds answer
    // rule.meteor_cancel.angle_min / _max through the IC read (brawl_tune.c).
    if (hb->angle != 361 && (s32)hb->angle >= brawl_ic_basic_i(w, e, 22001) && (s32)hb->angle <= brawl_ic_basic_i(w, e, 22002)) d.flags |= BRAWL_DMG_METEOR;
    d.hitlag = (hb->flags & SM_HBF_NO_HITLAG) ? 0 : brawl_hitlag(w, e, d.damage, brawl_hitlag_mul(w, e, hb));
    s32 atk_hitlag = atk->kind == SM_KIND_FIGHTER && !xh && brawl_special_no_attacker_stop(w, atk) ? 0 : raw_damage != d.damage && !(hb->flags & SM_HBF_NO_HITLAG) ? brawl_hitlag(w, e, raw_damage, brawl_hitlag_mul(w, e, hb)) : d.hitlag;
    // A paralyzing hit (element 20: Zero Suit Samus's Paralyzer): the victim's shake lasts floor(min(IC 2029, (IC 2031 + damage x IC 2019) x
    // knockback x IC 2030 x the hitbox's hitlag multiplier)) frames, played as an electric hit's (claim brawl.zss.paralyze)
    // ref: soDamageUtilActor::getDamageHitStopFrame (0x8076E328), the victim's branch for element 20
    if (hb->element == BRAWL_ELEMENT_PARALYZE && !(hb->flags & SM_HBF_NO_HITLAG)) {
        f32 f = (brawl_ic_basic_f(w, e, 2031) + d.damage * brawl_ic_basic_f(w, e, 2019)) *
                (d.knockback * (hb->hitlag_mul * brawl_ic_basic_f(w, e, 2030)));
        f32 mx = brawl_ic_basic_f(w, e, 2029);
        d.hitlag = d.damage > 0.0F ? (s32)(f > mx ? mx : f) : 0;
    }
    // (the attacker of a paralyzing hit isn't stopped: her down smash's hit, hits_zss_dtilt; claim brawl.zss.paralyze-attacker)
    if (hb->element == BRAWL_ELEMENT_PARALYZE) atk_hitlag = 0;
    // Crouch cancel: Brawl's only crouch term is the victim's hitlag times IC 3171 (0.67) in Squat / SquatWait, truncated; the
    // knockback is a standing fighter's (claim brawl.hit.squat-hitlag; hits_crouch_cancel: 7 frames standing, 4 crouched).
    // ref: soDamageTransactorActor::setupDamageStatusNormal (0x8076CBC8) x ftDamageTransactorImpl::getHitStopMul (0x8085C36C)
    if (e->kind == SM_KIND_FIGHTER && (brawl_cext(e)->status == BST_SQUAT || brawl_cext(e)->status == BST_SQUAT_WAIT)) {
        f32 m = brawl_ic_basic_f(w, e, 3171);
        if (m != 1.0F) d.hitlag = (s32)((f32)d.hitlag * m);
    }
    if (hb->flags & SM_HBF_NO_HITLAG) d.flags |= BRAWL_DMG_NO_HITLAG;
    // A flinchless hitbox (the special flags' bit 31: F.L.U.D.D.'s water, a windbox) pushes without a damage status (claim
    // brawl.hit.flinchless; the probe: the dummy stays in Wait with the damage energy at the launch's x and the damage log
    // untouched): the damage is added, the launch goes into the damage energy (the ground one holds y at 0), and the hitlag, if
    // the hit has any, freezes the victim.
    if (hb->flags & SM_HBF_FLINCHLESS) {
        e->fighter.percent += d.damage;
        f32 brake = brawl_ic_basic_f(w, e, 3004) * brawl_ic_basic_f(w, e, 3293);
        if (e->situation == SM_GROUND) brawl_energy_reset(e, BRAWL_KE_DAMAGE, 1, d.launch.x, 0.0F, brake);
        else brawl_energy_reset(e, BRAWL_KE_DAMAGE, 2, d.launch.x, d.launch.y, brake);
        if (d.hitlag > 0) e->fighter.hitlag = d.hitlag;
        return;
    }
    // xgame.hitlag LONGER: another game's hitbox freezes both for the longer of the two games' hitlag
    if (xh && xh->game != SM_GAME_BRAWL && w->rules.xg_hitlag == SM_XG_HITLAG_LONGER && xh->hitlag > d.hitlag) d.hitlag = xh->hitlag;
    d.sdi_mul = hb->sdi_mul;
    d.trip = xh ? 0.0F : hb->trip;
    if (hb->sdi_mul != 0.0F) d.flags |= BRAWL_DMG_SDI;
    if (hb->element == BRAWL_ELEMENT_ELEC || hb->element == BRAWL_ELEMENT_PARALYZE) d.flags |= BRAWL_DMG_ELEC;
    if (hb->element == BRAWL_ELEMENT_SLIP) d.flags |= BRAWL_DMG_SLIP;   // (Wario Waft's)
    // ref: setupDamageStatusNormal (0x8076CBC8) and ftDamageTransactorImpl::addSleepTime (0x8085C560): a grounded victim hit with the sleep element
    // (Sing) is put to sleep; one already asleep (isSleepStatus: statuses 0x5C..0x5E) takes the hit's events and nothing else; the log's launch speed, hitstun
    // and hitstop are zeroed (claim brawl.purin.sing-sleep)
    if (hb->element == BRAWL_ELEMENT_FLOWER && d.knockback != 0.0F) d.flags |= BRAWL_DMG_FLOWER;
    bool asleep = false;
    if (hb->element == BRAWL_ELEMENT_SLEEP && e->situation == SM_GROUND) {
        s32 st = brawl_cext(e)->status;
        d.flags |= BRAWL_DMG_SLEEP;
        asleep = st >= BST_SONG_START && st <= BST_SONG_END;
        d.launch = (Vec2){ 0.0F, 0.0F };
        d.hitstun = 0.0F;
        d.angle = 0.0F;
        d.level = 0;
    }

    // ref: ftDonkeyStatusUniqProcessShoulderStart / ShoulderCommon / SuperLiftCommon::checkDamage (0x8109708C / 0x81096C14): in the cargo hold or
    // with a heavy item up (0x117..0x129) a hit under damage level 3 (reaction x IC 2002) is taken as damage and hitlag alone, like an armor's
    // hit; level 3 and up drops the item / lets the victim go (his exit) and flinches (claim brawl.donkey.cargo-armor, untraced)
    bool dk_hold = brawl_char(w, e)->base.kind == 0x01 && brawl_cext(e)->status >= 0x117 && brawl_cext(e)->status <= 0x129 && d.level < 3;
    // ref: m96:d334 Fighter::notifyEventOnDamage (Kirby's override): a hit may take his copy ability (a draw over IC 24001)
    brawl_kirby_copy_damaged(w, e);
    bool armor_hold = dk_hold || brawl_armor_holds(e, d.knockback) || brawl_special_hold(w, e, d.damage);
    // (Wario on his bike: the bike takes the hit; the spark is the normal one, not an armor's: probe sp_wario_bike_knockoff)
    bool rider_hold = !armor_hold && brawl_wario_rider_hit(w, e, &d);
    if (armor_hold || rider_hold) {
        e->fighter.percent += d.damage;
        e->fighter.hitlag = d.hitlag;   // (an electric hit too: no damage-status shake to stand for it)
        // the armored hit still makes its spark and the electric / flame body script (setupDamageStatusNoReaction; probe sp_ike_aether_armor: HitElec
        // and 8 DamageElec of script index 8), but no shake and no quake
        hit_fx(w, e, hev, hb, d.damage, d.knockback, d.lr, d.hitlag, d.level, false, rider_hold, !rider_hold, 0);
        return;
    }
    // ref: soDamageTransactorActor::setupDamageStatusNormal (0x8076CBC8): a Paralyzer hit (element 20) on a victim still paralyzed by one
    // (isParalyzeDamage: LA-Bit 17, set by onParalyzeDamage and cleared when the shake ends) skips the whole setup, like a Sing on a sleeper:
    // the percent goes on, the damage log, the status, the shake and its end stay as they were, and its damage event reads the log
    // unchanged (the probe: Zero Suit Samus's down smash again in the shake of the last one: 9.9% added, the launch at the first shake's end;
    // claim brawl.zss.paralyze-again)
    if (hb->element == BRAWL_ELEMENT_PARALYZE && ((brawl_cext(e)->la_bit[0] >> BRAWL_LA_BIT_PARALYZE) & 1u)) {
        const BrawlDamage *o = &brawl_cext(e)->dmg;
        e->fighter.percent += d.damage;
        HitEvent *pv = hitlog_add(w, SM_HEV_DAMAGE, hev->attacker, (s8)entity_index(w, e));
        if (pv) {
            pv->game[BRAWL_EV_ITEM] = hev->game[BRAWL_EV_ITEM];
            pv->damage = d.damage;
            pv->knockback = o->knockback;
            pv->launch_angle = o->angle;
            pv->launch = (Vec2){ o->launch.x, o->launch.y };
            memcpy(&pv->game[BRAWL_EV_HITSTUN_BITS], &o->hitstun, 4);
            pv->hitlag = -1;
            pv->hitlag_attacker = atk_hitlag;
        }
        return;
    }
    s32 item = hev->game[BRAWL_EV_ITEM];
    HitEvent *ev = hitlog_add(w, SM_HEV_DAMAGE, hev->attacker, (s8)entity_index(w, e));
    if (ev) {
        ev->game[BRAWL_EV_ITEM] = item;
        ev->damage = d.damage;
        ev->knockback = d.knockback;
        ev->launch_angle = d.angle;
        ev->launch = (Vec2){ d.launch.x, d.launch.y };
        memcpy(&ev->game[BRAWL_EV_HITSTUN_BITS], &d.hitstun, 4);
        // an electric hit's victim shakes in its damage status instead of the stop module's hitlag
        ev->hitlag = (d.flags & BRAWL_DMG_ELEC) ? -1 : d.hitlag;
        ev->hitlag_attacker = atk_hitlag;
    }
    // (a grounded victim launched up at level 3 is in the air when the game asks for the quake)
    hit_fx(w, e, hev, hb, d.damage, d.knockback, d.lr, d.hitlag, d.level, e->situation != SM_GROUND || (d.level >= 3 && d.launch.y > 0.0F), false, false, 0);
    // Olimar's second hit of the tick (the jab finisher's other hitbox, the other side's Pikmin of the down smash) makes its own spark, at its own point and by its own
    // element (probes hits_pikmin_jab: HitNormalA + ShockWave twice at t352; hits_pikmin_dsmash: HitFire and HitElec at t330); no body script, shake or quake of its own
    for (s32 k = 0; k < nextra; k++) {
        const HitEvent *o = &w->hitlog.ev[extra_j[k]];
        const Hitbox *ob = &w->entities[o->attacker].hit.hb[o->hitbox];
        hit_fx(w, e, o, ob, o->damage, 0.0F, d.lr, d.hitlag, d.level, false, true, false, BHF_F_WEAPON);
        brawl_sound_hit(w, e, o->attacker, ob->game, o->damage);   // (and its own hit sound: probes hits_pikmin_jab id 59 at t352, hits_pikmin_dsmash id 122 at t330)
    }
    // Charizard's stones landing together: the other stones' hit sound and spark play too (the probe's t282: two sounds, two sparks, one reaction)
    if (brawl_is_article(atk) && brawl_cart(atk)->code == BRAWL_ARTC_PSTONE) {
        for (u32 j = 0; j < w->hitlog.n; j++) {
            const HitEvent *o = &w->hitlog.ev[j];
            if ((s32)j == hi || o->kind != SM_HEV_HIT || o->victim != me || o->hitbox < 0 || o->attacker < 0) continue;
            const Entity *oa = &w->entities[o->attacker];
            if (!brawl_is_article(oa) || brawl_cart(oa)->code != BRAWL_ARTC_PSTONE || oa->art.credit != atk->art.credit) continue;
            const Hitbox *ob = &oa->hit.hb[o->hitbox];
            brawl_sound_hit(w, e, o->attacker, ob->game, o->damage);
            hit_fx(w, e, o, ob, o->damage, 0.0F, 1.0F, 0, 0, false, true, false, 0);
        }
    }
    if (!asleep) brawl_damage_apply(w, e, &d);
    // ref: ftDamageTransactorImpl::onParalyzeDamage (0x8085C620): LA-Bit 17 (and 55), after the status change (its shake, RA-Basic 8, has begun)
    if (!asleep && hb->element == BRAWL_ELEMENT_PARALYZE && !(hb->flags & SM_HBF_NO_HITLAG) && brawl_cext(e)->ra_int[8] > 0)
        brawl_ext(e)->la_bit[0] |= 1u << BRAWL_LA_BIT_PARALYZE, brawl_ext(e)->la_bit[1] |= 1u << (BRAWL_LA_BIT_PARALYZE_STOP - 32);
}

// The reflecting fighter's side: a reflect puts it in its reflector's hit status (Fox: SpecialLwHit), which
// starts this frame (the probe: state frame 0 on the reflect tick). ref: Fox's own
// notifyEventCollisionReflector override (0x81096D94, the fighter module) flagging it for the status.
static void resolve_reflector(World *w, Entity *e, HitCtx *c)
{
    (void)c;
    if (e->kind != SM_KIND_FIGHTER) return;
    s32 hs = brawl_char(w, e)->reflector.hit_status;
    bool falco = brawl_char(w, e)->base.kind == 0x13;   // (no hit status: his reflector stays in SpecialLwStart; see below)
    if (hs < 0 && !falco) return;
    s8 me = (s8)entity_index(w, e);
    for (u32 i = 0; i < w->hitlog.n; i++)
        if (w->hitlog.ev[i].kind == SM_HEV_REFLECT && w->hitlog.ev[i].victim == me) {
            if (falco) {
                // ref: Falco's reflect callback (ft_falco.rel, the probe's reqFollow "by 0x81096e2c"): ef_falco 12 (ReflectorRef) at node 18,
                // followed, on the tick of the reflect; Fox's comes from the SpecialLwHit script. claim brawl.falco.reflector-ref
                Vec3 z = { 0.0F, 0.0F, 0.0F };
                brawl_art_effect(w, e, (20u << 16) | 12u, 18, z, z, 1.0F, true, false);
                return;
            }
            brawl_change_status(w, e, hs);
            return;
        }
}

// An article's side of the frame's contacts (brawl_article.c).
// King Dedede's minion takes the last hit logged on it as a fighter's knockback would (weight 100, its own damage so far; claim brawl.dedede.follower-hit):
// the launch along the hitbox's angle away from the attacker, the hitstun the knockback x IC 2002, the hitlag both fighters'
// The spark of a hit on a minion (BRAWL_EV_HIT_FX, the spark only: BHF_F_WEAPON), on the hitbox's point toward the minion's hit area
static void article_hit_fx(World *w, Entity *a, const HitEvent *hev, const Hitbox *hb, f32 damage, f32 knockback, f32 lr, s32 hitlag)
{
    Vec3 c;
    f32 r;
    if (!brawl_dedede_hurt(w, a, &c, &r)) return;
    Hurtbox fake;
    memset(&fake, 0, sizeof fake);
    fake.pos = fake.wa = fake.wb = c;
    Vec3 p = hit_point(hb, &fake);
    u32 av[BHF_NARGS];
    memset(av, 0, sizeof av);
    av[BHF_ELEM] = (u32)hb->element & 31;
    f32 v[7] = { p.x, p.y, p.z, damage, knockback, lr, (f32)hb->angle };
    memcpy(&av[BHF_POS], v, sizeof v);
    av[BHF_HITLAG] = (u32)hitlag;
    av[BHF_FLAGS] = BHF_F_NOREACT | BHF_F_WEAPON;
    av[BHF_ATTACKER] = (u32)hev->attacker;
    sim_emit(w, a, BRAWL_EV_HIT_FX, av, BHF_NARGS);
}

static void article_hit(World *w, Entity *a)
{
    s8 me = (s8)entity_index(w, a);
    s32 hi = -1;
    for (u32 i = 0; i < w->hitlog.n; i++)
        if (w->hitlog.ev[i].kind == SM_HEV_HIT && w->hitlog.ev[i].victim == me && w->hitlog.ev[i].hitbox >= 0) hi = (s32)i;
    if (hi < 0) return;
    const HitEvent *hev = &w->hitlog.ev[hi];
    Entity *atk = &w->entities[hev->attacker];
    const Hitbox *hb = &atk->hit.hb[hev->hitbox];
    // ref: soSoundModuleImpl::notifyEventCollisionHit (0x80761FF8): the hit the minion takes plays the hitbox's sound (playHitSE); the other contacts of the frame
    // (a jab's two hitboxes: the probe's 189 then 59 on the same tick) play sound 189 each and spark PtcCommonSlipSpark instead of the hit effect. Claim brawl.dedede.follower-hit-se.
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *o = &w->hitlog.ev[i];
        if ((s32)i == hi || o->kind != SM_HEV_HIT || o->victim != me || o->hitbox < 0) continue;
        brawl_sound_play(w, a, 189);
        // and its spark is PtcCommonSlipSpark (ef_common 38, reqTipEffect) at that hitbox's point on the minion's hit area, no hit effect or knockback
        Vec3 c;
        f32 r;
        if (!brawl_dedede_hurt(w, a, &c, &r)) continue;
        Hurtbox fake;
        memset(&fake, 0, sizeof fake);
        fake.pos = fake.wa = fake.wb = c;
        Vec3 p = hit_point(&w->entities[o->attacker].hit.hb[o->hitbox], &fake);
        brawl_art_effect(w, a, 38u, -1, v3((p.x - a->posture.pos.x) * (f32)a->posture.facing, p.y - a->posture.pos.y, p.z - a->posture.pos.z), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);
    }
    brawl_sound_hit(w, a, hev->attacker, hb->game, hev->damage);
    // the common constants are every fighter's: an article's hit reads them from the minion's thrower
    const Entity *ic = atk->kind == SM_KIND_FIGHTER ? atk : &w->entities[a->art.credit];
    f32 kb = brawl_knockback_weight(w, 100.0F, brawl_dedede_percent(a) + hev->damage, hev->damage, hb, 1.0F);
    f32 angle = brawl_damage_angle(w, ic, kb, hb->angle, a->situation != SM_GROUND);
    f32 lr = brawl_damage_lr(atk, a, hb);
    f32 speed = kb * brawl_ic_basic_f(w, ic, 2010), s, co;
    brawl_sincos_rad(angle, &s, &co);
    if (atk->kind == SM_KIND_FIGHTER) brawl_fighter_move_mul(w, (Entity *)atk, hb, true);   // (its move goes into the attacker's queue once, as a fighter hit would: the probe's second jab on a minion deals 1.8 of 2)
    s32 hitlag = (hb->flags & SM_HBF_NO_HITLAG) ? 0 : brawl_hitlag(w, ic, hev->damage, brawl_hitlag_mul(w, ic, hb));
    article_hit_fx(w, a, hev, hb, hev->damage, kb, lr, hitlag);
    brawl_dedede_hit(w, a, hev->damage, kb * brawl_ic_basic_f(w, ic, 2002), (-lr) * (speed * co), speed * s, lr < 0.0F ? -1 : 1, hitlag);
}

// Olimar's Pikmin as an opponent's victim (claim brawl.pikmin.hurt): the last hit logged on it, its damage off the Pikmin's hit points (brawl_pikmin_hit)
static void pikmin_article_hit(World *w, Entity *a)
{
    s8 me = (s8)entity_index(w, a);
    s32 hi = -1;
    for (u32 i = 0; i < w->hitlog.n; i++)
        if (w->hitlog.ev[i].kind == SM_HEV_HIT && w->hitlog.ev[i].victim == me && w->hitlog.ev[i].hitbox >= 0) hi = (s32)i;
    if (hi < 0) return;
    const HitEvent *hev = &w->hitlog.ev[hi];
    Entity *atk = &w->entities[hev->attacker];
    const Hitbox *hb = &atk->hit.hb[hev->hitbox];
    brawl_sound_hit(w, a, hev->attacker, hb->game, hev->damage);
    // the knockback as a victim of weight 100 at a percent of this hit's damage alone (the probe: 33.83 for a 6.3% forward tilt, 44.53 for an 8.4% up tilt; its hit points are apart)
    f32 kb = brawl_knockback_weight(w, 100.0F, hev->damage, hev->damage, hb, 1.0F);
    f32 lr = brawl_damage_lr(atk, a, hb);
    if (atk->kind == SM_KIND_FIGHTER) brawl_fighter_move_mul(w, (Entity *)atk, hb, true);
    brawl_pikmin_hit(w, a, hev->damage, kb, hb->angle, lr, (u32)hb->element);
}

static void wbike_article_hit(World *w, Entity *a);
static void resolve_article(World *w, Entity *e, HitCtx *c)
{
    if (c->nhits && brawl_is_article(e) && brawl_cart(e)->code == BRAWL_ARTC_DWADDLE) article_hit(w, e);
    if (c->nhits && brawl_is_article(e) && brawl_cart(e)->code == BRAWL_ARTC_PIKMIN) pikmin_article_hit(w, e);
    if (c->nhits && brawl_is_article(e) && brawl_cart(e)->code == BRAWL_ARTC_WBIKE && brawl_cart(e)->la_int[6]) wbike_article_hit(w, e);
    brawl_art_resolve(w, e);
}

// ref: soCollisionAttackModuleImpl on a ground (grYakumono::setAttackGimmickDetails; Green Hill's post, m72:2fbc): the stage's
// sphere tested on the fighter's hurt parts as any hitbox is (brawl_hurt_depth), the hit resolved by setupDamageStatusNormal's rules
// as resolve_hit does for a fighter's, with the parts that need an attacker left out (staling, the attacker's hitlag, autolink,
// grabs and holds). Nothing a stage's attack can carry here (power, vector, growth, set and base knockback, trip, hitlag and SDI
// multipliers, attribute) is beyond what resolve_hit reads off a hitbox.
bool brawl_stage_attack_hit(World *w, Entity *e, const BrawlStageAttack *sa)
{
    if (e->kind != SM_KIND_FIGHTER || !entity_live(e) || !hurt_open(w, e)) return false;
    s8 me = (s8)entity_index(w, e);
    for (u32 i = 0; i < w->hitlog.n; i++)   // (a fighter's hit of this frame comes first)
        if (w->hitlog.ev[i].kind == SM_HEV_DAMAGE && w->hitlog.ev[i].victim == me) return false;
    Hitbox hb;
    memset(&hb, 0, sizeof hb);
    hb.state = SM_HB_FIRST;
    hb.shape = SM_SHAPE_SPHERE;
    hb.bone = -1;
    hb.move = -1;
    hb.pos = hb.pos_prev = sa->pos;
    hb.radius = sa->radius;
    hb.damage = sa->damage;
    hb.angle = (u16)sa->angle;
    hb.kbg = sa->kbg, hb.wkb = sa->wkb, hb.bkb = sa->bkb;
    hb.trip = sa->trip, hb.hitlag_mul = sa->hitlag_mul, hb.sdi_mul = sa->sdi_mul;
    hb.element = sa->element;
    hb.flags = SM_HBF_GROUND | SM_HBF_AIR;
    hb.game = sa->snd;
    if (sa->shieldable && shield_up(w, e) && e->hit.shield.active &&
        hit_test_capsules(sa->pos, sa->pos, sa->radius, e->hit.shield.pos, e->hit.shield.pos, e->hit.shield.radius))
        return false;
    const BrawlChar *cv = brawl_char(w, e);
    s32 part = -1;
    for (u32 j = 0; j < e->hit.body.nhurt && j < SM_HURTBOXES && part < 0; j++) {
        const Hurtbox *hu = &e->hit.hurt[j];
        if (hu->state == SM_HURT_NONE) break;
        if (hu->state != SM_HURT_NORMAL) continue;
        if (brawl_hurt_depth(e, j, hu->wa, hu->wb, sa->pos, sa->pos, sa->radius, hu->radius * bone_scale(e, cv)) >= BRAWL_HIT_MIN_DEPTH) part = (s32)j;
    }
    if (part < 0) return false;
    HitEvent hev;   // (the contact, logged as the game's: no attacker, no hitbox; Dolphin probe, claim brawl.stage.greenhill-check)
    memset(&hev, 0, sizeof hev);
    hev.kind = SM_HEV_HIT;
    hev.attacker = -1, hev.owner = -1, hev.victim = me, hev.hitbox = -1, hev.other = (s8)part, hev.xg = -1;
    hev.damage = sa->damage;
    HitEvent *hl = hitlog_add(w, SM_HEV_HIT, -1, me);
    if (hl) hl->hitbox = -1, hl->other = (s8)part, hl->damage = sa->damage;
    brawl_sound_hit(w, e, -1, hb.game, sa->damage);
    BrawlDamage d;
    memset(&d, 0, sizeof d);
    d.attacker = -1;
    d.hurtbox = (s8)part;
    d.damage = sa->damage * brawl_ice_damage_mul(w, e);
    brawl_ice_check_damage(w, e, hb.element, d.damage);
    d.knockback = brawl_knockback_set(w, e, e->fighter.percent + d.damage, sa->damage, &hb, 1.0F);
    if (d.knockback == 0.0F) {
        hit_fx(w, e, &hev, &hb, d.damage, 0.0F, 1.0F, 0, 0, false, true, false, 0);
        e->fighter.percent += d.damage;
        return true;
    }
    d.knockback *= brawl_ice_reaction_mul(w, e);
    d.hitstun = d.knockback * brawl_ic_basic_f(w, e, 2002);
    d.level = (u8)brawl_damage_level(w, e, d.hitstun);
    d.angle = brawl_damage_angle(w, e, d.knockback, hb.angle, e->situation != SM_GROUND);
    f32 ia = brawl_ice_angle(w, e, hb.element, d.level, d.angle);
    if (ia >= 0.0F) d.angle = ia, d.level = 2, d.flags |= BRAWL_DMG_ICE;
    d.lr = sa->pos.x < e->posture.pos.x ? -1.0F : 1.0F;   // (Lr_Check_Pos: toward the sphere, as getDamageLr toward an attacker)
    f32 speed = d.knockback * brawl_ic_basic_f(w, e, 2010), sn, co;
    brawl_sincos_rad(d.angle, &sn, &co);
    d.launch = (Vec2){ (-d.lr) * (speed * co), speed * sn };
    brawl_ground_bounce(w, e, &d);
    if (hb.angle != 361 && (s32)hb.angle >= brawl_ic_basic_i(w, e, 22001) && (s32)hb.angle <= brawl_ic_basic_i(w, e, 22002)) d.flags |= BRAWL_DMG_METEOR;
    d.hitlag = brawl_hitlag(w, e, d.damage, brawl_hitlag_mul(w, e, &hb));
    if (brawl_cext(e)->status == BST_SQUAT || brawl_cext(e)->status == BST_SQUAT_WAIT) {
        f32 m = brawl_ic_basic_f(w, e, 3171);
        if (m != 1.0F) d.hitlag = (s32)((f32)d.hitlag * m);
    }
    d.sdi_mul = hb.sdi_mul;
    d.trip = hb.trip;
    if (hb.sdi_mul != 0.0F) d.flags |= BRAWL_DMG_SDI;
    if (hb.element == BRAWL_ELEMENT_ELEC) d.flags |= BRAWL_DMG_ELEC;
    brawl_kirby_copy_damaged(w, e);
    if (brawl_armor_holds(e, d.knockback) || brawl_special_hold(w, e, d.damage)) {
        e->fighter.percent += d.damage;
        e->fighter.hitlag = d.hitlag;
        hit_fx(w, e, &hev, &hb, d.damage, d.knockback, d.lr, d.hitlag, d.level, false, false, true, 0);
        return true;
    }
    HitEvent *ev = hitlog_add(w, SM_HEV_DAMAGE, -1, me);
    if (ev) {
        ev->damage = d.damage;
        ev->knockback = d.knockback;
        ev->launch_angle = d.angle;
        ev->launch = (Vec2){ d.launch.x, d.launch.y };
        memcpy(&ev->game[BRAWL_EV_HITSTUN_BITS], &d.hitstun, 4);
        ev->hitlag = (d.flags & BRAWL_DMG_ELEC) ? -1 : d.hitlag;
        ev->hitlag_attacker = -1;
    }
    hit_fx(w, e, &hev, &hb, d.damage, d.knockback, d.lr, d.hitlag, d.level, e->situation != SM_GROUND || (d.level >= 3 && d.launch.y > 0.0F), false, false, 0);
    brawl_damage_apply(w, e, &d);
    return true;
}

// The stage's own attacks (brawl_gimmick.h), after every fighter's hits on this one are resolved
static void resolve_stage(World *w, Entity *e, HitCtx *c)
{
    (void)c;
    if (e->kind == SM_KIND_FIGHTER) brawl_gimmick_attack(w, e);
}

static const HitStage kResolve[] = { hit_gather,          resolve_hit, brawl_resolve_shield, brawl_resolve_attacker,
                                     resolve_reflector, resolve_article, resolve_stage };

// The damage a hitbox deals as on_hurt computes it (staleness, the freshness bonus, Aura, the status's added power), for a
// hit on a stage part (brawl_gimmick.c); a logged attack's hit enters the queue as a fighter hit's does (the probe: Fox's down
// smashes on Green Hill's pieces deal 14.7, 12.6, 11.34, ... as they go stale).
f32 brawl_hit_stage_damage(World *w, Entity *atk, const Hitbox *h, bool push)
{
    f32 add = atk->kind == SM_KIND_FIGHTER ? brawl_cext(atk)->atk_add_status : 0.0F;
    f32 aura = brawl_hit_power_mul(w, atk, h);
    f32 dmg = (h->damage + add) * (brawl_stale_mul(w, atk, h->move) * aura);
    if (atk->kind == SM_KIND_FIGHTER && brawl_cext(atk)->pow_own && !((u32)h->move & 0x20000u)) dmg = (h->damage + add) * (brawl_cext(atk)->pow_mul * aura);
    if ((u32)h->move & 0x20000u) {
        dmg = (h->damage + add) * (brawl_cext(atk)->pow_mul * aura);
        if (push) brawl_stale_push(w, atk, h->move);
    }
    if (atk->kind == SM_KIND_FIGHTER && brawl_cext(atk)->power_mul != 1.0F) dmg *= brawl_cext(atk)->power_mul;
    return dmg;
}

// A hit: record it for the hitbox's group and log it with the damage as it will be applied (the
// probe's hit event carries soDamageModuleImpl::notifyEventCollisionHit's f1: after staling and the
// freshness bonus).
static void on_hurt(World *w, Entity *atk, u32 hb, Entity *vic, u32 hurt)
{
    s8 v = (s8)entity_index(w, vic);
    Hitbox *h = &atk->hit.hb[hb];
    hitbox_record_group(&atk->hit, h->group, v, SM_REC_HURT, 0, SM_HIT_RECORDS);
    HitEvent *ev = hitlog_add(w, SM_HEV_HIT, (s8)entity_index(w, atk), v);
    if (!ev) return;
    ev->hitbox = (s8)hb;
    ev->other = (s8)hurt;
    // Attack.setPowerAddStatus (Ike's Quick Draw by its charge) adds to the power before the staleness
    f32 add = atk->kind == SM_KIND_FIGHTER ? brawl_cext(atk)->atk_add_status : 0.0F;
    f32 aura = brawl_hit_power_mul(w, atk, h);
    bool own_log = atk->kind == SM_KIND_FIGHTER && brawl_cext(atk)->pow_own && !((u32)h->move & 0x20000u);
    f32 mov = own_log ? 1.0F : brawl_fighter_move_mul(w, atk, h, true);
    ev->damage = (h->damage + add) * (mov * aura);
    if (own_log) ev->damage = (h->damage + add) * (brawl_cext(atk)->pow_mul * aura);   // (the climbers: claim brawl.nana.shared-log)
    ev->angle = h->angle;
    // a logged attack (brawl_pow_mul_reset): its staleness as it started; the hit goes into the queue
    if ((u32)h->move & 0x20000u) {
        ev->damage = (h->damage + add) * (brawl_cext(atk)->pow_mul * aura);
        brawl_stale_push(w, atk, h->move);
    }
    // Attack.setPowerMulStatus (Pikachu's Skull Bash by its charge) scales the power before the staleness
    if (atk->kind == SM_KIND_FIGHTER && brawl_cext(atk)->atk_mul_status != 1.0F && brawl_cext(atk)->atk_mul_status > 0.0F) {
        f32 st = (u32)h->move & 0x20000u ? brawl_cext(atk)->pow_mul : mov;
        ev->damage = (h->damage + add) * brawl_cext(atk)->atk_mul_status * (st * aura);
    }
    // Attack.setPowerMul (the Pokemon's stamina: brawl_ft_poke.c), the fighter's own multiplier of all its power
    if (atk->kind == SM_KIND_FIGHTER && brawl_cext(atk)->atk_mul_fighter > 0.0F && brawl_cext(atk)->atk_mul_fighter != 1.0F) ev->damage *= brawl_cext(atk)->atk_mul_fighter;
    // 06 16 Hitbox Damage Multiplier: the attack module's own power multiplier (P+Ex mods)
    if (atk->kind == SM_KIND_FIGHTER && brawl_cext(atk)->power_mul != 1.0F) ev->damage *= brawl_cext(atk)->power_mul;
}

// Situation (the hitbox's ground / air flags) and the indirect owner (a Bump never hits the fighter
// it acts for).
// Fighters against fighters here; articles meet fighters in brawl_art_detect_fighter.
static bool fighters_only(World *w, const Entity *atk, const Entity *vic)
{
    (void)w;
    return atk->kind == SM_KIND_FIGHTER && vic->kind == SM_KIND_FIGHTER;
}

static bool hitbox_applies(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic)
{
    if (brawl_cext(atk)->indirect == (s8)entity_index(w, vic)) return false;
    return (vic->situation == SM_GROUND) ? (hb->flags & SM_HBF_GROUND) != 0 : (hb->flags & SM_HBF_AIR) != 0;
}

static const HitDetect kDetect = {
    .records = SM_HIT_RECORDS,
    .clank = 1,
    .can_target = fighters_only,
    .hitbox_applies = hitbox_applies,
    .test_clank = brawl_test_clank,
    .test_shield = test_shield_or_counter,
    .shield_up = shield_up,
    .test_hurt = test_hurt,
    .on_clank = brawl_on_clank_pair,
    .on_shield = brawl_on_shield,
    .on_hurt = on_hurt,
    .hurt_open = hurt_open,
};

// Oracle feeding (ARCHITECTURE §5.1): "hit.contacts" serves the tick's traced contacts on this
// victim instead of detecting them, so resolution is tested apart from detection and geometry.
// King Dedede's Waddle minions are hit by every fighter's hitboxes, their own thrower's too (their hit area: a sphere on a node of the minion). Every hitbox that
// touches it this frame is logged (the probe shows two hitboxes of one jab as two events), the last one is the hit it takes (article_hit).
static void detect_article(World *w, Entity *a)
{
    Vec3 c;
    f32 r;
    if (!brawl_dedede_hurt(w, a, &c, &r)) return;
    s8 vi = (s8)entity_index(w, a);
    for (s32 ai = 0; ai < w->nentities; ai++) {
        Entity *atk = &w->entities[ai];
        if (atk->kind != SM_KIND_FIGHTER || !entity_live(atk)) continue;   // (his own too: the probe's jab, out of reach of the pick-up, hits his own Doo; claim brawl.dedede.own-hit)
        s32 logged[SM_HITBOXES], nlogged = 0;   // (the angles of the hitboxes logged this pass)
        u32 may = 0;                            // (the hitboxes whose group had not connected before this pass)
        for (u32 i = 0; i < SM_HITBOXES; i++)
            if (hitbox_may_hit(&atk->hit.hb[i], vi)) may |= 1u << i;
        for (u32 i = 0; i < SM_HITBOXES; i++) {
            const Hitbox *hb = &atk->hit.hb[i];
            if (hb->state != SM_HB_FIRST && hb->state != SM_HB_SWEPT) continue;
            if ((hb->flags & SM_HBF_GRAB) || !((a->situation == SM_GROUND) ? (hb->flags & SM_HBF_GROUND) : (hb->flags & SM_HBF_AIR))) continue;
            Vec3 a0 = hb->state == SM_HB_SWEPT ? hb->pos_prev : hb->pos;
            if (!hit_test_capsules(a0, hb->pos, brawl_hit_radius(w, atk, hb), c, c, r)) continue;
            // every hitbox of a group that touches it is logged, but one at an angle that an earlier one of this pass had adds nothing (the probe: a jab's two
            // hitboxes at 35 and 80 degrees both, a forward smash's two at 361 one; claim brawl.dedede.follower-hit)
            bool dup = false;
            for (s32 k = 0; k < nlogged; k++) dup |= logged[k] == hb->angle;
            if (dup || !(may & (1u << i))) continue;
            logged[nlogged++] = hb->angle;
            on_hurt(w, atk, i, a, 0);
        }
    }
    brawl_art_detect_minion(w, a);
}

// Olimar's Pikmin are hit by every other fighter's hitboxes while they are out on their own (brawl_pikmin_hurt_area): the hitboxes that touch one this frame are logged
// as the minions' are, the last one is the hit it takes (pikmin_article_hit)
static void detect_pikmin(World *w, Entity *a)
{
    Vec3 c0[2], c1[2];
    f32 r[2];
    s32 n = brawl_pikmin_hurt_area(w, a, c0, c1, r);
    if (n <= 0) return;
    s8 vi = (s8)entity_index(w, a);
    for (s32 ai = 0; ai < w->nentities; ai++) {
        Entity *atk = &w->entities[ai];
        if (atk->kind != SM_KIND_FIGHTER || ai == a->art.credit || !entity_live(atk)) continue;
        s32 logged[SM_HITBOXES], nlogged = 0;
        u32 may = 0;
        for (u32 i = 0; i < SM_HITBOXES; i++)
            if (hitbox_may_hit(&atk->hit.hb[i], vi)) may |= 1u << i;
        for (u32 i = 0; i < SM_HITBOXES; i++) {
            const Hitbox *hb = &atk->hit.hb[i];
            if (hb->state != SM_HB_FIRST && hb->state != SM_HB_SWEPT) continue;
            if ((hb->flags & SM_HBF_GRAB) || !((a->situation == SM_GROUND) ? (hb->flags & SM_HBF_GROUND) : (hb->flags & SM_HBF_AIR))) continue;
            Vec3 from = hb->state == SM_HB_SWEPT ? hb->pos_prev : hb->pos;
            bool touch = false;
            for (s32 q = 0; q < n && !touch; q++) touch = hit_test_capsules(from, hb->pos, brawl_hit_radius(w, atk, hb), c0[q], c1[q], r[q]);
            if (!touch) continue;
            bool dup = false;
            for (s32 k = 0; k < nlogged; k++) dup |= logged[k] == hb->angle;
            if (dup || !(may & (1u << i))) continue;
            logged[nlogged++] = hb->angle;
            on_hurt(w, atk, i, a, 0);
        }
    }
}

// The Wario Bike lying as an item is hit by every fighter's hitboxes (its life, brawl_wbike_hit): the ones that touch its hit area this frame are logged as a minion's are
static void detect_wbike_item(World *w, Entity *a)
{
    Vec3 c;
    f32 r;
    if (!brawl_wbike_hurt(w, a, &c, &r)) return;
    s8 vi = (s8)entity_index(w, a);
    for (s32 ai = 0; ai < w->nentities; ai++) {
        Entity *atk = &w->entities[ai];
        if (atk->kind != SM_KIND_FIGHTER || !entity_live(atk)) continue;
        s32 logged[SM_HITBOXES], nlogged = 0;
        u32 may = 0;
        for (u32 i = 0; i < SM_HITBOXES; i++)
            if (hitbox_may_hit(&atk->hit.hb[i], vi)) may |= 1u << i;
        for (u32 i = 0; i < SM_HITBOXES; i++) {
            const Hitbox *hb = &atk->hit.hb[i];
            if (hb->state != SM_HB_FIRST && hb->state != SM_HB_SWEPT) continue;
            if ((hb->flags & SM_HBF_GRAB) || !(hb->flags & SM_HBF_GROUND)) continue;
            Vec3 a0 = hb->state == SM_HB_SWEPT ? hb->pos_prev : hb->pos;
            if (!hit_test_capsules(a0, hb->pos, brawl_hit_radius(w, atk, hb), c, c, r)) continue;
            bool dup = false;
            for (s32 k = 0; k < nlogged; k++) dup |= logged[k] == hb->angle;
            if (dup || !(may & (1u << i))) continue;
            logged[nlogged++] = hb->angle;
            on_hurt(w, atk, i, a, 1);   // (hurtbox 1)
        }
    }
}

// The last hit logged on the bike item: its damage off its life
static void wbike_article_hit(World *w, Entity *a)
{
    s8 me = (s8)entity_index(w, a);
    s32 hi = -1;
    for (u32 i = 0; i < w->hitlog.n; i++)
        if (w->hitlog.ev[i].kind == SM_HEV_HIT && w->hitlog.ev[i].victim == me && w->hitlog.ev[i].hitbox >= 0) hi = (s32)i;
    if (hi < 0) return;
    const HitEvent *hev = &w->hitlog.ev[hi];
    Entity *atk = &w->entities[hev->attacker];
    const Hitbox *hb = &atk->hit.hb[hev->hitbox];
    brawl_sound_hit(w, a, hev->attacker, hb->game, hev->damage);
    if (atk->kind == SM_KIND_FIGHTER) brawl_fighter_move_mul(w, (Entity *)atk, hb, true);
    s32 hitlag = (hb->flags & SM_HBF_NO_HITLAG) ? 0 : brawl_hitlag(w, atk, hev->damage, brawl_hitlag_mul(w, atk, hb));
    HitEvent *dv = hitlog_add(w, SM_HEV_DAMAGE, hev->attacker, me);
    if (dv) {
        dv->damage = hev->damage;
        dv->hitlag = -2;
    }
    brawl_wbike_hit(w, a, hev->damage, hitlag);
}

static void detect(World *w, Entity *e)
{
    if (e->kind == SM_KIND_ARTICLE && brawl_is_article(e) && brawl_cart(e)->code == BRAWL_ARTC_WBIKE && brawl_cart(e)->la_int[6]) detect_wbike_item(w, e);
    if (e->kind == SM_KIND_ARTICLE && brawl_is_article(e) && brawl_cart(e)->code == BRAWL_ARTC_PIKMIN) detect_pikmin(w, e);
    if (e->kind == SM_KIND_ARTICLE && brawl_is_article(e) && brawl_cart(e)->code == BRAWL_ARTC_DWADDLE) detect_article(w, e);
    if (e->kind == SM_KIND_ARTICLE && brawl_is_article(e) && brawl_cart(e)->code == BRAWL_ARTC_ICESHOT) brawl_art_detect_iceshot(w, e);
    if (e->kind != SM_KIND_FIGHTER) return;
    BrawlContactFeed feed;
    if (oracle(w, e, "hit.contacts", &feed, sizeof feed)) {
        for (u32 i = 0; i < feed.n && i < BRAWL_FEED_CONTACTS; i++) {
            Entity *atk = &w->entities[feed.c[i].attacker];
            u32 hb = (u32)feed.c[i].hitbox < SM_HITBOXES ? (u32)feed.c[i].hitbox : 0;
            if (feed.c[i].kind == SM_HEV_HIT) on_hurt(w, atk, hb, e, (u32)feed.c[i].other);
            else if (feed.c[i].kind == SM_HEV_SHIELD) brawl_on_shield(w, atk, hb, e);
            else if (feed.c[i].kind == SM_HEV_CLANK) brawl_on_clank(w, e, hb, atk, (u32)feed.c[i].other);   // e owns hb
        }
        return;
    }
    hit_detect_victim(w, e, &kDetect);
    brawl_art_detect_fresh(w, e);
}

// Late: hitboxes a reaction made during Resolve (Damage_Fly's body hitbox) get their first
// position from the new pose; they are set but not tested this frame (the probe shows them with
// attack part status 1 and pos = pos_prev on the hit tick).
static void late(World *w, Entity *e)
{
    brawl_gimmick_hits(w, e);   // the stage's hittable parts (brawl_gimmick.h: Green Hill's pieces, Hanenbow's leaves)
    if (e->kind == SM_KIND_ARTICLE) {
        brawl_art_late(w, e);
        return;
    }
    if (e->kind != SM_KIND_FIGHTER) return;
    brawl_damage_post(w, e);   // (the "di" event's launch is the damage energy at the frame's end: a hit of this frame is in it)
    brawl_check_dead(w, e);
    brawl_special_late(w, e, brawl_cext(e)->status);   // (a search response: Ike's Quick Draw)
    bool any = false;
    for (u32 i = 0; i < SM_HITBOXES; i++) any |= e->hit.hb[i].state == SM_HB_NEW;
    if (!any) return;
    Mat43 m[SM_MAX_BONES];
    const BrawlExt *xl = brawl_cext(e);
    bool released = xl->held_by >= 0 && xl->held_tick == w->tick && xl->held_by != entity_index(w, e);   // (as in place(): the own pose)
    u32 nb = released ? brawl_skel_pose_own(w, e, m) : brawl_skel_pose(w, e, m);
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state != SM_HB_NEW) continue;
        Vec3 p = hb->offset;
        Mat43 hm;
        if (hit_bone(brawl_char(w, e), m, nb, hb->bone, &hm)) p = hitbox_centre(&hm, hb->offset);
        if (hb->bone >= 0) brawl_air_tether_tip(w, e, hb->bone, &p);
        hb->pos = hb->pos_prev = p;
        hb->state = SM_HB_FIRST;
    }
}

// --- the cross-game boundary (sm_xhit.h; research/crossgame.md §2) ------------------------------------
// Brawl's side: its hitboxes described as XHits (the power after staling and the freshness bonus, as its
// contacts log it), what another game's (or, in the loopback, a Brawl) hitbox does to a Brawl fighter
// (on_hurt / brawl_on_shield / brawl_on_clank on the XHit, resolved by resolve_hit and
// brawl_resolve_shield from it), and what comes back to a Brawl attacker. Brawl's element ids beyond
// normal (0) and electric (3) are unread (claim brawl.hit.elec): they cross as opaque ids.

void brawl_xg_decode(const XHit *x, Hitbox *hb)
{
    memset(hb, 0, sizeof *hb);
    bool own = x->game == SM_GAME_BRAWL;
    hb->state = SM_HB_SWEPT;
    hb->shape = SM_SHAPE_SPHERE;
    hb->group = x->group;
    hb->element = own ? (u8)x->native[1] : x->element == SM_EL_ELECTRIC ? BRAWL_ELEMENT_ELEC : 0;
    hb->angle = x->angle;
    hb->flags = own ? x->native[2]
                    : ((x->flags & XHF_GROUND) ? SM_HBF_GROUND : 0) | ((x->flags & XHF_AIR) ? SM_HBF_AIR : 0) |
                          ((x->flags & XHF_CLANK) ? SM_HBF_CLANK : 0) | ((x->flags & XHF_REBOUND) ? SM_HBF_REBOUND : 0) |
                          ((x->flags & XHF_NO_HITLAG) ? SM_HBF_NO_HITLAG : 0) | ((x->flags & XHF_DIRECT) ? SM_HBF_DIRECT : 0);
    hb->radius = x->radius;
    hb->damage = x->damage;
    hb->kbg = x->kbg;
    hb->bkb = x->bkb;
    hb->wkb = x->wkb;
    hb->shield_damage = x->shield_damage;
    hb->hitlag_mul = x->hitlag_mul;
    hb->sdi_mul = x->sdi_mul;
    hb->trip = x->trip;
    hb->game = own ? x->native[0] : 0;
    hb->move = own ? (s32)x->native[3] : -1;
    hb->pos = x->pos;
    hb->pos_prev = x->pos_prev;
}

static u32 xg_out(World *w, const Entity *atk, const Entity *t, XHit *out)
{
    if (atk->kind == SM_KIND_ARTICLE && t->kind == SM_KIND_FIGHTER) return brawl_art_xg_out(w, atk, t, out);
    if (!fighters_only(w, atk, t)) return 0;
    s8 ai = (s8)entity_index(w, atk), ti = (s8)entity_index(w, t);
    u32 m = 0;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        const Hitbox *hb = &atk->hit.hb[i];
        if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW || (hb->flags & SM_HBF_GRAB)) continue;
        if (!hitbox_applies(w, atk, hb, t) || !hitbox_may_hit(hb, ti)) continue;
        XHit *x = &out[i];
        memset(x, 0, sizeof *x);
        f32 pow = hb->damage * (brawl_fighter_move_mul(w, (Entity *)atk, hb, false) * brawl_hit_power_mul(w, atk, hb));
        x->credit = ai;
        x->group = hb->group;
        x->element = hb->element == 0 ? SM_EL_NORMAL : hb->element == BRAWL_ELEMENT_ELEC ? SM_EL_ELECTRIC : SM_EL_OPAQUE | hb->element;
        x->angle = hb->angle;
        x->flags = ((hb->flags & SM_HBF_GROUND) ? XHF_GROUND : 0) | ((hb->flags & SM_HBF_AIR) ? XHF_AIR : 0) |
                   ((hb->flags & SM_HBF_CLANK) ? XHF_CLANK : 0) | ((hb->flags & SM_HBF_REBOUND) ? XHF_REBOUND : 0) |
                   ((hb->flags & SM_HBF_NO_HITLAG) ? XHF_NO_HITLAG : 0) | ((hb->flags & SM_HBF_DIRECT) ? XHF_DIRECT : 0);
        x->damage = pow;
        x->kb_damage = pow;   // Brawl's knockback takes the power as dealt (resolve_hit)
        x->kbg = hb->kbg;
        x->bkb = hb->bkb;
        x->wkb = hb->wkb;
        x->kb_mul = 1.0F;
        x->hitlag_mul = hb->hitlag_mul;
        x->sdi_mul = hb->sdi_mul;
        x->shield_damage = hb->shield_damage;
        x->trip = hb->trip;
        x->dir = atk->posture.pos.x < t->posture.pos.x ? -1.0F : 1.0F;   // getDamageLr, toward the attacker
        x->priority = pow;
        x->pos = hb->pos;
        x->pos_prev = hb->state == SM_HB_SWEPT ? hb->pos_prev : hb->pos;
        x->radius = hb->radius;
        x->hitlag = (hb->flags & SM_HBF_NO_HITLAG) ? 0 : brawl_hitlag(w, atk, pow, brawl_hitlag_mul(w, atk, hb));
        x->native[0] = hb->game;
        x->native[1] = hb->element;
        x->native[2] = hb->flags;
        x->native[3] = (u32)hb->move;
        m |= 1u << i;
    }
    return m;
}

// What another game's victim (or a Brawl one, through the loopback) decided for our hitbox.
static void xg_back_hook(World *w, Entity *atk, const XHit *x, const XHitResult *r)
{
    if (atk->kind == SM_KIND_ARTICLE) {
        brawl_art_xg_back(w, atk, x, r);
        return;
    }
    if (x->hitbox < 0 || x->target < 0) return;
    const Hitbox *hb = &atk->hit.hb[x->hitbox];
    if (r->contact == SM_XC_HIT) hitbox_record_group(&atk->hit, hb->group, x->target, SM_REC_HURT, 0, SM_HIT_RECORDS);
    else if (r->contact == SM_XC_SHIELD) hitbox_record_group(&atk->hit, hb->group, x->target, SM_REC_SHIELD, 0, SM_HIT_RECORDS);
    else return;
    if (!r->cross) return;   // a Brawl victim: brawl_resolve_attacker reads the contact from the log
    BrawlExt *e = brawl_ext(atk);
    if (r->hitlag > e->xg_hitlag) e->xg_hitlag = r->hitlag;
    if (r->contact == SM_XC_SHIELD) {
        e->xg_shield = 1;
        e->xg_push_x = r->push_x;   // the last shield contact's, as brawl_resolve_attacker keeps its own
    }
}

static bool xg_test_shield(World *w, Entity *vic, const XHit *x)
{
    Hitbox hb;
    brawl_xg_decode(x, &hb);
    // (a counter's part is met as its own game's hits meet it: its sphere or the body; brawl_resolve_shield counters the contact)
    return test_shield_or_counter(w, &w->entities[x->attacker], &hb, vic);
}

static bool xg_test_hurt(World *w, Entity *vic, const XHit *x, u32 hurt)
{
    Hitbox hb;
    brawl_xg_decode(x, &hb);
    return test_hurt(w, &w->entities[x->attacker], &hb, vic, &vic->hit.hurt[hurt]);
}

static bool xg_test_clank(World *w, const XHit *mine, const XHit *theirs)
{
    (void)w;
    return hit_test_capsules(mine->pos_prev, mine->pos, mine->radius, theirs->pos_prev, theirs->pos, theirs->radius);
}

// A hit (on_hurt) or a shield contact (brawl_on_shield) of hitbox x, logged with its power; another
// game's attacker is told the hitlag and push Brawl gives its own (brawl_resolve_attacker's).
static void xg_in(World *w, Entity *vic, const XHit *x, u8 kind, u32 hurt)
{
    Hitbox hb;
    brawl_xg_decode(x, &hb);
    const Entity *atk = &w->entities[x->attacker];
    bool shield = kind == SM_XC_SHIELD;
    HitEvent *ev = hitlog_add(w, shield ? SM_HEV_SHIELD : SM_HEV_HIT, x->attacker, (s8)entity_index(w, vic));
    if (ev) {
        ev->hitbox = x->hitbox;
        if (!shield) ev->other = (s8)hurt;
        ev->damage = x->damage;
        ev->angle = x->angle;
        ev->xg = x->self;
    }
    XHitResult r;
    memset(&r, 0, sizeof r);
    r.contact = shield ? SM_XC_SHIELD : SM_XC_HIT;
    r.record = shield ? SM_REC_SHIELD : SM_REC_HURT;
    r.counted = 1;
    r.dealt = (s32)x->damage;
    if (xg_cross(atk, vic)) {
        f32 pow = x->damage;
        r.hitlag = (hb.flags & SM_HBF_NO_HITLAG) ? 0 : brawl_hitlag(w, vic, pow, brawl_hitlag_mul(w, vic, &hb));
        // (a counter's part: no shield stop or push here; the counter's own stop goes back from brawl_resolve_shield)
        if (shield && brawl_cext(vic)->counter) r.hitlag = 0;
        else if (shield) {
            f32 v = pow * brawl_ic_basic_f(w, vic, 3252) + brawl_ic_basic_f(w, vic, 3253);
            f32 sh_dir = atk->posture.pos.x < vic->hit.shield.pos.x ? 1.0F : -1.0F;
            r.push_x = v * -sh_dir;
        }
    }
    xg_back(w, x, &r);
}

// One side of a clank: its record and its event (brawl_on_clank); against another game's hitbox, its
// rebound and hitlag are worked out here from the other's power (brawl_resolve_attacker's rule).
static void xg_clank(World *w, Entity *self, const XHit *mine, Entity *other, const XHit *theirs, bool tester)
{
    (void)tester;
    s8 o = (s8)entity_index(w, other);
    hitbox_record_group(&self->hit, mine->group, o, SM_REC_CLANK, theirs->group, SM_HIT_RECORDS);
    HitEvent *ev = hitlog_add(w, SM_HEV_CLANK, (s8)entity_index(w, self), o);
    if (ev) {
        ev->hitbox = mine->hitbox;
        ev->other = theirs->hitbox;
        ev->damage = mine->priority;
        ev->angle = mine->angle;
        ev->xg = theirs->self;
    }
    if (!xg_cross(self, other)) return;
    BrawlExt *x = brawl_ext(self);
    const Hitbox *hb = &self->hit.hb[mine->hitbox];
    f32 pow = mine->priority, op = theirs->priority;
    if (self->situation == SM_GROUND) {
        if (!(pow - brawl_ic_basic_f(w, self, 2037) < op)) return;   // the winner takes nothing from it
        f32 p = pow > op ? pow : op;
        if (p > x->xg_reb_pow) {
            x->xg_reb_pow = p;
            x->xg_reb_dir = self->posture.pos.x < other->posture.pos.x ? 1.0F : -1.0F;
        }
        pow = x->xg_reb_pow;
    }
    if (!(hb->flags & SM_HBF_NO_HITLAG)) {
        s32 hl = brawl_hitlag(w, self, pow, brawl_hitlag_mul(w, self, hb));
        if (hl > x->xg_hitlag) x->xg_hitlag = hl;
    }
}

static s32 xg_hitlag_left(const World *w, const Entity *e)
{
    (void)w;
    return e->fighter.hitlag;   // counts down at the start of a tick; it moves on the tick it reaches 0
}

// A runtime piece struck (sm_piece.h): a fighter's hitbox with its staling (as xg_out deals it), an article's as
// it is.
static f32 xg_piece_damage(World *w, const Entity *atk, u32 hb)
{
    const Hitbox *h = &atk->hit.hb[hb];
    return atk->kind == SM_KIND_FIGHTER ? h->damage * (brawl_fighter_move_mul(w, (Entity *)atk, h, false) * brawl_hit_power_mul(w, atk, h)) : h->damage;
}

// --- hit sounds across games (crossgame.md §2.13; cosmetic) ---------------------------------------------------------
// Brawl's hit sound types (the hitbox's flags bits 9-13; soSoundModuleImpl::playDamageSE's table rows, brawl_audio.c
// hit_table, claim brawl.sound.hit-se-table) as the shared kinds: 1 punch, 2 kick, 3 sword, 4 coin, 5 the home-run bat,
// 6 the paper fan, 7 electric, 8 fire, 9 water, 11 bomb, 14 Ike's sword, 15 Dedede's hammer, 16 magic, 22 Lucario's aura;
// 0, 10 and 12 play nothing; the other fighters' own rows count as punches.
static u32 snd_out(u32 type)
{
    switch (type) {
    case 0: case 10: case 12: return SM_SK_NONE;
    case 2: return SM_SK_KICK;
    case 3: case 14: return SM_SK_SLASH;
    case 4: return SM_SK_COIN;
    case 5: return SM_SK_BAT;
    case 6: return SM_SK_FAN;
    case 7: return SM_SK_ELECTRIC;
    case 8: return SM_SK_FIRE;
    case 9: return SM_SK_WATER;
    case 11: return SM_SK_BOMB;
    case 15: return SM_SK_HEAVY;
    case 16: case 22: return SM_SK_MAGIC;
    default: return SM_SK_PUNCH;
    }
}
static u32 snd_in(u32 shared)
{
    switch (shared) {
    case SM_SK_KICK: return 2;
    case SM_SK_SLASH: return 3;
    case SM_SK_COIN: return 4;
    case SM_SK_BAT: return 5;
    case SM_SK_FAN: return 6;
    case SM_SK_ELECTRIC: return 7;
    case SM_SK_FIRE: return 8;
    case SM_SK_WATER: return 9;
    case SM_SK_BOMB: return 11;
    case SM_SK_MAGIC: return 16;
    default: return 1;   // punch, and ice and heavy blows (Dedede's hammer row is his own bank's)
    }
}

// Its own hitbox's flags (a fighter's or an article's, read off its entity this tick); a throw's hit has none here
static u32 snd_flags(const Entity *atk, const XHit *h)
{
    return h->hitbox >= 0 && h->hitbox < SM_HITBOXES ? atk->hit.hb[h->hitbox].game : 0;
}

static u32 xg_sound_kind(const World *w, const Entity *atk, const XHit *h)
{
    (void)w;
    u32 f = snd_flags(atk, h);
    return xsnd(snd_out((f >> 9) & 0x1F), (f >> 6) & 3);
}

static bool xg_play_hit(World *w, Entity *emitter, const Entity *atk, const XHit *h, bool native, u32 ks)
{
    u32 f = native ? snd_flags(atk, h) : (snd_in(xsnd_kind(ks)) << 9 | xsnd_level(ks) << 6);
    if (!((f >> 9) & 0x1F)) return false;   // (type 0: playHitSE plays nothing)
    brawl_sound_hit(w, emitter, h->attacker, f, h->damage > 0.0F ? h->damage : 1.0F);
    return true;
}

const XgRules kBrawlXgRules = {
    .sound_kind = xg_sound_kind,
    .play_hit = xg_play_hit,
    .piece_damage = xg_piece_damage,
    .clank_later_only = 0,
    .grab_priority = SM_XG_GRAB_BOTH,   // (the grab and a same-frame hit both resolve)
    .articles = 1,
    .capturable = brawl_xg_capturable,
    .test_grab = brawl_xg_test_grab,
    .capture = brawl_xg_capture,
    .held = brawl_xg_held,
    .thrown = brawl_xg_thrown,
    .hold_anchor = brawl_xg_hold_anchor,
    .held_hit = brawl_xg_held_hit,
    .release = brawl_xg_release,
    .egg = brawl_xg_egg,
    .hold_point = brawl_xg_hold_point,
    .holding = brawl_xg_holding,
    .let_go = brawl_xg_let_go,
    // (a reflect by another game's article: resolve_reflector reads its SM_HEV_REFLECT like its own)
    .out = xg_out,
    .back = xg_back_hook,
    .test_shield = xg_test_shield,
    .test_hurt = xg_test_hurt,
    .test_clank = xg_test_clank,
    .in = xg_in,
    .clank = xg_clank,
    .ledge_held = brawl_ledge_held,
    .ledge_release = brawl_ledge_release,
    .hitlag_left = xg_hitlag_left,
    .jostle_box = brawl_xg_jostle_box,
};


const HitRules kBrawlHitRules = {
    .place = place,
    .grab = brawl_grab_phase,
    .detect = detect,
    .resolve = { kResolve, SM_ARRAY_COUNT(kResolve) },
    .late = late,
};

// The throw's own hit on the held fighter (06 0F): no spark and no shake (those came with the hit before it), the damage body script and the
// quake of a strong launch. ref: soDamageTransactorActor::setupDamageStatusNormal (probe: Falcon's throws).
void brawl_throw_fx(World *w, Entity *v, s8 attacker, const BrawlDamage *d, u32 element)
{
    Hitbox hb;
    memset(&hb, 0, sizeof hb);
    hb.element = (u8)element;
    HitEvent hev;
    memset(&hev, 0, sizeof hev);
    hev.attacker = attacker;
    hev.other = 0;
    hit_fx(w, v, &hev, &hb, d->damage, d->knockback, d->lr, d->hitlag, d->level, d->level >= 3 && d->launch.y > 0.0F, false, false, BHF_F_THROW);
}
