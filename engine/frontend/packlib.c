// packlib.c — the param pack library (packlib.h).
#include "packlib.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "sm_cache.h"

void packlib_free(PackLib *l)
{
    free(l->e);
    memset(l, 0, sizeof *l);
}

static u8 *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    if (n < 0 || n > SM_PACK_MAX_FILE) {
        fclose(f);
        return NULL;
    }
    u8 *b = malloc((size_t)n + 1);
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) free(b), b = NULL;
    fclose(f);
    if (b) b[n] = 0, *len = (size_t)n;
    return b;
}

u8 *packlib_read_text(const PackEntry *e, size_t *len) { return read_file(e->path, len); }

void packlib_scan(PackLib *l, const char *dir, bool shipped, bool cached, u32 *skipped)
{
    DIR *d = opendir(dir);
    if (!d) return;
    for (struct dirent *de; (de = readdir(d));) {
        size_t nl = strlen(de->d_name);
        if (de->d_name[0] == '.' || nl < 6 || strcmp(de->d_name + nl - 5, ".toml")) continue;
        char path[PACKLIB_PATH];
        snprintf(path, sizeof path, "%s/%s", dir, de->d_name);
        size_t len;
        u8 *text = read_file(path, &len);
        SmPack p;
        char err[160];
        if (!text || sm_pack_parse(&p, (const char *)text, len, err, sizeof err) != 0) {
            if (skipped) (*skipped)++;
            free(text);
            continue;
        }
        free(text);
        PackEntry e;
        memset(&e, 0, sizeof e);
        snprintf(e.id, sizeof e.id, "%.*s", (int)(nl - 5 < PACKLIB_ID - 1 ? nl - 5 : PACKLIB_ID - 1), de->d_name);
        snprintf(e.path, sizeof e.path, "%s", path);
        snprintf(e.name, sizeof e.name, "%s", p.name[0] ? p.name : e.id);
        snprintf(e.game, sizeof e.game, "%s", p.game);
        snprintf(e.description, sizeof e.description, "%s", p.description);
        e.hash = sm_pack_hash(&p);
        e.n = p.n;
        e.shipped = shipped;
        e.cached = cached;
        sm_pack_free(&p);
        if (packlib_find_hash(l, e.hash)) continue;   // the same pack is already listed (an earlier folder wins)
        if (l->n == l->cap) {
            u32 cap = l->cap ? l->cap * 2 : 16;
            PackEntry *g = realloc(l->e, (size_t)cap * sizeof *l->e);
            if (!g) break;
            l->e = g, l->cap = cap;
        }
        l->e[l->n++] = e;
    }
    closedir(d);
    // a stable order: by name, then id (readdir's order is the file system's)
    for (u32 i = 1; i < l->n; i++)
        for (u32 j = i; j > 0 && (strcmp(l->e[j - 1].name, l->e[j].name) > 0 ||
                                  (!strcmp(l->e[j - 1].name, l->e[j].name) && strcmp(l->e[j - 1].id, l->e[j].id) > 0)); j--) {
            PackEntry t = l->e[j - 1];
            l->e[j - 1] = l->e[j];
            l->e[j] = t;
        }
}

const PackEntry *packlib_find_hash(const PackLib *l, u64 hash)
{
    for (u32 i = 0; i < l->n; i++)
        if (l->e[i].hash == hash) return &l->e[i];
    return NULL;
}

const PackEntry *packlib_find_id(const PackLib *l, const char *id)
{
    for (u32 i = 0; i < l->n; i++)
        if (!strcmp(l->e[i].id, id)) return &l->e[i];
    return NULL;
}

bool packlib_load(const PackEntry *e, SmPack *out, char *err, size_t errlen)
{
    size_t len;
    u8 *text = read_file(e->path, &len);
    if (!text) return snprintf(err, errlen, "cannot read %s", e->path), false;
    int rc = sm_pack_parse(out, (const char *)text, len, err, errlen);
    free(text);
    return rc == 0;
}

// A file-name stem from a pack's name: lower case letters and digits, other runs one '-'.
static void make_id(const char *name, char *out, size_t n)
{
    size_t k = 0;
    bool dash = false;
    for (const char *c = name; *c && k + 1 < n && k < PACKLIB_ID - 8; c++) {
        if (isalnum((unsigned char)*c)) out[k++] = (char)tolower((unsigned char)*c), dash = false;
        else if (k && !dash) out[k++] = '-', dash = true;
    }
    while (k && out[k - 1] == '-') k--;
    if (!k) snprintf(out, n, "pack"), k = 4;
    out[k] = 0;
}

bool packlib_save(const char *dir, const SmPack *p, const char *id_hint, char *path_out, char *err, size_t errlen)
{
    if (!sm_cache_mkdirs(dir)) return snprintf(err, errlen, "cannot create %s", dir), false;
    char base[PACKLIB_ID];
    if (id_hint && *id_hint) make_id(id_hint, base, sizeof base);
    else make_id(p->name, base, sizeof base);
    u64 hash = sm_pack_hash(p);
    {   // the same pack already in the folder, under any name: it is there, nothing to write
        PackLib have;
        memset(&have, 0, sizeof have);
        packlib_scan(&have, dir, false, false, NULL);
        const PackEntry *same = packlib_find_hash(&have, hash);
        if (same) snprintf(path_out, PACKLIB_PATH, "%s", same->path);
        bool found = same != NULL;
        packlib_free(&have);
        if (found) return true;
    }
    for (int k = 1; k < 1000; k++) {
        char id[PACKLIB_ID + 8];
        if (k == 1) snprintf(id, sizeof id, "%s", base);
        else snprintf(id, sizeof id, "%s-%d", base, k);
        snprintf(path_out, PACKLIB_PATH, "%s/%s.toml", dir, id);
        PackEntry e;
        memset(&e, 0, sizeof e);
        snprintf(e.path, sizeof e.path, "%s", path_out);
        SmPack old;
        char e2[64];
        if (packlib_load(&e, &old, e2, sizeof e2)) {   // a file is there already
            bool same = sm_pack_hash(&old) == hash;
            sm_pack_free(&old);
            if (same) return true;   // the same pack: nothing to write
            continue;                // a different one under this name: the next suffix
        }
        char *buf = NULL;
        size_t need = sm_pack_write(p, NULL, 0) + 1;
        buf = malloc(need);
        if (!buf) return snprintf(err, errlen, "out of memory"), false;
        size_t len = sm_pack_write(p, buf, need);
        FILE *f = fopen(path_out, "wb");
        bool ok = f && fwrite(buf, 1, len, f) == len;
        if (f) ok = (fclose(f) == 0) && ok;
        free(buf);
        if (!ok) return snprintf(err, errlen, "cannot write %s", path_out), false;
        return true;
    }
    return snprintf(err, errlen, "no free name for the pack in %s", dir), false;
}

bool packlib_cache_received(const char *cache_dir, const u8 *text, size_t len, u64 want_hash, SmPack *out, char *err, size_t errlen)
{
    SmPack p;
    if (sm_pack_parse(&p, (const char *)text, len, err, errlen) != 0) return false;
    u64 got_hash = sm_pack_hash(&p);
    if (got_hash != want_hash) {
        sm_pack_free(&p);
        return snprintf(err, errlen, "the pack received is not the one the host named (hash %016llx, wanted %016llx)",
                        (unsigned long long)got_hash, (unsigned long long)want_hash), false;
    }
    if (!sm_cache_mkdirs(cache_dir)) {
        sm_pack_free(&p);
        return snprintf(err, errlen, "cannot create %s", cache_dir), false;
    }
    char path[PACKLIB_PATH];
    snprintf(path, sizeof path, "%s/%016llx.toml", cache_dir, (unsigned long long)want_hash);
    struct stat st;
    if (stat(path, &st) != 0) {   // not kept yet: the bytes as received (what the host's file said)
        FILE *f = fopen(path, "wb");
        bool ok = f && fwrite(text, 1, len, f) == len;
        if (f) ok = (fclose(f) == 0) && ok;
        if (!ok) {
            sm_pack_free(&p);
            return snprintf(err, errlen, "cannot write %s", path), false;
        }
    }
    if (out) *out = p;
    else sm_pack_free(&p);
    return true;
}

// --- the store ---------------------------------------------------------------------------------------------------------

struct PackStore {
    char user[PACKLIB_PATH], shipped[PACKLIB_PATH], cache[PACKLIB_PATH];
    PackLib lib;
    struct Loaded { u64 hash; SmPack *p; } *loaded;   // each pack on the heap: its address is stable for the store's life
    u32 nloaded, caploaded;
};

PackStore *packstore_new(const char *user_dir, const char *shipped_dir, const char *cache_dir)
{
    PackStore *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    snprintf(s->user, sizeof s->user, "%s", user_dir ? user_dir : "");
    snprintf(s->shipped, sizeof s->shipped, "%s", shipped_dir ? shipped_dir : "");
    snprintf(s->cache, sizeof s->cache, "%s", cache_dir ? cache_dir : "");
    packstore_rescan(s);
    return s;
}

void packstore_free(PackStore *s)
{
    if (!s) return;
    for (u32 i = 0; i < s->nloaded; i++) sm_pack_free(s->loaded[i].p), free(s->loaded[i].p);
    free(s->loaded);
    packlib_free(&s->lib);
    free(s);
}

void packstore_rescan(PackStore *s)
{
    packlib_free(&s->lib);
    if (s->user[0]) packlib_scan(&s->lib, s->user, false, false, NULL);
    if (s->shipped[0]) packlib_scan(&s->lib, s->shipped, true, false, NULL);
    if (s->cache[0]) packlib_scan(&s->lib, s->cache, false, true, NULL);
}

const PackLib *packstore_lib(const PackStore *s) { return &s->lib; }
const char *packstore_user_dir(const PackStore *s) { return s->user; }

const SmPack *packstore_get(PackStore *s, u64 hash)
{
    for (u32 i = 0; i < s->nloaded; i++)
        if (s->loaded[i].hash == hash) return s->loaded[i].p;
    const PackEntry *e = packlib_find_hash(&s->lib, hash);
    if (!e) return NULL;
    SmPack *p = calloc(1, sizeof *p);
    char err[160];
    if (!p || !packlib_load(e, p, err, sizeof err) || sm_pack_hash(p) != hash) {   // (a file changed under the listing: not that pack)
        if (p) sm_pack_free(p);
        free(p);
        return NULL;
    }
    if (s->nloaded == s->caploaded) {
        u32 cap = s->caploaded ? s->caploaded * 2 : 8;
        struct Loaded *g = realloc(s->loaded, (size_t)cap * sizeof *g);
        if (!g) {
            sm_pack_free(p);
            free(p);
            return NULL;
        }
        s->loaded = g, s->caploaded = cap;
    }
    s->loaded[s->nloaded++] = (struct Loaded){ hash, p };
    return p;
}

bool packstore_has(PackStore *s, u64 hash) { return packstore_get(s, hash) != NULL; }

bool packstore_receive(PackStore *s, const u8 *text, size_t len, u64 hash, char *err, size_t errlen)
{
    if (!s->cache[0]) return snprintf(err, errlen, "no folder to keep a received pack in"), false;
    if (!packlib_cache_received(s->cache, text, len, hash, NULL, err, errlen)) return false;
    packstore_rescan(s);
    return packstore_has(s, hash);
}

u8 *packstore_text(PackStore *s, u64 hash, size_t *len)
{
    const PackEntry *e = packlib_find_hash(&s->lib, hash);
    return e ? packlib_read_text(e, len) : NULL;
}
