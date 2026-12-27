// frontend_packlib — the param pack library (packlib.h), in a temp folder, no game data:
//   1. a scan lists the packs that parse (by name), skips the ones that do not, counts them, and ignores other files;
//   2. a pack is found by hash and by id; the same values in two files are one pack, the first folder scanned winning;
//   3. save writes <dir>/<id>.toml, parses back to the same hash, does not rewrite the same pack, and gives a different
//      pack under a taken name a suffix;
//   4. a received pack is kept under its hash only when it parses and the hash is the one named; a second time is fine;
//   5. the text a host reads for a transfer is the file's bytes.
//
//   build/frontend_packlib
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "packlib.h"
#include "sm_cache.h"

static int s_fail;

static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

static void put(const char *dir, const char *name, const char *text)
{
    char p[PACKLIB_PATH];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "wb");
    fputs(text, f);
    fclose(f);
}

int main(void)
{
    char root[256];
    snprintf(root, sizeof root, "/tmp/sm_packlib_test_%d", (int)getpid());
    char user[300], shipped[300], cache[300];
    snprintf(user, sizeof user, "%s/user", root);
    snprintf(shipped, sizeof shipped, "%s/shipped", root);
    snprintf(cache, sizeof cache, "%s/cache", root);
    sm_cache_mkdirs(user), sm_cache_mkdirs(shipped);

    put(user, "zeta.toml", "version = 1\nname = \"Zeta\"\ngame = \"melee\"\n[values]\n\"xg.hit.kb_mul\" = 1.5\n");
    put(user, "alpha.toml", "version = 1\nname = \"Alpha\"\ndescription = \"first\"\n[values]\n\"xg.hit.kb_mul\" = 2.0\n\"xg.hit.hitlag_mul\" = 0.5\n");
    put(user, "broken.toml", "version = 1\n[values]\n\"xg.hit.kb_mul\" = fast\n");
    put(user, "notes.txt", "not a pack");
    put(shipped, "same-as-zeta.toml", "version = 1\nname = \"Zeta copy\"\n[values]\n\"xg.hit.kb_mul\" = 1.5\n");
    put(shipped, "vanilla.toml", "version = 1\nname = \"Vanilla\"\n[values]\n");

    printf("scan\n");
    PackLib l;
    memset(&l, 0, sizeof l);
    u32 skipped = 0;
    packlib_scan(&l, user, false, false, &skipped);
    packlib_scan(&l, shipped, true, false, &skipped);
    check(l.n == 3, "three packs: two of the user's and the shipped vanilla (the copy of Zeta is the same pack)");
    check(skipped == 1, "the broken one was skipped and counted; notes.txt ignored");
    check(l.n == 3 && !strcmp(l.e[0].name, "Alpha") && !strcmp(l.e[1].name, "Vanilla") && !strcmp(l.e[2].name, "Zeta"), "listed by name");
    const PackEntry *z = packlib_find_id(&l, "zeta");
    check(z && !z->shipped && z->n == 1 && !strcmp(z->game, "melee"), "zeta: the user's file, one entry, for melee");
    check(packlib_find_hash(&l, z->hash) == z, "found by hash");
    const PackEntry *v = packlib_find_id(&l, "vanilla");
    check(v && v->shipped && v->n == 0, "the shipped one is marked, and empty");
    check(!packlib_find_id(&l, "same-as-zeta") && !packlib_find_hash(&l, 12345), "unknown id and hash: none");

    printf("save\n");
    SmPack p;
    char err[160], path[PACKLIB_PATH];
    check(packlib_load(packlib_find_id(&l, "alpha"), &p, err, sizeof err) && p.n == 2, "alpha loads");
    check(packlib_save(user, &p, NULL, path, err, sizeof err) && strstr(path, "/alpha.toml"), "saving it again finds itself under its name");
    PackLib l2;
    memset(&l2, 0, sizeof l2);
    packlib_scan(&l2, user, false, false, NULL);
    check(l2.n == 2, "...and added nothing (the user's folder alone: zeta and alpha)");
    packlib_free(&l2);
    sm_pack_set(&p, SM_P_XG_HIT_KB_MUL, SM_PARAM_OWNER_ALL, 2.5f);
    check(packlib_save(user, &p, NULL, path, err, sizeof err) && strstr(path, "/alpha-2.toml"), "a changed pack under the same name gets -2");
    check(packlib_save(user, &p, "Renamed", path, err, sizeof err) && strstr(path, "/alpha-2.toml"), "the same values under another name are the same pack");
    sm_pack_set(&p, SM_P_XG_HIT_HITLAG_MUL, SM_PARAM_OWNER_ALL, 1.5f);
    snprintf(p.name, sizeof p.name, "My Cool Pack!");
    check(packlib_save(user, &p, NULL, path, err, sizeof err) && strstr(path, "/my-cool-pack.toml"), "the id comes from the name");
    check(packlib_save(user, &p, "Chosen Name", path, err, sizeof err) && strstr(path, "/my-cool-pack.toml"), "the same pack under another name is found, not written twice");
    memset(&l2, 0, sizeof l2);
    packlib_scan(&l2, user, false, false, NULL);
    const PackEntry *m = packlib_find_id(&l2, "my-cool-pack");
    check(m && m->hash == sm_pack_hash(&p) && !strcmp(m->name, "My Cool Pack!"), "the saved pack lists with its hash and name");
    packlib_free(&l2);
    sm_pack_free(&p);

    printf("received\n");
    size_t tl;
    u8 *text = packlib_read_text(z, &tl);
    check(text && tl > 20 && !memcmp(text, "version = 1", 11), "the host reads the file's text");
    SmPack got;
    check(packlib_cache_received(cache, text, tl, z->hash, &got, err, sizeof err) && sm_pack_hash(&got) == z->hash, "kept under its hash");
    sm_pack_free(&got);
    check(!packlib_cache_received(cache, text, tl, z->hash + 1, NULL, err, sizeof err) && strstr(err, "not the one the host named"), "a pack that is not the one named is refused");
    check(!packlib_cache_received(cache, (const u8 *)"garbage", 7, 1, NULL, err, sizeof err), "text that does not parse is refused");
    check(packlib_cache_received(cache, text, tl, z->hash, NULL, err, sizeof err), "again: already there, fine");
    PackLib lc;
    memset(&lc, 0, sizeof lc);
    packlib_scan(&lc, cache, false, true, NULL);
    check(lc.n == 1 && lc.e[0].cached && lc.e[0].hash == z->hash, "the cache folder lists it, marked received");
    packlib_free(&lc);
    free(text);
    packlib_free(&l);

    char cmd[400];
    snprintf(cmd, sizeof cmd, "rm -rf %s", root);
    if (system(cmd)) {}
    printf("%s\n", s_fail ? "FAILED" : "all passed");
    return s_fail ? 1 : 0;
}
