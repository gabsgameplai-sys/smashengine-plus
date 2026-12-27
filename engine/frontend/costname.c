// costname.c — costumes' own names from the games' UI text (costname.h).
#include "costname.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "manifest.h"
#include "sm4sh_costume.h"
#include "sm4sh_fighters.h"
#include "sm4sh_figure.h"
#include "sm4sh_fs.h"
#include "sm4sh_game.h"
#include "sm4sh_model.h"
#include "ult_costume.h"
#include "ult_fighter.h"
#include "ult_fighters.h"
#include "ult_fs.h"

#define MAX_KEYS 1024
#define NAME_MAX_LEN 40

typedef struct Key {
    s16 game, kind;
    s8 slot;
    bool has;
    char name[NAME_MAX_LEN];
} Key;

static struct {
    Key key[MAX_KEYS];
    u32 n;
    const void *ult_fs, *s4_fs;   // the data the names were read from (another open reads them again)
    bool ult_tried, s4_tried;
    Sm4shMsbt ult_msg, s4_msg;
} s_c;

static void upper(char *dst, size_t n, const char *src)
{
    size_t k = 0;
    for (; src[k] && k + 1 < n; k++) dst[k] = (src[k] >= 'a' && src[k] <= 'z') ? (char)(src[k] - 32) : src[k] == '\n' ? ' ' : src[k];
    dst[k] = 0;
}

static void forget(s32 game)
{
    for (u32 i = 0; i < s_c.n;)
        if (s_c.key[i].game == game) s_c.key[i] = s_c.key[--s_c.n];
        else i++;
}

// Ultimate: msg_name.msbt's nam_chr1_ entries
static const Sm4shMsbt *ult_msg(void)
{
    const UltGame *g = ult_loader();
    if (!g || !g->fs) return NULL;
    if (s_c.ult_fs != g->fs) {
        sm4sh_msbt_free(&s_c.ult_msg);
        s_c.ult_fs = g->fs, s_c.ult_tried = false;
        forget(MGAME_ULTIMATE);
    }
    if (!s_c.ult_tried) {
        s_c.ult_tried = true;
        u32 n = 0;
        u8 *d = ult_fs_read(g->fs, "ui/message/msg_name.msbt", &n);
        if (!d || !sm4sh_msbt_parse(d, n, "nam_chr1_", &s_c.ult_msg)) fprintf(stderr, "costname: Ultimate's ui/message/msg_name.msbt unreadable\n");
        free(d);
    }
    return s_c.ult_msg.n ? &s_c.ult_msg : NULL;
}

// Smash 4: melee.msbt's MmelCharaN_ entries
static const Sm4shMsbt *s4_msg(void)
{
    Sm4shFs *fs = sm4sh_loader_fs();
    if (!fs) return NULL;
    if (s_c.s4_fs != fs) {
        sm4sh_msbt_free(&s_c.s4_msg);
        s_c.s4_fs = fs, s_c.s4_tried = false;
        forget(MGAME_SM4SH);
    }
    if (!s_c.s4_tried) {
        s_c.s4_tried = true;
        u32 n = 0;
        u8 *d = sm4sh_fs_read(fs, "ui/message/melee.msbt", &n);
        if (!d || !sm4sh_msbt_parse(d, n, "MmelCharaN_", &s_c.s4_msg)) fprintf(stderr, "costname: Smash 4's ui/message/melee.msbt unreadable\n");
        free(d);
    }
    return s_c.s4_msg.n ? &s_c.s4_msg : NULL;
}

// "MmelCharaN_<NN>_<folder>", the folder's case as the file has it ("KoopaJr" for koopajr)
static const char *s4_find(const Sm4shMsbt *m, s32 index, const char *kind)
{
    char pre[24];
    snprintf(pre, sizeof pre, "MmelCharaN_%02d_", (int)index);
    const size_t np = strlen(pre);
    for (u32 i = 0; i < m->n; i++)
        if (!strncmp(m->e[i].label, pre, np) && !strcasecmp(m->e[i].label + np, kind)) return m->e[i].text;
    return NULL;
}

// The costume's own name (mixed case, the game's), NULL none; *open false when the game's data isn't there (not cached)
static const char *lookup(s32 game, s32 kind, s32 slot, bool *open)
{
    *open = false;
    if (game == MGAME_SM4SH && sm4sh_kind_name(kind)) {   // (the Miis' DLC costumes: ours)
        s32 folder;
        const char *hat, *label;
        if (sm4sh_mii_costume(sm4sh_kind_name(kind), slot, &folder, &hat, &label) && label) {
            *open = true;
            return label;
        }
    }
    if (game == MGAME_ULTIMATE && ult_kind_name(kind) && ult_mii_costume_label(ult_kind_name(kind), slot)) {   // (the Miis' DLC costumes: ours)
        *open = true;
        return ult_mii_costume_label(ult_kind_name(kind), slot);
    }
    if (game == MGAME_ULTIMATE) {
        const Sm4shMsbt *m = ult_msg();
        if (!m) return NULL;
        *open = true;
        UltCostumeInfo ci;
        if (!ult_costume_info(kind, slot, &ci) || ci.name_index <= 0 || !ci.name_id[0]) return NULL;
        char a[64], b[64];
        snprintf(a, sizeof a, "nam_chr1_%02d_%s", (int)ci.name_index, ci.name_id);
        snprintf(b, sizeof b, "nam_chr1_00_%s", ci.name_id);
        const char *own = sm4sh_msbt_find(m, a), *base = sm4sh_msbt_find(m, b);
        return own && own[0] && (!base || strcmp(own, base)) ? own : NULL;
    }
    if (game == MGAME_SM4SH) {
        const Sm4shMsbt *m = s4_msg();
        if (!m) return NULL;
        *open = true;
        const s32 idx = sm4sh_costume_name_index(kind, slot);
        const char *k = sm4sh_kind_name(kind);
        if (idx < 2 || !k) return NULL;
        const char *own = s4_find(m, idx, k), *base = s4_find(m, 1, k);
        return own && own[0] && (!base || strcmp(own, base)) ? own : NULL;
    }
    *open = true;   // (the other games: no costume names)
    return NULL;
}

const char *costname_label(s32 game, s32 kind, s32 slot)
{
    if (game < 0 || game >= MGAME_COUNT || slot < 0 || slot > 127 || kind < 0 || kind > 32767) return NULL;
    if (game == MGAME_ULTIMATE) ult_msg();   // (a new open forgets the old names first)
    if (game == MGAME_SM4SH) s4_msg();
    for (u32 i = 0; i < s_c.n; i++)
        if (s_c.key[i].game == game && s_c.key[i].kind == kind && s_c.key[i].slot == slot) return s_c.key[i].has ? s_c.key[i].name : NULL;
    bool open;
    const char *own = lookup(game, kind, slot, &open);
    if (!open) return NULL;
    if (s_c.n >= MAX_KEYS) s_c.n = 0;   // (more than any roster asks for: start over)
    Key *k = &s_c.key[s_c.n++];
    memset(k, 0, sizeof *k);
    k->game = (s16)game, k->kind = (s16)kind, k->slot = (s8)slot, k->has = own != NULL;
    if (own) upper(k->name, sizeof k->name, own);
    return k->has ? k->name : NULL;
}

void costname_call_suffix(s32 slot, char *out, size_t n) { snprintf(out, n, "_c%02d", (int)(slot < 0 ? 0 : slot > 99 ? 99 : slot)); }

s32 costname_icon_costume(s32 game, s32 kind, s32 costume)
{
    // (Ultimate's Miis have one picture per art set, _00: the guest's (claim ult.mii.art-00); their DLC costumes none of their own)
    if (game == MGAME_ULTIMATE && ult_kind_name(kind) && ult_mii_costume_count(ult_kind_name(kind))) return 0;
    if (game == MGAME_SM4SH && sm4sh_kind_name(kind)) {
        s32 folder;
        const char *hat, *label;
        if (sm4sh_mii_costume(sm4sh_kind_name(kind), costume, &folder, &hat, &label) && label) return 0;
    }
    return costume;
}
