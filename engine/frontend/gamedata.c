// gamedata.c — see gamedata.h.
#include "gamedata.h"
#include "loadtrace.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_game.h"
#include "fsession.h"
#include "library.h"
#include "theme.h"
#include "picks.h"
#include "melee_game.h"
#undef ATTR   // both game headers name their attribute reader ATTR; neither is used here
#include "sm4sh_game.h"
#include "ult_game.h"
#include "ssb64_rom.h"
#include "sm_importreport.h"
#include "ultprep.h"

static const struct { const char *env; } kSource[MGAME_COUNT] = {
    [MGAME_SSB64] = { "SSB64_ROM" },
    [MGAME_MELEE] = { "MELEE_ISO" },
    [MGAME_BRAWL] = { "BRAWL_ISO" },
    [MGAME_SM4SH] = { "SM4SH_WUA" },
    [MGAME_ULTIMATE] = { "ULT_ARC" },
};

bool gamedata_arg(GameDataPaths *p, int argc, char **argv, int *i)
{
    const char *o = argv[*i];
    if (*i + 1 >= argc) return false;
    s32 g = !strcmp(o, "--rom") ? MGAME_SSB64
            : !strcmp(o, "--iso") || !strcmp(o, "--melee-iso") ? MGAME_MELEE
            : !strcmp(o, "--brawl-iso") ? MGAME_BRAWL
            : !strcmp(o, "--sm4sh-wua") ? MGAME_SM4SH
            : !strcmp(o, "--ult-arc") ? MGAME_ULTIMATE
                                          : -1;
    if (g < 0) return false;
    p->path[g] = argv[++*i];
    return true;
}

GameDataOrigin gamedata_origin(const GameDataPaths *p, s32 game)
{
    if (game < 0 || game >= MGAME_COUNT) return GAMEDATA_FROM_NONE;
    if (p && p->path[game]) return GAMEDATA_FROM_FLAG;
    const char *e = getenv(kSource[game].env);
    if (e && *e) return GAMEDATA_FROM_ENV;
    if (library_active_path(game)) return GAMEDATA_FROM_LIBRARY;
    return GAMEDATA_FROM_NONE;
}

const char *gamedata_path(const GameDataPaths *p, s32 game)
{
    if (game < 0 || game >= MGAME_COUNT) return NULL;
    if (p && p->path[game]) return p->path[game];
    const char *e = getenv(kSource[game].env);
    if (e && *e) return e;
    const char *l = library_active_path(game);
    return l;   // NULL: no source (no compiled-in default)
}

static bool s_rom_open;
static SessionContent *s_part[MGAME_COUNT];   // each open game's content part (published, main thread)
static u32 s_open;                          // games opened (bits)
static char s_open_path[MGAME_COUNT][1024];

int gamedata_open_game(s32 game, const char *path, char *err, size_t errlen)
{
    if (game < 0 || game >= MGAME_COUNT || !path) {
        snprintf(err, errlen, "no such game");
        return 1;
    }
    if (s_open & (1u << game)) return strcmp(s_open_path[game], path) ? (snprintf(err, errlen, "another source of it is open"), 1) : 0;
    int r = 1;
    switch (game) {
    case MGAME_SSB64:
        r = ssb64_rom_open(path, err, errlen);
        if (!r) s_rom_open = true;
        break;
    case MGAME_MELEE: r = melee_open(path, err, errlen); break;
    case MGAME_BRAWL: r = brawl_open(path, err, errlen); break;
    case MGAME_SM4SH: r = sm4sh_open(path, err, errlen); break;
    case MGAME_ULTIMATE: {
        // Its preparation first (ultprep.h; quick when it's done: stats and the stamps): a data.arc opened without the label lists
        // can't name its fighters (fsession.c ult_content_load would leave the game out), and one replaced at the same path since
        // the last preparation needs its own. The library's import has run it already (with its progress on the card).
        if (ultprep_needed(path)) {
            char pe[256] = "";
            if (ultprep_run(path, NULL, NULL, pe, sizeof pe)) {
                snprintf(err, errlen, "preparing Ultimate failed: %s", pe);
                break;
            }
        }
        // The extraction tree, the label lists and the ACMD default to the import cache's ultimate/ tree;
        // $ULT_EXTRACT_DIR, $ULT_LABELS_DIR and $ULT_ACMD_DIR name others (smcache bench keeps them on the real
        // root while it times a scratch cache).
        const char *acmd = getenv("ULT_ACMD_DIR");
        if (acmd && *acmd) ult_set_acmd_dir(acmd);
        const char *xd = getenv("ULT_EXTRACT_DIR"), *ld = getenv("ULT_LABELS_DIR");
        r = ult_open(path, xd && *xd ? xd : NULL, ld && *ld ? ld : NULL, err, errlen);
        break;
    }
    }
    if (!r) {
        s_open |= 1u << game;
        snprintf(s_open_path[game], sizeof s_open_path[game], "%s", path);
    }
    static const char *const kOpeners[MGAME_COUNT] = { "ssb64_rom_open", "melee_open", "brawl_open", "sm4sh_open", "ult_open" };
    char what[64];
    snprintf(what, sizeof what, "the game opens (%s)", kOpeners[game]);
    importreport_check(!r, what, "opened", "%s", r ? err : "opened");
    return r;
}

bool gamedata_is_open(s32 game) { return game >= 0 && game < MGAME_COUNT && (s_open & (1u << game)); }
const char *gamedata_open_path(s32 game) { return gamedata_is_open(game) ? s_open_path[game] : NULL; }

static const char *const kGameNames[MGAME_COUNT] = { "SSB64", "Melee", "Brawl", "Smash 4", "Ultimate" };

u32 gamedata_open(const GameDataPaths *p, u32 want)
{
    u32 got = 0;
    char err[256];
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        if (!(want & (1u << g))) continue;
        const char *path = gamedata_path(p, g);
        if (!path) {
            fprintf(stderr, "gamedata: %s: not found (no library entry, flag or variable names it)\n", kGameNames[g]);
            continue;
        }
        if (!gamedata_open_game(g, path, err, sizeof err)) got |= 1u << g;
        else fprintf(stderr, "gamedata: %s: %s\n", kGameNames[g], err);
        char what[48];
        snprintf(what, sizeof what, "open %s", kManifestGameKeys[g]);
        loadtrace_mark(what);
    }
    return got;
}

void gamedata_close(void)
{
    if (s_rom_open) ssb64_rom_close();
    s_rom_open = false;
    s_open &= ~(1u << MGAME_SSB64);
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        free(s_part[g]);
        s_part[g] = NULL;
    }
}

u32 gamedata_parse_games(const char *list)
{
    u32 bits = 0;
    for (const char *p = list; p && *p;) {
        const char *comma = strchr(p, ',');
        size_t n = comma ? (size_t)(comma - p) : strlen(p);
        s32 g = -1;
        for (s32 k = 0; k < MGAME_COUNT; k++)
            if (strlen(kManifestGameKeys[k]) == n && !strncmp(p, kManifestGameKeys[k], n)) g = k;
        if (g < 0) return 0;
        bits |= 1u << g;
        p = comma ? comma + 1 : NULL;
    }
    return bits;
}

s32 gamedata_parse_game(const char *name)
{
    u32 b = gamedata_parse_games(name);
    for (s32 g = 0; g < MGAME_COUNT; g++)
        if (b == 1u << g) return g;
    return -1;
}

// --- the local content -------------------------------------------------------------------------------

SessionContent *gamedata_build_part(s32 game, const Manifest *m)
{
    if (!gamedata_is_open(game)) return NULL;
    SessionContent *part = malloc(sizeof *part);
    gamedata_left_out(game, NULL, NULL);
    session_content_part_load(part, m, game);
    return part;
}

void gamedata_publish_part(s32 game, SessionContent *part)
{
    if (game < 0 || game >= MGAME_COUNT) {
        free(part);
        return;
    }
    free(s_part[game]);
    s_part[game] = part;
}

const SessionContent *gamedata_part(s32 game) { return game >= 0 && game < MGAME_COUNT ? s_part[game] : NULL; }

static char s_why[MGAME_COUNT][96], s_why_hint[MGAME_COUNT][192];   // (written by the part's build: an importer thread with the game's lock, or start-up)
const char *gamedata_left_out_why(s32 game) { return game >= 0 && game < MGAME_COUNT ? s_why[game] : ""; }
const char *gamedata_left_out_hint(s32 game) { return game >= 0 && game < MGAME_COUNT ? s_why_hint[game] : ""; }
void gamedata_left_out(s32 game, const char *why, const char *hint)
{
    if (game < 0 || game >= MGAME_COUNT) return;
    snprintf(s_why[game], sizeof s_why[game], "%s", why ? why : "");
    snprintf(s_why_hint[game], sizeof s_why_hint[game], "%s", hint ? hint : "");
}

u32 gamedata_build_parts(const Manifest *m, u32 games)
{
    u32 got = 0;
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        if (!(games & (1u << g)) || !gamedata_is_open(g)) continue;
        SessionContent *part = gamedata_build_part(g, m);
        if (part && (part->games & (1u << g))) got |= 1u << g;
        gamedata_publish_part(g, part);
        char what[48];
        snprintf(what, sizeof what, "content %s", kManifestGameKeys[g]);
        loadtrace_mark(what);
    }
    return got;
}

static u32 s_game_mask = GAMEDATA_ALL_GAMES;

void gamedata_set_game_mask(u32 games) { s_game_mask = games & GAMEDATA_ALL_GAMES ? games & GAMEDATA_ALL_GAMES : GAMEDATA_ALL_GAMES; }
u32 gamedata_game_mask(void) { return s_game_mask; }

void gamedata_parts(const SessionContent *parts[MGAME_COUNT])
{
    for (s32 g = 0; g < MGAME_COUNT; g++) parts[g] = s_game_mask >> g & 1 ? s_part[g] : NULL;
}

static SessionThemeSet *s_themes;

void gamedata_set_themes(const SessionThemeSet *set)
{
    if (!set) {
        free(s_themes);
        s_themes = NULL;
        return;
    }
    if (!s_themes) s_themes = malloc(sizeof *s_themes);
    *s_themes = *set;
}

const SessionThemeSet *gamedata_themes(void) { return s_themes; }

// The user's picks (data/picks.toml; picks.h), NULL none: every game's stages.
static Picks *s_picks;

void gamedata_set_picks(const Picks *p)
{
    if (!p) {
        free(s_picks);
        s_picks = NULL;
        return;
    }
    if (!s_picks) s_picks = malloc(sizeof *s_picks);
    *s_picks = *p;
}

const Picks *gamedata_picks(void) { return s_picks; }

bool gamedata_load_picks(const char *path, const char *data_dir)
{
    char def[1024], err[400];
    bool explicit_path = path != NULL;
    if (!path) {
        snprintf(def, sizeof def, "%s/picks.toml", data_dir ? data_dir : "data");
        path = def;
        FILE *f = fopen(path, "rb");
        if (!f) {
            gamedata_set_picks(NULL);
            return true;   // no picks file: every stage
        }
        fclose(f);
    }
    Picks *p = malloc(sizeof *p);
    bool ok = picks_load(p, path, err, sizeof err) == 0;
    if (ok) {
        s32 n = 0;
        for (s32 i = 0; i < p->nsources; i++) n += p->src[i].nstages;
        fprintf(stderr, "picks: %s: %d stage picks in %d sources\n", path, (int)n, (int)p->nsources);
        gamedata_set_picks(p);
    } else {
        fprintf(stderr, "picks: %s; every stage is offered\n", err);
        gamedata_set_picks(NULL);
    }
    free(p);
    // the game songs' odds beside them (data/music/game_songs.toml)
    gamedata_load_game_songs(NULL, data_dir);
    // and the songs' copies in the other games (data/music/track_equiv.toml: the games' picked tracks, and the titles of the tracks the matches play)
    gamedata_load_track_equiv(NULL, data_dir);
    return ok || !explicit_path;
}

// The game songs' odds (data/music/game_songs.toml; picks.h GameSongs), NULL none: equal shares.
static GameSongs *s_game_songs;

bool gamedata_load_game_songs(const char *path, const char *data_dir)
{
    char def[1024], err[400];
    bool explicit_path = path != NULL;
    free(s_game_songs);
    s_game_songs = NULL;
    if (!path) {
        snprintf(def, sizeof def, "%s/music/game_songs.toml", data_dir ? data_dir : "data");
        path = def;
        FILE *f = fopen(path, "rb");
        if (!f) return true;   // none: every game song's default
        fclose(f);
    }
    GameSongs *gs = malloc(sizeof *gs);
    if (gamesongs_load(gs, path, err, sizeof err) == 0) {
        fprintf(stderr, "game music odds: %s: %d game songs\n", path, (int)gs->n);
        s_game_songs = gs;
        return true;
    }
    fprintf(stderr, "game music odds: %s; the game songs share equally\n", err);
    free(gs);
    return !explicit_path;
}

// The same song in several games (data/music/track_equiv.toml; picks.h TrackEquiv), NULL none: each pick plays from its own game only.
static TrackEquiv *s_equiv;

const TrackEquiv *gamedata_track_equiv(void) { return s_equiv; }

bool gamedata_load_track_equiv(const char *path, const char *data_dir)
{
    char def[1024], err[400];
    bool explicit_path = path != NULL;
    free(s_equiv);
    s_equiv = NULL;
    if (!path) {
        snprintf(def, sizeof def, "%s/music/track_equiv.toml", data_dir ? data_dir : "data");
        path = def;
        FILE *f = fopen(path, "rb");
        if (!f) return true;   // none: no copies
        fclose(f);
    }
    TrackEquiv *t = malloc(sizeof *t);
    if (trackequiv_load(t, path, err, sizeof err) == 0) {
        fprintf(stderr, "track equiv: %s: %d songs\n", path, (int)t->n);
        s_equiv = t;
        return true;
    }
    fprintf(stderr, "track equiv: %s; each picked track plays from its own game only\n", err);
    free(t);
    return !explicit_path;
}

bool gamedata_track_title(s32 game, const char *id, char *out, size_t n) { return trackequiv_title(s_equiv, game, id, out, n); }

// The stage select's stage list (data/stage_select.toml; picks.h StageList), NULL none: no stacks.
static StageList *s_stagelist;

void gamedata_set_stage_list(const StageList *l)
{
    if (!l) {
        free(s_stagelist);
        s_stagelist = NULL;
        return;
    }
    if (!s_stagelist) s_stagelist = malloc(sizeof *s_stagelist);
    *s_stagelist = *l;
}

const StageList *gamedata_stage_list(void) { return s_stagelist; }

bool gamedata_load_stage_list(const char *path, const char *data_dir)
{
    char def[1024], err[400];
    bool explicit_path = path != NULL;
    if (!path) {
        snprintf(def, sizeof def, "%s/stage_select.toml", data_dir ? data_dir : "data");
        path = def;
        FILE *f = fopen(path, "rb");
        if (!f) {
            gamedata_set_stage_list(NULL);
            return true;   // no list: every offered stage a tile of its own
        }
        fclose(f);
    }
    StageList *l = malloc(sizeof *l);
    bool ok = stagelist_load(l, path, err, sizeof err) == 0;
    if (ok) {
        fprintf(stderr, "stage list: %s: %d stacks\n", path, (int)l->n);
        gamedata_set_stage_list(l);
    } else {
        fprintf(stderr, "stage list: %s; every offered stage is a tile of its own\n", err);
        gamedata_set_stage_list(NULL);
    }
    free(l);
    return ok || !explicit_path;
}

// The song library the picked tracks' metadata comes from (theme.h; NULL: their ids and games only).
static SongLib *s_songs;
void gamedata_set_songs(SongLib *lib) { s_songs = lib; }

bool gamedata_resolve_picks(const SessionContent *c, SessionPicks *out)
{
    memset(out, 0, sizeof *out);
    if (!s_picks && !s_stagelist) return false;
    if (s_picks) picks_resolve(s_picks, c, out);
    if (s_songs) picks_set_meta(out, s_songs);
    picks_set_music(out, s_game_songs);
    stagelist_resolve(s_stagelist, c, out);
    picks_set_css(out, s_picks, s_equiv);
    return out->games != 0 || out->nstacks != 0 || out->ncss != 0;
}

int gamedata_content(SessionContent *c, const Manifest *m, u32 flags, char *err, size_t errlen)
{
    const SessionContent *parts[MGAME_COUNT];
    gamedata_parts(parts);
    int r = session_content_assemble(c, m, parts, NULL, flags, err, errlen);
    if (r == 0 && (s_picks || s_stagelist)) {
        SessionPicks *sp = malloc(sizeof *sp);
        if (gamedata_resolve_picks(c, sp)) session_content_apply_picks(c, sp);
        free(sp);
    }
    if (r == 0) session_content_attach_themes(c, s_themes);
    return r;
}
