// ult_costume.c — Ultimate's costume names and calls from ui_chara_db (ult_costume.h).
#include "ult_costume.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ult_fighter.h"
#include "ult_fighters.h"
#include "ult_fs.h"
#include "ult_hash.h"
#include "ult_prc.h"

#define CHARA_DB "ui/param/database/ui_chara_db.prc"

static struct {
    const UltFs *fs;     // the data it was read from (another open reads it again)
    bool tried, ok;
    UltPrc prc;
} s_db;

static const UltParam *rows(void)
{
    const UltGame *g = ult_loader();
    if (!g || !g->fs) return NULL;
    if (s_db.fs != g->fs) {
        if (s_db.ok) ult_prc_free(&s_db.prc);
        memset(&s_db, 0, sizeof s_db);
        s_db.fs = g->fs;
    }
    if (!s_db.tried) {
        s_db.tried = true;
        u32 n = 0;
        u8 *d = ult_fs_read(g->fs, CHARA_DB, &n);
        char err[128];
        s_db.ok = d && ult_prc_parse(d, n, &s_db.prc, err, sizeof err);
        if (!s_db.ok) fprintf(stderr, "ult_costume: %s unreadable%s%s\n", CHARA_DB, d ? ": " : "", d ? err : "");
        free(d);
    }
    return s_db.ok ? ult_prc_getn(&s_db.prc.root, "db_root") : NULL;
}

static s64 field_int(const UltParam *r, const char *fmt, s32 k)
{
    char key[40];
    snprintf(key, sizeof key, fmt, (int)k);
    const UltParam *p = ult_prc_getn(r, key);
    return p ? ult_prc_int(p) : 0;
}

static u64 field_hash(const UltParam *r, const char *fmt, s32 k)
{
    char key[40];
    snprintf(key, sizeof key, fmt, (int)k);
    const UltParam *p = ult_prc_getn(r, key);
    return p && p->type == ULT_P_HASH ? p->h : 0;
}

// A row by its fighter_kind ("fighter_kind_<kind>") or, kind NULL, by its name_id
static const UltParam *row_of(const UltParam *db, const char *kind, const char *name_id)
{
    char fk[64];
    u64 want = 0;
    if (kind) snprintf(fk, sizeof fk, "fighter_kind_%s", kind), want = ult_hash40(fk);
    for (u32 i = 0; db && i < db->n; i++) {
        const UltParam *r = ult_prc_at(db, i);
        const UltParam *p = r ? ult_prc_getn(r, kind ? "fighter_kind" : "name_id") : NULL;
        if (!p) continue;
        if (kind ? p->type == ULT_P_HASH && p->h == want : p->s && !strcmp(p->s, name_id)) return r;
    }
    return NULL;
}

bool ult_costume_info(s32 kind, s32 slot, UltCostumeInfo *out)
{
    memset(out, 0, sizeof *out);
    const char *k = ult_kind_name(kind);
    const UltParam *db = k && slot >= 0 && slot < 8 ? rows() : NULL;
    if (!db) return false;
    const bool climber = !strcmp(k, "popo") || !strcmp(k, "nana");
    const bool pokemon = !strcmp(k, "pzenigame") || !strcmp(k, "pfushigisou") || !strcmp(k, "plizardon");
    const UltParam *nr = climber ? row_of(db, NULL, "ice_climber") : row_of(db, k, NULL);
    const UltParam *cr = pokemon ? row_of(db, NULL, "ptrainer") : nr;   // (the Trainer's calls)
    if (!nr || !cr || slot >= field_int(nr, "color_num", 0)) return false;
    const UltParam *nid = ult_prc_getn(nr, "name_id");
    if (nid && nid->s) snprintf(out->name_id, sizeof out->name_id, "%s", nid->s);
    out->name_index = (s32)field_int(nr, "n%02d_index", slot);
    const s32 ci = (s32)field_int(cr, "c%02d_index", slot);
    const u64 base = field_hash(cr, "characall_label_c%02d", 0), own = ci >= 0 && ci < 8 ? field_hash(cr, "characall_label_c%02d", ci) : 0;
    if (own && own != base) out->call = own;
    else if (base && out->name_index > 0 && cr == nr) {
        char suf[8];
        snprintf(suf, sizeof suf, "_c%02d", (int)out->name_index);
        out->call_alt = ult_hash40_append(base, suf);
    }
    return true;
}
