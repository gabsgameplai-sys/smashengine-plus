// sm4sh_model.c — see sm4sh_model.h. Render-side: libm allowed, never linked into the sim.
#include "sm4sh_model.h"
#include "sm_envonce.h"
#include "miihead.h"
#include "sm_mii.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "sm4sh_motion.h"
#include "sm_wide.h"
#include "sm4sh_nud.h"
#include "sm4sh_param.h"
#include "sm_hit.h"

static f64 now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (f64)ts.tv_sec * 1e3 + (f64)ts.tv_nsec * 1e-6;
}

// --- 3x4 matrices (rows, translation in column 3) ---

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

static bool mtx_inverse(const RmMtx34 *a, RmMtx34 *o)
{
    const f32(*m)[4] = a->m;
    f32 c00 = m[1][1] * m[2][2] - m[1][2] * m[2][1], c01 = m[1][2] * m[2][0] - m[1][0] * m[2][2],
        c02 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
    f32 det = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
    if (fabsf(det) < 1e-12F) {
        mtx_identity(o);
        return false;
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
    *o = r;
    return true;
}

// T * R(q) * S as rows.
static void mtx_trs(Vec3 t, const f32 q_in[4], Vec3 s, RmMtx34 *o)
{
    f32 q[4] = { q_in[0], q_in[1], q_in[2], q_in[3] };
    f32 l = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (l > 0.0F)
        for (int k = 0; k < 4; k++) q[k] /= l;
    else
        q[3] = 1.0F;
    f32 x = q[0], y = q[1], z = q[2], w = q[3];
    f32 r[3][3] = {
        { 1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w) },
        { 2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w) },
        { 2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y) },
    };
    const f32 sc[3] = { s.x, s.y, s.z }, tr[3] = { t.x, t.y, t.z };
    for (int i = 0; i < 3; i++) {
        for (int c = 0; c < 3; c++) o->m[i][c] = r[i][c] * sc[c];
        o->m[i][3] = tr[i];
    }
}

static Vec3 mtx_point(const RmMtx34 *m, const f32 p[3])
{
    return v3(m->m[0][0] * p[0] + m->m[0][1] * p[1] + m->m[0][2] * p[2] + m->m[0][3],
              m->m[1][0] * p[0] + m->m[1][1] * p[1] + m->m[1][2] * p[2] + m->m[1][3],
              m->m[2][0] * p[0] + m->m[2][1] * p[1] + m->m[2][2] * p[2] + m->m[2][3]);
}

static Vec3 mtx_dir(const RmMtx34 *m, const f32 p[3])
{
    return v3(m->m[0][0] * p[0] + m->m[0][1] * p[1] + m->m[0][2] * p[2], m->m[1][0] * p[0] + m->m[1][1] * p[1] + m->m[1][2] * p[2],
              m->m[2][0] * p[0] + m->m[2][1] * p[1] + m->m[2][2] * p[2]);
}

// World matrices of a pose (local TRS per bone, parents before children).
// A joint listed before its parent (anim_joint_order) is chained after it.
static void pose_world(const Sm4shSkeleton *sk, const BonePose *b, RmMtx34 *world)
{
    u16 order[1024];
    const u32 nb = sk->nbones < 1024 ? sk->nbones : 1024;
    anim_joint_order(sk->parent, (u16)nb, order);
    for (u32 k = 0; k < nb; k++) {
        const u32 j = order[k];
        f32 q[4];
        if (b[j].flags & SM_BONE_QUAT) memcpy(q, b[j].r, sizeof q);
        else anim_euler_to_quat(b[j].r, q);
        RmMtx34 l;
        mtx_trs(b[j].t, q, b[j].s, &l);
        s32 p = sk->bone[j].parent;
        if (p >= 0 && (u32)p < nb && p != (s32)j) mtx_mul(&world[p], &l, &world[j]);
        else world[j] = l;
    }
}

static void rest_world(const Sm4shSkeleton *sk, RmMtx34 *world)
{
    BonePose *b = calloc(sk->nbones ? sk->nbones : 1, sizeof *b);
    anim_pose_rest(&sk->core, b);
    pose_world(sk, b, world);
    free(b);
}

// --- files ---

static u8 *rd(Sm4shFs *fs, u32 *size, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static u8 *rd(Sm4shFs *fs, u32 *size, const char *fmt, ...)
{
    char path[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(path, sizeof path, fmt, ap);
    va_end(ap);
    return sm4sh_fs_read(fs, path, size);
}

// --- the game's shader package (claim sm4sh.model.shader-db) ---

// shader/texas_cross.nsh, "NSP3": records from 0x20, each {u32 shader id (a material's flags), ..., u32 size at +0x18}
// holding the program's GFD files ("Gfx2", blocks "BLK{" {u32 header size, ..., u32 type at +16, u32 data size at +20});
// the pixel shader's header (block type 6) is a GX2PixelShader: 41 registers, then size, program, mode, the uniform
// blocks, the uniform variables {name, type, count, offset, block} and (at +44 past the registers) the sampler variables
// {name, type, location}, pointers relative to the block (0xD06xxxxx). A sampler's location is the material's texture
// index it reads, so the table says which of a material's textures is its normal map, its second colour layer or its
// diffuse ramp, and whether its shader soft-lights (reads NU_softLightingParams). Read once a process.
typedef struct Sm4shShaderInfo {
    u32 id;
    s8 color2, normal, ramp;       // the texture index each sampler reads (-1 none)
    s8 mult;                       // multiplicationSampler's texture index (-1 none): the colour x a second map (Battlefield's clouds and grass)
    u8 soft;
    u8 lit;                        // it reads the light block (FB1); 0: unlit (the 0x92 shaders: colour x occlusion)
    u8 refl;                       // it reads NU_reflectionColor (a cube or sphere map's reflection, screen-blended)
    u8 spec;                       // it reads NU_specularColor (a highlight)
    u8 lights;                     // its vertex or pixel program reads the light block's light colours (program_reads_lights)
    u8 diffuse;                    // it reads NU_diffuseColor (a factor on the colour map)
    u8 cgain, coffset;             // it reads NU_colorGain / NU_colorOffset (the colour map x gain + offset: the hair's tint)
} Sm4shShaderInfo;
typedef struct Sm4shShaderDb {
    u32 n;
    Sm4shShaderInfo *s;            // by id
} Sm4shShaderDb;

static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }

static int shader_info_cmp(const void *a, const void *b)
{
    u32 x = ((const Sm4shShaderInfo *)a)->id, y = ((const Sm4shShaderInfo *)b)->id;
    return x < y ? -1 : x > y;
}

// A GX2 header's string at relative pointer p (bounded by the block).
static const char *gx2_str(const u8 *h, u32 size, u32 p)
{
    p &= 0xFFFFF;
    if (p >= size || !memchr(h + p, 0, size - p)) return "";
    return (const char *)h + p;
}

// Does a GX2 shader program (a GFD block of type 5 or 7: the GPU's own bytecode, little-endian words) read the light block's light
// colours (FB1, uniform buffer 7: lightDirColor1 .. 3 at vec4 22 .. 24)? The control-flow words come first; an ALU clause's words
// ({address, constant-cache bank 0 / 1, mode 0} {mode 1, cache address 0 / 1, count, opcode >= 8 in bits 26-29}) lock 16-vec4 pages of
// two uniform buffers, and an ALU source select of 128 .. 159 / 160 .. 191 reads constant (cache address x 16 + select - base) of
// bank 0 / 1; a group's literals follow its last instruction. Claim sm4sh.stage.light-sets.
static bool program_reads_lights(const u8 *p, u32 size)
{
    const u32 nw = size / 4;
#define W_(i) ((u32)p[(i) * 4] | (u32)p[(i) * 4 + 1] << 8 | (u32)p[(i) * 4 + 2] << 16 | (u32)p[(i) * 4 + 3] << 24)
    for (u32 i = 0; i + 1 < nw; i += 2) {
        const u32 w0 = W_(i), w1 = W_(i + 1);
        if (((w1 >> 26) & 0xF) < 8) {
            if ((w1 >> 21) & 1) break;   // END_OF_PROGRAM
            continue;
        }
        const u32 bank[2] = { (w0 >> 22) & 0xF, (w0 >> 26) & 0xF }, mode[2] = { (w0 >> 30) & 3, w1 & 3 };
        const u32 kaddr[2] = { (w1 >> 2) & 0xFF, (w1 >> 10) & 0xFF };
        u32 j = (w0 & 0x3FFFFF) * 2, lit = 0;
        const u32 end = j + (((w1 >> 18) & 0x7F) + 1) * 2;
        while (j + 1 < nw && j < end) {
            const u32 a0 = W_(j), a1 = W_(j + 1);
            j += 2;
            const u32 sel[3] = { a0 & 0x1FF, (a0 >> 13) & 0x1FF, ((a1 >> 15) & 7) ? a1 & 0x1FF : 0 };
            const u32 chan[3] = { (a0 >> 10) & 3, (a0 >> 23) & 3, (a1 >> 10) & 3 };
            for (int q = 0; q < 3; q++) {
                if (sel[q] >= 128 && sel[q] < 192) {
                    const u32 k = (sel[q] - 128) / 32, c = kaddr[k] * 16 + (sel[q] - 128) % 32;
                    if (mode[k] && bank[k] == 7 && c >= 22 && c <= 24) return true;
                } else if (sel[q] == 253 && chan[q] / 2 + 1 > lit) {
                    lit = chan[q] / 2 + 1;
                }
            }
            if (a0 >> 31) j += lit * 2, lit = 0;
        }
    }
#undef W_
    return false;
}

static bool shader_ps_info(const u8 *h, u32 size, Sm4shShaderInfo *si)
{
    const u32 R = 41 * 4;
    if (size < R + 52) return false;
    u32 nuv = be32(h + R + 20), puv = be32(h + R + 24) & 0xFFFFF, nsv = be32(h + R + 44), psv = be32(h + R + 48) & 0xFFFFF;
    u32 nub = be32(h + R + 12), pub = be32(h + R + 16) & 0xFFFFF;
    si->color2 = si->normal = si->ramp = si->mult = -1;
    si->soft = si->lit = si->refl = si->spec = si->lights = si->diffuse = si->cgain = si->coffset = 0;
    for (u32 i = 0; i < nub && pub + i * 12 + 12 <= size; i++)   // the uniform blocks {name, location, size}
        if (!strcmp(gx2_str(h, size, be32(h + pub + i * 12)), "FB1")) si->lit = 1;
    for (u32 i = 0; i < nuv && puv + i * 20 + 20 <= size; i++) {   // (the material block lists only what it reads)
        const char *nm = gx2_str(h, size, be32(h + puv + i * 20));
        if (!strcmp(nm, "softLightingParams") || !strcmp(nm, "customSoftLightParams")) si->soft = 1;
        else if (!strcmp(nm, "reflectionColor")) si->refl = 1;
        else if (!strcmp(nm, "specularColor")) si->spec = 1;
        else if (!strcmp(nm, "diffuseColor")) si->diffuse = 1;
        else if (!strcmp(nm, "colorGain")) si->cgain = 1;
        else if (!strcmp(nm, "colorOffset")) si->coffset = 1;
    }
    for (u32 i = 0; i < nsv && psv + i * 12 + 12 <= size; i++) {
        const char *nm = gx2_str(h, size, be32(h + psv + i * 12));
        u32 loc = be32(h + psv + i * 12 + 8);
        if (loc > 15) continue;
        if (!strcmp(nm, "color2Sampler")) si->color2 = (s8)loc;
        else if (!strcmp(nm, "normalSampler")) si->normal = (s8)loc;
        else if (!strcmp(nm, "diffuseSampler")) si->ramp = (s8)loc;
        else if (!strcmp(nm, "multiplicationSampler")) si->mult = (s8)loc;
    }
    return true;
}

static Sm4shShaderDb *shader_db_parse(const u8 *d, u32 n)
{
    if (n < 0x40 || memcmp(d, "NSP3", 4)) return NULL;
    Sm4shShaderDb *db = calloc(1, sizeof *db);
    u32 cap = 0;
    for (u32 r = 0x20; r + 0x1C <= n;) {
        u32 id = be32(d + r), size = be32(d + r + 0x18);
        if (!size || size > n - r) break;
        // the record's pixel shader header: a GFD block of type 6 (after the vertex program, type 5, before the pixel program, type 7)
        bool vlights = false;
        s64 at = -1;
        for (u32 g = r; g + 0x20 <= r + size; g += 4) {
            if (memcmp(d + g, "Gfx2", 4)) continue;
            u32 o = g + be32(d + g + 4);
            while (o + 0x20 <= r + size && !memcmp(d + o, "BLK{", 4)) {
                u32 hs = be32(d + o + 4), type = be32(d + o + 16), ds = be32(d + o + 20);
                if (type == 1 || o + hs + ds > r + size) break;
                if (type == 5) vlights = program_reads_lights(d + o + hs, ds);
                if (type == 7 && at >= 0 && program_reads_lights(d + o + hs, ds)) db->s[at].lights = 1;
                if (type == 6) {
                    if (db->n == cap) {
                        cap = cap ? cap * 2 : 512;
                        db->s = realloc(db->s, sizeof *db->s * cap);
                    }
                    Sm4shShaderInfo si = { .id = id };
                    if (shader_ps_info(d + o + hs, ds, &si)) si.lights = vlights, at = db->n, db->s[db->n++] = si;
                }
                o += hs + ds;
            }
        }
        r += size;
    }
    qsort(db->s, db->n, sizeof *db->s, shader_info_cmp);
    return db;
}

static _Atomic(Sm4shShaderDb *) s_shader_db;
static atomic_int s_shader_db_failed;

// The table (NULL when the package can't be read: the importer falls back to its heuristics). Built by the first
// importer that asks; a concurrent builder that loses the race frees its own.
static const Sm4shShaderDb *shader_db(Sm4shFs *fs)
{
    Sm4shShaderDb *db = atomic_load(&s_shader_db);
    if (db || atomic_load(&s_shader_db_failed) || !fs) return db;
    u32 n = 0;
    u8 *b = sm4sh_fs_read(fs, "shader/texas_cross.nsh", &n);
    Sm4shShaderDb *mine = b ? shader_db_parse(b, n) : NULL;
    free(b);
    if (!mine || !mine->n) {
        if (mine) free(mine->s), free(mine);
        atomic_store(&s_shader_db_failed, 1);
        return NULL;
    }
    Sm4shShaderDb *expect = NULL;
    if (!atomic_compare_exchange_strong(&s_shader_db, &expect, mine)) {
        free(mine->s), free(mine);
        return expect;
    }
    return mine;
}

static const Sm4shShaderInfo *shader_info(const Sm4shShaderDb *db, u32 id)
{
    if (!db) return NULL;
    Sm4shShaderInfo key = { .id = id };
    return bsearch(&key, db->s, db->n, sizeof *db->s, shader_info_cmp);
}

// The Mii DLC costumes (claim sm4sh.mii.dlc-costumes): a Mii's costumes are c00 and c01 (the class's default outfit, the man's and the
// woman's) and then the DLC outfits below, each a body folder of the archive and the headgear that goes with it (model/miihat/<hat>/
// body/c00). c02..c15 are not offered: they are layers of the game's outfit system (the shirt, the trousers, a hood on their own),
// which dress nobody here. The folders are the game's; which to offer is our choice.
typedef struct MiiDlc { s32 folder; const char *hat, *label; } MiiDlc;
static const MiiDlc kMiiDlcBrawler[] = { { 28, "kingkrool", "K. ROOL" }, { 32, "knuckles", "KNUCKLES" }, { 34, "captainfalcon", "FALCON" } };
static const MiiDlc kMiiDlcSword[] = { { 31, "chrom", "CHROM" }, { 33, "blackknight", "BLACK KNIGHT" }, { 38, "gilgamesh", "GILGAMESH" } };
static const MiiDlc kMiiDlcGunner[] = { { 21, "x", "X" }, { 29, "samus", "SAMUS" }, { 33, "starfox", "STAR FOX" }, { 39, "tails", "TAILS" } };

static const MiiDlc *mii_dlc(const char *fighter, s32 *n)
{
    if (!strcmp(fighter, "miifighter")) return *n = (s32)SM_ARRAY_COUNT(kMiiDlcBrawler), kMiiDlcBrawler;
    if (!strcmp(fighter, "miiswordsman")) return *n = (s32)SM_ARRAY_COUNT(kMiiDlcSword), kMiiDlcSword;
    if (!strcmp(fighter, "miigunner")) return *n = (s32)SM_ARRAY_COUNT(kMiiDlcGunner), kMiiDlcGunner;
    return *n = 0, NULL;
}

s32 sm4sh_mii_costume_count(const char *fighter)
{
    s32 n;
    return mii_dlc(fighter, &n) ? 2 + n : 0;
}

bool sm4sh_mii_costume(const char *fighter, s32 costume, s32 *folder, const char **hat, const char **label)
{
    s32 n;
    const MiiDlc *t = mii_dlc(fighter, &n);
    if (!t) return false;
    if (costume < 2 || costume - 2 >= n) {
        *folder = costume == 1 ? 1 : 0, *hat = NULL, *label = NULL;
    } else {
        *folder = t[costume - 2].folder, *hat = t[costume - 2].hat, *label = t[costume - 2].label;
    }
    return true;
}

// The data's colour (the c<NN> folders, the art's _<NN> files, the effect table's per-colour models) of select-screen costume `slot`. The
// data numbers R.O.B.'s colours from the Famicom robot (c00 red and white, c01 the grey NES robot: the art's chr_13_Robot_01 / _02 alike),
// and the probe's build shows the grey one in slot 0 and the Famicom one in slot 1: its body, its stock icon and its Arm Rotor blur
// (sp_robot_s 380, 412; claim sm4sh.robot.costume-order). Every other fighter's slots are its colours.
s32 sm4sh_costume_colour(const char *fighter, s32 slot)
{
    if (fighter && !strncmp(fighter, "robot", 5) && (fighter[5] == 0 || fighter[5] == '/') && (slot == 0 || slot == 1)) return 1 - slot;
    return slot;
}

s32 sm4sh_costume_count(Sm4shFs *fs, const char *fighter)
{
    if (sm4sh_mii_costume_count(fighter) && sm4sh_fs_exists(fs, "fighter/miifighter/model/body/c00/model.nud")) return sm4sh_mii_costume_count(fighter);
    s32 n = 0;
    char path[160];
    for (s32 c = 0; c < 32; c++) {
        snprintf(path, sizeof path, "fighter/%s/model/body/c%02d/model.nud", fighter, (int)c);
        if (!sm4sh_fs_exists(fs, path)) break;
        n++;
    }
    return n;
}

// --- visibility ---

// Case-insensitive substring search.
static bool has_word(const char *s, const char *w)
{
    size_t n = strlen(w);
    for (; *s; s++)
        if (!strncasecmp(s, w, n)) return true;
    return false;
}

// The pairing of a closed-eyelid mesh with the eye it hides (claim sm4sh.model.mta-visibility): "<x>_Blink_VIS" and "<x>_Eye_VIS", <x> the
// character's word before the first '_' (Duck Hunt's model has two: Duck_ and Duckhunt_). The key (1 .. 255, a hash of <x>) when the name is
// <x> then `word` (a whole "<x>_Eye_VIS": the dog's Duckhunt_FaceN_Eye is his face around the eyes, which his blink keeps), else 0.
static u8 face_key(const char *name, const char *word)
{
    const char *u = strchr(name, '_');
    if (!u || strncasecmp(u, word, strlen(word))) return 0;
    u32 h = 2166136261u;
    for (const char *p = name; p < u; p++) h = (h ^ (u32)(*p | 0x20)) * 16777619u;
    return (u8)(1 + h % 255);
}

// Expression and state alternatives among a fighter's "_VIS_O_OBJ" meshes (sm4sh_model.h): the
// faces, eyes and mouths the game swaps in by name (blinks, talking, hurt, the results screen,
// the "Pattern"/"Voice"/"Hot" variants, the mirrored "FLIP" faces of the fighters that flip), and the
// props a special or a state shows (Sonic's spin ball, Bayonetta's butterfly wings, Diddy's barrel
// jet and popgun, Fox's blaster, Mr. Game & Watch's items, the sheathed or left-hand copies of a
// weapon). Everything else shows.
bool sm4sh_mesh_default_visible(const char *name)
{
    if (has_word(name, "ijike_o_obj")) return false;   // PAC-MAN's blue ghost (a mesh without "_VIS")
    if (!strstr(name, "_VIS_")) return true;
    static const char *const kHide[] = {
        "blink", "talk", "ouch", "attack", "capture", "bound", "furafura", "cliff", "sorori", "final", "escape",
        "ottotto", "damage", "result", "down", "mopen", "mhalf", "mclose", "nohat", "heavy", "appeal", "pattern",
        "voice", "_hot", "cheek_hot", "steppose", "catch", "flip", "bigeye", "brow2", "brow3", "brow4", "brow5",
        "anger", "guru", "camerahit",
        "sphere", "butterflywing", "body_anim", "barreljet", "_gun_vis", "blaster", "sword_l_", "_kenb_", "_tateb_",
        "sayatuka",
        // Mr. Game & Watch's items and hand poses
        "bucketm", "oildm", "oilmm", "oilum", "panm", "hammerm", "alarmm", "keym", "chairm", "blockm", "flagm",
        "helmetm", "sparkym", "diverm", "zzz", "maru", "ballm", "handmove", "handhold",
        // and his closed-mouth face: HeadBM (the head with the mouth shut) and NoseM2 (the nose set lower to meet it) are the
        // alternates of HeadM and NoseM, his open-mouthed profile as his renders show it; both pairs at once doubled his nose
        "headbm", "nosem2",
        // PAC-MAN's ghosts, fruit, hydrant boards; Villager's tools and mouths; Corrin's dragon parts; Pit's orbitars
        "aaka_", "aosuke", "guzuta", "pinkey", "pizam", "_throw_vis", "board", "ijike", "turnip", "scoop", "woodenstick",
        "shovel", "_axe_", "splinkling", "mouth2", "mouth3", "mouth4", "mouth5", "_wing_vis", "spearhand", "spearfoot",
        "_lbit_", "_rbit_",
        // props the ACMD Model_Changer command shows (its tables are native code): Ness's bat, Bowser Jr.'s
        // clown car weapons and tongue, Samus's morph ball
        "normalbat", "_drill_", "_fork_", "_glove_", "_ironball_", "_saw_", "jr_cannon", "_tongue_", "_sholder_", "_ball_vis",
        // shown at rest otherwise, hidden there in Ultimate's wait motion (its visibility tracks): Yoshi's egg,
        // Peach's racket and club, Mega Man's busters and sparks, Pit's joined bow and its other blades, Robin's
        // Levin sword, Shulk's Monado in hand and flat hood, Toon Link's sword and shield on his back, Lucina's
        // sheathed Falchion, Meta Knight's wings and second cape, Corrin's mask, Little Mac's sweat, Pikachu's hat, Pit's Upperdash Arm
        "tamago", "racketm", "clubm", "_buster_", "_spark_", "yumi", "wpnnagi", "thundersword", "monadhand", "flathood",
        "kenmb", "tatemb", "waistfalchion", "wing_vis", "metamantle", "kamui_mask", "_swet", "hat_nsc", "pit_arm_vis",
        // Peach's crown in her hand (her forward air's Model_Changer(1, 1) shows it in place of the one on her head: claim sm4sh.model.changer)
        "crownbm",
    };
    for (size_t i = 0; i < sizeof kHide / sizeof *kHide; i++)
        if (has_word(name, kHide[i])) return false;
    return true;
}

// The part of a mesh name before "_VIS" (its expression group and variant).
static size_t vis_base(const char *name)
{
    const char *v = strstr(name, "_VIS");
    return v ? (size_t)(v - name) : strlen(name);
}

// A variant of another mesh of the same model: its base name continues another's at a word
// boundary ("Pikachu_Mouth_He" of "Pikachu_Mouth", "sonic_FaceNFLIP" of "sonic_FaceN").
static bool is_variant(const Sm4shNud *nud, u32 i)
{
    const char *a = nud->mesh[i].name;
    size_t la = vis_base(a);
    if (!strstr(a, "_VIS")) return false;
    for (u32 j = 0; j < nud->nmeshes; j++) {
        const char *b = nud->mesh[j].name;
        size_t lb = vis_base(b);
        if (j == i || !strstr(b, "_VIS") || lb < 4 || lb >= la || strncmp(a, b, lb)) continue;
        char c = a[lb];
        if (c == '_' || (c >= 'A' && c <= 'Z')) return true;
    }
    return false;
}

// The material animations' visibility (sm4sh_model.h "Visibility"; claim sm4sh.model.mta-visibility).
#define VIS_SETS 8
typedef struct VisTrack { u16 mesh, nkeys; u32 first; } VisTrack;
typedef struct VisUv { u32 hash, nframes, first; } VisUv;          // a material's NU_colorSamplerUV: uvv[first, + nframes)
typedef struct VisAnim { u32 frames, first, n, ufirst, un; } VisAnim;   // tracks [first, first + n), uv [ufirst, + un)
typedef struct VisRow { u32 crc; s32 anim[VIS_SETS]; bool mirror[VIS_SETS]; } VisRow;     // an animation name's MTA in each set, -1 (mirror: the taunt's other side's, vis_load)
struct Sm4shVis {
    u32 nsets;
    s32 def[VIS_SETS];        // each set's default.mta, -1 none
    u32 nanim, ntrack, nkey, nrow, nkinds, nuv, nuvv;
    VisAnim *anim;
    VisTrack *track;
    VisUv *uv;
    f32 (*uvv)[4];
    Sm4shMtaKey *key;
    VisRow *row;              // sorted by crc
    s32 *kind_row;            // [nkinds] motion kind -> row, -1
};

static int cmp_row(const void *a, const void *b)
{
    u32 x = ((const VisRow *)a)->crc, y = ((const VisRow *)b)->crc;
    return x < y ? -1 : x > y;
}

static s32 vis_row_find(const struct Sm4shVis *v, u32 crc)
{
    u32 lo = 0, hi = v->nrow;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (v->row[mid].crc < crc) lo = mid + 1;
        else hi = mid;
    }
    return lo < v->nrow && v->row[lo].crc == crc ? (s32)lo : -1;
}

typedef struct PacList { char (*path)[192]; u32 n, cap; } PacList;

static void pac_walk(const char *path, u32 size, u32 flags, void *user)
{
    (void)size, (void)flags;
    PacList *l = user;
    size_t n = strlen(path);
    // material_anime_<set>.pac and material_anime_<set>_lang.pac (the speaking fighters' results faces, merged into
    // <set>'s: vis_load)
    if (n < 4 || strcmp(path + n - 4, ".pac") || l->n >= 2 * VIS_SETS) return;
    if (l->n == l->cap) l->path = realloc(l->path, sizeof *l->path * (l->cap = l->cap ? l->cap * 2 : 4));
    snprintf(l->path[l->n++], sizeof l->path[0], "%s", path);
}

static s32 vis_mesh(const Sm4shNud *nud, const char *name)
{
    for (u32 i = 0; i < nud->nmeshes; i++)
        if (!strcmp(nud->mesh[i].name, name)) return (s32)i;
    return -1;
}

// A NUD material's NU_materialHash (its float's bits: what MTA material entries name it by), 0 none.
static u32 mat_hash(const Sm4shNudMat *mt)
{
    const Sm4shNudProp *h = sm4sh_nud_prop(mt, "NU_materialHash");
    u32 u = 0;
    if (h && h->n >= 1) memcpy(&u, &h->v[0], 4);
    return u;
}

static int cmp_u32(const void *a, const void *b)
{
    u32 x = *(const u32 *)a, y = *(const u32 *)b;
    return x < y ? -1 : x > y;
}

// The drawn materials' hashes (each polygon's first material), sorted.
typedef struct MatHashes { u32 *h; u32 n; } MatHashes;
static MatHashes mat_hashes(const Sm4shNud *nud)
{
    MatHashes mh = { 0 };
    u32 cap = 0;
    for (u32 i = 0; i < nud->nmeshes; i++)
        for (u32 j = 0; j < nud->mesh[i].npolys; j++) {
            const Sm4shNudPoly *p = &nud->mesh[i].poly[j];
            u32 h = p->nmat ? mat_hash(&p->mat[0]) : 0;
            if (!h) continue;
            if (mh.n == cap) mh.h = realloc(mh.h, sizeof *mh.h * (cap = cap ? cap * 2 : 64));
            mh.h[mh.n++] = h;
        }
    if (mh.n) qsort(mh.h, mh.n, sizeof *mh.h, cmp_u32);
    return mh;
}

static bool has_hash(const MatHashes *mh, u32 h) { return mh->n && bsearch(&h, mh->h, mh->n, sizeof *mh->h, cmp_u32); }

typedef struct VisCaps { u32 a, t, k, u, uv; } VisCaps;

// One MTA's tracks bound to the model's meshes and its drawn materials; the animation's index, -1 if it names none.
static s32 vis_add_anim(struct Sm4shVis *v, const Sm4shNud *nud, const MatHashes *mh, const Sm4shMta *mta, u8 *named, VisCaps *cp)
{
    u32 *cap_a = &cp->a, *cap_t = &cp->t, *cap_k = &cp->k;
    u32 first = v->ntrack, ufirst = v->nuv;
    for (u32 i = 0; i < mta->nuv; i++) {
        const Sm4shMtaUv *u = &mta->uv[i];
        if (!has_hash(mh, u->hash)) continue;
        if (v->nuv == cp->u) v->uv = realloc(v->uv, sizeof *v->uv * (cp->u = cp->u ? cp->u * 2 : 64));
        while (v->nuvv + u->nframes > cp->uv) v->uvv = realloc(v->uvv, sizeof *v->uvv * (cp->uv = cp->uv ? cp->uv * 2 : 1024));
        v->uv[v->nuv++] = (VisUv){ u->hash, u->nframes, v->nuvv };
        memcpy(v->uvv + v->nuvv, u->v, sizeof *v->uvv * u->nframes);
        v->nuvv += u->nframes;
    }
    for (u32 i = 0; i < mta->nvis; i++) {
        s32 mi = vis_mesh(nud, mta->vis[i].name);
        if (mi < 0) continue;
        named[mi] = 1;
        if (v->ntrack == *cap_t) v->track = realloc(v->track, sizeof *v->track * (*cap_t = *cap_t ? *cap_t * 2 : 256));
        while (v->nkey + mta->vis[i].nkeys > *cap_k) v->key = realloc(v->key, sizeof *v->key * (*cap_k = *cap_k ? *cap_k * 2 : 1024));
        v->track[v->ntrack++] = (VisTrack){ (u16)mi, (u16)mta->vis[i].nkeys, v->nkey };
        memcpy(v->key + v->nkey, mta->vis[i].key, sizeof *v->key * mta->vis[i].nkeys);
        v->nkey += mta->vis[i].nkeys;
    }
    if (v->ntrack == first && v->nuv == ufirst) return -1;
    if (v->nanim == *cap_a) v->anim = realloc(v->anim, sizeof *v->anim * (*cap_a = *cap_a ? *cap_a * 2 : 64));
    v->anim[v->nanim] = (VisAnim){ mta->frames, first, v->ntrack - first, ufirst, v->nuv - ufirst };
    return (s32)v->nanim++;
}

static void vis_apply(const struct Sm4shVis *v, s32 a, f32 frame, u8 *vis)
{
    if (a < 0) return;
    const VisAnim *an = &v->anim[a];
    for (u32 t = an->first; t < an->first + an->n; t++) {
        const VisTrack *tr = &v->track[t];
        const Sm4shMtaKey *k = v->key + tr->first;
        u32 i = 0;
        while (i + 1 < tr->nkeys && (f32)k[i + 1].frame <= frame) i++;
        vis[tr->mesh] = k[i].on;
    }
}

// The fighter's material_anime_*.pac sets (costume folder `dir`), each a default.mta and one MTA per
// animation ("Fit<Fighter>Body<Part><G><nn><Anim>.mta"), and its motion kinds' animations (motion.mtable,
// motion/body/main.pac). Meshes the MTAs name start from the defaults at frame 0 (hidden when no default
// names them); `base` gets the result.
static int cmp_pack_path(const void *a, const void *b) { return strcmp(a, b); }

static struct Sm4shVis *vis_load(Sm4shFs *fs, const char *fighter, const char *dir, const Sm4shNud *nud, u8 *base)
{
    char prefix[200];
    snprintf(prefix, sizeof prefix, "%s/material_anime_", dir);
    PacList pl = { 0 };
    sm4sh_fs_walk_prefix(fs, prefix, pac_walk, &pl);
    if (!pl.n) {
        free(pl.path);
        return NULL;
    }
    struct Sm4shVis *v = calloc(1, sizeof *v);
    u8 *named = calloc(nud->nmeshes ? nud->nmeshes : 1, 1);
    MatHashes mh = mat_hashes(nud);
    VisCaps caps = { 0 };
    u32 cap_r = 0;
    // each set's base pack before its "_lang" one ("face.pac" < "face_lang.pac")
    qsort(pl.path, pl.n, sizeof *pl.path, cmp_pack_path);
    char stem[VIS_SETS][192];
    for (u32 s = 0; s < pl.n; s++) {
        // "<set>_lang.pac" (claim sm4sh.model.mta-lang): the results screen's faces of the fighters who speak there (27:
        // Win1..3, their waits and variants; Captain Falcon's, Fox's, Link's and Wario's voice lines), only there. Its
        // MTAs replace <set>'s for the same animations.
        size_t pn = strlen(pl.path[s]);
        bool lang = pn >= 9 && !strcmp(pl.path[s] + pn - 9, "_lang.pac");
        size_t sl = pn - (lang ? 9 : 4);
        s32 set_at = -1;
        for (u32 k = 0; lang && k < v->nsets && set_at < 0; k++)
            if (strlen(stem[k]) == sl && !strncmp(stem[k], pl.path[s], sl)) set_at = (s32)k;
        if (set_at < 0 && v->nsets >= VIS_SETS) continue;
        u32 n = 0;
        u8 *d = sm4sh_fs_read(fs, pl.path[s], &n);
        Sm4shPack pk;
        if (!d || !sm4sh_pack_parse(d, n, &pk)) {
            free(d);
            continue;
        }
        u32 set = set_at >= 0 ? (u32)set_at : v->nsets++;
        if (set_at < 0) {
            v->def[set] = -1;
            snprintf(stem[set], sizeof stem[set], "%.*s", (int)sl, pl.path[s]);
        }
        for (u32 e = 0; e < pk.n; e++) {
            const char *nm = pk.e[e].name;
            size_t ln = strlen(nm);
            if (ln < 4 || strcasecmp(nm + ln - 4, ".mta")) continue;
            Sm4shMta mta;
            if (!sm4sh_mta_parse(pk.e[e].data, pk.e[e].size, &mta)) continue;
            s32 a = vis_add_anim(v, nud, &mh, &mta, named, &caps);
            sm4sh_mta_free(&mta);
            if (a < 0) continue;
            char anim[64];
            if (!strcasecmp(nm, "default.mta")) {
                if (!lang) v->def[set] = a;
                continue;
            }
            char as_omo[128];   // the same <G><nn><Anim> naming as the motions' .omo entries
            snprintf(as_omo, sizeof as_omo, "%.*s.omo", (int)(ln - 4), nm);
            if (!sm4sh_anim_name(as_omo, anim, sizeof anim)) continue;   // display.mta, default_temporarily.mta
            // (a taunt's other side: a set without "<Appeal..>R" shows its "<Appeal..>L" there, and the other way; Donkey Kong's face set
            // has AppealLwL and no AppealLwR, and the game's frames of his right-facing down taunt show LwL's Ouch face from its frame 15
            // (appeal_donkey 452 .. 492; ours kept FaceN, the 2026-12-28 playtest's "down taunt wrong"); claim sm4sh.model.mta-taunt-side)
            const size_t an = strlen(anim);
            const bool side = !strncasecmp(anim, "Appeal", 6) && an > 6 && (anim[an - 1] == 'L' || anim[an - 1] == 'R');
            for (int pass = 0; pass < (side ? 2 : 1); pass++) {
                if (pass) anim[an - 1] = anim[an - 1] == 'L' ? 'R' : 'L';
                const u32 crc = sm4sh_crc32_lower(anim);
                s32 r = -1;
                for (u32 k = 0; k < v->nrow && r < 0; k++)
                    if (v->row[k].crc == crc) r = (s32)k;
                if (r < 0) {
                    if (v->nrow == cap_r) v->row = realloc(v->row, sizeof *v->row * (cap_r = cap_r ? cap_r * 2 : 128));
                    r = (s32)v->nrow++;
                    v->row[r].crc = crc;
                    for (int k = 0; k < VIS_SETS; k++) v->row[r].anim[k] = -1, v->row[r].mirror[k] = false;
                }
                if (!pass) v->row[r].anim[set] = a, v->row[r].mirror[set] = false;   // (its own MTA wins over the other side's)
                else if (v->row[r].anim[set] < 0 || v->row[r].mirror[set]) v->row[r].anim[set] = a, v->row[r].mirror[set] = true;
            }
        }
        sm4sh_pack_free(&pk);
        free(d);
    }
    free(pl.path);
    // the costume's own model.mta, as one more set's default on the clock: its colour-UV tracks only (Bayonetta's: the strands' sheet
    // scrolled down its v over 30 frames on her hair-made suit's materials, hairanim2, a loop the game's draw log of gfx_s4fx_bayonetta_usmash
    // shows in their texture matrix; claim sm4sh.bayonetta.weave-suit). Its visibility tracks, if any, are left out
    if (v->nsets < VIS_SETS) {
        u32 n = 0;
        u8 *d = rd(fs, &n, "%s/model.mta", dir);
        Sm4shMta mta;
        if (d && sm4sh_mta_parse(d, n, &mta)) {
            const u32 nvis = mta.nvis;
            mta.nvis = 0;
            const s32 a = vis_add_anim(v, nud, &mh, &mta, named, &caps);
            mta.nvis = nvis;
            sm4sh_mta_free(&mta);
            if (a >= 0) {
                const u32 set = v->nsets++;
                v->def[set] = a;
                snprintf(stem[set], sizeof stem[set], "%s/model.mta", dir);
            }
        }
        free(d);
    }
    if (v->row) qsort(v->row, v->nrow, sizeof *v->row, cmp_row);
    // motion kind -> its animation's row
    u32 mn = 0, pn = 0;
    // (a part with a body of its own, Rosalina's Luma "rosetta/tico": its weapon folder's motion table and its own pack)
    const char *part = strchr(fighter, '/');
    u8 *mt, *pac;
    if (part) {
        mt = rd(fs, &mn, "fighter/%.*s/script/animcmd/weapon/%s/motion.mtable", (int)(part - fighter), fighter, part + 1);
        pac = rd(fs, &pn, "fighter/%.*s/motion/%s/main.pac", (int)(part - fighter), fighter, part + 1);
    } else {
        mt = rd(fs, &mn, "fighter/%s/script/animcmd/body/motion.mtable", fighter);
        pac = rd(fs, &pn, "fighter/%s/motion/body/main.pac", fighter);
    }
    Sm4shPack mp;
    if (mt && pac && sm4sh_pack_parse(pac, pn, &mp)) {
        Sm4shMotionSet ms;
        sm4sh_motions_build(&ms, mt, mn, &mp, NULL, 0);
        v->nkinds = ms.n;
        v->kind_row = malloc(sizeof *v->kind_row * (ms.n ? ms.n : 1));
        for (u32 k = 0; k < ms.n; k++) v->kind_row[k] = ms.m[k].anim[0] ? vis_row_find(v, sm4sh_crc32_lower(ms.m[k].anim)) : -1;
        sm4sh_motions_free(&ms);
        sm4sh_pack_free(&mp);
    }
    free(mt);
    free(pac);
    for (u32 i = 0; i < nud->nmeshes; i++)
        if (named[i]) base[i] = 0;
    for (u32 s = 0; s < v->nsets; s++) vis_apply(v, v->def[s], 0.0F, base);
    free(named);
    free(mh.h);
    return v;
}

// An article's material animations: its costume folder's loose material_anime/*.mta, one per animation of its motion pack
// ("Fit<Fighter><Article>MainJ00Entry.mta": Dr. Mario's capsule block clearing its rows of capsules through the entrance), as one set with
// no default and no motion kinds; a row by the animation's name (sm4sh_model_vis_crc). Claim sm4sh.entry.weapon-visibility.
static void mta_walk(const char *path, u32 size, u32 flags, void *user)
{
    (void)size, (void)flags;
    PacList *l = user;
    size_t n = strlen(path);
    if (n < 4 || strcasecmp(path + n - 4, ".mta") || l->n >= 64) return;
    if (l->n == l->cap) l->path = realloc(l->path, sizeof *l->path * (l->cap = l->cap ? l->cap * 2 : 4));
    snprintf(l->path[l->n++], sizeof l->path[0], "%s", path);
}

static struct Sm4shVis *vis_load_article(Sm4shFs *fs, const char *dir, const Sm4shNud *nud, u8 *base)
{
    char prefix[200];
    snprintf(prefix, sizeof prefix, "%s/material_anime/", dir);
    PacList pl = { 0 };
    sm4sh_fs_walk_prefix(fs, prefix, mta_walk, &pl);
    if (!pl.n) {
        free(pl.path);
        return NULL;
    }
    struct Sm4shVis *v = calloc(1, sizeof *v);
    u8 *named = calloc(nud->nmeshes ? nud->nmeshes : 1, 1);
    MatHashes mh = mat_hashes(nud);
    VisCaps caps = { 0 };
    u32 cap_r = 0;
    v->nsets = 1;
    v->def[0] = -1;
    for (u32 i = 0; i < pl.n; i++) {
        u32 n = 0;
        u8 *d = sm4sh_fs_read(fs, pl.path[i], &n);
        Sm4shMta mta;
        if (!d || !sm4sh_mta_parse(d, n, &mta)) {
            free(d);
            continue;
        }
        const s32 a = vis_add_anim(v, nud, &mh, &mta, named, &caps);
        sm4sh_mta_free(&mta);
        free(d);
        const char *nm = strrchr(pl.path[i], '/') ? strrchr(pl.path[i], '/') + 1 : pl.path[i];
        char as_omo[128], anim[64];
        snprintf(as_omo, sizeof as_omo, "%.*s.omo", (int)(strlen(nm) - 4), nm);
        if (a < 0 || !sm4sh_anim_name(as_omo, anim, sizeof anim)) continue;
        if (v->nrow == cap_r) v->row = realloc(v->row, sizeof *v->row * (cap_r = cap_r ? cap_r * 2 : 8));
        VisRow *r = &v->row[v->nrow++];
        r->crc = sm4sh_crc32_lower(anim);
        for (int k = 0; k < VIS_SETS; k++) r->anim[k] = -1;
        r->anim[0] = a;
    }
    free(pl.path);
    if (v->row) qsort(v->row, v->nrow, sizeof *v->row, cmp_row);
    // (the meshes the animations name are theirs; the rest keep their names' defaults)
    (void)base;
    free(named);
    free(mh.h);
    return v;
}

s32 sm4sh_model_vis_crc(const Sm4shFighterModel *m, u32 crc) { return m->vis ? vis_row_find(m->vis, crc) : -1; }

static void vis_free(struct Sm4shVis *v)
{
    if (!v) return;
    free(v->anim), free(v->track), free(v->key), free(v->row), free(v->kind_row), free(v->uv), free(v->uvv);
    free(v);
}

s32 sm4sh_model_vis_anim(const Sm4shFighterModel *m, const char *anim)
{
    return m->vis && anim && *anim ? vis_row_find(m->vis, sm4sh_crc32_lower(anim)) : -1;
}

s32 sm4sh_model_vis_motion(const Sm4shFighterModel *m, s32 kind)
{
    const struct Sm4shVis *v = m->vis;
    return v && kind >= 0 && (u32)kind < v->nkinds ? v->kind_row[kind] : -1;
}

u32 sm4sh_model_groups_at(const Sm4shFighterModel *m, s32 row, f32 frame, f32 clock, u32 *groups)
{
    return sm4sh_model_groups_force(m, row, frame, clock, NULL, groups);
}

u32 sm4sh_model_groups_force(const Sm4shFighterModel *m, s32 row, f32 frame, f32 clock, const u8 *force, u32 *groups)
{
    const struct Sm4shVis *v = m->vis;
    u8 buf[512];
    u8 *vis = m->nmeshes <= sizeof buf ? buf : malloc(m->nmeshes);
    for (u32 i = 0; i < m->nmeshes; i++) vis[i] = m->mesh[i].visible;
    // each set: the motion's own MTA at the motion's frame, else its default (a looping one, the blink
    // cycle, on the free-running clock)
    for (u32 s = 0; v && s < v->nsets; s++) {
        s32 a = row >= 0 && (u32)row < v->nrow ? v->row[row].anim[s] : -1;
        if (a >= 0) {
            vis_apply(v, a, frame, vis);
        } else if (v->def[s] >= 0) {
            u32 len = v->anim[v->def[s]].frames;
            f32 t = len > 2 && clock > 0.0F ? clock - (f32)len * (f32)(s32)(clock / (f32)len) : 0.0F;
            vis_apply(v, v->def[s], t, vis);
        }
    }
    // The closed eyelids (the "Blink" mesh) lie behind the eye's bulge, which the eyelid animations leave
    // shown: the eye is hidden while they show (claim sm4sh.model.mta-visibility)
    // the caller's own choices last (the expression script's Model_Changer props: 1 shown, 2 hidden)
    for (u32 i = 0; force && i < m->nmeshes; i++)
        if (force[i]) vis[i] = force[i] == 1;
    // (a lid hides its own character's eye only: Duck Hunt's duck and dog blink on their own cycles, and the duck's blink hid the dog's eyes)
    for (u32 l = 0; l < m->nmeshes; l++)
        if (vis[l] && m->mesh[l].lid)
            for (u32 i = 0; i < m->nmeshes; i++)
                if (m->mesh[i].eye && m->mesh[i].eye == m->mesh[l].lid) vis[i] = 0;
    u32 n = 0;
    for (u32 i = 0; i < m->nmeshes; i++)
        if (vis[i])
            for (u32 g = 0; g < m->mesh[i].ngroups; g++) groups[n++] = m->mesh[i].first_group + g;
    if (vis != buf) free(vis);
    return n;
}

u32 sm4sh_model_groups(const Sm4shFighterModel *m, u32 *groups) { return sm4sh_model_groups_at(m, -1, 0.0F, 0.0F, groups); }

u32 sm4sh_model_uv_at(const Sm4shFighterModel *m, s32 row, f32 frame, f32 clock, f32 (*out)[6])
{
    const struct Sm4shVis *v = m->vis;
    f32 uv[64][4];
    u32 n = m->nuvdraw < 64 ? m->nuvdraw : 64;
    for (u32 i = 0; i < n; i++) memcpy(uv[i], m->uvdraw[i].base, sizeof uv[i]);
    // as the visibility: each set's own MTA for the motion at its frame, else its default on the clock
    for (u32 s = 0; v && n && s < v->nsets; s++) {
        s32 a = row >= 0 && (u32)row < v->nrow ? v->row[row].anim[s] : -1;
        f32 t = frame;
        if (a < 0 && (a = v->def[s]) >= 0) {
            u32 len = v->anim[a].frames;
            t = len > 2 && clock > 0.0F ? clock - (f32)len * (f32)(s32)(clock / (f32)len) : 0.0F;
        }
        if (a < 0) continue;
        const VisAnim *an = &v->anim[a];
        for (u32 k = an->ufirst; k < an->ufirst + an->un; k++) {
            const VisUv *u = &v->uv[k];
            // the frames' values, linear between them (the last held)
            f32 f = t < 0.0F ? 0.0F : t > (f32)(u->nframes - 1) ? (f32)(u->nframes - 1) : t;
            u32 f0 = (u32)f, f1 = f0 + 1 < u->nframes ? f0 + 1 : f0;
            f32 w = f - (f32)f0;
            const f32 *a0 = v->uvv[u->first + f0], *a1 = v->uvv[u->first + f1];
            for (u32 i = 0; i < n; i++)
                if (m->uvdraw[i].hash == u->hash)
                    for (int c = 0; c < 4; c++) uv[i][c] = a0[c] + (a1[c] - a0[c]) * w;
        }
    }
    // NU_colorSamplerUV (scale u, v, offset u, v) as RmDraw.texmtx: s = su u + ou, t = sv v + ov
    for (u32 i = 0; i < n; i++) {
        out[i][0] = uv[i][0], out[i][1] = 0.0F, out[i][2] = uv[i][2];
        out[i][3] = 0.0F, out[i][4] = uv[i][1], out[i][5] = uv[i][3];
    }
    return n;
}

void sm4sh_model_palette(const Sm4shFighterModel *m, const RmMtx34 *world, Mat43 *pal)
{
    if (!m->ncon) {
        rm_skin_palette(&m->skin, world, pal);
        return;
    }
    // the helper bones' constraints on a copy of the pose (on the stack: a call a fighter a frame; Smash 4's
    // skeletons stay well under 512 bones, a bigger one takes the heap)
    RmMtx34 stack[512];
    RmMtx34 *cw = m->nbones <= 512 ? stack : malloc(sizeof *cw * m->nbones);
    if (!cw) return;
    memcpy(cw, world, sizeof *cw * m->nbones);
    rm_constraints_apply(m->con, m->ncon, m->parent, m->nbones, cw);
    rm_skin_palette(&m->skin, cw, pal);
    if (cw != stack) free(cw);
}

void sm4sh_model_group_palette(const Sm4shFighterModel *m, u32 g, const Mat43 *pal, Mat43 *local)
{
    const Sm4shPaletteGroup *gr = &m->group[g];
    for (u32 k = 0; k < gr->n; k++) local[k] = pal[m->group_slot[gr->first + k]];
}

s32 sm4sh_model_bone(const Sm4shFighterModel *m, const char *name)
{
    for (u32 i = 0; i < m->nbones; i++)
        if (!strcmp(m->bone_name[i], name)) return (s32)i;
    return -1;
}

// --- materials ---

// The NUD blend factors (claim sm4sh.model.material, approximated): 0 none, 1 source alpha, 2 one;
// destination 1 inverse source alpha, 2 one, 3 inverse source colour...
static u8 blend_src(u16 f) { return f == 2 ? RM_BF_ONE : f == 0 ? RM_BF_ONE : RM_BF_SRC_ALPHA; }
static u8 blend_dst(u16 f) { return f == 2 ? RM_BF_ONE : f == 3 ? RM_BF_INV_SRC_COLOR : RM_BF_INV_SRC_ALPHA; }

typedef struct TexCache {
    const Sm4shNut *nut;
    u32 fail;
} TexCache;

static s32 texture_of(RmModel *rm, const Sm4shNut *nut, u32 hash, Sm4shModelStats *st)
{
    u32 key = rm_hash(0x811C9DC5u, &hash, 4);
    s32 have = rm_find_texture(rm, key);
    if (have >= 0) return have;
    s32 i = sm4sh_nut_find(nut, hash);
    if (i < 0) return -1;
    u32 nl = 1;
    u8 *rgba = sm4sh_nut_decode_chain(nut, (u32)i, SM_ENV_ONCE("SM_NO_MIPS") ? 1 : 16, &nl);
    if (!rgba) {
        st->tex_fail++;
        return -1;
    }
    st->textures++;
    return rm_add_texture_levels(rm, key, nut->tex[i].surf.width, nut->tex[i].surf.height, nl, rgba);
}

// True for a map whose every texel (level 0) has the same dark colour.
static bool flat_dark_map(const RmTexture *t)
{
    const u8 *p = t->rgba;
    if (!p || !t->w || !t->h) return false;
    const size_t n = (size_t)t->w * t->h;
    for (size_t k = 0; k < n; k++, p += 4) {
        if (p[0] > 0x28 || p[1] > 0x28 || p[2] > 0x28) return false;
        if (abs(p[0] - t->rgba[0]) > 2 || abs(p[1] - t->rgba[1]) > 2 || abs(p[2] - t->rgba[2]) > 2) return false;
    }
    return true;
}

static u8 wrap_of(u8 w) { return w == 2 ? RM_WRAP_MIRROR : w == 3 ? RM_WRAP_CLAMP : RM_WRAP_REPEAT; }

// A map's minification across its texture's mip chain from the NUD material's texture entry (claim sm4sh.model.tex-filter): min
// filter 0 linear-mipmap-linear, 1 nearest, 2 linear, 3 nearest-mipmap-linear; mip detail 1 and 2 one level, 3 and 4 the levels
// without blending between them, 5 and 6 with (4 and 6 anisotropic).
static void nud_mip(RmDraw *d, int k, const Sm4shNudTex *t)
{
    static int off = -1;
    if (off < 0) off = SM_ENV_ONCE("SM_NO_MIPS") ? 1 : 0;
    if (SM_ENV_ONCE("SM4SH_MIPLOG")) fprintf(stderr, "NUDMIP min %u mag %u detail %u\n", t->min_filter, t->mag_filter, t->mip_detail);
    d->mip[k] = RM_MIP_NONE;
    if (off || t->min_filter == 1 || t->min_filter == 2 || t->mip_detail <= 2) return;
    d->mip[k] = t->mip_detail >= 5 ? RM_MIP_LINEAR : RM_MIP_NEAREST;
    if (t->mip_detail == 4 || t->mip_detail == 6) d->mip[k] |= (u8)(2 << 4);   // (anisotropic: its sample count is not in the entry; 4)
}

// Whether RGBA pixels look like a tangent-space normal map: blue-dominant (z up) with red and green
// around the middle, sampled over a grid (claim sm4sh.model.normal-map: the material flags' texture order
// isn't read, so the maps are told apart by their content).
static bool looks_normal(const u8 *rgba, u32 w, u32 h)
{
    u32 n = 0;
    f32 r = 0, g = 0, b = 0;
    for (u32 y = 0; y < h; y += (h + 15) / 16)
        for (u32 i = 0; i < w; i += (w + 15) / 16) {
            const u8 *p = rgba + 4 * ((size_t)y * w + i);
            r += p[0], g += p[1], b += p[2];
            n++;
        }
    if (!n) return false;
    r /= (f32)n * 255.0F, g /= (f32)n * 255.0F, b /= (f32)n * 255.0F;
    return b > 0.7F && r > 0.35F && r < 0.65F && g > 0.35F && g < 0.65F;
}

// The material's normal map among texture `hash`es past the diffuse: the texture if it looks like one
// (added to the model), else -1 (nothing added).
static s32 normal_map_of(RmModel *rm, const Sm4shNut *nut, u32 hash, Sm4shModelStats *st)
{
    u32 key = rm_hash(0x811C9DC5u, &hash, 4);
    s32 have = rm_find_texture(rm, key);
    if (have >= 0) return looks_normal(rm->t[have].rgba, rm->t[have].w, rm->t[have].h) ? have : -1;
    s32 i = sm4sh_nut_find(nut, hash);
    if (i < 0) return -1;
    u32 nl = 1;
    u8 *rgba = sm4sh_nut_decode_chain(nut, (u32)i, SM_ENV_ONCE("SM_NO_MIPS") ? 1 : 16, &nl);
    if (!rgba) return -1;
    u32 w = nut->tex[i].surf.width, h = nut->tex[i].surf.height;
    if (!looks_normal(rgba, w, h)) {
        free(rgba);
        return -1;
    }
    st->textures++;
    return rm_add_texture_levels(rm, key, (u16)w, (u16)h, nl, rgba);
}

static f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }

// RM_PIXEL with the game's own fighter light (RmDraw.s4, mesh_gl.c s4_light; claim sm4sh.model.shader, read off the
// game's pixel shaders texas_cross.82/.63/.75 as Cemu dumps them): the textures the shader samples (si), the soft
// lighting, the diffuse ramp, the Blinn-Phong highlight (NU_specularColor, exponent NU_specularParams.y), the fresnel
// (NU_fresnelColor, NU_fresnelParams.x) and the occlusion (the normal map's alpha over NU_aoMinGain).
static void material_s4(RmModel *rm, RmDraw *d, const Sm4shNudMat *m, const Sm4shNut *nut, Sm4shModelStats *st,
                        const Sm4shShaderInfo *si)
{
    d->s4 = RM_S4 | (si->lit ? 0 : RM_S4_UNLIT);
    const Sm4shNudProp *rc = si->refl ? sm4sh_nud_prop(m, "NU_reflectionColor") : NULL;
    if (rc && rc->n >= 3 && (rc->v[0] > 0.0F || rc->v[1] > 0.0F || rc->v[2] > 0.0F)) {
        d->s4 |= RM_S4_REFL;
        for (int k = 0; k < 4; k++) d->prim[k] = (u8)(clampf(k < (s32)rc->n ? rc->v[k] * 0.25F : 0.0F, 0.0F, 1.0F) * 255.0F + 0.5F);
    }
    if (si->normal >= 0 && (u32)si->normal < m->ntex && (m->tex[si->normal].hash >> 24) != 0x10)
        d->nrm_tex = texture_of(rm, nut, m->tex[si->normal].hash, st);
    if (si->ramp >= 0 && (u32)si->ramp < m->ntex) {
        d->prm_tex = texture_of(rm, nut, m->tex[si->ramp].hash, st);
        if (d->prm_tex >= 0) d->s4 |= RM_S4_RAMP;
    }
    const Sm4shNudProp *sc = sm4sh_nud_prop(m, "NU_specularColor"), *sp = sm4sh_nud_prop(m, "NU_specularParams");
    d->pbr[0] = sp && sp->n >= 2 ? clampf(sp->v[1], 0.0F, 512.0F) : 0.0F;
    d->pbr[1] = 0.0F, d->pbr[2] = 0.0F;
    memset(d->env, 0, sizeof d->env);
    // The hair programs (colour gain / offset) carry no NU_specularParams: their highlight is not the Blinn lobe, and its exponent 0
    // would lay the full specular colour over every pixel (the strands washed out to white). No highlight for them (claim sm4sh.model.hair-tint).
    if (sc && sc->n >= 4 && !(si->cgain && !sp)) {
        for (int k = 0; k < 3; k++) d->env[k] = (u8)(clampf(sc->v[k] * 0.5F, 0.0F, 1.0F) * 255.0F + 0.5F);
        d->pbr[2] = clampf(sc->v[3], -8.0F, 8.0F);
    }
    if (si->soft) {   // the shader reads NU_softLightingParams: x the shadow side's saturation, y its darkening, z the smoothing
        const Sm4shNudProp *sl = sm4sh_nud_prop(m, "NU_softLightingParams");
        d->s4 |= RM_S4_SOFT;
        d->sss[0] = sl && sl->n >= 1 ? sl->v[0] : 0.0F;
        d->sss[1] = sl && sl->n >= 2 ? sl->v[1] : 0.0F;
        d->sss[2] = sl && sl->n >= 3 ? sl->v[2] : 0.0F;
        d->sss[3] = 0.0F;
    }
    const Sm4shNudProp *ag = sm4sh_nud_prop(m, "NU_aoMinGain");
    if (d->nrm_tex >= 0) {   // the occlusion (the normal map's alpha) lifted by NU_aoMinGain: rgb packed in pbr[3], w in pbr[1]
        u32 pk = 0;
        for (int k = 0; k < 3; k++) pk = pk << 8 | (u32)(clampf(ag && ag->n > (u32)k ? ag->v[k] : 0.0F, 0.0F, 1.0F) * 255.0F + 0.5F);
        d->pbr[3] = (f32)pk + 1.0F;
        d->pbr[1] = ag && ag->n >= 4 ? clampf(ag->v[3], 0.0F, 1.0F) : 0.0F;
    }
    const Sm4shNudProp *fc = sm4sh_nud_prop(m, "NU_fresnelColor"), *fp = sm4sh_nud_prop(m, "NU_fresnelParams");
    if (fc && fc->n >= 3 && (fc->v[0] > 0.0F || fc->v[1] > 0.0F || fc->v[2] > 0.0F)) {
        f32 x = fp && fp->n >= 1 ? fp->v[0] : 0.0F;
        d->fres_pow = (u8)(clampf(x, 0.0625F, 15.9F) * 16.0F + 0.5F);
        d->rim[0] = fc->v[0], d->rim[1] = fc->v[1], d->rim[2] = fc->v[2];
        d->rim[3] = fc->n >= 4 ? clampf(fc->v[3], 0.0F, 8.0F) * 0.15F : 0.0F;   // (the colour tint's amount x 0.15)
    }
}

// Bayonetta's suit (body_anim, the mesh her smash attacks show: claim sm4sh.bayonetta.weave-suit). The game's program for its body material
// (NU_alphaBlendParams (1, s, 12, 0.5), s the suit's share as 2 x share - 1: 1 at rest, -1 bare) mixes the skin's colour map (colorSampler, the
// first UV set) toward the suit's (color2Sampler, the second) by clamp(colorSampler's alpha read on the second UV set + s) x color2Sampler's
// alpha (the draw log of gfx_s4fx_bayonetta_usmash, program ef8155fa71eef390); its strands' layer (NU_alphaBlendParams (0, 1, ..)) fades
// with the share. Built as stages whose constant alpha is the share (sm4sh_model_weave_k sets it each frame); the stage it is in, or -1.
static s32 weave_stages(RmDraw *d, const Sm4shNudMesh *me, const Sm4shNudPoly *p)
{
    if (!p->nmat || strncasecmp(me->name, "body_anim", 9)) return -1;
    const Sm4shNudMat *m = &p->mat[0];
    const Sm4shNudProp *ab = sm4sh_nud_prop(m, "NU_alphaBlendParams");
    if (!ab || ab->n < 2 || ab->v[1] == 0.0F || d->tex[0] < 0) return -1;
    if (ab->v[0] == 0.0F) {   // the strands' layer: its alpha x the share
        if (d->nstages < 1 || d->nstages >= RM_STAGES) return -1;
        const u8 prev = (u8)(d->nstages - 1);
        RmStage *g = &d->stage[d->nstages];
        memset(g, 0, sizeof *g);
        g->cin[0] = g->cin[1] = g->cin[2] = RM_IN_ZERO, g->cin[3] = (u8)(RM_IN_STAGEC + prev);
        g->ain[0] = RM_IN_ZERO, g->ain[1] = (u8)(RM_IN_STAGEA + prev), g->ain[2] = RM_IN_KA, g->ain[3] = RM_IN_ZERO;
        g->cclamp = g->aclamp = 1, g->map = -1;
        memset(g->k, 255, sizeof g->k);
        return d->nstages++;
    }
    if (m->ntex < 2 || (m->tex[1].hash >> 24) == 0x10) return -1;
    if (d->tex[1] < 0) return -1;   // (the suit's map: the material's color2Sampler, set by material_draw on the second UV set)
    d->tex[2] = d->tex[0], d->texgen[2] = RM_TG_UV1, d->wrap[2][0] = d->wrap[0][0], d->wrap[2][1] = d->wrap[0][1];
    d->texmtx[2][0] = d->texmtx[2][4] = 1.0F;
    d->texgen[1] = RM_TG_UV1;
    RmStage *s0 = &d->stage[0], *s1 = &d->stage[1], *s2 = &d->stage[2], *s3 = &d->stage[3];
    memset(s0, 0, sizeof *s0 * 4);
    // 0: the mask, colorSampler's alpha on the second set, + 2 x share - 1 ((d + b/2 - 1/2) x 2 with d the share)
    s0->cin[0] = s0->cin[1] = s0->cin[2] = s0->cin[3] = RM_IN_ZERO;
    s0->ain[0] = RM_IN_ZERO, s0->ain[1] = RM_IN_TEXA, s0->ain[2] = RM_IN_HALF, s0->ain[3] = RM_IN_KA;
    s0->abias = RM_BIAS_MHALF, s0->ascale = RM_SCALE_2, s0->map = 2;
    memset(s0->k, 255, sizeof s0->k);
    // 1: the suit's colour, its weight the mask x its alpha
    s1->cin[0] = s1->cin[1] = s1->cin[2] = RM_IN_ZERO, s1->cin[3] = RM_IN_TEXC;
    s1->ain[0] = RM_IN_ZERO, s1->ain[1] = RM_IN_STAGEA + 0, s1->ain[2] = RM_IN_TEXA, s1->ain[3] = RM_IN_ZERO;
    s1->map = 1;
    // 2: the skin's colour toward the suit's by the weight
    s2->cin[0] = RM_IN_TEXC, s2->cin[1] = RM_IN_STAGEC + 1, s2->cin[2] = RM_IN_STAGEA + 1, s2->cin[3] = RM_IN_ZERO;
    s2->ain[0] = s2->ain[1] = s2->ain[2] = RM_IN_ZERO, s2->ain[3] = RM_IN_TEXA;
    s2->map = 0;
    // 3: x channel 0, as the plain draw
    s3->cin[0] = RM_IN_ZERO, s3->cin[1] = RM_IN_RAS0C, s3->cin[2] = RM_IN_STAGEC + 2, s3->cin[3] = RM_IN_ZERO;
    s3->ain[0] = RM_IN_ZERO, s3->ain[1] = RM_IN_RAS0A, s3->ain[2] = RM_IN_STAGEA + 2, s3->ain[3] = RM_IN_ZERO;
    s3->map = -1;
    for (int k = 0; k < 4; k++) d->stage[k].cclamp = d->stage[k].aclamp = 1;
    d->nstages = 4;
    return 0;
}

// db: the game's shader table (fighters; NULL keeps the heuristics and the generic RM_PIXEL light: the stages)
static void material_draw(RmModel *rm, RmDraw *d, const Sm4shNudPoly *p, const Sm4shNut *nut, Sm4shModelStats *st,
                          const Sm4shShaderDb *db)
{
    memset(d, 0, sizeof *d);
    for (int k = 0; k < RM_MAPS; k++) {
        d->tex[k] = -1;
        d->texmtx[k][0] = d->texmtx[k][4] = 1.0F;
    }
    d->flags = RM_STAGED | RM_ZTEST | RM_ZWRITE;
    d->chan = RM_CHAN_LIT_VTX;
    d->amb[0] = d->amb[1] = d->amb[2] = d->amb[3] = 255;
    // stage 0: diffuse texture x channel 0 (colour and alpha)
    RmStage *s = &d->stage[0];
    s->cin[0] = RM_IN_ZERO, s->cin[1] = RM_IN_RAS0C, s->cin[2] = RM_IN_TEXC, s->cin[3] = RM_IN_ZERO;
    s->ain[0] = RM_IN_ZERO, s->ain[1] = RM_IN_RAS0A, s->ain[2] = RM_IN_TEXA, s->ain[3] = RM_IN_ZERO;
    s->cclamp = s->aclamp = 1;
    s->map = 0;
    d->nstages = 1;
    if (!p->nmat) return;
    const Sm4shNudMat *m = &p->mat[0];
    st->mats++;
    const Sm4shShaderInfo *si = shader_info(db, m->flags);
    if (m->cull == 0x405) d->flags |= RM_CULL_BACK;
    else if (m->cull == 0x404) d->flags |= RM_CULL_FRONT;
    if (m->dst_factor != 0 || m->src_factor > 2) {
        d->flags |= RM_BLEND;
        d->blend_src = blend_src(m->src_factor);
        d->blend_dst = blend_dst(m->dst_factor);
        d->layer = 1;
        st->blend++;
    }
    if (m->alpha_test) {
        d->flags |= RM_ALPHA_TEST;
        d->alpha_ref = (f32)m->alpha_ref / 255.0F;
        st->alpha_test++;
    }
    // A material of a weapon's own look (Pit's arrow, 0xB0201000: one map, blended, no map flag at all): its one texture is the colour map
    // (claim sm4sh.model.flagless-map); without, the arrow stood as a white slab.
    const bool flagless = !(m->flags & 0xFFu) && m->ntex == 1 && (m->flags & 0xFFFF0000u) == 0xB0200000u && d->flags & RM_BLEND;
    if (((m->flags & 1) || flagless) && m->ntex) {
        const Sm4shNudTex *t = &m->tex[0];
        d->tex[0] = texture_of(rm, nut, t->hash, st);
        d->wrap[0][0] = wrap_of(t->wrap_s);
        d->wrap[0][1] = wrap_of(t->wrap_t);
        nud_mip(d, 0, t);
        const Sm4shNudProp *uv = sm4sh_nud_prop(m, "NU_colorSamplerUV");
        if (uv && uv->n >= 4) {
            d->texmtx[0][0] = uv->v[0], d->texmtx[0][2] = uv->v[2];
            d->texmtx[0][4] = uv->v[1], d->texmtx[0][5] = uv->v[3];
        }
        // A second diffuse layer (claim sm4sh.model.material): a texture more than the flags' maps
        // account for (diffuse 1, normal 2, ramp/cube 4, stage map 8, sphere 0x10, dummy ramp 0x20),
        // after the diffuse (and sphere) map, from the model's own set. The eyes use it: the iris
        // (diffuse, with alpha) over the eye white and skin (second layer, second UV set).
        u32 expect = 0;
        for (u32 b = 0; b < 6; b++) expect += (m->flags >> b) & 1;
        u32 at = (m->flags & 0x10) ? 2 : 1;
        bool layer2 = m->ntex > expect;
        if (si) layer2 = si->color2 >= 0, at = si->color2 >= 0 ? (u32)si->color2 : 0;   // the shader's color2Sampler
        if (layer2 && at < m->ntex && (m->tex[at].hash >> 24) != 0x10) {
            const Sm4shNudTex *t2 = &m->tex[at];
            d->tex[1] = texture_of(rm, nut, t2->hash, st);
            if (d->tex[1] >= 0) {
                d->wrap[1][0] = wrap_of(t2->wrap_s);
                d->wrap[1][1] = wrap_of(t2->wrap_t);
                nud_mip(d, 1, t2);
                d->texgen[1] = (p->uvtype >> 4) >= 2 ? RM_TG_UV1 : RM_TG_UV0;
                st->diffuse2++;
                // stage 0: the second layer; stage 1: the diffuse over it by its alpha; stage 2: x channel 0
                RmStage *s0 = &d->stage[0], *s1 = &d->stage[1], *s2 = &d->stage[2];
                memset(s0, 0, sizeof *s0 * 3);
                s0->cin[0] = s0->cin[1] = s0->cin[2] = RM_IN_ZERO, s0->cin[3] = RM_IN_TEXC;
                s0->ain[0] = s0->ain[1] = s0->ain[2] = RM_IN_ZERO, s0->ain[3] = RM_IN_TEXA;
                s0->map = 1;
                s1->cin[0] = RM_IN_STAGEC + 0, s1->cin[1] = RM_IN_TEXC, s1->cin[2] = RM_IN_TEXA, s1->cin[3] = RM_IN_ZERO;
                s1->ain[0] = s1->ain[1] = s1->ain[2] = RM_IN_ZERO, s1->ain[3] = RM_IN_STAGEA + 0;
                s1->map = 0;
                s2->cin[0] = RM_IN_ZERO, s2->cin[1] = RM_IN_RAS0C, s2->cin[2] = RM_IN_STAGEC + 1, s2->cin[3] = RM_IN_ZERO;
                s2->ain[0] = RM_IN_ZERO, s2->ain[1] = RM_IN_RAS0A, s2->ain[2] = RM_IN_STAGEA + 1, s2->ain[3] = RM_IN_ZERO;
                s2->map = -1;
                for (int k = 0; k < 3; k++) d->stage[k].cclamp = d->stage[k].aclamp = 1;
                d->nstages = 3;
            }
        }
    }
    // The hair's tint (Zero Suit Samus's ponytail, shaders 9c61xxxx / fc4xxxxx: the program reads NU_colorGain and NU_colorOffset): the colour map x
    // gain + offset, then the vertex colour. The map is a grey mask of the strands; without the tint her hair rendered near white.
    // (claim sm4sh.model.color-gain; the same stages the plain draw has, so the lighting after them is unchanged.) A draw that already
    // built a second layer (the eyes' stages) keeps its own.
    // The hair programs with a second sampler (Bayonetta's, fc42xxxx: the strand sheet in colorSampler, a highlight ramp in color2Sampler) are not
    // the eyes' two-layer blend: the sheet's colour is a tinted strand mask (green in her case), read by its green channel as the strand shading,
    // and the ramp is the highlight, not drawn here.
    const bool hair2 = si && si->cgain && d->nstages == 3 && d->tex[1] >= 0;
    if (hair2) d->tex[1] = -1, d->nstages = 1, st->diffuse2--;
    if (si && si->cgain && d->tex[0] >= 0 && d->nstages == 1) {
        const Sm4shNudProp *cg = sm4sh_nud_prop(m, "NU_colorGain"), *co = sm4sh_nud_prop(m, "NU_colorOffset");
        if (cg && cg->n >= 3) {
            RmStage *s0 = &d->stage[0], *s1 = &d->stage[1], *s2 = &d->stage[2];
            memset(s0, 0, sizeof *s0 * 3);
            s0->cin[0] = RM_IN_ZERO, s0->cin[1] = RM_IN_TEXC, s0->cin[2] = RM_IN_KC, s0->cin[3] = RM_IN_ZERO;   // map x gain
            s0->ain[0] = s0->ain[1] = s0->ain[2] = RM_IN_ZERO, s0->ain[3] = RM_IN_TEXA;
            s0->map = 0;
            if (hair2) s0->tswap = RM_SWAP(1, 1, 1, 3);
            for (int k = 0; k < 3; k++) s0->k[k] = (u8)(clampf(cg->v[k] * (hair2 ? 0.3F : 1.0F), 0.0F, 1.0F) * 255.0F + 0.5F);   // (the mask's strands stand for shading only: x 0.3, her hair is black)
            s1->cin[0] = RM_IN_ZERO, s1->cin[1] = RM_IN_STAGEC + 0, s1->cin[2] = RM_IN_ONE, s1->cin[3] = RM_IN_KC;   // + offset
            s1->ain[0] = s1->ain[1] = s1->ain[2] = RM_IN_ZERO, s1->ain[3] = RM_IN_STAGEA + 0;
            s1->map = -1;
            for (int k = 0; k < 3; k++) s1->k[k] = (u8)(clampf(co && co->n > (u32)k ? co->v[k] : 0.0F, 0.0F, 1.0F) * 255.0F + 0.5F);
            s2->cin[0] = RM_IN_ZERO, s2->cin[1] = RM_IN_RAS0C, s2->cin[2] = RM_IN_STAGEC + 1, s2->cin[3] = RM_IN_ZERO;   // x the vertex colour
            s2->ain[0] = RM_IN_ZERO, s2->ain[1] = RM_IN_RAS0A, s2->ain[2] = RM_IN_STAGEA + 1, s2->ain[3] = RM_IN_ZERO;
            s2->map = -1;
            for (int k = 0; k < 3; k++) d->stage[k].cclamp = d->stage[k].aclamp = 1;
            d->nstages = 3;
        }
    }
    if (d->tex[0] < 0) st->no_diffuse++;
    // Lit per pixel (RM_PIXEL): the normal map among the material's other textures, the specular from
    // NU_specularColor (rgb x w) and NU_specularParams.x (the exponent, as a roughness), the rim from
    // NU_fresnelColor (rgb x w); an approximation of the game's shaders (claim sm4sh.model.shading)
    d->flags |= RM_PIXEL;
    d->nrm_tex = d->prm_tex = -1;
    d->nrm_uv = d->prm_uv = 0;
    d->pbr[0] = 0.7F, d->pbr[1] = 0.0F, d->pbr[2] = 0.35F;
    if (si) {
        material_s4(rm, d, m, nut, st, si);
        // A colour map that is one flat very dark colour (Pac-Man's eyes: a 64x64 map of 0x13 0x14 0x13) draws black in the game: the
        // highlight the shader's lobe gives (exponent 0.6, nearly constant over the mesh) was a flat grey sheet over it
        // (claim sm4sh.model.flat-dark-eye).
        if (d->tex[0] >= 0 && flat_dark_map(&rm->t[d->tex[0]])) memset(d->env, 0, sizeof d->env), d->pbr[2] = 0.0F;
        return;
    }
    for (u32 t = 1; (m->flags & 2) && t < m->ntex && d->nrm_tex < 0; t++)   // flag 2: the material has a normal map
        if ((m->tex[t].hash >> 24) != 0x10) d->nrm_tex = normal_map_of(rm, nut, m->tex[t].hash, st);   // (0x10: shared dummies)
    const Sm4shNudProp *sc = sm4sh_nud_prop(m, "NU_specularColor"), *sp = sm4sh_nud_prop(m, "NU_specularParams");
    if (sc && sc->n >= 4) {
        f32 lum = 0.3F * sc->v[0] + 0.59F * sc->v[1] + 0.11F * sc->v[2], k = lum * (sc->v[3] > 0.0F ? sc->v[3] : 0.5F);
        d->pbr[2] = k < 0.0F ? 0.0F : k > 1.5F ? 1.5F : k;
    }
    if (sp && sp->n >= 1 && sp->v[0] > 0.0F) {
        f32 r = sqrtf(2.0F / (sp->v[0] + 2.0F));
        d->pbr[0] = r < 0.1F ? 0.1F : r > 1.0F ? 1.0F : r;
    }
    // Soft lighting (skin, Kirby's body: NU_softLightingParams x the ambient's saturation, y its darkening, z the
    // lambert's scale; claim sm4sh.model.soft-light): RmDraw.sss with a negative strength (mesh_gl.c soft_light)
    const Sm4shNudProp *sl = sm4sh_nud_prop(m, "NU_softLightingParams");
    if (sl && sl->n >= 3 && sl->v[0] > 0.0F) {
        d->sss[0] = sl->v[0], d->sss[1] = sl->v[1], d->sss[2] = sl->v[2] > 0.05F ? sl->v[2] : 1.0F;
        d->sss[3] = (m->flags & 0x00FF0000u) == 0x00810000u ? -1.5F : -1.0F;   // (the brighter kind: x 1.5, linear)
    }
    // NU_aoMinGain over the normal map's occlusion (its alpha): the cavities' tint (claim sm4sh.model.ao-min-gain),
    // packed into pbr[3] (mesh_gl.c g_aotint)
    const Sm4shNudProp *ag = sm4sh_nud_prop(m, "NU_aoMinGain");
    if (ag && ag->n >= 3 && d->nrm_tex >= 0 && (ag->v[0] > 0.0F || ag->v[1] > 0.0F || ag->v[2] > 0.0F)) {
        u32 pk = 0;
        for (int k = 0; k < 3; k++) {
            f32 v = ag->v[k] < 0.0F ? 0.0F : ag->v[k] > 1.0F ? 1.0F : ag->v[k];
            pk = pk << 8 | (u32)(v * 255.0F + 0.5F);
        }
        d->pbr[3] = (f32)pk + 1.0F;
    }
    const Sm4shNudProp *fc = sm4sh_nud_prop(m, "NU_fresnelColor");
    if (fc && fc->n >= 4 && fc->v[3] > 0.0F) {
        d->rim[0] = fc->v[0], d->rim[1] = fc->v[1], d->rim[2] = fc->v[2];
        d->rim[3] = fc->v[3] * 0.15F;
    }
    // under a stage's light (MeshView.amb_mode 1): the fresnel hemisphere x NU_fresnelColor x (1 - N.V)^(1 + NU_fresnelParams.x)
    // (sm4sh_lib texas_cross.64; claim sm4sh.model.fresnel)
    const Sm4shNudProp *fp = sm4sh_nud_prop(m, "NU_fresnelParams");
    if (fc && fc->n >= 3 && (fc->v[0] > 0.0F || fc->v[1] > 0.0F || fc->v[2] > 0.0F)) {
        f32 x = fp && fp->n >= 1 ? fp->v[0] : 1.0F;
        x = x < 0.0625F ? 0.0625F : x > 15.9F ? 15.9F : x;
        d->fres_pow = (u8)(x * 16.0F + 0.5F);
        if (!(fc->v[3] > 0.0F)) d->rim[0] = fc->v[0], d->rim[1] = fc->v[1], d->rim[2] = fc->v[2];
    }
}

// The vertex's RmVertex fields other than position/normal/bone.
static void vtx_attrs(RmVertex *o, const Sm4shNudVertex *v)
{
    o->uv0[0] = v->uv[0][0], o->uv0[1] = v->uv[0][1];
    o->uv1[0] = v->uv[1][0], o->uv1[1] = v->uv[1][1];
    for (int k = 0; k < 4; k++) {
        u32 c = (u32)v->col[k] * 2u;
        o->color[k] = (u8)(c > 255 ? 255 : c);
    }
}

static s8 nrm8(f32 x)
{
    f32 v = x * 127.0F;
    return (s8)(v > 127.0F ? 127 : v < -127.0F ? -127 : (s32)lrintf(v));
}

static void count_nud(const Sm4shNud *nud, Sm4shModelStats *st)
{
    st->meshes += nud->nmeshes;
    st->unknown_vtype += nud->unknown_vtype;
    st->unknown_prim += nud->unknown_prim;
    for (u32 i = 0; i < nud->nmeshes; i++) {
        st->polys += nud->mesh[i].npolys;
        for (u32 j = 0; j < nud->mesh[i].npolys; j++) {
            st->verts += nud->mesh[i].poly[j].nverts;
            st->tris += nud->mesh[i].poly[j].ntri;
        }
    }
}

// --- fighters ---

void sm4sh_fighter_model_free(Sm4shFighterModel *m)
{
    rm_free(&m->rm);
    rm_skin_free(&m->skin);
    free(m->bone_name);
    free(m->parent);
    free(m->bind);
    free(m->mesh);
    free(m->group);
    free(m->group_slot);
    vis_free(m->vis);
    free(m->con);
    free(m->tex_hash);
    free(m->draw_flags);
    free(m->uvdraw);
    memset(m, 0, sizeof *m);
}

// Remember texture `t`'s NUT hash (the texture labels' key).
static void note_hash(Sm4shFighterModel *m, s32 t, u32 hash)
{
    if (t < 0) return;
    if ((u32)t >= m->ntexhash) {
        u32 n = (u32)t + 16;
        m->tex_hash = realloc(m->tex_hash, sizeof *m->tex_hash * n);
        memset(m->tex_hash + m->ntexhash, 0, sizeof *m->tex_hash * (n - m->ntexhash));
        m->ntexhash = n;
    }
    m->tex_hash[t] = hash;
}

// Palette group builder: the open group's local slots (global skin slot -> local index).
typedef struct GroupBuild {
    s32 *local;          // [cap] by global slot, -1 none
    u32 cap;
    u32 capg, capgs;
    bool open;
    RmDraw tmpl;         // the polygon's material
    bool draw_open;
} GroupBuild;

static void group_close(Sm4shFighterModel *m, GroupBuild *gb)
{
    if (!gb->open) return;
    Sm4shPaletteGroup *g = &m->group[m->ngroups - 1];
    rm_part_end(&m->rm, g->part);
    for (u32 k = 0; k < g->n; k++) gb->local[m->group_slot[g->first + k]] = -1;
    gb->open = false;
    gb->draw_open = false;
}

static void group_open(Sm4shFighterModel *m, GroupBuild *gb)
{
    if (m->ngroups == gb->capg) {
        gb->capg = gb->capg ? gb->capg * 2 : 32;
        m->group = realloc(m->group, sizeof *m->group * gb->capg);
    }
    Sm4shPaletteGroup *g = &m->group[m->ngroups++];
    g->part = rm_part_begin(&m->rm);
    g->first = m->ngroups > 1 ? m->group[m->ngroups - 2].first + m->group[m->ngroups - 2].n : 0;
    g->n = 0;
    gb->open = true;
    gb->draw_open = false;
}

// Local slot of a global one in the open group (added if new).
static u16 group_local(Sm4shFighterModel *m, GroupBuild *gb, u16 global)
{
    if (global >= gb->cap) {
        u32 nc = gb->cap ? gb->cap : 256;
        while (nc <= global) nc *= 2;
        gb->local = realloc(gb->local, sizeof *gb->local * nc);
        for (u32 i = gb->cap; i < nc; i++) gb->local[i] = -1;
        gb->cap = nc;
    }
    if (gb->local[global] >= 0) return (u16)gb->local[global];
    Sm4shPaletteGroup *g = &m->group[m->ngroups - 1];
    u32 at = g->first + g->n;
    if (at >= gb->capgs) {
        gb->capgs = gb->capgs ? gb->capgs * 2 : 1024;
        while (gb->capgs <= at) gb->capgs *= 2;
        m->group_slot = realloc(m->group_slot, sizeof *m->group_slot * gb->capgs);
    }
    m->group_slot[at] = global;
    gb->local[global] = (s32)g->n;
    return (u16)g->n++;
}

bool sm4sh_is_mii(const char *fighter)
{
    return !strcmp(fighter, "miifighter") || !strcmp(fighter, "miiswordsman") || !strcmp(fighter, "miigunner");
}

// The game's own default Mii heads (claim sm4sh.mii.trophy-head): each Mii's trophy (model/figure/MiiFighter, MiiSwordman, MiiGunner)
// is a posed, skeleton-less model whose head is the class's default guest Mii as FFL built it, cut into the trophy's mesh: the face
// mask (Mask00_O_OBJ_NSC, the eyes, brows and mouth textured on), the nose line (Nline01_O_OBJ_NSC) and, among TopN's polygons, the
// faceline, nose and hair. The head is cut out (the polygons all of whose vertices lie in the head's ball), turned upright from the
// pose (the frame of the face mask's texture: its u axis the head's right, its v axis down) and placed on HeadN at rest.
typedef struct MiiFrame { Vec3 o, right, up, front; } MiiFrame;

static Vec3 mf_norm(Vec3 a)
{
    f32 l = sqrtf(a.x * a.x + a.y * a.y + a.z * a.z);
    return l > 1e-6F ? v3(a.x / l, a.y / l, a.z / l) : a;
}
static f32 mf_dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static Vec3 mf_cross(Vec3 a, Vec3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }

// The draws of the model's mesh `name` (its palette groups' parts) into out (at most cap); the count.
static u32 mesh_draws(const Sm4shFighterModel *m, const char *name, u32 *out, u32 cap)
{
    u32 n = 0;
    for (u32 i = 0; i < m->nmeshes; i++) {
        if (strcmp(m->mesh[i].name, name)) continue;
        for (u32 g = m->mesh[i].first_group; g < m->mesh[i].first_group + m->mesh[i].ngroups; g++) {
            const RmPart *p = &m->rm.p[m->group[g].part];
            for (u32 d = p->first_draw; d < p->first_draw + p->ndraws && n < cap; d++) out[n++] = d;
        }
    }
    return n;
}

// The face mask's frame: a least-squares fit p = a + U u + V v over its vertices; right = U, up = -V, front their cross.
static bool mask_frame(const RmModel *rm, const u32 *dr, u32 nd, MiiFrame *f)
{
    f64 A[3][3] = { { 0 } }, B[3][3] = { { 0 } };   // normal equations over [1 u v]
    f64 cx = 0, cy = 0, cz = 0;
    u32 n = 0;
    for (u32 j = 0; j < nd; j++)
        for (u32 k = rm->d[dr[j]].first; k < rm->d[dr[j]].first + rm->d[dr[j]].count; k++) {
            const RmVertex *v = &rm->v[k];
            f64 r[3] = { 1.0, v->uv0[0], v->uv0[1] }, p[3] = { v->pos[0], v->pos[1], v->pos[2] };
            for (int a = 0; a < 3; a++)
                for (int b = 0; b < 3; b++) A[a][b] += r[a] * r[b], B[a][b] += r[a] * p[b];
            cx += p[0], cy += p[1], cz += p[2], n++;
        }
    if (n < 12) return false;
    // solve A X = B (3x3, Cramer)
    f64 det = A[0][0] * (A[1][1] * A[2][2] - A[1][2] * A[2][1]) - A[0][1] * (A[1][0] * A[2][2] - A[1][2] * A[2][0]) +
              A[0][2] * (A[1][0] * A[2][1] - A[1][1] * A[2][0]);
    if (fabs(det) < 1e-12) return false;
    f64 X[3][3];
    for (int c = 0; c < 3; c++)
        for (int row = 0; row < 3; row++) {
            f64 M[3][3];
            memcpy(M, A, sizeof M);
            for (int a = 0; a < 3; a++) M[a][row] = B[a][c];
            X[row][c] = (M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1]) - M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0]) +
                         M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0])) / det;
        }
    Vec3 U = v3((f32)X[1][0], (f32)X[1][1], (f32)X[1][2]), V = v3((f32)X[2][0], (f32)X[2][1], (f32)X[2][2]);
    f->up = mf_norm(v3(-V.x, -V.y, -V.z));
    f->right = mf_norm(v3(U.x - f->up.x * mf_dot(U, f->up), U.y - f->up.y * mf_dot(U, f->up), U.z - f->up.z * mf_dot(U, f->up)));
    f->front = mf_cross(f->right, f->up);
    f->o = v3((f32)(cx / n), (f32)(cy / n), (f32)(cz / n));
    return true;
}

static Vec3 to_frame(const MiiFrame *f, const f32 *p)
{
    Vec3 d = v3(p[0] - f->o.x, p[1] - f->o.y, p[2] - f->o.z);
    return v3(mf_dot(d, f->right), mf_dot(d, f->up), mf_dot(d, f->front));
}

// HeadN's rest point in the mask's frame (the mask's centroid, its up and front): at the faceline's chin (HeadN is the head's bottom, claim
// sm4sh.mii.head) and, front to back, where the skull hat ("bone") worn by the Brawler's alternative trophy puts the hats' own space
#define MII_HEAD_SRC_UP -2.7F
#define MII_HEAD_SRC_FRONT -0.3F
// The trophy's head, cut and placed (above): appended to m's open group on palette slot `local`, HeadN's rest point `origin`. Without
// `hair` the hair's polygons are left out (under headgear: the game draws FFL's shorter hair for a hat, which the trophy doesn't have).
// False when the trophy or its face mask isn't there.
#define MII_HEAD_BALL_UP 0.8F      // the head's ball, in the mask's frame: its centre above and behind the mask's centroid, its radius
#define MII_HEAD_BALL_BACK 2.2F
#define MII_HEAD_BALL_R 6.2F
#define MII_HEAD_CHIN_TOP -1.5F   // a piece whose top is lower is below the chin (the neck)
#define MII_HEAD_HAIR_TOP 3.0F    // a piece whose top is higher is the hair or the forehead above the faceline (the faceline ends lower)
static bool mii_trophy_head(Sm4shFs *fs, RmModel *dst, u8 **dflags, const char *figure, bool hair, u16 local, Vec3 origin)
{
    char fn[64], err[160];
    snprintf(fn, sizeof fn, "figure:%s", figure);
    Sm4shFighterModel t;
    if (!sm4sh_fighter_model_import(fs, fn, 0, &t, err, sizeof err)) return false;
    bool ok = false, dbg = SM_ENV_ONCE("SM_MII_HEAD_DEBUG") != NULL;
    u32 mask[16], nline[16], *sel = malloc(sizeof *sel * (t.rm.nd ? t.rm.nd : 1));
    u32 nm = mesh_draws(&t, "Mask00_O_OBJ_NSC", mask, 16), nn = mesh_draws(&t, "Nline01_O_OBJ_NSC", nline, 16), ns = 0;
    MiiFrame f;
    if (!sel || !nm || !mask_frame(&t.rm, mask, nm, &f)) goto out;
    if (f.up.y < 0.0F) {   // (a texture whose v runs up)
        f.up = v3(-f.up.x, -f.up.y, -f.up.z);
        f.front = mf_cross(f.right, f.up);
    }
    for (u32 j = 0; j < nm; j++) sel[ns++] = mask[j];
    for (u32 j = 0; j < nn; j++) sel[ns++] = nline[j];
    // TopN's polygons inside the head's ball; the hair among them: the polygons reaching high above the face
    for (u32 d = 0; d < t.rm.nd; d++) {
        bool own = false;
        for (u32 j = 0; j < ns; j++) own |= sel[j] == d;
        if (own || !t.rm.d[d].count) continue;
        u32 in = 0;
        Vec3 lo = v3(1e9F, 1e9F, 1e9F), hi = v3(-1e9F, -1e9F, -1e9F);
        for (u32 k = t.rm.d[d].first; k < t.rm.d[d].first + t.rm.d[d].count; k++) {
            Vec3 q = to_frame(&f, t.rm.v[k].pos);
            f32 dy = q.y - MII_HEAD_BALL_UP, dz = q.z + MII_HEAD_BALL_BACK;
            if (q.x * q.x + dy * dy + dz * dz < MII_HEAD_BALL_R * MII_HEAD_BALL_R) in++;
            lo = v3(fminf(lo.x, q.x), fminf(lo.y, q.y), fminf(lo.z, q.z)), hi = v3(fmaxf(hi.x, q.x), fmaxf(hi.y, q.y), fmaxf(hi.z, q.z));
        }
        // (a piece wholly below the chin is the trophy's neck: the body has its own)
        bool head = in == t.rm.d[d].count && hi.y > MII_HEAD_CHIN_TOP, is_hair = head && hi.y > MII_HEAD_HAIR_TOP;
        if (dbg) fprintf(stderr, "miihead %s draw %u: %u verts, %u in the ball, x %.2f..%.2f y %.2f..%.2f z %.2f..%.2f%s%s\n", figure, d,
                         t.rm.d[d].count, in, lo.x, hi.x, lo.y, hi.y, lo.z, hi.z, head ? " HEAD" : "", is_hair ? " HAIR" : "");
        if (head && (hair || !is_hair)) sel[ns++] = d;
    }
    // the head's rest point in the mask's frame: the faceline's chin (the lowest of the head's polygons other than the hair)
    if (dbg) fprintf(stderr, "miihead %s: mask centre (%.2f %.2f %.2f) right (%.2f %.2f %.2f) up (%.2f %.2f %.2f) front (%.2f %.2f %.2f)\n",
                     figure, f.o.x, f.o.y, f.o.z, f.right.x, f.right.y, f.right.z, f.up.x, f.up.y, f.up.z, f.front.x, f.front.y, f.front.z);
    {
        f32 rot[3][3] = { { f.right.x, f.right.y, f.right.z }, { f.up.x, f.up.y, f.up.z }, { f.front.x, f.front.y, f.front.z } };
        Vec3 src = v3(f.o.x + f.up.x * MII_HEAD_SRC_UP + f.front.x * MII_HEAD_SRC_FRONT, f.o.y + f.up.y * MII_HEAD_SRC_UP + f.front.y * MII_HEAD_SRC_FRONT,
                      f.o.z + f.up.z * MII_HEAD_SRC_UP + f.front.z * MII_HEAD_SRC_FRONT);
        u32 nd0 = dst->nd;
        mii_part_append(dst, &t.rm, sel, ns, local, rot, src, origin, 1.0F);
        if (dflags) {
            *dflags = realloc(*dflags, dst->capd ? dst->capd : 1);
            for (u32 j = 0; j < ns && nd0 + j < dst->nd; j++) (*dflags)[nd0 + j] = t.draw_flags ? t.draw_flags[sel[j]] : 0;
        }
        ok = dst->nd > nd0;
    }
out:
    free(sel);
    sm4sh_fighter_model_free(&t);
    return ok;
}

// The trophy whose head a Mii wears (above): the class's guest (the Brawler's and the Swordfighter's men, the Gunner's woman), or with
// `other` the other one (the Gunner's woman for the men, the Brawler's man for the Gunner).
static const char *mii_figure(s32 cls, bool other)
{
    if (cls == SM_MII_GUNNER) return other ? "MiiFighter" : "MiiGunner";
    return other ? "MiiGunner" : cls == SM_MII_SWORDFIGHTER ? "MiiSwordman" : "MiiFighter";
}

bool sm4sh_mii_head_model(Sm4shFs *fs, s32 cls, bool other, bool hair, RmModel *out)
{
    rm_init(out);
    if (!fs || cls < 0 || cls >= SM_MII_CLASSES) return false;
    u32 part = rm_part_begin(out);
    bool ok = mii_trophy_head(fs, out, NULL, mii_figure(cls, other), hair, 0, v3(0.0F, 0.0F, 0.0F));
    rm_part_end(out, part);
    if (!ok) rm_free(out);
    return ok;
}

// A Mii fighter's head (claim sm4sh.mii.head): the game builds it from the player's Mii through FFL, whose resource
// (FFLResHigh.dat) we don't use; miihead.h's head of our own (blank by default), one more mesh ("miihead", one
// palette group) bound to HeadN at its rest position, lit like the body's skin (a soft-lit material, else the first).
static void mii_head(Sm4shFs *fs, Sm4shFighterModel *m, GroupBuild *gb, const char *fighter, bool slot1, const char *hat)
{
    s32 hb = sm4sh_model_bone(m, "HeadN");
    if (hb < 0 || !m->rm.nd) return;
    u32 tmpl = 0;
    for (u32 i = 0; i < m->rm.nd; i++)
        if (m->draw_flags && (m->draw_flags[i] & SM4SH_DRAW_SOFT)) { tmpl = i; break; }
    RmDraw shade = m->rm.d[tmpl];
    RmInfl inf = { (u16)hb, 1, 0, 1.0F };
    u16 slot = rm_skin_slot(&m->skin, &inf, 1);
    Sm4shModelMesh *mm = realloc(m->mesh, sizeof *mm * (m->nmeshes + 1));
    if (!mm) return;
    m->mesh = mm;
    mm = &m->mesh[m->nmeshes++];
    memset(mm, 0, sizeof *mm);
    snprintf(mm->name, sizeof mm->name, "miihead");
    mm->visible = 1;
    mm->single_bind = (s16)hb;
    mm->first_group = m->ngroups;
    group_open(m, gb);
    u16 local = group_local(m, gb, slot);
    u32 nd0 = m->rm.nd;
    const RmMtx34 *b = &m->bind[hb];
    const Vec3 at = v3(b->m[0][3], b->m[1][3], b->m[2][3]);
    // the game's own guest head (a trophy's, claim sm4sh.mii.trophy-head) unless SM_MII_HEAD asks for one of ours: costume 0 (and the DLC
    // outfits) the class's guest as the select screen shows it (the Brawler's and the Swordfighter's men, the Gunner's woman), costume 1
    // the other: the Gunner's woman for the Brawler and the Swordfighter, the Brawler's man for the Gunner
    const MiiHeadStyle style = mii_head_style();
    const char *figure = mii_figure(sm_mii_class(fighter), slot1);
    const char *env = SM_ENV_ONCE("SM_MII_HEAD");
    // (a closed helmet hides the head: the Black Knight's has no face plate of its own, its visor bar alone; claim sm4sh.mii.trophy-head)
    const bool hidden = hat && !strcmp(hat, "blackknight");
    bool trophy = hidden || (!(env && *env && strcmp(env, "trophy")) && mii_trophy_head(fs, &m->rm, &m->draw_flags, figure, hat == NULL, local, at));
    if (!trophy)
        mii_head_append(&m->rm, local, at, 1.0F, &shade, style,
                        !strcmp(fighter, "miifighter") ? "ssb4_brawler" : !strcmp(fighter, "miiswordsman") ? "ssb4_swordfighter" : "ssb4_gunner");
    u32 nd1 = m->rm.nd;
    if (hat) {   // the costume's headgear: another model, one palette slot on the head bone (claim sm4sh.mii.dlc-costumes)
        char hn[64], herr[128];
        snprintf(hn, sizeof hn, "hat:%s", hat);
        Sm4shFighterModel hm;
        if (sm4sh_fighter_model_import(fs, hn, 0, &hm, herr, sizeof herr)) {
            mii_hat_append(&m->rm, &hm.rm, local, v3(b->m[0][3], b->m[1][3], b->m[2][3]), 1.0F);
            sm4sh_fighter_model_free(&hm);
        }
    }
    group_close(m, gb);
    mm->ngroups = m->ngroups - mm->first_group;
    m->draw_flags = realloc(m->draw_flags, m->rm.capd ? m->rm.capd : 1);
    for (u32 i = trophy ? nd1 : nd0; i < m->rm.nd; i++) m->draw_flags[i] = i < nd1 ? (m->draw_flags[tmpl] & SM4SH_DRAW_SOFT) : 0;   // (the trophy's draws keep their own)
    for (u32 i = nd0; i < m->rm.nd; i++)
        for (u32 v = m->rm.d[i].first; v < m->rm.d[i].first + m->rm.d[i].count; v++) {
            const f32 *q = m->rm.v[v].pos;
            if (q[0] < m->rest_min.x) m->rest_min.x = q[0];
            if (q[1] < m->rest_min.y) m->rest_min.y = q[1];
            if (q[2] < m->rest_min.z) m->rest_min.z = q[2];
            if (q[0] > m->rest_max.x) m->rest_max.x = q[0];
            if (q[1] > m->rest_max.y) m->rest_max.y = q[1];
            if (q[2] > m->rest_max.z) m->rest_max.z = q[2];
        }
}

// How many of these global slots the open group lacks.
static u32 group_missing(const GroupBuild *gb, const u16 *slots, int n)
{
    u32 k = 0;
    for (int i = 0; i < n; i++) {
        bool dup = false;
        for (int j = 0; j < i; j++) dup |= slots[j] == slots[i];
        if (!dup && (slots[i] >= gb->cap || gb->local[slots[i]] < 0)) k++;
    }
    return k;
}

bool sm4sh_fighter_model_import(Sm4shFs *fs, const char *fighter, s32 costume, Sm4shFighterModel *m, char *err, size_t errlen)
{
    f64 t0 = now_ms();
    memset(m, 0, sizeof *m);
    snprintf(m->name, sizeof m->name, "%s", fighter);
    m->costume = costume;
    rm_init(&m->rm);
    u32 nn = 0, tn = 0, vn = 0;
    // "<fighter>/<part>": an article's own model under the fighter's folder (Rosalina's Luma)
    char dir[160];
    // "item:<name>": an item's model, item/common/<name>/model/body/c<NN> (the trophy plate and stand, "item:figure")
    // "figure:<Id>": a trophy's own model (model/figure/<Id>/body/c00; "figure:stand" is the stand), most of them with
    // no skeleton (sm4sh_figure.h)
    // "hat:<name>": a Mii's headgear, model/miihat/<name>/body/c00 (a one-bone model in the head's space)
    const char *item = !strncmp(fighter, "item:", 5) ? fighter + 5 : !strncmp(fighter, "figure:", 7) ? fighter + 7 : !strncmp(fighter, "hat:", 4) ? fighter + 4 : NULL;
    const bool is_hat = fighter[0] == 'h' && !strncmp(fighter, "hat:", 4);
    const s32 mii_slot = costume;   // (the select screen's costume: the head's choice)
    s32 mii_hat_costume = costume;   // (a Mii's costume: its body folder and headgear, sm4sh_mii_costume)
    const char *mii_hat = NULL, *mii_label;
    if (!item && !strchr(fighter, '/') && sm4sh_mii_costume(fighter, costume, &mii_hat_costume, &mii_hat, &mii_label)) costume = mii_hat_costume;
    if (!item) costume = sm4sh_costume_colour(fighter, costume);   // (the slot's colour folder: R.O.B.'s order)
    bool figure = item && fighter[0] == 'f';
    const char *slash = item ? NULL : strchr(fighter, '/');
    if (is_hat) snprintf(dir, sizeof dir, "model/miihat/%s/body/c00", item);
    else if (figure) snprintf(dir, sizeof dir, "model/figure/%s/body/c%02d", item, (int)costume);
    else if (item && strchr(item, '/')) {   // "item:<category>/<name>[/<part>]": item/<category>/<name>/model/<part, body>/c<NN>
        const char *s2 = strchr(strchr(item, '/') + 1, '/');
        if (s2) snprintf(dir, sizeof dir, "item/%.*s/model/%s/c%02d", (int)(s2 - item), item, s2 + 1, (int)costume);
        else snprintf(dir, sizeof dir, "item/%s/model/body/c%02d", item, (int)costume);
    } else if (item) snprintf(dir, sizeof dir, "item/common/%s/model/body/c%02d", item, (int)costume);
    else if (slash) snprintf(dir, sizeof dir, "fighter/%.*s/model/%s/c%02d", (int)(slash - fighter), fighter, slash + 1, (int)costume);
    else snprintf(dir, sizeof dir, "fighter/%s/model/body/c%02d", fighter, (int)costume);
    u8 *nb = rd(fs, &nn, "%s/model.nud", dir);
    u8 *tb = rd(fs, &tn, "%s/model.nut", dir);
    u8 *vb = rd(fs, &vn, "%s/model.vbn", dir);
    u32 hn = 0;
    u8 *hb = rd(fs, &hn, "%s/model.nhb", dir);
    bool ok = false;
    Sm4shNud nud;
    Sm4shNut nut;
    Sm4shSkeleton sk;
    memset(&nud, 0, sizeof nud);
    memset(&nut, 0, sizeof nut);
    memset(&sk, 0, sizeof sk);
    Sm4shMta ptn;   // (an item's texture pattern, below)
    bool has_ptn = false;
    memset(&ptn, 0, sizeof ptn);
    if (item && nb && !vb) {   // no skeleton (most trophies, a few items): one root bone at the origin (every mesh binds to it)
        vn = 0x1C + 76 + 36;
        vb = calloc(1, vn);
        memcpy(vb, " NBV", 4);
        vb[8] = 1;
        memcpy(vb + 0x1C, "Root", 4);
        memset(vb + 0x1C + 68, 0xFF, 3), vb[0x1C + 71] = 0x0F;   // parent: none
        f32 one = 1.0F;
        for (int k = 0; k < 3; k++) memcpy(vb + 0x1C + 76 + 24 + 4 * k, &one, 4);   // scale 1
    }
    if (!nb || !vb) {
        snprintf(err, errlen, "%s: model.nud or model.vbn missing", dir);
        goto done;
    }
    if (!sm4sh_skeleton_load(vb, vn, &sk)) {
        snprintf(err, errlen, "%s c%02d: model.vbn unreadable", fighter, (int)costume);
        goto done;
    }
    if (!sm4sh_nud_parse(nb, nn, &nud, err, errlen)) goto done;
    if (tb && !sm4sh_nut_parse(tb, tn, &nut, err, errlen)) goto done;
    count_nud(&nud, &m->st);
    const Sm4shShaderDb *sdb = SM_ENV_ONCE("SM4SH_GENERIC_SHADING") ? NULL : shader_db(fs);   // ($: the earlier approximation)
    m->nbones = sk.nbones;
    m->bone_name = calloc(sk.nbones ? sk.nbones : 1, sizeof *m->bone_name);
    m->parent = calloc(sk.nbones ? sk.nbones : 1, sizeof *m->parent);
    m->bind = calloc(sk.nbones ? sk.nbones : 1, sizeof *m->bind);
    for (u32 j = 0; j < sk.nbones; j++) {
        snprintf(m->bone_name[j], sizeof m->bone_name[j], "%s", sk.bone[j].name);
        m->parent[j] = (s16)sk.bone[j].parent;
    }
    rest_world(&sk, m->bind);
    // the helper bones' constraints (model.nhb), bound by VBN bone id
    Sm4shNhb nhb;
    if (hb && sm4sh_nhb_parse(hb, hn, &nhb)) {
        m->con = calloc(nhb.n ? nhb.n : 1, sizeof *m->con);
        for (u32 i = 0; i < nhb.n; i++) {
            s32 t = -1, src = -1;
            for (u32 j = 0; j < sk.nbones; j++) {
                if (sk.bone[j].id == nhb.c[i].target_id) t = (s32)j;
                if (sk.bone[j].id == nhb.c[i].source_id) src = (s32)j;
            }
            if (t < 0 || src < 0) continue;
            RmConstraint *c = &m->con[m->ncon++];
            c->kind = nhb.c[i].aim ? RM_CON_AIM : RM_CON_ORIENT;
            c->target = (s16)t, c->source = (s16)src;
            memcpy(nhb.c[i].aim ? c->aim : c->axes, nhb.c[i].axes, sizeof c->axes);
        }
        sm4sh_nhb_free(&nhb);
    }
    rm_skin_init(&m->skin, sk.nbones);
    for (u32 j = 0; j < sk.nbones; j++) mtx_inverse(&m->bind[j], &m->skin.inv_bind[j]);
    m->nmeshes = nud.nmeshes;
    m->mesh = calloc(nud.nmeshes ? nud.nmeshes : 1, sizeof *m->mesh);
    m->rest_min = v3(1e9F, 1e9F, 1e9F), m->rest_max = v3(-1e9F, -1e9F, -1e9F);
    GroupBuild gb;
    memset(&gb, 0, sizeof gb);
    // Default visibility: the material animations' defaults for the meshes they name, the names for the rest
    u8 *base = malloc(nud.nmeshes ? nud.nmeshes : 1);
    for (u32 i = 0; i < nud.nmeshes; i++) {
        base[i] = sm4sh_mesh_default_visible(nud.mesh[i].name) && !is_variant(&nud, i);
        // a trophy's camera-facing sprites ("..._BILLBOARD_..."): a rest pose can't face them, they'd stand as loose cards
        if (figure && has_word(nud.mesh[i].name, "billboard")) base[i] = 0;
    }
    // (Rosalina's Luma is a body of a fighter's kind with material_anime_eyelid.pac beside its model, its eyes and lids picked by those: claim sm4sh.tico.eyes)
    const bool tico = slash && !strcmp(fighter, "rosetta/tico");
    if ((!slash || tico) && !item) m->vis = vis_load(fs, fighter, dir, &nud, base);
    else if (slash && !item) m->vis = vis_load_article(fs, dir, &nud, base);
    // an item's texture pattern (its faces: Peach's turnip), by the item's own name ("Itm" + the name capitalized + "PtnAnm.mta")
    if (item && !figure && !is_hat) {
        const char *nm = strrchr(item, '/') ? strrchr(item, '/') + 1 : item;
        char pn[96];
        snprintf(pn, sizeof pn, "Itm%c%sPtnAnm.mta", nm[0] >= 'a' && nm[0] <= 'z' ? nm[0] - 32 : nm[0], nm[0] ? nm + 1 : "");
        u32 n = 0;
        u8 *b = rd(fs, &n, "%s/material_anime_item0/%s", dir, pn);
        has_ptn = b && sm4sh_mta_parse(b, n, &ptn) && ptn.npat > 0;
        free(b);
        for (u32 k = 0; has_ptn && k < ptn.pat[0].nkeys; k++) {
            const Sm4shMtaPatKey *pk = &ptn.pat[0].key[k];
            if (pk->frame >= 16) continue;
            const s32 t = texture_of(&m->rm, &nut, pk->tex, &m->st);
            note_hash(m, t, pk->tex);
            for (u32 f = pk->frame; f < 16; f++) m->pattex[f] = t;   // (a frame holds until the next key)
            if (pk->frame + 1 > m->npattex) m->npattex = pk->frame + 1;
        }
    }
    for (u32 i = 0; i < nud.nmeshes; i++) {
        m->mesh[i].visible = base[i];
        m->mesh[i].eye = m->vis ? face_key(nud.mesh[i].name, "_eye_vis") : 0;
        m->mesh[i].lid = m->vis ? face_key(nud.mesh[i].name, "_blink_vis") : 0;
    }
    free(base);
    for (u32 i = 0; i < nud.nmeshes; i++) {
        const Sm4shNudMesh *me = &nud.mesh[i];
        Sm4shModelMesh *mm = &m->mesh[i];
        snprintf(mm->name, sizeof mm->name, "%s", me->name);
        mm->skinned = me->bone_flag == 4;
        mm->single_bind = me->single_bind;
        mm->first_group = m->ngroups;
        group_open(m, &gb);
        for (u32 j = 0; j < me->npolys; j++) {
            const Sm4shNudPoly *p = &me->poly[j];
            if (!p->v || !p->ntri) continue;
            material_draw(&m->rm, &gb.tmpl, p, &nut, &m->st, sdb);
            const s32 weave = weave_stages(&gb.tmpl, me, p);
            gb.draw_open = false;
            u8 dflags = 0;
            if (p->nmat) {   // the texture labels' inputs: the colour layers' hashes, a soft (skin) material
                const Sm4shNudMat *mt = &p->mat[0];
                if (mt->ntex) note_hash(m, gb.tmpl.tex[0], mt->tex[0].hash);
                u32 at = (mt->flags & 0x10) ? 2 : 1;
                if (gb.tmpl.tex[1] >= 0 && at < mt->ntex) note_hash(m, gb.tmpl.tex[1], mt->tex[at].hash);
                const Sm4shNudProp *sl = sm4sh_nud_prop(mt, "NU_softLightingParams");
                if (sl && sl->n >= 1 && sl->v[0] > 0.0F) dflags |= SM4SH_DRAW_SOFT;
            }
            // skin slot per source vertex
            u16 *slot = malloc(sizeof *slot * p->nverts);
            for (u32 k = 0; k < p->nverts; k++) {
                const Sm4shNudVertex *v = &p->v[k];
                RmInfl inf[4];
                u32 ni = 0;
                if ((p->vtype >> 4) && me->bone_flag != 8) {
                    for (int b = 0; b < 4; b++)
                        if (v->weight[b] > 0.0F && v->bone[b] < sk.nbones)
                            inf[ni++] = (RmInfl){ v->bone[b], 1, 0, v->weight[b] };
                } else {
                    s32 b = me->single_bind >= 0 && (u32)me->single_bind < sk.nbones ? me->single_bind : 0;
                    inf[ni++] = (RmInfl){ (u16)b, 1, 0, 1.0F };
                }
                if (!ni) inf[ni++] = (RmInfl){ 0, 1, 0, 1.0F };
                f32 sum = 0.0F;
                for (u32 q = 0; q < ni; q++) sum += inf[q].weight;
                if (sum > 0.0F)
                    for (u32 q = 0; q < ni; q++) inf[q].weight /= sum;
                slot[k] = rm_skin_slot(&m->skin, inf, ni);
            }
            for (u32 t = 0; t < p->ntri; t++) {
                u16 ts[3] = { slot[p->tri[t][0]], slot[p->tri[t][1]], slot[p->tri[t][2]] };
                if (m->group[m->ngroups - 1].n + group_missing(&gb, ts, 3) > RM_MAX_BONES) {
                    group_close(m, &gb);
                    group_open(m, &gb);
                }
                if (!gb.draw_open) {
                    RmDraw *d = rm_push_draw(&m->rm);
                    *d = gb.tmpl;
                    d->first = m->rm.nv;
                    d->count = 0;
                    gb.draw_open = true;
                    m->draw_flags = realloc(m->draw_flags, m->rm.capd ? m->rm.capd : 1);
                    m->draw_flags[m->rm.nd - 1] = dflags;
                    // a draw whose material the MTAs move the colour UV of (its material hash among the uv tracks')
                    u32 h = p->nmat ? mat_hash(&p->mat[0]) : 0;
                    bool anim = false;
                    for (u32 k = 0; h && m->vis && k < m->vis->nuv && !anim; k++) anim = m->vis->uv[k].hash == h;
                    if (has_ptn && h == ptn.pat[0].hash && m->npatdraw < 8) {   // (the map showing the pattern's first texture, else the colour map)
                        const RmDraw *pd = &m->rm.d[m->rm.nd - 1];
                        const s32 t0 = m->npattex ? m->pattex[0] : -1;
                        m->patdraw[m->npatdraw++] = (struct Sm4shPatDraw){ m->rm.nd - 1, (u8)(t0 >= 0 && pd->tex[1] == t0 ? 1 : 0) };
                    }
                    if (weave >= 0 && m->nweavedraw < 8) m->weavedraw[m->nweavedraw++] = (struct Sm4shWeaveDraw){ m->rm.nd - 1, (u8)weave };
                    if (anim && m->nuvdraw < 64) {
                        m->uvdraw = realloc(m->uvdraw, sizeof *m->uvdraw * (m->nuvdraw + 1));
                        const f32 *tm = gb.tmpl.texmtx[0];
                        m->uvdraw[m->nuvdraw++] = (struct Sm4shUvDraw){ m->rm.nd - 1, h, { tm[0], tm[4], tm[2], tm[5] } };
                    }
                }
                RmVertex *out = rm_push_verts(&m->rm, 3);
                m->rm.d[m->rm.nd - 1].count += 3;
                for (int c = 0; c < 3; c++) {
                    const Sm4shNudVertex *v = &p->v[p->tri[t][c]];
                    RmVertex *o = &out[c];
                    memset(o, 0, sizeof *o);
                    memcpy(o->pos, v->pos, sizeof o->pos);
                    for (int k = 0; k < 3; k++) o->nrm[k] = nrm8(v->nrm[k]);
                    vtx_attrs(o, v);
                    o->bone = group_local(m, &gb, ts[c]);
                    if (mm->visible) {
                        Vec3 q = v3(v->pos[0], v->pos[1], v->pos[2]);
                        if (q.x < m->rest_min.x) m->rest_min.x = q.x;
                        if (q.y < m->rest_min.y) m->rest_min.y = q.y;
                        if (q.z < m->rest_min.z) m->rest_min.z = q.z;
                        if (q.x > m->rest_max.x) m->rest_max.x = q.x;
                        if (q.y > m->rest_max.y) m->rest_max.y = q.y;
                        if (q.z > m->rest_max.z) m->rest_max.z = q.z;
                    }
                }
            }
            free(slot);
        }
        group_close(m, &gb);
        mm->ngroups = m->ngroups - mm->first_group;
    }
    if (!slash && !item && sm4sh_is_mii(fighter)) mii_head(fs, m, &gb, fighter, mii_slot == 1, mii_hat);
    m->st.slots = m->skin.nslots;
    free(gb.local);
    ok = true;
done:
    sm4sh_mta_free(&ptn);
    sm4sh_nud_free(&nud);
    sm4sh_nut_free(&nut);
    if (sk.bone) sm4sh_skeleton_free(&sk);
    free(nb);
    free(tb);
    free(vb);
    free(hb);
    if (!ok) sm4sh_fighter_model_free(m);
    m->load_ms = (f32)(now_ms() - t0);
    return ok;
}

s32 sm4sh_model_pattern_tex(const Sm4shFighterModel *m, s32 frame)
{
    if (!m->npattex || !m->npatdraw) return -1;
    if (frame < 0) frame = 0;
    if ((u32)frame >= m->npattex) frame = (s32)m->npattex - 1;
    return m->pattex[frame];
}

// --- stages ---

// A stage model folder's animation (sm4sh_stage_eval): its skeleton and clip, the frame-0 pose the
// vertices are baked at, and the parts it drives (each by one bone: the mesh's single bind, else the
// heaviest bone of its first vertex).
typedef struct StageAnimModel {
    Sm4shSkeleton sk;
    const Clip *clip;
    RmMtx34 *inv0;                 // [nbones] the frame-0 world matrices' inverses
    RmMtx34 *world;                // scratch
    BonePose *pose;                // scratch
    u32 first_part, nparts;
    s16 *driver;                   // [nparts] the bone moving each part, -1 static
    f32 cycle, t0;                 // a phased folder (stage_phase_of): its clip at (frame mod cycle) - t0; cycle 0: the stage clock as it is
} StageAnimModel;

// The phases of a stage's background (claim sm4sh.stage.fd-phases, tier 4: the stage module's code picks them; the timing is the
// game's frames, research/sm4sh/stages.md "Final Destination's phases"): a model folder whose name holds `key` shows over
// [start, end) of a cycle of `cycle` frames of the stage clock, its clip at (frame mod cycle) - t0. A folder of a phased stage that
// matches no entry is left as it is.
typedef struct StagePhase { const char *folder, *key; f32 cycle, start, end, t0; } StagePhase;
static const StagePhase kStagePhases[] = {
    // Final Destination: the beginning (a nebula, a growing core that flies off), space (the sun and the planet), the mirror sky, then
    // back to the beginning, every 7199 frames (= the space clips' 5166 + the mirror's 2033; the game's frames repeat every 7200 ticks).
    // The space clips run on the cycle's own clock (their first 2600 frames are the beginning's, off screen), the mirror's from its start.
    { "End_f", "_hajimari_", 7199.0F, 0.0F, 2600.0F, 0.0F },
    { "End_f", "_space_planet_set", 7199.0F, 2600.0F, 3280.0F, 2600.0F },   // (the 680-frame flyby that opens space)
    { "End_f", "_space_", 7199.0F, 2600.0F, 5166.0F, 0.0F },
    { "End_f", "_kagami_", 7199.0F, 5166.0F, 7199.0F, 5166.0F },
};

// A folder whose meshes are the frames of a baked cloth (Battlefield's banners, dyr_change_160_2: 160 meshes mix_000 .. mix_159 of the
// same two banners, one bone that only bobs; no MTA): one mesh a frame, in turn, at 60 a second (claim sm4sh.stage.bf-banners; the rate
// is not read from the game: the stage's code picks the mesh). Drawn all at once they were a blur of 160 cloths.
static bool stage_flipbook(const char *folder, const char *model)
{
    return (!strncmp(folder, "BattleField", 11) || !strcmp(folder, "end/BattleField_f")) && !strncmp(model, "dyr_change", 10);
}

static const StagePhase *stage_phase_of(const char *folder, const char *model)
{
    for (size_t i = 0; i < sizeof kStagePhases / sizeof *kStagePhases; i++)
        if (!strcmp(folder, kStagePhases[i].folder) && strstr(model, kStagePhases[i].key)) return &kStagePhases[i];
    return NULL;
}

struct Sm4shStageAnim {
    StageAnimModel *mdl;
    u32 n;
    Mat43 *pal;                    // [npal] one slot per part
    u32 npal;
};

// A stage's material animations (each model folder's model.mta; claims sm4sh.stage.bg-mta, sm4sh.stage.bg-mta-format): the
// tracks and patterns of every folder, the visibility tracks bound to RmModel parts and the tracks and patterns to the draws
// whose material hash they name; sm4sh_stage_mta_eval plays them.
typedef struct StageMtaVis { u32 part, last, nkeys; Sm4shMtaKey *key; } StageMtaVis;
typedef struct StagePatKey { u32 frame; s32 tex; } StagePatKey;
typedef struct StagePat { u32 first, nkeys, last; s32 base; } StagePat;   // keys in pk[first, + nkeys)
typedef struct StageMtaDraw {
    u32 draw;
    s32 trk[SM4SH_MTA_KINDS];      // the draw's tracks, -1 none
    s32 pat;                       // its pattern, -1 none
    s8 pat_slot;                   // the map it swaps
    u8 gstage;                     // the gain stage appended to the draw (0: none)
} StageMtaDraw;

struct Sm4shStageMta {
    u32 nvis;
    StageMtaVis *vis;
    u32 ntrack;
    Sm4shMtaTrack *track;
    u32 npk, npat;
    StagePatKey *pk;
    StagePat *pat;
    u32 ndraw;
    StageMtaDraw *draw;
    Sm4shStageDraw *out;           // [ndraw] eval's result
    u8 *part_on;
    u32 npart;
    u32 nwin;
    struct { u32 first, n; const StagePhase *ph; } *win;   // phased folders' parts (stage_phase_of): shown in their window only
    u32 nflip;
    struct { u32 first, n; } *flip;   // flip-book folders (stage_flipbook): one part a frame, in turn
};

// One model folder's MTA while it is imported: its tracks go to the stage's list (tfirst, tn), the rest stays here.
typedef struct StageMtaCtx {
    Sm4shMta mta;
    u32 tfirst, tn;
    bool ok;
    u8 eff_gstage;   // an effect material's own gain stage (effect_material), which its NU_effColorGain track drives (0: none)
} StageMtaCtx;

static void stage_mta_open(Sm4shFs *fs, const char *mdir, Sm4shStageModel *m, StageMtaCtx *c)
{
    memset(c, 0, sizeof *c);
    if (SM_ENV_ONCE("SM4SH_STAGE_NOMTA")) return;   // (comparing: the stage as it was without its material animations)
    u32 n = 0;
    u8 *b = rd(fs, &n, "%s/model.mta", mdir);
    if (!b || !sm4sh_mta_parse(b, n, &c->mta)) {
        free(b);
        return;
    }
    free(b);
    if (!c->mta.ntrack && !c->mta.npat && !c->mta.nvis) {
        sm4sh_mta_free(&c->mta);
        return;
    }
    c->ok = true;
    if (!m->mta) m->mta = calloc(1, sizeof *m->mta);
    struct Sm4shStageMta *a = m->mta;
    c->tfirst = a->ntrack;
    c->tn = c->mta.ntrack;
    if (c->tn) {
        a->track = realloc(a->track, sizeof *a->track * (a->ntrack + c->tn));
        memcpy(a->track + a->ntrack, c->mta.track, sizeof *a->track * c->tn);
        a->ntrack += c->tn;
    }
    c->mta.ntrack = 0;   // the tracks' values are the stage's now
}

// A mesh a visibility track names: part `part`'s state follows it.
static void stage_mta_mesh(Sm4shStageModel *m, StageMtaCtx *c, const char *name, u32 part)
{
    if (!c->ok) return;
    struct Sm4shStageMta *a = m->mta;
    for (u32 i = 0; i < c->mta.nvis; i++) {
        const Sm4shMtaVis *v = &c->mta.vis[i];
        if (strcmp(v->name, name)) continue;
        a->vis = realloc(a->vis, sizeof *a->vis * (a->nvis + 1));
        StageMtaVis *o = &a->vis[a->nvis++];
        o->part = part, o->last = v->last, o->nkeys = v->nkeys;
        o->key = malloc(sizeof *o->key * v->nkeys);
        memcpy(o->key, v->key, sizeof *o->key * v->nkeys);
    }
}

// A draw whose material the MTA animates (its hash among the entries'): its tracks, its pattern's textures (added to the
// model), a gain stage after its program, the normal map's own texture coordinates (slot 3, free in a stage draw).
static void stage_mta_draw(Sm4shStageModel *m, StageMtaCtx *c, Sm4shNut *nut, const Sm4shNudPoly *p, RmDraw *d)
{
    if (!c->ok || !p->nmat) return;
    u32 h = mat_hash(&p->mat[0]);
    if (!h) return;
    struct Sm4shStageMta *a = m->mta;
    StageMtaDraw sd;
    memset(&sd, 0, sizeof sd);
    for (int k = 0; k < SM4SH_MTA_KINDS; k++) sd.trk[k] = -1;
    sd.pat = -1;
    bool any = false;
    for (u32 t = c->tfirst; t < c->tfirst + c->tn; t++) {
        const Sm4shMtaTrack *tr = &a->track[t];
        if (tr->hash != h || sd.trk[tr->kind] >= 0) continue;
        if ((tr->kind == SM4SH_MTA_UV_COLOR && d->tex[0] < 0) || (tr->kind == SM4SH_MTA_UV_COLOR2 && d->tex[1] < 0) ||
            (tr->kind == SM4SH_MTA_UV_NORMAL && d->nrm_tex < 0 && d->tex[3] < 0) || (tr->kind == SM4SH_MTA_UV_EFF && (!m->effect || d->tex[0] < 0)))
            continue;
        sd.trk[tr->kind] = (s32)t;
        any = true;
    }
    for (u32 q = 0; q < c->mta.npat && sd.pat < 0; q++) {
        const Sm4shMtaPat *mp = &c->mta.pat[q];
        if (mp->hash != h) continue;
        // the map showing the pattern's first texture (else the colour map)
        s32 t0 = texture_of(&m->rm, nut, mp->tex0, &m->st);
        s8 slot = t0 >= 0 && d->tex[1] == t0 ? 1 : 0;
        if (d->tex[slot] < 0) continue;
        a->pat = realloc(a->pat, sizeof *a->pat * (a->npat + 1));
        a->pk = realloc(a->pk, sizeof *a->pk * (a->npk + mp->nkeys));
        StagePat *sp = &a->pat[a->npat];
        sp->first = a->npk, sp->nkeys = mp->nkeys, sp->last = mp->last, sp->base = d->tex[slot];
        for (u32 k = 0; k < mp->nkeys; k++) {
            s32 t = texture_of(&m->rm, nut, mp->key[k].tex, &m->st);
            a->pk[a->npk++] = (StagePatKey){ mp->key[k].frame, t >= 0 ? t : sp->base };
        }
        sd.pat = (s32)a->npat++;
        sd.pat_slot = slot;
        any = true;
    }
    if (!any) return;
    if (m->effect && c->eff_gstage) {
        sd.gstage = c->eff_gstage;   // (the material's own gain stage: the track replaces its constant)
    } else if ((sd.trk[SM4SH_MTA_GAIN_FINAL] >= 0 || sd.trk[SM4SH_MTA_GAIN_EFF] >= 0) && d->nstages < RM_STAGES && d->nstages > 0) {
        // after the program: colour x the gain (out = c * k, the scale doubling: k holds gain / 2), alpha unchanged
        u8 prev = d->nstages - 1;
        RmStage *g = &d->stage[d->nstages];
        memset(g, 0, sizeof *g);
        g->cin[0] = RM_IN_ZERO, g->cin[1] = (u8)(RM_IN_STAGEC + prev), g->cin[2] = RM_IN_KC, g->cin[3] = RM_IN_ZERO;
        g->ain[0] = RM_IN_ZERO, g->ain[1] = (u8)(RM_IN_STAGEA + prev), g->ain[2] = RM_IN_KA, g->ain[3] = RM_IN_ZERO;
        g->cscale = RM_SCALE_2, g->cclamp = g->aclamp = 1, g->map = -1;
        memset(g->k, 255, sizeof g->k);
        sd.gstage = d->nstages++;
    }
    if (sd.trk[SM4SH_MTA_UV_NORMAL] >= 0) {   // the normal map reads a slot of its own, so the colour map's scroll leaves it be
        d->nrm_uv = 3, d->texgen[3] = RM_TG_UV0;
        d->wrap[3][0] = d->wrap[0][0], d->wrap[3][1] = d->wrap[0][1];
    }
    a->draw = realloc(a->draw, sizeof *a->draw * (a->ndraw + 1));
    sd.draw = m->rm.nd - 1;
    a->draw[a->ndraw++] = sd;
}

static void stage_mta_free(struct Sm4shStageMta *a)
{
    if (!a) return;
    for (u32 i = 0; i < a->nvis; i++) free(a->vis[i].key);
    for (u32 i = 0; i < a->ntrack; i++) free(a->track[i].v);
    free(a->vis), free(a->track), free(a->pk), free(a->pat), free(a->draw), free(a->out), free(a->part_on), free(a->win), free(a->flip);
    free(a);
}

static f32 mta_loop(f32 f, u32 period) { return period > 1 ? f - (f32)period * floorf(f / (f32)period) : 0.0F; }

const Sm4shStageDraw *sm4sh_stage_mta_eval(Sm4shStageModel *m, f32 frame, u32 *ndraw, const u8 **part_on, u32 *npart)
{
    struct Sm4shStageMta *a = m ? m->mta : NULL;
    if (!a) return NULL;
    if (!a->part_on) {
        a->npart = m->rm_nparts;
        a->part_on = malloc(a->npart ? a->npart : 1);
        a->out = malloc(sizeof *a->out * (a->ndraw ? a->ndraw : 1));
    }
    f32 t = frame < 0.0F ? 0.0F : floorf(frame);
    const bool eff = m->effect;   // (an effect model plays its tracks once: each holds its last frame)
#define TRACK_AT(tr) ((tr)->v[eff ? (t < (f32)(tr)->nframes ? (u32)t : (tr)->nframes - 1) : (u32)mta_loop(t, (tr)->nframes - 1)])
    memset(a->part_on, 1, a->npart);
    for (u32 i = 0; i < a->nvis; i++) {
        const StageMtaVis *v = &a->vis[i];
        f32 f = eff ? fminf(t, (f32)v->last) : mta_loop(t, v->last + 1);
        u32 k = 0;
        while (k + 1 < v->nkeys && (f32)v->key[k + 1].frame <= f) k++;
        if (v->part < a->npart) a->part_on[v->part] = v->key[k].on;
    }
    for (u32 i = 0; i < a->nwin; i++) {
        const StagePhase *ph = a->win[i].ph;
        const f32 c = fmodf(t, ph->cycle);
        if (c >= ph->start && c < ph->end) continue;
        for (u32 q = a->win[i].first; q < a->win[i].first + a->win[i].n && q < a->npart; q++) a->part_on[q] = 0;
    }
    for (u32 i = 0; i < a->nflip; i++) {
        const u32 k = (u32)mta_loop(t, a->flip[i].n);
        for (u32 q = 0; q < a->flip[i].n && a->flip[i].first + q < a->npart; q++) a->part_on[a->flip[i].first + q] = q == k;
    }
    for (u32 i = 0; i < a->ndraw; i++) {
        const StageMtaDraw *d = &a->draw[i];
        Sm4shStageDraw *o = &a->out[i];
        memset(o, 0, sizeof *o);
        o->draw = d->draw, o->tex_slot = -1;
        static const u8 kSlot[3] = { SM4SH_MTA_UV_COLOR, SM4SH_MTA_UV_COLOR2, SM4SH_MTA_UV_NORMAL };
        for (int j = 0; j < 3; j++) {
            if (d->trk[kSlot[j]] < 0) continue;
            const Sm4shMtaTrack *tr = &a->track[d->trk[kSlot[j]]];
            const f32 *u = TRACK_AT(tr);   // scale u, v, offset u, v
            o->mask |= (u8)(1 << j);
            o->mtx[j][0] = u[0], o->mtx[j][2] = u[2], o->mtx[j][4] = u[1], o->mtx[j][5] = u[3];
        }
        if (eff && d->trk[SM4SH_MTA_UV_EFF] >= 0 && !(o->mask & 1) && d->draw < m->rm.nd) {   // the colour map's offset (its scale the material's)
            const f32 *u = TRACK_AT(&a->track[d->trk[SM4SH_MTA_UV_EFF]]);
            const f32 *base = m->rm.d[d->draw].texmtx[0];
            o->mask |= 1;
            o->mtx[0][0] = base[0], o->mtx[0][2] = u[0], o->mtx[0][4] = base[4], o->mtx[0][5] = u[1];
        }
        if (d->gstage) {
            f32 g[4] = { 1, 1, 1, 1 };
            for (int k = SM4SH_MTA_GAIN_FINAL; k <= SM4SH_MTA_GAIN_EFF; k++) {
                if (d->trk[k] < 0) continue;
                const f32 *u = TRACK_AT(&a->track[d->trk[k]]);
                for (int c = 0; c < 4; c++) g[c] *= u[c];
            }
            if (eff && d->trk[SM4SH_MTA_GAIN_FINAL] < 0 && d->trk[SM4SH_MTA_GAIN_EFF] < 0 && d->draw < m->rm.nd)   // (the material's constant)
                for (int c = 0; c < 4; c++) g[c] = c < 3 ? m->rm.d[d->draw].stage[d->gstage].k[c] / 127.5F : m->rm.d[d->draw].stage[d->gstage].k[3] / 255.0F;
            o->gain_stage = d->gstage;
            for (int c = 0; c < 3; c++) o->k[c] = (u8)(clampf(g[c] * 0.5F, 0.0F, 1.0F) * 255.0F + 0.5F);
            // the gain's fourth value: an effect model's alpha (its fades go to 0 on the last frame); not read as an alpha on a stage
            // (claim sm4sh.stage.bg-mta-play)
            o->k[3] = eff ? (u8)(clampf(g[3], 0.0F, 1.0F) * 255.0F + 0.5F) : 255;
        }
        if (d->pat >= 0) {
            const StagePat *sp = &a->pat[d->pat];
            f32 f = mta_loop(t, sp->last + 1);
            u32 k = 0;
            while (k + 1 < sp->nkeys && (f32)a->pk[sp->first + k + 1].frame <= f) k++;
            o->tex_slot = d->pat_slot;
            o->tex = a->pk[sp->first + k].tex;
        }
    }
    *ndraw = a->ndraw;
#undef TRACK_AT
    *part_on = a->part_on;
    *npart = a->npart;
    return a->out;
}

typedef struct StageDirs { const char *prefix; size_t plen; char (*dir)[64]; u32 n, cap; } StageDirs;

static void stage_walk(const char *path, u32 size, u32 flags, void *user)
{
    (void)size, (void)flags;
    StageDirs *s = user;
    if (strncmp(path, s->prefix, s->plen)) return;
    const char *rest = path + s->plen;
    const char *sl = strchr(rest, '/');
    if (!sl || strcmp(sl, "/model.nud")) return;
    if (s->n == s->cap) {
        s->cap = s->cap ? s->cap * 2 : 16;
        s->dir = realloc(s->dir, sizeof *s->dir * s->cap);
    }
    snprintf(s->dir[s->n], sizeof s->dir[0], "%.*s", (int)(sl - rest), rest);
    s->n++;
}

// --- stage light (animation/light.bin) ---

static u32 lg_be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static f32 lg_bef(const u8 *p)
{
    u32 u = lg_be32(p);
    f32 f;
    memcpy(&f, &u, 4);
    return f;
}

bool sm4sh_stage_light_parse(const u8 *d, u32 n, Sm4shStageLight *out)
{
    memset(out, 0, sizeof *out);
    if (!d || n < 0x24 || memcmp(d, "LIGH", 4)) return false;
    u32 ver = lg_be32(d + 4), frames = lg_be32(d + 8), at = 12, tpf = 1;
    if (ver == 5) tpf = lg_be32(d + 12), at = 16;
    else if (ver != 4) return false;
    if (!frames || frames > 100000 || at + 24 > n) return false;
    u32 off[6];
    for (int k = 0; k < 6; k++) off[k] = lg_be32(d + at + 4 * k);
    const u32 fsz = 17 * (4 * 28 + 4) + 16;
    if ((u64)off[0] + (u64)frames * fsz > n) return false;
    out->frames = frames, out->ticks_per_frame = tpf ? tpf : 1;
    for (int k = 0; k < 5; k++) {
        if (!off[k + 1] || (u64)off[k + 1] + frames * 3u > n) continue;
        out->rgb[k] = malloc(frames * 3u);
        memcpy(out->rgb[k], d + off[k + 1], frames * 3u);
    }
    out->fighter = malloc(sizeof *out->fighter * frames * 28u);
    for (u32 f = 0; f < frames; f++)
        for (u32 i = 0; i < 4; i++) {
            const u8 *r = d + off[0] + f * fsz + i * 28;
            f32 *o = out->fighter + (f * 4 + i) * 7;
            o[0] = lg_be32(r) == 1 ? 1.0F : 0.0F;
            for (int k = 0; k < 6; k++) o[1 + k] = lg_bef(r + 4 + 4 * k);
        }
    // each frame's tail (16 bytes): a byte, the sun glare's colour (3 bytes), the sun's world position (3 floats; claim sm4sh.stage.sun-glare)
    bool glare = false;
    out->glare_rgb = malloc(frames * 3u), out->glare_sun = malloc(sizeof *out->glare_sun * frames * 3u);
    for (u32 f = 0; f < frames; f++) {
        const u8 *r = d + off[0] + f * fsz + 17 * (4 * 28 + 4);
        for (int k = 0; k < 3; k++) out->glare_rgb[f * 3 + k] = r[1 + k], out->glare_sun[f * 3 + k] = lg_bef(r + 4 + 4 * k), glare |= r[1 + k] != 0;
    }
    if (!glare) free(out->glare_rgb), free(out->glare_sun), out->glare_rgb = NULL, out->glare_sun = NULL;
    // every set's lights (the stage's own are sets 1 .. 16: sm4sh_stage_light_set_at)
    out->sets = malloc(sizeof *out->sets * frames * SM4SH_LIGHT_SETS * 28u);
    for (u32 f = 0; f < frames; f++)
        for (u32 i = 0; i < SM4SH_LIGHT_SETS * 4u; i++) {
            const u8 *r = d + off[0] + f * fsz + (i / 4) * (4 * 28 + 4) + (i % 4) * 28;
            f32 *o = out->sets + (f * SM4SH_LIGHT_SETS * 4u + i) * 7;
            o[0] = lg_be32(r) == 1 ? 1.0F : 0.0F;
            for (int k = 0; k < 6; k++) o[1 + k] = lg_bef(r + 4 + 4 * k);
        }
    return true;
}

void sm4sh_stage_light_free(Sm4shStageLight *l)
{
    if (!l) return;
    for (int k = 0; k < 5; k++) free(l->rgb[k]);
    free(l->fighter);
    free(l->sets);
    free(l->glare_rgb), free(l->glare_sun);
    free(l->now);
    free(l->area);
    memset(l, 0, sizeof *l);
}

static void hsv_rgb(f32 h, f32 s, f32 v, f32 *o);

static f32 param_f(const Sm4shParams *p, u32 field, f32 def)
{
    const Sm4shParamValue *v = sm4sh_param_at(p, 0, 0, field);
    return v && v->type == SM4SH_P_F32 && v->f == v->f ? v->f : def;
}

bool sm4sh_stage_light_set_param(const u8 *d, u32 n, Sm4shStageLight *l)
{
    Sm4shParams p;
    if (!d || !sm4sh_params_parse(d, n, &p)) return false;
    l->sky_k = param_f(&p, 31, 1.0F), l->ground_k = param_f(&p, 35, 1.0F);
    hsv_rgb(param_f(&p, 17, 0.0F), param_f(&p, 18, 0.0F), param_f(&p, 19, 0.3F), l->char_shadow);
    sm4sh_params_free(&p);
    return true;
}

// light_set_param.bin as the stage's whole light (field 0 != 0; claim sm4sh.stage.light-set-file). Group 1 holds 17 light sets of
// 4 lights {u8 kind, s8 enabled, hue, saturation, value, rotation x, rotation y, rotation z}; set 0 lights the fighters (its
// key and fill are Rosalina-on-Miiverse's 0.75 grey toward (0, -0.843, -0.538) and 0.2 grey, the defaults sm4sh_lib took
// from the game). The light travels (0, sin rx, -cos rx) turned about y by ry. The ambient: the misc list's diffuse HSV
// (29-31) at the top and ambient HSV (33-35) at the bottom, the fresnel sky HSV 8-10 (the same fields light.bin's stages
// use as gains on their tracks, where hue and saturation are 0).
bool sm4sh_stage_light_from_params(const u8 *d, u32 n, Sm4shStageLight *l)
{
    Sm4shParams p;
    if (!d || !sm4sh_params_parse(d, n, &p)) return false;
    const Sm4shParamValue *f0 = sm4sh_param_at(&p, 0, 0, 0);
    if (!f0 || f0->i == 0 || p.ngroups < 2) {
        sm4sh_params_free(&p);
        return false;
    }
    Sm4shLightNow *o = calloc(1, sizeof *o);
    for (u32 e = 0; e < 4; e++) {
        const Sm4shParamValue *k = sm4sh_param_at(&p, 1, e, 1), *h = sm4sh_param_at(&p, 1, e, 2), *s = sm4sh_param_at(&p, 1, e, 3),
                              *v = sm4sh_param_at(&p, 1, e, 4), *rx = sm4sh_param_at(&p, 1, e, 5), *ry = sm4sh_param_at(&p, 1, e, 6);
        if (!k || k->i != 1 || !h || !s || !v || !rx || !ry || v->f <= 0.0F) continue;
        f32 a = rx->f * 0.017453292F, b = ry->f * 0.017453292F;
        f32 dx = 0.0F, dy = sinf(a), dz = -cosf(a);
        f32 tx = dx * cosf(b) + dz * sinf(b), tz = -dx * sinf(b) + dz * cosf(b);
        u32 i = o->n++;
        o->to_light[i][0] = -tx, o->to_light[i][1] = -dy, o->to_light[i][2] = -tz;
        hsv_rgb(h->f, s->f, v->f, o->col[i]);
    }
    hsv_rgb(param_f(&p, 29, 0.0F), param_f(&p, 30, 0.0F), param_f(&p, 31, 1.0F), o->amb_sky);
    hsv_rgb(param_f(&p, 33, 0.0F), param_f(&p, 34, 0.0F), param_f(&p, 35, 1.0F), o->amb_ground);
    hsv_rgb(param_f(&p, 8, 0.0F), param_f(&p, 9, 0.0F), param_f(&p, 10, 1.0F), o->fres_sky);
    hsv_rgb(param_f(&p, 11, 0.0F), param_f(&p, 12, 0.0F), param_f(&p, 13, 0.0F), o->fres_ground);
    for (int c = 0; c < 3; c++) o->refl[c] = o->amb_sky[c];
    l->fixed = true, l->now = o, l->sky_k = l->ground_k = 1.0F;
    hsv_rgb(param_f(&p, 17, 0.0F), param_f(&p, 18, 0.0F), param_f(&p, 19, 0.3F), l->char_shadow);
    sm4sh_params_free(&p);
    return o->n > 0;
}

// An XMB string at off of a string table (bounded).
static const char *xmb_str(const u8 *d, u32 n, u32 table, u32 off)
{
    u64 o = (u64)table + off;
    if (o >= n || !memchr(d + o, 0, n - o)) return "";
    return (const char *)d + o;
}

static void xmb_vec3(const char *s, f32 *o)
{
    o[0] = o[1] = o[2] = 0.0F;
    sscanf(s, "%f,%f,%f", &o[0], &o[1], &o[2]);
}

// XMB (tier 3: Sammi-Husky SALT Graphics/XMBFile.cs): "XMB ", u32 entries, values, strings, _, then offsets of the string
// offsets, the entries (16 bytes: name, u16 value count, u16 children, u16 first value, _, s16 parent, _), the values
// (8 bytes: key and value string offsets), _, the key strings and the value strings.
bool sm4sh_stage_light_areas(const u8 *d, u32 n, Sm4shStageLight *l)
{
    if (!d || n < 0x2C || memcmp(d, "XMB ", 4)) return false;
    u32 ne = lg_be32(d + 4), nv = lg_be32(d + 8), pe = lg_be32(d + 0x18), pv = lg_be32(d + 0x1C);
    u32 s1 = lg_be32(d + 0x24), s2 = lg_be32(d + 0x28);
    if ((u64)pe + (u64)ne * 16 > n || (u64)pv + (u64)nv * 8 > n) return false;
    for (u32 i = 0; i < ne; i++) {
        const u8 *e = d + pe + i * 16;
        u32 nexp = (u32)e[4] << 8 | e[5], first = (u32)e[8] << 8 | e[9];
        Sm4shLightArea a;
        memset(&a, 0, sizeof a);
        u32 have = 0;
        for (u32 k = 0; k < nexp && first + k < nv; k++) {
            const u8 *v = d + pv + (first + k) * 8;
            const char *key = xmb_str(d, n, s1, lg_be32(v)), *val = xmb_str(d, n, s2, lg_be32(v + 4));
            if (!strcmp(key, "pos")) xmb_vec3(val, a.pos), have |= 1;
            else if (!strcmp(key, "scale")) xmb_vec3(val, a.half), have |= 2;
            else if (!strcmp(key, "col_ceiling")) xmb_vec3(val, a.ceiling), have |= 4;
            else if (!strcmp(key, "col_ground")) xmb_vec3(val, a.ground), have |= 8;
        }
        if (have != 15) continue;   // (an entry without colours: Battlefield's pSphere9)
        l->area = realloc(l->area, sizeof *l->area * (l->nareas + 1));
        l->area[l->nareas++] = a;
    }
    return true;
}

// --- stage fog (claim sm4sh.stage.fog) ---

#define S4FOG_SETS 17
struct Sm4shStageFog {
    u32 n, cap;
    Sm4shStageFogDraw *d;
    u32 frames, tpf;
    u8 *anim;                      // light.bin: [frame][set] {flag, r, g, b} (flag 0: the set has no fog)
    f32 fixed[S4FOG_SETS][3];      // light_set_param.bin's fog sets as RGB
    bool have_fixed;
};

static struct Sm4shStageFog *stage_fog(Sm4shStageModel *m)
{
    if (!m->fog) m->fog = calloc(1, sizeof *m->fog);
    return m->fog;
}

// The value of `key` in the XMB entry named `entry` ("lightset", "number"), or def.
static s32 xmb_int(const u8 *d, u32 n, const char *entry, const char *key, s32 def)
{
    if (!d || n < 0x2C || memcmp(d, "XMB ", 4)) return def;
    u32 ne = lg_be32(d + 4), nv = lg_be32(d + 8), pe = lg_be32(d + 0x18), pv = lg_be32(d + 0x1C);
    u32 s1 = lg_be32(d + 0x24), s2 = lg_be32(d + 0x28);
    if ((u64)pe + (u64)ne * 16 > n || (u64)pv + (u64)nv * 8 > n) return def;
    for (u32 i = 0; i < ne; i++) {
        const u8 *e = d + pe + i * 16;
        if (strcmp(xmb_str(d, n, s1, lg_be32(e)), entry)) continue;
        u32 nexp = (u32)e[4] << 8 | e[5], first = (u32)e[8] << 8 | e[9];
        for (u32 k = 0; k < nexp && first + k < nv; k++) {
            const u8 *v = d + pv + (first + k) * 8;
            if (!strcmp(xmb_str(d, n, s1, lg_be32(v)), key)) return (s32)strtol(xmb_str(d, n, s2, lg_be32(v + 4)), NULL, 10);
        }
    }
    return def;
}

// A stage draw whose material has a fog (NU_fogParams {start, end, min, max} with max > 0), lit by light set `set` (the
// folder's model.xmb lightset number + 1: set 0 is the fighters'). The draw takes RM_FOG.
static void stage_fog_add(Sm4shStageModel *m, const Sm4shNudMat *mat, u32 draw, u32 set, RmDraw *d)
{
    const Sm4shNudProp *fp = sm4sh_nud_prop(mat, "NU_fogParams");
    if (!fp || fp->n < 4 || !(fp->v[3] > 0.0F) || set >= S4FOG_SETS) return;
    struct Sm4shStageFog *f = stage_fog(m);
    if (f->n == f->cap) {
        f->cap = f->cap ? f->cap * 2 : 64;
        f->d = realloc(f->d, sizeof *f->d * f->cap);
    }
    Sm4shStageFogDraw *o = &f->d[f->n++];
    memset(o, 0, sizeof *o);
    o->draw = draw, o->set = (u8)set;
    memcpy(o->p, fp->v, sizeof o->p);
    d->flags |= RM_FOG;
}

// light.bin's per-set fog {u8 flag, RGB8} of every frame (the layout sm4sh_stage_light_parse reads).
static void stage_fog_anim(Sm4shStageModel *m, const u8 *d, u32 n)
{
    if (!m->fog || !d || n < 0x24 || memcmp(d, "LIGH", 4)) return;
    u32 ver = lg_be32(d + 4), frames = lg_be32(d + 8), at = ver == 5 ? 16 : 12, tpf = ver == 5 ? lg_be32(d + 12) : 1;
    const u32 fsz = S4FOG_SETS * (4 * 28 + 4) + 16;
    if ((ver != 4 && ver != 5) || !frames || frames > 100000 || at + 4 > n) return;
    u32 off0 = lg_be32(d + at);
    if ((u64)off0 + (u64)frames * fsz > n) return;
    struct Sm4shStageFog *f = m->fog;
    f->frames = frames, f->tpf = tpf ? tpf : 1;
    f->anim = malloc((size_t)frames * S4FOG_SETS * 4);
    for (u32 fr = 0; fr < frames; fr++)
        for (u32 s = 0; s < S4FOG_SETS; s++) memcpy(f->anim + ((size_t)fr * S4FOG_SETS + s) * 4, d + off0 + fr * fsz + s * 116 + 112, 4);
}

// light_set_param.bin's fog sets (group 2: 17 entries {hue, saturation, value}; entry 0 the fighters', 1..16 the stage's).
static void stage_fog_fixed(Sm4shStageModel *m, const u8 *d, u32 n)
{
    Sm4shParams p;
    if (!m->fog || !d || !sm4sh_params_parse(d, n, &p)) return;
    struct Sm4shStageFog *f = m->fog;
    if (p.ngroups > 2 && p.g[2].count >= S4FOG_SETS && p.g[2].per_entry >= 3) {
        for (u32 s = 0; s < S4FOG_SETS; s++) {
            const Sm4shParamValue *h = sm4sh_param_at(&p, 2, s, 0), *sa = sm4sh_param_at(&p, 2, s, 1), *v = sm4sh_param_at(&p, 2, s, 2);
            hsv_rgb(h ? h->f : 0.0F, sa ? sa->f : 0.0F, v ? v->f : 1.0F, f->fixed[s]);
        }
        f->have_fixed = true;
    }
    sm4sh_params_free(&p);
}

const Sm4shStageFogDraw *sm4sh_stage_fog_eval(Sm4shStageModel *m, f32 ticks, u32 *n)
{
    struct Sm4shStageFog *f = m ? m->fog : NULL;
    *n = 0;
    if (!f || !f->n || (!f->anim && !f->have_fixed)) return NULL;
    f32 col[S4FOG_SETS][3];
    bool on[S4FOG_SETS];
    if (f->anim) {   // the frames linear between, looping (as sm4sh_stage_light_at)
        f32 fr = ticks / (f32)f->tpf;
        fr -= floorf(fr / (f32)f->frames) * (f32)f->frames;
        u32 a = (u32)fr % f->frames, b = (a + 1) % f->frames;
        f32 t = fr - floorf(fr);
        for (u32 s = 0; s < S4FOG_SETS; s++) {
            const u8 *ca = f->anim + ((size_t)a * S4FOG_SETS + s) * 4, *cb = f->anim + ((size_t)b * S4FOG_SETS + s) * 4;
            on[s] = ca[0] != 0;
            for (int c = 0; c < 3; c++) col[s][c] = ((f32)ca[1 + c] + ((f32)cb[1 + c] - (f32)ca[1 + c]) * t) / 255.0F;
        }
    } else {
        for (u32 s = 0; s < S4FOG_SETS; s++) on[s] = true, memcpy(col[s], f->fixed[s], sizeof col[s]);
    }
    for (u32 i = 0; i < f->n; i++) {
        Sm4shStageFogDraw *o = &f->d[i];
        o->on = on[o->set];
        memcpy(o->rgb, col[o->set], sizeof o->rgb);
    }
    *n = f->n;
    return f->d;
}

static void stage_fog_free(struct Sm4shStageFog *f)
{
    if (!f) return;
    free(f->d);
    free(f->anim);
    free(f);
}

// --- lens flare (claim sm4sh.stage.lens-flare) ---

#define S4FLARE_MAX 16
// The flare's axis: an element at t sits at S (1 - k t), S the sun's NDC (fitted to the game's Pilotwings frames: tier 4)
#define S4FLARE_AXIS 2.587F

// render/render_param.bin's flare (group 3 field 66 on, fields 5..7 the sun's world position; group 4's values as 16 records
// {t, type, width, height}) and render/lens_flare's NUD: element k is mesh k, a 10-unit sprite. Each mesh becomes a part of
// its own palette slot, its vertices as modelled, additive (the game's src alpha, one).
static void stage_flare_import(Sm4shFs *fs, const char *dir, Sm4shStageModel *m)
{
    u32 n = 0;
    u8 *b = rd(fs, &n, "%s/render/render_param.bin", dir);
    Sm4shParams p;
    if (!b || !sm4sh_params_parse(b, n, &p)) {
        free(b);
        return;
    }
    free(b);
    const Sm4shParamValue *on = sm4sh_param_at(&p, 3, 0, 66);
    Sm4shStageFlare *f = NULL;
    if (on && on->i == 1 && p.ngroups > 4 && p.g[4].nvalues >= S4FLARE_MAX * 4) {
        f = calloc(1, sizeof *f);
        for (u32 k = 0; k < 3; k++) {
            const Sm4shParamValue *s = sm4sh_param_at(&p, 3, 0, 5 + k);
            f->sun[k] = s && s->type == SM4SH_P_F32 ? s->f : 0.0F;
        }
        const Sm4shParamGroup *g = &p.g[4];
        for (u32 e = 0; e < S4FLARE_MAX; e++)
            for (u32 k = 0; k < 4; k++) {
                const Sm4shParamValue *v = &g->v[e * 4 + k];
                f->el[e][k] = v->type == SM4SH_P_F32 ? v->f : (f32)v->i;
            }
    }
    sm4sh_params_free(&p);
    if (!f) return;
    u32 nn = 0, tn = 0;
    u8 *nb = rd(fs, &nn, "%s/render/lens_flare/model.nud", dir), *tb = rd(fs, &tn, "%s/render/lens_flare/model.nut", dir);
    Sm4shNud nud;
    Sm4shNut nut;
    memset(&nud, 0, sizeof nud);
    memset(&nut, 0, sizeof nut);
    char err[128];
    rm_init(&f->rm);
    Sm4shModelStats st;
    memset(&st, 0, sizeof st);
    if (nb && tb && sm4sh_nud_parse(nb, nn, &nud, err, sizeof err) && sm4sh_nut_parse(tb, tn, &nut, err, sizeof err)) {
        for (u32 i = 0; i < nud.nmeshes && f->n < S4FLARE_MAX; i++) {
            const Sm4shNudMesh *me = &nud.mesh[i];
            u32 part = rm_part_begin(&f->rm);
            for (u32 j = 0; j < me->npolys; j++) {
                const Sm4shNudPoly *q = &me->poly[j];
                if (!q->v || !q->ntri || !q->nmat || !q->mat[0].ntex) continue;
                RmDraw *d = rm_push_draw(&f->rm);
                material_draw(&f->rm, d, q, &nut, &st, NULL);
                d->tex[0] = texture_of(&f->rm, &nut, q->mat[0].tex[0].hash, &st);   // (its flags name no diffuse map)
                d->wrap[0][0] = d->wrap[0][1] = RM_WRAP_CLAMP;
                d->flags = (d->flags & ~(u32)(RM_CULL_BACK | RM_CULL_FRONT | RM_ALPHA_TEST | RM_PIXEL | RM_FOG | RM_ZTEST | RM_ZWRITE)) | RM_BLEND;
                d->blend_src = RM_BF_SRC_ALPHA, d->blend_dst = RM_BF_ONE, d->layer = 1, d->chan = RM_CHAN_VTX;   // unlit: texture x vertex colour
                d->first = f->rm.nv;
                d->count = q->ntri * 3;
                RmVertex *out = rm_push_verts(&f->rm, q->ntri * 3);
                for (u32 t = 0; t < q->ntri; t++)
                    for (int c = 0; c < 3; c++) {
                        const Sm4shNudVertex *v = &q->v[q->tri[t][c]];
                        RmVertex *o = &out[t * 3 + c];
                        memset(o, 0, sizeof *o);
                        o->pos[0] = v->pos[0], o->pos[1] = v->pos[1], o->pos[2] = 0.0F;
                        vtx_attrs(o, v);
                        o->bone = (u16)part;
                    }
            }
            rm_part_end(&f->rm, part);
            f->n++;
        }
    }
    sm4sh_nud_free(&nud);
    sm4sh_nut_free(&nut);
    free(nb), free(tb);
    if (SM_ENV_ONCE("SM4SH_STAGE_DEBUG"))
        fprintf(stderr, "stage %s: lens flare %u elements, %u draws, %u textures, sun (%.0f %.0f %.0f), draw 0 flags %x stages %u tex %d\n",
                dir, f->n, f->rm.nd, f->rm.nt, (double)f->sun[0], (double)f->sun[1], (double)f->sun[2], f->rm.nd ? f->rm.d[0].flags : 0,
                f->rm.nd ? f->rm.d[0].nstages : 0, f->rm.nd ? f->rm.d[0].tex[0] : -1);
    if (!f->n || !f->rm.nd) {
        rm_free(&f->rm);
        free(f);
        return;
    }
    m->flare = f;
}

// The sun glare's quad (sm4sh_stage_glare_eval): -1 .. 1, its texture the game's falloff 1.034 x (1 - r) (r 1 at the quad's edge), unlit,
// texture x vertex colour (white) x the view's tint, added.
static void stage_set(RmStage *g, u8 a, u8 b, u8 c, u8 d, u8 aa, u8 ab, u8 ac, u8 ad, s8 map);

static RmModel *stage_glare_model(void)
{
    RmModel *rm = calloc(1, sizeof *rm);
    rm_init(rm);
    enum { W = 128 };
    u8 *px = malloc(W * W * 4);
    for (u32 y = 0; y < W; y++)
        for (u32 x = 0; x < W; x++) {
            const f32 u = ((f32)x + 0.5F) / W * 2.0F - 1.0F, v = ((f32)y + 0.5F) / W * 2.0F - 1.0F;
            const f32 g = clampf(1.034F * (1.0F - sqrtf(u * u + v * v)), 0.0F, 1.0F);
            u8 *o = px + 4 * (y * W + x);
            o[0] = o[1] = o[2] = (u8)(g * 255.0F + 0.5F), o[3] = 255;
        }
    const s32 t = rm_add_texture(rm, 0x6C4E1u, W, W, px);
    const u32 part = rm_part_begin(rm);
    RmDraw *d = rm_push_draw(rm);
    memset(d, 0, sizeof *d);
    for (int k = 0; k < RM_MAPS; k++) d->tex[k] = -1, d->texmtx[k][0] = d->texmtx[k][4] = 1.0F;
    d->tex[0] = t, d->wrap[0][0] = d->wrap[0][1] = RM_WRAP_CLAMP;
    d->flags = RM_STAGED | RM_BLEND, d->blend_src = RM_BF_ONE, d->blend_dst = RM_BF_ONE, d->layer = 1, d->chan = RM_CHAN_VTX;
    stage_set(&d->stage[0], RM_IN_ZERO, RM_IN_RAS0C, RM_IN_TEXC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE, 0);
    d->nstages = 1;
    d->first = rm->nv, d->count = 6;
    RmVertex *o = rm_push_verts(rm, 6);
    static const f32 kC[6][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, -1 }, { 1, 1 }, { -1, 1 } };
    for (int k = 0; k < 6; k++) {
        memset(&o[k], 0, sizeof o[k]);
        o[k].pos[0] = kC[k][0], o[k].pos[1] = kC[k][1];
        o[k].uv0[0] = (kC[k][0] + 1.0F) * 0.5F, o[k].uv0[1] = (1.0F - kC[k][1]) * 0.5F;
        o[k].color[0] = o[k].color[1] = o[k].color[2] = o[k].color[3] = 255;
        o[k].bone = (u16)part;
    }
    rm_part_end(rm, part);
    return rm;
}

bool sm4sh_stage_glare_eval(const Sm4shStageModel *m, f32 ticks, const f32 *vp, f32 aspect, struct Mat43 *pal, f32 rgb[3])
{
    const Sm4shStageLight *l = m ? m->light : NULL;
    if (!l || !l->glare_rgb || !m->glare || !l->frames || aspect <= 0.0F) return false;
    f32 fr = ticks / (f32)l->ticks_per_frame;
    fr = fmodf(fr < 0.0F ? 0.0F : fr, (f32)l->frames);
    const u32 f0 = (u32)fr, f1 = f0 + 1 < l->frames ? f0 + 1 : 0;
    const f32 t = fr - (f32)f0;
    f32 P[4] = { 0, 0, 0, 1.0F }, c[4];
    for (int k = 0; k < 3; k++) {
        rgb[k] = ((f32)l->glare_rgb[f0 * 3 + k] * (1.0F - t) + (f32)l->glare_rgb[f1 * 3 + k] * t) / 255.0F;
        P[k] = l->glare_sun[f0 * 3 + k] * (1.0F - t) + l->glare_sun[f1 * 3 + k] * t;
    }
    if (rgb[0] + rgb[1] + rgb[2] < 0.004F) return false;
    for (int r = 0; r < 4; r++) c[r] = vp[r] * P[0] + vp[4 + r] * P[1] + vp[8 + r] * P[2] + vp[12 + r] * P[3];
    if (!(c[3] > 0.0F)) return false;
    const f32 sx = c[0] / c[3], sy = c[1] / c[3], rx = 0.466F, ry = 0.466F * aspect;   // (d in NDC x units, y x 9/16 at 16:9)
    if (sx - rx > 1.0F || sx + rx < -1.0F || sy - ry > 1.0F || sy + ry < -1.0F) return false;
    memset(pal, 0, sizeof *pal);
    pal->m[0][0] = rx, pal->m[1][1] = ry, pal->m[3][0] = sx, pal->m[3][1] = sy;
    return true;
}

u32 sm4sh_stage_flare_eval(const Sm4shStageModel *m, const f32 *vp, f32 aspect, struct Mat43 *pal, f32 *vis)
{
    const Sm4shStageFlare *f = m ? m->flare : NULL;
    *vis = 0.0F;
    if (!f || aspect <= 0.0F) return 0;
    f32 P[4] = { f->sun[0], f->sun[1], f->sun[2], 1.0F }, c[4];
    for (int r = 0; r < 4; r++) c[r] = vp[r] * P[0] + vp[4 + r] * P[1] + vp[8 + r] * P[2] + vp[12 + r] * P[3];
    if (!(c[3] > 0.0F)) return 0;
    f32 sx = c[0] / c[3], sy = c[1] / c[3];
    // shown while the sun is near the screen (tier 4: the game's own visibility is an occlusion query's result, not read)
    f32 off = fmaxf(fabsf(sx), fabsf(sy));
    *vis = off <= 1.3F ? 1.0F : off >= 1.8F ? 0.0F : (1.8F - off) / 0.5F;
    if (*vis <= 0.0F) return 0;
    f32 ang = atan2f(-sy, -sx * aspect) + 1.5707964F;   // the axis' direction (pixels) turned a quarter: type 1 elements
    f32 ca = cosf(ang), sa = sinf(ang);
    for (u32 k = 0; k < f->n; k++) {
        const f32 *e = f->el[k];
        // sizes in pixels of a 1080-line screen per mesh unit / 10 (the game's matrix: width / 960, height / 540 at 16:9)
        f32 w = e[2] / 540.0F, h = e[3] / 540.0F, cr = e[1] > 0.5F ? ca : 1.0F, sr = e[1] > 0.5F ? sa : 0.0F;
        Mat43 *o = &pal[k];
        memset(o, 0, sizeof *o);
        o->m[0][0] = cr * w / aspect, o->m[0][1] = sr * w;
        o->m[1][0] = -sr * h / aspect, o->m[1][1] = cr * h;
        o->m[3][0] = sx * (1.0F - S4FLARE_AXIS * e[0]), o->m[3][1] = sy * (1.0F - S4FLARE_AXIS * e[0]);
    }
    return f->n;
}

static void hsv_rgb(f32 h, f32 s, f32 v, f32 *o)
{
    h = fmodf(h, 360.0F);
    if (h < 0.0F) h += 360.0F;
    f32 c = v * s, x = c * (1.0F - fabsf(fmodf(h / 60.0F, 2.0F) - 1.0F)), m = v - c;
    f32 r = 0, g = 0, b = 0;
    if (h < 60) r = c, g = x;
    else if (h < 120) r = x, g = c;
    else if (h < 180) g = c, b = x;
    else if (h < 240) g = x, b = c;
    else if (h < 300) r = x, b = c;
    else r = c, b = x;
    o[0] = r + m, o[1] = g + m, o[2] = b + m;
}

void sm4sh_stage_light_at(const Sm4shStageLight *l, f32 ticks, Sm4shLightNow *out)
{
    memset(out, 0, sizeof *out);
    if (l && l->fixed && l->now) {
        *out = *l->now;
        return;
    }
    if (!l || !l->frames) return;
    f32 fr = ticks / (f32)l->ticks_per_frame;
    fr = fmodf(fr < 0.0F ? 0.0F : fr, (f32)l->frames);
    u32 f0 = (u32)fr, f1 = f0 + 1 < l->frames ? f0 + 1 : 0;
    f32 t = fr - (f32)f0;
    f32 *rgb[5] = { out->fres_sky, out->fres_ground, out->amb_sky, out->amb_ground, out->refl };
    for (int k = 0; k < 5; k++)
        for (int c = 0; c < 3; c++)
            rgb[k][c] = l->rgb[k] ? ((f32)l->rgb[k][f0 * 3 + c] * (1.0F - t) + (f32)l->rgb[k][f1 * 3 + c] * t) / 255.0F : 0.0F;
    for (u32 i = 0; i < 4; i++) {
        const f32 *a = l->fighter + (f0 * 4 + i) * 7, *b = l->fighter + (f1 * 4 + i) * 7;
        if (a[0] < 0.5F) continue;
        f32 dir[3], ca[3], cb[3];
        for (int c = 0; c < 3; c++) dir[c] = a[1 + c] * (1.0F - t) + b[1 + c] * t;
        f32 len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        hsv_rgb(a[4], a[5], a[6], ca);
        hsv_rgb(b[4], b[5], b[6], cb);
        if (len < 1e-6F || (ca[0] + ca[1] + ca[2] <= 0.0F && cb[0] + cb[1] + cb[2] <= 0.0F)) continue;
        u32 k = out->n++;
        for (int c = 0; c < 3; c++) out->to_light[k][c] = -dir[c] / len, out->col[k][c] = ca[c] * (1.0F - t) + cb[c] * t;
    }
}

// ref: the game's stage vertex shaders (shader/texas_cross.nsh; read from Cemu's translation of the programs Battlefield's draws use, with the
// uniform names of their GX2 headers): light = FB1.ambientColor + the sum over three lights of lightDirColor_i x clamp(N . -lightDir_i, 0, 1);
// the colour = texture x NU_diffuseColor x light x vertex colour, in gamma space. A draw's FB1 is its model folder's light set: lights 0 .. 2
// of the set are lightDirColor1 .. 3 with their directions, light 3's colour is ambientColor (claim sm4sh.stage.light-sets).
bool sm4sh_stage_light_set_at(const Sm4shStageLight *l, f32 ticks, u32 set, Sm4shLightSetNow *out)
{
    memset(out, 0, sizeof *out);
    if (!l || l->fixed || !l->frames || !l->sets || set >= SM4SH_LIGHT_SETS) return false;
    f32 fr = ticks / (f32)l->ticks_per_frame;
    fr = fmodf(fr < 0.0F ? 0.0F : fr, (f32)l->frames);
    u32 f0 = (u32)fr, f1 = f0 + 1 < l->frames ? f0 + 1 : 0;
    f32 t = fr - (f32)f0;
    for (u32 i = 0; i < 4; i++) {
        const f32 *a = l->sets + ((f0 * SM4SH_LIGHT_SETS + set) * 4u + i) * 7, *b = l->sets + ((f1 * SM4SH_LIGHT_SETS + set) * 4u + i) * 7;
        f32 ca[3], cb[3], dir[3];
        hsv_rgb(a[4], a[5], a[6], ca);
        hsv_rgb(b[4], b[5], b[6], cb);
        if (i == 3) {
            for (int c = 0; c < 3; c++) out->amb[c] = ca[c] * (1.0F - t) + cb[c] * t;
            break;
        }
        for (int c = 0; c < 3; c++) dir[c] = a[1 + c] * (1.0F - t) + b[1 + c] * t;
        f32 len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        if (a[0] < 0.5F || len < 1e-6F) continue;   // (off: the colour stays 0)
        for (int c = 0; c < 3; c++) out->to_light[i][c] = -dir[c] / len, out->col[i][c] = ca[c] * (1.0F - t) + cb[c] * t;
    }
    return true;
}

void sm4sh_stage_model_free(Sm4shStageModel *m)
{
    if (m->light) sm4sh_stage_light_free(m->light), free(m->light);
    struct Sm4shStageAnim *an = m->anim;
    if (an) {
        for (u32 k = 0; k < an->n; k++) {
            StageAnimModel *a = &an->mdl[k];
            if (a->clip) sm4sh_clip_free(a->clip);
            if (a->sk.bone) sm4sh_skeleton_free(&a->sk);
            free(a->inv0), free(a->world), free(a->pose), free(a->driver);
        }
        free(an->mdl);
        free(an->pal);
        free(an);
    }
    stage_mta_free(m->mta);
    stage_fog_free(m->fog);
    if (m->flare) rm_free(&m->flare->rm), free(m->flare);
    if (m->glare) rm_free(m->glare), free(m->glare);
    rm_free(&m->rm);
    free(m->part_bone);
    free(m->part_set);
    free(m->part_org);
    free(m->part_dummy);
    free(m->parts);
    free(m->bg);
    free(m->model_name);
    free(m->model_first_part);
    free(m->model_nparts);
    memset(m, 0, sizeof *m);
}

// A stage's folder in the archive: stage/melee/<folder>, or an Omega form "end/<Name>": stage/end/<Name>.
void sm4sh_stage_dir(const char *folder, char *out, size_t n)
{
    if (!strncmp(folder, "end/", 4)) snprintf(out, n, "stage/%s", folder);
    else snprintf(out, n, "stage/melee/%s", folder);
}

// One model folder (mdir holds model.nud, .nut, .vbn; omo its animation or NULL), posed by its animation at frame 0 (else
// at rest) and baked to world space; `folder` and `sub` name it (the debug print, the model list).
// An effect model's material (sm4sh_effect_model_import; claim sm4sh.fx.model-material, tier 4: the effect shaders' programs are not
// read): the effect folders' materials (shader ids 0xB0xxxxxx, named "..._AT_ZWRITE_OFF_..._CULLNONE_..._NORMOFF_" in their MTAs) carry
// no diffuse flag, but their first texture is the colour map, moved by NU_effScaleUV / NU_effTransUV; unlit; the colour x the vertex
// colour x NU_effColorGain (rgb up to 2, alpha), here a stage after the program (scale 2, k = gain / 2; alpha x k). Blended ones write no
// depth. Returns the gain stage (0: none).
static u8 effect_material(RmModel *rm, RmDraw *d, const Sm4shNudPoly *p, const Sm4shNut *nut, Sm4shModelStats *st)
{
    if (!p->nmat) return 0;
    const Sm4shNudMat *mt = &p->mat[0];
    d->chan = RM_CHAN_VTX;
    d->flags &= ~(u32)RM_PIXEL;
    d->nrm_tex = d->prm_tex = -1;
    if (d->flags & RM_BLEND) d->flags &= ~(u32)RM_ZWRITE;
    if (d->tex[0] < 0 && mt->ntex && (mt->tex[0].hash >> 24) != 0x10) {
        d->tex[0] = texture_of(rm, nut, mt->tex[0].hash, st);
        d->wrap[0][0] = wrap_of(mt->tex[0].wrap_s);
        d->wrap[0][1] = wrap_of(mt->tex[0].wrap_t);
        nud_mip(d, 0, &mt->tex[0]);
        if (d->tex[0] >= 0 && st->no_diffuse) st->no_diffuse--;
    }
    const Sm4shNudProp *su = sm4sh_nud_prop(mt, "NU_effScaleUV"), *tu = sm4sh_nud_prop(mt, "NU_effTransUV");
    if (su && su->n >= 2) d->texmtx[0][0] = su->v[0], d->texmtx[0][4] = su->v[1];
    if (tu && tu->n >= 2) d->texmtx[0][2] = tu->v[0], d->texmtx[0][5] = tu->v[1];
    const Sm4shNudProp *g = sm4sh_nud_prop(mt, "NU_effColorGain");
    if (!g || g->n < 4 || d->nstages == 0 || d->nstages >= RM_STAGES) return 0;
    const u8 prev = d->nstages - 1;
    RmStage *s = &d->stage[d->nstages];
    memset(s, 0, sizeof *s);
    s->cin[0] = RM_IN_ZERO, s->cin[1] = (u8)(RM_IN_STAGEC + prev), s->cin[2] = RM_IN_KC, s->cin[3] = RM_IN_ZERO;
    s->ain[0] = RM_IN_ZERO, s->ain[1] = (u8)(RM_IN_STAGEA + prev), s->ain[2] = RM_IN_KA, s->ain[3] = RM_IN_ZERO;
    s->cscale = RM_SCALE_2, s->cclamp = s->aclamp = 1, s->map = -1;
    for (int c = 0; c < 3; c++) s->k[c] = (u8)(clampf(g->v[c] * 0.5F, 0.0F, 1.0F) * 255.0F + 0.5F);
    s->k[3] = (u8)(clampf(g->v[3], 0.0F, 1.0F) * 255.0F + 0.5F);
    return d->nstages++;
}

// A cube texture's colour in world direction r (GX2 / GL face order +X -X +Y -Y +Z -Z and face axes), the faces RGBA8 w x w.
static void cube_at(u8 *const face[6], u32 w, const f32 r[3], f32 out[3])
{
    const f32 ax = fabsf(r[0]), ay = fabsf(r[1]), az = fabsf(r[2]);
    u32 f;
    f32 sc, tc, ma;
    if (ax >= ay && ax >= az) f = r[0] > 0.0F ? 0 : 1, ma = ax, sc = r[0] > 0.0F ? -r[2] : r[2], tc = -r[1];
    else if (ay >= az) f = r[1] > 0.0F ? 2 : 3, ma = ay, sc = r[0], tc = r[1] > 0.0F ? r[2] : -r[2];
    else f = r[2] > 0.0F ? 4 : 5, ma = az, sc = r[2] > 0.0F ? r[0] : -r[0], tc = -r[1];
    f32 u = (sc / ma + 1.0F) * 0.5F * (f32)w - 0.5F, v = (tc / ma + 1.0F) * 0.5F * (f32)w - 0.5F;
    u = clampf(u, 0.0F, (f32)w - 1.0F), v = clampf(v, 0.0F, (f32)w - 1.0F);
    const u32 x0 = (u32)u, y0 = (u32)v, x1 = x0 + 1 < w ? x0 + 1 : x0, y1 = y0 + 1 < w ? y0 + 1 : y0;
    const f32 fx = u - (f32)x0, fy = v - (f32)y0;
    for (int c = 0; c < 3; c++) {
        const f32 a = face[f][4 * (y0 * w + x0) + c] * (1.0F - fx) + face[f][4 * (y0 * w + x1) + c] * fx;
        const f32 b = face[f][4 * (y1 * w + x0) + c] * (1.0F - fx) + face[f][4 * (y1 * w + x1) + c] * fx;
        out[c] = (a * (1.0F - fy) + b * fy) / 255.0F;
    }
}

// The reflection programs' cube (claim sm4sh.stage.reflection: a material texture past the first that the .nut holds as a 64x64 cube)
// as a 128x128 sphere map for RM_TG_SPHERE: the texel of eye-space normal n holds the cube at the view ray reflected about n (the match
// camera looks down -z with little turn: eye space stands for world space). The cube's six faces are GX2 slices (gx2_decode_rgba_slice).
// SM4SH_CUBE_DUMP=<dir>: the faces in a row as cube_<hash>.ppm. -1: no cube.
static s32 cube_sphere_of(RmModel *rm, const Sm4shNut *nut, u32 hash, Sm4shModelStats *st)
{
    const u32 kb[2] = { hash, 0x5EF1C7u };
    const u32 key = rm_hash(0x811C9DC5u, kb, sizeof kb);
    s32 have = rm_find_texture(rm, key);
    if (have >= 0) return have;
    const s32 i = sm4sh_nut_find(nut, hash);
    if (i < 0 || nut->tex[i].surf.dim != 3 || nut->tex[i].surf.depth != 6 || nut->tex[i].width != nut->tex[i].height) return -1;
    const Sm4shNutTex *t = &nut->tex[i];
    u8 *face[6] = { 0 };
    bool ok = true;
    for (u32 f = 0; f < 6 && ok; f++) {
        face[f] = gx2_decode_rgba_slice(&t->surf, t->image, t->image_size, f);
        ok = face[f] != NULL;
        if (ok && t->bgra)
            for (u32 k = 0; k < (u32)t->width * t->height; k++) {
                const u8 r = face[f][4 * k];
                face[f][4 * k] = face[f][4 * k + 2], face[f][4 * k + 2] = r;
            }
    }
    s32 out = -1;
    if (ok) {
        enum { W = 128 };
        u8 *rgba = malloc(W * W * 4);
        for (u32 y = 0; y < W; y++)
            for (u32 x = 0; x < W; x++) {
                f32 nx = ((f32)x + 0.5F) / W * 2.0F - 1.0F, ny = 1.0F - ((f32)y + 0.5F) / W * 2.0F, l2 = nx * nx + ny * ny;
                if (l2 > 1.0F) nx /= sqrtf(l2), ny /= sqrtf(l2), l2 = 1.0F;
                const f32 nz = sqrtf(1.0F - l2);
                const f32 r[3] = { 2.0F * nz * nx, 2.0F * nz * ny, 2.0F * nz * nz - 1.0F };
                f32 c[3];
                cube_at(face, t->width, r, c);
                u8 *o = rgba + 4 * (y * W + x);
                for (int k = 0; k < 3; k++) o[k] = (u8)(clampf(c[k], 0.0F, 1.0F) * 255.0F + 0.5F);
                o[3] = 255;
            }
        st->textures++;
        out = rm_add_texture(rm, key, W, W, rgba);
        const char *dump = SM_ENV_ONCE("SM4SH_CUBE_DUMP");
        char pth[256];
        snprintf(pth, sizeof pth, "%s/cube_%08x.ppm", dump ? dump : ".", hash);
        FILE *fp = dump ? fopen(pth, "wb") : NULL;
        if (fp) {
            const u32 w = t->width;
            fprintf(fp, "P6 %u %u 255\n", w * 6, w);
            for (u32 y = 0; y < w; y++)
                for (u32 f = 0; f < 6; f++)
                    for (u32 x = 0; x < w; x++) fwrite(face[f] + 4 * (y * w + x), 1, 3, fp);
            fclose(fp);
        }
    }
    for (u32 f = 0; f < 6; f++) free(face[f]);
    return out;
}

// The stage's reflection cube map (render/refection_cubemap.nut, else the global render/ one) as six face means into L->refl_cube
// (claim sm4sh.model.reflection): the fighters' reflection programs read it in the reflected direction (mesh_gl.c, u_s4cube), where the
// ambient hemisphere stood in before (Bayonetta's guns, NU_reflectionColor 4.5, screened toward white on the dark stages: BAYO-FX).
static void stage_refl_cube(Sm4shFs *fs, const char *dir, Sm4shStageLight *L)
{
    char p[192];
    u32 n = 0;
    snprintf(p, sizeof p, "%s/render/refection_cubemap.nut", dir);
    u8 *b = sm4sh_fs_read(fs, p, &n);
    if (!b) b = sm4sh_fs_read(fs, "render/refection_cubemap.nut", &n);
    if (!b) return;
    Sm4shNut nut;
    char err[128];
    if (sm4sh_nut_parse(b, n, &nut, err, sizeof err)) {
        for (u32 i = 0; i < nut.ntex; i++) {
            const Sm4shNutTex *t = &nut.tex[i];
            if (t->surf.dim != 3 || t->surf.depth != 6 || !t->width || t->width != t->height) continue;
            bool ok = true;
            for (u32 f = 0; f < 6 && ok; f++) {
                u8 *px = gx2_decode_rgba_slice(&t->surf, t->image, t->image_size, f);
                ok = px != NULL;
                if (!ok) break;
                f64 sum[3] = { 0, 0, 0 };
                const u32 np = (u32)t->width * t->height;
                for (u32 k = 0; k < np; k++)
                    for (int c = 0; c < 3; c++) sum[c] += px[4 * k + (t->bgra ? 2 - c : c)];
                for (int c = 0; c < 3; c++) L->refl_cube[f][c] = (f32)(sum[c] / ((f64)np * 255.0));
                L->refl_cube[f][3] = 1.0F;
                free(px);
            }
            if (!ok) memset(L->refl_cube, 0, sizeof L->refl_cube);
            break;
        }
        sm4sh_nut_free(&nut);
    }
    free(b);
}

// The material's cube (its texture index past the first, -1 none).
static s32 material_cube(const Sm4shNudMat *mt, const Sm4shNut *nut)
{
    for (u32 q = 1; q < mt->ntex; q++) {
        const s32 k = sm4sh_nut_find(nut, mt->tex[q].hash);
        if (k >= 0 && nut->tex[k].surf.dim == 3) return (s32)q;
    }
    return -1;
}

// One stage: out = d + (1 - c) a + c b (colour), alpha `ain` likewise; no texture unless map >= 0.
static void stage_set(RmStage *g, u8 a, u8 b, u8 c, u8 d, u8 aa, u8 ab, u8 ac, u8 ad, s8 map)
{
    memset(g, 0, sizeof *g);
    g->cin[0] = a, g->cin[1] = b, g->cin[2] = c, g->cin[3] = d;
    g->ain[0] = aa, g->ain[1] = ab, g->ain[2] = ac, g->ain[3] = ad;
    g->map = map, g->cclamp = g->aclamp = 1;
}

// The reflection term's stages from colour stage c (its alpha the mask, or 1 - it with `inv`): x = the sphere map (map 2) x the mask x
// k (NU_reflectionParams.x, at most 4), then the screen blend c + x (1 - c). Returns the index of the blend's stage.
static u8 refl_stages(RmDraw *d, u8 c, bool inv, f32 k)
{
    const u8 n = d->nstages;
    if (inv) stage_set(&d->stage[n], RM_IN_TEXC, RM_IN_ZERO, (u8)(RM_IN_STAGEA + c), RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE, 2);
    else stage_set(&d->stage[n], RM_IN_ZERO, RM_IN_TEXC, (u8)(RM_IN_STAGEA + c), RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE, 2);
    stage_set(&d->stage[n + 1], RM_IN_ZERO, (u8)(RM_IN_STAGEC + n), RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE, -1);
    d->stage[n + 1].cscale = RM_SCALE_4;
    d->stage[n + 1].k[0] = d->stage[n + 1].k[1] = d->stage[n + 1].k[2] = (u8)(clampf(k * 0.25F, 0.0F, 1.0F) * 255.0F + 0.5F);
    stage_set(&d->stage[n + 2], (u8)(RM_IN_STAGEC + c), RM_IN_ONE, (u8)(RM_IN_STAGEC + n + 1), RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO,
              (u8)(RM_IN_STAGEA + c), -1);
    d->nstages = n + 3;
    return n + 2;
}

static void refl_bind(RmDraw *d, s32 t)
{
    d->tex[2] = t, d->texgen[2] = RM_TG_SPHERE, d->wrap[2][0] = d->wrap[2][1] = RM_WRAP_CLAMP;
    d->texmtx[2][0] = d->texmtx[2][4] = 1.0F;
}

// A reflection program's draw (claim sm4sh.stage.reflection; Cemu's translation of Battlefield's platform program): the colour
// c = colour map x NU_diffuseColor; x = the colour map's alpha x the cube at the reflected ray x the vertex program's factor; the pixel
// max(c, c + x (1 - c)) x the light. Here the chain's light read (its RAS0 input) is lifted to a stage at the end, the reflection term
// before it, its factor NU_reflectionParams.x (fitted: Battlefield's platforms by day, game | ours within 0.03; at dawn they stay too
// dark: graphics.md). False: not a reflection material, or no room.
static bool stage_reflection(RmModel *rm, RmDraw *d, const Sm4shNudMat *mt, const Sm4shNut *nut, Sm4shModelStats *st)
{
    const s32 ci = material_cube(mt, nut);
    if (ci < 0 || d->tex[2] >= 0 || d->nstages == 0 || d->nstages + 4 > RM_STAGES || d->chan != RM_CHAN_LIT_VTX) return false;
    s32 lit = -1;   // the stage that reads the light
    for (u32 k = 0; k < d->nstages && lit < 0; k++)
        if (d->stage[k].cin[1] == RM_IN_RAS0C) lit = (s32)k;
    if (lit < 0) return false;
    const s32 t = cube_sphere_of(rm, nut, mt->tex[ci].hash, st);
    if (t < 0) return false;
    refl_bind(d, t);
    const Sm4shNudProp *rp = sm4sh_nud_prop(mt, "NU_reflectionParams");
    RmStage *L = &d->stage[lit];
    L->cin[1] = RM_IN_ONE;
    if (L->ain[1] == RM_IN_RAS0A) L->ain[1] = RM_IN_ONE;
    const u8 c = d->nstages - 1, s = refl_stages(d, c, false, rp && rp->n >= 1 ? rp->v[0] : 1.0F);
    stage_set(&d->stage[d->nstages], RM_IN_ZERO, RM_IN_RAS0C, (u8)(RM_IN_STAGEC + s), RM_IN_ZERO, RM_IN_ZERO, RM_IN_RAS0A, (u8)(RM_IN_STAGEA + s),
              RM_IN_ZERO, -1);   // x the light
    d->nstages++;
    return true;
}

// A water program (NU_dualNormalScrollParams with a cube: Wuhu Island's sea, a2e15c05 / a3215c05; claim sm4sh.stage.water): its first
// texture is the waves' normal map, not a colour (drawn as one, x NU_diffuseColor, the sea went the map's deep blue); the colour is
// NU_diffuseColor (the game's turquoise), the sky's cube screen-blended over it, the light, and the glints where the waves' normals
// tilt (the map's red past 0.5, x 4, added at 0.5: by eye against the normal form's frame; the game's glints are a
// highlight off the two scrolled normal maps, not read).
static bool stage_water(RmModel *rm, RmDraw *d, const Sm4shNudMat *mt, const Sm4shNut *nut, Sm4shModelStats *st)
{
    const s32 ci = material_cube(mt, nut);
    const Sm4shNudProp *dc = sm4sh_nud_prop(mt, "NU_diffuseColor"), *rp = sm4sh_nud_prop(mt, "NU_reflectionParams");
    if (ci < 0 || !dc || dc->n < 3 || d->tex[0] < 0 || d->tex[2] >= 0 || !sm4sh_nud_prop(mt, "NU_dualNormalScrollParams")) return false;
    const s32 t = cube_sphere_of(rm, nut, mt->tex[ci].hash, st);
    if (t < 0) return false;
    refl_bind(d, t);
    const f32 glint = 0.5F;
    stage_set(&d->stage[0], RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_KC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_KA, -1);   // the colour
    for (int c = 0; c < 3; c++) d->stage[0].k[c] = (u8)(clampf(dc->v[c], 0.0F, 1.0F) * 255.0F + 0.5F);
    d->stage[0].k[3] = (u8)(clampf(dc->n >= 4 ? dc->v[3] : 1.0F, 0.0F, 1.0F) * 255.0F + 0.5F);
    d->nstages = 1;
    const u8 s = refl_stages(d, 0, false, rp && rp->n >= 1 ? rp->v[0] : 1.0F), l = d->nstages;
    stage_set(&d->stage[l], RM_IN_ZERO, RM_IN_RAS0C, (u8)(RM_IN_STAGEC + s), RM_IN_ZERO, RM_IN_ZERO, RM_IN_RAS0A, RM_IN_STAGEA + 0, RM_IN_ZERO, -1);
    stage_set(&d->stage[l + 1], RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_TEXC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE, 0);   // the glints
    d->stage[l + 1].tswap = RM_SWAP(0, 0, 0, 3), d->stage[l + 1].cbias = RM_BIAS_MHALF, d->stage[l + 1].cscale = RM_SCALE_4;
    stage_set(&d->stage[l + 2], RM_IN_ZERO, (u8)(RM_IN_STAGEC + l + 1), RM_IN_KC, (u8)(RM_IN_STAGEC + l), RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO,
              (u8)(RM_IN_STAGEA + l), -1);
    d->stage[l + 2].k[0] = d->stage[l + 2].k[1] = d->stage[l + 2].k[2] = (u8)(clampf(glint, 0.0F, 1.0F) * 255.0F + 0.5F);
    d->nstages = l + 3;
    return true;
}

// Final Destination's floor (program a7809945, its sides a3809941 without the cube; claim sm4sh.stage.fd-floor): map 0 the stone, its
// alpha the veins' mask; map 1 the lava and map 2 (here map 3) a glow scrolling on the second UV set; the cube. The game's frame shows
// the lit stone with its reflection and the lava glowing in the veins (unlit). The generic two-layer blend drew the stone in the veins
// over lava (a red floor).
static bool fd_floor(RmModel *rm, RmDraw *d, const Sm4shNudPoly *p, const Sm4shNut *nut, Sm4shModelStats *st)
{
    const Sm4shNudMat *mt = &p->mat[0];
    const s32 ci = material_cube(mt, nut);
    if (mt->ntex < 3 || d->tex[0] < 0 || d->tex[1] < 0 || (mt->tex[2].hash >> 24) == 0x10 || d->nstages + 4 > RM_STAGES) return false;
    const s32 t = ci >= 0 ? cube_sphere_of(rm, nut, mt->tex[ci].hash, st) : -1, g = texture_of(rm, nut, mt->tex[2].hash, st);
    if (g < 0) return false;
    if (t >= 0) refl_bind(d, t);
    d->tex[3] = g, d->wrap[3][0] = wrap_of(mt->tex[2].wrap_s), d->wrap[3][1] = wrap_of(mt->tex[2].wrap_t);
    d->texgen[3] = d->texgen[1];
    const Sm4shNudProp *u3 = sm4sh_nud_prop(mt, "NU_colorSampler3UV"), *u2 = sm4sh_nud_prop(mt, "NU_colorSampler2UV");
    if (u3 && u3->n >= 4) d->texmtx[3][0] = u3->v[0], d->texmtx[3][2] = u3->v[2], d->texmtx[3][4] = u3->v[1], d->texmtx[3][5] = u3->v[3];
    if (u2 && u2->n >= 4) d->texmtx[1][0] = u2->v[0], d->texmtx[1][2] = u2->v[2], d->texmtx[1][4] = u2->v[1], d->texmtx[1][5] = u2->v[3];
    const Sm4shNudProp *rp = sm4sh_nud_prop(mt, "NU_reflectionParams");
    d->nstages = 0;
    stage_set(&d->stage[0], RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_TEXC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_TEXA, 0);   // the stone
    d->nstages = 1;
    const u8 s = t >= 0 ? refl_stages(d, 0, true, rp && rp->n >= 1 ? rp->v[0] : 1.0F) : 0;   // its reflection off the veins
    const u8 l = d->nstages;
    stage_set(&d->stage[l], RM_IN_ZERO, RM_IN_RAS0C, (u8)(RM_IN_STAGEC + s), RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE, -1);   // lit
    stage_set(&d->stage[l + 1], RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_TEXC, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE, 1);   // the lava
    stage_set(&d->stage[l + 2], RM_IN_ZERO, RM_IN_TEXC, RM_IN_ONE, (u8)(RM_IN_STAGEC + l + 1), RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ONE, 3);   // + the glow
    stage_set(&d->stage[l + 3], (u8)(RM_IN_STAGEC + l), (u8)(RM_IN_STAGEC + l + 2), RM_IN_STAGEA + 0, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO, RM_IN_ZERO,
              RM_IN_ONE, -1);   // the lava in the veins
    d->nstages = l + 4;
    return true;
}

// The frame count in an OMO's header (u16 at +0x10) or an MTA's (u32 at +8); 0 when unreadable.
static u32 file_frames(Sm4shFs *fs, const char *path, bool omo)
{
    u32 n = 0;
    u8 *b = sm4sh_fs_read(fs, path, &n);
    u32 f = 0;
    if (b && omo && n >= 0x12 && !memcmp(b, "OMO ", 4)) f = (u32)b[0x10] << 8 | b[0x11];
    if (b && !omo && n >= 0x0C && !memcmp(b, "MTA4", 4)) f = be32(b + 8);
    free(b);
    return f;
}

static void stage_part_dir(Sm4shFs *fs, const char *mdir, const char *omo, const char *folder, const char *sub, Sm4shStageModel *m,
                           u32 **near_parts, u32 *nnear, u32 *capnear)
{
    u32 nn = 0, tn = 0, vn = 0, on = 0;
    // (SM4SH_STAGE_NOSETS=1: the stage as it was drawn before its light sets: every material lit by the stand-in light, with the generic
    // highlight and without NU_diffuseColor; models.c sm4sh_stage_draw_sets reads the same switch)
    const Sm4shShaderDb *sdb = SM_ENV_ONCE("SM4SH_STAGE_NOSETS") ? NULL : shader_db(fs);
    u8 *nb = rd(fs, &nn, "%s/model.nud", mdir);
    u8 *tb = rd(fs, &tn, "%s/model.nut", mdir);
    u8 *vb = rd(fs, &vn, "%s/model.vbn", mdir);
    u8 *ob = omo ? rd(fs, &on, "%s", omo) : NULL;
    s32 lightset = 0;   // the folder's light set (model.xmb; the fog's colour: claim sm4sh.stage.fog)
    {
        u32 xn = 0;
        u8 *xb = rd(fs, &xn, "%s/model.xmb", mdir);
        lightset = xmb_int(xb, xn, "lightset", "number", 0);
        if (lightset < 0 || lightset > 15) lightset = 0;
        free(xb);
    }
    Sm4shNud nud;
    Sm4shNut nut;
    Sm4shSkeleton sk;
    memset(&nud, 0, sizeof nud);
    memset(&nut, 0, sizeof nut);
    memset(&sk, 0, sizeof sk);
    char err[256];
    RmMtx34 *world = NULL, *inv = NULL;
    StageAnimModel *anim_mdl = NULL;
    StageMtaCtx mta;
    memset(&mta, 0, sizeof mta);
    if (!nb || !sm4sh_nud_parse(nb, nn, &nud, err, sizeof err)) goto done;
    if (tb && !sm4sh_nut_parse(tb, tn, &nut, err, sizeof err) && SM_ENV_ONCE("SM4SH_STAGE_DEBUG"))
        fprintf(stderr, "stage %s/%s: model.nut: %s\n", folder, sub, err);
    count_nud(&nud, &m->st);
    stage_mta_open(fs, mdir, m, &mta);
    bool have_sk = vb && sm4sh_skeleton_load(vb, vn, &sk);
    u32 nb_ = have_sk ? sk.nbones : 0;
    world = calloc(nb_ ? nb_ : 1, sizeof *world);
    inv = calloc(nb_ ? nb_ : 1, sizeof *inv);
    if (have_sk) {
        RmMtx34 *bind = calloc(nb_, sizeof *bind);
        rest_world(&sk, bind);
        for (u32 j = 0; j < nb_; j++) mtx_inverse(&bind[j], &inv[j]);
        Sm4shClipInfo ci;
        memset(&ci, 0, sizeof ci);
        const Clip *cl = ob ? sm4sh_clip_load(ob, on, &sk, sub, false, &ci) : NULL;
        if (SM_ENV_ONCE("SM4SH_STAGE_DEBUG")) {
            fprintf(stderr, "stage %s/%s: %u bones, omo %u bytes, clip %s (%u frames, %u nodes mapped, %u unmapped)\n", folder, sub,
                    nb_, on, cl ? "ok" : "none", ci.frames, ci.mapped, ci.unmapped);
            for (u32 j = 0; j < nb_ && j < 6; j++)
                fprintf(stderr, "  bone %u %s parent %d r (%.3f %.3f %.3f) rest t (%.1f %.1f %.1f) s (%.2f %.2f %.2f)\n", j, sk.bone[j].name, sk.bone[j].parent, (double)sk.bone[j].r.x, (double)sk.bone[j].r.y, (double)sk.bone[j].r.z,
                        (double)sk.bone[j].t.x, (double)sk.bone[j].t.y, (double)sk.bone[j].t.z, (double)sk.bone[j].s.x,
                        (double)sk.bone[j].s.y, (double)sk.bone[j].s.z);
        }
        if (cl) {
            BonePose *b = calloc(nb_, sizeof *b);
            anim_pose_rest(&sk.core, b);
            anim_pose_apply(cl, 0.0F, b, (u16)nb_);
            pose_world(&sk, b, world);
            free(b);
            // A bone scaled to nothing on the first frame (Final Destination's core grows from 0: dyr_hajimari_core_set) baked its
            // meshes to a point that no later frame could undo (the palette is the frame's pose x the inverse of the baked one): bake
            // such a folder at its bind pose instead
            for (u32 j = 0; j < nb_; j++) {
                RmMtx34 iv;
                if (!mtx_inverse(&world[j], &iv)) {
                    memcpy(world, bind, sizeof *world * nb_);
                    break;
                }
            }
            if (SM_ENV_ONCE("SM4SH_STAGE_CLIPS")) fprintf(stderr, "clip %s/%s: %.0f frames%s\n", folder, sub, (double)cl->length, cl->loops ? " loops" : "");
            // an animated folder (a clip longer than a frame) plays on the stage clock (sm4sh_stage_eval)
            if (cl->length > 1.0F) {
                if (!m->anim) m->anim = calloc(1, sizeof *m->anim);
                struct Sm4shStageAnim *an = m->anim;
                an->mdl = realloc(an->mdl, sizeof *an->mdl * (an->n + 1));
                anim_mdl = &an->mdl[an->n++];
                memset(anim_mdl, 0, sizeof *anim_mdl);
                anim_mdl->sk = sk;
                memset(&sk, 0, sizeof sk);   // owned by the animation now
                anim_mdl->clip = cl;
                anim_mdl->inv0 = malloc(sizeof *anim_mdl->inv0 * nb_);
                for (u32 j = 0; j < nb_; j++) mtx_inverse(&world[j], &anim_mdl->inv0[j]);
                anim_mdl->world = malloc(sizeof *anim_mdl->world * nb_);
                anim_mdl->pose = malloc(sizeof *anim_mdl->pose * nb_);
                anim_mdl->first_part = m->rm.np;
                const StagePhase *ph = stage_phase_of(folder, sub);
                if (ph) anim_mdl->cycle = ph->cycle, anim_mdl->t0 = ph->t0;
            } else {
                sm4sh_clip_free(cl);
            }
        } else {
            memcpy(world, bind, sizeof *world * nb_);
        }
        free(bind);
    }
    m->model_name = realloc(m->model_name, sizeof *m->model_name * (m->nmodels + 1));
    m->model_first_part = realloc(m->model_first_part, sizeof *m->model_first_part * (m->nmodels + 1));
    m->model_nparts = realloc(m->model_nparts, sizeof *m->model_nparts * (m->nmodels + 1));
    snprintf(m->model_name[m->nmodels], sizeof m->model_name[0], "%s", sub);
    m->model_first_part[m->nmodels] = m->rm.np;
    m->model_nparts[m->nmodels] = 0;
    m->nmodels++;
    bool skinned_model = false;   // (a model with skinned meshes: exported at its bind pose, every mesh in the model's space)
    for (u32 i = 0; i < nud.nmeshes; i++) skinned_model |= nud.mesh[i].bone_flag == 4;
    for (u32 i = 0; i < nud.nmeshes; i++) {
        const Sm4shNudMesh *me = &nud.mesh[i];
        u32 part = rm_part_begin(&m->rm);
        stage_mta_mesh(m, &mta, me->name, part);
        // The space a single-bound mesh's vertices are in (claim sm4sh.fx.model-bone-space). An effect model's flag-8 meshes are modelled in their
        // bones' space and drawn by the bone's posed matrix alone, unless the model also has skinned meshes (flag 4): such a model is exported at
        // its bind pose, every mesh in the model's space, and goes through the inverse bind. Captain Falcon's Falcon Punch (EffCaptainFalconPunch,
        // the only effect model with a skinned mesh, its bird) proves the second: the game's draw log of sp_captain_n_ground 438 .. 441 lays its
        // ten flares at their own vertices (their spacing is the file's, not twice it), each under its bone's billboard turn. The first is every
        // other effect model checked against Cemu frames (the R10-S4-FXBONE sample; before it a named list: the blaster bullets, R.O.B.'s jets,
        // the inhales' helices, Meta Knight's entrance and jab arcs, the spin winds, Cloud's Climhazzard column, Pit's shield, PSI Magnet).
        // A stage's billboard (a sun's sprite, "BILLBOARD" in the mesh name, bone flag 8) is modelled round its bone's origin likewise.
        // SM4SH_FX_SPACE=list (the old named list) / inv (every effect mesh through the inverse bind): research A/B.
        bool bone_space = me->bone_flag == 8 && ((m->effect && !skinned_model) || strstr(me->name, "BILLBOARD"));
        {
            static const char *fs = (const char *)1;
            if (fs == (const char *)1) fs = SM_ENV_ONCE("SM4SH_FX_SPACE");
            if (fs && m->effect && me->bone_flag == 8 && !strcmp(fs, "inv")) bone_space = strstr(me->name, "BILLBOARD") != NULL;
            if (fs && m->effect && me->bone_flag == 8 && !strcmp(fs, "list"))
                bone_space = strstr(folder, "BlasterBullet") || strstr(folder, "EffRobotAttackNJet") || (strstr(folder, "Suikomi") && strstr(me->name, "Helix")) ||
                             strstr(folder, "EffMetaknightEntry") || strstr(folder, "EffCommonSpinWind") || strstr(folder, "EffCloudClimhazzardSlash") ||
                             strstr(folder, "EffMetaknightC00Attack100") || strstr(folder, "EffPitGuardianShield") || strstr(folder, "PsiMagnet") || strstr(me->name, "BILLBOARD");
        }
        f32 reach = 0.0F, bmin[3] = { 1e30F, 1e30F, 1e30F }, bmax[3] = { -1e30F, -1e30F, -1e30F };
        // the bone that moves this mesh when the folder animates: its single bind, else the heaviest
        // bone of its first weighted vertex
        s16 driver = -1;
        if (me->single_bind >= 0 && (u32)me->single_bind < nb_) driver = (s16)me->single_bind;
        for (u32 j = 0; driver < 0 && j < me->npolys; j++) {
            const Sm4shNudPoly *p = &me->poly[j];
            if (!p->v || !p->nverts || !(p->vtype >> 4)) continue;
            f32 best = 0.0F;
            for (int k = 0; k < 4; k++)
                if (p->v[0].weight[k] > best && p->v[0].bone[k] < nb_) best = p->v[0].weight[k], driver = (s16)p->v[0].bone[k];
        }
        m->part_bone = realloc(m->part_bone, sizeof *m->part_bone * (part + 1));
        for (u32 q = m->npart_bone; q < part; q++) m->part_bone[q] = -1;
        m->part_bone[part] = driver;
        m->part_set = realloc(m->part_set, sizeof *m->part_set * (part + 1));
        for (u32 q = m->npart_bone; q < part; q++) m->part_set[q] = 1;
        m->part_set[part] = (u8)(lightset + 1);
        m->part_org = realloc(m->part_org, sizeof *m->part_org * (part + 1));
        for (u32 q = m->npart_bone; q <= part; q++) m->part_org[q][0] = m->part_org[q][1] = m->part_org[q][2] = 0.0F;
        if (driver >= 0 && (u32)driver < nb_)
            for (int c = 0; c < 3; c++) m->part_org[part][c] = world[driver].m[c][3];
        m->part_dummy = realloc(m->part_dummy, part + 1);
        for (u32 q = m->npart_bone; q < part; q++) m->part_dummy[q] = 0;
        m->part_dummy[part] = !strncmp(me->name, "dummy", 5);
        m->npart_bone = part + 1;
        if (anim_mdl) {
            anim_mdl->driver = realloc(anim_mdl->driver, sizeof *anim_mdl->driver * (anim_mdl->nparts + 1));
            anim_mdl->driver[anim_mdl->nparts++] = driver;
        }
        for (u32 j = 0; j < me->npolys; j++) {
            const Sm4shNudPoly *p = &me->poly[j];
            if (!p->v || !p->ntri) continue;
            RmDraw *d = rm_push_draw(&m->rm);
            material_draw(&m->rm, d, p, &nut, &m->st, NULL);
            // a program that samples the fighters' shadow map (material flag 0x40, claim sm4sh.fmt.nud-material: texture 15, the VSM;
            // research/sm4sh/graphics.md) takes their shadow (the frontend's shadow pass)
            if (p->nmat && (p->mat[0].flags & 0x40u)) d->flags |= RM_SHADOW_RECV;
            if (p->nmat && sdb) {   // a program that reads no NU_specularColor has no highlight (the generic path's default is one)
                const Sm4shShaderInfo *si = shader_info(sdb, p->mat[0].flags);
                if (si && !si->spec) d->pbr[2] = 0.0F;
                // a program that reads no light colour is unlit: texture x vertex colour (the skies, the moon, the neon lines)
                if (si && !si->lights) d->chan = RM_CHAN_VTX, d->flags &= ~(u32)RM_PIXEL;
                if (SM_ENV_ONCE("SM4SH_STAGE_MATS")) fprintf(stderr, "shader %08x %s mult %d\n", p->mat[0].flags, !si ? "unknown" : si->lights ? "lit" : "unlit", si ? si->mult : -1);
                // multiplicationSampler (claim sm4sh.stage.mult-sampler): the colour map x a second map, colour and alpha, on the second UV set
                // through NU_normalSamplerBUV (map 3, where the model.mta's normal-sampler scroll lands). Battlefield's cloud bank (e4605509)
                // takes its shape (alpha) from it; drawn without it the bank was an opaque grey slab.
                // Only on alpha-blended draws (dst factor 1): an opaque one (Final Destination's blue crystals, a6b0560d, whose third map is
                // the veins' glow mask) went black multiplied, so the opaque and additive programs must do something else with it (unread)
                if (si && si->mult >= 0 && (u32)si->mult < p->mat[0].ntex && p->mat[0].dst_factor == 1 && d->nrm_tex < 0 && d->tex[3] < 0 && d->nstages > 0 &&
                    d->nstages < RM_STAGES && (p->mat[0].tex[si->mult].hash >> 24) != 0x10) {
                    const Sm4shNudTex *mt = &p->mat[0].tex[si->mult];
                    s32 t = texture_of(&m->rm, &nut, mt->hash, &m->st);
                    if (t >= 0) {
                        d->tex[3] = t;
                        d->wrap[3][0] = wrap_of(mt->wrap_s), d->wrap[3][1] = wrap_of(mt->wrap_t);
                        nud_mip(d, 3, mt);
                        d->texgen[3] = (p->uvtype >> 4) >= 2 ? RM_TG_UV1 : RM_TG_UV0;
                        const Sm4shNudProp *uvb = sm4sh_nud_prop(&p->mat[0], "NU_normalSamplerBUV");
                        if (uvb && uvb->n >= 4) d->texmtx[3][0] = uvb->v[0], d->texmtx[3][2] = uvb->v[2], d->texmtx[3][4] = uvb->v[1], d->texmtx[3][5] = uvb->v[3];
                        const u8 prev = d->nstages - 1;
                        RmStage *g = &d->stage[d->nstages++];
                        memset(g, 0, sizeof *g);
                        g->cin[0] = RM_IN_ZERO, g->cin[1] = (u8)(RM_IN_STAGEC + prev), g->cin[2] = RM_IN_TEXC, g->cin[3] = RM_IN_ZERO;
                        g->ain[0] = RM_IN_ZERO, g->ain[1] = (u8)(RM_IN_STAGEA + prev), g->ain[2] = RM_IN_TEXA, g->ain[3] = RM_IN_ZERO;
                        g->cclamp = g->aclamp = 1, g->map = 3;
                    }
                }
                // NU_diffuseColor: the pixel programs multiply the colour map by its rgb (claim sm4sh.stage.diffuse-color; 2 on Final
                // Destination's veins, 4 on many glows): a stage after the program, colour x k x scale (SM4SH_STAGE_NODIFFUSE=1: off)
                const Sm4shNudProp *dc = si && si->diffuse && !SM_ENV_ONCE("SM4SH_STAGE_NODIFFUSE") ? sm4sh_nud_prop(&p->mat[0], "NU_diffuseColor") : NULL;
                if (dc && dc->n >= 3 && d->nstages > 0 && d->nstages < RM_STAGES &&
                    (fabsf(dc->v[0] - 1.0F) > 0.004F || fabsf(dc->v[1] - 1.0F) > 0.004F || fabsf(dc->v[2] - 1.0F) > 0.004F)) {
                    f32 mx = fmaxf(dc->v[0], fmaxf(dc->v[1], dc->v[2]));
                    const f32 sc = mx > 2.0F ? 4.0F : mx > 1.0F ? 2.0F : 1.0F;
                    const u8 prev = d->nstages - 1;
                    RmStage *g = &d->stage[d->nstages++];
                    memset(g, 0, sizeof *g);
                    d->stage[prev].cclamp = 0;   // (the game clamps the product, not the lit colour before the factor)
                    g->cin[0] = RM_IN_ZERO, g->cin[1] = (u8)(RM_IN_STAGEC + prev), g->cin[2] = RM_IN_KC, g->cin[3] = RM_IN_ZERO;
                    g->ain[0] = g->ain[1] = g->ain[2] = RM_IN_ZERO, g->ain[3] = (u8)(RM_IN_STAGEA + prev);
                    g->cscale = sc > 2.0F ? RM_SCALE_4 : sc > 1.0F ? RM_SCALE_2 : RM_SCALE_1, g->cclamp = g->aclamp = 1, g->map = -1;
                    for (int c = 0; c < 3; c++) g->k[c] = (u8)(clampf(dc->v[c] / sc, 0.0F, 1.0F) * 255.0F + 0.5F);
                    g->k[3] = 255;
                }
            }
            // a stage's effect-program draw (claim sm4sh.stage.eff-material: flags without the diffuse bit, NU_effColorGain: Final
            // Destination's planet, sun corona and cores) is drawn as an effect model's: its first texture x vertex colour x the gain;
            // drawn as a plain stage material it had no texture (a white planet, grey disks on the sun)
            // the reflection programs (SM4SH_STAGE_NOREFL=1: drawn as before, without their cube)
            if (p->nmat && sdb && !SM_ENV_ONCE("SM4SH_STAGE_NOREFL") && !((p->mat[0].flags == 0xA7809945u || p->mat[0].flags == 0xA3809941u) && fd_floor(&m->rm, d, p, &nut, &m->st)) &&
                !stage_water(&m->rm, d, &p->mat[0], &nut, &m->st))
                stage_reflection(&m->rm, d, &p->mat[0], &nut, &m->st);
            const bool eff_mat = !m->effect && p->nmat && !(p->mat[0].flags & 1) && sm4sh_nud_prop(&p->mat[0], "NU_effColorGain") != NULL;
            mta.eff_gstage = m->effect || eff_mat ? effect_material(&m->rm, d, p, &nut, &m->st) : 0;
            stage_mta_draw(m, &mta, &nut, p, d);
            if (p->nmat && SM_ENV_ONCE("SM4SH_STAGE_MATS")) {   // research: every polygon's material (flags = its shader id, properties)
                const Sm4shNudMat *mt = &p->mat[0];
                fprintf(stderr, "mat %s/%s/%s set %d fl %08x tris %u blend %u/%u ntex %u", folder, sub, me->name, lightset, mt->flags, p->ntri,
                        mt->src_factor, mt->dst_factor, mt->ntex);
                for (u32 q = 0; q < mt->ntex; q++) {   // (its textures: hash, and a cube's dimension)
                    const s32 ti = sm4sh_nut_find(&nut, mt->tex[q].hash);
                    fprintf(stderr, " tex%u=%08x%s", q, mt->tex[q].hash, ti >= 0 && nut.tex[ti].surf.dim == 3 ? "(cube)" : "");
                }
                for (u32 q = 0; q < mt->nprops; q++)
                    fprintf(stderr, " %s(%.3g %.3g %.3g %.3g)", mt->prop[q].name, (double)mt->prop[q].v[0], (double)mt->prop[q].v[1],
                            (double)mt->prop[q].v[2], (double)mt->prop[q].v[3]);
                fputc('\n', stderr);
            }
            if (p->nmat) stage_fog_add(m, &p->mat[0], m->rm.nd - 1, (u32)(lightset + 1), d);
            d->first = m->rm.nv;
            d->count = p->ntri * 3;
            RmVertex *out = rm_push_verts(&m->rm, p->ntri * 3);
            for (u32 t = 0; t < p->ntri; t++)
                for (int c = 0; c < 3; c++) {
                    const Sm4shNudVertex *v = &p->v[p->tri[t][c]];
                    RmVertex *o = &out[t * 3 + c];
                    memset(o, 0, sizeof *o);
                    // the vertex's skinning matrix at the pose (world x inverse bind, blended)
                    RmMtx34 sm;
                    memset(&sm, 0, sizeof sm);
                    f32 wsum = 0.0F;
                    if (nb_) {
                        if ((p->vtype >> 4) && me->bone_flag != 8) {
                            for (int k = 0; k < 4; k++) {
                                if (!(v->weight[k] > 0.0F) || v->bone[k] >= nb_) continue;
                                RmMtx34 x;
                                mtx_mul(&world[v->bone[k]], &inv[v->bone[k]], &x);
                                for (int r = 0; r < 3; r++)
                                    for (int q = 0; q < 4; q++) sm.m[r][q] += v->weight[k] * x.m[r][q];
                                wsum += v->weight[k];
                            }
                        } else if (me->single_bind >= 0 && (u32)me->single_bind < nb_) {
                            // bone_space (above, claim sm4sh.fx.model-bone-space): the bone's world matrix alone; else world x inverse bind.
                            // What the general rule settles that the named list (before R10-S4-FXBONE) fitted one model at a time: the blaster
                            // bullets' beams lay level (a vertical red line through the inverse bind), R.O.B.'s nair jet sits under his base,
                            // the inhales' helices turn in front of the mouth, Meta Knight's entrance column stands as tall as the game's and his
                            // jab arcs show, the spin winds circle their point, Pit's and Dark Pit's shields stand with no fitted turn, Cloud's
                            // Climhazzard column runs from his sword to the floor, PSI Magnet's shells make a sphere round him. And what it settles that
                            // the list did not: Palutena's halo and wings, Shulk's Monado arc, the Gale Strike tornado, Pit's aerial discs (their fitted
                            // turn gone: claim sm4sh.pit.aerial-disc-turn).
                            // Samus's Screw Attack (EffSamusScrewAttack: four spheres of radius 34 single-bound to joints scaled 0.40 .. 0.42) is
                            // modelled in its joints' space too, and the game's frames show it smaller again: a ball round her about her own height
                            // (gfx_samus_looks 386 .. 404). Through the inverse bind it was 4.5 times the game's (the playtest's "far too large"); in
                            // bone space twice; with the joints' scale taken a second time it matches the frames. A fit (tier 4: what the game's
                            // effect module does with the scale is not read; claim sm4sh.samus.screw-model, divergence sm4sh.samus.screw-model)
                            if (bone_space && m->effect && strstr(folder, "EffSamusScrewAttack")) {
                                sm = world[me->single_bind];
                                for (int c = 0; c < 3; c++) {
                                    f32 k = sqrtf(sm.m[0][c] * sm.m[0][c] + sm.m[1][c] * sm.m[1][c] + sm.m[2][c] * sm.m[2][c]);
                                    for (int r = 0; r < 3; r++) sm.m[r][c] *= k;
                                }
                            } else if (bone_space) sm = world[me->single_bind];
                            else mtx_mul(&world[me->single_bind], &inv[me->single_bind], &sm);
                            wsum = 1.0F;
                        }
                    }
                    if (wsum > 0.0F) {
                        for (int r = 0; r < 3; r++)
                            for (int q = 0; q < 4; q++) sm.m[r][q] /= wsum;
                    } else {
                        mtx_identity(&sm);
                    }
                    Vec3 wp = mtx_point(&sm, v->pos), wn = mtx_dir(&sm, v->nrm);
                    f32 nl = sqrtf(wn.x * wn.x + wn.y * wn.y + wn.z * wn.z);
                    if (nl > 0.0F) wn = v3(wn.x / nl, wn.y / nl, wn.z / nl);
                    // Super Mario Maker's backdrops are flat pictures at the stage's own depth, which would hide its platform: they
                    // stand a little behind it (claim sm4sh.stage.omega-models)
                    if (!strcmp(folder, "end/MarioMaker_f") && strstr(sub, "BG_far")) wp.z -= 40.0F;
                    o->pos[0] = wp.x, o->pos[1] = wp.y, o->pos[2] = wp.z;
                    o->nrm[0] = nrm8(wn.x), o->nrm[1] = nrm8(wn.y), o->nrm[2] = nrm8(wn.z);
                    vtx_attrs(o, v);
                    o->bone = (u16)(part < 65535 ? part : 0);   // the part's palette slot (sm4sh_stage_eval)
                    f32 rch = sqrtf(wp.x * wp.x + wp.y * wp.y + wp.z * wp.z);
                    if (rch > reach) reach = rch;
                    for (int q = 0; q < 3; q++) bmin[q] = o->pos[q] < bmin[q] ? o->pos[q] : bmin[q], bmax[q] = o->pos[q] > bmax[q] ? o->pos[q] : bmax[q];
                }
        }
        rm_part_end(&m->rm, part);
        m->model_nparts[m->nmodels - 1] = m->rm.np - m->model_first_part[m->nmodels - 1];
        if (SM_ENV_ONCE("SM4SH_STAGE_MESHES") && m->rm.p[part].ndraws) {
            const Sm4shNudPoly *p0 = &me->poly[0];
            const Sm4shNudMat *m0 = p0->nmat ? &p0->mat[0] : NULL;
            fprintf(stderr, "mesh %s/%s/%s reach %.0f %s polys %u cull %x blend %u/%u at %u/%u fl %x box (%.0f %.0f %.0f)-(%.0f %.0f %.0f) bf %u sb %d sph (%.0f %.0f %.0f %.0f) vt %x bone (%.0f %.0f %.0f)\n", folder, sub, me->name, (double)reach,
                    reach > SM4SH_STAGE_FAR ? "FAR" : "near", me->npolys, m0 ? m0->cull : 0, m0 ? m0->src_factor : 0, m0 ? m0->dst_factor : 0,
                    m0 ? m0->alpha_test : 0, m0 ? m0->alpha_ref : 0, m0 ? m0->flags : 0, (double)bmin[0], (double)bmin[1], (double)bmin[2], (double)bmax[0], (double)bmax[1], (double)bmax[2], me->bone_flag, me->single_bind, (double)me->sphere[0], (double)me->sphere[1], (double)me->sphere[2], (double)me->sphere[3], p0->vtype,
                    me->single_bind >= 0 && (u32)me->single_bind < nb_ ? (double)world[me->single_bind].m[0][3] : 0.0,
                    me->single_bind >= 0 && (u32)me->single_bind < nb_ ? (double)world[me->single_bind].m[1][3] : 0.0,
                    me->single_bind >= 0 && (u32)me->single_bind < nb_ ? (double)world[me->single_bind].m[2][3] : 0.0);
        }
        if (!m->rm.p[part].ndraws) continue;
        if (reach > SM4SH_STAGE_FAR) {
            m->bg = realloc(m->bg, sizeof *m->bg * (m->nbg + 1));
            m->bg[m->nbg++] = part;
        } else {
            if (*nnear == *capnear) {
                *capnear = *capnear ? *capnear * 2 : 64;
                *near_parts = realloc(*near_parts, sizeof **near_parts * *capnear);
            }
            (*near_parts)[(*nnear)++] = part;
        }
    }
done:
    if (mta.ok && SM_ENV_ONCE("SM4SH_STAGE_DEBUG"))
        fprintf(stderr, "stage %s/%s: mta %u tracks, %u patterns, %u visibility (bound so far: %u vis, %u draws)\n", folder, sub, mta.tn, mta.mta.npat,
                mta.mta.nvis, m->mta->nvis, m->mta->ndraw);
    sm4sh_mta_free(&mta.mta);
    sm4sh_nud_free(&nud);
    sm4sh_nut_free(&nut);
    if (sk.bone) sm4sh_skeleton_free(&sk);
    free(world);
    free(inv);
    free(nb);
    free(tb);
    free(vb);
    free(ob);
}

// One model folder of a stage: stage/melee/<folder>/model/<sub>, animated by animation/<sub>/<sub>.omo.
static void stage_part(Sm4shFs *fs, const char *folder, const char *sub, Sm4shStageModel *m, u32 **near_parts, u32 *nnear,
                       u32 *capnear)
{
    char dir[128], mdir[256], omo[320];
    sm4sh_stage_dir(folder, dir, sizeof dir);
    snprintf(mdir, sizeof mdir, "%s/model/%s", dir, sub);
    snprintf(omo, sizeof omo, "%s/animation/%s/%s.omo", dir, sub, sub);
    u32 n = 0;
    u8 *b = sm4sh_fs_read(fs, omo, &n);
    if (!b) {   // no clip of its own name: its resting one, "<set>_Stay" (Midgar's ring: the pose that puts its platforms in place)
        char stay[320];
        snprintf(stay, sizeof stay, "%s/animation/%s/%s_Stay.omo", dir, sub, sub);
        if ((b = sm4sh_fs_read(fs, stay, &n))) memcpy(omo, stay, sizeof omo);
    }
    free(b);
    stage_part_dir(fs, mdir, omo, folder, sub, m, near_parts, nnear, capnear);
}

bool sm4sh_stage_set_import(Sm4shFs *fs, const char *model_dir, const char *omo, Sm4shStageModel *m, char *err, size_t errlen)
{
    f64 t0 = now_ms();
    memset(m, 0, sizeof *m);
    const char *sl = strrchr(model_dir, '/');
    snprintf(m->name, sizeof m->name, "%s", sl ? sl + 1 : model_dir);
    rm_init(&m->rm);
    u32 *near_parts = NULL, nnear = 0, capnear = 0;
    stage_part_dir(fs, model_dir, omo, model_dir, m->name, m, &near_parts, &nnear, &capnear);
    m->parts = near_parts;
    m->nparts = nnear;
    m->rm_nparts = m->rm.np;
    m->load_ms = (f32)(now_ms() - t0);
    if (!m->rm.nd) {
        snprintf(err, errlen, "%s: nothing drawable", model_dir);
        return false;
    }
    return true;
}

bool sm4sh_effect_model_import(Sm4shFs *fs, const char *model_dir, Sm4shStageModel *m, char *err, size_t errlen)
{
    f64 t0 = now_ms();
    memset(m, 0, sizeof *m);
    m->effect = true;
    const char *sl = strrchr(model_dir, '/');
    snprintf(m->name, sizeof m->name, "%s", sl ? sl + 1 : model_dir);
    rm_init(&m->rm);
    char omo[256], mta[256];
    snprintf(omo, sizeof omo, "%s/model.omo", model_dir);
    snprintf(mta, sizeof mta, "%s/model.mta", model_dir);
    const bool have_omo = sm4sh_fs_exists(fs, omo);
    u32 *near_parts = NULL, nnear = 0, capnear = 0;
    stage_part_dir(fs, model_dir, have_omo ? omo : NULL, model_dir, m->name, m, &near_parts, &nnear, &capnear);
    m->parts = near_parts;
    m->nparts = nnear;
    m->rm_nparts = m->rm.np;
    u32 fo = have_omo ? file_frames(fs, omo, true) : 0, fm = file_frames(fs, mta, false);
    m->eff_frames = fo > fm ? fo : fm;
    if (m->anim && m->anim->n && m->anim->mdl[0].clip) m->eff_loops = m->anim->mdl[0].clip->loops;
    m->load_ms = (f32)(now_ms() - t0);
    if (!m->rm.nd) {
        snprintf(err, errlen, "%s: nothing drawable", model_dir);
        return false;
    }
    return true;
}

u32 sm4sh_stage_anim_count(const Sm4shStageModel *m) { return m && m->anim ? m->anim->n : 0; }

f32 sm4sh_stage_anim_frames(const Sm4shStageModel *m, u32 k, bool *loops)
{
    if (loops) *loops = false;
    if (!m || !m->anim || k >= m->anim->n || !m->anim->mdl[k].clip) return 0.0F;
    if (loops) *loops = m->anim->mdl[k].clip->loops;
    return m->anim->mdl[k].clip->length;
}

bool sm4sh_stage_model_shown(const char *folder, const char *model)
{
    // The merge quad of a "blend buffer" (the game composites two offscreen layers with it): an untextured quad that, drawn
    // as scenery, is a flat white sheet
    if (strstr(model, "BlendBufferMerge")) return false;
    if (!strcmp(folder, "End_f") || !strcmp(folder, "EndL_f")) {
        // the platform (the red and the blue half) and the background's three phases (stage_phase_of shows one at a time); not the
        // Master Fortress's sets (ft*, fortress, barrier: the same folder) nor the blend-buffer plumbing
        if (!strcmp(model, "stc_End_f_base_set") || !strcmp(model, "stc_Blue_set")) return true;
        return !strncmp(model, "dyr_", 4) && stage_phase_of(folder, model) != NULL;
    }
    if (!strncmp(folder, "BattleField", 11) || !strcmp(folder, "end/BattleField_f")) return true;   // (the banners a flip book: stage_flipbook)
    // Normal forms (research/sm4sh/stages.md "stage_normal", claim sm4sh.stage.normal-models): the sets the stage's code shows
    // only while a hazard runs (dys_ spawned pieces, summons, barrels, cursors) are left out with the hazards; what stays is the
    // stage at rest. Midgar: the ring, its bridge and the city (the summons, the materia and their marks are off). Kongo
    // Jungle 64: not the barrel cannon (off). Jungle Hijinxs: not the barrels, their guide lines and the player cursors that
    // mark a fighter on the far plane. Wuhu Island: the flying platform the match starts on and the island itself (the tour's
    // other stops, vehicles and spectators are off).
    if (!strcmp(folder, "Midgar_f"))
        return !strcmp(model, "dyr_ring_set") || !strcmp(model, "dyr_ringBridge_set") || !strcmp(model, "stc_center_set") ||
               !strcmp(model, "stc_factory_set");
    if (!strcmp(folder, "64Jungle")) return strncmp(model, "dyr_Barrel", 10) != 0;
    if (!strcmp(folder, "DKReturns"))
        return strncmp(model, "dys_", 4) && strncmp(model, "dyr_Barrel", 10) && strncmp(model, "stc_plycursor", 13) &&
               strncmp(model, "stc_Barrel", 10);
    if (!strcmp(folder, "Wufu"))
        return !strcmp(model, "dyr_Ashiba01_set") || !strcmp(model, "stc_WufuISland_Always_set") ||
               !strcmp(model, "stc_Sae_Tankyu_set") || !strcmp(model, "stc_WufuISland_TownOnly_set") ||
               !strcmp(model, "stc_Windmill_set") || !strcmp(model, "dyr_kaimen_set");
    // Omega forms (claim sm4sh.stage.omega-models). Boxing Ring: the light boards' "normal" state only (KO, chance and
    // sudden death are the others), and not the big screen (stc_vision_*: a live camera feed of the match at run
    // time, blank here). Miiverse: not the post templates (the board, its frame and the three motion carriers),
    // which sm4sh_miiverse.h clones per post.
    if (!strncmp(folder, "end/PunchOut", 12))   // (PunchOut2 too)
        return !strstr(model, "lightBoard_KO") && !strstr(model, "lightBoard_chance") && !strstr(model, "lightBoard_sudden") &&
               strncmp(model, "stc_vision", 10) != 0 &&
               // nor the light show (the lasers and the sweeping spotlights): the game's frames of a match under way (the normal form,
               // Cemu t 420) show neither; the stage's code runs them at moments of its own (STAGE-SM4SH, tier 4)
               strncmp(model, "dyr_laser", 9) != 0 && strcmp(model, "dyr_spotlight_anm_set") != 0;
    // Wuhu Island: the windmill (stc_Windmill_set, one 116-unit turbine modelled at the origin, which the stage's code places along the
    // coast) and the code-anchored actors (dys_: the Mii, the dog, the disk, the jet ski, the rope bridge) all sit at the stage's origin
    // without their places, the turbine's blades across the screen and the Mii standing behind the platform: left out (the game's frames
    // of the normal form show neither there; claim sm4sh.stage.omega-models)
    if (!strcmp(folder, "end/Wufu")) return strcmp(model, "stc_Windmill_set") && strncmp(model, "dys_", 4);
    if (!strcmp(folder, "end/Miiverse") || !strcmp(folder, "Miiverse"))
        return strcmp(model, "stc_messageboard_set") && strcmp(model, "stc_frame_set") && !strstr(model, "Motion_set");
    // The other Omega forms hold every state of what the game switches between (a time of day, a game's look, a planet)
    // as sets of their own, which drawn together overlap: one stays (claim sm4sh.stage.omega-models; tier 4, by look).
    // (Gaur Plain's skies are not here: their model.mta visibility tracks show one at a time, sm4sh_stage_mta_eval.)
    static const struct { const char *folder, *hide; } kHide[] = {
        { "end/XStarfox", "dyr_SpaceGfox" },   // the normal form's Great Fox; the Omega platform is dyr_ZGdiff_set
        { "end/Galaxy", "stc_BG_s_02" }, { "end/Galaxy", "stc_BG_s_03" },   // three planets: the first stays
        { "end/Galaxy", "dyr_BG_02" }, { "end/Galaxy", "dyr_BG_03" },       // (flybys that pass the camera)
        { "end/MarioMaker_f", "_M3_" }, { "end/MarioMaker_f", "_MU_" }, { "end/MarioMaker_f", "_MW_" },   // the Super Mario Bros. look stays
        { "end/Village2", "stc_SKY_01" }, { "end/Village2", "stc_SKY_03" },   // the day sky stays
        { "end/Village2", "stc_SKY_04" }, { "end/Village2", "stc_SKY_05" },
        { "end/XVillage", "stc_Sky2" }, { "end/XVillage", "stc_Sky3" }, { "end/XVillage", "stc_Sky45" },   // the day sky and taxi stay
        { "end/XVillage", "dyr_Taxi_night" },
        { "end/XenoBlade", "stc_KISIN_nighteye" },
    };
    for (size_t i = 0; i < sizeof kHide / sizeof *kHide; i++)
        if (!strcmp(folder, kHide[i].folder) && strstr(model, kHide[i].hide)) return false;
    return true;
}

bool sm4sh_stage_model_import(Sm4shFs *fs, const char *folder, Sm4shStageModel *m, char *err, size_t errlen)
{
    f64 t0 = now_ms();
    memset(m, 0, sizeof *m);
    snprintf(m->name, sizeof m->name, "%s", folder);
    rm_init(&m->rm);
    char prefix[128], dir[128];
    sm4sh_stage_dir(folder, dir, sizeof dir);
    snprintf(prefix, sizeof prefix, "%s/model/", dir);
    StageDirs sd = { prefix, strlen(prefix), NULL, 0, 0 };
    sm4sh_fs_walk_prefix(fs, prefix, stage_walk, &sd);
    if (!sd.n) {
        snprintf(err, errlen, "%s: no model folders", dir);
        free(sd.dir);
        return false;
    }
    u32 *near_parts = NULL, nnear = 0, capnear = 0;
    const char *only = SM_ENV_ONCE("SM4SH_STAGE_ONLY");   // (looking at one: the folders whose name holds it)
    for (u32 i = 0; i < sd.n; i++)
        if (only ? strstr(sd.dir[i], only) != NULL : sm4sh_stage_model_shown(folder, sd.dir[i]))
            stage_part(fs, folder, sd.dir[i], m, &near_parts, &nnear, &capnear);
    free(sd.dir);
    m->parts = near_parts;
    m->nparts = nnear;
    m->rm_nparts = m->rm.np;
    for (u32 k = 0; k < m->nmodels; k++) {   // the phased folders' windows (stage_phase_of; sm4sh_stage_mta_eval hides them outside)
        const StagePhase *ph = stage_phase_of(folder, m->model_name[k]);
        if (!ph || !m->model_nparts[k]) continue;
        if (!m->mta) m->mta = calloc(1, sizeof *m->mta);
        struct Sm4shStageMta *a = m->mta;
        a->win = realloc(a->win, sizeof *a->win * (a->nwin + 1));
        a->win[a->nwin].first = m->model_first_part[k], a->win[a->nwin].n = m->model_nparts[k], a->win[a->nwin].ph = ph;
        a->nwin++;
    }
    for (u32 k = 0; k < m->nmodels; k++) {   // the flip-book folders (stage_flipbook)
        if (!stage_flipbook(folder, m->model_name[k]) || m->model_nparts[k] < 2) continue;
        if (!m->mta) m->mta = calloc(1, sizeof *m->mta);
        struct Sm4shStageMta *a = m->mta;
        a->flip = realloc(a->flip, sizeof *a->flip * (a->nflip + 1));
        a->flip[a->nflip].first = m->model_first_part[k], a->flip[a->nflip].n = m->model_nparts[k];
        a->nflip++;
    }
    {   // the fighters' light animation
        char lp[160];
        snprintf(lp, sizeof lp, "%s/animation/light.bin", dir);
        u32 ln = 0;
        u8 *ld = sm4sh_fs_read(fs, lp, &ln);
        Sm4shStageLight *l = calloc(1, sizeof *l);
        if (ld && l && sm4sh_stage_light_parse(ld, ln, l)) m->light = l;
        else free(l);
        stage_fog_anim(m, ld, ln);
        free(ld);
        if (!m->light) {   // no light.bin: light_set_param.bin may be the whole light (the Omega forms)
            snprintf(lp, sizeof lp, "%s/render/light_set_param.bin", dir);
            ld = sm4sh_fs_read(fs, lp, &ln);
            stage_fog_fixed(m, ld, ln);
            Sm4shStageLight *F = calloc(1, sizeof *F);
            if (F && sm4sh_stage_light_from_params(ld, ln, F)) m->light = F;
            else free(F);
            free(ld);
        } else {   // its gains, shadow colour and areas (render/)
            Sm4shStageLight *L = m->light;
            L->sky_k = L->ground_k = 1.0F;
            L->char_shadow[0] = L->char_shadow[1] = L->char_shadow[2] = 0.3F;
            snprintf(lp, sizeof lp, "%s/render/light_set_param.bin", dir);
            ld = sm4sh_fs_read(fs, lp, &ln);
            sm4sh_stage_light_set_param(ld, ln, L);
            stage_fog_fixed(m, ld, ln);
            free(ld);
            snprintf(lp, sizeof lp, "%s/render/area_light.xmb", dir);
            ld = sm4sh_fs_read(fs, lp, &ln);
            sm4sh_stage_light_areas(ld, ln, L);
            free(ld);
        }
        if (m->light) stage_refl_cube(fs, dir, m->light);
    }
    // Under its light sets the stage's light is not clamped (the game multiplies texture x light and clamps the result; a set's lights sum
    // past 1 by day: Battlefield's main set has a 1.3 key at noon): the lit draws' channel carries light / 4 and the stage that reads it
    // scales by 4 (models.c sm4sh_stage_draw_sets multiplies the lights by set_light_k)
    m->set_light_k = 1.0F;
    if (m->light && !m->light->fixed && m->light->sets && !SM_ENV_ONCE("SM4SH_STAGE_NOSETS")) {
        m->set_light_k = 0.25F;
        for (u32 i = 0; i < m->rm.nd; i++) {
            RmDraw *d = &m->rm.d[i];
            if (d->chan != RM_CHAN_LIT_VTX || !(d->flags & RM_PIXEL)) continue;
            for (u32 k = 0; k < d->nstages; k++)
                if (d->stage[k].cin[1] == RM_IN_RAS0C && d->stage[k].cscale == RM_SCALE_1) d->stage[k].cscale = RM_SCALE_4;
        }
    }
    stage_flare_import(fs, dir, m);
    if (m->light && m->light->glare_rgb) m->glare = stage_glare_model();
    m->load_ms = (f32)(now_ms() - t0);
    if (!m->rm.nd) {
        snprintf(err, errlen, "%s: nothing drawable", dir);
        return false;
    }
    return true;
}

const struct Mat43 *sm4sh_stage_eval(Sm4shStageModel *m, f32 frame, u32 *npal)
{
    struct Sm4shStageAnim *an = m ? m->anim : NULL;
    u32 np = m ? m->rm_nparts : 0;
    if (!m) return NULL;
    if (!an) {
        an = m->anim = calloc(1, sizeof *m->anim);
    }
    if (!an->pal || an->npal != np) {
        free(an->pal);
        an->npal = np ? np : 1;
        an->pal = malloc(sizeof *an->pal * an->npal);
        for (u32 i = 0; i < an->npal; i++) an->pal[i] = (Mat43){ { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, 0 } } };
    }
    for (u32 k = 0; k < an->n; k++) {
        StageAnimModel *a = &an->mdl[k];
        u32 nb = a->sk.nbones;
        f32 len = a->clip->length, f = a->cycle > 0.0F ? fmodf(frame < 0.0F ? 0.0F : frame, a->cycle) - a->t0 : frame;
        f32 t = a->clip->loops && len > 0.0F ? fmodf(f, len) : f > len ? len : f;
        if (t < 0.0F) t = 0.0F;
        anim_pose_rest(&a->sk.core, a->pose);
        anim_pose_apply(a->clip, t, a->pose, (u16)nb);
        pose_world(&a->sk, a->pose, a->world);
        for (u32 i = 0; i < a->nparts; i++) {
            u32 slot = a->first_part + i;
            s16 b = a->driver[i];
            if (slot >= an->npal || b < 0 || (u32)b >= nb) continue;
            RmMtx34 x;
            mtx_mul(&a->world[b], &a->inv0[b], &x);
            Mat43 *o = &an->pal[slot];
            for (int c = 0; c < 4; c++)
                for (int r = 0; r < 3; r++) o->m[c][r] = x.m[r][c];
        }
    }
    *npal = an->npal;
    return an->pal;
}

// --- a stage joint's place (the stage's effects follow them, sm4sh_vfx.h) ---

struct Sm4shStageJoint {
    Sm4shSkeleton sk;
    const Clip *clip;              // NULL: the joint stays at its rest place
    s32 bone;
    BonePose *pose;                // scratch
    RmMtx34 *world;                // scratch
};

Sm4shStageJoint *sm4sh_stage_joint_open(Sm4shFs *fs, const char *folder, const char *model, const char *joint)
{
    char dir[128];
    sm4sh_stage_dir(folder, dir, sizeof dir);
    u32 vn = 0, on = 0;
    u8 *vb = rd(fs, &vn, "%s/model/%s/model.vbn", dir, model);
    Sm4shStageJoint *j = vb ? calloc(1, sizeof *j) : NULL;
    if (!j || !sm4sh_skeleton_load(vb, vn, &j->sk) || !j->sk.nbones) {
        free(j);
        free(vb);
        return NULL;
    }
    free(vb);
    j->bone = joint && joint[0] ? sm4sh_skeleton_find(&j->sk, joint) : 0;   // (no joint named: the model's root bone)
    if (j->bone < 0) {
        sm4sh_skeleton_free(&j->sk);
        free(j);
        return NULL;
    }
    u8 *ob = rd(fs, &on, "%s/animation/%s/%s.omo", dir, model, model);
    Sm4shClipInfo ci;
    memset(&ci, 0, sizeof ci);
    j->clip = ob ? sm4sh_clip_load(ob, on, &j->sk, model, false, &ci) : NULL;
    free(ob);
    j->pose = calloc(j->sk.nbones, sizeof *j->pose);
    j->world = calloc(j->sk.nbones, sizeof *j->world);
    return j;
}

void sm4sh_stage_joint_eval(Sm4shStageJoint *j, f32 frame, struct Mat43 *out)
{
    anim_pose_rest(&j->sk.core, j->pose);
    if (j->clip) {
        f32 len = j->clip->length, t = j->clip->loops && len > 0.0F ? fmodf(frame, len) : frame > len ? len : frame;   // (as sm4sh_stage_eval)
        anim_pose_apply(j->clip, t < 0.0F ? 0.0F : t, j->pose, (u16)j->sk.nbones);
    }
    pose_world(&j->sk, j->pose, j->world);
    const RmMtx34 *x = &j->world[j->bone];
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 3; r++) out->m[c][r] = x->m[r][c];
}

void sm4sh_stage_joint_free(Sm4shStageJoint *j)
{
    if (!j) return;
    if (j->clip) sm4sh_clip_free(j->clip);
    sm4sh_skeleton_free(&j->sk);
    free(j->pose);
    free(j->world);
    free(j);
}

// --- UI art ---

const char *sm4sh_ui_name(const char *fighter)
{
    static const struct { const char *folder, *ui; } kMap[] = {
        { "mariod", "Drmario" }, { "koopajr", "KoopaJr" },
    };
    static char buf[40];
    if (!fighter || !fighter[0]) return NULL;
    for (size_t i = 0; i < sizeof kMap / sizeof *kMap; i++)
        if (!strcmp(fighter, kMap[i].folder)) return kMap[i].ui;
    snprintf(buf, sizeof buf, "%s", fighter);
    buf[0] = (char)toupper((unsigned char)buf[0]);
    return buf;
}

s32 sm4sh_art_costume_count(Sm4shFs *fs, const char *fighter)
{
    const char *ui = sm4sh_ui_name(fighter);
    if (!ui) return 0;
    char name[40], path[192];
    snprintf(name, sizeof name, "%s", ui);
    s32 n = 0;
    for (; n < 32; n++) {
        snprintf(path, sizeof path, "ui/replace/chr/stock_90/stock_90_%s_%02d.nut", name, (int)n + 1);
        if (sm4sh_fs_exists(fs, path)) continue;
        snprintf(path, sizeof path, "ui/replace/append/chr/stock_90/stock_90_%s_%02d.nut", name, (int)n + 1);
        if (!sm4sh_fs_exists(fs, path)) break;
    }
    return n;
}

static const char *const kArtSet[SM4SH_ART_COUNT] = { "chr_00", "chr_11", "chr_13", "stock_90" };

// The art file's path (the base game's ui/replace/chr, else the DLC's ui/replace/append/chr), false if absent.
static bool art_path(Sm4shFs *fs, u32 set, const char *fighter, s32 costume, char *path, size_t n)
{
    const char *ui = set < SM4SH_ART_COUNT ? sm4sh_ui_name(fighter) : NULL;
    if (!ui) return false;
    static const char *const kRoot[2] = { "ui/replace/chr", "ui/replace/append/chr" };
    for (int r = 0; r < 2; r++) {
        snprintf(path, n, "%s/%s/%s_%s_%02d.nut", kRoot[r], kArtSet[set], kArtSet[set], ui, (int)sm4sh_costume_colour(fighter, costume) + 1);
        if (sm4sh_fs_exists(fs, path)) return true;
    }
    return false;
}

bool sm4sh_art_exists(Sm4shFs *fs, u32 set, const char *fighter, s32 costume)
{
    char path[192];
    return art_path(fs, set, fighter, costume, path, sizeof path);
}

bool sm4sh_art_import(Sm4shFs *fs, u32 set, const char *fighter, s32 costume, RmImage *out)
{
    memset(out, 0, sizeof *out);
    char path[192];
    u32 n = 0;
    u8 *b = art_path(fs, set, fighter, costume, path, sizeof path) ? sm4sh_fs_read(fs, path, &n) : NULL;
    if (!b) return false;
    Sm4shNut nut;
    char err[128];
    bool ok = false;
    if (sm4sh_nut_parse(b, n, &nut, err, sizeof err) && nut.ntex) {
        u8 *rgba = sm4sh_nut_decode(&nut, 0);
        if (rgba) {
            out->w = nut.tex[0].surf.width;
            out->h = nut.tex[0].surf.height;
            out->rgba = rgba;
            ok = true;
        }
        sm4sh_nut_free(&nut);
    }
    free(b);
    return ok;
}

const char *sm4sh_series_of(const char *f)
{
    static const struct { const char *series; const char *fighters; } kSeries[] = {
        { "mario", " mario luigi peach koopa mariod rosetta koopajr koopag " },
        { "donkeykong", " donkey diddy " },
        { "zelda", " link zelda sheik ganon toonlink " },
        { "metroid", " samus szerosuit " },
        { "yoshi", " yoshi " },
        { "kirby", " kirby metaknight dedede " },
        { "starfox", " fox falco " },
        { "pokemon", " pikachu lucario lizardon purin gekkouga mewtwo lucariom " },
        { "fzero", " captain " },
        { "mother", " ness lucas " },
        { "fireemblem", " marth ike lucina reflet roy kamui " },
        { "gamewatch", " gamewatch " },
        { "wario", " wario warioman " },
        { "palutena", " pit pitb palutena " },
        { "pikmin", " pikmin " },
        { "famicomrobot", " robot " },
        { "sonic", " sonic " },
        { "wiifit", " wiifit " },
        { "punchout", " littlemac littlemacg " },
        { "doubutsu", " murabito " },
        { "duckhunt", " duckhunt " },
        { "xenoblade", " shulk " },
        { "pacman", " pacman " },
        { "rockman", " rockman " },
        { "miiplaza", " miifighter miiswordsman miigunner miienemyf miienemys miienemyg " },
        { "streetfighter", " ryu " },
        { "finalfantasy", " cloud " },
        { "bayonetta", " bayonetta " },
    };
    char key[48];
    snprintf(key, sizeof key, " %s ", f);
    for (size_t i = 0; i < sizeof kSeries / sizeof kSeries[0]; i++)
        if (strstr(kSeries[i].fighters, key)) return kSeries[i].series;
    return NULL;
}

bool sm4sh_series_mark_import(Sm4shFs *fs, const char *fighter, const char *set, RmImage *out)
{
    memset(out, 0, sizeof *out);
    const char *series = fs && fighter ? sm4sh_series_of(fighter) : NULL;
    static const char *const kRoot[2] = { "ui/replace/mark/%s", "ui/replace/append/mark/%s" };
    bool ok = false;
    for (int r = 0; series && r < 2 && !ok; r++) {
        char dir[64], path[128];
        snprintf(dir, sizeof dir, kRoot[r], set);
        snprintf(path, sizeof path, "%s/%s_%s.nut", dir, set, series);
        u32 n = 0;
        u8 *b = sm4sh_fs_exists(fs, path) ? sm4sh_fs_read(fs, path, &n) : NULL;
        Sm4shNut nut;
        char err[128];
        if (b && sm4sh_nut_parse(b, n, &nut, err, sizeof err) && nut.ntex) {
            u8 *rgba = sm4sh_nut_decode(&nut, 0);
            if (rgba) {
                const u32 w = nut.tex[0].surf.width, h = nut.tex[0].surf.height, f = nut.tex[0].surf.format & 0x3Fu;
                if (f == 0x34u)   // (one channel: the coverage; white, as the HUD draws it)
                    for (u32 k = 0; k < w * h; k++) rgba[4 * k + 3] = rgba[4 * k], rgba[4 * k] = rgba[4 * k + 1] = rgba[4 * k + 2] = 255;
                else if (f == 0x35u)   // (two: intensity and alpha)
                    for (u32 k = 0; k < w * h; k++) {
                        const u8 l = rgba[4 * k], a = rgba[4 * k + 1];
                        rgba[4 * k] = rgba[4 * k + 1] = rgba[4 * k + 2] = l, rgba[4 * k + 3] = a;
                    }
                out->w = (u16)w, out->h = (u16)h, out->rgba = rgba;
                ok = true;
            }
            sm4sh_nut_free(&nut);
        }
        free(b);
    }
    return ok;
}

// The stage select's art: ui/replace[/append]/stage/stage_<set>/stage_<set>_<name>.nut by the stage's UI name
// (its folder; an Omega form, "end/<Name>", shows its base stage's art). stage_11 is the 1024x512 preview,
// stage_10 the select grid's icon, stage_12 a second small picture (claim sm4sh.art.stage-select). Straight
// sRGB as stored, like the fighters' art.
bool sm4sh_stage_select_art(Sm4shFs *fs, const char *stage, s32 which, RmImage *out)
{
    memset(out, 0, sizeof *out);
    if (!fs || !stage || !stage[0]) return false;   // no Random art in ui/replace/stage
    const char *name = !strncmp(stage, "end/", 4) ? stage + 4 : stage;
    static const char *const kPreview[3] = { "stage_11", "stage_12", "stage_10" };
    static const char *const kIcon[3] = { "stage_10", "stage_12", "stage_11" };
    const char *const *order = which == STAGE_ART_ICON ? kIcon : kPreview;
    static const char *const kRoot[2] = { "ui/replace/stage", "ui/replace/append/stage" };
    for (int k = 0; k < 3; k++)
        for (int r = 0; r < 2; r++) {
            char path[192];
            snprintf(path, sizeof path, "%s/%s/%s_%s.nut", kRoot[r], order[k], order[k], name);
            if (!sm4sh_fs_exists(fs, path)) continue;
            u32 n = 0;
            u8 *b = sm4sh_fs_read(fs, path, &n);
            if (!b) continue;
            Sm4shNut nut;
            char err[128];
            bool ok = false;
            if (sm4sh_nut_parse(b, n, &nut, err, sizeof err) && nut.ntex) {
                u8 *rgba = sm4sh_nut_decode(&nut, 0);
                if (rgba) {
                    out->w = nut.tex[0].surf.width;
                    out->h = nut.tex[0].surf.height;
                    out->rgba = rgba;
                    ok = true;
                }
                sm4sh_nut_free(&nut);
            }
            free(b);
            if (ok) return true;
        }
    return false;
}

// --- demo motions (the results screen, the character select) ------------------------------------------------
// fighter/<name>/motion/bodyresult/main.pac holds the results screen's motions (Win1..3 with their wait
// loops, Lose), the hands' in lhand.pac / rhand.pac, the face's bones in face.pac and the parts' in
// <name>pt*/sw*.pac (claims sm4sh.model.demo-motions, sm4sh.model.result-face). The character select's
// (Wait1 and the taunts) come from motion/body like the match's, with its part packs (the hands, a
// tail: claim sm4sh.anim.parts). They decode on the costume's own VBN, so skeleton bone i is
// model bone i.

static const char *const kDemoAnim[SM4SH_DEMO_COUNT] = { "Win1", "Win1Wait", "Lose", "Wait1", "AppealHiR", "AppealSR", "AppealLwR" };
// A taunt that is the same both ways has one animation without the side (Bowser's J01AppealHi.omo,
// Rosalina's AppealHiR/L are two).
static const char *const kDemoAlt[SM4SH_DEMO_COUNT] = { NULL, NULL, NULL, NULL, "AppealHi", "AppealS", "AppealLw" };

#define DEMO_PACKS 12
typedef struct DemoPacks {
    u8 *bytes[DEMO_PACKS];
    Sm4shPack pack[DEMO_PACKS];
    bool have[DEMO_PACKS];
} DemoPacks;

// A motion folder's main pack (slot 0) and every other pack beside it, merged over it in name order (claims
// sm4sh.anim.parts, sm4sh.model.result-face): the hands (lhand, rhand), the parts (<name>pt1..3, <name>sw1..2: a tail,
// a sword, a cape; Dr. Mario's are "mariopt1"), and the results' face (bodyresult/face.pac: the lips and the jaw, 27
// fighters). One "-test" pack (Mr. Game & Watch's body) is left out.
static const char *const kMotFolder[3] = { "body", "bodyresult", "bodyentry" };
typedef struct PackNames { char name[DEMO_PACKS][48]; u32 n; size_t plen; } PackNames;
static void pack_name_walk(const char *path, u32 size, u32 flags, void *user)
{
    (void)size, (void)flags;
    PackNames *pn = user;
    const char *nm = path + pn->plen;
    size_t n = strlen(nm);
    if (n < 5 || n >= sizeof pn->name[0] || strcmp(nm + n - 4, ".pac") || strchr(nm, '/') || strchr(nm, '-') || !strcmp(nm, "main.pac"))
        return;
    if (pn->n < DEMO_PACKS - 1) snprintf(pn->name[pn->n++], sizeof pn->name[0], "%s", nm);
}

static int cmp_pack_name(const void *a, const void *b) { return strcmp(a, b); }

static void demo_packs_load(Sm4shFs *fs, const char *fighter, const char *folder, DemoPacks *dp)
{
    memset(dp, 0, sizeof *dp);
    char prefix[160];
    snprintf(prefix, sizeof prefix, "fighter/%s/motion/%s/", fighter, folder);
    PackNames pn;
    memset(&pn, 0, sizeof pn);
    pn.plen = strlen(prefix);
    sm4sh_fs_walk_prefix(fs, prefix, pack_name_walk, &pn);
    qsort(pn.name, pn.n, sizeof pn.name[0], cmp_pack_name);
    for (u32 k = 0; k <= pn.n; k++) {
        char path[256];
        snprintf(path, sizeof path, "%s%s", prefix, k ? pn.name[k - 1] : "main.pac");
        u32 sz = 0;
        dp->bytes[k] = sm4sh_fs_read(fs, path, &sz);
        dp->have[k] = dp->bytes[k] && sm4sh_pack_parse(dp->bytes[k], sz, &dp->pack[k]);
    }
}

static void demo_packs_free(DemoPacks *dp)
{
    for (int k = 0; k < DEMO_PACKS; k++) {
        if (dp->have[k]) sm4sh_pack_free(&dp->pack[k]);
        free(dp->bytes[k]);
    }
}

static const Clip *demo_clip(const DemoPacks *dp, const Sm4shSkeleton *sk, const char *anim, bool loops)
{
    const Sm4shPackEntry *pe = dp->have[0] ? sm4sh_pack_find_anim(&dp->pack[0], anim) : NULL;
    const Clip *c = pe ? sm4sh_clip_load(pe->data, pe->size, sk, anim, loops, NULL) : NULL;
    for (int k = 1; k < DEMO_PACKS && c; k++) {
        const Sm4shPackEntry *qe = dp->have[k] ? sm4sh_pack_find_anim(&dp->pack[k], anim) : NULL;
        const Clip *q = qe ? sm4sh_clip_load(qe->data, qe->size, sk, anim, loops, NULL) : NULL;
        if (q) c = sm4sh_clip_merge(c, q);
    }
    return c;
}

// The list: each folder's main pack's animation names, the first folder's kept on a repeat.
static void motions_list(Sm4shDemoClips *d, const DemoPacks *dp, u8 folder)
{
    if (!dp->have[0]) return;
    const Sm4shPack *pk = &dp->pack[0];
    d->mot_name = realloc(d->mot_name, sizeof *d->mot_name * (d->nmot + pk->n + 1));
    d->mot_folder = realloc(d->mot_folder, d->nmot + pk->n + 1);
    for (u32 i = 0; i < pk->n; i++) {
        char nm[64];
        if (!pk->e[i].name || !sm4sh_anim_name(pk->e[i].name, nm, sizeof nm) || !nm[0] || strlen(nm) >= sizeof d->mot_name[0]) continue;
        bool dup = false;
        for (u32 k = 0; k < d->nmot && !dup; k++) dup = !strcasecmp(d->mot_name[k], nm);
        if (dup) continue;
        snprintf(d->mot_name[d->nmot], sizeof d->mot_name[0], "%s", nm);
        d->mot_folder[d->nmot++] = folder;
    }
}

// (A loop by its name: the wait motions and the "...Loop" ones.)
static bool loops_by_name(const char *nm) { return strstr(nm, "Wait") || strstr(nm, "Loop"); }

bool sm4sh_demo_load(Sm4shFs *fs, const char *fighter, s32 costume, Sm4shDemoClips *out)
{
    memset(out, 0, sizeof *out);
    u32 vn = 0;
    {   // (a Mii's costume is its body folder: sm4sh_mii_costume)
        s32 folder;
        const char *hat, *label;
        if (sm4sh_mii_costume(fighter, costume, &folder, &hat, &label)) costume = folder;
    }
    u8 *vb = rd(fs, &vn, "fighter/%s/model/body/c%02d/model.vbn", fighter, (int)costume);
    if (!vb) return false;
    Sm4shSkeleton *sk = calloc(1, sizeof *sk);
    if (!sm4sh_skeleton_load(vb, vn, sk)) {
        free(vb);
        free(sk);
        return false;
    }
    free(vb);
    out->sk = sk;
    snprintf(out->fighter, sizeof out->fighter, "%s", fighter);
    DemoPacks res, body, entry;
    demo_packs_load(fs, fighter, "bodyresult", &res);
    demo_packs_load(fs, fighter, "body", &body);
    for (int d = 0; d < SM4SH_DEMO_COUNT; d++) {
        bool loops = d == SM4SH_DEMO_WIN1_WAIT || d == SM4SH_DEMO_WAIT;
        const Clip *c = demo_clip(d < SM4SH_DEMO_WAIT ? &res : &body, sk, kDemoAnim[d], loops);
        if (!c && kDemoAlt[d]) c = demo_clip(&body, sk, kDemoAlt[d], loops);
        out->clip[d] = c;
        out->len[d] = c ? c->length : 0.0F;
    }
    // the list (main packs only: the entries' is small)
    motions_list(out, &body, SM4SH_MOT_BODY);
    motions_list(out, &res, SM4SH_MOT_RESULT);
    memset(&entry, 0, sizeof entry);
    {
        char path[256];
        snprintf(path, sizeof path, "fighter/%s/motion/bodyentry/main.pac", fighter);
        u32 sz = 0;
        entry.bytes[0] = sm4sh_fs_read(fs, path, &sz);
        entry.have[0] = entry.bytes[0] && sm4sh_pack_parse(entry.bytes[0], sz, &entry.pack[0]);
        motions_list(out, &entry, SM4SH_MOT_ENTRY);
    }
    out->mot_clip = calloc(out->nmot + 1, sizeof *out->mot_clip);
    out->mot_bad = calloc(out->nmot + 1, 1);
    demo_packs_free(&res);
    demo_packs_free(&body);
    demo_packs_free(&entry);
    return true;
}

const Clip *sm4sh_motion_clip(Sm4shFs *fs, Sm4shDemoClips *d, u32 i)
{
    if (!d->sk || i >= d->nmot || d->mot_bad[i]) return NULL;
    if (d->mot_clip[i]) return d->mot_clip[i];
    DemoPacks dp;
    u8 f = d->mot_folder[i];
    demo_packs_load(fs, d->fighter, kMotFolder[f], &dp);
    d->mot_clip[i] = demo_clip(&dp, d->sk, d->mot_name[i], loops_by_name(d->mot_name[i]));
    demo_packs_free(&dp);
    if (!d->mot_clip[i]) d->mot_bad[i] = 1;
    return d->mot_clip[i];
}

void sm4sh_demo_free(Sm4shDemoClips *d)
{
    for (int k = 0; k < SM4SH_DEMO_COUNT; k++)
        if (d->clip[k]) sm4sh_clip_free(d->clip[k]);
    for (u32 i = 0; d->mot_clip && i < d->nmot; i++)
        if (d->mot_clip[i]) sm4sh_clip_free(d->mot_clip[i]);
    free(d->mot_clip);
    free(d->mot_bad);
    free(d->mot_name);
    free(d->mot_folder);
    if (d->sk) sm4sh_skeleton_free(d->sk);
    free(d->sk);
    memset(d, 0, sizeof *d);
}

static RmMtx34 demo_mul(const RmMtx34 *a, const RmMtx34 *b)
{
    RmMtx34 o;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) {
            f32 v = a->m[r][0] * b->m[0][c] + a->m[r][1] * b->m[1][c] + a->m[r][2] * b->m[2][c];
            o.m[r][c] = c == 3 ? v + a->m[r][3] : v;
        }
    return o;
}

static f32 s_wide_k = 1.0F;
void sm4sh_model_set_wide(f32 k) { s_wide_k = k; }
// (this thread's poses unstretched whatever the menus' rule: the decal tee's build, suitdraw.c, fits its picture on the unstretched model)
static _Thread_local bool s_wide_off;
void sm4sh_model_wide_off_this_thread(bool off) { s_wide_off = off; }
#define WIDE_K (s_wide_off ? 1.0F : s_wide_k)

bool sm4sh_demo_pose(const Sm4shFighterModel *m, const Sm4shDemoClips *d, s32 demo, f32 frame, RmMtx34 *world)
{
    if (demo < 0 || demo >= SM4SH_DEMO_COUNT) return false;
    return sm4sh_clip_pose(m, d, d->clip[demo], frame, world);
}

static bool clip_pose_impl(const Sm4shFighterModel *m, const Sm4shDemoClips *d, const Clip *clip, f32 frame, RmMtx34 *world);
bool sm4sh_clip_pose(const Sm4shFighterModel *m, const Sm4shDemoClips *d, const Clip *clip, f32 frame, RmMtx34 *world)
{
    return clip && clip_pose_impl(m, d, clip, frame, world);
}

bool sm4sh_rest_pose(const Sm4shFighterModel *m, const Sm4shDemoClips *d, RmMtx34 *world) { return clip_pose_impl(m, d, NULL, 0.0F, world); }

static bool clip_pose_impl(const Sm4shFighterModel *m, const Sm4shDemoClips *d, const Clip *clip, f32 frame, RmMtx34 *world)
{
    if (!d->sk) return false;
    u32 n = d->sk->nbones;
    if (n > 1024) return false;
    // per call, not static: an importer thread frames a pose while the main thread draws another
    BonePose *b = malloc(sizeof *b * (n ? n : 1));
    RmMtx34 *sw = malloc(sizeof *sw * (n ? n : 1));
    anim_pose_rest(&d->sk->core, b);
    if (clip) {
        // Swing chains the motions key out of place (kSwingRest): kept at their rest, where the chain hangs behind the head. The game
        // drapes its swing joints ("SWG_*__swing") by its swing physics over the motion's pose; for capes, skirts and most hair the
        // keys are a fair stand-in (the rest opens Peach's and Zelda's skirts, stiffens Mewtwo's tail), but Zero Suit Samus's ponytail
        // is keyed shortened (joints 0.8 / 0.9 / 1.0 long against the skeleton's 2.8 / 1.6 / 1.9) and turned out sideways in every
        // motion, a stiff rod out of the side of her head in each menu pose where the game shows it hanging (claim
        // sm4sh.model.swing-ponytail). SM_S4_SWINGKEYED=1: the keys as they are.
        static const struct { const char *fighter, *prefix; } kSwingRest[] = {
            { "szerosuit", "SWG_shipo" },
        };
        static int keyed = -1;
        if (keyed < 0) keyed = SM_ENV_ONCE("SM_S4_SWINGKEYED") != NULL;
        const char *pre = NULL;
        for (u32 k = 0; !keyed && k < sizeof kSwingRest / sizeof kSwingRest[0]; k++)
            if (!strcmp(m->name, kSwingRest[k].fighter)) pre = kSwingRest[k].prefix;
        BonePose *keep = pre ? malloc(sizeof *keep * (n ? n : 1)) : NULL;
        if (keep) memcpy(keep, b, sizeof *b * n);
        anim_pose_apply(clip, frame, b, (u16)n);
        if (keep) {
            const size_t lp = strlen(pre);
            for (u32 j = 0; j < n; j++)
                if (!strncmp(d->sk->bone[j].name, pre, lp)) b[j] = keep[j];
            free(keep);
        }
    }
    if (d->sk->trans_n >= 0 && (u32)d->sk->trans_n < n) b[d->sk->trans_n].t = v3(0.0F, 0.0F, 0.0F);   // in place
    u16 *order = malloc(sizeof *order * (n ? n : 1));
    anim_joint_order(d->sk->parent, (u16)n, order);   // parents first (Zero Suit Samus's Paralyzer lists two joints before theirs)
    for (u32 k = 0; k < n; k++) {
        const u32 j = order[k];
        f32 q[4] = { 0.0F, 0.0F, 0.0F, 1.0F };
        if (b[j].flags & SM_BONE_QUAT) memcpy(q, b[j].r, sizeof q);
        else anim_euler_to_quat(b[j].r, q);
        anim_quat_normalize(q);
        f32 x = q[0], y = q[1], z = q[2], w = q[3];
        f32 r[3][3] = {
            { 1.0F - 2.0F * (y * y + z * z), 2.0F * (x * y - z * w), 2.0F * (x * z + y * w) },
            { 2.0F * (x * y + z * w), 1.0F - 2.0F * (x * x + z * z), 2.0F * (y * z - x * w) },
            { 2.0F * (x * z - y * w), 2.0F * (y * z + x * w), 1.0F - 2.0F * (x * x + y * y) },
        };
        const f32 sc[3] = { b[j].s.x, b[j].s.y, b[j].s.z };
        RmMtx34 l;
        for (int rr = 0; rr < 3; rr++)
            for (int c = 0; c < 3; c++) l.m[rr][c] = r[rr][c] * sc[c];
        l.m[0][3] = b[j].t.x, l.m[1][3] = b[j].t.y, l.m[2][3] = b[j].t.z;
        s32 p = d->sk->bone[j].parent;
        sw[j] = p >= 0 && (u32)p < n && p != (s32)j ? demo_mul(&sw[p], &l) : l;
    }
    free(order);
    // the wide rule's menu poses (sm4sh_model_set_wide; sm_wide.h): about the model's origin, the neck and the head's joints carried
    if (WIDE_K != 1.0F && d->sk->neck >= 0 && (u32)d->sk->neck < n && n <= SM_MAX_BONES) {
        u8 head[SM_MAX_BONES];
        sm_wide_head_mask(n, d->sk->parent, NULL, d->sk->neck, head);
        const f32 sx = sm_wide_shift(WIDE_K, 0.0F, sw[d->sk->neck].m[0][3]), sz = sm_wide_shift(WIDE_K, 0.0F, sw[d->sk->neck].m[2][3]);
        for (u32 j = 0; j < n; j++) {
            if (head[j]) sm_wide_mtx34_head(sw[j].m, sx, sz);
            else sm_wide_mtx34_body(sw[j].m, WIDE_K, 0.0F, 0.0F);
        }
    }
    // model bone i is VBN bone i of the same costume; a bone past the skeleton keeps its bind
    for (u32 i = 0; i < m->nbones; i++) world[i] = i < n ? sw[i] : m->bind[i];
    free(b);
    free(sw);
    return true;
}

// Measured off the Cemu recordings pikmin_smash_f / _hi / _lw and sp_koopajr_smash_hold (S4-SPECIALS-B): the hurtboxes of a fighter holding a
// smash move together by a fresh offset each tick, none on the hold's frames 0 and 1, then about 0.3 .. 0.39 rms an axis (Bowser Jr.'s
// three body boxes over his whole 60-frame charge, from their mean) at every frame to the charge's end. The game's series (a native shake
// request) is not read: the size is fitted, the direction a hash of the tick and port.
bool sm4sh_charge_shake(u32 hold_frame, u64 tick, s32 port, f32 out[2])
{
    if (hold_frame < 2) return false;
    const f32 amp = 0.33F * 1.7320508F;   // (a uniform spread of +-amp has that rms)
    u32 h = (u32)tick * 0x9E3779B1u ^ (u32)(port + 1) * 0x85EBCA77u;
    for (int k = 0; k < 2; k++) {
        h ^= h >> 15, h *= 0x2C1B3C6Du, h ^= h >> 12, h *= 0x297A2D39u, h ^= h >> 15;
        out[k] = ((f32)(h >> 8) * (1.0F / 8388608.0F) - 1.0F) * amp;
    }
    return true;
}
