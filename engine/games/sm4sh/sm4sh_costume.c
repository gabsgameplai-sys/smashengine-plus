// sm4sh_costume.c — Smash 4's costume name entries from ui_character_db (sm4sh_costume.h).
#include "sm4sh_costume.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sm4sh_fs.h"
#include "sm4sh_game.h"
#include "sm4sh_param.h"

#define CHARA_DB "param/ui/ui_character_db.bin"
#define DB_FIELDS 53     // values per character
#define DB_KIND 6        // its fighter kind
#define DB_COLOURS 7     // its colour count
#define DB_NAME0 37      // costume 0's name entry; costume k's at DB_NAME0 + k
#define DB_COSTUMES 16

static struct {
    const Sm4shFs *fs;
    bool tried, ok;
    Sm4shParams p;
    u32 group;           // the table's group
} s_db;

static bool db(void)
{
    Sm4shFs *fs = sm4sh_loader_fs();
    if (!fs) return false;
    if (s_db.fs != fs) {
        if (s_db.ok) sm4sh_params_free(&s_db.p);
        memset(&s_db, 0, sizeof s_db);
        s_db.fs = fs;
    }
    if (!s_db.tried) {
        s_db.tried = true;
        u32 n = 0;
        u8 *d = sm4sh_fs_read(fs, CHARA_DB, &n);
        s_db.ok = d && sm4sh_params_parse(d, n, &s_db.p);
        free(d);
        for (u32 g = 0; s_db.ok && g < s_db.p.ngroups; g++)
            if (s_db.p.g[g].count > 0 && s_db.p.g[g].per_entry == DB_FIELDS) s_db.group = g + 1;
        if (s_db.ok && !s_db.group) {   // (another layout: names stay the fighters')
            sm4sh_params_free(&s_db.p);
            s_db.ok = false;
        }
        if (!s_db.ok) fprintf(stderr, "sm4sh_costume: %s unreadable or of another layout\n", CHARA_DB);
    }
    return s_db.ok;
}

static s32 field(u32 e, u32 k)
{
    const Sm4shParamValue *v = sm4sh_param_at(&s_db.p, s_db.group - 1, e, k);
    return v ? (s32)sm4sh_param_num(v) : -1;
}

s32 sm4sh_costume_name_index(s32 kind, s32 slot)
{
    if (kind < 0 || slot < 0 || slot >= DB_COSTUMES || !db()) return 0;
    const Sm4shParamGroup *g = &s_db.p.g[s_db.group - 1];
    for (u32 e = 0; e < (u32)g->count; e++) {
        if (field(e, DB_KIND) != kind) continue;
        if (slot >= field(e, DB_COLOURS)) return 0;
        const s32 i = field(e, DB_NAME0 + (u32)slot);
        return i > 0 ? i : 0;
    }
    return 0;
}
