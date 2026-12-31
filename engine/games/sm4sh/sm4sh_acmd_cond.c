// sm4sh_acmd_cond.c — Smash 4 ACMD conditions and variable writes (claims sm4sh.acmd.cond-*).
//
// The translator (sm4sh_script.h) leaves a test command (IS_FLAG, the compares, IS_EXIST_ARTICLE ...) and the
// True / False(off) that reads it as two SOP_GAME ops. A test is evaluated here from the sim state and its
// result kept in the thread's first script local (bit 0); the next True / False / Is_Bool / Is_Not_Bool runs
// its block when the result agrees and otherwise goes to its false target. Fighters read the MSC work
// variables (sm4sh_msc_sys.c), weapons their own (sm4sh_weapon.h); the ACMD variable commands write the same
// stores, so a flag one script raises is the flag another one tests. A test whose meaning isn't known stays
// false (as every condition was before), once-warned.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_game.h"
#include "sm4sh_item.h"
#include "sm4sh_script.h"
#include "sm4sh_weapon.h"

enum {
    OP_IS_FLAG = 0xA21BC6EAu, OP_IS_EXIST_ARTICLE = 0x979D8828u, OP_IS_GENERATABLE_ARTICLE = 0x9A5C9C1Du,
    OP_INT_VAR_COMPARE = 0x477705C2u, OP_FLOAT_VAR_COMPARE = 0x2DA7E2B6u,
    OP_TRUE = 0xA5BD4F32u, OP_FALSE = 0x870CF021u, OP_IS_BOOL = 0x47810508u, OP_IS_NOT_BOOL = 0xC31DF569u,
    OP_ON_FLAG = 0x661B30DAu, OP_OFF_FLAG = 0x17232732u, OP_SET_INT = 0xF38E805Du, OP_ADD_INT = 0xA873499Du,
    OP_INC_INT = 0x8827F88Cu, OP_SET_FLOAT = 0x1E3AB92Au, OP_FLOAT_COMPARE = 0x34BCD3F7u, OP_INT_COMPARE = 0x5E6C3483u,
};

// args are SOP_GAME's after its class: [0] the opcode, [1] the branch target, then the parameters
static u32 param(const u32 *a, u32 n, u32 i) { return 2 + i < n ? a[2 + i] : 0; }

static f32 as_f32(u32 bits)
{
    f32 v;
    memcpy(&v, &bits, sizeof v);
    return v;
}

// The compare method of Int_Var_Compare / Float_Var_Compare (claim sm4sh.acmd.cond-compare).
static bool compare_f(f32 l, u32 method, f32 r)
{
    switch (method) {
    case 0: return l == r;
    case 1: return l != r;
    case 2: return l < r;
    case 3: return l <= r;
    case 4: return l > r;
    default: return l >= r;
    }
}

static bool compare_i(s32 l, u32 method, s32 r)
{
    switch (method) {
    case 0: return l == r;
    case 1: return l != r;
    case 2: return l < r;
    case 3: return l <= r;
    case 4: return l > r;
    default: return l >= r;
    }
}

// --- a weapon's own variables ---------------------------------------------------------------------

static bool weapon_flag(const Entity *e, u32 id)
{
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    u32 k = id & 0xFFFFFF;
    if (k >= 32) return false;
    if ((id >> 24) == 0x20) return (x->iflag >> k) & 1;
    if ((id >> 24) == 0x21) return (x->sflag >> k) & 1;
    return false;
}

static void weapon_flag_set(Entity *e, u32 id, bool v)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    u32 k = id & 0xFFFFFF;
    if (k >= 32) return;
    u32 *f = (id >> 24) == 0x20 ? &x->iflag : (id >> 24) == 0x21 ? &x->sflag : NULL;
    if (!f) return;
    if (v) *f |= 1u << k;
    else *f &= ~(1u << k);
}

static s32 *weapon_int(Entity *e, u32 id)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    u32 k = id & 0xFFFFFF;
    if ((id >> 24) == 0x10 && k < 8) return &x->iint[k];
    if ((id >> 24) == 0x11 && k < 4) return &x->sint[k];
    return NULL;
}

static f32 *weapon_float(Entity *e, u32 id)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    u32 k = id & 0xFFFFFF;
    return (id >> 24) == 0x01 && k < 4 ? &x->sfloat[k] : NULL;
}

// --- articles ---------------------------------------------------------------------------------------

// A live weapon of this fighter's article index (simulated ones), or a counted one that isn't simulated.
static bool article_exists(World *w, Entity *owner, s32 article)
{
    const Sm4shExt *ox = sm4sh_cext(owner);
    if (article >= 0 && article < 32 && ((ox->mw.articles >> article) & 1)) return true;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (!sm4sh_is_weapon(a) || sm4sh_wext(a)->removed || world_entity(w, a->art.spawner) != owner) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, a);
        if (d && (d->article == article)) return true;
    }
    return false;
}

// --- the test commands -----------------------------------------------------------------------------

static bool eval_test(World *w, Entity *e, u32 opcode, const u32 *a, u32 n, bool *known)
{
    bool weapon = sm4sh_is_weapon(e);
    *known = true;
    switch (opcode) {
    case OP_IS_FLAG:
        return weapon ? weapon_flag(e, param(a, n, 0)) : sm4sh_work_flag(w, e, param(a, n, 0));
    case OP_INT_VAR_COMPARE: {
        u32 id = param(a, n, 0);
        s32 v;
        if (weapon) {
            const s32 *p = weapon_int(e, id);
            v = p ? *p : 0;
        } else v = sm4sh_work_int(w, e, id);
        return compare_i(v, param(a, n, 1), (s32)param(a, n, 2));
    }
    case OP_FLOAT_VAR_COMPARE: {
        u32 id = param(a, n, 0);
        f32 v;
        if (weapon) {
            const f32 *p = weapon_float(e, id);
            v = p ? *p : 0.0F;
            // (Mewtwo's Shadow Ball's flight sound script reads its instance float 0xA, the charge: under 0.45 the fire N03, under 0.9 N04, else
            // N05; sp_mewtwo_n_fire_hit 406 0x0BFC0049, _full_hit 566 0x0BFC004B; claim sm4sh.mewtwo.shadowball)
            const Sm4shWeaponDef *wd = sm4sh_weapon_def(w, e);
            if (!p && id == 0xAu && wd && wd->sball) v = sm4sh_wext(e)->ifloat[10];
            // (Greninja's Water Shuriken's sound script asks Float_Var_Compare(5, >, 0.5) before its part-charged shot's N02 (else N03): the
            // game plays N02 at charges 0 and 0.28 (sp_gekkouga_n_tap 400, _mid 411), so the value is not the charge; what it is isn't known,
            // read as 1; claim sm4sh.gekkouga.shuriken)
            const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
            if (id == 5 && d && d->art == S4ART_GSHURIKEN) v = 1.0F;
        } else v = sm4sh_work_float(w, e, id);
        return compare_f(v, param(a, n, 1), as_f32(param(a, n, 2)));
    }
    case OP_FLOAT_COMPARE:
        // Float_Compare(type, method, value): type 0 is the facing, the value on the left ("0 > the facing" is true facing left). Every use in
        // the data is type 0: the game scripts' (Cloud's side specials and Final Smash: the then block's boxes for the left facing; Mr. Game &
        // Watch's FuraSleepLoop, cosmetic), the effect scripts' (claim sm4sh.fx.cond-facing). Another type is not known.
        if (param(a, n, 0) != 0) break;
        return compare_f(as_f32(param(a, n, 2)), param(a, n, 1), e->posture.facing);
    case OP_INT_COMPARE: {
        // Int_Compare(type, method, value): type 2 is the kind of the item in the hand, the value on the right (Link's and Toon Link's SpecialLw
        // sound scripts, frame 21: "== 115" / "== 119", their bombs' kinds, play the pull's sound: claim sm4sh.audio.int-compare-item). Types 0
        // and 1 (Game & Watch's SpecialLw sound "== 341", Toon Link's AttackAirLw game script "!= 71", Meta Knight's DamageFlyTop expression) are
        // not known.
        if (param(a, n, 0) != 2 || weapon) break;
        Entity *it = sm4sh_item_of(w, e);
        s32 kind = -1;
        if (it && sm4sh_item_def(w, it)) kind = sm4sh_item_def(w, it)->kind;
        // (an item of the item module that the fighter's own code runs as a weapon: Link's bomb, Mega Man's Metal Blade, Peach's turnip, in the
        // hand while their status is the item's HAVE)
        for (s32 i = 0; !it && i < w->nentities && kind < 0; i++) {
            const Entity *b = &w->entities[i];
            if (!sm4sh_is_weapon(b) || sm4sh_is_item(b) || sm4sh_cwext(b)->removed || sm4sh_cwext(b)->status != S4IT_ST_HAVE) continue;
            const Sm4shWeaponDef *bd = sm4sh_weapon_def(w, b);
            if (bd && bd->hold_joint >= 0 && article_owner(w, b) == e) kind = bd->kind;
        }
        return compare_i(kind, param(a, n, 1), (s32)param(a, n, 2));
    }
    case OP_IS_EXIST_ARTICLE:
        return !weapon && article_exists(w, e, (s32)param(a, n, 0));
    case OP_IS_GENERATABLE_ARTICLE: {
        // one live copy at a time (every use in the data is "generate it if it isn't out"): loaded, none out
        if (weapon) return false;
        const Sm4shChar *ch = sm4sh_char(w, e);
        s32 art = (s32)param(a, n, 0);
        bool loaded = false;
        for (u32 i = 0; i < ch->nweapons; i++)
            if (ch->weapons[i].article == art) loaded = true;
        return loaded && !article_exists(w, e, art);
    }
    default:
        break;
    }
    *known = false;
    return false;
}

void sm4sh_acmd_test(World *w, Entity *e, ScriptThread *th, const u32 *args, u32 nargs)
{
    u32 opcode = nargs > 0 ? args[0] : 0;
    bool known;
    bool c = eval_test(w, e, opcode, args, nargs, &known);
    if (!known && sim_warn_once(w, S4_WARN_SCRIPT | (opcode & 0xFFFFFF)))
        fprintf(stderr, "sm4sh: script test %s (%08x) not evaluated\n", sm4sh_acmd_name(opcode), opcode);
    th->local[0] = c ? 1u : 0u;
}

u32 sm4sh_acmd_if(const ScriptThread *th, const u32 *args, u32 nargs)
{
    u32 opcode = nargs > 0 ? args[0] : 0, target = nargs > 1 ? args[1] : SM4SH_NO_TARGET;
    bool cond = (th->local[0] & 1) != 0;
    bool pass;
    switch (opcode) {
    case OP_TRUE: pass = cond; break;
    case OP_FALSE: pass = !cond; break;
    case OP_IS_BOOL: pass = cond == (param(args, nargs, 0) != 0); break;
    case OP_IS_NOT_BOOL: pass = cond != (param(args, nargs, 0) != 0); break;
    default: pass = false; break;
    }
    return pass || target == SM4SH_NO_TARGET ? SM_SOP_NEXT : target;
}

// --- the effect scripts' tests (read-only) --------------------------------------------------------

// The effects layer runs a fighter's or weapon's effect script from the top each tick (sm4sh_vfx.c scan_script) and takes its IFs
// here, and the sound scripts their tests (sm4sh_sound.c): the sim's tests on the state as it is (nothing written: the stores are read
// through the same accessors), Float_Compare's facing included. Every Float_Compare in the effect scripts is (0, 4, 0) (96 in the 22
// fighters of the FX sweep): the game runs its else block facing right (Bayonetta's jab arc at rotation 190, not 175; Pit's down smash
// dust at z -2 then 3.5, not 2 and -3.5), and the then block is the else's mirror for the other facing (claim sm4sh.fx.cond-facing).
bool sm4sh_acmd_peek(const World *w, const Entity *e, const u32 *a, u32 n, bool *known)
{
    const u32 opcode = n > 0 ? a[0] : 0;
    // Bayonetta's instance int 0x100000AC is the game's own code's (no MSC script names it) and picks her Blue or Red colours, size
    // and offsets by the costume: not known here, so the IF runs its first block, which is what the FX sweep's costume 0 takes ("> 2"
    // true: the Blue Heel Slide trace at size 1, the jab's Blue arc; as the _WORK ids take costume 0's, claim sm4sh.fx.work-ids). The
    // other such ints the effect scripts test (Palutena's and Mega Man's 0x1000003C, Peach's 0x10000083) are chains of "== k" whose
    // costume-0 block is the "== 0" one, which the sim's 0 already picks.
    if (opcode == OP_INT_VAR_COMPARE && param(a, n, 0) == 0x100000ACu && !sm4sh_is_weapon(e)) {
        const Sm4shChar *ch = sm4sh_char((World *)w, (Entity *)e);
        if (ch && ch->base.name && !strcmp(ch->base.name, "bayonetta")) {
            *known = false;
            return false;
        }
    }
    // Link's and Toon Link's bomb (an item the game's own code runs: no MSC sets its flags) turns its blast 180 degrees about y unless its
    // item flag 1 is up; the game's two recorded blasts (sp_toonlink_r2 553, 915, both bombs facing right) are unturned. The flag is read as
    // the bomb's facing right (claim sm4sh.toonlink.bomb-blast-flag, inferred: no left-facing blast recorded); ours read 0 and turned it.
    if (opcode == OP_IS_FLAG && param(a, n, 0) == 0x20000001u && sm4sh_is_weapon(e)) {
        const Sm4shWeaponDef *d = sm4sh_weapon_def((World *)w, (Entity *)e);
        if (d && d->art == S4ART_LBOMB) {
            *known = true;
            return e->posture.facing >= 0.0F;
        }
    }
    // (eval_test only reads; its accessors take the sim's non-const pointers)
    return eval_test((World *)w, (Entity *)e, opcode, a, n, known);
}

bool sm4sh_acmd_peek_if(bool cond, const u32 *a, u32 n)
{
    switch (n > 0 ? a[0] : 0) {
    case OP_TRUE: return cond;
    case OP_FALSE: return !cond;
    case OP_IS_BOOL: return cond == (param(a, n, 0) != 0);
    case OP_IS_NOT_BOOL: return cond != (param(a, n, 0) != 0);
    default: return true;
    }
}

// --- the variable commands -------------------------------------------------------------------------

bool sm4sh_acmd_variable(World *w, Entity *e, const u32 *a, u32 n)
{
    u32 opcode = n > 0 ? a[0] : 0;
    bool weapon = sm4sh_is_weapon(e);
    switch (opcode) {
    case OP_ON_FLAG: case OP_OFF_FLAG:
        if (weapon) {
            weapon_flag_set(e, param(a, n, 0), opcode == OP_ON_FLAG);
            return true;
        }
        if (opcode == OP_OFF_FLAG && param(a, n, 0) == 0x21000000u) {   // (a down air's stall flag going off in the motion's advance: the fall is held
            Sm4shExt *x = sm4sh_ext(e);                                  // through this tick's kinetic step, sm4sh_kinetic.c gravity_update; bit 6 of
            if (x->mom_defer && x->status == S4ST_ATTACK_AIR && sm4sh_sflag(x, 0)) x->mom_pending |= 64;   // mom_pending, cleared after the step)
        }
        sm4sh_work_flag_set(w, e, param(a, n, 0), opcode == OP_ON_FLAG);
        return true;
    case OP_SET_INT: case OP_ADD_INT: case OP_INC_INT: {
        u32 id = opcode == OP_INC_INT ? param(a, n, 0) : param(a, n, 1);
        s32 val = opcode == OP_INC_INT ? 1 : (s32)param(a, n, 0);
        if (weapon) {
            s32 *p = weapon_int(e, id);
            if (p) *p = opcode == OP_SET_INT ? val : *p + val;
        } else {
            sm4sh_work_int_set(w, e, id, opcode == OP_SET_INT ? val : sm4sh_work_int(w, e, id) + val);
        }
        return true;
    }
    case OP_SET_FLOAT: {
        u32 id = param(a, n, 1);
        f32 val = as_f32(param(a, n, 0));
        if (weapon) {
            f32 *p = weapon_float(e, id);
            if (p) *p = val;
        } else {
            sm4sh_work_float_set(w, e, id, val);
        }
        return true;
    }
    default:
        return false;
    }
}
