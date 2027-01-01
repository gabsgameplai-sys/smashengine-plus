// brawl_files.c — see brawl_files.h.
#include "brawl_files.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Keep the candidate BRRES with the most CHR0s: Fit<Name>MotionEtc.pac's Etc half also holds a
// small AnmChr folder (article animations such as Fox's blaster).
static void consider(BrawlMotionFile *m, const u8 *b, u32 sz, u8 *owned, BrawlArc *parent, int *best)
{
    BrawlBres br;
    int n = (!memcmp(b, "bres", 4) && brawl_bres_open(&br, b, sz)) ? brawl_bres_count(&br, "AnmChr(NW4R)") : 0;
    if (n > *best) {
        *best = n;
        free(m->inner_owned);
        brawl_arc_free(&m->inner);
        m->bres = br;
        m->inner_owned = owned;
        if (parent) m->inner = *parent;
        return;
    }
    free(owned);
    if (parent) brawl_arc_free(parent);
}

bool brawl_motion_open(const BrawlFs *fs, const BrawlFighterFiles *ff, BrawlMotionFile *m)
{
    memset(m, 0, sizeof *m);
    const char *dir = ff->motion_dir ? ff->motion_dir : ff->dir;
    snprintf(m->path, sizeof m->path, "fighter/%s/%s", dir, ff->motion);
    u32 n;
    m->file = brawl_fs_read(fs, m->path, &n);
    if (!m->file || !brawl_arc_parse(m->file, n, &m->outer)) { brawl_motion_close(m); return false; }
    // The BRRES is a direct child, or sits in a nested ARC (Fit<Name>Motion inside MotionEtc).
    int best = 0;
    for (u32 i = 0; i < m->outer.nchildren; i++) {
        u8 *owned;
        u32 sz;
        const u8 *b = brawl_arc_child_bytes(&m->outer, i, &sz, &owned);
        if (!b) continue;
        if (!memcmp(b, "ARC", 4)) {
            BrawlArc in;
            if (brawl_arc_parse(b, sz, &in)) {
                for (u32 j = 0; j < in.nchildren; j++) {
                    u8 *o2;
                    u32 s2;
                    const u8 *b2 = brawl_arc_child_bytes(&in, j, &s2, &o2);
                    if (!b2) continue;
                    // The candidate points into `in`'s buffer: hand `in` over with it.
                    BrawlArc keep = in;
                    int before = best;
                    consider(m, b2, s2, o2, NULL, &best);
                    if (best != before && !o2) {
                        brawl_arc_free(&m->inner);
                        m->inner = keep;
                        memset(&in, 0, sizeof in);
                        break;
                    }
                }
                brawl_arc_free(&in);
            }
            free(owned);
            continue;
        }
        consider(m, b, sz, owned, NULL, &best);
    }
    if (best == 0) { brawl_motion_close(m); return false; }
    return true;
}

void brawl_motion_close(BrawlMotionFile *m)
{
    brawl_arc_free(&m->inner);
    brawl_arc_free(&m->outer);
    free(m->inner_owned);
    free(m->file);
    memset(m, 0, sizeof *m);
}

const u8 *brawl_motion_chr0(const BrawlMotionFile *m, const char *anim, u32 *size)
{
    return anim && anim[0] ? brawl_bres_find(&m->bres, "AnmChr(NW4R)", anim, size) : NULL;
}

// The skeleton of a costume file's model: the first model-data child's first MDL0, or with `main` the renderer's
// choice (brawl_model.c: type 2, group 0, index 0; index 10 is the shadow model, which edited files may put first).
static bool skeleton_from_file(const BrawlFs *fs, const char *path, BrawlSkeleton *out, bool main)
{
    u32 n;
    u8 *f = brawl_fs_read(fs, path, &n);
    if (!f) return false;
    BrawlArc a;
    bool ok = false;
    if (brawl_arc_parse(f, n, &a)) {
        for (int pass = main ? 0 : 1; pass < 2 && !ok; pass++)
            for (u32 i = 0; i < a.nchildren && !ok; i++) {
                if (a.child[i].type != 2) continue;   // model data
                if (pass == 0 && (a.child[i].group != 0 || a.child[i].index != 0)) continue;
                u8 *owned;
                u32 sz;
                const u8 *bytes = brawl_arc_child_bytes(&a, i, &sz, &owned);
                BrawlBres br;
                if (bytes && brawl_bres_open(&br, bytes, sz)) ok = brawl_skeleton_load(&br, NULL, out);
                free(owned);
            }
        brawl_arc_free(&a);
    }
    free(f);
    return ok;
}

bool brawl_fighter_skeleton(const BrawlFs *fs, const BrawlFighterFiles *ff, BrawlSkeleton *out, char *path,
                            size_t pathlen)
{
    static const char *const ext[2] = { "pac", "pcs" };
    for (int e = 0; e < 2; e++) {
        snprintf(path, pathlen, "fighter/%s/Fit%s00.%s", ff->dir, ff->pac, ext[e]);
        if (skeleton_from_file(fs, path, out, false)) return true;
    }
    return false;
}

static bool name_is_etc(const char *s)
{
    size_t n = strlen(s);
    return n >= 3 && (s[n - 3] == 'E' || s[n - 3] == 'e') && (s[n - 2] == 't' || s[n - 2] == 'T') && (s[n - 1] == 'c' || s[n - 1] == 'C');
}

const BrawlFs *brawl_fs(void);

bool brawl_fighter_available(const BrawlFighterFiles *ff)
{
    if (!ff) return false;
    if (!ff->mod) return true;
    const BrawlFs *fs = brawl_fs();
    if (!fs) return false;
    char path[160];
    snprintf(path, sizeof path, "fighter/%s/Fit%s.pac", ff->dir, ff->pac);
    return brawl_fs_exists(fs, path);
}

// The Etc ARC: Fit<Name>MotionEtc.pac's child named Fit<Pac>Etc (the files of every article), or the
// standalone Fit<Pac>Etc.pac / Fit<Pac>Etc00.pac (mod packs split the Etc half per costume, and the
// file's internal ARC name may still be the base character's).
static bool etc_open(const BrawlFs *fs, const BrawlFighterFiles *ff, BrawlArtFiles *o)
{
    const char *dir = ff->motion_dir ? ff->motion_dir : ff->dir;
    char path[256];
    snprintf(path, sizeof path, "fighter/%s/%s", dir, ff->motion);
    u32 n;
    o->file = brawl_fs_read(fs, path, &n);
    if (o->file && brawl_arc_parse(o->file, n, &o->outer)) {
        char want[64];
        snprintf(want, sizeof want, "Fit%sEtc", ff->pac);
        // First the exact name (the vanilla layout), then any nested ARC whose name is an Etc archive.
        for (int pass = 0; pass < 2; pass++) {
            for (u32 i = 0; i < o->outer.nchildren; i++) {
                u32 sz;
                u8 *owned;
                const u8 *b = brawl_arc_child_bytes(&o->outer, i, &sz, &owned);
                if (b && !memcmp(b, "ARC", 4) && brawl_arc_parse(b, sz, &o->etc)) {
                    bool ok = pass == 0 ? !strcmp(o->etc.name, want) : name_is_etc(o->etc.name);
                    if (ok) {
                        o->etc_owned = owned;
                        return true;
                    }
                    brawl_arc_free(&o->etc);
                }
                free(owned);
            }
        }
    }
    brawl_arc_free(&o->outer);
    free(o->file);
    o->file = NULL;
    static const char *const kEtc[2] = { "Fit%sEtc.pac", "Fit%sEtc00.pac" };
    for (int k = 0; k < 2; k++) {
        snprintf(path, sizeof path, "fighter/%s/", dir);
        size_t at = strlen(path);
        snprintf(path + at, sizeof path - at, kEtc[k], ff->pac);
        o->file = brawl_fs_read(fs, path, &n);
        if (o->file && brawl_arc_parse(o->file, n, &o->etc)) return true;
        free(o->file);
        o->file = NULL;
    }
    return false;
}

bool brawl_etc_open(const BrawlFs *fs, const BrawlFighterFiles *ff, BrawlArtFiles *o)
{
    memset(o, 0, sizeof *o);
    if (!etc_open(fs, ff, o)) {
        brawl_art_files_close(o);
        return false;
    }
    return true;
}

bool brawl_art_files_open(const BrawlFs *fs, const BrawlFighterFiles *ff, int group, BrawlArtFiles *o)
{
    memset(o, 0, sizeof *o);
    // (group | (n + 1) << 8: the group's n-th model, for a group that holds several: Zero Suit Samus's armor pieces)
    int nth = group >> 8 ? (group >> 8) - 1 : -1;
    if (group >= 0) group &= 255;
    // (BRAWL_ART_GROUP_ITEM: an item's model and motions, item/<name>/Itm<Name>Brres.pac, one group 0: Link's Remote Bomb. ref: brawltool arc)
    bool flower = group == BRAWL_ART_GROUP_FLOWER;
    bool item2 = group == BRAWL_ART_GROUP_ITEM2;
    const char *own = group == BRAWL_ART_GROUP_ITEM_SATURN ? "ItmDoseisanBrres" : group == BRAWL_ART_GROUP_ITEM_BOMBHEI ? "ItmBombheiBrres" : group == BRAWL_ART_GROUP_ITEM_SWORD ? "ItmBeamSwordBrres" :
                      group == BRAWL_ART_GROUP_ITEM_FOOD ? "ItmTabemonoBrres" : NULL;
    bool item = group == BRAWL_ART_GROUP_ITEM || flower || item2 || own;
    if (item) {
        char path[128];
        u32 n;
        const char *common = own ? own : flower ? "ItmRipStickFlowerBrres" : !strcmp(ff->dir, "toonlink") ? "ItmToonLinkBombBrres" : !strcmp(ff->dir, "peach") ? "ItmPeachDaikonBrres" : !strcmp(ff->dir, "snake") ? (item2 ? "ItmSnakeGrenadeBrres" : "ItmCBoxBrres") : !strcmp(ff->dir, "diddy") ? (item2 ? "ItmBananaBrres" : "ItmDiddyPeanutsBrres") : NULL;
        if (common) {
            // (Toon Link's bomb, Peach's turnip and Snake's cardboard box (ItmCBoxBrres, itKind 83: its Etc group 4 is the up smash's launcher, which is what the box was drawn as) have no item folder of their own: they are children of item/ItmCommonBrres.pac)
            o->file = brawl_fs_read(fs, "item/ItmCommonBrres.pac", &n);
            group = -1;
            if (o->file && brawl_arc_parse(o->file, n, &o->outer)) {
                for (u32 i = 0; i < o->outer.nchildren && group < 0; i++) {
                    u32 sz;
                    u8 *owned;
                    const u8 *b = brawl_arc_child_bytes(&o->outer, i, &sz, &owned);
                    if (b && !memcmp(b, "ARC", 4) && brawl_arc_parse(b, sz, &o->etc)) {
                        if (!strcmp(o->etc.name, common)) o->etc_owned = owned, group = 0;
                        else brawl_arc_free(&o->etc), free(owned);
                    } else free(owned);
                }
            }
        } else {
            snprintf(path, sizeof path, "item/%sbomb/Itm%sBombBrres.pac", ff->dir, !strcmp(ff->dir, "link") ? "Link" : "?");
            o->file = brawl_fs_read(fs, path, &n);
            if (!o->file || !brawl_arc_parse(o->file, n, &o->etc)) group = -1;
            else group = 0;
        }
    }
    if (group < 0 || (!item && !etc_open(fs, ff, o))) {
        brawl_art_files_close(o);
        return false;
    }
    u32 nanim = 0;
    for (u32 i = 0; i < o->etc.nchildren; i++)
        if (o->etc.child[i].group == group && o->etc.child[i].type == 4) nanim++;
    for (u32 i = 0; i < o->etc.nchildren; i++) {
        const BrawlArcChild *ch = &o->etc.child[i];
        if (ch->group != group || (ch->type != 2 && ch->type != 4)) continue;
        bool model = ch->type == 2;
        if (model && nth >= 0 && ch->index != nth) continue;
        // (a group of several animation files: each is one motion kind's, by its index)
        if (!model && nanim > 1 && ch->index >= 0 && ch->index < BRAWL_ART_ANIMS && !o->have_anims[ch->index]) {
            u32 sz;
            u8 *owned;
            const u8 *b = brawl_arc_child_bytes(&o->etc, i, &sz, &owned);
            BrawlBres br;
            if (b && brawl_bres_open(&br, b, sz)) o->anims[ch->index] = br, o->anims_owned[ch->index] = owned, o->have_anims[ch->index] = true;
            else free(owned);
        }
        if (model ? o->have_model : o->have_anim) continue;
        u32 sz;
        u8 *owned;
        const u8 *b = brawl_arc_child_bytes(&o->etc, i, &sz, &owned);
        BrawlBres br;
        if (!b || !brawl_bres_open(&br, b, sz)) {
            free(owned);
            continue;
        }
        if (model) o->model = br, o->model_owned = owned, o->have_model = true;
        else o->anim = br, o->anim_owned = owned, o->have_anim = true;
    }
    return o->have_model;
}

bool brawl_art_files_open_costume(const BrawlFs *fs, const BrawlFighterFiles *ff, int group, BrawlArtFiles *o)
{
    memset(o, 0, sizeof *o);
    char path[256];
    snprintf(path, sizeof path, "fighter/%s/Fit%s00.pac", ff->dir, ff->pac);
    u32 n;
    // (group | (n + 1) << 8: the group's n-th model, for a group that holds several: Mr. Game & Watch's attack props, group 6)
    int nth = group >> 8 ? (group >> 8) - 1 : -1;
    if (group >= 0) group &= 255;
    o->file = brawl_fs_read(fs, path, &n);
    if (group < 0 || group > 255 || !o->file || !brawl_arc_parse(o->file, n, &o->etc)) {
        brawl_art_files_close(o);
        return false;
    }
    for (u32 i = 0; i < o->etc.nchildren; i++) {
        const BrawlArcChild *ch = &o->etc.child[i];
        if (ch->group != group || (ch->type != 2 && ch->type != 4)) continue;
        bool model = ch->type == 2;
        if (model && nth >= 0 && ch->index != nth) continue;
        if (model ? o->have_model : (ch->index < 0 || ch->index >= BRAWL_ART_ANIMS || o->have_anims[ch->index])) continue;   // (King Dedede's Jet Hammer has 14 motion files)
        u32 sz;
        u8 *owned;
        const u8 *b = brawl_arc_child_bytes(&o->etc, i, &sz, &owned);
        BrawlBres br;
        if (!b || !brawl_bres_open(&br, b, sz)) {
            free(owned);
            continue;
        }
        if (model) o->model = br, o->model_owned = owned, o->have_model = true;
        else o->anims[ch->index] = br, o->anims_owned[ch->index] = owned, o->have_anims[ch->index] = true;
    }
    if (!o->have_model) {
        brawl_art_files_close(o);
        return false;
    }
    return true;
}

void brawl_art_files_close(BrawlArtFiles *o)
{
    brawl_arc_free(&o->etc);
    brawl_arc_free(&o->outer);
    free(o->etc_owned);
    free(o->model_owned);
    free(o->anim_owned);
    for (int i = 0; i < BRAWL_ART_ANIMS; i++) free(o->anims_owned[i]);
    free(o->file);
    memset(o, 0, sizeof *o);
}

