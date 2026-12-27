// au_label.c — see au_label.h. Presentation only: reads the World between steps (never writes it), never sim code.
#include "au_label.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_path.h"
#include "sm_sim.h"
#include "sm_world.h"

const char *const kAuLabelNames[AU_LABEL_COUNT] = {
    "none", "other",
    "hit_small", "hit_big", "shield_hit", "shield_break", "clank", "item_hit", "explosion",
    "charge", "fire", "swing", "projectile",
    "step", "land", "jump", "dodge", "ledge",
    "ko", "final_smash", "hit_extra",
    "voice", "voice_attack", "voice_hurt", "voice_ko", "voice_taunt", "narrator", "crowd",
    "stage", "item", "ui",
};
const char *const kAuElementNames[AU_EL_COUNT] = { "none", "physical", "slash", "fire", "electric", "ice", "water", "magic", "wind", "grass", "explosive" };
const char *const kAuHowNames[AU_HOW_COUNT] = { "none", "override", "hint", "cause", "name", "loudness", "other" };
const char *const kAuGroupNames[AU_GRP_COUNT] = { "-", "move", "jump", "land", "dodge", "ledge", "guard", "guard_hit", "shield_break", "attack",
                                                  "smash", "charge", "special", "throw", "damage", "dead", "taunt", "item", "final", "entry" };

s32 au_label_parse(const char *s)
{
    if (!s) return -1;
    if (!strcmp(s, "small")) return AU_LABEL_HIT_SMALL;
    if (!strcmp(s, "big")) return AU_LABEL_HIT_BIG;
    for (s32 i = 0; i < AU_LABEL_COUNT; i++)
        if (!strcmp(s, kAuLabelNames[i])) return i;
    return -1;
}

s32 au_element_parse(const char *s)
{
    if (!s) return -1;
    if (!strcmp(s, "dark") || !strcmp(s, "psi") || !strcmp(s, "aura")) return AU_EL_MAGIC;
    if (!strcmp(s, "normal") || !strcmp(s, "blunt")) return AU_EL_PHYSICAL;
    if (!strcmp(s, "flower")) return AU_EL_GRASS;
    for (s32 i = 0; i < AU_EL_COUNT; i++)
        if (!strcmp(s, kAuElementNames[i])) return i;
    return -1;
}

bool au_element_is_magic(u8 e)
{
    return e == AU_EL_FIRE || e == AU_EL_ELECTRIC || e == AU_EL_ICE || e == AU_EL_WATER || e == AU_EL_MAGIC || e == AU_EL_WIND || e == AU_EL_GRASS;
}

// --- the cause, from the World ---------------------------------------------------------------------------------------------

static bool first_hitbox(const Entity *e, const Hitbox **out)
{
    for (u32 k = 0; k < SM_HITBOXES; k++)
        if (e->hit.hb[k].state != SM_HB_OFF) {
            *out = &e->hit.hb[k];
            return true;
        }
    return false;
}

// The hitbox slot an entity used last (its fields stay after it goes off): a swing's whoosh comes before its hitbox, and the move
// before it is most often of the same kind (a sword fighter's, a fire fighter's)
static bool last_hitbox(const Entity *e, const Hitbox **out)
{
    for (u32 k = 0; k < SM_HITBOXES; k++) {
        const Hitbox *h = &e->hit.hb[k];
        if (h->element || (h->sound & 0x3FFu) || h->game || h->damage > 0.0F) {
            *out = h;
            return true;
        }
    }
    return false;
}

static s32 owner_index(const Entity *e)
{
    return e->link.owner == SM_NO_ENTITY ? -1 : (s32)((u32)e->link.owner & 0xFFu);   // (entity_handle: the slot below the generation)
}

bool au_cause_from_world(const World *w, const SimEvent *ev, AuCauseRaw *o)
{
    memset(o, 0, sizeof *o);
    o->contact = 0xFF;
    o->state = o->fstate = o->astate = -1;
    o->kb = o->dmg = -1.0F;
    if (!w || ev->entity < 0 || ev->entity >= w->nentities) return false;
    const Entity *e = &w->entities[ev->entity];
    switch (e->kind) {
    case SM_KIND_FIGHTER: case SM_KIND_DORMANT: o->owner = AU_OWNER_FIGHTER; break;
    case SM_KIND_ARTICLE: o->owner = AU_OWNER_ARTICLE; break;
    case SM_KIND_ITEM: o->owner = AU_OWNER_ITEM; break;
    case SM_KIND_STAGE: o->owner = AU_OWNER_STAGE; break;
    default: return false;
    }
    o->state = e->sm.id;
    o->frame = e->sm.frame;
    const Entity *f = NULL;
    if (o->owner == AU_OWNER_FIGHTER) f = e;
    else
        for (s32 hop = 0, i = owner_index(e); hop < 4 && i >= 0 && i < w->nentities; hop++) {
            const Entity *x = &w->entities[i];
            if (x->kind == SM_KIND_FIGHTER || x->kind == SM_KIND_DORMANT) {
                f = x;
                break;
            }
            i = owner_index(x);
        }
    if (f) {
        o->fstate = f->sm.id;
        o->fframe = f->sm.frame;
    }
    const Hitbox *hb = NULL;
    if (first_hitbox(e, &hb) || (f && f != e && first_hitbox(f, &hb)) || last_hitbox(e, &hb) || (f && f != e && last_hitbox(f, &hb))) {
        o->has_el = 1;
        o->el = hb->element, o->el_sound = hb->sound, o->el_game = hb->game;
        o->el_gid = (u16)(hb >= e->hit.hb && hb < e->hit.hb + SM_HITBOXES ? e->game : f->game);
    }
    // an article of this fighter that has just appeared (a shot's release)
    if (f == e)
        for (s32 i = 0; i < w->nentities && !o->young; i++) {
            const Entity *x = &w->entities[i];
            if ((x->kind == SM_KIND_ARTICLE || x->kind == SM_KIND_ITEM) && owner_index(x) == ev->entity && x->sm.frame <= 1 && !x->link.freed) o->young = 1;
        }
    // this tick's contact that involves the entity: the attacker's hitbox, the knockback the victim took
    const s32 me = ev->entity;
    for (u32 k = 0; k < w->hitlog.n && k < SM_HIT_EVENTS; k++) {
        const HitEvent *h = &w->hitlog.ev[k];
        if (h->attacker != me && h->victim != me && h->owner != me) continue;
        if (SM_HEV_IS_CONTACT(h->kind) && h->kind != SM_HEV_GRAB && o->contact == 0xFF) {
            o->contact = h->kind;
            o->dmg = h->damage;
            if (h->attacker >= 0 && h->attacker < w->nentities && h->hitbox >= 0 && h->hitbox < SM_HITBOXES) {
                const Hitbox *x = &w->entities[h->attacker].hit.hb[h->hitbox];
                o->has_hit = 1;
                o->hit_el = x->element, o->hit_sound = x->sound, o->hit_game = x->game;
                o->hit_gid = w->entities[h->attacker].game;
                const Entity *a = &w->entities[h->attacker];
                for (s32 hop = 0; hop < 4 && a && a->kind != SM_KIND_FIGHTER && a->kind != SM_KIND_DORMANT; hop++) {
                    const s32 i = owner_index(a);
                    a = i >= 0 && i < w->nentities ? &w->entities[i] : NULL;
                }
                if (a && (a->kind == SM_KIND_FIGHTER || a->kind == SM_KIND_DORMANT)) o->astate = a->sm.id;
            }
        } else if (h->kind == SM_HEV_DAMAGE && o->kb < 0.0F) {
            o->kb = h->knockback;
        }
    }
    return true;
}

static const World *s_world;
static bool (*s_src)(void *, const SimEvent *, AuCauseRaw *);
static void *s_src_user;

static bool world_src(void *u, const SimEvent *ev, AuCauseRaw *o)
{
    (void)u;
    return au_cause_from_world(s_world, ev, o);
}

void au_label_set_world(const World *w)
{
    s_world = w;
    s_src = w ? world_src : NULL;
    s_src_user = NULL;
}

void au_label_set_source(bool (*fn)(void *, const SimEvent *, AuCauseRaw *), void *user)
{
    s_world = NULL;
    s_src = fn;
    s_src_user = user;
}

// The element an entity's state had when its hitboxes were last seen out (a swing's whoosh comes before its hitbox)
static struct { u8 used, el; s32 fstate; } s_memo[SM_MAX_ENTITIES];

void au_cause_hint(AuCause *c, const AuLabelMap *map, u8 hint, u32 id)
{
    memset(c, 0, sizeof *c);
    c->map = map;
    c->hint = hint;
    c->id = id;
    c->level = -1;
    c->kb = 0xFFFF;
}

void au_cause_take(AuCause *c, const AuLabelMap *map, const SimEvent *ev, u8 hint, u32 id, s32 level, u32 nlevels, s32 hit_type)
{
    au_cause_hint(c, map, hint, id);
    c->level = (s8)(level >= 0 && level < 8 ? level : -1);
    c->nlevels = (u8)nlevels;
    AuCauseRaw r;
    if (map && map->hit_element && hit_type >= 0) c->element = map->hit_element(hit_type);
    if (!s_src || !s_src(s_src_user, ev, &r)) return;
    c->flags |= AU_CF_CAUSE;
    c->owner = r.owner;
    c->contact = r.contact;
    if (r.kb >= 0.0F) c->kb = (u16)(r.kb > 65000.0F ? 65000.0F : r.kb);
    c->fframe = (u16)(r.fframe > 0xFFFF ? 0xFFFF : r.fframe);
    if (r.young) c->flags |= AU_CF_YOUNG;
    if (r.owner == AU_OWNER_ARTICLE && r.frame <= 1) c->flags |= AU_CF_ART_YOUNG;
    if (map && map->group && r.fstate >= 0) c->group = map->group(r.fstate);
    if (map && map->group && r.astate >= 0 && r.hit_gid == map->gid) c->agroup = map->group(r.astate);
    if (!map || !map->element) return;
    u8 el = AU_EL_NONE;
    if (hint == AU_HINT_HIT || hint == AU_LABEL_HIT_SMALL || hint == AU_LABEL_HIT_BIG) {
        if (r.has_hit && r.hit_gid == map->gid) el = map->element(r.hit_el, r.hit_sound, r.hit_game);
        if (el != AU_EL_NONE && !(el == AU_EL_PHYSICAL && c->element != AU_EL_NONE)) c->element = el;   // (a sound type that says more than "normal" stays)
        return;
    }
    const s32 ent = ev->entity;
    if (r.has_el && r.el_gid == map->gid) el = map->element(r.el, r.el_sound, r.el_game);
    if (ent >= 0 && ent < SM_MAX_ENTITIES) {
        if (el != AU_EL_NONE) s_memo[ent].used = 1, s_memo[ent].el = el, s_memo[ent].fstate = r.fstate;
        else if (s_memo[ent].used && s_memo[ent].fstate == r.fstate) el = s_memo[ent].el;
    }
    if (el != AU_EL_NONE) c->element = el;
}

// --- loudness ---------------------------------------------------------------------------------------------------------------

f32 au_label_measure(const AuPcm *pcm, f32 *peak)
{
    if (peak) *peak = 0.0F;
    if (!pcm || !pcm->data || !pcm->frames || !pcm->channels) return -100.0F;
    u32 n = pcm->rate ? pcm->rate * 3 / 20 : 4800;   // 150 ms
    if (n > pcm->frames) n = pcm->frames;
    const u32 ch = pcm->channels;
    f64 e = 0.0;
    s32 pk = 0;
    for (u32 i = 0; i < n * ch; i++) {
        const s32 x = pcm->data[i];
        e += (f64)x * x;
        const s32 ax = x < 0 ? -x : x;
        if (ax > pk) pk = ax;
    }
    if (peak) *peak = (f32)pk / 32768.0F;
    const f64 rms = sqrt(e / (f64)(n * ch)) / 32768.0;
    return rms > 1e-5 ? (f32)(20.0 * log10(rms)) : -100.0F;
}

// --- the overrides ------------------------------------------------------------------------------------------------------------

typedef struct Override { char game[12]; char key[80]; u8 label; s8 element; } Override;
static Override *s_ov;
static u32 s_nov;
static bool s_ov_loaded;

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

static char *unquote(char *s)
{
    s = trim(s);
    size_t n = strlen(s);
    if (n >= 2 && (s[0] == '"' || s[0] == '\'') && s[n - 1] == s[0]) {
        s[n - 1] = 0;
        s++;
    }
    return s;
}

s32 au_label_load(const char *path)
{
    free(s_ov);
    s_ov = NULL;
    s_nov = 0;
    s_ov_loaded = true;
    if (!path) return 0;
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[512], game[12] = "";
    u32 cap = 0;
    while (fgets(line, sizeof line, f)) {
        char *s = trim(line);
        if (!*s || *s == '#') continue;
        if (*s == '[') {
            char *e = strchr(s, ']');
            if (e) *e = 0;
            snprintf(game, sizeof game, "%s", trim(s + 1));
            continue;
        }
        // "key" = "label[,element]"   (a '#' after the value is a comment)
        char *eq = NULL;
        bool q = false;
        for (char *p = s; *p; p++) {
            if (*p == '"') q = !q;
            else if (*p == '=' && !q) {
                eq = p;
                break;
            }
        }
        if (!eq || !game[0]) continue;
        *eq = 0;
        char *val = eq + 1, *hash = NULL;
        q = false;
        for (char *p = val; *p; p++) {
            if (*p == '"') q = !q;
            else if (*p == '#' && !q) {
                hash = p;
                break;
            }
        }
        if (hash) *hash = 0;
        char *key = unquote(s);
        val = unquote(val);
        char *comma = strchr(val, ',');
        s32 el = -1;
        if (comma) {
            *comma = 0;
            el = au_element_parse(trim(comma + 1));
        }
        s32 lb = au_label_parse(trim(val));
        if (lb < 0 || !*key) {
            fprintf(stderr, "audio_labels: %s: [%s] %s: unknown label \"%s\"\n", path, game, key, val);
            continue;
        }
        if (s_nov == cap) {
            cap = cap ? cap * 2 : 64;
            Override *n = realloc(s_ov, cap * sizeof *n);
            if (!n) break;
            s_ov = n;
        }
        Override *o = &s_ov[s_nov++];
        snprintf(o->game, sizeof o->game, "%s", game);
        snprintf(o->key, sizeof o->key, "%s", key);
        o->label = (u8)lb;
        o->element = (s8)el;
    }
    fclose(f);
    return (s32)s_nov;
}

static void ov_load_default(void)
{
    if (s_ov_loaded) return;
    s_ov_loaded = true;
    char p[1024];
    snprintf(p, sizeof p, "%s/audio_labels.toml", sm_data_dir());
    if (au_label_load(p) < 0) au_label_load("data/audio_labels.toml");
    s_ov_loaded = true;
}

static const Override *ov_find(const char *game, u32 id, const char *name)
{
    ov_load_default();
    if (!game) return NULL;
    for (u32 i = 0; i < s_nov; i++) {
        const Override *o = &s_ov[i];
        if (strcmp(o->game, game)) continue;
        if (name && !strcmp(o->key, name)) return o;
        if (isdigit((unsigned char)o->key[0])) {
            char *end;
            unsigned long v = strtoul(o->key, &end, 0);
            if (!*end && v == id) return o;
        }
    }
    return NULL;
}

// --- the decision ----------------------------------------------------------------------------------------------------------------

static bool has(const char *lname, const char *s) { return strstr(lname, s) != NULL; }

// The label a sound's name says (lowercase), 0 none; *hit: a hit of unknown strength
static u8 by_name(const char *n, bool *hit)
{
    *hit = false;
    if (has(n, "narration")) return AU_LABEL_NARRATOR;
    if (has(n, "audience") || has(n, "cheer") || has(n, "kansei") || has(n, "crowd")) return AU_LABEL_CROWD;
    if (!strncmp(n, "vc_", 3) || !strncmp(n, "snd_vc_", 7) || has(n, "_vc_") || has(n, "voice")) return AU_LABEL_VOICE;
    if (has(n, "shieldbreak") || has(n, "shield_break") || has(n, "guardbreak") || has(n, "guard_break")) return AU_LABEL_SHIELD_BREAK;
    if (has(n, "guard_hit") || has(n, "guardhit") || has(n, "shield_hit") || has(n, "guard_damage") || has(n, "guarddamage")) return AU_LABEL_SHIELD_HIT;
    if (has(n, "clank") || has(n, "sousatu") || has(n, "sousai")) return AU_LABEL_CLANK;
    if (has(n, "critical")) return AU_LABEL_HIT_EXTRA;
    if (has(n, "nodamage")) return AU_LABEL_HIT_SMALL;   // (a hit that does nothing: a tink)
    if (has(n, "final")) return AU_LABEL_FINAL_SMASH;
    if (has(n, "explo") || has(n, "bomb")) return AU_LABEL_EXPLOSION;
    if (has(n, "_kill") || has(n, "dead") || has(n, "_ko_") || has(n, "starko") || has(n, "screenko")) return AU_LABEL_KO;
    if (has(n, "blowaway")) return AU_LABEL_HIT_EXTRA;
    if (has(n, "swing")) return AU_LABEL_SWING;
    if (has(n, "_hit") || has(n, "hit_") || has(n, "damage")) {
        *hit = true;
        return AU_LABEL_HIT_SMALL;
    }
    if (has(n, "charge") || has(n, "_tame")) return AU_LABEL_CHARGE;
    if (has(n, "shot") || has(n, "shoot")) return AU_LABEL_FIRE;
    if (has(n, "step") || has(n, "foot")) return AU_LABEL_STEP;
    if (has(n, "landing")) return AU_LABEL_LAND;
    if (has(n, "jump")) return AU_LABEL_JUMP;
    if (has(n, "escape") || has(n, "dodge")) return AU_LABEL_DODGE;
    if (has(n, "cliff") || has(n, "ledge")) return AU_LABEL_LEDGE;
    if (has(n, "item")) return AU_LABEL_ITEM;
    if (has(n, "stage")) return AU_LABEL_STAGE;
    if (has(n, "menu") || has(n, "system") || has(n, "cursor")) return AU_LABEL_UI;
    return 0;
}

// A voice by what its fighter is doing
static u8 voice_of(u8 group)
{
    switch (group) {
    case AU_GRP_DAMAGE: case AU_GRP_GUARD_HIT: case AU_GRP_SHIELD_BREAK: return AU_LABEL_VOICE_HURT;
    case AU_GRP_DEAD: return AU_LABEL_VOICE_KO;
    case AU_GRP_TAUNT: case AU_GRP_ENTRY: return AU_LABEL_VOICE_TAUNT;
    case AU_GRP_ATTACK: case AU_GRP_SMASH: case AU_GRP_CHARGE: case AU_GRP_SPECIAL: case AU_GRP_THROW: case AU_GRP_FINAL:
    case AU_GRP_JUMP: case AU_GRP_LEDGE: case AU_GRP_DODGE: case AU_GRP_ITEM: return AU_LABEL_VOICE_ATTACK;
    default: return 0;
    }
}

// The labels that carry an element
static bool elemental(u8 l)
{
    return (l >= AU_LABEL_HIT_SMALL && l <= AU_LABEL_PROJECTILE && l != AU_LABEL_SHIELD_BREAK) || l == AU_LABEL_FINAL_SMASH || l == AU_LABEL_HIT_EXTRA;
}

// A hit's strength. Big: the event's level is L or LL (SSB64's and Melee's three: the strongest), or the hit launched into tumble
// (knockback 80, every game's threshold), or it came from a smash attack or a Final Smash. The level alone isn't enough: it is
// the move's sound, and a game's smashes often play M (Mario's forward smash in Brawl). Small otherwise; with none of those known,
// the loudness at the game's split.
static u8 hit_by_level(const AuCause *c, f32 db, u8 *how)
{
    if (c->level >= 2) return *how = AU_HOW_HINT, AU_LABEL_HIT_BIG;
    if (c->kb != 0xFFFF && c->kb >= 80) return *how = AU_HOW_CAUSE, AU_LABEL_HIT_BIG;
    if ((c->flags & AU_CF_CAUSE) && (c->group == AU_GRP_SMASH || c->group == AU_GRP_FINAL || c->agroup == AU_GRP_SMASH || c->agroup == AU_GRP_FINAL))
        return *how = AU_HOW_CAUSE, AU_LABEL_HIT_BIG;
    if (c->level >= 0) return *how = AU_HOW_HINT, AU_LABEL_HIT_SMALL;
    if (c->kb != 0xFFFF) return *how = AU_HOW_CAUSE, AU_LABEL_HIT_SMALL;
    *how = AU_HOW_LOUDNESS;
    return db >= (c->map ? c->map->split_db : -18.0F) ? AU_LABEL_HIT_BIG : AU_LABEL_HIT_SMALL;
}

// What the cause says, 0 nothing
static u8 by_cause(const AuCause *c, const AuPcm *pcm)
{
    if (!(c->flags & AU_CF_CAUSE)) return 0;
    switch (c->owner) {
    case AU_OWNER_STAGE: return AU_LABEL_STAGE;
    case AU_OWNER_ITEM: return c->contact == SM_HEV_HIT ? AU_LABEL_ITEM_HIT : c->element == AU_EL_EXPLOSIVE ? AU_LABEL_EXPLOSION : AU_LABEL_ITEM;
    case AU_OWNER_ARTICLE:
        if (c->group == AU_GRP_FINAL) return AU_LABEL_FINAL_SMASH;
        if (c->element == AU_EL_EXPLOSIVE && c->contact != 0xFF) return AU_LABEL_EXPLOSION;
        return (c->flags & AU_CF_ART_YOUNG) ? AU_LABEL_FIRE : AU_LABEL_PROJECTILE;
    case AU_OWNER_FIGHTER: break;
    default: return 0;
    }
    switch (c->group) {
    case AU_GRP_DEAD: return AU_LABEL_KO;
    case AU_GRP_FINAL: return AU_LABEL_FINAL_SMASH;
    case AU_GRP_CHARGE: return AU_LABEL_CHARGE;
    case AU_GRP_SPECIAL:
        if (c->flags & AU_CF_YOUNG) return AU_LABEL_FIRE;
        return pcm && pcm->loop ? AU_LABEL_CHARGE : AU_LABEL_SWING;
    case AU_GRP_ATTACK: case AU_GRP_SMASH:
        return (c->flags & AU_CF_YOUNG) ? AU_LABEL_FIRE : AU_LABEL_SWING;
    case AU_GRP_THROW: return AU_LABEL_SWING;
    case AU_GRP_JUMP: return AU_LABEL_JUMP;
    case AU_GRP_LAND: return AU_LABEL_LAND;
    case AU_GRP_DODGE: return AU_LABEL_DODGE;
    case AU_GRP_LEDGE: return AU_LABEL_LEDGE;
    case AU_GRP_MOVE: return AU_LABEL_STEP;
    case AU_GRP_GUARD_HIT: return AU_LABEL_SHIELD_HIT;
    case AU_GRP_SHIELD_BREAK: return AU_LABEL_SHIELD_BREAK;
    case AU_GRP_ITEM: return AU_LABEL_ITEM;
    default: return 0;
    }
}

u8 au_label_decide(const AuCause *c, const AuPcm *pcm, f32 vol, AuBus bus, const char *name, u8 *element, u8 *how, f32 *level_db)
{
    f32 peak;
    f32 db = au_label_measure(pcm, &peak);
    if (db > -100.0F && vol > 0.0F) db += 20.0F * log10f(vol);
    if (level_db) *level_db = db;
    char ln[96] = "";
    if (name) {
        size_t i = 0;
        for (; name[i] && i + 1 < sizeof ln; i++) ln[i] = (char)tolower((unsigned char)name[i]);
        ln[i] = 0;
    }
    u8 l = 0, h = AU_HOW_NONE;
    s32 el_over = -1;
    const Override *o = c->map ? ov_find(c->map->game, c->id, name) : NULL;
    if (o) {
        l = o->label, h = AU_HOW_OVERRIDE, el_over = o->element;
    } else if (c->hint == AU_HINT_HIT) {
        if (c->contact == SM_HEV_SHIELD) l = AU_LABEL_SHIELD_HIT, h = AU_HOW_CAUSE;
        else if (c->contact == SM_HEV_CLANK) l = AU_LABEL_CLANK, h = AU_HOW_CAUSE;
        else if (c->owner == AU_OWNER_ITEM && c->level < 0) l = AU_LABEL_ITEM_HIT, h = AU_HOW_CAUSE;
        else l = hit_by_level(c, db, &h);
    } else if (c->hint == AU_LABEL_VOICE || (bus == AU_BUS_VOICE && c->hint != AU_LABEL_NARRATOR && c->hint != AU_LABEL_CROWD)) {
        u8 v = voice_of(c->group);
        if (v) l = v, h = AU_HOW_CAUSE;
        else l = AU_LABEL_VOICE, h = AU_HOW_HINT;
    } else if (c->hint) {
        l = c->hint, h = AU_HOW_HINT;
    }
    if (!l && ln[0]) {   // a named voice on the SFX bus, a stage's ambience: the name before the state
        bool hit;
        u8 n = by_name(ln, &hit);
        if (n == AU_LABEL_VOICE || n == AU_LABEL_NARRATOR || n == AU_LABEL_CROWD || n == AU_LABEL_EXPLOSION || n == AU_LABEL_HIT_EXTRA ||
            n == AU_LABEL_CLANK || n == AU_LABEL_SHIELD_BREAK || n == AU_LABEL_KO || n == AU_LABEL_STEP || n == AU_LABEL_LAND ||
            n == AU_LABEL_HIT_SMALL || hit) {
            if (n == AU_LABEL_VOICE && voice_of(c->group)) n = voice_of(c->group);
            if (hit) n = hit_by_level(c, db, &h);
            l = n;
            if (!hit) h = AU_HOW_NAME;
        }
    }
    if (!l) {
        u8 k = by_cause(c, pcm);
        if (k) l = k, h = AU_HOW_CAUSE;
    }
    if (!l && ln[0]) {
        bool hit;
        u8 n = by_name(ln, &hit);
        if (hit) l = hit_by_level(c, db, &h);
        else if (n) l = n, h = AU_HOW_NAME;
    }
    if (!l) l = AU_LABEL_OTHER, h = AU_HOW_OTHER;
    u8 el = AU_EL_NONE;
    if (el_over >= 0) el = (u8)el_over;
    else if (elemental(l)) el = c->element != AU_EL_NONE ? c->element : l == AU_LABEL_EXPLOSION ? AU_EL_EXPLOSIVE : AU_EL_NONE;
    if (element) *element = el;
    if (how) *how = h;
    return l;
}

// --- the log and the counters ------------------------------------------------------------------------------------------------------

static u32 s_by_label[AU_LABEL_COUNT], s_by_how[AU_HOW_COUNT], s_by_el[AU_EL_COUNT];
static FILE *s_log;
static int s_log_on = -1;

static FILE *log_file(void)
{
    if (s_log_on < 0) {
        const char *v = getenv("SM_AU_LABEL_LOG");
        s_log_on = v && *v && strcmp(v, "0");
        if (s_log_on) s_log = strcmp(v, "1") ? fopen(v, "a") : stderr;
        if (!s_log) s_log_on = 0;
    }
    return s_log_on ? s_log : NULL;
}

u8 au_label_apply(AuVoiceDesc *d, const AuCause *c, const char *name)
{
    u8 el, how;
    f32 db;
    u8 l = au_label_decide(c, d->pcm, d->vol, d->bus, name, &el, &how, &db);
    d->label = l;
    d->element = el;
    s_by_label[l]++, s_by_how[how]++, s_by_el[el]++;
    FILE *f = log_file();
    if (f) {
        static const char *const kOwner[] = { "-", "fighter", "article", "item", "stage" };
        fprintf(f, "au-label %s id 0x%x name %s label %s element %s how %s owner %s group %s level %d kb %d db %.1f bus %d loop %d attacker %s\n",
                c->map ? c->map->game : "?", c->id, name && *name ? name : "-", kAuLabelNames[l], kAuElementNames[el], kAuHowNames[how],
                kOwner[c->owner < 5 ? c->owner : 0], kAuGroupNames[c->group < AU_GRP_COUNT ? c->group : 0], c->level,
                c->kb == 0xFFFF ? -1 : (int)c->kb, (double)db, (int)d->bus, d->pcm ? d->pcm->loop : 0, kAuGroupNames[c->agroup < AU_GRP_COUNT ? c->agroup : 0]);
        fflush(f);
    }
    return l;
}

void au_label_counts(u32 by_label[AU_LABEL_COUNT], u32 by_how[AU_HOW_COUNT], u32 by_element[AU_EL_COUNT])
{
    if (by_label) memcpy(by_label, s_by_label, sizeof s_by_label);
    if (by_how) memcpy(by_how, s_by_how, sizeof s_by_how);
    if (by_element) memcpy(by_element, s_by_el, sizeof s_by_el);
}
