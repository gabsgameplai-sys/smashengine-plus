// hnh_spawn.inc — smfuzz --hnh-spawn: the Half n Half spawn sweep (docs/FUZZ.md §11 "The spawn sweep"). Included by smfuzz.c.
//
// Every stage of the named games as each half (side A against a reference stage on side B, then side B against it on A; with
// --self the stage on both halves too), each twice: four players idle at ports 0-3, homes A, B, A, B (as the session alternates
// them), then B, A, B, A (side A's players at the odd ports: their game's start points 1 and 3, mostly on the right, as a lone
// player in a match's second slot starts). Ports 0 and 1 are a Mario of each half's own stage game, ports 2 and 3 another
// game's (a body's units not its stage's); HS_PAIR=GAME:F+GAME:F gives every player that pair instead. For
// each match: the entry and TICKS idle ticks, then each player's active body put under its blast zone (a KO) and RESP ticks for
// the revival and the drop. A player fails a check when
//   spawn_out    its first body starts past the line (it wants the other half at tick 1)
//   spawn_nofloor no floor of its own stage under its start
//   entry_ko     it lost a stock in the idle ticks (swap_ko: after a swap; blast_ko: none)
//   launched     it went more than 50 canonical units over its start while idle
//   respawn_out  its revival point is past the line
//   respawn_nofloor no floor of its own stage under the revival point
//   respawn_ko   it lost another stock after the revival (the forced KO aside)
//   load_fail    the pair's assets didn't build (the stage isn't playable: not a spawn finding)
// One line a failing player, a matrix line a pair, and the totals by check at the end. Exit 1 when any check (load_fail
// aside) failed with --expect-clean.

#define HS_KO_GAP 120   // ticks between the players' KOs (the revivals one after another, as in a match)

typedef struct HsOpts {
    u32 games;        // bit per GameId: the stages swept
    s32 ref_game, ref_stage;
    bool self, expect_clean, quiet;
    long ticks, resp;
    s32 shard, nshards;
    char only[256];   // --only GAME:STAGE[,GAME:STAGE]: just these stages
} HsOpts;

enum { HS_SPAWN_OUT, HS_SPAWN_NOFLOOR, HS_ENTRY_KO, HS_LAUNCHED, HS_RESPAWN_OUT, HS_RESPAWN_NOFLOOR, HS_RESPAWN_KO, HS_LOAD_FAIL, HS_COUNT };
static const char *const kHsName[HS_COUNT] = { "spawn_out", "spawn_nofloor", "entry_ko", "launched", "respawn_out", "respawn_nofloor", "respawn_ko", "load_fail" };

static const char *hs_gname(s32 g) { return fuzz_adapter((GameId)g) ? fuzz_adapter((GameId)g)->name : "?"; }

static const char *hs_mario(s32 game) { (void)game; return "mario"; }

// The other game for ports 2 and 3 (a body whose units aren't its stage's).
static s32 hs_other(s32 g) { return g == SM_GAME_ULTIMATE ? SM_GAME_MELEE : g == SM_GAME_MELEE ? SM_GAME_SSB64 : SM_GAME_ULTIMATE; }

// Is there a floor of the body's own stage under its feet (within 60 canonical units)? Runs in its view.
static bool hs_floor_under(World *w, const Entity *e, Vec2 p, f32 range)
{
    s32 side = split_side_now(w);
    GameId was = sim_view_ent(w, e);
    f32 sc = split_scale(w, e->game), d = 0.0F;
    s32 line = env_floor_below(w, (Vec2){ p.x, p.y + 1.0F / sc }, &d);
    sim_view_as(w, was);
    split_side_as(w, side);
    return line >= 0 && -d * sc <= range + 1.0F;
}

static f32 hs_blast_bottom(World *w, const Entity *e)
{
    s32 side = split_side_now(w);
    GameId was = sim_view_ent(w, e);
    const Stage *st = world_stage(w);
    f32 b = st ? st->blast.bottom : -300.0F;
    sim_view_as(w, was);
    split_side_as(w, side);
    return b;
}

static bool hs_wrong_half(const World *w, const Entity *e, f32 x_native)
{
    const f32 x = x_native * split_scale(w, e->game);
    return e->side == 0 ? x > w->split.line + w->split.margin : x < w->split.line - w->split.margin;
}

// HS_TRACE=PORT: that player's active body each tick (stderr)
static void hs_trace(World *w, long t)
{
    const char *trv = getenv("HS_TRACE");
    const s32 trp = trv ? atoi(trv) : -1;
    if (trp < 0 || trp >= 4) return;
    const Entity *e = player_active_c(w, trp);
    if (!e) return;
    const f32 sc = split_scale(w, e->game);
    fprintf(stderr, "trace %ld p%d %s side %d kind %d class %s pos (%.2f, %.2f) prev (%.2f, %.2f) kos %u line %.1f\n", t, trp, hs_gname(e->game), e->side, e->kind,
            split_class_name(split_class(w, e)), (double)(e->posture.pos.x * sc), (double)(e->posture.pos.y * sc), (double)(e->posture.pos_prev.x * sc),
            (double)(e->posture.pos_prev.y * sc), (unsigned)w->rules.kos[trp], (double)w->split.line);
}

static f32 s_hs_line;   // the line at the match's start (the pair's report)
static s32 s_hs_flip;   // the homes flipped: side A's players at the odd ports (their game's start points 1 and 3)

typedef struct HsPlayer {
    u32 fail;          // bit per HS_*
    f32 x0, y0;        // the start, canonical
    f32 rx, ry;        // the revival point, canonical
    s32 side0, rside;
    char what[160];
} HsPlayer;

// One match: stage A (ga, sa) | stage B (gb, sb). Returns the failing checks' bits ORed; per player in pl.
static u32 hs_match(const HsOpts *o, s32 ga, s32 sa, s32 gb, s32 sb, HsPlayer pl[4])
{
    memset(pl, 0, sizeof(HsPlayer) * 4);
    s32 games[4][2], kinds[4][2];   // [port][side]: the body's game and kind
    for (s32 p = 0; p < 4; p++) {
        games[p][0] = p < 2 ? ga : hs_other(ga);   // (ports 0 and 1 a fighter of each half's own game, 2 and 3 another game's)
        games[p][1] = p < 2 ? gb : hs_other(gb);
        for (s32 sd = 0; sd < 2; sd++) kinds[p][sd] = kind_of(games[p][sd], hs_mario(games[p][sd]));
    }
    // HS_PAIR=GAME:F+GAME:F: every player that pair instead (the first pick on its home half, as the session places it)
    const char *pv = getenv("HS_PAIR");
    if (pv && strchr(pv, '+')) {
        char b[96], n0[32], n1[32];
        snprintf(b, sizeof b, "%s", pv);
        char *plus = strchr(b, '+');
        *plus = 0;
        s32 g0, g1;
        if (split_spec(b, -1, &g0, n0, sizeof n0) && split_spec(plus + 1, -1, &g1, n1, sizeof n1))
            for (s32 p = 0; p < 4; p++) {
                const s32 home = (p & 1) ^ s_hs_flip;
                games[p][home] = g0, kinds[p][home] = kind_of(g0, n0);
                games[p][1 - home] = g1, kinds[p][1 - home] = kind_of(g1, n1);
            }
    }
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = ga, k.stage = sa;
    k.split_stage_game = gb, k.split_stage = sb;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    for (s32 p = 0; p < 4; p++)
        for (s32 sd = 0; sd < 2; sd++) {
            const s32 g = games[p][sd], kd = kinds[p][sd];
            bool have = false;
            for (s32 j = 0; j < k.nchars; j++) have |= k.games[j] == g && k.kinds[j] == kd;
            if (!have && k.nchars < MATCH_KEY_CHARS) k.games[k.nchars] = g, k.kinds[k.nchars++] = kd;
        }
    char err[256];
    u64 hash = 0;
    double ms = 0;
    MatchAssets *a = asset_cache_build_detached(&k, &hash, &ms, err, sizeof err);
    if (!a) {
        for (s32 p = 0; p < 4; p++) pl[p].fail = 1u << HS_LOAD_FAIL, snprintf(pl[p].what, sizeof pl[p].what, "%s", err);
        return 1u << HS_LOAD_FAIL;
    }
    Sim *s = malloc(sizeof *s);
    sim_init(s, a, 1, SM_MAX_ENTITIES);
    SplitPlayer sp[4];
    for (s32 p = 0; p < 4; p++) {
        sp[p].port = p, sp[p].home = (u8)((p & 1) ^ s_hs_flip);
        for (s32 sd = 0; sd < 2; sd++) sp[p].chr[sd] = (CharId)asset_char_for(a, games[p][sd], kinds[p][sd]);
    }
    u32 any = 0;
    if (!split_start_players(s, sp, 4, (SplitRule){ 0 })) {
        for (s32 p = 0; p < 4; p++) pl[p].fail = 1u << HS_LOAD_FAIL, snprintf(pl[p].what, sizeof pl[p].what, "the split didn't start");
        any = 1u << HS_LOAD_FAIL;
        goto done;
    }
    if (getenv("HS_POINTS")) {   // HS_POINTS=1: each side's spawn and revival points and floors (stderr)
        World *w0 = &s->world;
        for (s32 sd = 0; sd < 2; sd++) {
            const s32 g = sd ? gb : ga;
            split_side_as(w0, sd);
            GameId was = sim_view_as(w0, (GameId)g);
            const Stage st = world_stage_view(w0);
            fprintf(stderr, "side %d %s line %.1f blast [%.0f %.0f %.0f %.0f]\n", sd, hs_gname(g), (double)w0->split.line, (double)st.blast.left, (double)st.blast.right,
                    (double)st.blast.bottom, (double)st.blast.top);
            for (s32 i = 0; i < st.npoints; i++)
                if (st.points[i].kind <= SM_POINT_RESPAWN)
                    fprintf(stderr, "  %s %d (%.1f, %.1f)\n", st.points[i].kind ? "respawn" : "spawn", st.points[i].index, (double)st.points[i].pos.x, (double)st.points[i].pos.y);
            for (s32 i = 0; i < stage_nlines_own(&st); i++) {
                Vec2 a, b;
                if (getenv("HS_POINTS")[0] == '2' && env_line_kind(w0, i) != SM_LINE_FLOOR) {
                    fprintf(stderr, "  line %d kind %d (stored %d) obj %d flags %x\n", i, env_line_kind(w0, i), st.lines[i].kind, st.lines[i].object, st.objects[st.lines[i].object].flags);
                    continue;
                }
                if (env_line_kind(w0, i) != SM_LINE_FLOOR || !env_line_end(w0, i, false, &a) || !env_line_end(w0, i, true, &b)) continue;
                const StageObject *ob = &st.objects[st.lines[i].object];
                fprintf(stderr, "  floor %d (%.1f, %.1f)-(%.1f, %.1f) obj %d binding %d vel (%.2f, %.2f)\n", i, (double)a.x, (double)a.y, (double)b.x, (double)b.y,
                        st.lines[i].object, ob->binding, (double)ob->vel.x, (double)ob->vel.y);
            }
            sim_view_as(w0, was);
        }
        split_side_as(w0, 0);
    }
    s_hs_line = s->world.split.line;
    sim_rules_enable(s, 99);
    sim_countdown_enable(s);   // (the entrances and the countdown, as the session starts a match)
    World *w = &s->world;
    SmPad pads[4];
    memset(pads, 0, sizeof pads);
    u16 kos0[4], swaps0[4];
    f32 ymax[4];
    for (s32 p = 0; p < 4; p++) {
        Entity *e = player_active(w, p);
        HsPlayer *h = &pl[p];
        const f32 sc = split_scale(w, e->game);
        h->x0 = e->posture.pos.x * sc, h->y0 = e->posture.pos.y * sc, h->side0 = e->side;
        if (hs_wrong_half(w, e, e->posture.pos.x)) h->fail |= 1u << HS_SPAWN_OUT;
        if (!hs_floor_under(w, e, (Vec2){ e->posture.pos.x, e->posture.pos.y }, 60.0F)) h->fail |= 1u << HS_SPAWN_NOFLOOR;
        kos0[p] = w->rules.kos[p], swaps0[p] = w->split.swaps[p];
        ymax[p] = h->y0;
    }
    for (long t = 0; t < o->ticks; t++) {
        sim_step_pads(s, pads, 4);
        hs_trace(w, t);
        for (s32 p = 0; p < 4; p++) {
            const Entity *e = player_active_c(w, p);
            HsPlayer *h = &pl[p];
            if (!e || e->kind != SM_KIND_FIGHTER) continue;
            const GameModule *g = entity_game(w, e);
            if (w->rules.kos[p] != kos0[p] && !(h->fail >> HS_ENTRY_KO & 1u)) {
                h->fail |= 1u << HS_ENTRY_KO;
                snprintf(h->what + strlen(h->what), sizeof h->what - strlen(h->what), " %s at tick %ld after %u swaps;",
                         w->split.swaps[p] != swaps0[p] ? "swap_ko" : "blast_ko", t, (unsigned)(w->split.swaps[p] - swaps0[p]));
            }
            if ((g->reviving && g->reviving(w, e)) || (h->fail >> HS_ENTRY_KO & 1u)) continue;   // (the launch: before any KO)
            const f32 y = e->posture.pos.y * split_scale(w, e->game);
            if (y > ymax[p]) ymax[p] = y;
        }
    }
    for (s32 p = 0; p < 4; p++)
        if (ymax[p] > pl[p].y0 + 50.0F) {
            pl[p].fail |= 1u << HS_LAUNCHED;
            snprintf(pl[p].what + strlen(pl[p].what), sizeof pl[p].what - strlen(pl[p].what), " up to y %.0f;", (double)ymax[p]);
        }
    // a KO each, HS_KO_GAP ticks apart (port order): the active body under its blast zone
    bool forced[4] = { false };
    s32 revived[4] = { 0 }, rent[4] = { 0 };
    for (long t = 0; t < o->resp; t++) {
        for (s32 p = 0; p < 4; p++) {
            if (t != (long)p * HS_KO_GAP) continue;
            Entity *e = player_active(w, p);
            if (!e || e->kind != SM_KIND_FIGHTER) continue;
            const GameModule *g = entity_game(w, e);
            if ((g->reviving && g->reviving(w, e)) || (g->ko && g->ko(w, e))) continue;
            forced[p] = sim_place_body(s, e, e->posture.pos.x, hs_blast_bottom(w, e) - 40.0F / split_scale(w, e->game), 1);
            kos0[p] = w->rules.kos[p];
        }
        sim_step_pads(s, pads, 4);
        hs_trace(w, t + o->ticks);
        for (s32 p = 0; p < 4; p++) {
            if (!forced[p]) continue;
            HsPlayer *h = &pl[p];
            // the body that revives (its player's active one when the revival starts; it may swap the tick it drops)
            const Entity *e = revived[p] ? &w->entities[rent[p]] : player_active_c(w, p);
            if (!e || (e->kind != SM_KIND_FIGHTER && !revived[p])) continue;
            const GameModule *g = entity_game(w, e);
            const bool rv = e->kind == SM_KIND_FIGHTER && g->reviving && g->reviving(w, e);
            if (rv && revived[p] == 0) {   // the revival's first tick
                revived[p] = 1;
                rent[p] = entity_index(w, e);
            }
            if (!rv && revived[p] == 1) {   // off the platform: where it drops
                revived[p] = 2;
                const f32 sc = split_scale(w, e->game);
                h->rx = e->posture.pos.x * sc, h->ry = e->posture.pos.y * sc, h->rside = e->side;
                if (hs_wrong_half(w, e, e->posture.pos.x)) h->fail |= 1u << HS_RESPAWN_OUT;
                if (!hs_floor_under(w, e, (Vec2){ e->posture.pos.x, e->posture.pos.y }, 300.0F)) h->fail |= 1u << HS_RESPAWN_NOFLOOR;
            }
            if (revived[p] && (u16)(w->rules.kos[p] - kos0[p]) > 1 && !(h->fail >> HS_RESPAWN_KO & 1u)) {
                h->fail |= 1u << HS_RESPAWN_KO;
                snprintf(h->what + strlen(h->what), sizeof h->what - strlen(h->what), " respawn KO at tick %ld;", t);
            }
        }
    }
    for (s32 p = 0; p < 4; p++) any |= pl[p].fail;
done:
    free(s);
    match_assets_free(a);
    free(a);
    return any;
}


static bool hs_only_has(const HsOpts *o, s32 g, s32 i)
{
    if (!o->only[0]) return true;
    char want[64];
    snprintf(want, sizeof want, "%s:%s", hs_gname(g), stage_name(g, i));
    char buf[256];
    snprintf(buf, sizeof buf, "%s", o->only);
    for (char *sv = NULL, *tk = strtok_r(buf, ",", &sv); tk; tk = strtok_r(NULL, ",", &sv))
        if (!strcmp(tk, want)) return true;
    return false;
}

static int hnh_spawn_main(int argc, char **argv, GameDataPaths *gp)
{
    HsOpts o;
    memset(&o, 0, sizeof o);
    o.ref_game = SM_GAME_MELEE, o.ref_stage = 0;
    o.ticks = 600, o.resp = 1800, o.nshards = 1;
    const char *ref = "melee:last";
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(gp, argc, argv, &i)) continue;
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--hnh-spawn") && v) {
            char buf[128];
            snprintf(buf, sizeof buf, "%s", argv[++i]);
            for (char *sv = NULL, *tk = strtok_r(buf, ",", &sv); tk; tk = strtok_r(NULL, ",", &sv)) {
                if (!strcmp(tk, "all")) o.games = 0x3Eu;
                else if (game_by_name(tk) > 0) o.games |= 1u << game_by_name(tk);
                else return fprintf(stderr, "smfuzz: --hnh-spawn: no game %s\n", tk), 2;
            }
        } else if (!strcmp(a, "--ref") && v) ref = argv[++i];
        else if (!strcmp(a, "--self")) o.self = true;
        else if (!strcmp(a, "--expect-clean")) o.expect_clean = true;
        else if (!strcmp(a, "--quiet")) o.quiet = true;
        else if (!strcmp(a, "--ticks") && v) o.ticks = atol(argv[++i]);
        else if (!strcmp(a, "--resp") && v) o.resp = atol(argv[++i]);
        else if (!strcmp(a, "--only") && v) snprintf(o.only, sizeof o.only, "%s", argv[++i]);
        else if (!strcmp(a, "--shard") && v) {
            if (sscanf(argv[++i], "%d/%d", &o.shard, &o.nshards) != 2 || o.nshards < 1) return 2;
        } else return fprintf(stderr, "smfuzz --hnh-spawn: unknown %s\n", a), 2;
    }
    char rn[48];
    if (!split_spec(ref, -1, &o.ref_game, rn, sizeof rn) || (o.ref_stage = stage_of(o.ref_game, rn)) < 0)
        return fprintf(stderr, "smfuzz: --ref %s: no such stage\n", ref), 2;
    u32 want = 1u << mgame_of(o.ref_game);
    for (s32 g = 1; g < SM_GAME_COUNT; g++)
        if (o.games >> g & 1u) want |= 1u << mgame_of(g) | 1u << mgame_of(hs_other(g));
    want |= 1u << mgame_of(hs_other(o.ref_game));
    if ((gamedata_open(gp, want) & want) != want) {
        fprintf(stderr, "smfuzz: SKIP (no game data for one of the games)\n");
        return 77;
    }
    u32 tot[HS_COUNT] = { 0 };
    s32 npairs = 0, nbad = 0, job = 0;
    for (s32 g = 1; g < SM_GAME_COUNT; g++) {
        if (!(o.games >> g & 1u)) continue;
        for (s32 i = 0; stage_name(g, i); i++) {
            if (!hs_only_has(&o, g, i)) continue;
            for (s32 form = 0; form < (o.self ? 6 : 4); form++) {
                if (job++ % o.nshards != o.shard) continue;
                s_hs_flip = form & 1;
                const s32 ga = form >> 1 == 1 ? o.ref_game : g, sa = form >> 1 == 1 ? o.ref_stage : i;
                const s32 gb = form >> 1 == 0 ? o.ref_game : g, sb = form >> 1 == 0 ? o.ref_stage : i;
                HsPlayer pl[4];
                const u32 bad = hs_match(&o, ga, sa, gb, sb, pl);
                npairs++;
                char row[64] = "";
                for (s32 c = 0; c < HS_COUNT; c++) {
                    u32 n = 0;
                    for (s32 p = 0; p < 4; p++) n += pl[p].fail >> c & 1u;
                    if (n) tot[c] += n, snprintf(row + strlen(row), sizeof row - strlen(row), "%s%c%u", row[0] ? " " : "", "OFKLRNXD"[c], n);
                }
                if (bad & ~(1u << HS_LOAD_FAIL)) nbad++;
                printf("pair %s:%s | %s:%s  %s  (line %.1f%s)\n", hs_gname(ga), stage_name(ga, sa), hs_gname(gb), stage_name(gb, sb), bad ? row : "ok", (double)s_hs_line,
                       s_hs_flip ? ", homes flipped" : "");
                if (!o.quiet)
                    for (s32 p = 0; p < 4; p++) {
                        if (!pl[p].fail) continue;
                        printf("  p%d side %d start (%.1f, %.1f) revival (%.1f, %.1f) side %d:", p, pl[p].side0, (double)pl[p].x0, (double)pl[p].y0,
                               (double)pl[p].rx, (double)pl[p].ry, pl[p].rside);
                        for (s32 c = 0; c < HS_COUNT; c++)
                            if (pl[p].fail >> c & 1u) printf(" %s", kHsName[c]);
                        printf(" %s\n", pl[p].what);
                    }
                fflush(stdout);
            }
        }
    }
    printf("totals: %d pairs, %d with a finding:", npairs, nbad);
    for (s32 c = 0; c < HS_COUNT; c++) printf(" %s %u", kHsName[c], tot[c]);
    printf("\n");
    return o.expect_clean && nbad ? 1 : 0;
}
