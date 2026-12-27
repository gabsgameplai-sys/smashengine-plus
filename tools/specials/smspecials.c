// smspecials — every special move of one fighter measured in our own sim, headless (research/ui/specials.md):
// the table the presentation's directors pick shots by (the MLG final blow, the rhythm conductor, the pause and hit
// cameras). Tooling only: it reads the World between steps and changes nothing the sim computes.
//
//   smspecials [GAMEDATA_USAGE] --game GAME --p FIGHTER [--dummy FIGHTER] [--only n,s,u,d] [--no-sweep]
//
// A match of FIGHTER (port 0) against a dummy (port 1: the game's Mario, standing still at 0%) on the game's flat
// stage (smfuzz's: SSB64 Dream Land, Melee and Brawl Final Destination, Smash 4 Omega, Ultimate Final Destination).
// The match's start is played out once and snapshotted; every run loads the snapshot, places the two fighters
// (sim_place_fighter, the playtests' place: a near spacing of 14 canonical units, or a far one of 50 for a move whose
// first run threw something and hit nothing; on the ground, or both 25 units up for the air version) and plays a
// tick-locked script on port 0:
//   base     the special tapped (B and the stick for 2 ticks)
//   hold H   B held for H ticks (1 .. 240), then let go: a move that persists while held, and the damage it reaches
//   press P  tapped, then tapped again P ticks later: a charge that runs by itself until a second press (Samus, DK)
//   store    tapped, shield at 70, tapped at 110 (resuming a kept charge) and at 135 (firing it): a charge kept for later
//   counter  (a move with no hitbox, reflector or projectile) the dummy jabs into it: a counter hits back
// Each run logs, per tick: the hitboxes of the fighter, its partner and everything credited to it (the move's own
// data: damage, growth, base, set knockback, angle, element, rehit rate), the hits on the dummy (the percent dealt,
// the knockback and the launch angle each produced), grabs, reflectors, counters' shields, a body change
// (transform) and the fighter's status as its game names it. One JSON line per special (stdout); tools/specials.py
// turns them into the classified table.
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifndef SIGALRM   // (Windows: no SIGALRM, so no hang watchdog there; alarm does nothing)
#define alarm(s) ((void)(s), 0u)
#endif

#include "assetcache.h"
#include "brawl_fighters.h"
#include "brawl_game.h"
#include "fuzz_adapt.h"
#include "gamedata.h"
#include "manifest.h"
#include "melee_game.h"
#undef ATTR
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm_article.h"
#include "sm_player.h"
#include "sm_split.h"
#include "ssb64_game.h"
#include "ssb64_stage.h"
#include "ult_article.h"
#include "ult_fighters.h"
#include "ult_game.h"

#define NPORTS 2
#define MAX_CONTACTS 96
#define MAX_STATUS 24
#define MAX_ELEMS 6
#define NEAR_UNITS 14.0F
#define FAR_UNITS 50.0F
#define CLOSE_UNITS 7.0F
#define AIR_UNITS 25.0F
#define CAP_TICKS 360        // a run's length when the move never ends (a loop with nothing held)
#define TAIL_TICKS 90        // ticks after the move ends that its projectiles may still land

static const FuzzAdapter *AD;
static MatchAssets *A;
static Sim S;
static u8 *s_base;
static s32 s_game, s_kind[NPORTS];
static char s_fighter[48], s_dummy[48];

// --- the game's data, read only -----------------------------------------------------------------------------------

typedef struct StageInfo { f32 cx, floor_y, unit; } StageInfo;
static StageInfo G;

static void stage_info(const World *w)
{
    memset(&G, 0, sizeof G);
    Stage st = world_stage_view_for(w, (GameId)s_game);
    f32 best = -1.0F;
    Vec2 l0 = { 0 }, l1 = { 0 };
    for (s32 l = 0; l < st.nlines; l++) {
        if (st.lines[l].kind != SM_LINE_FLOOR || !stage_line_on(&st, l)) continue;
        Vec2 a = stage_line_end(&st, l, false), b = stage_line_end(&st, l, true);
        if (b.x - a.x > best) best = b.x - a.x, l0 = a, l1 = b;
    }
    G.cx = (l0.x + l1.x) * 0.5F;
    G.floor_y = l0.y > l1.y ? l0.y : l1.y;
    f32 sc = sm_game_scale(world_assets(w), (GameId)s_game, w->rules.xg_size);
    G.unit = sc > 0.0F ? 1.0F / sc : 1.0F;
}

// The element of a hitbox as its game names it. SSB64: gmhitcollision's attributes; Melee: the shared enum is its own
// (melee_hit.c); Brawl and Smash 4: the hitbox's effect field (brawl_damage.h names the ones the engine acts on);
// Ultimate: the collision_attr hash the hitbox was made with (UltExt / UltArticle hb_attr).
static const char *element_name(const Entity *e, s32 slot, char *buf, size_t n)
{
    const Hitbox *hb = &e->hit.hb[slot];
    u32 el = hb->element;
    switch (e->game) {
    case SM_GAME_SSB64: {
        static const char *const k[] = { "normal", "fire", "electric", "slash", "coin", "ice", "sleep" };
        if (el < SM_ARRAY_COUNT(k)) return k[el];
        break;
    }
    case SM_GAME_MELEE: {
        static const char *const k[] = { "normal", "fire", "electric", "slash", "coin", "ice", "nap", "sleep", "grab", "bury", "cape", "inert",
                                         "disable", "darkness", "screw", "flower", "leadead" };
        if (el < SM_ARRAY_COUNT(k)) return k[el];
        break;
    }
    case SM_GAME_BRAWL:
    case SM_GAME_SM4SH: {
        static const char *const k[] = { "normal", "none", "slash", "electric", "ice", "fire", "coin", "cape", "slip", "sleep", "e10", "bury", "stun",
                                         "e13", "flower", "e15", "e16", "grass", "water", "darkness", "paralyze", "aura", "plunge", "down", "flinchless" };
        if (el < SM_ARRAY_COUNT(k)) return k[el];
        break;
    }
    case SM_GAME_ULTIMATE: {
        u64 attr = 0;
        if (e->kind == SM_KIND_FIGHTER) attr = ult_cext(e)->hb_attr[slot];
        else if (e->kind == SM_KIND_ARTICLE) attr = ult_cart(e)->hb_attr[slot];
        if (!attr) return "normal";
        static const char *const k[] = { "normal", "fire", "elec", "cutup", "coin", "ice", "freezing", "sleep", "bury", "turn", "purple", "flower",
                                         "aura", "magic", "water", "paralyze", "rush", "death_ball", "sting", "slip", "saving", "pierce", "curse_poison",
                                         "lay", "stab", "bind_extra", "deku", "hammer", "punch", "kick", "jack_bullet", "jack_final", "bind",
                                         "noamal", "flinchless", "none", "elec_whip", "magic_whip", "fire_whip", "screw", "sting_flash", "marth_shield_breaker",
                                         "palutena_bullet", "search", "stop", "flash", "dino_bite", "whip", "normal_poison", "cutup_metal",
                                         "lay_hit_bury", "lay_hit_down", "catch", "leaf", "bite", "nailed", "death" };
        char nm[64];
        for (u32 i = 0; i < SM_ARRAY_COUNT(k); i++) {
            snprintf(nm, sizeof nm, "collision_attr_%s", k[i]);
            if (ult_h40(nm) == attr) return k[i];
        }
        snprintf(buf, n, "attr_%010llx", (unsigned long long)attr);
        return buf;
    }
    default: break;
    }
    snprintf(buf, n, "e%u", el);
    return buf;
}

// A rough launch power that compares across games: the knockback the hitbox gives a weight-100 victim at 100% (Melee's
// formula, which every game's is built on; set knockback with its own percent). tools/specials.py uses the same.
static f32 launch_score(f32 d, f32 kbg, f32 bkb, f32 wkb)
{
    if (wkb > 0.0F) return ((wkb * 10.0F / 20.0F + 1.0F) * 1.4F + 18.0F) * kbg / 100.0F + bkb;
    f32 p = 100.0F + d;
    return ((p / 10.0F + p * d / 20.0F) * 1.4F + 18.0F) * kbg / 100.0F + bkb;
}

typedef struct HbInfo {
    f32 dmg, kbg, bkb, wkb, score;
    s16 angle;
    u8 rehit, art;   // art: thrown or shot (an article or item), not the fighter's body
    char el[28];
    u32 sound;
} HbInfo;

// The stronger of two hitboxes for the table: one that scales with percent over a set knockback (a multi-hit's links
// carry set knockback that says little of the launch), then the launch score.
static bool stronger(const HbInfo *a, const HbInfo *b)
{
    bool sa = a->wkb == 0.0F && a->kbg > 0.0F, sb = b->wkb == 0.0F && b->kbg > 0.0F;
    if (sa != sb) return sa;
    return a->score > b->score;
}

static void hb_info(const Entity *e, s32 slot, HbInfo *h)
{
    const Hitbox *hb = &e->hit.hb[slot];
    char b[32];
    memset(h, 0, sizeof *h);
    h->dmg = hb->damage, h->kbg = hb->kbg, h->bkb = hb->bkb, h->wkb = hb->wkb, h->angle = hb->angle, h->rehit = hb->rehit;
    h->art = e->kind != SM_KIND_FIGHTER;
    h->sound = hb->sound;
    h->score = launch_score(hb->damage, hb->kbg, hb->bkb, hb->wkb);
    snprintf(h->el, sizeof h->el, "%s", element_name(e, slot, b, sizeof b));
}

static const char *status_name(const World *w, const Entity *e)
{
    static char b[16];
    const char *n = AD && AD->status_name ? AD->status_name(w, e) : NULL;
    if (n && *n) return n;
    snprintf(b, sizeof b, "0x%X", (unsigned)e->sm.id);
    return b;
}

// --- one run ----------------------------------------------------------------------------------------------------

enum { SP_N, SP_S, SP_U, SP_D };
enum { DI_NEAR, DI_CLOSE, DI_FAR };
static const f32 kDist[] = { NEAR_UNITS, CLOSE_UNITS, FAR_UNITS };
static const char *const kDistName[] = { "near", "close", "far" };
static const char kSpName[] = "nsud";

typedef struct Spec {
    s32 dir;       // SP_*
    bool air;
    s32 dist;      // DI_*
    s32 hold;      // ticks B is held (>= 1)
    s32 press2;    // a second tap this many ticks after the first (0: none)
    s32 store;     // the store probe (pad_for)
    bool counter;  // the dummy jabs into the move
} Spec;

typedef struct Contact { s32 t; f32 pct, kb, lang; HbInfo hb; } Contact;
typedef struct StatusMark { s32 t; s32 id; char name[40]; } StatusMark;

typedef struct Run {
    s32 len;              // ticks from the press until the fighter can act again (or CAP_TICKS)
    u8 end_class;         // the class it ended in (SM_SC_*)
    bool entered;         // the press began a move at all
    bool helpless;        // ended in a helpless fall
    s32 first_active, last_active, nactive;   // frames (1 = the press's tick), -1: none
    bool have_best;
    HbInfo best;          // the strongest hitbox the move made (by launch_score)
    f32 max_dmg;          // the most damage any of its hitboxes carried
    char elems[MAX_ELEMS][28];
    s32 nelems;
    Contact c[MAX_CONTACTS];
    s32 nc;
    f32 total_pct;
    bool article, reflect, absorb, counter_shield, grab, transform, invuln, atk_damaged;
    f32 dx, dy_max, dy_min;
    StatusMark st[MAX_STATUS];
    s32 nst;
    s32 status_hold_mid, status_hold_end;
    bool busy_release;    // hold runs: still in a move of its own just before the release   // hold runs: the status half way through the hold and just before the release
} Run;

static bool free_class(u8 c)
{
    return c == SM_SC_WAIT || c == SM_SC_WALK || c == SM_SC_DASH || c == SM_SC_RUN || c == SM_SC_TURN || c == SM_SC_SQUAT || c == SM_SC_FALL ||
           c == SM_SC_JUMP || c == SM_SC_JUMP_AIR || c == SM_SC_SHIELD;
}

static bool mine(const World *w, s32 idx)
{
    if (idx < 0 || idx >= w->nentities) return false;
    const Entity *e = &w->entities[idx];
    if (e->kind == SM_KIND_FIGHTER) return e->fighter.port == 0;
    if (e->kind == SM_KIND_ARTICLE || e->kind == SM_KIND_ITEM) return article_credit_port(w, idx) == 0;
    return false;
}

static SmPad pad_for(const Spec *sp, s32 k)
{
    SmPad p = { 0 };
    s8 sx = sp->dir == SP_S ? 127 : 0, sy = sp->dir == SP_U ? 127 : sp->dir == SP_D ? -127 : 0;
    bool press = false;
    if (k >= 0 && k < (sp->hold > 2 ? sp->hold : 2)) press = true, p.buttons |= SM_PAD_B;
    if (press && k < 2) p.sx = sx, p.sy = sy;
    if (sp->press2 > 0 && k >= sp->press2 && k < sp->press2 + 2) p.buttons |= SM_PAD_B, p.sx = sx, p.sy = sy;
    if (sp->store) {
        if (k >= 70 && k < 73) p.buttons |= SM_PAD_R, p.r = 255;
        if ((k >= 110 && k < 112) || (k >= 135 && k < 137)) p.buttons |= SM_PAD_B, p.sx = sx, p.sy = sy;
    }
    return p;
}

static void add_elem(Run *r, const char *el)
{
    for (s32 i = 0; i < r->nelems; i++)
        if (!strcmp(r->elems[i], el)) return;
    if (r->nelems < MAX_ELEMS) snprintf(r->elems[r->nelems++], sizeof r->elems[0], "%s", el);
}

// The hitboxes of every entity of port 0 as they were before the step (a projectile that ends on its hit is gone after it).
static Hitbox s_prev_hb[SM_MAX_ENTITIES][SM_HITBOXES];
static Entity s_prev_ent[SM_MAX_ENTITIES];

static bool do_run(const Spec *sp, Run *r)
{
    memset(r, 0, sizeof *r);
    r->first_active = r->last_active = -1;
    r->status_hold_mid = r->status_hold_end = -1;
    memset(s_prev_ent, 0, sizeof s_prev_ent);
    memset(s_prev_hb, 0, sizeof s_prev_hb);
    sim_load(&S, s_base);
    World *w = &S.world;
    const f32 u = G.unit, d = kDist[sp->dist] * u;
    const f32 y = G.floor_y + (sp->air ? AIR_UNITS * u : 0.0F);
    if (!sim_place_fighter(&S, 0, G.cx - d * 0.5F, y, 1) || !sim_place_fighter(&S, 1, G.cx + d * 0.5F, y, -1)) return false;
    SmPad pads[NPORTS];
    memset(pads, 0, sizeof pads);
    if (!sp->air)
        for (s32 i = 0; i < 2; i++) sim_step_pads(&S, pads, NPORTS);
    const Entity *a0 = player_active_c(w, 0);
    const Entity *dm = player_active_c(w, 1);
    if (!a0 || !dm) return false;
    const s32 ai = entity_index(w, a0), di = entity_index(w, dm);
    const Vec3 p0 = a0->posture.pos;
    s32 last_status = -999;
    s32 end_at = -1;
    s32 last_hit_atk = -1, last_hit_slot = -1;
    const s32 busy_until = (sp->hold > 1 ? sp->hold : 0) > sp->press2 ? (sp->hold > 1 ? sp->hold : 0) : sp->press2;
    const s32 must = sp->store ? 137 : busy_until + 2;
    for (s32 k = 0; k < CAP_TICKS + busy_until + TAIL_TICKS; k++) {
        for (s32 i = 0; i < w->nentities && i < SM_MAX_ENTITIES; i++)
            if (mine(w, i)) memcpy(s_prev_hb[i], w->entities[i].hit.hb, sizeof s_prev_hb[i]), s_prev_ent[i] = w->entities[i];
        pads[0] = pad_for(sp, k);
        memset(&pads[1], 0, sizeof pads[1]);
        if (sp->counter && k >= 7 && k < 9) pads[1].buttons = SM_PAD_A;
        sim_step_pads(&S, pads, NPORTS);
        const Entity *a = player_active_c(w, 0);
        if (!a) break;
        if (entity_index(w, a) != ai) r->transform = true;
        // the status, as the game names it
        if (a->sm.id != last_status && r->nst < MAX_STATUS) {
            StatusMark *m = &r->st[r->nst++];
            m->t = k, m->id = a->sm.id;
            snprintf(m->name, sizeof m->name, "%s", status_name(w, a));
            last_status = a->sm.id;
        }
        if (sp->hold > 1 && k == sp->hold / 2) r->status_hold_mid = a->sm.id;
        if (sp->hold > 1 && k == sp->hold - 2) r->status_hold_end = a->sm.id, r->busy_release = !free_class(split_class(w, a)) && split_class(w, a) != SM_SC_LAND;
        const u8 c = split_class(w, a);
        if (end_at < 0) {
            if (!free_class(c) && c != SM_SC_LAND) r->entered = true;
            if (c == SM_SC_FALL_SPECIAL) r->helpless = true;
            if (k >= must && r->entered && (free_class(c) || (c == SM_SC_FALL_SPECIAL && sp->air))) end_at = k, r->end_class = c;
            if (k >= must + 40 && !r->entered) end_at = k, r->end_class = c;
            f32 dx = (a->posture.pos.x - p0.x) / u, dy = (a->posture.pos.y - p0.y) / u;
            if (sm_absf(dx) > sm_absf(r->dx)) r->dx = dx;
            if (dy > r->dy_max) r->dy_max = dy;
            if (dy < r->dy_min) r->dy_min = dy;
            if (a->hit.reflect.mode == SM_RFL_REFLECT) r->reflect = true;
            if (a->hit.reflect.mode == SM_RFL_ABSORB) r->absorb = true;
            if (a->hit.shield.counter) r->counter_shield = true;
            if (a->hit.body.state >= SM_HURT_INVINCIBLE || a->hit.body.timed >= SM_HURT_INVINCIBLE) r->invuln = true;
        }
        // the dummy held or thrown: a grab, whatever box the game caught it with (Ultimate's and Smash 4's command grabs
        // catch outside the hit log's GRAB contacts)
        {
            const Entity *dv = player_active_c(w, 1);
            u8 dc = dv ? split_class(w, dv) : SM_SC_OTHER;
            if (end_at < 0 && (dc == SM_SC_CAPTURE || dc == SM_SC_THROWN)) r->grab = true;
        }
        // every hitbox of port 0's: the move's data
        bool any = false;
        for (s32 i = 0; i < w->nentities; i++) {
            if (!mine(w, i)) continue;
            const Entity *e = &w->entities[i];
            if (e->kind == SM_KIND_ARTICLE || e->kind == SM_KIND_ITEM) r->article = true;
            for (s32 s = 0; s < SM_HITBOXES; s++) {
                const Hitbox *hb = &e->hit.hb[s];
                if (hb->state != SM_HB_FIRST && hb->state != SM_HB_SWEPT) continue;
                if (hb->flags & SM_HBF_GRAB) {
                    r->grab = r->grab || e->kind == SM_KIND_FIGHTER;
                    continue;
                }
                any = true;
                HbInfo h;
                hb_info(e, s, &h);
                add_elem(r, h.el);
                if (h.dmg > r->max_dmg) r->max_dmg = h.dmg;
                if (!r->have_best || stronger(&h, &r->best)) r->best = h, r->have_best = true;
            }
        }
        if (any) {
            if (r->first_active < 0) r->first_active = k + 1;
            r->last_active = k + 1;
            r->nactive++;
        }
        // the hit log: hits on the dummy, grabs, the fighter's own damage
        const HitLog *hl = &w->hitlog;
        u32 n = hl->n < SM_HIT_EVENTS ? hl->n : SM_HIT_EVENTS;
        for (u32 i = 0; i < n; i++) {
            const HitEvent *ev = &hl->ev[i];
            if (ev->kind == SM_HEV_HIT && ev->victim == di && mine(w, ev->attacker)) last_hit_atk = ev->attacker, last_hit_slot = ev->hitbox;
            if (ev->kind == SM_HEV_GRAB && ev->victim == di && mine(w, ev->attacker)) r->grab = true;
            if (ev->kind != SM_HEV_DAMAGE) continue;
            if (ev->victim == ai && ev->source == SM_HSRC_HIT && ev->damage > 0.0F) r->atk_damaged = true;
            if (ev->victim != di) continue;
            s32 cred = ev->owner >= 0 ? ev->owner : ev->attacker;
            if (!mine(w, cred) && !mine(w, ev->attacker)) continue;
            if (r->nc >= MAX_CONTACTS) continue;
            Contact *ct = &r->c[r->nc++];
            ct->t = k + 1, ct->pct = ev->damage, ct->kb = ev->knockback, ct->lang = ev->launch_angle;
            r->total_pct += ev->damage;
            s32 ae = last_hit_atk >= 0 ? last_hit_atk : ev->attacker, sl = last_hit_slot;
            memset(&ct->hb, 0, sizeof ct->hb);
            if (ae >= 0 && ae < w->nentities && sl >= 0 && sl < SM_HITBOXES) {
                if (w->entities[ae].hit.hb[sl].state != SM_HB_OFF) hb_info(&w->entities[ae], sl, &ct->hb);
                else {
                    Entity tmp = s_prev_ent[ae];
                    memcpy(tmp.hit.hb, s_prev_hb[ae], sizeof tmp.hit.hb);
                    hb_info(&tmp, sl, &ct->hb);
                }
            } else {
                ct->hb.angle = ev->angle;
            }
            if (ae >= 0 && ae < w->nentities && ae != ai && (w->entities[ae].kind != SM_KIND_FIGHTER || s_prev_ent[ae].kind != SM_KIND_FIGHTER)) ct->hb.art = 1, r->article = true;
            last_hit_atk = last_hit_slot = -1;
        }
        if (end_at >= 0 && k >= end_at + TAIL_TICKS) break;
        // nothing of the fighter's left in play after its move: done
        if (end_at >= 0 && k >= end_at + 4) {
            bool left = false;
            for (s32 i = 0; i < w->nentities; i++)
                if (i != ai && mine(w, i) && w->entities[i].kind != SM_KIND_FIGHTER) left = true;
            if (!left) break;
        }
    }
    r->len = end_at >= 0 ? end_at : CAP_TICKS + busy_until;
    return true;
}

// --- JSON out ---------------------------------------------------------------------------------------------------

static void jstr(const char *s)
{
    putchar('"');
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') putchar('\\');
        if ((unsigned char)*s >= 0x20) putchar(*s);
    }
    putchar('"');
}

static void hb_json(const HbInfo *h)
{
    printf("{\"dmg\":%.2f,\"kbg\":%.1f,\"bkb\":%.1f,\"wkb\":%.1f,\"angle\":%d,\"el\":", (double)h->dmg, (double)h->kbg, (double)h->bkb, (double)h->wkb, h->angle);
    jstr(h->el);
    printf(",\"sound\":%u,\"rehit\":%u,\"art\":%s,\"score\":%.1f}", h->sound, h->rehit, h->art ? "true" : "false", (double)h->score);
}

static void status_json(const Run *r)
{
    printf("[");
    for (s32 i = 0; i < r->nst; i++) printf("%s[%d,%d,", i ? "," : "", r->st[i].t, r->st[i].id), jstr(r->st[i].name), printf("]");
    printf("]");
}

static void run_json(const Run *r)
{
    printf("{\"len\":%d,\"end\":\"%s\",\"entered\":%s,\"helpless\":%s,\"first\":%d,\"last\":%d,\"nactive\":%d,\"max_dmg\":%.2f,\"total\":%.2f,", r->len,
           split_class_name(r->end_class), r->entered ? "true" : "false", r->helpless ? "true" : "false", r->first_active, r->last_active, r->nactive,
           (double)r->max_dmg, (double)r->total_pct);
    printf("\"best\":");
    if (r->have_best) hb_json(&r->best);
    else printf("null");
    printf(",\"elems\":[");
    for (s32 i = 0; i < r->nelems; i++) printf("%s", i ? "," : ""), jstr(r->elems[i]);
    printf("],\"flags\":[");
    const char *sep = "";
#define FL(f) if (r->f) printf("%s\"" #f "\"", sep), sep = ","
    FL(article); FL(reflect); FL(absorb); FL(counter_shield); FL(grab); FL(transform); FL(invuln); FL(atk_damaged);
#undef FL
    printf("],\"dx\":%.1f,\"dy\":[%.1f,%.1f],\"hits\":[", (double)r->dx, (double)r->dy_min, (double)r->dy_max);
    for (s32 i = 0; i < r->nc; i++) {
        const Contact *c = &r->c[i];
        printf("%s{\"t\":%d,\"pct\":%.2f,\"kb\":%.1f,\"lang\":%.1f,\"hb\":", i ? "," : "", c->t, (double)c->pct, (double)c->kb, (double)c->lang);
        hb_json(&c->hb);
        printf("}");
    }
    printf("],\"status\":");
    status_json(r);
    printf("}");
}

// The sweep's measure: the strongest hitbox's damage the run made.
static f32 sweep_dmg(const Run *r)
{
    // (a projectile spawned on the dummy hits and ends inside one step: only its contact shows it)
    // (its hitboxes' damage; the percent dealt only when no hitbox of the run was seen between steps)
    f32 m = r->max_dmg;
    if (m > 0.0F) return m;
    for (s32 i = 0; i < r->nc; i++) m = r->c[i].pct > m ? r->c[i].pct : m;
    return m;
}

// Bisect the smallest x in (lo, hi] whose run reaches `target` (hi does, lo doesn't).
static s32 bisect(Spec sp, bool hold, s32 lo, s32 hi, f32 target, Run *tmp)
{
    while (hi - lo > 2) {
        s32 mid = (lo + hi) / 2;
        if (hold) sp.hold = mid;
        else sp.press2 = mid;
        if (do_run(&sp, tmp) && sweep_dmg(tmp) >= target - 0.01F) hi = mid;
        else lo = mid;
    }
    return hi;
}

static Run s_runs[4];

// What the move is, from another spacing's run: its strongest hitbox, elements and flags (not its hits or timing).
static void merge_data(Run *r, const Run *o)
{
    if (o->have_best && (!r->have_best || stronger(&o->best, &r->best))) r->best = o->best, r->have_best = true;
    if (o->max_dmg > r->max_dmg) r->max_dmg = o->max_dmg;
    for (s32 i = 0; i < o->nelems; i++) add_elem(r, o->elems[i]);
    r->article |= o->article, r->reflect |= o->reflect, r->absorb |= o->absorb, r->counter_shield |= o->counter_shield;
    r->grab |= o->grab, r->transform |= o->transform, r->invuln |= o->invuln;
    if (r->first_active < 0) r->first_active = o->first_active, r->last_active = o->last_active, r->nactive = o->nactive;
}


static void special(s32 dir, bool air, bool sweep)
{
    Run *base = &s_runs[0], *alt = &s_runs[1], *tmp = &s_runs[2];
    Spec sp = { .dir = dir, .air = air, .hold = 2 };
    if (!do_run(&sp, base)) {
        printf("{\"type\":\"special\",\"game\":\"%s\",\"fighter\":\"%s\",\"special\":\"%c\",\"air\":%s,\"error\":\"place\"}\n", AD->name, s_fighter, kSpName[dir],
               air ? "true" : "false");
        return;
    }
    // three spacings: the run that dealt the most is the table's (its hits and timing); the move's data is all three's
    for (s32 di = DI_CLOSE; di <= DI_FAR; di++) {
        Spec ds = sp;
        ds.dist = di;
        if (!do_run(&ds, alt)) continue;
        merge_data(base, alt);
        if (alt->total_pct > base->total_pct + 0.01F || (alt->nc > base->nc && alt->total_pct >= base->total_pct - 0.01F)) {
            Run keep = *base;
            *base = *alt;
            merge_data(base, &keep);
            sp.dist = di;
        }
    }
    printf("{\"type\":\"special\",\"game\":\"%s\",\"fighter\":\"%s\",\"kind_id\":%d,\"dummy\":\"%s\",\"special\":\"%c\",\"air\":%s,\"dist\":\"%s\",\"base\":", AD->name, s_fighter,
           s_kind[0], s_dummy, kSpName[dir], air ? "true" : "false", kDistName[sp.dist]);
    run_json(base);
    // a move that throws something: the sweeps from far, where its hitboxes show between steps (one spawned on the dummy
    // hits and ends inside a step)
    if (base->article) sp.dist = DI_FAR;
    printf(",\"sweep_dist\":\"%s\"", kDistName[sp.dist]);
    if (sweep && base->entered) {
        static const s32 kHold[] = { 20, 45, 90, 150, 240 };
        static const s32 kPress[] = { 12, 30, 60, 100, 160 };
        f32 hd[6], pd[6];
        printf(",\"hold\":[[2,%.2f,%.2f,%d,%d]", (double)sweep_dmg(base), (double)base->total_pct, base->len, base->nc);
        hd[0] = sweep_dmg(base);
        for (s32 i = 0; i < 5; i++) {
            Spec h = sp;
            h.hold = kHold[i];
            if (!do_run(&h, tmp)) { hd[i + 1] = -1; continue; }
            hd[i + 1] = sweep_dmg(tmp);
            printf(",[%d,%.2f,%.2f,%d,%d,%d,%d,%d,", kHold[i], (double)hd[i + 1], (double)tmp->total_pct, tmp->len, tmp->nc, tmp->status_hold_mid, tmp->status_hold_end,
                   tmp->busy_release ? 1 : 0);
            status_json(tmp);
            printf(",");
            if (tmp->have_best) hb_json(&tmp->best);
            else printf("null");
            printf("]");
        }
        printf("],\"press\":[");
        for (s32 i = 0; i < 5; i++) {
            Spec p = sp;
            p.press2 = kPress[i];
            if (!do_run(&p, tmp)) { pd[i] = -1; continue; }
            pd[i] = sweep_dmg(tmp);
            printf("%s[%d,%.2f,%.2f,%d,%d,", i ? "," : "", kPress[i], (double)pd[i], (double)tmp->total_pct, tmp->len, tmp->nc);
            status_json(tmp);
            printf(",");
            if (tmp->have_best) hb_json(&tmp->best);
            else printf("null");
            printf("]");
        }
        printf("]");
        // the shortest hold reaching the most damage (a charge's full time), to a couple of frames
        f32 hmax = hd[0];
        for (s32 i = 1; i < 6; i++) hmax = hd[i] > hmax ? hd[i] : hmax;
        if (hmax > hd[0] + 0.5F) {
            s32 i = 1;
            while (i < 6 && hd[i] < hmax - 0.01F) i++;
            s32 hi = i < 6 ? kHold[i - 1] : 240, lo = i >= 2 ? kHold[i - 2] : 2;
            printf(",\"full_hold\":%d", bisect(sp, true, lo, hi, hmax, tmp));
        }
        f32 pmax = pd[0], pmin = pd[0];
        for (s32 i = 1; i < 5; i++) pmax = pd[i] > pmax ? pd[i] : pmax, pmin = pd[i] >= 0 && pd[i] < pmin ? pd[i] : pmin;
        if (pmax > pmin + 0.5F) {
            s32 i = 0;
            while (i < 5 && pd[i] < pmax - 0.01F) i++;
            s32 hi = i < 5 ? kPress[i] : 160, lo = i >= 1 ? kPress[i - 1] : 2;
            printf(",\"full_press\":%d", bisect(sp, false, lo, hi, pmax, tmp));
        }
        Spec st = sp;
        st.store = 1;
        if (do_run(&st, tmp)) {
            // stored: the shield press ended the move (a free state soon after 70) and the shot fired at 135 is stronger than a
            // 30-frame charge's (tools/specials.py)
            s32 free_at = -1, fire_first = -1;
            for (s32 i = 0; i < tmp->nst; i++)
                if (tmp->st[i].t >= 70 && tmp->st[i].t < 90 && free_at < 0) free_at = tmp->st[i].t;
            fire_first = tmp->first_active;
            for (s32 i = 0; i < tmp->nc; i++)
                if (fire_first < 0 || tmp->c[i].t < fire_first) fire_first = tmp->c[i].t;
            printf(",\"store\":{\"after_shield\":%d,\"first\":%d,\"max_dmg\":%.2f,\"run\":", free_at, fire_first, (double)sweep_dmg(tmp));
            run_json(tmp);
            printf("}");
        }
    }
    if (!air && !base->have_best && !base->reflect && !base->article && !base->grab) {
        Spec cp = sp;
        cp.counter = true;
        if (do_run(&cp, tmp)) {
            printf(",\"counter\":");
            run_json(tmp);
        }
    }
    printf("}\n");
    fflush(stdout);
}

// --- setup ------------------------------------------------------------------------------------------------------

static s32 kind_of(s32 game, const char *f)
{
    switch (game) {
    case SM_GAME_MELEE: return melee_kind_from_name(f);
    case SM_GAME_BRAWL:
        if (!strcmp(f, "poketrainer")) f = "pokezenigame";
        for (s32 k = 0; k < BRAWL_NFIGHTERS; k++)
            if (!strcmp(kBrawlFighters[k].name, f)) return kBrawlFighters[k].kind;
        return -1;
    case SM_GAME_SSB64:
        for (s32 k = 0; k < SM_ARRAY_COUNT(kSSB64Chars); k++)
            if (!strcmp(kSSB64Chars[k].name, f)) return k;
        return -1;
    case SM_GAME_SM4SH:
        for (s32 k = 0; k < SM4SH_NKINDS_V117; k++)
            if (!strcmp(kSm4shKindNamesV117[k], f)) return k;
        return -1;
    case SM_GAME_ULTIMATE:
        for (s32 k = 0; k < ULT_NKINDS; k++)
            if (!strcmp(kUltKindNames[k], f)) return k;
        return -1;
    default: return -1;
    }
}

static s32 stage_of(s32 game, const char *name)
{
    static const char *const kSSB64GrNames[] = { "castle", "sector", "jungle", "zebes", "hyrule", "yoster", "pupupu", "yamabuki", "inishie" };
    switch (game) {
    case SM_GAME_SSB64:
        for (s32 i = 0; i < SM_ARRAY_COUNT(kSSB64GrNames); i++)
            if (!strcmp(kSSB64GrNames[i], name)) return SSB64_GR_CASTLE + i;
        return -1;
    case SM_GAME_MELEE:
        for (s32 i = 0; i < MATCH_MELEE_STAGES; i++)
            if (!strcmp(match_melee_stage(i), name)) return i;
        return -1;
    case SM_GAME_BRAWL:
        for (s32 i = 0; i < MATCH_BRAWL_STAGES; i++)
            if (!strcmp(match_brawl_stage(i), name)) return i;
        return -1;
    case SM_GAME_SM4SH:
        for (s32 i = 0; i < MATCH_SM4SH_STAGES; i++)
            if (!strcmp(match_sm4sh_stage(i), name)) return i;
        return -1;
    case SM_GAME_ULTIMATE:
        for (s32 i = 0; i < MATCH_ULT_STAGES; i++)
            if (!strcmp(match_ult_stage(i), name)) return i;
        return -1;
    default: return -1;
    }
}

static u32 mgame_of(s32 game)
{
    switch (game) {
    case SM_GAME_SSB64: return MGAME_SSB64;
    case SM_GAME_MELEE: return MGAME_MELEE;
    case SM_GAME_BRAWL: return MGAME_BRAWL;
    case SM_GAME_SM4SH: return MGAME_SM4SH;
    default: return MGAME_ULTIMATE;
    }
}

static const GameModule *module_of(s32 game)
{
    switch (game) {
    case SM_GAME_SSB64: return &kSSB64Game;
    case SM_GAME_MELEE: return &kMeleeGame;
    case SM_GAME_BRAWL: return &kBrawlGame;
    case SM_GAME_SM4SH: return &kSm4shGame;
    case SM_GAME_ULTIMATE: return &kUltGame;
    default: return NULL;
    }
}

static bool build_assets(s32 stage)
{
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = s_game;
    k.stage = stage;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    for (s32 p = 0; p < NPORTS; p++) {
        s32 kinds[SM_PLAYER_BODIES], nk = 0;
        kinds[nk++] = s_kind[p];
        const GameModule *gm = module_of(s_game);
        SmBodySpec b[SM_PLAYER_BODIES];
        u32 nb = gm && gm->bodies ? gm->bodies(s_kind[p], b, SM_PLAYER_BODIES - 1) : 0;
        for (u32 j = 0; j < nb; j++) kinds[nk++] = b[j].kind;
        for (s32 q = 0; q < nk; q++) {
            bool have = false;
            for (s32 j = 0; j < k.nchars; j++) have |= k.games[j] == s_game && k.kinds[j] == kinds[q];
            if (have || k.nchars >= MATCH_KEY_CHARS) continue;
            k.games[k.nchars] = s_game;
            k.kinds[k.nchars++] = kinds[q];
        }
    }
    char err[256];
    u64 hash = 0;
    double ms = 0;
    A = asset_cache_build_detached(&k, &hash, &ms, err, sizeof err);
    if (!A) fprintf(stderr, "smspecials: assets: %s\n", err);
    return A != NULL;
}

static bool start(void)
{
    sim_init(&S, A, 1, SM_MAX_ENTITIES);
    SimSlot slots[NPORTS];
    for (s32 p = 0; p < NPORTS; p++) {
        s32 chr = asset_char_for(A, s_game, s_kind[p]);
        if (chr < 0) return false;
        slots[p] = (SimSlot){ (CharId)chr, p };
    }
    if (!sim_start_match(&S, slots, NPORTS)) return false;
    sim_rules_enable(&S, 99);
    // the entrances played out: both fighters free on the floor
    SmPad pads[NPORTS];
    memset(pads, 0, sizeof pads);
    for (s32 t = 0; t < 600; t++) {
        sim_step_pads(&S, pads, NPORTS);
        const Entity *a = player_active_c(&S.world, 0), *b = player_active_c(&S.world, 1);
        if (t > 30 && a && b && split_class(&S.world, a) == SM_SC_WAIT && split_class(&S.world, b) == SM_SC_WAIT) break;
    }
    stage_info(&S.world);
    sim_save(&S, s_base);
    return true;
}

static volatile s32 s_alarm_dir = -1;
static void on_alarm(int sig)
{
    (void)sig;
    char b[128];
    int n = snprintf(b, sizeof b, "smspecials: HANG (%s special %c)\n", s_fighter, s_alarm_dir >= 0 ? kSpName[s_alarm_dir] : '?');
    write(2, b, (size_t)n);
    _exit(3);
}

int main(int argc, char **argv)
{
    GameDataPaths gp;
    memset(&gp, 0, sizeof gp);
    const char *game = NULL, *only = "nsud";
    bool sweep = true;
    snprintf(s_dummy, sizeof s_dummy, "mario");
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(&gp, argc, argv, &i)) continue;
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--game") && v) game = argv[++i];
        else if (!strcmp(a, "--p") && v) snprintf(s_fighter, sizeof s_fighter, "%s", argv[++i]);
        else if (!strcmp(a, "--dummy") && v) snprintf(s_dummy, sizeof s_dummy, "%s", argv[++i]);
        else if (!strcmp(a, "--only") && v) only = argv[++i];
        else if (!strcmp(a, "--no-sweep")) sweep = false;
        else {
            fprintf(stderr, "usage: smspecials " GAMEDATA_USAGE " --game GAME --p FIGHTER [--dummy FIGHTER] [--only nsud] [--no-sweep]\n");
            return 2;
        }
    }
    if (!game || !s_fighter[0]) return 2;
    for (s32 g = 1; g < SM_GAME_COUNT; g++)
        if (fuzz_adapter((GameId)g) && !strcmp(fuzz_adapter((GameId)g)->name, game)) s_game = g;
    AD = s_game ? fuzz_adapter((GameId)s_game) : NULL;
    if (!AD) return 2;
    s_kind[0] = kind_of(s_game, s_fighter);
    s_kind[1] = kind_of(s_game, s_dummy);
    if (s_kind[0] < 0 || s_kind[1] < 0) {
        fprintf(stderr, "smspecials: no %s fighter %s / %s\n", game, s_fighter, s_dummy);
        return 2;
    }
    s32 stage = stage_of(s_game, AD->default_stage);
    u32 want = 1u << mgame_of(s_game);
    if ((gamedata_open(&gp, want) & want) != want) {
        fprintf(stderr, "smspecials: SKIP (no game data for %s)\n", game);
        return 77;
    }
    if (stage < 0 || !build_assets(stage)) return 1;
    s_base = malloc(SIM_STATE_MAX);
    if (!start()) {
        fprintf(stderr, "smspecials: the match didn't start\n");
        return 1;
    }
#ifdef SIGALRM
    signal(SIGALRM, on_alarm);
#else
    (void)on_alarm;
#endif
    for (s32 d = 0; d < 4; d++) {
        if (!strchr(only, kSpName[d])) continue;
        s_alarm_dir = d;
        alarm(300);
        special(d, false, sweep);
        special(d, true, false);
    }
    alarm(0);
    return 0;
}
