// sm4sh_msc_sys.c — the MSC's natives bound to the Smash 4 module (sm4sh_msc.h), and the fighter side
// of the MSC-run statuses (their status changes, exec and main).
//
// A native is `sys N` with a selector; N is a module of the game's object (claim sm4sh.msc.sys): 0x00-0x07
// the MSC runtime (callback slots, status tables, the object's kind), 0x0E / 0x0F ControlModule, 0x10 /
// 0x11 KineticModule, 0x12 / 0x13 MotionModule, 0x14 / 0x15 PostureModule, 0x16 / 0x17 WorkModule (ints and
// flags, floats and parameters), 0x18 StatusModule, 0x1A GroundModule, 0x20 ArticleModule, 0x21 the
// object's own natives (a fighter's, a weapon's), 0x23 CancelModule, 0x2E AttackModule, 0x30 / 0x49 /
// 0x4C StopModule, 0x35 KineticUtility (claim sm4sh.msc.sys-35), 0x36 the reflector (ShieldModule's sibling). What each selector does was read
// off the game's own calls (probes/cemu systrace=: arguments and results per tick, research/sm4sh
// claim sm4sh.msc.sys), with Ultimate's module methods of the same shape as the names. A call no file
// binds falls to the roster-wide table (sm4sh_msc_sys_wide.c); anything else warns once (with the
// fighter's status) and returns 0: research/sm4sh/natives_runtime.md lists those.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_item.h"
#include "sm4sh_msc_fx.h"
#include "sm4sh_msc.h"
#include "sm_mii.h"
#include "sm4sh_status.h"
#include "sm4sh_pikmin.h"
#include "sm4sh_weapon.h"
#include "sm_devenv.h"
#include "sm4sh_sound.h"

#define S4_WARN_SYS (16u << 24)
#define SYS(id, sel) (((u32)(id) << 16) | ((sel) & 0xFFFFu))

static f32 asf(u32 u)
{
    f32 f;
    memcpy(&f, &u, sizeof f);
    return f;
}

static u32 asu(f32 f)
{
    u32 u;
    memcpy(&u, &f, sizeof u);
    return u;
}

static s32 special_of(const Sm4shChar *ch, const Sm4shExt *x, s32 status);

// The common-from-bytecode diagnostic (SM4SH_COMMON_MSC, research/sm4sh/common_audit.md): what each status calls
// that is not bound, and how often, printed when the run ends. Off (and free) otherwise.
#define S4_COMMON_STATUSES 0x152
static int s_common_env = -1;
static u8 s_common_on[S4_COMMON_STATUSES];
#define S4_UB_MAX 4096
static struct { u16 status, id, sel; u32 n; } s_ub[S4_UB_MAX];
static u32 s_ub_n;

static void common_report(void)
{
    for (u32 i = 0; i < s_ub_n; i++)
        fprintf(stderr, "common-msc unbound: status 0x%x sys 0x%x selector 0x%x calls %u\n", s_ub[i].status, s_ub[i].id, s_ub[i].sel,
                s_ub[i].n);
}

// SM4SH_COMMON_MSC=all | a list of status ids and ranges ("0,1,0x16-0x17"): those common statuses run from the file's
// bytecode (the same table lines the specials use) instead of the C port, for the fighters whose file is loaded.
static void common_parse(void)
{
    const char *env = sm_dev_env(SM_DEV_SM4SH_COMMON_MSC);
    s_common_env = env && *env ? 1 : 0;
    if (!s_common_env) return;
    if (!strcmp(env, "all")) {
        memset(s_common_on, 1, sizeof s_common_on);
    } else {
        for (const char *p = env; *p;) {
            char *end;
            long a = strtol(p, &end, 0), b = a;
            if (end == p) break;
            if (*end == '-') b = strtol(end + 1, &end, 0);
            for (long k = a; k <= b && k < S4_COMMON_STATUSES; k++)
                if (k >= 0) s_common_on[k] = 1;
            p = *end == ',' ? end + 1 : end;
            if (*end != ',' && *end) break;
        }
    }
    atexit(common_report);
}

bool sm4sh_msc_common_env(void)
{
    if (s_common_env < 0) common_parse();
    return s_common_env > 0;
}

static bool common_on(s32 status)
{
    return sm4sh_msc_common_env() && status >= 0 && status < S4_COMMON_STATUSES && s_common_on[status];
}

static void common_note_unbound(Sm4shMscCtx *c, u32 id, u32 sel)
{
    u16 st = c->e && c->e->kind == SM_KIND_FIGHTER ? (u16)sm4sh_cext(c->e)->status : 0xFFFF;
    for (u32 i = 0; i < s_ub_n; i++)
        if (s_ub[i].status == st && s_ub[i].id == id && s_ub[i].sel == sel) {
            s_ub[i].n++;
            return;
        }
    if (s_ub_n < S4_UB_MAX) s_ub[s_ub_n++] = (typeof(s_ub[0])){ st, (u16)id, (u16)sel, 1 };
}

static u32 unbound(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n)
{
    if (sm4sh_msc_common_env()) common_note_unbound(c, id, n ? a[0] & 0xFFFFu : 0xFFFFu);
    u32 key = S4_WARN_SYS | (id << 16 & 0xFF0000u) | (n ? a[0] & 0xFFFFu : 0xFFFFu);
    if (!c->w || sim_warn_once(c->w, key))
        fprintf(stderr, "sm4sh msc %s: sys 0x%x selector 0x%x (%u args) not bound (status 0x%x)\n", c->f ? c->f->name : "?", id,
                n ? a[0] : 0, n, c->e && c->e->kind == SM_KIND_FIGHTER ? (unsigned)sm4sh_cext(c->e)->status : 0xFFFFu);
    return 0;
}

// --- the runtime (sys 0x00..0x07), shared by fighters and weapons ---------------------------------------

static u32 sys_runtime(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, bool *done)
{
    *done = true;
    switch (id) {
    case 0x00:   // register a callback slot
        if (n >= 2 && a[0] < SM4SH_MSC_SLOTS) c->s->slot[a[0]] = a[1];
        return 0;
    case 0x01:   // clear one
        if (n >= 1 && a[0] < SM4SH_MSC_SLOTS) c->s->slot[a[0]] = 0;
        return 0;
    case 0x05:   // is one set
        return n >= 1 && a[0] < SM4SH_MSC_SLOTS && c->s->slot[a[0]] != 0;
    case 0x02:   // (1, line, status): a status table line; a status the C side runs has none
        if (n < 3) return 0;
        if (c->e && c->e->kind == SM_KIND_FIGHTER && !sm4sh_msc_status(c->w, c->e, (s32)a[2])) return 0;
        return sm4sh_msc_line_of(c->w, c->e, c->f, (s32)a[2], a[1]);
    case 0x03:   // (1, line, status, fn): the entry registers its tables (load time only); a Mii's variant callback, its variant's lines
        if (c->init && c->ov && n >= 4 && a[1] < SM4SH_MSC_LINES && a[2] < 0x10000u) {
            Sm4shMscRegs *r = c->ov;
            if (r->n == r->cap) {
                u32 cap = r->cap ? r->cap * 2 : 16;
                Sm4shMscReg *nv = realloc(r->v, cap * sizeof *nv);
                if (!nv) return 0;
                r->v = nv, r->cap = cap;
            }
            r->v[r->n++] = (Sm4shMscReg){ (u16)a[2], (u8)a[1], 0, a[3] };
        } else if (c->init && c->fw && n >= 4 && a[1] < SM4SH_MSC_LINES && a[2] < c->fw->nstatus)
            c->fw->table[a[2] * SM4SH_MSC_LINES + a[1]] = a[3];
        return 0;
    case 0x07:   // the object: 0 its category (0 fighter, 1 weapon), 1 its kind, 0xD a build switch (1)
        if (!n) return 0;
        if (a[0] == 0) return (u32)c->category;
        if (a[0] == 1) return (u32)c->kind;
        return 1;
    default:
        *done = false;
        return 0;
    }
}

// --- the fighter's natives ------------------------------------------------------------------------------------


// The fighter's command flags in the game's layout (Ultimate's FIGHTER_PAD_CMD_CAT*_FLAG_* bits; claim
// sm4sh.input.cmd-cat): category 0 from our S4_CMD_* set.
static u32 trig_word(const Sm4shExt *x)
{
    static const u32 kBit[S4_MSC_TRIG] = { 0x1, 0x4, 0x8, 0x10, 0x40, 0x2, 0x20, 0x80 };   // (the presses 1 4 0x10 0x40 and their releases 2 8 0x20 0x80, claim sm4sh.s414.trigger-releases)
    u32 r = 0;
    for (u32 i = 0; i < S4_MSC_TRIG; i++)
        if (x->mw.trig[i]) r |= kBit[i];
    return r;
}

u32 sm4sh_cmd_cat(const Sm4shExt *x, u32 cat)
{
    u32 c = x->pad.cmd, r = 0;
    if (cat == 0) {
        if (c & S4_CMD_ATTACK_N) r |= 0x1;
        if (c & S4_CMD_ATTACK_S3) r |= 0x2;
        if (c & S4_CMD_ATTACK_HI3) r |= 0x4;
        if (c & S4_CMD_ATTACK_LW3) r |= 0x8;
        if (c & S4_CMD_ATTACK_S4) r |= 0x10;
        if (c & S4_CMD_ATTACK_HI4) r |= 0x20;
        if (c & S4_CMD_ATTACK_LW4) r |= 0x40;
        if (c & S4_CMD_SPECIAL_N) r |= 0x1000;
        if (c & S4_CMD_SPECIAL_S) r |= 0x2000;
        if (c & S4_CMD_SPECIAL_HI) r |= 0x4000;
        if (c & S4_CMD_SPECIAL_LW) r |= 0x8000;
        if (c & S4_CMD_JUMP_BUTTON) r |= 0x200000;
        if (c & S4_CMD_ESCAPE) r |= 0x1000000;
        if (c & S4_CMD_CATCH) r |= 0x20000000;
        r |= x->pad.xw[0];
    } else if (cat <= 3) {
        r = x->pad.xw[cat];   // categories 1 to 3: the recordings' words alone (sm4sh_cmdwords.c)
    }
    return r;
}

// Work variables (claim sm4sh.msc.work-ids): the id's top byte is the kind, the rest the index.
//   0x10 instance int, 0x11 status int, 0x18 the running special's int parameter (column n of its vl row);
//   0x20 instance flag, 0x21 status flag; 0x1E transition term;
//   floats: 0x00 instance, 0x01 status, 0x02 fighter_param_common, 0x03 fighter_param, 0x08 the special's
//   float parameter.
// The running special's parameter row: its vl group, the row's first flat index and its length; false when it has none.
static bool special_row(World *w, Entity *e, u32 *group, u32 *base, u32 *per)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    const Sm4shExt *x = sm4sh_cext(e);
    if (x->mw.special > 3 || ch->msc_param_group < 0) return false;
    u32 g = (u32)ch->msc_param_group + x->mw.special;
    // Kirby's copy statuses (his neutral special's past its first, with a copy held) read the copied fighter's row (sm4sh_match.c copy_params)
    if (x->mw.special == 0 && x->status > ch->msc_first && sm4sh_work_flag(w, e, 0x2000009Au)) {
        const s32 kind = sm4sh_work_int(w, e, 0x100000A4u);
        if (kind > 0 && kind < SM4SH_COPY_KINDS && ch->copy_vl[kind]) g = ch->copy_vl[kind];
    }
    if (g >= ch->nvl || !ch->vl[g].per) return false;
    const Sm4shVlGroup *vg = &ch->vl[g];
    u32 r = x->mw.variant < (u32)vg->count ? x->mw.variant : 0;
    *group = g, *base = r * sm4sh_vl_stride(ch, g), *per = vg->per;
    return true;
}

static s32 get_int(World *w, Entity *e, u32 id)
{
    Sm4shExt *x = sm4sh_ext(e);
    u32 k = id & 0xFFFFFF;
    switch (id >> 24) {
    case 0x10:
        if (k == 1) return x->jump_count;
        if (k == 2) return x->jump_count_max;   // (the jumps a fighter has: Greninja's Hydro Pump sets int 1 to it, sp_gekkouga_hi 396; claim sm4sh.msc.jump-count-max)
        if (k == 3) return x->cliff_no_catch;
        if (k == 0x55) return x->air_frames;
        // (0xD: the frames at the fall speed or faster, sm4sh_env.c speed_y_stable; the common landing check, script_50, lands heavy (0x16) from
        // fighter_param 41 (4) on: Mega Man's up tilt 5 at sp_rockman_utilt 429, Landing; claim sm4sh.rockman.utilt-air)
        if (k == 0xD) return x->speed_y_stable_frame;
        for (u32 i = 0; i < S4_MSC_IINT; i++)
            if (x->mw.iint_id[i] == id) return x->mw.iint[i];
        return 0;
    case 0x11:
        return k < S4_MSC_SINT ? x->mw.sint[k] : 0;
    case 0x18: {
        u32 g, base, per;
        return special_row(w, e, &g, &base, &per) && k < per ? (s32)sm4sh_vl(w, e, sm4sh_char(w, e), g, base + k) : 0;
    }
    default:
        // an approximate special's: fighter_param_common's and fighter_param's ints (0x12, 0x13, as the float
        // kinds 0x02, 0x03), the other parameter kinds (0x14..0x17: its own vl row too, a guess)
        if (sm4sh_msc_status(w, e, x->status)) {
            if ((id >> 24) == 0x12) return (s32)sm4sh_cp(w, e, k);
            if ((id >> 24) == 0x13) return (s32)sm4sh_fp(w, e, k);
            if ((id >> 24) >= 0x14 && (id >> 24) <= 0x17) return get_int(w, e, 0x18000000u | k);
        }
        if (sim_warn_once(w, S4_WARN_SYS | 0x160000u | (id >> 24)))
            fprintf(stderr, "sm4sh msc: int 0x%x not bound\n", id);
        return 0;
    }
}

static void set_int(World *w, Entity *e, u32 id, s32 v)
{
    Sm4shExt *x = sm4sh_ext(e);
    u32 k = id & 0xFFFFFF;
    switch (id >> 24) {
    case 0x10:
        if (k == 1) { x->jump_count = v; return; }
        if (k == 3) { x->cliff_no_catch = v; return; }
        if (k == 0x55) { x->air_frames = v; return; }
        for (u32 i = 0; i < S4_MSC_IINT; i++)
            if (x->mw.iint_id[i] == id || x->mw.iint_id[i] == 0) {
                x->mw.iint_id[i] = id;
                x->mw.iint[i] = v;
                return;
            }
        if (sim_warn_once(w, S4_WARN_SYS | 0x160100u)) fprintf(stderr, "sm4sh msc: instance ints full\n");
        return;
    case 0x11:
        if (k < S4_MSC_SINT) x->mw.sint[k] = v;
        return;
    default:
        if (sim_warn_once(w, S4_WARN_SYS | 0x160200u | (id >> 24))) fprintf(stderr, "sm4sh msc: int 0x%x not settable\n", id);
        return;
    }
}

static bool get_flag(World *w, Entity *e, u32 id)
{
    Sm4shExt *x = sm4sh_ext(e);
    u32 k = id & 0xFFFFFF;
    if ((id >> 24) == 0x21) return k < 32 && sm4sh_sflag(x, (int)k);
    if ((id >> 24) == 0x20) {
        if (k == 0x59) return x->cliff_xlu_ok != 0;
        return k < 256 && (x->mw.iflag[k >> 5] >> (k & 31) & 1);
    }
    (void)w;
    return false;
}

static void set_flag(World *w, Entity *e, u32 id, bool v)
{
    Sm4shExt *x = sm4sh_ext(e);
    u32 k = id & 0xFFFFFF;
    (void)w;
    if ((id >> 24) == 0x21) {
        if (k < 32) sm4sh_sflag_set(x, (int)k, v);
    } else if ((id >> 24) == 0x20) {
        if (k == 0x59) x->cliff_xlu_ok = v;
        else if (k < 256) {
            if (v) x->mw.iflag[k >> 5] |= 1u << (k & 31);
            else x->mw.iflag[k >> 5] &= ~(1u << (k & 31));
        }
    }
}

static f32 get_float(World *w, Entity *e, u32 id)
{
    Sm4shExt *x = sm4sh_ext(e);
    u32 k = id & 0xFFFFFF;
    if (id == S4_METER_FLOAT && sm4sh_meter_float(w, e)) return x->meter;   // (the fighter's meter: sm4sh_meters.c)
    f32 wt;
    if (sm4sh_wt_budget(w, e, id, NULL, &wt)) return wt;   // (Bayonetta's Witch Time: sm4sh_slow.c)
    switch (id >> 24) {
    case 0x01: return k < 8 ? x->sf[k] : k < 33 ? x->mw.sf_hi[k - 8] : 0.0F;
    case 0x02: return sm4sh_cp(w, e, k);
    case 0x03: return sm4sh_fp(w, e, k);
    case 0x08: {
        u32 g, base, per;
        return special_row(w, e, &g, &base, &per) && k < per ? sm4sh_vl(w, e, sm4sh_char(w, e), g, base + k) : 0.0F;
    }
    default:
        if (sm4sh_msc_status(w, e, x->status)) {   // instance floats, status floats past 8, the other parameter kinds
            if ((id >> 24) == 0x00) {
                for (u32 i = 0; i < 8; i++)
                    if (x->mw.ifloat_id[i] == id + 1) return x->mw.ifloat[i];
                // (instance float 0x18, the walk scripts' rate scale (script_767's last factor): 1 in each of the 6358 recorded reads, none
                // writes it; read as 0 it held Mega Man's walking buster 0x15a at rate 0, standing still: claim sm4sh.msc.walk-rate)
                if (id == 0x18) return 1.0F;
                // (Shulk's instance float 0x34: Air Slash's rise scale, its main resetting his gravity to the root motion's y x (it - 1) each
                // tick of the rise; 1 in each of the 48 recorded reads, no art on (sp_shulk_hi_ground*); read as 0 it pulled him down by his
                // whole rise. What an art makes of it is not recorded: claim sm4sh.shulk.hi-ground-rise)
                if (id == 0x34 && !strcmp(sm4sh_char(w, e)->base.name, "shulk")) return 1.0F;
                return 0.0F;
            }
            if ((id >> 24) == 0x01) return k >= 8 && k < 33 ? x->mw.sf_hi[k - 8] : 0.0F;
            if ((id >> 24) >= 0x04 && (id >> 24) <= 0x07) return get_float(w, e, 0x08000000u | k);
        }
        if (sim_warn_once(w, S4_WARN_SYS | 0x170000u | (id >> 24))) fprintf(stderr, "sm4sh msc: float 0x%x not bound\n", id);
        return 0.0F;
    }
}

static void set_float(World *w, Entity *e, u32 id, f32 v)
{
    Sm4shExt *x = sm4sh_ext(e);
    u32 k = id & 0xFFFFFF;
    if (id == S4_METER_FLOAT && sm4sh_meter_float(w, e)) x->meter = v;   // (Little Mac's KO Uppercut empties it as it ends: littlemac.mscsb script_2275)
    else if (sm4sh_wt_budget(w, e, id, &v, NULL)) {}
    else if ((id >> 24) == 0x01 && k < 8) x->sf[k] = v;
    else if (sm4sh_msc_status(w, e, x->status) && (id >> 24) == 0x01 && k >= 8 && k < 33) x->mw.sf_hi[k - 8] = v;
    else if (sm4sh_msc_status(w, e, x->status) && (id >> 24) == 0x00) {
        // (the float's own slot first: one set at the fighter's making may sit past a free slot, Robin's Arcfire uses in slot 7)
        for (u32 pass = 0; pass < 2; pass++)
            for (u32 i = 0; i < 8; i++)
                if (x->mw.ifloat_id[i] == id + 1 || (pass && x->mw.ifloat_id[i] == 0)) {
                    x->mw.ifloat_id[i] = id + 1;
                    x->mw.ifloat[i] = v;
                    return;
                }
    } else if (sim_warn_once(w, S4_WARN_SYS | 0x170100u | (id >> 24))) fprintf(stderr, "sm4sh msc: float 0x%x not settable\n", id);
}

static bool term(const Sm4shExt *x, u32 id)
{
    u32 k = id & 0xFFFFFF;
    if ((id >> 24) != 0x1E || k >= 256 || !(x->mw.terms[k >> 5] >> (k & 31) & 1)) return false;   // (term groups: claim sm4sh.s47.term-groups)
    return true;
}

static void term_set(Sm4shExt *x, u32 id, bool v)
{
    u32 k = id & 0xFFFFFF;
    if ((id >> 24) != 0x1E || k >= 256) return;
    if (v) x->mw.terms[k >> 5] |= 1u << (k & 31);
    else x->mw.terms[k >> 5] &= ~(1u << (k & 31));
}

// The motion's frame when a CancelModule check reaches it: the vl cancel frame (1-based) as a frame index.
static bool enable_cancel(World *w, Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    // A status's first main runs before its own motion starts: the motion still current is the last status's, whose cancel frame has long passed
    // (Olimar's B + down out of a Run's brake: the game answers 0 for the Pikmin Order's first 20 ticks, pk_lw 360 .. 379, and the sim's answer 1 on
    // tick 360 ran the ground group's squat). The game's cancel flag is cleared by the status change; claim sm4sh.pikmin.order.
    if (x->status_age == 0) return false;
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
    if (!m || !m->cancel_frame) return false;
    return x->frame + 1.0F >= (f32)m->cancel_frame;
}

// MotionModule::change_motion from the MSC. A motion set outside a status change (the main switching
// SpecialNStart to its loop) runs its game script a frame behind the motion (claim sm4sh.msc.acmd-lag:
// the loop's FRAME 2 flag reaches the MSC on motion frame 2, its FRAME 4 bullet appears on frame 4,
// while a status's first motion runs FRAME n on frame n - 1).
static void msc_motion_ex(World *w, Entity *e, s32 kind, f32 frame, f32 rate, bool keep, bool inherit);
static void msc_motion(World *w, Entity *e, s32 kind, f32 frame, f32 rate, bool keep) { msc_motion_ex(w, e, kind, frame, rate, keep, false); }

static void msc_motion_ex(World *w, Entity *e, s32 kind, f32 frame, f32 rate, bool keep, bool inherit)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (keep) frame = x->frame, rate = x->rate;
    // (Fox's script runs a frame behind the motion his main changed; an approximate special's does not: Roy's Flare Blade End
    // creates its hitbox on the frame its script says, claim sm4sh.motion.script-lag)
    const Sm4shChar *mch = sm4sh_char(w, e);
    bool own = sm4sh_msc_own(w, e, x->status);   // (Mega Man's normals: the script does not lag, sp_rockman_jab_far 386)
    // (Villager's Timber plant (0x166, 0x167: SpecialLw1 slowed by Set_Frame_Duration 0.75) too: its FRAME 1 seed is first seen at 382 and its FRAME 17
    // flag plants at 394, a tick after the motion's frames, sp_murabito_lw_full; claim sm4sh.murabito.timber)
    bool vlag = sm4sh_msc_s4v_fighter(w, e) && (x->status == mch->msc_first + 0x14 || x->status == mch->msc_first + 0x15);
    // (Fox's SpecialS, set by his side special's main: its FRAME 1 and FRAME 3 GENERATE_ARTICLE make the Illusion's copy and trail on its frames 1
    // and 3, sp_fox_s_illusion 420 / 422; its script holds nothing else; claim sm4sh.fox.illusion)
    // (Zelda's Farore's Wind start (0x154, Set_Frame_Duration 0.6) runs its script a frame behind too: its box is seen at 387, the motion's frame 11.7
    // (its FRAME 11 on 10.0 would be 386), sp_zelda_hi_up; claim sm4sh.zelda.hi-script-lag. The reappearance (0x15A, 1.2) falls between: a tick early
    // without the lag, a tick late with it, so it gets half a step (below); claim sm4sh.zelda.hi-script-lag)
    vlag = vlag || (sm4sh_msc_s4z_fighter(w, e) && x->status == mch->msc_first + 2);
    // (Greninja's Water Shuriken start (0x152, Set_Frame_Duration 0.73) the same: its FRAME 12 GENERATE_ARTICLE(0) makes the shuriken at 390, the
    // motion's frame 13.7 (its frame 12.33 would be 389), sp_gekkouga_n_tap / _hold / _mid; claim sm4sh.gekkouga.shuriken)
    vlag = vlag || (!strcmp(mch->base.name, "gekkouga") && x->status == mch->msc_first);
    // (Bayonetta's air After Burner Kick (0x15E / 0x15F, Set_Frame_Duration 0.5 to its frame 11) the same: its FRAME 11 boxes on the motion's frame 12,
    // its FRAME 14, 19 and 24 ones on 15, 20 and 25, a frame behind, sp_bayonetta_s_air_hit 446 / 450 / 455 / 460 (the second kick, missing) and
    // 419 after the first's stop; claim sm4sh.bayonetta.afterburner-takeoff)
    vlag = vlag || (!strcmp(mch->base.name, "bayonetta") && (x->status == 0x15E || x->status == 0x15F));
    // (Cloud's Limit Cross Slash strikes (0x157 / 0x158 in SpecialS2_LB / S3_LB, whose game scripts open on Set_Frame_Duration(0.75)) the same: their
    // WAIT_ABS 1 boxes on the motion's frame 2.67, their third strike's WAIT_ABS 10 and 24 on 11 and 26, meter_cloud_limit_s 555 / 562 / 569 / 581;
    // the plain strikes, no speed command, on their frames. Not a rule for every script that opens so: the 50 approximate specials' recordings that
    // do (Yoshi's Egg Throw, Greninja's Shadow Sneak, Duck Hunt's can and gunmen, Mega Man's Leaf Shield ...) hold their frames. Claim
    // sm4sh.cloud.limit-strike-lag)
    vlag = vlag || (!strcmp(mch->base.name, "cloud") && sm4sh_motion_opens_on_duration(w, e, kind));
    bool fill = !strcmp(mch->base.name, "fox") && x->status == mch->msc_first + 1;
    x->mw.script_lag = (x->mw.changing || own || fill || sm4sh_msc_approx(w, e)) && !sm4sh_msc_s4s_fighter(w, e) && !vlag ? 0 : 1;   // (Sonic's runs a frame behind: the Spin Dash's jump-out box waits 1 frame and shows on the next, sp_sonic_s_jump 432)
    // (Zelda's reappearance (0x15A, Set_Frame_Duration 1.2, rate 0.83): a step behind is a tick late, none a tick early: half a step, sp_zelda_hi_up 420 .. 432)
    if (sm4sh_msc_s4z_fighter(w, e) && x->status == mch->msc_first + 8 && sm4sh_msc_approx(w, e)) x->mw.script_lag = 2;
    // (the air Fall that sys 0x0E 0x12 puts on in a status's init stands in for the aerial kind; when the same init then sets the status's own
    // motion, Fall's frame-0 Model_Changer calls (1, 1) and (7, 3) must not stay: Mr. Game & Watch's Parachute (0x157: Fall, then SpecialHiOpen)
    // has his open mouth, nose and open hands in the game's frames (sp_gamewatch_r2 520 .. 600), ours kept Fall's shut mouth and holding hands
    // (the 2026-12-28 playtest, mrgamewatch note 1; claim sm4sh.gamewatch.head-meshes)
    if (x->mw.changing && x->status_frame == 0 && x->motion == S4M_FALL && kind != S4M_FALL) memset(x->mchg, 0, sizeof x->mchg);
    if (inherit) sm4sh_change_motion_inherit(w, e, kind, frame, rate);
    else sm4sh_change_motion(w, e, kind, frame, rate);
}

static void energy_set(Entity *e, u32 id, const u32 *a, u32 n, bool accel)
{
    if (id >= S4_KE_COUNT || n < 1) return;
    Sm4shEnergy *en = &sm4sh_ext(e)->en[id];
    f32 *v = accel ? en->accel : en->speed;
    if (id == S4_KE_GRAVITY && n == 1) {   // gravity's one value is its y
        v[1] = asf(a[0]);
        return;
    }
    v[0] = asf(a[0]);
    if (n >= 2) v[1] = asf(a[1]);
    if (id == S4_KE_MOTION && !accel) en->mflags |= S4_MOTF_SET;   // (the next step adds onto it: sm4sh_kinetic.c motion_update)
}

// The reflector (sys 0x36): Fox's is a sphere of his vl group 16's size (column 1) at 6.5 above his
// position, turning what it meets with the group's damage and speed multipliers (columns 2, 3) up to
// its damage limit (column 0) (claim sm4sh.reflect.shape: the size and the multipliers from the data, the
// centre fitted to the reflect ticks of the probe's scenarios).
#define S4_FALCO_REFLECTOR_JOINT 1002
static void reflector_on(World *w, Entity *e)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    const Sm4shExt *x = sm4sh_cext(e);
    u32 g = (u32)(ch->msc_param_group + 4);
    // (the Mii Gunner's Reflector: its group 18, the same columns: 50, 8.5, 1.4, 1.1; mii_g_lw_laser 413 turns Fox's laser, which hits him for
    // 1.4 x his 1.4 at 419; claim sm4sh.mii.reflector)
    if (!strcmp(ch->base.name, "miigunner")) g = 18u;
    Reflector *r = &e->hit.reflect;
    memset(r, 0, sizeof *r);
    if (ch->msc_param_group < 0 || g >= ch->nvl || ch->vl[g].per < 4) return;
    const Sm4shVlGroup *vg = &ch->vl[g];
    const u32 row = x->mw.variant < (u32)vg->count ? x->mw.variant : 0, b = row * vg->per;
    r->mode = SM_RFL_REFLECT;
    r->bone = -1;
    r->offset = v3(0.0F, 6.5F, 0.0F);
    r->radius = sm4sh_vl(w, e, ch, g, b + 1) * sm4sh_fp(w, e, SM4SH_FP_SIZE);
    r->max_damage = (s32)sm4sh_vl(w, e, ch, g, b);
    r->dmg_mul = sm4sh_vl(w, e, ch, g, b + 2);
    r->speed_mul = sm4sh_vl(w, e, ch, g, b + 3);
    r->pos = v3_add(e->posture.pos, r->offset);
}

// Fox's own natives (sys 0x21 selectors from 1000): SpecialLwLoop's 0x3EA runs his SpecialLwAttack game
// script (the shine's hitboxes; a script the motion table doesn't name), on the game thread, from now.
static u32 fighter_own(Sm4shMscCtx *c, u32 sel, const u32 *a, u32 n)
{
    World *w = c->w;
    Entity *e = c->e;
    const Sm4shChar *ch = sm4sh_char(w, e);
    // Bayonetta's 0x3F0 (motion kind), Bullet Climax's end (0x15C init, script_2387): a statement, and the next line reads status float
    // 0x1000008, which no script writes, as the end motion's length: rate = 1 / ((L0 + L1) x vl 9 / L0), L1 the landing lag kept in float 7
    // (the pre's float mask 0x80). Bound as the motion's end frame into that float; unbound, L0 read 0 and with a landing lag pending the rate
    // came out 0, her end frozen on frame 0 for good (fuzz, sm4sh frozen bayonetta 348; claim sm4sh.bayonetta.climax-end-rate)
    if (sel == 0x3F0 && n >= 2 && !strcmp(ch->base.name, "bayonetta")) {
        const Sm4shMotionDef *m = sm4sh_motion_def(w, e, (s32)a[1]);
        set_float(w, e, 0x1000008u, m && m->clip ? (f32)m->end : 0.0F);
        return 0;
    }
    // Toon Link's 0x3F2 (), called once by his bow's status (0x152) as the draw reaches full (SpecialNStart's end): the game runs a
    // one-line sound script of his, Sound_Effect(Special_N04 0x04A80050), on that tick (snd_toonlink_bow_hold 359; three unnamed scripts
    // of his sound.bin, BFD278B2 / C8D54824 / DA09E3A2, hold only that command; claim sm4sh.toonlink.full-draw-sound). Link's bow makes
    // the same call (sp_link_n_full 353) and his sound.bin has no such script: nothing is asked for him
    if (sel == 0x3F2 && !strcmp(ch->base.name, "toonlink")) {
        const u32 se[2] = { 0x2716u, 0x04A80050u };
        u32 r = 0;
        (void)sm4sh_sound_msc(w, e, (u32)ch->base.kind, 0x2716u, se, 2, &r);
        return 0;
    }
    if (sel == 0x3EA && !strcmp(ch->base.name, "fox")) {
        ScriptId s = 0;
        for (u32 i = 0; i < ch->nmotions; i++)
            if (ch->motions[i].hash == 0x91EFB548u) s = ch->motions[i].game;
        // (the loader appends SpecialLwAttack's script as a motion past the table: sm4sh_match.c)
        if (s) {
            Sm4shExt *x = sm4sh_ext(e);
            script_start(&e->scripts[0], s, x->rate, 0.0F, false);
            script_step(w, e, &e->scripts[0], x->rate, 0.0F);
        }
        return 0;
    }
    return 0;
}

static u32 sys_fighter_core(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n);

static u32 sys_fighter(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n)
{
    u32 r = sys_fighter_core(c, id, a, n);
    sm4sh_msc_sys_s4n_post(c, id, a, n, &r);   // Mario, Dr. Mario (sm4sh_msc_sys_s4n.c)
    sm4sh_msc_sys_s4s_post(c, id, a, n, &r);   // Sonic (sm4sh_msc_sys_s4s.c)
    sm4sh_msc_sys_s4m_post(c, id, a, n, &r);   // Little Mac, Jigglypuff, Peach: results the shared table answers differently (sm4sh_msc_sys_s4m.c)
    sm4sh_msc_sys_s4x_post(c, id, a, n, &r);   // Robin's kinetic types (sm4sh_msc_sys_s4x.c)
    return r;
}

// Zero Suit Samus's Flip Jump (SpecialLw: 0x155 ground, 0x15A air; claim sm4sh.szerosuit.flip-search): the statuses' init (script_2346) makes the
// search area 0xB with sys 0x29 0 (0, 0, 10.5, 9: the down special's params 0x8000006 .. 9), and from the flip's frame 20 its exec (script_2349)
// asks sys 0x29 3 for a body inside it, written into status int 0x11000004; anything but 0x50000000 ("nothing") is the step off a foe (0x15C)
// and its flip (0x15D). Unbound, the int stayed 0 and every flip stepped and flipped in the air (the 2026-12-20 playtest's "always kicks"):
// the kick (0x15B) is B pressed again. The area is read as a box at her position (the first two values ahead and up), the last two its half
// width and half height, against the foes' hurtboxes (Tier 4: the box's exact frame is not recorded).
static bool zss_flip_search(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    if (id != 0x29 || n < 2 || a[1] != 0xB) return false;
    const Sm4shChar *ch = sm4sh_char(c->w, c->e);
    if (!ch || strcmp(ch->base.name, "szerosuit")) return false;
    if (a[0] == 0x2712 || a[0] == 0) { *ret = 1; return true; }   // (clear / make: the box is read from the params at the query)
    if (a[0] != 3 || n < 3) return false;
    World *w = c->w;
    Entity *e = c->e;
    const f32 ox = get_float(w, e, 0x8000006u), oy = get_float(w, e, 0x8000007u), hw = get_float(w, e, 0x8000008u), hh = get_float(w, e, 0x8000009u);
    const f32 cx = e->posture.pos.x + ox * (f32)e->posture.facing, cy = e->posture.pos.y + oy;
    s32 found = 0x50000000;
    for (s32 i = 0; i < w->nentities && found == 0x50000000; i++) {
        const Entity *o = &w->entities[i];
        if (o == e || o->kind != SM_KIND_FIGHTER) continue;
        for (u32 k = 0; k < o->hit.body.nhurt; k++) {
            const Hurtbox *hu = &o->hit.hurt[k];
            if (hu->state >= SM_HURT_INTANGIBLE) continue;
            const f32 x0 = (hu->wa.x < hu->wb.x ? hu->wa.x : hu->wb.x) - hu->radius, x1 = (hu->wa.x > hu->wb.x ? hu->wa.x : hu->wb.x) + hu->radius;
            const f32 y0 = (hu->wa.y < hu->wb.y ? hu->wa.y : hu->wb.y) - hu->radius, y1 = (hu->wa.y > hu->wb.y ? hu->wa.y : hu->wb.y) + hu->radius;
            if (x1 >= cx - hw && x0 <= cx + hw && y1 >= cy - hh && y0 <= cy + hh) { found = 0x10000000 | i; break; }
        }
    }
    set_int(w, e, a[2], found);
    *ret = found != 0x50000000;
    return true;
}

static u32 sys_fighter_core(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n)
{
    World *w = c->w;
    Entity *e = c->e;
    Sm4shExt *x = sm4sh_ext(e);
    u32 sel = n ? a[0] : 0;
    {
        u32 r;
        if (sm4sh_artsg_sys(w, e, id, a, n, &r)) return r;   // Sheik's Burst Grenade: made, thrown and pulled (sm4sh_art_sheik.c)
        if (sm4sh_part_sys(w, e, id, a, n, &r)) return r;   // a partial motion's natives (sm4sh_item.c: a gun's fire, Mega Man's buster)
        if (sm4sh_item_sys(w, e, id, a, n, &r)) return r;   // the item module's natives with a match item about (sm4sh_item.c)
        if (sm4sh_msc_sys_s4r(c, id, a, n, &r)) return r;   // Ryu (sm4sh_msc_sys_s4r.c)
        if (sm4sh_msc_sys_s4l(c, id, a, n, &r)) return r;   // the sword fighters' natives (sm4sh_msc_sys_s4l.c)
        if (sm4sh_msc_sys_s4m(c, id, a, n, &r)) return r;   // Little Mac, Jigglypuff, Peach (sm4sh_msc_sys_s4m.c)
        if (sm4sh_msc_sys_s4n(c, id, a, n, &r)) return r;   // Mario, Dr. Mario (sm4sh_msc_sys_s4n.c)
        if (sm4sh_msc_sys_s4v(c, id, a, n, &r)) return r;   // Villager (sm4sh_msc_sys_s4v.c)
        if (sm4sh_msc_sys_s4z(c, id, a, n, &r)) return r;   // Zelda's Farore's Wind (sm4sh_msc_sys_s4z.c)
        if (sm4sh_msc_sys_s4y(c, id, a, n, &r)) return r;   // Yoshi's Egg Roll (sm4sh_msc_sys_s4y.c)
        if (zss_flip_search(c, id, a, n, &r)) return r;     // Zero Suit Samus's Flip Jump (above)
        if (sm4sh_inhale_sys(c, id, a, n, &r)) return r;   // the inhale hold's walk and turn (sm4sh_inhale.c)
        if (sm4sh_msc_sys_s4x(c, id, a, n, &r)) return r;   // Robin (sm4sh_msc_sys_s4x.c)
        if (sm4sh_msc_sys_s4p(c, id, a, n, &r)) return r;   // Lucario, Mewtwo, Meta Knight (sm4sh_msc_sys_s4p.c)
        // Sheik's Vanish: its travel's main (script_2273, 0x15D) calls module 0x39 selector 0x2710 with 0 and its end (script_2341) with 1: her body
        // is not drawn between them (presentation only; claim sm4sh.sheik.vanish-hidden). The status change shows her again as well.
        // Zelda's Farore's Wind the same: its vanish's main (script_2283, 0x159) hides her, the reappearance's init (script_2292, 0x15A)
        // shows her (sp_zelda_hi_up's systrace: 0 at 400, 1 at 419; the 2026-12-28 playtest's "Zelda doesn't disappear in her up special";
        // claim sm4sh.zelda.hi-hidden). Palutena's Warp the same: its travel's main (script_2392, 0x15C) hides her, the end's init and end
        // (script_2401 / script_2400, 0x15D) show her (the 2026-12-28 evening playtest's "Warp doesn't make her disappear"; claim
        // sm4sh.palutena.warp-hidden)
        if (id == 0x39 && sel == 0x2710 && n >= 2 && (!strcmp(sm4sh_char(w, e)->base.name, "sheik") || !strcmp(sm4sh_char(w, e)->base.name, "zelda") ||
                                                      !strcmp(sm4sh_char(w, e)->base.name, "palutena"))) {
            x->item_hide = (u8)(a[1] == 0 ? x->item_hide | S4_HIDE_BODY : x->item_hide & ~S4_HIDE_BODY);
            return 1;
        }
        if (sm4sh_msc_sys_s4s(c, id, a, n, &r)) return r;   // Sonic (sm4sh_msc_sys_s4s.c)

        if (sm4sh_msc_sys_s4q(c, id, a, n, &r)) return r;   // Pac-Man (sm4sh_msc_sys_s4q.c)
        if (sm4sh_msc_sys_mii(c, id, a, n, &r)) return r;   // the Miis (sm4sh_msc_sys_mii.c)
        // Samus's Charge Shot hold: the charge's ratio onto the held shot (sm4sh_art_samus.c; claim sm4sh.samus.cshot-glow); the call answers as before
        if (id == 0x21 && sel == 0x3E8 && n >= 2 && x->status == sm4sh_char(w, e)->msc_first + 6 && !strcmp(sm4sh_char(w, e)->base.name, "samus"))
            sm4sh_arts_charge(w, e, a[1]);
        // Greninja's Water Shuriken: his 0x157's init (SpecialNHold) starts the held shuriken's charge, its status 1 made inside the call (sp_gekkouga_n_tap
        // 394; sm4sh_art_samus.c, claim sm4sh.gekkouga.shuriken)
        if (id == 0x21 && sel == 0x3F3 && !strcmp(sm4sh_char(w, e)->base.name, "gekkouga")) {
            sm4sh_arts_gshuriken_charge(w, e);
            return 0;
        }
    }
    switch (SYS(id, sel)) {
    // --- ControlModule ---
    case SYS(0x0E, 0): return (u32)(s32)x->pad.flick_dir[1];
    case SYS(0x0E, 2): return x->pad.flick[0];
    case SYS(0x0E, 3): return x->pad.flick[1];
    case SYS(0x0E, 9): return trig_word(x);   // the trigger buffer: 1 attack, 4 special, 0x10 jump, 0x40 guard and their releases 2, 8, 0x20, 0x80
    case SYS(0x0E, 0xA): return n >= 2 ? sm4sh_cmd_cat(x, a[1]) : 0;
    case SYS(0x0E, 0xB): memset(x->mw.trig, 0, sizeof x->mw.trig); x->mw.cmd_clear = 0; return 0;
    case SYS(0x0E, 0xC): return sm4sh_msc_approx(w, e) ? x->mw.changing : x->mw.cmd_clear;   // the commands were cleared since the globals were read (claim sm4sh.s47.cmd-clear)
    case SYS(0x0E, 0xD): memset(x->mw.trig, 0, sizeof x->mw.trig); sm4sh_pad_clear_commands(e); return 0;
    case SYS(0x0E, 0x13): return x->pad.cmd_changed;   // a flick edge happened this tick (claim sm4sh.s414.cmd-words)
    // the attack-air kind (claim sm4sh.msc.air-kind): selector 0x10 answers the aerial the attack picked, 1 neutral .. 5 down (the common
    // script_311, AttackAir's init: motion 0x68 + kind - 1). The sim keeps no command-time kind, so it is the stick now, as the C AttackAir
    // picks. Read in AttackAir (Mega Man's own), it is the aerial being started and so the landing lag's too, as the C init records.
    // 0x11 (clear) and 0x12 (kind) set it: R.O.B.'s and Mr. Game & Watch's up specials keep it across a status change for an aerial the
    // C side picks from the stick, so they are statements here
    // Out of AttackAir with no attack pressed it is 0, and 0x12 with 0 puts the air's Fall motion on from its start (R.O.B.'s Robo Burner's
    // end keeps it in int 0x11000017, its fall 0x159 sets it: sp_robot_hi 404 `e: 10 -> 0`, `e: 12 0`, motion 0x24 Fall from frame 0 through
    // to the landing at 465; claim sm4sh.robot.burner)
    case SYS(0x0E, 0x10): {
        if (x->status != S4ST_ATTACK_AIR && !(x->pad.cmd & S4_CMD_ATTACK_AIR)) return 0;
        const s32 k = sm4sh_air_kind(w, e);
        if (x->status == S4ST_ATTACK_AIR) x->air_kind = (u8)k;
        return (u32)(k + 1);
    }
    case SYS(0x0E, 0x11): return 0;
    case SYS(0x0E, 0x12):
        if (n >= 2 && a[1] == 0 && e->situation == SM_AIR) sm4sh_change_motion(w, e, S4M_FALL, 0.0F, 1.0F);
        return 0;
    // (the button index k is bit k of the input source's word: 0 attack, 1 special, 2 jump, 3 guard, 4 catch)
    case SYS(0x0E, 0x2712): return n >= 2 && a[1] < 16 ? (x->pad.button >> a[1]) & 1 : 0;
    case SYS(0x0E, 0x2713): return n >= 2 && a[1] < 16 ? !((x->pad.button >> a[1]) & 1) : 0;
    case SYS(0x0E, 0x2719): x->pad.flick[0] = 254; sm4sh_cmdwords_flick_reset(&x->pad, 0); return 0;
    case SYS(0x0E, 0x271A): x->pad.flick[1] = 254; sm4sh_cmdwords_flick_reset(&x->pad, 1); return 0;
    case SYS(0x0E, 0x271C): return (x->pad.button & 0x8000) != 0;
    // MathModule 0xB (p1, p2, t): the cubic Bezier from 0 to 1 with the inner points p1, p2 at t; the walk scripts' acceleration curve
    // (script_777: (0.003, 0.04, 0.4942) -> 0.13669, (.., 0.84148) -> 0.60950, sp_rockman_jab_walk 387 ..; claim sm4sh.msc.walk-rate)
    case SYS(0x0A, 0xB): {
        if (n < 4) return 0;
        const f32 p1 = asf(a[1]), p2 = asf(a[2]), t = asf(a[3]), u = 1.0F - t;
        return asu(3.0F * u * u * t * p1 + 3.0F * u * t * t * p2 + t * t * t);
    }
    case SYS(0x0F, 0): return asu(x->pad.stick[0]);
    case SYS(0x0F, 1): return asu(x->pad.stick[1]);
    // 2 / 3: the stick of the tick before (x, y): every call in the stored systraces answers the previous tick's 0 / 1 (3568 and 3615
    // calls, research/sm4sh/natives_runtime.md); Dedede's Super Dedede Jump cancels on the y crossing a threshold upward
    // (script_2286: G32 >= p && prev < p), which an unbound 0 turned into "y held past it" (claim sm4sh.msc.stick-prev)
    case SYS(0x0F, 2): return asu(x->pad.prev[0]);
    case SYS(0x0F, 3): return asu(x->pad.prev[1]);
    // --- KineticModule ---
    case SYS(0x10, 0): if (n >= 2) sm4sh_change_kinetic(w, e, (s32)a[1]); return 0;
    case SYS(0x10, 4): return n >= 2 && a[1] < S4_KE_COUNT && ((x->en_on >> a[1]) & 1);
    case SYS(0x10, 0xB): if (n >= 2 && a[1] < S4_KE_COUNT) sm4sh_energy_enable(e, (s32)a[1], true); return 0;
    case SYS(0x10, 0xC): if (n >= 2 && a[1] < S4_KE_COUNT) sm4sh_energy_enable(e, (s32)a[1], false); return 0;
    case SYS(0x10, 0xF): if (n >= 3) energy_set(e, a[1], a + 2, n - 2, true); return 1;
    case SYS(0x10, 0x11): if (n >= 3) energy_set(e, a[1], a + 2, n - 2, false); return 1;
    // 0x2717 / 0x2718 (energy): the energy's own acceleration held off / given back, its speed still moving the fighter. Sheik's Vanish end
    // (0x15E's exec, script_2337) sets the gravity energy's speed to 0.9 of itself each frame under 0x2717 (answered 1), then gives the gravity
    // back with 0x2718 at the motion's flag: 0.75 -> 0.675 -> 0.6075 .. 0.262, then 0.15 a tick less (sp_sheik_hi_vanish 454 .. 468;
    // claim sm4sh.sheik.vanish-end). Bound for her alone: no other recording asks for it.
    case SYS(0x10, 0x2717): case SYS(0x10, 0x2718):
        if (n >= 2 && a[1] == S4_KE_GRAVITY && !strcmp(sm4sh_char(w, e)->base.name, "sheik")) {
            if (sel == 0x2717) x->en[S4_KE_GRAVITY].accel[1] = 0.0F;
            else sm4sh_kinetic_float_end(w, e);
            return 1;
        }
        return 0;
    case SYS(0x11, 0): case SYS(0x11, 1): {   // the energies' sum (0 x, 1 y)
        f32 s[2];
        sm4sh_sum_speed(e, s);
        return asu(s[sel]);
    }
    case SYS(0x11, 2): {   // (the sum's x, unsigned: the item pickup's walking variant, msc script_1173; Tier 4, every recorded pickup from a standstill)
        f32 s[2];
        sm4sh_sum_speed(e, s);
        return asu(s[0] < 0.0F ? -s[0] : s[0]);
    }
    // --- MotionModule ---
    case SYS(0x12, 1):
        if (n >= 4) msc_motion(w, e, (s32)a[1], asf(a[2]), asf(a[3]), false);
        // (its fifth argument, the blend frames: Fire Fox's and Fire Bird's end asks 6, `12: 1 256 0 3f800000 40c00000`, and eases out of the
        // rush's turned body, sp_falco_hi_air_back 396 .. 400; the roster's other calls with one keep their vl's blend, claim sm4sh.fox.hi-lean)
        if (n >= 5 && asf(a[4]) >= 1.0F && asf(a[4]) < 64.0F && (!strcmp(sm4sh_char(w, e)->base.name, "fox") || !strcmp(sm4sh_char(w, e)->base.name, "falco")))
            sm4sh_motion_blend_frames(w, e, (u8)asf(a[4]));
        return 0;
    // (0x2B (kind, frame, rate): Kirby's copies change to the copy's motion with it, his own kind of its name: FoxSpecialNStart 0x31F,
    // sp_kirby_n_copy_fox_b 530 `12: 2b 31f 0 3f800000`; claim sm4sh.kirby.copy-motions)
    case SYS(0x12, 0x2B): if (n >= 4) msc_motion(w, e, (s32)a[1], asf(a[2]), asf(a[3]), false); return 0;
    // (0x26 (kind, frame, rate): the smash swing's motion from its hold's frame, ItemSwingS4 0x95, msc script_1752; item_bat_fox 1240 `12: 26 13b 0 1`)
    // (only in the item swings: other callers, Mewtwo's Confusion 0x15a among them, keep the fighter tables' answer below; bound for every
    // status it turned Confusion's motion 545 into 543, sp_mewtwo_s_confusion 406)
    case SYS(0x12, 0x26):
        // (and Bayonetta's Bat Within, 0x159's init through script_2314: the bats' motion from the stance's frame at (col 18 - frame - 1) /
        // col 17, sp_bayonetta_wt_mii 407 `12: 26 23f 17 0.6667`; claim sm4sh.bayonetta.bat-within)
        if ((x->status >= S4ST_ITEM_SWING && x->status <= S4ST_ITEM_SWING_DASH) ||
            (sm4sh_char(w, e)->msc_first > 0 && x->status == sm4sh_char(w, e)->msc_first + 7 && !strcmp(sm4sh_char(w, e)->base.name, "bayonetta"))) {
            if (n >= 4) msc_motion(w, e, (s32)a[1], asf(a[2]), asf(a[3]), false);
            return 0;
        }
        goto fallback;
    case SYS(0x12, 3): case SYS(0x12, 0x25):
        if (n >= 2) {
            Sm4shExt *xx = x;
            f32 fr = n >= 3 ? asf(a[2]) : xx->frame, rt = n >= 4 ? asf(a[3]) : xx->rate;
            msc_motion_ex(w, e, (s32)a[1], fr, rt, false, true);
            if (n >= 4 && !x->mw.changing && !sm4sh_msc_approx(w, e)) sm4sh_motion_advance_now(w, e);   // (the form with a frame: claim sm4sh.s47.inherit-advance)
        }
        return 0;
    case SYS(0x12, 7): return (u32)x->motion;
    case SYS(0x12, 0): {   // MotionModule end frame of a motion kind, whole (script_752's walk rate: sp_rockman_ftilt_far 380, AttackS3Slow 0x73, Fast 0x23)
        // Without a kind: the current motion's, as the exact table's (sm4sh_msc_sys_s47.c, claim sm4sh.s47.motion-end). This switch answered 0
        // for it before the roster-wide fallback could, and a charge that times itself by its hold motion's end went full at once (Greninja's
        // Water Shuriken: SpecialNHold's 83 read 0, its charge rate 1/40 for 84/40, and 0x157 gave way to the max shot on its second tick;
        // playtest 2026-12-08 "chargeable specials fire at once")
        if (n < 2) {
            const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
            f32 end = m && m->end_fixed > 0.0F ? m->end_fixed : m && m->clip ? m->end : x->end_override;
            return x->motion >= 0 ? (u32)(s32)end : 0;
        }
        const Sm4shMotionDef *mk = n >= 2 ? sm4sh_motion_def(w, e, (s32)a[1]) : NULL;
        return mk && mk->end_fixed <= 0.0F ? (u32)(s32)mk->end : mk ? (u32)(s32)mk->end_fixed : 0;
    }
    case SYS(0x13, 0): {   // the motion's travel: TransN's z at its end frame times the model scale (AttackS3Fast 29.0069)
        const Sm4shMotionDef *mk = n >= 2 ? sm4sh_motion_def(w, e, (s32)a[1]) : NULL;
        return mk ? asu(sm4sh_trans_at(w, e, (s32)a[1], mk->end).z * sm4sh_fp(w, e, SM4SH_FP_SIZE)) : 0;
    }
    case SYS(0x12, 0x15): return 0xFFFFFFFFu;   // (the kind of the motion on a partial layer: none is set, Mega Man's buster arm asks layer 4, sp_rockman_jab_far 381)
    // is_end: the motion stands at its end. A looping motion never does: it answers 0 at its wraps (Toon Link's bow loop SpecialN at 379,
    // 399 ..., snd_toonlink_bow_hold; Bowser Jr.'s kart SpecialS at 429, 459, sp_koopajr_s_dash; Charizard's Flamethrower, whose 0xB reads 1
    // on the same tick), and the motions the game holds on their end frame (kHoldKinds, sm4sh_match.c) answer 1 there; claims
    // sm4sh.msc.is-end-loop, sm4sh.motion.hold-end. (Before, 1 at every wrap too: those statuses changed to their own motion again each pass)
    case SYS(0x12, 0x2712): return x->motion_ended;
    case SYS(0x13, 1): return asu(x->frame);
    case SYS(0x13, 2): return asu(x->rate);
    // (9: the motion's rate now, as Meta Knight's and Robin's (claim sm4sh.s4p.motion-rate). Kirby's copies swap the ground and air motions by it:
    // `13: 1`, `13: 9`, then `12: 2b <kind> <frame> <rate>`; answered 0 it froze Pikachu's, Diddy's, Dedede's ... copies at rate 0 from their
    // first tick (S4P-KIRBY's survey). Bound for Kirby only: the other fighters' calls stay as recorded)
    case SYS(0x13, 9):
        if (!strcmp(sm4sh_char(w, e)->base.name, "kirby")) return asu(x->rate);
        goto fallback;
    // (0xB: the root motion's y step, as the motion energy carries it. Mega Man's up tilt main lands on it going down (sp_rockman_utilt 428 / 429:
    // -2.2304, -2.5813, then Landing 0x16 on the tick the floor is met); answered 0 he stood in the up tilt to its end. Bound for him alone;
    // claim sm4sh.rockman.utilt-air)
    case SYS(0x13, 0xB):
        if (!strcmp(sm4sh_char(w, e)->base.name, "rockman") && x->motion >= 0) {   // (the TransN step into this frame, scaled: the floor's landing zeroes the energy)
            const f32 f0 = x->frame - x->rate < 0.0F ? 0.0F : x->frame - x->rate;
            return asu((sm4sh_trans_at(w, e, x->motion, x->frame).y - sm4sh_trans_at(w, e, x->motion, f0).y) * sm4sh_fp(w, e, SM4SH_FP_SIZE));
        }
        goto fallback;
    // --- PostureModule ---
    case SYS(0x14, 0): if (n >= 2) e->posture.facing = asf(a[1]) < 0.0F ? -1 : 1; return 0;
    case SYS(0x14, 2): return 0;   // the model's rotation follows (sm4sh_model_lr)
    // 1: reverse the facing (the common turn's call site and Dedede's SpecialLwTurn 0x172 init: the facing reads -1 on the status's first
    // tick, sp_dedede_lw_walk 450; claim sm4sh.msc.posture-reverse)
    case SYS(0x14, 1): e->posture.facing = -e->posture.facing; return 0;
    case SYS(0x14, 0x2710): e->posture.facing = -e->posture.facing; return 0;
    // 3: set_pos(x, y, z). Greninja's Shadow Sneak strike (0x15B's init) puts him at the shadow's end, his floats 0x31 / 0x32, then GroundModule
    // 0x2716 keeps him on the floor (sp_gekkouga_s_tap 405, the y read as 0: he stays on his floor's height, the x his place); bound for him alone
    // (claim sm4sh.gekkouga.shadow-sneak)
    case SYS(0x14, 3):
        // (Corrin's hang on her stuck lance, 0x15D's init (kamui.mscsb script_2304): her height after this tick's move plus 0.2 x her rising speed
        // (energy 1's y, if it rises), so she stands 0.168 higher on it: 9.49 + 0.2 x 0.84 = 9.658, sp_kamui_s_pin 391 `14: 3 41e911d8 411a872c`;
        // claim sm4sh.kamui.lance-stick-height. Bound for that status alone: her common statuses' calls stay as they were)
        if (n >= 4 && sm4sh_cext(e)->status == 0x15D && !strcmp(sm4sh_char(w, e)->base.name, "kamui")) {
            e->posture.pos.x = asf(a[1]);
            e->posture.pos.y = asf(a[2]);
            sm4sh_limbs_follow(w, e);   // (the spear with her: 9.658 on that tick too)
            return 0;
        }
        if (n < 3 || strcmp(sm4sh_char(w, e)->base.name, "gekkouga")) goto fallback;
        e->posture.pos.x = asf(a[1]);
        // (in the air his height is the one this tick's move started from (float 0x32 the game's: 25.332 at 416 and 417, gk_s_air_tap), and the
        // strike's motion script rises from it (SpecialAirSAttackF's Add/Set_Momentum, sm4sh_acmd_s428.c). On the floor his height stays (GroundModule
        // 0x2716 below))
        if (e->situation != SM_GROUND) {
            e->posture.pos.y = e->posture.pos_prev.y;
        }
        return 0;
    case SYS(0x15, 0): return asu((f32)e->posture.facing);
    // --- WorkModule ---
    case SYS(0x16, 6): return n >= 2 ? (u32)get_int(w, e, a[1]) : 0;
    case SYS(0x16, 7): if (n >= 3) set_int(w, e, a[2], (s32)a[1]); return 0;
    case SYS(0x16, 9): if (n >= 2) set_int(w, e, a[1], get_int(w, e, a[1]) + 1); return 0;
    case SYS(0x16, 0xA): if (n >= 2) set_int(w, e, a[1], get_int(w, e, a[1]) - 1); return 0;
    case SYS(0x16, 0x10): case SYS(0x16, 0x2712): return n >= 2 && get_flag(w, e, a[1]);
    case SYS(0x16, 0x2710): if (n >= 2) set_flag(w, e, a[1], true); return 1;
    case SYS(0x16, 0x2711): if (n >= 2) set_flag(w, e, a[1], false); return 1;
    case SYS(0x16, 0x15): return n >= 2 && term(x, a[1]);
    case SYS(0x16, 0x16): if (n >= 2) term_set(x, a[1], true); return 0;
    case SYS(0x16, 0x17): if (n >= 2) term_set(x, a[1], false); return 0;
    case SYS(0x17, 0): return n >= 2 ? asu(get_float(w, e, a[1])) : 0;
    case SYS(0x16, 0): if (n >= 3) set_float(w, e, a[2], asf(a[1])); return 0;
    // --- StatusModule ---
    case SYS(0x18, 0): return (u32)x->status;
    case SYS(0x18, 7): return (u32)(x->next_status >= 0 ? x->next_status : x->status);   // (the status asked, else the status: the shift's only caller)
    case SYS(0x18, 1): return e->situation == SM_GROUND ? 0 : e->situation == SM_LEDGE ? 1 : 2;
    case SYS(0x18, 2):
        if (n >= 2) sm4sh_set_situation(w, e, a[1] == 0 ? SM_GROUND : a[1] == 1 ? SM_LEDGE : SM_AIR);
        return 0;
    case SYS(0x18, 3):   // change_status(status, clear the command buffer): processed after this main
        if (n >= 2) {
            x->next_status = (s32)a[1];
            if (n >= 3 && a[2]) sm4sh_pad_clear_commands(e);
        }
        return 0;
    case SYS(0x18, 5): {   // init_settings(situation, kinetic type, ground correct, cliff check, jostle, keep flag / int / float masks, ?)
        if (n < 9) return 0;
        if (a[1] != 0xFFFFFFFFu) sm4sh_set_situation(w, e, a[1] == 0 ? SM_GROUND : a[1] == 1 ? SM_LEDGE : SM_AIR);
        sm4sh_change_kinetic(w, e, (s32)a[2]);
        x->mw.ground_correct = (u8)a[3];
        x->mw.cliff_kind = (u8)a[4];
        x->mw.cliff_fresh = 1;
        x->mw.cliff_off = 0;
        x->mw.keep_flag = a[6];
        x->mw.keep_int = a[7];
        x->mw.keep_float = a[8];
        // the status work goes, but for what the masks keep (bit n: variable n)
        x->sflag &= a[6];
        for (u32 i = 0; i < S4_MSC_SINT; i++)
            if (!(a[7] >> i & 1)) x->mw.sint[i] = 0;
        for (u32 i = 0; i < 8; i++)
            if (!(a[8] >> i & 1)) x->sf[i] = 0.0F;
        // (and the floats past 8 alike: kept over a status change they made a second Homing Attack skip its spin, its float 8, the spin's
        // count, still at 30 from the first: the 2026-12-28 playtest, Sonic's note 2; claim sm4sh.msc.status-float-clear)
        for (u32 i = 8; i < 33; i++)
            if (i >= 32 || !(a[8] >> i & 1)) x->mw.sf_hi[i - 8] = 0.0F;
        return 0;   // (the transition terms and groups stay as they are: claim sm4sh.s47.term-groups)
    }
    case SYS(0x18, 6): return x->mw.changing || x->next_status >= 0;
    case SYS(0x18, 9): return (u32)x->mw.next;
    // set_fighter_status_data: its logging and attack classes aren't modelled; its 8th argument's bits turn the fighter (below)
    case SYS(0x18, 0x2713):
        // Its 8th argument's 0x1000 (the neutral specials' and most up specials': Mario's 0x11192 / 0x1000, Fox's Fire Fox 0x1422 / 0x1000):
        // the stick behind as the status begins turns the fighter at once, before its first record, the speed keeping its way in the world
        // (the turnaround: sp_falco_hi_air_back 330; Lucario's, Little Mac's, Samus's .. air up specials out of a drift away from the stage,
        // upb_ledge_*_side 332: facing +1, the carried -0.8 still -0.8); else the stick pushed behind in its frames 1 .. 3 turns it at frame 3,
        // speed and all (the B-reverse, sm4sh_start_turn_tick). The up specials whose 8th argument is 0 (Mario's, Luigi's, Captain Falcon's ..:
        // 0x1422 / 0) neither turn nor reverse with the stick held behind (upb_ledge_luigi_side, _captain_side ..: facing -1 throughout; Mario's
        // turn at frame 3 is his own script's, script_33). Claims sm4sh.special.start-turn-now, sm4sh.special.b-reverse.
        if (n >= 8 && (a[7] & 0x1000u)) {
            // (the model turns with it, on that first record: the hurtboxes posed at the new facing, upb_ledge_falco_side 332)
            if (x->pad.stick[0] * (f32)e->posture.facing <= -0.25F) e->posture.facing = -e->posture.facing, x->yaw_lr = (s8)e->posture.facing;
            else x->mw.start_turn = 1;
        }
        // its 0x10000000 (only the teleports' travels: Mewtwo's 0x15D, Palutena's 0x15C, Zelda's Farore's Wind 0x15A, and one of Cloud's):
        // the fighter faces the stick's side as the travel begins (upb_ledge_mewtwo_side 340, _palutena_side 347: facing -1 -> +1 with the
        // stick at (1, 0), the ledge caught facing it; the threshold is the turn's above, Tier 4; claim sm4sh.special.travel-turn)
        if (n >= 8 && (a[7] & 0x10000000u) && x->pad.stick[0] * (f32)e->posture.facing <= -0.25F)
            e->posture.facing = -e->posture.facing, x->yaw_lr = (s8)e->posture.facing;
        return 1;
    // --- GroundModule ---
    case SYS(0x1A, 0x2710): if (n >= 2) x->mw.ground_correct = (u8)a[1]; return 0;
    // GroundModule 0x2711: the status's cliff check set anew. 0 turns it off: Palutena's Warp travel turns it off at its start and back on, 2,
    // as the travel ends (upb_ledge_palutena_side 347 / 351: the game's 0x2725 answering 0 until then, 1 after, its 0x2724 0 on the tick it
    // came back; the catch at 352); init_settings' own 0 does not (Bowser's air Whirling Fortress, kind 0, catches: upb_ledge_koopa_below 424).
    // Claim sm4sh.cliff.special-kind
    case SYS(0x1A, 0x2716):   // (Greninja's, after the set_pos above: the game answers 1 on the floor, 0 in the air: gk_s_air_tap 417, R10-S4-FIGHTLEFT)
        if (strcmp(sm4sh_char(w, e)->base.name, "gekkouga")) goto fallback;
        return e->situation == SM_GROUND ? 1 : 0;
    case SYS(0x1A, 0x2711):
        if (n >= 2) {
            x->mw.cliff_fresh = a[1] != 0;
            x->mw.cliff_off = a[1] == 0;
            x->mw.cliff_kind = (u8)a[1];
        }
        return 0;
    // --- ArticleModule (the blaster gun: counted, not simulated) ---
    // is_exist(article): a counted prop, or a live ported article (Yoshi's up special lets go of the egg only while it exists: sp_yoshi_egg_far 394)
    case SYS(0x20, 0x2717):
        if (n >= 2 && sm4sh_art_is(w, e, (s32)a[1], S4ART_EGG)) return sm4sh_art_held_alive(w, e, (s32)a[1]);   // (the egg thrown is not his: claim sm4sh.yoshi.hi-egg-exist)
        return n >= 2 && ((a[1] < 32 && ((x->mw.articles >> a[1]) & 1)) || sm4sh_art_alive(w, e, (s32)a[1]));
    // change_status(article, status): the ported article to that status at once (Zelda's 0x155 end puts the Phantom in its charge status 1 or
    // its vanish 4, sp_zelda_lw_max 399); another article's: 1, the unbound answer
    // count(article): how many of that ported article are out (Mega Man's up special removes the older Rush Coil when two would stand)
    case SYS(0x20, 1): return n >= 2 ? sm4sh_art_count(w, e, (s32)a[1]) : 0;
    case SYS(0x20, 0x2714): if (n >= 3) sm4sh_art_status(w, e, (s32)a[1], (s32)a[2]); return 1;
    // (0x2713 the same for Din's Fire: Zelda's SpecialS end bursts it, status 1, on its flag 0xF: sp_zelda_s_far 445 / 446; claim sm4sh.zelda.dein-burst)
    // (and the Gunner's Stealth Burst: his SpecialS2End's flag 0xF stops the bomb, status 1, mii_g_s2_art 433 / 434)
    case SYS(0x20, 0x2713): if (n >= 3 && (sm4sh_art_is(w, e, (s32)a[1], S4ART_DEIN) || sm4sh_art_is(w, e, (s32)a[1], S4ART_SBURST))) sm4sh_art_status_only(w, e, (s32)a[1], (s32)a[2]); return 1;   // (its main runs in its own update: the burst's 15 frames, the explosion at 460)
    case SYS(0x20, 0x2711):
        if (n >= 2 && a[1] < 32) x->mw.articles &= ~(1u << a[1]);
        if (n >= 2) sm4sh_limb_remove(w, e, (s32)a[1]);
        if (n >= 2) sm4sh_art_remove(w, e, (s32)a[1]);
        return 1;
    // an anchored limb's motion (article, motion table index, ?): Corrin's dragon parts (sm4sh_weapon.c, claim sm4sh.kamui.limb-articles:
    // the dragon hand's motions 14, 13, 12, 9 in sp_kamui_n_hold follow these calls, each from frame 0); another article's: 1, the game's
    // answer in every systrace call (sm4sh_msc_sys_wide.c). (0x2720 (article, value) after it is not the frame: the value reads 1.0 and the
    // recorded motion starts at 0; it stays in the wide table.)
    case SYS(0x20, 0x2715):   // (a ported article's motion too: the Phantom's full charge, motion 8, sp_zelda_lw_max 447)
        if (n >= 3 && !sm4sh_limb_motion(w, e, (s32)a[1], (s32)a[2])) sm4sh_art_owner_motion(w, e, (s32)a[1], (s32)a[2]);
        return 1;
    // shoot(article, ?): the article goes to its shoot status at once (Dedede's side special lets go of the Gordo: its status 1 on the
    // call's tick, sp_dedede_gordo_far 408; claim sm4sh.gordo.shoot); one the sim doesn't port answers 0, the unbound answer
    // (a held charge shot of a simple weapon is let go by it too: Link's arrow when B is let go, Greninja's shuriken; claim sm4sh.weapon.held-charge)
    case SYS(0x20, 0x271A): return n >= 2 && (sm4sh_weapon_release_held(w, e, (s32)a[1]) || sm4sh_art_shoot(w, e, (s32)a[1]));
    // Yoshi's egg is let go by 0x2719 (article): the egg's status 0 on the tick after the one whose motion set the flag his main reads (sp_yoshi_egg_far
    // 394: the flag at the motion's frame 17, 393; the game's main ran before that tick's motion update, the sim's after it), made at the egg's next
    // update (claim sm4sh.egg.shoot)
    // (the Leaf Shield is thrown on the call's tick, its status 1 then: sp_rockman_lw_throw 460)
    case SYS(0x20, 0x2719):
        if (n >= 2 && sm4sh_ride_shoot(w, e, (s32)a[1])) return 1;   // (Villager's balloons: sm4sh_art_dhj.c)
        if (n >= 2 && !sm4sh_weapon_release_held(w, e, (s32)a[1]) && !sm4sh_art_shoot_now(w, e, (s32)a[1])) sm4sh_art_shoot_later(w, e, (s32)a[1]);
        return 1;
    // can_generate(article): 0 while a ported article of that number is out (sp_dedede_gordo_twice 470: Dedede's second Gordo is refused
    // while the first bounces); any other article 1, the game's answer in every systrace call (sm4sh_msc_sys_wide.c)
    case SYS(0x20, 0x2727):
        if (n >= 2 && a[1] == 0 && sm4sh_char(w, e)->pikmin) return sm4sh_pikmin_room(w, e);   // (Olimar's Pluck: the party has room, claim sm4sh.pikmin.party-pluck)
        return n >= 2 && sm4sh_art_alive(w, e, (s32)a[1]) ? 0 : 1;
    // --- the fighter's own ---
    case SYS(0x21, 0xD): case SYS(0x21, 0x55): case SYS(0x21, 0x61): return 0;   // effects, sounds, the final smash's
    // --- CancelModule, AttackModule ---
    // GroundModule get_touch_flag of a fighter (0x1A selector 0xA): the sides touched, 8 for the floor (Winged Pikmin's glide lands on it: pk_hi_two 585 .. 589 -> 0,
    // 590 -> 8, the status the next tick; claim sm4sh.pikmin.winged-land)
    case SYS(0x1A, 0xA): return e->situation == SM_GROUND ? 8u : 0u;
    case SYS(0x23, 0x2713): return enable_cancel(w, e);
    case SYS(0x2E, 0x2719): sm4sh_hit_clear_attacks(e); return 1;
    // --- StopModule: the victim's stop, the attacker's (and how far its motion creeps a frame) ---
    case SYS(0x30, 1): return x->stop_victim > 0;
    case SYS(0x49, 2): case SYS(0x49, 3): return x->stop_attack > 0;
    case SYS(0x4C, 0): return asu(x->stop_attack_n > 0 ? x->rate / (4.0F * (f32)x->stop_attack_n) : 0.0F);
    // --- the reflector ---
    case SYS(0x36, 0): reflector_on(w, e); return 0;
    // Falco's Reflector: his SpecialLw main turns it on with 0x2710 (3, 0, 3) as the status begins and off with 0x2711 (3, 0, 3) from the
    // window's end (falco.mscsb 0x58a02 / 0x58a6e; sp_falco_lw_laser 318 on, 351 .. off, both answered 1), the same reflector as Fox's
    // from his own group 16 (50, 9, x1.2, x1.3): it turns Fox's laser at 323, which hits Fox for 1.47 x 1.2 = 1.764 at 335. Read as the
    // constant 1 (sm4sh_msc_sys_wide.c) the Reflector turned nothing: the 2026-12-28 playtest's "not reflecting" (claim sm4sh.falco.reflector)
    case SYS(0x36, 0x2710): case SYS(0x36, 0x2711):
        if (n != 4 || a[1] != 3 || a[3] != 3 || strcmp(sm4sh_char(w, e)->base.name, "falco")) goto fallback;
        if (a[0] == 0x2710) {
            reflector_on(w, e);
            // (on the Reflector's own joint 1002, which his kick sends out 37 ahead and brings back: the bone the SpecialLw script's box
            // rides, 49.1 at 322, 39.9 at 323 as it turns the laser, 23.0 at 331; the sphere the shared rule's, at its centre)
            const s16 bj = sm4sh_joint_bone(sm4sh_char(w, e), S4_FALCO_REFLECTOR_JOINT);
            if (e->hit.reflect.mode && bj >= 0) e->hit.reflect.bone = bj, e->hit.reflect.offset = v3(0.0F, 0.0F, 0.0F);
        } else if (e->hit.reflect.mode == SM_RFL_REFLECT) memset(&e->hit.reflect, 0, sizeof e->hit.reflect);
        return 1;
    default:
    fallback:
        if (id == 0x21 && sel >= 1000) return fighter_own(c, sel, a, n);
        if (id == 0x18 && sel == 0xD && sm4sh_msc_approx(w, e)) return (u32)x->prev_status;   // (the approximate specials' old reading)
        {
            u32 r;
            if (sm4sh_capture_sys(w, e, id, a, n, &r)) return r;   // (a special's capture: its CatchModule, sm4sh_inhale.c)
        }
        {
            u32 r;
            if (sm4sh_msc_sys_s47(c, id, a, n, &r)) return r;
        }
        if (sm4sh_msc_status(w, e, x->status)) {
            bool done;
            u32 r = sm4sh_msc_sys_approx(c, id, a, n, &done);
            if (done) return r;
        }
        {
            u32 r;
            if (sm4sh_msc_sys_wide(c, id, a, n, &r)) return r;   // the roster-wide fallback (sm4sh_msc_sys_wide.c)
        }
        return unbound(c, id, a, n);
    }
}

// --- the approximate specials' natives (sm4sh_msc.h) ------------------------------------------------------------
// Guesses from the call sites (the arguments' shapes, Ultimate's module methods of the same place), not the
// game's systrace: research/sm4sh/divergences.toml "approximate specials".

bool sm4sh_msc_approx(const World *w, const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return false;
    const Sm4shChar *ch = sm4sh_char(w, e);
    const Sm4shExt *x = sm4sh_cext(e);
    if (!(ch->msc_specials >> SM4SH_MSC_APPROX) || !sm4sh_msc_status(w, e, x->status)) return false;
    s32 k = special_of(ch, x, x->status);
    // (Mega Man's Leaf Shield throw reached from an attack's pre (no special running, sm4sh_msc_own_status) is his Down special's status as from
    // the special: its frame-19 Set_Frame_Duration(0.8) plays from the next advance, 19.375 -> 20.625 at sp_rockman_lw_attack 492, as from the
    // special (sp_rockman_lw_throw 472); ours took it a tick late, 19.375 -> 20 -> 21.25 (S4-ATTACH; claim sm4sh.rockman.leaf-attack-rate))
    if (k < 0 && x->status == 0x157 && !strcmp(ch->base.name, "rockman")) k = 3;
    return k >= 0 && (ch->msc_specials >> (SM4SH_MSC_APPROX + k) & 1);
}

// --- Yoshi's up special (Egg Throw, status 0x154): what the game's code does beside its MSC (claims sm4sh.yoshi.hi-turn, -air-rise) ---
// Neither is in the status scripts (2246..2251 call no turn and no speed native, and the air path changes no kinetic type) nor in the
// game scripts; both are fitted to the recordings.
bool sm4sh_msc_yoshi_hi(const World *w, const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return false;
    const Sm4shChar *ch = sm4sh_char(w, e);
    return ch->msc && sm4sh_cext(e)->status == ch->msc_first + 2 && !strcmp(ch->base.name, "yoshi");
}

// The stick held back when the egg is made (its GENERATE_ARTICLE(1), the status main's on the tick the game script's flag 0xD goes on,
// frame 3) turns Yoshi round, so the egg is made and thrown the new way (sp_yoshi_egg_back: the stick back from 382, the turn at 383, not
// at 382 although the main read the stick back then; _back2, held back from 388, past the make, keeps him facing).
static void yoshi_hi_turn(World *w, Entity *e, s32 article)
{
    if (article != 1 || !sm4sh_msc_yoshi_hi(w, e)) return;
    if (sm4sh_cext(e)->pad.stick[0] * (f32)e->posture.facing <= sm4sh_cp(w, e, SM4SH_CP_TURN_STICK_X))
        e->posture.facing = (s8)-e->posture.facing;
}

// Entered in the air, the status sets his gravity energy to its own rise: up at column 1 of his vl group 14's row (1.9), falling by
// column 2 (0.07) to column 3 (1.29), not his own 0.08 and fall speed (sp_yoshi_egg_air 392: 1.9 on the status's first tick, 1.83 ..
// 0.01 at 419, -1.29 from 440). Row 0 (the special's default form).
// Each further throw in the same time in the air rises by column 4 (0.5) of the last: 1.9, 0.95, 0.475 (sp_yoshi_hi_spam_high 412, 465,
// 518; _spam 386, 439); the double jump between keeps the count (sp_yoshi_hi_jump2 448: 0.95 after the jump at 445), the ground sets it
// back (that scenario's first recording, after a landing: 1.9). Claim sm4sh.yoshi.hi-rise-halves.
static void yoshi_hi_enter(World *w, Entity *e)
{
    if (!sm4sh_msc_yoshi_hi(w, e) || e->situation != SM_AIR) return;
    const Sm4shChar *ch = sm4sh_char(w, e);
    enum { G = 14, RISE = 1, ACCEL = 2, FALL = 3, DECAY = 4 };
    if (ch->nvl <= G || !ch->vl[G].v || ch->vl[G].per <= FALL) return;
    Sm4shExt *x = sm4sh_ext(e);
    Sm4shEnergy *en = &x->en[S4_KE_GRAVITY];
    f32 rise = sm4sh_vl(w, e, ch, G, RISE);
    if (ch->vl[G].per > DECAY)
        for (u8 i = 0; i < x->air_hi_n; i++) rise *= sm4sh_vl(w, e, ch, G, DECAY);
    if (x->air_hi_n < 255) x->air_hi_n++;
    en->speed[1] = rise;
    en->accel[1] = -sm4sh_vl(w, e, ch, G, ACCEL);
    en->stable[1] = sm4sh_vl(w, e, ch, G, FALL);
}

// R.O.B.'s Gyro (SpecialLw 0x155): its main plays the motion in status int 0x11000003 on the ground and 0x11000004 in the air, which no MSC
// writes: the game's code puts SpecialLwStart (0x245) and SpecialAirLwStart (0x25D) there as the status starts (sp_robot_lw_hold 380: `16: 6
// 11000003 -> 245`). With them the start's end goes to the charge (0x15D, 386) and held B charges it (claim sm4sh.robot.gyro-start). The
// default form's motions (the custom ones are _C2 / _C3, the next two kinds: Tier 4).
// The start's end and the charge read the charge's top in status float 6 (90: `17: 0 1000006 -> 42b40000` at 386 .. 475), his down special
// row's column 0 (vl group 15), likewise the game's code's: set as each of the three starts.
// The fire (0x15F): its main plays the motion in int 0x11000003 / 4 as the start's do, which the game's code sets to SpecialLw (0x255) and
// SpecialAirLw (0x26D) before the status's first run (sp_robot_lw_fire_mid 420: `16: 6 11000003 -> 255`, read in its first tick); ours set none
// and it replayed the start's SpecialLwStart. With his Gyro already out, the miss motions (SpecialLwMiss 0x259, SpecialAirLwMiss 0x271: Tier 4,
// unrecorded; claim sm4sh.robot.gyro-shot)
static void robot_lw_pre(World *w, Entity *e)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    if (!ch || strcmp(ch->base.name, "robot") || sm4sh_ext(e)->status - ch->msc_first != 0xD) return;
    const bool out = sm4sh_artg_out(w, e);
    sm4sh_work_int_set(w, e, 0x11000003u, out ? 0x259 : 0x255);
    sm4sh_work_int_set(w, e, 0x11000004u, out ? 0x271 : 0x26D);
}

// Diddy Kong's down special (SpecialLw 0x155): its MSC plays SpecialLw / SpecialAirLw when status flag 0x21000012 is on, the miss motions when
// off, which the game's code sets as the status starts: on while no peel of his is in the match (sp_diddy_lw_slip 310: `16: 10 21000012 -> 1`;
// ours read 0 and played SpecialLwMiss; claim sm4sh.diddy.banana-throw)
static void diddy_lw_pre(World *w, Entity *e)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    if (!ch || strcmp(ch->base.name, "diddy") || sm4sh_ext(e)->status - ch->msc_first != 3) return;
    sm4sh_work_flag_set(w, e, 0x21000012u, !sm4sh_item_peel_out(w, e));
}

static void robot_lw_enter(World *w, Entity *e)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    if (!ch || strcmp(ch->base.name, "robot")) return;
    const s32 r = sm4sh_ext(e)->status - ch->msc_first;
    if (r == 7) {   // (Robo Burner's fall 0x159 lands by term 0x1B, which the game reads as on from its first tick: sp_robot_hi 404 .. 465; claim sm4sh.robot.burner)
        term_set(sm4sh_ext(e), 0x1E00001Bu, true);
        return;
    }
    if (r == 5) {   // (Arm Rotor's spin: below)
        enum { S = 13, FUEL = 6, END = 7 };
        sm4sh_work_float_set(w, e, S4_ROBOT_SPIN_FLOAT, 0.0F);
        if (ch->nvl > S && ch->vl[S].v && ch->vl[S].per > END) {
            sm4sh_work_float_set(w, e, 0x01000006u, sm4sh_vl(w, e, ch, S, FUEL));
            sm4sh_work_float_set(w, e, 0x01000008u, sm4sh_vl(w, e, ch, S, END));
        }
        return;
    }
    if (r != 3 && r != 0xB && r != 0xC) return;
    if (r == 3) {
        sm4sh_work_int_set(w, e, 0x11000003u, 0x245);
        sm4sh_work_int_set(w, e, 0x11000004u, 0x25D);
    }
    enum { G = 15, TOP = 0 };
    if (ch->nvl > G && ch->vl[G].v && ch->vl[G].per > TOP) sm4sh_work_float_set(w, e, 0x01000006u, sm4sh_vl(w, e, ch, G, TOP));
}

// Arm Rotor's spin (SpecialS 0x157, Tier 4: one recording, sp_robot_s 395 .. 432): its main ends the spin (to 0x158) once status float 6
// is at or under status float 8; the game's code sets them as the status starts to his side special row's columns 6 and 7 (60 and 30, vl
// group 13) and takes column 10 (0.6) off float 6 each tick of the status's first column-11 (30) frames, column 12 (1.7) after
// (`17: 0 1000006` 395: 60, 396: 59.4 .. 424: 42.6, 425: 40.9 .. 432: 29; claim sm4sh.robot.arm-rotor). The B presses that lengthen it
// are not recorded. The spin itself is that fuel too: his upper body (Waist6N) turns by the fuel's degrees each tick, the motion's own 1 degree a
// frame not added (sp_robot_s's traced hurtboxes: the arm turns 60, 59.4, 58.8 .. 42.6, 40.9 .. 30.7 degrees a tick, 396 .. 432; the 2026-12-28
// playtest: "that special is missing a rotation"); the turn so far is kept in status float S4_ROBOT_SPIN_FLOAT (ours: the game's place is not
// read) and sm4sh_skel.c poses the joint by it (claim sm4sh.robot.arm-rotor-spin).
// The charge's count (instance float 0x30, which its main compares with the top): one more each tick of the charge (0x15D on the ground, 0x15E in
// the air) after its first, by the game's code (sp_robot_lw_hold 386: 0, 387: 1 .. 476: 90, then Wait). Kept between uses (Tier 4: no
// recording charges twice or fires a charged Gyro).
// Robo Beam's charge (instance float 0x2F, which SpecialN's main compares with his neutral special row's column 5, 160, to fire the beam,
// article 2, and then zeroes): the game's code starts it at column 4 (300) and adds one a tick to column 6 (860), whatever his status
// (sp_robot_n_twice: `17: 0 2f` 404: 698, 524: 120, 764: 240; counted from tick 7 of the match, before the entry; claim sm4sh.robot.beam-charge).
static f32 *robot_beam_slot(Sm4shExt *x)
{
    for (u32 pass = 0; pass < 2; pass++)
        for (u32 i = 0; i < 8; i++)
            if (x->mw.ifloat_id[i] == 0x2Fu + 1u || (pass && x->mw.ifloat_id[i] == 0)) {
                if (pass) x->mw.ifloat_id[i] = 0x2Fu + 1u, x->mw.ifloat[i] = 0.0F;
                return &x->mw.ifloat[i];
            }
    return NULL;
}

void sm4sh_msc_robot_tick(World *w, Entity *e)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    enum { G = 12, START = 4, TOP = 6 };
    if (!ch || strcmp(ch->base.name, "robot") || ch->nvl <= G || !ch->vl[G].v || ch->vl[G].per <= TOP) return;
    Sm4shExt *x = sm4sh_ext(e);
    f32 *v = robot_beam_slot(x);
    if (!v) return;
    if (w->tick < 7) *v = sm4sh_vl(w, e, ch, G, START);
    else if (*v < sm4sh_vl(w, e, ch, G, TOP)) *v += 1.0F;
}

void sm4sh_msc_robot_charge(World *w, Entity *e)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    if (!ch || strcmp(ch->base.name, "robot")) return;
    sm4sh_robot_burner_tick(w, e);   // (Robo Burner's speed: sm4sh_kinetic.c)
    const s32 r = sm4sh_ext(e)->status - ch->msc_first;
    if (r == 5) {   // (Arm Rotor's spin)
        enum { S = 13, SLOW_FRAMES = 11, SLOW = 10, FAST = 12 };
        if (ch->nvl > S && ch->vl[S].v && ch->vl[S].per > FAST) {
            // the upper body's turn: the fuel left, in degrees, each tick (below)
            f32 a = sm4sh_work_float(w, e, S4_ROBOT_SPIN_FLOAT) + sm4sh_work_float(w, e, 0x01000006u);
            if (a >= 360.0F) a -= 360.0F;
            sm4sh_work_float_set(w, e, S4_ROBOT_SPIN_FLOAT, a);
            const f32 d = (f32)sm4sh_ext(e)->status_frame < sm4sh_vl(w, e, ch, S, SLOW_FRAMES) ? sm4sh_vl(w, e, ch, S, SLOW) : sm4sh_vl(w, e, ch, S, FAST);
            sm4sh_work_float_set(w, e, 0x01000006u, sm4sh_work_float(w, e, 0x01000006u) - d);
        }
        return;
    }
    if (r == 0xD) {   // (the fire: its Gyro, sm4sh_art_gyro.c)
        sm4sh_artg_fire_tick(w, e);
        return;
    }
    if (r != 0xB && r != 0xC) return;
    const f32 top = sm4sh_work_float(w, e, 0x01000006u), v = sm4sh_work_float(w, e, 0x30u) + 1.0F;
    sm4sh_work_float_set(w, e, 0x30u, top > 0.0F && v > top ? top : v);
}

u32 sm4sh_msc_sys_approx(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, bool *done)
{
    World *w = c->w;
    Entity *e = c->e;
    Sm4shExt *x = sm4sh_ext(e);
    u32 sel = n ? a[0] : 0;
    *done = true;
    switch (SYS(id, sel)) {
    // --- math (Pikachu's SpecialHi aims with them): 0 sqrt, 1 atan2(y, x), 4 cos, 5 sin, 7 the angle between
    // two vectors, 0xA a vector normalized (its x; 8 then its y) ---
    case SYS(0x0A, 0): return n >= 2 && asf(a[1]) > 0.0F ? asu(sm_sqrtf(asf(a[1]))) : 0;
    // (1 atan2, 4 cos, 5 sin and 7 the angle between two vectors moved to sm4sh_msc_sys_s47.c: verified on Fire Fox)
    case SYS(0x0A, 0xA):
        if (n >= 3) {
            f32 vx = asf(a[1]), vy = asf(a[2]), l = sm_sqrtf(vx * vx + vy * vy);
            x->mw.norm_y = l > 0.0F ? vy / l : 0.0F;
            return asu(l > 0.0F ? vx / l : 0.0F);
        }
        return 0;
    case SYS(0x0A, 8): return asu(x->mw.norm_y);
    // --- ControlModule: a button pressed (0x2710) or let go (0x2711) this frame (the charges' fire: Aura Sphere) ---
    // Cloud's Cross Slash (0x153 and its later strikes): the status's init reads B at once (script_2259) and a press it sees while its
    // input window (flag 0x2100000D) is still off locks the next strike out (flag 0x2100000F); the game answers 0 on the status's first tick,
    // as the sword fighters' Dancing Blade does (sm4sh_msc_sys_s4l.c, claim sm4sh.input.trigger-spent; sp_cloud_s_left 310: sys0E(2710 1) 0
    // in the game). Before, the press that started the special was the lock-out, so no later strike came (the 2026-12-30 playtest's
    // 151457_cloud note 1; claim sm4sh.cloud.cross-slash-chain)
    case SYS(0x0E, 0x2710):
        if (x->status_frame == 0 && !strcmp(sm4sh_char(w, e)->base.name, "cloud")) return 0;
        return n >= 2 && a[1] < 32 ? ((x->pad.button & ~x->pad.button_prev) >> a[1]) & 1 : 0;
    case SYS(0x0E, 0x2711): return n >= 2 && a[1] < 32 ? ((~x->pad.button & x->pad.button_prev) >> a[1]) & 1 : 0;
    // --- KineticModule's kind; PostureModule::set_stick_lr (a B-reverse); StatusModule's change request ---
    case SYS(0x10, 0x18): return x->kinetic_type;
    case SYS(0x14, 0x271C):
        if (x->pad.stick[0] > 0.2F || x->pad.stick[0] < -0.2F) e->posture.facing = x->pad.stick[0] < 0.0F ? -1 : 1;
        return 0;
    // a change asked from a pre line (Dedede's side special with the Gordo still out: 0x153's pre asks 0x169): the request answers 1 and the
    // shift's 0x18 7 reads the asked status, whose pre the shift then runs in place (claim sm4sh.msc.pre-change)
    case SYS(0x18, 0x2711): if (n >= 2) x->next_status = (s32)a[1]; return 1;
    // --- MotionModule: a motion kind's end frame (an int; the exact form without the kind: claim sm4sh.s47.motion-end). Cloud's
    // Climhazzard landing divides it by its landing frames for the motion's rate (claim sm4sh.msc.motion-end-kind) ---
    case SYS(0x12, 0):
        if (n >= 2) {
            const Sm4shMotionDef *m = sm4sh_motion_def(w, e, (s32)a[1]);
            return m && m->clip ? (u32)(s32)m->end : 0;
        }
        *done = false;
        return 0;
    // --- GroundModule's floor normal (x, y) ---
    // (1B 5 / 6 the floor normal moved to sm4sh_msc_sys_s47.c)
    // --- KineticModule: reset an energy (energy, reset type, speed x, y), its brake, stable speed, limit;
    // an energy's speed x / y ---
    // (10 0xE reset an energy, 0x10 its brake, 0x14 its limit moved to sm4sh_msc_sys_s47.c; 0x15 stays: not called by Fox, the approximate table's limit)
    case SYS(0x10, 0x15):
        if (n >= 3) sm4sh_energy_param(e, (s32)a[1], 2, asf(a[2]), n >= 4 ? asf(a[3]) : 0.0F, n < 4);
        return 0;
    case SYS(0x10, 0x16): case SYS(0x10, 0x17):   // (the stick factor / add of a CTRL_MOVE control energy: sm4sh_kinetic.c)
        if (n >= 2) sm4sh_control_move_param(e, sel == 0x17, asf(a[1]));
        return 0;
    case SYS(0x11, 0xA): case SYS(0x11, 0xB):
        return n >= 2 && a[1] < S4_KE_COUNT ? asu(x->en[a[1]].speed[sel - 0xA]) : 0;
    // KineticModule 0x11 8 / 9 (energy): its limit x / y (-1 none). Samus's ball reads her control energy's after its reset to scale it (her 0x15E / 0x161
    // init: 1.0617 and -1 in the air after a roll, sp_samus_lw_touch 464; claim sm4sh.msc.energy-limit-read)
    case SYS(0x11, 8): case SYS(0x11, 9):
        return n >= 2 && a[1] < S4_KE_COUNT ? asu(x->en[a[1]].limit[sel - 8]) : 0;
    // --- MotionModule::set_rate ---
    case SYS(0x12, 4):
        if (n >= 2 && asf(a[1]) > 0.0F) x->rate = asf(a[1]);
        return 0;
    // (16 0x11 / 0x12 on_flag / off_flag moved to sm4sh_msc_sys_s47.c)
    // --- GroundModule::is_touch(sides): 8 the floor, 2 / 4 the walls, 1 the ceiling ---
    // (this tick's contacts, CollState.mask_curr: the line fields keep the last wall and ceiling met for good, so a fighter that had once
    // touched a wall read as touching it ever after; Ike's Quick Draw then went to StopWall 0x69 in the open, a status not ported: fuzz)
    // (8 is the floor, 1 the ceiling, as Ultimate's GROUND_TOUCH_FLAG_DOWN / _UP: Donkey Kong's Spinning Kong on the ground asks 8 in its exec
    // (msc script_2259) and the game answers 1, sp_donkey_hi_ground 330 `1a: 2722 8 -> 1`, so it keeps the gravity off and the ground's
    // brakes; Pac-Man's move along the floor the same, sp_pacman_s_hold 420; every recorded `2722 1` answers 0. The table had 1 and 8 the other
    // way round: claim sm4sh.msc.ground-touch-sides)
    case SYS(0x1A, 0x2722): {
        const u32 m = e->coll.mask_curr;
        u32 t = (e->situation == SM_GROUND ? 8u : 0u) | ((m & SM_COLL_RWALL) ? 2u : 0u) | ((m & SM_COLL_LWALL) ? 4u : 0u) |
                ((m & SM_COLL_CEIL) ? 1u : 0u);
        return n >= 2 && (t & a[1]) != 0;
    }
    // --- ArticleModule::generate(article) from the MSC ---
    case SYS(0x20, 0x2710):
        if (n >= 2) {
            yoshi_hi_turn(w, e, (s32)a[1]);
            sm4sh_weapon_generate(w, e, (s32)a[1]);
        }
        return 1;
    default:
        *done = false;
        return 0;
    }
}

// --- a weapon's natives -----------------------------------------------------------------------------------------

static u32 sys_weapon(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n)
{
    World *w = c->w;
    Entity *e = c->e;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    u32 sel = n ? a[0] : 0;
    u32 r;
    if (sm4sh_msc_sys_art(c, id, a, n, &r)) return r;   // a ported article's (sm4sh_msc_sys_art.c; the bullet's calls never reach it)
    switch (SYS(id, sel)) {
    case SYS(0x12, 1):
        if (n >= 4) {
            x->motion = (s32)a[1];
            x->frame = asf(a[2]);
            x->rate = asf(a[3]);
            x->motion_changed = 1;
        }
        return 0;
    case SYS(0x12, 0x2712): return 0;
    case SYS(0x13, 1): return asu(x->frame);
    case SYS(0x15, 0): return asu((f32)x->lr);
    case SYS(0x16, 6): case SYS(0x16, 9): case SYS(0x16, 0xA): case SYS(0x16, 7): {
        u32 wid = id == 0x16 && sel == 7 ? (n >= 3 ? a[2] : 0) : (n >= 2 ? a[1] : 0);
        s32 *p = NULL;
        u32 k = wid & 0xFFFFFF;
        if ((wid >> 24) == 0x10 && k < 8) p = &x->iint[k];
        else if ((wid >> 24) == 0x11 && k < 4) p = &x->sint[k];
        if (!p) return unbound(c, id, a, n);
        if (sel == 6) return (u32)*p;
        if (sel == 7) *p = (s32)a[1];
        else if (sel == 9) (*p)++;
        else (*p)--;
        return 0;
    }
    case SYS(0x18, 0): case SYS(0x18, 7): return (u32)x->status;
    case SYS(0x18, 1): return x->situation;
    case SYS(0x18, 2): if (n >= 2) x->situation = (u8)a[1]; return 0;
    case SYS(0x18, 3): if (n >= 2) x->next_status = (s32)a[1]; return 0;
    case SYS(0x18, 5):   // init_settings(situation, kinetic type, ground correct, ...)
        if (n >= 4) {
            if (a[1] != 0xFFFFFFFFu) x->situation = (u8)a[1];
            x->ground_correct = (s32)a[3];
            x->sflag = 0;
            memset(x->sint, 0, sizeof x->sint);
            memset(x->sfloat, 0, sizeof x->sfloat);
        }
        return 0;
    case SYS(0x18, 6): return x->next_status >= 0;
    case SYS(0x18, 9): return (u32)x->next_status;
    case SYS(0x1A, 0x2722): return n >= 2 && (x->hit_ground & a[1]) != 0;   // the stage touch this tick (the mask's sides)
    case SYS(0x1C, 6): return 0;   // an effect
    case SYS(0x21, 9): x->removed = 1; return 0;   // remove itself
    case SYS(0x21, 0xC): case SYS(0x39, 0x2710): return 0;
    case SYS(0x2E, 0x2719): hitbox_clear_all(&e->hit); return 1;
    case SYS(0x30, 1): case SYS(0x49, 2): case SYS(0x49, 3): return 0;   // no weapon stops (Fox's lasers take no hitlag)
    case SYS(0x4C, 0): return 0;
    default:
        (void)w;
        if (sm4sh_msc_sys_presentation(id, a, n, &r)) return r;   // (an effect, sound or rotation request: sm4sh_msc_sys_wide.c)
        return unbound(c, id, a, n);
    }
}

u32 sm4sh_msc_sys(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n)
{
    bool done;
    u32 r = sys_runtime(c, id, a, n, &done);
    if (done) return r;
    if (c->init) {   // the entry at load: nothing but the runtime and the fighter's own setup (sys 0x21 0x32)
        if (id == 0x21) return 0;
        if (c->ov && id == 0x16 && n >= 2 && a[0] == 6)   // (a Mii's variant callback: the slot's status and the variant's id, mii_bind)
            return a[1] == 0x10000046u ? (u32)c->mii_status : a[1] == 0x10000047u ? (u32)c->mii_id : 0;
        return unbound(c, id, a, n);
    }
    if (!c->e) return 0;
    if (id == 0x1C) {   // EffectModule: the request it makes, as a presentation event, and the handle a request answers (sm4sh_msc_fx.c)
        u32 h;
        sm4sh_msc_fx(c, a, n, &h);
        r = c->e->kind == SM_KIND_FIGHTER ? sys_fighter(c, id, a, n) : sys_weapon(c, id, a, n);
        return h ? h : r;
    }
    if (c->e->kind == SM_KIND_FIGHTER) return sys_fighter(c, id, a, n);
    return sys_weapon(c, id, a, n);
}

// --- the common library's transition groups, which the C side runs ---------------------------------------
// script_39 (sub_wait_ground_check_common: the specials, items, the attack group, the jumps, dash, squat,
// turn, walk) and script_49 (the air group: the specials, the ledge, the aerials, the air dodge, the jump)
// are the C statuses' ground and air groups (sm4sh_status.c), which run in their place: the same checks in
// the same order, already fitted to the traces; each returns 1 when it changed the status. Their indices
// hold for every fighter file (the common library is scripts 0..2238 in each: tools/sm4sh_msc_survey.py).
bool sm4sh_msc_native(Sm4shMscCtx *c, u32 fn, u32 *ret)
{
    if (c->f->shf && c->e && sm4sh_shf_call(c, fn, ret)) return true;   // the fighter's own scripts the shared code runs
    if (!c->e || c->e->kind != SM_KIND_FIGHTER || c->f->weapon || c->f->nscripts < SM4SH_MSC_COMMON) return false;
    // an exact special (Fox's: every native it calls is bound and checked against the game's systrace) runs the common
    // library's groups as bytecode too, so the native-call log is the game's (claim sm4sh.s47.groups-bytecode); the
    // approximate ones keep the C stand-ins
    if (c->e && sm4sh_msc_status(c->w, c->e, sm4sh_cext(c->e)->status) && !sm4sh_msc_approx(c->w, c->e)) return false;
    if (fn == c->f->script[39]) {
        *ret = c->e->situation == SM_GROUND && sm4sh_group_ground(c->w, c->e);
        return true;
    }
    if (fn == c->f->script[49]) {
        *ret = c->e->situation != SM_GROUND && sm4sh_group_air(c->w, c->e);
        return true;
    }
    // script_51 (the air statuses' ledge check) for an approximate special: sm4sh_cliff.c's
    // (none with the status's cliff check turned off by GroundModule 0x2711, nor on the tick it was set: init_settings or 0x2711 in this
    // main, the game's 0x2725 or 0x2724 answering 0 then: Charizard's air Flare Blitz start, upb_ledge_lizardon_side 332 / 333, Diddy's
    // barrel flight 339; claim sm4sh.cliff.special-kind)
    if (fn == c->f->script[51] && sm4sh_msc_approx(c->w, c->e)) {
        const Sm4shExt *cx = sm4sh_cext(c->e);
        *ret = c->e->situation != SM_GROUND && !cx->mw.cliff_off && !cx->mw.cliff_fresh && sm4sh_cliff_check(c->w, c->e);
        return true;
    }
    return false;
}

// --- the fighter side of the MSC-run statuses ------------------------------------------------------------------

const Sm4shMscFile *sm4sh_msc_file_of(const World *w, const Entity *e)
{
    if (e->kind == SM_KIND_FIGHTER) return sm4sh_char(w, e)->msc;
    if (sm4sh_is_weapon(e)) {
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        return d ? d->msc : NULL;
    }
    return NULL;
}

Sm4shMscState *sm4sh_msc_state_of(Entity *e)
{
    if (e->kind == SM_KIND_FIGHTER) return &sm4sh_ext(e)->msc;
    if (sm4sh_is_weapon(e)) return &sm4sh_wext(e)->msc;
    return NULL;
}

// Which special a status belongs to: SpecialN..SpecialLw are statuses first..first+3; later ones (a
// special's follow-ups: SpecialLwLoop ...) belong to the special they were reached from.
static s32 special_of(const Sm4shChar *ch, const Sm4shExt *x, s32 status)
{
    if (status >= ch->msc_first && status < ch->msc_first + 4) return status - ch->msc_first;
    if (status >= ch->msc_first + 4) return x->mw.special < 4 ? (s32)x->mw.special : -1;
    return -1;
}

bool sm4sh_msc_status(const World *w, const Entity *e, s32 status)
{
    if (e->kind != SM_KIND_FIGHTER) return false;
    const Sm4shChar *ch = sm4sh_char(w, e);
    if (ch->msc && common_on(status))   // (the diagnostic: a common status whose table has its lines)
        return (u32)status < ch->msc->nstatus && (sm4sh_msc_line_of(w, e, ch->msc, status, S4MSC_MAIN) || sm4sh_msc_line_of(w, e, ch->msc, status, S4MSC_EXEC));
    if (sm4sh_msc_own(w, e, status)) return true;
    if (!ch->msc || status < ch->msc_first || (u32)status >= ch->msc->nstatus) return false;
    s32 k = special_of(ch, sm4sh_cext(e), status);
    // Mega Man's Leaf Shield throw (0x157) reached from no special (an aerial with the shield out goes to it from AttackAir's own pre) runs on
    // his MSC when his Down special does; before, it ran nothing and he stood in it for good (fuzz, sm4sh frozen rockman 343). (Kept to his:
    // the same rule for every all-MSC fighter took Donkey Kong's cargo statuses off their hand port, tests/sm4sh/fuzz/donkey_cargo_pass.txt)
    if (k < 0 && status == 0x157 && (ch->msc_specials >> 3 & 1) && !strcmp(ch->base.name, "rockman"))
        return sm4sh_msc_line_of(w, e, ch->msc, status, S4MSC_MAIN) != 0;
    return k >= 0 && (ch->msc_specials >> k & 1);
}

bool sm4sh_msc_own(const World *w, const Entity *e, s32 status)
{
    if (e->kind != SM_KIND_FIGHTER) return false;
    const Sm4shChar *ch = sm4sh_char(w, e);
    if (!ch->msc || (u32)status >= ch->msc->nstatus) return false;
    // the item module's common statuses run from every fighter's file (sm4sh_item.c: ItemLightPickup 0x8A .. the heavy carry 0x8E .. 0x91, the swings,
    // a gun's fire 0x98 .. 0xA2)
    if (status >= S4ST_ITEM_LIGHT_PICKUP && status <= S4ST_ITEM_SHOOT_LAST)
        return sm4sh_msc_line_of(w, e, ch->msc, status, S4MSC_MAIN) != 0;
    // Peach's own FallSpecial (her file's lines of status 0x10: its main reopens the Parasol, 0x15A, with the stick up while the Parasol's
    // countdown, status int 6, lasts; claim sm4sh.peach.fall-special)
    if (status == S4ST_FALL_SPECIAL && !strcmp(ch->base.name, "peach")) return true;
    // Donkey Kong's heavy item carry on his shoulders (0x157 .. 0x15F: his ItemHeavyPickup main, script_2305, goes to 0x157 on the ground and
    // 0x15D in the air; script_2321 lists them as the carry's). Reached from no special they ran nothing and he stood in 0x157 on HeavyGet's
    // frame for good (fuzz, sm4sh pickup softlock donkey 343)
    if (status >= 0x157 && status <= 0x15F && !strcmp(ch->base.name, "donkey"))
        return sm4sh_msc_line_of(w, e, ch->msc, status, S4MSC_MAIN) != 0;
    // Mega Man's own up tilt (his file's lines of common status 0x29: its pre sets kinetic 0x11 and the air, so Mega Upper rises on its
    // motion's lift and lands; sp_rockman_utilt 381 .. 429, y 21.69 at 405, Landing at 429). On the common hand port he stayed on the floor:
    // the 2026-12-30 playtest's "his up tilt sends him in the air in the base game". Claim sm4sh.rockman.utilt-air
    if (status == S4ST_ATTACK_HI3 && !strcmp(ch->base.name, "rockman"))
        return sm4sh_msc_line_of(w, e, ch->msc, status, S4MSC_MAIN) != 0;
    if (ch->msc_own_hi <= 0) return false;
    return (status >= ch->msc_own_lo && status <= ch->msc_own_hi) || status == ch->msc_own_air;
}

s32 sm4sh_msc_own_status(const World *w, const Entity *e, s32 status)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    if (!ch->msc || ch->msc_own_hi <= 0 || strcmp(ch->base.name, "rockman")) return status;   // (Robin's own 0x8C is entered from Wait's pre: sm4sh_msc_s4x_redirect)
    // ref: rockman.mscsb, his pres of the attacks (script_2255, called first by each: the jab 0x25, the dash attack 0x27, the tilts 0x28 / 0x29,
    // the smashes' starts 0x2A, 0x2B, 0x2E, 0x31): with the Leaf Shield up (article 3 out, instance flag 0x78 down) they go to its throw 0x157.
    // Ours went to the buster: sp_rockman_lw_attack 460 (A), 640 (the stick forward and A) throw it in the game, the grab (840) grabs; the
    // 2026-12-30 playtest's note 4. Claim sm4sh.rockman.leaf-attack. (0x29 runs on his MSC, which asks it itself; the aerials' AttackAir 0x34 too)
    if ((status == S4ST_ATTACK || (status >= 0x26 && status <= 0x2B) || status == 0x2E || status == 0x31) && status != S4ST_ATTACK_HI3 &&
        sm4sh_rockman_leaf_up((World *)w, e) && !sm4sh_work_flag((World *)w, (Entity *)e, 0x20000078u))
        return 0x157;
    // ref: rockman.mscsb, the pre line of common status 0x25 (script at 0x5533d: sys 0x20 0x2717, then change to 0x159)
    if (status == S4ST_ATTACK) return 0x159;
    if (status == S4ST_ATTACK_S3) return 0x15a;   // (the forward tilt: sp_rockman_ftilt_far 380, then 0x159 two ticks on)
    return status;
}

void sm4sh_msc_fighter_init(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    sm4sh_msc_state_init(&x->msc, sm4sh_char(w, e)->msc);
    memset(&x->mw, 0, sizeof x->mw);
    x->mw.next = -1;
    x->mw.special = 0xFF;
    // Villager's Pocket kind (instance int 0x89) starts at 6, "nothing stored": his SpecialN decision reads it first (sp_murabito_n_miss 380:
    // `16: 6 10000089 -> 6`, the first read; claim sm4sh.murabito.pocket-kind). Kirby's too: his copy of the Pocket reads it the same way
    // (sp_kirby_copy_murabito_b3 530: `16: 6 10000089 -> 6`, SpecialN 0x21B; with 0 his copy went to the Pocket's release, 0x21E)
    if (!strcmp(sm4sh_char(w, e)->base.name, "murabito") || !strcmp(sm4sh_char(w, e)->base.name, "kirby")) {
        x->mw.iint_id[0] = 0x10000089u;
        x->mw.iint[0] = 6;
    }
    // King Dedede's instance int 0x85 starts at -1: his ItemLightPickup pre (script_2456) goes to 0x16A, the pickup that throws it on as
    // the side special, when it reads above -1, and his item check (script_2275) asks it != -1. Every read in the recordings is -1
    // (`16: 6 10000085 -> ffffffff`, 6055 reads over fly_dedede and sp_dedede_*); read as 0, an A press beside a match item stood him in
    // 0x16A for good (fuzz, sm4sh pickup softlock / frozen dedede 362; claim sm4sh.dedede.int-85)
    if (!strcmp(sm4sh_char(w, e)->base.name, "dedede")) {
        x->mw.iint_id[0] = 0x10000085u;
        x->mw.iint[0] = -1;
    }
    sm4sh_msc_s4x_init(w, e);   // (Robin's tomes' uses: sm4sh_msc_sys_s4x.c)
    sm4sh_counter_init(w, e);   // (Shulk's Vision window: sm4sh_msc_sys_s4l.c)
    // (the transition terms the game reads as enabled with no script having enabled them: sm4sh_msc_sys_s47.c)
    u32 ms = sm4sh_char(w, e)->msc_specials;
    if (((ms & 0xF) & ~(ms >> SM4SH_MSC_APPROX)) || sm4sh_msc_s4p_fighter(w, e)) sm4sh_msc_terms_default(x->mw.terms, &x->mw.tgroup);   // (the approximate fighters' terms start off, as before)
}

void sm4sh_msc_status_end(World *w, Entity *e, s32 next)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (!sm4sh_char(w, e)->msc) return;
    x->mw.next = next;
    x->mw.changing = 1;
    x->mw.script_change = x->mw.by_script;   // (a change the status's own script asked for is not the common group's: sys 0xE selector 0xC says 0)
    x->mw.by_script = 0;
    sm4sh_msc_slot(w, e, S4MSC_SLOT_END);
}

// Bayonetta's file resets her air specials' use (script_2359: Witch Twist's flag 0x2000007B and count 0x10000087, Afterburner Kick's 0x2000007A /
// 0x10000083 / 0x10000084, the landing lag float 0x33) in its own lines of common statuses the sim runs in C: the landings' init (script_2313, when
// float 0x33 is above 0), the ledge's, the captures' and the damage statuses' mains (0x3F, 0x4B, 0x4D, 0x64, 0x65, 0x74, 0xA2, 0xC8, 0xCA, 0xCD).
// Claim sm4sh.special.own-check.
static void bayonetta_air_reset(World *w, Entity *e, s32 status)
{
    static const s16 kReset[] = { 0x3F, 0x4B, 0x4D, 0x64, 0x65, 0x74, 0xA2, 0xC8, 0xCA, 0xCD };
    Sm4shExt *x = sm4sh_ext(e);
    s32 lag = -1;   // (instance float 0x33's slot: get_float / set_float read instance floats only in an MSC status)
    for (u32 i = 0; i < 8; i++)
        if (x->mw.ifloat_id[i] == 0x33u + 1u) lag = (s32)i;
    bool reset = status >= 0x16 && status <= 0x1A && lag >= 0 && x->mw.ifloat[lag] > 0.0F;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kReset) && !reset; i++) reset = status == kReset[i];
    if (status == S4ST_JUMP_AERIAL) {   // (the double jump gives Witch Twist back, the count staying: no MSC call does it; PT-S4-MISC bayo_wt3, the flag read
        sm4sh_work_flag_set(w, e, 0x2000007Bu, false);   // 1 at 407, 0 at 452 after the jump at 446, 1 again at 500 after the twist of 459)
        return;
    }
    if (!reset) return;
    sm4sh_work_int_set(w, e, 0x10000083u, 0);
    sm4sh_work_int_set(w, e, 0x10000084u, 0);
    sm4sh_work_int_set(w, e, 0x10000087u, 0);
    sm4sh_work_flag_set(w, e, 0x2000007Au, false);
    sm4sh_work_flag_set(w, e, 0x2000007Bu, false);
    sm4sh_work_flag_set(w, e, 0x2000007Cu, false);
    if (lag >= 0) x->mw.ifloat[lag] = 0.0F;
}

// Bayonetta's file has a line of its own in JumpAerial's end (status 0xC, script_2304): Witch Twist (0x154) begun within her up special row's column
// 12 frames of the air jump gives the jump back, the jump count set to the one the jump began with (status int 0x11000004). sp_bayonetta_hi_s_air 430:
// jumps_used 2 -> 1 as the twist starts 4 frames after the air jump (the systrace's set_int(1, 0x10000001) from script_2304); claim
// sm4sh.bayonetta.twist-jump-back. The sim runs JumpAerial in C, where the count before the jump is one less than the jump's own.
void sm4sh_msc_bayonetta_jump_end(World *w, Entity *e, s32 old, s32 status)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    Sm4shExt *x = sm4sh_ext(e);
    if (old != S4ST_JUMP_AERIAL || !ch->msc || status != ch->msc_first + 2 || ch->msc_param_group < 0 || strcmp(ch->base.name, "bayonetta")) return;
    const u32 g = (u32)ch->msc_param_group + 2u;
    if (g >= ch->nvl || ch->vl[g].per <= 12) return;
    if ((f32)x->status_frame <= sm4sh_vl(w, e, ch, g, 12) && x->jump_count > 0) x->jump_count--;
}

// --- A special's use per air time (claim sm4sh.special.air-use) ---
// The common air group (script_52) calls the fighter's own air check G35 (script_61) before it takes a special; the check makes the
// special's transition term unable (WorkModule 0x17: 0x1E000062 + k for N, S, Hi, Lw) while one of the fighter's instance flags is up. The
// special's status raises the flag; nothing in the fighter's MSC lowers it: the game's code does when the fighter touches the ground (or a
// ledge), not at the double jump. Sheik's Bouncing Fish (flag 0x2000007D, raised by 0x155's init; air_sheik_lw_again: B down in the Fall after
// it does nothing, air_sheik_lw_reset: the landing of 0x161 gives it back), Zero Suit Samus's Flip Jump (0x20000078 by 0x155: air_szerosuit_lw_again,
// _reset: refused after the double jump, back after the landing), Diddy Kong's Monkey Flip (0x20000079 by 0x15B, 0x2000007A by 0x15C / 0x160:
// air_diddy_s_again, _reset). Only these: the other fighters' air checks read flags their own lines of common statuses lower (Fox, Falco,
// Mr. Game & Watch, Greninja, Corrin, Kirby, Pac-Man, Palutena, Wii Fit Trainer), which the sim runs in C, or flags no recording shows
// (Bowser Jr.'s 0x20000079); Sonic's and Bayonetta's are their own (sm4sh_msc_sys_s4s.c, bayonetta_air_reset). research/sm4sh/natives_runtime.md
// "R7-S4-LANDSPEC" lists them all.
typedef struct AirUse { const char *name; u32 flag[2]; } AirUse;
static const AirUse kAirUse[] = {
    { "sheik", { 0x2000007Du, 0 } },
    { "szerosuit", { 0x20000078u, 0 } },
    { "diddy", { 0x20000079u, 0x2000007Au } },
};

static const AirUse *air_use(const World *w, const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return NULL;
    const Sm4shChar *ch = sm4sh_char((World *)w, e);
    if (!ch->msc) return NULL;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kAirUse); i++)
        if (!strcmp(ch->base.name, kAirUse[i].name)) return &kAirUse[i];
    return NULL;
}

bool sm4sh_msc_air_use_off(World *w, Entity *e, s32 k)
{
    if (k < 0 || k > 3 || e->situation != SM_AIR || !air_use(w, e)) return false;
    Sm4shExt *x = sm4sh_ext(e);
    const u32 fn = x->msc.glob[35];
    if (!fn) return false;
    // the check on this tick's state: the terms enabled, the status and situation globals as the game's callbacks keep them
    u32 terms[SM_ARRAY_COUNT(x->mw.terms)];
    memcpy(terms, x->mw.terms, sizeof terms);
    const u32 g4 = x->msc.glob[4], g18 = x->msc.glob[18];
    for (u32 i = 0; i < 4; i++) term_set(x, 0x1E000062u + i, true);
    x->msc.glob[4] = (u32)x->status;
    x->msc.glob[18] = 2;
    sm4sh_msc_run(w, e, S4MSC_SLOT_MAIN, fn, NULL, 0);
    const bool off = !term(x, 0x1E000062u + (u32)k);
    memcpy(x->mw.terms, terms, sizeof terms);
    x->msc.glob[4] = g4;
    x->msc.glob[18] = g18;
    return off;
}

void sm4sh_msc_air_use_reset(World *w, Entity *e)
{
    const AirUse *u = air_use(w, e);
    if (!u) return;
    for (u32 i = 0; i < 2; i++)
        if (u->flag[i]) sm4sh_work_flag_set(w, e, u->flag[i], false);
}

void sm4sh_msc_status_shift(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const Sm4shChar *ch = sm4sh_char(w, e);
    if (!ch->msc) return;
    if (x->status < ch->msc_first && !sm4sh_msc_status(w, e, x->status) && !strcmp(ch->base.name, "bayonetta")) bayonetta_air_reset(w, e, x->status);
    if (x->status < ch->msc_first && !sm4sh_msc_status(w, e, x->status)) sm4sh_msc_s4s_status_shift(w, e, x->status);   // (Sonic's springs back)
    sm4sh_msc_s4m_float_reset(w, e);   // (Peach's float back on the ground)
    s32 k = special_of(ch, x, x->status);
    if (x->status >= ch->msc_first && x->status < ch->msc_first + 4) {
        x->mw.special = (u8)k;
        // a Mii's variant of the slot: its parameter row (the special's vl group, row = variant; the Brawler's Burning Dropkick reads its speed from
        // the side group's row 1, the first row's 0 kept it still: frontend_mii special-s2; claim sm4sh.mii.variant-tables)
        const s32 cls = sm_mii_class(ch->base.name);
        s32 v = cls >= 0 ? sm_loadout_variant(sm_entity_loadout(w, e), k) : 0;
        x->mw.variant = (u8)(cls >= 0 && sm_mii_variant_ok(SM_GAME_SM4SH, cls, k, v) ? v : 0);
        // Cloud's Limit forms read their special's row 1 (vl groups 12 .. 15): the Limit Climhazzard's init reads 0x7000001 1.6 (the rise's
        // scale), 0x7000002 1.85, 0x7000007 12, 0x7000008 0.8 where the plain one reads 1, 1.1, 3, 0.6 (meter_cloud_limit_hi 540's systrace).
        // Before, every Limit special read row 0, so the Limit Climhazzard rose no higher than the plain one (y 48 at its top, the game's 77;
        // the 2026-12-30 playtest's 151457_cloud note 2). Claim sm4sh.cloud.limit-row
        if (!strcmp(ch->base.name, "cloud") && sm4sh_work_flag(w, e, 0x20000078u)) x->mw.variant = 1;
    } else if (k < 0 && !(x->status == S4ST_FALL_SPECIAL && sm4sh_msc_own(w, e, x->status))) x->mw.special = 0xFF;   // (Peach's own FallSpecial keeps
                                                                                                                        // the up special's: it reopens the Parasol, 0x15A)
    x->mw.kstop = 0;
    x->mw.start_turn = 0;
    // The game's control callback (script_74) latches the command words into the globals every frame, in the common statuses too; the sim runs
    // those in C, so a special entered from one found the words its last MSC status left (the air B-reverse never fired): latch this frame's here.
    // The B-turnaround of the neutral special's pre reads G31's 0x20000 (script_71: the stick pushed behind within its life; mech_brev_mario_turn
    // 312; claim sm4sh.special.b-reverse).
    if (sm4sh_msc_status(w, e, x->status) && !sm4sh_msc_status(w, e, x->prev_status)) {
        x->msc.glob[24] = sm4sh_cmd_cat(x, 0);
        x->msc.glob[31] = sm4sh_cmd_cat(x, 1);
        x->msc.glob[29] = sm4sh_cmd_cat(x, 2);
        x->msc.glob[45] = sm4sh_cmd_cat(x, 3);
        x->msc.glob[38] = trig_word(x);
        // (and the situation, which script_71 reads too: G18 == 2 in the air; the fighters below set G19 as well)
        x->msc.glob[18] = e->situation == SM_GROUND ? 0 : e->situation == SM_LEDGE ? 1 : 2;
    }
    if (!sm4sh_msc_status(w, e, x->status) || (x->status >= ch->msc_first && x->status < ch->msc_first + 4))
        x->mw.kclear = 0;   // (a special's entry makes its energies able again; its follow-up statuses keep them off)
    // The game's system callback runs every tick, in the common statuses too, so a special's first tick finds the situation the
    // last tick left in the globals (G18; G19 takes it): the sim runs the common statuses in C and left G18 as the last special
    // had it (ground), so an air special read a ground to air change on its first tick (Little Mac's air Straight Lunge zeroed its
    // gravity speed, sp_littlemac_n_air_miss; claim sm4sh.s4m.situation-global). Only Little Mac, Jigglypuff and Peach: the other
    // approximate specials' traces are not checked on it.
    // (and Pac-Man: sp_pacman_hi_air 392; the veterans of PB-S4-SPECIALS2: Bowser's air Whirling Fortress picks its air status by it, sp_koopa_hi_air 392)
    if ((sm4sh_msc_s4m_fighter(w, e) || sm4sh_msc_s4q_fighter(w, e) || sm4sh_msc_s4x_vet(w, e)) && !sm4sh_msc_status(w, e, x->prev_status))
        x->msc.glob[18] = x->msc.glob[19] = x->mw.sit0 = e->situation == SM_GROUND ? 0 : e->situation == SM_LEDGE ? 1 : 2;
    else if (sm4sh_msc_mii_fighter(w, e) && !sm4sh_msc_status(w, e, x->prev_status))   // (the Miis: the start's situation alone, the
        x->mw.sit0 = e->situation == SM_GROUND ? 0 : e->situation == SM_LEDGE ? 1 : 2;   // globals left; the Gunner's Cannon Jump Kick)
    x->mw.stop_accel = 0.0F;
    // (and his forward smash's start, a common status: the arm stands from 380 in gfx_s4fx_rockman_fsmash, the Charge Shot after it item 2; not his back,
    // forward or down air, R10-S4-FIGHTLEFT)
    if (x->status == S4ST_ATTACK_S4_START && x->prev_status != S4ST_ATTACK_S4_START && !strcmp(ch->base.name, "rockman"))
        sm4sh_weapon_generate(w, e, S4_ROCKMAN_ARM_ARTICLE);
    if (sm4sh_msc_own(w, e, x->status)) {
        // (the buster arm article stands from a normal's start: sp_rockman_jab_far 380; of the aerials only the neutral and up air's, which shoot:
        // none in gfx_s4fx_rockman_bair, the game's items there, R10-S4-FIGHTLEFT)
        // (the aerial its init will pick: the stick's, sm4sh_air_kind; this runs before it)
        const s32 ak = x->status == S4ST_ATTACK_AIR ? sm4sh_air_kind(w, e) : 0;
        const bool armless = ak == 1 || ak == 2 || ak == 4;
        if (!sm4sh_msc_own(w, e, x->prev_status) && !armless) sm4sh_weapon_generate(w, e, S4_ROCKMAN_ARM_ARTICLE);
        sm4sh_msc_terms_default(x->mw.terms, &x->mw.tgroup);
        // (his up tilt's landing terms 0x1B / 0x1C read as on: its main's landing check lands him into Landing 0x16 on the tick he meets the
        // floor, sp_rockman_utilt 429; claim sm4sh.rockman.utilt-air)
        if (x->status == S4ST_ATTACK_HI3) term_set(x, 0x1E00001Bu, true), term_set(x, 0x1E00001Cu, true);
    }   // (a normal's status starts with the common transitions enabled: sp_rockman_jab_far 415)
    robot_lw_pre(w, e);
    sm4sh_msc_slot(w, e, S4MSC_SLOT_SHIFT);
    // the shift ran the pre of a status the pre asked for (0x18 0x2711) in place: that status is the status now, its previous one the
    // status before the asking one, whose main and end never ran (sp_dedede_gordo_twice 470: 0x153 -> 0x169, previous 0; claim sm4sh.msc.pre-change)
    if (x->next_status >= 0 && (s32)x->msc.glob[4] == x->next_status && x->next_status != x->status) {
        x->status = x->next_status;
        e->sm.id = x->status;
        x->next_status = -1;
    }
    yoshi_hi_enter(w, e);
    robot_lw_enter(w, e);
    diddy_lw_pre(w, e);   // (after the status's pre, which clears its flags)
    sm4sh_msc_s4x_enter(w, e);   // (Palutena's Warp: sm4sh_msc_sys_s4x.c)
    x->mw.next = -1;
    if (!sm4sh_msc_status(w, e, x->status)) x->mw.changing = 0;
}

// The status-start turn (the B-reverse; claim sm4sh.special.b-reverse): a status whose data carries attribute 0x10000 turns round at its frame 3,
// after that frame's move, when the stick was pushed behind (past 0.25, the command words' S_BACK edge level) in its frames 0 .. 3 (mech_brev_mario_f3: behind at frame 3 itself); the control
// and stop energies' horizontal speed turns with it (mech_brev_mario 313 -> 315: the control energy -0.24 -> +0.24; mech_brev_fox the same).
// As Ultimate's (ult_kinetic.c ult_start_turn_tick).
void sm4sh_start_turn_tick(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    (void)w;
    if (!(x->mw.start_turn & 1)) return;
    if (x->status_frame <= 3 && x->pad.stick[0] * (f32)e->posture.facing <= -0.25F) x->mw.start_turn |= 2;
    if (x->status_frame < 3) return;
    if (x->status_frame == 3 && (x->mw.start_turn & 2)) {
        e->posture.facing = -e->posture.facing;
        x->en[S4_KE_CONTROL].speed[0] = -x->en[S4_KE_CONTROL].speed[0];
        x->en[S4_KE_STOP].speed[0] = -x->en[S4_KE_STOP].speed[0];
    }
    x->mw.start_turn = 0;
}

void sm4sh_msc_exec(World *w, Entity *e)
{
    sm4sh_msc_s4s_exec(w, e);
    sm4sh_msc_s4r_exec(w, e);
    sm4sh_msc_s4x_exec(w, e);
    sm4sh_inhale_exec(w, e);
    sm4sh_msc_slot(w, e, S4MSC_SLOT_SYSTEM);
    // (Mega Man's own up tilt keeps the motion's vl intangibility window, [start - 1, end - 1) in motion frames, as the common statuses read it
    // (sm4sh_attack.c dodge_xlu): the whole body intangible at sp_rockman_utilt 384 .. 386; claim sm4sh.rockman.utilt-air)
    Sm4shExt *x = sm4sh_ext(e);
    if (x->status == S4ST_ATTACK_HI3 && !strcmp(sm4sh_char(w, e)->base.name, "rockman")) {
        const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
        const u8 xa = m ? m->xlu_start : 0, xb = m ? m->xlu_end : 0;
        const f32 f = x->frame + x->rate;
        const bool xlu = xa > 0 && f >= (f32)xa - 1.0F && f < (f32)xb - 1.0F;
        e->hit.body.state = (u8)(SM_HURT_NORMAL + (xlu ? 2 : 0));
    }
}

void sm4sh_msc_main(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    sm4sh_msc_slot(w, e, S4MSC_SLOT_CONTROL);
    sm4sh_msc_slot(w, e, S4MSC_SLOT_MAIN);
    sm4sh_msc_s4x_main(w, e);   // (Robin's: sm4sh_msc_sys_s4x.c)
    // the status table's line 8 (claim sm4sh.s47.slot-post); a change requested in the main ran its shift already in the game, which cleared it.
    // An approximate special's too: only three statuses of the roster have a line 8 that does anything, Fox's, Falco's and Greninja's 0x154;
    // Falco's Fire Bird stores its aim there (the stick into floats 0x3F / 0x40 for the rush's init), and without it he flew straight up
    // whatever the stick (the 2026-12-28 playtest; claim sm4sh.falco.hi-aim)
    if (x->next_status < 0) sm4sh_msc_slot(w, e, S4MSC_SLOT_POST);
    x->mw.changing = 0;
    if (sm4sh_counter_status(w, e) >= 0)
        e->hit.shield.active = (u8)sm4sh_counter_ready(w, e);   // (the counter's window is the probe's shield up: sm4sh_msc_sys_s4l.c)
    sm4sh_counter_tick(w, e);   // (Shulk's Vision slow: sm4sh_msc_sys_s4l.c)
    if (sm4sh_msc_approx(w, e)) {
        // the motion's intangibility window [start - 1, end - 1) in motion frames (vl bytes 3 and 4, claim
        // sm4sh.fmt.vl-motion), as the dodges': Marth's SpecialLw 5 / 7 is intangible on frames 4 and 5, SpecialHi 4 / 6
        // on 3 and 4 (the probe's hit module status 2) -- claim sm4sh.msc.special-xlu
        const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
        u8 xa = m ? m->xlu_start : 0, xb = m ? m->xlu_end : 0;
        f32 f = x->frame;   // (the frame the trace shows this tick: the Cemu traces' body state, Marth's SpecialHi 4 / 6 on 3 and 4)
        // (a window from 0 is its first xb ticks: Greninja's SpecialAirSAttackF / B, 0 / 2 at rate 0.91, frames 0 and 0.91, gk_s_air_tap 417 / 418;
        // Sonic's SpecialSDashHop, 0 / 6, frames 0 .. 5, sp_sonic_s_tap 396 .. 401; R10-S4-FIGHTLEFT)
        if (xa > 0 || xb > 0) {
            bool xlu = xa > 0 ? f >= (f32)xa - 1.0F && f < (f32)xb - 1.0F : f < ((f32)xb - 0.5F) * x->rate;
            if (xlu) e->hit.body.state = (u8)(SM_HURT_NORMAL + 2);
            else if (e->hit.body.state == SM_HURT_NORMAL + 2) e->hit.body.state = SM_HURT_NORMAL;
        }
        if (sm4sh_s4p_intangible(w, e) || sm4sh_msc_s4x_intangible(w, e) || sm4sh_msc_s4z_hi_status(w, e) == 7) e->hit.body.state = (u8)(SM_HURT_NORMAL + 2);   // (Mewtwo's Teleport move: sm4sh_msc_sys_s4p.c; Palutena's Warp: _s4x.c; Zelda's Farore's Wind vanish: _s4z.c)
        if (sm4sh_msc_s4v_xlu_off(w, e) && e->hit.body.state == SM_HURT_NORMAL + 2) e->hit.body.state = SM_HURT_NORMAL;   // (Villager's Pocket: its catch ends it)
    }
}

// The watchdog: an approximate special whose motion is over (or that has run 300 frames) with nothing changing
// its status for 6 frames leaves to Wait on the ground, else Fall (FallSpecial after an up special). Unbound
// natives can leave a status waiting for a condition that never comes; this bounds it.
void sm4sh_msc_approx_watchdog(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (!sm4sh_msc_approx(w, e) || x->next_status >= 0) {
        x->mw.stuck = 0;
        return;
    }
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
    // (a hold the game keeps past 300 frames ends by its own rule, not the cap: Cloud's Limit Charge to the full gauge, 400 frames from
    // empty; Charizard's Flamethrower while B is held)
    const bool long_run = x->status_frame > 300 && !sm4sh_meters_charging(w, e) && !sm4sh_msc_s4x_long_hold(w, e);
    // (a motion without an animation has no end: 60 frames)
    bool over = x->motion_ended || !m || (!m->loops && m->end > 0.0F && x->frame >= m->end) ||
                (!m->clip && m->end <= 0.0F && x->frame >= 60.0F) || long_run;
    if (sm4sh_msc_s4p_fighter(w, e) || sm4sh_msc_s4x_bound(w, e)) over = long_run;
    if (sm4sh_msc_s4x_own_end(w, e)) over = false;   // (Mr. Game & Watch's Parachute and bucket: sm4sh_msc_sys_s4x.c)   // (Lucario, Mewtwo, Meta Knight, and the bound ones of sm4sh_msc_sys_s4x.c: their natives are bound, the statuses end by their own counters: sp_lucario_lw_jab_mid's Split waits 26 ticks)
    // (Sheik's Vanish travel, 0x15D: its motion is over before it starts, its counter (vl int 0x17000003, 20) ends it: sp_sheik_hi_vanish 435 .. 453)
    if (x->status == sm4sh_char(w, e)->msc_first + 0xB && !strcmp(sm4sh_char(w, e)->base.name, "sheik")) over = long_run;
    // (Greninja's Shadow Sneak, 0x153: the shadow's run holds the motion's last frame, its counter (int 0x11000002 up to vl int 0x16000007, 10, after
    // the hold) moves it on to the strike, 0x15B: sp_gekkouga_s_tap 385 .. 405)
    if (x->status == sm4sh_char(w, e)->msc_first + 1 && !strcmp(sm4sh_char(w, e)->base.name, "gekkouga")) over = long_run;
    if (sm4sh_msc_s4y_roll_status(w, e) >= 0 || sm4sh_msc_s4y_bomb_drop_status(w, e) || sm4sh_msc_s4z_hi_status(w, e) >= 0) over = long_run;   // (Yoshi's Egg Roll: its statuses end by their own counters and the floor, sm4sh_msc_sys_s4y.c)
    if (sm4sh_inhale_timed(w, e)) over = false;   // (the inhale's hold: its own timer ends it, sm4sh_inhale.c)
    // (a counter's hit status waits on its own count: Greninja's Substitute, 0x160, holds its 9-frame motion's end until status frame vl
    // column 4 (35) and goes to the attack 0x161, gekkouga.mscsb script_2347; sp_gekkouga_lw_jab 400 .. 435)
    if ((s32)x->status == sm4sh_counter_status(w, e)) over = long_run;
    x->mw.stuck = over ? (u16)(x->mw.stuck + 1) : 0;
    if (x->mw.stuck < 6) return;
    x->mw.stuck = 0;
    x->mw.wd_count++;
    if (x->status_frame > 300) x->mw.wd_long++;
    if (e->situation == SM_GROUND) x->next_status = S4ST_WAIT;
    else x->next_status = x->mw.special == 2 ? S4ST_FALL_SPECIAL : S4ST_FALL;
}

// An instance float an approximate special's script stored (any status later reads it; 0 if none).
f32 sm4sh_msc_ifloat(const Entity *e, u32 id)
{
    const Sm4shExt *x = sm4sh_cext(e);
    for (u32 i = 0; i < 8; i++)
        if (x->mw.ifloat_id[i] == id + 1) return x->mw.ifloat[i];
    return 0.0F;
}

// --- the work variables for the ACMD conditions and variable commands (sm4sh_acmd_cond.c) ---------------------
bool sm4sh_work_flag(World *w, Entity *e, u32 id) { return get_flag(w, e, id); }
void sm4sh_work_flag_set(World *w, Entity *e, u32 id, bool v) { set_flag(w, e, id, v); }
s32 sm4sh_work_int(World *w, Entity *e, u32 id) { return get_int(w, e, id); }
void sm4sh_work_int_set(World *w, Entity *e, u32 id, s32 v) { set_int(w, e, id, v); }
void sm4sh_work_ifloat_set(World *w, Entity *e, u32 id, f32 v)
{
    Sm4shExt *x = sm4sh_ext(e);
    if ((id >> 24) != 0x00) return;
    for (u32 pass = 0; pass < 2; pass++)
        for (u32 i = 0; i < 8; i++)
            if (x->mw.ifloat_id[i] == id + 1 || (pass && x->mw.ifloat_id[i] == 0)) {
                x->mw.ifloat_id[i] = id + 1;
                x->mw.ifloat[i] = v;
                return;
            }
}
f32 sm4sh_work_float(World *w, Entity *e, u32 id) { return get_float(w, e, id); }
void sm4sh_work_float_set(World *w, Entity *e, u32 id, f32 v) { set_float(w, e, id, v); }
