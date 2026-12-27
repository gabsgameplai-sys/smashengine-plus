// melee_assets_fx.c — the catalogue's effects (melee_assets.h, research/assets.md "Effects"): every effect bank's model
// effects (EF_EffectDesc with a model) and particle generators (the bank's HSD_PSCmdList table), and each stage's own
// generators (map_ptcl), grouped by what spawns them in the game:
//   - the game's code, by number: efSync_Spawn / efAsync_Spawn of an effect id (data/assets/melee/effects.roles "effect",
//     generated from the decomp), the generator calls (grLib_801C96F8 ..., hsd_8039EFAC ...: "ptcl"), and the few tables
//     the code reads ids from (effects_extra.roles: the hit sparks by element, the shield, the KO blast);
//   - the dispatch an effect id runs (efAsync_Dispatch / efSync_Spawn rows: "model" and "gen", from gen/melee_efx_table.h);
//   - the fighters' move scripts (each Pl*.dat action's GFX command, ftAction_80071028 -> ftCo_8009F834: read here from the
//     disc, the action named by its own symbol "Ply<Name>5K_Share_ACTION_<Action>_figatree");
//   - the model effects' particle joints (JOBJ_PTCL lists and the joint animation's particle track 0x28) and the stage
//     pieces' animations' particle tracks (data facts of the disc).
// Each asset is grouped "Effects/<owner>/<what>": the owner (System for the shared fighter code, a fighter, an item, a
// stage) and what spawns it there (hit sparks, shield, a move...), from the spawning code's own names. Where nothing
// spawns it that we can find, it is "not yet understood" under its bank's owner (inferred from the bank alone).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "gen/melee_data.h"
#include "melee_assets_int.h"
#include "melee_fighters.h"
#include "melee_game.h"
#include "melee_script.h"
#include "sm_script.h"

// efAsync_DatEntries (the bank files) and whose each bank is (ftData_UnkBytePerCharacter, ftKb_Init_803CB46C), as melee_vfx.c
static const struct { s8 bank; const char *file, *owner; } kBanks[] = {
    { 0, "EfCoData.dat", "System" },           { 1, "EfMrData.dat", "Mario, Dr. Mario" },  { 2, "EfSsData.dat", "Samus" },
    { 3, "EfFxData.dat", "Fox, Falco" },      { 4, "EfCaData.dat", "Captain Falcon" },     { 5, "EfKbData.dat", "Kirby" },
    { 6, "EfLkData.dat", "Link, Young Link" }, { 7, "EfPkData.dat", "Pikachu, Pichu" },   { 8, "EfDkData.dat", "Donkey Kong" },
    { 9, "EfYsData.dat", "Yoshi" },           { 10, "EfNsData.dat", "Ness" },              { 11, "EfPrData.dat", "Jigglypuff" },
    { 12, "EfKpData.dat", "Bowser" },         { 13, "EfMtData.dat", "Mewtwo" },            { 14, "EfIcData.dat", "Ice Climbers" },
    { 15, "EfPeData.dat", "Peach" },          { 16, "EfMsData.dat", "Marth" },             { 17, "EfZdData.dat", "Zelda, Sheik" },
    { 18, "EfLgData.dat", "Luigi" },          { 19, "EfGnData.dat", "Ganondorf" },         { 49, "EfFeData.dat", "Roy" },
    { 20, "EfKbMs.dat", "Kirby/Marth's copy" }, { 21, "EfKbZd.dat", "Kirby/Zelda's copy" }, { 32, "EfKbMr.dat", "Kirby/Mario's copy" },
    { 33, "EfKbFx.dat", "Kirby/Fox's copy" }, { 34, "EfKbSs.dat", "Kirby/Samus's copy" }, { 36, "EfKbPk.dat", "Kirby/Pikachu's copy" },
    { 37, "EfKbLg.dat", "Kirby/Luigi's copy" }, { 38, "EfKbCa.dat", "Kirby/Captain Falcon's copy" }, { 39, "EfKbDk.dat", "Kirby/Donkey Kong's copy" },
    { 41, "EfKbKp.dat", "Kirby/Bowser's copy" }, { 46, "EfKbIc.dat", "Kirby/Ice Climbers' copy" }, { 47, "EfKbGn.dat", "Kirby/Ganondorf's copy" },
    { 48, "EfKbFe.dat", "Kirby/Roy's copy" },
};

// The fighters: the decomp's ft/kinds directory, the file stem (kMeleeFighters), the display name.
static const struct { const char *dir, *stem, *name; } kFt[] = {
    { "ftMario", "PlMr", "Mario" },          { "ftFox", "PlFx", "Fox" },             { "ftCaptain", "PlCa", "Captain Falcon" },
    { "ftDonkey", "PlDk", "Donkey Kong" },   { "ftKirby", "PlKb", "Kirby" },         { "ftKoopa", "PlKp", "Bowser" },
    { "ftLink", "PlLk", "Link" },            { "ftSeak", "PlSk", "Sheik" },          { "ftNess", "PlNs", "Ness" },
    { "ftPeach", "PlPe", "Peach" },          { "ftPopo", "PlPp", "Ice Climbers" },   { "ftNana", "PlNn", "Ice Climbers" },
    { "ftPikachu", "PlPk", "Pikachu" },      { "ftSamus", "PlSs", "Samus" },         { "ftYoshi", "PlYs", "Yoshi" },
    { "ftPurin", "PlPr", "Jigglypuff" },     { "ftMewtwo", "PlMt", "Mewtwo" },       { "ftLuigi", "PlLg", "Luigi" },
    { "ftMars", "PlMs", "Marth" },           { "ftZelda", "PlZd", "Zelda" },         { "ftCLink", "PlCl", "Young Link" },
    { "ftDrMario", "PlDr", "Dr. Mario" },    { "ftFalco", "PlFc", "Falco" },         { "ftPichu", "PlPc", "Pichu" },
    { "ftGameWatch", "PlGw", "Mr. Game & Watch" }, { "ftGanon", "PlGn", "Ganondorf" }, { "ftEmblem", "PlFe", "Roy" },
    { "ftGigaKoopa", "PlGk", "Giga Bowser" }, { "ftZakoBoy", "PlBo", "Wireframes" },  { "ftZakoGirl", "PlGl", "Wireframes" },
    { "ftSandbag", "PlSb", "Sandbag" },      { "ftMasterHand", "PlMh", "Master Hand" }, { "ftCrazyHand", "PlCh", "Crazy Hand" },
};

// The items that are a fighter's own articles (it/kinds/it<prefix>*.c): their effects belong to the fighter.
static const struct { const char *prefix, *name; } kArticle[] = {
    { "itfox", "Fox" },        { "itfalco", "Falco" },     { "itlink", "Link" },        { "itclink", "Young Link" },
    { "itsamus", "Samus" },    { "itmario", "Mario" },     { "itdrmario", "Dr. Mario" }, { "itluigi", "Luigi" },
    { "itness", "Ness" },      { "itpeach", "Peach" },     { "itpikachu", "Pikachu" },  { "itkoopa", "Bowser" },
    { "itzelda", "Zelda" },    { "itseak", "Sheik" },      { "itmewtwo", "Mewtwo" },    { "itgamewatch", "Mr. Game & Watch" },
    { "itkirby", "Kirby" },    { "ityoshi", "Yoshi" },     { "itclimbers", "Ice Climbers" }, { "itgreatfox", "Fox" },
    { "itarwing", "Fox" },     { "itmasterhand", "Master Hand" }, { "itcrazyhand", "Crazy Hand" },
};

// --- the spawns ----------------------------------------------------------------------------------------------------------

enum { SP_CODE, SP_TABLE, SP_SCRIPT, SP_MODEL, SP_STAGE_ANIM };
typedef struct Spawn {
    u8 src;
    char owner[64];   // "System", "Fighters/Fox", "Items/Bob-omb", "Stages/Fountain of Dreams"
    char what[56];    // "hit sparks", "neutral special (Blaster)", ...
    char label[64];   // the function or action that spawns it
    char ref[160];
    u16 count;        // the same spawn from several fighters (a common action's script)
} Spawn;
typedef struct SpawnList { Spawn *s; u32 n; } SpawnList;
typedef struct Keyed { u32 key; SpawnList l; } Keyed;
typedef struct KeyedSet { Keyed *e; u32 n; } KeyedSet;

static SpawnList *keyed(KeyedSet *k, u32 key, bool make)
{
    for (u32 i = 0; i < k->n; i++)
        if (k->e[i].key == key) return &k->e[i].l;
    if (!make) return NULL;
    k->e = realloc(k->e, sizeof *k->e * (k->n + 1));
    memset(&k->e[k->n], 0, sizeof k->e[0]);
    k->e[k->n].key = key;
    return &k->e[k->n++].l;
}

static void keyed_free(KeyedSet *k)
{
    for (u32 i = 0; i < k->n; i++) free(k->e[i].l.s);
    free(k->e);
    memset(k, 0, sizeof *k);
}

// Add a spawn (one with the same owner, what and label counts again instead).
static void add(SpawnList *l, const Spawn *s)
{
    for (u32 i = 0; i < l->n; i++)
        if (!strcmp(l->s[i].owner, s->owner) && !strcmp(l->s[i].what, s->what) && !strcmp(l->s[i].label, s->label)) {
            l->s[i].count++;
            return;
        }
    l->s = realloc(l->s, sizeof *l->s * (l->n + 1));
    l->s[l->n] = *s;
    l->s[l->n].count = 1;
    l->n++;
}

static void add_all(SpawnList *dst, const SpawnList *src)
{
    for (u32 i = 0; src && i < src->n; i++) add(dst, &src->s[i]);
}

typedef struct Ctx {
    Build *b;
    KeyedSet eff;                                  // effect id -> its spawns
    struct { u32 key; char ids[160]; } *model, *gen;   // descriptor / generator id -> the effect ids whose dispatch plays it
    u32 nmodel, ngen;
    struct { u32 bank, id; char fns[1600]; } *ptcl;   // generators the code creates by number
    u32 nptcl;
    struct { char stem[8], slot[12], name[48]; } *special;
    u32 nspecial;
    struct { char stem[16], name[64], decomp[32]; } *stage;
    u32 nstage;
} Ctx;

static const char *special_name(const Ctx *c, const char *stem, const char *slot)
{
    for (u32 i = 0; i < c->nspecial; i++)
        if (!strcmp(c->special[i].stem, stem) && !strcmp(c->special[i].slot, slot)) return c->special[i].name;
    return NULL;
}

// "neutral special (Blaster)" for a fighter file stem and N / S / Hi / Lw.
static void special_what(const Ctx *c, const char *stem, const char *which, char *out, size_t n)
{
    static const struct { const char *w, *slot, *label; } k[] = {
        { "N", "neutral_b", "neutral special" }, { "S", "side_b", "side special" }, { "Hi", "up_b", "up special" }, { "Lw", "down_b", "down special" },
    };
    for (u32 i = 0; i < SM_ARRAY_COUNT(k); i++)
        if (!strcasecmp(which, k[i].w)) {
            const char *nm = stem ? special_name(c, stem, k[i].slot) : NULL;
            if (nm) snprintf(out, n, "%s (%s)", k[i].label, nm);
            else snprintf(out, n, "%s", k[i].label);
            return;
        }
    snprintf(out, n, "specials");
}

static bool has(const char *s, const char *needle) { return strcasestr(s, needle) != NULL; }

// What a piece of the shared fighter code (or a common action) does, from its name.
static const char *system_what(const char *name)
{
    static const struct { const char *k, *what; } m[] = {
        { "Guard", "shield" },          { "Shield", "shield" },          { "Escape", "dodges" },
        { "Dead", "KO and blast zone" }, { "ft_0D31", "KO and blast zone" }, { "Rebirth", "entrance and revival" }, { "Entry", "entrance and revival" },
        { "Catch", "grabs and throws" }, { "Throw", "grabs and throws" }, { "Capture", "grabs and throws" },
        { "DamageIce", "freezing" },     { "Bury", "buried" },            { "Cliff", "ledge" },
        { "Item", "using items" },       { "Swing", "using items" },      { "Scope", "using items" },
        { "Lipstick", "using items" },   { "StarRod", "using items" },    { "WarpStar", "using items" },
        { "Landing", "landing and dust" }, { "DownBound", "landing and dust" }, { "Down", "landing and dust" },
        { "Dash", "landing and dust" },  { "Run", "landing and dust" },   { "Turn", "landing and dust" },
        { "Jump", "landing and dust" },  { "Squat", "landing and dust" }, { "Pass", "landing and dust" },
        { "Walk", "landing and dust" },  { "Kneebend", "landing and dust" }, { "Slip", "landing and dust" },
        { "Damage", "hits and damage" }, { "coll", "hits and damage" },   { "Fly", "hits and damage" },
        { "Attack", "attacks (shared code)" }, { "Appeal", "taunts" },   { "Win", "results screen" },
    };
    for (u32 i = 0; i < SM_ARRAY_COUNT(m); i++)
        if (has(name, m[i].k)) return m[i].what;
    return NULL;
}

// A fighter action's name ("AttackS4S") as the move it is.
static void action_what(const Ctx *c, const char *stem, const char *act, char *out, size_t n, bool *own)
{
    static const struct { const char *p, *what; } m[] = {
        { "Attack11", "jab" }, { "Attack12", "jab" }, { "Attack13", "jab" }, { "Attack100", "jab" }, { "AttackDash", "dash attack" },
        { "AttackS3", "forward tilt" }, { "AttackHi3", "up tilt" }, { "AttackLw3", "down tilt" }, { "AttackS4", "forward smash" },
        { "AttackHi4", "up smash" }, { "AttackLw4", "down smash" }, { "AttackAirN", "neutral air" }, { "AttackAirF", "forward air" },
        { "AttackAirB", "back air" }, { "AttackAirHi", "up air" }, { "AttackAirLw", "down air" }, { "Throw", "throws" },
        { "Appeal", "taunt" }, { "Win", "victory poses" }, { "Lose", "victory poses" },
    };
    *own = true;
    if (!strncmp(act, "Special", 7)) {
        const char *w = act + 7;
        if (!strncmp(w, "Air", 3)) w += 3;
        char which[3] = { 0 };
        if (!strncmp(w, "Hi", 2) || !strncmp(w, "Lw", 2)) memcpy(which, w, 2);
        else if (*w == 'N' || *w == 'S') which[0] = *w;
        special_what(c, stem, which, out, n);
        return;
    }
    for (u32 i = 0; i < SM_ARRAY_COUNT(m); i++)
        if (!strncmp(act, m[i].p, strlen(m[i].p))) {
            snprintf(out, n, "%s", m[i].what);
            return;
        }
    const char *w = system_what(act);
    if (w) {   // a common action (every fighter has it): the shared system's
        *own = false;
        snprintf(out, n, "%s", w);
        return;
    }
    snprintf(out, n, "other actions");
}

static const char *fighter_of_dir(const char *dir)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kFt); i++)
        if (!strcmp(kFt[i].dir, dir)) return kFt[i].name;
    return NULL;
}

static const char *stem_of_dir(const char *dir)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kFt); i++)
        if (!strcmp(kFt[i].dir, dir)) return kFt[i].stem;
    return NULL;
}

static const char *stage_of_decomp(const Ctx *c, const char *file)
{
    for (u32 i = 0; i < c->nstage; i++)
        if (!strcmp(c->stage[i].decomp, file)) return c->stage[i].name;
    return NULL;
}

// An item's display name from its source file stem ("itbombhei" -> items.roles It_Kind_BombHei's comment or name).
static void item_name(const Build *b, const char *stem, char *out, size_t n)
{
    const char *s = stem + 2;
    for (u32 i = 0; i < b->nkinds; i++) {
        const char *nm = b->kinds[i].name, *u = strrchr(nm, '_');
        if (u && !strcasecmp(u + 1, s)) {
            const char *cm = b->kinds[i].comment;
            if (cm[0] && strncmp(cm, "/<", 2)) snprintf(out, n, "%s", cm);
            else snprintf(out, n, "%s", u + 1);
            return;
        }
    }
    snprintf(out, n, "%s", s);
}

// A spawning function "melee/ft/kinds/ftFox/ftfoxspecialn.c:ftFox_SpecialN_Enter" as its owner and what it is.
static void classify_code(const Ctx *c, const char *fn, Spawn *o)
{
    memset(o, 0, sizeof *o);
    o->src = SP_CODE;
    snprintf(o->ref, sizeof o->ref, "melee src/%s", fn);
    const char *colon = strchr(fn, ':'), *func = colon ? colon + 1 : fn;
    snprintf(o->label, sizeof o->label, "%s", func);
    char path[160];
    snprintf(path, sizeof path, "%.*s", colon ? (int)(colon - fn) : (int)strlen(fn), fn);
    const char *file = strrchr(path, '/');
    file = file ? file + 1 : path;
    char stem[64];
    snprintf(stem, sizeof stem, "%s", file);
    char *dot = strrchr(stem, '.');
    if (dot) *dot = 0;
    if (!strncmp(path, "melee/ft/kinds/", 15)) {
        char dir[32];
        const char *sl = strchr(path + 15, '/');
        snprintf(dir, sizeof dir, "%.*s", sl ? (int)(sl - (path + 15)) : 0, path + 15);
        const char *ft = fighter_of_dir(dir);
        if (ft && strcmp(dir, "ftCommon")) {
            snprintf(o->owner, sizeof o->owner, "Fighters/%s", ft);
            const char *s = strcasestr(stem, "special");
            if (!strcmp(dir, "ftKirby") && s && s[7] && strcasecmp(s + 7, "n") && strcasecmp(s + 7, "s") && strcasecmp(s + 7, "hi") &&
                strcasecmp(s + 7, "lw")) {
                snprintf(o->what, sizeof o->what, "copy abilities (%s)", s + 7);   // ftkirbyspecialmewtwo.c
            } else if (s) {
                special_what(c, stem_of_dir(dir), s + 7, o->what, sizeof o->what);
            } else if (has(func, "Special")) {
                const char *w = strstr(func, "Special") + 7;
                if (!strncmp(w, "Air", 3)) w += 3;
                char which[3] = { 0 };
                if (!strncmp(w, "Hi", 2) || !strncmp(w, "Lw", 2)) memcpy(which, w, 2);
                else if (*w == 'N' || *w == 'S') which[0] = *w;
                special_what(c, stem_of_dir(dir), which, o->what, sizeof o->what);
            } else if (has(stem, "appeal") || has(func, "Appeal")) snprintf(o->what, sizeof o->what, "taunt");
            else if (has(stem, "attack") || has(func, "Attack")) snprintf(o->what, sizeof o->what, "attacks");
            else snprintf(o->what, sizeof o->what, "other moves");
            return;
        }
        snprintf(o->owner, sizeof o->owner, "System");
        const char *w = system_what(func);
        if (!w) w = system_what(stem);
        snprintf(o->what, sizeof o->what, "%s", w ? w : "other shared fighter code");
        return;
    }
    if (!strncmp(path, "melee/ft/", 9)) {
        snprintf(o->owner, sizeof o->owner, "System");
        const char *w = !strcmp(stem, "ftcoll") ? "hits and damage" : system_what(func);
        if (!w) w = system_what(stem);
        if (w && !strcmp(w, "using items")) snprintf(o->owner, sizeof o->owner, "Items/held by fighters");
        snprintf(o->what, sizeof o->what, "%s", w ? w : "other shared fighter code");
        return;
    }
    if (!strncmp(path, "melee/it/kinds/", 15)) {
        for (u32 i = 0; i < SM_ARRAY_COUNT(kArticle); i++)
            if (!strncmp(stem, kArticle[i].prefix, strlen(kArticle[i].prefix))) {
                snprintf(o->owner, sizeof o->owner, "Fighters/%s", kArticle[i].name);
                snprintf(o->what, sizeof o->what, "articles (%s)", stem + 2);
                return;
            }
        char nm[64];
        item_name(c->b, stem, nm, sizeof nm);
        snprintf(o->owner, sizeof o->owner, "Items/%s", nm);
        snprintf(o->what, sizeof o->what, "item effects");
        return;
    }
    if (!strncmp(path, "melee/it/", 9)) {
        snprintf(o->owner, sizeof o->owner, "Items/shared item code");
        snprintf(o->what, sizeof o->what, "%s", !strcmp(stem, "itcoll") ? "item hits" : "item effects");
        return;
    }
    if (!strncmp(path, "melee/gr/", 9)) {
        const char *st = stage_of_decomp(c, file);
        snprintf(o->owner, sizeof o->owner, "Stages/%s", st ? st : "shared stage code");
        snprintf(o->what, sizeof o->what, "stage effects");
        return;
    }
    snprintf(o->owner, sizeof o->owner, "System");
    snprintf(o->what, sizeof o->what, "menus, scenes and HUD");
}

// --- the tables -----------------------------------------------------------------------------------------------------------

static void add_code_spawns(Ctx *c, SpawnList *l, char *fns)
{
    for (char *tok = strtok(fns, ","); tok; tok = strtok(NULL, ",")) {
        masset_trim(tok);
        char *more = strstr(tok, " (+");
        if (more) *more = 0;
        if (!tok[0]) continue;
        Spawn s;
        classify_code(c, tok, &s);
        add(l, &s);
    }
}

static void read_roles(Ctx *c, const char *name, bool specials_only)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", c->b->roles_dir, name);
    FILE *f = fopen(path, "r");
    if (!f) return;
    static char line[4096];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || (specials_only != !strncmp(line, "special ", 8))) continue;
        char *bar = strstr(line, " | ");
        if (!bar) continue;
        unsigned id, bank;
        if (sscanf(line, "effect %x", &id) == 1) {
            // effects_extra.roles: "effect <id> | <functions> | <label> | <what>" (a table the code reads the id from)
            char *fv[4];
            int nf = masset_fields(line, fv, 4);
            char fns[4096];
            snprintf(fns, sizeof fns, "%s", nf >= 2 ? fv[1] : "");
            bool table = !strcmp(name, "effects_extra.roles");
            SpawnList tmp = { 0 };
            add_code_spawns(c, &tmp, fns);
            for (u32 i = 0; i < tmp.n; i++) {
                if (table) {
                    tmp.s[i].src = SP_TABLE;
                    if (nf >= 3) snprintf(tmp.s[i].label, sizeof tmp.s[i].label, "%s", fv[2]);
                    if (nf >= 4) snprintf(tmp.s[i].what, sizeof tmp.s[i].what, "%s", fv[3]);
                }
                add(keyed(&c->eff, id, true), &tmp.s[i]);
            }
            free(tmp.s);
        } else if (sscanf(line, "model %u", &id) == 1 || sscanf(line, "gen %x", &id) == 1) {
            bool is_gen = line[0] == 'g';
            u32 *n = is_gen ? &c->ngen : &c->nmodel;
            typeof(c->model) *arr = is_gen ? &c->gen : &c->model;
            *arr = realloc(*arr, sizeof **arr * (*n + 1));
            (*arr)[*n].key = id;
            snprintf((*arr)[*n].ids, sizeof (*arr)[0].ids, "%s", bar + 3);
            masset_trim((*arr)[*n].ids);
            (*n)++;
        } else if (sscanf(line, "ptcl %u %x", &bank, &id) == 2) {
            c->ptcl = realloc(c->ptcl, sizeof *c->ptcl * (c->nptcl + 1));
            c->ptcl[c->nptcl].bank = bank, c->ptcl[c->nptcl].id = id;
            snprintf(c->ptcl[c->nptcl].fns, sizeof c->ptcl[0].fns, "%s", bar + 3);
            masset_trim(c->ptcl[c->nptcl].fns);
            c->nptcl++;
        } else if (!strncmp(line, "special ", 8)) {
            char *fv[3];
            if (masset_fields(line + 8, fv, 3) == 3) {
                c->special = realloc(c->special, sizeof *c->special * (c->nspecial + 1));
                snprintf(c->special[c->nspecial].stem, sizeof c->special[0].stem, "%s", fv[0]);
                snprintf(c->special[c->nspecial].slot, sizeof c->special[0].slot, "%s", fv[1]);
                snprintf(c->special[c->nspecial].name, sizeof c->special[0].name, "%s", fv[2]);
                c->nspecial++;
            }
        }
    }
    fclose(f);
}

// Every stage role file's "stage <Stem> | <display name> | <decomp file>" line.
static void read_stages(Ctx *c)
{
    for (u32 i = 0; i < c->b->nfiles; i++) {
        const char *fl = c->b->files[i];
        if (strncmp(fl, "Gr", 2)) continue;
        char stem[32], path[1024], line[1024];
        snprintf(stem, sizeof stem, "%s", fl);
        char *dot = strchr(stem, '.');
        if (dot) *dot = 0;
        snprintf(path, sizeof path, "%s/%s.roles", c->b->roles_dir, stem);
        FILE *f = fopen(path, "r");
        while (f && fgets(line, sizeof line, f)) {
            if (strncmp(line, "stage ", 6)) continue;
            char *fv[3];
            if (masset_fields(line + 6, fv, 3) == 3) {
                c->stage = realloc(c->stage, sizeof *c->stage * (c->nstage + 1));
                snprintf(c->stage[c->nstage].stem, sizeof c->stage[0].stem, "%s", fv[0]);
                snprintf(c->stage[c->nstage].name, sizeof c->stage[0].name, "%s", fv[1]);
                snprintf(c->stage[c->nstage].decomp, sizeof c->stage[0].decomp, "%s", fv[2]);
                c->nstage++;
            }
            break;
        }
        if (f) fclose(f);
    }
}

static const char *stage_name(const Ctx *c, const char *stem, const char **decomp)
{
    for (u32 i = 0; i < c->nstage; i++)
        if (!strcmp(c->stage[i].stem, stem)) {
            if (decomp) *decomp = c->stage[i].decomp;
            return c->stage[i].name;
        }
    if (decomp) *decomp = "";
    return NULL;
}

// --- the move scripts ------------------------------------------------------------------------------------------------------
// Each fighter's action table (ftData +0xC: Fighter_WaitAnimData, a name "Ply<Name>5K_Share_ACTION_<Action>_figatree" and a
// script) translated (melee_script.h) and searched for the GFX command (0x0A: its effect id in word 1's high half; ref:
// ftaction.c:ftAction_80071028 -> ft/ft_0877.c ftCo_8009F834).

static void scan_scripts(Ctx *c)
{
    for (u32 fi = 0; fi < SM_ARRAY_COUNT(kMeleeFighters); fi++) {
        DataArena a;
        MeleeDat d;
        if (!masset_has_file(c->b, kMeleeFighters[fi].file) || !masset_load_dat(&a, kMeleeFighters[fi].file, &d)) continue;
        DataAddr root = melee_dat_root(&d, kMeleeFighters[fi].root);
        masset_dat_free(&d);
        DataAddr tab = root && in_arena(&a, root, 0x10) ? ftData_xC_v(data_ptr(&a, root)) : 0;
        const char *stem = NULL, *fname = NULL;
        for (u32 k = 0; k < SM_ARRAY_COUNT(kFt); k++)
            if (!strncmp(kMeleeFighters[fi].file, kFt[k].stem, 4)) stem = kFt[k].stem, fname = kFt[k].name;
        for (u32 i = 0; tab && i < 1024; i++) {
            DataAddr e = tab + i * Fighter_WaitAnimData_SIZE;
            if (!in_arena(&a, e, Fighter_WaitAnimData_SIZE)) break;
            const u8 *p = data_ptr(&a, e);
            DataAddr nm = Fighter_WaitAnimData_x0_v(p);
            char act[64] = "";
            if (nm) {
                if (!in_arena(&a, nm, 4)) break;
                const char *s = (const char *)data_ptr(&a, nm);
                if (strncmp(s, "Ply", 3)) break;
                const char *x = strstr(s, "ACTION_"), *y = x ? strstr(x, "_figatree") : NULL;
                if (x && y) snprintf(act, sizeof act, "%.*s", (int)(y - x - 7), x + 7);
            }
            DataAddr script = Fighter_WaitAnimData_xC_v(p);
            if (!script || !in_arena(&a, script, 4)) continue;
            if (!act[0]) snprintf(act, sizeof act, "action %u", (unsigned)i);
            const Script *sc = melee_script_translate(&a, script, act, NULL);
            if (!sc) continue;
            for (u32 w = 0; w < sc->nwords;) {
                u32 hdr = sc->words[w], op = hdr >> 24, n = hdr & 0xFFFFFF;
                const u32 *args = &sc->words[w + 1];
                if (w + 1 + n > sc->nwords) break;
                if (op == SOP_GAME && n >= 3 && args[0] == MELEE_SOP_COSMETIC && (args[1] >> 26) == 0x0A) {
                    u32 gfx = args[2] >> 16;
                    Spawn s;
                    memset(&s, 0, sizeof s);
                    s.src = SP_SCRIPT;
                    bool own;
                    action_what(c, stem, act, s.what, sizeof s.what, &own);
                    if (own) snprintf(s.owner, sizeof s.owner, "Fighters/%s", fname ? fname : kMeleeFighters[fi].name);
                    else snprintf(s.owner, sizeof s.owner, "System");
                    if (own) snprintf(s.label, sizeof s.label, "%s", act);
                    else snprintf(s.label, sizeof s.label, "%s (common action)", act);
                    snprintf(s.ref, sizeof s.ref, "%s %s action %u (%s): script GFX command (ftCo_8009F834)", kMeleeFighters[fi].file,
                             kMeleeFighters[fi].root, (unsigned)i, act);
                    if (gfx) add(keyed(&c->eff, gfx, true), &s);
                }
                w += 1 + n;
            }
            melee_script_free(sc);
        }
        data_arena_free(&a);
    }
}

// An Article's states' item command scripts (it/itanimlist.c it_803F22A8: command 0x0A, it_80278F2C, carries the effect id in
// word 1's high half as the fighters' does) and its common attributes' destroy effect (ItemAttr +0x64).
static void scan_article(Ctx *c, const DataArena *a, DataAddr art, const char *owner, const char *what, const char *label, const char *ref)
{
    if (!ptr_ok(a, art) || !in_arena(a, art, 0x14)) return;
    DataAddr common = R32(a, art), states = R32(a, art + 0xC);
    Spawn s;
    memset(&s, 0, sizeof s);
    snprintf(s.owner, sizeof s.owner, "%s", owner);
    snprintf(s.what, sizeof s.what, "%s", what);
    if (ptr_ok(a, common) && in_arena(a, common, ItemAttr_destroy_gfx_OFF + 4)) {
        s32 g = (s32)R32(a, common + ItemAttr_destroy_gfx_OFF);
        if (g > 0 && g < 0x10000) {
            s.src = SP_SCRIPT;
            snprintf(s.label, sizeof s.label, "%.40s destroyed", label);
            snprintf(s.ref, sizeof s.ref, "%s: ItemAttr destroy_gfx (it/item.c, the item's end)", ref);
            add(keyed(&c->eff, (u32)g, true), &s);
        }
    }
    for (u32 st = 0; ptr_ok(a, states) && st < 24; st++) {
        DataAddr sd = states + st * ItemStateDesc_SIZE;
        if (!in_arena(a, sd, ItemStateDesc_SIZE)) break;
        DataAddr script = R32(a, sd + 0xC);
        if (!R32(a, sd) && !R32(a, sd + 4) && !script) break;
        if (!ptr_ok(a, script)) continue;
        const Script *sc = melee_item_script_translate(a, script, "item", NULL);
        if (!sc) continue;
        for (u32 w = 0; w < sc->nwords;) {
            u32 hdr = sc->words[w], op = hdr >> 24, n = hdr & 0xFFFFFF;
            const u32 *args = &sc->words[w + 1];
            if (w + 1 + n > sc->nwords) break;
            if (op == SOP_GAME && n >= 3 && args[0] == MELEE_SOP_COSMETIC && (args[1] >> 26) == 0x0A && (args[2] >> 16)) {
                s.src = SP_SCRIPT;
                snprintf(s.label, sizeof s.label, "%.40s state %u", label, (unsigned)st);
                snprintf(s.ref, sizeof s.ref, "%s state %u: item script GFX command (it/itanimlist.c:it_80278F2C)", ref, (unsigned)st);
                add(keyed(&c->eff, args[2] >> 16, true), &s);
            }
            w += 1 + n;
        }
        melee_script_free(sc);
    }
}

// The items the catalogue lists (ItCo's and the stages' own: their assets name them) and every fighter's articles (ftData +0x48).
static void scan_items(Ctx *c)
{
    const MeleeAssetCat *cat = c->b->c;
    char loaded[24] = "";
    DataArena a;
    memset(&a, 0, sizeof a);
    MeleeDat d;
    memset(&d, 0, sizeof d);
    for (u32 i = 0; i < cat->n; i++) {
        const MeleeAsset *e = &cat->e[i];
        if (e->type != MASSET_ITEM) continue;
        if (strcmp(loaded, e->file)) {
            if (a.mem) masset_dat_free(&d), data_arena_free(&a);
            loaded[0] = 0;
            if (!masset_load_dat(&a, e->file, &d)) continue;
            snprintf(loaded, sizeof loaded, "%s", e->file);
        }
        DataAddr art = 0;
        if (e->a < 0) art = R32(&a, R32(&a, melee_dat_root(&d, "itemdata") + 4u * (u32)e->b) + 4);
        else art = R32(&a, R32(&a, melee_dat_root(&d, e->root) + (u32)e->a) + 4u * (u32)e->b);
        char owner[64], ref[96];
        snprintf(owner, sizeof owner, "Items/%.48s", e->name);
        snprintf(ref, sizeof ref, "%s#%s", e->file, e->node);
        scan_article(c, &a, art, owner, strncmp(e->group, "Items/", 6) ? "enemy effects" : "item effects", e->name, ref);
    }
    if (a.mem) masset_dat_free(&d), data_arena_free(&a);
    for (u32 fi = 0; fi < SM_ARRAY_COUNT(kMeleeFighters); fi++) {
        if (!masset_has_file(c->b, kMeleeFighters[fi].file) || !masset_load_dat(&a, kMeleeFighters[fi].file, &d)) continue;
        DataAddr root = melee_dat_root(&d, kMeleeFighters[fi].root);
        masset_dat_free(&d);
        DataAddr items = root && in_arena(&a, root, 0x4C) ? ftData_x48_items_v(data_ptr(&a, root)) : 0;
        const char *fname = kMeleeFighters[fi].name;
        for (u32 k = 0; k < SM_ARRAY_COUNT(kFt); k++)
            if (!strncmp(kMeleeFighters[fi].file, kFt[k].stem, 4)) fname = kFt[k].name;
        char owner[64];
        snprintf(owner, sizeof owner, "Fighters/%s", fname);
        for (u32 i = 0; ptr_ok(&a, items) && i < 16; i++) {
            DataAddr art = R32(&a, items + 4 * i);
            if (!ptr_ok(&a, art)) continue;
            char label[32], ref[96];
            snprintf(label, sizeof label, "article %u", (unsigned)i);
            snprintf(ref, sizeof ref, "%s %s article %u (ftData x48_items)", kMeleeFighters[fi].file, kMeleeFighters[fi].root, (unsigned)i);
            scan_article(c, &a, art, owner, "articles", label, ref);
        }
        data_arena_free(&a);
    }
}

// --- particle references in the data ---------------------------------------------------------------------------------------
// A joint animation's particle track (HSD_A_J_PTCL, FObj type 0x28): each KEY value is (bank | id << 6) (melee_vfx.c
// fobj_keys, the decoder of fobj.c's stream).

typedef struct GenRef { u32 bank, id; } GenRef;
typedef struct GenRefs { GenRef *r; u32 n; } GenRefs;

static void ref_add(GenRefs *g, u32 v)
{
    GenRef r = { v & 0x3F, (v >> 6) & 0xFFFFFF };
    for (u32 i = 0; i < g->n; i++)
        if (g->r[i].bank == r.bank && g->r[i].id == r.id) return;
    g->r = realloc(g->r, sizeof *g->r * (g->n + 1));
    g->r[g->n++] = r;
}

static u32 fobj_varint(const u8 **p, const u8 *end)
{
    u32 v = 0, sh = 0;
    while (*p < end) {
        u8 d = *(*p)++;
        v |= (u32)(d & 0x7F) << sh;
        sh += 7;
        if (!(d & 0x80) || sh > 28) break;
    }
    return v;
}

static u32 fobj_value(const u8 **p, const u8 *end, u8 frac)
{
    u32 bytes = frac == 0 ? 4 : ((frac & 0xE0) == 0x20 || (frac & 0xE0) == 0x40) ? 2 : 1;
    if (*p + bytes > end) {
        *p = end;
        return 0;
    }
    u32 v = 0;
    for (u32 k = 0; k < bytes; k++) v |= (u32)(*p)[k] << (8 * k);
    *p += bytes;
    return v;
}

static void fobj_ptcl_keys(const DataArena *a, DataAddr fo, GenRefs *out)
{
    if (!in_arena(a, fo, 0x14)) return;
    const u8 *h = data_ptr(a, fo);
    u32 len = be_u32(h + 4);
    u8 fv = h[0xD], fs = h[0xE];
    DataAddr ad = be_u32(h + 0x10);
    if (!len || !in_arena(a, ad, len)) return;
    const u8 *p = data_ptr(a, ad), *end = p + len;
    while (p < end) {
        u8 op = *p & 0xF, d0 = *p++;
        u32 nb = ((d0 >> 4) & 7) + 1;
        if (d0 & 0x80) {
            u32 sh = 3;
            while (p < end) {
                u8 x = *p++;
                nb += (u32)(x & 0x7F) << sh;
                sh += 7;
                if (!(x & 0x80)) break;
            }
        }
        for (u32 k = 0; k < nb && p < end; k++) {
            switch (op) {
            case 1: case 2: case 3: fobj_value(&p, end, fv); break;
            case 4: fobj_value(&p, end, fv), fobj_value(&p, end, fs); break;
            case 5: fobj_value(&p, end, fs); break;
            case 6: ref_add(out, fobj_value(&p, end, fv)); break;
            default: return;
            }
            if (op != 5 || p < end) fobj_varint(&p, end);
        }
    }
}

// HSD_AnimJoint: +0 child, +4 next, +8 AObj (+8 its FObj list: +0 next, +0xC type)
static void animjoint_ptcl(const DataArena *a, DataAddr aj, GenRefs *out, int depth)
{
    for (int g = 0; ptr_ok(a, aj) && g < 1024 && depth < 64; g++) {
        DataAddr aobj = R32(a, aj + 8);
        for (DataAddr fo = aobj ? R32(a, aobj + 8) : 0, k = 0; fo && k < 64; fo = R32(a, fo), k++)
            if (in_arena(a, fo, 0x14) && data_ptr(a, fo)[0xC] == 0x28) fobj_ptcl_keys(a, fo, out);
        DataAddr child = R32(a, aj);
        if (child) animjoint_ptcl(a, child, out, depth + 1);
        aj = R32(a, aj + 4);
    }
}

// The particle joints of a model's joint tree (JOBJ_PTCL: +0x10 an HSD_SList of (bank | id << 6)).
static void joint_ptcl(const DataArena *a, DataAddr j, GenRefs *out, int depth)
{
    for (int g = 0; ptr_ok(a, j) && g < 4096 && depth < 64; g++) {
        u32 flags = R32(a, j + 4);
        if (flags & JOBJ_PTCL)
            for (DataAddr sl = R32(a, j + 0x10), k = 0; ptr_ok(a, sl) && k < 16; sl = R32(a, sl), k++) ref_add(out, R32(a, sl + 4));
        DataAddr c = R32(a, j + 8);
        if (c && !(flags & JOBJ_INSTANCE)) joint_ptcl(a, c, out, depth + 1);
        j = R32(a, j + 0xC);
    }
}

// --- the assets -----------------------------------------------------------------------------------------------------------

// A particle bank's command table: its first id and count, and the offset of each list (0 none). ref: particle.c:psInitDataBankLoad
static bool cmd_table(const DataArena *a, DataAddr cb, u32 *base, u32 *count, DataAddr *first)
{
    if (!in_arena(a, cb, 12)) return false;
    u16 version = be_u16(data_ptr(a, cb));
    if (version == 0) *base = 0, *count = R32(a, cb + 4), *first = cb + 8;
    else if (version >= 0x40 && version <= 0x43) *base = R32(a, cb + 4), *count = R32(a, cb + 8), *first = cb + 12;
    else return false;
    return *count < 100000 && in_arena(a, *first, 4 * *count);
}

// Join a list of spawns into the note ("spawned by: ..."), the strongest first.
static void spawns_text(const SpawnList *l, char *out, size_t n)
{
    size_t k = 0;
    out[0] = 0;
    for (u32 i = 0; i < l->n && k + 8 < n; i++) {
        const Spawn *s = &l->s[i];
        int w = s->count > 1 ? snprintf(out + k, n - k, "%s%s %s x%u", i ? "; " : "", s->owner, s->label, (unsigned)s->count)
                             : snprintf(out + k, n - k, "%s%s %s", i ? "; " : "", s->owner, s->label);
        if (w < 0) break;
        k += (size_t)w;
    }
    if (k >= n) memcpy(out + n - 4, "...", 4);
}

// The spawn that names the asset: the shared system's first, then items', stages', then a fighter's; code over data.
static const Spawn *primary(const SpawnList *l)
{
    static const char *const order[] = { "System", "Items/", "Stages/", "Fighters/" };
    for (u32 o = 0; o < SM_ARRAY_COUNT(order); o++)
        for (u32 src = 0; src <= SP_STAGE_ANIM; src++)
            for (u32 i = 0; i < l->n; i++)
                if (l->s[i].src == src && !strncmp(l->s[i].owner, order[o], strlen(order[o]))) return &l->s[i];
    return l->n ? &l->s[0] : NULL;
}

// The bank's owner as a group ("Fighters/Fox, Falco", "Fighters/Kirby/Fox's copy"), the shared bank's "System".
static void bank_owner(const char *owner, char *out, size_t n)
{
    if (!strcmp(owner, "System")) snprintf(out, n, "System");
    else snprintf(out, n, "Fighters/%s", owner);
}

static void name_asset(MeleeAsset *e, const SpawnList *l, const char *bank_own, const char *kind, u32 id, u32 effect_id, const char *extra)
{
    const Spawn *p = primary(l);
    char ids[24] = "";
    if (effect_id) snprintf(ids, sizeof ids, "effect 0x%X, ", (unsigned)effect_id);
    if (p) {
        e->evidence = MASSET_EV_TRACED;
        snprintf(e->role, sizeof e->role, "%s", p->src == SP_MODEL ? "effect part" : "effect");
        snprintf(e->group, sizeof e->group, "Effects/%s/%s", p->owner, p->what);
        // a fighter's own bank played by another fighter's code (Ganondorf runs Captain Falcon's specials with his own
        // effects): the bank's fighter owns it, the move without the other's name for it
        if (!strncmp(bank_own, "Fighters/", 9) && !strchr(bank_own, ',') && !strstr(bank_own, "Kirby/") && !strncmp(p->owner, "Fighters/", 9) &&
            strcmp(p->owner, bank_own)) {
            char what[56];
            snprintf(what, sizeof what, "%s", p->what);
            char *paren = strstr(what, " (");
            if (paren) *paren = 0;
            snprintf(e->group, sizeof e->group, "Effects/%s/%s", bank_own, what);
        }
        snprintf(e->name, sizeof e->name, "%.48s (%s%s 0x%X)", p->label, ids, kind, (unsigned)id);
        snprintf(e->ref, sizeof e->ref, "%s", p->ref);
    } else {
        e->evidence = MASSET_EV_INFERRED;
        e->role[0] = 0;
        snprintf(e->group, sizeof e->group, "Effects/%s/not yet understood", bank_own);
        snprintf(e->name, sizeof e->name, "%s%s 0x%X", ids, kind, (unsigned)id);
        snprintf(e->ref, sizeof e->ref, "in %s's bank (its owner from efAsync_DatEntries / the stage file); nothing found that spawns it",
                 bank_own);
    }
    char sp[200];
    spawns_text(l, sp, sizeof sp);
    snprintf(e->note, sizeof e->note, "%s%s%s", extra, sp[0] ? "; spawned by: " : "", sp);
}

// The effect ids (hex list) of a row table entry, and the first with a known spawn.
static const char *ids_of(const typeof(((Ctx *)0)->model) arr, u32 n, u32 key)
{
    for (u32 i = 0; i < n; i++)
        if (arr[i].key == key) return arr[i].ids;
    return NULL;
}

static void spawns_of_ids(Ctx *c, const char *ids, SpawnList *out, u32 *first)
{
    *first = 0;
    if (!ids) return;
    char tmp[160];
    snprintf(tmp, sizeof tmp, "%s", ids);
    for (char *tok = strtok(tmp, " "); tok; tok = strtok(NULL, " ")) {
        u32 v = (u32)strtoul(tok, NULL, 16);
        SpawnList *l = keyed(&c->eff, v, false);
        if (!*first || (l && l->n && !keyed(&c->eff, *first, false))) *first = v;
        add_all(out, l);
    }
}

typedef struct ModelInfo { u32 id; GenRefs refs; SpawnList spawns; } ModelInfo;

// pass 0: the bank's model effects (each kept in *models with its particle references and spawns); pass 1: its generators, which
// the models of every bank may name.
static void index_bank(Ctx *c, u32 k, int pass, ModelInfo **models, u32 *nmodels)
{
    DataArena a;
    MeleeDat d;
    if (!masset_has_file(c->b, kBanks[k].file) || !masset_load_dat(&a, kBanks[k].file, &d)) return;
    DataAddr table = d.nroots ? d.roots[0] : 0;
    masset_dat_free(&d);
    char own[80];
    bank_owner(kBanks[k].owner, own, sizeof own);
    DataAddr ptcl = R32(&a, table), texg = R32(&a, table + 4), lim = a.base + a.used;
    if (ptcl > table && ptcl < lim) lim = ptcl;
    if (texg > table && texg < lim) lim = texg;
    u32 ndesc = lim > table + 8 ? (lim - table - 8) / 20 : 0;
    if (ndesc > 1000) ndesc = 1000;
    // the model effects
    for (u32 i = 0; pass == 0 && table && i < ndesc; i++) {
        DataAddr e0 = table + 8 + 20 * i, joint = R32(&a, e0 + 4);
        if (!ptr_ok(&a, joint)) continue;
        TreeCount t = { 0 };
        masset_tree_walk(&a, joint, &t, 0);
        if (!t.dobjs) continue;
        u32 id = (u32)kBanks[k].bank * 1000u + i;
        ModelInfo mi;
        memset(&mi, 0, sizeof mi);
        mi.id = id;
        joint_ptcl(&a, joint, &mi.refs, 0);
        animjoint_ptcl(&a, R32(&a, e0 + 8), &mi.refs, 0);
        u32 first = 0;
        const char *ids = ids_of(c->model, c->nmodel, id);
        spawns_of_ids(c, ids, &mi.spawns, &first);
        MeleeAsset *e = masset_push(c->b);
        e->type = MASSET_EFFECT;
        snprintf(e->file, sizeof e->file, "%s", kBanks[k].file);
        snprintf(e->node, sizeof e->node, "effect/%X", (unsigned)id);
        e->a = kBanks[k].bank, e->b = (s32)i;
        e->nsets = 1;   // the replay (AssetProvider.effect_replay); the model's own animation plays inside it
        e->kind = MASSET_KIND_EFFECT;
        e->ndobj = t.dobjs;
        e->play = first ? MASSET_PLAY_GFX : MASSET_PLAY_MODEL;
        e->play_id = first ? first : id;
        char extra[160];
        snprintf(extra, sizeof extra, "model effect %u (EF_EffectDesc %u of %s), lifetime %.0f frames, %u meshes%s%.60s%s", (unsigned)id, (unsigned)i,
                 kBanks[k].file, (double)RF(&a, e0), (unsigned)t.dobjs, ids ? "; effect ids " : "", ids ? ids : "",
                 mi.refs.n ? "; spawns particles" : "");
        name_asset(e, &mi.spawns, own, "model", id, first, extra);
        if (!ids && !mi.spawns.n)
            snprintf(e->ref, sizeof e->ref, "in %s's bank (efAsync_DatEntries); no dispatch row names it", kBanks[k].owner);
        *models = realloc(*models, sizeof **models * (*nmodels + 1));
        (*models)[(*nmodels)++] = mi;
    }
    // the particle generators
    u32 base, count;
    DataAddr first;
    if (pass == 1 && ptcl && cmd_table(&a, ptcl, &base, &count, &first)) {
        for (u32 i = 0; i < count; i++) {
            if (!R32(&a, first + 4 * i)) continue;
            u32 gid = base + i;
            SpawnList l = { 0 };
            u32 eid = 0;
            const char *ids = ids_of(c->gen, c->ngen, gid);
            spawns_of_ids(c, ids, &l, &eid);
            // raw: efSync_Spawn of an id below 0x250 is the generator itself (melee_vfx.c play_gfx)
            if (gid < 0x250 && kBanks[k].bank == 0) add_all(&l, keyed(&c->eff, gid, false));
            for (u32 q = 0; q < c->nptcl; q++)
                if (c->ptcl[q].bank == (u32)kBanks[k].bank && c->ptcl[q].id == gid) {
                    char fns[1600];
                    snprintf(fns, sizeof fns, "%s", c->ptcl[q].fns);
                    add_code_spawns(c, &l, fns);
                }
            // a model effect's particle joint or key
            char parent[24] = "";
            for (u32 mI = 0; mI < *nmodels; mI++)
                for (u32 r = 0; r < (*models)[mI].refs.n; r++)
                    if ((*models)[mI].refs.r[r].id == gid && (*models)[mI].refs.r[r].bank == (u32)kBanks[k].bank) {
                        const ModelInfo *mm = &(*models)[mI];
                        if (!parent[0]) snprintf(parent, sizeof parent, "0x%X", (unsigned)mm->id);
                        const Spawn *p = primary(&mm->spawns);
                        Spawn s;
                        memset(&s, 0, sizeof s);
                        s.src = SP_MODEL;
                        snprintf(s.owner, sizeof s.owner, "%s", p ? p->owner : own);
                        snprintf(s.what, sizeof s.what, "%s", p ? p->what : "not yet understood");
                        snprintf(s.label, sizeof s.label, "with model 0x%X%s%.40s", (unsigned)mm->id, p ? " of " : "", p ? p->label : "");
                        snprintf(s.ref, sizeof s.ref, "%s model effect %u's particle joint / track (HSD_JObjSetSPtclCallback, efLib_Cb_DPtcl)",
                                 kBanks[k].file, (unsigned)mm->id);
                        add(&l, &s);
                    }
            MeleeAsset *e = masset_push(c->b);
            e->type = MASSET_PTCL;
            snprintf(e->file, sizeof e->file, "%s", kBanks[k].file);
            snprintf(e->node, sizeof e->node, "ptcl/%u", (unsigned)i);
            e->a = kBanks[k].bank, e->b = (s32)i;
            e->nsets = 1;
            e->kind = MASSET_KIND_EFFECT;
            e->play = MASSET_PLAY_GEN;
            e->play_id = gid;
            char extra[160];
            snprintf(extra, sizeof extra, "particle generator %u of %s (id 0x%X)%s%.60s%s%s", (unsigned)i, kBanks[k].file, (unsigned)gid,
                     ids ? "; created by effect ids " : "", ids ? ids : "", parent[0] ? "; part of model " : "", parent);
            name_asset(e, &l, own, "particles", gid, eid, extra);
            free(l.s);
        }
    }
    data_arena_free(&a);
}

// A stage file's own generators (map_ptcl: bank 30), spawned by its code (ptcl lines of its decomp file) and its pieces'
// animations (each map GObj's animation sets' particle tracks).
static void index_stage_ptcl(Ctx *c, const char *file)
{
    DataArena a;
    MeleeDat d;
    if (!masset_load_dat(&a, file, &d)) return;
    DataAddr ptcl = melee_dat_root(&d, "map_ptcl"), mh = melee_dat_root(&d, "map_head");
    masset_dat_free(&d);
    u32 base, count;
    DataAddr first;
    if (!ptcl || !cmd_table(&a, ptcl, &base, &count, &first)) {
        data_arena_free(&a);
        return;
    }
    char stem[32];
    snprintf(stem, sizeof stem, "%s", file);
    char *dot = strchr(stem, '.');
    if (dot) *dot = 0;
    const char *decomp = "", *sname = stage_name(c, stem, &decomp);
    char own[96];
    snprintf(own, sizeof own, "Stages/%s", sname ? sname : stem);
    // the pieces' animations
    u32 ng = mh ? R32(&a, mh + 0xC) : 0;
    GenRefs *per = calloc(ng ? ng : 1, sizeof *per);
    for (u32 g = 0; g < ng && g < 256; g++) {
        DataAddr ent = R32(&a, mh + 8) + g * 0x34, al = R32(&a, ent + 4);
        for (u32 s = 0; al && s < 32; s++) {
            DataAddr aj = R32(&a, al + 4 * s);
            if (!aj) break;
            animjoint_ptcl(&a, aj, &per[g], 0);
        }
    }
    for (u32 i = 0; i < count; i++) {
        if (!R32(&a, first + 4 * i)) continue;
        u32 gid = base + i, bank = gid / 1000;
        SpawnList l = { 0 };
        for (u32 q = 0; q < c->nptcl; q++) {
            if (c->ptcl[q].bank != MELEE_STAGE_PTCL_BANK || c->ptcl[q].id != gid) continue;
            char fns[1600];
            snprintf(fns, sizeof fns, "%s", c->ptcl[q].fns);
            for (char *tok = strtok(fns, ","); tok; tok = strtok(NULL, ",")) {
                masset_trim(tok);
                const char *sl = strrchr(tok, '/'), *colon = strchr(tok, ':');
                if (!sl || !colon || !decomp[0] || strncmp(sl + 1, decomp, strlen(decomp)) || sl + 1 + strlen(decomp) != colon) continue;
                Spawn s;
                classify_code(c, tok, &s);
                add(&l, &s);
            }
        }
        SpawnList *el = keyed(&c->eff, gid, false);   // efSync_Spawn of a stage id (bank 30) is the generator itself
        for (u32 q = 0; el && q < el->n; q++)
            if (!strcmp(el->s[q].owner, own)) add(&l, &el->s[q]);
        for (u32 g = 0; g < ng && g < 256; g++)
            for (u32 r = 0; r < per[g].n; r++)
                if (per[g].r[r].id == gid && (per[g].r[r].bank == bank || per[g].r[r].bank == MELEE_STAGE_PTCL_BANK)) {
                    char node[48];
                    snprintf(node, sizeof node, "%s#map/%u", file, (unsigned)g);
                    s32 ai = melee_assets_find(c->b->c, node);
                    Spawn s;
                    memset(&s, 0, sizeof s);
                    s.src = SP_STAGE_ANIM;
                    snprintf(s.owner, sizeof s.owner, "%s", own);
                    snprintf(s.what, sizeof s.what, "stage pieces' animations");
                    snprintf(s.label, sizeof s.label, "%.56s", ai >= 0 ? c->b->c->e[ai].name : node);
                    snprintf(s.ref, sizeof s.ref, "%s map GObj %u's animation: particle track (HSD_A_J_PTCL 0x28)", file, (unsigned)g);
                    add(&l, &s);
                }
        MeleeAsset *e = masset_push(c->b);
        e->type = MASSET_PTCL;
        snprintf(e->file, sizeof e->file, "%s", file);
        snprintf(e->node, sizeof e->node, "ptcl/%u", (unsigned)i);
        e->a = MELEE_STAGE_PTCL_BANK, e->b = (s32)i;
        e->nsets = 1;
        e->kind = MASSET_KIND_EFFECT;
        e->play = MASSET_PLAY_GEN;
        e->play_id = gid;
        char extra[120];
        snprintf(extra, sizeof extra, "the stage's particle generator %u (map_ptcl, id 0x%X)", (unsigned)i, (unsigned)gid);
        name_asset(e, &l, own, "particles", gid, 0, extra);
        free(l.s);
    }
    for (u32 g = 0; g < ng && g < 256; g++) free(per[g].r);
    free(per);
    data_arena_free(&a);
}

void masset_index_effects(Build *b)
{
    Ctx c;
    memset(&c, 0, sizeof c);
    c.b = b;
    read_stages(&c);
    read_roles(&c, "effects.roles", true);   // (the specials' names first: the code spawns below are named with them)
    read_roles(&c, "effects.roles", false);
    read_roles(&c, "effects_extra.roles", false);
    scan_scripts(&c);
    scan_items(&c);
    ModelInfo *models = NULL;
    u32 nmodels = 0;
    for (int pass = 0; pass < 2; pass++)
        for (size_t k = 0; k < SM_ARRAY_COUNT(kBanks); k++) index_bank(&c, (u32)k, pass, &models, &nmodels);
    for (u32 i = 0; i < nmodels; i++) free(models[i].refs.r), free(models[i].spawns.s);
    free(models);
    for (u32 i = 0; i < b->nfiles; i++)
        if (!strncmp(b->files[i], "Gr", 2) && strstr(b->files[i], ".dat")) index_stage_ptcl(&c, b->files[i]);
    keyed_free(&c.eff);
    free(c.model), free(c.gen), free(c.ptcl), free(c.special), free(c.stage);
}
