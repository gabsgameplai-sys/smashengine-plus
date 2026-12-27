// frontend_ultimate_moveaudit — a per-move audit of Ultimate's fighters (research/ultimate/audit/): every move of a fighter run once
// against a standing copy of itself on the default stage through the Sim API, and what came of it written as one JSON line.
//
//   frontend_ultimate_moveaudit [--ult-arc ARC] [--all | --fighter NAME[,NAME..]] [--move NAME] [-o FILE] [-v]
//
// Without --all or --fighter: the cheap check ctest runs (Mario and Fox: every normal and throw starts and hits, and makes no
// missing-native call). --all: every playable fighter, the Miis with each of their three loadouts' specials (1111, 2222, 3333).
//
// The moves are moveaudit.h's (sm4sh_moveaudit.c has the list and what is recorded). Ultimate's own sources of the signals:
//   unbound      the missing-request audit (ult_audit.h), reset before each move: the natives a status function called that
//                are missing (its main faulted there) or bound to a no-op request; the lines on stderr (a status function
//                that faulted, "ult_lua: ... missing native ...")
//   articles     every generate request with what it made (ult_article_census_fn): requested ids, made ids
//   declared     the hitbox, grab and generate_article calls of the played motions' game scripts (the extracted ACMD)
//   root motion  the Trans curve (ult_trans_at) x the fighter's scale against its travel, as Smash 4's
//   hidden       VisibilityModule::set_whole(false) still on at the move's end (UltExt.vis_off)
// SKIP without data.arc. tools/dev/moveaudit.py turns the lines into the ranked list.
#include "fsession.h"
#include "gamedata.h"
#include "moveaudit.h"
#include "sm_mii.h"
#include "ult_acmd.h"
#include "ult_article.h"
#include "ult_audit.h"
#include "ult_fighters.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_lua.h"
#include "ult_pickel.h"
#include "ult_status.h"

#define T_MAX 600

static Manifest s_manifest;
static bool s_verbose;
static const char *s_move;
static MaCapture s_cap;
static char s_err[16384];

typedef struct Res {
    bool entered, ended, hit, ko, nan, hidden;
    s32 dur, t_enter, n_spawn, hb_ticks, art_hb_ticks, contacts, n_art, decl_hb, decl_grab, decl_gen, decl_common;
    s32 req_n, made_n;   // generate requests and the ones that made a weapon
    f32 dmg, exp_gx, act_gx, exp_ay, act_ay, max_y, min_y;
    s32 fx_unbound, snd_unbound;
    MaSet statuses, motions, req_art, made_art, unmade_art;
} Res;

// The audit's first sightings this move: the natives (missing / no-op requests) as text.
static char s_unbound[8192];
static size_t s_unbound_len;
static Res *s_res;

static void on_first(void *user, u32 cat, u32 cls, const char *fighter, u64 ctx, const char *name, u64 hash, const char *site)
{
    (void)user, (void)fighter, (void)ctx, (void)hash;
    if (!s_res) return;
    if (cat == UA_EFFECT && (cls == UA_UNBOUND || cls == UA_UNRESOLVED)) s_res->fx_unbound++;
    if (cat == UA_SOUND && (cls == UA_UNBOUND || cls == UA_UNRESOLVED)) s_res->snd_unbound++;
    bool keep = (cat == UA_NATIVE && cls == UA_UNBOUND) || (cat == UA_ARTICLE && cls == UA_UNBOUND) || (cat == UA_VISUAL && cls == UA_UNBOUND);
    if (!keep) return;
    int n = snprintf(s_unbound + s_unbound_len, sizeof s_unbound - s_unbound_len, "%s %s %s (%s)\n", ult_audit_cat_name(cat), ult_audit_cls_name(cls), name ? name : "?",
                     site ? site : "");
    if (n > 0 && s_unbound_len + (size_t)n < sizeof s_unbound) s_unbound_len += (size_t)n;
}

static void on_generate(const World *w, const Entity *owner, s32 article_id, const Entity *made)
{
    if (!s_res || owner->kind != SM_KIND_FIGHTER || owner->fighter.port != 0) return;
    s_res->req_n++;
    ma_set_add(&s_res->req_art, article_id);
    if (made) s_res->made_n++, ma_set_add(&s_res->made_art, article_id);
    else ma_set_add(&s_res->unmade_art, article_id);
}

static bool free_status(s32 s)
{
    return s == UST_WAIT || s == UST_WALK || s == UST_SQUAT_WAIT || s == UST_FALL || s == UST_FALL_AERIAL || s == UST_DASH || s == UST_RUN ||
           s == UST_RUN_BRAKE || s == UST_OTTOTTO || s == UST_OTTOTTO_WAIT || (s >= UST_CLIFF_CATCH_MOVE && s <= UST_CLIFF_WAIT);
}

// A status's name: the module's label, else the lua constant's (the fighter's own FIGHTER_<NAME>_STATUS_KIND_*, then the common
// FIGHTER_STATUS_KIND_*) without its prefix, else the number.
static const char *s_fighter = "";
static const char *status_name(s32 st, char *buf, size_t n)
{
    const char *l = ult_status_label(st);
    if (l && st <= UST_SPECIAL_LW) return l;   // (past the four specials the module's labels are Fox's and Steve's own numbers)
    char pre[64];
    snprintf(pre, sizeof pre, "FIGHTER_%s_STATUS_KIND_", s_fighter);
    for (char *q = pre + 8; *q && *q != '_'; q++)
        if (*q >= 'a' && *q <= 'z') *q = (char)(*q - 32);
    const char *c = ult_lua_cname(pre, (u32)st);
    if (c) return snprintf(buf, n, "%s", c + strlen(pre)), buf;
    c = ult_lua_cname("FIGHTER_STATUS_KIND_", (u32)st);
    if (c) return snprintf(buf, n, "%s", c + strlen("FIGHTER_STATUS_KIND_")), buf;
    if (l) return l;
    snprintf(buf, n, "%d", (int)st);
    return buf;
}

// A fighter's own status (past the common ones) whose name holds `word` (Mega Man's buster jab, Min Min's arms, Kirby's throws).
static bool own_named(s32 s, const char *word)
{
    char b[96];
    return s >= UST_SPECIAL_N && strstr(status_name(s, b, sizeof b), word) != NULL;
}

static bool move_status(const MaMove *m, s32 s)
{
    if (m->cls == MA_SPECIAL) return s >= UST_SPECIAL_N && s != UST_STANDBY && s != UST_ENTRY && s != UST_APPEAL;
    if (m->cls == MA_THROW) {   // (THROW_KIRBY 227: Kirby's, Meta Knight's, King K. Rool's, Charizard's jumping throws; the fighters' own)
        char b[96];
        // (Donkey Kong's forward throw is the Cargo Carry: SHOULDER_START / _WAIT hold the copy until another input, so the throw itself never comes in this run)
        return s == UST_THROW || strstr(status_name(s, b, sizeof b), "THROW") != NULL || (!strcmp(m->name, "fthrow") && strstr(status_name(s, b, sizeof b), "SHOULDER_START"));
    }
    const char *n = m->name;
    if (m->where == MA_GROUND && (own_named(s, "ATTACK") || own_named(s, "BUSTER") || own_named(s, "PUNCH"))) return true;
    if (!strcmp(n, "jab")) return s == UST_ATTACK || s == UST_ATTACK + 1;   // (ATTACK_100 0x28)
    if (!strcmp(n, "dash_attack")) return s == UST_ATTACK_DASH;
    if (!strcmp(n, "ftilt")) return s == UST_ATTACK_S3;
    if (!strcmp(n, "utilt")) return s == UST_ATTACK_HI3;
    if (!strcmp(n, "dtilt")) return s == UST_ATTACK_LW3;
    if (!strcmp(n, "fsmash")) return s >= UST_ATTACK_S4_START && s <= UST_ATTACK_S4;
    if (!strcmp(n, "usmash")) return s >= UST_ATTACK_HI4_START && s <= UST_ATTACK_HI4;
    if (!strcmp(n, "dsmash")) return s >= UST_ATTACK_LW4_START && s <= UST_ATTACK_LW4;
    return s == UST_ATTACK_AIR || own_named(s, "ATTACK") || own_named(s, "PUNCH");   // (Steve's own air down: 0x1EB..)
}

// Steve's swings run as an overlay on the movement status he's in (ult_pickel_attack_start): the jab, forward tilt and neutral air swing the sword, the up tilt
// the axe, the up air attack_air_hi_upper; the status stays WAIT / WALK / JUMP / FALL
static bool pickel_swing(const UltExt *x, const MaMove *m)
{
    if (x->pk_ov != PK_OV_ATTACK || m->cls != MA_NORMAL) return false;
    if (!strcmp(m->name, "uair")) return x->pk_atk == PK_ATK_AIR_HI;
    if (!strcmp(m->name, "utilt")) return x->pk_atk == PK_ATK_HI3;
    if (!strcmp(m->name, "jab") || !strcmp(m->name, "ftilt") || !strcmp(m->name, "nair")) return x->pk_atk == PK_ATK_S3;
    return false;
}

static void declared(World *w, const UltMotionDef *md, Res *r)
{
    if (!md || !md->game) return;
    const Script *sc = world_script(w, md->game);
    if (!sc) return;
    const UltLabels *names = ult_acmd_names();
    for (u32 pc = 0; pc < sc->nwords;) {
        u32 h = sc->words[pc], n = SM_SCRIPT_NARGS(h);
        if (SM_SCRIPT_OP(h) == SOP_GAME && n >= 2) {
            u32 cls = sc->words[pc + 1], crc = sc->words[pc + 2];
            // (ATTACK_ABS is the throw's or the catch's attack, used only on a caught fighter: Wario's Chomp; not a box that comes out)
            const char *hn = cls == ULT_SOP_HITBOX && names ? ult_label(names, (u64)crc) : NULL;
            if (cls == ULT_SOP_HITBOX && !(hn && strstr(hn, "ATTACK_ABS"))) r->decl_hb++;
            if (cls == ULT_SOP_GRAB) r->decl_grab++;
            if (cls == ULT_SOP_COMMON) r->decl_common++;
            if (cls == ULT_SOP_ARTICLE && names) {
                const char *nm = ult_label(names, (u64)crc);
                if (nm && strstr(nm, "generate_article")) r->decl_gen++;
            }
        }
        pc += 1 + n;
    }
}

static void run(Sim *sim, const u8 *base, const MaMove *m, Res *r)
{
    memset(r, 0, sizeof *r);
    r->min_y = 1e9F, r->max_y = -1e9F;
    r->t_enter = -1;
    s_unbound[0] = 0, s_unbound_len = 0;
    sim_load(sim, base);
    sim->nwarned = 0;
    ult_audit_reset();
    World *w = &sim->world;
    Entity *a = player_active(w, 0), *d = player_active(w, 1);
    if (m->where == MA_GRAB) d->posture.pos.x = d->posture.pos_prev.x = a->posture.pos.x + MA_GRAB_GAP;
    if (m->where == MA_AIR) d->posture.pos.x = d->posture.pos_prev.x = a->posture.pos.x + MA_AIR_GAP;
    if (!strcmp(m->name, "dash_attack")) d->posture.pos.x = d->posture.pos_prev.x = a->posture.pos.x + MA_DASH_GAP;
    f32 d0 = d->fighter.percent;
    u32 serial0 = w->spawn_serial;
    u32 seen[64];
    s32 nseen = 0;
    for (s32 i = 0; i < w->nentities; i++)
        if ((w->entities[i].kind == SM_KIND_ARTICLE || w->entities[i].kind == SM_KIND_ITEM) && nseen < 64) seen[nseen++] = w->entities[i].link.serial;
    s32 t_ref = -1, t_end = -1, m_prev = -1;
    f32 f_prev = 0.0F;
    Vec3 p_prev = a->posture.pos;
    f32 scale = ult_fp(w, a, "scale");
    const UltMotionDef *mds[32];
    s32 nmd = 0, st_prev = -1, cargo_a = 0;
    s_res = r;
    ma_capture_begin(&s_cap);
    for (s32 u = 0; u < T_MAX; u++) {
        SmPad pads[2];
        memset(pads, 0, sizeof pads);
        ma_pad(m, u, t_ref, &pads[0]);
        // Donkey Kong's forward throw is the cargo (SHOULDER_START / _WAIT, the fighter's own 490 / 491): its throw is A with the stick, which the cargo's
        // forward throw (THROW_F_F) is here (sp_donkey_cargo_bthrow throws back with A and the stick away)
        if (m->cls == MA_THROW && st_prev == 491 && cargo_a++ < 2) pads[0].buttons |= SM_PAD_A, pads[0].sx = m->sx, pads[0].sy = m->sy;
        sim_step_pads(sim, pads, 2);
        w = &sim->world;
        a = player_active(w, 0), d = player_active(w, 1);
        const UltExt *x = ult_cext(a);
        s32 st = x->status;
        st_prev = st;
        if (m->cls == MA_THROW && t_ref < 0 && st == UST_CATCH_WAIT) t_ref = u;
        if (m->where == MA_AIR && t_ref < 0 && a->situation == SM_AIR) t_ref = u;
        bool own = move_status(m, st) || pickel_swing(x, m);
        if (own && !r->entered) r->entered = true, r->t_enter = u;
        if (r->entered && t_end < 0 && !own && free_status(st) && u > r->t_enter) t_end = u, r->ended = true;
        bool in = r->entered && t_end < 0;
        if (in || (!r->entered && u >= 2))
            if (r->statuses.n == 0 || r->statuses.v[r->statuses.n - 1] != st) ma_set_add(&r->statuses, st);
        if (in || !r->entered) {   // (with the ones before it: the grab's, the jump's)
            ma_set_add(&r->motions, x->motion);
            // the declared boxes of the motion as the fighter on screen now plays it: a form swap (Pokemon Trainer, Pyra / Mythra) changes the motion
            // table under the same index, so the end of the run can't look it up
            const UltMotionDef *mdd = ult_motion_def(w, a, x->motion);
            bool seen_md = false;
            for (s32 k = 0; k < nmd && !seen_md; k++) seen_md = mds[k] == mdd;
            if (mdd && !seen_md && nmd < 32) mds[nmd++] = mdd, declared(w, mdd, r);
        }
        if (in) {
            r->dur++;
            for (u32 i = 0; i < SM_HITBOXES; i++)
                if (a->hit.hb[i].state != SM_HB_OFF) {
                    r->hb_ticks++;
                    break;
                }
            const UltMotionDef *md = ult_motion_def(w, a, x->motion);
            if (md && md->clip && x->motion == m_prev && x->frame > f_prev && (md->trans_end[2] != 0.0F || md->trans_end[1] != 0.0F)) {
                Vec3 t1 = ult_trans_at(w, a, x->motion, x->frame), t0 = ult_trans_at(w, a, x->motion, f_prev);
                f32 dx = (a->posture.pos.x - p_prev.x) * (f32)a->posture.facing, dy = a->posture.pos.y - p_prev.y;
                if (a->situation == SM_GROUND) r->exp_gx += (t1.z - t0.z) * scale, r->act_gx += dx;
                else r->exp_ay += (t1.y - t0.y) * scale, r->act_ay += dy;
            }
        }
        m_prev = x->motion, f_prev = x->frame, p_prev = a->posture.pos;
        bool art_hb = false;
        for (s32 i = 0; i < w->nentities; i++) {
            Entity *e = &w->entities[i];
            if (e->kind != SM_KIND_ARTICLE && e->kind != SM_KIND_ITEM) continue;
            if (e->link.freed || !ma_owned_by0(w, e)) continue;
            bool known = false;
            for (s32 k = 0; k < nseen && !known; k++) known = seen[k] == e->link.serial;
            if (!known) {
                if (nseen < 64) seen[nseen++] = e->link.serial;
                r->n_art++;
            }
            for (u32 h = 0; h < SM_HITBOXES && !art_hb; h++) art_hb = e->hit.hb[h].state != SM_HB_OFF;
        }
        if (art_hb && r->entered) r->art_hb_ticks++;
        for (u32 h = 0; h < w->hitlog.n; h++) {
            const HitEvent *ev = &w->hitlog.ev[h];
            if (ev->victim != (s32)(d - w->entities) || (!ma_port0(w, ev->owner) && !ma_port0(w, ev->attacker))) continue;
            if (ev->kind == SM_HEV_DAMAGE) r->hit = true;
            if (ev->kind == SM_HEV_HIT || ev->kind == SM_HEV_GRAB) r->contacts++;
        }
        if (!ma_finite3(a->posture.pos)) r->nan = true;
        if (a->posture.pos.y > r->max_y) r->max_y = a->posture.pos.y;
        if (a->posture.pos.y < r->min_y) r->min_y = a->posture.pos.y;
        if (st == UST_DEAD || st == UST_STANDBY || st == UST_REBIRTH) r->ko = true;
        if (s_verbose)
            printf("  %-10s %3d %04x %4d %4d | %-30s %3d m%-3d f%5.1f (%7.2f %7.2f) %s hb%d d%.1f\n", m->name, (int)u, pads[0].buttons, pads[0].sx, pads[0].sy,
                   status_name(st, (char[96]){ 0 }, 96), (int)st, (int)x->motion, (double)x->frame, (double)a->posture.pos.x,
                   (double)a->posture.pos.y, a->situation == SM_GROUND ? (x->vis_off ? "G hidden" : "G") : (x->vis_off ? "A hidden" : "A"), r->hb_ticks, (double)(d->fighter.percent - d0));
        if (s_verbose)
            printf("  %-10s     lr%+d | dummy %-24s lr%+d (%7.2f %7.2f)\n", "", (int)a->posture.facing, status_name(ult_cext(d)->status, (char[96]){ 0 }, 96), (int)d->posture.facing,
                   (double)d->posture.pos.x, (double)d->posture.pos.y);
        if (r->ko || r->nan) break;
        if (t_end >= 0 && u >= t_end + 60) break;
        if (!r->entered && u > 120) break;
    }
    ma_capture_end(&s_cap, s_err, sizeof s_err);
    s_res = NULL;
    w = &sim->world;
    a = player_active(w, 0);
    r->hidden = ult_cext(a)->vis_off != 0;
    r->dmg = player_active(w, 1)->fighter.percent - d0;
    if (r->dmg > 0.0F) r->hit = true;
    r->n_spawn = (s32)(w->spawn_serial - serial0);
}

static void emit(FILE *o, const char *fighter, const char *loadout, const MaMove *m, const Res *r)
{
    fprintf(o, "{\"game\":\"ultimate\",\"fighter\":\"%s\",\"loadout\":\"%s\",\"move\":\"%s\",\"cls\":%d,\"where\":%d", fighter, loadout, m->name, m->cls,
            m->where);
    s32 mcls = sm_mii_class(fighter);
    if (mcls >= 0 && m->cls == MA_SPECIAL) {   // (the Mii's move in this slot: the loadout's digit for it)
        fprintf(o, ",\"label\":");
        ma_json_str(o, sm_mii_move_name(mcls, m->slot, loadout[m->slot] - '1'));
    }
    fprintf(o, ",\"entered\":%d,\"ended\":%d,\"dur\":%d,\"hit\":%d,\"dmg\":%.2f,\"contacts\":%d,\"hb_ticks\":%d,\"art_hb_ticks\":%d", r->entered,
            r->ended, (int)r->dur, r->hit, (double)r->dmg, (int)r->contacts, (int)r->hb_ticks, (int)r->art_hb_ticks);
    fprintf(o, ",\"decl_hb\":%d,\"decl_grab\":%d,\"decl_gen\":%d,\"decl_common\":%d,\"req_n\":%d,\"made_n\":%d,\"req_art\":", (int)r->decl_hb, (int)r->decl_grab,
            (int)r->decl_gen, (int)r->decl_common, (int)r->req_n, (int)r->made_n);
    ma_json_set(o, &r->req_art, false);
    fprintf(o, ",\"made_art\":");
    ma_json_set(o, &r->made_art, false);
    fprintf(o, ",\"unmade_art\":[");
    for (s32 i = 0; i < r->unmade_art.n; i++) {
        char pre[64];
        snprintf(pre, sizeof pre, "FIGHTER_%s_GENERATE_ARTICLE_", fighter);
        for (char *q = pre + 8; *q && *q != '_'; q++)
            if (*q >= 'a' && *q <= 'z') *q = (char)(*q - 32);
        const char *cn = ult_lua_cname(pre, (u32)r->unmade_art.v[i]);
        char b[96];
        snprintf(b, sizeof b, "%d%s%s", (int)r->unmade_art.v[i], cn ? " " : "", cn ? cn + strlen(pre) : "");
        if (i) fputc(',', o);
        ma_json_str(o, b);
    }
    fprintf(o, "],\"n_spawn\":%d,\"n_art\":%d,\"exp_gx\":%.2f,\"act_gx\":%.2f,\"exp_ay\":%.2f,\"act_ay\":%.2f,\"min_y\":%.2f,\"max_y\":%.2f", (int)r->n_spawn,
            (int)r->n_art, (double)r->exp_gx, (double)r->act_gx, (double)r->exp_ay, (double)r->act_ay, (double)r->min_y, (double)r->max_y);
    fprintf(o, ",\"ko\":%d,\"nan\":%d,\"hidden\":%d,\"fx_unbound\":%d,\"snd_unbound\":%d,\"statuses\":[", r->ko, r->nan, r->hidden, (int)r->fx_unbound,
            (int)r->snd_unbound);
    for (s32 i = 0; i < r->statuses.n; i++) {
        char b[96];
        const char *sn = status_name(r->statuses.v[i], b, sizeof b);
        if (i) fputc(',', o);
        ma_json_str(o, sn);
    }
    fprintf(o, "],\"motions\":[");
    for (s32 i = 0; i < r->motions.n; i++) {
        const UltMotionDef *md = NULL;
        (void)md;
        fprintf(o, "%s%d", i ? "," : "", (int)r->motions.v[i]);
    }
    fprintf(o, "],\"err\":");
    // the audit's lines first, then stderr's
    static char both[sizeof s_unbound + sizeof s_err];
    snprintf(both, sizeof both, "%s%s", s_unbound, s_err);
    ma_json_lines(o, both);
    fprintf(o, "}\n");
}

static void charge_motions(FILE *o, const UltChar *ch)
{
    static const char *const kSlot[4] = { "n", "s", "hi", "lw" };
    static const char *const kSuf[] = { "hold", "loop", "charge", "hold_loop", "charge_loop", "max", "hold_max", "start_hold" };
    fprintf(o, ",\"charge_motions\":[");
    bool first = true;
    for (int s = 0; s < 4; s++)
        for (int air = 0; air < 2; air++)
            for (u32 k = 0; k < SM_ARRAY_COUNT(kSuf); k++) {
                char nm[48];
                snprintf(nm, sizeof nm, "special_%s%s_%s", air ? "air_" : "", kSlot[s], kSuf[k]);
                u64 h = ult_hash40(nm);
                for (u32 i = 0; i < ch->nmotions; i++)
                    if (ch->motions[i].kind == h) {
                        fprintf(o, "%s[\"%s\",%u]", first ? "" : ",", nm, i);
                        first = false;
                        break;
                    }
            }
    fprintf(o, "]");
}

static bool audit_fighter(FILE *o, const char *name, s32 kind, u8 loadout, bool specials_only, s32 *nmoves, s32 *cheap_bad)
{
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = SM_GAME_ULTIMATE;
    SmBodySpec bodies[SM_PLAYER_BODIES];
    u32 nb = ult_bodies(kind, bodies, SM_PLAYER_BODIES - 1);   // (the player's other bodies, as the frontend's key has them: Luma, Nana, the forms)
    k.nchars = 1 + (s32)nb;
    k.games[0] = SM_GAME_ULTIMATE;
    k.kinds[0] = kind;
    for (s32 q = 1; q < MATCH_KEY_CHARS; q++) k.kinds[q] = -1;
    for (u32 q = 0; q < nb && q + 1 < MATCH_KEY_CHARS; q++) k.kinds[q + 1] = bodies[q].kind, k.games[q + 1] = SM_GAME_ULTIMATE;
    AssetCache cache;
    asset_cache_init(&cache, true);
    AssetEntry *ae = asset_cache_get(&cache, &k, true);
    if (!ae) {
        fprintf(o, "{\"game\":\"ultimate\",\"fighter\":\"%s\",\"load_failed\":1}\n", name);
        asset_cache_free(&cache);
        return false;
    }
    static Sim sim;
    sim_init(&sim, ae->assets, 99, 8);
    sim_set_loadout(&sim, 0, loadout);
    sim_set_loadout(&sim, 1, loadout);
    CharId chr = (CharId)asset_char_for(ae->assets, SM_GAME_ULTIMATE, kind);
    const UltChar *ch = (const UltChar *)ae->assets->chars[chr];
    SimSlot slots[2] = { { chr, 0 }, { chr, 1 } };
    sim_start_match(&sim, slots, 2);
    SmPad idle[2];
    memset(idle, 0, sizeof idle);
    for (s32 u = 0; u < 30; u++) sim_step_pads(&sim, idle, 2);
    World *w = &sim.world;
    Entity *a = player_active(w, 0), *b = player_active(w, 1);
    a->posture.pos.x = a->posture.pos_prev.x = -20.0F, a->posture.facing = 1;
    b->posture.pos.x = b->posture.pos_prev.x = -20.0F + MA_GAP, b->posture.facing = -1;
    // (until both have stood in Wait for 5 ticks in a row: a fighter that turns to face its opponent by itself turns here and not in the moves. Ryu's and Ken's Wait reads
    // the opponent's side from the frame before (claim ult.playtest.place-turn-user), so right after the move above it still holds the side from the spawn places, and they
    // go into TURN_AUTO one tick later: the check must come after a step, never on the moved state alone)
    for (s32 u = 0, calm = 0; u < 240 && calm < 5; u++) {
        sim_step_pads(&sim, idle, 2);
        calm = ult_cext(player_active(w, 0))->status == UST_WAIT && ult_cext(player_active(w, 1))->status == UST_WAIT ? calm + 1 : 0;
    }
    size_t sz = sim_state_size(&sim);
    u8 *base = malloc(sz);
    sim_save(&sim, base);
    char ld[5];
    sm_loadout_digits(loadout, ld);
    s_fighter = name;
    fprintf(o, "{\"game\":\"ultimate\",\"fighter\":\"%s\",\"loadout\":\"%s\",\"header\":1", name, ld);
    charge_motions(o, ch);
    fprintf(o, "}\n");
    for (s32 i = 0; i < MA_NMOVES; i++) {
        const MaMove *m = &kMaMoves[i];
        if (specials_only && m->cls != MA_SPECIAL) continue;
        if (s_move && strcmp(s_move, m->name)) continue;
        Res r;
        run(&sim, base, m, &r);
        emit(o, name, ld, m, &r);
        (*nmoves)++;
        bool must_hit = ma_cheap_must_hit(m->name);
        if (cheap_bad && m->cls != MA_SPECIAL && (!r.entered || (must_hit && !r.hit) || r.nan || r.ko || s_err[0])) {
            printf("  %s %s: %s\n", name, m->name, !r.entered ? "never started" : must_hit && !r.hit ? "no hit" : r.nan ? "non-finite" : r.ko ? "KO" : s_err);
            (*cheap_bad)++;
        }
    }
    free(base);
    asset_cache_free(&cache);
    return true;
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    bool all = false;
    const char *only = NULL, *out = NULL;
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(&paths, argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--all")) all = true;
        else if (!strcmp(argv[i], "-v")) s_verbose = true;
        else if (!strcmp(argv[i], "--fighter") && i + 1 < argc) only = argv[++i];
        else if (!strcmp(argv[i], "--move") && i + 1 < argc) s_move = argv[++i];
        else if (!strcmp(argv[i], "-o") && i + 1 < argc) out = argv[++i];
    }
    bool cheap = !all && !only;
    u32 games = gamedata_open(&paths, 1u << MGAME_ULTIMATE);
    if (!(games & (1u << MGAME_ULTIMATE))) {
        printf("SKIP: no Ultimate data.arc\n");
        return 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) {
        printf("FAIL: manifest: %s\n", err);
        return 1;
    }
    FILE *o = out ? fopen(out, "w") : cheap ? fopen("/dev/null", "w") : stdout;
    if (!o) {
        printf("FAIL: cannot write %s\n", out);
        return 1;
    }
    ma_capture_init(&s_cap);
    ult_audit_enable(NULL);
    ult_audit_on_first(on_first, NULL);
    ult_article_census_fn = on_generate;
    s32 nf = 0, nmoves = 0, bad = 0;
    for (s32 kind = 0; kind < ULT_NKINDS; kind++) {
        const char *name = kUltKindNames[kind];
        s32 fi = manifest_find_kind(&s_manifest, MGAME_ULTIMATE, name);
        if (fi < 0 || !s_manifest.f[fi].playable || s_manifest.f[fi].status[MGAME_ULTIMATE] == MSTATUS_BROKEN) continue;
        if (cheap && strcmp(name, "mario") && strcmp(name, "fox")) continue;
        if (only) {   // (a whole name of the comma list)
            bool whole = false;
            for (const char *p = only; (p = strstr(p, name)); p++)
                whole |= (p == only || p[-1] == ',') && (p[strlen(name)] == 0 || p[strlen(name)] == ',');
            if (!whole) continue;
        }
        nf++;
        if (!audit_fighter(o, name, kind, 0, false, &nmoves, cheap ? &bad : NULL)) {
            bad++;
            continue;
        }
        if (sm_mii_class(name) >= 0 && !cheap)
            for (u8 v = 1; v < 3; v++) audit_fighter(o, name, kind, (u8)(v * 0x55), true, &nmoves, NULL);
        if (o == stdout) fflush(o);
        else if (out) fprintf(stderr, "%s done\n", name);
    }
    if (o != stdout) fclose(o);
    printf("%d fighters, %d moves%s", (int)nf, (int)nmoves, cheap ? "" : "\n");
    if (cheap) printf(", %d normals that never started, never hit or warned\n", (int)bad);
    return bad != 0;
}
