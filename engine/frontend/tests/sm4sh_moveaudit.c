// frontend_sm4sh_moveaudit — a per-move audit of Smash 4's fighters (research/sm4sh/audit/): every move of a fighter run once
// against a standing copy of itself on Final Destination through the Sim API, and what came of it written as one JSON line.
//
//   frontend_sm4sh_moveaudit [--sm4sh-wua WUA] [--all | --fighter NAME[,NAME..]] [--move NAME] [-o FILE] [-v]
//
// Without --all or --fighter: the cheap check ctest runs (Mario and Fox: every normal and throw starts, and hits; nothing of
// theirs warns). --all: every playable fighter, the Miis with each of their three loadouts' specials (1111, 2222, 3333).
//
// The moves are moveaudit.h's: jab, dash attack, tilts, smashes (C-stick), aerials (C-stick after a jump), the four throws on
// the grabbed copy, the four specials on the ground and in the air, and a tap and a long hold of the neutral, side and down
// specials (whether a held B charges). Per move, until the fighter is free again (+60 ticks for what it threw) or 600 ticks:
//   statuses / motions   entered, in order (the move's own statuses: entered = it reached one)
//   hit                  a damage event the fighter (or what it made) dealt the copy, and the copy's percent
//   hitboxes             ticks with one of the fighter's hitboxes on, and with one of its articles'; the hitbox, grab and
//                        GENERATE_ARTICLE commands the played motions' ACMD game scripts hold (conditional ones too)
//   articles             the articles it made (by article id) and the props' bits (Sm4shExt.mw.articles) it set
//   root motion          the Trans curve's travel over the ticks a played motion moved its TransN (size x Δz forward,
//                        x Δy up), on the ground and in the air apart, against the fighter's own travel over those ticks
//   watchdog             sm4sh_msc_approx_watchdog's cuts (wd_count; wd_long: after 300 frames)
//   errors               the lines the module wrote on stderr during the move (sm4sh_msc_sys.c's "not bound", an article
//                        "isn't loaded"): the sim's warned list is cleared before each move, so each move shows its own
//   ko / nan             a KO of the fighter, a non-finite position
// SKIP without the Smash 4 archive. tools/dev/moveaudit.py turns the lines into the ranked list.
#include "assetcache.h"
#include "gamedata.h"
#include "manifest.h"
#include "moveaudit.h"
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_motion.h"
#include "sm4sh_msc.h"
#include "sm4sh_script.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"
#include "sm_mii.h"

#define T_MAX 600

static bool s_verbose;
static const char *s_move;
static MaCapture s_cap;
static char s_err[16384];

typedef struct Res {
    bool entered, ended, hit, ko, nan;
    s32 dur, t_enter, n_spawn, hb_ticks, art_hb_ticks, contacts, n_art, wd, wd_long, decl_hb, decl_grab, decl_other;
    f32 dmg, exp_gx, act_gx, exp_ay, act_ay, max_y, min_y;
    u32 props;
    MaSet statuses, motions, decl_art, made_art;
} Res;

static bool free_status(s32 s)
{
    return s == S4ST_WAIT || s == S4ST_WALK || s == S4ST_SQUAT_WAIT || s == S4ST_FALL || s == S4ST_FALL_AERIAL || s == S4ST_DASH ||
           s == S4ST_RUN || s == S4ST_RUN_BRAKE || s == S4ST_OTTOTTO || s == S4ST_OTTOTTO_WAIT || (s >= S4ST_CLIFF_CATCH_MOVE && s <= S4ST_CLIFF_WAIT);
}

// Whether status s is the move's own.
static bool move_status(const Sm4shChar *ch, const MaMove *m, s32 s)
{
    if (ch->msc_own_lo && s >= ch->msc_own_lo && s <= ch->msc_own_hi) return true;
    if (m->cls == MA_SPECIAL) return s >= 0x152;
    if (m->cls == MA_THROW) return s == S4ST_THROW || s >= 0x152;   // (a throw of the fighter's own: Donkey Kong's cargo carry)
    const char *n = m->name;
    if (!strcmp(n, "jab")) return s == S4ST_ATTACK || s == S4ST_ATTACK_100;
    if (!strcmp(n, "dash_attack")) return s == S4ST_ATTACK_DASH;
    if (!strcmp(n, "ftilt")) return s == S4ST_ATTACK_S3;
    if (!strcmp(n, "utilt")) return s == S4ST_ATTACK_HI3;
    if (!strcmp(n, "dtilt")) return s == S4ST_ATTACK_LW3;
    if (!strcmp(n, "fsmash")) return s >= S4ST_ATTACK_S4_START && s <= S4ST_ATTACK_S4;
    if (!strcmp(n, "usmash")) return s >= S4ST_ATTACK_HI4_START && s <= S4ST_ATTACK_HI4;
    if (!strcmp(n, "dsmash")) return s >= S4ST_ATTACK_LW4_START && s <= S4ST_ATTACK_LW4;
    return s == S4ST_ATTACK_AIR || (ch->msc_own_air && s == ch->msc_own_air);
}

// The ACMD game script of a motion: its hitbox, grab and article commands.
static void declared(World *w, const Sm4shMotionDef *md, Res *r)
{
    if (!md || !md->game) return;
    const Script *sc = world_script(w, md->game);
    if (!sc) return;
    for (u32 pc = 0; pc < sc->nwords;) {
        u32 h = sc->words[pc], n = SM_SCRIPT_NARGS(h);
        if (SM_SCRIPT_OP(h) == SOP_GAME && n >= 3) {
            u32 cls = sc->words[pc + 1], op = sc->words[pc + 2];
            if (cls == SM4SH_SOP_HITBOX) r->decl_hb++;
            if (cls == SM4SH_SOP_GRAB) r->decl_grab++;
            if (cls == SM4SH_SOP_OTHER) r->decl_other++;
            if ((op == 0x23A9AC4Bu || op == 0x1D09E516u || op == 0x0A7BF1D4u) && n >= 4) ma_set_add(&r->decl_art, (s32)sc->words[pc + 4]);
        }
        pc += 1 + n;
    }
}

static void run(Sim *sim, const u8 *base, const Sm4shChar *ch, const MaMove *m, Res *r)
{
    memset(r, 0, sizeof *r);
    r->min_y = 1e9F, r->max_y = -1e9F;
    r->t_enter = -1;
    sim_load(sim, base);
    sim->nwarned = 0;
    World *w = &sim->world;
    Entity *a = player_active(w, 0), *d = player_active(w, 1);
    if (m->where == MA_GRAB) d->posture.pos.x = d->posture.pos_prev.x = a->posture.pos.x + MA_GRAB_GAP;
    f32 d0 = d->fighter.percent;
    u16 kos0 = w->rules.kos[0];
    u32 props0 = sm4sh_cext(a)->mw.articles;
    u32 seen[64];
    s32 nseen = 0;
    for (s32 i = 0; i < w->nentities; i++)
        if ((w->entities[i].kind == SM_KIND_ARTICLE || w->entities[i].kind == SM_KIND_ITEM) && nseen < 64) seen[nseen++] = w->entities[i].link.serial;
    if (m->where == MA_AIR) d->posture.pos.x = d->posture.pos_prev.x = a->posture.pos.x + MA_AIR_GAP;
    if (!strcmp(m->name, "dash_attack")) d->posture.pos.x = d->posture.pos_prev.x = a->posture.pos.x + MA_DASH_GAP;
    u32 serial0 = w->spawn_serial;
    s32 t_ref = -1, t_end = -1;
    s32 m_prev = -1;
    f32 f_prev = 0.0F;
    Vec3 p_prev = a->posture.pos;
    f32 size = sm4sh_fp(w, a, SM4SH_FP_SIZE);
    ma_capture_begin(&s_cap);
    for (s32 u = 0; u < T_MAX; u++) {
        SmPad pads[2];
        memset(pads, 0, sizeof pads);
        ma_pad(m, u, t_ref, &pads[0]);
        sim_step_pads(sim, pads, 2);
        w = &sim->world;
        a = player_active(w, 0), d = player_active(w, 1);
        const Sm4shExt *x = sm4sh_cext(a);
        s32 st = x->status;
        if (m->cls == MA_THROW && t_ref < 0 && st == S4ST_CATCH_WAIT) t_ref = u;
        if (m->where == MA_AIR && t_ref < 0 && a->situation == SM_AIR) t_ref = u;
        bool own = move_status(ch, m, st);
        if (own && !r->entered) r->entered = true, r->t_enter = u;
        if (r->entered && t_end < 0 && !own && free_status(st) && u > r->t_enter) t_end = u, r->ended = true;
        bool in = r->entered && t_end < 0;
        if (in || (!r->entered && u >= 2)) {
            if (r->statuses.n == 0 || r->statuses.v[r->statuses.n - 1] != st) ma_set_add(&r->statuses, st);
        }
        if (in || !r->entered) ma_set_add(&r->motions, x->motion);   // (with the ones before it: the grab's, the jump's)
        if (in) {
            r->dur++;
            for (u32 i = 0; i < SM_HITBOXES; i++)
                if (a->hit.hb[i].state != SM_HB_OFF) {
                    r->hb_ticks++;
                    break;
                }
            const Sm4shMotionDef *md = sm4sh_motion_def(w, a, x->motion);
            if (md && md->clip && x->motion == m_prev && x->frame > f_prev && (md->root_moves || md->trans_end[2] != 0.0F || md->trans_end[1] != 0.0F)) {
                Vec3 t1 = sm4sh_trans_at(w, a, x->motion, x->frame), t0 = sm4sh_trans_at(w, a, x->motion, f_prev);
                f32 dx = (a->posture.pos.x - p_prev.x) * (f32)a->posture.facing, dy = a->posture.pos.y - p_prev.y;
                if (a->situation == SM_GROUND) r->exp_gx += (t1.z - t0.z) * size, r->act_gx += dx;
                else r->exp_ay += (t1.y - t0.y) * size, r->act_ay += dy;
            }
        }
        m_prev = x->motion, f_prev = x->frame, p_prev = a->posture.pos;
        // what it made: new articles and items owned by the fighter (or by what it made)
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
                const Sm4shWeaponDef *wd = sm4sh_is_weapon(e) ? sm4sh_weapon_def(w, e) : NULL;
                ma_set_add(&r->made_art, wd ? wd->article : -1);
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
        if (w->rules.kos[0] != kos0) r->ko = true;
        if (s_verbose)
            printf("  %-10s %3d %04x %4d %4d | %-16s 0x%03x m%-3d f%5.1f (%7.2f %7.2f) %s hb%d d%.1f\n", m->name, (int)u, pads[0].buttons, pads[0].sx, pads[0].sy,
                   sm4sh_status_name(st) ? sm4sh_status_name(st) : "?", (unsigned)st, (int)x->motion, (double)x->frame, (double)a->posture.pos.x,
                   (double)a->posture.pos.y, a->situation == SM_GROUND ? "G" : "A", r->hb_ticks, (double)(d->fighter.percent - d0));
        if (r->ko || r->nan) break;
        if (t_end >= 0 && u >= t_end + 60) break;
        if (!r->entered && u > 120) break;   // (never started)
    }
    ma_capture_end(&s_cap, s_err, sizeof s_err);
    w = &sim->world;
    a = player_active(w, 0);
    const Sm4shExt *x = sm4sh_cext(a);
    r->wd = x->mw.wd_count;
    r->wd_long = x->mw.wd_long;
    r->dmg = player_active(w, 1)->fighter.percent - d0;
    if (r->dmg > 0.0F) r->hit = true;
    r->props = x->mw.articles & ~props0;
    r->n_spawn = (s32)(w->spawn_serial - serial0);   // (an article made and gone within one step is never seen alive: counted here)
    for (s32 i = 0; i < r->motions.n; i++) declared(w, sm4sh_motion_def(w, a, r->motions.v[i]), r);
}

static void emit(FILE *o, const char *fighter, const char *loadout, const MaMove *m, const Res *r)
{
    fprintf(o, "{\"game\":\"sm4sh\",\"fighter\":\"%s\",\"loadout\":\"%s\",\"move\":\"%s\",\"cls\":%d,\"where\":%d", fighter, loadout, m->name, m->cls,
            m->where);
    s32 mcls = sm_mii_class(fighter);
    if (mcls >= 0 && m->cls == MA_SPECIAL) {   // (the Mii's move in this slot: the loadout's digit for it)
        fprintf(o, ",\"label\":");
        ma_json_str(o, sm_mii_move_name(mcls, m->slot, loadout[m->slot] - '1'));
    }
    fprintf(o, ",\"entered\":%d,\"ended\":%d,\"dur\":%d,\"hit\":%d,\"dmg\":%.2f,\"contacts\":%d,\"hb_ticks\":%d,\"art_hb_ticks\":%d", r->entered,
            r->ended, (int)r->dur, r->hit, (double)r->dmg, (int)r->contacts, (int)r->hb_ticks, (int)r->art_hb_ticks);
    fprintf(o, ",\"decl_hb\":%d,\"decl_grab\":%d,\"decl_other\":%d,\"decl_art\":", (int)r->decl_hb, (int)r->decl_grab, (int)r->decl_other);
    ma_json_set(o, &r->decl_art, false);
    fprintf(o, ",\"made_art\":");
    ma_json_set(o, &r->made_art, false);
    fprintf(o, ",\"n_spawn\":%d,\"n_art\":%d,\"props\":%u,\"exp_gx\":%.2f,\"act_gx\":%.2f,\"exp_ay\":%.2f,\"act_ay\":%.2f,\"min_y\":%.2f,\"max_y\":%.2f", (int)r->n_spawn, (int)r->n_art,
            r->props, (double)r->exp_gx, (double)r->act_gx, (double)r->exp_ay, (double)r->act_ay, (double)r->min_y, (double)r->max_y);
    fprintf(o, ",\"wd\":%d,\"wd_long\":%d,\"ko\":%d,\"nan\":%d,\"statuses\":[", (int)r->wd, (int)r->wd_long, r->ko, r->nan);
    for (s32 i = 0; i < r->statuses.n; i++) {
        const char *sn = sm4sh_status_name(r->statuses.v[i]);
        char b[24];
        if (!sn) snprintf(b, sizeof b, "0x%x", (unsigned)r->statuses.v[i]), sn = b;
        if (i) fputc(',', o);
        ma_json_str(o, sn);
    }
    fprintf(o, "],\"motions\":");
    ma_json_set(o, &r->motions, false);
    fprintf(o, ",\"err\":");
    ma_json_lines(o, s_err);
    fprintf(o, "}\n");
}

// The fighter's motions whose names say they hold or loop a special (a charge or a hold): ["specialnhold", motion kind], ...
static void charge_motions(FILE *o, const Sm4shChar *ch)
{
    static const char *const kSlot[4] = { "n", "s", "hi", "lw" };
    static const char *const kSuf[] = { "hold", "loop", "charge", "holdloop", "chargeloop", "max", "holdmax" };
    fprintf(o, ",\"charge_motions\":[");
    bool first = true;
    for (int s = 0; s < 4; s++)
        for (int air = 0; air < 2; air++)
            for (u32 k = 0; k < SM_ARRAY_COUNT(kSuf); k++) {
                char nm[48];
                snprintf(nm, sizeof nm, "special%s%s%s", air ? "air" : "", kSlot[s], kSuf[k]);
                u32 h = sm4sh_crc32_lower(nm);
                for (u32 i = 0; i < ch->nmotions; i++)
                    if (ch->motions[i].hash == h) {
                        fprintf(o, "%s[\"%s\",%u]", first ? "" : ",", nm, i);
                        first = false;
                        break;
                    }
            }
    fprintf(o, "]");
}

// One fighter (one loadout): its base snapshot, then each move. Returns false when it could not be loaded.
static bool audit_fighter(FILE *o, const char *name, s32 kind, u8 loadout, bool specials_only, s32 *nmoves, s32 *cheap_bad)
{
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = SM_GAME_SM4SH;
    SmBodySpec bodies[SM_PLAYER_BODIES];
    u32 nb = sm4sh_bodies(kind, bodies, SM_PLAYER_BODIES - 1);   // (the player's other bodies, as the frontend's key has them: Luma, Nana, the forms)
    k.nchars = 1 + (s32)nb;
    k.games[0] = SM_GAME_SM4SH;
    k.kinds[0] = kind;
    for (s32 q = 1; q < MATCH_KEY_CHARS; q++) k.kinds[q] = -1;
    for (u32 q = 0; q < nb && q + 1 < MATCH_KEY_CHARS; q++) k.kinds[q + 1] = bodies[q].kind, k.games[q + 1] = SM_GAME_SM4SH;
    AssetCache cache;
    asset_cache_init(&cache, true);
    AssetEntry *e = asset_cache_get(&cache, &k, true);
    if (!e) {
        fprintf(o, "{\"game\":\"sm4sh\",\"fighter\":\"%s\",\"load_failed\":1}\n", name);
        asset_cache_free(&cache);
        return false;
    }
    CharId chr = (CharId)asset_char_for(e->assets, SM_GAME_SM4SH, kind);
    const Sm4shChar *ch = (const Sm4shChar *)e->assets->chars[chr];
    static Sim sim;
    sim_init(&sim, e->assets, 99, 4);
    sim_set_loadout(&sim, 0, loadout);
    sim_set_loadout(&sim, 1, loadout);
    SimSlot slots[2] = { { chr, 0 }, { chr, 1 } };
    sim_start_match(&sim, slots, 2);
    sim_rules_enable(&sim, 2);
    SmPad idle[2];
    memset(idle, 0, sizeof idle);
    for (s32 u = 0; u < 300 && sm4sh_cext(player_active(&sim.world, 0))->status != S4ST_WAIT; u++) sim_step_pads(&sim, idle, 2);
    for (s32 u = 0; u < 5; u++) sim_step_pads(&sim, idle, 2);
    World *w = &sim.world;
    Entity *a = player_active(w, 0), *b = player_active(w, 1);
    a->posture.pos.x = a->posture.pos_prev.x = -20.0F, a->posture.facing = 1;
    b->posture.pos.x = b->posture.pos_prev.x = -20.0F + MA_GAP, b->posture.facing = -1;
    for (s32 u = 0; u < 3; u++) sim_step_pads(&sim, idle, 2);
    size_t sz = sim_state_size(&sim);
    u8 *base = malloc(sz);
    sim_save(&sim, base);
    char ld[5];
    sm_loadout_digits(loadout, ld);
    fprintf(o, "{\"game\":\"sm4sh\",\"fighter\":\"%s\",\"loadout\":\"%s\",\"header\":1,\"msc_specials\":%u,\"nweapons\":%u", name, ld, ch->msc_specials,
            ch->nweapons);
    charge_motions(o, ch);
    fprintf(o, ",\"weapons\":[");
    for (u32 i = 0; i < ch->nweapons; i++) {
        fprintf(o, "%s{\"article\":%d,\"name\":", i ? "," : "", (int)ch->weapons[i].article);
        ma_json_str(o, ch->weapons[i].name);
        fprintf(o, ",\"sim\":%d}", ch->weapons[i].msc || ch->weapons[i].nmotions ? 1 : 0);
    }
    fprintf(o, "]}\n");
    for (s32 i = 0; i < MA_NMOVES; i++) {
        const MaMove *m = &kMaMoves[i];
        if (specials_only && m->cls != MA_SPECIAL) continue;
        if (s_move && strcmp(s_move, m->name)) continue;
        Res r;
        run(&sim, base, ch, m, &r);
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
        if (!strcmp(argv[i], "--fighter") && i + 1 < argc) only = argv[++i];
        else if (!strcmp(argv[i], "--move") && i + 1 < argc) s_move = argv[++i];
        else if (!strcmp(argv[i], "-o") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "--all")) all = true;
        else if (!strcmp(argv[i], "-v")) s_verbose = true;
    }
    bool cheap = !all && !only;
    u32 games = gamedata_open(&paths, 1u << MGAME_SM4SH);
    if (!(games & (1u << MGAME_SM4SH))) {
        printf("SKIP: no Smash 4 archive\n");
        return 0;
    }
    static Manifest man;
    char err[256];
    if (manifest_load(&man, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) {
        printf("FAIL: manifest: %s\n", err);
        return 1;
    }
    FILE *o = out ? fopen(out, "w") : cheap ? fopen("/dev/null", "w") : stdout;
    if (!o) {
        printf("FAIL: cannot write %s\n", out);
        return 1;
    }
    ma_capture_init(&s_cap);
    s32 nf = 0, nmoves = 0, bad = 0;
    for (s32 kind = 0; kind < SM4SH_NKINDS_V117; kind++) {
        const char *name = kSm4shKindNamesV117[kind];
        s32 fi = manifest_find_kind(&man, MGAME_SM4SH, name);
        if (fi < 0 || !man.f[fi].playable || man.f[fi].status[MGAME_SM4SH] == MSTATUS_BROKEN) continue;
        if (cheap ? strcmp(name, "mario") && strcmp(name, "fox") : only && !strstr(only, name)) continue;
        if (only) {   // (a whole name of the comma list, not a part of one: "mario" is not "drmario")
            bool whole = false;
            for (const char *p = only; (p = strstr(p, name)); p++)
                whole |= (p == only || p[-1] == ',') && (p[strlen(name)] == 0 || p[strlen(name)] == ',');
            if (!whole) continue;
        }
        nf++;
        bool mii = sm_mii_class(name) >= 0;
        if (!audit_fighter(o, name, kind, 0, false, &nmoves, cheap ? &bad : NULL)) {
            bad++;
            continue;
        }
        if (mii && !cheap)
            for (u8 v = 1; v < 3; v++) audit_fighter(o, name, kind, (u8)(v * 0x55), true, &nmoves, NULL);   // (2222, 3333)
        if (o == stdout) fflush(o);
        else if (out) fprintf(stderr, "%s done\n", name);
    }
    if (o != stdout) fclose(o);
    printf("%d fighters, %d moves%s", (int)nf, (int)nmoves, cheap ? "" : "\n");
    if (cheap) printf(", %d normals that never started, never hit or warned\n", (int)bad);
    return bad != 0;
}
