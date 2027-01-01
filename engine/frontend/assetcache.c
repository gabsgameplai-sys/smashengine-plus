// assetcache.c — see assetcache.h. Match setup, never sim code.
#include "assetcache.h"

#include "assets.h"
#include "loadtrace.h"
#include "sm_lock.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "brawl_fighters.h"
#include "brawl_game.h"
#include "melee_ft_masterhand.h"
#include "melee_game.h"
#undef ATTR   // both game headers name their attribute reader ATTR; neither is used here
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "ssb64_game.h"
#include "ssb64_stage.h"
#include "ult_fighters.h"
#include "ult_game.h"

static double now_ms(void)
{
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec * 1e-6;
}

// The Melee stages the frontend offers or has tried (melee_stage.c's table). Pokemon Stadium is
// listed so the content can say it doesn't load: its map_head has no blast zone points.
static const char *const kMeleeStages[MATCH_MELEE_STAGES] = { "last", "battle", "story", "oldpupupu", "izumi", "pstadium", "kongo", "pura", "corneria", "garden" };

const char *match_melee_stage(s32 id) { return id >= 0 && id < MATCH_MELEE_STAGES ? kMeleeStages[id] : NULL; }

// The Brawl stages the frontend offers or has tried (their disc names). Final Destination,
// Battlefield and WarioWare (its microgames left out) are static; Smashville's platform moves
// (brawl_stage.h motions); Yoshi's Island's tilting and side platforms and Lylat Cruise's tilt stay
// at the models' rest pose. The two Pokemon Stadiums are
// listed so the content can say why they aren't offered: each carries a collision set per
// transformation, all loaded at once. Norfair (hazards off), Hanenbow (its leaves turn when hit) and Green Hill Zone (its middle
// crumbles) run their modules' moving parts in brawl_gimmick.c.
static const char *const kBrawlStages[MATCH_BRAWL_STAGES] = {
    "FINAL", "BATTLEFIELD", "VILLAGE_00_en", "CRAYON", "STARFOX_GDIFF", "STADIUM_en", "DXPSTADIUM_en", "MADEIN_en",
    "NORFAIR", "PLANKTON", "GREENHILL",   // (PB-B-STG2B: Norfair, Hanenbow, Green Hill Zone; research/brawl/stages.md)
    "DOLPIC", "MANSION", "PICTCHAT_en",   // (PB-B-STG2A: Delfino Plaza, Luigi's Mansion, PictoChat; brawl_ground.h)
    "adv/420101",                         // (MATCH_BRAWL_STAGE_TABUU: Tabuu's arena, his fight's only; R9-TABUU-B)
};

const char *match_brawl_stage(s32 id) { return id >= 0 && id < MATCH_BRAWL_STAGES ? kBrawlStages[id] : NULL; }

// The Smash 4 stages the frontend offers: Final Destination and Battlefield, both static (stage/melee
// folders, sm4sh_stage.h); sm4sh_stage_model_import draws them (sm4sh_model.h). Then Omega forms ("end/<Name>":
// stage/end/<Name>, the flat Final-Destination-shaped variant, no hazards): Flat Zone X, Boxing Ring, Miiverse, then
// every other stage's (alphabetical by folder; a number is the stage's place in a MatchKey, so only ever append).
// Smash 4 has no Battlefield-style forms: its 55 stage/end folders are all Omega forms, 54 of which have a collision
// (XMarioPast has none and is left out; claim sm4sh.stage.omega-forms). Then normal forms of stages with moving parts
// (stage/melee/<Folder>, sm4sh_stage_dyn.c; research/sm4sh/stages.md "stage_normal").
static const char *const kSm4shStages[MATCH_SM4SH_STAGES] = {
    "End_f", "BattleField_f", "end/Gw3", "end/PunchOut", "end/Miiverse",
    "end/64Jungle", "end/Angeland", "end/Assault", "end/BattleField_f", "end/Cave", "end/Colloseum_f", "end/DKReturns",
    "end/DuckHunt", "end/DxOnett", "end/DxShrine", "end/DxYorster", "end/Galaxy", "end/Gamer", "end/Hyrule64_f",
    "end/Kalos", "end/MarioKart", "end/MarioMaker_f", "end/MarioU", "end/Metroid", "end/Midgar_f", "end/Pacland",
    "end/PeachCastle64_f", "end/PikminU", "end/Pilotwings", "end/PunchOut2", "end/Pupupuland64_f", "end/Skyward",
    "end/StreetFighter_f", "end/Umbra_f", "end/Village2", "end/WiiFit", "end/Wily", "end/Windyhill", "end/Wrecking",
    "end/Wufu", "end/XDolpic", "end/XDonkey", "end/XEmblem", "end/XFzero", "end/XHalberd", "end/XKart", "end/XMansion",
    "end/XNorfair", "end/XOldin", "end/XPalutena", "end/XPirates_f", "end/XStadium", "end/XStarfox", "end/XVillage",
    "end/XenoBlade", "end/YoshiU",
    // PB-S4-STG2: normal forms (research/sm4sh/stages.md "stage_normal"); 56..59
    "Midgar_f", "DKReturns", "Wufu", "64Jungle",
};

const char *match_sm4sh_stage(s32 id) { return id >= 0 && id < MATCH_SM4SH_STAGES ? kSm4shStages[id] : NULL; }

// The Ultimate stages the frontend offers: Final Destination (ult_match.c builds its floor from the
// shared battle_common.lvd; ult_model.c draws it) and Battlefield (its own battlefield_00.lvd; claims
// ult.stage.bf-collision, ult.stage.bf-models).
// Their forms follow (claims ult.stage.form-*, research/ultimate/stage_forms.md), then the SSB64 / Melee stages, then Lylat Cruise's normal
// form and the Brawl / Smash 4 stages (research/ultimate/stages.md). "<id>:battle" is the Battlefield form and "<id>:end" the Omega form of a stage (ult_stage_form); Final Destination, Battlefield and Small Battlefield are their own form, so each lacks one. The index is
// MatchKey.stage, so the form is part of every asset key, replay and netplay assets hash.
static const char *const kUltStages[MATCH_ULT_STAGES] = {
    "fd", "battlefield", "smashville", "yoshis_story", "kalos", "ps2", "town", "battlefield_s", "ps1", "unova", "greens", "norfair", "dreamland",
    "fd:battle", "battlefield:end", "battlefield_s:end", "smashville:battle", "smashville:end", "yoshis_story:battle", "yoshis_story:end",
    "kalos:battle", "kalos:end", "ps2:battle", "ps2:end", "town:battle", "town:end", "ps1:battle", "ps1:end", "unova:battle", "unova:end",
    "greens:battle", "greens:end", "norfair:battle", "norfair:end", "dreamland:battle", "dreamland:end", "lylat:battle", "lylat:end",
    "castle64", "jungle64", "hyrule64", "happytree", "saffron", "mk64", "fountain", "kongofalls",   // (PB-U-STG64: the SSB64 / Melee stages)
    "lylat", "yoshis_island", "warioware", "flatzonex", "boxing",   // (PB-U-STGBX: the Brawl / Smash 4 stages; Lylat Cruise's normal form)
    "castle64:battle", "castle64:end", "jungle64:battle", "jungle64:end", "hyrule64:battle", "hyrule64:end",
    "happytree:battle", "happytree:end", "saffron:battle", "saffron:end", "mk64:battle", "mk64:end",
    "fountain:battle", "fountain:end", "kongofalls:battle", "kongofalls:end", "yoshis_island:battle", "yoshis_island:end",
    "warioware:battle", "warioware:end", "flatzonex:battle", "flatzonex:end", "boxing:battle", "boxing:end",   // (PB-U-FORMS2: the Battlefield and Omega forms of the 12 stages added after the forms)
};

const char *match_ult_stage(s32 id) { return id >= 0 && id < MATCH_ULT_STAGES ? kUltStages[id] : NULL; }

void asset_cache_init(AssetCache *c, bool can_build)
{
    memset(c, 0, sizeof *c);
    c->can_build = can_build;
}

static void entry_free(AssetEntry *e)
{
    if (e->assets) {
        match_assets_free(e->assets);
        free(e->assets);
    }
    memset(e, 0, sizeof *e);
}

void asset_cache_free(AssetCache *c)
{
    for (s32 i = 0; i < c->n; i++) entry_free(&c->e[i]);
    c->n = 0;
}

bool match_key_eq(const MatchKey *a, const MatchKey *b) { return !memcmp(a, b, sizeof *a); }

u64 match_key_hash(const MatchKey *k) { return sm_hash64(k, sizeof *k, 0x4D4B4559ull); }

s32 asset_char_for(const MatchAssets *a, s32 game, s32 kind)
{
    for (u32 i = 0; i < a->nchars; i++)
        if (a->chars[i] && a->chars[i]->game == game && a->chars[i]->kind == kind) return (s32)i;
    return -1;
}

// A free slot: grow, or evict the least recently used entry nothing can still name.
static AssetEntry *slot_for_new(AssetCache *c)
{
    if (c->n < ASSET_CACHE_MAX) return &c->e[c->n++];
    AssetEntry *lru = NULL;
    for (s32 i = 0; i < c->n; i++) {
        AssetEntry *e = &c->e[i];
        if (c->clock - e->last_use < ASSET_CACHE_KEEP_TICKS) continue;
        if (!lru || e->last_use < lru->last_use) lru = e;
    }
    if (!lru) return NULL;
    entry_free(lru);
    return lru;
}

bool match_key_mixed_ok(const MatchKey *k)
{
    bool mixed = false;
    for (s32 i = 0; i < k->nchars; i++) mixed |= k->games[i] != k->stage_game;
    if (!mixed) return true;
    // M7b (research/crossgame.md §8, §10): fighters of the five games on a stage of any of them.
    if (k->stage_game < SM_GAME_SSB64 || k->stage_game > SM_GAME_ULTIMATE) return false;
    for (s32 i = 0; i < k->nchars; i++)
        if (k->games[i] < SM_GAME_SSB64 || k->games[i] > SM_GAME_ULTIMATE) return false;
    return true;
}

// A split's side B stage, built by its game's loader while that game's builder runs (between its begin and end),
// then moved out of the assets' stage A (sm_split.h: MatchAssets.side_b).
typedef struct SideB {
    bool have;
    GameId game;
    Stage st;
    u32 words[SM_GAME_WORDS];
} SideB;
static MatchAssets *build_game(MatchAssets *a, const MatchKey *k, s32 game, SideB *sb, char *err, size_t errlen);
static _Thread_local SideB s_cycle[7];   // a stage cycle's other stages as their games' builders load them (one build runs on one thread)

// Every game's builder over one fresh MatchAssets: each game the key names (its stage's and its
// fighters'), in SmGame order, adds its own fighters (in key order) and, for the stage's game, the
// stage. The order is fixed, so every peer builds the same bytes. Mixed keys are the ones
// match_key_mixed_ok allows (the cross-game boundary, sm_xhit.h).
static MatchAssets *build(const MatchKey *k, char *err, size_t errlen)
{
    if (!match_key_mixed_ok(k)) {
        snprintf(err, errlen, "this mix of games is not supported (mixed matches: SSB64, Melee, Brawl, Smash 4 and Ultimate)");
        return NULL;
    }
    if (k->split_stage_game && (k->split_stage_game < SM_GAME_SSB64 || k->split_stage_game >= SM_GAME_COUNT)) {
        snprintf(err, errlen, "a split's stages are SSB64's, Melee's, Brawl's, Smash 4's or Ultimate's");
        return NULL;
    }
    if (k->ncycle && (k->split_stage_game || k->ncycle > 7)) {
        snprintf(err, errlen, "a stage cycle holds at most 8 stages and is no split");
        return NULL;
    }
    MatchAssets *a = malloc(sizeof *a);
    match_assets_init(a);
    SideB sb;
    memset(&sb, 0, sizeof sb);
    memset(s_cycle, 0, sizeof s_cycle);
    for (s32 g = 1; g < SM_GAME_COUNT; g++) {
        bool used = g == k->stage_game || g == k->split_stage_game || (g == SM_GAME_BRAWL && k->enemies[0]) || (g == SM_GAME_MELEE && k->boss);
        for (s32 i = 0; i < k->ncycle && i < 7; i++) used |= k->cycle_game[i] == g;
        for (s32 i = 0; i < k->nchars; i++) used |= k->games[i] == g;
        if (!used) continue;
        const f64 t0 = loadtrace_ms();
        const bool built = build_game(a, k, g, &sb, err, errlen) != NULL;
        static const char *const kName[SM_GAME_COUNT] = { "", "SSB64", "Melee", "Brawl", "Smash 4", "Ultimate" };
        char what[48];
        snprintf(what, sizeof what, "match assets: %s", kName[g]);
        loadtrace_span(what, t0);
        if (!built) {
            if (sb.have) free(sb.st.verts), free(sb.st.lines), free(sb.st.objects), free(sb.st.points);
            for (s32 i = 0; i < 7; i++)
                if (s_cycle[i].have) free(s_cycle[i].st.verts), free(s_cycle[i].st.lines), free(s_cycle[i].st.objects), free(s_cycle[i].st.points);
            match_assets_free(a);
            free(a);
            return NULL;
        }
    }
    match_assets_build_views(a);   // the stage as each other game's fighters see it (a mixed match)
    if (k->split_stage_game) {
        if (!sb.have) {
            snprintf(err, errlen, "a split's side B stage didn't load");
            match_assets_free(a);
            free(a);
            return NULL;
        }
        match_assets_set_side_b(a, sb.game, &sb.st, sb.words);   // (takes the stage over)
    }
    for (s32 i = 0; i < k->ncycle; i++) {   // a stage cycle's other stages, in its order (sm_cycle.h)
        if (!s_cycle[i].have || !match_assets_add_cycle(a, s_cycle[i].game, &s_cycle[i].st, s_cycle[i].words)) {
            snprintf(err, errlen, "the stage cycle's stage %d didn't load", (int)i + 2);
            for (s32 j = i; j < k->ncycle; j++)
                if (s_cycle[j].have) free(s_cycle[j].st.verts), free(s_cycle[j].st.lines), free(s_cycle[j].st.objects), free(s_cycle[j].st.points);
            match_assets_free(a);
            free(a);
            return NULL;
        }
    }
    return a;
}

// One game's part: its fighters in the key, and the stage when it is this game's.
// Side B's stage by its game's loader `load` (called with the game's builder running), moved out of the assets.
static bool side_b_load(MatchAssets *a, s32 game, SideB *sb, int (*load)(MatchAssets *, const void *, char *, size_t),
                        const void *arg, char *err, size_t errlen)
{
    Stage keep = a->stage;
    GameId keep_game = a->stage_game;
    u32 keep_words[SM_GAME_WORDS];
    memcpy(keep_words, a->game_words[game], sizeof keep_words);
    memset(&a->stage, 0, sizeof a->stage);
    a->stage_game = 0;
    bool ok = load(a, arg, err, errlen) == 0;
    if (ok) {
        sb->have = true;
        sb->game = (GameId)game;
        sb->st = a->stage;
        memcpy(sb->words, a->game_words[game], sizeof sb->words);
    }
    a->stage = keep;
    a->stage_game = keep_game;
    memcpy(a->game_words[game], keep_words, sizeof keep_words);
    return ok;
}
static int ld_ssb64(MatchAssets *a, const void *arg, char *err, size_t n) { return ssb64_match_set_stage(a, *(const s32 *)arg, err, n); }
static int ld_melee(MatchAssets *a, const void *arg, char *err, size_t n) { return melee_match_set_stage(a, arg, err, n); }
static int ld_melee_more(MatchAssets *a, const void *arg, char *err, size_t n) { return melee_match_add_stage(a, arg, err, n); }   // (a cycle's: its own camera block)
static int ld_brawl(MatchAssets *a, const void *arg, char *err, size_t n) { return brawl_match_set_stage(a, arg, err, n); }
static int ld_sm4sh(MatchAssets *a, const void *arg, char *err, size_t n) { return sm4sh_match_set_stage(a, arg, err, n); }
static int ld_ult(MatchAssets *a, const void *arg, char *err, size_t n) { return ult_match_set_stage(a, arg, err, n); }

static MatchAssets *build_game(MatchAssets *a, const MatchKey *k, s32 game, SideB *sb, char *err, size_t errlen)
{
    bool ok = true, stage_here = game == k->stage_game, b_here = game == k->split_stage_game;
    switch (game) {
    case SM_GAME_SSB64:
        ssb64_match_begin(a);
        for (s32 i = 0; i < k->nchars && ok; i++)
            if (k->games[i] == game) ok = ssb64_match_add_char(a, k->kinds[i]) >= 0;
        if (!ok) snprintf(err, errlen, "fighter kind not supported");
        if (ok && stage_here && ssb64_match_set_stage(a, k->stage, err, errlen)) ok = false;
        if (ok && b_here) ok = side_b_load(a, game, sb, ld_ssb64, &k->split_stage, err, errlen);
        for (s32 ci = 0; ok && ci < k->ncycle && ci < 7; ci++)   // a stage cycle's stages of this game
            if (k->cycle_game[ci] == game) ok = side_b_load(a, game, &s_cycle[ci], ld_ssb64, &k->cycle_stage[ci], err, errlen);
        ssb64_match_end(a);
        break;
    case SM_GAME_MELEE: {
        const char *stage = match_melee_stage(k->stage);
        if (melee_match_begin(a, err, errlen)) {
            ok = false;
            break;
        }
        for (s32 i = 0; i < k->nchars && ok; i++)
            if (k->games[i] == game) ok = melee_match_add_char(a, k->kinds[i]) >= 0;
        if (ok && k->boss) {   // the boss (research/melee/boss.md): its Melee characters (both hands, or one), whoever the players are
            s32 bk[2], nb = melee_boss_kinds(k->boss, bk);
            for (s32 b = 0; b < nb && ok; b++) {
                bool have = false;
                for (s32 i = 0; i < k->nchars; i++) have |= k->games[i] == game && k->kinds[i] == bk[b];
                if (!have) ok = melee_match_add_char(a, bk[b]) >= 0;
            }
        }
        if (!ok) snprintf(err, errlen, "Melee fighter kind not supported");
        if (ok && stage_here && !stage) ok = false, snprintf(err, errlen, "no Melee stage %d", (int)k->stage);
        if (ok && stage_here && melee_match_set_stage(a, stage, err, errlen)) ok = false;
        if (ok && b_here && !match_melee_stage(k->split_stage)) ok = false, snprintf(err, errlen, "no Melee stage %d", (int)k->split_stage);
        if (ok && b_here) ok = side_b_load(a, game, sb, ld_melee, match_melee_stage(k->split_stage), err, errlen);
        for (s32 ci = 0; ok && ci < k->ncycle && ci < 7; ci++) {   // a stage cycle's stages of this game
            if (k->cycle_game[ci] != game) continue;
            if (!match_melee_stage(k->cycle_stage[ci])) ok = false, snprintf(err, errlen, "no Melee stage %d", (int)k->cycle_stage[ci]);
            else ok = side_b_load(a, game, &s_cycle[ci], ld_melee_more, match_melee_stage(k->cycle_stage[ci]), err, errlen);
        }
        melee_match_end(a);
        break;
    }
    case SM_GAME_BRAWL: {
        const char *stage = match_brawl_stage(k->stage);
        if (brawl_match_begin(a, err, errlen)) {
            ok = false;
            break;
        }
        for (s32 i = 0; i < k->nchars && ok; i++) {
            if (k->games[i] != game) continue;
            const char *name = NULL;
            for (s32 f = 0; f < BRAWL_NFIGHTERS; f++)
                if (kBrawlFighters[f].kind == k->kinds[i]) name = kBrawlFighters[f].name;
            ok = name && brawl_match_add_char(a, name) >= 0;
        }
        if (!ok) snprintf(err, errlen, "Brawl fighter kind not supported");
        if (ok && k->enemies[0] && brawl_match_add_enemies(a, k->enemies, err, errlen)) ok = false;
        if (ok && stage_here && !stage) ok = false, snprintf(err, errlen, "no Brawl stage %d", (int)k->stage);
        if (ok && stage_here && brawl_match_set_stage(a, stage, err, errlen)) ok = false;
        if (ok && b_here && !match_brawl_stage(k->split_stage)) ok = false, snprintf(err, errlen, "no Brawl stage %d", (int)k->split_stage);
        if (ok && b_here) ok = side_b_load(a, game, sb, ld_brawl, match_brawl_stage(k->split_stage), err, errlen);
        for (s32 ci = 0; ok && ci < k->ncycle && ci < 7; ci++) {   // a stage cycle's stages of this game
            if (k->cycle_game[ci] != game) continue;
            if (!match_brawl_stage(k->cycle_stage[ci])) ok = false, snprintf(err, errlen, "no Brawl stage %d", (int)k->cycle_stage[ci]);
            else ok = side_b_load(a, game, &s_cycle[ci], ld_brawl, match_brawl_stage(k->cycle_stage[ci]), err, errlen);
        }
        brawl_match_end(a);
        break;
    }
    case SM_GAME_SM4SH: {
        const char *stage = match_sm4sh_stage(k->stage);
        if (sm4sh_match_begin(a, err, errlen)) {
            ok = false;
            break;
        }
        // Kinds are the 1.1.7 table's (sm4sh_fighters.h; Luma's past it): the module loads a fighter by its name.
        for (s32 i = 0; i < k->nchars && ok; i++)
            if (k->games[i] == game)
                ok = sm4sh_kind_name(k->kinds[i]) && sm4sh_match_add_char(a, sm4sh_kind_name(k->kinds[i])) >= 0;
        if (!ok) snprintf(err, errlen, "Smash 4 fighter kind not supported");
        if (ok && stage_here && !stage) ok = false, snprintf(err, errlen, "no Smash 4 stage %d", (int)k->stage);
        if (ok && stage_here && sm4sh_match_set_stage(a, stage, err, errlen)) ok = false;
        if (ok && b_here && !match_sm4sh_stage(k->split_stage)) ok = false, snprintf(err, errlen, "no Smash 4 stage %d", (int)k->split_stage);
        if (ok && b_here) ok = side_b_load(a, game, sb, ld_sm4sh, match_sm4sh_stage(k->split_stage), err, errlen);
        for (s32 ci = 0; ok && ci < k->ncycle && ci < 7; ci++) {   // a stage cycle's stages of this game
            if (k->cycle_game[ci] != game) continue;
            if (!match_sm4sh_stage(k->cycle_stage[ci])) ok = false, snprintf(err, errlen, "no Smash 4 stage %d", (int)k->cycle_stage[ci]);
            else ok = side_b_load(a, game, &s_cycle[ci], ld_sm4sh, match_sm4sh_stage(k->cycle_stage[ci]), err, errlen);
        }
        sm4sh_match_end(a);
        break;
    }
    case SM_GAME_ULTIMATE: {
        const char *stage = match_ult_stage(k->stage);
        if (ult_match_begin(a, err, errlen)) {
            ok = false;
            break;
        }
        // Kinds are fighter_param_table indices (ult_fighters.h; Luma's past them); the module loads a
        // fighter by its name.
        for (s32 i = 0; i < k->nchars && ok; i++)
            if (k->games[i] == game)
                ok = ult_kind_name(k->kinds[i]) && ult_match_add_char(a, ult_kind_name(k->kinds[i])) >= 0;
        if (!ok) snprintf(err, errlen, "Ultimate fighter kind not supported");
        if (ok && stage_here && !stage) ok = false, snprintf(err, errlen, "no Ultimate stage %d", (int)k->stage);
        if (ok && stage_here && ult_match_set_stage(a, stage, err, errlen)) ok = false;
        if (ok && b_here && !match_ult_stage(k->split_stage)) ok = false, snprintf(err, errlen, "no Ultimate stage %d", (int)k->split_stage);
        if (ok && b_here) ok = side_b_load(a, game, sb, ld_ult, match_ult_stage(k->split_stage), err, errlen);
        for (s32 ci = 0; ok && ci < k->ncycle && ci < 7; ci++) {   // a stage cycle's stages of this game
            if (k->cycle_game[ci] != game) continue;
            if (!match_ult_stage(k->cycle_stage[ci])) ok = false, snprintf(err, errlen, "no Ultimate stage %d", (int)k->cycle_stage[ci]);
            else ok = side_b_load(a, game, &s_cycle[ci], ld_ult, match_ult_stage(k->cycle_stage[ci]), err, errlen);
        }
        ult_match_end(a);
        break;
    }
    default:
        snprintf(err, errlen, "no builder for game %d", (int)game);
        ok = false;
        break;
    }
    return ok ? a : NULL;
}

static void key_games(const MatchKey *k, bool used[SM_GAME_COUNT])
{
    memset(used, 0, sizeof(bool) * SM_GAME_COUNT);
    if (k->stage_game > 0 && k->stage_game < SM_GAME_COUNT) used[k->stage_game] = true;
    if (k->split_stage_game > 0 && k->split_stage_game < SM_GAME_COUNT) used[k->split_stage_game] = true;
    for (s32 i = 0; i < k->ncycle && i < 7; i++)
        if (k->cycle_game[i] > 0 && k->cycle_game[i] < SM_GAME_COUNT) used[k->cycle_game[i]] = true;
    if (k->enemies[0]) used[SM_GAME_BRAWL] = true;
    if (k->boss) used[SM_GAME_MELEE] = true;
    for (s32 i = 0; i < k->nchars; i++)
        if (k->games[i] > 0 && k->games[i] < SM_GAME_COUNT) used[k->games[i]] = true;
}

void asset_key_lock(const MatchKey *k)
{
    bool used[SM_GAME_COUNT];
    key_games(k, used);
    for (s32 g = 1; g < SM_GAME_COUNT; g++)
        if (used[g]) sm_lock(g);
}

s32 asset_key_first_game(const MatchKey *k)
{
    bool used[SM_GAME_COUNT];
    key_games(k, used);
    for (s32 g = 1; g < SM_GAME_COUNT; g++)
        if (used[g]) return g;
    return k->stage_game;
}

void asset_key_unlock(const MatchKey *k)
{
    bool used[SM_GAME_COUNT];
    key_games(k, used);
    for (s32 g = SM_GAME_COUNT - 1; g > 0; g--)
        if (used[g]) sm_unlock(g);
}

MatchAssets *asset_cache_build_detached(const MatchKey *k, u64 *hash, double *ms, char *err, size_t errlen)
{
    double t0 = now_ms();
    // A game's match builder keeps loader state from begin to end (its arena, its disc handle), and
    // the hash reads names some builders keep in pools of their own: both under the game's lock, every
    // game of the key's, taken in SmGame order (so two builds never wait on each other in a cycle).
    asset_key_lock(k);
    MatchAssets *a = build(k, err, errlen);
    if (a && hash) *hash = match_assets_hash(a);
    asset_key_unlock(k);
    if (ms) *ms = now_ms() - t0;
    return a;
}

AssetEntry *asset_cache_insert_built(AssetCache *c, const MatchKey *k, MatchAssets *a, u64 hash, double build_ms)
{
    for (s32 i = 0; i < c->n; i++)
        if (match_key_eq(&c->e[i].key, k)) {
            match_assets_free(a);
            free(a);
            return &c->e[i];
        }
    AssetEntry *e = slot_for_new(c);
    if (!e) {
        match_assets_free(a);
        free(a);
        fprintf(stderr, "assetcache: full\n");
        return NULL;
    }
    e->key = *k;
    e->assets = a;
    e->hash = hash;
    e->last_use = c->clock;
    c->st_builds++;
    c->last_build_ms = build_ms;
    return e;
}

AssetEntry *asset_cache_get(AssetCache *c, const MatchKey *k, bool want_build)
{
    for (s32 i = 0; i < c->n; i++)
        if (match_key_eq(&c->e[i].key, k)) {
            c->e[i].last_use = c->clock;
            return &c->e[i];
        }
    if (!want_build || !c->can_build) return NULL;
    char err[256];
    u64 hash = 0;
    double ms;
    MatchAssets *a = asset_cache_build_detached(k, &hash, &ms, err, sizeof err);
    if (!a) {
        fprintf(stderr, "assetcache: build failed (game %d stage %d): %s\n", (int)k->stage_game, (int)k->stage, err);
        return NULL;
    }
    return asset_cache_insert_built(c, k, a, hash, ms);
}

AssetEntry *asset_cache_want(AssetCache *c, const MatchKey *k, bool want_build)
{
    if (!c->async.submit) return asset_cache_get(c, k, want_build);
    AssetEntry *e = asset_cache_get(c, k, false);
    if (!e && want_build && c->can_build) c->async.submit(c->async.user, k);
    return e;
}
