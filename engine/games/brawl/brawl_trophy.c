// brawl_trophy.c — see brawl_trophy.h.
#include "brawl_trophy.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_disc.h"
#include "brawl_game.h"
#include "brawl_mdl0.h"

static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }

// ---- the msbin text files --------------------------------------------------------------------------------

typedef struct Msbin {
    u8 *d;
    u32 size, n;
} Msbin;

static void msbin_free(Msbin *m)
{
    free(m->d);
    memset(m, 0, sizeof *m);
}

static bool msbin_open(Msbin *m, const BrawlFs *fs, const char *path)
{
    memset(m, 0, sizeof *m);
    m->d = brawl_fs_read(fs, path, &m->size);
    if (!m->d || m->size < 8) return msbin_free(m), false;
    u32 first = be32(m->d);
    if (first < 4 || first > m->size || (first & 3)) return msbin_free(m), false;
    m->n = first / 4;
    return true;
}

// String i as UTF-8 text in `out` (control codes dropped; a line break becomes a space when `reflow`, else `sep`).
static void msbin_text(const Msbin *m, u32 i, char *out, size_t cap, bool reflow, const char *sep)
{
    out[0] = 0;
    if (i >= m->n) return;
    u32 a = be32(m->d + 4 * i), b = i + 1 < m->n ? be32(m->d + 4 * (i + 1)) : m->size;
    if (a > m->size || b > m->size || b < a) return;
    size_t o = 0;
    for (u32 p = a; p < b && o + 8 < cap; p++) {
        u8 c = m->d[p];
        if (c == 0x12) {   // a colour: 0x12, kind, length, then the colour's bytes
            p += 6;
        } else if (c == 0x13) {
            continue;
        } else if (c == '\n') {
            const char *s = reflow ? " " : sep;
            while (!reflow && o && out[o - 1] == ' ') o--;   // (a series line may end in a space: "Metroid \n")
            if (reflow && o && out[o - 1] == ' ') continue;
            while (*s && o + 8 < cap) out[o++] = *s++;
        } else if (c >= 0x20) {
            out[o++] = (char)c;
        }
    }
    while (o && out[o - 1] == ' ') o--;
    out[o] = 0;
}

// ---- the list --------------------------------------------------------------------------------------------

static BrawlTrophy *s_list;
static int s_count;
static const BrawlFs *s_fs;

static void list_free(void)
{
    for (int i = 0; i < s_count; i++) free(s_list[i].desc);
    free(s_list);
    s_list = NULL;
    s_count = 0;
}

static void list_load(const BrawlFs *fs)
{
    list_free();
    s_fs = fs;
    if (!fs) return;
    u32 size = 0;
    u8 *d = brawl_fs_read(fs, "toy/fig/ty_fig_data_en.dat", &size);
    if (!d) return;
    Msbin names, ext;
    const bool have_names = msbin_open(&names, fs, "toy/fig/ty_fig_name_list_en.msbin");
    const bool have_ext = msbin_open(&ext, fs, "toy/fig/ty_fig_ext_list_en.msbin");
    // the root's data offset: the root table follows the relocation table (8 bytes a root: data offset, name offset)
    const u32 base = 0x20;
    if (size >= 0x40 && be32(d) == size) {
        u32 reloc = be32(d + 4), nreloc = be32(d + 8), nroot = be32(d + 12);
        u64 root_at = (u64)base + reloc + 4ull * nreloc;
        if (nroot >= 1 && root_at + 8 <= size) {
            u32 root = be32(d + root_at);
            u64 rec = (u64)base + root + 4;   // (the root's first word is not a record)
            u32 cap = (reloc > root + 4 ? reloc - root - 4 : 0) / 0x60;
            s_list = calloc(cap ? cap : 1, sizeof *s_list);
            for (u32 k = 0; k < cap && rec + 0x60 <= size; k++, rec += 0x60) {
                u32 pf = be32(d + rec + 4);
                if (pf + base >= size) break;
                const char *fname = (const char *)d + base + pf;
                if (!fname[0] || strnlen(fname, sizeof s_list[0].file) >= sizeof s_list[0].file) break;
                BrawlTrophy *t = &s_list[s_count++];
                snprintf(t->file, sizeof t->file, "%s", fname);
                u32 name = be32(d + rec + 16), series = be32(d + rec + 20), desc = be32(d + rec + 24);
                if (have_names) {
                    msbin_text(&names, name, t->name, sizeof t->name, true, " ");
                    msbin_text(&names, series, t->series, sizeof t->series, false, " / ");
                }
                char buf[1536];
                if (have_ext) msbin_text(&ext, desc, buf, sizeof buf, true, " ");
                else buf[0] = 0;
                t->desc = strdup(buf);
            }
        }
    }
    if (have_names) msbin_free(&names);
    if (have_ext) msbin_free(&ext);
    free(d);
}

int brawl_trophy_count(void)
{
    const BrawlFs *fs = brawl_fs();
    if (fs != s_fs || (fs && !s_list)) list_load(fs);
    return s_count;
}

const BrawlTrophy *brawl_trophy(int index)
{
    return index >= 0 && index < brawl_trophy_count() ? &s_list[index] : NULL;
}

// ---- the models ------------------------------------------------------------------------------------------

bool brawl_trophy_model_load(BrawlArticleModel *m, const char *stem)
{
    memset(m, 0, sizeof *m);
    rm_init(&m->rm);
    const BrawlFs *fs = brawl_fs();
    if (!fs || !stem || strchr(stem, '/') || strchr(stem, '.')) return false;
    char path[96];
    snprintf(path, sizeof path, "toy/fig/%s.brres", stem);
    u32 size = 0;
    u8 *file = brawl_fs_read(fs, path, &size);
    if (!file) return false;
    BrawlBres bres;
    BrawlTexLib *tl = calloc(1, sizeof *tl);
    const char *mname;
    u32 msize;
    const u8 *mdl = NULL;
    bool ok = brawl_bres_open(&bres, file, size);
    if (ok) {
        brawl_texlib_add(tl, &bres);
        mdl = brawl_bres_file(&bres, "3DModels(NW4R)", 0, &mname, &msize);
    }
    char err[96] = "";
    ok = ok && mdl && brawl_mdl_open(&m->mdl, &bres, mdl, msize, err, sizeof err) && brawl_mdl_import(&m->mdl, &m->rm, tl);
    if (ok) {
        u32 nd = m->mdl.ndraws, nb = m->mdl.nbones;
        m->part = malloc(sizeof *m->part * (nd ? nd : 1));
        m->node = malloc(sizeof *m->node * (nd ? nd : 1));
        m->vis_rest = malloc(nb ? nb : 1);
        for (u32 i = 0; i < nd; i++) m->part[i] = (u32)m->mdl.draw[i].part, m->node[i] = m->mdl.draw[i].vis;
        for (u32 i = 0; i < nb; i++) m->vis_rest[i] = (m->mdl.bone[i].flags & 0x100) != 0;
        m->mdl.m = NULL;   // (the MDL0's bytes go with the file)
        memset(&m->mdl.file, 0, sizeof m->mdl.file);
    }
    free(tl);
    free(file);
    if (!ok) {
        brawl_article_model_free(m);
        return false;
    }
    return true;
}
