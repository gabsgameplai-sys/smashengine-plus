// melee_ptcl.c — Melee's particle system, render-side (see melee_ptcl.h for the spec's map).
#include "melee_ptcl.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "gxtex.h"
#include "melee_skel.h"
#include "sm_be.h"

// HSD_Particle.kind bits (psstructs.h HSD_ParticleKind, plus the physics and joint bits the
// interpreter uses)
enum {
    K_GRAV = 1 << 0, K_FRIC = 1 << 1, K_TORNADO = 1 << 2, K_TEXEDGE = 1 << 3, K_COMTLUT = 1 << 4,
    K_MIRROR_S = 1 << 5, K_MIRROR_T = 1 << 6, K_PRIMENV = 1 << 7, K_TEXNEAR = 1 << 9, K_TEXTURE = 1 << 10,
    K_STOP = 1 << 11, K_JOBJ = 1 << 15, K_FLIP_S = 1 << 18, K_FLIP_T = 1 << 19, K_TRAIL = 1 << 20,
    K_DIRVEC = 1 << 21, K_FOG = 1 << 24, K_POINT = 1 << 30, K_LIGHT = 1u << 31,
};

// HSD_Generator.type bits: the shape in the low nibble; 0x80 kill the family with it; 0x100 attached
// to a joint; 0x200 its position follows it; 0x400 emission turns with it; 0x800 the SRT's
// translation follows it; 0x1000 the SRT's scale follows it.
enum { T_KILLFAM = 0x80, T_ATTACH = 0x100, T_FOLLOW = 0x200, T_TURN = 0x400, T_SRT_POS = 0x800, T_SRT_SCALE = 0x1000 };

static const f32 kPi = 3.14159265358979F;

// --- random numbers (HSD_Randf's role; our own stream) ------------------------------------------

static f32 rnd(MptSystem *s)
{
    u32 x = s->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s->rng = x;
    return (f32)(x >> 8) * (1.0F / 16777216.0F);
}

// --- banks ----------------------------------------------------------------------------------------

static const u8 *cmdlist(const MptSystem *s, u32 bank, u32 id)
{
    const MptBank *b = &s->bank[bank];
    if (!b->loaded || id < b->cmd_base || id - b->cmd_base >= b->cmd_count) return NULL;
    u32 off = b->cmd[id - b->cmd_base];
    return off ? b->bytes + off : NULL;
}

static void bank_free(MptBank *b, const VfxGpu *gpu)
{
    for (u32 g = 0; g < b->ntg; g++) {
        MptTexGroup *t = &b->tg[g];
        for (u32 i = 0; i < 64; i++)
            if (t->gpu[i] && gpu && gpu->tex_destroy) gpu->tex_destroy(gpu->user, t->gpu[i]);
    }
    free(b->tg);
    free(b->cmd);
    free(b->bytes);
    memset(b, 0, sizeof *b);
}

// HSD_PSCmdList fields (big-endian)
static u16 cl_type(const u8 *c) { return be_u16(c + 0x0); }
static u16 cl_tex(const u8 *c) { return be_u16(c + 0x2); }
static u16 cl_genlife(const u8 *c) { return be_u16(c + 0x4); }
static u16 cl_life(const u8 *c) { return be_u16(c + 0x6); }
static u32 cl_kind(const u8 *c) { return be_u32(c + 0x8); }
static f32 cl_f(const u8 *c, u32 off) { return be_f32(c + off); }

bool mpt_bank_load(MptSystem *s, u32 bank, const u8 *file, u32 file_len, u32 cmd, u32 tex)
{
    if (bank >= MPT_BANKS || cmd + 12 > file_len || tex + 4 > file_len) return false;
    MptBank *b = &s->bank[bank];
    bank_free(b, NULL);
    // The blocks' offsets are relative to their own starts; keep the whole file's bytes (the banks
    // point anywhere after their headers) and rebase each offset to the file.
    b->bytes = malloc(file_len);
    memcpy(b->bytes, file, file_len);
    const u8 *cb = file + cmd;
    u16 version = be_u16(cb);
    u32 first;
    if (version == 0) {   // ref: psInitDataBankLoad case 0
        b->cmd_base = 0;
        b->cmd_count = be_u32(cb + 4);
        first = cmd + 8;
    } else if (version >= 0x40 && version <= 0x43) {
        b->cmd_base = be_u32(cb + 4);
        b->cmd_count = be_u32(cb + 8);
        first = cmd + 12;
    } else {
        bank_free(b, NULL);
        return false;
    }
    if (first + 4 * b->cmd_count > file_len || b->cmd_count > 100000) {
        bank_free(b, NULL);
        return false;
    }
    b->cmd = calloc(b->cmd_count ? b->cmd_count : 1, sizeof *b->cmd);
    for (u32 i = 0; i < b->cmd_count; i++) {
        u32 o = be_u32(file + first + 4 * i);
        if (!o || cmd + o + 0x3C > file_len) continue;
        b->cmd[i] = cmd + o;
        // psInitDataBankLocate's phase 2: every list sorts in bucket 4 unless a generator says otherwise
        u32 k = be_u32(b->bytes + b->cmd[i] + 8);
        k = (k & 0xF1FFFFFFu) | 0x08000000u;
        be_w32(b->bytes + b->cmd[i] + 8, k);
    }
    // texture groups (phase 3)
    b->ntg = be_u32(file + tex);
    if (b->ntg > 4096 || tex + 4 + 4 * b->ntg > file_len) b->ntg = 0;
    b->tg = calloc(b->ntg ? b->ntg : 1, sizeof *b->tg);
    for (u32 g = 0; g < b->ntg; g++) {
        u32 o = be_u32(file + tex + 4 + 4 * g);
        if (!o || tex + o + 0x18 > file_len) continue;
        const u8 *tgp = file + tex + o;
        MptTexGroup *t = &b->tg[g];
        t->num = be_u32(tgp);
        t->fmt = be_u32(tgp + 4);
        t->tlutfmt = be_u32(tgp + 8);
        t->w = be_u32(tgp + 12);
        t->h = be_u32(tgp + 16);
        t->palnum = be_u16(tgp + 20);
        t->palflag = be_u16(tgp + 22);
        if (t->num > 64 || t->w > 1024 || t->h > 1024) {
            t->num = 0;
            continue;
        }
        size_t need = gxtex_size(t->fmt, t->w, t->h);
        for (u32 i = 0; i < t->num; i++) {
            u32 io = be_u32(tgp + 24 + 4 * i);
            if (io && tex + io + need <= file_len) t->tex[i] = b->bytes + tex + io;
        }
        if (gxtex_indexed(t->fmt)) {
            // palettes: one (palflag & 1), palnum of them, or one per image
            u32 np = (t->palflag & 1) ? 1 : t->palnum ? t->palnum : t->num;
            if (np > 64) np = 64;
            u32 pn = t->fmt == GX_TF_C4 ? 16 : 256;
            for (u32 i = 0; i < np; i++) {
                u32 po = be_u32(tgp + 24 + 4 * (t->num + i));
                if (po && tex + po + pn * 2 <= file_len) t->pal[i] = b->bytes + tex + po;
            }
            t->npal = np;
        }
    }
    b->loaded = true;
    return true;
}

// The pools empty, the lists and counters and the random stream at their start (the banks, the camera and the hooks kept).
static void pools_init(MptSystem *s)
{
    memset(s->p, 0, sizeof s->p);
    memset(s->g, 0, sizeof s->g);
    memset(s->srt, 0, sizeof s->srt);
    memset(s->slot, 0, sizeof s->slot);
    memset(s->slot_set, 0, sizeof s->slot_set);
    s->nptcl = s->ngen = s->nsrt = s->peak_ptcl = 0;
    s->dropped_ptcl = s->dropped_gen = 0;
    s->nhide_owner = 0;
    for (u32 i = 0; i < MPT_MAX_PTCL; i++) s->p[i].next = i + 1 < MPT_MAX_PTCL ? (u16)(i + 1) : MPT_NONE;
    for (u32 i = 0; i < MPT_MAX_GEN; i++) s->g[i].next = i + 1 < MPT_MAX_GEN ? (u16)(i + 1) : MPT_NONE;
    for (u32 i = 0; i < MPT_MAX_SRT; i++) s->srt[i].next_free = i + 1 < MPT_MAX_SRT ? (u16)(i + 1) : MPT_NONE;
    s->pfree = s->gfree = s->sfree = 0;
    for (u32 l = 0; l < MPT_LINKS; l++) s->head[l] = MPT_NONE;
    s->ghead = s->gnew = MPT_NONE;
    s->idcounter = 0x100;
    s->rng = 0x9E3779B9u;
}

void mpt_init(MptSystem *s, MptResolver resolve, void *user)
{
    memset(s, 0, sizeof *s);
    s->resolve = resolve;
    s->resolve_user = user;
    pools_init(s);
}

void mpt_reset(MptSystem *s) { pools_init(s); }

void mpt_bank_free(MptSystem *s, u32 bank, const VfxGpu *gpu)
{
    if (bank < MPT_BANKS) bank_free(&s->bank[bank], gpu);
}

void mpt_free(MptSystem *s, const VfxGpu *gpu)
{
    for (u32 b = 0; b < MPT_BANKS; b++) bank_free(&s->bank[b], gpu);
}

// --- SRTs (psappsrt.c) ------------------------------------------------------------------------------

static u16 srt_new(MptSystem *s, u8 status, u16 idnum)
{
    if (s->sfree == MPT_NONE) return MPT_NONE;
    u16 i = s->sfree;
    MptSrt *t = &s->srt[i];
    s->sfree = t->next_free;
    memset(t, 0, sizeof *t);
    t->alive = 1;
    t->used = 1;
    t->status = status;
    t->scale = (Vec3){ 1, 1, 1 };
    t->gen = MPT_NONE;
    t->idnum = idnum;
    s->nsrt++;
    return i;
}

static void srt_release(MptSystem *s, u16 i)
{
    if (i == MPT_NONE) return;
    MptSrt *t = &s->srt[i];
    if (!t->alive || --t->used) return;
    t->alive = 0;
    t->next_free = s->sfree;
    s->sfree = i;
    s->nsrt--;
}

static void srt_attach(MptSystem *s, u16 *slot, u16 i)
{
    if (i == MPT_NONE || *slot != MPT_NONE) return;
    *slot = i;
    s->srt[i].used++;
}

static void srt_matrix(MptSrt *t)
{
    MeleeMtx m;
    mskel_srt_mtx(&m, t->scale, t->rot, t->translate);
    memcpy(t->mmtx, m.m, sizeof t->mmtx);
}

// --- particles (particle.c) -----------------------------------------------------------------------

static u16 idnum_next(MptSystem *s)
{
    s->idcounter++;
    if (s->idcounter < 0x100) s->idcounter = 0x100;
    return s->idcounter;
}

static void ptcl_interpret(MptSystem *s, u16 pi, u16 prev, u16 *next_out);

// psGenerateParticle0: `after` is the particle to insert behind (MPT_NONE: the list's head).
static u16 ptcl_new(MptSystem *s, u16 after, u32 link, u32 bank, u32 kind, u32 texgroup, u32 cmd, s32 life, bool palflag,
                    Vec3 pos, Vec3 vel, f32 size, f32 grav, f32 fric, u16 gen, bool interpret)
{
    if (s->pfree == MPT_NONE) {
        s->dropped_ptcl++;
        return MPT_NONE;
    }
    u16 i = s->pfree;
    MptPtcl *p = &s->p[i];
    s->pfree = p->next;
    memset(p, 0, sizeof *p);
    p->alive = 1;
    s->nptcl++;
    if (s->nptcl > s->peak_ptcl) s->peak_ptcl = s->nptcl;
    p->idnum = gen != MPT_NONE ? s->g[gen].idnum : idnum_next(s);
    p->owner = gen != MPT_NONE ? s->g[gen].owner : 0;
    p->srt = MPT_NONE;
    if (gen != MPT_NONE && s->g[gen].srt != MPT_NONE) srt_attach(s, &p->srt, s->g[gen].srt);
    if (after == MPT_NONE) {
        p->next = s->head[link];
        s->head[link] = i;
    } else {
        p->next = s->p[after].next;
        s->p[after].next = i;
    }
    p->bank = (u8)bank;
    p->link = (u8)link;
    p->kind = kind | (palflag ? K_COMTLUT : 0);
    p->texgroup = (u8)texgroup;
    p->pos = pos;
    p->vel = vel;
    p->size = size;
    p->grav = grav;
    p->fric = fric;
    p->life = (u16)(life + 1);
    p->cmd = cmd;
    p->wait = cmd ? 1 : 0;
    p->pal = 0xFF;
    memset(p->prim, 0xFF, 4);
    p->acmp_mode = 0x33;
    p->acmp1 = 1;
    p->acmp2 = 0xFF;
    p->gen = gen;
    if (gen != MPT_NONE) s->g[gen].nchild++;
    p->mat_rgb = p->mat_a = p->amb_rgb = p->amb_a = 0xFF;
    p->trail = 1.0F;
    p->fade = 1.0F;
    if (gen != MPT_NONE && s->g[gen].srt_per_particle && p->srt != MPT_NONE) {
        // efLib_Cb_ParticleRender (the hookCreate efLib_Cb_PtclAppSRTHook installs): a private copy of
        // the SRT as it is now, computed once
        MptSrt old = s->srt[p->srt];
        srt_release(s, p->srt);
        p->srt = srt_new(s, 1, p->idnum);
        if (p->srt != MPT_NONE) {
            s->srt[p->srt].translate = old.translate;
            s->srt[p->srt].rot = old.rot;
            s->srt[p->srt].scale = old.scale;
        } else {
            p->wait = 0, p->size = 0.0F, p->life = 1;
        }
    }
    if (interpret) ptcl_interpret(s, i, MPT_NONE, NULL);
    return i;
}

// A child from a command list, as the interpreter's spawn commands do (psSpawnChild).
static u16 ptcl_child(MptSystem *s, u16 parent, u32 id)
{
    MptPtcl *pp = &s->p[parent];
    const u8 *cl = cmdlist(s, pp->bank, id);
    if (!cl || pp->link >= MPT_LINKS) return MPT_NONE;
    const MptBank *b = &s->bank[pp->bank];
    u32 tgi = cl_tex(cl);
    bool palflag = tgi < b->ntg && b->tg[tgi].palflag != 0;
    return ptcl_new(s, parent, pp->link, pp->bank, cl_kind(cl), tgi, (u32)(cl - b->bytes) + 0x3C, cl_life(cl), palflag,
                    (Vec3){ 0, 0, 0 }, (Vec3){ cl_f(cl, 0x14), cl_f(cl, 0x18), cl_f(cl, 0x1C) }, cl_f(cl, 0x2C),
                    cl_f(cl, 0xC), cl_f(cl, 0x10), MPT_NONE, false);
}

static u32 remap(const MptSystem *s, u32 bank, u32 idx)
{
    const MptBank *b = &s->bank[bank];
    return b->remap && idx < b->nremap ? b->remap[idx] : idx;
}

static MptGen *gen_from_ptcl(MptSystem *s, u16 pi, u32 id, bool setkind, u8 flags);

static void kill_family_of_gen(MptSystem *s, u16 gi);

// hsd_80398F8C (command A9): turn the velocity by `angle` about itself, at a random roll.
static void spread(MptSystem *s, MptPtcl *p, f32 angle)
{
    f32 vx = p->vel.x, vy = p->vel.y, vz = p->vel.z;
    f32 az = fabsf(vz) < 1.1754944e-38F ? (vy >= 0.0F ? 1.5707964F : -1.5707964F) : atan2f(vy, vz);
    f32 sa = sinf(az), ca = cosf(az);
    f32 t = vy * sa + vz * ca;
    f32 el = fabsf(t) < 1.1754944e-38F ? (vx >= 0.0F ? 1.5707964F : -1.5707964F) : atan2f(vx, t);
    f32 se = sinf(el), ce = cosf(el);
    f32 mag = sqrtf(vx * vx + vy * vy + vz * vz);
    f32 roll = kPi * rnd(s) * 2.0F;
    f32 sn = mag * sinf(angle);
    f32 cr = sn * cosf(roll), sr = sn * sinf(roll), cn = mag * cosf(angle);
    p->vel.x = cr * ce + cn * se;
    p->vel.y = ce * (cn * sa) + (se * (-cr * sa) + sr * ca);
    p->vel.z = ce * (cn * ca) + (se * (-cr * ca) - sr * sa);
}

static u8 lerp8(u8 target, u8 cur, u16 rem, u16 cnt)
{
    s32 step = ((s32)rem << 16) / (s32)cnt;
    return (u8)((((s32)target << 16) + step * ((s32)cur - (s32)target)) >> 16);
}

static void settle4(u8 cur[4], const u8 tgt[4], u16 rem, u16 cnt)
{
    if (!cnt) return;
    for (int k = 0; k < 4; k++) cur[k] = lerp8(tgt[k], cur[k], rem, cnt);
}

static u8 clamp8f(f32 v) { return v < 0.0F ? 0 : v > 255.0F ? 255 : (u8)(s32)v; }

static f32 rdf(const u8 **pc)
{
    f32 v = be_f32(*pc);
    *pc += 4;
    return v;
}

static u16 rdcount(const u8 **pc)
{
    u16 c = *(*pc)++;
    if (c & 0x80) c = (u16)(((c & 0x7F) << 8) + *(*pc)++);
    return c;
}

static void enable_texture(MptSystem *s, MptPtcl *p)
{
    const MptBank *b = &s->bank[p->bank];
    if (p->texgroup < b->ntg) {
        const MptTexGroup *t = &b->tg[p->texgroup];
        if (p->pose < t->num && t->tex[p->pose]) p->kind |= K_TEXTURE;
    }
}

// The attachment of a child generator to its parent particle (the 0xA5 / 0xEF / 0xF0 epilogue).
static void child_gen_place(MptSystem *s, MptPtcl *pp, MptGen *gc)
{
    if (pp->srt != MPT_NONE) {
        if (gc->srt == MPT_NONE) return;
        if (gc->srt == pp->srt) gc->pos = pp->pos;
        else s->srt[gc->srt].translate = s->srt[pp->srt].translate;
    } else if (gc->srt != MPT_NONE) {
        s->srt[gc->srt].translate = pp->pos;
    } else {
        gc->pos = pp->pos;
    }
}

static void unlink_ptcl(MptSystem *s, u16 pi, u16 prev)
{
    MptPtcl *p = &s->p[pi];
    if (prev == MPT_NONE) s->head[p->link] = p->next;
    else s->p[prev].next = p->next;
}

static void free_ptcl(MptSystem *s, u16 pi)
{
    MptPtcl *p = &s->p[pi];
    if (p->gen != MPT_NONE && s->g[p->gen].alive && s->g[p->gen].nchild) s->g[p->gen].nchild--;
    srt_release(s, p->srt);
    if (p->kind & K_JOBJ) s->slot_set[(p->kind >> 12) & 7] = 0;
    p->alive = 0;
    p->next = s->pfree;
    s->pfree = pi;
    s->nptcl--;
}

// hsd_8039930C: one frame of a particle. Returns (in *next_out) the particle to continue the list
// with; `prev` is the one before it in its list.
static void ptcl_interpret(MptSystem *s, u16 pi, u16 prev, u16 *next_out)
{
    MptPtcl *p = &s->p[pi];
    if (next_out) *next_out = p->next;
    if (p->kind & K_STOP) return;
    if (p->size_n) {
        p->size += (p->size_t - p->size) / (f32)p->size_n;
        p->size_n--;
    }
    if (p->prim_n && --p->prim_rem == 0) p->prim_n = 0, memcpy(p->prim, p->prim_t, 4);
    if (p->env_n && --p->env_rem == 0) p->env_n = 0, memcpy(p->env, p->env_t, 4);
    if (p->mat_n && --p->mat_rem == 0) p->mat_n = 0, p->mat_rgb = p->mat_rgb_t, p->mat_a = p->mat_a_t;
    if (p->amb_n && --p->amb_rem == 0) p->amb_n = 0, p->amb_rgb = p->amb_rgb_t, p->amb_a = p->amb_a_t;
    if (p->acmp_n && --p->acmp_rem == 0) p->acmp_n = 0, p->acmp1 = p->acmp1_t, p->acmp2 = p->acmp2_t;
    if (p->rot_n) {
        p->rot += (p->rot_t - p->rot) / (f32)p->rot_n;
        p->rot_n--;
    }
    if (p->wait && --p->wait == 0) {
        const MptBank *b = &s->bank[p->bank];
        const u8 *base = b->bytes + p->cmd;
        const u8 *pc = base + p->pc;
        const u8 *end = b->bytes + (size_t)0x7FFFFFFF;   // the bytecode ends itself
        (void)end;
        u16 operand = 0;
        for (;;) {
            u8 op = *pc++;
            if (op < 0x80) {
                operand = op & 0x1F;
                if (op & 0x20) operand = (u16)((operand << 8) + *pc++);
                if ((op & 0xC0) == 0x40) {   // texture pose
                    p->pose = *pc++;
                    enable_texture(s, p);
                }
            } else {
                operand = 0;
                u8 cls = op & 0xF8;
                if (cls > 0x98) {
                    cls = op & 0xF0;
                    if (cls != 0xC0 && cls != 0xD0) cls = op;
                }
                switch (cls) {
                case 0x80:
                    if (op & 1) p->pos.x = rdf(&pc);
                    if (op & 2) p->pos.y = rdf(&pc);
                    if (op & 4) p->pos.z = rdf(&pc);
                    break;
                case 0x88:
                    if (op & 1) p->pos.x += rdf(&pc);
                    if (op & 2) p->pos.y += rdf(&pc);
                    if (op & 4) p->pos.z += rdf(&pc);
                    break;
                case 0x90:
                    if (op & 1) p->vel.x = rdf(&pc);
                    if (op & 2) p->vel.y = rdf(&pc);
                    if (op & 4) p->vel.z = rdf(&pc);
                    break;
                case 0x98:
                    if (op & 1) p->vel.x += rdf(&pc);
                    if (op & 2) p->vel.y += rdf(&pc);
                    if (op & 4) p->vel.z += rdf(&pc);
                    break;
                case 0xA0:
                    p->size_n = rdcount(&pc);
                    p->size_t = rdf(&pc);
                    if (!p->size_n) p->size = p->size_t;
                    break;
                case 0xA1: p->kind &= ~(u32)K_TEXTURE; break;
                case 0xA2:
                    p->grav = rdf(&pc);
                    if (p->grav == 0.0F) p->kind &= ~(u32)K_GRAV;
                    else p->kind |= K_GRAV;
                    break;
                case 0xA3:
                    p->fric = rdf(&pc);
                    if (p->fric == 1.0F) p->kind &= ~(u32)K_FRIC;
                    else p->kind |= K_FRIC;
                    break;
                case 0xA4:
                case 0xF1:
                case 0xB9:
                case 0xF2:
                case 0xAA: {
                    u32 idx = (u32)(pc[0] << 8) + pc[1];
                    pc += 2;
                    if (cls == 0xAA) {
                        u32 range = (u32)(pc[0] << 8) + pc[1];
                        pc += 2;
                        idx += (u32)(s32)((f32)range * rnd(s));
                    }
                    if (cls == 0xF1 || cls == 0xF2 || cls == 0xAA) idx = remap(s, p->bank, idx);
                    u16 c = ptcl_child(s, pi, idx);
                    p = &s->p[pi];
                    if (c != MPT_NONE) {
                        MptPtcl *cp = &s->p[c];
                        cp->idnum = p->idnum;
                        cp->owner = p->owner;
                        cp->gen = p->gen;
                        if (p->gen != MPT_NONE) s->g[p->gen].nchild++;
                        srt_attach(s, &cp->srt, p->srt);
                        cp->pos = p->pos;
                        if (cls == 0xB9 || cls == 0xF2) cp->vel = p->vel;
                        ptcl_interpret(s, c, pi, NULL);
                        p = &s->p[pi];
                    }
                    break;
                }
                case 0xA5:
                case 0xEF:
                case 0xF0: {
                    u32 idx = (u32)(pc[0] << 8) + pc[1];
                    pc += 2;
                    u8 flags = 0;
                    if (cls != 0xA5) flags = *pc++;
                    if (cls == 0xF0) idx = remap(s, p->bank, idx);
                    gen_from_ptcl(s, pi, idx, cls != 0xA5, flags);
                    p = &s->p[pi];
                    break;
                }
                case 0xA6: {
                    u32 base_l = (u32)(pc[0] << 8) + pc[1];
                    u32 range = (u32)(pc[2] << 8) + pc[3];
                    pc += 4;
                    p->life = (u16)(base_l + (u32)(s32)((f32)range * rnd(s)));
                    break;
                }
                case 0xA7: {
                    u32 thr = *pc++;
                    if ((s32)thr >= (s32)(100.0F * rnd(s))) {
                        p->life = 1;
                        goto exit_loop;
                    }
                    break;
                }
                case 0xA8: {
                    f32 v = rdf(&pc);
                    p->pos.x += 2.0F * v * rnd(s) - v;
                    v = rdf(&pc);
                    p->pos.y += 2.0F * v * rnd(s) - v;
                    v = rdf(&pc);
                    p->pos.z += 2.0F * v * rnd(s) - v;
                    break;
                }
                case 0xA9: spread(s, p, rdf(&pc)); break;
                case 0xAB: {
                    f32 k = rdf(&pc);
                    p->vel.x *= k, p->vel.y *= k, p->vel.z *= k;
                    break;
                }
                case 0xAC: {
                    p->size_n = rdcount(&pc);
                    p->size_t = rdf(&pc);
                    f32 range = rdf(&pc);
                    p->size_t += range * rnd(s);
                    if (!p->size_n) p->size = p->size_t;
                    break;
                }
                case 0xAD: p->kind |= K_PRIMENV; break;
                case 0xAE: p->kind &= ~(u32)(K_MIRROR_S | K_MIRROR_T); break;
                case 0xAF: p->kind = (p->kind & ~(u32)K_MIRROR_T) | K_MIRROR_S; break;
                case 0xB0: p->kind = (p->kind & ~(u32)K_MIRROR_S) | K_MIRROR_T; break;
                case 0xB1: p->kind |= K_MIRROR_S | K_MIRROR_T; break;
                case 0xB2: {   // take the SRT into the position and let it go
                    MptSrt *t = mpt_srt(s, p->srt);
                    if (!t || t->screen) break;
                    if (t->gen != MPT_NONE && s->g[t->gen].alive) {
                        // hsd_803983A4: refresh the SRT from its generator's joint first
                        MptGen *g = &s->g[t->gen];
                        f32 m[3][4];
                        if (!(g->kind & 0x800) && (g->type & T_ATTACH) && g->anchor.kind && s->resolve &&
                            s->resolve(s->resolve_user, &g->anchor, m)) {
                            if (g->type & T_FOLLOW) g->pos = (Vec3){ m[0][3], m[1][3], m[2][3] };
                            if (g->type & T_SRT_POS) t->translate = (Vec3){ m[0][3] + g->srt_off.x, m[1][3] + g->srt_off.y, m[2][3] + g->srt_off.z };
                        }
                    }
                    srt_matrix(t);
                    Vec3 q = p->pos;   // the game reuses the updated x and y (psappsrt use as written)
                    q.x = t->mmtx[0][0] * q.x + t->mmtx[0][1] * q.y + t->mmtx[0][2] * q.z + t->mmtx[0][3];
                    q.y = t->mmtx[1][0] * q.x + t->mmtx[1][1] * q.y + t->mmtx[1][2] * q.z + t->mmtx[1][3];
                    q.z = t->mmtx[2][0] * q.x + t->mmtx[2][1] * q.y + t->mmtx[2][2] * q.z + t->mmtx[2][3];
                    p->pos = q;
                    srt_release(s, p->srt);
                    p->srt = MPT_NONE;
                    break;
                }
                case 0xB3:
                    if (p->acmp_n) {
                        p->acmp1 = lerp8(p->acmp1_t, p->acmp1, p->acmp_rem, p->acmp_n);
                        p->acmp2 = lerp8(p->acmp2_t, p->acmp2, p->acmp_rem, p->acmp_n);
                    }
                    p->acmp_n = rdcount(&pc);
                    p->acmp_mode = *pc++;
                    p->acmp1_t = pc[0];
                    p->acmp2_t = pc[1];
                    pc += 2;
                    if (!p->acmp_n) {
                        p->acmp1 = p->acmp1_t, p->acmp2 = p->acmp2_t;
                        p->acmp_rem = 0;
                    } else {
                        p->acmp_rem = p->acmp_n;
                    }
                    break;
                case 0xB4: p->kind |= K_TEXNEAR; break;
                case 0xB5: p->kind &= ~(u32)K_TEXNEAR; break;
                case 0xB6:
                    p->rot_n = rdcount(&pc);
                    p->rot_t += rdf(&pc);
                    if (!p->rot_n) p->rot = p->rot_t;
                    break;
                case 0xB7: {   // aim the velocity at a joint slot
                    u32 k = (u32)(*pc++ + p->jofs) & 7;
                    if (!s->slot_set[k]) break;
                    Vec3 t = s->slot[k];
                    f32 sp = sqrtf(p->vel.x * p->vel.x + p->vel.y * p->vel.y + p->vel.z * p->vel.z);
                    f32 dx = t.x - p->pos.x, dy = t.y - p->pos.y, dz = t.z - p->pos.z;
                    f32 d = dx * dx + dy * dy + dz * dz;
                    if (d == 0.0F) break;
                    d = sqrtf(d);
                    f32 k2 = sp / d;
                    p->vel = (Vec3){ dx * k2, dy * k2, dz * k2 };
                    break;
                }
                case 0xB8: {   // pulled toward a joint slot, gone within range (hsd_803991D8)
                    u32 k = (u32)(*pc++ + p->jofs) & 7;
                    f32 force = rdf(&pc), range = rdf(&pc);
                    if (!s->slot_set[k] || range < 0.0F) break;
                    Vec3 t = s->slot[k];
                    f32 dx = t.x - p->pos.x, dy = t.y - p->pos.y, dz = t.z - p->pos.z;
                    f32 d = dx * dx + dy * dy + dz * dz;
                    if (d <= range * range) {
                        p->life = 1;
                        goto exit_loop;
                    }
                    if (d != 0.0F) {
                        f32 k2 = force / d;
                        p->vel.x += k2 * dx, p->vel.y += k2 * dy, p->vel.z += k2 * dz;
                    }
                    break;
                }
                case 0xBA:
                case 0xBB: {   // a random change of the prim / env target
                    u8 *cur = cls == 0xBA ? p->prim : p->env, *tgt = cls == 0xBA ? p->prim_t : p->env_t;
                    u16 *n = cls == 0xBA ? &p->prim_n : &p->env_n, *rem = cls == 0xBA ? &p->prim_rem : &p->env_rem;
                    settle4(cur, tgt, *rem, *n);
                    for (int k = 0; k < 4; k++) {
                        f32 r = rnd(s);
                        s8 dv = (s8)*pc++;
                        tgt[k] = clamp8f((f32)tgt[k] + (f32)(dv << 1) * r);
                    }
                    if (!*n) memcpy(cur, tgt, 4);
                    else *rem = *n;
                    break;
                }
                case 0xBC: {
                    p->pose = *pc++;
                    f32 range = *pc++;
                    p->pose = (u8)(s32)(range * rnd(s) + (f32)p->pose);
                    enable_texture(s, p);
                    break;
                }
                case 0xBD: {
                    f32 sp = rdf(&pc), range = rdf(&pc);
                    sp += range * rnd(s);
                    f32 m = sqrtf(p->vel.x * p->vel.x + p->vel.y * p->vel.y + p->vel.z * p->vel.z);
                    if (m > 1e-10F) {
                        sp /= m;
                        p->vel.x *= sp, p->vel.y *= sp, p->vel.z *= sp;
                    }
                    break;
                }
                case 0xBE:
                    p->vel.x *= rdf(&pc);
                    p->vel.y *= rdf(&pc);
                    p->vel.z *= rdf(&pc);
                    break;
                case 0xBF: {
                    u32 k = *pc++;
                    p->kind |= (((k + p->jofs) & 7) << 12) | K_JOBJ;
                    break;
                }
                case 0xC0:
                case 0xD0: {   // prim / env target, channel by channel, over a count
                    u8 *cur = cls == 0xC0 ? p->prim : p->env, *tgt = cls == 0xC0 ? p->prim_t : p->env_t;
                    u16 *n = cls == 0xC0 ? &p->prim_n : &p->env_n, *rem = cls == 0xC0 ? &p->prim_rem : &p->env_rem;
                    settle4(cur, tgt, *rem, *n);
                    *n = rdcount(&pc);
                    memcpy(tgt, cur, 4);
                    for (int k = 0; k < 4; k++)
                        if (op & (1 << k)) tgt[k] = *pc++;
                    if (!*n) {
                        memcpy(cur, tgt, 4);
                        *rem = 0;
                    } else {
                        *rem = *n;
                    }
                    break;
                }
                case 0xE0: {   // the same random change to both targets
                    settle4(p->prim, p->prim_t, p->prim_rem, p->prim_n);
                    settle4(p->env, p->env_t, p->env_rem, p->env_n);
                    for (int k = 0; k < 4; k++) {
                        f32 r = rnd(s);
                        s8 dv = (s8)*pc++;
                        r = (f32)(dv << 1) * r;
                        p->prim_t[k] = clamp8f((f32)p->prim_t[k] + r);
                        p->env_t[k] = clamp8f((f32)p->env_t[k] + r);
                    }
                    if (!p->prim_n) memcpy(p->prim, p->prim_t, 4);
                    p->prim_rem = p->prim_n;
                    if (!p->env_n) memcpy(p->env, p->env_t, 4);
                    p->env_rem = p->env_n;
                    break;
                }
                case 0xE9: {   // a stepped random change, channels and targets chosen by flags
                    settle4(p->prim, p->prim_t, p->prim_rem, p->prim_n);
                    settle4(p->env, p->env_t, p->env_rem, p->env_n);
                    u32 flags = *pc++, timing = *pc++;
                    f32 scale = timing ? (f32)(s32)((f32)(timing + 1) * rnd(s)) / (f32)timing : rnd(s);
                    for (int k = 0; k < 4; k++) {
                        if (!(flags & (1u << k))) continue;
                        s8 dv = (s8)*pc++;
                        f32 d;
                        if (k < 3) {
                            d = scale * (f32)(dv << 1);
                        } else {
                            f32 ar = rnd(s);
                            ar = (f32)(s32)((f32)(timing + 1) * ar);
                            d = ((f32)(dv << 1) * ar) / (f32)timing;
                        }
                        if (flags & 0x10) p->prim_t[k] = clamp8f((f32)p->prim_t[k] + d);
                        if (flags & 0x20) p->env_t[k] = clamp8f((f32)p->env_t[k] + d);
                    }
                    if (!p->prim_n) memcpy(p->prim, p->prim_t, 4);
                    p->prim_rem = p->prim_n;
                    if (!p->env_n) memcpy(p->env, p->env_t, 4);
                    p->env_rem = p->env_n;
                    break;
                }
                case 0xE1: pc++; break;          // a callback (psSetCallback): none installed in play
                case 0xEC: pc += 1 + 4; break;   // user data: no user functions but the SRT hook's
                case 0xE2: p->kind |= K_TEXEDGE; break;
                case 0xE3: p->pal = *pc++; break;
                case 0xE4:
                case 0xE5: {
                    u32 bit = cls == 0xE4 ? K_FLIP_S : K_FLIP_T;
                    switch (*pc++ & 3) {
                    case 0: p->kind &= ~bit; break;
                    case 1: p->kind |= bit; break;
                    case 2: p->kind ^= bit; break;
                    case 3:
                        if (rnd(s) < 0.5F) p->kind &= ~bit;
                        else p->kind |= bit;
                        break;
                    }
                    break;
                }
                case 0xE6: p->kind |= K_DIRVEC; break;
                case 0xE7: p->kind &= ~(u32)K_DIRVEC; break;
                case 0xE8: {
                    f32 t = rdf(&pc);
                    if (t < 0.0F) p->kind &= ~(u32)K_TRAIL;
                    else p->kind |= K_TRAIL, p->trail = t;
                    break;
                }
                case 0xEA:
                case 0xEB: {   // material / ambient grey and alpha over a count (lighting: not drawn)
                    bool mat = cls == 0xEA;
                    u16 *n = mat ? &p->mat_n : &p->amb_n, *rem = mat ? &p->mat_rem : &p->amb_rem;
                    u8 *rgb = mat ? &p->mat_rgb : &p->amb_rgb, *a = mat ? &p->mat_a : &p->amb_a;
                    u8 *rgbt = mat ? &p->mat_rgb_t : &p->amb_rgb_t, *at = mat ? &p->mat_a_t : &p->amb_a_t;
                    if (*n) {
                        *rgb = lerp8(*rgbt, *rgb, *rem, *n);
                        *a = lerp8(*at, *a, *rem, *n);
                    }
                    *n = rdcount(&pc);
                    u32 flags = *pc++;
                    *rgbt = *rgb;
                    if (flags & 1) *rgbt = *pc++;
                    if (flags & 8) *at = *pc++;
                    if (!*n) {
                        *rgb = *rgbt;
                        *rem = 0;
                    } else {
                        *rem = *n;
                    }
                    break;
                }
                case 0xED: {
                    f32 base_v = rdf(&pc), range = rdf(&pc);
                    u32 timing = *pc++;
                    if (timing) base_v += range * (f32)(s32)((f32)(timing + 1) * rnd(s)) / (f32)timing;
                    else base_v += range * rnd(s);
                    p->rot_t += base_v;
                    p->rot += base_v;
                    break;
                }
                case 0xFA:
                    p->loop = *pc++;
                    p->looppc = (u16)(pc - base);
                    break;
                case 0xFB:
                    if (--p->loop) pc = base + p->looppc;
                    break;
                case 0xFC: p->mark = (u16)(pc - base); break;
                case 0xFD: pc = base + p->mark; break;
                case 0xFE:
                case 0xFF:
                    p->life = 1;
                    goto exit_loop;
                default: break;
                }
            }
            if (operand) break;
        }
    exit_loop:
        p = &s->p[pi];
        p->pc = (u16)(pc - base);
        p->wait = operand;
    }
    // life
    if (--p->life == 0) {
        u16 nx = p->next;
        unlink_ptcl(s, pi, prev);
        free_ptcl(s, pi);
        if (next_out) *next_out = nx;
        return;
    }
    // physics
    if (p->kind & K_TORNADO) {
        const MptGen *g = p->gen != MPT_NONE ? &s->g[p->gen] : NULL;
        if (g) {
            f32 sa = sinf(p->grav), sb = sinf(p->fric), ca = cosf(p->grav), cb = cosf(p->fric);
            p->vel.z += g->aux[0];
            f32 r = fabsf(g->radius) + p->vel.z * tanf(fabsf(g->angle));
            r *= p->vel.y;
            p->vel.x += g->grav;
            f32 d = r * cosf(p->vel.x), e = r * sinf(p->vel.x), vz = p->vel.z;
            p->pos.x = g->pos.x + (d * cb + vz * sb);
            p->pos.y = g->pos.y + (cb * (vz * sa) + (sb * (-d * sa) + e * ca));
            p->pos.z = g->pos.z + (cb * (vz * ca) + (sb * (-d * ca) - e * sa));
        }
    } else {
        if (p->kind & K_GRAV) p->vel.y -= p->grav;
        if (p->kind & K_FRIC) p->vel.x *= p->fric, p->vel.y *= p->fric, p->vel.z *= p->fric;
        p->pos.x += p->vel.x;
        p->pos.y += p->vel.y;
        p->pos.z += p->vel.z;
    }
    if (p->kind & K_JOBJ) {
        u32 k = (p->kind >> 12) & 7;
        s->slot[k] = p->pos;
        s->slot_set[k] = 1;
    }
    if (p->fade < 1.0F) {   // a cancelled effect's particle fading out (ours, not the game's)
        p->fade -= 0.25F;
        if (p->fade <= 0.0F) {
            u16 nx = p->next;
            unlink_ptcl(s, pi, prev);
            free_ptcl(s, pi);
            if (next_out) *next_out = nx;
            return;
        }
    }
    if (next_out) *next_out = p->next;
}

// --- generators (generator.c) -----------------------------------------------------------------------

// hsd_8039F05C
MptGen *mpt_gen_new(MptSystem *s, u32 link, u32 bank, u32 id)
{
    if (bank >= MPT_BANKS || link >= MPT_LINKS) return NULL;
    const u8 *cl = cmdlist(s, bank, id);
    if (!cl) return NULL;
    if (s->gfree == MPT_NONE) {
        s->dropped_gen++;
        return NULL;
    }
    u16 gi = s->gfree;
    MptGen *g = &s->g[gi];
    s->gfree = g->next;
    memset(g, 0, sizeof *g);
    g->alive = 1;
    s->ngen++;
    // new generators go at the list's head (hsd_8039D9C8 inserts behind the walk's cursor; outside a
    // walk that is the head's successor: close enough, the order only matters for draw order)
    g->next = s->ghead;
    s->ghead = gi;
    g->idnum = idnum_next(s);
    g->srt = MPT_NONE;
    const MptBank *b = &s->bank[bank];
    g->type = cl_type(cl);
    g->bank = (u8)bank;
    g->link = (u8)link;
    g->kind = cl_kind(cl);
    g->texgroup = (u8)cl_tex(cl);
    g->life = cl_life(cl);
    g->genlife = cl_genlife(cl);
    g->vel = (Vec3){ cl_f(cl, 0x14), cl_f(cl, 0x18), cl_f(cl, 0x1C) };
    g->grav = cl_f(cl, 0xC);
    g->fric = cl_f(cl, 0x10);
    g->size = cl_f(cl, 0x2C);
    g->cmd = (u32)(cl - b->bytes) + 0x3C;
    g->radius = cl_f(cl, 0x20);
    g->angle = cl_f(cl, 0x24);
    g->random = cl_f(cl, 0x28);
    if (g->kind & 0x100) g->count = g->random < 0.0F ? (1.0F + g->random > 1.1920929e-7F ? 1.0F : 0.0F) : 0.9999999F;
    else g->count = g->random < 0.0F ? 0.0F : rnd(s);
    if (g->texgroup < b->ntg && b->tg[g->texgroup].palflag) g->kind |= K_COMTLUT;
    f32 p1 = cl_f(cl, 0x30), p2 = cl_f(cl, 0x34), p3 = cl_f(cl, 0x38);
    switch (g->type & 0xF) {
    case 0:
    case 3:
    case 4:
        g->aux[0] = (p1 == 0.0F && p2 == 0.0F) ? 0.0F : p1;
        g->aux[1] = (p1 == 0.0F && p2 == 0.0F) ? 6.2831855F : p2;
        break;
    case 1:
        g->aux[0] = p1, g->aux[1] = p2, g->aux[2] = p3;
        break;
    case 6:
    case 7:
        g->aux[0] = (p1 == 0.0F && p2 == 0.0F) ? 0.0F : p1;
        g->aux[1] = (p1 == 0.0F && p2 == 0.0F) ? 6.2831855F : p2;
        g->aux[2] = p3;
        break;
    case 5:
        // rect: x y z extents, then the 3x3 axes (xx xy xz yx yy yz zx zy zz), then flags
        g->aux[0] = g->aux[3] = p1;
        g->aux[1] = g->aux[7] = p2;
        g->aux[2] = g->aux[11] = p3;
        g->auxflag = (u16)((p1 < 0.0F ? 1 : 0) | (p2 < 0.0F ? 2 : 0) | (p3 < 0.0F ? 4 : 0));
        break;
    case 8: {
        // sphere: speed, latMid, latRange, lonMid, lonRange
        g->aux[0] = sqrtf(g->vel.z * g->vel.z + (g->vel.x * g->vel.x + g->vel.y * g->vel.y));
        f32 m = sqrtf(g->vel.x * g->vel.x + g->vel.z * g->vel.z);
        g->aux[1] = m < 1.1754944e-38F ? (g->vel.y >= 0.0F ? 1.5707964F : -1.5707964F) : atan2f(g->vel.y, m);
        g->aux[3] = fabsf(g->vel.x) < 1.1754944e-38F ? (g->vel.z >= 0.0F ? 1.5707964F : -1.5707964F)
                                                      : atan2f(g->vel.z, g->vel.x);
        g->aux[2] = p1;
        if (g->aux[2] < 0.0F) g->aux[2] = -g->aux[2], g->aux[0] = -g->aux[0];
        g->aux[4] = p2;
        break;
    }
    default: break;
    }
    if (g->kind & 0x20000) {
        // a screen-space system: its own SRT, the generator's (psAddGeneratorAppSRT_begin, xA2)
        g->type |= T_SRT_POS;
        g->srt = srt_new(s, 0, g->idnum);
        if (g->srt != MPT_NONE) s->srt[g->srt].screen = 1, s->srt[g->srt].gen = gi;
    }
    // hsd_804D7900 = efLib_Cb_PtclAppSRTHook: these command lists give each particle its SRT's copy
    for (u32 k = 0; k < 4; k++)
        if (s->srt_hook_cmd[k] && g->cmd == s->srt_hook_cmd[k]) g->srt_per_particle = 1;
    return g;
}

MptGen *mpt_gen_attach(MptSystem *s, u32 link, u32 bank, u32 id, MptAnchor a)
{
    MptGen *g = mpt_gen_new(s, link, bank, id);
    if (!g) return NULL;
    g->anchor = a;
    g->type |= (g->kind & 0x20000) ? (T_ATTACH | T_TURN) : (T_ATTACH | T_TURN | T_FOLLOW);
    return g;
}

MptGen *mpt_gen_attach_once(MptSystem *s, u32 link, u32 bank, u32 id, MptAnchor a)
{
    MptGen *g = mpt_gen_attach(s, link, bank, id, a);
    if (g) g->dynamic = 1;
    return g;
}

MptSrt *mpt_gen_add_srt(MptSystem *s, MptGen *g, u8 status)
{
    if (g->srt == MPT_NONE) g->srt = srt_new(s, status, g->idnum);
    return mpt_srt(s, g->srt);
}

static u16 gen_index(const MptSystem *s, const MptGen *g) { return (u16)(g - s->g); }

// The family of a generator dies with it (hsd_8039D0A0).
static void kill_family_of_gen(MptSystem *s, u16 gi)
{
    u16 idnum = s->g[gi].idnum;
    for (u32 l = 0; l < MPT_LINKS; l++) {
        u16 prev = MPT_NONE, i = s->head[l];
        while (i != MPT_NONE) {
            u16 nx = s->p[i].next;
            if (s->p[i].idnum == idnum && s->p[i].gen == gi) {
                unlink_ptcl(s, i, prev);
                free_ptcl(s, i);
            } else {
                prev = i;
            }
            i = nx;
        }
    }
}

static void gen_unlink_free(MptSystem *s, u16 gi)
{
    u16 prev = MPT_NONE;
    for (u16 i = s->ghead; i != MPT_NONE; prev = i, i = s->g[i].next) {
        if (i != gi) continue;
        if (prev == MPT_NONE) s->ghead = s->g[i].next;
        else s->g[prev].next = s->g[i].next;
        break;
    }
    MptGen *g = &s->g[gi];
    if (g->srt != MPT_NONE) {
        if (s->srt[g->srt].gen == gi) s->srt[g->srt].gen = MPT_NONE;
        srt_release(s, g->srt);
    }
    // particles that still name it lose it (the game keeps a generator until its children go; the
    // pool's reuse would otherwise hand them a stranger)
    for (u32 l = 0; l < MPT_LINKS; l++)
        for (u16 i = s->head[l]; i != MPT_NONE; i = s->p[i].next)
            if (s->p[i].gen == gi) s->p[i].gen = MPT_NONE, s->p[i].kind &= ~(u32)K_TORNADO;
    g->alive = 0;
    g->next = s->gfree;
    s->gfree = gi;
    s->ngen--;
}

// hsd_8039D3AC: remove, unless it still has particles (then it stops emitting and waits for them).
static bool gen_remove(MptSystem *s, u16 gi)
{
    MptGen *g = &s->g[gi];
    if (g->type & T_KILLFAM) kill_family_of_gen(s, gi);
    if (g->nchild) {
        g->random = 0.0F;
        g->genlife = 1;
        return false;
    }
    // generator.c:hsd_8039D3AC: an attached generator whose SRT others still use stays (stopped) to keep it following its joint
    if ((g->type & T_ATTACH) && g->anchor.kind && (g->type & (T_SRT_POS | T_SRT_SCALE)) && g->srt != MPT_NONE) {
        const MptSrt *t = &s->srt[g->srt];
        if (t->gen == gi && t->used != 1) {
            g->random = 0.0F;
            g->genlife = 1;
            return false;
        }
    }
    gen_unlink_free(s, gi);
    return true;
}

void mpt_gen_kill(MptSystem *s, MptGen *g)
{
    if (!g || !g->alive) return;
    gen_unlink_free(s, gen_index(s, g));
}

void mpt_owner_fade(MptSystem *s, u32 owner, u32 frames)
{
    if (!owner) return;
    for (u16 i = s->ghead; i != MPT_NONE;) {
        u16 nx = s->g[i].next;
        if (s->g[i].owner == owner) gen_unlink_free(s, i);
        i = nx;
    }
    for (u32 l = 0; l < MPT_LINKS; l++) {
        u16 prev = MPT_NONE, i = s->head[l];
        while (i != MPT_NONE) {
            u16 nx = s->p[i].next;
            if (s->p[i].owner == owner) {
                if (!frames) {
                    unlink_ptcl(s, i, prev);
                    free_ptcl(s, i);
                    i = nx;
                    continue;
                }
                if (s->p[i].fade >= 1.0F) s->p[i].fade = 0.999F;
            }
            prev = i;
            i = nx;
        }
    }
}

void mpt_owner_stop(MptSystem *s, u32 owner)
{
    if (!owner) return;
    for (u16 i = s->ghead; i != MPT_NONE; i = s->g[i].next)
        if (s->g[i].owner == owner) s->g[i].genlife = 1, s->g[i].random = 0.0F;
}

void mpt_ent_destroy(MptSystem *s, s32 ent, bool only_on_change)
{
    for (u16 i = s->ghead; i != MPT_NONE;) {
        u16 nx = s->g[i].next;
        MptGen *g = &s->g[i];
        if (g->ent1 == ent + 1 && (!only_on_change || g->on_change)) {
            if (g->srt != MPT_NONE && (g->type & T_ATTACH)) g->type |= T_KILLFAM;   // hsd_8039D688: an SRT generator takes its family along
            gen_remove(s, i);
        }
        i = nx;
    }
}

// A particle's generator spawn (commands A5, EF, F0).
static MptGen *gen_from_ptcl(MptSystem *s, u16 pi, u32 id, bool setkind, u8 flags)
{
    MptPtcl *pp = &s->p[pi];
    MptGen *gc = mpt_gen_new(s, pp->link, pp->bank, id);
    if (!gc) return NULL;
    pp = &s->p[pi];
    gc->idnum = pp->idnum;
    gc->owner = pp->owner;
    if (pp->gen != MPT_NONE && s->g[pp->gen].alive) {
        gc->anchor = s->g[pp->gen].anchor;
        gc->ent1 = s->g[pp->gen].ent1;   // the child shares the parent's jobj (particle.c: gchild->jobj = gen->jobj)
        gc->on_change = s->g[pp->gen].on_change;
    }
    gc->type |= T_ATTACH;
    if (pp->gen != MPT_NONE && s->g[pp->gen].alive) {
        gc->type |= s->g[pp->gen].type & 0x1E00;
        if (gc->kind & (1 << 17)) gc->type &= ~(u16)T_FOLLOW;
    }
    if (pp->srt != MPT_NONE) srt_attach(s, &gc->srt, pp->srt);
    if (setkind) gc->kind = (gc->kind & 0xF1FFFFFFu) | ((u32)(flags & 7) << 25);
    child_gen_place(s, pp, gc);
    return gc;
}

// The joint's frame for an attached generator (hsd_8039D214), and the one-shot dynamic take
// (hsd_8039D71C: the velocity and a line's end turned into the joint's axes too).
static void gen_follow(MptSystem *s, MptGen *g, bool dynamic_now)
{
    if (!(g->type & T_ATTACH) || !g->anchor.kind || !s->resolve) return;
    f32 m[3][4];
    if (!s->resolve(s->resolve_user, &g->anchor, m)) {
        g->anchor.kind = 0;   // the joint is gone: the generator stays where it was
        return;
    }
    u16 gi = gen_index(s, g);
    MptSrt *t = mpt_srt(s, g->srt);
    if (g->type & T_FOLLOW) g->pos = (Vec3){ m[0][3], m[1][3], m[2][3] };
    if ((g->type & T_SRT_POS) && t && t->gen == gi) t->translate = (Vec3){ m[0][3] + g->srt_off.x, m[1][3] + g->srt_off.y, m[2][3] + g->srt_off.z };
    if ((g->type & T_SRT_SCALE) && t && t->gen == gi)
        for (int c = 0; c < 3; c++) {
            f32 v = sqrtf(m[0][c] * m[0][c] + m[1][c] * m[1][c] + m[2][c] * m[2][c]);
            if (c == 0) t->scale.x = v;
            else if (c == 1) t->scale.y = v;
            else t->scale.z = v;
        }
    if (!dynamic_now) return;
    Vec3 col[3];
    for (int c = 0; c < 3; c++) {
        Vec3 v = { m[0][c], m[1][c], m[2][c] };
        f32 l = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
        if (l > 0.0F) v.x /= l, v.y /= l, v.z /= l;
        col[c] = v;
    }
    Vec3 v = g->vel;
    g->vel.x = col[0].x * v.x + col[1].x * v.y + col[2].x * v.z;
    g->vel.y = col[0].y * v.x + col[1].y * v.y + col[2].y * v.z;
    g->vel.z = col[0].z * v.x + col[1].z * v.y + col[2].z * v.z;
    if ((g->type & 0xF) == 1) {
        Vec3 a = { g->aux[0], g->aux[1], g->aux[2] };
        g->aux[0] = m[0][0] * a.x + m[0][1] * a.y + m[0][2] * a.z;
        g->aux[1] = m[1][0] * a.x + m[1][1] * a.y + m[1][2] * a.z;
        g->aux[2] = m[2][0] * a.x + m[2][1] * a.y + m[2][2] * a.z;
    }
}

static void mul33(f32 out[3][4], const f32 a[3][4], const f32 b[3][4])
{
    f32 r[3][4];
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) r[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j];
        r[i][3] = 0.0F;
    }
    memcpy(out, r, sizeof r);
}

static Vec3 mulv(const f32 m[3][4], Vec3 v)
{
    return (Vec3){ m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z, m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z,
                   m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z };
}

static Vec3 norm3(Vec3 v)
{
    f32 l = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    return l > 0.0F ? (Vec3){ v.x / l, v.y / l, v.z / l } : v;
}

static void emit(MptSystem *s, u16 gi, Vec3 pos, Vec3 vel, u32 kind_or, f32 grav, f32 fric)
{
    MptGen *g = &s->g[gi];
    ptcl_new(s, MPT_NONE, g->link, g->bank, g->kind | kind_or, g->texgroup, g->cmd, g->life, false, pos, vel, g->size, grav,
             fric, gi, true);
}

// hsd_8039DAD4: emit whole particles while count >= 1.
static f32 gen_emit(MptSystem *s, u16 gi)
{
    MptGen *g = &s->g[gi];
    if (g->count < 1.0F) return g->count;
    Vec3 vc = g->vel;
    f32 speed = sqrtf(vc.z * vc.z + (vc.x * vc.x + vc.y * vc.y));
    f32 rot[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };
    if ((g->type & T_ATTACH) && g->anchor.kind && (g->type & T_TURN) && !(g->kind & 0x30000) && s->resolve) {
        f32 m[3][4];
        if (s->resolve(s->resolve_user, &g->anchor, m))
            for (int c = 0; c < 3; c++) {
                Vec3 v = norm3((Vec3){ m[0][c], m[1][c], m[2][c] });
                rot[0][c] = v.x, rot[1][c] = v.y, rot[2][c] = v.z;
            }
    }
    if ((g->kind & 0x10000) && s->cam.set) {   // face the camera
        Vec3 look = norm3((Vec3){ s->cam.eye.x - g->pos.x, s->cam.eye.y - g->pos.y, s->cam.eye.z - g->pos.z });
        Vec3 up = norm3(s->cam.up);
        Vec3 c1 = { up.y * look.z - up.z * look.y, up.z * look.x - up.x * look.z, up.x * look.y - up.y * look.x };
        up = (Vec3){ look.y * c1.z - look.z * c1.y, look.z * c1.x - look.x * c1.z, look.x * c1.y - look.y * c1.x };
        rot[0][0] = c1.x, rot[1][0] = c1.y, rot[2][0] = c1.z;
        rot[0][1] = up.x, rot[1][1] = up.y, rot[2][1] = up.z;
        rot[0][2] = look.x, rot[1][2] = look.y, rot[2][2] = look.z;
    }
    u32 shape = g->type & 0xF;
    if (shape != 1 && speed > 1.1920929e-7F) {   // the emission axis turned onto the velocity
        Vec3 vn = norm3(g->vel);
        f32 az = fabsf(vn.z) < 1.1754944e-38F ? (vn.y >= 0.0F ? 1.5707964F : -1.5707964F) : atan2f(vn.y, vn.z);
        f32 sa = sinf(az), ca = cosf(az);
        f32 pz = vn.y * sa + vn.z * ca;
        f32 el = fabsf(pz) < 1.1754944e-38F ? (vn.x >= 0.0F ? 1.5707964F : -1.5707964F) : atan2f(vn.x, pz);
        f32 se = sinf(el), ce = cosf(el);
        f32 t[3][4] = { { ce, 0.0F, se, 0.0F }, { -sa * se, ca, sa * ce, 0.0F }, { -ca * se, -sa, ca * ce, 0.0F } };
        mul33(rot, rot, t);
    }
    f32 a1 = 0.0F, a3 = 0.0F;
    if (shape == 2) {   // the tornado's frame as angles
        a1 = fabsf(rot[2][2]) < 1.1754944e-38F ? (rot[1][2] >= 0.0F ? 1.5707964F : -1.5707964F) : atan2f(rot[1][2], rot[2][2]);
        f32 comb = rot[2][2] * cosf(a1) + rot[1][2] * sinf(a1);
        a3 = fabsf(comb) < 1.1754944e-38F ? (rot[0][2] >= 0.0F ? 1.5707964F : -1.5707964F) : atan2f(rot[0][2], comb);
    }
    f32 step = 0.0F, cur = 0.0F;
    if (g->angle < 0.0F) {   // evenly spaced round the shape
        switch (shape) {
        case 0:
        case 3:
        case 4:
        case 6:
        case 7: {
            f32 r = rnd(s);
            step = (g->aux[1] - g->aux[0]) / (f32)(s32)g->count;
            cur = step * r + g->aux[0];
            break;
        }
        default:
            cur = kPi * rnd(s) * 2.0F;
            step = 2.0F * kPi / (f32)(s32)g->count;
            break;
        }
    }
    while (g->count >= 1.0F) {
        Vec3 pos, vel;
        switch (shape) {
        case 0:
        case 3:
        case 4:
        case 6:
        case 7: {
            f32 rad, dist;
            if (g->radius < 0.0F) {
                dist = -g->radius;
                rad = 1.0F;
            } else {
                rad = rnd(s);
                if (shape == 3 || shape == 4) rad = sqrtf(rad);
                dist = rad * g->radius;
            }
            f32 cone;
            if (shape == 6) {
                if (g->angle < 0.0F) {
                    cur += step;
                    cone = fabsf(dist) < 1.1754944e-38F ? (g->aux[2] >= 0.0F ? -g->angle : kPi - g->angle)
                                                        : (kPi / 2.0F - atan2f(g->aux[2], dist) - g->angle);
                } else {
                    cur = g->aux[0];
                    cur = (g->aux[1] - cur) * rnd(s) + cur;
                    cone = fabsf(dist) < 1.1754944e-38F ? (g->aux[2] >= 0.0F ? g->angle : kPi + g->angle)
                                                        : (g->angle + (kPi / 2.0F - atan2f(g->aux[2], dist)));
                }
            } else if (shape == 7) {
                if (g->angle < 0.0F) {
                    cone = kPi / 2.0F - g->angle;
                    cur += step;
                } else {
                    cur = g->aux[0];
                    cur = (g->aux[1] - cur) * rnd(s) + cur;
                    cone = kPi / 2.0F + g->angle;
                }
            } else {
                if (g->angle < 0.0F) {
                    cur += step;
                    cone = rad * -g->angle;
                } else {
                    cur = g->aux[0];
                    f32 r = rnd(s);
                    cone = rad * g->angle;
                    cur = (g->aux[1] - cur) * r + cur;
                }
            }
            pos.x = dist * cosf(cur);
            pos.y = dist * sinf(cur);
            if (shape == 6 || shape == 7) {
                pos.z = rnd(s);
                if (shape == 6) pos.x *= 1.0F - pos.z, pos.y *= 1.0F - pos.z;
                pos.z *= g->aux[2];
            } else {
                pos.z = 0.0F;
            }
            f32 sc = speed * sinf(cone);
            vel = (Vec3){ sc * cosf(cur), sc * sinf(cur), speed * cosf(cone) };
            if (shape == 3) vel.x *= rad, vel.y *= rad, vel.z *= rad;
            pos = mulv(rot, pos);
            pos.x += g->pos.x, pos.y += g->pos.y, pos.z += g->pos.z;
            vel = mulv(rot, vel);
            emit(s, gi, pos, vel, 0, g->grav, g->fric);
            break;
        }
        case 1: {   // a line
            f32 r = rnd(s);
            pos = mulv(rot, (Vec3){ r * g->aux[0], r * g->aux[1], r * g->aux[2] });
            pos.x += g->pos.x, pos.y += g->pos.y, pos.z += g->pos.z;
            vel = mulv(rot, vc);
            emit(s, gi, pos, vel, 0, g->grav, g->fric);
            break;
        }
        case 2: {   // a tornado: the particle keeps (angle, radius factor, height) in its velocity
            f32 rr = g->radius < 0.0F ? 1.0F : rnd(s);
            if (g->angle < 0.0F) cur += step;
            else cur = 2.0F * kPi * rnd(s);
            g->aux[0] = speed;
            emit(s, gi, (Vec3){ 0, 0, 0 }, (Vec3){ cur, rr, 0.0F }, K_TORNADO, a1, a3);
            break;
        }
        case 5: {   // a box
            Vec3 e = { rnd(s), rnd(s), rnd(s) };
            f32 x = g->aux[0], y = g->aux[1], z = g->aux[2];
            switch (g->auxflag) {
            case 1: e.x = e.x > 0.5F ? 1.0F : 0.0F; break;
            case 2: e.y = e.y > 0.5F ? 1.0F : 0.0F; break;
            case 3:
                if (rnd(s) > x / (x + y)) e.y = e.y > 0.5F ? 1.0F : 0.0F;
                else e.x = e.x > 0.5F ? 1.0F : 0.0F;
                break;
            case 4: e.z = e.z > 0.5F ? 1.0F : 0.0F; break;
            case 5:
                if (rnd(s) > x / (x + z)) e.z = e.z > 0.5F ? 1.0F : 0.0F;
                else e.x = e.x > 0.5F ? 1.0F : 0.0F;
                break;
            case 6:
                if (rnd(s) > y / (y + z)) e.z = e.z > 0.5F ? 1.0F : 0.0F;
                else e.y = e.y > 0.5F ? 1.0F : 0.0F;
                break;
            case 7: {
                f32 r = rnd(s), r0 = 1.0F / (x * (y + z) + y * z);
                if (r < r0 * (x * y)) e.z = e.z > 0.5F ? 1.0F : 0.0F;
                else if (r > 1.0F - r0 * (x * z)) e.y = e.y > 0.5F ? 1.0F : 0.0F;
                else e.x = e.x > 0.5F ? 1.0F : 0.0F;
                break;
            }
            default: break;
            }
            e.x -= 0.5F, e.y -= 0.5F, e.z -= 0.5F;
            // axes: xx=aux[3] xy=aux[4] xz=aux[5] yx=aux[6] yy=aux[7] yz=aux[8] zx=aux[9] zy=aux[10] zz=aux[11]
            Vec3 t = { g->aux[3] * e.x + g->aux[6] * e.y + g->aux[9] * e.z, g->aux[4] * e.x + g->aux[7] * e.y + g->aux[10] * e.z,
                       g->aux[5] * e.x + g->aux[8] * e.y + g->aux[11] * e.z };
            pos = mulv(rot, t);
            pos.x += g->pos.x, pos.y += g->pos.y, pos.z += g->pos.z;
            f32 m = sqrtf(g->aux[9] * g->aux[9] + g->aux[10] * g->aux[10] + g->aux[11] * g->aux[11]);
            f32 k = m > 0.0F ? speed / m : 0.0F;
            vel = mulv(rot, (Vec3){ g->aux[9] * k, g->aux[10] * k, g->aux[11] * k });
            emit(s, gi, pos, vel, 0, g->grav, g->fric);
            break;
        }
        case 8: {   // a sphere (the union's fields: speed aux[0], latRange aux[2])
            f32 lat;
            if (g->aux[2] == 0.0F || fabsf(g->aux[2] - kPi) < 0.001F) {
                lat = kPi / 2.0F * sqrtf(rnd(s));
                if (rnd(s) < 0.5F) lat = kPi - lat;
            } else {
                lat = g->aux[2] * sqrtf(rnd(s));
            }
            f32 lon = 2.0F * kPi * rnd(s);
            f32 dist = g->radius < 0.0F ? -g->radius : g->radius * sqrtf(rnd(s));
            Vec3 d = mulv(rot, (Vec3){ sinf(lat) * cosf(lon), sinf(lat) * sinf(lon), cosf(lat) });
            vel = (Vec3){ d.x * g->aux[0], d.y * g->aux[0], d.z * g->aux[0] };
            if (g->radius >= 0.0F && g->aux[0] < 0.0F) {
                f32 k = dist / g->radius;
                vel.x *= k, vel.y *= k, vel.z *= k;
            }
            pos = (Vec3){ dist * d.x + g->pos.x, dist * d.y + g->pos.y, dist * d.z + g->pos.z };
            emit(s, gi, pos, vel, 0, g->grav, g->fric);
            break;
        }
        default: break;   // user shapes (hsd_804D78E8): none installed
        }
        g = &s->g[gi];
        g->count -= 1.0F;
    }
    return g->count;
}

// hsd_8039EE24
static void gens_step(MptSystem *s)
{
    for (u16 gi = s->ghead; gi != MPT_NONE;) {
        MptGen *g = &s->g[gi];
        u16 nx = g->next;
        if (g->kind & 0x800) {
            gi = nx;
            continue;
        }
        gen_follow(s, g, g->dynamic == 1);
        if (g->dynamic == 1) g->dynamic = 2, g->anchor.kind = 0;   // taken once, then free
        if (g->random < 0.0F) g->count -= g->random;
        else g->count += g->random * rnd(s);
        if (g->count >= 1.0F) g->count = gen_emit(s, gi);
        g = &s->g[gi];
        nx = g->next;
        if (g->genlife && --g->genlife == 0) gen_remove(s, gi);
        gi = nx;
    }
}

// hsd_8039CEAC's walk: each particle's update returns the one after it, which is its first child when
// it spawned any (children run a second time in their first frame, as in the game).
static void ptcls_step_filtered(MptSystem *s, u32 owner, bool only_owner)
{
    for (u32 l = 0; l < MPT_LINKS; l++) {
        u16 prev = MPT_NONE, i = s->head[l];
        while (i != MPT_NONE) {
            if (only_owner && s->p[i].owner != owner) {
                prev = i;
                i = s->p[i].next;
                continue;
            }
            u16 nx;
            ptcl_interpret(s, i, prev, &nx);
            if (s->p[i].alive) prev = i;
            i = nx;
        }
    }
}

void mpt_step(MptSystem *s)
{
    ptcls_step_filtered(s, 0, false);
    gens_step(s);
}

void mpt_step_owner(MptSystem *s, u32 owner)
{
    if (!owner) return;
    ptcls_step_filtered(s, owner, true);
    for (u16 gi = s->ghead; gi != MPT_NONE;) {
        MptGen *g = &s->g[gi];
        u16 nx = g->next;
        if (g->owner == owner && !(g->kind & 0x800)) {
            gen_follow(s, g, g->dynamic == 1);
            if (g->dynamic == 1) g->dynamic = 2, g->anchor.kind = 0;
            if (g->random < 0.0F) g->count -= g->random;
            else g->count += g->random * rnd(s);
            if (g->count >= 1.0F) g->count = gen_emit(s, gi);
            g = &s->g[gi];
            nx = g->next;
            if (g->genlife && --g->genlife == 0) gen_remove(s, gi);
        }
        gi = nx;
    }
}

void mpt_set_camera(MptSystem *s, const VfxView *v)
{
    memcpy(s->cam.view, v->view, sizeof s->cam.view);
    memcpy(s->cam.inv_view, v->inv_view, sizeof s->cam.inv_view);
    memcpy(s->cam.proj, v->proj, sizeof s->cam.proj);
    s->cam.eye = v->eye;
    s->cam.up = (Vec3){ v->inv_view[0][1], v->inv_view[1][1], v->inv_view[2][1] };
    s->cam.set = true;
}

// --- display (psdisp.c) -----------------------------------------------------------------------------

// The texture coordinates of the billboard's four corners by the flip bits (HSD_PSDisp_8040C340).
static const u8 kTexc[16][2] = {
    { 0, 1 }, { 0, 0 }, { 1, 0 }, { 1, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 }, { 0, 1 },
    { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 }, { 0, 0 },
};

static void prim_env(const MptPtcl *p, u8 prim[4], u8 env[4])
{
    // getColorPrimEnv: the interpolation in progress
    if (p->prim_n)
        for (int k = 0; k < 4; k++) prim[k] = lerp8(p->prim_t[k], p->prim[k], p->prim_rem, p->prim_n);
    else
        memcpy(prim, p->prim, 4);
    if (p->env_n)
        for (int k = 0; k < 4; k++) env[k] = lerp8(p->env_t[k], p->env[k], p->env_rem, p->env_n);
    else
        memcpy(env, p->env, 4);
}

static Vec3 xf(const f32 m[3][4], Vec3 v)
{
    return (Vec3){ m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z + m[0][3], m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z + m[1][3],
                   m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z + m[2][3] };
}

// calcTornadoLastPos
static Vec3 tornado_last(const MptSystem *s, const MptPtcl *p)
{
    if (p->gen == MPT_NONE) return p->pos;
    const MptGen *g = &s->g[p->gen];
    f32 sa = sinf(p->grav), sb = sinf(p->fric), ca = cosf(p->grav), cb = cosf(p->fric);
    f32 vz0 = p->vel.z - g->aux[0], vx0 = p->vel.x - g->grav;
    f32 r = (fabsf(g->radius) + vz0 * tanf(fabsf(g->angle))) * p->vel.y;
    f32 px = r * cosf(vx0), py = r * sinf(vx0), pz = vz0;
    return (Vec3){ px * cb + pz * sb + g->pos.x, -px * sa * sb + py * ca + pz * sa * cb + g->pos.y,
                   -px * ca * sb - py * sa + pz * ca * cb + g->pos.z };
}

static Vec3 prev_pos(const MptSystem *s, const MptPtcl *p)
{
    if (p->kind & K_TORNADO) return tornado_last(s, p);
    return (Vec3){ p->pos.x - p->vel.x, p->pos.y - p->vel.y, p->pos.z - p->vel.z };
}

static u32 texture_for(MptSystem *s, const VfxGpu *gpu, const MptPtcl *p)
{
    if (!(p->kind & K_TEXTURE) || !gpu || !gpu->tex_create) return 0;
    MptBank *b = &s->bank[p->bank];
    if (p->texgroup >= b->ntg) return 0;
    MptTexGroup *t = &b->tg[p->texgroup];
    if (p->pose >= t->num || !t->tex[p->pose]) return 0;
    s32 pal = -1;
    if (gxtex_indexed(t->fmt)) {
        pal = p->pal != 0xFF ? p->pal : !(p->kind & K_COMTLUT) ? p->pose : 0;
        if ((u32)pal >= t->npal || !t->pal[pal]) pal = 0;
    }
    // one GPU texture per pose for its usual palette; another palette re-decodes into the slot
    if (t->gpu[p->pose] && t->rgba_pal[p->pose] == (s16)pal) return t->gpu[p->pose];
    if (t->gpu[p->pose] && gpu->tex_destroy) gpu->tex_destroy(gpu->user, t->gpu[p->pose]);
    t->gpu[p->pose] = 0;
    size_t need = gxtex_size(t->fmt, t->w, t->h);
    u8 *rgba = gxtex_decode(t->tex[p->pose], need, t->fmt, t->w, t->h, pal >= 0 ? t->pal[pal] : NULL, t->tlutfmt & 0xFF,   // psdisp.c: (u8)tex_group->tlutfmt
                            
                            pal >= 0 ? (t->fmt == 8 ? 16 : 256) : 0);
    if (!rgba) return 0;
    t->gpu[p->pose] = gpu->tex_create(gpu->user, rgba, (u16)t->w, (u16)t->h, false);
    t->rgba_pal[p->pose] = (s16)pal;
    free(rgba);
    return t->gpu[p->pose];
}

static VfxState state_for(MptSystem *s, const VfxGpu *gpu, const MptPtcl *p)
{
    VfxState st = vfx_state_default();
    st.blend = ((p->kind >> 22) & 3) == 1 ? VFX_BLEND_ADD : VFX_BLEND_ALPHA;
    st.flags = VFX_ZTEST | ((p->kind & K_TEXEDGE) ? VFX_ZWRITE : 0) | ((p->kind & K_TEXNEAR) ? VFX_NEAREST : 0) |
               ((p->kind & K_MIRROR_S) ? VFX_MIRROR_S : 0) | ((p->kind & K_MIRROR_T) ? VFX_MIRROR_T : 0);
    st.tex = texture_for(s, gpu, p);
    u8 a0 = p->acmp1, a1 = p->acmp2;
    if (p->acmp_n) a0 = lerp8(p->acmp1_t, p->acmp1, p->acmp_rem, p->acmp_n), a1 = lerp8(p->acmp2_t, p->acmp2, p->acmp_rem, p->acmp_n);
    st.cmp0 = (p->acmp_mode >> 3) & 7;
    st.ref0 = a0;
    st.op = (p->acmp_mode >> 6) & 3;
    st.cmp1 = p->acmp_mode & 7;
    st.ref1 = a1;
    return st;
}

// The two colours a vertex carries for this particle's TEV (psSetupTev over setupTevReg): with a
// texture, mix(env, prim, tex); env is black unless PrimEnv; a trail's vertex colour stands in for prim
// (or scales both alphas with PrimEnv). `trail_a` is the vertex's trail alpha factor (1 at the head).
static void vertex_colours(const MptPtcl *p, f32 trail_a, u8 prim[4], u8 env[4])
{
    u8 pc[4], ec[4];
    prim_env(p, pc, ec);
    bool primenv = (p->kind & K_PRIMENV) != 0;
    if (!primenv) memset(ec, 0, 4);
    if (p->kind & K_TRAIL) {
        if (primenv) {
            pc[3] = (u8)((f32)pc[3] * trail_a);
            ec[3] = (u8)((f32)ec[3] * trail_a);
        } else {
            pc[3] = (u8)((f32)pc[3] * trail_a);   // getClrTrail: the prim colour, alpha by the trail
        }
    }
    f32 f = p->fade < 1.0F ? (p->fade < 0.0F ? 0.0F : p->fade) : 1.0F;
    if (f < 1.0F) pc[3] = (u8)((f32)pc[3] * f), ec[3] = (u8)((f32)ec[3] * f);
    memcpy(prim, pc, 4);
    memcpy(env, ec, 4);
}

static void emit_quad(VfxDrawList *dl, const VfxState *st, const Vec3 c[4], const u8 uv[4][2], const u8 prim[4][4],
                      const u8 env[4][4])
{
    f32 p[4][3], t[4][2];
    // ref: psdisp.c psDispSub: a mirrored texture's coordinates go through GX_TEXMTX0 = scale (2 in a mirrored axis)
    // with t + 1 when t mirrors, so the image (a quarter of a symmetric shape) shows twice per axis, reflected
    f32 ss = (st->flags & VFX_MIRROR_S) ? 2.0F : 1.0F, ts = (st->flags & VFX_MIRROR_T) ? 2.0F : 1.0F;
    f32 to = (st->flags & VFX_MIRROR_T) ? 1.0F : 0.0F;
    for (int i = 0; i < 4; i++) {
        p[i][0] = c[i].x, p[i][1] = c[i].y, p[i][2] = c[i].z;
        t[i][0] = ss * uv[i][0], t[i][1] = ts * uv[i][1] + to;
    }
    vfx_dl_quad(dl, st, p, t, prim, env);
}

// Rodrigues: turn v about the unit axis k by angle a.
static Vec3 turn(Vec3 v, Vec3 k, f32 c, f32 sn)
{
    f32 d = k.x * v.x + k.y * v.y + k.z * v.z;
    Vec3 x = { k.y * v.z - k.z * v.y, k.z * v.x - k.x * v.z, k.x * v.y - k.y * v.x };
    return (Vec3){ v.x * c + x.x * sn + k.x * d * (1.0F - c), v.y * c + x.y * sn + k.y * d * (1.0F - c),
                   v.z * c + x.z * sn + k.z * d * (1.0F - c) };
}

// The screen-space direction of a move from `a` to `b` (both world): the angle psDispSub derives for
// a trail or DirVec particle (atan2(x, y) of its projected motion).
static f32 screen_angle(const MptSystem *s, Vec3 a, Vec3 b)
{
    Vec3 ea = xf(s->cam.view, a), eb = xf(s->cam.view, b);
    f32 x, y;
    if (s->cam.proj[0] == 0.0F) {
        if (ea.z == 0.0F || eb.z == 0.0F) return 0.0F;
        f32 wa = -1.0F / ea.z, wb = -1.0F / eb.z;
        x = wa * (s->cam.proj[1] * ea.x + s->cam.proj[2] * ea.z) - wb * (s->cam.proj[1] * eb.x + s->cam.proj[2] * eb.z);
        y = wa * (s->cam.proj[3] * ea.y + s->cam.proj[4] * ea.z) - wb * (s->cam.proj[3] * eb.y + s->cam.proj[4] * eb.z);
    } else {
        x = s->cam.proj[1] * (ea.x - eb.x);
        y = s->cam.proj[3] * (ea.y - eb.y);
    }
    if (fabsf(y) < 1.1754944e-38F) return x >= 0.0F ? 1.5707964F : -1.5707964F;
    return atan2f(x, y);
}

// One particle as a quad: psDispSub (world billboards) and psDispSubAppSRT (in its SRT: eye space).
static void draw_one(MptSystem *s, const VfxGpu *gpu, VfxDrawList *dl, const MptPtcl *p, f32 fb_scale)
{
    const MptCamera *cam = &s->cam;
    VfxState st = state_for(s, gpu, p);
    u32 base = (p->kind >> 16) & 0xC;
    u8 uv[4][2];
    for (int i = 0; i < 4; i++) uv[i][0] = kTexc[base + i][0], uv[i][1] = kTexc[base + i][1];
    Vec3 R = { cam->inv_view[0][0], cam->inv_view[1][0], cam->inv_view[2][0] };   // camera right in world
    Vec3 U = { cam->inv_view[0][1], cam->inv_view[1][1], cam->inv_view[2][1] };   // camera up
    Vec3 F = { cam->inv_view[0][2], cam->inv_view[1][2], cam->inv_view[2][2] };   // toward the eye
    Vec3 cur = p->pos, prv = prev_pos(s, p);
    f32 sx = 1.0F, sy = 1.0F;   // an SRT's scale along the camera axes
    const MptSrt *t = mpt_srt(s, p->srt);
    if (t) {
        MptSrt tmp = *t;
        if (tmp.status != 2) srt_matrix(&tmp);
        f32 m[3][4];
        memcpy(m, tmp.mmtx, sizeof m);
        if (tmp.screen) {
            // xA2: the particle's position is in camera axes at the SRT's translation (psDispSubAppSRT
            // replaces the view * SRT matrix with the view's scale and the translation's eye position);
            // the extents keep the SRT's scale
            Vec3 o = tmp.translate;
            Vec3 lc = cur, lp = prv;
            cur = (Vec3){ o.x + R.x * lc.x + U.x * lc.y + F.x * lc.z, o.y + R.y * lc.x + U.y * lc.y + F.y * lc.z,
                          o.z + R.z * lc.x + U.z * lc.y + F.z * lc.z };
            prv = (Vec3){ o.x + R.x * lp.x + U.x * lp.y + F.x * lp.z, o.y + R.y * lp.x + U.y * lp.y + F.y * lp.z,
                          o.z + R.z * lp.x + U.z * lp.y + F.z * lp.z };
            sx = sqrtf(m[0][0] * m[0][0] + m[1][0] * m[1][0] + m[2][0] * m[2][0]);
            sy = sqrtf(m[0][1] * m[0][1] + m[1][1] * m[1][1] + m[2][1] * m[2][1]);
        } else {
            cur = xf(m, cur);
            prv = xf(m, prv);
            // the SRT's scale as the eye sees it (the lengths of the view * SRT columns)
            sx = sqrtf(m[0][0] * m[0][0] + m[1][0] * m[1][0] + m[2][0] * m[2][0]);
            sy = sqrtf(m[0][1] * m[0][1] + m[1][1] * m[1][1] + m[2][1] * m[2][1]);
        }
    }
    u8 pc[4][4], ec[4][4];
    if (p->kind & K_POINT) {
        // points and lines (psDispSubPoint / PointTrail): GX sizes them in pixels of the 640x480 frame
        // (6 * size sixths); a camera-facing square, or a band from the previous position, that wide
        f32 dist = -xf(cam->view, cur).z;
        f32 px = p->size > 42.5F ? 42.5F : p->size;
        f32 world = cam->proj[0] == 0.0F && cam->proj[3] != 0.0F ? px * 2.0F * dist / (cam->proj[3] * 480.0F) : px;
        (void)fb_scale;
        f32 h = world * 0.5F;
        Vec3 c[4];
        if (p->kind & K_TRAIL) {
            Vec3 d = { cur.x - prv.x, cur.y - prv.y, cur.z - prv.z };
            Vec3 n = norm3((Vec3){ d.y * F.z - d.z * F.y, d.z * F.x - d.x * F.z, d.x * F.y - d.y * F.x });
            n = (Vec3){ n.x * h, n.y * h, n.z * h };
            c[0] = (Vec3){ prv.x - n.x, prv.y - n.y, prv.z - n.z };
            c[1] = (Vec3){ cur.x - n.x, cur.y - n.y, cur.z - n.z };
            c[2] = (Vec3){ cur.x + n.x, cur.y + n.y, cur.z + n.z };
            c[3] = (Vec3){ prv.x + n.x, prv.y + n.y, prv.z + n.z };
            vertex_colours(p, p->trail, pc[0], ec[0]);
            vertex_colours(p, 1.0F, pc[1], ec[1]);
            vertex_colours(p, 1.0F, pc[2], ec[2]);
            vertex_colours(p, p->trail, pc[3], ec[3]);
        } else {
            for (int i = 0; i < 4; i++) {
                f32 a = (i == 0 || i == 1) ? -h : h, b = (i == 0 || i == 3) ? -h : h;
                c[i] = (Vec3){ cur.x + R.x * a + U.x * b, cur.y + R.y * a + U.y * b, cur.z + R.z * a + U.z * b };
            }
            for (int i = 0; i < 4; i++) vertex_colours(p, 1.0F, pc[i], ec[i]);
        }
        emit_quad(dl, &st, c, uv, pc, ec);
        return;
    }
    // the billboard's half axes: right+up and right-up scaled by size (psUpdateBillboardAxes); in an
    // SRT, the camera's axes scaled by the SRT as the eye sees it (psDispSubAppSRT)
    Vec3 A = { (R.x * sx + U.x * sy) * p->size, (R.y * sx + U.y * sy) * p->size, (R.z * sx + U.z * sy) * p->size };
    Vec3 B = { (R.x * sx - U.x * sy) * p->size, (R.y * sx - U.y * sy) * p->size, (R.z * sx - U.z * sy) * p->size };
    // The turn, as seen: psDispSub turns clockwise by atan2(x, y) of the screen motion (a trail or
    // DirVec) plus, with DirVec, the particle's rotation, else by its rotation; psDispSubAppSRT turns
    // counter-clockwise by atan2(-x, y) (+ rotation), else by its rotation. theta is counter-clockwise.
    f32 theta;
    if (p->kind & (K_TRAIL | K_DIRVEC)) {
        f32 a = screen_angle(s, cur, prv);
        f32 r = (p->kind & K_DIRVEC) ? p->rot : 0.0F;
        theta = t ? -a + r : -(a + r);
    } else {
        theta = t ? p->rot : -p->rot;
    }
    if (fabsf(theta) > 0.01F) {
        f32 c = cosf(theta), sn = sinf(theta);
        A = turn(A, F, c, sn);
        B = turn(B, F, c, sn);
    }
    Vec3 c[4];
    if (p->kind & K_TRAIL) {
        // a quad from the previous position (trail alpha) to the current one
        c[0] = (Vec3){ prv.x - A.x, prv.y - A.y, prv.z - A.z };
        c[1] = (Vec3){ cur.x - B.x, cur.y - B.y, cur.z - B.z };
        c[2] = (Vec3){ cur.x + A.x, cur.y + A.y, cur.z + A.z };
        c[3] = (Vec3){ prv.x + B.x, prv.y + B.y, prv.z + B.z };
        vertex_colours(p, p->trail, pc[0], ec[0]);
        vertex_colours(p, 1.0F, pc[1], ec[1]);
        vertex_colours(p, 1.0F, pc[2], ec[2]);
        vertex_colours(p, p->trail, pc[3], ec[3]);
    } else {
        c[0] = (Vec3){ cur.x - A.x, cur.y - A.y, cur.z - A.z };
        c[1] = (Vec3){ cur.x - B.x, cur.y - B.y, cur.z - B.z };
        c[2] = (Vec3){ cur.x + A.x, cur.y + A.y, cur.z + A.z };
        c[3] = (Vec3){ cur.x + B.x, cur.y + B.y, cur.z + B.z };
        for (int i = 0; i < 4; i++) vertex_colours(p, 1.0F, pc[i], ec[i]);
    }
    emit_quad(dl, &st, c, uv, pc, ec);
}

// particleSort's order within a list: bucket (kind >> 25) & 7, the TexEdge ones (drawn with depth
// writes) before the rest; list order within a bucket.
void mpt_draw(MptSystem *s, const VfxGpu *gpu, VfxDrawList *dl, f32 fb_scale)
{
    if (!s->cam.set) return;
    for (int pass = 0; pass < 2; pass++)
        for (u32 l = 0; l < MPT_LINKS; l++)
            for (u32 bucket = 0; bucket < 8; bucket++)
                for (u16 i = s->head[l]; i != MPT_NONE; i = s->p[i].next) {
                    const MptPtcl *p = &s->p[i];
                    if (((p->kind & K_TEXEDGE) != 0) != (pass == 0)) continue;
                    if (((p->kind >> 25) & 7) != bucket) continue;
                    if (p->size < 1.19209290e-07F) continue;
                    bool hid = false;
                    for (u32 h = 0; h < s->nhide_owner && !hid; h++) hid = p->owner == s->hide_owner[h];
                    if (hid) continue;
                    draw_one(s, gpu, dl, p, fb_scale);
                }
}
