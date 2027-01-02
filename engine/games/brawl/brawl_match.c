// brawl_match.c — the Brawl module's match setup: disc data into MatchAssets (sm_assets.h).
//
// Everything the sim reads is loaded here, before tick 0: Fighter.pac's parameters, its common
// action scripts and interrupt groups; per fighter its attributes, every subaction's clip and
// main script, its own actions, the interrupt-group terms (run once over the group scripts, as
// the game builds them when a fighter is created) and its skeleton; the stage's collision.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_param.h"
#include "brawl_anim.h"
#include "brawl_cam.h"
#include "brawl_article.h"
#include "brawl_disc.h"
#include "brawl_fighter.h"
#include "brawl_fighters.h"
#include "brawl_files.h"
#include "brawl_gimmick.h"
#include "brawl_game.h"
#include "brawl_ground.h"
#include "brawl_enemy.h"
#include "brawl_itemparam.h"
#include "brawl_kcopy.h"
#include "brawl_math.h"
#include "brawl_script.h"
#include "brawl_skel.h"
#include "brawl_stage.h"
#include "sm_cache.h"

// Loader state: the open disc and the arena match setup loads into. Never read by the sim.
static BrawlDisc *s_disc;
static BrawlFs s_fs;
static DataArena s_arena;
// Fighter.pac's common action scripts, their exits and the interrupt groups (s_cur: the set every fighter reads).
typedef struct CommonSet {
    bool have;
    BrawlCommonData c;
    ScriptId actions[0x120];   // common action entry scripts (0..0x111)
    u32 nactions;
    ScriptId exits[0x120];     // common action exit scripts
    ScriptId groups[32];       // statusAnimCmdGroup_CHK_* scripts
    u32 ngroups;
} CommonSet;
static CommonSet s_cs;
static CommonSet *const s_cur = &s_cs;
static BrawlInject s_inj;
static u64 s_source;

int brawl_open(const char *iso_path, char *err, size_t errlen)
{
    if (s_disc) return 0;
    s_disc = brawl_disc_open(iso_path, err, errlen);
    if (!s_disc) return 1;
    if (strcmp(brawl_disc_game_id(s_disc), "RSBE01") || brawl_disc_revision(s_disc) != 2)
        fprintf(stderr, "brawl: warning: %s rev %d is not NTSC-U rev 2 (RSBE01 rev 2)\n", brawl_disc_game_id(s_disc),
                brawl_disc_revision(s_disc));
    s_fs.disc = s_disc;
    // The import cache's source identity: a disc image's own fingerprint; an extracted folder's, its sys/main.dol's and
    // sys/boot.bin's (a folder has no single file to fingerprint: without this every Brawl cache, from the select
    // screen's baked portraits to the sounds, was off).
    const char *dir = brawl_disc_dir(s_disc);
    if (!dir) s_source = sm_cache_fingerprint_file(iso_path);
    else {
        char p[1200];
        snprintf(p, sizeof p, "%s/sys/main.dol", dir);
        const u64 dol = sm_cache_fingerprint_file(p);
        snprintf(p, sizeof p, "%s/sys/boot.bin", dir);
        const u64 boot = sm_cache_fingerprint_file(p);
        s_source = dol && boot ? sm_cache_mix(sm_cache_mix(dol, boot), 0x46444C52ull /* "folder" */) : 0;
    }
    return 0;
}

u64 brawl_source(void) { return s_disc ? s_source : 0; }

s32 brawl_kind_from_name(const char *name)
{
    const BrawlFighterFiles *ff = brawl_fighter_by_name(name);
    return ff ? ff->kind : -1;
}

// --- IC-Basic -------------------------------------------------------------------------------------
// The common block in the arena: 2002+k (40 floats), 22001+k (5 ints), 3117+k (382 floats),
// 23030+k (141 ints), big-endian, as the game holds them after load (claim brawl.ic.layout); then the jostle data
// (dataCommon header word 10, ftCommonDataAccesser +0x28: the push speeds on the ground and off it, the depth step
// and limit; claim brawl.jostle.data), read with brawl_jostle_data.
enum { IC_SO_F = 0, IC_SO_I = 40, IC_FT_F = 45, IC_FT_I = 45 + 382, IC_JOSTLE = 45 + 382 + 141, IC_THROW = IC_JOSTLE + 4, IC_SWING = IC_THROW + 105, IC_DEADUP = IC_SWING + 25,
       IC_WORDS = IC_DEADUP + 22 };

static void ic_fill(u8 *out, const u8 *p, const char *layout, int f0, int i0)
{
    int fi = f0, ii = i0;
    for (int k = 0; layout[k]; k++) {
        char c = layout[k];
        if (c == 'f' || c == 'n') {
            u32 w = be_u32(p + 4 * k);
            if (c == 'n') w ^= 0x80000000u;   // stored positive, negated at load
            be_w32(out + 4 * fi++, w);
        } else if (c == 'i') {
            be_w32(out + 4 * ii++, be_u32(p + 4 * k));
        }
    }
}

// The word index of IC id `ic` in the block, -1 when it isn't one of the four arrays.
static s32 ic_index(s32 ic)
{
    if (ic >= 3117 && ic < 3117 + 382) return IC_FT_F + ic - 3117;
    if (ic >= 2002 && ic < 2002 + 40) return IC_SO_F + ic - 2002;
    if (ic >= 23030 && ic < 23030 + 141) return IC_FT_I + ic - 23030;
    if (ic >= 22001 && ic < 22001 + 5) return IC_SO_I + ic - 22001;
    return -1;
}

static const u8 *ic_block(const World *w)
{
    return data_ptr(world_data(w, SM_GAME_BRAWL), world_assets(w)->game_words[SM_GAME_BRAWL][BRAWL_WORD_IC]);
}

f32 brawl_icf_shipped(const World *w, s32 ic)
{
    s32 k = (ic >= 3117 && ic < 3117 + 382) || (ic >= 2002 && ic < 2002 + 40) ? ic_index(ic) : -1;
    return k < 0 ? 0.0F : be_f32(ic_block(w) + 4 * k);
}

s32 brawl_ici_shipped(const World *w, s32 ic)
{
    s32 k = (ic >= 23030 && ic < 23030 + 141) || (ic >= 22001 && ic < 22001 + 5) ? ic_index(ic) : -1;
    return k < 0 ? 0 : be_s32(ic_block(w) + 4 * k);
}

// (a lab-mode commit or pack value over the data's: brawl_tune.c)
f32 brawl_icf(const World *w, s32 ic)
{
    const f32 v = brawl_icf_shipped(w, ic);
    return brawl_tune_active(w) ? brawl_tune_f(w, SM_PARAM_COMMON, ic, v) : v;
}

s32 brawl_ici(const World *w, s32 ic)
{
    const s32 v = brawl_ici_shipped(w, ic);
    return brawl_tune_active(w) ? brawl_tune_i(w, SM_PARAM_COMMON, ic, v) : v;
}

// The top KOs' blocks (IC-Basic indefinite 43026, the star: 6 words; 43027, the screen KO: 16), words 255..260 and 262..277 of
// the fighter common parameters (the layout's unread runs around IC 23099); claim brawl.ko.top-modes
u32 brawl_deadup_word(const World *w, s32 k)
{
    return k >= 0 && k < 22 ? be_u32(ic_block(w) + 4 * (IC_DEADUP + k)) : 0;
}

f32 brawl_jostle_data(const World *w, s32 k)
{
    return k >= 0 && k < 4 ? be_f32(ic_block(w) + 4 * (IC_JOSTLE + k)) : 0.0F;
}

// ref: ftValueAccesser::getVariableFloatCore cases 29..31 (0x808548A4): the item throw table row of the motion (254 + row): speed, angle in degrees, power
bool brawl_item_throw_row(const World *w, s32 motion, f32 out[3])
{
    if (motion < 254 || motion >= 254 + 35) return false;
    const u8 *p = ic_block(w) + 4 * (IC_THROW + 3 * (motion - 254));
    for (int k = 0; k < 3; k++) out[k] = be_f32(p + 4 * k);
    return out[0] != 0.0F;
}

// ref: itemSwingData ([ftCommonData+0x24], 5 x 5 floats, read by case 33): the swing's rate for the item class (0 sword .. 4) and the swing status class
f32 brawl_item_swing_rate(const World *w, s32 iclass, s32 sclass)
{
    if (iclass < 0 || iclass > 4 || sclass < 0 || sclass > 4) return 1.0F;
    return be_f32(ic_block(w) + 4 * (IC_SWING + 5 * iclass + sclass));
}

// --- match setup -----------------------------------------------------------------------------------

static const Script *translate(const BrawlMoveset *ms, DataAddr at, const char *name)
{
    BrawlScriptCtx ctx = { &s_arena, ms, &s_cur->c.ms, NULL, name, 0, &s_inj };
    return brawl_script_translate(&ctx, at, name, NULL);
}

// Whether a translated script has a Change Subaction (04 00) anywhere.
static bool script_changes_subaction(const Script *s)
{
    for (u32 pc = 0; s && pc < s->nwords;) {
        u32 h = s->words[pc], op = SM_SCRIPT_OP(h), n = SM_SCRIPT_NARGS(h);
        if (op == SOP_GAME && n >= 2 && s->words[pc + 1] == BRAWL_SOP_MOTION && (s->words[pc + 2] >> 16) == 0x0400u) return true;
        pc += 1 + n;
    }
    return false;
}

static ScriptId art_translate(const BrawlMoveset *ms, DataAddr at, const char *name, void *user)
{
    return match_assets_add_script((MatchAssets *)user, translate(ms, at, name));
}

// --- Kirby's copy abilities (brawl_kcopy.h): what a ported ability adds to his assets ---------------------------------------------------------

// The ability's animations: its subactions of Kirby's moveset (sub0 .. sub0 + nsub) name CHR0s that are not in his motion file but in the copy
// resource FitKirby<Name>00.pac child 0 (claim brawl.kirby.copy-anims)
static void kirby_copy_clips(MatchAssets *a, BrawlChar *c, const BrawlFighterData *f, const BrawlFs *fs, const BrawlSkeleton *sk)
{
    u32 nk;
    const BrawlKcopy *tab = brawl_kcopy_table(&nk);
    for (u32 t = 0; t < nk; t++) {
        const BrawlKcopy *k = &tab[t];
        if (!k->ported || !k->nsub) continue;
        char path[160];
        snprintf(path, sizeof path, "fighter/kirby/FitKirby%s00.pac", k->file);
        u32 n;
        u8 *file = brawl_fs_read(fs, path, &n);
        BrawlArc arc;
        if (!file || !brawl_arc_parse(file, n, &arc)) {
            fprintf(stderr, "brawl: Kirby's %s copy: no %s\n", k->file, path);
            free(file);
            continue;
        }
        free(file);
        u8 *owned = NULL;
        u32 sz = 0;
        // (the animation file is the first type 4 child of group 0: child 0 of the hat files, the fourth of Falco's whole-body one)
        int ai = brawl_arc_find(&arc, 4, 0);
        const u8 *bytes = ai >= 0 ? brawl_arc_child_bytes(&arc, (u32)ai, &sz, &owned) : NULL;
        BrawlBres br;
        if (bytes && brawl_bres_open(&br, bytes, sz)) {
            for (u32 i = (u32)k->sub0; i < (u32)k->sub0 + k->nsub && i < c->nsubs; i++) {
                const char *anim = brawl_subaction_anim(&s_arena, f, i);
                u32 csz;
                const u8 *chr = anim[0] ? brawl_bres_find(&br, "AnmChr(NW4R)", anim, &csz) : NULL;
                if (!chr) continue;   // (a name Kirby's own motion file has too, SpecialNStart: the copy's CHR0 wins)
                c->subs[i].clip = match_assets_add_clip(a, brawl_clip_load(&br, chr, csz, sk, NULL));
            }
        }
        free(owned);
        brawl_arc_free(&arc);
    }
}

// The ability's action scripts (FitKirby<Name>.pac child 0: the entry and exit tables of its block, the root words {entry table, count, exit table,
// count}) into the actions of its statuses (claim brawl.kirby.copy-file)
static void kirby_copy_scripts(MatchAssets *a, BrawlChar *c, const BrawlFs *fs)
{
    u32 nk;
    const BrawlKcopy *tab = brawl_kcopy_table(&nk);
    for (u32 t = 0; t < nk; t++) {
        const BrawlKcopy *k = &tab[t];
        if (!k->ported || k->kind == 0x19 || k->kind == 0x1D || k->kind == 0x1E || k->kind == 0x1F || k->kind == 0x18) continue;   // (the Olimar, Pokemon and Zero Suit Samus abilities' files hold effects only: their actions are Kirby's own)
        char path[160];
        snprintf(path, sizeof path, "fighter/kirby/FitKirby%s.pac", k->file);
        u32 n;
        u8 *file = brawl_fs_read(fs, path, &n);
        BrawlArc arc;
        if (!file || !brawl_arc_parse(file, n, &arc)) {
            fprintf(stderr, "brawl: Kirby's %s copy: no %s\n", k->file, path);
            free(file);
            continue;
        }
        free(file);
        u8 *owned = NULL;
        u32 sz = 0;
        const u8 *bytes = arc.nchildren ? brawl_arc_child_bytes(&arc, 0, &sz, &owned) : NULL;
        BrawlMoveset ms;
        if (bytes && brawl_moveset_load(&s_arena, bytes, sz, &ms)) {
            DataAddr root = brawl_moveset_section(&ms, "data");
            for (int ex = 0; root && ex < 2; ex++) {
                if (!brawl_moveset_contains(&ms, root + 8u * (u32)ex, 8)) continue;
                DataAddr tb = be_u32(data_ptr(&s_arena, root + 8u * (u32)ex));
                u32 cnt = be_u32(data_ptr(&s_arena, root + 8u * (u32)ex + 4));
                for (u32 i = 0; i < cnt && i < k->n && brawl_moveset_contains(&ms, tb + 4 * i, 4); i++) {
                    DataAddr sc = be_u32(data_ptr(&s_arena, tb + 4 * i));
                    u32 st = (u32)k->first + i;
                    if (!sc || !brawl_moveset_contains(&ms, sc, 8) || st >= c->nactions) continue;
                    char nm[64];
                    snprintf(nm, sizeof nm, "kirby %s %s 0x%03X", k->file, ex ? "exit" : "action", st);
                    ScriptId id = match_assets_add_script(a, translate(&ms, sc, nm));
                    if (ex) c->exit_actions[st] = id;
                    else c->actions[st] = id;
                }
            }
            brawl_moveset_free(&ms);
        } else {
            fprintf(stderr, "brawl: Kirby's %s copy: %s is not a moveset\n", k->file, path);
        }
        free(owned);
        brawl_arc_free(&arc);
    }
}

// The ability's articles: Kirby's Generate Article 13 / 14 / 11 make the donor's articles (ftKirbyCopyAbilityProcess::shootArticle), so the donor's
// definitions (scripts, constants, models from the donor's files) sit in the art[] slots the ability owns (claim brawl.kirby.copy-articles)
static void kirby_copy_articles(MatchAssets *a, BrawlChar *c, const BrawlFighterData *kf, const BrawlFs *fs)
{
    u32 nk;
    const BrawlKcopy *tab = brawl_kcopy_table(&nk);
    for (u32 t = 0; t < nk; t++) {
        const BrawlKcopy *k = &tab[t];
        if (!k->ported || (k->art[0] < 0 && k->art[1] < 0 && k->art[2] < 0) || k->kind == 0x19) continue;   // (the Olimar ability's Pikmin is Kirby's own: kirby_pikmin_articles)
        const BrawlFighterFiles *df = brawl_fighter_by_kind(k->kind);
        if (!df) continue;
        char path[256];
        snprintf(path, sizeof path, "fighter/%s/Fit%s.pac", df->dir, df->pac);
        u32 n;
        u8 *pac = brawl_fs_read(fs, path, &n);
        BrawlFighterData d;
        if (!pac || !brawl_fighter_load(&s_arena, pac, n, &d)) {
            fprintf(stderr, "brawl: Kirby's %s copy: %s is not a moveset\n", k->file, path);
            free(pac);
            continue;
        }
        free(pac);
        BrawlChar *tmp = calloc(1, sizeof *tmp);
        tmp->base.kind = df->kind;
        tmp->base.name = df->name;
        tmp->base.game = SM_GAME_BRAWL;
        tmp->module_kind = df->kind;
        brawl_articles_load(tmp, &d, &s_arena, art_translate, a);
        brawl_articles_load_models(tmp, a, &s_arena, fs, df);
        // the copy file's own article structs (data root word 4 + k): the scripts and constants Kirby's copy of the weapon runs
        BrawlMoveset cms;
        bool have_cms = false;
        u8 *cowned = NULL;
        BrawlArc carc;
        bool have_arc = false;
        for (int s = 0; s < 3; s++) {
            s32 slot = brawl_kcopy_art_slot(k, s == 0 ? 13u : s == 1 ? 14u : 11u);
            if (k->art[s] < 0 || slot < 0 || (u32)k->art[s] >= tmp->narticles) continue;
            c->art[slot] = tmp->art[k->art[s]];
            if ((u32)slot + 1 > c->narticles) c->narticles = (u32)slot + 1;
            // (Zero Suit Samus's Paralyzer has no struct of Kirby's: it hangs on his RHaveN as on hers, her node 54; the shot's node is 440, brawl_article.c)
            if (k->kind == 0x18 && s == 0)
                for (u32 j = 0; c->joint_name && j < c->skel.njoints; j++)
                    if (c->joint_name[j] && !strcmp(c->joint_name[j], "RHaveN")) c->art[slot].bone = (s16)j;
            if (k->ovr[s] < 0) continue;
            if (k->ovr[s] >= 31) {   // (Kirby's own data header word: the Pokemon abilities' weapons, whose files hold effects only; claim brawl.kirby.copy-poke)
                DataAddr at = kf->data + 4u * (u32)k->ovr[s];
                DataAddr v = brawl_moveset_contains(&kf->ms, at, 4) ? be_u32(data_ptr(&s_arena, at)) : 0;
                char tag[64];
                snprintf(tag, sizeof tag, "kirby %s article word %d", k->file, k->ovr[s]);
                if (v) brawl_article_def_override(&c->art[slot], &kf->ms, &s_arena, v, tag, art_translate, a);
                continue;
            }
            if (!have_cms) {
                snprintf(path, sizeof path, "fighter/kirby/FitKirby%s.pac", k->file);
                u8 *cf = brawl_fs_read(fs, path, &n);
                u32 csz = 0;
                if (cf && brawl_arc_parse(cf, n, &carc)) {
                    have_arc = true;
                    const u8 *cb = carc.nchildren ? brawl_arc_child_bytes(&carc, 0, &csz, &cowned) : NULL;
                    have_cms = cb && brawl_moveset_load(&s_arena, cb, csz, &cms);
                }
                free(cf);
                if (!have_cms) break;
            }
            DataAddr root = brawl_moveset_section(&cms, "data");
            DataAddr sp = root && brawl_moveset_contains(&cms, root + 4u * (4u + (u32)k->ovr[s]), 4) ? be_u32(data_ptr(&s_arena, root + 4u * (4u + (u32)k->ovr[s]))) : 0;
            char tag[64];
            snprintf(tag, sizeof tag, "kirby %s article %d", k->file, 13 + (s == 1) - (s == 2) * 2);
            if (sp) brawl_article_def_override(&c->art[slot], &cms, &s_arena, sp, tag, art_translate, a);
        }
        if (have_cms) brawl_moveset_free(&cms);
        if (have_arc) brawl_arc_free(&carc);
        free(cowned);
        free(tmp);
        brawl_fighter_free(&d);
    }
}

// The Olimar ability's Pikmin (wnKirbyPikmin, kind 150): Kirby's own data header word 92, one struct with three actions, four subactions a colour (the colours'
// main, gfx and sfx tables at +52, +72, +92, five pointers each) and the colours' 28-byte records at +0x70 (into pf[0..6]); one def per colour from
// BRAWL_KC_ART_PIKMIN (claim brawl.kirby.copy-pikmin)
static void kirby_pikmin_articles(MatchAssets *a, BrawlChar *c, const BrawlFighterData *f, const BrawlFs *fs)
{
    const BrawlKcopy *k = brawl_kcopy_for_kind(0x19);
    if (!k || !k->ported || BRAWL_KC_ART_PIKMIN + 5 > BRAWL_ART_CAP) return;
    DataAddr at = f->data + 4u * 92u;
    if (!brawl_moveset_contains(&f->ms, at, 4)) return;
    DataAddr v = be_u32(data_ptr(&s_arena, at));
    if (!brawl_moveset_contains(&f->ms, v, 0x74)) return;
    DataAddr rec = be_u32(data_ptr(&s_arena, v + 0x70));
    for (u32 col = 0; col < 5; col++) {
        BrawlArticleDef *d = &c->art[BRAWL_KC_ART_PIKMIN + col];
        memset(d, 0, sizeof *d);
        d->wn_kind = 150;
        d->id = -1;
        char tag[48];
        snprintf(tag, sizeof tag, "kirby pikmin %u", col);
        brawl_article_def_override_ex(d, &f->ms, &s_arena, v, tag, art_translate, a, be_u32(data_ptr(&s_arena, v + 52 + 4 * col)),
                                      be_u32(data_ptr(&s_arena, v + 72 + 4 * col)), be_u32(data_ptr(&s_arena, v + 92 + 4 * col)), 4);
        d->model = (u8)col;
        d->npf = 0;
        for (u32 i = 0; i < 7 && brawl_moveset_contains(&f->ms, rec + 28 * col + 4 * i, 4); i++) {
            u32 wv = be_u32(data_ptr(&s_arena, rec + 28 * col + 4 * i));
            memcpy(&d->pf[d->npf++], &wv, 4);
        }
    }
    // the models and motions: FitKirbyPikmin00.pac group 1 (the colours' models 0..4, the motions 0..3 one file each), as the copy's costume file
    BrawlChar *tmp = calloc(1, sizeof *tmp);
    tmp->base.kind = BRAWL_KIND_COPY | 0x19;
    tmp->base.game = SM_GAME_BRAWL;
    for (u32 col = 0; col < 5; col++) {
        tmp->art[col] = c->art[BRAWL_KC_ART_PIKMIN + col];
        tmp->art[col].id = 1;
    }
    tmp->narticles = 5;
    brawl_articles_load_models(tmp, a, &s_arena, fs, brawl_kcopy_files(BRAWL_KIND_COPY | 0x19));
    for (u32 col = 0; col < 5; col++) c->art[BRAWL_KC_ART_PIKMIN + col] = tmp->art[col];
    free(tmp);
    if (c->narticles < BRAWL_KC_ART_PIKMIN + 5) c->narticles = BRAWL_KC_ART_PIKMIN + 5;
}

static void common_set_free(void)
{
    if (s_cs.have) brawl_common_free(&s_cs.c);
    brawl_inject_free(&s_inj);
    s_cs.have = false;
}

int brawl_match_begin(MatchAssets *a, char *err, size_t errlen)
{
    if (!s_disc) {
        snprintf(err, errlen, "no disc open");
        return 1;
    }
    match_assets_add_game(a, &kBrawlGame);
    common_set_free();
    data_arena_free(&s_arena);
    data_arena_init(&s_arena, 256u << 20);
    u32 n;
    u8 *pac = brawl_fs_read(&s_fs, "fighter/Fighter.pac", &n);
    if (!pac || !brawl_common_load(&s_arena, pac, n, &s_cur->c)) {
        free(pac);
        snprintf(err, errlen, "fighter/Fighter.pac unreadable");
        return 1;
    }
    free(pac);
    s_cur->have = true;
    if (brawl_inject_load(s_disc, &s_arena, &s_cur->c.ms, &s_inj))
        fprintf(stderr, "brawl: mod injects: %u files, %u writes (%u common, %u injected, %u skipped)\n",
                s_inj.nfiles, s_inj.nwrites, s_inj.ncommon, s_inj.ninj, s_inj.nskip);

    // IC-Basic common block
    u8 ic[IC_WORDS * 4];
    memset(ic, 0, sizeof ic);
    ic_fill(ic, data_ptr(&s_arena, s_cur->c.hdr[BRAWL_FTCOMMON_GLOBAL_ICS / 4]), kBrawlSoParamLayout, IC_SO_F, IC_SO_I);
    ic_fill(ic, data_ptr(&s_arena, s_cur->c.hdr[BRAWL_FTCOMMON_ICS / 4]), kBrawlFtParamLayout, IC_FT_F, IC_FT_I);
    if (s_cur->c.hdr[BRAWL_FTCOMMON_UNK4 / 4] && brawl_moveset_contains(&s_cur->c.ms, s_cur->c.hdr[BRAWL_FTCOMMON_UNK4 / 4], 16))
        memcpy(ic + 4 * IC_JOSTLE, data_ptr(&s_arena, s_cur->c.hdr[BRAWL_FTCOMMON_UNK4 / 4]), 16);
    // the item tables of dataCommon: the throws' (speed, angle, power) per throw motion 254.. (UNK2, 35 rows) and the swings' rates (UNK3, 5 x 5); claim brawl.item.throw-table
    if (s_cur->c.hdr[BRAWL_FTCOMMON_UNK2 / 4] && brawl_moveset_contains(&s_cur->c.ms, s_cur->c.hdr[BRAWL_FTCOMMON_UNK2 / 4], 420))
        memcpy(ic + 4 * IC_THROW, data_ptr(&s_arena, s_cur->c.hdr[BRAWL_FTCOMMON_UNK2 / 4]), 420);
    if (s_cur->c.hdr[BRAWL_FTCOMMON_UNK3 / 4] && brawl_moveset_contains(&s_cur->c.ms, s_cur->c.hdr[BRAWL_FTCOMMON_UNK3 / 4], 100))
        memcpy(ic + 4 * IC_SWING, data_ptr(&s_arena, s_cur->c.hdr[BRAWL_FTCOMMON_UNK3 / 4]), 100);
    {   // the top KOs' blocks (brawl_deadup_word): the raw words, as the indefinite ICs 43026 / 43027 point at them
        const u8 *fp = data_ptr(&s_arena, s_cur->c.hdr[BRAWL_FTCOMMON_ICS / 4]);
        memcpy(ic + 4 * IC_DEADUP, fp + 4 * 255, 4 * 6);
        memcpy(ic + 4 * (IC_DEADUP + 6), fp + 4 * 262, 4 * 16);
    }
    a->game_words[SM_GAME_BRAWL][BRAWL_WORD_IC] = data_arena_add(&s_arena, ic, sizeof ic);
    {   // the items' own parameters (item/ItmParam.pac allParam; claim brawl.item.param-block)
        u32 isz = 0;
        u8 *ip = brawl_itemparam_build(&s_fs, &isz);
        a->game_words[SM_GAME_BRAWL][BRAWL_WORD_ITEMS] = ip ? data_arena_add(&s_arena, ip, isz) : 0;
        free(ip);
    }

    // Common actions (0x000..0x111) and the interrupt groups
    s_cur->nactions = s_cur->c.nactions < SM_ARRAY_COUNT(s_cur->actions) ? s_cur->c.nactions : SM_ARRAY_COUNT(s_cur->actions);
    for (u32 i = 0; i < s_cur->nactions; i++) {
        static char names[0x120][24];
        snprintf(names[i], sizeof names[i], "action 0x%03X", i);
        s_cur->actions[i] = match_assets_add_script(
            a, translate(&s_cur->c.ms, brawl_common_action_script(&s_arena, &s_cur->c, i, false), names[i]));
        static char xnames[0x120][24];
        DataAddr xs = brawl_common_action_script(&s_arena, &s_cur->c, i, true);
        snprintf(xnames[i], sizeof xnames[i], "exit 0x%03X", i);
        s_cur->exits[i] = xs ? match_assets_add_script(a, translate(&s_cur->c.ms, xs, xnames[i])) : 0;
    }
    s_cur->ngroups = 0;
    for (u32 i = 0; i < s_cur->c.ms.nsections && s_cur->ngroups < SM_ARRAY_COUNT(s_cur->groups); i++) {
        const char *nm = s_cur->c.ms.sec_name[i];
        if (strncmp(nm, "statusAnimCmdGroup_CHK_", 23)) continue;
        s_cur->groups[s_cur->ngroups++] = match_assets_add_script(a, translate(&s_cur->c.ms, s_cur->c.ms.sec_addr[i], nm));
    }
    return 0;
}

int brawl_match_add_enemies(MatchAssets *a, const u8 *kinds, char *err, size_t errlen)
{
    // `kinds`: a kind list (BEN_KINDS bytes, ben_list_kind); each kind's data (and its scripts: brawl_enemy_psa.c runs it from them) goes into the arena, the set that
    // names them at BRAWL_WORD_ENEMY
    BrawlEnemySet set;
    memset(&set, 0, sizeof set);
    BrawlEnemyData *d = malloc(sizeof *d);
    if (!d) return snprintf(err, errlen, "out of memory"), 1;
    for (u32 i = 0; i < BEN_KINDS; i++) {
        s32 kind = ben_list_kind(kinds, i);
        if (kind < 0) break;
        bool dup = false;
        for (u32 j = 0; j < set.n; j++) dup |= set.kind[j] == kind;
        if (dup) continue;
        BrawlEnemyHurtOut ho = { NULL, 0, NULL, 0 };
        if (!brawl_enemy_load_ex(&s_fs, kind, d, &ho) || !brawl_enemy_load_scripts(&s_fs, kind, a, d)) {
            free(ho.pose);
            free(ho.ltrk);
            free(d);
            return snprintf(err, errlen, "the Subspace enemy %d isn't in the files", (int)kind), 1;
        }
        // (a kind hit through its posed hurt parts, Tabuu: the poses go in the arena beside it)
        if (ho.n) d->hurt_at = data_arena_add(&s_arena, ho.pose, ho.n * (u32)sizeof *ho.pose);
        if (ho.nltrk) d->ltrk_at = data_arena_add(&s_arena, ho.ltrk, ho.nltrk * (u32)sizeof *ho.ltrk);   // (and its long blow tracks)
        free(ho.pose);
        free(ho.ltrk);
        set.kind[set.n] = kind;
        set.at[set.n++] = data_arena_add(&s_arena, d, sizeof *d);
    }
    free(d);
    a->game_words[SM_GAME_BRAWL][BRAWL_WORD_ENEMY] = set.n ? data_arena_add(&s_arena, &set, sizeof set) : 0;
    return 0;
}

void brawl_match_end(MatchAssets *a)
{
    DataArena d = s_arena;
    d.mem = realloc(d.mem, d.used ? d.used : 1);
    d.cap = d.used;
    memset(&s_arena, 0, sizeof s_arena);
    match_assets_set_data(a, SM_GAME_BRAWL, d);
    common_set_free();
}

int brawl_match_set_stage(MatchAssets *a, const char *name, char *err, size_t errlen)
{
    Stage st;
    BrawlStageInfo info;
    BrawlStageMotions mo;
    if (!brawl_stage_load_motions(&s_fs, name, &st, &info, &mo)) {
        snprintf(err, errlen, "stage %s unreadable", name);
        return 1;
    }
    // the stage's own logic (brawl_ground.h), which may start some of its objects off
    a->game_words[SM_GAME_BRAWL][BRAWL_WORD_GROUND] = brawl_gr_build(&s_fs, name, &st, &s_arena);
    // the stage's gimmicks (brawl_gimmick.h): their descriptor, and their changes to the collision before it is set
    static u32 gw[1024];
    u32 ngw = brawl_gimmick_build(&s_fs, name, &st, &info, gw, SM_ARRAY_COUNT(gw));
    match_assets_set_stage(a, SM_GAME_BRAWL, &st);
    a->game_words[SM_GAME_BRAWL][BRAWL_WORD_GIMMICK] = 0;
    if (ngw) {
        static u8 raw[4 * 1024];
        for (u32 i = 0; i < ngw; i++) be_w32(raw + 4 * i, gw[i]);
        a->game_words[SM_GAME_BRAWL][BRAWL_WORD_GIMMICK] = data_arena_add(&s_arena, raw, 4 * ngw);
    }
    // the match camera's stage block (brawl_cam.h)
    {
        f32 v[BRAWL_CAM_BLOCK_WORDS];
        brawl_cam_block_from_stage(&st, &info, v);
        u8 raw[4 * BRAWL_CAM_BLOCK_WORDS];
        for (int i = 0; i < BRAWL_CAM_BLOCK_WORDS; i++) {
            u32 bits;
            memcpy(&bits, &v[i], 4);
            be_w32(raw + 4 * i, bits);
        }
        a->game_words[SM_GAME_BRAWL][BRAWL_WORD_CAMERA] = data_arena_add(&s_arena, raw, sizeof raw);
    }
    // the moving objects' motions for brawl_ground_step (brawl_env.h): their frames, then the descriptor
    a->game_words[SM_GAME_BRAWL][BRAWL_WORD_STAGE] = 0;
    if (mo.n) {
        u8 *desc = calloc(1, 4 + 16 * mo.n);
        be_w32(desc, mo.n);
        for (u32 i = 0; i < mo.n; i++) {
            const BrawlStageMotion *m = &mo.m[i];
            u32 nb = 24u * m->period;
            u8 *fr = malloc(nb);
            for (u32 k = 0; k < 6u * m->period; k++) {
                u32 bits;
                memcpy(&bits, &m->xf[k], 4);
                be_w32(fr + 4 * k, bits);
            }
            DataAddr at = data_arena_add(&s_arena, fr, nb);
            free(fr);
            u8 *e = desc + 4 + 16 * i;
            be_w32(e, (u32)m->object);
            be_w32(e + 4, m->period);
            be_w32(e + 8, m->phase);
            be_w32(e + 12, at);
        }
        a->game_words[SM_GAME_BRAWL][BRAWL_WORD_STAGE] = data_arena_add(&s_arena, desc, 4 + 16 * mo.n);
        free(desc);
    }
    // the by-material effect and friction table (SCLA; brawl_psa.c brawl_gfx_event, brawl_status.c brawl_floor_friction)
    a->game_words[SM_GAME_BRAWL][BRAWL_WORD_MATFX] = 0;
    if (info.nmatfx) {
        u8 raw[4 + 24 * 32];
        be_w32(raw, info.nmatfx);
        for (u32 i = 0; i < info.nmatfx; i++) {
            u8 *e = raw + 4 + 24 * i;
            be_w32(e, (u32)info.matfx[i].id);
            be_w32(e + 4, (u32)info.matfx[i].keep[0] | (u32)info.matfx[i].keep[1] << 1 | (u32)info.matfx[i].keep[2] << 2);
            for (int k = 0; k < 3; k++) be_w32(e + 8 + 4 * k, info.matfx[i].eff[k]);
            f32 fr = info.matfx[i].friction;
            u32 fb;
            memcpy(&fb, &fr, 4);
            be_w32(e + 20, fb);   // (the floor friction: brawl_floor_friction)
        }
        a->game_words[SM_GAME_BRAWL][BRAWL_WORD_MATFX] = data_arena_add(&s_arena, raw, 4 + 24 * info.nmatfx);
    }
    brawl_stage_motions_free(&mo);
    return 0;
}

// Per-fighter constants IC-Basic 23180..23193 (JabType, Jab, RapidJab, Ftilt, Fsmash, Multijump,
// Glide, Crawl, DA->Crouch, WallJump, WallCling, Zair, ThrownType, CaptureSize) by ftKind.
// Source: BrawlRE docs/Brawl/Variables/IC_Constants.md (tier 4; claim brawl.ic.char-constants).
static const s8 kCharConst[0x37][14] = {
    { 1, 3, 0, 1, 1, 1, 0, 0, 0, 1, 0, 0, 0, 1 }, { 2, 2, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 2, 0 },
    { 2, 3, 0, 1, 2, 1, 0, 0, 0, 0, 0, 1, 0, 0 }, { 1, 2, 0, 1, 1, 1, 0, 0, 0, 1, 0, 1, 0, 0 },
    { 2, 2, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0, 0, 1 }, { 1, 2, 1, 1, 1, 2, 0, 0, 0, 0, 0, 0, 1, 1 },
    { 1, 2, 1, 1, 1, 1, 0, 0, 0, 1, 0, 0, 0, 0 }, { 0, 1, 0, 1, 1, 1, 0, 1, 0, 1, 0, 0, 0, 1 },
    { 2, 3, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0, 0, 1 }, { 1, 3, 1, 1, 1, 1, 0, 0, 0, 1, 0, 0, 0, 0 },
    { 1, 3, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1 }, { 2, 2, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0, 2, 0 },
    { 2, 2, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 3, 0 }, { 0, 1, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 3, 0 },
    { 1, 2, 1, 1, 1, 1, 0, 1, 0, 1, 1, 0, 0, 0 }, { 2, 2, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1 },
    { 2, 2, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1 }, { 2, 2, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 1, 1 }, { 1, 2, 1, 1, 1, 1, 0, 0, 0, 1, 0, 0, 0, 0 },
    { 1, 1, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0 }, { 2, 2, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0, 0, 1 },
    { 3, 0, 1, 3, 1, 2, 1, 0, 0, 0, 0, 0, 0, 1 }, { 2, 3, 1, 1, 1, 2, 1, 0, 0, 0, 0, 0, 0, 0 },
    { 1, 3, 0, 1, 1, 1, 0, 1, 0, 1, 0, 0, 0, 0 }, { 2, 2, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1 },
    { 1, 3, 0, 1, 1, 1, 0, 0, 0, 0, 0, 1, 0, 1 }, { 2, 3, 1, 1, 1, 1, 0, 1, 0, 1, 1, 0, 0, 0 },
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 }, { 2, 3, 0, 1, 1, 2, 1, 0, 0, 0, 0, 0, 0, 0 },
    { 1, 3, 0, 1, 1, 1, 0, 1, 0, 1, 1, 0, 0, 1 }, { 1, 2, 1, 1, 1, 1, 0, 1, 0, 0, 0, 0, 0, 1 },
    { 2, 2, 1, 1, 1, 2, 0, 0, 0, 0, 0, 0, 2, 0 }, { 1, 3, 0, 1, 1, 1, 0, 1, 0, 1, 1, 0, 0, 0 },
    { 1, 3, 0, 1, 2, 1, 0, 0, 0, 0, 0, 0, 0, 0 }, { 1, 2, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 }, { 1, 2, 0, 1, 1, 2, 0, 0, 0, 0, 0, 0, 1, 1 },
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 }, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 },
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 }, { 2, 3, 0, 1, 2, 1, 0, 0, 0, 1, 0, 1, 0, 1 },
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 }, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1 },
    { 1, 3, 0, 1, 1, 1, 0, 0, 0, 1, 0, 0, 0, 0 }, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 1 },
    { 1, 3, 0, 2, 1, 1, 0, 1, 1, 0, 0, 0, 0, 0 }, { 1, 3, 0, 1, 1, 1, 0, 0, 0, 1, 0, 0, 0, 0 },
    { 2, 2, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0, 2, 0 }, { 2, 2, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0, 0, 1 },
    { 1, 3, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0 }, { 0, 1, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 1, 3, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1 }, { 1, 2, 1, 1, 1, 2, 0, 0, 0, 0, 0, 0, 0, 1 },
    { 1, 3, 0, 1, 1, 1, 0, 0, 0, 1, 0, 0, 0, 1 },
};

// The interrupt groups' terms, as the game builds them when a fighter is created: each group
// script selects its group (02 0C n), then creates terms (02 00 / 02 01, with 02 04 / 02 05 extra
// requirements that follow them). The scripts' only branches test per-fighter constants
// (IC-Basic 23185, multijump), which are known here.
static bool const_true(const BrawlChar *c, const u32 *a)
{
    // IF op words after the header: [0] op, [1] raw event, [2] target, then (type, value) pairs:
    // the requirement, then its args (variable, method, value)
    u32 req = a[4] & 0x7FFFFFFFu;
    bool neg = (a[4] >> 31) != 0;
    bool v = false;
    if (req == 7) {   // compare IC-Basic constant with a value
        u32 var = a[6], method = a[8], rhs_t = a[9], rhs = a[10];
        s32 lhs = 0;
        u32 idx = var & 0xFFFFFF;
        if ((var >> 28) == 0 && idx >= 23180 && idx < 23194) lhs = c->icc[idx - 23180];
        f32 r = rhs_t == 1 ? (f32)(s32)rhs / 60000.0F : (f32)(s32)rhs;
        f32 l = (f32)lhs;
        switch (method) {
        case 0: v = l < r; break;
        case 1: v = l <= r; break;
        case 2: v = l == r; break;
        case 3: v = l != r; break;
        case 4: v = l >= r; break;
        default: v = l > r; break;
        }
    }
    return neg ? !v : v;
}

static void collect_terms(const MatchAssets *a, BrawlChar *c, ScriptId sid)
{
    const Script *s = a->scripts[sid];
    u32 group = 0;
    u32 stack[8], sp = 0, pc = 0;
    // collected per group, in creation order; merged into c->terms by group afterwards
    for (int guard = 0; guard < 4096 && pc < s->nwords; guard++) {
        u32 h = s->words[pc], op = SM_SCRIPT_OP(h), n = SM_SCRIPT_NARGS(h);
        const u32 *arg = &s->words[pc + 1];
        u32 next = pc + 1 + n;
        if (op == SOP_RETURN || op == SOP_END) {
            if (!sp) break;
            next = stack[--sp];
        } else if (op == SOP_CALL) {
            if (sp < 8) stack[sp++] = next;
            next = arg[0];
        } else if (op == SOP_GOTO) {
            next = arg[0];
        } else if (op == SOP_GAME && n >= 3) {
            u32 gop = arg[0], ev = arg[1];
            if (gop == BRAWL_SOP_IF && !const_true(c, arg)) next = arg[2];
            else if (gop == BRAWL_SOP_INTERRUPT) {
                u32 code = (ev >> 16) & 0xFF;
                if (code == 0x0C && n >= 5) group = arg[4];   // 02 0C n: the group terms go to
                else if ((code == 0x00 || code == 0x01 || code == 0x03) && c->nterms < BRAWL_MAX_GROUP_TERMS && group > 0 &&
                           group < BRAWL_NGROUPS) {
                    // (02 03: the fighter's own form of Change Action Status, group, id, flags, action, requirement: Peach's group script)
                    BrawlTerm *t = &c->terms[c->nterms++];
                    t->script = sid;
                    t->pc = pc;
                    t->status_id = (code == 0x00 && n >= 5) || (code == 0x03 && n >= 7) ? (u16)arg[code == 0x03 ? 6 : 4] : 0;
                    t->group = (u8)group;
                }
            }
        }
        pc = next;
    }
}

static int cmp_term(const void *x, const void *y)
{
    const BrawlTerm *a = x, *b = y;
    if (a->group != b->group) return a->group < b->group ? -1 : 1;
    return 0;
}

// A fighter to add: where its files are read (the disc) and which.
typedef struct BrawlCharSpec {
    const BrawlFs *fs;              // NULL: the disc
    const BrawlFighterFiles *ff;    // its files (dir, Fit<pac>.pac, the motion file)
} BrawlCharSpec;
static s32 add_char_spec(MatchAssets *a, const BrawlCharSpec *sp, char *err, size_t errlen);

s32 brawl_match_add_char(MatchAssets *a, const char *name)
{
    const BrawlFighterFiles *ff = brawl_fighter_by_name(name);
    if (!ff) return -1;
    BrawlCharSpec sp = { &s_fs, ff };
    char err[160];
    s32 id = add_char_spec(a, &sp, err, sizeof err);
    if (id < 0 && err[0]) fprintf(stderr, "brawl: %s\n", err);
    return id;
}

// One child of an ARC (nested ARCs by the index path, -1 ends it) into the arena; 0 when it isn't there
static DataAddr arc_child_to_arena(const u8 *file, u32 size, const int *path, u32 *out_n)
{
    BrawlArc arc;
    *out_n = 0;
    if (!file || !brawl_arc_parse(file, size, &arc)) return 0;
    DataAddr at = 0;
    u8 *own = NULL;
    u32 sz = 0;
    const u8 *d = path[0] >= 0 && path[0] < (int)arc.nchildren ? brawl_arc_child_bytes(&arc, (u32)path[0], &sz, &own) : NULL;
    if (d && path[1] >= 0) at = arc_child_to_arena(d, sz, path + 1, out_n);
    else if (d && sz) at = data_arena_add(&s_arena, d, sz), *out_n = sz;
    free(own);
    brawl_arc_free(&arc);
    return at;
}

// Nana's CPU data (claim brawl.nana.ai-data): her own script pack and AIPD (FitPopoMotionEtc.pac: the Etc ARC (child 0), its ARC ai_nana (child 2,
// index 11), its children 0 (AIPD) and 1 (the script pack)) and the common tables of Fighter.pac child 3 (ai_common: 0 the per-character reference
// parameters, 1 the system parameters, 3 the common script pack). The act mode (brawl_ai_act.c) reads them; missing files leave them 0.
static void nana_ai_load(BrawlChar *c, const BrawlFs *fs, const BrawlFighterFiles *ff)
{
    char path[256];
    u32 n = 0;
    snprintf(path, sizeof path, "fighter/%s/Fit%sMotionEtc.pac", ff->dir, ff->pac);
    u8 *file = brawl_fs_read(fs, path, &n);
    static const int kPack[] = { 0, 2, 1, -1 }, kAipd[] = { 0, 2, 0, -1 };
    c->ai_pack = arc_child_to_arena(file, n, kPack, &c->ai_pack_n);
    c->ai_aipd = arc_child_to_arena(file, n, kAipd, &c->ai_aipd_n);
    free(file);
    file = brawl_fs_read(fs, "fighter/Fighter.pac", &n);
    static const int kRefer[] = { 3, 0, -1 }, kSys[] = { 3, 1, -1 }, kCpack[] = { 3, 3, -1 };
    c->ai_refer = arc_child_to_arena(file, n, kRefer, &c->ai_refer_n);
    c->ai_sys = arc_child_to_arena(file, n, kSys, &c->ai_sys_n);
    c->ai_cpack = arc_child_to_arena(file, n, kCpack, &c->ai_cpack_n);
    free(file);
    if (!c->ai_pack || !c->ai_cpack || !c->ai_refer || !c->ai_aipd) fprintf(stderr, "brawl: Nana's AI data not found (the act mode stays empty)\n");
}

static s32 add_char_spec(MatchAssets *a, const BrawlCharSpec *sp, char *err, size_t errlen)
{
    const BrawlFighterFiles *ff = sp->ff;
    const BrawlFs *fs = sp->fs ? sp->fs : &s_fs;
    err[0] = 0;
    if (!ff || !s_cur->have) {
        snprintf(err, errlen, "%s", s_cur->have ? "no fighter files" : "no match begun");
        return -1;
    }
    char path[256];
    snprintf(path, sizeof path, "fighter/%s/Fit%s.pac", ff->dir, ff->pac);
    u32 n;
    u8 *pac = brawl_fs_read(fs, path, &n);
    BrawlFighterData f;
    if (!pac || !brawl_fighter_load(&s_arena, pac, n, &f)) {
        snprintf(err, errlen, "%s: %s", path, pac ? "not a moveset" : "missing");
        free(pac);
        return -1;
    }
    free(pac);
    // The Ice Climbers' Nana runs the second set of subaction scripts (header words 31..34) with her own blows (damage 4 / 5 / 5 where his dtilt has 6; claim brawl.nana.scripts)
    if (ff->kind == 0x10 && f.sub_tab[0]) f.use_sub = true;
    BrawlChar *c = calloc(1, sizeof *c);
    c->module_kind = ff->kind;
    c->base.name = ff->name;
    c->base.kind = ff->kind;
    c->base.game = SM_GAME_BRAWL;
    c->attr = brawl_fighter_attrs(&f);
    const u8 *at = data_ptr(&s_arena, c->attr);
    // IC-Basic 3000+k / 23000+k: the attribute floats and ints in order, counted from 1
    // (ref: ftParamCustomizeModuleImpl::getParamFloat / getParamInt; claim brawl.ic.attr-order)
    u32 nf = 1, ni = 1;
    for (int i = 0; i < SM_ARRAY_COUNT(kBrawlAttrFields); i++) {
        const u8 *p = at + kBrawlAttrFields[i].offset;
        if (kBrawlAttrFields[i].kind == SM_FIELD_S32) {
            if (ni < SM_ARRAY_COUNT(c->ici)) c->ici[ni++] = be_s32(p);
        } else if (nf < SM_ARRAY_COUNT(c->icf)) {
            c->icf[nf++] = be_f32(p);
        }
    }
    c->model_scale = be_f32(at + 0xB4);
    c->weight = be_f32(at + 0xB0);
    c->throw_flags = be_s32(at + 0x2DC);
    // soCaptureModuleImpl::setNodes' height (0x80770BCC, set before the match; its source wasn't found):
    // Fox's peeked 7.66704; Marth's taken from his catch module's (8.754), claim brawl.grab.capture-height
    c->capture_h = ff->kind == 0x06 ? 7.66704F : ff->kind == 0x11 ? 8.754F : 8.0F;
    // measured off Kirby's swallow of the fighter (the victim's place in the mouth, tests/brawl/sp_kirby_copy_*; claim brawl.kirby.capture-height): the heights the
    // others' bodies hang at when HipN is placed 8.0 under the mouth's point is off by the difference
    static const struct { s8 kind; f32 h; } kCaptureH[] = {
        { 0x00, 5.36568F }, { 0x08, 5.36568F }, { 0x01, 9.1638F }, { 0x02, 8.4696F }, { 0x03, 10.1004F }, { 0x04, 2.995F }, { 0x07, 4.947F }, { 0x09, 6.933F },
        { 0x0A, 1.8855F }, { 0x0B, 9.1261F }, { 0x0C, 7.5319F }, { 0x0D, 7.6873F }, { 0x0E, 6.8423F }, { 0x0F, 3.9563F }, { 0x12, 1.1937F }, { 0x13, 9.0078F },
        { 0x14, 12.2829F }, { 0x15, 2.9863F }, { 0x16, 2.3741F }, { 0x17, 6.6602F }, { 0x18, 10.7841F }, { 0x1A, 1.5298F }, { 0x1B, 4.8204F }, { 0x20, 8.7226F },
        { 0x21, 9.4689F }, { 0x22, 7.923F }, { 0x23, 0.323F }, { 0x25, 2.4F }, { 0x29, 4.823F }, { 0x2C, 9.1905F }, { 0x2E, 8.7239F }, { 0x2F, 5.2375F },
    };
    for (u32 i = 0; i < SM_ARRAY_COUNT(kCaptureH); i++)
        if (kCaptureH[i].kind == ff->kind) c->capture_h = kCaptureH[i].h;
    c->xrotn = (s16)be_s32(at + 0x1E0);
    c->hipn = (s16)be_s32(at + 0x158);
    // (Kirby's and Wario's nodes are named 400 + index, brawl_node: XRotN is 406, HipN 408 for Kirby; claim brawl.hit.hurtbox-node-ids)
    if ((c->base.kind == 0x05 || c->base.kind == 0x15 || c->base.kind == 0x31) && c->xrotn >= 400) c->xrotn = (s16)(c->xrotn - 400);
    if ((c->base.kind == 0x05 || c->base.kind == 0x15 || c->base.kind == 0x31) && c->hipn >= 400) c->hipn = (s16)(c->hipn - 400);
    // leg IK parameters (ref: setSolverParamData 0x80099734 reads 0x2A0..0x2BC); cosines by the table
    {
        f32 s, co;
        brawl_sincos_fidx(be_f32(at + 0x2A0) * (256.0F / 360.0F), &s, &co);
        c->ik_cos_max = co;
        brawl_sincos_fidx(be_f32(at + 0x2A4) * (256.0F / 360.0F), &s, &co);
        c->ik_cos_min = co;
        c->ik_height = be_f32(at + 0x2B0);
        c->ik_toe_height = be_f32(at + 0x2B4);
        c->ik_toe_limit = be_f32(at + 0x2BC) * 0.017453292F;
    }
    // Hurtboxes (misc section; claim brawl.fmt.misc-hurtboxes): the flags' bone, region (part) and
    // zone (height) as the game's soCollisionHitData holds them (the probe's hurtbox x.brawl fields)
    DataAddr hurt[SM_HURTBOXES];
    c->nhurt = brawl_fighter_hurtboxes(&s_arena, &f, hurt, SM_HURTBOXES);
    for (u32 i = 0; i < c->nhurt; i++) {
        const u8 *p = data_ptr(&s_arena, hurt[i]);
        u32 fl = be_u16(p + 0x1C);
        BrawlHurtDef *h = &c->hurt[i];
        h->a = v3(be_f32(p), be_f32(p + 4), be_f32(p + 8));
        h->b = v3(be_f32(p + 12), be_f32(p + 16), be_f32(p + 20));
        h->radius = be_f32(p + 24);
        // Node ids 400+k name bone k, as in scripts (brawl_node): Kirby's hurtboxes are on 409 BodyN,
        // 430/437 the shoulders, 446/455 the feet (claim brawl.hit.hurtbox-node-ids)
        h->bone = (s16)(fl >> 7);
        if ((c->base.kind == 0x05 || c->base.kind == 0x15 || c->base.kind == 0x31) && h->bone >= 400) h->bone = (s16)(h->bone - 400);
        h->part = (u8)((fl >> 5) & 3);
        h->height = (u8)((fl >> 3) & 3);
    }
    // Effect body points (ref: soEffectModuleImpl::getNode node -2 reads {u32 node, f32 x y z, f32 w} entries, round robin; measured with the
    // probe: Wolf's list is misc + 4 -> 7 entries). claim brawl.fx.body-points
    {
        DataAddr misc = f.hdr[BRAWL_FTDATA_MISC / 4];
        c->nbody = 0;
        if (misc && brawl_moveset_contains(&f.ms, misc + 4, 8)) {
            DataAddr list = be_u32(data_ptr(&s_arena, misc + 4));
            u32 n = be_u32(data_ptr(&s_arena, misc + 8));
            for (u32 i = 0; i < n && i < 16 && brawl_moveset_contains(&f.ms, list + 20 * i, 20); i++) {
                const u8 *p = data_ptr(&s_arena, list + 20 * i);
                c->body[c->nbody].bone = (s16)be_s32(p);
                c->body[c->nbody].off = v3(be_f32(p + 4), be_f32(p + 8), be_f32(p + 12));
                c->nbody++;
            }
        }
    }
    // The anchored item positions (data header word 0x40, 28-byte entries {s32 bone, f32 translate[3], f32 rotate[3]}; the flower item is entry 1:
    // Fox 46 (0, 2.319, 0.575), Mario 40 (0, 1.4835, -0.3708), Bowser 51 (0, 6.5293, 1.8009), each the item's place on the head the probe
    // shows). claim brawl.flower.anchor
    {
        DataAddr at = f.hdr[BRAWL_FTDATA_ANCHORED_ITEM_POSITIONS / 4];
        u32 sz = f.hdr_size[BRAWL_FTDATA_ANCHORED_ITEM_POSITIONS / 4];
        c->nanchor = 0;
        for (u32 i = 0; at && i < 4 && (sz == 0 || (i + 1) * 28 <= sz) && brawl_moveset_contains(&f.ms, at + 28 * i, 28); i++) {
            const u8 *p = data_ptr(&s_arena, at + 28 * i);
            c->anchor[i].bone = (s16)be_s32(p);
            c->anchor[i].off = v3(be_f32(p + 4), be_f32(p + 8), be_f32(p + 12));
            c->anchor[i].rot = v3(be_f32(p + 16), be_f32(p + 20), be_f32(p + 24));
            c->nanchor = i + 1;
        }
    }
    // Idle-motion tables: misc[0] (IC-Basic indefinite 43009) and misc[12] (43017), {subaction,
    // weight} pairs ended by -1 (ref: ftSwitchDecideModuleImpl::decideSwitch, getRandomMotionKind)
    DataAddr misc = f.hdr[BRAWL_FTDATA_MISC / 4];
    for (int t = 0; t < 2; t++) {
        s32 *out = t == 0 ? c->wait_table : c->squat_wait_table;
        for (int i = 0; i < 16; i++) out[i] = -1;
        u32 word = t == 0 ? 0 : 12;
        if (!misc || !brawl_moveset_contains(&f.ms, misc + 4 * word, 4)) continue;
        DataAddr tab = be_u32(data_ptr(&s_arena, misc + 4 * word));
        for (int i = 0; i < 15 && brawl_moveset_contains(&f.ms, tab + 4 * (u32)i, 4); i++) {
            out[i] = be_s32(data_ptr(&s_arena, tab + 4 * (u32)i));
            if (i % 2 == 0 && out[i] == -1) break;
        }
    }
    // The glide block (misc word 14: IC-Basic indefinite 43019, as 43017 is word 12; Meta Knight's: 80, -70, ...,
    // 1.7 start speed; ref: ftStatusUniqProcessGlide 0x80872908)
    memset(c->glide, 0, sizeof c->glide);
    if (misc && brawl_moveset_contains(&f.ms, misc + 4 * 14, 4)) {
        DataAddr gb = be_u32(data_ptr(&s_arena, misc + 4 * 14));
        if (gb && brawl_moveset_contains(&f.ms, gb, 4 * (u32)SM_ARRAY_COUNT(c->glide)))
            for (u32 i = 0; i < SM_ARRAY_COUNT(c->glide); i++) c->glide[i] = be_f32(data_ptr(&s_arena, gb + 4 * i));
    }
    // The crawl block (misc word 15 -> {forward speed, back speed}; ref: ftStatusUniqProcessSquatWalk 0x80873A30 reads
    // ParamEtc +0x3C; claim brawl.crawl)
    memset(c->crawl, 0, sizeof c->crawl);
    if (misc && brawl_moveset_contains(&f.ms, misc + 4 * 15, 4)) {
        DataAddr cb = be_u32(data_ptr(&s_arena, misc + 4 * 15));
        if (cb && brawl_moveset_contains(&f.ms, cb, 8))
            for (u32 i = 0; i < 2; i++) c->crawl[i] = be_f32(data_ptr(&s_arena, cb + 4 * i));
    }
    // The multi-jump block (misc word 13: IC-Basic indefinite 43018; BrawlCrate FDefMultiJump; claim brawl.jump.multi)
    c->mj_nturn = 0;
    memset(c->mj_f, 0, sizeof c->mj_f);
    memset(c->mj_hop, 0, sizeof c->mj_hop);
    memset(c->mj_turn, 0, sizeof c->mj_turn);
    if (misc && brawl_moveset_contains(&f.ms, misc + 4 * 13, 4)) {
        DataAddr mb = be_u32(data_ptr(&s_arena, misc + 4 * 13));
        if (mb && brawl_moveset_contains(&f.ms, mb, 0x1C)) {
            for (u32 i = 0; i < 4; i++) c->mj_f[i] = be_f32(data_ptr(&s_arena, mb + 4 * i));
            DataAddr hop = be_u32(data_ptr(&s_arena, mb + 0x10));
            for (u32 i = 0; hop && i < SM_ARRAY_COUNT(c->mj_hop) && brawl_moveset_contains(&f.ms, hop + 4 * i, 4); i++)
                c->mj_hop[i] = be_f32(data_ptr(&s_arena, hop + 4 * i));
            DataAddr turn = be_u32(data_ptr(&s_arena, mb + 0x14));
            u32 nt = be_u32(data_ptr(&s_arena, mb + 0x18));
            for (u32 i = 0; turn && i < nt && i < SM_ARRAY_COUNT(c->mj_turn) && brawl_moveset_contains(&f.ms, turn + 4 * i, 4); i++)
                c->mj_turn[c->mj_nturn++] = be_f32(data_ptr(&s_arena, turn + 4 * i));
        }
    }
    // Bone references (misc word 9: 10 node ids; brawllib_rs misc_section.rs BoneRefs): scripts name
    // nodes 300+k to mean the k-th (ref: ftModelModuleImpl::getCorrectNodeId)
    for (int i = 0; i < 10; i++) c->bone_ref[i] = -1;
    if (misc && brawl_moveset_contains(&f.ms, misc + 4 * 9, 4)) {
        DataAddr refs = be_u32(data_ptr(&s_arena, misc + 4 * 9));
        for (int i = 0; i < 10 && brawl_moveset_contains(&f.ms, refs + 4 * (u32)i, 4); i++)
        {
            s32 id = be_s32(data_ptr(&s_arena, refs + 4 * (u32)i));
            c->bone_ref[i] = (s16)(id >= 400 && (c->base.kind == 0x15 || c->base.kind == 0x05 || c->base.kind == 0x31) ? id - 400 : id);   // (Wario's table names nodes 400+k)
        }
    }
    // Cliff hang data (misc + 0x14 {offset, count}, 16-byte {off x, off y, width, height} entries;
    // brawllib_rs misc_section.rs ledge_grab_boxes, whose field names don't fit how the game reads
    // them: soGroundModuleImpl::selectCliffHangData, grCollStatus::getCliffCheckBox)
    c->ncliff = 0;
    if (misc && brawl_moveset_contains(&f.ms, misc + 0x14, 8)) {
        DataAddr tab = be_u32(data_ptr(&s_arena, misc + 0x14));
        u32 n = be_u32(data_ptr(&s_arena, misc + 0x18));
        for (u32 i = 0; i < n && i < 4 && brawl_moveset_contains(&f.ms, tab + 16 * i, 16); i++, c->ncliff++)
            for (int k = 0; k < 4; k++) c->cliff_box[i][k] = be_f32(data_ptr(&s_arena, tab + 16 * i + 4 * (u32)k));
    }
    // The footstool's areas: the area list (misc + 0x1C {offset, count}, IC-Basic indefinite 43013; 32-byte records: +0 shape, +1 kind, +2 flags,
    // +4 / +8 the target masks, +0xC node, +0x10..0x1C {x, y, w, h}; ref: soAreaInstance::create 0x807B1468, update 0x807B1800) entries 1 and 2,
    // which ftAreaModuleImpl::setAreaData (0x80858ACC, from the fighter's constructor) overwrites from the attributes: area 1's y, w, h from
    // 0x248..0x250 and area 2's w, h from 0x254..0x258 (the probe's Fox: 1, 6, 6 and 2, 2). Claim brawl.tread.area
    memset(c->tread_act, 0, sizeof c->tread_act);
    memset(c->tread_pas, 0, sizeof c->tread_pas);
    c->tread_act_flags = 0;
    c->tread_act_shape = c->tread_pas_shape = 0xFF;   // (none)
    if (misc && brawl_moveset_contains(&f.ms, misc + 0x1C, 8)) {
        DataAddr tab = be_u32(data_ptr(&s_arena, misc + 0x1C));
        u32 n = be_u32(data_ptr(&s_arena, misc + 0x20));
        const u8 *ab = data_ptr(&s_arena, c->attr);
        if (n > 2 && brawl_moveset_contains(&f.ms, tab + 32, 64)) {
            const u8 *r1 = data_ptr(&s_arena, tab + 32), *r2 = data_ptr(&s_arena, tab + 64);
            c->tread_act_shape = r1[0];
            c->tread_act_flags = be_u16(r1 + 2);
            c->tread_act[0] = be_f32(r1 + 0x10);
            for (int k = 0; k < 3; k++) c->tread_act[1 + k] = be_f32(ab + 0x248 + 4 * (u32)k);
            c->tread_pas_shape = r2[0];
            for (int k = 0; k < 2; k++) c->tread_pas[k] = be_f32(ab + 0x254 + 4 * (u32)k);
        }
    }
    // The air tether's block (misc word 17, IC-Basic indefinite 43022: ftStatusUniqProcessAirLasso::initStatus puts its first word in
    // RA-Basic 1, the hang time: 180 frames for Zero Suit Samus)
    c->lasso_time = 0;
    if (misc && brawl_moveset_contains(&f.ms, misc + 4 * 17, 4)) {
        DataAddr lb = be_u32(data_ptr(&s_arena, misc + 4 * 17));
        if (brawl_moveset_contains(&f.ms, lb, 4)) c->lasso_time = be_s32(data_ptr(&s_arena, lb));
    }
    // The thrown part (misc + 0x48 -> {record} -> record + 4): the hurt part a throw's hit names on this fighter. Its grabber's
    // ftStatusUniqProcessThrow::initStatus (0x808838D4) sends link event 11, which the victim's Fighter::notifyEventLink
    // (0x8083D35C) answers with hurt group 0 and this part ([[[ParamEtc + 0x48]] + 4]); they become the thrower's RA-Basic 3 / 4,
    // which every throw's 06 0F passes to soCollisionAttackModuleImpl::hitAbsolute (0x80745990) as the part the absolute attack
    // logs (soCollision::checkAbsolute 0x807417D4, log +0x25). Claim brawl.grab.thrown-part.
    c->thrown_part = 0;
    {
        DataAddr tb = misc && brawl_moveset_contains(&f.ms, misc + 0x48, 4) ? be_u32(data_ptr(&s_arena, misc + 0x48)) : 0;
        DataAddr tr = tb && brawl_moveset_contains(&f.ms, tb, 4) ? be_u32(data_ptr(&s_arena, tb)) : 0;
        if (tr && brawl_moveset_contains(&f.ms, tr + 4, 4)) c->thrown_part = (s8)be_s32(data_ptr(&s_arena, tr + 4));
    }
    // ECB data (misc + 0x40 -> {list, count} -> pointers; soGroundShapeImpl's data record: type, bone ids, min height/width, the side
    // point's offset; claim brawl.ecb.rhombus)
    c->ecb_min_h = c->ecb_min_w = 1.0F;
    c->ecb_side = 0.0F;
    s32 ecb_ids[BRAWL_ECB_BONES], necb = 0;
    DataAddr lo = misc && brawl_moveset_contains(&f.ms, misc + 0x40, 4) ? be_u32(data_ptr(&s_arena, misc + 0x40)) : 0;
    if (lo && brawl_moveset_contains(&f.ms, lo, 8) && be_u32(data_ptr(&s_arena, lo + 4)) > 0) {
        DataAddr lst = be_u32(data_ptr(&s_arena, lo));
        DataAddr rec = brawl_moveset_contains(&f.ms, lst, 4) ? be_u32(data_ptr(&s_arena, lst)) : 0;
        if (rec && brawl_moveset_contains(&f.ms, rec, 0x18) && be_u32(data_ptr(&s_arena, rec)) == 0) {
            DataAddr bo = be_u32(data_ptr(&s_arena, rec + 4));
            u32 bn = be_u32(data_ptr(&s_arena, rec + 8));
            c->ecb_min_h = be_f32(data_ptr(&s_arena, rec + 0x0C));
            c->ecb_min_w = be_f32(data_ptr(&s_arena, rec + 0x10));
            c->ecb_side = be_f32(data_ptr(&s_arena, rec + 0x14));
            for (u32 i = 0; i < bn && i < BRAWL_ECB_BONES && brawl_moveset_contains(&f.ms, bo + 4 * i, 4); i++)
            {
                s32 id = be_s32(data_ptr(&s_arena, bo + 4 * i));
                ecb_ids[necb++] = id >= 400 && (c->base.kind == 0x15 || c->base.kind == 0x31 || c->base.kind == 0x05) ? id - 400 : id;   // (Wario's list names nodes 400+k, as his scripts and hurtboxes do)
            }
        }
    }
    sm_param_init();   // (SM_PARAM_CENSUS: the parameter recorder, sm_param.h)
    brawl_tune_register();   // (lab-mode commits and packs: brawl_tune.c; idempotent)
    if (!ff->mod && c->module_kind >= 0 && c->module_kind < SM_ARRAY_COUNT(kCharConst))
        for (int i = 0; i < 14; i++) c->icc[i] = kCharConst[c->module_kind][i];

    // Skeleton (costume 00) and motions
    BrawlSkeleton sk;
    char skpath[256];
    bool have_sk = brawl_fighter_skeleton(fs, ff, &sk, skpath, sizeof skpath);
    if (have_sk && sk.nbones > SM_MAX_BONES) {
        // The pose buffers hold SM_MAX_BONES bones (R.O.B.'s model has 163): refused, not truncated.
        snprintf(err, errlen, "%s has %u bones, more than the %d a pose holds", ff->name, sk.nbones, SM_MAX_BONES);
        brawl_skeleton_free(&sk);
        brawl_fighter_free(&f);
        free(c);
        return -1;
    }
    c->transn = c->topn = c->neck = -1;
    // (Kirby's and Wario's nodes are 400 + index: Kirby's ECB bones are 4xx; claim brawl.kirby.ecb)
    for (int i = 0; i < BRAWL_ECB_BONES; i++) c->ecb_bone[i] = (s16)(i < necb ? (ecb_ids[i] >= 400 && c->base.kind == 0x05 ? ecb_ids[i] - 400 : ecb_ids[i]) : -1);
    if (have_sk) {
        c->skel = brawl_skeleton_core(&sk);
        c->transn = (s16)sk.trans_n;
        c->topn = (s16)sk.top_n;
        // the leg IK chains (phIkController's; getIKEndNodeName: LFootJ/LToeN, RFootJ/RToeN)
        static const char *const kLeg[2][4] = { { "LLegJ", "LKneeJ", "LFootJ", "LToeN" },
                                                { "RLegJ", "RKneeJ", "RFootJ", "RToeN" } };
        for (int k = 0; k < 2; k++)
            for (int i = 0; i < 4; i++) c->leg[k][i] = (s16)brawl_skeleton_find(&sk, kLeg[k][i]);
        c->joint_name = calloc(sk.nbones + 1, sizeof *c->joint_name);
        for (u32 i = 0; i < sk.nbones; i++) memcpy(c->joint_name[i], sk.bone[i].name, sizeof c->joint_name[i]);
        c->neck = brawl_skel_find_neck(&c->skel, c->transn, c->joint_name);   // (the wide rule's neck)
        // A thrown fighter plays the thrower's animation with its HipN translation scaled by
        // XRotN's rest height x model scale / 10.688 (the probe: Fox 0.747381, Marth 1.0517156, set
        // before the match by setShareAdjustNode; the 10.688 reference wasn't found: claim
        // brawl.grab.thrown-share-scale)
        s32 xr = brawl_skeleton_find(&sk, "XRotN");
        c->share_k = xr >= 0 ? sk.bone[xr].trans.y * be_f32(at + 0xB4) / 10.688F : 1.0F;
    } else {
        memset(c->leg, 0xFF, sizeof c->leg);
    }
    BrawlMotionFile mf;
    bool have_mf = brawl_motion_open(fs, ff, &mf);
    c->nsubs = f.nsubactions;
    c->subs = calloc(c->nsubs + 1, sizeof *c->subs);
    for (u32 i = 0; i < f.nsubactions; i++) {
        BrawlSub *sub = &c->subs[i];
        DataAddr fl = brawl_subaction_flags(&s_arena, &f, i);
        if (fl) {
            sub->blend = data_ptr(&s_arena, fl)[0];
            sub->flags = data_ptr(&s_arena, fl)[1];
        }
        const char *anim = brawl_subaction_anim(&s_arena, &f, i);
        u32 sz;
        const u8 *chr = have_mf && anim[0] ? brawl_motion_chr0(&mf, anim, &sz) : NULL;
        if (chr) {
            const Clip *cl = brawl_clip_load(&mf.bres, chr, sz, have_sk ? &sk : NULL, NULL);
            if ((sub->flags & 0x10) && have_sk) brawl_clip_rest_translation(cl, &sk);   // (the bones keep their own lengths: claim brawl.anim.fixed-bone-trans)
            sub->clip = match_assets_add_clip(a, cl);
        }
        static char names[4096][40];
        static u32 nnames;
        char *nm = names[nnames++ % SM_ARRAY_COUNT(names)];
        snprintf(nm, sizeof names[0], "%s sub 0x%03X %s", ff->name, i, anim);
        sub->main = match_assets_add_script(a, translate(&f.ms, brawl_subaction_script(&s_arena, &f, i, 0), nm));
        DataAddr ot = brawl_subaction_script(&s_arena, &f, i, 3);
        if (ot) {
            static char onm[4096][48];
            static u32 nonm;
            char *on = onm[nonm++ % SM_ARRAY_COUNT(onm)];
            snprintf(on, sizeof onm[0], "%s sub 0x%03X %s other", ff->name, i, anim);
            sub->other = match_assets_add_script(a, translate(&f.ms, ot, on));
        }
        // the sfx thread: cosmetic only, stepped by brawl_sound.c
        DataAddr sx = brawl_subaction_script(&s_arena, &f, i, 2);
        if (sx) {
            static char snm[4096][48];
            static u32 nsnm;
            char *sn = snm[nsnm++ % SM_ARRAY_COUNT(snm)];
            snprintf(sn, sizeof snm[0], "%s sub 0x%03X %s sfx", ff->name, i, anim);
            sub->sfx = match_assets_add_script(a, translate(&f.ms, sx, sn));
        }
        // the gfx thread: the graphic-effect events, cosmetic only (brawl_sound.c runs it; brawl_vfx.c draws them)
        DataAddr gfx_addr = brawl_subaction_script(&s_arena, &f, i, 1);
        if (gfx_addr) {
            static char fnm[4096][48];
            static u32 nfnm;
            char *fn = fnm[nfnm++ % SM_ARRAY_COUNT(fnm)];
            snprintf(fn, sizeof fnm[0], "%s sub 0x%03X %s gfxfx", ff->name, i, anim);
            sub->gfx = match_assets_add_script(a, translate(&f.ms, gfx_addr, fn));
        }
    }
    if (ff->kind == 0x05) kirby_copy_clips(a, c, &f, fs, have_sk ? &sk : NULL);
    if (have_mf) brawl_motion_close(&mf);
    if (have_sk) brawl_skeleton_free(&sk);

    // Actions: common (with the fighter's overrides) then its own (0x112 on)
    c->nactions = s_cur->nactions + f.nactions;
    c->actions = calloc(c->nactions + 1, sizeof *c->actions);
    for (u32 i = 0; i < s_cur->nactions; i++) c->actions[i] = s_cur->actions[i];
    DataAddr ovr = f.hdr[BRAWL_FTDATA_ENTRY_ACTION_OVERRIDES / 4];
    for (u32 k = 0; ovr && k < 64 && brawl_moveset_contains(&f.ms, ovr + 8 * k, 8); k++) {
        const u8 *p = data_ptr(&s_arena, ovr + 8 * k);
        s32 act = be_s32(p);
        if (act < 0) break;
        u32 off = be_u32(p + 4);
        DataAddr sc = brawl_moveset_contains(&f.ms, off, 8) ? off : 0;
        if (act < (s32)c->nactions && sc) {
            static char onames[64][32];
            snprintf(onames[k], sizeof onames[k], "%s action 0x%03X", ff->name, act);
            const Script *ov = translate(&f.ms, sc, onames[k]);
            // Yoshi's Attack_Air override (0x33) is the common script without its choice of the aerial's subaction (the game plays the
            // aerial's animation all the same: probe yoshi_nair): the common script stays for it (claim brawl.yoshi.attack-air-override)
            if (ov && act == 0x33 && !script_changes_subaction(ov)) {
                brawl_script_free(ov);
                ov = NULL;
            }
            if (ov) c->actions[act] = match_assets_add_script(a, ov);
        }
    }
    for (u32 i = 0; i < f.nactions; i++) {
        static char anames[256][32];
        snprintf(anames[i % 256], sizeof anames[0], "%s action 0x%03X", ff->name, s_cur->nactions + i);
        c->actions[s_cur->nactions + i] =
            match_assets_add_script(a, translate(&f.ms, brawl_action_script(&s_arena, &f, i, false), anames[i % 256]));
    }

    // Exit scripts: common (with the fighter's overrides) then its own
    c->exit_actions = calloc(c->nactions + 1, sizeof *c->exit_actions);
    for (u32 i = 0; i < s_cur->nactions; i++) c->exit_actions[i] = s_cur->exits[i];
    DataAddr xovr = f.hdr[BRAWL_FTDATA_EXIT_ACTION_OVERRIDES / 4];
    for (u32 k = 0; xovr && k < 64 && brawl_moveset_contains(&f.ms, xovr + 8 * k, 8); k++) {
        const u8 *p = data_ptr(&s_arena, xovr + 8 * k);
        s32 act = be_s32(p);
        if (act < 0) break;
        u32 off = be_u32(p + 4);
        DataAddr sc = brawl_moveset_contains(&f.ms, off, 8) ? off : 0;
        if (act < (s32)c->nactions && sc) {
            static char xnames[64][40];
            snprintf(xnames[k], sizeof xnames[k], "%s exit 0x%03X", ff->name, act);
            const Script *ov = translate(&f.ms, sc, xnames[k]);
            if (ov) c->exit_actions[act] = match_assets_add_script(a, ov);
        }
    }
    for (u32 i = 0; i < f.nactions; i++) {
        static char xanames[256][40];
        DataAddr sc = brawl_action_script(&s_arena, &f, i, true);
        if (!sc) continue;
        snprintf(xanames[i % 256], sizeof xanames[0], "%s exit 0x%03X", ff->name, s_cur->nactions + i);
        c->exit_actions[s_cur->nactions + i] = match_assets_add_script(a, translate(&f.ms, sc, xanames[i % 256]));
    }

    if (ff->kind == 0x05) kirby_copy_scripts(a, c, fs);

    // Status data: common actions (data word 5), then the fighter's own (word 6), 16 bytes each
    c->status_data = calloc(c->nactions + 1, sizeof *c->status_data);
    for (u32 i = 0; i < c->nactions; i++) {
        bool own = i >= s_cur->nactions;
        DataAddr tab = f.hdr[(own ? BRAWL_FTDATA_ACTION_FLAGS : BRAWL_FTDATA_COMMON_ACTION_FLAGS) / 4];
        DataAddr at = tab + 16u * (own ? i - s_cur->nactions : i);
        if (!tab || !brawl_moveset_contains(&f.ms, at, 16)) continue;
        for (int k = 0; k < 4; k++) c->status_data[i][k] = be_u32(data_ptr(&s_arena, at + 4u * (u32)k));
    }

    // ftStatusData (header word 7): 8 bytes per status, common and own alike
    c->ft_status = calloc(c->nactions + 1, sizeof *c->ft_status);
    for (u32 i = 0; i < c->nactions; i++) {
        DataAddr tab = f.hdr[BRAWL_FTDATA_UNKNOWN0 / 4], at = tab + 8u * i;
        if (!tab || !brawl_moveset_contains(&f.ms, at, 8)) continue;
        for (int k = 0; k < 2; k++) c->ft_status[i][k] = be_u32(data_ptr(&s_arena, at + 4u * (u32)k));
    }

    // Interrupt groups
    for (u32 g = 0; g < s_cur->ngroups; g++) collect_terms(a, c, s_cur->groups[g]);
    // Peach's own group script (data header word 22 +8: her float's entry terms in group 18 and the item throw's in groups 4 and 12)
    if (ff->kind == 0x0C) {
        DataAddr un = f.hdr[BRAWL_FTDATA_UNKNOWN1 / 4];
        DataAddr gs = un && brawl_moveset_contains(&f.ms, un + 8, 4) ? be_u32(data_ptr(&s_arena, un + 8)) : 0;
        if (gs && brawl_moveset_contains(&f.ms, gs, 8)) collect_terms(a, c, match_assets_add_script(a, translate(&f.ms, gs, "peach groups")));
    }
    // stable sort by group (insertion order kept within a group)
    for (u32 i = 1; i < c->nterms; i++)
        for (u32 j = i; j > 0 && cmp_term(&c->terms[j - 1], &c->terms[j]) > 0; j--) {
            BrawlTerm t = c->terms[j];
            c->terms[j] = c->terms[j - 1];
            c->terms[j - 1] = t;
        }
    for (u32 g = 0, k = 0; g <= BRAWL_NGROUPS; g++) {
        while (k < c->nterms && c->terms[k].group < g) k++;
        c->group_first[g] = (u16)k;
    }
    // Articles, the fighter's own constants and its reflector (brawl_article.c)
    brawl_articles_load(c, &f, &s_arena, art_translate, a);
    brawl_articles_load_models(c, a, &s_arena, fs, ff);
    if (ff->kind == 0x05) kirby_copy_articles(a, c, &f, fs);
    if (ff->kind == 0x05) kirby_pikmin_articles(a, c, &f, fs);
    if (ff->kind == 0x10) nana_ai_load(c, fs, ff);
    brawl_fighter_free(&f);
    return match_assets_add_char(a, &c->base);
}

static const BrawlFs *s_fs_borrowed;   // a tool's own filesystem (brawltool), when no match has opened one
const BrawlFs *brawl_fs(void) { return s_disc ? &s_fs : s_fs_borrowed; }
void brawl_fs_borrow(const BrawlFs *fs) { s_fs_borrowed = fs; }

// --- MatchAssets serialization of a character (GameModule.char_save) -----------------
// Everything brawl_match_add_char builds, in field order; handles are checked against the assets on
// load.

static void put_v3(SmWriter *wr, Vec3 v)
{
    sm_put_f32(wr, v.x);
    sm_put_f32(wr, v.y);
    sm_put_f32(wr, v.z);
}

void brawl_char_save(const MatchAssets *a, const CharData *cd, SmWriter *wr)
{
    (void)a;
    const BrawlChar *c = (const BrawlChar *)cd;
    sm_put_u32(wr, (u32)c->base.kind);
    sm_put_u32(wr, c->attr);
    for (int i = 0; i < 128; i++) sm_put_f32(wr, c->icf[i]);
    for (int i = 0; i < 32; i++) sm_put_u32(wr, (u32)c->ici[i]);
    for (int i = 0; i < 16; i++) sm_put_u32(wr, (u32)c->icc[i]);
    sm_put_f32(wr, c->model_scale);
    sm_put_u32(wr, c->nsubs);
    for (u32 i = 0; i < c->nsubs; i++) {
        const BrawlSub *s = &c->subs[i];
        sm_put_u32(wr, s->clip);
        sm_put_u32(wr, s->main);
        sm_put_u32(wr, s->other);
        sm_put_u8(wr, s->flags);
        sm_put_u8(wr, s->blend);
        sm_put_u32(wr, s->sfx);
        sm_put_u32(wr, s->gfx);
    }
    sm_put_u32(wr, c->nactions);
    for (u32 i = 0; i < c->nactions; i++) {
        sm_put_u32(wr, c->actions[i]);
        sm_put_u32(wr, c->exit_actions[i]);
        for (int k = 0; k < 4; k++) sm_put_u32(wr, c->status_data[i][k]);
        for (int k = 0; k < 2; k++) sm_put_u32(wr, c->ft_status[i][k]);
    }
    sm_put_u32(wr, c->nterms);
    for (u32 i = 0; i < c->nterms; i++) {
        sm_put_u32(wr, c->terms[i].script);
        sm_put_u32(wr, c->terms[i].pc);
        sm_put_u16(wr, c->terms[i].status_id);
        sm_put_u8(wr, c->terms[i].group);
    }
    for (int g = 0; g <= BRAWL_NGROUPS; g++) sm_put_u16(wr, c->group_first[g]);
    const Skeleton *sk = &c->skel;
    sm_put_u16(wr, sk->njoints);
    for (u16 j = 0; j < sk->njoints; j++) {
        sm_put_u16(wr, (u16)sk->parent[j]);
        put_v3(wr, sk->rest_translate[j]);
        put_v3(wr, sk->rest_rotate[j]);
        put_v3(wr, sk->rest_scale[j]);
        sm_put_str(wr, c->joint_name ? c->joint_name[j] : "");
    }
    sm_put_u16(wr, (u16)c->transn);
    sm_put_u16(wr, (u16)c->topn);
    for (int i = 0; i < BRAWL_ECB_BONES; i++) sm_put_u16(wr, (u16)c->ecb_bone[i]);
    for (int i = 0; i < 16; i++) sm_put_u32(wr, (u32)c->wait_table[i]);
    for (int i = 0; i < 16; i++) sm_put_u32(wr, (u32)c->squat_wait_table[i]);
    sm_put_u32(wr, (u32)c->lasso_time);
    sm_put_u32(wr, c->ncliff);
    for (int i = 0; i < 2; i++)
        for (int k = 0; k < 4; k++) sm_put_f32(wr, c->cliff_box[i][k]);
    for (int k = 0; k < 4; k++) sm_put_f32(wr, c->tread_act[k]);
    sm_put_u16(wr, c->tread_act_flags);
    sm_put_u8(wr, c->tread_act_shape);
    sm_put_u8(wr, c->tread_pas_shape);
    for (int k = 0; k < 2; k++) sm_put_f32(wr, c->tread_pas[k]);
    sm_put_f32(wr, c->ecb_min_h);
    sm_put_f32(wr, c->ecb_min_w);
    sm_put_f32(wr, c->ecb_side);
    sm_put_u32(wr, c->nhurt);
    for (u32 i = 0; i < c->nhurt; i++) {
        const BrawlHurtDef *h = &c->hurt[i];
        sm_put_u16(wr, (u16)h->bone);
        sm_put_u8(wr, h->part);
        sm_put_u8(wr, h->height);
        put_v3(wr, h->a);
        put_v3(wr, h->b);
        sm_put_f32(wr, h->radius);
    }
    sm_put_f32(wr, c->weight);
    sm_put_u32(wr, (u32)c->throw_flags);
    sm_put_u16(wr, (u16)c->xrotn);
    sm_put_u16(wr, (u16)c->hipn);
    for (int k = 0; k < 2; k++)
        for (int i = 0; i < 4; i++) sm_put_u16(wr, (u16)c->leg[k][i]);
    sm_put_f32(wr, c->ik_cos_max);
    sm_put_f32(wr, c->ik_cos_min);
    sm_put_f32(wr, c->ik_height);
    sm_put_f32(wr, c->ik_toe_height);
    sm_put_f32(wr, c->ik_toe_limit);
    sm_put_f32(wr, c->capture_h);
    sm_put_f32(wr, c->share_k);
    for (int i = 0; i < 10; i++) sm_put_u16(wr, (u16)c->bone_ref[i]);
    for (u32 i = 0; i < SM_ARRAY_COUNT(c->spf); i++) sm_put_f32(wr, c->spf[i]);
    for (u32 i = 0; i < SM_ARRAY_COUNT(c->spi); i++) sm_put_u32(wr, (u32)c->spi[i]);
    for (u32 i = 0; i < SM_ARRAY_COUNT(c->ublk); i++) sm_put_u32(wr, c->ublk[i]);
    for (u32 i = 0; i < SM_ARRAY_COUNT(c->glide); i++) sm_put_f32(wr, c->glide[i]);
    for (u32 i = 0; i < 2; i++) sm_put_f32(wr, c->crawl[i]);
    for (u32 i = 0; i < 4; i++) sm_put_f32(wr, c->mj_f[i]);
    for (u32 i = 0; i < SM_ARRAY_COUNT(c->mj_hop); i++) sm_put_f32(wr, c->mj_hop[i]);
    for (u32 i = 0; i < SM_ARRAY_COUNT(c->mj_turn); i++) sm_put_f32(wr, c->mj_turn[i]);
    sm_put_u32(wr, c->mj_nturn);
    sm_put_u32(wr, c->ai_pack), sm_put_u32(wr, c->ai_aipd), sm_put_u32(wr, c->ai_cpack), sm_put_u32(wr, c->ai_refer), sm_put_u32(wr, c->ai_sys);
    sm_put_u32(wr, c->ai_pack_n), sm_put_u32(wr, c->ai_aipd_n), sm_put_u32(wr, c->ai_cpack_n), sm_put_u32(wr, c->ai_refer_n), sm_put_u32(wr, c->ai_sys_n);
    sm_put_u32(wr, c->narticles);
    for (u32 k = 0; k < c->narticles; k++) {
        const BrawlArticleDef *d = &c->art[k];
        sm_put_u32(wr, (u32)d->wn_kind);
        sm_put_u16(wr, (u16)d->bone);
        sm_put_u8(wr, d->nactions);
        sm_put_u8(wr, d->nsubs);
        for (int i = 0; i < BRAWL_ART_ACTIONS; i++) {
            sm_put_u32(wr, d->action[i]);
            for (int q = 0; q < 4; q++) sm_put_u32(wr, d->status_data[i][q]);
        }
        for (int i = 0; i < BRAWL_ART_SUBS; i++) {
            sm_put_u32(wr, d->sub_main[i]);
            sm_put_u8(wr, d->sub_flags[i]);
        }
        sm_put_u8(wr, d->npf);
        sm_put_u8(wr, d->npi);
        for (u32 i = 0; i < SM_ARRAY_COUNT(d->pf); i++) sm_put_f32(wr, d->pf[i]);
        for (u32 i = 0; i < SM_ARRAY_COUNT(d->pi); i++) sm_put_u32(wr, (u32)d->pi[i]);
        for (int i = 0; i < BRAWL_ART_SUBS; i++) sm_put_u32(wr, d->sub_sfx[i]);
        for (int i = 0; i < BRAWL_ART_SUBS; i++) sm_put_u32(wr, d->sub_gfx[i]);
        sm_put_u16(wr, (u16)d->id);
        sm_put_u16(wr, d->nbones);
        sm_put_u32(wr, d->skel);
        for (int i = 0; i < BRAWL_ART_SUBS; i++) sm_put_u32(wr, d->clip[i]);
        for (int i = 0; i < 8; i++) sm_put_u32(wr, d->pskel[i]);
        for (int i = 0; i < 8; i++) sm_put_u8(wr, d->pnb[i]);
        for (int i = 0; i < 27; i++) sm_put_u32(wr, d->rec[i]);
    }
    const BrawlReflectorDef *r = &c->reflector;
    sm_put_u8(wr, r->on);
    sm_put_u16(wr, (u16)r->bone);
    put_v3(wr, r->offset);
    sm_put_f32(wr, r->radius);
    sm_put_f32(wr, r->max_damage);
    sm_put_f32(wr, r->attack_mul);
    sm_put_f32(wr, r->speed_mul);
    sm_put_f32(wr, r->life_mul);
    for (int i = 0; i < 2; i++) sm_put_u16(wr, (u16)r->status[i]);
    sm_put_u16(wr, (u16)r->hit_status);
}

void brawl_char_free(CharData *cd)
{
    BrawlChar *c = (BrawlChar *)cd;
    free(c->subs);
    free(c->actions);
    free(c->exit_actions);
    free(c->status_data);
    free(c->ft_status);
    free(c->joint_name);
    free((void *)c->skel.parent);
    free((void *)c->skel.rest_translate);
    free((void *)c->skel.rest_rotate);
    free((void *)c->skel.rest_scale);
    free(c);
}
