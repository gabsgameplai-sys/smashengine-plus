// ultimate_match_hash — the same match built twice hashes the same (match_assets_hash: netplay's reference hash per game, a
// recording's assets hash). Both builds stay alive, so a serialization that read a pointer, padding or memory past an array
// (the characters' leg IK, before 2026-12-05) gives two hashes; and every fighter of the roster is loaded between the two, as
// an app session loads others (the select screen's models), so nothing may depend on what was loaded before (the clip names
// once took the labels guessed from other fighters' motion lists). The saved bytes must also match byte for byte.
//
//   ultimate_match_hash [--arc data.arc] [FIGHTER ...]   (default: mario shulk)
// SKIPs (77) without data.arc or ultx.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_assets.h"
#include "sm_cache.h"
#include "sm_imagepath.h"
#include "ult_fighter.h"
#include "ult_game.h"

static MatchAssets *build(const char *const *names, int n, char *err, size_t errlen)
{
    MatchAssets *a = malloc(sizeof *a);
    match_assets_init(a);
    if (ult_match_begin(a, err, errlen)) return NULL;
    for (int i = 0; i < n; i++)
        if (ult_match_add_char(a, names[i]) < 0) {
            snprintf(err, errlen, "%s: not loaded", names[i]);
            return NULL;
        }
    if (ult_match_set_stage(a, "fd", err, errlen)) return NULL;
    ult_match_end(a);
    return a;
}

int main(int argc, char **argv)
{
    const char *arc = SM_IMAGE_ULT();
    const char *names[8] = { "mario", "shulk" };
    int n = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--arc") && i + 1 < argc) arc = argv[++i];
        else if (sm_cache_arg(argc, argv, &i)) continue;
        else if (n < 8) names[n++] = argv[i];
    }
    if (!n) n = 2;
    char err[256];
    if (ult_open(arc, sm_cache_default_dir(0, "ultimate/arc"), sm_cache_default_dir(1, "ultimate/labels"), err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 77;
    }
    MatchAssets *a = build(names, n, err, sizeof err);
    const UltGame *g = ult_loader();
    u32 nk = g ? ult_game_nkinds(g) : 0, loaded = 0;
    for (u32 i = 0; a && i < nk; i++) {   // (the rest of the roster, as a session's other screens load it)
        const char *nm = ult_game_kind_name(g, i);
        UltFighter f;
        memset(&f, 0, sizeof f);
        if (nm && ult_fighter_load(g, nm, &f)) loaded++;
        ult_fighter_free(&f);
    }
    MatchAssets *b = a ? build(names, n, err, sizeof err) : NULL;
    if (!a || !b) {
        printf("FAIL: %s\n", err);
        return 1;
    }
    u8 *ba, *bb;
    size_t na, nb;
    if (!match_assets_save(a, &ba, &na, err, sizeof err) || !match_assets_save(b, &bb, &nb, err, sizeof err)) {
        printf("FAIL: save: %s\n", err);
        return 1;
    }
    int fail = 0;
    u64 ha = match_assets_hash(a), hb = match_assets_hash(b);
    if (ha != hb || na != nb || memcmp(ba, bb, na)) {
        size_t at = 0;
        while (at < na && at < nb && ba[at] == bb[at]) at++;
        printf("FAIL: the same match hashed %016llx and %016llx (%zu and %zu bytes, the first difference at byte %zu)\n", (unsigned long long)ha,
               (unsigned long long)hb, na, nb, at);
        fail = 1;
    }
    if (ha != match_assets_hash_bytes(ba, na)) printf("FAIL: the saved bytes don't hash as the assets\n"), fail = 1;
    if (!fail) printf("ok: %d fighters on fd, %zu bytes, hash %016llx both times (%u fighters loaded between)\n", n, na, (unsigned long long)ha, loaded);
    free(ba), free(bb);
    return fail;
}
