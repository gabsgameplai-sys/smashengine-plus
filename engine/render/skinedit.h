// skinedit.h — the skin studio's documents (FRONTEND §3.18 "Skin studio"), game-neutral and CPU-only (library
// rmodel): a fighter's override file (data/skins/<game>/<fighter>.toml, skinlabel.h) as an editable list and its
// writer, an undo history, the *cells* of a fighter's label maps (each UV island's colour clusters) with the label
// each gets under the edits, and the review progress file. Presentation tooling only: nothing here is sim state.
//
// The writer is sparse and normalized: one entry per key (kind, name, island, cluster; the last one written
// wins), ordered broad to narrow (species, [[texture]], [[material]], [[mesh]], [[region]]), then by name, island
// and cluster (a whole island before its clusters). The labeller's rule is "the last matching entry wins", so in
// that order a narrower entry wins over a broader one. The file's leading comment and the comment lines above
// each entry are kept; other comments (inline ones, a comment inside a table) are not.
#pragma once
#include "skinlabel.h"

#define SK_EDIT_COMMENT 192
#define SK_EDIT_HEADER 1024

typedef struct SkEditDoc {
    char header[SK_EDIT_HEADER];   // the leading comment lines, as written ("# ...\n" each); "" none
    bool has_species;
    SkSpecies species;
    s32 n;
    SkOverride o[SK_MAX_OVERRIDES];
    char comment[SK_MAX_OVERRIDES][SK_EDIT_COMMENT];   // the comment lines just above each entry ("" none)
} SkEditDoc;

void sk_edit_init(SkEditDoc *d);
// Parse an override file's text (sk_overrides_parse's format and checks), keeping its comments. 0, or -1 with err.
int sk_edit_parse(SkEditDoc *d, const SkTaxonomy *t, const char *text, char *err, size_t errlen);
// The file for (game, fighter) under sk_skins_dir(): parsed, or an empty document when there is none. False
// (err) when it doesn't parse.
bool sk_edit_load(SkEditDoc *d, const SkTaxonomy *t, const char *game, const char *fighter, char *err, size_t errlen);
// The text (heap; free it): sparse and in the stable order above. `title` names the fighter in the header a
// new file gets ("Donkey Kong"; NULL: none).
char *sk_edit_write(const SkEditDoc *d, const SkTaxonomy *t, const char *title);
// Write it to sk_skins_dir()/<game>/<fighter>.toml (an empty document removes the file). False with err.
bool sk_edit_save(const SkEditDoc *d, const SkTaxonomy *t, const char *game, const char *fighter, const char *title, char *err,
                  size_t errlen);
// Dedupe (the last of each key stays, where it was last written) and sort, as the writer does.
void sk_edit_normalize(SkEditDoc *d);
// The entry for a key (cluster -1: the whole island), -1 none.
s32 sk_edit_find(const SkEditDoc *d, u8 kind, const char *name, s16 island, s16 cluster);
// Set a key's label (label 0 removes it), then normalize. A whole texture takes over the texture's region
// entries, a whole island its clusters' (they are removed). True if the document changed.
bool sk_edit_set(SkEditDoc *d, u8 kind, const char *name, s16 island, s16 cluster, u8 label);
// The species as the files write it ("creature +skin body.fur"). Returns out.
const char *sk_species_format(const SkTaxonomy *t, SkSpecies sp, char *out, size_t n);
bool sk_edit_equal(const SkEditDoc *a, const SkEditDoc *b);

// --- undo -----------------------------------------------------------------------------------------------------
// Snapshots of the document: push after each edit (the first push is the opened state).
#define SK_EDIT_UNDO 256
typedef struct SkEditHistory {
    SkEditDoc *snap[SK_EDIT_UNDO];
    s32 n, cur;                    // snapshots held; the one shown (cur < n)
} SkEditHistory;
void sk_hist_reset(SkEditHistory *h, const SkEditDoc *d);
void sk_hist_push(SkEditHistory *h, const SkEditDoc *d);
bool sk_hist_undo(SkEditHistory *h, SkEditDoc *d);
bool sk_hist_redo(SkEditHistory *h, SkEditDoc *d);
void sk_hist_free(SkEditHistory *h);

// --- cells: a label map's islands x clusters ------------------------------------------------------------------
// A cell is (texture, island, cluster) of a fighter's labels (SkLabels read in full: islands and clusters), the
// unit an override's [[region]] names. Its label under the edits: the labels' own (the region its texels have),
// then every document entry hitting it in order (as the labeller does: a [[mesh]] or [[material]] entry hits an
// island whose texels the mesh's or material's draw covers most).
#define SK_CELL(island, cluster) ((u32)(island) * SK_MAX_CLUSTERS + (u32)(cluster))
typedef struct SkCellTex {
    u32 ncells;                    // (nislands + 1) * SK_MAX_CLUSTERS
    u8 *base;                      // the labels' label (0: no texel)
    u8 *region;                    // the region id it was in
    u32 *area;                     // texels
    u8 *eff;                       // under the edits
    u8 *src;                       // SK_CELL_* where eff came from
    const char **mesh, **mat;      // per island: its dominant draw's names (sk_cells_dominant; NULL unknown)
} SkCellTex;
enum { SK_CELL_AUTO, SK_CELL_SAVED, SK_CELL_EDIT, SK_CELL_STALE };   // the labels' auto label, a saved override, an
                                                                      // entry of the document, a saved override no
                                                                      // longer in it (its auto label: after a relabel)
typedef struct SkCells {
    u32 ntex;
    SkCellTex *t;
} SkCells;
void sk_cells_build(SkCells *c, const SkLabels *l);
// Each island's dominant draw (by covered texels, the last triangle at each texel: the labeller's count) of
// texture k, from the draws sampling it (their UVs). The names are pointers the caller keeps alive.
void sk_cells_dominant(SkCells *c, const SkLabels *l, u32 k, const SkDrawIn *draws, u32 ndraws);
void sk_cells_apply(SkCells *c, const SkLabels *l, const SkEditDoc *d);
void sk_cells_free(SkCells *c);
// The cell at a texel of map k (false outside every island).
bool sk_cell_at(const SkLabels *l, u32 k, u32 x, u32 y, u16 *island, u8 *cluster);

// --- review progress (<skins>/<game>/review.toml) -------------------------------------------------------------
enum { SK_REVIEW_NONE, SK_REVIEW_OK, SK_REVIEW_FIX };
#define SK_REVIEW_MAX 256
typedef struct SkReview {
    s32 n;
    struct { char fighter[32]; u8 state; } e[SK_REVIEW_MAX];
} SkReview;
int sk_review_parse(SkReview *r, const char *text, char *err, size_t errlen);
char *sk_review_write(const SkReview *r, const char *game);
bool sk_review_load(SkReview *r, const char *game);
bool sk_review_save(const SkReview *r, const char *game, char *err, size_t errlen);
u8 sk_review_get(const SkReview *r, const char *fighter);
void sk_review_set(SkReview *r, const char *fighter, u8 state);
