// frontend_skins — each game's texture labeller (skinbuild.h; brawl_skin.h, sm4sh_skin.h, melee_skin.h, ssb64_skin.h:
// FRONTEND §3.18) on the game's own data, with the import cache off: a fighter labelled twice gives the same bytes, and
// its costume 0 attaches (its textures matched, its flat draws given regions). Every game whose data opens (gamedata.h);
// SKIPs (passes) without any. render_skins covers the same code on synthetic models, without game data.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_skin.h"
#include "gamedata.h"
#include "melee_skin.h"
#include "sm4sh_game.h"
#include "sm4sh_skin.h"
#include "sm_cache.h"
#include "ssb64_skin.h"

static int s_fail;
static void check(bool ok, const char *what)
{
    printf("%s: %s\n", ok ? "ok" : "FAIL", what);
    if (!ok) s_fail++;
}

static bool same(SkLabels *a, SkLabels *b)
{
    if (!a || !b) return false;
    SmWriter wa = { 0 }, wb = { 0 };
    sk_labels_write(a, &wa), sk_labels_write(b, &wb);
    bool ok = wa.len == wb.len && !memcmp(wa.buf, wb.buf, wa.len);
    free(wa.buf), free(wb.buf);
    return ok;
}

static void report(const char *game, SkSkin *s, SkLabels *a, SkLabels *b)
{
    char what[160];
    snprintf(what, sizeof what, "%s: mario labelled twice, the same bytes (%u textures and flats, %u regions)", game, a ? a->ntex : 0, a ? a->nreg : 0);
    check(same(a, b), what);
    u32 flats = 0;
    for (u32 d = 0; s && d < s->ndraws; d++) flats += s->draw_region[d] != 0;
    snprintf(what, sizeof what, "%s: costume 0 attaches (%u maps, %u flat draws, %u unlabelled)", game, s ? s->nmaps : 0, flats, s ? s->unlabelled : 0);
    check(s && (s->nmaps || flats), what);
    skb_skin_free(s), skb_labels_free(a), skb_labels_free(b);
}

int main(void)
{
    sm_cache_set_enabled(false);   // every label build runs (two runs: two builds)
    GameDataPaths paths;
    memset(&paths, 0, sizeof paths);
    u32 games = gamedata_open(&paths, (1u << MGAME_SSB64) | (1u << MGAME_MELEE) | (1u << MGAME_BRAWL) | (1u << MGAME_SM4SH));
    if (!games) {
        printf("SKIP: no game data\n");
        return 0;
    }
    if (!sk_taxonomy()) {
        printf("FAIL: no taxonomy\n");
        return 1;
    }
    char err[256];
    if (games & (1u << MGAME_BRAWL)) {
        SkLabels *a = brawl_skin_fighter("mario", true, true, err, sizeof err), *b = brawl_skin_fighter("mario", true, true, err, sizeof err);
        BrawlFighterModel m;
        SkSkin *s = NULL;
        if (brawl_fighter_model_load(&m, 0, 0, err, sizeof err)) {
            s = brawl_skin_attach(&m, "mario", 0, true, err, sizeof err);
            brawl_fighter_model_free(&m);
        }
        report("Brawl", s, a, b);
    }
    if (games & (1u << MGAME_SM4SH)) {
        SkLabels *a = sm4sh_skin_fighter("mario", true, true, err, sizeof err), *b = sm4sh_skin_fighter("mario", true, true, err, sizeof err);
        Sm4shFighterModel m;
        SkSkin *s = NULL;
        if (sm4sh_fighter_model_import(sm4sh_loader_fs(), "mario", 0, &m, err, sizeof err)) {
            s = sm4sh_skin_attach(&m, "mario", 0, 0, true, err, sizeof err);
            sm4sh_fighter_model_free(&m);
        }
        report("Smash 4", s, a, b);
    }
    if (games & (1u << MGAME_MELEE)) {
        SkLabels *a = melee_skin_fighter(0, true, true, err, sizeof err), *b = melee_skin_fighter(0, true, true, err, sizeof err);
        MeleeFighterModel m;
        SkSkin *s = NULL;
        if (melee_fighter_model_load(&m, 0, 0, err, sizeof err)) {
            s = melee_skin_attach(&m, 0, 0, 0, true, err, sizeof err);
            melee_fighter_model_free(&m);
        }
        report("Melee", s, a, b);
    }
    if (games & (1u << MGAME_SSB64)) {
        SkLabels *a = ssb64_skin_fighter(0, true, true, err, sizeof err), *b = ssb64_skin_fighter(0, true, true, err, sizeof err);
        SSB64FighterModel m;
        SkSkin *s = NULL;
        if (ssb64_fighter_model_load(&m, 0, 0, err, sizeof err)) {
            s = ssb64_skin_attach(&m, 0, 0, 0, true, err, sizeof err);
            ssb64_fighter_model_free(&m);
        }
        report("SSB64", s, a, b);
    }
    gamedata_close();
    printf("%s\n", s_fail ? "FAILED" : "all passed");
    return s_fail != 0;
}
