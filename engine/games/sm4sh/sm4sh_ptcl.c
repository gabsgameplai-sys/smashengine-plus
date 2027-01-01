// sm4sh_ptcl.c — Smash 4's effect banks read and played (see sm4sh_ptcl.h).
//
// ref: open-ead/NW4F-Eft (branch mk8_smm). The record offsets below are that source's eft_ResData.h structs laid out
// big-endian; the stepping follows src/eft_EmitterSimple.cpp (CalcEmitter), eft_EmitterVolume.cpp (the emission
// shapes), eft_Emitter.cpp (EmitCommon), eft_ParticleBehavior.cpp, eft_EmitterField.cpp, eft_EmitterFluctuation.cpp and
// eft_Animation.cpp, including the order of the random draws. Render-side float math (libm): never sim code.
#include "sm4sh_ptcl.h"
#include "sm_envonce.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bctex.h"

// --- the records (offsets in an emitter; ref: eft_ResData.h EmitterData / SimpleEmitterData / ComplexEmitterData) ---------------
enum {
    E_TYPE = 0x000, E_FLAGS = 0x004, E_SEED = 0x008, E_NAME = 0x038, E_TEX = 0x040, E_TEX_SIZE = 0xD8, E_ANIM_OFF = 0x2CC, E_ANIM_SIZE = 0x2D0,
    E_PRIM = 0x2DC,
    E_TRANSFORM_GRAVITY = 0x2F8, E_NO_EMIT_AT_FADE = 0x2F9, E_SAME_DISTANCE = 0x2FB, E_ROT_DIR_RANDOM = 0x2FC, E_SPHERE_LATITUDE_ON = 0x300,
    E_UPDATE_BY_EMIT = 0x301, E_ARC_START_RANDOM = 0x303, E_PRIM_SCALE_Y_TO_Z = 0x304,
    E_BEHAVIOR = 0x308, E_ROT_MODE = 0x30C, E_FOLLOW = 0x310, E_COLOR_MODE = 0x314, E_ALPHA_MODE = 0x318, E_DRAW_PATH = 0x31C, E_SIDE = 0x320, E_BLEND = 0x324, E_ZTEST = 0x328,
    E_SCALE_ANIM = 0x32C, E_COLOR_ANIM = 0x330, E_ALPHA_ANIM = 0x338, E_EMIT_FN = 0x340,
    E_VOLUME_SCALE = 0x348, E_ARC_START = 0x354, E_ARC_LENGTH = 0x358, E_ARC_RANDOM = 0x35C, E_FILL_RATIO = 0x360, E_LATITUDE = 0x364,
    E_LATITUDE_DIR = 0x368, E_LINE_CENTER = 0x374, E_SHAPE_SCALE = 0x378, E_COLOR0 = 0x384, E_COLOR1 = 0x394, E_ALPHA = 0x3A4,
    E_SCALE = 0x408, E_ROTATE = 0x414, E_TRANSLATE = 0x420, E_ROTATE_RANDOM = 0x42C, E_TRANSLATE_RANDOM = 0x438,
    E_RATE = 0x444, E_RATE_RANDOM = 0x448, E_START = 0x44C, E_END = 0x450, E_INTERVAL = 0x454, E_INTERVAL_RANDOM = 0x458,
    E_ALL_DIR_VEL = 0x45C, E_DIR_VEL_RANDOM = 0x460, E_DIR_VEL = 0x464, E_DIR = 0x468, E_DISPERSION = 0x474, E_DIFFUSION_VEL = 0x478,
    E_AIR_RESIST = 0x484, E_Y_DIFFUSION_VEL = 0x488, E_POS_RANDOM = 0x48C, E_VEL_INHERIT = 0x490,
    E_SAME_DIST_UNIT = 0x494, E_SAME_DIST_MAX = 0x498, E_SAME_DIST_MIN = 0x49C, E_SAME_DIST_THRESHOLD = 0x4A0,
    E_GRAVITY = 0x4A4, E_LIFE = 0x4B0, E_LIFE_RANDOM = 0x4B4, E_MESH = 0x4B8, E_VTX_MODE = 0x4BC, E_MOMENTUM_RANDOM = 0x4C0,
    E_ROT_BASIS = 0x4C4, E_CAMERA_OFFSET = 0x4D0, E_TEXANIM = 0x4D4, E_TEXANIM_SIZE = 0x7C,
    E_COLOR_SRC = 0x648, E_COLOR_TBL = 0x650, E_COLOR_TIME2 = 0x750, E_COLOR_TIME3 = 0x758, E_COLOR_TIME4 = 0x760, E_COLOR_REPEAT = 0x768,
    E_COLOR_RANDOM_START = 0x770, E_COLOR_SCALE = 0x778, E_ALPHA_SRC = 0x77C, E_ALPHA_KEYS = 0x784,
    E_SCALE_TIME2 = 0x7C4, E_SCALE_TIME3 = 0x7C8, E_SCALE_RANDOM = 0x7CC, E_EMIT_SCALE = 0x7D4, E_SCALE_START = 0x7DC,
    E_SCALE_START_DIFF = 0x7E4, E_SCALE_END_DIFF = 0x7EC, E_STRETCH = 0x7F4, E_PTCL_ROTATE = 0x7F8, E_PTCL_ROTATE_RANDOM = 0x804,
    E_ANG_VEL = 0x810, E_ANG_VEL_RANDOM = 0x81C, E_ROT_INERTIA = 0x828, E_FADE_STEP = 0x82C, E_SHADER = 0x844,
    // the fragment options (ref: eft_ResData.h fragmentShaderMode .. farAlphaMinMax; the static block's u_shaderParam, u_fresnelMinMax, u_nearAlpha)
    E_FRAG_MODE = 0x830, E_USER_FLAGS = 0x831, E_SOFT_EDGE = 0x832, E_FRESNEL_ON = 0x833, E_NEAR_ON = 0x834, E_FAR_ON = 0x835, E_SHADER_PARAM = 0x83C,
    E_PARAM_ANIM_ON = 0x838, E_PARAM_ANIM = 0x8A8, E_SOFT_DIST = 0x854, E_SOFT_ALPHA_OFFSET = 0x858, E_SOFT_VOLUME = 0x85C, E_FRESNEL = 0x860, E_NEAR_ALPHA = 0x86C, E_FAR_ALPHA = 0x874,
    E_SIMPLE_SIZE = 0x8BC,
    E_CHILD_FLAGS = 0x8BC, E_FIELD_FLAGS = 0x8C0, E_FLUCT_FLAGS = 0x8C2, E_STRIPE_FLAGS = 0x8C4, E_CHILD_OFF = 0x8C8, E_FIELD_OFF = 0x8CA, E_FLUCT_OFF = 0x8CC, E_STRIPE_OFF = 0x8CE,
    E_COMPLEX_SIZE = 0x8D4,
    // a texture record (TextureRes)
    T_W = 0x00, T_H = 0x02, T_TILE = 0x04, T_SWIZZLE = 0x08, T_WRAP = 0x0C, T_FILTER = 0x0D, T_DEPTH = 0x0E, T_COMPSEL = 0x14,
    T_FORMAT = 0x2C, T_SIZE = 0x30, T_OFFSET = 0x34,
    // a texture's animation (TextureEmitterData)
    A_RAND_START = 0x01, A_DIV = 0x03, A_PTN_NUM = 0x05, A_INV_U = 0x06, A_INV_V = 0x07, A_TBL = 0x0C, A_MODE = 0x2C, A_PERIOD = 0x30,
    A_USED = 0x32, A_UV_SCALE = 0x34, A_INC_SCROLL = 0x40, A_INIT_SCROLL = 0x48, A_INIT_SCROLL_RANDOM = 0x50, A_INC_SCALE = 0x58,
    A_INIT_SCALE = 0x60, A_INIT_SCALE_RANDOM = 0x68, A_INC_ROTATE = 0x70, A_INIT_ROTATE = 0x74, A_INIT_ROTATE_RANDOM = 0x78,
};

// The record's flag word (0x004) bit 0x00800000: the emitter is held. The game draws such an emitter's particles from a
// buffer its vertex program ages (a particle is hidden once its age reaches its own random life), and keeps the emitter
// until its emission window's last tick + the record's full life + 2, whatever the random lives were (claim
// sm4sh.fx.emitter-hold; EF_HOLD_EXTRA is 3 here: our instance's end is counted a tick before the game's slot's). The
// particles here still end at their own life; the emitter (and so its set) just stays alive, drawing nothing, until then.
#define EF_HOLD 0x00800000u
#define EF_HOLD_EXTRA 3
enum { BEH_AIR_RESIST = 1, BEH_GRAVITY = 2, BEH_ROTATE = 4, BEH_ROT_INERTIA = 8, BEH_WLD_POS_DF = 0x10, BEH_STRETCH = 0x80000 };
enum { FOLLOW_SRT, FOLLOW_NONE, FOLLOW_TRANS };
enum { VTX_BILLBOARD, VTX_PLATE_XY, VTX_PLATE_XZ, VTX_DIR_Y, VTX_DIR_POLYGON, VTX_STRIPE, VTX_COMPLEX_STRIPE, VTX_PRIMITIVE, VTX_Y_BILLBOARD };
enum { ANIM_EMITTER_MAX = 27, ANIM_PTCL0 = 28, ANIM_PTCL_MAX = 20 };

static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static u16 be16(const u8 *p) { return (u16)(p[0] << 8 | p[1]); }
static f32 bef(const u8 *p) { u32 v = be32(p); f32 f; memcpy(&f, &v, 4); return f; }
static s32 bes(const u8 *p) { return (s32)be32(p); }
static void bev3(const u8 *p, f32 o[3]) { o[0] = bef(p), o[1] = bef(p + 4), o[2] = bef(p + 8); }

typedef struct Prim { u32 nidx, nvert; const u8 *pos, *nrm, *uv, *col, *idx; } Prim;

struct S4Eft {
    u8 *d;
    u32 n, nsets, str, tex, tex_n, anim, anim_n, prim, prim_n;
    u32 shader_progs, nshader;   // the shader table's program records (0x78 bytes each: the keys the bank's programs were built from)
    u32 nprim;
    Prim *prims;
    u32 light, nlight;   // the header's table at 0x34 / 0x38: 0x80 bytes per lit emitter (claim sm4sh.fx.light)
    u32 *lit_base;       // per set: the user-shader emitters of the sets before it (their index into that table)
};

static const u8 *set_rec(const S4Eft *b, u32 set) { return b->d + 0x48 + set * 0x1C; }

static const u8 *emitter_rec(const S4Eft *b, u32 set, u32 k)
{
    if (set >= b->nsets) return NULL;
    const u8 *s = set_rec(b, set);
    u32 ne = be32(s + 0x10), tbl = be32(s + 0x14);
    if (k >= ne || (u64)tbl + (u64)(k + 1) * 0x10 > b->n) return NULL;
    u32 off = be32(b->d + tbl + k * 0x10);
    if ((u64)off + E_SIMPLE_SIZE > b->n) return NULL;
    u32 type = be32(b->d + off);
    if (type > 1 || (type == 1 && (u64)off + E_COMPLEX_SIZE > b->n)) return NULL;
    return b->d + off;
}

// A lit emitter's entry (flag bit 4; claim sm4sh.fx.light): {a, b, k, w}, the light's direction (the way it travels) and colour r, its colour g b, the
// ambient r g, the ambient b, ... NULL when the emitter is not lit or its entry is empty (light and ambient 0: not seen drawn; left unlit).
static const u8 *eft_light(const S4Eft *b, u32 set, u32 em)
{
    const u8 *e = emitter_rec(b, set, em);
    if (!e || !(e[E_USER_FLAGS] & 4) || !b->lit_base || !b->nlight) return NULL;
    u32 idx = b->lit_base[set];
    for (u32 k = 0; k < em; k++) idx += emitter_rec(b, set, k)[E_USER_FLAGS] != 0;
    if (idx >= b->nlight) return NULL;
    const u8 *l = b->d + b->light + idx * 0x80;
    f32 sum = 0.0F;
    for (u32 i = 7; i < 13; i++) sum += fabsf(bef(l + i * 4));
    return sum > 0.0F ? l : NULL;
}

S4Eft *s4eft_open(u8 *bytes, u32 n)
{
    // ref: eft_ResData.h Header (0x48 bytes), EmitterSetData (0x1C), PrimitiveTable / PrimitiveData
    if (!bytes || n < 0x48 || memcmp(bytes, "EFTF", 4) || be32(bytes + 4) != 0x42) {
        free(bytes);
        return NULL;
    }
    S4Eft *b = calloc(1, sizeof *b);
    b->d = bytes, b->n = n;
    b->nsets = be32(bytes + 8), b->str = be32(bytes + 0x10);
    b->tex = be32(bytes + 0x14), b->tex_n = be32(bytes + 0x18);
    b->anim = be32(bytes + 0x24), b->anim_n = be32(bytes + 0x28);
    b->prim = be32(bytes + 0x2C), b->prim_n = be32(bytes + 0x30);
    {   // ref: eft_Shader.h ShaderTable {u32 programs, size, source offset, pad, binary offset, program records offset}
        u32 st = be32(bytes + 0x1C), stn = be32(bytes + 0x20);
        if (stn >= 0x18 && (u64)st + stn <= n) {
            u32 np = be32(bytes + st), po = be32(bytes + st + 0x14);
            if ((u64)po + (u64)np * 0x78 <= stn) b->shader_progs = st + po, b->nshader = np;
        }
    }
    bool ok = b->nsets <= 8192 && (u64)0x48 + (u64)b->nsets * 0x1C <= n && b->str < n && (u64)b->tex + b->tex_n <= n &&
              (u64)b->anim + b->anim_n <= n && (u64)b->prim + b->prim_n <= n;
    for (u32 i = 0; ok && i < b->nsets; i++) {
        const u8 *s = set_rec(b, i);
        u32 name = be32(s + 8), ne = be32(s + 0x10);
        if ((u64)b->str + name >= n || !memchr(b->d + b->str + name, 0, n - b->str - name)) ok = false;
        for (u32 k = 0; ok && k < ne; k++)
            if (!emitter_rec(b, i, k)) ok = false;
    }
    if (ok && b->prim_n >= 12) {
        const u8 *t = b->d + b->prim;
        u32 np = be32(t), po = be32(t + 8);
        if (np <= 4096 && (u64)po + (u64)np * 0x50 <= b->prim_n) {
            const u8 *pd = t + po, *base = pd + np * 0x50, *end = b->d + b->prim + b->prim_n;
            b->prims = calloc(np ? np : 1, sizeof *b->prims);
            b->nprim = np;
            for (u32 i = 0; i < np; i++) {
                const u8 *r = pd + i * 0x50;   // five attributes {count, element size, buffer offset, buffer size}: pos, normal, colour, uv, index
                Prim *p = &b->prims[i];
                u32 pos_o = be32(r + 8), pos_n = be32(r + 12), nrm_o = be32(r + 0x18), nrm_n = be32(r + 0x1C), col_o = be32(r + 0x28),
                    col_n = be32(r + 0x2C), uv_o = be32(r + 0x38), uv_n = be32(r + 0x3C), idx_o = be32(r + 0x48), idx_n = be32(r + 0x4C);
                p->nidx = be32(r + 0x40), p->nvert = pos_n / 12;
                if (base + pos_o + pos_n > end || base + uv_o + uv_n > end || base + idx_o + idx_n > end || base + col_o + col_n > end ||
                    p->nidx * 4 > idx_n || (uv_n && uv_n < p->nvert * 16)) {
                    p->nidx = 0;
                    continue;
                }
                // (a primitive may have no coordinates: Mega Man's buster shot, primitive 9 of his bank; they read as 0, 0 then)
                p->pos = base + pos_o, p->uv = uv_n ? base + uv_o : NULL, p->idx = base + idx_o;
                p->col = col_o && col_n >= p->nvert * 16 ? base + col_o : NULL;
                p->nrm = nrm_n >= p->nvert * 12 && base + nrm_o + nrm_n <= end ? base + nrm_o : NULL;
            }
        }
    }
    // The user-shader table (claim sm4sh.fx.light): the header's words 0x34 / 0x38, one 0x80-byte entry for each emitter whose record
    // byte 0x831 (the user-shader flags) is not 0, in the bank's order (188 of the 189 banks that have one; the common bank: 139 entries).
    if (ok) {
        u32 lo = be32(bytes + 0x34), ln = be32(bytes + 0x38);
        if (ln >= 0x80 && (u64)lo + ln <= n) b->light = lo, b->nlight = ln / 0x80;
        b->lit_base = calloc(b->nsets ? b->nsets : 1, sizeof *b->lit_base);
        u32 lit = 0;
        for (u32 i = 0; b->lit_base && i < b->nsets; i++) {
            b->lit_base[i] = lit;
            for (u32 k = 0; k < be32(set_rec(b, i) + 0x10); k++) lit += emitter_rec(b, i, k)[E_USER_FLAGS] != 0;
        }
    }
    if (!ok) {
        s4eft_close(b);
        return NULL;
    }
    return b;
}

void s4eft_close(S4Eft *b)
{
    if (!b) return;
    free(b->prims);
    free(b->lit_base);
    free(b->d);
    free(b);
}

u32 s4eft_nsets(const S4Eft *b) { return b ? b->nsets : 0; }
const char *s4eft_set_name(const S4Eft *b, u32 set) { return b && set < b->nsets ? (const char *)b->d + b->str + be32(set_rec(b, set) + 8) : ""; }
u32 s4eft_set_nemitters(const S4Eft *b, u32 set) { return b && set < b->nsets ? be32(set_rec(b, set) + 0x10) : 0; }

s32 s4eft_find(const S4Eft *b, const char *name)
{
    for (u32 i = 0; b && i < b->nsets; i++)
        if (!strcmp(s4eft_set_name(b, i), name)) return (s32)i;
    return -1;
}

// A stripe emitter's own record (ref: eft_ResData.h StripeData, 0x34 bytes at the emitter + stripeDataOffs).
typedef struct StripeD {
    u32 type, cross, connection, tex_type, history, divisions, interval;
    f32 alpha0, alpha1, slice_interp, dir_interp;
} StripeD;

static bool stripe_data(const u8 *e, StripeD *o)
{
    u32 vm = be32(e + E_VTX_MODE), off = be16(e + E_STRIPE_OFF);
    if (be32(e + E_TYPE) != 1 || (vm != VTX_STRIPE && vm != VTX_COMPLEX_STRIPE) || off < E_COMPLEX_SIZE || off > 0x2000) return false;
    const u8 *s = e + off;
    o->type = be32(s), o->cross = be32(s + 4), o->connection = be32(s + 8), o->tex_type = be32(s + 12), o->history = be32(s + 16);
    o->divisions = be32(s + 20), o->alpha0 = bef(s + 24), o->alpha1 = bef(s + 28), o->interval = be32(s + 0x28);
    o->slice_interp = bef(s + 0x2C), o->dir_interp = bef(s + 0x30);
    return true;
}

static const u8 *frag_key(const S4Eft *b, const u8 *e);
bool s4eft_emitter_info(const S4Eft *b, u32 set, u32 emitter, S4EftEmitterInfo *o)
{
    const u8 *e = b ? emitter_rec(b, set, emitter) : NULL;
    if (!e) return false;
    memset(o, 0, sizeof *o);
    u32 name = be32(e + E_NAME);
    o->name = (u64)b->str + name < b->n ? (const char *)b->d + b->str + name : "";
    o->type = be32(e + E_TYPE), o->emit_fn = be32(e + E_EMIT_FN), o->mesh = be32(e + E_MESH), o->vtx_mode = be32(e + E_VTX_MODE);
    o->blend = be32(e + E_BLEND), o->rot_mode = be32(e + E_ROT_MODE), o->follow = be32(e + E_FOLLOW);
    for (u32 k = 0; k < 2; k++)
        o->emit_scale[k] = bef(e + E_EMIT_SCALE + k * 4), o->scale_start[k] = bef(e + E_SCALE_START + k * 4), o->scale_random[k] = bef(e + E_SCALE_RANDOM + k * 4);
    for (u32 k = 0; k < 3; k++) {
        const u8 *t = e + E_TEX + k * E_TEX_SIZE;
        o->tex_format[k] = be32(t + T_FORMAT), o->tex_w[k] = be16(t + T_W), o->tex_h[k] = be16(t + T_H);
    }
    o->start = bes(e + E_START), o->end = bes(e + E_END), o->interval = bes(e + E_INTERVAL), o->life = bes(e + E_LIFE);
    o->rate = bef(e + E_RATE);
    o->color_mode = be32(e + E_COLOR_MODE), o->alpha_mode = be32(e + E_ALPHA_MODE), o->behavior = be32(e + E_BEHAVIOR), o->ztest = be32(e + E_ZTEST);
    o->side = be32(e + E_SIDE);
    for (u32 k = 0; k < 2; k++) o->color_src[k] = be32(e + E_COLOR_SRC + k * 4), o->alpha_src[k] = be32(e + E_ALPHA_SRC + k * 4);
    for (u32 k = 0; k < 3; k++) {
        const u8 *a = e + E_TEXANIM + k * E_TEXANIM_SIZE;
        o->tex_anim_mode[k] = be32(a + A_MODE), o->tex_ptn_num[k] = a[A_PTN_NUM], o->tex_depth[k] = e[E_TEX + k * E_TEX_SIZE + T_DEPTH];
        o->tex_ptn_period[k] = (s16)be16(a + A_PERIOD), o->tex_ptn_used[k] = (s16)be16(a + A_USED);
        o->tex_uv_anim[k] = bef(a + A_INC_SCROLL) != 0.0F || bef(a + A_INC_SCROLL + 4) != 0.0F || bef(a + A_INC_SCALE) != 0.0F ||
                            bef(a + A_INC_SCALE + 4) != 0.0F || bef(a + A_INC_ROTATE) != 0.0F;
        o->tex_wrap[k] = e[E_TEX + k * E_TEX_SIZE + T_WRAP];
        o->tex_compsel[k] = be32(e + E_TEX + k * E_TEX_SIZE + T_COMPSEL);
        o->tex_div[k][0] = a[A_DIV], o->tex_div[k][1] = a[A_DIV + 1];
        for (u32 j = 0; j < 2; j++) o->tex_uv_scale[k][j] = bef(a + A_UV_SCALE + j * 4), o->tex_uv_init_scale[k][j] = bef(a + A_INIT_SCALE + j * 4),
                                  o->tex_uv_init_scroll[k][j] = bef(a + A_INIT_SCROLL + j * 4), o->tex_uv_inc_scroll[k][j] = bef(a + A_INC_SCROLL + j * 4),
                                  o->tex_uv_scroll_random[k][j] = bef(a + A_INIT_SCROLL_RANDOM + j * 4);
    }
    if (o->mesh == 1) {
        u32 pi = be32(e + E_PRIM);
        o->prim_ok = pi < b->nprim && b->prims[pi].nidx;
    }
    const u8 *fk = frag_key(b, e);
    if (fk) memcpy(o->frag_key, fk, sizeof o->frag_key);
    o->rec_off = (u32)(e - b->d);
    {
        const u8 *l = eft_light(b, set, emitter);
        o->light = l ? (s32)((u32)(l - b->d - b->light) / 0x80) : -1, o->light_ambient = l ? bef(l + 40) : 0.0F;
    }
    o->frag_mode = e[E_FRAG_MODE], o->soft_edge = e[E_SOFT_EDGE], o->fresnel = e[E_FRESNEL_ON], o->near_alpha = e[E_NEAR_ON], o->far_alpha = e[E_FAR_ON];
    o->fresnel_mm[0] = bef(e + E_FRESNEL), o->fresnel_mm[1] = bef(e + E_FRESNEL + 4);
    o->soft_dist = bef(e + E_SOFT_DIST), o->soft_alpha_offset = bef(e + E_SOFT_ALPHA_OFFSET), o->soft_volume = bef(e + E_SOFT_VOLUME);
    o->shader_param[0] = bef(e + E_SHADER_PARAM), o->shader_param[1] = bef(e + E_SHADER_PARAM + 4);
    o->param_anim_on = e[E_PARAM_ANIM_ON];
    for (u32 k = 0; k < 5; k++) o->param_anim[k] = bef(e + E_PARAM_ANIM + k * 4);
    if (o->type == 1) {
        o->child = be32(e + E_CHILD_FLAGS), o->field = be16(e + E_FIELD_FLAGS), o->fluct = be16(e + E_FLUCT_FLAGS);
        o->stripe = be16(e + E_STRIPE_FLAGS);
        StripeD sd;
        if (stripe_data(e, &sd)) {
            o->stripe_type = sd.type, o->stripe_connection = sd.connection, o->stripe_tex_type = sd.tex_type, o->stripe_history = sd.history;
            o->stripe_divisions = sd.divisions, o->stripe_interval = sd.interval, o->stripe_alpha0 = sd.alpha0, o->stripe_alpha1 = sd.alpha1;
            o->stripe_slice_interp = sd.slice_interp, o->stripe_dir_interp = sd.dir_interp;
        }
    }
    return true;
}

// The bank's format numbers as GX2 surface formats (ref: eft_Enum.h TextureResFormat).
static u32 gx2_format(u32 f)
{
    switch (f) {
    case 2: return GX2_FMT_R8G8B8A8;
    case 15: return GX2_FMT_R8G8B8A8 | 0x400;
    case 3: return GX2_FMT_BC1;
    case 4: return GX2_FMT_BC1 | 0x400;
    case 5: return GX2_FMT_BC2;
    case 6: return GX2_FMT_BC2 | 0x400;
    case 7: return GX2_FMT_BC3;
    case 8: return GX2_FMT_BC3 | 0x400;
    case 9: return GX2_FMT_BC4;
    case 10: return GX2_FMT_BC4 | 0x200;
    case 11: return GX2_FMT_BC5;
    case 12: return GX2_FMT_BC5 | 0x200;
    case 13: return GX2_FMT_R8;
    case 14: return GX2_FMT_R8G8;
    default: return 0;
    }
}

// The fragment program's key of an emitter (ref: eft_Shader.h FragmentShaderKey, 0x28 into its ShaderProgram): what the
// bank's compiled program for it does. NULL: none.
enum { FK_COLOR_MODE = 2, FK_ALPHA_MODE = 3, FK_TEX0_ALPHA_SRC = 14, FK_TEX0_DIM = 19 };
static const u8 *frag_key(const S4Eft *b, const u8 *e)
{
    u32 si = be32(e + E_SHADER);
    return b->shader_progs && si < b->nshader ? b->d + b->shader_progs + si * 0x78 + 0x28 : NULL;
}
// A texture's alpha is its red (claim sm4sh.fx.alpha-src: the key's alpha source 2; the game's own program for such an
// emitter multiplies the alpha by the sample's x, for the others by its w).
static bool alpha_from_red(const S4Eft *b, const u8 *e, u32 slot)
{
    const u8 *k = frag_key(b, e);
    return k && k[FK_TEX0_ALPHA_SRC + slot] == 2;
}

u32 s4eft_tex_key(const S4Eft *b, u32 set, u32 emitter, u32 slot, u32 slice)
{
    const u8 *e = b ? emitter_rec(b, set, emitter) : NULL;
    u32 form = slot & S4EFT_TEX_FORMS;
    slot &= ~(u32)S4EFT_TEX_FORMS;
    if (!e || slot > 2) return 0;
    const u8 *t = e + E_TEX + slot * E_TEX_SIZE;
    if (!be32(t + T_FORMAT) || !be32(t + T_SIZE)) return 0;
    return (be32(t + T_OFFSET) * 31u + be32(t + T_COMPSEL) * 7u + (be32(t + T_FORMAT) << 24) + (alpha_from_red(b, e, slot) ? 0x800000u : 0) + slice * 0x10001u +
            form * 0x9E3779B1u) | 1u;
}

u8 *s4eft_tex_rgba(const S4Eft *b, u32 set, u32 emitter, u32 slot, u32 slice, u16 *w, u16 *h, u32 *key)
{
    const u8 *e = b ? emitter_rec(b, set, emitter) : NULL;
    u32 form = slot & S4EFT_TEX_FORMS;
    slot &= ~(u32)S4EFT_TEX_FORMS;
    if (!e || slot > 2) return NULL;
    const u8 *t = e + E_TEX + slot * E_TEX_SIZE;
    u32 fmt = gx2_format(be32(t + T_FORMAT)), size = be32(t + T_SIZE), off = be32(t + T_OFFSET), sel = be32(t + T_COMPSEL);
    u32 tw = be16(t + T_W), th = be16(t + T_H);
    if (!fmt || !tw || !th || tw > 4096 || th > 4096 || !size || (u64)off + size > b->tex_n) return NULL;
    Gx2Surface s;
    memset(&s, 0, sizeof s);
    s.dim = 1, s.width = tw, s.height = th, s.depth = 1, s.mips = 1, s.format = fmt, s.image_size = size;
    s.tile_mode = be32(t + T_TILE), s.swizzle = be32(t + T_SWIZZLE);
    // The pitch is the width in elements rounded up to the tile, 32 for the macro-tiled modes whatever the width (claim
    // sm4sh.fx.tex-tiling: the game's draws show pitch 128 texels for a 32 x 64 BC5 image, and its images decode clean so).
    u32 we = gx2_format_is_bc(fmt) ? (tw + 3) / 4 : tw, he = gx2_format_is_bc(fmt) ? (th + 3) / 4 : th;
    u32 al = s.tile_mode >= 4 ? 32 : 8;
    s.pitch = (we + al - 1) / al * al;
    // A texture array's slices (the puffs' frames): level 0 of each, one after the other, each the pitch x the height
    // rounded up to the tile (claim sm4sh.fx.tex-array).
    u32 hal = s.tile_mode >= 4 ? 16 : 8, slice_bytes = s.pitch * ((he + hal - 1) / hal * hal) * (gx2_format_bits(fmt) / 8);
    u32 depth = t[T_DEPTH] ? t[T_DEPTH] : 1;
    if (slice >= depth) slice = depth - 1;
    if (slice && (u64)slice * slice_bytes + slice_bytes > size) return NULL;
    // (the bank swizzle turns by one per slice in the thin macro-tiled modes: ref Cemu LatteAddrLib ComputeSurfaceAddrFromCoordMacroTiled)
    if (slice && s.tile_mode >= 4) s.swizzle = (s.swizzle & ~0x600u) | ((((s.swizzle >> 9) & 3) + slice) & 3) << 9;
    u8 *px = gx2_decode_rgba(&s, b->d + b->tex + off + slice * slice_bytes, size - slice * slice_bytes);
    if (!px) return NULL;
    // The component selection (GX2 comp sel: a byte per output, 0..3 a channel, 4 zero, 5 one), then the program's alpha source.
    // A two-channel image (BC5) has no w: the sampler reads it as the second channel (claim sm4sh.fx.bc5-w: the Cemu reference's
    // view swizzle, LatteTextureMtl_AdjustTextureCompSel; Yoshi's egg burst lines, sel x x x w, are shaped by it, not opaque quads).
    // A one-channel image (BC4, R8) has no y, z or w: the sampler reads each as the first channel (claim sm4sh.fx.bc4-w: the same
    // Cemu view swizzle; PK Flash's burst rays, sel x x x w on a BC4 quarter, were opaque squares while their program takes the w).
    static int old_sel = -1;   // ($SM_S4FX_OLDSEL=1: a one-channel image's w read as one, as before R7-S4-FXSHAPE; the A/B)
    if (old_sel < 0) old_sel = SM_ENV_ONCE("SM_S4FX_OLDSEL") != NULL;
    bool two = (fmt & 0xFF) == GX2_FMT_BC5, one = !old_sel && ((fmt & 0xFF) == GX2_FMT_BC4 || (fmt & 0xFF) == GX2_FMT_R8);
    bool mask = alpha_from_red(b, e, slot);
    for (u32 i = 0; i < tw * th; i++) {
        u8 in[4], *o = px + i * 4;
        memcpy(in, o, 4);
        for (u32 c = 0; c < 4; c++) {
            u32 q = (sel >> (24 - 8 * c)) & 0xFF;
            if (q == 3 && two) q = 1;
            if (q >= 1 && q <= 3 && one) q = 0;
            o[c] = q < 4 ? in[q] : q == 5 ? 255 : 0;
        }
        if (mask) o[3] = o[0];
        if (form == S4EFT_TEX_RED_ALPHA) o[3] = o[0];
        if (form == S4EFT_TEX_REFRACT) {   // the refraction's offset (2 r - 1, 2 a - 1) x a, halved and centred: u in alpha, v in blue (VFX_FB's fb_m form)
            s32 r = o[0], a = o[3];
            o[0] = 128, o[1] = 128, o[2] = (u8)(128 + (a - 128) * a / 255), o[3] = (u8)(128 + (r - 128) * a / 255);
        }
    }
    *w = (u16)tw, *h = (u16)th;
    if (key) *key = s4eft_tex_key(b, set, emitter, slot | form, slice);
    return px;
}

// --- math (rows as the library's MTX34: m[row][col], translation in column 3) --------------------------------------------------
typedef struct M34 { f32 m[3][4]; } M34;


static void m34_mul(M34 *o, const M34 *a, const M34 *b)
{
    M34 r;
    for (u32 i = 0; i < 3; i++) {
        for (u32 j = 0; j < 4; j++) r.m[i][j] = a->m[i][0] * b->m[0][j] + a->m[i][1] * b->m[1][j] + a->m[i][2] * b->m[2][j];
        r.m[i][3] += a->m[i][3];
    }
    *o = r;
}
static void m34_point(f32 o[3], const M34 *a, const f32 p[3])
{
    f32 x = p[0], y = p[1], z = p[2];
    for (u32 i = 0; i < 3; i++) o[i] = a->m[i][0] * x + a->m[i][1] * y + a->m[i][2] * z + a->m[i][3];
}
static void m34_vec(f32 o[3], const M34 *a, const f32 p[3])
{
    f32 x = p[0], y = p[1], z = p[2];
    for (u32 i = 0; i < 3; i++) o[i] = a->m[i][0] * x + a->m[i][1] * y + a->m[i][2] * z;
}
// R = Rz Ry Rx (the library's MTX34MakeSRT / MakeRT), scaled per axis, translated.
static void m34_srt(M34 *o, const f32 s[3], const f32 r[3], const f32 t[3])
{
    f32 sx = sinf(r[0]), cx = cosf(r[0]), sy = sinf(r[1]), cy = cosf(r[1]), sz = sinf(r[2]), cz = cosf(r[2]);
    f32 R[3][3] = { { cy * cz, sx * sy * cz - cx * sz, cx * sy * cz + sx * sz },
                    { cy * sz, sx * sy * sz + cx * cz, cx * sy * sz - sx * cz },
                    { -sy, sx * cy, cx * cy } };
    for (u32 i = 0; i < 3; i++) {
        for (u32 j = 0; j < 3; j++) o->m[i][j] = R[i][j] * (s ? s[j] : 1.0F);
        o->m[i][3] = t[i];
    }
}
static bool m34_inverse(M34 *o, const M34 *a)
{
    const f32(*m)[4] = a->m;
    f32 c00 = m[1][1] * m[2][2] - m[1][2] * m[2][1], c01 = m[1][2] * m[2][0] - m[1][0] * m[2][2], c02 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
    f32 det = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
    if (fabsf(det) < 1e-20F) return false;
    f32 id = 1.0F / det;
    M34 r;
    r.m[0][0] = c00 * id, r.m[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * id, r.m[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * id;
    r.m[1][0] = c01 * id, r.m[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * id, r.m[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * id;
    r.m[2][0] = c02 * id, r.m[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * id, r.m[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * id;
    for (u32 i = 0; i < 3; i++) r.m[i][3] = -(r.m[i][0] * m[0][3] + r.m[i][1] * m[1][3] + r.m[i][2] * m[2][3]);
    *o = r;
    return true;
}
static f32 v3_len(const f32 v[3]) { return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
static bool v3_norm(f32 v[3])
{
    f32 l = v3_len(v);
    if (l <= 1e-12F) return false;
    v[0] /= l, v[1] /= l, v[2] /= l;
    return true;
}
static void v3_cross(f32 o[3], const f32 a[3], const f32 b[3])
{
    f32 r[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
    memcpy(o, r, sizeof r);
}
// The rotation taking unit `from` (0, 1, 0) onto `to` (the library's MakeVectorRotation), applied to v.
static void rotate_y_to(f32 v[3], const f32 to_in[3])
{
    f32 to[3] = { to_in[0], to_in[1], to_in[2] };
    if (!v3_norm(to)) return;
    f32 axis[3] = { to[2], 0.0F, -to[0] };   // (0, 1, 0) x to
    f32 c = to[1], s = v3_len(axis);
    if (s < 1e-6F) {
        if (c < 0.0F) v[0] = -v[0], v[1] = -v[1];   // the opposite direction: half a turn about z
        return;
    }
    axis[0] /= s, axis[2] /= s;
    f32 d = axis[0] * v[0] + axis[2] * v[2], cr[3];
    v3_cross(cr, axis, v);
    for (u32 i = 0; i < 3; i++) v[i] = v[i] * c + cr[i] * s + axis[i] * d * (1.0F - c);
}

// --- random numbers (ref: eft_Random.h: Random is sead's xorshift, PtclRandom a 32-bit LCG plus two shared vector tables) -----
typedef struct Xor { u32 x, y, z, w; } Xor;
static void xor_init(Xor *r, u32 seed)
{
    r->x = 0x6C078965u * (seed ^ (seed >> 30)) + 1;
    r->y = 0x6C078965u * (r->x ^ (r->x >> 30)) + 2;
    r->z = 0x6C078965u * (r->y ^ (r->y >> 30)) + 3;
    r->w = 0x6C078965u * (r->z ^ (r->z >> 30)) + 4;
}
static u32 xor_u32(Xor *r)
{
    u32 x = r->x ^ (r->x << 11);
    r->x = r->y, r->y = r->z, r->z = r->w;
    r->w = r->w ^ (r->w >> 19) ^ x ^ (x >> 8);
    return r->w;
}
static f32 xor_f32(Xor *r)
{
    u32 v = xor_u32(r) >> 9 | 0x3F800000u;
    f32 f;
    memcpy(&f, &v, 4);
    return f - 1.0F;
}

static f32 s_vec_tbl[512][3], s_norm_tbl[512][3];
static bool s_tbl_ready;
static void tables_init(void)
{
    if (s_tbl_ready) return;
    Xor r;
    xor_init(&r, 12345679);
    for (u32 i = 0; i < 512; i++) {
        for (u32 k = 0; k < 3; k++) s_vec_tbl[i][k] = xor_f32(&r) * 2.0F - 1.0F;
        for (u32 k = 0; k < 3; k++) s_norm_tbl[i][k] = xor_f32(&r) * 2.0F - 1.0F;
        v3_norm(s_norm_tbl[i]);
    }
    s_tbl_ready = true;
}

typedef struct Rnd { u16 vec, norm; u32 val; } Rnd;
static void rnd_init(Rnd *r, u32 seed) { r->vec = (u16)seed, r->norm = (u16)(seed >> 16), r->val = seed; }
static u32 rnd_u32(Rnd *r)
{
    u32 x = r->val;
    r->val = r->val * 0x41C64E6Du + 12345u;
    return x;
}
static s32 rnd_s32(Rnd *r, s32 max) { return (s32)(((u64)rnd_u32(r) * (u64)(u32)max) >> 32); }
static f32 rnd_f32(Rnd *r) { return (f32)rnd_u32(r) * (1.0F / 4294967296.0F); }
static f32 rnd_pm1(Rnd *r) { return rnd_f32(r) * 2.0F - 1.0F; }
static const f32 *rnd_vec(Rnd *r) { return s_vec_tbl[r->vec++ & 0x1FF]; }
static const f32 *rnd_norm(Rnd *r) { return s_norm_tbl[r->norm++ & 0x1FF]; }

// --- key-frame animations (ref: eft_Animation.cpp, eft_ResData.h KeyFrameAnim) ------------------------------------------------------
static f32 key_value(const u8 *anim, f32 frame, bool smooth_ok)
{
    u32 nk = be32(anim), interp = be32(anim + 4), loop = be32(anim + 12);
    const u8 *k = anim + 0x1C;
    if (nk <= 1) return nk ? bef(k + 4) : 0.0F;
    f32 first = bef(k), last = bef(k + (nk - 1) * 8), t = frame;
    if (loop && last > 0.0F) t = fmodf(frame, last);
    if (t <= first) return bef(k + 4);
    if (!loop && last <= t) return bef(k + (nk - 1) * 8 + 4);
    u32 i = 0;
    while (i + 1 < nk && t >= bef(k + (i + 1) * 8)) i++;
    u32 j = i + 1 < nk ? i + 1 : i;
    f32 t0 = bef(k + i * 8), t1 = bef(k + j * 8), v0 = bef(k + i * 8 + 4), v1 = bef(k + j * 8 + 4);
    if (t1 - t0 == 0.0F) return v0;
    f32 r = (t - t0) / (t1 - t0);
    if (smooth_ok && interp == 1) r = r * r * (3.0F - 2.0F * r);
    return v0 * (1.0F - r) + v1 * r;
}

// --- the running system ---------------------------------------------------------------------------------------------------
typedef struct Ptc {
    s32 next;                // the emitter's list (newest first), -1 end
    f32 counter;
    s32 counter_i, life;
    f32 rand_f;              // the momentum random
    u32 rand_u;
    f32 rand4[4];
    f32 pos[3], pos_diff[3], vel[3], wpos[3], wpos_diff[3], rot[3], ang_vel[3];
    f32 alpha[2], scale[2], color[2][3];
    f32 fluct_alpha, fluct_scale[2], stretch;
    f32 a_start_diff[2], a_end_diff[2];   // the alpha's per-frame steps (3 values over 4 keys)
    s32 a_time2[2], a_time3[2];
    f32 s_start_diff[2], s_end_diff[2];
    s32 s_time2, s_time3;
    f32 s_key[2][3], s_sec2, s_sec3;   // the scale's three keys (x the emit scale and random) and its sections in frames of the life
    M34 rt, srt;             // its own copy of the emitter's matrices (follow types other than SRT)
    struct Stripe *stripe;   // a stripe emitter's particle: the history of its positions (the ribbon)
} Ptc;

// A stripe particle's ring of slices (ref: eft_Particle.h PtclStripe, eft_EmitterComplex.cpp CalcStripe).
typedef struct Slice { f32 pos[3], dir[3], outer[3], scale; } Slice;
typedef struct Stripe {
    u32 cap, rear, front, count;
    s32 counter;
    f32 pos0[3], pos1[3], cdir[3];
    Slice q[];
} Stripe;

typedef struct Em {
    const u8 *d;
    u32 index;               // in its set
    bool alive, emitted, prev_set;
    s32 head;
    u32 nptc;
    s32 interval;
    f32 counter, counter2, emit_counter, lost_rate, lost_distance, fade_alpha;
    f32 hold_until;          // a held emitter (EF_HOLD) stays alive until this counter, its particles gone or not (0: not held)
    u32 prim_counter;
    Rnd rnd;
    f32 prev_pos[3], rot_random[3], trans_random[3];
    f32 anim[ANIM_EMITTER_MAX];
    const u8 *ptcl_anim[ANIM_PTCL_MAX];
    const u8 *used_anim[ANIM_EMITTER_MAX];
    u32 nused;
    bool has_srt_anim, has_rot_anim, has_trans_anim;
    M34 anim_rt, anim_srt, rt, srt;
} Em;

typedef struct Inst {
    u32 handle;
    const S4Eft *bank;
    u32 set, nem;
    Em *em;
    M34 rt, srt;
    f32 mscale[3], color[4];
    f32 color0[3];               // colour 0 of the emitters drawn texture x colour 0 (colour mode 1) alone (s4ptcl_set_color0)
    u8 color0_modes;             // the colour modes color0 reaches, bit m for mode m (2: mode 1 alone; s4ptcl_set_color0_modes)
    f32 color_sub[3];            // the set's colour on its subtractive emitters (blend 2) alone, in place of color (s4ptcl_set_color_sub)
    bool has_sub;
    s32 tint_em;                 // the emitter whose colours tint_rgb multiplies alone (-1: none; s4ptcl_set_emitter_color)
    f32 tint_rgb[3];
    f32 pscale;                  // the particle scale (EmitterSet::SetParticleScale): the particles' size alone, not the emission's
    f32 pscale_y;                // and its y alone (s4ptcl_set_particle_scale_y: a line's length, Sheik's grenade wire)
    bool fade;
    bool stop;                   // no calculation this frame (EmitterSet::SetStopCalc: the owner is in hitlag)
    f32 rate, racc;              // its speed (0: 1; the script's LAST_EFFECT_SET_RATE) and the frames owed
} Inst;

struct S4Ptcl {
    Inst *inst;
    u32 ninst, capinst, next_handle;
    Ptc *ptc;
    u32 capptc;
    s32 free_ptc;
    u32 live_ptc, skipped_stripes, skipped_children;
};

S4Ptcl *s4ptcl_create(void)
{
    tables_init();
    S4Ptcl *p = calloc(1, sizeof *p);
    p->free_ptc = -1, p->next_handle = 1;
    return p;
}

void s4ptcl_clear(S4Ptcl *p)
{
    for (u32 i = 0; i < p->ninst; i++) free(p->inst[i].em);
    p->ninst = 0, p->live_ptc = 0, p->free_ptc = -1;
    for (u32 i = 0; i < p->capptc; i++) p->ptc[i].next = p->free_ptc, p->free_ptc = (s32)i;
}

void s4ptcl_destroy(S4Ptcl *p)
{
    if (!p) return;
    s4ptcl_clear(p);
    free(p->inst);
    free(p->ptc);
    free(p);
}

static s32 ptc_alloc(S4Ptcl *p)
{
    if (p->free_ptc < 0) {
        if (p->capptc >= 65536) return -1;
        u32 nc = p->capptc ? p->capptc * 2 : 256;
        p->ptc = realloc(p->ptc, nc * sizeof *p->ptc);
        for (u32 i = nc; i-- > p->capptc;) p->ptc[i].next = p->free_ptc, p->free_ptc = (s32)i;
        p->capptc = nc;
    }
    s32 i = p->free_ptc;
    p->free_ptc = p->ptc[i].next;
    memset(&p->ptc[i], 0, sizeof p->ptc[i]);
    p->live_ptc++;
    return i;
}

static void ptc_free(S4Ptcl *p, s32 i)
{
    free(p->ptc[i].stripe);
    p->ptc[i].stripe = NULL;
    p->ptc[i].next = p->free_ptc, p->free_ptc = i;
    p->live_ptc--;
}

static Inst *inst_find(const S4Ptcl *p, u32 h)
{
    for (u32 i = 0; p && h && i < p->ninst; i++)
        if (p->inst[i].handle == h) return &p->inst[i];
    return NULL;
}

// The set's matrix: SRT as given, RT with the axes' lengths taken out; the lengths scale the particles (ref: eft_EmitterSet.cpp SetMtx).
static void inst_matrix(Inst *in, const Mat43 *m)
{
    for (u32 i = 0; i < 3; i++) {
        for (u32 j = 0; j < 3; j++) in->srt.m[i][j] = m->m[j][i];
        in->srt.m[i][3] = m->m[3][i];
    }
    in->rt = in->srt;
    for (u32 j = 0; j < 3; j++) {
        f32 col[3] = { in->srt.m[0][j], in->srt.m[1][j], in->srt.m[2][j] };
        f32 l = v3_len(col);
        in->mscale[j] = l * in->pscale * (j == 1 ? in->pscale_y : 1.0F);
        if (l > 0.0F)
            for (u32 i = 0; i < 3; i++) in->rt.m[i][j] /= l;
    }
}

// The emitter's own placement from its record and this emission's randoms (ref: EmitterInstance::UpdateEmitterInfoByEmit).
static void em_place(Em *e, const Inst *in)
{
    const u8 *d = e->d;
    f32 s[3], r[3], t[3], rr[3], tr[3];
    bev3(d + E_SCALE, s), bev3(d + E_ROTATE, r), bev3(d + E_TRANSLATE, t), bev3(d + E_ROTATE_RANDOM, rr), bev3(d + E_TRANSLATE_RANDOM, tr);
    for (u32 i = 0; i < 3; i++) e->rot_random[i] = e->has_rot_anim ? 0.0F : rnd_pm1(&e->rnd) * rr[i];
    for (u32 i = 0; i < 3; i++) e->trans_random[i] = e->has_trans_anim ? 0.0F : rnd_pm1(&e->rnd) * tr[i];
    for (u32 i = 0; i < 3; i++) r[i] += e->rot_random[i], t[i] += e->trans_random[i];
    m34_srt(&e->anim_srt, s, r, t);
    m34_srt(&e->anim_rt, NULL, r, t);
    m34_mul(&e->rt, &in->rt, &e->anim_rt);
    m34_mul(&e->srt, &in->srt, &e->anim_srt);
}

static void em_init(Em *e, const S4Eft *b, const Inst *in, const u8 *d, u32 index, u32 set_seed, Xor *global)
{
    memset(e, 0, sizeof *e);
    e->d = d, e->index = index, e->alive = true, e->head = -1;
    s32 end = bes(d + E_END), life = bes(d + E_LIFE);
    if ((be32(d + E_FLAGS) & EF_HOLD) && end != 0x7FFFFFFF && life != 0x7FFFFFFF)
        e->hold_until = (f32)(end - 1 + life + EF_HOLD_EXTRA);   // (the emission window's last tick + the full life)
    // ref: System::InitializeEmitter: the record's seed, the set's (0xFFFFFFFF) or a fresh one (0)
    u32 seed = be32(d + E_SEED);
    rnd_init(&e->rnd, seed == 0xFFFFFFFFu ? set_seed : seed == 0 ? xor_u32(global) : seed);
    // ref: EmitterInstance::Init
    e->interval = bes(d + E_INTERVAL) - rnd_s32(&e->rnd, bes(d + E_INTERVAL_RANDOM));
    (void)rnd_f32(&e->rnd);
    e->fade_alpha = 1.0F;
    u32 aoff = be32(d + E_ANIM_OFF), asize = be32(d + E_ANIM_SIZE);
    if (asize >= 8 && (u64)aoff + asize <= b->anim_n) {
        const u8 *arr = b->d + b->anim + aoff, *end = arr + asize, *a = arr + 8;
        u32 na = be32(arr + 4);
        for (u32 i = 0; i < na && a + 0x1C <= end; i++) {
            u32 nk = be32(a), idx = be32(a + 8), next = be32(a + 0x18);
            if (a + 0x1C + (u64)nk * 8 > end) break;
            if (idx < ANIM_EMITTER_MAX) {
                e->used_anim[e->nused++] = a;
                if (idx == 8) e->has_trans_anim = true;
                if (idx == 5) e->has_rot_anim = true;
                if (idx == 8 || idx == 5 || idx == 2) e->has_srt_anim = true;
            } else if (idx >= ANIM_PTCL0 && idx < ANIM_PTCL0 + ANIM_PTCL_MAX) e->ptcl_anim[idx - ANIM_PTCL0] = a;
            if (!next) break;
            a += next;
        }
    }
    // ref: EmitterInstance::UpdateResInfo: the animated values' rest values
    f32 c0[4], c1[4], sh[3], s[3], r[3], t[3];
    for (u32 i = 0; i < 4; i++) c0[i] = bef(d + E_COLOR0 + i * 4), c1[i] = bef(d + E_COLOR1 + i * 4);
    bev3(d + E_SHAPE_SCALE, sh), bev3(d + E_SCALE, s), bev3(d + E_ROTATE, r), bev3(d + E_TRANSLATE, t);
    e->anim[0] = bef(d + E_RATE), e->anim[1] = (f32)bes(d + E_LIFE), e->anim[15] = bef(d + E_ALL_DIR_VEL), e->anim[16] = bef(d + E_DIR_VEL);
    e->anim[14] = bef(d + E_ALPHA);
    for (u32 i = 0; i < 3; i++) {
        e->anim[11 + i] = c0[i], e->anim[19 + i] = c1[i], e->anim[22 + i] = sh[i];
        e->anim[2 + i] = s[i], e->anim[5 + i] = r[i], e->anim[8 + i] = t[i];
    }
    e->anim[17] = e->anim[18] = e->anim[25] = e->anim[26] = 1.0F;
    em_place(e, in);
    for (u32 i = 0; i < 3; i++) e->prev_pos[i] = in->rt.m[i][3];
}

u32 s4ptcl_spawn(S4Ptcl *p, const S4Eft *bank, u32 set, const Mat43 *m, u32 seed)
{
    if (!p || !bank || set >= bank->nsets) return 0;
    u32 ne = s4eft_set_nemitters(bank, set);
    if (!ne || ne > 64) return 0;
    if (p->ninst == p->capinst) {
        p->capinst = p->capinst ? p->capinst * 2 : 32;
        p->inst = realloc(p->inst, p->capinst * sizeof *p->inst);
    }
    Inst *in = &p->inst[p->ninst++];
    memset(in, 0, sizeof *in);
    in->handle = p->next_handle++, in->bank = bank, in->set = set, in->nem = ne;
    if (!p->next_handle) p->next_handle = 1;
    in->color[0] = in->color[1] = in->color[2] = in->color[3] = 1.0F;
    in->color0[0] = in->color0[1] = in->color0[2] = 1.0F, in->color0_modes = 2u;
    in->tint_em = -1;
    in->pscale = 1.0F, in->pscale_y = 1.0F;
    inst_matrix(in, m);
    in->em = calloc(ne, sizeof *in->em);
    // ref: System::CreateEmitterSetID: one seed for the set from the global generator, the emitters made last to first
    Xor g;
    xor_init(&g, seed);
    u32 set_seed = xor_u32(&g);
    for (u32 i = ne; i-- > 0;) {
        const u8 *d = emitter_rec(bank, set, i);
        em_init(&in->em[i], bank, in, d, i, set_seed, &g);
    }
    return in->handle;
}

bool s4ptcl_alive(const S4Ptcl *p, u32 h) { return inst_find(p, h) != NULL; }
void s4ptcl_set_matrix(S4Ptcl *p, u32 h, const Mat43 *m)
{
    Inst *in = inst_find(p, h);
    if (in) inst_matrix(in, m);
}
void s4ptcl_set_particle_scale(S4Ptcl *p, u32 h, f32 s)
{
    Inst *in = inst_find(p, h);
    if (!in || s <= 0.0F) return;
    for (u32 j = 0; j < 3; j++) in->mscale[j] *= s / in->pscale;
    in->pscale = s;
}
void s4ptcl_set_particle_scale_y(S4Ptcl *p, u32 h, f32 s)
{
    Inst *in = inst_find(p, h);
    if (!in || s <= 0.0F) return;
    in->mscale[1] *= s / in->pscale_y;
    in->pscale_y = s;
}
void s4ptcl_set_color(S4Ptcl *p, u32 h, const f32 rgba[4])
{
    Inst *in = inst_find(p, h);
    if (in) memcpy(in->color, rgba, sizeof in->color);
}
void s4ptcl_set_color_sub(S4Ptcl *p, u32 h, const f32 rgb[3])
{
    Inst *in = inst_find(p, h);
    if (in) memcpy(in->color_sub, rgb, sizeof in->color_sub), in->has_sub = true;
}
void s4ptcl_set_emitter_color(S4Ptcl *p, u32 h, u32 emitter, const f32 rgb[3])
{
    Inst *in = inst_find(p, h);
    if (in) in->tint_em = (s32)emitter, memcpy(in->tint_rgb, rgb, sizeof in->tint_rgb);
}
void s4ptcl_set_color0(S4Ptcl *p, u32 h, const f32 rgba[4])
{
    Inst *in = inst_find(p, h);
    if (in) memcpy(in->color0, rgba, sizeof in->color0);
}
void s4ptcl_set_color0_modes(S4Ptcl *p, u32 h, u8 modes)
{
    Inst *in = inst_find(p, h);
    if (in) in->color0_modes = modes;
}
void s4ptcl_set_stop(S4Ptcl *p, u32 h, bool stop)
{
    Inst *in = inst_find(p, h);
    if (in) in->stop = stop;
}
void s4ptcl_set_rate(S4Ptcl *p, u32 h, f32 rate)
{
    Inst *in = inst_find(p, h);
    if (in) in->rate = rate > 0.0F && rate != 1.0F ? rate : 0.0F, in->racc = 0.0F;
}
bool s4ptcl_endless(const S4Ptcl *p, u32 h)
{
    const Inst *in = inst_find(p, h);
    for (u32 i = 0; in && i < in->nem; i++)
        if (in->em[i].alive && bes(in->em[i].d + E_END) == 0x7FFFFFFF) return true;
    return false;
}

void s4ptcl_fade(S4Ptcl *p, u32 h)
{
    Inst *in = inst_find(p, h);
    if (in) in->fade = true;
}

static void em_kill(S4Ptcl *p, Em *e)
{
    for (s32 i = e->head; i >= 0;) {
        s32 n = p->ptc[i].next;
        ptc_free(p, i);
        i = n;
    }
    e->head = -1, e->nptc = 0, e->alive = false;
}

static void inst_remove(S4Ptcl *p, Inst *in)
{
    for (u32 i = 0; i < in->nem; i++) em_kill(p, &in->em[i]);
    free(in->em);
    u32 k = (u32)(in - p->inst);
    memmove(in, in + 1, (p->ninst - k - 1) * sizeof *in);
    p->ninst--;
}

void s4ptcl_kill(S4Ptcl *p, u32 h)
{
    Inst *in = inst_find(p, h);
    if (in) inst_remove(p, in);
}

// --- emission ----------------------------------------------------------------------------------------------------------
// The 3-value / 4-key alpha: the value before the first step and the two per-frame steps (ref: _initialize3v4kAnim).
static f32 alpha_init(Ptc *q, u32 k, const u8 *key, s32 life)
{
    f32 start = bef(key), sd = bef(key + 4), ed = bef(key + 8), t2 = bef(key + 12), t3 = bef(key + 16);
    q->a_time2[k] = (s32)(t2 * (f32)life), q->a_time3[k] = (s32)(t3 * (f32)life);
    q->a_start_diff[k] = q->a_time2[k] == 0 ? 0.0F : sd / (f32)q->a_time2[k];
    q->a_end_diff[k] = t3 == 100.0F || life == q->a_time3[k] ? 0.0F : ed / (f32)(life - q->a_time3[k]);
    return start - q->a_start_diff[k];
}

// What every emission shape ends with (ref: EMIT_LOOP_FUNCTION_END and EmitterCalc::EmitCommon). pos and vel are the shape's.
static void emit_common(S4Ptcl *p, const Inst *in, Em *e, const f32 pos[3], const f32 vel_in[3])
{
    const u8 *d = e->d;
    Rnd *r = &e->rnd;
    s32 qi = ptc_alloc(p);
    if (qi < 0) return;
    Ptc *q = &p->ptc[qi];
    f32 vel[3] = { vel_in[0], vel_in[1], vel_in[2] };
    memcpy(q->pos, pos, sizeof q->pos);
    f32 ydv = bef(d + E_Y_DIFFUSION_VEL);
    if (ydv != 0.0F) {
        f32 xz[3] = { q->pos[0], 0.0F, q->pos[2] };
        if (xz[0] * xz[0] + xz[2] * xz[2] <= 1e-37F) xz[0] = rnd_pm1(r), xz[2] = rnd_pm1(r);
        if (v3_norm(xz)) vel[0] += xz[0] * ydv, vel[2] += xz[2] * ydv;
    }
    q->rand_u = rnd_u32(r);
    q->rand_f = 1.0F - bef(d + E_MOMENTUM_RANDOM) * rnd_pm1(r);
    for (u32 i = 0; i < 4; i++) q->rand4[i] = rnd_f32(r);
    q->fluct_alpha = q->fluct_scale[0] = q->fluct_scale[1] = 1.0F;
    s32 life = bes(d + E_LIFE);
    q->life = life == 0x7FFFFFFF ? life : (s32)(e->anim[1] - (f32)rnd_s32(r, bes(d + E_LIFE_RANDOM)));
    f32 mag_random = 1.0F - rnd_f32(r) * bef(d + E_DIR_VEL_RANDOM);
    f32 mag = e->anim[16];
    u32 follow = be32(d + E_FOLLOW);
    q->rt = e->rt, q->srt = e->srt;
    f32 pr = bef(d + E_POS_RANDOM);
    if (pr != 0.0F) {
        const f32 *n = rnd_norm(r);
        for (u32 i = 0; i < 3; i++) q->pos[i] += n[i] * pr;
    }
    f32 dir[3], disp = bef(d + E_DISPERSION);
    bev3(d + E_DIR, dir);
    if (disp == 0.0F) {
        for (u32 i = 0; i < 3; i++) vel[i] = (vel[i] + dir[i] * mag) * mag_random;
    } else {
        f32 lim = 1.0F - disp / 90.0F, ang = rnd_f32(r) * 2.0F * 3.14159265F;
        f32 y = rnd_f32(r) * (1.0F - lim) + lim, a = 1.0F - y * y;
        a = a <= 0.0F ? 0.0F : sqrtf(a);
        f32 n[3] = { a * cosf(ang), y, a * sinf(ang) };
        rotate_y_to(n, dir);
        for (u32 i = 0; i < 3; i++) vel[i] = (vel[i] + n[i] * mag) * mag_random;
    }
    const f32 *rv = rnd_vec(r);
    f32 dv[3];
    bev3(d + E_DIFFUSION_VEL, dv);
    for (u32 i = 0; i < 3; i++) vel[i] += rv[i] * dv[i];
    f32 inherit = bef(d + E_VEL_INHERIT);
    if (inherit != 0.0F) {
        M34 inv;
        if (m34_inverse(&inv, follow == FOLLOW_SRT ? &e->srt : &q->srt)) {
            f32 cur[3] = { e->rt.m[0][3], e->rt.m[1][3], e->rt.m[2][3] }, lc[3], lp[3];
            m34_point(lc, &inv, cur);
            m34_point(lp, &inv, e->prev_pos);
            for (u32 i = 0; i < 3; i++) {
                f32 df = (lc[i] - lp[i]) * inherit;
                vel[i] += df, q->pos[i] -= df;
            }
        }
    }
    memcpy(q->vel, vel, sizeof vel);
    if (vel[0] != 0.0F || vel[1] != 0.0F || vel[2] != 0.0F) memcpy(q->pos_diff, vel, sizeof vel);
    else q->pos_diff[1] = 0.0001F;
    // scale
    {   // a stripe emitter's particle keeps its positions (ref: EmitterCalc::EmitSphere ... AllocAndConnectStripe)
        StripeD sd;
        if (be32(d + E_VTX_MODE) == VTX_STRIPE && stripe_data(d, &sd)) {
            u32 cap = sd.history < 2 ? 2 : sd.history > 64 ? 64 : sd.history;
            q->stripe = calloc(1, sizeof(Stripe) + cap * sizeof(Slice));
            if (q->stripe) q->stripe->cap = cap;
        }
    }
    s32 lifespan = q->life - 1;
    f32 sr[2] = { bef(d + E_SCALE_RANDOM), bef(d + E_SCALE_RANDOM + 4) }, srn[2];
    if (sr[0] != sr[1]) srn[0] = 1.0F - sr[0] * rnd_f32(r), srn[1] = 1.0F - sr[1] * rnd_f32(r);
    else srn[0] = srn[1] = 1.0F - sr[0] * rnd_f32(r);
    srn[0] *= e->anim[17], srn[1] *= e->anim[18];
    for (u32 k = 0; k < 2; k++) {
        f32 es = bef(d + E_EMIT_SCALE + k * 4), st = bef(d + E_SCALE_START + k * 4), sd = bef(d + E_SCALE_START_DIFF + k * 4),
            ed = bef(d + E_SCALE_END_DIFF + k * 4);
        if (lifespan <= 0) {
            q->s_time2 = -1, q->s_time3 = 0x7FFFFFFF;
            q->scale[k] = st * srn[k] * es;
        } else {
            q->s_time2 = bes(d + E_SCALE_TIME2) * lifespan / 100, q->s_time3 = bes(d + E_SCALE_TIME3) * lifespan / 100;
            f32 sdf = q->s_time2 == 0 ? 0.0F : sd / (f32)q->s_time2;
            f32 edf = q->s_time3 == lifespan ? 0.0F : ed / (f32)(lifespan - q->s_time3);
            q->s_start_diff[k] = sdf * es * srn[k], q->s_end_diff[k] = edf * es * srn[k];
            q->scale[k] = (st - sdf) * es * srn[k];
        }
        q->s_key[k][0] = st * es * srn[k], q->s_key[k][1] = (st + sd) * es * srn[k], q->s_key[k][2] = (st + sd + ed) * es * srn[k];
    }
    q->s_sec2 = (f32)bes(d + E_SCALE_TIME2) * (f32)q->life / 100.0F, q->s_sec3 = (f32)bes(d + E_SCALE_TIME3) * (f32)q->life / 100.0F;
    for (u32 k = 0; k < 2; k++) {
        const u8 *key = d + E_ALPHA_KEYS + k * 0x14;
        u32 src = be32(d + E_ALPHA_SRC + k * 4);
        q->alpha[k] = src == 1 ? alpha_init(q, k, key, lifespan) : bef(key) + bef(key + 4);
    }
    f32 rot[3], rotr[3], av[3], avr[3];
    bev3(d + E_PTCL_ROTATE, rot), bev3(d + E_PTCL_ROTATE_RANDOM, rotr), bev3(d + E_ANG_VEL, av), bev3(d + E_ANG_VEL_RANDOM, avr);
    for (u32 i = 0; i < 3; i++) q->rot[i] = rot[i] + rnd_f32(r) * rotr[i];
    for (u32 i = 0; i < 3; i++) q->ang_vel[i] = av[i] + rnd_f32(r) * avr[i];
    for (u32 i = 0; i < 3; i++)
        if (d[E_ROT_DIR_RANDOM + i] && rnd_f32(r) > 0.5F) q->vel[i] = -q->vel[i], q->ang_vel[i] = -q->ang_vel[i];
    for (u32 k = 0; k < 2; k++) {
        u32 ci = be32(d + E_COLOR_SRC + k * 4) == 1 ? (u32)(q->rand4[0] * (f32)be32(d + E_COLOR_REPEAT + k * 4)) & 7 : 0;
        bev3(d + E_COLOR_TBL + k * 0x80 + ci * 0x10, q->color[k]);
    }
    q->next = e->head, e->head = qi, e->nptc++;
    (void)in;
}

static void emit_shape(S4Ptcl *p, const Inst *in, Em *e)
{
    const u8 *d = e->d;
    Rnd *r = &e->rnd;
    // ref: EMIT_FUNCTION_START (eft_EmitterVolume.hpp): the emission count from the rate and its random part
    f32 rate_random = (f32)bes(d + E_RATE_RANDOM) / 100.0F * rnd_f32(r) * e->anim[0];
    f32 rate = e->anim[0] - rate_random;
    e->lost_rate += rate;
    if ((s32)e->counter == 0 && e->lost_rate < 1.0F && rate != 0.0F) e->lost_rate = 1.0F;
    s32 n = (s32)floorf(e->lost_rate);
    if (d[E_SAME_DISTANCE]) n = 1;
    e->lost_rate -= (f32)n;
    if (n <= 0) return;
    if (n > 4096) n = 4096;
    f32 vm = e->anim[15];
    f32 vs[3];
    bev3(d + E_VOLUME_SCALE, vs);
    f32 sx = vs[0] * e->anim[22], sy = vs[1] * e->anim[23], sz = vs[2] * e->anim[24];
    f32 szc = vs[2] * e->anim[23];   // (the circle shapes scale z by the y animation value: ref CalcEmitCircle)
    f32 arc_len = bef(d + E_ARC_LENGTH), arc_start = bef(d + E_ARC_START), fill = bef(d + E_FILL_RATIO);
    u32 fn = be32(d + E_EMIT_FN);
    bool lat = d[E_SPHERE_LATITUDE_ON] != 0;
    const f32 twopi = 6.2831853F;
    if (fn == 1 || fn == 2 || fn == 3 || fn == 8 || fn == 9 || ((fn == 4 || fn == 5 || fn == 6 || fn == 7) && !lat)) {
        if (d[E_ARC_START_RANDOM]) arc_start = rnd_f32(r) * twopi;
    } else if (fn == 4 || fn == 5 || fn == 6 || fn == 7) arc_len = 0.0F, arc_start = 0.0F;
    f32 unit = 0.0F, ang_k = arc_start, line_pos = 0.0F, line_unit = 0.0F;
    if (fn == 2 && n > 1) unit = arc_len == twopi ? arc_len / (f32)n : arc_len / (f32)(n - 1);
    if (fn == 13) line_pos = n == 1 ? 0.5F : 0.0F, line_unit = n == 1 ? 0.0F : 1.0F / (f32)(n - 1);
    f32 center = bef(d + E_LINE_CENTER) * sz;
    for (s32 i = 0; i < n; i++) {
        f32 pos[3] = { 0, 0, 0 }, vel[3] = { 0, 0, 0 };
        switch (fn) {
        default:
        case 0: {   // a point
            const f32 *nv = rnd_norm(r);
            for (u32 k = 0; k < 3; k++) vel[k] = nv[k] * vm;
            break;
        }
        case 1: case 2: case 3: case 8: case 9: {   // circle, evenly divided circle, disc, cylinder, filled cylinder
            f32 ang;
            if (fn == 2) {
                ang = ang_k;
                f32 ar = bef(d + E_ARC_RANDOM);
                if (ar != 0.0F) ang += rnd_pm1(r) * ar / 180.0F * 3.14159265F;
                ang_k += unit;
            } else ang = rnd_f32(r) * arc_len + arc_start;
            f32 s = sinf(ang), c = cosf(ang), a = 1.0F;
            if (fn == 3 || fn == 9) {
                f32 v0 = rnd_f32(r), v1 = 1.0F - fill;
                a = v0 + v1 * v1 * (1.0F - v0);
                a = a <= 0.0F ? 0.0F : sqrtf(a);
            }
            bool cyl = fn == 8 || fn == 9;
            pos[0] = a * s * sx, pos[2] = a * c * (cyl ? sz : szc);
            if (cyl) pos[1] = rnd_pm1(r) * sy;
            f32 va = fn == 3 ? a : 1.0F;
            vel[0] = va * s * vm, vel[2] = va * c * vm;
            break;
        }
        case 4: case 5: case 6: case 7: {   // sphere (5 / 6, the evenly divided ones, are played as random spheres), filled sphere
            f32 ang = lat ? rnd_f32(r) * twopi : rnd_f32(r) * arc_len + arc_start;
            f32 s = sinf(ang), c = cosf(ang);
            f32 y = lat ? 1.0F - (1.0F - cosf(bef(d + E_LATITUDE))) * rnd_f32(r) : rnd_pm1(r);
            f32 a = 1.0F - y * y, ext = 1.0F;
            a = a <= 0.0F ? 0.0F : sqrtf(a);
            if (fn == 7) {
                ext = rnd_f32(r);
                ext = ext <= 0.0F ? 0.0F : sqrtf(ext);
                ext = ext * fill + 1.0F - fill;
            }
            f32 nv[3] = { a * s, y, a * c }, ld[3];
            bev3(d + E_LATITUDE_DIR, ld);
            if (lat && (ld[0] != 0.0F || ld[1] != 1.0F || ld[2] != 0.0F)) rotate_y_to(nv, ld);
            pos[0] = nv[0] * sx * ext, pos[1] = nv[1] * sy * ext, pos[2] = nv[2] * sz * ext;
            for (u32 k = 0; k < 3; k++) vel[k] = nv[k] * vm;
            break;
        }
        case 10: case 14: {   // box surface, rectangle outline
            u32 v0 = rnd_u32(r), v1 = rnd_u32(r);
            f32 rx = rnd_pm1(r), ry = fn == 10 ? rnd_pm1(r) : 0.0F, rz = rnd_pm1(r);
            bool pl = v1 < 0x7FFFFFFFu;
            if (fn == 10) {
                if (v0 < 0x55555555u) pos[0] = sx * rx, pos[1] = sy * ry, pos[2] = pl ? sz : -sz;
                else if (v0 < 0xAAAAAAAAu) pos[0] = sx * rx, pos[1] = pl ? sy : -sy, pos[2] = sz * rz;
                else pos[0] = pl ? sx : -sx, pos[1] = sy * ry, pos[2] = sz * rz;
            } else if (v0 < 0x7FFFFFFFu) pos[0] = sx * rx, pos[2] = pl ? sz : -sz;
            else pos[0] = pl ? sx : -sx, pos[2] = sz * rz;
            f32 nv[3] = { pos[0], pos[1], pos[2] };
            if (v3_norm(nv))
                for (u32 k = 0; k < 3; k++) vel[k] = nv[k] * vm;
            if (fn == 14) vel[1] = 0.0F;
            break;
        }
        case 11: {   // filled box
            f32 v0 = 1.0F - fill;
            if (v0 == 1.0F) v0 = 0.999F;
            if (v0 == 0.0F) pos[0] = sx * rnd_pm1(r), pos[1] = sy * rnd_pm1(r), pos[2] = sz * rnd_pm1(r);
            else {
                f32 v1 = rnd_f32(r), v2 = 1.0F - v0, v3 = v2 * v0;
                v1 *= 1.0F - v0 * v0 * v0;
                if (v1 < v2) pos[0] = rnd_f32(r), pos[1] = rnd_f32(r) * v2 + v0, pos[2] = rnd_f32(r);
                else if (v1 < v2 + v3) pos[0] = rnd_f32(r) * v2 + v0, pos[1] = rnd_f32(r) * v0, pos[2] = rnd_f32(r);
                else pos[0] = rnd_f32(r) * v0, pos[1] = rnd_f32(r) * v0, pos[2] = rnd_f32(r) * v2 + v0;
                for (u32 k = 0; k < 3; k++)
                    if (rnd_f32(r) < 0.5F) pos[k] = -pos[k];
                pos[0] *= sx, pos[1] *= sy, pos[2] *= sz;
            }
            f32 nv[3] = { pos[0], pos[1], pos[2] };
            if (v3_norm(nv))
                for (u32 k = 0; k < 3; k++) vel[k] = nv[k] * vm;
            break;
        }
        case 12: pos[2] = rnd_f32(r) * sz - (sz + center) / 2.0F, vel[2] = vm; break;   // a line
        case 13: pos[2] = line_pos * sz - (sz + center) / 2.0F, vel[2] = vm, line_pos += line_unit; break;
        }
        emit_common(p, in, e, pos, vel);
    }
    e->emitted = true;
}

// Evenly spaced emission along the emitter's path (ref: EmitterSimpleCalc::EmitSameDistance).
// A same-distance emitter that has not moved past its threshold (or at all) emits by its rate, as the others do: the whirlwinds'
// PtcCommonWhirlwind (min distance 0) is placed and still, yet its slot lives its emission window (0 .. 12) + its life (18), 29 .. 31
// ticks in the FX sweep, where one particle would have lived 18. Tier 4 (claim sm4sh.fx.same-dist-still), not read in the library.
static bool same_dist_still(const Em *e)
{
    if (!e->prev_set) return false;
    f32 mv[3];
    for (u32 i = 0; i < 3; i++) mv[i] = e->prev_pos[i] - e->rt.m[i][3];
    f32 moved = v3_len(mv);
    return moved == 0.0F || moved < bef(e->d + E_SAME_DIST_THRESHOLD);
}

static void emit_same_distance(S4Ptcl *p, const Inst *in, Em *e)
{
    const u8 *d = e->d;
    if (!e->prev_set) {
        emit_shape(p, in, e);
        return;
    }
    f32 cur[3] = { e->rt.m[0][3], e->rt.m[1][3], e->rt.m[2][3] }, mv[3];
    for (u32 i = 0; i < 3; i++) mv[i] = e->prev_pos[i] - cur[i];
    f32 moved = v3_len(mv), mn = bef(d + E_SAME_DIST_MIN), mx = bef(d + E_SAME_DIST_MAX), unit = bef(d + E_SAME_DIST_UNIT);
    if (moved < bef(d + E_SAME_DIST_THRESHOLD) || moved == 0.0F) moved = mn;
    else if (moved < mn) moved = mn;
    else if (mx < moved) moved = mx;
    f32 remain = e->lost_distance + moved;
    s32 n = unit != 0.0F ? (s32)(remain / unit) : 0;
    if (n > 256) n = 256;
    for (s32 i = 0; i < n; i++) {
        remain -= unit;
        f32 k = moved != 0.0F ? remain / moved : 0.0F;
        for (u32 a = 0; a < 3; a++) e->rt.m[a][3] = e->srt.m[a][3] = cur[a] * (1.0F - k) + e->prev_pos[a] * k;
        emit_shape(p, in, e);
        for (u32 a = 0; a < 3; a++) e->rt.m[a][3] = e->srt.m[a][3] = cur[a];
    }
    e->lost_distance = remain;
}

// One frame of an emitter: its animations, its matrices, its fade, its emission (ref: EmitterSimpleCalc::CalcEmitter, speed 1).
static void em_step(S4Ptcl *p, Inst *in, Em *e)
{
    const u8 *d = e->d;
    for (u32 i = 0; i < e->nused; i++) {
        const u8 *a = e->used_anim[i];
        e->anim[be32(a + 8)] = key_value(a, e->counter, true);
    }
    if (e->has_srt_anim) {
        m34_srt(&e->anim_srt, &e->anim[2], &e->anim[5], &e->anim[8]);
        m34_srt(&e->anim_rt, NULL, &e->anim[5], &e->anim[8]);
    }
    m34_mul(&e->rt, &in->rt, &e->anim_rt);
    m34_mul(&e->srt, &in->srt, &e->anim_srt);
    if (e->counter == 0.0F)
        for (u32 i = 0; i < 3; i++) e->prev_pos[i] = e->rt.m[i][3];
    bool emit = true;
    f32 fstep = bef(d + E_FADE_STEP);
    if (in->fade) {
        emit = !d[E_NO_EMIT_AT_FADE];
        e->fade_alpha -= fstep;
        if (e->fade_alpha <= 0.0F) {
            em_kill(p, e);
            return;
        }
    } else {
        e->fade_alpha += fstep;
        if (e->fade_alpha > 1.0F) e->fade_alpha = 1.0F;
    }
    s32 time = (s32)e->counter, end = bes(d + E_END), start = bes(d + E_START);
    f32 interval = (f32)e->interval;
    if ((time < end || (e->counter - 1.0F < (f32)end && !e->emitted)) && emit) {
        if (time >= start) {
            bool skip = false;
            if (!e->emitted) {
                emit_shape(p, in, e);
                if (interval == 0.0F) skip = true;
            }
            if (!skip && (!d[E_SAME_DISTANCE] || same_dist_still(e))) {
                s32 n = 1;
                if ((s32)interval != 0) {
                    if ((f32)(s32)e->emit_counter >= interval) n = 1, e->emit_counter = 0.0F;
                    else n = 0, e->emit_counter += 1.0F;
                }
                if (n) emit_shape(p, in, e);
                e->interval = bes(d + E_INTERVAL) + rnd_s32(&e->rnd, bes(d + E_INTERVAL_RANDOM));
                if (n && d[E_UPDATE_BY_EMIT]) em_place(e, in);
            } else if (!skip) emit_same_distance(p, in, e);
        }
    } else if (e->head < 0 && !(e->counter < e->hold_until)) {
        // (a fading set ends with its particles, and a held emitter still at its hold: the game's slot of a held set faded at a
        // status change lives the hold out, Zelda's grab sets 28 through Catch -> CatchPull -> Throw, Kirby's jump smoke 43 through
        // Jump -> AttackAir; ours cut the hold at the fade, 17 and 26; claim sm4sh.fx.fade-hold)
        e->alive = false;
        return;
    }
    e->prev_set = true;
    for (u32 i = 0; i < 3; i++) e->prev_pos[i] = e->rt.m[i][3];
    e->counter2 = e->counter;
    e->counter += 1.0F;
}

// --- particles ------------------------------------------------------------------------------------------------------------
// A per-particle key animation's clock, 0..100 over the life or its own loop (ref: _calcParticleAnimTime).
static f32 ptcl_anim_time(const u8 *a, const Ptc *q, u32 idx)
{
    u32 loop = be32(a + 12), len = be32(a + 16);
    f32 t = loop && len ? (f32)(q->counter_i % (s32)(len + 1)) * 100.0F / (f32)len + (q->counter - (f32)q->counter_i)
                        : q->life > 0 ? 100.0F * q->counter / (f32)q->life : 0.0F;
    if (be32(a + 20)) {
        u32 uid = idx >= 0x26 && idx <= 0x2B ? 0x29 : idx == 0x2F ? 0x2E : idx;
        t += (f32)(q->rand_u * uid) * (1.0F / 4294967296.0F) * 100.0F;
        if (t > 100.0F) t -= 100.0F;
    }
    return t;
}

// The colour over life from the 8-entry table at three keys (ref: ColorAnim_4k3v).
static void color_3v4k(const u8 *d, u32 k, Ptc *q)
{
    s32 rep = bes(d + E_COLOR_REPEAT + k * 4), period = rep > 0 ? q->life / rep : q->life;
    if (period <= 0) period = q->life > 0 ? q->life : 1;
    s32 c = q->counter_i;
    if (be32(d + E_COLOR_RANDOM_START + k * 4)) c += (s32)(q->rand_u >> 6);
    c %= period;
    s32 t2 = bes(d + E_COLOR_TIME2 + k * 4) * period / 100, t3 = bes(d + E_COLOR_TIME3 + k * 4) * period / 100,
        t4 = bes(d + E_COLOR_TIME4 + k * 4) * period / 100;
    f32 c0[3], c1[3], c2[3];
    const u8 *tbl = d + E_COLOR_TBL + k * 0x80;
    bev3(tbl, c0), bev3(tbl + 0x10, c1), bev3(tbl + 0x20, c2);
    for (u32 i = 0; i < 3; i++) {
        if (c < t2) q->color[k][i] = c0[i];
        else if (c < t3) q->color[k][i] = c0[i] + (c1[i] - c0[i]) * ((f32)(c - t2) / (f32)(t3 - t2));
        else if (c < t4) q->color[k][i] = c1[i] + (c2[i] - c1[i]) * ((f32)(c - t3) / (f32)(t4 - t3));
        else q->color[k][i] = c2[i];
    }
}

// The complex emitter's fields (ref: eft_EmitterField.cpp), in the record's order; the curl noise field is skipped.
static void fields(const Inst *in, Em *e, Ptc *q)
{
    const u8 *d = e->d, *f = d + be16(d + E_FIELD_OFF);
    u32 flags = be16(d + E_FIELD_FLAGS);
    (void)in;
    if (flags & 1) {   // random
        s32 period = bes(f);
        if (period > 0 && q->counter_i % period == 0) {
            const f32 *rv = rnd_vec(&e->rnd);
            for (u32 i = 0; i < 3; i++) q->vel[i] += rv[i] * bef(f + 4 + i * 4);
        }
        f += 0x10;
    }
    if (flags & 2) {   // magnet
        f32 st = bef(f);
        u32 fl = be32(f + 0x10);
        for (u32 i = 0; i < 3; i++)
            if (fl & (1u << i)) q->vel[i] += (bef(f + 4 + i * 4) - q->pos[i] - q->vel[i]) * st;
        f += 0x18;
    }
    if (flags & 4) {   // spin about an axis, with an outward drift
        f32 ang = (f32)be32(f) * (6.2831853F / 4294967296.0F) * q->rand_f, dv = bef(f + 8);
        s32 axis = bes(f + 4);
        u32 a = axis == 0 ? 1 : axis == 1 ? 2 : 0, b = axis == 0 ? 2 : axis == 1 ? 0 : 1;
        f32 s = sinf(ang), c = cosf(ang), u = q->pos[a] * c + q->pos[b] * s, v = -q->pos[a] * s + q->pos[b] * c;
        q->pos[a] = u, q->pos[b] = v;
        f32 m2 = u * u + v * v;
        if (dv != 0.0F && m2 > 0.0F) {
            f32 k = dv * q->rand_f / sqrtf(m2);
            q->pos[a] += u * k, q->pos[b] += v * k;
        }
        f += 0xC;
    }
    if (flags & 8) {   // a floor: kill or bounce (the emitter's or the world's y)
        u32 type = f[0], coord = f[1];
        f32 y = bef(f + 4), bounce = bef(f + 8);
        const M34 *m = be32(d + E_FOLLOW) == FOLLOW_SRT ? &e->srt : &q->srt;
        f32 wp[3];
        if (coord) m34_point(wp, m, q->pos);
        else memcpy(wp, q->pos, sizeof wp);
        if (wp[1] < y) {
            if (type == 0) q->counter = (f32)q->life, q->counter_i = q->life;
            else if (!coord) q->pos[1] = y + 0.0001F, q->vel[1] = -q->vel[1] * bounce;
        }
        f += 0x14;
    }
    if (flags & 0x10) {   // convergence on a point
        f32 st = bef(f + 0x10);
        for (u32 i = 0; i < 3; i++) q->pos[i] += (bef(f + 4 + i * 4) - q->pos[i]) * st;
        f += 0x14;
    }
    if (flags & 0x20) {   // a constant drift
        for (u32 i = 0; i < 3; i++) q->pos[i] += bef(f + i * 4);
        f += 0x10;
    }
}

// The scale / alpha wave of a complex emitter (ref: EmitterCalc::CalcFluctuation: cosine, sawtooth or square over 128 steps).
static f32 fluct_wave(u32 flags, s32 idx, f32 amp)
{
    f32 w = 1.0F;
    idx &= 127;
    if (flags & 8) w = 1.0F - (cosf((f32)idx / 128.0F * 2.0F * 3.14159F) * 0.5F + 0.5F) * amp;
    if (flags & 0x10) w = 1.0F - (f32)idx / 128.0F * amp;
    if (flags & 0x20) w = 1.0F - (idx < 64 ? 1.0F : 0.0F) * amp;
    return w;
}

static void fluctuation(const u8 *d, Ptc *q)
{
    u32 flags = be16(d + E_FLUCT_FLAGS);
    const u8 *f = d + be16(d + E_FLUCT_OFF);
    f32 w[2];
    for (u32 k = 0; k < 2; k++) {
        const u8 *a = f + k * 0x10;
        f32 amp = bef(a), freq = bef(a + 4), phase = bef(a + 12);
        u32 rnd_on = be32(a + 8);
        f32 x = freq != 0.0F ? ((f32)q->counter_i + phase + 128.0F / freq * q->rand4[0] * (f32)rnd_on) * freq : 0.0F;
        w[k] = fluct_wave(flags, (s32)x, amp);
    }
    if (flags & 2) q->fluct_alpha = w[0];
    if (flags & 4) q->fluct_scale[0] = w[0], q->fluct_scale[1] = flags & 0x40 ? w[1] : w[0];
}

// One frame of a particle (ref: CalcParitcleBehavior, CalcSimple / ComplexParticleBehavior; speed 1).
static void ptc_step(const Inst *in, Em *e, Ptc *q)
{
    const u8 *d = e->d;
    u32 beh = be32(d + E_BEHAVIOR), follow = be32(d + E_FOLLOW);
    bool complex = be32(d + E_TYPE) == 1;
    if (complex && (be32(d + E_CHILD_FLAGS) & 1)) beh |= BEH_WLD_POS_DF;
    if (follow == FOLLOW_TRANS)
        for (u32 i = 0; i < 3; i++) q->srt.m[i][3] = e->srt.m[i][3], q->rt.m[i][3] = e->rt.m[i][3];
    const M34 *rt = follow == FOLLOW_SRT ? &e->rt : &q->rt, *srt = follow == FOLLOW_SRT ? &e->srt : &q->srt;
    f32 before[3];
    memcpy(before, q->pos, sizeof before);
    for (u32 i = 0; i < 3; i++) q->pos[i] += q->vel[i] * q->rand_f;
    if (beh & BEH_AIR_RESIST)
        for (u32 i = 0; i < 3; i++) q->vel[i] *= bef(d + E_AIR_RESIST);
    if (beh & BEH_GRAVITY) {
        f32 g[3];
        bev3(d + E_GRAVITY, g);
        for (u32 i = 0; i < 3; i++) g[i] *= e->anim[25];
        if (d[E_TRANSFORM_GRAVITY]) {   // the world's gravity seen from the emitter (the library's VEC3 x MTX34: the transpose)
            f32 t[3];
            for (u32 i = 0; i < 3; i++) t[i] = g[0] * rt->m[0][i] + g[1] * rt->m[1][i] + g[2] * rt->m[2][i];
            memcpy(g, t, sizeof g);
        }
        for (u32 i = 0; i < 3; i++) q->vel[i] += g[i];
    }
    if (beh & BEH_ROTATE)
        for (u32 i = 0; i < 3; i++) q->rot[i] += q->ang_vel[i];
    if (beh & BEH_ROT_INERTIA)
        for (u32 i = 0; i < 3; i++) q->ang_vel[i] *= bef(d + E_ROT_INERTIA);
    for (u32 k = 0; k < 2; k++) {
        u32 at = be32(d + E_ALPHA_ANIM + k * 4);
        if (at == 1) {
            if (q->counter <= (f32)q->a_time2[k]) q->alpha[k] += q->a_start_diff[k];
            else if (q->counter > (f32)q->a_time3[k]) q->alpha[k] += q->a_end_diff[k];
        } else if (at == 2 && e->ptcl_anim[44 + k - ANIM_PTCL0]) {
            const u8 *a = e->ptcl_anim[44 + k - ANIM_PTCL0];
            q->alpha[k] = key_value(a, ptcl_anim_time(a, q, 44 + k), false);
        }
    }
    u32 st = be32(d + E_SCALE_ANIM);
    // The three-key scale (claim sm4sh.fx.scale-3key), as the game's particle vertex programs evaluate it from the age: from key 1
    // to key 2 over [0, section 2), key 2 held, from key 2 to key 3 over [section 3, life], the sections the record's percentages of
    // the whole life (not life - 1), in fractions of a frame. The reference's per-frame steps over life - 1 grew F.L.U.D.D.'s 4-frame
    // nozzle burst (light1, both sections 50 %) to 1.5 x where the game's instances stay near 1.0 x. SM_S4FX_SCALE_OLD=1: those
    // steps, for an A/B (and for an endless life, which has no age fraction).
    static int scale_old = -1;
    if (scale_old < 0) scale_old = getenv("SM_S4FX_SCALE_OLD") != NULL;
    if (st == 1 && !scale_old && q->life > 0 && q->life != 0x7FFFFFFF) {
        f32 age = q->counter, life = (f32)q->life, s2 = q->s_sec2, s3 = q->s_sec3;
        for (u32 k = 0; k < 2; k++) {
            const f32 *kv = q->s_key[k];
            if (age < s2) q->scale[k] = kv[0] + (kv[1] - kv[0]) * age / s2;
            else if (age >= s3 && life > s3) q->scale[k] = kv[1] + (kv[2] - kv[1]) * (age - s3) / (life - s3);
            else q->scale[k] = kv[1];
        }
    } else if (st == 1) {
        if (q->counter <= (f32)q->s_time2) q->scale[0] += q->s_start_diff[0], q->scale[1] += q->s_start_diff[1];
        else if (q->counter > (f32)q->s_time3) q->scale[0] += q->s_end_diff[0], q->scale[1] += q->s_end_diff[1];
    } else if (st == 2 && e->ptcl_anim[46 - ANIM_PTCL0] && e->ptcl_anim[47 - ANIM_PTCL0]) {
        f32 t = ptcl_anim_time(e->ptcl_anim[46 - ANIM_PTCL0], q, 46);
        f32 sr[2] = { bef(d + E_SCALE_RANDOM), bef(d + E_SCALE_RANDOM + 4) };
        for (u32 k = 0; k < 2; k++) {
            q->scale[k] = key_value(e->ptcl_anim[46 + k - ANIM_PTCL0], t, false) * bef(d + E_EMIT_SCALE + k * 4) * e->anim[17 + k];
            q->scale[k] *= 1.0F - sr[k] * q->rand4[sr[0] == sr[1] ? 0 : k];
        }
    }
    for (u32 k = 0; k < 2; k++) {
        u32 ct = be32(d + E_COLOR_ANIM + k * 4);
        if (ct == 1) color_3v4k(d, k, q);
        else if (ct == 2 && e->ptcl_anim[38 + k * 3 - ANIM_PTCL0]) {
            f32 t = ptcl_anim_time(e->ptcl_anim[38 + k * 3 - ANIM_PTCL0], q, 38 + k * 3);
            for (u32 i = 0; i < 3; i++)
                if (e->ptcl_anim[38 + k * 3 + i - ANIM_PTCL0]) q->color[k][i] = key_value(e->ptcl_anim[38 + k * 3 + i - ANIM_PTCL0], t, false);
        }
    }
    if (beh & BEH_STRETCH) q->stretch = (v3_len(q->vel) + v3_len(q->pos_diff) * q->rand_f) * (bef(d + E_STRETCH) * q->rand_f);
    if (complex) {
        if (be16(d + E_FLUCT_FLAGS) & 1) fluctuation(d, q);
        if (be16(d + E_FIELD_FLAGS)) fields(in, e, q);
    }
    f32 df[3] = { q->pos[0] - before[0], q->pos[1] - before[1], q->pos[2] - before[2] };
    if (fabsf(df[0]) > 0.0001F || fabsf(df[1]) > 0.0001F || fabsf(df[2]) > 0.0001F) memcpy(q->pos_diff, df, sizeof df);
    m34_vec(q->wpos_diff, srt, q->pos_diff);
    m34_point(q->wpos, srt, q->pos);
    q->counter += 1.0F;
}

// One frame of a stripe particle's history: the slice for this frame (ref: EmitterComplexCalc::CalcStripe).
static void stripe_calc(const Em *e, Ptc *q, const StripeD *sd, const f32 set_scale[3])
{
    Stripe *st = q->stripe;
    s32 counter = q->counter_i - 1;
    Slice *cur = &st->q[st->rear];
    f32 interp = sd->slice_interp;
    if (counter > 2 && sd->history > 3 && interp < 1.0F && st->rear != st->front) {
        u32 prev = st->rear ? st->rear - 1 : st->cap - 1, prev2 = prev ? prev - 1 : st->cap - 1;
        for (u32 i = 0; i < 3; i++) {
            st->pos0[i] += (q->wpos[i] - st->pos0[i]) * interp;
            st->pos1[i] += (st->pos0[i] - st->pos1[i]) * interp;
            st->q[prev2].pos[i] = st->pos1[i];
            st->q[prev].pos[i] = st->pos1[i] + (q->wpos[i] - st->pos1[i]) * 0.7F;
            cur->pos[i] = q->wpos[i];
        }
    } else {
        for (u32 i = 0; i < 3; i++) st->pos0[i] = st->pos1[i] = cur->pos[i] = q->wpos[i];
    }
    cur->scale = q->scale[0] * set_scale[0];
    if (st->rear != st->front) {
        const Slice *prev = &st->q[st->rear ? st->rear - 1 : st->cap - 1];
        f32 d[3] = { cur->pos[0] - prev->pos[0], cur->pos[1] - prev->pos[1], cur->pos[2] - prev->pos[2] };
        v3_norm(d);
        if (counter < 2) {
            memcpy(st->cdir, d, sizeof d);
        } else {
            for (u32 i = 0; i < 3; i++) st->cdir[i] += (d[i] - st->cdir[i]) * sd->dir_interp;
            v3_norm(st->cdir);
        }
        memcpy(cur->dir, st->cdir, sizeof cur->dir);
        f32 ey[3] = { e->srt.m[0][1], e->srt.m[1][1], e->srt.m[2][1] };
        if (sd->type == 2) {
            memcpy(cur->outer, ey, sizeof ey);
        } else {
            v3_cross(cur->outer, ey, st->cdir);
            v3_norm(cur->outer);
        }
    }
    if (++st->rear >= st->cap) st->rear = 0;
    if (st->rear == st->front && ++st->front >= st->cap) st->front = 0;
    if (++st->count >= st->cap) st->count = st->cap;
    st->counter++;
}

void s4ptcl_step(S4Ptcl *p)
{
    for (u32 i = 0; i < p->ninst;) {
        Inst *in = &p->inst[i];
        if (in->stop) {   // (held: its emitters and particles keep their frame, it stays alive)
            i++;
            continue;
        }
        // (a set at another speed steps whole frames: as many this frame as its rate has owed; the library steps by a fractional
        // frame instead (divergence sm4sh.fx.rate-steps): the life and the emission count come out the same, the motion steps)
        u32 steps = 1;
        if (in->rate > 0.0F) {
            in->racc += in->rate;
            steps = (u32)in->racc;
            in->racc -= (f32)steps;
            if (!steps) {
                i++;
                continue;
            }
        }
        bool any = false;
        for (u32 s = 0; s < steps; s++) {
        any = false;
        // (the library steps a set's emitters in the order it made them: last to first)
        for (u32 k = in->nem; k-- > 0;) {
            Em *e = &in->em[k];
            if (!e->alive) continue;
            em_step(p, in, e);
            if (!e->alive) continue;
            any = true;
            for (s32 qi = e->head, prev = -1; qi >= 0;) {
                Ptc *q = &p->ptc[qi];
                s32 next = q->next;
                q->counter_i = (s32)q->counter;
                bool over = q->counter_i >= q->life || (q->life == 1 && q->counter > 1.0F);
                if (q->stripe && over && q->stripe->front != q->stripe->rear) {
                    // an expired stripe particle drains its ribbon one slice a frame (ref: CalcEmitter, the stripe branch)
                    if (++q->stripe->front >= q->stripe->cap) q->stripe->front = 0;
                    q->stripe->count--, q->stripe->counter++;
                    prev = qi;
                } else if (over) {
                    if (be32(e->d + E_TYPE) == 1 && (be32(e->d + E_CHILD_FLAGS) & 1)) p->skipped_children++;
                    if (prev < 0) e->head = next;
                    else p->ptc[prev].next = next;
                    ptc_free(p, qi);
                    e->nptc--;
                } else {
                    ptc_step(in, e, q);
                    if (q->stripe) {
                        StripeD sd;
                        if (stripe_data(e->d, &sd)) stripe_calc(e, q, &sd, in->mscale);
                    }
                    prev = qi;
                }
                qi = next;
            }
        }
        if (!any) break;
        }
        if (!any) inst_remove(p, in);
        else i++;
    }
}

// --- drawing --------------------------------------------------------------------------------------------------------------
// A texture's coordinates for one particle: the pattern cell (a grid of frames stepped over the life, on a period, looped
// or picked at random) and the scroll / scale / rotation animation, as the emitter's static uniforms name them (ref:
// eft_Emitter.cpp _copyTexturePtnAnimParm / _copyTextureShiftAnimParm; the program itself is the bank's: claim sm4sh.fx.draw).
typedef struct UvX { f32 a[2][2], t[2]; } UvX;

static void uv_setup(const u8 *d, u32 slot, const Ptc *q, UvX *x, bool stripe)
{
    const u8 *a = d + E_TEXANIM + slot * E_TEXANIM_SIZE;
    u32 divx = a[A_DIV] ? a[A_DIV] : 1, divy = a[A_DIV + 1] ? a[A_DIV + 1] : 1, mode = be32(a + A_MODE);
    s32 used = (s16)be16(a + A_USED), period = (s16)be16(a + A_PERIOD);
    f32 t = q->counter, rs = q->rand4[slot == 0 ? 0 : slot == 1 ? 1 : 2];
    u32 cell = 0;
    if (used > 32) used = 32;
    // The record's mode (claim sm4sh.fx.ptn-mode, from the game's vertex program and the banks: every mode-3 pattern has no period and
    // several cells, every mode-2 / 4 one a period): 1 fitted to the life, 2 looped on the period (from a random cell with the random
    // start), 3 one cell at random (the cell number itself, not the table's), 4 stepped on the period and held on the last.
    u32 num = a[A_PTN_NUM];
    static int ptn0_old = -1;
    if (ptn0_old < 0) ptn0_old = SM_ENV_ONCE("SM_S4FX_PTN0_OLD") != NULL;
    if (mode == 3 && num > 1) {
        u32 k = (u32)(q->rand4[3] * (f32)num);
        cell = k < num ? k : num - 1;
    } else if (used > 0 && (ptn0_old || (mode >= 1 && mode <= 4))) {
        // (mode 0, no pattern animation: the program takes none of its table branches and shows cell 0, whatever the table holds;
        // claim sm4sh.fx.ptn-none: Hydro Pump's blob, water2's texture 1, has table 1 2 in a 1 x 1 grid, so cell 1 moved it off its
        // clamped texture and it drew nothing. SM_S4FX_PTN0_OLD=1: the table's first cell, as before, for an A/B)
        s32 k = 0;
        switch (mode) {
        case 1: k = q->life > 0 ? (s32)((f32)used * t / (f32)q->life) : 0; break;
        case 2: k = period > 0 ? ((s32)t / period + (a[A_RAND_START] ? (s32)(q->rand4[3] * (f32)used) : 0)) % used : 0; break;
        case 4: k = period > 0 ? (s32)t / period : 0; break;
        default: break;
        }
        if (k < 0) k = 0;
        if (k >= used) k = used - 1;
        cell = a[A_TBL + k];
    }
    f32 us = bef(a + A_UV_SCALE), vs = bef(a + A_UV_SCALE + 4);
    if (us == 0.0F) us = 1.0F / (f32)divx;
    if (vs == 0.0F) vs = 1.0F / (f32)divy;
    f32 fu = a[A_INV_U] && q->rand4[1] > 0.5F ? -1.0F : 1.0F, fv = a[A_INV_V] && q->rand4[2] > 0.5F ? -1.0F : 1.0F;
    f32 cu = (f32)(cell % divx) * us, cv = (f32)(cell / divx) * vs;
    static int old_uv = -1;   // ($SM_S4FX_OLDUV=1: the inferred mapping of before R7-S4-FXSHAPE, scroll x uv scale; the A/B)
    if (old_uv < 0) old_uv = SM_ENV_ONCE("SM_S4FX_OLDUV") != NULL;
    // (a stripe keeps the mapping its own program was read with: claim sm4sh.fx.stripe-draw; only the quad program's was read here)
    if (old_uv || stripe) {
        f32 scr[2], sc[2], rot;
        for (u32 k = 0; k < 2; k++) {
            scr[k] = bef(a + A_INIT_SCROLL + k * 4) + rs * bef(a + A_INIT_SCROLL_RANDOM + k * 4) + bef(a + A_INC_SCROLL + k * 4) * t;
            sc[k] = bef(a + A_INIT_SCALE + k * 4) + rs * bef(a + A_INIT_SCALE_RANDOM + k * 4) + bef(a + A_INC_SCALE + k * 4) * t;
            if (sc[k] == 0.0F) sc[k] = 1.0F;
        }
        rot = bef(a + A_INIT_ROTATE) + rs * bef(a + A_INIT_ROTATE_RANDOM) + bef(a + A_INC_ROTATE) * t;
        f32 c = cosf(rot), s = sinf(rot);
        x->a[0][0] = us * c * sc[0] * fu, x->a[0][1] = us * -s * sc[1] * fv;
        x->a[1][0] = vs * s * sc[0] * fu, x->a[1][1] = vs * c * sc[1] * fv;
        x->t[0] = cu + us * (0.5F + scr[0]) - 0.5F * (x->a[0][0] + x->a[0][1]);
        x->t[1] = cv + vs * (0.5F + scr[1]) - 0.5F * (x->a[1][0] + x->a[1][1]);
        return;
    }
    // The game's particle vertex program (claim sm4sh.fx.uv-shift; Cemu draw log of jump_aerial_ness, PtcCommonFlash's FlashRing, vertex
    // program 1f6a72da2b8e0fd5): with p the quad corner (u - 0.5, 0.5 - v), flipped by the random inverse bits and turned by the rotation,
    //   u' = (uv scale + scale - 1) p.x + uv scale (0.5 + cell column) - scroll,   v' = -(uv scale + scale - 1) p.y + uv scale (0.5 + cell row) - scroll
    // scroll = init + per-frame x age + random x (1 - 2 r), scale and rotation alike. The scroll is in the texture's own units, not
    // the cells' and subtracted: FlashRing's quarter ring (centre at u 1, v 0), uv scale 2 and scroll v 1 is the whole ring about the quad's
    // centre (v' -1 .. 1, mirrored), where a scroll x uv scale put the ring's centre on the quad's edges (the 2026-12-28 playtest's
    // quarter circles).
    f32 r1 = 1.0F - 2.0F * rs, scr[2], k[2];
    for (u32 j = 0; j < 2; j++) {
        scr[j] = bef(a + A_INIT_SCROLL + j * 4) + r1 * bef(a + A_INIT_SCROLL_RANDOM + j * 4) + bef(a + A_INC_SCROLL + j * 4) * t;
        f32 sc = bef(a + A_INIT_SCALE + j * 4) + r1 * bef(a + A_INIT_SCALE_RANDOM + j * 4) + bef(a + A_INC_SCALE + j * 4) * t;
        k[j] = (j ? vs : us) + sc - 1.0F;
    }
    f32 rot = bef(a + A_INIT_ROTATE) + r1 * bef(a + A_INIT_ROTATE_RANDOM) + bef(a + A_INC_ROTATE) * t;
    f32 c = cosf(rot), s = sinf(rot);
    x->a[0][0] = k[0] * c * fu, x->a[0][1] = k[0] * -s * fv;
    x->a[1][0] = k[1] * s * fu, x->a[1][1] = k[1] * c * fv;
    x->t[0] = cu + 0.5F * us - scr[0] - 0.5F * (x->a[0][0] + x->a[0][1]);
    x->t[1] = cv + 0.5F * vs - scr[1] - 0.5F * (x->a[1][0] + x->a[1][1]);
}
static void uv_apply(const UvX *x, f32 u, f32 v, f32 o[2])
{
    o[0] = x->a[0][0] * u + x->a[0][1] * v + x->t[0];
    o[1] = x->a[1][0] * u + x->a[1][1] * v + x->t[1];
}

static u8 to_u8(f32 v) { return v <= 0.0F ? 0 : v >= 1.0F ? 255 : (u8)(v * 255.0F + 0.5F); }

static u8 wrap_flags(u8 wrap)
{
    // a nibble per axis: 0 mirror, 1 repeat, 2 clamp, 3 mirror once (ref: eft_Enum.h TextureWrapMode)
    u32 u = wrap & 15, v = wrap >> 4;
    if (u == 1 && v == 1) return VFX_REPEAT;
    return (u8)((u == 0 || u == 1 ? VFX_MIRROR_S : 0) | (v == 0 || v == 1 ? VFX_MIRROR_T : 0));
}

// The faces drawn (record word 0x320, ref eft_RenderContext.cpp SetupDisplaySideType: 1 the front only, 2 the back only, the front
// counter-clockwise; claim sm4sh.fx.display-side): a culled triangle is collapsed to a point. Quads, meshes and stripes alike.
static void side_cull(VfxVert *t, const f32 eye[3], u32 side)
{
    if (!side) return;
    const f32 *a = t[0].pos, *b = t[1].pos, *c = t[2].pos;
    f32 ab[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, ac[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] }, n[3];
    v3_cross(n, ab, ac);
    bool front = n[0] * (eye[0] - a[0]) + n[1] * (eye[1] - a[1]) + n[2] * (eye[2] - a[2]) > 0.0F;
    if (front == (side == 2)) memcpy(t[1].pos, a, sizeof t[1].pos), memcpy(t[2].pos, a, sizeof t[2].pos);
}

// --- stripes (ribbons) -----------------------------------------------------------------------------------------------------
typedef struct StripeDraw {
    const S4Ptcl *p;
    const Inst *in;
    const Em *e;
    const StripeD *sd;
    const VfxState *st;
    VfxDrawList *dl;
    const f32 *eye;
    const f32 *ec0, *ec1;
    f32 peak, ealpha;
    u32 cmode;
    const bool *has;
    u32 side;   // the faces drawn (E_SIDE)
} StripeDraw;

// One ribbon from per-slice rows: row r has the centre, the width direction, the half width and the alpha; the strip's two
// edges are centre +/- outer * width / 2 at u = 1 / 0, then through the texture's transform (ref: eft_RendererStripe.cpp, the vertex
// pairs of MakeStripeAttributeBlockCore: buffer0 at +scale, buffer1 at -scale; the game's program halves them: claim sm4sh.fx.stripe-draw).
typedef struct Row { f32 pos[3], outer[3], w, alpha, v; } Row;

static void stripe_ribbon(const StripeDraw *r, const Ptc *q, const Row *rows, u32 n)
{
    if (n < 2) return;
    u8 prim_c[3], env_c[3];
    for (u32 i = 0; i < 3; i++) {
        f32 c0 = q->color[0][i] * r->ec0[i] / r->peak, c1 = q->color[1][i] * r->ec1[i] / r->peak;
        prim_c[i] = to_u8(c0), env_c[i] = r->cmode >= 2 ? to_u8(c1) : r->cmode == 0 ? to_u8(c0) : 0;
    }
    VfxVert *out = vfx_dl_tris(r->dl, r->st, (n - 1) * 6);
    if (!out) return;
    // The textures' coordinates go through the particle's texture transform as a quad's do: the game's stripe vertex program turns
    // (uv - 0.5) by the texture's rotation and scales and scrolls it (claim sm4sh.fx.stripe-draw: Yoshi's egg line, rotation pi).
    UvX ux[3];
    for (u32 k = 0; k < 3; k++)
        if (r->has[k]) uv_setup(r->e->d, k, q, &ux[k], true);
    VfxVert vv[2][2];   // [row parity][edge]
    for (u32 i = 0; i < n; i++) {
        const Row *w = &rows[i];
        for (u32 side = 0; side < 2; side++) {
            VfxVert *v = &vv[i & 1][side];
            memset(v, 0, sizeof *v);
            f32 sgn = side == 0 ? 1.0F : -1.0F;
            // (the library writes +-scale per edge; the game's program halves it: the ribbon is the scale wide, claim sm4sh.fx.stripe-draw)
            for (u32 a = 0; a < 3; a++) v->pos[a] = w->pos[a] + w->outer[a] * w->w * 0.5F * sgn;
            f32 u = side == 0 ? 1.0F : 0.0F;
            if (r->has[0]) uv_apply(&ux[0], u, w->v, v->uv);
            else v->uv[0] = u, v->uv[1] = w->v;
            if (r->has[1]) uv_apply(&ux[1], u, w->v, v->uv2);
            if (r->has[2]) uv_apply(&ux[2], u, w->v, v->uv3);
            for (u32 c = 0; c < 3; c++) v->prim[c] = prim_c[c], v->env[c] = env_c[c];
            v->prim[3] = to_u8(w->alpha), v->env[3] = 0;
        }
        if (i == 0) continue;
        const VfxVert *a0 = &vv[(i - 1) & 1][0], *a1 = &vv[(i - 1) & 1][1], *b0 = &vv[i & 1][0], *b1 = &vv[i & 1][1];
        // (a strip's order: the game's vertex pairs (+, -) per row, its odd triangles turned to keep the winding)
        *out++ = *a0, *out++ = *a1, *out++ = *b0;
        side_cull(out - 3, r->eye, r->side);
        *out++ = *a1, *out++ = *b1, *out++ = *b0;
        side_cull(out - 3, r->eye, r->side);
    }
}

static void stripes_draw(const StripeDraw *r)
{
    const Em *e = r->e;
    const StripeD *sd = r->sd;
    const S4Ptcl *p = r->p;
    f32 arange = sd->alpha1 - sd->alpha0;
    Row rows[130];
    if (be32(e->d + E_VTX_MODE) == VTX_STRIPE) {
        for (s32 qi = e->head; qi >= 0; qi = p->ptc[qi].next) {
            const Ptc *q = &p->ptc[qi];
            const Stripe *st = q->stripe;
            if (!st) continue;
            s32 n = (s32)(sd->interval < st->count ? sd->interval : st->count);
            if (n < 3 || n > 64) continue;
            f32 inv = 1.0F / (f32)(n - 2), inv_tex = inv;
            if (sd->tex_type == 1 && st->counter < (s32)sd->interval) inv_tex = 1.0F / (f32)(sd->interval - 2);
            u32 m = 0;
            for (s32 i = 0; i < n - 1; i++) {
                f32 ratio = (f32)i * inv, tex = (f32)i * inv_tex;
                s32 k = (s32)(ratio * (f32)((s32)st->count - 2) + 0.5F);
                s32 si = (s32)st->rear - k - 1;
                if (si < 0) si += (s32)st->cap;
                const Slice *sl = &st->q[si];
                Row *w = &rows[m++];
                memcpy(w->pos, sl->pos, sizeof w->pos), memcpy(w->outer, sl->outer, sizeof w->outer);
                // A billboard stripe (type 0) faces the camera: its width is the direction crossed with the eye's ray, as the connection
                // stripes' below (claim sm4sh.fx.stripe-billboard: F.L.U.D.D.'s stream, PtcMarioPump's shibuki2 ribbons, is a band as wide
                // as the game's, sp_mario_lw_shoot 545 .. 550, where the emitter's y crossed with it laid it edge-on, a thin line; Yoshi's
                // egg line draws the same either way, sp_yoshi_egg_air 404 .. 420). SM_S4FX_STRIPE_OLD=1: the emitter's y, for an A/B.
                static int stripe_old = -1;
                if (stripe_old < 0) stripe_old = SM_ENV_ONCE("SM_S4FX_STRIPE_OLD") != NULL;
                if (sd->type == 0 && !stripe_old) {
                    f32 ev[3] = { r->eye[0] - sl->pos[0], r->eye[1] - sl->pos[1], r->eye[2] - sl->pos[2] };
                    v3_cross(w->outer, sl->dir, ev);
                    if (!v3_norm(w->outer)) memcpy(w->outer, sl->outer, sizeof w->outer);
                }
                w->w = sl->scale;
                w->alpha = (sd->alpha0 + arange * ratio) * q->alpha[0] * q->fluct_alpha * r->ealpha;
                w->v = tex;
            }
            stripe_ribbon(r, q, rows, m);
        }
        return;
    }
    // a complex stripe: the emitter's live particles joined in their list's order into one ribbon (ref: MakeConnectionStripeAttributeBlockCore)
    u32 np = 0;
    const Ptc *list[66];
    for (s32 qi = e->head; qi >= 0 && np < 64; qi = p->ptc[qi].next) list[np++] = &p->ptc[qi];
    u32 conn = sd->connection;
    if (np < 2) return;
    u32 n = np + (conn == 1 || conn == 2 ? 1 : 0);
    if (n > 65) return;
    f32 inv = 1.0F / (f32)(n - 1), inv_tex = inv, tex_sub = 0.0F;
    s32 life = bes(e->d + E_LIFE);
    if (sd->tex_type == 1 && e->counter < (f32)life) {
        s32 start = bes(e->d + E_START), end = bes(e->d + E_END), every = bes(e->d + E_INTERVAL) + 1, ne;
        f32 rate = bef(e->d + E_RATE);
        if (end != 0x7FFFFFFF && end - start < life) ne = ((end - start + (every - 1)) / every) * (s32)rate;
        else ne = (life / every + 1) * (s32)rate;
        s32 npp = (s32)np;
        if (conn != 0) ne++, npp++;
        if (ne > 1) inv_tex = 1.0F / (f32)(ne - 1), tex_sub = 1.0F - inv_tex * (f32)(npp - 1);
    }
    u32 pi = 0;
    f32 cur[3] = { 0 }, nxt[3] = { 0 }, cdir[3] = { 0 };
    for (u32 i = 0; i < n; i++) {
        const Ptc *q = list[pi], *qn = pi + 1 < np ? list[pi + 1] : NULL, *last = list[np - 1];
        f32 ratio = (f32)i * inv, tex = 1.0F - (f32)i * inv_tex - tex_sub;
        if (conn == 1 && i == 0) memcpy(cur, last->wpos, sizeof cur), memcpy(nxt, q->wpos, sizeof nxt);
        else if (conn == 1 && q == last) memcpy(cur, last->wpos, sizeof cur), memcpy(nxt, list[0]->wpos, sizeof nxt);
        else if (conn == 2 && i == 0) {
            for (u32 a = 0; a < 3; a++) cur[a] = e->srt.m[a][3];
            memcpy(nxt, q->wpos, sizeof nxt);
        } else if (qn) memcpy(nxt, qn->wpos, sizeof nxt), memcpy(cur, q->wpos, sizeof cur);
        else {
            for (u32 a = 0; a < 3; a++) nxt[a] += nxt[a] - cur[a];
            memcpy(cur, q->wpos, sizeof cur);
        }
        f32 dir[3] = { nxt[0] - cur[0], nxt[1] - cur[1], nxt[2] - cur[2] };
        if (sd->dir_interp != 1.0F) {
            if (i == 0) memcpy(cdir, dir, sizeof cdir);
            else {
                for (u32 a = 0; a < 3; a++) cdir[a] += (dir[a] - cdir[a]) * sd->dir_interp;
                v3_norm(cdir);
                memcpy(dir, cdir, sizeof dir);
            }
        }
        Row *w = &rows[i];
        memcpy(w->pos, cur, sizeof w->pos);
        f32 side[3];
        if (sd->type == 0) {   // faces the camera (the game's program turns the eye vector about the direction; inferred)
            f32 ev[3] = { r->eye[0] - cur[0], r->eye[1] - cur[1], r->eye[2] - cur[2] };
            v3_cross(side, dir, ev);
        } else {
            const M34 *m = be32(e->d + E_FOLLOW) == FOLLOW_SRT ? &e->srt : &q->srt;
            f32 ey[3] = { m->m[0][1], m->m[1][1], m->m[2][1] };
            if (sd->type == 2) memcpy(side, ey, sizeof side);
            else v3_cross(side, ey, dir);
        }
        v3_norm(side);
        memcpy(w->outer, side, sizeof w->outer);
        w->w = q->scale[0] * r->in->mscale[0];
        w->alpha = (sd->alpha0 + arange * ratio) * q->alpha[0] * r->ealpha;
        w->v = 1.0F - tex;
        if (!((conn == 1 || conn == 2) && i == 0) && qn) pi++;
    }
    stripe_ribbon(r, list[0], rows, n);
}

// The shader parameter's animation at life ratio t (ref: eft_ResData.h shaderParamAnim, enableShaderParamAnim; the game's vertex
// program: start -> start + diff 1 until time 2, held until time 3, then + diff 2 by the end; without the animation start + diff 1).
static f32 param_anim(const u8 *d, f32 t)
{
    f32 a = bef(d + E_PARAM_ANIM), b = a + bef(d + E_PARAM_ANIM + 4), c = b + bef(d + E_PARAM_ANIM + 8);
    f32 t2 = bef(d + E_PARAM_ANIM + 12), t3 = bef(d + E_PARAM_ANIM + 16);
    if (!d[E_PARAM_ANIM_ON]) return b;
    if (t < t2) return t2 > 0.0F ? a + (b - a) * (t / t2) : b;
    if (t < t3 || t3 >= 1.0F) return b;
    return b + (c - b) * ((t - t3) / (1.0F - t3));
}

static void em_draw(const S4Ptcl *p, const Inst *in, const Em *e, const VfxView *view, VfxDrawList *dl, S4PtclTexFn texfn, void *user)
{
    const u8 *d = e->d;
    if (e->head < 0) return;
    u32 vm = be32(d + E_VTX_MODE), mesh = be32(d + E_MESH), rot_mode = be32(d + E_ROT_MODE), follow = be32(d + E_FOLLOW);
    u32 blend = be32(d + E_BLEND), ztest = be32(d + E_ZTEST), cmode = be32(d + E_COLOR_MODE), side = be32(d + E_SIDE);
    if (side > 2) side = 0;
    f32 fres_mm[2] = { bef(d + E_FRESNEL), bef(d + E_FRESNEL + 4) }, fres_k = fres_mm[1] != fres_mm[0] ? 1.0F / (fres_mm[1] - fres_mm[0]) : 1e30F;
    u32 fres_on = d[E_FRESNEL_ON] <= 2 ? d[E_FRESNEL_ON] : 0;
    const Prim *prim = NULL;
    if (mesh == 1) {
        u32 pi = be32(d + E_PRIM);
        if (pi < in->bank->nprim && in->bank->prims[pi].nidx) prim = &in->bank->prims[pi];
        else return;
    }
    VfxState st = vfx_state_default();
    bool has[3];
    for (u32 k = 0; k < 3; k++) has[k] = be32(d + E_TEX + k * E_TEX_SIZE + T_FORMAT) != 0;
    // a texture array (pattern mode 5): each particle shows the slice its age picks; the game blends two neighbours
    u32 slices = has[0] && be32(d + E_TEXANIM + A_MODE) == 5 ? d[E_TEX + T_DEPTH] : 0;
    if (slices > 8) slices = 8;
    u32 slice_tex[8] = { 0 };
    st.tex = has[0] && texfn ? texfn(user, in->bank, in->set, e->index, 0, 0) : 0;
    slice_tex[0] = st.tex;
    for (u32 k = 1; k < slices; k++) slice_tex[k] = texfn ? texfn(user, in->bank, in->set, e->index, 0, k) : 0;
    st.tex2 = has[1] && texfn ? texfn(user, in->bank, in->set, e->index, 1, 0) : 0;
    st.tex3 = has[2] && texfn ? texfn(user, in->bank, in->set, e->index, 2, 0) : 0;
    st.blend = blend == 1 ? VFX_BLEND_ADD : blend == 2 ? VFX_BLEND_SUBA : VFX_BLEND_ALPHA;
    st.flags = (u8)((ztest == 1 ? 0 : VFX_ZTEST) | (ztest >= 2 ? VFX_ZWRITE : 0) | wrap_flags(d[E_TEX + T_WRAP]) |
                    (d[E_TEX + T_FILTER] == 1 ? VFX_NEAREST : 0));
    if (ztest == 2) st.cmp0 = VFX_CMP_GREATER, st.ref0 = 127;
    // A soft edge (record byte 0x832; claim sm4sh.fx.soft-edge): the game's program multiplies the alpha by
    // clamp((L(scene depth) - L(fragment depth)) / the fade distance at 0x854), L the view depth (Fox's rapid-jab lines, the lamp flares).
    // Its volume term (0x85C, subtracting L(luminance x volume)) is zero in every bank; the alpha offset (0x858) is not read.
    if (d[E_SOFT_EDGE] && bef(d + E_SOFT_DIST) > 0.0F) st.soft = bef(d + E_SOFT_DIST);
    if (st.tex2 || st.tex3) {
        st.prog = VFX_PROG_EFT;
        st.eft = (u8)((st.tex2 ? EFT_T1 : 0) | (st.tex3 ? EFT_T2 : 0));
        st.eft_k[2] = 1.0F;
    }
    // The fragment program's mode (record byte 0x830 = the key's byte 0; claim sm4sh.fx.shader-mode), read from the game's programs:
    //  1 a refraction: colour = the scene behind (a copy of the frame) x 2 x colour 0, alpha = alpha x texture 1's alpha; the scene is
    //    looked up at the fragment's screen place moved by 25 x the shader parameter x the parameter's animation x the alpha x
    //    (2 r - 1, 2 a - 1) x a of texture 0, over the view depth (drawn as VFX_FB, the offset map baked from texture 0: S4EFT_TEX_REFRACT);
    //  2 a distortion: texture 1's coordinates move by (2 red - 1) of texture 0 x the shader parameter x its animation, texture 0 adds
    //    nothing else; colour = mix(colour 1, colour 0, texture 1 x texture 2), alpha = alpha x their reds (VFX_PROG_EFT's warp).
    static int mode_off = -1;   // ($SM_S4FX_NOMODE=1: modes 1 and 2 drawn as plain textures, as before; the A/B of PB-W-S4FX-RENDER)
    if (mode_off < 0) mode_off = SM_ENV_ONCE("SM_S4FX_NOMODE") != NULL;
    u32 fmode = mode_off ? 0 : d[E_FRAG_MODE];
    f32 sparam[2] = { bef(d + E_SHADER_PARAM), bef(d + E_SHADER_PARAM + 4) };
    if (fmode == 1 && has[0] && texfn) {
        st.prog = VFX_PROG_PLAIN, st.eft = 0, st.eft_k[2] = 0.0F;
        st.flags |= VFX_FB;
        st.tex3 = texfn(user, in->bank, in->set, e->index, 0 | S4EFT_TEX_REFRACT, 0);
        st.tex2 = has[1] ? texfn(user, in->bank, in->set, e->index, 1, 0) : st.tex;   // (one texture: its own alpha is the mask; no program seen)
    } else if (fmode == 2 && has[0] && texfn) {
        st.prog = VFX_PROG_EFT;
        st.tex = texfn(user, in->bank, in->set, e->index, 0 | S4EFT_TEX_RED_ALPHA, 0);
        st.eft = (u8)(1 | (st.tex2 ? EFT_T1 : 0) | (st.tex3 ? EFT_T2 : 0));   // warp 1: both axes by the source's alpha (= its red here)
        st.eft_k[2] = 1.0F;
        slices = 0;
    } else {
        fmode = 0;
    }
    // A user flag 8 emitter (record byte 0x831 bit 3; claim sm4sh.fx.user-dissolve): the game's program cuts the particle where its alpha falls
    // under the particle's alpha 1 and is opaque 0.15 above it: alpha = clamp((alpha x the samples' alpha - alpha 1) / 0.15), discarded below
    // (Bayonetta's arcs, jab lines and twist winds: 78 of her bank's emitters; gfx_trail_bayonetta_air's draw log 436 .. 446, program
    // 4d7fe7ba). Drawn as EFT_DISSOLVE (its slope 4 x eft_k.z = 1 / 0.15), the threshold alpha 1 over the particle's alpha in env's alpha (below).
    const bool user_cut = fmode == 0 && (d[E_USER_FLAGS] & 8) && has[0];
    if (user_cut) {
        st.prog = VFX_PROG_EFT;
        st.eft |= EFT_DISSOLVE;
        st.eft_k[2] = 1.0F / (0.15F * 4.0F);
    }
    // The emitter's colours: the set's colour x the colour scale x the animated emitter colours (ref: MakeEmitterUniformBlock)
    f32 cs = bef(d + E_COLOR_SCALE), ec0[3], ec1[3];
    const f32 *sc = blend == 2 && in->has_sub ? in->color_sub : in->color;
    const bool c0_on = cmode < 8 && (in->color0_modes >> cmode & 1u);
    for (u32 i = 0; i < 3; i++) ec0[i] = sc[i] * (c0_on ? in->color0[i] : 1.0F) * cs * e->anim[11 + i], ec1[i] = sc[i] * cs * e->anim[19 + i];
    if (in->tint_em >= 0 && (u32)in->tint_em == e->index)
        for (u32 i = 0; i < 3; i++) ec0[i] *= in->tint_rgb[i];   // (colour 0 alone: the game's colour 1 of that emitter stays white, gfx_shield_ports' draw log)
    f32 ealpha = in->color[3] * e->anim[14] * e->fade_alpha;
    f32 peak = 1.0F;
    for (s32 qi = e->head; qi >= 0; qi = p->ptc[qi].next) {
        const Ptc *q = &p->ptc[qi];
        for (u32 i = 0; i < 3; i++) {
            if (q->color[0][i] * ec0[i] > peak) peak = q->color[0][i] * ec0[i];
            if (cmode >= 2 && q->color[1][i] * ec1[i] > peak) peak = q->color[1][i] * ec1[i];
        }
    }
    if (peak > 8.0F) peak = 8.0F;
    // A lit emitter (record byte 0x831 bit 4, its entry in the bank's light table; claim sm4sh.fx.light), from the game's vertex program
    // (Mario's Fireball smoke, the common smokes): each colour becomes colour x the light's colour x max(N . -L, 0) + the ambient, N a
    // rounded normal: (0, 0, 1) turned toward the vertex's own direction in the particle by k, then toward its offset from the centre by w.
    const u8 *lit = fmode != 1 ? eft_light(in->bank, in->set, e->index) : NULL;
    f32 lk = 0, lw = 0, ldir[3] = { 0, 0, 0 }, lcol[3] = { 0, 0, 0 }, lamb[3] = { 0, 0, 0 };
    if (lit) {
        lk = bef(lit + 8), lw = bef(lit + 12);
        for (u32 i = 0; i < 3; i++) ldir[i] = -bef(lit + 16 + i * 4), lcol[i] = bef(lit + 28 + i * 4), lamb[i] = bef(lit + 40 + i * 4);
        if (!v3_norm(ldir)) lit = NULL;
        f32 g = 0.0F;
        for (u32 i = 0; i < 3; i++) g = lcol[i] + lamb[i] > g ? lcol[i] + lamb[i] : g;
        if (lit && g > 1.0F) peak = peak * g > 8.0F ? 8.0F : peak * g;   // (headroom for the lit colour; the gain restores it)
    }
    st.eft_k[3] = peak;   // colours past 1 are kept as a gain (vfx_draw.h)
    if (fmode == 1) st.eft_k[3] = peak * 2.0F;   // (the refraction's scene x 2: the game's global pixel block 9, word 9 y)
    f32 basis_off[2] = { bef(d + E_ROT_BASIS), bef(d + E_ROT_BASIS + 4) }, cam_off = bef(d + E_CAMERA_OFFSET);
    // (a subtractive emitter is pulled toward the camera as the others: until S4-SHIELD it was not (claim sm4sh.fx.sub-camera-offset, now
    // refuted), which only made up for the shield's circle_sub1 drawn before its glows, straight on the scene: s4ptcl_draw's draw paths)
    f32 eye[3] = { view->eye.x, view->eye.y, view->eye.z };
    f32 vr[3] = { view->inv_view[0][0], view->inv_view[1][0], view->inv_view[2][0] };
    f32 vu[3] = { view->inv_view[0][1], view->inv_view[1][1], view->inv_view[2][1] };
    f32 vf[3] = { view->inv_view[0][2], view->inv_view[1][2], view->inv_view[2][2] };   // toward the camera
    StripeD sdata;
    if ((vm == VTX_STRIPE || vm == VTX_COMPLEX_STRIPE) && stripe_data(d, &sdata)) {
        StripeDraw sdw = { p, in, e, &sdata, &st, dl, eye, ec0, ec1, peak, ealpha, cmode, has, side };
        stripes_draw(&sdw);
        return;
    }
    static const f32 kQuad[4][3] = { { -0.5F, 0.5F, 0 }, { -0.5F, -0.5F, 0 }, { 0.5F, -0.5F, 0 }, { 0.5F, 0.5F, 0 } };   // ref: eft_Renderer.cpp
    static const f32 kQuadUv[4][2] = { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 } };
    for (s32 qi = e->head; qi >= 0; qi = p->ptc[qi].next) {
        const Ptc *q = &p->ptc[qi];
        if (q->counter <= 0.0F) continue;
        const M34 *rt = follow == FOLLOW_SRT ? &e->rt : &q->rt;
        f32 sx = q->scale[0] * in->mscale[0] * q->fluct_scale[0], sy = q->scale[1] * in->mscale[1] * q->fluct_scale[1] + q->stretch;
        f32 sz = d[E_PRIM_SCALE_Y_TO_Z] ? sy : sx;
        f32 alpha = q->alpha[0] * q->fluct_alpha * ealpha;
        if (alpha <= 0.0F || (sx == 0.0F && sy == 0.0F)) continue;
        // the particle's frame: X, Y, Z axes in the world
        f32 X[3], Y[3], Z[3], wp[3] = { q->wpos[0], q->wpos[1], q->wpos[2] };
        f32 to_eye[3] = { eye[0] - wp[0], eye[1] - wp[1], eye[2] - wp[2] };
        v3_norm(to_eye);
        switch (vm) {
        default:
        case VTX_BILLBOARD: memcpy(X, vr, sizeof X), memcpy(Y, vu, sizeof Y), memcpy(Z, vf, sizeof Z); break;
        case VTX_PLATE_XY: case VTX_PRIMITIVE:
            for (u32 i = 0; i < 3; i++) X[i] = rt->m[i][0], Y[i] = rt->m[i][1], Z[i] = rt->m[i][2];
            break;
        case VTX_PLATE_XZ:   // lying in the emitter's ground plane, its face up
            for (u32 i = 0; i < 3; i++) X[i] = rt->m[i][0], Y[i] = -rt->m[i][2], Z[i] = rt->m[i][1];
            break;
        case VTX_DIR_Y: case VTX_DIR_POLYGON: {
            memcpy(Y, q->wpos_diff, sizeof Y);
            if (!v3_norm(Y)) Y[0] = 0, Y[1] = 1, Y[2] = 0;
            f32 ref[3];
            if (vm == VTX_DIR_Y) memcpy(ref, to_eye, sizeof ref);   // turned about its direction to face the camera
            else ref[0] = rt->m[0][1], ref[1] = rt->m[1][1], ref[2] = rt->m[2][1];   // the emitter's y is its normal's reference
            // A directional polygon's x is the emitter's y crossed with its direction (claim sm4sh.fx.dir-polygon: Dr. Mario's forward-air
            // arc opens away from him as the game's, gfx_s4fx_mariod_fair 430 .. 434, gfx_left_mariod_fair; the other order turned the arc half
            // round about its direction). SM_S4FX_POLY_OLD=1: the other order, for an A/B.
            static int old_order = -1;
            if (old_order < 0) old_order = SM_ENV_ONCE("SM_S4FX_POLY_OLD") != NULL;
            if (vm == VTX_DIR_POLYGON && !old_order) v3_cross(X, ref, Y);
            else v3_cross(X, Y, ref);
            if (!v3_norm(X)) memcpy(X, vr, sizeof X);
            v3_cross(Z, X, Y);
            break;
        }
        case VTX_Y_BILLBOARD:
            Y[0] = 0, Y[1] = 1, Y[2] = 0;
            v3_cross(X, Y, to_eye);
            if (!v3_norm(X)) memcpy(X, vr, sizeof X);
            v3_cross(Z, X, Y);
            break;
        }
        if (cam_off != 0.0F)
            for (u32 i = 0; i < 3; i++) wp[i] += to_eye[i] * cam_off;
        // the particle's own turn
        f32 R[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
        if (rot_mode) {
            f32 rx = rot_mode == 2 || rot_mode == 3 ? 0.0F : q->rot[0], ry = rot_mode == 1 || rot_mode == 3 ? 0.0F : q->rot[1],
                rz = rot_mode == 1 || rot_mode == 2 ? 0.0F : q->rot[2];
            f32 r3[3] = { rx, ry, rz }, zero[3] = { 0, 0, 0 };
            M34 m;
            m34_srt(&m, NULL, r3, zero);
            for (u32 i = 0; i < 3; i++)
                for (u32 j = 0; j < 3; j++) R[i][j] = m.m[i][j];
            // A directional polygon turns about its z first, then y, then x (R = Rx Ry Rz), the other vertex modes x first (claim
            // sm4sh.fx.dir-polygon-turn-order: Mega Man's back air arcs and Metal Blade swoosh, (90, 0, 90), lie as the game's frames show only
            // this way, gfx_s4fx_rockman_bair 397 .. 405, sp_rockman_n_fwd 396 .. 400; Greninja's Water Shuriken star, a plate (90, 0, 180)
            // spinning about z, faces the camera as the game's only the other way, sp_gekkouga_n_tap 398 .. 404). SM_S4FX_POLY_XFIRST=1: the
            // x-first order for directional polygons too, for an A/B.
            static int poly_xfirst = -1;
            if (poly_xfirst < 0) poly_xfirst = SM_ENV_ONCE("SM_S4FX_POLY_XFIRST") != NULL;
            if (vm == VTX_DIR_POLYGON && !poly_xfirst) {
                M34 a, b, c;
                f32 ax[3] = { rx, 0, 0 }, ay[3] = { 0, ry, 0 }, az[3] = { 0, 0, rz };
                m34_srt(&a, NULL, ax, zero), m34_srt(&b, NULL, ay, zero), m34_srt(&c, NULL, az, zero);
                for (u32 i = 0; i < 3; i++)
                    for (u32 j = 0; j < 3; j++) {
                        f32 t = 0.0F;
                        for (u32 k = 0; k < 3; k++) {
                            f32 bc = 0.0F;
                            for (u32 l = 0; l < 3; l++) bc += b.m[k][l] * c.m[l][j];
                            t += a.m[i][k] * bc;
                        }
                        R[i][j] = t;
                    }
            }
        }
        UvX ux[3];
        for (u32 k = 0; k < 3; k++)
            if (has[k]) uv_setup(d, k, q, &ux[k], false);
        u8 prim_c[4], env_c[4];
        f32 pcf[3], ecf[3];   // (the colours before the bytes, for the light)
        for (u32 i = 0; i < 3; i++) {
            f32 c0 = q->color[0][i] * ec0[i] / peak, c1 = q->color[1][i] * ec1[i] / peak;
            pcf[i] = c0, ecf[i] = cmode >= 2 ? c1 : cmode == 0 ? c0 : 0.0F;
            // colour modes (claim sm4sh.fx.draw): 0 the colour alone, 1 texture x colour 0, 2 colour 1 -> colour 0 by the texture, 3 as 2
            prim_c[i] = to_u8(c0), env_c[i] = cmode >= 2 ? to_u8(c1) : cmode == 0 ? to_u8(c0) : 0;
        }
        prim_c[3] = to_u8(alpha), env_c[3] = user_cut ? to_u8(q->alpha[1]) : 0;
        // (the game's cut is on alpha x the samples' alpha: (a t - cut) / 0.15 = a (t - cut / a) / 0.15, so the cut moved to cut / a and the
        // particle's alpha left out after it keeps the game's shape: a fading arc thins from its edge and stays solid where it is drawn; its edge
        // is 1 / a softer than the game's, the shared stage's slope being one per draw. Claim sm4sh.fx.user-dissolve; S4-BAYO2)
        if (user_cut) prim_c[3] = 255, env_c[3] = alpha > 0.0F ? to_u8(q->alpha[1] / alpha) : 255;
        if (fmode) {   // the shader parameter's animation over the particle's life (ref: eft_ResData.h shaderParamAnim; the vertex program's 3 values over 4 keys)
            f32 pa = param_anim(d, q->life > 0 ? q->counter / (f32)q->life : 0.0F);
            if (fmode == 2) st.eft_k[0] = sparam[0] * pa, st.eft_k[1] = sparam[1] * pa;
            else {
                f32 depth = (eye[0] - wp[0]) * vf[0] + (eye[1] - wp[1]) * vf[1] + (eye[2] - wp[2]) * vf[2];
                f32 k = 50.0F * pa * alpha / (255.0F * (depth > 1.0F ? depth : 1.0F));   // (the map's texel - 128 is half the offset x 255)
                st.fb_m[0] = sparam[0] * k, st.fb_m[1] = 0.0F, st.fb_m[2] = 0.0F, st.fb_m[3] = sparam[1] * k;
                if (st.fb_m[0] == 0.0F && st.fb_m[3] == 0.0F) st.fb_k = 0.0F;
                for (u32 i = 0; i < 3; i++) env_c[i] = 0;
            }
        }
        bool slice_mix = false;
        if (slices > 1) {
            // the table's entry at the particle's age (the index over the life is inferred); the game's program blends the two neighbouring
            // slices by the index's fraction (claim sm4sh.fx.tex-array-blend): drawn as EFT2_SLICE_MIX when the second sampler is free,
            // else the nearer slice
            const u8 *a = d + E_TEXANIM;
            s32 used = (s16)be16(a + A_USED);
            if (used > 32) used = 32;
            f32 fi = used > 1 && q->life > 0 ? q->counter / (f32)q->life * (f32)(used - 1) : 0.0F;
            if (fi < 0.0F) fi = 0.0F;
            if (fi > (f32)(used > 1 ? used - 1 : 0)) fi = (f32)(used > 1 ? used - 1 : 0);
            s32 k0 = (s32)fi, k1 = k0 + 1 < used ? k0 + 1 : k0;
            f32 fr = fi - (f32)k0;
            static int mix_off = -1;   // ($SM_S4FX_NOSLICEMIX=1: the nearer slice alone, as before; the A/B of R4-S4FX-SWEEP)
            if (mix_off < 0) mix_off = SM_ENV_ONCE("SM_S4FX_NOSLICEMIX") != NULL;
            u32 s0 = used > 0 ? a[A_TBL + k0] : 0, s1 = used > 0 ? a[A_TBL + k1] : 0;
            s0 = s0 < slices ? s0 : slices - 1, s1 = s1 < slices ? s1 : slices - 1;
            if (!mix_off && !has[1] && !fmode && s0 != s1 && fr > 0.0F && slice_tex[s1]) {
                st.tex = slice_tex[s0], st.tex2 = slice_tex[s1];
                st.prog = VFX_PROG_EFT, st.eft2 |= EFT2_SLICE_MIX, st.eft_k[0] = fr, st.eft_k[1] = 0.0F, st.eft_k[2] = 1.0F;
                slice_mix = true;
            } else {
                st.tex = slice_tex[fr < 0.5F ? s0 : s1];
                if (st.eft2 & EFT2_SLICE_MIX) st.eft2 &= (u8)~EFT2_SLICE_MIX, st.tex2 = 0, st.prog = st.tex3 ? VFX_PROG_EFT : VFX_PROG_PLAIN;
            }
        }
        u32 nv = prim ? prim->nidx / 3 * 3 : 6;
        VfxVert *out = vfx_dl_tris(dl, &st, nv);
        if (!out) return;
        static const u8 kQuadIdx[6] = { 0, 1, 2, 0, 2, 3 };
        for (u32 k = 0; k < nv; k++) {
            f32 v[3], uv[2], vc[4] = { 1, 1, 1, 1 };
            if (prim) {
                u32 ix = be32(prim->idx + k * 4);
                if (ix >= prim->nvert) ix = 0;
                bev3(prim->pos + ix * 12, v);
                uv[0] = prim->uv ? bef(prim->uv + ix * 16) : 0.0F, uv[1] = prim->uv ? bef(prim->uv + ix * 16 + 4) : 0.0F;
                if (prim->col)
                    for (u32 c = 0; c < 4; c++) vc[c] = bef(prim->col + ix * 16 + c * 4);
            } else {
                memcpy(v, kQuad[kQuadIdx[k]], sizeof v);
                uv[0] = kQuadUv[kQuadIdx[k]][0], uv[1] = kQuadUv[kQuadIdx[k]][1];
            }
            // the rotation basis moves the shape along its own axes before the scale and turn (claim sm4sh.fx.rot-basis: Fox's rapid-jab
            // lines, a mesh with basis (0, 10) on a dir-polygon particle, reach forward from his body in the game, backward with the basis taken off)
            f32 l[3] = { (v[0] + basis_off[0]) * sx, (v[1] + basis_off[1]) * sy, v[2] * sz }, t[3];
            for (u32 i = 0; i < 3; i++) t[i] = R[i][0] * l[0] + R[i][1] * l[1] + R[i][2] * l[2];
            for (u32 i = 0; i < 3; i++) out[k].pos[i] = wp[i] + X[i] * t[0] + Y[i] * t[1] + Z[i] * t[2];
            if (has[0]) uv_apply(&ux[0], uv[0], uv[1], out[k].uv);
            else out[k].uv[0] = uv[0], out[k].uv[1] = uv[1];
            if (has[1]) uv_apply(&ux[1], uv[0], uv[1], out[k].uv2);
            else if (slice_mix) memcpy(out[k].uv2, out[k].uv, sizeof out[k].uv2);
            if (has[2]) uv_apply(&ux[2], uv[0], uv[1], out[k].uv3);
            if (fmode == 1) {   // VFX_FB: the offset map (texture 0) at uv3, the mask (texture 1, else 0) at uv2
                memcpy(out[k].uv3, out[k].uv, sizeof out[k].uv3);
                if (!has[1]) memcpy(out[k].uv2, out[k].uv, sizeof out[k].uv2);
            }
            // The fresnel alpha (record byte 0x833, min / max at 0x860; claim sm4sh.fx.fresnel): the game multiplies the alpha by
            // smoothstep(clamp((|N.V| - min) / (max - min))), V the eye's ray. Byte 2 (the vertex program, both colours' alpha): N the
            // mesh normal turned as the shape, a quad's own z. Byte 1 (the pixel program, the final alpha): N the particle's z axis (its
            // frame's third column), which ours evaluates per vertex.
            f32 fres = 1.0F;
            if (fres_on) {
                f32 nv3[3] = { 0, 0, 1 }, nr[3], nw[3], ray[3];
                if (fres_on == 2 && prim && prim->nrm) bev3(prim->nrm + be32(prim->idx + k * 4) % prim->nvert * 12, nv3);
                for (u32 i = 0; i < 3; i++) nr[i] = R[i][0] * nv3[0] + R[i][1] * nv3[1] + R[i][2] * nv3[2];
                for (u32 i = 0; i < 3; i++) nw[i] = X[i] * nr[0] + Y[i] * nr[1] + Z[i] * nr[2], ray[i] = out[k].pos[i] - eye[i];
                v3_norm(ray);
                f32 x = (fabsf(nw[0] * ray[0] + nw[1] * ray[1] + nw[2] * ray[2]) - fres_mm[0]) * fres_k;
                x = x < 0.0F ? 0.0F : x > 1.0F ? 1.0F : x;
                fres = x * x * (3.0F - 2.0F * x);
            }
            for (u32 c = 0; c < 4; c++) {
                f32 m = vc[c] < 0.0F ? 0.0F : vc[c] > 1.0F ? 1.0F : vc[c];   // the mesh's own colour multiplies the result
                if (c == 3) m *= fres;
                out[k].prim[c] = (u8)((f32)prim_c[c] * m + 0.5F);
                out[k].env[c] = (u8)((f32)env_c[c] * (c < 3 ? m : fres) + 0.5F);
            }
            if (lit) {
                f32 rv[3], rn[3], nn[3];
                for (u32 i = 0; i < 3; i++) rv[i] = R[i][0] * v[0] + R[i][1] * v[1] + R[i][2] * v[2];
                for (u32 i = 0; i < 3; i++) rn[i] = X[i] * rv[0] + Y[i] * rv[1] + Z[i] * rv[2];   // the vertex's direction in the particle
                for (u32 i = 0; i < 3; i++) nn[i] = (i == 2 ? 1.0F - lk : 0.0F) + rn[i] * lk;
                v3_norm(rn);
                for (u32 i = 0; i < 3; i++) nn[i] += (rn[i] - nn[i]) * lw;
                v3_norm(nn);
                f32 ndl = nn[0] * ldir[0] + nn[1] * ldir[1] + nn[2] * ldir[2];
                if (ndl < 0.0F) ndl = 0.0F;
                for (u32 c = 0; c < 3; c++) {
                    f32 m = vc[c] < 0.0F ? 0.0F : vc[c] > 1.0F ? 1.0F : vc[c], amb = lamb[c] / peak;
                    out[k].prim[c] = to_u8((pcf[c] * lcol[c] * ndl + amb) * m);
                    if (cmode != 1) out[k].env[c] = to_u8((ecf[c] * lcol[c] * ndl + amb) * m);
                }
            }
            // the faces drawn (Mega Man's buster shot is an outline so: a dark shell a little bigger than the pellet's model, its back
            // faces only, shows around the pellet's edge)
            if (k % 3 == 2) side_cull(&out[k - 2], eye, side);
        }
    }
}

// dev: $SM_S4FX_EMIT=a,b draws only the emitters whose "set/emitter" name contains one of these (one emitter at a time against the game's frame)
static bool emit_wanted(const Inst *in, u32 k)
{
    static int init;
    static const char *only;
    if (!init) init = 1, only = SM_ENV_ONCE("SM_S4FX_EMIT");
    if (!only || !*only) return true;
    S4EftEmitterInfo info;
    char nm[160];
    if (!s4eft_emitter_info(in->bank, in->set, k, &info)) return false;
    snprintf(nm, sizeof nm, "%s/%s", s4eft_set_name(in->bank, in->set), info.name ? info.name : "");
    for (const char *a = only; *a;) {
        const char *c = strchr(a, ',');
        const size_t n = c ? (size_t)(c - a) : strlen(a);
        char tok[96];
        snprintf(tok, sizeof tok, "%.*s", (int)(n < sizeof tok - 1 ? n : sizeof tok - 1), a);
        if (tok[0] && strstr(nm, tok)) return true;
        a += n + (c ? 1 : 0);
    }
    return false;
}

void s4ptcl_draw(const S4Ptcl *p, u32 only, const VfxView *view, VfxDrawList *dl, S4PtclTexFn tex, void *user)
{
    for (u32 i = 0; p && i < p->ninst; i++) {
        const Inst *in = &p->inst[i];
        if (only && in->handle != only) continue;
        // the game's draw paths (record word 0x31C; claim sm4sh.fx.draw-path): path 2 into a half-size signed effect buffer cleared to 0,
        // then that buffer added to the scene, then path 5 straight onto the scene. A subtractive path-2 emitter takes from the buffer, so
        // from the set's own glows before they reach the scene, not from the scene: drawn after the set's other path-2 emitters (the scene
        // plus the glows minus it equals the scene plus the buffer but for clamping), and the set's path-5 emitters after both. Sets
        // without a subtractive path-2 emitter draw in their emitters' order as before. $SM_S4FX_PATHOFF=1: the old order (A/B).
        static int path_off = -1;
        if (path_off < 0) path_off = getenv("SM_S4FX_PATHOFF") != NULL;
        bool sub2 = false;
        for (u32 k = 0; k < in->nem && !path_off; k++) {
            const u8 *d = in->em[k].d;
            if (d && be32(d + E_BLEND) == 2 && be32(d + E_DRAW_PATH) != 5) sub2 = true;
        }
        for (u32 pass = 0; pass < (sub2 ? 3u : 1u); pass++)
            for (u32 k = 0; k < in->nem; k++) {
                if (!in->em[k].alive || !emit_wanted(in, k)) continue;
                if (sub2) {
                    const u8 *d = in->em[k].d;
                    const u32 cls = be32(d + E_DRAW_PATH) == 5 ? 2u : be32(d + E_BLEND) == 2 ? 1u : 0u;
                    if (cls != pass) continue;
                }
                em_draw(p, in, &in->em[k], view, dl, tex, user);
            }
    }
}

S4PtclStats s4ptcl_stats(const S4Ptcl *p, u32 h)
{
    S4PtclStats s;
    memset(&s, 0, sizeof s);
    for (u32 i = 0; i < 3; i++) s.lo[i] = 1e30F, s.hi[i] = -1e30F;
    s.skipped_stripes = p->skipped_stripes, s.skipped_children = p->skipped_children;
    for (u32 i = 0; i < p->ninst; i++) {
        const Inst *in = &p->inst[i];
        if (h && in->handle != h) continue;
        s.sets++;
        if (h)
            for (u32 a = 0; a < 3; a++) s.origin[a] = in->srt.m[a][3];
        for (u32 k = 0; k < in->nem; k++) {
            const Em *e = &in->em[k];
            if (!e->alive) continue;
            s.emitters++;
            if (e->head >= 0) s.drawing++;
            for (s32 qi = e->head; qi >= 0; qi = p->ptc[qi].next) {
                const Ptc *q = &p->ptc[qi];
                s.particles++;
                for (u32 a = 0; a < 3; a++) {
                    if (q->wpos[a] < s.lo[a]) s.lo[a] = q->wpos[a];
                    if (q->wpos[a] > s.hi[a]) s.hi[a] = q->wpos[a];
                }
            }
        }
    }
    return s;
}

u64 s4ptcl_hash(const S4Ptcl *p)
{
    u64 h = 1469598103934665603ull;
#define MIX(ptr, n) for (const u8 *b_ = (const u8 *)(ptr), *e_ = b_ + (n); b_ < e_; b_++) h = (h ^ *b_) * 1099511628211ull
    for (u32 i = 0; i < p->ninst; i++) {
        const Inst *in = &p->inst[i];
        MIX(&in->set, sizeof in->set);
        for (u32 k = 0; k < in->nem; k++) {
            const Em *e = &in->em[k];
            MIX(&e->counter, sizeof e->counter);
            MIX(&e->nptc, sizeof e->nptc);
            for (s32 qi = e->head; qi >= 0; qi = p->ptc[qi].next) {
                const Ptc *q = &p->ptc[qi];
                MIX(q->wpos, sizeof q->wpos);
                MIX(q->scale, sizeof q->scale);
                MIX(q->alpha, sizeof q->alpha);
                MIX(q->color, sizeof q->color);
                MIX(q->rot, sizeof q->rot);
            }
        }
    }
#undef MIX
    return h;
}
