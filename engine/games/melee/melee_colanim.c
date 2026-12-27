// melee_colanim.c — Melee's colour animations, presentation side (see melee_colanim.h).
#include "melee_colanim.h"

#include <math.h>
#include <string.h>

static bool in_arena(const DataArena *a, DataAddr v, u32 n)
{
    return a && a->mem && v >= a->base && v - a->base <= a->used && a->used - (v - a->base) >= n;
}
static u32 R32(const DataArena *a, DataAddr v) { return in_arena(a, v, 4) ? be_u32(data_ptr(a, v)) : 0; }

static bool entry(const MeleeCaTable *t, s32 id, DataAddr *script, u8 *pri, u8 *slot)
{
    if (!t || !t->table || id < 0 || id >= MELEE_CA_COUNT) return false;
    DataAddr e = t->table + 8u * (u32)id;
    if (!in_arena(t->a, e, 8)) return false;
    const u8 *p = data_ptr(t->a, e);
    if (script) *script = be_u32(p);
    if (pri) *pri = p[4];
    if (slot) *slot = p[5] ? 1 : 0;
    return true;
}

s32 melee_ca_priority(const MeleeCaTable *t, s32 id)
{
    u8 pri;
    return entry(t, id, NULL, &pri, NULL) ? pri : -1;
}

s32 melee_ca_slot_of(const MeleeCaTable *t, s32 id)
{
    u8 slot;
    return entry(t, id, NULL, NULL, &slot) ? slot : -1;
}

// ref: lb_013B.c:lb_80014498
static void slot_reset(MeleeCaSlot *s)
{
    s->pc = 0;
    s->frames = 0;
    s->id = 0;
    s->color_on = s->light_on = 0;
    s->group = 0;
    s->hold = 0;
}

// ref: lb_013B.c:lb_800144C8
static bool slot_apply(MeleeCaSlot *s, const MeleeCaTable *t, s32 id, s32 frames, u32 group)
{
    DataAddr script;
    u8 pri, cur = 0;
    if (!entry(t, id, &script, &pri, NULL)) return false;
    entry(t, s->id, NULL, &cur, NULL);   // id 0's priority is the table's (0)
    if (cur > pri) return false;
    s->id = id;
    s->frames = frames;
    s->pc = script;
    s->timer = 0;
    s->loop_count = 0;
    s->color_on = s->light_on = 0;
    s->group = group;
    s->hold = 0;
    return true;
}

// ref: ftcolanim.c resetColAnimX408 (the inline): the persistent slot ends, then what the fighter's state
// re-applies; only the timed invincibility's (id 9) is kept (stamina, the poison and the cloak aren't simulated)
static void reset_x408(MeleeCaFighter *f, const MeleeCaTable *t)
{
    slot_reset(&f->s[0]);
    if (f->timed) slot_apply(&f->s[0], t, 9, 0, 0);
}

bool melee_ca_apply(MeleeCaFighter *f, const MeleeCaTable *t, s32 id, s32 frames, u32 group)
{
    s32 slot = melee_ca_slot_of(t, id);
    if (slot < 0) return false;
    return slot_apply(&f->s[slot], t, id, frames, group);
}

void melee_ca_hold(MeleeCaFighter *f, const MeleeCaTable *t, s32 id, u32 ticks)
{
    s32 slot = melee_ca_slot_of(t, id);
    if (slot >= 0 && f->s[slot].id == id) f->s[slot].hold = (u8)ticks;
}

void melee_ca_reset(MeleeCaFighter *f, const MeleeCaTable *t, s32 id)
{
    s32 slot = melee_ca_slot_of(t, id);
    if (slot == 1) melee_ca_motion(f);
    else if (slot == 0) reset_x408(f, t);
}

// ftCo_800C0134 also re-applies 0x6A for an item's state (ftCo_800C53E4): items aren't drawn with one here
void melee_ca_motion(MeleeCaFighter *f) { slot_reset(&f->s[1]); }

void melee_ca_end_slot(MeleeCaFighter *f, const MeleeCaTable *t, u32 slot)
{
    if (slot == 0) reset_x408(f, t);
    else if (slot == 1) melee_ca_motion(f);
}

static void rgba_at(const DataArena *a, DataAddr p, u8 out[4])
{
    u32 v = R32(a, p);
    out[0] = (u8)(v >> 24), out[1] = (u8)(v >> 16), out[2] = (u8)(v >> 8), out[3] = (u8)v;
}

static s32 sext(u32 v, u32 bits) { return (s32)(v << (32 - bits)) >> (32 - bits); }

static u8 to_u8(f32 v) { return v <= 0.0F ? 0 : v >= 255.0F ? 255 : (u8)v; }

// ref: lb_013B.c:lb_80014258 (with lbcommand.c:Command_Execute for the opcodes below 10). True when the slot
// ends (an end command or its frames ran out): the caller resets it.
static bool slot_step(MeleeCaSlot *s, const MeleeCaTable *t, MeleeCaCmdFn fn, void *user, bool skip)
{
    const DataArena *a = t->a;
    if (s->hold) {
        s->hold--;
        return false;
    }
    if (s->pc && s->timer != 0) s->timer--;
    for (u32 guard = 0; s->pc && s->timer == 0; guard++) {
        if (guard > 512 || !in_arena(a, s->pc, 4)) {   // a script that never waits: stopped
            s->pc = 0;
            break;
        }
        u32 w = R32(a, s->pc), op = w >> 26, v26 = w & 0x3FFFFFFu;
        switch (op) {
        case 0: s->pc = 0; break;                               // Command_00
        case 1: s->timer += (s32)v26, s->pc += 4; break;        // Command_01 (no colour script uses it)
        case 2: s->timer = (s32)v26, s->pc += 4; break;         // Command_02
        case 3:                                                 // Command_03: SetLoop
            if (s->loop_count + 2 > 8) { s->pc = 0; break; }
            s->ret[s->loop_count++] = s->pc + 4;
            s->ret[s->loop_count++] = v26;
            s->pc += 4;
            break;
        case 4:                                                 // Command_04: ExecLoop
            if (s->loop_count < 2) { s->pc = 0; break; }
            s->ret[s->loop_count - 1]--;
            if (s->ret[s->loop_count - 1]) {
                s->pc = s->ret[s->loop_count - 2];
            } else {
                s->pc += 4;
                s->loop_count -= 2;
            }
            break;
        case 5:                                                 // Command_05: Subroutine
            if (s->loop_count + 1 > 8) { s->pc = 0; break; }
            s->ret[s->loop_count++] = s->pc + 8;
            s->pc = R32(a, s->pc + 4);
            break;
        case 6:                                                 // Command_06: Return
            if (!s->loop_count) { s->pc = 0; break; }
            s->pc = s->ret[--s->loop_count];
            break;
        case 7: s->pc = R32(a, s->pc + 4); break;               // Command_07: Goto
        case 8: s->pc += 4, s->timer = 0x7F7FFFFF; break;       // Command_08 (F32_MAX's bits in the int timer)
        case 9: s->pc += 4; break;                              // Command_09: the background flash (not drawn)
        case 10: return true;                                   // lb_80013BB0: the end
        case 11: s->timer += (s32)v26, s->pc += 4; break;       // lb_80013BB8: wait
        case 12: s->color_on = s->light_on = 0, s->pc += 4; break;   // lb_80013BE4
        case 13:                                                // lb_80013C18: the light, its direction and colour
            s->light_alpha = (u8)((w >> 25) & 1);
            s->rot_x = (f32)sext((w >> 12) & 0xFFF, 12);
            s->rot_yz = (f32)sext(w & 0xFFF, 12);
            rgba_at(a, s->pc + 4, s->light);
            for (int k = 0; k < 4; k++) s->lightf[k] = s->light[k], s->lightd[k] = 0.0F;
            s->pc += 8;
            s->light_on = 1;
            break;
        case 14:                                                // lb_80013D68: the light's colour
            rgba_at(a, s->pc + 4, s->light);
            for (int k = 0; k < 4; k++) s->lightf[k] = s->light[k], s->lightd[k] = 0.0F;
            s->pc += 8;
            break;
        case 15: {                                              // lb_80013E3C: the light's colour blended over frames
            u8 to[4];
            f32 n = (f32)v26;
            rgba_at(a, s->pc + 4, to);
            for (int k = 0; k < 4; k++) s->lightd[k] = n != 0.0F ? ((0.5F + (f32)to[k]) - (f32)s->light[k]) / n : 0.0F;
            s->pc += 8;
            break;
        }
        case 16:                                                // lb_80013F78: the light's direction
            s->rot_x = (f32)sext((w >> 13) & 0x1FFF, 13);
            s->rot_yz = (f32)sext(w & 0x1FFF, 13);
            s->pc += 4;
            break;
        case 17: s->light_on = 0, s->pc += 4; break;            // lb_80013FF0
        case 18:                                                // lb_80014014: the colour
            s->color_on = 1;
            rgba_at(a, s->pc + 4, s->col);
            for (int k = 0; k < 4; k++) s->colf[k] = s->col[k], s->cold[k] = 0.0F;
            s->pc += 8;
            break;
        case 19: {                                              // lb_800140F8: the colour blended over frames
            u8 to[4];
            f32 n = (f32)v26;
            rgba_at(a, s->pc + 4, to);
            for (int k = 0; k < 4; k++) s->cold[k] = n != 0.0F ? ((0.5F + (f32)to[k]) - (f32)s->col[k]) / n : 0.0F;
            s->pc += 8;
            break;
        }
        case 20: s->color_on = 0, s->pc += 4; break;            // lb_80014234
        case 21: case 22: case 23: {                            // ft_800BFF34 / ft_800BFF70: fighter commands
            u32 n = op == 21 ? 5 : op == 22 ? 3 : 1;
            u32 words[5];
            for (u32 k = 0; k < n; k++) words[k] = R32(a, s->pc + 4 * k);
            if (!skip && fn) fn(user, op, words, n);
            s->pc += 4 * n;
            break;
        }
        default: s->pc = 0; break;                              // not a colour command: stopped
        }
    }
    if (s->color_on) {
        for (int k = 0; k < 4; k++) s->colf[k] += s->cold[k], s->col[k] = to_u8(s->colf[k]);
    }
    if (s->light_on) {
        for (int k = 0; k < 4; k++) s->lightf[k] += s->lightd[k], s->light[k] = to_u8(s->lightf[k]);
    }
    if (s->frames != 0 && --s->frames == 0) return true;
    return false;
}

void melee_ca_step(MeleeCaFighter *f, const MeleeCaTable *t, MeleeCaCmdFn fn, void *user)
{
    if (!t || !t->table) return;
    // a reset that re-applies (the timed invincibility) runs its new script the same frame; bounded
    for (int k = 0; k < 4 && slot_step(&f->s[0], t, fn, user, false); k++) reset_x408(f, t);
    bool skip = f->s[0].id != 0;
    for (int k = 0; k < 4 && slot_step(&f->s[1], t, fn, user, skip); k++) melee_ca_motion(f);
}

bool melee_ca_look(const MeleeCaFighter *f, MeleeCaLook *out)
{
    const MeleeCaSlot *s = f->s[0].id != 0 ? &f->s[0] : &f->s[1];
    memset(out, 0, sizeof *out);
    out->id = s->id;
    if (s->color_on) {
        for (int k = 0; k < 3; k++) out->col[k] = (f32)s->col[k] / 255.0F;
        out->col[3] = (f32)s->col[3] / 255.0F;
    }
    if (s->light_on) {
        // an alpha light (ftMaterial_800BF534): K(colour) times the lit alpha (the light's alpha times N.L); else a
        // light of the colour among the scene's (ftCo_8009F5AC: HSD_LObjSetColor, the alpha unused)
        f32 k = s->light_alpha ? (f32)s->light[3] / 255.0F : 1.0F;
        for (int c = 0; c < 3; c++) out->light[c] = (f32)s->light[c] / 255.0F * k;
        out->light_on = true;
        out->light_alpha = s->light_alpha != 0;
        out->rot_x = s->rot_x, out->rot_yz = s->rot_yz;
    }
    return out->col[3] > 0.0F || (out->light_on && (out->light[0] > 0.0F || out->light[1] > 0.0F || out->light[2] > 0.0F));
}

Vec3 melee_ca_light_dir(const MeleeCaLook *l, f32 facing)
{
    const f32 deg = 3.14159265358979F / 180.0F;
    f32 yz = l->rot_yz * deg, x = l->rot_x * deg * (facing < 0.0F ? -1.0F : 1.0F);
    Vec3 p;
    p.y = -sinf(-yz);
    p.z = cosf(-yz);
    p.x = p.z * sinf(x);
    p.z *= cosf(x);
    return p;
}
