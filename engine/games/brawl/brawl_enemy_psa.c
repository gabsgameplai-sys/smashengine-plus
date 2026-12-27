// brawl_enemy_psa.c — a Subspace enemy run from its own scripts (research/brawl/subspace.md §10): its statuses, its AI, its motions and their main / effect /
// sound threads, on the core script VM like the fighters' and the articles' (brawl_script.c translates them; brawl_article.c hands the enemy's ops here).
//
// The machine, as sora_enemy.rel runs it (lifted with tools/brawl_relimg.py + tools/brawl_lift.py, not traced; claims brawl.enemy.*):
//   - a status (data root word 21's script runs once at the change, word 19's is its per-frame loop, word 20's runs when it ends); the status's scripts pick the
//     motion (04 09), enable AI records (6A 00 / 01 / 02) and add transition terms (02 02 group, status, requirement);
//   - each update the status module runs the AI's arbitration (emStatusModuleImpl m41:2b1b0 -> m41:29008) over the enabled records whose priority lies in its
//     window ([-50, 250]; [-250, -150] once the reaction ended or the enemy is dying, RA-Bit 0 / LA-Bit 4): a weighted pick of a preferred target slot (the
//     parameter block's words 2..9), each record's check script per slot (RA-Basic 0 the slot; it fires by setting RA-Bit 4), the lowest priority among the
//     fired, its exec script, and its status if it names one; then the transition terms (soStatusModuleImpl::checkTransition);
//   - the motion's threads (header tables 10 / 12 main, 13 effects, 16 sounds) on the motion's clock: the hitboxes (06 19), the sounds (0A xx) and effects (11 xx)
//     come from them;
//   - the requirements are the base module's (motion end, ground, compare, bits) and the enemy's (emGeneralTermDisideModuleImpl m41:13878: the target slot's
//     distance zone by the parameter block's words 14..16, its quadrant by word 17, its side; isFoundTarget).
// What is not run: the kinetic module's energies (66 xx: the motions that move the character carry it by their TransN; gravity and the fall limit stay inferred),
// the area / search shapes (06 10 / 06 24, isFoundTarget is "the slot has a fighter"), territories, the link and trigger messages.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_arc.h"
#include "brawl_article_int.h"
#include "sm_be.h"
#include "brawl_enemy.h"
#include "brawl_fxevent.h"
#include "brawl_ground.h"
#include "brawl_math.h"
#include "brawl_moveset.h"
#include "brawl_script.h"
#include "brawl_sound.h"
#include "sm_assets.h"
#include "sm_devenv.h"

// --- the loader ----------------------------------------------------------------------------------------------------------------------------------------------

typedef struct EnLoad {
    DataArena arena;
    BrawlMoveset ms, cm;          // the enemy's archive, EnmCommon's
    MatchAssets *ma;
    u32 n;                        // translated so far (address -> id, a short list: the AI records share scripts)
    DataAddr at[1024];
    ScriptId id[1024];
} EnLoad;

static bool en_archive(EnLoad *L, const BrawlArc *ac, int idx, BrawlMoveset *ms)
{
    int i = brawl_arc_find(ac, 1, idx);
    u32 sz = 0, fn = 0;
    u8 *own = NULL, *own2 = NULL;
    const u8 *cb = i >= 0 ? brawl_arc_child_bytes(ac, (u32)i, &sz, &own) : NULL;
    BrawlArc ca = { 0 };
    bool ok = false;
    if (cb && brawl_arc_parse(cb, sz, &ca)) {
        int i0 = brawl_arc_find(&ca, 1, 0);
        const u8 *f = i0 >= 0 ? brawl_arc_child_bytes(&ca, (u32)i0, &fn, &own2) : NULL;
        ok = f && brawl_moveset_load(&L->arena, f, fn, ms);
        brawl_arc_free(&ca);
    }
    free(own), free(own2);
    return ok;
}

static u32 en_word(const EnLoad *L, const BrawlMoveset *m, DataAddr at) { return brawl_moveset_contains(m, at, 4) ? be_u32(data_ptr(&L->arena, at)) : 0; }

// The script a pointer word names: an external reference (resolved by name among EnmCommon's sections), a pointer into the archive, or none (0, -1).
static ScriptId en_script(EnLoad *L, DataAddr word_at, const char *name)
{
    DataAddr at = 0;
    const BrawlMoveset *home = &L->ms;
    const char *ext = brawl_moveset_external_at(&L->ms, word_at);
    if (ext) {
        at = brawl_moveset_section(&L->cm, ext);
        home = &L->cm;
    } else {
        at = en_word(L, &L->ms, word_at);
        if (!brawl_moveset_contains(&L->ms, at, 8)) at = 0;
    }
    if (!at) return 0;
    for (u32 i = 0; i < L->n; i++)
        if (L->at[i] == at) return L->id[i];
    BrawlScriptCtx ctx = { &L->arena, home, &L->cm, NULL, name, 0 };
    BrawlScriptDiag dg = { 0 };
    const Script *sc = brawl_script_translate(&ctx, at, name, &dg);
    if (!sc) return 0;
    ScriptId id = match_assets_add_script(L->ma, sc);
    if (L->n < SM_ARRAY_COUNT(L->at)) L->at[L->n] = at, L->id[L->n] = id, L->n++;
    return id;
}

bool brawl_enemy_load_scripts(const BrawlFs *fs, s32 kind, MatchAssets *ma, BrawlEnemyData *d)
{
    kind = brawl_enemy_base_kind(kind);   // (a placement variant runs its kind's scripts)
    BrawlEnemyHome home;
    if (!brawl_enemy_home_open(fs, kind, &home)) return false;
    EnLoad *L = calloc(1, sizeof *L);
    if (!L) {
        brawl_enemy_home_close(&home);
        return false;
    }
    L->ma = ma;
    data_arena_init(&L->arena, 1u << 20);
    bool ok = en_archive(L, home.home, 2 * kind, &L->ms) && en_archive(L, &home.common, 300, &L->cm);
    DataAddr root = ok ? brawl_moveset_section(&L->ms, "data") : 0;
    if (root) {
        // the subactions' threads: header tables 10 (main), 12 (second main), 13 (effects), 16 (sounds), 15 (a second effect thread), one entry per subaction
        static const u8 kTab[5] = { 10, 12, 13, 16, 15 };
        for (u32 t = 0; t < 5; t++) {
            DataAddr tab = en_word(L, &L->ms, root + 4u * kTab[t]);
            for (u32 i = 0; tab && i < d->nsub; i++) {
                ScriptId s = en_script(L, tab + 4 * i, "enemy subaction");
                BrawlEnemySub *sb = &d->sub[i];
                if (t == 0) sb->main = s;
                else if (t == 1) sb->aux = s;
                else if (t == 2) sb->gfx = s;
                else if (t == 3) sb->sfx = s;
                else sb->fx2 = s;
            }
        }
        // the statuses: one per entry of the tables (93 for the Primid, one a subaction slot; the other kinds number their own, more than their subactions: the Paratroopa's run
        // to 40). A table is a run of script pointers (or none): it ends at the first word that is neither (claim brawl.enemy.status-count)
        d->nstatus = d->nsub < BEN_MAX_STATUS ? d->nsub : BEN_MAX_STATUS;
        {
            DataAddr t21 = en_word(L, &L->ms, root + 4u * 21);
            u32 n = 0;
            while (t21 && n < BEN_MAX_STATUS) {
                u32 wv = en_word(L, &L->ms, t21 + 4 * n);
                if (wv && !brawl_moveset_contains(&L->ms, wv, 8) && !brawl_moveset_external_at(&L->ms, t21 + 4 * n)) break;
                n++;
            }
            if (n > d->nstatus) d->nstatus = n;
        }
        static const u8 kSt[3] = { 21, 19, 20 };
        for (u32 t = 0; t < 3; t++) {
            DataAddr tab = en_word(L, &L->ms, root + 4u * kSt[t]);
            for (u32 i = 0; tab && i < d->nstatus; i++) {
                ScriptId s = en_script(L, tab + 4 * i, "enemy status");
                if (t == 0) d->st_init[i] = s;
                else if (t == 1) d->st_proc[i] = s;
                else d->st_exit[i] = s;
            }
        }
        // the AI records: {s32 priority, u32 slot mask, check, exec, s32 status, u8 enabled, u8 lock} (m41:2a6dc / 2a70c / 2a500 / 2a630 / 2a6e8 / 2a4c0 / 2a718)
        DataAddr ait = en_word(L, &L->ms, root + 4u * 22);
        d->st_dgnd = d->st_dair = d->st_death = d->st_area = d->st_bullet = -1;
        for (u32 i = 0; ait && i < BEN_MAX_AI; i++) {
            DataAddr r = en_word(L, &L->ms, ait + 4 * i);
            if (!r || !brawl_moveset_contains(&L->ms, r, 0x18)) break;
            BrawlEnemyAI *ai = &d->ai[i];
            ai->prio = (s32)en_word(L, &L->ms, r);
            ai->slots = en_word(L, &L->ms, r + 4);
            ai->check = en_script(L, r + 8, "enemy AI check");
            ai->exec = en_script(L, r + 12, "enemy AI exec");
            ai->status = (s16)(s32)en_word(L, &L->ms, r + 16);
            const char *cn = brawl_moveset_external_at(&L->ms, r + 8);
            if (cn && ai->status >= 0) {
                if (!strcmp(cn, "statusAnimCmd_CommonAICheckDamageGround")) d->st_dgnd = ai->status;
                else if (!strcmp(cn, "statusAnimCmd_CommonAICheckDamageAir")) d->st_dair = ai->status;
                else if (!strcmp(cn, "statusAnimCmd_CommonAICheckDeath")) d->st_death = ai->status;
                else if (!strcmp(cn, "statusAnimCmd_CommonAICheckAreaOut")) d->st_area = ai->status;
                else if (!strcmp(cn, "statusAnimCmd_CommonAICheckDamageBullet")) d->st_bullet = ai->status;
            }
            const u8 *b = data_ptr(&L->arena, r + 20);
            ai->on0 = b[0], ai->lock = b[1];
            d->nai = i + 1;
        }
        // the weighted switch tables: entries of {s32 base, f32 scale per D, script}, up to the next table
        // (the tables' places: the class's accessor, claim brawl.enemy.accessors; a table runs to the next one's offset)
        DataAddr swb = en_word(L, &L->ms, root + 4u * 8);
        const BrawlEnemyAcc *ac = brawl_enemy_acc(kind);
        u32 poff[BEN_SW_TABLES];
        for (u32 k = 0; k < BEN_SW_TABLES; k++) poff[k] = 0xFFFFFFFFu;
        for (u32 k = 0; ac && k < ac->np; k++)
            if (ac->p[k][0] < BEN_SW_TABLES) poff[ac->p[k][0]] = ac->p[k][1];
        for (u32 k = 1; swb && ac && k < BEN_SW_TABLES; k++) {   // (table 0 is the kinetic records)
            if (poff[k] == 0xFFFFFFFFu) continue;
            for (u32 j = 0; j < 4 && brawl_moveset_contains(&L->ms, swb + poff[k] + 4 * j, 4); j++) {   // (the table read as a range record: 65 06..09)
                u32 r = en_word(L, &L->ms, swb + poff[k] + 4 * j);
                memcpy(&d->rng[k][j], &r, 4);
            }
            u32 lim = 0x10000;
            for (u32 j = 0; j < BEN_SW_TABLES; j++)
                if (poff[j] != 0xFFFFFFFFu && poff[j] > poff[k] && poff[j] < lim) lim = poff[j];
            u32 cnt = (lim - poff[k]) / 12;
            for (u32 i = 0; i < cnt && i < BEN_SW_MAX; i++) {
                DataAddr e = swb + poff[k] + 12 * i;
                if (!brawl_moveset_contains(&L->ms, e, 12)) break;
                u32 sc = en_word(L, &L->ms, e + 4);
                d->sw[k].base[i] = (s32)en_word(L, &L->ms, e);
                memcpy(&d->sw[k].scale[i], &sc, 4);
                d->sw[k].script[i] = en_script(L, e + 8, "enemy switch weight");
            }
        }
    }
    // Tabuu (research/brawl/tabuu.md §8-10): the entries of his attack tables that pick an attack the runner does not have get no weight, so the draw takes the others in
    // their own proportions: 44048 / 44049 entry 1 (the chain, status 36: a catch, which the enemies do not have; divergence brawl.tabuu.catch). SparkBit (24), the
    // Boomerang (30) and the MachineGun (31) run (the recording's places and damage, R9-TABUU-A); CometAttack (38, 44051 / 44052 entry 2) since R11 (its markers' place
    // and burst, claim brawl.tabuu.comet). Each table keeps at least one entry
    if (kind == BEN_KIND_TABUU) {
        static const u8 kCut[][2] = { { 48, 1 }, { 49, 1 } };
        for (u32 i = 0; i < SM_ARRAY_COUNT(kCut); i++) d->sw[kCut[i][0]].base[kCut[i][1]] = -1, d->sw[kCut[i][0]].scale[kCut[i][1]] = 0.0F;
    }
    // the weapons' scripts (descriptors IC 44028..44031): the activation script (word 6) and the anim-cmd pack's entries 0..2 (word 28 -> {list, n}; each entry {script, 4}).
    // ref: m41:3091c (317a0 on the activation script), m41:318ac (executeAnimCmd(i) reads the pack list's entry i)
    {
        DataAddr swb = root ? en_word(L, &L->ms, root + 4u * 8) : 0;
        const BrawlEnemyAcc *wac = brawl_enemy_acc(kind);
        for (u32 k = 0; swb && wac && k < BEN_WPNS; k++) {
            BrawlEnemyWpn *wp = &d->wpn[k];
            if (!wp->valid) continue;
            u32 woff = 0xFFFFFFFFu;
            for (u32 j = 0; j < wac->np; j++)
                if (wac->p[j][0] == d->wpn_tab[k]) woff = wac->p[j][1];
            if (woff == 0xFFFFFFFFu) continue;
            DataAddr dd = swb + woff;
            if (!brawl_moveset_contains(&L->ms, dd, 4 * 31)) continue;
            wp->act = en_script(L, dd + 4 * 6, "enemy weapon activation");
            DataAddr ps = en_word(L, &L->ms, dd + 4 * 28);
            DataAddr list = ps && brawl_moveset_contains(&L->ms, ps, 8) ? en_word(L, &L->ms, ps) : 0;
            u32 cnt = ps ? en_word(L, &L->ms, ps + 4) : 0;
            for (u32 i = 0; list && i < SM_ARRAY_COUNT(wp->pack) && i < cnt; i++)
                if (brawl_moveset_contains(&L->ms, list + 8 * i, 8)) wp->pack[i] = en_script(L, list + 8 * i, "enemy weapon pack");
            // Tabuu's bullets' bursts: word 29's block (IC-Basic 44067) {frames, the split clone's burst script, comet life, frames, the comet's burst script}
            // ref: m41:672a8 BodySplitBulletExplosion ([block + 4]), m41:673e4 CometBulletExplosion ([block + 0x10]); brawl_enemy.c reads their hitboxes
            u32 xid = en_word(L, &L->ms, dd + 4 * 29), xoff = 0xFFFFFFFFu;
            for (u32 j = 0; kind == BEN_KIND_TABUU && j < wac->np; j++)
                if (xid >= 44000 && wac->p[j][0] == xid - 44000) xoff = wac->p[j][1];
            if (xoff != 0xFFFFFFFFu && brawl_moveset_contains(&L->ms, swb + xoff, 20)) {
                wp->xsc[0] = en_script(L, swb + xoff + 4, "tabuu split burst");
                wp->xsc[1] = en_script(L, swb + xoff + 16, "tabuu comet burst");
            }
        }
    }
    bool done = root != 0;
    brawl_moveset_free(&L->ms), brawl_moveset_free(&L->cm);
    data_arena_free(&L->arena);
    free(L);
    brawl_enemy_home_close(&home);
    return done;
}

// --- the machine ---------------------------------------------------------------------------------------------------------------------------------------------

// Threads (Entity.scripts): the motion's main, aux, effect and sound threads, the status's change / loop scripts, and one for scripts run to completion at once
// (the AI's checks and execs, the switch tables' weight scripts, a status's exit).
enum { ET_MAIN = 0, ET_INIT = 1, ET_PROC = 2, ET_AUX = 3, ET_NOW = 4, ET_LOOP = 5, ET_GFX = 6, ET_SFX = 7 };
// (the subaction's table 15 runs on ET_NOW between the scripts run at once there: en_run_now keeps and puts back that thread; the entity has 8 threads)
#define ET_FX2 ET_NOW

static BrawlEnemy *en_of(Entity *a) { return &brawl_art(a)->en; }

// The kinds that hold their height without a gravity energy (their scripts' 66 0B on energy 4 does not switch one on: m41:17614 exchanges the record of an energy that is
// on only; the walkers' Fall statuses take it all the same, inferred): the Paratroopa, the Pacci, the Killer, the Floow, the Spaak, the Auroros

static bool en_flier(const BrawlEnemyData *d) { return d->kind == BEN_KIND_TABUU || d->kind == 25 || d->kind == 2 || d->kind == 13 || d->kind == 21 || d->kind == 15 || d->kind == 4 || d->kind == 38 || d->kind == 6; }

// A travel record (direction word 35789) set on energy s: the energy takes the enemy's travel as it is -- the plain pushing energies (on, not held, not on a path, a direction
// in degrees: energy s's own included, the walk a 66 0B 3 carries), and the fall so far (vy) unless it is launched -- in the facing's frame; the others stop (off). `speed` >= 0 is the
// record's own speed (the direction is still the travel's; no record of the archives names one). Nothing moving: direction 0 (along the facing), speed 0. Claim
// brawl.enemy.travel-gravity
static void travel_take(BrawlEnemy *e, u32 s, f32 speed)
{
    f32 vx = 0.0F, vy = 0.0F;
    for (u32 q = 3; q < 8; q++) {
        if (!((e->en_on >> q) & 1) || ((e->en_hold >> q) & 1) || ((e->en_path >> q) & 1) || e->en_type[q] > 1) continue;
        f32 ang = e->en_ang[q];
        if (!(ang >= 0.0F && ang < 360.0F) || (q == s && speed >= 0.0F)) continue;
        f32 sp = e->en_sp[q];   // (as the update will run it: held to its floor and ceiling -- the Primid's jump push, record 24, is 3 by its floor from the start)
        if (sp < e->en_lo[q]) sp = e->en_lo[q];
        if (sp > e->en_hi[q]) sp = e->en_hi[q];
        f32 sn, cs;
        brawl_sincos_rad(ang * 0.017453292F, &sn, &cs);
        vx += cs * sp, vy += sn * sp;
        if (q != s) e->en_on &= (u8)~(1u << q), e->en_sp[q] = 0.0F;
    }
    if (e->state != BEN_DAMAGE && e->state != BEN_FLY) vy += e->vy, e->vy = 0.0F;
    f32 n = sm_sqrtf(vx * vx + vy * vy);
    f32 ang = 0.0F;
    if (n > 1e-6F) {
        ang = brawl_atan2_rad(vy, vx) * 57.29578F;
        if (ang < 0.0F) ang += 360.0F;
        if (ang >= 360.0F) ang -= 360.0F;
    }
    e->en_ang[s] = ang;
    e->en_sp[s] = speed >= 0.0F ? speed : n;
}

static u32 en_rnd(BrawlEnemy *e)
{
    e->rng = e->rng * 1103515245u + 12345u;
    return (e->rng >> 16) & 0x7FFF;
}
static u32 en_randi(BrawlEnemy *e, u32 n) { return n ? en_rnd(e) % n : 0; }
static f32 en_randf(BrawlEnemy *e) { return (f32)en_rnd(e) * (1.0F / 32768.0F); }

// The coarse name of a status (BEN_*), for tests and tools.
static u8 coarse(const BrawlEnemyData *d, s32 st)
{
    if (!(d->kind == 23 || d->kind == 28 || (d->kind >= 31 && d->kind <= 35))) {   // (the other kinds: the statuses their AI records name)
        if (st == d->st_death || st == d->st_area) return BEN_DEAD;
        if (st == d->st_dgnd) return BEN_DAMAGE;
        if (st == d->st_dair || st == d->st_bullet) return BEN_FLY;   // (the bullet: a launch, it falls by the launch's gravity)
        return BEN_WAIT;
    }
    switch (st) {
    case 7: case 14: case 78: case 79: case 92: return BEN_WAIT;
    case 8: case 15: case 16: return BEN_WALK;
    case 9: case 57: case 58: return BEN_TURN;
    case 2: return BEN_DAMAGE;
    case 0: case 3: return BEN_FLY;
    case 10: case 11: case 12: case 13: return BEN_DOWN;
    case 5: case 6: return BEN_DEAD;
    default: return st >= 28 && st <= 56 ? BEN_PUNCH : BEN_WAIT;
    }
}

// The script now on thread `t` started (from its first word), or cleared when id is 0.
static void en_start(Entity *a, s32 t, ScriptId id, f32 rate)
{
    memset(&a->scripts[t], 0, sizeof a->scripts[t]);
    if (id) script_start(&a->scripts[t], id, rate, 0.0F, false);
}

// A script run to its end (or first wait) at once on the spare thread, as soAnimCmdModuleImpl::resetInterpreter + interpretCmd do for the AI's scripts.
static void en_run_now(World *w, Entity *a, ScriptId id)
{
    if (!id) return;
    ScriptThread save = a->scripts[ET_NOW];
    BrawlEnemy *e = en_of(a);
    s32 sv = e->sw_val[ET_NOW];
    u8 sd = e->sw_done[ET_NOW];
    en_start(a, ET_NOW, id, 1.0F);
    script_step(w, a, &a->scripts[ET_NOW], 1.0F, 0.0F);
    a->scripts[ET_NOW] = save;
    e->sw_val[ET_NOW] = sv, e->sw_done[ET_NOW] = sd;
}

void brawl_enemy_change_motion(World *w, Entity *a, s32 sub)
{
    const BrawlEnemyData *d = brawl_enemy_edata(w, a);
    BrawlEnemy *e = en_of(a);
    if (!d || sub < 0 || (u32)sub >= d->nsub) return;
    // its looping sounds of another status end (the presentation's safety net, as a fighter's motion change emits it; divergence
    // brawl.sound.loop-status-net); the status sounds (0A 02) end with the status (brawl_enemy_change_status)
    if (e->sub >= 0) brawl_sound_motion_stop(w, a, (u32)e->status);
    e->sub = (s16)sub;
    e->frame = 0.0F;
    e->rate = 1.0F;
    e->mot_end = e->mot_loop = 0;
    e->mot_fresh = 1;   // (its threads take their first step at frame 0 in this update's motion step)
    e->hb_up = 0;
    e->hit_seen = 0;
    e->wn = 0;
    const BrawlEnemySub *s = &d->sub[sub];
    en_start(a, ET_MAIN, s->main, 1.0F);
    en_start(a, ET_AUX, s->aux, 1.0F);
    en_start(a, ET_GFX, s->gfx, 1.0F);
    en_start(a, ET_SFX, s->sfx, 1.0F);
    en_start(a, ET_FX2, s->fx2, 1.0F);
}

// ref: soStatusModuleImpl::changeStatus as emStatusModuleImpl runs it: the old status's exit script, its terms and its RA variables go, the attack parts go, the new
// status's change script runs, its loop starts.
void brawl_enemy_change_status(World *w, Entity *a, s32 st)
{
    const BrawlEnemyData *d = brawl_enemy_edata(w, a);
    BrawlEnemy *e = en_of(a);
    if (!d || st < 0 || (u32)st >= d->nstatus) return;
    // Tabuu's giant form (GigantStart, 25) runs on his own arena (420101_2: its points, from (-580, -315) under the floor, are the game's own; research/brawl/tabuu.md
    // section 12). On another stage, his points mapped onto it, it is cut: he teleports out instead (TeleportEnd, 16, back to his Wait). $SM_TABUU_ATTACK=25 still shows it
    if (d->kind == BEN_KIND_TABUU && st == 25 && brawl_gr_world_kind(w) != BRAWL_GR_TABUU && !(sm_dev_env(SM_DEV_TABUU_ATTACK) && atoi(sm_dev_env(SM_DEV_TABUU_ATTACK)) == 25)) st = 16;
    // ref: soStatusModuleImpl::changeStatus (0x8077f9c4): in the air, a status whose descriptor's situation is 0 (a ground status) is refused
    if (e->status >= 0 && !e->ground && d->st_sit[st] == 0) {
        if (sm_dev_env(SM_DEV_ENEMY_LOG)) fprintf(stderr, "enemy kind %d: status %d refused in the air (ground status)\n", (int)d->kind, st);
        return;
    }
    if (e->status >= 0 && (u32)e->status < d->nstatus) en_run_now(w, a, d->st_exit[e->status]);
    // the status sounds (0A 02: the Boom Primid's throw 9554, the Big Primid's 9560) end with the status: the enemies' soSoundModuleImpl is the
    // fighters' (claims brawl.enemy.sound-stops, brawl.sound.status-se; the enemy statuses' keep bit isn't read: none known to keep them)
    brawl_sound_status_changed(w, a, st, 0);
    // ref: soCollisionHitModuleImpl::notifyEventChangeStatus (0x80750EDC; brawl_hit.c's for the fighters): unless the status's word 3 bit 7 keeps them, the whole-body
    // state and every part's go back to normal at the change (a kind hit through its posed parts: Tabuu; claim brawl.tabuu.intangible)
    if (d->hurt_at && !(d->st_word3[st] & (1u << 7))) {
        a->hit.body.state = 0;
        for (u32 j = 0; j < d->nhurt && j < SM_HURTBOXES; j++) a->hit.hurt[j].state = SM_HURT_NORMAL;
    }
    e->prev_status = e->status;
    e->status = (s16)st;
    e->timer = 0;
    e->nterm = 0;
    memset(e->ra_i, 0, sizeof e->ra_i);
    memset(e->ra_f, 0, sizeof e->ra_f);
    e->ra_b = 0;
    memset(e->sw_done, 0, sizeof e->sw_done);
    e->hb_up = 0;
    e->hit_seen = 0;
    e->loop_sc = 0, e->loop_pc = 0;
    // (a directed push is the status's own: a status that wants it sets it again; the gravity and the travel energies stay; inferred). A walker's rising jump push
    // stays on through a change between air statuses in the air: the Hammer Bro's Jump (status 10) sets its 3.2 .. 4.5 upward push on energy 5 and is left for the
    // Fall (0) at once (its record 21, CommonAICheckEnergyLimitMinMain), and its JumpHammer (12) sets none; the landing ends the push (brawl_art_enemy.c). Inferred
    // from those scripts (claim brawl.enemy.jump-carry; joined with claim brawl.enemy.travel-gravity's travel energies at the merge)
    bool carry = !en_flier(d) && !e->ground && st >= 0 && (u32)st < d->nstatus && d->st_sit[st] == 2;
    for (u32 k = 2; k < 8; k++) {
        if (e->en_ang[k] == BEN_ANG_GRAVITY || ((e->en_trv >> k) & 1)) continue;
        if (carry && k >= 3 && e->en_type[k] <= 1 && !((e->en_path >> k) & 1) && e->en_ang[k] > 0.0F && e->en_ang[k] < 180.0F) continue;
        e->en_on &= (u8)~(1u << k);
    }
    e->mr_on = 0;   // (a type 1 record's motion speed is the status's: the next status sets its own; the Ticken's Turn after its Walk plays at 1)
    memset(&a->scripts[ET_LOOP], 0, sizeof a->scripts[ET_LOOP]);
    e->state = coarse(d, st);
    // ref: m41:a2a4: LA-Basic 4 takes the new status's situation ([desc+0xc] >> 28; CommonAICheckToFall fires in the air while it is 0: a ground status left in the air);
    // inferred that it runs at every change (it is reached through a status-change callback slot)
    e->la_i[4] = d->st_sit[st];
    // (debug, $SM_TABUU_ATTACK=N: Tabuu's next attack is status N whenever he picks one -- his TeleportStart, 15, takes LA-Basic 6 as the attack to go to -- to look at or
    // test one attack. A local debug switch like --boss-attack: never set in a real or synced match)
    if (d->kind == BEN_KIND_TABUU && st == 15 && sm_dev_env(SM_DEV_TABUU_ATTACK) && atoi(sm_dev_env(SM_DEV_TABUU_ATTACK)) > 15) e->la_i[6] = atoi(sm_dev_env(SM_DEV_TABUU_ATTACK));
    // ref: soSituationModuleImpl::notifyEventChangeStatus (0x807405a4: Situation.setKind([desc+0xc] >> 28)): an air status (2) takes the enemy off the floor at the
    // change, so its loop's first step already reads the air. The Goomba's RunHold (status 9, 0x25000002) is its notice hop: on the floor, its loop's ground branch
    // stopped every energy (66 07 -1) before the hop's push moved it (claim brawl.enemy.status-situation; the game's trace, level 060001: situation 2 on the entry frame)
    if (d->st_sit[st] == 2) e->ground = 0;
    // ref: soJostleModuleImpl::notifyEventChangeStatus (0x807CCFD0: [desc+0xc] >> 1 & 1): whether the status takes part in the jostle (brawl_jostle.c; claim brawl.enemy.jostle)
    brawl_art(a)->j_status = (u8)((d->st_word3[st] >> 1) & 1);
    // ref: m41:a2a4 -> m41:2a40c: the AI module's record of the slots its blows hit (emAIModuleImpl +0x30, set by its attack observer m41:2a21c; requirement
    // 0x2720) is cleared at each status change. Kept forever, a Primid that had once hit a fighter took its Kick and Push on their first frames (the combo's
    // records 33 / 34 fire on it). Ours lives in LA-Basic 23 (brawl_art_enemy.c)
    e->la_i[23] = 0;
    // ref: m41:3e50 (Enemy's init) starts the four frame counters (m41:a3c4 for 0..3), and m41:a2a4 restarts counter 2 at each status change: IC-Basic 21002 is the
    // frames in the status (the HardPunchHold's record 29 compares it with the hold time 65 09 drew). The first status is the creation's. claim brawl.enemy.counters
    if (e->prev_status < 0 && !e->ctr_on) {
        for (u32 n = 0; n < 4; n++) e->ctr_t0[n] = (u32)w->tick;
        e->search_t0 = (u32)w->tick;   // (the activation: the search units' interval counters start; claim brawl.enemy.search-interval)
    }
    if (e->prev_status < 0) e->ctr_on = 0xF;
    e->ctr_t0[2] = (u32)w->tick;
    en_start(a, ET_PROC, d->st_proc[st], 1.0F);
    en_start(a, ET_INIT, d->st_init[st], 1.0F);
    script_step(w, a, &a->scripts[ET_INIT], 1.0F, 0.0F);
    if (sm_dev_env(SM_DEV_ENEMY_LOG))   // (a debug trace of the statuses, stderr only: kind, status, the motion in force, tick)
        fprintf(stderr, "enemy %d kind %d: status %d (motion %s) at %u, x %.1f facing %s\n", (int)entity_index(w, a), (int)d->kind, st, e->sub >= 0 ? d->sub[e->sub].name : "-", (unsigned)w->tick, (double)e->x, e->facing_right ? "right" : "left");
}

// --- requirements, variables ---------------------------------------------------------------------------------------------------------------------------------

static bool slot_on(const BrawlEnemy *e, s32 s);
static s32 ic_i(const World *w, const Entity *a, u32 idx)
{
    const BrawlEnemy *e = &brawl_cart(a)->en;
    const BrawlEnemyData *d = brawl_enemy_edata(w, a);
    switch (idx) {
    case 20000: return e->sub;           // the motion in force (inferred from the scripts: the Killer's "motion 2 looped -> 1, not 1 -> 1", the Paratroopa's RA-Basic 2 compares)
    case 20001: return e->status;        // the status in force (inferred from the scripts' comparisons with 7 / 8)
    case 20003: return e->prev_status;   // the status before it (-1 at creation; inferred likewise)
    case 21003: return e->ai_cur;        // ref: m41:22118 case 3 / 4: [ai+0x5c] the locked record, [ai+0x60] its slot
    case 21004: return e->ai_ma;
    case 21007: return d ? d->kind : 0;  // ref: m41:22118 case 7: [Enemy+0xac], the kind
    // ref: m41:22118 cases 0 / 1 / 2 / 8 (m41:a468): gfGameFrameCounter::getCounter(), the game's frame count (the AI's timers compare it with a deadline a script stored);
    // 11 the carried item's parameter (none), 12 the partner enemy's status kind (-1 none), 13 the carried item's kind (5 none)
    case 21000: case 21001: case 21002: case 21008: {
        u32 n = idx == 21008 ? 3 : idx - 21000;
        return (e->ctr_on >> n) & 1 ? (s32)((u32)w->tick - e->ctr_t0[n]) : 0;
    }
    case 21011: return 0;
    case 21012: return -1;
    case 21013: return 5;
    default:
        if (idx >= 24000 && idx < 24008 && d) return d->ici[idx - 24000];   // the class's integer constants (getConstantInt)
        return 0;
    }
}

static f32 var_f(const World *w, const Entity *a, u32 var);
static f32 ic_kin(const BrawlEnemy *e, u32 idx);
static s32 var_i(const World *w, const Entity *a, u32 var)
{
    const BrawlEnemy *e = &brawl_cart(a)->en;
    u32 mem = var >> 28, type = (var >> 24) & 0xF, idx = var & 0xFFFFFF;
    if (mem == 0) return (idx >= 4000 && idx < 4016) || (idx >= 1000 && idx < 1054) ? (s32)var_f(w, a, var) : ic_i(w, a, idx);
    if (type == 2) return idx < 32 ? (s32)(((mem == 1 ? e->la_b : e->ra_b) >> idx) & 1) : 0;
    if (type == 1) {
        if (mem == 1 && idx < SM_ARRAY_COUNT(e->la_f)) return (s32)e->la_f[idx];
        if (mem == 2 && idx < SM_ARRAY_COUNT(e->ra_f)) return (s32)e->ra_f[idx];
        return 0;
    }
    if (mem == 1 && idx < SM_ARRAY_COUNT(e->la_i)) return e->la_i[idx];
    if (mem == 2 && idx < SM_ARRAY_COUNT(e->ra_i)) return e->ra_i[idx];
    return 0;
}

static f32 var_f(const World *w, const Entity *a, u32 var)
{
    const BrawlEnemy *e = &brawl_cart(a)->en;
    u32 mem = var >> 28, type = (var >> 24) & 0xF, idx = var & 0xFFFFFF;
    if (mem == 0) {   // IC 4000..4008: the enemy's float constants (4006 the motions' frame rate, 04 07's argument; 4002 / 4003 distances the AI compares)
        const BrawlEnemyData *d = brawl_enemy_edata(w, a);
        if (idx >= 4000 && idx < 4016) return d ? d->icf[idx - 4000] : 0.0F;
        if (idx >= 1000 && idx < 1054) return ic_kin(e, idx);   // the kinetic module's values (emValueAccesser m41:21498)
        // ref: soValueAccesser::getVariableFloatCore (0x8079606c) cases 3 / 4: Posture.getPos().x / .y, the enemy's place (the Buckot's Fly brakes over its target's x,
        // the Spaak aims at its target's place less its own; claim brawl.enemy.ic-pos). The other small cases (the motion's frame 0 / end frame 1, damage 2, ...) are not run
        if (idx == 3) return e->x;
        if (idx == 4) return e->y;
        return (f32)ic_i(w, a, idx);
    }
    if (type != 1) return (f32)var_i(w, a, var);
    if (mem == 1 && idx < SM_ARRAY_COUNT(e->la_f)) return e->la_f[idx];
    if (mem == 2 && idx < SM_ARRAY_COUNT(e->ra_f)) return e->ra_f[idx];
    return 0.0F;
}

static void set_i(Entity *a, u32 var, s32 v)
{
    BrawlEnemy *e = en_of(a);
    u32 mem = var >> 28, type = (var >> 24) & 0xF, idx = var & 0xFFFFFF;
    if (mem == 0) return;
    if (type == 2) {
        u32 *b = mem == 1 ? &e->la_b : &e->ra_b;
        if (idx < 32) *b = v ? *b | (1u << idx) : *b & ~(1u << idx);
        if (mem == 1 && idx == 0) e->spent = v ? 1 : 0;
        return;
    }
    if (type == 1) {
        if (mem == 1 && idx < SM_ARRAY_COUNT(e->la_f)) e->la_f[idx] = (f32)v;
        if (mem == 2 && idx < SM_ARRAY_COUNT(e->ra_f)) e->ra_f[idx] = (f32)v;
        return;
    }
    if (mem == 1 && idx < SM_ARRAY_COUNT(e->la_i)) e->la_i[idx] = v;
    if (mem == 2 && idx < SM_ARRAY_COUNT(e->ra_i)) e->ra_i[idx] = v;
}

static void set_f(Entity *a, u32 var, f32 v)
{
    BrawlEnemy *e = en_of(a);
    u32 mem = var >> 28, type = (var >> 24) & 0xF, idx = var & 0xFFFFFF;
    if (type != 1) { set_i(a, var, (s32)v); return; }
    if (mem == 1 && idx < SM_ARRAY_COUNT(e->la_f)) e->la_f[idx] = v;
    if (mem == 2 && idx < SM_ARRAY_COUNT(e->ra_f)) e->ra_f[idx] = v;
}

static f32 pf(const World *w, const Entity *a, u32 type, u32 value)
{
    switch (type) {
    case 1: return (f32)(s32)value / 60000.0F;
    case 5: return var_f(w, a, value);
    case 3: return value ? 1.0F : 0.0F;
    default: return (f32)(s32)value;
    }
}

static s32 pi(const World *w, const Entity *a, u32 type, u32 value)
{
    switch (type) {
    case 1: return (s32)((f32)(s32)value / 60000.0F);
    case 5: return var_i(w, a, value);
    default: return (s32)value;
    }
}

// The target slots' places: slots 0..3 are the fighters in play by port order (the adventure's two players and their partners: m41:237a8 asks ftManager for entry 0's
// fighter / sub fighter and entry 1's), slot 4 the enemy itself. Feet and hip (the hip taken 10 units over the feet: inferred).
static bool slot_at(const BrawlEnemy *e, s32 slot, f32 *x, f32 *y)
{
    if (slot < 0 || slot > 7 || !((e->slot_ok >> slot) & 1)) return false;
    *x = e->slot_pos[slot][0], *y = e->slot_pos[slot][1];
    return true;
}

// ref: m41:242ec (requirement 10013): the distance from the enemy's centre to the slot's hip against the parameter block's words 14..16 (25, 90, 450): zone 0..2, 3 past them
static s32 slot_zone(const BrawlEnemyData *d, const BrawlEnemy *e, s32 slot)
{
    f32 x, y;
    if (!slot_at(e, slot, &x, &y)) return 3;
    f32 dx = x - e->x, dy = (y + 10.0F) - (e->y + 7.5F);   // (the hip over the feet, the enemy's centre over its own: inferred)
    f32 dist = sm_sqrtf(dx * dx + dy * dy);
    for (s32 k = 0; k < 3; k++)
        if (dist <= d->param[14 + k]) return k;
    return 3;
}

// ref: m41:247fc / 24a48 (requirement 10015): the slot's quadrant around the enemy, by two lines at +/- word 17 / 2 degrees (90: the diagonals): 0 above, 1 below,
// 2 right, 3 left; asked as 4 (in front) / 5 (behind) it is turned by the facing. (The sign of the lifted line test is read so that 4 is the front.)
static bool slot_quadrant(const BrawlEnemy *e, s32 slot, s32 want)
{
    f32 x, y;
    if (!slot_at(e, slot, &x, &y)) return false;
    f32 dx = x - e->x, dy = (y + 10.0F) - (e->y + 7.5F);
    f32 ax = dx < 0.0F ? -dx : dx;
    s32 q = dy >= ax ? 0 : dy <= -ax ? 1 : dx >= 0.0F ? 2 : 3;   // (word 17 = 90: the 45-degree diagonals; another angle is not handled)
    if (want == 4) return q == (e->facing_right ? 2 : 3);
    if (want == 5) return q == (e->facing_right ? 3 : 2);
    return q == want;
}

// ref: m41:245b8 / 24660 (requirements 10008 / 10009): the slot's side: 0 right, 1 left, 2 in front, 3 behind
static bool slot_side(const BrawlEnemy *e, s32 slot, s32 want)
{
    f32 x, y;
    if (!slot_at(e, slot, &x, &y)) return false;
    s32 side = e->x <= x ? 0 : 1;
    if (want == 2) return side == (e->facing_right ? 0 : 1);
    if (want == 3) return side == (e->facing_right ? 1 : 0);
    return side == want;
}

// The distance from the enemy's centre to the slot's hip (m41:244dc: the area module's distance, 69 05 / 06 store it), FLT_MAX-like when the slot is empty.
static f32 slot_dist(const BrawlEnemy *e, s32 slot)
{
    f32 x, y;
    if (!slot_at(e, slot, &x, &y)) return 3.0e38F;
    f32 dx = x - e->x, dy = (y + 10.0F) - (e->y + 7.5F);
    return sm_sqrtf(dx * dx + dy * dy);
}

// TargetSearch.isFoundTarget(unit, slot): whether the slot's fighter is in contact with the unit's collision area (emTargetSearchUnit m41:28a8c -> m41:23550: a contact log entry
// of the unit's area id with an area of the fighter). The unit's id is IC-Basic 44002's word 0, its area the record (id - 6) of IC-Basic 44001 (claim brawl.enemy.area-records):
// a box of w x h centred (x * facing, y) from the enemy's position (a circle of radius w for shape 1), w / h grown by the record's scale times LA-Float[12], the level's D
// (soAreaInstance::update 0x807B1800: gfAreaRectangle::setShape takes the centre and the full size). The fighter's side is its jostle box, 4 wide and 14 tall from its feet
// (claim brawl.jostle.box; its other areas are not read: claim brawl.enemy.fighter-area, inferred).
static bool area_hits_box(const BrawlEnemyData *d, const BrawlEnemy *e, u32 ai, f32 x0, f32 x1, f32 y0, f32 y1)
{
    f32 sx = d->area[ai].x * (e->facing_right ? 1.0F : -1.0F);
    f32 cx = e->x + sx, cy = e->y + d->area[ai].y;
    f32 w = d->area[ai].w + d->area[ai].wk * e->la_f[12], h = d->area[ai].h + d->area[ai].hk * e->la_f[12];
    if (d->area[ai].shape == 1) {   // a circle of radius w about the centre: the nearest point of the fighter's box
        f32 nx = cx < x0 ? x0 : (cx > x1 ? x1 : cx), ny = cy < y0 ? y0 : (cy > y1 ? y1 : cy);
        return (nx - cx) * (nx - cx) + (ny - cy) * (ny - cy) <= w * w;
    }
    return cx - 0.5F * w <= x1 && cx + 0.5F * w >= x0 && cy - 0.5F * h <= y1 && cy + 0.5F * h >= y0;
}

static bool area_hits_slot(const BrawlEnemyData *d, const BrawlEnemy *e, u32 ai, f32 fx, f32 fy) { return area_hits_box(d, e, ai, fx - 2.0F, fx + 2.0F, fy, fy + 14.0F); }

// ref: soTargetSearchUnit::isFoundTarget 0x807B4090 / update 0x807B41C0, gfGameFrameCounter: a unit with a search interval (m41:289d4: the record's int + its float x D,
// truncated; only when the int is positive) answers only on the frames its counter reads 0, the counter running from the activation and starting over each interval
// frames. On the other frames the target is not found, whatever the area holds: the Primid's Wait (record 62 on unit 7, interval 25) waits for its next search frame
// and its turn (record 25, unit 11, 30) for its own. claim brawl.enemy.search-interval
static bool search_frame(const World *w, const BrawlEnemyData *d, const BrawlEnemy *e, s32 search)
{
    if (search < 0 || search >= (s32)d->nsu || d->su_int[search] <= 0) return true;
    s32 n = d->su_int[search];
    if (d->su_intk[search] != 0.0F) n = (s32)((f32)n + d->su_intk[search] * e->la_f[12]);
    if (n <= 0) return true;
    return ((u32)w->tick - e->search_t0) % (u32)n == 0;
}

static bool slot_in_area(const BrawlEnemyData *d, const BrawlEnemy *e, s32 search, s32 slot)
{
    if (search >= 0 && search < (s32)d->nsu && d->su_id[search] >= 6 && (u32)(d->su_id[search] - 6) < d->narea)
        return area_hits_slot(d, e, (u32)(d->su_id[search] - 6), e->slot_pos[slot][0], e->slot_pos[slot][1]);
    return true;   // (a unit without an area record: the slot has a fighter)
}

static bool slot_exists(const BrawlEnemy *e, s32 slot) { return slot >= 0 && slot <= 7 && ((e->slot_ok >> slot) & 1); }

// isFoundTarget: no fighter, or not a search frame: not found. isLostTarget (0x807B4124): no fighter: lost; not a search frame: not lost
static bool slot_found(const World *w, const BrawlEnemyData *d, const BrawlEnemy *e, s32 search, s32 slot)
{
    return slot_exists(e, slot) && search_frame(w, d, e, search) && slot_in_area(d, e, search, slot);
}

static bool slot_lost(const World *w, const BrawlEnemyData *d, const BrawlEnemy *e, s32 search, s32 slot)
{
    if (!slot_exists(e, slot)) return true;
    return search_frame(w, d, e, search) && !slot_in_area(d, e, search, slot);
}

// --- the node axes against the target, the surface touched, the energies' travel (PB-B-SSE10; claims brawl.enemy.rotation, brawl.enemy.axis-terms) ----------------
// The axis code of a switch / requirement: 0..2 the node's +x / +y / +z, 3..5 its -x / -y / -z, as the axis word m41:1ec18 / 181d8 read (35787 +x .. 35782 -z)
static s32 axis_word(s32 code) { static const s32 kW[6] = { 35787, 35786, 35785, 35784, 35783, 35782 }; return code >= 0 && code < 6 ? kW[code] : 35785; }

// The target slot's place (feet, or the hip 10 over them) plus an offset turned by the facing, relative to the enemy's centre (its feet + 7.5); false: no target
static bool slot_rel(const BrawlEnemy *e, s32 slot, bool hip, f32 ox, f32 oy, f32 *dx, f32 *dy)
{
    f32 x, y;
    if (!slot_at(e, slot, &x, &y)) return false;
    *dx = x + ox * (e->facing_right ? 1.0F : -1.0F) - e->x;
    *dy = y + (hip ? 10.0F : 0.0F) + oy - (e->y + 7.5F);
    return true;
}

static f32 deg_of(f32 y, f32 x) { return brawl_atan2_rad(y, x) * 57.29578F; }

// ref: m41:24c14 (switches 1004..1017 through m41:24d74 / 25848): the axis (in the screen's plane) against the target's direction: 1 ahead (positive dot), 2 behind, 0 square, 3 none
static s32 axis_dot(const BrawlEnemy *e, const f32 ax[2], s32 slot, bool hip, f32 ox, f32 oy)
{
    f32 dx, dy;
    if ((ax[0] == 0.0F && ax[1] == 0.0F) || !slot_rel(e, slot, hip, ox, oy, &dx, &dy)) return 3;
    f32 v = ax[0] * dx + ax[1] * dy;
    return v == 0.0F ? 0 : v > 0.0F ? 1 : 2;
}

// ref: m41:24e78 (switches 1018..1041): the target's direction against the axis: 0 the target lies counter-clockwise of it (within a half turn), 1 clockwise, 2 on it, 3 none
static s32 axis_side(const BrawlEnemy *e, const f32 ax[2], s32 slot, bool hip, f32 ox, f32 oy)
{
    f32 dx, dy;
    if ((ax[0] == 0.0F && ax[1] == 0.0F) || !slot_rel(e, slot, hip, ox, oy, &dx, &dy)) return 3;
    f32 d = deg_of(dy, dx) - deg_of(ax[1], ax[0]);
    if (d > 0.0F) return d <= 180.0F ? 0 : 1;
    if (d < 0.0F) return -d <= 180.0F ? 1 : 0;
    return 2;
}

// ref: m41:25138 (requirements 10030..10035 / 10042..10047 through m41:25b54): the angle between the axis and the target's direction, degrees (3 when the axis is none)
static f32 axis_angle(const BrawlEnemy *e, const f32 ax[2], s32 slot, bool hip, f32 ox, f32 oy)
{
    f32 dx, dy;
    if (ax[0] == 0.0F && ax[1] == 0.0F) return 3.0F;
    if (!slot_rel(e, slot, hip, ox, oy, &dx, &dy)) return 3.0e38F;
    f32 d = deg_of(dy, dx) - deg_of(ax[1], ax[0]);
    while (d > 180.0F) d -= 360.0F;
    while (d < -180.0F) d += 360.0F;
    return d < 0.0F ? -d : d;
}

// A node axis in the screen's plane (the node is taken to turn with the model: its rest orientation the root's; inferred)
static void axis2(const BrawlEnemy *e, s32 code, f32 out[2])
{
    f32 v[3];
    brawl_enemy_axis(e, axis_word(code), v);
    out[0] = v[0], out[1] = v[1];
}

// ref: m41:15e38 (switches 1042..1053): the normal of the surface it touches against the axis: 1 / 2 by the turn from one to the other, 0 the same, 3 nothing touched
static s32 touch_side(const BrawlEnemy *e, const f32 ax[2])
{
    if ((ax[0] == 0.0F && ax[1] == 0.0F) || !e->touch) return 3;
    f32 d = deg_of(e->touch_n[1], e->touch_n[0]) - deg_of(ax[1], ax[0]);
    if (d > 0.0F) return d <= 180.0F ? 1 : 2;
    if (d < 0.0F) return -d <= 180.0F ? 2 : 1;
    return 0;
}

// ref: m41:15d38 (IC-Basic 1027): how steeply its travel meets the surface it touches, degrees (90 head on, 0 along it; 0 nothing touched)
static f32 touch_incidence(const BrawlEnemy *e)
{
    f32 sp = sm_sqrtf(e->tv[0] * e->tv[0] + e->tv[1] * e->tv[1]);
    if (!e->touch || sp <= 0.0F) return 0.0F;
    f32 c = -(e->tv[0] * e->touch_n[0] + e->tv[1] * e->touch_n[1]) / sp;   // (the cosine of the angle between the travel and the normal's reverse)
    c = c < -1.0F ? -1.0F : c > 1.0F ? 1.0F : c;
    // the complement of that angle: 90 - acos(c) = asin(c), by atan2 (no libm)
    return deg_of(c, sm_sqrtf(1.0F - c * c));
}

// ref: emValueAccesser m41:21498 cases 1000..1027 (the kinetic module's values: m41:161b4 / 161fc / 16234 on energy k - 1002 ...)
static f32 ic_kin(const BrawlEnemy *e, u32 idx)
{
    if (idx == 1000) return sm_sqrtf(e->tv[0] * e->tv[0] + e->tv[1] * e->tv[1]);
    if (idx >= 1014 && idx <= 1019) return e->en_sp[idx - 1012];   // the energy's speed ([+0x4c])
    if (idx >= 1020 && idx <= 1025) {   // m41:1e6a4: a turning energy's speed, the world-axis ones (types 2..4) against the facing (x -1 facing right); 0 another type
        u32 k = idx - 1018;
        u8 t = e->en_type[k];
        if (!((e->en_on >> k) & 1) || t < 2 || t > 7) return 0.0F;
        return t <= 4 && e->facing_right ? -e->en_sp[k] : e->en_sp[k];
    }
    if (idx == 1027) return touch_incidence(e);
    // ref: m41:21498 case 26 -> m41:39c0: the hit points left against the maximum (work floats LA-Float 1 and 3), an int: the percent (the arithmetic between the two reads
    // is inferred; Tabuu's AI compares it with 30 / 50 / 60 to pick his weight tables, claim brawl.tabuu.hp-percent)
    if (idx == 1026) return e->la_f[3] > 0.0F ? (f32)(s32)(100.0F * e->la_f[1] / e->la_f[3]) : 0.0F;
    return 0.0F;
}

// ref: emSwitchDecideModuleImpl m41:1f8f0 cases 1001..1053 (code, the arguments after it): -1 / 3 none
static s32 sw_decide(const World *w, const Entity *a, const BrawlEnemy *e, u32 code, const u32 *pr, u32 np)
{
    s32 arg[6] = { 0 };
    f32 argf[6] = { 0 };
    for (u32 i = 0; i < 6 && i + 1 < np; i++) arg[i] = pi(w, a, pr[2 + 2 * i], pr[3 + 2 * i]), argf[i] = pf(w, a, pr[2 + 2 * i], pr[3 + 2 * i]);
    if (code == 1001 || code == 1002) {   // m41:17fbc / 1805c: the energy's travel (-1: all of them) along x (2 right, 3 left) / y (0 up, 1 down); -1 none
        f32 vx = e->tv[0], vy = e->tv[1];
        if (vx * vx + vy * vy <= 0.0F) return -1;
        if (code == 1001) return vx > 0.0F ? 2 : vx < 0.0F ? 3 : -1;
        return vy > 0.0F ? 0 : vy < 0.0F ? 1 : -1;
    }
    if (code >= 1004 && code <= 1017) {   // the node's axis (1010 / 1017: its travel) ahead of / behind the target slot (1004..1010 its feet, 1011..1017 its hip)
        f32 ax[2];
        u32 r = (code - 1004) % 7;
        if (r == 6) ax[0] = e->tv[0], ax[1] = e->tv[1];
        else axis2(e, (s32)(r % 3), ax);
        bool hip = code >= 1011;
        return r == 6 ? axis_dot(e, ax, arg[0], hip, argf[1], argf[2]) : axis_dot(e, ax, arg[1], hip, argf[2], argf[3]);
    }
    if (code >= 1018 && code <= 1041) {   // the target slot counter-clockwise (0) or clockwise (1) of the node's axis (1018..1023 / 1030..1035 the feet, the others the hip)
        u32 r = (code - 1018) % 3;
        bool neg = code >= 1030, hip = (code >= 1024 && code <= 1029) || code >= 1036;
        f32 ax[2];
        axis2(e, (s32)r + (neg ? 3 : 0), ax);
        return axis_side(e, ax, arg[1], hip, argf[2], argf[3]);
    }
    if (code >= 1042 && code <= 1053) {   // the touched surface's normal against the node's axis (1048..1053 the negative axes)
        u32 r = (code - 1042) % 3;
        f32 ax[2];
        axis2(e, (s32)r + (code >= 1048 ? 3 : 0), ax);
        return touch_side(e, ax);
    }
    return 0;   // (a case not read, 1003 the Paratroopa's among them: 0, as every unread switch was before)
}

// The enemy that made it (CopyBirth's link), NULL when it has none or it is gone
// Tabuu's arena onto the match's stage (claim brawl.tabuu.points): the floor under the stage's centre, followed along its linked floors to its two ends; his
// points' x (his floor's ends at +-BEN_TABUU_ARENA_HALF) scale onto that span about its middle, cx, by sx; fy is the floor's top at x 0. With no floor there:
// x 0, scale 1, y 0 (as before). On his own arena (BRAWL_GR_TABUU, the stage his points are made for: its floor's top at y 0) none: x 0, scale 1, y 0.
static void en_arena_map(const World *w, f32 *cx, f32 *sx, f32 *fy)
{
    f32 dist;
    *cx = 0.0F, *sx = 1.0F, *fy = 0.0F;
    if (brawl_gr_world_kind(w) == BRAWL_GR_TABUU) return;
    s32 ln = env_floor_below(w, (Vec2){ 0.0F, 200.0F }, &dist);
    if (ln < 0) return;
    *fy = 200.0F + dist;   // (dist: negative, down)
    Vec2 lo, hi;
    if (!env_floor_edge_l(w, ln, &lo) || !env_floor_edge_r(w, ln, &hi)) return;
    s32 l = ln, r = ln;
    for (s32 n = 0; n < 32; n++) {   // (a floor of several linked lines: its ends)
        s32 nl = env_line_link(w, l, false);
        if (nl < 0 || nl == ln || env_line_kind(w, nl) != SM_LINE_FLOOR || !env_floor_edge_l(w, nl, &lo)) break;
        l = nl;
    }
    for (s32 n = 0; n < 32; n++) {
        s32 nr = env_line_link(w, r, true);
        if (nr < 0 || nr == ln || env_line_kind(w, nr) != SM_LINE_FLOOR || !env_floor_edge_r(w, nr, &hi)) break;
        r = nr;
    }
    if (!(hi.x - lo.x > 20.0F)) return;
    *cx = 0.5F * (lo.x + hi.x);
    *sx = 0.5F * (hi.x - lo.x) / BEN_TABUU_ARENA_HALF;
}

static Entity *en_parent(World *w, const BrawlEnemy *e)
{
    if (e->parent < 0 || e->parent >= w->nentities) return NULL;
    Entity *p = &w->entities[e->parent];
    if (p->kind != SM_KIND_ARTICLE || p->game != SM_GAME_BRAWL || !entity_live(p) || !brawl_is_article(p) || brawl_cart(p)->code != BRAWL_ARTC_ENEMY) return NULL;
    return brawl_art(p)->en.alive ? p : NULL;
}

// ref: m41:aec8 (requirement 0x2744) / m41:b034: whether a CopyBirth may make a copy: the level's create slots are free, and a copy of a copy makes more only up to the
// fifth generation. Here: fewer than BEN_COPIES of its kind alive (the debug arena's budget for the level's slots; inferred) and a free entity slot
#define BEN_COPIES 4
static bool en_can_copy(const World *w, const Entity *a, const BrawlEnemyData *d)
{
    const BrawlEnemy *e = &brawl_cart(a)->en;
    if (e->gen >= 5) return false;
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        if (o->kind != SM_KIND_ARTICLE || o->game != SM_GAME_BRAWL || !entity_live(o) || !brawl_is_article(o) || brawl_cart(o)->code != BRAWL_ARTC_ENEMY) continue;
        const BrawlEnemy *oe = &brawl_cart(o)->en;
        if (!oe->wp && oe->alive && brawl_cart(o)->en_kind == brawl_cart(a)->en_kind) n++;
    }
    (void)d;
    return n < BEN_COPIES && w->nentities < SM_MAX_ENTITIES;
}

static bool en_req(World *w, Entity *a, u32 req, const u32 *pr, u32 np)
{
    BrawlEnemy *e = en_of(a);
    const BrawlEnemyData *d = brawl_enemy_edata(w, a);
    bool v = false;
    s32 a0 = np >= 1 ? pi(w, a, pr[0], pr[1]) : 0, a1 = np >= 2 ? pi(w, a, pr[2], pr[3]) : 0;
    switch (req & 0xFFFF) {
    case 0x00: case 0x0F: v = true; break;
    case 0x01: v = e->mot_end != 0; break;           // Motion.isEnd
    case 0x02: v = e->mot_loop != 0; break;          // Motion.isLooped
    case 0x03: v = e->ground != 0; break;            // situation: ground
    case 0x04: v = e->ground == 0; break;
    case 0x06: v = false; break;                     // a passable floor (not told apart)
    case 0x07:
        if (np >= 3) {
            f32 l = pf(w, a, pr[0], pr[1]), r = pf(w, a, pr[4], pr[5]);
            switch (pr[3]) {
            case 0: v = l < r; break;
            case 1: v = l <= r; break;
            case 2: v = l == r; break;
            case 3: v = l != r; break;
            case 4: v = l >= r; break;
            default: v = l > r; break;
            }
        }
        break;
    case 0x08: v = np >= 1 && var_i(w, a, pr[1]) != 0; break;
    case 0x09: v = e->facing_right != 0; break;
    case 0x0A: v = e->facing_right == 0; break;
    case 0x0C: v = e->ground != 0 && (np == 0 || (a0 & 8) != 0); break;   // Ground.isTouch: the floor (bit 3)
    case 0x12: v = d && slot_found(w, d, e, a0, a1); break;   // TargetSearch.isFoundTarget(search, slot)
    case 0x13: v = d ? slot_lost(w, d, e, a0, a1) : true; break;   // TargetSearch.isLostTarget(search, slot)
    case 0x16: v = e->edge != 0; break;              // Ground.isCliffOver ahead
    case 0x2F: v = true; break;                      // the camera keeps it in view
    case 0x2718: v = slot_side(e, a0, a1); break;    // (the hip's side; the same as the feet's here)
    case 0x2719: v = slot_side(e, a0, a1); break;
    case 0x271A: v = e->ai_cur != -2 && e->ai_ma != -1 && ((e->slot_ok >> (e->ai_ma & 7)) & 1); break;   // ref: m41:152cc: the AI has a target in play
    case 0x271C: case 0x271D: v = d && slot_zone(d, e, a0) == a1; break;
    case 0x271E: case 0x271F: v = slot_quadrant(e, a0, a1); break;
    case 0x2720: v = ((u32)e->la_i[23] >> (a0 & 31)) & 1; break;   // ref: m41:2a404 ([ai+0x30] bit slot): the slots its attack has hit (kept in LA-Basic 23 here; inferred)
    // ref: emGeneralTermDisideModuleImpl m41:13878 cases 10000..10003 (m41:1794c / 179e0 / 17a74 / 17b08 over the energy's record, m41:1c9c4 / 1ca10 / 1ca50 / 1cae4): the
    // energy (a0) is off / flagged / at its ceiling / at its floor (a sentinel limit never is). The three energies run here: 4 slot 0, 5 slot 1, 3 slot 2; the others are off.
    case 0x2710: v = !(a0 >= 2 && a0 < 8 && ((e->en_on >> a0) & 1)); break;
    case 0x2711: v = a0 >= 2 && a0 < 8 && ((e->en_hold >> a0) & 1); break;   // ref: m41:179e0: the energy is held (66 04; the Killer's turn stops on its target)
    // ref: m41:13878 cases 10006 / 10007 -> m41:181d8: the node's axis (a1: 35782..35787) within a2 degrees of the world's up (the Killer upside down after a loop)
    case 0x2716: case 0x2717: {
        f32 ax[3], c, sn;
        brawl_enemy_axis(e, a1, ax);
        brawl_sincos_rad((np >= 3 ? pf(w, a, pr[4], pr[5]) : 0.0F) * 0.017453292F, &sn, &c);
        v = ax[1] >= c;
        break;
    }
    // ref: soGeneralTermDisideModuleImpl::checkEstablishSub case 23: a floor within a0 under it (Ground.getDistanceFromUnderGrCol)
    case 0x17: {
        f32 dist;
        s32 line = env_floor_below(w, (Vec2){ e->x, e->y + 0.1F }, &dist);
        v = line >= 0 && dist <= (np >= 1 ? pf(w, a, pr[0], pr[1]) : 0.0F) + 0.1F;
        break;
    }
    case 0x4B: v = false; break;                     // Reflect.isReflect (checkEstablishSub case 75): the enemies' reflectors are not run
    // ref: m41:13878 cases 10024..10047 (m41:25b54 / 2536c): the node's axis (10024.. +x / +y / +z, 10036.. -x / -y / -z) against the target slot's hip plus an offset:
    // 10030..10035 / 10042..10047 the angle between them within a4 degrees (the Killer holds its turn when it points at its target). The others (m41:2536c) are not read
    case 0x272E: case 0x272F: case 0x2730: case 0x2731: case 0x2732: case 0x2733:
    case 0x273A: case 0x273B: case 0x273C: case 0x273D: case 0x273E: case 0x273F: {
        u32 c = (req & 0xFFFF) - 0x2728, r = c % 3;   // (10024 = 0x2728)
        f32 ax[2];
        axis2(e, (s32)r + ((req & 0xFFFF) >= 0x2734 ? 3 : 0), ax);
        f32 lim = np >= 5 ? pf(w, a, pr[8], pr[9]) : 0.0F;
        v = axis_angle(e, ax, a1, true, np >= 3 ? pf(w, a, pr[4], pr[5]) : 0.0F, np >= 4 ? pf(w, a, pr[6], pr[7]) : 0.0F) <= (lim < 0.0F ? -lim : lim);
        break;
    }
    // ref: m41:13878 case 10055 -> m41:27688: a contact-log entry of the enemy's area a0, a group-13 area (the stomp areas: the Killer's 8, the Spaak's and Robopunch's 9...)
    // with an area of a fighter. The fighter's side is taken as its feet (a 4 x 3 box at them: claim brawl.enemy.contact-area, inferred)
    case 0x2747:
        if (d && a0 >= 6 && (u32)(a0 - 6) < d->narea && d->area[a0 - 6].group == 13)
            for (s32 s = 0; s < 4 && !v; s++)
                v = ((e->slot_ok >> s) & 1) && area_hits_box(d, e, (u32)(a0 - 6), e->slot_pos[s][0] - 2.0F, e->slot_pos[s][0] + 2.0F, e->slot_pos[s][1], e->slot_pos[s][1] + 3.0F);
        break;
    case 0x2744: v = d && en_can_copy(w, a, d); break;   // ref: m41:13878 case 10052 -> m41:aec8: the create slots are free (CopyBirth may make one)
    // ref: m41:13878 case 10053 -> m41:b34c: its maker is gone or spent (LA-Bit 0): a copy not yet born goes with it
    case 0x2745: {
        Entity *pa = en_parent(w, e);
        v = e->parent >= 0 && (!pa || (brawl_art(pa)->en.la_b & 1u));
        break;
    }
    case 0x2712: case 0x2713: {
        s32 s = a0 >= 2 && a0 < 8 ? a0 : -1;
        v = s >= 0 && ((e->en_on >> s) & 1) && (req & 0xFFFF) == 0x2712 ? e->en_hi[s] < 3.0e37F && e->en_sp[s] >= e->en_hi[s]
                                                                           : s >= 0 && ((e->en_on >> s) & 1) && e->en_lo[s] > -3.0e37F && e->en_sp[s] <= e->en_lo[s];
        break;
    }
    // ref: m41:164ec / 170b0 (10004 / 10005: the ground is touched and an energy's speed runs along it): on the floor with the jump's push still going
    // (10004 alone: a launched enemy that met the floor moving into it in its last step, brawl_art_enemy.c's `bound`: the damage statuses' bound sound 8832 / 8829)
    // (and a flier whose move met a floor, wall or ceiling this update, moving into it: the Killer's crash, brawl_art_enemy.c `touch`)
    case 0x2714: case 0x2715: v = (e->ground && (e->en_on & 8) && e->en_sp[3] > 0.0F) || ((req & 0xFFFF) == 0x2714 && e->bound) || e->touch; break;
    // ref: m41:13878 case 10023 -> m41:17b9c / 1cb78: energy a0 (one in force: its record slot not -1) has speed 0; -1: every energy in force has (the Roader's
    // AccelTurnHiStart turns its wheel round once its brake, record 21, has stopped it; claim brawl.enemy.energy-stopped)
    case 0x2727: {
        v = true;
        for (s32 s = 0; s < 8; s++) {
            if (a0 != -1 && s != a0) continue;
            bool in = s >= 2 && ((e->en_on >> s) & 1);
            if (!in) { if (a0 != -1) v = false; continue; }
            if (e->en_sp[s] != 0.0F) v = false;
        }
        break;
    }
    case 0x10: case 0x11: v = false; break;           // ref: Territory.isTouch / isDoCreate (the enemy's territory: not run; claim brawl.enemy.territory)
    // ref: m41:13878 cases 10021 / 10022 (m41:17cac -> 1f0fc): the record in force on energy a0 (flag 0; flag 1 the one before) is a1
    case 0x2725: case 0x2726: v = a0 >= 3 && a0 < 8 && e->en_rec[a0][(req & 0xFFFF) == 0x2726] == a1; break;
    case 0x2742: v = a0 >= 0 && a0 <= 7 && slot_on(e, a0); break;   // ref: checkEstablishSub case 50 -> m41:23910: the slot is in play
    // ref: m41:13878 case 48 (m41:23794 of the AI's target: whether it has one); here the AI's target slot in play, as 0x271A (inferred): the Giant Goomba's eyes
    case 0x2740: v = e->ai_cur != -2 && e->ai_ma != -1 && ((e->slot_ok >> (e->ai_ma & 7)) & 1); break;
    case 0x49: v = false; break;   // ref: soGeneralTermDisideModuleImpl::checkEstablishSub case 73: Camera.isLocked() (a boss's arena; no level camera here)
    default:
        v = false;   // the kinetic, territory and target-state requirements (0x2710.., 0x2721 isDownWait, 0x2723 isSmashHold): false
        if (sm_dev_env(SM_DEV_ENEMY_LOG)) {   // (a log of the ones asked for, once each: what a kind still needs)
            static u32 seen[16], nseen;
            u32 key = (req & 0xFFFF) | ((u32)d->kind << 16);
            bool dup = false;
            for (u32 i = 0; i < nseen; i++) dup |= seen[i] == key;
            if (!dup && nseen < 16) seen[nseen++] = key, fprintf(stderr, "enemy kind %d: requirement 0x%X not run (args %d %d)\n", (int)d->kind, (unsigned)(req & 0xFFFF), (int)a0, (int)a1);
        }
        break;
    }
    return (req >> 31) ? !v : v;
}

// --- the AI ---------------------------------------------------------------------------------------------------------------------------------------------------

static bool ai_enabled(const BrawlEnemy *e, s32 r) { return r >= 0 && r < BEN_MAX_AI && ((e->ai_on[r >> 5] >> (r & 31)) & 1); }
static void ai_enable(BrawlEnemy *e, s32 r, bool on)
{
    if (r < 0 || r >= BEN_MAX_AI) return;
    if (on) e->ai_on[r >> 5] |= 1u << (r & 31);
    else e->ai_on[r >> 5] &= ~(1u << (r & 31));
}

// The boomerang is back within its thrower's reach: the Catch's AI record is switched on (the Boom Primid's record 77: its check holds in every status but the reactions', its exec
// takes the Catch status 64 on the floor / 65 in the air, whose scripts send 5101 to end the weapons). ref: the throw scripts' 6E 00 02 0 5102 then record 77's on0 0 (claim
// brawl.enemy.boomerang-catch, inferred: the weapon's own status functions that would send it are not run)
void brawl_enemy_wpn_back(Entity *owner)
{
    BrawlEnemy *e = en_of(owner);
    if (e->alive && e->status != 64 && e->status != 65) ai_enable(e, 77, true);   // (not again while it catches: the status resets the records, the weapon still flies until 5101)
}

// ref: m41:23910: a slot is in play when it has a fighter (0..3), always for 4, 6, 7
static bool slot_on(const BrawlEnemy *e, s32 s) { return s <= 3 ? ((e->slot_ok >> s) & 1) != 0 : s != 5; }

// ref: m41:2a500: the record's check script for slot s: RA-Bit 4 cleared, RA-Basic 0 = s, the script run; it fired when RA-Bit 4 is set
static bool ai_check(World *w, Entity *a, const BrawlEnemyAI *r, s32 s)
{
    BrawlEnemy *e = en_of(a);
    if (!r->check) return false;
    e->ra_b &= ~(1u << 4);
    e->ra_i[0] = s;
    en_run_now(w, a, r->check);
    return (e->ra_b >> 4) & 1;
}

// ref: m41:29008 (emAIModuleImpl's arbitration, called by emStatusModuleImpl m41:2b1b0 with a priority window): returns whether it asked for a status.
static bool ai_update(World *w, Entity *a, const BrawlEnemyData *d, s32 lo, s32 hi)
{
    BrawlEnemy *e = en_of(a);
    if (e->ai_lock) return false;
    const f32 *wt = &d->param[2];   // IC 43032: the slot weights (words 2..9)
    s32 cand[8];
    for (s32 s = 0; s < 8; s++) cand[s] = -2;
    // the preferred slot, drawn by weight among the fighter slots in play (m41:23314: slots 0..3 only; the one preferred last time weighs VAL[3069] times more:
    // emValueAccesser's common value)
    f32 boost = brawl_enemy_common(d, 3069);
    s32 total = 0;
    for (s32 s = 0; s < 4; s++) {
        if (!slot_on(e, s)) continue;
        f32 f = wt[s];
        if (e->ai_pref == s) f = f * boost < 0.0F ? 1.0F : f * boost;
        total += (s32)f;
    }
    s32 pref = -1;
    if (total > 0) {
        s32 r = (s32)en_randi(e, (u32)total), acc = 0;
        for (s32 s = 0; s < 4 && pref < 0; s++) {
            if (!slot_on(e, s)) continue;
            f32 f = wt[s];
            if (e->ai_pref == s) f = f * boost < 0.0F ? 1.0F : f * boost;
            acc += (s32)f;
            if (r < acc) pref = s;
        }
    }
    e->ai_pref = -1;
    bool any = false, pref_seen = false, pref_fired = false;
    for (s32 i = 0; i < (s32)d->nai; i++) {
        const BrawlEnemyAI *r = &d->ai[i];
        if (!ai_enabled(e, i) || r->prio < lo || r->prio > hi) continue;
        for (s32 s = 0; s < 8; s++) {
            bool is_pref = !(r->slots & 0x100) && pref == s;
            // ref: m41:29008 @8069d2c8..: a record without the 0x100 flag is asked only for the preferred fighter slot (and for the slots 4..7): another fighter slot is
            // passed over this frame. With a fighter on each side this keeps the turn toward the one behind (record 25) to the frames that slot is drawn (claim
            // brawl.enemy.ai-preferred-slot)
            if (!(r->slots & 0x100) && pref >= 0 && s <= 3 && s != pref) continue;
            s32 c = cand[s];
            if (c >= 0 && !(r->prio < d->ai[c].prio)) continue;   // (a lower priority wins the slot)
            bool go = (r->slots >> s) & 1 ? slot_on(e, s) : ((r->slots & 0x100) && s == e->ai_ma);
            if (!go) continue;
            if (is_pref) pref_seen = true;
            if (ai_check(w, a, r, s)) {
                cand[s] = i;
                any = true;
                if (is_pref) pref_fired = true;
            }
        }
    }
    if (pref >= 0 && pref_seen && !pref_fired) e->ai_pref = (s16)pref;
    if (!any) return false;
    // the lowest priority among the fired; several slots at it: drawn by the slot weights
    s32 best = 0x7FFFFFFF, pick[8], np = 0;
    for (s32 s = 0; s < 8; s++)
        if (cand[s] >= 0 && d->ai[cand[s]].prio < best) best = d->ai[cand[s]].prio;
    for (s32 s = 0; s < 8; s++)
        if (cand[s] >= 0 && d->ai[cand[s]].prio == best) pick[np++] = s;
    s32 slot = pick[0];
    if (np > 1) {
        s32 tw = 0;
        for (s32 k = 0; k < np; k++) tw += (s32)wt[pick[k]];
        s32 r = (s32)en_randi(e, (u32)(tw > 0 ? tw : 1)), acc = 0;
        for (s32 k = 0; k < np; k++) {
            acc += (s32)wt[pick[k]];
            if (r < acc) { slot = pick[k]; break; }
        }
    }
    const BrawlEnemyAI *r = &d->ai[cand[slot]];
    if (r->lock) e->ai_cur = (s16)cand[slot], e->ai_ma = (s16)slot;
    en_run_now(w, a, r->exec);
    if (sm_dev_env(SM_DEV_ENEMY_LOG)) fprintf(stderr, "enemy kind %d: AI record %d (slot %d) fires in status %d -> %d\n", (int)d->kind, (int)cand[slot], (int)slot, (int)e->status, (int)r->status);
    if (r->status >= 0) {
        brawl_enemy_change_status(w, a, r->status);
        return true;
    }
    return false;
}

// ref: soStatusModuleImpl::checkTransition: the first term whose requirement holds changes the status
static bool check_terms(World *w, Entity *a)
{
    BrawlEnemy *e = en_of(a);
    for (u32 k = 0; k < e->nterm; k++) {
        const Script *sc = world_script(w, e->term[k].script);
        u32 pc = e->term[k].pc;
        if (!sc || pc >= sc->nwords) continue;
        u32 nargs = SM_SCRIPT_NARGS(sc->words[pc]);
        const u32 *pr = &sc->words[pc + 4];   // (op, event, target, then pairs)
        u32 np = nargs >= 3 ? (nargs - 3) / 2 : 0;
        if (np < 3) continue;
        if (!en_req(w, a, pr[5], pr + 6, np - 3)) continue;
        if (sm_dev_env(SM_DEV_ENEMY_LOG)) fprintf(stderr, "enemy: term %d (req %X) in status %d -> %d\n", (int)k, (unsigned)(pr[5] & 0xFFFF), (int)e->status, (int)e->term[k].status);
        brawl_enemy_change_status(w, a, e->term[k].status);
        return true;
    }
    return false;
}

// ref: m41:2988c: a weighted pick among n entries of switch table k (weight = base + scale * D, or what the entry's script leaves in RA-Float 0; -1 none)
static s32 sw_pick(World *w, Entity *a, const BrawlEnemyData *d, s32 k, s32 n)
{
    BrawlEnemy *e = en_of(a);
    if (k < 0 || k >= BEN_SW_TABLES || n < 2) return -1;
    if (n > BEN_SW_MAX) n = BEN_SW_MAX;
    f32 wv[BEN_SW_MAX], tot = 0.0F;
    for (s32 i = 0; i < n; i++) {
        f32 f = (f32)d->sw[k].base[i];
        if (d->sw[k].scale[i] != 0.0F) f += d->sw[k].scale[i] * e->la_f[12];
        wv[i] = 0.0F;
        if (f < 0.0F) continue;
        if (d->sw[k].script[i]) {
            e->ra_f[0] = f;
            e->ra_i[6] = i;
            en_run_now(w, a, d->sw[k].script[i]);
            f = e->ra_f[0];
        }
        if (f > 0.0F) wv[i] = f, tot += f;
    }
    if (tot <= 0.0F) return -1;
    f32 r = en_randf(e) * tot, acc = 0.0F;
    for (s32 i = 0; i < n; i++) {
        if (wv[i] <= 0.0F) continue;
        acc += wv[i];
        if (r < acc) return i;
    }
    for (s32 i = n - 1; i >= 0; i--)
        if (wv[i] > 0.0F) return i;
    return -1;
}

// --- the ops --------------------------------------------------------------------------------------------------------------------------------------------------

u32 brawl_enemy_script_flow(World *w, Entity *a, ScriptThread *th, u32 op, const u32 *args, u32 nargs)
{
    BrawlEnemy *e = en_of(a);
    const BrawlEnemyData *d = brawl_enemy_edata(w, a);
    u32 ev = args[0], target = args[1];
    const u32 *pr = args + 2;
    u32 np = nargs >= 2 ? (nargs - 2) / 2 : 0;
    u32 module = ev >> 24, code = (ev >> 16) & 0xFF;
    s32 ti = (s32)(th - a->scripts);
    if (!d || !e->alive) return SM_SOP_STOP;
    switch (op) {
    case BRAWL_SOP_IF: case BRAWL_SOP_AND: case BRAWL_SOP_OR:
        if (np >= 1 && !en_req(w, a, pr[1], pr + 2, np - 1) && target != BRAWL_NO_TARGET) return target;
        return SM_SOP_NEXT;
    case BRAWL_SOP_SWITCH:
        if (ti >= 0 && ti < 8) {
            s32 v = 0;
            if (np >= 2 && pr[1] == 10000) v = var_i(w, a, pr[3]);   // a variable's value
            else if (np >= 3 && pr[1] == 1000 && pr[2] == 5) {        // ref: emSwitchDecideModuleImpl m41:1f8f0 case 1000: the weighted table IC-Basic 44000 + k of n entries
                u32 idx = pr[3] & 0xFFFFFF;
                v = idx >= 44000 && idx < 44000 + BEN_SW_TABLES ? sw_pick(w, a, d, (s32)(idx - 44000), pi(w, a, pr[4], pr[5])) : -1;
            } else if (np >= 1 && pr[1] > 1000 && pr[1] < 1054) v = sw_decide(w, a, e, pr[1], pr, np);   // the kinetic / node-axis cases (PB-B-SSE10)
            e->sw_val[ti] = v;
            e->sw_done[ti] = 0;
        }
        return SM_SOP_NEXT;
    case BRAWL_SOP_CASE:
    case BRAWL_SOP_DEFAULT: {
        if (ti < 0 || ti >= 8) return SM_SOP_NEXT;
        if (e->sw_done[ti]) {   // a case body runs into the next Case / Default, which ends the switch
            const Script *s = world_script(w, th->script);
            u32 pc = (u32)(args - s->words) - 2;
            int depth = 0;
            for (u32 q = pc + 1 + SM_SCRIPT_NARGS(s->words[pc]); q < s->nwords; q += 1 + SM_SCRIPT_NARGS(s->words[q])) {
                u32 h = s->words[q];
                if (SM_SCRIPT_OP(h) != SOP_GAME || SM_SCRIPT_NARGS(h) < 1) continue;
                u32 g = s->words[q + 1];
                if (g == BRAWL_SOP_SWITCH) depth++;
                else if (g == BRAWL_SOP_END_SWITCH && depth-- == 0) return q;
            }
            return SM_SOP_NEXT;
        }
        if (op == BRAWL_SOP_CASE && np >= 1 && e->sw_val[ti] != (s32)pr[1] && target != BRAWL_NO_TARGET) return target;
        e->sw_done[ti] = 1;
        return SM_SOP_NEXT;
    }
    case BRAWL_SOP_END_SWITCH:
        if (ti >= 0 && ti < 8) e->sw_done[ti] = 0;
        return SM_SOP_NEXT;
    case BRAWL_SOP_MOTION:
        if (code == 0x09 && np >= 1) {   // change the motion to subaction n (the enemies' own form of 04 00)
            s32 sb = pi(w, a, pr[0], pr[1]);
            // the looping motion already in force is not started over: in the game's trace a Primid going Wait (7) -> Wait (14) with the same Wait motion keeps its frame
            // (9 of 9 such changes in level 030001), and a status loop that draws the motion it has keeps Motion.isLooped for the AI (claim brawl.enemy.same-motion)
            if (sb == e->sub && sb >= 0 && (u32)sb < d->nsub && (d->sub[sb].flags & 2)) return SM_SOP_NEXT;
            brawl_enemy_change_motion(w, a, sb);
            return ti == ET_MAIN || ti == ET_AUX || ti == ET_GFX || ti == ET_SFX ? SM_SOP_STOP : SM_SOP_NEXT;
        }
        // 04 14 (a common motion: EnmCommon's bullet status asks for it): the kind's own BulletMode / Bullet subaction (inferred from the names; PB-B-SSE10)
        if (code == 0x14) {
            s32 sb = brawl_enemy_sub(d, "BulletMode");
            if (sb < 0) sb = brawl_enemy_sub(d, "Bullet");
            if (sb >= 0 && sb != e->sub) {
                brawl_enemy_change_motion(w, a, sb);
                return ti == ET_MAIN || ti == ET_AUX || ti == ET_GFX || ti == ET_SFX ? SM_SOP_STOP : SM_SOP_NEXT;
            }
            return SM_SOP_NEXT;
        }
        if (code == 0x07 && np >= 1) e->rate = pf(w, a, pr[0], pr[1]);   // Frame Speed Modifier
        if (code == 0x06 && np >= 1) e->frame = pf(w, a, pr[0], pr[1]);   // Set Animation Frame
        return SM_SOP_NEXT;
    case BRAWL_SOP_POSTURE:
        if (code == 0x00) e->facing_right = !e->facing_right;   // Reverse Direction
        // 05 09 (x, y, ?): the enemy is put at (x, y) at once (soPostureModule's setPos: Tabuu's SparkBit status takes its target's hip x / y - 14 from 69 08 / 0A and IC
        // 4006; the game's recording puts him there on the status's first frame: Sonic at x 38.2 standing, Tabuu at (38.2, -4.4)). The third argument is not read
        // (claim brawl.tabuu.sparkbit-place)
        if (code == 0x09 && np >= 2) {
            f32 x = pf(w, a, pr[0], pr[1]), y = pf(w, a, pr[2], pr[3]);
            if (x > -1.0e30F && x < 1.0e30F && y > -1.0e30F && y < 1.0e30F) e->x = x, e->y = y, e->vx = e->vy = 0.0F;   // (no target: 69 08 left 3e38)
            if (sm_dev_env(SM_DEV_ENEMY_LOG)) fprintf(stderr, "enemy kind %d: 05 09 to (%g %g) in status %d tick %u\n", d ? (int)d->kind : -1, (double)x, (double)y, (int)e->status, (unsigned)w->tick);
        }
        if (code == 0x04 && e->rot_on) brawl_enemy_rot_keep(e);   // (after a Reverse Direction: the model keeps its orientation in the world; inferred, claim brawl.enemy.rotation)
        return SM_SOP_NEXT;
    case BRAWL_SOP_INTERRUPT:
        // 02 02 (group, status, requirement): a transition term in a group (soTransitionModuleImpl::notifyEventAnimCmd type 2 -> addTerm); the status changes when it holds
        if (code == 0x02 && np >= 3 && e->nterm < BEN_TERMS) {
            const Script *s = world_script(w, th->script);
            u32 pc = (u32)(args - s->words) - 2;
            e->term[e->nterm].script = th->script;
            e->term[e->nterm].pc = (u16)pc;
            e->term[e->nterm].group = (s16)pi(w, a, pr[0], pr[1]);
            e->term[e->nterm].status = (s16)pi(w, a, pr[2], pr[3]);
            e->nterm++;
        }
        return SM_SOP_NEXT;
    case BRAWL_SOP_HITBOX: case BRAWL_SOP_HITBOX_MOD: case BRAWL_SOP_COLLISION:
        if (module == 0x06 && code == 0x19 && np >= 1) e->hb_up |= 1u << (pi(w, a, pr[0], pr[1]) & 31);   // the enemies' hitbox (its place: the imported track)
        if (module == 0x06 && code == 0x03 && np >= 1) e->hb_up &= ~(1u << (pi(w, a, pr[0], pr[1]) & 31));
        if (module == 0x06 && code == 0x04) e->hb_up = 0;
        // 06 07 (part, state): one hurt part's state (0 normal, 1 invincible, 2 intangible), for a kind hit through its posed parts (Tabuu's giant form sets every
        // part but the head intangible; each status's init sets them back). Kept in the entity's hurtboxes (place_hurt keeps a part's state). claim brawl.tabuu.intangible
        if (module == 0x06 && code == 0x07 && np >= 2 && d && d->hurt_at) {
            s32 j = pi(w, a, pr[0], pr[1]), st = pi(w, a, pr[2], pr[3]);
            if (j >= 0 && j < (s32)d->nhurt && j < SM_HURTBOXES) a->hit.hurt[j].state = st == 2 ? SM_HURT_INTANGIBLE : st == 1 ? SM_HURT_INVINCIBLE : SM_HURT_NORMAL;
        }
        return SM_SOP_NEXT;   // (06 10 / 06 24 search and body areas: not run)
    case BRAWL_SOP_HURTBOX:
        // 06 05 (state): the whole body's state, the game's numbers (0 normal, 1 invincible, 2 intangible; as brawl_hit_set_body keeps a fighter's); 06 06: every part
        // back to normal. Only a kind hit through its posed parts reads them (enemy_piece_reach): Tabuu is intangible through his teleport's start, the Dive, the Off
        // Waves and his defeat (their subactions' 06 05 2). Every other kind: not run (its fitted box takes every hit). claim brawl.tabuu.intangible
        if (d && d->hurt_at && module == 0x06 && code == 0x05 && np >= 1) a->hit.body.state = (u8)pi(w, a, pr[0], pr[1]);
        if (d && d->hurt_at && module == 0x06 && code == 0x06) {
            a->hit.body.state = 0;
            for (u32 j = 0; j < d->nhurt && j < SM_HURTBOXES; j++) a->hit.hurt[j].state = SM_HURT_NORMAL;
        }
        return SM_SOP_NEXT;
    case BRAWL_SOP_VARIABLE:
        if (np < 1) return SM_SOP_NEXT;
        switch (code) {
        case 0x00: if (np >= 2) set_i(a, pr[3], pi(w, a, pr[0], pr[1])); break;
        case 0x01: if (np >= 2) set_i(a, pr[3], var_i(w, a, pr[3]) + pi(w, a, pr[0], pr[1])); break;
        case 0x02: if (np >= 2) set_i(a, pr[3], var_i(w, a, pr[3]) - pi(w, a, pr[0], pr[1])); break;
        case 0x03: set_i(a, pr[1], var_i(w, a, pr[1]) + 1); break;
        case 0x04: set_i(a, pr[1], var_i(w, a, pr[1]) - 1); break;
        case 0x06: if (np >= 2) set_f(a, pr[3], pf(w, a, pr[0], pr[1])); break;
        case 0x07: if (np >= 2) set_f(a, pr[3], var_f(w, a, pr[3]) + pf(w, a, pr[0], pr[1])); break;
        case 0x08: if (np >= 2) set_f(a, pr[3], var_f(w, a, pr[3]) - pf(w, a, pr[0], pr[1])); break;
        // 12 0F / 12 10 Float Variable Multiply / Divide (value, variable). Tabuu's switch tables' weight scripts multiply the entry picked last time by IC 4001 (0) or
        // 4002 (0.5): before R11 they did nothing here and he could pick his Wait twice in a row (claim brawl.tabuu.ai-cycle). His Dive's loop divides (a zero
        // divisor leaves the variable)
        case 0x0F: if (np >= 2) set_f(a, pr[3], var_f(w, a, pr[3]) * pf(w, a, pr[0], pr[1])); break;
        case 0x10: if (np >= 2 && pf(w, a, pr[0], pr[1]) != 0.0F) set_f(a, pr[3], var_f(w, a, pr[3]) / pf(w, a, pr[0], pr[1])); break;
        case 0x0A: set_i(a, pr[1], 1); break;
        case 0x0B: set_i(a, pr[1], 0); break;
        default: break;
        }
        return SM_SOP_NEXT;
    case BRAWL_SOP_COSMETIC:
        if (module == 0x11) {   // graphic effects, the parameters resolved (brawl_fxevent.h)
            f32 f[16];
            s32 iv[16];
            u32 n = np < 16 ? np : 16;
            for (u32 i = 0; i < n; i++) f[i] = pf(w, a, pr[2 * i], pr[2 * i + 1]), iv[i] = pi(w, a, pr[2 * i], pr[2 * i + 1]);
            brawl_gfx_event(w, a, ev, f, iv, n);
            return SM_SOP_NEXT;
        }
        if ((ev >> 16) == 0x0B02 && np >= 1) brawl_art(a)->visible = pi(w, a, pr[0], pr[1]) != 0;
        sim_emit(w, a, ev >> 16, args, nargs < SM_EVENT_ARGS ? nargs : SM_EVENT_ARGS);   // (sounds: brawl_audio plays the raw 0A xx events)
        return SM_SOP_NEXT;
    case BRAWL_SOP_THREAD:
        // 0D 00 Concurrent Infinite Loop (id, body): the body runs once each update while the status lasts; 0D 01 / 06 end it
        if (code == 0x00 && np >= 2 && pr[3] != BRAWL_NO_TARGET) e->loop_sc = th->script, e->loop_pc = pr[3];
        if (code == 0x01 || code == 0x06) e->loop_sc = 0;
        return SM_SOP_NEXT;
    case BRAWL_SOP_ARTICLE:
        // ref: soGenerateArticleManageModuleImpl::notifyEventAnimCmd (0x8079fd80) case 13: 10 0D (article, variable) = getGenerateRestNum(article), how many more of it may
        // be made. The R.O.B. Blasters' shot record (15) fires only while it is above 0. Here the limit is one weapon of the enemy in flight (inferred: the probe's traces of levels
        // 140101 / 280201 never hold two R.O.B. beams at once; claim brawl.enemy.article-rest)
        if (module == 0x10 && code == 0x0D && np >= 2) set_i(a, pr[3], brawl_ewpn_live(w, a) ? 0 : 1);
        return SM_SOP_NEXT;
    case BRAWL_SOP_OTHER:
        if (module == 0x6A) {   // ref: emAIModuleImpl::notifyEventAnimCmd (m41:29cf8): 00 enable records, 01 disable, 02 back to their defaults (all without arguments), 03 drop the lock
            if (code == 0x00 || code == 0x01)
                for (u32 i = 0; i < np; i++) {
                    s32 r = pi(w, a, pr[2 * i], pr[2 * i + 1]);
                    if (r == -1) {
                        for (s32 k = 0; k < (s32)d->nai; k++) ai_enable(e, k, code == 0x00);
                    } else {
                        ai_enable(e, r, code == 0x00);
                    }
                }
            if (code == 0x02) {
                if (!np) for (s32 k = 0; k < (s32)d->nai; k++) ai_enable(e, k, d->ai[k].on0 != 0);   // (ref: m41:28ef0 -> 2a4e0: back to each record's default)
                for (u32 i = 0; i < np; i++) { s32 r = pi(w, a, pr[2 * i], pr[2 * i + 1]); if (r >= 0 && r < (s32)d->nai) ai_enable(e, r, d->ai[r].on0 != 0); }
            }
            if (code == 0x03) e->ai_cur = -2, e->ai_ma = -1;
            return SM_SOP_NEXT;
        }
        // ref: emKineticModuleImpl::notifyEventAnimCmd (m41:18414) 66 00 / 09 / 0A / 0B (energy, record): energy e takes kinetic record r (m41:1627c -> 1b0c0); 66 07 (e)
        // stops it (-1 all). Energies 3..7 are run as scalar speeds with a direction (brawl_art_enemy.c); a type 1 record on energy 3 is the motion's own travel (TransN)
        if (module == 0x66) {
            if ((code == 0x00 || code == 0x02 || code == 0x03 || code == 0x09 || code == 0x0A || code == 0x0B) && np >= 2) {
                s32 en = pi(w, a, pr[0], pr[1]), k = pi(w, a, pr[2], pr[3]) - 14;
                if (sm_dev_env(SM_DEV_ENEMY_LOG)) fprintf(stderr, "enemy %d: 66 %02X energy %d record %d in status %d at (%.1f %.1f) tick %u (energies on %02X)\n", (int)entity_index(w, a), (unsigned)code, (int)en, (int)(k + 14), (int)e->status, (double)e->x, (double)e->y, (unsigned)w->tick, (unsigned)e->en_on);
                // ref: m41:17614 (66 0B): the record is exchanged only on an energy that is on (m41:1794c); an energy that is off stays off
                // (the walkers' gravity energy takes it all the same: 66 07 -1 of their damage statuses stops it, and their Fall statuses begin with 66 0B 4 rec, inferred; the fliers,
                // the Paratroopa and the Pacci, hold their height without one)
                // (a Paratroopa whose wings are off -- LA-Bit 6, set by its status 14 -- is a Koopa on foot: a walker from then on, its Fall's 66 0B 4 its gravity; inferred)
                bool flier = en_flier(d) && !(d->kind == 25 && ((e->la_b >> 6) & 1));
                // (energy 3 carrying the motion's own travel -- a type 1 record in force, the walk's 66 00 3 23 -- is on in the game: run here by the motion's TransN, it
                // takes a 66 0B all the same, and the speed it keeps is that travel: the Goomba's RunHold exchanges it for record 19 and hops with the walk's speed carried,
                // the game's trace level 060001: x moves 0.272 a frame less than the hop's push for the whole jump; claim brawl.enemy.hop)
                s32 r3k = e->en_rec[3][0] - 14;
                bool travel3 = en == 3 && code == 0x0B && !((e->en_on >> 3) & 1) && r3k >= 0 && r3k < (s32)d->nkin && d->kin[r3k][0] == 1.0F;
                // (a walker takes a travel record -- direction 35789 -- on any energy: the Bytan's copies brake their birth push by their CopyBorn / CopyFall's 66 0B 3, an
                // energy nothing turned on (the game's trace, level 240001); inferred, audit C6)
                bool trv_rec = k >= 0 && k < (s32)d->nkin && d->kin[k][9] > 35788.5F && d->kin[k][9] < 35789.5F;
                if (code == 0x0B && !(en >= 2 && en < 8 && ((e->en_on >> en) & 1)) && !((en == 4 || trv_rec) && !flier) && !travel3) return SM_SOP_NEXT;
                if (travel3) {
                    f32 fwd = (e->facing_right ? 1.0F : -1.0F) * e->tv[0];   // (the last step's travel along its facing: the motion's, as the walk carried it)
                    e->en_sp[3] = fwd > 0.0F ? fwd : 0.0F;
                    e->en_ang[3] = 0.0F;   // (along the facing: the travel record below takes it with the rest)
                    e->en_type[3] = 0;
                    e->en_on |= 8u;
                    e->en_hold &= (u8)~8u;
                }
                if (en >= 2 && en < 8) {   // the record in force and the one before (requirement 0x2725 / 0x2726)
                    e->en_rec[en][1] = e->en_rec[en][0];
                    e->en_rec[en][0] = (s16)(k + 14);
                }
                // A type 1 record is the motion's speed (claim brawl.enemy.motion-speed; the probe's enemy traces: the Ticken's Walk 0.55 and Tackle 0.675 a frame, records
                // 14 / 23 at D 2.5; the Autolance's Walk 0, 0.03, 0.06 .. 0.6, record 19's acceleration to its ceiling; the Bytan's AttackJump 1.975; the Primid's run 0.4925
                // rising 0.0145 a frame): the motion's frame steps by its speed (with the per-D term), which then takes its acceleration, held to its ceiling. Its travel
                // is the motion's TransN at that step. Another record on the energy ends it
                // A type 24 record (Tabuu's alone: his Dive's 66 00 3 17, 2.4 + 0.06 D) is one too: the game's recording (rec2) steps DiveStart2's frame by 2.682 at D 4.7,
                // so the Dive without a catch ends in 112 frames (rec2: 110..112), not the motion's 301 (claim brawl.tabuu.dive-speed)
                if (en >= 2 && en < 8 && k >= 0 && k < (s32)d->nkin && !(d->kin[k][0] >= 20.0F && d->kin[k][0] <= 22.0F)) {
                    const f32 *r = d->kin[k];
                    if (r[0] == 1.0F || r[0] == 24.0F) {
                        const f32 D = e->la_f[12];
#define MKEEP(v) ((v) > 35787.5F && (v) < 35791.5F)
                        bool was = e->mr_on && e->mr_en == (u8)en;
                        f32 lo = MKEEP(r[5]) ? 0.0F : r[5] + r[6] * D;
                        e->mr_hi = MKEEP(r[7]) ? 3.0e38F : r[7] + r[8] * D;
                        e->mr_acc = MKEEP(r[3]) ? 0.0F : r[3] + r[4] * D;
                        if (r[1] > 35789.5F && r[1] < 35790.5F) e->mr_sp = !MKEEP(r[7]) && e->mr_hi > lo ? lo + (e->mr_hi - lo) * en_randf(e) : lo;   // (the speed draw, m41:1b0c0)
                        else if (!MKEEP(r[1])) e->mr_sp = r[1] + r[2] * D;
                        else if (!was) e->mr_sp = 0.0F;
#undef MKEEP
                        e->mr_on = 1, e->mr_en = (u8)en;
                    } else if (e->mr_on && e->mr_en == (u8)en) e->mr_on = 0;
                }
                // ref: m41:1d1f8 types 2..7 (m41:1e768: a turn of the model, Posture.setRot, by the speed in degrees a frame: 2 / 3 / 4 about the world's z / x / y, 5 / 6 / 7
                // about its own x / y / z) and type 20 (the direction of another energy, [energy+0x74], turned by the speed: m41:161b4 / 16094). PB-B-SSE10; claim
                // brawl.enemy.rotation. The energy whose direction a type 20 record turns is the event's third argument (the Floow's 66 00 2 14 3)
                if (en >= 2 && en < 8 && k >= 0 && k < (s32)d->nkin && ((d->kin[k][0] >= 2.0F && d->kin[k][0] <= 7.0F) || d->kin[k][0] == 20.0F)) {
                    const f32 *r = d->kin[k];
                    u32 s = (u32)en;
                    bool fresh = !((e->en_on >> s) & 1);
                    if (!(r[1] > 35787.5F && r[1] < 35791.5F)) e->en_sp[s] = r[1];
                    else if (fresh) e->en_sp[s] = 0.0F;
                    e->en_acc[s] = r[3] > 35787.5F && r[3] < 35791.5F ? 0.0F : r[3];
                    e->en_lo[s] = r[5] > 35780.0F && r[5] < 35800.0F ? -3.0e38F : r[5];
                    e->en_hi[s] = r[7] > 35780.0F && r[7] < 35800.0F ? 3.0e38F : r[7];
                    e->en_type[s] = (u8)r[0];
                    e->en_of[s] = -1;
                    if (r[0] == 20.0F) {
                        s32 of = np >= 3 ? pi(w, a, pr[4], pr[5]) : 3;
                        e->en_of[s] = (s8)(of >= 2 && of < 8 ? of : 3);
                    }
                    e->en_ang[s] = 0.0F;
                    e->en_trv &= (u8)~(1u << s);
                    e->en_path &= (u8)~(1u << s);
                    e->en_on |= (u8)(1u << s);
                    e->en_hold &= (u8)~(1u << s);
                    return SM_SOP_NEXT;
                }
                // ref: m41:1b0c0 type 21 / 22 (the records 66 02 / 03 name: energy, record, the path IC-Basic 41000, flag): the energy rides a gimmick motion path (grGimmickMotionPath
                // setFrame / getTRS) the generator names (Enemy +0xc8 = the creation parameter's +0x44). The level's paths are not placed: the energy stays off (claim
                // brawl.enemy.path-energy, divergence brawl.enemy.path-flight)
                // (the energies 66 02 / 03 name, and any energy a type 21 / 22 record is set on, follow the path: the record's speed is in path frames a tick, claim brawl.enemy.path-energy)
                bool pathcmd = (code == 0x02 || code == 0x03) || (k >= 0 && k < (s32)d->nkin && (d->kin[k][0] == 21.0F || d->kin[k][0] == 22.0F));
                if (pathcmd && (d->npath < 2 || en < 3 || en >= 8)) return SM_SOP_NEXT;
                // (energy 3 is run as a push when its record is a plain speed, type 0; a type 1 record is the motion's own travel (TransN): claim brawl.enemy.kinetic)
                // (a type 1 record on another energy pushes nothing either: the Bytan's AttackSquat / Hold (66 00 5 35, 0.5 along 0) hold still in the game's trace, level
                // 240001, and its AttackJump's 66 00 5 37 (1.85 + 0.05 D at 90) after its push leaves the leap along the push; the energy's push before it ends. The motion
                // runs at the record's speed then (the trace's AttackJump frames step 1.975, its D 2.5), which is not run here: claim brawl.enemy.travel-gravity)
                if (en > 3 && en < 8 && !pathcmd && k >= 0 && k < (s32)d->nkin && d->kin[k][0] == 1.0F && code != 0x0B) {
                    e->en_on &= (u8)~(1u << en), e->en_trv &= (u8)~(1u << en);
                    return SM_SOP_NEXT;
                }
                if (en >= 3 && en < 8 && k >= 0 && k < (s32)d->nkin && (pathcmd || (d->kin[k][0] <= 1.0F && !(en == 3 && d->kin[k][0] != 0.0F)))) {   // (record types 2 / 6 / 7: turning energies, not run: claim brawl.enemy.kinetic-types)
                    const f32 *r = d->kin[k];
                    u32 s = (u32)en;
                    bool fresh = !((e->en_on >> s) & 1);
#define KEEP(v) ((v) > 35787.5F && (v) < 35791.5F)
                    // each word with its per-D term (words 2 / 4 / 6 / 8), as the type 1 records' (claim brawl.enemy.kinetic-per-d: the Trowlon's ShiftFlyUp, record 21
                    // {0.02 + 0.032 D, 0.004 + 0.005 D, ceiling 1 + 0.28 D}, rises 0.1256, 0.0205 a frame more, to 1.92 at D 3.3 in the game's trace, level 240001)
                    const f32 D = e->la_f[12];
                    if (!KEEP(r[1])) e->en_sp[s] = r[1] + r[2] * D;
                    else if (fresh) e->en_sp[s] = 0.0F;
                    if (!KEEP(r[3])) e->en_acc[s] = r[3] + r[4] * D;
                    // (the words 35780..35800 are the record's "unset" keywords: no limit; 35795 is the Paratroopa's bob's)
                    e->en_lo[s] = r[5] > 35780.0F && r[5] < 35800.0F ? -3.0e38F : r[5] + r[6] * D;
                    e->en_hi[s] = r[7] > 35780.0F && r[7] < 35800.0F ? 3.0e38F : r[7] + r[8] * D;
                    // ref: m41:1b0c0: a speed word 35790 (0x8bce) is a draw between the record's floor and ceiling (floor + (ceiling - floor) x randf; the floor when they are
                    // equal): the Hammer Bro's jump (record 16: 3.2 .. 4.5 up), the Primid's (record 24: 3 .. 3.2 at 65 degrees), the Floow's drifts. Claim brawl.enemy.speed-draw
                    if (r[1] > 35789.5F && r[1] < 35790.5F && e->en_lo[s] > -3.0e37F && e->en_hi[s] < 3.0e37F)
                        e->en_sp[s] = e->en_hi[s] > e->en_lo[s] ? e->en_lo[s] + (e->en_hi[s] - e->en_lo[s]) * en_randf(e) : e->en_lo[s];
                    // The direction words 35789 / 35790 (claim brawl.enemy.travel-gravity, from the probe's enemy traces: the Bytan copy's CopyBorn / CopyFall, level 240001, and
                    // the Goomba's hop, level 060001, fit to 1e-4 a frame):
                    // - 35790 is down: a gravity (the Bytan's 0.0545 a frame). Kept as BEN_ANG_GRAVITY with the acceleration downward (a negative en_acc onto vy). A record that
                    //   also names a speed is a swing along the vertical: the Paratroopa's bob (inferred, kept upward as before)
                    // - 35789 is the enemy's travel as the record is set: the energy takes the speed and direction of everything moving it (the pushes, the carried walk, the
                    //   fall so far; those stop), then runs as a plain speed, its acceleration (negative: a brake) held to its floor (0: it never turns back) and ceiling. The
                    //   Bytan copy's CopyBorn: the push 3 at 45 degrees slows 0.06 a frame along 45 while the gravity adds 0.0545 down; its CopyFall keeps the travel's
                    //   direction then (-15.9 degrees) for its 0.01 brake. Nothing moving: no direction, no effect (the Fall's 66 0B 4 33 from rest)
                    bool trv = r[9] > 35788.5F && r[9] < 35789.5F;
                    e->en_trv = (u8)(trv ? e->en_trv | (1u << s) : e->en_trv & ~(1u << s));
                    // (taken at once: the Bytan's AttackJump sets its push on energy 5 -- 66 00 5 38 at the angle to its target --, takes the travel on 3, then gives 5 a
                    // type 1 record; its trace leaps along that angle, 3.45 braked 0.055 a frame)
                    if (trv) {
                        if (fresh) e->en_ang[s] = 0.0F;   // (its own speed, if any, joins the travel along the direction it had)
                        travel_take(e, s, -1.0F);
                    } else if (r[9] > 35789.5F && r[9] < 35790.5F) {
                        bool swing = !KEEP(r[1]) && r[1] > -100.0F && r[1] < 100.0F && r[1] != 0.0F;
                        e->en_ang[s] = swing ? 90.0F : BEN_ANG_GRAVITY;
                        if (!swing && !KEEP(r[3])) e->en_acc[s] = -(r[3] + r[4] * D);
                    }
                    else if (!KEEP(r[9])) e->en_ang[s] = r[9];   // (35782..35787: along a node axis, m41:1ec18; the mover reads the model's orientation)
                    else if (fresh) e->en_ang[s] = 0.0F;
                    if (np >= 3 && !pathcmd) {   // (a third argument: the direction, degrees; 66 02's is the path; 35791 keeps the record's: the Killer's 66 00 3 15 35791 3)
                        f32 dv = pf(w, a, pr[4], pr[5]);
                        if (!KEEP(dv)) e->en_ang[s] = dv;
                    }
                    e->en_type[s] = (u8)r[0];
                    e->en_of[s] = -1;
                    if (pathcmd) {
                        e->en_ang[s] = 0.0F;
                        e->en_path |= (u8)(1u << s);
                        if (np >= 4 && pi(w, a, pr[6], pr[7]) != 0) e->pframe = 0.0F;      // (66 02's last argument: start the path over)
                    } else e->en_path &= (u8)~(1u << s);
#undef KEEP
                    e->en_on |= (u8)(1u << s);
                    e->en_hold &= (u8)~(1u << s);   // (m41:1b0c0 clears the energy's hold byte [+0x48] with its other state: a record set releases it)
                }
            }
            if (code == 0x07 && np >= 1) {
                s32 en = pi(w, a, pr[0], pr[1]);
                if (en < 0) e->en_on = 0, e->en_hold = 0, e->en_path = 0;
                else if (en >= 2 && en < 8) e->en_on &= (u8)~(1u << en), e->en_hold &= (u8)~(1u << en), e->en_path &= (u8)~(1u << en);
                if (en < 0 || (e->mr_on && e->mr_en == (u8)en)) e->mr_on = 0;   // (its motion speed goes with it)
                for (s32 k = 0; k < 8; k++)
                    if (en < 0 || en == k) e->en_rec[k][0] = e->en_rec[k][1] = -1;
            }
            // ref: m41:18414 66 04 / 05 (energy or -1: m41:16360 / 163e4 -> 1bf64 / 1c038 set / clear the energy's hold byte [+0x48]: a held energy gives no speed, m41:1e384); the
            // Paratroopa's Bite holds still. 66 0C (energy, angle: m41:16094 -> 1ef60) sets the direction; 66 11 is the speed's raw store (m41:16124 -> 1ef58: [+0x4c])
            if ((code == 0x04 || code == 0x05) && np >= 1) {
                for (u32 i = 0; i < np; i++) {
                    s32 en = pi(w, a, pr[2 * i], pr[2 * i + 1]);
                    for (s32 k = 2; k < 8; k++)
                        if (en < 0 || en == k) e->en_hold = code == 0x04 ? (u8)(e->en_hold | (1u << k)) : (u8)(e->en_hold & ~(1u << k));
                }
            }
            // 66 0E / 0F (energy): after a Reverse Direction and 05 04 (the Killer's, when its travel runs against its facing) the energy keeps its course in the world: a turning
            // energy's sense is the facing's (m41:1e6a4: IC-Basic 1020 is its speed times -1 facing right), so 66 0E turns its speed round; a speed along a node axis or a path
            // already keeps its course with the model's orientation (brawl_enemy_rot_keep). Inferred from the scripts' use (PB-B-SSE10, claim brawl.enemy.rotation)
            if ((code == 0x0E || code == 0x0F) && np >= 1) {
                s32 en = pi(w, a, pr[0], pr[1]);
                if (en >= 2 && en < 8 && e->en_type[en] >= 2 && e->en_type[en] <= 4) {
                    if (code == 0x0E) e->en_sp[en] = -e->en_sp[en];
                    else e->en_acc[en] = -e->en_acc[en];
                }
            }
            if (code == 0x0C && np >= 2) {
                s32 en = pi(w, a, pr[0], pr[1]);
                f32 v = pf(w, a, pr[2], pr[3]);
                for (s32 k = 3; k < 8; k++)
                    if ((en < 0 || en == k) && !(v > 35787.5F && v < 35791.5F)) e->en_ang[k] = v;
            }
            return SM_SOP_NEXT;
        }
        // ref: emAreaModuleImpl::notifyEventAnimCmd (m41:26510) 69 05 / 06 (slot, variable): the distance to the slot's feet / hip into the variable (m41:23a0c / 25524 -> 244dc)
        if (module == 0x69 && (code == 0x05 || code == 0x06) && np >= 2) {
            set_f(a, pr[3], slot_dist(e, pi(w, a, pr[0], pr[1])));
            return SM_SOP_NEXT;
        }
        // ref: m41:26510 69 07 / 08 / 09 / 0A (slot, variable): the slot's feet x / hip x / feet y / hip y (m41:23a0c / 25524's vector's components); 69 01 / 02 (slot, x, y,
        // variable, flag): the angle from the enemy to the slot's hip / feet plus the offset, against its facing (m41:25c60 -> 25bd0, atan2 turned by the facing; degrees: inferred)
        if (module == 0x69 && code >= 0x07 && code <= 0x0A && np >= 2) {
            f32 sx, sy;
            bool in = slot_at(e, pi(w, a, pr[0], pr[1]), &sx, &sy);
            f32 v = !in ? 3.0e38F : code == 0x07 || code == 0x08 ? sx : code == 0x09 ? sy : sy + 10.0F;
            set_f(a, pr[3], v);
            return SM_SOP_NEXT;
        }
        if (module == 0x69 && (code == 0x01 || code == 0x02) && np >= 4) {
            f32 sx, sy, ang = 0.0F;
            if (slot_at(e, pi(w, a, pr[0], pr[1]), &sx, &sy)) {
                f32 tx = sx + pf(w, a, pr[2], pr[3]), ty = sy + (code == 0x01 ? 10.0F : 0.0F) + pf(w, a, pr[4], pr[5]);
                f32 dx = (tx - e->x) * (e->facing_right ? 1.0F : -1.0F), dy = ty - (e->y + 7.5F);
                ang = brawl_atan2_rad(dy, dx) * 57.29578F;
            }
            set_f(a, pr[7], ang);
            return SM_SOP_NEXT;
        }
        // ref: Enemy::notifyEventAnimCmd (m41:70b8) 65 0E (the descriptor IC-Basic 44028 + k, a flag): a weapon is generated (emWeaponManager m41:2c128 -> wnemSimple::activate
        // m41:3091c) at the place its motion's pose gives for this event (BrawlEnemySub.wpos); claim brawl.enemy.weapon-spawn
        // ref: Enemy::notifyEventAnimCmd (m41:70b8) 65 17 / 18 (create id, ?, node (65 17) / node name (65 18), x, y, z, ?, status, generation flag, then up to four of its
        // variables): CopyBirth (m41:b034): when the level's trigger manager has the create id's slots free (m41:aec8, requirement 0x2744) it makes enemies through it
        // (stTriggerMng::enemyCreateMessage, m41:afa0) linked to their maker (m41:b1e8), in the status the event names; the maker's variables named go with them. The
        // trigger manager and its create ids are the level's: here the copy is the maker's kind, made beside it, one per event (inferred; PB-B-SSE10, claim brawl.enemy.copy-birth)
        if (module == 0x65 && (code == 0x17 || code == 0x18) && np >= 8) {
            s32 st = pi(w, a, pr[14], pr[15]);
            if (en_can_copy(w, a, d)) {
                f32 ox = pf(w, a, pr[6], pr[7]), oy = pf(w, a, pr[8], pr[9]);
                Entity *c = brawl_enemy_copy(w, a, e->x + (e->facing_right ? ox : -ox), e->y + oy, st);
                if (c) {
                    for (u32 i = 9; i < np && i < 13; i++)   // (its variables the copy takes: the maker's LA-Float 2 (its colour), LA-Bit 6 (born))
                        if (pr[2 * i] == 5) set_f(c, pr[2 * i + 1], var_f(w, a, pr[2 * i + 1]));
                    if (sm_dev_env(SM_DEV_ENEMY_LOG)) fprintf(stderr, "enemy %d: CopyBirth makes enemy %d (status %d) at tick %u\n", (int)entity_index(w, a), (int)entity_index(w, c), (int)st, (unsigned)w->tick);
                }
            }
            return SM_SOP_NEXT;
        }
        // ref: m41:70b8 65 19 (variable): the maker's value of a variable into its own (a copy waits on its maker's LA-Bit 6, the moment it is born; inferred from the scripts)
        if (module == 0x65 && code == 0x19 && np >= 1) {
            Entity *pa = en_parent(w, e);
            if (pa && pr[0] == 5) set_f(a, pr[1], var_f(w, pa, pr[1]));
            return SM_SOP_NEXT;
        }
        // 65 1E (IC-Basic 44000 + k): the enemy goes to the point record k {x, y, facing} at once; 65 1F / 20 (record, variable): the record's x / y into the variable.
        // Tabuu's teleports and attacks name the points of his arena (44012..44040: the floor's ends at x +-128, the air over it at 15..60, the dive's start 220 up);
        // they are taken in the match stage's frame from the floor under its centre: x scaled so his floor's ends (+-128) land on that floor's ends, y one to one above
        // its top (inferred, claim brawl.tabuu.points: the module's goal-position code, the "ArriveGoalPos" kinetics, is not lifted; Final Destination, about half his
        // arena's width, stands in for it, and his +-128 points were past its edges, out of the camera's stage limit)
        if (module == 0x65 && (code == 0x1E || code == 0x1F || code == 0x20) && np >= 1 && pr[0] == 5 && d) {
            u32 k = (pr[1] & 0xFFFFFF) - 44000;
            if ((pr[1] & 0xFFFFFF) < 44000 || k >= BEN_SW_TABLES) return SM_SOP_NEXT;
            const f32 *r = d->rng[k];
            f32 cx = 0.0F, sx = 1.0F, fy = 0.0F;
            if (d->kind == BEN_KIND_TABUU) en_arena_map(w, &cx, &sx, &fy);
            if (code == 0x1F && np >= 2) set_f(a, pr[3], cx + sx * r[0]);
            else if (code == 0x20 && np >= 2) set_f(a, pr[3], r[1]);
            else if (code == 0x1E) {
                if (d->kind != BEN_KIND_TABUU) {
                    f32 dist;
                    if (env_floor_below(w, (Vec2){ 0.0F, 200.0F }, &dist) >= 0) fy = 200.0F + dist;   // (dist: negative, down)
                }
                e->x = cx + sx * r[0], e->y = fy + r[1];
                e->vx = e->vy = 0.0F;
                if (r[2] != 0.0F) e->facing_right = r[2] > 0.0F;
                if (sm_dev_env(SM_DEV_ENEMY_LOG)) fprintf(stderr, "enemy kind %d: 65 1E point %u (%g %g) at (%g %g) in status %d tick %u\n", (int)d->kind, (unsigned)k, (double)r[0], (double)r[1], (double)e->x, (double)e->y, (int)e->status, (unsigned)w->tick);
            }
            return SM_SOP_NEXT;
        }
        // ref: Enemy::notifyEventAnimCmd (m41:70b8) case 35, 65 23 (n): the enemy's difficulty becomes n (1..5; [Enemy+0xbc], m41:37c8) and its level D (LA-Float 12) is
        // read again from the difficulty table at its tier (m41:3678). Tabuu's damage records run it once his hit points fall under 55% (IC 4000) with IC-Basic 24000
        // (5): from then on every D term of his (hitbox damage, knockback, motion speeds, switch weights) takes the higher row. The game's recording: his Off Waves
        // pulse did 92% to Sonic above that and 99% under it (claim brawl.tabuu.level-up). His hit points are not changed (m41:3c04 sets the item drops only)
        if (module == 0x65 && code == 0x23 && np >= 1 && d) {
            s32 n = pi(w, a, pr[0], pr[1]);
            if (n >= 1 && n <= 5) {
                e->difficulty = (u8)n;
                e->la_f[12] = brawl_enemy_level_d(e, d);
                if (sm_dev_env(SM_DEV_ENEMY_LOG)) fprintf(stderr, "enemy kind %d: 65 23 difficulty %d, D %g at tick %u\n", (int)d->kind, (int)n, (double)e->la_f[12], (unsigned)w->tick);
            }
            return SM_SOP_NEXT;
        }
        // ref: Enemy::notifyEventAnimCmd (m41:70b8) 65 04 (n): starts frame counter n (m41:a3c4; gfGameFrameCounter on the enemy's +21216 + 12 n)
        if (module == 0x65 && code == 0x04 && np >= 1) {
            s32 n = pi(w, a, pr[0], pr[1]);
            if (n >= 0 && n < 4) e->ctr_on |= (u8)(1u << n), e->ctr_t0[n] = (u32)w->tick;
            return SM_SOP_NEXT;
        }
        // ref: Enemy::notifyEventAnimCmd (m41:70b8) cases 6..9 (a range record -- an IC-Basic 44000 + k table of the class -- and a variable). 65 08 / 65 09: the record's
        // {base, per D} gives base + per D x D (LA-Float 12), stored as an int (m41:6660: truncated, then again with the D term) or a float (m41:6724). 65 06 / 65 07: the
        // record's {low, low per D, high, high per D} gives the two ends so (the high at least the low), and the variable takes a draw between them (m41:67c0 / 68ec ->
        // the work module's random setters; the draw's own form is inferred: the enemy's stream, uniform). The Primids' HardPunchHold draws its hold time into LA-Float 2
        // (65 09 IC-Basic 44021), their waits their lengths (65 07 IC-Basic 44004 / 44026), the Jyakeel its swing timers. claim brawl.enemy.range-records
        if (module == 0x65 && code >= 0x06 && code <= 0x09 && np >= 2 && pr[0] == 5 && d) {
            u32 k = (pr[1] & 0xFFFFFF) - 44000;
            if ((pr[1] & 0xFFFFFF) >= 44000 && k < BEN_SW_TABLES) {
                const f32 *r = d->rng[k];
                f32 D = e->la_f[12];
                if (code == 0x08 || code == 0x06) {
                    s32 lo = (s32)r[0], hi = (s32)r[2];
                    if (r[1] != 0.0F) lo = (s32)((f32)lo + r[1] * D);
                    if (r[3] != 0.0F) hi = (s32)((f32)hi + r[3] * D);
                    if (code == 0x08) set_i(a, pr[3], lo);
                    else set_i(a, pr[3], lo + (s32)en_randi(e, (u32)((hi > lo ? hi : lo) - lo + 1)));
                } else {
                    f32 lo = r[1] != 0.0F ? r[0] + r[1] * D : r[0], hi = r[3] != 0.0F ? r[2] + r[3] * D : r[2];
                    if (code == 0x09) set_f(a, pr[3], lo);
                    else set_f(a, pr[3], lo + en_randf(e) * ((hi > lo ? hi : lo) - lo));
                }
                if (sm_dev_env(SM_DEV_ENEMY_LOG))
                    fprintf(stderr, "enemy kind %d: 65 %02X IC-Basic %u {%g %g %g %g} D %g into %08X in status %d\n", (int)d->kind, (unsigned)code, (unsigned)(pr[1] & 0xFFFFFF),
                            (double)r[0], (double)r[1], (double)r[2], (double)r[3], (double)D, (unsigned)pr[3], (int)e->status);
            }
            return SM_SOP_NEXT;
        }
        if (module == 0x65 && code == 0x0E && np >= 1 && pr[0] == 5 && d) {
            s32 k = -1;   // (the weapon slot whose table the event names: BrawlEnemyData.wpn_tab)
            for (s32 q = 0; q < BEN_WPNS; q++)
                if (d->wpn_tab[q] != 0xFF && (u32)d->wpn_tab[q] + 44000u == (pr[1] & 0xFFFFFF)) k = q;
            f32 side = e->facing_right ? 1.0F : -1.0F;
            if (k >= 0 && k < BEN_WPNS && d->wpn[k].valid && e->sub >= 0 && (u32)e->sub < d->nsub) {
                const BrawlEnemySub *sb = &d->sub[e->sub];
                u32 i = sb->nw ? (u32)(e->wn < (s16)sb->nw ? e->wn : (s16)sb->nw - 1) : 0;
                f32 px = e->x, py = e->y + 8.0F;   // (without a posed place: the body's front)
                if (sb->nw) px = e->x + side * sb->wpos[i][2], py = e->y + sb->wpos[i][1];
                else px = e->x + side * 4.0F;
                // ref: m41:6595c (emTaboo's weapon place, slot-3 descriptors: CometAttack's markers). The first (LA-Bit 6, set by the attack until its first 65 0E)
                // at the descriptor's bone (132, 29.7 ahead and 40 up at frame 80); each next one from the last (LA-Float 10 / 11) by LA-Float 13 along the angle
                // LA-Float 4 in degrees (the 65 07 draws before it: 20..80 and -80..45), x and y both turned by his facing; y then held to LA-Float 7..8 (IC 4007 /
                // 4008: 0..60 over his arena's floor). The game's recording (rec2): Tabuu at (-128, 0) facing right, the markers at (-98.3, 40.0), (-81.8, 5.3),
                // (-17.4, 0), (13.8, 0), (40.9, 0); at (128, 0) facing left (98.3, 40.0), (68.8, 60), (28.5, 60) ... Claim brawl.tabuu.comet
                if (d->kind == BEN_KIND_TABUU && d->wpn[k].slot == 3) {
                    f32 cx = 0.0F, sx = 1.0F, fy = 0.0F;
                    en_arena_map(w, &cx, &sx, &fy);
                    if (!((e->la_b >> 6) & 1)) {
                        f32 sn, cs;
                        brawl_sincos_rad(e->la_f[4] * 0.017453292F, &sn, &cs);
                        px = e->la_f[10] + side * e->la_f[13] * cs;
                        py = e->la_f[11] + side * e->la_f[13] * sn;
                    }
                    if (py < fy + e->la_f[7]) py = fy + e->la_f[7];
                    if (py > fy + e->la_f[8]) py = fy + e->la_f[8];
                    e->la_f[10] = px, e->la_f[11] = py;
                }
                e->wn++;
                brawl_ewpn_make(w, a, k, px, py);
            }
            return SM_SOP_NEXT;
        }
        // ref: the 6E module (the weapons' messages: 6E 00 02 (slot, message), 6E 00 03 (slot, message, value)): 5101 is the catch (the Boomerang Catch statuses set it), 5103
        // sets a proc (m41:330d8; run for Tabuu's split clones and comets only, claim brawl.tabuu.split-bullets), 5102 is not run
        // (the event words are 6E000200 / 6E000300: code 00 with two or three arguments. Until R10-TABUU-ATK this matched codes 02 / 03, so no message ever arrived:
        // the Boom Primid's catch, 5101, has never ended its boomerang here, which then flies its whole 110 frames as frontend_enemy expects. Sending it now would end the
        // boomerang at the catch (frame 90) without its erase smoke: left for a check against a Primid recording, so only 5103 goes through; claim
        // brawl.enemy.weapon-messages)
        if (module == 0x6E && code == 0x00 && np >= 3 && pi(w, a, pr[2], pr[3]) == 5103) {
            brawl_ewpn_message(w, a, pi(w, a, pr[0], pr[1]), 5103, pi(w, a, pr[4], pr[5]));
            return SM_SOP_NEXT;
        }
        // ref: Enemy::notifyEventAnimCmd (m41:70b8) 65 00: the enemy is done (the dying statuses end with it)
        if (module == 0x65 && code == 0x00) {
            if (sm_dev_env(SM_DEV_ENEMY_LOG)) fprintf(stderr, "enemy %d: done (65 00) in status %d at (%.1f %.1f) tick %u\n", (int)entity_index(w, a), e->status, (double)e->x, (double)e->y, (unsigned)w->tick);
            e->alive = 0;
            e->state = BEN_DEAD;
            e->gone = 1;
            e->vx = e->vy = 0.0F;
            return SM_SOP_STOP;
        }
        // 01 04 Wait Random (n frames drawn from its own stream)
        if ((ev >> 16) == 0x0104 && np >= 1) {
            s32 n = pi(w, a, pr[0], pr[1]);
            if (n > 0) th->timer += (f32)en_randi(e, (u32)n);
        }
        return SM_SOP_NEXT;   // (66 the kinetic energies, 69 the target's area record (recomputed each update here), 6E, 1B, 1C, 1D, 09, 15: not run)
    default:
        return SM_SOP_NEXT;
    }
}

// --- the update ------------------------------------------------------------------------------------------------------------------------------------------------

// A moving motion's TransN travel at frame f (forward positive), between its whole frames by a straight line (claim brawl.enemy.transn-curve)
static f32 tn_at(const BrawlEnemySub *s, f32 f)
{
    if (f <= 0.0F) return s->tn[0];
    u32 i = (u32)f;
    if (i + 1 >= s->ntn) return s->tn[s->ntn - 1];
    f32 t = f - (f32)i;
    return s->tn[i] + (s->tn[i + 1] - s->tn[i]) * t;
}

// The status a made enemy starts in. The Primids: standing (7, Wait) or falling (0, Fall). The generator's own record (the EPSP, not decoded: claim brawl.enemy.epbm) would
// name it; the others are chosen from the kind's scripts (inferred, claim brawl.enemy.start-status): the fliers start in their flight status.
static s32 start_status(const BrawlEnemyData *d, bool ground, bool on_path)
{
    static const struct { s16 kind, ground, air; } kStart[] = {
        { 3, 1, 1 },    // Jyakeel: status 1 flies the motion path (66 02 with energy 7; status 0 has none), claim brawl.enemy.start-status
        { 25, 7, 6 },   // Paratroopa: 7 takes off from the floor (a ground status: descriptor 0x02..), 6 patrols the air (enables the swoop and bite records)
        { 15, 5, 5 },   // Spaak (Spar): 5 patrols the air (FlightL / R; records 14..16: the chase, the laser and the shot)
        { 4, 4, 4 },    // Auroros (Aroaros): 4 floats (Float; records 9 / 10)
        { 21, 4, 4 },   // Floow (Flows): 4 drifts (FlyN: energy 3 along a direction energy 2 turns, a type 20 record)
        { 13, 4, 4 },   // Killer: 4 flies the generator's path (66 02 3 14: a type 22 path energy that turns the model along it; its AI records 10 / 12, and 8 when IC 24000 is 1)
        { 38, 6, 6 },   // R.O.B. Blaster (Robodistance): 6 hovers (HoveringDistance; records 16 / 17 the approach), in the air (the probe's trace, level 280201: 6 first, situation 2)
        { 6, 4, 4 },    // Roturret (Deathpod): 4 floats (Float; records 7 / 8 lock on a fighter in its sights: LockonStart 6), its statuses all air ones (descriptors 0x26..: it holds
                        // its place, the levels set it on walls and ceilings); its 7 (LockonLoop) asks for the locked slot (records 9 / 10 / 14, slot flag 0x100) and so never fires first
        // PB-M-SSE-NEXT2 (research/brawl/subspace.md section 29), each the probe's traces' first status (claim brawl.enemy.start-status):
        { 9, 4, 4 },    // Buckot (Botron): 4 floats (Float; records 14..17: the patrol flight 6, the attack 8), as levels 090001 / 100205 / 240001 (5 is its path flight)
        { 12, 4, 4 },   // Armight (Siralamos): 4 comes on screen (ScreenIn1 / 2, 119 frames), then floats (6), as level 220003
        { 30, 5, 5 },   // Trowlon (Faulong): 5 flies its patrol (Fly; records 15..18), as level 240001; its 7 (TurnAir) waits for a motion end record it never enables
        { 8, 16, 0 },   // Giant Goomba (Dekakuribo): 16 walks (WalkL / R; records 23 the notice, 16..18 the turn at a wall or an edge), 0 falls (record 10 lands it); its 7 is Collapses (the stomp's)
        // Tabuu: 11, his Wait, in the air too (his generator's place is 30 up). The game's level 420101 has him 141 frames in 11 first, then 5, then 15: the Wait's
        // own drawn length (65 07 IC-Basic 44006: 180 - 10 D .. 240 - 11 D, 133..188 at Normal), then his AI's cycle (record 11) from its entry 0, the Dive's
        // category (research/brawl/tabuu.md section 16; claim brawl.tabuu.ai-cycle). Until R11 he started in 7 (the Boomerang / MachineGun / Cannon category)
        { 58, 11, 11 },
    };
    if (on_path && d->kind == 25 && !ground) return 5;   // the Paratroopa's path flight (66 02 with energy 5): it leaves it by its territory, which is not run, so only a swoop of the AI's own ends it
    for (u32 i = 0; i < SM_ARRAY_COUNT(kStart); i++)
        if (kStart[i].kind == d->kind) return ground ? kStart[i].ground : kStart[i].air;
    return ground ? 7 : 0;
}

// ref: Enemy::processUpdate as the modules order it: the damage a hit asked for, the status module (the AI and the transition terms: m41:2b1b0), the status's loop,
// the motion and its threads. The caller sets the slots, the floor (ground), the edge flag before, and moves the enemy after.
void brawl_enemy_psa_update(World *w, Entity *a)
{
    BrawlEnemy *e = en_of(a);
    const BrawlEnemyData *d = brawl_enemy_edata(w, a);
    if (!d || !e->alive) return;
    if (e->status < 0) brawl_enemy_change_status(w, a, start_status(d, e->ground, e->on_path != 0));
    // a hit (brawl_enemy_take_hit) left RA-Bit 2 (and 1 in the air), LA-Bit 4 and the reaction's frames in LA-Basic 0: the AI's records 4 / 5 (CommonAICheckDamageAir /
    // Ground, in the late window LA-Bit 4 opens) take it to the damage status, whose CommonDamageProc counts the frames down
    e->hit_new = 0;
    if (e->hitlag > 0) {   // its hitlag: everything holds
        e->hitlag--;
        return;
    }
    e->timer++;
    // the status's loop runs before the AI: a Wait's loop that changes its motion at the motion's loop (the Primid's status 14 draws Wait1..3 there) leaves
    // Motion.isLooped false for the AI, so record 23 (counter 1 past its drawn time, and the motion looped) ends the Wait only at a loop that kept its motion.
    // The game's trace (level 030001): 3 of 17 loops ended a Primid's status 14 (holds of 92..942 frames), each at a loop whose draw kept the motion; run AI-first, every
    // loop past the drawn time ended it (claim brawl.enemy.status-order)
    // A status the AI or a term enters takes its loop's first step in the same update (its energies' first settings before the move: the Goomba's notice hop
    // is cut on the floor by RunHold's loop at once), as before.
    s32 st0 = e->status;
    for (s32 pass = 0; pass < 2 && e->alive; pass++) {
        if (pass == 1) {
            bool done = ai_update(w, a, d, -100, -100) || check_terms(w, a);
            if (!done && e->alive) {
                bool late = (e->ra_b & 1u) || (e->la_b & (1u << 4));   // the reaction ended / dying: the late window
                if (!ai_update(w, a, d, late ? -250 : -50, late ? -150 : 250)) check_terms(w, a);
                if (d->param[BEN_P_HP] == -1.0F) e->ra_b &= ~((1u << 7) | 1u);   // (the invalid-damage hit, brawl_enemy_take_hit, was seen by the AI this update)
            }
            if (!e->alive || e->status == st0) break;
            // Tabuu's choosers (statuses 2..10: his AI records 11..19, which fire at once and pick the next status) take no frame of their own: the game's recording
            // (rec2, level 420101) goes from his TeleportEnd (16, 89 frames) to the Wait, the teleport or the attack in the same frame, through 2 and one or two of
            // 3..10. Here the AI runs again while the status it entered is one of them (at most 6 in a row: the cycle's longest is 2 -> 4 -> 3 -> 11). Status 5
            // asks for a target (its record 14), which the game's 5 also waits a frame or more for. Claim brawl.tabuu.ai-cycle
            for (s32 k = 0; k < 6 && d->kind == BEN_KIND_TABUU && e->alive && e->status >= 2 && e->status <= 10; k++) {
                s32 s1 = e->status;
                if (!ai_update(w, a, d, -100, -100) && !check_terms(w, a) && !ai_update(w, a, d, -50, 250)) check_terms(w, a);
                if (e->status == s1) break;
            }
        }
        script_step(w, a, &a->scripts[ET_PROC], 1.0F, (f32)e->timer);
        if (e->loop_sc && e->alive) {   // the status's concurrent loop (0D 00): its body once a frame
            script_start_at(&a->scripts[ET_LOOP], e->loop_sc, e->loop_pc, 1.0F, 0.0F, false);
            script_step(w, a, &a->scripts[ET_LOOP], 1.0F, 0.0F);
        }
        if (pass == 0 && e->status != st0) break;   // (the loop itself changed the status: nothing more this update, as before)
    }
    if (!e->alive || e->sub < 0) return;
    // the motion: its frame on, wrapping a looping one (subaction flags bit 1), held at its end otherwise. A looping motion wraps at its frame count - 1 (the clip's
    // length, as the fighters' do: brawl_anim.c): the game's Primid Wait1 (101 frames) runs frames 0..99 and loops every 100, Wait2 every 84, Wait3 every 69 (the probe's
    // enemy trace, level 030001), and the RunLoop's effect thread repeats every 30 of its 31 frames
    const BrawlEnemySub *s = &d->sub[e->sub];
    f32 n = s->nframes > 0 ? (f32)s->nframes : 1.0F;
    f32 len = (s->flags & 2) && s->nframes > 1 ? n - 1.0F : n;
    e->mot_loop = 0;
    // the step: a type 1 record's speed while one is in force (then its acceleration, to its ceiling), else the 04 07 rate (claim brawl.enemy.motion-speed)
    f32 rate = e->mr_on ? e->mr_sp : e->rate;
    // Tabuu's defeat (Down, status 40): his motion stops after frame 23 for 63 frames, then runs at a quarter for 62, then on to its end (frame 359, where he
    // vanishes), 471 frames from the blow in the game's trace (level 420101, the death flag set at frame 300). The game stops and slows the whole scene there
    // (the Down's 65 05 messages 5 / 6 at its frames 20 / 21: the boss's finish), its camera on him; here his motion alone (claim brawl.tabuu.defeat-timing,
    // divergence brawl.tabuu.defeat-scene)
    if (d->kind == BEN_KIND_TABUU && e->status == 40) rate = e->timer > 23 && e->timer <= 86 ? 0.0F : e->timer > 86 && e->timer <= 148 ? rate * 0.25F : rate;
    // ...and the scene's own effects of those phases: stOperatorDefeatBoss::phaseFreezeInit asks for ef_advcommon 17 (PtcAdvCmnSlowTaboo: the dark green veil, its
    // streaks and rings) 23 frames after the Down begins, phaseSlowInit for ef_advcommon 16 (PtcAdvCmnSlow) 63 later (the probe's effect log, level 420101, the
    // death flag set at frame 300: frames 324 and 387). Code requests with no place: at the world's origin, unturned (inferred). Claim brawl.tabuu.defeat-effects
    if (d->kind == BEN_KIND_TABUU && e->status == 40 && (e->timer == 23 || e->timer == 86))
        brawl_gfx_world(w, a, e->timer == 23 ? 0x01030011u : 0x01030010u, (Vec3){ 0.0F, 0.0F, 0.0F }, (Vec3){ 0.0F, 0.0F, 0.0F }, 1.0F);
    e->rate_now = rate;
    const f32 f0 = e->frame;
    if (e->mot_fresh) e->mot_fresh = 0;
    else {
        e->frame += rate;
        if (e->mr_on) {
            e->mr_sp += e->mr_acc;
            if (e->mr_sp > e->mr_hi) e->mr_sp = e->mr_hi;
        }
    }
    bool wrapped = false;
    if (e->frame >= len) {
        if (s->flags & 2) {
            while (e->frame >= len) e->frame -= len;
            e->mot_loop = 1, wrapped = true;
        } else {
            e->frame = n - 1.0F < 0.0F ? 0.0F : n - 1.0F;
        }
    }
    // Motion.isEnd as the next update's AI sees it: the game steps the motion before the status module, so a motion that reaches its last frame (n - 1) ends
    // its status in that same update; the last frame the old status shows is n - 2 (the probe's enemy traces: the R.O.B. Blaster's DistanceBeamStart, 10 frames, shows
    // 0..8 and its status lasts 9; the Primid's Turn, 20 frames, shows ..18, its HardPunch, 55, ..53; claim brawl.enemy.motion-end)
    e->mot_end = !(s->flags & 2) && e->frame + rate >= n - 1.0F;
    // the motion's own travel this step, along its TransN curve (a looping one across its wrap: to the loop's end, then from its start); claim brawl.enemy.transn-curve
    e->tn_step = 0.0F;
    if (s->nltn > 1 && d->ltrk_at) {   // (a kind with the whole TransN path kept, Tabuu: forward along it, and up at once; claim brawl.tabuu.transn-path)
        const f32 (*P)[3] = (const f32 (*)[3])data_ptr(world_data(w, SM_GAME_BRAWL), d->ltrk_at) + s->ltn;
        f32 fw[2], up[2], fr[2] = { f0, e->frame };
        for (u32 k = 0; k < 2; k++) {
            f32 f = fr[k] < 0.0F ? 0.0F : fr[k];
            u32 i = (u32)f;
            if (i + 1 >= s->nltn) fw[k] = P[s->nltn - 1][0], up[k] = P[s->nltn - 1][1];
            else {
                f32 t = f - (f32)i;
                fw[k] = P[i][0] + (P[i + 1][0] - P[i][0]) * t, up[k] = P[i][1] + (P[i + 1][1] - P[i][1]) * t;
            }
        }
        if (!wrapped) e->tn_step = fw[1] - fw[0], e->y += up[1] - up[0];
    } else if (s->ntn > 1) {
        f32 t1 = tn_at(s, e->frame), t0 = tn_at(s, f0);
        e->tn_step = wrapped ? tn_at(s, len) - t0 + t1 - tn_at(s, 0.0F) : t1 - t0;
    }
    static const u8 kTh[5] = { ET_MAIN, ET_AUX, ET_GFX, ET_SFX, ET_FX2 };
    s16 sub0 = e->sub;
    for (u32 k = 0; k < 5 && e->alive && e->sub == sub0; k++) {
        ScriptThread *th = &a->scripts[kTh[k]];
        if (!th->script) continue;
        if (wrapped) script_anim_wrapped(th);
        script_step(w, a, th, rate, e->frame);
    }
}

// --- a weapon's scripts (the entity brawl_art_enemy.c makes): its activation script (the hitbox; the Fire Primid's also calls its flame, ef_prim 2) on the main thread,
// and the anim-cmd pack's entries as its proc functions run them on the effect thread.
// ref: m41:3091c (317a0 runs the activation script at once, as soAnimCmdModuleImpl::resetInterpreter + interpretCmd), m41:318ac (executeAnimCmd(i))
// The procs (registered by id in m41:2ca7c; the throw's 6E 00 03 "5103 proc" picks one: m41:330d8): the boomerang's Fly (proc 2, m41:41a04) runs entry 0 on entering it
// (its glow ef_prim 3 / 4 on the model's bone 3); the shots' and flames' ShellFly (proc 49, m41:4447c) runs entries 4 / 5 (none here). Claim brawl.enemy.weapon-procs.
void brawl_enemy_wpn_start(World *w, Entity *a, const BrawlEnemyWpn *wp)
{
    en_start(a, ET_MAIN, wp->act, 1.0F);
    en_start(a, ET_GFX, wp->flags[2] ? wp->pack[0] : 0, 1.0F);   // (flag byte 2: the boomerang, the one whose throw sets the Boomerang procs)
    (void)w;
}

// The pack's entry `i` run at once (its 11 00 effects come at the weapon's place on this frame): the procs' ends. ref: m41:42268 BoomerangErase (proc 61, the boomerang's
// life-zero proc: entry 2, ef_common 34 PtcCommonEraseSmoke), m41:445f4 ShellErase (proc 50, a shot's life-zero proc: entry 0, then 2 / 6 / 3 where present),
// m41:4497c ShellHitGround (proc 52, its ground-touch proc when entry 1 exists: entries 1, 8, 3). m41:322f0 calls the life-zero proc ([+0x21c0]) and the ground-touch one
// ([+0x21c4]); m41:32d1c the hit proc ([+0x21c8]: ShellHitEtc only when entry 7 exists, none here, else the shot just ends).
void brawl_enemy_wpn_pack(World *w, Entity *a, const BrawlEnemyWpn *wp, u32 i)
{
    if (i >= SM_ARRAY_COUNT(wp->pack) || !wp->pack[i]) return;
    en_start(a, ET_GFX, wp->pack[i], 1.0F);
    script_step(w, a, &a->scripts[ET_GFX], 1.0F, 0.0F);
}

// The shot procs' ends, each the pack's entries it plays where present, in order (m41:445f4 ShellErase: 0, 2, 6, 3; m41:4497c ShellHitGround: 1, 8, 3; m41:447bc ShellHitEtc,
// the hit proc a shot has when entry 7 exists: 7, 8, 6, 3). The R.O.B. Blasters' beam: its erase smoke (ef_common 34) at its life's end, on the floor and on a hit, 9590 with the last two
void brawl_enemy_wpn_proc_end(World *w, Entity *a, const BrawlEnemyWpn *wp, u32 proc)
{
    static const s8 kSeq[3][4] = { { 0, 2, 6, 3 }, { 1, 8, 3, -1 }, { 7, 8, 6, 3 } };
    if (proc > 2) return;
    for (u32 k = 0; k < 4 && kSeq[proc][k] >= 0; k++) brawl_enemy_wpn_pack(w, a, wp, (u32)kSeq[proc][k]);
}

// ref: m41:672a8 BodySplitBulletExplosion / m41:673e4 CometBulletExplosion: on entering, the weapon stops (m41:447a0; its speeds and accelerations zeroed) and its block's
// burst script runs (soAnimCmdModuleImpl::resetInterpreter, mode 4): the split's 06 04, its hitbox 24 + 2 x LA-Float 0 (radius 17) and ef_taboo 9 on the clone's place
void brawl_enemy_wpn_burst(World *w, Entity *a, const BrawlEnemyWpn *wp, u32 b)
{
    BrawlEnemy *e = en_of(a);
    if (b > 1) return;
    e->wp_burst = (u8)(b + 1);
    e->vx = e->vy = e->wp_ax = e->wp_ay = 0.0F;
    e->timer = 0;   // (the proc change restarts the frame counter: m41:31e7c -> 329fc)
    e->wp_life = wp->xlen[b] > 0 ? wp->xlen[b] : 1;
    en_start(a, ET_MAIN, wp->xsc[b], 1.0F);
    script_step(w, a, &a->scripts[ET_MAIN], 1.0F, 0.0F);
    if (sm_dev_env(SM_DEV_ENEMY_LOG)) fprintf(stderr, "enemy weapon %d: burst %u at (%.1f %.1f) for %d frames, hitboxes up %x, tick %u\n", (int)entity_index(w, a), (unsigned)b, (double)e->x, (double)e->y, (int)e->wp_life, (unsigned)e->hb_up, (unsigned)w->tick);
}

void brawl_enemy_wpn_step(World *w, Entity *a)
{
    BrawlEnemy *e = en_of(a);
    if (a->scripts[ET_MAIN].script) script_step(w, a, &a->scripts[ET_MAIN], 1.0F, (f32)e->timer);
    if (a->scripts[ET_GFX].script && e->alive) script_step(w, a, &a->scripts[ET_GFX], 1.0F, (f32)e->timer);
}
