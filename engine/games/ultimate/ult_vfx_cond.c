// Ultimate effects: effect-script conditions, see ult_vfx_cond.h. Presentation only: reads the fighter's state, writes nothing.
#include "ult_vfx_cond.h"
#include "sm_envonce.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ult_acmd.h"
#include "ult_hash.h"
#include "ult_work.h"
#include "ult_article.h"
#include "ult_status.h"
#include "ult_game.h"

static const World *s_w;
static const Entity *s_e;

void ult_vcond_begin(const World *w, const Entity *e)
{
    s_w = w;
    s_e = e;
}

static u32 crc(const char *s) { return ult_crc32(s, strlen(s)); }

static u32 pair_lo(const u32 *a, u32 n, u32 k) { return 3 + 2 * k + 1 < n ? a[3 + 2 * k + 1] : 0; }
static u32 pair_tag(const u32 *a, u32 n, u32 k) { return 3 + 2 * k < n ? a[3 + 2 * k] >> 24 : ULT_ARG_NONE; }

static f32 pair_num(const u32 *a, u32 n, u32 k)
{
    const u32 t = pair_tag(a, n, k), v = pair_lo(a, n, k);
    if (t == ULT_ARG_FLOAT) {
        f32 f;
        memcpy(&f, &v, 4);
        return f;
    }
    return (f32)(s32)v;
}

static bool cmp_f(u32 cmp, f32 l, f32 r)
{
    switch (cmp) {
    case ULT_CMP_LT: return l < r;
    case ULT_CMP_LE: return l <= r;
    case ULT_CMP_GT: return l > r;
    case ULT_CMP_GE: return l >= r;
    case ULT_CMP_EQ: return l == r;
    case ULT_CMP_NE: return l != r;
    default: return l != 0.0F;
    }
}

// The costume colour: the engine keeps no costume slot (the fighters are the default colour), so FIGHTER_INSTANCE_WORK_ID_INT_COLOR reads 0
// (ref: lua_const FIGHTER_INSTANCE_WORK_ID_INT_COLOR = 0x10000042).
enum { WK_INT_COLOR = 0x10000042 };

int ult_vcond_if(const unsigned int *args, unsigned int nargs)
{
    if (!s_e || nargs < 3) return -1;
    static u32 k_lr, k_flag, k_int64, k_int, k_status, k_cat, k_init;
    if (!k_init) {
        k_lr = crc("get_value_float"), k_flag = crc("WorkModule::is_flag"), k_int64 = crc("WorkModule::get_int64"), k_int = crc("WorkModule::get_int");
        k_status = crc("macros::IS_FIGHTER_STATUS_KIND"), k_cat = crc("macros::FT_IS_SAME_FIGHTER_CATEGORY"), k_init = 1;
    }
    const u32 name = args[0], flags = args[2], cmp = (flags >> 8) & 0xFF, npairs = (nargs - 3) / 2;
    const u32 k0 = pair_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;   // (the first pair is `self`)
    if (npairs < 1 + k0) return -1;
    const bool has_rhs = cmp != ULT_CMP_NONE && npairs >= 2 + k0;
    const u32 id = pair_lo(args, nargs, k0);
    int t = -1;
    // PT1230b ULT-YOSHI (claim ult.vfx.fighter-category-false): FT_IS_SAME_FIGHTER_CATEGORY(self, FighterCategory::METAMON / LIGHT / DARK) asks whether the fighter
    // is a spirit battle's Ditto copy or a World of Light / Dark fighter; no fighter of ours is, so it is false. Taken as true (an unknown condition), Yoshi's
    // Egg Roll drew YOSHI_GOROGOROTAMAGO_METAMON where the game requests _01 (fxsweep yoshi's game log; the playtest of 2026-12-30, yoshi-fox 5); Corrin's
    // and Kirby's scripts branch the same way. SM_ULTFX_CATEGORY_UNKNOWN=1: unknown, as before
    if (name == k_cat && !SM_ENV_ONCE("SM_ULTFX_CATEGORY_UNKNOWN")) {
        const bool rhs = has_rhs ? pair_lo(args, nargs, npairs - 1) != 0 : true;
        t = cmp == ULT_CMP_NONE ? 0 : cmp == ULT_CMP_EQ ? (false == rhs) : cmp == ULT_CMP_NE ? (false != rhs) : 0;
        if (flags & 1) t = !t;
        return t;
    }
    if (s_e->kind == SM_KIND_ARTICLE) {   // a weapon's own effect script (ult_vfx.c derive_art_scripts): its work, a hand port's fields or the interpreted weapon's (claim ult.vfx.weapon-hand-work)
        if (name != k_flag && name != k_int && name != k_int64) return -1;
        u32 v = 0;
        if (!ult_article_hand_work(s_e, id, &v)) {
            if (!ult_cart(s_e)->wk.n) return -1;   // (a hand port that keeps no such field: unknown, the walk takes the branch as before)
            v = ult_wpn_get(ult_cart(s_e), id);
        }
        if (name == k_flag) {
            const bool rhs = has_rhs ? pair_lo(args, nargs, npairs - 1) != 0 : true, b = v != 0;
            t = cmp == ULT_CMP_NONE ? b : cmp == ULT_CMP_EQ ? b == rhs : cmp == ULT_CMP_NE ? b != rhs : b;
        } else if (has_rhs) t = cmp_f(cmp, (f32)(s32)v, pair_num(args, nargs, npairs - 1));
        if (t < 0) return -1;
        if (flags & 1) t = !t;
        return t;
    }
    const UltExt *x = ult_cext(s_e);
    if (name == k_lr && id == 0 && has_rhs) {   // SO_VAR_FLOAT_LR: +1 facing right, -1 left
        t = cmp_f(cmp, s_e->posture.facing < 0 ? -1.0F : 1.0F, pair_num(args, nargs, npairs - 1));
    } else if ((name == k_int64 || name == k_int) && has_rhs) {
        s32 cur = 0;
        if (id == WK_INT_COLOR) t = cmp_f(cmp, 0.0F, pair_num(args, nargs, npairs - 1));
        else if (s_w && ult_pickel_is((World *)s_w, s_e) && ult_pickel_script_int(s_e, id, &cur)) t = cmp_f(cmp, (f32)cur, pair_num(args, nargs, npairs - 1));   // (Steve's tool tiers: PB-U-STEVE)
        else if (ult_wk_get_int(x, id, &cur)) t = cmp_f(cmp, (f32)cur, pair_num(args, nargs, npairs - 1));
    } else if (name == k_flag) {
        bool v = false;
        // PB-W-UFX-WEAPONS (claim ult.pikachu.kaminari-attack-hit): FIGHTER_PIKACHU_STATUS_WORK_ID_FLAG_KAMINARI_ATTACK_HIT (0x2100000F) in SPECIAL_LW_HIT (0x1E7) is raised
        // by the executable when the status's attack (game_speciallwhit's frame-0 ATTACK) makes a contact; no lua writes it, so the sim's work never holds it. Its effect
        // script (Pikachu's and Pichu's effect_speciallwhit) tests it at frame 1: the contact (AttackModule::is_infliction_status) answers. SM_ULTFX_NOKAMINARIHIT=1: the work.
        const UltChar *ch = s_w ? ult_char(s_w, s_e) : NULL;
        if (id == 0x2100000Fu && x->status == 0x1E7 && ch && ch->base.name && (!strcmp(ch->base.name, "pikachu") || !strcmp(ch->base.name, "pichu")) && !SM_ENV_ONCE("SM_ULTFX_NOKAMINARIHIT")) {
            const bool rhs = has_rhs ? pair_lo(args, nargs, npairs - 1) != 0 : true, b = x->inflicted != 0;
            t = cmp == ULT_CMP_NONE ? b : cmp == ULT_CMP_EQ ? b == rhs : cmp == ULT_CMP_NE ? b != rhs : b;
        } else if ((id == 0x200000EDu || id == 0x21000011u) && ch && ch->base.name && !strcmp(ch->base.name, "demon") && !SM_ENV_ONCE("SM_ULTFX_MCAMWORK")) {
            // PT1230b (claim ult.camera.motion-camera): Kazuya's FIGHTER_DEMON_INSTANCE_WORK_ID_FLAG_ENABLE_THROW_MOTION_CAMERA and
            // FIGHTER_DEMON_STATUS_SPECIAL_LW_FLAG_ENABLE_MOTION_CAMERA are raised by the executable's natives (the special's camera ray check,
            // FighterSpecializer_Demon::is_enable_motion_camera_ray_check_special_lw, a stub answering 0 in the sim): the sim's work never holds them, so the
            // motion camera's chain takes them as on (mcam_request tests the one-on-one). SM_ULTFX_MCAMWORK=1: the work.
            const bool rhs = has_rhs ? pair_lo(args, nargs, npairs - 1) != 0 : true;
            t = cmp == ULT_CMP_NONE ? 1 : cmp == ULT_CMP_EQ ? rhs : cmp == ULT_CMP_NE ? !rhs : 1;
        } else if (ult_wk_get_flag(x, id, &v)) {
            const bool rhs = has_rhs ? pair_lo(args, nargs, npairs - 1) != 0 : true;
            t = cmp == ULT_CMP_NONE ? v : cmp == ULT_CMP_EQ ? v == rhs : cmp == ULT_CMP_NE ? v != rhs : v;
        }
    } else if (name == k_status && !has_rhs) {
        t = (u32)x->status == id;
    }
    if (t < 0) return -1;
    if (flags & 1) t = !t;
    return t;
}

#define VCOND_MEMO 8
static struct { const World *w; const void *sc; u32 pc; int v; } s_memo[SM_MAX_ENTITIES][VCOND_MEMO];
static u8 s_memo_next[SM_MAX_ENTITIES];

int ult_vcond_if_at(const void *script, unsigned int pc, float t, float lo, const unsigned int *args, unsigned int nargs)
{
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_ULTFX_CONDNOW") != NULL;
    if (off || !s_w || !s_e) return ult_vcond_if(args, nargs);
    const ptrdiff_t ei = s_e - s_w->entities;
    if (ei < 0 || ei >= SM_MAX_ENTITIES) return ult_vcond_if(args, nargs);
    int k = -1;
    for (int q = 0; q < VCOND_MEMO && k < 0; q++)
        if (s_memo[ei][q].sc == script && s_memo[ei][q].pc == pc && s_memo[ei][q].w == s_w) k = q;
    if (k >= 0 && t <= lo) return s_memo[ei][k].v;
    const int v = ult_vcond_if(args, nargs);
    if (k < 0) k = s_memo_next[ei]++ % VCOND_MEMO;
    s_memo[ei][k].w = s_w, s_memo[ei][k].sc = script, s_memo[ei][k].pc = pc, s_memo[ei][k].v = v;
    return v;
}

void ult_vfx_axes_turn(const float rot_deg[3], float ax[3][3])
{
    if (rot_deg[0] == 0.0F && rot_deg[1] == 0.0F && rot_deg[2] == 0.0F) return;
    const f32 k = 0.01745329252F;
    const f32 cx = cosf(rot_deg[0] * k), sx = sinf(rot_deg[0] * k), cy = cosf(rot_deg[1] * k), sy = sinf(rot_deg[1] * k), cz = cosf(rot_deg[2] * k), sz = sinf(rot_deg[2] * k);
    // M = Rz * Ry * Rx: column c is where the effect's local axis c goes (in the unturned frame)
    const f32 M[3][3] = { { cz * cy, cz * sy * sx - sz * cx, cz * sy * cx + sz * sx },
                          { sz * cy, sz * sy * sx + cz * cx, sz * sy * cx - cz * sx },
                          { -sy, cy * sx, cy * cx } };
    f32 out[3][3];
    for (int c = 0; c < 3; c++)
        for (int a = 0; a < 3; a++) out[c][a] = M[0][c] * ax[0][a] + M[1][c] * ax[1][a] + M[2][c] * ax[2][a];
    memcpy(ax, out, sizeof out);
}

static f32 rdf32(const unsigned char *d, u32 o)
{
    f32 f;
    memcpy(&f, d + o, 4);
    return f;
}

bool ult_vfx_emitter_wh(const unsigned char *d, float key_x, float key_y, float size, float *w, float *h)
{
    u32 kind;
    memcpy(&kind, d + 0x8C4, 4);
    f32 bw = rdf32(d, 0x9C0), bh = rdf32(d, 0x9C4);
    if (!(bw > 0.0F)) bw = 1.0F;
    if (!(bh > 0.0F)) bh = 1.0F;
    const f32 k = kind ? 21.0F : 1.67F;   // (guesses fitted by eye: see the header)
    *w = key_x * bw * size * k;
    *h = key_y * bh * size * k;
    return true;
}
