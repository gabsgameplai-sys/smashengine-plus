// suitedit.h — data/suits/<game>.toml and data/suits/sets.toml rewritten in place (the prop studio's suit, FRONTEND.md "The prop studio";
// data/suits/README.md). suitfile_save (suit.h) writes a whole file in its own format, which the batch (--suit-auto) wants; the prop
// studio edits one block at a time and must leave the rest as the player wrote it. A file here is its head and its blocks as text
// ([header] to the next header, its trailing blank lines too): put rewrites only the lines of a block whose text changes between the
// values it had and the new ones (a line replaced where it is, taken out when the block has nothing more to say, a new one in the keys'
// order), keeps its comments (the batch's notes), its other lines and every other block byte for byte. A file put back unedited is the
// same bytes. Presentation tooling only: nothing here reaches the sim, a snapshot or netplay. Pure C.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "suit.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SuitText SuitText;

SuitText *suittext_parse(const char *text);   // never NULL
SuitText *suittext_load(const char *path);    // a missing file: empty
void suittext_free(SuitText *t);
char *suittext_text(const SuitText *t);       // malloc'd
bool suittext_save(const SuitText *t, const char *path);   // through a temporary file
int suittext_count(const SuitText *t);
const char *suittext_key(const SuitText *t, int i);       // the header's name: "mario", "mario.c03", "set.tux", "tuning"
bool suittext_has(const SuitText *t, const char *key);
void suittext_remove(SuitText *t, const char *key);       // the block taken out (with its trailing blank lines)

// <game>.toml. suittext_entry: the block's own values (as suitfile_load reads them; false: no block). suittext_resolve: a costume's entry
// as used (suitfile_resolve over the text). suittext_put_entry: the block fighter[.costume] set to `now`: each key whose line (suit.h
// suit_entry_line) differs between `was` and `now` rewritten. `was` NULL: every key (a new block; a missing block is made after the
// fighter's last block, else at the end), a costume block leaving out the keys it inherits from `base` (the fighter's resolved entry) with
// the same line.
bool suittext_entry(const SuitText *t, const char *fighter, const char *costume, SuitEntry *out);
bool suittext_resolve(const SuitText *t, const char *fighter, const char *costume, SuitEntry *out, bool *own);
void suittext_put_entry(SuitText *t, const char *fighter, const char *costume, const SuitEntry *was, const SuitEntry *now, const SuitEntry *base);

// sets.toml: [set.NAME]'s slots and colour (a colour of SUIT_COLOR_DEFAULT is left unsaid), and [tuning]'s knobs (a default left unsaid;
// the table made at the end of the file when it is first needed).
void suittext_put_set(SuitText *t, const SuitSet *was, const SuitSet *now);
void suittext_put_tuning(SuitText *t, const SuitTuning *was, const SuitTuning *now);
void suit_set_line(const SuitSet *s, const char *key, char *out, size_t n);   // a set's key ("shirt_front", ..., "color"): "" when unsaid

#ifdef __cplusplus
}
#endif
