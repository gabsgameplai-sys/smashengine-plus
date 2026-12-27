// ssb64_ptcl.c — SSB64's particle system, render-side (see ssb64_ptcl.h).
// ref: ssb64 src/lb/lbparticle.c (the whole library), src/ef/efparticle.c, src/ef/efdisplay.c.
#include "ssb64_ptcl.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "sm_be.h"
#include "ssb64_gbi.h"
#include "ssb64_rom.h"

// --- the ROM's banks ----------------------------------------------------------------------------
// ref: smashbrothers.us.yaml (the *_scb / *_txb segments), symbols/linker_constants.txt; values from the
// matching build's ELF (*_ROM_START / *_ROM_END).
const SptBankRom kSptBankRom[] = {
    { "efcommon", 0xAC7340, 0xAC9DE0, 0xAC9DE0, 0xB16C80 },
    { "particles_unk0", 0xB16C80, 0xB17060, 0xB17060, 0xB174A0 },
    { "particles_unk1", 0xB174A0, 0xB176A0, 0xB176A0, 0xB19700 },
    { "particles_unk2", 0xB19700, 0xB19850, 0xB19850, 0xB1BCA0 },
    { "itcommon", 0xB1BCA0, 0xB1BDE0, 0xB1BDE0, 0xB1E640 },
    { "grpupupu", 0xB1E640, 0xB1E7E0, 0xB1E7E0, 0xB1F960 },
    { "grhyrule", 0xB1F960, 0xB1FC80, 0xB1FC80, 0xB22980 },
    { "gryoster", 0xB22980, 0xB22A00, 0xB22A00, 0xB22C30 },
    { "mntitle", 0xB22C30, 0xB22D40, 0xB22D40, 0xB277B0 },
};
const u32 kSptBankRomCount = sizeof kSptBankRom / sizeof kSptBankRom[0];

enum { G_IM_FMT_CI = 2 };
enum { KIND_VORTEX = 2 };          // nLBParticleKindVortex

// LBScript fields (src/lb/lbtypes.h LBScriptHeader)
enum { SC_KIND = 0x00, SC_TEX = 0x02, SC_GENLIFE = 0x04, SC_LIFE = 0x06, SC_FLAGS = 0x08, SC_GRAV = 0x0C, SC_FRIC = 0x10,
       SC_VEL = 0x14, SC_SPREAD = 0x20, SC_ANGLE = 0x24, SC_RATE = 0x28, SC_SIZE = 0x2C, SC_CODE = 0x30 };

static const u8 *script_at(const SptSystem *s, u32 bank, u32 id)
{
    const SptBank *b = &s->bank[bank];
    if (!b->loaded || id >= b->nscripts) return NULL;
    return b->scb + b->script[id];
}

// ref: lbParticleSetupBankID (the offsets are file-relative: kept as offsets)
bool spt_bank_load(SptSystem *s, u32 bank, const u8 *scb, u32 scb_len, const u8 *txb, u32 txb_len)
{
    if (bank >= SPT_BANKS || scb_len < 4 || txb_len < 4) return false;
    u32 ns = be_u32(scb), nt = be_u32(txb);
    if (ns > 4096 || nt > 4096 || 4 + ns * 4 > scb_len || 4 + nt * 4 > txb_len) return false;
    SptBank b;
    memset(&b, 0, sizeof b);
    b.scb = malloc(scb_len);
    b.txb = malloc(txb_len);
    memcpy(b.scb, scb, scb_len);
    memcpy(b.txb, txb, txb_len);
    b.scb_len = scb_len;
    b.txb_len = txb_len;
    b.nscripts = ns;
    b.ntex = nt;
    b.script = calloc(ns ? ns : 1, sizeof *b.script);
    b.tex = calloc(nt ? nt : 1, sizeof *b.tex);
    bool ok = true;
    for (u32 i = 0; i < ns && ok; i++) {
        u32 off = be_u32(b.scb + 4 + 4 * i);
        if (off + SC_CODE > scb_len) ok = false;
        else b.script[i] = off;
    }
    for (u32 i = 0; i < nt && ok; i++) {
        u32 off = be_u32(b.txb + 4 + 4 * i);
        if (off + 0x18 > txb_len) { ok = false; break; }
        const u8 *t = b.txb + off;
        SptTexture *tx = &b.tex[i];
        tx->count = be_u32(t);
        tx->fmt = be_u32(t + 4);
        tx->siz = be_u32(t + 8);
        tx->w = be_u32(t + 12);
        tx->h = be_u32(t + 16);
        tx->flags = be_u32(t + 20);
        if (tx->count > 32 ||   // (efcommon texture 6 has no frames)
            tx->w == 0 || tx->h == 0 || tx->w > 256 || tx->h > 256 || tx->siz > 3) {
            ok = false;
            break;
        }
        u32 bits = 4u << tx->siz, bytes = tx->w * tx->h * bits / 8;
        u32 npal = tx->fmt == G_IM_FMT_CI ? ((tx->flags & 1) ? 1 : tx->count) : 0;
        if (off + 0x18 + 4 * (tx->count + npal) > txb_len) { ok = false; break; }
        for (u32 j = 0; j < tx->count; j++) {
            tx->img[j] = be_u32(t + 0x18 + 4 * j);
            if (tx->img[j] + bytes > txb_len) ok = false;
        }
        u32 palbytes = tx->siz == 0 ? 32 : 512;
        for (u32 j = 0; j < npal; j++) {
            tx->pal[j] = be_u32(t + 0x18 + 4 * (tx->count + j));
            if (tx->pal[j] + palbytes > txb_len) ok = false;
        }
        tx->npal = npal;
    }
    if (!ok) {
        free(b.scb), free(b.txb), free(b.script), free(b.tex);
        return false;
    }
    SptBank *dst = &s->bank[bank];
    if (dst->loaded) {
        free(dst->scb), free(dst->txb), free(dst->script), free(dst->tex);
    }
    b.loaded = true;
    *dst = b;
    return true;
}

// ref: efParticleGetLoadBankID (syDmaReadRom of the two ranges)
bool spt_bank_load_rom(SptSystem *s, u32 bank, u32 rom_index)
{
    if (rom_index >= kSptBankRomCount) return false;
    const SptBankRom *r = &kSptBankRom[rom_index];
    u32 sl = r->scb_end - r->scb, tl = r->txb_end - r->txb;
    u8 *scb = malloc(sl), *txb = malloc(tl);
    bool ok = ssb64_rom_read(r->scb, sl, scb) && ssb64_rom_read(r->txb, tl, txb) && spt_bank_load(s, bank, scb, sl, txb, tl);
    free(scb);
    free(txb);
    return ok;
}

// --- pools ---------------------------------------------------------------------------------------

f32 spt_randf(SptSystem *s)
{
    u32 x = s->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s->rng = x;
    return (f32)(x >> 8) * (1.0F / 16777216.0F);
}

void spt_init(SptSystem *s, SptResolve resolve, SptDead on_dead, void *user)
{
    memset(s, 0, sizeof *s);
    s->resolve = resolve;
    s->on_dead = on_dead;
    s->user = user;
    s->rng = 0x6B8B4567u;
    for (u32 i = 0; i < SPT_MAX_PTCL; i++) s->p[i].next = i + 1 < SPT_MAX_PTCL ? (u16)(i + 1) : SPT_NONE;
    for (u32 i = 0; i < SPT_MAX_GEN; i++) s->g[i].next = i + 1 < SPT_MAX_GEN ? (u16)(i + 1) : SPT_NONE;
    for (u32 i = 0; i < SPT_MAX_XF; i++) s->xf[i].next = i + 1 < SPT_MAX_XF ? (u16)(i + 1) : SPT_NONE;
    for (u32 i = 0; i < SPT_LINKS; i++) s->head[i] = SPT_NONE;
    s->ghead = s->glast = SPT_NONE;
}

void spt_free(SptSystem *s, const VfxGpu *gpu)
{
    for (u32 b = 0; b < SPT_BANKS; b++) {
        SptBank *k = &s->bank[b];
        if (!k->loaded) continue;
        for (u32 i = 0; i < k->ntex; i++)
            for (u32 j = 0; j < 32; j++)
                for (u32 q = 0; q < 2; q++)
                    if (k->tex[i].gpu[j][q] && gpu && gpu->tex_destroy) gpu->tex_destroy(gpu->user, k->tex[i].gpu[j][q]);
        free(k->scb), free(k->txb), free(k->script), free(k->tex);
        memset(k, 0, sizeof *k);
    }
}

static u16 pidx(const SptSystem *s, const SptPtcl *p) { return (u16)(p - s->p); }
static u16 gidx(const SptSystem *s, const SptGen *g) { return (u16)(g - s->g); }

// ref: lbParticleGetTransform
static SptXf *xf_get(SptSystem *s, u8 status, u16 generator_id)
{
    u16 i = s->xfree;
    if (i == SPT_NONE) { s->dropped_xf++; return NULL; }
    SptXf *xf = &s->xf[i];
    s->xfree = xf->next;
    xf->next = SPT_NONE;
    xf->users = 1;
    xf->alive = 1;
    xf->tag = 0;
    xf->translate = (Vec3){ 0, 0, 0 };
    xf->rotate = (Vec3){ 0, 0, 0 };
    xf->scale = (Vec3){ 1, 1, 1 };
    xf->status = status;
    xf->generator_id = generator_id;
    s->nxf++;
    if (s->nxf > s->peak_xf) s->peak_xf = s->nxf;
    return xf;
}

// ref: lbParticleEjectTransform (proc_dead first)
static void xf_eject(SptSystem *s, u16 i)
{
    SptXf *xf = &s->xf[i];
    if (!xf->alive) return;
    xf->alive = 0;
    if (s->on_dead) s->on_dead(s->user, xf->tag, xf->translate);
    xf->next = s->xfree;
    s->xfree = i;
    s->nxf--;
}

static void xf_release(SptSystem *s, u16 xi)
{
    if (xi == SPT_NONE) return;
    SptXf *xf = &s->xf[xi];
    if (!xf->alive) return;
    xf->users--;
    if (xf->users == 0) xf_eject(s, xi);
}

SptXf *spt_xf_for_ptcl(SptSystem *s, SptPtcl *p, u8 status)
{
    SptXf *xf = xf_get(s, status, p->generator_id);
    p->xf = xf ? (u16)(xf - s->xf) : SPT_NONE;
    return xf;
}

SptXf *spt_xf_for_gen(SptSystem *s, SptGen *g, u8 status)
{
    SptXf *xf = xf_get(s, status, g->generator_id);
    g->xf = xf ? (u16)(xf - s->xf) : SPT_NONE;
    return xf;
}

// ref: lbParticleMakeStruct
static SptPtcl *make_struct(SptSystem *s, SptPtcl *this_pc, u32 bank_id, u32 flags, u16 texture_id, u32 bytecode, s32 lifetime,
                            Vec3 pos, Vec3 vel, f32 size, f32 gravity, f32 friction, u32 texture_flags, SptGen *gn)
{
    u16 i = s->pfree;
    if (i == SPT_NONE) { s->dropped_ptcl++; return NULL; }
    SptPtcl *p = &s->p[i];
    s->nptcl++;
    if (s->nptcl > s->peak_ptcl) s->peak_ptcl = s->nptcl;
    p->generator_id = gn ? gn->generator_id : ++s->generator_id;
    p->xf = SPT_NONE;
    if (gn) {
        p->xf = gn->xf;
        if (p->xf != SPT_NONE) s->xf[p->xf].users++;
    }
    s->pfree = p->next;
    u32 link = (bank_id >> 3) & (SPT_LINKS - 1);
    if (!this_pc) {
        p->next = s->head[link];
        s->head[link] = i;
    } else {
        p->next = this_pc->next;
        this_pc->next = i;
    }
    p->alive = 1;
    // Made by an effect (outside a step): the game's particle and generator GObjs run before the fighters' and
    // the effects' (link 0, lbParticleAllocStructs / AllocGenerators), so what an effect makes during a tick
    // first runs on the next tick's pass; only its creation's own update (LBParticleProcessStruct) is this tick's.
    p->fresh = s->in_step ? 0 : 1;
    p->bank_id = (u8)bank_id;
    p->flags = (u16)flags;
    p->texture_id = (u8)texture_id;
    p->pos = pos;
    p->vel = vel;
    p->size = size;
    p->gravity = gravity;
    p->friction = friction;
    p->lifetime = (u16)(lifetime + 1);
    p->bytecode_csr = p->return_ptr = 0;
    p->loop_ptr = 0;
    p->loop_count = 0;
    p->bytecode = bytecode;
    if (texture_flags) p->flags |= SPT_F_SHAREDPAL;
    p->bytecode_timer = bytecode ? 1 : 0;
    p->frame_id = 0;
    memset(p->prim, 0xFF, 4);
    memset(p->env, 0, 4);
    memcpy(p->prim_target, p->prim, 4);
    memcpy(p->env_target, p->env, 4);
    p->size_target = size;
    p->size_target_length = p->primcolor_target_length = p->envcolor_target_length = 0;
    p->gn = gn ? gidx(s, gn) : SPT_NONE;
    p->fade = 1.0F;
    p->fade_step = 0.0F;
    return p;
}

static u32 tex_flags(const SptSystem *s, u32 bank, u32 tex)
{
    const SptBank *b = &s->bank[bank];
    return tex < b->ntex ? b->tex[tex].flags : 0;
}

// ref: lbParticleMakeChildScriptID
static SptPtcl *make_child(SptSystem *s, SptPtcl *pc, u32 bank_id, u32 script_id)
{
    u32 id = bank_id & 7;
    const u8 *sc = script_at(s, id, script_id);
    if (!sc) return NULL;
    u16 tex = be_u16(sc + SC_TEX);
    return make_struct(s, pc, bank_id, be_u32(sc + SC_FLAGS), tex, s->bank[id].script[script_id] + SC_CODE, be_u16(sc + SC_LIFE),
                       (Vec3){ 0, 0, 0 }, (Vec3){ be_f32(sc + SC_VEL), be_f32(sc + SC_VEL + 4), be_f32(sc + SC_VEL + 8) },
                       be_f32(sc + SC_SIZE), be_f32(sc + SC_GRAV), be_f32(sc + SC_FRIC), tex_flags(s, id, tex), NULL);
}

static u16 update(SptSystem *s, u16 i, u16 other, u32 link);
static SptGen *make_generator(SptSystem *s, u32 bank_id, u32 script_id);

SptPtcl *spt_make_script(SptSystem *s, u32 bank_id, u32 script_id) { return make_child(s, NULL, bank_id, script_id); }

// ref: lbParticleMakeCommon
SptPtcl *spt_make_common(SptSystem *s, u32 bank_id, u32 script_id)
{
    SptPtcl *p = make_child(s, NULL, bank_id, script_id);
    if (p) update(s, pidx(s, p), SPT_NONE, (bank_id >> 3) & (SPT_LINKS - 1));
    return p && p->alive ? p : NULL;
}

// ref: lbParticleMakePosVel
SptPtcl *spt_make_posvel(SptSystem *s, u32 bank_id, u32 script_id, Vec3 pos, Vec3 vel)
{
    u32 id = bank_id & 7;
    const u8 *sc = script_at(s, id, script_id);
    if (!sc) return NULL;
    u16 tex = be_u16(sc + SC_TEX);
    SptPtcl *p = make_struct(s, NULL, bank_id, be_u32(sc + SC_FLAGS), tex, s->bank[id].script[script_id] + SC_CODE,
                             be_u16(sc + SC_LIFE), pos, vel, be_f32(sc + SC_SIZE), be_f32(sc + SC_GRAV), be_f32(sc + SC_FRIC),
                             tex_flags(s, id, tex), NULL);
    if (p) update(s, pidx(s, p), SPT_NONE, (bank_id >> 3) & (SPT_LINKS - 1));
    return p && p->alive ? p : NULL;
}

// ref: LBParticleProcessStruct
bool spt_process(SptSystem *s, SptPtcl *p)
{
    if (!p || !p->alive) return false;
    update(s, pidx(s, p), SPT_NONE, (p->bank_id >> 3) & (SPT_LINKS - 1));
    return p->alive != 0;
}

static void free_ptcl(SptSystem *s, u16 i)
{
    SptPtcl *p = &s->p[i];
    p->alive = 0;
    p->next = s->pfree;
    s->pfree = i;
    s->nptcl--;
}

static void vortex_drop(SptSystem *s, SptPtcl *p)
{
    if (p->gn != SPT_NONE && (p->flags & SPT_F_VORTEX) && s->g[p->gn].kind == KIND_VORTEX) s->g[p->gn].v.vortex.lifetime--;
}

// ref: lbParticleEjectStruct
void spt_eject(SptSystem *s, SptPtcl *pc)
{
    if (!pc || !pc->alive) return;
    u32 link = (pc->bank_id >> 3) & (SPT_LINKS - 1);
    u16 me = pidx(s, pc), prev = SPT_NONE;
    for (u16 c = s->head[link]; c != SPT_NONE; prev = c, c = s->p[c].next) {
        if (c != me) continue;
        if (prev == SPT_NONE) s->head[link] = pc->next;
        else s->p[prev].next = pc->next;
        vortex_drop(s, pc);
        u16 xi = pc->xf;
        pc->xf = SPT_NONE;
        free_ptcl(s, me);
        xf_release(s, xi);
        return;
    }
}

// --- the interpreter -------------------------------------------------------------------------------

static f32 rdf(const u8 **c)
{
    f32 f = be_f32(*c);
    *c += 4;
    return f;
}

// ref: lbParticleReadUShort
static u16 rdus(const u8 **c)
{
    u16 v = *(*c)++;
    if (v & 0x80) v = (u16)(((v & 0x7F) << 8) + *(*c)++);
    return (u16)(v + 1);
}

static u16 rd16(const u8 **c)
{
    u16 v = (u16)((*c)[0] << 8 | (*c)[1]);
    *c += 2;
    return v;
}

// ref: lbParticleRotateVel
static void rotate_vel(SptSystem *s, SptPtcl *pc, f32 angle)
{
    Vec3 vel = pc->vel;
    f32 pitch = atan2f(vel.y, vel.z), sin_pitch = sinf(pitch), cos_pitch = cosf(pitch);
    f32 yaw = atan2f(vel.x, vel.y * sin_pitch + vel.z * cos_pitch), sin_yaw = sinf(yaw), cos_yaw = cosf(yaw);
    f32 mag = sqrtf(vel.x * vel.x + vel.y * vel.y + vel.z * vel.z);
    f32 r = spt_randf(s) * 6.2831855F;
    f32 sa = sinf(angle) * mag, ca = cosf(angle) * mag;
    f32 vx = cosf(r) * sa, vy = sinf(r) * sa, vz = sin_yaw;
    pc->vel.x = vx * cos_yaw + ca * sin_yaw;
    pc->vel.y = ((-vx * sin_pitch) * sin_yaw + vy * cos_pitch) + (ca * sin_pitch) * cos_yaw;
    pc->vel.z = ((-vx * cos_pitch) * vz - vy * sin_pitch) + (ca * cos_pitch) * cos_yaw;
}

static const Vec3 *attach_slot(const SptSystem *s, s32 slot1)
{
    s32 i = slot1 - 1;
    return i >= 0 && i < SPT_ATTACH_SLOTS && s->attach_set[i] ? &s->attach[i] : NULL;
}

// A child particle of an opcode (MAKESCRIPT / MAKERAND / MAKEID): at the parent's position, sharing its
// generator id, generator and transform, updated once now.
static void spawn_child(SptSystem *s, u16 me, u32 script, bool copy_vel)
{
    SptPtcl *pc = &s->p[me];
    SptPtcl *c = make_child(s, pc, pc->bank_id, script);
    if (!c) return;
    c->pos = pc->pos;
    if (copy_vel) c->vel = pc->vel;
    c->generator_id = pc->generator_id;
    c->gn = pc->gn;
    c->xf = pc->xf;
    if (c->xf != SPT_NONE) s->xf[c->xf].users++;
    update(s, pidx(s, c), me, (pc->bank_id >> 3) & (SPT_LINKS - 1));
}

static u8 ramp(u8 c, u8 t, u16 len)
{
    s32 v = (((s32)c << 16) + ((s32)t - (s32)c) * (65536 / (s32)len)) >> 16;
    return (u8)v;
}

static u8 clamp_u8(f32 v)
{
    s32 i = (s32)v;
    return (u8)(i < 0 ? 0 : i > 255 ? 255 : i);
}

// ref: lbParticleUpdateStruct. Returns the next particle of the list (`other` the previous, SPT_NONE when
// this is the list's head).
static u16 update(SptSystem *s, u16 me, u16 other, u32 link)
{
    SptPtcl *pc = &s->p[me];
    if (pc->flags & SPT_F_PAUSE) return pc->next;
    if (pc->bytecode_timer != 0) {
        pc->bytecode_timer--;
        if (pc->bytecode_timer == 0) {
            const SptBank *bk = &s->bank[pc->bank_id & 7];
            const u8 *base = bk->scb + pc->bytecode, *end = bk->scb + bk->scb_len;
            const u8 *csr = base + pc->bytecode_csr;
            u16 timer = 0;
            for (int guard = 0; guard < 4096; guard++) {
                if (csr >= end) { pc->lifetime = 1; break; }
                u8 cmd = *csr++;
                if (cmd >= 0x80) {
                    timer = 0;
                    u8 op = cmd & 0xF8;
                    if (op > 0x98) {
                        op = cmd & 0xF0;
                        if (op != 0xC0 && op != 0xD0) op = cmd;
                    }
                    bool brk = false;
                    s32 a, b;
                    f32 f;
                    switch (op) {
                    case 0x80:   // SETPOS
                        if (cmd & 1) pc->pos.x = rdf(&csr);
                        if (cmd & 2) pc->pos.y = rdf(&csr);
                        if (cmd & 4) pc->pos.z = rdf(&csr);
                        break;
                    case 0x88:   // ADDPOS
                        if (cmd & 1) pc->pos.x += rdf(&csr);
                        if (cmd & 2) pc->pos.y += rdf(&csr);
                        if (cmd & 4) pc->pos.z += rdf(&csr);
                        break;
                    case 0x90:   // SETVEL
                        if (cmd & 1) pc->vel.x = rdf(&csr);
                        if (cmd & 2) pc->vel.y = rdf(&csr);
                        if (cmd & 4) pc->vel.z = rdf(&csr);
                        break;
                    case 0x98:   // ADDVEL
                        if (cmd & 1) pc->vel.x += rdf(&csr);
                        if (cmd & 2) pc->vel.y += rdf(&csr);
                        if (cmd & 4) pc->vel.z += rdf(&csr);
                        break;
                    case 0xA0:   // SETSIZELERP
                        pc->size_target_length = rdus(&csr);
                        pc->size_target = rdf(&csr);
                        if (pc->size_target_length == 1) pc->size = pc->size_target, pc->size_target_length = 0;
                        break;
                    case 0xA1: pc->flags = *csr++; break;   // SETFLAG (one byte: the high flags clear)
                    case 0xA2:   // SETGRAVITY
                        pc->gravity = rdf(&csr);
                        if (pc->gravity == 0.0F) pc->flags &= (u16)~SPT_F_GRAVITY;
                        else pc->flags |= SPT_F_GRAVITY;
                        break;
                    case 0xA3:   // SETFRICTION
                        pc->friction = rdf(&csr);
                        if (pc->friction == 1.0F) pc->flags &= (u16)~SPT_F_FRICTION;
                        else pc->flags |= SPT_F_FRICTION;
                        break;
                    case 0xA4:   // MAKESCRIPT
                        a = rd16(&csr);
                        spawn_child(s, me, (u32)a, false);
                        pc = &s->p[me];
                        break;
                    case 0xA5: { // MAKEGENERATOR
                        a = rd16(&csr);
                        SptGen *gn = make_generator(s, pc->bank_id, (u32)a);
                        if (gn) {
                            gn->pos = pc->pos;
                            gn->generator_id = pc->generator_id;
                            gn->xf = pc->xf;
                            if (gn->xf != SPT_NONE) s->xf[gn->xf].users++;
                        }
                        break;
                    }
                    case 0xA6:   // SETLIFERAND
                        a = rd16(&csr);
                        b = rd16(&csr);
                        pc->lifetime = (u16)(a + (s32)((f32)b * spt_randf(s)));
                        break;
                    case 0xA7:   // TRYDEADRAND
                        a = *csr++;
                        b = (s32)(spt_randf(s) * 100.0F);
                        if (a >= b) { pc->lifetime = 1; brk = true; }
                        break;
                    case 0xA8:   // ADDVELRAND (adds to the position)
                        f = rdf(&csr), pc->pos.x += f * spt_randf(s);
                        f = rdf(&csr), pc->pos.y += f * spt_randf(s);
                        f = rdf(&csr), pc->pos.z += f * spt_randf(s);
                        break;
                    case 0xA9: rotate_vel(s, pc, rdf(&csr)); break;   // SETVELANGLE
                    case 0xAA:   // MAKERAND
                        a = rd16(&csr);
                        b = rd16(&csr);
                        a += (s32)((f32)b * spt_randf(s));
                        spawn_child(s, me, (u32)a, false);
                        pc = &s->p[me];
                        break;
                    case 0xAB:   // MULVELUFORM
                        f = rdf(&csr);
                        pc->vel.x *= f, pc->vel.y *= f, pc->vel.z *= f;
                        break;
                    case 0xAC:   // SETSIZERAND
                        pc->size_target_length = rdus(&csr);
                        pc->size_target = rdf(&csr);
                        f = rdf(&csr);
                        pc->size_target += f * spt_randf(s);
                        if (pc->size_target_length == 1) pc->size = pc->size_target, pc->size_target_length = 0;
                        break;
                    case 0xAD: pc->flags |= SPT_F_ENVCOLOR; break;
                    case 0xAE: pc->flags &= (u16)~(SPT_F_MASKS | SPT_F_MASKT); break;
                    case 0xAF: pc->flags = (u16)((pc->flags & ~SPT_F_MASKT) | SPT_F_MASKS); break;
                    case 0xB0: pc->flags = (u16)((pc->flags & ~SPT_F_MASKS) | SPT_F_MASKT); break;
                    case 0xB1: pc->flags |= SPT_F_MASKS | SPT_F_MASKT; break;
                    case 0xB2: pc->flags |= SPT_F_ALPHABLEND; break;
                    case 0xB3: pc->flags &= (u16)~SPT_F_DITHER; break;
                    case 0xB4: pc->flags |= SPT_F_DITHER; break;
                    case 0xB5: pc->flags |= SPT_F_NOISE; break;            // NONOISE sets it (as the game does)
                    case 0xB6: pc->flags &= (u16)~SPT_F_NOISE; break;      // NOISE clears it
                    case 0xB7: {  // SETDISTVEL (ref: lbParticleSetDistVelDObj)
                        const Vec3 *t = attach_slot(s, *csr++);
                        if (t) {
                            f32 dx = t->x - pc->pos.x, dy = t->y - pc->pos.y, dz = t->z - pc->pos.z;
                            f32 d = sqrtf(pc->vel.x * pc->vel.x + pc->vel.y * pc->vel.y + pc->vel.z * pc->vel.z);
                            f32 l2 = dx * dx + dy * dy + dz * dz;
                            if (l2 != 0.0F) {
                                d /= sqrtf(l2);
                                pc->vel = (Vec3){ dx * d, dy * d, dz * d };
                            }
                        }
                        break;
                    }
                    case 0xB8: {  // ADDDISTVELMAG (ref: lbParticleAddDistVelMagDObj)
                        const Vec3 *t = attach_slot(s, *csr++);
                        f = rdf(&csr);
                        if (t) {
                            f32 dx = t->x - pc->pos.x, dy = t->y - pc->pos.y, dz = t->z - pc->pos.z;
                            f32 d = dx * dx + dy * dy + dz * dz;
                            if (d != 0.0F) {
                                d = f / d;
                                pc->vel.x += d * dx, pc->vel.y += d * dy, pc->vel.z += d * dz;
                            }
                        }
                        break;
                    }
                    case 0xB9:   // MAKEID (with the parent's velocity)
                        a = rd16(&csr);
                        spawn_child(s, me, (u32)a, true);
                        pc = &s->p[me];
                        break;
                    case 0xBA:   // PRIMBLENDRAND
                        for (int k = 0; k < 4; k++) pc->prim_target[k] = clamp_u8((f32)pc->prim_target[k] + (f32)*csr++ * spt_randf(s));
                        if (pc->primcolor_target_length == 0) memcpy(pc->prim, pc->prim_target, 4);
                        break;
                    case 0xBB:   // ENVBLENDRAND
                        for (int k = 0; k < 4; k++) pc->env_target[k] = clamp_u8((f32)pc->env_target[k] + (f32)*csr++ * spt_randf(s));
                        if (pc->envcolor_target_length == 0) memcpy(pc->env, pc->env_target, 4);
                        break;
                    case 0xBC:   // a random texture frame
                        pc->frame_id = *csr++;
                        f = *csr++;
                        pc->frame_id = (u8)(pc->frame_id + (s32)(f * spt_randf(s)));
                        break;
                    case 0xBD: { // SETVELMAG
                        f = rdf(&csr);
                        f32 r = rdf(&csr);
                        f += r * spt_randf(s);
                        f32 m = sqrtf(pc->vel.x * pc->vel.x + pc->vel.y * pc->vel.y + pc->vel.z * pc->vel.z);
                        if (m != 0.0F) {   // (the game divides by zero here: a still particle's velocity goes NaN)
                            f /= m;
                            pc->vel.x *= f, pc->vel.y *= f, pc->vel.z *= f;
                        }
                        break;
                    }
                    case 0xBE:   // MULVELAXIS
                        pc->vel.x *= rdf(&csr);
                        pc->vel.y *= rdf(&csr);
                        pc->vel.z *= rdf(&csr);
                        break;
                    case 0xBF:   // SETATTACHID
                        a = *csr++ - 1;
                        pc->flags |= (u16)(SPT_F_ATTACH | ((a & 7) << 12));
                        break;
                    case 0xC0:   // SETPRIMBLEND
                    case 0xD0: { // SETENVBLEND
                        bool prim = op == 0xC0;
                        u16 len = rdus(&csr);
                        u8 *cur = prim ? pc->prim : pc->env, *tgt = prim ? pc->prim_target : pc->env_target;
                        memcpy(tgt, cur, 4);
                        for (int k = 0; k < 4; k++)
                            if (cmd & (1 << k)) tgt[k] = *csr++;
                        if (len == 1) {
                            memcpy(cur, tgt, 4);
                            len = 0;
                        }
                        if (prim) pc->primcolor_target_length = len;
                        else pc->envcolor_target_length = len;
                        break;
                    }
                    case 0xFA:   // SETLOOP
                        pc->loop_count = *csr++;
                        pc->loop_ptr = (u16)(csr - base);
                        break;
                    case 0xFB:   // LOOP
                        pc->loop_count--;
                        if (pc->loop_count != 0) csr = base + pc->loop_ptr;
                        break;
                    case 0xFC: pc->return_ptr = (u16)(csr - base); break;   // SETRETURN
                    case 0xFD: csr = base + pc->return_ptr; break;          // RETURN
                    case 0xFE:   // DEAD
                    case 0xFF:   // END
                        pc->lifetime = 1;
                        brk = true;
                        break;
                    default: break;
                    }
                    if (brk) break;
                } else {
                    timer = cmd & 0x1F;
                    if (cmd & 0x20) timer = (u16)(*csr++ + (timer << 8));
                    if ((cmd & 0xC0) == 0x40) pc->frame_id = *csr++;
                }
                if (timer != 0) break;
            }
            pc->bytecode_csr = (u16)(csr - base);
            pc->bytecode_timer = timer;
        }
    }
    if (pc->size_target_length) {
        pc->size += (pc->size_target - pc->size) / (f32)pc->size_target_length;
        pc->size_target_length--;
    }
    if (pc->primcolor_target_length) {
        for (int k = 0; k < 4; k++) pc->prim[k] = ramp(pc->prim[k], pc->prim_target[k], pc->primcolor_target_length);
        pc->primcolor_target_length--;
    }
    if (pc->envcolor_target_length) {
        for (int k = 0; k < 4; k++) pc->env[k] = ramp(pc->env[k], pc->env_target[k], pc->envcolor_target_length);
        pc->envcolor_target_length--;
    }
    pc->lifetime--;
    if (pc->lifetime == 0) {
        if (other == SPT_NONE) s->head[link] = pc->next;
        else s->p[other].next = pc->next;
        u16 next = pc->next;
        vortex_drop(s, pc);
        u16 xi = pc->xf;
        pc->xf = SPT_NONE;
        // (the game frees the particle after its transform; nothing in between reads it)
        free_ptcl(s, me);
        if (xi != SPT_NONE && s->xf[xi].alive) {
            s->xf[xi].users--;
            if (s->xf[xi].users == 0) {
                xf_eject(s, xi);
                // proc_dead may have made particles at the list's head: carry on from there
                if (other == SPT_NONE && next != s->head[link]) next = s->head[link];
            }
        }
        return next;
    }
    if (pc->flags & SPT_F_VORTEX) {
        // ref: lbParticleUpdateStruct's vortex: gravity and friction hold the emission's two angles,
        // vel.x the angle round the axis, vel.y the radius factor, vel.z the distance along it
        const SptGen *gn = pc->gn != SPT_NONE ? &s->g[pc->gn] : NULL;
        if (gn) {
            f32 sx1 = sinf(pc->gravity), cx1 = cosf(pc->gravity), sx2 = sinf(pc->friction), cx2 = cosf(pc->friction);
            pc->vel.z += gn->v.vortex.f;
            f32 a = fabsf(gn->angle);
            f32 r = fabsf(gn->spread) + pc->vel.z * (sinf(a) / cosf(a));
            r *= pc->vel.y;
            pc->vel.x += gn->gravity;
            f32 s3 = sinf(pc->vel.x), c4 = cosf(pc->vel.x), z = pc->vel.z;
            f32 t1 = -(c4 * r), f1 = r * s3;
            pc->pos.x = (c4 * r * cx2 + z * sx2) + gn->pos.x;
            pc->pos.y = (t1 * sx1 * sx2 + f1 * cx1 + z * sx1 * cx2) + gn->pos.y;
            pc->pos.z = (t1 * cx1 * sx2 - f1 * sx1 + z * cx1 * cx2) + gn->pos.z;
        }
    } else {
        if (pc->flags & SPT_F_GRAVITY) pc->vel.y -= pc->gravity;
        if (pc->flags & SPT_F_FRICTION) pc->vel.x *= pc->friction, pc->vel.y *= pc->friction, pc->vel.z *= pc->friction;
        pc->pos.x += pc->vel.x, pc->pos.y += pc->vel.y, pc->pos.z += pc->vel.z;
    }
    if (pc->flags & SPT_F_ATTACH) {
        u32 a = (pc->flags & 0x7000) >> 12;
        if (s->attach_set[a]) s->attach[a] = pc->pos;
    }
    return pc->next;
}

// --- generators ------------------------------------------------------------------------------------

// ref: lbParticleGetGenerator
static SptGen *gen_get(SptSystem *s)
{
    u16 i = s->gfree;
    if (i == SPT_NONE) { s->dropped_gen++; return NULL; }
    SptGen *g = &s->g[i];
    s->ngen++;
    if (s->ngen > s->peak_gen) s->peak_gen = s->ngen;
    s->gfree = g->next;
    g->next = s->ghead;
    s->ghead = i;
    if (s->glast == SPT_NONE) s->glast = i;
    g->alive = 1;
    g->generator_id = ++s->generator_id;
    g->xf = SPT_NONE;
    return g;
}

// ref: lbParticleMakeGenerator
static SptGen *make_generator(SptSystem *s, u32 bank_id, u32 script_id)
{
    u32 id = bank_id & 7;
    const u8 *sc = script_at(s, id, script_id);
    if (!sc) return NULL;
    SptGen *g = gen_get(s);
    if (!g) return NULL;
    g->fresh = s->in_step ? 0 : 1;
    g->kind = (u8)be_u16(sc + SC_KIND);
    g->bank_id = (u8)bank_id;
    g->flags = (u16)be_u32(sc + SC_FLAGS);
    g->texture_id = be_u16(sc + SC_TEX);
    g->particle_lifetime = be_u16(sc + SC_LIFE);
    g->generator_lifetime = be_u16(sc + SC_GENLIFE);
    g->pos = (Vec3){ 0, 0, 0 };
    g->vel = (Vec3){ be_f32(sc + SC_VEL), be_f32(sc + SC_VEL + 4), be_f32(sc + SC_VEL + 8) };
    g->gravity = be_f32(sc + SC_GRAV);
    g->friction = be_f32(sc + SC_FRIC);
    g->size = be_f32(sc + SC_SIZE);
    g->bytecode = s->bank[id].script[script_id] + SC_CODE;
    g->spread = be_f32(sc + SC_SPREAD);
    g->angle = be_f32(sc + SC_ANGLE);
    g->update_rate = be_f32(sc + SC_RATE);
    g->frame = 0.0F;
    if (tex_flags(s, id, g->texture_id)) g->flags |= SPT_F_SHAREDPAL;
    g->anchor = 0;
    memset(&g->v, 0, sizeof g->v);
    switch (g->kind) {
    case 0: case 3: case 4: g->v.rotate.base = 0.0F, g->v.rotate.target = 6.2831855F; break;
    case 1: g->v.move = (Vec3){ g->pos.x + g->vel.x, g->pos.y + g->vel.y, g->pos.z + g->vel.z }; break;
    case 2: g->v.vortex.lifetime = 0; break;
    default: break;   // (sLBParticleGeneratorFuncSetup: none set in a match)
    }
    return g;
}

SptGen *spt_make_generator(SptSystem *s, u32 bank_id, u32 script_id) { return make_generator(s, bank_id, script_id); }

static void gen_free(SptSystem *s, u16 i)
{
    SptGen *g = &s->g[i];
    u16 xi = g->xf;
    g->xf = SPT_NONE;
    g->alive = 0;
    g->next = s->gfree;
    s->gfree = i;
    s->ngen--;
    xf_release(s, xi);
}

// ref: lbParticleEjectGenerator
void spt_eject_generator(SptSystem *s, SptGen *g)
{
    if (!g || !g->alive) return;
    u16 me = gidx(s, g), prev = SPT_NONE;
    for (u16 c = s->ghead; c != SPT_NONE; prev = c, c = s->g[c].next) {
        if (c != me) continue;
        if (g->kind == KIND_VORTEX && g->v.vortex.lifetime != 0) {
            g->update_rate = 0.0F;
            g->generator_lifetime = 1;
            return;
        }
        if (prev == SPT_NONE) s->ghead = g->next;
        else s->g[prev].next = g->next;
        if (s->glast == me) s->glast = prev;
        gen_free(s, me);
        return;
    }
}

// ref: lbParticleMakeParam (a generator's particle, updated once at once)
static SptPtcl *make_param(SptSystem *s, SptGen *gn, u32 flags, Vec3 pos, Vec3 vel, f32 gravity, f32 friction)
{
    SptPtcl *p = make_struct(s, NULL, gn->bank_id, flags, gn->texture_id, gn->bytecode, gn->particle_lifetime, pos, vel, gn->size,
                             gravity, friction, 0, gn);
    if (p) update(s, pidx(s, p), SPT_NONE, (gn->bank_id >> 3) & (SPT_LINKS - 1));
    return p;
}

// ref: lbParticleGetPosVelDObj: the joint's world position, and the velocity turned by its normalized rotation
static void anchor_posvel(SptSystem *s, SptGen *g, Vec3 *pos, Vec3 *vel)
{
    f32 m[3][4];
    if (!s->resolve || !s->resolve(s->user, g->anchor, m)) {
        *pos = g->pos;
        return;
    }
    *pos = (Vec3){ m[0][3], m[1][3], m[2][3] };
    f32 n[3][3];
    for (int r = 0; r < 3; r++) {
        f32 l = sqrtf(m[r][0] * m[r][0] + m[r][1] * m[r][1] + m[r][2] * m[r][2]);
        for (int c = 0; c < 3; c++) n[r][c] = l > 0.0F ? m[r][c] / l : (r == c ? 1.0F : 0.0F);
    }
    Vec3 v = *vel;
    vel->x = n[0][0] * v.x + n[0][1] * v.y + n[0][2] * v.z;
    vel->y = n[1][0] * v.x + n[1][1] * v.y + n[1][2] * v.z;
    vel->z = n[2][0] * v.x + n[2][1] * v.y + n[2][2] * v.z;
}

// ref: lbParticleGeneratorFuncRun
static void gen_run(SptSystem *s)
{
    u16 gi = s->ghead;
    s->glast = SPT_NONE;
    while (gi != SPT_NONE) {
        SptGen *gn = &s->g[gi];
        if (gn->fresh) {   // made since the last step: its first run is the next one
            gn->fresh = 0;
            s->glast = gi;
            gi = gn->next;
            continue;
        }
        if (gn->flags & SPT_F_PAUSE) {
            s->glast = gi;
            gi = gn->next;
            continue;
        }
        if (gn->update_rate < 0.0F) gn->frame -= gn->update_rate;
        else gn->frame += spt_randf(s) * gn->update_rate;
        Vec3 vel = gn->vel, pos;
        f32 pv0 = 0.0F, step = 0.0F;
        if (gn->frame >= 1.0F) {
            if (gn->anchor) {
                anchor_posvel(s, gn, &pos, &vel);
                gn->pos = pos;
            }
            s32 nf = (s32)gn->frame;
            switch (gn->kind) {
            case 0: case 3: case 4:
                pv0 = gn->v.rotate.base + spt_randf(s) * (gn->v.rotate.target - gn->v.rotate.base);
                step = (gn->v.rotate.target - gn->v.rotate.base) / (f32)nf;
                break;
            default:
                pv0 = 6.2831855F * spt_randf(s);
                step = 6.2831855F / (f32)nf;
                break;
            }
        }
        while (gn->frame >= 1.0F) {
            switch (gn->kind) {
            case 0: case 3: case 4: {
                f32 a1 = atan2f(vel.y, vel.z), s1 = sinf(a1), c1 = cosf(a1);
                f32 a2 = atan2f(vel.x, vel.y * s1 + vel.z * c1), s2 = sinf(a2), c2 = cosf(a2);
                f32 mag = sqrtf(vel.x * vel.x + vel.y * vel.y + vel.z * vel.z);
                f32 pv1, vmag, rad;
                if (gn->spread < 0.0F) {
                    vmag = pv1 = 1.0F;
                    rad = -gn->spread;
                } else {
                    pv1 = vmag = spt_randf(s);
                    if (gn->kind != 0) vmag = pv1 = sqrtf(pv1);
                    rad = gn->spread * pv1;
                }
                if (gn->angle < 0.0F) {
                    pv0 += step;
                    pv1 = -gn->angle;
                } else {
                    pv0 = gn->v.rotate.base + spt_randf(s) * (gn->v.rotate.target - gn->v.rotate.base);
                    pv1 *= gn->angle;
                }
                f32 ec = cosf(pv0) * rad, es = sinf(pv0) * rad, pm1 = sinf(pv1) * mag;
                f32 vx = cosf(pv0) * pm1, vy = sinf(pv0) * pm1, vz = cosf(pv1) * mag;
                Vec3 p = { ec * c2 + gn->pos.x, (-ec * s1 * s2) + es * c1 + gn->pos.y, (-ec * c1 * s2) - es * s1 + gn->pos.z };
                Vec3 v = { vx * c2 + vz * s2, (-vx * s1 * s2) + vy * c1 + vz * s1 * c2, (-vx * c1 * s2) - vy * s1 + vz * c1 * c2 };
                if (gn->kind == 3) v.x *= vmag, v.y *= vmag, v.z *= vmag;
                make_param(s, gn, gn->flags, p, v, gn->gravity, gn->friction);
                break;
            }
            case 1: {
                f32 r = spt_randf(s);
                Vec3 p = { gn->pos.x + r * (gn->v.move.x - gn->pos.x), gn->pos.y + r * (gn->v.move.y - gn->pos.y),
                           gn->pos.z + r * (gn->v.move.z - gn->pos.z) };
                make_param(s, gn, gn->flags, p, vel, gn->gravity, gn->friction);
                break;
            }
            case 2: {
                f32 a1 = atan2f(vel.y, vel.z), s1 = sinf(a1), c1 = cosf(a1);
                f32 a2 = atan2f(vel.x, vel.y * s1 + vel.z * c1);
                f32 mag = sqrtf(vel.x * vel.x + vel.y * vel.y + vel.z * vel.z);
                f32 pv1 = gn->spread < 0.0F ? 1.0F : spt_randf(s);
                pv0 = gn->angle < 0.0F ? pv0 + step : spt_randf(s) * 6.2831855F;
                gn->v.vortex.f = mag;
                if (make_param(s, gn, gn->flags | SPT_F_VORTEX, (Vec3){ 0, 0, 0 }, (Vec3){ pv0, pv1, 0 }, a1, a2))
                    gn->v.vortex.lifetime++;
                break;
            }
            default: break;   // (sLBParticleGeneratorFuncDefault: none in a match)
            }
            gn->frame -= 1.0F;
        }
        if (gn->generator_lifetime != 0) {
            gn->generator_lifetime--;
            if (gn->generator_lifetime == 0) {
                if (gn->kind == KIND_VORTEX && gn->v.vortex.lifetime != 0) {
                    gn->update_rate = 0.0F;
                    gn->generator_lifetime = 1;
                } else {
                    if (s->glast == SPT_NONE) s->ghead = gn->next;
                    else s->g[s->glast].next = gn->next;
                    u16 next = gn->next;
                    gen_free(s, gi);
                    gi = next;
                    continue;
                }
            }
        }
        s->glast = gi;
        gi = gn->next;
    }
    s->glast = SPT_NONE;
}

// ref: lbParticleEjectStructID
void spt_eject_id(SptSystem *s, u16 generator_id, u32 link)
{
    link &= SPT_LINKS - 1;
    u16 prev = SPT_NONE;
    for (u16 c = s->head[link]; c != SPT_NONE;) {
        SptPtcl *p = &s->p[c];
        u16 next = p->next;
        if (p->generator_id == generator_id) {
            if (prev == SPT_NONE) s->head[link] = next;
            else s->p[prev].next = next;
            vortex_drop(s, p);
            u16 xi = p->xf;
            p->xf = SPT_NONE;
            free_ptcl(s, c);
            xf_release(s, xi);
        } else {
            prev = c;
        }
        c = next;
    }
    prev = SPT_NONE;
    for (u16 c = s->ghead; c != SPT_NONE;) {
        SptGen *g = &s->g[c];
        u16 next = g->next;
        if (g->generator_id == generator_id) {
            if (g->kind == KIND_VORTEX && g->v.vortex.lifetime != 0) {
                g->update_rate = 0.0F;
                g->generator_lifetime = 1;
                prev = c;
            } else {
                if (prev == SPT_NONE) s->ghead = next;
                else s->g[prev].next = next;
                gen_free(s, c);
            }
        } else {
            prev = c;
        }
        c = next;
    }
}

void spt_fade_id(SptSystem *s, u16 generator_id, u32 frames)
{
    f32 step = frames ? 1.0F / (f32)frames : 1.0F;
    for (u32 l = 0; l < SPT_LINKS; l++)
        for (u16 c = s->head[l]; c != SPT_NONE; c = s->p[c].next)
            if (s->p[c].generator_id == generator_id && (s->p[c].fade_step == 0.0F || s->p[c].fade_step < step)) s->p[c].fade_step = step;
    for (u16 c = s->ghead; c != SPT_NONE;) {
        u16 next = s->g[c].next;
        if (s->g[c].generator_id == generator_id) {
            // stop emitting: a vortex keeps its particles' centre until they go (as the game's ejection)
            s->g[c].update_rate = 0.0F;
            s->g[c].frame = 0.0F;
            if (s->g[c].kind != KIND_VORTEX || s->g[c].v.vortex.lifetime == 0) spt_eject_generator(s, &s->g[c]);
            else s->g[c].generator_lifetime = 1;
        }
        c = next;
    }
}

u32 spt_count_id(const SptSystem *s, u16 generator_id)
{
    u32 n = 0;
    for (u32 l = 0; l < SPT_LINKS; l++)
        for (u16 c = s->head[l]; c != SPT_NONE; c = s->p[c].next) n += s->p[c].generator_id == generator_id;
    for (u16 c = s->ghead; c != SPT_NONE; c = s->g[c].next) n += s->g[c].generator_id == generator_id;
    return n;
}

// ref: lbParticleStructFuncRun, then lbParticleGeneratorFuncRun (the two GObjs' order, efParticleInitAll)
void spt_step(SptSystem *s)
{
    s->frames++;
    s->in_step = 1;
    for (u32 l = 0; l < SPT_LINKS; l++) {
        u16 prev = SPT_NONE, c = s->head[l];
        while (c != SPT_NONE) {
            if (s->p[c].fresh) {   // made since the last step (see make_struct)
                s->p[c].fresh = 0;
                prev = c;
                c = s->p[c].next;
                continue;
            }
            u16 next = update(s, c, prev, l);
            if (s->p[c].alive && s->p[c].next == next) prev = c;
            c = next;
        }
    }
    gen_run(s);
    s->in_step = 0;
    // ours: the cancelled effects' fades
    for (u32 l = 0; l < SPT_LINKS; l++)
        for (u16 c = s->head[l]; c != SPT_NONE;) {
            SptPtcl *p = &s->p[c];
            u16 next = p->next;
            if (p->fade_step > 0.0F) {
                p->fade -= p->fade_step;
                if (p->fade <= 0.0F) spt_eject(s, p);
            }
            c = next;
        }
}

// --- display ----------------------------------------------------------------------------------------

// ref: syMatrixTraRotRpyRScaF (row-vector Mtx44f; here as rows = output axes: affine[r][c] = mf[c][r])
static void xf_affine(SptXf *xf)
{
    f32 sr = sinf(xf->rotate.x), cr = cosf(xf->rotate.x), sp = sinf(xf->rotate.y), cp = cosf(xf->rotate.y);
    f32 sy = sinf(xf->rotate.z), cy = cosf(xf->rotate.z);
    f32 mf[3][3] = {
        { cp * cy, cp * sy, -sp },
        { sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, sr * cp },
        { cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp },
    };
    f32 sc[3] = { xf->scale.x, xf->scale.y, xf->scale.z };
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) xf->affine[c][r] = mf[r][c] * sc[r];
    xf->affine[0][3] = xf->translate.x;
    xf->affine[1][3] = xf->translate.y;
    xf->affine[2][3] = xf->translate.z;
}

// The texture of a particle's frame on the GPU (decoded lazily): 0 headless or invalid.
static u32 tex_handle(SptSystem *s, const VfxGpu *gpu, u32 bank, u32 tid, u32 frame, bool shared)
{
    SptBank *b = &s->bank[bank];
    if (!gpu || !gpu->tex_create || tid >= b->ntex) return 0;
    SptTexture *t = &b->tex[tid];
    if (frame >= t->count) return 0;
    bool ci = t->fmt == G_IM_FMT_CI;
    u32 q = ci && shared ? 1 : 0;
    if (t->gpu[frame][q]) return t->gpu[frame][q];
    u32 pal = 0;
    if (ci) {
        u32 pi = (shared || (t->flags & 1)) ? 0 : frame;
        if (pi >= t->npal) pi = 0;
        if (!t->npal) return 0;
        pal = t->pal[pi];
    }
    const u32 base = 0x1000;
    GbiMem m = { b->txb, base, b->txb_len };
    u32 bits = 4u << t->siz, stride = t->w * bits / 8;
    u8 *rgba = gbi_decode_image(&m, base + t->img[frame], t->fmt, t->siz, t->w, t->h, stride, base + pal, false, false);
    if (!rgba) return 0;
    t->gpu[frame][q] = gpu->tex_create(gpu->user, rgba, (u16)t->w, (u16)t->h, false);
    free(rgba);
    return t->gpu[frame][q];
}

u8 *spt_decode_texture(const SptSystem *s, u32 bank, u32 tid, u32 frame, bool shared, u32 *w, u32 *h)
{
    const SptBank *b = &s->bank[bank & 7];
    if (!b->loaded || tid >= b->ntex) return NULL;
    const SptTexture *t = &b->tex[tid];
    if (frame >= t->count) return NULL;
    u32 pal = 0;
    if (t->fmt == G_IM_FMT_CI) {
        if (!t->npal) return NULL;
        u32 pi = (shared || (t->flags & 1)) ? 0 : frame;
        pal = t->pal[pi < t->npal ? pi : 0];
    }
    const u32 base = 0x1000;
    GbiMem m = { b->txb, base, b->txb_len };
    *w = t->w, *h = t->h;
    return gbi_decode_image(&m, base + t->img[frame], t->fmt, t->siz, t->w, t->h, t->w * (4u << t->siz) / 8, base + pal, false, false);
}

static u32 hash32(u32 x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

// ref: lbParticleDrawTextures (with efDisplayZPerspCLDProcDisplay's G_RM_CLD_SURF: alpha blended, no depth)
void spt_draw(SptSystem *s, const VfxGpu *gpu, const VfxView *v, VfxDrawList *dl)
{
    // The camera's right and up in the world (the eye's x and y axes)
    Vec3 right = { v->inv_view[0][0], v->inv_view[1][0], v->inv_view[2][0] };
    Vec3 up = { v->inv_view[0][1], v->inv_view[1][1], v->inv_view[2][1] };
    const f32 *vp = v->view_proj;
    for (u32 i = 0; i < SPT_MAX_XF; i++) {
        SptXf *xf = &s->xf[i];
        if (!xf->alive) continue;
        if (xf->status != SPT_XF_FINISHED) xf_affine(xf);
        if (xf->status == SPT_XF_READY) xf->status = SPT_XF_FINISHED;
    }
    for (u32 l = 0; l < SPT_LINKS; l++)
        for (u16 c = s->head[l]; c != SPT_NONE; c = s->p[c].next) {
            SptPtcl *pc = &s->p[c];
            if (pc->size == 0.0F) continue;
            Vec3 p = pc->pos;
            f32 hw = pc->size, hh = pc->size;
            bool flip_s = false, flip_t = false;
            if (pc->xf != SPT_NONE) {
                const SptXf *xf = &s->xf[pc->xf];
                const f32(*a)[4] = xf->affine;
                p = (Vec3){ a[0][0] * pc->pos.x + a[0][1] * pc->pos.y + a[0][2] * pc->pos.z + a[0][3],
                            a[1][0] * pc->pos.x + a[1][1] * pc->pos.y + a[1][2] * pc->pos.z + a[1][3],
                            a[2][0] * pc->pos.x + a[2][1] * pc->pos.y + a[2][2] * pc->pos.z + a[2][3] };
                // The game sizes the rectangle by the magnitudes of (affine x projection)'s x and y columns
                // over the local axes: the clip-space gradient P00 * right (resp. P11 * up) taken back
                // through the affine. With an orthonormal view that is, in world units at the particle,
                // size * |affine^T right| wide and size * |affine^T up| high (|scale| for a uniform scale).
                f32 gx[3], gy[3];
                for (int k = 0; k < 3; k++) {
                    gx[k] = a[0][k] * right.x + a[1][k] * right.y + a[2][k] * right.z;
                    gy[k] = a[0][k] * up.x + a[1][k] * up.y + a[2][k] * up.z;
                }
                hw *= sqrtf(gx[0] * gx[0] + gx[1] * gx[1] + gx[2] * gx[2]);
                hh *= sqrtf(gy[0] * gy[0] + gy[1] * gy[1] + gy[2] * gy[2]);
                flip_s = a[0][0] < 0.0F;
                flip_t = a[1][1] < 0.0F;
            }
            // cull by the centre, as the game does (its depth range test is left out: our far plane differs)
            f32 cx = vp[0] * p.x + vp[4] * p.y + vp[8] * p.z + vp[12];
            f32 cy = vp[1] * p.x + vp[5] * p.y + vp[9] * p.z + vp[13];
            f32 cw = vp[3] * p.x + vp[7] * p.y + vp[11] * p.z + vp[15];
            if (cw <= 0.0F || cx < -cw || cx > cw || cy < -cw || cy > cw) continue;
            u32 bank = pc->bank_id & 7;
            const SptBank *bk = &s->bank[bank];
            if (pc->texture_id >= bk->ntex) continue;
            const SptTexture *t = &bk->tex[pc->texture_id];
            if (!t->count) continue;
            u32 frame = pc->frame_id < t->count ? pc->frame_id : 0;
            VfxState st = vfx_state_default();
            st.tex = tex_handle(s, gpu, bank, pc->texture_id, frame, (pc->flags & SPT_F_SHAREDPAL) != 0);
            st.blend = VFX_BLEND_ALPHA;
            st.flags = 0;
            f32 s0 = 0.0F, s1 = 1.0F, t0 = 0.0F, t1 = 1.0F;
            if (pc->flags & SPT_F_MASKS) st.flags |= VFX_MIRROR_S, s1 = 2.0F;
            if (pc->flags & SPT_F_MASKT) st.flags |= VFX_MIRROR_T, t1 = 2.0F;
            // the game starts the rectangle at the texture's far edge and steps backwards (dsdx < 0)
            if (flip_s) s0 = 1.0F, s1 = 1.0F - s1;
            if (flip_t) t0 = 1.0F, t1 = 1.0F - t1;
            if (!(pc->flags & SPT_F_DITHER)) {
                st.cmp0 = VFX_CMP_GREATER;
                st.ref0 = (pc->flags & SPT_F_ALPHABLEND) ? pc->env[3] : 8;
                st.op = 0;
                st.cmp1 = VFX_CMP_ALWAYS;
            }
            u8 prim[4], env[4];
            memcpy(prim, pc->prim, 4);
            if (pc->flags & SPT_F_ENVCOLOR) {
                memcpy(env, pc->env, 4);
            } else if (pc->flags & SPT_F_NOISE) {
                u8 n = (u8)(hash32(s->frames * 0x9E3779B9u + c) >> 24);
                prim[0] = prim[1] = prim[2] = n;
                memset(env, 0, 4);
            } else {
                memset(env, 0, 4);
            }
            if (pc->fade < 1.0F) {
                f32 f = pc->fade > 0.0F ? pc->fade : 0.0F;
                prim[3] = (u8)((f32)prim[3] * f);
                env[3] = (u8)((f32)env[3] * f);
            }
            f32 q[4][3];
            for (int k = 0; k < 3; k++) {
                f32 pk = k == 0 ? p.x : k == 1 ? p.y : p.z, rk = k == 0 ? right.x : k == 1 ? right.y : right.z;
                f32 uk = k == 0 ? up.x : k == 1 ? up.y : up.z;
                q[0][k] = pk - rk * hw + uk * hh;   // top left
                q[1][k] = pk + rk * hw + uk * hh;
                q[2][k] = pk + rk * hw - uk * hh;
                q[3][k] = pk - rk * hw - uk * hh;
            }
            const f32 uv[4][2] = { { s0, t0 }, { s1, t0 }, { s1, t1 }, { s0, t1 } };
            u8 pr[4][4], en[4][4];
            for (int k = 0; k < 4; k++) memcpy(pr[k], prim, 4), memcpy(en[k], env, 4);
            vfx_dl_quad(dl, &st, (const f32(*)[3])q, uv, (const u8(*)[4])pr, (const u8(*)[4])en);
        }
}
