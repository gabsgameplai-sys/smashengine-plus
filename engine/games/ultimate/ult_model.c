// ult_model.c — see ult_model.h. Render-side: libm allowed, reads the importer's files, never sim state.
#include "ult_model.h"
#include "sm_envonce.h"
#include "rm_png.h"


#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "sm_hit.h"
#include "sm_wide.h"
#include "ult_anim.h"
#include "ult_draw_rules.h"
#include "ult_fighter.h"
#include "miihead.h"
#include "sm_mii.h"
#include "ult_fs.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_mdl.h"
#include "ult_prc.h"
#include "ult_stage.h"
#include "ult_tex.h"

static f64 now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (f64)ts.tv_sec * 1000.0 + (f64)ts.tv_nsec / 1e6;
}

static void lower(char *s)
{
    for (; *s; s++)
        if (*s >= 'A' && *s <= 'Z') *s = (char)(*s + 32);
}

static u64 name_hash(const char *name)
{
    char low[96];
    snprintf(low, sizeof low, "%s", name);
    lower(low);
    return ult_hash40(low);
}

// --- matrices (RmMtx34: rows x, y, z, translation in column 3) --------------------------------------

static void mtx_identity(RmMtx34 *m)
{
    memset(m, 0, sizeof *m);
    m->m[0][0] = m->m[1][1] = m->m[2][2] = 1.0F;
}

static void mtx_mul(const RmMtx34 *a, const RmMtx34 *b, RmMtx34 *out)
{
    RmMtx34 r;
    for (int i = 0; i < 3; i++)
        for (int c = 0; c < 4; c++)
            r.m[i][c] = a->m[i][0] * b->m[0][c] + a->m[i][1] * b->m[1][c] + a->m[i][2] * b->m[2][c] + (c == 3 ? a->m[i][3] : 0.0F);
    *out = r;
}

// A bone's local transform: rotation (quaternion, column-vector convention) with each axis scaled,
// then the translation.
static void mtx_local(const f32 q0[4], Vec3 s, Vec3 t, RmMtx34 *m)
{
    f32 q[4] = { q0[0], q0[1], q0[2], q0[3] };
    f32 l = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (l > 0.0F)
        for (int i = 0; i < 4; i++) q[i] /= l;
    f32 x = q[0], y = q[1], z = q[2], w = q[3];
    f32 r[3][3] = {
        { 1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w) },
        { 2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w) },
        { 2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y) },
    };
    const f32 sc[3] = { s.x, s.y, s.z }, tr[3] = { t.x, t.y, t.z };
    for (int i = 0; i < 3; i++) {
        for (int c = 0; c < 3; c++) m->m[i][c] = r[i][c] * sc[c];
        m->m[i][3] = tr[i];
    }
}

static void mtx_inverse(const RmMtx34 *a, RmMtx34 *out)
{
    const f32(*m)[4] = a->m;
    f32 c00 = m[1][1] * m[2][2] - m[1][2] * m[2][1], c01 = m[1][2] * m[2][0] - m[1][0] * m[2][2],
        c02 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
    f32 det = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
    if (fabsf(det) < 1e-20F) {
        mtx_identity(out);
        return;
    }
    f32 id = 1.0F / det;
    RmMtx34 r;
    r.m[0][0] = c00 * id;
    r.m[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * id;
    r.m[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * id;
    r.m[1][0] = c01 * id;
    r.m[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * id;
    r.m[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * id;
    r.m[2][0] = c02 * id;
    r.m[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * id;
    r.m[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * id;
    for (int i = 0; i < 3; i++) r.m[i][3] = -(r.m[i][0] * m[0][3] + r.m[i][1] * m[1][3] + r.m[i][2] * m[2][3]);
    *out = r;
}

static Vec3 mtx_apply(const RmMtx34 *m, Vec3 p)
{
    return (Vec3){ m->m[0][0] * p.x + m->m[0][1] * p.y + m->m[0][2] * p.z + m->m[0][3],
                   m->m[1][0] * p.x + m->m[1][1] * p.y + m->m[1][2] * p.z + m->m[1][3],
                   m->m[2][0] * p.x + m->m[2][1] * p.y + m->m[2][2] * p.z + m->m[2][3] };
}

// --- the shader program list (optional, tier 4) ------------------------------------------------------

enum { SH_DISCARD = 1, SH_PREMUL = 2 };
typedef struct ShaderFlags { u64 hash; u32 flags; } ShaderFlags;   // hash40 of the program name
static struct {
    bool tried;
    u32 n;
    ShaderFlags *e;   // sorted by hash
} s_shaders;

static int cmp_sf(const void *a, const void *b)
{
    u64 x = ((const ShaderFlags *)a)->hash, y = ((const ShaderFlags *)b)->hash;
    return x < y ? -1 : x > y;
}

// A boolean field of the object that starts at p (before `end`).
static bool json_bool(const char *p, const char *end, const char *key)
{
    const char *k = strstr(p, key);
    if (!k || (end && k > end)) return false;
    k += strlen(key);
    while (*k == ' ' || *k == ':') k++;
    return !strncmp(k, "true", 4);
}

static void shaders_load(void)
{
    if (s_shaders.tried) return;
    s_shaders.tried = true;
    const char *dir = ult_loader_labels_dir();
    if (!dir) return;
    char path[512];
    snprintf(path, sizeof path, "%s/ssbh_shaders.json", dir);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *t = malloc((size_t)n + 1);
    size_t got = fread(t, 1, (size_t)n, f);
    fclose(f);
    t[got] = 0;
    u32 cap = 0;
    for (char *p = strstr(t, "\"name\":"); p; p = strstr(p + 1, "\"name\":")) {
        char *q = strchr(p + 7, '"');
        char *e = q ? strchr(q + 1, '"') : NULL;
        if (!e) break;
        const char *next = strstr(e, "\"name\":");
        u32 fl = (json_bool(e, next, "\"discard\"") ? SH_DISCARD : 0) | (json_bool(e, next, "\"premultiplied\"") ? SH_PREMUL : 0);
        if (s_shaders.n == cap) s_shaders.e = realloc(s_shaders.e, sizeof *s_shaders.e * (cap = cap ? cap * 2 : 1024));
        s_shaders.e[s_shaders.n++] = (ShaderFlags){ ult_hash40_n(q + 1, (size_t)(e - q - 1)), fl };
    }
    free(t);
    if (s_shaders.e) qsort(s_shaders.e, s_shaders.n, sizeof *s_shaders.e, cmp_sf);
}

// The shader program's flags from its id ("SFX_PBS_<16 hex digits>"; claim ult.model.shader-id-bits):
// bit 16 premultiplies alpha, bit 18 discards (alpha test; 28 stage programs sampling Texture16 discard
// without it); -1 if the label has no id.
static int shader_id_flags(const char *label, size_t n)
{
    if (n < 24 || strncmp(label, "SFX_PBS_", 8)) return -1;
    u64 id = 0;
    for (size_t i = 8; i < 24; i++) {
        char c = label[i];
        u32 d = c >= '0' && c <= '9' ? (u32)(c - '0') : c >= 'a' && c <= 'f' ? (u32)(c - 'a' + 10) : c >= 'A' && c <= 'F' ? (u32)(c - 'A' + 10) : 16u;
        if (d > 15) return -1;
        id = id << 4 | d;
    }
    return ((id >> 18) & 1 ? SH_DISCARD : 0) | ((id >> 16) & 1 ? SH_PREMUL : 0);
}

// One bit of a label's program id (SFX_PBS_<16 hex digits>); false without an id.
static bool shader_id_bit(const char *label, int bit)
{
    if (!label || strlen(label) < 24 || strncmp(label, "SFX_PBS_", 8)) return false;
    u64 id = 0;
    for (size_t i = 8; i < 24; i++) {
        char c = label[i];
        u32 v = c >= '0' && c <= '9' ? (u32)(c - '0') : c >= 'a' && c <= 'f' ? (u32)(c - 'a' + 10) : c >= 'A' && c <= 'F' ? (u32)(c - 'A' + 10) : 16u;
        if (v > 15) return false;
        id = id << 4 | v;
    }
    return (id >> bit) & 1;
}

// The shader program's flags (SH_*) for a label ("SFX_PBS_..._opaque": the program is the label without
// its render-pass tag): from the list when it has the program, else from the program's id; -1 if neither.
static int shader_flags(const char *label)
{
    shaders_load();
    size_t n = strlen(label);
    const char *u = strrchr(label, '_');
    if (u && (!strcmp(u, "_opaque") || !strcmp(u, "_sort") || !strcmp(u, "_far") || !strcmp(u, "_near"))) n = (size_t)(u - label);
    if (s_shaders.e) {
        ShaderFlags key = { ult_hash40_n(label, n), 0 };
        const ShaderFlags *r = bsearch(&key, s_shaders.e, s_shaders.n, sizeof key, cmp_sf);
        if (r) return (int)r->flags;
    }
    return shader_id_flags(label, n);
}

// --- textures -----------------------------------------------------------------------------------------

// The archive path of a material's texture name: "name" in the model's folder, "/abs/path" from the
// root; "#..." names (runtime replacements: cube maps) have none.
static bool tex_path(const char *dir, const char *name, char *out, size_t n)
{
    if (!name || !*name || name[0] == '#') return false;
    if (name[0] == '/') snprintf(out, n, "%s.nutexb", name + 1);
    else snprintf(out, n, "%s/%s.nutexb", dir, name);
    lower(out);
    return true;
}

// The textures a material samples here (ult_model.h: Texture0, 1, 4 normal, 5, 6 PRM, 10, 14).
static const u8 kUsedTex[] = { 0, 1, 4, 5, 6, 10, 14 };

static _Thread_local bool tl_stage_import, tl_ps2;   // (defined below)
static s32 texture(UltFs *fs, const char *dir, const char *name, UltModel *um)
{
    RmModel *rm = &um->rm;
    UltModelStats *st = &um->st;
    char path[256];
    if (!tex_path(dir, name, path, sizeof path)) return -1;
    u32 key = rm_hash(0, path, strlen(path));
    s32 t = rm_find_texture(rm, key);
    if (t >= 0) return t;
    u32 size;
    u8 *d = ult_fs_read(fs, path, &size);
    if (!d) {
        st->tex_missing++;
        return -1;
    }
    f64 t0 = now_ms();
    RmImage im;
    char err[128];
    UltTexInfo tinfo;
    bool ok = ult_nutexb_decode(d, size, &im, &tinfo, err, sizeof err);
    if (ok && SM_ENV_ONCE("SM_ULT_TEXFMT")) fprintf(stderr, "TEXFMT %s fmt=0x%04x %ux%u mips=%u\n", path, tinfo.fmt, tinfo.w, tinfo.h, tinfo.mips);   // debugging: the nutexb's format (low nibble 5 = sRGB)
    if (ok && SM_ENV_ONCE("SM_ULT_TEXHASH") && size >= 256) {   // debugging: FNV-1a of the first 256 bytes (the swizzled image as the GPU holds it), the key of
        u64 h = 1469598103934665603ULL;                    // Eden's draw log textures (tools/gfxref/fddiff.py --texmap)
        for (u32 k = 0; k < 256; k++) h = (h ^ d[k]) * 1099511628211ULL;
        fprintf(stderr, "TEXHASH %016llx %s %ux%u\n", (unsigned long long)h, path, tinfo.w, tinfo.h);
    }
    free(d);
    st->tex_ms += (f32)(now_ms() - t0);
    if (!ok) {
        st->tex_failed++;
        return -1;
    }
    if (SM_ENV_ONCE("SM_ULT_TEXDUMP") && strstr(path, SM_ENV_ONCE("SM_ULT_TEXFILTER") ? SM_ENV_ONCE("SM_ULT_TEXFILTER") : "")) {   // debugging: the decoded texture as a PNG into $SM_ULT_TEXDUMP (a folder; never in the repo)
        char o[320];
        const char *b = strrchr(path, '/');
        snprintf(o, sizeof o, "%s/%s.png", SM_ENV_ONCE("SM_ULT_TEXDUMP"), b ? b + 1 : path);
        rm_write_png(o, im.rgba, im.w, im.h);
    }
    st->textures++;
    s32 ti = rm_add_texture_levels(rm, key, im.w, im.h, tinfo.levels, im.rgba);
    if (ti >= 0 && tl_stage_import && tl_ps2 && !strcmp(name, "moniter01_D1M_col")) um->screen_tex = (s16)(ti + 1);   // (the big screen's live picture: claim ult.stage.ps2-screen)
    // its name (the file's stem, without the folder): the labels' key (ult_skin.h)
    if (ti >= 0) {
        if ((u32)ti >= um->ntexname) {
            u32 n = (u32)ti + 16;
            um->texname = realloc(um->texname, sizeof *um->texname * n);
            memset(um->texname + um->ntexname, 0, sizeof *um->texname * (n - um->ntexname));
            um->ntexname = n;
        }
        const char *b = strrchr(name, '/');
        snprintf(um->texname[ti], sizeof um->texname[ti], "%s", b ? b + 1 : name);
    }
    return ti;
}

// --- materials ----------------------------------------------------------------------------------------

static u8 rm_blend_factor(u32 f)
{
    switch (f) {
    case 0: return RM_BF_ZERO;
    case 1: return RM_BF_ONE;
    case 2: return RM_BF_SRC_ALPHA;
    case 3: return RM_BF_DST_ALPHA;
    case 4: return RM_BF_SRC_COLOR;
    case 5: return RM_BF_DST_COLOR;
    case 6: return RM_BF_INV_SRC_ALPHA;
    case 7: return RM_BF_INV_DST_ALPHA;
    case 8: return RM_BF_INV_SRC_COLOR;
    case 9: return RM_BF_INV_DST_COLOR;
    default: return RM_BF_ONE;
    }
}

static u8 rm_wrap(u8 w) { return w == 1 || w == 3 ? RM_WRAP_CLAMP : w == 2 ? RM_WRAP_MIRROR : RM_WRAP_REPEAT; }

// A map's wrap and its minification across the texture's mip chain from the material's sampler (claim ult.fmt.matl-sampler): min 1 and
// 2 read the chain linearly between levels, min 0 the nearest level; the lod bias in eighths of a level; filtering 2 anisotropic.
static void set_smp(RmDraw *d, int k, const UltSampler *s)
{
    d->wrap[k][0] = rm_wrap(s->wrap_s), d->wrap[k][1] = rm_wrap(s->wrap_t);
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_NO_MIPS") ? 1 : 0;   // comparisons: level 0 alone, as before the chains were read
    d->mip[k] = off ? RM_MIP_NONE : s->min ? RM_MIP_LINEAR : RM_MIP_NEAREST;
    if (!off && s->filtering == 2 && s->aniso > 1)   // anisotropic filtering, up to its samples
        d->mip[k] |= (u8)((s->aniso >= 16 ? 4 : s->aniso >= 8 ? 3 : s->aniso >= 4 ? 2 : 1) << 4);
    const f32 b = s->lod_bias * 8.0F;
    d->lod_bias[k] = (s8)(b <= -127.0F ? -127 : b >= 127.0F ? 127 : (s32)(b < 0.0F ? b - 0.5F : b + 0.5F));
}

// TransformUv (ssbh_wgpu, from Mario's eye shader): (x, y) = (t.x (u - t.z), 1 - t.y (1 - v - t.w)).
static void uv_matrix(const f32 t[4], f32 m[6])
{
    m[0] = t[0], m[1] = 0.0F, m[2] = -t[0] * t[2];
    m[3] = 0.0F, m[4] = t[1], m[5] = 1.0F - t[1] + t[1] * t[3];
}

static u8 k8(f32 v) { return v <= 0.0F ? 0 : v >= 1.0F ? 255 : (u8)(v * 255.0F + 0.5F); }

static RmStage *stage_push(RmDraw *d)
{
    if (d->nstages >= RM_STAGES) return NULL;
    RmStage *s = &d->stage[d->nstages++];
    memset(s, 0, sizeof *s);
    s->map = -1;
    s->cclamp = s->aclamp = 1;
    return s;
}

// out = d + lerp(a, b, c) for colour and alpha (inputs RM_IN_*).
static void stage_set(RmStage *s, u8 ca, u8 cb, u8 cc, u8 cd, u8 aa, u8 ab, u8 ac, u8 ad)
{
    s->cin[0] = ca, s->cin[1] = cb, s->cin[2] = cc, s->cin[3] = cd;
    s->ain[0] = aa, s->ain[1] = ab, s->ain[2] = ac, s->ain[3] = ad;
}

static _Thread_local bool tl_stage_import;   // set while a stage's sets are imported: the effect cards take their vertex colour
static _Thread_local bool tl_bake_nm;        // the stage being imported takes lightmapped materials with normal / PRM maps as baked (claim ult.stage.kalos-lightmap)
static _Thread_local bool tl_ps2;            // Pokemon Stadium 2: its flood lights' faces are fitted brighter (claim ult.stage.ps2-lights)
static _Thread_local bool tl_kalos;          // Kalos: the hall's stained-glass windows' albedo and emission are fitted (claim ult.stage.kalos-windows)
static _Thread_local bool tl_norfair;        // Norfair: the lava columns' emission is fitted (claim ult.stage.norfair-lavafall)
static _Thread_local bool tl_mirror_import;
static _Thread_local bool tl_decal_import;    // importing a decal set (a kStages set named "<set>^"): its draws are pulled toward the viewer   // importing a mirrored set (UltStageAnim.mirror): its own sky dome is left out
static _Thread_local bool tl_ink_hide;       // Green Greens: the platforms' `INK_shader_UV` top is left out, the checker underneath is the real top (claim ult.stage.greens-top)
static _Thread_local const UltMatAnim *tl_matclip;   // a set's material clip sampled at tl_matclip_frame instead of run (StageSets.season_frame)
static _Thread_local f32 tl_matclip_frame;
static _Thread_local bool tl_season;                  // stage_matanim_load: the set's material vectors are static (the clip's bones and visibility still run)
static _Thread_local bool tl_sprite1;        // WarioWare's sprite sheets count their cells from 1 (claim ult.stage.warioware-sprite-cells)
static _Thread_local f32 tl_rock_k;          // > 0 on Unova: its foreground rocks (ShaderfxShader100) are lit by the stage light, not drawn as baked (claim ult.stage.unova-rock)
static _Thread_local bool tl_fd;             // the stage being imported is Final Destination (its hot fire cards: claim ult.stage.fire-card-gain)
static _Thread_local bool tl_uvscroll;       // the stage being imported scrolls its water's maps (claim ult.shader.uv-scroll): Battlefield and its small form
static _Thread_local bool tl_ufog;          // a Battlefield stage's draws take the scene's distance fog (RM_FOG with MeshView fog_type 8; claim ult.shader.scene-fog)
static _Thread_local f32 tl_punch_k;        // the landscape material A_Punch_All's emission factor on the stage being imported (0: 1; claim ult.stage.bf-landscape-emission)
static _Thread_local f32 tl_sky_k;           // the stage being imported's sky dome gain factor (0: 1)
static _Thread_local f32 tl_emi_scale;       // the stage being imported's emission scale (0: the default, ult_stage_scale)

f32 ult_stage_scale(void)
{
    static f32 g = -1.0F;
    if (g < 0.0F) g = SM_ENV_ONCE("SM_ULT_EMIG") ? (f32)atof(SM_ENV_ONCE("SM_ULT_EMIG")) : 2.1F;
    return g;
}

// Kalos's stained-glass windows (a pastel albedo under a blue emission map): { the albedo's gain, the emission's linear scale } for the tall
// windows (sfx_05_window_glass_AWAI) and the rose window (sfx_06_window_glass2, CustomVector3 1.2 on top) (claim ult.stage.kalos-windows;
// $SM_ULT_KWIN=a,e and $SM_ULT_KROSE=a,e)
static const f32 *kalos_win(const char *label)
{
    static f32 w[2][2] = { { -1.0F, 0.0F } };
    if (w[0][0] < 0.0F) {
        w[0][0] = 0.4F, w[0][1] = 1.6F, w[1][0] = 0.3F, w[1][1] = 1.0F;
        if (SM_ENV_ONCE("SM_ULT_KWIN")) sscanf(SM_ENV_ONCE("SM_ULT_KWIN"), "%f,%f", &w[0][0], &w[0][1]);
        if (SM_ENV_ONCE("SM_ULT_KROSE")) sscanf(SM_ENV_ONCE("SM_ULT_KROSE"), "%f,%f", &w[1][0], &w[1][1]);
    }
    return w[strstr(label, "glass2") ? 1 : 0];
}

f32 ult_sky_gain(void)
{
    static f32 sg = -1.0F;
    if (sg < 0.0F) sg = SM_ENV_ONCE("SM_ULT_SKYG") ? (f32)atof(SM_ENV_ONCE("SM_ULT_SKYG")) : 1.04F;
    return sg;
}

// A stage's three-layer dome (Final Destination's dark loop; the draw log shows fragment shader 06ab17f5...): Texture5 and Texture14 (clouds,
// uv sets 0 and 1) mixed by colorSet1's alpha x3, then Texture11 (set 2) by its own alpha x colorSet1's red x3, times CustomVector3 and the
// scene's multipliers (claim ult.shader.dome3).
// Final Destination's median-world cubes (Shader_cube_fix001 / cube_disappear001, SFX_PBS_000000384..., fragments 558aad83 / 2f2ecd2e; claim
// ult.shader.cube3): the dome's three-layer mix on Texture0 (uv set 0, CV6), Texture1 (set 1, CV31) and Texture10 (set 2, CV32), times CustomVector13
// (5: the glow) where the dome has CV3, opaque. Their vertex shader adds a per-vertex light term (a gain and an add on the colour) that is not
// decoded: left out (gain 1, add 0).
static bool is_cube3(const UltMatl1 *mt)
{
    static int on = -1;
    if (on < 0) on = SM_ENV_ONCE("SM_ULT_NOCUBE3") ? 0 : 1;
    return on && tl_stage_import && mt && mt->shader && strstr(mt->shader, "SFX_PBS_000000384") && mt->tex[0] && mt->tex[1] && mt->tex[10] && !mt->tex[5];
}

static bool is_dome3(const UltMatl1 *mt)
{
    static int on = -1;
    if (on < 0) on = SM_ENV_ONCE("SM_ULT_NODOME3") ? 0 : 1;
    // (the "3a900" variant, fragment ee27e608: the same mix with Texture5's uv pushed by a normal map, Texture4 x CustomFloat; the light world's
    // ground layer under the horizon clouds. The push is left out.)
    return (on && tl_stage_import && mt && mt->shader && (strstr(mt->shader, "SFX_PBS_00000038900") || strstr(mt->shader, "SFX_PBS_0000003a900")) && !mt->tex[0] &&
            !mt->tex[10] && mt->tex[5] && mt->tex[14] && mt->tex[11]) ||
           is_cube3(mt);
}

// A stage material whose sprite sheet runs by itself: CustomVector18 present with CustomBoolean9 off, z frames per cell (>= 1), w cells (> 1) that
// fit the sheet's columns x rows (claim ult.shader.sprite-anim)
static bool sprite_anim(const UltMatl1 *mt)
{
    if (!tl_stage_import || !mt || !((mt->has_vec >> 18) & 1) || (((mt->has_bool >> 9) & 1) && mt->bools[9]) || SM_ENV_ONCE("SM_ULT_NOSPRITE")) return false;
    const f32 *c = mt->vec[18];
    return c[0] >= 1.0F && c[1] >= 1.0F && c[2] >= 1.0F && c[3] > 1.0F && c[0] * c[1] >= c[3];
}

// Battlefield's water and falls (the shaders the draw log shows as fragment a1b3a90a... / 4f7f5845... / 3f570e33..., claim ult.shader.water): the base
// colour is the vertex's colorSet1 x2, lifted toward a level z by a mask (Texture0's red x a gain w), then Texture1 and Texture10 laid over by their
// alphas x weights x and y, all x the baked lightmap (Texture9, bake1's uvs) x 8; x, y, z, w are colorSet5 x3 (a mesh's mean here: the stage
// program has no more vertex channels).
static bool is_water3(const UltMatl1 *mt)
{
    return tl_stage_import && mt && mt->shader && strstr(mt->shader, "SFX_PBS_1300003") && mt->tex[0] && mt->tex[1] && mt->tex[10] && mt->tex[9];
}

static bool water_swap(void)   // $SM_ULT_WATERSWAP=1: the water's base from colorSet5 and the weights from colorSet1 (the vertex shader's attribute slots 8 / 9 are not known)
{
    static int v = -1;
    if (v < 0) v = SM_ENV_ONCE("SM_ULT_WATERSWAP") ? atoi(SM_ENV_ONCE("SM_ULT_WATERSWAP")) : 0;
    return v != 0;
}

static _Thread_local f32 tl_water_w[4];   // x, y, z, w of the mesh being imported

// The two-texture effect cards (fire, flash, mist; fragment shader fedb249a..., claim ult.shader.card2): Texture5 and Texture14 mixed by Texture14's alpha x
// colorSet1's alpha x3, x CustomVector3 x CustomVector8 x colorSet5's rgb x2; alpha = Texture5's alpha x colorSet5's alpha x2; premultiplied.
static bool is_card2(const UltMatl1 *mt)
{
    // (the whole SFX_PBS_00000018100x family: the far 0x94100 / 0x90100 cards draw with fragment fedb249a, the opaque 0x80100 / 0x84100 ones (Final
    // Destination's tunnel, the lightning holes) with de407907, the same terms without the premultiplication; PB-GFX-FD3)
    return tl_stage_import && mt && mt->shader && strstr(mt->shader, "SFX_PBS_00000018100") && !mt->tex[0] && mt->tex[5] && mt->tex[14];
}

// Green Greens' sky sphere (SFX_PBS_0800000800008000, fragment 588e3b67...; claim ult.shader.skyball): Texture10 x CustomVector19 and Texture11 (the clouds, uv set 1) x
// CustomVector20 mixed by Texture11's alpha, then x the vertex's multiplier + its add (the vertex shader's fog; here the vertex colour carries a gradient)
static bool is_skyball(const UltMatl1 *mt)
{
    static int on = -1;
    if (on < 0) on = SM_ENV_ONCE("SM_ULT_NOSKYBALL") ? 0 : 1;
    return on && tl_stage_import && mt && mt->shader && strstr(mt->shader, "SFX_PBS_0800000800008000") && !mt->tex[0] && mt->tex[10] && mt->tex[11];
}

// Green Greens' sea (SFX_PBS_0000001a0019c084_far, fragment 21b6bcde...; claim ult.shader.sea-greens): Texture0 (the water) and Texture1 (a layer) mixed by Texture1's
// alpha, times the vertex colour and added to a vertex add; the same two-layer card as above on maps 0 and 1. (The shader also warps Texture0's uv by Texture4's normal x 0.13.)
static bool is_sea(const UltMatl1 *mt)
{
    static int on = -1;
    if (on < 0) on = SM_ENV_ONCE("SM_ULT_NOSEA") ? 0 : 1;
    return on && tl_stage_import && mt && mt->shader && strstr(mt->shader, "SFX_PBS_0000001a0019c084") && mt->tex[0] && mt->tex[1];
}

// Battlefield's pool (and the near falls' water): the "water_near" family (SFX_PBS_000824980181825x), a smooth metal mirror with a rippled normal
// (claim ult.shader.water-near): drawn as a rippled blue (see the stage program in material_draw)
static bool is_wnear(const UltMatl1 *mt)
{
    static int on = -1;
    if (on < 0) on = SM_ENV_ONCE("SM_ULT_NOWNEAR") ? 0 : 1;
    return on && tl_stage_import && mt && mt->shader && strstr(mt->shader, "SFX_PBS_00082498018182") && mt->tex[4] && mt->tex[6];
}

// The dome / cloud layers' weights per vertex (claim ult.shader.dome3-vweights) rather than the mesh's means, on Final Destination (Battlefield's
// sky, whose shaders were not read, measures worse with them: 13.34 -> 13.91 at tick 400); $SM_ULT_DOMEMEANW=1: the means everywhere
static bool dome3_vweights(void)
{
    static int on = -1;
    if (on < 0) on = SM_ENV_ONCE("SM_ULT_DOMEMEANW") ? 0 : 1;
    return on != 0 && tl_fd;
}

// CustomBoolean11 of the layered backdrop programs (fragment constant c9 word 24 of the domes' 06ab17f5 / 34641475, word 20 of the cards'
// fedb249a): the layers add (A + wB B.a B + wC C.a C, in linear light: RM_OP_ADD_LIN) instead of mixing. CustomBoolean2 (word 28 / 23) zeroes the
// premultiplied programs' output alpha (those materials blend One / One). Read on Final Destination (claim ult.shader.layer-add); other stages
// keep the mix. The cards' add is off unless $SM_ULT_CARDADD=1: with it the shooting-star ring (Shader_f_ring01) draws as a whole bright ellipse
// where the game shows a faint partial arc (its constants agree with ours; the cause is open, divergence ult.stage.fd-card-add). The ring itself
// is hidden unless $SM_ULT_FDRING=1 (divergence ult.stage.fd-light-sky-dots).
static bool layer_add(const UltMatl1 *mt) { return tl_fd && ((mt->has_bool >> 11) & 1) && mt->bools[11] && !SM_ENV_ONCE("SM_ULT_NOLAYERADD"); }
static u8 layer_add_op(void) { return SM_ENV_ONCE("SM_ULT_LAYERADD_ENC") ? RM_OP_ADD : RM_OP_ADD_LIN; }   // (research: the sum of the encoded colours)
static bool alpha_zero(const UltMatl1 *mt) { return tl_fd && ((mt->has_bool >> 2) & 1) && mt->bools[2] && !SM_ENV_ONCE("SM_ULT_NOALPHAZERO"); }
// the cards' second layer weighs per vertex (the vertex program's attribute 8 w x3 = colorSet5's alpha x3), as the domes' (claim ult.shader.dome3-vweights)
static bool card2_vweights(void) { return tl_fd && !SM_ENV_ONCE("SM_ULT_CARDMEANW"); }

static bool dome3_blended(const UltMatl1 *mt)
{
    const int f = shader_flags(mt->shader);
    return f >= 0 && (f & SH_PREMUL) != 0;
}

// The material as the stage program (ult_model.h "Materials").
// A fighter's blended mesh with a colour set (claim ult.shader.fighter-vcol-alpha): its alpha is the texture's x colorSet1's alpha x2, as the
// vertex shader doubles the set (claim ult.shader.emission-card). Donkey Kong's lid shade over his eyes (GamemodelShape / alp1, alpha 0 .. 0.38)
// drew as an opaque half-closed lid without it. The colour set's rgb is not applied (left as before).
static bool fighter_vcol_alpha(const UltMatl1 *mt, const UltMeshObj *o)
{
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_ULT_NOVCOLA") != NULL;
    return !off && !tl_stage_import && mt && mt->has_blend && !(mt->blend[0] == 1 && mt->blend[2] == 0) && ult_mesh_find_attr(o, ULT_ATTR_COLOR, "colorSet1");
}

// A fighter's additive glow (PT1231b ULT-CORRIN, claim ult.shader.fighter-glow-vcol): a blended One / One material with no albedo, only an emission map (Texture5),
// over a mesh with a colour set. The colour is the map x colorSet1 x2 (the vertex shader's doubling, as the stages' emission cards: claim ult.shader.emission-card),
// unlit. Corrin's Yato (def_sword_003: a plain white 64 x 64 map over the blade's gems and teeth, colorSet1 pink (0.5, 0.38, 0.47) on the gems, orange (0.25, 0.09, 0)
// on the teeth, black between) drew as a white glow round the whole blade where the game shows pink gems and orange teeth on the gold (sidebyside
// sp_kamui_moves_fx 330; the playtest of 2026-12-31, corrin-fox note 1). SM_ULT_NOGLOWVCOL=1: as before
static bool fighter_vcol_glow(const UltMatl1 *mt, const UltMeshObj *o)
{
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_ULT_NOGLOWVCOL") != NULL;
    return !off && !tl_stage_import && mt && mt->has_blend && mt->blend[0] == 1 && mt->blend[2] == 1 && !mt->tex[0] && mt->tex[5] &&
           ult_mesh_find_attr(o, ULT_ATTR_COLOR, "colorSet1");
}

// A fighter model whose sprite-sheet materials (CustomBoolean9 + CustomVector18) show one cell, as the stages' do: Steve's (fighter/pickel/...) and Terry's
// (fighter/dolly/...: his face's skin_dolly_001_b and alp_dolly_003 are 1 x 2 sheets, CustomVector18 (1, 2, 1, 2); drawn whole, both faces of the sheet lay
// over his one, a dark band across his eyes in the match and on the select screen: the playtest of 2026-12-28, terry 1, against Eden's frames; claim
// ult.dolly.face-sheet) unless $SM_ULT_SPRITE_FIGHTERS says otherwise (1 every fighter, 0 none)
static bool fighter_sprite(const char *dir)
{
    if (tl_stage_import || !dir) return false;
    const char *v = SM_ENV_ONCE("SM_ULT_SPRITE_FIGHTERS");
    if (v && *v) return atoi(v) != 0 && strstr(dir, "fighter/") != NULL;
    return strstr(dir, "fighter/pickel/") != NULL || strstr(dir, "fighter/dolly/") != NULL;
}

static void material_draw(UltFs *fs, const char *dir, const UltMatl1 *mt, const UltMeshObj *o, UltModel *um, RmDraw *d)
{
    UltModelStats *st = &um->st;
    memset(d, 0, sizeof *d);
    for (int k = 0; k < RM_MAPS; k++) {
        d->tex[k] = -1;
        d->texmtx[k][0] = d->texmtx[k][4] = 1.0F;
    }
    d->flags = RM_STAGED | RM_ZTEST | RM_ZWRITE;
    if (tl_stage_import && tl_ufog && mt->label && strstr(mt->label, "A_Punch_All")) d->flags |= RM_FOG;   // the landscape only: the dome and cards sit at other scales here (their f > 0.1 where the game's is 0.003)
    d->chan = RM_CHAN_LIT;
    d->amb[0] = d->amb[1] = d->amb[2] = d->amb[3] = 255;
    if (o->no_ztest) d->flags &= ~(u32)RM_ZTEST;
    if (o->no_zwrite) d->flags &= ~(u32)RM_ZWRITE;
    if (!mt) {   // no material: lit white
        RmStage *s = stage_push(d);
        stage_set(s, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_RAS0C, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE);
        d->flags |= RM_CULL_BACK;
        return;
    }
    if (tl_stage_import && SM_ENV_ONCE("SM_ULT_PAINT") && mt->label && strstr(mt->label, SM_ENV_ONCE("SM_ULT_PAINT"))) {   // research: a material as flat magenta (where is it?)
        RmStage *ps = stage_push(d);
        ps->k[0] = 255, ps->k[1] = 0, ps->k[2] = 255, ps->k[3] = 255;
        stage_set(ps, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE);
        return;
    }
    // Town and City's platform top (claim ult.stage.town-top): `pasted__sfx_INK_shader_UV` has only a cube and a white texture (the carpet's pattern is not in
    // the model files: the game paints it at run time), so it drew as the cube's pale lavender; a flat colour at the game's mean (measured) instead
    if (tl_stage_import && mt->label && strstr(mt->label, "INK_shader") && !SM_ENV_ONCE("SM_ULT_NOTOP")) {
        RmStage *ps = stage_push(d);
        ps->k[0] = 140, ps->k[1] = 96, ps->k[2] = 106, ps->k[3] = 255;
        stage_set(ps, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE);
        return;
    }
    // Town and City's river at night (claim ult.stage.town-river; sfx_river_midnight / river_morning: a mirror of the night cube with the ripple normal map): ours was
    // near black (the cube read dark); a flat colour at the game's mean over the river (measured) until the water shader's reflection is read
    if (tl_stage_import && mt->label && strstr(mt->label, "river_") && (strstr(mt->label, "midnight") || strstr(mt->label, "morning")) && !SM_ENV_ONCE("SM_ULT_NORIVER")) {
        static int rc[3] = { 52, 64, 92 };
        if (SM_ENV_ONCE("SM_ULT_RIVER")) sscanf(SM_ENV_ONCE("SM_ULT_RIVER"), "%d,%d,%d", &rc[0], &rc[1], &rc[2]);
        RmStage *ps = stage_push(d);
        ps->k[0] = (u8)rc[0], ps->k[1] = (u8)rc[1], ps->k[2] = (u8)rc[2], ps->k[3] = 255;
        stage_set(ps, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE);
        return;
    }
    // maps: 0 albedo, 1 layer, 2 emission, 3 emission 2
    static const f32 kIdent[4] = { 1, 1, 0, 0 }, kWhite[4] = { 1, 1, 1, 1 };   // UV transform identity; colour
    const f32 *uvt1 = (mt->has_vec >> 6) & 1 ? mt->vec[6] : kIdent;
    const f32 *uvt2 = (mt->has_vec >> 31) & 1 ? mt->vec[31] : kIdent;
    struct { s32 tex; u8 set; const f32 *uvt; } map[4] = { { -1, 0, uvt1 }, { -1, 1, uvt2 }, { -1, 0, uvt1 }, { -1, 1, uvt2 } };
    s32 base = mt->tex[0] ? 0 : mt->tex[10] ? 10 : -1;
    if (base >= 0) map[0].tex = texture(fs, dir, mt->tex[base], um);
    // a baked-lightmap stage material (Texture0 albedo, Texture9 the lightmap on the mesh's bake1 UVs; no normal / PRM maps): claim ult.stage.baked-light
    static int bnm = -1;   // $SM_ULT_BAKEDNM: lightmapped materials with normal / PRM maps take the baked path too (their bump is dropped)
    if (bnm < 0) bnm = SM_ENV_ONCE("SM_ULT_BAKEDNM") ? atoi(SM_ENV_ONCE("SM_ULT_BAKEDNM")) : 0;
    const bool baked = mt->tex[9] && base >= 0 && !(tl_stage_import && tl_rock_k > 0.0F && mt->label && !strcmp(mt->label, "ShaderfxShader100") && !SM_ENV_ONCE("SM_ULT_ROCKBAKED")) && !mt->tex[1] && (bnm || (tl_stage_import && tl_bake_nm) || (!mt->tex[4] && !mt->tex[6])) && !mt->tex[5] && !mt->tex[14] && !SM_ENV_ONCE("SM_ULT_NOBAKED");
    const bool leafbake = baked && mt->shader && strstr(mt->shader, "200c4080");
    if (mt->tex[1]) map[1].tex = texture(fs, dir, mt->tex[1], um);
    if (baked) map[1].tex = texture(fs, dir, mt->tex[9], um);
    if (mt->tex[5]) map[2].tex = texture(fs, dir, mt->tex[5], um);
    if (mt->tex[14]) map[3].tex = texture(fs, dir, mt->tex[14], um);
    for (int k = 0; k < 4; k++) {
        d->tex[k] = map[k].tex;
        d->texgen[k] = map[k].set ? RM_TG_UV1 : RM_TG_UV0;
        uv_matrix(map[k].uvt, d->texmtx[k]);
        s32 ti = k == 0 ? (base >= 0 ? base : 0) : k == 1 ? 1 : k == 2 ? 5 : 14;
        s32 si = ti <= 15 ? ti : -1;
        if (si >= 0) set_smp(d, k, &mt->smp[si]);
        // a sprite sheet (CustomBoolean9 with CustomVector18 = columns, rows, the cell shown, the cell count; claim ult.shader.sprite-sheet): the first
        // UV set's maps show one cell, uv / (columns, rows) + the cell's corner. The cell is the material's own value (a clip that animates it, as
        // Whispy's blink and blow, is held at its rest frame here: StageSets.hold_mask)
        // (An animated sheet, CustomBoolean9 off, is left as it is here: its mesh's uvs already lie in cell 0, the renderer adds the cell's
        // offset with the clock; sprite_anim, UltUvScroll.sprite)
        // (Steve's own models too: the down smash's lava, anm_def_melt_001 (8, 4, 1, 32) / _002 (4, 5, 7, 20), drew its whole 32-cell sheet on every
        // face, the blocks' texels an eighth of the game's (sp_pickel_steve_moves_fx 845; the playtest of 2026-12-21, steve-fox 5). Other fighters'
        // models are left as they were until checked: $SM_ULT_SPRITE_FIGHTERS=1 applies it to every fighter model, =0 to none. Claim ult.pickel.melt-sprite)
        if ((tl_stage_import || fighter_sprite(dir)) && !map[k].set && ((mt->has_bool >> 9) & 1) && mt->bools[9] && ((mt->has_vec >> 18) & 1) && !SM_ENV_ONCE("SM_ULT_NOSPRITE")) {
            const f32 cols = mt->vec[18][0] >= 1.0F ? mt->vec[18][0] : 1.0F, rows = mt->vec[18][1] >= 1.0F ? mt->vec[18][1] : 1.0F;
            const s32 nc = (s32)cols, cell = (s32)mt->vec[18][2] - (tl_sprite1 && mt->vec[18][2] >= 1.0F ? 1 : 0);
            const f32 cx = (f32)(cell % (nc > 0 ? nc : 1)), cy = (f32)(cell / (nc > 0 ? nc : 1));
            f32 *m = d->texmtx[k];   // (u, v) -> m: u' = m0 u + m2, v' = m4 v + m5 with v flipped (uv_matrix); the cell in the file's (unflipped) v
            m[0] /= cols, m[2] = (m[2] + cx) / cols;
            m[4] /= rows, m[5] = (m[5] + cy) / rows;   // (the file's rows count from the top, as this matrix's v does)
        }
    }
    const bool dome3 = is_dome3(mt);
    if (dome3) {   // maps 0..2: Texture5 (CV6, uv set 0), Texture14 (CV31, set 1), Texture11 (CV32, set 2)
        d->tex[0] = d->tex[2], d->texgen[0] = d->texgen[2], memcpy(d->texmtx[0], d->texmtx[2], sizeof d->texmtx[0]), memcpy(d->wrap[0], d->wrap[2], sizeof d->wrap[0]), d->mip[0] = d->mip[2], d->lod_bias[0] = d->lod_bias[2];
        d->tex[1] = d->tex[3], d->texgen[1] = d->texgen[3], memcpy(d->texmtx[1], d->texmtx[3], sizeof d->texmtx[1]), memcpy(d->wrap[1], d->wrap[3], sizeof d->wrap[1]), d->mip[1] = d->mip[3], d->lod_bias[1] = d->lod_bias[3];
        d->tex[2] = texture(fs, dir, mt->tex[11], um);
        d->texgen[2] = RM_TG_UV2;
        uv_matrix((mt->has_vec >> 32) & 1 ? mt->vec[32] : kIdent, d->texmtx[2]);
        set_smp(d, 2, &mt->smp[11]);
        d->tex[3] = -1;
        if (is_cube3(mt)) {   // the cubes' layers: Texture0, Texture1, Texture10 on uv sets 0..2 (CV6, CV31, CV32)
            static const u8 kSlot[3] = { 0, 1, 10 }, kVec[3] = { 6, 31, 32 }, kGen[3] = { RM_TG_UV0, RM_TG_UV1, RM_TG_UV2 };
            for (int k = 0; k < 3; k++) {
                d->tex[k] = texture(fs, dir, mt->tex[kSlot[k]], um);
                d->texgen[k] = kGen[k];
                uv_matrix((mt->has_vec >> kVec[k]) & 1 ? mt->vec[kVec[k]] : kIdent, d->texmtx[k]);
                set_smp(d, k, &mt->smp[kSlot[k]]);
            }
        }
    }
    const bool skyb = is_skyball(mt), sea = is_sea(mt), water3 = is_water3(mt), card2 = is_card2(mt) || sea, wnear = is_wnear(mt);
    const bool hamon = tl_stage_import && mt->label && strstr(mt->label, "_hamon") && mt->tex[9] && base >= 0 && !SM_ENV_ONCE("SM_ULT_NOHAMON");
    if (water3) {   // maps: 0 Texture0 (CV6, uv set 0), 1 Texture1 (CV31, set 1), 2 Texture10 (CV32, set 2), 3 Texture9 the lightmap (bake1, set 3)
        d->tex[2] = texture(fs, dir, mt->tex[10], um);
        d->texgen[2] = RM_TG_UV2;
        uv_matrix((mt->has_vec >> 32) & 1 ? mt->vec[32] : kIdent, d->texmtx[2]);
        set_smp(d, 2, &mt->smp[10]);
        d->tex[3] = texture(fs, dir, mt->tex[9], um);
        d->texgen[3] = RM_TG_UV3;
        d->texmtx[3][0] = d->texmtx[3][4] = 1.0F, d->texmtx[3][1] = d->texmtx[3][2] = d->texmtx[3][3] = d->texmtx[3][5] = 0.0F;
        set_smp(d, 3, &mt->smp[9]);
    }
    // Lit per pixel (RM_PIXEL): the normal map (Texture4, BC5 xy) and PRM (Texture6: metalness, roughness,
    // ambient occlusion, specular; else CustomVector47 in the same order) on map 0's coordinates, and the
    // rim light (CustomVector14: colour and strength), approximating the game's physically based shaders
    // (claim ult.model.pbr)
    d->flags |= RM_PIXEL;
    d->nrm_tex = mt->tex[4] ? texture(fs, dir, mt->tex[4], um) : -1;
    d->prm_tex = mt->tex[6] ? texture(fs, dir, mt->tex[6], um) : -1;
    d->nrm_uv = d->prm_uv = 0;
    d->pbr[0] = 0.6F, d->pbr[1] = 0.0F, d->pbr[2] = 0.5F;
    if ((mt->has_vec >> 47) & 1) d->pbr[0] = mt->vec[47][1], d->pbr[1] = mt->vec[47][0], d->pbr[2] = mt->vec[47][3];
    // subsurface scattering (skin): CustomVector30.x the strength, CustomVector11 the colour; the PRM's
    // red is then the scattering's mask, not metalness
    if (((mt->has_vec >> 30) & 1) && mt->vec[30][0] > 0.0F) {
        const f32 *c = (mt->has_vec >> 11) & 1 ? mt->vec[11] : (const f32[4]){ 0.3F, 0.05F, 0.0F, 0.0F };
        static f32 k = -1.0F;   // $SM_ULT_SSS: a tuning scale on the strength (presentation only)
        if (k < 0.0F) k = SM_ENV_ONCE("SM_ULT_SSS") ? (f32)atof(SM_ENV_ONCE("SM_ULT_SSS")) : 1.0F;
        d->sss[0] = c[0], d->sss[1] = c[1], d->sss[2] = c[2], d->sss[3] = mt->vec[30][0] * k;
        // the game's structure of the skin (research/ultimate/graphics.md "The fighter shader"); $SM_ULT_SSSMODE=0 the old albedo mix
        static int mode = -1;
        if (mode < 0) mode = SM_ENV_ONCE("SM_ULT_SSSMODE") ? atoi(SM_ENV_ONCE("SM_ULT_SSSMODE")) : 1;
        d->sss2[0] = mt->vec[30][1], d->sss2[1] = (f32)mode;
    }
    // the fighter program's flags (claim ult.shader.fighter-flags; c9 words 19 / 18 / 17 of the dumped program, CustomBoolean 1 / 3 / 4): 1 = PRM.a is not
    // the specular (F0 from the constant 0.1699), 2 = no reflection cube, 4 = no direct specular. A boolean the material lacks is on (the skin and eye programs).
    if (!tl_stage_import && !SM_ENV_ONCE("SM_ULT_NOFLAGS")) {
        const int off1 = ((mt->has_bool >> 1) & 1) && !mt->bools[1], off3 = ((mt->has_bool >> 3) & 1) && !mt->bools[3], off4 = ((mt->has_bool >> 4) & 1) && !mt->bools[4];
        d->sss2[2] = (f32)((off1 ? 1 : 0) | (off3 ? 2 : 0) | (off4 ? 4 : 0));
    }
    if ((mt->has_vec >> 14) & 1) {
        const f32 *r = mt->vec[14];
        d->rim[0] = r[0], d->rim[1] = r[1], d->rim[2] = r[2], d->rim[3] = r[3] * 0.6F;
    }
    // Kalos's stained glass (claim ult.stage.kalos-models): two 8 x 8 grey sparkle layers and CustomVector8 5; the colour is the vertex's
    const bool glass = tl_stage_import && !SM_ENV_ONCE("SM_ULT_NOGLASS") && mt->label && strstr(mt->label, "Glass") && ((mt->has_vec >> 8) & 1) && mt->vec[8][0] > 1.0F && mt->tex[4];
    bool has_base = base >= 0 && !glass, has_emi = mt->tex[5] || mt->tex[14];
    const bool krim = tl_stage_import && tl_kalos && mt->label && strstr(mt->label, "Magic_Light") && !SM_ENV_ONCE("SM_ULT_NOKRIM");
    const bool kframe = tl_stage_import && tl_kalos && mt->label && !strcmp(mt->label, "sfx_29_Stage_FrameTEST_hosoi") && !SM_ENV_ONCE("SM_ULT_NOKFRAME");
    const bool kwin = tl_stage_import && tl_kalos && has_base && has_emi && mt->label && strstr(mt->label, "window_glass") && !SM_ENV_ONCE("SM_ULT_NOKWIN");
    // a fighter's material with no albedo map whose colour is its emission alone is drawn unlit: no light, highlight or reflection cube (claim
    // ult.shader.fighter-emission-only). Mr. Game & Watch is four such layers per mesh (grey, dark grey, black with a normal map and the cube,
    // an empty one): the game's frame is flat black with a grey rim, ours was lit to a shiny white-grey. Pac-Man's ghosts, Toon Link's blush,
    // Fox's visor, Corrin's sword glow and Inkling's empty-ink mark are the others.
    if (!tl_stage_import && !has_base && has_emi && dir && strstr(dir, "fighter/") && !SM_ENV_ONCE("SM_ULT_EMILIT")) d->flags &= ~(u32)RM_PIXEL;
    if (SM_ENV_ONCE("SM_ULT_MATLOG") && strstr(o->name, SM_ENV_ONCE("SM_ULT_MATLOG")))   // debugging: a material's inputs
        fprintf(stderr, "MAT %s %s nidx=%u nverts=%u shader=%s base=%d emi=%d/%d cv3=%d(%.2f %.2f %.2f) cv8=%d(%.2f %.2f %.2f %.2f) cv13=%d(%.2f %.2f %.2f) cv0=%d(%.2f)\n", o->name, mt->label, o->nidx, o->nverts, mt->shader, base, mt->tex[5] != 0, mt->tex[14] != 0,
                (int)((mt->has_vec >> 3) & 1), mt->vec[3][0], mt->vec[3][1], mt->vec[3][2], (int)((mt->has_vec >> 8) & 1), mt->vec[8][0], mt->vec[8][1], mt->vec[8][2], mt->vec[8][3],
                (int)((mt->has_vec >> 13) & 1), mt->vec[13][0], mt->vec[13][1], mt->vec[13][2], (int)(mt->has_vec & 1), mt->vec[0][0]);
    if (SM_ENV_ONCE("SM_ULT_MATLOG") && strstr(o->name, SM_ENV_ONCE("SM_ULT_MATLOG")))
        fprintf(stderr, "MATBLEND %s blend=%d src=%u op=%u dst=%u a2c=%u cull=%u\n", mt->label, (int)mt->has_blend, mt->blend[0], mt->blend[1], mt->blend[2], mt->blend[6], mt->cull),
        fprintf(stderr, "MATTEX %s tex0=%s tex1=%s tex5=%s tex14=%s\n", mt->label, mt->tex[0] ? mt->tex[0] : "-", mt->tex[1] ? mt->tex[1] : "-", mt->tex[5] ? mt->tex[5] : "-", mt->tex[14] ? mt->tex[14] : "-");
    if (SM_ENV_ONCE("SM_ULT_MATLOG") && strstr(o->name, SM_ENV_ONCE("SM_ULT_MATLOG"))) {
        for (u32 i = 0; i < o->nattr; i++) fprintf(stderr, "MATATTR %s usage %u type %u name %s\n", mt->label, o->attr[i].usage, o->attr[i].type, o->attr[i].name ? o->attr[i].name : "-");
        for (int i = 0; i < ULT_MAT_TEX; i++)
            if (mt->tex[i]) fprintf(stderr, "MATTEXN %s Texture%d %s smp wrap %u %u\n", mt->label, i, mt->tex[i], mt->smp[i].wrap_s, mt->smp[i].wrap_t);
        for (int i = 0; i < ULT_MAT_VEC; i++)
            if ((mt->has_vec >> i) & 1) fprintf(stderr, "MATVEC %s CV%d %.3f %.3f %.3f %.3f\n", mt->label, i, mt->vec[i][0], mt->vec[i][1], mt->vec[i][2], mt->vec[i][3]);
        for (int i = 0; i < ULT_MAT_FLOAT; i++)
            if ((mt->has_float >> i) & 1) fprintf(stderr, "MATVEC %s CF%d %.3f\n", mt->label, i, mt->floats[i]);
    }
    u8 prev = 0;
    RmStage *s;
    if (dome3) {
        // fragment 06ab17f5 (opaque) / 34641475 (premultiplied) with their vertex shaders (1691da63, 51a4e7ad, 2d27f9a5; claim ult.shader.dome3):
        // T = mix(mix(Texture5, Texture14, Texture14.a x wB), Texture11, Texture11.a x wC); rgb = T x CV3 x m, m = colorSet1.rgb x2 x CV8 x the
        // scene's gain (c13[0] 0.5 x the colour correction c11[20..22]; the post's x2 cancels the 0.5); alpha = Texture5.a x colorSet1.a x2 x CV8.w;
        // wB = colorSet5.a x3, wC = colorSet5.r x3 (the shader's attribute 8 x3 and 9 x2: colorSet5 is the grey 0..1/3 weight set, colorSet1 the
        // colour). The vertex colour (ult_model_import): rgb = colorSet1.rgb (encoded), a = wB (opaque) or colorSet1.a x2 (premultiplied: wB is then
        // the mesh's mean); wC is the mesh's mean (a stage program has four vertex channels).
        d->chan = RM_CHAN_VTX;
        d->flags &= ~(u32)RM_PIXEL;
        const bool vmul = dome3_blended(mt);
        s = stage_push(d);   // Texture5
        s->map = 0;
        stage_set(s, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_TEXC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_TEXA);
        const u8 s0 = (u8)(d->nstages - 1);
        s = stage_push(d);   // the weight of Texture14: its alpha x wB
        s->map = 1;
        s->k[3] = k8(tl_water_w[3]);
        stage_set(s, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_TEXA, dome3_vweights() ? RM_IN_WTW : vmul ? RM_IN_KA : RM_IN_RAS0A, RM_IN_ZERO);
        const u8 w1 = (u8)(d->nstages - 1);
        const bool ladd = layer_add(mt) && !is_cube3(mt);   // (the cubes' fragments 558aad83 / 2f2ecd2e are not read for the flag)
        s = stage_push(d);
        s->map = 1;
        if (ladd) stage_set(s, RM_IN_ZERO, RM_IN_TEXC, (u8)(RM_IN_STAGEA + w1), (u8)(RM_IN_STAGEC + s0), RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE), s->cclamp = 0, s->cop = layer_add_op();
        else stage_set(s, (u8)(RM_IN_STAGEC + s0), RM_IN_TEXC, (u8)(RM_IN_STAGEA + w1), RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE);
        const u8 s1 = (u8)(d->nstages - 1);
        s = stage_push(d);   // the weight of Texture11: its alpha x wC
        s->map = 2;
        s->k[3] = k8(tl_water_w[0]);
        stage_set(s, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_TEXA, dome3_vweights() ? RM_IN_WTX : RM_IN_KA, RM_IN_ZERO);
        const u8 w2 = (u8)(d->nstages - 1);
        s = stage_push(d);
        s->map = 2;
        if (ladd) stage_set(s, RM_IN_ZERO, RM_IN_TEXC, (u8)(RM_IN_STAGEA + w2), (u8)(RM_IN_STAGEC + s1), RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE), s->cclamp = 0, s->cop = layer_add_op();
        else stage_set(s, (u8)(RM_IN_STAGEC + s1), RM_IN_TEXC, (u8)(RM_IN_STAGEA + w2), RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE);
        prev = (u8)(d->nstages - 1);
        s = stage_push(d);   // the alpha: Texture5's alpha x colorSet1's alpha x2 (the premultiplied variant; the opaque one's is not used)
        stage_set(s, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, (u8)(RM_IN_STAGEA + s0), vmul ? RM_IN_RAS0A : RM_IN_ONE, RM_IN_ZERO);
        const u8 sa = (u8)(d->nstages - 1);
        s = stage_push(d);   // x the vertex's multiplier colorSet1.rgb
        stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + prev), RM_IN_RAS0C, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, (u8)(RM_IN_STAGEA + sa));
        prev = (u8)(d->nstages - 1);
        // the constant gain: CV3 x CV8 x 2 (colorSet1's x2); $SM_ULT_DOMEK scales it (linear light, encoded as k^(1/2.2)); alpha x CV8.w
        static f32 dk = -1.0F;
        if (dk < 0.0F) dk = SM_ENV_ONCE("SM_ULT_DOMEK") ? (f32)atof(SM_ENV_ONCE("SM_ULT_DOMEK")) : 1.0F;
        f32 g[3] = { 1, 1, 1 };
        const u32 gv = is_cube3(mt) ? 13 : 3;   // (the cubes' gain is CustomVector13)
        if ((mt->has_vec >> gv) & 1) g[0] = mt->vec[gv][0], g[1] = mt->vec[gv][1], g[2] = mt->vec[gv][2];
        f32 mx = 0.0F;
        for (int i = 0; i < 3; i++) {
            const f32 c8 = (mt->has_vec >> 8) & 1 ? mt->vec[8][i] : 1.0F;
            g[i] = powf(g[i] * c8 * 2.0F * dk, 1.0F / 2.2F), mx = g[i] > mx ? g[i] : mx;
        }
        const f32 div = mx > 2.0F ? 4.0F : mx > 1.0F ? 2.0F : 1.0F;
        s = stage_push(d);
        s->k[0] = k8(g[0] / div), s->k[1] = k8(g[1] / div), s->k[2] = k8(g[2] / div);
        s->k[3] = k8((mt->has_vec >> 8) & 1 ? mt->vec[8][3] : 1.0F);
        s->cscale = div == 4.0F ? RM_SCALE_4 : div == 2.0F ? RM_SCALE_2 : RM_SCALE_1;
        stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + prev), RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, (u8)(RM_IN_STAGEA + sa), RM_IN_KA, RM_IN_ZERO);
        prev = (u8)(d->nstages - 1);
        um->last_cv8 = (s16)prev;   // (the sets' clips animate CV8: the median dome 0.5 -> 4, the light dome 2.05 -> 1 -> 0.37)
        for (int i = 0; i < 3; i++) um->last_cv8_base[i] = ((mt->has_vec >> gv) & 1 ? mt->vec[gv][i] : 1.0F) * 2.0F * dk;
        um->last_cv8_base[3] = 1.0F;
        // The "80100" variant's vertex shader (51a4e7ad) adds 0.5 x (the colour correction's add c11[24..26] + the scene's clustered point
        // lights at the vertex): a 30 x 12 x 2 grid of cells (c10[140..149]) naming up to two lights each (c15), 48-byte light records (c14:
        // position, cone, colour, radius, direction, length), N.L x a radius falloff (claim ult.shader.dome-plights). On Final Destination the add
        // is 0 and the grid empty in every logged frame of a match except ELEC's own effect lights (red 0.05, radius 468, at the bolts, thousands
        // of units from the domes): nothing is added. (Dropping the constant bluish add fitted before, ult.shader.dome-fogadd: dark-world
        // ticks 300 / 1000 / 2000, rows 60-460, 18.6 / 16.9 / 17.4 -> 16.5 / 13.3 / 15.1.)
    }
    if (SM_ENV_ONCE("SM_ULT_MATLOG") && strstr(o->name, SM_ENV_ONCE("SM_ULT_MATLOG"))) {   // debugging: the uv transforms (CustomVector6 / 31 / 32) and the booleans
        fprintf(stderr, "MATUV %s %s", o->name, mt->label);
        for (int vi = 0; vi < ULT_MAT_VEC; vi++)
            if ((vi == 6 || vi == 18 || vi == 31 || vi == 32 || vi == 33) && ((mt->has_vec >> vi) & 1)) fprintf(stderr, " cv%d(%.4f %.4f %.4f %.4f)", vi, mt->vec[vi][0], mt->vec[vi][1], mt->vec[vi][2], mt->vec[vi][3]);
        fprintf(stderr, " bools");
        for (int bi = 0; bi < ULT_MAT_BOOL; bi++) fprintf(stderr, " %d", ((mt->has_bool >> bi) & 1) ? mt->bools[bi] : -1);
        fprintf(stderr, "\n");
    }
    if (water3) {   // the game's own layering (mesh_gl.c water_frag, claim ult.shader.water-layers): per-vertex weights ride in RmVertex.nrm
        d->chan = RM_CHAN_VTX;
        d->flags &= ~(u32)RM_PIXEL;
        d->flags |= RM_WATER;
        d->nstages = 0;
        d->nrm_uv = 1;   // the water's Texture4 is read at Texture1's (scrolling) coordinates
        static f32 wk = -1.0F;   // $SM_ULT_WATERK: the scene's gain (the vertex shader's 0.52 x the post's 2 = 1.04, less the far sea's fog: a fit)
        if (wk < 0.0F) wk = SM_ENV_ONCE("SM_ULT_WATERK") ? (f32)atof(SM_ENV_ONCE("SM_ULT_WATERK")) : 0.95F;
        d->pbr[0] = mt->tex[4] && ((mt->has_float >> 4) & 1) ? mt->floats[4] : 0.0F;   // CustomFloat 4: the flow distortion of Texture0's lookup (water04: 0.15)
        d->pbr[1] = 1.0F;                                                               // the mask's gain (the draw log: 1)
        d->pbr[2] = wk * ((mt->has_vec >> 8) & 1 ? mt->vec[8][0] : 1.0F);               // the scene's gain x CustomVector8 (the vertex shader's multiplier)
        d->pbr[3] = 0.0F;
        if (!mt->tex[4]) d->nrm_tex = -1;
    }
    if (card2) {   // maps 2 (Texture5, CV6, set 0) and 3 (Texture14, CV31, set 1) as the importer set them; the vertex colour: rgb = colorSet1 x2 (encoded), a = its alpha
        d->chan = RM_CHAN_VTX;
        d->flags &= ~(u32)RM_PIXEL;
        s = stage_push(d);
        s->map = sea ? 0 : 2;
        stage_set(s, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_TEXC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_TEXA);
        const u8 c0 = (u8)(d->nstages - 1);
        s = stage_push(d);   // the mix weight: Texture14's alpha x the mesh's mean colorSet5 alpha x3
        s->map = sea ? 1 : 3;
        s->k[3] = sea ? 255 : k8(tl_water_w[3]);
        stage_set(s, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_TEXA, !sea && card2_vweights() ? RM_IN_WTW : RM_IN_KA, RM_IN_ZERO);
        const u8 cw = (u8)(d->nstages - 1);
        s = stage_push(d);
        s->map = sea ? 1 : 3;
        if (!sea && layer_add(mt) && SM_ENV_ONCE("SM_ULT_CARDADD")) stage_set(s, RM_IN_ZERO, RM_IN_TEXC, (u8)(RM_IN_STAGEA + cw), (u8)(RM_IN_STAGEC + c0), RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE), s->cclamp = 0, s->cop = layer_add_op();
        else stage_set(s, (u8)(RM_IN_STAGEC + c0), RM_IN_TEXC, (u8)(RM_IN_STAGEA + cw), RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE);
        const u8 c1 = (u8)(d->nstages - 1);
        s = stage_push(d);   // the alpha: Texture5's alpha x the vertex's colorSet1 alpha x2 (stored x1: the stage doubles it)
        stage_set(s, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, (u8)(RM_IN_STAGEA + c0), RM_IN_RAS0A, RM_IN_ZERO);
        s->ascale = RM_SCALE_2;
        const u8 ca = (u8)(d->nstages - 1);
        s = stage_push(d);   // x the vertex's multiplier (colorSet1 x2)
        stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + c1), RM_IN_RAS0C, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, (u8)(RM_IN_STAGEA + ca));
        const u8 c2 = (u8)(d->nstages - 1);
        static f32 ck = -1.0F;   // $SM_ULT_CARDK: a scale on the card's gain (CustomVector3 x CustomVector8; linear light)
        if (ck < 0.0F) ck = SM_ENV_ONCE("SM_ULT_CARDK") ? (f32)atof(SM_ENV_ONCE("SM_ULT_CARDK")) : 1.0F;
        f32 g[3] = { 1, 1, 1 };
        f32 ckl = ck;
        {   // the hot cards (CustomVector3 x 8 above 4: Final Destination's fire, x15): the game's frames show amber where the full gain gives yellow-white;
            // a fitted 0.3 (claim ult.stage.fire-card-gain; sweep 0.1 / 0.2 / 0.3 / 0.4 / 1: sky 24.4 / 25.0 / 24.4 / 24.1 / 26.5 at tick 300)
            static f32 hk = -1.0F;
            if (hk < 0.0F) hk = SM_ENV_ONCE("SM_ULT_FIREK") ? (f32)atof(SM_ENV_ONCE("SM_ULT_FIREK")) : 0.3F;
            const f32 e0 = (mt->has_vec >> 3) & 1 ? mt->vec[3][0] : 1.0F, f0 = (mt->has_vec >> 8) & 1 ? mt->vec[8][0] : 1.0F;
            if (tl_fd && e0 * f0 > 4.0F) ckl *= hk;
        }
        for (int i = 0; i < 3; i++) {
            const f32 e = (mt->has_vec >> 3) & 1 ? mt->vec[3][i] : 1.0F, f = (mt->has_vec >> 8) & 1 ? mt->vec[8][i] : 1.0F;
            g[i] = powf(e * f * ckl, 1.0F / 2.2F);
        }
        f32 mx = g[0] > g[1] ? g[0] : g[1];
        if (g[2] > mx) mx = g[2];
        const f32 div = mx > 2.0F ? 4.0F : mx > 1.0F ? 2.0F : 1.0F;
        s = stage_push(d);   // (alpha x CV8.w: the vertex shader's multiplier alpha; the sets' clips fade cards in and out with it)
        s->k[0] = k8(g[0] / div), s->k[1] = k8(g[1] / div), s->k[2] = k8(g[2] / div);
        s->k[3] = k8((mt->has_vec >> 8) & 1 ? mt->vec[8][3] : 1.0F);
        s->cscale = div == 4.0F ? RM_SCALE_4 : div == 2.0F ? RM_SCALE_2 : RM_SCALE_1;
        stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + c2), RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, (u8)(RM_IN_STAGEA + c2), RM_IN_KA, RM_IN_ZERO);
        prev = (u8)(d->nstages - 1);
        um->last_cv8 = (s16)prev;
        for (int i = 0; i < 3; i++) um->last_cv8_base[i] = ((mt->has_vec >> 3) & 1 ? mt->vec[3][i] : 1.0F) * ckl;
        um->last_cv8_base[3] = 1.0F;
    }
    if (skyb) {
        d->chan = RM_CHAN_VTX;
        d->flags &= ~(u32)RM_PIXEL;
        d->tex[1] = texture(fs, dir, mt->tex[11], um);
        d->texgen[1] = RM_TG_UV1;
        uv_matrix(kIdent, d->texmtx[1]);
        set_smp(d, 1, &mt->smp[11]);
        const f32 *c19 = (mt->has_vec >> 19) & 1 ? mt->vec[19] : kWhite, *c20 = (mt->has_vec >> 20) & 1 ? mt->vec[20] : kWhite;
        // the sky colour: the vertex shader's fog add is not read; a gradient from a top colour to a horizon colour by the vertex's elevation (its alpha), fitted to the
        // game's frame ($SM_ULT_SKYTOP / $SM_ULT_SKYHOR "r,g,b" 0-255); Texture10 is a flat white under the CustomVector19 tint
        static int top[3] = { 60, 146, 252 }, hor[3] = { 210, 230, 255 };
        if (SM_ENV_ONCE("SM_ULT_SKYTOP")) sscanf(SM_ENV_ONCE("SM_ULT_SKYTOP"), "%d,%d,%d", &top[0], &top[1], &top[2]);
        if (SM_ENV_ONCE("SM_ULT_SKYHOR")) sscanf(SM_ENV_ONCE("SM_ULT_SKYHOR"), "%d,%d,%d", &hor[0], &hor[1], &hor[2]);
        s = stage_push(d);
        s->map = -1;
        s->k[0] = (u8)top[0], s->k[1] = (u8)top[1], s->k[2] = (u8)top[2], s->k[3] = 255;
        stage_set(s, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE);
        const u8 kt = (u8)(d->nstages - 1);
        s = stage_push(d);   // the elevation weight: the vertex alpha
        s->k[3] = 255;
        stage_set(s, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_RAS0A, RM_IN_KA, RM_IN_ZERO);
        const u8 kw = (u8)(d->nstages - 1);
        s = stage_push(d);   // top -> horizon
        s->map = -1;
        s->k[0] = (u8)hor[0], s->k[1] = (u8)hor[1], s->k[2] = (u8)hor[2], s->k[3] = 255;
        stage_set(s, (u8)(RM_IN_STAGEC + kt), RM_IN_KC, (u8)(RM_IN_STAGEA + kw), RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE);
        const u8 k0 = (u8)(d->nstages - 1);
        (void)c19;
        s = stage_push(d);   // Texture11 x CustomVector20
        s->map = 1;
        s->k[0] = k8(powf(c20[0], 1.0F / 2.2F)), s->k[1] = k8(powf(c20[1], 1.0F / 2.2F)), s->k[2] = k8(powf(c20[2], 1.0F / 2.2F)), s->k[3] = 255;
        stage_set(s, RM_IN_ZERO, RM_IN_TEXC, RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_TEXA, RM_IN_ONE, RM_IN_ZERO);
        const u8 k1 = (u8)(d->nstages - 1);
        s = stage_push(d);   // the mix by Texture11's alpha
        stage_set(s, (u8)(RM_IN_STAGEC + k0), (u8)(RM_IN_STAGEC + k1), (u8)(RM_IN_STAGEA + k1), RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE);
        const u8 k2 = (u8)(d->nstages - 1);
        prev = k2;
    }
    if (hamon) {
        // the foam / spray cards at the falls' feet (fragment 865e8ca4..., claim ult.shader.hamon): Texture0 (waterStream) x CustomVector2-ish tint x the
        // lightmap Texture9 (bg_waters_lit, bake1's uvs) x 8 x a scene vector, then the vertex multiplier / add; alpha = Texture0's x the vertex's. The scene's
        // gain is the water's fit (SM_ULT_WATERK, wk 0.7); premultiplied below.
        d->chan = RM_CHAN_VTX;
        d->flags &= ~(u32)RM_PIXEL;
        s = stage_push(d);
        s->map = 0;
        stage_set(s, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_TEXC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_TEXA);
        const u8 h0 = (u8)(d->nstages - 1);
        s = stage_push(d);
        s->map = 1;
        stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + h0), RM_IN_TEXC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, (u8)(RM_IN_STAGEA + h0));
        const u8 h1 = (u8)(d->nstages - 1);
        static f32 hk = -1.0F;   // $SM_ULT_HAMONK: the foam's gain (linear; the lightmap's 8 x the scene's)
        if (hk < 0.0F) hk = SM_ENV_ONCE("SM_ULT_HAMONK") ? (f32)atof(SM_ENV_ONCE("SM_ULT_HAMONK")) : 2.0F;
        const f32 g = powf(hk, 1.0F / 2.2F), dv = g > 2.0F ? 4.0F : g > 1.0F ? 2.0F : 1.0F;
        s = stage_push(d);
        s->k[0] = s->k[1] = s->k[2] = k8(g / dv), s->k[3] = 255;
        s->cscale = dv == 4.0F ? RM_SCALE_4 : dv == 2.0F ? RM_SCALE_2 : RM_SCALE_1;
        stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + h1), RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, (u8)(RM_IN_STAGEA + h1), RM_IN_RAS0A, RM_IN_ZERO);
        prev = (u8)(d->nstages - 1);
    }
    if (wnear) {
        // Battlefield's pool and its spill (claim ult.shader.water-near; fragments 80c1940e... / ad38a2e1...): a metal (PRM red 1) mirror of roughness 0.04 whose
        // normal is two samples of Texture4 summed: the sky's reflection rippled by the normal. No cube reflection or sun term here: the level is fitted to the
        // game's frame (blue sky, light ripples) from the normal map's green channel.
        d->chan = RM_CHAN_WHITE;
        d->flags &= ~(u32)RM_PIXEL;
        d->tex[0] = texture(fs, dir, mt->tex[4], um);
        static int pool_new = -1;   // $SM_ULT_POOLOLD=1: the palette program below instead of the reflection (mesh_gl.c pool_frag)
        if (pool_new < 0) pool_new = SM_ENV_ONCE("SM_ULT_POOLOLD") ? 0 : 1;
        if (pool_new) {
            static f32 ps = -1.0F, pg = 0.0F, pf = 0.0F, pb = 0.0F, pa = 0.0F;
            if (ps < 0.0F) {
                ps = 0.5F;
                pg = SM_ENV_ONCE("SM_ULT_POOLG") ? (f32)atof(SM_ENV_ONCE("SM_ULT_POOLG")) : 2.4F;
                pf = 0.1F;
                pb = 0.1F;
                pa = 0.0F;
            }
            d->flags |= RM_WATER;
            d->nstages = 0;
            d->tex[1] = d->tex[0];
            d->texgen[1] = RM_TG_UV1;
            memcpy(d->wrap[1], d->wrap[0], sizeof d->wrap[1]), d->mip[1] = d->mip[0], d->lod_bias[1] = d->lod_bias[0];
            d->pbr[0] = ps, d->pbr[1] = pg, d->pbr[2] = pf, d->pbr[3] = 1.0F;
            d->sss[0] = 0.64F, d->sss[1] = 0.76F, d->sss[2] = 0.94F, d->sss[3] = pb;   // the reflection's tint (linear)
            d->sss2[0] = 0.1F;   // the reflection's roughness (the game's PRM 0.04: a mirror; 0.1 fits the ripples' contrast)
            d->rim[0] = 0.27F, d->rim[1] = 0.33F, d->rim[2] = 0.38F;   // the base under the reflection (linear; pool_frag)
            d->rim[3] = strstr(mt->shader, "825d") ? (SM_ENV_ONCE("SM_ULT_SPILLA") ? (f32)atof(SM_ENV_ONCE("SM_ULT_SPILLA")) : 0.5F) : 1.0F;
            (void)pa;
            prev = 0;
        } else {
        s = stage_push(d);   // (green - 0.5) x 4, unclamped
        s->map = 0;
        s->tswap = RM_SWAP(1, 1, 1, 1);
        s->cbias = RM_BIAS_MHALF, s->cscale = RM_SCALE_4, s->cclamp = 0;
        stage_set(s, RM_IN_ZERO, RM_IN_ONE, RM_IN_TEXC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE);
        const u8 r0 = (u8)(d->nstages - 1);
        s = stage_push(d);   // t = 0.5 + that
        stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + r0), RM_IN_ONE, RM_IN_HALF, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE);
        const u8 r1 = (u8)(d->nstages - 1);
        static f32 wnk = -1.0F;   // $SM_ULT_WNEARK: the pool's brightness (0.88 = the fit)
        if (wnk < 0.0F) wnk = SM_ENV_ONCE("SM_ULT_WNEARK") ? (f32)atof(SM_ENV_ONCE("SM_ULT_WNEARK")) : 0.88F;
        s = stage_push(d);   // t x the palette's span
        s->k[0] = k8(0.64F * wnk), s->k[1] = k8(0.76F * wnk), s->k[2] = k8(0.94F * wnk), s->k[3] = 255;
        stage_set(s, RM_IN_ZERO, RM_IN_KC, (u8)(RM_IN_STAGEC + r1), RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE);
        const u8 r2 = (u8)(d->nstages - 1);
        s = stage_push(d);   // + the palette's dark end; alpha: the pool's 1, the spill's 0.7
        s->k[0] = k8(0.27F * wnk), s->k[1] = k8(0.33F * wnk), s->k[2] = k8(0.38F * wnk), s->k[3] = strstr(mt->shader, "825d") ? k8(0.7F) : 255;
        stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + r2), RM_IN_ONE, RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_KA);
        prev = (u8)(d->nstages - 1);
        }
    }
    if (!dome3 && !water3 && !card2 && !wnear && !skyb && !hamon && (has_base || !has_emi)) {
        // albedo
        s = stage_push(d);
        s->map = has_base ? 0 : -1;
        if (has_base) stage_set(s, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_TEXC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_TEXA);
        else stage_set(s, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE);
        prev = (u8)(d->nstages - 1);
        if (kwin && (s = stage_push(d))) {   // Kalos's windows: the albedo's share under their emission (claim ult.stage.kalos-windows)
            s->k[0] = s->k[1] = s->k[2] = k8(kalos_win(mt->label)[0]), s->k[3] = 255;
            stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + prev), RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, (u8)(RM_IN_STAGEA + prev));
            prev = (u8)(d->nstages - 1);
        }
        if (baked) {   // the lightmap over it (a product: the sum with the sun's direct light is done in linear light in the shader, RM_BAKED)
            s = stage_push(d);
            s->map = 1;
            stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + prev), RM_IN_TEXC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, (u8)(RM_IN_STAGEA + prev));
            if (leafbake) {   // claim ult.stage.greens-leaf-lightmap: albedo x lightmap x 4, then a fitted gain (the game's x 8 x c10): no sun term (the dumped fragment shader has no normal)
                static f32 lk = -1.0F;
                if (lk < 0.0F) lk = SM_ENV_ONCE("SM_ULT_LEAFK") ? (f32)atof(SM_ENV_ONCE("SM_ULT_LEAFK")) : 0.9F;
                s->cscale = RM_SCALE_4;
                prev = (u8)(d->nstages - 1);
                s = stage_push(d);
                s->k[0] = s->k[1] = s->k[2] = k8(lk), s->k[3] = 255;
                stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + prev), RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, (u8)(RM_IN_STAGEA + prev));
            }
            prev = (u8)(d->nstages - 1);
            if (!leafbake) {
            d->flags |= RM_BAKED;
            // the dumped vertex shader multiplies the whole sum by colorSet1 x2 (claim ult.shader.baked-vcol): the shader reads v_vcol (RM_CHAN_LIT_VTX)
            static int bvc = -1;
            if (bvc < 0) bvc = SM_ENV_ONCE("SM_ULT_BAKEVC") ? atoi(SM_ENV_ONCE("SM_ULT_BAKEVC")) : 1;
            if (bvc) d->chan = RM_CHAN_LIT_VTX;
            } else d->chan = RM_CHAN_VTX, d->flags &= ~(u32)RM_PIXEL;
        }
        if (mt->tex[1] && !glass) {   // the second layer over it by its alpha
            s = stage_push(d);
            s->map = 1;
            stage_set(s, (u8)(RM_IN_STAGEC + prev), RM_IN_TEXC, RM_IN_TEXA, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO,
                      (u8)(RM_IN_STAGEA + prev));
            prev = (u8)(d->nstages - 1);
        }
        if ((mt->has_vec >> 13) & 1) {   // diffuse colour
            const f32 *c = mt->vec[13];
            if (kframe) {   // Kalos's ring frame (sfx_29_Stage_FrameTEST_hosoi, CustomVector13 1.5): the game's is a light blue-grey, ours a dark grey: CV13 above 1
                // in range (a doubled stage) x a fitted tint (claim ult.stage.kalos-frame; $SM_ULT_KFRAME=r,g,b)
                static f32 ft[3] = { -1.0F, 0.0F, 0.0F };
                if (ft[0] < 0.0F) {
                    ft[0] = 0.85F, ft[1] = 0.95F, ft[2] = 1.13F;
                    if (SM_ENV_ONCE("SM_ULT_KFRAME")) sscanf(SM_ENV_ONCE("SM_ULT_KFRAME"), "%f,%f,%f", &ft[0], &ft[1], &ft[2]);
                }
                s = stage_push(d);
                for (int i = 0; i < 3; i++) s->k[i] = k8(c[i] * ft[i] * 0.5F);
                s->k[3] = 255;
                stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + prev), RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, (u8)(RM_IN_STAGEA + prev));
                s->cscale = RM_SCALE_2;
                prev = (u8)(d->nstages - 1);
            } else if (c[0] != 1.0F || c[1] != 1.0F || c[2] != 1.0F) {
                s = stage_push(d);
                s->k[0] = k8(c[0]), s->k[1] = k8(c[1]), s->k[2] = k8(c[2]), s->k[3] = 255;
                stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + prev), RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO,
                          (u8)(RM_IN_STAGEA + prev));
                prev = (u8)(d->nstages - 1);
            }
        }
        // lit; the sky dome's shader (bg_Sky_*) is unlit: its texture straight, scaled up ($SM_ULT_SKY: 0 lit as before, 1/2/4 the scale)
        static int sky = -1;
        if (sky < 0) sky = SM_ENV_ONCE("SM_ULT_SKY") ? atoi(SM_ENV_ONCE("SM_ULT_SKY")) : 1;
        static int sky_flag = -1;
        if (sky_flag < 0) sky_flag = SM_ENV_ONCE("SM_ULT_SKYFLAG") ? atoi(SM_ENV_ONCE("SM_ULT_SKYFLAG")) : 1;
        // Kalos's stained glass (claim ult.stage.kalos-models): the colour is the vertex's (the textures are 8 x 8 grey sparkle), x CustomVector8 (5); unlit
        if (glass) d->chan = RM_CHAN_VTX, d->flags &= ~(u32)RM_PIXEL;
        // Kalos's ring rim (sfx_32_Magic_Light: a grey noise map on a band r 64 .. 68.6 round the glass, blue in colorSet1 0 .. 0.4 toward its
        // edge, CustomVector8 3): the game's is a glowing blue band, not a lit grey one: unlit, x the vertex colour (claim ult.stage.kalos-rim)
        if (krim) d->chan = RM_CHAN_VTX, d->flags &= ~(u32)RM_PIXEL;
        if (baked && !leafbake) {
            // (no lit stage: the shader lights it)
        } else if (sky && mt->label && (strstr(mt->label, "bg_Sky") || strstr(mt->label, "sfx_00_sky") || strstr(mt->label, "SFX_sky"))) {   // (Battlefield's dome, Smashville's)
            const f32 sg = ult_sky_gain() * (tl_stage_import && tl_sky_k > 0.0F ? tl_sky_k : 1.0F);
            if (strstr(mt->label, "bg_Sky")) d->flags |= RM_SKYGLOW;
            s = stage_push(d);
            static f32 sb = -1.0F;   // the share of the sky's brightness the bloom may see (alpha 0.125 = all of it; postfx.c)
            if (sb < 0.0F) sb = SM_ENV_ONCE("SM_ULT_SKYBLOOM") ? (f32)atof(SM_ENV_ONCE("SM_ULT_SKYBLOOM")) : 1.0F;   // (all of it since the game's glare: claim ult.post.sky-no-bloom)
            static f32 bt[3] = { 0.93F, 0.95F, 1.0F };   // Battlefield's dome: 15 / 10 % less red / green than the texture x gain (claim ult.stage.bf-dome-tint; encoded, a fit: the dome's own fog is not read)
            if (SM_ENV_ONCE("SM_ULT_BFDOMET")) sscanf(SM_ENV_ONCE("SM_ULT_BFDOMET"), "%f,%f,%f", &bt[0], &bt[1], &bt[2]);
            const bool bft = tl_stage_import && tl_ufog;
            s->k[0] = k8(sg * 0.5F * (bft ? bt[0] : 1.0F)), s->k[1] = k8(sg * 0.5F * (bft ? bt[1] : 1.0F)), s->k[2] = k8(sg * 0.5F * (bft ? bt[2] : 1.0F)), s->k[3] = sky_flag ? k8(sb * 0.125F) : 255;
            // alpha 0 marks the sky for the bloom's bright pass (postfx.c: the sky is shown at the game's brightness but doesn't glow onto the
            // fighters); the dome is opaque, nothing reads its alpha
            stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + prev), RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO,
                      sky_flag ? RM_IN_KA : (u8)(RM_IN_STAGEA + prev));
            s->cscale = RM_SCALE_2;
            prev = (u8)(d->nstages - 1);
        } else if (fighter_vcol_alpha(mt, o)) {   // lit, alpha x the vertex's (colorSet1.a x2; rgb stored white)
        if (SM_ENV_ONCE("SM_ULT_VCOLALOG")) fprintf(stderr, "VCOLA %s %s %s\n", dir, o->name, mt->label ? mt->label : "?");   // debugging: which meshes take it
        d->chan = RM_CHAN_LIT_VTX;
        s = stage_push(d);
        stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + prev), RM_IN_RAS0C, RM_IN_ZERO, RM_IN_ZERO, (u8)(RM_IN_STAGEA + prev), RM_IN_RAS0A, RM_IN_ZERO);
        prev = (u8)(d->nstages - 1);
        } else {
        const u8 alb = prev;
        s = stage_push(d);
        stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + prev), RM_IN_RAS0C, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO,
                  (u8)(RM_IN_STAGEA + prev));
        prev = (u8)(d->nstages - 1);
        if (krim && (s = stage_push(d))) {   // the rim's grey sparkle under its blue: + the map x a constant level ($SM_ULT_KRIMK)
            static f32 rk = -1.0F;
            if (rk < 0.0F) rk = SM_ENV_ONCE("SM_ULT_KRIMK") ? (f32)atof(SM_ENV_ONCE("SM_ULT_KRIMK")) : 0.5F;
            s->k[0] = k8(rk * 0.85F), s->k[1] = k8(rk * 0.92F), s->k[2] = k8(rk), s->k[3] = 255;
            stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + alb), RM_IN_KC, (u8)(RM_IN_STAGEC + prev), RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, (u8)(RM_IN_STAGEA + prev));
            prev = (u8)(d->nstages - 1);
        }
        }
    }
    if (!dome3 && !card2 && !wnear && !skyb && has_emi) {
        const f32 *e = (mt->has_vec >> 3) & 1 ? mt->vec[3] : kWhite;
        f32 ek[3] = { e[0], e[1], e[2] };
        for (int i = 0; i < 3; i++) ek[i] = ek[i] > 1.0F ? powf(ek[i], 1.0F / 2.2F) : ek[i];   // (linear gain -> encoded, as the final colour's)
        {   // the stage scene's scale over the emission materials ($SM_ULT_EMIG, linear; claim ult.stage.emission-scale; a stage's own fit when it has one)
            // a fighter's emission layer is added at the scene buffer's own scale c11[90] = 1 (Fox on Final Destination and Battlefield: the draw log of fragment
            // program f718e96a, 69822323; claim ult.shader.fighter-emission), not the stages' 2.1
            const bool fighter_emi = !tl_stage_import && dir && strstr(dir, "fighter/") && !SM_ENV_ONCE("SM_ULT_NOFEMI");
            const f32 eg = fighter_emi ? 1.0F : kwin ? kalos_win(mt->label)[1] : tl_emi_scale > 0.0F && !SM_ENV_ONCE("SM_ULT_EMIG") ? tl_emi_scale : ult_stage_scale();
            f32 k = powf(eg, 1.0F / 2.2F);
            if (tl_stage_import && mt->label && strstr(mt->label, "A_Punch_All")) k *= SM_ENV_ONCE("SM_ULT_PUNCHK") ? (f32)atof(SM_ENV_ONCE("SM_ULT_PUNCHK")) : tl_punch_k > 0.0F ? tl_punch_k : 1.0F;
            if (tl_stage_import && tl_norfair && mt->label && !strcmp(mt->label, "ShaderfxShader82") && !SM_ENV_ONCE("SM_ULT_NOWFALL")) {   // the lava columns: orange, not the texture's yellow
                static f32 wk[4] = { -1.0F };
                if (wk[0] < 0.0F) {
                    wk[0] = 0.12F, wk[1] = 1.24F, wk[2] = 0.91F, wk[3] = 1.07F;
                    if (SM_ENV_ONCE("SM_ULT_WFALL")) sscanf(SM_ENV_ONCE("SM_ULT_WFALL"), "%f,%f,%f,%f", &wk[0], &wk[1], &wk[2], &wk[3]);
                }
                k = powf(wk[0], 1.0F / 2.2F);
                for (int i = 0; i < 3; i++) ek[i] *= wk[1 + i];
            }
            if (tl_stage_import && tl_ufog && !SM_ENV_ONCE("SM_ULT_NOCRYSTAL") && !strncmp(o->name, "crystal_emi", 11)) {   // Battlefield's crystals: darker and bluer than the emission scale gives (claim ult.stage.bf-crystal; a fit, linear per channel)
                static f32 ck[3] = { 0.55F, 0.70F, 0.80F };
                if (SM_ENV_ONCE("SM_ULT_CRYSTALK")) sscanf(SM_ENV_ONCE("SM_ULT_CRYSTALK"), "%f,%f,%f", &ck[0], &ck[1], &ck[2]);
                for (int i = 0; i < 3; i++) ek[i] *= powf(ck[i], 1.0F / 2.2F);
            }
            if (tl_stage_import && tl_ps2 && mt->label && !strcmp(mt->label, "sfx_light_S01Box") && !SM_ENV_ONCE("SM_ULT_NOPS2L")) {   // the flood lights' faces (Light01_D1M)
                static f32 lk = -1.0F;
                if (lk < 0.0F) lk = SM_ENV_ONCE("SM_ULT_PS2LK") ? (f32)atof(SM_ENV_ONCE("SM_ULT_PS2LK")) : 4.0F;
                k *= powf(lk, 1.0F / 2.2F);
            }
            for (int i = 0; i < 3; i++) ek[i] *= k;
        }
        f32 mx = ek[0] > ek[1] ? ek[0] : ek[1];
        if (ek[2] > mx) mx = ek[2];
        // the emission scale can exceed 1: the constant scaled into range and the stage scaled back (x2, x4), and above 4 a second stage
        // scales again (x2, x4), so every channel keeps its own gain. Battlefield's blue platform lines are CustomVector3 (0, 6.846, 15):
        // with one doubled stage green and blue both stopped at 2 and the lines came out cyan and a third as bright (claim
        // ult.stage.emission-const-range). $SM_ULT_EMIRANGE=0: the single doubled stage.
        static int erange = -1;
        if (erange < 0) erange = SM_ENV_ONCE("SM_ULT_EMIRANGE") ? atoi(SM_ENV_ONCE("SM_ULT_EMIRANGE")) : 1;
        u8 sc = mx > 1.0F ? RM_SCALE_2 : RM_SCALE_1;
        f32 div = mx > 1.0F ? 2.0F : 1.0F;
        u8 sc2 = RM_SCALE_1;
        if (erange && mx > 2.0F) {
            sc = RM_SCALE_4, div = 4.0F;
            if (mx > 4.0F && d->nstages + 2 < RM_STAGES) sc2 = mx > 8.0F ? RM_SCALE_4 : RM_SCALE_2, div *= mx > 8.0F ? 4.0F : 2.0F;
        }
        bool first = d->nstages == 0;
        s32 em = mt->tex[5] ? 2 : 3;
        s = stage_push(d);
        s->map = (s8)em;
        s->k[0] = k8(ek[0] / div), s->k[1] = k8(ek[1] / div), s->k[2] = k8(ek[2] / div), s->k[3] = 255;
        stage_set(s, RM_IN_ZERO, RM_IN_TEXC, RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_TEXA);
        s->cscale = sc;
        u8 emi = (u8)(d->nstages - 1);
        um->last_emi = (s16)emi;   // (the stage whose constant the material animation rewrites)
        if (sc2 != RM_SCALE_1 && (s = stage_push(d))) {   // the rest of the gain
            s->k[0] = s->k[1] = s->k[2] = s->k[3] = 255;
            stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + emi), RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, (u8)(RM_IN_STAGEA + emi));
            s->cscale = sc2;
            emi = (u8)(d->nstages - 1);
        }
        if (mt->tex[5] && mt->tex[14]) {   // the second emission over the first by its alpha
            s = stage_push(d);
            s->map = 3;
            stage_set(s, (u8)(RM_IN_STAGEC + emi), RM_IN_TEXC, RM_IN_TEXA, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO,
                      (u8)(RM_IN_STAGEA + emi));
            emi = (u8)(d->nstages - 1);
        }
        if (!first) {   // lit albedo + emission; alpha: albedo's x emission's
            s = stage_push(d);
            stage_set(s, (u8)(RM_IN_STAGEC + emi), (u8)(RM_IN_STAGEC + emi), RM_IN_ZERO, (u8)(RM_IN_STAGEC + prev), RM_IN_ZERO,
                      (u8)(RM_IN_STAGEA + prev), (u8)(RM_IN_STAGEA + emi), RM_IN_ZERO);
        }
        prev = (u8)(d->nstages - 1);
        // a stage's effect card (emission only): tinted and faded by its vertex colour (the fire's orange, the cards' soft edges)
        static int vc = -1;
        if (vc < 0) vc = SM_ENV_ONCE("SM_ULT_VCOL") ? atoi(SM_ENV_ONCE("SM_ULT_VCOL")) : 1;
        if (vc && ((tl_stage_import && !has_base) || fighter_vcol_glow(mt, o)) && (s = stage_push(d))) {
            d->chan = RM_CHAN_VTX;
            d->flags &= ~(u32)RM_PIXEL;   // the staged path, unlit: the pixel path's RAS0 is the lit diffuse
            stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + prev), RM_IN_RAS0C, RM_IN_ZERO, RM_IN_ZERO, (u8)(RM_IN_STAGEA + prev), RM_IN_RAS0A, RM_IN_ZERO);
            static f32 hot = -1.0F;   // $SM_ULT_HOTK: the vertex stage's scale on cards whose CustomVector8 gain is above 4 (the fire's 15); tuning
            if (hot < 0.0F) hot = SM_ENV_ONCE("SM_ULT_HOTK") ? (f32)atof(SM_ENV_ONCE("SM_ULT_HOTK")) : 2.0F;
            if (hot > 1.5F && (mt->has_vec >> 8 & 1) && mt->vec[8][0] > 4.0F) s->cscale = hot > 3.0F ? RM_SCALE_4 : RM_SCALE_2;
            // the vertex shader doubles colorSet1's alpha as well as its colour (claim ult.shader.emission-card): alpha x 2
            static int vca = -1;
            if (vca < 0) vca = SM_ENV_ONCE("SM_ULT_VCA") ? atoi(SM_ENV_ONCE("SM_ULT_VCA")) : 0;
            if (vca == 1 || (vca == 2 && mt->has_blend && mt->blend[0] == 1 && mt->blend[2] == 1)) s->ascale = RM_SCALE_2;
            prev = (u8)(d->nstages - 1);
        }
    }
    // the final colour (up to 4x: the constant scaled into range, the stage scaled back), and the
    // Pokemon Stadium 2's big screen layers (Texture5 moniter01_D1M, the live picture: claim ult.stage.ps2-screen): opaque. The picture's alpha is
    // the scene's own (the sky marks itself for the bloom), which let the night sky behind show through the layers' premultiplied blend
    if (tl_stage_import && tl_ps2 && mt->tex[5] && !strcmp(mt->tex[5], "moniter01_D1M_col") && (s = stage_push(d))) {
        stage_set(s, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, (u8)(RM_IN_STAGEC + prev), RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE);
        prev = (u8)(d->nstages - 1);
    }
    // minimum alpha
    // Pokemon Stadium 2's lit metal (the phong / NORMEXP custom shaders): CustomVector8 is not a colour gain there (20 on the framework; claim ult.stage.ps2-models)
    const bool phong = tl_stage_import && mt->label && (strstr(mt->label, "NORMEXP") || strstr(mt->label, "_ADD_")) && !SM_ENV_ONCE("SM_ULT_NOPHONG");
    // (a stage's material keeps the stage even at CV8 = 1: its set's clip may animate CV8, ult_stage_anim_apply)
    bool v8 = !dome3 && !water3 && !card2 && !wnear && !skyb && !hamon && !phong && ((mt->has_vec >> 8) & 1) &&
              (tl_stage_import || mt->vec[8][0] != 1.0F || mt->vec[8][1] != 1.0F || mt->vec[8][2] != 1.0F || mt->vec[8][3] != 1.0F);
    bool a1 = ((mt->has_vec >> 0) & 1) && mt->vec[0][0] >= 0.999F;
    if (v8 || a1) {
        s = stage_push(d);
        if (s) {
            f32 cg[4];   // the stages scale encoded colour: a linear gain k above 1 is k^(1/2.2) there (HDR: x15 stays x15 in linear light)
            for (int i = 0; i < 4; i++) cg[i] = v8 ? mt->vec[8][i] : 1.0F;
            if (mt->label && strstr(mt->label, "Glass") && tl_stage_import && !SM_ENV_ONCE("SM_ULT_NOGLASS")) {   // Kalos's glass: the game adds the room's cube and a glow ($SM_ULT_GLASSK scales the gain)
                // (0.25 under the cube's reflection below, which carries the panes' light: fitted with it on the game's frame of stage_look_kalos 300;
                // 0.6 without it; Kalos 2.0 with its panes' linear colour set and the reflection at 0.15: the panes' mean colour (126, 155, 198) ->
                // (96, 131, 202) against the game's (92, 138, 196))
                const f32 gk = SM_ENV_ONCE("SM_ULT_GLASSK") ? (f32)atof(SM_ENV_ONCE("SM_ULT_GLASSK")) : SM_ENV_ONCE("SM_ULT_NOGLASSREFL") ? 0.6F : tl_kalos ? 2.0F : 0.25F;
                for (int i = 0; i < 3; i++) cg[i] *= gk;
            }
            for (int i = 0; i < 3; i++) cg[i] = cg[i] > 1.0F ? powf(cg[i], 1.0F / 2.2F) : cg[i];
            const f32 *c = cg;
            f32 mx = c[0] > c[1] ? c[0] : c[1];
            if (c[2] > mx) mx = c[2];
            f32 div = mx > 2.0F ? 4.0F : mx > 1.0F ? 2.0F : 1.0F;
            s->cscale = div == 4.0F ? RM_SCALE_4 : div == 2.0F ? RM_SCALE_2 : RM_SCALE_1;
            s->k[0] = k8(c[0] / div), s->k[1] = k8(c[1] / div), s->k[2] = k8(c[2] / div), s->k[3] = k8(v8 ? c[3] : 1.0F);
            stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + prev), RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO,
                      a1 ? RM_IN_ONE : (u8)(RM_IN_STAGEA + prev), RM_IN_KA, RM_IN_ZERO);
            prev = (u8)(d->nstages - 1);
            if (v8 && tl_stage_import) {
                um->last_cv8 = (s16)prev;
                for (int i = 0; i < 3; i++) um->last_cv8_base[i] = mt->vec[8][i] != 0.0F ? (cg[i] > 1.0F ? powf(cg[i], 2.2F) : cg[i]) / mt->vec[8][i] : 1.0F;
                um->last_cv8_base[3] = 2.0F;   // (this stage encodes a gain only above 1)
            }
        }
    }
    // premultiplied alpha: the program multiplies its colour by its alpha (the shader list says so;
    // without it, a blend whose source factor is one: ONE / INV_SRC_ALPHA and additive ONE / ONE)
    int shf = shader_flags(mt->shader);
    bool blended = mt->has_blend && !(mt->blend[0] == 1 && mt->blend[2] == 0);
    bool premul = shf >= 0 ? (shf & SH_PREMUL) != 0 : blended && mt->blend[0] == 1;
    if (premul && !water3 && (s = stage_push(d))) {
        stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + prev), (u8)(RM_IN_STAGEA + prev), RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO,
                  RM_IN_ZERO, (u8)(RM_IN_STAGEA + prev));
        prev = (u8)(d->nstages - 1);
        if ((dome3 || (card2 && !sea)) && alpha_zero(mt)) {
            s->ain[3] = RM_IN_ZERO;   // (the colour keeps its alpha factor; the blend adds it)
            // An additive layer's alpha is a factor on its light: applied in linear light (RM_OP_ADD_LIN: the encoded colour x alpha^(1 / 2.2)).
            // On the encoded colour a card of alpha 0.12 and gain 20 (the light -> dark lightning: CustomVector3 4 x CustomVector8 5.1, alpha
            // keyed to 0.118) could add at most 0.12 and did not show; the game's adds 2.4 x its texture (claim ult.shader.additive-premul).
            if (!SM_ENV_ONCE("SM_ULT_NOPREMULLIN") && (card2 || SM_ENV_ONCE("SM_ULT_PREMULLIN_DOME"))) s->cop = RM_OP_ADD_LIN;
        }
    }
    // blending, alpha test, culling, pass
    if (mt->has_blend && !(mt->blend[0] == 1 && mt->blend[2] == 0)) {
        d->flags |= RM_BLEND;
        d->blend_src = rm_blend_factor(mt->blend[0]);
        d->blend_dst = rm_blend_factor(mt->blend[2]);
        st->blend++;
    }
    // a planar-reflection water surface (Texture10 bound to the reflection pass's target, which has no name: Fountain of Dreams' pool): the
    // reflection is the mirrored set drawn under it (UltStageAnim.mirror), so the surface goes over it as a translucent sheen of its own
    // ripples (claim ult.stage.fountain-reflection; the game's Fresnel and ripple distortion of the reflection are not modelled)
    if (tl_stage_import && mt->tex[10] && !mt->tex[10][0] && (s = stage_push(d))) {
        static f32 ra = -1.0F;   // $SM_ULT_REFLA: the sheen's opacity
        if (ra < 0.0F) ra = SM_ENV_ONCE("SM_ULT_REFLA") ? (f32)atof(SM_ENV_ONCE("SM_ULT_REFLA")) : 0.45F;
        s->k[0] = k8(0.75F), s->k[1] = k8(0.85F), s->k[2] = k8(1.0F), s->k[3] = k8(ra);
        stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + prev), RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_KA);
        prev = (u8)(d->nstages - 1);
        d->flags |= RM_BLEND;
        d->blend_src = RM_BF_SRC_ALPHA, d->blend_dst = RM_BF_INV_SRC_ALPHA;
        d->layer = 1;
    }
    if (tl_decal_import) d->flags |= RM_DECAL;   // (cards laid on another set's faces: Smashville's window lights on the town's windows)
    // Smashville's window cards (sfx_17_window_light: an 8 x 8 white map x colorSet1; 17 of 30 cards are near black, the windows whose light is off,
    // the Able Sisters' among them): the game shows the house's own window there, so a card adds its light rather than covering the window (the
    // dark ones drew as brown panes, one as a grey triangle by the shop's door; claim ult.stage.sv-window-add)
    // (x a fitted share, $SM_ULT_SVADDK: added whole the lit windows burned white over their frames)
    if (tl_decal_import && mt->label && !strcmp(mt->label, "sfx_17_window_light") && !SM_ENV_ONCE("SM_ULT_NOSVADD")) {
        d->flags |= RM_BLEND, d->blend_src = RM_BF_ONE, d->blend_dst = RM_BF_ONE;
        static f32 ak = -1.0F;
        if (ak < 0.0F) ak = SM_ENV_ONCE("SM_ULT_SVADDK") ? (f32)atof(SM_ENV_ONCE("SM_ULT_SVADDK")) : 0.35F;   // (MAE: 0.25 best, 0.35 keeps the lit panes nearer the game's yellow)
        if ((s = stage_push(d))) {
            s->k[0] = s->k[1] = s->k[2] = k8(ak), s->k[3] = 255;
            stage_set(s, RM_IN_ZERO, (u8)(RM_IN_STAGEC + prev), RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, (u8)(RM_IN_STAGEA + prev));
            prev = (u8)(d->nstages - 1);
        }
    }
    if ((shf >= 0 && (shf & SH_DISCARD)) || (mt->has_blend && mt->blend[6])) {
        d->flags |= RM_ALPHA_TEST;
        d->alpha_ref = 0.5F;
        // an emission-only card of a stage (no Texture0: WarioWare's hand-drawn room lines) is a thin stroke that the mip chain thins below 0.5
        // wherever the card is minified (the side walls' strokes broke into dashes); the game keeps them whole (claim ult.stage.card-alpha-ref)
        if (tl_stage_import && !mt->tex[0] && mt->tex[5]) d->alpha_ref = 0.15F;
        st->alpha_test++;
    }
    // the fighters' sun shadow on an unlit stage material (claim ult.shadow.stage-recv): the programs whose id has bit 27 bind the filtered
    // shadow map and multiply their colour by clamp(P^4 + the scene's floor) (Dream Land's 46c4b43a / 39ca45ae / b6de6f70); the others don't
    if (tl_stage_import && !(d->flags & (RM_PIXEL | RM_BAKED)) && shader_id_bit(mt->shader, 27)) d->flags |= RM_SHADOW_RECV;
    u32 cull = mt->has_raster ? mt->cull : 0;
    if (cull == 0) d->flags |= RM_CULL_BACK;
    else if (cull == 1) d->flags |= RM_CULL_FRONT;
    const char *tag = strrchr(mt->shader, '_');
    if (tag && (!strcmp(tag, "_sort") || !strcmp(tag, "_far") || !strcmp(tag, "_near"))) {
        d->layer = 1;
        st->xlu_pass++;
    }
    if (mt->smp[0].mag == 0 && mt->smp[0].min == 0) d->flags |= RM_FILTER_POINT;
}

// --- model import -------------------------------------------------------------------------------------

typedef struct SlotKey { u16 joint[4]; u16 w[4]; u8 n, inv; } SlotKey;

typedef struct SlotMap {
    u32 cap, n;
    SlotKey *k;
    u16 *slot;
} SlotMap;

static u32 key_hash(const SlotKey *k) { return rm_hash(0, k, sizeof *k); }

static u16 slot_for(SlotMap *sm, RmSkin *skin, const RmInfl *infl, u32 n)
{
    SlotKey k;
    memset(&k, 0, sizeof k);
    k.n = (u8)n;
    k.inv = infl[0].inv_bind;
    for (u32 i = 0; i < n; i++) k.joint[i] = infl[i].joint, k.w[i] = (u16)(infl[i].weight * 65535.0F + 0.5F);
    if (sm->n * 2 >= sm->cap) {
        u32 nc = sm->cap ? sm->cap * 2 : 1024;
        SlotKey *nk = calloc(nc, sizeof *nk);
        u16 *ns = malloc(sizeof *ns * nc);
        for (u32 i = 0; i < nc; i++) ns[i] = 0xFFFF;
        for (u32 i = 0; i < sm->cap; i++)
            if (sm->slot[i] != 0xFFFF) {
                u32 h = key_hash(&sm->k[i]) & (nc - 1);
                while (ns[h] != 0xFFFF) h = (h + 1) & (nc - 1);
                nk[h] = sm->k[i], ns[h] = sm->slot[i];
            }
        free(sm->k);
        free(sm->slot);
        sm->k = nk, sm->slot = ns, sm->cap = nc;
    }
    u32 h = key_hash(&k) & (sm->cap - 1);
    while (sm->slot[h] != 0xFFFF) {
        if (!memcmp(&sm->k[h], &k, sizeof k)) return sm->slot[h];
        h = (h + 1) & (sm->cap - 1);
    }
    // a new blend: the weights as quantised (they sum to 1 within 1e-4)
    RmInfl q[4];
    for (u32 i = 0; i < n; i++) q[i] = infl[i], q[i].joint = k.joint[i], q[i].weight = (f32)k.w[i] / 65535.0F;
    u16 s = rm_skin_slot(skin, q, n);
    sm->k[h] = k, sm->slot[h] = s, sm->n++;
    return s;
}

static s32 bone_index(const UltModel *m, const char *name)
{
    for (u32 b = 0; b < m->nbones; b++)
        if (!strcmp(m->bone[b].name, name)) return (s32)b;
    return -1;
}

static void grow_bounds(Vec3 *mn, Vec3 *mx, Vec3 p, bool *first)
{
    if (*first) {
        *mn = *mx = p;
        *first = false;
        return;
    }
    if (p.x < mn->x) mn->x = p.x;
    if (p.y < mn->y) mn->y = p.y;
    if (p.z < mn->z) mn->z = p.z;
    if (p.x > mx->x) mx->x = p.x;
    if (p.y > mx->y) mx->y = p.y;
    if (p.z > mx->z) mx->z = p.z;
}

static s8 snorm8(f32 v)
{
    f32 r = v * 127.0F;
    r = r > 127.0F ? 127.0F : r < -127.0F ? -127.0F : r;
    return (s8)(r >= 0.0F ? r + 0.5F : r - 0.5F);
}

// `label` is one of the comma-separated names of `list`
static bool list_has(const char *list, const char *label)
{
    const size_t n = strlen(label);
    for (const char *p = list; p && *p;) {
        const char *e = strchr(p, ',');
        const size_t k = e ? (size_t)(e - p) : strlen(p);
        if (k == n && !strncmp(p, label, n)) return true;
        p = e ? e + 1 : NULL;
    }
    return false;
}

static bool import_mesh(UltFs *fs, UltModel *m, const UltModl *md, const UltMesh *me, const UltMatl *ma, const u8 *draw)
{
    SlotMap sm = { 0 };
    bool first = true;
    u32 maxw = 64;
    u8 *nw = NULL;
    struct { u16 bone; f32 w; } *vw = NULL;
    m->nmesh = 0;
    m->mesh = calloc(me->nobj ? me->nobj : 1, sizeof *m->mesh);
    for (u32 oi = 0; oi < me->nobj; oi++) {
        const UltMeshObj *o = &me->obj[oi];
        UltModelMesh *mm = &m->mesh[m->nmesh++];
        snprintf(mm->name, sizeof mm->name, "%s", o->name);
        // the visibility key (ssbh_data strip_mesh_name_tags): up to "_VIS" or "_O_", else without "Shape"
        snprintf(mm->vis, sizeof mm->vis, "%s", o->name);
        char *v = strstr(mm->vis, "_VIS"), *oo = strstr(mm->vis, "_O_");
        if (v || oo) *(v && (!oo || v < oo) ? v : oo) = 0;
        else if (strlen(mm->vis) > 5 && !strcmp(mm->vis + strlen(mm->vis) - 5, "Shape")) mm->vis[strlen(mm->vis) - 5] = 0;
        mm->draw = draw ? draw[oi] : 1;
        if (tl_stage_import && SM_ENV_ONCE("SM_ULT_HIDE") && strstr(o->name, SM_ENV_ONCE("SM_ULT_HIDE"))) mm->draw = 0;   // debugging: hide a stage mesh by name
        mm->sub = o->sub;
        mm->part = -1;
        mm->emi_stage = -1;
        mm->cv8_stage = -1;
        const UltModlEntry *en = NULL;
        for (u32 k = 0; k < md->n && !en; k++)
            if (md->e[k].sub == o->sub && !strcmp(md->e[k].mesh, o->name)) en = &md->e[k];
        const UltMatl1 *mt = en ? ult_matl_find(ma, en->mat) : NULL;
        UltMatl1 mclip;
        if (mt && tl_matclip) {   // the material's animated vectors at the held frame (a season's colours, uv offsets and cells)
            mclip = *mt;
            for (u32 t = 0; t < tl_matclip->n; t++) {
                const UltMatTrack *tr = &tl_matclip->t[t];
                if (tr->vec >= ULT_MAT_VEC || !mt->label || strcmp(tr->node, mt->label)) continue;
                ult_matanim_at(tr, tl_matclip_frame, mclip.vec[tr->vec]);
                mclip.has_vec |= 1ULL << tr->vec;
            }
            mt = &mclip;
        }
        if (!mt) m->st.no_mat++;
        if (!mt && tl_stage_import && SM_ENV_ONCE("SM_ULT_MATLOG")) fprintf(stderr, "NOMAT %s mat=%s\n", o->name, en ? en->mat : "(no entry)");
        if (mt && tl_stage_import && tl_ink_hide && mt->label && strstr(mt->label, "INK_shader")) mm->draw = 0;
        // Final Destination's light-world shooting-star ring (starsingShape, Shader_f_ring01) is left out for now: ours draws its bands as rows of
        // round dots, white and large over the light domes, where the game shows a faint partial arc (divergence ult.stage.fd-light-sky-dots).
        // $SM_ULT_FDRING=1 draws it again.
        if (mt && tl_stage_import && tl_fd && mt->label && !strcmp(mt->label, "Shader_f_ring01") && !SM_ENV_ONCE("SM_ULT_FDRING")) mm->draw = 0;
        // A stage mesh of material "castshadow" only casts the stage's shadow (Final Destination's shadow_end_ring_set: castshadow_end_ringShape, a
        // 15-vertex outline of the platform's underside with an emissive white map): the game never shows it in the picture. Drawn, its edge showed as a
        // white streak along the platform's lower rim wherever the rim's seams let it through (claim ult.stage.castshadow-hidden; sp_cloud_moves_fx,
        // sp_fox_moves_fx, pt_kirby_dair 400). $SM_ULT_CASTSHADOWDRAW=1 draws it again.
        if (mt && tl_stage_import && mt->label && !strcmp(mt->label, "castshadow") && !SM_ENV_ONCE("SM_ULT_CASTSHADOWDRAW")) mm->draw = 0;
        if (mt && tl_stage_import && SM_ENV_ONCE("SM_ULT_HIDEMAT") && mt->label && list_has(SM_ENV_ONCE("SM_ULT_HIDEMAT"), mt->label)) mm->draw = 0;   // debugging: hide stage meshes by their material's label (a comma list of exact labels)
        if (tl_stage_import && SM_ENV_ONCE("SM_ULT_HIDEMESH") && strstr(mm->name, SM_ENV_ONCE("SM_ULT_HIDEMESH"))) mm->draw = 0;   // debugging: or by its own name
        if (mt && tl_stage_import && SM_ENV_ONCE("SM_ULT_ONLYMAT") && !(mt->label && strstr(mt->label, SM_ENV_ONCE("SM_ULT_ONLYMAT")))) mm->draw = 0;   // debugging: draw only the stage meshes whose material label contains this
        snprintf(mm->mat, sizeof mm->mat, "%s", en ? en->mat : "");
        const UltMeshAttr *ap = ult_mesh_find_attr(o, ULT_ATTR_POS, NULL);
        const UltMeshAttr *an = ult_mesh_find_attr(o, ULT_ATTR_NRM, NULL);
        const UltMeshAttr *au0 = ult_mesh_find_attr(o, ULT_ATTR_UV, "map1");
        const UltMeshAttr *au1 = ult_mesh_find_attr(o, ULT_ATTR_UV, "uvSet");
        if (mt && mt->tex[9] && ult_mesh_find_attr(o, ULT_ATTR_UV, "bake1")) au1 = ult_mesh_find_attr(o, ULT_ATTR_UV, "bake1");   // the baked lightmap's UVs
        if (!au0) au0 = ult_mesh_find_attr(o, ULT_ATTR_UV, NULL);
        const UltMeshAttr *au2w = NULL, *au3w = NULL;   // the water's third and fourth uv sets (uvSet1, bake1)
        if (is_water3(mt)) {
            au1 = ult_mesh_find_attr(o, ULT_ATTR_UV, "uvSet");
            au2w = ult_mesh_find_attr(o, ULT_ATTR_UV, "uvSet1");
            au3w = ult_mesh_find_attr(o, ULT_ATTR_UV, "bake1");
        }
        if (!au1) au1 = au0;
        const UltMeshAttr *ac = ult_mesh_find_attr(o, ULT_ATTR_COLOR, NULL);
        if (!ap || !o->nverts || !o->nidx) continue;
        // Inkling's ink overlay (inkMesh*: drawn only while a fighter or the stage is inked) is left out
        if (!strncmp(o->name, "inkMesh", 7)) {
            m->st.ink++;
            continue;
        }
        bool mfirst = true;
        f32 rmin[3] = { 1e30F, 1e30F, 1e30F }, rmax[3] = { -1e30F, -1e30F, -1e30F };   // (the mesh's own coordinates, for MATBOUNDS)
        // per-vertex influences
        s32 parent = bone_index(m, o->parent);
        free(nw);
        free(vw);
        nw = calloc(o->nverts, 1);
        vw = calloc((size_t)o->nverts * 8, sizeof *vw);
        if (o->rig >= 0) {
            const UltMeshRig *rg = &me->rig[o->rig];
            for (u32 b = 0; b < rg->nbones; b++) {
                s32 bi = bone_index(m, rg->bone[b].bone);
                if (bi < 0) continue;
                for (u32 k = 0; k < rg->bone[b].nw; k++) {
                    const u8 *p = rg->bone[b].w + 6 * k;
                    u32 vi = (u32)p[0] | (u32)p[1] << 8;
                    f32 w;
                    memcpy(&w, p + 2, 4);
                    if (vi >= o->nverts || !(w > 0.0F)) continue;
                    if (nw[vi] < 8) vw[vi * 8 + nw[vi]].bone = (u16)bi, vw[vi * 8 + nw[vi]].w = w, nw[vi]++;
                }
            }
            m->st.skinned++;
        } else {
            m->st.parented++;
        }
        const bool dome3 = is_dome3(mt);
        const bool water3 = is_water3(mt), card2 = is_card2(mt) || is_sea(mt);
        if (water3 || card2 || dome3) {   // the mesh's mean colorSet5 x3 (the layers' weights x, y, the level z, the mask's gain w)
            const UltMeshAttr *a5 = ult_mesh_find_attr(o, ULT_ATTR_COLOR, water_swap() && !card2 ? "colorSet1" : "colorSet5");
            f64 sum[4] = { 0, 0, 0, 0 };
            for (u32 vi = 0; a5 && vi < o->nverts; vi++) {
                f32 c5[4];
                ult_mesh_attr(me, o, a5, vi, c5);
                for (int k = 0; k < 4; k++) sum[k] += c5[k];
            }
            for (int k = 0; k < 4; k++) tl_water_w[k] = o->nverts ? (f32)(sum[k] / o->nverts * 3.0) : 0.0F;
            if (SM_ENV_ONCE("SM_ULT_MATLOG") && strstr(o->name, SM_ENV_ONCE("SM_ULT_MATLOG")) && SM_ENV_ONCE("SM_ULT_WSTAT")) {   // per-channel min / mean / max of colorSet1 (x2) and colorSet5 (x3)
                for (int cs = 0; cs < 2; cs++) {
                    const UltMeshAttr *ax = ult_mesh_find_attr(o, ULT_ATTR_COLOR, cs ? "colorSet5" : "colorSet1");
                    f32 lo[4] = { 9, 9, 9, 9 }, hi[4] = { -9, -9, -9, -9 };
                    f64 sm[4] = { 0, 0, 0, 0 };
                    for (u32 vi = 0; ax && vi < o->nverts; vi++) {
                        f32 c[4];
                        ult_mesh_attr(me, o, ax, vi, c);
                        for (int k = 0; k < 4; k++) lo[k] = c[k] < lo[k] ? c[k] : lo[k], hi[k] = c[k] > hi[k] ? c[k] : hi[k], sm[k] += c[k];
                    }
                    fprintf(stderr, "WSTAT %s %s", o->name, cs ? "cs5" : "cs1");
                    for (int k = 0; k < 4; k++) fprintf(stderr, " [%.2f %.2f %.2f]", lo[k], o->nverts ? sm[k] / o->nverts : 0.0, hi[k]);
                    fprintf(stderr, "\n");
                }
            }
            if (SM_ENV_ONCE("SM_ULT_MATLOG") && strstr(o->name, SM_ENV_ONCE("SM_ULT_MATLOG")))
                fprintf(stderr, "WATERW %s %s x %.3f y %.3f z %.3f w %.3f\n", o->name, mt->label, tl_water_w[0], tl_water_w[1], tl_water_w[2], tl_water_w[3]);
        }
        RmDraw tmpl;
        m->last_emi = -1;
        m->last_cv8 = -1;
        material_draw(fs, m->dir, mt, o, m, &tmpl);
        {   // (CustomVector31 as maps 1 and 3's uv transform, material_draw's ordinary layout: the eyes' animated gaze, ult_fighter_model_eye_uv)
            static const f32 kId[4] = { 1, 1, 0, 0 };
            mm->uv31 = mt && !tl_stage_import && !is_dome3(mt) && !is_water3(mt);
            mm->uv31_anim = 0;
            memcpy(mm->cv31, mt && ((mt->has_vec >> 31) & 1) ? mt->vec[31] : kId, sizeof mm->cv31);
            mm->shade_anim = 0;   // (the draw's own shading values: ult_fighter_model_eye_shade starts from them)
            memcpy(mm->sss0, tmpl.sss, sizeof mm->sss0), memcpy(mm->sss20, tmpl.sss2, sizeof mm->sss20);
        }
        mm->emi_stage = m->last_emi;
        mm->cv8_stage = m->last_cv8;
        memcpy(mm->cv8_base, m->last_cv8_base, sizeof mm->cv8_base);
        mm->nscroll = 0;
        // the maps whose uv translation the game scrolls with the clock: CustomVector6 / 31 / 32 with CustomBoolean 5 / 6 / 7. The three-layer domes
        // and clouds (maps 0..2 = CV6 / 31 / 32) scroll on Final Destination, where their vertex programs and constants were read (claim
        // ult.stage.fd-uv-scroll); other stages' domes are left as they were.
        const bool d3 = mt && is_dome3(mt);
        if (tl_uvscroll && mt && (!d3 || tl_fd)) {
            const bool w3 = is_water3(mt), wn = is_wnear(mt);
            for (int k = 0; k < 4; k++) {
                const int cv = d3 ? (k == 0 ? 6 : k == 1 ? 31 : 32) : k == 0 || (k == 2 && !w3) ? 6 : k == 1 || k == 3 ? 31 : 32, bi = cv == 6 ? 5 : cv == 31 ? 6 : 7;
                if ((k == 3 && (w3 || d3)) || (wn && k != 0)) continue;
                if (tmpl.tex[k] < 0 || !((mt->has_vec >> cv) & 1) || !((mt->has_bool >> bi) & 1) || !mt->bools[bi]) continue;
                const f32 *c = mt->vec[cv];
                if (c[2] == 0.0F && c[3] == 0.0F) continue;
                UltUvScroll *us = &mm->scroll[mm->nscroll++];
                us->map = (u8)k, us->s[0] = c[0], us->s[1] = c[1], us->v[0] = c[2], us->v[1] = c[3];
            }
        }
        // a fixed sheet's cell (the static path above) that the set's clip may animate: stage_matanim_load binds its track
        if (tl_stage_import && ((mt->has_bool >> 9) & 1) && mt->bools[9] && ((mt->has_vec >> 18) & 1) && !SM_ENV_ONCE("SM_ULT_NOSPRITE") && !SM_ENV_ONCE("SM_ULT_NOSPRITECLIP"))
            for (int k = 0; k < 4 && mm->nscroll < 4; k++)
                if (tmpl.tex[k] >= 0 && tmpl.texgen[k] == RM_TG_UV0) {
                    UltUvScroll *us = &mm->scroll[mm->nscroll++];
                    memset(us, 0, sizeof *us);
                    us->map = (u8)k, us->sprite = 2;
                    us->sp[0] = mt->vec[18][0] >= 1.0F ? mt->vec[18][0] : 1.0F, us->sp[1] = mt->vec[18][1] >= 1.0F ? mt->vec[18][1] : 1.0F;
                    us->sp[3] = tl_sprite1 ? 1.0F : 0.0F;
                    us->sp[2] = mt->vec[18][2] - (tl_sprite1 && mt->vec[18][2] >= 1.0F ? 1.0F : 0.0F);
                }
        if (sprite_anim(mt))
            for (int k = 0; k < 4 && mm->nscroll < 4; k++)
                if (tmpl.tex[k] >= 0 && tmpl.texgen[k] == RM_TG_UV0) {
                    UltUvScroll *us = &mm->scroll[mm->nscroll++];
                    memset(us, 0, sizeof *us);
                    us->map = (u8)k, us->sprite = 1;
                    memcpy(us->sp, mt->vec[18], sizeof us->sp);
                }
        u32 part = rm_part_begin(&m->rm);
        RmDraw *d = rm_push_draw(&m->rm);
        *d = tmpl;
        d->first = m->rm.nv;
        u32 ntri = o->nidx / 3;
        RmVertex *out = rm_push_verts(&m->rm, ntri * 3);
        u32 bad = 0;
        // (the debugging switches read once a mesh, not once a vertex: getenv scans the whole environment, and on Windows that
        // was 500 ms of a fighter's 650 ms import; research/perf/ult_lock_css.md)
        const char *e_vc = SM_ENV_ONCE("SM_ULT_VCLOG"), *e_uv = SM_ENV_ONCE("SM_ULT_UVLOG"), *e_mat = SM_ENV_ONCE("SM_ULT_MATLOG");
        const bool vclog = e_vc && strstr(o->name, e_vc), uvlog = e_uv && strstr(o->name, e_uv), uvall = uvlog && SM_ENV_ONCE("SM_ULT_UVALL"),
                   matlog = e_mat && strstr(o->name, e_mat);
        for (u32 i = 0; i < ntri * 3; i++) {
            u64 at = (u64)o->idx_off + (u64)i * (o->idx32 ? 4 : 2);
            u32 vi = 0;
            if (at + (o->idx32 ? 4 : 2) <= me->ibsize)
                vi = o->idx32 ? (u32)me->ib[at] | (u32)me->ib[at + 1] << 8 | (u32)me->ib[at + 2] << 16 | (u32)me->ib[at + 3] << 24
                              : (u32)me->ib[at] | (u32)me->ib[at + 1] << 8;
            if (vi >= o->nverts) vi = 0, bad++;
            RmVertex *rv = &out[i];
            memset(rv, 0, sizeof *rv);
            f32 p[4], n[4] = { 0, 1, 0, 0 }, t0[4] = { 0 }, t1[4] = { 0 };
            ult_mesh_attr(me, o, ap, vi, p);
            if (an) ult_mesh_attr(me, o, an, vi, n);
            if (au0) ult_mesh_attr(me, o, au0, vi, t0);
            if (au1) ult_mesh_attr(me, o, au1, vi, t1);
            rv->pos[0] = p[0], rv->pos[1] = p[1], rv->pos[2] = p[2];
            for (int k = 0; k < 3; k++) rmin[k] = p[k] < rmin[k] ? p[k] : rmin[k], rmax[k] = p[k] > rmax[k] ? p[k] : rmax[k];
            rv->uv0[0] = t0[0], rv->uv0[1] = t0[1];
            rv->uv1[0] = t1[0], rv->uv1[1] = t1[1];
            if (vclog && i % 97 == 0) {   // debugging: a mesh's colorSet1
                f32 cc[4] = { -1, -1, -1, -1 };
                const UltMeshAttr *ac = ult_mesh_find_attr(o, ULT_ATTR_COLOR, "colorSet1");
                if (ac) ult_mesh_attr(me, o, ac, vi, cc);
                fprintf(stderr, "VC %s %s %.2f %.2f %.2f %.2f\n", o->name, mt ? mt->label : "?", cc[0], cc[1], cc[2], cc[3]);
            }
            if (uvlog && (uvall || (i < 24 && i % 3 == 0))) fprintf(stderr, "UV %s %s p %.1f %.1f %.1f uv0 %.2f %.2f uv1 %.2f %.2f\n", o->name, mt ? mt->label : "?", p[0], p[1], p[2], t0[0], t0[1], t1[0], t1[1]);
            rv->nrm[0] = snorm8(n[0]), rv->nrm[1] = snorm8(n[1]), rv->nrm[2] = snorm8(n[2]);
            rv->color[0] = rv->color[1] = rv->color[2] = rv->color[3] = 255;
            if (is_skyball(mt)) {   // the elevation of the vertex seen from the sphere's centre: 1 at the horizon, 0 at $SM_ULT_SKYE and above
                static f32 ek = -1.0F;
                if (ek < 0.0F) ek = SM_ENV_ONCE("SM_ULT_SKYE") ? (f32)atof(SM_ENV_ONCE("SM_ULT_SKYE")) : 0.22F;
                const f32 len = sqrtf(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
                f32 e = len > 1e-6F ? p[1] / len : 0.0F, f = 1.0F - e / ek;
                f = f < 0.0F ? 0.0F : f > 1.0F ? 1.0F : f;
                rv->color[3] = k8(f);
            } else if (card2) {   // rgb = colorSet1 x2 (encoded; the multiplier), a = its alpha (the stage doubles it)
                f32 c1[4] = { 0.5F, 0.5F, 0.5F, 0.5F };
                const UltMeshAttr *a1 = ult_mesh_find_attr(o, ULT_ATTR_COLOR, "colorSet1");
                if (a1) ult_mesh_attr(me, o, a1, vi, c1);
                for (int k = 0; k < 3; k++) rv->color[k] = k8(powf(c1[k] * 2.0F > 1.0F ? 1.0F : c1[k] * 2.0F, 1.0F / 2.2F));
                rv->color[3] = k8(c1[3]);
                if (card2_vweights()) {   // (RmVertex.nrm w x 1/2, RM_IN_WTW: the card is unlit, its normal is not read)
                    f32 c5[4] = { 0, 0, 0, 0 };
                    const UltMeshAttr *a5 = ult_mesh_find_attr(o, ULT_ATTR_COLOR, "colorSet5");
                    if (a5) ult_mesh_attr(me, o, a5, vi, c5);
                    const f32 wb = c5[3] * 1.5F;
                    rv->nrm[0] = rv->nrm[1] = rv->nrm[2] = 0;
                    rv->nrm[3] = (s8)lroundf((wb < 0.0F ? 0.0F : wb > 1.0F ? 1.0F : wb) * 127.0F);
                }
            } else if (water3) {   // the base colour (colorSet1 x2, linear: stored encoded) and the third and fourth uv sets
                f32 t2[4] = { 0 }, t3[4] = { 0 }, c4[4] = { 0.5F, 0.5F, 0.5F, 0.5F };
                const UltMeshAttr *a1 = ult_mesh_find_attr(o, ULT_ATTR_COLOR, water_swap() ? "colorSet5" : "colorSet1");
                if (a1) ult_mesh_attr(me, o, a1, vi, c4);
                if (au2w) ult_mesh_attr(me, o, au2w, vi, t2);
                if (au3w) ult_mesh_attr(me, o, au3w, vi, t3);
                {   // the layers' weights x, y, the level z and the mask's gain w (colorSet5 x3), per vertex, stored x 1/2 in RmVertex.nrm (RM_WATER)
                    f32 c5[4] = { 0, 0, 0, 0 };
                    const UltMeshAttr *a5v = ult_mesh_find_attr(o, ULT_ATTR_COLOR, water_swap() ? "colorSet1" : "colorSet5");
                    if (a5v) ult_mesh_attr(me, o, a5v, vi, c5);
                    for (int k = 0; k < 4; k++) {
                        f32 w = c5[k] * 1.5F;
                        rv->nrm[k] = (s8)lroundf((w < 0.0F ? 0.0F : w > 1.0F ? 1.0F : w) * 127.0F);
                    }
                }
                for (int k = 0; k < 3; k++) rv->color[k] = k8(powf(c4[k] * 2.0F > 1.0F ? 1.0F : c4[k] * 2.0F, 1.0F / 2.2F));
                rv->color[3] = k8(c4[3] * 2.0F);
                rv->uv2[0] = t2[0], rv->uv2[1] = t2[1], rv->uv3[0] = t3[0], rv->uv3[1] = t3[1];
            } else if (dome3) {   // the dome's vertex colour (material_draw): rgb = colorSet1 (encoded; the multiplier, x2 in the stage), a = colorSet5.a x3
                // (the second layer's weight) or, premultiplied, colorSet1.a x2 (the alpha); the third uv set
                const UltMeshAttr *a1 = ult_mesh_find_attr(o, ULT_ATTR_COLOR, "colorSet1");
                const UltMeshAttr *au2 = ult_mesh_find_attr(o, ULT_ATTR_UV, "uvSet1");
                f32 c4[4] = { 0, 0, 0, 0 }, t2[4] = { 0 };
                if (a1) ult_mesh_attr(me, o, a1, vi, c4);
                if (au2) ult_mesh_attr(me, o, au2, vi, t2);
                f32 c5[4] = { 0, 0, 0, 0 };
                const UltMeshAttr *a5 = ult_mesh_find_attr(o, ULT_ATTR_COLOR, "colorSet5");
                if (a5) ult_mesh_attr(me, o, a5, vi, c5);
                for (int k = 0; k < 3; k++) rv->color[k] = k8(c4[k] > 0.0F ? powf(c4[k], 1.0F / 2.2F) : 0.0F);
                rv->color[3] = dome3_blended(mt) ? k8(c4[3] * 2.0F) : k8(c5[3] * 3.0F);
                rv->uv2[0] = t2[0], rv->uv2[1] = t2[1];
                if (dome3_vweights()) {   // the layers' weights per vertex, as the vertex shader passes them (colorSet5 x3: wC = r, wB = a), stored x 1/2 in
                    // RmVertex.nrm x / w (RM_IN_WTX / WTW; the dome is unlit, its normal is not read)
                    const f32 wc = c5[0] * 1.5F, wb = c5[3] * 1.5F;
                    rv->nrm[0] = (s8)lroundf((wc < 0.0F ? 0.0F : wc > 1.0F ? 1.0F : wc) * 127.0F), rv->nrm[1] = rv->nrm[2] = 0;
                    rv->nrm[3] = (s8)lroundf((wb < 0.0F ? 0.0F : wb > 1.0F ? 1.0F : wb) * 127.0F);
                }
            } else if (ac) {
                f32 c4[4];
                ult_mesh_attr(me, o, ac, vi, c4);
                // WarioWare's floor: the programs without bit 19 (Tile1, pipe00) don't tint by colorSet1 (its blue would turn the panels' pink squares dark blue)
                if (tl_sprite1 && mt && !mt->tex[0] && !shader_id_bit(mt->shader, 19)) c4[0] = c4[1] = c4[2] = 0.5F;
                // the colour set is linear light; the stage programs work in encoded colour (alpha stays)
                for (int k = 0; k < 4; k++) rv->color[k] = k8(k < 3 && c4[k] > 0.0F ? powf(c4[k], 1.0F / 2.2F) : c4[k]);
                // Kalos's floor panes (sfx_34_Glass4_bl): the colour set as it is, not encoded: the game's panes are deep blues and purples, the
                // encoded set (0.02 -> 0.17) washed them pastel (claim ult.stage.kalos-glass; 0.4545 the old encoding)
                if (tl_stage_import && tl_kalos && mt && mt->label && strstr(mt->label, "Glass4")) {
                    const f32 vp = 1.0F;
                    for (int k = 0; k < 3; k++) rv->color[k] = k8(c4[k] > 0.0F ? powf(c4[k], vp) : 0.0F);
                }
                if (fighter_vcol_glow(mt, o)) {   // (material_draw: the glow's colour, colorSet1 x2 (linear, then encoded as the stage programs work))
                    const UltMeshAttr *a1 = ult_mesh_find_attr(o, ULT_ATTR_COLOR, "colorSet1");
                    if (a1 != ac) ult_mesh_attr(me, o, a1, vi, c4);
                    for (int k = 0; k < 3; k++) {
                        const f32 c2 = c4[k] * 2.0F;
                        rv->color[k] = k8(c2 <= 0.0F ? 0.0F : c2 >= 1.0F ? 1.0F : powf(c2, 1.0F / 2.2F));
                    }
                    rv->color[3] = k8(c4[3] * 2.0F);
                } else if (fighter_vcol_alpha(mt, o)) {   // (material_draw: colorSet1's alpha x2, the colour white)
                    const UltMeshAttr *a1 = ult_mesh_find_attr(o, ULT_ATTR_COLOR, "colorSet1");
                    if (a1 != ac) ult_mesh_attr(me, o, a1, vi, c4);
                    rv->color[0] = rv->color[1] = rv->color[2] = 255, rv->color[3] = k8(c4[3] * 2.0F);
                }
                if (matlog && i < 30 && i % 3 == 0) fprintf(stderr, "VCOL %s %s type=%u %.2f %.2f %.2f %.2f\n", o->name, ac->name, ac->type, c4[0], c4[1], c4[2], c4[3]);
            }
            if (matlog && i < 90 && i % 3 == 0)   // debugging: every colour set
                for (u32 q = 0; q < o->nattr; q++)
                    if (o->attr[q].usage == ULT_ATTR_COLOR) {
                        f32 c4[4];
                        ult_mesh_attr(me, o, &o->attr[q], vi, c4);
                        fprintf(stderr, "VCALL %s[%s] %s %.3f %.3f %.3f %.3f\n", o->name, mt && mt->label ? mt->label : "?", o->attr[q].name ? o->attr[q].name : "-", c4[0], c4[1], c4[2], c4[3]);
                    }
            RmInfl infl[4];
            u32 ni = 0;
            if (o->rig >= 0 && nw[vi]) {
                // the heaviest 4, renormalised
                u32 cnt = nw[vi];
                if (cnt > maxw) cnt = maxw;
                if (cnt > m->st.max_infl) m->st.max_infl = cnt;
                if (cnt > 4 && i % 3 == 0) m->st.over4++;
                for (u32 a = 0; a < cnt && ni < 4; a++) {
                    u32 best = 0;
                    f32 bw = -1.0F;
                    for (u32 c = 0; c < cnt; c++)
                        if (vw[vi * 8 + c].w > bw) {
                            bool used = false;
                            for (u32 z = 0; z < ni; z++) used |= infl[z].joint == vw[vi * 8 + c].bone;
                            if (!used) bw = vw[vi * 8 + c].w, best = c;
                        }
                    if (bw < 0.0F) break;
                    infl[ni++] = (RmInfl){ vw[vi * 8 + best].bone, 1, 0, bw };
                }
                f32 sum = 0.0F;
                for (u32 z = 0; z < ni; z++) sum += infl[z].weight;
                for (u32 z = 0; z < ni; z++) infl[z].weight /= sum > 0.0F ? sum : 1.0F;
                // a canonical order: by joint
                for (u32 a = 1; a < ni; a++)
                    for (u32 c = a; c > 0 && infl[c].joint < infl[c - 1].joint; c--) {
                        RmInfl t = infl[c];
                        infl[c] = infl[c - 1];
                        infl[c - 1] = t;
                    }
            } else if (o->rig >= 0) {
                // a skinned object's vertex without weights: it stays in model space (the root)
                if (i % 3 == 0) m->st.unbound++;
                infl[ni++] = (RmInfl){ 0, 1, 0, 1.0F };
            } else if (parent >= 0 || tl_stage_import) {
                infl[ni++] = (RmInfl){ (u16)(parent >= 0 ? parent : 0), 0, 0, 1.0F };
            } else {
                // a fighter-folder mesh parented to no joint (its parent name empty: Kirby's Samus helmet visor, samus_eye_NORMAL_O_OBJ) is in model
                // space, like a skinned vertex without weights: the root joint's bind (rotated on the helmet model) put the visor sideways inside the
                // helmet (claim ult.model.unparented-mesh). Stage sets keep the root's bind (Pokemon Stadium's backdrop buildings are placed by it, x 10).
                infl[ni++] = (RmInfl){ 0, 1, 0, 1.0F };
            }
            rv->bone = slot_for(&sm, &m->skin, infl, ni);
            // rest-pose position for the bounds
            Vec3 pw = { 0, 0, 0 };
            for (u32 z = 0; z < ni; z++) {
                const UltModelBone *bb = &m->bone[infl[z].joint];
                RmMtx34 mx = bb->bind;
                if (infl[z].inv_bind) mtx_mul(&bb->bind, &m->skin.inv_bind[infl[z].joint], &mx);
                Vec3 q = mtx_apply(&mx, (Vec3){ p[0], p[1], p[2] });
                pw.x += q.x * infl[z].weight, pw.y += q.y * infl[z].weight, pw.z += q.z * infl[z].weight;
            }
            grow_bounds(&m->bmin, &m->bmax, pw, &first);
            grow_bounds(&mm->bmin, &mm->bmax, pw, &mfirst);
        }
        (void)bad;
        // a mirrored set's dome (Fountain of Dreams' reflection set has its own starry sphere, 1150 units across): drawn without the depth buffer
        // it would cover the reflection, and the stage's own sky is already behind it
        if (tl_mirror_import && mm->bmax.x - mm->bmin.x > 600.0F) mm->draw = 0;
        if (SM_ENV_ONCE("SM_ULT_MATLOG") && strstr(o->name, SM_ENV_ONCE("SM_ULT_MATLOG")))
            fprintf(stderr, "MATBOUNDS %s[%s] min %.1f %.1f %.1f max %.1f %.1f %.1f\n", o->name, mm->mat, mm->bmin.x, mm->bmin.y, mm->bmin.z, mm->bmax.x, mm->bmax.y, mm->bmax.z),
        fprintf(stderr, "MATRAW %s min %.1f %.1f %.1f max %.1f %.1f %.1f parent %s\n", o->name, rmin[0], rmin[1], rmin[2], rmax[0], rmax[1], rmax[2], o->parent ? o->parent : "-");
        d = &m->rm.d[m->rm.nd - 1];
        d->count = ntri * 3;
        // Kalos's glass floor (sfx_34_Glass4_bl: a dark Texture0, the panes' colours in colorSet1, Texture4 a crackled normal map, Texture7 the hall's
        // cube; claim ult.stage.kalos-glass): the game's panes show the hall's cube through the crackle on top of their colour. A second draw of the
        // same triangles adds it: pool_frag's normal-mapped reflection of the stage's cube (mesh_gl.c), additive. $SM_ULT_NOGLASSREFL off,
        // $SM_ULT_GLASSRG / _GLASSRS / _GLASSRR its gain, normal scale and roughness (research)
        if (tl_stage_import && mt && mt->label && strstr(mt->label, "Glass") && mt->tex[4] && mt->tex[7] && !mt->tex[5] && !SM_ENV_ONCE("SM_ULT_NOGLASSREFL")) {
            static f32 rg = -1.0F, rs = 0.0F, rr = 0.0F;
            if (rg < 0.0F) {
                // (fitted on stage_look_kalos 300: gain 0.5, the normal map x 4 (the crackle's contrast), roughness 0.04; the floor's MAE stays 39.3,
                // the panes take the game's frosted crackle)
                rg = SM_ENV_ONCE("SM_ULT_GLASSRG") ? (f32)atof(SM_ENV_ONCE("SM_ULT_GLASSRG")) : 0.15F;   // (0.5 before the panes' linear colour set: ULT-STAGE2)
                rs = 4.0F;
                rr = 0.04F;
            }
            const RmDraw base = *d;
            RmDraw *g = rm_push_draw(&m->rm);
            *g = base;
            g->flags &= ~(u32)(RM_PIXEL | RM_ALPHA_TEST | RM_BAKED);
            g->flags |= RM_WATER | RM_BLEND | RM_DECAL;
            g->blend_src = RM_BF_ONE, g->blend_dst = RM_BF_ONE;
            g->nstages = 0;
            g->chan = RM_CHAN_WHITE;
            g->tex[0] = g->tex[1] = texture(fs, m->dir, mt->tex[4], m);
            g->tex[2] = g->tex[3] = -1;
            g->texgen[0] = g->texgen[1] = RM_TG_UV0;
            static const f32 kId[4] = { 1, 1, 0, 0 };
            uv_matrix(kId, g->texmtx[0]);
            uv_matrix(kId, g->texmtx[1]);
            g->pbr[0] = rs, g->pbr[1] = rg, g->pbr[2] = 0.04F, g->pbr[3] = 1.0F;
            g->sss[0] = g->sss[1] = g->sss[2] = 1.0F, g->sss[3] = 0.0F;
            g->sss2[0] = rr;
            g->rim[0] = g->rim[1] = g->rim[2] = 0.0F, g->rim[3] = 1.0F;
            m->uv_refl = 1;
        }
        rm_part_end(&m->rm, part);
        mm->part = (s32)part;
        m->st.meshes++;
        m->st.verts += o->nverts;
        m->st.tris += ntri;
    }
    free(nw);
    free(vw);
    free(sm.k);
    free(sm.slot);
    m->st.slots = m->skin.nslots;
    return true;
}

// The helper bones' constraints (.nuhlpb) bound to the model's bones by name; constraints naming a bone
// the model lacks are dropped.
static void hlpb_bind(UltModel *m, const u8 *d, u32 n)
{
    UltHlpb h;
    if (!ult_hlpb_parse(d, n, &h)) return;
    m->con = calloc(h.n ? h.n : 1, sizeof *m->con);
    for (u32 i = 0; i < h.n; i++) {
        s32 t = bone_index(m, h.c[i].target), src = bone_index(m, h.c[i].source);
        if (t < 0 || src < 0) continue;
        RmConstraint *c = &m->con[m->ncon++];
        c->kind = h.c[i].aim ? RM_CON_AIM : RM_CON_ORIENT;
        c->target = (s16)t, c->source = (s16)src;
        for (int k = 0; k < 3; k++) {
            if (h.c[i].aim) c->aim[k] = h.c[i].v[k];
            else c->axes[k] = h.c[i].v[k];
        }
        m->st.hlpb += 1;
    }
    ult_hlpb_free(&h);
}

bool ult_model_import(UltFs *fs, const char *dir, const char *file, UltModel *m, char *err, size_t errlen)
{
    f64 t0 = now_ms();
    memset(m, 0, sizeof *m);
    rm_init(&m->rm);
    snprintf(m->dir, sizeof m->dir, "%s", dir);
    if (!fs) {
        snprintf(err, errlen, "ult_open first");
        return false;
    }
    char path[3][256];
    snprintf(path[0], sizeof path[0], "%s/%s", dir, file ? file : "model.numdlb");
    u32 size;
    u8 *dl = ult_fs_read(fs, path[0], &size);
    if (!dl) {
        snprintf(err, errlen, "%s: not found", path[0]);
        return false;
    }
    UltModl md;
    if (!ult_modl_parse(dl, size, &md, err, errlen)) {
        free(dl);
        return false;
    }
    snprintf(path[0], sizeof path[0], "%s/%s", dir, md.skel);
    snprintf(path[1], sizeof path[1], "%s/%s", dir, md.mesh);
    snprintf(path[2], sizeof path[2], "%s/%s", dir, md.nmatl ? md.matl[0] : "model.numatb");
    char exreq[256];
    snprintf(exreq, sizeof exreq, "%s", path[1]);
    char *exdot = strrchr(exreq, '.');
    if (exdot && (size_t)(exdot - exreq) + 10 < sizeof exreq) strcpy(exdot, ".numshexb");
    // a fighter's helper bones (model.nuhlpb, next to the model file)
    char hl[256];
    snprintf(hl, sizeof hl, "%s/model.nuhlpb", dir);
    bool want_hlpb = !strncmp(dir, "fighter/", 8);
    const char *req[5] = { path[0], path[1], path[2], exreq, hl };
    ult_fs_fetch(fs, req, want_hlpb ? 5 : 4);
    u32 ns, nm, na;
    u8 *sk = ult_fs_read(fs, path[0], &ns), *sh = ult_fs_read(fs, path[1], &nm), *mb = ult_fs_read(fs, path[2], &na);
    UltSkeleton skel;
    UltMesh me;
    UltMatl ma;
    memset(&skel, 0, sizeof skel);
    memset(&me, 0, sizeof me);
    memset(&ma, 0, sizeof ma);
    bool ok = sk && sh && mb;
    if (!ok) snprintf(err, errlen, "%s: %s missing", dir, !sk ? md.skel : !sh ? md.mesh : "the materials");
    // a stage set's skeleton can be empty (its meshes are in world space): one identity root stands in
    bool empty_skel = ok && ns <= 0x18 + 5 * 16;
    ok = ok && (empty_skel || ult_skeleton_load(sk, ns, &skel, err, errlen));
    if (ok && empty_skel) {
        skel.nbones = 1;
        skel.bone = calloc(1, sizeof *skel.bone);
        snprintf(skel.bone[0].name, sizeof skel.bone[0].name, "(root)");
        skel.bone[0].parent = -1;
        skel.bone[0].s = (Vec3){ 1, 1, 1 };
        skel.bone[0].q[3] = 1.0F;
        skel.parent = calloc(1, sizeof *skel.parent);
        skel.parent[0] = -1;
        skel.rt = calloc(1, sizeof *skel.rt), skel.rr = calloc(1, sizeof *skel.rr), skel.rs = calloc(1, sizeof *skel.rs);
        skel.rs[0] = (Vec3){ 1, 1, 1 };
        skel.rq = calloc(1, sizeof *skel.rq);
        skel.rq[0][3] = 1.0F;
        skel.trans = skel.top = -1;
    }
    ok = ok && ult_mesh_parse(sh, nm, &me, err, errlen);
    ok = ok && ult_matl_parse(mb, na, &ma, err, errlen);
    if (ok) {
        // bones: the skeleton's parents-first order, rest world composed from the rest locals
        m->nbones = skel.nbones;
        m->bone = calloc(m->nbones ? m->nbones : 1, sizeof *m->bone);
        rm_skin_init(&m->skin, m->nbones);
        for (u32 b = 0; b < skel.nbones; b++) {
            UltModelBone *bb = &m->bone[b];
            snprintf(bb->name, sizeof bb->name, "%s", skel.bone[b].name);
            bb->parent = skel.bone[b].parent;
            bb->hash = name_hash(bb->name);
            bb->bb = skel.bone[b].billboard;
            m->nbb += bb->bb != 0;
            RmMtx34 l;
            mtx_local(skel.bone[b].q, skel.bone[b].s, skel.bone[b].t, &l);
            bb->local = l;
            if (bb->parent >= 0 && (u32)bb->parent < b) mtx_mul(&m->bone[bb->parent].bind, &l, &bb->bind);
            else bb->bind = l;
            mtx_inverse(&bb->bind, &m->skin.inv_bind[b]);
        }
        // the core skeleton (demo poses): the arrays are the importer's
        s16 *par = malloc(sizeof *par * (m->nbones ? m->nbones : 1));
        Vec3 *rt = malloc(sizeof *rt * (m->nbones ? m->nbones : 1)), *rr = malloc(sizeof *rr * (m->nbones ? m->nbones : 1)),
             *rs = malloc(sizeof *rs * (m->nbones ? m->nbones : 1));
        f32(*rq)[4] = malloc(sizeof *rq * (m->nbones ? m->nbones : 1));
        memcpy(par, skel.parent, sizeof *par * m->nbones);
        memcpy(rt, skel.rt, sizeof *rt * m->nbones);
        memcpy(rr, skel.rr, sizeof *rr * m->nbones);
        memcpy(rs, skel.rs, sizeof *rs * m->nbones);
        memcpy(rq, skel.rq, sizeof *rq * m->nbones);
        m->skel = (Skeleton){ .njoints = (u16)m->nbones, .parent = par, .rest_translate = rt, .rest_rotate = rr,
                              .rest_scale = rs, .rest_quat = (const f32(*)[4])rq };
        // every texture the materials sample, in one batch
        char (*tp)[256] = malloc(sizeof *tp * (ma.n * sizeof kUsedTex + 1));
        const char **treq = malloc(sizeof *treq * (ma.n * sizeof kUsedTex + 1));
        u32 nt = 0;
        for (u32 i = 0; i < ma.n; i++)
            for (u32 k = 0; k < sizeof kUsedTex; k++)
                if (tex_path(dir, ma.m[i].tex[kUsedTex[k]], tp[nt], sizeof tp[nt])) {
                    bool dup = false;
                    for (u32 j = 0; j < nt && !dup; j++) dup = !strcmp(tp[j], tp[nt]);
                    if (!dup) treq[nt] = tp[nt], nt++;
                }
        ult_fs_fetch(fs, treq, nt);
        free(tp);
        free(treq);
        // the default draw flags (.numshexb, next to the mesh file)
        char ex[256];
        snprintf(ex, sizeof ex, "%s", path[1]);
        char *dot = strrchr(ex, '.');
        u8 *draw = NULL;
        if (dot && (size_t)(dot - ex) + 10 < sizeof ex) {
            strcpy(dot, ".numshexb");
            u32 nx;
            u8 *xb = ult_fs_read(fs, ex, &nx);
            draw = malloc(me.nobj ? me.nobj : 1);
            if (!xb || !ult_meshex_draw_flags(xb, nx, me.nobj, draw)) {
                free(draw);
                draw = NULL;
                m->st.no_meshex++;
            }
            free(xb);
        }
        ok = import_mesh(fs, m, &md, &me, &ma, draw);
        free(draw);
        u32 nh;
        u8 *hb = want_hlpb ? ult_fs_read(fs, hl, &nh) : NULL;
        if (hb) hlpb_bind(m, hb, nh);
        free(hb);
    }
    if (skel.bone) ult_skeleton_free(&skel);
    ult_mesh_free(&me);
    ult_matl_free(&ma);
    ult_modl_free(&md);
    free(dl);
    free(sk);
    free(sh);
    free(mb);
    m->st.ms = (f32)(now_ms() - t0);
    if (!ok) ult_model_free(m);
    return ok;
}

void ult_model_free(UltModel *m)
{
    free(m->con);
    free(m->texname);
    rm_free(&m->rm);
    rm_skin_free(&m->skin);
    free(m->bone);
    free(m->mesh);
    free((void *)m->skel.parent);
    free((void *)m->skel.rest_translate);
    free((void *)m->skel.rest_rotate);
    free((void *)m->skel.rest_scale);
    free((void *)m->skel.rest_quat);
    memset(m, 0, sizeof *m);
}

void ult_model_rest_child(const UltModel *m, const RmMtx34 *world, u32 b, RmMtx34 *out)
{
    s32 p = m->bone[b].parent;
    if (p >= 0 && (u32)p < b) mtx_mul(&world[p], &m->bone[b].local, out);
    else *out = m->bone[b].bind;
}

void ult_model_rest_world(const UltModel *m, RmMtx34 *world)
{
    for (u32 b = 0; b < m->nbones; b++) world[b] = m->bone[b].bind;
}

void ult_model_billboard(const UltModel *m, RmMtx34 *world, const f32 cam[3][3], const f32 eye[3])
{
    if (!m->nbb) return;
    for (u32 b = 0; b < m->nbones; b++)
        if (m->bone[b].bb) ult_billboard_bone(m->bone[b].bb, world[b].m, cam, eye);
}

// rm_skin_palette's arithmetic with each joint's world x inverse bind made once, not per slot (an
// Ultimate model has thousands of slots over ~100 joints).
void ult_model_palette(const UltModel *m, const RmMtx34 *world, Mat43 *pal)
{
    RmMtx34 *cw = NULL;   // the helper bones' constraints on a copy of the pose
    if (m->ncon && m->skel.parent) {
        cw = malloc(sizeof *cw * m->nbones);
        memcpy(cw, world, sizeof *cw * m->nbones);
        rm_constraints_apply(m->con, m->ncon, m->skel.parent, m->nbones, cw);
        world = cw;
    }
    const RmSkin *s = &m->skin;
    RmMtx34 skin_buf[256];
    RmMtx34 *sk = s->njoints <= 256 ? skin_buf : malloc(sizeof *sk * s->njoints);
    for (u32 j = 0; j < s->njoints; j++) mtx_mul(&world[j], &s->inv_bind[j], &sk[j]);
    for (u32 i = 0; i < s->nslots; i++) {
        const RmSkinSlot *sl = &s->slot[i];
        f32 acc[3][4] = { { 0 } };
        for (u32 k = 0; k < sl->n; k++) {
            const RmInfl *f = &s->infl[sl->first + k];
            const RmMtx34 *mm = f->inv_bind ? &sk[f->joint] : &world[f->joint];
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 4; c++) acc[r][c] += f->weight * mm->m[r][c];
        }
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 4; c++) pal[i].m[c][r] = acc[r][c];
    }
    if (sk != skin_buf) free(sk);
    free(cw);
}

void ult_model_map_bones(const UltModel *m, const u64 *sim_hash, u32 nsim, s16 *model_to_sim)
{
    for (u32 b = 0; b < m->nbones; b++) {
        model_to_sim[b] = -1;
        if (b < nsim && sim_hash[b] == m->bone[b].hash) {
            model_to_sim[b] = (s16)b;
            continue;
        }
        for (u32 j = 0; j < nsim; j++)
            if (sim_hash[j] == m->bone[b].hash) {
                model_to_sim[b] = (s16)j;
                break;
            }
    }
}

bool ult_fighter_model_bounds(const UltFighterModel *fm, Vec3 *mn, Vec3 *mx)
{
    bool first = true;
    for (u32 i = 0; i < fm->m.nmesh; i++) {
        const UltModelMesh *mm = &fm->m.mesh[i];
        if (mm->part < 0 || !fm->vis_base[i]) continue;
        grow_bounds(mn, mx, mm->bmin, &first);
        grow_bounds(mn, mx, mm->bmax, &first);
    }
    if (first) *mn = fm->m.bmin, *mx = fm->m.bmax;
    return !first;
}

u32 ult_model_all_parts(const UltModel *m, u32 *parts)
{
    u32 n = 0;
    for (u32 i = 0; i < m->nmesh; i++)
        if (m->mesh[i].part >= 0 && m->mesh[i].draw) parts[n++] = (u32)m->mesh[i].part;
    return n;
}

// --- fighters -----------------------------------------------------------------------------------------

typedef struct VisRef { u32 track; u32 mesh; } VisRef;
typedef struct MotionVis {
    bool loaded, ok;
    UltVisAnim anim;
    u32 nref;
    VisRef *ref;          // (track, mesh) pairs: the track shows/hides the mesh
    UltMatAnim eye;       // the motion's CustomVector31 tracks (the eyes' iris uv transform; claim ult.model.eye-uv)
    u32 neref;
    VisRef *eref;         // (track, mesh) pairs: the track sets the mesh's maps 1 and 3
    UltMatAnim shade;     // the motion's CustomVector11 / 30 and CustomBoolean1 / 3 tracks (claim ult.model.eye-shade)
    u32 nsref;
    VisRef *sref;         // (track, mesh) pairs: the track sets the mesh's subsurface or program flags
    const Clip *clip;     // demo poses (built on first use)
    bool clip_tried;
} MotionVis;

typedef struct FighterMotions {
    UltGame g;            // the loader's game data read through the model's file system
    UltFighter f;         // the motion list, the c00 skeleton and labels
    bool have_f;
    MotionVis eyelid;     // a00defaulteyelid.nuanmb: every expression's default and the blink loop
    MotionVis *mv;        // [f.motions.n]
    s16 *model_to_c00;    // [m.nbones] model bone -> c00 skeleton bone, -1 none
    s32 neck;             // the wide rule's neck in the c00 skeleton (ult_skeleton_neck), -1 none
    bool neck_done;       // looked up
    u8 *head;             // [f.skel.nbones] 1 for the neck and the joints below it
} FighterMotions;

// An animation's visibility tracks, bound to the meshes they name.
static void vis_bind(UltFighterModel *fm, MotionVis *mv, const char *path)
{
    FighterMotions *fx = fm->motions;
    char err[128];
    u32 n;
    u8 *d = ult_fs_read(fx->f.game->fs, path, &n);
    if (!d) return;
    mv->ok = ult_vis_parse(d, n, &mv->anim, err, sizeof err);
    if (ult_matanim_parse_vec(d, n, 31, &mv->eye, err, sizeof err)) {
        u32 ecap = 0;
        for (u32 t = 0; t < mv->eye.n; t++)
            for (u32 i = 0; i < fm->m.nmesh; i++) {
                UltModelMesh *mm = &fm->m.mesh[i];
                if (!mm->uv31 || mm->part < 0 || strcmp(mm->mat, mv->eye.t[t].node)) continue;
                if (mv->neref == ecap) mv->eref = realloc(mv->eref, sizeof *mv->eref * (ecap = ecap ? ecap * 2 : 8));
                mv->eref[mv->neref++] = (VisRef){ t, i };
                mm->uv31_anim = 1;
            }
    }
    // PT1231 ULT-FXMISC (claim ult.model.eye-shade): the eye shading values a motion sets, bound to the meshes of the material they name (fighters only)
    if (ult_matanim_parse_vec(d, n, ULT_MATANIM_SHADE, &mv->shade, err, sizeof err)) {
        u32 scap = 0;
        for (u32 t = 0; t < mv->shade.n; t++)
            for (u32 i = 0; i < fm->m.nmesh; i++) {
                UltModelMesh *mm = &fm->m.mesh[i];
                if (!mm->uv31 || mm->part < 0 || strcmp(mm->mat, mv->shade.t[t].node)) continue;
                if (mv->nsref == scap) mv->sref = realloc(mv->sref, sizeof *mv->sref * (scap = scap ? scap * 2 : 8));
                mv->sref[mv->nsref++] = (VisRef){ t, i };
                mm->shade_anim = 1;
            }
    }
    free(d);
    if (!mv->ok) return;
    u32 cap = 0;
    for (u32 t = 0; t < mv->anim.n; t++)
        for (u32 i = 0; i < fm->m.nmesh; i++) {
            // a node names the objects whose name up to "_VIS" equals it (ult_model.h)
            if (strcmp(fm->m.mesh[i].vis, mv->anim.t[t].node)) continue;
            if (mv->nref == cap) mv->ref = realloc(mv->ref, sizeof *mv->ref * (cap = cap ? cap * 2 : 64));
            mv->ref[mv->nref++] = (VisRef){ t, i };
        }
}

static u64 vis_key_hash(const char *vis);
static void motion_vis_load(UltFighterModel *fm, s32 motion)
{
    FighterMotions *fx = fm->motions;
    if (!fx || motion < 0 || (u32)motion >= fx->f.motions.n) return;
    MotionVis *mv = &fx->mv[motion];
    if (mv->loaded) return;
    mv->loaded = true;
    char path[256];
    if (ult_fighter_anim_path(&fx->f, (u32)motion, 0, path, sizeof path)) vis_bind(fm, mv, path);
}

// Whether motion `motion`'s visibility tracks name every node of `nodes` (ult_hash40 of the lowercase name; "invalid" skipped) and hold each one off in every frame:
// a clip that hides a whole visibility set from start to end (claim ult.model.visibility-set-blank)
bool ult_fighter_model_motion_hides(UltFighterModel *fm, s32 motion, const u64 *nodes, u32 n)
{
    FighterMotions *fx = fm->motions;
    if (!fx || motion < 0 || (u32)motion >= fx->f.motions.n || !n) return false;
    motion_vis_load(fm, motion);
    const MotionVis *mv = &fx->mv[motion];
    if (!mv->ok) return false;
    const u64 hinv = ult_hash40("invalid");
    u32 named = 0;
    for (u32 k = 0; k < n; k++) {
        if (nodes[k] == hinv) continue;
        bool found = false;
        for (u32 t = 0; t < mv->anim.n && !found; t++) {
            if (vis_key_hash(mv->anim.t[t].node) != nodes[k]) continue;
            found = true;
            for (u32 f = 0; f < mv->anim.t[t].frames; f++)
                if (mv->anim.t[t].v[f]) return false;
        }
        if (!found) return false;
        named++;
    }
    return named > 0;
}

static void vis_apply(const MotionVis *mv, f32 frame, u8 *v)
{
    for (u32 r = 0; r < mv->nref; r++) v[mv->ref[r].mesh] = ult_vis_at(&mv->anim.t[mv->ref[r].track], frame);
}

// Props and states the game shows from native code (VisibilityModule groups set by the fighters' ACMD and
// status code, e.g. Samus's "body" group: "body_normal" / "body_sphere"; the groups' meshes are not in the
// data read) that the draw flags show and no rest motion's track hides (claim ult.model.visibility-props).
bool ult_mesh_hidden_prop(const char *vis)
{
    static const char *const kHide[] = {
        "samus_ball", "samusd_ball",                  // the morph ball (down special)
        "boardS", "boardT", "boardU", "FairyA", "FairyB",   // PAC-MAN's trampoline and fairy
        "edge_wing",                                  // Sephiroth's wing (Winged Form)
        "belly_crack1", "belly_crack2", "belly_crack3",   // King K. Rool's cracked belly armour
        "emptymark", "subemptymark",                  // Inkling's out-of-ink marks
        "gaogaen_emissivefur_beltfire",               // Incineroar's belt aflame (Revenge)
        "FlatHood",                                   // Shulk's hood down (NormalHood shows)
    };
    for (size_t i = 0; i < sizeof kHide / sizeof *kHide; i++)
        if (!strcmp(vis, kHide[i])) return true;
    return false;
}

// Whether mesh object i is a low level of detail ("X_low", "X_vlow") of another object the model draws
// ("X_high", "X_VIS_O_OBJ", "X"): both are drawn by default, the low one inside the high (claim
// ult.model.lod).
static bool lod_low(const UltModel *m, u32 i)
{
    const char *n = m->mesh[i].name;
    size_t l = strlen(n);
    if (l > 5 && !strcmp(n + l - 5, "Shape")) l -= 5;
    size_t base;
    if (l > 4 && !strncmp(n + l - 4, "_low", 4)) base = l - 4;
    else if (l > 5 && !strncmp(n + l - 5, "_vlow", 5)) base = l - 5;
    else return false;
    for (u32 j = 0; j < m->nmesh; j++) {
        const char *o = m->mesh[j].name;
        if (j == i || strncmp(o, n, base)) continue;
        const char *r = o + base;
        if (!strncmp(r, "_high", 5) || !strncmp(r, "_VIS", 4) || !strncmp(r, "_O_", 3) || !strcmp(r, "Shape")) return true;
    }
    return false;
}

s32 ult_fighter_model_motion(const UltFighterModel *fm, const char *kind)
{
    const FighterMotions *fx = fm->motions;
    if (!fx) return -1;
    u64 h = !strncmp(kind, "0x", 2) ? strtoull(kind, NULL, 16) : ult_hash40(kind);   // (a name, or an unnamed kind's hash40 as "0x..")
    for (u32 i = 0; i < fx->f.motions.n; i++)
        if (fx->f.motions.m[i].kind == h) return (s32)i;
    return -1;
}

s32 ult_fighter_model_motion_by_kind(const UltFighterModel *fm, u64 kind)
{
    const FighterMotions *fx = fm->motions;
    for (u32 i = 0; fx && kind && i < fx->f.motions.n; i++)
        if (fx->f.motions.m[i].kind == kind) return (s32)i;
    return -1;
}

u64 ult_fighter_model_motion_kind(const UltFighterModel *fm, s32 motion)
{
    const FighterMotions *fx = fm->motions;
    return fx && motion >= 0 && (u32)motion < fx->f.motions.n ? fx->f.motions.m[motion].kind : 0;
}

u64 ult_fighter_model_motion_anim(const UltFighterModel *fm, s32 motion)
{
    const FighterMotions *fx = fm->motions;
    return fx && motion >= 0 && (u32)motion < fx->f.motions.n && fx->f.motions.m[motion].nanims ? fx->f.motions.m[motion].anim[0] : 0;
}

// A Mii fighter's head (claim ult.mii.head): the game builds it from the player's Mii through nn::mii, whose model
// data (the MiiModel system archive) we don't use; miihead.h's head of our own (blank by default) goes on the
// skeleton's Miihead bone (Head when there is none), lit like the outfit's skin.
#define ULT_MII_HEAD_SCALE 1.0F   // head units (miihead.h: Smash 4's) to Ultimate's
// Smash 4's head (lent, below) to Ultimate's: the hats of both games' (miihat/<name>) differ by this in every axis (captainfalcon: 6.88 x 7.61
// x 8.41 against 6.38 x 7.06 x 7.81), so the heads they are made for do too
#define ULT_MII_LENT_SCALE 1.078F
static void mii_head(UltModel *m, const char *fighter, s32 costume)
{
    s32 hb = bone_index(m, "Miihead");
    if (hb < 0) hb = bone_index(m, "Head");
    if (hb < 0 || !m->rm.nd) return;
    // the shading: the outfit's skin (a subsurface-scattering material), else its first draw
    u32 tmpl = 0;
    for (u32 i = 0; i < m->rm.nd; i++)
        if (m->rm.d[i].sss[3] > 0.0F) { tmpl = i; break; }
    RmDraw shade = m->rm.d[tmpl];
    RmInfl inf = { (u16)hb, 1, 0, 1.0F };
    u16 slot = rm_skin_slot(&m->skin, &inf, 1);
    const RmMtx34 *b = &m->bone[hb].bind;
    u32 nt0 = m->rm.nt;
    u32 part = rm_part_begin(&m->rm);
    char hat[48];
    const bool has_hat = ult_mii_hat(fighter, costume, hat, sizeof hat);
    // a game's own guest head when the frontend lends one (Smash 4's trophy heads, miihead.h mii_head_set_provider; costume 0 and the
    // DLC outfits the class's guest, the odd costumes (the woman's outfits) the other: claim ult.mii.lent-head), else ours; SM_MII_HEAD
    // (bag, smiley, blank, face) asks for ours
    const s32 cls = !strcmp(fighter, "miifighter") ? SM_MII_BRAWLER : !strcmp(fighter, "miiswordsman") ? SM_MII_SWORDFIGHTER : SM_MII_GUNNER;
    const char *env = SM_ENV_ONCE("SM_MII_HEAD");
    RmModel lent;
    const Vec3 at = v3(b->m[0][3], b->m[1][3], b->m[2][3]);
    if (!(env && *env && strcmp(env, "trophy")) && mii_head_provided(cls, costume < 8 && (costume & 1), !has_hat, &lent)) {
        const u32 nd0 = m->rm.nd;
        mii_part_append(&m->rm, &lent, NULL, 0, slot, NULL, v3(0.0F, 0.0F, 0.0F), at, ULT_MII_LENT_SCALE);
        rm_free(&lent);
        for (u32 i = nd0; i < m->rm.nd; i++) {   // lit as this game's fighters are (Smash 4's own light model has no light in an Ultimate scene: it drew black)
            RmDraw *d = &m->rm.d[i];
            if (!d->s4) continue;
            d->s4 = 0, d->prm_tex = -1, d->fres_pow = 0;
            memcpy(d->pbr, shade.pbr, sizeof d->pbr);
            memcpy(d->rim, shade.rim, sizeof d->rim);
            memset(d->sss, 0, sizeof d->sss);
        }
    } else
        mii_head_append(&m->rm, slot, at, ULT_MII_HEAD_SCALE, &shade, mii_head_style(),
                        cls == SM_MII_BRAWLER ? "ssbu_brawler" : cls == SM_MII_SWORDFIGHTER ? "ssbu_swordfighter" : "ssbu_gunner");
    if (has_hat && ult_loader()) {   // (a DLC costume's headgear: a one-bone model in the head's space, claim ult.mii.dlc-costumes)
        char dir[96], herr[128];
        UltModel hm;
        snprintf(dir, sizeof dir, "miihat/%s/model/body/c00", hat);
        if (ult_model_import(ult_loader()->fs, dir, NULL, &hm, herr, sizeof herr)) {
            mii_hat_append(&m->rm, &hm.rm, slot, v3(b->m[0][3], b->m[1][3], b->m[2][3]), ULT_MII_HEAD_SCALE);
            ult_model_free(&hm);
        }
    }
    rm_part_end(&m->rm, part);
    UltModelMesh *mm = realloc(m->mesh, sizeof *mm * (m->nmesh + 1));
    if (!mm) return;
    m->mesh = mm;
    mm = &m->mesh[m->nmesh++];
    memset(mm, 0, sizeof *mm);
    snprintf(mm->name, sizeof mm->name, "miihead");
    snprintf(mm->vis, sizeof mm->vis, "miihead");
    snprintf(mm->mat, sizeof mm->mat, "miihead");
    mm->draw = 1;
    mm->part = (s32)part;
    bool first = true;
    const RmPart *rp = &m->rm.p[part];
    for (u32 d = rp->first_draw; d < rp->first_draw + rp->ndraws; d++)
        for (u32 v = m->rm.d[d].first; v < m->rm.d[d].first + m->rm.d[d].count; v++) {
            Vec3 q = v3(m->rm.v[v].pos[0], m->rm.v[v].pos[1], m->rm.v[v].pos[2]);
            grow_bounds(&mm->bmin, &mm->bmax, q, &first);
        }
    bool f2 = false;
    grow_bounds(&m->bmin, &m->bmax, mm->bmin, &f2);
    grow_bounds(&m->bmin, &m->bmax, mm->bmax, &f2);
    if (m->texname && m->rm.nt > nt0) {   // (the head's and the hat's textures have no name of the outfit's file: named here, each its own (the
        u32 nn = m->ntexname > m->rm.nt ? m->ntexname : m->rm.nt;   // labeller groups textures by name), so the regions bake labels them)
        char(*tn)[64] = realloc(m->texname, sizeof *tn * nn);
        if (tn) {
            m->texname = tn;
            for (u32 i = m->ntexname; i < nn; i++) tn[i][0] = 0;
            for (u32 i = nt0; i < m->rm.nt; i++) snprintf(tn[i], sizeof tn[i], "miihead_%u", (unsigned)(i - nt0));
            m->ntexname = nn;
        }
    }
}

bool ult_fighter_model_load(UltFighterModel *fm, const char *name, s32 costume, char *err, size_t errlen)
{
    f64 t0 = now_ms();
    memset(fm, 0, sizeof *fm);
    snprintf(fm->name, sizeof fm->name, "%s", name);
    fm->costume = costume;
    fm->wait_motion = -1;
    const UltGame *g = ult_loader();
    if (!g) {
        snprintf(err, errlen, "ult_open first");
        return false;
    }
    char dir[160];
    // Pyra's and Mythra's Rex ("diver", their victory poses' and up taunt's article) lives in the pair's shared folder:
    // fighter/element/model/diver and motion/diver, whose motion list holds both fighters' clips (j02fwin1 / j02lwin1 ..., each
    // its own motion kind); fighter/eflame/model/diver does not exist (claim ult.element.diver-folder)
    if (!strcmp(name, "eflame/diver") || !strcmp(name, "elight/diver")) name = "element/diver";
    // "<fighter>/<part>": an article's own model under the fighter's folder (Rosalina's Luma)
    const char *slash = strchr(name, '/');
    char outfit[48];
    s32 colour = 0;
    bool mii = !slash && ult_mii_outfit(name, costume, outfit, sizeof outfit, &colour);
    bool item = !strncmp(name, "item:", 5);   // "item:<kind>": an item's model (item/<kind>/model/body/c00: Steve's TNT, block)
    if (item) snprintf(dir, sizeof dir, "item/%s/model/body/c%02d", name + 5, (int)costume);
    else if (slash && !strcmp(name, "pikachu/specialupdummy"))   // (Quick Attack's dummy has no model folder either: it is Pikachu's own body in the clip it carries, claim ult.pikachu.quick-dummy-model)
        snprintf(dir, sizeof dir, "fighter/pikachu/model/body/c%02d", (int)costume);
    else if (slash && !strcmp(name, "elight/bunshin"))   // (Photon Edge's clone has no model folder: it is Mythra's own body in its motions, claim ult.elight.bunshin-model)
        snprintf(dir, sizeof dir, "fighter/elight/model/body/c%02d", (int)costume);
    else if (slash && !strcmp(slash + 1, "windummy"))   // (a victory pose's stand-in (Kirby's, Joker's ...) has a motion folder and no model: the fighter's own body, claim ult.model.windummy-body)
        snprintf(dir, sizeof dir, "fighter/%.*s/model/body/c%02d", (int)(slash - name), name, (int)costume);
    else if (slash) snprintf(dir, sizeof dir, "fighter/%.*s/model/%s/c%02d", (int)(slash - name), name, slash + 1, (int)costume);
    else if (mii) snprintf(dir, sizeof dir, "fighter/%s/model/%s/c%02d", name, outfit, (int)colour);   // (ult_fighter.h)
    else snprintf(dir, sizeof dir, "fighter/%s/model/body/c%02d", name, (int)costume);
    if (!ult_model_import(g->fs, dir, NULL, &fm->m, err, errlen)) return false;
    if (mii) mii_head(&fm->m, name, costume);
    // the motion list (render-side copy) for visibility and demo poses, read from the same game data
    FighterMotions *fx = calloc(1, sizeof *fx);
    fm->motions = fx;
    fx->g = *g;
    // (Olimar's Pikmin: the models model/r, y, b, w, v share one skeleton and one motion folder, motion/pikmin/c00, as the sim's load reads them; claim ult.pikmin.model-skeleton)
    const bool pikmin = slash && !strncmp(name, "pikmin/", 7) && strlen(slash + 1) == 1 && strchr("rybwv", slash[1]);
    fx->have_f = ult_fighter_load(&fx->g, pikmin ? "pikmin/pikmin" : name, &fx->f) && fx->f.have_motions;
    if (fx->have_f && pikmin && !fx->f.have_skel) {
        char sp[96];
        snprintf(sp, sizeof sp, "fighter/pikmin/model/%s/c00/model.nusktb", slash + 1);
        const char *req[1] = { sp };
        ult_fs_fetch(g->fs, req, 1);
        u32 sn;
        u8 *sb = ult_fs_read(g->fs, sp, &sn);
        char se[128];
        if (sb) {
            fx->f.have_skel = ult_skeleton_load(sb, sn, &fx->f.skel, se, sizeof se);
            free(sb);
        }
    }
    const bool windummy = slash && !strcmp(slash + 1, "windummy");
    if (fx->have_f && !fx->f.have_skel && slash && (!strcmp(name, "elight/bunshin") || !strcmp(name, "pikachu/specialupdummy") || windummy)) {   // (the clone's clips are on Mythra's skeleton, as the sim's load_wpaths reads them; the Quick Attack dummy's on Pikachu's; a win stand-in's on its fighter's)
        char wsp[96];
        snprintf(wsp, sizeof wsp, "fighter/%.*s/model/body/c00/model.nusktb", (int)(slash - name), name);
        const char *sp = windummy ? wsp : !strcmp(name, "elight/bunshin") ? "fighter/elight/model/body/c00/model.nusktb" : "fighter/pikachu/model/body/c00/model.nusktb", *req[1] = { sp };
        ult_fs_fetch(g->fs, req, 1);
        u32 sn;
        u8 *sb = ult_fs_read(g->fs, sp, &sn);
        char se[128];
        if (sb) {
            fx->f.have_skel = ult_skeleton_load(sb, sn, &fx->f.skel, se, sizeof se);
            free(sb);
        }
    }
    if (fx->have_f) {
        fm->nmotions = fx->f.motions.n;
        fx->mv = calloc(fm->nmotions ? fm->nmotions : 1, sizeof *fx->mv);
        fx->model_to_c00 = malloc(sizeof *fx->model_to_c00 * (fm->m.nbones ? fm->m.nbones : 1));
        u64 *h = calloc(fx->f.skel.nbones ? fx->f.skel.nbones : 1, sizeof *h);
        for (u32 b = 0; fx->f.have_skel && b < fx->f.skel.nbones; b++) h[b] = name_hash(fx->f.skel.bone[b].name);
        ult_model_map_bones(&fm->m, h, fx->f.have_skel ? fx->f.skel.nbones : 0, fx->model_to_c00);
        free(h);
        fm->wait_motion = ult_fighter_model_motion(fm, "wait");
    }
    // the expressions' defaults (a00defaulteyelid: every face mesh, the blink loop)
    if (fx->have_f) {
        char path[256];
        snprintf(path, sizeof path, "%s/a00defaulteyelid.nuanmb", fx->f.motion_dir);
        fx->eyelid.loaded = true;
        vis_bind(fm, &fx->eyelid, path);
    }
    // a low level of detail drawn over its high one is never drawn
    for (u32 i = 0; i < fm->m.nmesh; i++)
        if (lod_low(&fm->m, i)) fm->m.mesh[i].part = -1;
    // (A mesh object listed twice under one name, once with a "metal_" material, is two parts of one mesh with different geometry, both drawn:
    // the metal_ material is the metallic part's ordinary material, not the Metal Box's look. Sonic's sonic_M is his body (def_sonic_001)
    // and his arms and shoes (metal_sonic_001); Bowser's shell, Wario's teeth, Kirby's hammer bands the same. Claim ult.model.metal-twin, refuted.)
    // the base visibility: the default draw flags (less the props no motion's track hides at rest), the
    // expressions' defaults at frame 0, then the wait motion at frame 0
    fm->vis_base = malloc(fm->m.nmesh ? fm->m.nmesh : 1);
    for (u32 i = 0; i < fm->m.nmesh; i++) fm->vis_base[i] = fm->m.mesh[i].draw && !ult_mesh_hidden_prop(fm->m.mesh[i].vis);
    vis_apply(&fx->eyelid, 0.0F, fm->vis_base);
    if (fm->wait_motion >= 0) {
        motion_vis_load(fm, fm->wait_motion);
        vis_apply(&fx->mv[fm->wait_motion], 0.0F, fm->vis_base);
    }
    fm->load_ms = (f32)(now_ms() - t0);
    return true;
}

void ult_fighter_model_free(UltFighterModel *fm)
{
    FighterMotions *fx = fm->motions;
    if (fx) {
        for (u32 i = 0; fx->mv && i < fm->nmotions; i++) {
            ult_vis_free(&fx->mv[i].anim);
            free(fx->mv[i].ref);
            ult_matanim_free(&fx->mv[i].eye);
            free(fx->mv[i].eref);
            ult_matanim_free(&fx->mv[i].shade);
            free(fx->mv[i].sref);
            if (fx->mv[i].clip) ult_clip_free(fx->mv[i].clip);
        }
        free(fx->mv);
        ult_vis_free(&fx->eyelid.anim);
        free(fx->eyelid.ref);
        ult_matanim_free(&fx->eyelid.eye);
        free(fx->eyelid.eref);
        ult_matanim_free(&fx->eyelid.shade);
        free(fx->eyelid.sref);
        free(fx->model_to_c00);
        free(fx->head);
        if (fx->have_f || fx->f.have_motions || fx->f.have_skel || fx->f.have_vl) ult_fighter_free(&fx->f);
        free(fx);
    }
    ult_model_free(&fm->m);
    free(fm->vis_base);
    memset(fm, 0, sizeof *fm);
}

u32 ult_fighter_model_parts(UltFighterModel *fm, s32 motion, f32 frame, f32 blink, u32 *parts)
{
    return ult_fighter_model_parts_face(fm, motion, frame, blink, 0, parts);
}

// The visibility sets' picks for the next ult_fighter_model_parts_face (models.c, from UltExt.vis_sel; claim ult.model.visibility-sets): meshes whose visibility key
// is in `off` hide, those in `on` show, over the motion's own tracks.
static const u64 *s_vis_on, *s_vis_off;
static u32 s_nvis_on, s_nvis_off;
void ult_fighter_model_vis_sets(const u64 *on, u32 non, const u64 *off, u32 noff)
{
    s_vis_on = on, s_nvis_on = on ? non : 0, s_vis_off = off, s_nvis_off = off ? noff : 0;
}

// The picks a script made explicitly (UltExt.vis_sel != 0): applied after the motion's tracks
static const u64 *s_vis_top_on, *s_vis_top_off;
static u32 s_nvis_top_on, s_nvis_top_off;
void ult_fighter_model_vis_picks(const u64 *on, u32 non, const u64 *off, u32 noff)
{
    s_vis_top_on = on, s_nvis_top_on = on ? non : 0, s_vis_top_off = off, s_nvis_top_off = off ? noff : 0;
}

// The visibility nodes traded when the fighter is drawn turned to face left (param_flip; claim ult.model.visibility-flip): pairs (a, b), each mesh keyed a drawn as b's
// meshes would be and the other way round, after every other layer
static const u64 *s_vis_flip;
static u32 s_nvis_flip;
void ult_fighter_model_vis_flip(const u64 *pairs, u32 npairs)
{
    s_vis_flip = pairs, s_nvis_flip = pairs ? npairs : 0;
}

static u64 vis_key_hash(const char *vis)
{
    char lo[96];
    size_t n = 0;
    for (; vis[n] && n + 1 < sizeof lo; n++) lo[n] = vis[n] >= 'A' && vis[n] <= 'Z' ? (char)(vis[n] + 32) : vis[n];
    lo[n] = 0;
    return ult_hash40(lo);
}

u32 ult_fighter_model_parts_face(UltFighterModel *fm, s32 motion, f32 frame, f32 blink, u64 face, u32 *parts)
{
    u32 nm = fm->m.nmesh;
    u8 vis[1024];
    u8 *v = nm <= sizeof vis ? vis : malloc(nm);
    memcpy(v, fm->vis_base, nm);
    FighterMotions *fx = fm->motions;
    // the sets' picks are the layer under the motion's tracks: a mesh a track keys is that track's (Mr. Game & Watch's reset 'body' set lists the props the moves' tracks show,
    // the chef's food among them), a mesh no track names keeps the set's state (Samus's Morph Ball); claim ult.model.visibility-sets
    if ((s_nvis_on || s_nvis_off) && !SM_ENV_ONCE("SM_ULT_NOVISSETS"))
        for (u32 i = 0; i < nm; i++) {
            if (!fm->m.mesh[i].vis[0]) continue;
            const u64 h = vis_key_hash(fm->m.mesh[i].vis);
            for (u32 k = 0; k < s_nvis_off; k++)
                if (s_vis_off[k] == h) v[i] = 0;
            for (u32 k = 0; k < s_nvis_on; k++)
                if (s_vis_on[k] == h) v[i] = 1;
        }
    if (fx && motion >= 0 && (u32)motion < fm->nmotions) {
        // the base visibility (a mesh no track of this motion names keeps its state at the wait motion's
        // start, not its draw flag: Samus's morph ball is drawn by default and only the motions hide it),
        // the expressions' blink loop, then the motion's own tracks
        if (fx->eyelid.anim.n) {
            f32 len = fx->eyelid.anim.final_frame + 1.0F;
            f32 t = blink > 0.0F && len > 1.0F ? blink - len * (f32)(s32)(blink / len) : 0.0F;
            vis_apply(&fx->eyelid, t, v);
        }
        motion_vis_load(fm, motion);
        vis_apply(&fx->mv[motion], frame, v);
        if (face) {   // the face motion over the body's (claim ult.dk.max-face): its first frame
            const s32 fi = ult_fighter_model_motion_by_kind(fm, face);
            if (fi >= 0) {
                motion_vis_load(fm, fi);
                vis_apply(&fx->mv[fi], 0.0F, v);
            }
        }
    }
    // PB-E12-SAMUS (claim ult.model.visibility-picks-over): an option a script PICKED (VisibilityModule::set_int64, not the set's default) is the last word over the motion's
    // tracks: Samus's down special keys the suit on and the ball off in every frame of its animation, yet the game shows the ball (PB-U-VIS had put every pick under the tracks).
    if ((s_nvis_top_on || s_nvis_top_off) && !SM_ENV_ONCE("SM_ULT_NOVISTOP"))
        for (u32 i = 0; i < nm; i++) {
            if (!fm->m.mesh[i].vis[0]) continue;
            const u64 h = vis_key_hash(fm->m.mesh[i].vis);
            for (u32 k = 0; k < s_nvis_top_off; k++)
                if (s_vis_top_off[k] == h) v[i] = 0;
            for (u32 k = 0; k < s_nvis_top_on; k++)
                if (s_vis_top_on[k] == h) v[i] = 1;
        }
    for (u32 q = 0; q < s_nvis_flip; q++) {
        const u64 a = s_vis_flip[2 * q], b = s_vis_flip[2 * q + 1];
        u8 va = 0, vb = 0;
        for (u32 i = 0; i < nm; i++)
            if (fm->m.mesh[i].vis[0]) {
                const u64 h = vis_key_hash(fm->m.mesh[i].vis);
                if (h == a) va |= v[i];
                if (h == b) vb |= v[i];
            }
        for (u32 i = 0; i < nm; i++)
            if (fm->m.mesh[i].vis[0]) {
                const u64 h = vis_key_hash(fm->m.mesh[i].vis);
                if (h == a) v[i] = vb;
                if (h == b) v[i] = va;
            }
    }
    static const char *voff = (const char *)1;   // debugging: $SM_ULT_VISOFF hides the meshes whose name contains it
    if (voff == (const char *)1) voff = SM_ENV_ONCE("SM_ULT_VISOFF");
    u32 n = 0;
    for (u32 i = 0; i < nm; i++)
        if (v[i] && fm->m.mesh[i].part >= 0 && !(voff && (strstr(fm->m.mesh[i].name, voff) || !strcmp(fm->m.mesh[i].mat, voff)))) parts[n++] = (u32)fm->m.mesh[i].part;
    if (v != vis) free(v);
    return n;
}

// A CustomVector31 track at `frame`: whole frames blended linearly, held at the ends (a fighter's motion does not loop its material here)
static void eye_track_at(const UltMatTrack *t, f32 frame, f32 out[4])
{
    if (t->frames <= 1 || frame <= 0.0F) {
        memcpy(out, t->v[0], 4 * sizeof(f32));
        return;
    }
    const f32 last = (f32)(t->frames - 1);
    if (frame >= last) {
        memcpy(out, t->v[t->frames - 1], 4 * sizeof(f32));
        return;
    }
    const u32 f0 = (u32)frame;
    const f32 a = frame - (f32)f0;
    for (int c = 0; c < 4; c++) out[c] = t->v[f0][c] + (t->v[f0 + 1][c] - t->v[f0][c]) * a;
}

static void eye_apply(const MotionVis *mv, f32 frame, f32 (*cv)[4], u8 *set)
{
    for (u32 r = 0; r < mv->neref; r++) {
        eye_track_at(&mv->eye.t[mv->eref[r].track], frame, cv[mv->eref[r].mesh]);
        set[mv->eref[r].mesh] = 1;
    }
}

// Whether material labels a and b are left / right twins: equal but for one 'L' against 'R' ("EyeL" / "EyeR", Sonic's "EyeL1" / "EyeR1")
static bool lr_twin_label(const char *a, const char *b)
{
    u32 diff = 0;
    for (; *a && *b; a++, b++)
        if (*a != *b) {
            if (!((*a == 'L' && *b == 'R') || (*a == 'R' && *b == 'L'))) return false;
            diff++;
        }
    return !*a && !*b && diff == 1;
}

u32 ult_fighter_model_eye_uv(UltFighterModel *fm, s32 motion, f32 frame, u64 face, bool traded, u32 *part, f32 (*mtx)[6], u32 cap)
{
    FighterMotions *fx = fm->motions;
    static int off = -1;   // SM_ULT_NOEYEUV=1: the materials' own values (the eyes fixed, as before 2026-12-30)
    if (off < 0) off = SM_ENV_ONCE("SM_ULT_NOEYEUV") && atoi(SM_ENV_ONCE("SM_ULT_NOEYEUV")) != 0;
    if (!fx || off || fm->m.nmesh > 1024) return 0;
    if (motion >= 0 && (u32)motion < fm->nmotions) motion_vis_load(fm, motion);
    const s32 fi = face ? ult_fighter_model_motion_by_kind(fm, face) : -1;
    if (fi >= 0) motion_vis_load(fm, fi);
    static f32 cv[1024][4];
    static u8 set[1024];
    u32 n = 0;
    bool any = false;
    for (u32 i = 0; i < fm->m.nmesh && !any; i++) any = fm->m.mesh[i].uv31_anim;
    if (!any) return 0;
    memset(set, 0, fm->m.nmesh);
    if (motion >= 0 && (u32)motion < fm->nmotions) eye_apply(&fx->mv[motion], frame, cv, set);
    if (fi >= 0) eye_apply(&fx->mv[fi], 0.0F, cv, set);
    static int keep = -1;   // SM_ULT_EYEUV_KEEP=1: a mirrored stance's eyes keep their own values (not their twins')
    if (keep < 0) keep = SM_ENV_ONCE("SM_ULT_EYEUV_KEEP") && atoi(SM_ENV_ONCE("SM_ULT_EYEUV_KEEP")) != 0;
    for (u32 i = 0; i < fm->m.nmesh && n < cap; i++) {
        const UltModelMesh *mm = &fm->m.mesh[i];
        if (!mm->uv31_anim || mm->part < 0) continue;
        // (a fighter drawn in its mirrored stance, its twins' poses traded (models.c ult_lr_unmirrored): the game draws the clip mirrored, so the eye on
        //  this side is its twin's mirror image; the eyes' uvs mirror each other, so the twin's value is drawn as it is)
        u32 src = i;
        if (traded && !keep)
            for (u32 k = 0; k < fm->m.nmesh; k++)
                if (k != i && fm->m.mesh[k].uv31_anim && lr_twin_label(mm->mat, fm->m.mesh[k].mat)) { src = k; break; }
        uv_matrix(set[src] ? cv[src] : fm->m.mesh[src].cv31, mtx[n]);
        part[n++] = (u32)mm->part;
    }
    return n;
}

// PT1231 ULT-FXMISC (claim ult.model.eye-shade): one motion's shading tracks at `frame` over the values in cv (per mesh: [0] CV30, [1] CV11, [2] x: CB1, y: CB3,
// each with set bits: 1 CV30, 2 CV11, 4 CB1, 8 CB3)
static void shade_apply(const MotionVis *mv, f32 frame, f32 (*cv)[3][4], u8 *set)
{
    for (u32 r = 0; r < mv->nsref; r++) {
        const UltMatTrack *t = &mv->shade.t[mv->sref[r].track];
        f32 v[4];
        eye_track_at(t, frame, v);
        const u32 m = mv->sref[r].mesh;
        if (t->vec == 30) memcpy(cv[m][0], v, sizeof v), set[m] |= 1;
        else if (t->vec == 11) memcpy(cv[m][1], v, sizeof v), set[m] |= 2;
        else if (t->vec == 1001) cv[m][2][0] = v[0], set[m] |= 4;
        else if (t->vec == 1003) cv[m][2][1] = v[0], set[m] |= 8;
    }
}

u32 ult_fighter_model_eye_shade(UltFighterModel *fm, s32 motion, f32 frame, u64 face, u32 *part, f32 (*sss)[4], f32 (*sss2)[4], u32 cap)
{
    FighterMotions *fx = fm->motions;
    static int off = -1;   // SM_ULT_NOEYESHADE=1: the materials' own values (as before PT1231)
    if (off < 0) off = getenv("SM_ULT_NOEYESHADE") && atoi(getenv("SM_ULT_NOEYESHADE")) != 0;
    if (!fx || off || fm->m.nmesh > 1024) return 0;
    bool any = false;
    for (u32 i = 0; i < fm->m.nmesh && !any; i++) any = fm->m.mesh[i].shade_anim;
    if (!any) return 0;
    if (motion >= 0 && (u32)motion < fm->nmotions) motion_vis_load(fm, motion);
    const s32 fi = face ? ult_fighter_model_motion_by_kind(fm, face) : -1;
    if (fi >= 0) motion_vis_load(fm, fi);
    static f32 cv[1024][3][4];
    static u8 set[1024];
    memset(set, 0, fm->m.nmesh);
    if (motion >= 0 && (u32)motion < fm->nmotions) shade_apply(&fx->mv[motion], frame, cv, set);
    if (fi >= 0) shade_apply(&fx->mv[fi], 0.0F, cv, set);
    static f32 k = -1.0F;   // (material_draw's: $SM_ULT_SSS scales the strength, $SM_ULT_SSSMODE the skin's structure)
    static int mode = -1;
    if (k < 0.0F) k = getenv("SM_ULT_SSS") ? (f32)atof(getenv("SM_ULT_SSS")) : 1.0F;
    if (mode < 0) mode = getenv("SM_ULT_SSSMODE") ? atoi(getenv("SM_ULT_SSSMODE")) : 1;
    const bool flags = !getenv("SM_ULT_NOFLAGS");
    u32 n = 0;
    for (u32 i = 0; i < fm->m.nmesh && n < cap; i++) {
        const UltModelMesh *mm = &fm->m.mesh[i];
        if (!mm->shade_anim || mm->part < 0) continue;
        f32 *s = sss[n], *s2 = sss2[n];
        memcpy(s, mm->sss0, 4 * sizeof(f32)), memcpy(s2, mm->sss20, 4 * sizeof(f32));
        // (material_draw's rule: a strength above 0 turns the scattering on with CustomVector11's colour, else (0.3, 0.05, 0))
        if (set[i] & 2) s[0] = cv[i][1][0], s[1] = cv[i][1][1], s[2] = cv[i][1][2];
        if (set[i] & 1) {
            if (cv[i][0][0] > 0.0F) {
                if (!(set[i] & 2) && mm->sss0[3] <= 0.0F) s[0] = 0.3F, s[1] = 0.05F, s[2] = 0.0F;
                s[3] = cv[i][0][0] * k, s2[0] = cv[i][0][1], s2[1] = (f32)mode;
            } else s[3] = 0.0F;
        }
        if (flags && (set[i] & 12)) {   // (sss2.z bits: 1 CustomBoolean1 off, 2 CustomBoolean3 off, 4 CustomBoolean4 off: claim ult.shader.fighter-flags)
            u32 b = (u32)s2[2];
            if (set[i] & 4) b = cv[i][2][0] > 0.5F ? b & ~1u : b | 1u;
            if (set[i] & 8) b = cv[i][2][1] > 0.5F ? b & ~2u : b | 2u;
            s2[2] = (f32)b;
        }
        if (getenv("SM_ULT_EYESHADE_LOG")) fprintf(stderr, "eyeshade motion %d %s set %u sss %.3f %.3f %.3f %.3f wrap %.2f flags %.0f (own %.3f %.0f)\n", (int)motion, mm->mat, set[i], (double)s[0], (double)s[1], (double)s[2], (double)s[3], (double)s2[0], (double)s2[2], (double)mm->sss0[3], (double)mm->sss20[2]);
        part[n++] = (u32)mm->part;
    }
    return n;
}

static const Clip *motion_clip(UltFighterModel *fm, s32 motion)
{
    FighterMotions *fx = fm->motions;
    if (!fx || !fx->have_f || motion < 0 || (u32)motion >= fm->nmotions) return NULL;
    MotionVis *mv = &fx->mv[motion];
    if (!mv->clip_tried) {
        mv->clip_tried = true;
        char path[256];
        if (ult_fighter_anim_path(&fx->f, (u32)motion, 0, path, sizeof path)) {
            const char *req[1] = { path };
            ult_fs_fetch(fx->f.game->fs, req, 1);
        }
        mv->clip = ult_fighter_clip(&fx->f, (u32)motion, NULL, NULL);
    }
    return mv->clip;
}

u32 ult_fighter_motion_files(const UltFighterModel *fm, char (*out)[192], u32 cap)
{
    const FighterMotions *fx = fm ? fm->motions : NULL;
    if (!fx || !fx->have_f) return 0;
    u32 n = 0;
    for (u32 m = 0; m < fx->f.motions.n; m++)
        for (u32 k = 0; k < fx->f.motions.m[m].nanims && n < cap; k++) {
            if (!ult_fighter_anim_path(&fx->f, m, k, out[n], sizeof out[n])) continue;
            bool dup = false;
            for (u32 j = n; j-- > 0 && !dup;) dup = !strcmp(out[j], out[n]);
            if (!dup) n++;
        }
    return n;
}

bool ult_fighter_motion_settled(const UltFighterModel *fm, s32 motion)
{
    const FighterMotions *fx = fm ? fm->motions : NULL;
    if (!fx || !fx->have_f || motion < 0 || (u32)motion >= fx->f.motions.n || !fx->f.game || !fx->f.game->fs) return true;
    char path[192];
    if (!ult_fighter_anim_path(&fx->f, (u32)motion, 0, path, sizeof path)) return true;
    return ult_fs_settled(fx->f.game->fs, path);
}

void ult_fighter_motion_warm(UltFighterModel *fm, s32 motion)
{
    motion_clip(fm, motion);
    motion_vis_load(fm, motion);
}

bool ult_fighter_motion_ready(const UltFighterModel *fm, s32 motion)
{
    const FighterMotions *fx = fm->motions;
    if (!fx || !fx->have_f || motion < 0 || (u32)motion >= fm->nmotions) return true;   // nothing to load
    return fx->mv[motion].clip_tried && fx->mv[motion].loaded;
}

bool ult_fighter_motion_keys_bone(UltFighterModel *fm, s32 motion, u32 b)
{
    const Clip *c = motion_clip(fm, motion);
    const FighterMotions *fx = fm->motions;
    if (!c || !fx || !fx->model_to_c00 || b >= fm->m.nbones) return true;
    const s32 j = fx->model_to_c00[b];
    if (j < 0) return true;
    for (u8 ch = 0; ch < SM_CH_COUNT; ch++)
        if (anim_find_track(c, (u16)j, ch)) return true;
    return false;
}

f32 ult_fighter_motion_length(UltFighterModel *fm, s32 motion)
{
    const Clip *c = motion_clip(fm, motion);
    return c ? c->length : 0.0F;
}

static f32 s_wide_k = 1.0F;
void ult_model_set_wide(f32 k) { s_wide_k = k; }
// (this thread's poses unstretched whatever the menus' rule: the decal tee's build, suitdraw.c, fits its picture on the unstretched model)
static _Thread_local bool s_wide_off;
void ult_model_wide_off_this_thread(bool off) { s_wide_off = off; }
#define WIDE_K (s_wide_off ? 1.0F : s_wide_k)
bool ult_fighter_demo_pose_flat(UltFighterModel *fm, s32 motion, f32 frame, f32 rot_y, RmMtx34 *world)
{
    const f32 k = s_wide_k;
    s_wide_k = 1.0F;
    const bool r = ult_fighter_demo_pose(fm, motion, frame, rot_y, world);
    s_wide_k = k;
    return r;
}
bool ult_fighter_demo_pose(UltFighterModel *fm, s32 motion, f32 frame, f32 rot_y, RmMtx34 *world) { return ult_fighter_demo_pose_ex(fm, motion, frame, rot_y, world, false); }

static bool demo_pose_impl(UltFighterModel *fm, s32 motion, f32 frame, f32 rot_y, RmMtx34 *world, s32 keep_trans, bool rest);
bool ult_fighter_demo_pose_ex(UltFighterModel *fm, s32 motion, f32 frame, f32 rot_y, RmMtx34 *world, bool keep_trans)
{
    return demo_pose_impl(fm, motion, frame, rot_y, world, keep_trans ? 1 : 0, false);
}

// The win and select poses: Trans's height kept (x and z stay at the origin). The win motions put the fighter at its height through Trans.y: Kirby's
// are 4.3 to 6.9 units, Little Mac's second 9.3; with it zeroed they sank into the floor.
bool ult_fighter_demo_pose_lift(UltFighterModel *fm, s32 motion, f32 frame, f32 rot_y, RmMtx34 *world)
{
    return demo_pose_impl(fm, motion, frame, rot_y, world, 2, false);
}

// The rest pose through the same steps (the c00 skeleton at rest, the wide rule's stretch): the skin studio's shirt sheets' T-pose.
bool ult_fighter_rest_pose(UltFighterModel *fm, f32 rot_y, RmMtx34 *world) { return demo_pose_impl(fm, -1, 0.0F, rot_y, world, 0, true); }

static bool demo_pose_impl(UltFighterModel *fm, s32 motion, f32 frame, f32 rot_y, RmMtx34 *world, s32 keep_trans, bool rest)
{
    FighterMotions *fx = fm->motions;
    const Clip *c = rest ? NULL : motion_clip(fm, motion);
    RmMtx34 root;
    mtx_identity(&root);
    f32 cy = cosf(rot_y), sy = sinf(rot_y);
    root.m[0][0] = cy, root.m[0][2] = sy, root.m[2][0] = -sy, root.m[2][2] = cy;
    if ((!c && !rest) || !fx || !fx->f.have_skel) {
        for (u32 b = 0; b < fm->m.nbones; b++) mtx_mul(&root, &fm->m.bone[b].bind, &world[b]);
        return false;
    }
    // the motion on the c00 skeleton (the clip's joints), then onto the model's bones by name
    const UltSkeleton *sk = &fx->f.skel;
    u32 n = sk->nbones;
    BonePose *bp = calloc(n ? n : 1, sizeof *bp);
    RmMtx34 *cw = malloc(sizeof *cw * (n ? n : 1));
    anim_pose_rest(&sk->core, bp);
    if (c) {
        if (frame > c->length) frame = c->length;
        if (frame < 0.0F) frame = 0.0F;
        anim_pose_apply(c, frame, bp, (u16)n);
    }
    for (u32 j = 0; j < n; j++) {
        f32 q[4] = { 0, 0, 0, 1 };
        if (bp[j].flags & SM_BONE_QUAT) memcpy(q, bp[j].r, sizeof q);
        else anim_euler_to_quat(bp[j].r, q);
        Vec3 t = bp[j].t;
        if ((s32)j == sk->trans && keep_trans != 1) t = (Vec3){ 0, keep_trans == 2 ? t.y : 0.0F, 0 };   // root motion stays at the origin (an entrance prop's Trans is its flight in its owner's frame: kept)
        RmMtx34 l;
        mtx_local(q, bp[j].s, t, &l);
        s32 p = sk->bone[j].parent;
        if (p >= 0) mtx_mul(&cw[p], &l, &cw[j]);
        else mtx_mul(&root, &l, &cw[j]);
    }
    // the wide rule's menu poses (ult_model_set_wide): the fighter's own model (an article's or a prop's is never stretched), about the origin the pose stands at
    if (WIDE_K != 1.0F && keep_trans != 1 && !strchr(fm->name, '/')) {
        if (!fx->neck_done) {
            bool named;
            fx->neck_done = true;
            fx->neck = ult_skeleton_neck(sk, &named);
            if (fx->neck == 0) fx->neck = -1;   // (the root is no neck)
            if (fx->neck > 0) {
                fx->head = calloc(n, 1);
                sm_wide_head_mask(n, sk->core.parent, NULL, fx->neck, fx->head);
            }
        }
        const s32 neck = fx->neck > 0 ? fx->neck : -1;
        const f32 sx = neck >= 0 ? sm_wide_shift(WIDE_K, 0.0F, cw[neck].m[0][3]) : 0.0F, sz = neck >= 0 ? sm_wide_shift(WIDE_K, 0.0F, cw[neck].m[2][3]) : 0.0F;
        for (u32 j = 0; j < n; j++) {
            if (neck >= 0 && fx->head && fx->head[j]) sm_wide_mtx34_head(cw[j].m, sx, sz);
            else sm_wide_mtx34_body(cw[j].m, WIDE_K, 0.0F, 0.0F);
        }
    }
    for (u32 b = 0; b < fm->m.nbones; b++) {
        s32 j = fx->model_to_c00 ? fx->model_to_c00[b] : -1;
        if (j >= 0 && (u32)j < n) world[b] = cw[j];
        else if (fm->m.bone[b].parent >= 0) ult_model_rest_child(&fm->m, world, b, &world[b]);
        else mtx_mul(&root, &fm->m.bone[b].bind, &world[b]);
    }
    free(bp);
    free(cw);
    return true;
}

bool ult_fighter_motion_trans(UltFighterModel *fm, s32 motion, f32 frame, f32 out[3])
{
    FighterMotions *fx = fm->motions;
    const Clip *c = fx ? motion_clip(fm, motion) : NULL;
    out[0] = out[1] = out[2] = 0.0F;
    if (!c || !fx->f.have_skel || fx->f.skel.trans < 0) return false;
    const UltSkeleton *sk = &fx->f.skel;
    BonePose *bp = calloc(sk->nbones ? sk->nbones : 1, sizeof *bp);
    if (!bp) return false;
    anim_pose_rest(&sk->core, bp);
    anim_pose_apply(c, frame < 0.0F ? 0.0F : frame > c->length ? c->length : frame, bp, (u16)sk->nbones);
    out[0] = bp[sk->trans].t.x, out[1] = bp[sk->trans].t.y, out[2] = bp[sk->trans].t.z;
    free(bp);
    return true;
}

// --- stages -------------------------------------------------------------------------------------------

#define STAGE_SETS 15
typedef struct StageSets {
    const char *id, *dir;
    const char *sets[STAGE_SETS];
    u16 far_mask;
    const char *light, *probes;   // under <dir>/../render: the light set and the fighters' ambient probes (the phase drawn)
    f32 probe_x, probe_y;         // where the fighters' ambient is sampled (the stage's middle, at its spawn height)
    f32 probe_dy;                 // per fighter: the sample's height above its feet (the spawn height minus the ground's)
    u16 depth_mask;               // far sets drawn first but depth-tested in the match view (the landscape: its meshes overlap in the game's own order)
    f32 emi;                      // the emission-only materials' linear scale when the stage's fit differs from the default 2.1
    f32 bake_g, bake_lm, bake_d;  // the baked materials' scene gain and lightmap gain when the stage's fit differs (0: the default 0.4 / 2)
    f32 sky_k;                    // the sky dome's gain factor (0: 1)
    bool bake_nm;                 // lightmapped materials that also have normal / PRM maps count as baked (the bump is dropped)
    u16 lamp_mask;                // the sets (bit k) that get the extra ambient `lamp` (the stage's point lights stand in as a flat add)
    f32 lamp[3];
    u16 hold_mask;                // the sets (bit k) whose clip is held at hold_frame instead of looping (a clip of the stage's events, played by its code)
    f32 hold_frame;
    u16 bb_mask;                  // the sets (bit k) turned with the camera about their *_BILLBOARD* bone (claim ult.stage.dl-billboard)
    u16 tilt_mask;                // the sets (bit k) that roll with the stage's collision (Lylat Cruise's ship; claim ult.stage.lylat-tilt)
    u16 shift_mask;               // the sets (bit k) the stage's code moves from their rest pose by `shift` (x, y): the collision's dynamic offset
    f32 shift[2];
    f32 season_frame;             // > 0: the set's material clip is sampled at this frame, not run (Yoshi's Island's season; claim ult.stage.yi-season)
} StageSets;
// Final Destination's sets (claim ult.stage.fd-models): the platform (ring_set), its decorations and
// shadow ring, and the default loop background (space), which draws first as the backdrop.
// Battlefield's (claim ult.stage.bf-models): the far backdrop first (the day sky dome, the sun, the sky islands,
// the landscape, the falls), then the ring (ring_nocastshadow_set: there is no ring_set), the three platforms,
// the plants, the banners at rest and the water. Left out: the sky islands (bg_far_skycity_set: their cards draw
// as opaque rectangles here, the material's cut-out isn't read yet), the birds (animated), the additive light
// rays, the hidden floating_plate_sub_set and the transition sets; the day-to-night colour cycle isn't imported.
static const StageSets kStages[] = {
    { "fd", "stage/end/normal/model",
      { "ring_set", "ring_decorations_set", "shadow_end_ring_set", NULL }, 0x0,   // (the backdrop: the worlds of kWorlds, drawn first)
      // Final Destination cycles light sets (light, dark, median and the blends); a match starts in the red "dark" one
      // (the emulator's frame at tick 400, research/ultimate/graphics.md)
      "light/light_dark.nuanmb", "chara_dark.shpcanim", 0.0F, 12.0F, 12.0F },
    // Smashville (claim ult.stage.sv-models): the static sets of the phase a match starts in (night: the game's frame at tick 400 shows
    // stars and lit windows; the clock sets, guests, taxis, balloons, the live decoration, the car and the nest are left out, they come
    // and go): the sky, the town backdrop, the stage, the platform at rest, the windows' glow and the platform's glow, and the stage's spot lights
    // and their sparkles (dyr_mainstagelight_set). The four window-light sets are the same cards lit four ways (which windows are on): drawn
    // together they z-fought; the night's is 03 (the game's frame at tick 300: the town hall and the far houses lit, the Able Sisters' shop
    // dark), laid on the town's windows as decals (claim ult.stage.sv-windows)
    { "smashville", "stage/animal_village/normal/model",
      { "stc_sky45_set", "stc_bg_set", "stc_mainstage_set", "dyr_ashiba_hmdl_set", "stc_bg_windowlight03_set^", "dyr_ashibahikari_set",
        "dyr_mainstagelight_set", NULL },
      0x3, "light/light03.nuanmb", "chara_night.shpcanim", 0.0F, 12.0F, 0.0F },
    // Yoshi's Story (claim ult.stage.ys-models; the folder is yoshi_cartboard): the cardboard backdrops, the ground and the floating platform
    // at rest, the stop sign (tosanzo_set) and the shy guy (heiho_set) at their rest poses (cloudrift_set, a single card with no rest look, and the dust are left out)
    { "yoshis_story", "stage/yoshi_cartboard/normal/model",
      { "bg2_set", "bg1_set", "ground_set", "floatingfloor_set", "tosanzo_set", "heiho_set", NULL },
      0x3, "light/light00.nuanmb", "chara.shpcanim", 0.0F, 12.0F, 0.0F, 0x3, 1.63F, 0.34F },   // (bake_g 0.34: the cardboard trunk and ground clipped at the default 0.4; claim ult.stage.ys-bake)
    // Kalos Pokemon League (claim ult.stage.kalos-models): the big hall's room, its ring and the blend cards, the room a match starts in (the
    // other rooms, the fire / water / steel / dragon changes and the transitions, the Pokemon and the effects are left out)
    { "kalos", "stage/poke_kalos/normal/model",
      { "stc_b00_bighall_bg_set", "stc_b00_battlering_bighall_set", "stc_b00_bighall_blend_buffer_set", "stc_b00_yakumono_bighall_surinuke_set", NULL },
      0x0, "light/light00.nuanmb", "chara_bighall.shpcanim", 0.0F, 12.0F, 0.0F, 0, 0.08F, 0.9F, 8.0F, 0.0F, 0.0F, true },
    // Pokemon Stadium 2 (claim ult.stage.ps2-models): the normal form's static sets (the form changes, the Pokemon, the spotlights and the
    // screen's video are left out)
    { "ps2", "stage/poke_stadium2/normal/model",
      { "stc_nightsky_set", "studiumdoom_set", "stc_audience_set", "stc_auroravision_set", "studiumlight_set", "stc_ring_set", "stc_st_ashibal_set",
        "stc_st_ashibar_set", NULL },
      // (emission 2.4, was 1.2: the frame's mean colour (41, 46, 52) against the game's (54, 61, 69) above the stage; 2.4 gives (51, 58, 64), whole-frame
      // MAE 27.8 -> 27.1; claim ult.stage.ps2-level)
      0x3, "light/light00.nuanmb", "chara.shpcanim", 0.0F, 12.0F, 0.0F, 0x1, 2.4F, 0.14F, 4.0F, 1.2F },
    // Town and City (claim ult.stage.town-models; the folder is animal_city): the village phase's static sets (the guests, the bus, the clocks
    // and the lift's phase change are left out)
    { "town", "stage/animal_city/normal/model",
      { "stc_sky_04_set", "dyr_bg_village_set", "dyr_ring_village_set", "stc_ring_fighter_set", "stc_ring_fighter_light_set", "dyr_light_05_set", "dyr_ring_lift_set", NULL },
      0x3, "light/light_03.nuanmb", "chara_night.shpcanim", 0.0F, 12.0F, 0.0F, 0x2, 0.0F, 0.0F, 0.0F, 0.0F, 0.4F, false, 0x0C, { 0.4F, 0.2F, 0.2F } },
    { "battlefield", "stage/battlefield/normal/model",
      { "bg_skydome_set", "bg_solar_eclipse_set", "bg_ground_set", "bg_falls_set", "bg_far_skycity_set", "ring_nocastshadow_set",
        "floating_plate_set", "ring_plant_set", "ring_flag_set", "ring_effects_r_set", "ring_effects_set", NULL },
      0x1F, "light/light00.nuanmb", "chara.shpcanim", 0.0F, 24.0F, 0.0F, 0x0C },
    // Pokemon Stadium (claim ult.stage.ps1-models; the folder is poke_stadium): the normal form's static sets (the form changes, the screen (aurora_vision_set: its video panel draws white),
    // the crowd's animation and the spotlights' flares are left out)
    { "ps1", "stage/poke_stadium/normal/model",
      { "bg_set", "stadium_set", "stage_set", "normaltype_set", NULL },
      0x1, "light/light00.nuanmb", "chara.shpcanim", 0.0F, 12.0F, 0.0F, 0, 1.2F, 0.42F, 4.0F, 1.2F },
    // Unova Pokemon League (claim ult.stage.unova-models; the folder is poke_unova): the castle's static sets (the dragons and the break-up phase are left out)
    { "unova", "stage/poke_unova/normal/model",
      { "s13_a", "s13_g", "s13_siro_hole", NULL },
      0x1, "light/light00.nuanmb", "chara.shpcanim", 0.0F, 12.0F, 0.0F },
    // Green Greens (claim ult.stage.greens-models; the folder is kirby_greens): the backdrop, the island, the ring, Whispy and the plants
    { "greens", "stage/kirby_greens/normal/model",
      { "enkei_set", "ground_set", "ring_set", "whispy_set", "plant_set", NULL },
      0x1, "light/light00.nuanmb", "chara.shpcanim", 0.0F, 12.0F, 0.0F, 0x1 },   // (depth-tested backdrop: the island and its mountains hide behind the sea / cloud cards otherwise; claim ult.stage.greens-island)
    // Norfair (claim ult.stage.norfair-models; the folder is metroid_norfair)
    { "norfair", "stage/metroid_norfair/normal/model",
      { "stc_background_set", "dys_magma_set", "dyr_magma_b_set", "stc_waterfall_set", "dyr_foothold_set", "dyr_ring_set", NULL },
      0x1, "light/light00.nuanmb", "chara.shpcanim", 0.0F, 12.0F, 0.0F, 0x3F, 0.0F, 1.5F, 6.0F, 0.0F },   // (all sets depth-tested: the pillars, the tower and the rock outcrops hide behind the lava / wall cards otherwise; claim ult.stage.norfair-depth)
    // Small Battlefield (claim ult.stage.bfs-models): Battlefield's sets under its own folder (the same names and materials; the ring is smaller)
    { "battlefield_s", "stage/battlefield_s/normal/model",
      { "bg_skydome_set", "bg_solar_eclipse_set", "bg_ground_set", "bg_falls_set", "bg_far_skycity_set", "ring_nocastshadow_set",
        "floating_plate_set", "ring_plant_set", "ring_flag_set", "ring_effects_r_set", "ring_effects_set", NULL },
      0x1F, "light/light00.nuanmb", "chara.shpcanim", 0.0F, 24.0F, 0.0F, 0x0C },
    // Dream Land (N64) (claim ult.stage.dl-models; the folder is kirby_pupupu64): the sky and clouds, the stars on the tree, the island with
    // Whispy's trunk and crown, the platforms, Whispy's face and the flowers. The face and the flowers share one 883-frame clip of Whispy's
    // events (kirby_pupupu64.stdat whispy_animation_sections: turns, blinks, the blows left and right); the stage's code plays its sections,
    // so it is held at the right-facing rest, frame 54 (the game's face at the match's start; claim ult.stage.dl-whispy)
    { "dreamland", "stage/kirby_pupupu64/normal/model",
      { "stc_bg_set", "stc_stars_set", "stc_ring_set", "stc_surinuke_set", "dyr_pupupuwispyanim_topn_set", "dys_wispyanim_flower_set", NULL },
      0x1, "light/light00.nuanmb", "chara.shpcanim", 0.0F, 12.0F, 0.0F, 0, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, false, 0, { 0 }, 0x30, 54.0F, 0x1 },
    // The SSB64 / Melee stages (PB-U-STG64, claim ult.stage.models-64melee): each stage's static and moving-at-rest sets, picked from the
    // folder's list by role (backdrop first; the hazards' sets, the shadow-only sets and the creatures' clips are left out). Untuned: the
    // default emission / bake gains and the first light set.
    { "castle64", "stage/mario_castle64/normal/model",
      { "stc_bg_set", "stc_ring_set", "stc_surinuke_set", "dyr_floor_set", "dyr_triangle_l_set", "dyr_triangle_r_set", NULL },
      0x1, "light/light00.nuanmb", "chara.shpcanim", 0.0F, 12.0F, 0.0F },
    { "jungle64", "stage/dk_jungle/normal/model",
      { "stc_background_set", "stc_battlestage_set", "stc_plant_set", "dyr_moveplate_01", "dyr_moveplate_02", NULL },
      0x1, "light/light00.nuanmb", "chara.shpcanim", 0.0F, 12.0F, 0.0F, 0, 1.0F },   // (emission scale 1.0: the dark jungle's whole-frame mean (76,54,10) -> (54,39,8) for the game's (54,39,15); claim ult.stage.jungle-emi)
    { "hyrule64", "stage/zelda_hyrule/normal/model",
      { "stc_bg_set", "stc_ring_all_set", "stc_surinuke_set", NULL },
      0x1, "light/light00.nuanmb", "chara.shpcanim", 0.0F, 12.0F, 0.0F },
    { "happytree", "stage/yoshi_story/normal/model",
      { "hrc_grdoldyoshibg_set", "hrc_grdoldyoshifield_set", "hrc_grdoldyoshifloor_set", "hrc_grdoldyoshitree_set", "mclouda_set", "mcloudb_set", "mcloudc_set", NULL },
      0x1, "light/light00.nuanmb", "chara.shpcanim", 0.0F, 12.0F, 0.0F },
    { "saffron", "stage/poke_yamabuki/normal/model",
      { "skydome_set", "bg_middle_set", "main_ring_set", "main_ring_door_set", "floating_floora_set", "floating_floorb_set", NULL },
      0x3, "light/light00.nuanmb", "chara.shpcanim", 0.0F, 12.0F, 0.0F },
    { "mk64", "stage/mario_past64/normal/model",
      { "bg_set", "bgfence_set", "ring_set", "balancelift_set", "balancelift_kasya_set", "balancelift_rope_set", NULL },
      0x1, "light/light00.nuanmb", "chara.shpcanim", 0.0F, 12.0F, 0.0F },
    { "fountain", "stage/kirby_fountain/normal/model",
      { "sky_all_set", "bg1_set", "ring_set", "object_only_water_set~0", "floating_floor_set@-48.5,25", "floating_floor_set@48.5,25", "glowing_ring_set", "object_all_set", "waterfall_all_set",
        "waterfall_upper_set", NULL },
      0x3, "light/light00.nuanmb", "chara.shpcanim", 0.0F, 12.0F, 0.0F },
    { "kongofalls", "stage/dk_waterfall/normal/model",
      { "sky_set", "bg_set", "ring_set", "river_set", "rivera_set", "wood_ashibal_set", "wood_ashibar_set", NULL },
      0x3, "light/light00.nuanmb", "chara.shpcanim", 0.0F, 12.0F, 0.0F },
    // The Brawl / Smash 4 stages' Ultimate versions (research/ultimate/stages.md). Yoshi's Island (folder yoshi_island), the spring look: sky,
    // backdrop, the ring (main stage) and the high platform (s63_yak_yuka, raised to its collision's place, +25.07: claim ult.stage.dyn-static-offset);
    // the two lifts and the Shy Guy (s63_yak_lift, _lift02, _heyho) come with the hazards and stay out
    { "yoshis_island", "stage/yoshi_island/normal/model",
      { "s63_sky", "s63_bg", "s63_ring", "s63_yak_yuka", NULL },
      0x3, "light/light00.nuanmb", "chara_autum.shpcanim", 0.0F, 12.0F, 0.0F, .hold_mask = 0xF, .hold_frame = 1800.0F, .shift_mask = 0x8, .shift = { 0.0F, 25.0664F }, .season_frame = 1800.0F },
    // WarioWare, Inc. (folder wario_madein): the room's backdrop and the playing field (the microgames' sets are left out)
    { "warioware", "stage/wario_madein/normal/model",
      { "stgmadein00e", "stgmadein00", NULL },
      0x1, "light/light00.nuanmb", "chara.shpcanim", 0.0F, 12.0F, 0.0F, 0x1 },   // (depth-tested backdrop: the room's lines are cards in front of its wall cards; claim ult.stage.warioware-room)
    // Flat Zone X (folder flatzonex): the first scene (Fire: gw3_00.lvd's S66_FIRE platforms), as it stands without its steps, manhole and the crowd of
    // Mr. Game & Watch figures (stc__fire_step_set, _manhore_01_set, _etc_set: the scene's code places them; the collision's steps are off too)
    { "flatzonex", "stage/flatzonex/normal/model",
      { "stc__fire_set", "stc__fire_building_set", "stc__game_watch_body_set", NULL },
      0x1, "light/light00.nuanmb", "chara.shpcanim", 0.0F, -40.0F, 0.0F },
    // Boxing Ring (folder punchoutsb): the crowd's backdrop, the ring and its ropes
    { "boxing", "stage/punchoutsb/normal/model",
      { "stc_c01_bg_set", "stc_bg_crowd_set", "stc_a01_audience_back_set", "stc_a00_audience_front_set", "stc_a00_ring_set", "stc_side_ropef_set",
        "stc_4_side_ropel_y_set", "stc_4_side_roper_y_set", NULL },
      0x7, "light/light_00.nuanmb", "chara_light_off.shpcanim", 0.0F, 12.0F, 0.0F },
    // Lylat Cruise (folder fox_lylatcruise): the space phase's backdrop and the ship (dyr_zgdiff_set)
    { "lylat", "stage/fox_lylatcruise/normal/model",
      { "dyr_space_set", "dyr_zgdiff_set", NULL },
      0x1, "light/light00.nuanmb", "chara_00.shpcanim", 0.0F, 12.0F, 0.0F, .tilt_mask = 0x2 },
};

// The Battlefield and Omega forms ("<id>:battle", "<id>:end"; claims ult.stage.form-models, research/ultimate/stage_forms.md): a stage's `battle`
// folder holds the scenery of both (the archive has no `end` folder): the backdrop sets, main_ring_set (the ring both forms stand on) and
// floating_plate_set (the three platforms, the Battlefield form only), and its own fighter probes: b_chara*.shpcanim (Battlefield form) and
// e_chara*.shpcanim (Omega form). A form row replaces a stage's set list and the masks that index it (the base's masks refer to its own
// list); everything else (light, bake fits, the probe point) is the stage's own. Sets listed after the ring come last so dropping the platform
// ones in the Omega form shifts nothing a mask names. Stages with no battle folder (Final Destination, Battlefield, Small Battlefield) are
// their own form: the Omega form drops floating_plate_set from Battlefield's list, the Battlefield form adds it to Final Destination's.
typedef struct FormSets {
    const char *id, *dir;
    const char *light;     // under <dir>/../render when the stage's own file isn't in the battle folder (NULL: the stage's)
    const char *probes;    // the probes' name without the b_ / e_ prefix (NULL: the stage's)
    const char *sets[STAGE_SETS];
    u16 far_mask, depth_mask, lamp_mask, hold_mask, bb_mask;
    f32 hold_frame;
} FormSets;
static const char *const kPlateSets[] = { "floating_plate_set", "dyr_ashibahikari_set", NULL };   // (a platform's own: the Omega form has none)
static const FormSets kForms[] = {
    { "smashville", "stage/animal_village/battle/model", NULL, NULL,
      { "stc_sky45_set", "stc_bg_set", "stc_bg_windowlight03_set^", "main_ring_set", "floating_plate_set", "dyr_ashibahikari_set", NULL }, 0x3, 0, 0, 0, 0, 0 },
    { "town", "stage/animal_city/battle/model", NULL, NULL,
      { "stc_sky_04_set", "dyr_bg_village_set", "main_ring_set", "stc_ring_fighter_light_set", "dyr_light_05_set", "floating_plate_set", NULL },
      0x3, 0x2, 0x0C, 0, 0, 0 },
    { "ps2", "stage/poke_stadium2/battle/model", NULL, NULL,
      { "stc_nightsky_set", "studiumdoom_set", "stc_audience_set", "stc_auroravision_set", "studiumlight_set", "main_ring_set", "floating_plate_set", NULL },
      0x3, 0x1, 0, 0, 0, 0 },
    { "kalos", "stage/poke_kalos/battle/model", NULL, "chara.shpcanim",
      { "stc_b00_bighall_bg_set", "main_ring_set", "stc_b00_bighall_blend_buffer_set", "floating_plate_set", NULL }, 0x0, 0, 0, 0, 0, 0 },
    { "ps1", "stage/poke_stadium/battle/model", NULL, NULL,
      { "bg_set", "stadium_set", "main_ring_set", "floating_plate_set", NULL }, 0x1, 0, 0, 0, 0, 0 },
    // Lylat Cruise's forms: the static sky, the Falco-less rotating ring and Arwing (its normal form's row, with the ship's roll, is kStages')
    { "lylat", "stage/fox_lylatcruise/battle/model", "light/light03.nuanmb", "chara.shpcanim",
      { "dyr_space_set", "dyr_spacemainrotate_set", "main_ring_set", "floating_plate_set", NULL }, 0x1, 0, 0, 0, 0, 0 },
    { "unova", "stage/poke_unova/battle/model", NULL, NULL,
      { "s13_a", "main_ring_set", "floating_plate_set", NULL }, 0x1, 0, 0, 0, 0, 0 },
    { "yoshis_story", "stage/yoshi_cartboard/battle/model", NULL, NULL,
      { "bg2_set", "bg1_set", "main_ring_set", "floating_plate_set", NULL }, 0x3, 0x3, 0, 0, 0, 0 },
    { "greens", "stage/kirby_greens/battle/model", NULL, NULL,
      { "enkei_set", "main_ring_set", "main_ring_assets_set", "whispy_set", "leaf_set", "floating_plate_set", NULL }, 0x1, 0x1, 0, 0, 0, 0 },
    { "norfair", "stage/metroid_norfair/battle/model", NULL, NULL,
      { "stc_background_set", "dys_magma_set", "dyr_magma_b_set", "stc_waterfall_set", "main_ring_set", "floating_plate_set", NULL },
      0x1, 0x3F, 0, 0, 0, 0 },
    { "dreamland", "stage/kirby_pupupu64/battle/model", NULL, NULL,
      { "stc_bg_set", "main_ring_set", "dyr_pupupuwispyanim_topn_set", "floating_plate_set", NULL }, 0x0, 0, 0, 0x4, 0x1, 54.0F },
    // The forms of the stages added after the forms (PB-U-FORMS2; claim ult.stage.form-models2): each battle folder's backdrop sets, main_ring_set
    // and floating_plate_set; the props (Shy Guys, birds, the spotlights' and the crowd's clips, the splash) are left out as in the normal form
    { "castle64", "stage/mario_castle64/battle/model", NULL, "chara.shpcanim",
      { "stc_bg_set", "main_ring_set", "floating_plate_set", NULL }, 0x1, 0, 0, 0, 0, 0 },
    { "jungle64", "stage/dk_jungle/battle/model", NULL, "chara.shpcanim",
      { "background_set", "main_ring_set", "main_ring_plant_set", "floating_plate_set", NULL }, 0x1, 0, 0, 0, 0, 0 },
    { "hyrule64", "stage/zelda_hyrule/battle/model", NULL, "chara.shpcanim",
      { "stc_bg_set", "main_ring_set", "floating_plate_set", NULL }, 0x1, 0, 0, 0, 0, 0 },
    { "happytree", "stage/yoshi_story/battle/model", NULL, "chara.shpcanim",
      { "hrc_grdoldyoshibg_set", "main_ring_set", "main_ring_sub_set", "floating_plate_set", NULL }, 0x1, 0, 0, 0, 0, 0 },
    { "saffron", "stage/poke_yamabuki/battle/model", NULL, "chara.shpcanim",
      { "skydome_set", "bg_middle_set", "main_ring_set", "floating_plate_set", NULL }, 0x3, 0, 0, 0, 0, 0 },
    { "mk64", "stage/mario_past64/battle/model", NULL, "chara.shpcanim",
      { "bg_set", "main_ring_set", "floating_plate_set", NULL }, 0x1, 0, 0, 0, 0, 0 },
    { "fountain", "stage/kirby_fountain/battle/model", NULL, "chara.shpcanim",
      { "sky_all_set", "bg1_set", "main_ring_set", "main_ring_glowing_ring_set", "main_ring_waterfall_all_set", "floating_plate_set", NULL },
      0x3, 0, 0, 0, 0, 0 },
    { "kongofalls", "stage/dk_waterfall/battle/model", NULL, "chara.shpcanim",
      { "sky_set", "bg_set", "main_ring_set", "river_set", "rivera_set", "floating_plate_set", NULL }, 0x3, 0, 0, 0, 0, 0 },
    { "yoshis_island", "stage/yoshi_island/battle/model", NULL, NULL,
      { "s63_sky_set", "s63_bg_set", "main_ring_set", "floating_plate_set", NULL }, 0x3, 0, 0, 0, 0, 0 },
    { "warioware", "stage/wario_madein/battle/model", NULL, "chara.shpcanim",
      { "stgmadein00e", "main_ring_set", "floating_plate_set", NULL }, 0x1, 0, 0, 0, 0, 0 },
    { "flatzonex", "stage/flatzonex/battle/model", NULL, "chara.shpcanim",
      { "background_set", "background_screen_set", "main_ring_set", "floating_plate_set", NULL }, 0x3, 0, 0, 0, 0, 0 },
    { "boxing", "stage/punchoutsb/battle/model", NULL, "chara.shpcanim",
      { "stc_c01_bg_set", "stc_bg_crowd_set", "main_ring_set", "floating_plate_set", NULL }, 0x3, 0, 0, 0, 0, 0 },   // (the crowd's texture-animated rows draw over the ring: left out)
};

static bool plate_set(const char *s)
{
    for (u32 i = 0; kPlateSets[i]; i++)
        if (!strcmp(s, kPlateSets[i])) return true;
    return false;
}

// The StageSets of `base` in `form` (ULT_FORM_NORMAL: the row itself), built into *out with its set names in names[]. false: no such row.
static bool stage_form_sets(const StageSets *base, const char *id, UltForm form, StageSets *out, char probes[96])
{
    const FormSets *fr = NULL;
    for (u32 i = 0; form != ULT_FORM_NORMAL && i < sizeof kForms / sizeof kForms[0]; i++)
        if (!strcmp(kForms[i].id, id)) fr = &kForms[i];
    if (base) *out = *base;
    else memset(out, 0, sizeof *out);
    if (form == ULT_FORM_NORMAL) return base != NULL;
    u32 n = 0;
    if (fr) {   // a stage with a battle folder
        out->id = fr->id, out->dir = fr->dir;
        if (fr->light) out->light = fr->light;
        out->far_mask = fr->far_mask, out->depth_mask = fr->depth_mask, out->lamp_mask = fr->lamp_mask;
        out->hold_mask = fr->hold_mask, out->bb_mask = fr->bb_mask, out->hold_frame = fr->hold_frame;
        out->tilt_mask = out->shift_mask = 0;   // (the base's roll and offsets index its own list; a form's ring stands still)
        if (!base) out->light = fr->light, out->probe_y = 12.0F;
        const char *pr = fr->probes ? fr->probes : base ? base->probes : NULL;
        if (pr) snprintf(probes, 96, "%c_%s", form == ULT_FORM_BATTLE ? 'b' : 'e', pr), out->probes = probes;
        else out->probes = NULL;
        memset(out->sets, 0, sizeof out->sets);
        for (u32 i = 0; i < STAGE_SETS && fr->sets[i]; i++)
            if (form == ULT_FORM_BATTLE || !plate_set(fr->sets[i])) out->sets[n++] = fr->sets[i];
        return true;
    }
    if (!base) return false;
    // its own folder is its form: the platforms are added to (Final Destination) or taken from (Battlefield) the list
    out->tilt_mask = out->shift_mask = 0;
    memset(out->sets, 0, sizeof out->sets);
    bool has_plate = false;
    for (u32 i = 0; i < STAGE_SETS && base->sets[i]; i++) {
        has_plate |= !strcmp(base->sets[i], "floating_plate_set");
        if (form == ULT_FORM_BATTLE || !plate_set(base->sets[i])) out->sets[n++] = base->sets[i];
    }
    if (form == ULT_FORM_BATTLE && !has_plate && n < STAGE_SETS) out->sets[n++] = "floating_plate_set";
    return true;
}

// A backdrop that cycles through worlds (claim ult.stage.fd-worlds). Final Destination's param/end.stdat lists, per world w, its model sets
// (landscape_<w>_models), how long it stays (<w>_world_length, frames from the frame it appears) and its colour correction keys; per change
// w -> v the change's set (landscape_<w>_to_<v>_models) and two frames of the change: where the old world stops drawing and where the new
// one appears (frame 0 of its clips). The two frame keys have no known label: they are named here by hash (each follows its world's colour
// list in the file; the shorter key is the stop frame). The worlds' clips play once per visit (each is longer than its world's stay).
typedef struct StageWorldDef {
    const char *stage;            // StageSets id
    const char *file;             // under <stage folder>/param
    const char *world[4];         // in cycle order: world k changes into world k + 1, the last into the first
    u64 stop_key[4], show_key[4];
    f32 start;                    // the first world's clip frame at match tick 0 (claim ult.stage.fd-world-phase)
    // the stage-effect locator (stage/<folder>/normal/effect/effect_locator.xmb) the stage's own code plays while world k stands: the
    // executable's FD class picks it by world (claim ult.stage.exe-world-fx; research/ultimate/stage_exe.md), it is not in the param file
    const char *world_fx[4];
} StageWorldDef;
static const StageWorldDef kWorlds[] = {
    { "fd", "end.stdat", { "dark", "median", "light", NULL }, { 0x2e204aad60ull, 0x2f94e65e83ull, 0x2dfc20e886ull },
      { 0x33f413cad7ull, 0x345f7f0129ull, 0x3297809442ull }, 300.0F, { "eff_swarm", NULL, "eff_particle", NULL } },
};

// What a change draws runs one frame ahead of its start: on the tick a + len the controller starts the change (its sounds key on there:
// ult_stage_world_sched, audio_ult_stage) and its sets' own clocks (vertex c11[28]) already read 1 / 60, on all three changes over three boots; the
// colour list and the clip's end follow the same clock. The drawn schedule therefore counts a change from a + len - 1, while the new world still
// appears at a + len + show with its clips at frame 0: claim ult.stage.fd-world-ticks.
#define WORLD_CHANGE_LEAD 1
typedef struct StageWorldSet { char name[64]; s32 t0; u32 len; s32 clip_len; } StageWorldSet;   // clip_len < 0: draw until the clip ends

// The colour correction of each world and change (color_correction_<w>, color_correction_<w>_to_<v>: keyed gains; the offsets, saturations and
// contrasts are neutral on Final Destination and not kept) and where each change starts (claim ult.stage.fd-colour-correction)
#define WCOL_KEYS 16
typedef struct WorldColKeys { u32 n; f32 frame[WCOL_KEYS]; f32 gain[WCOL_KEYS][3]; } WorldColKeys;
typedef struct StageWorldColour {
    u32 nw;
    WorldColKeys world[4], change[4];
    s32 change_t0[4];        // the tick (first cycle) each change starts
    s32 show_t0[4];          // and the tick its new world appears
    s32 end_t0[4];           // and the tick its clip ends (set once the sets are loaded)
    const StageWorldDef *def;
    char change_set[4][64];  // its set (its clip's length places the next world's colour)
} StageWorldColour;

static void col_keys(const UltParam *list, WorldColKeys *k)
{
    k->n = 0;
    for (u32 i = 0; list && i < list->n && k->n < WCOL_KEYS; i++) {
        const UltParam *e = ult_prc_at(list, i);
        k->frame[k->n] = ult_prc_num(ult_prc_getn(e, "frame"));
        k->gain[k->n][0] = ult_prc_num(ult_prc_getn(e, "gain_color_r"));
        k->gain[k->n][1] = ult_prc_num(ult_prc_getn(e, "gain_color_g"));
        k->gain[k->n][2] = ult_prc_num(ult_prc_getn(e, "gain_color_b"));
        k->n++;
    }
}

static void col_at(const WorldColKeys *k, f32 f, f32 out[3])
{
    out[0] = out[1] = out[2] = 1.0F;
    if (!k->n) return;
    u32 i = 0;
    while (i + 1 < k->n && k->frame[i + 1] <= f) i++;
    f32 u = 0.0F;
    if (i + 1 < k->n && f > k->frame[i] && k->frame[i + 1] > k->frame[i]) u = (f - k->frame[i]) / (k->frame[i + 1] - k->frame[i]);
    for (int c = 0; c < 3; c++) out[c] = k->gain[i][c] + (i + 1 < k->n ? (k->gain[i + 1][c] - k->gain[i][c]) * u : 0.0F);
}

// The sets of the stage's world cycle with their windows in match ticks (one cycle), and the period. 0 when the stage has none.
static u32 stage_worlds(const UltGame *g, const StageSets *ss, StageWorldSet *out, u32 cap, u32 *period, StageWorldColour *col)
{
    memset(col, 0, sizeof *col);
    const StageWorldDef *wd = NULL;
    for (u32 i = 0; i < sizeof kWorlds / sizeof kWorlds[0]; i++)
        if (!strcmp(kWorlds[i].stage, ss->id)) wd = &kWorlds[i];
    *period = 0;
    if (!wd) return 0;
    char path[224];
    snprintf(path, sizeof path, "%s", ss->dir);
    char *cut = strrchr(path, '/');
    if (!cut) return 0;
    snprintf(cut, sizeof path - (size_t)(cut - path), "/param/%s", wd->file);
    u32 n = 0;
    u8 *d = ult_fs_read(g->fs, path, &n);
    if (!d) return 0;
    UltPrc prc;
    char err[96];
    const bool ok = ult_prc_parse(d, n, &prc, err, sizeof err);
    free(d);
    if (!ok) return 0;
    u32 nw = 0;
    while (nw < 4 && wd->world[nw]) nw++;
    // $SM_ULT_WORLD_START: the first world's clip frame at tick 0 (research: the game's phase differs by ~20 frames between boots)
    f32 a = -(SM_ENV_ONCE("SM_ULT_WORLD_START") ? (f32)atof(SM_ENV_ONCE("SM_ULT_WORLD_START")) : wd->start);
    u32 ns = 0;
    char key[96];
    for (u32 w = 0; w < nw; w++) {
        const char *v = wd->world[(w + 1) % nw];
        snprintf(key, sizeof key, "%s_world_length", wd->world[w]);
        const f32 len = ult_prc_num(ult_prc_getn(&prc.root, key));
        const f32 stop = ult_prc_num(ult_prc_get(&prc.root, wd->stop_key[w])), show = ult_prc_num(ult_prc_get(&prc.root, wd->show_key[w]));
        if (len <= 0.0F || show <= 0.0F) {
            ns = 0;
            break;
        }
        snprintf(key, sizeof key, "landscape_%s_models", wd->world[w]);
        const UltParam *ms = ult_prc_getn(&prc.root, key);
        for (u32 i = 0; ms && i < ms->n && ns < cap; i++) {
            const char *s = ult_prc_getn(ult_prc_at(ms, i), "model_name") ? ult_prc_getn(ult_prc_at(ms, i), "model_name")->s : NULL;
            if (!s || !*s) continue;
            StageWorldSet *o = &out[ns++];
            snprintf(o->name, sizeof o->name, "%s", s);
            o->t0 = (s32)lroundf(a), o->len = (u32)lroundf(len + stop) + 1, o->clip_len = 0;   // (drawn through tick a + len + stop: the game's draws)
        }
        snprintf(key, sizeof key, "color_correction_%s", wd->world[w]);
        col_keys(ult_prc_getn(&prc.root, key), &col->world[w]);
        snprintf(key, sizeof key, "color_correction_%s_to_%s", wd->world[w], v);
        col_keys(ult_prc_getn(&prc.root, key), &col->change[w]);
        col->change_t0[w] = (s32)lroundf(a + len) - WORLD_CHANGE_LEAD;
        col->show_t0[w] = (s32)lroundf(a + len + show);
        col->def = wd;
        snprintf(key, sizeof key, "landscape_%s_to_%s_models", wd->world[w], v);
        ms = ult_prc_getn(&prc.root, key);
        for (u32 i = 0; ms && i < ms->n && ns < cap; i++) {
            const char *s = ult_prc_getn(ult_prc_at(ms, i), "model_name") ? ult_prc_getn(ult_prc_at(ms, i), "model_name")->s : NULL;
            if (!s || !*s) continue;
            if (!col->change_set[w][0]) snprintf(col->change_set[w], sizeof col->change_set[w], "%s", s);
            StageWorldSet *o = &out[ns++];
            snprintf(o->name, sizeof o->name, "%s", s);
            o->t0 = (s32)lroundf(a + len) - WORLD_CHANGE_LEAD, o->len = 0, o->clip_len = -1;   // (drawn for its clip's length: set at load)
        }
        a += len + show;
    }
    col->nw = ns ? nw : 0;
    ult_prc_free(&prc);
    if (ns) *period = (u32)lroundf(a + (SM_ENV_ONCE("SM_ULT_WORLD_START") ? (f32)atof(SM_ENV_ONCE("SM_ULT_WORLD_START")) : wd->start));
    if (SM_ENV_ONCE("SM_ULT_SETLOG"))
        for (u32 i = 0; i < ns; i++) fprintf(stderr, "WORLD %s t0 %d len %u period %u\n", out[i].name, out[i].t0, out[i].len, *period);
    return ns;
}

bool ult_stage_world_sched(const char *stage_id, UltWorldSched *out)
{
    memset(out, 0, sizeof *out);
    const UltGame *g = ult_loader();
    const StageWorldDef *wd = NULL;
    const StageSets *ss = NULL;
    char sbase[48];
    ult_stage_form(stage_id, sbase, sizeof sbase);   // (a form keeps its stage's world cycle: ult.stage.form-audio-fx)
    for (u32 i = 0; stage_id && i < sizeof kWorlds / sizeof kWorlds[0]; i++)
        if (!strcmp(kWorlds[i].stage, sbase)) wd = &kWorlds[i];
    for (u32 i = 0; wd && i < sizeof kStages / sizeof kStages[0]; i++)
        if (!strcmp(kStages[i].id, wd->stage)) ss = &kStages[i];
    if (!g || !g->fs || !wd || !ss) return false;
    char path[224];
    snprintf(path, sizeof path, "%s", ss->dir);
    char *cut = strrchr(path, '/');
    if (!cut) return false;
    snprintf(cut, sizeof path - (size_t)(cut - path), "/param/%s", wd->file);
    u32 n = 0;
    u8 *d = ult_fs_read(g->fs, path, &n);
    if (!d) return false;
    UltPrc prc;
    char err[96];
    const bool ok = ult_prc_parse(d, n, &prc, err, sizeof err);
    free(d);
    if (!ok) return false;
    u32 nw = 0;
    while (nw < 4 && wd->world[nw]) nw++;
    const f32 start = SM_ENV_ONCE("SM_ULT_WORLD_START") ? (f32)atof(SM_ENV_ONCE("SM_ULT_WORLD_START")) : wd->start;
    f32 a = -start;
    char key[96];
    bool good = nw > 0;
    for (u32 w = 0; w < nw && good; w++) {
        const char *v = wd->world[(w + 1) % nw];
        snprintf(key, sizeof key, "%s_world_length", wd->world[w]);
        const f32 len = ult_prc_num(ult_prc_getn(&prc.root, key));
        const f32 stop = ult_prc_num(ult_prc_get(&prc.root, wd->stop_key[w])), show = ult_prc_num(ult_prc_get(&prc.root, wd->show_key[w]));
        if (len <= 0.0F || show <= 0.0F) good = false;
        snprintf(out->world[w], sizeof out->world[w], "%s", wd->world[w]);
        out->arrive[w] = (s32)lroundf(a), out->change[w] = (s32)lroundf(a + len), out->stop[w] = (s32)lroundf(a + len + stop);
        out->world_fx[w] = wd->world_fx[w];
        snprintf(key, sizeof key, "landscape_%s_models", wd->world[w]);
        const UltParam *ms = ult_prc_getn(&prc.root, key);
        for (u32 i = 0; ms && i < ms->n && out->nsets[w] < 4; i++) {
            const UltParam *mn = ult_prc_getn(ult_prc_at(ms, i), "model_name");
            if (mn && mn->s && mn->s[0]) snprintf(out->set[w][out->nsets[w]++], sizeof out->set[w][0], "%s", mn->s);
        }
        snprintf(key, sizeof key, "landscape_%s_to_%s_models", wd->world[w], v);
        ms = ult_prc_getn(&prc.root, key);
        const UltParam *cn = ms && ms->n ? ult_prc_getn(ult_prc_at(ms, 0), "model_name") : NULL;
        if (cn && cn->s) snprintf(out->chset[w], sizeof out->chset[w], "%s", cn->s);
        // landscape_<w>_to_<v>_effects: { locator_name, timing } (Final Destination: the light -> dark change's four lightning strikes)
        snprintf(key, sizeof key, "landscape_%s_to_%s_effects", wd->world[w], v);
        const UltParam *fl = ult_prc_getn(&prc.root, key);
        for (u32 i = 0; fl && i < fl->n && out->nchfx[w] < ULT_WORLD_FX; i++) {
            const UltParam *e = ult_prc_at(fl, i), *ln = ult_prc_getn(e, "locator_name");
            if (!ln || !ln->s || !ln->s[0]) continue;
            snprintf(out->chfx[w][out->nchfx[w]].loc, sizeof out->chfx[w][0].loc, "%s", ln->s);
            out->chfx[w][out->nchfx[w]++].timing = (u32)ult_prc_num(ult_prc_getn(e, "timing"));
        }
        a += len + show;
    }
    ult_prc_free(&prc);
    if (!good) return false;
    out->nw = nw;
    out->period = (u32)lroundf(a + start);
    // when each world takes over: its change's clip end (the clip's final frame index + 1 frames after the change starts)
    *cut = 0;   // (path is <folder>/param/<file>: ss->dir less its "/model")
    snprintf(out->dir, sizeof out->dir, "%s", path);
    for (u32 w = 0; w < nw; w++) {
        const u32 pw = (w + nw - 1) % nw;
        s32 len = out->stop[pw] - out->change[pw];   // (no clip: the stop frame)
        char cp[256];
        snprintf(cp, sizeof cp, "%s/motion/%s/%s00.nuanmb", out->dir, out->chset[pw], out->chset[pw]);
        u32 cn = 0;
        u8 *cd = out->chset[pw][0] ? ult_fs_read(g->fs, cp, &cn) : NULL;
        if (cd && cn >= 0x1C) {
            f32 ff;
            memcpy(&ff, cd + 0x18, 4);
            if (ff > 0.0F) len = (s32)lroundf(ff);   // (the controller sees its clip's last frame on the change's frame `final`: the game's ambience switch, PB-FD-SND)
        }
        free(cd);
        out->took[w] = out->change[pw] + len - (w == 0 ? (s32)out->period : 0);
    }
    return true;
}

s32 ult_world_sched_fold(const UltWorldSched *s, s32 tick)
{
    if (!s->period) return tick;
    s32 t = (tick - s->arrive[0]) % (s32)s->period;
    if (t < 0) t += (s32)s->period;
    return t + s->arrive[0];
}

bool ult_stage_world_frame(const UltStageAnim *a, u32 k, f32 tick, f32 *frame)
{
    if (k >= 16 || !a->wperiod || !a->wset[k]) return true;   // (the caller keeps its own frame)
    const f32 p = (f32)a->wperiod;
    f32 t = fmodf(tick - (f32)a->wt0[k], p);
    if (t < 0.0F) t += p;
    if (t >= (f32)a->wlen[k]) return false;
    *frame = t;
    return true;
}

bool ult_stage_world_gain(const UltStageAnim *a, f32 tick, f32 out[3])
{
    out[0] = out[1] = out[2] = 1.0F;
    if (!a->wgain || !a->wperiod) return false;
    const s32 t = (s32)floorf(tick);
    if (t < a->wgain_c0) {   // the first visit of the first world
        if (a->wgain_head) memcpy(out, a->wgain_head + (size_t)(t > 0 ? t : 0) * 3, sizeof(f32) * 3);
        return true;
    }
    memcpy(out, a->wgain + (size_t)((t - a->wgain_c0) % (s32)a->wperiod) * 3, sizeof(f32) * 3);
    return true;
}

bool ult_stage_world_light(const UltStageAnim *a, f32 tick, f32 stg[3], f32 chr[3])
{
    if (!a->wlight || !a->wperiod) return false;
    // (the table runs one period from the first change; its last entry is the first world's, for the ticks before)
    const s32 t = (s32)floorf(tick) - a->wlight_c0;
    const s32 i = t < 0 ? (s32)a->wperiod : t % (s32)a->wperiod;
    memcpy(stg, a->wlight + (size_t)i * 6, sizeof(f32) * 3);
    memcpy(chr, a->wlight + (size_t)i * 6 + 3, sizeof(f32) * 3);
    return true;
}

s32 ult_stage_world_preset(const UltStageAnim *a, f32 tick, f32 *frame)
{
    const UltWorldPresets *p = a->wpre;
    *frame = 0.0F;
    if (!p || !p->nw || !p->period) return -1;
    if (tick < (f32)p->change_t0[0]) {   // the first visit of the first world: its sets from the stage's start
        *frame = tick > 0.0F ? tick : 0.0F;
        return 0;
    }
    f32 t = fmodf(tick - (f32)p->change_t0[0], (f32)p->period);
    if (t < 0.0F) t += (f32)p->period;
    t += (f32)p->change_t0[0];
    u32 k = 0;
    for (u32 j = 0; j < p->nw; j++)
        if (t >= (f32)p->change_t0[j]) k = j;
    if (t < (f32)p->end_t0[k]) {
        *frame = t - (f32)p->change_t0[k];
        return (s32)(p->nw + k);
    }
    *frame = t - (f32)p->end_t0[k];
    return (s32)((k + 1) % p->nw);
}

static void sh_keys_at(const UltShKeys *k, f32 f, f32 out[3][4])
{
    u32 i = 0;
    while (i + 1 < k->n && k->t[i + 1] <= f) i++;
    f32 u = 0.0F;
    if (i + 1 < k->n && f > k->t[i] && k->t[i + 1] > k->t[i]) u = (f - k->t[i]) / (k->t[i + 1] - k->t[i]);
    for (int j = 0; j < 12; j++) out[j / 4][j % 4] = k->c[i][j] + (i + 1 < k->n ? (k->c[i + 1][j] - k->c[i][j]) * u : 0.0F);
}

bool ult_stage_world_sh(const UltStageAnim *a, f32 tick, f32 out[3][4], f32 ref[3][4])
{
    f32 f;
    const s32 i = ult_stage_world_preset(a, tick, &f);
    if (i < 0 || !a->wpre->stage[i].n || !a->wpre->stage[0].n) return false;
    sh_keys_at(&a->wpre->stage[i], f, out);
    if (ref) sh_keys_at(&a->wpre->stage[0], 0.0F, ref);
    return true;
}

// The worlds' probe and reflection sets (render/stage_<w>.shpcanim, chara_<w>.shpcanim, reflection_cubemap_<w>.nutexb and the changes' <w>_<v>)
static UltWorldPresets *world_presets_load(const UltGame *g, const StageSets *ss, const StageWorldColour *wc, u32 period)
{
    const StageWorldDef *wd = wc->def;
    if (!wd || !wc->nw || !period || SM_ENV_ONCE("SM_ULT_NOWPRESETS")) return NULL;
    UltWorldPresets *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    p->nw = wc->nw, p->period = period;
    memcpy(p->change_t0, wc->change_t0, sizeof p->change_t0), memcpy(p->end_t0, wc->end_t0, sizeof p->end_t0);
    char base[160], path[256], nm[48];
    snprintf(base, sizeof base, "%s", ss->dir);
    char *cut = strrchr(base, '/');
    if (cut) *cut = 0;
    for (u32 i = 0; i < 2 * wc->nw; i++) {
        const u32 w = i % wc->nw;
        if (i < wc->nw) snprintf(nm, sizeof nm, "%s", wd->world[w]);
        else snprintf(nm, sizeof nm, "%s_%s", wd->world[w], wd->world[(w + 1) % wc->nw]);
        u32 n = 0;
        u8 *d;
        snprintf(path, sizeof path, "%s/render/stage_%s.shpcanim", base, nm);
        if ((d = ult_fs_read(g->fs, path, &n))) {
            p->stage[i].n = ult_shan_keys(d, n, p->stage[i].t, p->stage[i].c, ULT_SH_KEYS);
            free(d);
        }
        snprintf(path, sizeof path, "%s/render/chara_%s.shpcanim", base, nm);
        if ((d = ult_fs_read(g->fs, path, &n))) {
            f32 sh[3][4];
            if (ult_shpc_sample(d, n, ss->probe_x, ss->probe_y, sh)) p->chara[i] = d, p->chara_n[i] = n;
            else free(d);
        }
        snprintf(path, sizeof path, "%s/render/reflection_cubemap_%s.nutexb", base, nm);
        if ((d = ult_fs_read(g->fs, path, &n))) {
            char err[96];
            u8 *at = malloc(384 * 128 * 4);
            if (at && ult_nutexb_cube_atlas(d, n, at, &p->cube_range[i], err, sizeof err)) p->cube[i] = at;
            else free(at);
            free(d);
        }
        if (SM_ENV_ONCE("SM_ULT_SETLOG"))
            fprintf(stderr, "WPRESET %u %s stage keys %u (%.3f %.3f %.3f) chara %u cube %d\n", i, nm, p->stage[i].n, p->stage[i].c[0][3], p->stage[i].c[0][7],
                    p->stage[i].c[0][11], p->chara_n[i], p->cube[i] != NULL);
    }
    return p;
}

// The worlds' light sets (claims ult.stage.fd-world-light, ult.stage.fd-light-fade; the game's scene constants c11[52..54] of the fighters' and
// the stage's draws over the light -> dark change, every tick): world w's set (render/light/light_<w>.nuanmb, LightStg0 and LightChr) until its
// change starts, then the change's own set (light_<w>_<v>.nuanmb: one frame, or one per frame of the change for light -> dark, whose LightChr
// flashes with the lightning; 1001 frames, the change clip's length) until the change's clip ends, then the next world's. A set comes in over
// WLIGHT_FADE frames (claim ult.stage.exe-light-fade) while the set before it keeps running (a change's set starts again from its frame 0), and
// the fade interpolates the strength (CustomFloat0) and the colour (CustomVector0) separately: their product, the shader's constant, is not a
// straight line. The light reads WLIGHT_LAG ticks behind the sets' clips.
// Out: one period from the first change's start, 6 floats per tick (LightStg0 rgb, LightChr rgb), and one more entry, the first world's (the
// ticks before the first change).
#define WLIGHT_FADE 60
#define WLIGHT_LAG 2
typedef struct WLVal {
    f32 s[2], c[2][3];   // [0] LightStg0, [1] LightChr: strength and colour
} WLVal;

static void wl_of(const UltLightSet *ls, WLVal *v)
{
    v->s[0] = ls->stg_str, v->s[1] = ls->chr_str;
    for (int c = 0; c < 3; c++) {
        v->c[0][c] = fabsf(ls->stg_str) > 1e-6F ? ls->stg_col[c] / ls->stg_str : 0.0F;
        v->c[1][c] = fabsf(ls->chr_str) > 1e-6F ? ls->chr_col[c] / ls->chr_str : 0.0F;
    }
}

static f32 *world_light_table(const UltGame *g, const StageSets *ss, const StageWorldColour *wc, u32 period)
{
    const StageWorldDef *wd = wc->def;
    if (!wd || !wc->nw || !period) return NULL;
    static int lag = -99, fade = -1;   // ($SM_ULT_WLIGHTLAG / $SM_ULT_WLIGHTFADE: research)
    if (lag == -99) lag = SM_ENV_ONCE("SM_ULT_WLIGHTLAG") ? atoi(SM_ENV_ONCE("SM_ULT_WLIGHTLAG")) : WLIGHT_LAG;
    if (fade < 0) fade = SM_ENV_ONCE("SM_ULT_NOLIGHTFADE") ? 0 : SM_ENV_ONCE("SM_ULT_WLIGHTFADE") ? atoi(SM_ENV_ONCE("SM_ULT_WLIGHTFADE")) : WLIGHT_FADE;
    const bool split = !SM_ENV_ONCE("SM_ULT_WLIGHTPRODUCT");   // ($SM_ULT_WLIGHTPRODUCT: fade the products, the earlier reading)
    WLVal world[4];
    char path[224], base[160];
    snprintf(base, sizeof base, "%s", ss->dir);
    char *cut = strrchr(base, '/');
    if (cut) *cut = 0;
    for (u32 w = 0; w < wc->nw; w++) {
        snprintf(path, sizeof path, "%s/render/light/light_%s.nuanmb", base, wd->world[w]);
        u32 n = 0;
        u8 *d = ult_fs_read(g->fs, path, &n);
        UltLightSet ls;
        const bool ok = d && ult_lightset_parse(d, n, &ls) && ls.stg && ls.chr;
        free(d);
        if (!ok) return NULL;
        wl_of(&ls, &world[w]);
    }
    // the change light sets (light_<w>_<v>.nuanmb): one value per frame when the file has frames, else the worlds' values blended over the change
    WLVal *cv[4] = { 0 };
    u32 cfr[4] = { 0 };
    for (u32 w = 0; w < wc->nw; w++) {
        snprintf(path, sizeof path, "%s/render/light/light_%s_%s.nuanmb", base, wd->world[w], wd->world[(w + 1) % wc->nw]);
        u32 n = 0;
        u8 *d = ult_fs_read(g->fs, path, &n);
        UltLightSet ls;
        if (d && ult_lightset_parse_at(d, n, 0, &ls) && ls.stg && ls.chr && ls.frames && (cv[w] = malloc(sizeof(WLVal) * ls.frames))) {
            cfr[w] = ls.frames;
            for (u32 f = 0; f < cfr[w]; f++) {
                ult_lightset_parse_at(d, n, f, &ls);
                wl_of(&ls, &cv[w][f]);
                if (SM_ENV_ONCE("SM_ULT_SETLOG") && (SM_ENV_ONCE("SM_ULT_SETLOG")[0] == '2' || f % (cfr[w] / 8 + 1) == 0))   // (=2: every frame)
                    fprintf(stderr, "WLIGHT %s frame %u/%u stg %.2f %.2f %.2f chr %.2f %.2f %.2f (strength %.2f %.2f)\n", path, f, cfr[w], ls.stg_col[0], ls.stg_col[1], ls.stg_col[2],
                            ls.chr_col[0], ls.chr_col[1], ls.chr_col[2], ls.stg_str, ls.chr_str);
            }
        }
        free(d);
    }
    f32 *tab = malloc(sizeof(f32) * 6 * (period + 1));
    const s32 c0 = wc->change_t0[0];
    for (u32 i = 0; tab && i <= period; i++) {
        const s32 t = c0 + (s32)i;
        f32 *o = tab + (size_t)i * 6;
        s32 w = -1;   // the last change whose light has started by t (none: the world before the first change)
        for (u32 k = 0; k < wc->nw; k++)
            if (t >= wc->change_t0[k] + lag) w = (s32)k;
        WLVal cur = world[0], old = world[0];
        s32 f = fade;   // frames since `cur` came in
        if (i < period && w >= 0) {
            const s32 start = wc->change_t0[w] + lag, len = wc->end_t0[w] - wc->change_t0[w] + 1;   // (the clip's frames)
            const s32 cf = t - start;
            WLVal ch;   // the change's set at its frame (running on, from frame 0 again, after its clip)
            if (cfr[w]) ch = cv[w][(u32)cf % cfr[w]];
            else {   // no change set: a straight blend of the two worlds over the change
                const f32 u = cf >= len ? 1.0F : (f32)cf / (f32)len;
                const WLVal *a = &world[w], *b = &world[(w + 1) % wc->nw];
                for (int l = 0; l < 2; l++) {
                    ch.s[l] = a->s[l] + (b->s[l] - a->s[l]) * u;
                    for (int c = 0; c < 3; c++) ch.c[l][c] = a->c[l][c] + (b->c[l][c] - a->c[l][c]) * u;
                }
            }
            if (cf >= len) cur = world[(w + 1) % wc->nw], old = ch, f = cf - len;
            else cur = ch, old = world[w], f = cf;
        }
        const f32 u = f < fade ? (f32)f / (f32)fade : 1.0F;   // (the set is whole 60 frames after its first: every tick of the game drawn, cap slow)
        for (int l = 0; l < 2; l++) {
            const f32 st = old.s[l] + (cur.s[l] - old.s[l]) * u;
            for (int c = 0; c < 3; c++)
                o[l * 3 + c] = split ? st * (old.c[l][c] + (cur.c[l][c] - old.c[l][c]) * u)
                                     : old.s[l] * old.c[l][c] + (cur.s[l] * cur.c[l][c] - old.s[l] * old.c[l][c]) * u;
        }
    }
    for (u32 w = 0; w < 4; w++) free(cv[w]);
    return tab;
}

// The stage colour correction per tick (claim ult.stage.fd-colour-correction; the game's scene constants c11[20..22] over whole matches of two
// boots agree with this rule within 0.0005). Every list runs from its own start: the first world's from the match's first tick, a change's from
// the change's start, a world's from the tick its change's clip reaches its final frame. A list repeats after its last key (the median world's
// 1300 frames inside its 2130-frame stay). Over the first 60 ticks of a list the one before it, still running, fades into it linearly.
// Two tables: `head` for the first visit of the first world (ticks 0 .. the first change), `tab` for one period from the first change on.
#define WCOL_BLEND 60
static void col_loop(const WorldColKeys *k, s32 f, f32 out[3])
{
    const f32 end = k->n ? k->frame[k->n - 1] : 0.0F;
    f32 ff = (f32)(f > 0 ? f : 0);
    if (end >= 1.0F) ff = (f32)((f > 0 ? f : 0) % (s32)end);
    col_at(k, ff, out);
}

static bool world_gain_tables(const StageWorldColour *wc, const UltStageModel *sm, const char names[16][64], u32 period, f32 **head, f32 **tab)
{
    *head = *tab = NULL;
    if (!wc->nw || !period || wc->change_t0[0] <= 0) return false;
    // the lists in order, the first world's twice (its first visit, then the one after the last change, a period later)
    struct { s32 start; const WorldColKeys *k; } seg[10];
    u32 nseg = 0;
    seg[nseg].start = 0, seg[nseg++].k = &wc->world[0];
    for (u32 w = 0; w < wc->nw; w++) {
        u32 clip = 0;
        for (u32 s = 0; s < sm->nsets; s++)
            if (!strcmp(names[s], wc->change_set[w])) clip = sm->anim.pframes[s];
        seg[nseg].start = wc->change_t0[w], seg[nseg++].k = &wc->change[w];
        seg[nseg].start = wc->change_t0[w] + (s32)(clip ? clip - 1 : 1000), seg[nseg++].k = &wc->world[(w + 1) % wc->nw];
    }
    seg[nseg].start = wc->change_t0[0] + (s32)period, seg[nseg++].k = &wc->change[0];
    const u32 nh = (u32)wc->change_t0[0];
    f32 *all = malloc(sizeof(f32) * 3 * ((size_t)nh + period)), *per = malloc(sizeof(f32) * 3 * period);
    if (!all || !per) {
        free(all), free(per);
        return false;
    }
    for (u32 i = 0; i < nh + period; i++) {
        const s32 t = (s32)i;
        u32 j = 0;
        while (j + 1 < nseg && seg[j + 1].start <= t) j++;
        f32 c[3];
        col_loop(seg[j].k, t - seg[j].start, c);
        if (j > 0 && t - seg[j].start < WCOL_BLEND) {
            f32 p[3];
            col_loop(seg[j - 1].k, t - seg[j - 1].start, p);
            const f32 u = (f32)(t - seg[j].start) / (f32)WCOL_BLEND;
            for (int k = 0; k < 3; k++) c[k] = p[k] + (c[k] - p[k]) * u;
        }
        memcpy(all + (size_t)i * 3, c, sizeof c);
    }
    memcpy(per, all + (size_t)nh * 3, sizeof(f32) * 3 * period);
    *head = all, *tab = per;   // (head keeps its first nh entries)
    return true;
}

// A clip of a model's skeleton as a bone palette per frame (claim ult.stage.set-anim): the stage sets' clips, and any model's in the asset
// browser (ult_model.h ult_model_clip_palettes).
// The longest clip turned into palettes (a stage's scenery loops: Town and City's 6001-frame phase cycle stays at rest); a set a moving collision follows
// takes any length up to 12000 (Town and City's lifts, 6001 frames: stage_set_anim)
static _Thread_local u32 tl_clip_max = 6000;

struct Mat43 *ult_model_clip_palettes(const UltModel *um, const u8 *skel, u32 nskel, const u8 *ad, u32 an, const char *name, u32 *frames_out)
{
    *frames_out = 0;
    if (!um->nbones || !um->skin.nslots || !skel) return NULL;
    UltSkeleton sk;
    char err[96];
    if (!ult_skeleton_load(skel, nskel, &sk, err, sizeof err)) return NULL;
    UltAnim an_;
    const Clip *clip = NULL;
    if (ult_anim_parse(ad, an, &sk, &an_, err, sizeof err)) clip = ult_clip_build(&an_, name, true, NULL);
    u32 frames = clip ? (u32)(an_.final_frame + 1.5F) : 0;
    if (SM_ENV_ONCE("SM_ULT_SETLOG")) fprintf(stderr, "SETANIM %s clip=%d frames=%u skbones=%u modelbones=%u slots=%u\n", name, clip != NULL, frames, sk.nbones, um->nbones, um->skin.nslots);
    struct Mat43 *pal = NULL;
    if (clip && frames > 1 && frames <= tl_clip_max && sk.nbones == um->nbones) {
        u32 nsl = um->skin.nslots;
        pal = malloc(sizeof *pal * nsl * frames);
        BonePose *bp = calloc(sk.nbones, sizeof *bp);
        RmMtx34 *cw = malloc(sizeof *cw * sk.nbones);
        for (u32 f = 0; f < frames; f++) {
            anim_pose_rest(&sk.core, bp);
            anim_pose_apply(clip, (f32)f > clip->length ? clip->length : (f32)f, bp, (u16)sk.nbones);
            for (u32 j = 0; j < sk.nbones; j++) {
                f32 q[4] = { 0, 0, 0, 1 };
                if (bp[j].flags & SM_BONE_QUAT) memcpy(q, bp[j].r, sizeof q);
                else anim_euler_to_quat(bp[j].r, q);
                RmMtx34 l;
                mtx_local(q, bp[j].s, bp[j].t, &l);
                s32 p = sk.bone[j].parent;
                if (p >= 0) mtx_mul(&cw[p], &l, &cw[j]);
                else cw[j] = l;
            }
            ult_model_palette(um, cw, pal + (size_t)f * nsl);
        }
        free(bp);
        free(cw);
        *frames_out = frames;
    }
    if (clip) ult_clip_free(clip);
    if (clip) ult_anim_free(&an_);
    ult_skeleton_free(&sk);
    return pal;
}

RmMtx34 *ult_model_clip_joints(const u8 *skel, u32 nskel, const u8 *ad, u32 an, const char *const *names, u32 nn, u32 *frames_out)
{
    *frames_out = 0;
    if (!skel || !nn) return NULL;
    UltSkeleton sk;
    char err[96];
    if (!ult_skeleton_load(skel, nskel, &sk, err, sizeof err)) return NULL;
    UltAnim an_;
    const Clip *clip = NULL;
    if (ad && ult_anim_parse(ad, an, &sk, &an_, err, sizeof err)) clip = ult_clip_build(&an_, "effmodel", false, NULL);
    u32 frames = clip ? (u32)(an_.final_frame + 1.5F) : 1;
    if (frames < 1 || frames > 6000) frames = 1;
    if (SM_ENV_ONCE("SM_ULTFX_DBG")) fprintf(stderr, "clip_joints: %u bones, anim %u bytes, clip %d, frames %u (%s)\n", sk.nbones, an, clip != NULL, frames, clip ? "" : err);
    RmMtx34 *out = malloc(sizeof *out * nn * frames);
    BonePose *bp = calloc(sk.nbones ? sk.nbones : 1, sizeof *bp);
    RmMtx34 *cw = malloc(sizeof *cw * (sk.nbones ? sk.nbones : 1));
    s32 *ji = malloc(sizeof *ji * nn);
    for (u32 k = 0; k < nn; k++) ji[k] = names[k] ? ult_skeleton_find(&sk, names[k]) : -1;
    for (u32 f = 0; f < frames; f++) {
        anim_pose_rest(&sk.core, bp);
        if (clip) anim_pose_apply(clip, (f32)f > clip->length ? clip->length : (f32)f, bp, (u16)sk.nbones);
        for (u32 j = 0; j < sk.nbones; j++) {
            f32 q[4] = { 0, 0, 0, 1 };
            if (bp[j].flags & SM_BONE_QUAT) memcpy(q, bp[j].r, sizeof q);
            else anim_euler_to_quat(bp[j].r, q);
            RmMtx34 l;
            mtx_local(q, bp[j].s, bp[j].t, &l);
            s32 p = sk.bone[j].parent;
            if (p >= 0) mtx_mul(&cw[p], &l, &cw[j]);
            else cw[j] = l;
        }
        for (u32 k = 0; k < nn; k++) {
            RmMtx34 *o = &out[(size_t)f * nn + k];
            if (ji[k] >= 0) *o = cw[ji[k]];
            else memset(o, 0, sizeof *o), o->m[0][0] = o->m[1][1] = o->m[2][2] = 1.0F;
        }
    }
    free(ji), free(bp), free(cw);
    if (clip) ult_clip_free(clip), ult_anim_free(&an_);
    ult_skeleton_free(&sk);
    *frames_out = frames;
    return out;
}

// The set's transform animation (its bones over the frames) as a bone palette per frame, so the renderer only picks one:
// the loop sets' clouds, cards and thunder move (claim ult.stage.set-anim). Sets whose clip moves nothing keep the rest pose.
static void stage_set_anim(const UltGame *g, UltStageModel *sm, const char *modeldir, const char *set, u32 si, const u8 *ad, u32 an)
{
    UltModel *um = &sm->set[si];
    if (!um->nbones || !um->skin.nslots) return;
    char path[256];
    snprintf(path, sizeof path, "%s/%s/model.nusktb", modeldir, set);
    u32 ns = 0;
    u8 *sd = ult_fs_read(g->fs, path, &ns);
    if (!sd) return;
    u32 frames = 0;
    tl_clip_max = sm->anim.dyn[si] ? 12000u : 6000u;
    struct Mat43 *pal = ult_model_clip_palettes(um, sd, ns, ad, an, set, &frames);
    tl_clip_max = 6000u;
    free(sd);
    if (pal) {
        u32 nsl = um->skin.nslots;
        sm->anim.pal[si] = pal, sm->anim.pframes[si] = frames, sm->anim.pslots[si] = nsl;
        // the visibility group: a node shows / hides the set's mesh objects whose visibility key it names (as a fighter's, claim ult.model.visibility)
        UltVisAnim va;
        char verr[96];
        if (ult_vis_parse(ad, an, &va, verr, sizeof verr)) {
            u32 np = 0;
            for (u32 i = 0; i < um->nmesh; i++)
                if (um->mesh[i].part >= 0 && (u32)um->mesh[i].part + 1 > np) np = (u32)um->mesh[i].part + 1;
            u8 *vis = NULL;
            u32 bound = 0;
            for (u32 t = 0; t < va.n && np; t++)
                for (u32 i = 0; i < um->nmesh; i++) {
                    if (um->mesh[i].part < 0 || strcmp(um->mesh[i].vis, va.t[t].node)) continue;
                    if (!vis) {
                        vis = malloc((size_t)frames * np);
                        if (!vis) break;
                        memset(vis, 1, (size_t)frames * np);
                    }
                    for (u32 f = 0; f < frames; f++) vis[(size_t)f * np + (u32)um->mesh[i].part] = ult_vis_at(&va.t[t], (f32)f) && um->mesh[i].draw;
                    bound++;
                    if (SM_ENV_ONCE("SM_ULT_SETLOG")) {   // the frame runs it is hidden in
                        fprintf(stderr, "SETVIS  %s part %d draw %d hidden:", um->mesh[i].vis, um->mesh[i].part, um->mesh[i].draw);
                        for (u32 f = 0; f < frames; f++)
                            if (!ult_vis_at(&va.t[t], (f32)f) && (f == 0 || ult_vis_at(&va.t[t], (f32)f - 1))) {
                                u32 e = f;
                                while (e + 1 < frames && !ult_vis_at(&va.t[t], (f32)e + 1)) e++;
                                fprintf(stderr, " %u-%u", f, e);
                            }
                        fprintf(stderr, "\n");
                    }
                }
            if (SM_ENV_ONCE("SM_ULT_SETLOG")) fprintf(stderr, "SETVIS %s tracks=%u meshes=%u\n", set, va.n, bound);
            sm->anim.vis[si] = vis, sm->anim.vparts[si] = np;
            ult_vis_free(&va);
        }
    }
}

// The stage's material animation for one set (motion/<set>/<set>_00.nuanmb or <set>00.nuanmb): the animated emission colours
// (CustomVector3; Final Destination's ring lines pulse teal -> red over 300 frames), bound to the draws of the meshes whose
// material they name (claim ult.fmt.nuanmb-material). Other animated vectors are not applied.
static void stage_matanim_load(const UltGame *g, UltStageModel *sm, const char *modeldir, const char *set, u32 si)
{
    char dir[192], path[256];
    snprintf(dir, sizeof dir, "%s", modeldir);
    char *cut = strstr(dir, "/model");
    if (!cut) return;
    memmove(cut + 7, cut + 6, strlen(cut + 6) + 1);
    memcpy(cut, "/motion", 7);
    u32 n = 0;
    u8 *d = NULL;
    // (WarioWare's room clips are <set>__0 .. __5: the first is the room as a match starts in it)
    const char *fmt[3] = { "%s/%s/%s_00.nuanmb", "%s/%s/%s00.nuanmb", "%s/%s/%s__0.nuanmb" };
    for (int i = 0; i < 3 && !d; i++) {
        snprintf(path, sizeof path, fmt[i], dir, set, set);
        d = ult_fs_read(g->fs, path, &n);
    }
    if (!d && sm->anim.dyn[si]) {   // a set a moving collision follows whose clip is named "motion" (Kongo Jungle's plates: the sim's ult_stage_dyn.c load_set reads it)
        snprintf(path, sizeof path, "%s/%s/motion.nuanmb", dir, set);
        d = ult_fs_read(g->fs, path, &n);
    }
    if (!d) return;
    UltMatAnim ma;
    char err[96];
    bool ok = ult_matanim_parse(d, n, &ma, err, sizeof err);
    stage_set_anim(g, sm, modeldir, set, si, d, n);
    free(d);
    if (!ok) return;
    if (tl_season) {
        ult_matanim_free(&ma);
        return;
    }
    UltStageAnim *a = &sm->anim;
    const UltModel *um = &sm->set[si];
    const u32 track0 = a->ntrack, draw0 = a->ndraw;   // (this set's own tracks and draws: another set's material may have the same name)
    // CustomVector8 tracks (claim ult.stage.fd-cv8-anim): the vertex shaders' multiplier, rgb and alpha; the worlds' clips animate the domes'
    // brightness and fade cards in and out with them. $SM_ULT_NOCV8ANIM leaves them out (research).
    const bool cv8 = !SM_ENV_ONCE("SM_ULT_NOCV8ANIM");
    for (u32 t = 0; t < ma.n; t++) {
        const u32 vec = ma.t[t].vec;
        if (SM_ENV_ONCE("SM_ULT_ANIMLOG") && vec != 3) {   // debugging: the other animated vectors
            fprintf(stderr, "ANIMV %s set %s CV%u frames %u", ma.t[t].node, set, vec, ma.t[t].frames);
            for (u32 fr = 0; fr < ma.t[t].frames; fr += ma.t[t].frames / 6 + 1) { f32 c[4]; ult_matanim_at(&ma.t[t], (f32)fr, c); fprintf(stderr, " f%u(%.2f %.2f %.2f %.2f)", fr, c[0], c[1], c[2], c[3]); }
            fprintf(stderr, "\n");
        }
        if (vec == 18 && !a->held[si]) {   // a sprite sheet's cell (sprite 2 entries; a held set keeps its rest cell)
            s32 slot = -1;
            UltModel *wm = &sm->set[si];
            for (u32 mi = 0; mi < wm->nmesh; mi++) {
                UltModelMesh *mm = &wm->mesh[mi];
                if (mm->part < 0 || strcmp(mm->mat, ma.t[t].node)) continue;
                for (u32 j = 0; j < mm->nscroll; j++) {
                    if (mm->scroll[j].sprite != 2) continue;
                    if (slot < 0) {
                        a->track = realloc(a->track, sizeof *a->track * (a->ntrack + 1));
                        a->track[a->ntrack] = ma.t[t];
                        ma.t[t].v = NULL;
                        slot = (s32)a->ntrack++;
                    }
                    mm->scroll[j].track = (u32)slot + 1;
                }
            }
            continue;
        }
        if (vec != 3 && !(vec == 8 && cv8)) continue;
        if (SM_ENV_ONCE("SM_ULT_ANIMLOG") && vec == 3) {   // debugging: the animated emission tracks and the meshes they bind to
            u32 nb = 0;
            for (u32 mi = 0; mi < um->nmesh; mi++) nb += um->mesh[mi].part >= 0 && um->mesh[mi].emi_stage >= 0 && !strcmp(um->mesh[mi].mat, ma.t[t].node);
            fprintf(stderr, "ANIM %s set %s bound %u", ma.t[t].node, set, nb);
            int r0 = 0, r1 = 301, rs = 60;
            for (int fr = r0; fr < r1; fr += rs > 0 ? rs : 1) { f32 c[4]; ult_matanim_at(&ma.t[t], (f32)fr, c); fprintf(stderr, " f%d(%.2f %.2f %.2f %.2f)", fr, c[0], c[1], c[2], c[3]); }
            fprintf(stderr, "\n");
        }
        s32 slot = -1;
        for (u32 i = track0; i < a->ntrack; i++)
            if (a->track[i].vec == vec && !strcmp(a->track[i].node, ma.t[t].node)) slot = (s32)i;
        for (u32 mi = 0; mi < um->nmesh; mi++) {
            const UltModelMesh *mm = &um->mesh[mi];
            const s32 st = vec == 3 ? mm->emi_stage : mm->cv8_stage;
            if (mm->part < 0 || st < 0 || strcmp(mm->mat, ma.t[t].node)) continue;
            if (slot < 0) {   // take the track over
                a->track = realloc(a->track, sizeof *a->track * (a->ntrack + 1));
                a->track[a->ntrack] = ma.t[t];
                ma.t[t].v = NULL;
                slot = (s32)a->ntrack++;
            }
            UltStageMatDraw *md = NULL;   // one entry per part, both vectors on its one template
            for (u32 i = draw0; i < a->ndraw && !md; i++)
                if (a->draw[i].set == si && a->draw[i].part == mm->part) md = &a->draw[i];
            if (!md) {
                a->draw = realloc(a->draw, sizeof *a->draw * (a->ndraw + 1));
                md = &a->draw[a->ndraw++];
                memset(md, 0, sizeof *md);
                md->set = si, md->part = mm->part, md->emi = -1, md->track = ULT_NO_TRACK, md->cv8 = -1, md->track8 = ULT_NO_TRACK;
                md->tmpl = um->rm.d[um->rm.p[mm->part].first_draw];
            }
            if (vec == 3) md->emi = mm->emi_stage, md->track = (u32)slot;
            else md->cv8 = mm->cv8_stage, md->track8 = (u32)slot, memcpy(md->base8, mm->cv8_base, sizeof md->base8);
        }
        if (slot >= 0 && ma.final_frame > a->final_frame) a->final_frame = ma.final_frame;
    }
    ult_matanim_free(&ma);
}

// The parts of set `si` whose maps scroll with the clock (claim ult.shader.uv-scroll): the renderer rewrites their texture matrices.
// Every Final Destination backdrop material with the booleans scrolls (the game's vertex constants over a whole match: claim ult.stage.fd-uv-scroll);
// $SM_ULT_NOFDSCROLL=1 the static maps of before (research).
static bool tl_fd_scroll(const StageSets *ss) { return !strcmp(ss->id, "fd") && !SM_ENV_ONCE("SM_ULT_NOFDSCROLL"); }

static void stage_uvscroll_load(UltStageModel *sm, u32 si)
{
    UltStageAnim *a = &sm->anim;
    const UltModel *um = &sm->set[si];
    for (u32 mi = 0; mi < um->nmesh; mi++) {
        const UltModelMesh *mm = &um->mesh[mi];
        if (mm->part < 0 || !mm->nscroll) continue;
        UltUvScroll keep[4];   // (a fixed sheet's entry no clip animates stays out)
        u32 nk = 0;
        for (u32 j = 0; j < mm->nscroll; j++)
            if (mm->scroll[j].sprite != 2 || mm->scroll[j].track) keep[nk++] = mm->scroll[j];
        if (!nk) continue;
        a->uv = realloc(a->uv, sizeof *a->uv * (a->nuv + 1));
        UltStageUvDraw *u = &a->uv[a->nuv++];
        u->set = si, u->part = mm->part, u->nscroll = nk;
        memset(u->scroll, 0, sizeof u->scroll);
        memcpy(u->scroll, keep, sizeof keep[0] * nk);
        u->tmpl = um->rm.d[um->rm.p[mm->part].first_draw];
        if (u->tmpl.flags & RM_WATER) a->uv_water = true;
    }
}

void ult_stage_anim_free(UltStageAnim *a)
{
    free(a->uv);
    free(a->wgain);
    free(a->wgain_head);
    free(a->wlight);
    if (a->wpre)
        for (u32 i = 0; i < 8; i++) free(a->wpre->chara[i]), free(a->wpre->cube[i]);
    free(a->wpre);
    for (u32 i = 0; i < 16; i++) free(a->pal[i]), free(a->vis[i]);
    for (u32 i = 0; i < a->ntrack; i++) free(a->track[i].v);
    free(a->track);
    free(a->draw);
    memset(a, 0, sizeof *a);
}

bool ult_stage_set_import(UltFs *fs, const char *dir, UltModel *m, char *err, size_t errlen)
{
    tl_stage_import = true;   // (the stage materials; none of a stage's own fitted constants: those are kStages')
    const bool ok = ult_model_import(fs, dir, NULL, m, err, errlen);
    tl_stage_import = false;
    return ok;
}

bool ult_stage_model_load(UltStageModel *sm, const char *name, char *err, size_t errlen)
{
    f64 t0 = now_ms();
    memset(sm, 0, sizeof *sm);
    snprintf(sm->name, sizeof sm->name, "%s", name);
    const StageSets *ss = NULL;
    char bid[48], fprobes[96];
    const UltForm form = ult_stage_form(name, bid, sizeof bid);   // "<id>:battle" / "<id>:end": the form's scenery (kForms)
    StageSets fss;
    for (u32 i = 0; i < sizeof kStages / sizeof kStages[0]; i++)
        if (!strcmp(kStages[i].id, bid) || (!strcmp(bid, "end") && !strcmp(kStages[i].id, "fd")) ||
            (!strcmp(bid, "battle_field") && !strcmp(kStages[i].id, "battlefield")))
            ss = &kStages[i];
    if (form != ULT_FORM_NORMAL) ss = stage_form_sets(ss, !strcmp(bid, "end") ? "fd" : !strcmp(bid, "battle_field") ? "battlefield" : bid, form, &fss, fprobes) ? &fss : NULL;
    const UltGame *g = ult_loader();
    if (!ss || !g) {
        snprintf(err, errlen, !g ? "ult_open first" : "stage %s: no model sets known", name);
        return false;
    }
    // research: $SM_ULT_EXTRASETS=a,b adds model sets to the stage's list (to find what a material belongs to)
    const char *sets[STAGE_SETS + 9] = { 0 };
    char extra[256] = "";
    {
        u32 ns = 0;
        for (; ns < STAGE_SETS && ss->sets[ns]; ns++) sets[ns] = ss->sets[ns];
        const char *ex = SM_ENV_ONCE("SM_ULT_EXTRASETS");
        if (ex) {
            snprintf(extra, sizeof extra, "%s", ex);
            const char *sep = strchr(extra, ';') ? ";" : ",";   // (';' when the names carry a place: "a@1,2,3;b")
            for (char *tok = strtok(extra, sep); tok && ns < 15; tok = strtok(NULL, sep)) sets[ns++] = tok;
        }
    }
    // the sets the stage's moving collision follows (the normal form only: the other forms' bound collisions stay at rest), drawn on its clock
    char dynset[16][64];
    u32 ndynset = 0;
    if (form == ULT_FORM_NORMAL && ult_stage_def(bid)) ndynset = ult_stage_dyn_sets(g->fs, ult_stage_def(bid), dynset, 16, &sm->anim.dyn_phase);
    // the backdrop's world cycle first (far sets, drawn first), then the stage's own sets
    StageWorldSet ws[12];
    StageWorldColour wcol;
    char setname[16][64] = { { 0 } };
    u32 wperiod = 0;
    const u32 nws = stage_worlds(g, ss, ws, 12, &wperiod, &wcol);
    for (u32 kk = 0; kk < nws + 16 && sm->nsets < 16; kk++) {
        const bool world = kk < nws;
        const u32 k = world ? 0 : kk - nws;   // index in the stage's own list
        const char *set = world ? ws[kk].name : sets[k];
        if (!set) break;
        // a set listed as "<set>@x,y[,z]" is drawn moved by (x, y, z) (one model set the stage's code places twice: Fountain of Dreams' floors), "<set>~y"
        // mirrored about the plane at height y (ult_model.h UltStageAnim.mirror), "<set>^" as decals over the faces it lies on (coplanar cards)
        char sbase[64];
        f32 set_shift[3] = { 0.0F, 0.0F, 0.0F }, set_mirror = 0.0F;
        bool has_shift = false, has_mirror = false;
        bool has_decal = false;
        if (!world && strpbrk(set, "@~^")) {
            snprintf(sbase, sizeof sbase, "%s", set);
            char *ca = strchr(sbase, '^');
            if (ca) has_decal = true, *ca = 0;
            char *at = strchr(sbase, '@'), *ti = strchr(sbase, '~');
            if (at) has_shift = sscanf(at + 1, "%f,%f,%f", &set_shift[0], &set_shift[1], &set_shift[2]) >= 2;
            if (ti) has_mirror = sscanf(ti + 1, "%f", &set_mirror) == 1;
            if (at) *at = 0;
            if (ti) *ti = 0;
            set = sbase;
        }
        char dir[192];
        if (SM_ENV_ONCE("SM_ULT_SKIPSETS") && strstr(SM_ENV_ONCE("SM_ULT_SKIPSETS"), set)) continue;   // research: leave sets out (to find what draws a region)
        snprintf(dir, sizeof dir, "%s/%s", ss->dir, set);
        UltModel *m = &sm->set[sm->nsets];
        if (SM_ENV_ONCE("SM_ULT_MATLOG")) fprintf(stderr, "MATSET %s\n", dir);
        tl_stage_import = true;
        tl_emi_scale = ss->emi;
        tl_bake_nm = ss->bake_nm;
        tl_sky_k = ss->sky_k;
        tl_punch_k = !strncmp(ss->id, "battlefield", 11) ? 0.7F : 0.0F;
        tl_uvscroll = (!strncmp(ss->id, "battlefield", 11) || tl_fd_scroll(ss)) && !SM_ENV_ONCE("SM_ULT_NOSCROLL");
        tl_ufog = !strncmp(ss->id, "battlefield", 11);
        tl_fd = !strcmp(ss->id, "fd");
        tl_rock_k = !strcmp(ss->id, "unova") ? 0.5F : 0.0F;
        tl_sprite1 = !strcmp(ss->id, "warioware");
        tl_ink_hide = !strcmp(ss->id, "greens");
        tl_norfair = !strcmp(ss->id, "norfair");
        tl_kalos = !strcmp(ss->id, "kalos");
        tl_ps2 = !strcmp(ss->id, "ps2");
        UltMatAnim clip;
        u8 *clipd = NULL;
        tl_season = false;
        if (!world && ss->season_frame > 0.0F) {   // the set's material clip: <dir>/../motion/<set>/<set>_00.nuanmb, held at the season's frame
            char cp[256], md2[192];
            snprintf(md2, sizeof md2, "%s", ss->dir);
            char *cut2 = strstr(md2, "/model");
            u32 cn2 = 0;
            if (cut2) {
                memmove(cut2 + 7, cut2 + 6, strlen(cut2 + 6) + 1);
                memcpy(cut2, "/motion", 7);
                snprintf(cp, sizeof cp, "%s/%s/%s_00.nuanmb", md2, set, set);
                clipd = ult_fs_read(g->fs, cp, &cn2);
            }
            if (clipd && ult_matanim_parse(clipd, cn2, &clip, err, errlen)) {
                tl_matclip = &clip, tl_matclip_frame = ss->season_frame, tl_season = true;
            } else {
                free(clipd);
                clipd = NULL;
            }
        }
        tl_mirror_import = has_mirror, tl_decal_import = has_decal;
        bool imp = ult_model_import(g->fs, dir, NULL, m, err, errlen);
        tl_mirror_import = tl_decal_import = false;
        if (imp) sm->anim.refl[sm->nsets] = m->uv_refl, sm->anim.screen[sm->nsets] = m->screen_tex;
        if (tl_matclip) ult_matanim_free(&clip);
        free(clipd);
        tl_matclip = NULL;
        tl_stage_import = false;
        tl_emi_scale = 0.0F;
        tl_bake_nm = false;
        tl_sky_k = 0.0F;
        tl_punch_k = 0.0F;
        tl_ufog = false;
        tl_fd = false;
        tl_uvscroll = false;
        tl_rock_k = 0.0F;
        tl_sprite1 = false;
        tl_ink_hide = false;
        tl_kalos = false;
        tl_ps2 = false;
        tl_norfair = false;
        if (!imp) {
            ult_stage_model_free(sm);
            return false;
        }
        const u16 dmask = SM_ENV_ONCE("SM_ULT_DEPTHMASK") ? (u16)strtoul(SM_ENV_ONCE("SM_ULT_DEPTHMASK"), NULL, 0) : ss->depth_mask;   // research override
        if (!world && ss->lamp_mask >> k & 1) {
            memcpy(sm->amb_add[sm->nsets], ss->lamp, sizeof ss->lamp);
            if (SM_ENV_ONCE("SM_ULT_LAMP")) sscanf(SM_ENV_ONCE("SM_ULT_LAMP"), "%f,%f,%f", &sm->amb_add[sm->nsets][0], &sm->amb_add[sm->nsets][1], &sm->amb_add[sm->nsets][2]);   // tuning
        }
        if (!world && ss->hold_mask >> k & 1) sm->anim.held[sm->nsets] = 1, sm->anim.hold[sm->nsets] = ss->hold_frame;
        for (u32 d = 0; !world && d < ndynset; d++)
            if (!strcasecmp(dynset[d], set)) sm->anim.dyn[sm->nsets] = 1;
        if (!world && ss->tilt_mask >> k & 1) sm->anim.tilt[sm->nsets] = 1;
        if (!world && ss->shift_mask >> k & 1) sm->anim.shift_set[sm->nsets] = 1, sm->anim.shift[sm->nsets][0] = ss->shift[0], sm->anim.shift[sm->nsets][1] = ss->shift[1];
        if (has_shift) sm->anim.shift_set[sm->nsets] = 1, memcpy(sm->anim.shift[sm->nsets], set_shift, sizeof set_shift);
        if (has_mirror) sm->anim.mirror[sm->nsets] = 1, sm->anim.mirror_y[sm->nsets] = set_mirror;
        // a camera billboard (the mesh's bone is named *_BILLBOARD*): the game draws it with the camera's rotation about the bone's rest place
        // (Dream Land's sky plane: its vertex shader's model matrix is the camera's world rotation with the bone's translation, every logged frame)
        if (!world && ss->bb_mask >> k & 1)
            for (u32 b = 0; b < m->nbones; b++)
                if (strstr(m->bone[b].name, "BILLBOARD")) {
                    sm->anim.bb[sm->nsets] = 1;
                    for (int c = 0; c < 3; c++) sm->anim.bb_pivot[sm->nsets][c] = m->bone[b].bind.m[c][3];
                    break;
                }
        sm->far[sm->nsets] = world ? 1 : (u8)(((k < STAGE_SETS ? ss->far_mask >> k : 0) & 1) | (((k < STAGE_SETS ? dmask >> k : 0) & 1) << 1));
        stage_matanim_load(g, sm, ss->dir, set, sm->nsets);
        tl_season = false;
        snprintf(setname[sm->nsets], sizeof setname[sm->nsets], "%s", set);
        if (world && wperiod) {
            UltStageAnim *wa = &sm->anim;
            wa->wset[sm->nsets] = 1, wa->wt0[sm->nsets] = ws[kk].t0;
            // a change set draws for its clip (its frames past the new world's arrival end the change: the flash fades out)
            wa->wlen[sm->nsets] = ws[kk].clip_len < 0 ? (wa->pframes[sm->nsets] ? wa->pframes[sm->nsets] : 1000) : ws[kk].len;
        }
        stage_uvscroll_load(sm, sm->nsets);   // (the scrolling maps: Battlefield's and Final Destination's; any stage's running sprite sheets)
        UltModelStats *a = &sm->st, *b = &m->st;
        a->meshes += b->meshes, a->verts += b->verts, a->tris += b->tris, a->textures += b->textures;
        a->tex_missing += b->tex_missing, a->tex_failed += b->tex_failed, a->slots += b->slots, a->tex_ms += b->tex_ms;
        a->alpha_test += b->alpha_test, a->blend += b->blend, a->xlu_pass += b->xlu_pass, a->no_mat += b->no_mat;
        sm->nsets++;
    }
    sm->anim.wperiod = wperiod;
    if (wperiod && nws && !SM_ENV_ONCE("SM_ULT_NOWCOL")) {   // ($SM_ULT_NOWCOL: no colour correction, research)
        sm->anim.wgain_t0 = ws[0].t0;
        if (world_gain_tables(&wcol, sm, (const char (*)[64])setname, wperiod, &sm->anim.wgain_head, &sm->anim.wgain)) sm->anim.wgain_c0 = wcol.change_t0[0];
    }
    for (u32 w = 0; w < wcol.nw; w++) {   // each change's clip end
        u32 clip = 0;
        for (u32 s = 0; s < sm->nsets; s++)
            if (!strcmp(setname[s], wcol.change_set[w])) clip = sm->anim.pframes[s];
        wcol.end_t0[w] = wcol.change_t0[w] + (s32)(clip ? clip - 1 : 1000);   // (the clip's final frame)
    }
    if (wperiod && nws && !SM_ENV_ONCE("SM_ULT_NOWLIGHT")) {   // ($SM_ULT_NOWLIGHT: the first world's light throughout, research)
        sm->anim.wgain_t0 = ws[0].t0;
        sm->anim.wlight = world_light_table(g, ss, &wcol, wperiod), sm->anim.wlight_c0 = wcol.change_t0[0];
    }
    if (wperiod && nws) sm->anim.wpre = world_presets_load(g, ss, &wcol, wperiod);
    // the lighting (missing pieces leave their flag off: the renderer's stand-in for that part)
    char base[160], path[224];
    snprintf(base, sizeof base, "%s", ss->dir);
    char *cut = strrchr(base, '/');
    if (cut) *cut = 0;   // ".../normal"
    UltStageLight *L = &sm->light;
    u32 n = 0;
    u8 *d;
    if (ss->light) {
        snprintf(path, sizeof path, "%s/render/%s", base, SM_ENV_ONCE("SM_ULT_LIGHTFILE") ? SM_ENV_ONCE("SM_ULT_LIGHTFILE") : ss->light);   // ($SM_ULT_LIGHTFILE: a light set to try, e.g. light/light02.nuanmb)
        if ((d = ult_fs_read(g->fs, path, &n))) {
            UltLightSet ls;
            if (ult_lightset_parse(d, n, &ls)) {
                L->light_ok = true;
                if (SM_ENV_ONCE("SM_ULT_LIGHTLOG"))   // debugging: the stage's light set
                    fprintf(stderr, "LIGHT %s chr_dir %.3f %.3f %.3f col %.3f %.3f %.3f rim %.3f %.3f %.3f %.3f stg %d col %.3f %.3f %.3f\n", path, ls.chr_dir[0], ls.chr_dir[1], ls.chr_dir[2],
                            ls.chr_col[0], ls.chr_col[1], ls.chr_col[2], ls.rim[0], ls.rim[1], ls.rim[2], ls.rim[3], ls.stg, ls.stg_col[0], ls.stg_col[1], ls.stg_col[2]);
                memcpy(L->chr_dir, ls.chr_dir, sizeof L->chr_dir), memcpy(L->chr_col, ls.chr_col, sizeof L->chr_col);
                memcpy(L->rim, ls.rim, sizeof L->rim);
                L->sky_ok = ls.sky, L->sky_exp = ls.sky_exp;
                L->stg_ok = ls.stg;
                L->fog_ok = ls.fog, memcpy(L->fog_col, ls.fog_col, sizeof L->fog_col);
                L->fog_p[0] = ls.fog_near, L->fog_p[1] = ls.fog_far, L->fog_p[2] = ls.fog_b, L->fog_p[3] = ls.fog_max;
                memcpy(L->stg_dir, ls.stg_dir, sizeof L->stg_dir), memcpy(L->stg_col, ls.stg_col, sizeof L->stg_col);
                memcpy(L->sky_sun, ls.sky_sun, sizeof L->sky_sun), memcpy(L->sky_glow, ls.sky_glow, sizeof L->sky_glow);
            }
            free(d);
        }
    }
    L->bake_g = ss->bake_g, L->bake_lm = ss->bake_lm, L->bake_d = ss->bake_d;
    if (ss->probes) {
        snprintf(path, sizeof path, "%s/render/%s", base, SM_ENV_ONCE("SM_ULT_PROBEFILE") ? SM_ENV_ONCE("SM_ULT_PROBEFILE") : ss->probes);   // ($SM_ULT_PROBEFILE: a probe set to try)
        if ((d = ult_fs_read(g->fs, path, &n))) {
            L->sh_ok = ult_shpc_sample(d, n, ss->probe_x, ss->probe_y, L->sh);
            L->probe_x = ss->probe_x, L->probe_y = ss->probe_y, L->probe_dy = ss->probe_dy;
            if (L->sh_ok && n <= sizeof L->probe) memcpy(L->probe, d, n), L->probe_size = n;
            free(d);
        }
    }
    snprintf(path, sizeof path, "%s/render/render_param.prc", base);   // the glare (bloom) of the stage (claim ult.post.glare-param)
    if ((d = ult_fs_read(g->fs, path, &n))) {
        UltPrc prc;
        char err[64];
        if (ult_prc_parse(d, n, &prc, err, sizeof err)) {
            const UltParam *gp = ult_prc_getn(&prc.root, "glare_param");
            const UltParam *b = gp ? ult_prc_getn(gp, "base_") : NULL, *r = gp ? ult_prc_getn(gp, "rate_") : NULL;
            if (b && r) L->glare[0] = ult_prc_num(b), L->glare[1] = ult_prc_num(r);
            ult_prc_free(&prc);
        }
        free(d);
    }
    snprintf(path, sizeof path, "%s/lut/color_grading_lut.nutexb", base);
    if ((d = ult_fs_read(g->fs, path, &n))) {
        L->lut_ok = ult_lut_decode(d, n, L->lut);
        free(d);
    }
    {   // the cube of the phase the probes are of (chara_dark.shpcanim -> reflection_cubemap_dark.nutexb)
        char suf[32] = "";
        const char *pr = ss->probes && (!strncmp(ss->probes, "b_", 2) || !strncmp(ss->probes, "e_", 2)) ? ss->probes + 2 : ss->probes;   // (a form's b_ / e_ probes)
        if (pr && !strncmp(pr, "chara", 5)) {
            const char *dot = strchr(pr, '.');
            if (dot && dot - pr - 5 < (long)sizeof suf) snprintf(suf, sizeof suf, "%.*s", (int)(dot - pr - 5), pr + 5);
        }
        snprintf(path, sizeof path, "%s/render/reflection_cubemap%s.nutexb", base, suf);
    }
    if ((d = ult_fs_read(g->fs, path, &n))) {
        char err[96];
        L->ibl_ok = ult_nutexb_cube_atlas(d, n, L->ibl, &L->ibl_range, err, sizeof err);
        free(d);
    }
    sm->load_ms = (f32)(now_ms() - t0);
    return true;
}

bool ult_stage_light_sh_at(const UltStageLight *L, f32 x, f32 y, f32 out[3][4])
{
    return L->probe_size && ult_shpc_sample(L->probe, L->probe_size, x, y, out);
}

void ult_stage_model_free(UltStageModel *sm)
{
    for (u32 i = 0; i < sm->nsets; i++) ult_model_free(&sm->set[i]);
    ult_stage_anim_free(&sm->anim);
    memset(sm, 0, sizeof *sm);
}

// --- UI art -------------------------------------------------------------------------------------------

const char *ult_ui_name(const char *fighter)
{
    static const struct { const char *f, *ui; } kMap[] = {
        { "popo", "ice_climber" }, { "nana", "ice_climber" }, { "eflame", "eflame_first" }, { "elight", "elight_first" },
        { "koopag", NULL }, { "miienemyf", "miienemyf" },
    };
    for (u32 i = 0; i < sizeof kMap / sizeof kMap[0]; i++)
        if (!strcmp(kMap[i].f, fighter)) return kMap[i].ui;
    return fighter;
}

bool ult_art_load(const char *ui_name, s32 kind, s32 costume, RmImage *out, char *err, size_t errlen)
{
    memset(out, 0, sizeof *out);
    const UltGame *g = ult_loader();
    if (!g || !ui_name) {
        snprintf(err, errlen, !g ? "ult_open first" : "no UI name");
        return false;
    }
    // ui/replace, else ui/replace_patch (the fighters added by updates keep theirs there; claim ult.art.chara)
    char path[192];
    u32 n;
    u8 *d = NULL;
    for (int k = 0; k < 2 && !d; k++) {
        snprintf(path, sizeof path, "ui/%s/chara/chara_%d/chara_%d_%s_%02d.bntx", k ? "replace_patch" : "replace", (int)kind,
                 (int)kind, ui_name, (int)costume);
        d = ult_fs_read(g->fs, path, &n);
    }
    if (!d) {
        snprintf(err, errlen, "%s: not found", path);
        return false;
    }
    bool ok = ult_bntx_decode(d, n, 0, out, NULL, err, errlen);
    free(d);
    // The game's own art is stored linear and premultiplied (claim ult.art.linear); RmImage is straight sRGB.
    if (ok) ult_ui_art_to_srgb(out);
    return ok;
}

static bool ui_prc(const UltGame *g, const char *path, UltPrc *out)
{
    u32 n = 0;
    u8 *d = ult_fs_read(g->fs, path, &n);
    char err[128];
    const bool ok = d && ult_prc_parse(d, n, out, err, sizeof err);
    free(d);
    return ok;
}

bool ult_ui_series_name(const char *ui_name, char *out, size_t cap)
{
    const UltGame *g = ult_loader();
    if (!g || !ui_name) return false;
    UltPrc chara, series;
    if (!ui_prc(g, "ui/param/database/ui_chara_db.prc", &chara)) return false;
    if (!ui_prc(g, "ui/param/database/ui_series_db.prc", &series)) {
        ult_prc_free(&chara);
        return false;
    }
    bool ok = false;
    const UltParam *rows = ult_prc_getn(&chara.root, "db_root"), *srows = ult_prc_getn(&series.root, "db_root");
    for (u32 i = 0; rows && srows && !ok && i < rows->n; i++) {
        const UltParam *r = ult_prc_at(rows, i), *nm = r ? ult_prc_getn(r, "name_id") : NULL, *se = r ? ult_prc_getn(r, "ui_series_id") : NULL;
        if (!nm || !se || !nm->s || strcmp(nm->s, ui_name)) continue;
        for (u32 k = 0; k < srows->n && !ok; k++) {
            const UltParam *sr = ult_prc_at(srows, k), *id = sr ? ult_prc_getn(sr, "ui_series_id") : NULL, *sn = sr ? ult_prc_getn(sr, "name_id") : NULL;
            if (id && sn && sn->s && id->h == se->h) ok = snprintf(out, cap, "%s", sn->s) < (int)cap;
        }
    }
    ult_prc_free(&chara);
    ult_prc_free(&series);
    return ok;
}

bool ult_series_mark_load(const char *ui_name, s32 set, RmImage *out)
{
    memset(out, 0, sizeof *out);
    const UltGame *g = ult_loader();
    char se[64];
    if (!g || !ult_ui_series_name(ui_name, se, sizeof se)) return false;
    bool ok = false;
    for (int k = 0; k < 2 && !ok; k++) {   // (ui/replace, else replace_patch: the later fighters' series)
        char path[192];
        snprintf(path, sizeof path, "ui/%s/series/series_%d/series_%d_%s.bntx", k ? "replace_patch" : "replace", (int)set, (int)set, se);
        u32 n = 0;
        u8 *d = ult_fs_read(g->fs, path, &n);
        if (!d) continue;
        UltTexInfo info;
        char err[128];
        ok = ult_bntx_decode(d, n, 0, out, &info, err, sizeof err);
        free(d);
        if (ok && (info.fmt & 0xFF) != 0x06) ult_ui_art_to_srgb(out);   // (as the HUD's: an sRGB format is already straight)
    }
    return ok;
}

bool ult_stage_select_art(const char *stage, s32 which, RmImage *out)
{
    memset(out, 0, sizeof *out);
    const UltGame *g = ult_loader();
    if (!g) return false;
    // The module's stage id as ui_stage_db's name_id, lowercased (claim ult.art.stage-select): Final Destination's
    // place is "end"; Random is the "random" row (no stage place).
    const char *name = !stage ? "random" : !strcmp(stage, "fd") ? "end" : stage;
    // stage_2: the stage select's preview (512x256); stage_1: its grid tile (claim ult.art.stage-select)
    s32 set = which == STAGE_ART_ICON ? 1 : 2;
    for (int tries = 0; tries < 2; tries++, set = set == 1 ? 2 : 1) {
        u8 *d = NULL;
        u32 n = 0;
        char path[160];
        for (int k = 0; k < 2 && !d; k++) {
            snprintf(path, sizeof path, "ui/%s/stage/stage_%d/stage_%d_%s.bntx", k ? "replace_patch" : "replace", (int)set, (int)set, name);
            d = ult_fs_read(g->fs, path, &n);
        }
        if (!d) continue;
        char err[128];
        bool ok = ult_bntx_decode(d, n, 0, out, NULL, err, sizeof err);
        free(d);
        if (!ok) continue;
        // the game's own UI art: linear, premultiplied (claims ult.art.linear, ult.art.premultiplied)
        ult_ui_art_to_srgb(out);
        return true;
    }
    return false;
}
