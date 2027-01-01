// xg_spawn.inc — smfuzz --spawn-sweep: the match-start sweep (docs/FUZZ.md "The match-start sweep"). Included by smfuzz.c;
// tools/spawn_sweep.py writes the plan and reads the results.
//
// Each line of the plan (a file, or - for stdin) is one match, started as the session starts one (sim_start_match,
// sim_rules_enable, sim_countdown_enable: the stage's game's start points and facings, the entrances, the countdown):
//
//   ID STAGE_GAME:STAGE SEED GAME:FIGHTER@PORT [GAME:FIGHTER@PORT ...]
//
// Every player is idle (no input) from the first tick to TICKS after GO (--after, 300). A player fails a check when
//   nofloor      no floor of the stage within 60 canonical units under its start point
//   ko           it lost a stock, or its game's KO check has it (the whole window, the entrance too)
//   damage       its percent rose above 0
//   fell         after its entrance, more than 20 canonical units under its start
//   launched     after its entrance, more than 50 canonical units over its start
//   airborne     not on the ground at the end of the window
//   load_fail    the match's assets didn't build or a fighter couldn't spawn (the pick isn't playable here)
// One line a player: R <TAB> ID <TAB> PORT <TAB> GAME:FIGHTER <TAB> checks (comma-separated) or ok <TAB> the detail.
// SPW_TRACE=PORT prints that player's active body each tick (stderr).

enum { SW_NOFLOOR, SW_KO, SW_DAMAGE, SW_FELL, SW_LAUNCHED, SW_AIRBORNE, SW_LOAD_FAIL, SW_COUNT };
static const char *const kSwName[SW_COUNT] = { "nofloor", "ko", "damage", "fell", "launched", "airborne", "load_fail" };

typedef struct SwPlayer {
    s32 port, game, kind;
    char name[48];
    u32 fail;
    f32 x0, y0;       // the start, canonical
    f32 ylo, yhi;     // after the entrance, canonical
    long ko_tick, entry_end;
    char what[160];
} SwPlayer;

static f32 sw_scale(const World *w, const Entity *e) { return sm_game_scale(world_assets(w), e->game, w->rules.xg_size); }

// A floor of the stage within `range` canonical units under p (the body's own view)?
static bool sw_floor_under(World *w, const Entity *e, Vec2 p, f32 range)
{
    GameId was = sim_view_ent(w, e);
    const f32 sc = sw_scale(w, e);
    f32 d = 0.0F;
    s32 line = env_floor_below(w, (Vec2){ p.x, p.y + 1.0F / sc }, &d);
    sim_view_as(w, was);
    return line >= 0 && -d * sc <= range + 1.0F;
}

static void sw_report(const char *id, const SwPlayer *pl, s32 n)
{
    for (s32 i = 0; i < n; i++) {
        char checks[96] = "";
        for (s32 c = 0; c < SW_COUNT; c++)
            if (pl[i].fail >> c & 1u) snprintf(checks + strlen(checks), sizeof checks - strlen(checks), "%s%s", checks[0] ? "," : "", kSwName[c]);
        printf("R\t%s\t%d\t%s\t%s\tstart (%.1f, %.1f) after entry y %.1f..%.1f%s\n", id, pl[i].port, pl[i].name, checks[0] ? checks : "ok", (double)pl[i].x0,
               (double)pl[i].y0, (double)pl[i].ylo, (double)pl[i].yhi, pl[i].what);
    }
    fflush(stdout);
}

static void sw_fail_all(const char *id, SwPlayer *pl, s32 n, const char *why)
{
    for (s32 i = 0; i < n; i++) pl[i].fail = 1u << SW_LOAD_FAIL, snprintf(pl[i].what, sizeof pl[i].what, " %s", why);
    sw_report(id, pl, n);
}

// The players of a plan line's rest (GAME:FIGHTER@PORT tokens, strtok_r's state `sv`) into pl; false when one doesn't parse.
static bool sw_players(char **sv, SwPlayer *pl, s32 *n)
{
    *n = 0;
    memset(pl, 0, sizeof *pl * SM_MAX_PORTS);
    for (char *tk; (tk = strtok_r(NULL, " \t\r\n", sv)) && *n < SM_MAX_PORTS;) {
        char *at = strrchr(tk, '@'), nm[40];
        if (!at) return false;
        *at = 0;
        SwPlayer *p = &pl[*n];
        p->port = atoi(at + 1);
        if (!split_spec(tk, -1, &p->game, nm, sizeof nm) || p->port < 0 || p->port >= SM_MAX_PORTS) return false;
        snprintf(p->name, sizeof p->name, "%s", tk);
        p->kind = kind_of(p->game, nm);
        p->ko_tick = p->entry_end = -1;
        (*n)++;
    }
    return *n >= 1;
}

// A plan line's match, started as the session starts one (sim_start_match: the stage's game's start points and facings): its assets (as
// fsession_match_key builds them: each player's fighter and the other bodies its game gives it) and the Sim. NULL, every player reported
// load_fail, when it doesn't build; the caller frees both (sw_free).
static Sim *sw_start(const char *id, s32 sgame, s32 sidx, u32 seed, SwPlayer *pl, s32 n, MatchAssets **out)
{
    *out = NULL;
    for (s32 i = 0; i < n; i++)
        if (pl[i].kind < 0) return sw_fail_all(id, pl, n, "no such fighter"), NULL;
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = sgame, k.stage = sidx;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    for (s32 i = 0; i < n; i++) {
        s32 kinds[SM_PLAYER_BODIES], nk = 0;
        kinds[nk++] = pl[i].kind;
        const GameModule *gm = module_of(pl[i].game);
        SmBodySpec b[SM_PLAYER_BODIES];
        u32 nb = gm && gm->bodies ? gm->bodies(kinds[0], b, SM_PLAYER_BODIES - 1) : 0;
        for (u32 j = 0; j < nb; j++) kinds[nk++] = b[j].kind;
        for (s32 j = 0; j < nk; j++) {
            bool have = false;
            for (s32 q = 0; q < k.nchars; q++) have |= k.games[q] == pl[i].game && k.kinds[q] == kinds[j];
            if (!have && k.nchars < MATCH_KEY_CHARS) k.games[k.nchars] = pl[i].game, k.kinds[k.nchars++] = kinds[j];
        }
    }
    char err[256];
    u64 hash = 0;
    double ms = 0;
    MatchAssets *a = asset_cache_build_detached(&k, &hash, &ms, err, sizeof err);
    if (!a) return sw_fail_all(id, pl, n, err), NULL;
    Sim *s = malloc(sizeof *s);
    sim_init(s, a, seed, SM_MAX_ENTITIES);
    SimSlot slots[SM_MAX_PORTS];
    s32 ns = 0;
    for (s32 i = 0; i < n; i++) {
        const s32 chr = asset_char_for(a, pl[i].game, pl[i].kind);
        if (chr >= 0) slots[ns++] = (SimSlot){ (CharId)chr, pl[i].port };
    }
    // (the session's order: its slots in port order)
    for (s32 i = 1; i < ns; i++)
        for (s32 j = i; j > 0 && slots[j - 1].port > slots[j].port; j--) {
            SimSlot t = slots[j];
            slots[j] = slots[j - 1], slots[j - 1] = t;
        }
    if (ns != n || !sim_start_match(s, slots, ns)) {
        sw_fail_all(id, pl, n, ns != n ? "a fighter isn't in the assets" : "the match didn't start");
        free(s);
        match_assets_free(a);
        free(a);
        return NULL;
    }
    *out = a;
    return s;
}

static void sw_free(Sim *s, MatchAssets *a)
{
    free(s);
    if (a) match_assets_free(a);
    free(a);
}

// One match of the plan; false when the line doesn't parse.
static bool sw_match(char *line, long after)
{
    char *sv = NULL, *id = strtok_r(line, " \t\r\n", &sv), *stg = strtok_r(NULL, " \t\r\n", &sv), *sd = strtok_r(NULL, " \t\r\n", &sv);
    if (!id || !stg || !sd || id[0] == '#') return id == NULL || id[0] == '#';
    s32 sgame, sidx;
    char sname[64];
    if (!split_spec(stg, -1, &sgame, sname, sizeof sname) || (sidx = stage_of(sgame, sname)) < 0) return false;
    const u32 seed = (u32)strtoul(sd, NULL, 0);
    SwPlayer pl[SM_MAX_PORTS];
    s32 n = 0;
    if (!sw_players(&sv, pl, &n)) return false;
    MatchAssets *a = NULL;
    Sim *s = sw_start(id, sgame, sidx, seed, pl, n, &a);
    if (!s) return true;
    World *w = &s->world;
    u16 kos0[SM_MAX_PORTS];
    for (s32 i = 0; i < n; i++) {
        SwPlayer *p = &pl[i];
        Entity *e = player_active(w, p->port);
        if (!e) {
            p->fail |= 1u << SW_LOAD_FAIL;
            continue;
        }
        const f32 sc = sw_scale(w, e);
        p->x0 = e->posture.pos.x * sc, p->y0 = e->posture.pos.y * sc;
        p->ylo = 1e9F, p->yhi = -1e9F;
        if (!sw_floor_under(w, e, (Vec2){ e->posture.pos.x, e->posture.pos.y }, 60.0F)) p->fail |= 1u << SW_NOFLOOR;
    }
    // (the start is where sim_start_match put each body; the entrances begin with the countdown)
    sim_rules_enable(s, 99);
    sim_countdown_enable(s);
    for (s32 i = 0; i < n; i++) kos0[pl[i].port] = w->rules.kos[pl[i].port];
    SmPad pads[SM_MAX_PORTS];
    memset(pads, 0, sizeof pads);
    const char *trv = getenv("SPW_TRACE");
    const s32 trp = trv ? atoi(trv) : -1;
    const long cap = 3000;
    for (long t = 0; t < cap && (w->go_tick == 0 || (long)w->tick < (long)w->go_tick + after); t++) {
        sim_step_pads(s, pads, SM_MAX_PORTS);
        for (u32 h = 0; trp >= 0 && h < (w->hitlog.n < SM_HIT_EVENTS ? w->hitlog.n : SM_HIT_EVENTS); h++) {   // (the tick's hits, traced)
            const HitEvent *ev = &w->hitlog.ev[h];
            const Entity *a = ev->attacker >= 0 && ev->attacker < w->nentities ? &w->entities[ev->attacker] : NULL;
            fprintf(stderr, "trace %ld hit kind %u attacker %d (kind %d game %d) victim %d\n", (long)w->tick, ev->kind, ev->attacker, a ? a->kind : -1,
                    a ? a->game : -1, ev->victim);
        }
        for (s32 i = 0; i < n; i++) {
            SwPlayer *p = &pl[i];
            const Entity *e = player_active_c(w, p->port);
            if (e && p->port == trp && e->kind != SM_KIND_FIGHTER)
                fprintf(stderr, "trace %ld p%d %s kind %d pos (%.2f, %.2f)\n", (long)w->tick, p->port, p->name, e->kind,
                        (double)(e->posture.pos.x * sw_scale(w, e)), (double)(e->posture.pos.y * sw_scale(w, e)));
            if (!e || e->kind != SM_KIND_FIGHTER || (p->fail >> SW_LOAD_FAIL & 1u)) continue;
            const GameModule *g = entity_game(w, e);
            const f32 sc = sw_scale(w, e);
            const f32 y = e->posture.pos.y * sc;
            if (p->port == trp)
                fprintf(stderr, "trace %ld p%d %s state %d pos (%.2f, %.2f) %s line %d pct %.1f kos %u entering %d\n", (long)w->tick, p->port, p->name,
                        e->sm.id, (double)(e->posture.pos.x * sc), (double)y, e->situation == SM_GROUND ? "ground" : "air", e->coll.floor_line, (double)e->fighter.percent,
                        (unsigned)w->rules.kos[p->port], sm_entering(w, e));
            if (p->ko_tick < 0 && (w->rules.kos[p->port] != kos0[p->port] || (g->ko && g->ko(w, e)))) {
                p->ko_tick = (long)w->tick;
                p->fail |= 1u << SW_KO;
                snprintf(p->what + strlen(p->what), sizeof p->what - strlen(p->what), "; KO at tick %ld (x %.1f y %.1f)", (long)w->tick,
                         (double)(e->posture.pos.x * sc), (double)y);
            }
            if (e->fighter.percent > 0.0F && !(p->fail >> SW_DAMAGE & 1u)) {
                p->fail |= 1u << SW_DAMAGE;
                snprintf(p->what + strlen(p->what), sizeof p->what - strlen(p->what), "; %.1f%% at tick %ld", (double)e->fighter.percent, (long)w->tick);
            }
            if (p->ko_tick >= 0 || (g->reviving && g->reviving(w, e))) continue;
            if (sm_entering(w, e)) continue;
            if (p->entry_end < 0) p->entry_end = (long)w->tick;
            if (y < p->ylo) p->ylo = y;
            if (y > p->yhi) p->yhi = y;
        }
    }
    for (s32 i = 0; i < n; i++) {
        SwPlayer *p = &pl[i];
        const Entity *e = player_active_c(w, p->port);
        if (p->fail >> SW_LOAD_FAIL & 1u) continue;
        if (p->entry_end < 0 && p->ko_tick < 0) snprintf(p->what + strlen(p->what), sizeof p->what - strlen(p->what), "; still entering at the end");
        if (p->ylo < p->y0 - 20.0F) p->fail |= 1u << SW_FELL;
        if (p->yhi > p->y0 + 50.0F) p->fail |= 1u << SW_LAUNCHED;
        if (p->ko_tick < 0 && e && e->kind == SM_KIND_FIGHTER && e->situation != SM_GROUND) p->fail |= 1u << SW_AIRBORNE;
        if (p->ylo > p->yhi) p->ylo = p->yhi = 0.0F;
    }
    sw_report(id, pl, n);
    sw_free(s, a);
    return true;
}

static int spawn_sweep_main(int argc, char **argv, GameDataPaths *gp)
{
    const char *plan = NULL;
    long after = 300;
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(gp, argc, argv, &i)) continue;
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--spawn-sweep") && v) plan = argv[++i];
        else if (!strcmp(a, "--after") && v) after = atol(argv[++i]);
        else return fprintf(stderr, "smfuzz --spawn-sweep: unknown %s\n", a), 2;
    }
    FILE *f = !strcmp(plan, "-") ? stdin : fopen(plan, "r");
    if (!f) return fprintf(stderr, "smfuzz: --spawn-sweep: can't read %s\n", plan), 2;
    // the games the plan names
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
        if (!sw_match(copy, after)) fprintf(stderr, "smfuzz --spawn-sweep: line %ld doesn't parse: %s", i + 1, lines[i]), bad = 2;
        free(lines[i]);
    }
    free(lines);
    return bad;
}
