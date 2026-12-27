// meleetool — inspect Melee disc data through the importer.
//   meleetool ISO info                  game id, revision
//   meleetool ISO common                PlCo.dat ftCommonData highlights
//   meleetool ISO fighter FILE ROOT     attributes of a fighter, e.g. PlFx.dat ftDataFox
//   meleetool ISO roots FILE            list a .dat file's public roots
//   meleetool ISO actions FILE ROOT     a fighter's action table (animation offset/size, flags)
//   meleetool ISO clip FILE_AJ FILE ROOT ACTION [JOINT]
//                                       decode one action's animation: header, tracks, and the
//                                       translation of JOINT per frame (default TransN, from
//                                       PlCo.dat ftPartsTable for the action's fighter kind),
//                                       e.g. clip PlFxAJ.dat PlFx.dat ftDataFox 11
//   meleetool ISO parts KIND            PlCo.dat ftPartsTable[KIND]: generic part -> joint index
//                                       (KIND is FighterKind: 1 Fox, 0x12 Marth)
//   meleetool ISO clips FILE_AJ FILE ROOT
//                                       decode every action's animation; one summary line each
//   meleetool ISO script FILE ROOT ACTION [FRAMES]
//                                       an action's subaction script as core IR, then the frames its
//                                       ops fire on when run by the core VM with Melee's entry timing at
//                                       rate 1 (frame 1 = the frame the action is entered), e.g.
//                                       script PlFx.dat ftDataFox 46
//   meleetool ISO scripts [FILE ROOT]   translate every action's script of one fighter, or of all 33
//                                       fighter files; report decode problems
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gen/melee_data.h"
#include "melee_anim.h"
#include "melee_dat.h"
#include "melee_fighters.h"
#include "melee_iso.h"
#include "melee_script.h"
#include "sm_entity.h"
#include "sm_sim.h"

static bool load(GcIso *iso, DataArena *a, const char *file, MeleeDat *d)
{
    u32 size;
    u8 *buf = gciso_read(iso, file, &size);
    if (!buf) { fprintf(stderr, "meleetool: %s not on the disc\n", file); return false; }
    bool ok = melee_dat_load(a, buf, size, d);
    free(buf);
    if (!ok) fprintf(stderr, "meleetool: %s is not an HSD archive\n", file);
    return ok;
}

// Entry i of a fighter's action table, or NULL past its end (the table has no count; it ends where
// the names stop being "Ply..." strings in the archive).
static const u8 *action_entry(const DataArena *a, DataAddr tab, int i, const char **name)
{
    DataAddr e = tab + (u32)i * Fighter_WaitAnimData_SIZE;
    if (e + Fighter_WaitAnimData_SIZE - SM_DATA_BASE > a->used) return NULL;
    const u8 *p = data_ptr(a, e);
    DataAddr nm = Fighter_WaitAnimData_x0_v(p);
    *name = "(none)";
    if (nm) {
        if (nm < SM_DATA_BASE || nm - SM_DATA_BASE >= a->used) return NULL;
        *name = (const char *)data_ptr(a, nm);
        if (strncmp(*name, "Ply", 3)) return NULL;
    }
    return p;
}

static const char *const kChannel[SM_CH_COUNT] = { "rotX", "rotY", "rotZ", "traX", "traY", "traZ", "scaX", "scaY", "scaZ" };

static void print_info(const MeleeClipInfo *in)
{
    printf("root %s\n", in->root);
    printf("frames %.9g  type %d  flags %08x  joints %u  fobjs %u\n", in->frames, in->tree_type, in->tree_flags,
           in->njoints, in->nfobj);
    printf("op runs: CON %u LIN %u SPL0 %u SPL %u SLP %u KEY %u  invalid %u\n", in->op_count[1], in->op_count[2],
           in->op_count[3], in->op_count[4], in->op_count[5], in->op_count[6], in->unknown_ops);
    printf("skipped tracks %u (obj_type mask %llx)  one-key streams %u  key flushes %u  overruns %u\n", in->skipped_tracks,
           (unsigned long long)in->skipped_types, in->none_interp, in->key_flushes, in->overruns);
    printf("startframe %d..%d  last key reached at %.9g..%.9g\n", in->startframe_min, in->startframe_max,
           in->track_end_min, in->track_end_max);
}

// PlCo.dat's per-kind tables: pData[4] ftPartsTable, pData[5] optional parts.
typedef struct KindTables {
    DataAddr parts, opt;
} KindTables;

static KindTables kind_tables(const DataArena *a, DataAddr pdata, u32 kind)
{
    KindTables k = { 0, 0 };
    if (!pdata || kind > 0x21) return k;   // 0x21: "Taro", the generic body of thrown-victim animations
    const u8 *p = data_ptr(a, pdata);
    k.parts = be_u32(data_ptr(a, be_u32(p + 4 * 4) + 4 * kind));
    DataAddr opt_tab = be_u32(p + 5 * 4);
    k.opt = opt_tab ? be_u32(data_ptr(a, opt_tab + 4 * kind)) : 0;
    return k;
}

static int cmd_clip(GcIso *iso, DataArena *a, char **argv, int argc, bool all)
{
    MeleeDat d, co;
    if (!load(iso, a, "PlCo.dat", &co)) return 1;
    DataAddr pdata = melee_dat_root(&co, "ftLoadCommonData");
    if (!load(iso, a, argv[4], &d)) return 1;
    DataAddr root = melee_dat_root(&d, argv[5]);
    if (!root) { fprintf(stderr, "meleetool: no root %s\n", argv[5]); return 1; }
    DataAddr tab = ftData_xC_v(data_ptr(a, root));
    u32 ajsize;
    u8 *aj = gciso_read(iso, argv[3], &ajsize);
    if (!aj) { fprintf(stderr, "meleetool: %s not on the disc\n", argv[3]); return 1; }

    int first = all ? 0 : atoi(argv[6]);
    int joint = (!all && argc > 7) ? atoi(argv[7]) : -1;
    int bad = 0, elsewhere = 0, decoded = 0;
    for (int i = first;; i++) {
        const char *name;
        const u8 *e = action_entry(a, tab, i, &name);
        if (!e) {
            if (!all) { fprintf(stderr, "meleetool: no action %d\n", i); free(aj); return 1; }
            break;
        }
        u32 off = (u32)Fighter_WaitAnimData_x4(e), size = (u32)Fighter_WaitAnimData_x8(e);
        if (size == 0) {
            if (!all) { fprintf(stderr, "meleetool: action %d has no animation\n", i); free(aj); return 1; }
            continue;
        }
        if (off + size > ajsize || off + size < off) { printf("%3d bad range %x+%x\n", i, off, size); bad++; continue; }
        // The FigaTree's fighter kind is the low 6 bits of the action flags (Fighter.x597_bits).
        u32 aflags = (u32)Fighter_WaitAnimData_x10_animCurrFlags(e);
        KindTables kt = kind_tables(a, pdata, aflags & 0x3F);
        u16 map[256];
        u32 nmap = kt.parts ? melee_anim_node_map(a, kt.opt, FighterPartsTable_parts_num(data_ptr(a, kt.parts)), aflags,
                                                  map, 256)
                            : 0;
        MeleeClipInfo in = { 0 };
        const Clip *c = melee_clip_load_mapped(a, aj, off, size, kt.parts ? map : NULL, nmap, &in);
        if (!c) {
            // Result-screen/intro/ending animations (Win*, Selected*, Intro*, Ending) index another AJ file.
            printf("%3d %s: not a FigaTree at %x+%x in this file\n", i, name, off, size);
            elsewhere++;
            if (!all) return 1;
            continue;
        }
        decoded++;
        // NODE/BRANCH (visibility) tracks are expected; PATH (4) would move the joint and is not decoded.
        // The node count must equal the joints the map says this action animates.
        bool map_ok = kt.parts && nmap == in.njoints;
        bool clean = map_ok && !in.unknown_ops && !(in.skipped_types & (1ull << 4)) && !in.none_interp && !in.overruns;
        if (!clean) bad++;
        if (all) {
            printf("%3d %-6s frames %5.1f  keys-end %5.1f..%5.1f  tracks %3u  CON %3u LIN %3u SPL0 %3u SPL %4u SLP %2u KEY %u  "
                   "sf %d..%d  nodes %u/%u  bad %u/%u/%u/%u  %s\n",
                   i, clean ? "ok" : "ISSUE", in.frames, in.track_end_min, in.track_end_max, c->ntracks, in.op_count[1],
                   in.op_count[2], in.op_count[3], in.op_count[4], in.op_count[5], in.op_count[6], in.startframe_min, in.startframe_max, in.njoints, nmap, in.unknown_ops,
                   in.skipped_tracks, in.none_interp, in.overruns, name);
            continue;
        }
        print_info(&in);
        printf("action flags %08x (kind %u, part bits %03x)  length %.9g  loops %d\n", aflags, aflags & 0x3F,
               (aflags >> 9) & 0x1FFF, c->length, c->loops);
        printf("node -> joint map: %u joints for %u nodes%s\n", nmap, in.njoints, map_ok ? "" : "  MISMATCH");
        if (joint < 0) joint = kt.parts ? be_u8(data_ptr(a, FighterPartsTable_part_to_joint_v(data_ptr(a, kt.parts))) + 1) : 1;
        printf("tracks %u:\n", c->ntracks);
        for (u16 t = 0; t < c->ntracks; t++) {
            const AnimTrack *tr = &c->tracks[t];
            int nk[4] = { 0 };
            for (u16 s = 0; s < tr->nseg; s++) nk[tr->seg[s].kind & 3]++;
            printf("  joint %2u %s  segs %3u (step %d lin %d cubic %d)  v(0) %.6g  v(end) %.6g\n", tr->joint,
                   kChannel[tr->channel], tr->nseg, nk[SM_SEG_STEP], nk[SM_SEG_LINEAR], nk[SM_SEG_CUBIC],
                   anim_track_eval(tr, 0.0F), anim_track_eval(tr, c->length));
        }
        const AnimTrack *tx = anim_find_track(c, (u16)joint, SM_CH_TRA_X), *ty = anim_find_track(c, (u16)joint, SM_CH_TRA_Y),
                        *tz = anim_find_track(c, (u16)joint, SM_CH_TRA_Z);
        printf("joint %d%s translation per frame (x y z, then dz from previous frame):\n", joint,
               argc > 7 ? "" : " (TransN)");
        f32 pz = 0.0F;
        for (int fr = 0; fr <= (int)c->length; fr++) {
            f32 x = anim_track_eval(tx, (f32)fr), y = anim_track_eval(ty, (f32)fr), z = anim_track_eval(tz, (f32)fr);
            printf("  %3d  %10.4f %10.4f %10.4f   %+8.4f\n", fr, x, y, z, fr ? z - pz : 0.0F);
            pz = z;
        }
        break;
    }
    if (all)
        printf("%d animation(s) decoded, %d with issues (node count != joint map, or bad = invalid ops / PATH tracks / "
               "one-key streams / overruns); %d not in this file\n", decoded, bad, elsewhere);
    free(aj);
    return 0;
}

// --- scripts ------------------------------------------------------------------------------------

static const Script *g_tl_script;
static int g_tl_frame;

static void tl_op(World *w, Entity *e, u32 op, const u32 *args, u32 nargs)
{
    (void)w, (void)e, (void)op, (void)nargs;
    u32 pc = (u32)(args - g_tl_script->words) - 2;
    printf("  frame %3d (anim %3d)  ", g_tl_frame, g_tl_frame - 1);
    melee_script_dump_insn(stdout, g_tl_script, pc);
    printf("\n");
}

// Run the script on the core VM: Melee entry (timer = -anim_start, first step on the entry frame),
// rate 1, the animation frame = frames since entry (no wrap). The VM runs inside a Sim, so the
// script goes into a one-script MatchAssets (as a copy; the caller keeps its own).
static void script_timeline(const Script *s, int frames)
{
    static GameModule gm = { .name = "meleetool", .id = SM_GAME_MELEE, .script_op = tl_op };
    MatchAssets a;
    match_assets_init(&a);
    match_assets_add_game(&a, &gm);
    Script *copy = calloc(1, sizeof *copy);
    u32 *words = malloc(sizeof *words * (s->nwords ? s->nwords : 1));
    memcpy(words, s->words, sizeof *words * s->nwords);
    copy->name = s->name;
    copy->nwords = s->nwords;
    copy->words = words;
    ScriptId id = match_assets_add_script(&a, copy);
    static Sim sim;
    sim_init(&sim, &a, 0, 1);
    Entity *e = world_spawn(&sim.world, SM_KIND_NONE, &gm);
    g_tl_script = world_script(&sim.world, id);
    ScriptThread *th = &e->scripts[0];
    script_start(th, id, 0.0F, 0.0F, false);
    for (int f = 0; f < frames && th->script; f++) {
        u32 before[4];
        memcpy(before, e->sm.script_flags, sizeof before);
        g_tl_frame = f + 1;
        script_step(&sim.world, e, th, 1.0F, (f32)f);
        for (int i = 0; i < 4; i++)
            if (e->sm.script_flags[i] != before[i]) printf("  frame %3d (anim %3d)  cmd_vars[%d] = %u\n", f + 1, f, i, e->sm.script_flags[i]);
        if (!th->script) printf("  frame %3d (anim %3d)  (end)\n", f + 1, f);
    }
    match_assets_free(&a);
}

// Whether execution from pc reaches a WAIT_LOOP before any time-advancing wait. From the entry (frame
// 0), or from a WAIT_LOOP's resumption (frame < rate), the core VM's SSB64 semantics resume such a
// WAIT_LOOP at once where Melee's interpreter ends the step and waits for the next wrap; from a
// resumption it spins within one step until the 4096-op guard.
static bool reaches_wait_loop_untimed(const Script *s, u32 pc)
{
    u32 ret[8], sp = 0;
    for (int n = 0; n < 512 && pc < s->nwords; n++) {
        u32 h = s->words[pc], op = SM_SCRIPT_OP(h), na = SM_SCRIPT_NARGS(h);
        u32 a0 = na ? s->words[pc + 1] : 0;
        f32 f;
        memcpy(&f, &a0, 4);
        switch (op) {
        case SOP_WAIT_LOOP: return true;
        case SOP_WAIT_REL: if (f > 0.0F) return false; break;
        case SOP_WAIT_ABS: if (f > 0.0F) return false; break;   // frame here is < rate (<= 1)
        case SOP_END: return false;
        case SOP_GOTO: pc = a0; continue;
        case SOP_CALL: if (sp < 8) ret[sp++] = pc + 1 + na; pc = a0; continue;
        case SOP_RETURN: if (!sp) return false; pc = ret[--sp]; continue;
        default: break;
        }
        pc += 1 + na;
    }
    return false;
}

static int cmd_scripts(GcIso *iso, DataArena *a, const char *file, const char *rootname, MeleeScriptDiag *tot,
                       int *nhazard)
{
    MeleeDat d;
    if (!load(iso, a, file, &d)) return 1;
    DataAddr root = melee_dat_root(&d, rootname);
    if (!root) { fprintf(stderr, "meleetool: no root %s in %s\n", rootname, file); return 1; }
    DataAddr tab = ftData_xC_v(data_ptr(a, root));
    MeleeScriptDiag fd;
    memset(&fd, 0, sizeof fd);
    int nact = 0, nscript = 0, haz = 0;
    const char *nm;
    const u8 *e;
    for (int i = 0; (e = action_entry(a, tab, i, &nm)); i++) {
        nact++;
        DataAddr sa = Fighter_WaitAnimData_xC_v(e);
        if (!sa) continue;
        MeleeScriptDiag before = fd;
        const Script *s = melee_script_translate(a, sa, nm, &fd);
        nscript++;
        if (fd.unknown_ops != before.unknown_ops || fd.overruns != before.overruns || fd.bad_ptrs != before.bad_ptrs ||
            fd.unterminated != before.unterminated)
            printf("  %s action %d %s: decode problem (first bad op %02x at %08x)\n", file, i, nm, fd.first_bad_op,
                   fd.first_bad_at);
        if (fd.sfx_len_mismatch != before.sfx_len_mismatch)
            printf("  %s action %d %s: SFX command with a 1-word behaviour\n", file, i, nm);
        if (reaches_wait_loop_untimed(s, 0)) {
            printf("  %s action %d %s: reaches WAIT_LOOP on the entry frame without a timed wait\n", file, i, nm);
            haz++;
        }
        for (u32 pc = 0; pc < s->nwords; pc += 1 + SM_SCRIPT_NARGS(s->words[pc]))
            if (SM_SCRIPT_OP(s->words[pc]) == SOP_WAIT_LOOP &&
                reaches_wait_loop_untimed(s, pc + 1 + SM_SCRIPT_NARGS(s->words[pc]))) {
                printf("  %s action %d %s: WAIT_LOOP at IR %u loops back to WAIT_LOOP without a timed wait\n", file, i,
                       nm, pc);
                haz++;
            }
        melee_script_free(s);
    }
    printf("%-9s %3d actions, %3d scripts, %5u commands; unknown %u overrun %u bad-ptr %u unterminated %u "
           "sfx-1-word %u wait-loop-spin %d goto-null %u\n",
           file, nact, nscript, fd.commands, fd.unknown_ops, fd.overruns, fd.bad_ptrs, fd.unterminated,
           fd.sfx_len_mismatch, haz, fd.null_targets);
    tot->commands += fd.commands;
    for (int i = 0; i < 64; i++) tot->op_count[i] += fd.op_count[i];
    tot->unknown_ops += fd.unknown_ops;
    tot->overruns += fd.overruns;
    tot->bad_ptrs += fd.bad_ptrs;
    tot->null_targets += fd.null_targets;
    tot->unterminated += fd.unterminated;
    tot->sfx_len_mismatch += fd.sfx_len_mismatch;
    *nhazard += haz;
    return 0;
}

static int cmd_script(GcIso *iso, DataArena *a, char **argv, int argc)
{
    MeleeDat d;
    if (!load(iso, a, argv[3], &d)) return 1;
    DataAddr root = melee_dat_root(&d, argv[4]);
    if (!root) { fprintf(stderr, "meleetool: no root %s\n", argv[4]); return 1; }
    DataAddr tab = ftData_xC_v(data_ptr(a, root));
    int want = atoi(argv[5]);
    const char *nm;
    const u8 *e = NULL;
    for (int i = 0; i <= want; i++)
        if (!(e = action_entry(a, tab, i, &nm))) { fprintf(stderr, "meleetool: no action %d\n", want); return 1; }
    DataAddr sa = Fighter_WaitAnimData_xC_v(e);
    printf("action %d %s  script %08x\n", want, nm, sa);
    if (!sa) return 0;
    MeleeScriptDiag diag;
    memset(&diag, 0, sizeof diag);
    const Script *s = melee_script_translate(a, sa, nm, &diag);
    printf("%u commands -> %u IR words; unknown %u overrun %u bad-ptr %u unterminated %u\n", diag.commands, s->nwords,
           diag.unknown_ops, diag.overruns, diag.bad_ptrs, diag.unterminated);
    melee_script_dump(stdout, s);
    printf("timeline (core VM, Melee entry, rate 1; frame 1 = the entry frame, which shows anim frame 0):\n");
    script_timeline(s, argc > 6 ? atoi(argv[6]) : 120);
    melee_script_free(s);
    return 0;
}

// A fighter's articles (ftData.x48_items): each one's common and special attributes (as floats),
// model root and every state's item command script (ref: it/types.h Article, ItemStateDesc).
static int cmd_items(GcIso *iso, DataArena *a, char **argv, int n)
{
    MeleeDat d;
    if (!load(iso, a, argv[3], &d)) return 1;
    DataAddr root = melee_dat_root(&d, argv[4]);
    if (!root) { fprintf(stderr, "meleetool: no root %s\n", argv[4]); return 1; }
    DataAddr items = ftData_x48_items_v(data_ptr(a, root));
    for (int i = 0; items && i < n; i++) {
        DataAddr ar = be_u32(data_ptr(a, items + 4u * (u32)i));
        printf("article %d at %08x\n", i, ar);
        if (!ar) continue;
        const u8 *p = data_ptr(a, ar);
        DataAddr common = Article_x0_common_attr_v(p), special = Article_x4_specialAttributes_v(p);
        if (common) printf("  common: flags %02x %02x scale %.9g\n", be_u8(data_ptr(a, common)), be_u8(data_ptr(a, common) + 1),
                           ItemAttr_x60_scale(data_ptr(a, common)));
        if (common) printf("  destroy: gfx %#x sfx %#x | break: gfx %#x sfx %#x\n", (u32)be_s32(data_ptr(a, common) + ItemAttr_destroy_gfx_OFF),
                           (u32)be_s32(data_ptr(a, common) + ItemAttr_destroy_sfx_OFF), (u32)ItemAttr_x68(data_ptr(a, common)),
                           (u32)ItemAttr_x7C(data_ptr(a, common)));
        if (special) {
            printf("  special:");
            for (int k = 0; k < 28; k++) printf(" %.6g", be_f32(data_ptr(a, special) + 4u * (u32)k));
            printf("\n");
        }
        DataAddr states = Article_xC_itemStates_v(p);
        for (u32 s = 0; states && s < 8; s++) {
            const u8 *sd = data_ptr(a, states + s * ItemStateDesc_SIZE);
            DataAddr sc = ItemStateDesc_xC_script_v(sd);
            printf("  state %u: anim %08x script %08x\n", s, ItemStateDesc_x0_anim_joint_v(sd), sc);
            if (!sc) continue;
            const Script *scr = melee_item_script_translate(a, sc, "item", NULL);
            melee_script_dump(stdout, scr);
            melee_script_free(scr);
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    char err[256];
    if (argc < 3) { fputs("usage: meleetool ISO (info | common | itco | fighter FILE ROOT | roots FILE | actions FILE ROOT | parts KIND |\n"
              "                     clip FILE_AJ FILE ROOT ACTION [JOINT] | clips FILE_AJ FILE ROOT |\n"
              "                     script FILE ROOT ACTION [FRAMES] | scripts [FILE ROOT])\n", stderr); return 2; }
    GcIso *iso = gciso_open(argv[1], err, sizeof err);
    if (!iso) { fprintf(stderr, "meleetool: %s\n", err); return 1; }
    DataArena a;
    data_arena_init(&a, 64u << 20);
    MeleeDat d;

    if (!strcmp(argv[2], "info")) {
        printf("%s revision %d\n", gciso_game_id(iso), gciso_revision(iso));
    } else if (!strcmp(argv[2], "roots") && argc == 4) {
        if (!load(iso, &a, argv[3], &d)) return 1;
        for (u32 i = 0; i < d.nroots; i++) printf("%s\n", d.root_names[i]);
    } else if (!strcmp(argv[2], "actions") && argc == 5) {
        if (!load(iso, &a, argv[3], &d)) return 1;
        DataAddr root = melee_dat_root(&d, argv[4]);
        if (!root) { fprintf(stderr, "meleetool: no root %s\n", argv[4]); return 1; }
        DataAddr tab = ftData_xC_v(data_ptr(&a, root));
        const char *nm;
        const u8 *e;
        for (int i = 0; (e = action_entry(&a, tab, i, &nm)); i++) {
            printf("%3d off 0x%06x size 0x%05x script %08x flags %08x %s\n", i, Fighter_WaitAnimData_x4(e),
                   Fighter_WaitAnimData_x8(e), Fighter_WaitAnimData_xC_v(e), Fighter_WaitAnimData_x10_animCurrFlags(e), nm);
        }
    } else if (!strcmp(argv[2], "clip") && (argc == 7 || argc == 8)) {
        if (cmd_clip(iso, &a, argv, argc, false)) return 1;
    } else if (!strcmp(argv[2], "clips") && argc == 6) {
        if (cmd_clip(iso, &a, argv, argc, true)) return 1;
    } else if (!strcmp(argv[2], "script") && (argc == 6 || argc == 7)) {
        if (cmd_script(iso, &a, argv, argc)) return 1;
    } else if (!strcmp(argv[2], "items") && argc == 6) {
        if (cmd_items(iso, &a, argv, atoi(argv[5]))) return 1;
    } else if (!strcmp(argv[2], "scripts") && (argc == 3 || argc == 5)) {
        MeleeScriptDiag tot;
        memset(&tot, 0, sizeof tot);
        int haz = 0, files = 0;
        if (argc == 5) {
            if (cmd_scripts(iso, &a, argv[3], argv[4], &tot, &haz)) return 1;
            files = 1;
        } else {
            for (int i = 0; i < SM_ARRAY_COUNT(kMeleeFighters); i++) {
                data_arena_free(&a);
                data_arena_init(&a, 64u << 20);
                if (!cmd_scripts(iso, &a, kMeleeFighters[i].file, kMeleeFighters[i].root, &tot, &haz)) files++;
            }
        }
        printf("total: %d files, %u commands; unknown %u overrun %u bad-ptr %u unterminated %u sfx-1-word %u "
               "wait-loop-spin %d goto-null %u\nby opcode:", files, tot.commands, tot.unknown_ops, tot.overruns,
               tot.bad_ptrs, tot.unterminated, tot.sfx_len_mismatch, haz, tot.null_targets);
        for (int i = 0; i < 64; i++)
            if (tot.op_count[i]) printf("%s%02X %s %u", i % 6 ? "  " : "\n  ", i, melee_cmd_name((u32)i), tot.op_count[i]);
        printf("\n");
    } else if (!strcmp(argv[2], "parts") && argc == 4) {
        if (!load(iso, &a, "PlCo.dat", &d)) return 1;
        const u8 *pdata = data_ptr(&a, melee_dat_root(&d, "ftLoadCommonData"));
        DataAddr tabs = be_u32(pdata + 4 * 4);   // pData[4] = ftPartsTable
        const u8 *t = data_ptr(&a, be_u32(data_ptr(&a, tabs + 4 * (u32)strtol(argv[3], NULL, 0))));
        u32 n = FighterPartsTable_parts_num(t);
        const u8 *p2j = data_ptr(&a, FighterPartsTable_part_to_joint_v(t));
        const u8 *j2p = data_ptr(&a, FighterPartsTable_joint_to_part_v(t));
        printf("parts_num %u\npart -> joint:", n);
        for (u32 i = 0; i < 0x36; i++) printf("%s%u:%u", i % 16 ? " " : "\n  ", i, p2j[i]);
        printf("\njoint -> part:");
        for (u32 i = 0; i < n; i++) printf("%s%u:%u", i % 16 ? " " : "\n  ", i, j2p[i]);
        printf("\n");
    } else if (!strcmp(argv[2], "common")) {
        if (!load(iso, &a, "PlCo.dat", &d)) return 1;
        DataAddr root = melee_dat_root(&d, "ftLoadCommonData");
        const u8 *c = data_ptr(&a, be_u32(data_ptr(&a, root)));   // pData[0] = p_ftCommonData
        printf("stick deadzones h/v %.9g %.9g  smash h/v %.9g %.9g\n", ftCommonData_horizontal_stick_deadzone(c),
               ftCommonData_vertical_stick_deadzone(c), ftCommonData_horizontal_stick_smash_deadzone(c),
               ftCommonData_vertical_stick_smash_deadzone(c));
        printf("dash smash threshold %.9g window %d  tap jump threshold %.9g\n", ftCommonData_dash_smash_stick_threshold(c),
               ftCommonData_dash_smash_window(c), ftCommonData_tap_jump_threshold(c));
        printf("friction when above walk speed %.9g  walk thresholds %.9g %.9g %.9g\n",
               ftCommonData_friction_when_above_walk_speed(c), ftCommonData_walk_stick_threshold(c),
               ftCommonData_walk_middle_animation_stick_threshold(c), ftCommonData_walk_fast_stick_threshold(c));
    } else if (!strcmp(argv[2], "itco")) {
        // The common items' data (ItCo: itPublicData x0 ItemCommonData, x4 the common kinds' Articles; ref: it/item.c)
        if (!load(iso, &a, "ItCo.usd", &d) && !load(iso, &a, "ItCo.dat", &d)) return 1;
        DataAddr pub = melee_dat_root(&d, "itPublicData");
        const u8 *c = data_ptr(&a, be_u32(data_ptr(&a, pub)));
        printf("max common %d  lifetime %u  blink below %u every %d  throw-break %02x  spawn drift %.9g\n", ItemCommonData_x0(c),
               ItemCommonData_x30_lifetime(c), ItemCommonData_x34(c), ItemCommonData_x44_float(c), ItemCommonData_x48_byte(c),
               ItemCommonData_x54_float(c));
        for (int f = 0; f < 5; f++) printf("freq %d: spawn every %d .. %d\n", f, ItemCommonData_xFC(c, 2 * f), ItemCommonData_xFC(c, 2 * f + 1));
        printf("monster cap x14 %d  odds x124 %d  weights x128 %d %d %d %d\n", ItemCommonData_x14(c), ItemCommonData_x124(c),
               ItemCommonData_x128(c, 0), ItemCommonData_x128(c, 1), ItemCommonData_x128(c, 2), ItemCommonData_x128(c, 3));
        DataAddr list = be_u32(data_ptr(&a, pub) + 4);
        for (u32 k = 0; k < 0x23; k++) {
            DataAddr ar = be_u32(data_ptr(&a, list + 4 * k));
            if (!ar) continue;
            DataAddr ca = be_u32(data_ptr(&a, ar));
            if (!ca) continue;
            const u8 *ia = data_ptr(&a, ca);
            printf("kind %2u: heavy %u use %u hold %u  fall %.9g max %.9g  x18 %.9g  bounce %.9g stop %.9g  scale %.9g  spin %.9g\n", k,
                   ItemAttr_x0_is_heavy(ia), ItemAttr_x0_78(ia), ItemAttr_x0_hold_kind(ia), ItemAttr_x10_fall_speed(ia),
                   ItemAttr_x14_fall_speed_max(ia), ItemAttr_x18(ia), ItemAttr_x58(ia), ItemAttr_x5c(ia), ItemAttr_x60_scale(ia),
                   ItemAttr_xC_spin_speed(ia));
            printf("         x20 box %.9g %.9g %.9g %.9g  x40 ecb %.9g %.9g %.9g %.9g  x1_4 %u  nudge %.9g\n", ItemAttr_x20_top(ia),
                   ItemAttr_x20_bottom(ia), ItemAttr_x20_right(ia), ItemAttr_x20_left(ia), be_f32(ia + 0x40), be_f32(ia + 0x44),
                   be_f32(ia + 0x48), be_f32(ia + 0x4C), ItemAttr_x1_4(ia), ItemCommonData_x7C_float(c));
            // the kind's special attributes (Article x4), raw words (as s32 and as f32)
            DataAddr sp = be_u32(data_ptr(&a, ar) + 4);
            if (sp) {
                printf("         special:");
                for (u32 o = 0; o < 0x40; o += 4) printf(" %x:%d/%.6g", o, be_s32(data_ptr(&a, sp + o)), be_f32(data_ptr(&a, sp + o)));
                printf("\n");
            }
        }
    } else if (!strcmp(argv[2], "fighter") && argc == 5) {
        if (!load(iso, &a, argv[3], &d)) return 1;
        DataAddr root = melee_dat_root(&d, argv[4]);
        if (!root) { fprintf(stderr, "meleetool: no root %s\n", argv[4]); return 1; }
        const u8 *attr = data_ptr(&a, ftData_x0_v(data_ptr(&a, root)));
        printf("walk max %.9g  dash initial %.9g  run max %.9g  friction %.9g\n", ftCo_DatAttrs_walk_max_vel(attr),
               ftCo_DatAttrs_dash_initial_velocity(attr), ftCo_DatAttrs_dash_max_velocity(attr),
               ftCo_DatAttrs_ground_friction(attr));
        printf("jumpsquat %.9g  jump v %.9g  hop v %.9g  jumps %d  air jump mul %.9g\n",
               ftCo_DatAttrs_jump_startup_time(attr), ftCo_DatAttrs_jump_v_initial_velocity(attr),
               ftCo_DatAttrs_hop_v_initial_velocity(attr), ftCo_DatAttrs_max_jumps(attr),
               ftCo_DatAttrs_air_jump_v_multiplier(attr));
        printf("gravity %.9g  terminal %.9g  fast fall %.9g  air drift max %.9g  weight %.9g  scale %.9g\n",
               ftCo_DatAttrs_gravity(attr), ftCo_DatAttrs_terminal_velocity(attr), ftCo_DatAttrs_fast_fall_velocity(attr),
               ftCo_DatAttrs_air_drift_max(attr), ftCo_DatAttrs_weight(attr), ftCo_DatAttrs_model_scaling(attr));
    } else {
        fputs("bad arguments\n", stderr);
        return 2;
    }
    gciso_close(iso);
    return 0;
}
