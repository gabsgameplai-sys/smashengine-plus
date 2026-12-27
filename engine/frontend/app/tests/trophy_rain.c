// app_trophy_rain — the trophy rain themes without any game (backdrop_trophy_rain.c, trophyrain.h; data/themes/trophy_rain_*):
//   - the three shipped themes load and parse: their background, their `requires` and their menu music, a game's own track
//     ("game:<game>:<track>", theme.h theme_game_ref) that counts as present (a content hash of its own) but has no file;
//   - a theme background name maps to its backdrop (themebd_id) and the backdrop exists;
//   - without the game open the backdrop isn't made (a message, no crash), and the themes' drawing falls back: themebd_draw
//     is false, asked again it stays false without trying again (no GPU is touched on the way);
//   - the schedule steps: ten minutes at 60 Hz, a few trophies at a time, the same t the same drops, each trophy in range,
//     a new drop always starting above the top edge (its model loads out of sight) and at most one new drop per frame (one
//     model load at a time).
//   - then, for each game whose files are here (else that part is skipped): its menu track streams (gamesong.h): its first
//     seconds decode and aren't silence. Decoded only, never played.
// Drawing with the game's files is backdropshot --test <game>:trophy_rain's (a skip without them).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "backdrop.h"
#include "gamedata.h"
#include "gamesong.h"
#include "sm_path.h"
#include "theme.h"
#include "themebd.h"
#include "trophy_providers.h"
#include "trophy_sm4sh.h"
#include "trophy_brawl.h"
#include "trophyrain.h"

static int s_fail;
#define CHECK(c, ...)                                                                                                  \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL: ");                                                                                          \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
            s_fail++;                                                                                                  \
        }                                                                                                              \
    } while (0)

static const struct {
    const char *folder, *bg, *backdrop, *track;
    s32 game, bgid;
} kThemes[] = {
    { "trophy_rain_melee", "trophy_rain:melee", "melee:trophy_rain", "menu02", MGAME_MELEE, THEME_BG_TROPHY_MELEE },
    { "trophy_rain_brawl", "trophy_rain:brawl", "brawl:trophy_rain", "X19", MGAME_BRAWL, THEME_BG_TROPHY_BRAWL },
    { "trophy_rain_sm4sh", "trophy_rain:sm4sh", "sm4sh:trophy_rain", "CRS18_FigureMeikan", MGAME_SM4SH, THEME_BG_TROPHY_SM4SH },
};

static void themes(void)
{
    Theme *t = malloc(sizeof *t);
    for (size_t i = 0; i < sizeof kThemes / sizeof kThemes[0]; i++) {
        char dir[1024], err[256] = "";
        snprintf(dir, sizeof dir, "%s/themes/%s", sm_data_dir(), kThemes[i].folder);
        int r = theme_load(t, dir, err, sizeof err);
        CHECK(r == 0, "%s loads (%s)", kThemes[i].folder, err);
        if (r) continue;
        const ThemeDef *d = &t->def;
        CHECK(d->bg == kThemes[i].bgid && !strcmp(kThemeBgNames[d->bg], kThemes[i].bg), "%s: background %s", kThemes[i].folder, kThemes[i].bg);
        CHECK(d->requires == 1u << kThemes[i].game && d->games == 0, "%s: requires its game alone, never narrows the room", kThemes[i].folder);
        s32 g = -1;
        char track[64] = "";
        CHECK(d->menu >= 0 && theme_game_ref(d->files[d->menu], &g, track, sizeof track) && g == kThemes[i].game && !strcmp(track, kThemes[i].track),
              "%s: its menu music is the game's own %s", kThemes[i].folder, kThemes[i].track);
        CHECK(d->menu >= 0 && theme_file_kind(d->files[d->menu]) == THEME_FILE_AUDIO, "%s: the game's track is audio", kThemes[i].folder);
        char path[700];
        CHECK(d->menu >= 0 && t->fhash[d->menu] != 0 && !theme_file_path(t, d->menu, path, sizeof path),
              "%s: the track counts as present (its own hash) and has no file of ours", kThemes[i].folder);
        CHECK(d->nsongs >= 1 && d->songs[0].file == d->menu && d->songs[0].title[0], "%s: the track has its title ([[song]])", kThemes[i].folder);
        const char *id = themebd_id(kThemes[i].bg);
        CHECK(id && !strcmp(id, kThemes[i].backdrop) && backdrop_find(id) && backdrop_find(id)->game == kThemes[i].game,
              "%s: the background is backdrop %s", kThemes[i].folder, kThemes[i].backdrop);
    }
    free(t);
    // references: only a known game, a bare track id
    ThemeDef *d = malloc(sizeof *d);
    char err[200];
    CHECK(theme_parse(d, "name = \"x\"\nmenu_music = \"game:wii:menu\"\n", err, sizeof err) != 0, "an unknown game's track is refused");
    CHECK(theme_parse(d, "name = \"x\"\nmenu_music = \"game:melee:../x\"\n", err, sizeof err) != 0, "a track id with a path is refused");
    CHECK(theme_parse(d, "name = \"x\"\nbackground = \"trophy_rain:ultimate\"\n", err, sizeof err) != 0, "no Ultimate trophy rain");
    CHECK(theme_parse(d, "name = \"x\"\n[sounds]\nhit = \"game:melee:menu01\"\n", err, sizeof err) != 0, "a game's track isn't a sound replacement");
    free(d);
}

static void fallback(void)
{
    for (size_t i = 0; i < sizeof kThemes / sizeof kThemes[0]; i++) {
        const BackdropDesc *bd = backdrop_find(kThemes[i].backdrop);
        if (!bd) continue;
        char err[256] = "";
        Backdrop *b = bd->create(err, sizeof err);
        CHECK(!b && err[0], "%s: not made without the game (%s)", bd->id, err);
        if (b) bd->destroy(b);
        // the theme's drawing: false, and false again without another try (themebd.c remembers the failure)
        for (int f = 0; f < 3; f++) CHECK(!themebd_draw(kThemes[i].backdrop, f / 60.0, 1280, 720), "%s: themebd_draw falls back (frame %d)", bd->id, f);
    }
    themebd_shutdown();
}

static void schedule(void)
{
    const f32 aspect = 16.0F / 9.0F, tan_half = tanf(TROPHYRAIN_FOVY * 0.5F * 3.14159265F / 180.0F);
    const s32 ntrophies = 293;
    TrophyRainDrop prev[TROPHYRAIN_LANES], cur[TROPHYRAIN_LANES], again[TROPHYRAIN_LANES];
    int nprev = 0, min = 99, max = 0, starts = 0, over_one = 0, low = 0, bad = 0;
    f64 sum = 0;
    const int frames = 60 * 600;
    for (int f = 0; f <= frames; f++) {
        const f64 t = f / 60.0;
        int n = trophyrain_drops(t, ntrophies, aspect, cur);
        int m = trophyrain_drops(t, ntrophies, aspect, again);
        if (n != m) bad++;
        for (int i = 0; i < n && n == m; i++)   // (field by field: the struct has padding)
            if (cur[i].lane != again[i].lane || cur[i].cycle != again[i].cycle || cur[i].trophy != again[i].trophy || cur[i].x != again[i].x ||
                cur[i].y != again[i].y || cur[i].z != again[i].z || cur[i].yaw != again[i].yaw || cur[i].tilt_x != again[i].tilt_x)
                bad++;
        if (n < min) min = n;
        if (n > max) max = n;
        sum += n;
        int fresh = 0;
        for (int i = 0; i < n; i++) {
            const TrophyRainDrop *d = &cur[i];
            if (d->trophy < 0 || d->trophy >= ntrophies || d->z >= 0.0F || d->size <= 0.0F) bad++;
            if (i && cur[i].z < cur[i - 1].z) bad++;   // farthest first
            bool seen = false;
            for (int j = 0; j < nprev; j++) seen |= prev[j].lane == d->lane && prev[j].cycle == d->cycle;
            if (!seen && f) {
                fresh++, starts++;
                // it starts out of sight: its lowest point above the top edge at its depth
                if (d->y - 0.5F * d->size < -d->z * tan_half) low++;
            }
        }
        if (fresh > 1) over_one++;
        memcpy(prev, cur, sizeof cur);
        nprev = n;
    }
    const f64 avg = sum / (frames + 1);
    printf("trophy rain: %d..%d drops in view (%.2f on average), %d new drops in 10 minutes\n", min, max, avg, starts);
    CHECK(!bad, "every drop in range, sorted, and the same at the same t (%d off)", bad);
    CHECK(min >= 1 && max <= TROPHYRAIN_LANES && avg >= 2.5 && avg <= 4.5, "a few at a time (%d..%d, %.2f)", min, max, avg);
    CHECK(starts >= 140 && starts <= 160, "a new trophy every %.0f s (%d in 600 s)", TROPHYRAIN_PERIOD / TROPHYRAIN_LANES, starts);
    CHECK(!low, "every drop starts above the top edge (%d didn't)", low);
    CHECK(!over_one, "at most one new drop (one model load) per frame (%d frames had more)", over_one);
    CHECK(trophyrain_drops(1.0, 0, aspect, cur) == 0, "no trophies: no drops");
}

static void tracks(void)
{
    for (size_t i = 0; i < sizeof kThemes / sizeof kThemes[0]; i++) {
        const s32 g = kThemes[i].game;
        if (!gamedata_open(NULL, 1u << g)) {
            printf("trophy rain: SKIP %s's menu track (its files aren't here)\n", kManifestGameKeys[g]);
            continue;
        }
        char err[256] = "";
        GameSong *s = gamesong_open(g, kThemes[i].track, err, sizeof err);
        CHECK(s, "%s's menu track %s opens (%s)", kManifestGameKeys[g], kThemes[i].track, err);
        if (s) {
            AuStream st = gamesong_stream(s);
            static s16 buf[4096 * 2];
            u32 got = 0, want = st.rate * 4, loud = 0;
            while (got < want) {
                u32 n = st.read(st.user, buf, 4096);
                if (!n) break;
                for (u32 k = 0; k < n * 2; k++) loud += buf[k] > 512 || buf[k] < -512;
                got += n;
            }
            printf("trophy rain: %s %s: %u Hz, %.1f s decoded, level %.2f, %u loud samples\n", kManifestGameKeys[g], kThemes[i].track, st.rate,
                   (double)got / st.rate, (double)gamesong_level(s), loud);
            CHECK(got >= want && loud > want / 10, "%s's menu track decodes and isn't silence", kManifestGameKeys[g]);
            gamesong_close(s);
        }
        CHECK(!gamesong_open(g, "no_such_track", err, sizeof err), "%s: an unknown track is refused", kManifestGameKeys[g]);
        gamedata_close();
    }
}

int main(void)
{
    // the providers registered as the app does, but no game opened
    trophy_melee_register();
    trophy_brawl_register();
    trophy_sm4sh_register();
    themes();
    fallback();
    schedule();
    tracks();
    printf("app_trophy_rain: %s\n", s_fail ? "FAILED" : "ok");
    return s_fail ? 1 : 0;
}
