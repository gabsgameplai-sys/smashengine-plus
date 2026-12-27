// vicfxindex_ssb64.c — SSB64's collector of the victory (demo) motions' effects and objects (vicfxindex.h).
//
// SSB64's select and results screens play the demo statuses (dFT<F>SubMotionDescs 0..5: the wait, Win1..Win4, Lose), whose
// motion scripts live in overlay 1: ROM code, not a file the engine reads. As the sounds' collector (victoryx.c
// vic_collect_ssb64, gen/ssb64_victory.h) does, it reads a table the decomp's scripts were walked into
// (tools/sounds/ssb64_victory_fx_gen.py -> engine/games/ssb64/gen/ssb64_demo_events.h: the same walk and clock as the
// sounds', ref: src/ft/ftmain.c:ftMainParseMotionEvent), a row per cosmetic command:
//   38 / 39 MakeEffect / MakeEffectItemHold  effect (the four words in raw: the backend makes it, vicfx_ssb64.c)
//   40 SetModelPartID                       part (a joint, b its model part; -1 hidden)
//   41 ResetModelPartAll / 42 HideModelPartAll  part_revert / part_remove
//   43 SetTexturePartID                     face (a the texture part, b its texture: the eyes)
//   44 SetColAnim / 45 ResetColAnim         colour (id the colour animation, a its length; -1 the reset)
//   48 HideItem                             vis (a 0 the held item, b shown)
//   51 SetAfterImage                        trail (a the item swing, b the draw status: 0 off)
// The parts and the eyes are drawn by the body (ssb64_model.c ssb64_parts_demo_at, from the same table).
#include <stdio.h>
#include <string.h>

#include "gen/ssb64_demo_events.h"
#include "ssb64_model.h"
#include "vicfxindex.h"

// The effect kinds' names (ref: src/ef/efdef.h nEFKind*; ssb64_effect.h SSB64_EFK_*), those the demo scripts make and a few more.
static const char *efk_name(u32 id)
{
    switch (id) {
    case 0: return "DamageNormal";
    case 11: return "DustLight";
    case 12: return "DustLightRapid";
    case 13: return "DustHeavyDouble";
    case 15: return "DustHeavy";
    case 18: return "DustExpandSmall";
    case 19: return "DustDashSmall";
    case 28: return "SparkleWhite";
    case 29: return "SparkleWhiteMultiExplode";
    case 30: return "SparkleWhiteMulti";
    case 31: return "SparkleWhiteScale";
    case 42: return "FlashSmall";
    case 43: return "FlashMiddle";
    case 44: return "FlashLarge";
    default: return "";
    }
}

static s32 sx(u32 v, u32 bits) { return (s32)(v << (32 - bits)) >> (32 - bits); }

// One demo's commands as the motion `name`'s rows.
static void add_demo(s32 kind, s32 demo, const char *name, VicFxList *out, u32 *unknown)
{
    for (u32 i = 0; i < SSB64_DEMO_NEV; i++) {
        const SSB64DemoEv *d = &kSSB64DemoEv[i];
        if (d->kind != kind || d->demo != demo) continue;
        const u32 w = d->w[0], op = w >> 26;
        const f32 f = (f32)d->frame;
        VicFxEv *e = NULL;
        switch (op) {
        case 38: case 39:   // ref: ftMainParseMotionEvent nFTMotionEventEffect / EffectItemHold
            if (!(e = vicfx_list_add(out, name, f, VICFX_EFFECT))) return;
            e->id = (s32)((w >> 10) & 0x1FF);
            snprintf(e->name, sizeof e->name, "%s", efk_name((u32)e->id));
            e->bone = sx(w >> 19, 7);
            e->off[0] = (f32)(s16)(d->w[1] >> 16), e->off[1] = (f32)(s16)d->w[1], e->off[2] = (f32)(s16)(d->w[2] >> 16);
            e->follow = VICFX_PLACED, e->end = VICFX_END_LIFE;   // (the script's makers place their effects: none rides a joint)
            e->a = (s32)(w & 0x3FF), e->b = op == 39;             // the flag, item hold (the offset scaled by 1 / the size)
            break;
        case 40:
            if (!(e = vicfx_list_add(out, name, f, VICFX_PART))) return;
            e->a = e->bone = sx(w >> 19, 7), e->b = sx(w, 19);
            break;
        case 41: if (!(e = vicfx_list_add(out, name, f, VICFX_PART_REVERT))) return; break;
        case 42: if (!(e = vicfx_list_add(out, name, f, VICFX_PART_REMOVE))) return; break;
        case 43:
            if (!(e = vicfx_list_add(out, name, f, VICFX_FACE))) return;
            e->a = (s32)((w >> 20) & 0x3F), e->b = (s32)(w & 0x7F);
            break;
        case 44: case 45:
            if (!(e = vicfx_list_add(out, name, f, VICFX_COLOUR))) return;
            e->id = op == 44 ? (s32)((w >> 18) & 0xFF) : -1, e->a = op == 44 ? (s32)(w & 0x3FFFF) : 0;
            break;
        case 48:
            if (!(e = vicfx_list_add(out, name, f, VICFX_VIS))) return;
            e->a = 0, e->b = (w & 0x3FFFFFF) == 0;
            break;
        case 51:
            if (!(e = vicfx_list_add(out, name, f, VICFX_TRAIL))) return;
            e->a = (s32)((w >> 18) & 0xFF), e->b = sx(w, 18);
            break;
        default: unknown[op & 63]++; continue;
        }
        e->nraw = d->nw < VICFX_RAW ? d->nw : VICFX_RAW;
        memcpy(e->raw, d->w, sizeof *e->raw * e->nraw);
    }
    vicfx_list_mark(out, name);
}

s32 vicfx_collect_ssb64(s32 kind, const char *fid, VicFxList *out, FILE *log)
{
    (void)fid;
    if (kind < 0 || kind >= 12) return -1;   // (the twelve: the others have no demo motions of their own)
    // the pose names the live model and the bake play (models.c bake_demo): "selected" is the demo the select screen sets
    static const struct { const char *name; s32 demo; } kMotions[] = {
        { "wait", SSB64_DEMO_WAIT }, { "selected", -1 }, { "win1", SSB64_DEMO_WIN1 }, { "win2", SSB64_DEMO_WIN2 },
        { "win3", SSB64_DEMO_WIN3 }, { "win4", SSB64_DEMO_WIN4 }, { "lose", SSB64_DEMO_LOSE },
    };
    u32 unknown[64] = { 0 };
    s32 found = 0;
    for (u32 m = 0; m < sizeof kMotions / sizeof kMotions[0]; m++) {
        const s32 demo = kMotions[m].demo >= 0 ? kMotions[m].demo : ssb64_css_selected_demo(kind);
        add_demo(kind, demo, kMotions[m].name, out, unknown);
        found++;
    }
    for (u32 op = 0; log && op < 64; op++)
        if (unknown[op]) fprintf(log, "victory fx: ssb64 kind %d: command %u x%u not listed\n", (int)kind, (unsigned)op, (unsigned)unknown[op]);
    return found;
}
