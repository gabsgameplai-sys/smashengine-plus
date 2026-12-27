// labchart.c — lab mode's grouped "recently used" chart (labchart.h).
#include "labchart.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "labctl.h"
#include "melee_game.h"
#include "sm4sh_tune.h"
#include "ult_tune.h"

// --- the group table ---------------------------------------------------------------------------------------------------

typedef struct Parser {
    const char *p;
    int line;
    char *err;
    size_t errlen;
} Parser;

static int fail(Parser *ps, const char *msg)
{
    snprintf(ps->err, ps->errlen, "line %d: %s", ps->line, msg);
    return -1;
}

static void skip_ws(Parser *ps)
{
    while (*ps->p == ' ' || *ps->p == '\t' || *ps->p == '\r') ps->p++;
}

// Whitespace, comments and newlines (inside an array).
static void skip_all(Parser *ps)
{
    for (;;) {
        skip_ws(ps);
        if (*ps->p == '#')
            while (*ps->p && *ps->p != '\n') ps->p++;
        if (*ps->p != '\n') return;
        ps->p++, ps->line++;
    }
}

static int end_line(Parser *ps)
{
    skip_ws(ps);
    if (*ps->p == '#')
        while (*ps->p && *ps->p != '\n') ps->p++;
    if (*ps->p == '\n') {
        ps->p++, ps->line++;
        return 0;
    }
    return *ps->p ? fail(ps, "unexpected text at end of line") : 0;
}

static bool is_bare(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'; }

static int read_bare(Parser *ps, char *out, size_t n)
{
    size_t k = 0;
    while (is_bare(*ps->p)) {
        if (k + 1 >= n) return fail(ps, "name too long");
        out[k++] = *ps->p++;
    }
    out[k] = 0;
    return k ? 0 : fail(ps, "expected a name");
}

static int read_string(Parser *ps, char *out, size_t n)
{
    if (*ps->p != '"') return fail(ps, "expected a quoted string");
    ps->p++;
    size_t k = 0;
    while (*ps->p && *ps->p != '"' && *ps->p != '\n') {
        if (k + 1 >= n) return fail(ps, "string too long");
        out[k++] = *ps->p++;
    }
    if (*ps->p != '"') return fail(ps, "unterminated string");
    ps->p++;
    out[k] = 0;
    return 0;
}

// ["a", "b", ...] into `cap` slots of `width` bytes; *n the count.
static int read_list(Parser *ps, char *slots, size_t width, u32 cap, u8 *n)
{
    if (*ps->p != '[') return fail(ps, "expected [");
    ps->p++;
    *n = 0;
    for (;;) {
        skip_all(ps);
        if (*ps->p == ']') {
            ps->p++;
            return 0;
        }
        if (*n >= cap) return fail(ps, "list too long");
        if (read_string(ps, slots + (size_t)*n * width, width)) return -1;
        (*n)++;
        skip_all(ps);
        if (*ps->p == ',') ps->p++;
        else if (*ps->p != ']') return fail(ps, "expected , or ]");
    }
}

typedef struct Set {
    char name[32];
    char attrs[LAB_GROUP_FIELDS][48];
    char ext[LAB_GROUP_FIELDS][64];
    u8 nattrs, next;
} Set;

static int add_field(char *slots, size_t width, u8 *n, const char *v)
{
    for (u8 i = 0; i < *n; i++)
        if (!strcmp(slots + (size_t)i * width, v)) return 0;
    if (*n >= LAB_GROUP_FIELDS) return -1;
    snprintf(slots + (size_t)(*n)++ * width, width, "%s", v);
    return 0;
}

int lab_groups_parse(LabGroups *g, const char *text, char *err, size_t errlen)
{
    enum { SEC_NONE, SEC_LABEL, SEC_SET, SEC_GROUP } sec = SEC_NONE;
    static Set sets[32];
    u32 nsets = 0;
    memset(g, 0, sizeof *g);
    Parser ps = { text, 1, err, errlen };
    LabGroupDef *cur = NULL;
    Set *set = NULL;
    for (;;) {
        skip_all(&ps);
        if (!*ps.p) break;
        if (*ps.p == '[') {
            if (ps.p[1] == '[') {
                ps.p += 2;
                char nm[32];
                if (read_bare(&ps, nm, sizeof nm)) return -1;
                if (strcmp(nm, "group") || strncmp(ps.p, "]]", 2)) return fail(&ps, "expected [[group]]");
                ps.p += 2;
                if (g->n >= LAB_GROUPS_MAX) return fail(&ps, "too many groups");
                cur = &g->g[g->n++];
                cur->hitboxes = true;
                sec = SEC_GROUP;
            } else {
                ps.p++;
                char nm[48];
                if (read_bare(&ps, nm, sizeof nm)) return -1;
                if (*ps.p != ']') return fail(&ps, "expected ]");
                ps.p++;
                if (!strcmp(nm, "label")) sec = SEC_LABEL;
                else if (!strncmp(nm, "set.", 4)) {
                    if (nsets >= 32) return fail(&ps, "too many sets");
                    set = &sets[nsets++];
                    memset(set, 0, sizeof *set);
                    snprintf(set->name, sizeof set->name, "%s", nm + 4);
                    sec = SEC_SET;
                } else return fail(&ps, "unknown section");
            }
            if (end_line(&ps)) return -1;
            continue;
        }
        char key[64];
        if (read_bare(&ps, key, sizeof key)) return -1;
        skip_ws(&ps);
        if (*ps.p != '=') return fail(&ps, "expected =");
        ps.p++;
        skip_ws(&ps);
        if (sec == SEC_LABEL) {
            if (g->nlabels >= LAB_LABELS_MAX) return fail(&ps, "too many labels");
            snprintf(g->label[g->nlabels].field, sizeof g->label[0].field, "%s", key);
            if (read_string(&ps, g->label[g->nlabels].text, sizeof g->label[0].text)) return -1;
            g->nlabels++;
        } else if (sec == SEC_SET) {
            if (!strcmp(key, "attrs")) {
                if (read_list(&ps, set->attrs[0], sizeof set->attrs[0], LAB_GROUP_FIELDS, &set->nattrs)) return -1;
            } else if (!strcmp(key, "ext")) {
                if (read_list(&ps, set->ext[0], sizeof set->ext[0], LAB_GROUP_FIELDS, &set->next)) return -1;
            } else return fail(&ps, "unknown key in a set (attrs, ext)");
        } else if (sec == SEC_GROUP) {
            if (!strcmp(key, "name")) {
                if (read_string(&ps, cur->name, sizeof cur->name)) return -1;
            } else if (!strcmp(key, "fighter")) {
                if (read_string(&ps, cur->fighter, sizeof cur->fighter)) return -1;
            } else if (!strcmp(key, "ref")) {
                if (read_string(&ps, cur->ref, sizeof cur->ref)) return -1;
            } else if (!strcmp(key, "states")) {
                if (read_list(&ps, cur->states[0], sizeof cur->states[0], LAB_GROUP_STATES, &cur->nstates)) return -1;
            } else if (!strcmp(key, "attrs")) {
                if (read_list(&ps, cur->attrs[0], sizeof cur->attrs[0], LAB_GROUP_FIELDS, &cur->nattrs)) return -1;
            } else if (!strcmp(key, "ext")) {
                if (read_list(&ps, cur->ext[0], sizeof cur->ext[0], LAB_GROUP_FIELDS, &cur->next)) return -1;
            } else if (!strcmp(key, "include")) {
                if (read_list(&ps, cur->include[0], sizeof cur->include[0], 8, &cur->ninclude)) return -1;
            } else if (!strcmp(key, "hitboxes") || !strcmp(key, "quiet")) {
                bool *b = !strcmp(key, "quiet") ? &cur->quiet : &cur->hitboxes;
                if (!strncmp(ps.p, "true", 4)) *b = true, ps.p += 4;
                else if (!strncmp(ps.p, "false", 5)) *b = false, ps.p += 5;
                else return fail(&ps, "expected true or false");
            } else return fail(&ps, "unknown key in a group");
        } else return fail(&ps, "a key outside any section");
        if (end_line(&ps)) return -1;
    }
    // the includes, in order, after the group's own fields
    for (u32 i = 0; i < g->n; i++) {
        LabGroupDef *d = &g->g[i];
        if (!d->name[0] || !d->nstates) {
            snprintf(err, errlen, "group %u (%s): needs a name and states", (unsigned)i + 1, d->name);
            return -1;
        }
        d->nattrs_own = d->nattrs;
        for (u8 k = 0; k < d->ninclude; k++) {
            const Set *s = NULL;
            for (u32 j = 0; j < nsets; j++)
                if (!strcmp(sets[j].name, d->include[k])) s = &sets[j];
            if (!s) {
                snprintf(err, errlen, "group \"%s\": no set \"%s\"", d->name, d->include[k]);
                return -1;
            }
            for (u8 j = 0; j < s->nattrs; j++)
                if (add_field(d->attrs[0], sizeof d->attrs[0], &d->nattrs, s->attrs[j])) goto full;
            for (u8 j = 0; j < s->next; j++)
                if (add_field(d->ext[0], sizeof d->ext[0], &d->next, s->ext[j])) goto full;
            continue;
        full:
            snprintf(err, errlen, "group \"%s\": too many fields with its includes", d->name);
            return -1;
        }
    }
    return 0;
}

int lab_groups_load(LabGroups *g, const char *path, char *err, size_t errlen)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(err, errlen, "cannot open %s", path);
        return -1;
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = n >= 0 ? malloc((size_t)n + 1) : NULL;
    if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        free(buf);
        snprintf(err, errlen, "cannot read %s", path);
        return -1;
    }
    fclose(f);
    buf[n] = 0;
    int r = lab_groups_parse(g, buf, err, errlen);
    free(buf);
    return r;
}

s32 lab_groups_find(const LabGroups *g, const char *fighter, const char *state)
{
    for (int pass = 0; pass < 2; pass++)
        for (u32 i = 0; i < g->n; i++) {
            const LabGroupDef *d = &g->g[i];
            if (pass == 0 ? strcmp(d->fighter, fighter ? fighter : "") || !d->fighter[0] : d->fighter[0] != 0) continue;
            for (u8 k = 0; k < d->nstates; k++)
                if (!strcmp(d->states[k], state)) return (s32)i;
        }
    return -1;
}

const char *lab_groups_label(const LabGroups *g, const char *field)
{
    for (u32 i = 0; i < g->nlabels; i++)
        if (!strcmp(g->label[i].field, field)) return g->label[i].text;
    return NULL;
}

// --- resolving a group for one fighter ----------------------------------------------------------------------------------

// A player's Melee fighter in the World (the active body of that port), or NULL.
static const Entity *player_fighter(const World *w, u32 player, u32 *kind, const char **name)
{
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind == SM_KIND_FIGHTER && e->fighter.port == (s32)player && (melee_fighter_info(w, e, kind, name) || sm4sh_fighter_info(w, e, kind, name))) return e;
    }
    return NULL;
}

// The fighter's motion states by name: their subactions (for a group's hitboxes). Built once per fighter kind: the table is
// code (the states' definitions), the same in every match.
enum { STATE_IDS = 1024, KINDS = 64 };
static struct {
    bool built;
    s16 anim[STATE_IDS];
    const char *name[STATE_IDS];
} s_states[KINDS];

static void states_of(const World *w, const Entity *e, u32 kind)
{
    if (kind >= KINDS || s_states[kind].built) return;
    for (s32 m = 0; m < STATE_IDS; m++) {
        const char *nm;
        s32 anim;
        if (melee_lab_state(w, e, m, &nm, &anim)) s_states[kind].name[m] = nm, s_states[kind].anim[m] = (s16)anim;
        else s_states[kind].name[m] = NULL, s_states[kind].anim[m] = -1;
    }
    s_states[kind].built = true;
}

static const SmFieldDesc *attr_field_named(const char *name)
{
    for (int i = 0; i < SM_ARRAY_COUNT(kftCo_DatAttrsFields); i++)
        if (!strcmp(kftCo_DatAttrsFields[i].name, name)) return &kftCo_DatAttrsFields[i];
    return NULL;
}

static void field_label(const LabGroups *g, const char *field, char *out, size_t n)
{
    const char *l = lab_groups_label(g, field);
    if (l) {
        snprintf(out, n, "%s", l);
        return;
    }
    snprintf(out, n, "%s", field);   // (the bare field name, underscores as spaces)
    for (char *p = out; *p; p++)
        if (*p == '_') *p = ' ';
}

static const u8 kSlotOrder[MOVE_SLOTS] = { MOVE_DAMAGE, MOVE_ANGLE, MOVE_KB_GROWTH, MOVE_KB_BASE, MOVE_KB_WEIGHT, MOVE_SIZE, MOVE_SHIELD_DAMAGE,
                                           MOVE_X_OFFSET, MOVE_Y_OFFSET, MOVE_Z_OFFSET };
static bool slot_signed(u32 slot) { return slot == MOVE_X_OFFSET || slot == MOVE_Y_OFFSET || slot == MOVE_Z_OFFSET || slot == MOVE_SHIELD_DAMAGE; }

static u32 resolve_attrs(const LabGroups *g, const LabGroupDef *d, u8 from, u8 to, u32 kind, const u8 *ship, const u8 *now, LabChartRow *out, u32 n, u32 cap)
{
    for (u8 i = from; i < to; i++) {
        const SmFieldDesc *f = attr_field_named(d->attrs[i]);
        if (!f || n >= cap) continue;
        const SmParamId id = sm_param_id(SM_PARAM_GAME_MELEE, kind, SM_PK_MELEE_ATTR, f->offset);
        bool dup = false;
        for (u32 q = 0; q < n && !dup; q++) dup = out[q].id == id;
        if (dup) continue;
        LabChartRow *r = &out[n++];
        memset(r, 0, sizeof *r);
        r->id = id, r->kind = LAB_ROW_ATTR;
        const bool cnt = f->kind != SM_FIELD_F32;
        r->shipped = melee_attr_read(ship, f->offset, cnt);
        r->value = melee_attr_read(now, f->offset, cnt);
        field_label(g, f->name, r->label, sizeof r->label);
    }
    return n;
}

// The group's parameters for this fighter, in order (its own attributes, its special attributes, each state's subaction's hitbox
// arguments, then the attributes its includes brought: the shared physics last), deduplicated. Each row has id, kind, label, sub,
// hb, shipped and value (the current one) set.
static u32 resolve(const LabGroups *g, s32 def, const World *w, const Entity *e, u32 kind, LabChartRow *out, u32 cap)
{
    const LabGroupDef *d = &g->g[def];
    u32 n = 0;
    const u8 *ship = melee_attr_shipped(w, e), *now = melee_attr_now(w, e);
    n = resolve_attrs(g, d, 0, d->nattrs_own, kind, ship, now, out, n, cap);
    for (u8 i = 0; i < d->next; i++) {
        u32 off;
        if (!melee_ext_field_offset(kind, d->ext[i], &off) || n >= cap) continue;
        const SmParamId id = sm_param_id(SM_PARAM_GAME_MELEE, kind, SM_PK_MELEE_EXT, off);
        bool dup = false;
        for (u32 q = 0; q < n && !dup; q++) dup = out[q].id == id;
        if (dup) continue;
        LabChartRow *r = &out[n++];
        memset(r, 0, sizeof *r);
        r->id = id, r->kind = LAB_ROW_EXT;
        r->shipped = r->value = melee_ext_read(w, e, off);
        field_label(g, d->ext[i], r->label, sizeof r->label);
    }
    if (d->hitboxes && kind < KINDS) {
        states_of(w, e, kind);
        s16 done[LAB_GROUP_STATES];
        u32 ndone = 0;
        for (u8 i = 0; i < d->nstates; i++)
            for (s32 m = 0; m < STATE_IDS; m++) {
                const char *nm = s_states[kind].name[m];
                const s32 anim = s_states[kind].anim[m];
                if (!nm || strcmp(nm, d->states[i]) || anim < 0) continue;
                bool seen = false;
                for (u32 q = 0; q < ndone; q++) seen |= done[q] == anim;
                if (seen || ndone >= LAB_GROUP_STATES) continue;
                done[ndone++] = (s16)anim;
                MeleeMoveBox boxes[32];
                const u32 nb = melee_move_boxes(w, e, (u32)anim, boxes, 32);
                for (u32 b = 0; b < nb; b++)
                    for (u32 si = 0; si < MOVE_SLOTS; si++) {
                        const u32 slot = kSlotOrder[si];
                        if (!boxes[b].has[slot] || n >= cap) continue;
                        const SmParamId id = sm_param_id(SM_PARAM_GAME_MELEE, kind, SM_PK_MELEE_MOVE, (boxes[b].off >> 2) << 5 | slot);
                        bool dup = false;
                        for (u32 q = 0; q < n && !dup; q++) dup = out[q].id == id;
                        if (dup) continue;
                        LabChartRow *r = &out[n++];
                        memset(r, 0, sizeof *r);
                        r->id = id, r->kind = LAB_ROW_HITBOX, r->hb = (u8)boxes[b].id;
                        const u32 sb = boxes[b].base[slot], cur = melee_move_effective(w, e, &boxes[b], slot);
                        r->shipped = slot_signed(slot) ? (f32)(s16)sb : (f32)sb;
                        r->value = slot_signed(slot) ? (f32)(s16)cur : (f32)cur;
                        snprintf(r->label, sizeof r->label, "hitbox %u %s", (unsigned)boxes[b].id, melee_move_slot_name(slot));
                        const char *an = melee_move_name(w, e, (u32)anim), *a = strstr(an, "_ACTION_");
                        snprintf(r->sub, sizeof r->sub, "%s", a ? a + 8 : an);
                        char *t = strstr(r->sub, "_figatree");
                        if (t) *t = 0;
                    }
            }
    }
    return resolve_attrs(g, d, d->nattrs_own, d->nattrs, kind, ship, now, out, n, cap);
}

// --- building the chart -------------------------------------------------------------------------------------------------

static SmParamRec s_rec[16384];
static u32 s_nrec;
static SmParamSeen s_seen[32768];
static u32 s_nseen;
static SmParamAction s_act[2048];
static u32 s_nact;
static LabChartRow s_tmp[512];

static int rec_by_id(const void *a, const void *b)
{
    const SmParamRec *x = a, *y = b;
    return x->id < y->id ? -1 : x->id > y->id;
}

static const SmParamRec *rec_find(SmParamId id)
{
    SmParamRec key;
    key.id = id;
    return bsearch(&key, s_rec, s_nrec, sizeof *s_rec, rec_by_id);
}

static const char *act_name(u32 player, u32 action)
{
    for (u32 i = 0; i < s_nact; i++)
        if (s_act[i].player == player && s_act[i].action == action) return s_act[i].name ? sm_param_label_text(s_act[i].name) : "?";
    return "spawn";   // (a state never entered while the recorder ran: the one a fighter is created in)
}

static void fill_state(LabChartRow *r, const World *w, const SmPack *pack)
{
    char ow[48];
    char nm[96];
    r->editable = lab_recent_describe(r->id, nm, sizeof nm, ow, sizeof ow, &r->key, &r->cowner);
    snprintf(r->name, sizeof r->name, "%s", nm);
    f32 v;
    r->by[0] = 0;
    if (r->editable && sm_param_committed(&w->params, r->key, r->cowner, &v)) snprintf(r->by, sizeof r->by, "edit");
    else if (r->editable && pack && sm_pack_find(pack, r->key, r->cowner, &v)) snprintf(r->by, sizeof r->by, "pack");
}

static void snapshot(void)
{
    s_nrec = sm_param_recent(s_rec, 16384);
    qsort(s_rec, s_nrec, sizeof *s_rec, rec_by_id);
    s_nseen = sm_param_seen(s_seen, 32768);
    s_nact = sm_param_actions(s_act, 2048);
}

static bool in_rows(const LabChart *c, u32 player, SmParamId id)
{
    for (u32 i = 0; i < c->ngroups; i++) {
        const LabChartGroup *gr = &c->groups[i];
        if (gr->player != player || gr->def < 0) continue;
        for (u32 r = 0; r < gr->nrows; r++)
            if (c->rows[gr->row0 + r].id == id) return true;
    }
    return false;
}

static int group_order(const void *a, const void *b)
{
    const LabChartGroup *x = a, *y = b;
    if (x->player != y->player) return x->player < y->player ? -1 : 1;
    if ((x->def < 0) != (y->def < 0)) return x->def < 0 ? 1 : -1;   // a player's Other after their groups
    if (x->last_tick != y->last_tick) return x->last_tick < y->last_tick ? 1 : -1;
    return x->def < y->def ? -1 : x->def > y->def;
}

void lab_chart_build(LabChart *c, const LabGroups *g, const World *w, const SmPack *pack)
{
    c->ngroups = c->nrows = 0;
    c->now = (u32)w->tick;
    snapshot();
    // 1. the groups triggered: each action entered, newest first, into its group
    for (u32 i = 0; i < s_nact; i++) {
        const SmParamAction *a = &s_act[i];
        if (a->game != SM_PARAM_GAME_MELEE) continue;
        u32 kind;
        const char *fname;
        const Entity *e = player_fighter(w, a->player, &kind, &fname);
        if (!e || kind != a->owner) continue;
        const char *sname = a->name ? sm_param_label_text(a->name) : NULL;
        const s32 def = sname ? lab_groups_find(g, fname, sname) : -1;
        if (def < 0) continue;
        LabChartGroup *gr = NULL;
        for (u32 k = 0; k < c->ngroups && !gr; k++)
            if (c->groups[k].player == a->player && c->groups[k].def == def) gr = &c->groups[k];
        if (!gr) {
            if (c->ngroups >= LAB_CHART_GROUPS) continue;
            gr = &c->groups[c->ngroups++];
            memset(gr, 0, sizeof *gr);
            gr->def = def, gr->player = a->player, gr->owner = kind, gr->last_tick = a->last_tick;
            snprintf(gr->title, sizeof gr->title, "%s", g->g[def].name);
            snprintf(gr->fighter, sizeof gr->fighter, "%s", fname);
            snprintf(gr->via, sizeof gr->via, "%s", sname);
        }
        gr->count += a->count;
    }
    // 2. their rows, with what the recorder has for each
    for (u32 k = 0; k < c->ngroups; k++) {
        LabChartGroup *gr = &c->groups[k];
        u32 kind;
        const char *fname;
        const Entity *e = player_fighter(w, gr->player, &kind, &fname);
        const u32 n = e ? resolve(g, gr->def, w, e, kind, s_tmp, 512) : 0;
        gr->row0 = c->nrows;
        for (u32 i = 0; i < n && c->nrows < LAB_CHART_ROWS; i++) {
            LabChartRow *r = &c->rows[c->nrows++];
            *r = s_tmp[i];
            const SmParamRec *rec = rec_find(r->id);
            if (rec) r->read = true, r->value = rec->last, r->last_tick = rec->last_tick, r->ticks = rec->ticks;
            fill_state(r, w, pack);
        }
        gr->nrows = c->nrows - gr->row0;
    }
    // 3. each player's Other: what their fighter read that none of their groups lists, with the actions it was read in
    const u32 ngrouped = c->ngroups;
    for (u32 i = 0; i < s_nseen; i++) {   // (newest first: an Other section's order)
        const SmParamSeen *sp = &s_seen[i];
        const u32 p = sm_param_ctx_player(sp->ctx);
        if (p >= SM_PARAM_PLAYERS || in_rows(c, p, sp->id)) continue;
        LabChartGroup *gr = NULL;
        for (u32 k = ngrouped; k < c->ngroups && !gr; k++)
            if (c->groups[k].player == p) gr = &c->groups[k];
        if (!gr) {
            if (c->ngroups >= LAB_CHART_GROUPS) continue;
            gr = &c->groups[c->ngroups++];
            memset(gr, 0, sizeof *gr);
            gr->def = LAB_DEF_OTHER, gr->player = p, gr->owner = sm_param_owner(sp->id), gr->last_tick = sp->last_tick;
            snprintf(gr->title, sizeof gr->title, "Other (not grouped)");
            u32 kind;
            const char *fname = "";
            if (player_fighter(w, p, &kind, &fname)) snprintf(gr->fighter, sizeof gr->fighter, "%s", fname);
            gr->row0 = LAB_CHART_ROWS;   // (rows gathered below, after every pair is seen)
        }
        gr->count++;
    }
    for (u32 k = ngrouped; k < c->ngroups; k++) {
        LabChartGroup *gr = &c->groups[k];
        gr->row0 = c->nrows;
        for (u32 i = 0; i < s_nseen; i++) {
            const SmParamSeen *sp = &s_seen[i];
            if (sm_param_ctx_player(sp->ctx) != gr->player || in_rows(c, gr->player, sp->id)) continue;
            const char *an = act_name(gr->player, sm_param_ctx_action(sp->ctx));
            LabChartRow *r = NULL;
            for (u32 q = gr->row0; q < c->nrows && !r; q++)
                if (c->rows[q].id == sp->id) r = &c->rows[q];
            if (r) {   // another action it was read in
                size_t l = strlen(r->sub);
                if (!strstr(r->sub, an) && l + strlen(an) + 3 < sizeof r->sub) snprintf(r->sub + l, sizeof r->sub - l, ", %s", an);
                continue;
            }
            if (c->nrows >= LAB_CHART_ROWS) break;
            r = &c->rows[c->nrows++];
            memset(r, 0, sizeof *r);
            r->id = sp->id, r->kind = LAB_ROW_OTHER, r->read = true, r->shipped = NAN;
            const SmParamRec *rec = rec_find(sp->id);
            r->value = rec ? rec->last : sp->last;
            r->last_tick = rec ? rec->last_tick : sp->last_tick;
            r->ticks = rec ? rec->ticks : sp->ticks;
            snprintf(r->sub, sizeof r->sub, "%s", an);
            fill_state(r, w, pack);
            const char *dot = strrchr(r->name, '.');
            snprintf(r->label, sizeof r->label, "%s", r->name);
            if (dot && !strncmp(r->name, "melee.attr.", 11)) field_label(g, r->name + 11, r->label, sizeof r->label);
            else if (dot && !strncmp(r->name, "melee.ext.", 10)) field_label(g, r->name + 10, r->label, sizeof r->label);
            if (sm_param_game(sp->id) == SM_PARAM_GAME_SM4SH) {   // Smash 4: the data's value, as the recorder saw it
                f32 ship;
                if (r->editable && sm4sh_tune_shipped(r->key, r->cowner, &ship)) r->shipped = ship;
            }
            const u32 kind = sm_param_owner(sp->id);
            const Entity *e = NULL;
            for (s32 q = 0; q < w->nentities && !e; q++) {
                u32 kk;
                const char *nn;
                if (melee_fighter_info(w, &w->entities[q], &kk, &nn) && kk == kind) e = &w->entities[q];
            }
            if (e && sm_param_table(sp->id) == SM_PK_MELEE_ATTR) {
                for (int f = 0; f < SM_ARRAY_COUNT(kftCo_DatAttrsFields); f++)
                    if (kftCo_DatAttrsFields[f].offset == sm_param_index(sp->id))
                        r->shipped = melee_attr_read(melee_attr_shipped(w, e), kftCo_DatAttrsFields[f].offset, kftCo_DatAttrsFields[f].kind != SM_FIELD_F32);
            } else if (e && sm_param_table(sp->id) == SM_PK_MELEE_EXT) {
                r->shipped = melee_ext_read(w, e, sm_param_index(sp->id));
            } else if (sm_param_game(sp->id) == SM_PARAM_GAME_ULTIMATE) {   // (Ultimate: the table's value, ult_tune.h)
                f32 sh;
                if (ult_tune_shipped(w, kind, sm_param_table(sp->id), sm_param_index(sp->id), &sh)) r->shipped = sh;
            }
        }
        gr->nrows = c->nrows - gr->row0;
    }
    // 4. the reads with no player (engine constants, a game that gives no context)
    {
        u32 row0 = c->nrows, newest = 0;
        for (u32 i = 0; i < s_nrec && c->nrows < LAB_CHART_ROWS; i++) {
            const SmParamRec *rec = &s_rec[i];
            if (rec->ctx) continue;
            LabChartRow *r = &c->rows[c->nrows++];
            memset(r, 0, sizeof *r);
            r->id = rec->id, r->kind = LAB_ROW_OTHER, r->read = true, r->shipped = NAN;
            r->value = rec->last, r->last_tick = rec->last_tick, r->ticks = rec->ticks;
            fill_state(r, w, pack);
            snprintf(r->label, sizeof r->label, "%s", r->name);
            const char *lb = rec->label ? sm_param_label_text(rec->label) : NULL;
            if (lb) snprintf(r->sub, sizeof r->sub, "%s", lb);
            if (rec->last_tick > newest) newest = rec->last_tick;
        }
        if (c->nrows > row0 && c->ngroups < LAB_CHART_GROUPS) {
            LabChartGroup *gr = &c->groups[c->ngroups++];
            memset(gr, 0, sizeof *gr);
            gr->def = LAB_DEF_SHARED, gr->player = SM_PARAM_PLAYERS, gr->last_tick = newest, gr->row0 = row0, gr->nrows = c->nrows - row0;
            snprintf(gr->title, sizeof gr->title, "Shared / no player");
        }
    }
    qsort(c->groups, c->ngroups, sizeof *c->groups, group_order);
}

bool lab_chart_in_group(LabChart *c, const LabGroups *g, const World *w, u32 player, const char *state, SmParamId id)
{
    (void)c;
    u32 kind;
    const char *fname;
    const Entity *e = player_fighter(w, player, &kind, &fname);
    const s32 def = e ? lab_groups_find(g, fname, state) : -1;
    if (def < 0) return false;
    const u32 n = resolve(g, def, w, e, kind, s_tmp, 512);
    for (u32 i = 0; i < n; i++)
        if (s_tmp[i].id == id) return true;
    return false;
}

bool lab_chart_read_grouped(LabChart *c, const LabGroups *g, const World *w, const SmParamSeen *sp)
{
    const u32 p = sm_param_ctx_player(sp->ctx);
    if (p >= SM_PARAM_PLAYERS) return false;
    if (!s_nact) s_nact = sm_param_actions(s_act, 2048);
    if (lab_chart_in_group(c, g, w, p, act_name(p, sm_param_ctx_action(sp->ctx)), sp->id)) return true;
    for (u32 i = 0; i < s_nact; i++)
        if (s_act[i].player == p && s_act[i].last_tick == sp->last_tick && s_act[i].name &&
            lab_chart_in_group(c, g, w, p, sm_param_label_text(s_act[i].name), sp->id))
            return true;
    return false;
}

u32 labchart_write_log(FILE *f, LabChart *c, const LabGroups *g, const World *w)
{
    snapshot();
    u32 lines = 0;
    fprintf(f, "# lab mode: parameters read in an action that its group (data/lab/groups_<game>.toml) does not list\n"
               "# fighter  player  action  group  parameter  last value  ticks read\n");
    for (u32 i = 0; i < s_nseen; i++) {
        const SmParamSeen *sp = &s_seen[i];
        const u32 p = sm_param_ctx_player(sp->ctx);
        if (p >= SM_PARAM_PLAYERS) continue;
        u32 kind;
        const char *fname;
        if (!player_fighter(w, p, &kind, &fname)) continue;
        const char *an = act_name(p, sm_param_ctx_action(sp->ctx));
        if (lab_chart_read_grouped(c, g, w, sp)) continue;
        const s32 def = lab_groups_find(g, fname, an);
        char nm[96], ow[48];
        u32 k, o;
        lab_recent_describe(sp->id, nm, sizeof nm, ow, sizeof ow, &k, &o);
        fprintf(f, "%s\tP%u\t%s\t%s\t%s\t%.6g\t%u\n", fname, (unsigned)p + 1, an, def >= 0 ? g->g[def].name : "(none)", nm, (double)sp->last,
                (unsigned)sp->ticks);
        lines++;
    }
    return lines;
}
