// datamiss.c — see datamiss.h.
#include "datamiss.h"

#include <stdio.h>
#include <string.h>

#include "manifest.h"
#include "sm_gamefile.h"

static const char *const kGame[MGAME_COUNT] = { "SSB64", "MELEE", "BRAWL", "SMASH 4", "ULTIMATE" };

static const char *game_word(s32 game) { return game >= 0 && game < MGAME_COUNT ? kGame[game] : "A GAME"; }

static void last_part(const char *path, char *out, size_t n)
{
    if (!n) return;
    out[0] = 0;
    if (!path || !*path) return;
    const char *e = path + strlen(path);
    while (e > path && (e[-1] == '/' || e[-1] == '\\')) e--;
    const char *b = e;
    while (b > path && b[-1] != '/' && b[-1] != '\\') b--;
    snprintf(out, n, "%.*s", (int)(e - b), b);
}

void datamiss_file_name(const char *path, char *out, size_t n)
{
    last_part(path, out, n);
    for (char *c = out; n && *c; c++) *c = (char)(*c >= 'a' && *c <= 'z' ? *c - 32 : *c);
}

void datamiss_lost_text(s32 game, const char *path, char *out, size_t n)
{
    char name[96];
    datamiss_file_name(path, name, sizeof name);
    snprintf(out, n, "%s'S FILES CAN'T BE READ%s%s%s: RECONNECT ITS DRIVE OR PUT IT BACK (IT CARRIES ON ONCE THEY ARE THERE), OR ADD "
                     "IT AGAIN ON THE GAMES PAGE",
             game_word(game), name[0] ? " (" : "", name, name[0] ? ")" : "");
}

void datamiss_found_text(s32 game, char *out, size_t n) { snprintf(out, n, "%s'S FILES CAN BE READ AGAIN", game_word(game)); }

void datamiss_load_text(s32 game, const char *err, char *out, size_t n)
{
    (void)err;   // (the log has the details; the line says what to do)
    snprintf(out, n, "THE MATCH CAN'T LOAD: %s'S FILES CAN'T BE READ. RECONNECT THEM, OR PICK ANOTHER GAME'S FIGHTERS AND STAGE "
                     "(THE GAMES PAGE SAYS WHICH FILE)",
             game_word(game));
}

void datamiss_card_hint(s32 game, const char *path, char *out, size_t n)
{
    (void)game;
    char name[96];
    last_part(path, name, sizeof name);
    snprintf(out, n, "can't read %s any more: reconnect its drive (play carries on then) or drop it here again", name[0] ? name : "its files");
}

bool datamiss_poll(DataMiss *m, u64 now_ns)
{
    sm_gamefile_watch();
    const u32 serial = sm_gamefile_serial();
    if (serial == m->serial) return false;
    m->serial = serial;
    bool changed = false;
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        char path[512];
        const bool lost = sm_gamefile_is_lost((s32)(g + 1), path, sizeof path, NULL, 0);
        const bool was = m->lost >> g & 1u;
        if (lost == was) continue;
        m->lost ^= 1u << g;
        if (lost) datamiss_lost_text(g, path, m->line, sizeof m->line);
        else datamiss_found_text(g, m->line, sizeof m->line);
        m->until_ns = now_ns + DATAMISS_SHOW_NS;
        changed = true;
    }
    return changed;
}

void datamiss_load_failed(DataMiss *m, s32 game, const char *err, u64 loading, u64 now_ns)
{
    if (m->load_said == loading + 1) return;
    m->load_said = loading + 1;
    datamiss_load_text(game, err, m->line, sizeof m->line);
    m->until_ns = now_ns + DATAMISS_SHOW_NS;
    fprintf(stderr, "datamiss: the match can't load (%s): back to the character select\n", err && *err ? err : "its assets failed to build");
}

const char *datamiss_line(const DataMiss *m, u64 now_ns) { return m->line[0] && now_ns < m->until_ns ? m->line : NULL; }
