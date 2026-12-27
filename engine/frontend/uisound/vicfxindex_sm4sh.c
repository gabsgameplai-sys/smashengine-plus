// vicfxindex_sm4sh.c — Smash 4's victory effects' collector (vicfxindex.h; the rows: vicfxindex_sm4sh.h). Per fighter, the
// results screen's and the select screen's motions' ACMD scripts (script/animcmd/body, keyed by the motion's name CRC as
// vic_collect_sm4sh reads their sounds): effect.bin's effect commands as the match's adapter parses them (sm4sh_vfx_cmd_parse:
// Graphic_Effect*, External_Graphic*, EFFECT_FOLLOW*, EFFECT_FLIP*, LANDING_EFFECT_FLIP, EFFECT_OFF_KIND, Sword_Glow, the
// overlays), game.bin's and expression.bin's articles, visibility and model changers. The walk is vic_walk (the sounds' clock);
// a condition falls through, as the match's effect scan passes them.
#include "vicfxindex_sm4sh.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_fighter.h"
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_motion.h"
#include "sm4sh_script.h"
#include "sm_script.h"
#include "victoryx.h"

// The commands of game.bin / expression.bin listed here (gen/sm4sh_acmd.h's names)
enum {
    OP_GENERATE_ARTICLE = 0x23A9AC4Bu, OP_GENERATE_ARTICLE_ENABLE = 0x1D09E516u, OP_REMOVE_ARTICLE = 0xC436BF6Eu,
    OP_SET_ANCHORED_ARTICLE_ACTION = 0x425848C8u, OP_ARTICLE_VISIBILITY = 0x0202C138u, OP_ITEM_VISIBILITY = 0x8FF62E3Du,
    OP_VISIBILITY = 0xCB59A07Eu, OP_TAG_VISIBILITY = 0xE0CF6FF1u, OP_MODEL_CHANGER = 0x96114CFCu,
};

static f32 fb(u32 v) { f32 f; memcpy(&f, &v, 4); return f; }
static u32 ub(f32 f) { u32 v; memcpy(&v, &f, 4); return v; }
#define DEG2RAD 0.017453292F

typedef struct S4FxWalk {
    VicFxList *out;
    const char *motion;
    int cat;                   // SM4SH_ACMD_*
    u32 unlisted, seen[24];    // effect-looking commands not listed (the log's): their opcodes
    u32 nseen;
} S4FxWalk;

static void unlisted(S4FxWalk *w, u32 op)
{
    w->unlisted++;
    for (u32 i = 0; i < w->nseen; i++)
        if (w->seen[i] == op) return;
    if (w->nseen < 24) w->seen[w->nseen++] = op;
}

// The effect script's command (the match's parse) as its row.
static void effect_row(S4FxWalk *w, f32 frame, const Sm4shVfxCmd *c, const char *name)
{
    VicFxEv *e = NULL;
    const u32 head = c->verb | c->flags << 8;
    switch (c->verb) {
    case S4VFX_VERB_PLACE:
    case S4VFX_VERB_FOLLOW:
        if (!(e = vicfx_list_add(w->out, w->motion, frame, VICFX_EFFECT))) return;
        e->id = (s32)c->id, e->bone = c->joint, e->scale = c->size;
        for (u32 k = 0; k < 3; k++) e->off[k] = c->pos[k], e->rot[k] = c->rot[k] * DEG2RAD;
        e->follow = c->verb == S4VFX_VERB_FOLLOW ? VICFX_FOLLOW : VICFX_PLACED;
        e->end = c->flags & S4VFX_FL_TERMINATE ? VICFX_END_CHANGE : VICFX_END_LIFE;
        e->raw[0] = head, e->raw[1] = c->id_left;
        for (u32 k = 0; k < 3; k++) e->raw[2 + k] = ub(c->rnd_pos[k]), e->raw[5 + k] = ub(c->rnd_rot[k]);
        e->nraw = 8;
        if (c->flags & S4VFX_FL_COLOR) {   // (0..255 in some scripts, 0..1 in others: as s4_spawn reads them)
            const bool b255 = c->color[0] > 1.5F || c->color[1] > 1.5F || c->color[2] > 1.5F;
            s32 rgb = 0;
            for (u32 k = 0; k < 3; k++) {
                f32 x = b255 ? c->color[k] / 255.0F : c->color[k];
                x = x < 0.0F ? 0.0F : x > 1.0F ? 1.0F : x;
                rgb |= (s32)(x * 255.0F + 0.5F) << (8 * k);
            }
            e->a = rgb, e->b = 1;
        }
        break;
    case S4VFX_VERB_OFF_KIND:
        if (!(e = vicfx_list_add(w->out, w->motion, frame, VICFX_EFFECT_STOP))) return;
        e->id = (s32)c->id, e->b = 0;   // (b: once "a weapon script's only"; every Terminate_Graphic_Effect applies now)
        e->raw[0] = head, e->nraw = 1;
        break;
    case S4VFX_VERB_TRAIL:
        if (!(e = vicfx_list_add(w->out, w->motion, frame, VICFX_TRAIL))) return;
        e->id = (s32)c->id, e->a = (s32)c->id2, e->b = 1, e->bone = c->joint, e->follow = VICFX_FOLLOW;
        for (u32 k = 0; k < 3; k++) e->off[k] = c->pos[k], e->raw[2 + k] = ub(c->rot[k]);
        e->raw[0] = head, e->raw[1] = (u32)c->joint2, e->raw[5] = c->len, e->nraw = 6;
        break;
    case S4VFX_VERB_TRAIL_OFF:
        if (!(e = vicfx_list_add(w->out, w->motion, frame, VICFX_TRAIL))) return;
        e->b = 0, e->raw[0] = head, e->raw[1] = c->len, e->nraw = 2;
        break;
    case S4VFX_VERB_OVERLAY:
        if (!(e = vicfx_list_add(w->out, w->motion, frame, VICFX_COLOUR))) return;
        e->id = (s32)c->id, e->a = (s32)c->len, e->scale = c->size;
        e->raw[0] = head;
        for (u32 k = 0; k < 3; k++) e->raw[1 + k] = ub(c->color[k]);
        e->raw[4] = ub(c->size), e->raw[5] = ub(c->pos[0]), e->raw[6] = ub(c->pos[1]), e->nraw = 7;
        break;
    case S4VFX_VERB_OVERLAY_OFF:
        if (!(e = vicfx_list_add(w->out, w->motion, frame, VICFX_COLOUR))) return;
        e->id = -1, e->raw[0] = head, e->nraw = 1;
        break;
    default: return;
    }
    if (name) snprintf(e->name, sizeof e->name, "%s", name);
}

bool vicfx_sm4sh_cmd(const VicFxEv *e, Sm4shVfxCmd *c)
{
    memset(c, 0, sizeof *c);
    c->size = 1.0F;
    if (!e->nraw) return false;
    c->verb = e->raw[0] & 0xFF, c->flags = (e->raw[0] >> 8) & 0xFF;
    switch (e->kind) {
    case VICFX_EFFECT:
        if ((c->verb != S4VFX_VERB_PLACE && c->verb != S4VFX_VERB_FOLLOW) || e->nraw < 8) return false;
        c->id = (u32)e->id, c->id_left = e->raw[1], c->joint = e->bone, c->size = e->scale;
        for (u32 k = 0; k < 3; k++) {
            c->pos[k] = e->off[k], c->rot[k] = e->rot[k] / DEG2RAD;
            c->rnd_pos[k] = fb(e->raw[2 + k]), c->rnd_rot[k] = fb(e->raw[5 + k]);
        }
        if (e->b == 1 && (c->flags & S4VFX_FL_COLOR))
            for (u32 k = 0; k < 3; k++) c->color[k] = (f32)((e->a >> (8 * k)) & 0xFF) / 255.0F;
        return true;
    case VICFX_EFFECT_STOP:
        if (c->verb != S4VFX_VERB_OFF_KIND) return false;
        c->id = (u32)e->id;
        return true;
    case VICFX_TRAIL:
        if (c->verb == S4VFX_VERB_TRAIL_OFF) {
            c->len = e->nraw > 1 ? e->raw[1] : 4;
            return true;
        }
        if (c->verb != S4VFX_VERB_TRAIL || e->nraw < 6) return false;
        c->id = c->id_left = (u32)e->id, c->id2 = (u32)e->a, c->joint = e->bone, c->joint2 = (s32)e->raw[1], c->len = e->raw[5];
        for (u32 k = 0; k < 3; k++) c->pos[k] = e->off[k], c->rot[k] = fb(e->raw[2 + k]);
        return true;
    case VICFX_COLOUR:
        if (c->verb == S4VFX_VERB_OVERLAY_OFF) return true;
        if (c->verb != S4VFX_VERB_OVERLAY || e->nraw < 7) return false;
        c->id = c->id_left = (u32)e->id, c->len = (u32)e->a;
        for (u32 k = 0; k < 3; k++) c->color[k] = fb(e->raw[1 + k]);
        c->size = fb(e->raw[4]), c->pos[0] = fb(e->raw[5]), c->pos[1] = fb(e->raw[6]);
        return true;
    default: return false;
    }
}

static VicFxEv *row(S4FxWalk *w, f32 frame, u8 kind, const u32 *a, u32 n)
{
    VicFxEv *e = vicfx_list_add(w->out, w->motion, frame, kind);
    if (!e) return NULL;
    const char *nm = sm4sh_acmd_name(a[1]);
    if (nm) snprintf(e->name, sizeof e->name, "%s", nm);
    for (u32 i = 1; i < n && e->nraw < VICFX_RAW; i++)
        if (i != 2) e->raw[e->nraw++] = a[i];   // (the opcode and the parameters: not the branch target)
    return e;
}

static u32 s4fx_op(void *user, f32 frame, const u32 *a, u32 n)
{
    S4FxWalk *w = user;
    if (n < 2 || a[0] == SM4SH_SOP_IF) return SM_SOP_NEXT;   // (a condition falls through: the match's effect scan passes them)
    const u32 op = a[1], np = n > 3 ? n - 3 : 0;
    const u32 *p = a + 3;
    const char *nm = sm4sh_acmd_name(op);
    if (getenv("SM_VICFX_DUMP")) fprintf(stderr, "vicfx:   %-10s %s f%6.1f %s (%u)\n", w->motion, kSm4shAcmdCategory[w->cat], (double)frame, nm ? nm : "?", np);
    if (w->cat == SM4SH_ACMD_EFFECT) {
        if (a[0] != SM4SH_SOP_COSMETIC && a[0] != SM4SH_SOP_OTHER) return SM_SOP_NEXT;
        Sm4shVfxCmd c;
        if (sm4sh_vfx_cmd_parse(a, n, &c)) effect_row(w, frame, &c, nm);
        else if (nm && (strstr(nm, "EFFECT") || strstr(nm, "Effect") || strstr(nm, "Graphic"))) unlisted(w, op);
        return SM_SOP_NEXT;
    }
    VicFxEv *e = NULL;
    switch (op) {
    case OP_GENERATE_ARTICLE:
    case OP_GENERATE_ARTICLE_ENABLE:
        if (np >= 1 && (e = row(w, frame, VICFX_PROP, a, n))) e->id = (s32)p[0], e->a = -1;
        break;
    case OP_SET_ANCHORED_ARTICLE_ACTION:
        if (np >= 2 && (e = row(w, frame, VICFX_PROP, a, n))) e->id = (s32)p[0], e->a = (s32)p[1];
        break;
    case OP_REMOVE_ARTICLE:
        if (np >= 1 && (e = row(w, frame, VICFX_PROP_HIDE, a, n))) e->id = (s32)p[0];
        break;
    case OP_ARTICLE_VISIBILITY:
        if (np >= 2 && (e = row(w, frame, VICFX_VIS, a, n))) e->id = (s32)p[0], e->a = 2, e->b = (s32)p[1];
        break;
    case OP_VISIBILITY:
    case OP_ITEM_VISIBILITY:
    case OP_TAG_VISIBILITY:
        if (np >= 1 && (e = row(w, frame, VICFX_VIS, a, n))) e->a = op == OP_VISIBILITY ? 0 : op == OP_ITEM_VISIBILITY ? 1 : 3, e->b = (s32)p[0];
        break;
    case OP_MODEL_CHANGER:
        if (np >= 2 && (e = row(w, frame, VICFX_PART, a, n))) e->a = (s32)p[0], e->b = (s32)p[1];
        break;
    default:
        if (nm && (!strcmp(nm, "VIS_SET_DEFAULT") || !strcmp(nm, "VIS_BACK_DEFAULT"))) row(w, frame, VICFX_PART_REVERT, a, n);
        break;
    }
    return SM_SOP_NEXT;
}

// The motions: (the script's name, the pose name the live model and the bake play: models.c bake_demo, sm4sh_own_motion)
static const struct { const char *hash, *motion; } kS4FxMotions[] = {
    { "win1", "win1" }, { "win1wait", "win1_wait" }, { "win2", "win2" }, { "win2wait", "win2_wait" }, { "win3", "win3" },
    { "win3wait", "win3_wait" }, { "lose", "lose" }, { "wait1", "wait" },
    { "appealhir", "appeal_hi" }, { "appealsr", "appeal_s" }, { "appeallwr", "appeal_lw" },
};

s32 vicfx_collect_sm4sh(s32 kind, const char *fid, VicFxList *out, FILE *log)
{
    (void)fid;
    Sm4shFs *fs = sm4sh_loader_fs();
    if (!fs || kind < 0 || kind >= SM4SH_NKINDS_V117) return -1;
    const char *name = kSm4shKindNamesV117[kind];
    Sm4shFighter *f = calloc(1, sizeof *f);
    if (!f) return -1;
    s32 found = -1;
    if (sm4sh_fighter_load(fs, name, f)) {
        found = 0;
        u32 unl = 0, seen[24], nseen = 0;
        for (u32 k = 0; k < sizeof kS4FxMotions / sizeof kS4FxMotions[0]; k++) {
            const u32 h = sm4sh_crc32_lower(kS4FxMotions[k].hash);
            bool any = false;
            static const int kCats[3] = { SM4SH_ACMD_EFFECT, SM4SH_ACMD_GAME, SM4SH_ACMD_EXPRESSION };
            for (int c = 0; c < 3; c++) {
                const Script *s = sm4sh_fighter_script(f, kCats[c], h, kS4FxMotions[k].motion, NULL);
                if (!s) continue;
                any = true;
                S4FxWalk w;
                memset(&w, 0, sizeof w);
                w.out = out, w.motion = kS4FxMotions[k].motion, w.cat = kCats[c];
                vic_walk(s, 900.0F, s4fx_op, &w);
                sm4sh_script_free(s);
                unl += w.unlisted;
                for (u32 i = 0; i < w.nseen; i++) {
                    bool dup = false;
                    for (u32 j = 0; j < nseen && !dup; j++) dup = seen[j] == w.seen[i];
                    if (!dup && nseen < 24) seen[nseen++] = w.seen[i];
                }
            }
            if (any) {   // (a motion with no script: not listed, as the sounds' collector does)
                vicfx_list_mark(out, kS4FxMotions[k].motion);
                found++;
            }
        }
        if (log && unl) {
            fprintf(log, "victory fx: sm4sh %s: %u effect commands not played (", name, unl);
            for (u32 i = 0; i < nseen; i++) fprintf(log, "%s%s", i ? ", " : "", sm4sh_acmd_name(seen[i]) ? sm4sh_acmd_name(seen[i]) : "?");
            fprintf(log, ")\n");
        }
    } else if (log) fprintf(log, "victory fx: sm4sh %s: %s\n", name, f->err);
    sm4sh_fighter_free(f);
    free(f);
    return found;
}
