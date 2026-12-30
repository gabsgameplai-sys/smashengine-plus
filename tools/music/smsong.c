// smsong — the music tool's engine helper (tools/music/README.md; FRONTEND §3.12 "Song metadata"). Never plays.
//
//   smsong gain [--store] FILE...   each audio file's loudness measured as the theme player measures it
//                                   (au_clip_loudness, normalised to AU_CLIP_TARGET_DB with peaks under
//                                   AU_CLIP_PEAK_CEILING), one JSON line each; --store keeps the gain in the import
//                                   cache under the theme player's key (themes/gain, by content hash), so the first
//                                   play has no measuring hitch. The file itself is never changed.
//   smsong games [--store] [--fresh] [--games LIST] [--own] [GAMEDATA flags]
//                                   the games' own stage music (au_musnorm.h) as the app normalises it: each stage's
//                                   picked tracks (data/picks.toml stage_tracks; --own adds each picked stage's own
//                                   track), played through its game's audio adapter into a silent mixer, measured
//                                   (the cache's measure when there is one; --fresh measures again). One line each:
//                                   the stream's loudness and peak, the adapter's level, the level heard before
//                                   (dBFS), the gain and the level after. --store keeps fresh measures in the cache
//                                   (<game>/musicgain), so the first play has nothing to measure. Never plays.
//   smsong check DIR                load DIR as the app loads a themes folder (theme.h: every theme, songs.toml):
//                                   each theme's id, files and song metadata as the popups show it, the library's
//                                   errors; exit 1 when a theme or the library doesn't load.
//   smsong parse FILE               one theme.toml through the engine's parser (theme_parse): a JSON line (ok, the
//                                   error at its line, or the name, background and files); exit 1 when it fails.
//                                   The theme editor (tools/music) runs it on every write before it lands.
//   smsong pool [--content DIR] [--picks FILE] [--game-songs FILE] [--theme NAME] [--games LIST] [GAMEDATA flags]
//                                   every stage's music as a match draws it (FRONTEND §3.12 "Music (2026-12-23)"): the content
//                                   assembled as the app's (the picks, data/music/game_songs.toml, the themes of DIR and the
//                                   samples, the library, its night playlist), the room on THEME (default "Default"; every normal
//                                   theme draws alike), the playlist, and each stage's candidates (party_music_pool: the game's,
//                                   then the day's picks of the stage's game, kind "pick", then the night's playlist) with their
//                                   chance by day and at night (millionths) and a game track's share. One JSON object. The music tool's pool page shows it.
//   smsong parse --game-songs FILE  data/music/game_songs.toml through its parser (gamesongs_parse): ok and the count.
//   smsong parse --playlist FILE    a playlist.toml through its parser (theme_playlist_parse): ok and the ids.
//   smsong parse --lib FILE         the same for a songs.toml (theme_songlib_parse): ok and the song count.
//                                   Both also check each song's `end` against its audio file's length (the file
//                                   next to it: a theme's own, or the content folder's for songs.toml and "song:"
//                                   refs): an end past the file is an error at the end's line.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "au_clip.h"
#include "au_musnorm.h"
#include "brawl_audio.h"
#include "fsession.h"
#include "gamedata.h"
#include "manifest.h"
#include "melee_audio.h"
#include "melee_sound.h"
#include "melee_stage.h"
#include "picks.h"
#include "sm4sh_audio.h"
#include "sm_cache.h"
#include "theme.h"
#include "ult_audio.h"

static u8 *read_all(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *b = n > 0 ? malloc((size_t)n) : NULL;
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) free(b), b = NULL;
    fclose(f);
    if (b) *len = (size_t)n;
    return b;
}

static void json_str(const char *s)
{
    putchar('"');
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') printf("\\%c", *s);
        else if ((u8)*s < 0x20) printf("\\u%04x", (u8)*s);
        else putchar(*s);
    }
    putchar('"');
}

static int gain(int argc, char **argv)
{
    bool store = false;
    int bad = 0;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--store")) {
            store = true;
            continue;
        }
        size_t n = 0;
        u8 *b = read_all(argv[i], &n);
        u32 frames = 0, ch = 0, rate = 0;
        s16 *pcm = b ? au_clip_decode(b, n, &frames, &ch, &rate) : NULL;
        printf("{\"file\": ");
        json_str(argv[i]);
        if (!pcm) {
            printf(", \"error\": \"%s\"}\n", b ? "not a WAV, OGG or MP3 the engine decodes" : "unreadable");
            free(b);
            bad++;
            continue;
        }
        f32 peak, ld = au_clip_loudness(pcm, frames, ch, rate, &peak);
        f32 g = au_clip_norm_gain(ld, peak, AU_CLIP_TARGET_DB, AU_CLIP_PEAK_CEILING);
        bool stored = false;
        if (store && sm_cache_enabled()) {
            // the theme player's key (themeplay.c file_gain): the file's content hash and length
            u64 h = sm_hash64(b, n, 0x54484D46ull);
            if (!h) h = 1;
            char item[40];
            snprintf(item, sizeof item, "%016llx-%llu", (unsigned long long)h, (unsigned long long)n);
            SmCacheKey k = { "themes", "gain", item, 0x5447u, THEME_GAIN_VERSION };
            stored = sm_cache_put(&k, &g, sizeof g);
        }
        printf(", \"seconds\": %.2f, \"channels\": %u, \"rate\": %u, \"loudness_db\": %.2f, \"peak\": %.3f, \"gain\": %.3f, \"stored\": %s}\n",
               (double)frames / (double)(rate ? rate : 1), ch, rate, (double)ld, (double)peak, (double)g, stored ? "true" : "false");
        free(pcm);
        free(b);
    }
    return bad ? 1 : 0;
}

// An audio file's length in seconds (au_clip's decoder), 0 when it isn't there or doesn't decode.
static f64 file_seconds(const char *path)
{
    size_t n = 0;
    u8 *b = read_all(path, &n);
    AuClipStream *c = b ? au_clip_stream_open(b, n, false, 1.0F) : NULL;
    const f64 t = au_clip_stream_length(c);
    au_clip_stream_close(c);
    free(b);
    return t;
}

// The folder a file is in ("." for a bare name).
static void dir_of(const char *path, char *out, size_t n)
{
    const char *sl = strrchr(path, '/');
    if (!sl) snprintf(out, n, ".");
    else snprintf(out, n, "%.*s", (int)(sl - path), path);
}

// A song's end against its file (dir/rel): "line N: ..." in err when it is past the file's end. A file that isn't here or
// doesn't decode (a video, a game's track) isn't checked: the player ends it at the file's end.
static bool end_fits(const char *dir, const char *rel, f32 end, u16 line, char *err, size_t n)
{
    char p[1200];
    snprintf(p, sizeof p, "%s/%s", dir, rel);
    const f64 len = file_seconds(p);
    if (len > 0.0 && (f64)end > len + 0.05) {
        snprintf(err, n, "line %d: end %.3f s is past the end of %s (%.3f s)", (int)line, (double)end, rel, len);
        return false;
    }
    return true;
}

static int parse_fail(const char *err)
{
    printf("{\"ok\": false, \"error\": ");
    json_str(err);
    printf("}\n");
    return 1;
}

// A songs.toml through theme_songlib_parse (and its ends against the files).
static int parse_lib(const char *path, const char *text)
{
    SongLib *lib = calloc(1, sizeof *lib);
    char err[300], dir[1024];
    if (!lib) return parse_fail("out of memory");
    dir_of(path, dir, sizeof dir);
    int r = theme_songlib_parse(lib, text, err, sizeof err);
    for (s32 i = 0; !r && i < lib->nsongs; i++)
        if (lib->songs[i].has_end && !end_fits(dir, lib->songs[i].file, lib->songs[i].end, lib->songs[i].end_line, err, sizeof err)) r = -1;
    const s32 n = lib->nsongs;
    theme_songlib_free(lib);
    if (r) return parse_fail(err);
    printf("{\"ok\": true, \"songs\": %d}\n", (int)n);
    return 0;
}

// One theme.toml text through the engine's own parser (theme_parse): one JSON line, exit 1 when it doesn't parse.
static int parse(const char *path, bool lib)
{
    size_t n = 0;
    u8 *b = read_all(path, &n);
    char *text = b ? malloc(n + 1) : NULL;
    if (!text) {
        printf("{\"ok\": false, \"error\": \"unreadable\"}\n");
        free(b);
        return 1;
    }
    memcpy(text, b, n);
    text[n] = 0;
    free(b);
    if (lib) {
        const int rl = parse_lib(path, text);
        free(text);
        return rl;
    }
    static ThemeDef d;
    char err[300], dir[1024], up[1024];
    int r = theme_parse(&d, text, err, sizeof err);
    free(text);
    dir_of(path, dir, sizeof dir);
    dir_of(dir, up, sizeof up);   // (the content folder: its songs.toml has the "song:" refs' files)
    SongLib *sl = NULL;
    for (s32 i = 0; !r && i < d.nsongs; i++) {
        const ThemeSong *sg = &d.songs[i];
        if (!sg->has_end || sg->file < 0 || sg->file >= d.nfiles) continue;
        const char *f = d.files[sg->file];
        if (!strncmp(f, "song:", 5)) {
            if (!sl) sl = theme_songlib_load(up, err, sizeof err);
            const SongLibSong *ls = sl ? theme_songlib_song(sl, f + 5) : NULL;
            if (ls && !end_fits(up, ls->file, sg->end, sg->end_line, err, sizeof err)) r = -1;
            if (!r && ls && ls->has_start && !sg->has_start && !(sg->end > ls->start))
                snprintf(err, sizeof err, "line %d: end %.3f s is before %s's start (%.3f s)", (int)sg->end_line, (double)sg->end, f, (double)ls->start), r = -1;
        } else if (!strchr(f, ':') && !end_fits(dir, f, sg->end, sg->end_line, err, sizeof err)) {
            r = -1;
        }
    }
    theme_songlib_free(sl);
    if (r) return parse_fail(err);
    printf("{\"ok\": true, \"name\": ");
    json_str(d.name);
    printf(", \"background\": ");
    json_str(d.bg < THEME_BG_COUNT ? kThemeBgNames[d.bg] : "?");
    printf(", \"files\": [");
    for (s32 i = 0; i < d.nfiles; i++) {
        if (i) printf(", ");
        json_str(d.files[i]);
    }
    printf("], \"featured\": %d, \"sounds\": %d, \"fallbacks\": %d, \"costume\": %d, \"props\": %d, \"songs\": %d}\n",
           (int)d.nfeatured, (int)d.nsounds, (int)d.nfallbacks, (int)d.ncostume, (int)d.nprops, (int)d.nsongs);
    return 0;
}

static int check(const char *dir)
{
    char err[300];
    int rc = 0;
    SongLib *lib = theme_songlib_load(dir, err, sizeof err);
    if (!lib) {
        printf("LIBRARY ERROR %s\n", err);
        rc = 1;
    } else {
        printf("LIBRARY %d songs, %d tracks\n", (int)lib->nsongs, (int)lib->ntracks);
        for (s32 i = 0; i < lib->ntracks; i++) {
            const char *k = lib->tracks[i].key, *c = strchr(k, ':');
            s32 g = -1;
            for (s32 j = 0; c && j < MGAME_COUNT; j++)
                if (strlen(kManifestGameKeys[j]) == (size_t)(c - k) && !strncmp(k, kManifestGameKeys[j], (size_t)(c - k))) g = j;
            SessionSong m;
            theme_songlib_track(lib, g, c ? c + 1 : k, &m);
            printf("TRACK %s | %s | %s | art %d\n", k, m.title, m.artist, (int)m.art);
        }
    }
    theme_songlib_free(lib);
    ThemeLib tl;
    memset(&tl, 0, sizeof tl);
    const char *dirs[1] = { dir };
    theme_lib_scan(&tl, dirs, 1);
    if (tl.errors[0]) {
        printf("THEME ERRORS %s\n", tl.errors);
        rc = 1;
    }
    for (s32 i = 0; i < tl.n; i++) {
        const Theme *t = tl.t[i];
        SessionTheme st;
        theme_session(t, &st);
        s32 have = 0;
        for (s32 f = 0; f < t->def.nfiles; f++) have += t->fhash[f] != 0;
        printf("THEME %s | %s | id %016llx | files %d/%d | menu %d | songs %d | night playlist %d\n", t->folder, t->def.name,
               (unsigned long long)t->id, (int)have, (int)t->def.nfiles, (int)t->def.menu, (int)st.nsongs, (int)st.nplay);
        for (s32 f = 0; f < t->def.nfiles; f++)
            if (!t->fhash[f]) printf("  MISSING %s\n", t->def.files[f]);
        for (s32 k = 0; k < st.nsongs; k++)
            printf("  SONG %s | %s | %s | art %s\n", t->def.files[st.sfile[k]], st.song[k].title, st.song[k].artist,
                   st.song[k].art >= 0 ? t->def.files[st.song[k].art] : "-");
        for (s32 k = 0; k < st.nplay; k++) printf("  NIGHT %s\n", t->def.files[st.play[k]]);
    }
    theme_lib_free(&tl);
    return rc;
}

// --- the games' own music -------------------------------------------------------------------------------

typedef struct GameAd {
    AuMixer mix;
    void *self;
    AuGame g;
    s32 mgame;
} GameAd;

// The game's adapter for its stage with `song` (NULL: the stage's own), music only (no fighters): what the app
// builds for a match on that stage (audio.c game_setup / melee_setup).
static bool adapter_open(GameAd *ad, const SessionStage *st, const char *song)
{
    memset(ad, 0, sizeof *ad);
    au_mix_init(&ad->mix);
    ad->mgame = st->game;
    AuSetup su;
    memset(&su, 0, sizeof su);
    for (s32 i = 0; i < AU_SETUP_FIGHTERS; i++) su.fighter_kinds[i] = -1;
    su.music = true;
    su.stage = st->gkind;
    su.song = song;
    switch (st->game) {
    case MGAME_MELEE: {
        MeleeAudioSetup ms;
        memset(&ms, 0, sizeof ms);
        for (s32 i = 0; i < 8; i++) ms.fighter_kinds[i] = -1;
        ms.stage = melee_stage_name(st->gkind);
        MeleeAudio *a = melee_audio_create(&ad->mix, &ms);
        if (!a) break;
        ad->self = a, ad->g = melee_audio_game(a);
        if (song) melee_audio_set_song(a, song);
        FxInst fi;   // the match's BGM event (melee_sound.h: the first tick's), roll 0: the stage's main song
        memset(&fi, 0, sizeof fi);
        fi.ev.game = SM_GAME_MELEE;
        fi.ev.kind = MELEE_EV_BGM;
        fi.ev.nargs = 1;
        ad->g.spawn(a, &fi);
        break;
    }
    case MGAME_BRAWL: {
        su.stage_name = match_brawl_stage(st->gkind);
        BrawlAudio *a = brawl_audio_create(&ad->mix, &su);
        if (a) ad->self = a, ad->g = brawl_audio_game(a);
        break;
    }
    case MGAME_SM4SH: {
        su.stage_name = match_sm4sh_stage(st->gkind);
        Sm4shAudio *a = sm4sh_audio_create(&ad->mix, &su);
        if (a) ad->self = a, ad->g = sm4sh_audio_game(a);
        break;
    }
    case MGAME_ULTIMATE: {
        su.stage_name = match_ult_stage(st->gkind);
        UltAudio *a = ult_audio_create(&ad->mix, &su);
        if (a) ad->self = a, ad->g = ult_audio_game(a);
        break;
    }
    default: break;
    }
    return ad->self != NULL;
}

static void adapter_close(GameAd *ad)
{
    if (ad->self && ad->g.destroy) ad->g.destroy(ad->self);
    ad->self = NULL;
}

static f32 db(f32 g) { return g > 0.0F ? 20.0F * log10f(g) : -100.0F; }

static int games(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    bool store = false, fresh = false, own = false;
    const char *games_arg = "ssb64,melee,brawl,sm4sh,ultimate";
    for (int i = 0; i < argc; i++) {
        if (gamedata_arg(&paths, argc, argv, &i)) continue;
        if (sm_cache_arg(argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--store")) store = true;
        else if (!strcmp(argv[i], "--fresh")) fresh = true;
        else if (!strcmp(argv[i], "--own")) own = true;
        else if (!strcmp(argv[i], "--games") && i + 1 < argc) games_arg = argv[++i];
        else {
            fprintf(stderr, "smsong games: unknown %s\n", argv[i]);
            return 2;
        }
    }
    static Manifest man;
    static SessionContent c;
    char err[256];
    if (manifest_load(&man, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) {
        fprintf(stderr, "smsong: manifest: %s\n", err);
        return 1;
    }
    gamedata_load_picks(NULL, SM_SOURCE_DIR "/data");
    u32 have = gamedata_open(&paths, gamedata_parse_games(games_arg));
    gamedata_build_parts(&man, have);
    if (gamedata_content(&c, &man, 0, err, sizeof err)) {
        fprintf(stderr, "smsong: content: %s\n", err);
        return 1;
    }
    printf("# target %.1f dBFS, peaks under %.2f, boost at most %.1f dB, %.0f s measured at most\n", (double)AU_CLIP_TARGET_DB,
           (double)AU_CLIP_PEAK_CEILING, (double)db(AU_MUSNORM_MAX_BOOST), (double)AU_MUSNORM_SECONDS);
    printf("%-9s %-14s %-24s %-34s %7s %6s %6s %6s %8s %7s %8s  %s\n", "game", "stage", "pick", "track", "stream", "peak", "secs",
           "level", "before", "gain", "after", "from");
    if (have & (1u << MGAME_SSB64))
        printf("%-9s %-14s %-24s %-34s  (sequenced music: the engine doesn't play it yet; nothing to measure)\n", "ssb64", "-", "-", "-");
    int bad = 0;
    for (s32 i = 0; i < c.nstages; i++) {
        const SessionStage *st = &c.stages[i];
        if (st->game == MGAME_SSB64 || !(have & (1u << st->game)) || !st->ok) continue;
        for (s32 t = own ? -1 : 0; t < (s32)st->ntracks; t++) {
            const char *pick = t < 0 ? NULL : st->tracks[t];
            GameAd ad;
            AuMusicSource src;
            bool ok = adapter_open(&ad, st, pick) && ad.g.music && ad.g.music(ad.self, &src);
            AuMusicLevel lv;
            bool hit = false, stored = false;
            if (ok && !fresh) ok = au_musnorm_cache_get(&src, &lv), hit = ok;
            if (!hit && ad.self && ad.g.music && ad.g.music(ad.self, &src)) {
                ok = au_musnorm_measure(&src, src.bytes, src.size, AU_MUSNORM_SECONDS, &lv);
                if (ok && store) stored = au_musnorm_cache_put(&src, &lv);
            }
            if (!ok) {
                printf("%-9s %-14s %-24s %-34s  (no music: the adapter didn't play it)\n", kManifestGameKeys[st->game], st->label,
                       pick ? pick : "(own)", "-");
                bad += pick != NULL;   // (a stage whose own music the adapter doesn't play yet isn't an error)
                adapter_close(&ad);
                continue;
            }
            f32 g = au_musnorm_gain(&lv, src.level), before = lv.loudness_db + db(src.level);
            printf("%-9s %-14s %-24s %-34s %7.1f %6.2f %6.0f %6.2f %8.1f %+6.1fdB %8.1f  %s\n", kManifestGameKeys[st->game], st->label,
                   pick ? pick : "(own)", src.id, (double)lv.loudness_db, (double)lv.peak, (double)lv.seconds, (double)src.level,
                   (double)before, (double)db(g), (double)(before + db(g)), hit ? "cache" : stored ? "measured, stored" : "measured");
            adapter_close(&ad);
        }
    }
    return bad ? 1 : 0;
}

// --- the music pool (smsong pool) -----------------------------------------------------------------------------------------------

static void pool_candidate(const SessionContent *c, const ThemeLib *lib, SongLib *songs, const SessionTheme *t, s32 stage, u8 o, u32 day, u32 night,
                           bool first)
{
    const SessionStage *ss = &c->stages[stage];
    const char *kind = "game", *ref = "*", *title = "", *artist = "";
    char buf[THEME_PATH_MAX];
    u16 share = 0;
    SessionSong pm;
    if (PARTY_TRACK_KIND(o) == PARTY_TRACK_PICK) {   // one of the stage's game's picked tracks (by day)
        const SessionCssTrack *pk = party_stage_pick(c, stage, PARTY_TRACK_INDEX(o));
        kind = "pick";
        snprintf(buf, sizeof buf, "%s:%s", pk ? kManifestGameKeys[pk->game] : "?", pk ? pk->id : "?");
        ref = buf;
        memset(&pm, 0, sizeof pm);
        if (pk && (theme_songlib_track(songs, pk->game, pk->id, &pm) || pm.title[0])) title = pm.title, artist = pm.artist;
    } else if (PARTY_TRACK_KIND(o) == PARTY_TRACK_GAME) {
        const u8 i = PARTY_TRACK_INDEX(o);
        if (i && i <= ss->ntracks) {
            ref = ss->tracks[i - 1];
            title = ss->tmeta[i - 1].title;
            artist = ss->tmeta[i - 1].artist;
            share = ss->tw[i - 1];
        } else
            kind = "own";
    } else {
        const s32 f = PARTY_TRACK_INDEX(o);
        const Theme *th = theme_lib_find(lib, t->id);
        snprintf(buf, sizeof buf, "%s", th && f < th->def.nfiles ? th->def.files[f] : t->flabel[f]);
        ref = buf;
        kind = !strncmp(buf, "song:", 5) ? "song" : "theme";
        for (s32 j = 0; j < t->nsongs && j < THEME_MAX_SONGS; j++)
            if (t->sfile[j] == f) title = t->song[j].title, artist = t->song[j].artist;
        if (!title[0]) title = t->flabel[f];
    }
    printf("%s{\"kind\": \"%s\", \"ref\": ", first ? "" : ", ", kind);
    json_str(ref);
    printf(", \"title\": ");
    json_str(title);
    printf(", \"artist\": ");
    json_str(artist);
    printf(", \"share\": %u, \"day_ppm\": %u, \"night_ppm\": %u}", (unsigned)share, (unsigned)day, (unsigned)night);
}

static int pool(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    const char *games_arg = "ssb64,melee,brawl,sm4sh,ultimate", *content = NULL, *picks = NULL, *game_songs = NULL, *theme = "Default";
    for (int i = 0; i < argc; i++) {
        if (gamedata_arg(&paths, argc, argv, &i)) continue;
        if (sm_cache_arg(argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--games") && i + 1 < argc) games_arg = argv[++i];
        else if (!strcmp(argv[i], "--content") && i + 1 < argc) content = argv[++i];
        else if (!strcmp(argv[i], "--picks") && i + 1 < argc) picks = argv[++i];
        else if (!strcmp(argv[i], "--game-songs") && i + 1 < argc) game_songs = argv[++i];
        else if (!strcmp(argv[i], "--theme") && i + 1 < argc) theme = argv[++i];
        else {
            fprintf(stderr, "smsong pool: unknown %s\n", argv[i]);
            return 2;
        }
    }
    static Manifest man;
    static SessionContent c;
    static ThemeLib lib;
    static SessionThemeSet set;
    static FsState st;
    char err[256], ud[1024], sd[1024];
    if (manifest_load(&man, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) {
        fprintf(stderr, "smsong: manifest: %s\n", err);
        return 1;
    }
    if (!gamedata_load_picks(picks, SM_SOURCE_DIR "/data")) return 1;
    if (game_songs && !gamedata_load_game_songs(game_songs, NULL)) return 1;
    char nd[1024];
    const char *dirs[3] = { theme_user_dir(content, ud, sizeof ud), theme_sample_dir(sd, sizeof sd), theme_night_dir(nd, sizeof nd) };
    theme_lib_scan(&lib, dirs, 3);
    SongLib *songs = theme_songlib_load(dirs[0], err, sizeof err);
    if (!songs) fprintf(stderr, "smsong: %s/songs.toml: %s\n", dirs[0], err);
    gamedata_set_songs(songs);
    const u64 first = theme_lib_named(&lib, theme);
    if (!first) fprintf(stderr, "smsong: no theme %s: the room has none\n", theme);
    theme_lib_set(&lib, &set, first);
    gamedata_set_themes(&set);
    u32 have = gamedata_open(&paths, gamedata_parse_games(games_arg));
    gamedata_build_parts(&man, have);
    if (gamedata_content(&c, &man, 0, err, sizeof err)) {
        fprintf(stderr, "smsong: content: %s\n", err);
        return 1;
    }
    memset(&st, 0, sizeof st);
    st.party.theme = (u8)(first && c.nthemes ? c.theme_first : 0xFF);
    const SessionTheme *t = party_theme(&st, &c);
    printf("{\"content\": ");
    json_str(dirs[0]);
    printf(", \"theme\": ");
    json_str(t ? t->label : "");
    // the night playlist as the room carries it (the songs every theme has; in its order)
    printf(", \"playlist\": [");
    const Theme *th = t ? theme_lib_find(&lib, t->id) : NULL;
    for (s32 k = 0; t && k < t->nplay; k++) {
        printf("%s", k ? ", " : "");
        json_str(th && t->play[k] < th->def.nfiles ? th->def.files[t->play[k]] : t->flabel[t->play[k]]);
    }
    printf("], \"stages\": [");
    s32 shown = 0;
    for (s32 i = 0; i < c.nstages; i++) {
        const SessionStage *ss = &c.stages[i];
        if (!ss->ok || session_stage_event_only(ss)) continue;
        u8 dopt[PARTY_MAX_POOL], nopt[PARTY_MAX_POOL];
        u32 dppm[PARTY_MAX_POOL], nppm[PARTY_MAX_POOL];
        const s32 nd = party_music_pool(&st, &c, i, false, dopt, dppm), nn = party_music_pool(&st, &c, i, true, nopt, nppm);
        char id[PICKS_ID_MAX] = "";
        picks_stage_id(ss->game, ss->gkind, id, sizeof id);
        printf("%s\n {\"game\": \"%s\", \"id\": ", shown++ ? "," : "", kManifestGameKeys[ss->game]);
        json_str(id);
        printf(", \"label\": ");
        json_str(ss->label);
        printf(", \"candidates\": [");
        // the game's come first in both lists, the same ones; then the day's picks (none at night), then the night's playlist (none by day)
        s32 ng = 0;
        while (ng < nd && PARTY_TRACK_KIND(dopt[ng]) == PARTY_TRACK_GAME) ng++;
        for (s32 k = 0; k < ng; k++) pool_candidate(&c, &lib, songs, t, i, dopt[k], dppm[k], nppm[k], k == 0);
        for (s32 k = ng; k < nd; k++) pool_candidate(&c, &lib, songs, t, i, dopt[k], dppm[k], 0, false);
        for (s32 k = ng; k < nn; k++) pool_candidate(&c, &lib, songs, t, i, nopt[k], 0, nppm[k], false);
        printf("]}");
    }
    printf("\n]}\n");
    theme_songlib_free(songs);
    return 0;
}

// playlist.toml through theme_playlist_parse (theme.h): one JSON line, its ids.
static int parse_playlist(const char *path)
{
    size_t len;
    u8 *text = read_all(path, &len);
    char *z = text ? malloc(len + 1) : NULL;   // (read_all's bytes aren't terminated)
    if (z) memcpy(z, text, len), z[len] = 0;
    free(text);
    if (!z) return parse_fail("can't read the file");
    char ids[THEME_MAX_PLAYLIST][48], err[300];
    s32 n = 0;
    const int r = theme_playlist_parse(z, ids, THEME_MAX_PLAYLIST, &n, err, sizeof err);
    free(z);
    if (r) return parse_fail(err);
    printf("{\"ok\": true, \"night\": [");
    for (s32 k = 0; k < n; k++) {
        printf("%s", k ? ", " : "");
        json_str(ids[k]);
    }
    printf("]}\n");
    return 0;
}

// data/music/game_songs.toml through gamesongs_parse (picks.h): one JSON line.
static int parse_game_songs(const char *path)
{
    GameSongs *gs = malloc(sizeof *gs);
    char err[300];
    if (!gs) return parse_fail("out of memory");
    const int r = gamesongs_load(gs, path, err, sizeof err);
    const s32 n = gs->n;
    free(gs);
    if (r) return parse_fail(err);
    printf("{\"ok\": true, \"songs\": %d}\n", (int)n);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc >= 2 && !strcmp(argv[1], "pool")) return pool(argc - 2, argv + 2);
    if (argc == 4 && !strcmp(argv[1], "parse") && !strcmp(argv[2], "--game-songs")) return parse_game_songs(argv[3]);
    if (argc == 4 && !strcmp(argv[1], "parse") && !strcmp(argv[2], "--playlist")) return parse_playlist(argv[3]);
    if (argc >= 2 && !strcmp(argv[1], "games")) return games(argc - 2, argv + 2);
    if (argc >= 3 && !strcmp(argv[1], "gain")) return gain(argc - 2, argv + 2);
    if (argc == 3 && !strcmp(argv[1], "check")) return check(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "parse")) return parse(argv[2], false);
    if (argc == 4 && !strcmp(argv[1], "parse") && !strcmp(argv[2], "--lib")) return parse(argv[3], true);
    fprintf(stderr, "usage: smsong gain [--store] FILE... | smsong games [--store] [--fresh] [--own] [--games LIST] " GAMEDATA_USAGE " | smsong check DIR | smsong parse [--lib] THEME.TOML|SONGS.TOML\n");
    return 2;
}
