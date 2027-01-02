// ult_hit.c — Ultimate's hit phases on the core hit layer (sm_hit.h): the ACMD hit ops, hurtboxes,
// hitboxes, grab boxes and the shield in world space, detection, and the trace export. The rules
// that resolve a contact (knockback, hitlag, hitstun, shield, clank) are in ult_damage.c.
//
// Collision objects as the probe reads them (probes/switch NOTES.md "Hits"): a hurtbox is a capsule
// between two offsets in a bone's space; its radius is the vl.prc size, which the collision scales by
// the fighter's `scale` (the shape's box is size · scale wide) while the stored size isn't. A sphere
// hitbox is swept from its last centre; a capsule hitbox (ATTACK with offset2) is the segment
// between its two centres, unswept.
#include <string.h>

#include "sm_mii.h"
#include "ult_acmd.h"
#include "ult_article.h"
#include "ult_ft_jack_art.h"
#include "ult_article_tier2.h"
#include "ult_ft_pikmin_art_chain.h"
#include <stdio.h>
#include <stdlib.h>
#include "ult_hit.h"
#include "ult_hash.h"
#include "sm_wide.h"
#include "ult_tune.h"
#include "ult_pickel.h"
#include "ult_lua.h"
#include "ult_lua_int.h"
#include "ult_work.h"
#include "ult_sound.h"
#include "ult_status.h"

bool ult_trace_hit_fields;

// --- ACMD arguments ---------------------------------------------------------------------------------
// SOP_GAME args: [0] call name CRC, [1] branch target, [2] flags, then (tag<<24 | high byte, low) pairs.
typedef struct UArg { u32 tag, hi, lo; } UArg;

static UArg uarg(const u32 *a, u32 n, u32 k)
{
    UArg r = { ULT_ARG_NONE, 0, 0 };
    u32 i = 3 + 2 * k;
    if (i + 1 < n) r = (UArg){ a[i] >> 24, a[i] & 0xFF, a[i + 1] };
    return r;
}

static f32 unum(UArg v)
{
    f32 f;
    if (v.tag == ULT_ARG_FLOAT) { memcpy(&f, &v.lo, 4); return f; }
    if (v.tag == ULT_ARG_INT || v.tag == ULT_ARG_CONST || v.tag == ULT_ARG_BOOL) return (f32)(s32)v.lo;
    return 0.0F;
}

static u64 uh40(UArg v) { return ((u64)v.hi << 32) | v.lo; }

static u32 crc(const char *s) { return ult_crc32(s, strlen(s)); }

static s16 bone_of(const UltChar *c, u64 h)
{
    s16 b = ult_bone_find(c, h);
    if (b >= 0) return b;
    if (h == ult_h40("virtualguardianf")) return ULT_BONE_VGF;
    if (h == ult_h40("virtualguardianb")) return ULT_BONE_VGB;
    return h == ult_h40("top") ? ULT_BONE_TOP : -1;
}

static u64 bone_hash(const UltChar *c, s16 b)
{
    if (b == ULT_BONE_TOP) return ult_h40("top");
    if (b == ULT_BONE_VGF) return ult_h40("virtualguardianf");
    if (b == ULT_BONE_VGB) return ult_h40("virtualguardianb");
    return b >= 0 && (u32)b < c->skel.njoints ? c->bone_hash[b] : 0;
}

static void mark_new(Entity *atk, u8 group, s8 v);
// macros::ATTACK(self, id, part, bone, damage, angle, kbg, fkb, bkb, size, x, y, z, x2, y2, z2,
// hitlag, sdi, setoff, lr_check, set_weight, shield_damage, trip, rehit, reflectable, absorbable,
// flinchless, disable_hitlag, direct, situation mask, category mask, part mask, friendly fire, attr,
// sound level, sound attr, region). ref: app::sv_animcmd::ATTACK -> AttackModule::set_attack.
// A weapon's (top_only): its only node is "top", the weapon's placement.
void ult_attack_op(World *w, Entity *e, const u32 *a, u32 n, u64 *attr, s32 move, u32 instance, bool top_only)
{
    const UltChar *c = ult_char(w, e);
#define TUNED(slot, k) ult_tune_move(w, e, a, (slot), unum(uarg(a, n, (k))))   /* the script's literal, or lab mode's edit of it (ult_tune.h) */
    u32 id = uarg(a, n, 1).lo;
    u32 part = uarg(a, n, 2).lo;
    if (id >= SM_HITBOXES) return;
    Hits *h = &e->hit;
    const bool activated = hitbox_activate(h, id, (u8)part);
    const bool lash_new = activated && !top_only && ult_ext(e)->status == 477 && !strcmp(c->base.name, "gaogaen");
    Hitbox *hb = &h->hb[id];
    // (the failure's box meets the fighter it holds in its own first record: the game lists the hit from the next one, sp_gaogaen_whip_rope 417; claim ult.gaogaen.failure-hit-list)
    const s32 lash_held = !top_only && ult_ext(e)->status == 484 && ult_ext(e)->catch_target >= 0 && !strcmp(c->base.name, "gaogaen") ? ult_ext(e)->catch_target : -1;
    if (lash_new) hitbox_clear_records(hb);   // (Alolan Whip's lash: the second box of the group, made the record after the first hit, does not share its list yet and hits too; sp_gaogaen_whip_rope 364, claim ult.gaogaen.lash-push)
    hb->bone = top_only ? ULT_BONE_TOP : bone_of(c, uh40(uarg(a, n, 3)));
    hb->damage = TUNED(ULT_MV_DAMAGE, 4);
    if (!top_only && id < ULT_POW_ADD_STATUS && ult_ext(e)->pow_add_serial == ult_ext(e)->status_serial) hb->damage += ult_ext(e)->pow_add[id];   // (AttackModule::add_power, claim ult.attack.add-power)
    hb->angle = (s16)TUNED(ULT_MV_ANGLE, 5);
    hb->kbg = TUNED(ULT_MV_KBG, 6);
    hb->wkb = TUNED(ULT_MV_WKB, 7);
    hb->bkb = TUNED(ULT_MV_BKB, 8);
    hb->radius = TUNED(ULT_MV_SIZE, 9);
    hb->offset = v3(TUNED(ULT_MV_X, 10), TUNED(ULT_MV_Y, 11), TUNED(ULT_MV_Z, 12));
    UArg x2 = uarg(a, n, 13);
    // a live box written again with the other shape (a capsule's sweep turned into a sphere) is a new hitbox in the game: its first record's pos_prev is its pos, as a fresh box's (Roy's up smash
    // frame 8, Mewtwo's and Falco's dash attack frame 11, Joker's up tilt frame 9: the capsule becomes a sphere); a re-issued box of the same shape sweeps on from where it stood (the same
    // fighters' next records, Joker's id 4 at frame 8). Claim ult.w52c.box-shape-fresh
    if (!activated && !top_only && hb->state != SM_HB_OFF && (x2.tag != ULT_ARG_NONE) != (hb->shape == SM_SHAPE_CAPSULE)) hb->state = SM_HB_NEW;
    if (x2.tag != ULT_ARG_NONE) {
        hb->shape = SM_SHAPE_CAPSULE;
        hb->offset2 = v3(ult_tune_move(w, e, a, ULT_MV_X2, unum(x2)), TUNED(ULT_MV_Y2, 14), TUNED(ULT_MV_Z2, 15));
    } else {
        hb->shape = SM_SHAPE_SPHERE;
        hb->offset2 = v3(0.0F, 0.0F, 0.0F);
    }
    hb->hitlag_mul = TUNED(ULT_MV_HITLAG, 16);
    hb->sdi_mul = TUNED(ULT_MV_SDI, 17);
    u32 setoff = uarg(a, n, 18).lo, lr = uarg(a, n, 19).lo;
    hb->shield_damage = TUNED(ULT_MV_SHIELD, 21);
    hb->trip = TUNED(ULT_MV_TRIP, 22);
    hb->rehit = (u8)unum(uarg(a, n, 23));
    u32 sit = uarg(a, n, 29).lo;
    hb->flags = 0;
    if (!activated && !top_only && e->kind == SM_KIND_FIGHTER && (!strcmp(c->base.name, "simon") || !strcmp(c->base.name, "richter"))) hb->flags |= ULT_HBF_REPL;   // (keyed: the other fighters' re-issued boxes are tested at once, sp_ike_quick, sp_palutena_counter and 28 more regressed with a general rule; claim ult.hit.reissue-wait)
    if (sit & 1) hb->flags |= SM_HBF_GROUND;
    if (sit & 2) hb->flags |= SM_HBF_AIR;
    if (uarg(a, n, 20).lo) hb->flags |= ULT_HBF_SET_WEIGHT;
    if (lr == 0) hb->flags |= ULT_HBF_LR_POS;
    if (uarg(a, n, 24).lo) hb->flags |= SM_HBF_REFLECTABLE;
    if (uarg(a, n, 25).lo) hb->flags |= SM_HBF_ABSORBABLE;
    if (uarg(a, n, 26).lo) hb->flags |= SM_HBF_FLINCHLESS;
    if (uarg(a, n, 27).lo) hb->flags |= SM_HBF_NO_HITLAG | ULT_HBF_NO_HITSET;
    if (uarg(a, n, 28).lo) hb->flags |= SM_HBF_DIRECT;
    // ATTACK_SETOFF_KIND_OFF 0, ON 1, THRU 2: every hitbox meets others (a clank); THRU goes on
    // through it, OFF stops, ON stops and rebounds (ult_on_clank)
    hb->flags |= SM_HBF_CLANK;
    if (setoff == 1) hb->flags |= SM_HBF_REBOUND;
    hb->game = (setoff & 0xF) | (lr & 0xF) << 4 | (uarg(a, n, 30).lo & 0xFFFF) << 8;
    hb->part = (u8)uarg(a, n, 31).lo;
    ult_sound_attack(hb, a, n);   // its hit sound (ult_sound.h)
    attr[id] = uh40(uarg(a, n, 33));
    hb->move = move;
    hb->instance = instance;
    if (lash_held >= 0 && lash_held < w->nentities) {
        hitbox_record_group(h, hb->group, (s8)lash_held, SM_REC_HURT, 0, SM_HIT_RECORDS);
        mark_new(e, hb->group, (s8)lash_held);
    }
#undef TUNED
}

// The sword fighters' Double-Edge / Dancing Blade string (side special, parts 2 to 4: special_s2_hi / _lw / _s ..) stales as ONE move with its first part: the second to fourth
// hits of Chrom's string took the first's recency term (3.5910 .. 3.1122 .. 3.7599 .. 4.6912 = 1.05 -> 0.91 -> 0.82455 -> 0.7482 of the fresh values, sp_chrom_hit 335 .. 393); claim ult.hit.stale-dance-parts
static u64 dance_stale_kind(const World *w, const Entity *e, u64 kind)
{
    const char *nm = ult_char(w, e)->base.name;
    if (!strcmp(nm, "jack")) {   // Joker's Gun: the second and third shot of one status (special_n_2 / _3, one motion each) stale by the first (claim ult.jack.gun-stale-kind)
        if (kind == ult_h40("special_n_2") || kind == ult_h40("special_n_3")) return ult_h40("special_n");
        if (kind == ult_h40("special_air_n_2") || kind == ult_h40("special_air_n_3")) return ult_h40("special_air_n");
        return kind;
    }
    if (!strcmp(nm, "brave")) {   // Hero's Zap / Zapple / Kazap and its append are one move in the queue (the statuses' LOG_ATTACK_KIND_SPECIAL_S): the Kazap's boxes stale by the Zap's use,
        // 4 x 1.092 = 4.368 at 640 of sp_brave_pt_s2 (claim ult.brave.zap-stale)
        static const char *const zs[] = { "special_s1", "special_s2", "special_s3", "special_s32", "special_air_s1", "special_air_s2", "special_air_s3", "special_air_s32" };
        for (u32 i = 0; i < sizeof zs / sizeof *zs; i++)
            if (kind == ult_h40(zs[i])) return ult_h40("special_s1");
        return kind;
    }
    if (strcmp(nm, "chrom") && strcmp(nm, "marth") && strcmp(nm, "lucina") && strcmp(nm, "roy")) return kind;
    static const char *const suf[] = { "", "_hi", "_lw", "_s" };
    for (int air = 0; air < 2; air++)
        for (int part = 2; part <= 4; part++)
            for (int s = 0; s < 4; s++) {
                char buf[40];
                snprintf(buf, sizeof buf, "%s%d%s", air ? "special_air_s" : "special_s", part, suf[s]);
                if (kind == ult_h40(buf)) return ult_h40(air ? "special_air_s1" : "special_s1");
            }
    return kind;
}

static void op_attack(World *w, Entity *e, const u32 *a, u32 n)
{
    UltExt *x = ult_ext(e);
    // staleness identity: the attack (motion kind) and this use of it
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    // Jigglypuff's Rollout past the floor's end (SPECIAL_N_ROLL_AIR 484): the air script's ATTACK finds box 0 of the ground roll (its offset outlives the status change) and the game keeps the ground box's offset
    // (y 5.0, not the air script's 7.0; sp_purin_roll_shield 429); the other fields (damage: the loop's set_power writes it) are the same. Claim ult.purin.roll-air-main
    u32 pid = uarg(a, n, 1).lo;
    bool keep_off = pid < SM_HITBOXES && e->hit.hb[pid].offset.y != 0.0F && x->frame < 1.0F && !strcmp(ult_char(w, e)->base.name, "purin") && x->status == 484;
    Vec3 off0 = keep_off ? e->hit.hb[pid].offset : v3(0.0F, 0.0F, 0.0F);
    ult_attack_op(w, e, a, n, x->hb_attr, m ? (s32)(u32)dance_stale_kind(w, e, m->kind) : -1, x->attack_instance * 4096u + (x->status_serial & 4095u), false);   // (the use: the attack and the status run)
    if (keep_off) e->hit.hb[pid].offset = off0;
    // The Bomber's rebound box (SPECIAL_S_HIT_END, 0x1E2) sets disable_hitlag (the 27th argument) and still stops both sides for the formula's frames (sp_peach_hit_smash 348: hitlag 13 on
    // both, hitstop 14); the flag is read as the attacker's own and only for a weak multi-hit string (Chrom's dance), so it is dropped here. Fitted, claim ult.peach.bomber-hitlag
    // Ryu's and Ken's down throw (THROW, ATTACK id 0 with set_catch_only at frame 18) names disable_hitlag too, and both fighters stop for the formula's frames all the same
    // (sp_ken_nrm_grab_d 550: hitlag 11 on both = floor((3.15 x 0.65 + 6) x 1.5) - 1); claim ult.ryu.throw-hitlag, fitted
    // Pac-Man's down throw (three 1.5 hits, one tick of hitlag each on both fighters in sp_pacman_nrm_grab_d 582 / 591 / 600): the same, claim ult.pacman.throw-hitlag
    if (x->status == UST_THROW && e->kind == SM_KIND_FIGHTER) {
        const char *nm = ult_char(w, e)->base.name;
        u32 id = uarg(a, n, 1).lo;
        if ((!strcmp(nm, "ryu") || !strcmp(nm, "ken") || !strcmp(nm, "pacman") || !strcmp(nm, "edge")) && id < SM_HITBOXES) e->hit.hb[id].flags &= ~(u32)SM_HBF_NO_HITLAG;
    }
    // Diddy's Monkey Flip scratch (SPECIAL_S_STICK_ATTACK 0x1E9, frame 18, set_catch_only_all) names disable_hitlag as well, and both fighters stop 11 ticks
    // (sp_diddy_s_kick 598: floor((3.78 x 0.65 + 6) x 1.5) - 1); claim ult.diddy.cling-attack
    if (x->status == 0x1E9 && e->kind == SM_KIND_FIGHTER && !strcmp(ult_char(w, e)->base.name, "diddy")) {
        u32 id = uarg(a, n, 1).lo;
        if (id < SM_HITBOXES) e->hit.hb[id].flags &= ~(u32)SM_HBF_NO_HITLAG;
    }
    if (x->status == 0x1E2) {
        const char *nm = ult_char(w, e)->base.name;
        u32 id = uarg(a, n, 1).lo;
        if ((!strcmp(nm, "peach") || !strcmp(nm, "daisy")) && id < SM_HITBOXES) e->hit.hb[id].flags &= ~(u32)SM_HBF_NO_HITLAG;
    }
    // Sephiroth's pummel (CATCH_ATTACK, 61) names disable_hitlag as well and both fighters stop 14 ticks (sp_edge_nrm_grab_f 516): claim ult.w51e.edge-pummel-hitlag, fitted
    if (x->status == 61 && e->kind == SM_KIND_FIGHTER && !strcmp(ult_char(w, e)->base.name, "edge")) {
        u32 id = uarg(a, n, 1).lo;
        if (id < SM_HITBOXES) e->hit.hb[id].flags &= ~(u32)SM_HBF_NO_HITLAG;
    }
}

// macros::CATCH(self, id, bone, size, x, y, z, x2, y2, z2, status, situation mask)
static void op_catch(World *w, Entity *e, const u32 *a, u32 n)
{
    UltExt *x = ult_ext(e);
    u32 id = uarg(a, n, 1).lo;
    if (id >= ULT_GRABBOXES) return;
    UltGrabBox *g = &x->grab[id];
    memset(g, 0, sizeof *g);
    g->active = 1;
    g->bone = bone_of(ult_char(w, e), uh40(uarg(a, n, 2)));
    g->size = unum(uarg(a, n, 3));
    g->offset = v3(unum(uarg(a, n, 4)), unum(uarg(a, n, 5)), unum(uarg(a, n, 6)));
    UArg x2 = uarg(a, n, 7);
    g->capsule = x2.tag != ULT_ARG_NONE;
    g->offset2 = g->capsule ? v3(unum(x2), unum(uarg(a, n, 8)), unum(uarg(a, n, 9))) : g->offset;
    // the situation mask (bits 0, 1) and the victim's status argument (9 bits: _pad1[1] and bit 7 of `situation`), claim ult.catch.box-status
    u32 vs = uarg(a, n, 10).lo;
    g->_pad1[1] = (u8)vs;
    g->situation = (u8)((uarg(a, n, 11).lo & 3u) | (vs & 0x100u ? 0x80u : 0u));
    g->fresh = 1;
}

// macros::SEARCH(self, id, part, bone, size, x, y, z, x2, y2, z2, kind mask, hit status mask, count, situation, category, part mask, bool): a search sphere on a bone. Only Peach and Daisy read
// theirs (the Bomber's contact, ult_grab_phase); it lives in the last catch slot with `_pad1[0]` = 1 and never shows in the trace (claim ult.peach.bomber-search)
static void op_search(World *w, Entity *e, const u32 *a, u32 n)
{
    const char *nm = ult_char(w, e)->base.name;
    if (strcmp(nm, "peach") && strcmp(nm, "daisy")) return;
    UltExt *x = ult_ext(e);
    UltGrabBox *g = &x->grab[ULT_GRABBOXES - 1];
    memset(g, 0, sizeof *g);
    g->active = 1;
    g->_pad1[0] = 1;
    g->bone = bone_of(ult_char(w, e), uh40(uarg(a, n, 3)));
    g->size = unum(uarg(a, n, 4));
    g->offset = g->offset2 = v3(unum(uarg(a, n, 5)), unum(uarg(a, n, 6)), unum(uarg(a, n, 7)));
    g->situation = (u8)uarg(a, n, 14).lo;
    g->fresh = 1;
}

// The reflector's attack multiplier: the table's attack_mul. Zelda's param_reflector has none: Nayru's Love's is param_special_n's reflector_attack_mul (1.25);
// read as 0, every projectile she reflected did no damage (the owner's playtest of 2026-11-21; claim ult.zelda.nayru-reflect-power). Of the roster's
// param_reflector tables only Zelda's lacks attack_mul (Ness's and Lucas's PSI Magnet has no such table).
f32 ult_reflector_attack_mul(World *w, Entity *e, const char *tab)
{
    f32 m = ult_vl(w, e, tab, "attack_mul");
    if (m <= 0.0F) m = ult_vl(w, e, "param_special_n", "reflector_attack_mul");
    return m;
}

void ult_reflector_script(World *w, Entity *e, bool on)
{
    Reflector *r = &e->hit.reflect;
    if (!on) {
        r->mode = 0;
        return;
    }
    f32 sc = ult_fp(w, e, "scale");
    // a fighter with a body reflector (Palutena's Reflect Barrier: size 11.5 against the staff's 3.8) asks for that table (claim ult.hit.reflector-body)
    const char *tab = ult_vl(w, e, "param_reflector_body", "size") > 0.0F ? "param_reflector_body" : "param_reflector";
    // Pit's and Dark Pit's Electroshock Arm: the side special's own table (node, offset, size; the multipliers are the plain 1, the limit 50; claim ult.pit.reflector-data)
    bool plain = false;
    if (ult_vl(w, e, tab, "size") <= 0.0F && ult_vl(w, e, "special_s_reflector_data", "size") > 0.0F) tab = "special_s_reflector_data", plain = true;
    f32 ox = ult_vl(w, e, tab, "offset_x"), oy = ult_vl(w, e, tab, "offset_y"), oz = ult_vl(w, e, tab, "offset_z");
    r->mode = (u8)((r->mode & SM_RFL_ABSORB) | SM_RFL_REFLECT);   // (an absorber on at the same time keeps its bit: Oil Panic)
    r->keep_owner = 0;
    r->bone = ULT_BONE_TOP;
    r->offset = v3(ox, oy > 0.0F ? oy : 6.5F, oz);   // (Fox's table has no offsets: his fitted height, claim ult.fox.reflector-shape)
    // a table whose node is a joint (Zelda's hip) puts the sphere on it with the table's offsets: on "top" at Fox's fitted height Nayru's Love reflected Fox's laser a record late
    // (sp_zelda_nayru_reflect 316; PB-X-ULTSIM, claim ult.zelda.reflector-hip)
    if (!plain && !strcmp(tab, "param_reflector") && ult_char(w, e)->reflector_node > 0) r->bone = (s16)(ult_char(w, e)->reflector_node - 1), r->offset = v3(ox, oy, oz);
    r->radius = (ult_vl(w, e, tab, "size") > 0.0F ? ult_vl(w, e, tab, "size") : ult_vl(w, e, tab, "radius")) * sc;   // (Game & Watch's table names it radius)
    r->dmg_mul = ult_reflector_attack_mul(w, e, tab);
    r->speed_mul = ult_vl(w, e, tab, "speed_mul");
    r->max_damage = (s32)ult_vl(w, e, tab, "limit");
    if (plain) r->dmg_mul = r->speed_mul = 1.0F, r->max_damage = 50;
    r->pos = v3(e->posture.pos.x + (f32)e->posture.facing * oz * sc, e->posture.pos.y + r->offset.y * sc, 0.0F);
    if (ult_jack_guard(w, e) || ult_jack_reflecting(w, e)) {   // Joker with Arsene: Makarakarn's sphere (also in SPECIAL_LW2_REFLECTOR, whose script puts it up at frame 1), the customize row 1 of param_special_lw (claim ult.jack.guard-counter)
        r->offset = v3(0.0F, ult_vl_at(w, e, "param_special_lw", 1, "reflector_offset1_y"), ult_vl_at(w, e, "param_special_lw", 1, "reflector_offset1_z"));
        r->radius = ult_vl_at(w, e, "param_special_lw", 1, "reflector_radius_size") * sc;
        r->dmg_mul = ult_vl_at(w, e, "param_special_lw", 1, "reflector_attack_power_mul");
        r->speed_mul = ult_vl_at(w, e, "param_special_lw", 1, "reflector_speed_mul");
        r->max_damage = (s32)ult_vl_at(w, e, "param_special_lw", 1, "reflector_attack_power_max");
        r->pos = v3(e->posture.pos.x + (f32)e->posture.facing * r->offset.z * sc, e->posture.pos.y + r->offset.y * sc, 0.0F);
    }
}

// AttackModule::set_add_reaction_frame(self, id, frames, bool) on a fighter's own hitbox (claim ult.hit.add-reaction-fighter): the frames added to the victim's reaction, kept per hitbox in the
// fighter's work ints 0x100000E0 + id (in thousandths); a new ATTACK on the id or the hitboxes' clearing forgets them
#define REACT_ADD_ID 0x100000E0u
static void react_add_forget(Entity *e, u32 id)
{
    if (id < SM_HITBOXES) (void)ult_wk_set_int(ult_ext(e), REACT_ADD_ID + id, 0), ult_ext(e)->ink_box[id] = 0;   // (and the box's ink, ult_hit_ink_value)
}

// AttackModule::set_ink_value(self, id, ink) on a fighter's own hitbox (Inkling's smash attacks): the ink the box leaves on the fighter it hits, kept per hitbox in UltExt.ink_box (in
// tenths), forgotten with the box (claim ult.inkling.ink-melee). Not in the work-int bank: its free cells are taken (0x100000E8 + id once put box 7's ink on 0x100000EF, the shared slow
// model's rate and length, ult_brave.c SLOW_SET_ID, and every clearing of the boxes ended a Witch Time / Foresight slow)
f32 ult_hit_ink_value(const Entity *e, u32 hitbox)
{
    return hitbox < SM_HITBOXES ? (f32)ult_cext(e)->ink_box[hitbox] / 10.0F : 0.0F;
}

f32 ult_hit_react_add(const Entity *e, u32 hitbox)
{
    s32 v = 0;
    if (hitbox >= SM_HITBOXES || !ult_wk_get_int(ult_cext(e), REACT_ADD_ID + hitbox, &v)) return 0.0F;
    return (f32)v * 0.001F;
}

void ult_hit_clear_attacks(Entity *e)
{
    hitbox_clear_all(&e->hit);
    for (u32 i = 0; i < SM_HITBOXES; i++) react_add_forget(e, i);
}

void ult_hit_clear_grabs(Entity *e)
{
    UltExt *x = ult_ext(e);
    memset(x->grab, 0, sizeof x->grab);
}

void ult_hit_add_power(Entity *e, u32 id, f32 v)
{
    UltExt *x = ult_ext(e);
    if (id >= ULT_POW_ADD_STATUS) return;
    if (x->pow_add_serial != x->status_serial) memset(x->pow_add, 0, sizeof x->pow_add), x->pow_add_serial = x->status_serial;
    // (a second add_power on the same id replaces the first: Donkey Kong's punch script makes its boxes again for Kirby and adds the charge's power again, 18 not 26, sp_kirby_copy_donkey 619;
    // claim ult.attack.add-power-set)
    if (e->hit.hb[id].state != SM_HB_OFF) e->hit.hb[id].damage += v - x->pow_add[id];
    x->pow_add[id] = v;
}

// Attack ids 8 and 9 (the engine keeps 8 boxes; the game's AttackModule more) put on 4 and 5 while this is set: Bayonetta's shot scripts that make
// SHOOTING_ATTACK_ID_02 / _03 (ult_ft_bayonetta_guns.c sets it around them; set and cleared within the one call, never across ticks)
bool ult_hit_id_shift;

bool ult_hit_script(World *w, Entity *e, u32 op, const u32 *a, u32 n)
{
    u32 name = n > 0 ? a[0] : 0;
    u32 shifted[96];
    if (ult_hit_id_shift && n > 6 && n <= 96 && (a[6] == 8u || a[6] == 9u) &&
        (name == crc("macros::ATTACK") || name == crc("AttackModule::clear") || name == crc("macros::ATTACK_IGNORE_THROW"))) {
        memcpy(shifted, a, n * sizeof *a);
        shifted[6] -= 4u;
        a = shifted;
    }
    // ATTACK_IGNORE_THROW: ATTACK with the same arguments, a hitbox the thrown fighter doesn't meet (a held fighter is out of every other hitbox's reach already, hit_may_meet);
    // Mario's back throw swings one over the whole spin (hits_pummel_throw_b 483 .. 509; claim ult.grab.ignore-throw)
    if (op == ULT_SOP_HITBOX && (name == crc("macros::ATTACK") || name == crc("macros::ATTACK_IGNORE_THROW"))) {
        op_attack(w, e, a, n);
        react_add_forget(e, uarg(a, n, 1).lo);
        // (the game lists the held fighter in the new hitbox's hit list from its first record: hit [1])
        s8 held = ult_reflet_drain_target(w, e, NULL) ? -1 : ult_cext(e)->catch_target;   // (Nosferatu's drain meets the fighter it holds: not listed before it hits, ult.reflet.nosferatu-drain)
        u32 id = uarg(a, n, 1).lo;
        if (held < 0 && id < SM_HITBOXES && ult_reflet_drain_target(w, e, NULL)) e->hit.hb[id].rehit = ult_reflet_drain_rehit(w, e);   // (and re-hits at the serial hit frame of the match's size)
        // (Kazuya's Rage Drive makes a hit box and an ATTACK_IGNORE_THROW one in the same group on its ground frame (ATTACK_RAGE_GROUND 512) and the first hits the held fighter: it is not listed
        // by the second, only by its own contact: sp_demon_w38_rage_lw 509; claim ult.demon.rage-drive)
        if (name != crc("macros::ATTACK") && held >= 0 && id < SM_HITBOXES && !(ult_cext(e)->status == 512 && ult_cext(&w->entities[held])->status == 458)) hitbox_record_group(&e->hit, e->hit.hb[id].group, held, SM_REC_HURT, 0, SM_HIT_RECORDS);
        return true;
    }
    if (op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::clear_all")) { ult_hit_clear_attacks(e); return true; }
    // AttackModule::set_attack_reference_joint_id(self, joint, ATTACK_DIRECTION_* x3): the joint and axes the hit effects' frame is taken from (575 calls in 48
    // modules, 547 of them in expression scripts; Cloud's, Marth's, Link's swords). Kept until the status change (ult_game.c); read only by the presentation
    // (ult_hitdir.c). ref: main 13.0.2 AttackModule impl slot 0x4c8 (stores +0x1f8 joint, +0x200 .. +0x208 axes; slot 0x4d0 "has one" = axis 0 != NONE); claim ult.vfx.hit-dir
    if (op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::set_attack_reference_joint_id")) {
        if (e->kind != SM_KIND_FIGHTER) return true;
        UltExt *x = ult_ext(e);
        u64 j = uh40(uarg(a, n, 1));
        x->atk_ref_bone = ult_bone_find(ult_char(w, e), j);
        if (x->atk_ref_bone < 0 && j == 0x031ed91fcaull) x->atk_ref_bone = -2;   // ("top": the object's own frame, no bone of the skeleton; Mario's jab, Cloud's specials)
        for (u32 k = 0; k < 3; k++) {
            UArg v = uarg(a, n, 2 + k);
            x->atk_ref_ax[k] = (u8)(v.tag != ULT_ARG_NONE && v.lo <= 5u ? v.lo + 1u : 0u);
        }
        return true;
    }
    if (op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::set_catch_only_all")) {
        // (self, bool catch only, bool): every active hitbox meets only the fighter held by this one
        for (u32 i = 0; i < SM_HITBOXES; i++)
            if (e->hit.hb[i].state != SM_HB_OFF) {
                if (uarg(a, n, 1).lo) e->hit.hb[i].flags |= ULT_HBF_CATCH_ONLY;
                else e->hit.hb[i].flags &= ~ULT_HBF_CATCH_ONLY;
            }
        return true;
    }
    // AttackModule::set_no_damage_fly_smoke_all(self, bool, bool): every active box's hit asks no flight smoke (the damage log's no_damage_fly_smoke; claim ult.hit.no-fly-smoke).
    // A new ATTACK clears it (op_attack sets the flags afresh), as the scripts set it again after every ATTACK (Mario's up special, 21 fighters' scripts)
    if (op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::set_no_damage_fly_smoke_all")) {
        for (u32 i = 0; i < SM_HITBOXES; i++)
            if (e->hit.hb[i].state != SM_HB_OFF) {
                if (uarg(a, n, 1).lo) e->hit.hb[i].flags |= ULT_HBF_NO_FLY_SMOKE;
                else e->hit.hb[i].flags &= ~ULT_HBF_NO_FLY_SMOKE;
            }
        return true;
    }
    // AttackModule::set_attack_height_all(self, AttackHeight, bool): the victim's damage motion takes this height (ATTACK_HEIGHT_LOW 0, MIDDLE 1, HIGH 2, the same order as the
    // hurtboxes' heights) instead of the hurtbox's (claim ult.hit.attack-height: Mario's down tilt and down smash hit low whatever the hurtbox, hits_tilt_d 385)
    if (op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::set_attack_height_all")) {
        u32 h = uarg(a, n, 1).lo;
        for (u32 i = 0; i < SM_HITBOXES; i++)
            if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].flags = (e->hit.hb[i].flags & ~ULT_HBF_HEIGHT_MASK) | ((h < 3 ? h + 1u : 0u) << ULT_HBF_HEIGHT_SHIFT);
        return true;
    }
    // AttackModule::set_size(self, id, size): the hitbox's radius (Ryu's Tatsumaki shrinks its box to 0.1 on its frame 9); AttackModule::set_target_category(self, id, mask): a mask without
    // COLLISION_CATEGORY_MASK_FIGHTER (0x1; NO_IF 0x2A) leaves the box hitting no fighter (claim ult.acmd.attack-size)
    // AttackModule::set_attack_level(self, id, level): SAVING_LV_1 0, _2 1, _3 2; the Focus Attack's boxes above 0 crumple the victim
    if (op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::set_attack_level")) {
        u32 id = uarg(a, n, 1).lo;
        if (id < SM_HITBOXES && e->hit.hb[id].state != SM_HB_OFF) {
            if (uarg(a, n, 2).lo) e->hit.hb[id].flags |= ULT_HBF_SAVING;
            else e->hit.hb[id].flags &= ~ULT_HBF_SAVING;
        }
        return true;
    }
    if (op == ULT_SOP_HITBOX_MOD && name == crc("macros::ATK_POWER")) {
        // ATK_POWER(self, id, power): AttackModule::set_power, the box's damage from now on (Min Min's down tilt drops 5 / 5 / 7 to 3.5 / 3.5 / 5.5 at frame 15, sp_tantan_tilt 495;
        // claim ult.attack.atk-power)
        u32 id = uarg(a, n, 1).lo;
        if (id < SM_HITBOXES && e->hit.hb[id].state != SM_HB_OFF) e->hit.hb[id].damage = unum(uarg(a, n, 2));
        return true;
    }
    if (op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::set_lr_check_front_lr")) {
        u32 id = uarg(a, n, 1).lo;
        if (id < SM_HITBOXES && e->hit.hb[id].state != SM_HB_OFF) e->hit.hb[id].flags |= ULT_HBF_FRONT_LR;
        return true;
    }
    if (op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::set_size")) {
        u32 id = uarg(a, n, 1).lo;
        if (id < SM_HITBOXES && e->hit.hb[id].state != SM_HB_OFF) e->hit.hb[id].radius = unum(uarg(a, n, 2));
        return true;
    }
    if (op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::set_add_reaction_frame")) {
        u32 id = uarg(a, n, 1).lo;
        // (fitted: Hero's forward tilt sets 3 on the ids 1 and 3 and its id 0 box adds 3 to Fox's reaction, sp_brave_vk_slow 1079: the call reaches the ids up to the one it names)
        // (Kazuya's second jab names the id 0 and the hit of the id 1 box adds 11 as well, sp_demon_jabs 400: every box of the fighter takes it; claim ult.demon.reaction-all)
        (void)id;
        for (u32 i = 0; i < SM_HITBOXES; i++) (void)ult_wk_set_int(ult_ext(e), REACT_ADD_ID + i, (s32)(unum(uarg(a, n, 2)) * 1000.0F + 0.5F));
        return true;
    }
    // AttackModule::set_add_reaction_frame_revised(self, id, frames, bool) on a fighter's own hitbox: the frames added to that box's reaction only (Kazuya's jab adds 8 to the ids 0 .. 4: Fox's
    // hit stun 20 = 12 + 8, sp_demon_jab 346; claim ult.demon.reaction-revised)
    if (op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::set_add_reaction_frame_revised")) {
        u32 id = uarg(a, n, 1).lo;
        if (id < SM_HITBOXES) (void)ult_wk_set_int(ult_ext(e), REACT_ADD_ID + id, (s32)(unum(uarg(a, n, 2)) * 1000.0F + 0.5F));
        return true;
    }
    if (op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::set_ink_value")) {
        u32 id = uarg(a, n, 1).lo;
        f32 v = unum(uarg(a, n, 2)) * 10.0F + 0.5F;
        if (id < SM_HITBOXES) ult_ext(e)->ink_box[id] = (u16)(v < 0.0F ? 0.0F : v > 65535.0F ? 65535.0F : v);
        return true;
    }
    if (op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::set_target_category")) {
        u32 id = uarg(a, n, 1).lo;
        if (id < SM_HITBOXES && e->hit.hb[id].state != SM_HB_OFF) {
            if (uarg(a, n, 2).lo & 1u) e->hit.hb[id].flags &= ~ULT_HBF_CATCH_ONLY;
            else e->hit.hb[id].flags |= ULT_HBF_CATCH_ONLY;
        }
        return true;
    }
    if (op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::clear")) {
        u32 id = uarg(a, n, 1).lo;
        if (id < SM_HITBOXES) e->hit.hb[id].state = SM_HB_OFF;
        return true;
    }
    // macros::WHOLE_HIT(self, HIT_STATUS_*): the whole body's hit status (NORMAL 0, INVINCIBLE 1, XLU 2, OFF 3; Luigi's Cyclone is invincible on its frames 4 .. 8: claim ult.acmd.whole-hit).
    // The status change resets it (ult_game.c)
    if (op == ULT_SOP_HURTBOX && name == crc("macros::WHOLE_HIT")) {
        e->hit.body.state = (u8)(SM_HURT_NORMAL + (uarg(a, n, 1).lo & 3u));
        return true;
    }
    // macros::HIT_NODE(self, node, HIT_STATUS_*): the hurtboxes on that bone (Mario's up smash: the head XLU on its frames 4 .. 20); HitModule::set_status_all(self, status, 0): every
    // hurtbox. The status change resets them (ult_game.c). (claim ult.acmd.hit-node: hits_tumble_land 399 .. 416, Mario's hurtbox 1 intangible)
    if (op == ULT_SOP_HURTBOX && (name == crc("macros::HIT_NODE") || name == crc("HitModule::set_status_all"))) {
        bool all = name != crc("macros::HIT_NODE");
        u64 node = all ? 0 : uh40(uarg(a, n, 1));
        u32 st = uarg(a, n, all ? 1 : 2).lo & 3u;
        const UltChar *c = ult_char(w, e);
        for (u32 i = 0; i < c->nhurt && i < e->hit.body.nhurt; i++)
            if ((all && (st != 0 || !c->hurt[i].off)) || (!all && c->hurt[i].node == node)) e->hit.hurt[i].state = (u8)(SM_HURT_NORMAL + st);
        return true;
    }
    // AttackModule::set_vec_target_pos(self, id, bone, Vector2f target, frames, bool): the hitbox pulls its victim toward the target (relative to the attacker, x forward) over that
    // many frames: its angle becomes 368 (Luigi's Cyclone, whose ATTACKs say 367 and whose traced hitboxes say 368; claim ult.hit.vec-target)
    if (op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::set_vec_target_pos")) {
        u32 id = uarg(a, n, 1).lo;
        f32 vx = 0.0F, vy = 0.0F;
        if (id < SM_HITBOXES && e->hit.hb[id].state != SM_HB_OFF && ult_acmd_vec(uarg(a, n, 3).lo, &vx, &vy)) {
            Hitbox *hb = &e->hit.hb[id];
            hb->angle = 368;
            if (hb->shape == SM_SHAPE_CAPSULE) {   // (a capsule keeps its second end: the target rides in the unused high bits of the cosmetic sound word, 1/16 steps, 11 bits each; Pit's up tilt, claim ult.hit.vec-target-capsule)
                s32 qx = (s32)(vx * 16.0F + (vx < 0.0F ? -0.5F : 0.5F)), qy = (s32)(vy * 16.0F + (vy < 0.0F ? -0.5F : 0.5F));
                hb->sound = (hb->sound & 0x3FFu) | ((u32)qx & 0x7FFu) << 10 | ((u32)qy & 0x7FFu) << 21;
            } else {
                hb->offset2 = v3(vx, vy, 0.0F);   // (a sphere's offset2 is unused; the pull's target)
            }
            hb->game = (hb->game & 0x00FFFFFFu) | (uarg(a, n, 4).lo & 0xFFu) << 24;
        }
        return true;
    }
    if (op == ULT_SOP_GRAB && name == crc("macros::CATCH")) { op_catch(w, e, a, n); return true; }
    if (op == ULT_SOP_DAMAGE && name == crc("macros::SEARCH")) { op_search(w, e, a, n); return true; }
    // grab!(self, 0x2711, id): that one catch box off (Yoshi's Egg Lay drops the third box at frame 17 and keeps the tongue's two); grab!(self, 0x2712) and clear_all: every box
    // (claim ult.hit.grab-clear-id)
    if (op == ULT_SOP_GRAB && name == crc("grab!") && uarg(a, n, 1).lo == 0x2711u && n > 3) {
        u32 id = uarg(a, n, 2).lo;
        if (id < ULT_GRABBOXES) memset(&ult_ext(e)->grab[id], 0, sizeof ult_ext(e)->grab[id]);
        return true;
    }
    if (op == ULT_SOP_GRAB && (name == crc("grab!") || name == crc("GrabModule::clear_all"))) { ult_hit_clear_grabs(e); return true; }
    if (op == ULT_SOP_HITBOX && name == crc("macros::ATTACK_ABS")) { ult_throw_attack_abs(w, e, a, n); return true; }
    if (op == ULT_SOP_HITBOX_MOD && name == crc("macros::ATK_HIT_ABS")) { ult_throw_hit_abs(w, e, a, n); return true; }
    return false;
}

// Throw ATTACK_ABS args: (self, kind, id, damage, angle, kbg, fkb, bkb, hitlag, ..., attr, ...).
f32 ult_arg_num(const u32 *a, u32 n, u32 k) { return unum(uarg(a, n, k)); }
u32 ult_arg_word(const u32 *a, u32 n, u32 k) { return uarg(a, n, k).lo; }

// --- place ---------------------------------------------------------------------------------------

static Vec3 bone_point(const Mat43 *m, Vec3 p) { return mat43_apply(m, p); }

// A hitbox's centre: the bone's position plus the offset along the bone's axes, unit length (the
// bone's own scale doesn't stretch it), times `scale` (claim ult.hit.offset).
static Vec3 hitbox_point(const Mat43 *m, Vec3 off, f32 scale)
{
    Vec3 p = v3(m->m[3][0], m->m[3][1], m->m[3][2]);
    const f32 *o = &off.x;
    for (int i = 0; i < 3; i++) {
        f32 l2 = m->m[i][0] * m->m[i][0] + m->m[i][1] * m->m[i][1] + m->m[i][2] * m->m[i][2];
        if (!(l2 > 0.0F) || o[i] == 0.0F) continue;
        f32 k = o[i] * scale / sm_sqrtf(l2);
        p.x += m->m[i][0] * k, p.y += m->m[i][1] * k, p.z += m->m[i][2] * k;
    }
    return p;
}

// Pac-Man's Pac-Jump loop after a trampoline bounce: Attack.set_attack_scale(attack_size_mul ^ IW_INT_SPECIAL_HI_JUMP_NUM) lengthens the box's offset from its joint (the trace's size stays
// the base one; the reach grows with it, hb_radius). Claim ult.pacman.hi-attack-scale
static f32 pacman_hi_scale(World *w, const Entity *e)
{
    const UltExt *x = ult_cext(e);
    f32 asc = 1.0F;
    if (x->status != 492 || strcmp(ult_char(w, e)->base.name, "pacman")) return asc;
    bool okn = false;
    s32 jn = 0;
    u32 jid = ult_lua_cval("FIGHTER_PACMAN_INSTANCE_WORK_ID_INT_SPECIAL_HI_JUMP_NUM", &okn);
    f32 m = ult_vl(w, e, "param_special_hi", "attack_size_mul");
    if (okn && ult_wk_get_int(x, jid, &jn) && m > 0.0F)
        for (s32 j = 0; j < jn; j++) asc *= m;
    return asc;
}

static void hit_place_impl(World *w, Entity *e);

// A REVERSE_LR the script runs in the tick that made a hitbox turns the fighter after the box is placed (ult_game.c: turn_late; claim ult.w52a.turn-after-box)
void ult_hit_place(World *w, Entity *e)
{
    hit_place_impl(w, e);
    if (e->kind == SM_KIND_FIGHTER && ult_ext(e)->turn_late == 1) {
        ult_ext(e)->turn_late = 2;   // (2 .. 3: the boxes keep the old facing through a stop; hit_place_impl)
        e->posture.facing = -e->posture.facing;
    }
}
// Zero Suit Samus's Plasma Whip grab (CATCH / CATCH_DASH / CATCH_TURN): the script's box 0 is on her joint `throw`, which the game moves with the whip article
// (szerosuit_whip, made at the motion's frame 0 with the owner's motion): every record the box stands on the whip's Attach joint at the owner's motion frame, laid out in her
// model space (sp_szerosuit_grab_reach 945 .. 955: 11.0 / 9.7 forward / up at frame 14 out to 34.0 / 7.4 at 23, the whip clip's Attach to 0.1). The skeleton's `throw` stays
// 10 in front of her, so the grab reached 16 where the game's catches Fox 30 away (playtest 2026-12-19, 151953_ultimate_zerosuitsamus-fox note 3). Claim ult.szerosuit.whip-catch.
// Steve's standing grab (CATCH): the script's box 0 is on his joint `throw`, which the game moves with the fishing rod's line (the fishingrod article's rope, not
// simulated: divergence ult.pickel.fishingrod). The skeleton's `throw` stays 5 in front of him, so the grab reached 7.5 where the game's catches Fox 18.6 away (the playtest of
// 2026-12-21, steve-fox 7). Here the box rides the line's end as the game's records it, by the status frame (sp_pickel_pt1221_grab 673 .. 687, a cast that catches nothing:
// 6.45 forward and 6.54 up at frame 12 out to 29.21 / 3.95 at 26), forward / up from his place. Claim ult.pickel.catch-line-box.
static bool pickel_line_box(const World *w, const Entity *e, Vec3 *p)
{
    const UltExt *x = ult_cext(e);
    if (x->status != UST_CATCH || x->status_frame < 12 || !ult_pickel_is((World *)w, e)) return false;
    static const f32 kFwd[15] = { 6.4474F, 8.4815F, 10.4083F, 12.2545F, 14.0376F, 15.7693F, 17.4575F, 19.1070F, 20.7203F, 22.2949F, 23.8227F, 25.2914F, 26.6869F, 27.9952F, 29.2055F };
    static const f32 kUp[15] = { 6.5424F, 8.3575F, 9.8401F, 11.0211F, 11.9203F, 12.5507F, 12.9216F, 13.0398F, 12.9108F, 11.2969F, 10.2161F, 10.6965F, 8.7776F, 6.5097F, 3.9493F };
    s32 k = (s32)x->status_frame - 12;
    if (k > 14) k = 14;
    *p = v3(e->posture.pos.x + (f32)e->posture.facing * kFwd[k], e->posture.pos.y + kUp[k], 0.0301F);
    return true;
}

// Luigi's grabs (CATCH / CATCH_DASH / CATCH_TURN): the script's box 0 is on his joint `throw`, which the game moves with the plunger (WEAPON_LUIGI_PLUNGER, shot by game_catch* in
// the box's first frame): the box leaves a point in front of where he stood when it appeared (10.23 / 8.22 / 8.59 forward, 6.80 / 6.80 / 6.92 up) and flies along his facing at
// param_plunger shoot_speed (2.8 a record) whatever he does meanwhile (the dash grab's slide does not carry it), until it is 25.2 in front of him (fitted: the stand and turn grabs lose the script's last record, the
// dash grab keeps it).
// The skeleton's `throw` stays 9.25 in front of him, so the sim's grab reached 9 where the game's reaches 24 (sp_luigi_pt_grab_whiff 395 .. 400, 473 .. 478, 549 .. 554; the
// player's report of 2026-12-29). The start place and the age ride the box's unused second centre (offset2: x the age, y, z the start place), the start also pk_line_dir. Claim ult.luigi.plunger-box.
static bool luigi_plunger_box(const World *w, Entity *e, UltGrabBox *g, Vec3 *p)
{
    UltExt *x = ult_ext(e);
    if (x->status != UST_CATCH && x->status != 0x39 && x->status != 0x3B) return false;   // (CATCH 55, CATCH_DASH 57, CATCH_TURN 59)
    const UltChar *c = ult_char(w, e);
    if (!c || !c->base.name || strcmp(c->base.name, "luigi") || g->capsule) return false;
    if (g->fresh) {
        g->offset2.x = 0.0F, g->offset2.y = e->posture.pos.x, g->offset2.z = e->posture.pos.y;
        x->pk_line_dir[0] = e->posture.pos.x, x->pk_line_dir[1] = e->posture.pos.y;   // (the shot's place kept past the script's clear, for the drawing: Steve's / Samus's field, models.c plunger_ground_tip)
    } else g->offset2.x += 1.0F;
    const f32 k = g->offset2.x, lr = (f32)e->posture.facing;
    const f32 fwd = x->status == 0x39 ? 8.2193F : x->status == 0x3B ? 8.5945F : 10.2332F;
    const f32 up = x->status == 0x3B ? 6.9211F + 0.01108F * k : 6.8020F - 0.00137F * k;
    const f32 dz = x->status == 0x39 ? 1.5231F + 0.00094F * k : x->status == 0x3B ? 1.5043F - 0.00183F * k : 1.5145F + 0.00347F * k;   // (the depth, facing left: one side recorded)
    *p = v3(g->offset2.y + lr * (fwd + 2.8F * k), g->offset2.z + up, lr * dz);
    // (gone once it is more than 25.2 in front of him: the stand and turn grabs lose the script's last record (27.03 / 25.39 out), the dash grab keeps it (24.92 out, he slid after it))
    if ((p->x - e->posture.pos.x) * lr > 25.2F) { g->active = false; return false; }
    return true;
}

bool ult_szerosuit_whip_box(const World *w, const Entity *e, Vec3 *p)
{
    const UltExt *x = ult_cext(e);
    if (x->status != UST_CATCH && x->status != 0x39 && x->status != 0x3B) return false;   // (CATCH 55, CATCH_DASH 57, CATCH_TURN 59)
    const UltChar *c = ult_char(w, e);
    if (!c || !c->base.name || strcmp(c->base.name, "szerosuit") || x->motion < 0 || (u32)x->motion >= c->nmotions) return false;
    f32 t[12];
    if (!ult_wpath_get(c, ult_hash40("whip"), ult_hash40("attach"), c->motions[x->motion].kind, x->frame, t)) return false;
    const f32 lr = (f32)e->posture.facing;
    *p = v3(e->posture.pos.x + lr * t[2], e->posture.pos.y + t[1], e->posture.pos.z - lr * t[0]);
    return true;
}


static void hit_place_impl(World *w, Entity *e)
{
    if (e->kind == SM_KIND_ARTICLE) { ult_article_place(w, e); return; }
    if (e->kind != SM_KIND_FIGHTER) return;
    const UltChar *c = ult_char(w, e);
    UltExt *x = ult_ext(e);
    Hits *h = &e->hit;
    Mat43 m[SM_MAX_BONES], mraw[SM_MAX_BONES], root, root_post;
    u32 nb = ult_pose_world(w, e, m);
    // The wide rule (sm_wide.h): m is the stretched pose (the hurtboxes' capsules, the shield), mj the unstretched one a box's offset along the joint's unit axes is taken in before the map
    // is applied to the point (an offset stretches with the bone); the same pose when the rule is off
    const f32 wk = ult_wide_k(w, e);
    const Mat43 *mj = m;
    if (wk != 1.0F) {
        (void)ult_pose_world_raw(w, e, mraw);
        mj = mraw;
    }
    ult_pose_root(w, e, &root);
    ult_pose_root_posture(w, e, &root_post);
    f32 sc = ult_fp(w, e, "scale");
    if (x->status == UST_THROWN || (ult_special_constrained(x->status) && x->captured_by >= 0)) {
        // The hip a thrown fighter's pose has this tick, less the constraint's translate offset (Rot on the throw joint itself): the place the game's model update gives the hip when the
        // release (the Thrown status's end) clears CONSTRAINT_FLAG_OFFSET_TRANSLATE, which the release then holds in place across the damage motion's change (adj_hip, free while
        // thrown; claim ult.grab.thrown-release)
        s16 hb = ult_bone_find(c, ult_h40("hip")), rb = ult_bone_find(c, ult_h40("rot"));
        Vec3 tj;
        Mat43 pn;
        bool have_tj = false;
        if (x->captured_by >= 0 && x->status == UST_THROWN && ult_pikmin_chain_node(w, e, &pn)) tj = v3(pn.m[3][0], pn.m[3][1], pn.m[3][2]), have_tj = true;   // (Olimar's Chain: the constraint is on the front Pikmin's node, ult.pikmin.chain-thrown-node)
        else have_tj = x->captured_by >= 0 && ult_joint_world(w, &w->entities[x->captured_by], ult_h40("throw"), &tj);
        if (hb >= 0 && rb >= 0 && (u32)hb < nb && (u32)rb < nb && have_tj) {
            x->adj_hip[0] = mj[hb].m[3][0] - (mj[rb].m[3][0] - tj.x);
            x->adj_hip[1] = mj[hb].m[3][1] - (mj[rb].m[3][1] - tj.y);
        }
    }
    for (u32 i = 0; i < c->nhurt && i < SM_HURTBOXES; i++) {
        const UltHurtDef *d = &c->hurt[i];
        Hurtbox *hu = &h->hurt[i];
        // a hurtbox turned off is not placed any more: it holds its last place and size (515 on-to-off changes in 150 recorded runs all keep them; sp_sonic_homing_stand 322 ..), and one that was
        // never on shows none (flag 4, "placed once"); claim ult.hit.hurtbox-off-hold
        if (hu->state == SM_HURT_NORMAL + 3 && !(x->status == 203 && i == 0)) continue;
        if (x->status == 0xF4 && i == 0) {
            // Egg Lay's egg: YOSHI_EGG's init replaces the first hit data by a capsule on the trans joint, the fighter's egg_collision_offset_1 / _2 and egg_collision_size over egg_scale, in the model's
            // current scale (reduct_scale growing to egg_scale x its own); claim ult.yoshi.egg-lay-egg
            f32 es = ult_fp(w, e, "egg_scale"), cs = e->posture.scale > 0.0F ? e->posture.scale : sc;
            f32 k = es > 0.0F ? cs / es : 1.0F;
            hu->wa = v3(e->posture.pos.x + ult_fp(w, e, "egg_collision_offset_1_x") * k, e->posture.pos.y + ult_fp(w, e, "egg_collision_offset_1_y") * k, e->posture.pos.z + ult_fp(w, e, "egg_collision_offset_1_z") * k);
            hu->wb = v3(e->posture.pos.x + ult_fp(w, e, "egg_collision_offset_2_x") * k, e->posture.pos.y + ult_fp(w, e, "egg_collision_offset_2_y") * k, e->posture.pos.z + ult_fp(w, e, "egg_collision_offset_2_z") * k);
            hu->pos = hu->wa;
            hu->radius = sc > 0.0F ? ult_fp(w, e, "egg_collision_size") * k / sc : d->radius;
            hu->pwa.x = 1.0F;
            hu->flags |= 4;
            continue;
        }
        if (x->status == 203 && i == 0) {
            // ICE (status_Ice's init: Hit.set_status_all(OFF), then FighterUtil::set_hit_data(0, 0, 0, 0, ice_radius, rot, ..., CAPSULE) and set_status(0, NORMAL)): the one hit data left is a
            // sphere of ice_radius on the rot joint; claim ult.trail.ice-freeze
            s16 rb = ult_bone_find(c, ult_h40("rot"));
            if (rb >= 0 && (u32)rb < nb) {
                hu->wa = hu->wb = v3(m[rb].m[3][0], m[rb].m[3][1], m[rb].m[3][2]);
                hu->pos = hu->wa;
                hu->radius = sc > 0.0F ? ult_fp(w, e, "ice_radius") * sc : d->radius;   // (the hit data's size is in world units: ice_radius x the model scale)
                hu->pwa.x = 1.0F;
                hu->flags |= 4;
                continue;
            }
        }
        if (d->bone < 0 && d->node == ult_h40("top") && x->status != UST_STANDBY && x->status != UST_REBIRTH) {
            // a hit data on the top node (Rosalina's last one, size 2.5): the model's placement, not a skeleton joint; claim ult.hit.hurtbox-top-node
            hu->wa = bone_point(&root_post, d->a);
            hu->wb = bone_point(&root_post, d->b);
            // Rosalina's stands 2.5 ahead and 10.5 up (where her Luma follows) while she is in WAIT and the Luma is with her, and on the top node otherwise: the Luma is gone for good once she
            // has used the Luma Shot (476) or the Launch Star (478; flag 0x40), the Star Bits (477) and the Gravitational Pull (479) leave it (sp_rosetta_grav_air 378, sp_rosetta_starbit_hit 386,
            // sp_rosetta_luma_long 341); the sim makes no Luma article; claim ult.rosetta.luma-hurtbox
            if (!strcmp(c->base.name, "rosetta")) {
                if (x->status == 476 || x->status == 478) hu->flags |= 0x40;
                if (x->status == UST_WAIT && !(hu->flags & 0x40)) {
                    hu->wa.x += 2.5F * (f32)e->posture.facing;
                    hu->wa.y += 10.5F;
                    hu->wb = hu->wa;
                }
            }
            hu->pos = v3(root_post.m[3][0], root_post.m[3][1], root_post.m[3][2]);
            hu->pwa.x = 1.0F;
            hu->flags |= 4;
            continue;
        }
        if (d->bone < 0 || (u32)d->bone >= nb) continue;
        // the revival (Standby, Rebirth: the body off) leaves the collision parts where the KO found
        // them until the platform is left (the probe; claim ult.rebirth.hurtboxes)
        if (x->status == UST_STANDBY || x->status == UST_REBIRTH) continue;
        // the capsule's radius in the weak-pair test takes the bone's whole scale along its second axis (the game's shape table: 1.10999 for Mario's hurtbox 9 on a stretched joint, the length of the matrix's y row, which holds the fighter's scale as well;
        // claim ult.hit.hurtbox-bone-scale); kept in the hurtbox's pwa.x (a Brawl-only field)
        {
            const Mat43 *q = &mj[d->bone];
            hu->pwa.x = sm_sqrtf(q->m[1][0] * q->m[1][0] + q->m[1][1] * q->m[1][1] + q->m[1][2] * q->m[1][2]);        }
        hu->wa = bone_point(&m[d->bone], d->a);
        hu->wb = bone_point(&m[d->bone], d->b);
        // the wide rule: both ends went through the stretched joint; a body joint's capsule is thickened as a hit sphere is (the mean of the axis factors), the head's keeps its size.
        // The radius is set from the definition each time, never compounded
        if (wk != 1.0F) hu->radius = c->wide_head && c->wide_head[d->bone] ? d->radius : sm_wide_radius(wk, d->radius);
        // Jigglypuff's hair boxes (hair1, hair2: children of the Body joint) stand where the animated chain would be mirrored in the Body joint's own z (the game's Hair1 sits at +0.35 in the Body's frame,
        // the skeleton and the clips say -0.35, and its second box follows the same mirror; flip.prc names hair1 .. hair3 with no flip while Body flips): the point taken to the Body's frame, its z negated,
        // taken back; claim ult.purin.hair-mirror
        if (d->bone == c->purin_hair[0] || d->bone == c->purin_hair[1]) {
            Mat43 bi;
            if (c->purin_body >= 0 && (u32)c->purin_body < nb && mat43_invert(&bi, &m[c->purin_body])) {
                Vec3 *pp[2] = { &hu->wa, &hu->wb };
                for (int q = 0; q < 2; q++) {
                    Vec3 l = mat43_apply(&bi, *pp[q]);
                    l.z = -l.z;
                    *pp[q] = mat43_apply(&m[c->purin_body], l);
                }
            }
        }
        hu->pos = v3(m[d->bone].m[3][0], m[d->bone].m[3][1], m[d->bone].m[3][2]);
        // (the entrance's statuses, DEMO and ENTRY, show a start-off box on for a few records before the game's own start switches it off: never counted as placed)
        if (!(d->off && (x->status == 473 || x->status == 263))) hu->flags |= 4;
    }
    // a hit stop's hitboxes follow the (creeping) pose for its first 10 frames, then hold (claim
    // ult.hit.stop-hitbox-hold)
    bool hold = x->stopped && x->stop_age >= 10;
    // a box on the top node is the model's placement turned to the facing, not mirrored: a mirroring fighter's lateral offset (x) lands at world z = -facing x in the game, where the pose's root mirrors it
    // (Lucas's down smash second hit, offset (3.3, 2.5, 8.5), z +3.3 facing left, sp_lucas_nrm_dsmash 493; Ness's down throw; claim ult.hit.top-offset-side)
    Mat43 root_top = root_post;
    // (the box a REVERSE_LR turned after placing it stays where it was placed through the stop of its hit: Pyra's and Mythra's back throw, sp_elight_nrm_grab_b 536 .. 543; claim ult.w52a.turn-after-box)
    s32 tface = e->posture.facing;
    if (x->turn_late >= 2) {   // (2: turned, not stopped yet; 3: in the stop; the record after the stop's last tick keeps the old side too)
        const bool st = x->stopped;
        if (x->turn_late == 2 && !st) x->turn_late = 0;
        else {
            if (st) x->turn_late = 3;
            else x->turn_late = 0;
            tface = -tface;
            e->posture.facing = (s8)tface;
            ult_pose_root_posture(w, e, &root_top);
            e->posture.facing = (s8)-tface;
        }
    }
    if (ult_pose_flips(w, e)) root_top.m[0][2] = -(f32)tface * root_post.m[1][1];
    for (u32 i = 0; i < SM_HITBOXES && !hold; i++) {
        Hitbox *hb = &h->hb[i];
        if (hb->state == SM_HB_OFF) continue;
        if (hb->state == SM_HB_SWEPT && ult_cpp_duck_smash(w, e)) { hb->state = SM_HB_OFF; continue; }   // (Duck Hunt's smash boxes live two records: sp_duckhunt_nrm_usmash_dsmash_ftilt 437 / 445 / 453, claim ult.w54b.duckhunt-smash-delay)
        if (ult_hook_spent(w, e, hb)) { hb->state = SM_HB_OFF; continue; }   // (Young / Toon Link's hook, gone after its hit: ult_ft_hookshot.c)
        const Mat43 *bm = hb->bone == ULT_BONE_TOP ? &root_top : hb->bone >= 0 && (u32)hb->bone < nb ? &mj[hb->bone] : NULL;
        Mat43 vg;
        if (hb->bone == ULT_BONE_VGF || hb->bone == ULT_BONE_VGB) {
            // the Guardian Orbitars' nodes: 7 in front of / behind the fighter and 7 up, drawing in by 0.01 and rising by 0.015 a tick of the status (sp_pitb_ground 627 .. 641; claim ult.pitb.orbitar-nodes)
            f32 k = (f32)x->status_frame, lr = (f32)e->posture.facing * (hb->bone == ULT_BONE_VGF ? 1.0F : -1.0F);
            vg = root_post;
            vg.m[3][0] = e->posture.pos.x + lr * (7.0F - 0.01F * k);
            vg.m[3][1] = e->posture.pos.y + 7.0F + 0.015F * k;
            bm = &vg;
        }
        // a joint's offset is in unit axes; on the top (the model's placement) it isn't scaled either
        // (the probe: Fox's jab, ledge attack and reflector hitboxes sit at their offsets; claim
        // ult.hit.offset)
        f32 k = 1.0F;
        Vec3 p = bm ? hitbox_point(bm, hb->offset, k) : hb->offset;
        Vec3 p2 = bm && hb->shape == SM_SHAPE_CAPSULE ? hitbox_point(bm, hb->offset2, k) : p;
        if (bm && hb->bone >= 0 && (u32)hb->bone < nb && c->bone_hash[hb->bone] == 0xbdd8b0afcULL && (x->status == 478 || x->status == 492) && !strcmp(c->base.name, "pacman")) {
            // Pac-Man's Pac-Jump box rides a helper joint that the up special's clip stands on a cyclic rotation (q = 0.5 0.5 0.5 0.5); the game's box is the sim's turned a quarter about z
            // round the joint (+90 degrees for a fighter facing left: sp_pacman_uphit 340 .. 394, sp_pacman_art 764 .. 790; the Power Pellet's Dash, whose clip leaves the joint alone, is right
            // as it is). Right-facing not recorded: mirrored. Claim ult.pacman.hi-loop-bone
            const Vec3 o = v3(bm->m[3][0], bm->m[3][1], bm->m[3][2]);
            const f32 sg = e->posture.facing < 0 ? 1.0F : -1.0F;
            Vec3 *pp[2] = { &p, &p2 };
            // the loop of a hop after a trampoline bounce runs Attack.set_attack_scale(attack_size_mul ^ JUMP_NUM): the box's offset from the joint is that much longer, its size is not
            // (sp_pacman_air 1048 .. 1060: the offsets (-0.5, 2.0) / (0.5, 2.0) stand at (-0.6, 2.4) / (0.6, 2.4); claim ult.pacman.hi-attack-scale)
            const f32 asc = pacman_hi_scale(w, e);
            for (int q = 0; q < 2; q++) {
                const f32 dx = (pp[q]->x - o.x) * asc, dy = (pp[q]->y - o.y) * asc;
                pp[q]->x = o.x - sg * dy;
                pp[q]->y = o.y + sg * dx;
                pp[q]->z = o.z + (pp[q]->z - o.z) * asc;
            }
        }
        if (wk != 1.0F && bm) {   // the wide rule: the centre (both ends of a capsule) through the stretched joint; the top node's boxes stretch about the fighter, the head's are carried
            p = ult_wide_point(w, e, mraw, nb, hb->bone, p);
            p2 = hb->shape == SM_SHAPE_CAPSULE ? ult_wide_point(w, e, mraw, nb, hb->bone, p2) : p;
        }
        if (ult_master_whip_box(w, e, hb, &p)) p2 = p;   // (Byleth's whip: the tip's table, ult_ft_master.c)
        if (ult_reflet_drain_box(w, e, hb, &p)) p2 = p;   // (Robin's Nosferatu: the drain's boxes ride the held fighter, ult_catch_special.c)
        if (!ult_hook_zair_tip(w, e, hb, &p)) (void)ult_airlasso_tip(w, e, hb, &p);   // (Young / Toon Link's hook: ult_ft_hookshot.c; Samus's air lasso: the hook rides the beam, not the skeleton's joint)
        if (hb->shape == SM_SHAPE_CAPSULE) {
            // the segment between the two centres: pos the first, pos_prev the second (unswept)
            hb->pos = p;
            hb->pos_prev = bm ? p2 : hb->offset2;
            hb->state = hb->state == SM_HB_NEW ? SM_HB_FIRST : SM_HB_SWEPT;
            continue;
        }
        if (hb->state == SM_HB_NEW) {
            hb->pos = hb->pos_prev = p;
            hb->state = SM_HB_FIRST;
        } else {
            hb->pos_prev = hb->pos;
            hb->pos = p;
            hb->state = SM_HB_SWEPT;
        }
    }
    for (u32 i = 0; i < ULT_GRABBOXES; i++) {
        UltGrabBox *g = &x->grab[i];
        if (!g->active) continue;
        const Mat43 *bm = g->bone == ULT_BONE_TOP ? &root : g->bone >= 0 && (u32)g->bone < nb ? &mj[g->bone] : NULL;
        // (the offset is along the bone's unit axes, as a hitbox's: the bone's scale does not stretch it; Koopa's side special grabs 19 in front of the node, not 19 x his scale. claim ult.hit.grabbox-offset)
        Vec3 p = bm ? hitbox_point(bm, g->offset, 1.0F) : g->offset;
        Vec3 p2 = bm ? hitbox_point(bm, g->offset2, 1.0F) : g->offset2;
        if (wk != 1.0F && bm) p = ult_wide_point(w, e, mraw, nb, g->bone, p), p2 = ult_wide_point(w, e, mraw, nb, g->bone, p2);   // (the wide rule: a grab box's centres through the stretched joint too)
        // Samus' grapple: her catch box (id 0, on the joint `throw`) rides the beam, which flies out 20.33 .. 37.88 in front of her over the eight ticks of the grab at the height of the beam
        // (sp_samus_zair 355 .. 362); the age counts in offset2.x of the plain box (claim ult.samus.grapple-box)
        if (i == 0 && ult_hook_grabbox(w, e, g, &p)) p2 = p;   // (Young / Toon Link's grab rides the hook, ult_ft_hookshot.c)
        else if ((g->situation & 0x40) && ult_pikmin_chain_box(w, e, g, &p)) p2 = p;   // (Olimar's Chain: the boxes ride the front Pikmin, ult_ft_pikmin_art_chain.inc)
        else if (i == 0 && !g->capsule && ult_szerosuit_whip_box(w, e, &p)) p2 = p;   // (Zero Suit Samus's Plasma Whip grab: the box rides the whip's tip, ult.szerosuit.whip-catch)
        else if (i == 0 && pickel_line_box(w, e, &p)) p2 = p;   // (Steve's: the box rides the fishing line's end, ult.pickel.catch-line-box)
        else if (i == 0 && luigi_plunger_box(w, e, g, &p)) p2 = p;   // (Luigi's: the box rides the plunger, ult.luigi.plunger-box)
        else if (i == 0 && !g->active) continue;
        else if (i == 0 && !g->capsule && !strcmp(ult_char(w, e)->base.name, "samus")) {
            static const f32 kReach[8] = { 20.3292055F, 23.270408F, 27.696623F, 30.698542F, 32.766943F, 34.446617F, 36.40497F, 37.882398F }, kHeight[8] = { 6.523358F, 6.464521F, 6.407862F, 6.422164F, 6.431930F, 6.585310F, 6.403514F, 6.181227F }, kDepth[8] = { 0.577991F, 0.522765F, 0.413180F, 0.322451F, 0.319998F, 0.435061F, 0.564182F, 0.645751F };
            if (g->fresh) g->offset2.x = 0.0F;
            else g->offset2.x += 1.0F;
            s32 k = (s32)g->offset2.x;
            if (k > 7) k = 7;
            // the dash grab's beam leaves the moving hand: 19.06, 21.59, 26.41, 29.31 in front of her place over its first four records (sp_samus_grapple_dfar 369 .. 372), the fifth read off the
            // pull (claim ult.samus.grapple-pull); the standing grab's table above is the beam's flight from a hand at rest
            if (ult_ext(e)->status == 0x39) {
                static const f32 kDReach[5] = { 19.0603F, 21.5906F, 26.4096F, 29.3121F, 31.5F }, kDHeight[5] = { 6.7006F, 7.0059F, 6.2238F, 6.4080F, 6.4080F },
                                 kDDepth[5] = { 0.5237F, 1.0276F, 0.9157F, 0.8815F, 0.8815F };
                s32 d = k > 4 ? 4 : k;
                p = v3(e->posture.pos.x + (f32)e->posture.facing * kDReach[d], e->posture.pos.y + kDHeight[d], kDDepth[d]);
            } else {
                p = v3(e->posture.pos.x + (f32)e->posture.facing * kReach[k], e->posture.pos.y + kHeight[k], kDepth[k]);
            }
            p2 = p;
        }
        g->pos_prev = g->fresh || g->capsule ? (g->capsule ? p2 : p) : g->pos;
        // Min Min's grab: the first record of the box (frame 17) stands at her hand, 6.4 / 5.0 in front of her, and the next ones 20.78 and 3.88 more each record (sp_tantan_w45b_grab_r318 364 .. 366, claim ult.tantan.catch-sweep)
        if (x->status == UST_CATCH && x->status_frame == 17 && !strcmp(ult_char(w, e)->base.name, "tantan")) p = v3(e->posture.pos.x + (f32)e->posture.facing * (i == 0 ? 6.4F : 5.0F), p.y, p.z);
        g->pos = p;
        g->fresh = 0;
    }
    // the shield: a sphere around the shield node
    if (h->shield.active) ult_shield_place(w, e, m, nb);
    // Shulk's Vision: the game script's SHIELD flag (SPECIAL_LW frame 7) is the counter shield, down when the lua clears the flag after counter_time (claim ult.shulk.vision-counter)
    if (x->status == UST_SPECIAL_LW && (!strcmp(ult_char(w, e)->base.name, "shulk") || !strcmp(ult_char(w, e)->base.name, "kamui")) && ult_counter_hit_status(w, e)) h->shield.counter = ult_sflag(x, 0x0D) ? 1 : 0;   // (Corrin's Counter Surge: the same SHIELD flag, ult.kamui.counter)
    // a counter's own shield (Marth's Counter, ShieldModule type 0): a sphere of shield_size at the offset from the top node (claim ult.counter.hit)
    if (h->shield.counter && ult_toad_counter(w, e)) {
        // Toad's guard (Peach / Daisy, SPECIAL_N, wave 31a; claim ult.peach.toad-counter): shield_data[0], a capsule of 9 between (0, 7, 2) and (0, 7, -1.5) on the top node, tested as the sphere
        // at its middle (both ends are on the fighters' plane to within 2)
        h->shield.pos = hitbox_point(&root, v3(ult_vl(w, e, "shield_data", "offset1_x"), (ult_vl(w, e, "shield_data", "offset1_y") + ult_vl(w, e, "shield_data", "offset2_y")) * 0.5F,
                                               (ult_vl(w, e, "shield_data", "offset1_z") + ult_vl(w, e, "shield_data", "offset2_z")) * 0.5F), sc);
        h->shield.radius = ult_vl(w, e, "shield_data", "size") * sc;
    } else if (h->shield.counter && !strcmp(ult_char(w, e)->base.name, "edge") && x->status == UST_SPECIAL_LW) {
        // Sephiroth's Scintilla (claim ult.edge.scintilla-counter): special_lw_shield_data[0], a capsule (0, 2, 8.3) .. (0, 20, 8.3) of 6 on the 'virtualflashshield' node, tested as the sphere at
        // its middle on the top node (a stand-in: the node's own place is not read)
        h->shield.pos = hitbox_point(&root, v3(ult_vl(w, e, "special_lw_shield_data", "offset1_x"), (ult_vl(w, e, "special_lw_shield_data", "offset1_y") + ult_vl(w, e, "special_lw_shield_data", "offset2_y")) * 0.5F,
                                               (ult_vl(w, e, "special_lw_shield_data", "offset1_z") + ult_vl(w, e, "special_lw_shield_data", "offset2_z")) * 0.5F), sc);
        h->shield.radius = ult_vl(w, e, "special_lw_shield_data", "size") * sc;
    } else if (h->shield.counter && x->status == UST_SPECIAL_LW && !strcmp(ult_char(w, e)->base.name, "trail")) {
        // Sora's Counterattack (claim ult.trail.counter): param_special_lw shield_offset_x1 .. z2, a capsule of shield_size on the top node (shield_parts_no top), from 2 to 16.1 up at 7 in front
        // (shield.pos is the first end; shield_end gives the second from the same parameters)
        h->shield.pos = hitbox_point(&root, v3(ult_vl(w, e, "param_special_lw", "shield_offset_x1"), ult_vl(w, e, "param_special_lw", "shield_offset_y1"), ult_vl(w, e, "param_special_lw", "shield_offset_z1")), sc);
        h->shield.radius = ult_vl(w, e, "param_special_lw", "shield_size") * sc;
    } else if (h->shield.counter && ult_lucario_split(w, e)) {
        // Lucario's Double Team (claim ult.lucario.double-team): special_lw_shield_data[0], a capsule of 8 between (0, 9.7, 0) and (0, 7, 0) on the top node, tested as the sphere at its middle
        h->shield.pos = hitbox_point(&root, v3(0.0F, (ult_vl(w, e, "special_lw_shield_data", "offset1_y") + ult_vl(w, e, "special_lw_shield_data", "offset2_y")) * 0.5F, 0.0F), sc);
        h->shield.radius = ult_vl(w, e, "special_lw_shield_data", "size") * sc;
    } else if (h->shield.counter && ult_jack_guard(w, e)) {
        // Tetrakarn: param_special_lw row 1, shield_offset_y / _z and shield_radius_size on the top node (claim ult.jack.guard-counter)
        h->shield.pos = hitbox_point(&root, v3(0.0F, ult_vl_at(w, e, "param_special_lw", 1, "shield_offset_y"), ult_vl_at(w, e, "param_special_lw", 1, "shield_offset_z")), sc);
        h->shield.radius = ult_vl_at(w, e, "param_special_lw", 1, "shield_radius_size") * sc;
    } else if (h->shield.counter) {
        if (x->status != UST_SPECIAL_LW) h->shield.counter = 0;
        else {
            h->shield.pos = hitbox_point(&root, v3(ult_counter_param(w, e, "shield_offset_x"), ult_counter_param(w, e, "shield_offset_y"),
                                                   ult_counter_param(w, e, "shield_offset_z")), sc);
            h->shield.radius = ult_counter_param(w, e, "shield_size") * sc;
        }
    }
    // a reflector (ReflectorModule): a sphere on its node (ult_ft_fox.c)
    if (h->reflect.mode) {
        const Mat43 *bm = h->reflect.bone == ULT_BONE_TOP ? &root : h->reflect.bone >= 0 && (u32)h->reflect.bone < nb ? &mj[h->reflect.bone] : NULL;
        h->reflect.pos = bm ? hitbox_point(bm, h->reflect.offset, h->reflect.bone == ULT_BONE_TOP ? sc : 1.0F) : e->posture.pos;
        if (wk != 1.0F && bm) h->reflect.pos = ult_wide_point(w, e, mraw, nb, h->reflect.bone, h->reflect.pos);
    }
}

bool ult_hurt_end_point(World *w, Entity *vic, u32 idx, Vec3 *out)
{
    const UltChar *c = ult_char(w, vic);
    if (idx >= c->nhurt) return false;
    Mat43 m[SM_MAX_BONES];
    u32 nb = ult_pose_world(w, vic, m);
    const UltHurtDef *d = &c->hurt[idx];
    if (d->bone < 0 || (u32)d->bone >= nb) return false;
    *out = bone_point(&m[d->bone], d->b);
    return true;
}

void ult_hit_spawn(World *w, Entity *e)
{
    const UltChar *c = ult_char(w, e);
    Hits *h = &e->hit;
    h->body.nhurt = (u8)(c->nhurt < SM_HURTBOXES ? c->nhurt : SM_HURTBOXES);
    for (u32 i = 0; i < h->body.nhurt; i++) {
        Hurtbox *hu = &h->hurt[i];
        hu->state = (u8)(SM_HURT_NORMAL + (c->hurt[i].off ? 3 : 0));
        hu->shape = SM_SHAPE_CAPSULE;
        hu->bone = c->hurt[i].bone;
        hu->placement = c->hurt[i].height;
        hu->a = c->hurt[i].a;
        hu->b = c->hurt[i].b;
        hu->radius = c->hurt[i].radius;
        hu->flags = SM_HURTF_GRABBABLE;
    }
    h->body.state = h->body.timed = SM_HURT_NORMAL;
    for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&h->hb[i]);
    h->shield.health = ult_cp(w, e, "shield_max");
    UltExt *x = ult_ext(e);
    x->catch_target = x->captured_by = -1;
}

// --- detection -------------------------------------------------------------------------------------

// The segment a hitbox covers this frame (a sphere swept from its last centre, a capsule's two ends).
static void hb_segment(const Hitbox *hb, Vec3 *a, Vec3 *b)
{
    *a = hb->state == SM_HB_FIRST && hb->shape != SM_SHAPE_CAPSULE ? hb->pos : hb->pos_prev;
    *b = hb->pos;
}

// Ness's PK Fire pillar and the breaths of Bowser and Charizard (claims ult.hit.weapon-scale, ult.hit.breath-scale): the loop's sphere is the traced size times the weapon's own scale, and the hurtbox it
// meets has the victim's scale (1.08 on Fox, as a fighter's hit would: sp_koopa_nhit 396 names hurtbox 1 at a distance 0.008 beyond its stored size)
static bool pkfire_pillar(const Entity *e) { return e->kind == SM_KIND_ARTICLE && (e->art.kind == ULT_WK_NESS_PK_FIRE || e->art.kind == ULT_WK_LUCAS_PK_FIRE) && ult_cart(e)->status == 1; }   // (Lucas's pillar: the same node scale, claim ult.hit.weapon-scale-lucas)
static bool scaled_weapon(const Entity *e) { return pkfire_pillar(e) || (e->kind == SM_KIND_ARTICLE && (e->art.kind == ULT_WK_KOOPA_BREATH || e->art.kind == ULT_WK_KOOPAG_BREATH)); }

// A hitbox's reach: its size (the stored one), times 1.3 for Link's bomb (claim ult.link.bomb-reach: sp_link_bomb's first contact is the record whose sweep reaches Fox's arm
// (hurtbox 7) and not his leg (hurtbox 5, which it would also reach at 2.7, linkbomb_scale_mul x 2.0, and the game names 7): any factor from 1.15 to 1.34 fits; the item's
// scale, 1.35, is just out of it, so the cause is not known)
f32 ult_breath_hit_scale(const Entity *e);   // (ult_article_breath.inc)
static f32 hb_radius_base(World *w, const Entity *e, const Hitbox *hb)
{
    if (e->kind == SM_KIND_FIGHTER && ult_cext(e)->status == 492) return hb->radius * pacman_hi_scale(w, e);
    if (e->kind == SM_KIND_ARTICLE && e->art.kind == ULT_WK_LINK_BOMB) return hb->radius * 1.3F;
    // Piranha Plant's poison cloud: its scale (ult_hit_radius.c) less 0.22, the reach the ink, Elthunder and the breaths lose (claim ult.tome.reach). The game's own loop finds the tapped
    // cloud on Fox from sp_packun_s_breath 425 and its filter refuses the contact until 429 (pair log `cp` / `f` lines; depths 0.03 .. 0.08 refused, 0.14 taken); here any cut from 0.20 to
    // 0.22 gives that record and the full charge's 785 (claim ult.packun.poison-breath)
    if (e->kind == SM_KIND_ARTICLE && e->art.kind == ULT_WK_PACKUN_POISONBREATH) return hb->radius * ult_article_radius_scale(w, e, hb) - 0.22F;
    { f32 rs = ult_article_radius_scale(w, e, hb); if (rs != 1.0F) return hb->radius * rs; }   // (the loop's scale of a weapon's box, ult_hit_radius.c)
    // Ness's PK Fire pillar: the loop's sphere is the traced size times the pillar's scale (1 .. pillar_scale_min as its life runs out; claim ult.hit.weapon-scale)
    if (pkfire_pillar(e)) return hb->radius * ult_cart(e)->pkf[0];
    // Bowser's and Charizard's breaths: the loop's sphere is the size times the breath's growing scale (0.36 / 0.28 at its first record), ult_breath_hit_scale; the hit loop's radii were read from its pair
    // log (claim ult.hit.breath-scale; it replaces the half-size first record of ult.breath.first-reach)
    if (e->kind == SM_KIND_ARTICLE && (e->art.kind == ULT_WK_KOOPA_BREATH || e->art.kind == ULT_WK_KOOPAG_BREATH || e->art.kind == ULT_WK_PLIZARDON_BREATH)) return hb->radius * ult_breath_hit_scale(e) - (e->art.kind != ULT_WK_PLIZARDON_BREATH && ult_cart(e)->frame >= 4.0F ? 0.22F : 0.0F);
    // Robin's Elthunder overlaps Fox by 0.093 at 554 of sp_reflet_thunder_lv and the game's hit is the record after (claim ult.tome.reach: the ink's 0.22 again)
    if (e->kind == SM_KIND_ARTICLE && e->art.kind == ULT_WK_REFLET_THUNDER) return hb->radius - 0.22F;
    // Steve's cart: its box is in front of the cart (the trace's hitbox is the cart's x less 1 along the facing) and the game's hit comes a record after the box has reached the hurtbox: it hits
    // at the record whose box a step earlier reached 0.8 short of the hurtbox (the cart moves 0.9 .. 1.5 a record, so a flat 0.22 is too little; overlaps at the hit / the record before: 0.81 /
    // -0.48 in sp_pickel_steve_cart, 0.31 / -0.53 in _cart_far, 1.65 / 0.47 in _cart_near, 1.25 / 0.05 in sp_pickel_ground; bracket 0.6 .. 1.08; claim ult.pickel.cart-reach)
    if (ult_pkobj_ridden(e)) return hb->radius + 0.8F - sm_absf(ult_cart(e)->pkf[0]);   // (the empty cart's box keeps the plain 0.22 of the other weapons)
    if (e->kind == SM_KIND_ARTICLE && e->art.kind == ULT_WK_PICKEL_TROLLEY) return hb->radius - 0.22F;
    // Greninja's Water Shuriken overlaps Fox by 0.029 at 370 of sp_gekkouga_art and the game's hit is the record after: the same 0.22 (claim ult.gekkouga.shuriken-reach; the bracket is 0.029 .. 4)
    // ... and by 0.311 at 356 of sp_gekkouga_air (a jump first; the hit is the record after, the bracket 0.311 .. about 4): 0.5 taken (claim ult.gekkouga.shuriken-reach)
    // ... and by 0.465 at 402 of sp_gekkouga_airshot (the hit is the record after: the bracket 0.465 .. about 4, 0.5 stays). The full-charge shuriken's capsule overlaps by 0.434 at 667 of the same and hits in
    // that very record, by 0.121 at 673, and 0.146 APART at 686 (no hit at 0.754 .. 0.816): the capsule reaches a margin of 0.146 .. 0.754, 0.3 taken (claim ult.gekkouga.max-shuriken)
    // (Greninja's Water Shuriken: the game's own scale, ult_hit_radius.c, claim ult.gekkouga.shuriken-scale; it was a fitted reach offset)
    // Ivysaur's Razor Leaf touches Fox's hurtbox 9 with an overlap of 0.0004 at 354 of sp_pfushigisou_razor and the game's hit is the record after; 0.054 hits at 588 of sp_pfushigisou_air (claim
    // ult.pfushigisou.leaf-reach: a margin between 0.0004 and 0.054, 0.03 taken)
    if (e->kind == SM_KIND_ARTICLE && e->art.kind == ULT_WK_PFUSH_LEAF) return hb->radius - 0.03F;
    // King Dedede's Gordo hits when its hitboxes are still apart by up to a margin: 0.07 and 0.10 apart in sp_dedede_gordo (hit at 373), 0.19 and 0.23 in sp_dedede_gordo_angle (no hit at 845, the hit at 846
    // overlapping by 0.9 to 1.5) and 0.88 and 0.95 in sp_dedede_gordo_tap (no hit at 383): a margin between 0.10 and 0.19, 0.15 taken (claim ult.gordo.reach)
    if (e->kind == SM_KIND_ARTICLE && e->art.kind == ULT_WK_DEDEDE_GORDO) return hb->radius + 0.15F;
    // Bayonetta's charge bullet (size 2.0) hits Fox flying in his hit stun when the hurtbox is 0.054 outside its sweep at the pose of the record (sp_bayonetta_hold 432: the game tests the pose before the tick's, where it overlaps by 0.3; claim ult.bayonetta.bullet-hit): 0.15 taken
    if (e->kind == SM_KIND_ARTICLE && e->art.kind == ULT_WK_BAYO_BULLET && hb->radius > 1.5F) return hb->radius + 0.15F;
    // Hero's Snooze (brave_sleep) hits while its 9-unit sphere is still apart from Fox's capsules by up to a margin: hit at gaps +0.28 (sp_brave_m11 1744) and +0.48 (sp_brave_m15 2234),
    // no hit at +0.64 (m15 1740), +0.81, +0.97 (sp_brave_art 803): a margin between 0.48 and 0.64, 0.55 taken (claim ult.brave.sleep-reach; the cause, like the Gordo's, is not known)
    if (e->kind == SM_KIND_ARTICLE && e->art.kind == ULT_WK_BRAVE_SLEEP) return hb->radius + 0.55F;
    // wave 4 articles whose hitboxes scale with the model (Kamui's Dragon Fang Shot: param_ryusensya scale_min .. scale_max; ult_article_tier1.inc)
    { f32 wr = hb->radius; if (e->kind == SM_KIND_ARTICLE && ult_article_tier1_reach(w, e, hb->radius, &wr)) return wr; }
    // the charged balls' reach grows with the charge (claim ult.ball.reach)
    if (e->kind == SM_KIND_ARTICLE && (e->art.kind == ULT_WK_MEWTWO_SHADOWBALL || e->art.kind == ULT_WK_LUCARIO_AURABALL)) return hb->radius * ult_article_ball_reach(w, e);
    return hb->radius;
}

// The radius a hitbox is tested with: its reach (above), and under the wide rule (sm_wide.h) a fighter's grown to the mean axis factor; the stored radius is never changed
static f32 hb_radius(World *w, const Entity *e, const Hitbox *hb)
{
    const f32 r = hb_radius_base(w, e, hb);
    const f32 k = ult_wide_k(w, e);
    return k != 1.0F ? sm_wide_radius(k, r) : r;
}

// The game's pair test of a sphere hitbox and a hurtbox capsule (main+0x51EE70 under 0x51D780; claim ult.hit.capsule-sweep). It is not "the segments are closer than the radii": the
// hitbox sphere is swept from its last centre t1 to its centre t0 (a0 -> a1 here) against ONE point p of the hurtbox segment (wa = the capsule's first end, wb = the second):
//   1. the segment's point nearest the sweep's start; within R of it: a hit;
//   2. else p = the segment's point nearest the sweep's infinite LINE (the closest-points parameter of the two lines, clamped to the segment; parallel lines have their own
//      cases), and the sphere hits when its moving centre comes within R of p at some time in 0 .. 1 (a quadratic's first root).
// So a hurtbox end that is nearer the line than the other end is the only one tried: sp_link_boomerang 365 passes hurtbox 9 and not hurtbox 7 (7's nearer end overlaps by 1.0 but
// p is its far end, 0.47 out of reach).
static f32 sw_dot(Vec3 a, Vec3 b) { return (a.x * b.x) + (a.y * b.y) + (a.z * b.z); }
static f32 sw_clamp01(f32 t) { return t < 0.0F ? 0.0F : (t > 1.0F ? 1.0F : t); }
static bool sweep_hits_capsule(Vec3 a0, Vec3 a1, f32 ra, Vec3 wa, Vec3 wb, f32 rb)
{
    const f32 eps = 1.0e-5F;
    f32 rr = ra + rb;
    Vec3 dT = v3_sub(a1, a0);              // the sweep (the game's -vec)
    Vec3 dS = v3_sub(wa, wb);              // from the segment's far end S1 = wb back to wa
    Vec3 r = v3_sub(wb, a0);               // S1 - T1
    f32 cS = sw_dot(dS, dS), cT = sw_dot(dT, dT);
    // 1. the point of the segment nearest the sweep's start
    Vec3 q = wb;
    if (cS >= eps) {
        f32 tt = sw_clamp01(-sw_dot(dS, r) / cS);
        q = v3(wb.x + dS.x * tt, wb.y + dS.y * tt, wb.z + dS.z * tt);
    }
    Vec3 v23 = v3_sub(q, a0);
    if (sw_dot(v23, v23) < rr * rr) return true;
    if (cT < eps) return false;
    // 2. the one point tried against the sweep
    Vec3 p = wb;
    if (cS >= eps) {
        f32 b = sw_dot(dS, dT), den = cS * cT - b * b;
        if (den >= eps) {
            f32 s = (b * sw_dot(dT, r) - cT * sw_dot(dS, r)) / den;
            if (s <= 0.0F) p = wb;
            else if (s >= 1.0F) p = wa;
            else p = v3(wb.x + dS.x * s, wb.y + dS.y * s, wb.z + dS.z * s);
        } else {
            f32 sp = -sw_dot(r, dS) / cS;   // (parallel lines: the sweep start's projection, or an end)
            f32 pe = 0.0F;
            if (sp >= 0.0F && sp <= 1.0F) pe = sp;
            else {
                f32 s4 = sw_dot(r, dT) / cT;   // ((S1 - T1) . dT)/|dT|^2: where the segment's far end falls on the sweep
                if (s4 < 0.0F || s4 > 1.0F) pe = sp < 0.0F ? 0.0F : 1.0F;
            }
            p = v3(wb.x + dS.x * pe, wb.y + dS.y * pe, wb.z + dS.z * pe);
        }
    }
    Vec3 d = v3_sub(p, a0);
    f32 s3 = sw_dot(dT, d), disc = s3 * s3 - cT * (sw_dot(d, d) - rr * rr);
    if (disc < 0.0F) return false;
    f32 tau = (s3 - sm_sqrtf(disc)) / cT;
    return tau >= 0.0F && tau <= 1.0F;
}

static bool hurt_geom(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic, const Hurtbox *hu, bool sweep)
{
    if (hu->state > SM_HURT_INTANGIBLE) return false;   // (a hurtbox that is off, ult.hit.hurtbox-default-off)
    // the attack's part mask (ATTACK arg 31, COLLISION_PART_MASK_*: bit n = COLLISION_PART n) against the hurtbox's part (vl.prc hit_data `part`): the game's pair test ANDs them before any geometry
    // (a hurtbox whose part is not in the mask is not a candidate; ult.hit.part-mask). hb->part of 0 = not given (a native hitbox)
    if (hb->part && vic->kind == SM_KIND_FIGHTER) {
        const UltChar *vc = ult_char(w, vic);
        u32 hi = (u32)(hu - vic->hit.hurt);
        if (hi < vc->nhurt && !(hb->part & vc->hurt[hi].pbit)) return false;
    }
    Vec3 a0, a1;
    hb_segment(hb, &a0, &a1);
    // a weapon's hit takes the hurtbox's stored size, not size * the victim's scale (claim ult.hit.weapon-hurt-scale: Wolf's bullet vs Fox, sp_wolf_blaster: the
    // first contact is the record after the one where the scaled test (margin -0.078) would hit; the unscaled margin is +0.023)
    // (Hero's Explosion takes Fox's scale like a fighter's hit: the loop's pen of the pair that hits sp_brave_airzoom 1027 is 0.1067 with 1.08, claim ult.brave.explosion-scale)
    f32 r = hu->radius * (atk->kind == SM_KIND_ARTICLE && atk->art.kind != ULT_WK_BRAVE_EXPLOSION && !scaled_weapon(atk) ? (atk->art.kind == ULT_WK_RYU_HADOKEN || atk->art.kind == ULT_WK_KEN_HADOKEN ? (hu->radius > 2.0F ? 1.03F : 1.0F) : 1.0F) : ult_fp(w, vic, "scale"));   // (the Hadoken's hits: a fitted 1 + 1/128 on the radius, claim ult.ryu.hadoken-reach)   // (the bone's scale is in the weak test only: with it here sp_mario_up and sp_brave_steel name other pairs, ult.hit.hurtbox-bone-scale)
    // the ink meets the hurtboxes as they stood when the tick began (the fighter's step of this tick taken back) and has to reach 0.22 into them: on that pose its 29 contacts overlap by
    // 0.277 or more and its 5 misses by 0.086 or less (sp_inkling_ink_hit / _mid / _long; claim ult.inkling.ink-contact)
    if (atk->kind == SM_KIND_ARTICLE && atk->art.kind == ULT_WK_INKLING_INKBULLET) {
        Vec3 sh = v3(vic->posture.pos_prev.x - vic->posture.pos.x, vic->posture.pos_prev.y - vic->posture.pos.y, 0.0F);
        Vec3 wa = v3(hu->wa.x + sh.x, hu->wa.y + sh.y, hu->wa.z), wb = v3(hu->wb.x + sh.x, hu->wb.y + sh.y, hu->wb.z);
        return hit_test_capsules(a0, a1, hb_radius(w, atk, hb) - 0.22F, wa, wb, r);
    }
    // Yoshi's thrown egg meets a hurtbox as the capsule the script gives it, from the node's origin (the egg's centre) to its box 1 down; the shield meets the box alone (sp_yoshi_egg_throw 402, sp_yoshi_egg_shield 399;
    // claim ult.yoshi.egg-box)
    if (atk->kind == SM_KIND_ARTICLE && atk->art.kind == ULT_WK_YOSHI_TAMAGO && ult_cart(atk)->status == 0) return hit_test_capsules(atk->posture.pos, hb->pos, hb_radius(w, atk, hb), hu->wa, hu->wb, r);
    if (sweep) return sweep_hits_capsule(a0, a1, hb_radius(w, atk, hb), hu->wa, hu->wb, r);
    return hit_test_capsules(a0, a1, hb_radius(w, atk, hb), hu->wa, hu->wb, r);
}

// A sphere hitbox meets a hurtbox when the closest-segments test passes, except where the game's own sweep (sweep_hits_capsule) excludes the pair and a hurtbox the sweep does pass
// exists: then the game made the other pair and names that one (claim ult.hit.capsule-sweep; sp_link_boomerang 365: hurtbox 7 passes the segment test and fails the sweep, 9 passes
// both and is named). The sweep alone is too strict on the poses this engine tests: the game's hit loop sees the hurtboxes as they stood before the tick's pose (a victim in its hit
// stop is still on the pose it was hit in: sp_sheik_needle's hits 393 .. 399 meet hurtbox 5 on a pose 2.6 away from the traced one), so a pair the sweep fails is kept when no
// hurtbox passes it.
static bool test_hurt(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic, const Hurtbox *hu)
{
    // (COLLISION_SITUATION_MASK is the hurtbox pass's: a raised shield meets a box of either mask, hitbox_applies; shield_upb_mario_fox 403, the air-only sweet box named)
    if (vic->kind == SM_KIND_FIGHTER && (vic->hit.shield.active != 0 || vic->hit.shield.counter != 0) &&
        ((vic->situation == SM_GROUND) ? (hb->flags & SM_HBF_GROUND) == 0 : (hb->flags & SM_HBF_AIR) == 0)) return false;
    if (atk->kind == SM_KIND_ARTICLE && atk->art.kind == 157 && (hb->flags & ULT_HBF_CATCH_ONLY)) return true;   // (the Chain's throw box meets the fighter it holds wherever the sim's thrown pose hangs it: the game's hangs on the Pikmin's node, ult.pikmin.chain-throw-box)
    if (!hurt_geom(w, atk, hb, vic, hu, false)) return false;
    // a fighter's sphere ending in a fighter's hurtbox by less than 0.04 makes no contact (claim ult.hit.weak-min-depth: Mario's up smash on Donkey Kong, 0.03202 misses, tech_donkey 401, with the
    // positions equal to the game's to 1e-5 since wave 39a; the weak hits that hit are 0.0462 and up)
    // (a capsule hitbox's depth is measured along the whole capsule: Ness's down tilt, 0.02 at sp_ness_nrm_dtilt 444, is no hit; claim ult.hit.capsule-min-depth)
    if (atk->kind == SM_KIND_FIGHTER && vic->kind == SM_KIND_FIGHTER) {
        f32 rr = hb_radius(w, atk, hb) + (hu->pwa.x > 0.0F ? hu->radius * hu->pwa.x : hu->radius * ult_fp(w, vic, "scale"));
        Vec3 c0, c1;
        hb_segment(hb, &c0, &c1);
        f32 depth = rr - sm_sqrtf(hb->shape == SM_SHAPE_CAPSULE ? hit_capsule_dist2(c0, c1, hu->wa, hu->wb) : hit_capsule_dist2(hb->pos, hb->pos, hu->wa, hu->wb));
        if (depth > 0.0F && depth < 0.044F) return false;   // (a negative end overlap is a sweep contact: mv_crouch_donkey 1273 hits with -2.7; 0.044: Mega Man's neutral air capsule meets Fox's hurtbox 2 by 0.0427 at sp_rockman_nrm_nair 460 and misses, sp_ike_hit's 0.04625 hits)
        // (a pair that is only a sweep contact, the sphere's present centre clear of the hurtbox, makes no contact under 0.1: Bowser Jr's down air meets Fox's hurtbox 9 along its sweep by 0.06 at
        // sp_koopajr_nrm_dair 496 and the game hits the record after, when the end overlaps by 0.38; claim ult.hit.sweep-min-depth)
        if (depth <= 0.0F && hb->shape != SM_SHAPE_CAPSULE) {
            Vec3 c0, c1;
            hb_segment(hb, &c0, &c1);
            f32 sd = rr - sm_sqrtf(hit_capsule_dist2(c0, c1, hu->wa, hu->wb));
            if (sd > 0.0F && sd < 0.1F) return false;
        }
    }
    // a Pikmin's box that reaches a fighter by less than 0.1 makes no contact (claim ult.pikmin.weak-contact: the purple one's flight box overlaps Fox's hurtbox 5 by 0.085 at sp_pikmin_colors 971 and hits at 972, 0.6)
    if (atk->kind == SM_KIND_ARTICLE && atk->art.kind == 157 && ult_cart(atk)->status == 21 && vic->kind == SM_KIND_FIGHTER && hb->shape != SM_SHAPE_CAPSULE) {   // (the flight only: the smash names hurtbox 0 at a 0.07 overlap, sp_pikmin_smash 342)
        f32 depth = hb_radius(w, atk, hb) + hu->radius - sm_sqrtf(hit_capsule_dist2(hb->pos, hb->pos, hu->wa, hu->wb));   // (the traced hurtbox size, not the fighter's scaled one)
        if (depth > 0.0F && depth < 0.4F) return false;   // (0.4: between 0.23, no hit at sp_pikmin_purple_hit 987, and 0.59, a hit at sp_pikmin_colors 972; wave 38e)
    }
    if (hb->shape == SM_SHAPE_CAPSULE || (atk->kind == SM_KIND_ARTICLE && atk->art.kind == ULT_WK_INKLING_INKBULLET)) return true;
    if (hurt_geom(w, atk, hb, vic, hu, true)) return true;
    // a fighter's sphere that fails the sweep on a victim that is not in hit stop is no hit (the fallback below is for a victim still on the pose it was hit in): Sheik's neutral air at
    // sp_sheik_nrm_nair 503 is a strong pair (pen 0.128 with the scale) that fails the sweep, the game's hit is the record after (claim ult.w51c.sweep-standing)
    if (atk->kind == SM_KIND_FIGHTER && vic->kind == SM_KIND_FIGHTER && !ult_cext(vic)->stopped && vic->fighter.hitlag <= 0 && !strcmp(ult_char(w, atk)->base.name, "sheik")) return false;   // (Sheik only: Pit B's down air at sp_pitb_m_air_d 459 hits on a pair the sweep fails)
    // Samus's homing missile meets a fighter by the game's sweep alone: a pair the sweep fails is no hit, and the fallback below (keep the pair when no hurtbox passes the sweep) does not apply
    // (sp_samus_missile_air 380: hurtbox 7 overlaps and fails the sweep, no hit, the hit is the record after and names 1; sp_samus_missile_n 452 names 1 where the fallback chose 9; claim ult.hit.hurtbox-pick)
    if (atk->kind == SM_KIND_ARTICLE && atk->art.kind == ULT_WK_SAMUS_MISSILE) return false;
    for (u32 k = 0; k < vic->hit.body.nhurt && k < SM_HURTBOXES; k++) {
        const Hurtbox *o = &vic->hit.hurt[k];
        if (o->state == SM_HURT_NONE) break;
        if (o != hu && o->state != SM_HURT_INTANGIBLE && hurt_geom(w, atk, hb, vic, o, true)) return false;
    }
    return true;
}

// The game's hit loop (main+0x3E65D0) sets a pair aside when its overlap (the record's penetration, radii minus the distance) is under 0.1 (the constant at main+0x4471590): the record
// is made with a flag byte (+0x37) and the resolution takes the strong pairs first, so hitbox 1 / hurtbox 0 (overlap 2.5) is named over hitbox 0 / hurtbox 1 (0.094) in hits_jab_rapid 398
// (claim ult.hit.weak-pair; the pool of records holds both, the weak one flagged). Only for a fighter hitting a fighter: the loop's weak branch tests the object class (the fighters' list).
static bool pair_weak(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic, const Hurtbox *hu)
{
    if (atk->kind != SM_KIND_FIGHTER || vic->kind != SM_KIND_FIGHTER) return false;
    // (the overlap is measured along the box: a capsule along its whole length, sp_marth_neutral 345: the sword's capsule from 12 units back overlaps hurtbox 0 by 4.3 where its end sphere is
    // 0.6 short, and the game names 0; a sweeping sphere along its sweep, sp_dolly_crack 348: the sphere's present centre is 0.44 short of hurtbox 0, the sweep from its last centre overlaps
    // it by 1.88, the game's own pen (pairlog `cp` line) is 1.8814 and it names hurtbox 0 before the strong pair of hurtbox 1; hits_jab_rapid 413 equal both ways)
    f32 rr = hb_radius(w, atk, hb) + (hu->pwa.x > 0.0F ? hu->radius * hu->pwa.x : hu->radius * ult_fp(w, vic, "scale"));   // (the radius with the whole bone scale: the fighter's and the joint's)
    Vec3 a0, a1;
    hb_segment(hb, &a0, &a1);
    f32 d2 = hit_capsule_dist2(a0, a1, hu->wa, hu->wb);
    return rr - sm_sqrtf(d2) < 0.1F;   // ref: ult.hit.weak-pair
}

static bool test_clank(World *w, const Entity *a, const Hitbox *ha, const Entity *b, const Hitbox *hb)
{
    // (a hitbox that meets none: a transcendent weapon's)
    if (!(ha->flags & SM_HBF_CLANK) || !(hb->flags & SM_HBF_CLANK)) return false;
    Vec3 a0, a1, b0, b1;
    hb_segment(ha, &a0, &a1);
    hb_segment(hb, &b0, &b1);
    return hit_test_capsules(a0, a1, hb_radius(w, a, ha), b0, b1, hb_radius(w, b, hb));
}

#ifndef ULT_WEAPON_SHIELD_MARGIN
#define ULT_WEAPON_SHIELD_MARGIN 0.5F
#endif
// The shield's second end: Sora's counter shield is a capsule (param_special_lw shield_offset_*1 .. *2 on the top node, which turns only with the facing: the
// offset's z runs along it); every other shield is the sphere at shield.pos (claim ult.trail.counter)
static Vec3 shield_end(const World *w, const Entity *vic)
{
    Vec3 p = vic->hit.shield.pos;
    if (vic->kind != SM_KIND_FIGHTER || !vic->hit.shield.counter || ult_cext(vic)->status != UST_SPECIAL_LW || strcmp(ult_char(w, vic)->base.name, "trail")) return p;
    const f32 sz = ult_vl(w, vic, "param_special_lw", "shield_size"), sc = sz > 0.0F ? vic->hit.shield.radius / sz : 1.0F;
    p.x += (f32)vic->posture.facing * (ult_vl(w, vic, "param_special_lw", "shield_offset_z2") - ult_vl(w, vic, "param_special_lw", "shield_offset_z1")) * sc;
    p.y += (ult_vl(w, vic, "param_special_lw", "shield_offset_y2") - ult_vl(w, vic, "param_special_lw", "shield_offset_y1")) * sc;
    return p;
}

static bool test_shield(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic)
{
    Vec3 a0, a1;
    hb_segment(hb, &a0, &a1);
    if (atk->kind == SM_KIND_ARTICLE && ult_toad_counter(w, vic)) {
        a0 = a1 = v3(a1.x - (atk->posture.pos.x - atk->posture.pos_prev.x), a1.y - (atk->posture.pos.y - atk->posture.pos_prev.y), a1.z);
    }   // (Toad's guard meets a weapon at the place it had in the record before: Fox's laser, 7 a record, is 11.04 from the bubble at 359 and 4.4 inside it at 360, and Peach turns at 361; claim ult.peach.toad-counter)
    // a weapon meets the shield's sphere only by a margin: the game's hit is the record after the first overlap (up to 0.41 deep for Luigi's fireball in sp_luigi_fire_shield; claim ult.hit.weapon-shield-reach)
    // the contact sphere is smaller than the shown bubble: shield_upb_mario_fox 412 (a box 3.0 across 10.5 from the centre of a bubble 8.04 across touches in the shown size and not in the game: under
    // 0.932), shield_proj_fox_mario 418 (Fox's laser, 1.44, 9.61 from Mario's bubble 8.78: under 0.931), sp_purin_roll_shield 402 (under 0.948); 0.92 is a fitted point of that bracket; claim ult.shield.contact-radius
    // (wave 28 merge: a fighter's box meets the 0.92 sphere above; a weapon keeps its absolute margin, whose bracket (0.41 .. 1.3 deep) is narrower than 0.92 of a bubble allows for Luigi's fireball)
    f32 shr = atk->kind == SM_KIND_ARTICLE ? vic->hit.shield.radius - ULT_WEAPON_SHIELD_MARGIN : vic->hit.shield.radius * 0.92F;
    if (vic->kind == SM_KIND_FIGHTER && ult_wide_k(w, vic) != 1.0F) shr = sm_wide_radius(ult_wide_k(w, vic), shr);   // (the wide rule: the bubble grows with the body, as a hit sphere does)
    return hit_test_capsules(a0, a1, hb_radius(w, atk, hb), vic->hit.shield.pos, shield_end(w, vic), shr);
}

// COLLISION_SITUATION_MASK: the victim's situation (ground, air)
static bool hitbox_applies(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic)
{
    if (atk->kind == SM_KIND_FIGHTER && ult_cext(atk)->atk_sleep) return false;   // (AttackModule::sleep)
    if (atk->kind == SM_KIND_FIGHTER && (hb->flags & ULT_HBF_REPL)) return false;
    if (vic->kind == SM_KIND_ARTICLE) return vic->game == SM_GAME_ULTIMATE;   // (a clank with a weapon's hitbox)
    if (vic->kind != SM_KIND_FIGHTER || !ult_cext(vic)->in_play) return false;
    if ((hb->flags & ULT_HBF_FRONT_LR) && vic->posture.facing == atk->posture.facing) return false;   // (set_lr_check_front_lr: a fighter facing away is not met; claim ult.hit.front-lr)
    if (atk->kind == SM_KIND_ARTICLE && atk->art.kind == ULT_WK_PACMAN_TRAMPOLINE && ult_cext(vic)->status == 207) return false;   // (the break's box meets the fighter held on the board: no hit in the game, sp_pacman_uphit 524)
    if (atk->kind == SM_KIND_ARTICLE && atk->art.kind == ULT_WK_PICKEL_BLAST && ult_pk_blast_spares(w, atk, vic)) return false;   // (the TNT's blast and the fighter stopped on its plate: ult.pickel.tnt-blast)
    // a catch-only hitbox (the pummel) meets the fighter its owner holds and nobody else; the held fighter meets nothing else
    // (Kazuya's Demon Slayer and Rage Drive hit the fighter they hold with an ordinary box once the ground impact comes: DEMON_DIVED 458, sp_demon_dhit 421, sp_demon_w38_rage_lw 509; claim ult.demon.dive-hit)
    bool demon_held = atk->kind == SM_KIND_FIGHTER && ult_cext(atk)->catch_target == (s8)entity_index(w, vic) && ult_cext(vic)->status == 458 && ult_cext(vic)->captured_by == (s8)entity_index(w, atk);
    // (Wario's Chomp: the bite's ordinary box hits the fighter his mouth holds, BITTEN_WARIO 238: sp_wario_pt_chomp_heal 354, 381, 400, 444; claim ult.wario.bite-heal)
    if (atk->kind == SM_KIND_FIGHTER && !demon_held && ult_cext(vic)->status == 238 && ult_cext(vic)->captured_by == (s8)entity_index(w, atk) && !strcmp(ult_char(w, atk)->base.name, "wario")) demon_held = true;
    if (atk->kind == SM_KIND_FIGHTER && !demon_held && ((hb->flags & ULT_HBF_CATCH_ONLY) != 0) != (ult_cext(atk)->catch_target == (s8)entity_index(w, vic)) && !ult_gaogaen_follow_hit(w, atk, vic) && !ult_reflet_drain_target(w, atk, vic)) return false;
    if (atk->kind == SM_KIND_ARTICLE && (hb->flags & ULT_HBF_CATCH_ONLY)) {   // (a Pikmin's box of the Chain's throw, set_catch_only_all: only the fighter its owner holds; ult_ft_pikmin_art_chain.inc)
        const Entity *own = world_entity((World *)w, atk->art.spawner);
        if (!own || own->kind != SM_KIND_FIGHTER || ult_cext(own)->catch_target != (s8)entity_index(w, vic)) return false;
    }
    if (vic->hit.shield.active != 0 || vic->hit.shield.counter != 0) return true;   // (a raised shield takes a box of either situation mask: test_hurt then holds the mask for the body)
    return (vic->situation == SM_GROUND) ? (hb->flags & SM_HBF_GROUND) != 0 : (hb->flags & SM_HBF_AIR) != 0;
}

// Hit statuses 0 normal, 1 invincible (hit, no damage) connect; 2 xlu and 3 off don't.
static bool hurt_open(World *w, const Entity *vic)
{
    (void)w;
    // (a held fighter is open to its holder's catch-only hitbox alone: hitbox_applies)
    return ult_body_status(vic) < 2;
}

static bool can_target(World *w, const Entity *atk, const Entity *vic)
{
    // a weapon doesn't hit the fighter it scores for, nor another weapon (their meeting is
    // article_detect_articles'); a fighter's hitboxes meet a weapon's only as a clank
    if (atk->kind == SM_KIND_ARTICLE || vic->kind == SM_KIND_ARTICLE) {
        if (atk->kind == SM_KIND_ARTICLE && vic->kind == SM_KIND_ARTICLE) return false;
        const Entity *art = atk->kind == SM_KIND_ARTICLE ? atk : vic, *f = atk->kind == SM_KIND_ARTICLE ? vic : atk;
        if (f->kind != SM_KIND_FIGHTER || art->game != SM_GAME_ULTIMATE || ult_cart(art)->ended || ult_cart(art)->pending || ult_cart(art)->notest) return false;
        if (ult_article_hits_owner(art)) return true;
        s32 cr = article_credit(w, entity_index(w, art));
        if (cr == entity_index(w, f)) return false;
        // nor the other bodies of its owner's player (the Ice Climbers' Blizzard goes through Nana; claim ult.popo.blizzard-partner)
        return !(cr >= 0 && cr < w->nentities && w->entities[cr].kind == SM_KIND_FIGHTER && w->entities[cr].fighter.port == f->fighter.port);
    }
    // a grabbed fighter and its grabber don't hit each other (the throw's hit is dealt by the throw) but for the pummel's catch-only hitbox
    // (hitbox_applies); nobody else reaches a held fighter
    const UltExt *xv = ult_cext(vic);
    s8 ai = (s8)entity_index(w, atk);
    if (xv->captured && xv->captured_by != ai) return false;
    if (ult_gaogaen_follow_hit(w, atk, vic)) return true;   // (Incineroar's Shoulder / Lariat box meets the fighter flying back to him, claim ult.gaogaen.follow-hit)
    return xv->catch_target != ai;
}

static bool shield_up(World *w, const Entity *vic) { (void)w; return vic->hit.shield.active != 0 || vic->hit.shield.counter != 0; }

// The group's hitboxes got a record for v this frame: the probe lists it from the next record (the
// part's contact list moves to its history then).
static void mark_new(Entity *atk, u8 group, s8 v)
{
    u8 *rec = atk->kind == SM_KIND_ARTICLE ? ult_art(atk)->rec_new : ult_ext(atk)->rec_new;
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if (atk->hit.hb[i].state != SM_HB_OFF && atk->hit.hb[i].group == group && v >= 0 && v < 8) rec[i] |= (u8)(1u << v);
}

// A contact that took no effect still lands in the box's records (Bayonetta's Witch Time: the box lists her from the next record, sp_bayonetta_wt40_smash 365)
void ult_hit_record_contact(Entity *atk, u32 hb, s8 victim)
{
    if (hb >= SM_HITBOXES) return;
    hitbox_record_group(&atk->hit, atk->hit.hb[hb].group, victim, SM_REC_HURT, 0, 4);
    mark_new(atk, atk->hit.hb[hb].group, victim);
}

// (a position in 1/32 units, rounded; the hit log's ghost slots)
static s32 ult_q32(f32 v) { return (s32)(v * 32.0F + (v < 0.0F ? -0.5F : 0.5F)); }

// The record a fighter's hit leaves in the other boxes of its group lapses at the HITTING box's rehit rate (the sword fighters' up smash: its ground-only launching box has rehit 2 and the three
// damage boxes above it, rehit 0, are free to hit the launched fighter once those 2 ticks are over: sp_marth_nrm_smash 349 .. 352; claim ult.hit.group-rehit-rate)
static void group_rehit_rate(Hits *hs, const Hitbox *h, s8 victim)
{
    if (!h->rehit) return;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *o = &hs->hb[i];
        if (o == h || o->state == SM_HB_OFF || o->group != h->group || o->rehit == h->rehit) continue;
        for (u32 j = 0; j < SM_HIT_RECORDS; j++)
            if (o->rec[j].victim == victim) o->rec[j].rehit = h->rehit;
    }
}

// The fighters' record lapse: a record with a rate lapses whatever the rate of the box that holds it (group_rehit_rate); hitbox_tick_records needs the box's own
void ult_tick_hit_records(Hits *hs)
{
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &hs->hb[i];
        if (hb->state == SM_HB_OFF) continue;
        for (u32 j = 0; j < SM_HIT_RECORDS; j++) {
            HitRecord *r = &hb->rec[j];
            if (r->victim < 0 || !r->rehit) continue;
            if (--r->rehit == 0) { r->victim = -1; r->flags = 0; r->clank_group = 0; }
        }
    }
}

static void on_hurt(World *w, Entity *atk, u32 hb, Entity *vic, u32 hurt)
{
    s8 v = (s8)entity_index(w, vic);
    Hitbox *h = &atk->hit.hb[hb];
    hitbox_record_group(&atk->hit, h->group, v, SM_REC_HURT, 0, SM_HIT_RECORDS);
    if (atk->kind == SM_KIND_FIGHTER) group_rehit_rate(&atk->hit, h, v);
    mark_new(atk, h->group, v);
    if (atk->kind == SM_KIND_ARTICLE) {
        atk->art.outcome |= SM_AOUT_HIT;
        ult_art(atk)->hit_victim = v;
        ult_art(atk)->hit_hurt = (s16)hurt;
    }
    HitEvent *ev = hitlog_add(w, SM_HEV_HIT, (s8)entity_index(w, atk), v);
    if (!ev) return;
    ev->hitbox = (s8)hb;
    ev->other = (s8)hurt;
    // ref: the game's hit loop for a body whose whole hit status is INVINCIBLE: the contact stops the attacker and does nothing else (no damage, no log, no reaction; Hero's Steel, sp_brave_steel 1261;
    // claim ult.hit.invincible-connect)
    ev->mute = vic->kind == SM_KIND_FIGHTER && ult_body_status(vic) == 1;
    if (atk->kind == SM_KIND_ARTICLE) {
        ev->game[ULT_EV_ITEM] = (s32)atk->art.id + 1, ev->game[ULT_EV_NEWFMT] = ult_article_hit_bare(atk) ? 2 : (ult_article_new_events(atk) || ult_pkobj_new_events(atk));   // (2: the damage of this hit is logged bare)
        // a single-hit weapon is gone by the time the effects read the log: keep what its spark needs (ult_vfx_hit_ghost; presentation only,
        // never printed: the trace names its slots)
        ev->game[ULT_EV_GHOST_ATTR] = (s32)((h->flags & ULT_HBF_NO_HITSET) ? ULT_ATTR_NO_HIT_SET : (u32)ult_cart(atk)->hb_attr[hb]);   // (claim ult.vfx.no-hitlag-no-set)
        ev->game[ULT_EV_GHOST_XY] = (s32)(((u32)(u16)(s16)ult_q32(h->pos.x)) | ((u32)(u16)(s16)ult_q32(h->pos.y) << 16));
        const Vec3 gp = ult_hb_contact_from(atk, h);   // (ult_vfx_hit_contact_pt's sweep start for a live box; a weapon's first record: its safe-position point)
        ev->game[ULT_EV_GHOST_PREV] = (s32)(((u32)(u16)(s16)ult_q32(gp.x)) | ((u32)(u16)(s16)ult_q32(gp.y) << 16));
        f32 rad8 = h->radius * 8.0F;
        ev->game[ULT_EV_GHOST_Z] = (s32)(((u32)(u16)(s16)ult_q32(h->pos.z)) | ((h->sound >> 8) & 3u) << 16 | (u32)(rad8 < 0.0F ? 0.0F : rad8 > 255.0F ? 255.0F : rad8) << 18 |
                                          (ult_weapon_no_hit_set(atk->art.kind) ? ULT_GHOST_Z_WEAPON_NO_SET : 0u));   // (claim ult.vfx.weapon-no-hit-set)
    }
    // the damage log's value: the victim takes x the 1v1 multiplier (claim ult.hit.1v1-damage)
    ev->damage = ult_stale_damage(w, atk, h, false) * ult_damage_taken_mul(w) * ult_brave_taken_mul(w, vic) * ult_shulk_taken_mul(w, vic);
    if (vic->kind == SM_KIND_FIGHTER && ult_cext(vic)->ink_on_me > 0.0F && ult_ink_attacker(w, atk))   // (the ink on the victim, before the 1v1 multiplier: ult_damage.c apply_hit, claims ult.inkling.ink-damage / ink-melee)
        ev->damage = ult_stale_damage(w, atk, h, false) * (1.0F + ult_ink_level(ult_cext(vic)) / 360.0F) * ult_damage_taken_mul(w);
    // a catch-only box meeting the fighter its owner has thrown (Fox's and Link's throws): the log holds the throw's own damage (ATTACK_ABS THROW), staled as the throw is (hits_throw_fm_f 430: 3.78
    // = 3.0 x 1.05 x 1.2 against the box's 5.04); Pichu's forward-throw zaps and Pyra's / Mythra's back throw box (frame 14, 3.78 = 3.0 x 1.26 against the throw's 2.5) log their own box (1.89 = 1.5 x 1.26, sp_pichu_w42e_grab 481; claim ult.pichu.throw-zap, ult.w52a.thrown-zap)
    const Entity *pk_piston = ult_pickel_piston_thrower(w, atk, vic);   // (Steve's piston on the fighter he throws: the throw's catch-only kind, ult.pickel.piston)
    const Entity *pk_thrower = pk_piston ? pk_piston : ult_pikmin_chain_thrower(w, atk);   // (the Chain's up / forward throw box, ult_ft_pikmin_art_chain.inc)
    if ((atk->kind == SM_KIND_FIGHTER || pk_thrower) && ((h->flags & ULT_HBF_CATCH_ONLY) || pk_piston) && (pk_thrower || (strcmp(ult_char(w, atk)->base.name, "pichu") && !ult_back_zap(w, atk))) && vic->kind == SM_KIND_FIGHTER && ult_cext(vic)->status == UST_THROWN && ult_cext(pk_thrower ? pk_thrower : atk)->throw_set) {
        Hitbox t = *h;
        t.damage = ult_cext(pk_thrower ? pk_thrower : atk)->throw_damage;
        if (pk_thrower && !pk_piston && ult_cext(pk_thrower)->dmg_mul > 0.0F) t.damage /= ult_cext(pk_thrower)->dmg_mul;   // (the logged damage is the throw's without the Chain's power: 6.804 where the throw deals 8.1648)
        ev->damage = ult_stale_damage(w, pk_thrower ? pk_thrower : atk, &t, false) * ult_damage_taken_mul(w);
    }
    if (atk->kind == SM_KIND_FIGHTER && ult_cext(atk)->hb_attr[hb] == ult_h40("collision_attr_turn")) ev->damage = 0.0F;   // (the cape's hit shows none)
    ev->angle = h->angle;
}

static void on_shield(World *w, Entity *atk, u32 hb, Entity *vic)
{
    s8 v = (s8)entity_index(w, vic);
    Hitbox *h = &atk->hit.hb[hb];
    hitbox_record_group(&atk->hit, h->group, v, SM_REC_SHIELD, 0, SM_HIT_RECORDS);
    mark_new(atk, h->group, v);
    if (atk->kind == SM_KIND_ARTICLE) {
        atk->art.outcome |= SM_AOUT_SHIELD;
        ult_art(atk)->shield_victim = v;
    }
    HitEvent *ev = hitlog_add(w, SM_HEV_SHIELD, (s8)entity_index(w, atk), v);
    if (!ev) return;
    ev->hitbox = (s8)hb;
    ev->damage = h->damage;
    if (vic->hit.shield.counter) ev->mute = 2;   // (the counter's absorb: no trace event, both sides stop for 20 ticks; claim ult.counter.hit)
    if (atk->kind == SM_KIND_ARTICLE) {
        ev->game[ULT_EV_ITEM] = (s32)atk->art.id + 1;
        // the probe logs no shield contact of a reflectable projectile (Mario's and Luigi's fireballs, Pikachu's bolt, Samus's Charge Shot, PK Fire: sp_*_shield); the water and the egg are logged
        // (claim ult.hit.weapon-shield-silent). 3: the trace leaves the event out (ULT_EV_NEWFMT is a hit event's otherwise)
        if ((article_flags(atk) & SM_ARTF_REFLECTABLE) && atk->art.kind != ULT_WK_MARIO_PUMP_WATER && atk->art.kind != ULT_WK_YOSHI_TAMAGO) ev->game[ULT_EV_NEWFMT] = 3;
        if (atk->art.kind == ULT_WK_YOSHI_TAMAGO || atk->art.kind == ULT_WK_MURABITO_CLAYROCKET || atk->art.kind == ULT_WK_SHIZUE_CLAYROCKET || atk->art.kind == ULT_WK_DUCKHUNT_CAN || atk->art.kind == ULT_WK_DUCKHUNT_CLAY || atk->art.kind == ULT_WK_TOONLINK_BOOMERANG) ev->game[ULT_EV_NEWFMT] = 4;   // (Toon Link's Boomerang logs its shield contact, sp_toonlink_w55c_boom_shield 350, claim ult.w55c.boom-shield)   // (Duck Hunt's can and clay log their shield contact too, sp_duckhunt_w51e_canshield 354, claim ult.w54b.duck-shield; the egg's shield contact is logged, unlike the other weapons': sp_yoshi_egg_shield 399; the marker keeps it past the weapon rule; the Lloid Rocket's too, sp_murabito_rocket_shield 393, claim ult.murabito.rocket-shield)
        if (ult_article_shield_logged(atk)) ev->game[ULT_EV_NEWFMT] = 4;   // (Pyra's and Mythra's sword: the shield contact is logged, as the egg's: sp_eflame_w50e_shield 356, 362; claim ult.w51f.sword-shield)
    }
}

static const HitDetect kDetect = {
    .records = SM_HIT_RECORDS,
    .clank = 1,
    .can_target = can_target,
    .hitbox_applies = hitbox_applies,
    .test_clank = test_clank,
    .test_shield = test_shield,
    .test_hurt = test_hurt,
    .weak = pair_weak,
    .on_clank = ult_on_clank,
    .on_shield = on_shield,
    .on_hurt = on_hurt,
    .hurt_open = hurt_open,
    .shield_up = shield_up,
};

// A fighter's hitbox against the articles that take a fighter's hit (Wii Fit's Header ball: ult_ft_wiifit_art.inc, claim ult.item.struck-by-fighter). The hit is recorded on the article (its own lock
// against a second hit, not in the fighter's hit list: the trace shows no contact), so a rollback replays it from the entities alone. The article that is struck reacts in ult_article_struck.
static void strike_items(World *w)
{
    for (s32 ai = 0; ai < w->nentities; ai++) {
        Entity *art = &w->entities[ai];
        f32 r = 0.0F;
        if (art->kind != SM_KIND_ARTICLE || !entity_live(art) || !ult_article_strikable(w, art, &r)) continue;
        for (s32 fi = 0; fi < w->nentities; fi++) {
            Entity *atk = &w->entities[fi];
            if (atk->kind != SM_KIND_FIGHTER || atk->game != SM_GAME_ULTIMATE || !entity_live(atk) || !ult_cext(atk)->in_play || ult_cext(atk)->captured) continue;
            for (u32 i = 0; i < SM_HITBOXES; i++) {
                const Hitbox *hb = &atk->hit.hb[i];
                if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW || (hb->flags & (SM_HBF_GRAB | ULT_HBF_CATCH_ONLY))) continue;
                if (!(hb->flags & (art->situation == SM_GROUND ? SM_HBF_GROUND : SM_HBF_AIR))) continue;
                Vec3 a0, a1, p0 = art->posture.pos, p1 = art->posture.pos;
                hb_segment(hb, &a0, &a1);
                (void)ult_article_strike_seg(w, art, &p0, &p1);   // (the tree's capsule, wave 35e)
                if (!hit_test_capsules(a0, a1, hb_radius(w, atk, hb), p0, p1, r)) continue;
                if (ult_article_struck(w, art, atk, i)) break;
            }
            if (!ult_article_strikable(w, art, &r)) break;   // (struck: the next fighter finds it locked)
        }
        // another weapon's box on it (Fox's laser on a clinging Pikmin: ult_article_struck_by_weapon, PT1219 round 5)
        for (s32 wi = 0; wi < w->nentities && ult_article_strikable(w, art, &r); wi++) {
            Entity *wp = &w->entities[wi];
            if (wp == art || wp->kind != SM_KIND_ARTICLE || wp->game != SM_GAME_ULTIMATE || !entity_live(wp) || ult_cart(wp)->ended || ult_cart(wp)->pending) continue;
            for (u32 i = 0; i < SM_HITBOXES; i++) {
                const Hitbox *hb = &wp->hit.hb[i];
                if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW || (hb->flags & (SM_HBF_GRAB | ULT_HBF_CATCH_ONLY))) continue;
                if (!(hb->flags & (art->situation == SM_GROUND ? SM_HBF_GROUND : SM_HBF_AIR))) continue;
                Vec3 a0, a1, p0 = art->posture.pos, p1 = art->posture.pos;
                hb_segment(hb, &a0, &a1);
                // (a weapon's first record: its box swept over the record's flight, from where it was made: the laser made against the clinging Pikmin at Fox's gun hits it
                //  in the record it joins, sp_pikmin_cling_mash 440)
                if (hb->state == SM_HB_FIRST) a0 = v3(a1.x - ult_cart(wp)->speed[0], a1.y - ult_cart(wp)->speed[1], a1.z);
                (void)ult_article_strike_seg(w, art, &p0, &p1);
                if (!hit_test_capsules(a0, a1, hb->radius, p0, p1, r)) continue;
                if (ult_article_struck_by_weapon(w, art, wp, i)) break;
            }
        }
    }
}

// Oracle feeding (ARCHITECTURE §5.1): "hit.contacts" serves the tick's traced contacts on this victim
// instead of detecting them (ultimatesim --feed hits).
static void detect(World *w, Entity *e)
{
    if (e->kind == SM_KIND_ARTICLE) {
        // projectile against projectile, once a frame (from the first weapon, after the fighters)
        for (s32 i = 0; i < entity_index(w, e); i++)
            if (w->entities[i].kind == SM_KIND_ARTICLE && w->entities[i].game == SM_GAME_ULTIMATE) return;
        strike_items(w);
        ult_article_detect_articles(w);
        return;
    }
    if (e->kind != SM_KIND_FIGHTER) return;
    ult_bayo_witch_search(w, e);   // (Bayonetta's stance, ult_slow_dodge.c)
    UltContactFeed feed;
    if (oracle(w, e, "hit.contacts", &feed, sizeof feed)) {
        for (u32 i = 0; i < feed.n && i < ULT_FEED_CONTACTS; i++) {
            if (feed.c[i].attacker < 0 || feed.c[i].attacker >= w->nentities) continue;
            Entity *atk = &w->entities[feed.c[i].attacker];
            u32 hb = feed.c[i].hitbox >= 0 && feed.c[i].hitbox < SM_HITBOXES ? (u32)feed.c[i].hitbox : 0;
            if (feed.c[i].kind == SM_HEV_HIT) on_hurt(w, atk, hb, e, feed.c[i].other >= 0 ? (u32)feed.c[i].other : 0);
            else if (feed.c[i].kind == SM_HEV_SHIELD) on_shield(w, atk, hb, e);
            else if (feed.c[i].kind == SM_HEV_CLANK) ult_on_clank(w, atk, hb, e, feed.c[i].other >= 0 ? (u32)feed.c[i].other : 0);
        }
        return;
    }
    // the weapons against this fighter's reflector first (a reflected hitbox gets a record and goes no
    // further; ult_article.c)
    ult_article_detect_reflect(w, e);
    ult_absorber_detect(w, e);
    ult_pocket_detect(w, e);
    hit_detect_victim(w, e, &kDetect);
}

// --- trace -------------------------------------------------------------------------------------------

static void put_v3(FILE *o, const char *key, Vec3 v) { fprintf(o, ",\"%s\":[%.9g,%.9g,%.9g]", key, v.x, v.y, v.z); }

static const char *const kHurtState[] = { "normal", "invincible", "intangible", "off" };

void ult_trace_hits(const World *w, const Entity *e, FILE *o)
{
    const Hits *h = &e->hit;
    const UltExt *x = ult_cext(e);
    const UltChar *c = ult_char(w, e);
    u32 whole = ult_body_status(e);
    u32 ws = h->body.state >= SM_HURT_NORMAL ? h->body.state - SM_HURT_NORMAL : 0;
    u32 ts = h->body.timed >= SM_HURT_NORMAL ? h->body.timed - SM_HURT_NORMAL : 0;
    fprintf(o, ",\"body\":{\"state\":\"%s\",\"intangible\":%d,\"invincible\":%d,\"x\":{\"ultimate\":{\"whole\":%u,\"timed\":%u}}}",
            kHurtState[whole], h->body.intangible, h->body.invincible, ws, ts);
    fprintf(o, ",\"shield\":{\"active\":%s,\"health\":%.9g", h->shield.active ? "true" : "false", h->shield.health);
    if (h->shield.active) fprintf(o, ",\"size\":%.9g", h->shield.radius * (h->shield.size > 0.0F ? h->shield.size : 1.0F));
    fputc('}', o);
    // a reflector (ReflectorModule) while it is up: the probe's `reflect` (items.rs)
    if (h->reflect.mode & SM_RFL_REFLECT) {
        char b0[32];
        fprintf(o, ",\"reflect\":{\"active\":true,\"size\":%s,\"x\":{\"ultimate\":{\"pos\":[%.9g,%.9g,%.9g]}}}",
                ult_f32s(h->reflect.radius, b0, sizeof b0), h->reflect.pos.x, h->reflect.pos.y, h->reflect.pos.z);
    }
    if (!x->in_play) return;
    fputs(",\"hitboxes\":[", o);
    int n = 0;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        const Hitbox *hb = &h->hb[i];
        if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW || x->atk_sleep) continue;
        if (ult_hook_spent((World *)w, (Entity *)e, hb)) continue;   // (the hook has hit: the game's record has no box, ult_ft_hookshot.c)
        fprintf(o, "%s{\"id\":%u,\"group\":%u,\"bone\":%llu", n++ ? "," : "", i, hb->group, (unsigned long long)bone_hash(c, hb->bone));
        put_v3(o, "pos", hb->pos);
        put_v3(o, "pos_prev", hb->shape == SM_SHAPE_CAPSULE ? hb->pos : hb->pos_prev);
        char b0[32], b1[32];
        fprintf(o, ",\"size\":%s,\"damage\":%s,\"angle\":%d,\"kbg\":%d,\"bkb\":%d,\"wkb\":%d,\"element\":%llu",
                ult_f32s(hb->radius, b0, sizeof b0), ult_f32s(hb->damage, b1, sizeof b1), hb->angle, (s32)hb->kbg, (s32)hb->bkb,
                (s32)hb->wkb, (unsigned long long)x->hb_attr[i]);
        fputs(",\"hit\":[", o);
        int k = 0;
        for (u32 r = 0; r < SM_HIT_RECORDS; r++)
            // (a clank's record isn't in the part's contact history)
            if (hb->rec[r].victim >= 0 && (hb->rec[r].flags & ~SM_REC_CLANK) && !(hb->rec[r].victim < 8 && (x->rec_new[i] >> hb->rec[r].victim & 1)))
                fprintf(o, "%s%d", k++ ? "," : "", w->entities[hb->rec[r].victim].fighter.port);
        fputs("]", o);
        fprintf(o, ",\"x\":{\"ultimate\":{\"shape\":\"%s\"", hb->shape == SM_SHAPE_CAPSULE ? "capsule" : "sphere");
        put_v3(o, "pos2", hb->shape == SM_SHAPE_CAPSULE ? hb->pos_prev : hb->pos);
        fputs("}}}", o);
    }
    fputs("]", o);
    fputs(",\"grabboxes\":[", o);
    n = 0;
    for (u32 i = 0; i < ULT_GRABBOXES; i++) {
        if (!x->grab[i].active || x->grab[i]._pad1[0] || (x->grab[i].situation & 0x40)) continue;   // (0x40: Olimar's Chain boxes, the Pikmin's own, not listed)
        fprintf(o, "%s{\"id\":%u", n++ ? "," : "", i);
        put_v3(o, "pos", x->grab[i].pos);
        fprintf(o, ",\"size\":%.9g}", x->grab[i].size);
    }
    fputs("]", o);
    fputs(",\"hurtboxes\":[", o);
    for (u32 i = 0; i < h->body.nhurt; i++) {
        const Hurtbox *hu = &h->hurt[i];
        fprintf(o, "%s{\"id\":%u,\"bone\":%llu,\"shape\":\"capsule\"", i ? "," : "", i,
                (unsigned long long)(i < c->nhurt ? c->hurt[i].node : 0));
        u32 st = hu->state >= SM_HURT_NORMAL ? hu->state - SM_HURT_NORMAL : 0;
        bool hoff = st == 3 && !(hu->flags & 4);   // (a hurtbox that was never on shows no place and no size; one turned off holds its last, ult.hit.hurtbox-off-hold)
        put_v3(o, "a", hoff ? v3(0.0F, 0.0F, 0.0F) : hu->wa);
        put_v3(o, "b", hoff ? v3(0.0F, 0.0F, 0.0F) : hu->wb);
        if (st < whole) st = whole;
        fprintf(o, ",\"size\":%.9g,\"state\":\"%s\"}", hoff ? 0.0F : hu->radius, kHurtState[st < 4 ? st : 0]);
    }
    fputs("]", o);
}

// ref: the game's catch test (native, not read): Mario's grab whiffs on a Fox in DOWN (the bounce, 520) and in DOWN_WAIT (600) and catches him at the
// same distance once he stood up (830): hits_grab_down, hits_grab_down_bound. The other lying statuses follow by analogy (claim ult.grab.down-immune)
bool ult_lying_uncatchable(const Entity *e)
{
    const s32 st = ult_cext(e)->status;
    return (st >= 0x50 && st <= 0x55) || st == 0x5A;
}

u32 ult_body_status(const Entity *e)
{
    const HitBody *b = &e->hit.body;
    u32 s = b->state >= SM_HURT_NORMAL ? b->state - SM_HURT_NORMAL : 0;
    u32 t = b->timed >= SM_HURT_NORMAL ? b->timed - SM_HURT_NORMAL : 0;
    return s > t ? (s < 4 ? s : 3) : (t < 4 ? t : 3);
}

static s32 port_of(const World *w, s32 ent)
{
    if (ent < 0 || ent >= w->nentities) return -1;
    if (w->entities[ent].kind == SM_KIND_ARTICLE) return article_credit_port(w, ent);
    return w->entities[ent].fighter.port;
}

static f32 bits_f(s32 b)
{
    f32 f;
    memcpy(&f, &b, 4);
    return f;
}

// The probe's event order: detection events (clank, shield, hit, grab) first, then the outcomes
// (damage, di), each group in log order.
void ult_trace_events(const World *w, FILE *o)
{
    const HitLog *l = &w->hitlog;
    if (!l->n) return;
    int n = 0;
    for (int pass = 0; pass < 2; pass++) {
        for (u32 i = 0; i < l->n; i++) {
            const HitEvent *ev = &l->ev[i];
            bool det = SM_HEV_IS_CONTACT(ev->kind);
            char fb[32];
            if (det != (pass == 0)) continue;
            if (ev->mute) continue;   // (a contact an invincible body ignored: ult.hit.invincible-connect)
            if (ev->kind == SM_HEV_SHIELD && ev->game[ULT_EV_NEWFMT] == 3) continue;   // (a reflectable weapon's shield contact: on_shield)
            // a weapon's hit that sets a damage log (a knockback) shows only as its damage event; the hit event is the no-reaction hit's (the probe: Mario's
            // fireball, hits of Fox's laser; claim ult.article.bounce-shot)
            if (ev->kind == SM_HEV_HIT && ev->game[ULT_EV_ITEM] > 0 && ev->game[ULT_EV_NEWFMT] != 1) {
                bool dmg = false;
                for (u32 j = 0; j < l->n && !dmg; j++)
                    dmg = l->ev[j].kind == SM_HEV_DAMAGE && l->ev[j].victim == ev->victim &&
                          (l->ev[j].hitbox == ev->hitbox || (l->ev[j].attacker < 0 && l->ev[j].hitbox < 0 && ev->game[ULT_EV_NEWFMT] == 2));
                if (dmg) continue;
            }
            // a weapon whose damage-0 hit the probe does not log (Snake's Nikita missile touching a fighter: sp_snake_art 556)
            if (ev->kind == SM_HEV_HIT && ev->damage == 0.0F && ev->attacker >= 0 && ev->game[ULT_EV_ITEM] > 0 && ult_article_silent_zero(&w->entities[ev->attacker])) continue;
            // a flinchless hit that deals nothing (Luigi's Cyclone suction, hitbox 4: sp_luigi_ground) is not logged by the probe (claim ult.hit.vacuum-silent)
            if (ev->kind == SM_HEV_HIT && ev->damage == 0.0F && ev->attacker >= 0 && (ev->game[ULT_EV_ITEM] <= 0 || ult_article_hits_owner(&w->entities[ev->attacker])) && ev->hitbox >= 0 && ev->hitbox < SM_HITBOXES &&
                (w->entities[ev->attacker].hit.hb[ev->hitbox].flags & SM_HBF_FLINCHLESS))
                continue;
            // Captain's Raptor Boost (SPECIAL_S start, hitbox 0 / 1): a fighter's box that deals nothing and pushes nothing (damage, kbg, wkb and bkb all 0) makes contact (the fighter's flag
            // and nothing else): the probe logs no hit, no damage and no stop on either side (sp_captain_raptor_hit 330; claim ult.attack.zero-power-silent)
            if (ev->kind == SM_HEV_HIT && ev->damage == 0.0F && ev->attacker >= 0 && ev->game[ULT_EV_ITEM] <= 0 && ev->hitbox >= 0 && ev->hitbox < SM_HITBOXES &&
                ult_hb_zero_power(&w->entities[ev->attacker].hit.hb[ev->hitbox]))
                continue;
            // Wario's Waft (collision_attr_slip) on a fighter it trips: SLIP takes the hit with no event (sp_wario_w42g_waft_air 358; claim ult.hit.slip-attr)
            if (ev->kind == SM_HEV_HIT && ev->damage == 0.0F && ev->attacker >= 0 && ev->game[ULT_EV_ITEM] <= 0 && ev->hitbox >= 0 && ev->hitbox < SM_HITBOXES &&
                ult_cext(&w->entities[ev->attacker])->hb_attr[ev->hitbox] == ult_hash40("collision_attr_slip") && ev->victim >= 0 && ult_cext(&w->entities[ev->victim])->status == 134)
                continue;
            // the same for a weapon's slip box: Diddy's banana lying on the floor trips with no event (sp_diddy_banana_trip 506; claim ult.diddy.banana-lie)
            if (ev->kind == SM_HEV_HIT && ev->damage == 0.0F && ev->attacker >= 0 && ev->game[ULT_EV_ITEM] > 0 && ev->hitbox >= 0 && ev->hitbox < SM_HITBOXES &&
                w->entities[ev->attacker].kind == SM_KIND_ARTICLE && ult_cart(&w->entities[ev->attacker])->hb_attr[ev->hitbox] == ult_hash40("collision_attr_slip") && ev->victim >= 0 &&
                ult_cext(&w->entities[ev->victim])->status == 134)
                continue;
            // Jigglypuff's Sing (collision_attr_sleep): the song puts the victim to sleep with no hit, no damage and no stop on either side (sp_purin_w42e_sing_pct 379; claim ult.purin.sing-song)
            if (ev->kind == SM_HEV_HIT && ev->damage == 0.0F && ev->attacker >= 0 && ev->game[ULT_EV_ITEM] <= 0 && ev->hitbox >= 0 && ev->hitbox < SM_HITBOXES &&
                ult_cext(&w->entities[ev->attacker])->hb_attr[ev->hitbox] == ult_hash40("collision_attr_sleep"))
                continue;
            // a weapon's contact with a shield leaves no event in the game's log (shield_proj_fox_mario 419, shield_proj_mario_fox; the Link / Yoshi / Ness recordings likewise)
            if (ev->kind == SM_HEV_SHIELD && ev->game[ULT_EV_ITEM] > 0 && ev->damage > 0.0F && ev->game[ULT_EV_NEWFMT] != 4) continue;
            // the sword's two boxes touching one shield in one tick are one event in the game's log (sp_eflame_w50e_shield 356: two hits' damage, 2 x 0.684 of health, one bare event; claim ult.w51f.sword-shield)
            if (ev->kind == SM_HEV_SHIELD && ev->game[ULT_EV_NEWFMT] == 4 && ev->attacker >= 0 && ev->attacker < w->nentities && w->entities[ev->attacker].kind == SM_KIND_ARTICLE && ult_article_shield_logged(&w->entities[ev->attacker])) {
                bool dup = false;
                for (u32 j = 0; j < i; j++)
                    if (l->ev[j].kind == SM_HEV_SHIELD && l->ev[j].attacker == ev->attacker && l->ev[j].victim == ev->victim && l->ev[j].game[ULT_EV_NEWFMT] == 4 && !l->ev[j].mute) dup = true;
                if (dup) continue;
            }   // (F.L.U.D.D.'s water, which deals nothing, has one: sp_mario_fludd_shield 521)
            static const char *const kType[] = { "hit", "shield", "clank", "grab", "reflect", "absorb", "damage",
                                                 "shield_resolve", "shield_push", "rebound", "di" };
            fprintf(o, "%s{\"type\":\"%s\"", n++ ? "," : ",\"events\":[", ev->kind < SM_ARRAY_COUNT(kType) ? kType[ev->kind] : "?");
            // a weapon's event names the fighter it scored for then (HitEvent.owner) and the item (its id is
            // kept in the event: a bullet that hit is gone by the time the trace is written)
            if (ev->game[ULT_EV_ITEM] > 0)
                fprintf(o, ",\"attacker\":%d,\"attacker_item\":%d", port_of(w, ev->owner), ev->game[ULT_EV_ITEM] - 1);
            else if (ev->attacker >= 0 && ev->attacker < (s32)w->nentities && ult_is_tico(w, &w->entities[ev->attacker]))
                fprintf(o, ",\"attacker\":%d,\"attacker_item\":1000", port_of(w, ev->attacker));   // (Rosalina's Luma is the game's item 1000: its hits name her and it)
            else if (ev->attacker >= 0 && !(ev->kind == SM_HEV_HIT && ev->game[ULT_EV_ARMOR])) fprintf(o, ",\"attacker\":%d", port_of(w, ev->attacker));   // (an armoured victim's hit: the probe's bare no-reaction hit, claim ult.armor.event)
            if (ev->victim >= 0) fprintf(o, ",\"victim\":%d", port_of(w, ev->victim));
            switch (ev->kind) {
            case SM_HEV_HIT:
                if (ev->hitbox >= 0 && !ev->game[ULT_EV_ARMOR]) fprintf(o, ",\"hitbox\":%d", ev->hitbox);
                if (ev->other >= 0 && !ev->game[ULT_EV_ARMOR]) fprintf(o, ",\"hurtbox\":%d", ev->other);
                fprintf(o, ",\"damage\":%s", ult_f32s(ev->damage, fb, sizeof fb));
                break;
            case SM_HEV_CLANK:
                if (ev->hitbox >= 0) fprintf(o, ",\"hitbox\":%d,\"victim_hitbox\":%d", ev->hitbox, ev->other);
                break;
            case SM_HEV_SHIELD:
                if (ev->hitbox >= 0) fprintf(o, ",\"hitbox\":%d,\"damage\":%s", ev->hitbox, ult_f32s(ev->damage, fb, sizeof fb));
                break;
            case SM_HEV_DAMAGE:
                if (ev->hitbox >= 0) fprintf(o, ",\"hitbox\":%d,\"angle\":%d", ev->hitbox, ev->angle);
                fprintf(o, ",\"damage\":%s,\"knockback\":%.9g,\"launch_angle\":%.9g,\"launch\":[%.9g,%.9g],\"hitlag\":%d",
                        ult_f32s(ev->damage, fb, sizeof fb), ev->knockback, ev->launch_angle, ev->launch.x, ev->launch.y, ev->hitlag);
                if (ev->attacker >= 0) fprintf(o, ",\"hitlag_attacker\":%d", ev->hitlag_attacker);
                fprintf(o, ",\"hitstun\":%s", ult_f32s(bits_f(ev->game[ULT_EV_HITSTUN]), fb, sizeof fb));
                if (ev->source == SM_HSRC_THROW) fputs(",\"source\":\"throw\"", o);
                break;
            case ULT_HEV_DI:
                fprintf(o, ",\"di\":[%.9g,%.9g],\"launch\":[%.9g,%.9g]", bits_f(ev->game[ULT_EV_DI_X]), bits_f(ev->game[ULT_EV_DI_Y]),
                        ev->launch.x, ev->launch.y);
                break;
            default:
                break;
            }
            fputs("}", o);
        }
    }
    if (n) fputs("]", o);
}

// --- the cross-game boundary (sm_xhit.h; research/crossgame.md §2) ------------------------------------
// Ultimate's side: its hitboxes described as XHits (the damage the victim's percent takes, after staleness
// and the 1v1 multiplier; the knockback's d' with 0.3 of the staleness; rage in kb_mul; the collision attr
// mapped to the shared element), what another game's (or, in the loopback, an Ultimate) hitbox does to an
// Ultimate fighter (on_hurt / on_shield / ult_on_clank on the XHit, resolved by ult_damage.c from it), and
// what comes back to an Ultimate attacker. Fighters only: weapons stay out of the boundary (M7c).

static u32 fbits(f32 f)
{
    u32 u;
    memcpy(&u, &f, 4);
    return u;
}

// collision_attr_* -> the shared element (sm_xhit.h); the hash itself rides in native[2..3]
static u16 attr_element(u64 a)
{
    static const struct { const char *n; u16 el; } kMap[] = {
        { "collision_attr_normal", SM_EL_NORMAL }, { "collision_attr_fire", SM_EL_FIRE },
        { "collision_attr_elec", SM_EL_ELECTRIC }, { "collision_attr_cutup", SM_EL_SLASH },
        { "collision_attr_coin", SM_EL_COIN }, { "collision_attr_ice", SM_EL_ICE },
        { "collision_attr_freezing", SM_EL_ICE }, { "collision_attr_sleep", SM_EL_SLEEP },
        { "collision_attr_bury", SM_EL_BURY }, { "collision_attr_turn", SM_EL_CAPE },
        { "collision_attr_purple", SM_EL_DARK }, { "collision_attr_flower", SM_EL_FLOWER },
    };
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMap); i++)
        if (a == ult_h40(kMap[i].n)) return kMap[i].el;
    return SM_EL_NORMAL;
}

// One hitbox of atk (a fighter's, a weapon's, or a throw's with no slot) described as an XHit (`attr`: its
// collision attr).
void ult_xg_describe(World *w, const Entity *atk, const Hitbox *hb, u64 attr, XHit *x)
{
    Entity *a = (Entity *)atk;
    memset(x, 0, sizeof *x);
    f32 s = ult_stale_mul(w, atk, hb->move, hb->instance);
    f32 dealt = ult_stale_damage(w, atk, hb, false);
    s32 cr = article_credit(w, entity_index(w, atk));
    x->credit = (s8)cr;
    x->group = hb->group;
    x->element = attr_element(attr);
    x->angle = hb->angle;
    x->flags = ((hb->flags & SM_HBF_GROUND) ? XHF_GROUND : 0) | ((hb->flags & SM_HBF_AIR) ? XHF_AIR : 0) |
               ((hb->flags & SM_HBF_CLANK) ? XHF_CLANK : 0) | ((hb->flags & SM_HBF_REBOUND) ? XHF_REBOUND : 0) |
               ((hb->flags & SM_HBF_NO_HITLAG) ? XHF_NO_HITLAG : 0) | ((hb->flags & SM_HBF_FLINCHLESS) ? XHF_FLINCHLESS : 0) |
               ((hb->flags & SM_HBF_DIRECT) ? XHF_DIRECT : 0) | ((hb->flags & SM_HBF_REFLECTABLE) ? XHF_REFLECTABLE : 0) |
               ((hb->flags & SM_HBF_ABSORBABLE) ? XHF_ABSORBABLE : 0);
    // the percent the victim takes: the 1v1 multiplier is the attacker's (crossgame.md §2.9)
    x->damage = dealt * ult_damage_taken_mul(w);
    x->kb_damage = hb->damage * ult_attack_power(w, atk) * (1.0F - (1.0F - s) * 0.3F);
    x->kbg = hb->kbg;
    x->bkb = hb->bkb;
    x->wkb = hb->wkb;
    x->kb_mul = hb->wkb == 0.0F ? ult_rage_mul(w, a) : 1.0F;
    x->hitlag_mul = hb->hitlag_mul;
    x->sdi_mul = hb->sdi_mul;
    x->shield_damage = hb->shield_damage;
    x->trip = hb->trip;
    x->dir = -(f32)atk->posture.facing;   // ATTACK_LR_CHECK_F: launched along the attacker's facing
    if (((hb->game >> 4) & 0xFu) == 4u) x->dir = -x->dir;   // ATTACK_LR_CHECK_B: against it (a back air: ult_damage.c's in->dir, claim ult.hit.lr-check-b)
    x->priority = dealt;
    // the segment it covers (hb_segment): a sphere swept from its last centre, a capsule's two ends
    x->pos = hb->pos;
    x->pos_prev = hb->state == SM_HB_FIRST && hb->shape != SM_SHAPE_CAPSULE ? hb->pos : hb->pos_prev;
    x->radius = hb_radius(w, atk, hb);
    // (a weapon has no hitstop of its own: the fighter it scores for stands in for LONGER)
    Entity *hf = atk->kind == SM_KIND_ARTICLE ? (cr >= 0 && cr < w->nentities ? &w->entities[cr] : NULL) : a;
    x->hitlag = (hb->flags & SM_HBF_NO_HITLAG) || !hf ? 0 : ult_hitstop_frames(w, hf, dealt, hb->hitlag_mul * ult_attr_stop_mul(w, hf, attr));
    if (atk->kind == SM_KIND_ARTICLE) {
        u32 af = article_flags(atk);
        x->flags |= XHF_ARTICLE | ((af & SM_ARTF_REFLECTABLE) ? XHF_REFLECTABLE : 0) | ((af & SM_ARTF_ABSORBABLE) ? XHF_ABSORBABLE : 0) |
                    ((af & SM_ARTF_SHIELDABLE) ? XHF_SHIELDABLE : 0);
    }
    x->native[0] = fbits(s);
    x->native[1] = fbits(hb->damage);
    x->native[2] = (u32)attr;
    x->native[3] = (u32)(attr >> 32);
}

static u32 xg_out(World *w, const Entity *atk, const Entity *t, XHit *out)
{
    bool own = t->game == SM_GAME_ULTIMATE;
    s8 ai = (s8)entity_index(w, atk), ti = (s8)entity_index(w, t);
    const u64 *attrs;
    if (t->kind == SM_KIND_ARTICLE) {
        // a fighter's hitboxes against one of our weapons: only the loopback's clank test asks (the clank
        // block's can_target and hitbox_applies: an Ultimate weapon in play, not scoring for this fighter)
        const UltArticle *ar = ult_cart(t);
        if (!own || atk->kind != SM_KIND_FIGHTER || atk->game != SM_GAME_ULTIMATE || !w->rules.xg_loopback || ar->ended || ar->pending ||
            article_credit(w, ti) == ai)
            return 0;
        attrs = ult_cext(atk)->hb_attr;
    } else if (t->kind != SM_KIND_FIGHTER) {
        return 0;
    } else if (atk->kind == SM_KIND_ARTICLE) {
        // can_target's weapon rules: in play, not on the fighter it scores for
        const UltArticle *ar = ult_cart(atk);
        if (atk->game != SM_GAME_ULTIMATE || ar->ended || ar->pending || ar->notest || article_credit(w, ai) == ti) return 0;
        if (own && !ult_cext(t)->in_play) return 0;
        attrs = ar->hb_attr;
    } else {
        if (atk->kind != SM_KIND_FIGHTER) return 0;
        const UltExt *xa = ult_cext(atk);
        // can_target (a grab pair doesn't hit each other; one across games neither: Ultimate has no pummel) and
        // hitbox_applies' in_play: another game's target answers for its own body (its hooks)
        // The fighter we hold across games meets our catch-only boxes (the pummel, Falcon Dive's cling hit, Monkey Flip's scratch, Space Pirate Rush's drag:
        // hitbox_applies' rule, the core's held_hits taking them as damage only) and, in Wario's Chomp, the bite's ordinary box (BITTEN_WARIO's). Claim ult.xg.special-catch
        if (xa->catch_target == ti && (own || xg_held_by(w, t) != ai)) return 0;
        if (own && (ult_cext(t)->catch_target == ai || !ult_cext(t)->in_play)) return 0;
        attrs = xa->hb_attr;
    }
    const bool held = !own && atk->kind == SM_KIND_FIGHTER && ult_cext(atk)->catch_target == ti;
    const bool bite = held && ult_cext(atk)->xg_catch_vst == 238;
    u32 m = 0;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        const Hitbox *hb = &atk->hit.hb[i];
        if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW || (hb->flags & SM_HBF_GRAB)) continue;
        if (!own && atk->kind == SM_KIND_FIGHTER && !bite && ((hb->flags & ULT_HBF_CATCH_ONLY) != 0) != held) continue;   // (a catch-only box meets the held fighter alone)
        if (held && !bite) {
            // (the held fighter's situation is the hold's: the box's mask is not asked)
        } else if (t->kind == SM_KIND_FIGHTER && !((t->situation == SM_GROUND) ? (hb->flags & SM_HBF_GROUND) : (hb->flags & SM_HBF_AIR))) continue;
        if (!hitbox_may_hit(hb, ti)) continue;
        ult_xg_describe(w, atk, hb, attrs[i], &out[i]);
        // a weapon clanks with no other game's hitbox (sm_xhit.h: articles meet another game's fighters' bodies,
        // reflectors and shields); with ours, through the loopback, as ult_on_clank has it
        if (atk->kind == SM_KIND_ARTICLE && !own) out[i].flags &= ~(u32)(XHF_CLANK | XHF_REBOUND);
        m |= 1u << i;
    }
    return m;
}

// What another game's victim (or an Ultimate one, through the loopback) decided for our hitbox: its
// record (and the probe's contact-list mark), and between two games the hitlag, the move and the push the
// attacker's side takes in resolve_attacker.
static void xg_back_hook(World *w, Entity *atk, const XHit *x, const XHitResult *r)
{
    (void)w;
    if (x->hitbox < 0 || x->target < 0) return;
    const Hitbox *hb = &atk->hit.hb[x->hitbox];
    u8 rec = r->contact == SM_XC_HIT ? SM_REC_HURT : r->contact == SM_XC_SHIELD ? SM_REC_SHIELD : 0;
    if (!rec) return;
    hitbox_record_group(&atk->hit, hb->group, x->target, rec, 0, SM_HIT_RECORDS);
    mark_new(atk, hb->group, x->target);
    if (atk->kind == SM_KIND_ARTICLE) {
        // a weapon's hit or shield contact (on_hurt / on_shield's): its late phase ends it and stales its owner
        UltArticle *ar = ult_art(atk);
        atk->art.outcome |= rec == SM_REC_HURT ? SM_AOUT_HIT : SM_AOUT_SHIELD;
        if (rec == SM_REC_HURT) ar->hit_victim = x->target;
        else ar->shield_victim = x->target;
        return;
    }
    if (!r->cross) return;   // an Ultimate victim: resolve_attacker reads the contact from the log
    UltExt *e = ult_ext(atk);
    if (r->hitlag > e->xg_hitlag) e->xg_hitlag = r->hitlag;
    if (!e->xg_contact) {
        e->xg_contact = r->contact;
        e->xg_move = hb->move;
        if (r->contact == SM_XC_SHIELD) e->xg_push_x = r->push_x;
    }
}

static bool xg_test_shield(World *w, Entity *vic, const XHit *x)
{
    (void)w;
    return hit_test_capsules(x->pos_prev, x->pos, x->radius, vic->hit.shield.pos, shield_end(w, vic), ult_wide_k(w, vic) != 1.0F ? sm_wide_radius(ult_wide_k(w, vic), vic->hit.shield.radius) : vic->hit.shield.radius);
}

static bool xg_test_hurt(World *w, Entity *vic, const XHit *x, u32 hurt)
{
    const Hurtbox *hu = &vic->hit.hurt[hurt];
    return hit_test_capsules(x->pos_prev, x->pos, x->radius, hu->wa, hu->wb, hu->radius * ult_fp(w, vic, "scale"));
}

// (the attacker's hitbox first, as test_clank takes the pair)
static bool xg_test_clank(World *w, const XHit *mine, const XHit *theirs)
{
    (void)w;
    return hit_test_capsules(theirs->pos_prev, theirs->pos, theirs->radius, mine->pos_prev, mine->pos, mine->radius);
}

// A hit (on_hurt) or a shield contact (on_shield) of hitbox x, logged as those log it; another game's
// attacker is told the hitstop Ultimate gives its own attacker and, off a shield, its push back
// (shield_rebound_speed_*, toward the attacker's side).
static void xg_in(World *w, Entity *vic, const XHit *x, u8 kind, u32 hurt)
{
    const Entity *atk = &w->entities[x->attacker];
    bool shield = kind == SM_XC_SHIELD, own = x->game == SM_GAME_ULTIMATE;
    HitEvent *ev = hitlog_add(w, shield ? SM_HEV_SHIELD : SM_HEV_HIT, x->attacker, (s8)entity_index(w, vic));
    if (ev) {
        ev->hitbox = x->hitbox;
        ev->xg = x->self;
        if (atk->kind == SM_KIND_ARTICLE && own) ev->game[ULT_EV_ITEM] = (s32)atk->art.id + 1;   // (on_hurt's, on_shield's)
        if (shield) {
            f32 raw;
            memcpy(&raw, &x->native[1], 4);
            ev->damage = own ? raw : x->damage;   // (on_shield logs the hitbox's damage)
            if (vic->hit.shield.counter) ev->mute = 2;   // (a counter's absorb, as on_shield's: resolve_counter takes it)
        } else {
            ev->other = (s8)hurt;
            ev->damage = x->damage;
            ev->angle = x->angle;
        }
    }
    XHitResult r;
    memset(&r, 0, sizeof r);
    r.contact = shield ? SM_XC_SHIELD : SM_XC_HIT;
    r.record = shield ? SM_REC_SHIELD : SM_REC_HURT;
    r.counted = 1;
    r.dealt = (s32)x->damage;
    if (xg_cross(atk, vic)) {
        f32 d = x->damage;
        f32 mul = x->hitlag_mul * (shield ? ult_shield_hitstop_mul(w, vic) : x->element == SM_EL_ELECTRIC ? ult_attr_stop_mul(w, vic, ult_h40("collision_attr_elec")) : 1.0F);
        r.hitlag = (x->flags & XHF_NO_HITLAG) ? 0 : ult_hitstop_frames(w, vic, d, mul);
        if (shield && vic->hit.shield.counter) {
            // a counter's absorb: the attacker stops for the counter's attack_time (21 for Marth), no push; a counter that stops only the
            // attacker (Slip Counter, Vision, Counter Surge, Double Team, Scintilla) for a plain hit's stop (ult_damage.c's attacker stop)
            const char *n = ult_char(w, vic)->base.name;
            bool slip = ult_vl_has(w, vic, "param_special_lw", "special_lw_counter_speed_x_") || !strcmp(n, "edge") || !strcmp(n, "shulk") || !strcmp(n, "kamui") || !strcmp(n, "lucario") || !strcmp(n, "trail");
            f32 at = ult_counter_param(w, vic, "attack_time");
            if (slip) r.hitlag = (x->flags & XHF_NO_HITLAG) ? 0 : ult_hitstop_frames(w, vic, d, x->hitlag_mul);
            else r.hitlag = at > 1.0F ? (s32)at : 21;
        } else if (shield) {
            f32 v = d * ult_cp(w, vic, "shield_rebound_speed_mul") + ult_cp(w, vic, "shield_rebound_speed_add");
            r.push_x = x->dir * v;
        }
    }
    xg_back(w, x, &r);
}

// One side of a clank (ult_clank_side against the other's priority: Ultimate's margin, THRU going on, ON
// rebounding). The pair's event goes in with the second side (the attacker's, in the loopback: both
// stops, as ult_on_clank logs them), or at once against another game's hitbox (this side's stop only).
static void xg_clank(World *w, Entity *self, const XHit *mine, Entity *other, const XHit *theirs, bool tester)
{
    if (self->kind == SM_KIND_ARTICLE || other->kind == SM_KIND_ARTICLE) {
        // one of our weapons and one of our fighters' hitboxes (the loopback): ult_on_clank on the pair, once,
        // as the victim's Detect found it (the weapon stops; the fighter's attack goes on)
        if (tester) ult_on_clank(w, other, (u32)theirs->hitbox, self, (u32)mine->hitbox);
        return;
    }
    Hitbox hb = self->hit.hb[mine->hitbox];
    s32 stop = 0;
    ult_clank_side(w, self, &hb, mine->priority, theirs->priority, other, &stop);
    bool cross = xg_cross(self, other);
    if (!cross && tester) {
        ult_ext(self)->xg_clank_stop = stop;
        return;
    }
    ult_clank_event(w, self, stop, other, cross ? 0 : ult_ext(other)->xg_clank_stop);
}

// A stop counter holds H - 1 after the hit's tick (ult_hitstop_tick).
static s32 xg_hitlag_left(const World *w, const Entity *e)
{
    (void)w;
    const UltExt *x = ult_cext(e);
    s32 c = x->stop_damage > x->stop_hit ? x->stop_damage : x->stop_hit;
    return c > 0 ? c + 1 : 0;
}

// Another game's article turned by an Ultimate reflector: its reflector hit status (Fox's SpecialLwHit).
static void xg_reflected(World *w, Entity *e, const XHit *h, bool absorbed)
{
    (void)h;
    if (!absorbed) ult_special_reflected(w, e, NULL);
}

// A runtime piece struck (sm_piece.h: a Steve block, any game's): the damage as dealt (its staling and power), as the
// percent a fighter would take before the 1v1 multiplier.
static f32 xg_piece_damage(World *w, const Entity *atk, u32 hb) { return ult_stale_damage(w, atk, &atk->hit.hb[hb], false); }

// --- hit sounds across games (crossgame.md §2.13; cosmetic) ---------------------------------------------------------
// Smash 4's and Ultimate's hit sound attributes (COLLISION_SOUND_ATTR_*: ult_audio.c kHitSe's rows, claim ult.audio.hit-se-table;
// Smash 4's numbering is taken to be the same, claim sm4sh.audio.hit-se) as the shared kinds: the common rows by name, a
// fighter's own rows by what they strike with (a sword, a hammer, a bat, a coin, a kick); the rest count as punches.
static u32 snd_out(u32 attr)
{
    switch (attr) {
    case 0x00: case 0x0A: case 0x0C: case 0x32: return SM_SK_NONE;
    case 0x02: case 0x3C: case 0x5C: case 0x66: case 0x71: case 0x80: case 0x8B: return SM_SK_KICK;
    case 0x03: case 0x0E: case 0x1D: case 0x1E: case 0x34: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
    case 0x4C: case 0x4D: case 0x61: case 0x63: case 0x6C: case 0x87: case 0x88: case 0x89: case 0x8A: return SM_SK_SLASH;
    case 0x04: case 0x1F: case 0x21: case 0x25: case 0x2F: case 0x53: case 0x54: return SM_SK_COIN;
    case 0x05: case 0x14: case 0x15: case 0x19: case 0x1A: case 0x22: case 0x3D: return SM_SK_BAT;
    case 0x06: return SM_SK_FAN;
    case 0x07: case 0x36: return SM_SK_ELECTRIC;
    case 0x08: case 0x20: case 0x24: case 0x2D: case 0x35: return SM_SK_FIRE;
    case 0x09: case 0x2A: return SM_SK_WATER;
    case 0x0B: return SM_SK_BOMB;
    case 0x0F: case 0x13: case 0x18: case 0x4F: case 0x51: case 0x60: case 0x74: return SM_SK_HEAVY;
    case 0x10: case 0x1C: return SM_SK_MAGIC;
    case 0x23: return SM_SK_ICE;
    default: return SM_SK_PUNCH;
    }
}
static u32 snd_in(u32 shared)
{
    switch (shared) {
    case SM_SK_KICK: return 0x02;
    case SM_SK_SLASH: return 0x03;
    case SM_SK_COIN: return 0x04;
    case SM_SK_BAT: return 0x05;
    case SM_SK_FAN: return 0x06;
    case SM_SK_ELECTRIC: return 0x07;
    case SM_SK_FIRE: return 0x08;
    case SM_SK_WATER: return 0x09;
    case SM_SK_BOMB: return 0x0B;
    case SM_SK_MAGIC: return 0x10;
    case SM_SK_HEAVY: return 0x4F;
    case SM_SK_ICE: return 0x23;
    default: return 0x01;   // punch
    }
}

// Its own hitbox's sound (Hitbox.sound: attr | level << 8; a fighter's or a weapon's, read off its entity this tick); a
// throw's hit (hitbox -1) has none here
static const Hitbox *snd_hitbox(const Entity *atk, const XHit *h)
{
    return h->hitbox >= 0 && h->hitbox < SM_HITBOXES ? &atk->hit.hb[h->hitbox] : NULL;
}

static u32 xg_sound_kind(const World *w, const Entity *atk, const XHit *h)
{
    (void)w;
    const Hitbox *hb = snd_hitbox(atk, h);
    return hb ? xsnd(snd_out(hb->sound & 0xFF), (hb->sound >> 8) & 3) : 0;
}

static bool xg_play_hit(World *w, Entity *emitter, const Entity *atk, const XHit *h, bool native, u32 ks)
{
    if (native) {
        const Hitbox *hb = snd_hitbox(atk, h);
        if (!hb || snd_out(hb->sound & 0xFF) == SM_SK_NONE) return false;   // (NONE, GRASS...: play_hit_se plays nothing)
        ult_sound_hit(w, emitter, atk, hb, 0);
        return true;
    }
    Hitbox hb;
    memset(&hb, 0, sizeof hb);
    hb.sound = snd_in(xsnd_kind(ks)) | xsnd_level(ks) << 8;
    ult_sound_hit(w, emitter, NULL, &hb, 0);
    return true;
}

// se_common_offset, as its ReboundStop plays it (claim ult.audio.clank-se)
static void xg_play_clank(World *w, Entity *e, const XHit *mine, const XHit *theirs)
{
    (void)mine, (void)theirs;
    ult_sound_clank(w, e);
}

const XgRules kUltXgRules = {
    .sound_kind = xg_sound_kind,
    .play_hit = xg_play_hit,
    .play_clank = xg_play_clank,
    .piece_damage = xg_piece_damage,
    .clank_later_only = 0,
    .ledge_trump = 1,
    .grab_priority = SM_XG_GRAB_WINS,   // (our code: the grab phase runs first; Ultimate's own rule, hit beats grab, isn't modelled)
    .articles = 1,
    .articles_loopback = 1,   // (its weapons meet its fighters through the core's detection: clank, shield, hurt)
    .capturable = ult_xg_capturable,
    .test_grab = ult_xg_test_grab,
    .capture = ult_xg_capture,
    .held = ult_xg_held,
    .thrown = ult_xg_thrown,
    .hold_anchor = ult_xg_hold_anchor,
    .held_hit = ult_xg_held_hit,
    .release = ult_xg_release,
    .egg = ult_xg_egg,
    .hold_point = ult_xg_hold_point,
    .holding = ult_xg_holding,
    .let_go = ult_xg_let_go,
    .reflected = xg_reflected,
    .out = xg_out,
    .back = xg_back_hook,
    .test_shield = xg_test_shield,
    .test_hurt = xg_test_hurt,
    .test_clank = xg_test_clank,
    .in = xg_in,
    .clank = xg_clank,
    .ledge_held = ult_ledge_held,
    .ledge_release = ult_ledge_release,
    .jostle_box = ult_xg_jostle_box,
    .hitlag_left = xg_hitlag_left,
};

// the log's contacts by a weapon that is gone by the time the trace is written keep their item id in
// HitEvent.game (ult_article.c removes weapons in late)
const HitRules kUltHitRules = {
    .place = ult_hit_place,
    .grab = ult_grab_phase,
    .detect = detect,
    .resolve = { kUltResolve, ULT_RESOLVE_STAGES },
    .late = ult_hit_late,
};

// Peach / Daisy in Toad (SPECIAL_N): its guard is the ShieldModule the game script raises at frame 9 and drops at 35 (claim ult.peach.toad-counter)
bool ult_toad_counter(const World *w, const Entity *e)
{
    const char *n = ult_char(w, e)->base.name;
    return (!strcmp(n, "peach") || !strcmp(n, "daisy")) && (ult_cext(e)->status == UST_SPECIAL_N || ult_cext(e)->status == 0x1E7);   // (0x1E7: the hit status, its stop is read after the change)
}

// A Mii's down special variant (0 .. 2) by its loadout
static s32 mii_lw_variant(const World *w, const Entity *e)
{
    s32 v = sm_loadout_variant(sm_entity_loadout(w, e), 3);
    return v > 2 ? 0 : v;
}

// ref: the counters' hit statuses (FIGHTER_<NAME>_STATUS_KIND_SPECIAL_LW_HIT from the lua constants: Marth 0x1E7, Roy 0x1ED; Lucina's module uses Marth's, Chrom's Roy's; Palutena 0x1E3,
// Ike 0x1EC: the statuses the recordings enter, claim ult.counter.hit-roster). 0 for a fighter without a counter shield modelled.
// Lucario in Double Team's stance (SPECIAL_LW 479; the air one is the same status)
bool ult_lucario_split(const World *w, const Entity *e)
{
    return ult_cext(e)->status == UST_SPECIAL_LW && !strcmp(ult_char(w, e)->base.name, "lucario") && ult_lua_has((World *)w, (Entity *)e, 0x1E9);
}

s32 ult_counter_hit_status(World *w, Entity *e)
{
    const char *n = ult_char(w, e)->base.name;
    if (!strcmp(n, "lucario")) return ult_lucario_split(w, e) ? 0x1E9 : 0;   // (Double Team's SPECIAL_LW_SPLIT: ult.lucario.double-team)
    if (!strcmp(n, "peach") || !strcmp(n, "daisy")) return ult_lua_has(w, e, 0x1E7) ? 0x1E7 : 0;   // (Toad's SPECIAL_N_HIT, 487: claim ult.peach.toad-counter)
    // the Miis' counters (claim ult.mii.counters): the Swordfighter's Blade Counter (down 1) goes to SPECIAL_LW1_HIT (0x1F5), the Brawler's Counter Throw (down 3) to SPECIAL_LW3_CATCH (0x201)
    if (sm_mii_class(n) >= 0) {
        s32 v = mii_lw_variant(w, e), mc = sm_mii_class(n);
        s32 mst = mc == SM_MII_SWORDFIGHTER && v == 0 ? 0x1F5 : mc == SM_MII_BRAWLER && v == 2 ? 0x201 : 0;
        return mst && ult_lua_has(w, e, mst) ? mst : 0;
    }
    if (!strcmp(n, "gekkouga")) {   // Greninja's Substitute (claim ult.gekkouga.substitute): SPECIAL_LW_HIT in the hit's own tick
        bool ok;
        s32 hs = (s32)ult_lua_cval("FIGHTER_GEKKOUGA_STATUS_KIND_SPECIAL_LW_HIT", &ok);
        return ok && ult_lua_has(w, e, hs) ? hs : 0;
    }
    if (!strcmp(n, "trail")) {   // Sora's Counterattack: no hit status of its own; the lua's SPECIAL_LW loop reads the shield-hit work the absorb sets (resolve_counter; claim ult.trail.counter)
        bool ok;
        s32 at = (s32)ult_lua_cval("FIGHTER_TRAIL_STATUS_KIND_SPECIAL_LW_ATTACK", &ok);
        return ok && ult_lua_has(w, e, at) ? at : 0;
    }
    s32 st = !strcmp(n, "shulk") ? 0x1E6 : (!strcmp(n, "marth") || !strcmp(n, "lucina")) ? 0x1E7 : (!strcmp(n, "roy") || !strcmp(n, "chrom")) ? 0x1ED
           : !strcmp(n, "ike") ? 0x1EC : !strcmp(n, "palutena") ? 0x1E3 : !strcmp(n, "littlemac") ? 0x1EE : !strcmp(n, "krool") ? 495
           : !strcmp(n, "edge") || !strcmp(n, "kamui") ? 0x1EE : !strcmp(n, "jack") && ult_jack_guard(w, e) ? 493 : 0;   // (Joker's Tetrakarn, SPECIAL_LW2_COUNTER 493: ult.jack.guard-counter)   // (K. Rool's Belly Armor 495: ult.krool.belly; Sephiroth's Scintilla, SPECIAL_LW_HIT 494: ult.edge.scintilla-counter; Corrin's Counter Surge, 494: ult.kamui.counter)
    return st && ult_lua_has(w, e, st) ? st : 0;
}

// A counter's SPECIAL_LW parameter by the name Marth's group gives it; the fighters sharing the design name them with their own prefix (Ike and Palutena special_lw_radius_size /
// special_lw_offset_*, Little Mac special_lw_shield_*, all special_lw_attack_mul / _power_limit).
f32 ult_counter_param(const World *w, const Entity *e, const char *base)
{
    char nm[96];
    if (ult_toad_counter(w, e)) {   // Toad's hit stop is param_special_n special_n_hit_stop_frame (18); it has no attack of its own (the spores deal the damage)
        if (!strcmp(base, "attack_time")) return ult_vl(w, e, "param_special_n", "special_n_hit_stop_frame");
        return 0.0F;
    }
    if (ult_jack_guard(w, e)) {   // Tetrakarn's numbers: row 1 of param_special_lw (claim ult.jack.guard-counter)
        const char *nm1 = !strcmp(base, "attack_time") ? "counter_stop_frame" : !strcmp(base, "attack_mul") ? "counter_attack_power_mul"
                        : !strcmp(base, "attack_power_limit") ? "counter_attack_power_min" : !strcmp(base, "attack_max") ? "counter_attack_power_max" : NULL;
        return nm1 ? ult_vl_at(w, e, "param_special_lw", 1, nm1) : 0.0F;
    }
    if (sm_mii_class(ult_char(w, e)->base.name) >= 0) {   // a Mii's: lw<variant>_<name> of the loadout's row (lw1_attack_mul, lw3_shield_size ...)
        snprintf(nm, sizeof nm, "lw%d_%s", (int)mii_lw_variant(w, e) + 1, base);
        return ult_vl(w, e, "param_special_lw", nm);
    }
    if (ult_vl_has(w, e, "param_special_lw", base)) return ult_vl(w, e, "param_special_lw", base);
    static const char *const kPre[] = { "special_lw_", "special_lw_shield_" };
    for (u32 i = 0; i < 2; i++) {
        snprintf(nm, sizeof nm, "%s%s", kPre[i], base);
        if (ult_vl_has(w, e, "param_special_lw", nm)) return ult_vl(w, e, "param_special_lw", nm);
    }
    // K. Rool's Belly Armor names its numbers differently (hit stop 25, power mul 1.5, power min 12) and its shield is not in the params: a sphere on the belly, FITTED (claim ult.krool.belly)
    if (ult_vl_has(w, e, "param_special_lw", "special_lw_attack_hit_stop_frame")) {
        if (!strcmp(base, "attack_time")) return ult_vl(w, e, "param_special_lw", "special_lw_attack_hit_stop_frame");
        if (!strcmp(base, "attack_mul")) return ult_vl(w, e, "param_special_lw", "special_lw_attack_power_mul");
        if (!strcmp(base, "attack_power_limit")) return ult_vl(w, e, "param_special_lw", "special_lw_attack_power_min");
        if (!strcmp(base, "shield_size")) return 12.0F;
        if (!strcmp(base, "shield_offset_y")) return 9.0F;
        return 0.0F;
    }
    // (Greninja's Substitute names them bare: radius_size 8, offset_x / _y / _z (0, 6.5, 0) on the top node; claim ult.gekkouga.substitute)
    if (!strcmp(base, "shield_size")) return ult_vl(w, e, "param_special_lw", ult_vl_has(w, e, "param_special_lw", "special_lw_radius_size") || !ult_vl_has(w, e, "param_special_lw", "radius_size") ? "special_lw_radius_size" : "radius_size");
    if (!strncmp(base, "shield_offset_", 14)) {
        snprintf(nm, sizeof nm, "special_lw_offset_%s", base + 14);
        if (!ult_vl_has(w, e, "param_special_lw", nm) && ult_vl_has(w, e, "param_special_lw", "radius_size")) snprintf(nm, sizeof nm, "offset_%s", base + 14);
        return ult_vl(w, e, "param_special_lw", nm);
    }
    return 0.0F;
}

// ref: K. Rool's waist shield (ShieldModule group FIGHTER_KROOL_SHIELD_GROUP_KIND_WAIST, raised by FIGHTER_KROOL_INSTANCE_WORK_ID_FLAG_REQUEST_WAIST_SHIELD_ON;
// main+0xC02E30, the pair filter of K. Rool and another object): a capsule of param_waist shield_size between shield_offset_x / _y / _z and shield_offset_x2 / _y2 / _z2
// on the joint shield_parts_no ("waist"), the belly's bulge in front of him (claim ult.krool.waist-shape). The attacker's box meets it as it meets a hurtbox (the segment
// it swept this tick, its size); the filter only marks the hit, the hurtbox contact does the rest
bool ult_krool_waist_contact(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic)
{
    const UltChar *c = ult_char(w, vic);
    Mat43 m[SM_MAX_BONES];
    const u32 nb = ult_pose_world_raw(w, vic, m);   // (the offsets are along the joint's unit axes; the wide rule's map is applied to the points)
    const s16 b = ult_bone_find(c, ult_hash40("waist"));
    if (b < 0 || (u32)b >= nb) return false;
    const f32 sc = ult_fp(w, vic, "scale");
    const Vec3 w0 = ult_wide_point(w, vic, m, nb, b, hitbox_point(&m[b], v3(ult_vl(w, vic, "param_waist", "shield_offset_x"), ult_vl(w, vic, "param_waist", "shield_offset_y"), ult_vl(w, vic, "param_waist", "shield_offset_z")), sc));
    const Vec3 w1 = ult_wide_point(w, vic, m, nb, b, hitbox_point(&m[b], v3(ult_vl(w, vic, "param_waist", "shield_offset_x2"), ult_vl(w, vic, "param_waist", "shield_offset_y2"), ult_vl(w, vic, "param_waist", "shield_offset_z2")), sc));
    Vec3 a0, a1;
    hb_segment(hb, &a0, &a1);
    return hit_test_capsules(a0, a1, hb_radius(w, atk, hb), w0, w1, ult_vl(w, vic, "param_waist", "shield_size") * sc);
}
