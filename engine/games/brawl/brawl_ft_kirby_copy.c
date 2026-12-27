// brawl_ft_kirby_copy.c — Kirby's copy abilities (the neutral special of a swallowed fighter), the sim's side.
//
// In the game (ft_kirby.rel, m96) the swallow gives the ability when the Drink's frame 7 sends the star away (setCopyAbility, m96:d3e8): LA-Bit 66 and
// LA-Basic 72 (the donor's ftKind), the hat model, the sound. With it Kirby's SpecialN (0x112) hands over at once to the ability's first status
// (m96:1dd84's table), and the statuses 0x133..0x1BF are the donors' own classes (ftMarioStatusUniqProcess*, ...) registered under Kirby's ids, with the
// donor's action scripts from fighter/kirby/FitKirby<Name>.pac child 0 and the subactions of Kirby's own moveset (brawl_kcopy.h). The ability goes when a
// hit lands now and then (m96:d334: a draw over IC 24001), on a taunt (the hat's star flies off, m96:b108 case 268) and on the KO (case 189).
//
// Here Kirby's BrawlUniq hooks hand a copy status to the donor's BrawlUniq under the donor's own status id, with the donor's IC-Basic 4000+k /
// 24000+k read as Kirby's file numbers them (brawl_kcopy_ic via BrawlExt.kb_ic). The donor's code is the one already ported for the donor's own
// moveset; the sim runs the abilities listed `ported` in brawl_kcopy.c. A swallowed fighter whose ability is not run gives nothing (divergence
// brawl.kirby.copy-ability).
#include "brawl_kirby_copy.h"

#include <string.h>

#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_fighter.h"
#include "brawl_fxevent.h"
#include "brawl_sound.h"
#include "brawl_status.h"

enum { KBC_DEAD = 0xBD, KBC_APPEAL = 0x10C, KBC_SOUND_GET = 3118, KBC_SOUND_LOSE = 3119 };
#define KBC_PIKMIN_ANTENNA 0x11C0002u   // ef_KbPikmin (graphic file 0x105 + 23) index 2

const BrawlKcopy *brawl_kirby_copy(const Entity *kirby)
{
    if (kirby->kind != SM_KIND_FIGHTER || kirby->game != SM_GAME_BRAWL) return NULL;
    const BrawlExt *x = brawl_cext(kirby);
    return x->kb_copy ? brawl_kcopy_for_kind(x->kb_copy - 1) : NULL;
}

static bool la_bit_get(const BrawlExt *x, int n) { return (x->la_bit[n / 32] >> (n % 32)) & 1; }
static void la_bit_set(BrawlExt *x, int n, bool v)
{
    if (v) x->la_bit[n / 32] |= 1u << (n % 32);
    else x->la_bit[n / 32] &= ~(1u << (n % 32));
}

bool brawl_kirby_copy_gain(World *w, Entity *kirby, const Entity *victim)
{
    if (brawl_char(w, kirby)->base.kind != 0x05 || victim->kind != SM_KIND_FIGHTER) return false;
    const BrawlKcopy *k = brawl_kcopy_for_kind(brawl_char(w, victim)->base.kind);
    if (!k || !k->ported) return false;
    BrawlExt *x = brawl_ext(kirby);
    x->kb_copy = (u8)(k->kind + 1);
    x->kb_copy_slot = (u8)victim->fighter.port;
    la_bit_set(x, 66, true);
    // R.O.B.'s beam charge (LA-Float 19, ftRobotTransactor::init: IC 4004 + 1; the donor's constants as Kirby's file has them): the copy fires its first beam at once
    // when the probe's does (claim brawl.kirby.copy-rob-charge)
    if (k->kind == 0x23) x->la_float[19] = (f32)brawl_ic_basic_f(w, kirby, brawl_kcopy_ic(k, 4004)) + 1.0F;
    // Bowser's fuels (ftKoopaTransactor::init: both full, IC 4006 / 4008 as Kirby's file has them; claim brawl.kirby.copy-koopa)
    if (k->kind == 0x0B) {
        x->la_float[20] = (f32)brawl_ic_basic_f(w, kirby, brawl_kcopy_ic(k, 4006));
        x->la_float[19] = (f32)brawl_ic_basic_f(w, kirby, brawl_kcopy_ic(k, 4008));
    }
    // ... and Charizard's (ftPokeLizardonTransactor::init: LA-Floats 23 / 22)
    if (k->kind == 0x1D) {
        x->la_float[23] = (f32)brawl_ic_basic_f(w, kirby, brawl_kcopy_ic(k, 4006));
        x->la_float[22] = (f32)brawl_ic_basic_f(w, kirby, brawl_kcopy_ic(k, 4008));
    }
    // The Olimar copy's antenna light: ftPikminTransactor::init's reqFollow of ef_KbPikmin 2 on node 17 of the copy's model (AntennaAttacheN, the antenna's tip; the
    // fx probe's row at the gain's tick of sp_kirby_copy_pikmin). Kirby's skeleton has no antenna: it rides BodyBN (node 410) at the tip's rest offset from it, as
    // the drawn antenna follows its parent at rest (models.c). Claim brawl.kirby.copy-pikmin-antenna
    if (k->kind == 0x19) brawl_gfx_follow(w, kirby, KBC_PIKMIN_ANTENNA, 410, v3(0.0F, 11.833F, -0.647F), 1.0F);
    brawl_sound_play(w, kirby, KBC_SOUND_GET);
    return true;
}

void brawl_kirby_copy_lose(World *w, Entity *kirby, bool star)
{
    BrawlExt *x = brawl_ext(kirby);
    if (!x->kb_copy) return;
    if (x->kb_copy == 0x19 + 1) {   // (the antenna light goes with the ability)
        s32 t[3] = { (s32)KBC_PIKMIN_ANTENNA, 1, 1 };
        brawl_gfx_event(w, kirby, 0x11150000u, NULL, t, 3);
    }
    x->kb_copy = 0;
    x->kb_ic = 0;
    la_bit_set(x, 66, false);
    if (star) {
        // ref: m96:d5c4: LA-Basic 75 = 2 and Article.generate: the star (article 2) flies off (brawl_kirby_start tells it by Kirby's status; claim brawl.kirby.copy-star)
        brawl_art_make(w, kirby, 2, NULL);
        brawl_sound_play(w, kirby, KBC_SOUND_LOSE);
    }
}

void brawl_kirby_copy_status_changed(World *w, Entity *kirby, s32 next)
{
    if (!brawl_ext(kirby)->kb_copy) return;
    if (next == KBC_DEAD) brawl_kirby_copy_lose(w, kirby, false);
    else if (next == KBC_APPEAL) brawl_kirby_copy_lose(w, kirby, true);
}

void brawl_kirby_copy_damaged(World *w, Entity *kirby)
{
    BrawlExt *x = brawl_ext(kirby);
    if (!x->kb_copy || brawl_char(w, kirby)->base.kind != 0x05 || la_bit_get(x, 67)) return;
    s32 n = brawl_ic_basic_i(w, kirby, 24001);
    if (n <= 0 || rng_gameplay(w, entity_index(w, kirby), "kirby_copy_lose", (u32)n) != 0) return;
    // ref: m96:dc08: out of a copy status first (Wait, or Fall in the air), the donor's exit running with the ability still on
    const BrawlKcopy *k = brawl_kirby_copy(kirby);
    if (k && x->status >= k->first && x->status < k->first + k->n)
        brawl_change_status(w, kirby, kirby->situation == SM_AIR ? 0x0E : 0x00);
    brawl_kirby_copy_lose(w, kirby, true);
}

bool brawl_kirby_copy_special_n(World *w, Entity *kirby)
{
    const BrawlKcopy *k = brawl_kirby_copy(kirby);
    if (!k || !k->ported) return false;
    brawl_change_status(w, kirby, k->first);
    // The first status, asked for by SpecialN's initStatus, runs its action's concurrent loops once more on its first frame: the Sonic copy's charge
    // ends at its frame 39 where Sonic's own ends at 40 (the same script but for the numbers, its loop's count of frames one ahead; no other copy's
    // recording changes; claim brawl.kirby.copy-first-loops)
    brawl_psa_step_loops(w, kirby);
    return true;
}

s32 brawl_kirby_joint(const World *w, const Entity *e, const char *name)
{
    const BrawlChar *c = brawl_char(w, e);
    for (u32 j = 0; c->joint_name && j < c->skel.njoints; j++)
        if (!strcmp(c->joint_name[j], name)) return (s32)j;
    return -1;
}

s32 brawl_kirby_mouth_node(const World *w, const Entity *e) { return brawl_kirby_joint(w, e, "MouthN"); }
s32 brawl_kirby_head_item_node(const World *w, const Entity *e) { return brawl_kirby_joint(w, e, "HeadItmN"); }

s32 brawl_kirby_copy_code_kind(const World *w, const Entity *e)
{
    s32 kind = brawl_char(w, e)->base.kind;
    if (kind != 0x05) return kind;
    const BrawlKcopy *k = brawl_kirby_copy(e);
    s32 st = brawl_cext(e)->status;
    return k && k->ported && st >= k->first && st < k->first + k->n ? k->kind : kind;
}

// --- the donor's code under Kirby's ids ---------------------------------------------------------------------------

// The donor's BrawlUniq for Kirby's `*status` when it is a status of the worn ability the sim runs; *status becomes the donor's own id
static const BrawlUniq *donor(const Entity *e, s32 *status, const BrawlKcopy **kout)
{
    const BrawlKcopy *k = brawl_kirby_copy(e);
    if (!k || !k->ported || *status < k->first || *status >= k->first + k->n) return NULL;
    if (k->kind == 0x19) return NULL;   // (the Olimar ability's status has no class of Olimar's behind it: Kirby's own action, his Pikmin is brawl_art_kirby.c's)
    const BrawlUniq *u = brawl_uniq_of_kind(k->kind);
    if (!u) return NULL;
    *status = brawl_kcopy_orig(k, *status);
    if (kout) *kout = k;
    return u;
}

// The donor's constants as Kirby's file numbers them for the length of the call
// The previous status is named in the donor's numbers too when it is one of the block's (Snake's hold statuses ask where they came from), unless the
// donor's code changes status meanwhile
typedef struct { BrawlExt *x; u8 prev; s32 pend, pst, pst_tr; } IcScope;
static IcScope ic_on(Entity *e, const BrawlKcopy *k)
{
    BrawlExt *x = brawl_ext(e);
    IcScope s = { x, x->kb_ic, x->pending_status, x->prev_status, x->prev_status };
    if (x->prev_status >= k->first && x->prev_status < k->first + k->n) s.pst_tr = x->prev_status = brawl_kcopy_orig(k, x->prev_status);
    s.x->kb_ic = (u8)(k->kind + 1);
    return s;
}
// ... and a status the donor's code asked for (a pending change) is Kirby's id for it when it names one of the block's
static void ic_off(IcScope s)
{
    if (s.x->pending_status != s.pend && s.x->pending_status >= BRAWL_FIRST_OWN_STATUS && s.x->kb_ic) {
        const BrawlKcopy *k = brawl_kcopy_for_kind(s.x->kb_ic - 1);
        s32 m = k ? brawl_kcopy_status(k, s.x->pending_status) : -1;
        if (m >= 0) s.x->pending_status = m;
    }
    if (s.x->prev_status == s.pst_tr) s.x->prev_status = s.pst;
    s.x->kb_ic = s.prev;
}

// The donor's per-frame transactor update (Fighter::processUpdate) for the abilities that keep a counter in it: R.O.B.'s beam charge, Bowser's fuels
void brawl_kcopy_update(World *w, Entity *e)
{
    const BrawlKcopy *k = brawl_kirby_copy(e);
    if (!k || !k->ported) return;
    BrawlExt *x = brawl_ext(e);
    if (k->kind == 0x0B || k->kind == 0x1D) {
        if (brawl_cext(e)->status == BST_ENTRY) return;
        IcScope s = ic_on(e, k);
        if (k->kind == 0x0B) brawl_koopa_fuel(w, e, brawl_cext(e)->status == k->first);
        else brawl_lizardon_fuel(w, e, brawl_cext(e)->status == k->first);
        ic_off(s);
        return;
    }
    if (k->kind != 0x23) return;
    if (brawl_cext(e)->status == BST_ENTRY) return;
    f32 cap = (f32)brawl_ic_basic_f(w, e, brawl_kcopy_ic(k, 4006));
    if (x->la_float[19] < cap) x->la_float[19] += 1.0F;
}

bool brawl_kcopy_init(World *w, Entity *e, s32 status)
{
    const BrawlKcopy *k;
    s32 st = status;
    const BrawlUniq *u = donor(e, &st, &k);
    if (!u) return false;
    IcScope s = ic_on(e, k);
    if (u->init) u->init(w, e, st);
    // Kirby's SpecialNFire script (Ness, Lucas) has no Article Event 02 as their own moveset's: the PK Flash is let go as the status begins, the donor's class
    // doing it (m96/m101 notifyEventChangeStatus; claim brawl.kirby.copy-pk-fire)
    if ((k->kind == 0x0A || k->kind == 0x1A) && st == 280) brawl_pk_eject(w, e, 0, -1);
    ic_off(s);
    return true;
}

bool brawl_kcopy_exec(World *w, Entity *e, s32 status)
{
    const BrawlKcopy *k;
    s32 st = status;
    const BrawlUniq *u = donor(e, &st, &k);
    if (!u) return false;
    IcScope s = ic_on(e, k);
    if (u->exec) u->exec(w, e, st);
    ic_off(s);
    return true;
}

bool brawl_kcopy_exit(World *w, Entity *e, s32 status, s32 next)
{
    const BrawlKcopy *k;
    s32 st = status;
    const BrawlUniq *u = donor(e, &st, &k);
    if (!u || !u->exit) return false;
    // the next status is named in the donor's numbers where it is one of the block's
    s32 nx = next;
    if (next >= k->first && next < k->first + k->n) nx = brawl_kcopy_orig(k, next);
    IcScope s = ic_on(e, k);
    bool r = u->exit(w, e, st, nx);
    ic_off(s);
    return r;
}

bool brawl_kcopy_fixpos(World *w, Entity *e, s32 status)
{
    const BrawlKcopy *k;
    s32 st = status;
    const BrawlUniq *u = donor(e, &st, &k);
    if (!u || !u->fixpos) return false;
    IcScope s = ic_on(e, k);
    bool r = u->fixpos(w, e, st);
    ic_off(s);
    return r;
}

bool brawl_kcopy_fixpos_pre(World *w, Entity *e, s32 status)
{
    const BrawlKcopy *k;
    s32 st = status;
    const BrawlUniq *u = donor(e, &st, &k);
    if (!u || !u->fixpos_pre) return false;
    IcScope s = ic_on(e, k);
    bool r = u->fixpos_pre(w, e, st);
    ic_off(s);
    return r;
}

bool brawl_kcopy_exec_stop(World *w, Entity *e, s32 status)
{
    const BrawlKcopy *k;
    s32 st = status;
    const BrawlUniq *u = donor(e, &st, &k);
    if (!u || !u->exec_stop) return false;
    IcScope s = ic_on(e, k);
    bool r = u->exec_stop(w, e, st);
    ic_off(s);
    return r;
}

void brawl_kcopy_attack(World *w, Entity *e, s32 status)
{
    const BrawlKcopy *k;
    s32 st = status;
    const BrawlUniq *u = donor(e, &st, &k);
    if (!u || !u->attack) return;
    IcScope s = ic_on(e, k);
    u->attack(w, e, st);
    ic_off(s);
}

bool brawl_kcopy_kinetic(World *w, Entity *e, s32 type, const f32 sum[2], s32 prev)
{
    s32 st = brawl_cext(e)->status;
    const BrawlKcopy *k;
    const BrawlUniq *u = donor(e, &st, &k);
    if (!u || !u->kinetic) return false;
    IcScope s = ic_on(e, k);
    bool r = u->kinetic(w, e, type, sum, prev);
    ic_off(s);
    return r;
}

void brawl_kcopy_energy(World *w, Entity *e, int id, int post)
{
    s32 st = brawl_cext(e)->status;
    const BrawlKcopy *k;
    const BrawlUniq *u = donor(e, &st, &k);
    if (!u || !u->energy) return;
    IcScope s = ic_on(e, k);
    u->energy(w, e, id, post);
    ic_off(s);
}

bool brawl_kcopy_hold(World *w, Entity *e, s32 status, f32 damage)
{
    const BrawlKcopy *k;
    s32 st = status;
    const BrawlUniq *u = donor(e, &st, &k);
    if (!u || !u->hold) return false;
    IcScope s = ic_on(e, k);
    bool r = u->hold(w, e, st, damage);
    ic_off(s);
    return r;
}

void brawl_kcopy_lr_changed(World *w, Entity *e, s32 status)
{
    const BrawlKcopy *k;
    s32 st = status;
    const BrawlUniq *u = donor(e, &st, &k);
    if (!u || !u->lr_changed) return;
    IcScope s = ic_on(e, k);
    u->lr_changed(w, e, st);
    ic_off(s);
}

void brawl_kcopy_late(World *w, Entity *e, s32 status)
{
    const BrawlKcopy *k;
    s32 st = status;
    const BrawlUniq *u = donor(e, &st, &k);
    if (!u || !u->late) return;
    IcScope s = ic_on(e, k);
    u->late(w, e, st);
    ic_off(s);
}

// Toad's counter (Peach's notifyEventCollisionShield): a contact on the copy's counter part, her hook under her numbers (the hit, 0x11D, is Kirby's 0x157)
void brawl_kcopy_countered(World *w, Entity *e, Entity *atk, f32 damage)
{
    const BrawlKcopy *k;
    s32 st = brawl_cext(e)->status;
    const BrawlUniq *u = donor(e, &st, &k);
    if (!u || !u->countered) return;
    IcScope s = ic_on(e, k);
    u->countered(w, e, atk, damage);
    ic_off(s);
}

bool brawl_kcopy_counter_sphere(World *w, const Entity *e, Vec3 *c, f32 *r)
{
    const BrawlKcopy *k;
    s32 st = brawl_cext(e)->status;
    const BrawlUniq *u = donor(e, &st, &k);
    return u && u->counter_sphere && u->counter_sphere(w, e, c, r);
}

// Hooks the donor's code answers from its current status (Wario's Chomp catch and the bite's link events: the donor reads it through
// brawl_kirby_copy_own_status); a status it names comes back as Kirby's
s32 brawl_kcopy_catch_status(World *w, Entity *g, s32 action)
{
    const BrawlKcopy *k;
    s32 st = brawl_cext(g)->status;
    const BrawlUniq *u = donor(g, &st, &k);
    if (!u || !u->catch_status) return -1;
    IcScope s = ic_on(g, k);
    s32 r = u->catch_status(w, g, action);
    ic_off(s);
    if (r >= BRAWL_FIRST_OWN_STATUS) {
        s32 m = brawl_kcopy_status(k, r);
        r = m >= 0 ? m : -1;
    }
    return r;
}

bool brawl_kcopy_link_event(World *w, Entity *g, Entity *v, s32 event)
{
    const BrawlKcopy *k;
    s32 st = brawl_cext(g)->status;
    const BrawlUniq *u = donor(g, &st, &k);
    if (!u || !u->link_event) return false;
    IcScope s = ic_on(g, k);
    bool r = u->link_event(w, g, v, event);
    ic_off(s);
    return r;
}

// King Dedede's Inhale: the swallowed fighter's link events and the catch's size test
void brawl_kcopy_inhale_event(World *w, Entity *e, Entity *from, s32 event, f32 a, f32 b)
{
    const BrawlKcopy *k;
    s32 st = brawl_cext(e)->status;
    const BrawlUniq *u = donor(e, &st, &k);
    if (!u || !u->inhale_event) return;
    IcScope s = ic_on(e, k);
    u->inhale_event(w, e, from, event, a, b);
    ic_off(s);
}

bool brawl_kcopy_can_catch(World *w, const Entity *e, const Entity *v)
{
    const BrawlKcopy *k;
    s32 st = brawl_cext(e)->status;
    const BrawlUniq *u = donor(e, &st, &k);
    return !u || !u->can_catch || u->can_catch(w, e, v);
}

s32 brawl_kirby_copy_own_status(const Entity *e)
{
    s32 st = brawl_cext(e)->status;
    const BrawlKcopy *k = e->kind == SM_KIND_FIGHTER ? brawl_kirby_copy(e) : NULL;
    if (!k || !k->ported || !brawl_cext(e)->kb_ic || st < k->first || st >= k->first + k->n) return st;
    return brawl_kcopy_orig(k, st);
}

bool brawl_kcopy_init_common(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    const BrawlKcopy *k;
    s32 prev = x->prev_status;
    const BrawlUniq *u = donor(e, &prev, &k);
    if (!u || !u->init_common || status >= BRAWL_FIRST_OWN_STATUS) return false;
    s32 was = x->prev_status;
    x->prev_status = prev;
    IcScope s = ic_on(e, k);
    bool r = u->init_common(w, e, status);
    ic_off(s);
    x->prev_status = was;
    return r;
}

bool brawl_kcopy_no_attacker_stop(s32 status)
{
    const BrawlKcopy *k = brawl_kcopy_for_status(status);
    if (!k || !k->ported) return false;
    const BrawlUniq *u = brawl_uniq_of_kind(k->kind);
    return u && u->no_attacker_stop && u->no_attacker_stop(brawl_kcopy_orig(k, status));
}

u32 brawl_kirby_copy_art_index(const World *w, const Entity *kirby, u32 index)
{
    const BrawlKcopy *k = brawl_kirby_copy(kirby);
    const BrawlChar *c = brawl_char(w, kirby);
    if (!k || !k->ported) return index;
    s32 slot = brawl_kcopy_art_slot(k, index);
    s32 want = index == 13 ? k->art[0] : index == 14 ? k->art[1] : k->art[2];
    if (slot < 0 || want < 0 || (u32)slot >= c->narticles || c->art[slot].wn_kind < 0) return index;
    return (u32)slot;
}

