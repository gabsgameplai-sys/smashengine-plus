// asset.c — the asset providers' registry and the lookup-and-draw API (asset.h).
#include "asset.h"

#include <stdio.h>
#include <string.h>

static AssetProvider s_prov[ASSET_PROVIDERS_MAX];
static int s_n;

void asset_register(const AssetProvider *p)
{
    if (!p || p->game < 0 || p->game >= MGAME_COUNT || !p->name) return;
    for (int i = 0; i < s_n; i++)
        if (s_prov[i].game == p->game && !strcmp(s_prov[i].name, p->name)) {
            s_prov[i] = *p;
            return;
        }
    if (s_n < ASSET_PROVIDERS_MAX) s_prov[s_n++] = *p;
}

void asset_unregister_all(void) { s_n = 0; }
int asset_provider_count(void) { return s_n; }
const AssetProvider *asset_provider_at(int slot) { return slot >= 0 && slot < s_n ? &s_prov[slot] : NULL; }

static int prov_count(const AssetProvider *p) { return p->count ? p->count(p->ctx) : 0; }

int asset_count(s32 game)
{
    int n = 0;
    for (int i = 0; i < s_n; i++)
        if (s_prov[i].game == game) n += prov_count(&s_prov[i]);
    return n;
}

bool asset_locate(s32 game, int i, int *slot, int *index)
{
    if (i < 0) return false;
    for (int s = 0; s < s_n; s++) {
        if (s_prov[s].game != game) continue;
        int c = prov_count(&s_prov[s]);
        if (i < c) {
            if (slot) *slot = s;
            if (index) *index = i;
            return true;
        }
        i -= c;
    }
    return false;
}

static bool prov_info(int slot, int index, AssetInfo *out)
{
    const AssetProvider *p = asset_provider_at(slot);
    if (!p || !p->info || index < 0 || index >= prov_count(p)) return false;
    memset(out, 0, sizeof *out);
    out->game = p->game;
    out->evidence = ASSET_EV_UNKNOWN;
    return p->info(p->ctx, index, out);
}

bool asset_info(s32 game, int i, AssetInfo *out)
{
    int slot, index;
    return asset_locate(game, i, &slot, &index) && prov_info(slot, index, out);
}

void asset_make_id(char *out, size_t n, s32 game, const char *source, const char *node)
{
    const char *key = game >= 0 && game < MGAME_COUNT ? kManifestGameKeys[game] : "unknown";
    snprintf(out, n, "%s:%s#%s", key, source ? source : "", node ? node : "");
}

bool asset_parse_id(const char *id, s32 *game, char *source, size_t nsource, char *node, size_t nnode)
{
    if (!id) return false;
    const char *colon = strchr(id, ':'), *hash = colon ? strchr(colon + 1, '#') : NULL;
    if (!colon || !hash || colon == id || hash == colon + 1) return false;
    s32 g = -1;
    for (s32 k = 0; k < MGAME_COUNT; k++)
        if (strlen(kManifestGameKeys[k]) == (size_t)(colon - id) && !strncmp(kManifestGameKeys[k], id, (size_t)(colon - id))) g = k;
    if (g < 0) return false;
    if (game) *game = g;
    if (source && nsource) snprintf(source, nsource, "%.*s", (int)(hash - colon - 1), colon + 1);
    if (node && nnode) snprintf(node, nnode, "%s", hash + 1);
    return true;
}

// A provider may serve thousands of assets: the last few lookups are remembered (ids are stable while a provider's
// count is unchanged).
#define LOOKUP_MEMO 32
static struct { char id[ASSET_ID_MAX]; AssetRef r; int count; } s_memo[LOOKUP_MEMO];
static int s_memo_next;

bool asset_lookup(const char *id, AssetRef *out)
{
    s32 game;
    if (!asset_parse_id(id, &game, NULL, 0, NULL, 0)) return false;
    for (int m = 0; m < LOOKUP_MEMO; m++) {
        if (strcmp(s_memo[m].id, id)) continue;
        const AssetProvider *p = asset_provider_at(s_memo[m].r.slot);
        if (p && prov_count(p) == s_memo[m].count) {
            AssetInfo t;
            if (prov_info(s_memo[m].r.slot, s_memo[m].r.index, &t) && !strcmp(t.id, id)) {
                if (out) *out = s_memo[m].r;
                return true;
            }
        }
        s_memo[m].id[0] = 0;
    }
    for (int s = 0; s < s_n; s++) {
        if (s_prov[s].game != game) continue;
        int c = prov_count(&s_prov[s]);
        for (int i = 0; i < c; i++) {
            AssetInfo t;
            if (!prov_info(s, i, &t) || strcmp(t.id, id)) continue;
            AssetRef r = { (s16)s, i };
            snprintf(s_memo[s_memo_next].id, sizeof s_memo[0].id, "%s", id);
            s_memo[s_memo_next].r = r;
            s_memo[s_memo_next].count = c;
            s_memo_next = (s_memo_next + 1) % LOOKUP_MEMO;
            if (out) *out = r;
            return true;
        }
    }
    return false;
}

bool asset_ref_info(AssetRef r, AssetInfo *out) { return prov_info(r.slot, r.index, out); }

u64 asset_ref_source(AssetRef r)
{
    const AssetProvider *p = asset_provider_at(r.slot);
    return p && p->source ? p->source(p->ctx) : 0;
}

bool asset_ref_draw(AssetRef r, const AssetDraw *d)
{
    const AssetProvider *p = asset_provider_at(r.slot);
    if (!p || !p->load || !p->draw || r.index < 0 || r.index >= prov_count(p)) return false;
    if (!p->load(p->ctx, r.index)) return false;
    p->draw(p->ctx, r.index, d);
    return true;
}

bool asset_draw_id(const char *id, const AssetDraw *d)
{
    AssetRef r;
    return asset_lookup(id, &r) && asset_ref_draw(r, d);
}

void asset_ref_unload(AssetRef r)
{
    const AssetProvider *p = asset_provider_at(r.slot);
    if (p && p->unload && r.index >= 0 && r.index < prov_count(p)) p->unload(p->ctx, r.index);
}

void asset_draw_init(AssetDraw *d, const f32 view[16], const f32 proj[16])
{
    memset(d, 0, sizeof *d);
    if (view) memcpy(d->view, view, sizeof d->view);
    if (proj) memcpy(d->proj, proj, sizeof d->proj);
    d->model[0] = d->model[5] = d->model[10] = d->model[15] = 1.0F;
    d->clip = -1;
    d->light = ASSET_LIGHT_GAME;
}

const char *asset_kind_name(u8 kind)
{
    static const char *const k[ASSET_KIND_COUNT] = { "model", "animated model", "effect", "texture set" };
    return kind < ASSET_KIND_COUNT ? k[kind] : "?";
}

const char *asset_evidence_name(u8 ev)
{
    static const char *const k[ASSET_EV_COUNT] = { "traced", "inferred", "unknown" };
    return ev < ASSET_EV_COUNT ? k[ev] : "?";
}
