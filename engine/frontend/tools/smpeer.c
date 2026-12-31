// smpeer — a headless netplay peer running the real frontend session (FSession: the synced
// character select, LOADING and a match) through netplay.c, the same driver the SDL app
// uses, with a scripted player (bot.h) on its stream. The M3 end-to-end test runs two of these
// in a room one of them hosts (tools/netplay_e2e.sh).
//
//   a room this peer hosts (hostrelay.h): smpeer --host-room [PORT] [--code-file PATH]
//           prints HOSTING on UDP <port> and ROOM <code>; joiners: --relay HOST:PORT --join CODE (or --join - for
//           the address alone; --relay is the host's address). [--password PW] (host and joiners) [--kick-at TICK:SLOT] (the host removes the
//           player in a lane, or the spectator at an address 8..15, at a session tick)
//   direct: smpeer --direct :PORT                                     listens (stream 0)
//           smpeer --direct HOST:PORT                                 dials (stream 1)
//   common: [--rom ROM] [--iso MELEE_ISO] [--brawl-iso BRAWL_ISO] [--sm4sh-wua WUA] [--ult-arc DATA_ARC]
//           [--games ssb64,melee,brawl,sm4sh,ultimate]
//           [--rounds N] [--match-ticks N] [--game ssb64|melee|brawl|sm4sh|ultimate] [--fighter ID]
//           [--stages I,J,...] [--stage-game G] [--specials] [--fight] [--partner] [--local [--game2 G] [--fighter2 ID]]
//           [--latency MS] [--jitter MS] [--loss PCT] [--bandwidth KB/S] [--delay N|auto] [--sums PATH] [--record PATH]
//           [--idle] (the bot never moves: the peer stays on the select screen)
//           [--mutate TICK] [--timeout SEC] [--cpus PORTS [--cpu-fighter ID]] (1-based ports the bot makes CPU players
//           on the select screen, FRONTEND §3.13 "CPU players"; ROOM's cpus= lists each match's CPU slots, a bit a port)
//           room (FRONTEND §3.10): [--slots N --wait N] (the host: lanes, clients that start the room)
//           [--own-stage] (the stage select: pick --stages itself, not follow stream 0) [--slow-ready MS]
//           (hold the LOADING barrier's ready frame MS longer) [--leave-at TICK] (say BYE and leave at a
//           session tick) [--vanish-at TICK] (stop dead at a session tick: no BYE, no LEAVE)
//           gaps (FRONTEND §3.10 "Gaps"): [--drop-after S] (a host's room drop timeout) [--freeze-at TICK:MS] (the main thread
//           stops for MS at a session tick, as an app stuck in a long frame: the away thread says "still here")
//           [--blackout-at TICK:MS] (the network goes dead for MS: nothing in or out) [--host-drop-ms MS] (the host drops the
//           players a gap waits for once it has lasted MS); GAPVIEW lines say what the pause screen shows
//           input options (sm_inopts.h, research/ui/controls_plan.md): [--input-opts LIST] (this peer's player's, every game:
//           buffer=3,hold=off,...) [--room-input-rule LIST] (the host's: buffer=force:1,ucf=default,...); each match's
//           slots' options are printed (INPUTOPTS lines)
//           spectators (FRONTEND §3.11): a --join on a room already playing watches it. [--seat] (ask for a
//           lane: seated at the next character select, the bot then plays it) [--spectate-log] (replay the
//           room's retained log from tick 0 instead of a peer's snapshot) [--until-tick T] (end once this peer's
//           confirmed tick reaches T) [--wait-room] (stream 0's bot starts a match only once every stream in
//           the room has locked a fighter: a seated player's first CSS) [--vanish-mid-snapshot] (stop dead once a
//           snapshot to a spectator is under way: the e2e's source leaving mid-transfer)
//           [--import-at TICK:PATH]
//           [--library FILE] (a game library list)
//           UI themes (theme.h; research/ui/party_flow.md): [--themes DIR] (this peer's theme folder; default the
//           sample in data/themes; the tests' fixtures: <build>/test_themes) [--no-themes] [--theme NAME] (the room's first theme: the host's pick)
//           [--no-night-pack] (this peer's HELLO says it lacks the night pack; default: it has it when sm_night_pack())
//           [--popup-pick N] (the bot's option in a popup it chooses in; -1 lets the timer choose) [--popup-preview]
//           (it previews first)
//           [--picks FILE] (the stage and track picks, picks.h: data/picks.toml's format; a host's govern the room)
//   replay: smpeer --replay PATH [--rom ROM] [--iso MELEE_ISO] [--brawl-iso BRAWL_ISO] [--sm4sh-wua WUA] [--ult-arc ARC]
//
// The content is every game in --games (default: all) whose data opens: SSB64 from the ROM, Melee
// and Brawl from their discs, Smash 4 from its archive, Ultimate from data.arc ($SSB64_ROM, $MELEE_ISO,
// $BRAWL_ISO, $SM4SH_WUA, $ULT_ARC or
// gamedata.h's defaults). --game and --fighter are what the bot picks on the character select (default the
// content's first game, Mario); --stages are per round, the n-th stage of that game's strip (of --stage-game's in a
// mixed match, whose strip lists every game's mixed-match stages).
// The run ends when the bot has played its rounds and is back
// on the character select; a one-second drain lets the peers confirm each other's last ticks.
// --specials works a fighter's special moves into the bot's pattern (bot.h; Melee, SSB64, Brawl, Smash 4, Ultimate); RESULT's items= is
// the most projectiles the bot saw alive at once. --partner gives every player a partner copy of its fighter
// (ARCHITECTURE §2.9; a content rule both peers must pass).
// --import-at TICK:PATH (with --local only) imports PATH through the game library (library.h, jobs run inline) once the
// local session reaches TICK, as a player dropping a game on the library panel mid-session does: the new content
// applies at the next character select. A netplay room's games are fixed when it is made (netplay.h).
// Output: SEATED / PLAYING / ASSETS / READY / LEAVING / GONE / CLOSED / CONTENT lines, then one RESULT line (with
// each match's start tick and stage as this peer finally saw them, and the ticks streams were retired at).
// Exit status: 0 clean, 2 desync latched, 3 the room closed (the host left), 1 anything else.
//
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "bot.h"
#include "brawl_game.h"
#include "brawl_model.h"
#include "netplay.h"
#include "gamedata.h"
#include "library.h"
#include "melee_audio.h"
#include "melee_game.h"
#include "melee_model.h"
#undef ATTR
#include "melee_stage.h"
#include "portrait.h"
#include "au_clip.h"
#include "theme.h"
#include "sm_cache.h"
#include "sm_path.h"
#include "bakeport.h"
#include "ssb64_model.h"
#include "ssb64_rom.h"
#include "ult_fighter.h"
#include "ult_fs.h"
#include "sm4sh_fs.h"
#include "uidl.h"
#include "ult_fighters.h"
#include "ult_game.h"
#include "ult_model.h"
#include "sm4sh_fighter.h"
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_model.h"
#include "ui/results_pool.h"

static int usage(void)
{
    fprintf(stderr, "usage: smpeer (--host-room [PORT] | --relay HOST[:PORT] --join CODE|- | --direct [HOST]:PORT | --replay PATH) [options]\n");
    return 1;
}

static u8 *read_file(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long l = ftell(f);
    rewind(f);
    u8 *d = malloc(l > 0 ? (size_t)l : 1);
    *n = d ? fread(d, 1, (size_t)l, f) : 0;
    fclose(f);
    return d;
}

// --- replay: rebuild tick 0 from the header and verify every confirmed checksum ---------------------

static SessionContent s_rcontent;
static AssetCache s_rcache;

static const MatchAssets *replay_assets(void *user, const MatchKey *k)
{
    // A headless verify may build in the step: the result is the same bytes, only slower.
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, true);
    return e ? e->assets : NULL;
}

static void replay_rebuild(void *user, const ReplayHeader *h, void *sim)
{
    (void)user;
    FSessionAssets fa = { replay_assets, &s_rcache };
    fsession_init((FSession *)sim, &s_rcontent, fa, (u32)h->seed);
    fsession_set_room((FSession *)sim, (u8)(h->seed >> 32));   // the room's streams (netplay.c start_session)
    ((FSession *)sim)->networked = ((h->seed >> 32) & ((h->seed >> 32) - 1u)) != 0;   // (more than one stream: a room's log)
}

// The replay's step, counting what crossed the game boundary (sm_xhit.h): hit contacts
// (SM_HEV_HIT) and damage (SM_HEV_DAMAGE) whose HitEvent names an XHit, between two games' entities.
static void (*s_step)(void *sim, const PadFrame *in, s32 n);
static u64 s_xhits, s_xdamage, s_xgrabs, s_xthrows, s_xproj;
static void count_xhits(const FSession *fs)
{
    const World *w = &fs->sim.world;
    if (fs->st.phase != SESSION_MATCH) return;
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if (ev->attacker < 0 || ev->victim < 0 || ev->attacker >= w->nentities || ev->victim >= w->nentities) continue;
        const XHit *x = xg_get(w, ev->xg);
        // grabs across games (M7c): the grab event names no XHit
        if (ev->kind == SM_HEV_GRAB && w->entities[ev->attacker].game != w->entities[ev->victim].game) s_xgrabs++;
        // an article's hit across games: its slot may be gone, its XHit says whose it was
        if (ev->kind == SM_HEV_HIT && x && (x->flags & XHF_ARTICLE) && x->game != w->entities[ev->victim].game) s_xproj++;
        if (ev->xg < 0 || w->entities[ev->attacker].game == w->entities[ev->victim].game) continue;
        s_xhits += ev->kind == SM_HEV_HIT;
        s_xdamage += ev->kind == SM_HEV_DAMAGE;
    }
    for (u32 i = 0; i < w->xhits.n; i++) s_xthrows += (w->xhits.h[i].flags & XHF_THROW) != 0;
}
static void replay_step(void *sim, const PadFrame *in, s32 n)
{
    s_step(sim, in, n);
    count_xhits(sim);
}

static int do_replay(const char *path)
{
    size_t n;
    u8 *d = read_file(path, &n);
    ReplayHeader h;
    size_t off;
    char err[256];
    if (!d || !replay_parse_header(d, n, &h, &off)) {
        fprintf(stderr, "replay: cannot read %s\n", path);
        return 1;
    }
    // the manifest too: the select screen's lattice orders its cells by their canonical ids (csslattice.h)
    static Manifest rm;
    char mpath[4300];
    snprintf(mpath, sizeof mpath, "%s/fighters.toml", sm_data_dir());
    if (manifest_load(&rm, mpath, err, sizeof err)) fprintf(stderr, "(no manifest: %s)\n", err);
    if (session_content_from_table(&s_rcontent, &rm, h.desc, h.desc_len, err, sizeof err)) {
        fprintf(stderr, "replay: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_rcache, true);
    FSession *fs = calloc(1, sizeof *fs);
    SessionSimIface iface = fsession_iface();
    s_step = iface.step;
    iface.step = replay_step;   // counts the cross-game hits as the replay steps (once per tick)
    ReplayResult r = replay_verify(d, n, &iface, fs, NULL, replay_rebuild, NULL);
    printf("REPLAY status=%s ticks=%llu first_bad=%llu matches=%u xhits=%llu xdamage=%llu xgrabs=%llu xthrows=%llu xproj=%llu\n",
           replay_status_name(r.status), (unsigned long long)r.ticks_replayed, (unsigned long long)r.first_bad_tick, fs->st.match_count,
           (unsigned long long)s_xhits, (unsigned long long)s_xdamage, (unsigned long long)s_xgrabs, (unsigned long long)s_xthrows,
           (unsigned long long)s_xproj);
    fsession_free(fs);
    free(fs);
    free(d);
    asset_cache_free(&s_rcache);
    return (r.status == REPLAY_OK || r.status == REPLAY_OK_UNCLOSED) ? 0 : 1;
}

// --local: both bots on one FSession, no network (a quick check of the script itself).
static const MatchAssets *local_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

static u64 s_import_at;
static const char *s_import_path;
static const Manifest *s_manifest;

static int do_local(SessionContent *content, AssetCache *cache, Bot *proto, s32 game2, const char *fighter2, u64 max_ticks)
{
    static SessionContent next;   // a library import's content (as the app's libjobs.c schedules it)
    FSession *fs = calloc(1, sizeof *fs);
    fsession_init(fs, content, (FSessionAssets){ local_assets, cache }, 7);
    Bot b[2] = { *proto, *proto };
    b[0].stream = 0;
    b[1].stream = 1;
    if (game2 > -2) b[1].game = game2;
    if (fighter2) b[1].fighter = fighter2;
    u32 phase = 99;
    for (u64 t = 0; t < max_ticks && !bot_done(&b[0], fs); t++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        in[0] = bot_pad(&b[0], fs);
        in[1] = bot_pad(&b[1], fs);
        if (s_import_path && fs->st.tick >= s_import_at) {
            char ierr[256];
            printf("IMPORT %s at tick %llu (phase %u)\n", s_import_path, (unsigned long long)fs->st.tick, fs->st.phase);
            if (!library_import(s_import_path, ierr, sizeof ierr)) fprintf(stderr, "import: %s\n", ierr);
            s_import_path = NULL;
        }
        if (library_pump()) {
            char cerr[256];
            cache->can_build = true;
            if (!gamedata_content(&next, s_manifest, content->flags, cerr, sizeof cerr)) {
                fsession_schedule_content(fs, &next, fs->st.content_epoch + 1, fs->st.tick);
                printf("IMPORTED at tick %llu (phase %u): %d cells scheduled\n", (unsigned long long)fs->st.tick, fs->st.phase, (int)next.ncells);
            }
        }
        u32 epoch = fs->st.content_epoch;
        MatchKey k;
        if (fsession_pending_key(fs, &k)) asset_cache_get(cache, &k, true);
        fsession_step(fs, in);
        if (fs->st.content_epoch != epoch)
            printf("CONTENT epoch %u in effect from tick %llu (phase %u), %d cells\n", fs->st.content_epoch, (unsigned long long)fs->switched_at,
                   fs->st.phase, (int)fs->content->ncells);
        count_xhits(fs);
        if (fs->st.phase != phase) {
            phase = fs->st.phase;
            printf("tick %llu phase %u stage %d matches %u\n", (unsigned long long)fs->st.tick, phase, (int)fs->st.menus.stage,
                   fs->st.match_count);
        }
    }
    const MenuState *mm = &fs->st.menus;
    for (s32 p = 0; p < 2; p++)
        printf("P%d active %u ready %u game %u pick %d cursor %.1f,%.1f stage %d\n", (int)p + 1, mm->active[p], mm->ready[p], mm->game[p],
               (int)mm->pick[p], (double)mm->cursor_x[p], (double)mm->cursor_y[p], (int)mm->stage);
    printf("LOCAL epoch=%u cells=%d games=%x\n", fs->st.content_epoch, (int)fs->content->ncells, fs->content->games);
    printf("LOCAL tick=%llu matches=%u done=%d checksum=%016llx items=%d xhits=%llu xdamage=%llu xgrabs=%llu xthrows=%llu xproj=%llu\n",
           (unsigned long long)fs->st.tick, fs->st.match_count, bot_done(&b[0], fs), (unsigned long long)fsession_checksum(fs),
           (int)(b[0].items_seen > b[1].items_seen ? b[0].items_seen : b[1].items_seen), (unsigned long long)s_xhits,
           (unsigned long long)s_xdamage, (unsigned long long)s_xgrabs, (unsigned long long)s_xthrows, (unsigned long long)s_xproj);
    int rc = bot_done(&b[0], fs) ? 0 : 1;
    fsession_free(fs);
    free(fs);
    return rc;
}

int main(int argc, char **argv)
{
    bool local = false;
    const char *fighter = "mario";
    GameDataPaths paths = { { 0 } };
    u32 want_games = GAMEDATA_ALL_GAMES;
    s32 game = -1, game2 = -2, stage_game = -1;
    const char *fighter2 = NULL;
    const char *relay = NULL;
    u32 timeout_s = 180;
    NetplayConfig c;
    memset(&c, 0, sizeof c);
    c.mode = (NetplayMode)-1;
    Bot bot;
    bot_init(&bot, 0);
    s32 rounds = 2, nst = 0, stages[BOT_MAX_ROUNDS];
    u64 match_ticks = 600;
    bool use_specials = false, use_fight = false, partner = false, own_stage = false;
    u64 leave_at = 0, vanish_at = 0, slow_ms = 0, until_tick = 0;
    bool wait_room = false, vanish_snap = false;
    u64 kick_at = 0;
    u64 freeze_at = 0, freeze_ms = 0, blackout_at = 0, blackout_ms = 0, host_drop_ms = 0;
    u32 gapview_sig = 0;   // (the pause screen's last GAPVIEW line)
    s32 kick_slot = -1;
    u8 cpus = 0;
    const char *cpu_fighter = NULL;
    u64 import_at = 0;
    const char *import_path = NULL, *library_path = NULL;
    const char *themes_dir = NULL, *theme_name = NULL, *picks_path = NULL;
    bool no_themes = false, popup_preview = false, idle = false;
    s32 popup_pick = 0;
    SmInputOpts inopts_one;
    SmInputRule inrule;
    memset(&inopts_one, 0, sizeof inopts_one);
    sm_inrule_init(&inrule, SM_INRULE_NEW_ROOM);
    bool inopts_given = false, inrule_given = false;
    for (int i = 1; i < argc; i++) {
        if (sm_cache_arg(argc, argv, &i)) continue;   // --cache-dir DIR, --no-cache (sm_cache.h)
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--relay") && v) relay = v, i++;   // (the host's address, for --join)
        else if (!strcmp(a, "--host-room")) {   // [PORT]: this peer hosts the room (hostrelay.h)
            c.mode = NP_RELAY_HOST;
            if (v && v[0] >= '0' && v[0] <= '9') c.host_port = (u16)atoi(v), i++;
        } else if (!strcmp(a, "--host-bind") && v) c.host_bind = v, i++;
        else if (!strcmp(a, "--password") && v) c.password = v, i++;
        else if (!strcmp(a, "--kick-at") && v && strchr(v, ':')) kick_at = (u64)atoll(v), kick_slot = atoi(strchr(v, ':') + 1), i++;
        else if (!strcmp(a, "--local")) local = true;
        else if (!strcmp(a, "--join") && v) c.mode = NP_RELAY_JOIN, c.room = v, i++;
        else if (!strcmp(a, "--direct") && v) c.mode = v[0] == ':' ? NP_DIRECT_HOST : NP_DIRECT_JOIN, c.direct = v, i++;
        else if (gamedata_arg(&paths, argc, argv, &i)) continue;
        else if (!strcmp(a, "--games") && v) {
            want_games = gamedata_parse_games(v), i++;
            if (!want_games) return usage();
        } else if (!strcmp(a, "--game") && v) {
            game = gamedata_parse_game(v), i++;
            if (game < 0) return usage();
        } else if (!strcmp(a, "--fighter") && v) fighter = v, i++;
        else if (!strcmp(a, "--stage-game") && v) {   // whose strip --stages index (a mixed match's stage)
            stage_game = gamedata_parse_game(v), i++;
            if (stage_game < 0) return usage();
        }
        else if (!strcmp(a, "--game2") && v) {   // --local: the second bot's game (a mixed match)
            game2 = gamedata_parse_game(v), i++;
            if (game2 < 0) return usage();
        } else if (!strcmp(a, "--fighter2") && v) fighter2 = v, i++;   // --local: the second bot's fighter
        else if (!strcmp(a, "--specials")) use_specials = true;
        else if (!strcmp(a, "--fight")) use_fight = true;
        else if (!strcmp(a, "--cpus") && v) {
            for (const char *k = v; *k; k++)
                if (*k >= '1' && *k <= '0' + SESSION_MAX_PLAYERS) cpus |= (u8)(1u << (*k - '1'));
            i++;
        } else if (!strcmp(a, "--cpu-fighter") && v) cpu_fighter = v, i++;
        else if (!strcmp(a, "--partner")) partner = true;
        else if (!strcmp(a, "--rounds") && v) rounds = atoi(v), i++;
        else if (!strcmp(a, "--track-popup")) party_track_popup = true;
        else if (!strcmp(a, "--no-track-popup")) party_track_popup = false;
        else if (!strcmp(a, "--match-ticks") && v) match_ticks = (u64)atoll(v), i++;
        else if (!strcmp(a, "--stages") && v) {
            for (const char *p = v; *p && nst < BOT_MAX_ROUNDS;) {
                stages[nst++] = atoi(p);
                const char *comma = strchr(p, ',');
                if (!comma) break;
                p = comma + 1;
            }
            i++;
        } else if (!strcmp(a, "--latency") && v) c.latency_ms = (u32)atoi(v), i++;
        else if (!strcmp(a, "--jitter") && v) c.jitter_ms = (u32)atoi(v), i++;
        else if (!strcmp(a, "--loss") && v) c.loss_pct = (u32)atoi(v), i++;
        else if (!strcmp(a, "--bandwidth") && v) c.bandwidth_kbs = (u32)atoi(v), i++;
        else if (!strcmp(a, "--idle")) idle = true;
        else if (!strcmp(a, "--delay") && v) c.delay = !strcmp(v, "auto") ? NETPLAY_DELAY_AUTO : atoi(v), i++;
        else if (!strcmp(a, "--sums") && v) c.sums_path = v, i++;
        else if (!strcmp(a, "--record") && v) c.record_path = v, i++;
        else if (!strcmp(a, "--code-file") && v) c.code_path = v, i++;
        else if (!strcmp(a, "--mutate") && v) c.mutate_from = (u64)atoll(v), i++;
        else if (!strcmp(a, "--timeout") && v) timeout_s = (u32)atoi(v), i++;
        else if (!strcmp(a, "--slots") && v) c.slots = (u8)atoi(v), i++;
        else if (!strcmp(a, "--wait") && v) c.wait = (u8)atoi(v), i++;
        else if (!strcmp(a, "--own-stage")) own_stage = true;
        else if (!strcmp(a, "--slow-ready") && v) slow_ms = (u64)atoll(v), i++;
        else if (!strcmp(a, "--leave-at") && v) leave_at = (u64)atoll(v), i++;
        else if (!strcmp(a, "--vanish-at") && v) vanish_at = (u64)atoll(v), i++;
        else if (!strcmp(a, "--drop-after") && v) c.drop_s = (u32)atoi(v), i++;
        else if (!strcmp(a, "--freeze-at") && v && strchr(v, ':')) freeze_at = (u64)atoll(v), freeze_ms = (u64)atoll(strchr(v, ':') + 1), i++;
        else if (!strcmp(a, "--blackout-at") && v && strchr(v, ':')) blackout_at = (u64)atoll(v), blackout_ms = (u64)atoll(strchr(v, ':') + 1), i++;
        else if (!strcmp(a, "--host-drop-ms") && v) host_drop_ms = (u64)atoll(v), i++;
        else if (!strcmp(a, "--seat")) c.want_seat = true;
        else if ((!strcmp(a, "--input-opts") || !strcmp(a, "--room-input-rule")) && v) {
            char perr[300];
            const bool rule = !strcmp(a, "--room-input-rule");
            if ((rule ? sm_inrule_parse(&inrule, v, perr, sizeof perr) : sm_inopts_parse(&inopts_one, v, perr, sizeof perr)) != 0) {
                fprintf(stderr, "%s %s: %s\n", a, v, perr);
                return 2;
            }
            if (rule) inrule_given = true;
            else inopts_given = true;
            i++;
        }
        else if (!strcmp(a, "--spectate-log")) c.spectate_log = true;
        else if (!strcmp(a, "--until-tick") && v) until_tick = (u64)atoll(v), i++;
        else if (!strcmp(a, "--wait-room")) wait_room = true;
        else if (!strcmp(a, "--vanish-mid-snapshot")) vanish_snap = true;   // (the e2e: a snapshot source that dies)
        else if (!strcmp(a, "--themes") && v) themes_dir = v, i++;
        else if (!strcmp(a, "--no-themes")) no_themes = true;
        else if (!strcmp(a, "--no-night-pack")) c.no_night_pack = true;   // (this peer says it lacks the night pack: the room stays at day)
        else if (!strcmp(a, "--picks") && v) picks_path = v, i++;
        else if (!strcmp(a, "--theme") && v) theme_name = v, i++;
        else if (!strcmp(a, "--popup-pick") && v) popup_pick = atoi(v), i++;
        else if (!strcmp(a, "--popup-preview")) popup_preview = true;
        else if (!strcmp(a, "--import-at") && v && strchr(v, ':')) import_at = (u64)atoll(v), import_path = strchr(v, ':') + 1, i++;
        else if (!strcmp(a, "--library") && v) library_path = v, i++;
        else if (!strcmp(a, "--replay") && v) {
            if (!gamedata_open(&paths, want_games)) return 1;
            return do_replay(v);
        } else return usage();
    }
    if ((int)c.mode < 0 && !local) return usage();
    c.relay = relay;

    // Content: from the game data.
    static Manifest manifest;
    static SessionContent content;
    static AssetCache cache;
    char err[256];
    char mpath[4300];
    snprintf(mpath, sizeof mpath, "%s/fighters.toml", sm_data_dir());
    if (manifest_load(&manifest, mpath, err, sizeof err)) fprintf(stderr, "(no manifest: %s)\n", err);
    // UI themes: this peer's folder (default the samples), offered in the content exchange
    static ThemeLib themes;
    static SessionThemeSet tset;
    if (!no_themes) {
        char sd[1024], nd[1024];
        // (the samples and the night pack's themes when it is here; --themes-dir alone otherwise)
        const char *dirs[2] = { themes_dir ? themes_dir : theme_sample_dir(sd, sizeof sd), themes_dir ? "" : theme_night_dir(nd, sizeof nd) };
        theme_lib_scan(&themes, dirs, 2);
        // the song library of that folder (the picked tracks' titles a host sends with its picks)
        char serr[200];
        static SongLib *songs;
        if (themes_dir && !(songs = theme_songlib_load(themes_dir, serr, sizeof serr))) fprintf(stderr, "songs: %s\n", serr);
        gamedata_set_songs(songs);
        theme_lib_set(&themes, &tset, theme_lib_named(&themes, theme_name));
        gamedata_set_themes(&tset);
        printf("THEMES local %d from %s%s%s\n", (int)tset.n, dirs[0], themes.errors[0] ? "; not loaded: " : "", themes.errors);
        c.themes = &tset;
    }
    // the stage picks (picks.h): only with --picks (the tests' stage indices name the full lists); a host's
    // govern the room
    if (picks_path && !gamedata_load_picks(picks_path, NULL)) return 1;
    bool have_rom = false;
    u32 games = 0;
    if (library_path) { // its games, imported (or read from the cache) before the parts are built
        library_init(library_path, &manifest);
    }
    {
        games = gamedata_open(&paths, want_games);
        if (!games) return 1;
        have_rom = true;
        // The content from each game's part (gamedata.h), as the app builds it; netplay negotiates from them.
        gamedata_build_parts(&manifest, games);
        if (gamedata_content(&content, &manifest, partner ? SESSION_CONTENT_PARTNER : 0, err, sizeof err)) {
            fprintf(stderr, "content: %s\n", err);
            return 1;
        }
    }
    if (import_path && !local) {
        fprintf(stderr, "--import-at works only with --local: a room's games are fixed when it is made\n");
        return 1;
    }
    if (import_path && !library_path) library_init(NULL, &manifest);
    asset_cache_init(&cache, have_rom);
    c.manifest = &manifest;
    c.content = &content;
    c.cache = &cache;

    if (local) {
        bot.rounds = rounds;
        bot.match_ticks = match_ticks, bot.fighter = fighter, bot.game = game, bot.specials = use_specials, bot.fight = use_fight;
        bot.stage_game = stage_game;
        bot.nstages = nst ? nst : 1;
        for (s32 k = 0; k < nst; k++) bot.stages[k] = stages[k];
        if (!nst) bot.stages[0] = -1;
        s_import_at = import_at, s_import_path = import_path, s_manifest = &manifest;
        return do_local(&content, &cache, &bot, game2, fighter2, (u64)timeout_s * 60u);
    }
    if (!sm_night_pack()) c.no_night_pack = true;   // (no data_night/ here: sm_path.h)
    Netplay *np = netplay_create(&c, err, sizeof err);
    if (!np) {
        fprintf(stderr, "netplay: %s\n", err);
        return 1;
    }
    if (inopts_given) {   // (this peer's player: the same options for every game)
        SmInputOpts all[MGAME_COUNT];
        for (s32 g = 0; g < MGAME_COUNT; g++) all[g] = inopts_one;
        netplay_set_input_opts(np, all);
    }
    if (inrule_given) netplay_set_input_rule(np, &inrule);   // (stamped only if this peer hosts)
    u64 t0 = netplay_now_ms(), frame = 0, deadline = t0 + (u64)timeout_s * 1000u, drain_until = 0, slow_seen = 0;
    s32 bot_stream = -2;   // the stream the bot plays (a spectator's is none until it is seated)
    u64 mstart[BOT_MAX_ROUNDS + 1] = { 0 };
    s32 mstage[BOT_MAX_ROUNDS + 1], mplayers[BOT_MAX_ROUNDS + 1] = { 0 }, mcpus[BOT_MAX_ROUNDS + 1] = { 0 };
    s32 mtrack[BOT_MAX_ROUNDS + 1], mscreen[BOT_MAX_ROUNDS + 1], mtheme[BOT_MAX_ROUNDS + 1];   // the party flow, per match
    for (s32 k = 0; k <= BOT_MAX_ROUNDS; k++) mtrack[k] = mscreen[k] = mtheme[k] = -1;
    u32 popups = 0, previews = 0, seq_seen = 0, fighters_logged = 0;
    bool themes_logged = false;
    for (s32 k = 0; k <= BOT_MAX_ROUNDS; k++) mstage[k] = -1;
    for (;;) {
        u64 now = netplay_now_ms();
        FSession *fs = netplay_fsession(np);
        PadFrame pad;
        memset(&pad, 0, sizeof pad);
        bool done = false;
        if (fs) {
            if (bot_stream != np->me) {
                bot_stream = np->me;
                bot_init(&bot, np->me);
                bot.wait_room = wait_room;
                bot.rounds = rounds;
                bot.match_ticks = match_ticks, bot.fighter = fighter, bot.game = game, bot.specials = use_specials, bot.fight = use_fight;
                bot.stage_game = stage_game;
                bot.own_stage = own_stage;
                bot.popup_pick = popup_pick;
                bot.popup_preview = popup_preview;
                bot.cpus = cpus, bot.cpu_fighter = cpu_fighter;
                bot.nstages = nst;
                for (s32 k = 0; k < nst; k++) bot.stages[k] = stages[k];
                if (!nst) bot.stages[0] = -1, bot.nstages = 1;
            }
            done = np->watching ? false : bot_done(&bot, fs);
            if (until_tick) done = np->last_confirmed_tick >= until_tick;
            pad = bot_pad(&bot, fs);
            if (idle) memset(&pad, 0, sizeof pad), done = false;   // --idle: never leaves the select screen
            // the LOADING barrier: this peer's side is ready slow_ms after it could be (--slow-ready)
            if (fsession_barrier_kind(fs) == 2 && slow_ms) {
                if (!slow_seen) slow_seen = now;
                netplay_set_ready(np, now >= slow_seen + slow_ms);
            } else {
                slow_seen = 0;
                netplay_set_ready(np, true);
            }
            if (fs->st.phase == SESSION_MATCH && fs->st.match_count <= BOT_MAX_ROUNDS) {
                mstart[fs->st.match_count] = fs->st.phase_tick;
                mstage[fs->st.match_count] = fs->st.desc.stage;
                mplayers[fs->st.match_count] = 0;
                mcpus[fs->st.match_count] = 0;
                static u32 s_inopts_shown;   // (each match's slots' input options, once)
                for (s32 q = 0; q < SESSION_MAX_PLAYERS && s_inopts_shown != fs->st.match_count; q++) {
                    char t[200];
                    if (fs->st.desc.slot[q].active)
                        printf("INPUTOPTS match %u P%d %s\n", (unsigned)fs->st.match_count, (int)q + 1,
                               sm_inopts_format(&fs->st.desc.slot[q].input, t, sizeof t)[0] ? t : "(defaults)");
                }
                s_inopts_shown = fs->st.match_count;
                for (s32 q = 0; q < SESSION_MAX_PLAYERS; q++) {
                    mplayers[fs->st.match_count] += fs->st.desc.slot[q].active;
                    mcpus[fs->st.match_count] |= mslot_cpu(&fs->st.desc.slot[q]) ? 1 << q : 0;
                }
                mtrack[fs->st.match_count] = fs->st.party.track;
                if (!(fighters_logged >> fs->st.match_count & 1u)) { // who plays
                    fighters_logged |= 1u << fs->st.match_count;
                    printf("FIGHTERS match %u:", (unsigned)fs->st.match_count);
                    for (s32 q = 0; q < SESSION_MAX_PLAYERS; q++) {
                        const MatchSlot *ms = &fs->st.desc.slot[q];
                        if (!ms->active) continue;
                        printf(" P%d=%s:%s", (int)q + 1, kManifestGameKeys[ms->game], session_fighter_label(fs->content, ms->game, ms->kind));
                    }
                    printf("\n");
                    fflush(stdout);
                }
            }
            const PartyState *pa = &fs->st.party;
            if ((fs->st.phase == SESSION_MATCH || fs->st.phase == SESSION_RESULTS) && fs->st.match_count <= BOT_MAX_ROUNDS) {
                mscreen[fs->st.match_count] = results_pool_deal(fs->st.seed, fs->st.match_count - 1u, kResultsScreenCount);   // (the victory screen the bag deals)
                u8 th = pa->next_theme != PARTY_NONE ? pa->next_theme : pa->theme;   // (the theme after this match)
                mtheme[fs->st.match_count] = th == PARTY_NONE ? -1 : th;
            }
            if (pa->seq != seq_seen) { // a popup opened (this view; a rollback may show it again)
                seq_seen = pa->seq;
                popups++;
                printf("POPUP %u kind=%u chooser=%d options=%u at tick %llu\n", (unsigned)pa->seq, (unsigned)pa->popup, (int)pa->chooser,
                       (unsigned)pa->nopt, (unsigned long long)fs->st.tick);
                fflush(stdout);
            }
            previews = pa->preview > previews ? pa->preview : previews;
            if (!themes_logged) {
                themes_logged = true;
                printf("THEMES room %d:", (int)fs->content->nthemes);
                for (s32 t = 0; t < fs->content->nthemes; t++)
                    printf("%s%s/%016llx/%llx", t ? "," : "", fs->content->themes[t].label, (unsigned long long)fs->content->themes[t].id,
                           (unsigned long long)fs->content->themes[t].files);
                printf(" first=%d\n", (int)fs->content->theme_first);
                fflush(stdout);
            }
            if (kick_slot >= 0 && np->s && np->s->tick >= kick_at) { // the host removes a peer (its room, hostrelay_kick)
                bool ok = netplay_kick(np, (u8)kick_slot);
                printf("KICK slot %d at tick %llu: %s\n", (int)kick_slot, (unsigned long long)np->s->tick, ok ? "done" : "nobody there");
                fflush(stdout);
                kick_slot = -1;
            }
            if (leave_at && np->s && np->s->tick >= leave_at) { // LEAVE ROOM: a BYE, then the room's LEAVE
                netplay_leave(np);
                printf("RESULT left=1 tick=%llu\n", (unsigned long long)np->s->tick);
                netplay_destroy(np);
                asset_cache_free(&cache);
                if (have_rom) gamedata_close();
                return 0;
            }
            for (s32 k = 0; vanish_snap && k < NET_MAX_SPECS; k++) { // a snapshot source dying mid-transfer
                const NpSpecOut *o = &np->spec[k];
                if (o->tx && o->what == NP_XFER_SNAP && o->tx->tx[NET_SPEC_BASE + k].st_chunks_sent >= 3) {
                    printf("RESULT vanished=1 mid-snapshot=1 tick=%llu\n", (unsigned long long)np->s->tick);
                    fflush(stdout);
                    _exit(0);
                }
            }
            if (freeze_at && np->s && np->s->tick >= freeze_at) { // a long frame: the main thread stops, the away thread talks
                printf("FREEZE %llu ms at tick %llu\n", (unsigned long long)freeze_ms, (unsigned long long)np->s->tick);
                fflush(stdout);
                freeze_at = 0;
                netplay_sleep_ms((u32)freeze_ms);
                now = netplay_now_ms();
                t0 = now - (frame * 1000u) / 60u;   // (no burst of frames to catch up: the app doesn't either)
                deadline += freeze_ms;
            }
            if (blackout_at && np->s && np->s->tick >= blackout_at) { // the cable out: nothing in or out for a while
                netplay_test_blackout(np, (u32)blackout_ms);
                blackout_at = 0;
            }
            {   // the pause screen (netplay_gap): a line when what it shows changes; the host's drop
                NetplayGap g;
                u32 sig = 0;
                if (netplay_gap(np, &g)) {
                    sig = (u32)g.waiting | (u32)g.resuming << 1 | (u32)g.who << 8;
                    for (s32 k = 0; k < NET_MAX_STREAMS; k++)
                        if ((g.who >> k) & 1u) sig ^= (u32)g.why[k] << (k * 3 % 24 + 2);
                    if (sig != gapview_sig) {
                        printf("GAPVIEW waiting=%d resuming=%d who=%02x why=", (int)g.waiting, (int)g.resuming, (unsigned)g.who);
                        for (s32 k = 0; k < NET_MAX_STREAMS; k++)
                            if ((g.who >> k) & 1u) printf("%d:%u,", (int)k, (unsigned)g.why[k]);
                        printf(" waited=%u resume=%u drop_in=%u tick=%llu\n", (unsigned)g.waited_ms, (unsigned)g.resume_ms, (unsigned)g.drop_in_ms,
                               (unsigned long long)(np->s ? np->s->tick : 0));
                        fflush(stdout);
                    }
                    if (host_drop_ms && g.can_drop && g.waited_ms >= host_drop_ms) (void)netplay_drop(np, g.who);
                }
                gapview_sig = sig;
            }
            if (vanish_at && np->s && np->s->tick >= vanish_at) { // a crash: nothing more goes out
                printf("RESULT vanished=1 tick=%llu\n", (unsigned long long)np->s->tick);
                fflush(stdout);
                _exit(0);
            }
        }
        netplay_frame(np, &pad, !done, now);
        if (np->phase == NP_FAILED || np->phase == NP_CLOSED) break;
        if (np->watching && (done || np->st.desynced)) break;   // a spectator: nothing of ours to confirm
        // A latched desync ends the run too: the peers' views no longer agree on when they're done.
        // Drain: keep talking so the peer confirms our last ticks; stop once everything we
        // simulated is confirmed, or after three seconds (the peer may have left first).
        if (np->s && (np->st.desynced || done)) {
            if (!drain_until) drain_until = now + 3000;
            bool settled = net_confirmed(&np->s->net) >= np->s->tick && now + 2000 >= drain_until;
            if (now >= drain_until || settled) break;
        }
        if (now > deadline) {
            fprintf(stderr, "timeout (phase %s, tick %llu)\n", netplay_phase_name(np->phase), np->s ? (unsigned long long)np->s->tick : 0ull);
            const FSession *tfs = netplay_fsession(np);
            for (s32 p = 0; tfs && p < 2; p++) {
                const MenuState *mm = &tfs->st.menus;
                fprintf(stderr, "  P%d active %u ready %u game %u pick %d hover %u costume %d cursor %.1f,%.1f css_phase %u\n", (int)p + 1,
                        mm->active[p], mm->ready[p], mm->game[p], (int)mm->pick[p], (mm->hover >> p) & 1u, (int)mm->costume[p],
                        (double)mm->cursor_x[p], (double)mm->cursor_y[p], mm->css_phase);

            }
            if (tfs)   // (the stage select and the room: who picks, who locked, whom the barrier waits for)
                fprintf(stderr, "  phase %d picker %d popup %d chooser %d locked %d%d%d%d picks %d,%d,%d,%d present %02x ready %02x gone %02x barrier %u timer %u\n",
                        (int)tfs->st.phase, (int)tfs->st.party.picker, (int)tfs->st.party.popup, (int)tfs->st.party.chooser,
                        tfs->st.stagesel.locked[0], tfs->st.stagesel.locked[1], tfs->st.stagesel.locked[2], tfs->st.stagesel.locked[3],
                        (int)tfs->st.stagesel.pick[0], (int)tfs->st.stagesel.pick[1], (int)tfs->st.stagesel.pick[2], (int)tfs->st.stagesel.pick[3],
                        (unsigned)tfs->st.room.present, (unsigned)tfs->st.room.ready, (unsigned)tfs->st.room.gone, (unsigned)tfs->st.room.barrier,
                        (unsigned)tfs->st.timer);
            break;
        }
        frame++;
        u64 due = t0 + (frame * 1000u) / 60u;
        now = netplay_now_ms();
        if (due > now) netplay_sleep_ms((u32)(due - now));
    }
    int rc = 1;
    if (np->w.addr || np->watching) { // this peer joined as a spectator
        const NpWatch *w = &np->w;
        printf("SPECTATOR watched_from=%llu stepped=%llu checked=%llu mismatches=%llu source=%d seated=%d seat_tick=%llu admitted=%llu "
               "confirmed=%llu checksum=%016llx\n",
               (unsigned long long)(w->snap_tick), (unsigned long long)w->stepped, (unsigned long long)w->checked,
               (unsigned long long)w->mismatches, (int)w->source, np->watching ? -1 : (int)np->me, (unsigned long long)w->seated_tick,
               (unsigned long long)(np->me >= 0 ? np->admitted_at[np->me] : 0), (unsigned long long)np->last_confirmed_tick, (unsigned long long)np->last_confirmed_sum);
    }
    if (np->watching && np->phase == NP_PLAYING) {
        printf("RESULT spectator=1 tick=%llu desync=%d matches=%u phase=%u seconds=%.1f\n", (unsigned long long)np->last_confirmed_tick,
               np->st.desynced ? 1 : 0, np->fs->st.match_count, np->fs->st.phase, (double)(netplay_now_ms() - t0) / 1000.0);
        rc = np->st.desynced ? 2 : (until_tick && np->last_confirmed_tick < until_tick ? 1 : 0);
    } else if (np->phase == NP_CLOSED) {
        printf("RESULT closed=1 status=\"%s\" tick=%llu\n", np->status, np->s ? (unsigned long long)np->s->tick : 0ull);
        rc = 3;
    } else if (np->s) {
        const NetplayStats *st = &np->st;
        f32 ping = 0.0F;
        for (s32 d = 0; d < np->streams; d++)
            if (st->ping_ms[d] > ping) ping = st->ping_ms[d];
        FSession *fs = np->fs;
        printf("RESULT tick=%llu confirmed=%llu checksum=%016llx@%llu desync=%d desync_tick=%llu matches=%u phase=%u rollbacks=%llu "
               "resim=%llu max_depth=%llu stalls=%llu holds=%llu asset_holds=%llu ping_ms=%.1f builds=%llu loads=%llu items=%d epoch=%u cells=%d games=%x seconds=%.1f\n",
               (unsigned long long)np->s->tick, (unsigned long long)st->confirmed, (unsigned long long)np->last_confirmed_sum, (unsigned long long)np->last_confirmed_tick,
               st->desynced ? 1 : 0, (unsigned long long)st->desync_tick, fs->st.match_count, fs->st.phase,
               (unsigned long long)st->rollbacks, (unsigned long long)st->resim_ticks, (unsigned long long)st->max_depth,
               (unsigned long long)st->stalls, (unsigned long long)st->holds, (unsigned long long)st->asset_holds, (double)ping,
               (unsigned long long)cache.st_builds, (unsigned long long)cache.st_loads, (int)bot.items_seen,
               fs->st.content_epoch, (int)fs->content->ncells, fs->content->games, (double)(netplay_now_ms() - t0) / 1000.0);
        rc = st->desynced ? 2 : ((until_tick ? np->last_confirmed_tick >= until_tick : bot_done(&bot, fs)) ? 0 : 1);
        printf("ROOM starts=");
        for (s32 k = 1; k <= BOT_MAX_ROUNDS && mstart[k]; k++) printf("%s%llu", k > 1 ? "," : "", (unsigned long long)mstart[k]);
        printf(" stages=");
        for (s32 k = 1; k <= BOT_MAX_ROUNDS && mstart[k]; k++) printf("%s%d", k > 1 ? "," : "", (int)mstage[k]);
        printf(" gone=");
        for (s32 g = 0, any = 0; g < NET_MAX_STREAMS; g++)
            if (np->gone_tick[g]) printf("%s%d@%llu", any++ ? "," : "", (int)g, (unsigned long long)np->gone_tick[g]);
        printf(" players=");
        for (s32 k = 1; k <= BOT_MAX_ROUNDS && mstart[k]; k++) printf("%s%d", k > 1 ? "," : "", (int)mplayers[k]);
        printf(" cpus=");
        for (s32 k = 1; k <= BOT_MAX_ROUNDS && mstart[k]; k++) printf("%s%d", k > 1 ? "," : "", (int)mcpus[k]);
        printf(" room_gone=%02x present=%02x", fs->st.room.gone, fs->st.room.present);
        printf(" tracks=");
        for (s32 k = 1; k <= BOT_MAX_ROUNDS && mstart[k]; k++) printf("%s%d", k > 1 ? "," : "", (int)mtrack[k]);
        printf(" screens=");
        for (s32 k = 1; k <= BOT_MAX_ROUNDS && mstart[k]; k++) printf("%s%d", k > 1 ? "," : "", (int)mscreen[k]);
        printf(" themes=");
        for (s32 k = 1; k <= BOT_MAX_ROUNDS && mstart[k]; k++) printf("%s%d", k > 1 ? "," : "", (int)mtheme[k]);
        printf(" theme_now=%d popups=%u previews=%u\n", fs->st.party.theme == PARTY_NONE ? -1 : (int)fs->st.party.theme, popups, previews);
    } else {
        printf("RESULT failed=%s\n", np->status);
    }
    netplay_destroy(np);
    asset_cache_free(&cache);
    if (have_rom) gamedata_close();
    return rc;
}
