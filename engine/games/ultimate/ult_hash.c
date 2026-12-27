// ult_hash.c — see ult_hash.h.
#include "ult_hash.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static u32 s_crc_table[256];

static void crc_init(void)
{
    if (s_crc_table[1]) return;
    for (u32 i = 0; i < 256; i++) {
        u32 c = i;
        for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        s_crc_table[i] = c;
    }
}

u32 ult_crc32(const void *p, size_t n)
{
    crc_init();
    const u8 *b = p;
    u32 c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) c = s_crc_table[(c ^ b[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

u64 ult_hash40_n(const char *s, size_t n) { return (u64)(n & 0xFF) << 32 | ult_crc32(s, n); }
u64 ult_hash40(const char *s) { return ult_hash40_n(s, strlen(s)); }

u64 ult_hash40_append(u64 h, const char *suffix)
{
    crc_init();
    u32 c = (u32)h ^ 0xFFFFFFFFu;   // (CRC-32 continues from the finished value of the prefix)
    size_t n = strlen(suffix);
    for (size_t i = 0; i < n; i++) c = s_crc_table[(c ^ (u8)suffix[i]) & 0xFF] ^ (c >> 8);
    return (u64)((ult_hash40_len(h) + n) & 0xFF) << 32 | (c ^ 0xFFFFFFFFu);
}

// --- labels: open addressing on the 40-bit hash ------------------------------------------------

typedef struct Slot { u64 h; char *s; } Slot;

struct UltLabels {
    Slot *slot;
    u32 cap, n;
    bool sealed;              // the lists are in: what is added from now on goes to `learned`
    struct UltLabels *learned;
};

UltLabels *ult_labels_new(void)
{
    UltLabels *l = calloc(1, sizeof *l);
    l->cap = 1u << 16;
    l->slot = calloc(l->cap, sizeof *l->slot);
    return l;
}

void ult_labels_free(UltLabels *l)
{
    if (!l) return;
    ult_labels_free(l->learned);
    for (u32 i = 0; i < l->cap; i++) free(l->slot[i].s);
    free(l->slot);
    free(l);
}

static u32 mix(u64 h) { h ^= h >> 29; h *= 0xBF58476D1CE4E5B9ull; h ^= h >> 32; return (u32)h; }

static Slot *find(const UltLabels *l, u64 h)
{
    for (u32 i = mix(h) & (l->cap - 1);; i = (i + 1) & (l->cap - 1))
        if (!l->slot[i].s || l->slot[i].h == h) return &l->slot[i];
}

static void grow(UltLabels *l)
{
    Slot *old = l->slot;
    u32 oc = l->cap;
    l->cap *= 2;
    l->slot = calloc(l->cap, sizeof *l->slot);
    for (u32 i = 0; i < oc; i++)
        if (old[i].s) *find(l, old[i].h) = old[i];
    free(old);
}

static void put(UltLabels *l, u64 h, const char *s, size_t n)
{
    if (l->sealed) {   // (a name learned at run time: kept apart, so ult_label_base answers the same whatever was loaded before)
        if (find(l, h)->s) return;
        if (!l->learned) l->learned = ult_labels_new();
        l = l->learned;
    }
    if ((l->n + 1) * 2 > l->cap) grow(l);
    Slot *sl = find(l, h);
    if (sl->s) return;
    sl->h = h;
    sl->s = malloc(n + 1);
    memcpy(sl->s, s, n);
    sl->s[n] = 0;
    l->n++;
}

u64 ult_labels_add(UltLabels *l, const char *s)
{
    size_t n = strlen(s);
    u64 h = ult_hash40_n(s, n);
    put(l, h, s, n);
    return h;
}

void ult_labels_put(UltLabels *l, u64 key, const char *s) { put(l, key, s, strlen(s)); }

static char *slurp(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)n + 1);
    if (fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); fclose(f); return NULL; }
    fclose(f);
    b[n] = 0;
    *len = (size_t)n;
    return b;
}

int ult_labels_load_csv(UltLabels *l, const char *path)
{
    size_t len;
    char *b = slurp(path, &len);
    if (!b) return -1;
    return ult_labels_parse_csv(l, b);
}

int ult_labels_parse_csv(UltLabels *l, char *b)
{
    int added = 0;
    for (char *line = b; line && *line;) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        char *comma = strchr(line, ',');
        if (comma) {
            char *lab = comma + 1;
            size_t n = strlen(lab);
            while (n && (lab[n - 1] == '\r' || lab[n - 1] == ' ')) n--;
            u64 want = strtoull(line, NULL, 16);
            if (n && ult_hash40_n(lab, n) == want) put(l, want, lab, n), added++;
        }
        line = nl ? nl + 1 : NULL;
    }
    free(b);
    return added;
}

int ult_labels_load_lines(UltLabels *l, const char *path)
{
    size_t len;
    char *b = slurp(path, &len);
    if (!b) return -1;
    return ult_labels_parse_lines(l, b);
}

int ult_labels_parse_lines(UltLabels *l, char *b)
{
    int added = 0;
    for (char *line = b; line && *line;) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        size_t n = strlen(line);
        while (n && line[n - 1] == '\r') n--;
        if (n) put(l, ult_hash40_n(line, n), line, n), added++;
        line = nl ? nl + 1 : NULL;
    }
    free(b);
    return added;
}

int ult_labels_load_dir(UltLabels *l, const char *dir)
{
    char p[1024];
    int total = 0, k;
    snprintf(p, sizeof p, "%s/ParamLabels.csv", dir);
    if ((k = ult_labels_load_csv(l, p)) > 0) total += k;
    snprintf(p, sizeof p, "%s/Hashes", dir);
    if ((k = ult_labels_load_lines(l, p)) > 0) total += k;
    return total;
}

const char *ult_label(const UltLabels *l, u64 h)
{
    if (!l) return NULL;
    const char *s = find(l, h)->s;
    return s ? s : l->learned ? find(l->learned, h)->s : NULL;
}

const char *ult_label_base(const UltLabels *l, u64 h) { return l ? find(l, h)->s : NULL; }

void ult_labels_seal(UltLabels *l) { l->sealed = true; }

const char *ult_label_or_hex(const UltLabels *l, u64 h, char *buf, size_t n)
{
    const char *s = ult_label(l, h);
    if (s) return s;
    snprintf(buf, n, "0x%010llx", (unsigned long long)h);
    return buf;
}

u32 ult_labels_count(const UltLabels *l) { return l ? l->n + (l->learned ? l->learned->n : 0) : 0; }
