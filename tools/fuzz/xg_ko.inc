// xg_ko.inc — smfuzz --ko-sweep: the KO sweep (docs/FUZZ.md "The KO sweep"). Included by smfuzz.c after xg_spawn.inc (its match setup);
// tools/ko_sweep.py writes the plan and reads the results.
//
// Each line of the plan is one KO of one fighter, in a match started as the session starts one (xg_spawn.inc sw_start, the stock rules
// at 3 stocks, the countdown):
//
//   ID STAGE_GAME:STAGE SEED KIND GAME:VICTIM@PORT GAME:ATTACKER@PORT [GAME:OTHER@PORT ...]
//
// Everybody is idle until a second after GO. Then the victim is KO'd by KIND:
//   side, bottom  put (sim_place_fighter) 40 canonical units past the right blast line / under the bottom one, in the air;
//   star, screen, top
//                 the attacker is put just left of the victim facing it, the victim at a percent and the attacker's up smash
//                 (the C-stick up; SSB64's attacker the stick up and A) launches it off the top. The percents climb a ladder
//                 (each try from a copy of the Sim before it) until the KO is the one asked: star and screen force each game's own
//                 top-KO lottery (the draws named "dead_up", answered through the Sim's oracle: SSB64's one draw, the others' screen
//                 then star), top leaves it to the game (Smash 4 and Ultimate blast a fast launch at the top line).
// Then nobody touches a pad until the victim is back in play (its game's revival over) and 120 ticks more, 2400 ticks at most.
// A KO fails a check when
//   noko         no KO came (the hit missed, or no percent of the ladder KO'd: coverage, not a stock bug)
//   kind         the KO isn't the kind asked (the game drew another, or the ladder's KOs all blasted: coverage)
//   stocks       the player lost other than one stock for it (Smash 4's star KO took a stock a tick, 2026-12-24)
//   out          the player was put out of the match (no stocks left: 3 at the start)
//   norevive     the fighter wasn't back in play by the end of the window
//   star_place   a star KO's flight didn't end in the background: its last place before it vanished not behind the stage (z under
//                -KO_STAR_DEPTH canonical units) or not above the stage's floor (y under the camera range's bottom)
// One line a KO: K <TAB> ID <TAB> PORT <TAB> GAME:VICTIM <TAB> checks or ok <TAB> the KO's kind, tick, percent, its flight's end and the detail.
// KOS_TRACE=1 prints the victim each tick from the hit (stderr).

#include "brawl_damage.h"
#include "sm4sh_hit.h"
#include "ult_work.h"

enum { KO_NOKO, KO_KIND, KO_STOCKS, KO_OUT, KO_NOREVIVE, KO_STAR_PLACE, KO_NCHECK };
static const char *const kKoCheck[KO_NCHECK] = { "noko", "kind", "stocks", "out", "norevive", "star_place" };
enum { KK_NONE, KK_SIDE, KK_BOTTOM, KK_TOP, KK_STAR, KK_SCREEN, KK_COUNT };
static const char *const kKoKind[KK_COUNT] = { "none", "side", "bottom", "top", "star", "screen" };
#define KO_STAR_DEPTH 100.0F   // canonical units behind the stage a star KO's flight must reach (SSB64's 15000 of its own: 500)

// The oracle that answers the top-KO lottery's draws (sm_world.c rng_gameplay "rng.dead_up"): star, the first draw high (no screen KO in
// any game: 131071 % 100 = 71, % 65536 = 65535) and the second 0 (the star); screen, every draw 0. Other points: no answer.
typedef struct KoOracle { OracleSource src; s32 want; u32 tick; s32 ent, n; } KoOracle;

static bool ko_oracle_get(OracleSource *src, s32 entity, const char *point, u32 tick, void *out, size_t size)
{
    KoOracle *o = (KoOracle *)src->user;
    if (strcmp(point, "rng.dead_up") || size != sizeof(u32) || (o->want != KK_STAR && o->want != KK_SCREEN)) return false;
    if (o->tick != tick || o->ent != entity) o->tick = tick, o->ent = entity, o->n = 0;
    const u32 v = o->want == KK_SCREEN ? 0u : o->n == 0 ? 131071u : 0u;
    o->n++;
    memcpy(out, &v, sizeof v);
    return true;
}

// The KO's kind from its game's own Dead state (each game's star and screen KOs), else from where it left the blast zone (its view).
static s32 ko_kind_of(World *w, Entity *e)
{
    s32 mode = 0;
    switch (e->game) {
    case SM_GAME_SSB64:
        return e->sm.id == SSB64_ST_DEADDOWN ? KK_BOTTOM : e->sm.id == SSB64_ST_DEADLEFTRIGHT ? KK_SIDE : e->sm.id == SSB64_ST_DEADUPSTAR ? KK_STAR
             : e->sm.id == SSB64_ST_DEADUPFALL ? KK_SCREEN : KK_NONE;
    case SM_GAME_MELEE:
        if (e->sm.id == MS_DEADDOWN) return KK_BOTTOM;
        if (e->sm.id == MS_DEADLEFT || e->sm.id == MS_DEADRIGHT) return KK_SIDE;
        if (e->sm.id == MS_DEADUP) return KK_TOP;
        if (e->sm.id == MS_DEADUPSTAR || e->sm.id == MS_DEADUPSTARICE) return KK_STAR;
        if (e->sm.id >= MS_DEADUPFALL && e->sm.id <= MS_DEADUPFALLHITCAMERAICE) return KK_SCREEN;
        break;
    case SM_GAME_BRAWL: mode = brawl_ext(e)->la_int[BRAWL_LA_DEAD_MODE]; break;
    case SM_GAME_SM4SH: mode = sm4sh_dead_mode(w, e); break;
    case SM_GAME_ULTIMATE: (void)ult_wk_get_int(ult_cext(e), 0x10000034u, &mode); break;   // (IW_INT_DEAD_MODE: 1 DEADUP_STAR, 2 DEADUP_FALL)
    default: break;
    }
    if (mode == 1) return KK_STAR;
    if (mode == 2) return KK_SCREEN;
    GameId was = sim_view_ent(w, e);
    const Stage *st = world_stage(w);
    const Vec3 p = e->posture.pos;
    s32 k = !st ? KK_NONE : p.x <= st->blast.left || p.x >= st->blast.right ? KK_SIDE : p.y <= st->blast.bottom ? KK_BOTTOM : p.y >= st->blast.top ? KK_TOP : KK_NONE;
    if (k == KK_NONE && st) {   // (the game put the KO point on a line: the nearest one)
        const f32 d[4] = { p.x - st->blast.left, st->blast.right - p.x, p.y - st->blast.bottom, st->blast.top - p.y };
        s32 m = 0;
        for (s32 i = 1; i < 4; i++)
            if (d[i] < d[m]) m = i;
        k = m < 2 ? KK_SIDE : m == 2 ? KK_BOTTOM : KK_TOP;
    }
    sim_view_as(w, was);
    return k;
}

// In the KO's flow: its game's Dead statuses (the split rules' class), or KO'd by the stock rules' hook.
static bool ko_dead(World *w, Entity *e)
{
    const GameModule *g = entity_game(w, e);
    return split_class(w, e) == SM_SC_DEAD || (g->ko && g->ko(w, e));
}

// In play again after a KO: not dead, not reviving (the revival platform left), a fighter.
static bool ko_back(World *w, Entity *e)
{
    if (!e || e->kind != SM_KIND_FIGHTER) return false;
    const GameModule *g = entity_game(w, e);
    return !ko_dead(w, e) && split_class(w, e) != SM_SC_REVIVE && !(g->reviving && g->reviving(w, e)) && !w->rules.out[e->fighter.port];
}

// The SSB64 star flight's and the others' visibility: a fighter its game no longer draws (the star's twinkle, Dead's end)
static bool ko_hidden(const Entity *e)
{
    if (e->game == SM_GAME_SSB64) return ((const SSB64Ext *)e->game_ext)->is_invisible != 0;
    return false;
}

typedef struct KoRun {
    s32 kind;             // KK_* of the KO, KK_NONE: none
    long hit, ko;         // the hit's tick (the place's), the KO's
    f32 pct;              // the victim's percent at the hit
    s32 lost, kos;        // stocks lost, KOs counted
    bool out, back;
    Vec3 end;             // canonical: the last place in the KO's flight while drawn
    f32 zmin, zmax;
    long back_tick;
} KoRun;

// The KO from the Sim as it stands (after GO, everybody idle): `kind` the request, `pct` the victim's percent, `v`/`atk` the players.
static void ko_try(Sim *s, const SwPlayer *v, const SwPlayer *atk, s32 kind, f32 pct, KoRun *r, bool trace)
{
    World *w = &s->world;
    memset(r, 0, sizeof *r);
    r->hit = r->ko = r->back_tick = -1;
    r->zmin = 1e9F, r->zmax = -1e9F;
    Entity *e = player_active(w, v->port);
    if (!e || e->kind != SM_KIND_FIGHTER) return;
    const f32 sv = sw_scale(w, e);
    GameId was = sim_view_ent(w, e);
    const Stage *st = world_stage(w);
    const StageRect blast = st->blast;
    sim_view_as(w, was);
    const s8 stocks0 = w->rules.stocks[v->port];
    const u16 kos0 = w->rules.kos[v->port];
    SmPad pads[SM_MAX_PORTS];
    memset(pads, 0, sizeof pads);
    const bool top = kind == KK_STAR || kind == KK_SCREEN || kind == KK_TOP;
    if (top) {
        Entity *a = player_active(w, atk->port);
        if (!a || a->kind != SM_KIND_FIGHTER) return;
        const f32 sa = sw_scale(w, a);
        const f32 vx = e->posture.pos.x;
        sim_place_fighter(s, v->port, vx, e->posture.pos.y + 5.0F / sv, -1);
        sim_place_fighter(s, atk->port, (vx * sv - 8.0F) / sa, (e->posture.pos.y * sv + 5.0F) / sa, 1);
        for (s32 i = 0; i < 30; i++) sim_step_pads(s, pads, SM_MAX_PORTS);
        e = player_active(w, v->port);
        if (!e || e->kind != SM_KIND_FIGHTER) return;
        e->fighter.percent = pct;
    } else {
        const f32 x = kind == KK_SIDE ? blast.right + 40.0F / sv : e->posture.pos.x, y = kind == KK_SIDE ? e->posture.pos.y + 40.0F / sv : blast.bottom - 40.0F / sv;
        sim_place_fighter(s, v->port, x, y, 1);
    }
    r->pct = e->fighter.percent;
    r->hit = (long)w->tick;
    KoOracle o = { { ko_oracle_get, NULL }, kind, ~0u, -1, 0 };
    o.src.user = &o;
    s->oracle = &o.src;
    const bool atk_ssb64 = atk->game == SM_GAME_SSB64;
    for (long t = 0; t < 2400; t++) {
        memset(pads, 0, sizeof pads);
        if (top && t < 3) {
            if (atk_ssb64) pads[atk->port].sy = 127, pads[atk->port].buttons = t == 0 ? PAD_A : 0;
            else pads[atk->port].cy = 127;
        }
        sim_step_pads(s, pads, SM_MAX_PORTS);
        e = player_active(w, v->port);
        if (!e) break;
        if (w->rules.out[v->port]) r->out = true;
        if (e->kind != SM_KIND_FIGHTER) continue;
        const GameModule *g = entity_game(w, e);
        const f32 sc = sw_scale(w, e);
        if (trace)
            fprintf(stderr, "kos %ld %s state %d pos (%.1f, %.1f, %.1f) pct %.0f stocks %d kos %u ko %d rev %d hidden %d\n", (long)w->tick, v->name, e->sm.id,
                    (double)(e->posture.pos.x * sc), (double)(e->posture.pos.y * sc), (double)(e->posture.pos.z * sc), (double)e->fighter.percent,
                    (int)w->rules.stocks[v->port], (unsigned)w->rules.kos[v->port], g->ko && g->ko(w, e), g->reviving && g->reviving(w, e), ko_hidden(e));
        const bool dead = (g->ko && g->ko(w, e)) || w->rules.kos[v->port] != kos0;
        if (r->ko < 0 && dead) r->ko = (long)w->tick, r->kind = ko_kind_of(w, e);
        if (r->ko >= 0 && r->back_tick < 0) {
            if (ko_back(w, e)) r->back_tick = (long)w->tick;
            else if (!ko_hidden(e) && ko_dead(w, e)) {
                r->end = (Vec3){ e->posture.pos.x * sc, e->posture.pos.y * sc, e->posture.pos.z * sc };
                if (r->end.z < r->zmin) r->zmin = r->end.z;
                if (r->end.z > r->zmax) r->zmax = r->end.z;
            }
        }
        if (r->ko < 0 && t > 400) break;   // (no KO from this hit)
        if (r->back_tick >= 0 && (long)w->tick >= r->back_tick + 120) break;
    }
    s->oracle = NULL;
    r->lost = stocks0 - w->rules.stocks[v->port];
    r->kos = w->rules.kos[v->port] - kos0;
    r->back = r->back_tick >= 0;
}

static bool ko_match(char *line)
{
    char *sv = NULL, *id = strtok_r(line, " \t\r\n", &sv), *stg = strtok_r(NULL, " \t\r\n", &sv), *sd = strtok_r(NULL, " \t\r\n", &sv),
         *kd = strtok_r(NULL, " \t\r\n", &sv);
    if (!id || !stg || !sd || !kd || id[0] == '#') return id == NULL || id[0] == '#';
    s32 sgame, sidx, kind = -1;
    char sname[64];
    if (!split_spec(stg, -1, &sgame, sname, sizeof sname) || (sidx = stage_of(sgame, sname)) < 0) return false;
    for (s32 k = KK_SIDE; k < KK_COUNT; k++)
        if (!strcmp(kd, kKoKind[k])) kind = k;
    if (kind < 0) return false;
    const u32 seed = (u32)strtoul(sd, NULL, 0);
    SwPlayer pl[SM_MAX_PORTS];
    s32 n = 0;
    if (!sw_players(&sv, pl, &n) || n < 2) return false;
    MatchAssets *a = NULL;
    Sim *s = sw_start(id, sgame, sidx, seed, pl, n, &a);
    if (!s) return true;
    World *w = &s->world;
    sim_rules_enable(s, 3);
    sim_countdown_enable(s);
    SmPad pads[SM_MAX_PORTS];
    memset(pads, 0, sizeof pads);
    for (long t = 0; t < 3000 && (w->go_tick == 0 || (long)w->tick < (long)w->go_tick + 60); t++) sim_step_pads(s, pads, SM_MAX_PORTS);
    const bool trace = getenv("KOS_TRACE") != NULL;
    static const f32 kLadder[] = { 90.0F, 130.0F, 170.0F, 220.0F, 280.0F, 350.0F, 450.0F, 600.0F, 800.0F, 999.0F };
    const bool top = kind == KK_STAR || kind == KK_SCREEN || kind == KK_TOP;
    Sim *snap = malloc(sizeof *snap);
    *snap = *s;
    KoRun r, best;
    memset(&best, 0, sizeof best);
    best.ko = -1;
    s32 tries = 0;
    for (u32 i = 0; i < (top ? sizeof kLadder / sizeof kLadder[0] : 1u); i++) {
        if (i) *s = *snap;
        tries++;
        ko_try(s, &pl[0], &pl[1], kind, top ? kLadder[i] : 0.0F, &r, trace);
        // (the first KO kept; the first of the kind asked wins: top, any KO off the top)
        const bool want = r.ko >= 0 && (r.kind == kind || (kind == KK_TOP && (r.kind == KK_TOP || r.kind == KK_STAR || r.kind == KK_SCREEN)));
        if (best.ko < 0 || want) best = r;
        if (want) break;
    }
    free(snap);
    u32 fail = 0;
    char what[256] = "";
    if (best.ko < 0) fail |= 1u << KO_NOKO;
    else {
        if (!(best.kind == kind || (kind == KK_TOP && (best.kind == KK_TOP || best.kind == KK_STAR || best.kind == KK_SCREEN)))) fail |= 1u << KO_KIND;
        if (best.lost != 1 || best.kos != 1) fail |= 1u << KO_STOCKS;
        if (best.out) fail |= 1u << KO_OUT;
        if (!best.back) fail |= 1u << KO_NOREVIVE;
        if (best.kind == KK_STAR) {
            Entity *e = player_active(w, pl[0].port);
            f32 floor_y = 0.0F;
            if (e) {
                GameId was = sim_view_ent(w, e);
                floor_y = world_stage(w)->camera.bottom * sw_scale(w, e);
                sim_view_as(w, was);
            }
            if (best.end.z > -KO_STAR_DEPTH || best.end.y < floor_y) fail |= 1u << KO_STAR_PLACE;
        }
    }
    snprintf(what, sizeof what, "%s at %ld (+%ld) %.0f%%, lost %d stocks, %d KOs, back at %+ld, flight end (%.0f, %.0f, %.0f) z %.0f..%.0f, %d tries", kKoKind[best.kind],
             best.ko, best.ko - best.hit, (double)best.pct, (int)best.lost, (int)best.kos, best.back ? best.back_tick - best.ko : -1L, (double)best.end.x,
             (double)best.end.y, (double)best.end.z, (double)(best.zmin < 1e8F ? best.zmin : 0.0F), (double)(best.zmax > -1e8F ? best.zmax : 0.0F), (int)tries);
    char checks[96] = "";
    for (s32 c = 0; c < KO_NCHECK; c++)
        if (fail >> c & 1u) snprintf(checks + strlen(checks), sizeof checks - strlen(checks), "%s%s", checks[0] ? "," : "", kKoCheck[c]);
    printf("K\t%s\t%d\t%s\t%s\t%s\n", id, pl[0].port, pl[0].name, checks[0] ? checks : "ok", what);
    fflush(stdout);
    sw_free(s, a);
    return true;
}

static int ko_sweep_main(int argc, char **argv, GameDataPaths *gp)
{
    const char *plan = NULL;
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(gp, argc, argv, &i)) continue;
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--ko-sweep") && v) plan = argv[++i];
        else return fprintf(stderr, "smfuzz --ko-sweep: unknown %s\n", a), 2;
    }
    FILE *f = !strcmp(plan, "-") ? stdin : fopen(plan, "r");
    if (!f) return fprintf(stderr, "smfuzz: --ko-sweep: can't read %s\n", plan), 2;
    u32 want = 0;
    char line[1024];
    long nlines = 0;
    char **lines = NULL;
    while (fgets(line, sizeof line, f)) {
        lines = realloc(lines, sizeof *lines * (size_t)(nlines + 1));
        lines[nlines++] = strdup(line);
        for (char *c = line; (c = strchr(c, ':')) != NULL; c++) {
            char *b = c;
            while (b > line && b[-1] != ' ' && b[-1] != '\t') b--;
            char gname[16];
            snprintf(gname, sizeof gname, "%.*s", (int)(c - b), b);
            const s32 g = game_by_name(gname);
            if (g > 0) want |= 1u << mgame_of(g);
        }
    }
    if (f != stdin) fclose(f);
    if ((gamedata_open(gp, want) & want) != want) {
        fprintf(stderr, "smfuzz: SKIP (no game data for one of the plan's games)\n");
        return 77;
    }
    int bad = 0;
    for (long i = 0; i < nlines; i++) {
        char copy[1024];
        snprintf(copy, sizeof copy, "%s", lines[i]);
        if (!ko_match(copy)) fprintf(stderr, "smfuzz --ko-sweep: line %ld doesn't parse: %s", i + 1, lines[i]), bad = 2;
        free(lines[i]);
    }
    free(lines);
    return bad;
}
