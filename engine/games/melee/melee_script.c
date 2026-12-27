// melee_script.c — Melee subaction scripts -> the core script VM (see melee_script.h).
//
// Command lengths: 0x00-0x09 from lbcommand.c (05 and 07 carry a pointer word), 0x0A-0x3A from
// ftaction.c:ftAction_803C0870, the table the game itself uses to step over commands
// (ftAction_8007349C). Field layouts come from the decomp's command structs (lb/types.h) through
// the generated accessors in gen/melee_data.h.
//
// Timing (ref: ftaction.c:ftAction_80073240, fighter.c:Fighter_ChangeMotionState) matches the core
// VM (timer -= rate, run while <= 0, carry the remainder; async wait = n - frame) except:
//  - Entry. Melee sets timer = -anim_start and runs the first step (timer -= rate) immediately, one
//    rate earlier than SSB64's anim_rate - frame_begin. Start threads with
//    script_start(th, s, 0.0F, anim_start, ff), whose timer is exactly -anim_start.
//  - Command 08 ends the step (the interpreter's do-while stops on timer == F32_MAX), where SSB64
//    re-checks the animation frame at once. It is emitted as SOP_WAIT_LOOP with a0 = 1; the VM
//    currently ignores a0 (see the core proposal in the import report).
//  - The frame the VM needs is the game's frame_count = cur_anim_frame + fp->x898_unk (x898 grows
//    by each wrap when the action flags' x594_b2 is set): the module passes that as anim_frame.
#include "melee_script.h"

#include <stdlib.h>
#include <string.h>

#include "gen/melee_data.h"

// Words per fighter command 0x0A..0x3A (ftAction_803C0870).
static const u8 kFtWords[0x3B - 0x0A] = {
    5, 5, 1, 1, 1, 1, 1, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 3, 1, 1, 1, 7, 4, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 3, 3, 2, 1, 4,
};

enum {
    CMD_END = 0x00, CMD_SYNC = 0x01, CMD_ASYNC = 0x02, CMD_LOOP = 0x03, CMD_LOOPEND = 0x04, CMD_CALL = 0x05,
    CMD_RETURN = 0x06, CMD_GOTO = 0x07, CMD_ANIMEND = 0x08, CMD_LAST = 0x3A,
};

static const char *const kCmdNames[CMD_LAST + 1] = {
    "End", "SyncTimer", "AsyncTimer", "SetLoop", "ExecLoop", "Subroutine", "Return", "Goto", "WaitAnimEnd",
    "BgFlash", "GFX", "Hitbox", "HitboxDamage", "HitboxSize", "HitboxFlag", "HitboxRemove", "HitboxClear",
    "SFX", "SmashVoice", "SetCmdVar", "ThrowFlag14", "ThrowFlag15", "ThrowFlag16", "IASA", "ThrowFlag18",
    "GroundAir", "BodyState", "HurtboxAll", "HurtboxBone", "JabCombo", "JabRapid", "ModelVariant",
    "ModelRestore", "ModelHideAll", "ThrowHitbox", "ItemVisible", "ArticleVisible", "FighterVisible",
    "RandomSFX", "PositionalSFX", "TexAnim", "PartAnim", "ItemAnimRate", "Rumble", "RumbleStop", "SwordItem",
    "ColAnim", "ColAnimReset", "ShadowOff", "Afterimage", "Dynamics", "SelfDamage", "JointFlags",
    "KirbyHatFlag", "FootstepFX", "LandingFX", "SmashCharge", "Vibrate", "DynamicsWind",
};

const char *melee_cmd_name(u32 opcode) { return opcode <= CMD_LAST ? kCmdNames[opcode] : "?"; }

static u32 cmd_words(u32 op)
{
    if (op == CMD_CALL || op == CMD_GOTO) return 2;
    if (op < 0x0A) return 1;
    return kFtWords[op - 0x0A];
}

// Item commands 0x0A..0x19 (ref: it/itanimlist.c: how far each handler advances cmd->u). The
// sound command 0x10 (it_8027978C) reads a sub-opcode: 0-2 and 10-11 take 3 words, others 2.
#define ITEM_CMD_LAST 0x19
static u32 item_cmd_words(u32 op, const u8 *p)
{
    if (op == CMD_CALL || op == CMD_GOTO) return 2;
    if (op < 0x0A) return 1;
    switch (op) {
    case 0x0A: return 5;   // it_80278F2C GFX
    case 0x0B: return 6;   // it_802790C0 hitbox
    case 0x10: {
        u32 sub = (be_u32(p) >> 18) & 0xFF;   // itAnimlistCmdUnk.opcode (bits 6..13)
        return (sub <= 2 || sub == 10 || sub == 11) ? 3 : 2;
    }
    default: return 1;
    }
}

typedef struct Buf { u32 *w; u32 n, cap; } Buf;

static void put(Buf *b, u32 v)
{
    if (b->n == b->cap) { b->cap = b->cap ? b->cap * 2 : 64; b->w = realloc(b->w, sizeof *b->w * b->cap); }
    b->w[b->n++] = v;
}

static u32 fbits(f32 f) { u32 u; memcpy(&u, &f, 4); return u; }

static void game(Buf *b, u32 op, const u32 *args, u32 n)
{
    put(b, SM_SCRIPT_HDR(SOP_GAME, 1 + n));
    put(b, op);
    for (u32 i = 0; i < n; i++) put(b, args[i]);
}

// Source address -> IR word index where its translation starts.
typedef struct Map { DataAddr *src; u32 *dst; u32 n, cap; } Map;

static long map_find(const Map *m, DataAddr v)
{
    for (u32 i = 0; i < m->n; i++) if (m->src[i] == v) return m->dst[i];
    return -1;
}

static void map_add(Map *m, DataAddr v, u32 d)
{
    if (m->n == m->cap) {
        m->cap = m->cap ? m->cap * 2 : 32;
        m->src = realloc(m->src, sizeof *m->src * m->cap);
        m->dst = realloc(m->dst, sizeof *m->dst * m->cap);
    }
    m->src[m->n] = v;
    m->dst[m->n] = d;
    m->n++;
}

typedef struct Fix { u32 at; DataAddr target; } Fix;

static bool in_arena(const DataArena *a, DataAddr v, u32 bytes)
{
    return v >= SM_DATA_BASE && !(v & 3) && v - SM_DATA_BASE <= a->used && bytes <= a->used - (v - SM_DATA_BASE);
}

static void bad(MeleeScriptDiag *d, u32 op, DataAddr at)
{
    if (!d->first_bad_at) { d->first_bad_op = op; d->first_bad_at = at; }
}

// Decode one gameplay/cosmetic fighter command (op 0x09..0x3A, except 0x13) at p into IR.
static void fighter_cmd(Buf *out, const DataArena *a, DataAddr pc, const u8 *p, u32 op, u32 nw, MeleeScriptDiag *diag)
{
    u32 v[28];   // (the hitbox command's 26 arguments and its own address)
    switch (op) {
    case 0x0B: {
        // ref: ftaction.c:ftAction_8007121C
        const u8 *w1 = p + 4, *w2 = p + 8, *w3 = p + 12, *w4 = p + 16;
        DataAddr nx = pc + 20;
        u32 next = in_arena(a, nx, 4) ? be_u32(data_ptr(a, nx)) : 0;
        u8 nb[4] = { (u8)(next >> 24), (u8)(next >> 16), (u8)(next >> 8), (u8)next };
        u32 i = 0;
        v[i++] = spawn_hitbox_0_id(p);
        v[i++] = spawn_hitbox_0_hit_group(p);
        v[i++] = spawn_hitbox_0_bone(p);
        v[i++] = spawn_hitbox_0_use_common_bone_ids(p);
        v[i++] = spawn_hitbox_0_damage(p);
        v[i++] = spawn_hitbox_1_size(w1);
        v[i++] = (u32)spawn_hitbox_1_z_offset_s(w1);   // -> b_offset.x
        v[i++] = (u32)spawn_hitbox_2_y_offset_s(w2);   // -> b_offset.y
        v[i++] = (u32)spawn_hitbox_2_x_offset_s(w2);   // -> b_offset.z
        v[i++] = spawn_hitbox_3_angle(w3);
        v[i++] = spawn_hitbox_3_knockback_growth(w3);
        v[i++] = spawn_hitbox_3_weight_set_knockback(w3);
        v[i++] = spawn_hitbox_4_base_knockback(w4);
        v[i++] = spawn_hitbox_4_element(w4);
        v[i++] = (u32)spawn_hitbox_4_shield_damage_s(w4);
        v[i++] = spawn_hitbox_4_hit_sfx_severity(w4);
        v[i++] = spawn_hitbox_4_hit_sfx_kind(w4);
        v[i++] = spawn_hitbox_4_hit_grounded(w4);
        v[i++] = spawn_hitbox_4_hit_aerial(w4);
        v[i++] = spawn_hitbox_3_item_hit_interaction(w3);
        v[i++] = spawn_hitbox_3_ignore_thrown_fighters(w3);   // spawn_hitbox_skip.xF_b4
        v[i++] = spawn_hitbox_3_ignore_fighter_scale(w3);
        v[i++] = spawn_hitbox_3_clank(w3);
        v[i++] = spawn_hitbox_3_rebound(w3);
        v[i++] = spawn_hitbox_5_x1_b4(nb);
        v[i++] = spawn_hitbox_0_only_hit_grabbed(p);
        v[i++] = (u32)pc;   // the command's own address: the lab mode's move parameters are keyed by it (melee_game.h)
        game(out, MELEE_SOP_HITBOX, v, i);
        return;
    }
    case 0x0C:
        v[0] = set_hitbox_damage_idx(p), v[1] = set_hitbox_damage_value(p), v[2] = (u32)pc;
        game(out, MELEE_SOP_HITBOX_DAMAGE, v, 3);
        return;
    case 0x0D:
        v[0] = set_hitbox_scale_idx(p), v[1] = set_hitbox_scale_value(p), v[2] = (u32)pc;
        game(out, MELEE_SOP_HITBOX_SIZE, v, 3);
        return;
    case 0x0E:
        v[0] = set_hitbox_x42_b57_idx(p), v[1] = set_hitbox_x42_b57_type(p), v[2] = set_hitbox_x42_b57_value(p);
        game(out, MELEE_SOP_HITBOX_FLAG, v, 3);
        return;
    case 0x0F:
        v[0] = set_throw_flags_hit_idx(p);   // ftAction_80071784 reads the remove index through this struct
        game(out, MELEE_SOP_HITBOX_REMOVE, v, 1);
        return;
    case 0x10:
        game(out, MELEE_SOP_HITBOX_CLEAR, v, 0);
        return;
    case 0x14: {   // ref: ftAction_800718A4
        u32 idx = set_throw_flags_hit_idx(p);
        v[0] = idx == 0 ? 3u : idx == 1 ? 4u : (u32)-1;
        v[1] = idx == 0;
        game(out, MELEE_SOP_THROW_FLAG, v, 2);
        return;
    }
    case 0x15: case 0x16: case 0x18:
        v[0] = op == 0x15 ? 1 : op == 0x16 ? 2 : 0;
        v[1] = 0;
        game(out, MELEE_SOP_THROW_FLAG, v, 2);
        return;
    case 0x17:
        game(out, MELEE_SOP_IASA, v, 0);
        return;
    case 0x19: case 0x1A: case 0x1B:
        v[0] = set_airborne_state_state(p);
        game(out, op == 0x19 ? MELEE_SOP_GROUND_AIR : op == 0x1A ? MELEE_SOP_BODY_STATE : MELEE_SOP_HURTBOX_ALL, v, 1);
        return;
    case 0x1C:
        v[0] = set_hurt_state_bone_idx(p), v[1] = set_hurt_state_state(p);
        game(out, MELEE_SOP_HURTBOX_BONE, v, 2);
        return;
    case 0x1D:
        v[0] = set_jab_combo_disabled(p);
        game(out, MELEE_SOP_JAB_COMBO, v, 1);
        return;
    case 0x1E:
        v[0] = set_jab_rapid_state(p);
        game(out, MELEE_SOP_JAB_RAPID, v, 1);
        return;
    case 0x22: {   // ref: ftAction_80071E04
        const u8 *w1 = p + 4, *w2 = p + 8;
        v[0] = set_throw_hitbox_0_idx(p), v[1] = set_throw_hitbox_0_damage(p);
        v[2] = set_throw_hitbox_1_unk0(w1), v[3] = set_throw_hitbox_1_hit_x24(w1), v[4] = set_throw_hitbox_1_hit_x28(w1);
        v[5] = set_throw_hitbox_2_hit_x2C(w2), v[6] = set_throw_hitbox_2_element(w2);
        v[7] = set_throw_hitbox_2_sfx_severity(w2), v[8] = set_throw_hitbox_2_sfx_kind(w2);
        game(out, MELEE_SOP_THROW_HITBOX, v, 9);
        return;
    }
    case 0x23: case 0x24: case 0x25:
        v[0] = op - 0x23;
        v[1] = op == 0x23 ? unk27_value(p) : op == 0x24 ? set_article_vis_value(p) : set_fighter_vis_value(p);
        game(out, MELEE_SOP_VISIBILITY, v, 2);
        return;
    case 0x29:
        v[0] = (u32)part_anim_unk1_s(p), v[1] = (u32)part_anim_unk2_s(p), v[2] = part_anim_unk3(p);
        game(out, MELEE_SOP_PART_ANIM, v, 3);
        return;
    case 0x2A:
        v[0] = unk9_unk1(p), v[1] = unk9_unk2(p);
        game(out, MELEE_SOP_ITEM_ANIM_RATE, v, 2);
        return;
    case 0x2D:
        v[0] = unk12_unk1(p), v[1] = unk12_unk2(p), v[2] = unk12_unk3(p);
        game(out, MELEE_SOP_SWORD_ITEM, v, 3);
        return;
    case 0x33:
        v[0] = (u32)unk18_damage_amount_s(p);
        game(out, MELEE_SOP_SELF_DAMAGE, v, 1);
        return;
    case 0x34:
        v[0] = unk19_unk1(p);
        game(out, MELEE_SOP_JOINT_FLAGS, v, 1);
        return;
    case 0x38:
        v[0] = smash_charge_0_charge_frames(p), v[1] = smash_charge_0_charge_rate(p);
        v[2] = smash_charge_1_color_anim(p + 4);
        game(out, MELEE_SOP_SMASH_CHARGE, v, 3);
        return;
    default:
        break;
    }
    // Cosmetic: keep the raw words.
    if (op == 0x11) {
        // ftAction_80071B50 reads 3 words for behaviours 0-6 and 10-15 and 1 word otherwise; the
        // skip handlers and the size table always take 3.
        u32 beh = sound_effect_0_behavior(p);
        if (!(beh <= 6 || (beh >= 10 && beh <= 15))) diag->sfx_len_mismatch++;
    }
    for (u32 i = 0; i < nw; i++) v[i] = be_u32(p + 4 * i);
    game(out, MELEE_SOP_COSMETIC, v, nw);
}

// Decode one item command (op 0x0A..0x19) at p into IR (ref: it/itanimlist.c).
static void item_cmd(Buf *out, const u8 *p, u32 op, u32 nw)
{
    u32 v[26];
    switch (op) {
    case 0x0B: {   // ref: it_802790C0
        const u8 *w1 = p + 4, *w2 = p + 8, *w3 = p + 12, *w4 = p + 16, *w5 = p + 20;
        u32 i = 0;
        v[i++] = it_create_hitbox_0_id(p);
        v[i++] = it_create_hitbox_0_hit_group(p);
        v[i++] = it_create_hitbox_0_bone(p);
        v[i++] = it_create_hitbox_0_damage(p);
        v[i++] = spawn_hitbox_1_size(w1);
        v[i++] = (u32)spawn_hitbox_1_z_offset_s(w1);   // -> b_offset.x
        v[i++] = (u32)spawn_hitbox_2_y_offset_s(w2);   // -> b_offset.y
        v[i++] = (u32)spawn_hitbox_2_x_offset_s(w2);   // -> b_offset.z
        v[i++] = spawn_hitbox_3_angle(w3);
        v[i++] = spawn_hitbox_3_knockback_growth(w3);
        v[i++] = spawn_hitbox_3_weight_set_knockback(w3);
        v[i++] = it_create_hitbox_4_base_knockback(w4);
        v[i++] = it_create_hitbox_4_element(w4);
        v[i++] = it_create_hitbox_4_x40_b0(w4);
        v[i++] = (u32)it_create_hitbox_4_shield_damage_s(w4);
        v[i++] = it_create_hitbox_4_sfx_severity(w4);
        v[i++] = it_create_hitbox_4_sfx_kind(w4);
        v[i++] = it_create_hitbox_4_x40_b2(w4);
        v[i++] = it_create_hitbox_4_x40_b3(w4);
        v[i++] = spawn_hitbox_5_x0(w5);                  // x40_b4: the rehit rate (8 bits)
        // x41_b4..x42_b3 from word 5's second byte, x42_b4..x43_b0 and x138 from its third
        u32 b1 = w5[1], b2 = w5[2], bits = 0;
        for (u32 k = 0; k < 8; k++)
            if (b1 & (0x80u >> k)) bits |= 1u << k;
        for (u32 k = 0; k < 6; k++)
            if (b2 & (0x80u >> k)) bits |= 1u << (8 + k);
        v[i++] = bits;
        put(out, SM_SCRIPT_HDR(SOP_GAME, 1 + i));
        put(out, MELEE_SOP_IT_HITBOX);
        for (u32 k = 0; k < i; k++) put(out, v[k]);
        return;
    }
    case 0x0C:   // ref: it_80279544
        v[0] = set_hitbox_damage_idx(p), v[1] = be_u16(p + 2) & 0x1FFF;
        game(out, MELEE_SOP_IT_HITBOX_DAMAGE, v, 2);
        return;
    case 0x0D:   // ref: it_802795EC
        v[0] = set_hitbox_scale_idx(p), v[1] = set_hitbox_scale_value(p);
        game(out, MELEE_SOP_IT_HITBOX_SIZE, v, 2);
        return;
    case 0x0E:   // ref: it_80279680
        v[0] = set_throw_flags_hit_idx(p);
        game(out, MELEE_SOP_IT_HITBOX_REMOVE, v, 1);
        return;
    case 0x0F:   // ref: it_802796C4
        game(out, MELEE_SOP_IT_HITBOX_CLEAR, v, 0);
        return;
    case 0x11: case 0x12: case 0x13:   // ref: it_802796FC / 80279720 / 80279744
        v[0] = op - 0x11, v[1] = set_throw_flags_hit_idx(p);
        game(out, MELEE_SOP_IT_CMD_VAR, v, 2);
        return;
    case 0x14:   // ref: it_80279768
        game(out, MELEE_SOP_IT_CMD_FLAG, v, 0);
        return;
    default:
        break;
    }
    for (u32 i = 0; i < nw; i++) v[i] = be_u32(p + 4 * i);
    game(out, MELEE_SOP_COSMETIC, v, nw);
}

static const Script *translate(const DataArena *a, DataAddr entry, const char *name, MeleeScriptDiag *diag, bool item);

const Script *melee_script_translate(const DataArena *a, DataAddr entry, const char *name, MeleeScriptDiag *diag)
{
    return translate(a, entry, name, diag, false);
}

const Script *melee_item_script_translate(const DataArena *a, DataAddr entry, const char *name, MeleeScriptDiag *diag)
{
    return translate(a, entry, name, diag, true);
}

static const Script *translate(const DataArena *a, DataAddr entry, const char *name, MeleeScriptDiag *diag, bool item)
{
    MeleeScriptDiag scratch;
    if (!diag) { memset(&scratch, 0, sizeof scratch); diag = &scratch; }
    if (!entry) return NULL;

    Buf out = { 0 };
    Map map = { 0 };
    Fix *fixes = NULL;
    u32 nfix = 0, capfix = 0;
    DataAddr todo[256];
    int ntodo = 0;
    todo[ntodo++] = entry;

    while (ntodo) {
        DataAddr pc = todo[--ntodo];
        if (map_find(&map, pc) >= 0) continue;
        // Translate a straight-line run until End/Return/Goto.
        int guard;
        for (guard = 0; guard < 8192; guard++) {
            long seen = map_find(&map, pc);
            if (seen >= 0) {   // joined already-translated code: jump there
                put(&out, SM_SCRIPT_HDR(SOP_GOTO, 1));
                put(&out, (u32)seen);
                break;
            }
            map_add(&map, pc, out.n);
            if (!in_arena(a, pc, 4)) {
                diag->bad_ptrs++;
                bad(diag, 0xFF, pc);
                put(&out, SM_SCRIPT_HDR(SOP_END, 0));
                break;
            }
            const u8 *p = data_ptr(a, pc);
            u32 op = be_u32(p) >> 26;
            if (op > (item ? (u32)ITEM_CMD_LAST : (u32)CMD_LAST) || (item && op == 0x09)) {
                diag->unknown_ops++;
                bad(diag, op, pc);
                put(&out, SM_SCRIPT_HDR(SOP_END, 0));
                break;
            }
            u32 nw = item ? item_cmd_words(op, p) : cmd_words(op);
            if (!in_arena(a, pc, 4 * nw)) {
                diag->overruns++;
                bad(diag, op, pc);
                put(&out, SM_SCRIPT_HDR(SOP_END, 0));
                break;
            }
            diag->commands++;
            diag->op_count[op]++;
            int stop = 0;

            switch (op) {
            case CMD_END:
                put(&out, SM_SCRIPT_HDR(SOP_END, 0));
                stop = 1;
                break;
            case CMD_SYNC:
                put(&out, SM_SCRIPT_HDR(SOP_WAIT_REL, 1));
                put(&out, fbits((f32)Command_00_value(p)));
                break;
            case CMD_ASYNC:
                put(&out, SM_SCRIPT_HDR(SOP_WAIT_ABS, 1));
                put(&out, fbits((f32)Command_02_value(p)));
                break;
            case CMD_LOOP:
                put(&out, SM_SCRIPT_HDR(SOP_LOOP_BEGIN, 1));
                put(&out, Command_03_value(p));
                break;
            case CMD_LOOPEND:
                put(&out, SM_SCRIPT_HDR(SOP_LOOP_END, 0));
                break;
            case CMD_RETURN:
                put(&out, SM_SCRIPT_HDR(SOP_RETURN, 0));
                stop = 1;
                break;
            case CMD_ANIMEND:
                put(&out, SM_SCRIPT_HDR(SOP_WAIT_LOOP, 1));
                put(&out, 1);   // yield: the game ends this step here
                break;
            case CMD_CALL:
            case CMD_GOTO: {
                DataAddr target = be_u32(p + 4);
                if (!target) {
                    // A NULL target leaves the interpreter with u == NULL: the script stops, as at End.
                    // (PlPc.dat FuraSleepLoop ends with "goto NULL".)
                    diag->null_targets++;
                    put(&out, SM_SCRIPT_HDR(SOP_END, 0));
                    stop = 1;
                    break;
                }
                put(&out, SM_SCRIPT_HDR(op == CMD_CALL ? SOP_CALL : SOP_GOTO, 1));
                if (!in_arena(a, target, 4)) {
                    diag->bad_ptrs++;
                    bad(diag, op, pc);
                    put(&out, 0);
                } else {
                    if (nfix == capfix) { capfix = capfix ? capfix * 2 : 16; fixes = realloc(fixes, sizeof *fixes * capfix); }
                    fixes[nfix].at = out.n;
                    fixes[nfix].target = target;
                    nfix++;
                    put(&out, 0);
                    if (ntodo < (int)(sizeof todo / sizeof *todo)) todo[ntodo++] = target;
                }
                if (op == CMD_GOTO) stop = 1;
                break;
            }
            case 0x13:   // ref: ftaction.c:ftAction_80071820
                if (item) {
                    item_cmd(&out, p, op, nw);
                    break;
                }
                put(&out, SM_SCRIPT_HDR(SOP_SET_FLAG, 3));
                put(&out, set_cmd_var_idx(p));
                put(&out, set_cmd_var_value(p));
                put(&out, 0);   // applied while fast-forwarding too
                break;
            default:
                if (item) item_cmd(&out, p, op, nw);
                else fighter_cmd(&out, a, pc, p, op, nw, diag);
                break;
            }
            pc += 4 * nw;
            if (stop) break;
        }
        if (guard == 8192) {
            diag->unterminated++;
            put(&out, SM_SCRIPT_HDR(SOP_END, 0));
        }
    }
    for (u32 i = 0; i < nfix; i++) {
        long d = map_find(&map, fixes[i].target);
        out.w[fixes[i].at] = d >= 0 ? (u32)d : 0;
    }
    free(fixes);
    free(map.src);
    free(map.dst);

    Script *s = calloc(1, sizeof *s);
    s->name = name;
    s->nwords = out.n;
    s->words = out.w;
    return s;
}

void melee_script_free(const Script *s)
{
    if (!s) return;
    free((void *)s->words);
    free((void *)s);
}

bool melee_sop_runs_in_ff(u32 op, const u32 *args)
{
    switch (op) {
    case MELEE_SOP_HITBOX: case MELEE_SOP_HITBOX_DAMAGE: case MELEE_SOP_HITBOX_SIZE: case MELEE_SOP_HITBOX_FLAG:
    case MELEE_SOP_HITBOX_REMOVE: case MELEE_SOP_HITBOX_CLEAR: case MELEE_SOP_THROW_HITBOX: case MELEE_SOP_SWORD_ITEM:
    case MELEE_SOP_SELF_DAMAGE: case MELEE_SOP_SMASH_CHARGE:
        return false;
    case MELEE_SOP_COSMETIC: {
        u32 c = args[0] >> 26;
        return (c >= 0x1F && c <= 0x21) || c == 0x28 || c == 0x30 || c == 0x35;
    }
    default:
        return true;
    }
}

// --- dump ----------------------------------------------------------------------------------------

static const char *const kSopNames[MELEE_SOP_COUNT] = {
    "COSMETIC", "HITBOX", "HITBOX_DAMAGE", "HITBOX_SIZE", "HITBOX_FLAG", "HITBOX_REMOVE", "HITBOX_CLEAR",
    "THROW_FLAG", "IASA", "GROUND_AIR", "BODY_STATE", "HURTBOX_ALL", "HURTBOX_BONE", "JAB_COMBO", "JAB_RAPID",
    "THROW_HITBOX", "VISIBILITY", "PART_ANIM", "ITEM_ANIM_RATE", "SWORD_ITEM", "SELF_DAMAGE", "JOINT_FLAGS",
    "SMASH_CHARGE", "IT_HITBOX", "IT_HITBOX_DAMAGE", "IT_HITBOX_SIZE", "IT_HITBOX_REMOVE", "IT_HITBOX_CLEAR",
    "IT_CMD_VAR", "IT_CMD_FLAG",
};

// Space-separated argument names; a leading '-' marks a signed field.
static const char *const kSopArgs[MELEE_SOP_COUNT] = {
    "",
    ("id group bone common_bone dmg size -x -y -z angle kbg wkb bkb element -shield sfx_sev sfx_kind ground air "
     "items if_thrown ignore_scale clank rebound grabbed_only w0_grabbed_bit"),
    "id dmg", "id size", "id which value", "id", "", "-bit record_timer", "", "state", "state", "state",
    "bone state", "disabled", "state", "idx dmg angle kbg wkb bkb element sfx_sev sfx_kind", "what value",
    "-part -anim frame", "index divisor", "mode a b", "-amount", "flags", "frames rate colanim",
    "id group bone dmg size -x -y -z angle kbg wkb bkb element clank -shield sfx_sev sfx_kind air ground x40b4 bits",
    "id dmg", "id size", "id", "", "which value", "",
};

const char *melee_sop_name(u32 op) { return op < MELEE_SOP_COUNT ? kSopNames[op] : "?"; }

static f32 argf(u32 u) { f32 f; memcpy(&f, &u, 4); return f; }

u32 melee_script_dump_insn(FILE *out, const Script *s, u32 pc)
{
    u32 hdr = s->words[pc], op = SM_SCRIPT_OP(hdr), n = SM_SCRIPT_NARGS(hdr);
    const u32 *a = &s->words[pc + 1];
    static const char *const kCore[SOP_COUNT] = { "END", "WAIT_REL", "WAIT_ABS", "WAIT_LOOP", "LOOP_BEGIN",
                                                  "LOOP_END", "CALL", "RETURN", "GOTO", "SET_FLAG", "GAME" };
    switch (op) {
    case SOP_WAIT_REL: case SOP_WAIT_ABS:
        fprintf(out, "%s %g", kCore[op], argf(a[0]));
        break;
    case SOP_WAIT_LOOP:
        fprintf(out, "%s%s", kCore[op], n && a[0] ? " yield" : "");
        break;
    case SOP_LOOP_BEGIN:
        fprintf(out, "%s %u", kCore[op], a[0]);
        break;
    case SOP_CALL: case SOP_GOTO:
        fprintf(out, "%s @%u", kCore[op], a[0]);
        break;
    case SOP_SET_FLAG:
        fprintf(out, "SET_FLAG cmd_vars[%u] = %u", a[0], a[1]);
        break;
    case SOP_GAME: {
        u32 g = a[0];
        if (g == MELEE_SOP_COSMETIC) {
            fprintf(out, "COSMETIC %02X %s", n > 1 ? a[1] >> 26 : 0, n > 1 ? melee_cmd_name(a[1] >> 26) : "");
            for (u32 i = 1; i < n; i++) fprintf(out, " %08x", a[i]);
            break;
        }
        fprintf(out, "%s", melee_sop_name(g));
        const char *names = g < MELEE_SOP_COUNT ? kSopArgs[g] : "";
        for (u32 i = 1; i < n; i++) {
            while (*names == ' ') names++;
            const char *e = names;
            while (*e && *e != ' ') e++;
            bool sgn = *names == '-';
            const char *nm = names + sgn;
            if (nm < e) fprintf(out, " %.*s=", (int)(e - nm), nm);
            else fprintf(out, " ");
            if (sgn) fprintf(out, "%d", (s32)a[i]);
            else fprintf(out, "%u", a[i]);
            names = e;
        }
        break;
    }
    default:
        fprintf(out, "%s", op < SOP_COUNT ? kCore[op] : "?");
        break;
    }
    return pc + 1 + n;
}

void melee_script_dump(FILE *out, const Script *s)
{
    for (u32 pc = 0; pc < s->nwords;) {
        fprintf(out, "  %4u  ", pc);
        pc = melee_script_dump_insn(out, s, pc);
        fputc('\n', out);
    }
}
